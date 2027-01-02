#ifndef NINJA_USER_IMAGE_H
#define NINJA_USER_IMAGE_H
#include <stddef.h>
#include <stdint.h>
#include "user-abi.h"

/* A first, intentionally restricted AMD64 SysV image format. The staging
 * range has its own PML4 slot, away from the kernel's physical identity map.
 * Staging itself never activates these page tables. Only a fixed QEMU
 * fixture is allowed through the separate transition self-test. */
#define USER_IMAGE_BASE UINT64_C(0x0000100000000000)
#define USER_IMAGE_LIMIT (USER_IMAGE_BASE + UINT64_C(0x8000000000))
#define USER_IMAGE_PAGE NINJA_ABI_PAGE_SIZE
#define USER_IMAGE_STACK_PAGES 4u
#define USER_IMAGE_STACK2_TOP (USER_IMAGE_LIMIT-5*USER_IMAGE_PAGE)
#define USER_IMAGE_HEAP_BASE (USER_IMAGE_BASE+UINT64_C(0x100000))
#define USER_IMAGE_HEAP_PAGES NINJA_HEAP_MAX_PAGES
#define USER_IMAGE_HEAP_END (USER_IMAGE_HEAP_BASE+USER_IMAGE_HEAP_PAGES*USER_IMAGE_PAGE)
#define USER_IMAGE_TLS_BASE (USER_IMAGE_HEAP_END+USER_IMAGE_PAGE)
#define USER_IMAGE_WIN_TEB USER_IMAGE_TLS_BASE
#define USER_IMAGE_WIN_PEB (USER_IMAGE_TLS_BASE+USER_IMAGE_PAGE)
#define USER_IMAGE_WIN_PEB_DUAL (USER_IMAGE_TLS_BASE+2*USER_IMAGE_PAGE)
#define USER_IMAGE_WIN_TEB_WORKER (USER_IMAGE_TLS_BASE+3*USER_IMAGE_PAGE)
#define USER_IMAGE_WIN_TLS_SLOTS (USER_IMAGE_WIN_TEB+0x1480)
#define USER_IMAGE_WIN_TLS_COUNT 64u
#define USER_IMAGE_WIN_TLS_VECTOR (USER_IMAGE_WIN_TEB+0x100)
#define USER_IMAGE_WIN_TLS_BLOCK (USER_IMAGE_WIN_TEB+0x200)
#define USER_IMAGE_WIN_TLS_MAX 256u
#define USER_IMAGE_DRIVER_OBJECT USER_IMAGE_TLS_BASE
#define USER_IMAGE_DRIVER_REGISTRY (USER_IMAGE_TLS_BASE+0x200)
#define USER_IMAGE_DRIVER_IRP (USER_IMAGE_TLS_BASE+USER_IMAGE_PAGE)
#define USER_IMAGE_DRIVER_POOL (USER_IMAGE_TLS_BASE+2*USER_IMAGE_PAGE)
#define USER_IMAGE_DRIVER_POOL_SLOT 512u
#define USER_IMAGE_DRIVER_POOL_COUNT 8u
#define USER_IMAGE_DRIVER_NAME_MAX 64u
#define USER_IMAGE_DRIVER_IO_STACK (USER_IMAGE_DRIVER_IRP+0x200)
#define USER_IMAGE_DRIVER_IO_BUFFER (USER_IMAGE_DRIVER_IRP+0x300)
#define USER_IMAGE_DRIVER_DEVICE (USER_IMAGE_TLS_BASE+0x500)
#define USER_IMAGE_DRIVER_EXTENSION (USER_IMAGE_TLS_BASE+0x700)
#define USER_IMAGE_WIN_DLL (USER_IMAGE_BASE+UINT64_C(0x80000))
#define USER_IMAGE_WIN_DLL2 (USER_IMAGE_BASE+UINT64_C(0xc0000))
#define USER_IMAGE_WIN_LEGACY_EXPORTS 14u
#define USER_IMAGE_WIN_EXPORTS 38u
#define USER_IMAGE_WIN_HEAP_HANDLE (USER_IMAGE_WIN_PEB_DUAL+0xc00)
#define USER_IMAGE_WIN_HEAP_BLOCKS 64u
#define USER_IMAGE_NT_EXPORTS 2u
#define USER_IMAGE_HEAP_CONT UINT16_MAX
#define USER_IMAGE_MAX_PAGES 256u
#define USER_IMAGE_MAX_FRAMES (320u + USER_IMAGE_HEAP_PAGES + 8u)
#define USER_IMAGE_PTE_PRESENT UINT64_C(1)
#define USER_IMAGE_PTE_WRITE UINT64_C(2)
#define USER_IMAGE_PTE_USER UINT64_C(4)
#define USER_IMAGE_PTE_NX (UINT64_C(1)<<63)

