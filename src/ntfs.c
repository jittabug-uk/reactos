#include "ntfs.h"
#include "volume.h"
#include <stddef.h>

#define CLUSTER 4096u
#define RECORD_ID_MASK UINT64_C(0xffffffffffff)
#define INDEX_LIMIT 128u
#define DATA_ATTR 0x80u
#define INDEX_ROOT 0x90u
#define INDEX_ALLOC 0xa0u
#define BITMAP_ATTR 0xb0u
static uint16_t u16(const uint8_t *p){return (uint16_t)p[0]|(uint16_t)p[1]<<8;}
static uint32_t u32(const uint8_t *p){return (uint32_t)u16(p)|(uint32_t)u16(p+2)<<16;}
static uint64_t u64(const uint8_t *p){return (uint64_t)u32(p)|(uint64_t)u32(p+4)<<32;}
static int sig(const uint8_t *p,const char *s){return p[0]==(uint8_t)s[0]&&p[1]==(uint8_t)s[1]&&p[2]==(uint8_t)s[2]&&p[3]==(uint8_t)s[3];}
static void copy(uint8_t *dst,const uint8_t *src,unsigned n){for(unsigned i=0;i<n;i++)dst[i]=src[i];}
static int bad(struct ntfs_fs *f,const char *error){f->error=error;return 0;}
static int sector(struct ntfs_fs *f,uint64_t lba,uint8_t *out){
    if(lba>=f->sectors)return bad(f,"SECTOR OUT OF VOLUME");
    if(!f->read(f->ctx,lba,out))return bad(f,"DISK READ FAILED");
    return 1;
}
/* Validate every sector trailer before exposing any restored bytes. */
static int fixup(struct ntfs_fs *f,uint8_t *p,unsigned n,const char *magic,unsigned min){
    if(n<512||n%512||!sig(p,magic))return bad(f,"RECORD SIGNATURE OR SIZE INVALID");
    unsigned at=u16(p+4),num=u16(p+6);
    if(num!=n/512+1||at<min||(at&1)||at>510||num*2>510-at)
        return bad(f,"UPDATE SEQUENCE ARRAY INVALID");
    uint16_t usn=u16(p+at);
    for(unsigned i=1;i<num;i++)if(u16(p+i*512-2)!=usn)return bad(f,"UPDATE SEQUENCE MISMATCH");
    for(unsigned i=1;i<num;i++)copy(p+i*512-2,p+at+i*2,2);
    return 1;
}
static uint64_t bytes_le(const uint8_t *p,unsigned n){
    uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;
}
/* Decode only dense, uncompressed, base-segment runs. Signed relative LCN
 * deltas are handled as unsigned magnitudes to avoid signed overflow. */
