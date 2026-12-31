#include "user-transition.h"
#include "memory.h"
#include "user-syscall.h"
#include <stddef.h>

struct __attribute__((packed)) gdtr {uint16_t limit;uint64_t base;};
struct __attribute__((packed)) gate {uint16_t lo,sel;uint8_t ist,attr;uint16_t mid;uint32_t hi,zero;};
struct __attribute__((packed)) tss64 {
    uint32_t reserved0;uint64_t rsp0,rsp1,rsp2,reserved1,ist[7],reserved2;
    uint16_t reserved3,iomap;
};
struct probe_return {uint64_t rax,rdi,vector,error,rip,cs,flags,rsp,cr2,cr3;};
_Static_assert(sizeof(struct gate)==16,"IDT entry");
_Static_assert(sizeof(struct tss64)==104,"AMD64 TSS");
_Static_assert(offsetof(struct tss64,rsp0)==4,"TSS RSP0");
_Static_assert(offsetof(struct probe_return,cr3)==72,"assembly ABI");
extern uint64_t pml4[512];
extern volatile struct probe_return probe_result;
extern volatile uint64_t probe_active;
extern void user_probe_enter(uint64_t root,uint64_t entry,uint64_t stack,uint64_t mode);
extern void user_probe_int(void),user_probe_gp(void),user_probe_pf(void);
static uint64_t gdt[7] __attribute__((aligned(16)));
static struct tss64 tss;
static uint8_t entry_stack[16384] __attribute__((aligned(16)));
static int installed;
static unsigned stage,mode_attempt;
static struct user_syscall_state syscall_state;
struct syscall_frame {
    uint64_t r15,r14,r13,r12,r11,r10,r9,r8,rdi,rsi,rbp,rdx,rcx,rbx,rax;
    uint64_t vector,error,rip,cs,flags,rsp,ss;
};
_Static_assert(offsetof(struct syscall_frame,rax)==112,"syscall GPR frame");
_Static_assert(offsetof(struct syscall_frame,rip)==136,"syscall iret frame");
_Static_assert(sizeof(struct syscall_frame)==176,"syscall frame size");
/* Called only on the dedicated ring-0 entry stack with IF=0. A terminal
 * return preserves the original syscall registers for probe diagnostics. */
int user_probe_syscall(struct syscall_frame *f){
    if(!probe_active||!syscall_state.image||f->vector!=128||f->error||
       f->cs!=0x1b||f->ss!=0x23||
       f->rip<USER_IMAGE_BASE||f->rip>=USER_IMAGE_LIMIT||
       f->rsp<USER_IMAGE_BASE||f->rsp>USER_IMAGE_LIMIT||
       (f->flags&((3u<<12)|(1u<<9)|(1u<<14))))return 1;
    int64_t result=user_syscall_dispatch(&syscall_state,f->rax,f->rdi,f->rsi,f->rdx);
    if(syscall_state.exited)return 1;
    f->rax=(uint64_t)result;return 0;
}
struct user_transition_diag user_transition_diagnostic(void){
    return (struct user_transition_diag){stage,mode_attempt,probe_result.vector,probe_result.error,probe_result.rip,probe_result.cs,probe_result.cr2};
}

