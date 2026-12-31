#include "pci.h"
#include "bcm57785-control.h"
#include "bcm57785-reset.h"
#include "bcm57785-hw.h"
#include "ar9287-eeprom.h"
#include "ar9287-scan.h"
#include "ar9287-tx.h"
#include "memory.h"
#include "devices.h"
#include <stddef.h>
#define MAX_DEVICES 256
static struct pci_device devices[MAX_DEVICES];
static unsigned count,total;
static uint32_t inl(uint16_t port){
    uint32_t v;__asm__ volatile("inl %1,%0":"=a"(v):"Nd"(port));return v;
}
static void outl(uint16_t port,uint32_t v){
    __asm__ volatile("outl %0,%1"::"a"(v),"Nd"(port));
}
/* PCI mechanism 1. Only the address selector gets written, never PCI data. */
static uint32_t config(uint8_t b,uint8_t s,uint8_t f,uint8_t off){
    uint32_t old=inl(0xcf8);
    outl(0xcf8,0x80000000u|((uint32_t)b<<16)|((uint32_t)s<<11)|((uint32_t)f<<8)|(off&0xfc));
    uint32_t result=inl(0xcfc);
    outl(0xcf8,old);
    return result;
}
void pci_scan(void){
    count=total=0;
    for(unsigned b=0;b<256;b++)for(unsigned s=0;s<32;s++){
        unsigned functions=1;
        for(unsigned f=0;f<functions;f++){
            uint32_t id=config(b,s,f,0),vendor=id&0xffff;
            if(vendor==0xffff||vendor==0)continue;
            uint32_t h=config(b,s,f,0x0c);uint8_t header=(uint8_t)(h>>16);
            if(!f&&(header&0x80))functions=8;
            total++;
            if(count==MAX_DEVICES)continue;
            uint32_t c=config(b,s,f,8);
            devices[count++]=(struct pci_device){
                .vendor=vendor,.device_id=id>>16,.command=config(b,s,f,4)&0xffff,
                .bus=b,.slot=s,.function=f,.class_code=c>>24,.subclass=c>>16,
                .interface=c>>8,.header=header&0x7f,
                .bar0=(header&0x7f)==0?config(b,s,f,0x10):0,
                .bar5=(header&0x7f)==0?config(b,s,f,0x24):0
            };
        }
    }
}
unsigned pci_total(void){return total;}
unsigned pci_count(void){return count;}
const struct pci_device *pci_get(unsigned index){return index<count?&devices[index]:NULL;}

static const struct pci_device *ehci(unsigned index){
    const struct pci_device *d=pci_get(index);
    return d&&d->class_code==12&&d->subclass==3&&d->interface==0x20&&!d->header?d:NULL;
}
uint32_t pci_usb_read(unsigned index,unsigned off){
    const struct pci_device *d=ehci(index);
    return d&&off<256?config(d->bus,d->slot,d->function,(uint8_t)off):UINT32_MAX;
}
static void select_config(const struct pci_device *d,unsigned off){
    outl(0xcf8,0x80000000u|((uint32_t)d->bus<<16)|((uint32_t)d->slot<<11)|((uint32_t)d->function<<8)|(off&0xfc));
}
int pci_usb_write(unsigned index,unsigned off,uint32_t v){
    const struct pci_device *d=ehci(index);
    if(!d||off<0x40||off>0xfc||(off&3))return 0;
    uint32_t old=inl(0xcf8);select_config(d,off);outl(0xcfc,v);outl(0xcf8,old);return 1;
}
int pci_usb_enable_master(unsigned index){
    const struct pci_device *d=ehci(index);
    if(!d)return 0;
    uint32_t old=inl(0xcf8);select_config(d,4);
    uint16_t cmd=(uint16_t)inl(0xcfc);
    if(!(cmd&2)){outl(0xcf8,old);return 0;}
    /* 16-bit command write, never replay PCI status W1C flags. */
    cmd|=4;
    __asm__ volatile("outw %0,%1"::"a"(cmd),"Nd"((uint16_t)0xcfc));
    outl(0xcf8,old);
    return (pci_usb_read(index,4)&6)==6;
}

/* Only the explicit virtual Ethernet diagnostic may change this command.
 * Keep IRQ disabled (device IMR also masked), preserve unrelated command
 * bits, and never write adjacent PCI status W1C flags. */
int pci_rtl8139_master(unsigned index,int enable){
    const struct pci_device *d=pci_get(index);
    if(!d||d->vendor!=0x10ec||d->device_id!=0x8139||d->class_code!=2||
       d->subclass!=0||d->header||config(d->bus,d->slot,d->function,0)!=0x813910ecu||
       config(d->bus,d->slot,d->function,0x10)!=d->bar0)return 0;
    uint32_t old=inl(0xcf8);select_config(d,4);
    uint16_t cmd=(uint16_t)inl(0xcfc);
    if(cmd==UINT16_MAX){outl(0xcf8,old);return 0;}
    cmd=(uint16_t)((cmd&~4u)|1u|0x400u|(enable?4u:0u));
    __asm__ volatile("outw %0,%1"::"a"(cmd),"Nd"((uint16_t)0xcfc));
    uint16_t observed=(uint16_t)inl(0xcfc);
    outl(0xcf8,old);
    return observed!=UINT16_MAX&&(observed&0x405u)==(cmd&0x405u);
}

/* Explicit BCMINFO only. Read existing PCI configuration and the passive
 * MAC registers. Do not enable memory decoding, bus mastering or MDIO. */
static int bcm_passive_reg(void *ctx,unsigned reg,uint32_t *value){
    if((reg&3)||reg>=4096)return 0;
    *value=*(volatile uint32_t *)((uintptr_t)ctx+reg);
    return 1;
}
/* Passive probes may only inspect an already decoded D0 BAR. */
static int passive_d0(unsigned b,unsigned s,unsigned f,uint32_t cmd){
        if(cmd&(1u<<20)){
            unsigned cap=config(b,s,f,0x34)&255u,steps=0;
            while(cap){
                if(cap<0x40||cap>0xfc||(cap&3)||++steps>48)return 0;
                uint32_t value=config(b,s,f,cap);
                if(value==UINT32_MAX)return 0;
                if((value&255u)==1u){
                    if(cap>0xf8||(config(b,s,f,cap+4)&3u))return 0;
                }
                cap=(value>>8)&255u;
            }
        }
    return 1;
}
int bcm_pci_probe(struct bcm_probe *out){
    if(!out)return 0;
    *out=(struct bcm_probe){0};
    for(unsigned i=0;i<count;i++){
        const struct pci_device *d=&devices[i];
        if(d->vendor!=0x14e4||d->device_id!=0x16b5||d->class_code!=2||
           d->subclass||d->header)continue;
        unsigned b=d->bus,s=d->slot,f=d->function;
        uint32_t id=config(b,s,f,0),cmd=config(b,s,f,4),cls=config(b,s,f,8);
        uint32_t bar0=config(b,s,f,0x10),bar1=config(b,s,f,0x14);
        struct bcm_probe *p=out;
        p->pci_command=cmd;p->pci_class=cls;p->revision=(uint8_t)cls;
        p->bar0=bar0;p->bar1=bar1;
        p->bar2=config(b,s,f,0x18);p->bar3=config(b,s,f,0x1c);
        p->subsystem=config(b,s,f,0x2c);p->asic_raw=config(b,s,f,0xfc);
        p->asic_known=bcm57785_chip_id(config(b,s,f,0x68),p->asic_raw,&p->asic_id);
        if(id!=0x16b514e4u||cls>>16!=0x0200u||bar0!=d->bar0||cmd==UINT32_MAX){
            p->status=BCM_CONFIG_CHANGED;return 0;
        }
        if(!(cmd&2u)){p->status=BCM_DECODE_OFF;return 0;}
        if(!bcm_probe_decode(cmd,bar0,bar1,&p->bar)){p->status=BCM_BAR_INVALID;return 0;}
        if(!passive_d0(b,s,f,cmd)){p->status=BCM_NOT_D0;return 0;}
        volatile uint8_t *mmio=vm_mmio_map(p->bar,4096);
        if(!mmio){p->status=BCM_MAP_REFUSED;return 0;}
        struct bcm_control c={.ctx=(void *)(uintptr_t)mmio,.read=bcm_passive_reg};
        int ok=bcm_probe_read(&c,p);
        vm_mmio_unmap();
        p->status=ok?BCM_PROBE_OK:BCM_REG_REFUSED;
        return ok;
    }
    return 0;
}

/* Explicit diagnostic. Only AR_SREV is read, not the EEPROM aperture or
 * RF registers. The BAR is not resized or enabled. Map just its ID page. */
int ar9287_pci_probe(struct ar9287_probe *out){
    if(!out)return 0;
    for(unsigned i=0;i<count;i++){
        const struct pci_device *d=&devices[i];
        if(d->vendor!=0x168c||d->device_id!=0x002e||d->class_code!=2||
           d->subclass!=0x80||d->header)continue;
        unsigned b=d->bus,s=d->slot,f=d->function;
        uint32_t id=config(b,s,f,0),cmd=config(b,s,f,4),cls=config(b,s,f,8);
        uint32_t bar=config(b,s,f,0x10),hi=config(b,s,f,0x14);
        if(id!=0x002e168cu||cls>>16!=0x0280u||bar!=d->bar0||
           cmd==UINT32_MAX||!(cmd&2u)||bar==UINT32_MAX||
           ((bar&15u)!=0&&(bar&15u)!=4u)||((bar&4u)&&hi)||
           !passive_d0(b,s,f,cmd))return 0;
        uint64_t base=bar&~15u;
        if(base<0x80000000u||(base&0xffffu)||base>0xffff0000u)return 0;
        volatile uint8_t *page=vm_mmio_map(base+0x4000,4096);
        if(!page)return 0;
        uint32_t srev=*(volatile uint32_t *)(page+0x20);
        vm_mmio_unmap();
        if(srev==UINT32_MAX)return 0;
        struct ar9287_probe p={.bar=base,.srev=srev,.subsystem=config(b,s,f,0x2c)};
        p.known=ar9287_revision(srev,&p.revision);
        *out=p;return 1;
    }
    return 0;
}

/* EEPROM reads can initiate a device transaction even with a read-only
 * mapping. Only the explicit WIFIROM command may do this, once per boot.
 * For the unbound exact device, isolate DMA and interrupts before a
 * controlled RTC/MAC reset if asleep. Never enable DMA or start RX/TX. */
struct wifi_rom_context {
    const struct pci_device *d;
    volatile uint8_t *mmio;
    uint32_t cmd,bar,hi,srev;
    uint64_t start;
    int failed,write_attempted;
    enum ar9287_gate gate;
};
static uint32_t wifi_reg(struct wifi_rom_context *c,unsigned off){
    return *(volatile uint32_t *)(c->mmio+off);
}
static enum ar9287_gate wifi_pci_valid(void *arg){
    struct wifi_rom_context *c=arg;
    const struct pci_device *d=c->d;
    unsigned b=d->bus,s=d->slot,f=d->function;
    if(c->failed||timer_ticks()-c->start>=2500)return AR_GATE_TIMEOUT;
    uint32_t cmd=config(b,s,f,4);
    if(cmd==UINT32_MAX||config(b,s,f,0)!=0x002e168cu||config(b,s,f,8)>>16!=0x0280u||
       (config(b,s,f,0x0c)&0x007f0000u)||
       config(b,s,f,0x10)!=c->bar||config(b,s,f,0x14)!=c->hi||
       (cmd&0xffffu)!=(c->cmd&0xffffu)||
       !passive_d0(b,s,f,cmd)){
        return AR_GATE_PCI;
    }
    return wifi_reg(c,0x4020)==c->srev?AR_GATE_OK:AR_GATE_PCI;
}
static enum ar9287_gate wifi_idle(void *arg){
    struct wifi_rom_context *c=arg;
    enum ar9287_gate g=wifi_pci_valid(c);
    if(g!=AR_GATE_OK)return g;
    uint32_t rtc=wifi_reg(c,0x7044);
    if(rtc==UINT32_MAX||(rtc&15u)!=2u)return AR_GATE_ASLEEP;
    return ar9287_idle_gate(c->cmd,rtc,wifi_reg(c,0x0008),wifi_reg(c,0x0024),
                          wifi_reg(c,0x0840),wifi_reg(c,0x981c));
}
/* Don't touch gated MAC registers when the RTC is asleep. Only a recognized
 * inactive RTC state permits isolation; PCIe transactions must still drain. */
static enum ar9287_gate wifi_handoff_idle(void *arg){
    struct wifi_rom_context *c=arg;
    enum ar9287_gate g=wifi_pci_valid(c);
    if(g!=AR_GATE_OK)return g;
    uint32_t rtc=wifi_reg(c,0x7044);
    if(!ar9287_rtc_known(rtc))return AR_GATE_WAKE_UNKNOWN;
    return (rtc&15u)==2u?wifi_idle(c):AR_GATE_OK;
}
static int wifi_read_command(void *arg,uint16_t *cmd){
    struct wifi_rom_context *c=arg;
    const struct pci_device *d=c->d;
    uint32_t v=config(d->bus,d->slot,d->function,4);
    if(!cmd||v==UINT32_MAX)return 0;
    *cmd=(uint16_t)v;
    return 1;
}
/* PCI Express endpoint Device Status: Transactions Pending (bit 5).
 * Walk the complete capability list, rejecting invalid/cyclic lists
 * and duplicate/malformed PCIe capabilities. No config data writes. */
static int endpoint_failure(struct bcm_own_detail *detail,enum bcm_own_reason reason,
                            unsigned reg,uint32_t value,int code){
    if(detail)*detail=(struct bcm_own_detail){reason,reg,value};
    return code;
}
static int pci_endpoint_pending_detail(const struct pci_device *d,struct bcm_own_detail *detail){
    unsigned b=d->bus,s=d->slot,f=d->function;
    uint32_t cmd=config(b,s,f,4),head=config(b,s,f,0x34);
    if(cmd==UINT32_MAX||!(cmd&(1u<<20)))
        return endpoint_failure(detail,BCM_OWN_PCIE,4,cmd,-1);
    if(head==UINT32_MAX)return endpoint_failure(detail,BCM_OWN_PCIE,0x34,head,-1);
    unsigned cap=head&255u,pcie=0;
    uint64_t seen=0;
    while(cap){
        if(cap<0x40||cap>0xfc||(cap&3u))
            return endpoint_failure(detail,BCM_OWN_PCIE,0x34,cap,-1);
        uint64_t bit=UINT64_C(1)<<((cap-0x40)/4);
        if(seen&bit)return endpoint_failure(detail,BCM_OWN_PCIE,0x34,cap,-1);
        seen|=bit;
        uint32_t v=config(b,s,f,cap);
        if(v==UINT32_MAX)return endpoint_failure(detail,BCM_OWN_PCIE,cap,v,-1);
        /* Reject enabled message-signalled interrupts before isolation. */
        if(((v&255u)==5u&&(v&(1u<<16)))||
           ((v&255u)==0x11u&&(v&(1u<<31))))
            return endpoint_failure(detail,BCM_OWN_MSI,cap,v,-1);
        if((v&255u)==0x10u){
            /* Capabilities version 1/2; endpoint or legacy endpoint. */
            unsigned version=(v>>16)&15u,type=(v>>20)&15u;
            if(pcie||cap>0xf4||!version||version>2||type>1)
                return endpoint_failure(detail,BCM_OWN_PCIE,cap,v,-1);
            pcie=cap;
        }
        cap=(v>>8)&255u;
    }
    if(!pcie)return endpoint_failure(detail,BCM_OWN_PCIE,0x34,head,-1);
    uint32_t status=config(b,s,f,pcie+8);
    if(status==UINT32_MAX||(status>>16)==UINT16_MAX)
        return endpoint_failure(detail,BCM_OWN_PCIE,pcie+8,status,-1);
    if(status&(1u<<21))return endpoint_failure(detail,BCM_OWN_PENDING,pcie+8,status,1);
    return 0;
}
static int pci_endpoint_pending(const struct pci_device *d){
    return pci_endpoint_pending_detail(d,0);
}
static int wifi_pending(void *arg){
    struct wifi_rom_context *c=arg;
    return pci_endpoint_pending(c->d);
}
static int wifi_clear_master(void *arg,uint16_t expected){
    struct wifi_rom_context *c=arg;
    const struct pci_device *d=c->d;
    if(!(expected&4u)||wifi_handoff_idle(c)!=AR_GATE_OK||wifi_pending(c)!=0)return 0;
    /* Only the proven idle AR9287. Never replay PCI status W1C bits.
     * Compare command again while holding the config selector. */
    uint32_t old=inl(0xcf8);select_config(d,4);
    uint16_t cmd=(uint16_t)inl(0xcfc);
    if(cmd!=expected){outl(0xcf8,old);return 0;}
    uint16_t next=(uint16_t)(cmd&~4u);
    c->write_attempted=1;
    __asm__ volatile("outw %0,%1"::"a"(next),"Nd"((uint16_t)0xcfc));
    uint16_t observed=(uint16_t)inl(0xcfc);
    outl(0xcf8,old);
    if(observed!=next)return 0;
    c->cmd=(c->cmd&0xffff0000u)|next;
    return 1;
}
static int wifi_mask_intx(struct wifi_rom_context *c){
    const struct pci_device *d=c->d;
    uint32_t rtc=wifi_reg(c,0x7044);
    if(wifi_pci_valid(c)!=AR_GATE_OK||(c->cmd&4u)||wifi_pending(c)!=0||
       !ar9287_rtc_known(rtc)||(rtc&15u)==2u)return 0;
    uint32_t old=inl(0xcf8);select_config(d,4);
    uint16_t cmd=(uint16_t)inl(0xcfc);
    if(cmd!=(uint16_t)c->cmd){outl(0xcf8,old);return 0;}
    uint16_t next=(uint16_t)(cmd|0x400u);
    c->write_attempted=1;
    __asm__ volatile("outw %0,%1"::"a"(next),"Nd"((uint16_t)0xcfc));
    uint16_t observed=(uint16_t)inl(0xcfc);
    outl(0xcf8,old);
    if(observed!=next)return 0;
    c->cmd=(c->cmd&0xffff0000u)|next;
    return 1;
}
static int wifi_wake_safe(void *arg){
    struct wifi_rom_context *c=arg;
    return wifi_pci_valid(c)==AR_GATE_OK&&(c->cmd&0x404u)==0x400u&&
           wifi_pending(c)==0;
}
static int wifi_wake_read(void *arg,unsigned off,uint32_t *v){
    struct wifi_rom_context *c=arg;
    if(!v||(off!=0x4020&&off!=0x4028&&off!=0x7044&&off!=0x7000))return 0;
    *v=wifi_reg(c,off);return 1;
}
static int wifi_wake_write(void *arg,unsigned off,uint32_t v){
    struct wifi_rom_context *c=arg;
    if(!((off==0x704c&&v==3)||
         ((off==0x4000||off==0x7040||off==0x7000)&&v<=1)||
         (off==0x7014&&v==0x142c)||(off==0x7048&&v==2)))return 0;
    *(volatile uint32_t *)(c->mmio+off)=v;
    __asm__ volatile("":::"memory");
    return wifi_reg(c,0x4020)==c->srev;
}
static int wifi_rom_safe(void *arg){
    struct wifi_rom_context *c=arg;
    c->gate=wifi_idle(c);
    if(c->gate==AR_GATE_OK&&(c->cmd&4u))c->gate=AR_GATE_MASTER;
    return c->gate==AR_GATE_OK;
}
static int wifi_rom_read(void *arg,unsigned reg,uint32_t *value){
    struct wifi_rom_context *c=arg;
    if(!value||(reg&3u)||(reg!=0x4020u&&reg!=0x407cu&&
        (reg<0x2000u||reg>0x2000u+4u*(128u+AR9287_ROM_WORDS-1u))))return 0;
    *value=wifi_reg(c,reg);return 1;
}
static int wifi_wait(void *arg){
    struct wifi_rom_context *c=arg;
    /* PIT runs at 100 Hz. Two tick edges guarantee at least 10 ms,
     * longer than the requested 10 us; finite spin if timer fails. */
    uint64_t t=timer_ticks();
    for(unsigned n=0;n<10000000u;n++){
        if(timer_ticks()-t>=2)return 1;
        __asm__ volatile("pause");
    }
    c->failed=1;return 0;
}
static void wifi_rom_delay(void *arg,unsigned us){
    struct wifi_rom_context *c=arg;
    if(us!=10||!wifi_wait(arg))c->failed=1;
}
/* Only after validated EEPROM and the existing exclusive idle handoff.
 * No GPIO configuration writes; the input may legitimately be unknown. */
