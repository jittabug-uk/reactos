#include <stddef.h>
#include <stdint.h>
#include "report.h"
#include "console.h"
#include "memory.h"
#include "devices.h"
#define MULTIBOOT2_MAGIC 0x36d76289U
#define MAP_LIMIT 0x100000000ULL
#define MAX_MBI 0x100000U
#define BUILD_ID "NINJA-OS INDEPENDENT KERNEL V0.2"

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
    logstr("FILE EXPORT NOT AVAILABLE UNTIL STORAGE DRIVER IS IMPLEMENTED\n");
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
    logstr("ABOVE 4 GiB NOT ALLOCATED IN V0.2\n");
}
static void command_execute(char *line){
    while(*line==' ')line++;
    unsigned len=0;while(line[len])len++;
    while(len&&line[len-1]==' ')line[--len]=0;
    for(unsigned i=0;i<len;i++)if(line[i]>='A'&&line[i]<='Z')line[i]+=32;
    if(!*line)return;
    if(equal(line,"help"))logstr("COMMANDS: HELP MEM TICKS CPU ABOUT CLEAR HALT\n");
    else if(equal(line,"mem"))shell_memory();
    else if(equal(line,"ticks")){logstr("PIT TICKS: ");logdec(timer_ticks());emit('\n');}
    else if(equal(line,"cpu"))log_cpu();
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
        if(read32(m+16)==1)pmm_add_usable(read64(m),read64(m+8));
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
    uint32_t before=pmm_free_count();
    if(before<16)panic("INSUFFICIENT MAPPED RAM");
    uint64_t a=pmm_alloc(),b=pmm_alloc();
    if(!a||!b||a==b||!pmm_is_eligible(a)||!pmm_is_eligible(b))panic("PHYSICAL ALLOCATION FAILED");
    volatile uint64_t *x=(volatile uint64_t *)(uintptr_t)a,*y=(volatile uint64_t *)(uintptr_t)b;
    *x=UINT64_C(0x1234567890abcdef);*y=UINT64_C(0xfedcba0987654321);
    if(*x!=UINT64_C(0x1234567890abcdef)||*y!=UINT64_C(0xfedcba0987654321))panic("PHYSICAL PAGE READBACK FAILED");
    if(!pmm_free(a)||!pmm_free(b)||pmm_free(a)||pmm_free_count()!=before)panic("PHYSICAL FREE SELF TEST FAILED");
    logstr("[OK] PHYSICAL PAGE ALLOCATOR SELF TEST\n");
    if(!vm_test()||pmm_free_count()!=before)panic("VIRTUAL PAGE ALIAS SELF TEST FAILED");
    logstr("[OK] VIRTUAL PAGE MAPPING SELF TEST\n");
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
    logstr("NINJA-OS BOOT MILESTONE 2 REACHED\n");
    shell_loop();
}
