#include "install.h"
#include "volume.h"
#include <stddef.h>
#define HEADER 40u
#define RECORD 16u
#define MAX_RECIPE (32u*1024u*1024u)
static uint32_t u32(const uint8_t *p){
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static uint64_t u64(const uint8_t *p){return u32(p)|(uint64_t)u32(p+4)<<32;}
static int eq(const uint8_t *a,const uint8_t *b,unsigned n){
    for(unsigned i=0;i<n;i++)if(a[i]!=b[i])return 0;
    return 1;
}
static uint32_t crc(const uint8_t *p,uint32_t n){
    uint32_t c=~0u;
    for(uint32_t i=0;i<n;i++){c^=p[i];for(unsigned j=0;j<8;j++)c=(c>>1)^(0xedb88320u&(0u-(c&1u)));}
    return ~c;
}
int install_layout_validate(const uint8_t mbr[512],uint64_t sectors){
    if(!mbr||mbr[510]!=0x55||mbr[511]!=0xaa||sectors<=INSTALL_END)return 0;
    if((mbr[446]!=0&&mbr[446]!=0x80)||mbr[462]!=0||
       (mbr[450]!=7&&mbr[450]!=0x0b&&mbr[450]!=0x0c&&mbr[450]!=0xef)||
       u32(mbr+454)!=INSTALL_FIRST||u32(mbr+458)!=INSTALL_COUNT||
       mbr[466]!=7||u32(mbr+470)!=INSTALL_END||!u32(mbr+474)||
       u32(mbr+474)>sectors-INSTALL_END)return 0;
    for(unsigned i=478;i<510;i++)if(mbr[i])return 0;
    return 1;
}
static int next(const uint8_t *data,uint32_t size,uint32_t *off,
                uint32_t *lba,unsigned *count,unsigned *kind,const uint8_t **payload){
    if(*off>size||size-*off<RECORD)return 0;
    const uint8_t *r=data+*off;
    uint64_t pos=u64(r);
    *count=u32(r+8);*kind=u32(r+12);
    if(pos>=INSTALL_END||!*count||*count>FAT32_BATCH||*count>INSTALL_END-pos||
       (*kind!=0&&(*kind<0x100||*kind>0x1ff)))return 0;
    *lba=(uint32_t)pos;*off+=RECORD;*payload=data+*off;
    if(!*kind){
        unsigned bytes=*count*512u;
        if(bytes>size-*off)return 0;
        *off+=bytes;
    }
    return 1;
}
int boot_recipe_validate(const uint8_t *data,uint32_t size,struct boot_recipe *out){
    if(!out)return 0;
    *out=(struct boot_recipe){0};
    if(!data||size<HEADER||size>MAX_RECIPE||!eq(data,(const uint8_t *)"NINJABT1",8)||
       u64(data+8)!=INSTALL_FIRST||u64(data+16)!=INSTALL_COUNT||
       u32(data+28)!=size-HEADER||u32(data+36)||
       crc(data+HEADER,size-HEADER)!=u32(data+32))return 0;
    uint32_t records=u32(data+24),off=HEADER,end=0;int vbr=0;
    if(!records||records>INSTALL_END)return 0;
    for(uint32_t i=0;i<records;i++){
        uint32_t lba;unsigned n,k;const uint8_t *p;
        if(!next(data,size,&off,&lba,&n,&k,&p)||lba!=end)return 0;
        if(lba==0){
            if(n!=1||k||!install_layout_validate(p,UINT64_C(0x100000000))||
               p[446]!=0x80||p[450]!=0xef)return 0;
        }
        if(lba<INSTALL_FIRST&&n>INSTALL_FIRST-lba)return 0;
        if(lba==INSTALL_FIRST){
            struct volume_info v;
            if(k||n!=1||volume_inspect(p,INSTALL_COUNT,&v)!=VOL_FAT32||
               v.total_sectors!=INSTALL_COUNT||u32(p+28)!=INSTALL_FIRST)return 0;
            vbr=1;
        }
        end+=n;
    }
    if(off!=size||end!=INSTALL_END||!vbr)return 0;
    *out=(struct boot_recipe){data,size,records};return 1;
}
/* Single-threaded installer; never place a transfer buffer on the kernel stack. */
static uint8_t expected[FAT32_BATCH*512],actual[FAT32_BATCH*512];
int boot_install_apply(const struct boot_recipe *recipe,const uint8_t old_mbr[512],
                       uint64_t sectors,const struct fat32_ops *ops,void *ctx){
    struct boot_recipe r;
    uint8_t original[512],publish[512];
    if(!recipe||!ops||!ops->read||!ops->write||!ops->flush||
       !install_layout_validate(old_mbr,sectors)||
       !boot_recipe_validate(recipe->data,recipe->size,&r)||
       !ops->read(ctx,0,1,original)||!eq(original,old_mbr,512))return 0;
    for(unsigned j=0;j<512;j++)publish[j]=original[j];
    /* Do not overwrite the disk signature or data partition table. */
    const uint8_t *mbr=r.data+HEADER+RECORD;
    for(unsigned j=0;j<440;j++)publish[j]=mbr[j];
    publish[446]=0x80;publish[450]=0xef;
    for(unsigned phase=0;phase<2;phase++){
        uint32_t off=HEADER;
        if(ops->progress)ops->progress(ctx,phase?"VERIFYING BOOT PARTITION AND LOADER":"WRITING BOOT PARTITION AND LOADER");
        for(uint32_t i=0;i<r.records;i++){
            uint32_t lba;unsigned n,k;const uint8_t *p;
            if(!next(r.data,r.size,&off,&lba,&n,&k,&p))return -1;
            if(!lba)continue;
            if(k){for(unsigned j=0;j<n*512u;j++)expected[j]=(uint8_t)k;p=expected;}
            if(!phase){if(!ops->write(ctx,lba,n,p))return -1;}
            else if(!ops->read(ctx,lba,n,actual)||!eq(actual,p,n*512u))return -1;
        }
        if(!phase&&!ops->flush(ctx))return -1;
    }
    if(!ops->read(ctx,0,1,actual)||!eq(actual,original,512))return -1;
    if(ops->progress)ops->progress(ctx,"PUBLISHING MBR BOOT CODE");
    if(!ops->write(ctx,0,1,publish)||!ops->flush(ctx)||!ops->read(ctx,0,1,actual)||
       !eq(actual,publish,512))return -1;
    return 1;
}
