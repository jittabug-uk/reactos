#include "user-image.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdalign.h>

#define N 64
struct pool {alignas(4096) uint8_t page[N][4096];unsigned live[N],calls,limit,release_fail;};
static struct pool pool;
static struct user_image image;
static int allocate(void *ctx,struct user_frame *out){
    struct pool *p=ctx;if(p->calls++>=p->limit)return 0;
    for(unsigned i=0;i<N;i++)if(!p->live[i]){
        p->live[i]=1;memset(p->page[i],0xa5,4096);
        *out=(struct user_frame){0x100000+(uint64_t)i*4096,p->page[i]};return 1;
    }
    return 0;
}
static int release(void *ctx,struct user_frame f){
    struct pool *p=ctx;unsigned i=(unsigned)((f.phys-0x100000)/4096);
    assert(i<N&&p->live[i]&&f.bytes==p->page[i]);
    for(unsigned j=0;j<4096;j++)assert(!f.bytes[j]);
    if(p->release_fail){p->release_fail=0;return 0;}
    p->live[i]=0;return 1;
}
static const struct user_allocator a={&pool,allocate,release};
static void reset(unsigned limit){
    for(unsigned i=0;i<N;i++)assert(!pool.live[i]);
    memset(&pool,0,sizeof(pool));pool.limit=limit;
    assert(!image.count&&!image.ready);
}
static uint64_t rd(const uint8_t *p,unsigned n){
    uint64_t x=0;for(unsigned i=0;i<n;i++)x|=(uint64_t)p[i]<<(8*i);return x;
}
static void wr(uint8_t *p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(v>>(8*i));}
static const uint8_t *lookup(uint64_t va,uint64_t rights){
    uint64_t pte=0;const uint8_t *b=0;
    assert(user_image_lookup(&image,va,&pte,&b));
    assert((pte&(USER_IMAGE_PTE_NX|7))==rights);return b;
}
static void refused(uint8_t *f,size_t n){
    reset(N);assert(!user_image_stage(&image,f,n,&a));
    assert(!pool.calls&&!image.count&&!image.root);
}
int main(int argc,char **argv){
    assert(argc==2);FILE *in=fopen(argv[1],"rb");assert(in);
    assert(!fseek(in,0,SEEK_END));long len=ftell(in);assert(len>0&&len<1000000);
    rewind(in);size_t n=(size_t)len;uint8_t *f=malloc(n),*bad=malloc(n);assert(f&&bad);
    assert(fread(f,1,n,in)==n);fclose(in);
    reset(N);assert(user_image_stage(&image,f,n,&a));unsigned frames=image.count;
    assert(image.entry==USER_IMAGE_BASE&&image.stack_top==USER_IMAGE_LIMIT);
    assert(lookup(image.entry,5)[0]==0x90);
    assert(!memcmp(lookup(USER_IMAGE_BASE+4096,USER_IMAGE_PTE_NX|5),"NINJA-USER",10));
    const uint8_t *data=lookup(USER_IMAGE_BASE+8192,USER_IMAGE_PTE_NX|7);
    assert(rd(data,8)==UINT64_C(0x1122334455667788));for(unsigned i=8;i<4096;i++)assert(!data[i]);
    for(unsigned p=3;p<=4;p++)for(unsigned i=0;i<4096;i++)
        assert(!lookup(USER_IMAGE_BASE+p*4096,USER_IMAGE_PTE_NX|7)[i]);
    for(unsigned p=1;p<=USER_IMAGE_STACK_PAGES;p++)
        for(unsigned i=0;i<4096;i++)assert(!lookup(USER_IMAGE_LIMIT-p*4096,USER_IMAGE_PTE_NX|7)[i]);
    uint64_t pte=0;const uint8_t *bytes=0;
    assert(!user_image_lookup(&image,0x100000,&pte,&bytes));
    assert(!user_image_lookup(&image,USER_IMAGE_LIMIT,&pte,&bytes));
    assert(!user_image_lookup(&image,USER_IMAGE_LIMIT-5*4096,&pte,&bytes));
    assert(!user_image_lookup(&image,UINT64_C(0xffff800000000000),&pte,&bytes));
    uint64_t *root=(uint64_t *)image.frames[0].bytes;
    for(unsigned i=0;i<512;i++)assert((i==32)==!!root[i]);
    /* Hardware may set the accessed bit on a branch. Inspection still works. */
    root[32]|=0x20;
    assert(lookup(image.entry,5)[0]==0x90);
    assert(!user_image_stage(&image,f,n,&a));
    assert(user_image_discard(&image));reset(N);
    for(unsigned i=0;i<frames;i++){reset(i);assert(!user_image_stage(&image,f,n,&a));assert(!image.root&&!image.count);}
    reset(N);assert(user_image_stage(&image,f,n,&a));pool.release_fail=1;
    assert(!user_image_discard(&image)&&!image.ready&&image.count);
    assert(user_image_discard(&image));reset(N);
    const size_t ph=(size_t)rd(f+32,8);
#define BAD(off,v,w) do{memcpy(bad,f,n);wr(bad+(off),(v),(w));refused(bad,n);}while(0)
    refused(f,63);refused(f,ph+55);
    BAD(4,1,1); BAD(5,2,1); BAD(16,3,2); BAD(18,3,2); BAD(24,USER_IMAGE_BASE+0x100,8);
    BAD(24,USER_IMAGE_BASE+0x2000,8); BAD(32,UINT64_MAX,8); BAD(56,0xffff,2);
    BAD(ph,3,4); BAD(ph,2,4); BAD(ph,7,4); BAD(ph+4,7,4);
    BAD(ph+8,UINT64_MAX-4095,8); BAD(ph+16,0x100000,8); BAD(ph+16,USER_IMAGE_BASE+1,8);
    BAD(ph+16,USER_IMAGE_LIMIT-4096,8); BAD(ph+32,UINT64_MAX,8); BAD(ph+40,UINT64_MAX,8);
    BAD(ph+40,257*4096,8); BAD(ph+48,8192,8); BAD(ph+56+16,USER_IMAGE_BASE,8);
    BAD(ph+3*56+4,7,4);
    /* Truncation of initialized data is rejected before any physical allocation. */
    refused(f,(size_t)rd(f+ph+2*56+8,8)+7);
    free(f);free(bad);
    puts("PASS: real AMD64 ELF staged in dormant private page tables; RX/R/NX/RW, BSS, stack guard, malformed images, OOM and clean rollback");
}
