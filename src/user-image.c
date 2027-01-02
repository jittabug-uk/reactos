#include "user-image.h"
#include "memory.h"
#include "user-abi.h"

#define PT_LOAD 1u
#define PT_GNU_STACK 0x6474e551u
#define PF_X 1u
#define PF_W 2u
#define PF_R 4u
#define PAGE_MASK UINT64_C(0x000ffffffffff000)
#define MAX_PHDR 32u
#define MAX_FILE (16u*1024u*1024u)
#define STACK_BASE (USER_IMAGE_LIMIT-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE)
#define GUARD_BASE (USER_IMAGE_STACK2_TOP-5*USER_IMAGE_PAGE)

struct load {uint64_t va,offset,filesz,memsz,end;unsigned flags;};
struct plan {struct load load[MAX_PHDR];unsigned count;uint64_t entry;};
static uint64_t le(const uint8_t *p,unsigned n){
    uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;
}
static int span(uint64_t off,uint64_t len,size_t total){
    return off<=total&&len<=total-off;
}
static int make_plan(const uint8_t *f,size_t n,struct plan *p){
    if(!f||n<64||n>MAX_FILE||le(f,4)!=0x464c457f||f[4]!=2||f[5]!=1||
       f[6]!=1||f[7]!=0||f[8]!=0||le(f+16,2)!=2||le(f+18,2)!=62||
       le(f+20,4)!=1||le(f+48,4)!=0||le(f+52,2)!=64||le(f+54,2)!=56)return 0;
    uint64_t phoff=le(f+32,8),num=le(f+56,2);
    if(!num||num>MAX_PHDR||phoff<64||!span(phoff,num*56,n))return 0;
    p->count=0;p->entry=le(f+24,8);
    unsigned pages=0,stack=0;int entry=0;
    for(unsigned i=0;i<num;i++){
        const uint8_t *h=f+phoff+56*i;
        unsigned type=(unsigned)le(h,4),flags=(unsigned)le(h+4,4);
        uint64_t off=le(h+8,8),va=le(h+16,8),fs=le(h+32,8),ms=le(h+40,8),align=le(h+48,8);
        if(type==PT_GNU_STACK){
            if(stack++||flags!=(PF_R|PF_W)||fs||ms)return 0;
            continue;
        }
        /* No dynamic linker, TLS, interpreter, shared-page segments or
         * relocations are supported by this initial static loader. */
        if(type!=PT_LOAD||!ms||(flags&~7u)||!(flags&PF_R)||
           (flags&(PF_W|PF_X))==(PF_W|PF_X)||fs>ms||!span(off,fs,n)||
           align!=USER_IMAGE_PAGE||off%USER_IMAGE_PAGE||va%USER_IMAGE_PAGE||
           va<USER_IMAGE_BASE||va>=GUARD_BASE||ms>GUARD_BASE-va)return 0;
        uint64_t end=(va+ms+USER_IMAGE_PAGE-1)&~(uint64_t)(USER_IMAGE_PAGE-1);
        if(va<USER_IMAGE_TLS_BASE+5*USER_IMAGE_PAGE&&end>USER_IMAGE_HEAP_BASE)return 0;
        uint64_t add=(end-va)/USER_IMAGE_PAGE;
        if(add>USER_IMAGE_MAX_PAGES-pages)return 0;
        pages+=(unsigned)add;
        for(unsigned j=0;j<p->count;j++)
            if(va<p->load[j].end&&p->load[j].va<end)return 0;
        p->load[p->count++]=(struct load){va,off,fs,ms,end,flags};
        if((flags&PF_X)&&p->entry>=va&&p->entry-va<fs)entry=1;
    }
    return p->count&&entry;
}
/* Restricted fixed-base and relocatable PE32+ profiles. The paired fixture admits one
 * no-entry DLL and bounded named imports; unsupported directories remain refused. */
#define PE_DLL_BASE USER_IMAGE_WIN_DLL
enum pe_kind { PE_STATIC, PE_IMPORT, PE_DLL, PE_RELOC, PE_IMPORT_RELOC, PE_DRIVER_RELOC, PE_DRIVER_DLL, PE_DLL2, PE_DLL_RELOC, PE_DLL2_RELOC, PE_DUAL_IMPORT_RELOC };
struct pe_dirs {uint64_t rva[16],size[16],preferred;};
static int make_pe_plan(const uint8_t *f,size_t n,struct plan *p,
                        enum pe_kind kind,struct pe_dirs *dirs){
    int driver=kind==PE_DRIVER_RELOC||kind==PE_DRIVER_DLL;
    int is_dll=kind==PE_DLL||kind==PE_DRIVER_DLL||kind==PE_DLL2||kind==PE_DLL_RELOC||kind==PE_DLL2_RELOC;
    int reloc=kind==PE_RELOC||kind==PE_IMPORT_RELOC||kind==PE_DRIVER_RELOC||kind==PE_DLL_RELOC||kind==PE_DLL2_RELOC||kind==PE_DUAL_IMPORT_RELOC;
    int imports=kind==PE_IMPORT||kind==PE_IMPORT_RELOC||kind==PE_DRIVER_RELOC||kind==PE_DUAL_IMPORT_RELOC;
    int dll_entry=kind==PE_DLL2_RELOC; /* Reviewed dual-module DLL lifecycle only. */
    if(!f||n<64||n>MAX_FILE||le(f,2)!=0x5a4d)return 0;
    uint64_t pe=le(f+60,4);
    if(pe<64||!span(pe,24,n)||le(f+pe,4)!=0x4550||le(f+pe+4,2)!=0x8664)return 0;
    unsigned count=(unsigned)le(f+pe+6,2), optsize=(unsigned)le(f+pe+20,2);
    unsigned coff=(unsigned)le(f+pe+22,2);
    if(!count||count>=MAX_PHDR||optsize!=240||!(coff&2)||
       (!!(coff&0x2000)!=is_dll)||(reloc?(coff&1):(!is_dll&&!(coff&1))))return 0;
    uint64_t opt=pe+24, sections=opt+optsize;
    if(!span(opt,optsize,n)||!span(sections,40u*count,n))return 0;
    const uint8_t *o=f+opt;
    uint64_t base=le(o+24,8),entry=le(o+16,4),size=le(o+56,4),headers=le(o+60,4);
    uint64_t fa=le(o+36,4);
    uint64_t expected=(kind==PE_DLL2||kind==PE_DLL2_RELOC)?USER_IMAGE_WIN_DLL2:is_dll?PE_DLL_BASE:USER_IMAGE_BASE;
    dirs->preferred=base;
    if(reloc){
        if(!base||base%65536||base>=UINT64_C(0x800000000000)||
           size>UINT64_C(0x800000000000)-base||base==expected||!(le(o+70,2)&0x40))return 0;
        base=expected;
    }
    uint64_t limit=imports?PE_DLL_BASE:USER_IMAGE_HEAP_BASE;
    if(le(o,2)!=0x20b||base!=expected||le(o+32,4)!=USER_IMAGE_PAGE||
       fa<512||fa>4096||(fa&(fa-1))||!size||size%USER_IMAGE_PAGE||
       size>USER_IMAGE_MAX_PAGES*USER_IMAGE_PAGE||size>limit-base||
       !headers||headers>USER_IMAGE_PAGE||headers%fa||headers<sections+40u*count||headers>n||
       (is_dll?(!dll_entry&&entry!=0)||(entry&&(entry<USER_IMAGE_PAGE||entry>=size)):(entry<USER_IMAGE_PAGE||entry>=size))||
       le(o+68,2)!=(driver?1u:3u)||!(le(o+70,2)&0x100)||
       le(o+108,4)!=16)return 0;
    for(unsigned i=0;i<16;i++){
        uint64_t r=le(o+112+i*8,4),z=le(o+116+i*8,4);
        int allowed=(imports&&(i==1||i==3||i==12))||
                    (is_dll&&(i==0||i==1||((kind==PE_DLL||kind==PE_DLL_RELOC)&&i==12)))||(reloc&&i==5)||(kind==PE_DUAL_IMPORT_RELOC&&i==9);
        if((r||z)&&(!allowed||!r||!z||r>=size||z>size-r))return 0;
        dirs->rva[i]=r;dirs->size[i]=z;
    }
    if(reloc&&!dirs->size[5])return 0;
    p->count=1;p->entry=base+entry;
    p->load[0]=(struct load){base,0,headers,headers,base+USER_IMAGE_PAGE,PF_R};
    unsigned pages=1;int found=0;
    for(unsigned i=0;i<count;i++){
        const uint8_t *h=f+sections+40u*i;
        uint64_t vs=le(h+8,4),rva=le(h+12,4),raw=le(h+16,4),off=le(h+20,4);
        unsigned ch=(unsigned)le(h+36,4),flags=PF_R;
        /* Refuse object relocations, shared, discardable or unusual sections,
         * and require the known CODE, initialized DATA or BSS profile. */
        unsigned section_kind=ch&0xe0;
        /* A relocation table may be marked discardable; map it read-only. */
        if(reloc&&ch==0x42000040u&&rva==dirs->rva[5]&&
           vs==dirs->size[5])ch &= ~0x02000000u;
        if(le(h+24,8)||le(h+32,4)||(ch&~0xe00000e0u)||!(ch&0x40000000u)||
           (section_kind!=0x20&&section_kind!=0x40&&section_kind!=0x80)||!vs||
           rva<USER_IMAGE_PAGE||rva%USER_IMAGE_PAGE||rva>=size||
           (raw&&(!off||off<headers||off%fa||raw%fa||!span(off,raw,n)))||
           (!raw&&off)||(section_kind==0x80&&raw)||(section_kind!=0x80&&!raw))return 0;
        if(ch&0x80000000u)flags|=PF_W;
        if(ch&0x20000000u)flags|=PF_X;
        if((flags&(PF_W|PF_X))==(PF_W|PF_X)||((section_kind==0x20)!=!!(flags&PF_X)))return 0;
        uint64_t mem=vs>raw?vs:raw;
        if(mem>size-rva)return 0;
        uint64_t end=(rva+mem+USER_IMAGE_PAGE-1)&~(uint64_t)(USER_IMAGE_PAGE-1);
        unsigned add=(unsigned)((end-rva)/USER_IMAGE_PAGE);
        if(add>USER_IMAGE_MAX_PAGES-pages)return 0;
        pages+=add;
        for(unsigned j=0;j<p->count;j++){
            const struct load *l=&p->load[j];
            if(base+rva<l->end&&l->va<base+end)return 0;
            if(raw&&l->filesz&&off<l->offset+l->filesz&&l->offset<off+raw)return 0;
        }
        p->load[p->count++]=(struct load){base+rva,off,raw,vs,base+end,flags};
        if((flags&PF_X)&&((is_dll&&!entry)||(entry>=rva&&entry-rva<vs&&entry-rva<raw)))found=1;
    }
    return found;
}
/* All tables/names must be in initialized, non-executable image bytes.
 * Resolve RVAs through the already checked section geometry, never by
 * treating an RVA as a file offset. No forwarders or ordinal imports. */
