#include "user-image.h"
#include "memory.h"

#define PT_LOAD 1u
#define PT_GNU_STACK 0x6474e551u
#define PF_X 1u
#define PF_W 2u
#define PF_R 4u
#define PAGE_MASK UINT64_C(0x000ffffffffff000)
#define MAX_PHDR 32u
#define MAX_FILE (16u*1024u*1024u)
#define STACK_BASE (USER_IMAGE_LIMIT-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE)
#define GUARD_BASE (STACK_BASE-USER_IMAGE_PAGE)

struct load {uint64_t va,offset,filesz,memsz,end;unsigned flags;};
struct plan {struct load load[MAX_PHDR];unsigned count;uint64_t entry;};
static uint64_t le(const uint8_t *p,unsigned n){
    uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;
}
static int span(uint64_t off,uint64_t len,size_t total){
    return off<=total&&len<=total-off;
}
static int make_plan(const uint8_t *f,size_t n,struct plan *p){
    if(!f||n<64||n>MAX_FILE||le(f,4)!=0x464c457f||f[4]!=2||f[5]!=1||
       f[6]!=1||f[7]!=0||f[8]!=0||le(f+16,2)!=2||le(f+18,2)!=62||
       le(f+20,4)!=1||le(f+48,4)!=0||le(f+52,2)!=64||le(f+54,2)!=56)return 0;
    uint64_t phoff=le(f+32,8),num=le(f+56,2);
    if(!num||num>MAX_PHDR||phoff<64||!span(phoff,num*56,n))return 0;
    p->count=0;p->entry=le(f+24,8);
    unsigned pages=0,stack=0;int entry=0;
    for(unsigned i=0;i<num;i++){
        const uint8_t *h=f+phoff+56*i;
        unsigned type=(unsigned)le(h,4),flags=(unsigned)le(h+4,4);
        uint64_t off=le(h+8,8),va=le(h+16,8),fs=le(h+32,8),ms=le(h+40,8),align=le(h+48,8);
        if(type==PT_GNU_STACK){
            if(stack++||flags!=(PF_R|PF_W)||fs||ms)return 0;
            continue;
        }
        /* No dynamic linker, TLS, interpreter, shared-page segments or
         * relocations are supported by this initial static loader. */
        if(type!=PT_LOAD||!ms||(flags&~7u)||!(flags&PF_R)||
           (flags&(PF_W|PF_X))==(PF_W|PF_X)||fs>ms||!span(off,fs,n)||
           align!=USER_IMAGE_PAGE||off%USER_IMAGE_PAGE||va%USER_IMAGE_PAGE||
           va<USER_IMAGE_BASE||va>=GUARD_BASE||ms>GUARD_BASE-va)return 0;
        uint64_t end=(va+ms+USER_IMAGE_PAGE-1)&~(uint64_t)(USER_IMAGE_PAGE-1);
        uint64_t add=(end-va)/USER_IMAGE_PAGE;
        if(add>USER_IMAGE_MAX_PAGES-pages)return 0;
        pages+=(unsigned)add;
        for(unsigned j=0;j<p->count;j++)
            if(va<p->load[j].end&&p->load[j].va<end)return 0;
        p->load[p->count++]=(struct load){va,off,fs,ms,end,flags};
        if((flags&PF_X)&&p->entry>=va&&p->entry-va<fs)entry=1;
    }
    return p->count&&entry;
}
static void clear(uint8_t *p){
    volatile uint8_t *q=p;for(unsigned i=0;i<USER_IMAGE_PAGE;i++)q[i]=0;
}
static const struct user_frame *owned(const struct user_image *s,uint64_t pa){
    for(unsigned i=0;i<s->count;i++)if(s->frames[i].phys==pa)
        return &s->frames[i];
    return 0;
}
static struct user_frame *new_frame(struct user_image *s){
    if(s->count>=USER_IMAGE_MAX_FRAMES)return 0;
    struct user_frame f={0,0};
    if(!s->allocator.allocate(s->allocator.ctx,&f))return 0;
    /* Trusted allocator contract: success means a fresh, unique RAM page.
     * Do not scrub or release a duplicated existing page on bad callback. */
    if(!f.phys||f.phys>=PMM_LIMIT||f.phys%USER_IMAGE_PAGE||!f.bytes||
       (uintptr_t)f.bytes%USER_IMAGE_PAGE||owned(s,f.phys))return 0;
    for(unsigned i=0;i<s->count;i++)if(s->frames[i].bytes==f.bytes)return 0;
    clear(f.bytes);
    s->frames[s->count]=f;return &s->frames[s->count++];
}
static int map_page(struct user_image *s,uint64_t va,unsigned flags,const uint8_t *src,unsigned bytes){
    const struct user_frame *table=owned(s,s->root);
    if(!table||va<USER_IMAGE_BASE||va>=USER_IMAGE_LIMIT||va%USER_IMAGE_PAGE||
       bytes>USER_IMAGE_PAGE)return 0;
    for(unsigned shift=39;shift>=21;shift-=9){
        uint64_t *e=&((uint64_t *)table->bytes)[(va>>shift)&511];
        if(!*e){
            struct user_frame *next=new_frame(s);
            if(!next)return 0;
            *e=next->phys|USER_IMAGE_PTE_PRESENT|USER_IMAGE_PTE_WRITE|USER_IMAGE_PTE_USER;
        }
        if((*e&~PAGE_MASK)!=7)return 0;
        table=owned(s,*e&PAGE_MASK);if(!table)return 0;
    }
    uint64_t *leaf=&((uint64_t *)table->bytes)[(va>>12)&511];
    if(*leaf)return 0;
    struct user_frame *data=new_frame(s);if(!data)return 0;
    for(unsigned i=0;i<bytes;i++)data->bytes[i]=src[i];
    *leaf=data->phys|USER_IMAGE_PTE_PRESENT|USER_IMAGE_PTE_USER|
        ((flags&PF_W)?USER_IMAGE_PTE_WRITE:0)|((flags&PF_X)?0:USER_IMAGE_PTE_NX);
    return 1;
}
int user_image_discard(struct user_image *s){
    if(!s)return 0;
    s->ready=0;s->root=s->entry=s->stack_top=0;
    while(s->count){
        struct user_frame f=s->frames[s->count-1];
        clear(f.bytes);
        if(!s->allocator.release(s->allocator.ctx,f))return 0;
        s->frames[--s->count]=(struct user_frame){0,0};
    }
    s->allocator=(struct user_allocator){0,0,0};return 1;
}
int user_image_stage(struct user_image *s,const uint8_t *f,size_t n,const struct user_allocator *a){
    struct plan p;
    if(!s||s->count||s->ready||!a||!a->allocate||!a->release||!make_plan(f,n,&p))return 0;
    s->allocator=*a;
    struct user_frame *root=new_frame(s);
    if(!root)goto fail;
    s->root=root->phys;
    for(unsigned i=0;i<p.count;i++){
        const struct load *l=&p.load[i];
        for(uint64_t va=l->va;va<l->end;va+=USER_IMAGE_PAGE){
            uint64_t off=va-l->va;
            unsigned bytes=off>=l->filesz?0:(unsigned)(l->filesz-off>USER_IMAGE_PAGE?USER_IMAGE_PAGE:l->filesz-off);
            if(!map_page(s,va,l->flags,bytes?f+l->offset+off:0,bytes))goto fail;
        }
    }
    for(uint64_t va=STACK_BASE;va<USER_IMAGE_LIMIT;va+=USER_IMAGE_PAGE)
        if(!map_page(s,va,PF_R|PF_W,0,0))goto fail;
    s->entry=p.entry;s->stack_top=USER_IMAGE_LIMIT;s->ready=1;return 1;
fail:
    (void)user_image_discard(s);return 0;
}
int user_image_lookup(const struct user_image *s,uint64_t va,uint64_t *pte,const uint8_t **bytes){
    if(!s||!s->ready||va<USER_IMAGE_BASE||va>=USER_IMAGE_LIMIT||!pte||!bytes)return 0;
    const struct user_frame *table=owned(s,s->root);
    for(unsigned shift=39;shift>=21;shift-=9){
        if(!table)return 0;
        uint64_t e=((uint64_t *)table->bytes)[(va>>shift)&511];
        /* CPU may have set Accessed during a reviewed activation. */
        if((e&~(PAGE_MASK|UINT64_C(0x20)))!=7)return 0;
        table=owned(s,e&PAGE_MASK);
    }
    if(!table)return 0;
    uint64_t e=((uint64_t *)table->bytes)[(va>>12)&511];
    if((e&5)!=5||!(table=owned(s,e&PAGE_MASK)))return 0;
    *pte=e;*bytes=table->bytes+(va&(USER_IMAGE_PAGE-1));return 1;
}
