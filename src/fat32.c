#include "fat32.h"
#include <stddef.h>
#define RESERVED 32u
static uint8_t work[FAT32_BATCH*512],verify[FAT32_BATCH*512];
static void zero(uint8_t *b,unsigned n){for(unsigned i=0;i<n;i++)b[i]=0;}
static void p16(uint8_t *b,unsigned n,uint16_t x){b[n]=x;b[n+1]=x>>8;}
static void p32(uint8_t *b,unsigned n,uint32_t x){p16(b,n,(uint16_t)x);p16(b,n+2,(uint16_t)(x>>16));}
static void put(uint8_t *b,unsigned n,const char *s,unsigned len){for(unsigned i=0;i<len;i++)b[n+i]=(uint8_t)s[i];}
/* Use standard-size clusters, cap at 32 KiB, shrink if FAT32 cluster count
 * would be too small. Conservative ceiling of the FAT sizing inequality.
 */
int fat32_plan(uint64_t first,uint64_t sectors,uint32_t serial,struct fat32_plan *p){
    if(first>UINT32_MAX||sectors>UINT32_MAX||sectors<=RESERVED||first+sectors>UINT64_C(0x100000000))return 0;
    unsigned spc=sectors>=UINT64_C(64)*1024*1024?64:sectors>=UINT64_C(32)*1024*1024?32:
                 sectors>=UINT64_C(16)*1024*1024?16:sectors>=UINT64_C(1)*1024*1024?8:1;
    for(;spc;spc>>=1){
        uint64_t den=(uint64_t)128*spc+2;
        uint64_t fat=(sectors-RESERVED+2*spc+den-1)/den;
        if(RESERVED+2*fat>=sectors)continue;
        uint64_t clusters=(sectors-RESERVED-2*fat)/spc;
        if(clusters<65525||clusters>=0x0ffffff5||fat*128<clusters+2)continue;
        *p=(struct fat32_plan){(uint32_t)first,(uint32_t)sectors,spc,(uint32_t)fat,(uint32_t)clusters,serial};
        return 1;
    }
    return 0;
}
static void boot(const struct fat32_plan *p,uint8_t *b){
    zero(b,512);b[0]=0xeb;b[1]=0x58;b[2]=0x90;put(b,3,"NINJAOS ",8);
    p16(b,11,512);b[13]=(uint8_t)p->spc;p16(b,14,RESERVED);b[16]=2;b[21]=0xf8;
    p16(b,24,63);p16(b,26,255);p32(b,28,p->start);p32(b,32,p->total);
    p32(b,36,p->fat_sectors);p32(b,44,2);p16(b,48,1);p16(b,50,6);
    b[64]=0x80;b[66]=0x29;p32(b,67,p->serial);
    put(b,71,"NINJA-OS   ",11);put(b,82,"FAT32   ",8);
    /* Nonbootable volume: no loader installed. */
    b[90]=0xfa;b[91]=0xf4;b[92]=0xeb;b[93]=0xfd;b[510]=0x55;b[511]=0xaa;
}
static void fsinfo(const struct fat32_plan *p,uint8_t *b){
    zero(b,512);p32(b,0,0x41615252);p32(b,484,0x61417272);p32(b,488,p->clusters-1);p32(b,492,3);p32(b,508,0xaa550000);
}
static void reserved(const struct fat32_plan *p,int primary){
    zero(work,RESERVED*512);
    if(primary)boot(p,work);
    fsinfo(p,work+512);boot(p,work+6*512);fsinfo(p,work+7*512);
}
static void fat_chunk(unsigned offset,unsigned n){
    zero(work,n*512);
    if(!offset){p32(work,0,0x0ffffff8);p32(work,4,0x0fffffff);p32(work,8,0x0fffffff);}
}
static void root(const struct fat32_plan *p){zero(work,p->spc*512);put(work,0,"NINJA-OS   ",11);work[11]=8; p16(work,16,0x21);p16(work,18,0x21);p16(work,24,0x21);}
static int checked(const struct fat32_ops *o,void *c,uint32_t off,unsigned n){
    if(!o->read(c,off,n,verify))return 0;
    for(unsigned i=0;i<n*512;i++)if(verify[i]!=work[i])return 0;
    return 1;
}
static int region(const struct fat32_plan *p,const struct fat32_ops *o,void *c,int reading){
    for(unsigned copy=0;copy<2;copy++){
        uint32_t base=RESERVED+copy*p->fat_sectors;
        for(uint32_t i=0;i<p->fat_sectors;){
            unsigned n=p->fat_sectors-i>FAT32_BATCH?FAT32_BATCH:p->fat_sectors-i;
            fat_chunk(i,n);
            if(reading?!checked(o,c,base+i,n):!o->write(c,base+i,n,work))return 0;
            i+=n;
        }
    }
    root(p);
    uint32_t off=RESERVED+2*p->fat_sectors;
    return reading?checked(o,c,off,p->spc):o->write(c,off,p->spc,work);
}
static void phase(const struct fat32_ops *o,void *c,const char *s){if(o->progress)o->progress(c,s);}
int fat32_format(const struct fat32_plan *p,const struct fat32_ops *o,void *c){
    struct fat32_plan expected;
    if(!p||!o||!o->read||!o->write||!o->flush||!fat32_plan(p->start,p->total,p->serial,&expected)||
       p->spc!=expected.spc||p->fat_sectors!=expected.fat_sectors||p->clusters!=expected.clusters)return 0;
    /* After explicit confirmation: invalidate the primary boot sector first.
     * Publish the valid primary VBR only after metadata is flushed and verified.
     */
    phase(o,c,"INITIALIZING FAT32 RESERVED AREA");
    reserved(p,0);
    if(!o->write(c,0,RESERVED,work)||!o->flush(c))return 0;
    phase(o,c,"INITIALIZING BOTH FAT COPIES AND ROOT");
    if(!region(p,o,c,0)||!o->flush(c))return 0;
    phase(o,c,"VERIFYING FAT32 METADATA");
    reserved(p,0);
    if(!checked(o,c,0,RESERVED)||!region(p,o,c,1))return 0;
    boot(p,work);
    if(!o->write(c,0,1,work)||!o->flush(c)||!checked(o,c,0,1))return 0;
    return 1;
}
