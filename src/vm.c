#include "memory.h"
#include <stddef.h>
#define SCRATCH UINT64_C(0xffff800000000000)
#define PRESENT_WRITE UINT64_C(3)
extern uint64_t pml4[512];
static void clear_page(uint64_t address){
    volatile uint64_t *p=(volatile uint64_t *)(uintptr_t)address;
    for(unsigned i=0;i<512;i++)p[i]=0;
}
/* One isolated high-half 4 KiB test mapping; preserve the bootstrap's identity
 * map and release everything when the test completes. No heap yet.
 */
int vm_test(void){
    uint64_t frames[4]={0,0,0,0};
    if(pml4[256]!=0)return 0;
    for(unsigned i=0;i<4;i++){
        frames[i]=pmm_alloc();
        if(!frames[i]){
            for(unsigned j=0;j<i;j++)pmm_free(frames[j]);
            return 0;
        }
        clear_page(frames[i]);
    }
    uint64_t *pdpt=(uint64_t *)(uintptr_t)frames[0];
    uint64_t *pd=(uint64_t *)(uintptr_t)frames[1];
    uint64_t *pt=(uint64_t *)(uintptr_t)frames[2];
    pdpt[0]=frames[1]|PRESENT_WRITE;pd[0]=frames[2]|PRESENT_WRITE;pt[0]=frames[3]|PRESENT_WRITE;
    __asm__ volatile("":::"memory");
    pml4[256]=frames[0]|PRESENT_WRITE;
    __asm__ volatile("invlpg (%0)"::"r"((uintptr_t)SCRATCH):"memory");
    volatile uint64_t *alias=(volatile uint64_t *)(uintptr_t)SCRATCH;
    volatile uint64_t *physical=(volatile uint64_t *)(uintptr_t)frames[3];
    *alias=UINT64_C(0x4e494e4a41303221);
    int ok=*physical==UINT64_C(0x4e494e4a41303221);
    *physical=UINT64_C(0xa55a55aa12345678);
    ok=ok&&*alias==UINT64_C(0xa55a55aa12345678);
    pml4[256]=0;
    __asm__ volatile("invlpg (%0)"::"r"((uintptr_t)SCRATCH):"memory");
    for(unsigned i=0;i<4;i++)if(!pmm_free(frames[i]))ok=0;
    return ok;
}
