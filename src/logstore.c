#include "logstore.h"
#include <stddef.h>
static uint8_t old_text[LOG_TEXT_MAX],other_text[LOG_TEXT_MAX],pending_text[LOG_TEXT_MAX];
static uint8_t hdr[512],block[512],check[512];
static const uint8_t log_magic[8]={'N','I','N','J','A','L','0','1'};
static const uint8_t app_magic[8]={'N','I','N','J','A','A','0','1'};
static uint32_t u32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint64_t u64(const uint8_t *p){return u32(p)|(uint64_t)u32(p+4)<<32;}
static void p32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static void p64(uint8_t *p,uint64_t v){p32(p,(uint32_t)v);p32(p+4,(uint32_t)(v>>32));}
static void copy(uint8_t *d,const uint8_t *s,unsigned n){for(unsigned i=0;i<n;i++)d[i]=s[i];}
static void zero(uint8_t *p,unsigned n){for(unsigned i=0;i<n;i++)p[i]=0;}
static int same(const uint8_t *a,const uint8_t *b,unsigned n){for(unsigned i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
static uint32_t crc(const uint8_t *p,unsigned n){
    uint32_t v=~0u;
    for(unsigned i=0;i<n;i++){v^=p[i];for(unsigned j=0;j<8;j++)v=(v>>1)^(0xedb88320u&(0u-(v&1u)));}
    return ~v;
}
/* 0 means invalid/torn slot, -1 means I/O error; never write after read errors. */
static int slot(const uint8_t magic[8],const struct log_ops *o,void *ctx,unsigned index,struct log_info *i,uint8_t *text){
    unsigned start=index*LOG_SLOT_SECTORS;
    if(!o->read(ctx,start,1,hdr))return -1;
    if(!same(hdr,magic,8)||crc(hdr,28)!=u32(hdr+28))return 0;
    uint64_t seq=u64(hdr+8);unsigned len=u32(hdr+16);uint32_t dropped=u32(hdr+20),sum=u32(hdr+24);
    if(len>LOG_TEXT_MAX||(!seq&&(len||dropped||sum)))return 0;
    for(unsigned j=32;j<512;j++)if(hdr[j])return 0;
    unsigned sectors=(len+511)/512;
    for(unsigned j=0;j<sectors;j++){
        if(!o->read(ctx,start+1+j,1,block))return -1;
        unsigned take=len-j*512;if(take>512)take=512;
        copy(text+j*512,block,take);
    }
    if(crc(text,len)!=sum)return 0;
    *i=(struct log_info){seq,len,dropped,sum,index};return 1;
}
static int store_read(const uint8_t magic[8],const struct log_ops *o,void *ctx,struct log_info *out,uint8_t text[LOG_TEXT_MAX]){
    if(!o||!o->read||!out||!text)return 0;
    struct log_info a,b;
    int va=slot(magic,o,ctx,0,&a,old_text),vb=slot(magic,o,ctx,1,&b,other_text);
    if(va<0||vb<0||(!va&&!vb))return 0;
    if(va&&vb&&a.sequence==b.sequence&&a.sequence&&
       (a.length!=b.length||a.dropped!=b.dropped||a.checksum!=b.checksum||!same(old_text,other_text,a.length)))return 0;
    if(va&&(!vb||a.sequence>=b.sequence)){*out=a;copy(text,old_text,a.length);}
    else {*out=b;copy(text,other_text,b.length);}
    return 1;
}
static int store_save(const uint8_t magic[8],const struct log_ops *o,void *ctx,const uint8_t *text,unsigned length,uint32_t dropped,struct log_info *out){
    if(!o||!o->write||!o->flush||!out||!text||length>LOG_TEXT_MAX)return 0;
    /* Freeze payload before any callback can log diagnostics. */
    copy(pending_text,text,length);
    struct log_info previous;
    if(!store_read(magic,o,ctx,&previous,old_text)||previous.sequence==UINT64_MAX)return 0;
    unsigned target=1-previous.slot,start=target*LOG_SLOT_SECTORS,remain=length;
    zero(block,512);
    if(!o->write(ctx,start,1,block)||!o->flush(ctx))return 0;
    for(unsigned j=0;j<(length+511)/512;j++){
        unsigned take=remain>512?512:remain;zero(block,512);
        copy(block,pending_text+j*512,take);remain-=take;
        if(!o->write(ctx,start+1+j,1,block))return 0;
    }
    if(!o->flush(ctx))return 0;
    /* Verify data before publishing the header. */
    remain=length;
    for(unsigned j=0;j<(length+511)/512;j++){
        unsigned take=remain>512?512:remain;remain-=take;
        if(!o->read(ctx,start+1+j,1,check)||!same(check,pending_text+j*512,take))return 0;
        for(unsigned k=take;k<512;k++)if(check[k])return 0;
    }
    zero(hdr,512);copy(hdr,magic,8);p64(hdr+8,previous.sequence+1);
    p32(hdr+16,length);p32(hdr+20,dropped);p32(hdr+24,crc(pending_text,length));p32(hdr+28,crc(hdr,28));
    if(!o->write(ctx,start,1,hdr)||!o->flush(ctx))return 0;
    if(slot(magic,o,ctx,target,out,other_text)!=1||out->sequence!=previous.sequence+1||
       out->length!=length||out->dropped!=dropped||!same(other_text,pending_text,length))return 0;
    return 1;
}

int logstore_read(const struct log_ops *o,void *ctx,struct log_info *out,uint8_t text[LOG_TEXT_MAX]){
    return store_read(log_magic,o,ctx,out,text);
}
int logstore_save(const struct log_ops *o,void *ctx,const uint8_t *text,unsigned length,uint32_t dropped,struct log_info *out){
    return store_save(log_magic,o,ctx,text,length,dropped,out);
}
int appstore_read(const struct log_ops *o,void *ctx,struct log_info *out,uint8_t text[LOG_TEXT_MAX]){
    return store_read(app_magic,o,ctx,out,text)&&!out->dropped;
}
int appstore_save(const struct log_ops *o,void *ctx,const uint8_t *text,unsigned length,struct log_info *out){
    return store_save(app_magic,o,ctx,text,length,0,out);
}
