#include "bcm57785-reset.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct model {
    uint32_t mmio[0x7030/4],sram[0xc00/4];
    unsigned writes,delays,restores,grant_reads,fw_reads;
    uint32_t arm_extra,arm_clear;
    int arm_unreadable,arm_io_fail;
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
    *v=*reg(p,s,r);
    if(s==BCM_MMIO&&r==0x6804&&!p->reset){
        if(p->arm_io_fail)return 0;
        if(p->arm_unreadable)*v=UINT32_MAX;
        else *v=(*v|p->arm_extra)&~p->arm_clear;
    }
    return 1;
}
static int wr(void *x,enum bcm_space s,unsigned r,uint32_t v){
    struct model *p=x;assert(safe(p));p->writes++;
    if(p->drop_write==(int)p->writes)return 1;
    if(s==BCM_MMIO&&r==0x6804&&v==0x20000083){
        assert(p->mmio[0x6804/4]==0x20000000&&p->mmio[0x7020/4]&0x200);
        assert((v&0x00080000u)==0); /* never replay unknown readback bits */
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
    /* Exact physical Acer build 57 B0 fixture: requested bit 29 sticks
     * while bit 19 reads one. Only the host model's readback changes. */
    init();m.arm_extra=0x00080000u;
    assert(bcm57785_reset(&h,&io,0x57785100u)&&h.state==BCM_RESET_READY);
    assert(h.phase==BCM_RESET_COMPLETE&&m.writes==7&&m.reset&&m.restores==1);
    assert(m.mmio[0x6804/4]==0x20000083u);
    /* Arm gate remains strict for the controls actually documented. */
    init();m.arm_extra=0x00080000u;m.arm_clear=0x20000000u;
    assert(!bcm57785_reset(&h,&io,0x57785100u)&&h.phase==BCM_RESET_ARM&&!m.reset&&!m.restores&&m.writes==4);
    const uint32_t invalid[]={1u,2u,0x00200000u,0x04000000u};
    for(unsigned k=0;k<sizeof(invalid)/sizeof(invalid[0]);k++){
        init();m.arm_extra=0x00080000u|invalid[k];
        assert(!bcm57785_reset(&h,&io,0x57785100u)&&h.phase==BCM_RESET_ARM&&!m.reset&&!m.restores&&m.writes==4);
    }
    init();m.arm_unreadable=1;
    assert(!bcm57785_reset(&h,&io,0x57785100u)&&h.phase==BCM_RESET_ARM&&!m.reset);
    init();m.arm_io_fail=1;
    assert(!bcm57785_reset(&h,&io,0x57785100u)&&h.phase==BCM_RESET_ARM&&!m.reset);
    init();m.drop_write=4;
    assert(!bcm57785_reset(&h,&io,0x57785100u)&&h.phase==BCM_RESET_ARM&&!m.reset);
    init();m.arm_extra=0x00080000u;m.fail_restore=1;
    assert(!bcm57785_reset(&h,&io,0x57785100u)&&h.phase==BCM_RESET_RESTORE&&m.reset);
    init();m.arm_extra=0x00080000u;m.no_fw=1;
    assert(!bcm57785_reset(&h,&io,0x57785100u)&&h.phase==BCM_RESET_HANDSHAKE&&h.state==BCM_RESET_FAULT);
    puts("PASS: BCM57785 revision decode, NVRAM arbitration, reset/PCI restoration ordering, firmware handshake, timeout and quarantine (register model)");
}