static const uint8_t *pe_view(const uint8_t *f,const struct plan *p,
        uint64_t base,uint64_t rva,uint64_t len,unsigned flags){
    if(rva>UINT32_MAX||!len)return 0;
    for(unsigned i=1;i<p->count;i++){
        const struct load *l=&p->load[i];
        uint64_t start=l->va-base;
        if(l->flags==flags&&rva>=start&&rva-start<=l->filesz&&
           rva-start<=l->memsz&&len<=l->memsz-(rva-start)&&len<=l->filesz-(rva-start))return f+l->offset+rva-start;
    }
    return 0;
}
static int pe_name_mode(const uint8_t *f,const struct plan *p,uint64_t base,
                   uint64_t rva,const char *name,int fold){
    for(unsigned i=0;i<128;i++){
        const uint8_t *b=pe_view(f,p,base,rva+i,1,PF_R);
        if(!b)return 0;
        unsigned c=*b,d=(uint8_t)name[i];
        if(fold){if(c>=65&&c<=90)c+=32;if(d>=65&&d<=90)d+=32;}
        if(c!=d)return 0;
        if(!*b)return 1;
    }
    return 0;
}
static int pe_name(const uint8_t *f,const struct plan *p,uint64_t base,uint64_t rva,const char *name){
    return pe_name_mode(f,p,base,rva,name,0);
}
static uint64_t pe_strlen(const char *name){
    uint64_t n=0;while(name[n])n++;return n;
}
static int pe_overlap(uint64_t a,uint64_t n,uint64_t b,uint64_t m){
    return a<b+m&&b<a+n;
}
#define PE_MAX_IMPORTS 48u
struct pe_bindings {unsigned count;uint64_t iat[PE_MAX_IMPORTS],target[PE_MAX_IMPORTS],exports[PE_MAX_IMPORTS];
    uint64_t ilt_r,iat_r,table_bytes,module_r,module_bytes,hint[PE_MAX_IMPORTS],hint_bytes[PE_MAX_IMPORTS];
    uint64_t ordinal_targets[PE_MAX_IMPORTS];unsigned ordinal_base;};
static int pe_allowed_name(const uint8_t *f,const struct plan *p,uint64_t base,uint64_t rva,
                           const char *const *allowed,unsigned count){
    for(unsigned i=0;i<count;i++)if(pe_name(f,p,base,rva,allowed[i]))return (int)i;
    return -1;
}
static int pe_bind_named_at(const uint8_t *exe,const struct plan *ep,const struct pe_dirs *ed,
                         const uint8_t *dll,const struct plan *dp,const struct pe_dirs *dd,
                         const char *module,const char *const *allowed,unsigned count,
                         struct pe_bindings *bind,unsigned idx,unsigned descriptors,uint64_t dllbase,uint64_t callerbase,int provider_dependencies,uint64_t forward_target){
    uint64_t er=ed->rva[1],ez=ed->size[1],dr=dd->rva[0],dz=dd->size[0],ts=ed->size[12];
    const uint8_t *imp=pe_view(exe,ep,callerbase,er,ez,PF_R);
    const uint8_t *exp=pe_view(dll,dp,dllbase,dr,dz,PF_R);
    if(!count||count>PE_MAX_IMPORTS||!imp||!descriptors||descriptors>2||idx>=descriptors||ez<20u*(descriptors+1)||!exp||dz<40)return 0;
    unsigned desc_bytes=20u*(descriptors+1);
    for(unsigned i=20u*descriptors;i<desc_bytes;i++)if(imp[i])return 0;
    imp+=20u*idx;
    if(le(imp+4,8))return 0;
    if(!provider_dependencies&&dd->size[12])return 0;
    if(dd->rva[1]&&!provider_dependencies){
        const uint8_t *empty=pe_view(dll,dp,dllbase,dd->rva[1],dd->size[1],PF_R);
        if(!empty||dd->size[1]<20)return 0;
        for(uint64_t i=0;i<dd->size[1];i++)if(empty[i])return 0;
    }
    uint64_t ilt=le(imp,4),ir=le(imp+16,4),module_rva=le(imp+12,4);
    if(!ir||ir%8||ilt%8)return 0;
    if(!ilt)ilt=ir; /* Unbound FirstThunk is also the lookup table. */
    unsigned imports=0;
    for(;imports<=count;imports++){
        const uint8_t *entry=pe_view(exe,ep,callerbase,ilt+8*imports,8,PF_R);
        if(!entry)return 0;
        if(!le(entry,8))break;
    }
    if(!imports||imports>count)return 0;
    uint64_t bytes=8u*(imports+1);
    if((descriptors==1&&ts&&(ir!=ed->rva[12]||ts!=bytes))||
       pe_overlap(ir,bytes,er,desc_bytes)||pe_overlap(ilt,bytes,er,desc_bytes)||
       (ilt!=ir&&pe_overlap(ir,bytes,ilt,bytes))||
       pe_overlap(ir,bytes,module_rva,pe_strlen(module)+1)||
       pe_overlap(ilt,bytes,module_rva,pe_strlen(module)+1))return 0;
    const uint8_t *lookup=pe_view(exe,ep,callerbase,ilt,bytes,PF_R);
    const uint8_t *address=pe_view(exe,ep,callerbase,ir,bytes,PF_R);
    if(!lookup||!address||le(address+8*imports,8)||
       !pe_name_mode(exe,ep,callerbase,module_rva,module,1)||
       !pe_name_mode(dll,dp,dllbase,le(exp+12,4),module,1)||
       le(exp,4)||le(exp+20,4)!=count||le(exp+24,4)!=count)return 0;
    uint64_t eat_r=le(exp+28,4),name_r=le(exp+32,4),ord_r=le(exp+36,4);
    if(eat_r<dr||eat_r-dr>dz||4u*count>dz-(eat_r-dr)||
       name_r<dr||name_r-dr>dz||4u*count>dz-(name_r-dr)||
       ord_r<dr||ord_r-dr>dz||2u*count>dz-(ord_r-dr))return 0;
    const uint8_t *eat=pe_view(dll,dp,dllbase,eat_r,4u*count,PF_R);
    const uint8_t *names=pe_view(dll,dp,dllbase,name_r,4u*count,PF_R);
    const uint8_t *ord=pe_view(dll,dp,dllbase,ord_r,2u*count,PF_R);
    if(!eat||!names||!ord)return 0;
    uint64_t exports[PE_MAX_IMPORTS]={0},seen_ord=0;unsigned name_by_ordinal[PE_MAX_IMPORTS]={0};
    uint64_t ordinal_base=le(exp+16,4);
    if(descriptors==2&&(!ordinal_base||ordinal_base>65536u-count))return 0;
    for(unsigned i=0;i<count;i++){
        int name=pe_allowed_name(dll,dp,dllbase,le(names+4*i,4),allowed,count);
        uint64_t ordinal=le(ord+2*i,2);
        if(name<0||exports[name]||ordinal>=count||(seen_ord&(UINT64_C(1)<<ordinal)))return 0;
        seen_ord|=UINT64_C(1)<<ordinal;
        uint64_t fn=le(eat+4*ordinal,4);
        if(forward_target&&(unsigned)name==USER_IMAGE_WIN_LEGACY_EXPORTS){
            /* Single explicit edge. Never publish a pointer into the export
             * string; its destination was validated as leaf NTDLL RX. */
            static const char fwd[]="ntdll.RtlMoveMemory";
            if(fn<dr||fn-dr>=dz||sizeof(fwd)>dz-(fn-dr)||
               !pe_name(dll,dp,dllbase,fn,fwd)||
               !pe_view(dll,dp,dllbase,fn,sizeof(fwd),PF_R)||
               pe_overlap(fn,sizeof(fwd),eat_r,4u*count)||
               pe_overlap(fn,sizeof(fwd),name_r,4u*count)||
               pe_overlap(fn,sizeof(fwd),ord_r,2u*count))return 0;
            exports[name]=forward_target;
        }else{
            if((fn>=dr&&fn-dr<dz)||!pe_view(dll,dp,dllbase,fn,1,PF_R|PF_X))return 0;
            exports[name]=dllbase+fn;
        }
        name_by_ordinal[ordinal]=(unsigned)name;
        bind->ordinal_targets[ordinal]=exports[name];
    }
    uint64_t seen=0;
    for(unsigned i=0;i<imports;i++){
        uint64_t hint=le(lookup+8*i,8);
        if(!hint||hint!=le(address+8*i,8))return 0;
        int name=-1;
        if(hint&(UINT64_C(1)<<63)){
            /* Permit ordinals only in the dual-module profile; all
             * admitted exports are still validated named RX functions. */
            uint64_t ordinal=hint&65535u;
            if(descriptors!=2||(hint&UINT64_C(0x7fffffffffff0000))||
               ordinal<ordinal_base||ordinal-ordinal_base>=count)return 0;
            name=(int)name_by_ordinal[ordinal-ordinal_base];
            bind->hint[i]=bind->hint_bytes[i]=0;
        }else{
            if(hint>UINT32_MAX-2||!pe_view(exe,ep,callerbase,hint,2,PF_R))return 0;
            name=pe_allowed_name(exe,ep,callerbase,hint+2,allowed,count);
            if(name<0)return 0;
            uint64_t name_bytes=3+pe_strlen(allowed[name]);
            if(pe_overlap(hint,name_bytes,ir,bytes)||pe_overlap(hint,name_bytes,ilt,bytes)||
               pe_overlap(hint,name_bytes,er,desc_bytes))return 0;
            bind->hint[i]=hint;bind->hint_bytes[i]=name_bytes;
        }
        if(name<0||!exports[name]||(seen&(UINT64_C(1)<<name)))return 0;
        seen|=UINT64_C(1)<<name;
        bind->iat[i]=callerbase+ir+8*i;
        bind->target[i]=exports[name];
    }
    for(unsigned i=0;i<count;i++)bind->exports[i]=exports[i];
    bind->ordinal_base=(unsigned)ordinal_base;
    bind->count=imports;bind->ilt_r=ilt;bind->iat_r=ir;bind->table_bytes=bytes;
    bind->module_r=module_rva;bind->module_bytes=pe_strlen(module)+1;return 1;
}
static int pe_bind_named(const uint8_t *exe,const struct plan *ep,const struct pe_dirs *ed,
                         const uint8_t *dll,const struct plan *dp,const struct pe_dirs *dd,
                         const char *module,const char *const *allowed,unsigned count,
                         struct pe_bindings *bind,unsigned idx,unsigned descriptors,uint64_t dllbase){
    return pe_bind_named_at(exe,ep,ed,dll,dp,dd,module,allowed,count,bind,idx,descriptors,dllbase,USER_IMAGE_BASE,0,0);
}
/* Admit bounded AMD64 RUNTIME_FUNCTION and version-1 UNWIND_INFO
 * without performing an unwind. No handlers, chaining or machine frames.
 * Checked metadata may be retained in RO/NX user pages for future SEH. */
