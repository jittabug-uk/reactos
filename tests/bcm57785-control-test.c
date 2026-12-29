#include "bcm57785-control.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct fixture {
    uint32_t mode, cmd, a,b, mi,tx;
    uint16_t phy[32];
    unsigned busy, writes, transactions, delays, status_reads, reset_reads;
    int stuck, stuck_after_submit, miss, refuse_mode, bad_read, latch_low, drop_last, auto_reset, reset_stuck;
    unsigned link_after,phy_writes;
};
static int read_mock(void *v,unsigned reg,uint32_t *out){
    struct fixture *f=v;
    if(f->bad_read)return 0;
    switch(reg){
    case BCM_MI_MODE:*out=f->mode;break;
    case BCM_MI_COMM:
        if(f->stuck||f->busy){if(f->busy)f->busy--;*out=f->cmd|BCM_MI_BUSY;}
        else *out=f->cmd&~BCM_MI_BUSY;
        break;
    case 0x410:*out=f->a;break;
    case 0x414:*out=f->b;break;
    case 0x450:*out=f->mi;break;
    case 0x460:*out=f->tx;break;
    default:return 0;
    }
    return 1;
}
static int write_mock(void *v,unsigned reg,uint32_t val){
    struct fixture *f=v;f->writes++;
    if(reg==BCM_MI_MODE){if(!f->refuse_mode)f->mode=val;return 1;}
    assert(reg==BCM_MI_COMM&&!(f->mode&BCM_MI_POLL)&&!f->busy&&!f->stuck);
    assert(((val>>21)&31)==1);
    unsigned r=(val>>16)&31;
    f->transactions++;f->busy=2;if(f->stuck_after_submit)f->stuck=1;
    if((val&0x0c000000u)==0x04000000u){
        f->phy_writes++;f->phy[r]=(uint16_t)val;f->cmd=val;
    }else{
        assert((val&0x0c000000u)==0x08000000u);
        if(r==0&&f->auto_reset&&(f->phy[0]&0x8000u)&&!f->reset_stuck&&++f->reset_reads==2)f->phy[0]=0x1140u;
        uint16_t data=f->phy[r];
        if(r==1){
            f->status_reads++;
            if(f->link_after&&f->status_reads>=f->link_after){f->phy[1]|=0x24;data=f->phy[1];}
            if((f->latch_low&&f->status_reads==1)||(f->drop_last&&f->status_reads==3))data&=~4u;
        }
        f->cmd=(val&0xffff0000u)|data|(f->miss?BCM_MI_FAILED:0);
    }
    return 1;
}
static void delay_mock(void *v,unsigned us){
    struct fixture *f=v;assert(us==10||us==80||us==1000||us==10000||us==100000);f->delays++;
}
static struct bcm_control make_control(struct fixture *f){
    return (struct bcm_control){f,read_mock,write_mock,delay_mock,0};
}
static void setup(struct fixture *f){
    memset(f,0,sizeof(*f));f->mode=0xc0010;f->phy[2]=0x0362;f->phy[3]=0x5d10;
    f->phy[0]=0x1000;f->phy[1]=0x012c;f->phy[4]=0x01e1;f->phy[5]=0x41e1;
    f->phy[9]=0x300;f->phy[10]=0xc00;
}
struct window_fixture {uint32_t selected;unsigned writes;int fail_data,fail_restore,alias_data,selector_drift;};
static int window_read(void *arg,unsigned reg,uint32_t *value){
    struct window_fixture *f=arg;
    if(reg==0x7c){*value=f->selected;return 1;}
    assert(reg==0x84);
    if(f->fail_data)return 0;
    *value=f->alias_data?0xf002ff04u:(f->selected==0xb54?0x4b657654u:0x10u);
    if(f->selector_drift)f->selected=0;
    return 1;
}
static int window_write(void *arg,unsigned reg,uint32_t value){
    struct window_fixture *f=arg;
    assert(reg==0x7c&&(value==0||value==0xb54||value==0xb58));
    f->writes++;
    if(!value&&f->fail_restore)return 0;
    f->selected=value;return 1;
}
/* Physical build 49 supplied PCI state and ASIC ID. Other words model
 * safe or intentionally unsafe conditions; no physical state is inferred. */