static int wifi_radio_safe(void *arg){
    struct wifi_rom_context *c=arg;
    return !(c->cmd&4u)&&wifi_idle(c)==AR_GATE_OK&&wifi_pending(c)==0;
}
static int wifi_radio_read(void *arg,unsigned reg,uint32_t *v){
    struct wifi_rom_context *c=arg;
    if(!v||(reg!=0x4048u&&reg!=0x404cu))return 0;
    *v=wifi_reg(c,reg);return 1;
}
static const struct pci_device *wifi_radio_device;
static uint32_t wifi_radio_bar,wifi_radio_hi;
enum ar9287_radio_state ar9287_pci_radio_refresh(const struct ar9287_rom *rom,
    struct ar9287_radio_status *out){
    if(!out)return AR_RADIO_UNKNOWN;
    *out=(struct ar9287_radio_status){0};
    const struct pci_device *d=wifi_radio_device;
    if(!d||!rom||!rom->valid||rom->fault||rom->revision!=2)return AR_RADIO_UNKNOWN;
    unsigned b=d->bus,s=d->slot,f=d->function;
    uint32_t cmd=config(b,s,f,4),bar=config(b,s,f,0x10),hi=config(b,s,f,0x14);
    if(cmd==UINT32_MAX||(cmd&6u)!=2u||bar!=wifi_radio_bar||hi!=wifi_radio_hi||
       config(b,s,f,0)!=0x002e168cu||config(b,s,f,0x2c)!=0xe034105bu||
       !passive_d0(b,s,f,cmd)||pci_endpoint_pending(d)!=0)return AR_RADIO_UNKNOWN;
    volatile uint8_t *mmio=vm_mmio_map(bar&~15u,0xa000);
    if(!mmio)return AR_RADIO_UNKNOWN;
    struct wifi_rom_context c={.d=d,.mmio=mmio,.cmd=cmd,.bar=bar,.hi=hi,
        .srev=0x001812ff,.start=timer_ticks(),.gate=AR_GATE_OK};
    struct ar9287_radio_io radio={&c,wifi_radio_safe,wifi_radio_read,wifi_wait};
    if(wifi_radio_safe(&c))ar9287_radio_sample(rom,&radio,out);
    vm_mmio_unmap();
    return out->state;
}
enum ar9287_gate ar9287_pci_rom(struct ar9287_rom *rom){
    static int attempted;
    struct ar9287_probe p;
    if(!rom||attempted)return AR_GATE_REBOOT;
    if(!ar9287_pci_probe(&p)||!p.known)return AR_GATE_PCI;
    for(unsigned i=0;i<count;i++){
        const struct pci_device *d=&devices[i];
        if(d->vendor!=0x168c||d->device_id!=0x002e||d->class_code!=2||
           d->subclass!=0x80||d->header)continue;
        unsigned b=d->bus,s=d->slot,f=d->function;
        uint32_t cmd=config(b,s,f,4),bar=config(b,s,f,0x10),hi=config(b,s,f,0x14);
        if(cmd==UINT32_MAX||!(cmd&2u)||bar!=d->bar0||(bar&~15u)!=p.bar||
           ((bar&4u)&&hi)||!passive_d0(b,s,f,cmd))return AR_GATE_PCI;
        volatile uint8_t *mmio=vm_mmio_map_ar9287(p.bar);
        if(!mmio)return AR_GATE_MAP;
        struct wifi_rom_context c={.d=d,.mmio=mmio,.cmd=cmd,.bar=bar,.hi=hi,
            .srev=p.srev,.start=timer_ticks(),.gate=AR_GATE_OK};
        rom->rtc_initial=wifi_reg(&c,0x7044);rom->rtc_sampled=1;
        struct ar9287_handoff_io handoff={&c,wifi_handoff_idle,wifi_read_command,
            wifi_clear_master,wifi_pending,wifi_wait};
        c.gate=ar9287_dma_handoff(&handoff,&rom->master_disabled);
        if(c.write_attempted)attempted=1;
        if(c.gate==AR_GATE_OK){
            uint32_t rtc=wifi_reg(&c,0x7044);
            if(!ar9287_rtc_known(rtc))c.gate=AR_GATE_WAKE_UNKNOWN;
            else if((rtc&15u)!=2u){
                if(!wifi_mask_intx(&c))c.gate=AR_GATE_WAKE_IRQ;
                else{
                    attempted=1;
                    struct ar9287_wake_io wake={&c,wifi_wake_safe,wifi_wake_read,
                        wifi_wake_write,wifi_wait};
                    if(ar9287_power_on(&wake,&rom->wake_stage))rom->awakened=1;
                    else c.gate=AR_GATE_WAKE_FAILED;
                }
                if(c.write_attempted)attempted=1;
            }
        }
        if(c.gate==AR_GATE_OK&&wifi_rom_safe(&c)){
            uint32_t status=wifi_reg(&c,0x407c);
            if(status==UINT32_MAX||(status&0xf0000u))c.gate=AR_GATE_ROM_BUSY;
            else{
                attempted=1;
                struct ar9287_rom_io io={&c,wifi_rom_read,wifi_rom_delay,wifi_rom_safe};
                if(!ar9287_read_rom(rom,&io,0x002e168cu)&&c.gate==AR_GATE_OK)
                    c.gate=AR_GATE_ROM_INVALID;
            }
        }
        if(c.gate==AR_GATE_OK&&rom->valid){
            struct ar9287_radio_io radio={&c,wifi_radio_safe,wifi_radio_read,wifi_wait};
            ar9287_radio_sample(rom,&radio,&rom->radio);
            if(count==total&&rom->revision==2&&p.srev==0x001812ff&&
               config(b,s,f,0x2c)==0xe034105bu){
                wifi_radio_device=d;wifi_radio_bar=bar;wifi_radio_hi=hi;
            }
        }
        vm_mmio_unmap();
        return c.gate;
    }
    return AR_GATE_PCI;
}

/* The physically identified Acer AR9287 (subsystem e034:105b) alone.
 * Revalidate live PCI state rather than repeating enumeration/EEPROM.
 * The existing temporary mapping permits writes only to RTC/AHB pages.
 * No PHY/INI/RF or DMA activity is authorized here. */
static int wifi_prepare_idle(void *arg){
    struct wifi_rom_context *c=arg;
    return wifi_idle(c)==AR_GATE_OK&&!(c->cmd&4u)&&wifi_pending(c)==0;
}
static int wifi_prepare_read(void *arg,unsigned off,uint32_t *v){
    struct wifi_rom_context *c=arg;
    if(!v)return 0;
    switch(off){
    case 0x4000:case 0x4020:case 0x4028:case 0x7000:case 0x7014:
    case 0x7044:case 0x7048:case 0x704c:break;
    default:return 0;
    }
    *v=wifi_reg(c,off);return 1;
}
static int wifi_prepare_isolate(void *arg){
    struct wifi_rom_context *c=arg;
    const struct pci_device *d=c->d;
    uint32_t v=config(d->bus,d->slot,d->function,4);
    /* Independent PCI check, no MMIO even if mapping/ownership failed. */
    return v!=UINT32_MAX&&(v&0x404u)==0x400u&&
        config(d->bus,d->slot,d->function,0)==0x002e168cu&&
        wifi_pending(c)==0;
}
static int wifi_prepare_mask(struct wifi_rom_context *c){
    if(!wifi_prepare_idle(c))return 0;
    if(c->cmd&0x400u)return 1;
    const struct pci_device *d=c->d;
    uint32_t old=inl(0xcf8);select_config(d,4);
    uint16_t cmd=(uint16_t)inl(0xcfc);
    if(cmd!=(uint16_t)c->cmd){outl(0xcf8,old);return 0;}
    uint16_t next=(uint16_t)(cmd|0x400u);
    __asm__ volatile("outw %0,%1"::"a"(next),"Nd"((uint16_t)0xcfc));
    uint16_t observed=(uint16_t)inl(0xcfc);outl(0xcf8,old);
    if(observed!=next)return 0;
    c->cmd=(c->cmd&0xffff0000u)|next;
    return wifi_prepare_idle(c);
}
/* Same-boot token: only successful physical reset may authorize INI. */
static const struct pci_device *wifi_reset_device;
static uint32_t wifi_reset_bar,wifi_reset_hi;
int ar9287_pci_reset_prepare(const struct ar9287_rom *rom,struct ar9287_reset_trace *t){
    static int attempted;
    if(!t)return 0;
    *t=(struct ar9287_reset_trace){.phase=AR_PREP_PCI,.quarantine=1};
    struct ar9287_board board;
    if(attempted||!rom||rom->revision!=2||!ar9287_board_decode(rom,&board)||count!=total)return 0;
    const struct pci_device *d=NULL;
    for(unsigned i=0;i<count;i++){
        const struct pci_device *p=&devices[i];
        if(p->vendor==0x168c&&p->device_id==0x002e&&p->class_code==2&&p->subclass==0x80&&!p->header){
            if(d)return 0;
            d=p;
        }
    }
    if(!d)return 0;
    unsigned b=d->bus,s=d->slot,f=d->function;
    uint32_t cmd=config(b,s,f,4),bar=config(b,s,f,0x10),hi=config(b,s,f,0x14);
    t->reg=0;t->observed=config(b,s,f,0);
    if(t->observed!=0x002e168cu)return 0;
    t->reg=0x2c;t->observed=config(b,s,f,0x2c);
    if(t->observed!=0xe034105bu)return 0;
    t->reg=4;t->observed=cmd;
    if(cmd==UINT32_MAX||(cmd&6u)!=2u||!passive_d0(b,s,f,cmd))return 0;
    if(pci_endpoint_pending(d)!=0)return 0;
    t->reg=0x10;t->observed=bar;
    if(bar!=d->bar0||((bar&15u)!=0&&(bar&15u)!=4u)||((bar&4u)&&hi))return 0;
    uint64_t base=bar&~15u;
    if(base<0x80000000u||(base&0xffffu)||base>0xffff0000u)return 0;
    volatile uint8_t *mmio=vm_mmio_map_ar9287(base);
    if(!mmio)return 0;
    struct wifi_rom_context c={.d=d,.mmio=mmio,.cmd=cmd,.bar=bar,.hi=hi,
        .srev=0x001812ff,.start=timer_ticks(),.gate=AR_GATE_OK};
    int ok=0;
    t->reg=0x4020;t->observed=wifi_reg(&c,0x4020);
    if(t->observed!=c.srev||!wifi_prepare_idle(&c))goto done;
    struct ar9287_radio_io rio={&c,wifi_radio_safe,wifi_radio_read,wifi_wait};
    struct ar9287_radio_status radio;
    t->phase=AR_PREP_RADIO;t->reg=0;t->observed=0;
    if(ar9287_radio_sample(rom,&rio,&radio)!=AR_RADIO_ON)goto done;
    t->phase=AR_PREP_PCI;t->reg=4;t->observed=cmd;
    attempted=1;
    if(!wifi_prepare_mask(&c))goto done;
    struct ar9287_reset_io io={&c,wifi_wake_safe,wifi_prepare_idle,
        wifi_prepare_read,wifi_wake_write,wifi_wait,wifi_prepare_isolate};
    ok=ar9287_reset_prepare(&io,t);
    if(ok&&ar9287_radio_sample(rom,&rio,&radio)!=AR_RADIO_ON){
        t->phase=AR_PREP_RADIO;t->quarantine=1;ok=0;
    }
done:
    if(ok){wifi_reset_device=d;wifi_reset_bar=bar;wifi_reset_hi=hi;}
    vm_mmio_unmap();
    return ok;
}

/* Physical inactive INI only: never activate PHY or set PCI BME. */
struct wifi_ini_context {
    struct wifi_rom_context c;
    struct ar9287_board board;
    unsigned pin,active_low;
};
static int wifi_ini_safe(void *arg){
    struct wifi_ini_context *x=arg;
    struct wifi_rom_context *c=&x->c;
    const struct pci_device *d=c->d;
    uint64_t base=c->bar&~15u;
    if(!vm_mmio_ar9287_ini_valid(base)||!wifi_wake_safe(c)||
       !wifi_prepare_idle(c)||config(d->bus,d->slot,d->function,0x2c)!=0xe034105bu||
       (wifi_reg(c,0x4028)&0x3000u)||(wifi_reg(c,0x7014)&0xffffu)!=0x142cu)return 0;
    uint32_t oe=wifi_reg(c,0x404c),v=wifi_reg(c,0x4048),after=wifi_reg(c,0x404c);
    return oe!=UINT32_MAX&&v!=UINT32_MAX&&after!=UINT32_MAX&&
        !((oe|after)&(3u<<(2*x->pin)))&&(((v>>(11+x->pin))&1u)^x->active_low);
}
static int wifi_ini_read(void *arg,unsigned r,uint32_t *v){
    struct wifi_ini_context *x=arg;
    if(!v||(r&3)||r>=0xe000)return 0;
    switch(r){
    case 0x4020:case 0x7044:case 0x7014:case 0x0008:case 0x0014:
    case 0x0024:case 0x0840:case 0x9c20:break;
    default:
        if(!(r>=0xa00&&r<=0xa24)&&!ar9287_ini_write_allowed(&x->board,r))return 0;
    }
    *v=wifi_reg(&x->c,r);return 1;
}
static int wifi_ini_write(void *arg,unsigned r,uint32_t v){
    struct wifi_ini_context *x=arg;
    if(!ar9287_ini_write_allowed(&x->board,r))return 0;
    /* Defense in depth for the safety-critical table overrides. */
    if((r==0x981c||r==0x000c||r==0x8240||r==0x832c||
        r==0x402c||r==0x4030||r==0x4034||r==0x403c||
        (r>=0x800&&r<=0x824))&&v)return 0;
    if(r==0x8048&&(v&0x027000ffu)!=0x0200003eu)return 0;
    if(r==0x9860&&(v&0x10003u))return 0;
    *(volatile uint32_t *)(x->c.mmio+r)=v;
    __asm__ volatile("":::"memory");
    return wifi_reg(&x->c,0x4020)==x->c.srev;
}
static int wifi_ini_flush(void *arg){
    struct wifi_ini_context *x=arg;
    __asm__ volatile("":::"memory");
    return wifi_reg(&x->c,0x4020)==x->c.srev;
}
static int wifi_ini_delay(void *arg,unsigned us){
    struct wifi_ini_context *x=arg;
    return (us==1||us==100)&&wifi_wait(&x->c);
}
static int wifi_ini_isolate(void *arg){
    struct wifi_ini_context *x=arg;return wifi_prepare_isolate(&x->c);
}
static const struct pci_device *wifi_ini_device;
int ar9287_pci_ini_prepare(const struct ar9287_rom *rom,struct ar9287_ini_trace *t){
    static int attempted;
    if(!t)return 0;
    *t=(struct ar9287_ini_trace){.phase=AR_INI_PREFLIGHT,.quarantine=1};
    struct wifi_ini_context x={0};
    const struct pci_device *d=wifi_reset_device;
    if(attempted||!d||!rom||rom->revision!=2||!ar9287_board_decode(rom,&x.board))return 0;
    unsigned b=d->bus,s=d->slot,f=d->function;
    uint32_t cmd=config(b,s,f,4),bar=config(b,s,f,0x10),hi=config(b,s,f,0x14);
    t->reg=4;t->observed=cmd;
    if(cmd==UINT32_MAX||(cmd&0x406u)!=0x402u||!passive_d0(b,s,f,cmd)||
       config(b,s,f,0)!=0x002e168cu||config(b,s,f,0x2c)!=0xe034105bu||
       bar!=wifi_reset_bar||hi!=wifi_reset_hi||pci_endpoint_pending(d)!=0)return 0;
    uint64_t base=bar&~15u;
    volatile uint8_t *mmio=vm_mmio_map_ar9287_ini(base);
    if(!mmio)return 0;
    x.c=(struct wifi_rom_context){.d=d,.mmio=mmio,.cmd=cmd,.bar=bar,.hi=hi,
        .srev=0x001812ff,.start=timer_ticks(),.gate=AR_GATE_OK};
    struct ar9287_radio_io rio={&x.c,wifi_radio_safe,wifi_radio_read,wifi_wait};
    struct ar9287_radio_status radio;
    int ok=0;
    attempted=1;
    t->reg=0x4048;t->observed=UINT32_MAX;
    if(ar9287_radio_sample(rom,&rio,&radio)!=AR_RADIO_ON)goto finished;
    x.pin=radio.pin;x.active_low=radio.active_low;
    struct ar9287_ini_io io={&x,wifi_ini_safe,wifi_ini_read,wifi_ini_write,
        wifi_ini_flush,wifi_ini_delay,wifi_ini_isolate};
    ok=ar9287_ini_prepare(rom,&io,t);
    if(ok&&ar9287_radio_sample(rom,&rio,&radio)!=AR_RADIO_ON){
        t->phase=AR_INI_VERIFY;t->reg=0x4048;t->quarantine=1;ok=0;
    }
finished:
    if(ok)wifi_ini_device=d;
    else t->isolated=wifi_ini_isolate(&x);
    vm_mmio_unmap();return ok;
}

/* Cold passive RF probe, not a scanner: only a caller with an
 * independently verified regulatory mask may enter. The PHY is halted
 * before returning success. There is no bus-master enable path. */
