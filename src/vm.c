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
        frames[i]=i<3?pmm_alloc_range(0,PMM_LOW_LIMIT):pmm_alloc();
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


/* Extend the low-half identity map only for GiB blocks intersecting usable
 * high memory. Page tables themselves must come from already-mapped low RAM.
 * We never allocate reserved holes merely because they are mapped.
 */
extern uint64_t pdpt[512];
int vm_extend_identity(uint64_t base,uint64_t len){
    if(!len||base>=PMM_LIMIT)return 1;
    uint64_t end=len>PMM_LIMIT-base?PMM_LIMIT:base+len;
    if(end<=PMM_LOW_LIMIT)return 1;
    if(base<PMM_LOW_LIMIT)base=PMM_LOW_LIMIT;
    uint64_t first=base>>30,last=(end-1)>>30;
    for(uint64_t i=first;i<=last;i++){
        if(pdpt[i]&1)continue;
        uint64_t a=pmm_alloc_range(0,PMM_LOW_LIMIT);
        if(!a)return 0;
        uint64_t *dir=(uint64_t *)(uintptr_t)a;
        for(uint64_t n=0;n<512;n++)dir[n]=(i<<30)|(n<<21)|UINT64_C(0x83);
        __asm__ volatile("":::"memory");
        pdpt[i]=a|PRESENT_WRITE;
    }
    /* Reload CR3 to invalidate stale paging-structure caches. */
    uint64_t cr3;__asm__ volatile("mov %%cr3,%0":"=r"(cr3));
    __asm__ volatile("mov %0,%%cr3"::"r"(cr3):"memory");
    return 1;
}
/* Temporarily split at most two identity-map 2 MiB pages, making the PCI
 * register pages UC without a conflicting cacheable virtual alias.
 * The original big mappings are restored on unmap. Single CPU only.
 */
struct mmio_split { uint64_t *entry, old, frame, base; };
struct mmio_slot { struct mmio_split split[2]; unsigned count; uint64_t base; };
static struct mmio_slot temporary_mmio,bcm_run_mmio;
static int pat_uc_confirmed(void){
    uint32_t a,b,c,d;
    __asm__ volatile("cpuid":"=a"(a),"=b"(b),"=c"(c),"=d"(d):"a"(1),"c"(0));
    if(!(d&(1u<<16)))return 0;
    __asm__ volatile("rdmsr":"=a"(a),"=d"(d):"c"(0x277));
    return (a>>24)==0;
}
/* DMA memory is allocator-owned, low identity-mapped WB RAM, never
 * an MMIO aperture. Reject altered mapping or an unrecognized PAT. */
int vm_dma_identity_wb(uint64_t base,unsigned pages){
    if(!pages||base<0x100000u||(base&4095u)||base>=PMM_LOW_LIMIT||
       pages>(PMM_LOW_LIMIT-base)/4096||!pat_uc_confirmed())return 0;
    uint32_t lo,hi;
    __asm__ volatile("rdmsr":"=a"(lo),"=d"(hi):"c"(0x277));
    if((lo&255u)!=6)return 0;
    for(unsigned i=0;i<pages;i++){
        uint64_t a=base+(uint64_t)i*4096;
        if(!pmm_is_allocated(a))return 0;
        uint64_t top=pdpt[a>>30];
        if((top&0x9fu)!=3u)return 0;
        const uint64_t *dir=(const uint64_t *)(uintptr_t)(top&UINT64_C(0x000ffffffffff000));
        uint64_t pde=dir[(a>>21)&511];
        if(pde&0x80u){
            if((pde&~UINT64_C(0x60))!=((a&~UINT64_C(0x1fffff))|0x83u))return 0;
        }else{
            if((pde&0x9fu)!=3u)return 0;
            const uint64_t *pt=(const uint64_t *)(uintptr_t)(pde&UINT64_C(0x000ffffffffff000));
            if((pt[(a>>12)&511]&~UINT64_C(0x60))!=(a|3u))return 0;
        }
    }
    return 1;
}
static void flush_mapping(void){
    uint64_t cr3;__asm__ volatile("mov %%cr3,%0":"=r"(cr3));
    __asm__ volatile("mov %0,%%cr3"::"r"(cr3):"memory");
}
static void unmap_slot(struct mmio_slot *slot){
    for(unsigned n=0;n<slot->count;n++)*slot->split[n].entry=slot->split[n].old;
    flush_mapping();
    for(unsigned n=0;n<slot->count;n++)pmm_free(slot->split[n].frame);
    slot->count=0;slot->base=0;
}
void vm_mmio_unmap(void){unmap_slot(&temporary_mmio);}
void vm_mmio_bcm_run_unmap(void){unmap_slot(&bcm_run_mmio);}
int vm_mmio_bcm_run_valid(uint64_t base){
    const struct mmio_slot *s=&bcm_run_mmio;
    if(!s->count||s->base!=base)return 0;
    for(unsigned n=0;n<s->count;n++)
        if((*s->split[n].entry&~UINT64_C(0x20))!=(s->split[n].frame|3u))return 0;
    return 1;
}
static volatile uint8_t *map_mmio(uint64_t base,uint32_t length,int writable,int ar9287,int bcm){
    struct mmio_slot *slot=bcm==2?&bcm_run_mmio:&temporary_mmio;
    if(!length||length>(writable?8192u:ar9287==2?0xe000u:0xa000u)||
       ((ar9287||bcm)&&((base&0xffffu)||length!=(ar9287==2?0xe000u:0xa000u)||writable))||base<UINT64_C(0x80000000)||base>=PMM_LOW_LIMIT||
       length>PMM_LOW_LIMIT-base||slot->count||!pat_uc_confirmed())return NULL;
    uint64_t start=base&~UINT64_C(4095),end=(base+length+4095)&~UINT64_C(4095);
    for(uint64_t a=start;a<end;a+=4096)if(pmm_was_usable(a))return NULL;
    uint64_t first=start&~UINT64_C(0x1fffff);
    for(uint64_t block=first;block<end;block+=0x200000){
        uint64_t *dir=(uint64_t *)(uintptr_t)(pdpt[block>>30]&~UINT64_C(4095));
        uint64_t *entry=&dir[(block>>21)&511];
        uint64_t old=*entry;
        if((old&~UINT64_C(0x60))!=(block|UINT64_C(0x83))){unmap_slot(slot);return NULL;}
        uint64_t frame=pmm_alloc_range(0,PMM_LOW_LIMIT);
        if(!frame){unmap_slot(slot);return NULL;}
        uint64_t *t=(uint64_t *)(uintptr_t)frame;
        for(unsigned n=0;n<512;n++){
            uint64_t a=block+(uint64_t)n*4096;
            unsigned wifi_page=(a>=base&&a<base+0xe000)?(unsigned)((a-base)>>12):16;
            int page_write=writable||(ar9287==2&&((0x3f93u>>wifi_page)&1u))||(ar9287==1&&(a==base+0x4000||a==base+0x7000))||(bcm==1&&a==base)||(bcm==2&&a>=base&&a<base+0x8000u);
            t[n]=a|((a>=start&&a<end)?(UINT64_C(0x19)|(page_write?2u:0u)):UINT64_C(3));
        }
        slot->split[slot->count].entry=entry;
        slot->split[slot->count].old=old;
        slot->split[slot->count].frame=frame;
        slot->split[slot->count].base=block;
        slot->count++;
        __asm__ volatile("":::"memory");
        *entry=frame|3;
    }
    slot->base=base;flush_mapping();
    return (volatile uint8_t *)(uintptr_t)base;
}

