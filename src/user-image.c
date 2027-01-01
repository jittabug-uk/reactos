#include "user-image.h"
#include "memory.h"
#include "user-abi.h"

#define PT_LOAD 1u
#define PT_GNU_STACK 0x6474e551u
#define PF_X 1u
#define PF_W 2u
#define PF_R 4u
#define PAGE_MASK UINT64_C(0x000ffffffffff000)
#define MAX_PHDR 32u
#define MAX_FILE (16u*1024u*1024u)
#define STACK_BASE (USER_IMAGE_LIMIT-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE)
#define GUARD_BASE (USER_IMAGE_STACK2_TOP-5*USER_IMAGE_PAGE)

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
        if(va<USER_IMAGE_TLS_BASE+2*USER_IMAGE_PAGE&&end>USER_IMAGE_HEAP_BASE)return 0;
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
/* Restricted PE32+ adapter for a fixed-base, import-free AMD64 test EXE.
 * It translates section geometry into the same private-page plan as ELF.
 * No relocation, DLL loading, TLS, Windows services or execution yet.
 * The deliberately narrow profile is not a general Windows PE validator. */
static int make_pe_plan(const uint8_t *f,size_t n,struct plan *p){
    if(!f||n<64||n>MAX_FILE||le(f,2)!=0x5a4d)return 0;
    uint64_t pe=le(f+60,4);
    if(pe<64||!span(pe,24,n)||le(f+pe,4)!=0x4550||le(f+pe+4,2)!=0x8664)return 0;
    unsigned count=(unsigned)le(f+pe+6,2), optsize=(unsigned)le(f+pe+20,2);
    unsigned coff=(unsigned)le(f+pe+22,2);
    if(!count||count>=MAX_PHDR||optsize!=240||!(coff&2)||(coff&0x2000)||!(coff&1))return 0;
    uint64_t opt=pe+24, sections=opt+optsize;
    if(!span(opt,optsize,n)||!span(sections,40u*count,n))return 0;
    const uint8_t *o=f+opt;
    uint64_t base=le(o+24,8),entry=le(o+16,4),size=le(o+56,4),headers=le(o+60,4);
    uint64_t fa=le(o+36,4);
    if(le(o,2)!=0x20b||base!=USER_IMAGE_BASE||le(o+32,4)!=USER_IMAGE_PAGE||
       fa<512||fa>4096||(fa&(fa-1))||!size||size%USER_IMAGE_PAGE||
       size>USER_IMAGE_MAX_PAGES*USER_IMAGE_PAGE||size>USER_IMAGE_HEAP_BASE-base||
       !headers||headers>USER_IMAGE_PAGE||headers%fa||headers<sections+40u*count||headers>n||
       entry<USER_IMAGE_PAGE||entry>=size||le(o+68,2)!=3||!(le(o+70,2)&0x100)||
       le(o+108,4)!=16)return 0;
    /* Unsupported directories are explicitly refused, including imports,
     * exports, exceptions, certificates, relocations and TLS. */
    for(unsigned i=0;i<16;i++)if(le(o+112+i*8,8))return 0;
    p->count=1;p->entry=base+entry;
    p->load[0]=(struct load){base,0,headers,headers,base+USER_IMAGE_PAGE,PF_R};
    unsigned pages=1;int found=0;
    for(unsigned i=0;i<count;i++){
        const uint8_t *h=f+sections+40u*i;
        uint64_t vs=le(h+8,4),rva=le(h+12,4),raw=le(h+16,4),off=le(h+20,4);
        unsigned ch=(unsigned)le(h+36,4),flags=PF_R;
        /* Refuse object relocations, shared, discardable or unusual sections,
         * and require the known CODE, initialized DATA or BSS profile. */
        unsigned kind=ch&0xe0;
        if(le(h+24,8)||le(h+32,4)||(ch&~0xe00000e0u)||!(ch&0x40000000u)||
           (kind!=0x20&&kind!=0x40&&kind!=0x80)||!vs||
           rva<USER_IMAGE_PAGE||rva%USER_IMAGE_PAGE||rva>=size||
           (raw&&(!off||off<headers||off%fa||raw%fa||!span(off,raw,n)))||
           (!raw&&off)||(kind==0x80&&raw)||(kind!=0x80&&!raw))return 0;
        if(ch&0x80000000u)flags|=PF_W;
        if(ch&0x20000000u)flags|=PF_X;
        if((flags&(PF_W|PF_X))==(PF_W|PF_X)||((kind==0x20)!=!!(flags&PF_X)))return 0;
        uint64_t mem=vs>raw?vs:raw;
        if(mem>size-rva)return 0;
        uint64_t end=(rva+mem+USER_IMAGE_PAGE-1)&~(uint64_t)(USER_IMAGE_PAGE-1);
        unsigned add=(unsigned)((end-rva)/USER_IMAGE_PAGE);
        if(add>USER_IMAGE_MAX_PAGES-pages)return 0;
        pages+=add;
        for(unsigned j=0;j<p->count;j++){
            const struct load *l=&p->load[j];
            if(base+rva<l->end&&l->va<base+end)return 0;
            if(raw&&l->filesz&&off<l->offset+l->filesz&&l->offset<off+raw)return 0;
        }
        p->load[p->count++]=(struct load){base+rva,off,raw,mem,base+end,flags};
        if((flags&PF_X)&&entry>=rva&&entry-rva<vs&&entry-rva<raw)found=1;
    }
    return found;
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
static uint64_t *page_leaf(struct user_image *s,uint64_t va,int create){
    const struct user_frame *table=owned(s,s->root);
    if(!table||va<USER_IMAGE_BASE||va>=USER_IMAGE_LIMIT||va%USER_IMAGE_PAGE)return 0;
    for(unsigned shift=39;shift>=21;shift-=9){
        uint64_t *e=&((uint64_t *)table->bytes)[(va>>shift)&511];
        if(!*e){
            if(!create)return 0;
            struct user_frame *next=new_frame(s);
            if(!next)return 0;
            *e=next->phys|USER_IMAGE_PTE_PRESENT|USER_IMAGE_PTE_WRITE|USER_IMAGE_PTE_USER;
        }
        if((*e&~(PAGE_MASK|UINT64_C(0x20)))!=7)return 0;
        table=owned(s,*e&PAGE_MASK);if(!table)return 0;
    }
    return &((uint64_t *)table->bytes)[(va>>12)&511];
}
static int map_page(struct user_image *s,uint64_t va,unsigned flags,const uint8_t *src,unsigned bytes){
    uint64_t *leaf=page_leaf(s,va,1);
    if(!leaf||*leaf||bytes>USER_IMAGE_PAGE)return 0;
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
    *s=(struct user_image){0};return 1;
}
static int stage_plan(struct user_image *s,const uint8_t *f,const struct user_allocator *a,const struct plan *p){
    if(!s||s->count||s->ready||!a||!a->allocate||!a->release)return 0;
    s->allocator=*a;
    struct user_frame *root=new_frame(s);
    if(!root)goto fail;
    s->root=root->phys;
    for(unsigned i=0;i<p->count;i++){
        const struct load *l=&p->load[i];
        for(uint64_t va=l->va;va<l->end;va+=USER_IMAGE_PAGE){
            uint64_t off=va-l->va;
            unsigned bytes=off>=l->filesz?0:(unsigned)(l->filesz-off>USER_IMAGE_PAGE?USER_IMAGE_PAGE:l->filesz-off);
            if(!map_page(s,va,l->flags,bytes?f+l->offset+off:0,bytes))goto fail;
        }
    }
    for(uint64_t va=STACK_BASE;va<USER_IMAGE_LIMIT;va+=USER_IMAGE_PAGE)
        if(!map_page(s,va,PF_R|PF_W,0,0))goto fail;
    for(uint64_t va=USER_IMAGE_STACK2_TOP-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE;va<USER_IMAGE_STACK2_TOP;va+=USER_IMAGE_PAGE)
        if(!map_page(s,va,PF_R|PF_W,0,0))goto fail;
    for(unsigned i=0;i<USER_IMAGE_HEAP_PAGES;i++)
        if(!page_leaf(s,USER_IMAGE_HEAP_BASE+i*USER_IMAGE_PAGE,1))goto fail;
    for(unsigned i=0;i<2;i++)
        if(!map_page(s,USER_IMAGE_TLS_BASE+i*USER_IMAGE_PAGE,PF_R|PF_W,0,0))goto fail;
    s->entry=p->entry;s->stack_top=USER_IMAGE_LIMIT;s->ready=1;return 1;
fail:
    (void)user_image_discard(s);return 0;
}
int user_image_stage(struct user_image *s,const uint8_t *f,size_t n,const struct user_allocator *a){
    struct plan p;
    return make_plan(f,n,&p)&&stage_plan(s,f,a,&p);
}
int user_image_stage_pe(struct user_image *s,const uint8_t *f,size_t n,const struct user_allocator *a){
    struct plan p;
    return make_pe_plan(f,n,&p)&&stage_plan(s,f,a,&p);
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


/* On release failure, keep ownership for final discard; refuse further heap
 * operations rather than reusing potentially inconsistent allocator state. */
static int drop_frame(struct user_image *s,uint64_t pa){
    for(unsigned i=1;i<s->count;i++)if(s->frames[i].phys==pa){
        struct user_frame f=s->frames[i];clear(f.bytes);
        if(!s->allocator.release(s->allocator.ctx,f)){s->heap_failed=1;return 0;}
        s->frames[i]=s->frames[--s->count];s->frames[s->count]=(struct user_frame){0,0};return 1;
    }
    s->heap_failed=1;return 0;
}
/* All heap page-table leaves are reserved during staging. Neither task
 * switching nor mapping changes may occur concurrently with these operations.
 * Keep scratch space constant instead of putting page-sized run arrays on
 * the 16 KiB interrupt/syscall stack. */
_Static_assert(USER_IMAGE_HEAP_PAGES<USER_IMAGE_HEAP_CONT,"heap run length");
int64_t user_image_heap_alloc(struct user_image *s,uint64_t pages){
    if(!s||!s->ready||!pages||pages>USER_IMAGE_HEAP_PAGES)return -NINJA_EINVAL;
    if(s->heap_failed)return -NINJA_EIO;
    unsigned n=(unsigned)pages,run=0,start=0;
    for(unsigned i=0;i<USER_IMAGE_HEAP_PAGES;i++){
        if(s->heap_runs[i])run=0;
        else if(++run==n){start=i+1-n;break;}
    }
    if(run!=n)return -NINJA_ENOMEM;
    if(n>USER_IMAGE_MAX_FRAMES-s->count)return -NINJA_ENOMEM;
    uint64_t va=USER_IMAGE_HEAP_BASE+(uint64_t)start*USER_IMAGE_PAGE;
    for(unsigned i=0;i<n;i++){
        uint64_t *leaf=page_leaf(s,va+(uint64_t)i*USER_IMAGE_PAGE,0);
        if(!leaf||*leaf)return -NINJA_EIO;
    }
    /* new_frame only appends to the owned frame table. No user mapping
     * becomes present before every physical allocation succeeds. */
    const unsigned first=s->count;
    unsigned i=0;
    for(;i<n;i++)if(!new_frame(s))break;
    if(i!=n){
        while(i){--i;drop_frame(s,s->frames[first+i].phys);}
        return s->heap_failed?-NINJA_EIO:-NINJA_ENOMEM;
    }
    for(i=0;i<n;i++){
        uint64_t addr=va+(uint64_t)i*USER_IMAGE_PAGE;
        uint64_t *leaf=page_leaf(s,addr,0); /* prevalidated, stable */
        *leaf=s->frames[first+i].phys|USER_IMAGE_PTE_PRESENT|
            USER_IMAGE_PTE_USER|USER_IMAGE_PTE_WRITE|USER_IMAGE_PTE_NX;
        s->heap_runs[start+i]=i?USER_IMAGE_HEAP_CONT:(uint16_t)n;
        if(s->invalidate)s->invalidate(addr);
    }
    return (int64_t)va;
}
int64_t user_image_heap_free(struct user_image *s,uint64_t va,uint64_t pages){
    if(!s||!s->ready||va<USER_IMAGE_HEAP_BASE||va>=USER_IMAGE_HEAP_END||
       va%USER_IMAGE_PAGE||!pages||pages>USER_IMAGE_HEAP_PAGES)return -NINJA_EINVAL;
    if(s->heap_failed)return -NINJA_EIO;
    unsigned start=(unsigned)((va-USER_IMAGE_HEAP_BASE)/USER_IMAGE_PAGE),n=(unsigned)pages;
    if(start+n>USER_IMAGE_HEAP_PAGES||s->heap_runs[start]!=n)return -NINJA_EINVAL;
    for(unsigned i=0;i<n;i++){
        uint64_t *leaf=page_leaf(s,va+(uint64_t)i*USER_IMAGE_PAGE,0);
        if(!leaf||(*leaf&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
           !owned(s,*leaf&PAGE_MASK)||(i&&s->heap_runs[start+i]!=USER_IMAGE_HEAP_CONT))
            return -NINJA_EIO;
    }
    /* First revoke ALL mappings and invalidate their translations. Preserve
     * the physical address in the non-present PTE until the release pass,
     * avoiding a large temporary array. No user code runs during this pass. */
    for(unsigned i=0;i<n;i++){
        uint64_t addr=va+(uint64_t)i*USER_IMAGE_PAGE;
        uint64_t *leaf=page_leaf(s,addr,0);
        *leaf&=~USER_IMAGE_PTE_PRESENT;
        s->heap_runs[start+i]=0;
        if(s->invalidate)s->invalidate(addr);
    }
    for(unsigned i=0;i<n;i++){
        uint64_t *leaf=page_leaf(s,va+(uint64_t)i*USER_IMAGE_PAGE,0);
        uint64_t pa=*leaf&PAGE_MASK;
        *leaf=0;
        drop_frame(s,pa);
    }
    return s->heap_failed?-NINJA_EIO:0;
}