struct wifi_phy_context {
    struct wifi_ini_context ini;
    unsigned channel,authorized;
    uint32_t synth;
};
static int wifi_phy_safe(void *arg,unsigned ch){
    struct wifi_phy_context *x=arg;
    struct wifi_rom_context *c=&x->ini.c;
    const struct pci_device *d=c->d;
    if(ch!=x->channel||ch<1||ch>13||!(x->authorized&(1u<<(ch-1)))||
       d!=wifi_ini_device||!vm_mmio_ar9287_ini_valid(c->bar&~15u)||!wifi_wake_safe(c)||
       config(d->bus,d->slot,d->function,0x2c)!=0xe034105bu||
       (wifi_reg(c,0x7044)&15u)!=2u||(wifi_reg(c,0x4028)&0x3000u)||
       (wifi_reg(c,0x7014)&0xffffu)!=0x142cu)return 0;
    /* Fresh PCU, queue and IRQ checks even while PHY is active. */
    const unsigned zero_regs[]={0x000c,0x8240,0x402c,0x4030,0x4034,0x403c};
    for(unsigned i=0;i<sizeof(zero_regs)/sizeof(zero_regs[0]);i++)
        if(wifi_reg(c,zero_regs[i]))return 0;
    uint32_t cr=wifi_reg(c,0x0008),ier=wifi_reg(c,0x0024),
        diag=wifi_reg(c,0x8048),txe=wifi_reg(c,0x0840);
    if(cr==UINT32_MAX||ier==UINT32_MAX||diag==UINT32_MAX||txe==UINT32_MAX||
       (cr&4u)||(ier&1u)||(txe&0x3ffu)||(diag&0x027000ffu)!=0x0200003eu||
       (wifi_reg(c,0x832c)&7u)||(wifi_reg(c,0x8004)&0x30000u)||
       (wifi_reg(c,0x0014)&0x1fu))return 0;
    for(unsigned q=0;q<10;q++)
        if(wifi_reg(c,0x800+4*q)||(wifi_reg(c,0xa00+4*q)&3u))return 0;
    uint32_t oe=wifi_reg(c,0x404c),v=wifi_reg(c,0x4048),after=wifi_reg(c,0x404c);
    unsigned pin=x->ini.pin;
    return oe!=UINT32_MAX&&v!=UINT32_MAX&&after!=UINT32_MAX&&
        !((oe|after)&(3u<<(2*pin)))&&(((v>>(11+pin))&1u)^x->ini.active_low);
}
static int wifi_phy_prepared(void *arg,const struct ar9287_channel *ch){
    struct wifi_phy_context *x=arg;
    return ch&&ch->rx_mask==x->ini.board.rx_mask&&wifi_phy_safe(x,ch->channel)&&
        wifi_reg(&x->ini.c,0x981c)==0;
}
static int wifi_phy_write_reg(unsigned r){
    switch(r){
    case 0x981c:case 0x9814:case 0x99d0:case 0x9874:
    case 0xa1f4:case 0xa1f8:case 0xa1fc:case 0x9860:
    case 0x9920:case 0xa920:case 0x99f0:case 0xa22c:
    case 0x994c:case 0x99a0:case 0x99c0:
    case 0x9980:case 0x9984:case 0x9998:case 0x999c:
    case 0xa3b0:case 0xa3b4:case 0x99d4:case 0x99d8:
    case 0x9900:case 0x9904:case 0x9908:case 0x990c:
    case 0x9988:case 0x998c:case 0x9990:case 0x9994:
    case 0xa3a0:case 0xa3a4:case 0xa3a8:case 0xa3ac:
    case 0xa3b8:case 0xa3bc:case 0xa3c0:case 0xa3c4:return 1;
    default:return 0;
    }
}
static int wifi_phy_read(void *arg,unsigned r,uint32_t *v){
    struct wifi_phy_context *x=arg;
    if(!v||(r&3u)||r>=0xe000)return 0;
    switch(r){
    case 0x9864:case 0xa864:case 0x9914:
    case 0x9c10:case 0x9c14:case 0x9c18:
    case 0xac10:case 0xac14:case 0xac18:
    case 0x997c:case 0x9c20:break;
    default:
        if(!wifi_phy_write_reg(r))return wifi_ini_read(&x->ini,r,v);
    }
    *v=wifi_reg(&x->ini.c,r);return 1;
}
static int wifi_phy_write(void *arg,unsigned r,uint32_t v){
    struct wifi_phy_context *x=arg;
    if(!wifi_phy_write_reg(r)||(r==0x981c&&v>1))return 0;
    *(volatile uint32_t *)(x->ini.c.mmio+r)=v;
    __asm__ volatile("":::"memory");
    return wifi_reg(&x->ini.c,0x4020)==x->ini.c.srev;
}
static int wifi_phy_delay(void *arg,unsigned us){
    struct wifi_phy_context *x=arg;
    /* Longer than the requested 10..1738us; total operation still
     * bounded by wifi_pci_valid's 25 second ownership deadline. */
    return us&&us<=2000&&wifi_wait(&x->ini.c);
}
static int wifi_phy_isolate(void *arg){
    struct wifi_phy_context *x=arg;return wifi_prepare_isolate(&x->ini.c);
}
int ar9287_pci_phy_probe(const struct ar9287_rom *rom,unsigned ch,unsigned authorized,
                         struct ar9287_phy_result *out,struct ar9287_phy_trace *t){
    static int attempted;
    if(!t)return 0;
    *t=(struct ar9287_phy_trace){.phase=AR_PHY_PREFLIGHT,.quarantine=1};
    const struct pci_device *d=wifi_ini_device;
    struct wifi_phy_context x={0};struct ar9287_channel plan;
    if(attempted||!d||!out||!authorized||(authorized&~0x1fffu)||
       !ar9287_channel_plan(rom,ch,&plan)||!(authorized&(1u<<(ch-1)))||
       !ar9287_board_decode(rom,&x.ini.board))return 0;
    unsigned b=d->bus,s=d->slot,f=d->function;
    uint32_t cmd=config(b,s,f,4),bar=config(b,s,f,0x10),hi=config(b,s,f,0x14);
    t->reg=4;t->observed=cmd;
    if(cmd==UINT32_MAX||(cmd&0x406u)!=0x402u||!passive_d0(b,s,f,cmd)||
       config(b,s,f,0)!=0x002e168cu||config(b,s,f,0x2c)!=0xe034105bu||
       bar!=wifi_reset_bar||hi!=wifi_reset_hi||pci_endpoint_pending(d)!=0)return 0;
    volatile uint8_t *mmio=vm_mmio_map_ar9287_ini(bar&~15u);
    if(!mmio)return 0;
    x.ini.c=(struct wifi_rom_context){.d=d,.mmio=mmio,.cmd=cmd,.bar=bar,.hi=hi,
        .srev=0x001812ff,.start=timer_ticks(),.gate=AR_GATE_OK};
    struct ar9287_radio_io rio={&x.ini.c,wifi_radio_safe,wifi_radio_read,wifi_wait};
    struct ar9287_radio_status radio;
    int ok=0;attempted=1;
    t->reg=0x4048;t->observed=UINT32_MAX;
    if(ar9287_radio_sample(rom,&rio,&radio)!=AR_RADIO_ON)goto done;
    x.ini.pin=radio.pin;x.ini.active_low=radio.active_low;x.channel=ch;x.authorized=authorized;
    struct ar9287_phy_io io={&x,wifi_phy_safe,wifi_phy_prepared,wifi_phy_read,
        wifi_phy_write,wifi_phy_delay,wifi_phy_isolate};
    ok=ar9287_phy_cold_probe(rom,ch,&io,out,t);
done:
    if(!ok)t->isolated=wifi_phy_isolate(&x);
    /* No later call may reuse the INI token after activation attempt. */
    wifi_ini_device=NULL;vm_mmio_unmap();return ok;
}

/* Receive-only DMA backend. One contiguous, private, low-memory arena,
 * retained for the entire boot even on failure. No IOMMU is configured
 * by Ninja-OS: allocator ownership and trusted endpoint are the boundary. */
static unsigned wifi_rx_used;
static const struct pci_device *wifi_beacon_device;
/* Private, one-shot token issued only by a complete fresh physical capture. */
static const struct pci_device *wifi_tx_device;
static struct ar9287_fresh_beacon wifi_tx_fresh;
void ar9287_pci_survey_end(void){wifi_ini_device=NULL;}
struct wifi_rx_context {
    struct wifi_phy_context *phy;
    uint64_t phys;
    struct ar9287_rx_burst burst;
    struct ar9287_rx_desc *desc;
    const uint8_t *buf[AR9287_RX_MAX];
    unsigned cacheline,prepared,master,started;
};
static uint64_t bcm_cfg_irq_save(void);
static void bcm_cfg_irq_restore(uint64_t);
static int wifi_rx_identity(const struct wifi_rom_context *c){
    const struct pci_device *d=c->d;
    unsigned b=d->bus,s=d->slot,f=d->function;
    return d==wifi_ini_device&&config(b,s,f,0)==0x002e168cu&&
        config(b,s,f,8)>>16==0x0280u&&config(b,s,f,0x2c)==0xe034105bu&&
        config(b,s,f,0x10)==c->bar&&config(b,s,f,0x14)==c->hi;
}
static int wifi_rx_ptr_valid(const struct wifi_rx_context *x,uint32_t ptr){
    return !ptr||(ptr>=x->burst.desc_phys&&
        ptr-x->burst.desc_phys<x->burst.count*64u&&!(ptr&63u));
}
static int wifi_rx_guard(void *arg,unsigned ch,int master){
    struct wifi_rx_context *x=arg;
    struct wifi_phy_context *p=x->phy;
    struct wifi_rom_context *c=&p->ini.c;
    if(ch!=p->channel||ch<1||ch>13||!(p->authorized&(1u<<(ch-1)))||
       master!=(int)x->master||!x->prepared||
       !vm_dma_identity_wb(x->phys,1+AR9287_RX_MAX)||
       !vm_mmio_ar9287_ini_valid(c->bar&~15u)||!wifi_rx_identity(c)||
       wifi_pci_valid(c)!=AR_GATE_OK||(c->cmd&0x406u)!=(master?0x406u:0x402u))return 0;
    int pending=wifi_pending(c);
    if(pending<0||(!master&&pending))return 0;
    if((wifi_reg(c,0x7044)&15u)!=2u||
       (wifi_reg(c,0x4028)&0x3000u)||(wifi_reg(c,0x7014)&0xffffu)!=0x142cu||
       wifi_reg(c,0x981c)!=1||(wifi_reg(c,0xa200)&0x18fu)!=4u||
       (wifi_reg(c,0x9804)&0x3ffu)!=0x3c0u||(wifi_reg(c,0x8318)&1u)||
       (wifi_reg(c,0x99a4)&7u)!=p->ini.board.rx_mask||(wifi_reg(c,0xa39c)&7u)!=p->ini.board.rx_mask||
       (wifi_reg(c,0x9860)&0x38003u)||(wifi_reg(c,0x9920)&0x10800u)!=0x800u||
       (wifi_reg(c,0x997c)&1u)||(wifi_reg(c,0x9c20)&1u))return 0;
    /* Factory IQ correction is the passive-only calibration certificate.
     * Exact coefficients must stay intact throughout the DMA session. */
    for(unsigned chain=0;chain<2;chain++)if(p->ini.board.rx_mask&(1u<<chain)){
        uint32_t iq=wifi_reg(c,0x9920+0x1000*chain);
        if(iq==UINT32_MAX||(iq&0x7ffu)!=p->ini.board.iq_factory[chain])return 0;
    }
    uint32_t cr=wifi_reg(c,0x0008),diag=wifi_reg(c,0x8048);
    if(cr==UINT32_MAX||diag==UINT32_MAX||(!master&&(cr&4u))||
       ((diag&0x027000ffu)!=0x0200003eu&&
        (!master||(diag&0x027000ffu)!=0x1eu))||
       (wifi_reg(c,0x0024)&1u)||(wifi_reg(c,0x0840)&0x3ffu)||
       (wifi_reg(c,0x832c)&7u)||(wifi_reg(c,0x8004)&0x30000u)||
       (wifi_reg(c,0x0014)&0x1fu)||!wifi_rx_ptr_valid(x,wifi_reg(c,0x000c)))return 0;
    for(unsigned i=0;i<10;i++)
        if(wifi_reg(c,0x800+4*i)||(wifi_reg(c,0xa00+4*i)&3u))return 0;
    const unsigned zero_regs[]={0x8240,0x402c,0x4030,0x4034,0x403c};
    for(unsigned i=0;i<sizeof(zero_regs)/sizeof(zero_regs[0]);i++)
        if(wifi_reg(c,zero_regs[i]))return 0;
    /* No synth programming is available through the RX callbacks. */
    if((wifi_reg(c,0x9874)&0x3fffffffu)!=p->synth)return 0;
    unsigned pin=p->ini.pin;
    uint32_t oe=wifi_reg(c,0x404c),v=wifi_reg(c,0x4048),after=wifi_reg(c,0x404c);
    return oe!=UINT32_MAX&&v!=UINT32_MAX&&after!=UINT32_MAX&&
        !((oe|after)&(3u<<(2*pin)))&&(((v>>(11+pin))&1u)^p->ini.active_low);
}
static int wifi_rx_read(void *arg,unsigned r,uint32_t *v){
    struct wifi_rx_context *x=arg;
    if(!v||(r&3))return 0;
    switch(r){
    case 0x0008:case 0x000c:case 0x0014:case 0x0024:case 0x0034:
    case 0x0840:case 0x8004:case 0x803c:case 0x8048:case 0x806c:case 0x810c:case 0x8114:case 0x8240:break;
    default:
        if(!((r>=0x800&&r<=0x824)||(r>=0xa00&&r<=0xa24)))return 0;
    }
    *v=wifi_reg(&x->phy->ini.c,r);return 1;
}
static int wifi_rx_write(void *arg,unsigned r,uint32_t v){
    struct wifi_rx_context *x=arg;
    struct wifi_rom_context *c=&x->phy->ini.c;
    switch(r){
    case 0x0008:
        if(!x->master||(v!=4&&v!=0x20))return 0;
        if(v==0x20&&((wifi_reg(c,0x8048)&0x027000ffu)!=0x0200003eu||
           (wifi_reg(c,0x806c)&0x01f00000u)||wifi_reg(c,0x803c)))return 0;
        break;
    case 0x000c:if(x->master||(v&&v!=x->burst.desc_phys))return 0;break;
    case 0x0034:if(x->master||(v&0x1fu)!=5)return 0;break;
    case 0x803c:
        if(v&&v!=0x14)return 0;
        if(x->master&&(v||(wifi_reg(c,0x8048)&0x027000ffu)!=0x0200003eu||
           (wifi_reg(c,0x806c)&0x01f00000u)))return 0;
        break;
    case 0x810c:if(x->master||v)return 0;break;
    case 0x8114:if(x->master||v!=512)return 0;break;
    case 0x8048:
        if((v&0x027000ffu)!=0x0200003eu&&
           (!x->master||(v&0x027000ffu)!=0x1eu))return 0;
        break;
    default:return 0;
    }
    *(volatile uint32_t *)(c->mmio+r)=v;
    __asm__ volatile("":::"memory");
    return wifi_reg(c,0x4020)==c->srev;
}
static int wifi_rx_cacheline(unsigned *out){
    uint32_t a,b,c,d;
    __asm__ volatile("cpuid":"=a"(a),"=b"(b),"=c"(c),"=d"(d):"a"(1),"c"(0));
    unsigned n=((b>>8)&255u)*8u;
    if(!(d&(1u<<19))||n<16||n>256||(n&(n-1)))return 0;
    *out=n;return 1;
}
static void wifi_rx_flush(const struct wifi_rx_context *x){
    /* No CPU access to DMA pages between release and verified drain.
     * Explicit clean/invalidate only this arena, not Ethernet memory. */
    __asm__ volatile("mfence":::"memory");
    for(uint64_t i=0;i<(1u+AR9287_RX_MAX)*4096u;i+=x->cacheline)
        __asm__ volatile("clflush (%0)"::"r"((uintptr_t)(x->phys+i)):"memory");
    __asm__ volatile("mfence":::"memory");
}
static int wifi_rx_arena(void *arg,const struct ar9287_rx_burst *b,
    const struct ar9287_rx_desc *d,const uint8_t *const *buf){
    struct wifi_rx_context *x=arg;
    if(x->master||!x->prepared||b!=&x->burst||d!=x->desc||buf!=x->buf||
       b->count!=AR9287_RX_MAX||b->desc_phys!=x->phys||
       !vm_dma_identity_wb(x->phys,1+AR9287_RX_MAX))return 0;
    wifi_rx_flush(x);
    const uint8_t *tail=(const uint8_t *)d;
    for(unsigned j=b->count*64u;j<4096;j++)if(tail[j]!=0xa5)return 0;
    for(unsigned i=0;i<b->count;i++){
        uint64_t addr=x->phys+(uint64_t)(1+i)*4096;
        if(buf[i]!=(const uint8_t *)(uintptr_t)addr||b->buf_phys[i]!=addr)return 0;
        for(unsigned j=AR9287_RX_BYTES;j<4096;j++)if(buf[i][j]!=0xa5)return 0;
    }
    return 1;
}
static int wifi_rx_master(void *arg,int enable){
    struct wifi_rx_context *x=arg;
    struct wifi_rom_context *c=&x->phy->ini.c;
    const struct pci_device *d=c->d;
    if(!wifi_rx_identity(c))return 0;
    if(enable){
        if(x->started||!wifi_rx_guard(x,x->phy->channel,0)||
           wifi_reg(c,0x000c)!=x->burst.desc_phys||wifi_reg(c,0x803c)!=0x14||
           (wifi_reg(c,0x0034)&0x1fu)!=5||wifi_reg(c,0x810c)||wifi_reg(c,0x8114)!=512||
           !wifi_rx_arena(x,&x->burst,x->desc,x->buf))return 0;
        x->started=1;
    }
    /* Command-only PCI write, no status replay. Disable independently
     * of MMIO, policy, timer, or RX guard failure, on exact same endpoint. */
    uint64_t flags=bcm_cfg_irq_save();
    uint32_t saved=inl(0xcf8);select_config(d,4);
    uint32_t current=inl(0xcfc);
    uint16_t next=(uint16_t)((current&~4u)|0x400u|(enable?4u:0));
    int ok=current!=UINT32_MAX&&(!enable||(uint16_t)current==(uint16_t)c->cmd);
    if(ok&&next!=(uint16_t)current)
        __asm__ volatile("outw %0,%1"::"a"(next),"Nd"((uint16_t)0xcfc));
    uint32_t observed=inl(0xcfc);
    outl(0xcf8,saved);bcm_cfg_irq_restore(flags);
    if(ok&&observed!=UINT32_MAX&&(uint16_t)observed==next){
        c->cmd=(c->cmd&0xffff0000u)|next;x->master=!!enable;return 1;
    }
    return 0;
}
static int wifi_rx_drained(void *arg){
    struct wifi_rx_context *x=arg;
    struct wifi_rom_context *c=&x->phy->ini.c;
    if(x->master||!wifi_rx_guard(x,x->phy->channel,0)||!wifi_prepare_isolate(c))return 0;
    /* PCIe pending excludes posted writes: wait a documented PIT
     * interval after the device RXE clears, then recheck endpoint. */
    return wifi_wait(c)&&wifi_prepare_isolate(c)&&wifi_rx_guard(x,x->phy->channel,0);
}
static int wifi_rx_wait(void *arg){
    struct wifi_rx_context *x=arg;return wifi_wait(&x->phy->ini.c);
}
/* Dedicated, peer-bound inactive MAC staging. No generic MMIO writes
 * and no access to queues, RF, interrupts or DMA controls. */