static void ownership_build49_tests(void){
    struct bcm_own_sample s={.state=0xf002ff04u,.asic=0x57785100u,
        .signature=0x4b657654u,.config=0x10};
    struct bcm_own_detail d;
    assert(bcm_own_check(&s,0,0,&d));
    assert(bcm_own_check(&s,0,1,&d));
    assert(bcm_own_check(&s,1,1,&d));
    for(unsigned i=0;i<3;i++){
        s.asic=(uint32_t[]){0,0x57785000u,0x57787100u}[i];
        assert(!bcm_own_check(&s,0,0,&d)&&d.reason==BCM_OWN_APE&&d.reg==0x70);
    }
    s.asic=0x57785100u;
    s.state|=0x10000u;assert(!bcm_own_check(&s,0,0,&d)&&d.reason==BCM_OWN_APE);
    s.state=0xf006ff04u;assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_APE);
    s.state=UINT32_MAX;assert(!bcm_own_check(&s,0,0,&d)&&d.reason==BCM_OWN_APE);
    s.state=0xf002ff04u;s.config=0x200000;
    assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_CONFIG);
    s.config=0x80;assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_CONFIG);
    s.config=UINT32_MAX;assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_CONFIG);
    s.config=0x10;s.signature=0;
    assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_SRAM);
    s.signature=0x4b657654u;
    for(unsigned i=0;i<3;i++){
        s.mac=(uint32_t[]){0x08000000u,0x10000000u,0x00100000u}[i];
        assert(!bcm_own_check(&s,0,0,&d)&&d.reason==BCM_OWN_MAC);
    }
    s.mac=0;s.read_dma=2;
    assert(!bcm_own_check(&s,0,0,&d)&&d.reason==BCM_OWN_READ_DMA);
    s.read_dma=0;s.write_dma=2;
    assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_WRITE_DMA);
    s.write_dma=0;s.coal=2;
    assert(!bcm_own_check(&s,0,0,&d)&&d.reason==BCM_OWN_COAL);
    s.coal=0;s.pci_window=0xb54;
    assert(!bcm_own_check(&s,0,0,&d)&&d.reason==BCM_OWN_WINDOW);
    s.pci_window=0;s.rx=2;
    assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_RX);
}
/* Build 50 reports the exact PCI-state value for the bootcode signature.
 * The fixture models the broken MMIO alias and the separate PCI config
 * path; only a real signature and management-free config authorize PHY. */
static void ownership_build50_tests(void){
    struct window_fixture mmio={.alias_data=1},pci={0};
    struct bcm_control old={&mmio,window_read,window_write,0,0};
    struct bcm_control corrected={&pci,window_read,window_write,0,0};
    struct bcm_own_sample sample={.state=0xf002ff04u,.asic=0x57785100u};
    struct bcm_own_detail d;
    assert(bcm_sram_config_read(&old,0xb54,&sample.signature));
    assert(sample.signature==0xf002ff04u&&mmio.selected==0&&mmio.writes==2);
    assert(!bcm_own_check(&sample,0,1,&d)&&d.reason==BCM_OWN_SRAM&&
           d.reg==0xb54&&d.value==0xf002ff04u);
    assert(bcm_sram_config_read(&corrected,0xb54,&sample.signature));
    assert(bcm_sram_config_read(&corrected,0xb58,&sample.config));
    assert(sample.signature==0x4b657654u&&sample.config==0x10u&&
           pci.selected==0&&pci.writes==4);
    assert(bcm_own_check(&sample,0,1,&d));
    sample.config=0x200000u;
    assert(!bcm_own_check(&sample,0,1,&d)&&d.reason==BCM_OWN_CONFIG);
    sample.config=0x10u;sample.write_dma=2;
    assert(!bcm_own_check(&sample,0,1,&d)&&d.reason==BCM_OWN_WRITE_DMA);
    /* A bad PCI data word is not rescued by treating the alias as valid. */
    pci.alias_data=1;
    assert(bcm_sram_config_read(&corrected,0xb54,&sample.signature));
    assert(sample.signature==0xf002ff04u);
    assert(!bcm_own_check(&sample,0,1,&d)&&d.reason==BCM_OWN_WRITE_DMA);
    sample.write_dma=0;
    assert(!bcm_own_check(&sample,0,1,&d)&&d.reason==BCM_OWN_SRAM);
    pci.alias_data=0;pci.selector_drift=1;uint32_t word=0x12345678u;
    assert(!bcm_sram_config_read(&corrected,0xb54,&word)&&corrected.fault&&
           pci.selected==0&&word==0x12345678u);
    unsigned writes=pci.writes;
    assert(!bcm_sram_config_read(&corrected,0xb58,&word)&&pci.writes==writes);
}
/* Exercise the production mechanism-1 cycle itself, not just an SRAM
 * callback returning a known-good word. Fixture BDF 02:00.0 and the
 * observed PCI-state alias; initial host control is modeled. */
