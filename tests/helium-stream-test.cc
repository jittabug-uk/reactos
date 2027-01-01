// Host execution of the same stream adapter and native fixture.
// The only substitutions are the low-level file service and errno.
#include <cassert>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
namespace {
char boot[]="/tmp/ninja-boot-XXXXXX", ram[]="/tmp/ninja-ram-XXXXXX";
char dir[]="/tmp/ninja-files-XXXXXX", named[128];
}
extern "C" int *ninja_errno_location(){return &errno;}
extern "C" int ninja_stream_open(const char *path,int flags,...){
    if(!strcmp(path,"/boot/abi")){
        if(flags!=O_RDONLY){errno=EACCES;return -1;}
        return open(boot,flags);
    }
    if(!strcmp(path,"/tmp/runtime"))return open(ram,flags,0600);
    if(!strcmp(path,"/tmp/helium-probe"))return open(named,flags,0600);
    errno=ENOENT;return -1;
}
extern "C" ssize_t ninja_stream_read(int fd,void *buf,size_t n){assert(n<=256);return read(fd,buf,n);}
extern "C" ssize_t ninja_stream_write(int fd,const void *buf,size_t n){assert(n<=256);return write(fd,buf,n);}
extern "C" off_t ninja_stream_lseek(int fd,off_t off,int origin){return lseek(fd,off,origin);}
extern "C" int ninja_stream_close(int fd){return close(fd);}
extern "C" int ninja_stream_remove(const char *path){
    if(!strcmp(path,"/tmp/helium-probe"))return unlink(named);
    if(!strcmp(path,"/tmp/runtime")||!strcmp(path,"/boot/abi")){errno=EACCES;return -1;}
    errno=ENOENT;return -1;
}
extern "C" int helium_stream_probe();
int main(){
    int b=mkstemp(boot), r=mkstemp(ram);
    assert(b>=0&&r>=0&&mkdtemp(dir));
    assert(snprintf(named,sizeof(named),"%s/probe",dir)>0);
    assert(write(b,"NINJA-FILE",10)==10&&write(r,"NINJA-USER",10)==10);
    assert(close(b)==0&&close(r)==0);
    assert(helium_stream_probe()==0);
    assert(unlink(boot)==0&&unlink(ram)==0&&rmdir(dir)==0);
    puts("PASS: native stream wrapper, partial items, 256-byte chunks, EOF/seek, read-only error, append, truncation, sparse gap, create/unlink-open/recreate, overflow");
}