static int pe_unwind_overlaps_iat(const struct pe_bindings *b,uint64_t rva,uint64_t n){
    for(unsigned i=0;i<b->count;i++)
        if(pe_overlap(rva,n,b->iat[i]-USER_IMAGE_BASE,8))return 1;
    return 0;
}
static int pe_nonvol(unsigned reg){
    return reg==3||reg==5||reg==6||reg==7||(reg>=12&&reg<=15);
}
static int pe_validate_unwind(const uint8_t *f,const struct plan *p,
                              const struct pe_dirs *d,const struct pe_bindings *b){
    uint64_t r=d->rva[3],n=d->size[3];
    if(!n)return 1;
    if(r%4||n%12||n>128*12||pe_unwind_overlaps_iat(b,r,n))return 0;
    const uint8_t *table=pe_view(f,p,USER_IMAGE_BASE,r,n,PF_R);
    if(!table)return 0;
    uint64_t last=0;
    for(uint64_t i=0;i<n;i+=12){
        uint64_t begin=le(table+i,4),end=le(table+i+4,4),u=le(table+i+8,4);
        if(begin<last||end<=begin||!pe_view(f,p,USER_IMAGE_BASE,begin,end-begin,PF_R|PF_X)||
           u%4)return 0;
        const uint8_t *head=pe_view(f,p,USER_IMAGE_BASE,u,4,PF_R);
        if(!head||head[0]!=1||head[1]>end-begin||head[2]>64)return 0;
        unsigned pro=head[1],count=head[2],frame=head[3]&15,frame_off=head[3]>>4;
        if((!frame&&frame_off)||(frame&&!pe_nonvol(frame)))return 0;
        uint64_t len=4+2*((count+1u)&~1u);
        const uint8_t *info=pe_view(f,p,USER_IMAGE_BASE,u,len,PF_R);
        if(!info||pe_overlap(u,len,r,n)||pe_unwind_overlaps_iat(b,u,len))return 0;
        unsigned prior=pro,frame_set=0;uint64_t stack=0;
        for(unsigned j=0;j<count;){
            unsigned offset=info[4+2*j],op=info[5+2*j]&15,arg=info[5+2*j]>>4,extra=0;
            if(!offset||offset>prior)return 0;
            prior=offset;
            switch(op){
            case 0: if(!pe_nonvol(arg))return 0;stack+=8;break; /* PUSH_NONVOL */
            case 1: if(arg>1)return 0;extra=arg?2:1;break; /* ALLOC_LARGE */
            case 2: stack+=8u*(arg+1);break; /* ALLOC_SMALL */
            case 3: if(arg||!frame||frame_set++)return 0;break; /* SET_FPREG */
            case 4: case 5: if(!pe_nonvol(arg))return 0;extra=op==4?1:2;break;
            case 8: case 9: if(arg<6)return 0;extra=op==8?1:2;break;
            default:return 0;
            }
            if(extra>count-j-1)return 0;
            if(op==1){
                uint64_t allocation=le(info+6+2*j,2*extra);
                if(!arg)allocation*=8;
                if(!allocation||allocation%8)return 0;
                stack+=allocation;
            }
            if(stack>UINT64_C(0x100000))return 0;
            j+=1+extra;
        }
        if(!!frame!=!!frame_set)return 0;
        last=end;
    }
    return 1;
}
static void clear(uint8_t *p){
    volatile uint8_t *q=p;for(unsigned i=0;i<USER_IMAGE_PAGE;i++)q[i]=0;
}
static const struct user_frame *owned(const struct user_image *s,uint64_t pa){
    for(unsigned i=0;i<s->count;i++)if(s->frames[i].phys==pa)
        return &s->frames[i];
    return 0;
}
static struct user_frame *new_frame(struct user_image *s){
    if(s->count>=USER_IMAGE_MAX_FRAMES)return 0;
    struct user_frame f={0,0};
    if(!s->allocator.allocate(s->allocator.ctx,&f))return 0;
    /* Trusted allocator contract: success means a fresh, unique RAM page.
     * Do not scrub or release a duplicated existing page on bad callback. */
    if(!f.phys||f.phys>=PMM_LIMIT||f.phys%USER_IMAGE_PAGE||!f.bytes||
       (uintptr_t)f.bytes%USER_IMAGE_PAGE||owned(s,f.phys))return 0;
    for(unsigned i=0;i<s->count;i++)if(s->frames[i].bytes==f.bytes)return 0;
    clear(f.bytes);
    s->frames[s->count]=f;return &s->frames[s->count++];
}
static uint64_t *page_leaf(struct user_image *s,uint64_t va,int create){
    const struct user_frame *table=owned(s,s->root);
    if(!table||va<USER_IMAGE_BASE||va>=USER_IMAGE_LIMIT||va%USER_IMAGE_PAGE)return 0;
    for(unsigned shift=39;shift>=21;shift-=9){
        uint64_t *e=&((uint64_t *)table->bytes)[(va>>shift)&511];
        if(!*e){
            if(!create)return 0;
            struct user_frame *next=new_frame(s);
            if(!next)return 0;
            *e=next->phys|USER_IMAGE_PTE_PRESENT|USER_IMAGE_PTE_WRITE|USER_IMAGE_PTE_USER;
        }
        if((*e&~(PAGE_MASK|UINT64_C(0x20)))!=7)return 0;
        table=owned(s,*e&PAGE_MASK);if(!table)return 0;
    }
    return &((uint64_t *)table->bytes)[(va>>12)&511];
}
static int map_page(struct user_image *s,uint64_t va,unsigned flags,const uint8_t *src,unsigned bytes){
    uint64_t *leaf=page_leaf(s,va,1);
    if(!leaf||*leaf||bytes>USER_IMAGE_PAGE)return 0;
    struct user_frame *data=new_frame(s);if(!data)return 0;
    for(unsigned i=0;i<bytes;i++)data->bytes[i]=src[i];
    *leaf=data->phys|USER_IMAGE_PTE_PRESENT|USER_IMAGE_PTE_USER|
        ((flags&PF_W)?USER_IMAGE_PTE_WRITE:0)|((flags&PF_X)?0:USER_IMAGE_PTE_NX);
    return 1;
}
int user_image_discard(struct user_image *s){
    if(!s)return 0;
    s->ready=0;s->root=s->entry=s->stack_top=0;
    while(s->count){
        struct user_frame f=s->frames[s->count-1];
        clear(f.bytes);
        if(!s->allocator.release(s->allocator.ctx,f))return 0;
        s->frames[--s->count]=(struct user_frame){0,0};
    }
    *s=(struct user_image){0};return 1;
}
static int stage_loads(struct user_image *s,const uint8_t *f,const struct plan *p){
    for(unsigned i=0;i<p->count;i++){
        const struct load *l=&p->load[i];
        for(uint64_t va=l->va;va<l->end;va+=USER_IMAGE_PAGE){
            uint64_t off=va-l->va;
            unsigned bytes=off>=l->filesz?0:(unsigned)(l->filesz-off>USER_IMAGE_PAGE?USER_IMAGE_PAGE:l->filesz-off);
            if(!map_page(s,va,l->flags,bytes?f+l->offset+off:0,bytes))return 0;
        }
    }
    return 1;
}
static int stage_plan_modules(struct user_image *s,const uint8_t *f,const struct user_allocator *a,
        const struct plan *p,const uint8_t *dll,const struct plan *dp,
        const uint8_t *dll2,const struct plan *dp2){
    if(!s||s->count||s->ready||!a||!a->allocate||!a->release)return 0;
    s->allocator=*a;
    struct user_frame *root=new_frame(s);
    if(!root)goto fail;
    s->root=root->phys;
    if(!stage_loads(s,f,p)||(dp&&!stage_loads(s,dll,dp))||(dp2&&!stage_loads(s,dll2,dp2)))goto fail;
    for(uint64_t va=STACK_BASE;va<USER_IMAGE_LIMIT;va+=USER_IMAGE_PAGE)
        if(!map_page(s,va,PF_R|PF_W,0,0))goto fail;
    for(uint64_t va=USER_IMAGE_STACK2_TOP-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE;va<USER_IMAGE_STACK2_TOP;va+=USER_IMAGE_PAGE)
        if(!map_page(s,va,PF_R|PF_W,0,0))goto fail;
    for(unsigned i=0;i<USER_IMAGE_HEAP_PAGES;i++)
        if(!page_leaf(s,USER_IMAGE_HEAP_BASE+i*USER_IMAGE_PAGE,1))goto fail;
    for(unsigned i=0;i<(dp2?5u:2u);i++)
        if(!map_page(s,USER_IMAGE_TLS_BASE+i*USER_IMAGE_PAGE,PF_R|PF_W,0,0))goto fail;
    s->entry=p->entry;s->stack_top=USER_IMAGE_LIMIT;s->ready=1;return 1;
fail:
    (void)user_image_discard(s);return 0;
}
static int stage_plan_pair(struct user_image *s,const uint8_t *f,const struct user_allocator *a,
        const struct plan *p,const uint8_t *dll,const struct plan *dp){
    return stage_plan_modules(s,f,a,p,dll,dp,0,0);
}
int user_image_stage(struct user_image *s,const uint8_t *f,size_t n,const struct user_allocator *a){
    struct plan p;
    return make_plan(f,n,&p)&&stage_plan_pair(s,f,a,&p,0,0);
}
int user_image_stage_pe(struct user_image *s,const uint8_t *f,size_t n,const struct user_allocator *a){
    struct plan p;struct pe_dirs dirs;
    return make_pe_plan(f,n,&p,PE_STATIC,&dirs)&&stage_plan_pair(s,f,a,&p,0,0);
}
/* Narrow DIR64 relocation profile: standalone or named-import executable, bounded
 * sorted fixups, initialized targets, and in-image original pointers only.
 * Validate the entire table before allocating or changing the image. */
