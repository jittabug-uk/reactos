#include "volume.h"
static uint16_t u16(const uint8_t *p){return (uint16_t)p[0]|(uint16_t)p[1]<<8;}
static uint32_t u32(const uint8_t *p){return (uint32_t)u16(p)|(uint32_t)u16(p+2)<<16;}
static uint64_t u64(const uint8_t *p){return (uint64_t)u32(p)|(uint64_t)u32(p+4)<<32;}
static int match(const uint8_t *p,const char *s,unsigned n){for(unsigned i=0;i<n;i++)if(p[i]!=(uint8_t)s[i])return 0;return 1;}
enum volume_kind volume_inspect(const uint8_t b[512],uint64_t len,struct volume_info *v){
    *v=(struct volume_info){0};
    unsigned spc=b[13];
    if(b[510]!=0x55||b[511]!=0xaa||u16(b+11)!=512||!spc||(spc&(spc-1)))return VOL_UNKNOWN;
    if(match(b+3,"NTFS    ",8)){
        uint64_t total=u64(b+40),mft=u64(b+48),mirror=u64(b+56);
        if(!total||total>len||u16(b+14)||b[16]||u16(b+17)||u16(b+19)||u16(b+22)||
           mft>=total/spc||mirror>=total/spc)return VOL_UNKNOWN;
        *v=(struct volume_info){VOL_NTFS,512,(uint64_t)spc*512,total,mft,mirror};
        return VOL_NTFS;
    }
    uint32_t total=u32(b+32),fat=u32(b+36);
    uint64_t metadata=(uint64_t)u16(b+14)+(uint64_t)b[16]*fat;
    if(!u16(b+17)&&!u16(b+22)&&!u16(b+19)&&u16(b+14)>=1&&b[16]>=1&&b[16]<=2&&
       fat&&total<=len&&metadata<total&&u32(b+44)>=2){
        uint64_t clusters=(total-metadata)/spc;
        if(clusters>=65525&&clusters<0x0ffffff5&&u32(b+44)<clusters+2&&(uint64_t)fat*128>=clusters+2){
            *v=(struct volume_info){VOL_FAT32,512,(uint64_t)spc*512,total,0,0};return VOL_FAT32;
        }
    }
    return VOL_UNKNOWN;
}