struct user_frame {
    uint64_t phys;
    uint8_t *bytes; /* Privileged, writable allocator alias; never user-provided. */
};
struct user_allocator {
    void *ctx;
    int (*allocate)(void *ctx,struct user_frame *out);
    int (*release)(void *ctx,struct user_frame frame);
};
struct user_win_heap_block {uint64_t address,size;};
struct user_image {
    struct user_allocator allocator;
    struct user_frame frames[USER_IMAGE_MAX_FRAMES];
    unsigned count;
    uint64_t root,entry,stack_top;
    int ready;
    int winapi,win_multi,win_dependency,win_environment,driver_probe,driver_environment,driver_device_live,driver_irp_state;
    uint32_t driver_pool_tag[USER_IMAGE_DRIVER_POOL_COUNT];
    char driver_device_name[USER_IMAGE_DRIVER_NAME_MAX],driver_link_name[USER_IMAGE_DRIVER_NAME_MAX];
    uint64_t win_exports[USER_IMAGE_WIN_EXPORTS],win_nt_exports[USER_IMAGE_NT_EXPORTS],win_nt_dll_entry,win_ordinal_exports[USER_IMAGE_WIN_EXPORTS],win_nt_ordinal_exports[USER_IMAGE_NT_EXPORTS];
    unsigned win_ordinal_base,win_nt_ordinal;
    uint64_t win_tls_template,win_tls_index,win_tls_callback;
    unsigned win_tls_bytes,win_tls_zero;
    uint64_t win_tls_allocated;
    char win_image_path[128];
    uint32_t win_module_refs[2];
    struct user_win_heap_block win_heap[USER_IMAGE_WIN_HEAP_BLOCKS];
    uint16_t heap_runs[USER_IMAGE_HEAP_PAGES];
    int heap_failed;
    void (*invalidate)(uint64_t va);
};
/* image must be zero-initialized, allocator returns distinct owned 4K pages
 * backed by normal RAM. Input file must remain immutable throughout staging.
 * The root is initially for inspection only: no kernel mappings or CR3 switch. */
int user_image_stage(struct user_image *image,const uint8_t *file,size_t length,
                     const struct user_allocator *allocator);
/* Restricted fixed-base PE32+ executable staging only; no Windows APIs.
 * Does not enter user mode or accept relocations, imports, DLLs or TLS. */
int user_image_stage_pe(struct user_image *image,const uint8_t *file,size_t length,
                        const struct user_allocator *allocator);
/* Bounded standalone DIR64 base relocation; no imports or TLS. */
int user_image_stage_pe_reloc(struct user_image *image,const uint8_t *file,size_t length,
                              const struct user_allocator *allocator);
/* Fixed-base, no-entry test DLL and one exact named import. Dormant only. */
int user_image_stage_pe_pair(struct user_image *image,const uint8_t *exe,size_t exe_length,
                             const uint8_t *dll,size_t dll_length,const struct user_allocator *allocator);
/* Whitelisted test Win32 imports from our narrow Kernel32 process bridge. */
int user_image_stage_winapi_pair(struct user_image *image,const uint8_t *exe,size_t exe_length,
                                 const uint8_t *dll,size_t dll_length,const struct user_allocator *allocator);
/* Dormant bounded two-module Windows import staging; runtime not admitted. */
int user_image_stage_winapi_dual(struct user_image *image,const uint8_t *exe,size_t exe_length,
        const uint8_t *kernel32,size_t kernel32_length,const uint8_t *ntdll,size_t ntdll_length,const struct user_allocator *allocator);
/* Dormant native-subsystem test driver; never permitted as a runnable task. */
int user_image_stage_ntdriver_pair(struct user_image *image,const uint8_t *exe,size_t exe_length,
                                 const uint8_t *dll,size_t dll_length,const struct user_allocator *allocator);
int user_image_win_thread_environment(struct user_image *image,uint64_t pid,uint64_t tid);
int user_image_win_thread_clear(struct user_image *image);
int user_image_driver_environment(struct user_image *image);
uint64_t user_image_win_ordinal(const struct user_image *image,uint64_t module,uint64_t ordinal);
uint64_t user_image_win_nt_export(const struct user_image *image,const char *name);
uint64_t user_image_win_export(const struct user_image *image,const char *name);
/* Initialize the limited x64 TEB/PEB prefix for a dormant, single-thread Win32 fixture. */
int user_image_win_environment(struct user_image *image,uint64_t pid,uint64_t tid,
                               const char *path,const char *command_line);
int user_image_discard(struct user_image *image);
int user_image_lookup(const struct user_image *image,uint64_t va,
                      uint64_t *pte,const uint8_t **bytes);
/* Bounded anonymous RW/NX page allocator, exact-run release. */
uint64_t user_image_process_heap_call(struct user_image *image,uint64_t nr,uint64_t handle,uint64_t flags,uint64_t value,uint64_t size);
int64_t user_image_win_alloc(struct user_image *image,uint64_t bytes);
int64_t user_image_win_free(struct user_image *image,uint64_t va);
int64_t user_image_heap_alloc(struct user_image *image,uint64_t pages);
int64_t user_image_heap_free(struct user_image *image,uint64_t va,uint64_t pages);
/* QEMU-only PMM-backed staging and fixed privilege-transition self-test. */
int user_image_boot_test(void);
/* output must hold at least NINJA_IO_LIMIT bytes; no disk writes. */
int user_image_disk_exe_test(const uint8_t *file,unsigned file_len,uint8_t *output,unsigned *out_len);
int user_image_disk_write_test(uint8_t *output,unsigned *out_len);
int user_image_disk_test(const uint8_t *data,unsigned length,uint32_t expected);
#endif