static void cpuid(uint32_t leaf,uint32_t *a,uint32_t *b,uint32_t *c,uint32_t *d){
    __asm__ volatile("cpuid":"=a"(*a),"=b"(*b),"=c"(*c),"=d"(*d):"a"(leaf),"c"(0));
}
static uint64_t read_efer(void){
    uint32_t a,d;__asm__ volatile("rdmsr":"=a"(a),"=d"(d):"c"(0xc0000080));
    return (uint64_t)d<<32|a;
}
static void write_efer(uint64_t v){
    __asm__ volatile("wrmsr"::"c"(0xc0000080),"a"((uint32_t)v),"d"((uint32_t)(v>>32)):"memory");
}
static uint64_t cr3(void){uint64_t r;__asm__ volatile("mov %%cr3,%0":"=r"(r));return r;}
static struct gate make_gate(void (*fn)(void),uint8_t attr){
    uintptr_t v=(uintptr_t)fn;
    return (struct gate){(uint16_t)v,8,0,attr,(uint16_t)(v>>16),(uint32_t)(v>>32),0};
}
static int install_gdt(void){
    if(installed)return 0;
    uint64_t base=(uintptr_t)&tss;
    gdt[0]=0;
    gdt[1]=UINT64_C(0x00af9a000000ffff); /* existing kernel code 0x08 */
    gdt[2]=UINT64_C(0x00cf92000000ffff); /* existing kernel data 0x10 */
    gdt[3]=UINT64_C(0x00affa000000ffff); /* user code 0x1b */
    gdt[4]=UINT64_C(0x00cff2000000ffff); /* user data 0x23 */
    tss.rsp0=(uintptr_t)entry_stack+sizeof(entry_stack);
    tss.iomap=sizeof(tss); /* no I/O permission bitmap within TSS limit */
    gdt[5]=(sizeof(tss)-1)|((base&0xffffff)<<16)|UINT64_C(0x890000000000)|
           ((base&UINT64_C(0xff000000))<<32);
    gdt[6]=base>>32;
    struct gdtr gd={sizeof(gdt)-1,(uintptr_t)gdt};
    __asm__ volatile("lgdt %0\n\tltr %1"::"m"(gd),"r"((uint16_t)0x28):"memory");
    uint16_t tr;__asm__ volatile("str %0":"=r"(tr));
    installed=tr==0x28;return installed;
}
static int gate_empty(struct gate g){
    return !g.lo&&!g.sel&&!g.ist&&!g.attr&&!g.mid&&!g.hi&&!g.zero;
}
static int fixture_result(const struct user_image *s,unsigned mode){
    uint64_t flags=probe_result.flags;
    if(probe_active||probe_result.cs!=0x1b||probe_result.cr3!=s->root||
       probe_result.rip<USER_IMAGE_BASE||probe_result.rip>=USER_IMAGE_BASE+3*USER_IMAGE_PAGE||
       (flags&(UINT64_C(3)<<12))||(flags&(1u<<9))||
       probe_result.rsp<s->stack_top-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE||
       probe_result.rsp>s->stack_top)return 0;
    if(mode==0)return probe_result.vector==128&&probe_result.error==0&&
        probe_result.rax==NINJA_SYS_EXIT&&probe_result.rdi==0x4e494e4a&&
        syscall_state.exited&&syscall_state.exit_status==0x4e494e4a&&
        syscall_state.calls==8&&syscall_state.written==10&&syscall_state.consumed==10;
    if(mode==6)return probe_result.vector==128&&probe_result.error==0&&probe_result.rax==NINJA_SYS_EXIT&&
        probe_result.rdi==0x4e494e4b&&syscall_state.exited&&
        syscall_state.exit_status==0x4e494e4b&&syscall_state.calls==2;
    if(mode==5)return probe_result.vector==13&&probe_result.error==0;
    if(probe_result.vector!=14)return 0;
    switch(mode){
        case 1:return probe_result.error==5&&probe_result.cr2==0x100000;
        case 2:return probe_result.error==7&&probe_result.cr2==s->entry;
        case 3:return probe_result.error==21&&probe_result.cr2==USER_IMAGE_BASE+8192;
        case 4:return probe_result.error==4&&probe_result.cr2==s->stack_top-5*USER_IMAGE_PAGE;
        default:return 0;
    }
}
int user_transition_boot_test(struct user_image *s){
    stage=1;mode_attempt=~0u;
    if(!s||!s->ready||s->entry!=USER_IMAGE_BASE||s->stack_top!=USER_IMAGE_LIMIT||
       !s->count||s->frames[0].phys!=s->root||probe_active||installed)return 0;
    uint64_t flags,c0,c4,c2,old=cr3();
    __asm__ volatile("pushfq; popq %0":"=r"(flags));
    __asm__ volatile("mov %%cr0,%0":"=r"(c0));
    __asm__ volatile("mov %%cr4,%0":"=r"(c4));
    __asm__ volatile("mov %%cr2,%0":"=r"(c2));
    if((flags&(1u<<9))||!(c0&(1u<<16))||
       (c4&((1u<<12)|(1u<<17)))||old!=(uintptr_t)pml4||s->root==old||
       (pml4[0]&7)!=3)return 0;
    uint32_t a,b,c,d;cpuid(0x80000000,&a,&b,&c,&d);
    if(a<0x80000001)return 0;
    cpuid(0x80000001,&a,&b,&c,&d);
    if(!(d&(1u<<20)))return 0; /* NX must be supported */
    uint64_t *root=(uint64_t *)s->frames[0].bytes;
    for(unsigned i=0;i<512;i++)if((i==32)!=!!root[i])return 0;
    if((root[32]&7)!=7)return 0;
    struct gdtr id;__asm__ volatile("sidt %0":"=m"(id));
    if(id.limit<sizeof(struct gate)*129-1||id.base>=PMM_LOW_LIMIT)return 0;
    struct gate *idt=(struct gate *)(uintptr_t)id.base;
    if(!gate_empty(idt[128])||idt[13].attr!=0x8e||idt[14].attr!=0x8e||
       idt[13].sel!=8||idt[14].sel!=8)return 0;
    stage=2;
    if(!install_gdt())return 0;
    struct gate old_gp=idt[13],old_pf=idt[14],old_int=idt[128];
    stage=3;
    uint64_t efer=read_efer();write_efer(efer|(1u<<11));
    if(!(read_efer()&(1u<<11))){write_efer(efer);return 0;}
    /* Only the existing supervisor identity branch is borrowed, and only
     * for this synchronous test. User mappings are in a different slot.
     * No device interrupts, drivers or user-provided page tables are active. */
    root[0]=pml4[0]&~USER_IMAGE_PTE_USER;
    idt[13]=make_gate(user_probe_gp,0x8e);
    idt[14]=make_gate(user_probe_pf,0x8e);
    idt[128]=make_gate(user_probe_int,0xee);
    __asm__ volatile("":::"memory");
    stage=4;int ok=1;
    for(unsigned mode=0;mode<=6;mode++){
        mode_attempt=mode;
        user_syscall_init(&syscall_state,s);
        user_probe_enter(s->root,s->entry,s->stack_top,mode);
        /* Never remove the supervisor mapping or release an active root. */
        if(cr3()!=old)return 0;
        if(!fixture_result(s,mode)){ok=0;break;}
    }
    user_syscall_init(&syscall_state,0);
    idt[128]=old_int;idt[14]=old_pf;idt[13]=old_gp;
    root[0]=0;
    __asm__ volatile("":::"memory");
    write_efer(efer);
    __asm__ volatile("mov %0,%%cr2"::"r"(c2):"memory");
    if(ok&&!probe_active&&cr3()==old&&read_efer()==efer){stage=5;return 1;}
    return 0;
}
