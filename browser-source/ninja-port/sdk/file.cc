/* Experimental freestanding Ninja POSIX-shaped SDK, AMD64 only.
 * Never linked into the kernel or used as the host libc. The caller must
 * be in a session with NINJA_FEATURE_FILES and live thread TLS. */
#include "user-abi.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static long call(uint64_t n,uint64_t a=0,uint64_t b=0,uint64_t c=0){
    __asm__ volatile("int $0x80":"+a"(n):"D"(a),"S"(b),"d"(c):"cc","memory");
    return static_cast<long>(n);
}
extern "C" int *ninja_errno_location(){
    long base=call(NINJA_SYS_GETTLS);
    if(base<=0)__builtin_trap(); // SDK is not supported outside a TLS session.
    return reinterpret_cast<int *>(static_cast<uint64_t>(base)+128);
}
static long result(long r){
    if(r>=0)return r;
    errno=static_cast<int>(-r);return -1;
}
extern "C" int open(const char *path,int flags,...){
    if(!path){errno=EFAULT;return -1;}
    constexpr int supported=3|O_TRUNC|O_APPEND|O_CREAT|O_EXCL;
    if(flags<0||(flags&~supported)){errno=ENOSYS;return -1;}
    int access=flags&3;
    if(access>O_RDWR||(!access&&(flags&(O_TRUNC|O_APPEND)))||
       ((flags&O_EXCL)&&!(flags&O_CREAT))){errno=EINVAL;return -1;}
    uint64_t native=static_cast<uint64_t>(access+1);
    if(flags&O_TRUNC)native|=NINJA_OPEN_TRUNC;
    if(flags&O_APPEND)native|=NINJA_OPEN_APPEND;
    if(flags&O_CREAT)native|=NINJA_OPEN_CREATE;
    if(flags&O_EXCL)native|=NINJA_OPEN_EXCL;
    // Native OPEN takes explicit length. Bounded string scan in user space.
    size_t n=0;while(n<33&&path[n])++n;
    if(!n||n>32){errno=EINVAL;return -1;}
    return static_cast<int>(result(call(NINJA_SYS_OPEN,
        reinterpret_cast<uint64_t>(path),n,native)));
}
extern "C" ssize_t read(int fd,void *buf,size_t n){
    if(n>NINJA_IO_LIMIT)n=NINJA_IO_LIMIT;
    return result(call(NINJA_SYS_READ,fd,reinterpret_cast<uint64_t>(buf),n));
}
extern "C" ssize_t write(int fd,const void *buf,size_t n){
    if(n>NINJA_IO_LIMIT)n=NINJA_IO_LIMIT;
    return result(call(NINJA_SYS_WRITE,fd,reinterpret_cast<uint64_t>(buf),n));
}
extern "C" off_t lseek(int fd,off_t offset,int whence){
    return result(call(NINJA_SYS_SEEK,fd,offset,whence));
}
extern "C" int close(int fd){
    return static_cast<int>(result(call(NINJA_SYS_CLOSE,fd)));
}
extern "C" int fstat(int fd,struct stat *out){
    if(!out){errno=EFAULT;return -1;}
    // Native stat is bigger than this intentionally minimal SDK layout.
    // Keep the output untouched if the kernel rejects the handle.
    ninja_file_stat native{};
    if(result(call(NINJA_SYS_FSTAT,fd,reinterpret_cast<uint64_t>(&native),sizeof(native)))<0)return -1;
    out->st_size=static_cast<off_t>(native.size);return 0;
}

extern "C" int unlink(const char *path){
    if(!path){errno=EFAULT;return -1;}
    size_t n=0;while(n<33&&path[n])++n;
    if(!n||n>32){errno=EINVAL;return -1;}
    return static_cast<int>(result(call(NINJA_SYS_UNLINK,
        reinterpret_cast<uint64_t>(path),n,0)));
}
extern "C" int remove(const char *path){return unlink(path);}