struct wifi_join_context {struct wifi_ini_context *ini;const struct wpa2_join_peer *peer;};
static int wifi_join_safe(void *arg){
    struct wifi_join_context *j=arg;
    return wifi_ini_safe(j->ini)&&!(wifi_reg(&j->ini->c,0x981c)&1u);
}
static int wifi_join_read(void *arg,unsigned r,uint32_t *v){
    struct wifi_join_context *j=arg;
    if(!v||(r&3)||!wifi_join_safe(j))return 0;
    switch(r){
    case 0x1030:case 0x1070:case 0x8014:case 0x8000:case 0x8004:
    case 0x8008:case 0x800c:case 0x80e0:case 0x80e4:
    case 0x9860:case 0xa200:case 0x10f0:case 0x801c:case 0x10b0:case 0x803c:
    case 0x4020:case 0x7044:case 0x7014:case 0x981c:case 0x0008:case 0x0024:
    case 0x0840:case 0x0014:case 0x8048:case 0x8240:case 0x832c:case 0x000c:
    case 0x402c:case 0x4030:case 0x4034:case 0x403c:break;
    default:if(!((r>=0x800&&r<=0x824)||(r>=0xa00&&r<=0xa24)))return 0;
    }
    *v=wifi_reg(&j->ini->c,r);return 1;
}
static int wifi_join_write(void *arg,unsigned r,uint32_t v){
    struct wifi_join_context *j=arg;uint32_t before;
    if(!wifi_join_read(j,r,&before)||!ar9287_join_write_allowed(j->peer,r,before,v)||
       !wifi_join_safe(j))return 0;
    *(volatile uint32_t *)(j->ini->c.mmio+r)=v;
    return wifi_ini_flush(j->ini)&&wifi_join_safe(j);
}
static int wifi_join_flush(void *arg){
    struct wifi_join_context *j=arg;return wifi_ini_flush(j->ini);
}
static int wifi_join_isolate(void *arg){
    struct wifi_join_context *j=arg;return wifi_ini_isolate(j->ini);
}
static int wifi_receive(const struct ar9287_rom *rom,unsigned ch,unsigned authorized,
    struct ar9287_phy_result *cal,struct ar9287_phy_trace *pt,
    struct ar9287_scan_result *out,struct ar9287_rx_trace *rt,
    const struct wpa2_join_peer *peer,struct ar9287_fresh_beacon *fresh,
    struct ar9287_join_stage_trace *jt){
    if(!pt||!rt)return 0;
    *pt=(struct ar9287_phy_trace){.phase=AR_PHY_PREFLIGHT,.quarantine=1};
    *rt=(struct ar9287_rx_trace){.phase=AR_RX_PREFLIGHT,.quarantine=1};
    const struct pci_device *d=wifi_ini_device;
    struct wifi_phy_context p={0};struct wifi_rx_context x={.phy=&p};
    struct ar9287_channel plan;
    if(!d||!cal||!out||!authorized||authorized!=ar9287_passive_mask(rom)||
       !ar9287_channel_plan(rom,ch,&plan)||!(authorized&(1u<<(ch-1)))||
       (!peer&&(wifi_rx_used&(1u<<(ch-1))))||
       !ar9287_board_decode(rom,&p.ini.board)||!wifi_rx_cacheline(&x.cacheline))return 0;
    if(!peer)wifi_rx_used|=1u<<(ch-1);
    unsigned b=d->bus,s=d->slot,f=d->function;
    uint32_t cmd=config(b,s,f,4),bar=config(b,s,f,0x10),hi=config(b,s,f,0x14);
    pt->reg=4;pt->observed=cmd;
    if(cmd==UINT32_MAX||(cmd&0x406u)!=0x402u||!passive_d0(b,s,f,cmd)||
       config(b,s,f,0)!=0x002e168cu||config(b,s,f,0x2c)!=0xe034105bu||
       bar!=wifi_reset_bar||hi!=wifi_reset_hi||pci_endpoint_pending(d)!=0){ar9287_pci_survey_end();return 0;}
    volatile uint8_t *mmio=vm_mmio_map_ar9287_ini(bar&~15u);
    if(!mmio){ar9287_pci_survey_end();return 0;}
    p.ini.c=(struct wifi_rom_context){.d=d,.mmio=mmio,.cmd=cmd,.bar=bar,.hi=hi,
        .srev=0x001812ff,.start=timer_ticks(),.gate=AR_GATE_OK};
    p.channel=ch;p.authorized=authorized;p.synth=plan.synth;
    struct ar9287_radio_io rio={&p.ini.c,wifi_radio_safe,wifi_radio_read,wifi_wait};
    struct ar9287_radio_status radio;
    int ok=0;
    if(ar9287_radio_sample(rom,&rio,&radio)!=AR_RADIO_ON)goto done;
    p.ini.pin=radio.pin;p.ini.active_low=radio.active_low;
    if(!wifi_phy_safe(&p,ch))goto done;
    x.phys=pmm_alloc_contiguous(0x100000,PMM_LOW_LIMIT,1+AR9287_RX_MAX);
    if(!x.phys||!vm_dma_identity_wb(x.phys,1+AR9287_RX_MAX))goto done;
    x.desc=(struct ar9287_rx_desc *)(uintptr_t)x.phys;
    uint8_t *memory=(uint8_t *)x.desc;
    for(unsigned i=0;i<(1+AR9287_RX_MAX)*4096;i++)memory[i]=0xa5;
    uint64_t addr[AR9287_RX_MAX];
    for(unsigned i=0;i<AR9287_RX_MAX;i++){
        addr[i]=x.phys+(uint64_t)(1+i)*4096;
        x.buf[i]=(uint8_t *)(uintptr_t)addr[i];
        for(unsigned j=0;j<AR9287_RX_BYTES;j++)((uint8_t *)(uintptr_t)addr[i])[j]=0;
    }
    if(!ar9287_rx_prepare(&x.burst,x.desc,x.phys,addr,AR9287_RX_MAX))goto done;
    x.prepared=1;
    struct ar9287_phy_io phy={&p,wifi_phy_safe,wifi_phy_prepared,wifi_phy_read,
        wifi_phy_write,wifi_phy_delay,wifi_phy_isolate};
    struct ar9287_rx_io rx={&x,wifi_rx_guard,wifi_rx_read,wifi_rx_write,
        wifi_rx_master,wifi_rx_drained,wifi_rx_arena,wifi_rx_wait};
    /* Fifteen bounded PIT waits: >=150ms listen, roughly 150-300ms nominal. */
    ok=ar9287_phy_rx_session(rom,ch,&phy,&rx,&x.burst,x.desc,x.buf,15,cal,pt,out,rt);
done:
    if(!ok){
        rt->isolated=wifi_rx_master(&x,0);rt->quarantine=1;
        pt->isolated=rt->isolated;pt->quarantine=1;
    }
    /* Never recycle this arena even if isolation is successful.
     * Only complete survey earns a separate one-shot passive followup.
     * Extract raw beacon before unmapping, after verified PHY shutdown. */
    if(peer){
        if(ok){
            int n=ar9287_rx_select_beacon(&x.burst,x.desc,x.buf,pt,rt,cal,peer,
                                           fresh->frame,sizeof(fresh->frame));
            if(n>0){
                struct wifi_join_context j={&p.ini,peer};
                struct ar9287_ini_io io={&j,wifi_join_safe,wifi_join_read,wifi_join_write,
                    wifi_join_flush,NULL,wifi_join_isolate};
                ok=ar9287_join_stage(rom,peer,fresh->frame,(unsigned)n,&io,jt);
                if(ok)fresh->bytes=(unsigned)n;
            }else ok=0;
            if(n<0){rt->quarantine=1;pt->quarantine=1;}
        }
        ar9287_pci_survey_end();
    }else if(!ok||wifi_rx_used==authorized){
        wifi_beacon_device=ok?d:NULL;
        ar9287_pci_survey_end();
    }
    vm_mmio_unmap();return ok;
}
int ar9287_pci_receive(const struct ar9287_rom *rom,unsigned ch,unsigned authorized,
    struct ar9287_phy_result *cal,struct ar9287_phy_trace *pt,
    struct ar9287_scan_result *out,struct ar9287_rx_trace *rt){
    return wifi_receive(rom,ch,authorized,cal,pt,out,rt,NULL,NULL,NULL);
}
int ar9287_pci_fresh_beacon(const struct ar9287_rom *rom,const struct wpa2_join_peer *peer,
    uint64_t generation,struct ar9287_fresh_beacon *fresh,struct ar9287_phy_trace *pt,struct ar9287_rx_trace *rt,
    struct ar9287_join_stage_trace *jt){
    if(jt)*jt=(struct ar9287_join_stage_trace){.phase=AR_JOIN_PREFLIGHT,
        .detail={.phase=AR_INI_PREFLIGHT,.quarantine=1}};
    if(fresh)*fresh=(struct ar9287_fresh_beacon){0};
    if(pt)*pt=(struct ar9287_phy_trace){.phase=AR_PHY_PREFLIGHT,.quarantine=1};
    if(rt)*rt=(struct ar9287_rx_trace){.phase=AR_RX_PREFLIGHT,.quarantine=1};
    if(!fresh||!pt||!rt||!jt||!rom||!peer||!generation||!wifi_beacon_device||wifi_ini_device||
       peer->channel<1||peer->channel>13||!peer->ssid_len||peer->ssid_len>32)return 0;
    unsigned mask=ar9287_passive_mask(rom),different=0,ap=0;
    for(unsigned i=0;i<6;i++){
        if(rom->mac[i]!=peer->station[i])return 0;
        different|=peer->ap[i]^peer->station[i];ap|=peer->ap[i];
    }
    if(!mask||wifi_rx_used!=mask||!(mask&(1u<<(peer->channel-1)))||
       !different||!ap||(peer->ap[0]&1u))return 0;
    /* Consume even on failure. Restore the old inactive token only
     * while serialized inside this passive operation, never for TX. */
    wifi_ini_device=wifi_beacon_device;wifi_beacon_device=NULL;
    struct ar9287_phy_result cal;struct ar9287_scan_result ignored;
    /* Conservative lower bound on the actual receive time. */
    uint64_t started=timer_ticks();
    int ok=wifi_receive(rom,peer->channel,mask,&cal,pt,&ignored,rt,peer,fresh,jt);
    ar9287_pci_survey_end();
    if(ok){fresh->generation=generation;fresh->peer=*peer;fresh->captured_ticks=started;
        wifi_tx_fresh=*fresh;wifi_tx_device=wifi_reset_device;}
    else *fresh=(struct ar9287_fresh_beacon){0};
    return ok;
}

/* One-shot physical TX transport. The first-frame owner prepares
 * the calibrated PHY and explicitly permits transmission; the passive
 * scanner and its factory-IQ certificate never do so. Independent
 * PCI, MMIO, descriptor, queue, RF-kill and teardown checks below.
 * No IOMMU: keep the private two-page arena pinned for the entire boot. */
struct wifi_tx_context {
    struct wifi_rom_context c;
    struct ar9287_board board;
    struct ar9287_channel channel;
    struct ar9287_tx_plan plan;
    const struct ar9287_fresh_beacon *fresh;
    struct ar9287_first_tx_power power;
    struct ar9287_phy_result calibration;
    struct ar9287_tx_trace *trace;
    enum ar9287_tx_result result;
    unsigned armed;
    struct ar9287_olpc_reference detector_ref;
    uint32_t detector_before,detector_after;
    unsigned detector_sampled;
    unsigned exchange,rx_state,rx_verified,auth_response,auth_status;
    uint64_t rx_phys;
    struct ar9287_rx_burst rx_burst;
    struct ar9287_rx_desc *rx_desc;
    const uint8_t *rx_buf[AR9287_RX_MAX];
    uint64_t phys;
    unsigned pin,active_low,cacheline,master,synced,started,quiet;
};
static int wifi_tx_equal(const void *a,const void *b,unsigned n){
    const uint8_t *x=a,*y=b;
    while(n--)if(*x++!=*y++)return 0;
    return 1;
}
static uint32_t wifi_tx_mac(const uint8_t *v,unsigned n){
    uint32_t x=0;for(unsigned i=0;i<n;i++)x|=(uint32_t)v[i]<<(8*i);
    return x;
}
/* Identity independent of timer, RF policy and expected command state.
 * Used for emergency PCI bus-master removal, not normal DMA access. */
static int wifi_tx_identity(const struct wifi_tx_context *x){
    const struct wifi_rom_context *c=&x->c;
    const struct pci_device *d=c->d;
    unsigned b=d->bus,s=d->slot,f=d->function;
    return d==wifi_tx_device&&config(b,s,f,0)==0x002e168cu&&
        config(b,s,f,8)>>16==0x0280u&&config(b,s,f,0x2c)==0xe034105bu&&
        config(b,s,f,0x10)==c->bar&&config(b,s,f,0x14)==c->hi;
}
static int wifi_tx_mapping(struct wifi_tx_context *x){
    struct wifi_rom_context *c=&x->c;
    if(!wifi_tx_identity(x)||!vm_mmio_ar9287_ini_valid(c->bar&~15u))return 0;
    uint32_t cmd=config(c->d->bus,c->d->slot,c->d->function,4);
    return cmd!=UINT32_MAX&&(cmd&0x402u)==0x402u&&
        passive_d0(c->d->bus,c->d->slot,c->d->function,cmd)&&
        wifi_reg(c,0x4020)==c->srev&&(wifi_reg(c,0x7044)&15u)==2u;
}
static int wifi_tx_radio_on(struct wifi_tx_context *x){
    struct wifi_rom_context *c=&x->c;
    uint32_t oe=wifi_reg(c,0x404c),v=wifi_reg(c,0x4048),after=wifi_reg(c,0x404c);
    return oe!=UINT32_MAX&&v!=UINT32_MAX&&after!=UINT32_MAX&&
        !((oe|after)&(3u<<(2*x->pin)))&&(((v>>(11+x->pin))&1u)^x->active_low);
}
static int wifi_tx_rx_guard(struct wifi_tx_context *x,unsigned master){
    struct wifi_rom_context *c=&x->c;
    uint32_t diag=wifi_reg(c,0x8048),cr=wifi_reg(c,8),dp=wifi_reg(c,0xc),filter=wifi_reg(c,0x803c);
    if(!x->exchange)return ar9287_tx_pcu_ready(diag,cr,dp,filter);
    if(!vm_dma_identity_wb(x->rx_phys,1+AR9287_RX_MAX)||
       !ar9287_exchange_rx_ready(x->rx_state,master,x->rx_burst.desc_phys,x->rx_burst.count,
          diag,cr,dp,filter))return 0;
    return !x->rx_state||((wifi_reg(c,0x0034)&31u)==5&&
        wifi_reg(c,0x810c)==0&&wifi_reg(c,0x8114)==512);
}
static int wifi_tx_guard(void *arg,const struct ar9287_tx_plan *p,unsigned master){
    struct wifi_tx_context *x=arg;struct wifi_rom_context *c=&x->c;
    if(p!=&x->plan||master!=x->master||x->quiet||!x->armed||
       timer_ticks()-x->fresh->captured_ticks>1000||
       !wifi_tx_mapping(x)||wifi_pci_valid(c)!=AR_GATE_OK||
       (c->cmd&0x406u)!=(master?0x406u:0x402u)||
       !vm_dma_identity_wb(x->phys,2)||!x->calibration.agc_done||
       !x->calibration.nf_done||!x->calibration.iq_factory||
       p->channel!=x->power.channel||p->chain!=x->power.chain||p->power!=x->power.power)return 0;
    for(unsigned i=0;i<x->power.count;i++){
        const struct ar9287_reg_setting *s=&x->power.settings[i];uint32_t v=wifi_reg(c,s->reg);
        if(v==UINT32_MAX||(v&s->mask)!=s->value)return 0;
    }
    for(unsigned i=0;i<2;i++)if(x->board.rx_mask&(1u<<i)){
        uint32_t v=wifi_reg(c,0x9920+0x1000*i);
        if(v==UINT32_MAX||(v&0x7ffu)!=x->calibration.iq[i])return 0;
    }
    int pending=wifi_pending(c);
    if(pending<0||(!master&&pending))return 0;
    /* PCU ACK reception, optionally a separately pinned peer-only RX arena;
     * automatic response and hardware crypto remain disabled. */
    uint32_t rate=wifi_reg(c,0x9934);
    if(rate==UINT32_MAX||!wifi_tx_rx_guard(x,master)||
       (wifi_reg(c,0x4028)&0x3000u)||(wifi_reg(c,0x7014)&0xffffu)!=0x142cu||
       wifi_reg(c,0x981c)!=1||(wifi_reg(c,0xa200)&0x18fu)!=4u||
       (wifi_reg(c,0x9874)&0x3fffffffu)!=x->channel.synth||
       (wifi_reg(c,0x832c)&7u)!=p->chain||
       (wifi_reg(c,0x99a4)&7u)!=x->board.rx_mask||
       (wifi_reg(c,0xa39c)&7u)!=x->board.rx_mask||
       (wifi_reg(c,0x9860)&0x38003u)||(wifi_reg(c,0x9920)&0x10800u)!=0x800u||
       (wifi_reg(c,0x997c)&1u)||(wifi_reg(c,0x9c20)&1u)||
       (rate&63u)<p->power||
       wifi_reg(c,0x8000)!=wifi_tx_mac(p->station,4)||
       (wifi_reg(c,0x8004)&0x001fffffu)!=(wifi_tx_mac(p->station+4,2)|0x80000u)||
       wifi_reg(c,0x8008)!=wifi_tx_mac(p->bssid,4)||
       (wifi_reg(c,0x800c)&0x07ffffffu)!=wifi_tx_mac(p->bssid+4,2)||
       wifi_reg(c,0x80e0)!=UINT32_MAX||(wifi_reg(c,0x80e4)&0xffffu)!=0xffffu||
       (wifi_reg(c,0x1030)&0xffffu)!=352||(wifi_reg(c,0x1070)&0xffffu)!=880||
       (wifi_reg(c,0x8014)&0x3fff3fffu)!=0x08400b00u||
       (wifi_reg(c,0x0014)&0x1fu)||(wifi_reg(c,0x0024)&1u)||
       (wifi_reg(c,0x0840)&(master?0x3feu:0x3ffu)))return 0;
    uint32_t ptr=wifi_reg(c,0x0800);
    if(ptr&&ptr!=p->desc_phys)return 0;
    for(unsigned i=1;i<10;i++)if(wifi_reg(c,0x800+4*i)||(wifi_reg(c,0xa00+4*i)&3u))return 0;
    const unsigned zero_regs[]={0x8240,0x402c,0x4030,0x4034,0x403c};
    for(unsigned i=0;i<sizeof(zero_regs)/sizeof(zero_regs[0]);i++)if(wifi_reg(c,zero_regs[i]))return 0;
    return wifi_tx_radio_on(x);
}
static int wifi_tx_read(void *arg,unsigned r,uint32_t *v){
    struct wifi_tx_context *x=arg;
    if(!v||!ar9287_tx_reg_readable(r)||!wifi_tx_guard(x,&x->plan,x->master))return 0;
    *v=wifi_reg(&x->c,r);return 1;
}
static int wifi_tx_write(void *arg,unsigned r,uint32_t v){
    struct wifi_tx_context *x=arg;uint32_t before;
    if(!wifi_tx_read(x,r,&before)||!ar9287_tx_reg_writable(&x->plan,x->master,r,before,v))return 0;
    if(r==0x840&&(!x->synced||x->started||
       wifi_reg(&x->c,0x800)!=x->plan.desc_phys||(wifi_reg(&x->c,0x1000)&0x3ffu)!=1))return 0;
    if(r==0x840){
        if(x->exchange&&(x->rx_state!=AR_EX_RX_RUNNING||!(wifi_reg(&x->c,8)&4u)||!wifi_reg(&x->c,0xc)))return 0;
        x->started=1;
    }
    *(volatile uint32_t *)(x->c.mmio+r)=v;
    __asm__ volatile("mfence":::"memory");
    return wifi_reg(&x->c,0x4020)==x->c.srev;
}
static int wifi_tx_master(void *arg,unsigned enable){
    struct wifi_tx_context *x=arg;struct wifi_rom_context *c=&x->c;
    const struct pci_device *d=c->d;
    if(!wifi_tx_identity(x)||enable>1)return 0;
    if(enable&&(!wifi_tx_guard(x,&x->plan,0)||!x->synced||x->started||
       (x->exchange&&x->rx_state!=AR_EX_RX_STAGED)||
       wifi_reg(c,0x800)!=x->plan.desc_phys||(wifi_reg(c,0x1000)&0x3ffu)!=1))return 0;
    uint64_t flags=bcm_cfg_irq_save();
    uint32_t saved=inl(0xcf8);select_config(d,4);
    uint32_t current=inl(0xcfc);
    uint16_t next=(uint16_t)((current&~4u)|0x400u|(enable?4u:0));
    int ok=current!=UINT32_MAX&&(!enable||(uint16_t)current==(uint16_t)c->cmd);
    if(ok&&next!=(uint16_t)current)
        __asm__ volatile("outw %0,%1"::"a"(next),"Nd"((uint16_t)0xcfc));
    uint32_t observed=inl(0xcfc);
    outl(0xcf8,saved);bcm_cfg_irq_restore(flags);
    if(!ok||observed==UINT32_MAX||(uint16_t)observed!=next)return 0;
    c->cmd=(c->cmd&0xffff0000u)|next;x->master=enable;return 1;
}
static int wifi_tx_drained(void *arg){
    struct wifi_tx_context *x=arg;struct wifi_rom_context *c=&x->c;
    return !x->master&&wifi_tx_identity(x)&&wifi_prepare_isolate(c)&&
        wifi_wait(c)&&wifi_tx_identity(x)&&wifi_prepare_isolate(c);
}
static int wifi_tx_canaries(const struct wifi_tx_context *x){
    const uint8_t *d=(const uint8_t *)(uintptr_t)x->phys,*f=d+4096;
    for(unsigned i=sizeof(struct ar9287_tx_desc);i<4096;i++)if(d[i]!=0xa5)return 0;
    for(unsigned i=AR9287_AUTH_BYTES;i<4096;i++)if(f[i]!=0xa5)return 0;
    return 1;
}
static int wifi_tx_arena(void *arg,const struct ar9287_tx_plan *p,
    const struct ar9287_tx_desc *d,const uint8_t *f){
    struct wifi_tx_context *x=arg;
    return !x->master&&p==&x->plan&&p->desc_phys==x->phys&&
        p->buf_phys==x->phys+4096&&(uintptr_t)d==x->phys&&
        (uintptr_t)f==x->phys+4096&&vm_dma_identity_wb(x->phys,2)&&wifi_tx_canaries(x);
}
static int wifi_tx_sync(void *arg,unsigned to){
    struct wifi_tx_context *x=arg;
    if(to>1||x->master||!wifi_tx_drained(x)||!vm_dma_identity_wb(x->phys,2)||
       (to?x->synced:!x->synced))return 0;
    __asm__ volatile("mfence":::"memory");
    for(unsigned i=0;i<8192;i+=x->cacheline)
        __asm__ volatile("clflush (%0)"::"r"((uintptr_t)(x->phys+i)):"memory");
    __asm__ volatile("mfence":::"memory");
    if(!wifi_tx_canaries(x))return 0;
    /* Sample while PHY is still active, but only after BME removal,
     * queue cleanup, DMA drain and coherent canary validation. */
    if(!to&&x->started&&wifi_tx_guard(x,&x->plan,0)){
        x->detector_after=wifi_reg(&x->c,0xa264);
        x->detector_sampled=x->detector_before!=UINT32_MAX&&x->detector_after!=UINT32_MAX;
    }
    x->synced=to;return 1;
}
/* Independent RX pages, never read while bus mastering is enabled.
 * The finite descriptor chain cannot overlap the one-frame TX arena. */
