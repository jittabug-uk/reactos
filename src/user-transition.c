#include "user-transition.h"
#include "memory.h"
#include "user-task.h"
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
extern void user_probe_enter_ms3(uint64_t root,uint64_t entry,uint64_t stack,uint64_t arg1,uint64_t arg2,uint64_t arg3);
extern void user_probe_enter_ms(uint64_t root,uint64_t entry,uint64_t stack,uint64_t arg1,uint64_t arg2);
extern void user_probe_int(void),user_probe_gp(void),user_probe_pf(void);
static uint64_t gdt[7] __attribute__((aligned(16)));
static struct tss64 tss;
static uint8_t entry_stack[16384] __attribute__((aligned(16)));
static int installed;
static unsigned stage,mode_attempt;
static struct user_syscall_state syscall_state;
static struct user_tasks tasks;
static int tasks_active,winapi_active;
static unsigned pid_requests;
static struct user_image *driver_active;
static unsigned driver_requests;
static uint64_t cr3(void);
static _Alignas(16) uint8_t kernel_fx[512];
static uint64_t read_fs(void){
    uint32_t a,d;__asm__ volatile("rdmsr":"=a"(a),"=d"(d):"c"(0xc0000100));
    return ((uint64_t)d<<32)|a;
}
static void write_fs(uint64_t v){
    __asm__ volatile("wrmsr"::"c"(0xc0000100),"a"((uint32_t)v),"d"((uint32_t)(v>>32)):"memory");
}
static uint64_t read_gs(void){
    uint32_t a,d;__asm__ volatile("rdmsr":"=a"(a),"=d"(d):"c"(0xc0000101));
    return ((uint64_t)d<<32)|a;
}
static void write_gs(uint64_t v){
    __asm__ volatile("wrmsr"::"c"(0xc0000101),"a"((uint32_t)v),"d"((uint32_t)(v>>32)):"memory");
}
static void save_fx(uint8_t *p){__asm__ volatile("fxsave64 (%0)"::"r"(p):"memory");}
static void restore_fx(const uint8_t *p){__asm__ volatile("fxrstor64 (%0)"::"r"(p):"memory");}
static void invalidate(uint64_t va){__asm__ volatile("invlpg (%0)"::"r"(va):"memory");}

/* Called only on the dedicated ring-0 entry stack with IF=0. A terminal
 * return preserves the original syscall registers for probe diagnostics. */
