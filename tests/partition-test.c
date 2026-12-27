#include "partition.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SECTORS 2048
static uint8_t image[SECTORS*512];
static struct partition_table table;
static uint64_t fail_lba=UINT64_MAX;
static int read_test(void *ctx,uint64_t lba,uint8_t sector[512]){
    (void)ctx;
    if(lba>=SECTORS||lba==fail_lba)return 0;
    memcpy(sector,image+lba*512,512);return 1;
}
static void load(const char *name){
    FILE *f=fopen(name,"rb");assert(f);
    assert(fread(image,1,sizeof(image),f)==sizeof(image));fclose(f);
}
int main(int argc,char **argv){
    assert(argc==3);
    load(argv[1]);
    assert(partition_read(read_test,0,SECTORS,&table)==PART_MBR);
    assert(table.count==1&&table.entries[0].first==64&&table.entries[0].last==191&&table.entries[0].mbr_type==7);
    memcpy(image+462,image+446,16); /* overlap */
    assert(partition_read(read_test,0,SECTORS,&table)==PART_INVALID&&table.count==0);
    load(argv[1]);image[510]=0;
    assert(partition_read(read_test,0,SECTORS,&table)==PART_NONE);
    load(argv[2]);
    assert(partition_read(read_test,0,SECTORS,&table)==PART_GPT);
    assert(table.count==1&&table.entries[0].index==1&&table.entries[0].first==64&&table.entries[0].last==191);
    image[512+16]^=1;
    assert(partition_read(read_test,0,SECTORS,&table)==PART_INVALID&&table.count==0);
    load(argv[2]);image[1024+56]^=1;
    assert(partition_read(read_test,0,SECTORS,&table)==PART_INVALID&&table.count==0);
    load(argv[2]);fail_lba=2;
    assert(partition_read(read_test,0,SECTORS,&table)==PART_IO&&table.count==0);
    puts("PASS: MBR bounds/overlap, GPT header and array CRC, failed reads");
    return 0;
}