static int wifi_exchange_sync(struct wifi_tx_context *x){
    if(x->master||!wifi_tx_drained(x)||!vm_dma_identity_wb(x->rx_phys,1+AR9287_RX_MAX)||
       x->rx_burst.count!=AR9287_RX_MAX||x->rx_burst.desc_phys!=x->rx_phys||
       (uintptr_t)x->rx_desc!=x->rx_phys||
       (x->rx_phys<x->phys+8192&&x->phys<x->rx_phys+(1+AR9287_RX_MAX)*4096u))return 0;
    __asm__ volatile("mfence":::"memory");
    for(unsigned i=0;i<(1+AR9287_RX_MAX)*4096;i+=x->cacheline)
        __asm__ volatile("clflush (%0)"::"r"((uintptr_t)(x->rx_phys+i)):"memory");
    __asm__ volatile("mfence":::"memory");
    const uint8_t *tail=(const uint8_t *)x->rx_desc;
    for(unsigned i=AR9287_RX_MAX*64;i<4096;i++)if(tail[i]!=0xa5)return 0;
    for(unsigned i=0;i<AR9287_RX_MAX;i++){
        uint64_t addr=x->rx_phys+(uint64_t)(i+1)*4096;
        if(x->rx_buf[i]!=(const uint8_t *)(uintptr_t)addr||x->rx_burst.buf_phys[i]!=addr)return 0;
        for(unsigned j=AR9287_RX_BYTES;j<4096;j++)if(x->rx_buf[i][j]!=0xa5)return 0;
    }
    return 1;
}
/* Narrow register writes at stable checkpoints, independently recheck
 * ownership, policy and the expected BME value before each transition. */
static int wifi_exchange_write(struct wifi_tx_context *x,unsigned reg,uint32_t val,uint32_t mask){
    if(!x->exchange||!wifi_tx_mapping(x)||wifi_pci_valid(&x->c)!=AR_GATE_OK||
       !wifi_tx_radio_on(x)||(x->c.cmd&0x406u)!=(x->master?0x406u:0x402u)||
       timer_ticks()-x->fresh->captured_ticks>1000)return 0;
    unsigned st=x->rx_state;
    x->trace->reg=reg;x->trace->observed=UINT32_MAX;
    switch(reg){
    case 0x34:
        if(st||x->master||mask!=31||(val&31)!=5||
           (val&~31u)!=(wifi_reg(&x->c,reg)&~31u))return 0;
        break;
    case 0x8114:if(st||x->master||val!=512||mask!=UINT32_MAX)return 0;break;
    case 0x810c:if(st||x->master||val||mask!=UINT32_MAX)return 0;break;
    case 0xc:
        if(x->master||mask!=UINT32_MAX||
           !((st==AR_EX_RX_OFF&&val==x->rx_burst.desc_phys)||
             (st==AR_EX_RX_STOPPED&&!val)))return 0;
        break;
    case 0x803c:
        if(mask!=UINT32_MAX||!((st==AR_EX_RX_OFF&&!x->master&&val==1)||
             (st==AR_EX_RX_BLOCKED&&x->master&&!val)))return 0;
        break;
    case 8:
        if(!x->master||!((st==AR_EX_RX_STAGED&&val==4&&mask==4)||
            (st==AR_EX_RX_FILTER_OFF&&val==0x20&&!mask)))return 0;
        break;
    case 0x8048:
        if(!x->master||st!=AR_EX_RX_RUNNING||mask!=0x327000ffu||
           (val&mask)!=0x0200003eu||(val&~mask)!=(wifi_reg(&x->c,reg)&~mask))return 0;
        break;
    default:return 0;
    }
    *(volatile uint32_t *)(x->c.mmio+reg)=val;
    __asm__ volatile("mfence":::"memory");
    uint32_t v=wifi_reg(&x->c,reg);x->trace->observed=v;
    return wifi_tx_mapping(x)&&v!=UINT32_MAX&&(v&mask)==(val&mask);
}
static int wifi_exchange_stage(void *arg){
    struct wifi_tx_context *x=arg;struct wifi_rom_context *c=&x->c;
    if(x->rx_state||x->master||!wifi_tx_guard(x,&x->plan,0)||!wifi_exchange_sync(x))return 0;
    for(unsigned i=0;i<AR9287_RX_MAX;i++){
        const struct ar9287_rx_desc *d=&x->rx_desc[i];
        if(d->link!=(i+1<AR9287_RX_MAX?x->rx_burst.desc_phys+(i+1)*64:0)||
           d->data!=x->rx_burst.buf_phys[i]||d->ctl0||d->ctl1!=AR9287_RX_BYTES)return 0;
        for(unsigned j=0;j<9;j++)if(d->status[j])return 0;
        for(unsigned j=0;j<3;j++)if(d->pad[j])return 0;
    }
    uint32_t v=wifi_reg(c,0x34);
    if(v==UINT32_MAX||!wifi_exchange_write(x,0x34,(v&~31u)|5,31)||
       !wifi_exchange_write(x,0x8114,512,UINT32_MAX)||!wifi_exchange_write(x,0x810c,0,UINT32_MAX)||
       !wifi_exchange_write(x,0xc,x->rx_burst.desc_phys,UINT32_MAX)||
       !wifi_exchange_write(x,0x803c,1,UINT32_MAX))return 0;
    x->rx_state=AR_EX_RX_STAGED;return wifi_tx_guard(x,&x->plan,0);
}
static int wifi_exchange_start(void *arg){
    struct wifi_tx_context *x=arg;
    if(x->rx_state!=AR_EX_RX_STAGED||!wifi_tx_guard(x,&x->plan,1)||
       !wifi_exchange_write(x,8,4,4))return 0;
    x->rx_state=AR_EX_RX_RUNNING;return wifi_tx_guard(x,&x->plan,1);
}
static int wifi_exchange_stop(void *arg){
    struct wifi_tx_context *x=arg;struct wifi_rom_context *c=&x->c;
    if(x->rx_state!=AR_EX_RX_RUNNING||!wifi_tx_guard(x,&x->plan,1))return 0;
    /* >=150ms response dwell; terminate early under finite ring pressure.
     * Never inspect DMA-owned descriptors or enable auto ACK/CTS. */
    for(unsigned i=0;i<15;i++){
        if(!wifi_tx_guard(x,&x->plan,1))return 0;
        uint32_t dp=wifi_reg(c,0xc);
        if(!dp||dp-x->rx_burst.desc_phys>=(AR9287_RX_MAX-AR9287_RX_TAIL_RESERVE)*64)break;
        if(!wifi_wait(c))return 0;
    }
    if(!wifi_tx_guard(x,&x->plan,1))return 0;
    uint32_t diag=wifi_reg(c,0x8048);
    if(!wifi_exchange_write(x,0x8048,(diag&~0x327000ffu)|0x0200003eu,0x327000ffu))return 0;
    x->rx_state=AR_EX_RX_BLOCKED;
    unsigned i;
    for(i=0;i<100;i++){
        if(!wifi_tx_guard(x,&x->plan,1))return 0;
        uint32_t v=wifi_reg(c,0x806c);if(v==UINT32_MAX)return 0;
        if(!(v&0x01f00000u))break;
        if(!wifi_wait(c))return 0;
    }
    if(i==100||!wifi_exchange_write(x,0x803c,0,UINT32_MAX))return 0;
    x->rx_state=AR_EX_RX_FILTER_OFF;
    if(!wifi_tx_guard(x,&x->plan,1)||!wifi_exchange_write(x,8,0x20,0))return 0;
    for(i=0;i<100;i++){
        if(!wifi_tx_guard(x,&x->plan,1))return 0;
        if(!(wifi_reg(c,8)&4u))break;
        if(!wifi_wait(c))return 0;
    }
    if(i==100)return 0;
    x->rx_state=AR_EX_RX_STOPPED;return wifi_tx_guard(x,&x->plan,1);
}
static int wifi_exchange_collect(void *arg){
    struct wifi_tx_context *x=arg;
    if(x->rx_state!=AR_EX_RX_STOPPED||!wifi_tx_guard(x,&x->plan,0)||!wifi_exchange_sync(x)||
       !wifi_exchange_write(x,0xc,0,UINT32_MAX))return 0;
    x->rx_state=AR_EX_RX_CLEARED;
    if(!wifi_tx_guard(x,&x->plan,0))return 0;
    const struct ar9287_rx_trace rt={.phase=AR_RX_DONE,.isolated=1,.stopped=1};
    int received=ar9287_rx_auth_status(&x->rx_burst,x->rx_desc,x->rx_buf,&rt,
        x->plan.station,x->plan.bssid,&x->auth_status);
    if(received<0)return 0;
    x->auth_response=received==1;
    x->rx_verified=1;return 1;
}
static int wifi_tx_wait(void *arg){
    struct wifi_tx_context *x=arg;return wifi_wait(&x->c);
}
static int wifi_tx_isolate(void *arg){
    struct wifi_tx_context *x=arg;struct wifi_rom_context *c=&x->c;
    /* First remove PCI BME independently of RF policy. If device identity
     * or MMIO ownership was lost, never touch MMIO or claim RF silence. */
    if(!wifi_tx_master(x,0)||!wifi_tx_mapping(x))return 0;
    if(!x->quiet){
        *(volatile uint32_t *)(c->mmio+0x981c)=0;
        __asm__ volatile("mfence":::"memory");
        if(!wifi_tx_mapping(x)||wifi_reg(c,0x981c)!=0)return 0;
        uint32_t diag=wifi_reg(c,0x8048),mask=wifi_reg(c,0x832c);
        if(diag==UINT32_MAX||mask==UINT32_MAX)return 0;
        *(volatile uint32_t *)(c->mmio+0x8048)=(diag&~0x027000ffu)|0x0200003eu;
        *(volatile uint32_t *)(c->mmio+0x832c)=mask&~7u;
        __asm__ volatile("mfence":::"memory");
    }
    x->quiet=wifi_tx_mapping(x)&&wifi_reg(c,0x981c)==0&&
        (wifi_reg(c,0x8048)&0x027000ffu)==0x0200003eu&&!(wifi_reg(c,0x832c)&7u);
    return x->quiet&&wifi_tx_drained(x);
}
/* Inactive power staging is deliberately separate from passive INI
 * writes. The precomputed plan is tied to the selected channel/board.
 * No one except the first-frame owner can write TX power registers. */
struct wifi_first_power_context {
    struct wifi_join_context join;
    const struct ar9287_first_tx_power *power;
};
static int wifi_first_power_safe(void *arg){
    struct wifi_first_power_context *x=arg;return wifi_join_safe(&x->join);
}
static int wifi_first_power_read(void *arg,unsigned r,uint32_t *v){
    struct wifi_first_power_context *x=arg;
    if(!v||!wifi_first_power_safe(x))return 0;
    for(unsigned i=0;i<x->power->count;i++)if(x->power->settings[i].reg==r){
        *v=wifi_reg(&x->join.ini->c,r);return 1;
    }
    return wifi_join_read(&x->join,r,v);
}
static int wifi_first_power_write(void *arg,unsigned r,uint32_t v){
    struct wifi_first_power_context *x=arg;uint32_t before;
    if(!wifi_first_power_read(x,r,&before)||
       !ar9287_first_tx_write_allowed(x->power,r,before,v))return 0;
    *(volatile uint32_t *)(x->join.ini->c.mmio+r)=v;
    return wifi_join_flush(&x->join)&&wifi_first_power_safe(x);
}
static int wifi_first_power_flush(void *arg){
    struct wifi_first_power_context *x=arg;return wifi_join_flush(&x->join);
}
static int wifi_first_power_isolate(void *arg){
    struct wifi_first_power_context *x=arg;return wifi_join_isolate(&x->join);
}
static int wifi_first_tx_action(void *arg,const struct ar9287_phy_result *cal){
    struct wifi_tx_context *x=arg;struct wifi_rom_context *c=&x->c;
    if(!cal||!cal->agc_done||!cal->nf_done||!cal->iq_factory||
       cal->channel.channel!=x->power.channel||!wifi_tx_mapping(x)||
       wifi_pci_valid(c)!=AR_GATE_OK||!wifi_prepare_isolate(c)||!wifi_tx_radio_on(x)||
       wifi_reg(c,0x981c)!=1||timer_ticks()-x->fresh->captured_ticks>1000)return 0;
    x->calibration=*cal;
    /* Recheck every power setting immediately before enabling the TX
     * chain. Do not substitute a stale detector reading for calibration. */
    for(unsigned i=0;i<x->power.count;i++){
        const struct ar9287_reg_setting *s=&x->power.settings[i];uint32_t v=wifi_reg(c,s->reg);
        if(v==UINT32_MAX||(v&s->mask)!=s->value)return 0;
    }
    uint32_t diag=wifi_reg(c,0x8048),chain=wifi_reg(c,0x832c);
    if(diag==UINT32_MAX||chain==UINT32_MAX||(diag&0x327000ffu)!=0x0200003eu||
       (chain&7u)||wifi_reg(c,0x000c)||wifi_reg(c,0x803c)||
       (wifi_reg(c,0x0008)&4u)||(wifi_reg(c,0x0840)&0x3ffu))return 0;
    for(unsigned i=0;i<10;i++)if(wifi_reg(c,0x800+4*i)||(wifi_reg(c,0xa00+4*i)&3u))return 0;
    x->detector_before=wifi_reg(c,0xa264);
    /* Allow PCU to hear our ACK, with autonomous ACK/CTS and hardware
     * crypto disabled. RX DMA is still off; the optional exchange
     * stages its separate finite RX chain before enabling BME. */
    *(volatile uint32_t *)(c->mmio+0x8048)=(diag&~0x327000ffu)|0x1eu;
    __asm__ volatile("mfence":::"memory");
    if(!wifi_tx_mapping(x)||wifi_reg(c,0x8048)==UINT32_MAX||
       (wifi_reg(c,0x8048)&0x327000ffu)!=0x1eu||!wifi_prepare_isolate(c)||
       !wifi_tx_radio_on(x))goto fail;
    *(volatile uint32_t *)(c->mmio+0x832c)=(chain&~7u)|x->power.chain;
    __asm__ volatile("mfence":::"memory");
    x->armed=1;
    if(!wifi_tx_guard(x,&x->plan,0))goto fail;
    uint8_t *mem=(uint8_t *)(uintptr_t)x->phys;
    struct ar9287_tx_io io={x,wifi_tx_guard,wifi_tx_arena,wifi_tx_read,wifi_tx_write,
        wifi_tx_master,wifi_tx_drained,wifi_tx_sync,wifi_tx_wait,wifi_tx_isolate};
    const struct ar9287_tx_rx_io rx={wifi_exchange_stage,wifi_exchange_start,wifi_exchange_stop,wifi_exchange_collect};
    x->result=x->exchange?ar9287_tx_run_exchange(&x->plan,(struct ar9287_tx_desc *)mem,mem+4096,&io,&rx,x->trace):
        ar9287_tx_run(&x->plan,(struct ar9287_tx_desc *)mem,mem+4096,&io,x->trace);
    x->armed=0;
    if(x->result!=AR_TX_REFUSED&&x->trace->isolated&&x->trace->rf_quiet){
        x->trace->detector_before=x->detector_before;
        x->trace->detector_after=x->detector_after;
        x->trace->detector_sampled=x->detector_sampled;
        if(x->detector_sampled)x->trace->temp_ready=ar9287_olpc_after_tx(
            &x->detector_ref,x->detector_before,x->detector_after,1,1,&x->trace->temp_field);
        return 1;
    }
fail:
    x->armed=0;
    if(!x->trace->isolated){
        x->trace->quarantine=1;x->trace->isolated=wifi_tx_isolate(x);x->trace->rf_quiet=x->quiet;
    }
    return 0;
}
static enum ar9287_tx_result wifi_pci_auth(const struct ar9287_rom *rom,
    const struct ar9287_fresh_beacon *fresh,unsigned gb,unsigned sequence,
    struct ar9287_ini_trace *power_trace,struct ar9287_phy_trace *phy_trace,
    struct ar9287_tx_trace *t,unsigned exchange){
    if(!t||!power_trace||!phy_trace)return AR_TX_REFUSED;
    *t=(struct ar9287_tx_trace){.phase=AR_TX_PREFLIGHT};
    *power_trace=(struct ar9287_ini_trace){.phase=AR_INI_PREFLIGHT,.quarantine=1};
    *phy_trace=(struct ar9287_phy_trace){.phase=AR_PHY_PREFLIGHT,.quarantine=1};
    static unsigned attempted;
    const struct pci_device *d=wifi_tx_device;
    struct wifi_tx_context x={.fresh=&wifi_tx_fresh,.trace=t,.exchange=exchange};
    if(attempted||wifi_ini_device||!d||!rom||!fresh||!fresh->generation||
       fresh->generation!=wifi_tx_fresh.generation||fresh->captured_ticks!=wifi_tx_fresh.captured_ticks||
       fresh->bytes!=wifi_tx_fresh.bytes||fresh->bytes>sizeof(fresh->frame)||
       !wifi_tx_equal(fresh->frame,wifi_tx_fresh.frame,fresh->bytes)||
       !wifi_tx_equal(&fresh->peer,&wifi_tx_fresh.peer,sizeof(fresh->peer))||
       timer_ticks()-fresh->captured_ticks>1000||sequence>4095||
       !ar9287_first_tx_power(rom,fresh->peer.channel,gb,&x.power)||
       !ar9287_board_decode(rom,&x.board)||!wifi_rx_cacheline(&x.cacheline))return AR_TX_REFUSED;
    unsigned ch=fresh->peer.channel;
    if(!ar9287_olpc_reference(rom,ch,x.power.chain,&x.detector_ref)||
       !ar9287_channel_plan(rom,ch,&x.channel)||
       !wifi_tx_equal(rom->mac,fresh->peer.station,6))return AR_TX_REFUSED;
    unsigned b=d->bus,s=d->slot,f=d->function;
    uint32_t cmd=config(b,s,f,4),bar=config(b,s,f,0x10),hi=config(b,s,f,0x14);
    if(cmd==UINT32_MAX||(cmd&0x406u)!=0x402u||bar!=wifi_reset_bar||hi!=wifi_reset_hi||
       !passive_d0(b,s,f,cmd)||pci_endpoint_pending(d)!=0)return AR_TX_REFUSED;
    attempted=1;
    volatile uint8_t *mmio=vm_mmio_map_ar9287_ini(bar&~15u);
    if(!mmio){wifi_tx_device=NULL;return AR_TX_REFUSED;}
    x.c=(struct wifi_rom_context){.d=d,.mmio=mmio,.cmd=cmd,.bar=bar,.hi=hi,
        .srev=0x001812ff,.start=timer_ticks(),.gate=AR_GATE_OK};
    enum ar9287_tx_result result=AR_TX_REFUSED;
    x.pin=(x.board.rf_silent>>2)&7u;x.active_low=(x.board.rf_silent>>1)&1u;
    if(!(x.board.rf_silent&1u)||x.board.rf_silent==UINT16_MAX||!wifi_tx_mapping(&x))goto out;
    x.phys=pmm_alloc_contiguous(0x100000,PMM_LOW_LIMIT,2);
    if(!x.phys||!vm_dma_identity_wb(x.phys,2))goto out;
    if(exchange){
        x.rx_phys=pmm_alloc_contiguous(0x100000,PMM_LOW_LIMIT,1+AR9287_RX_MAX);
        if(!x.rx_phys||!vm_dma_identity_wb(x.rx_phys,1+AR9287_RX_MAX)||
           (x.rx_phys<x.phys+8192&&x.phys<x.rx_phys+(1+AR9287_RX_MAX)*4096u))goto out;
        x.rx_desc=(struct ar9287_rx_desc *)(uintptr_t)x.rx_phys;
        uint8_t *memory=(uint8_t *)x.rx_desc;
        for(unsigned i=0;i<(1+AR9287_RX_MAX)*4096;i++)memory[i]=0xa5;
        uint64_t addr[AR9287_RX_MAX];
        for(unsigned i=0;i<AR9287_RX_MAX;i++){
            addr[i]=x.rx_phys+(uint64_t)(i+1)*4096;
            x.rx_buf[i]=(const uint8_t *)(uintptr_t)addr[i];
            for(unsigned j=0;j<AR9287_RX_BYTES;j++)((uint8_t *)(uintptr_t)addr[i])[j]=0;
        }
        if(!ar9287_rx_prepare(&x.rx_burst,x.rx_desc,x.rx_phys,addr,AR9287_RX_MAX))goto out;
    }
    /* 6Mbps OFDM hardware duration: 16 + 20 + ceil(294/24)*4. */
    x.plan=(struct ar9287_tx_plan){.desc_phys=(uint32_t)x.phys,.buf_phys=(uint32_t)(x.phys+4096),
        .channel=ch,.chain=x.power.chain,.power=x.power.power,.sequence=sequence,.airtime=88};
    for(unsigned i=0;i<6;i++){x.plan.station[i]=fresh->peer.station[i];x.plan.bssid[i]=fresh->peer.ap[i];}
    uint8_t *mem=(uint8_t *)(uintptr_t)x.phys;
    for(unsigned i=0;i<8192;i++)mem[i]=0xa5;
    struct wifi_phy_context p={.ini={.c=x.c,.board=x.board,.pin=x.pin,.active_low=x.active_low},
        .channel=ch,.authorized=1u<<(ch-1),.synth=x.channel.synth};
    struct wifi_first_power_context pc={.join={&p.ini,&fresh->peer},.power=&x.power};
    struct ar9287_ini_io power_io={&pc,wifi_first_power_safe,wifi_first_power_read,wifi_first_power_write,
        wifi_first_power_flush,NULL,wifi_first_power_isolate};
    wifi_ini_device=d;
    if(!ar9287_first_tx_stage(&x.power,&power_io,power_trace))goto out;
    struct ar9287_phy_io phy={&p,wifi_phy_safe,wifi_phy_prepared,wifi_phy_read,
        wifi_phy_write,wifi_phy_delay,wifi_phy_isolate};
    struct ar9287_phy_result cal;
    if(ar9287_phy_first_tx(rom,ch,&phy,wifi_first_tx_action,&x,&cal,phy_trace)){
        result=x.result;
        if(result!=AR_TX_REFUSED&&x.rx_verified){
            t->rx_verified=1;t->auth_response=x.auth_response;t->auth_status=x.auth_status;
        }
    }
out:
    if(result==AR_TX_REFUSED&&!t->isolated){
        t->quarantine=1;t->isolated=wifi_tx_isolate(&x);t->rf_quiet=x.quiet;
    }
    wifi_ini_device=NULL;wifi_tx_device=NULL;vm_mmio_unmap();return result;
}

