#include "user-image.h"
#include "user-abi.h"
#include "memory.h"
#include "user-transition.h"
extern const uint8_t user_probe_start[],user_probe_end[];
extern const uint8_t windows_probe_start[],windows_probe_end[];
extern const uint8_t windows_import_start[],windows_import_end[],windows_dll_start[],windows_dll_end[];
extern const uint8_t windows_api_start[],windows_api_end[],windows_kernel32_start[],windows_kernel32_end[];
extern const uint8_t windows_lifecycle_start[],windows_lifecycle_end[];
extern const uint8_t windows_reloc_start[],windows_reloc_end[];
extern const uint8_t windows_driver_start[],windows_driver_end[],windows_ntkernel_start[],windows_ntkernel_end[];
extern const uint8_t windows_dual_start[],windows_dual_end[],windows_ntdll_start[],windows_ntdll_end[];
extern const uint8_t windows_kernel32_dual_start[],windows_kernel32_dual_end[];
static struct user_image image,other,windows,linked,api[2],lifecycle,reloc;
static int allocate(void *ctx,struct user_frame *out){
    (void)ctx;uint64_t pa=pmm_alloc_range(0,PMM_LOW_LIMIT);
    if(!pa)return 0;
    *out=(struct user_frame){pa,(uint8_t *)(uintptr_t)pa};return 1;
}
static int release(void *ctx,struct user_frame f){
    (void)ctx;return pmm_free(f.phys);
}
/* Actual PMM-backed staging and fixed ring-3 test. The original CR3 is
 * restored and all owned frames scrubbed/released before device init. */
int user_image_boot_test(void){
    uint32_t before=pmm_free_count();
    uint64_t old_cr3,new_cr3,pte;const uint8_t *bytes=0;
    __asm__ volatile("mov %%cr3,%0":"=r"(old_cr3));
    const struct user_allocator a={0,allocate,release};
    /* Verify a native driver in dormant pages and release before any ring-3 test. */
    if(!user_image_stage_ntdriver_pair(&reloc,windows_driver_start,
            (size_t)((uintptr_t)windows_driver_end-(uintptr_t)windows_driver_start),
            windows_ntkernel_start,(size_t)((uintptr_t)windows_ntkernel_end-(uintptr_t)windows_ntkernel_start),&a))return 0;
    int driver_ok=reloc.driver_probe&&!reloc.winapi&&reloc.root!=old_cr3&&
        user_image_lookup(&reloc,reloc.entry,&pte,&bytes)&&(pte&(USER_IMAGE_PTE_NX|7))==5&&
        user_image_lookup(&reloc,USER_IMAGE_WIN_DLL,&pte,&bytes)&&(pte&(USER_IMAGE_PTE_NX|7))==(USER_IMAGE_PTE_NX|5);
    if(!user_image_discard(&reloc)||!driver_ok||pmm_free_count()!=before)return 0;
    if(!user_image_stage(&image,user_probe_start,
            (size_t)((uintptr_t)user_probe_end-(uintptr_t)user_probe_start),&a))return 0;
    int good=image.root!=old_cr3&&image.entry==USER_IMAGE_BASE&&
        user_image_lookup(&image,image.entry,&pte,&bytes)&&
        (pte&(USER_IMAGE_PTE_NX|7))==5&&*bytes==0x90&&
        user_image_lookup(&image,image.stack_top-1,&pte,&bytes)&&
        (pte&(USER_IMAGE_PTE_NX|7))==(USER_IMAGE_PTE_NX|7)&&!*bytes&&
        !user_image_lookup(&image,USER_IMAGE_LIMIT-5*4096,&pte,&bytes)&&
        !user_image_lookup(&image,old_cr3,&pte,&bytes);
    if(good&&!user_image_stage(&other,user_probe_start,
            (size_t)((uintptr_t)user_probe_end-(uintptr_t)user_probe_start),&a))good=0;
    if(good&&!user_image_stage_pe(&windows,windows_probe_start,
            (size_t)((uintptr_t)windows_probe_end-(uintptr_t)windows_probe_start),&a))good=0;
    if(good&&!user_image_stage_pe_pair(&linked,windows_import_start,
            (size_t)((uintptr_t)windows_import_end-(uintptr_t)windows_import_start),windows_dll_start,
            (size_t)((uintptr_t)windows_dll_end-(uintptr_t)windows_dll_start),&a))good=0;
    for(unsigned i=0;good&&i<2;i++)
        if(!user_image_stage_winapi_pair(&api[i],windows_api_start,
            (size_t)((uintptr_t)windows_api_end-(uintptr_t)windows_api_start),windows_kernel32_start,
            (size_t)((uintptr_t)windows_kernel32_end-(uintptr_t)windows_kernel32_start),&a))good=0;
    if(good&&!user_image_stage_winapi_pair(&lifecycle,windows_lifecycle_start,
            (size_t)((uintptr_t)windows_lifecycle_end-(uintptr_t)windows_lifecycle_start),windows_kernel32_start,
            (size_t)((uintptr_t)windows_kernel32_end-(uintptr_t)windows_kernel32_start),&a))good=0;
    if(good&&!user_image_stage_pe_reloc(&reloc,windows_reloc_start,
            (size_t)((uintptr_t)windows_reloc_end-(uintptr_t)windows_reloc_start),&a))good=0;
    if(good&&!user_transition_boot_test(&image,&other,&windows,&linked,api,&lifecycle,&reloc))good=0;
    __asm__ volatile("mov %%cr3,%0":"=r"(new_cr3));
    if(old_cr3!=new_cr3)return 0; /* quarantine rather than freeing active tables */
    if(!user_image_discard(&reloc))good=0;
    if(good){
        good=user_image_stage_ntdriver_pair(&reloc,windows_driver_start,
            (size_t)((uintptr_t)windows_driver_end-(uintptr_t)windows_driver_start),
            windows_ntkernel_start,(size_t)((uintptr_t)windows_ntkernel_end-(uintptr_t)windows_ntkernel_start),&a)&&
            user_image_driver_environment(&reloc)&&user_transition_driver_test(&reloc);
        __asm__ volatile("mov %%cr3,%0":"=r"(new_cr3));
        if(old_cr3!=new_cr3)return 0;
        if(!user_image_discard(&reloc))good=0;
    }
    if(good){
        good=user_image_stage_winapi_dual(&reloc,windows_dual_start,
            (size_t)((uintptr_t)windows_dual_end-(uintptr_t)windows_dual_start),
            windows_kernel32_dual_start,(size_t)((uintptr_t)windows_kernel32_dual_end-(uintptr_t)windows_kernel32_dual_start),
            windows_ntdll_start,(size_t)((uintptr_t)windows_ntdll_end-(uintptr_t)windows_ntdll_start),&a)&&
            reloc.win_dependency&&user_transition_dual_test(&api[0],&reloc);
        __asm__ volatile("mov %%cr3,%0":"=r"(new_cr3));
        if(old_cr3!=new_cr3)return 0;
        if(!user_image_discard(&reloc))good=0;
    }
    if(!user_image_discard(&lifecycle))good=0;
    for(unsigned i=0;i<2;i++)if(!user_image_discard(&api[i]))good=0;
    if(!user_image_discard(&linked))good=0;
    if(!user_image_discard(&windows))good=0;
    if(!user_image_discard(&other))good=0;
    if(!user_image_discard(&image))good=0;
    return good&&old_cr3==new_cr3&&pmm_free_count()==before;
}

