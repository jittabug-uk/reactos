/* Original polled, read-only AHCI 1.x transport. No reset, NCQ, ATAPI,
 * power-state changes, media writes or new PCI bus-master enables.
 */
#include "ahci.h"
#include "pci.h"
#include "memory.h"
#include "devices.h"
#include <stddef.h>
#define AHCI_AE (1u<<31)
#define ST 1u
#define FRE (1u<<4)
#define FR (1u<<14)
#define CR (1u<<15)
#define ATA_SIG 0x00000101u
#define ERRORS 0x7d000000u
#define MAX_DISKS 16
/* DMA storage is in kernel-reserved low physical RAM. If an engine cannot
 * be stopped, quarantine these buffers for the remainder of this boot.
 */
static volatile uint32_t cl[256] __attribute__((aligned(1024)));
static volatile uint8_t rfis[256] __attribute__((aligned(256)));
static volatile uint32_t table[36] __attribute__((aligned(128)));
static volatile uint8_t payload[512] __attribute__((aligned(512)));
static struct ahci_disk disks[MAX_DISKS];
static struct ahci_diag diag;
static unsigned count;
static int quarantined;
static uint64_t fb_base,fb_size;
static uint32_t rd(volatile uint8_t *b,unsigned o){return *(volatile uint32_t *)(b+o);}
static void wr(volatile uint8_t *b,unsigned o,uint32_t v){*(volatile uint32_t *)(b+o)=v;}
static void fence(void){__asm__ volatile("mfence":::"memory");}
static int wait_bits(volatile uint8_t *b,unsigned o,uint32_t mask,uint32_t value,unsigned ticks){
    uint64_t start=timer_ticks();
    for(unsigned n=0;n<10000000;n++){
        if((rd(b,o)&mask)==value)return 1;
        if(timer_ticks()-start>=ticks)return 0;
        __asm__ volatile("pause");
    }
    return 0;
}
static void fail(const char *why,volatile uint8_t *p){
    diag.reason=why;
    if(p){diag.tfd=rd(p,0x20);diag.is=rd(p,0x10);diag.ci=rd(p,0x38);diag.cmd=rd(p,0x18);}
}
void ahci_set_framebuffer(uint64_t base,uint64_t size){fb_base=base;fb_size=size;}
const struct ahci_diag *ahci_diagnostic(void){return &diag;}
static volatile uint8_t *controller_map(unsigned index){
    const struct pci_device *d=pci_get(index);
    uint64_t base=d->bar5&~15u;
    if(d->header||d->class_code!=1||d->subclass!=6||d->interface!=1||
       (d->command&6)!=6||!base||(d->bar5&7)||d->bar5==UINT32_MAX){
        fail("AHCI BAR OR MEMORY/BUS MASTER NOT ENABLED",NULL);return NULL;
    }
    /* Page-rounded check prevents altering cache type of the active display. */
    uint64_t start=base&~UINT64_C(4095),end=(base+0x1100+4095)&~UINT64_C(4095);
    if(fb_size&&fb_base<end&&start<fb_base+fb_size){fail("AHCI BAR OVERLAPS FRAMEBUFFER",NULL);return NULL;}
    volatile uint8_t *h=vm_mmio_map_rw(base,0x1100);
    if(!h){fail("AHCI BAR NOT SAFELY MAPPABLE",NULL);return NULL;}
    uint32_t ghc=rd(h,4),cap=rd(h,0);
    if(ghc==UINT32_MAX||cap==UINT32_MAX||!(ghc&AHCI_AE)||(ghc&1)){
        fail("AHCI MODE NOT READY",NULL);vm_mmio_unmap();return NULL;
    }
    return h;
}
static int acquire(volatile uint8_t *h){
    /* Use BIOS/OS ownership semaphore only if the capability exists. Preserve
     * BIOS-owned bits and don't write the W1C ownership-change status bit.
     */
    uint32_t vs=rd(h,0x10);
    if(vs>=0x00010200u&&(rd(h,0x24)&1)){
        uint32_t bohc=rd(h,0x28);
        if(bohc==UINT32_MAX){fail("AHCI HANDOFF REGISTER INVALID",NULL);return 0;}
        wr(h,0x28,(bohc&~8u)|2u);
        if(!wait_bits(h,0x28,1u|16u,0,250)){
            fail("AHCI BIOS OWNERSHIP TIMEOUT",NULL);return 0;
        }
    }
    /* Driver is polled; no AHCI IRQ handler installed. No HBA reset. */
    wr(h,4,rd(h,4)&~3u);
    return 1;
}
static void cmd_update(volatile uint8_t *p,uint32_t clear,uint32_t set){
    /* Never replay the self-clearing command-list override or ICC request. */
    uint32_t cmd=rd(p,0x18)&~(0xf0000000u|8u);
    wr(p,0x18,(cmd&~clear)|set);
}
static int stop(volatile uint8_t *p){
    cmd_update(p,ST,0);
    if(!wait_bits(p,0x18,CR,0,100))return 0;
    cmd_update(p,FRE,0);
    return wait_bits(p,0x18,FR,0,100);
}
static int active_ata(volatile uint8_t *p){
    uint32_t s=rd(p,0x28);
    return (s&15)==3&&((s>>8)&15)==1&&rd(p,0x24)==ATA_SIG;
}
/* Issue exactly IDENTIFY DEVICE, READ DMA EXT, or READ DMA. The command
 * header direction is always device-to-host. No arbitrary command interface.
 */
