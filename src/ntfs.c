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

/* Executable reads must be complete, not a preview or uninitialized tail.
 * The caller does not receive a valid length until every sector succeeds. */
int ntfs_read_complete(struct ntfs_fs *f,uint64_t id,uint8_t *out,unsigned capacity,unsigned *n){
    uint8_t r[NTFS_RECORD_LIMIT];struct ntfs_stream s;
    if(!n)return 0;
    *n=0;
    if(!out||!capacity||capacity>NTFS_COMPLETE_LIMIT)return bad(f,"COMPLETE READ CAPACITY INVALID");
    if(id<16||!record(f,id,r)||(u16(r+22)&2)||attr(r,0xc0,0))return bad(f,"NOT A SUPPORTED ORDINARY FILE");
    if(!get_stream(f,r,DATA_ATTR,0,&s))return 0;
    if(s.size>capacity||s.initialized!=s.size)return bad(f,"COMPLETE READ SIZE OR INITIALIZATION REFUSED");
    if(!stream_read(f,&s,0,(unsigned)s.size,out)){
        for(unsigned i=0;i<(unsigned)s.size;i++)out[i]=0;
        return 0;
    }
    *n=(unsigned)s.size;return 1;
}

/* Reserved report file, not a general write interface. No attribute, directory,
 * bitmap, timestamp or other NTFS metadata is changed by the report writer. */
