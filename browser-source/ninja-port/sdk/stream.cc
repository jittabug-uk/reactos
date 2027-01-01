// Native unbuffered streams over the bounded Ninja file service.
// Write and append modes can create private named /tmp objects.
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
struct ninja_stdio_file { int fd; bool eof, error; };
namespace {
bool equal(const char *a,const char *b){
    while(*a&&*a==*b){++a;++b;}
    return *a==*b;
}
template<bool Writing> size_t transfer(void *p,size_t size,size_t count,FILE *f){
    if(!f){errno=EINVAL;return 0;}
    if(!size||!count)return 0;
    if(!p||count>static_cast<size_t>(-1)/size){errno=EINVAL;f->error=true;return 0;}
    auto *bytes=static_cast<unsigned char *>(p);
    size_t done=0, total=size*count;
    while(done<total){
        size_t n=total-done;
        if(n>256)n=256;
        ssize_t actual;
        if constexpr(Writing)actual=write(f->fd,bytes+done,n);
        else actual=read(f->fd,bytes+done,n);
        if(actual<0||static_cast<size_t>(actual)>n){f->error=true;break;}
        if(!actual){
            if constexpr(Writing){errno=EIO;f->error=true;}
            else f->eof=true;
            break;
        }
        done+=static_cast<size_t>(actual);
    }
    return done/size;
}
}
extern "C" FILE *fopen(const char *path,const char *mode){
    if(!path||!mode){errno=EINVAL;return nullptr;}
    int flags;
    if(equal(mode,"r")||equal(mode,"rb"))flags=O_RDONLY;
    else if(equal(mode,"r+")||equal(mode,"rb+")||equal(mode,"r+b"))flags=O_RDWR;
    else if(equal(mode,"w")||equal(mode,"wb"))flags=O_WRONLY|O_TRUNC|O_CREAT;
    else if(equal(mode,"w+")||equal(mode,"wb+")||equal(mode,"w+b"))flags=O_RDWR|O_TRUNC|O_CREAT;
    else if(equal(mode,"a")||equal(mode,"ab"))flags=O_WRONLY|O_APPEND|O_CREAT;
    else if(equal(mode,"a+")||equal(mode,"ab+")||equal(mode,"a+b"))flags=O_RDWR|O_APPEND|O_CREAT;
    else if(equal(mode,"wx")||equal(mode,"wbx"))flags=O_WRONLY|O_TRUNC|O_CREAT|O_EXCL;
    else if(equal(mode,"w+x")||equal(mode,"wb+x")||equal(mode,"w+bx"))flags=O_RDWR|O_TRUNC|O_CREAT|O_EXCL;
    else {errno=EINVAL;return nullptr;}
    auto *f=static_cast<FILE *>(malloc(sizeof(FILE)));
    if(!f)return nullptr;
    int fd=open(path,flags,0600);
    if(fd<0){int saved=errno;free(f);errno=saved;return nullptr;}
    if(flags==(O_WRONLY|O_APPEND|O_CREAT)&&lseek(fd,0,SEEK_END)<0){
        int saved=errno;close(fd);free(f);errno=saved;return nullptr;
    }
    *f={fd,false,false};
    return f;
}
extern "C" int fclose(FILE *f){
    if(!f){errno=EINVAL;return EOF;}
    int result=close(f->fd), saved=errno;
    free(f);
    if(result<0)errno=saved;
    return result<0?EOF:0;
}
extern "C" size_t fread(void *p,size_t n,size_t c,FILE *f){return transfer<false>(p,n,c,f);}
extern "C" size_t fwrite(const void *p,size_t n,size_t c,FILE *f){return transfer<true>(const_cast<void *>(p),n,c,f);}
extern "C" int fflush(FILE *){return 0;} // No buffered output, including fflush(NULL).
extern "C" int fseek(FILE *f,long off,int origin){
    if(!f){errno=EINVAL;return -1;}
    if(lseek(f->fd,off,origin)<0)return -1;
    f->eof=false;return 0;
}
extern "C" long ftell(FILE *f){
    if(!f){errno=EINVAL;return -1;}
    return lseek(f->fd,0,SEEK_CUR);
}
extern "C" int feof(FILE *f){return f&&f->eof;}
extern "C" int ferror(FILE *f){return f&&f->error;}
extern "C" void clearerr(FILE *f){if(f){f->error=false;f->eof=false;}}
extern "C" int fgetc(FILE *f){unsigned char c;return fread(&c,1,1,f)==1?c:EOF;}
extern "C" int fputc(int c,FILE *f){auto b=static_cast<unsigned char>(c);return fwrite(&b,1,1,f)==1?b:EOF;}