volatile uint8_t *vm_mmio_map(uint64_t base,uint32_t length){return map_mmio(base,length,0,0,0);}
volatile uint8_t *vm_mmio_map_rw(uint64_t base,uint32_t length){return map_mmio(base,length,1,0,0);}

volatile uint8_t *vm_mmio_map_ar9287(uint64_t base){return map_mmio(base,0xa000,0,1,0);}
/* INI table extends through page D. No writable EEPROM or unrelated
 * pages. The caller must also enforce the exact register allowlist. */
volatile uint8_t *vm_mmio_map_ar9287_ini(uint64_t base){return map_mmio(base,0xe000,0,2,0);}
int vm_mmio_ar9287_ini_valid(uint64_t base){
    const struct mmio_slot *s=&temporary_mmio;
    if(s->count!=1||s->base!=base)return 0;
    if((*s->split[0].entry&~UINT64_C(0x20))!=(s->split[0].frame|3u))return 0;
    const uint64_t *pt=(const uint64_t *)(uintptr_t)s->split[0].frame;
    for(unsigned i=0;i<14;i++){
        uint64_t a=base+(uint64_t)i*4096;
        uint64_t expected=a|0x19u|(((0x3f93u>>i)&1u)?2u:0u);
        if((pt[(a>>12)&511]&~UINT64_C(0x60))!=expected)return 0;
    }
    return 1;
}

/* Only the MAC/MDIO page can be written; DMA and SRAM stay read-only. */
volatile uint8_t *vm_mmio_map_bcm(uint64_t base){return map_mmio(base,0xa000,0,0,1);}


/* Dedicated reset/engine backend; still UC, no writable SRAM aperture.
 * The only caller is the exact isolated BCM57785 session with register allowlist. */
volatile uint8_t *vm_mmio_map_bcm_run(uint64_t base){return map_mmio(base,0xa000,0,0,2);}


/* No PCI register access: exercise page-table ownership in QEMU only. */
int vm_mmio_slots_test(void){
    uint32_t before=pmm_free_count();
    uint64_t first=UINT64_C(0xf0000000),second=UINT64_C(0xf0200000);
    if(!vm_mmio_map_bcm_run(first))return 0;
    int ok=vm_mmio_bcm_run_valid(first)&&!vm_mmio_map(first,4096);
    if(!vm_mmio_map(second,4096))ok=0;
    vm_mmio_unmap();
    ok=ok&&vm_mmio_bcm_run_valid(first);
    vm_mmio_bcm_run_unmap();
    ok=ok&&!vm_mmio_bcm_run_valid(first)&&pmm_free_count()==before;
    if(!vm_mmio_map_ar9287_ini(first))return 0;
    ok=ok&&vm_mmio_ar9287_ini_valid(first)&&!vm_mmio_ar9287_ini_valid(second)&&
        !vm_mmio_map(second,4096);
    vm_mmio_unmap();
    ok=ok&&!vm_mmio_ar9287_ini_valid(first)&&pmm_free_count()==before;
    uint64_t arena=pmm_alloc_contiguous(0x100000,PMM_LOW_LIMIT,33);
    if(!arena)return 0;
    ok=ok&&vm_dma_identity_wb(arena,33)&&!vm_dma_identity_wb(arena+1,33);
    for(unsigned i=0;i<33;i++)ok=pmm_free(arena+(uint64_t)i*4096)&&ok;
    return ok&&!vm_dma_identity_wb(arena,33)&&pmm_free_count()==before;
}
