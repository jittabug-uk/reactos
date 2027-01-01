#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <asm/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "user-abi.h"

#define MS __attribute__((ms_abi))
#define MODULE UINT64_C(0x1000000c0000)
struct unicode_string {uint16_t length,maximum;uint32_t padding;const uint16_t *buffer;};
extern int MS NinjaDllEntry(uint64_t,unsigned,uint64_t);
extern void MS RtlInitUnicodeString(struct unicode_string *,const uint16_t *);
extern const uint16_t *MS GetCommandLineW(void);
extern void *MS GetProcessHeap(void);
extern void MS RtlMoveMemory(void *,const void *,uint64_t);
extern void MS ninja_tls_callback(uint64_t,unsigned,uint64_t);
extern uint32_t ninja_tls_index;
extern const uint64_t ninja_tls_start;
void (MS *__imp_RtlInitUnicodeString)(struct unicode_string *,const uint16_t *)=RtlInitUnicodeString;

int main(void){
    unsigned long old_gs;
    uint64_t teb[16]={0},peb[8]={0},params[16]={0};
    uint64_t tls_block[2]={ninja_tls_start,0},tls_vector[1]={(uintptr_t)tls_block};
    teb[11]=(uintptr_t)tls_vector;
    uint64_t reserved=(uintptr_t)peb;
    teb[12]=reserved;
    assert(syscall(SYS_arch_prctl,ARCH_GET_GS,&old_gs)==0);
    assert(syscall(SYS_arch_prctl,ARCH_SET_GS,teb)==0);
    const uint16_t value[]={'N','T',0};
    peb[4]=(uintptr_t)params;params[15]=(uintptr_t)value;
    peb[6]=UINT64_C(0x12345678);assert(GetProcessHeap()==(void *)(uintptr_t)peb[6]);
    assert(!GetCommandLineW());
    struct unicode_string result={1,1,1,value};
    RtlInitUnicodeString(&result,value);
    assert(!result.length&&!result.maximum&&!result.buffer&&!result.padding);
    assert(!NinjaDllEntry(MODULE,0,reserved));
    assert(!NinjaDllEntry(MODULE+1,1,reserved));
    assert(!NinjaDllEntry(MODULE,1,0));
    assert(!NinjaDllEntry(MODULE,1,reserved+1));
    assert(!NinjaDllEntry(MODULE,2,reserved));
    assert(NinjaDllEntry(MODULE,1,reserved)==1);
    assert(!NinjaDllEntry(MODULE,1,reserved));
    assert(GetCommandLineW()==value);
    RtlInitUnicodeString(&result,value);
    assert(result.length==4&&result.maximum==6&&result.buffer==value&&!result.padding);
    uint8_t bytes[]={1,2,3,4,5,6},other[6]={0};
    RtlMoveMemory(bytes+1,bytes,5);
    assert(bytes[0]==1&&bytes[1]==1&&bytes[2]==2&&bytes[3]==3&&bytes[4]==4&&bytes[5]==5);
    RtlMoveMemory(bytes,bytes+1,5);
    assert(bytes[0]==1&&bytes[1]==2&&bytes[2]==3&&bytes[3]==4&&bytes[4]==5&&bytes[5]==5);
    RtlMoveMemory(other,bytes,6);
    for(unsigned i=0;i<6;i++)assert(other[i]==bytes[i]);
    RtlMoveMemory(other,other,6);RtlMoveMemory(0,0,0);
    assert(tls_block[0]==NINJA_WIN_TLS_INIT&&ninja_tls_index==UINT32_MAX);
    ninja_tls_callback(UINT64_C(0x100000000000),1,0);
    assert(!tls_block[1]);
    ninja_tls_index=0;
    ninja_tls_callback(MODULE,1,0);
    ninja_tls_callback(UINT64_C(0x100000000000),1,1);
    assert(!tls_block[1]);
    ninja_tls_callback(UINT64_C(0x100000000000),1,0);
    assert(tls_block[1]==NINJA_WIN_TLS_ATTACHED);
    ninja_tls_callback(UINT64_C(0x100000000000),0,0);
    assert(tls_block[1]==NINJA_WIN_TLS_ATTACHED);
    tls_block[1]=NINJA_WIN_TLS_RAN;
    ninja_tls_callback(UINT64_C(0x100000000000),0,0);
    assert(tls_block[1]==NINJA_WIN_TLS_DETACHED);
    assert(NinjaDllEntry(MODULE,0,reserved)==1);
    assert(!NinjaDllEntry(MODULE,0,reserved));
    assert(!GetCommandLineW());
    RtlInitUnicodeString(&result,value);
    assert(!result.length&&!result.maximum&&!result.buffer&&!result.padding);
    assert(syscall(SYS_arch_prctl,ARCH_SET_GS,old_gs)==0);
    puts("PASS: original NTDLL Microsoft x64 attach, detach, GS context and initialization state dependent Kernel32 call and overlap-safe RtlMoveMemory and TLS process callbacks");
}
