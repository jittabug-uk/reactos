#include "ntfs_recipe.h"
#include "volume.h"
#include <stddef.h>
#define HEAD 40u
#define REC 16u
#define MAX_BODY (64u*1024u*1024u)
static uint8_t work[FAT32_BATCH*512],verify[FAT32_BATCH*512];
static uint32_t le32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint64_t le64(const uint8_t *p){return le32(p)|(uint64_t)le32(p+4)<<32;}
static uint32_t crc(const uint8_t *p,uint32_t n){
    uint32_t v=UINT32_MAX;
    for(uint32_t i=0;i<n;i++){
        v^=p[i];
        for(unsigned j=0;j<8;j++)v=(v>>1)^(0xedb88320u&(0u-(v&1u)));
    }
    return v^UINT32_MAX;
}
static int same(const uint8_t *a,const uint8_t *b,unsigned n){for(unsigned i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
struct extent {uint32_t lba,n,kind;const uint8_t *payload;};
static int decode(const uint8_t *data,uint32_t size,uint32_t *off,struct extent *e){
    if(*off>size||size-*off<REC)return 0;
    const uint8_t *p=data+*off;uint64_t lba=le64(p);
    uint32_t n=le32(p+8),kind=le32(p+12);
    if(lba>UINT32_MAX||!n||n>FAT32_BATCH||(kind&&(kind<0x100||kind>0x1ff)))return 0;
    *off+=REC;
    e->lba=(uint32_t)lba;e->n=n;e->kind=kind;e->payload=NULL;
    if(!kind){
        uint32_t bytes=n*512;
        if(bytes>size-*off)return 0;
        e->payload=data+*off;*off+=bytes;
    }
    return 1;
}
int ntfs_recipe_validate(const uint8_t *data,uint32_t size,struct ntfs_recipe *out){
    if(!data||!out||size<HEAD||size-HEAD>MAX_BODY||!same(data,(const uint8_t *)"NINJANT1",8))return 0;
    uint64_t first=le64(data+8),sectors=le64(data+16);
    uint32_t n=le32(data+24),body=le32(data+28);
    if(first<2048||first>UINT32_MAX||sectors<65536||sectors>UINT32_MAX||first+sectors>UINT64_C(0x100000000)||
       n<3||n>65536||body!=size-HEAD||le32(data+36)||crc(data+HEAD,body)!=le32(data+32))return 0;
    uint32_t off=HEAD;uint64_t end=0;
    const uint8_t *primary=NULL;
    for(uint32_t i=0;i<n;i++){
        struct extent e;
        if(!decode(data,size,&off,&e)||e.lba<end||e.lba>=sectors||e.n>sectors-e.lba)return 0;
        end=(uint64_t)e.lba+e.n;
        if(i==0){
            if(e.lba||e.n!=1||e.kind)return 0;
            primary=e.payload;struct volume_info v;
            if(volume_inspect(primary,sectors,&v)!=VOL_NTFS||v.cluster_bytes!=4096||
               v.total_sectors<sectors-1||le32(primary+28)!=first)return 0;
        }
        if(i==n-1&&(e.lba!=sectors-1||e.n!=1||e.kind||!same(primary,e.payload,512)))return 0;
    }
    if(off!=size||end!=sectors)return 0;
    *out=(struct ntfs_recipe){data,size,(uint32_t)first,(uint32_t)sectors,n};
    return 1;
}
static void unpack(const struct extent *e){for(unsigned i=0;i<e->n*512;i++)work[i]=e->kind?(uint8_t)e->kind:e->payload[i];}
static void phase(const struct fat32_ops *o,void *c,const char *s){if(o->progress)o->progress(c,s);}
int ntfs_recipe_apply(const struct ntfs_recipe *input,const struct fat32_ops *o,void *c){
    struct ntfs_recipe r;
    if(!input||!o||!o->read||!o->write||!o->flush||
       !ntfs_recipe_validate(input->data,input->size,&r)||
       r.first!=input->first||r.sectors!=input->sectors)return 0;
    /* Explicitly invalidate both previous boot sectors before replacing
     * metadata. The new primary is published last. No writes outside volume.
     */
    for(unsigned i=0;i<512;i++)work[i]=0;
    phase(o,c,"INVALIDATING OLD NTFS/FAT BOOT SECTORS");
    if(!o->write(c,0,1,work)||!o->write(c,r.sectors-1,1,work)||!o->flush(c))return 0;
    uint32_t off=HEAD;struct extent primary,e;
    if(!decode(r.data,r.size,&off,&primary))return 0;
    phase(o,c,"WRITING VALIDATED NTFS METADATA");
    for(uint32_t i=1;i<r.records;i++){
        if(!decode(r.data,r.size,&off,&e))return 0;
        unpack(&e);
        if(!o->write(c,e.lba,e.n,work))return 0;
    }
    if(!o->flush(c))return 0;
    phase(o,c,"VERIFYING NTFS METADATA");
    off=HEAD;if(!decode(r.data,r.size,&off,&primary))return 0;
    for(uint32_t i=1;i<r.records;i++){
        if(!decode(r.data,r.size,&off,&e))return 0;
        unpack(&e);
        if(!o->read(c,e.lba,e.n,verify)||!same(work,verify,e.n*512))return 0;
    }
    unpack(&primary);
    return o->write(c,0,1,work)&&o->flush(c)&&o->read(c,0,1,verify)&&same(work,verify,512);
}
