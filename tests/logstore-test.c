#include "logstore.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t disk[LOG_FILE_BYTES],reference[LOG_FILE_BYTES],text[LOG_TEXT_MAX],readback[LOG_TEXT_MAX];
static unsigned writes,flushes,failwrite,failflush,failread;
static int rd(void *ctx,unsigned sec,unsigned n,uint8_t *data){
    (void)ctx;assert(n&&sec<128&&n<=128-sec);if(failread)return 0;
    memcpy(data,disk+sec*512,n*512);return 1;
}
static int wr(void *ctx,unsigned sec,unsigned n,const uint8_t *data){
    (void)ctx;assert(n&&sec<128&&n<=128-sec);if(++writes==failwrite)return 0;
    memcpy(disk+sec*512,data,n*512);return 1;
}
static int flush(void *ctx){(void)ctx;return ++flushes!=failflush;}
static void baseline(void){memcpy(disk,reference,sizeof disk);writes=flushes=failwrite=failflush=failread=0;}
int main(int argc,char **argv){
    assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f&&fread(disk,1,sizeof disk,f)==sizeof disk);fclose(f);
    struct log_ops ops={rd,wr,flush};struct log_info i;
    assert(logstore_read(&ops,NULL,&i,readback)&&i.sequence==0&&i.length==0);
    memcpy(text,"FIRST SAVED REPORT",18);
    assert(logstore_save(&ops,NULL,text,18,0,&i)&&i.sequence==1&&i.length==18);
    memcpy(reference,disk,sizeof disk);
    for(unsigned j=0;j<sizeof text;j++)text[j]=(uint8_t)(j*17u);
    baseline();assert(logstore_save(&ops,NULL,text,sizeof text,7,&i)&&i.sequence==2);
    assert(logstore_read(&ops,NULL,&i,readback)&&i.sequence==2&&i.dropped==7&&!memcmp(text,readback,sizeof text));
    unsigned wc=writes,fc=flushes;
    for(unsigned fail=1;fail<=wc;fail++){
        baseline();failwrite=fail;
        assert(!logstore_save(&ops,NULL,text,sizeof text,7,&i));
        assert(!memcmp(disk+32768,reference+32768,32768));
        assert(logstore_read(&ops,NULL,&i,readback)&&i.sequence==1&&i.length==18);
    }
    for(unsigned fail=1;fail<=fc;fail++){
        baseline();failflush=fail;
        assert(!logstore_save(&ops,NULL,text,sizeof text,7,&i));
        assert(!memcmp(disk+32768,reference+32768,32768));
        assert(logstore_read(&ops,NULL,&i,readback)&&(i.sequence==1||i.sequence==2));
    }
    baseline();failread=1;assert(!logstore_save(&ops,NULL,text,sizeof text,7,&i)&&!writes);
    baseline();assert(logstore_save(&ops,NULL,text,sizeof text,7,&i));disk[512]^=1;
    assert(logstore_read(&ops,NULL,&i,readback)&&i.sequence==1);
    memset(disk,0,sizeof disk);writes=0;
    assert(!logstore_save(&ops,NULL,text,sizeof text,7,&i)&&!writes);
    printf("PASS: seeded report slots, generation/CRC, 34 write and %u flush fault paths, torn-slot fallback and refusal\n",fc);
}
