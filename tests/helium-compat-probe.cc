/* Compiled as real freestanding AMD64 C++, uses the original pinned
 * Chromium EINTR wrapper. Runs only in the trusted ring-3 test session. */
#include "base/posix/eintr_wrapper.h"
#include "user-abi.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <new>
static_assert(BUILDFLAG(IS_NINJA));
static_assert(BUILDFLAG(IS_POSIX));
static_assert(!BUILDFLAG(IS_LINUX));
static_assert(sizeof(off_t)==8);
#ifdef NINJA_REAL_LIBCXX_PROBE
extern "C" int ninja_libcxx_probe();
#endif
extern "C" int helium_compat_probe(){
    char b[10]{};
    int fd=HANDLE_EINTR(open("/boot/abi",O_RDONLY));
    if(fd<2)return 1;
    if(HANDLE_EINTR(read(fd,b,5))!=5||b[0]!='N'||b[4]!='A')return 2;
    if(lseek(fd,-2,SEEK_CUR)!=3||lseek(fd,-4,SEEK_END)!=6)return 3;
    if(HANDLE_EINTR(read(fd,b,4))!=4||b[0]!='F'||b[3]!='E')return 4;
    if(HANDLE_EINTR(read(fd,b,1))!=0)return 5;
    struct stat st{};
    if(fstat(fd,&st)||st.st_size!=10)return 6;
    if(write(fd,b,1)!=-1||errno!=EACCES)return 7;
    if(IGNORE_EINTR(close(fd))||read(fd,b,1)!=-1||errno!=EBADF)return 8;
    if(open("/tmp/runtime",O_CLOEXEC|O_RDWR)!=-1||errno!=ENOSYS)return 9;
    // errno must be independent of the native ABI result register, and TLS
    // must not overlap the existing test token stored at FS:0.
    errno=EINTR;int tries=0;
    if(HANDLE_EINTR((++tries==1?-1:5))!=5||tries!=2)return 10;
    // Exercise the actual native page ABI underneath C allocation symbols.
    auto *a=static_cast<unsigned char *>(calloc(32,1));
    if(!a||reinterpret_cast<uintptr_t>(a)%16)return 11;
    for(unsigned i=0;i<32;++i)if(a[i])return 12;
    memcpy(a,"abcdef",7);
    memmove(a+2,a,6);
    if(memcmp(a,"ababcdef",8)||strlen("helium")!=6)return 13;
    memmove(a,a+2,6);
    if(memcmp(a,"abcdef",6))return 14;
    auto *grown=static_cast<unsigned char *>(realloc(a,5000));
    if(!grown||memcmp(grown,"abcdef",6))return 15;
    constexpr size_t heap_bytes=size_t(NINJA_HEAP_MAX_PAGES)*NINJA_ABI_PAGE_SIZE;
    if(realloc(grown,heap_bytes+1)||errno!=ENOMEM||memcmp(grown,"abcdef",6))return 16;
    if(calloc(static_cast<size_t>(-1),2)||errno!=ENOMEM)return 17;
    if(realloc(grown,16)!=grown)return 18;
    free(grown);
    auto *whole=static_cast<unsigned char *>(malloc(heap_bytes));
    if(!whole||malloc(1)||errno!=ENOMEM)return 19;
    // Touch every page, including both sides of each page-table boundary.
    for(size_t off=0;off<heap_bytes;off+=NINJA_ABI_PAGE_SIZE)whole[off]=0xa5;
    whole[heap_bytes-1]=0x5a;
    for(size_t off=0;off<heap_bytes;off+=NINJA_ABI_PAGE_SIZE)if(whole[off]!=0xa5)return 20;
    if(whole[heap_bytes-1]!=0x5a)return 20;
    free(whole);free(nullptr);
    auto *again=static_cast<unsigned char *>(calloc(256*1024,1));
    if(!again||again[0]||again[256*1024-1])return 21;
    for(size_t off=0;off<256*1024;off+=NINJA_ABI_PAGE_SIZE)if(again[off])return 21;
    again[0]=0x42;again[256*1024-1]=0x69;
    auto *larger=static_cast<unsigned char *>(realloc(again,512*1024));
    if(!larger||larger[0]!=0x42||larger[256*1024-1]!=0x69)return 22;
    free(larger);
    // 300 24-byte objects must fit in at most three 4 KiB slabs.
    void *small[300]{};
    unsigned pages=0;
    for(unsigned i=0;i<300;++i){
        small[i]=malloc(24);
        if(!small[i]||reinterpret_cast<uintptr_t>(small[i])%16)return 23;
        auto address=reinterpret_cast<uintptr_t>(small[i]);
        bool known=false;
        for(unsigned j=0;j<i;++j){
            auto prior=reinterpret_cast<uintptr_t>(small[j]);
            if(prior==address)return 24;
            if(prior/NINJA_ABI_PAGE_SIZE==address/NINJA_ABI_PAGE_SIZE)known=true;
        }
        if(!known)++pages;
        memset(small[i],i,24);
    }
    if(pages!=3)return 25;
    auto *discarded=small[4];free(discarded);
    small[4]=calloc(24,1);
    if(small[4]!=discarded)return 26;
    for(unsigned i=0;i<24;++i)if(static_cast<unsigned char *>(small[4])[i])return 27;
    for(unsigned i=0;i<300;++i)free(small[i]);
    // Ordinary, array, placement, nonthrowing and over-aligned C++ new/delete.
    auto *value=new int(123);
    __asm__ volatile("" : "+r"(value) :: "memory");
    if(*value!=123)return 28;
    delete value;
    auto *array=new(std::nothrow) unsigned char[33];
    if(!array)return 29;
    array[32]=0x5a;
    __asm__ volatile("" : "+r"(array) :: "memory");
    if(array[32]!=0x5a)return 30;
    delete[] array;
    alignas(int) unsigned char storage[sizeof(int)];
    auto *placed=new(storage) int(42);
    if(*placed!=42)return 31;
    struct alignas(1024) Aligned { unsigned value; };
    auto *aligned=new(std::nothrow) Aligned{77};
    if(!aligned||reinterpret_cast<uintptr_t>(aligned)%1024||aligned->value!=77)return 32;
    delete aligned;
    if(::operator new(heap_bytes+1,std::nothrow)!=nullptr||errno!=ENOMEM)return 33;
    // Every empty slab must have been returned to the native heap.
    auto *all=malloc(heap_bytes);
    if(!all)return 34;
    free(all);
#ifdef NINJA_REAL_LIBCXX_PROBE
    return ninja_libcxx_probe();
#else
    return 0;
#endif
}
