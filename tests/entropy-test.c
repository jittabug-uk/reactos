#include "entropy.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct fixture {unsigned seed,rand,fail,repeat,partial;};
static int word(void *ctx,unsigned kind,uint64_t *out){
    struct fixture *f=ctx;
    unsigned n=kind==NINJA_RNG_RDSEED?++f->seed:++f->rand;
    if(f->fail&kind)return 0;
    if(f->partial&&kind==NINJA_RNG_RDSEED&&n>1)return 0;
    *out=UINT64_C(0x0102030405060708)+(f->repeat?0:n);
    return 1;
}
static void hexdecode(const char *s,uint8_t *p,unsigned n){
    for(unsigned i=0;i<n;i++){unsigned v;assert(sscanf(s+i*2,"%2x",&v)==1);p[i]=(uint8_t)v;}
}
int main(void){
    uint8_t out[32],expected[32],zero[32]={0};
    struct fixture f={0};
    memset(out,0xff,32);assert(!ninja_entropy_collect(0,&f,word,out,32)&&!memcmp(out,zero,32)&&!f.seed&&!f.rand);
    assert(ninja_entropy_collect(NINJA_RNG_RDSEED|NINJA_RNG_RDRAND,&f,word,out,32)&&f.seed==4&&!f.rand&&out[0]==9);
    f=(struct fixture){.partial=1};assert(ninja_entropy_collect(3,&f,word,out,32)&&f.seed==65&&f.rand==4&&out[0]==9);
    f=(struct fixture){.fail=3};assert(!ninja_entropy_collect(3,&f,word,out,32)&&f.seed==64&&f.rand==10&&!memcmp(out,zero,32));
    f=(struct fixture){.repeat=1};assert(!ninja_entropy_collect(3,&f,word,out,32)&&f.seed==2&&f.rand==2&&!memcmp(out,zero,32));
    assert(!ninja_entropy_collect(3,&f,word,out,NINJA_ENTROPY_MAX+1));
    char bad[96],seed[96];memset(bad,'0',96);
    assert(!ninja_entropy_seed_hex(bad,96)&&!memcmp(bad,(char[96]){0},96));
    memset(bad,'g',96);assert(!ninja_entropy_seed_hex(bad,96)&&!memcmp(bad,(char[96]){0},96));
    memset(bad,'a',96);assert(!ninja_entropy_seed_hex(bad,96)&&!memcmp(bad,(char[96]){0},96));
    static const char digits[]="0123456789abcdef";
    for(unsigned i=0;i<48;i++){seed[2*i]=digits[(i+1)>>4];seed[2*i+1]=digits[(i+1)&15];}
    memcpy(bad,seed,96);assert(!ninja_entropy_seed_hex(bad,95)&&!memcmp(bad,(char[95]){0},95));
    assert(ninja_entropy_seed_hex(seed,96)&&!memcmp(seed,(char[96]){0},96));
    assert(ninja_entropy_sources()&NINJA_RNG_EXTERNAL);
    assert(!ninja_entropy_nonce(0,0,out)&&!memcmp(out,zero,32));
    hexdecode("c7ff15b9689a1d1267674bd41127f3a6a88c1ed158eeda216e3cce84ce455edb",expected,32);
    assert(ninja_entropy_nonce(0,1,out)&&!memcmp(out,expected,32));
    hexdecode("81874de5750653355837d534e727ebf2906fcb5ca965e27e0408ca19a1ea085a",expected,32);
    assert(ninja_entropy_nonce(0,2,out)&&!memcmp(out,expected,32));
    memset(bad,'f',96);assert(!ninja_entropy_seed_hex(bad,96)&&!memcmp(bad,(char[96]){0},96));
    for(unsigned i=2;i<NINJA_ENTROPY_LIMIT;i++)assert(ninja_entropy_fill(out,32));
    assert(!(ninja_entropy_sources()&NINJA_RNG_EXTERNAL));ninja_entropy_forget();
    puts("PASS: bounded CPU RNG retries and failure wipe, external SHA256 HMAC_DRBG reference vectors, one-time seed and exhaustion");
    return 0;
}
