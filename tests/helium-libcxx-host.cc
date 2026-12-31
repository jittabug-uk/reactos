// Linux AMD64 execution harness: only page allocation and errno are simulated.
// No host libc or host C++ library is linked. This does not test Ninja boot.
#include "user-abi.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>

constexpr size_t page=NINJA_ABI_PAGE_SIZE, pages=NINJA_HEAP_MAX_PAGES;
alignas(page) static unsigned char arena[page*pages];
static unsigned runs[pages], live;
static int sdk_error;
extern "C" int *ninja_errno_location(){return &sdk_error;}
extern "C" long ninja_memory_test_call(uint64_t nr,uint64_t a,uint64_t b){
    if(nr==NINJA_SYS_ALLOC){
        if(!a||a>pages)return -NINJA_ENOMEM;
        for(size_t i=0;i+a<=pages;++i){
            size_t n=0;while(n<a&&!runs[i+n])++n;
            if(n!=a)continue;
            for(size_t j=0;j<n;++j)runs[i+j]=j?UINT32_MAX:n;
            live+=n;
            memset(arena+i*page,0,n*page);
            return reinterpret_cast<long>(arena+i*page);
        }
        return -NINJA_ENOMEM;
    }
    auto base=reinterpret_cast<uintptr_t>(arena);
    if(nr!=NINJA_SYS_FREE||a<base||a-base>=sizeof(arena)||(a-base)%page)
        return -NINJA_EINVAL;
    size_t i=(a-base)/page;
    if(!b||b>pages-i||runs[i]!=b)return -NINJA_EINVAL;
    for(size_t j=0;j<b;++j)if(runs[i+j]!=(j?UINT32_MAX:b))return -NINJA_EINVAL;
    for(size_t j=0;j<b;++j)runs[i+j]=0;
    live-=b;memset(arena+i*page,0,b*page);
    return 0;
}
extern "C" int ninja_libcxx_probe();
extern "C" int ninja_libcxx_host_main(){
    for(unsigned i=0;i<100;++i){
        int result=ninja_libcxx_probe();
        if(result)return result;
        if(live)return 44;
    }
    return 0;
}
asm(".global _start\n"
    "_start:\n"
    "andq $-16,%rsp\n"
    "call ninja_libcxx_host_main\n"
    "movl %eax,%edi\n"
    "movl $60,%eax\n"
    "syscall\n"
    "ud2\n");