#define REPORT_NAME "NINJALOG.BIN"
#define CATALOG_NAME "NINJAAPP.BIN"
#define REPORT_BYTES 65536u
struct report_search {uint64_t id;unsigned found;const char *name;};
static void find_report(void *opaque,uint64_t id,int dir,const char *name){
    struct report_search *s=opaque;
    const char *wanted=s->name;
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
static int reserved_location(struct ntfs_fs *f,const char *name,uint64_t *first_sector,uint64_t *record_id){
    struct report_search search={0,0,name};unsigned count;
    if(!ntfs_list(f,5,find_report,&search,&count))return 0;
    if(search.found!=1||search.id<16)return bad(f,"RESERVED FILE NOT FOUND OR AMBIGUOUS");
    static uint8_t r[NTFS_RECORD_LIMIT];static struct ntfs_stream s;
    if(!record(f,search.id,r)||u16(r+18)!=1||(u16(r+22)&2)||attr(r,0xc0,0))
        return bad(f,"REPORT FILE MUST BE A SINGLE-LINK ORDINARY FILE");
    const uint8_t *a=attr(r,0x30,0);
    if(!a||!stream(f,a,u32(a+4),&s)||!s.resident||s.size<66+2*12||
       (u64(s.resident)&RECORD_ID_MASK)!=5||s.resident[64]!=12)
        return bad(f,"REPORT FILE NAME OR PARENT INVALID");
    uint64_t parent=u64(s.resident);
    for(unsigned i=0;i<12;i++)if(u16(s.resident+66+2*i)!=(uint8_t)name[i])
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

int ntfs_report_location(struct ntfs_fs *f,uint64_t *first,uint64_t *id){
    return reserved_location(f,REPORT_NAME,first,id);
}
int ntfs_app_location(struct ntfs_fs *f,uint64_t *first,uint64_t *id){
    uint64_t log_first,log_id;
    static uint8_t r[NTFS_RECORD_LIMIT];static struct ntfs_stream s;
    if(!record(f,3,r)||!get_stream(f,r,0x60,0,&s)||!s.resident||s.size!=16)
        return bad(f,"NINJA-OS VOLUME LABEL REQUIRED");
    for(unsigned i=0;i<8;i++)if(u16(s.resident+i*2)!=(uint8_t)"NINJA-OS"[i])
        return bad(f,"NINJA-OS VOLUME LABEL REQUIRED");
    if(!get_stream(f,r,0x70,0,&s)||!s.resident||s.size!=12||
       s.resident[8]!=3||s.resident[9]!=1||u16(s.resident+10))
        return bad(f,"NTFS VOLUME FLAGS UNSUPPORTED");
    if(!reserved_location(f,REPORT_NAME,&log_first,&log_id)||
       !reserved_location(f,CATALOG_NAME,first,id))return 0;
    if(*id==log_id||(*first<log_first+128&&log_first<*first+128))
        return bad(f,"CATALOG OVERLAPS REPORT FILE");
    return 1;
}

/* Bounded creation on a prepared, clean Ninja-OS NTFS profile.
 * Root or one-level resident directory; one cluster for larger files.
 * No index splits, MFT growth, overwrite or general journal implementation.
 * All addresses are computed and checked before the first write. */
#define CREATE_RECORD 1024u
enum { CVOLUME, CMIRROR, CFILE, CBITMAP, CINDEX, CDATA, CVBITMAP, CCOUNT };
struct create_extent {
    uint64_t sector;
    unsigned count;
    uint8_t before[CLUSTER],after[CLUSTER];
};
static struct {
    struct create_extent ext[CCOUNT];
    uint8_t dirty[CREATE_RECORD],scratch[CLUSTER],r[NTFS_RECORD_LIMIT],
            filename[90],stdinfo[48],security[256],root_index[CLUSTER],
            child[CREATE_RECORD],ordinary[CREATE_RECORD];
    uint64_t user_lcn[64];
    unsigned user_count;
    uint8_t seen[512];
    struct ntfs_stream s,t;
} create;
static void put16(uint8_t *p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32(uint8_t *p,uint32_t v){put16(p,v);put16(p+2,v>>16);}
static void put64(uint8_t *p,uint64_t v){put32(p,(uint32_t)v);put32(p+4,(uint32_t)(v>>32));}
static void clear(uint8_t *p,unsigned n){for(unsigned i=0;i<n;i++)p[i]=0;}
static int bytes_same(const uint8_t *p,const uint8_t *q,unsigned n){for(unsigned i=0;i<n;i++)if(p[i]!=q[i])return 0;return 1;}
static unsigned align8(unsigned n){return (n+7)&~7u;}
static unsigned upper(unsigned c){return c>='a'&&c<='z'?c-32:c;}
/* Only simple 8.3 names, with no special/reserved DOS device names. */
static unsigned create_name(const char *name,char out[13]){
    unsigned n=0,base=0,ext=0,dot=0;
    if(!name)return 0;
    for(;name[n];n++){
        unsigned c=upper((uint8_t)name[n]);
        if(n>=12)return 0;
        if(c=='.'){if(dot||!base)return 0;dot=1;}
        else if((c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'){
            if(dot){if(++ext>3)return 0;}else if(++base>8)return 0;
        }else return 0;
        out[n]=(char)c;
    }
    if(!base||(dot&&!ext))return 0;
    out[n]=0;
    if(base==3&&((out[0]=='C'&&out[1]=='O'&&out[2]=='N')||
       (out[0]=='P'&&out[1]=='R'&&out[2]=='N')||
       (out[0]=='A'&&out[1]=='U'&&out[2]=='X')||
       (out[0]=='N'&&out[1]=='U'&&out[2]=='L')))return 0;
    if(base==4&&out[3]>='0'&&out[3]<='9'&&
       ((out[0]=='C'&&out[1]=='O'&&out[2]=='M')||(out[0]=='L'&&out[1]=='P'&&out[2]=='T')))return 0;
    return n;
}
static int name_cmp(const char *a,const char *b){
    while(*a&&*b&&upper((uint8_t)*a)==upper((uint8_t)*b)){a++;b++;}
    return (int)upper((uint8_t)*a)-(int)upper((uint8_t)*b);
}
/* Resolve simple, unambiguous ASCII path components without modifying disk. */
struct path_lookup {const char *name;uint64_t id;unsigned found;int directory;};
static void path_entry(void *opaque,uint64_t id,int dir,const char *name){
    struct path_lookup *p=opaque;
    if(!name_cmp(p->name,name)){p->id=id;p->found++;p->directory=dir;}
}
static int lookup_component(struct ntfs_fs *f,uint64_t parent,const char *name,
                            uint64_t *id,int directory){
    struct path_lookup p={.name=name};unsigned count;
    if(!ntfs_list(f,parent,path_entry,&p,&count)||p.found!=1||p.id<16||
       p.directory!=directory)return bad(f,"PATH NOT FOUND OR AMBIGUOUS");
    *id=p.id;return 1;
}
static int split_path(const char *input,char folder[13],char name[13]){
    char part[13];unsigned n=0;
    if(!input)return 0;
    while(input[n]&&input[n]!='/'&&n<12){part[n]=input[n];n++;}
    part[n]=0;
    if(input[n]=='/'){
        if(!create_name(part,folder))return 0;
        return create_name(input+n+1,name)!=0;
    }
    if(input[n])return 0;
    folder[0]=0;return create_name(part,name)!=0;
}
int ntfs_resolve(struct ntfs_fs *f,const char *path,int directory,uint64_t *id){
    char folder[13],name[13];uint64_t parent=5;
    if(!split_path(path,folder,name))return bad(f,"ONLY SIMPLE 8.3 PATHS SUPPORTED");
    if(folder[0]&&!lookup_component(f,5,folder,&parent,1))return 0;
    return lookup_component(f,parent,name,id,directory);
}
static int ascii_key(const uint8_t *key,unsigned n,char out[256]){
    if(n<66||!key[64]||66u+2u*key[64]!=n)return 0;
    for(unsigned i=0;i<key[64];i++){
        unsigned c=u16(key+66+2*i);
        if(c<32||c>126)return 0;
        out[i]=(char)c;
    }
    out[key[64]]=0;return 1;
}
/* Contiguous sectors in one initialized physical run. */
static int map_sectors(struct ntfs_fs *f,const struct ntfs_stream *s,uint64_t byte,unsigned count,uint64_t *lba){
    if(s->resident||byte%512||!count||byte>s->initialized||
       (uint64_t)count*512>s->initialized-byte)return bad(f,"UNSUPPORTED METADATA MAPPING");
    uint64_t v=byte/CLUSTER,skip=(byte%CLUSTER)/512;
    for(unsigned i=0;i<s->count;i++){
        const struct ntfs_run *r=&s->run[i];
        if(v<r->vcn||v-r->vcn>=r->count)continue;
        uint64_t delta=v-r->vcn;
        if((uint64_t)count>(r->count-delta)*8-skip)return bad(f,"FRAGMENTED METADATA RANGE");
        *lba=(r->lcn+delta)*8+skip;
        return *lba<f->sectors&&count<=f->sectors-*lba?1:bad(f,"METADATA SECTOR BOUNDS");
    }
    return bad(f,"METADATA RUN MISSING");
}
static int get_extent(struct ntfs_fs *f,unsigned which,uint64_t sector0,unsigned count){
    struct create_extent *e=&create.ext[which];
    if(!count||count>8||!sector0||sector0>=f->sectors||count>f->sectors-sector0)
        return bad(f,"WRITE EXTENT OUT OF BOUNDS");
    e->sector=sector0;e->count=count;
    for(unsigned i=0;i<count;i++)if(!sector(f,sector0+i,e->before+i*512))return 0;
    copy(e->after,e->before,count*512);return 1;
}
static int protect_record(uint8_t *p,unsigned n){
    unsigned at=u16(p+4),num=u16(p+6);
    if(at<40||at&1||num!=n/512+1||at+num*2>510)return 0;
    unsigned seq=(unsigned)u16(p+at)+1;
    if(seq>=65535||!seq)seq=1;
    put16(p+at,seq);
    for(unsigned i=1;i<num;i++){copy(p+at+i*2,p+i*512-2,2);put16(p+i*512-2,seq);}
    return 1;
}
static unsigned res_attr(uint8_t *a,unsigned type,unsigned id,const uint8_t *value,unsigned n,int indexed){
    unsigned len=align8(24+n);clear(a,len);
    put32(a,type);put32(a+4,len);put16(a+14,id);put32(a+16,n);put16(a+20,24);
    a[22]=(uint8_t)indexed;copy(a+24,value,n);return len;
}
static int build_file(struct ntfs_fs *f,uint32_t id,unsigned sequence,unsigned nl,uint64_t parent,
                      const uint8_t *data,unsigned len,unsigned sec_len,int directory){
    uint8_t *r=create.ext[CFILE].after,*name=create.filename;
    clear(r,CREATE_RECORD);copy(r,(const uint8_t *)"FILE",4);
    put16(r+4,48);put16(r+6,3);put16(r+16,sequence);put16(r+18,1);
    put16(r+20,56);put16(r+22,directory?3:1);put32(r+28,CREATE_RECORD);put16(r+40,4);put32(r+44,id);
    put64(name,parent);copy(name+8,create.stdinfo,32);
    put64(name+40,len>NTFS_CREATE_MAX?CLUSTER:align8(len));put64(name+48,len);put32(name+56,directory?0x10000020u:0x20u);name[64]=(uint8_t)nl;name[65]=3;
    unsigned at=56;
    unsigned need=at+align8(24+48)+align8(24+66+2*nl)+align8(24+sec_len)+(directory||len>NTFS_CREATE_MAX?80:align8(24+len))+8;
    if(need>CREATE_RECORD)return bad(f,"RESIDENT FILE DOES NOT FIT RECORD");
    at+=res_attr(r+at,0x10,0,create.stdinfo,48,0);
    at+=res_attr(r+at,0x30,1,name,66+2*nl,1);
    at+=res_attr(r+at,0x50,2,create.security,sec_len,0);
    if(directory){
        /* Named resident $INDEX_ROOT: one empty leaf, no external clusters. */
        uint8_t *a=r+at,*v=a+32;
        clear(a,80);put32(a,INDEX_ROOT);put32(a+4,80);
        a[9]=4;put16(a+10,24);put16(a+14,3);put32(a+16,48);put16(a+20,32);
        put16(a+24,'$');put16(a+26,'I');put16(a+28,'3');put16(a+30,'0');
        put32(v,0x30);put32(v+4,1);put32(v+8,CLUSTER);v[12]=1;
        put32(v+16,16);put32(v+20,32);put32(v+24,32);
        put16(v+40,16);put16(v+44,2);at+=80;
    }else if(len>NTFS_CREATE_MAX){
        uint8_t *a=r+at;
        clear(a,80);put32(a,DATA_ATTR);put32(a+4,80);a[8]=1;put16(a+14,3);
        put16(a+32,64);put64(a+40,CLUSTER);put64(a+48,len);put64(a+56,len);
        a[64]=0x81;a[65]=1;put64(a+66,create.ext[CDATA].sector/8);
        at+=80;
    }else at+=res_attr(r+at,DATA_ATTR,3,data,len,0);
    put32(r+at,UINT32_MAX);put32(r+24,at+8);
    return protect_record(r,CREATE_RECORD)?1:bad(f,"NEW RECORD FIXUP ERROR");
}
static int write_verified(struct ntfs_fs *f,ntfs_writer write,ntfs_flusher flush,unsigned which,const uint8_t *data){
    struct create_extent *e=&create.ext[which];
    if(!write(f->ctx,e->sector,e->count,data)||!flush(f->ctx))return bad(f,"METADATA WRITE OR FLUSH FAILED");
    for(unsigned j=0;j<e->count;j++)
        if(!sector(f,e->sector+j,create.scratch)||!bytes_same(create.scratch,data+j*512,512))
            return bad(f,"METADATA READBACK FAILED");
    return 1;
}
struct create_lookup {const char *name;uint64_t id;unsigned found;int directory;};
static void created_entry(void *opaque,uint64_t id,int dir,const char *name){
    struct create_lookup *s=opaque;
    if(dir==s->directory&&!name_cmp(s->name,name)){s->id=id;s->found++;}
}
static int confirm_created(struct ntfs_fs *f,uint64_t parent,const char *name,uint64_t id,const uint8_t *data,unsigned len,int directory){
    struct create_lookup found={name,0,0,directory};unsigned count;
    if(!ntfs_list(f,parent,created_entry,&found,&count)||found.found!=1||found.id!=id)return 0;
    if(directory)return ntfs_list(f,id,NULL,NULL,&count)&&count==0;
    return record(f,id,create.r)&&get_stream(f,create.r,DATA_ATTR,0,&create.s)&&
        create.s.size==len&&stream_read(f,&create.s,0,len,create.scratch)&&bytes_same(create.scratch,data,len);
}
/* Validate a generated ordinary record, including matching filename key,
 * single link, no unrecognized attributes and at most one data cluster. */
static int validate_ordinary(struct ntfs_fs *f,const uint8_t *r,const uint8_t *key,unsigned keylen,int directory){
    struct ntfs_stream ordinary;
    unsigned seen=0;
    if(u16(r+18)!=1||u16(r+22)!=(directory?3:1))return bad(f,"FOREIGN USER RECORD UNSUPPORTED");
    for(unsigned at=u16(r+20);u32(r+at)!=UINT32_MAX;at+=u32(r+at+4)){
        const uint8_t *a=r+at;unsigned type=u32(a),bit=0;
        if(type==0x10&&!a[9])bit=1;
        else if(type==0x30&&!a[9])bit=2;
        else if(type==0x50&&!a[9])bit=4;
        else if(type==(directory?INDEX_ROOT:DATA_ATTR)&&a==attr(r,type,directory))bit=8;
        if(!bit||seen&bit)return bad(f,"FOREIGN USER ATTRIBUTES UNSUPPORTED");
        seen|=bit;
    }
    if(seen!=15||!get_stream(f,r,0x30,0,&ordinary)||!ordinary.resident||
       ordinary.size!=keylen||!bytes_same(ordinary.resident,key,keylen))
        return bad(f,"USER FILENAME REFERENCE MISMATCH");
    if(directory)return 1;
    if(!get_stream(f,r,DATA_ATTR,0,&ordinary)||ordinary.size>NTFS_LARGE_MAX||
       ordinary.size!=ordinary.initialized)return bad(f,"FOREIGN FILE DATA UNSUPPORTED");
    if(ordinary.resident)return ordinary.size<=NTFS_CREATE_MAX?1:bad(f,"RESIDENT DATA TOO LARGE");
    if(ordinary.size<=NTFS_CREATE_MAX||ordinary.count!=1||ordinary.run[0].count!=1||
       !ordinary.run[0].lcn||create.user_count>=64)
        return bad(f,"FOREIGN NONRESIDENT FILE UNSUPPORTED");
    uint64_t c=ordinary.run[0].lcn;
    for(unsigned i=0;i<create.user_count;i++)if(create.user_lcn[i]==c)return bad(f,"USER DATA CLUSTER SHARED");
    create.user_lcn[create.user_count++]=c;
    return 1;
}
/* Validate an entire root or child leaf; existing user records must be
 * generated by the bounded writer. No alias, deep tree or hardlink support. */
static int validate_leaf(struct ntfs_fs *f,uint8_t *ix,unsigned off,unsigned limit,uint64_t parent,
                         uint64_t id,uint64_t log_id,uint64_t app_id,const struct ntfs_stream *t,
                         const char *name,unsigned *insert,int child);
static int validate_child(struct ntfs_fs *f,uint64_t rid,uint64_t id,uint64_t log_id,uint64_t app_id,
                          const struct ntfs_stream *t,const char *name,unsigned *insert){
    uint8_t *r=create.child;
    if(!record(f,rid,r))return 0;
    const uint8_t *a=attr(r,INDEX_ROOT,1);struct ntfs_stream root;
    if(!a||!stream(f,a,u32(a+4),&root)||!root.resident||root.size<48||
       u16(a+20)!=32||u32(a+4)!=32+root.size||
       u32(r+24)!=(unsigned)(a-r)+u32(a+4)+8||
       u32(a+u32(a+4))!=UINT32_MAX||u32(root.resident)!=0x30||
       u32(root.resident+4)!=1||u32(root.resident+8)!=CLUSTER||root.resident[12]!=1||
       u32(root.resident+16)!=16||u32(root.resident+20)!=root.size-16||
       u32(root.resident+24)!=root.size-16||root.resident[28])
        return bad(f,"CHILD DIRECTORY LAYOUT UNSUPPORTED");
    unsigned off=(unsigned)(root.resident-r)+32,limit=(unsigned)(root.resident-r)+root.size;
    return validate_leaf(f,r,off,limit,rid|((uint64_t)u16(r+16)<<48),id,log_id,app_id,t,name,insert,1);
}
static int validate_leaf(struct ntfs_fs *f,uint8_t *ix,unsigned off,unsigned limit,uint64_t parent,
                         uint64_t id,uint64_t log_id,uint64_t app_id,const struct ntfs_stream *t,
                         const char *name,unsigned *insert,int child){
    char prev[256]={0},current[256];
    while(off+16<=limit){
        uint8_t *e=ix+off;unsigned el=u16(e+8),key=u16(e+10),flags=u16(e+12);
        if(el<16||(el&7)||el>limit-off||key>el-16)return bad(f,"INDEX ENTRY BOUNDS");
        if(flags==2){
            if(el!=16||key||off+el!=limit)return bad(f,"INDEX END INVALID");
            if(!*insert)*insert=off;
            return 1;
        }
        if(flags||!ascii_key(e+16,key,current)||u64(e+16)!=parent||
           (prev[0]&&name_cmp(prev,current)>=0))return bad(f,"INDEX COLLATION UNSUPPORTED");
        uint64_t rid=u64(e)&RECORD_ID_MASK;uint8_t allocated;
        uint8_t *r=create.ordinary;
        if(rid==id||rid>=f->mft.initialized/CREATE_RECORD||!stream_read(f,t,rid/8,1,&allocated)||
           !(allocated&(1u<<(rid%8)))||!record(f,rid,r)||u16(r+16)!=u16(e+6))
            return bad(f,"INDEX REFERENCE INVALID");
        if(rid==app_id){
            /* Only the unique validated root catalog receives the reserved-file
             * exemption. A second link or alternate name is not accepted. */
            if(child||name_cmp(current,CATALOG_NAME)||(u16(r+22)&2))
                return bad(f,"CATALOG ROOT INDEX REFERENCE INVALID");
        }else if(rid>=16&&rid!=log_id){
            int dir=(u16(r+22)&2)!=0;
            char canonical[13];
            if(rid>=4096||create.seen[rid/8]&(1u<<(rid%8))||
               !create_name(current,canonical)||name_cmp(current,canonical)||
               dir!=((u32(e+16+56)&0x10000000u)!=0)||
               !validate_ordinary(f,r,e+16,key,dir))return bad(f,"USER RECORD NOT IN PREPARED PROFILE");
            create.seen[rid/8]|=(uint8_t)(1u<<(rid%8));
            if(dir){
                unsigned ignored=0;
                if(child||!validate_child(f,rid,id,log_id,app_id,t,NULL,&ignored))
                    return bad(f,"UNSUPPORTED CHILD DIRECTORY");
            }
        }else if(child)return bad(f,"SYSTEM RECORD IN CHILD DIRECTORY");
        if(name){
            int cmp=name_cmp(name,current);
            if(!cmp)return bad(f,"FILE EXISTS; NEVER OVERWRITE");
            if(cmp<0&&!*insert)*insert=off;
        }
        unsigned j=0;do{prev[j]=current[j];}while(current[j++]);
        off+=el;
    }
    return bad(f,"INDEX END MISSING");
}
/* Locate a free, fully addressable cluster near the middle of this prepared
 * volume; bounded search, never overwrite a previously allocated cluster. */
/* The volume bitmap alone is not proof that a range is safe on a damaged
 * filesystem. Check every allocated system record and every nonresident
 * attribute, including named $Secure streams. Only an entirely sparse
 * $BadClus:$Bad stream is supported by the prepared profile. */
static int data_cluster_safe(struct ntfs_fs *f,const struct ntfs_stream *mft_bitmap,uint64_t c){
    struct ntfs_stream stream_map;
    uint8_t *r=create.r;
    for(unsigned id=0;id<32;id++){
        uint8_t allocated;
        if(!stream_read(f,mft_bitmap,id/8,1,&allocated))return 0;
        if(!(allocated&(1u<<(id%8))))continue;
        if(!record(f,id,r))return 0;
        for(unsigned at=u16(r+20);u32(r+at)!=UINT32_MAX;at+=u32(r+at+4)){
            const uint8_t *a=r+at;unsigned len=u32(a+4);
            if(!a[8])continue;
            if(id==8&&u32(a)==DATA_ATTR&&a[9]==4){
                unsigned name=u16(a+10),off=u16(a+32);
                if(u16(a+name)!='$'||u16(a+name+2)!='B'||u16(a+name+4)!='a'||
                   u16(a+name+6)!='d'||off<64||off>=len)
                    return bad(f,"BAD CLUSTER MAP UNSUPPORTED");
                unsigned n=a[off];
                if(!n||n>8||off+1+n>=len||a[off+1+n]||
                   bytes_le(a+off+1,n)!=f->clusters)
                    return bad(f,"NONEMPTY BAD CLUSTER MAP UNSUPPORTED");
                continue;
            }
            if(!stream(f,a,len,&stream_map)||intersects(&stream_map,c,1))
                return bad(f,"DATA CLUSTER OVERLAPS OR CANNOT VALIDATE SYSTEM STREAM");
        }
    }
    return 1;
}
static int allocate_data(struct ntfs_fs *f,const uint8_t *data,unsigned len){
    struct ntfs_stream *s=&create.s;
    if(!record(f,6,create.r)||!get_stream(f,create.r,DATA_ATTR,0,s)||s->resident)
        return bad(f,"VOLUME BITMAP UNSUPPORTED");
    uint64_t start=f->clusters/2;
    for(unsigned i=0;i<16;i++){
        uint64_t page=start/4096+i,lba;
        if(page>=f->clusters/4096||!map_sectors(f,s,page*512,1,&lba))break;
        if(!get_extent(f,CVBITMAP,lba,1))return 0;
        for(unsigned j=0;j<4096;j++){
            uint64_t c=page*4096+j;
            if(c<start||c>=f->clusters-1||create.ext[CVBITMAP].before[j/8]&(1u<<(j%8)))continue;
            if(!get_extent(f,CDATA,c*8,8))return 0;
            create.ext[CVBITMAP].after[j/8]|=(uint8_t)(1u<<(j%8));
            clear(create.ext[CDATA].after,CLUSTER);
            copy(create.ext[CDATA].after,data,len);
            return 1;
        }
    }
    return bad(f,"NO FREE DATA CLUSTER IN BOUNDED SEARCH");
}
static int create_node(struct ntfs_fs *f,const char *input,const uint8_t *data,unsigned len,
                      ntfs_writer write,ntfs_flusher flush,uint64_t *created,int directory){
    char name[13],folder[13];unsigned nl;
    uint8_t *r=create.r;
    struct ntfs_stream *s=&create.s,*t=&create.t;
    uint64_t id=0,lba,log_id,log_sector,app_id=UINT64_MAX,app_sector=0,parent,mirror_lcn,parent_id=5;
    unsigned seq=0,sec_len=0,insert=0;
    if(created)*created=0;
    for(unsigned i=0;i<CCOUNT;i++)create.ext[i].count=0;
    create.user_count=0;clear(create.seen,sizeof(create.seen));
    if(!created||!split_path(input,folder,name)||len>NTFS_LARGE_MAX||(!data&&len)||(!write!=!flush)||
       (directory&&(folder[0]||len)))
        return bad(f,"INVALID 8.3 PATH, DATA SIZE OR WRITE CALLBACKS");
    if(!folder[0]&&(!name_cmp(name,REPORT_NAME)||!name_cmp(name,CATALOG_NAME)))
        return bad(f,"RESERVED FILE NAME; NEVER CREATE OR OVERWRITE");
    for(nl=0;name[nl];nl++);
    for(unsigned i=0;i<len;i++)if(data[i]<32||data[i]>126)return bad(f,"ONLY PRINTABLE ASCII DATA SUPPORTED");
    if(f->record_bytes!=CREATE_RECORD||!ntfs_report_location(f,&log_sector,&log_id))
        return bad(f,"PREPARED NINJA-OS NTFS WITH RESERVED LOG FILE REQUIRED");
    /* Old prepared volumes may lack the catalog. If any root name matches,
     * require the full reserved-location checks, not an arbitrary exemption. */
    struct path_lookup app={.name=CATALOG_NAME};unsigned entries;
    if(!ntfs_list(f,5,path_entry,&app,&entries))return 0;
    if(app.found){
        if(app.found!=1||app.directory||!ntfs_app_location(f,&app_sector,&app_id)||
           app_id!=app.id||app_id>=4096)
            return bad(f,"RESERVED CATALOG INVALID");
    }
    if(folder[0]&&!lookup_component(f,5,folder,&parent_id,1))return 0;
    if(parent_id!=5&&(parent_id<32||parent_id==log_id||parent_id==app_id||parent_id>=4096))
        return bad(f,"ONLY PREPARED FIRST-LEVEL DIRECTORIES SUPPORTED");
    /* Require clean, freshly initialized log rather than replaying NTFS transactions. */
    if(!record(f,2,r)||!get_stream(f,r,DATA_ATTR,0,s)||s->size<8192||
       !stream_read(f,s,0,CLUSTER,create.scratch))return bad(f,"UNSUPPORTED LOGFILE");
    for(unsigned i=0;i<CLUSTER;i++)if(create.scratch[i]!=255)return bad(f,"NTFS JOURNAL NOT EMPTY");
    if(!stream_read(f,s,CLUSTER,CLUSTER,create.scratch))return 0;
    for(unsigned i=0;i<CLUSTER;i++)if(create.scratch[i]!=255)return bad(f,"NTFS JOURNAL NOT EMPTY");
    if(!record(f,3,r)||!get_stream(f,r,0x60,0,s)||!s->resident||s->size!=16)
        return bad(f,"NINJA-OS VOLUME LABEL REQUIRED");
    for(unsigned i=0;i<8;i++)if(u16(s->resident+2*i)!=(uint8_t)"NINJA-OS"[i])return bad(f,"NINJA-OS VOLUME LABEL REQUIRED");
    if(!get_stream(f,r,0x70,0,s)||!s->resident||s->size!=12||s->resident[8]!=3||
       s->resident[9]!=1||u16(s->resident+10))return bad(f,"NTFS VOLUME FLAGS UNSUPPORTED");
    unsigned flag_off=(unsigned)(s->resident-r)+10;
    if(!map_sectors(f,&f->mft,3*CREATE_RECORD,2,&lba)||!get_extent(f,CVOLUME,lba,2))return 0;
    if(!sector(f,0,create.scratch))return 0;
    mirror_lcn=u64(create.scratch+56);
    if(!record(f,1,r)||!get_stream(f,r,DATA_ATTR,0,s)||s->resident||s->size<4096||
       !map_sectors(f,s,3*CREATE_RECORD,2,&lba)||lba!=mirror_lcn*8+6||
       !get_extent(f,CMIRROR,lba,2)||
       !bytes_same(create.ext[CVOLUME].before,create.ext[CMIRROR].before,CREATE_RECORD))
        return bad(f,"MFT MIRROR DOES NOT MATCH");
    copy(create.dirty,create.ext[CVOLUME].before,CREATE_RECORD);
    if(!record_valid(f,create.dirty))return 0;
    put16(create.dirty+flag_off,1);
    copy(create.ext[CVOLUME].after,create.dirty,CREATE_RECORD);
    put16(create.ext[CVOLUME].after+flag_off,0);
    if(!protect_record(create.dirty,CREATE_RECORD))return bad(f,"DIRTY FLAG FIXUP FAILED");
    /* Use a fresh update sequence for the final clean image. */
    put16(create.ext[CVOLUME].after+u16(create.ext[CVOLUME].after+4),
          u16(create.dirty+u16(create.dirty+4)));
    if(!protect_record(create.ext[CVOLUME].after,CREATE_RECORD))return bad(f,"CLEAN FLAG FIXUP FAILED");
    copy(create.ext[CMIRROR].after,create.ext[CVOLUME].after,CREATE_RECORD);
    /* The collation subset is checked against the volume's actual UpCase table. */
    if(!record(f,10,r)||!get_stream(f,r,DATA_ATTR,0,s)||!stream_read(f,s,0,256,create.scratch))return 0;
    for(unsigned i=0;i<128;i++)if(u16(create.scratch+2*i)!=upper(i))return bad(f,"ASCII UPCASE TABLE UNSUPPORTED");
    /* Inherit the prepared log file's simple resident security descriptor.
     * Timestamps are the seed file's timestamps, not an unimplemented RTC. */
    if(!record(f,log_id,r)||!get_stream(f,r,0x10,0,s)||!s->resident||s->size!=48||
       u32(s->resident+32)!=0x20)return bad(f,"SEED STANDARD INFORMATION UNSUPPORTED");
    copy(create.stdinfo,s->resident,48);
    if(!get_stream(f,r,0x50,0,s)||!s->resident||s->size<20||s->size>sizeof(create.security)||
       s->resident[0]!=1||!(u16(s->resident+2)&0x8000))return bad(f,"SEED SECURITY DESCRIPTOR UNSUPPORTED");
    sec_len=(unsigned)s->size;copy(create.security,s->resident,sec_len);
    /* Find an initialized, empty, inactive MFT record. Never grow $MFT or use reserved slots. */
    if(!record(f,0,r)||!get_stream(f,r,BITMAP_ATTR,0,t)||t->resident)return bad(f,"MFT BITMAP UNSUPPORTED");
    uint64_t end=f->mft.initialized/CREATE_RECORD;
    if(end>4096)end=4096;
    for(uint64_t i=32;i<end;i++){
        uint8_t bit;
        if(!stream_read(f,t,i/8,1,&bit))return 0;
        if(bit&(1u<<(i%8)))continue;
        if(!map_sectors(f,&f->mft,i*CREATE_RECORD,2,&lba)||!get_extent(f,CFILE,lba,2))return 0;
        copy(r,create.ext[CFILE].before,CREATE_RECORD);
        if(!fixup(f,r,CREATE_RECORD,"FILE",42))return 0;
        unsigned at=u16(r+20),used=u32(r+24);
        if(u16(r+22)||u16(r+18)||u64(r+32)||u32(r+44)!=i||u32(r+28)!=CREATE_RECORD||
           at<56||at>CREATE_RECORD-8||used!=at+8||u32(r+at)!=UINT32_MAX)
            return bad(f,"FREE MFT RECORD NOT EMPTY");
        id=i;seq=(unsigned)u16(r+16)+1;if(seq>=65535||!seq)seq=1;break;
    }
    if(!id)return bad(f,"NO INITIALIZED FREE MFT RECORD; GROWTH NOT IMPLEMENTED");
    /* Bitmap logical size is usually 16 bytes. Its first physical sector
     * is entirely allocated; preserve every byte except the selected bit. */
    if(id>=4096||t->count!=1||!t->run[0].count||id/8>=t->initialized)
        return bad(f,"MFT BITMAP SECTOR UNSUPPORTED");
    lba=t->run[0].lcn*8;
    if(!get_extent(f,CBITMAP,lba,1))return 0;
    if(create.ext[CBITMAP].before[(id/8)%512]&(1u<<(id%8)))return bad(f,"MFT BIT ALREADY SET");
    create.ext[CBITMAP].after[(id/8)%512]|=(uint8_t)(1u<<(id%8));
    /* Only a root index with exactly one leaf and no promoted keys. */
    if(!record(f,5,r))return 0;
    parent=UINT64_C(5)|((uint64_t)u16(r+16)<<48);
    if(!get_stream(f,r,INDEX_ROOT,1,s)||!s->resident||s->size!=56||
       u32(s->resident)!=0x30||u32(s->resident+4)!=1||u32(s->resident+8)!=CLUSTER||
       u32(s->resident+16)!=16||u32(s->resident+20)!=40||u32(s->resident+24)!=40||
       s->resident[28]!=1||u16(s->resident+40)!=24||u16(s->resident+42)||
       u16(s->resident+44)!=3||u64(s->resident+48))
        return bad(f,"ROOT INDEX SPLIT OR UNSUPPORTED LAYOUT");
    if(!get_stream(f,r,INDEX_ALLOC,1,s)||s->resident||s->size!=CLUSTER||
       !map_sectors(f,s,0,8,&lba)||!get_extent(f,CINDEX,lba,8))return bad(f,"ROOT INDEX LEAF UNSUPPORTED");
    uint8_t bit;
    if(!get_stream(f,r,BITMAP_ATTR,1,s)||!s->resident||!s->size||!stream_read(f,s,0,1,&bit)||bit!=1)
        return bad(f,"ROOT INDEX BITMAP UNSUPPORTED");
    for(unsigned i=1;i<s->size;i++)if(s->resident[i])return bad(f,"ROOT INDEX HAS MORE THAN ONE LEAF");
    uint8_t *ix=create.root_index;
    copy(ix,create.ext[CINDEX].before,CLUSTER);
    if(!fixup(f,ix,CLUSTER,"INDX",40)||u64(ix+16)||ix[36]||u32(ix+32)!=CLUSTER-24)
        return bad(f,"ROOT LEAF HEADER INVALID");
    unsigned off=u32(ix+24),used=u32(ix+28);
    if(off<40||(off&7)||off+24<u16(ix+4)+u16(ix+6)*2u||used>CLUSTER-24||off>used)
        return bad(f,"ROOT LEAF BOUNDS");
    unsigned limit=24+used;
    uint64_t root_sector=create.ext[CINDEX].sector;
    if(!validate_leaf(f,ix,24+off,limit,parent,id,log_id,app_id,t,parent_id==5?name:NULL,&insert,0))return 0;
    /* Reject allocated user records not reachable from the verified tree. */
    for(uint64_t rid=32;rid<end;rid++){
        uint8_t allocated;
        if(!stream_read(f,t,rid/8,1,&allocated))return 0;
        if(rid!=log_id&&rid!=app_id&&(allocated&(1u<<(rid%8)))&&!(create.seen[rid/8]&(1u<<(rid%8))))
            return bad(f,"UNREACHABLE ALLOCATED USER RECORD");
    }
    if(parent_id!=5){
        if(!(create.seen[parent_id/8]&(1u<<(parent_id%8))))return bad(f,"PARENT NOT VALIDATED");
        if(!map_sectors(f,&f->mft,parent_id*CREATE_RECORD,2,&lba)||!get_extent(f,CINDEX,lba,2))return 0;
        copy(create.child,create.ext[CINDEX].before,CREATE_RECORD);
        if(!record_valid(f,create.child))return 0;
        /* Already verified every existing child while checking the root.
         * Revalidate the parent index to compute the insertion offset,
         * preserving the global allocated-cluster accounting. */
        const uint8_t *a=attr(create.child,INDEX_ROOT,1);
        struct ntfs_stream pr;
        if(!a||!stream(f,a,u32(a+4),&pr)||!pr.resident||pr.size<48||
           u16(a+20)!=32||u32(a+4)!=32+pr.size||
           u32(create.child+24)!=(unsigned)(a-create.child)+u32(a+4)+8||
           u32(a+u32(a+4))!=UINT32_MAX||u32(pr.resident+16)!=16||
           u32(pr.resident+20)!=pr.size-16||u32(pr.resident+24)!=pr.size-16||pr.resident[28])
            return bad(f,"PARENT INDEX CHANGED");
        unsigned attr_off=(unsigned)(a-create.child),value_off=attr_off+32;
        limit=value_off+u32(a+16);
        insert=0;off=value_off+32;
        while(off+16<=limit){
            const uint8_t *e=create.child+off;
            unsigned el=u16(e+8),key=u16(e+10),flags=u16(e+12);
            if(el<16||(el&7)||el>limit-off||key>el-16)return bad(f,"PARENT INDEX CHANGED");
            if(flags==2){if(el!=16||key||off+el!=limit)return bad(f,"PARENT INDEX END INVALID");
                if(!insert)insert=off;
                break;
            }
            if(flags)return bad(f,"PARENT INDEX CHANGED");
            char existing[256];
            if(!ascii_key(e+16,u16(e+10),existing))return bad(f,"PARENT INDEX CHANGED");
            int cmp=name_cmp(name,existing);
            if(!cmp)return bad(f,"FILE EXISTS; NEVER OVERWRITE");
            if(cmp<0&&!insert)insert=off;
            off+=u16(e+8);
        }
        if(!insert||off+16!=limit||u16(create.child+off+12)!=2)return bad(f,"PARENT INDEX END MISSING");
        unsigned entrylen=align8(16+66+2*nl);
        if(entrylen>CREATE_RECORD-u32(create.child+24))
            return bad(f,"CHILD DIRECTORY FULL; INDEX SPLIT NOT IMPLEMENTED");
        ix=create.ext[CINDEX].after;
        copy(ix,create.child,CREATE_RECORD);
        parent=parent_id|((uint64_t)u16(ix+16)<<48);
        /* Move the attribute's end marker as well as the index entries. */
        unsigned oldused=u32(ix+24);
        for(unsigned j=oldused;j>insert;j--)ix[j+entrylen-1]=ix[j-1];
        put32(ix+24,oldused+entrylen);
        put32(ix+attr_off+4,u32(ix+attr_off+4)+entrylen);
        put32(ix+attr_off+16,u32(ix+attr_off+16)+entrylen);
        put32(ix+value_off+20,u32(ix+value_off+20)+entrylen);
        put32(ix+value_off+24,u32(ix+value_off+24)+entrylen);
    }else{
        unsigned entrylen=align8(16+66+2*nl);
        if(entrylen>CLUSTER-limit)return bad(f,"ROOT INDEX FULL; SPLIT NOT IMPLEMENTED");
        ix=create.ext[CINDEX].after;
        copy(ix,create.root_index,CLUSTER);
        for(unsigned j=limit;j>insert;j--)ix[j+entrylen-1]=ix[j-1];
        put32(ix+28,used+entrylen);
    }
    if(len>NTFS_CREATE_MAX&&(!allocate_data(f,data,len)||
       !data_cluster_safe(f,t,create.ext[CDATA].sector/8)))return 0;
    unsigned keylen=66+2*nl,entrylen=align8(16+keylen);
    clear(create.filename,sizeof(create.filename));
    for(unsigned i=0;i<nl;i++)put16(create.filename+66+i*2,(uint8_t)name[i]);
    if(!build_file(f,(uint32_t)id,seq,nl,parent,data,len,sec_len,directory))return 0;
    clear(ix+insert,entrylen);put64(ix+insert,id|((uint64_t)seq<<48));
    put16(ix+insert+8,entrylen);put16(ix+insert+10,keylen);
    copy(ix+insert+16,create.filename,keylen);
    if(!protect_record(ix,parent_id==5?CLUSTER:CREATE_RECORD))return bad(f,"INDEX FIXUP FAILED");
    /* Distinct non-MFT ranges must be outside the MFT, and all targets
     * must avoid common system data streams and the root security stream. */
    for(unsigned i=0;i<CCOUNT;i++){
        const struct create_extent *e=&create.ext[i];
        uint64_t first=e->sector/8,clusters=(e->sector%8+e->count+7)/8;
        if(!e->count)continue;
        if(i!=CVOLUME&&i!=CFILE&&!(i==CINDEX&&parent_id!=5)&&intersects(&f->mft,first,clusters))
            return bad(f,"NON-MFT TARGET OVERLAPS MFT");
    }
    const unsigned system_data[]={1,2,4,6,7,10};
    for(unsigned k=0;k<sizeof(system_data)/sizeof(system_data[0]);k++){
        if(!record(f,system_data[k],r)||!get_stream(f,r,DATA_ATTR,0,s))return 0;
        for(unsigned i=0;i<CCOUNT;i++){
            const struct create_extent *e=&create.ext[i];
            if(!e->count||(i==CMIRROR&&system_data[k]==1)||(i==CVBITMAP&&system_data[k]==6))continue;
            if(intersects(s,e->sector/8,(e->sector%8+e->count+7)/8))
                return bad(f,"METADATA TARGET OVERLAPS SYSTEM DATA");
        }
    }
    if(!record(f,5,r)||!get_stream(f,r,0x50,0,s))return 0;
    for(unsigned i=0;i<CCOUNT;i++){
        const struct create_extent *e=&create.ext[i];
        if(e->count&&intersects(s,e->sector/8,(e->sector%8+e->count+7)/8))
            return bad(f,"METADATA TARGET OVERLAPS ROOT SECURITY");
    }
    /* Verify disjoint target sectors, not the report file, and allocated clusters. */
    if(!record(f,6,r)||!get_stream(f,r,DATA_ATTR,0,s))return 0;
    for(unsigned j=0;j<create.user_count;j++){
        uint8_t b;uint64_t c=create.user_lcn[j];
        if((app_id!=UINT64_MAX&&c*8<app_sector+128&&app_sector<c*8+8)||
           (c*8<log_sector+128&&log_sector<c*8+8))return bad(f,"USER DATA OVERLAPS RESERVED FILE");
        if(!stream_read(f,s,c/8,1,&b)||!(b&(1u<<(c%8))))return bad(f,"EXISTING USER CLUSTER UNALLOCATED");
    }
    for(unsigned i=0;i<CCOUNT;i++){
        struct create_extent *e=&create.ext[i];uint64_t last=e->sector+e->count;
        if(!e->count)continue;
        if(i!=CINDEX&&e->sector<root_sector+8&&root_sector<last)return bad(f,"WRITE OVERLAPS ROOT INDEX");
        for(unsigned j=0;j<create.user_count;j++){
            uint64_t c=create.user_lcn[j]*8;
            if(e->sector<c+8&&c<last)return bad(f,"WRITE OVERLAPS USER DATA");
        }
        if(i==CDATA&&intersects(t,e->sector/8,1))return bad(f,"DATA OVERLAPS MFT BITMAP");
        if(e->sector<log_sector+128&&log_sector<last)return bad(f,"WRITE OVERLAPS REPORT FILE");
        if(app_id!=UINT64_MAX&&e->sector<app_sector+128&&app_sector<last)
            return bad(f,"WRITE OVERLAPS APP CATALOG");
        for(unsigned j=0;j<i;j++){
            struct create_extent *other=&create.ext[j];
            if(other->count&&e->sector<other->sector+other->count&&other->sector<last)return bad(f,"METADATA WRITE OVERLAP");
        }
        for(uint64_t c=e->sector/8;c<=(last-1)/8;c++){
            uint8_t b;
            if(!stream_read(f,s,c/8,1,&b)||((b&(1u<<(c%8)))!=0)==(i==CDATA))
                return bad(f,"TARGET ALLOCATION BIT MISMATCH");
        }
        for(unsigned j=0;j<e->count;j++)
            if(!sector(f,e->sector+j,create.scratch)||!bytes_same(create.scratch,e->before+j*512,512))
                return bad(f,"METADATA CHANGED DURING PREVIEW");
    }
    *created=id;if(!write)return 1;
    /* Dirty marker is persisted before metadata changes; on any incomplete
     * write leave dirty and refuse further NTFS operations. No journal replay. */
    if(!write_verified(f,write,flush,CVOLUME,create.dirty)||
       !write_verified(f,write,flush,CMIRROR,create.dirty)||
       (len>NTFS_CREATE_MAX&&(!write_verified(f,write,flush,CDATA,create.ext[CDATA].after)||
                              !write_verified(f,write,flush,CVBITMAP,create.ext[CVBITMAP].after)))||
       !write_verified(f,write,flush,CFILE,create.ext[CFILE].after)||
       !write_verified(f,write,flush,CBITMAP,create.ext[CBITMAP].after)||
       !write_verified(f,write,flush,CINDEX,create.ext[CINDEX].after))return -1;
    if(!confirm_created(f,parent_id,name,id,data,len,directory)){bad(f,"CREATED FILE VALIDATION FAILED; VOLUME LEFT DIRTY");return -1;}
    if(!write_verified(f,write,flush,CMIRROR,create.ext[CMIRROR].after)||
       !write_verified(f,write,flush,CVOLUME,create.ext[CVOLUME].after))return -1;
    return 1;
}

int ntfs_create_small(struct ntfs_fs *f,const char *name,const uint8_t *data,unsigned len,
                      ntfs_writer write,ntfs_flusher flush,uint64_t *created){
    if(len>NTFS_CREATE_MAX)return bad(f,"RESIDENT FILE SIZE LIMIT");
    return create_node(f,name,data,len,write,flush,created,0);
}
int ntfs_create_directory(struct ntfs_fs *f,const char *name,ntfs_writer write,
                          ntfs_flusher flush,uint64_t *created){
    return create_node(f,name,NULL,0,write,flush,created,1);
}

int ntfs_create_large(struct ntfs_fs *f,const char *name,const uint8_t *data,unsigned len,
                      ntfs_writer write,ntfs_flusher flush,uint64_t *created){
    if(len<=NTFS_CREATE_MAX||len>NTFS_LARGE_MAX)return bad(f,"LARGE FILE SIZE LIMIT");
    return create_node(f,name,data,len,write,flush,created,0);
}
