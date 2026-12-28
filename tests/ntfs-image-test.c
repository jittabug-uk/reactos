#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#include "ntfs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
struct source {FILE *f;uint64_t sectors;};
static int rd(void *ctx,uint64_t lba,uint8_t data[512]){
    struct source *s=ctx;
    return lba<s->sectors&&!fseeko(s->f,(off_t)(512*lba),SEEK_SET)&&fread(data,1,512,s->f)==512;
}
static void entry(void *ctx,uint64_t id,int dir,const char *name){
    (void)ctx;printf("MFT %llu %s %s\n",(unsigned long long)id,dir?"DIR":"FILE",name);
}
int main(int argc,char **argv){
    if(argc!=2&&argc!=3)return 2;
    FILE *in=fopen(argv[1],"rb");if(!in)return 2;
    struct stat st;
    if(fstat(fileno(in),&st)||!S_ISREG(st.st_mode)||st.st_size<512||st.st_size%512){fclose(in);return 2;}
    struct source s={in,(uint64_t)st.st_size/512};
    struct ntfs_fs fs;unsigned n;
    if(!ntfs_open(&fs,rd,&s,s.sectors)||!ntfs_list(&fs,5,entry,NULL,&n)){
        fprintf(stderr,"FAIL: %s\n",fs.error);fclose(in);return 1;
    }
    printf("PASS: real NTFS image MFT and root directory (%u entries)\n",n);
    if(argc==3){
        uint64_t first,id;
        if(!(strcmp(argv[2],"apps")==0?ntfs_app_location(&fs,&first,&id):ntfs_report_location(&fs,&first,&id))){fprintf(stderr,"FAIL: %s\n",fs.error);fclose(in);return 1;}
        printf("%s FILE SECTOR %llu RECORD %llu\n",strcmp(argv[2],"apps")==0?"APP":"REPORT",(unsigned long long)first,(unsigned long long)id);
    }
    fclose(in);return 0;
}