enum ar9287_tx_result ar9287_pci_tx_auth(const struct ar9287_rom *rom,
    const struct ar9287_fresh_beacon *fresh,unsigned gb,unsigned sequence,
    struct ar9287_ini_trace *power,struct ar9287_phy_trace *phy,struct ar9287_tx_trace *t){
    return wifi_pci_auth(rom,fresh,gb,sequence,power,phy,t,0);
}
enum ar9287_tx_result ar9287_pci_auth_exchange(const struct ar9287_rom *rom,
    const struct ar9287_fresh_beacon *fresh,unsigned gb,unsigned sequence,
    struct ar9287_ini_trace *power,struct ar9287_phy_trace *phy,struct ar9287_tx_trace *t){
    return wifi_pci_auth(rom,fresh,gb,sequence,power,phy,t,1);
}

/* Link-only ownership handoff. Do not reset the whole multifunction chip,
 * touch EEPROM, start MAC engines, or enable DMA. Only the two MDIO MMIO
 * registers may be written after exact identity, idle and firmware checks. */
struct bcm_link_context {
    const struct pci_device *d;
    volatile uint8_t *mmio;
    uint32_t bar,hi,chip;
    uint16_t cmd;
    uint64_t start;
    int failed,firmware_verified,indirect,selector_prepared,*attempted;
    uint32_t signature,configuration,window_target;
    struct bcm_own_detail detail;
    struct bcm_access_trace access;
};
/* Only a successful, fully isolated build-55 link session is reusable.
 * The mapping is never cached across shell commands. */
static struct bcm_link_context bcm_link_session;
static int bcm_link_session_valid;
static struct bcm_link_result bcm_link_session_result;
static uint32_t bcm_mmio(struct bcm_link_context *c,unsigned off){
    return *(volatile uint32_t *)(c->mmio+off);
}
static int bcm_reject(struct bcm_link_context *c,enum bcm_own_reason reason,
                      uint32_t reg,uint32_t value){
    c->detail=(struct bcm_own_detail){reason,reg,value};return 0;
}
static int bcm_link_platform_mode(struct bcm_link_context *c,int allow_pending){
    const struct pci_device *d=c->d;
    unsigned b=d->bus,s=d->slot,f=d->function;
    uint32_t cmd=config(b,s,f,4),chip;
    if(c->failed||timer_ticks()-c->start>=6000)
        return bcm_reject(c,BCM_OWN_TIMEOUT,0,0);
    if(cmd==UINT32_MAX||(uint16_t)cmd!=c->cmd||!(cmd&2u)||
       config(b,s,f,0)!=0x16b514e4u||config(b,s,f,8)>>16!=0x0200u||
       (config(b,s,f,0x0c)&0x007f0000u)||
       config(b,s,f,0x10)!=c->bar||config(b,s,f,0x14)!=c->hi||
       !passive_d0(b,s,f,cmd)||
       !bcm57785_chip_id(config(b,s,f,0x68),config(b,s,f,0xfc),&chip)||chip!=c->chip)
        return bcm_reject(c,BCM_OWN_PCI,4,cmd);
    struct bcm_own_detail detail;
    int pending=pci_endpoint_pending_detail(d,&detail);
    if(pending<0||(pending>0&&!allow_pending)){c->detail=detail;return 0;}
    return 1;
}
static int bcm_link_platform(struct bcm_link_context *c){return bcm_link_platform_mode(c,0);}
static struct bcm_own_sample bcm_sample(struct bcm_link_context *c){
    const struct pci_device *d=c->d;
    unsigned b=d->bus,s=d->slot,f=d->function;
    return (struct bcm_own_sample){
        .asic=c->chip,.state=config(b,s,f,0x70),.pci_window=config(b,s,f,0x7c),
        .mmio_window=bcm_mmio(c,0x7c),.mac=bcm_mmio(c,0x400),
        .rx=bcm_mmio(c,0x468),.tx=bcm_mmio(c,0x45c),
        .coal=bcm_mmio(c,0x3c00),.read_dma=bcm_mmio(c,0x4800),
        .write_dma=bcm_mmio(c,0x4c00)};
}
static int bcm_check_sample(struct bcm_link_context *c,struct bcm_own_sample *s,
                            int isolated,int firmware){
    struct bcm_own_detail detail;
    if(!bcm_own_check(s,isolated,firmware,&detail)){
        c->detail=detail;return 0;
    }
    return 1;
}
static int bcm_link_isolate_command(struct bcm_link_context *);
static int bcm_link_command_isolated(struct bcm_link_context *);
static int bcm_link_cfg(struct bcm_link_context *,unsigned,int,uint32_t,uint32_t,uint32_t *);
static int bcm_host_stable(struct bcm_link_context *c){
    if(c->chip!=0x57785100u)return 1;
    uint32_t actual=UINT32_MAX,base=UINT32_MAX;
    if(!c->access.sampled||
       !bcm_link_cfg(c,0x68,0,0,0,&actual)||
       (actual&~1u)!=(c->access.host_after&~1u)||
       (bcm_mmio(c,0x68)&~1u)!=(actual&~1u)||(actual&0x8au)!=0x8au)
        return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x68,actual);
    if(!bcm_link_cfg(c,0x78,0,0,0,&base))
        return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x78,base);
    uint32_t mirror=bcm_mmio(c,0x78);
    c->access.reg_after=base;c->access.reg_mmio_after=mirror;
    if(base||mirror)return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x78,base?base:mirror);
    return 1;
}
/* Read-only indirect SRAM via PCI configuration space, as in BGE and
 * TG3's config-space transport. Only the host selector is writable.
 * The MMIO aliases are NOT used for the transaction: build 50 read
 * back the PCI-state value instead of bootcode SRAM on BCM57785 B0. */
static int bcm_window_safe(struct bcm_link_context *c){
    if(!bcm_link_platform(c)||!bcm_host_stable(c))return 0;
    struct bcm_own_sample s=bcm_sample(c);
    if(s.pci_window!=0&&s.pci_window!=0xb54&&s.pci_window!=0xb58)
        return bcm_reject(c,BCM_OWN_WINDOW,0x7c,s.pci_window);
    if(s.mmio_window!=0&&s.mmio_window!=0xb54&&s.mmio_window!=0xb58)
        return bcm_reject(c,BCM_OWN_WINDOW,0x7c,s.mmio_window);
    s.pci_window=s.mmio_window=0;
    return bcm_check_sample(c,&s,0,0);
}
static uint64_t bcm_cfg_irq_save(void){
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli":"=r"(flags)::"memory");
    return flags;
}
static void bcm_cfg_irq_restore(uint64_t flags){
    __asm__ volatile("pushq %0; popfq"::"r"(flags):"memory","cc");
}
static uint32_t bcm_port_in(void *arg,uint16_t port){(void)arg;return inl(port);}
static void bcm_port_out(void *arg,uint16_t port,uint32_t v){(void)arg;outl(port,v);}
static int bcm_link_cfg(struct bcm_link_context *c,unsigned reg,int write,
                        uint32_t expected,uint32_t value,uint32_t *observed){
    if(write&&reg==0x78&&c->chip!=0x57785100u)return 0;
    const struct pci_device *d=c->d;
    struct bcm_cfg_ports ports={0,bcm_port_in,bcm_port_out};
    uint32_t addr=0x80000000u|((uint32_t)d->bus<<16)|
        ((uint32_t)d->slot<<11)|((uint32_t)d->function<<8)|reg;
    uint64_t flags=bcm_cfg_irq_save();
    int ok=bcm_cfg_cycle(&ports,addr,write,expected,value,observed);
    bcm_cfg_irq_restore(flags);
    return ok;
}
static int bcm_window_read(void *arg,unsigned reg,uint32_t *value){
    struct bcm_link_context *c=arg;
    uint32_t selected;
    if(!value||(reg!=0x7c&&reg!=0x84)||!bcm_window_safe(c))return 0;
    if(reg==0x84&&(!c->window_target||
       !bcm_link_cfg(c,0x7c,0,0,0,&selected)||selected!=c->window_target))return 0;
    return bcm_link_cfg(c,reg,0,0,0,value);
}
static int bcm_window_write(void *arg,unsigned reg,uint32_t value){
    struct bcm_link_context *c=arg;
    uint32_t before,actual;
    if(reg!=0x7c||(value!=0&&value!=0xb54&&value!=0xb58)||
       !bcm_window_safe(c)||!bcm_link_cfg(c,0x7c,0,0,0,&before))return 0;
    if(value?(before!=0||c->window_target):
        (before!=0&&before!=c->window_target))return 0;
    *c->attempted=1;
    if(value)c->window_target=value;
    int ok=bcm_link_cfg(c,0x7c,1,before,value,&actual);
    if(ok&&!value)c->window_target=0;
    return ok;
}
static void bcm_link_delay(void *,unsigned);
/* Access-only handoff, before firmware metadata is readable. The existing
 * MAC/DMA/PCIe gates must pass twice. The exact build 54 ambiguity
 * is isolated at PCI before changing register byte order, then strict
 * DMA gates must pass in the established order before SRAM access.
 * No reset, arbiter enable, clock, PCI-state or DMA register writes. */
static int bcm_reg_selector_read(struct bcm_link_context *c,uint32_t *pci,uint32_t *mmio){
    *pci=UINT32_MAX;
    if(!bcm_link_cfg(c,0x78,0,0,0,pci))
        return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x78,*pci);
    *mmio=bcm_mmio(c,0x78);
    if(!c->access.reg_sampled){
        c->access.reg_sampled=1;c->access.reg_before=*pci;
        c->access.reg_mmio_before=*mmio;
    }
    c->access.reg_after=*pci;c->access.reg_mmio_after=*mmio;
    if(!bcm_reg_selector_known(*pci,*mmio)||
       (c->selector_prepared&&(*pci||*mmio)))
        return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x78,*pci?*pci:*mmio);
    return 1;
}
static int bcm_host_access(struct bcm_link_context *c){
    uint32_t original=UINT32_MAX,after=UINT32_MAX,state=UINT32_MAX,
             base=UINT32_MAX,mirror=UINT32_MAX,plan,again=UINT32_MAX;
    if(!bcm_link_cfg(c,0x68,0,0,0,&original))
        return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x68,original);
    if(c->selector_prepared&&(original&~1u)!=(c->access.host_after&~1u))
        return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x68,original);
    if(!c->access.sampled){c->access.host_before=original;c->access.sampled=1;}
    c->access.host_after=original;
    if(!bcm_host_access_plan(original,&plan)||
       (bcm_mmio(c,0x68)&~1u)!=(original&~1u)||
       !bcm_link_cfg(c,0x70,0,0,0,&state)||bcm_mmio(c,0x70)!=state)
        return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x68,original);
    if(!bcm_reg_selector_read(c,&base,&mirror))return 0;
    if((original&~1u)!=plan||base){
        bcm_link_delay(c,10000);
        if(!bcm_link_platform(c))return 0;
        struct bcm_own_sample s=bcm_sample(c);
        c->access.dma_raw=s.read_dma;
        c->access.dma_alternate=(s.read_dma<<16)|(s.read_dma>>16);
        c->access.dma_sampled=1;
        int pre=bcm_pre_access_check(&s,original,base,mirror,&c->detail);
        if(!pre)return 0;
        if(s.state!=state||!bcm_link_cfg(c,0x68,0,0,0,&again)||again!=original)
            return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x68,again);
        uint32_t b2,m2;
        if(!bcm_reg_selector_read(c,&b2,&m2))return 0;
        if(b2!=base||m2!=mirror)return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x78,b2);
        if(pre==2){
            /* The only exception is a synthetic alternate-order value.
             * Do not write any engine register or access SRAM yet.
             * Verify PCI isolation, pending transactions, and the same
             * raw/alternate guards again before modifying host control. */
            if(!bcm_link_isolate_command(c))return 0;
            bcm_link_delay(c,10000);
            if(!bcm_link_platform(c)||!bcm_link_command_isolated(c))return 0;
            struct bcm_own_sample repeat=bcm_sample(c);
            if(!bcm_link_cfg(c,0x68,0,0,0,&again)||again!=original||
               !bcm_reg_selector_read(c,&b2,&m2)||b2!=base||m2!=mirror)
                return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x68,again);
            if(bcm_pre_access_check(&repeat,original,b2,m2,&c->detail)!=2)
                return c->detail.reason?0:bcm_reject(c,BCM_OWN_READ_DMA,0x4800,repeat.read_dma);
            if(!bcm_host_state_same(state,repeat.state)||repeat.mac!=s.mac||repeat.rx!=s.rx||
               repeat.tx!=s.tx||repeat.coal!=s.coal||repeat.write_dma!=s.write_dma)
                return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x68,again);
        }
        /* Match TG3: host control first, then neutralize the register
         * selector. This is NOT a write to its selected register data. */
        if((original&~1u)!=plan){
            *c->attempted=1;
            if(!bcm_link_cfg(c,0x68,1,original,plan,&after)){
                c->access.host_after=after;
                return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x68,after);
            }
            c->access.host_after=after;
        }
    }
    if(!bcm_link_platform(c))return 0;
    struct bcm_own_sample s=bcm_sample(c);
    if(!bcm_link_cfg(c,0x68,0,0,0,&after)||(after&~1u)!=plan||
       (bcm_mmio(c,0x68)&~1u)!=plan||!bcm_host_state_same(state,s.state))
        return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x68,after);
    c->access.host_after=after;
    c->access.dma_canonical=s.read_dma;c->access.dma_canonical_sampled=1;
    if(!bcm_check_sample(c,&s,0,0))return 0;
    uint32_t b2,m2;
    if(!bcm_reg_selector_read(c,&b2,&m2))return 0;
    if(b2!=base)return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x78,b2);
    if(base){
        /* Initial B0 preparation only, exact observed selector, verified
         * compare-and-clear. No access to 0x80 (selected register data). */
        *c->attempted=1;
        uint32_t observed=UINT32_MAX;
        if(!bcm_link_cfg(c,0x78,1,base,0,&observed)){
            c->access.reg_after=observed;
            return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x78,observed);
        }
    }
    if(!bcm_reg_selector_read(c,&b2,&m2))return 0;
    if(b2||m2)return bcm_reject(c,BCM_OWN_HOST_ACCESS,0x78,b2?b2:m2);
    c->selector_prepared=1;
    if(!bcm_link_platform(c)||!bcm_host_stable(c))return 0;
    s=bcm_sample(c);
    return bcm_check_sample(c,&s,0,0);
}
static int bcm_link_firmware(struct bcm_link_context *c){
    c->firmware_verified=0;
    c->indirect=0;
    if(!bcm_link_platform(c))return 0;
    struct bcm_own_sample s=bcm_sample(c);
    if(!bcm_check_sample(c,&s,0,0))return 0;
    if(c->chip==0x57785100u){
        if(!bcm_host_access(c))return 0;
        s=bcm_sample(c);
        if(!bcm_check_sample(c,&s,0,0))return 0;
    }
    /* On this exact B0 device prefer the config-space path from the
     * outset. Preserve A0's direct read when it is demonstrably valid. */
    if(c->chip!=0x57785100u){
        s.signature=bcm_mmio(c,0x8b54);s.config=bcm_mmio(c,0x8b58);
    }
    if(c->chip==0x57785100u||s.signature!=0x4b657654u||s.config==UINT32_MAX){
        uint32_t arb=bcm_mmio(c,0x4000);
        if(arb==UINT32_MAX||(arb&3u)!=2u)
            return bcm_reject(c,BCM_OWN_ARBITER,0x4000,arb);
        struct bcm_control win={c,bcm_window_read,bcm_window_write,0,0};
        if(!bcm_sram_config_read(&win,0xb54,&s.signature))
            return c->detail.reason?0:bcm_reject(c,BCM_OWN_WINDOW,0x7c,config(c->d->bus,c->d->slot,c->d->function,0x7c));
        c->access.config_sig=s.signature;c->access.paths|=1;
        if(s.signature==0x4b657654u){
            if(!bcm_sram_config_read(&win,0xb58,&s.config))
                return c->detail.reason?0:bcm_reject(c,BCM_OWN_WINDOW,0x7c,config(c->d->bus,c->d->slot,c->d->function,0x7c));
            c->indirect=1;
        }else if(c->chip==0x57785100u&&s.signature==s.state){
            /* Both transports can alias when host control is wrong. After
             * verified zero selector, try BGE's low-32K direct aperture,
             * never using the wrong PCI-state word as a signature. */
            if(!bcm_link_platform(c))return 0;
            struct bcm_own_sample direct=bcm_sample(c);
            if(!bcm_check_sample(c,&direct,0,0))return 0;
            direct.signature=bcm_mmio(c,0x8b54);
            direct.config=bcm_mmio(c,0x8b58);
            c->access.direct_sig=direct.signature;c->access.paths|=2;
            if(!bcm_check_sample(c,&direct,0,1))return 0;
            s=direct;
        }else return bcm_reject(c,BCM_OWN_SRAM,0xb54,s.signature);
    }
    if(!bcm_check_sample(c,&s,0,1)||!bcm_link_platform(c))return 0;
    /* Recheck the post-transaction selector, MAC and DMA guards. */
    struct bcm_own_sample after=bcm_sample(c);
    if(!bcm_check_sample(c,&after,0,0))return 0;
    c->signature=s.signature;c->configuration=s.config;c->firmware_verified=1;
    return 1;
}
static int bcm_link_idle(struct bcm_link_context *c,int isolated){
    if(!bcm_link_platform(c)||!bcm_host_stable(c))return 0;
    struct bcm_own_sample s=bcm_sample(c);
    if(!c->firmware_verified)return bcm_reject(c,BCM_OWN_SRAM,0xb54,0);
    /* Direct window snapshots are revalidated on each operation.
     * Indirect boot metadata is immutable during this gated session,
     * and gets explicitly resampled before and after PHY operations. */
    s.signature=c->indirect?c->signature:bcm_mmio(c,0x8b54);
    s.config=c->indirect?c->configuration:bcm_mmio(c,0x8b58);
    return bcm_check_sample(c,&s,isolated,1);
}
static void bcm_link_delay(void *arg,unsigned us){
    struct bcm_link_context *c=arg;
    if(c->failed)return;
    /* 100 Hz PIT: round up and add one edge to ensure a minimum delay. */
    uint64_t start=timer_ticks(),ticks=(us+9999u)/10000u+1u;
    for(unsigned n=0;n<200000000u;n++){
        if(timer_ticks()-start>=ticks)return;
        __asm__ volatile("pause");
    }
    c->failed=1;
}
static int bcm_link_command_isolated(struct bcm_link_context *c){
    if((c->cmd&0x404u)!=0x400u)
        return bcm_reject(c,BCM_OWN_COMMAND,4,c->cmd);
    return 1;
}
/* Isolate PCI bus mastering without replaying status W1C bits. The
 * caller must have validated both access interpretations or firmware.
 * Keep isolation on failure; never re-enable BME in this link test. */
