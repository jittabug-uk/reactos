/* Independent, deliberately polled EHCI high-speed transport.
 * EHCI 1.0 sections 2, 3.5, 3.6, 4.9-4.10 and USB MSC BOT.
 * One high-speed hub tier; no split transactions, xHCI, HID or storage writes.
 * Explicit scan only. All DMA uses permanently reserved low kernel RAM. */
#include "usb.h"
#include "usb-hub.h"
#include "pci.h"
#include "memory.h"
#include "devices.h"
#include <stddef.h>
#define RUN 1u
#define RESET 2u
#define ASYNC (1u<<5)
#define HALTED (1u<<12)
#define ASS (1u<<15)
#define ACTIVE 0x80u
#define QERR 0x7cu
#define T 1u
#define PORT_RW (1u<<12|1u<<8|1u<<7|1u<<6|1u<<2|1u<<13)
static volatile uint32_t qh[32] __attribute__((aligned(128)));
static volatile uint32_t td[3][16] __attribute__((aligned(64)));
static volatile uint8_t buf[4096] __attribute__((aligned(4096)));
static volatile uint8_t setup[4096] __attribute__((aligned(4096)));
static uint64_t framebuffer,fb_size,capacity;
static unsigned chosen,port,ep_in,ep_out,mp_in,mp_out,tog_in,tog_out,address;
static uint32_t tag;
static unsigned hub_port,child_address;
static int quarantine,owned;
static const char *reason="USB STORAGE NOT SCANNED";
static volatile uint8_t *op;
static uint32_t portoff(void){return 0x44+port*4;}
static uint32_t rd(unsigned off){return *(volatile uint32_t *)(op+off);}
static void wr(unsigned off,uint32_t v){*(volatile uint32_t *)(op+off)=v;}
static void fence(void){__asm__ volatile("mfence":::"memory");}
static uint32_t phys(const volatile void *p){return (uint32_t)(uintptr_t)p;}
static int wait(unsigned off,uint32_t mask,uint32_t want,unsigned ticks){
    uint64_t start=timer_ticks();
    for(unsigned i=0;i<20000000;i++){
        if((rd(off)&mask)==want)return 1;
        if(timer_ticks()-start>=ticks)break;
        __asm__ volatile("pause");
    }return 0;
}
static int delay(unsigned ticks){
    uint64_t start=timer_ticks();
    for(unsigned i=0;i<100000000;i++){
        if(timer_ticks()-start>=ticks)return 1;
        __asm__ volatile("pause");
    }return 0;
}
void usb_set_framebuffer(uint64_t b,uint64_t n){framebuffer=b;fb_size=n;}
const char *usb_status(void){return reason;}
uint64_t usb_sectors(void){return capacity;}
unsigned usb_controller_count(void){
    unsigned n=0;
    for(unsigned i=0;i<pci_count();i++){const struct pci_device *d=pci_get(i);if(d->class_code==12&&d->subclass==3)n++;}
    return n;
}
static volatile uint8_t *map(unsigned index){
    const struct pci_device *d=pci_get(index);
    if(!d||d->header||d->class_code!=12||d->subclass!=3||d->interface!=0x20||
       (d->bar0&7)||!(pci_usb_read(index,4)&2))return NULL;
    uint64_t b=d->bar0&~15u;
    uint64_t start=b&~UINT64_C(4095),end=(b+4096+4095)&~UINT64_C(4095);
    if(!b||(fb_size&&framebuffer<end&&start<framebuffer+fb_size))return NULL;
    volatile uint8_t *h=vm_mmio_map_rw(b,4096);
    if(!h)return NULL;
    unsigned len=h[0];if(len<0x10||len>0x80||(len&3)||h[3]!=1){vm_mmio_unmap();return NULL;}
    op=h+len;return h;
}
static int handoff(unsigned index,uint32_t cap){
    unsigned off=(cap>>8)&255;
    /* Bound traversal; reject cycles or malformed capability pointers. */
    for(unsigned i=0;off&&i<32;i++){
        if(off<0x40||off>0xf8||(off&3))return 0;
        uint32_t v=pci_usb_read(index,off);
        if(v==UINT32_MAX)return 0;
        if((v&255)==1){
            if(!pci_usb_write(index,off,v|(1u<<24)))return 0;
            uint64_t start=timer_ticks();unsigned j=0;
            for(;j<1000000;j++){
                v=pci_usb_read(index,off);
                if((v&0x01010000u)==0x01000000u)break;
                if(timer_ticks()-start>=200)return 0;
            }
            if(j==1000000)return 0;
            /* Disable EHCI legacy SMI enables after BIOS relinquishes ownership. */
            if(!pci_usb_write(index,off+4,0))return 0;
            return 1;
        }
        off=(v>>8)&255;
    }
    return off==0;
}
static int stop_async(void){
    wr(0,rd(0)&~ASYNC);
    if(!wait(4,ASS,0,100)){
        wr(0,rd(0)&~RUN);
        if(!wait(4,HALTED,HALTED,100)){quarantine=1;reason="USB DMA QUARANTINED UNTIL REBOOT";}
        else reason="USB ASYNC STOP FAILED";
        capacity=0;return 0;
    }return 1;
}
static void make_td(unsigned i,unsigned pid,unsigned length,unsigned toggle,const volatile void *data,uint32_t next,uint32_t alt){
    for(unsigned j=0;j<16;j++)td[i][j]=0;
    td[i][0]=next;td[i][1]=alt;
    td[i][2]=(toggle<<31)|(length<<16)|(3u<<10)|(pid<<8)|ACTIVE;
    if(length)td[i][3]=phys(data);
}
static int schedule(unsigned ep,unsigned mps,unsigned last){
    if(quarantine||!stop_async())return 0;
    if((rd(portoff())&5)!=5){reason="USB DEVICE DISCONNECTED";capacity=0;return 0;}
    for(unsigned j=0;j<32;j++)qh[j]=0;
    qh[0]=phys(qh)|2;
    qh[1]=(4u<<28)|(mps<<16)|(1u<<15)|(1u<<14)|(2u<<12)|(ep<<8)|address;
    qh[2]=1u<<30;qh[4]=phys(td[0]);qh[5]=T;
    wr(4,0x3f);wr(0x18,phys(qh));fence();
    wr(0,rd(0)|ASYNC);
    unsigned i;uint64_t start=timer_ticks();int ok=0;
    for(i=0;i<20000000;i++){
        if((rd(portoff())&5)!=5||(rd(4)&0x10))break;
        int error=0;
        for(unsigned j=0;j<=last;j++)if(td[j][2]&QERR)error=1;
        if(error)break;
        if(!(td[last][2]&ACTIVE)){ok=1;break;}
        if(timer_ticks()-start>=200)break;
        __asm__ volatile("pause");
    }
    if(!stop_async())return 0;
    fence();
    if(!ok){reason="USB TRANSFER TIMEOUT OR ERROR";return 0;}
    return 1;
}
static int control(unsigned rt,unsigned req,unsigned value,unsigned index,unsigned len,unsigned *got){
    if(quarantine||len>sizeof(buf))return 0;
    setup[0]=(uint8_t)rt;setup[1]=(uint8_t)req;setup[2]=(uint8_t)value;setup[3]=(uint8_t)(value>>8);
    setup[4]=(uint8_t)index;setup[5]=(uint8_t)(index>>8);setup[6]=(uint8_t)len;setup[7]=(uint8_t)(len>>8);
    int in=(rt&128)!=0;
    unsigned last=len?2:1;
    make_td(0,2,8,0,setup,phys(td[1]),T);
    if(len)make_td(1,in?1:0,len,1,buf,phys(td[2]),phys(td[2]));
    make_td(last,in?0:1,0,1,buf,T,T);
    if(!schedule(0,64,last))return 0;
    if(td[0][2]&(ACTIVE|QERR|0x7fff0000u))return 0;
    if(len){
        unsigned remain=(td[1][2]>>16)&0x7fff;
        if(remain>len||(td[1][2]&(ACTIVE|QERR)))return 0;
        if(got)*got=len-remain;
    }else if(got)*got=0;
    return 1;
}
static int bulk(int in,unsigned len){
    unsigned ep=in?ep_in:ep_out,mps=in?mp_in:mp_out,*tog=in?&tog_in:&tog_out;
    if(quarantine||!ep||!len||len>sizeof(buf))return 0;
    make_td(0,in?1:0,len,*tog,buf,T,T);
    if(!schedule(ep,mps,0)||((td[0][2]>>16)&0x7fff)){reason="USB BULK SHORT OR FAILED";return 0;}
    *tog^=((len+mps-1)/mps)&1;
    return 1;
}
static void le32(unsigned off,uint32_t v){for(unsigned i=0;i<4;i++)buf[off+i]=(uint8_t)(v>>(i*8));}
static uint32_t get32(unsigned off){uint32_t v=0;for(unsigned i=0;i<4;i++)v|=(uint32_t)buf[off+i]<<(8*i);return v;}
static uint32_t be32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
/* All allowed SCSI commands transfer device-to-host data, if any.
 * BOT CBW is an OUT USB transaction but never a medium write. */
