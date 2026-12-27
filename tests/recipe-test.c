#include "ntfs_recipe.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t blob[40+16+512+16+16+512];
static uint8_t disk[2][512];
static unsigned writes;
static void p32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static uint32_t crc(const uint8_t *p,unsigned n){
    uint32_t v=~0u;for(unsigned i=0;i<n;i++){v^=p[i];for(unsigned j=0;j<8;j++)v=(v>>1)^(0xedb88320u&(0u-(v&1u)));}return ~v;
}
static void checksum(void){p32(blob+32,crc(blob+40,sizeof(blob)-40));}
static int read_test(void *ctx,uint32_t off,unsigned n,uint8_t *p){
    (void)ctx;assert(n==1);if(off==0||off==131071)memcpy(p,disk[off!=0],512);
    else {assert(off==8);memset(p,0xff,512);}return 1;
}
static int write_test(void *ctx,uint32_t off,unsigned n,const uint8_t *p){
    (void)ctx;assert(n==1);writes++;
    if(off==0||off==131071)memcpy(disk[off!=0],p,512);
    else {assert(off==8);for(unsigned i=0;i<512;i++)assert(p[i]==0xff);}return 1;
}
static int flush_test(void *ctx){(void)ctx;return 1;}
int main(void){
    memcpy(blob,"NINJANT1",8);p32(blob+8,4096);p32(blob+16,131072);p32(blob+24,3);p32(blob+28,sizeof(blob)-40);
    uint8_t *r=blob+40;p32(r+8,1);
    uint8_t *v=r+16;memcpy(v+3,"NTFS    ",8);v[12]=2;v[13]=8;p32(v+28,4096);p32(v+40,131071);p32(v+48,4);p32(v+56,8);v[510]=0x55;v[511]=0xaa;
    r+=528;p32(r,8);p32(r+8,1);p32(r+12,0x1ff);
    r+=16;p32(r,131071);p32(r+8,1);memcpy(r+16,v,512);
    checksum();struct ntfs_recipe recipe;
    assert(ntfs_recipe_validate(blob,sizeof(blob),&recipe));
    struct fat32_ops ops={read_test,write_test,flush_test,NULL};
    blob[32]^=1;assert(!ntfs_recipe_apply(&recipe,&ops,NULL)&&!writes);blob[32]^=1;
    p32(blob+40+528,0);checksum();assert(!ntfs_recipe_validate(blob,sizeof(blob),&recipe));
    p32(blob+40+528,8);checksum();assert(ntfs_recipe_validate(blob,sizeof(blob),&recipe));
    assert(ntfs_recipe_apply(&recipe,&ops,NULL)&&writes==5&&!memcmp(disk[0],v,512)&&!memcmp(disk[1],v,512));
    puts("PASS: NTFS recipe CRC, extent bounds/order and primary-last write path");
}