#define PE_MAX_RELOCS 64u
struct pe_fixup {uint64_t va,value;};
/* Bounded single-module static TLS directory. The template and index
 * are writable initialized bytes; the directory and callback vector
 * are RO. Only one executable callback is admitted. */
struct pe_tls_plan {uint64_t dir,template,index,vector,callback;unsigned bytes,zero;};
static int pe_plan_tls(const uint8_t *f,const struct plan *p,const struct pe_dirs *d,struct pe_tls_plan *t){
    if(!d->size[9])return 1;
    uint64_t base=p->load[0].va,r=d->rva[9];
    const uint8_t *tls=pe_view(f,p,base,r,40,PF_R);
    if(!tls||d->size[9]!=40||r%8||le(tls+36,4))return 0;
    uint64_t start=le(tls,8),end=le(tls+8,8),index=le(tls+16,8),vector=le(tls+24,8),zero=le(tls+32,4);
    if(start<d->preferred||end<=start||end-start>USER_IMAGE_WIN_TLS_MAX||
       zero>USER_IMAGE_WIN_TLS_MAX-(end-start)||index<d->preferred||vector<d->preferred)return 0;
    start-=d->preferred;end-=d->preferred;index-=d->preferred;vector-=d->preferred;
    if(index%4||vector%8||(start&4095)+end-start>USER_IMAGE_PAGE||!pe_view(f,p,base,start,end-start,PF_R|PF_W)||
       !pe_view(f,p,base,index,4,PF_R|PF_W)||pe_overlap(start,end-start,index,4)||
       pe_overlap(r,40,vector,16))return 0;
    const uint8_t *callbacks=pe_view(f,p,base,vector,16,PF_R);
    if(!callbacks||le(callbacks+8,8)||le(callbacks,8)<d->preferred)return 0;
    uint64_t callback=le(callbacks,8)-d->preferred;
    if(!pe_view(f,p,base,callback,1,PF_R|PF_X))return 0;
    for(unsigned i=0;i<16;i++)if(i!=9&&d->size[i]&&
        (pe_overlap(r,40,d->rva[i],d->size[i])||pe_overlap(vector,16,d->rva[i],d->size[i])))return 0;
    *t=(struct pe_tls_plan){r,start,index,vector,callback,(unsigned)(end-start),(unsigned)zero};
    return 1;
}
static int pe_tls_slot(const struct pe_tls_plan *t,uint64_t target){
    if(!t||!t->dir)return 0;
    if(target>=t->dir&&target-t->dir<32&&(target-t->dir)%8==0)return 1;
    if(target==t->vector)return 1;
    return 0;
}
static int pe_tls_disjoint_bind(const struct pe_tls_plan *t,const struct pe_bindings *b){
    if(!t->dir)return 1;
    const uint64_t r[]={b->iat_r,b->ilt_r,b->module_r},z[]={b->table_bytes,b->table_bytes,b->module_bytes};
    for(unsigned i=0;i<3;i++)if(pe_overlap(t->dir,40,r[i],z[i])||pe_overlap(t->vector,16,r[i],z[i]))return 0;
    for(unsigned i=0;i<b->count;i++)if(b->hint_bytes[i]&&
        (pe_overlap(t->dir,40,b->hint[i],b->hint_bytes[i])||pe_overlap(t->vector,16,b->hint[i],b->hint_bytes[i])))return 0;
    return 1;
}
static int pe_plan_fixups_tls(const uint8_t *f,const struct plan *p,const struct pe_dirs *d,
                          struct pe_fixup *fix,unsigned *out,const struct pe_tls_plan *tls){
    uint64_t base=p->load[0].va;
    unsigned count=0,tls_slots=0;uint64_t last=0;
    uint64_t r=d->rva[5],len=d->size[5];
    const uint8_t *tab=pe_view(f,p,base,r,len,PF_R);
    if(!tab||len>4096)return 0;
    for(uint64_t at=0;at<len;){
        if(len-at<8)return 0;
        uint64_t page=le(tab+at,4),block=le(tab+at+4,4);
        if(page%USER_IMAGE_PAGE||block<8||block%4||block>len-at)return 0;
        for(uint64_t off=8;off<block;off+=2){
            unsigned item=(unsigned)le(tab+at+off,2),type=item>>12;
            if(!type)continue;
            uint64_t target=page+(item&4095);
            if(type!=10||count==PE_MAX_RELOCS||(item&4095)>4088||
               (count&&target<last+8)||(target<r+len&&r<target+8))return 0;
            const uint8_t *b=pe_view(f,p,base,target,8,PF_R|PF_X);
            if(!b)b=pe_view(f,p,base,target,8,PF_R|PF_W);
            /* Imported metadata is read-only and never a relocation target. */
            if(tls&&tls->dir){
                int slot=pe_tls_slot(tls,target);
                if(!slot&&(pe_overlap(target,8,tls->dir,40)||pe_overlap(target,8,tls->vector,16)||
                    pe_overlap(target,8,tls->index,4)))return 0;
                if(slot){b=pe_view(f,p,base,target,8,PF_R);tls_slots++;}
            }
            if(!b&&!d->size[1]&&!d->size[0])b=pe_view(f,p,base,target,8,PF_R);
            if(!b)return 0;
            uint64_t old=le(b,8);
            if(old<d->preferred)return 0;
            uint64_t value=old-d->preferred;int valid=0;
            for(unsigned j=1;j<p->count;j++)
                if(value>=p->load[j].va-base&&value-(p->load[j].va-base)<p->load[j].memsz)valid=1;
            if(!valid&&!(tls&&tls->dir&&target==tls->dir+8&&value==tls->template+tls->bytes))return 0;
            fix[count++]=(struct pe_fixup){base+target,base+value};
            last=target;
        }
        at+=block;
    }
    if(tls&&tls->dir&&tls_slots!=5)return 0;
    *out=count;return count!=0;
}
static int pe_plan_fixups(const uint8_t *f,const struct plan *p,const struct pe_dirs *d,struct pe_fixup *fix,unsigned *out){
    return pe_plan_fixups_tls(f,p,d,fix,out,0);
}
static int pe_apply_fixups(struct user_image *s,const struct pe_fixup *fix,unsigned count){
    for(unsigned i=0;i<count;i++){
        uint64_t pte;const uint8_t *alias;
        if(!user_image_lookup(s,fix[i].va,&pte,&alias)){
            (void)user_image_discard(s);return 0;
        }
        for(unsigned b=0;b<8;b++)((uint8_t *)alias)[b]=(uint8_t)(fix[i].value>>(8*b));
    }
    return 1;
}
int user_image_stage_pe_reloc(struct user_image *s,const uint8_t *f,size_t n,const struct user_allocator *a){
    struct plan p;struct pe_dirs d;struct pe_fixup fix[PE_MAX_RELOCS];unsigned count=0;
    return make_pe_plan(f,n,&p,PE_RELOC,&d)&&pe_plan_fixups(f,&p,&d,fix,&count)&&
           stage_plan_pair(s,f,a,&p,0,0)&&pe_apply_fixups(s,fix,count);
}

