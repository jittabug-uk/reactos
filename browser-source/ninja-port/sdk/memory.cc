/* Native AMD64 bootstrap allocator. One exact page run per allocation.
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
struct Allocation { void *base; size_t size,pages; };
Allocation allocations[max_pages]{};
long call(uint64_t n,uint64_t a,uint64_t b=0){
    __asm__ volatile("int $0x80":"+a"(n):"D"(a),"S"(b),"d"(0ULL):"cc","memory");
    return static_cast<long>(n);
}
Allocation *find(void *p){
    if(!p)return nullptr;
    for(auto &a:allocations)if(a.base==p)return &a;
    return nullptr;
}
bool release(Allocation &a){
    long r=call(NINJA_SYS_FREE,reinterpret_cast<uint64_t>(a.base),a.pages);
    if(r<0){errno=static_cast<int>(-r);return false;}
    a={};return true;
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
    if(n>max_bytes){errno=ENOMEM;return nullptr;}
    if(!n)n=1;
    Allocation *slot=nullptr;
    for(auto &a:allocations)if(!a.base){slot=&a;break;}
    if(!slot){errno=ENOMEM;return nullptr;}
    size_t pages=(n+page-1)/page;
    long r=call(NINJA_SYS_ALLOC,pages);
    if(r<=0){errno=r<0?static_cast<int>(-r):EIO;return nullptr;}
    slot->base=reinterpret_cast<void *>(static_cast<uint64_t>(r));
    slot->size=n;slot->pages=pages;
    return slot->base;
}
extern "C" void free(void *p){
    if(!p)return;
    auto *a=find(p);
    if(!a){errno=EINVAL;return;}
    (void)release(*a);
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
    auto *a=find(p);
    if(!a){errno=EINVAL;return nullptr;}
    if(!n){(void)release(*a);return nullptr;}
    if(n<=a->pages*page){a->size=n;return p;}
    auto *replacement=malloc(n);
    if(!replacement)return nullptr;
    memcpy(replacement,p,a->size);
    if(!release(*a)){
        int error=errno;
        free(replacement);errno=error;return nullptr;
    }
    return replacement;
}
