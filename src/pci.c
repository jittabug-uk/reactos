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
                .bar5=(header&0x7f)==0?config(b,s,f,0x24):0
            };
        }
    }
}
unsigned pci_total(void){return total;}
unsigned pci_count(void){return count;}
const struct pci_device *pci_get(unsigned index){return index<count?&devices[index]:NULL;}
