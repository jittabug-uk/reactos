#include "memory.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    pmm_reset();
    pmm_add_usable(0x100003,0x4ffd); /* only 4 complete pages */
    assert(pmm_free_count()==4);
    pmm_add_usable(0x101000,0x3000); /* overlap: no double counting */
    assert(pmm_free_count()==4);
    pmm_reserve(0x102fff,2); /* touches two pages */
    assert(pmm_free_count()==2);
    uint64_t a=pmm_alloc(),b=pmm_alloc();
    assert(a==0x101000&&b==0x104000&&pmm_alloc()==0);
    assert(!pmm_free(0x102000)&&!pmm_free(a+1));
    assert(pmm_free(a)&&!pmm_free(a)&&pmm_alloc()==a);
    assert(pmm_free(b)&&pmm_free(a));
    pmm_reset();
    pmm_add_usable(0xffffe000,0x8000);
    pmm_add_usable(0x100000000ULL,0x4fe00000);
    assert(pmm_free_count()==2);
    assert(pmm_alloc()==0xffffe000ULL);
    assert(pmm_alloc()==0xfffff000ULL);
    assert(!pmm_alloc());
    pmm_reset();
    pmm_add_usable(0,0x10000000);
    pmm_reserve(0,0x100000);
    pmm_reserve(0x100000,0x50000);
    pmm_reserve(0x200000,0x2000);
    assert(pmm_alloc()==0x150000);
    assert(!pmm_is_eligible(0x200000));
    pmm_add_usable(UINT64_MAX-4096,UINT64_MAX);
    pmm_reserve(UINT64_MAX-4096,UINT64_MAX);
    pmm_reset();
    pmm_add_usable(0x100000,UINT64_MAX);
    assert(pmm_free_count()==(0x100000000ULL-0x100000)/4096);
    pmm_reserve(0,UINT64_MAX);
    assert(!pmm_free_count());
    puts("PASS: PMM alignment, overlap, reservation, exhaustion, double-free and >4 GiB boundaries");
}