static int stream(struct ntfs_fs *f,const uint8_t *a,unsigned len,struct ntfs_stream *s){
    s->resident=NULL;s->count=0;s->size=0;s->initialized=0;
    if(len<24||u16(a+12))return bad(f,"COMPRESSED ENCRYPTED OR SPARSE ATTRIBUTE UNSUPPORTED");
    if(!a[8]){
        unsigned off=u16(a+20),n=u32(a+16);
        if(off<24||off>len||n>len-off)return bad(f,"RESIDENT ATTRIBUTE BOUNDS");
        s->resident=a+off;s->size=s->initialized=n;return 1;
    }
    if(a[8]!=1||len<64||u64(a+16)||u16(a+34))return bad(f,"ATTRIBUTE SEGMENT UNSUPPORTED");
    unsigned off=u16(a+32);
    uint64_t last=u64(a+24),alloc=u64(a+40),size=u64(a+48),init=u64(a+56);
    if(off<64||off>=len||last>=f->clusters||init>size||size>alloc||alloc%CLUSTER)
        return bad(f,"NONRESIDENT ATTRIBUTE BOUNDS");
    uint64_t vcn=0,lcn=0;
    while(off<len&&a[off]){
        unsigned h=a[off++],nl=h&15,nd=h>>4;
        if(!nl||nl>8||!nd||nd>8||nl+nd>len-off||s->count>=NTFS_RUN_LIMIT)
            return bad(f,"RUNLIST UNSUPPORTED OR INVALID");
        uint64_t n=bytes_le(a+off,nl);off+=nl;
        uint64_t delta=bytes_le(a+off,nd);
        if(a[off+nd-1]&0x80){
            if(nd<8)delta|=UINT64_MAX<<(nd*8);
            uint64_t magnitude=~delta+1;
            if(magnitude>lcn)return bad(f,"NEGATIVE RUN LCN");
            lcn-=magnitude;
        }else{
            if(delta>UINT64_MAX-lcn)return bad(f,"RUN LCN OVERFLOW");
            lcn+=delta;
        }
        off+=nd;
        if(!n||lcn>=f->clusters||n>f->clusters-lcn||vcn>last||n>last+1-vcn)
            return bad(f,"RUN OUT OF VOLUME");
        s->run[s->count++]=(struct ntfs_run){vcn,lcn,n};vcn+=n;
    }
    if(off>=len||!s->count||vcn!=last+1||vcn!=alloc/CLUSTER)return bad(f,"INCOMPLETE RUNLIST");
    s->size=size;s->initialized=init;return 1;
}
static int stream_read(struct ntfs_fs *f,const struct ntfs_stream *s,uint64_t pos,unsigned n,uint8_t *p){
    if(pos>s->size||n>s->size-pos)return bad(f,"STREAM READ OUT OF BOUNDS");
    if(s->resident){copy(p,s->resident+pos,n);return 1;}
    uint8_t temp[512];
    while(n){
        if(pos>=s->initialized){for(unsigned j=0;j<n;j++)p[j]=0;return 1;}
        uint64_t vcn=pos/CLUSTER,lcn=0;
        unsigned found=0;
        for(unsigned i=0;i<s->count;i++){
            const struct ntfs_run *r=&s->run[i];
            if(vcn>=r->vcn&&vcn-r->vcn<r->count){lcn=r->lcn+vcn-r->vcn;found=1;break;}
        }
        if(!found)return bad(f,"STREAM RUN MISSING");
        unsigned skip=(unsigned)(pos%512),take=512-skip;
        if(take>n)take=n;
        if(take>s->initialized-pos)take=(unsigned)(s->initialized-pos);
        if(!sector(f,lcn*8+(pos%CLUSTER)/512,temp))return 0;
        copy(p,temp+skip,take);p+=take;pos+=take;n-=take;
    }
    return 1;
}
static int record_valid(struct ntfs_fs *f,uint8_t *r){
    if(!fixup(f,r,f->record_bytes,"FILE",42))return 0;
    unsigned at=u16(r+20),used=u32(r+24),alloc=u32(r+28),usa=u16(r+4)+u16(r+6)*2;
    if(!(u16(r+22)&1)||u64(r+32)||at<48||(at&7)||at<usa||alloc!=f->record_bytes||
       used>alloc||at>used||used-at<4)return bad(f,"INACTIVE OR INVALID BASE FILE RECORD");
    /* Walk all attributes first to reject out-of-bounds or segmented metadata. */
    while(used-at>=4){
        uint32_t type=u32(r+at);
        if(type==UINT32_MAX)return 1;
        if(type==0x20)return bad(f,"ATTRIBUTE LIST UNSUPPORTED");
        if(used-at<16)return bad(f,"ATTRIBUTE HEADER TRUNCATED");
        uint8_t *a=r+at;unsigned len=u32(a+4),name=u16(a+10),nl=a[9]*2u;
        unsigned min=a[8]?64:24;
        if(a[8]>1||len<min||(len&7)||len>used-at||(nl&&(name<min||name>len||nl>len-name)))
            return bad(f,"ATTRIBUTE LENGTH INVALID");
        at+=len;
    }
    return bad(f,"ATTRIBUTE END MARKER MISSING");
}
static int record(struct ntfs_fs *f,uint64_t id,uint8_t *r){
    if(id>=f->mft.size/f->record_bytes||id>=f->mft.initialized/f->record_bytes)return bad(f,"MFT RECORD OUT OF BOUNDS");
    return stream_read(f,&f->mft,id*f->record_bytes,f->record_bytes,r)&&record_valid(f,r);
}
static const uint8_t *attr(const uint8_t *r,uint32_t type,int i30){
    unsigned at=u16(r+20);
    for(;u32(r+at)!=UINT32_MAX;at+=u32(r+at+4)){
        const uint8_t *a=r+at;
        if(u32(a)!=type)continue;
        if(!i30&&!a[9])return a;
        if(i30&&a[9]==4){
            const uint8_t *s=a+u16(a+10);
            if(u16(s)=='$'&&u16(s+2)=='I'&&u16(s+4)=='3'&&u16(s+6)=='0')return a;
        }
    }
    return NULL;
}
static int get_stream(struct ntfs_fs *f,const uint8_t *r,uint32_t type,int i30,struct ntfs_stream *s){
    const uint8_t *a=attr(r,type,i30);
    return a?stream(f,a,u32(a+4),s):bad(f,"REQUIRED ATTRIBUTE MISSING");
}
int ntfs_open(struct ntfs_fs *f,ntfs_reader read,void *ctx,uint64_t sectors){
    f->error=NULL;f->read=read;f->ctx=ctx;f->sectors=sectors;
    uint8_t b[512],r[NTFS_RECORD_LIMIT];struct volume_info v;
    if(!read||!sector(f,0,b)||volume_inspect(b,sectors,&v)!=VOL_NTFS||v.cluster_bytes!=CLUSTER)
        return bad(f,"NTFS 512-BYTE SECTORS AND 4K CLUSTERS REQUIRED");
    f->sectors=v.total_sectors;f->clusters=v.total_sectors/8;f->mft_lcn=v.mft_lcn;
    unsigned n=b[64];
    if(n>=128){unsigned shift=256-n;if(shift<9||shift>12)return bad(f,"MFT RECORD SIZE UNSUPPORTED");n=1u<<shift;}
    else {if(n!=1)return bad(f,"MFT RECORD SIZE UNSUPPORTED");n=CLUSTER;}
    f->record_bytes=n;
    if(b[68]!=1&&b[68]!=244)return bad(f,"INDEX BUFFER SIZE UNSUPPORTED");
    for(unsigned i=0;i<n/512;i++)if(!sector(f,v.mft_lcn*8+i,r+i*512))return 0;
    if(!record_valid(f,r)||!get_stream(f,r,DATA_ATTR,0,&f->mft))return 0;
    if(f->mft.resident||!f->mft.count||f->mft.run[0].lcn!=v.mft_lcn||f->mft.size/n<16)
        return bad(f,"MFT STREAM INVALID");
    /* Do not interpret dirty or non-3.x metadata without journal recovery. */
    if(!record(f,3,r))return 0;
    const uint8_t *a=attr(r,0x70,0);
    struct ntfs_stream info;
    if(!a||!stream(f,a,u32(a+4),&info)||!info.resident||info.size<12||
       info.resident[8]!=3||(u16(info.resident+10)&1))return bad(f,"DIRTY OR UNSUPPORTED NTFS VOLUME");
    if(!record(f,5,r)||!(u16(r+22)&2))return bad(f,"ROOT DIRECTORY RECORD INVALID");
    return 1;
}
struct walk {
    uint64_t vcn[INDEX_LIMIT];
    unsigned queued,entries;
    uint64_t parent;
    ntfs_entry_fn emit;void *ctx;
};
static int node(struct ntfs_fs *f,const uint8_t *p,unsigned n,struct walk *w){
    if(n<16)return bad(f,"INDEX NODE TRUNCATED");
    unsigned off=u32(p),used=u32(p+4),alloc=u32(p+8),flags=p[12];
    if(off<16||(off&7)||used>alloc||alloc>n||off>used||flags>1)return bad(f,"INDEX NODE BOUNDS");
    while(used-off>=16){
        const uint8_t *e=p+off;
        unsigned len=u16(e+8),key=u16(e+10),ef=u16(e+12);
        if(ef>3||len<16||(len&7)||len>used-off||((ef&1)!=flags)||((ef&1)&&len<24))
            return bad(f,"INDEX ENTRY INVALID");
        unsigned tail=(ef&1)?8:0;
        if(key>len-16-tail)return bad(f,"INDEX KEY TRUNCATED");
        if(ef&1){
            uint64_t child=u64(e+len-8);
            if(w->queued>=INDEX_LIMIT)return bad(f,"DIRECTORY NODE LIMIT");
            for(unsigned i=0;i<w->queued;i++)if(w->vcn[i]==child)return bad(f,"INDEX CYCLE OR DUPLICATE CHILD");
            w->vcn[w->queued++]=child;
        }
        if(ef&2)return key==0?1:bad(f,"INVALID INDEX END ENTRY");
        const uint8_t *k=e+16;
        if(key<66||!k[64]||66+2u*k[64]>key||k[65]>3||u64(k)!=w->parent)
            return bad(f,"FILENAME INDEX KEY INVALID");
        if(k[65]!=2){ /* skip DOS-only aliases */
            if(w->entries>=NTFS_DIR_LIMIT)return bad(f,"DIRECTORY ENTRY LIMIT");
            char name[256];
            for(unsigned i=0;i<k[64];i++){unsigned c=u16(k+66+2*i);name[i]=(c>=32&&c<127)?(char)c:'?';}
            name[k[64]]=0;
            uint64_t id=u64(e)&RECORD_ID_MASK;
            if(id>=f->mft.size/f->record_bytes)return bad(f,"INDEX FILE REFERENCE INVALID");
            if(w->emit)w->emit(w->ctx,id,(u32(k+56)&0x10000000u)!=0,name);
            w->entries++;
        }
        off+=len;
    }
    return bad(f,"INDEX END ENTRY MISSING");
}
int ntfs_list(struct ntfs_fs *f,uint64_t id,ntfs_entry_fn emit,void *ctx,unsigned *count){
    uint8_t r[NTFS_RECORD_LIMIT],block[CLUSTER];
    struct ntfs_stream root,allocation,bitmap;
    struct walk w={.queued=0,.entries=0,.emit=emit,.ctx=ctx};
    *count=0;
    if(!record(f,id,r)||!(u16(r+22)&2))return bad(f,"DIRECTORY RECORD INVALID");
    w.parent=id|((uint64_t)u16(r+16)<<48);
    if(!get_stream(f,r,INDEX_ROOT,1,&root)||!root.resident||root.size<32||
       u32(root.resident)!=0x30||u32(root.resident+8)!=CLUSTER)
        return bad(f,"FILENAME INDEX ROOT UNSUPPORTED");
    if(!node(f,root.resident+16,(unsigned)root.size-16,&w))return 0;
    if(w.queued){
        if(!get_stream(f,r,INDEX_ALLOC,1,&allocation)||allocation.resident||
           !get_stream(f,r,BITMAP_ATTR,1,&bitmap))return bad(f,"INDEX ALLOCATION OR BITMAP INVALID");
        for(unsigned i=0;i<w.queued;i++){
            uint64_t index=w.vcn[i];uint8_t bit;
            if(index>=allocation.initialized/CLUSTER||!stream_read(f,&bitmap,index/8,1,&bit)||
               !(bit&(1u<<(index%8))))return bad(f,"UNALLOCATED INDEX BUFFER");
            if(!stream_read(f,&allocation,index*CLUSTER,CLUSTER,block)||
               !fixup(f,block,CLUSTER,"INDX",40)||u64(block+16)!=index)
                return bad(f,"INDEX BUFFER INVALID");
            if(u32(block+24)<u16(block+4)+u16(block+6)*2-24u)
                return bad(f,"INDEX ENTRIES OVERLAP FIXUPS");
            if(!node(f,block+24,CLUSTER-24,&w))return 0;
        }
    }
    *count=w.entries;return 1;
}
int ntfs_preview(struct ntfs_fs *f,uint64_t id,uint8_t out[NTFS_PREVIEW_LIMIT],unsigned *n,uint64_t *size){
    uint8_t r[NTFS_RECORD_LIMIT];struct ntfs_stream s;
    *n=0;*size=0;
    if(id<16||!record(f,id,r)||(u16(r+22)&2)||attr(r,0xc0,0))return bad(f,"NOT A SUPPORTED ORDINARY FILE");
    if(!get_stream(f,r,DATA_ATTR,0,&s))return 0;
    unsigned take=s.size>NTFS_PREVIEW_LIMIT?NTFS_PREVIEW_LIMIT:(unsigned)s.size;
    if(!stream_read(f,&s,0,take,out))return 0;
    *size=s.size;*n=take;return 1;
}

