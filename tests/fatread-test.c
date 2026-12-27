#include "fatread.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
/* Sparse, synthetic FAT32 volume; reader is the only backend. */
#define SECTORS 70000
#define DATA 632
static uint8_t boot[512],fat[512],root[512],sub[512],file[512],second[512];
static unsigned calls;
static void w16(uint8_t *b,unsigned n,unsigned v){b[n]=v;b[n+1]=v>>8;}
static void w32(uint8_t *b,unsigned n,uint32_t v){w16(b,n,v);w16(b,n+2,v>>16);}
static int read_sector(void *ctx,uint64_t lba,uint8_t b[512]){
    (void)ctx;calls++;assert(lba<SECTORS);
    const uint8_t *a=lba==0?boot:lba==32?fat:lba==DATA?root:lba==DATA+1?sub:lba==DATA+2?file:lba==DATA+3?second:NULL;
    if(!a)return 0;
    memcpy(b,a,512);return 1;
}
static void entry(uint8_t *e,const char *name,unsigned kind,unsigned cl,unsigned size){
    memcpy(e,name,11);e[11]=kind;w16(e,26,cl);w32(e,28,size);
}
static void list(void *ctx,uint32_t cl,int dir,uint32_t n,const char *name){
    unsigned *i=ctx;
    if(*i==0)assert(dir&&cl==3&&!strcmp(name,"DOCS")&&!n);
    if(*i==1)assert(!dir&&cl==4&&!strcmp(name,"HELLO.TXT")&&n==600);
    ++*i;
}
int main(void){
    w16(boot,11,512);boot[13]=1;w16(boot,14,32);boot[16]=1;
    w32(boot,32,SECTORS);w32(boot,36,600);w32(boot,44,2);boot[510]=0x55;boot[511]=0xaa;
    w32(fat,8,0x0fffffff);w32(fat,12,0x0fffffff);w32(fat,16,5);w32(fat,20,0x0fffffff);
    entry(root,"DOCS       ",16,3,0);entry(root+32,"HELLO   TXT",0,4,600);
    memset(file,'A',512);memset(second,'B',512);
    struct fatread f;assert(fatread_open(&f,read_sector,NULL,SECTORS));
    unsigned i=0,n=0;assert(fatread_list(&f,f.root,list,&i,&n)&&n==2&&i==2);
    uint8_t preview[1024];assert(fatread_preview(&f,4,600,preview,&n)&&n==600&&preview[511]=='A'&&preview[512]=='B');
    w32(fat,16,4);assert(!fatread_preview(&f,4,600,preview,&n));
    w32(fat,16,0x0ffffff7);assert(!fatread_preview(&f,4,600,preview,&n));
    assert(!fatread_list(&f,69999,list,&i,&n));
    assert(!fatread_open(&f,read_sector,NULL,1000));
    puts("PASS: read-only FAT32 geometry, directory, chained file preview, loop/bad cluster and bounds refusal");
}
