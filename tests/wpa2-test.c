#include "wpa2.h"
#include "wifi-crypto.h"
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
static int pb(void *ctx,const uint8_t *p,unsigned pn,const uint8_t *s,unsigned sn,uint8_t out[32]){
    (void)ctx;return PKCS5_PBKDF2_HMAC_SHA1((const char *)p,(int)pn,s,(int)sn,4096,32,out)==1;
}
static int hm(void *ctx,const uint8_t *k,unsigned kn,const uint8_t *p,unsigned n,uint8_t out[20]){
    unsigned len=0;
    if(ctx&&!--*(unsigned *)ctx){memset(out,0xff,20);return 0;}
    return HMAC(EVP_sha1(),k,(int)kn,p,n,out,&len)!=NULL&&len==20;
}
#define crypto ninja_wpa2_crypto
static const uint8_t rsn[]={1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2};
static const uint8_t ap[]={2,0,0,0,0,1},sta[]={2,0,0,0,0,2};
static uint8_t nonce[32],m1[99],m3[123],m2[WPA2_M2_BYTES];
static void decode(const char *s,uint8_t *out,unsigned n){
    assert(strlen(s)==n*2);
    for(unsigned i=0;i<n;i++){unsigned v;assert(sscanf(s+2*i,"%2x",&v)==1);out[i]=(uint8_t)v;}
}
static void provider_vectors(void){
    uint8_t pass[63],salt[32],a[32],b[32],ha[20],hb[20];
    for(unsigned i=0;i<sizeof(pass);i++)pass[i]=(uint8_t)('!'+i);
    for(unsigned i=0;i<sizeof(salt);i++)salt[i]=(uint8_t)i;
    assert(pb(NULL,pass,sizeof(pass),salt,sizeof(salt),a));
    assert(crypto.pbkdf2_sha1(NULL,pass,sizeof(pass),salt,sizeof(salt),b)&&!memcmp(a,b,32));
    assert(hm(NULL,pass,sizeof(pass),salt,sizeof(salt),ha));
    assert(crypto.hmac_sha1(NULL,pass,sizeof(pass),salt,sizeof(salt),hb)&&!memcmp(ha,hb,20));
    assert(!crypto.pbkdf2_sha1(NULL,pass,7,salt,sizeof(salt),b)&&!memcmp(b,(uint8_t[32]){0},32));
    puts("PASS: kernel BearSSL WPA2 PBKDF2/HMAC cross-provider vectors");
}
static void cleared(const struct wpa2_session *s,enum wpa2_phase phase){
    struct wpa2_session expect={0};expect.phase=phase;
    assert(!memcmp(s,&expect,sizeof(expect)));
}
static void setup(struct wpa2_session *s){
    wpa2_clear(s);
    assert(wpa2_begin(s,&crypto,rsn,sizeof(rsn),(const uint8_t *)"IEEE",4,
               (const uint8_t *)"password",8,ap,sta,nonce));
}
static void ready(struct wpa2_session *s){
    setup(s);assert(wpa2_m1(s,&crypto,ap,sta,m1,sizeof(m1),m2));assert(s->phase==WPA2_WAIT_M3);
}
/* Real AES-128 key wrap/unwrap via OpenSSL's host-only provider. */
static int wrap128(int enc,const uint8_t k[16],const uint8_t *in,unsigned n,uint8_t *out){
    EVP_CIPHER_CTX *c=EVP_CIPHER_CTX_new();int a=0,b=0,ok=0;
    if(c){
        EVP_CIPHER_CTX_set_flags(c,EVP_CIPHER_CTX_FLAG_WRAP_ALLOW);
        ok=EVP_CipherInit_ex(c,EVP_aes_128_wrap(),NULL,k,NULL,enc)==1&&
           EVP_CipherUpdate(c,out,&a,in,(int)n)==1&&EVP_CipherFinal_ex(c,out+a,&b)==1&&
           a+b==(int)n+(enc?8:-8);
        EVP_CIPHER_CTX_free(c);
    }
    return ok;
}
enum key_fault { KEY_OK,KEY_GUARD,KEY_UNWRAP,KEY_STAGE,KEY_STAGE_GUARD,
    KEY_SEND,KEY_SEND_GUARD,KEY_OPEN,KEY_REVOKE,KEY_M4_MIC };