static int stage_pe_named_pair(struct user_image *s,const uint8_t *exe,size_t en,
        const uint8_t *dll,size_t dn,const struct user_allocator *a,
        const char *module,const char *const *symbols,unsigned count,int allow_reloc,int driver){
    struct plan ep,dp;struct pe_dirs ed,dd;struct pe_bindings bind;uint64_t pte;
    const uint8_t *alias[PE_MAX_IMPORTS];
    struct pe_fixup fix[PE_MAX_RELOCS];unsigned fixes=0;
    if(driver){
        if(!make_pe_plan(exe,en,&ep,PE_DRIVER_RELOC,&ed)||!pe_plan_fixups(exe,&ep,&ed,fix,&fixes))return 0;
    }else if(!make_pe_plan(exe,en,&ep,PE_IMPORT,&ed)&&
       (!allow_reloc||!make_pe_plan(exe,en,&ep,PE_IMPORT_RELOC,&ed)||
        !pe_plan_fixups(exe,&ep,&ed,fix,&fixes)))return 0;
    if(!make_pe_plan(dll,dn,&dp,driver?PE_DRIVER_DLL:PE_DLL,&dd)||
       !pe_bind_named(exe,&ep,&ed,dll,&dp,&dd,module,symbols,count,&bind,0,1,PE_DLL_BASE)||
       !pe_validate_unwind(exe,&ep,&ed,&bind)||
       !stage_plan_pair(s,exe,a,&ep,dll,&dp)||!pe_apply_fixups(s,fix,fixes))return 0;
    for(unsigned i=0;i<bind.count;i++)
        if(!user_image_lookup(s,bind.iat[i],&pte,&alias[i])||
           (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|5)){
            (void)user_image_discard(s);return 0;
        }
    /* Patch all resolved IAT slots only after the full pair is validated.
     * No writable user alias is created. */
    for(unsigned j=0;j<bind.count;j++)for(unsigned i=0;i<8;i++)
        ((uint8_t *)alias[j])[i]=(uint8_t)(bind.target[j]>>(8*i));
    if(allow_reloc&&!driver)for(unsigned i=0;i<count;i++)s->win_exports[i]=bind.exports[i];
    return 1;
}
int user_image_stage_pe_pair(struct user_image *s,const uint8_t *exe,size_t en,
        const uint8_t *dll,size_t dn,const struct user_allocator *a){
    static const char *const symbols[]={"NinjaProbeAdd"};
    return stage_pe_named_pair(s,exe,en,dll,dn,a,"ninjaprobe.dll",symbols,1,0,0);
}
static const char *const win_symbols[]={"GetCurrentProcessId","GetCurrentThreadId","ExitProcess","VirtualAlloc","VirtualFree","GetLastError","CreateFileW","ReadFile","WriteFile","CloseHandle","GetModuleHandleW","GetProcAddress","GetCommandLineW","SetLastError","RtlMoveMemory","TlsAlloc","TlsFree","TlsGetValue","TlsSetValue","GetProcessHeap","HeapAlloc","HeapFree","HeapReAlloc","HeapSize","CreateThread","WaitForSingleObject","GetExitCodeThread","ExitThread","NinjaThreadStart","CreateEventW","SetEvent","ResetEvent","GetModuleHandleA","LoadLibraryW","LoadLibraryA","FreeLibrary","GetModuleFileNameW","GetModuleFileNameA"};
_Static_assert(sizeof(win_symbols)/sizeof(*win_symbols)==USER_IMAGE_WIN_EXPORTS,"export count");
int user_image_stage_winapi_pair(struct user_image *s,const uint8_t *exe,size_t en,
        const uint8_t *dll,size_t dn,const struct user_allocator *a){
    if(!stage_pe_named_pair(s,exe,en,dll,dn,a,"kernel32.dll",win_symbols,USER_IMAGE_WIN_LEGACY_EXPORTS,1,0))return 0;
    s->winapi=1;return 1;
}
/* Bounded two-module import graph. All writable-through-kernel IAT slots
 * must be disjoint from BOTH modules' lookup tables, names and descriptors.
 * One validated KERNEL32 -> NTDLL edge; only the second DLL may have an entry. */
static int pe_disjoint_metadata(const struct pe_bindings *a,const struct pe_bindings *b){
    const uint64_t ar[]={a->iat_r,a->ilt_r,a->module_r},az[]={a->table_bytes,a->table_bytes,a->module_bytes};
    const uint64_t br[]={b->iat_r,b->ilt_r,b->module_r},bz[]={b->table_bytes,b->table_bytes,b->module_bytes};
    for(unsigned i=0;i<3;i++){
        for(unsigned j=0;j<3;j++)if(pe_overlap(ar[i],az[i],br[j],bz[j]))return 0;
        for(unsigned j=0;j<b->count;j++)if(pe_overlap(ar[i],az[i],b->hint[j],b->hint_bytes[j]))return 0;
    }
    for(unsigned i=0;i<a->count;i++){
        for(unsigned j=0;j<3;j++)if(pe_overlap(a->hint[i],a->hint_bytes[i],br[j],bz[j]))return 0;
        for(unsigned j=0;j<b->count;j++)if(pe_overlap(a->hint[i],a->hint_bytes[i],b->hint[j],b->hint_bytes[j]))return 0;
    }
    return 1;
}
int user_image_stage_winapi_dual(struct user_image *s,const uint8_t *exe,size_t en,
        const uint8_t *kernel32,size_t kn,const uint8_t *ntdll,size_t nn,const struct user_allocator *a){
    static const char *const nt_symbols[]={"RtlInitUnicodeString","RtlMoveMemory"};
    struct plan ep,kp,np;struct pe_dirs ed,kd,nd;
    struct pe_bindings kb={0},nb={0},dep={0},all;
    struct pe_tls_plan tls={0};
    struct pe_fixup fix[PE_MAX_RELOCS],kfix[PE_MAX_RELOCS],nfix[PE_MAX_RELOCS];
    unsigned fixes=0,kfixes=0,nfixes=0;
    if((!make_pe_plan(exe,en,&ep,PE_IMPORT,&ed)&&
        (!make_pe_plan(exe,en,&ep,PE_DUAL_IMPORT_RELOC,&ed)||!pe_plan_tls(exe,&ep,&ed,&tls)||!pe_plan_fixups_tls(exe,&ep,&ed,fix,&fixes,&tls)))||
       (!make_pe_plan(kernel32,kn,&kp,PE_DLL,&kd)&&
        (!make_pe_plan(kernel32,kn,&kp,PE_DLL_RELOC,&kd)||!pe_plan_fixups(kernel32,&kp,&kd,kfix,&kfixes)))||
       (!make_pe_plan(ntdll,nn,&np,PE_DLL2,&nd)&&
        (!make_pe_plan(ntdll,nn,&np,PE_DLL2_RELOC,&nd)||!pe_plan_fixups(ntdll,&np,&nd,nfix,&nfixes))))return 0;
    for(unsigned i=0;i<kp.count;i++)if(kp.load[i].end>USER_IMAGE_WIN_DLL2)return 0;
    /* Validate the single forward dependency KERNEL32 -> NTDLL before
     * allowing any EXE imports from KERNEL32. NTDLL must remain a leaf. */
    if(kd.size[1]){
        const uint8_t *imports=pe_view(kernel32,&kp,PE_DLL_BASE,kd.rva[1],kd.size[1],PF_R);
        if(!imports||kd.size[1]<20)return 0;
        int nonempty=0;
        for(uint64_t i=0;i<kd.size[1];i++)if(imports[i]){nonempty=1;break;}
        if(nonempty&&!pe_bind_named_at(kernel32,&kp,&kd,ntdll,&np,&nd,"ntdll.dll",nt_symbols,USER_IMAGE_NT_EXPORTS,
            &dep,0,1,USER_IMAGE_WIN_DLL2,PE_DLL_BASE,0,0))return 0;
        if(!nonempty&&kd.size[12])return 0;
        if(dep.count){
            uint64_t r=kd.rva[0],z=kd.size[0];
            if(pe_overlap(r,z,kd.rva[1],kd.size[1])||
               pe_overlap(r,z,dep.iat_r,dep.table_bytes)||
               pe_overlap(r,z,dep.ilt_r,dep.table_bytes)||
               pe_overlap(r,z,dep.module_r,dep.module_bytes))return 0;
            for(unsigned i=0;i<dep.count;i++)if(pe_overlap(r,z,dep.hint[i],dep.hint_bytes[i]))return 0;
        }
    }else if(kd.size[12])return 0;
    /* Resolve the leaf first, independent of descriptor order. All
     * forwarded targets are taken from its validated RX export map. */
    unsigned ni=1;
    if(!pe_bind_named(exe,&ep,&ed,ntdll,&np,&nd,"ntdll.dll",nt_symbols,USER_IMAGE_NT_EXPORTS,&nb,ni,2,USER_IMAGE_WIN_DLL2)){
        nb=(struct pe_bindings){0};ni=0;
        if(!pe_bind_named(exe,&ep,&ed,ntdll,&np,&nd,"ntdll.dll",nt_symbols,USER_IMAGE_NT_EXPORTS,&nb,ni,2,USER_IMAGE_WIN_DLL2))return 0;
    }
    if(!dep.count||!pe_bind_named_at(exe,&ep,&ed,kernel32,&kp,&kd,"kernel32.dll",win_symbols,USER_IMAGE_WIN_EXPORTS,
        &kb,1-ni,2,PE_DLL_BASE,USER_IMAGE_BASE,1,nb.exports[1]))return 0;
    if(!pe_disjoint_metadata(&kb,&nb)||kb.count+nb.count>PE_MAX_IMPORTS||
       !pe_tls_disjoint_bind(&tls,&kb)||!pe_tls_disjoint_bind(&tls,&nb))return 0;
    if(ed.size[12]){
        uint64_t start=kb.iat_r<nb.iat_r?kb.iat_r:nb.iat_r;
        if((kb.iat_r+kb.table_bytes!=nb.iat_r&&nb.iat_r+nb.table_bytes!=kb.iat_r)||
            ed.rva[12]!=start||ed.size[12]!=kb.table_bytes+nb.table_bytes)return 0;
    }
    all=kb;
    for(unsigned i=0;i<nb.count;i++){
        all.iat[all.count]=nb.iat[i];all.target[all.count++]=nb.target[i];
    }
    if(!pe_validate_unwind(exe,&ep,&ed,&all)||!stage_plan_modules(s,exe,a,&ep,kernel32,&kp,ntdll,&np)||
       !pe_apply_fixups(s,fix,fixes)||!pe_apply_fixups(s,kfix,kfixes)||!pe_apply_fixups(s,nfix,nfixes))return 0;
    const uint8_t *alias[2*PE_MAX_IMPORTS];uint64_t pte;
    for(unsigned i=0;i<dep.count;i++){
        if(!user_image_lookup(s,dep.iat[i],&pte,&alias[all.count+i])||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|5)){
            (void)user_image_discard(s);return 0;
        }
    }
    for(unsigned i=0;i<all.count;i++){
        if(!user_image_lookup(s,all.iat[i],&pte,&alias[i])||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|5)){
            (void)user_image_discard(s);return 0;
        }
    }
    for(unsigned j=0;j<all.count;j++)for(unsigned i=0;i<8;i++)
        ((uint8_t *)alias[j])[i]=(uint8_t)(all.target[j]>>(8*i));
    for(unsigned j=0;j<dep.count;j++)for(unsigned i=0;i<8;i++)
        ((uint8_t *)alias[all.count+j])[i]=(uint8_t)(dep.target[j]>>(8*i));
    s->win_dependency=dep.count!=0;
    if(tls.dir){
        s->win_tls_template=USER_IMAGE_BASE+tls.template;s->win_tls_index=USER_IMAGE_BASE+tls.index;
        s->win_tls_callback=USER_IMAGE_BASE+tls.callback;s->win_tls_bytes=tls.bytes;s->win_tls_zero=tls.zero;
    }
    for(unsigned i=0;i<USER_IMAGE_WIN_EXPORTS;i++)s->win_exports[i]=kb.exports[i];
    for(unsigned i=0;i<USER_IMAGE_NT_EXPORTS;i++){
        s->win_nt_exports[i]=nb.exports[i];s->win_nt_ordinal_exports[i]=nb.ordinal_targets[i];
    }
    s->win_nt_dll_entry=np.entry==USER_IMAGE_WIN_DLL2?0:np.entry;
    s->win_ordinal_base=kb.ordinal_base;s->win_nt_ordinal=nb.ordinal_base;
    for(unsigned i=0;i<USER_IMAGE_WIN_EXPORTS;i++)s->win_ordinal_exports[i]=kb.ordinal_targets[i];
    /* Still dormant until the matching three-module PEB is initialized. */
    s->winapi=1;s->win_multi=1;return 1;
}
/* Driver format admission is deliberately dormant, with no kernel mappings,
 * no device or IRQ access, and no route to native/user task activation. */