static int bcm_link_isolate_command(struct bcm_link_context *c){
    if(!bcm_link_platform(c))return 0;
    uint64_t flags=bcm_cfg_irq_save();
    uint32_t old=inl(0xcf8);select_config(c->d,4);
    uint32_t selected=inl(0xcf8);
    uint32_t target=0x80000000u|((uint32_t)c->d->bus<<16)|
        ((uint32_t)c->d->slot<<11)|((uint32_t)c->d->function<<8)|4u;
    uint16_t before=(uint16_t)inl(0xcfc),observed=before;
    uint16_t next=(uint16_t)((c->cmd&~4u)|0x400u);
    int ok=selected==target&&before==c->cmd&&inl(0xcf8)==target;
    if(!c->access.command_sampled){
        c->access.command_sampled=1;c->access.command_before=before;
    }
    if(ok&&before!=next){
        *c->attempted=1;
        __asm__ volatile("outw %0,%1"::"a"(next),"Nd"((uint16_t)0xcfc));
        observed=(uint16_t)inl(0xcfc);
        ok=observed==next&&inl(0xcf8)==target;
    }
    outl(0xcf8,old);
    ok=ok&&inl(0xcf8)==old;
    bcm_cfg_irq_restore(flags);
    c->access.command_after=observed;
    if(!ok)return bcm_reject(c,BCM_OWN_COMMAND,4,observed);
    c->cmd=next;
    return bcm_link_command_isolated(c)&&bcm_link_platform(c);
}
static int bcm_link_safe(struct bcm_link_context *c){
    return bcm_link_command_isolated(c)&&bcm_link_idle(c,1);
}
/* Clear only the MAC RX/TX enable and wake-filter bits, after PCI BME
 * is off, INTx masked and host DMA is proven idle. No engine startup. */
static int bcm_link_quiesce(struct bcm_link_context *c){
    static const unsigned regs[]={0x468,0x45c,0x400};
    static const uint32_t bits[]={2u,2u,0x010c0000u};
    for(unsigned i=0;i<3;i++){
        if(!bcm_link_command_isolated(c)||!bcm_link_idle(c,0))return 0;
        uint32_t old=bcm_mmio(c,regs[i]);
        if(old==UINT32_MAX)return bcm_reject(c,BCM_OWN_STOP,regs[i],old);
        if(!(old&bits[i]))continue;
        *(volatile uint32_t *)(c->mmio+regs[i])=old&~bits[i];
        __asm__ volatile("":::"memory");
        uint32_t actual=UINT32_MAX;
        unsigned n;
        for(n=0;n<20;n++){
            bcm_link_delay(c,100);
            if(!bcm_link_command_isolated(c)||!bcm_link_idle(c,0))return 0;
            actual=bcm_mmio(c,regs[i]);
            if(actual==UINT32_MAX)return bcm_reject(c,BCM_OWN_STOP,regs[i],actual);
            if(!(actual&bits[i]))break;
        }
        if(n==20)return bcm_reject(c,BCM_OWN_STOP,regs[i],actual);
    }
    return bcm_link_safe(c);
}
static int bcm_link_read(void *arg,unsigned reg,uint32_t *v){
    struct bcm_link_context *c=arg;
    if(!v||(reg!=BCM_MI_MODE&&reg!=BCM_MI_COMM)||!bcm_link_safe(c))return 0;
    *v=bcm_mmio(c,reg);return 1;
}
static int bcm_link_write(void *arg,unsigned reg,uint32_t v){
    struct bcm_link_context *c=arg;
    if(!bcm_link_safe(c))return 0;
    if(reg==BCM_MI_MODE){
        if(v!=0x8000u&&(v!= (bcm_mmio(c,reg)&~BCM_MI_POLL)))return 0;
    }else if(reg==BCM_MI_COMM){
        if((v&0x3e00000u)!=0x200000u||
           (bcm_mmio(c,reg)&BCM_MI_BUSY))return 0;
        unsigned op=v&0x0c000000u,phyreg=(v>>16)&31u;
        if(!(v&BCM_MI_BUSY)||(v&0xd0000000u)||
           (op!=0x08000000u&&op!=0x04000000u))return 0;
        if(op==0x04000000u&&phyreg!=0&&phyreg!=4&&phyreg!=9&&phyreg!=0x18)return 0;
    }else return 0;
    *(volatile uint32_t *)(c->mmio+reg)=v;
    __asm__ volatile("":::"memory");
    return bcm_mmio(c,reg)!=UINT32_MAX;
}
int bcm_pci_link_start(struct bcm_link_result *r){
    static int attempted;
    if(!r)return 0;
    *r=(struct bcm_link_result){.stage=BCM_LINK_REFUSED};
    if(attempted){r->stage=BCM_LINK_REBOOT;return 0;}
    for(unsigned i=0;i<count;i++){
        const struct pci_device *d=&devices[i];
        if(d->vendor!=0x14e4||d->device_id!=0x16b5||d->class_code!=2||
           d->subclass||d->header||d->function)continue;
        unsigned b=d->bus,s=d->slot,f=d->function;
        uint32_t cmd=config(b,s,f,4),bar=config(b,s,f,0x10),
            hi=config(b,s,f,0x14),chip;
        uint64_t base;
        if(config(b,s,f,0)!=0x16b514e4u||bar!=d->bar0||cmd==UINT32_MAX){
            r->stage=BCM_LINK_ID_CHANGED;return 0;
        }
        if(!bcm_probe_decode(cmd,bar,hi,&base)){r->stage=BCM_LINK_BAR;return 0;}
        if(!passive_d0(b,s,f,cmd)){r->stage=BCM_LINK_POWER;return 0;}
        if(!bcm57785_chip_id(config(b,s,f,0x68),config(b,s,f,0xfc),&chip)){
            r->stage=BCM_LINK_ASIC;return 0;
        }
        volatile uint8_t *mmio=vm_mmio_map_bcm(base);
        if(!mmio){r->stage=BCM_LINK_MAP;return 0;}
        struct bcm_link_context c={.d=d,.mmio=mmio,.bar=bar,.hi=hi,.chip=chip,
            .cmd=(uint16_t)cmd,.start=timer_ticks(),.attempted=&attempted};
        r->stage=BCM_LINK_ISOLATION;
        int ok=0;
        if(bcm_link_firmware(&c)&&bcm_link_idle(&c,0)){
            bcm_link_delay(&c,10000);
            if(bcm_link_idle(&c,0)){
                if(!bcm_link_isolate_command(&c))goto link_done;
                bcm_link_delay(&c,10000);
                if(bcm_link_quiesce(&c)&&bcm_link_firmware(&c)&&bcm_link_safe(&c)){
                    attempted=1;
                    struct bcm_control control={&c,bcm_link_read,bcm_link_write,bcm_link_delay,0};
                    ok=bcm_phy_start(&control,r);
                    if(!bcm_link_safe(&c)||!bcm_link_firmware(&c)||!bcm_link_safe(&c)){
                        r->stage=BCM_LINK_ISOLATION;ok=0;
                    }
                }
            }
        }
        link_done:
        r->ownership=c.detail;r->access=c.access;
        if(ok&&(r->stage==BCM_LINK_UP||r->stage==BCM_LINK_DOWN)){
            bcm_link_session=c;bcm_link_session.mmio=NULL;bcm_link_session_valid=1;
            bcm_link_session_result=*r;
        }
        vm_mmio_unmap();
        return ok;
    }
    return 0;
}





/* Physical build 56: pin and initialize host descriptors after successful
 * build-55 link isolation. Never publish their addresses or enable BME:
 * link ownership does not certify firmware reset, FTQ or RCB ownership. */
static struct bcm_rings bcm_physical_rings;
static uint64_t bcm_physical_arena;
static int bcm_prepare_guard(void *arg){return bcm_link_safe(arg);}
static int bcm_prepare_read(void *arg,enum bcm_space space,unsigned reg,uint32_t *out){
    if(space!=BCM_MMIO||!out||reg>=0x8000u||(reg&3u))return 0;
    *out=bcm_mmio(arg,reg);return *out!=UINT32_MAX;
}
static int bcm_no_snapshot(void *arg,struct bcm_snapshot *s){(void)arg;(void)s;return 0;}
static int bcm_no_notify(void *arg,enum bcm_mailbox mb,unsigned n){
    (void)arg;(void)mb;(void)n;return 0;
}
int bcm_pci_dma_prepare(struct bcm_dma_result *r){
    if(!r)return 0;
    *r=(struct bcm_dma_result){0};
    if(bcm_physical_arena){r->stage=BCM_DMA_REBOOT;return 0;}
    if(!bcm_link_session_valid){
        struct bcm_link_result link;
        if(!bcm_pci_link_start(&link)||!bcm_link_session_valid){
            r->stage=BCM_DMA_LINK_REQUIRED;return 0;
        }
    }
    struct bcm_link_context c=bcm_link_session;
    uint64_t base;
    r->stage=BCM_DMA_ISOLATION;
    if(!bcm_probe_decode(c.cmd,c.bar,c.hi,&base))return 0;
    c.mmio=vm_mmio_map_bcm(base);
    if(!c.mmio)return 0;
    c.start=timer_ticks();
    unsigned bad=0;uint32_t value=0;
    int ok=0;
    if(!bcm_link_safe(&c)||!bcm_link_firmware(&c)||!bcm_link_safe(&c))goto done;
    struct bcm_control ctl={&c,bcm_link_read,bcm_link_write,bcm_link_delay,0};
    if(!bcm_phy_wait_link(&ctl,bcm_link_session_result.raw_phy,20,&bcm_link_session_result.link)||
       !bcm_link_safe(&c)||!bcm_link_firmware(&c)||!bcm_link_safe(&c)){
        bcm_link_session_valid=0;goto done;
    }
    r->link_up=bcm_link_session_result.link.link_up&&bcm_link_session_result.link.resolved;
    r->mbps=bcm_link_session_result.link.mbps;
    r->stage=BCM_DMA_QUEUE_BUSY;
    if(!bcm_dma_queues_idle(&c,bcm_prepare_guard,bcm_prepare_read,&bad,&value)){
        r->reg=bad;r->observed=value;goto done;
    }
    r->stage=BCM_DMA_NO_MEMORY;
    unsigned pages=(sizeof(struct bcm_dma)+PMM_PAGE-1)/PMM_PAGE;
    uint64_t phys=pmm_alloc_contiguous(0x100000u,PMM_LOW_LIMIT,pages);
    if(!phys)goto done;
    /* Pin for this boot; no address is written to the NIC in this phase. */
    bcm_physical_arena=phys;
    struct bcm_ring_io io={NULL,bcm_no_snapshot,bcm_no_notify};
    r->stage=BCM_DMA_ISOLATION;
    if(!bcm_rings_prepare(&bcm_physical_rings,(volatile struct bcm_dma *)(uintptr_t)phys,phys,&io)||
       !bcm_link_safe(&c)||
       !bcm_dma_queues_idle(&c,bcm_prepare_guard,bcm_prepare_read,&bad,&value)){
        bcm_rings_detach(&bcm_physical_rings);r->reg=bad;r->observed=value;goto done;
    }
    /* Detach deliberately: this arena has no live network callbacks. */
    bcm_rings_detach(&bcm_physical_rings);
    r->stage=BCM_DMA_PREPARED;r->base=phys;r->pages=pages;ok=1;
done:
    if(!ok&&c.detail.reason){r->reg=c.detail.reg;r->observed=c.detail.value;}
    vm_mmio_unmap();
    return ok;
}

/* Build 57 opt-in controller reset and polling network session. Keep the
 * old BCMLINK/BCMDMA entry points and never expose an unrestricted register
 * writer. This path only operates after successful isolated PHY handoff. */
struct bcm_net_context {
    struct bcm_link_context c;
    struct bcm_reset reset;
    struct bcm_hw hw;
    uint64_t arena;
    uint16_t isolated_cmd;
    unsigned pcie;
    uint16_t devctl,cache;
    int reset_issued,master,claimed,opened,reconnect_allowed;
    unsigned reconnects;
    uint32_t last_reg,last_value,failed_reg,failed_value;
    int failure_recorded;
    uint32_t mac_baseline;
};
static struct bcm_net_context bcm_net;
static int bcm_net_cfg16(struct bcm_net_context *n,unsigned reg,uint16_t expected,uint16_t next){
    const struct pci_device *d=n->c.d;
    if(reg!=4&&reg!=n->pcie+8&&reg!=0x0c)return 0;
    uint32_t addr=0x80000000u|((uint32_t)d->bus<<16)|((uint32_t)d->slot<<11)|
        ((uint32_t)d->function<<8)|reg;
    uint64_t flags=bcm_cfg_irq_save();uint32_t saved=inl(0xcf8);
    outl(0xcf8,addr);int ok=inl(0xcf8)==addr&&(uint16_t)inl(0xcfc)==expected;
    if(ok){__asm__ volatile("outw %0,%1"::"a"(next),"Nd"((uint16_t)0xcfc));
        ok=inl(0xcf8)==addr&&(uint16_t)inl(0xcfc)==next;}
    outl(0xcf8,saved);ok=ok&&inl(0xcf8)==saved;bcm_cfg_irq_restore(flags);
    return ok;
}
static int bcm_net_identity(struct bcm_net_context *n){
    const struct pci_device *d=n->c.d;
    unsigned b=d->bus,s=d->slot,f=d->function;
    uint32_t chip;
    return config(b,s,f,0)==0x16b514e4u&&config(b,s,f,8)>>16==0x0200u&&
        config(b,s,f,0x10)==n->c.bar&&config(b,s,f,0x14)==n->c.hi&&
        bcm57785_chip_id(config(b,s,f,0x68),config(b,s,f,0xfc),&chip)&&chip==n->c.chip;
}
static int bcm_net_cfg_read(struct bcm_net_context *n,unsigned reg,uint32_t *v){
    const struct pci_device *d=n->c.d;*v=config(d->bus,d->slot,d->function,reg);
    return *v!=UINT32_MAX;
}
static int bcm_net_find_pcie(struct bcm_net_context *n){
    uint32_t v;if(!bcm_net_cfg_read(n,0x34,&v))return 0;
    unsigned cap=v&255u;
    for(unsigned i=0;cap&&i<48;i++){
        if(cap<0x40||cap>0xf4||(cap&3u)||!bcm_net_cfg_read(n,cap,&v))return 0;
        if((v&255u)==0x10u){n->pcie=cap;break;}cap=(v>>8)&255u;
    }
    if(!n->pcie||!bcm_net_cfg_read(n,n->pcie+8,&v))return 0;
    n->devctl=(uint16_t)v;
    if(!bcm_net_cfg_read(n,0x0c,&v))return 0;
    n->cache=(uint16_t)v;
    return !(n->isolated_cmd&4u)&&!(n->isolated_cmd&0x10u);
}
static int bcm_net_owned(void *arg){
    struct bcm_net_context *n=arg;struct bcm_link_context *c=&n->c;
    if(!n->claimed||!vm_mmio_bcm_run_valid((uintptr_t)c->mmio)||
       !bcm_link_platform_mode(c,1)||!bcm_host_stable(c))return 0;
    uint32_t state=config(c->d->bus,c->d->slot,c->d->function,0x70);
    return state!=UINT32_MAX&&!(state&0x50000u)&&
        (! (state&0x20000u)||c->chip==0x57785100u)&&
        !config(c->d->bus,c->d->slot,c->d->function,0x7c)&&!bcm_mmio(c,0x7c);
}
static int bcm_net_isolated(void *arg){
    struct bcm_net_context *n=arg;
    return !n->master&&bcm_net_owned(n)&&bcm_link_safe(&n->c);
}
static int bcm_net_reset_guard(void *arg){
    struct bcm_net_context *n=arg;
    if(n->master||!bcm_net_owned(n)||!bcm_link_command_isolated(&n->c)||
       !bcm_link_platform(&n->c))return 0;
    struct bcm_own_sample s=bcm_sample(&n->c);
    return bcm_check_sample(&n->c,&s,1,0);
}
static int bcm_net_sram(struct bcm_net_context *n,unsigned reg,int wr,uint32_t *v){
    /* Same config window proven by build 55. Never publish an SRAM word
     * while BME is on. Serialize selector/data and restore zero. */
    if(n->master||!bcm_net_owned(n))return 0;
    const struct pci_device *d=n->c.d;
    uint32_t base=0x80000000u|((uint32_t)d->bus<<16)|((uint32_t)d->slot<<11)|
        ((uint32_t)d->function<<8);
    const struct bcm_cfg_ports p={0,bcm_port_in,bcm_port_out};
    uint64_t flags=bcm_cfg_irq_save();
    int ok=bcm_owned_sram_cycle(&p,base,reg,wr,v);
    bcm_cfg_irq_restore(flags);
    return ok&&bcm_net_owned(n);
}
static int bcm_net_rd(void *arg,enum bcm_space space,unsigned reg,uint32_t *v){
    struct bcm_net_context *n=arg;
    if(!v||(reg&3u)||!bcm_net_owned(n))return 0;
    n->last_reg=reg;n->last_value=UINT32_MAX;
    int ok=space==BCM_SRAM?bcm_net_sram(n,reg,0,v):
        (space==BCM_MMIO&&reg<0x8000u?(*v=bcm_mmio(&n->c,reg),*v!=UINT32_MAX):0);
    if(ok)n->last_value=*v;
    return ok;
}
static int bcm_net_reg_allowed(unsigned r){
    static const unsigned allowed[]={0x7020,0x6894,0x6804,0x4000,0x6800,0x4410,0x4414,
        0x4418,0x4434,0x4438,0x4400,0x5c00,0x3668,0x4900,0x2440,0x2444,0x2448,0x274,0x30c,0x2450,0x2454,
        0x2458,0x245c,0x2c18,0x2d00,0x2d04,0x3c08,0x3c0c,0x3c10,0x3c14,
        0x3c20,0x3c24,0x3c00,0x3c38,0x3c3c,0x26c,0x304,0x284,0x28c,0x294,0x29c,
        0x410,0x414,0x438,0x43c,0x464,0x470,0x474,0x478,0x47c,0x480,0x488,0x4a0,0x4a8,0x4b0,0x4b8,0x500,0x2010,0x2018,0x2014,0xc0c,0xc08,
        0x504,0x3000,0x2000,0x4c00,0x4800,0x2800,0x2c00,0x2400,0x1c00,0x1000,
        0x0c00,0x1800,0x1400,0x400,0x45c,0x468};
    for(unsigned i=0;i<sizeof(allowed)/sizeof(allowed[0]);i++)if(allowed[i]==r)return 1;
    return 0;
}
static int bcm_net_wr(void *arg,enum bcm_space space,unsigned reg,uint32_t v){
    struct bcm_net_context *n=arg;
    if(!bcm_net_owned(n))return 0;
    n->last_reg=reg;n->last_value=v;
    if(space==BCM_SRAM)return bcm_net_sram(n,reg,1,&v);
    if(space!=BCM_MMIO||!bcm_net_reg_allowed(reg))return 0;
    /* Reset and NVRAM registers inaccessible from the live engine phase. */
    if((reg==0x7020||reg==0x6894||reg==0x6804)&&
       (n->master||n->reset.state==BCM_RESET_READY))return 0;
    if(reg==0x6804&&v==0x20000083u)n->reset_issued=1;
    *(volatile uint32_t *)(n->c.mmio+reg)=v;__atomic_thread_fence(__ATOMIC_SEQ_CST);
    /* Reset invalidates the BAR; the reset transaction delays and restores
     * PCI without any further access until exact identity is verified. */
    return 1;
}
static void bcm_net_delay(void *arg,unsigned us){bcm_link_delay(&((struct bcm_net_context *)arg)->c,us);}
static int bcm_net_prepared(void *arg){
    struct bcm_net_context *n=arg;unsigned bad;uint32_t v;
    /* Proof of valid bootcode, NVRAM mailbox and valid programmed station
     * address substitutes for destructive or repeated EEPROM diagnostics. */
    return n->c.indirect&&bcm_net_isolated(n)&&
      bcm_dma_queues_idle(n,bcm_net_reset_guard,bcm_net_rd,&bad,&v)&&
      bcm_net_rd(n,BCM_MMIO,0x7020,&v)&&!(v&0xff00u)&&
      bcm_net_rd(n,BCM_SRAM,0xb50,&v)&&v==~0x4b657654u;
}
static int bcm_net_restore(void *arg){
    struct bcm_net_context *n=arg;struct bcm_link_context *c=&n->c;
    uint32_t v,actual,plan;
    if(!n->reset_issued||!bcm_net_identity(n)||!bcm_net_cfg_read(n,4,&v))return 0;
    uint16_t current=(uint16_t)v;
    /* Never allow bus mastering during restoration, even if unexpectedly set. */
    if(current&4u){
        (void)bcm_net_cfg16(n,4,current,(uint16_t)((current&~4u)|0x400u));return 0;
    }
    if(current!=n->isolated_cmd&&!bcm_net_cfg16(n,4,current,n->isolated_cmd))return 0;
    c->cmd=n->isolated_cmd;
    if(!bcm_net_cfg_read(n,0x0c,&v))return 0;
    if((uint16_t)v!=n->cache&&!bcm_net_cfg16(n,0x0c,(uint16_t)v,n->cache))return 0;
    if(!bcm_net_cfg_read(n,n->pcie,&v)||(v&255u)!=0x10u||
       !bcm_net_cfg_read(n,n->pcie+8,&v))return 0;
    /* Restore max payload, disable relaxed ordering/no-snoop without
     * replaying Device Status W1C bits. Keep all other negotiated fields. */
    uint16_t ctl=(uint16_t)((v&~0x08f0u)|(n->devctl&0x00e0u));
    if((uint16_t)v!=ctl&&!bcm_net_cfg16(n,n->pcie+8,(uint16_t)v,ctl))return 0;
    if(!bcm_link_cfg(c,0x68,0,0,0,&v)||!bcm_host_access_plan(v,&plan)||
       (plan&0x200u))return 0;
    if((v&~1u)!=plan&&!bcm_link_cfg(c,0x68,1,v,plan,&actual))return 0;
    if(!bcm_link_cfg(c,0x68,0,0,0,&actual)||(actual&~1u)!=plan)return 0;
    c->access.host_after=actual;c->access.sampled=1;
    /* A new nonzero register or SRAM selector after reset is not trusted. */
    return bcm_net_owned(n)&&bcm_net_reset_guard(n);
}
static int bcm_net_dma_control(struct bcm_net_context *n){
    uint32_t v;const struct pci_device *d=n->c.d;
    if(!bcm_net_isolated(n)||!bcm_net_cfg_read(n,n->pcie+8,&v))return 0;
    unsigned mps=(v>>5)&7u;if(mps>5)return 0;
    uint32_t next=0x76000000u|((mps?7u:3u)<<19);
    uint32_t addr=0x80000000u|((uint32_t)d->bus<<16)|((uint32_t)d->slot<<11)|
        ((uint32_t)d->function<<8)|0x6cu;
    uint64_t flags=bcm_cfg_irq_save();uint32_t saved=inl(0xcf8);
    outl(0xcf8,addr);int ok=inl(0xcf8)==addr&&inl(0xcfc)!=UINT32_MAX;
    if(ok){outl(0xcfc,next);ok=inl(0xcf8)==addr&&inl(0xcfc)==next;}
    outl(0xcf8,saved);ok=ok&&inl(0xcf8)==saved;bcm_cfg_irq_restore(flags);
    return ok&&bcm_net_isolated(n);
}
static int bcm_net_master(void *arg,int enable){
    struct bcm_net_context *n=arg;uint32_t v;
    /* Disable even if the session guard fails, but never write to a
     * changed endpoint. Enable only after reset, full RCB stage and idle. */
    if(!bcm_net_identity(n)||!bcm_net_cfg_read(n,4,&v))return 0;
    if(enable&&(!bcm_net_isolated(n)||n->reset.state!=BCM_RESET_READY||
       n->hw.state!=BCM_HW_STAGED||!n->arena||(uint16_t)v!=n->isolated_cmd))return 0;
    uint16_t current=(uint16_t)v,next=enable?(uint16_t)(current|4u):(uint16_t)((current&~4u)|0x400u);
    if(current!=next&&!bcm_net_cfg16(n,4,current,next))return 0;
    n->c.cmd=next;n->master=enable;
    return bcm_net_cfg_read(n,4,&v)&&(uint16_t)v==next;
}
/* Preserve the exact live-register failure before detach/rollback.
 * Refuse invalid MMIO even if its masked bits would otherwise match. */
