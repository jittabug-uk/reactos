#include "pci.h"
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
