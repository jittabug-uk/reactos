#include "ninja-tls.h"
#include "bearssl.h"
#include "entropy.h"
#include "devices.h"
#include "tls-roots.h"

/* Freestanding port: the only permitted entropy source is the explicit
 * kernel seed above. Never use BearSSL's OS or implicit CPU seeder. */
br_prng_seeder br_prng_seeder_system(const char **name){if(name)*name="none";return 0;}
static struct {
    br_ssl_client_context client;
    br_x509_minimal_context x509;
    unsigned char buf[BR_SSL_BUFSIZE_BIDI];
    struct https_io wire;
    unsigned active,authenticated,failed;
} tls;
static uint32_t clock_days,clock_seconds;
static uint64_t clock_ticks;
static unsigned clock_valid;
static const br_x509_trust_anchor *roots=tls_roots;
static size_t root_count=sizeof(tls_roots)/sizeof(tls_roots[0]);
static void wipe(void *p,size_t n){volatile uint8_t *b=p;while(n--)*b++=0;}
static void cp(void *dst,const void *src,size_t n){uint8_t *d=dst;const uint8_t *s=src;while(n--)*d++=*s++;}
static int leap(unsigned y){return y%4==0&&(y%100!=0||y%400==0);}
int ninja_tls_set_utc(unsigned y,unsigned m,unsigned d,unsigned h,unsigned min,unsigned sec){
    static const unsigned month[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if(tls.active||y<2024||y>2099||m<1||m>12||d<1||
       d>month[m-1]+(m==2&&leap(y))||h>23||min>59||sec>59)return 0;
    uint32_t days=719528;
    for(unsigned i=1970;i<y;i++)days+=365+leap(i);
    for(unsigned i=1;i<m;i++)days+=month[i-1]+(i==2&&leap(y));
    clock_days=days+d-1;clock_seconds=h*3600+min*60+sec;
    clock_ticks=timer_ticks();clock_valid=1;return 1;
}
static int current_time(uint32_t *days,uint32_t *seconds){
    uint64_t now=timer_ticks();
    /* Limit a manually confirmed clock to 24h; no rollover/backward trust. */
    if(!clock_valid||now<clock_ticks||now-clock_ticks>=8640000u)return 0;
    uint32_t s=clock_seconds+(uint32_t)((now-clock_ticks)/100u);
    *days=clock_days+s/86400u;*seconds=s%86400u;return 1;
}
#ifdef NINJA_TLS_TEST
void ninja_tls_test_anchors(const br_x509_trust_anchor *a,size_t n){
    if(!tls.active){roots=a;root_count=n;clock_valid=0;}
}
#endif
static int begin(void *ctx,const char *host,const struct https_io *io){
    (void)ctx;
    uint32_t days,seconds;uint8_t seed[48];
    if(tls.active||!io||!io->send||!io->recv||!https_target_valid(host,"/")||
       !root_count||!current_time(&days,&seconds))return 0;
    wipe(&tls,sizeof(tls));
    if(!ninja_entropy_fill(seed,sizeof(seed))){wipe(seed,sizeof(seed));return 0;}
    tls.active=1;
    tls.wire=*io;
    br_ssl_client_context *c=&tls.client; br_ssl_engine_context *e=&c->eng;
    static const uint16_t suites[]={BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256};
    br_ssl_client_zero(c);
    br_ssl_engine_set_versions(e,BR_TLS12,BR_TLS12);
    br_ssl_engine_set_all_flags(e,BR_OPT_NO_RENEGOTIATION);
    br_ssl_engine_set_suites(e,suites,sizeof(suites)/sizeof(suites[0]));
    br_ssl_engine_set_hash(e,br_sha256_ID,&br_sha256_vtable);
    br_ssl_engine_set_hash(e,br_sha384_ID,&br_sha384_vtable);
    br_ssl_engine_set_hash(e,br_sha512_ID,&br_sha512_vtable);
    br_ssl_engine_set_hash(e,br_sha224_ID,&br_sha224_vtable);
    br_ssl_engine_set_ec(e,&br_ec_all_m31);
    br_ssl_engine_set_ecdsa(e,br_ecdsa_i31_vrfy_asn1);
    br_ssl_engine_set_rsavrfy(e,br_rsa_i31_pkcs1_vrfy);
    br_ssl_client_set_rsapub(c,br_rsa_i31_public);
    br_ssl_engine_set_prf_sha256(e,br_tls12_sha256_prf);
    br_ssl_engine_set_aes_ctr(e,&br_aes_ct_ctr_vtable);
    br_ssl_engine_set_ghash(e,br_ghash_ctmul32);
    br_ssl_engine_set_gcm(e,&br_sslrec_in_gcm_vtable,&br_sslrec_out_gcm_vtable);
    br_x509_minimal_init(&tls.x509,&br_sha256_vtable,roots,root_count);
    br_x509_minimal_set_hash(&tls.x509,br_sha256_ID,&br_sha256_vtable);
    br_x509_minimal_set_hash(&tls.x509,br_sha384_ID,&br_sha384_vtable);
    br_x509_minimal_set_hash(&tls.x509,br_sha512_ID,&br_sha512_vtable);
    br_x509_minimal_set_hash(&tls.x509,br_sha224_ID,&br_sha224_vtable);
    br_x509_minimal_set_rsa(&tls.x509,br_rsa_i31_pkcs1_vrfy);
    br_x509_minimal_set_ecdsa(&tls.x509,&br_ec_all_m31,br_ecdsa_i31_vrfy_asn1);
    br_x509_minimal_set_time(&tls.x509,days,seconds);
    br_ssl_engine_set_x509(e,&tls.x509.vtable);
    br_ssl_engine_set_buffer(e,tls.buf,sizeof(tls.buf),1);
    br_ssl_engine_inject_entropy(e,seed,sizeof(seed));wipe(seed,sizeof(seed));
    if(!br_ssl_client_reset(c,host,0)){wipe(&tls,sizeof(tls));return 0;}
    return 1;
}
/* Perform at most 8 record I/O steps per poll; raw EOF is NEVER TLS EOF. */
static int pump(void){
    br_ssl_engine_context *e=&tls.client.eng;
    uint32_t days,seconds;
    if(!tls.active||tls.failed||!current_time(&days,&seconds))goto error;
    for(unsigned i=0;i<8;i++){
        unsigned state=br_ssl_engine_current_state(e);size_t len;unsigned char *p;int n;
        if(state&BR_SSL_CLOSED)return br_ssl_engine_last_error(e)?-1:1;
        if(state&BR_SSL_SENDREC){
            p=br_ssl_engine_sendrec_buf(e,&len);n=tls.wire.send(tls.wire.context,p,len);
            if(n==HTTPS_IO_WAIT)return 0;
            if(n<=0||(size_t)n>len)goto error;
            br_ssl_engine_sendrec_ack(e,(size_t)n);continue;
        }
        if(state&BR_SSL_RECVAPP)return 1;
        if(state&BR_SSL_RECVREC){
            p=br_ssl_engine_recvrec_buf(e,&len);n=tls.wire.recv(tls.wire.context,p,len);
            if(n==HTTPS_IO_WAIT)return 0;
            if(n<=0||(size_t)n>len)goto error;
            br_ssl_engine_recvrec_ack(e,(size_t)n);continue;
        }
        if(state&BR_SSL_SENDAPP)return 1;
        goto error;
    }
    return 0;
error:tls.failed=1;return -1;
}
static int handshake(void *ctx){
    (void)ctx;
    if(pump()<0)return -1;
    br_ssl_engine_context *e=&tls.client.eng;
    unsigned state=br_ssl_engine_current_state(e);
    if(state&BR_SSL_CLOSED)return -1;
    if(!(state&BR_SSL_SENDAPP))return 0;
    if(br_ssl_engine_get_version(e)!=BR_TLS12||br_ssl_engine_last_error(e))return -1;
    /* SENDAPP is reachable only after Finished and successful X.509 validation. */
    tls.authenticated=1;return 1;
}
static int verified(void *ctx){
    (void)ctx;return tls.active&&tls.authenticated&&!tls.failed&&!br_ssl_engine_last_error(&tls.client.eng);
}
static int write_tls(void *ctx,const uint8_t *p,size_t n){
    if(!verified(ctx)||!p||!n)return HTTPS_IO_ERROR;
    br_ssl_engine_context *e=&tls.client.eng;size_t cap;
    if(pump()<0)return HTTPS_IO_ERROR;
    if(br_ssl_engine_current_state(e)&BR_SSL_CLOSED)return HTTPS_IO_ERROR;
    unsigned char *b=br_ssl_engine_sendapp_buf(e,&cap);
    if(!b||!cap)return HTTPS_IO_WAIT;
    if(n>cap)n=cap;
    cp(b,p,n);br_ssl_engine_sendapp_ack(e,n);br_ssl_engine_flush(e,0);return (int)n;
}
static int read_tls(void *ctx,uint8_t *p,size_t n){
    if(!verified(ctx)||!p||!n)return HTTPS_IO_ERROR;
    br_ssl_engine_context *e=&tls.client.eng;size_t cap;
    if(pump()<0)return HTTPS_IO_ERROR;
    unsigned char *b=br_ssl_engine_recvapp_buf(e,&cap);
    if(b&&cap){if(n>cap)n=cap;cp(p,b,n);br_ssl_engine_recvapp_ack(e,n);return (int)n;}
    /* BearSSL reports CLOSED without error only after TLS close_notify. */
    if(br_ssl_engine_current_state(e)&BR_SSL_CLOSED)return br_ssl_engine_last_error(e)?HTTPS_IO_ERROR:0;
    return HTTPS_IO_WAIT;
}
static void end(void *ctx){(void)ctx;wipe(&tls,sizeof(tls));}
enum ninja_tls_readiness ninja_tls_readiness(void){
    uint32_t d,s;
    if(tls.active)return NINJA_TLS_BUSY;
    if(!current_time(&d,&s))return NINJA_TLS_CLOCK_REQUIRED;
    if(!ninja_entropy_sources())return NINJA_TLS_ENTROPY_REQUIRED;
    /* Advertised CPU entropy may still fail during begin. */
    return NINJA_TLS_READY;
}
const struct https_provider *ninja_tls_provider(void){
    static const struct https_provider p={0,begin,handshake,verified,write_tls,read_tls,end};
    uint32_t d,s;return !tls.active&&current_time(&d,&s)?&p:0;
}
