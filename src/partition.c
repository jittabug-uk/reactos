#include "partition.h"
static uint32_t le32(const uint8_t *p){
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static uint64_t le64(const uint8_t *p){return le32(p)|(uint64_t)le32(p+4)<<32;}
static uint32_t crc_byte(uint32_t crc,uint8_t v){
    crc^=v;
    for(unsigned i=0;i<8;i++)crc=(crc>>1)^(0xedb88320u&(0u-(crc&1u)));
    return crc;
}
static int zero(const uint8_t *p,unsigned len){for(unsigned i=0;i<len;i++)if(p[i])return 0;return 1;}
static enum part_kind result(struct partition_table *o,enum part_kind k){
    o->kind=k;if(k!=PART_MBR&&k!=PART_GPT)o->count=0;return k;
}
static int insert(struct partition_table *o,uint64_t first,uint64_t last,unsigned idx,uint8_t type,const uint8_t *guid){
    if(first>last||o->count>=PART_MAX)return 0;
    for(unsigned i=0;i<o->count;i++)if(first<=o->entries[i].last&&last>=o->entries[i].first)return 0;
    struct partition *p=&o->entries[o->count++];
    p->first=first;p->last=last;p->index=idx;p->mbr_type=type;
    for(unsigned i=0;i<16;i++)p->guid_type[i]=guid?guid[i]:0;
    return 1;
}
enum part_kind partition_read(sector_read_fn read,void *ctx,uint64_t sectors,struct partition_table *o){
    uint8_t b[512];
    o->count=0;o->kind=PART_NONE;
    if(!sectors||!read(ctx,0,b))return result(o,PART_IO);
    if(b[510]!=0x55||b[511]!=0xaa)return result(o,PART_NONE);
    int protective=0;
    for(unsigned i=0;i<4;i++){
        const uint8_t *p=b+446+16*i;
        if(p[4]==0xee)protective=1;
    }
    if(!protective){
        for(unsigned i=0;i<4;i++){
            const uint8_t *p=b+446+16*i;
            if(!p[4])continue;
            uint64_t first=le32(p+8),len=le32(p+12);
            if((p[0]!=0&&p[0]!=0x80)||!first||!len||first>=sectors||len>sectors-first||
               !insert(o,first,first+len-1,i+1,p[4],0))return result(o,PART_INVALID);
        }
        return result(o,PART_MBR);
    }
    if(sectors<6||!read(ctx,1,b))return result(o,PART_IO);
    static const uint8_t sig[]={'E','F','I',' ','P','A','R','T'};
    for(unsigned i=0;i<8;i++)if(b[i]!=sig[i])return result(o,PART_INVALID);
    uint32_t hsize=le32(b+12),hcrc=le32(b+16);
    if(le32(b+8)!=0x00010000u||hsize<92||hsize>512||le32(b+20))return result(o,PART_INVALID);
    uint32_t crc=UINT32_MAX;
    for(unsigned i=0;i<hsize;i++)crc=crc_byte(crc,i>=16&&i<20?0:b[i]);
    if((crc^UINT32_MAX)!=hcrc)return result(o,PART_INVALID);
    uint64_t here=le64(b+24),backup=le64(b+32),first=le64(b+40),last=le64(b+48);
    uint64_t entries=le64(b+72);
    uint32_t n=le32(b+80),size=le32(b+84),ecrc=le32(b+88);
    /* This milestone supports the normal 128-byte entry format and bounded
     * primary entry arrays. Backup GPT is not repaired or used as fallback. */
    if(!n||n>PART_MAX||size!=128)return result(o,PART_UNSUPPORTED);
    uint64_t blocks=((uint64_t)n*128+511)/512;
    if(here!=1||backup!=sectors-1||first<2||first>last||last>=backup||
       entries<2||entries>=first||blocks>first-entries||blocks>backup-last-1)
        return result(o,PART_INVALID);
    crc=UINT32_MAX;
    unsigned index=0;
    for(uint64_t j=0;j<blocks;j++){
        if(!read(ctx,entries+j,b))return result(o,PART_IO);
        for(unsigned off=0;off<512&&index<n;off+=128,index++){
            const uint8_t *e=b+off;
            for(unsigned k=0;k<128;k++)crc=crc_byte(crc,e[k]);
            if(zero(e,16))continue;
            uint64_t a=le64(e+32),z=le64(e+40);
            if(zero(e+16,16)||a<first||z>last||!insert(o,a,z,index+1,0,e))return result(o,PART_INVALID);
        }
    }
    if((crc^UINT32_MAX)!=ecrc)return result(o,PART_INVALID);
    return result(o,PART_GPT);
}
