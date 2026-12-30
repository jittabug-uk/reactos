/* Independent narrow IEEE 802.11 CCMP framing, checked against
 * Linux mac80211 wpa.c nonce, AAD and PN layout. AES is delegated to
 * a vetted CCM provider; no kernel provider is connected here. */
#include "wifi-ccmp.h"
static void copy(uint8_t *d,const uint8_t *s,size_t n){while(n--)*d++=*s++;}
static void wipe(uint8_t *p,size_t n){volatile uint8_t *v=p;while(n--)*v++=0;}
static int header(const uint8_t *p){
    unsigned ds=p[1]&3u;
    return p[0]==8&&(ds==1||ds==2)&&(p[1]&~0x7bu)==0&&
        (p[1]&0x40u)&&!(p[22]&15u);
}
static void blocks(const uint8_t *h,uint64_t pn,uint8_t nonce[13],uint8_t aad[22]){
    nonce[0]=0;copy(nonce+1,h+10,6);
    for(unsigned i=0;i<6;i++)nonce[7+i]=(uint8_t)(pn>>(8*(5-i)));
    aad[0]=h[0]&0x8fu;aad[1]=(h[1]&0xc7u)|0x40u;
    copy(aad+2,h+4,18);aad[20]=h[22]&15u;aad[21]=0;
}
static void iv_write(uint8_t *v,uint64_t pn,unsigned kid){
    v[0]=(uint8_t)pn;v[1]=(uint8_t)(pn>>8);v[2]=0;v[3]=(uint8_t)(0x20u|(kid<<6));
    for(unsigned i=0;i<4;i++)v[4+i]=(uint8_t)(pn>>(16+8*i));
}
static uint64_t iv_read(const uint8_t *v){
    uint64_t pn=v[0]|((uint64_t)v[1]<<8);
    for(unsigned i=0;i<4;i++)pn|=(uint64_t)v[4+i]<<(16+8*i);
    return pn;
}
size_t wifi_ccmp_seal(const struct wifi_ccmp_crypto *c,const uint8_t key[16],
    unsigned kid,uint64_t *counter,const uint8_t *p,size_t n,uint8_t *out,size_t cap){
    if(!c||!c->seal||!key||!counter||!p||!out||p==out||kid>3||
       n<32||n>WIFI_NET_MPDU_MAX||cap<n+16||!header(p)||*counter>=WIFI_CCMP_PN_MAX)return 0;
    uint64_t pn=++*counter;
    uint8_t nonce[13],aad[22];blocks(p,pn,nonce,aad);
    copy(out,p,24);iv_write(out+24,pn,kid);
    if(c->seal(c->ctx,key,nonce,aad,p+24,n-24,out+32,out+n+8)!=1){
        wipe(out,n+16);return 0;
    }
    return n+16;
}
size_t wifi_ccmp_open(const struct wifi_ccmp_crypto *c,const uint8_t key[16],
    unsigned kid,uint64_t *counter,const uint8_t *p,size_t n,uint8_t *out,size_t cap){
    if(!c||!c->open||!key||!counter||!p||!out||p==out||kid>3||
       n<48||n>WIFI_CCMP_MAX||cap<n-16||!header(p)||p[26]||
       p[27]!=(uint8_t)(0x20u|(kid<<6)))return 0;
    uint64_t pn=iv_read(p+24);
    if(pn<=*counter)return 0;
    uint8_t nonce[13],aad[22];blocks(p,pn,nonce,aad);
    if(c->open(c->ctx,key,nonce,aad,p+32,n-40,p+n-8,out+24)!=1){
        wipe(out,n-16);return 0;
    }
    copy(out,p,24);*counter=pn;return n-16;
}
