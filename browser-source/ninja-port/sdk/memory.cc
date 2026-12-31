/* Native AMD64 bootstrap allocator. Size-class slabs for small objects,
 * exact page runs for larger objects.
 * Only for the cooperative, single-address-space trusted user fixture.
 * The kernel owns and validates mappings; no kernel pointers are exposed.
 * This is not a production allocator and is not SMP/preemption safe. */
#include "user-abi.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

namespace {
constexpr size_t page=NINJA_ABI_PAGE_SIZE, max_pages=NINJA_HEAP_MAX_PAGES,
                 max_bytes=page*max_pages;
constexpr size_t slab_header=512, small_max=1024;
struct Allocation { void *base; size_t size,pages; unsigned slab_class,live; };
Allocation allocations[max_pages]{};
bool poisoned=false;
static_assert((page-slab_header)/16*sizeof(uint16_t)<=slab_header);
#ifdef NINJA_MEMORY_HOST_TEST
extern "C" long ninja_memory_test_call(uint64_t,uint64_t,uint64_t);
#endif
long call(uint64_t n,uint64_t a,uint64_t b=0){
#ifdef NINJA_MEMORY_HOST_TEST
    return ninja_memory_test_call(n,a,b);
#else
    __asm__ volatile("int $0x80":"+a"(n):"D"(a),"S"(b),"d"(0ULL):"cc","memory");
    return static_cast<long>(n);
#endif
}
size_t slots(const Allocation &a){return (page-slab_header)/a.slab_class;}
uint16_t *lengths(const Allocation &a){return static_cast<uint16_t *>(a.base);}
Allocation *empty_slot(){
    for(auto &a:allocations)if(!a.base)return &a;
    return nullptr;
}
struct Located { Allocation *a; size_t ix,size,capacity; };
Located find(void *p){
    if(!p||poisoned)return {};
    auto q=reinterpret_cast<uintptr_t>(p);
    for(auto &a:allocations){
        if(!a.base)continue;
        if(!a.slab_class){if(a.base==p)return {&a,0,a.size,a.pages*page};continue;}
        auto b=reinterpret_cast<uintptr_t>(a.base);
        if(q<b||q-b<slab_header||q-b>=page)continue;
        if(!a.live||a.live>slots(a))return {};
        size_t off=q-b-slab_header;
        if(off%a.slab_class)return {};
        size_t ix=off/a.slab_class;
        if(ix>=slots(a))return {};
        size_t n=lengths(a)[ix];
        if(!n||n>a.slab_class)return {};
        return {&a,ix,n,a.slab_class};
    }
    return {};
}
bool release(Allocation &a){
    long r=call(NINJA_SYS_FREE,reinterpret_cast<uint64_t>(a.base),a.pages);
    if(r<0){
        // A kernel release failure may have already revoked the mapping.
        // Do not dereference any slab metadata after this point.
        poisoned=true;errno=static_cast<int>(-r);return false;
    }
    a={};return true;
}
bool release(Located loc){
    auto &a=*loc.a;
    if(!a.slab_class||a.live==1)return release(a);
    lengths(a)[loc.ix]=0;--a.live;return true;
}
void *acquire(size_t pages,Allocation &slot){
    long r=call(NINJA_SYS_ALLOC,pages);
    if(r<=0){errno=r<0?static_cast<int>(-r):EIO;return nullptr;}
    slot.base=reinterpret_cast<void *>(static_cast<uint64_t>(r));
    slot.pages=pages;return slot.base;
}
void *take_small(Allocation &a,size_t n){
    for(size_t i=0;i<slots(a);++i)if(!lengths(a)[i]){
        lengths(a)[i]=static_cast<uint16_t>(n);++a.live;
        return static_cast<unsigned char *>(a.base)+slab_header+i*a.slab_class;
    }
    return nullptr;
}
}
extern "C" void *memcpy(void *dest,const void *src,size_t n){
    auto *d=static_cast<unsigned char *>(dest);
    auto *s=static_cast<const unsigned char *>(src);
    for(size_t i=0;i<n;++i)d[i]=s[i];
    return dest;
}
extern "C" void *memmove(void *dest,const void *src,size_t n){
    auto *d=static_cast<unsigned char *>(dest);
    auto *s=static_cast<const unsigned char *>(src);
    auto da=reinterpret_cast<uintptr_t>(d),sa=reinterpret_cast<uintptr_t>(s);
    if(da>sa&&da-sa<n){while(n){--n;d[n]=s[n];}}
    else for(size_t i=0;i<n;++i)d[i]=s[i];
    return dest;
}
extern "C" void *memset(void *dest,int v,size_t n){
    auto *d=static_cast<unsigned char *>(dest);
    for(size_t i=0;i<n;++i)d[i]=static_cast<unsigned char>(v);
    return dest;
}
extern "C" int memcmp(const void *left,const void *right,size_t n){
    auto *a=static_cast<const unsigned char *>(left);
    auto *b=static_cast<const unsigned char *>(right);
    for(size_t i=0;i<n;++i)if(a[i]!=b[i])return int(a[i])-int(b[i]);
    return 0;
}
extern "C" size_t strlen(const char *s){
    size_t n=0;while(s[n])++n;return n;
}
extern "C" void *malloc(size_t n){
    if(poisoned){errno=EIO;return nullptr;}
    if(n>max_bytes){errno=ENOMEM;return nullptr;}
    if(!n)n=1;
    if(n<=small_max){
        unsigned cls=16;while(cls<n)cls*=2;
        for(auto &a:allocations)if(a.base&&a.slab_class==cls&&a.live<slots(a)){
            if(auto *p=take_small(a,n))return p;
        }
        auto *slot=empty_slot();
        if(!slot){errno=ENOMEM;return nullptr;}
        if(!acquire(1,*slot))return nullptr;
        slot->slab_class=cls;
        memset(slot->base,0,slab_header);
        return take_small(*slot,n);
    }
    auto *slot=empty_slot();
    if(!slot){errno=ENOMEM;return nullptr;}
    size_t pages=(n+page-1)/page;
    if(!acquire(pages,*slot))return nullptr;
    slot->size=n;return slot->base;
}
extern "C" void free(void *p){
    if(!p)return;
    if(poisoned){errno=EIO;return;}
    auto loc=find(p);
    if(!loc.a){errno=EINVAL;return;}
    (void)release(loc);
}
extern "C" void *calloc(size_t count,size_t size){
    if(size&&count>max_bytes/size){errno=ENOMEM;return nullptr;}
    size_t n=count*size;
    auto *p=malloc(n);
    if(p)memset(p,0,n);
    return p;
}
extern "C" void *realloc(void *p,size_t n){
    if(!p)return malloc(n);
    if(poisoned){errno=EIO;return nullptr;}
    auto loc=find(p);
    if(!loc.a){errno=EINVAL;return nullptr;}
    if(!n){(void)release(loc);return nullptr;}
    if(n<=loc.capacity){
        if(loc.a->slab_class)lengths(*loc.a)[loc.ix]=static_cast<uint16_t>(n);
        else loc.a->size=n;
        return p;
    }
    auto *replacement=malloc(n);
    if(!replacement)return nullptr;
    memcpy(replacement,p,loc.size);
    if(!release(loc))return nullptr; // quarantined, process teardown owns remaining pages
    return replacement;
}
