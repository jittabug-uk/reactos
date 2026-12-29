#include "bcm57785-reset.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct model {
    uint32_t mmio[0x7030/4],sram[0xc00/4];
    unsigned writes,delays,restores,grant_reads,fw_reads;
    int owned,reset,restored,no_grant,no_fw,fail_restore,drop_write;
};
static struct model m;
static uint32_t *reg(struct model *p,enum bcm_space s,unsigned r){
    assert(!(r&3));
    if(s==BCM_MMIO){assert(r<sizeof(p->mmio));return &p->mmio[r/4];}
    assert(s==BCM_SRAM&&r<sizeof(p->sram));return &p->sram[r/4];
}
static int safe(void *x){struct model *p=x;return p->owned&&(!p->reset||p->restored);}
static int prepared(void *x){return safe(x);}
static int rd(void *x,enum bcm_space s,unsigned r,uint32_t *v){
    struct model *p=x;assert(safe(p));
    if(s==BCM_MMIO&&r==0x7020&&*reg(p,s,r)==2&&++p->grant_reads>=3&&!p->no_grant)*reg(p,s,r)=0x2200;
    if(s==BCM_SRAM&&r==0xb50&&p->restored&&++p->fw_reads>=3&&!p->no_fw)*reg(p,s,r)=~0x4b657654u;
    *v=*reg(p,s,r);return 1;
}
static int wr(void *x,enum bcm_space s,unsigned r,uint32_t v){
    struct model *p=x;assert(safe(p));p->writes++;
    if(p->drop_write==(int)p->writes)return 1;
    if(s==BCM_MMIO&&r==0x6804&&v==0x20000083){
        assert(p->mmio[0x6804/4]==0x20000000&&p->mmio[0x7020/4]&0x200);
        assert(p->sram[0xb50/4]==0x4b657654);
        p->reset=1;
    }
    *reg(p,s,r)=v;return 1;
}
static void delay(void *x,unsigned us){struct model *p=x;p->delays+=us;}
static int restore(void *x){
    struct model *p=x;assert(p->reset&&p->delays>=100000);p->restores++;
    if(p->fail_restore)return 0;
    p->restored=1;return 1;
}
static const struct bcm_reset_io io={&m,rd,wr,delay,prepared,restore,safe};
static struct bcm_reset h;
static void init(void){memset(&m,0,sizeof(m));memset(&h,0,sizeof(h));m.owned=1;m.mmio[0x6894/4]=7;}
int main(void){
    uint32_t chip=0;
    assert(bcm57785_chip_id(0xf0010000,0x57785000,&chip)&&chip==0x57785000);
    assert(bcm57785_chip_id(0xf0000000,0x57785100,&chip)&&chip==0x57785100);
    assert(!bcm57785_chip_id(0x10000000,0x57785100,&chip));
    assert(!bcm57785_chip_id(0xf0000000,0x57780000,&chip));
    init();assert(bcm57785_reset(&h,&io,0x57785000)&&h.state==BCM_RESET_READY);
    assert(m.writes==7&&m.restores==1&&m.delays==110060&&m.mmio[0x4000/4]==2&&m.mmio[0x6800/4]==0x34);
    assert(!bcm57785_reset(&h,&io,0x57785000)&&m.writes==7);
    init();assert(bcm57785_reset(&h,&io,0x57785100)&&m.delays==100060);
    init();m.owned=0;assert(!bcm57785_reset(&h,&io,0x57785000)&&!m.writes);
    init();assert(!bcm57785_reset(&h,&io,0x57780000)&&!m.writes);
    init();m.no_grant=1;assert(!bcm57785_reset(&h,&io,0x57785000)&&m.writes==1&&m.delays==160000&&!m.reset);
    assert(h.state==BCM_RESET_FAULT&&!bcm57785_reset(&h,&io,0x57785000));
    init();m.drop_write=3;assert(!bcm57785_reset(&h,&io,0x57785000)&&m.writes==3&&!m.reset);
    init();m.fail_restore=1;assert(!bcm57785_reset(&h,&io,0x57785000)&&m.writes==5&&m.reset);
    init();m.no_fw=1;assert(!bcm57785_reset(&h,&io,0x57785000)&&h.state==BCM_RESET_FAULT&&m.writes==7);
    puts("PASS: BCM57785 revision decode, NVRAM arbitration, reset/PCI restoration ordering, firmware handshake, timeout and quarantine (register model)");
}
