/* Compiler-generated Microsoft x64 ABI test. The PE linker consumes
 * the original object directly, retaining named relocation targets. */
#include "user-abi.h"
typedef unsigned long long u64;
typedef unsigned int u32;
typedef unsigned short u16;
typedef struct {u16 length,maximum;u32 pad;const u16 *buffer;} unicode_string;
extern void (*__imp_RtlInitUnicodeString)(unicode_string *,const u16 *);
extern u64 (*__imp_GetModuleHandleW)(const u16 *);
extern u64 (*__imp_GetProcAddress)(u64,const char *);
extern u32 (*__imp_GetCurrentProcessId)(void);
extern void (*__imp_ExitProcess)(u32);
extern const u16 *(*__imp_GetCommandLineW)(void);
extern void (*__imp_RtlMoveMemory)(void *,const void *,u64);
const u16 name[]={78,84,0},module[]={78,84,68,76,76,46,68,76,76,0};
const char symbol[]="RtlInitUnicodeString",move_symbol[]="RtlMoveMemory";
const u16 *volatile relocated_name=name;
extern volatile u32 ninja_tls_index;
extern u32 (*__imp_TlsAlloc)(void);
extern int (*__imp_TlsFree)(u32);
extern void *(*__imp_TlsGetValue)(u32);
extern int (*__imp_TlsSetValue)(u32,void *);
extern u32 (*__imp_GetLastError)(void);
extern void (*__imp_SetLastError)(u32);
extern void *(*__imp_GetProcessHeap)(void);
extern void *(*__imp_HeapAlloc)(void *,u32,u64);
extern int (*__imp_HeapFree)(void *,u32,void *);
extern void *(*__imp_HeapReAlloc)(void *,u32,void *,u64);
extern u64 (*__imp_HeapSize)(void *,u32,void *);
static u64 gs60(void){u64 p;__asm__("mov %%gs:0x60,%0":"=r"(p));return p;}
static u64 gs40(void){u64 p;__asm__("mov %%gs:0x40,%0":"=r"(p));return p;}
static u64 read64(u64 p){return *(const volatile u64 *)p;}
extern void *(*__imp_CreateThread)(void *,u64,u32 (*)(void *),void *,u32,u32 *);
extern u32 (*__imp_WaitForSingleObject)(void *,u32);
extern int (*__imp_GetExitCodeThread)(void *,u32 *);
extern int (*__imp_CloseHandle)(void *);
extern u32 (*__imp_GetCurrentThreadId)(void);
extern u64 (*__imp_GetModuleHandleA)(const char *);
extern u64 (*__imp_LoadLibraryW)(const u16 *);
extern u64 (*__imp_LoadLibraryA)(const char *);
extern int (*__imp_FreeLibrary)(u64);
extern u32 (*__imp_GetModuleFileNameW)(u64,u16 *,u32);
extern u32 (*__imp_GetModuleFileNameA)(u64,char *,u32);
const char kernel_name[]="KERNEL32.DLL",missing_name[]="missing.dll";
const char exe_path[]="C:\\Ninja\\windows-dual-probe.exe",nt_path[]="C:\\Ninja\\ntdll.dll";
extern void *(*__imp_CreateEventW)(void *,int,int,const u16 *);
extern int (*__imp_SetEvent)(void *);
extern int (*__imp_ResetEvent)(void *);
u32 windows_dual_worker(void *arg){
    u64 vector;__asm__("mov %%gs:0x58,%0":"=r"(vector));
    if(!vector)return 0;
    volatile u64 *tls=*(volatile u64 **)vector;
    if(!tls||tls[0]!=NINJA_WIN_TLS_INIT||tls[1]||
       __imp_GetCurrentThreadId()!=3||__imp_TlsGetValue(0)||
       !__imp_TlsSetValue(0,arg)||__imp_TlsGetValue(0)!=arg||!__imp_SetEvent(arg))return 0;
    return 0x4e59;
}
void windows_dual_entry(void){
    u64 vector;__asm__("mov %%gs:0x58,%0":"=r"(vector));
    if(!vector||ninja_tls_index)goto fail;
    volatile u64 *tls=*(volatile u64 **)vector;
    if(!tls||tls[0]!=NINJA_WIN_TLS_INIT||tls[1]!=NINJA_WIN_TLS_ATTACHED)goto fail;
    tls[1]=NINJA_WIN_TLS_RAN;
    u32 slot=__imp_TlsAlloc();
    if(slot!=0)goto fail;
    __imp_SetLastError(123);
    if(__imp_TlsGetValue(slot)||__imp_GetLastError())goto fail;
    if(!__imp_TlsSetValue(slot,(void *)tls))goto fail;
    u64 raw;__asm__ volatile("mov %%gs:0x1480,%0":"=r"(raw));
    if(raw!=(u64)tls||__imp_TlsGetValue(slot)!=(void *)tls)goto fail;
    u32 tid=0,exit_code=0;
    void *event=__imp_CreateEventW(0,0,0,0);
    if(!event||__imp_WaitForSingleObject(event,0)!=258)goto fail;
    void *thread=__imp_CreateThread(0,0,windows_dual_worker,event,0,&tid);
    if(!thread||tid!=3||__imp_WaitForSingleObject(thread,0)!=258||
       !__imp_GetExitCodeThread(thread,&exit_code)||exit_code!=259||
       __imp_WaitForSingleObject(event,0xffffffff)!=0||
       __imp_WaitForSingleObject(event,0)!=258||
       !__imp_GetExitCodeThread(thread,&exit_code)||exit_code!=259||
       __imp_WaitForSingleObject(thread,0xffffffff)!=0||
       !__imp_GetExitCodeThread(thread,&exit_code)||exit_code!=0x4e59||
       !__imp_CloseHandle(thread)||!__imp_CloseHandle(event)||__imp_TlsGetValue(slot)!=(void *)tls)goto fail;
    void *manual=__imp_CreateEventW(0,1,1,0);
    if(!manual||__imp_WaitForSingleObject(manual,0)||__imp_WaitForSingleObject(manual,0)||
       !__imp_ResetEvent(manual)||__imp_WaitForSingleObject(manual,0)!=258||
       !__imp_SetEvent(manual)||__imp_WaitForSingleObject(manual,0)||!__imp_CloseHandle(manual))goto fail;
    if(!__imp_TlsFree(slot))goto fail;
    __asm__ volatile("mov %%gs:0x1480,%0":"=r"(raw));
    if(raw||__imp_TlsGetValue(slot)||__imp_GetLastError()!=87)goto fail;
    if(__imp_TlsAlloc()!=slot||!__imp_TlsFree(slot))goto fail;
    void *heap=__imp_GetProcessHeap();
    if(!heap)goto fail;
    volatile unsigned char *allocation=__imp_HeapAlloc(heap,8,32);
    if(!allocation||allocation[0]||allocation[31]||__imp_HeapSize(heap,0,(void *)allocation)!=32)goto fail;
    allocation[0]=0x5a;allocation[31]=0xa5;
    if(__imp_HeapReAlloc(heap,8,(void *)allocation,64)!=(void *)allocation||allocation[32]||allocation[63])goto fail;
    volatile unsigned char *moved=__imp_HeapReAlloc(heap,8,(void *)allocation,5000);
    if(!moved||moved==allocation||moved[0]!=0x5a||moved[31]!=0xa5||moved[32]||moved[4999]||
       __imp_HeapSize(heap,0,(void *)moved)!=5000)goto fail;
    if(__imp_HeapFree(heap,0,(void *)(moved+1))||!__imp_HeapFree(heap,0,(void *)moved)||
       __imp_HeapSize(heap,0,(void *)moved)!=~0ull)goto fail;
    u64 peb=gs60();
    if(!peb)goto fail;
    u64 head=read64(peb+0x18)+0x20,third=read64(read64(read64(head)));
    if(read64(third)!=head||read64(third+0x20)!=0x1000000c0000ull||
       *(const volatile u16 *)read64(third+0x20)!=0x5a4d)goto fail;
    unicode_string s;
    __imp_RtlInitUnicodeString(&s,relocated_name);
    if(s.length!=4||s.maximum!=6||s.pad||s.buffer!=name||s.buffer[0]!=78||s.buffer[1]!=84)goto fail;
    u64 h=__imp_GetModuleHandleW(module);
    if(h!=0x1000000c0000ull)goto fail;
    u64 proc=__imp_GetProcAddress(h,symbol);
    if(proc!=(u64)__imp_RtlInitUnicodeString||__imp_GetProcAddress(h,(const char *)7)!=proc)goto fail;
    ((void (*)(unicode_string *,const u16 *))proc)(&s,0);
    if(s.length||s.maximum||s.pad||s.buffer)goto fail;
    const u16 *cmd=__imp_GetCommandLineW();
    if(!cmd||cmd!=(const u16 *)read64(read64(peb+0x20)+0x78)||cmd[0]!=119||cmd[1]!=105)goto fail;
    unsigned char bytes[6]={1,2,3,4,5,6};
    __imp_RtlMoveMemory(bytes+1,bytes,5);
    if(bytes[0]!=1||bytes[1]!=1||bytes[2]!=2||bytes[3]!=3||bytes[4]!=4||bytes[5]!=5)goto fail;
    u64 move=__imp_GetProcAddress(0x100000080000ull,move_symbol);
    if(move!=(u64)__imp_RtlMoveMemory||move!=__imp_GetProcAddress(h,move_symbol))goto fail;
    ((void (*)(void *,const void *,u64))move)(bytes,bytes+1,5);
    if(bytes[0]!=1||bytes[1]!=2||bytes[2]!=3||bytes[3]!=4||bytes[4]!=5||bytes[5]!=5)goto fail;
    u64 ntdll=__imp_LoadLibraryW(module),kernel=__imp_LoadLibraryA(kernel_name);
    if(ntdll!=h||kernel!=0x100000080000ull||__imp_GetModuleHandleA(kernel_name)!=kernel)goto fail;
    u16 path_w[64];char path_a[64];
    if(__imp_GetModuleFileNameW(ntdll,path_w,64)!=sizeof(nt_path)-1)goto fail;
    for(unsigned i=0;i<sizeof(nt_path);i++)if(path_w[i]!=(u16)nt_path[i])goto fail;
    if(__imp_GetModuleFileNameW(ntdll,path_w,2)!=2||path_w[0]!='C'||path_w[1]||__imp_GetLastError()!=122)goto fail;
    if(__imp_GetModuleFileNameA(0,path_a,64)!=sizeof(exe_path)-1)goto fail;
    for(unsigned i=0;i<sizeof(exe_path);i++)if(path_a[i]!=exe_path[i])goto fail;
    if(!__imp_FreeLibrary(ntdll)||!__imp_FreeLibrary(kernel)||__imp_FreeLibrary(kernel)||
       __imp_GetLastError()!=6||__imp_LoadLibraryA(missing_name)||__imp_GetLastError()!=126)goto fail;
    u32 pid=__imp_GetCurrentProcessId();
    if(pid!=2||pid!=gs40())goto fail;
    __imp_ExitProcess(0x4e54);
fail:
    __imp_ExitProcess(0);
}
