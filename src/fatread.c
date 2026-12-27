#include "fatread.h"
#include "volume.h"
static uint16_t u16(const uint8_t *b){return (uint16_t)b[0]|(uint16_t)b[1]<<8;}
static uint32_t u32(const uint8_t *b){return (uint32_t)u16(b)|(uint32_t)u16(b+2)<<16;}
static int valid(struct fatread *f,uint32_t c){return c>=2&&c-2<f->clusters;}
int fatread_open(struct fatread *f,sector_read_fn read,void *ctx,uint64_t sectors){
    uint8_t b[512];struct volume_info v;
    if(!f||!read||!sectors||!read(ctx,0,b)||volume_inspect(b,sectors,&v)!=VOL_FAT32||u16(b+42))return 0;
    unsigned spc=b[13],reserved=u16(b+14),fats=b[16],flags=u16(b+40),active=(flags&128)?flags&15:0;
    uint32_t size=u32(b+36);uint64_t data=reserved+(uint64_t)fats*size;
    if(spc>128||active>=fats||data>=v.total_sectors)return 0;
    *f=(struct fatread){read,ctx,v.total_sectors,reserved+(uint64_t)active*size,data,
        (uint32_t)((v.total_sectors-data)/spc),u32(b+44),spc,size};
    return valid(f,f->root);
}
static int next(struct fatread *f,uint32_t c,uint32_t *n){
    uint8_t b[512];
    if(!valid(f,c)||c/128>=f->fat_size||!f->read(f->ctx,f->fat+c/128,b))return 0;
    *n=u32(b+(c%128)*4)&0x0fffffff;
    return *n>=0x0ffffff8||valid(f,*n);
}
static int data_sector(struct fatread *f,uint32_t c,unsigned s,uint8_t b[512]){
    if(!valid(f,c)||s>=f->spc)return 0;
    uint64_t lba=f->data+(uint64_t)(c-2)*f->spc+s;
    return lba<f->sectors&&f->read(f->ctx,lba,b);
}
static unsigned shortname(const uint8_t *b,char name[13]){
    unsigned at=0;
    for(unsigned i=0;i<8&&b[i]!=' ';i++){
        if(b[i]<33||b[i]>=127||b[i]=='/'||b[i]=='\\')return 0;
        name[at++]=(char)b[i];
    }
    if(!at)return 0;
    if(b[8]!=' '){
        name[at++]='.';
        for(unsigned i=8;i<11&&b[i]!=' ';i++){
            if(b[i]<33||b[i]>=127||b[i]=='/'||b[i]=='\\')return 0;
            name[at++]=(char)b[i];
        }
    }
    name[at]=0;return at;
}
int fatread_list(struct fatread *f,uint32_t c,fatread_entry_fn cb,void *ctx,unsigned *count){
    uint8_t b[512];uint32_t visited[128];unsigned n=0,scanned=0;
    if(!f||!cb||!count)return 0;
    for(unsigned j=0;j<128;j++){
        if(!valid(f,c))return 0;
        for(unsigned k=0;k<j;k++)if(visited[k]==c)return 0;
        visited[j]=c;
        for(unsigned s=0;s<f->spc;s++){
            if(++scanned>512||!data_sector(f,c,s,b))return 0;
            for(unsigned at=0;at<512;at+=32){
                const uint8_t *e=b+at;
                if(!e[0]){*count=n;return 1;}
                if(e[0]==0xe5||e[0]=='.'||(e[11]&8))continue; /* skip LFN and volume label */
                char name[13];if(!shortname(e,name))continue;
                uint32_t first=((uint32_t)u16(e+20)<<16)|u16(e+26),size=u32(e+28);
                int directory=(e[11]&16)!=0;
                if((directory||size)&&!valid(f,first))return 0;
                if(n==FATREAD_LIMIT)return 0;
                cb(ctx,first,directory,size,name);n++;
            }
        }
        if(!next(f,c,&c))return 0;
        if(c>=0x0ffffff8){*count=n;return 1;}
    }return 0;
}
int fatread_preview(struct fatread *f,uint32_t cluster,uint32_t size,uint8_t out[FATREAD_PREVIEW],unsigned *got){
    if(!f||!out||!got)return 0;
    unsigned want=size>FATREAD_PREVIEW?FATREAD_PREVIEW:size,done=0;
    uint8_t b[512];uint32_t first=cluster;
    while(done<want){
        for(unsigned s=0;s<f->spc&&done<want;s++){
            if(!data_sector(f,cluster,s,b))return 0;
            unsigned n=want-done;if(n>512)n=512;
            for(unsigned i=0;i<n;i++)out[done+i]=b[i];
            done+=n;
        }
        if(done<want&&(!next(f,cluster,&cluster)||cluster==first||!valid(f,cluster)))return 0;
    }
    *got=done;return 1;
}