static int bcm_net_live_reg(struct bcm_net_context *n,unsigned reg,uint32_t mask,uint32_t expected){
    uint32_t v=bcm_mmio(&n->c,reg);
    if(v!=UINT32_MAX&&(v&mask)==expected)return 1;
    n->last_reg=reg;n->last_value=v;return 0;
}
static int bcm_net_ready(void *arg){
    struct bcm_net_context *n=arg;
    if(!n->master||n->reset.state!=BCM_RESET_READY||!bcm_net_owned(n))return 0;
    /* Only existing session may use the queues, and mode/engine drift is
     * a fault. Do not use the link-only (all engines idle) predicate live. */
    static const unsigned regs[]={0x3c00,0x3000,0x2000,0x2800,0x2c00,
        0x2400,0x1c00,0x1000,0x0c00,0x1800,0x1400};
    for(unsigned i=0;i<sizeof(regs)/sizeof(regs[0]);i++){
        uint32_t v=bcm_mmio(&n->c,regs[i]);
        if(!bcm_hw_queue_mode_live(n->c.chip,regs[i],v)){
            n->last_reg=regs[i];n->last_value=v;return 0;
        }
    }
    return bcm_net_live_reg(n,0x4400,0x8000001fu,0x12u)&&
       bcm_net_live_reg(n,0x4404,4u,0)&& /* error; low MBUF can be transient live */
       bcm_net_live_reg(n,0x5c00,UINT32_MAX,0)&&
       bcm_net_live_reg(n,0x2448,UINT32_MAX,2u)&&
       bcm_net_live_reg(n,0x2440,UINT32_MAX,0)&&
       bcm_net_live_reg(n,0x2444,UINT32_MAX,0)&&
       bcm_net_live_reg(n,0x274,UINT32_MAX,0)&&
       bcm_net_live_reg(n,0x2450,UINT32_MAX,0)&&
       bcm_net_live_reg(n,0x2454,UINT32_MAX,(uint32_t)n->arena+offsetof(struct bcm_dma,rx))&&
       bcm_net_live_reg(n,0x2458,UINT32_MAX,BCM_STD_RCB_FLAGS)&&
       bcm_net_live_reg(n,0x245c,UINT32_MAX,0x6000)&&
       bcm_net_live_reg(n,0x3c00,0x183u,0x102u)&&
       bcm_net_live_reg(n,0x3c04,4u,0)&&
       bcm_net_live_reg(n,0x2c04,4u,0)&&
       bcm_net_live_reg(n,0x2404,0x10u,0)&&
       bcm_net_live_reg(n,0x3004,4u,0)&&
       bcm_net_live_reg(n,0x1404,4u,0)&&
       bcm_net_live_reg(n,0x1804,4u,0)&&
       bcm_net_live_reg(n,0x2004,8u,0)&&
       bcm_net_live_reg(n,0x45c,0x00c00173u,0x102u)&&
       bcm_net_live_reg(n,0x468,0x03ff07ffu,0x402u)&&
       bcm_net_live_reg(n,0x3c38,UINT32_MAX,0)&&
       bcm_net_live_reg(n,0x3c3c,UINT32_MAX,(uint32_t)n->arena+offsetof(struct bcm_dma,status))&&
       bcm_net_live_reg(n,0x4c00,0xe00007ffu,0x200003feu)&&
       bcm_net_live_reg(n,0x4800,0x39833bffu,0x000303feu)&&
       bcm_net_live_reg(n,0x4c04,0x3fcu,0)&&
       bcm_net_live_reg(n,0x4804,0x3fcu,0)&&
       bcm_net_live_reg(n,0x400,0x18e00001u,0x00e00000u)&&
       bcm_net_live_reg(n,0x6800,UINT32_MAX,BCM_GRC_LIVE_MODE);
}
static int bcm_net_snapshot(void *arg,uint32_t out[8]){
    struct bcm_net_context *n=arg;
    if(!bcm_net_ready(n))return 0;
    volatile uint32_t *status=((volatile struct bcm_dma *)(uintptr_t)n->arena)->status;
    for(unsigned attempt=0;attempt<16;attempt++){
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        for(unsigned i=0;i<8;i++)out[i]=status[i];
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        unsigned same=1;for(unsigned i=0;i<8;i++)if(out[i]!=status[i])same=0;
        if(same)return 1;
    }
    return 0;
}
static void bcm_net_record_failure(void *arg){
    struct bcm_net_context *n=arg;
    n->failed_reg=n->last_reg;n->failed_value=n->last_value;n->failure_recorded=1;
}
static struct bcm_run_io bcm_net_run_io={&bcm_net,bcm_net_owned,bcm_net_master,bcm_net_delay,bcm_net_record_failure};
static struct bcm_hw_io bcm_net_hw_io={&bcm_net,bcm_net_rd,bcm_net_wr,bcm_net_isolated,bcm_net_ready,bcm_net_snapshot};
int bcm_pci_net_open(struct network_link *link,struct bcm_net_result *r){
    if(!r||!link)return 0;
    *r=(struct bcm_net_result){0};
    struct bcm_net_context *n=&bcm_net;
    int reconnect=n->claimed;
    if(reconnect){
        if(!n->reconnect_allowed||n->opened||n->master||n->reconnects>=2){
            r->stage=BCM_NET_REBOOT;return 0;
        }
        /* Consume the authorization before any new hardware action. The
         * old DMA arena remains pinned, even if this new open fails. */
        struct bcm_link_context saved=n->c;unsigned attempts=n->reconnects+1;
        *n=(struct bcm_net_context){0};n->c=saved;n->claimed=1;n->reconnects=attempts;
    }
    if(!reconnect&&!bcm_link_session_valid){
        struct bcm_link_result lr;
        if(!bcm_pci_link_start(&lr)||!bcm_link_session_valid)return 0;
    }
    if(!reconnect)n->c=bcm_link_session;
    n->c.start=timer_ticks();
    n->isolated_cmd=n->c.cmd;
    uint64_t base;
    r->stage=BCM_NET_ISOLATION;
    if(n->c.chip!=0x57785100u||!bcm_probe_decode(n->c.cmd,n->c.bar,n->c.hi,&base)||
       !bcm_net_find_pcie(n))return 0;
    n->c.mmio=vm_mmio_map_bcm_run(base);
    if(!n->c.mmio)return 0;
    n->claimed=1;bcm_link_session_valid=0;
    if(!bcm_link_safe(&n->c)||!bcm_link_firmware(&n->c)||!bcm_link_safe(&n->c))goto bad;
    /* Preserve the bootcode-programmed unicast MAC across controller reset. */
    uint32_t hi=bcm_mmio(&n->c,0x410),lo=bcm_mmio(&n->c,0x414);
    uint8_t mac[6]={(uint8_t)(hi>>8),(uint8_t)hi,(uint8_t)(lo>>24),(uint8_t)(lo>>16),(uint8_t)(lo>>8),(uint8_t)lo};
    unsigned any=0;for(unsigned i=0;i<6;i++)any|=mac[i];
    if(!any||(mac[0]&1u)||hi==UINT32_MAX||lo==UINT32_MAX)goto bad;
    r->stage=BCM_NET_RESET;
    struct bcm_reset_io resetio={n,bcm_net_rd,bcm_net_wr,bcm_net_delay,bcm_net_prepared,bcm_net_restore,bcm_net_reset_guard};
    if(!bcm57785_reset(&n->reset,&resetio,n->c.chip)){
        r->reset_phase=bcm_reset_phase_name(n->reset.phase);goto bad;
    }
    r->reset_phase="POST-RESET FIRMWARE AND OWNERSHIP";
    if(!bcm_link_firmware(&n->c)||!bcm_link_safe(&n->c))goto bad;
    r->reset_phase=NULL;
    /* Core reset invalidates link configuration; initialize once on the
     * freshly reset controller, rather than doing repeated diagnostics. */
    r->stage=BCM_NET_LINK;
    struct bcm_control ctl={&n->c,bcm_link_read,bcm_link_write,bcm_link_delay,0};
    struct bcm_link_result lr;
    n->c.start=timer_ticks();
    if(!bcm_phy_start(&ctl,&lr)||!bcm_link_safe(&n->c)||!bcm_link_firmware(&n->c)||
       !bcm_link_safe(&n->c))goto bad;
    if(lr.stage!=BCM_LINK_UP&&(!bcm_phy_wait_link(&ctl,lr.raw_phy,20,&lr.link)||
       !lr.link.link_up||!lr.link.resolved))goto bad;
    r->stage=BCM_NET_MEMORY;
    unsigned pages=(sizeof(struct bcm_dma)+PMM_PAGE-1)/PMM_PAGE;
    n->arena=!reconnect&&bcm_physical_arena?bcm_physical_arena:pmm_alloc_contiguous(0x100000u,PMM_LOW_LIMIT,pages);
    if(!n->arena)goto bad;
    bcm_physical_arena=n->arena; /* pinned for remainder of boot */
    r->stage=BCM_NET_ENGINES;n->c.start=timer_ticks();
    if(!bcm_net_dma_control(n)||
       !bcm_hw_start(&n->hw,&bcm_net_hw_io,&bcm_net_run_io,
          (volatile struct bcm_dma *)(uintptr_t)n->arena,n->arena,n->c.chip,
          mac,lr.link.mbps,lr.link.full_duplex,link))goto bad;
    /* MAC counters are read-to-clear; discard pre-session sample. */
    struct bcm_mac_counters baseline;
    bcm_hw_mac_counters(&n->hw,&baseline);
    n->mac_baseline=baseline.valid;
    n->opened=1;n->c.start=timer_ticks();r->stage=BCM_NET_OPEN;r->mbps=lr.link.mbps;
    return 1;
bad:
    r->reg=n->c.detail.reason?n->c.detail.reg:(n->failure_recorded?n->failed_reg:n->last_reg);
    r->observed=n->c.detail.reason?n->c.detail.value:(n->failure_recorded?n->failed_value:n->last_value);
    if(r->stage==BCM_NET_ENGINES)r->dma_phase=n->hw.phase?n->hw.phase:"DMA CONTROL OR PREFLIGHT";
    /* If start was attempted, its own rollback cleared BME; verify again.
     * On reset/restore failure no retry or DMA memory reuse is permitted. */
    r->isolated=bcm_net_master(n,0);
    vm_mmio_bcm_run_unmap();n->c.mmio=NULL;
    return 0;
}
static void bcm_net_snapshot_fields(struct bcm_net_context *n,struct bcm_net_result *r){
    if(r){
        r->tx=n->hw.rings.tx_prod;r->tx_done=n->hw.rings.tx_cons;r->rx=n->hw.rings.ret_cons;
        r->rx_posted=n->hw.rings.rx_prod;r->rx_hw=n->hw.rings.rx_cons;
        r->ret_hw=n->hw.rings.ret_prod;r->rx_good=n->hw.rings.rx_delivered;
        r->rx_drop=n->hw.rings.rx_dropped;r->ring_fault=n->hw.rings.fault;
        r->tx_packets=n->hw.rings.tx_submitted;r->tx_completed=n->hw.rings.tx_completed;
        if(r->ring_fault){r->reg=n->last_reg;r->observed=n->last_value;}

    }
}
int bcm_pci_net_snapshot(struct bcm_net_result *r){
    struct bcm_net_context *n=&bcm_net;
    if(!r||!bcm_pci_net_service()||!bcm_rings_poll(&n->hw.rings))return 0;
    *r=(struct bcm_net_result){0};bcm_net_snapshot_fields(n,r);return 1;
}
int bcm_pci_net_close(struct bcm_net_result *r,int explicit_disconnect){
    struct bcm_net_context *n=&bcm_net;
    if(!n->opened)return 0;
    /* Final ordered status sampling before BME off, no new descriptors. */
    int healthy=n->hw.rings.active&&!n->hw.rings.fault&&bcm_net_ready(n);
    if(healthy){
        healthy=bcm_rings_poll(&n->hw.rings);
        /* Allow final already-posted TX, e.g. DHCP release, to finish.
         * No new descriptors are published, bounded by PIT and iteration. */
        if(explicit_disconnect)for(unsigned i=0;healthy&&i<10&&
             n->hw.rings.tx_submitted!=n->hw.rings.tx_completed;i++){
            bcm_net_delay(n,100);healthy=bcm_rings_poll(&n->hw.rings);
        }
    }
    int drained=healthy&&!n->hw.rings.fault&&n->hw.rings.tx_submitted==n->hw.rings.tx_completed;
    if(r){bcm_net_snapshot_fields(n,r);bcm_hw_mac_counters(&n->hw,&r->mac);r->mac.valid&=n->mac_baseline;}
    int ok=bcm_hw_stop(&n->hw,&bcm_net_run_io);
    /* Even on failed engine readback retry only the PCI isolation write,
     * never release or reuse descriptors. */
    int isolated=bcm_net_master(n,0);
    /* Only an explicitly requested clean stop can authorize a new reset.
     * Exact PCI identity/command, no pending PCIe traffic and full idle
     * ownership remain mandatory; a fresh pinned arena is used next time. */
    int idle=ok&&isolated&&drained&&bcm_link_safe(&n->c);
    n->reconnect_allowed=bcm_reconnect_permitted(explicit_disconnect,drained,ok,isolated,idle,n->reconnects);
    if(r){r->isolated=isolated;r->reconnect_allowed=n->reconnect_allowed;}
    n->opened=0;vm_mmio_bcm_run_unmap();n->c.mmio=NULL;
    return ok&&isolated;
}

/* Renew the bounded ownership interval only after all live guards pass.
 * This is called by the serialized kernel service pump, not an IRQ.
 * A stale or broken mapping/ownership does not get a fresh interval. */
int bcm_pci_net_service(void){
    struct bcm_net_context *n=&bcm_net;
    if(!n->opened||n->hw.rings.fault||!bcm_net_ready(n))return 0;
    n->c.start=timer_ticks();return 1;
}
int bcm_pci_net_emergency_isolate(void){
    struct bcm_net_context *n=&bcm_net;
    if(!n->claimed||!n->master)return 1;
    /* Panic/interrupt-disabled path: no delays, no MMIO, no arena release. */
    bcm_hw_quarantine(&n->hw);
    return bcm_net_master(n,0);
}