static int transfer(volatile uint8_t *h,unsigned port,uint8_t opcode,uint64_t lba,uint8_t result[512]){
    volatile uint8_t *p=h+0x100+port*0x80;
    if(quarantined){fail("AHCI QUARANTINED UNTIL REBOOT",p);return 0;}
    if(!active_ata(p)){fail("AHCI ATA LINK NOT ACTIVE",p);return 0;}
    if((rd(p,0x18)&(1u<<17))||rd(p,0x34)||rd(p,0x38)){
        fail("AHCI PORT MULTIPLIER OR ACTIVE COMMANDS",p);return 0;
    }
    if(opcode!=0xec&&opcode!=0x25&&opcode!=0xc8){fail("AHCI COMMAND REJECTED",p);return 0;}
    if(!stop(p)){fail("AHCI FIRMWARE ENGINE STOP TIMEOUT",p);return 0;}
    if(rd(p,0x34)||rd(p,0x38)){fail("AHCI PORT NOT IDLE",p);return 0;}
    if(!wait_bits(p,0x20,0x88,0,100)){fail("AHCI DEVICE BUSY",p);return 0;}
    for(unsigned i=0;i<256;i++)cl[i]=0;
    for(unsigned i=0;i<256;i++)rfis[i]=0;
    for(unsigned i=0;i<36;i++)table[i]=0;
    for(unsigned i=0;i<512;i++)payload[i]=0;
    /* The entire kernel lies below 1 GiB; all DMA pointers are identity mapped. */
    uintptr_t a=(uintptr_t)cl,b=(uintptr_t)rfis,c=(uintptr_t)table,d=(uintptr_t)payload;
    if((a|b|c|d)>=PMM_LOW_LIMIT){fail("AHCI DMA ADDRESS OUTSIDE LOW RAM",p);return 0;}
    cl[0]=5u|(1u<<16); /* CFL=5 dwords, PRDTL=1, W=0 */
    cl[2]=(uint32_t)c;
    volatile uint8_t *fis=(volatile uint8_t *)table;
    fis[0]=0x27;fis[1]=0x80;fis[2]=opcode;
    if(opcode!=0xec){
        fis[4]=(uint8_t)lba;fis[5]=(uint8_t)(lba>>8);fis[6]=(uint8_t)(lba>>16);
        fis[7]=0x40;
        if(opcode==0x25){
            fis[8]=(uint8_t)(lba>>24);fis[9]=(uint8_t)(lba>>32);fis[10]=(uint8_t)(lba>>40);
        }else fis[7]|=(uint8_t)((lba>>24)&15);
        fis[12]=1;
    }
    table[32]=(uint32_t)d;table[35]=511u; /* one 512-byte PRD, no IRQ */
    fence();
    wr(p,0x14,0); /* mask port interrupts */
    wr(p,0x10,UINT32_MAX);wr(p,0x30,UINT32_MAX); /* clear W1C status */
    wr(p,0,(uint32_t)a);wr(p,4,0);
    wr(p,8,(uint32_t)b);wr(p,12,0);
    cmd_update(p,0,FRE);
    cmd_update(p,0,ST);
    fence();
    int issued=0,ok=0;
    if(wait_bits(p,0x20,0x88,0,100)){
        wr(p,0x38,1);issued=1;
        uint64_t start=timer_ticks();
        for(unsigned n=0;n<10000000;n++){
            uint32_t is=rd(p,0x10),ci=rd(p,0x38);
            if(is&ERRORS)break;
            if(!(ci&1)){ok=!(rd(p,0x20)&0xa9);break;}
            if(timer_ticks()-start>=200)break;
            __asm__ volatile("pause");
        }
    }
    fence();
    if(!ok||cl[1]!=512){fail(issued?"AHCI TRANSFER FAILED OR SHORT":"AHCI DEVICE BUSY BEFORE ISSUE",p);ok=0;}
    if(!stop(p)||rd(p,0x38)||rd(p,0x34)){
        fail("AHCI ENGINE NOT QUIESCENT; DMA BUFFER QUARANTINED",p);quarantined=1;return 0;
    }
    fence();
    /* Do not point stopped engines back to reclaimed firmware memory. */
    wr(p,0,0);wr(p,4,0);wr(p,8,0);wr(p,12,0);
    if(!ok)return 0;
    for(unsigned i=0;i<512;i++)result[i]=payload[i];
    diag.reason=NULL;
    return 1;
}
static uint16_t word(const uint8_t *d,unsigned n){return (uint16_t)d[2*n]|(uint16_t)d[2*n+1]<<8;}
static int decode(const uint8_t *d,struct ahci_disk *disk){
    if((word(d,0)&0x8000)||(word(d,49)&0x300)!=0x300)return 0;
    if((word(d,106)&0xc000)==0x4000&&(word(d,106)&0x1000))return 0;
    uint64_t sectors=(uint32_t)word(d,60)|((uint32_t)word(d,61)<<16);
    disk->lba48=0;
    if((word(d,83)&0xc400)==0x4400){
        uint64_t n=0;for(unsigned i=0;i<4;i++)n|=(uint64_t)word(d,100+i)<<(16*i);
        if(n&&n<=UINT64_C(0x1000000000000)){sectors=n;disk->lba48=1;}
    }
    if(!sectors||(!disk->lba48&&sectors>UINT64_C(0x10000000)))return 0;
    disk->sectors=sectors;
    for(unsigned i=0;i<40;i++){uint8_t c=d[54+(i^1u)];disk->model[i]=c>=32&&c<127?(char)c:'?';}
    disk->model[40]=0;
    for(unsigned n=40;n&&disk->model[n-1]==' ';n--)disk->model[n-1]=0;
    return 1;
}
unsigned ahci_probe(void){
    count=0;diag=(struct ahci_diag){0};
    if(quarantined){fail("AHCI QUARANTINED UNTIL REBOOT",NULL);return 0;}
    for(unsigned i=0;i<pci_count()&&count<MAX_DISKS&&!quarantined;i++){
        const struct pci_device *d=pci_get(i);
        if(d->class_code!=1||d->subclass!=6||d->interface!=1)continue;
        diag.pci_index=i;diag.port=UINT32_MAX;
        volatile uint8_t *h=controller_map(i);
        if(!h)continue;
        uint32_t pi=rd(h,0xc);
        if(pi&&pi!=UINT32_MAX&&acquire(h)){
            for(unsigned port=0;port<32&&count<MAX_DISKS&&!quarantined;port++)if(pi&(1u<<port)){
                if(!active_ata(h+0x100+port*0x80))continue;
                uint8_t data[512];diag.port=port;
                struct ahci_disk disk={.pci_index=i,.port=port};
                if(transfer(h,port,0xec,0,data)){
                    if(decode(data,&disk))disks[count++]=disk;
                    else fail("AHCI DISK FORMAT NOT SUPPORTED",h+0x100+port*0x80);
                }
            }
        }
        vm_mmio_unmap();
    }
    return count;
}
const struct ahci_disk *ahci_get(unsigned i){return i<count?&disks[i]:NULL;}
int ahci_read(const struct ahci_disk *d,uint64_t lba,uint8_t data[512]){
    diag=(struct ahci_diag){0};
    if(!d||lba>=d->sectors||lba>=UINT64_C(0x1000000000000)||
       (!d->lba48&&lba>=UINT64_C(0x10000000))||quarantined){
        fail("AHCI READ ADDRESS OR STATE INVALID",NULL);return 0;
    }
    diag.pci_index=d->pci_index;diag.port=d->port;
    volatile uint8_t *h=controller_map(d->pci_index);if(!h)return 0;
    int ok=acquire(h)&&transfer(h,d->port,d->lba48?0x25:0xc8,lba,data);
    vm_mmio_unmap();return ok;
}
