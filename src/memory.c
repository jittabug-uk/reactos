#include "memory.h"
#define PAGES (PMM_LIMIT/PMM_PAGE)
#define WORDS (PAGES/64)
/* Eligible means fully covered by type-1 memory and not reserved by the kernel.
 * Allocated pages are tracked separately so a reserved page cannot be freed.
 * Only the initially identity-mapped low 4 GiB is managed at this stage.
 */
static uint64_t eligible[WORDS],allocated[WORDS];
static uint32_t available;
static uint64_t mask(uint64_t p) { return UINT64_C(1)<<(p%64); }
void pmm_reset(void) {
    for(uint64_t i=0;i<WORDS;i++)eligible[i]=allocated[i]=0;
    available=0;
}
static uint64_t clipped_end(uint64_t base,uint64_t len){
    return len>PMM_LIMIT-base?PMM_LIMIT:base+len;
}
void pmm_add_usable(uint64_t base,uint64_t len){
    if(!len||base>=PMM_LIMIT)return;
    uint64_t start=(base+PMM_PAGE-1)/PMM_PAGE,end=clipped_end(base,len)/PMM_PAGE;
    if(!start)start=1;
    for(uint64_t p=start;p<end;p++){
        uint64_t w=p/64,b=mask(p);
        if(!(eligible[w]&b)){
            eligible[w]|=b;
            if(!(allocated[w]&b))available++;
        }
    }
}
void pmm_reserve(uint64_t base,uint64_t len){
    if(!len||base>=PMM_LIMIT)return;
    uint64_t start=base/PMM_PAGE,end=(clipped_end(base,len)+PMM_PAGE-1)/PMM_PAGE;
    for(uint64_t p=start;p<end;p++){
        uint64_t w=p/64,b=mask(p);
        if(eligible[w]&b){
            if(!(allocated[w]&b))available--;
            eligible[w]&=~b;
        }
        allocated[w]&=~b;
    }
}
uint64_t pmm_alloc(void){
    for(uint64_t w=0;w<WORDS;w++){
        uint64_t free=eligible[w]&~allocated[w];
        if(w==0)free&=~UINT64_C(1);
        if(!free)continue;
        unsigned bit=0;
        while(!(free&(UINT64_C(1)<<bit)))bit++;
        allocated[w]|=UINT64_C(1)<<bit;
        available--;
        return (w*64+bit)*PMM_PAGE;
    }
    return 0;
}
int pmm_free(uint64_t a){
    if(!a||a>=PMM_LIMIT||(a%PMM_PAGE))return 0;
    uint64_t p=a/PMM_PAGE,w=p/64,b=mask(p);
    if(!(eligible[w]&b)||!(allocated[w]&b))return 0;
    allocated[w]&=~b;available++;return 1;
}
uint32_t pmm_free_count(void){return available;}
int pmm_is_eligible(uint64_t a){
    if(a>=PMM_LIMIT||(a%PMM_PAGE))return 0;
    uint64_t p=a/PMM_PAGE;return !!(eligible[p/64]&mask(p));
}