static int scsi(const uint8_t *cdb,unsigned cdb_len,unsigned n,uint8_t *out){
    if(quarantine)return 0;
    if(!((cdb[0]==0x00&&!n&&cdb_len==6)||(cdb[0]==0x03&&n==18&&cdb_len==6)||
         (cdb[0]==0x12&&n==36&&cdb_len==6)||(cdb[0]==0x25&&n==8&&cdb_len==10)||
         (cdb[0]==0x28&&n==512&&cdb_len==10))||(n&&!out))return 0;
    for(unsigned i=0;i<31;i++)buf[i]=0;
    le32(0,0x43425355);le32(4,++tag);le32(8,n);
    buf[12]=n?128:0;buf[14]=(uint8_t)cdb_len;
    for(unsigned i=0;i<cdb_len;i++)buf[15+i]=cdb[i];
    if(!bulk(0,31))return 0;
    if(n){if(!bulk(1,n))return 0;for(unsigned i=0;i<n;i++)out[i]=buf[i];}
    if(!bulk(1,13)||get32(0)!=0x53425355||get32(4)!=tag||get32(8)||buf[12]){
        reason="USB SCSI COMMAND FAILED";return 0;
    }
    return 1;
}
static int enumerate(unsigned target,int allow_hub);
static int hub_control(void *ctx,unsigned rt,unsigned req,unsigned value,unsigned index,unsigned len,uint8_t *out,unsigned *got){
    (void)ctx;address=1;unsigned n=0;
    if(!control(rt,req,value,index,len,&n)||n>len)return 0;
    if(out)for(unsigned j=0;j<n;j++)out[j]=buf[j];
    if(got)*got=n;
    return 1;
}
static int hub_delay(void *ctx,unsigned ticks){(void)ctx;return delay(ticks);}
static int hub_probe(void *ctx,unsigned target){
    (void)ctx;int ok=enumerate(target,0);
    return quarantine?-1:ok;
}
static const struct usb_hub_ops hub_ops={hub_control,hub_delay,hub_probe,NULL};
static int enumerate(unsigned target,int allow_hub){
    unsigned got;
    address=0;ep_in=ep_out=0;tog_in=tog_out=0;tag=0;
    if(!control(0x80,6,0x100,0,18,&got)||got!=18||buf[0]!=18||buf[1]!=1||buf[7]!=64){reason="USB DEVICE DESCRIPTOR FAILED";return 0;}
    unsigned device_class=buf[4];
    if(!control(0,5,target,0,0,NULL)||!delay(3)){reason="USB SET ADDRESS FAILED";return 0;}
    address=target;
    if(!control(0x80,6,0x200,0,9,&got)||got!=9||buf[1]!=2){reason="USB CONFIG HEADER FAILED";return 0;}
    unsigned len=buf[2]|(unsigned)buf[3]<<8;
    if(len<9||len>sizeof(buf)||!control(0x80,6,0x200,0,len,&got)||got!=len){reason="USB CONFIG DESCRIPTOR FAILED";return 0;}
    unsigned cfg=buf[5],match=0,hub_interface=0;
    if(!cfg)return 0;
    for(unsigned off=0;off<len;){
        unsigned size=buf[off],type=off+1<len?buf[off+1]:0;
        if(size<2||size>len-off)return 0;
        if(type==4){
            if(ep_in&&ep_out)break;
            ep_in=ep_out=0;
            if(size>=9&&buf[off+3]==0&&buf[off+5]==9)hub_interface=1;
            match=size>=9&&buf[off+3]==0&&buf[off+5]==8&&buf[off+6]==6&&buf[off+7]==0x50;
        }
        if(type==5&&match&&size>=7&&(buf[off+3]&3)==2){
            unsigned ep=buf[off+2],mps=buf[off+4]|(unsigned)buf[off+5]<<8;
            if((ep&0x70)||!(ep&15)||mps!=512)return 0;
            if(ep&128){ep_in=ep&15;mp_in=mps;}else{ep_out=ep&15;mp_out=mps;}
        }
        off+=size;
    }
    if(device_class==9){
        if(!allow_hub||!hub_interface){reason="USB NESTED OR UNSUPPORTED HUB";return 0;}
        if(!control(0,9,cfg,0,0,NULL)||!delay(10)){reason="USB HUB CONFIGURATION FAILED";return 0;}
        hub_port=usb_hub_find(&hub_ops);
        if(!hub_port){capacity=0;if(!quarantine)reason="USB HUB: NO SUPPORTED HIGH SPEED BOT CHILD";return 0;}
        child_address=hub_port+1;address=child_address;
        return 1;
    }
    if(!ep_in||!ep_out){reason="USB DEVICE NOT SUPPORTED BOT STORAGE";return 0;}
    if(!control(0,9,cfg,0,0,NULL)||!delay(10)){reason="USB SET CONFIGURATION FAILED";return 0;}
    uint8_t inquiry[6]={0x12,0,0,0,36,0},out[36],ready[6]={0},sense[6]={3,0,0,0,18,0},cap[10]={0x25};
    if(!scsi(inquiry,6,36,out)||(out[0]&31)!=0){reason="USB INQUIRY FAILED OR NOT DIRECT ACCESS";return 0;}
    int ok=0;
    for(unsigned i=0;i<4;i++){
        if(scsi(ready,6,0,NULL)){ok=1;break;}
        if(!scsi(sense,6,18,out)||!delay(25))break;
    }
    if(!ok||!scsi(cap,10,8,out)||be32(out+4)!=512||be32(out)==UINT32_MAX){
        reason="USB CAPACITY UNAVAILABLE OR NOT 512 BYTE SECTORS";return 0;
    }
    capacity=(uint64_t)be32(out)+1;
    return 1;
}
static int init(unsigned i,volatile uint8_t *h){
    uint32_t hcs=*(volatile uint32_t *)(h+4),hcc=*(volatile uint32_t *)(h+8);
    unsigned ports=hcs&15;
    if(!ports||hcs==UINT32_MAX||hcc==UINT32_MAX||!handoff(i,hcc)){reason="USB BIOS HANDOFF FAILED";return 0;}
    owned=1;
    /* Stop firmware schedules before enabling our DMA. Reset only on explicit scan. */
    wr(0,rd(0)&~RUN);
    if(!wait(4,HALTED,HALTED,100)){reason="USB CONTROLLER HALT FAILED";return 0;}
    wr(0,RESET);
    if(!wait(0,RESET,0,100)||!pci_usb_enable_master(i)){reason="USB CONTROLLER RESET OR BUS MASTER FAILED";return 0;}
    wr(8,0);wr(4,0x3f);if(hcc&1)wr(0x10,0);
    wr(0,8u<<16|RUN);
    if(!wait(4,HALTED,0,100)){reason="USB CONTROLLER START FAILED";return 0;}
    wr(0x40,1);
    if(hcs&(1u<<4))for(port=0;port<ports;port++)wr(portoff(),(rd(portoff())&PORT_RW)|(1u<<12));
    if(!delay(20))return 0;
    for(port=0;port<ports;port++){
        uint32_t p=rd(portoff());
        if(!(p&1)||(p&(1u<<13)))continue;
        /* No companion/low-speed route. Only root high-speed links supported. */
        wr(portoff(),((p&PORT_RW)&~4u)|(1u<<8));
        if(!delay(6))return 0;
        wr(portoff(),(rd(portoff())&PORT_RW)&~(1u<<8));
        if(!wait(portoff(),1u<<8,0,20)||!delay(3)||(rd(portoff())&5)!=5)continue;
        hub_port=0;child_address=0;
        if(enumerate(1,1))return 1;
        if(quarantine)return 0;
        /* Disable failed port before using address 1 on another port. */
        wr(portoff(),(rd(portoff())&PORT_RW)&~4u);
    }
    return 0;
}
int usb_scan(void){
    if(quarantine)return 0;
    capacity=0;reason="NO SUPPORTED EHCI MASS STORAGE";
    for(unsigned i=0;i<pci_count();i++){
        volatile uint8_t *h=map(i);
        if(!h)continue;
        owned=0;
        if(init(i,h)){
            chosen=i;reason=hub_port?"USB HUB HIGH SPEED BOT STORAGE READY (READ ONLY)":"USB HIGH SPEED BOT STORAGE READY (READ ONLY)";vm_mmio_unmap();op=NULL;return 1;
        }
        if(owned&&!quarantine){
            wr(0,rd(0)&~(RUN|ASYNC));
            if(!wait(4,HALTED,HALTED,100)){quarantine=1;reason="USB DMA QUARANTINED UNTIL REBOOT";}
        }
        vm_mmio_unmap();op=NULL;if(quarantine)break;
    }return 0;
}
int usb_read(uint64_t lba,uint8_t data[512]){
    if(quarantine||!capacity||lba>=capacity||!data)return 0;
    if(!map(chosen)){capacity=0;reason="USB CONTROLLER NOT MAPPABLE";return 0;}
    if(hub_port){
        if(!usb_hub_port_live(&hub_ops,hub_port)){
            capacity=0;if(!quarantine)reason="USB HUB CHILD DISCONNECTED OR CHANGED";
            vm_mmio_unmap();op=NULL;return 0;
        }
        address=child_address;
    }
    uint8_t cdb[10]={0x28,0,(uint8_t)(lba>>24),(uint8_t)(lba>>16),(uint8_t)(lba>>8),(uint8_t)lba,0,0,1,0};
    int ok=scsi(cdb,10,512,data);
    vm_mmio_unmap();op=NULL;
    if(!ok)capacity=0;
    return ok;
}