struct cfg_fixture {
    uint32_t cf8,host,selector,state,reg_selector,owned_word;
    unsigned data_writes,selector_writes,reg_writes;
    int bad_address,drift,ignore_host,force_alias,ignore_reg;
};
static uint32_t cfg_in(void *arg,uint16_t port){
    struct cfg_fixture *f=arg;
    if(port==0xcf8)return f->cf8;
    assert(port==0xcfc);
    assert((f->cf8&0xffffff00u)==0x80020000u);
    switch(f->cf8&0xfcu){
    case 0x68:return f->host;
    case 0x70:return f->state;
    case 0x78:return f->reg_selector;
    case 0x7c:return f->selector;
    case 0x84:
        if(f->drift)f->cf8=0x80020070;
        if(f->selector==0xb50u||(f->selector>=0x100u&&f->selector<0x120u)||
           (f->selector>=0x200u&&f->selector<0x240u))return f->force_alias?f->state:f->owned_word;
        return (f->host&0x8a)!=0x8a||f->reg_selector||f->force_alias?f->state:
            (f->selector==0xb54?0x4b657654u:0x10u);
    default:assert(0);return UINT32_MAX;
    }
}
static void cfg_out(void *arg,uint16_t port,uint32_t v){
    struct cfg_fixture *f=arg;
    if(port==0xcf8){
        f->cf8=(f->bad_address&&v==0x80020084u)?0x80020070u:v;
        return;
    }
    assert(port==0xcfc);
    f->data_writes++;
    switch(f->cf8&0xfcu){
    case 0x68:if(!f->ignore_host)f->host=v;break;
    case 0x78:assert((f->host&0x8a)==0x8a&&v==0);f->reg_writes++;if(!f->ignore_reg)f->reg_selector=v;break;
    case 0x7c:f->selector=v;f->selector_writes++;break;
    case 0x84:assert(f->selector==0xb50u||(f->selector>=0x100u&&f->selector<0x120u)||
           (f->selector>=0x200u&&f->selector<0x240u));f->owned_word=v;break;
    default:assert(0);
    }
}
static void ownership_build52_tests(void){
    struct cfg_fixture f={.cf8=0x80000000u,.host=0xf0000000u,.state=0xf002ff04u};
    struct bcm_cfg_ports p={&f,cfg_in,cfg_out};
    uint32_t v,plan;
    assert(bcm_cfg_cycle(&p,0x8002007c,1,0,0xb54,&v));
    assert(bcm_cfg_cycle(&p,0x80020084,0,0,0,&v)&&v==0xf002ff04u);
    assert(bcm_cfg_cycle(&p,0x8002007c,1,0xb54,0,&v));
    assert(bcm_host_access_plan(f.host,&plan)&&plan==0xf000008au);
    assert(!bcm_host_access_plan(UINT32_MAX,&v));
    assert(!bcm_host_access_plan(0x44,&v));
    assert(bcm_host_access_plan(0xf0000011u,&v)&&v==0xf000009au);
    unsigned n=f.data_writes;
    assert(!bcm_cfg_cycle(&p,0x80020084,1,0,0,&v)&&f.data_writes==n);
    assert(!bcm_cfg_cycle(&p,0x80020070,1,0,0,&v)&&f.data_writes==n);
    assert(!bcm_cfg_cycle(&p,0x80020068,1,f.host,plan|0x10,&v)&&f.data_writes==n);
    f.ignore_host=1;
    assert(!bcm_cfg_cycle(&p,0x80020068,1,f.host,plan,&v));
    f.ignore_host=0;
    assert(bcm_cfg_cycle(&p,0x80020068,1,f.host,plan,&v)&&v==plan);
    assert(bcm_cfg_cycle(&p,0x8002007c,1,0,0xb54,&v));
    assert(bcm_cfg_cycle(&p,0x80020084,0,0,0,&v)&&v==0x4b657654u);
    f.bad_address=1;assert(!bcm_cfg_cycle(&p,0x80020084,0,0,0,&v));
    assert(f.cf8==0x80000000u);
    f.bad_address=0;f.drift=1;
    assert(!bcm_cfg_cycle(&p,0x80020084,0,0,0,&v)&&f.cf8==0x80000000u);
    f.drift=0;f.force_alias=1;
    assert(bcm_cfg_cycle(&p,0x80020084,0,0,0,&v)&&v==0xf002ff04u);
    assert(bcm_cfg_cycle(&p,0x8002007c,1,0xb54,0,&v)&&f.selector==0);
    assert(f.selector_writes==4);
}
/* Physical build 53 provided these initial register values, not the
 * subsequent behavior. Exercise the actual config transaction helper
 * with a model that needs both host initialization and selector clear. */
