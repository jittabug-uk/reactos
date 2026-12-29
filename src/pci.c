#include "pci.h"
#include "bcm57785-control.h"
#include "bcm57785-reset.h"
#include "ar9287-eeprom.h"
#include "memory.h"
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
    for(unsigned i=0;i<count;i++){
        const struct pci_device *d=&devices[i];
        if(d->vendor!=0x14e4||d->device_id!=0x16b5||d->class_code!=2||
           d->subclass||d->header)continue;
        unsigned b=d->bus,s=d->slot,f=d->function;
        uint32_t id=config(b,s,f,0),cmd=config(b,s,f,4),cls=config(b,s,f,8);
        uint32_t bar0=config(b,s,f,0x10),bar1=config(b,s,f,0x14);
        uint64_t base;
        if(id!=0x16b514e4u||cls>>16!=0x0200u||bar0!=d->bar0||
           !bcm_probe_decode(cmd,bar0,bar1,&base))return 0;
        if(!passive_d0(b,s,f,cmd))return 0;
        volatile uint8_t *mmio=vm_mmio_map(base,4096);
        if(!mmio)return 0;
        struct bcm_probe p={.bar=base,.revision=(uint8_t)cls,
            .subsystem=config(b,s,f,0x2c),.asic_raw=config(b,s,f,0xfc)};
        p.asic_known=bcm57785_chip_id(config(b,s,f,0x68),p.asic_raw,&p.asic_id);
        struct bcm_control c={.ctx=(void *)(uintptr_t)mmio,.read=bcm_passive_reg};
        int ok=bcm_probe_read(&c,&p);
        vm_mmio_unmap();
        if(ok)*out=p;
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