struct key_model {
    unsigned fault,guards,unwraps,stages,sends,opens,revokes,port,installed;
    uint64_t generation;
    uint8_t tk[16],gtk[16],expected_tk[16],expected_kck[16],expected_gtk[16],last_tk[16];
    unsigned reused;
};
static int unwrap_key(void *ctx,const uint8_t k[16],const uint8_t *in,unsigned len,uint8_t *out){
    struct key_model *m=ctx;m->unwraps++;
    return m->fault!=KEY_UNWRAP&&ninja_aes_unwrap(NULL,k,in,len,out);
}
static int key_guard(void *ctx,uint64_t g,const uint8_t *a,const uint8_t *s){
    struct key_model *m=ctx;m->guards++;
    assert(!m->port&&g>0&&!memcmp(a,ap,6)&&!memcmp(s,sta,6));
    return m->fault!=KEY_GUARD&&!(m->fault==KEY_STAGE_GUARD&&m->stages)&&
           !(m->fault==KEY_SEND_GUARD&&m->sends);
}
static int key_stage(void *ctx,uint64_t g,const uint8_t *tk,const uint8_t *gtk,
                     unsigned idx,const uint8_t *rsc){
    struct key_model *m=ctx;static const uint8_t initial[]={0x12,0x34,0x56,0,0,0};
    assert(!m->port&&!m->installed&&g>m->generation&&idx==2&&!memcmp(rsc,initial,6));
    assert(!memcmp(tk,m->expected_tk,16)&&!memcmp(gtk,m->expected_gtk,16));
    /* Fixture only: actual backend retains a protected fingerprint, not raw TK. */
    if(m->stages&&!memcmp(tk,m->last_tk,16)){m->reused++;return 0;}
    memcpy(m->last_tk,tk,16);m->generation=g;m->stages++;m->installed=1;
    memcpy(m->tk,tk,16);memcpy(m->gtk,gtk,16);
    return m->fault!=KEY_STAGE;
}
static int key_send(void *ctx,uint64_t g,const uint8_t *p,unsigned n){
    struct key_model *m=ctx;uint8_t copy[WPA2_M4_BYTES],digest[20];
    assert(g==m->generation&&m->installed&&!m->port&&n==sizeof(copy));
    assert(p[0]==2&&p[1]==3&&p[2]==0&&p[3]==95&&p[4]==2&&p[5]==3&&p[6]==10);
    assert(p[7]==0&&p[8]==0&&p[16]==2&&p[97]==0&&p[98]==0);
    for(unsigned i=9;i<16;i++)assert(!p[i]);
    for(unsigned i=17;i<81;i++)assert(!p[i]);
    memcpy(copy,p,n);memset(copy+81,0,16);
    assert(hm(NULL,m->expected_kck,16,copy,n,digest)&&!memcmp(digest,p+81,16));
    m->sends++;
    return m->fault!=KEY_SEND&&m->fault!=KEY_REVOKE;
}
static int key_open(void *ctx,uint64_t g){
    struct key_model *m=ctx;assert(g==m->generation&&m->installed&&!m->port&&m->sends);
    m->opens++;m->port=1;return m->fault!=KEY_OPEN;
}
static int key_revoke(void *ctx,uint64_t g){
    struct key_model *m=ctx;m->revokes++;assert(g>=m->generation);
    m->port=0;
    if(m->fault==KEY_REVOKE)return 0;
    memset(m->tk,0,16);memset(m->gtk,0,16);m->installed=0;
    return 1;
}
static void sign_m3(struct wpa2_session *s,uint8_t *p,unsigned n){
    uint8_t digest[20];memset(p+81,0,16);
    assert(hm(NULL,s->ptk,16,p,n,digest));memcpy(p+81,digest,16);
}
/* 20 byte RSN IE + 24 byte GTK KDE + four padding bytes. */
#define TEST_WRAPPED_M3 155u
static void wrapped_m3(struct wpa2_session *s,struct key_model *m,uint8_t p[TEST_WRAPPED_M3],unsigned malformed){
    uint8_t data[48]={48,18};memcpy(data+2,rsn,18);
    data[20]=221;data[21]=22;data[22]=0;data[23]=15;data[24]=172;data[25]=1;
    data[26]=2;data[27]=0;data[44]=221;
    for(unsigned i=0;i<16;i++)data[28+i]=(uint8_t)(0xa0+i);
    memcpy(m->expected_gtk,data+28,16);memcpy(m->expected_tk,s->ptk+32,16);
    memcpy(m->expected_kck,s->ptk,16);
    if(malformed==1)data[2]^=1; /* changed association RSN */
    if(malformed==2)data[26]|=4; /* GTK TX bit */
    if(malformed==3)data[27]=1; /* reserved */
    if(malformed==4)data[21]=23; /* malformed KDE */
    if(malformed==5)data[45]=1; /* malformed padding */
    if(malformed==6)data[25]=2; /* unknown KDE */
    if(malformed==7)data[20]=48; /* duplicate RSN */
    memcpy(p,m3,99);p[3]=TEST_WRAPPED_M3-4;p[98]=56;
    p[65]=0x12;p[66]=0x34;p[67]=0x56;
    assert(wrap128(1,s->ptk+16,data,48,p+99));
    if(malformed==8)p[110]^=1; /* valid outer MIC, invalid RFC3394 integrity */
    if(malformed==9)p[71]=1; /* invalid reserved RSC bytes */
    if(malformed==10)p[16]=1; /* replay */
    sign_m3(s,p,TEST_WRAPPED_M3);
    if(malformed==11)p[81]^=1;
}
static void install_tests(void){
    uint8_t k[16],plain[16],wrapped[24],expected[24],out[16];
    decode("000102030405060708090a0b0c0d0e0f",k,16);
    decode("00112233445566778899aabbccddeeff",plain,16);
    decode("1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5",expected,24);
    assert(wrap128(1,k,plain,16,wrapped)&&!memcmp(expected,wrapped,24));
    assert(wrap128(0,k,wrapped,24,out)&&!memcmp(plain,out,16));
    assert(ninja_aes_unwrap(NULL,k,wrapped,24,out)&&!memcmp(plain,out,16));
    wrapped[0]^=1;assert(!wrap128(0,k,wrapped,24,out));
    assert(!ninja_aes_unwrap(NULL,k,wrapped,24,out)&&!memcmp(out,(uint8_t[16]){0},16));
    for(unsigned failure=KEY_OK;failure<=KEY_M4_MIC;failure++){
        struct wpa2_session s={0};struct wpa2_keys keys={0};
        struct key_model m={.fault=failure};
        struct wpa2_key_io io={&m,unwrap_key,key_guard,key_stage,key_send,key_open,key_revoke};
        uint8_t p[TEST_WRAPPED_M3];ready(&s);wrapped_m3(&s,&m,p,0);
        unsigned count=2;struct wpa2_crypto broken={&count,pb,hm};
        int ok=wpa2_install_m3(&s,failure==KEY_M4_MIC?&broken:&crypto,&keys,&io,7,ap,sta,p,sizeof(p));
        if(failure==KEY_OK){
            assert(ok&&keys.phase==WPA2_KEYS_READY&&m.port&&m.stages==1&&m.sends==1&&m.opens==1);
            cleared(&s,WPA2_KEYS_MODELED);
            /* Duplicate and new M3 cannot touch live counters or keys. */
            assert(!wpa2_install_m3(&s,&crypto,&keys,&io,7,ap,sta,p,sizeof(p)));
            assert(m.port&&m.stages==1&&m.opens==1&&m.revokes==0);
            assert(wpa2_keys_disconnect(&keys)&&keys.generation==7&&!m.port&&!m.installed);
            ready(&s);assert(!wpa2_install_m3(&s,&crypto,&keys,&io,7,ap,sta,p,sizeof(p)));
            assert(m.stages==1);
            ready(&s);wrapped_m3(&s,&m,p,0);
            assert(!wpa2_install_m3(&s,&crypto,&keys,&io,8,ap,sta,p,sizeof(p)));
            assert(m.reused==1&&m.stages==1&&keys.generation==8&&!m.port);
            nonce[0]^=0x80;ready(&s);nonce[0]^=0x80;wrapped_m3(&s,&m,p,0);
            assert(wpa2_install_m3(&s,&crypto,&keys,&io,9,ap,sta,p,sizeof(p)));
            assert(m.stages==2&&m.port&&wpa2_keys_disconnect(&keys));
        }else{
            assert(!ok&&!m.port);cleared(&s,WPA2_FAILED);
            if(failure==KEY_GUARD){assert(!m.unwraps&&!m.stages&&!m.revokes);}
            else if(failure==KEY_REVOKE){
                assert(keys.phase==WPA2_KEYS_QUARANTINED&&m.installed);
                ready(&s);assert(!wpa2_install_m3(&s,&crypto,&keys,&io,8,ap,sta,p,sizeof(p)));
                m.fault=KEY_OK;assert(wpa2_keys_disconnect(&keys)&&!m.installed);
            }else{assert(keys.phase==WPA2_KEYS_CLOSED&&m.revokes==1&&!m.installed);}
            if(failure==KEY_UNWRAP||failure==KEY_M4_MIC)assert(!m.stages);
            for(unsigned i=0;i<16;i++)assert(!m.tk[i]&&!m.gtk[i]);
        }
    }
    for(unsigned malformed=1;malformed<=11;malformed++){
        struct wpa2_session s={0};struct wpa2_keys keys={0};struct key_model m={0};
        struct wpa2_key_io io={&m,unwrap_key,key_guard,key_stage,key_send,key_open,key_revoke};
        uint8_t p[TEST_WRAPPED_M3];ready(&s);wrapped_m3(&s,&m,p,malformed);
        assert(!wpa2_install_m3(&s,&crypto,&keys,&io,1,ap,sta,p,sizeof(p)));
        assert(!m.stages&&!m.opens&&!m.port);cleared(&s,WPA2_FAILED);
    }
    puts("PASS: RFC3394 AES wrap vector, exact GTK/RSC and M4 MIC, one-shot key install, replay refusal, malformed KDE and rollback/quarantine");
}
enum join_fault { JOIN_OK,JOIN_NO_ACK,JOIN_AUTH_DENIED,JOIN_ASSOC_DENIED,
    JOIN_BAD_AID,JOIN_FOREIGN,JOIN_BAD_FCS,JOIN_TIMEOUT,JOIN_GUARD,JOIN_ABORT_FAIL,
    JOIN_BAD_RATES,JOIN_RSN_CHANGE };
