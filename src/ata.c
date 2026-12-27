#include "ata.h"
#include "pci.h"
#include "devices.h"
#include <stddef.h>
#define BSY 0x80
#define DRQ 0x08
#define ERR 0x01
#define DF 0x20
static struct ata_disk disks[4];
static unsigned count;
static uint8_t inb(uint16_t p){uint8_t v;__asm__ volatile("inb %1,%0":"=a"(v):"Nd"(p));return v;}
static uint16_t inw(uint16_t p){uint16_t v;__asm__ volatile("inw %1,%0":"=a"(v):"Nd"(p));return v;}
static void outb(uint16_t p,uint8_t v){__asm__ volatile("outb %0,%1"::"a"(v),"Nd"(p));}
static void delay400(uint16_t ctl){for(unsigned i=0;i<4;i++)(void)inb(ctl);}
/* Two independent timeout bounds, even if timer interrupts cease. No reset. */
static int wait_status(uint16_t ctl,int want_drq,int check_error){
    uint64_t start=timer_ticks();
    for(unsigned n=0;n<2000000;n++){
        uint8_t st=inb(ctl);
        if(st==0xff||st==0)return 0;
        if(!(st&BSY)){
            if(check_error&&(st&(ERR|DF)))return 0;
            if(!!(st&DRQ)==!!want_drq)return 1;
        }
        if(timer_ticks()-start>=200)return 0;
        __asm__ volatile("pause");
    }
    return 0;
}
static int select_drive(uint16_t io,uint16_t ctl,unsigned drive,int lba){
    /* Don't select another device while the current one is transferring. */
    uint8_t st=inb(ctl);
    if(st==0xff)return 0;
    if(st!=0&&!wait_status(ctl,0,0))return 0;
    outb(ctl,2); /* nIEN: use polling, not an unhandled IRQ. No reset. */
    outb(io+6,(uint8_t)((lba?0xe0:0xa0)|(drive<<4)));
    delay400(ctl);
    return wait_status(ctl,0,0);
}
static int identify(uint16_t io,uint16_t ctl,unsigned drive,struct ata_disk *d){
    if(!select_drive(io,ctl,drive,0))return 0;
    outb(io+2,0);outb(io+3,0);outb(io+4,0);outb(io+5,0);
    outb(io+7,0xec); /* IDENTIFY DEVICE, no media write. */
    delay400(ctl);
    if(!wait_status(ctl,1,1))return 0;
    if(inb(io+4)||inb(io+5))return 0; /* ATAPI/non-ATA signature. */
    uint16_t words[256];for(unsigned i=0;i<256;i++)words[i]=inw(io);
    delay400(ctl);
    if(!wait_status(ctl,0,1)||(words[0]&0x8000)||!(words[49]&(1u<<9)))return 0;
    /* Only 512-byte logical sectors supported. */
    if((words[106]&0xc000)==0x4000&&(words[106]&(1u<<12)))return 0;
    uint64_t sectors=(uint32_t)words[60]|((uint32_t)words[61]<<16);
    if((words[83]&0xc400)==0x4400){
        uint64_t n=(uint64_t)words[100]|((uint64_t)words[101]<<16)|
                   ((uint64_t)words[102]<<32)|((uint64_t)words[103]<<48);
        if(n&&n<=UINT64_C(0x1000000000000))sectors=n;
    }
    if(!sectors)return 0;
    d->io=io;d->control=ctl;d->drive=drive;d->sectors=sectors;
    for(unsigned i=0;i<40;i++){
        unsigned shift=(i&1)?0:8;uint8_t c=words[27+i/2]>>shift;
        d->model[i]=c>=32&&c<127?(char)c:'?';
    }
    d->model[40]=0;
    for(unsigned i=40;i&&d->model[i-1]==' ';i--)d->model[i-1]=0;
    return 1;
}
unsigned ata_probe(void){
    count=0;
    unsigned channels=0;
    for(unsigned i=0;i<pci_count();i++){
        const struct pci_device *p=pci_get(i);
        if(p->class_code!=1||p->subclass!=1||!(p->command&1))continue;
        if(!(p->interface&1))channels|=1;
        if(!(p->interface&4))channels|=2;
    }
    for(unsigned ch=0;ch<2;ch++)if(channels&(1u<<ch)){
        uint16_t io=ch?0x170:0x1f0,ctl=ch?0x376:0x3f6;
        for(unsigned drive=0;drive<2;drive++)if(identify(io,ctl,drive,&disks[count]))count++;
    }
    return count;
}
const struct ata_disk *ata_get(unsigned index){return index<count?&disks[index]:NULL;}
int ata_read(const struct ata_disk *d,uint64_t lba,uint8_t sector[512]){
    if(!d||lba>=d->sectors||lba>=UINT64_C(0x10000000)||!select_drive(d->io,d->control,d->drive,1))return 0;
    uint16_t io=d->io,ctl=d->control;
    outb(io+6,(uint8_t)(0xe0|(d->drive<<4)|((lba>>24)&15)));delay400(ctl);
    outb(io+2,1);outb(io+3,(uint8_t)lba);outb(io+4,(uint8_t)(lba>>8));outb(io+5,(uint8_t)(lba>>16));
    outb(io+7,0x20); /* READ SECTORS, LBA28, one sector only. */
    delay400(ctl);
    if(!wait_status(ctl,1,1))return 0;
    for(unsigned i=0;i<256;i++){
        uint16_t w=inw(io);sector[2*i]=(uint8_t)w;sector[2*i+1]=(uint8_t)(w>>8);
    }
    delay400(ctl);return wait_status(ctl,0,1);
}

int ata_read0(const struct ata_disk *d,uint8_t sector[512]){return ata_read(d,0,sector);}
