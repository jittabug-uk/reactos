// Executed in ring 3 over the native bounded RAM file service.
#include <stdio.h>
#include <errno.h>
extern "C" int helium_stream_probe(){
    unsigned char b[300];
    FILE *f=fopen("/boot/abi","rb");
    if(!f||fread(b,4,3,f)!=2||!feof(f)||ferror(f)||ftell(f)!=10)return 1;
    if(fseek(f,0,SEEK_SET)||feof(f)||fgetc(f)!='N')return 2;
    if(fputc('x',f)!=EOF||!ferror(f))return 3;
    clearerr(f);
    if(ferror(f)||fclose(f))return 4;
    if(fopen("/tmp/runtime","w")||errno!=ENOSYS)return 5;
    f=fopen("/tmp/runtime","r+b");
    if(!f||fgetc(f)!='N'||ftell(f)!=1||fseek(f,0,SEEK_SET))return 6;
    for(unsigned i=0;i<300;++i)b[i]=static_cast<unsigned char>(i);
    if(fwrite(b,3,100,f)!=100||ftell(f)!=300||fflush(f)||fseek(f,0,SEEK_SET))return 7;
    for(auto &v:b)v=0;
    if(fread(b,3,100,f)!=100||feof(f)||ferror(f))return 8;
    for(unsigned i=0;i<300;++i)if(b[i]!=static_cast<unsigned char>(i))return 9;
    if(fgetc(f)!=EOF||!feof(f)||fseek(f,-1,SEEK_END)||feof(f)||fgetc(f)!=43)return 10;
    if(fread(b,static_cast<size_t>(-1),2,f)||!ferror(f)||errno!=EINVAL)return 11;
    if(fclose(f))return 12;
    return 0;
}