int user_probe_syscall(struct syscall_frame *f){
    if(driver_active){
        static const uint64_t seq[]={NINJA_SYS_NT_DEVICE_CREATE,NINJA_SYS_NT_DEVICE_CREATE,NINJA_SYS_NT_POOL_ALLOC,NINJA_SYS_NT_LINK_CREATE,NINJA_SYS_NT_IRP_COMPLETE,NINJA_SYS_NT_IRP_COMPLETE,NINJA_SYS_NT_IRP_COMPLETE,NINJA_SYS_NT_LINK_DELETE,NINJA_SYS_NT_POOL_FREE,NINJA_SYS_NT_DEVICE_DELETE};
        if(!probe_active||cr3()!=driver_active->root||f->vector!=128||f->error||
           f->cs!=0x1b||f->ss!=0x23||f->flags&((3u<<12)|(1u<<9)|(1u<<14))||
           driver_requests>=sizeof(seq)/sizeof(seq[0])||f->rax!=seq[driver_requests])return 1;
        driver_requests++;
        f->rax=user_nt_device_call(driver_active,f->rax,f->rcx,f->rdx,f->r8,f->r9,f->rsp);
        return 0;
    }
    if(tasks_active){
        if(!probe_active||tasks.current>=USER_TASK_COUNT||
           cr3()!=tasks.task[tasks.current].calls.image->root)return 1;
        unsigned prior=tasks.current;
        if(winapi_active){
            static const uint64_t sequence[]={NINJA_SYS_WIN_MODULE,NINJA_SYS_WIN_MODULE,NINJA_SYS_WIN_PROC,
                NINJA_SYS_GETPID,NINJA_SYS_WIN_PROC,NINJA_SYS_GETPID,NINJA_SYS_GETTID,NINJA_SYS_WIN_ALLOC,
                NINJA_SYS_WIN_ALLOC,NINJA_SYS_WIN_FREE,NINJA_SYS_WIN_FREE,NINJA_SYS_WIN_ALLOC,NINJA_SYS_WIN_FREE,
                NINJA_SYS_WIN_CREATE,NINJA_SYS_WIN_WRITE,NINJA_SYS_WIN_CLOSE,NINJA_SYS_WIN_CREATE,
                NINJA_SYS_WIN_READ,NINJA_SYS_WIN_CLOSE,NINJA_SYS_WIN_CLOSE,NINJA_SYS_EXIT};
            static const uint64_t pid_sequence[]={NINJA_SYS_GETPID};
            static const uint64_t disk_sequence[]={NINJA_SYS_WIN_CREATE,NINJA_SYS_WIN_READ,NINJA_SYS_WIN_READ,NINJA_SYS_WIN_CLOSE,NINJA_SYS_EXIT};
            static const uint64_t write_sequence[]={NINJA_SYS_WIN_CREATE,NINJA_SYS_WIN_WRITE,NINJA_SYS_WIN_CLOSE,NINJA_SYS_EXIT};
            static const uint64_t dual_sequence[]={NINJA_SYS_WIN_TLS_ALLOC,NINJA_SYS_WIN_TLS_GET,NINJA_SYS_WIN_TLS_SET,NINJA_SYS_WIN_TLS_GET,
                NINJA_SYS_WIN_EVENT_CREATE,NINJA_SYS_WIN_THREAD_WAIT,NINJA_SYS_WIN_THREAD_CREATE,NINJA_SYS_WIN_THREAD_WAIT,NINJA_SYS_WIN_THREAD_CODE,NINJA_SYS_WIN_THREAD_WAIT,
                NINJA_SYS_GETTID,NINJA_SYS_WIN_TLS_GET,NINJA_SYS_WIN_TLS_SET,NINJA_SYS_WIN_TLS_GET,NINJA_SYS_WIN_EVENT_SET,
                NINJA_SYS_WIN_THREAD_WAIT,NINJA_SYS_WIN_THREAD_CODE,NINJA_SYS_WIN_THREAD_WAIT,NINJA_SYS_WIN_THREAD_EXIT,
                NINJA_SYS_WIN_THREAD_CODE,NINJA_SYS_WIN_CLOSE,NINJA_SYS_WIN_CLOSE,NINJA_SYS_WIN_TLS_GET,
                NINJA_SYS_WIN_EVENT_CREATE,NINJA_SYS_WIN_THREAD_WAIT,NINJA_SYS_WIN_THREAD_WAIT,NINJA_SYS_WIN_EVENT_RESET,
                NINJA_SYS_WIN_THREAD_WAIT,NINJA_SYS_WIN_EVENT_SET,NINJA_SYS_WIN_THREAD_WAIT,NINJA_SYS_WIN_CLOSE,
                NINJA_SYS_WIN_TLS_FREE,NINJA_SYS_WIN_TLS_GET,NINJA_SYS_WIN_TLS_ALLOC,NINJA_SYS_WIN_TLS_FREE,
                NINJA_SYS_WIN_HEAP_ALLOC,NINJA_SYS_WIN_HEAP_SIZE,NINJA_SYS_WIN_HEAP_REALLOC,NINJA_SYS_WIN_HEAP_REALLOC,
                NINJA_SYS_WIN_HEAP_SIZE,NINJA_SYS_WIN_HEAP_FREE,NINJA_SYS_WIN_HEAP_FREE,NINJA_SYS_WIN_HEAP_SIZE,NINJA_SYS_WIN_MODULE,NINJA_SYS_WIN_PROC,NINJA_SYS_WIN_PROC,NINJA_SYS_WIN_PROC,NINJA_SYS_WIN_PROC,
                NINJA_SYS_WIN_LOAD_W,NINJA_SYS_WIN_LOAD_A,NINJA_SYS_WIN_MODULE_A,NINJA_SYS_WIN_MODULE_FILENAME_W,
                NINJA_SYS_WIN_MODULE_FILENAME_W,NINJA_SYS_WIN_MODULE_FILENAME_A,NINJA_SYS_WIN_FREE_LIBRARY,NINJA_SYS_WIN_FREE_LIBRARY,
                NINJA_SYS_WIN_FREE_LIBRARY,NINJA_SYS_WIN_LOAD_A,NINJA_SYS_GETPID,NINJA_SYS_EXIT};
            unsigned count=winapi_active==5?sizeof(dual_sequence)/sizeof(dual_sequence[0]):winapi_active==4?4u:winapi_active==3?5u:winapi_active==2?sizeof(sequence)/sizeof(sequence[0]):1u;
            const uint64_t *seq=winapi_active==5?dual_sequence:winapi_active==4?write_sequence:winapi_active==3?disk_sequence:winapi_active==2?sequence:pid_sequence;
            if(pid_requests>=count||f->rax!=seq[pid_requests])return 1;
            pid_requests++;
        }
        if(tasks.shared)save_fx(tasks.task[prior].fx);
        int action=user_tasks_call(&tasks,f);
        if(action)return 1;
        uint64_t next=tasks.task[tasks.current].calls.image->root;
        if(cr3()!=next)__asm__ volatile("mov %0,%%cr3"::"r"(next):"memory");
        if(tasks.shared&&prior!=tasks.current){
            if(tasks.win_threads)write_gs(tasks.task[tasks.current].tls_base);
            else write_fs(tasks.task[tasks.current].tls_base);
            restore_fx(tasks.task[tasks.current].fx);
        }
        return 0;
    }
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
/* Controlled return boundary for the embedded import-free PE only.
 * Windows x64 entry sees RSP % 16 == 8 and 32 bytes of caller shadow space.
 * RET deliberately targets an unmapped user page; a precisely checked
 * instruction-fetch fault captures RAX without inventing a Windows syscall.
 * Any other exception or native syscall is a test failure. */
static int run_windows_fixture(struct user_image *pe,uint64_t old,uint64_t expected){
    uint64_t pte,sp=pe->stack_top-40;
    const uint8_t *alias;
    const uint64_t sentinel=USER_IMAGE_BASE+6*USER_IMAGE_PAGE;
    if(pe->entry!=USER_IMAGE_BASE+USER_IMAGE_PAGE||
       !user_image_lookup(pe,pe->entry,&pte,&alias)||
       (pte&(USER_IMAGE_PTE_NX|7))!=5||
       user_image_lookup(pe,sentinel,&pte,&alias)||
       !user_image_lookup(pe,sp,&pte,&alias)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    for(unsigned i=0;i<40;i++)if(alias[i])return 0;
    for(unsigned i=0;i<8;i++)((uint8_t *)alias)[i]=(uint8_t)(sentinel>>(8*i));
    user_syscall_init(&syscall_state,0);
    user_probe_enter(pe->root,pe->entry,sp,0);
    return cr3()==old&&!probe_active&&probe_result.cr3==pe->root&&
        probe_result.vector==14&&probe_result.error==20&&
        probe_result.rip==sentinel&&probe_result.cr2==sentinel&&
        probe_result.cs==0x1b&&probe_result.rsp==sp+8&&
        !(probe_result.flags&((3u<<12)|(1u<<9)|(1u<<14)))&&
        probe_result.rax==expected;
}
int user_transition_boot_test(struct user_image *s,struct user_image *other,struct user_image *windows,struct user_image *linked,struct user_image api[2],struct user_image *lifecycle,struct user_image *reloc){
    stage=1;mode_attempt=~0u;
    if(!s||!s->ready||s->entry!=USER_IMAGE_BASE||s->stack_top!=USER_IMAGE_LIMIT||
       !s->count||s->frames[0].phys!=s->root||probe_active||installed)return 0;
    if(!other||other->entry!=USER_IMAGE_BASE||other->stack_top!=USER_IMAGE_LIMIT||
       !user_tasks_init(&tasks,s,other)||other->frames[0].phys!=other->root)return 0;
    if(!windows||!windows->ready||!windows->count||windows->stack_top!=USER_IMAGE_LIMIT||
       windows->frames[0].phys!=windows->root||windows->root==s->root||
       windows->root==other->root)return 0;
    if(!linked||!linked->ready||!linked->count||linked->stack_top!=USER_IMAGE_LIMIT||
       linked->frames[0].phys!=linked->root||linked->root==s->root||
       linked->root==other->root||linked->root==windows->root)return 0;
    if(!api)return 0;
    for(unsigned i=0;i<2;i++){
        struct user_image *p=&api[i];
        if(!p->ready||!p->count||p->stack_top!=USER_IMAGE_LIMIT||
           p->frames[0].phys!=p->root||p->root==s->root||p->root==other->root||
           p->root==windows->root||p->root==linked->root)return 0;
    }
    if(api[0].root==api[1].root)return 0;
    if(!lifecycle||!lifecycle->ready||!lifecycle->count||lifecycle->stack_top!=USER_IMAGE_LIMIT||
       lifecycle->frames[0].phys!=lifecycle->root||lifecycle->root==s->root||
       lifecycle->root==other->root||lifecycle->root==windows->root||lifecycle->root==linked->root||
       lifecycle->root==api[0].root||lifecycle->root==api[1].root)return 0;
    if(!reloc||!reloc->ready||!reloc->count||reloc->stack_top!=USER_IMAGE_LIMIT||
       reloc->frames[0].phys!=reloc->root||reloc->root==s->root||reloc->root==other->root||
       reloc->root==windows->root||reloc->root==linked->root||reloc->root==api[0].root||
       reloc->root==api[1].root||reloc->root==lifecycle->root)return 0;
    uint64_t flags,c0,c4,c2,old=cr3();
    __asm__ volatile("pushfq; popq %0":"=r"(flags));
    __asm__ volatile("mov %%cr0,%0":"=r"(c0));
    __asm__ volatile("mov %%cr4,%0":"=r"(c4));
    __asm__ volatile("mov %%cr2,%0":"=r"(c2));
    if((flags&(1u<<9))||!(c0&(1u<<16))||
       (c4&((1u<<12)|(1u<<17)))||old!=(uintptr_t)pml4||s->root==old||other->root==old||
       (pml4[0]&7)!=3)return 0;
    uint32_t a,b,c,d;cpuid(0x80000000,&a,&b,&c,&d);
    if(a<0x80000001)return 0;
    cpuid(0x80000001,&a,&b,&c,&d);
    if(!(d&(1u<<20)))return 0; /* NX must be supported */
    uint64_t *root=(uint64_t *)s->frames[0].bytes;
    uint64_t *root2=(uint64_t *)other->frames[0].bytes;
    for(unsigned i=0;i<512;i++)if((i==32)!=!!root[i]||(i==32)!=!!root2[i])return 0;
    uint64_t *root3=(uint64_t *)windows->frames[0].bytes;
    uint64_t *root4=(uint64_t *)linked->frames[0].bytes;
    for(unsigned i=0;i<512;i++)if((i==32)!=!!root3[i]||(i==32)!=!!root4[i])return 0;
    if((root[32]&7)!=7||(root2[32]&7)!=7||(root3[32]&7)!=7||(root4[32]&7)!=7||
       windows->root==old||linked->root==old)return 0;
    uint64_t *api_roots[2];
    for(unsigned i=0;i<2;i++){
        api_roots[i]=(uint64_t *)api[i].frames[0].bytes;
        if(api[i].root==old||(api_roots[i][32]&7)!=7)return 0;
        for(unsigned j=0;j<512;j++)if((j==32)!=!!api_roots[i][j])return 0;
    }
    uint64_t *life_root=(uint64_t *)lifecycle->frames[0].bytes;
    if(lifecycle->root==old||(life_root[32]&7)!=7)return 0;
    for(unsigned i=0;i<512;i++)if((i==32)!=!!life_root[i])return 0;
    uint64_t *reloc_root=(uint64_t *)reloc->frames[0].bytes;
    if(reloc->root==old||(reloc_root[32]&7)!=7)return 0;
    for(unsigned i=0;i<512;i++)if((i==32)!=!!reloc_root[i])return 0;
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
    reloc_root[0]=life_root[0]=api_roots[0][0]=api_roots[1][0]=root4[0]=root3[0]=root2[0]=root[0]=pml4[0]&~USER_IMAGE_PTE_USER;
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
    if(ok){
        stage=6;mode_attempt=7;tasks_active=1;
        user_probe_enter(s->root,s->entry,s->stack_top,7);
        if(cr3()!=old)return 0;
        tasks_active=0;
        ok=!probe_active&&probe_result.vector==128&&!probe_result.error&&
           probe_result.cr3==other->root&&tasks.current==1&&tasks.switches==5;
        for(unsigned i=0;i<USER_TASK_COUNT;i++){
            struct user_task *p=&tasks.task[i];
            uint64_t pte;const uint8_t *bytes;
            if(p->state!=TASK_EXITED||p->yields!=2||
               !p->calls.exited||p->calls.exit_status!=i+1||
               p->calls.written!=1||p->calls.consumed!=1||p->calls.stream[0]!=i+1||
               !user_image_lookup(p->calls.image,USER_IMAGE_BASE+8192,&pte,&bytes)||
               bytes[0]!=i+1)ok=0;
        }
    }
    if(ok){
        stage=7;mode_attempt=8;
        cpuid(1,&a,&b,&c,&d);
        if((d&((1u<<24)|(1u<<25)|(1u<<26)))!=((1u<<24)|(1u<<25)|(1u<<26))||
           (c4&(1u<<18))||!user_threads_init(&tasks,s))ok=0;
        else{
            /* Single CPU, IRQs off; temporarily enable legacy x87/SSE only.
             * Save/restore original FS base and kernel FPU/control state. */
            uint64_t fs=read_fs(),test0=(c0&~UINT64_C(12))|2,test4=c4|(3u<<9);
            __asm__ volatile("mov %0,%%cr0; mov %1,%%cr4"::"r"(test0),"r"(test4):"memory");
            save_fx(kernel_fx);restore_fx(tasks.task[0].fx);
            write_fs(tasks.task[0].tls_base);s->invalidate=invalidate;
            tasks_active=1;
            user_probe_enter(s->root,s->entry,s->stack_top,8);
            if(cr3()!=old)return 0;
            tasks_active=0;
            ok=!probe_active&&probe_result.vector==128&&!probe_result.error&&
               probe_result.cr3==s->root&&tasks.current==1&&tasks.switches==5;
            for(unsigned i=0;i<USER_TASK_COUNT;i++){
                struct user_task *p=&tasks.task[i];uint64_t pte;const uint8_t *bytes;
                if(p->state!=TASK_EXITED||p->yields!=2||!p->calls.exited||
                   p->calls.exit_status!=i+1||
                   !user_image_lookup(s,p->tls_base,&pte,&bytes)||bytes[0]!=i+1)ok=0;
            }
            uint64_t pte;const uint8_t *bytes;
            if(user_image_lookup(s,USER_IMAGE_HEAP_BASE,&pte,&bytes)||
               !user_image_lookup(s,USER_IMAGE_BASE+8192,&pte,&bytes)||bytes[0]!=3||
               s->heap_failed)ok=0;
            if(ok){
                stage=8;mode_attempt=9;
                if(!user_thread_session_init(&tasks,s))ok=0;
                else{
                    restore_fx(tasks.task[0].fx);write_fs(tasks.task[0].tls_base);
                    tasks_active=1;
                    user_probe_enter(s->root,s->entry,s->stack_top,9);
                    if(cr3()!=old)return 0;
                    tasks_active=0;
                    ok=!probe_active&&probe_result.vector==128&&!probe_result.error&&
                       probe_result.cr3==s->root&&tasks.current==0&&tasks.switches==8&&
                       tasks.next_tid==5&&tasks.task[0].state==TASK_EXITED&&
                       tasks.task[0].calls.exit_status==0x126&&tasks.task[1].state==TASK_EMPTY&&
                       tasks.files.length==300&&tasks.files.next_id==11;
                    for(unsigned i=0;i<USER_FILE_SLOTS;i++)
                        if(tasks.files.handle[i].id)ok=0;
                    for(unsigned i=0;i<300;i++)
                        if(tasks.files.ram[i]!=(uint8_t)i)ok=0;
                    for(unsigned i=0;i<USER_NAMED_FILES;i++){
                        if(tasks.files.named[i].name_len||tasks.files.named[i].length)ok=0;
                        for(unsigned j=0;j<USER_FILE_CAPACITY;j++)
                            if(tasks.files.named[i].ram[j])ok=0;
                    }
                }
            }
            s->invalidate=0;
            write_fs(fs);restore_fx(kernel_fx);
            __asm__ volatile("mov %0,%%cr4; mov %1,%%cr0"::"r"(c4),"r"(c0):"memory");
        }
    }
    if(ok){
        stage=9;mode_attempt=10;
        ok=run_windows_fixture(windows,old,110);
        if(cr3()!=old)return 0;
    }
    if(ok){
        stage=10;mode_attempt=11;
        ok=run_windows_fixture(linked,old,110);
        if(cr3()!=old)return 0;
    }
    if(ok){
        stage=11;mode_attempt=12;
        ok=user_tasks_init(&tasks,&api[0],&api[1]);
        for(unsigned i=0;ok&&i<2;i++){
            /* Test-only selection, not a Windows scheduler. The same
             * EXE and DLL run in distinct kernel-owned process contexts. */
            tasks.current=i;tasks.task[i].state=TASK_RUNNING;
            tasks_active=winapi_active=1;pid_requests=0;
            ok=run_windows_fixture(&api[i],old,tasks.task[i].pid);
            if(cr3()!=old)return 0;
            tasks_active=winapi_active=0;
            ok=ok&&pid_requests==1&&tasks.current==i&&tasks.task[i].pid==i+1&&
                tasks.task[i].state==TASK_RUNNING;
            tasks.task[i].state=TASK_EXITED;
        }
    }
    if(ok){
        stage=12;mode_attempt=13;
        ok=user_tasks_init(&tasks,&api[0],lifecycle);
        if(ok)ok=user_image_win_environment(lifecycle,tasks.task[1].pid,tasks.task[1].tid,
            "C:\\Ninja\\windows-lifecycle-probe.exe","windows-lifecycle-probe.exe --self-test");
        if(ok){
            /* API process is already tested and remains dormant. The
             * lifecycle image has one thread, no DllMain or process handles.
             * A real ExitProcess import must terminate via the native task
             * service, rather than returning through the test fault sentinel. */
            tasks.current=1;tasks.task[0].state=TASK_EXITED;tasks.task[1].state=TASK_RUNNING;
            const uint64_t expected=(tasks.task[1].pid<<8)|tasks.task[1].tid;
            tasks_active=1;winapi_active=2;pid_requests=0;
            const uint64_t gs=read_gs();
            write_gs(USER_IMAGE_WIN_TEB);
            lifecycle->invalidate=invalidate;
            user_probe_enter(lifecycle->root,lifecycle->entry,lifecycle->stack_top-40,0);
            const uint64_t observed_gs=read_gs();
            write_gs(gs);
            lifecycle->invalidate=0;
            if(cr3()!=old)return 0;
            tasks_active=winapi_active=0;
            uint64_t pte;const uint8_t *bytes;
            ok=!lifecycle->heap_failed&&!user_image_lookup(lifecycle,USER_IMAGE_HEAP_BASE,&pte,&bytes)&&
                !user_image_lookup(lifecycle,USER_IMAGE_HEAP_BASE+USER_IMAGE_PAGE,&pte,&bytes)&&observed_gs==USER_IMAGE_WIN_TEB&&read_gs()==gs&&!probe_active&&pid_requests==21&&tasks.current==1&&expected==514&&
                probe_result.vector==128&&!probe_result.error&&probe_result.cs==0x1b&&
                probe_result.cr3==lifecycle->root&&probe_result.rax==NINJA_SYS_EXIT&&
                probe_result.rdi==expected&&tasks.task[1].state==TASK_EXITED&&
                tasks.win_files[1].named[0].length==4&&tasks.win_files[1].named[0].ram[0]=='N'&&
                !tasks.win_files[1].handle[0].id&& !tasks.win_files[0].named[0].name_len&&
                tasks.task[1].calls.exited&&tasks.task[1].calls.exit_status==expected;
        }
    }
    if(ok){
        stage=13;mode_attempt=14;
        ok=run_windows_fixture(reloc,old,110);
        if(cr3()!=old)return 0;
    }
    tasks=(struct user_tasks){0};
    user_syscall_init(&syscall_state,0);
    idt[128]=old_int;idt[14]=old_pf;idt[13]=old_gp;
    reloc_root[0]=life_root[0]=api_roots[0][0]=api_roots[1][0]=root4[0]=root3[0]=root2[0]=root[0]=0;
    __asm__ volatile("":::"memory");
    write_efer(efer);
    __asm__ volatile("mov %0,%%cr2"::"r"(c2):"memory");
    if(ok&&!probe_active&&cr3()==old&&read_efer()==efer){stage=5;return 1;}
    return 0;
}

/* Second isolated transition, only from the embedded driver boot test.
 * The ordinary driver task guards remain enabled; no native syscalls
 * or kernel driver callbacks are available during this CPL3 execution. */
static uint64_t driver_u64(const uint8_t *b){
    uint64_t v=0;for(unsigned i=0;i<8;i++)v|=(uint64_t)b[i]<<(8*i);return v;
}
static int driver_callback(struct user_image *pe,uint64_t old,uint64_t entry,uint64_t a,uint64_t b,unsigned expected_requests){
    const uint64_t sentinel=USER_IMAGE_LIMIT-5*USER_IMAGE_PAGE;
    uint64_t pte,sp=pe->stack_top-40;const uint8_t *code,*stack;
    if(entry<pe->entry||entry>=USER_IMAGE_WIN_DLL||
       !user_image_lookup(pe,entry,&pte,&code)||(pte&(USER_IMAGE_PTE_NX|7))!=5||
       !user_image_lookup(pe,sp,&pte,&stack)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    for(unsigned i=0;i<40;i++)((uint8_t *)stack)[i]=0;
    for(unsigned i=0;i<8;i++)((uint8_t *)stack)[i]=(uint8_t)(sentinel>>(8*i));
    driver_active=pe;
    user_probe_enter_ms(pe->root,entry,sp,a,b);
    driver_active=0;
    return cr3()==old&&!probe_active&&driver_requests==expected_requests&&
        probe_result.cr3==pe->root&&probe_result.vector==14&&probe_result.error==20&&
        probe_result.rip==sentinel&&probe_result.cr2==sentinel&&probe_result.cs==0x1b&&
        probe_result.rsp==sp+8&&probe_result.rax==0&&
        !(probe_result.flags&((3u<<12)|(1u<<9)|(1u<<14)));
}
int user_transition_driver_test(struct user_image *pe){
    uint64_t old=cr3(),flags,c2,pte;
    const uint8_t *stack,*object,*code;
    const uint64_t sentinel=USER_IMAGE_LIMIT-5*USER_IMAGE_PAGE;
    stage=15;mode_attempt=17;
    __asm__ volatile("pushfq; popq %0":"=r"(flags));
    __asm__ volatile("mov %%cr2,%0":"=r"(c2));
    if(!installed||probe_active||tasks_active||(flags&(1u<<9))||old!=(uintptr_t)pml4||
       !pe||!pe->ready||!pe->driver_probe||!pe->driver_environment||pe->winapi||
       !pe->count||pe->root==old||pe->frames[0].phys!=pe->root||
       pe->stack_top!=USER_IMAGE_LIMIT||pe->entry!=USER_IMAGE_BASE+USER_IMAGE_PAGE||
       !user_image_lookup(pe,pe->entry,&pte,&code)||(pte&(USER_IMAGE_PTE_NX|7))!=5||
       user_image_lookup(pe,sentinel,&pte,&code)||
       !user_image_lookup(pe,pe->stack_top-40,&pte,&stack)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
       !user_image_lookup(pe,USER_IMAGE_DRIVER_OBJECT,&pte,&object)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    for(unsigned i=0;i<40;i++)if(stack[i])return 0;
    for(unsigned i=0;i<8;i++)if(object[0x68+i])return 0;
    uint64_t *root=(uint64_t *)pe->frames[0].bytes;
    for(unsigned i=0;i<512;i++)if((i==32)!=!!root[i])return 0;
    if((root[32]&7)!=7||(pml4[0]&7)!=3)return 0;
    struct gdtr id;__asm__ volatile("sidt %0":"=m"(id));
    if(id.limit<sizeof(struct gate)*129-1||id.base>=PMM_LOW_LIMIT)return 0;
    struct gate *idt=(struct gate *)(uintptr_t)id.base;
    if(!gate_empty(idt[128])||idt[13].attr!=0x8e||idt[14].attr!=0x8e||
       idt[13].sel!=8||idt[14].sel!=8)return 0;
    struct gate old_gp=idt[13],old_pf=idt[14],old_int=idt[128];
    uint64_t efer=read_efer();write_efer(efer|(1u<<11));
    if(!(read_efer()&(1u<<11))){write_efer(efer);return 0;}
    root[0]=pml4[0]&~USER_IMAGE_PTE_USER;
    idt[13]=make_gate(user_probe_gp,0x8e);idt[14]=make_gate(user_probe_pf,0x8e);
    idt[128]=make_gate(user_probe_int,0xee);
    user_syscall_init(&syscall_state,0);
    __asm__ volatile("":::"memory");
    driver_requests=0;
    int good=driver_callback(pe,old,pe->entry,USER_IMAGE_DRIVER_OBJECT,USER_IMAGE_DRIVER_REGISTRY,4);
    if(cr3()!=old)return 0;
    uint64_t unload=driver_u64(object+0x68),dispatch=driver_u64(object+0x70),close=driver_u64(object+0x80),ioctl=driver_u64(object+0xe0);
    if(good){
        good=unload&&dispatch&&close&&ioctl&&unload!=dispatch&&close!=dispatch&&close!=unload&&
            ioctl!=unload&&ioctl!=dispatch&&ioctl!=close&&pe->driver_device_live&&pe->driver_device_name[0]&&pe->driver_link_name[0]&&
            driver_u64(object+8)==USER_IMAGE_DRIVER_DEVICE&&!(object[0x530]&0x80)&&user_nt_irp_begin(pe);
    }
    if(good){
        mode_attempt=18;
        good=driver_callback(pe,old,dispatch,USER_IMAGE_DRIVER_DEVICE,USER_IMAGE_DRIVER_IRP,5);
        if(cr3()!=old)return 0;
        if(good)good=user_nt_irp_finish(pe)&&object[0x700]==0x5c&&user_nt_irp_begin_ioctl(pe);
    }
    if(good){
        mode_attempt=24;
        good=driver_callback(pe,old,ioctl,USER_IMAGE_DRIVER_DEVICE,USER_IMAGE_DRIVER_IRP,6);
        if(cr3()!=old)return 0;
        if(good)good=user_nt_irp_finish(pe)&&object[0x700]==0x5d&&user_nt_irp_begin_close(pe);
    }
    if(good){
        mode_attempt=21;
        good=driver_callback(pe,old,close,USER_IMAGE_DRIVER_DEVICE,USER_IMAGE_DRIVER_IRP,7);
        if(cr3()!=old)return 0;
        if(good)good=user_nt_irp_finish(pe)&&object[0x700]==0x5b;
    }
    if(good){
        mode_attempt=19;
        good=driver_callback(pe,old,unload,USER_IMAGE_DRIVER_OBJECT,0,10);
        if(cr3()!=old)return 0;
    }
    idt[128]=old_int;idt[14]=old_pf;idt[13]=old_gp;root[0]=0;
    __asm__ volatile("":::"memory");
    write_efer(efer);__asm__ volatile("mov %0,%%cr2"::"r"(c2):"memory");
    for(unsigned i=0;i<8;i++)if(object[8+i])return 0;
    for(unsigned i=0x500;i<0x740;i++)if(object[i])return 0;
    const uint8_t *pool;
    if(!user_image_lookup(pe,USER_IMAGE_DRIVER_POOL,&pte,&pool)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    for(unsigned i=0;i<USER_IMAGE_PAGE;i++)if(pool[i])return 0;
    for(unsigned i=0;i<USER_IMAGE_DRIVER_POOL_COUNT;i++)if(pe->driver_pool_tag[i])return 0;
    for(unsigned i=0;i<USER_IMAGE_DRIVER_NAME_MAX;i++)if(pe->driver_device_name[i]||pe->driver_link_name[i])return 0;
    return good&&!probe_active&&driver_requests==10&&!pe->driver_device_live&&pe->driver_irp_state==9&&
        read_efer()==efer&&cr3()==old;

}

/* Invoke only the validated entry of the embedded original NTDLL.
 * No kernel service is exposed during DllMain. The reserved argument is
 * a nonzero user address for a static process attach/termination callback. */
static int win_loader_callback(struct user_image *pe,uint64_t old,unsigned reason,int tls){
    const uint64_t sp=pe->stack_top-40,sentinel=USER_IMAGE_LIMIT-5*USER_IMAGE_PAGE;
    const uint8_t *alias;uint64_t pte,entry=tls?pe->win_tls_callback:pe->win_nt_dll_entry;
    uint64_t module=tls?USER_IMAGE_BASE:USER_IMAGE_WIN_DLL2,limit=tls?USER_IMAGE_WIN_DLL:USER_IMAGE_HEAP_BASE;
    if(!entry||entry<module||entry>=limit||
       !user_image_lookup(pe,entry,&pte,&alias)||(pte&(USER_IMAGE_PTE_NX|7))!=5||
       user_image_lookup(pe,sentinel,&pte,&alias)||
       !user_image_lookup(pe,sp,&pte,&alias)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    for(unsigned i=0;i<40;i++)((uint8_t *)alias)[i]=0;
    for(unsigned i=0;i<8;i++)((uint8_t *)alias)[i]=(uint8_t)(sentinel>>(8*i));
    user_syscall_init(&syscall_state,0);
    user_probe_enter_ms3(pe->root,entry,sp,module,reason,tls?0:USER_IMAGE_WIN_PEB_DUAL);
    if(cr3()!=old)return 0;
    for(unsigned i=0;i<40;i++)((uint8_t *)alias)[i]=0;
    return !probe_active&&probe_result.cr3==pe->root&&probe_result.vector==14&&probe_result.error==20&&
        probe_result.rip==sentinel&&probe_result.cr2==sentinel&&probe_result.cs==0x1b&&
        probe_result.rsp==sp+8&&(tls||probe_result.rax==1)&&!(probe_result.flags&((3u<<12)|(1u<<9)|(1u<<14)));
}
/* Separate synchronous, trusted PE fixture after storage discovery. The
 * caller supplies a read-only snapshot or receives captured RAM output,
 * never a device callback.
 * The early boot test has already installed the persistent TSS/GDT. */
static int transition_win_test(struct user_image *dormant,struct user_image *pe,const uint8_t *data,unsigned length,uint32_t expected,uint8_t *output,unsigned *out_len,int dual){
    int writing=output&&out_len;
    if(writing)*out_len=0;
    uint64_t flags,old=cr3(),c2,c0=0,c4=0;
    __asm__ volatile("pushfq; popq %0":"=r"(flags));
    __asm__ volatile("mov %%cr2,%0":"=r"(c2));
    if(!installed||probe_active||(flags&(1u<<9))||old!=(uintptr_t)pml4||
       !pe||!pe->ready||!pe->count||pe->root==old||pe->frames[0].phys!=pe->root||
       !!pe->win_multi!=!!dual)return 0;
    if(dual){
        uint32_t a,b,c,d;cpuid(1,&a,&b,&c,&d);
        __asm__ volatile("mov %%cr0,%0; mov %%cr4,%1":"=r"(c0),"=r"(c4));
        if((d&((1u<<24)|(1u<<25)|(1u<<26)))!=((1u<<24)|(1u<<25)|(1u<<26))||(c4&(1u<<18)))return 0;
        if(!user_image_win_environment(pe,2,2,"C:\\Ninja\\windows-dual-probe.exe","windows-dual-probe.exe"))return 0;
    }
    if(dual?!user_win_thread_session_init(&tasks,pe):!user_tasks_init(&tasks,dormant,pe))return 0;
    if(!dual&&(!user_image_win_environment(pe,tasks.task[1].pid,tasks.task[1].tid,
        writing?"C:\\Ninja\\windows-write-probe.exe":"C:\\Ninja\\windows-storage-probe.exe",
        writing?"windows-write-probe.exe":"windows-storage-probe.exe")||
       (!writing&&!user_files_seed_readonly(&tasks.win_files[1],data,length))))return 0;
    uint64_t *root=(uint64_t *)pe->frames[0].bytes;
    for(unsigned i=0;i<512;i++)if((i==32)!=!!root[i])return 0;
    if((root[32]&7)!=7||(pml4[0]&7)!=3)return 0;
    struct gdtr id;__asm__ volatile("sidt %0":"=m"(id));
    if(id.limit<sizeof(struct gate)*129-1||id.base>=PMM_LOW_LIMIT)return 0;
    struct gate *idt=(struct gate *)(uintptr_t)id.base;
    if(!gate_empty(idt[128])||idt[13].attr!=0x8e||idt[14].attr!=0x8e||
       idt[13].sel!=8||idt[14].sel!=8)return 0;
    struct gate old_gp=idt[13],old_pf=idt[14],old_int=idt[128];
    uint64_t efer=read_efer(),gs=read_gs();
    write_efer(efer|(1u<<11));
    if(!(read_efer()&(1u<<11))){write_efer(efer);return 0;}
    root[0]=pml4[0]&~USER_IMAGE_PTE_USER;
    idt[13]=make_gate(user_probe_gp,0x8e);idt[14]=make_gate(user_probe_pf,0x8e);
    idt[128]=make_gate(user_probe_int,0xee);
    unsigned primary=dual?0:1;tasks.current=primary;if(!dual)tasks.task[0].state=TASK_EXITED;tasks.task[primary].state=TASK_RUNNING;
    stage=dual?16:14;mode_attempt=dual?22:writing?16:15;
    write_gs(USER_IMAGE_WIN_TEB);
    tasks_active=winapi_active=0;
    int good=!dual||win_loader_callback(pe,old,1,0);
    if(cr3()!=old)return 0;
    if(good&&dual){
        const uint8_t *block;uint64_t pte;
        mode_attempt=25;
        good=pe->win_tls_bytes==8&&pe->win_tls_zero==8&&win_loader_callback(pe,old,1,1);
        if(cr3()!=old)return 0;
        if(good)good=user_image_lookup(pe,USER_IMAGE_WIN_TLS_BLOCK,&pte,&block)&&
            driver_u64(block)==NINJA_WIN_TLS_INIT&&driver_u64(block+8)==NINJA_WIN_TLS_ATTACHED;
    }
    if(good){
        mode_attempt=dual?20:writing?16:15;tasks_active=1;winapi_active=dual?5:writing?4:3;pid_requests=0;
        pe->invalidate=invalidate;
        if(dual){
            uint64_t test0=(c0&~UINT64_C(12))|2,test4=c4|(3u<<9);
            __asm__ volatile("mov %0,%%cr0; mov %1,%%cr4"::"r"(test0),"r"(test4):"memory");
            save_fx(kernel_fx);restore_fx(tasks.task[primary].fx);
        }
        user_probe_enter(pe->root,pe->entry,pe->stack_top-40,0);
        if(dual){
            restore_fx(kernel_fx);
            __asm__ volatile("mov %0,%%cr4; mov %1,%%cr0"::"r"(c4),"r"(c0):"memory");
        }
        pe->invalidate=0;
        tasks_active=winapi_active=0;
        if(cr3()!=old)return 0;
        good=!probe_active&&pid_requests==(dual?60u:writing?4u:5u)&&probe_result.cs==0x1b&&probe_result.vector==128&&
            probe_result.error==0&&probe_result.cr3==pe->root&&probe_result.rax==NINJA_SYS_EXIT&&
            probe_result.rdi==expected&&tasks.task[primary].state==TASK_EXITED&&
            tasks.task[primary].calls.exit_status==expected&&!tasks.win_files[primary].handle[0].id&&!pe->win_tls_allocated&&
            (!dual||(!tasks.win_thread_handle&&tasks.switches==4&&tasks.task[1].state==TASK_EMPTY&&!tasks.wait_event_handle));
    }
    if(good&&dual)for(unsigned i=0;i<USER_IMAGE_WIN_HEAP_BLOCKS;i++)if(pe->win_heap[i].address)good=0;
    if(good&&dual&&(pe->win_module_refs[0]||pe->win_module_refs[1]))good=0;
    if(good&&dual){
        const uint8_t *block;uint64_t pte;
        mode_attempt=26;good=win_loader_callback(pe,old,0,1);
        if(cr3()!=old)return 0;
        if(good)good=user_image_lookup(pe,USER_IMAGE_WIN_TLS_BLOCK,&pte,&block)&&
            driver_u64(block)==NINJA_WIN_TLS_INIT&&driver_u64(block+8)==NINJA_WIN_TLS_DETACHED;
    }
    if(good&&dual){
        mode_attempt=23;good=win_loader_callback(pe,old,0,0);
        if(cr3()!=old)return 0;
    }
    write_gs(gs);
    idt[128]=old_int;idt[14]=old_pf;idt[13]=old_gp;root[0]=0;
    write_efer(efer);__asm__ volatile("mov %0,%%cr2"::"r"(c2):"memory");
    good=good&&read_gs()==gs&&read_efer()==efer&&cr3()==old;
    if(good&&writing){
        const struct user_named_file *f=&tasks.win_files[1].named[0];
        static const char path[]="/tmp/disk.txt";
        if(f->name_len!=sizeof(path)-1||!f->length||f->length>NINJA_IO_LIMIT||f->readonly)good=0;
        for(unsigned i=0;good&&i<sizeof(path)-1;i++)if(f->path[i]!=path[i])good=0;
        for(unsigned i=0;good&&i<USER_FILE_SLOTS;i++)if(tasks.win_files[1].handle[i].id)good=0;
        if(good){for(unsigned i=0;i<f->length;i++)output[i]=f->ram[i];*out_len=f->length;}
    }
    tasks=(struct user_tasks){0};
    return good;
}

int user_transition_disk_test(struct user_image *dormant,struct user_image *pe,const uint8_t *data,unsigned length,uint32_t expected,uint8_t *output,unsigned *out_len){
    return transition_win_test(dormant,pe,data,length,expected,output,out_len,0);
}
int user_transition_dual_test(struct user_image *dormant,struct user_image *pe){
    return transition_win_test(dormant,pe,0,0,0x4e54,0,0,1);
}
