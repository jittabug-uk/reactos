/* Compiled as real freestanding AMD64 C++, uses the original pinned
 * Chromium EINTR wrapper. Runs only in the trusted ring-3 test session. */
#include "base/posix/eintr_wrapper.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
static_assert(BUILDFLAG(IS_NINJA));
static_assert(BUILDFLAG(IS_POSIX));
static_assert(!BUILDFLAG(IS_LINUX));
static_assert(sizeof(off_t)==8);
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
    if(open("/tmp/runtime",O_CREAT|O_RDWR)!=-1||errno!=ENOSYS)return 9;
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
    if(realloc(grown,65537)||errno!=ENOMEM||memcmp(grown,"abcdef",6))return 16;
    if(calloc(static_cast<size_t>(-1),2)||errno!=ENOMEM)return 17;
    if(realloc(grown,16)!=grown)return 18;
    free(grown);
    auto *whole=static_cast<unsigned char *>(malloc(65536));
    if(!whole||malloc(1)||errno!=ENOMEM)return 19;
    memset(whole,0xa5,65536);
    if(whole[0]!=0xa5||whole[65535]!=0xa5)return 20;
    free(whole);free(nullptr);
    auto *again=static_cast<unsigned char *>(calloc(65536,1));
    if(!again||again[0]||again[65535])return 21;
    free(again);
    return 0;
}