/* Reserved report file, not a general write interface. No attribute, directory,
 * bitmap, timestamp or other NTFS metadata is changed by the report writer. */
#define REPORT_NAME "NINJALOG.BIN"
#define REPORT_BYTES 65536u
struct report_search {uint64_t id;unsigned found;};
static void find_report(void *opaque,uint64_t id,int dir,const char *name){
    struct report_search *s=opaque;
    const char *wanted=REPORT_NAME;
    while(*name&&*name==*wanted){name++;wanted++;}
    if(!*name&&!*wanted&&!dir){s->id=id;s->found++;}
}
static int intersects(const struct ntfs_stream *s,uint64_t first,uint64_t n){
    for(unsigned i=0;i<s->count;i++){
        const struct ntfs_run *r=&s->run[i];
        if(first<r->lcn+r->count&&r->lcn<first+n)return 1;
    }
    return 0;
}
int ntfs_report_location(struct ntfs_fs *f,uint64_t *first_sector,uint64_t *record_id){
    struct report_search search={0,0};unsigned count;
    if(!ntfs_list(f,5,find_report,&search,&count))return 0;
    if(search.found!=1||search.id<16)return bad(f,"RESERVED NINJALOG.BIN NOT FOUND OR AMBIGUOUS");
    static uint8_t r[NTFS_RECORD_LIMIT];static struct ntfs_stream s;
    if(!record(f,search.id,r)||u16(r+18)!=1||(u16(r+22)&2)||attr(r,0xc0,0))
        return bad(f,"REPORT FILE MUST BE A SINGLE-LINK ORDINARY FILE");
    const uint8_t *a=attr(r,0x30,0);
    if(!a||!stream(f,a,u32(a+4),&s)||!s.resident||s.size<66+2*12||
       (u64(s.resident)&RECORD_ID_MASK)!=5||s.resident[64]!=12)
        return bad(f,"REPORT FILE NAME OR PARENT INVALID");
    uint64_t parent=u64(s.resident);
    for(unsigned i=0;i<12;i++)if(u16(s.resident+66+2*i)!=(uint8_t)REPORT_NAME[i])
        return bad(f,"REPORT FILE NAME INVALID");
    if(!get_stream(f,r,0x10,0,&s)||!s.resident||s.size<36||
       (u32(s.resident+32)&0x00004e01u))return bad(f,"REPORT FILE FLAGS UNSUPPORTED");
    if(!get_stream(f,r,DATA_ATTR,0,&s)||s.resident||s.size!=REPORT_BYTES||
       s.initialized!=REPORT_BYTES||s.count!=1||s.run[0].count!=REPORT_BYTES/CLUSTER)
        return bad(f,"REPORT FILE MUST BE FULLY INITIALIZED CONTIGUOUS 64 KIB");
    uint64_t first=s.run[0].lcn,n=s.run[0].count;
    if(!first||intersects(&f->mft,first,n))return bad(f,"REPORT RUN OVERLAPS MFT OR BOOT");
    /* Check the root reference and directory allocation against the target. */
    if(!record(f,5,r)||parent!=(UINT64_C(5)|((uint64_t)u16(r+16)<<48)))
        return bad(f,"REPORT ROOT REFERENCE INVALID");
    a=attr(r,INDEX_ALLOC,1);
    if(a&&(!stream(f,a,u32(a+4),&s)||intersects(&s,first,n)))
        return bad(f,"REPORT RUN OVERLAPS DIRECTORY INDEX");
    /* Protect common NTFS system data streams and require allocation bitmap
     * membership. No attempt to repair a dirty or malicious filesystem. */
    const unsigned metadata[]={1,2,4,6,7,10};
    for(unsigned i=0;i<sizeof(metadata)/sizeof(metadata[0]);i++){
        if(!record(f,metadata[i],r)||!get_stream(f,r,DATA_ATTR,0,&s)||
           intersects(&s,first,n))return bad(f,"REPORT RUN OVERLAPS OR CANNOT VALIDATE SYSTEM DATA");
        if(metadata[i]==6){
            for(uint64_t l=first;l<first+n;l++){
                uint8_t bit;
                if(!stream_read(f,&s,l/8,1,&bit)||!(bit&(1u<<(l%8))))return bad(f,"REPORT CLUSTER NOT ALLOCATED");
            }
        }
    }
    *first_sector=first*8;*record_id=search.id;return 1;
}