int user_image_stage_ntdriver_pair(struct user_image *s,const uint8_t *exe,size_t en,
        const uint8_t *dll,size_t dn,const struct user_allocator *a){
    static const char *const symbols[]={"RtlInitUnicodeString","IoCreateDevice","IoDeleteDevice","IofCompleteRequest","ExAllocatePool2","ExFreePoolWithTag","IoCreateSymbolicLink","IoDeleteSymbolicLink"};
    if(!stage_pe_named_pair(s,exe,en,dll,dn,a,"ntoskrnl.exe",symbols,8,1,1))return 0;
    if(!map_page(s,USER_IMAGE_DRIVER_POOL,PF_R|PF_W,0,0)){(void)user_image_discard(s);return 0;}
    s->driver_probe=1;return 1;
}
uint64_t user_image_win_export(const struct user_image *s,const char *name){
    if(!s||!s->ready||!s->win_environment||!name)return 0;
    for(unsigned i=0;i<USER_IMAGE_WIN_EXPORTS;i++){
        unsigned j=0;
        while(name[j]&&name[j]==win_symbols[i][j])j++;
        if(!name[j]&&!win_symbols[i][j])return s->win_exports[i];
    }
    return 0;
}
uint64_t user_image_win_nt_export(const struct user_image *s,const char *name){
    static const char *const symbols[]={"RtlInitUnicodeString","RtlMoveMemory"};
    if(!s||!s->ready||!s->win_environment||!s->win_multi||!name)return 0;
    for(unsigned n=0;n<USER_IMAGE_NT_EXPORTS;n++){
        unsigned i=0;while(name[i]&&name[i]==symbols[n][i])i++;
        if(!name[i]&&!symbols[n][i])return s->win_nt_exports[n];
    }
    return 0;
}
/* The ordinal is resolved from validated kernel-owned export metadata.
 * Older single-module fixtures deliberately keep their named-only profile. */
uint64_t user_image_win_ordinal(const struct user_image *s,uint64_t module,uint64_t ordinal){
    if(!s||!s->ready||!s->win_environment||!s->win_multi||!ordinal||ordinal>65535)return 0;
    if(module==USER_IMAGE_WIN_DLL2)return ordinal>=s->win_nt_ordinal&&ordinal-s->win_nt_ordinal<USER_IMAGE_NT_EXPORTS?
        s->win_nt_ordinal_exports[ordinal-s->win_nt_ordinal]:0;
    if(module==USER_IMAGE_WIN_DLL&&ordinal>=s->win_ordinal_base&&
       ordinal-s->win_ordinal_base<USER_IMAGE_WIN_EXPORTS)
        return s->win_ordinal_exports[ordinal-s->win_ordinal_base];
    return 0;
}
/* Windows x64 TEB/PEB prefixes only, not complete Windows structures.
 * Reuse the two reserved RW/NX pages exclusively in a private Win32 image.
 * No native shared-thread FS/TLS session may use this image concurrently. */
static void put64(uint8_t *b,uint64_t v){
    for(unsigned i=0;i<8;i++)b[i]=(uint8_t)(v>>(8*i));
}
/* Bounded ASCII fixture metadata encoded as Windows UTF-16LE strings.
 * All pointers refer to the same private PEB page, never kernel aliases. */
static unsigned win_string_len(const char *s){
    if(!s)return 0;
    for(unsigned i=0;i<128;i++){
        unsigned c=(unsigned char)s[i];
        if(!c)return i;
        if(c<32||c>126)return 0;
    }
    return 0;
}
static void win_unicode(uint8_t *page,uint64_t base,unsigned descriptor,unsigned buffer,const char *s,unsigned n){
    uint8_t *d=page+descriptor;
    unsigned len=n*2,max=len+2;
    d[0]=(uint8_t)len;d[1]=(uint8_t)(len>>8);
    d[2]=(uint8_t)max;d[3]=(uint8_t)(max>>8);
    put64(d+8,base+buffer);
    for(unsigned i=0;i<n;i++)page[buffer+2*i]=(uint8_t)s[i];
}
static void win_list_link(uint8_t *page,uint64_t base,unsigned entry,unsigned next,unsigned prev){
    put64(page+entry,base+next);
    put64(page+entry+8,base+prev);
}
/* Synthetic DRIVER_OBJECT and UNICODE_STRING only, in the private
 * fixture page. No kernel pointers or device capabilities are exposed. */
