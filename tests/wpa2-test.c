#include "wpa2.h"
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
static const struct wpa2_crypto crypto={NULL,pb,hm};
static const uint8_t rsn[]={1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2};
static const uint8_t ap[]={2,0,0,0,0,1},sta[]={2,0,0,0,0,2};
static uint8_t nonce[32],m1[99],m3[123],m2[WPA2_M2_BYTES];
static void decode(const char *s,uint8_t *out,unsigned n){
    assert(strlen(s)==n*2);
    for(unsigned i=0;i<n;i++){unsigned v;assert(sscanf(s+2*i,"%2x",&v)==1);out[i]=(uint8_t)v;}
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
int main(void){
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
    puts("PASS: strict WPA2-PSK/CCMP profile, PBKDF2 PMK, PTK and M2 vectors, M3 MIC, replay, truncation, peer binding and erasure; no live authentication");
}
