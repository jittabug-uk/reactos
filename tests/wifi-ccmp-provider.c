#include "wifi-ccmp.h"
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <string.h>
/* Host-only vetted AES-CCM provider. The kernel has no provider yet. */
static int ccmp_seal(void *ctx,const uint8_t key[16],const uint8_t nonce[13],
                     const uint8_t aad[22],const uint8_t *p,size_t n,uint8_t *out,uint8_t tag[8]){
    (void)ctx;EVP_CIPHER_CTX *c=EVP_CIPHER_CTX_new();int l=0,f=0;
    int ok=c&&EVP_EncryptInit_ex(c,EVP_aes_128_ccm(),NULL,NULL,NULL)==1&&
        EVP_CIPHER_CTX_ctrl(c,EVP_CTRL_CCM_SET_IVLEN,13,NULL)==1&&
        EVP_CIPHER_CTX_ctrl(c,EVP_CTRL_CCM_SET_TAG,8,NULL)==1&&
        EVP_EncryptInit_ex(c,NULL,NULL,key,nonce)==1&&
        EVP_EncryptUpdate(c,NULL,&l,NULL,(int)n)==1&&
        EVP_EncryptUpdate(c,NULL,&l,aad,22)==1&&
        EVP_EncryptUpdate(c,out,&l,p,(int)n)==1&&l==(int)n&&
        EVP_EncryptFinal_ex(c,out+l,&f)==1&&f==0&&
        EVP_CIPHER_CTX_ctrl(c,EVP_CTRL_CCM_GET_TAG,8,tag)==1;
    EVP_CIPHER_CTX_free(c);return ok;
}
static int ccmp_open(void *ctx,const uint8_t key[16],const uint8_t nonce[13],
                     const uint8_t aad[22],const uint8_t *p,size_t n,const uint8_t tag[8],uint8_t *out){
    (void)ctx;EVP_CIPHER_CTX *c=EVP_CIPHER_CTX_new();int l=0;
    uint8_t tag_copy[8];memcpy(tag_copy,tag,8);
    int ok=c&&EVP_DecryptInit_ex(c,EVP_aes_128_ccm(),NULL,NULL,NULL)==1&&
        EVP_CIPHER_CTX_ctrl(c,EVP_CTRL_CCM_SET_IVLEN,13,NULL)==1&&
        EVP_CIPHER_CTX_ctrl(c,EVP_CTRL_CCM_SET_TAG,8,tag_copy)==1&&
        EVP_DecryptInit_ex(c,NULL,NULL,key,nonce)==1&&
        EVP_DecryptUpdate(c,NULL,&l,NULL,(int)n)==1&&
        EVP_DecryptUpdate(c,NULL,&l,aad,22)==1&&
        EVP_DecryptUpdate(c,out,&l,p,(int)n)==1&&l==(int)n;
    EVP_CIPHER_CTX_free(c);return ok;
}
const struct wifi_ccmp_crypto ccmp={NULL,ccmp_seal,ccmp_open};
/* Host reference AP for full station lifecycle. Keep hosted OpenSSL
 * declarations separate from lwIP's freestanding compatibility types. */
int wifi_test_wrap(const uint8_t *k,const uint8_t *p,unsigned n,uint8_t *out){
    EVP_CIPHER_CTX *c=EVP_CIPHER_CTX_new();int a=0,b=0,ok=0;
    if(c){
        EVP_CIPHER_CTX_set_flags(c,EVP_CIPHER_CTX_FLAG_WRAP_ALLOW);
        ok=EVP_EncryptInit_ex(c,EVP_aes_128_wrap(),NULL,k,NULL)==1&&
            EVP_EncryptUpdate(c,out,&a,p,(int)n)==1&&
            EVP_EncryptFinal_ex(c,out+a,&b)==1&&a+b==(int)n+8;
        EVP_CIPHER_CTX_free(c);
    }
    return ok;
}
int wifi_test_hmac(const uint8_t *k,const uint8_t *p,unsigned n,uint8_t *out){
    unsigned len=0;return HMAC(EVP_sha1(),k,16,p,n,out,&len)!=NULL&&len==20;
}
