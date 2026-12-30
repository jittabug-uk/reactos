/* Intel DRNG software implementation guide, CPUID leaf 1 ECX[30] and
 * leaf 7 EBX[18]. Bounded retries, no CPU instruction without support.
 * Direct hardware random output or vetted BearSSL SHA256 HMAC_DRBG
 * seeded externally. Never use time, counters or the lwIP PRNG. */
#include "entropy.h"
#include "bearssl.h"
static br_hmac_drbg_context drbg;
static unsigned imported,remaining;
static void wipe(void *p,size_t n){volatile uint8_t *d=p;while(n--)*d++=0;}
static unsigned features(void){
    uint32_t a,b,c,d,top;
    __asm__ volatile("cpuid":"=a"(top),"=b"(b),"=c"(c),"=d"(d):"a"(0),"c"(0));
    unsigned f=0;
    if(top>=1){
        __asm__ volatile("cpuid":"=a"(a),"=b"(b),"=c"(c),"=d"(d):"a"(1),"c"(0));
        if(c&(1u<<30))f|=NINJA_RNG_RDRAND;
    }
    if(top>=7){
        __asm__ volatile("cpuid":"=a"(a),"=b"(b),"=c"(c),"=d"(d):"a"(7),"c"(0));
        if(b&(1u<<18))f|=NINJA_RNG_RDSEED;
    }
    return f;
}
static int cpu_word(void *ctx,unsigned kind,uint64_t *out){
    (void)ctx;unsigned char ok;uint64_t v;
    if(kind==NINJA_RNG_RDSEED)__asm__ volatile("rdseed %0; setc %1":"=r"(v),"=qm"(ok)::"cc");
    else if(kind==NINJA_RNG_RDRAND)__asm__ volatile("rdrand %0; setc %1":"=r"(v),"=qm"(ok)::"cc");
    else return 0;
    *out=ok?v:0;
    if(!ok)__asm__ volatile("pause");
    return ok;
}
static int collect_one(unsigned kind,void *ctx,int (*word)(void *,unsigned,uint64_t *),
                       uint8_t *out,size_t n){
    uint64_t last=0,v=0;int ok=0;
    unsigned tries=kind==NINJA_RNG_RDSEED?64:10;
    for(size_t pos=0;pos<n;){
        unsigned i;
        for(i=0;i<tries;i++)if(word(ctx,kind,&v)==1)break;
        if(i==tries||!v||v==UINT64_MAX||v==last)goto done;
        last=v;
        for(unsigned j=0;j<8&&pos<n;j++,pos++)out[pos]=(uint8_t)(v>>(8*j));
    }
    ok=1;
done:
    wipe(&v,sizeof(v));wipe(&last,sizeof(last));return ok;
}
int ninja_entropy_collect(unsigned flags,void *ctx,int (*word)(void *,unsigned,uint64_t *),
                          void *out,size_t n){
    if(!out||!n||n>NINJA_ENTROPY_MAX)return 0;
    wipe(out,n);
    if(!word)return 0;
    if((flags&NINJA_RNG_RDSEED)&&collect_one(NINJA_RNG_RDSEED,ctx,word,out,n))return 1;
    wipe(out,n);
    if((flags&NINJA_RNG_RDRAND)&&collect_one(NINJA_RNG_RDRAND,ctx,word,out,n))return 1;
    wipe(out,n);return 0;
}
unsigned ninja_entropy_sources(void){return features()|(remaining?NINJA_RNG_EXTERNAL:0);}
int ninja_entropy_fill(void *out,size_t n){
    if(!out||!n||n>NINJA_ENTROPY_MAX)return 0;
    if(!remaining)return ninja_entropy_collect(features(),0,cpu_word,out,n);
    br_hmac_drbg_generate(&drbg,out,n);
    if(!--remaining)wipe(&drbg,sizeof(drbg));
    return 1;
}
int ninja_entropy_nonce(void *ctx,uint64_t g,uint8_t out[32]){
    (void)ctx;
    if(!g){if(out)wipe(out,32);return 0;}
    return ninja_entropy_fill(out,32);
}
static int hex(char c){
    if(c>='0'&&c<='9')return c-'0';
    if(c>='a'&&c<='f')return c-'a'+10;
    if(c>='A'&&c<='F')return c-'A'+10;
    return -1;
}
int ninja_entropy_seed_hex(char *p,size_t n){
    uint8_t seed[48]={0};int ok=0;
    if(!p)return 0;
    /* The caller's actual writable capacity is n. Bound even the wipe
     * to the advertised input size; never retain any accepted seed. */
    if(n!=NINJA_ENTROPY_SEED_HEX||imported)goto done;
    for(unsigned i=0;i<48;i++){
        int a=hex(p[i*2]),b=hex(p[i*2+1]);
        if(a<0||b<0)goto done;
        seed[i]=(uint8_t)(a*16+b);
    }
    /* Reject obviously broken inputs, not an entropy measurement. */
    for(unsigned i=0;i<6;i++){
        unsigned any=0,not_ff=0;
        for(unsigned j=0;j<8;j++){any|=seed[i*8+j];not_ff|=seed[i*8+j]^255u;}
        if(!any||!not_ff)goto done;
        for(unsigned k=0;k<i;k++){
            unsigned diff=0;for(unsigned j=0;j<8;j++)diff|=seed[i*8+j]^seed[k*8+j];
            if(!diff)goto done;
        }
    }
    br_hmac_drbg_init(&drbg,&br_sha256_vtable,seed,sizeof(seed));
    imported=1;remaining=NINJA_ENTROPY_LIMIT;ok=1;
done:
    wipe(seed,sizeof(seed));wipe(p,n>NINJA_ENTROPY_SEED_HEX?NINJA_ENTROPY_SEED_HEX:n);return ok;
}
void ninja_entropy_forget(void){wipe(&drbg,sizeof(drbg));remaining=0;imported=1;}
