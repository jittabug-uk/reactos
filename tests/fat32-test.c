#include "fat32.h"
#include "volume.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define N 131072u
static uint8_t *disk;
static int fail_write;
static unsigned writes;
static int rd(void *ctx,uint32_t off,unsigned n,uint8_t *p){
    (void)ctx;assert(n&&off<N&&n<=N-off);
    memcpy(p,disk+(size_t)off*512,(size_t)n*512);return 1;
}
static int wr(void *ctx,uint32_t off,unsigned n,const uint8_t *p){
    (void)ctx;assert(n&&off<N&&n<=N-off);
    if(fail_write&&++writes>=2)return 0;
    memcpy(disk+(size_t)off*512,p,(size_t)n*512);return 1;
}
static int flush(void *ctx){(void)ctx;return 1;}
int main(void){
    struct fat32_plan p;
    assert(!fat32_plan(0,1000,1,&p));
    assert(fat32_plan(206848,468652032,1,&p)&&p.spc==64&&p.clusters>=65525);
    assert(fat32_plan(4096,N,0x12345678,&p));
    assert((uint64_t)p.fat_sectors*128>=p.clusters+2);
    disk=malloc((size_t)N*512);assert(disk);memset(disk,0xa5,(size_t)N*512);
    const struct fat32_ops ops={rd,wr,flush,NULL};
    fail_write=1;assert(!fat32_format(&p,&ops,NULL));assert(disk[510]==0&&disk[511]==0);
    fail_write=0;assert(fat32_format(&p,&ops,NULL));
    struct volume_info v;
    assert(volume_inspect(disk,N,&v)==VOL_FAT32);
    assert(!memcmp(disk,disk+6*512,512));
    assert(!memcmp(disk+32*512,disk+(32+p.fat_sectors)*512,(size_t)p.fat_sectors*512));
    assert(disk[(size_t)(32+2*p.fat_sectors+p.spc)*512]==0xa5);
    /* Synthetic NTFS BPB: verify recognition, not a claim of a mounted volume. */
    uint8_t b[512]={0};memcpy(b+3,"NTFS    ",8);b[12]=2;b[13]=8;
    b[42]=2;b[48]=4;b[56]=8;b[510]=0x55;b[511]=0xaa;
    assert(volume_inspect(b,N,&v)==VOL_NTFS&&v.mft_lcn==4);
    b[13]=3;assert(volume_inspect(b,N,&v)==VOL_UNKNOWN);
    free(disk);puts("PASS: FAT32 geometry, bounded writes, boot/FAT copies, failed-write invalidation and NTFS BPB detection");
}
