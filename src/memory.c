#include "memory.h"
#define PAGES (PMM_LIMIT/PMM_PAGE)
#define WORDS (PAGES/64)
/* Eligible means fully covered by type-1 memory and not reserved by the kernel.
 * Allocated pages are tracked separately so a reserved page cannot be freed.
 * Manage only firmware-approved ranges which the caller has mapped.
 */
static uint64_t eligible[WORDS],allocated[WORDS],firmware_ram[WORDS];
static uint32_t available;
static uint64_t mask(uint64_t p) { return UINT64_C(1)<<(p%64); }
void pmm_reset(void) {
    for(uint64_t i=0;i<WORDS;i++)eligible[i]=allocated[i]=firmware_ram[i]=0;
    available=0;
}
static uint64_t clipped_end(uint64_t base,uint64_t len){
    return len>PMM_LIMIT-base?PMM_LIMIT:base+len;
}
void pmm_add_usable(uint64_t base,uint64_t len){
    if(!len||base>=PMM_LIMIT)return;
    uint64_t limit=clipped_end(base,len);
    /* Remember even partial firmware RAM pages; never treat reserved RAM as MMIO. */
    for(uint64_t p=base/PMM_PAGE;p<(limit+PMM_PAGE-1)/PMM_PAGE;p++)firmware_ram[p/64]|=mask(p);
    uint64_t start=(base+PMM_PAGE-1)/PMM_PAGE,end=limit/PMM_PAGE;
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
uint64_t pmm_alloc_range(uint64_t min,uint64_t max){
    if(max>PMM_LIMIT)max=PMM_LIMIT;
    if(min>=max)return 0;
    uint64_t first=(min+PMM_PAGE-1)/PMM_PAGE,last=max/PMM_PAGE;
    if(first==0)first=1;
    if(first>=last)return 0;
    for(uint64_t w=first/64;w<=(last-1)/64;w++){
        uint64_t bits=eligible[w]&~allocated[w];
        if(w==first/64)bits&=UINT64_MAX<<(first%64);
        if(w==(last-1)/64 && last%64)bits&=(UINT64_C(1)<<(last%64))-1;
        if(!bits)continue;
        unsigned bit=0;
        while(!(bits&(UINT64_C(1)<<bit)))bit++;
        allocated[w]|=UINT64_C(1)<<bit;
        available--;
        return (w*64+bit)*PMM_PAGE;
    }
    return 0;
}
/* Allocate only a wholly free extent; failure leaves all pages unchanged.
 * The kernel allocator is serialized by its caller, as for single pages. */
uint64_t pmm_alloc_contiguous(uint64_t min,uint64_t max,unsigned pages){
    if(max>PMM_LIMIT)max=PMM_LIMIT;
    if(!pages||pages>available||min>=max)return 0;
    uint64_t first=(min+PMM_PAGE-1)/PMM_PAGE,last=max/PMM_PAGE;
    if(!first)first=1;
    unsigned run=0;
    for(uint64_t p=first;p<last;p++){
        if((eligible[p/64]&~allocated[p/64])&mask(p))run++;
        else run=0;
        if(run==pages){
            uint64_t start=p+1-pages;
            for(uint64_t q=start;q<=p;q++)allocated[q/64]|=mask(q);
            available-=pages;return start*PMM_PAGE;
        }
    }
    return 0;
}
uint64_t pmm_alloc(void){return pmm_alloc_range(0,PMM_LIMIT);}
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

int pmm_was_usable(uint64_t a){
    if(a>=PMM_LIMIT)return 0;
    uint64_t p=a/PMM_PAGE;return !!(firmware_ram[p/64]&mask(p));
}

int pmm_is_allocated(uint64_t a){
    if(!a||a>=PMM_LIMIT||(a%PMM_PAGE))return 0;
    uint64_t p=a/PMM_PAGE;return !!(eligible[p/64]&allocated[p/64]&mask(p));
}