extern const uint8_t windows_storage_start[],windows_storage_end[];
extern const uint8_t windows_write_start[],windows_write_end[];
static int disk_test(const uint8_t *data,unsigned length,uint32_t expected,uint8_t *output,unsigned *out_len,const uint8_t *file,unsigned file_len){
    int writing=output&&out_len;
    if((!writing&&!data)||length>NINJA_IO_LIMIT)return 0;
    if(writing)*out_len=0;
    const uint8_t *start=writing?windows_write_start:windows_storage_start;
    const uint8_t *end=writing?windows_write_end:windows_storage_end;
    /* The supplied bytes must exactly match the trusted linked fixture.
     * Stage the supplied disk bytes, never the embedded reference. */
    if(file){
        if(!writing||file_len!=(unsigned)((uintptr_t)end-(uintptr_t)start))return 0;
        for(unsigned i=0;i<file_len;i++)if(file[i]!=start[i])return 0;
        start=file;end=file+file_len;
    }
    uint32_t before=pmm_free_count();
    uint64_t old,new;
    __asm__ volatile("mov %%cr3,%0":"=r"(old));
    const struct user_allocator a={0,allocate,release};
    size_t dll=(size_t)((uintptr_t)windows_kernel32_end-(uintptr_t)windows_kernel32_start);
    int good=user_image_stage_winapi_pair(&api[0],windows_api_start,
        (size_t)((uintptr_t)windows_api_end-(uintptr_t)windows_api_start),windows_kernel32_start,dll,&a);
    if(good)good=user_image_stage_winapi_pair(&lifecycle,start,
        (size_t)((uintptr_t)end-(uintptr_t)start),windows_kernel32_start,dll,&a);
    if(good)good=user_transition_disk_test(&api[0],&lifecycle,data,length,expected,output,out_len);
    __asm__ volatile("mov %%cr3,%0":"=r"(new));
    if(old!=new)return 0;
    if(!user_image_discard(&lifecycle))good=0;
    if(!user_image_discard(&api[0]))good=0;
    return good&&pmm_free_count()==before;
}

int user_image_disk_test(const uint8_t *data,unsigned length,uint32_t expected){
    return disk_test(data,length,expected,0,0,0,0);
}
int user_image_disk_write_test(uint8_t *output,unsigned *out_len){
    return output&&out_len&&disk_test(0,0,0x57494e43,output,out_len,0,0);
}

int user_image_disk_exe_test(const uint8_t *file,unsigned file_len,uint8_t *output,unsigned *out_len){
    return file&&file_len&&output&&out_len&&disk_test(0,0,0x57494e43,output,out_len,file,file_len);
}