static void ownership_build54_tests(void){
    struct cfg_fixture f={.cf8=0x80000000u,.host=0xf1000000u,
        .state=0xf002ff04u,.reg_selector=0x50u};
    struct bcm_cfg_ports p={&f,cfg_in,cfg_out};
    uint32_t v,plan;
    assert(bcm_cfg_cycle(&p,0x80020068,0,0,0,&v)&&v==0xf1000000u);
    assert(bcm_host_access_plan(v,&plan)&&plan==0xf100008au);
    assert(bcm_cfg_cycle(&p,0x80020078,0,0,0,&v)&&v==0x50u);
    assert(bcm_reg_selector_known(v,0x50u)&&bcm_reg_selector_known(v,0));
    assert(bcm_reg_selector_known(0,0));
    assert(!bcm_reg_selector_known(0,0x50u));
    assert(!bcm_reg_selector_known(0x50u,UINT32_MAX));
    assert(!bcm_reg_selector_known(0x54u,0x54u));
    assert(bcm_host_state_same(0xf002ff04u,0xf002ff06u));
    assert(!bcm_host_state_same(0xf002ff04u,0xf006ff04u));
    assert(!bcm_host_state_same(UINT32_MAX,UINT32_MAX));
    assert(bcm_cfg_cycle(&p,0x80020068,1,0xf1000000u,plan,&v)&&v==plan);
    assert(bcm_cfg_cycle(&p,0x8002007c,1,0,0xb54,&v));
    assert(bcm_cfg_cycle(&p,0x80020084,0,0,0,&v)&&v==0xf002ff04u);
    assert(bcm_cfg_cycle(&p,0x8002007c,1,0xb54,0,&v));
    unsigned n=f.data_writes;
    assert(!bcm_cfg_cycle(&p,0x80020078,1,0x54,0,&v)&&f.data_writes==n);
    assert(!bcm_cfg_cycle(&p,0x80020078,1,0x50,0x54,&v)&&f.data_writes==n);
    assert(!bcm_cfg_cycle(&p,0x80020080,1,0,0,&v)&&f.data_writes==n);
    f.reg_selector=0x54;
    assert(!bcm_cfg_cycle(&p,0x80020078,1,0x50,0,&v)&&f.data_writes==n);
    f.reg_selector=0x50;f.ignore_reg=1;
    assert(!bcm_cfg_cycle(&p,0x80020078,1,0x50,0,&v)&&v==0x50);
    f.ignore_reg=0;
    assert(bcm_cfg_cycle(&p,0x80020078,1,0x50,0,&v)&&v==0&&f.reg_selector==0);
    assert(f.reg_writes==2&&f.cf8==0x80000000u);
    assert(bcm_cfg_cycle(&p,0x8002007c,1,0,0xb54,&v));
    assert(bcm_cfg_cycle(&p,0x80020084,0,0,0,&v)&&v==0x4b657654u);
    assert(bcm_cfg_cycle(&p,0x8002007c,1,0xb54,0,&v));
    /* A model that still aliases state must not be accepted as bootcode. */
    struct bcm_own_sample own={.state=0xf002ff04u,.asic=0x57785100u,
        .signature=0xf002ff04u,.config=0x10u};
    struct bcm_own_detail detail;
    assert(!bcm_own_check(&own,0,1,&detail)&&detail.reason==BCM_OWN_SRAM);
    own.signature=0x4b657654u;own.read_dma=2;
    assert(!bcm_own_check(&own,0,1,&detail)&&detail.reason==BCM_OWN_READ_DMA);
}
static void ownership_tests(void){
    struct bcm_own_sample s={.signature=0x4b657654u,.config=0x10};
    struct bcm_own_detail d;
    assert(bcm_own_check(&s,1,1,&d)&&!d.reason);
    s.config=0; /* unspecified PHY media is not fiber */
    assert(bcm_own_check(&s,1,1,&d));
    s.config=0x20;assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_CONFIG);
    s.config=0x80;assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_CONFIG);
    s.config=0x200000;assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_CONFIG);
    s.config=UINT32_MAX;assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_CONFIG);
    s.config=0x10;s.signature=0;
    assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_SRAM&&d.reg==0xb54);
    s.signature=0x4b657654;s.state=0x10000;
    assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_APE);
    s.state=0;s.pci_window=0xb54;
    assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_WINDOW);
    s.pci_window=0;s.mmio_window=0xb58;
    assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_WINDOW);
    s.mmio_window=0;s.mac=0x200000;
    assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_MAC);
    s.mac=0x100000;assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_MAC);
    s.mac=0x40000;s.rx=2;s.tx=2;
    assert(bcm_own_check(&s,0,1,&d)); /* quiesce only after PCI isolation */
    assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_RX);
    s.rx=0;assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_TX);
    s.tx=0;assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_MAC);
    s.mac=0;s.coal=2;assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_COAL);
    s.coal=0;s.read_dma=2;assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_READ_DMA);
    s.read_dma=0;s.write_dma=UINT32_MAX;
    assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_WRITE_DMA);
    s.write_dma=0;s.rx=1;assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_RX);
    s.rx=0;s.tx=1;assert(!bcm_own_check(&s,0,1,&d)&&d.reason==BCM_OWN_TX);
    struct window_fixture f={0};
    struct bcm_control c={&f,window_read,window_write,0,0};
    uint32_t word=0;
    assert(bcm_sram_config_read(&c,0xb54,&word)&&word==0x4b657654&&f.selected==0&&f.writes==2);
    assert(bcm_sram_config_read(&c,0xb58,&word)&&word==0x10&&f.selected==0&&f.writes==4);
    assert(!bcm_sram_config_read(&c,0xb50,&word)&&f.writes==4);
    f.selected=0x100;assert(!bcm_sram_config_read(&c,0xb54,&word)&&f.writes==4);
    f.selected=0;f.fail_data=1;
    assert(!bcm_sram_config_read(&c,0xb54,&word)&&c.fault&&f.selected==0&&f.writes==6);
    c.fault=0;f.fail_data=0;f.fail_restore=1;
    assert(!bcm_sram_config_read(&c,0xb54,&word)&&c.fault&&f.selected==0xb54&&f.writes==8);
}
/* Build 54: actual reported refusal 0x1003 occurs only in the
 * alternate word-order check; 0x10030000 is inferred from that code.
 * Test the inference and the strict canonical guard independently. */
