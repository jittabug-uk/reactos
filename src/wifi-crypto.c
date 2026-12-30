/* WPA2 wrappers over the vendored constant-time BearSSL integer
 * implementation. PBKDF2 (RFC 8018) and key unwrap (RFC 3394) limited
 * to the WPA2 wire profile. No custom AES, SHA or CCM primitive. */
#include "wifi-crypto.h"
#include "bearssl.h"
static void wipe(void *p,size_t n){volatile uint8_t *d=p;while(n--)*d++=0;}
static void copy(uint8_t *d,const uint8_t *p,size_t n){while(n--)*d++=*p++;}
static int digest(const br_hmac_key_context *key,const uint8_t *p,unsigned n,uint8_t out[20]){
    br_hmac_context h;
    br_hmac_init(&h,key,20);br_hmac_update(&h,p,n);
    int ok=br_hmac_out(&h,out)==20;
    wipe(&h,sizeof(h));return ok;
}
static int hmac(void *ctx,const uint8_t *key,unsigned kn,const uint8_t *p,unsigned n,uint8_t out[20]){
    (void)ctx;
    if(!out)return 0;
    if(!key||!kn||kn>64||!p||n>WPA2_EAPOL_MAX){wipe(out,20);return 0;}
    br_hmac_key_context k;br_hmac_key_init(&k,&br_sha1_vtable,key,kn);
    int ok=digest(&k,p,n,out);wipe(&k,sizeof(k));
    if(!ok)wipe(out,20);
    return ok;
}
static int pbkdf2(void *ctx,const uint8_t *pw,unsigned pn,const uint8_t *ssid,unsigned sn,uint8_t out[32]){
    (void)ctx;
    if(!out)return 0;
    if(!pw||pn<8||pn>63||!ssid||!sn||sn>32){wipe(out,32);return 0;}
    br_hmac_key_context k;br_hmac_key_init(&k,&br_sha1_vtable,pw,pn);
    uint8_t salt[36]={0},u[20],t[20];
    copy(salt,ssid,sn);int ok=0;
    for(unsigned block=1;block<=2;block++){
        salt[sn+3]=(uint8_t)block;
        if(!digest(&k,salt,sn+4,u))goto done;
        copy(t,u,20);
        for(unsigned i=1;i<4096;i++){
            if(!digest(&k,u,20,u))goto done;
            for(unsigned j=0;j<20;j++)t[j]^=u[j];
        }
        copy(out+(block-1)*20,t,block==1?20:12);
    }
    ok=1;
done:
    wipe(&k,sizeof(k));wipe(salt,sizeof(salt));wipe(u,sizeof(u));wipe(t,sizeof(t));
    if(!ok)wipe(out,32);
    return ok;
}
const struct wpa2_crypto ninja_wpa2_crypto={0,pbkdf2,hmac};
int ninja_aes_unwrap(void *ctx,const uint8_t kek[16],const uint8_t *p,unsigned n,uint8_t *out){
    (void)ctx;
    if(!kek||!p||!out||n<24||n>WPA2_EAPOL_MAX||(n&7u)||p==out)return 0;
    br_aes_ct_cbcdec_keys aes;br_aes_ct_cbcdec_init(&aes,kek,16);
    /* CBC decrypt with all-zero IV and one block equals AES block decryption. */
    uint8_t a[8],r[WPA2_EAPOL_MAX-8],b[16],iv[16];
    copy(a,p,8);copy(r,p+8,n-8);
    unsigned blocks=n/8-1;
    for(unsigned j=6;j>0;j--){
        for(unsigned i=blocks;i>0;i--){
            uint64_t counter=(uint64_t)blocks*(j-1)+i;
            copy(b,a,8);
            for(unsigned x=0;x<8;x++)b[7-x]^=(uint8_t)(counter>>(8*x));
            copy(b+8,r+8*(i-1),8);wipe(iv,sizeof(iv));
            br_aes_ct_cbcdec_run(&aes,iv,b,16);
            copy(a,b,8);copy(r+8*(i-1),b+8,8);
        }
    }
    unsigned diff=0;for(unsigned i=0;i<8;i++)diff|=a[i]^0xa6u;
    int ok=diff==0;
    if(ok)copy(out,r,n-8);else wipe(out,n-8);
    wipe(&aes,sizeof(aes));wipe(a,sizeof(a));wipe(r,sizeof(r));wipe(b,sizeof(b));wipe(iv,sizeof(iv));
    return ok;
}
static int ccm(const uint8_t key[16],const uint8_t nonce[13],const uint8_t aad[22],
    const uint8_t *p,size_t n,uint8_t *out,const uint8_t *input_tag,uint8_t *output_tag,int encrypt){
    if(!key||!nonce||!aad||!p||!out||!n||n>WIFI_NET_MPDU_MAX-24||
       (encrypt?!output_tag:!input_tag))return 0;
    br_aes_ct_ctrcbc_keys aes;br_ccm_context c;
    br_aes_ct_ctrcbc_init(&aes,key,16);br_ccm_init(&c,&aes.vtable);
    int ok=br_ccm_reset(&c,nonce,13,22,n,8);
    if(ok){
        br_ccm_aad_inject(&c,aad,22);br_ccm_flip(&c);
        copy(out,p,n);br_ccm_run(&c,encrypt,out,n);
        ok=encrypt?(br_ccm_get_tag(&c,output_tag)==8):(br_ccm_check_tag(&c,input_tag)==1);
    }
    if(!ok){wipe(out,n);if(encrypt)wipe(output_tag,8);}
    wipe(&c,sizeof(c));wipe(&aes,sizeof(aes));return ok;
}
static int seal(void *ctx,const uint8_t key[16],const uint8_t nonce[13],const uint8_t aad[22],
    const uint8_t *p,size_t n,uint8_t *out,uint8_t tag[8]){
    (void)ctx;return ccm(key,nonce,aad,p,n,out,0,tag,1);
}
static int open(void *ctx,const uint8_t key[16],const uint8_t nonce[13],const uint8_t aad[22],
    const uint8_t *p,size_t n,const uint8_t tag[8],uint8_t *out){
    (void)ctx;return ccm(key,nonce,aad,p,n,out,tag,0,0);
}
const struct wifi_ccmp_crypto ninja_ccmp_crypto={0,seal,open};