int user_image_driver_environment(struct user_image *s){
    if(!s||!s->ready||!s->driver_probe||s->driver_environment||s->winapi)return 0;
    uint64_t pte;const uint8_t *page,*header;
    if(!user_image_lookup(s,USER_IMAGE_DRIVER_OBJECT,&pte,&page)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
       !user_image_lookup(s,USER_IMAGE_BASE,&pte,&header)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|5))return 0;
    unsigned pe=(unsigned)le(header+60,4);
    if(pe>USER_IMAGE_PAGE-24-64)return 0;
    unsigned image_size=(unsigned)le(header+pe+24+56,4);
    if(!image_size||image_size>USER_IMAGE_WIN_DLL-USER_IMAGE_BASE)return 0;
    for(unsigned i=0;i<USER_IMAGE_PAGE;i++)if(page[i])return 0;
    uint8_t *b=(uint8_t *)page;
    b[0]=4; /* IO_TYPE_DRIVER */
    b[2]=0x50;b[3]=1; /* x64 DRIVER_OBJECT size 0x150 */
    put64(b+0x18,USER_IMAGE_BASE);
    for(unsigned i=0;i<4;i++)b[0x20+i]=(uint8_t)(image_size>>(8*i));
    put64(b+0x58,s->entry);
    static const char name[]="\\Driver\\NinjaProbe";
    static const char registry[]="\\Registry\\Machine\\System\\NinjaProbe";
    unsigned n=sizeof(name)-1,r=sizeof(registry)-1;
    b[0x38]=2*n;b[0x3a]=2*(n+1);put64(b+0x40,USER_IMAGE_DRIVER_OBJECT+0x300);
    b[0x200]=2*r;b[0x202]=2*(r+1);put64(b+0x208,USER_IMAGE_DRIVER_OBJECT+0x400);
    for(unsigned i=0;i<n;i++)b[0x300+2*i]=(uint8_t)name[i];
    for(unsigned i=0;i<r;i++)b[0x400+2*i]=(uint8_t)registry[i];
    s->driver_environment=1;return 1;
}
int user_image_win_environment(struct user_image *s,uint64_t pid,uint64_t tid,
                               const char *path,const char *command_line){
    if(!s||!s->ready||!s->winapi||s->win_environment||!pid||!tid||
       pid>UINT32_MAX||tid>UINT32_MAX||s->stack_top!=USER_IMAGE_LIMIT)return 0;
    unsigned path_len=win_string_len(path),cmd_len=win_string_len(command_line);
    static const char dll_path[]="C:\\Ninja\\kernel32.dll";
    static const char nt_path[]="C:\\Ninja\\ntdll.dll";
    if(!path_len||!cmd_len)return 0;
    uint64_t pte,peb_base=s->win_multi?USER_IMAGE_WIN_PEB_DUAL:USER_IMAGE_WIN_PEB;
    const uint8_t *teb,*peb,*module,*teb2=0;
    if(!user_image_lookup(s,USER_IMAGE_BASE,&pte,&module)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|5)||le(module,2)!=0x5a4d||
       !user_image_lookup(s,PE_DLL_BASE,&pte,&module)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|5)||le(module,2)!=0x5a4d)return 0;
    if(s->win_multi&&(!user_image_lookup(s,USER_IMAGE_WIN_DLL2,&pte,&module)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|5)||le(module,2)!=0x5a4d))return 0;
    if(!user_image_lookup(s,USER_IMAGE_WIN_TEB,&pte,&teb)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
       !user_image_lookup(s,peb_base,&pte,&peb)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||teb==peb)return 0;
    if(s->win_multi&&(!user_image_lookup(s,USER_IMAGE_WIN_TEB+USER_IMAGE_PAGE,&pte,&teb2)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||teb2==teb||teb2==peb))return 0;
    for(unsigned i=0;i<USER_IMAGE_PAGE;i++)if(teb[i]||peb[i]||(teb2&&teb2[i]))return 0;
    const uint8_t *tls_index=0,*tls_template=0;
    if(s->win_tls_bytes){
        if(!s->win_multi||s->win_tls_bytes>USER_IMAGE_WIN_TLS_MAX||
           s->win_tls_zero>USER_IMAGE_WIN_TLS_MAX-s->win_tls_bytes||
           (s->win_tls_template&4095)+s->win_tls_bytes>USER_IMAGE_PAGE||
           !user_image_lookup(s,s->win_tls_template,&pte,&tls_template)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
           !user_image_lookup(s,s->win_tls_index,&pte,&tls_index)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    }
    if(tls_index){
        put64((uint8_t *)teb+0x58,USER_IMAGE_WIN_TLS_VECTOR);
        put64((uint8_t *)teb+0x100,USER_IMAGE_WIN_TLS_BLOCK);
        for(unsigned i=0;i<s->win_tls_bytes;i++)((uint8_t *)teb)[0x200+i]=tls_template[i];
        for(unsigned i=0;i<4;i++)((uint8_t *)tls_index)[i]=0;
    }
    put64((uint8_t *)teb+0x08,s->stack_top);
    put64((uint8_t *)teb+0x10,s->stack_top-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE);
    put64((uint8_t *)teb+0x30,USER_IMAGE_WIN_TEB);
    put64((uint8_t *)teb+0x40,pid);
    put64((uint8_t *)teb+0x48,tid);
    put64((uint8_t *)teb+0x60,peb_base);
    uint8_t *page=(uint8_t *)peb;
    /* PEB +0x18 Ldr, +0x20 ProcessParameters. Documented InMemoryOrder
     * links are embedded at +0x10 in each LDR entry. No dynamic loads. */
    put64(page+0x10,USER_IMAGE_BASE);
    put64(page+0x18,peb_base+0x100);
    put64(page+0x20,peb_base+0x400);
    if(s->win_multi)put64(page+0x30,USER_IMAGE_WIN_HEAP_HANDLE);
    page[0x100]=0x58;page[0x104]=1;
    win_list_link(page,peb_base,0x120,0x210,s->win_multi?0xa10:0x310);
    win_list_link(page,peb_base,0x210,0x310,0x120);
    win_list_link(page,peb_base,0x310,s->win_multi?0xa10:0x120,0x210);
    if(s->win_multi){
        win_list_link(page,peb_base,0xa10,0x120,0x310);
        put64(page+0xa30,USER_IMAGE_WIN_DLL2);
        win_unicode(page,peb_base,0xa48,0xb00,nt_path,sizeof(nt_path)-1);
    }
    put64(page+0x230,USER_IMAGE_BASE);
    put64(page+0x330,PE_DLL_BASE);
    win_unicode(page,peb_base,0x248,0x600,path,path_len);
    win_unicode(page,peb_base,0x348,0x700,dll_path,sizeof(dll_path)-1);
    /* Minimal process parameter prefix: the two public UNICODE_STRING fields. */
    win_unicode(page,peb_base,0x460,0x800,path,path_len);
    win_unicode(page,peb_base,0x470,0x900,command_line,cmd_len);
    for(unsigned i=0;i<=path_len;i++)s->win_image_path[i]=path[i];
    s->win_environment=1;return 1;
}
/* A second private stack and two-page TEB are reserved only for
 * the reviewed dual image. Reuse is scrubbed through kernel aliases. */
