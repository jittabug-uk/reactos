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
    if(fopen("/boot/abi","w")||errno!=EACCES)return 5;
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
    f=fopen("/tmp/runtime","a+b");
    if(!f||ftell(f)!=0||fgetc(f)!=0||fseek(f,0,SEEK_SET))return 13;
    if(fputc(90,f)!=90||ftell(f)!=301||fseek(f,0,SEEK_SET)||
       fputc(91,f)!=91||ftell(f)!=302||fseek(f,-2,SEEK_END))return 14;
    if(fgetc(f)!=90||fgetc(f)!=91||fclose(f))return 15;
    f=fopen("/tmp/runtime","ab");
    if(!f||ftell(f)!=302||fseek(f,0,SEEK_SET)||fputc(92,f)!=92||
       ftell(f)!=303||fgetc(f)!=EOF||!ferror(f)||fclose(f))return 22;
    if(fopen("/tmp/missing","r")||errno!=ENOENT||
       fopen("/tmp/runtime","wx")||errno!=EEXIST)return 23;
    f=fopen("/tmp/runtime","wb+");
    if(!f||ftell(f)!=0||fgetc(f)!=EOF||!feof(f)||fseek(f,0,SEEK_SET))return 16;
    if(fseek(f,299,SEEK_SET)||fputc(43,f)!=43||fseek(f,0,SEEK_SET))return 17;
    if(fread(b,1,300,f)!=300)return 18;
    for(unsigned i=0;i<299;++i)if(b[i])return 19;
    if(b[299]!=43||fseek(f,0,SEEK_SET))return 20;
    for(unsigned i=0;i<300;++i)b[i]=static_cast<unsigned char>(i);
    if(fwrite(b,1,300,f)!=300||fclose(f))return 21;
    // Unlink an open object, recreate its name, and prove both handles
    // still refer to separate objects. Neither can alter /tmp/runtime.
    f=fopen("/tmp/helium-probe","w+b");
    if(!f||fputc('A',f)!='A'||fseek(f,0,SEEK_SET))return 24;
    if(remove("/tmp/helium-probe")||fopen("/tmp/helium-probe","rb")||errno!=ENOENT)return 25;
    FILE *g=fopen("/tmp/helium-probe","w+x");
    if(!g||fputc('B',g)!='B'||fseek(g,0,SEEK_SET))return 26;
    if(fgetc(f)!='A'||fgetc(g)!='B'||fclose(f)||fclose(g))return 27;
    if(remove("/tmp/helium-probe")||remove("/tmp/helium-probe")!=-1||errno!=ENOENT)return 28;
    if(remove("/tmp/runtime")!=-1||errno!=EACCES)return 29;
    return 0;
}