struct join_model {
    unsigned fault,sends,reads,waits,aborts;
    struct wpa2_join_peer peer;
};
static unsigned jc(uint8_t *f,unsigned n){
    uint32_t c=UINT32_MAX;
    for(unsigned i=0;i<n;i++){c^=f[i];for(unsigned k=0;k<8;k++)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}
    c=~c;for(unsigned i=0;i<4;i++)f[n+i]=(uint8_t)(c>>(8*i));return n+4;
}
static void jhead(uint8_t *f,const struct wpa2_join_peer *p,unsigned fc){
    memset(f,0,128);f[0]=(uint8_t)fc;
    if(fc==0x80)memset(f+4,255,6);else memcpy(f+4,p->station,6);
    memcpy(f+10,p->ap,6);memcpy(f+16,p->ap,6);
}
static unsigned jbeacon(uint8_t *f,const struct wpa2_join_peer *p){
    jhead(f,p,0x80);f[34]=0x11;
    unsigned n=36;f[n++]=0;f[n++]=p->ssid_len;memcpy(f+n,p->ssid,p->ssid_len);n+=p->ssid_len;
    f[n++]=1;f[n++]=4;f[n++]=0x82;f[n++]=0x84;f[n++]=0x8c;f[n++]=24;
    f[n++]=3;f[n++]=1;f[n++]=p->channel;
    f[n++]=48;f[n++]=18;memcpy(f+n,rsn,18);n+=18;return jc(f,n);
}
static int jg(void *a,uint64_t g,const struct wpa2_join_peer *p){
    struct join_model *m=a;assert(g>0&&!memcmp(p,&m->peer,sizeof(*p)));
    return !(m->fault==JOIN_GUARD&&m->sends);
}
static int js(void *a,uint64_t g,const uint8_t *f,unsigned n){
    struct join_model *m=a;assert(g>0&&m->sends<2);
    assert(!memcmp(f+4,m->peer.ap,6)&&!memcmp(f+10,m->peer.station,6)&&!memcmp(f+16,m->peer.ap,6));
    if(!m->sends){assert(n==30&&f[0]==0xb0&&f[24]==0&&f[26]==1&&f[28]==0&&f[22]==0x20);}
    else{
        assert(f[0]==0&&f[22]==0x30&&f[24]==0x11&&f[26]==1&&f[28]==0&&f[29]==4);
        assert(!memcmp(f+30,"IEEE",4)&&f[34]==1&&f[35]==4&&f[38]==0x8c);
        assert(n==62&&f[40]==48&&f[41]==20&&!memcmp(f+42,rsn,18)&&!f[60]&&!f[61]);
    }
    m->sends++;return m->fault!=JOIN_NO_ACK;
}
static int jr(void *a,uint64_t g,uint8_t *f,unsigned cap){
    struct join_model *m=a;assert(g>0&&cap>=128&&m->sends>0);
    m->reads++;
    if(m->fault==JOIN_TIMEOUT||m->fault==JOIN_ABORT_FAIL)return 0;
    if(m->sends==1){
        jhead(f,&m->peer,0xb0);f[26]=2;if(m->fault==JOIN_AUTH_DENIED)f[28]=13;
        if(m->fault==JOIN_FOREIGN)f[10]^=4;
        unsigned n=jc(f,30);if(m->fault==JOIN_BAD_FCS)f[n-1]^=1;return (int)n;
    }
    jhead(f,&m->peer,0x10);f[24]=0x11;f[28]=7;f[29]=0xc0;
    if(m->fault==JOIN_ASSOC_DENIED)f[26]=17;
    if(m->fault==JOIN_BAD_AID)f[29]=0;
    f[30]=1;f[31]=4;f[32]=0x82;f[33]=0x84;f[34]=0x8c;f[35]=24;
    if(m->fault==JOIN_BAD_RATES)f[35]=0xff;
    if(m->fault==JOIN_RSN_CHANGE){
        f[36]=48;f[37]=20;memcpy(f+38,rsn,18);f[56]=0;f[57]=0;return (int)jc(f,58);
    }
    return (int)jc(f,36);
}
static int jw(void *a){struct join_model *m=a;m->waits++;return 1;}
static int ja(void *a,uint64_t g){
    struct join_model *m=a;assert(g>0);m->aborts++;return m->fault!=JOIN_ABORT_FAIL;
}
static void join_exchange(void){
    for(unsigned fault=JOIN_OK;fault<=JOIN_RSN_CHANGE;fault++){
        struct join_model m={.fault=fault,.peer={.ap={2,0,0,0,0,1},.station={2,0,0,0,0,2},
            .ssid={'I','E','E','E'},.ssid_len=4,.channel=6}};
        struct wpa2_join j={0};
        struct wpa2_join_io o={&m,jg,js,jr,jw,ja};
        uint8_t beacon[128];unsigned n=jbeacon(beacon,&m.peer);
        assert(!wpa2_join_run(&j,&o,1,&m.peer,beacon,n-1,2)&&!m.sends);
        int ok=wpa2_join_run(&j,&o,1,&m.peer,beacon,n,2);
        if(fault==JOIN_OK){
            assert(ok&&j.phase==WPA2_JOIN_ACCEPTED&&j.aid==7&&j.ap_rsn_len==18&&m.sends==2&&!m.aborts);
            assert(!wpa2_join_run(&j,&o,2,&m.peer,beacon,n,2));
            struct wpa2_join_io other=o;
            assert(!wpa2_join_disconnect(&j,&other));
            assert(wpa2_join_disconnect(&j,&o)&&j.phase==WPA2_JOIN_IDLE&&m.aborts==1);
        }else{
            assert(!ok&&m.aborts==1&&!j.aid&&!j.ap_rsn_len);
            assert(j.phase==(fault==JOIN_ABORT_FAIL?WPA2_JOIN_QUARANTINED:WPA2_JOIN_FAILED));
            if(fault==JOIN_FOREIGN||fault==JOIN_TIMEOUT||fault==JOIN_ABORT_FAIL)
                assert(m.reads==WPA2_JOIN_POLLS&&m.waits==WPA2_JOIN_POLLS);
        }
        assert(j.generation==1&&!wpa2_join_run(&j,&o,1,&m.peer,beacon,n,2));
    }
    puts("PASS: WPA2 management association, exact requests, peer/FCS/AID, timeout, downgrade and teardown fixtures; no live RF");
}
enum connect_fault { CONNECT_OK,CONNECT_NONCE,CONNECT_M1_TIMEOUT,CONNECT_FOREIGN,
    CONNECT_FCS,CONNECT_M2_FAIL,CONNECT_M3_TIMEOUT,CONNECT_MIC,CONNECT_GUARD,
    CONNECT_REVOKE,CONNECT_ABORT };
