#include "install.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SIZE ((size_t)(INSTALL_END+8)*512)
static uint8_t *disk,*recipe;
static uint32_t length,records;
static unsigned writes,flushes,fail_write,fail_flush,corrupt_read;
static void put(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(i*8));}
static uint32_t crc(const uint8_t *p,uint32_t n){
    uint32_t c=~0u;
    while(n--){c^=*p++;for(unsigned j=0;j<8;j++)c=(c>>1)^(0xedb88320u&(0u-(c&1u)));}
    return ~c;
}
static void finish(void){put(recipe+24,records);put(recipe+28,length-40);put(recipe+32,crc(recipe+40,length-40));}
static void append(uint32_t lba,unsigned n,unsigned kind,const uint8_t *p){
    put(recipe+length,lba);put(recipe+length+8,n);put(recipe+length+12,kind);length+=16;
    if(!kind){memcpy(recipe+length,p,n*512u);length+=n*512u;}
    records++;
}
static int read_disk(void *x,uint32_t l,unsigned n,uint8_t *p){
    (void)x;assert(n&&l<INSTALL_END&&n<=INSTALL_END-l);
    memcpy(p,disk+(size_t)l*512,n*512u);
    if(corrupt_read&&writes&&l==1)p[0]^=1;
    return 1;
}
static int write_disk(void *x,uint32_t l,unsigned n,const uint8_t *p){
    (void)x;assert(n&&l<INSTALL_END&&n<=INSTALL_END-l);
    if(++writes==fail_write)return 0;
    memcpy(disk+(size_t)l*512,p,n*512u);return 1;
}
static int flush_disk(void *x){(void)x;return ++flushes!=fail_flush;}
static void mbr(uint8_t *p){
    memset(p,0,512);p[450]=7;put(p+454,INSTALL_FIRST);put(p+458,INSTALL_COUNT);
    p[466]=7;put(p+470,INSTALL_END);put(p+474,8);p[510]=0x55;p[511]=0xaa;
}
int main(int argc,char **argv){
    struct boot_recipe r;
    if(argc==2){
        FILE *f=fopen(argv[1],"rb");assert(f);assert(!fseek(f,0,SEEK_END));long n=ftell(f);
        assert(n>0&&n<=32*1024*1024);rewind(f);uint8_t *buf=malloc((size_t)n);assert(buf);
        assert(fread(buf,1,(size_t)n,f)==(size_t)n);fclose(f);
        assert(boot_recipe_validate(buf,(uint32_t)n,&r));free(buf);
        puts("PASS: real GRUB boot recipe validated");return 0;
    }
    disk=malloc(SIZE);recipe=calloc(1,4000000);assert(disk&&recipe);
    uint8_t old[512],source[512],vbr[512]={0};
    mbr(old);put(old+440,0x1234abcd);memset(old,0xa5,440);
    mbr(source);memset(source,0x88,440);source[446]=0x80;source[450]=0xef;
    vbr[12]=2;vbr[13]=1;vbr[14]=32;vbr[16]=2;put(vbr+28,INSTALL_FIRST);put(vbr+32,INSTALL_COUNT);
    put(vbr+36,1600);put(vbr+44,2);vbr[510]=0x55;vbr[511]=0xaa;
    memcpy(recipe,"NINJABT1",8);put(recipe+8,INSTALL_FIRST);put(recipe+16,INSTALL_COUNT);length=40;
    append(0,1,0,source);
    for(uint32_t l=1;l<INSTALL_FIRST;){unsigned n=INSTALL_FIRST-l>128?128:INSTALL_FIRST-l;append(l,n,0x124,NULL);l+=n;}
    append(INSTALL_FIRST,1,0,vbr);
    for(uint32_t l=INSTALL_FIRST+1;l<INSTALL_END;){unsigned n=INSTALL_END-l>128?128:INSTALL_END-l;append(l,n,0x100,NULL);l+=n;}
    finish();assert(boot_recipe_validate(recipe,length,&r));
    struct fat32_ops ops={read_disk,write_disk,flush_disk,NULL};
    memset(disk,0x5a,SIZE);memcpy(disk,old,512);
    assert(!install_layout_validate(old,INSTALL_END+7));
    old[478]=1;assert(!install_layout_validate(old,INSTALL_END+8));old[478]=0;
    recipe[length-1]^=1;assert(!boot_recipe_validate(recipe,length,&r));recipe[length-1]^=1;
    /* Recompute CRC after creating a hole: geometry validation must still reject. */
    unsigned second=40+16+512;recipe[second]=2;finish();assert(!boot_recipe_validate(recipe,length,&r));
    recipe[second]=1;finish();assert(boot_recipe_validate(recipe,length,&r));
    disk[100]^=1;assert(!boot_install_apply(&r,old,INSTALL_END+8,&ops,NULL)&&writes==0);disk[100]^=1;
    fail_write=3;assert(boot_install_apply(&r,old,INSTALL_END+8,&ops,NULL)==-1);assert(!memcmp(disk,old,512));
    writes=flushes=fail_write=0;fail_flush=1;
    assert(boot_install_apply(&r,old,INSTALL_END+8,&ops,NULL)==-1);assert(!memcmp(disk,old,512));
    writes=flushes=fail_flush=0;corrupt_read=1;
    assert(boot_install_apply(&r,old,INSTALL_END+8,&ops,NULL)==-1);assert(!memcmp(disk,old,512));
    writes=flushes=corrupt_read=0;
    assert(boot_install_apply(&r,old,INSTALL_END+8,&ops,NULL)==1);
    assert(!memcmp(disk,source,440)&&!memcmp(disk+440,old+440,6)&&disk[446]==0x80&&disk[450]==0xef);
    assert(!memcmp(disk+451,old+451,61));
    assert(!memcmp(disk+(size_t)INSTALL_FIRST*512,vbr,512));
    for(size_t i=(size_t)INSTALL_END*512;i<SIZE;i++)assert(disk[i]==0x5a);
    free(disk);free(recipe);
    puts("PASS: install CRC, exact partition layout, stale MBR, write/flush/readback failures, preserved data and disk signature");
    return 0;
}
