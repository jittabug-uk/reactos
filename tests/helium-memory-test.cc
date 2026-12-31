// Host-side execution of the exact freestanding allocator with renamed C
// symbols and simulated page syscalls. The real ABI is also boot-tested.
#include <cassert>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include "user-abi.h"
extern "C" void *ninja_malloc(size_t);
extern "C" void *ninja_calloc(size_t,size_t);
extern "C" void *ninja_realloc(void*,size_t);
extern "C" void ninja_free(void*);
static int sdk_error;
extern "C" int *ninja_errno_location(){return &sdk_error;}
constexpr size_t page=NINJA_ABI_PAGE_SIZE, pages=NINJA_HEAP_MAX_PAGES;
alignas(page) static unsigned char arena[pages*page];
static unsigned runs[pages],live,allocs,frees;
static bool fail_alloc,fail_release;
extern "C" long ninja_memory_test_call(uint64_t nr,uint64_t a,uint64_t b){
    if(nr==NINJA_SYS_ALLOC){
        if(fail_alloc||!a||a>pages)return -NINJA_ENOMEM;
        for(unsigned i=0;i+a<=pages;++i){
            unsigned n=0;while(n<a&&!runs[i+n])++n;
            if(n!=a)continue;
            for(unsigned j=0;j<n;++j)runs[i+j]=j?UINT32_MAX:n;
            live+=n;++allocs;
            memset(arena+i*page,0,n*page);
            return reinterpret_cast<long>(arena+i*page);
        }
        return -NINJA_ENOMEM;
    }
    assert(nr==NINJA_SYS_FREE&&a>=reinterpret_cast<uintptr_t>(arena));
    size_t off=a-reinterpret_cast<uintptr_t>(arena);
    assert(off<sizeof(arena)&&off%page==0);
    unsigned i=off/page;
    assert(b&&i+b<=pages&&runs[i]==b);
    for(unsigned j=0;j<b;++j){assert(runs[i+j]==(j?UINT32_MAX:b));runs[i+j]=0;}
    live-=b;++frees;memset(arena+off,0,b*page);
    return fail_release?-NINJA_EIO:0;
}
int main(){
    void *p[300];
    for(unsigned i=0;i<300;++i){
        p[i]=ninja_malloc(24);assert(p[i]&&reinterpret_cast<uintptr_t>(p[i])%16==0);
        memset(p[i],0x7b,24);
    }
    assert(live==3&&allocs==3);
    auto *old=p[4];
    ninja_free(static_cast<unsigned char *>(old)+1);assert(sdk_error==NINJA_EINVAL&&live==3);
    ninja_free(old);ninja_free(old);assert(sdk_error==NINJA_EINVAL&&live==3);
    p[4]=ninja_calloc(24,1);assert(p[4]==old);
    for(unsigned i=0;i<24;++i)assert(!static_cast<unsigned char *>(p[4])[i]);
    assert(ninja_realloc(p[0],31)==p[0]);
    fail_alloc=true;
    assert(!ninja_realloc(p[1],5000)&&sdk_error==NINJA_ENOMEM);
    assert(static_cast<unsigned char *>(p[1])[0]==0x7b);
    fail_alloc=false;
    auto *grown=static_cast<unsigned char *>(ninja_realloc(p[1],5000));
    assert(grown&&grown[0]==0x7b&&grown[23]==0x7b&&live==5);
    p[1]=grown;
    for(auto x:p)ninja_free(x);
    assert(!live&&allocs==frees);
    auto *full=ninja_malloc(sizeof(arena));assert(full&&live==pages);
    assert(!ninja_malloc(1)&&sdk_error==NINJA_ENOMEM);
    ninja_free(full);assert(!live);
    assert(!ninja_calloc(SIZE_MAX,2)&&sdk_error==NINJA_ENOMEM);
    for(size_t n=1;n<=1024;n*=2){
        void *a=ninja_malloc(n),*b=ninja_malloc(n);
        assert(a&&b&&a!=b);
        assert(ninja_realloc(a,n)==a);
        ninja_free(a);ninja_free(b);assert(!live);
    }
    void *a=ninja_malloc(16);assert(a);
    fail_release=true;ninja_free(a);
    assert(!ninja_malloc(16)&&sdk_error==NINJA_EIO);
    puts("PASS: native SDK slab packing, exact/free rejection, reuse, realloc, OOM, full heap and release quarantine");
}
