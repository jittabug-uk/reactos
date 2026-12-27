#ifndef NINJA_MEMORY_H
#define NINJA_MEMORY_H
#include <stdint.h>
#define PMM_LIMIT UINT64_C(0x100000000)
#define PMM_PAGE UINT64_C(4096)
void pmm_reset(void);
void pmm_add_usable(uint64_t base,uint64_t len);
void pmm_reserve(uint64_t base,uint64_t len);
uint64_t pmm_alloc(void); /* zero = allocation failed */
int pmm_free(uint64_t address);
uint32_t pmm_free_count(void);
int pmm_is_eligible(uint64_t address);
int vm_test(void);
#endif
