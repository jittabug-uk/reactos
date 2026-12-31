/* Native BearSSL provider tested against independent OpenSSL peer. */
#include "ninja-tls.h"
#include <openssl/rand.h>
#include <openssl/core_names.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/x509v3.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
static const char reply[]="HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n\r\nNINJA";
static const time_t trusted_time=1798588800;
static uint64_t ticks;
static int no_entropy;
uint64_t timer_ticks(void){return ticks;}
unsigned ninja_entropy_sources(void){return no_entropy?0:1;}
int ninja_entropy_fill(void *p,size_t n){return !no_entropy&&RAND_bytes(p,(int)n)==1;}
struct tls_fixture {
    SSL_CTX *client_ctx,*server_ctx;
    SSL *client,*server;
    struct https_io wire;
    BIO_METHOD *method;
    unsigned sent,received,steps,begin,end,verified,request_len,response_sent;
    unsigned raw_eof,truncate,silent,bad_http,redirect;
    char request[1024];
};
static int wire_send(void *ctx,const uint8_t *p,size_t n){
    struct tls_fixture *f=ctx;
    if(++f->steps%5==0)return HTTPS_IO_WAIT;
    if(n>97)n=97;
    /* The protected wire must never contain plaintext HTTP request. */
    for(size_t i=0;i+4<=n;i++)assert(memcmp(p+i,"GET ",4));
    int w=BIO_write(SSL_get_rbio(f->server),p,(int)n);
    if(w>0)f->sent+=(unsigned)w;
    return w>0?w:HTTPS_IO_ERROR;
}
static int wire_recv(void *ctx,uint8_t *p,size_t n){
    struct tls_fixture *f=ctx;
    if(n>113)n=113;
    int r=BIO_read(SSL_get_wbio(f->server),p,(int)n);
    if(r>0){f->received+=(unsigned)r;return r;}
    return f->raw_eof?0:HTTPS_IO_WAIT;
}
static void ext(X509 *x,X509 *issuer,int nid,const char *value){
    X509V3_CTX ctx;X509V3_set_ctx(&ctx,issuer,x,NULL,NULL,0);
    X509_EXTENSION *e=X509V3_EXT_conf_nid(NULL,&ctx,nid,value);assert(e&&X509_add_ext(x,e,-1));X509_EXTENSION_free(e);
}
static X509 *cert(EVP_PKEY *key,X509 *issuer,EVP_PKEY *signer,int ca,int expired){
    X509 *x=X509_new();assert(x&&X509_set_version(x,2));
    assert(ASN1_INTEGER_set(X509_get_serialNumber(x),ca?1:2));
    assert(ASN1_TIME_set(X509_getm_notBefore(x),trusted_time-86400));
    assert(ASN1_TIME_set(X509_getm_notAfter(x),trusted_time+(expired?-1:86400)));
    assert(X509_set_pubkey(x,key));
    X509_NAME *name=X509_get_subject_name(x);assert(X509_NAME_add_entry_by_txt(name,"CN",MBSTRING_ASC,
        (const unsigned char *)(ca?"Ninja fixture root":"ninja.test"),-1,-1,0));
    assert(X509_set_issuer_name(x,issuer?X509_get_subject_name(issuer):name));
    ext(x,issuer?issuer:x,NID_basic_constraints,ca?"critical,CA:TRUE":"critical,CA:FALSE");
    ext(x,issuer?issuer:x,NID_key_usage,ca?"critical,keyCertSign,cRLSign":"critical,digitalSignature");
    if(!ca){ext(x,issuer,NID_ext_key_usage,"serverAuth");ext(x,issuer,NID_subject_alt_name,"DNS:ninja.test");}
    assert(X509_sign(x,signer,EVP_sha256())>0);return x;
}
static void server_step(struct tls_fixture *f){
    if(f->silent)return;
    ERR_clear_error();
    if(!SSL_is_init_finished(f->server)){
        int r=SSL_do_handshake(f->server);if(r!=1)return;
    }
    if(!f->response_sent){
        size_t cap=sizeof(f->request)-1-f->request_len;
        if(!cap)return;
        ERR_clear_error();int n=SSL_read(f->server,f->request+f->request_len,(int)cap);
        if(n<=0)return;
        f->request_len+=(unsigned)n;f->request[f->request_len]=0;
        if(!strstr(f->request,"\r\n\r\n"))return;
        const char *r=f->redirect?"HTTP/1.0 302 Found\r\nLocation: /Next\r\nContent-Length: 0\r\n\r\n":f->bad_http?"HTTP/1.0 200 OK\r\nContent-Length: 9\r\n\r\nNINJA":reply;
        assert(SSL_write(f->server,r,(int)strlen(r))==(int)strlen(r));f->response_sent=1;
    }
    if(f->truncate){f->raw_eof=1;return;}
    if(!(SSL_get_shutdown(f->server)&SSL_SENT_SHUTDOWN))(void)SSL_shutdown(f->server);
}
static void run(unsigned fault,int rsa){
    struct tls_fixture f={0};f.truncate=fault==4||fault==12;f.bad_http=fault==5;f.silent=fault==6;f.redirect=fault==11||fault==12;
    EVP_PKEY *root_key=rsa?EVP_PKEY_Q_keygen(NULL,NULL,"RSA",(size_t)2048):EVP_PKEY_Q_keygen(NULL,NULL,"EC","prime256v1");
    EVP_PKEY *leaf_key=rsa?EVP_PKEY_Q_keygen(NULL,NULL,"RSA",(size_t)2048):EVP_PKEY_Q_keygen(NULL,NULL,"EC","prime256v1");assert(root_key&&leaf_key);
    X509 *root=cert(root_key,NULL,root_key,1,0),*leaf=cert(leaf_key,root,root_key,0,fault==3);
    unsigned char *dn=NULL,pub[100],mod[512],exp[8];size_t qlen;
    int dnlen=i2d_X509_NAME(X509_get_subject_name(root),&dn);assert(dnlen>0);
    br_x509_trust_anchor anchor={{dn,(size_t)dnlen},BR_X509_TA_CA,{0}};
    if(rsa){
        BIGNUM *n=NULL,*e=NULL;
        assert(EVP_PKEY_get_bn_param(root_key,OSSL_PKEY_PARAM_RSA_N,&n)&&EVP_PKEY_get_bn_param(root_key,OSSL_PKEY_PARAM_RSA_E,&e));
        assert(BN_num_bytes(n)<=(int)sizeof(mod)&&BN_num_bytes(e)<=(int)sizeof(exp));
        int nl=BN_bn2bin(n,mod),el=BN_bn2bin(e,exp);BN_free(n);BN_free(e);
        anchor.pkey.key_type=BR_KEYTYPE_RSA;anchor.pkey.key.rsa=(br_rsa_public_key){mod,(size_t)nl,exp,(size_t)el};
    }else{
        assert(EVP_PKEY_get_octet_string_param(root_key,OSSL_PKEY_PARAM_PUB_KEY,pub,sizeof(pub),&qlen));
        anchor.pkey.key_type=BR_KEYTYPE_EC;anchor.pkey.key.ec=(br_ec_public_key){BR_EC_secp256r1,pub,qlen};
        if(fault==2)pub[qlen-1]^=1;
    }
    ninja_tls_test_anchors(&anchor,1);
    assert(!ninja_tls_provider());
    assert(ninja_tls_readiness()==NINJA_TLS_CLOCK_REQUIRED);
    ticks=0;no_entropy=fault==9;
    assert(!ninja_tls_set_utc(2026,2,29,0,0,0));
    assert(ninja_tls_set_utc(2026,12,fault==7?28:30,0,0,0));
    const struct https_provider *p=ninja_tls_provider();assert(p);
    assert(ninja_tls_readiness()==(no_entropy?NINJA_TLS_ENTROPY_REQUIRED:NINJA_TLS_READY));
    f.server_ctx=SSL_CTX_new(TLS_server_method());assert(f.server_ctx);
    int version=fault==10?TLS1_3_VERSION:TLS1_2_VERSION;
    assert(SSL_CTX_set_min_proto_version(f.server_ctx,version)&&SSL_CTX_set_max_proto_version(f.server_ctx,version));
    assert(SSL_CTX_set_cipher_list(f.server_ctx,rsa?"ECDHE-RSA-AES128-GCM-SHA256":"ECDHE-ECDSA-AES128-GCM-SHA256"));
    assert(SSL_CTX_use_certificate(f.server_ctx,leaf)&&SSL_CTX_use_PrivateKey(f.server_ctx,leaf_key));
    f.server=SSL_new(f.server_ctx);assert(f.server);
    BIO *rb=BIO_new(BIO_s_mem()),*wb=BIO_new(BIO_s_mem());assert(rb&&wb);
    BIO_set_mem_eof_return(rb,-1);BIO_set_mem_eof_return(wb,-1);SSL_set_bio(f.server,rb,wb);SSL_set_accept_state(f.server);
    const struct https_io io={&f,wire_send,wire_recv};
    /* A failed begin must release the singleton before its caller can retry. */
    if(fault==9){
        assert(!p->begin(p->context,"ninja.test",&io));
        assert(ninja_tls_provider()==p);
        no_entropy=0;assert(p->begin(p->context,"ninja.test",&io));
        p->end(p->context);no_entropy=1;
    }
    struct https_session s={0};uint32_t now=0;
    int started=https_start(&s,p,&io,fault==1?"wrong.test":"ninja.test","/CaseSensitive",now,12000);
    if(fault==9)assert(!started);else assert(started);
    for(unsigned i=0;i<2000&&s.begun;i++){
        now+=10;ticks++;server_step(&f);https_poll(&s,now);
        if(fault==8&&i==5)https_cancel(&s);
    }
    assert(!s.begun);
    if(!fault){
        if(s.phase!=HTTPS_DONE)fprintf(stderr,"native TLS phase %d, req %u sent %u received %u\n",s.phase,f.request_len,f.sent,f.received);
        assert(s.phase==HTTPS_DONE&&s.body_len==5&&!memcmp(s.response+s.body_offset,"NINJA",5));
        assert(f.sent&&f.received&&strstr(f.request,"GET /CaseSensitive HTTP/1.0\r\nHost: ninja.test\r\n"));
    }else if(fault==11){
        size_t n;const uint8_t *loc=network_http_location(s.response,s.body_offset,&n);
        assert(s.phase==HTTPS_REDIRECT&&!s.body_len&&loc&&n==5&&!memcmp(loc,"/Next",5));
    }else{
        assert(s.phase==HTTPS_FAILED&&!s.used&&!s.body_len);
        if(fault<=3||fault==6||fault==7||fault==8||fault==9)assert(!f.request_len);
    }
    SSL_free(f.server);SSL_CTX_free(f.server_ctx);OPENSSL_free(dn);
    X509_free(root);X509_free(leaf);EVP_PKEY_free(root_key);EVP_PKEY_free(leaf_key);
}
int main(void){
    for(unsigned f=0;f<=12;f++)run(f,0);
    run(0,1);
    puts("PASS: production BearSSL TLS 1.2 provider with OpenSSL peer, name/trust/time, entropy, close_notify and cancellation");
    return 0;
}
