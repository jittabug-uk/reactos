/* QEMU-only experimental adapter. The shell gates access using TCG CPUID.
 * DMA buffers are part of the reserved, identity-mapped low kernel image.
 * Even on failed shutdown they are never freed or repurposed. */
#include "rtl8139.h"
#include "pci.h"
#include "devices.h"
static volatile uint8_t rx[RTL_RX_STORAGE] __attribute__((aligned(4096)));
static volatile uint8_t tx[RTL_TX_STORAGE] __attribute__((aligned(4096)));
static struct rtl8139 device;
static unsigned pci_index;
static uint16_t io_base;
static int opened, quarantined;
static const char *status="NOT STARTED";
const char *rtl8139_pci_status(void){return status;}
static uint32_t port_read(void *ctx,unsigned reg,unsigned width){
    uint16_t p=(uint16_t)(*(uint16_t *)ctx+reg);
    if(width==1){uint8_t v;__asm__ volatile("inb %1,%0":"=a"(v):"Nd"(p));return v;}
    if(width==2){uint16_t v;__asm__ volatile("inw %1,%0":"=a"(v):"Nd"(p));return v;}
    uint32_t v;__asm__ volatile("inl %1,%0":"=a"(v):"Nd"(p));return v;
}
static void port_write(void *ctx,unsigned reg,unsigned width,uint32_t v){
    uint16_t p=(uint16_t)(*(uint16_t *)ctx+reg);
    if(width==1)__asm__ volatile("outb %0,%1"::"a"((uint8_t)v),"Nd"(p):"memory");
    else if(width==2)__asm__ volatile("outw %0,%1"::"a"((uint16_t)v),"Nd"(p):"memory");
    else __asm__ volatile("outl %0,%1"::"a"(v),"Nd"(p):"memory");
}
static uint32_t now(void *ctx){(void)ctx;return (uint32_t)(timer_ticks()*10);}
int rtl8139_pci_close(void){
    if(!opened)return !quarantined;
    int stopped=rtl8139_stop(&device);
    int disabled=pci_rtl8139_master(pci_index,0);
    opened=0;
    if(!stopped||!disabled){quarantined=1;status="DMA SHUTDOWN FAILED; QUARANTINED UNTIL REBOOT";return 0;}
    status="STOPPED; PCI BUS MASTER DISABLED";return 1;
}
int rtl8139_pci_open(struct network_link *link){
    if(!link||opened||quarantined)return 0;
    for(unsigned i=0;i<pci_count();i++){
        const struct pci_device *p=pci_get(i);
        if(p->vendor!=0x10ec||p->device_id!=0x8139||p->class_code!=2||p->subclass!=0||p->header)continue;
        uint32_t base=p->bar0&~3u;
        if(!(p->bar0&1)||!base||base>0xff00||base<0x1000||(base&255)){status="INVALID RTL8139 I/O BAR";return 0;}
        uintptr_t r=(uintptr_t)rx,t=(uintptr_t)tx;
        if(r>UINT32_MAX-RTL_RX_STORAGE||t>UINT32_MAX-RTL_TX_STORAGE){status="INVALID LOW DMA ADDRESS";return 0;}
        io_base=(uint16_t)base;pci_index=i;
        /* Do not turn on bus mastering until RX/TX have been reset and
           the DMA targets have been set up. */
        if(!pci_rtl8139_master(i,0)){status="PCI BUS MASTER DISABLE FAILED";return 0;}
        struct rtl_io ops={&io_base,port_read,port_write,now};
        opened=1;
        if(!rtl8139_start(&device,&ops,rx,(uint32_t)r,tx,(uint32_t)t,link)||
           !pci_rtl8139_master(i,1)){
            int ok=rtl8139_pci_close();
            if(ok)status="RTL8139 INITIALIZATION FAILED";
            return 0;
        }
        status="RTL8139 READY";return 1;
    }
    status="NO RTL8139 VIRTUAL ADAPTER";return 0;
}
