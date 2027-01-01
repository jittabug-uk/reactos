#include "ntfs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define CL 4096
#define RS 1024
static uint8_t disk[64*CL];
static unsigned reads,seen;
static uint64_t fail_lba=UINT64_MAX;
static void p16(uint8_t *p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void p32(uint8_t *p,uint32_t v){p16(p,v);p16(p+2,v>>16);}
static void p64(uint8_t *p,uint64_t v){p32(p,(uint32_t)v);p32(p+4,(uint32_t)(v>>32));}
static uint8_t *rec(unsigned id){return disk+4*CL+id*RS;}
static int rd(void *ctx,uint64_t lba,uint8_t data[512]){
    (void)ctx;assert(lba<sizeof(disk)/512);reads++;
    if(lba==fail_lba)return 0;
    memcpy(data,disk+lba*512,512);return 1;
}
static void protect(uint8_t *p,unsigned n,unsigned usa){
    p16(p+4,usa);p16(p+6,n/512+1);p16(p+usa,0x1111);
    for(unsigned i=1;i<=n/512;i++){memcpy(p+usa+i*2,p+i*512-2,2);p16(p+i*512-2,0x1111);}
}
static uint8_t *base(unsigned id,int dir){
    uint8_t *r=rec(id);memcpy(r,"FILE",4);p16(r+16,1);p16(r+20,56);p16(r+22,dir?3:1);p32(r+28,RS);
    return r+56;
}
static void end(unsigned id,uint8_t *a){
    uint8_t *r=rec(id);p32(a,UINT32_MAX);p32(r+24,(uint32_t)(a-r)+8);protect(r,RS,48);
}
static uint8_t *resident(uint8_t *a,unsigned type,int named,const uint8_t *data,unsigned n){
    unsigned off=named?32:24,len=(off+n+7)&~7;
    p32(a,type);p32(a+4,len);p32(a+16,n);p16(a+20,off);
    if(named){a[9]=4;p16(a+10,24);const char *s="$I30";for(unsigned i=0;i<4;i++)p16(a+24+i*2,s[i]);}
    memcpy(a+off,data,n);return a+len;
}
static uint8_t *nonresident(uint8_t *a,unsigned type,int named,unsigned lcn,unsigned clusters,unsigned size,unsigned init){
    unsigned off=named?72:64,len=off+8;
    p32(a,type);p32(a+4,len);a[8]=1;p64(a+24,clusters-1);
    p16(a+32,off);p64(a+40,clusters*CL);p64(a+48,size);p64(a+56,init);
    if(named){a[9]=4;p16(a+10,64);const char *s="$I30";for(unsigned i=0;i<4;i++)p16(a+64+i*2,s[i]);}
    a[off]=0x11;a[off+1]=(uint8_t)clusters;a[off+2]=(uint8_t)lcn;return a+len;
}
static unsigned index_entry(uint8_t *e,unsigned id,const char *name){
    unsigned nl=(unsigned)strlen(name),key=66+2*nl,len=(16+key+7)&~7;
    p64(e,(UINT64_C(1)<<48)|id);p16(e+8,len);p16(e+10,key);
    p64(e+16,(UINT64_C(1)<<48)|5);e[16+64]=(uint8_t)nl;e[16+65]=1;
    for(unsigned i=0;i<nl;i++)p16(e+16+66+2*i,name[i]);
    return len;
}
static void fixture(void){
    memset(disk,0,sizeof(disk));uint8_t *b=disk;
    memcpy(b+3,"NTFS    ",8);p16(b+11,512);b[13]=8;p64(b+40,sizeof(disk)/512);
    p64(b+48,4);p64(b+56,3);b[64]=246;b[68]=1;b[510]=0x55;b[511]=0xaa;
    uint8_t *a=base(0,0);a=nonresident(a,0x80,0,4,8,32*RS,32*RS);end(0,a);
    a=base(3,0);uint8_t version[12]={0};version[8]=3;version[9]=1;
    a=resident(a,0x70,0,version,sizeof(version));end(3,a);
    a=base(5,1);uint8_t root[56]={0};p32(root,0x30);p32(root+8,CL);
    p32(root+16,16);p32(root+20,40);p32(root+24,40);root[28]=1;
    p16(root+32+8,24);p16(root+32+12,3);p64(root+48,0);
    a=resident(a,0x90,1,root,sizeof(root));
    a=nonresident(a,0xa0,1,20,1,CL,CL);
    uint8_t bitmap=1;a=resident(a,0xb0,1,&bitmap,1);end(5,a);
    uint8_t *ix=disk+20*CL;memcpy(ix,"INDX",4);p32(ix+24,40);p32(ix+32,CL-24);
    unsigned off=64;off+=index_entry(ix+off,16,"NINJA.TXT");off+=index_entry(ix+off,17,"LARGE.TXT");
    p16(ix+off+8,16);p16(ix+off+12,2);off+=16;p32(ix+28,off-24);protect(ix,CL,40);
    a=base(16,0);a=resident(a,0x80,0,(const uint8_t *)"NINJA",5);end(16,a);
    a=base(17,0);a=nonresident(a,0x80,0,22,2,6000,600);end(17,a);
    memset(disk+22*CL,'Z',2*CL);
}
static void entry(void *ctx,uint64_t id,int dir,const char *name){
    (void)ctx;assert(!dir);assert((id==16&&!strcmp(name,"NINJA.TXT"))||(id==17&&!strcmp(name,"LARGE.TXT")));seen++;
}
int main(void){
    struct ntfs_fs fs;uint8_t buf[NTFS_PREVIEW_LIMIT];unsigned n;uint64_t size;
    fixture();assert(ntfs_open(&fs,rd,NULL,sizeof(disk)/512));
    assert(ntfs_list(&fs,5,entry,NULL,&n)&&seen==2&&n==2);
    assert(ntfs_preview(&fs,16,buf,&n,&size)&&n==5&&size==5&&!memcmp(buf,"NINJA",5));
    assert(ntfs_preview(&fs,17,buf,&n,&size)&&size==6000&&n==1024);
    for(unsigned i=0;i<n;i++)assert(buf[i]==(i<600?'Z':0));
    assert(!ntfs_preview(&fs,0,buf,&n,&size));
    assert(!ntfs_preview(&fs,UINT64_MAX,buf,&n,&size));
    uint8_t full[8192];
    assert(ntfs_read_complete(&fs,16,full,sizeof(full),&n)&&n==5&&!memcmp(full,"NINJA",5));
    assert(!ntfs_read_complete(&fs,17,full,sizeof(full),&n)&&!n);
    fixture();p64(rec(17)+56+56,6000);assert(ntfs_open(&fs,rd,NULL,sizeof(disk)/512));
    assert(!ntfs_read_complete(&fs,17,full,1024,&n)&&!n);
    assert(!ntfs_read_complete(&fs,5,full,sizeof(full),&n)&&!n);
    assert(ntfs_read_complete(&fs,17,full,sizeof(full),&n)&&n==6000);
    for(unsigned i=0;i<n;i++)assert(full[i]=='Z');
    fail_lba=22*8+2;
    assert(!ntfs_read_complete(&fs,17,full,sizeof(full),&n)&&!n);
    for(unsigned i=0;i<6000;i++)assert(!full[i]);
    fail_lba=UINT64_MAX;
    /* Invalid root sector trailer must fail safely. */
    fixture();rec(5)[510]^=1;assert(!ntfs_open(&fs,rd,NULL,sizeof(disk)/512));
    /* Invalid run referencing disk outside bounds. */
    fixture();rec(0)[56+66]=100;assert(!ntfs_open(&fs,rd,NULL,sizeof(disk)/512));
    /* Dirty volume. */
    fixture();rec(3)[56+24+10]=1;assert(!ntfs_open(&fs,rd,NULL,sizeof(disk)/512));
    /* Bitmap and corrupt index fixups. */
    fixture();assert(ntfs_open(&fs,rd,NULL,sizeof(disk)/512));disk[20*CL+510]^=1;
    assert(!ntfs_list(&fs,5,NULL,NULL,&n));
    fixture();assert(ntfs_open(&fs,rd,NULL,sizeof(disk)/512));
    disk[20*CL+28]=0xff;disk[20*CL+29]=0xff;assert(!ntfs_list(&fs,5,NULL,NULL,&n));
    printf("PASS: NTFS MFT, indexed directory, resident/nonresident data, zero-fill and corrupt metadata rejection (%u reads)\n",reads);
}
