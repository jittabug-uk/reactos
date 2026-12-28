#include "apps.h"
#include "logstore.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t disk[LOG_FILE_BYTES],before[LOG_FILE_BYTES],readback[LOG_TEXT_MAX];
static unsigned writes,flushes,failwrite,failflush,failread;
static int rd(void *ctx,unsigned sec,unsigned n,uint8_t *data){
    (void)ctx;assert(n&&sec<128&&n<=128-sec);if(failread)return 0;
    memcpy(data,disk+sec*512,n*512);return 1;
}
static int wr(void *ctx,unsigned sec,unsigned n,const uint8_t *data){
    (void)ctx;assert(n&&sec<128&&n<=128-sec);
    if(++writes==failwrite)return 0;
    memcpy(disk+sec*512,data,n*512);return 1;
}
static int flush(void *ctx){(void)ctx;return ++flushes!=failflush;}
static void load(const char *path){
    FILE *f=fopen(path,"rb");assert(f&&fread(disk,1,sizeof disk,f)==sizeof disk);fclose(f);
}
static void baseline(void){memcpy(disk,before,sizeof disk);writes=flushes=failwrite=failflush=failread=0;}
int main(int argc,char **argv){
    assert(argc==3);load(argv[1]);
    struct log_ops ops={rd,wr,flush};struct log_info i;
    struct app_catalog c={0},d={0};
    uint8_t payload[APP_CATALOG_MAX],second[APP_CATALOG_MAX],corrupt[APP_CATALOG_MAX];
    static const uint8_t card[]="NINJAAPP1\nCARD\nCard Test\nHello world.\n";
    assert(appstore_read(&ops,NULL,&i,readback)&&!i.sequence&&!i.length);
    assert(!logstore_read(&ops,NULL,&i,readback));
    assert(!logstore_save(&ops,NULL,card,sizeof(card),0,&i)&&!writes);
    assert(app_install(&c,card,sizeof(card)-1)==0);
    assert(app_install_demo(&c)==1);
    assert(app_increment(&c,1)&&app_increment(&c,1));
    assert(app_remove(&c,0)); /* hole must be preserved */
    unsigned n=app_catalog_encode(&c,payload);
    assert(n&&app_catalog_decode(&d,payload,n));
    assert(d.entries[0].kind==APP_EMPTY&&d.entries[1].kind==APP_COUNTER&&d.entries[1].count==2);
    for(unsigned j=0;j<n;j++){
        assert(!app_catalog_decode(&d,payload,j));
        assert(d.entries[0].kind==APP_EMPTY&&d.entries[1].count==2);
    }
    memcpy(corrupt,payload,n);corrupt[15]=99;
    assert(!app_catalog_decode(&d,corrupt,n)&&d.entries[1].count==2);
    memcpy(corrupt,payload,n);corrupt[16]=255;corrupt[17]=255;corrupt[18]=255;
    assert(!app_catalog_decode(&d,corrupt,n));
    assert(appstore_save(&ops,NULL,payload,n,&i)&&i.sequence==1);
    memcpy(before,disk,sizeof disk);
    assert(app_install(&c,card,sizeof(card)-1)==0&&app_increment(&c,1));
    unsigned m=app_catalog_encode(&c,second);assert(m>n);
    baseline();assert(appstore_save(&ops,NULL,second,m,&i)&&i.sequence==2);
    assert(appstore_read(&ops,NULL,&i,readback)&&i.sequence==2&&i.length==m);
    assert(app_catalog_decode(&d,readback,i.length)&&d.entries[0].kind==APP_CARD&&d.entries[1].count==3);
    unsigned wc=writes,fc=flushes;
    for(unsigned fail=1;fail<=wc;fail++){
        baseline();failwrite=fail;assert(!appstore_save(&ops,NULL,second,m,&i));
        assert(!memcmp(disk+32768,before+32768,32768));
        assert(appstore_read(&ops,NULL,&i,readback)&&i.sequence==1&&i.length==n&&!memcmp(payload,readback,n));
    }
    for(unsigned fail=1;fail<=fc;fail++){
        baseline();failflush=fail;assert(!appstore_save(&ops,NULL,second,m,&i));
        assert(!memcmp(disk+32768,before+32768,32768));
        assert(appstore_read(&ops,NULL,&i,readback)&&(i.sequence==1||i.sequence==2));
    }
    baseline();failread=1;assert(!appstore_save(&ops,NULL,second,m,&i)&&!writes);
    baseline();assert(appstore_save(&ops,NULL,second,m,&i));disk[512]^=1;
    assert(appstore_read(&ops,NULL,&i,readback)&&i.sequence==1);
    load(argv[2]);writes=0;
    assert(!appstore_read(&ops,NULL,&i,readback));
    assert(!appstore_save(&ops,NULL,second,m,&i)&&!writes);
    /* Duplicate titles and trailing bytes are rejected transactionally. */
    assert(app_catalog_encode(&c,second)==m);
    c.entries[2]=c.entries[0];assert(!app_catalog_encode(&c,corrupt));
    second[m]=0;assert(!app_catalog_decode(&d,second,m+1)&&d.entries[1].count==3);
    printf("PASS: catalog round-trip, holes, counters, malformed payloads, distinct file magic, %u interrupted writes and %u interrupted flushes\n",wc,fc);
}