struct connect_model {
    struct join_model join;
    struct key_model keys;
    uint8_t m3[TEST_WRAPPED_M3];
    unsigned fault,sends,reads,waits;
};
static int cg(void *a,uint64_t g,const struct wpa2_join_peer *p){
    struct connect_model *m=a;
    assert(g==1&&m->join.sends==2&&!m->keys.port&&!memcmp(p,&m->join.peer,sizeof(*p)));
    return !(m->fault==CONNECT_GUARD&&m->sends);
}
static int cn(void *a,uint64_t g,uint8_t n[32]){
    struct connect_model *m=a;assert(g==1&&!m->join.sends);
    memcpy(n,nonce,32);return m->fault!=CONNECT_NONCE;
}
static int cr(void *a,uint64_t g,uint8_t *f,unsigned cap){
    struct connect_model *m=a;assert(g==1&&cap>=TEST_WRAPPED_M3+36&&!m->keys.port);
    m->reads++;
    if((!m->sends&&m->fault==CONNECT_M1_TIMEOUT)||(m->sends&&m->fault==CONNECT_M3_TIMEOUT))return 0;
    unsigned n=m->sends?TEST_WRAPPED_M3:sizeof(m1);
    memset(f,0,n+36);f[0]=8;f[1]=2;
    memcpy(f+4,sta,6);memcpy(f+10,ap,6);memcpy(f+16,ap,6);
    memcpy(f+24,(uint8_t[]){0xaa,0xaa,3,0,0,0,0x88,0x8e},8);
    memcpy(f+32,m->sends?m->m3:m1,n);
    if(m->fault==CONNECT_FOREIGN)f[10]^=4;
    if(m->sends&&m->fault==CONNECT_MIC)f[32+81]^=1;
    n=jc(f,n+32);
    if(m->fault==CONNECT_FCS)f[n-1]^=1;
    return (int)n;
}
static int cs(void *a,uint64_t g,const uint8_t *p,unsigned n){
    struct connect_model *m=a;assert(g==1&&!m->sends&&!m->keys.port&&n==sizeof(m2)&&!memcmp(p,m2,n));
    m->sends++;return m->fault!=CONNECT_M2_FAIL;
}
static int cw(void *a){struct connect_model *m=a;m->waits++;return 1;}
static int ca(void *a,uint64_t g){
    struct connect_model *m=a;assert(!m->keys.port);
    return ja(&m->join,g)&&m->fault!=CONNECT_ABORT;
}
static int cjg(void *a,uint64_t g,const struct wpa2_join_peer *p){return jg(&((struct connect_model *)a)->join,g,p);}
static int cjs(void *a,uint64_t g,const uint8_t *f,unsigned n){return js(&((struct connect_model *)a)->join,g,f,n);}
static int cjr(void *a,uint64_t g,uint8_t *f,unsigned n){return jr(&((struct connect_model *)a)->join,g,f,n);}
static int cjw(void *a){return jw(&((struct connect_model *)a)->join);}
static void connect_exchange(void){
    for(unsigned fault=CONNECT_OK;fault<=CONNECT_ABORT;fault++){
        struct connect_model m={.fault=fault,.join={.peer={.ap={2,0,0,0,0,1},.station={2,0,0,0,0,2},
            .ssid={'I','E','E','E'},.ssid_len=4,.channel=6}}};
        struct wpa2_connection c={0};
        struct wpa2_join_io j={&m,cjg,cjs,cjr,cjw,ca};
        struct wpa2_key_io k={&m.keys,unwrap_key,key_guard,key_stage,key_send,key_open,key_revoke};
        struct wpa2_eapol_io o={&m,cg,cn,cr,cs,cw};
        struct wpa2_session s={0};ready(&s);wrapped_m3(&s,&m.keys,m.m3,0);wpa2_clear(&s);
        if(fault==CONNECT_REVOKE)m.keys.fault=KEY_REVOKE;
        if(fault==CONNECT_ABORT)m.keys.fault=KEY_SEND;
        uint8_t b[128];unsigned n=jbeacon(b,&m.join.peer);
        int ok=wpa2_connect(&c,&crypto,&j,&k,&o,1,&m.join.peer,b,n,2,(const uint8_t *)"password",8);
        if(fault==CONNECT_OK){
            assert(ok&&c.phase==WPA2_CONNECT_SECURE&&m.keys.port&&m.sends==1&&m.keys.sends==1);
            assert(!wpa2_connect(&c,&crypto,&j,&k,&o,2,&m.join.peer,b,n,2,(const uint8_t *)"password",8));
            assert(wpa2_connect_stop(&c)&&c.phase==WPA2_CONNECT_IDLE&&!m.keys.port&&!m.keys.installed&&m.join.aborts==1);
        }else{
            assert(!ok&&!m.keys.port);
            assert(c.phase==((fault==CONNECT_REVOKE||fault==CONNECT_ABORT)?WPA2_CONNECT_QUARANTINED:WPA2_CONNECT_FAILED));
            assert(m.join.aborts==(fault!=CONNECT_NONCE));
            if(fault==CONNECT_NONCE)assert(!m.join.sends);
            if(fault==CONNECT_M1_TIMEOUT||fault==CONNECT_FOREIGN||fault==CONNECT_M3_TIMEOUT)
                assert(m.waits==WPA2_CONNECT_POLLS);
            if(fault==CONNECT_REVOKE||fault==CONNECT_ABORT)assert(!wpa2_connect_stop(&c));
        }
        assert(c.generation==1&&!wpa2_connect(&c,&crypto,&j,&k,&o,1,&m.join.peer,b,n,2,(const uint8_t *)"password",8));
    }
    puts("PASS: bounded WPA2 connection coordinator, association through M4/port, nonce and RX refusal, timeout, rollback and quarantine; simulated transport only");
}
int main(void){
    provider_vectors();
    join_exchange();
    uint8_t pmk[32],expected[48],ie[26]={0};memcpy(ie,rsn,18);
    assert(wpa2_rsn_profile(ie,18)&&wpa2_rsn_profile(ie,20)&&wpa2_rsn_profile(ie,22));
    ie[18]=0x80;ie[23]=15; /* wrong BIP selector */
    assert(!wpa2_rsn_profile(ie,26));ie[23]=0;ie[24]=172;ie[25]=6;ie[23]=15;
    assert(wpa2_rsn_profile(ie,26));
    ie[18]=0xc0;assert(!wpa2_rsn_profile(ie,26));ie[18]=0;
    for(unsigned i=0;i<18;i++){ie[i]^=1;assert(!wpa2_rsn_profile(ie,18));ie[i]^=1;}
    for(unsigned i=0;i<18;i++)assert(!wpa2_rsn_profile(ie,i));
    assert(wpa2_pmk(&crypto,(const uint8_t *)"password",8,(const uint8_t *)"IEEE",4,pmk));
    decode("f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e",expected,32);
    assert(!memcmp(pmk,expected,32));
    assert(wpa2_pmk(NULL,(const uint8_t *)"f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e",64,(const uint8_t *)"IEEE",4,pmk));
    assert(!memcmp(pmk,expected,32));
    assert(!wpa2_pmk(&crypto,(const uint8_t *)"short",5,(const uint8_t *)"IEEE",4,pmk));
    for(unsigned i=0;i<32;i++)assert(!pmk[i]);
    m1[0]=2;m1[1]=3;m1[3]=95;m1[4]=2;m1[6]=0x8a;m1[8]=16;m1[16]=1;
    for(unsigned i=0;i<32;i++){m1[17+i]=(uint8_t)(i+1);nonce[i]=(uint8_t)(i+33);}
    /* Independently generated Python hashlib/hmac fixtures; M3 ciphertext
     * is synthetic bytes, not a valid wrapped GTK. MIC proof is not auth completion. */
    decode("020300770213ca001000000000000000020102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f200000000000000000000000000000000000000000000000000000000000000000ff48e78fc3da313349a6e84a88738fbf0018000102030405060708090a0b0c0d0e0f1011121314151617",m3,sizeof(m3));
    struct wpa2_session s={0};ready(&s);
    decode("ba8ad372b788b4cb75a2b24ec22f844415153194ca32787fb98c121eac34d0bd8afc21315ecacc25a38f2cde8af379fc",expected,48);
    assert(!memcmp(s.ptk,expected,48));
    for(unsigned i=0;i<32;i++)assert(!s.pmk[i]);
    uint8_t want[WPA2_M2_BYTES];
    decode("0203007502010a000000000000000000012122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f400000000000000000000000000000000000000000000000000000000000000000225cd7a534983edf5aea84e5cce29717001630140100000fac040100000fac040100000fac020000",want,sizeof(want));
    assert(!memcmp(m2,want,sizeof(want)));
    assert(wpa2_m3(&s,&crypto,ap,sta,m3,sizeof(m3)));cleared(&s,WPA2_M3_MIC_OK);
    assert(!wpa2_m3(&s,&crypto,ap,sta,m3,sizeof(m3)));cleared(&s,WPA2_FAILED);
    /* Every byte of signed M3 is covered by structural checks or MIC. */
    for(unsigned i=0;i<sizeof(m3);i++){
        ready(&s);m3[i]^=1;assert(!wpa2_m3(&s,&crypto,ap,sta,m3,sizeof(m3)));m3[i]^=1;cleared(&s,WPA2_FAILED);
    }
    for(unsigned n=0;n<sizeof(m3);n++){ready(&s);assert(!wpa2_m3(&s,&crypto,ap,sta,m3,n));cleared(&s,WPA2_FAILED);}
    for(unsigned n=0;n<sizeof(m1);n++){setup(&s);assert(!wpa2_m1(&s,&crypto,ap,sta,m1,n,m2));cleared(&s,WPA2_FAILED);}
    ready(&s);assert(!wpa2_m1(&s,&crypto,ap,sta,m1,sizeof(m1),m2));cleared(&s,WPA2_FAILED);
    setup(&s);assert(!wpa2_m1(&s,&crypto,sta,ap,m1,sizeof(m1),m2));cleared(&s,WPA2_FAILED);
    /* MIC-valid but stale counter and changed ANonce must still fail. */
    for(unsigned off=16;off<=17;off++){
        uint8_t frame[sizeof(m3)],digest[20];ready(&s);memcpy(frame,m3,sizeof(frame));
        frame[off]=0;memset(frame+81,0,16);
        assert(hm(NULL,s.ptk,16,frame,sizeof(frame),digest));memcpy(frame+81,digest,16);
        assert(!wpa2_m3(&s,&crypto,ap,sta,frame,sizeof(frame)));cleared(&s,WPA2_FAILED);
    }
    for(unsigned i=1;i<=4;i++){
        unsigned count=i;struct wpa2_crypto broken={&count,pb,hm};setup(&s);
        assert(!wpa2_m1(&s,&broken,ap,sta,m1,sizeof(m1),m2));cleared(&s,WPA2_FAILED);
        for(unsigned j=0;j<sizeof(m2);j++)assert(!m2[j]);
    }
    ready(&s);wpa2_clear(&s);cleared(&s,WPA2_IDLE);
    install_tests();
    connect_exchange();
    puts("PASS: strict WPA2-PSK/CCMP profile, PBKDF2 PMK, PTK and M2 vectors, M3 MIC, replay, truncation, peer binding and erasure; no live authentication");
}
