#include <stddef.h>
#include <stdint.h>
#include "report.h"
#include "console.h"
#include "memory.h"
#include "devices.h"
#include "pci.h"
#include "ata.h"
#include "ahci.h"
#include "partition.h"
#define MULTIBOOT2_MAGIC 0x36d76289U
#define MAP_LIMIT 0x100000000ULL
#define MAX_MBI 0x100000U
#define BUILD_ID "NINJA-OS INDEPENDENT KERNEL V0.4"

struct __attribute__((packed)) idt_gate {
    uint16_t offset_low,selector;
    uint8_t ist,attributes;
    uint16_t offset_mid;
    uint32_t offset_high,zero;
};
struct __attribute__((packed)) idtr { uint16_t limit; uint64_t addr; };
struct trap_frame {
    uint64_t r15,r14,r13,r12,r11,r10,r9,r8,rdi,rsi,rbp,rdx,rcx,rbx,rax;
    uint64_t vector,error,rip,cs,rflags;
};
_Static_assert(sizeof(struct idt_gate)==16,"IDT gate");
_Static_assert(offsetof(struct trap_frame,vector)==120,"assembly trap ABI");
_Static_assert(sizeof(struct trap_frame)==160,"assembly trap ABI");
extern uintptr_t exception_stubs[32];
static struct idt_gate idt[256];
static int console_ready;
static int qemu_debugcon;
static volatile int in_panic;
static void outb(uint16_t port,uint8_t val) {
    __asm__ volatile("outb %0,%1" :: "a"(val),"Nd"(port));
}
/* QEMU debugcon is virtual. Physical hardware requires no serial cable. */
static void emit(char c) {
    report_char(c);
    if(qemu_debugcon)outb(0xe9,(uint8_t)c);
    if(console_ready) console_char(c);
}
static void logstr(const char *s){while(*s)emit(*s++);}
static void loghex(uint64_t n){
    static const char digits[]="0123456789ABCDEF";
    logstr("0x");for(int i=60;i>=0;i-=4)emit(digits[(n>>i)&15]);
}
static void logdec(uint64_t n) {
    char b[20];unsigned l=0;do{b[l++]='0'+n%10;n/=10;}while(n);
    while(l)emit(b[--l]);
}
static void field(const char *name,uint64_t value){logstr(name);loghex(value);emit('\n');}
static __attribute__((noreturn)) void halt_forever(void){
    __asm__ volatile("cli");for(;;)__asm__ volatile("hlt");
}
static void load_idt(void){
    for(unsigned i=0;i<48;i++) {
        uintptr_t a=i<32?exception_stubs[i]:irq_stubs[i-32];
        idt[i]=(struct idt_gate){.offset_low=(uint16_t)a,.selector=8,
            .attributes=0x8e,.offset_mid=(uint16_t)(a>>16),.offset_high=(uint32_t)(a>>32)};
    }
    struct idtr ptr={sizeof(idt)-1,(uintptr_t)idt};
    __asm__ volatile("lidt %0"::"m"(ptr):"memory");
}
static void panic_header(void){
    __asm__ volatile("cli":::"memory");
    if(in_panic)halt_forever();
    in_panic=1;
    /* Reserve room for the exception details even after a large boot log. */
    report_begin_crash();
    logstr("\n===== NINJA-OS CRASH REPORT =====\n");
    logstr(BUILD_ID "\n");
    logstr("TRUNCATED BOOT BYTES: ");logdec(ninja_report.dropped);emit('\n');
}
static __attribute__((noreturn)) void panic_footer(void) {
    logstr("REPORT BUFFER RETAINED IN RAM\n");
    logstr("FILE EXPORT NOT AVAILABLE; STORAGE IS READ ONLY\n");
    logstr("===== END NINJA-OS CRASH REPORT =====\n");
    halt_forever();
}
static __attribute__((noreturn)) void panic(const char *why){
    panic_header();logstr("REASON: ");logstr(why);emit('\n');panic_footer();
}
__attribute__((noreturn)) void kernel_exception(const struct trap_frame *f){
    uint64_t cr2,cr3;
    __asm__ volatile("mov %%cr2,%0":"=r"(cr2));
    __asm__ volatile("mov %%cr3,%0":"=r"(cr3));
    panic_header();
    logstr("CPU EXCEPTION: ");logdec(f->vector);emit('\n');
    field("ERROR ",f->error);field("RIP ",f->rip);field("CS ",f->cs);
    field("RFLAGS ",f->rflags);field("CR2 ",cr2);field("CR3 ",cr3);
    field("RAX ",f->rax);field("RBX ",f->rbx);field("RCX ",f->rcx);
    field("RDX ",f->rdx);field("RBP ",f->rbp);field("RSI ",f->rsi);
    field("RDI ",f->rdi);field("R8 ",f->r8);field("R9 ",f->r9);
    field("R10 ",f->r10);field("R11 ",f->r11);field("R12 ",f->r12);
    field("R13 ",f->r13);field("R14 ",f->r14);field("R15 ",f->r15);
    panic_footer();
}
/* Multiboot2 data is little-endian; avoid unaligned C pointer reads. */
static uint32_t read32(const uint8_t *p){
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static uint64_t read64(const uint8_t *p){return read32(p)|(uint64_t)read32(p+4)<<32;}
static int contains_word(const uint8_t *p,uint32_t n,const char *needle) {
    unsigned length=0;while(needle[length])length++;
    uint32_t lim=0;while(lim<n&&p[lim])lim++;
    for(uint32_t i=0;i+length<=lim;i++){
        if(i&&p[i-1]!=' ')continue;
        unsigned j=0;while(j<length&&p[i+j]==(uint8_t)needle[j])j++;
        if(j==length&&(i+j==lim||p[i+j]==' '))return 1;
    }
    return 0;
}
static void cpuid(uint32_t leaf,uint32_t *a,uint32_t *b,uint32_t *c,uint32_t *d){
    __asm__ volatile("cpuid":"=a"(*a),"=b"(*b),"=c"(*c),"=d"(*d):"a"(leaf),"c"(0));
}
static int detect_qemu_tcg(void) {
    uint32_t a,b,c,d;
    cpuid(1,&a,&b,&c,&d);
    if(!(c&(1u<<31)))return 0;
    cpuid(0x40000000,&a,&b,&c,&d);
    /* The TCG hypervisor vendor string: TCGTCGTCGTCG. */
    return b==0x54474354 && c==0x43544743 && d==0x47435447;
}
static void log_cpu(void){
    uint32_t a,b,c,d;cpuid(0,&a,&b,&c,&d);
    uint32_t highest_leaf=a;
    logstr("CPU VENDOR: ");
    uint32_t words[]={b,d,c};
    for(unsigned i=0;i<3;i++)for(unsigned j=0;j<4;j++)emit((char)(words[i]>>(8*j)));
    emit('\n');
    if(highest_leaf>=1){cpuid(1,&a,&b,&c,&d);field("CPUID SIGNATURE ",a);}
}
/* Main-loop keyboard input is echoed but not retained in the crash report. */
static void echo(char c){
    if(qemu_debugcon)outb(0xe9,(uint8_t)c);
    if(console_ready)console_char(c);
}
static int equal(const char *a,const char *b){
    while(*a&&*a==*b){a++;b++;}
    return *a==*b;
}
static void shell_memory(void){
    logstr("FREE MAPPED 4K PAGES: ");logdec(pmm_free_count());emit('\n');
    logstr("FREE MAPPED RAM MiB: ");logdec(pmm_free_count()/256);emit('\n');
    logstr("PHYSICAL ALLOCATOR LIMIT: 64 GiB\n");
}
static void short_hex(uint32_t v,unsigned digits){
    static const char hex[]="0123456789ABCDEF";
    for(unsigned n=digits;n;n--)emit(hex[(v>>((n-1)*4))&15]);
}
static void pci_location(const struct pci_device *p){
    short_hex(p->bus,2);emit(':');short_hex(p->slot,2);emit('.');short_hex(p->function,1);
}
static void shell_pci(void){
    for(unsigned i=0;i<pci_count();i++){
        const struct pci_device *p=pci_get(i);
        pci_location(p);emit(' ');short_hex(p->vendor,4);emit(':');short_hex(p->device_id,4);
        logstr(" CLASS ");short_hex(p->class_code,2);short_hex(p->subclass,2);short_hex(p->interface,2);emit('\n');
    }
    logstr("PCI DEVICES: ");logdec(pci_total());emit('\n');
    if(pci_total()>pci_count())logstr("PCI LIST TRUNCATED\n");
}
static uint32_t mmio32(volatile uint8_t *p,unsigned off){return *(volatile uint32_t *)(p+off);}
static uint64_t framebuffer_base,framebuffer_size;
static void probe_ahci(const struct pci_device *p){
    logstr("AHCI CONTROLLER ");pci_location(p);emit('\n');
    uint32_t base=p->bar5&~0xfu;
    if(p->header||!(p->command&2)||!base||(p->bar5&7)||p->bar5==UINT32_MAX){
        logstr("  BAR UNAVAILABLE; NO REGISTER ACCESS\n");return;
    }
    if(framebuffer_size&&framebuffer_base<((uint64_t)base+0x1100)&&
       (uint64_t)base<framebuffer_base+framebuffer_size){
        logstr("  FRAMEBUFFER OVERLAP; NO REGISTER ACCESS\n");return;
    }
    volatile uint8_t *r=vm_mmio_map(base,0x1100);
    if(!r){logstr("  MMIO NOT SAFELY MAPPABLE\n");return;}
    uint32_t ghc=mmio32(r,4),cap=mmio32(r,0),pi=mmio32(r,0xc);
    uint32_t present=0,signatures[32]={0};
    int enabled=ghc!=UINT32_MAX&&cap!=UINT32_MAX&&(ghc&(1u<<31));
    if(enabled)for(unsigned port=0;port<=(cap&31);port++)if(pi&(1u<<port)){
        unsigned off=0x100+0x80*port;
        uint32_t status=mmio32(r,off+0x28);
        if((status&15)==3){present|=1u<<port;signatures[port]=mmio32(r,off+0x24);}
    }
    vm_mmio_unmap();
    if(!enabled){logstr("  AHCI MODE NOT ENABLED; NO PORT PROBE\n");return;}
    for(unsigned port=0;port<32;port++)if(present&(1u<<port)){
        logstr("  SATA LINK UP PORT ");logdec(port);logstr(" SIGNATURE ");short_hex(signatures[port],8);emit('\n');
    }
    if(!present)logstr("  NO ACTIVE SATA LINKS OBSERVED\n");
    logstr("  AHCI SATA DATA TRANSFERS: READ ONLY\n");
}
static void log_ahci_error(void){
    const struct ahci_diag *d=ahci_diagnostic();
    if(!d->reason)return;
    logstr("AHCI: ");logstr(d->reason);emit('\n');
    if(d->port!=UINT32_MAX){
        logstr("PORT ");logdec(d->port);logstr(" TFD ");short_hex(d->tfd,8);
        logstr(" IS ");short_hex(d->is,8);emit('\n');
        logstr("CI ");short_hex(d->ci,8);logstr(" CMD ");short_hex(d->cmd,8);emit('\n');
    }
}
static void shell_disks(void){
    unsigned controllers=0;
    for(unsigned i=0;i<pci_count();i++){
        const struct pci_device *p=pci_get(i);
        if(p->class_code!=1)continue;
        controllers++;
        if(p->subclass==6&&p->interface==1)probe_ahci(p);
        else {
            logstr(p->subclass==1?"IDE CONTROLLER ":"OTHER STORAGE CONTROLLER ");
            pci_location(p);emit('\n');
        }
    }
    logstr("STORAGE CONTROLLERS: ");logdec(controllers);emit('\n');
    unsigned count=ata_probe();
    for(unsigned i=0;i<count;i++){
        const struct ata_disk *d=ata_get(i);
        logstr("ATA DISK ");logdec(i);emit(' ');logstr(d->model);
        logstr(" SECTORS: ");logdec(d->sectors);emit('\n');
    }
    logstr("READABLE ATA DISKS: ");logdec(count);emit('\n');
    unsigned sata=ahci_probe();
    for(unsigned i=0;i<sata;i++){
        const struct ahci_disk *d=ahci_get(i);
        logstr("AHCI DISK ");logdec(i);logstr(" PORT ");logdec(d->port);emit(' ');
        logstr(d->model);emit('\n');
        logstr("  SECTORS: ");logdec(d->sectors);emit('\n');
    }
    logstr("READABLE AHCI DISKS: ");logdec(sata);emit('\n');
    log_ahci_error();
    logstr("NO DISK WRITES\n");
}
static void sector_summary(const uint8_t sector[512],const char *name){
    uint32_t hash=2166136261u;
    for(unsigned n=0;n<512;n++)hash=(hash^sector[n])*16777619u;
    logstr("[OK] ");logstr(name);logstr(" DISK 0 LBA 0 READ: 512 BYTES\n");
    logstr("FNV1A32 ");short_hex(hash,8);emit('\n');
    logstr(sector[510]==0x55&&sector[511]==0xaa?"MBR SIGNATURE: 55AA\n":"MBR SIGNATURE NOT PRESENT\n");
    logstr("NO DISK WRITES\n");
}
static void shell_read0(int only_ide){
    uint8_t sector[512];
    if(!only_ide&&ahci_probe()){
        if(!ahci_read(ahci_get(0),0,sector)){log_ahci_error();return;}
        sector_summary(sector,"AHCI");return;
    }
    if(!only_ide)log_ahci_error();
    if(!ata_probe()){logstr("NO SUPPORTED READABLE DISK\n");return;}
    if(!ata_read0(ata_get(0),sector)){logstr("ATA SECTOR READ FAILED\n");return;}
    sector_summary(sector,"ATA");
}
static int read_sata(void *ctx,uint64_t lba,uint8_t data[512]){return ahci_read(ctx,lba,data);}
static int read_ide(void *ctx,uint64_t lba,uint8_t data[512]){return ata_read(ctx,lba,data);}
static struct partition_table partitions;
static void shell_parts(void){
    enum part_kind kind;
    int sata=ahci_probe()!=0;
    if(sata){
        const struct ahci_disk *d=ahci_get(0);
        logstr("PARTITIONS: AHCI DISK 0\n");
        kind=partition_read(read_sata,(void *)d,d->sectors,&partitions);
    }else if(ata_probe()){
        const struct ata_disk *d=ata_get(0);
        logstr("PARTITIONS: ATA DISK 0\n");
        kind=partition_read(read_ide,(void *)d,d->sectors,&partitions);
    }else {log_ahci_error();logstr("NO SUPPORTED READABLE DISK\n");return;}
    if(kind==PART_GPT||kind==PART_MBR){
        logstr(kind==PART_GPT?"[OK] GPT PRIMARY TABLE CRC VERIFIED\n":"[OK] MBR PRIMARY TABLE VALIDATED\n");
        for(unsigned i=0;i<partitions.count;i++){
            const struct partition *p=&partitions.entries[i];
            logstr("PART ");logdec(p->index);logstr(" START ");logdec(p->first);
            logstr(" SECTORS ");logdec(p->last-p->first+1);
            if(kind==PART_MBR){logstr(" TYPE ");short_hex(p->mbr_type,2);}
            emit('\n');
        }
        logstr("PARTITION COUNT: ");logdec(partitions.count);emit('\n');
    }else{
        logstr(kind==PART_NONE?"NO MBR SIGNATURE\n":kind==PART_IO?"PARTITION READ FAILED\n":
               kind==PART_UNSUPPORTED?"GPT ENTRY FORMAT OR COUNT NOT SUPPORTED\n":"INVALID PARTITION TABLE\n");
        if(kind==PART_IO&&sata)log_ahci_error();
    }
    logstr("NO DISK WRITES\n");
}
static void command_execute(char *line){
    while(*line==' ')line++;
    unsigned len=0;while(line[len])len++;
    while(len&&line[len-1]==' ')line[--len]=0;
    for(unsigned i=0;i<len;i++)if(line[i]>='A'&&line[i]<='Z')line[i]+=32;
    if(!*line)return;
    if(equal(line,"help"))logstr("COMMANDS: HELP MEM TICKS CPU PCI DISKS READ0 IDE0 PARTS ABOUT CLEAR HALT\n");
    else if(equal(line,"mem"))shell_memory();
    else if(equal(line,"ticks")){logstr("PIT TICKS: ");logdec(timer_ticks());emit('\n');}
    else if(equal(line,"cpu"))log_cpu();
    else if(equal(line,"pci"))shell_pci();
    else if(equal(line,"disks"))shell_disks();
    else if(equal(line,"read0"))shell_read0(0);
    else if(equal(line,"ide0"))shell_read0(1);
    else if(equal(line,"parts"))shell_parts();
    else if(equal(line,"about"))logstr(BUILD_ID "\nINDEPENDENT AMD64 SHELL: NO DISK WRITES\n");
    else if(equal(line,"clear"))console_clear();
    else if(equal(line,"halt")){logstr("NO DISK WRITES. HALTING SAFELY.\n");halt_forever();}
    else logstr("UNKNOWN COMMAND. TYPE HELP.\n");
}
static __attribute__((noreturn)) void shell_loop(void){
    char line[64];unsigned n=0;
    logstr("NINJA-OS SHELL READY\nTYPE HELP FOR COMMANDS.\nNINJA> ");
    for(;;){
        int c=keyboard_read();
        if(c<0){__asm__ volatile("hlt");continue;}
        if(c=='\n'){echo('\n');line[n]=0;command_execute(line);n=0;logstr("NINJA> ");}
        else if(c=='\b'){if(n){n--;echo('\b');}}
        else if(c>=32&&c<127&&n<sizeof(line)-1){line[n++]=(char)c;echo((char)c);}
    }
}
extern uint8_t __kernel_start[],__kernel_end[];
static void initialize_memory(const uint8_t *mbi,uint32_t total,const uint8_t *mmap,const uint8_t *fb){
    if(!mmap||read32(mmap+4)<16)panic("FIRMWARE MEMORY MAP REQUIRED");
    uint32_t size=read32(mmap+4),entry=read32(mmap+8);
    if(entry<24||(size-16)%entry)panic("MALFORMED MEMORY MAP");
    pmm_reset();
    for(uint32_t off=16;off<size;off+=entry){
        const uint8_t *m=mmap+off;
        uint64_t base=read64(m),len=read64(m+8);
        if(read32(m+16)==1&&base<PMM_LOW_LIMIT)
            pmm_add_usable(base,len>PMM_LOW_LIMIT-base?PMM_LOW_LIMIT-base:len);
    }
    /* Non-usable entries take precedence over overlapping usable entries. */
    for(uint32_t off=16;off<size;off+=entry){
        const uint8_t *m=mmap+off;
        if(read32(m+16)!=1)pmm_reserve(read64(m),read64(m+8));
    }
    pmm_reserve(0,0x100000);
    pmm_reserve((uintptr_t)__kernel_start,(uintptr_t)__kernel_end-(uintptr_t)__kernel_start);
    pmm_reserve((uintptr_t)mbi,total);
    if(fb&&read32(fb+4)>=32)pmm_reserve(read64(fb+8),(uint64_t)read32(fb+16)*read32(fb+24));
    /* Preserve all loader-provided modules even when they are not used yet. */
    for(uint32_t off=8;off+8<=total;){
        const uint8_t *tag=mbi+off;uint32_t type=read32(tag),length=read32(tag+4);
        if(!type)break;
        if(type==3){
            if(length<16||read32(tag+12)<read32(tag+8))panic("INVALID MODULE RANGE");
            pmm_reserve(read32(tag+8),read32(tag+12)-read32(tag+8));
        }
        off+=(length+7)&~7u;
    }
    /* Only admit high pages after establishing their identity mappings.
     * Page-table allocations cannot use unmapped or reserved frames. */
    for(uint32_t off=16;off<size;off+=entry){
        const uint8_t *m=mmap+off;
        uint64_t base=read64(m),len=read64(m+8);
        if(read32(m+16)!=1||base>=PMM_LIMIT)continue;
        uint64_t end=len>PMM_LIMIT-base?PMM_LIMIT:base+len;
        if(base<PMM_LOW_LIMIT)base=PMM_LOW_LIMIT;
        if(end<=base)continue;
        if(!vm_extend_identity(base,end-base))panic("HIGH MEMORY MAPPING FAILED");
        pmm_add_usable(base,end-base);
    }
    for(uint32_t off=16;off<size;off+=entry){
        const uint8_t *m=mmap+off;
        if(read32(m+16)!=1)pmm_reserve(read64(m),read64(m+8));
    }
    if(fb&&read32(fb+4)>=32)pmm_reserve(read64(fb+8),(uint64_t)read32(fb+16)*read32(fb+24));
    uint32_t before=pmm_free_count();
    if(before<16)panic("INSUFFICIENT MAPPED RAM");
    uint64_t a=pmm_alloc_range(0,PMM_LOW_LIMIT),b=pmm_alloc_range(0,PMM_LOW_LIMIT);
    if(!a||!b||a==b||!pmm_is_eligible(a)||!pmm_is_eligible(b))panic("PHYSICAL ALLOCATION FAILED");
    volatile uint64_t *x=(volatile uint64_t *)(uintptr_t)a,*y=(volatile uint64_t *)(uintptr_t)b;
    *x=UINT64_C(0x1234567890abcdef);*y=UINT64_C(0xfedcba0987654321);
    if(*x!=UINT64_C(0x1234567890abcdef)||*y!=UINT64_C(0xfedcba0987654321))panic("PHYSICAL PAGE READBACK FAILED");
    if(!pmm_free(a)||!pmm_free(b)||pmm_free(a)||pmm_free_count()!=before)panic("PHYSICAL FREE SELF TEST FAILED");
    logstr("[OK] PHYSICAL PAGE ALLOCATOR SELF TEST\n");
    if(!vm_test()||pmm_free_count()!=before)panic("VIRTUAL PAGE ALIAS SELF TEST FAILED");
    logstr("[OK] VIRTUAL PAGE MAPPING SELF TEST\n");
    uint64_t high=pmm_alloc_range(PMM_LOW_LIMIT,PMM_LIMIT);
    if(high){
        volatile uint64_t *h=(volatile uint64_t *)(uintptr_t)high;
        *h=UINT64_C(0x4e494e4a41303321);
        if(*h!=UINT64_C(0x4e494e4a41303321)||!pmm_free(high)||pmm_free_count()!=before)
            panic("HIGH MEMORY SELF TEST FAILED");
        logstr("[OK] HIGH MEMORY ABOVE 4 GiB SELF TEST\n");
        field("TESTED HIGH PAGE ",high);
    }else logstr("NO USABLE RAM ABOVE 4 GiB\n");
    shell_memory();
}
__attribute__((noreturn)) void kernel_main(uint32_t magic,uint32_t info){
    report_reset();
    qemu_debugcon=detect_qemu_tcg();
    logstr(BUILD_ID "\n[OK] X86-64 LONG MODE\n");
    load_idt();
    logstr("[OK] EXCEPTION HANDLERS INSTALLED\n");
    if(magic!=MULTIBOOT2_MAGIC || info<0x1000 || (info&7) ||
       (uint64_t)info+8>MAP_LIMIT)panic("INVALID BOOT HANDOFF");
    const uint8_t *mbi=(const uint8_t *)(uintptr_t)info;
    uint32_t total=read32(mbi);
    if(total<16||total>MAX_MBI||(total&7)||(uint64_t)info+total>MAP_LIMIT)
        panic("INVALID BOOT INFORMATION SIZE");
    const uint8_t *fb=NULL,*mmap=NULL,*cmd=NULL;
    int efi=0,terminated=0;
    for(uint32_t off=8;off+8<=total;) {
        const uint8_t *tag=mbi+off;uint32_t type=read32(tag),size=read32(tag+4);
        if(size<8||size>total-off)panic("INVALID BOOT INFORMATION TAG");
        if(type==0){if(size!=8||off+8!=total)panic("INVALID TERMINATOR");terminated=1;break;}
        if(type==8)fb=tag;
        if(type==6)mmap=tag;
        if(type==1)cmd=tag;
        if(type==11||type==12||type==17||type==18||type==19||type==20)efi=1;
        uint32_t step=(size+7)&~7u;
        if(step>total-off)panic("INVALID TAG ALIGNMENT");
        off+=step;
    }
    if(!terminated)panic("MISSING BOOT TERMINATOR");
    if(fb&&read32(fb+4)>=32) {
        uint32_t size=read32(fb+4);
        framebuffer_base=read64(fb+8);
        framebuffer_size=(uint64_t)read32(fb+16)*read32(fb+24);
        if(framebuffer_size>UINT64_MAX-framebuffer_base)framebuffer_size=0;
        console_init(read64(fb+8),read32(fb+16),read32(fb+20),read32(fb+24),
            fb[28],fb[29],size>=38?fb+32:NULL,efi);
    }else console_init(0,0,0,0,0,0,NULL,efi);
    console_ready=1;
    for(uint32_t i=0;i<ninja_report.length;i++)console_char(ninja_report.text[i]);
    logstr("[OK] BOOT TAGS VALIDATED\n");
    logstr(efi?"FIRMWARE: UEFI\n":"FIRMWARE: LEGACY OR UNSPECIFIED\n");
    log_cpu();
    if(mmap&&read32(mmap+4)>=16){
        uint32_t size=read32(mmap+4),entry=read32(mmap+8);
        if(entry<24||(size-16)%entry)panic("MALFORMED MEMORY MAP");
        uint64_t usable=0;unsigned count=0;
        for(uint32_t off=16;off<size;off+=entry){
            const uint8_t *p=mmap+off;uint64_t address=read64(p),len=read64(p+8);
            uint32_t type=read32(p+16);count++;
            if(type==1){if(len>UINT64_MAX-usable)panic("MEMORY TOTAL OVERFLOW");usable+=len;}
            /* Bound output while still counting every entry. */
            if(count<=32){logstr("MEM ");loghex(address);emit(' ');loghex(len);emit(' ');
                logdec(type);emit('\n');}
        }
        if(count>32)logstr("ADDITIONAL MEMORY ENTRIES OMITTED\n");
        logstr("MEMORY MAP ENTRIES: ");logdec(count);emit('\n');
        logstr("FIRMWARE REPORTED USABLE MiB: ");logdec(usable/(1024*1024));emit('\n');
    }else logstr("MEMORY MAP UNAVAILABLE\n");
    logstr("[OK] EARLY REPORT BUFFER READY\n");
    if(cmd&&contains_word(cmd+8,read32(cmd+4)-8,"panic-test")){
        logstr("INTENTIONAL EXCEPTION TEST\n");
        __asm__ volatile("ud2");
        panic("UNEXPECTED RETURN FROM UD2");
    }
    initialize_memory(mbi,total,mmap,fb);
    int kbd=legacy_devices_init();
    logstr(kbd?"[OK] PS/2 KEYBOARD INITIALIZED\n":"WARNING: PS/2 KEYBOARD UNAVAILABLE\n");
    logstr("STARTING PIT TIMER AND LEGACY INTERRUPTS\n");
    __asm__ volatile("sti":::"memory");
    /* A bounded check avoids sleeping forever if firmware has no PIC route. */
    for(unsigned n=0;n<50000000&&timer_ticks()<3;n++)__asm__ volatile("pause");
    if(timer_ticks()<3)panic("PIT INTERRUPT DID NOT ARRIVE");
    logstr("[OK] TIMER INTERRUPTS RECEIVED\n");
    ahci_set_framebuffer(framebuffer_base,framebuffer_size);
    pci_scan();
    logstr("[OK] PCI HARDWARE ENUMERATED: ");logdec(pci_total());emit('\n');
    logstr("NINJA-OS BOOT MILESTONE 4 REACHED\n");
    shell_loop();
}