int user_image_win_thread_clear(struct user_image *s){
    const uint8_t *pages[USER_IMAGE_STACK_PAGES+2];uint64_t pte;
    if(!s||!s->ready||!s->win_multi||!s->win_environment)return 0;
    for(unsigned i=0;i<USER_IMAGE_STACK_PAGES+2;i++){
        uint64_t va=i<USER_IMAGE_STACK_PAGES?USER_IMAGE_STACK2_TOP-(i+1)*USER_IMAGE_PAGE:
            USER_IMAGE_WIN_TEB_WORKER+(i-USER_IMAGE_STACK_PAGES)*USER_IMAGE_PAGE;
        if(!user_image_lookup(s,va,&pte,&pages[i])||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    }
    for(unsigned i=0;i<USER_IMAGE_STACK_PAGES+2;i++)clear((uint8_t *)pages[i]);
    return 1;
}
int user_image_win_thread_environment(struct user_image *s,uint64_t pid,uint64_t tid){
    const uint8_t *teb,*template=0;uint64_t pte;
    if(!pid||pid>UINT32_MAX||!tid||tid>UINT32_MAX||!s||!s->win_environment||!s->win_multi||
       !user_image_lookup(s,USER_IMAGE_WIN_TEB_WORKER,&pte,&teb)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    if(s->win_tls_bytes&&(!user_image_lookup(s,s->win_tls_template,&pte,&template)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)))return 0;
    if(!user_image_win_thread_clear(s))return 0;
    uint8_t *b=(uint8_t *)teb;uint64_t base=USER_IMAGE_WIN_TEB_WORKER;
    put64(b+0x08,USER_IMAGE_STACK2_TOP);put64(b+0x10,USER_IMAGE_STACK2_TOP-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE);
    put64(b+0x30,base);put64(b+0x40,pid);put64(b+0x48,tid);put64(b+0x60,USER_IMAGE_WIN_PEB_DUAL);
    if(template){
        put64(b+0x58,base+0x100);put64(b+0x100,base+0x200);
        for(unsigned i=0;i<s->win_tls_bytes;i++)b[0x200+i]=template[i];
    }
    return 1;
}
int user_image_lookup(const struct user_image *s,uint64_t va,uint64_t *pte,const uint8_t **bytes){
    if(!s||!s->ready||va<USER_IMAGE_BASE||va>=USER_IMAGE_LIMIT||!pte||!bytes)return 0;
    const struct user_frame *table=owned(s,s->root);
    for(unsigned shift=39;shift>=21;shift-=9){
        if(!table)return 0;
        uint64_t e=((uint64_t *)table->bytes)[(va>>shift)&511];
        /* CPU may have set Accessed during a reviewed activation. */
        if((e&~(PAGE_MASK|UINT64_C(0x20)))!=7)return 0;
        table=owned(s,e&PAGE_MASK);
    }
    if(!table)return 0;
    uint64_t e=((uint64_t *)table->bytes)[(va>>12)&511];
    if((e&5)!=5||!(table=owned(s,e&PAGE_MASK)))return 0;
    *pte=e;*bytes=table->bytes+(va&(USER_IMAGE_PAGE-1));return 1;
}


/* On release failure, keep ownership for final discard; refuse further heap
 * operations rather than reusing potentially inconsistent allocator state. */
static int drop_frame(struct user_image *s,uint64_t pa){
    for(unsigned i=1;i<s->count;i++)if(s->frames[i].phys==pa){
        struct user_frame f=s->frames[i];clear(f.bytes);
        if(!s->allocator.release(s->allocator.ctx,f)){s->heap_failed=1;return 0;}
        s->frames[i]=s->frames[--s->count];s->frames[s->count]=(struct user_frame){0,0};return 1;
    }
    s->heap_failed=1;return 0;
}
/* All heap page-table leaves are reserved during staging. Neither task
 * switching nor mapping changes may occur concurrently with these operations.
 * Keep scratch space constant instead of putting page-sized run arrays on
 * the 16 KiB interrupt/syscall stack. */
_Static_assert(USER_IMAGE_HEAP_PAGES<USER_IMAGE_HEAP_CONT,"heap run length");
static int64_t heap_alloc_aligned(struct user_image *s,uint64_t pages,unsigned align){
    if(!s||!s->ready||!pages||pages>USER_IMAGE_HEAP_PAGES)return -NINJA_EINVAL;
    if(s->heap_failed)return -NINJA_EIO;
    unsigned n=(unsigned)pages,run=0,start=0;
    for(unsigned i=0;i<USER_IMAGE_HEAP_PAGES;i++){
        if(s->heap_runs[i])run=0;
        else if(run||!(i%align)){if(++run==n){start=i+1-n;break;}}
    }
    if(run!=n)return -NINJA_ENOMEM;
    if(n>USER_IMAGE_MAX_FRAMES-s->count)return -NINJA_ENOMEM;
    uint64_t va=USER_IMAGE_HEAP_BASE+(uint64_t)start*USER_IMAGE_PAGE;
    for(unsigned i=0;i<n;i++){
        uint64_t *leaf=page_leaf(s,va+(uint64_t)i*USER_IMAGE_PAGE,0);
        if(!leaf||*leaf)return -NINJA_EIO;
    }
    /* new_frame only appends to the owned frame table. No user mapping
     * becomes present before every physical allocation succeeds. */
    const unsigned first=s->count;
    unsigned i=0;
    for(;i<n;i++)if(!new_frame(s))break;
    if(i!=n){
        while(i){--i;drop_frame(s,s->frames[first+i].phys);}
        return s->heap_failed?-NINJA_EIO:-NINJA_ENOMEM;
    }
    for(i=0;i<n;i++){
        uint64_t addr=va+(uint64_t)i*USER_IMAGE_PAGE;
        uint64_t *leaf=page_leaf(s,addr,0); /* prevalidated, stable */
        *leaf=s->frames[first+i].phys|USER_IMAGE_PTE_PRESENT|
            USER_IMAGE_PTE_USER|USER_IMAGE_PTE_WRITE|USER_IMAGE_PTE_NX;
        s->heap_runs[start+i]=i?USER_IMAGE_HEAP_CONT:(uint16_t)n;
        if(s->invalidate)s->invalidate(addr);
    }
    return (int64_t)va;
}
int64_t user_image_heap_alloc(struct user_image *s,uint64_t pages){
    return heap_alloc_aligned(s,pages,1);
}
/* Initial Windows reserve+commit uses 64 KiB allocation-granularity bases,
 * but commits only the requested number of 4 KiB pages. */
int64_t user_image_win_alloc(struct user_image *s,uint64_t bytes){
    if(!s||!s->win_environment||!bytes||bytes>USER_IMAGE_HEAP_PAGES*USER_IMAGE_PAGE)return -NINJA_EINVAL;
    return heap_alloc_aligned(s,(bytes+USER_IMAGE_PAGE-1)/USER_IMAGE_PAGE,16);
}
int64_t user_image_win_free(struct user_image *s,uint64_t va){
    if(!s||!s->win_environment||va<USER_IMAGE_HEAP_BASE||va>=USER_IMAGE_HEAP_END||
       va%65536)return -NINJA_EINVAL;
    for(unsigned i=0;i<USER_IMAGE_WIN_HEAP_BLOCKS;i++)if(s->win_heap[i].address==va)return -NINJA_EINVAL;
    unsigned n=s->heap_runs[(va-USER_IMAGE_HEAP_BASE)/USER_IMAGE_PAGE];
    return user_image_heap_free(s,va,n);
}
int64_t user_image_heap_free(struct user_image *s,uint64_t va,uint64_t pages){
    if(!s||!s->ready||va<USER_IMAGE_HEAP_BASE||va>=USER_IMAGE_HEAP_END||
       va%USER_IMAGE_PAGE||!pages||pages>USER_IMAGE_HEAP_PAGES)return -NINJA_EINVAL;
    if(s->heap_failed)return -NINJA_EIO;
    unsigned start=(unsigned)((va-USER_IMAGE_HEAP_BASE)/USER_IMAGE_PAGE),n=(unsigned)pages;
    if(start+n>USER_IMAGE_HEAP_PAGES||s->heap_runs[start]!=n)return -NINJA_EINVAL;
    for(unsigned i=0;i<n;i++){
        uint64_t *leaf=page_leaf(s,va+(uint64_t)i*USER_IMAGE_PAGE,0);
        if(!leaf||(*leaf&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
           !owned(s,*leaf&PAGE_MASK)||(i&&s->heap_runs[start+i]!=USER_IMAGE_HEAP_CONT))
            return -NINJA_EIO;
    }
    /* First revoke ALL mappings and invalidate their translations. Preserve
     * the physical address in the non-present PTE until the release pass,
     * avoiding a large temporary array. No user code runs during this pass. */
    for(unsigned i=0;i<n;i++){
        uint64_t addr=va+(uint64_t)i*USER_IMAGE_PAGE;
        uint64_t *leaf=page_leaf(s,addr,0);
        *leaf&=~USER_IMAGE_PTE_PRESENT;
        s->heap_runs[start+i]=0;
        if(s->invalidate)s->invalidate(addr);
    }
    for(unsigned i=0;i<n;i++){
        uint64_t *leaf=page_leaf(s,va+(uint64_t)i*USER_IMAGE_PAGE,0);
        uint64_t pa=*leaf&PAGE_MASK;
        *leaf=0;
        drop_frame(s,pa);
    }
    return s->heap_failed?-NINJA_EIO:0;
}


/* Bounded process heap records are independent of VirtualAlloc runs.
 * No allocation header, flag or size is trusted from writable user RAM.
 * Page-granular backing is intentionally conservative for the first CRT path. */
static uint64_t win_heap_pages(uint64_t size){return size?(size+USER_IMAGE_PAGE-1)/USER_IMAGE_PAGE:1;}
static int win_heap_range(struct user_image *s,uint64_t va,uint64_t n){
    while(n){
        uint64_t pte;const uint8_t *alias;
        if(!user_image_lookup(s,va,&pte,&alias)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
        uint64_t step=USER_IMAGE_PAGE-(va%USER_IMAGE_PAGE);if(step>n)step=n;
        va+=step;n-=step;
    }
    return 1;
}
static int win_heap_transfer(struct user_image *s,uint64_t dst,uint64_t src,uint64_t n){
    if(!win_heap_range(s,dst,n)||(src&&!win_heap_range(s,src,n)))return 0;
    while(n){
        const uint8_t *out,*in=0;uint64_t pte;
        if(!user_image_lookup(s,dst,&pte,&out)||(src&&!user_image_lookup(s,src,&pte,&in)))return 0;
        uint64_t step=USER_IMAGE_PAGE-dst%USER_IMAGE_PAGE;
        if(src&&step>USER_IMAGE_PAGE-src%USER_IMAGE_PAGE)step=USER_IMAGE_PAGE-src%USER_IMAGE_PAGE;
        if(step>n)step=n;
        for(uint64_t i=0;i<step;i++)((uint8_t *)out)[i]=in?in[i]:0;
        dst+=step;if(src)src+=step;n-=step;
    }
    return 1;
}
uint64_t user_image_process_heap_call(struct user_image *s,uint64_t nr,uint64_t handle,uint64_t flags,uint64_t value,uint64_t size){
    const uint64_t fail=nr==NINJA_SYS_WIN_HEAP_SIZE?UINT64_MAX:0;
    if(!s||!s->ready||!s->win_environment||!s->win_multi||s->heap_failed||handle!=USER_IMAGE_WIN_HEAP_HANDLE)return fail;
    if(nr==NINJA_SYS_WIN_HEAP_ALLOC){
        if(flags&~UINT64_C(8)||value>USER_IMAGE_HEAP_PAGES*USER_IMAGE_PAGE)return 0;
        unsigned i=0;while(i<USER_IMAGE_WIN_HEAP_BLOCKS&&s->win_heap[i].address)i++;
        if(i==USER_IMAGE_WIN_HEAP_BLOCKS)return 0;
        int64_t p=heap_alloc_aligned(s,win_heap_pages(value),1);
        if(p<=0)return 0;
        s->win_heap[i]=(struct user_win_heap_block){(uint64_t)p,value};
        return (uint64_t)p;
    }
    unsigned i=0;while(i<USER_IMAGE_WIN_HEAP_BLOCKS&&s->win_heap[i].address!=value)i++;
    if(!value||i==USER_IMAGE_WIN_HEAP_BLOCKS)return fail;
    struct user_win_heap_block *record=&s->win_heap[i];
    if(value<USER_IMAGE_HEAP_BASE||value>=USER_IMAGE_HEAP_END||value%USER_IMAGE_PAGE)return fail;
    unsigned start=(unsigned)((value-USER_IMAGE_HEAP_BASE)/USER_IMAGE_PAGE),pages=s->heap_runs[start];
    if(!pages||pages==USER_IMAGE_HEAP_CONT||record->size>(uint64_t)pages*USER_IMAGE_PAGE)return fail;
    if(nr==NINJA_SYS_WIN_HEAP_SIZE)return flags?fail:record->size;
    if(nr==NINJA_SYS_WIN_HEAP_FREE){
        if(flags)return 0;
        if(user_image_heap_free(s,value,pages))return 0;
        *record=(struct user_win_heap_block){0};return 1;
    }
    if(nr!=NINJA_SYS_WIN_HEAP_REALLOC||flags&~UINT64_C(0x18)||size>USER_IMAGE_HEAP_PAGES*USER_IMAGE_PAGE)return 0;
    uint64_t old_size=record->size;
    if(size<=(uint64_t)pages*USER_IMAGE_PAGE){
        if((flags&8)&&size>old_size&&!win_heap_transfer(s,value+old_size,0,size-old_size))return 0;
        record->size=size;return value;
    }
    if(flags&0x10)return 0; /* HEAP_REALLOC_IN_PLACE_ONLY */
    uint64_t new_pages=win_heap_pages(size);
    int64_t moved=heap_alloc_aligned(s,new_pages,1);
    if(moved<=0)return 0;
    if(!win_heap_transfer(s,(uint64_t)moved,value,old_size)){
        (void)user_image_heap_free(s,(uint64_t)moved,new_pages);return 0;
    }
    if(user_image_heap_free(s,value,pages)){
        (void)user_image_heap_free(s,(uint64_t)moved,new_pages);return 0;
    }
    *record=(struct user_win_heap_block){(uint64_t)moved,size};
    return (uint64_t)moved;
}
