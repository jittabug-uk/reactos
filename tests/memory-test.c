#include "memory.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    pmm_reset();
    pmm_add_usable(0x100003,0x4ffd);
    assert(pmm_free_count()==4);
    pmm_add_usable(0x101000,0x3000);
    assert(pmm_free_count()==4);
    pmm_reserve(0x102fff,2);
    assert(pmm_free_count()==2);
    uint64_t a=pmm_alloc(),b=pmm_alloc();
    assert(a==0x101000&&b==0x104000&&pmm_alloc()==0);
    assert(!pmm_free(0x102000)&&!pmm_free(a+1));
    assert(pmm_free(a)&&!pmm_free(a)&&pmm_alloc()==a);
    assert(pmm_free(b)&&pmm_free(a));
    pmm_reset();
    pmm_add_usable(0xffffe000,0x8000);
    assert(pmm_free_count()==8);
    assert(pmm_alloc_range(PMM_LOW_LIMIT,PMM_LIMIT)==0x100000000ULL);
    assert(pmm_alloc_range(0,PMM_LOW_LIMIT)==0xffffe000ULL);
    assert(pmm_alloc_range(0,PMM_LOW_LIMIT)==0xfffff000ULL);
    assert(!pmm_alloc_range(0,PMM_LOW_LIMIT));
    assert(pmm_alloc_range(0x100002001ULL,0x100004000ULL)==0x100003000ULL);
    pmm_reset();
    pmm_add_usable(0x100000000ULL,0x4fe00000); /* Acer's remapped 1278 MiB range */
    assert(pmm_free_count()==0x4fe00000/4096);
    assert(pmm_alloc_range(PMM_LOW_LIMIT,PMM_LIMIT)==PMM_LOW_LIMIT);
    assert(pmm_free(PMM_LOW_LIMIT));
    pmm_add_usable(PMM_LIMIT-4096,UINT64_MAX);
    assert(pmm_alloc_range(PMM_LIMIT-4096,PMM_LIMIT)==PMM_LIMIT-4096);
    pmm_reserve(PMM_LIMIT-4096,UINT64_MAX);
    assert(!pmm_free(PMM_LIMIT-4096));
    pmm_reset();
    pmm_add_usable(0,0x10000000);
    pmm_reserve(0,0x100000);
    pmm_reserve(0x100000,0x50000);
    pmm_reserve(0x200000,0x2000);
    assert(pmm_alloc()==0x150000);
    assert(!pmm_is_eligible(0x200000));
    assert(pmm_was_usable(0x200000)&&!pmm_was_usable(0xf0000000));
    pmm_add_usable(UINT64_MAX-4096,UINT64_MAX);
    pmm_reserve(UINT64_MAX-4096,UINT64_MAX);
    pmm_reset();
    pmm_add_usable(0x100000,UINT64_MAX);
    assert(pmm_free_count()==(PMM_LIMIT-0x100000)/4096);
    pmm_reserve(0,UINT64_MAX);
    assert(!pmm_free_count());
    pmm_reset();
    pmm_add_usable(0x100000,0x800000);
    pmm_reserve(0x300000,4096);
    unsigned free_before=pmm_free_count();
    assert(!pmm_alloc_contiguous(0x100000,0x500000,513));
    assert(!pmm_alloc_contiguous(0,PMM_LOW_LIMIT,0));
    assert(pmm_free_count()==free_before);
    uint64_t arena=pmm_alloc_contiguous(0x100000,PMM_LOW_LIMIT,523);
    assert(arena==0x301000&&pmm_free_count()==free_before-523);
    assert(pmm_alloc_range(arena,arena+523*PMM_PAGE)==0);
    assert(pmm_is_allocated(arena)&&pmm_is_allocated(arena+522*PMM_PAGE)&&!pmm_is_allocated(arena+1));
    assert(pmm_free(arena)&&!pmm_is_allocated(arena));
    assert(!pmm_alloc_contiguous(UINT64_MAX,UINT64_MAX,1));
    pmm_reset();
    pmm_add_usable(0xffffe000,0x4000);
    assert(!pmm_alloc_contiguous(0,PMM_LOW_LIMIT,3));
    assert(pmm_alloc_contiguous(0,PMM_LOW_LIMIT,2)==0xffffe000);
    assert(pmm_free_count()==2);
    puts("PASS: PMM low/high allocation, alignment, overlap, reserved pages, 64 GiB limit");
}

