#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#include "ntfs.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
struct source { FILE *f; uint64_t sectors; unsigned writes,flushes,fail_write,fail_flush; };
static int rd(void *ctx,uint64_t lba,uint8_t data[512]){
    struct source *s=ctx;
    return lba<s->sectors&&!fseeko(s->f,(off_t)(lba*512),SEEK_SET)&&fread(data,1,512,s->f)==512;
}
static int wr(void *ctx,uint64_t lba,unsigned count,const uint8_t *data){
    struct source *s=ctx;assert(count&&lba<s->sectors&&count<=s->sectors-lba);
    if(++s->writes==s->fail_write)return 0;
    return !fseeko(s->f,(off_t)(lba*512),SEEK_SET)&&fwrite(data,512,count,s->f)==count;
}
static int flush(void *ctx){
    struct source *s=ctx;
    return ++s->flushes!=s->fail_flush&&!fflush(s->f)&&!fsync(fileno(s->f));
}
int main(int argc,char **argv){
    if(argc!=2&&argc!=3&&argc!=4&&argc!=5)return 2;
    FILE *f=fopen(argv[1],"r+b");if(!f)return 2;
    struct stat st;
    if(fstat(fileno(f),&st)||!S_ISREG(st.st_mode)||st.st_size%512||st.st_size<512){fclose(f);return 2;}
    struct source s={.f=f,.sectors=(uint64_t)st.st_size/512};
    if(argc==4){s.fail_write=(unsigned)atoi(argv[2]);s.fail_flush=(unsigned)atoi(argv[3]);}
    struct ntfs_fs fs;uint64_t id=0;unsigned count,n;uint64_t size;
    uint8_t buf[NTFS_PREVIEW_LIMIT];const uint8_t data[]="ninja-os native resident file";
    assert(ntfs_open(&fs,rd,&s,s.sectors));
    if(argc==3&&!strcmp(argv[2],"refuse-catalog")){
        assert(!ntfs_create_small(&fs,"HELLO.TXT",data,sizeof(data)-1,wr,flush,&id));
        assert(!s.writes&&!s.flushes);
        assert(fs.error&&strstr(fs.error,"RESERVED CATALOG INVALID"));
        puts("PASS: malformed reserved catalog refused before any write");
        fclose(f);return 0;
    }
    if(argc==5&&!strcmp(argv[2],"large-fault")){
        uint8_t big[NTFS_LARGE_MAX];
        for(unsigned i=0;i<sizeof(big);i++)big[i]=(uint8_t)('A'+i%26);
        s.fail_write=(unsigned)atoi(argv[3]);s.fail_flush=(unsigned)atoi(argv[4]);
        uint64_t planned;
        assert(ntfs_create_large(&fs,"DOCS/LARGE.BIN",big,sizeof(big),NULL,NULL,&planned));
        assert(!s.writes&&!s.flushes);
        int result=ntfs_create_large(&fs,"DOCS/LARGE.BIN",big,sizeof(big),wr,flush,&id);
        assert(result==(s.fail_write||s.fail_flush?-1:1));
        printf("PASS: large transfer result %d writes=%u flushes=%u\n",result,s.writes,s.flushes);
        fclose(f);return 0;
    }
    if(argc==3&&!strcmp(argv[2],"v11")){
        uint64_t dir,note,large;
        uint8_t big[NTFS_LARGE_MAX];
        for(unsigned i=0;i<sizeof(big);i++)big[i]=(uint8_t)('A'+i%26);
        assert(ntfs_resolve(&fs,"docs",1,&dir)&&dir==34);
        assert(!ntfs_create_small(&fs,"MISSING/NOTE.TXT",data,6,wr,flush,&id));
        assert(ntfs_create_small(&fs,"docs/note.txt",(const uint8_t *)"nested",6,NULL,NULL,&note)&&note==36);
        assert(!s.writes&&!s.flushes);
        assert(ntfs_create_small(&fs,"docs/note.txt",(const uint8_t *)"nested",6,wr,flush,&id)&&id==note);
        assert(ntfs_open(&fs,rd,&s,s.sectors)&&ntfs_resolve(&fs,"DOCS/NOTE.TXT",0,&id)&&id==note);
        assert(ntfs_preview(&fs,id,buf,&n,&size)&&n==6&&size==6&&!memcmp(buf,"nested",6));
        assert(!ntfs_create_small(&fs,"docs/NOTE.TXT",data,6,wr,flush,&id));
        assert(!ntfs_create_directory(&fs,"docs/sub",wr,flush,&id));
        assert(s.writes==7&&s.flushes==7);
        if(!ntfs_create_large(&fs,"docs/large.bin",big,sizeof(big),NULL,NULL,&large)){
            fprintf(stderr,"large preview refused: %s\n",fs.error);return 1;
        }
        assert(large==37&&s.writes==7);
        int result=ntfs_create_large(&fs,"docs/large.bin",big,sizeof(big),wr,flush,&id);
        if(result!=1){fprintf(stderr,"large create refused: %s\n",fs.error);return 1;}
        assert(id==large&&s.writes==16&&s.flushes==16);
        assert(ntfs_open(&fs,rd,&s,s.sectors)&&ntfs_list(&fs,dir,NULL,NULL,&count)&&count==2);
        assert(ntfs_resolve(&fs,"DOCS/LARGE.BIN",0,&id)&&id==large);
        assert(ntfs_preview(&fs,id,buf,&n,&size)&&n==sizeof(buf)&&size==sizeof(big)&&!memcmp(buf,big,n));
        assert(!ntfs_create_large(&fs,"docs/large.bin",big,sizeof(big),wr,flush,&id));
        assert(s.writes==16);
        /* Revalidate the nonempty directory and allocated file before another
         * root creation. Preview only, to preserve deterministic images. */
        assert(ntfs_create_small(&fs,"AFTER.TXT",data,6,NULL,NULL,&id)&&id==38);
        printf("PASS: nested file and 4096-byte file; exact path resolution, no overwrite, root preview after child allocation\n");
        fclose(f);return 0;
    }
    if(argc==3){
        uint8_t big[NTFS_CREATE_MAX+1];memset(big,'a',sizeof(big));
        assert(!ntfs_create_small(&fs,"TOOBIG.TXT",big,sizeof(big),wr,flush,&id));
        assert(ntfs_create_directory(&fs,"DOCS",NULL,NULL,&id)==1);
        assert(!s.writes&&!s.flushes);
        uint64_t planned=id;
        assert(ntfs_create_directory(&fs,"DOCS",wr,flush,&id)==1&&id==planned);
        assert(ntfs_open(&fs,rd,&s,s.sectors)&&ntfs_list(&fs,id,NULL,NULL,&count)&&count==0);
        assert(!ntfs_create_directory(&fs,"DOCS",wr,flush,&id));
        assert(s.writes==7&&s.flushes==7);
        assert(ntfs_create_small(&fs,"BIG.TXT",big,NTFS_CREATE_MAX,wr,flush,&id)==1);
        assert(ntfs_open(&fs,rd,&s,s.sectors)&&ntfs_preview(&fs,id,buf,&n,&size)&&
               n==NTFS_CREATE_MAX&&size==n&&!memcmp(buf,big,n));
        assert(s.writes==14&&s.flushes==14);
        printf("PASS: created empty directory and verified %u-byte resident file\n",n);
        fclose(f);return 0;
    }
    assert(!ntfs_create_small(&fs,"NINJALOG.BIN",data,sizeof(data)-1,wr,flush,&id));
    assert(fs.error&&!strcmp(fs.error,"RESERVED FILE NAME; NEVER CREATE OR OVERWRITE"));
    assert(!ntfs_create_small(&fs,"NINJAAPP.BIN",data,sizeof(data)-1,wr,flush,&id));
    assert(fs.error&&!strcmp(fs.error,"RESERVED FILE NAME; NEVER CREATE OR OVERWRITE"));
    assert(!ntfs_create_directory(&fs,"ninjaapp.bin",wr,flush,&id));
    assert(fs.error&&!strcmp(fs.error,"RESERVED FILE NAME; NEVER CREATE OR OVERWRITE"));
    assert(!ntfs_create_small(&fs,"CON.TXT",data,sizeof(data)-1,wr,flush,&id));
    assert(!s.writes&&!s.flushes);
    if(!ntfs_create_small(&fs,"hello.txt",data,sizeof(data)-1,NULL,NULL,&id)){
        fprintf(stderr,"preview refused: %s\n",fs.error);return 1;
    }
    assert(!s.writes&&!s.flushes);
    uint64_t planned=id;
    int result=ntfs_create_small(&fs,"hello.txt",data,sizeof(data)-1,wr,flush,&id);
    if(s.fail_write||s.fail_flush){
        assert(result==-1);
        printf("PASS: injected failure stopped at writes=%u flushes=%u: %s\n",s.writes,s.flushes,fs.error);
        fclose(f);return 0;
    }
    if(result!=1){fprintf(stderr,"create refused: %s\n",fs.error);return 1;}
    assert(id==planned&&s.writes==7&&s.flushes==7);
    assert(ntfs_open(&fs,rd,&s,s.sectors)&&ntfs_list(&fs,5,NULL,NULL,&count));
    assert(ntfs_preview(&fs,id,buf,&n,&size)&&n==sizeof(data)-1&&size==n&&!memcmp(buf,data,n));
    printf("PASS: native NTFS creation verified record %llu entries %u\n",(unsigned long long)id,count);
    assert(!ntfs_create_small(&fs,"HELLO.TXT",data,sizeof(data)-1,wr,flush,&id));
    assert(s.writes==7&&s.flushes==7);
    assert(ntfs_create_small(&fs,"ZTEST.TXT",data,0,wr,flush,&id)==1);
    assert(ntfs_open(&fs,rd,&s,s.sectors)&&ntfs_preview(&fs,id,buf,&n,&size)&&!n&&!size);
    assert(s.writes==14&&s.flushes==14);
    printf("PASS: second native file, empty resident data, record %llu\n",(unsigned long long)id);
    fclose(f);return 0;
}
