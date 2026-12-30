#ifndef NINJA_MEMORY_H
#define NINJA_MEMORY_H
#include <stdint.h>
#define PMM_LIMIT UINT64_C(0x1000000000)
#define PMM_LOW_LIMIT UINT64_C(0x100000000)
#define PMM_PAGE UINT64_C(4096)
void pmm_reset(void);
void pmm_add_usable(uint64_t base,uint64_t len);
void pmm_reserve(uint64_t base,uint64_t len);
uint64_t pmm_alloc_range(uint64_t min,uint64_t max);
uint64_t pmm_alloc_contiguous(uint64_t min,uint64_t max,unsigned pages);
uint64_t pmm_alloc(void); /* zero = allocation failed */
int pmm_free(uint64_t address);
uint32_t pmm_free_count(void);
int pmm_is_eligible(uint64_t address);
int pmm_is_allocated(uint64_t address);
int vm_dma_identity_wb(uint64_t base,unsigned pages);
int pmm_was_usable(uint64_t address);
int vm_test(void);
int vm_mmio_slots_test(void);
int vm_extend_identity(uint64_t base,uint64_t len);
volatile uint8_t *vm_mmio_map(uint64_t base,uint32_t length);
volatile uint8_t *vm_mmio_map_rw(uint64_t base,uint32_t length);
/* Read-only AR9287 control window with just host/RTC pages writable. */
volatile uint8_t *vm_mmio_map_ar9287(uint64_t base);
volatile uint8_t *vm_mmio_map_ar9287_ini(uint64_t base);
int vm_mmio_ar9287_ini_valid(uint64_t base);
void vm_mmio_unmap(void);
volatile uint8_t *vm_mmio_map_bcm(uint64_t base);
volatile uint8_t *vm_mmio_map_bcm_run(uint64_t base);
void vm_mmio_bcm_run_unmap(void);
int vm_mmio_bcm_run_valid(uint64_t base);
#endif