static void test_build54_access_ambiguity(void){
    struct bcm_own_sample s={.asic=0x57785100u,.state=0xf002ff04u,
        .read_dma=0x10030000u,.signature=0x4b657654u};
    struct bcm_own_detail d;
    const uint32_t host=0xf1000000u;
    assert(bcm_own_check(&s,0,0,&d));
    assert(bcm_pre_access_check(&s,host,0x50,0x50,&d)==2);
    assert(bcm_pre_access_check(&s,host,0x50,0,&d)==2);
    s.state|=2u;assert(bcm_pre_access_check(&s,host,0x50,0,&d)==2);
    s.state^=2u;
    assert(!bcm_pre_access_check(&s,host,0,0,&d)&&d.reason==BCM_OWN_READ_DMA);
    assert(!bcm_pre_access_check(&s,host,0x54,0x54,&d));
    assert(!bcm_pre_access_check(&s,host,0x50,0x54,&d));
    assert(!bcm_pre_access_check(&s,0xf0000000u,0x50,0,&d));
    s.asic=0x57785000u;s.state=0xf000ff04u;
    assert(!bcm_pre_access_check(&s,host,0x50,0,&d));
    s.asic=0x57785100u;s.state=0xf002ff04u;
    s.write_dma=0x20000;assert(!bcm_pre_access_check(&s,host,0x50,0,&d)&&d.reason==BCM_OWN_WRITE_DMA);
    s.write_dma=2;assert(!bcm_pre_access_check(&s,host,0x50,0,&d)&&d.reason==BCM_OWN_WRITE_DMA);
    s.write_dma=0;s.coal=0x10000;assert(!bcm_pre_access_check(&s,host,0x50,0,&d)&&d.reason==BCM_OWN_COAL);
    s.coal=0;s.mac=0x10;assert(!bcm_pre_access_check(&s,host,0x50,0,&d)&&d.reason==BCM_OWN_MAC);
    s.mac=0;s.pci_window=0xb54;assert(!bcm_pre_access_check(&s,host,0x50,0,&d)&&d.reason==BCM_OWN_WINDOW);
    s.pci_window=0;s.state|=0x10000;assert(!bcm_pre_access_check(&s,host,0x50,0,&d)&&d.reason==BCM_OWN_APE);
    s.state=0xf002ff04u;s.read_dma=0x1003;
    assert(!bcm_pre_access_check(&s,host,0x50,0,&d)&&d.reason==BCM_OWN_READ_DMA);
    assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_READ_DMA);
    s.read_dma=0x1002;assert(!bcm_own_check(&s,1,1,&d));
    s.read_dma=0x1001;assert(!bcm_own_check(&s,1,1,&d));
    s.read_dma=UINT32_MAX;assert(!bcm_own_check(&s,1,1,&d));
    s.read_dma=0x10030000;assert(bcm_own_check(&s,1,1,&d));
    s.config=0x80;assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_CONFIG);
    s.config=0;s.signature=0xf002ff04;assert(!bcm_own_check(&s,1,1,&d)&&d.reason==BCM_OWN_SRAM);
}
static void test_owned_sram(void){
    struct cfg_fixture f={.cf8=0x80000000u,.host=0xf100008a,.state=0xf002ff04u,.owned_word=~0x4b657654u};
    struct bcm_cfg_ports p={&f,cfg_in,cfg_out};
    uint32_t v=0;
    assert(bcm_owned_sram_cycle(&p,0x80020000u,0xb50,0,&v)&&v==~0x4b657654u&&!f.selector&&f.cf8==0x80000000u);
    v=0x4b657654u;assert(bcm_owned_sram_cycle(&p,0x80020000u,0xb50,1,&v)&&f.owned_word==v&&!f.selector);
    v=0x200000u;assert(bcm_owned_sram_cycle(&p,0x80020000u,0x104,1,&v)&&f.owned_word==v);
    unsigned writes=f.data_writes;
    assert(!bcm_owned_sram_cycle(&p,0x80020000u,0xb54,1,&v)&&f.data_writes==writes);
    assert(!bcm_owned_sram_cycle(&p,0x80020000u,0xb50,1,&v)&&f.data_writes==writes);
    f.selector=0x50;assert(!bcm_owned_sram_cycle(&p,0x80020000u,0x104,1,&v)&&f.data_writes==writes&&f.selector==0x50);
    f.selector=0;f.bad_address=1;assert(!bcm_owned_sram_cycle(&p,0x80020000u,0x104,1,&v)&&!f.selector&&f.cf8==0x80000000u);
}
int main(void){
    test_owned_sram();
    test_build54_access_ambiguity();
    ownership_tests();
    ownership_build49_tests();
    ownership_build50_tests();
    ownership_build52_tests();
    ownership_build54_tests();
    struct fixture f;setup(&f);struct bcm_control c=make_control(&f);
    uint16_t n=0;assert(bcm_phy_read(&c,2,&n)&&n==0x362&&f.mode==0xc0010&&f.transactions==1);
    assert(bcm_phy_write(&c,4,0x101)&&f.phy[4]==0x101&&f.mode==0xc0010);
    assert(!bcm_phy_read(&c,32,&n)&&f.transactions==2);
    f.miss=1;n=0x1234;assert(!bcm_phy_read(&c,2,&n)&&n==0x1234&&!c.fault&&f.mode==0xc0010);
    setup(&f);c=make_control(&f);f.stuck=1;
    assert(!bcm_phy_read(&c,2,&n)&&c.fault&&f.transactions==0&&!(f.mode&BCM_MI_POLL));
    unsigned writes=f.writes;assert(!bcm_phy_read(&c,2,&n)&&f.writes==writes&&f.delays<=201);
    setup(&f);c=make_control(&f);f.stuck_after_submit=1;
    assert(!bcm_phy_read(&c,2,&n)&&c.fault&&f.transactions==1&&!(f.mode&BCM_MI_POLL));
    writes=f.writes;assert(!bcm_phy_write(&c,0,0x1000)&&f.writes==writes);
    setup(&f);c=make_control(&f);f.refuse_mode=1;
    assert(!bcm_phy_read(&c,2,&n)&&c.fault&&!f.transactions);
    setup(&f);c=make_control(&f);f.bad_read=1;
    assert(!bcm_phy_read(&c,2,&n)&&c.fault&&!f.writes);
    struct bcm_phy_link link;
    setup(&f);c=make_control(&f);f.latch_low=1;
    assert(bcm_phy_link_read(&c,&link)&&link.link_up&&link.resolved&&link.mbps==1000&&link.full_duplex);
    setup(&f);c=make_control(&f);f.phy[9]=0;assert(bcm_phy_link_read(&c,&link)&&link.mbps==100&&link.full_duplex);
    setup(&f);c=make_control(&f);f.phy[9]=0;f.phy[4]=0x21;
    assert(bcm_phy_link_read(&c,&link)&&link.mbps==10&&!link.full_duplex);
    setup(&f);c=make_control(&f);f.phy[1]&=~0x20;assert(bcm_phy_link_read(&c,&link)&&link.link_up&&!link.resolved);
    setup(&f);c=make_control(&f);f.phy[5]&=~0x4000;assert(bcm_phy_link_read(&c,&link)&&!link.resolved);
    setup(&f);c=make_control(&f);f.drop_last=1;assert(bcm_phy_link_read(&c,&link)&&!link.link_up&&!link.resolved);
    setup(&f);c=make_control(&f);f.phy[0]=0x2100;assert(bcm_phy_link_read(&c,&link)&&link.mbps==100&&link.full_duplex);
    setup(&f);c=make_control(&f);f.phy[0]=0x0800;assert(bcm_phy_link_read(&c,&link)&&!link.link_up);
    setup(&f);c=make_control(&f);f.phy[2]=0xffff;assert(!bcm_phy_link_read(&c,&link));
    setup(&f);c=make_control(&f);f.a=0x0012;f.b=0x3456789a;f.mi=2;f.tx=8;
    struct bcm_probe p={0};assert(bcm_probe_read(&c,&p)&&p.mac_valid&&p.mac[0]==0&&p.mac[5]==0x9a&&!f.writes&&p.tx_status==8);
    f.a=0x0112;assert(bcm_probe_read(&c,&p)&&!p.mac_valid);
    f.a=f.b=0;assert(bcm_probe_read(&c,&p)&&!p.mac_valid);
    uint64_t base=0;
    assert(bcm_probe_decode(2,0xf0000004,0,&base)&&base==0xf0000000);
    assert(bcm_probe_decode(2,0xf0000000,0,&base));
    assert(!bcm_probe_decode(0,0xf0000000,0,&base));
    assert(!bcm_probe_decode(2,0xf0000004,1,&base));
    assert(!bcm_probe_decode(2,0xf0001000,0,&base));
    assert(!bcm_probe_decode(2,0xf0000001,0,&base));
    /* Acer Aspire 5750, BCM57785 B0: actual prefetchable 64-bit
     * BAR0/BAR1 and BAR2/BAR3 observed on physical build #47. */
    assert(bcm_probe_decode(0x00100006u,0xc430000cu,0,&base)&&base==0xc4300000u);
    assert(bcm_probe_decode(0x00100006u,0xc440000cu,0,&base)&&base==0xc4400000u);
    assert(bcm_probe_decode(2,0xc4300008u,0xffffffffu,&base)&&base==0xc4300000u);
    assert(bcm_probe_decode(2,0xffff000cu,0,&base)&&base==0xffff0000u);
    assert(bcm_probe_decode(2,0x8000000cu,0,&base)&&base==0x80000000u);
    base=0x12345678u;
    assert(!bcm_probe_decode(2,0xc430000cu,1,&base)&&base==0x12345678u);
    assert(!bcm_probe_decode(2,0xc430000cu,UINT32_MAX,&base)&&base==0x12345678u);
    assert(!bcm_probe_decode(2,0xc430100cu,0,&base));
    assert(!bcm_probe_decode(2,0xffff100cu,0,&base));
    assert(!bcm_probe_decode(2,0x7fff000cu,0,&base));
    assert(!bcm_probe_decode(2,0xc430000au,0,&base));
    assert(!bcm_probe_decode(2,0xc430000eu,0,&base));
    assert(!bcm_probe_decode(2,0xc430000du,0,&base));
    assert(!bcm_probe_decode(4,0xc430000cu,0,&base));
    assert(!bcm_probe_decode(UINT32_MAX,0xc430000cu,0,&base));
    assert(!bcm_probe_decode(2,UINT32_MAX,0,&base));
    assert(!bcm_probe_decode(2,0xc430000cu,0,NULL));
    /* Exact copper PHY, reset self-clear, advertised capabilities and link. */
    struct bcm_link_result lr;
    setup(&f);c=make_control(&f);f.phy[3]=0x5e41;f.phy[0]=0x0800;
    f.phy[1]=0x790c|0x20;f.phy[15]=0x2000;f.auto_reset=1;
    assert(bcm_phy_start(&c,&lr)&&lr.stage==BCM_LINK_UP&&lr.link.mbps==1000);
    assert(lr.initial_bmcr==0x0800&&f.mode==0x8000&&f.phy[0]==0x1200&&
           f.phy[4]==0x1e1&&f.phy[9]==0x200&&f.phy[0x18]==2);
    setup(&f);c=make_control(&f);
    assert(!bcm_phy_start(&c,&lr)&&lr.stage==BCM_LINK_PHY_ID&&f.transactions==2);
    setup(&f);c=make_control(&f);f.phy[3]=0x5e41;f.auto_reset=1;f.reset_stuck=1;
    assert(!bcm_phy_start(&c,&lr)&&lr.stage==BCM_LINK_RESET&&f.phy[4]==0x1e1);
    setup(&f);c=make_control(&f);f.phy[3]=0x5e41;f.auto_reset=1;
    f.phy[1]=0x7908;f.phy[15]=0x2000;
    assert(bcm_phy_start(&c,&lr)&&lr.stage==BCM_LINK_DOWN&&!lr.link.link_up);
    /* Build 56 physical fixture: PHY initialized, no carrier. A subsequent
       continuation resolves link without writing a single PHY register. */
    setup(&f);c=make_control(&f);f.phy[3]=0x5e41;f.auto_reset=1;
    f.phy[1]=0x7908;f.phy[15]=0x2000;
    assert(bcm_phy_start(&c,&lr)&&lr.stage==BCM_LINK_DOWN);
    unsigned phy_writes=f.phy_writes;f.link_after=f.status_reads+6;
    assert(bcm_phy_wait_link(&c,lr.raw_phy,20,&link)&&link.resolved&&link.mbps==1000);
    assert(f.phy_writes==phy_writes);
    f.phy[1]&=~0x24u;f.link_after=0;
    assert(bcm_phy_wait_link(&c,lr.raw_phy,2,&link)&&!link.resolved&&f.phy_writes==phy_writes);
    f.phy[3]=0x5e42;assert(!bcm_phy_wait_link(&c,lr.raw_phy,2,&link)&&f.phy_writes==phy_writes);
    puts("BCM57785 CONTROL: MDIO, link resolution, timeout quarantine, passive BAR, MAC, ownership and SRAM-window checks passed");
    return 0;
}



