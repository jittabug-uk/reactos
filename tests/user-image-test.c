#include "user-image.h"
#include "user-task.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdalign.h>

#define N (USER_IMAGE_HEAP_PAGES + 640u)
struct pool {alignas(4096) uint8_t page[N][4096];unsigned live[N],calls,limit,release_fail;};
static struct pool pool;
static struct user_image image,other;
static unsigned verify_revoked, invalidations;
static void count_invalidation(uint64_t va){
    assert(va==USER_IMAGE_HEAP_BASE+(uint64_t)invalidations*USER_IMAGE_PAGE);
    invalidations++;
}
static int allocate(void *ctx,struct user_frame *out){
    struct pool *p=ctx;if(p->calls++>=p->limit)return 0;
    for(unsigned i=0;i<N;i++)if(!p->live[i]){
        p->live[i]=1;memset(p->page[i],0xa5,4096);
        *out=(struct user_frame){0x100000+(uint64_t)i*4096,p->page[i]};return 1;
    }
    return 0;
}
static int release(void *ctx,struct user_frame f){
    struct pool *p=ctx;unsigned i=(unsigned)((f.phys-0x100000)/4096);
    assert(i<N&&p->live[i]&&f.bytes==p->page[i]);
    for(unsigned j=0;j<4096;j++)assert(!f.bytes[j]);
    if(verify_revoked){
        uint64_t pte;const uint8_t *bytes;
        assert(invalidations==USER_IMAGE_HEAP_PAGES);
        for(unsigned j=0;j<USER_IMAGE_HEAP_PAGES;j++)
            assert(!user_image_lookup(&image,USER_IMAGE_HEAP_BASE+(uint64_t)j*4096,&pte,&bytes));
        verify_revoked=0;
    }
    if(p->release_fail){p->release_fail=0;return 0;}
    p->live[i]=0;return 1;
}
static const struct user_allocator a={&pool,allocate,release};
static void reset(unsigned limit){
    for(unsigned i=0;i<N;i++)assert(!pool.live[i]);
    memset(&pool,0,sizeof(pool));pool.limit=limit;
    assert(!image.count&&!image.ready);
}
static uint64_t rd(const uint8_t *p,unsigned n){
    uint64_t x=0;for(unsigned i=0;i<n;i++)x|=(uint64_t)p[i]<<(8*i);return x;
}
static void wr(uint8_t *p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(v>>(8*i));}
static const uint8_t *lookup(uint64_t va,uint64_t rights){
    uint64_t pte=0;const uint8_t *b=0;
    assert(user_image_lookup(&image,va,&pte,&b));
    assert((pte&(USER_IMAGE_PTE_NX|7))==rights);return b;
}
static void refused(uint8_t *f,size_t n){
    reset(N);assert(!user_image_stage(&image,f,n,&a));
    assert(!pool.calls&&!image.count&&!image.root);
}
static int test_windows_pe(uint8_t *f,uint8_t *bad,size_t n){
    const uint64_t base=USER_IMAGE_BASE;
    reset(N);assert(user_image_stage_pe(&image,f,n,&a));
    unsigned frames=image.count;
    assert(!user_image_win_environment(&image,1,1,"x","x"));
    assert(image.entry==base+4096&&image.stack_top==USER_IMAGE_LIMIT);
    assert(lookup(base,USER_IMAGE_PTE_NX|5)[0]=='M');
    const uint8_t *code=lookup(image.entry,5);
    assert(code[0]==0x48&&code[1]==0x83&&code[2]==0xec&&code[3]==40);
    assert(!memcmp(lookup(base+8192,USER_IMAGE_PTE_NX|5),"NINJA-PE",8));
    assert(rd(lookup(base+12288,USER_IMAGE_PTE_NX|7),8)==UINT64_C(0x1122334455667788));
    for(unsigned p=4;p<6;p++)for(unsigned i=0;i<4096;i++)
        assert(!lookup(base+p*4096,USER_IMAGE_PTE_NX|7)[i]);
    uint64_t flags;const uint8_t *bytes;
    assert(!user_image_lookup(&image,base+6*4096,&flags,&bytes));
    assert(!user_image_lookup(&image,USER_IMAGE_LIMIT-5*4096,&flags,&bytes));
    assert(user_image_discard(&image));
    for(unsigned i=0;i<frames;i++){
        reset(i);assert(!user_image_stage_pe(&image,f,n,&a));
        assert(!image.count&&!image.root&&!image.ready);
    }
    const size_t pe=(size_t)rd(f+60,4),opt=pe+24,sh=opt+(size_t)rd(f+pe+20,2);
#define BADPE(off,val,w) do {memcpy(bad,f,n);wr(bad+(off),(val),(w));reset(N); \
    assert(!user_image_stage_pe(&image,bad,n,&a));assert(!pool.calls&&!image.count);}while(0)
    BADPE(0,0,2);BADPE(60,UINT32_MAX,4);BADPE(pe+4,0x14c,2);
    BADPE(pe+6,0xffff,2);BADPE(pe+20,0,2);BADPE(pe+22,0x2002,2);
    BADPE(opt,0x10b,2);BADPE(opt+24,0x400000,8);BADPE(opt+16,8192,4);
    BADPE(opt+16,4096+100,4);BADPE(opt+32,512,4);BADPE(opt+36,513,4);
    BADPE(opt+56,UINT32_MAX,4);BADPE(opt+60,0,4);BADPE(opt+70,0,2);
    BADPE(opt+112+8,4096,4);BADPE(opt+112+5*8,4096,4);BADPE(opt+112+9*8,4096,4);
    BADPE(sh+12,0,4);BADPE(sh+8,UINT32_MAX,4);BADPE(sh+20,UINT32_MAX,4);
    BADPE(sh+36,0xe0000020,4);BADPE(sh+40+12,4096,4);
    BADPE(sh+40+20,rd(f+sh+20,4),4);
#undef BADPE
    reset(N);assert(!user_image_stage_pe(&image,f,63,&a)&&!pool.calls);
    reset(N);assert(!user_image_stage(&image,f,n,&a)&&!pool.calls);
    puts("PASS: genuine AMD64 Windows PE32+ fixed-base image staged; RX/R/NX/RW, BSS, guard, malformed images and rollback");
    return 0;
}
static size_t file_rva(const uint8_t *f,uint64_t rva){
    size_t pe=(size_t)rd(f+60,4),sh=pe+24+(size_t)rd(f+pe+20,2);
    for(unsigned i=0;i<rd(f+pe+6,2);i++,sh+=40){
        uint64_t start=rd(f+sh+12,4),raw=rd(f+sh+16,4);
        if(rva>=start&&rva-start<raw)return (size_t)(rd(f+sh+20,4)+rva-start);
    }
    assert(0);return 0;
}
static int test_windows_reloc(uint8_t *f,uint8_t *bad,size_t n){
    const uint64_t base=USER_IMAGE_BASE;
    size_t pe=(size_t)rd(f+60,4),opt=pe+24;
    size_t tab=file_rva(f,rd(f+opt+112+5*8,4)),code=file_rva(f,4096);
    reset(N);assert(user_image_stage_pe_reloc(&image,f,n,&a));
    unsigned frames=image.count;
    assert(image.entry==base+4096);
    assert(rd(lookup(image.entry,5)+2,8)==base+8192);
    assert(rd(lookup(base+8192,USER_IMAGE_PTE_NX|7),4)==110);
    assert(rd(f+code+2,8)==UINT64_C(0x140002000));
    assert(user_image_discard(&image));
    for(unsigned i=0;i<frames;i++){
        reset(i);assert(!user_image_stage_pe_reloc(&image,f,n,&a));
        assert(!image.count&&!image.ready&&!image.root);
    }
#define BADRELOC(off,val,w) do {memcpy(bad,f,n);wr(bad+(off),(val),(w));reset(N); \
    assert(!user_image_stage_pe_reloc(&image,bad,n,&a));assert(!pool.calls&&!image.count);}while(0)
    BADRELOC(opt+24,0,8);BADRELOC(opt+24,UINT64_MAX,8);
    BADRELOC(opt+112+5*8,0,4);BADRELOC(tab,1,4);
    BADRELOC(tab+4,0,4);BADRELOC(tab+4,16,4);
    BADRELOC(tab+8,0x3002,2);BADRELOC(tab+8,0xafff,2);
    BADRELOC(tab+10,0xa002,2);BADRELOC(tab+8,0xa010,2);
    BADRELOC(code+2,0,8);BADRELOC(code+2,UINT64_MAX,8);
#undef BADRELOC
    reset(N);assert(!user_image_stage_pe(&image,f,n,&a)&&!pool.calls);
    puts("PASS: PE32+ DIR64 relocation, preserved RX/RW/NX, malformed fixups and rollback");
    return 0;
}
static uint64_t fixture_export(const uint8_t *dll,size_t exp,const char *name){
    size_t eat=file_rva(dll,rd(dll+exp+28,4)),names=file_rva(dll,rd(dll+exp+32,4));
    size_t ord=file_rva(dll,rd(dll+exp+36,4));
    for(unsigned i=0;i<rd(dll+exp+24,4);i++)
        if(!strcmp((const char *)dll+file_rva(dll,rd(dll+names+4*i,4)),name))
            return rd(dll+eat+4*rd(dll+ord+2*i,2),4);
    assert(0);return 0;
}
static int test_windows_pair(uint8_t *f,uint8_t *bad,size_t n,const char *dllpath,int api){
    int (*stage)(struct user_image *,const uint8_t *,size_t,const uint8_t *,size_t,const struct user_allocator *)=
        api?user_image_stage_winapi_pair:user_image_stage_pe_pair;
    int (*wrong)(struct user_image *,const uint8_t *,size_t,const uint8_t *,size_t,const struct user_allocator *)=
        api?user_image_stage_pe_pair:user_image_stage_winapi_pair;
    FILE *in=fopen(dllpath,"rb");assert(in);
    assert(!fseek(in,0,SEEK_END));long len=ftell(in);assert(len>0&&len<1000000);
    rewind(in);size_t dn=(size_t)len;uint8_t *dll=malloc(dn),*dbad=malloc(dn);assert(dll&&dbad);
    assert(fread(dll,1,dn,in)==dn);fclose(in);
    size_t eo=(size_t)rd(f+60,4)+24,doff=(size_t)rd(dll+60,4)+24;
    uint64_t ir=rd(f+eo+112+8,4);
    size_t desc=file_rva(f,ir);
    uint64_t iat=rd(f+desc+16,4),original=rd(f+desc,4);
    size_t ilt=file_rva(f,original?original:iat);
    size_t exp=file_rva(dll,rd(dll+doff+112,4)),eat=file_rva(dll,rd(dll+exp+28,4));
    uint64_t fn=fixture_export(dll,exp,api?"GetCurrentProcessId":"NinjaProbeAdd"),module=USER_IMAGE_BASE+0x80000;
    unsigned imports=0;while(imports<=14&&rd(f+ilt+8*imports,8))imports++;
    assert(imports==(api==2?14u:api==3?4u:1u));
    reset(N);assert(!user_image_stage_pe(&image,f,n,&a)&&!pool.calls);
    reset(N);assert(!wrong(&image,f,n,dll,dn,&a)&&!pool.calls);
    reset(N);assert(stage(&image,f,n,dll,dn,&a));
    unsigned frames=image.count;
    assert(image.entry==USER_IMAGE_BASE+4096);
    for(unsigned i=0;i<imports;i++){
        const char *name=(const char *)f+file_rva(f,rd(f+ilt+8*i,8)+2);
        assert(rd(lookup(USER_IMAGE_BASE+iat+8*i,USER_IMAGE_PTE_NX|5),8)==module+fixture_export(dll,exp,name));
    }
    uint64_t unwind=rd(f+eo+112+3*8,4);
    if(unwind){
        assert(api==1&&rd(f+eo+116+3*8,4)==12);
        const uint8_t *rt=lookup(USER_IMAGE_BASE+unwind,USER_IMAGE_PTE_NX|5);
        assert(rd(rt,4)==4096&&rd(rt+4,4)>4096);
        const uint8_t *ui=lookup(USER_IMAGE_BASE+rd(rt+8,4),USER_IMAGE_PTE_NX|5);
        assert(rd(ui,4)==0x00010401&&rd(ui+4,2)==0x4204);
    }
    uint64_t preferred=rd(f+eo+24,8),rel=rd(f+eo+112+5*8,4);
    if(rel){
        assert(api==3&&preferred==UINT64_C(0x140000000));
        size_t tab=file_rva(f,rel);
        unsigned fixups=0;uint64_t resolved[6]={0};
        for(size_t at=0;at<rd(f+eo+116+5*8,4);){
            uint64_t page=rd(f+tab+at,4),block=rd(f+tab+at+4,4);
            assert(block>=8);
            for(size_t j=8;j<block;j+=2){
                uint64_t item=rd(f+tab+at+j,2);
                if(!(item>>12))continue;
                assert((item>>12)==10);
                uint64_t rva=page+(item&4095);
                assert(rd(lookup(USER_IMAGE_BASE+rva,5),8)==
                       USER_IMAGE_BASE+rd(f+file_rva(f,rva),8)-preferred);
                assert(fixups<6);resolved[fixups++]=rd(lookup(USER_IMAGE_BASE+rva,5),8);
            }
            at+=block;
        }
        assert(fixups==6);
        /* Check actual writer operands, not only relocation arithmetic. */
        static const uint8_t path_prefix[]={67,0,58,0,92,0,78,0};
        static const char payload[]="ninja-os native resident file";
        assert(!memcmp(lookup(resolved[0],5),path_prefix,sizeof(path_prefix)));
        assert(!memcmp(lookup(resolved[2],5),payload,sizeof(payload)-1));
        assert(resolved[1]==USER_IMAGE_BASE+iat+8);
        assert(resolved[3]==USER_IMAGE_BASE+iat+24);
        assert(resolved[4]==USER_IMAGE_BASE+iat);
        assert(resolved[5]==USER_IMAGE_BASE+iat+16);
    }
    assert(lookup(module,USER_IMAGE_PTE_NX|5)[0]=='M');
    assert(lookup(module+fn,5)[0]==(api?0xb8:0x8d));
    if(api){
        /* Same genuine image, two private roots, two real process IDs.
         * This host test exercises the existing kernel task dispatch;
         * the PE's actual import call still requires the QEMU boot gate. */
        assert(stage(&other,f,n,dll,dn,&a));
        struct user_tasks t;
        assert(user_tasks_init(&t,&image,&other));
        for(unsigned i=0;i<2;i++){
            t.current=i;t.task[i].state=TASK_RUNNING;
            if(api==2){
                struct user_image *im=i?&other:&image;
                uint64_t pte;const uint8_t *teb,*peb;
                assert(!user_image_win_environment(im,0,t.task[i].tid,"x","x"));
                char overlong[129];memset(overlong,'a',128);overlong[128]=0;
                assert(!user_image_win_environment(im,1,1,overlong,"x"));
                assert(!user_image_win_environment(im,1,1,"x",""));
                assert(!user_image_win_environment(im,1,1,"x","\001"));
                assert(!user_image_win_environment(im,t.task[i].pid,UINT64_MAX,"x","x"));
                assert(user_image_win_environment(im,t.task[i].pid,t.task[i].tid,"C:\\Ninja\\windows-lifecycle-probe.exe","windows-lifecycle-probe.exe --self-test"));
                assert(!user_image_win_environment(im,9,9,"x","x"));
                assert(user_image_lookup(im,USER_IMAGE_WIN_TEB,&pte,&teb)&&
                       (pte&(USER_IMAGE_PTE_NX|7))==(USER_IMAGE_PTE_NX|7));
                assert(user_image_lookup(im,USER_IMAGE_WIN_PEB,&pte,&peb)&&
                       (pte&(USER_IMAGE_PTE_NX|7))==(USER_IMAGE_PTE_NX|7));
                assert(rd(teb+8,8)==USER_IMAGE_LIMIT&&
                       rd(teb+16,8)==USER_IMAGE_LIMIT-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE&&
                       rd(teb+0x30,8)==USER_IMAGE_WIN_TEB&&rd(teb+0x40,8)==i+1&&
                       rd(teb+0x48,8)==i+1&&rd(teb+0x60,8)==USER_IMAGE_WIN_PEB&&
                       rd(peb+0x10,8)==USER_IMAGE_BASE&&peb[2]==0);
                const uint64_t pb=USER_IMAGE_WIN_PEB;
                assert(rd(peb+0x18,8)==pb+0x100&&rd(peb+0x20,8)==pb+0x400);
                assert(rd(peb+0x120,8)==pb+0x210&&rd(peb+0x128,8)==pb+0x310);
                assert(rd(peb+0x210,8)==pb+0x310&&rd(peb+0x218,8)==pb+0x120);
                assert(rd(peb+0x310,8)==pb+0x120&&rd(peb+0x318,8)==pb+0x210);
                assert(rd(peb+0x230,8)==USER_IMAGE_BASE&&rd(peb+0x330,8)==module);
                const char *strings[]={"C:\\Ninja\\windows-lifecycle-probe.exe","C:\\Ninja\\kernel32.dll","C:\\Ninja\\windows-lifecycle-probe.exe","windows-lifecycle-probe.exe --self-test"};
                const unsigned descs[]={0x248,0x348,0x460,0x470},bufs[]={0x600,0x700,0x800,0x900};
                for(unsigned j=0;j<4;j++){
                    unsigned len=(unsigned)strlen(strings[j]);
                    assert(rd(peb+descs[j],2)==2*len&&rd(peb+descs[j]+2,2)==2*len+2);
                    assert(rd(peb+descs[j]+8,8)==pb+bufs[j]);
                    for(unsigned k=0;k<=len;k++)assert(rd(peb+bufs[j]+2*k,2)==(unsigned char)strings[j][k]);
                }
                if(i)assert(rd(lookup(USER_IMAGE_WIN_TEB,USER_IMAGE_PTE_NX|7)+0x40,8)==1);
                struct user_tasks forbidden;
                assert(!user_threads_init(&forbidden,im)&&!user_thread_session_init(&forbidden,im));
            }
            struct syscall_frame frame=t.task[i].frame;
            frame.rip=module+fn+7;frame.rax=NINJA_SYS_GETPID;
            assert(!user_tasks_call(&t,&frame)&&frame.rax==i+1);
            if(api==2){
                frame.rip=module+fixture_export(dll,exp,"GetCurrentThreadId")+7;
                frame.rax=NINJA_SYS_GETTID;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==i+1);
                struct user_image *im=i?&other:&image;
                uint64_t pte;const uint8_t *b,*teb;
                assert(user_image_lookup(im,USER_IMAGE_WIN_TEB,&pte,&teb));
                /* Module discovery is checked against kernel-owned export addresses. */
                frame.rax=NINJA_SYS_WIN_MODULE;frame.rcx=0;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==USER_IMAGE_BASE);
                uint64_t scratch=USER_IMAGE_WIN_PEB+0xa00;
                const uint8_t *w;assert(user_image_lookup(im,scratch,&pte,&w)&&(pte&(USER_IMAGE_PTE_NX|7))==(USER_IMAGE_PTE_NX|7));
                const char *name="KERNEL32.DLL";
                for(unsigned j=0;j<=strlen(name);j++){((uint8_t *)w)[2*j]=name[j];((uint8_t *)w)[2*j+1]=0;}
                frame.rax=NINJA_SYS_WIN_MODULE;frame.rcx=scratch;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==module);
                frame.rax=NINJA_SYS_WIN_MODULE;frame.rcx=USER_IMAGE_LIMIT-1;
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==998);
                frame.rax=NINJA_SYS_WIN_PROC;frame.rcx=module;frame.rdx=scratch;
                memcpy((uint8_t *)w,"SetLastError",13);
                assert(!user_tasks_call(&t,&frame)&&frame.rax==module+fixture_export(dll,exp,"SetLastError"));
                /* User-writable PEB module address cannot redirect the resolver. */
                const uint8_t *slot;assert(user_image_lookup(im,USER_IMAGE_WIN_PEB+0x330,&pte,&slot));
                uint8_t *module_slot=(uint8_t *)slot;
                wr(module_slot,USER_IMAGE_HEAP_BASE,8);
                frame.rax=NINJA_SYS_WIN_PROC;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==module+fixture_export(dll,exp,"SetLastError"));
                wr(module_slot,module,8);
                frame.rax=NINJA_SYS_WIN_PROC;frame.rcx=USER_IMAGE_BASE;
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==126);
                frame.rax=NINJA_SYS_WIN_PROC;frame.rcx=module;frame.rdx=1;
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==127);
                frame.rax=NINJA_SYS_WIN_PROC;frame.rdx=scratch;
                memcpy((uint8_t *)w,"setLastError",13);
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==127);
                frame.rax=NINJA_SYS_WIN_PROC;frame.rdx=USER_IMAGE_LIMIT;
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==998);
                frame.rax=NINJA_SYS_WIN_ALLOC;frame.rdi=0;frame.rsi=4097;frame.rdx=0x3000;frame.r10=0x40;
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==87);
                frame.rax=NINJA_SYS_WIN_ALLOC;frame.r10=4;frame.rsi=UINT64_MAX;
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==8);
                frame.rax=NINJA_SYS_WIN_ALLOC;frame.rsi=4097;
                unsigned before=im->count, old_limit=pool.limit;
                pool.limit=pool.calls+1;
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==8&&im->count==before);
                pool.limit=old_limit;
                assert(!user_image_lookup(im,USER_IMAGE_HEAP_BASE,&pte,&b));
                frame.rax=NINJA_SYS_WIN_ALLOC;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==USER_IMAGE_HEAP_BASE);
                assert(user_image_lookup(im,frame.rax,&pte,&b)&&(pte&(USER_IMAGE_PTE_NX|7))==(USER_IMAGE_PTE_NX|7));
                assert(!b[0]);((uint8_t *)b)[0]=0x5a;
                assert(user_image_lookup(im,USER_IMAGE_HEAP_BASE+4096,&pte,&b)&&!b[0]);
                ((uint8_t *)b)[0]=0xa5;
                assert(!user_image_lookup(i?&image:&other,USER_IMAGE_HEAP_BASE,&pte,&b));
                frame.rax=NINJA_SYS_WIN_ALLOC;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==USER_IMAGE_HEAP_BASE+65536);
                frame.rax=NINJA_SYS_WIN_FREE;frame.rdi=USER_IMAGE_HEAP_BASE+4096;frame.rsi=0;frame.rdx=0x8000;
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==487);
                frame.rax=NINJA_SYS_WIN_FREE;frame.rdi=USER_IMAGE_HEAP_BASE;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==1);
                assert(!user_image_lookup(im,USER_IMAGE_HEAP_BASE,&pte,&b));
                frame.rax=NINJA_SYS_WIN_FREE;
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==487);
                frame.rax=NINJA_SYS_WIN_FREE;frame.rdi=USER_IMAGE_HEAP_BASE+65536;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==1);
                frame.rax=NINJA_SYS_WIN_ALLOC;frame.rdi=0;frame.rsi=4097;frame.rdx=0x3000;frame.r10=4;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==USER_IMAGE_HEAP_BASE);
                assert(user_image_lookup(im,frame.rax,&pte,&b)&&b[0]==0);
                assert(user_image_lookup(im,frame.rax+4096,&pte,&b)&&b[0]==0);
                frame.rax=NINJA_SYS_WIN_FREE;frame.rdi=USER_IMAGE_HEAP_BASE;frame.rsi=0;frame.rdx=0x8000;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==1);
                /* Windows file calls receive original x64 register/stack args. */
                const uint8_t *stack;uint64_t sp=USER_IMAGE_LIMIT-512;
                assert(user_image_lookup(im,sp,&pte,&stack));
                uint8_t *mem=(uint8_t *)stack;const char *path="C:\\Ninja\\winprobe.txt";
                for(unsigned j=0;j<=strlen(path);j++)wr(mem+128+2*j,(uint8_t)path[j],2);
                frame.rsp=sp;frame.rcx=sp+128;frame.rdx=0xc0000000;frame.r8=frame.r9=0;
                wr(mem+40,1,8);wr(mem+48,0x80,8);wr(mem+56,0,8);
                frame.rax=NINJA_SYS_WIN_CREATE;
                assert(!user_tasks_call(&t,&frame)&&frame.rax!=UINT64_MAX);
                uint64_t handle=frame.rax;
                frame.rax=NINJA_SYS_WIN_CREATE;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==UINT64_MAX&&rd(teb+0x68,4)==80);
                wr(mem+40,3,8);frame.rax=NINJA_SYS_WIN_CREATE;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==UINT64_MAX&&rd(teb+0x68,4)==32);
                frame.rcx=handle;frame.rdx=sp+200;frame.r8=4;frame.r9=sp+220;
                wr(mem+40,0,8);wr(mem+200,0x414a494e,4);
                frame.rax=NINJA_SYS_WIN_WRITE;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==1&&rd(mem+220,4)==4);
                frame.rax=NINJA_SYS_WIN_CLOSE;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==1);
                frame.rcx=sp+128;frame.rdx=0x80000000;frame.r8=frame.r9=0;wr(mem+40,3,8);
                frame.rax=NINJA_SYS_WIN_CREATE;
                assert(!user_tasks_call(&t,&frame)&&frame.rax!=UINT64_MAX&&frame.rax!=handle);
                frame.rcx=frame.rax;frame.rdx=sp+200;frame.r8=4;frame.r9=USER_IMAGE_LIMIT+1;wr(mem+40,0,8);
                frame.rax=NINJA_SYS_WIN_READ;
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==998);
                frame.r9=sp+220;wr(mem+200,0,4);
                frame.rax=NINJA_SYS_WIN_READ;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==1&&rd(mem+220,4)==4&&rd(mem+200,4)==0x414a494e);
                frame.rax=NINJA_SYS_WIN_READ;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==1&&!rd(mem+220,4));
                frame.rax=NINJA_SYS_WIN_CLOSE;
                assert(!user_tasks_call(&t,&frame)&&frame.rax==1);
                frame.rax=NINJA_SYS_WIN_CLOSE;
                assert(!user_tasks_call(&t,&frame)&&!frame.rax&&rd(teb+0x68,4)==6);
                assert(t.win_files[i].named[0].length==4);
                struct user_files seeded;user_files_init(&seeded,im);
                struct user_syscall_state readstate;user_syscall_init(&readstate,im);
                assert(user_syscall_bind_files(&readstate,&seeded));
                const uint8_t diskbytes[]={1,0,0xff,7};
                assert(!user_files_seed_readonly(&seeded,diskbytes,NINJA_IO_LIMIT+1));
                assert(user_files_seed_readonly(&seeded,diskbytes,sizeof(diskbytes)));
                assert(!user_files_seed_readonly(&seeded,diskbytes,sizeof(diskbytes)));
                const char *diskpath="C:\\Ninja\\disk.txt";
                for(unsigned j=0;j<=strlen(diskpath);j++)wr(mem+128+2*j,(uint8_t)diskpath[j],2);
                wr(mem+40,3,8);wr(mem+48,0x80,8);wr(mem+56,0,8);
                assert(user_win_file_call(&readstate,NINJA_SYS_WIN_CREATE,sp+128,0x40000000,0,0,sp)==UINT64_MAX);
                uint64_t h=user_win_file_call(&readstate,NINJA_SYS_WIN_CREATE,sp+128,0x80000000,0,0,sp);
                assert(h>=2&&h!=UINT64_MAX);
                wr(mem+40,0,8);
                assert(user_win_file_call(&readstate,NINJA_SYS_WIN_READ,h,sp+200,4,sp+220,sp)==1);
                assert(rd(mem+220,4)==4&&!memcmp(mem+200,diskbytes,4));
                assert(!user_win_file_call(&readstate,NINJA_SYS_WIN_WRITE,h,sp+200,4,sp+220,sp));
                assert(user_win_file_call(&readstate,NINJA_SYS_WIN_CLOSE,h,0,0,0,sp)==1);
                assert(!memcmp(seeded.named[0].ram,diskbytes,4));

                if(!i)assert(!t.win_files[1].named[0].name_len);
                t.task[1-i].state=TASK_EXITED;
                frame.rip=module+fixture_export(dll,exp,"ExitProcess")+9;
                frame.rax=NINJA_SYS_EXIT;frame.rdi=(i+1)*257;
                assert(user_tasks_call(&t,&frame)==1&&t.task[i].state==TASK_EXITED&&
                       t.task[i].calls.exit_status==(i+1)*257);
            }
            t.task[i].state=TASK_EXITED;
        }
        assert(user_image_discard(&other));
    }
    assert(user_image_discard(&image));
    for(unsigned i=0;i<frames;i++){
        reset(i);assert(!stage(&image,f,n,dll,dn,&a));
        assert(!image.count&&!image.root&&!image.ready);
    }
#define BADPAIR(buf,src,sz,off,val,w,exe,lib) do {memcpy(buf,src,sz);wr(buf+(off),(val),(w));reset(N); \
    assert(!stage(&image,exe,n,lib,dn,&a));assert(!pool.calls&&!image.count);}while(0)
    BADPAIR(bad,f,n,eo+112+8,0xffffffff,4,bad,dll);
    BADPAIR(bad,f,n,eo+112+12*8,0x1000,4,bad,dll);
    BADPAIR(bad,f,n,desc+4,1,4,bad,dll);
    BADPAIR(bad,f,n,desc+20,1,4,bad,dll);
    BADPAIR(bad,f,n,ilt,UINT64_C(1)<<63,8,bad,dll);
    BADPAIR(bad,f,n,file_rva(f,rd(f+desc+12,4)),'X',1,bad,dll);
    BADPAIR(bad,f,n,file_rva(f,rd(f+ilt,8)+2),'X',1,bad,dll);
    BADPAIR(dbad,dll,dn,doff+24,USER_IMAGE_BASE,8,f,dbad);
    BADPAIR(dbad,dll,dn,doff+16,4096,4,f,dbad);
    BADPAIR(dbad,dll,dn,exp+20,2,4,f,dbad);
    BADPAIR(dbad,dll,dn,eat,rd(dll+doff+112,4),4,f,dbad);
    BADPAIR(dbad,dll,dn,eat,0x2000,4,f,dbad);
    BADPAIR(dbad,dll,dn,eat,0x1100,4,f,dbad); /* raw section padding is not code */
    if(rel){
        size_t tab=file_rva(f,rel),target=file_rva(f,rd(f+tab,4)+(rd(f+tab+8,2)&4095));
        BADPAIR(bad,f,n,tab+8,0x3006,2,bad,dll);
        BADPAIR(bad,f,n,tab+4,7,4,bad,dll);
        BADPAIR(bad,f,n,tab+10,rd(f+tab+8,2),2,bad,dll);
        BADPAIR(bad,f,n,target,preferred-1,8,bad,dll);
        BADPAIR(bad,f,n,tab,iat&~UINT64_C(4095),4,bad,dll);
        BADPAIR(bad,f,n,eo+116+5*8,0,4,bad,dll);
        puts("PASS: relocated imported PE six DIR64 patches and malformed relocation refusal");
    }
    if(unwind){
        size_t rt=file_rva(f,unwind),ui=file_rva(f,rd(f+rt+8,4));
        BADPAIR(bad,f,n,eo+116+3*8,11,4,bad,dll); /* partial record */
        BADPAIR(bad,f,n,rt,0x2000,4,bad,dll); /* non-code range */
        BADPAIR(bad,f,n,rt+4,rd(f+rt,4),4,bad,dll); /* empty range */
        BADPAIR(bad,f,n,rt+8,unwind,4,bad,dll); /* overlaps runtime table */
        BADPAIR(bad,f,n,rt+8,iat,4,bad,dll); /* IAT alias */
        BADPAIR(bad,f,n,ui,9,1,bad,dll); /* handler flag */
        BADPAIR(bad,f,n,ui,2,1,bad,dll); /* unsupported version */
        BADPAIR(bad,f,n,ui+1,255,1,bad,dll); /* prologue out of range */
        BADPAIR(bad,f,n,ui+4,5,1,bad,dll); /* code offset past prologue */
        BADPAIR(bad,f,n,ui+5,1,1,bad,dll); /* missing extra allocation slot */
        BADPAIR(bad,f,n,ui+5,0x0f,1,bad,dll); /* unknown operation */
        BADPAIR(bad,f,n,ui+3,5,1,bad,dll); /* missing frame setup */
        puts("PASS: RO/NX runtime function and unwind metadata, malformed record refusal");
    }
    if(api==1){
        assert(!original&&!rd(f+eo+112+12*8,8)&&rd(f+eo+116+8,4)==40);
        assert(!strcmp((const char *)f+file_rva(f,rd(f+desc+12,4)),"KERNEL32.DLL"));
        BADPAIR(bad,f,n,desc+16,ir,4,bad,dll); /* IAT aliases descriptor */
        BADPAIR(bad,f,n,desc+16,iat+1,4,bad,dll);
        BADPAIR(bad,f,n,ilt+8,rd(f+ilt,8),8,bad,dll); /* missing terminator */
        BADPAIR(bad,f,n,ilt,0,8,bad,dll); /* empty import table */
        puts("PASS: descriptor-only directory, absent ILT/IAT directory, uppercase module");
    }
    if(api==2){
        /* A descriptor-only import directory with a separate lookup table
           and absent IAT directory is also valid. */
        memcpy(bad,f,n);
        wr(bad+eo+116+8,40,4);
        wr(bad+eo+112+12*8,0,8);
        reset(N);assert(stage(&image,bad,n,dll,dn,&a));
        assert(rd(lookup(USER_IMAGE_BASE+iat,USER_IMAGE_PTE_NX|5),8)==
               module+fixture_export(dll,exp,(const char *)f+file_rva(f,rd(f+ilt,8)+2)));
        assert(user_image_discard(&image));
        BADPAIR(bad,f,n,eo+116+8,39,4,bad,dll);
        BADPAIR(bad,f,n,eo+116+12*8,8,4,bad,dll);
        BADPAIR(bad,f,n,desc,iat+8,4,bad,dll);
        BADPAIR(bad,f,n,desc+16,original+8,4,bad,dll);
        size_t names=file_rva(dll,rd(dll+exp+32,4)),ord=file_rva(dll,rd(dll+exp+36,4));
        BADPAIR(dbad,dll,dn,names+4,rd(dll+names,4),4,f,dbad);
        BADPAIR(dbad,dll,dn,ord+2,rd(dll+ord,2),2,f,dbad);
        BADPAIR(bad,f,n,ilt+8,rd(f+ilt,8),8,bad,dll);
        BADPAIR(bad,f,n,ilt+8*imports,1,8,bad,dll);
    }
#undef BADPAIR
    free(dll);free(dbad);
    puts(api==3?"PASS: genuine disk fixture four Win32 imports, image geometry, protected IAT and rollback":api==2?"PASS: 14 genuine Win32 imports, PID/TID, guarded memory allocation/release and process exit":api?"PASS: genuine Kernel32 GetCurrentProcessId import, two process contexts, RO/NX IAT and negative cases":
             "PASS: genuine PE32+ DLL named import bound to RX export; IAT RO/NX, malformed tables and allocation rollback");
    return 0;
}
static int test_windows_driver(uint8_t *f,uint8_t *bad,size_t n,const char *dllpath){
    FILE *in=fopen(dllpath,"rb");assert(in);
    assert(!fseek(in,0,SEEK_END));long l=ftell(in);assert(l>0&&l<1000000);
    rewind(in);size_t dn=(size_t)l;uint8_t *dll=malloc(dn);assert(dll);
    assert(fread(dll,1,dn,in)==dn);fclose(in);
    size_t eo=(size_t)rd(f+60,4)+24,doff=(size_t)rd(dll+60,4)+24;
    uint64_t ir=rd(f+eo+120,4),iat=rd(f+file_rva(f,ir)+16,4);
    size_t exp=file_rva(dll,rd(dll+doff+112,4));
    assert(rd(f+eo+68,2)==1&&rd(dll+doff+68,2)==1);
    reset(N);assert(!user_image_stage_winapi_pair(&image,f,n,dll,dn,&a)&&!pool.calls);
    reset(N);assert(user_image_stage_ntdriver_pair(&image,f,n,dll,dn,&a));
    unsigned frames=image.count;
    assert(image.driver_probe&&!image.winapi&&image.entry==USER_IMAGE_BASE+4096);
    const char *imports[]={"ExAllocatePool2","ExFreePoolWithTag","IoCreateDevice","IoCreateSymbolicLink","IoDeleteDevice","IoDeleteSymbolicLink","IofCompleteRequest","RtlInitUnicodeString"};
    for(unsigned i=0;i<8;i++)assert(rd(lookup(USER_IMAGE_BASE+iat+8*i,USER_IMAGE_PTE_NX|5),8)==
           USER_IMAGE_WIN_DLL+fixture_export(dll,exp,imports[i]));
    uint64_t tab=file_rva(f,rd(f+eo+152,4));
    unsigned block_bytes=(unsigned)rd(f+tab+4,4);
    assert(block_bytes==28);
    uint64_t page=rd(f+tab,4),rva=page+(rd(f+tab+8,2)&4095);
    uint64_t value=rd(lookup(USER_IMAGE_BASE+rva,5),8);
    assert(rd(lookup(value,5),2)=='N');
    unsigned refs[8]={0};
    for(unsigned j=1;j<10;j++){
        rva=page+(rd(f+tab+8+2*j,2)&4095);
        uint64_t v=rd(lookup(USER_IMAGE_BASE+rva,5),8);
        assert(v>=USER_IMAGE_BASE+iat&&v<USER_IMAGE_BASE+iat+64&&(v-USER_IMAGE_BASE-iat)%8==0);
        refs[(v-USER_IMAGE_BASE-iat)/8]++;
    }
    for(unsigned i=0;i<8;i++)assert(refs[i]==(i==2?2u:1u));
    assert(user_image_driver_environment(&image)&&!user_image_driver_environment(&image));
    uint8_t *pool_page=(uint8_t *)lookup(USER_IMAGE_DRIVER_POOL,USER_IMAGE_PTE_NX|7);
#define PA(flags,size,tag) user_nt_device_call(&image,NINJA_SYS_NT_POOL_ALLOC,(flags),(size),(tag),0,0)
#define PF(ptr,tag) user_nt_device_call(&image,NINJA_SYS_NT_POOL_FREE,(ptr),(tag),0,0,0)
    assert(!PA(0,64,1)&&!PA(NINJA_NT_POOL_NONPAGED,0,1)&&!PA(NINJA_NT_POOL_NONPAGED,513,1)&&!PA(NINJA_NT_POOL_NONPAGED,64,0));
    uint64_t pool_ptr[USER_IMAGE_DRIVER_POOL_COUNT];
    for(unsigned i=0;i<USER_IMAGE_DRIVER_POOL_COUNT;i++){
        pool_ptr[i]=PA(NINJA_NT_POOL_NONPAGED,64,1+i);
        assert(pool_ptr[i]==USER_IMAGE_DRIVER_POOL+i*USER_IMAGE_DRIVER_POOL_SLOT);
        for(unsigned j=0;j<USER_IMAGE_DRIVER_POOL_SLOT;j++)assert(!pool_page[i*USER_IMAGE_DRIVER_POOL_SLOT+j]);
        pool_page[i*USER_IMAGE_DRIVER_POOL_SLOT]=0x5a;
    }
    assert(!PA(NINJA_NT_POOL_NONPAGED,64,1));
    assert(PF(pool_ptr[0]+1,1)==0xc000000d&&PF(pool_ptr[0],2)==0xc000000d&&PF(USER_IMAGE_DRIVER_OBJECT,1)==0xc000000d&&pool_page[0]==0x5a);
    assert(!PF(pool_ptr[0],1)&&PF(pool_ptr[0],1)==0xc000000d&&!pool_page[0]);
    assert(PA(NINJA_NT_POOL_NONPAGED,512,42)==pool_ptr[0]&&!pool_page[0]);
    pool_page[511]=0xa5;assert(!PF(pool_ptr[0],42)&&!pool_page[511]);
    for(unsigned i=1;i<USER_IMAGE_DRIVER_POOL_COUNT;i++)assert(!PF(pool_ptr[i],i+1));
    for(unsigned i=0;i<USER_IMAGE_PAGE;i++)assert(!pool_page[i]);
    assert(user_image_stage_ntdriver_pair(&other,f,n,dll,dn,&a)&&user_image_driver_environment(&other));
    uint64_t first=PA(NINJA_NT_POOL_NONPAGED,64,1);
    uint64_t second=user_nt_device_call(&other,NINJA_SYS_NT_POOL_ALLOC,NINJA_NT_POOL_NONPAGED,64,1,0,0);
    assert(first==second&&first==USER_IMAGE_DRIVER_POOL);
    const uint8_t *other_pool;uint64_t other_pte;
    assert(user_image_lookup(&other,second,&other_pte,&other_pool)&&other_pool!=pool_page);
    pool_page[0]=0x5a;assert(!other_pool[0]&&!PF(first,1));
    assert(!user_nt_device_call(&other,NINJA_SYS_NT_POOL_FREE,second,1,0,0,0)&&user_image_discard(&other));
#undef PA
#undef PF
    const uint8_t *obj=lookup(USER_IMAGE_DRIVER_OBJECT,USER_IMAGE_PTE_NX|7);
    assert(rd(obj,2)==4&&rd(obj+2,2)==0x150&&rd(obj+0x18,8)==USER_IMAGE_BASE&&rd(obj+0x58,8)==image.entry);
    assert(!rd(obj+0x68,8)&&rd(obj+0x200,2)==70&&rd(obj+0x202,2)==72&&rd(obj+0x208,8)==USER_IMAGE_DRIVER_OBJECT+0x400);
    assert(rd(obj+0x400,2)==92&&!rd(obj+0x400+70,2));
    uint64_t sp=image.stack_top-128,out=image.stack_top-16;
    uint8_t *stack=(uint8_t *)lookup(sp,USER_IMAGE_PTE_NX|7);
    wr(stack+56,USER_IMAGE_DRIVER_OBJECT+8,8);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_CREATE,USER_IMAGE_DRIVER_OBJECT,32,0,0x22,sp)==0xc000000d);
    wr(stack+56,out,8);
    wr(stack+40,1,8);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_CREATE,USER_IMAGE_DRIVER_OBJECT,32,0,0x22,sp)==0xc000000d);
    wr(stack+40,0,8);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_CREATE,USER_IMAGE_DRIVER_OBJECT,65,0,0x22,sp)==0xc000000d);
    assert(!image.driver_device_live&&!rd(obj+8,8));
    /* Counted names are copied, normalized and compared in kernel-owned
     * storage. Build descriptors in private memory, no host pointers. */
    uint64_t name_va=USER_IMAGE_DRIVER_OBJECT+0x800,link_va=name_va+0x20;
    uint8_t *name_desc=(uint8_t *)lookup(name_va,USER_IMAGE_PTE_NX|7),*link_desc=(uint8_t *)lookup(link_va,USER_IMAGE_PTE_NX|7);
    const char *device_name="\\Device\\NinjaProbe",*link_name="\\DosDevices\\NinjaProbe";
    uint8_t *name_buf=(uint8_t *)lookup(name_va+0x100,USER_IMAGE_PTE_NX|7),*link_buf=(uint8_t *)lookup(link_va+0x180,USER_IMAGE_PTE_NX|7);
    wr(name_desc,2*strlen(device_name),2);wr(name_desc+2,2*strlen(device_name),2);wr(name_desc+8,name_va+0x100,8);
    wr(link_desc,2*strlen(link_name),2);wr(link_desc+2,2*strlen(link_name),2);wr(link_desc+8,link_va+0x180,8);
    for(unsigned i=0;device_name[i];i++)name_buf[2*i]=(uint8_t)device_name[i];
    for(unsigned i=0;link_name[i];i++)link_buf[2*i]=(uint8_t)link_name[i];
#define LC(l,t) user_nt_device_call(&image,NINJA_SYS_NT_LINK_CREATE,(l),(t),0,0,0)
#define LD(l) user_nt_device_call(&image,NINJA_SYS_NT_LINK_DELETE,(l),0,0,0,0)
    assert(LC(link_va,name_va)==0xc0000034);
    assert(LC(link_va,1)==0xc000000d&&LC(1,name_va)==0xc000000d);
    wr(link_desc+2,1,2);assert(LC(link_va,name_va)==0xc000000d);wr(link_desc+2,2*strlen(link_name),2);
    link_buf[1]=1;assert(LC(link_va,name_va)==0xc000000d);link_buf[1]=0;
    link_buf[2*strlen(link_name)-2]='\\';assert(LC(link_va,name_va)==0xc000000d);link_buf[2*strlen(link_name)-2]='e';
    uint64_t buf_ptr=rd(link_desc+8,8);wr(link_desc+8,UINT64_MAX-1,8);
    assert(LC(link_va,name_va)==0xc000000d);wr(link_desc+8,buf_ptr,8);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_CREATE,USER_IMAGE_DRIVER_OBJECT,32,1,0x22,sp)==0xc000000d);
    wr(name_desc,35,2);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_CREATE,USER_IMAGE_DRIVER_OBJECT,32,name_va,0x22,sp)==0xc000000d);
    wr(name_desc,2*strlen(device_name),2);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_CREATE,USER_IMAGE_DRIVER_OBJECT,32,name_va,0x22,sp)==0);
    assert(!strcmp(image.driver_device_name,"\\device\\ninjaprobe"));
    name_buf[2*(strlen(device_name)-1)]='X';
    assert(LC(link_va,name_va)==0xc0000034);
    name_buf[2*(strlen(device_name)-1)]='E';
    assert(!LC(link_va,name_va)&&!strcmp(image.driver_link_name,"\\dosdevices\\ninjaprobe"));
    assert(LC(link_va,name_va)==0xc0000035);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_DELETE,USER_IMAGE_DRIVER_DEVICE,0,0,0,0)==0xc000000d);
    link_buf[2*(strlen(link_name)-1)]='X';assert(LD(link_va)==0xc0000034);
    assert(image.driver_link_name[0]);
    link_buf[2*(strlen(link_name)-1)]='E';
    assert(!LD(link_va)&&LD(link_va)==0xc0000034);
    link_buf[0]='X';assert(LC(link_va,name_va)==0xc000000d);
    link_buf[0]='\\';assert(!LC(link_va,name_va));

    assert(image.driver_device_live&&rd(obj+8,8)==USER_IMAGE_DRIVER_DEVICE&&rd(stack+112,8)==USER_IMAGE_DRIVER_DEVICE);
    assert(rd(obj+0x500,2)==3&&rd(obj+0x508,8)==USER_IMAGE_DRIVER_OBJECT&&rd(obj+0x540,8)==USER_IMAGE_DRIVER_EXTENSION);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_CREATE,USER_IMAGE_DRIVER_OBJECT,32,0,0x22,sp)==0xc000009a);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_DELETE,USER_IMAGE_DRIVER_DEVICE+1,0,0,0,0)==0xc000000d&&image.driver_device_live);
    assert(!user_nt_irp_begin(&image)); /* DO_DEVICE_INITIALIZING */
    ((uint8_t *)obj)[0x530]&=~0x80u;
    assert(!user_nt_irp_begin_close(&image)&&!user_nt_irp_begin_ioctl(&image));
    assert(user_nt_irp_begin(&image)&&!user_nt_irp_begin(&image)&&!user_nt_irp_begin_close(&image));
    uint8_t *irp=(uint8_t *)lookup(USER_IMAGE_DRIVER_IRP,USER_IMAGE_PTE_NX|7);
    assert(rd(irp,2)==6&&rd(irp+2,2)==0xd0&&rd(irp+0x30,4)==0x103&&rd(irp+0xb8,8)==USER_IMAGE_DRIVER_IO_STACK);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_DELETE,USER_IMAGE_DRIVER_DEVICE,0,0,0,0)==0xc000000d);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_IRP_COMPLETE,USER_IMAGE_DRIVER_IRP,0,0,0,0)==0xc000000d);
    wr(irp+0x30,0,8);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_IRP_COMPLETE,USER_IMAGE_DRIVER_IRP+1,0,0,0,0)==0xc000000d);
    assert(!user_nt_device_call(&image,NINJA_SYS_NT_IRP_COMPLETE,USER_IMAGE_DRIVER_IRP,0,0,0,0));
    assert(user_nt_device_call(&image,NINJA_SYS_NT_IRP_COMPLETE,USER_IMAGE_DRIVER_IRP,0,0,0,0)==0xc000000d);
    assert(user_nt_irp_finish(&image)&&!user_nt_irp_finish(&image));
    for(unsigned j=0;j<USER_IMAGE_PAGE;j++)assert(!irp[j]);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_DELETE,USER_IMAGE_DRIVER_DEVICE,0,0,0,0)==0xc000000d);
    assert(!user_nt_irp_begin_close(&image));
    assert(user_nt_irp_begin_ioctl(&image)&&!user_nt_irp_begin_ioctl(&image)&&!user_nt_irp_begin_close(&image));
    assert(irp[0x200]==14&&rd(irp+0x10,4)==0x10&&rd(irp+0x18,8)==USER_IMAGE_DRIVER_IO_BUFFER&&
        rd(irp+0x208,4)==4&&rd(irp+0x20c,4)==4&&rd(irp+0x210,4)==NINJA_NT_TEST_IOCTL&&
        rd(irp+0x300,4)==NINJA_NT_TEST_INPUT);
    wr(irp+0x30,0,8);wr(irp+0x38,4,8);
    assert(user_nt_device_call(&image,NINJA_SYS_NT_IRP_COMPLETE,USER_IMAGE_DRIVER_IRP,0,0,0,0)==0xc000000d);
    wr(irp+0x300,NINJA_NT_TEST_OUTPUT,4);
#define BAD_IOCTL(offset,value,width) do { uint64_t saved=rd(irp+(offset),(width));wr(irp+(offset),(value),(width)); \
    assert(user_nt_device_call(&image,NINJA_SYS_NT_IRP_COMPLETE,USER_IMAGE_DRIVER_IRP,0,0,0,0)==0xc000000d); \
    wr(irp+(offset),saved,(width)); } while(0)
    BAD_IOCTL(0x38,5,8);
    BAD_IOCTL(0x18,USER_IMAGE_DRIVER_OBJECT,8);
    BAD_IOCTL(0x208,5,4);
    BAD_IOCTL(0x20c,3,4);
    BAD_IOCTL(0x210,NINJA_NT_TEST_IOCTL+1,4);
    BAD_IOCTL(0x218,USER_IMAGE_DRIVER_OBJECT,8);
    BAD_IOCTL(0x304,1,4);
#undef BAD_IOCTL
    assert(!user_nt_device_call(&image,NINJA_SYS_NT_IRP_COMPLETE,USER_IMAGE_DRIVER_IRP,0,0,0,0));
    assert(user_nt_device_call(&image,NINJA_SYS_NT_IRP_COMPLETE,USER_IMAGE_DRIVER_IRP,0,0,0,0)==0xc000000d);
    wr(irp+0x38,5,8);assert(!user_nt_irp_finish(&image));wr(irp+0x38,4,8);
    assert(user_nt_irp_finish(&image)&&!user_nt_irp_begin_ioctl(&image));
    for(unsigned j=0;j<USER_IMAGE_PAGE;j++)assert(!irp[j]);
    assert(user_nt_irp_begin_close(&image)&&!user_nt_irp_begin_close(&image));
    assert(irp[0x200]==2&&rd(irp+0x30,4)==0x103);
    wr(irp+0x30,0,8);irp[0x200]=0;
    assert(user_nt_device_call(&image,NINJA_SYS_NT_IRP_COMPLETE,USER_IMAGE_DRIVER_IRP,0,0,0,0)==0xc000000d);
    irp[0x200]=2;
    assert(!user_nt_device_call(&image,NINJA_SYS_NT_IRP_COMPLETE,USER_IMAGE_DRIVER_IRP,0,0,0,0));
    assert(user_nt_irp_finish(&image)&&!user_nt_irp_begin_close(&image)&&!user_nt_irp_begin(&image));
    for(unsigned j=0;j<USER_IMAGE_PAGE;j++)assert(!irp[j]);
    ((uint8_t *)obj)[0x700]=0x5b;
    assert(!LD(link_va));
#undef LC
#undef LD
    assert(!user_nt_device_call(&image,NINJA_SYS_NT_DEVICE_DELETE,USER_IMAGE_DRIVER_DEVICE,0,0,0,0));
    assert(!image.driver_device_live&&!rd(obj+8,8)&&!image.driver_device_name[0]&&!image.driver_link_name[0]);
    for(unsigned j=0x500;j<0x740;j++)assert(!obj[j]);
    struct user_tasks t;assert(!user_threads_init(&t,&image)&&!user_thread_session_init(&t,&image));
    assert(user_image_stage_ntdriver_pair(&other,f,n,dll,dn,&a));
    assert(!user_tasks_init(&t,&image,&other));
    assert(user_image_discard(&other)&&user_image_discard(&image));
    for(unsigned i=0;i<frames;i++){
        reset(i);assert(!user_image_stage_ntdriver_pair(&image,f,n,dll,dn,&a));
        assert(!image.count&&!image.ready);
    }
    memcpy(bad,f,n);wr(bad+eo+68,3,2);reset(N);
    assert(!user_image_stage_ntdriver_pair(&image,bad,n,dll,dn,&a)&&!pool.calls);
    memcpy(bad,f,n);wr(bad+file_rva(f,rd(f+file_rva(f,ir)+12,4)),'X',1);reset(N);
    assert(!user_image_stage_ntdriver_pair(&image,bad,n,dll,dn,&a)&&!pool.calls);
    memcpy(bad,f,n);wr(bad+tab+8,0x300b,2);reset(N);
    assert(!user_image_stage_ntdriver_pair(&image,bad,n,dll,dn,&a)&&!pool.calls);
    free(dll);puts("PASS: native x64 SYS staging, NT imports, named device/link lifecycle, tagged nonpaged pool, buffered IOCTL completion, relocation, rollback and task refusal");
    return 0;
}
static uint8_t *read_fixture(const char *path,size_t *n){
    FILE *in=fopen(path,"rb");assert(in);
    assert(!fseek(in,0,SEEK_END));long len=ftell(in);assert(len>0&&len<1000000);
    rewind(in);*n=(size_t)len;uint8_t *f=malloc(*n);assert(f);
    assert(fread(f,1,*n,in)==*n);fclose(in);return f;
}
static int test_windows_dual(uint8_t *f,uint8_t *bad,size_t n,const char *kp,const char *np){
    size_t kn,nn;uint8_t *k=read_fixture(kp,&kn),*nt=read_fixture(np,&nn);
    size_t eo=rd(f+60,4)+24,desc=file_rva(f,rd(f+eo+120,4));
    size_t ke=file_rva(k,rd(k+rd(k+60,4)+24+112,4));
    size_t ne=file_rva(nt,rd(nt+rd(nt+60,4)+24+112,4));
    uint64_t kslot=rd(f+desc+16,4),nslot=rd(f+desc+36,4);
    reset(N);assert(user_image_stage_winapi_dual(&image,f,n,k,kn,nt,nn,&a));
    unsigned frames=image.count;
    assert(image.win_multi&&image.winapi);
    struct syscall_frame frame={.vector=128,.rip=image.entry,.cs=0x1b,.flags=2,.rsp=image.stack_top,.ss=0x23};
    assert(!user_task_frame_valid(&image,&frame));
    static struct user_tasks tasks;
    assert(!user_threads_init(&tasks,&image));
    assert(!user_thread_session_init(&tasks,&image));
    size_t kl=file_rva(f,rd(f+desc,4));
    unsigned kc=0,forward_slot=0;
    uint64_t move_target=USER_IMAGE_WIN_DLL2+fixture_export(nt,ne,"RtlMoveMemory");
    uint64_t forward_rva=fixture_export(k,ke,"RtlMoveMemory");
    assert(!strcmp((const char *)k+file_rva(k,forward_rva),"ntdll.RtlMoveMemory"));
    for(;rd(f+kl+8*kc,8);kc++){
        const char *name=(const char *)f+file_rva(f,rd(f+kl+8*kc,8)+2);
        uint64_t expected=USER_IMAGE_WIN_DLL+fixture_export(k,ke,name);
        if(!strcmp(name,"RtlMoveMemory")){expected=move_target;forward_slot=kc;}
        assert(rd(lookup(USER_IMAGE_BASE+kslot+8*kc,USER_IMAGE_PTE_NX|5),8)==expected);
    }
    assert(kc==(rd(f+eo+112+9*8,4)?31u:6u)&&forward_slot);
    assert(rd(lookup(USER_IMAGE_BASE+nslot,USER_IMAGE_PTE_NX|5),8)==USER_IMAGE_WIN_DLL2+fixture_export(nt,ne,"RtlInitUnicodeString"));
    assert(lookup(USER_IMAGE_WIN_DLL2,USER_IMAGE_PTE_NX|5)[0]=='M');
    size_t ko=rd(k+60,4)+24,kdesc=file_rva(k,rd(k+ko+120,4));
    uint64_t kiat=rd(k+kdesc+16,4),kilt=rd(k+kdesc,4);
    assert(image.win_dependency&&kiat&&kilt);
    assert(rd(lookup(USER_IMAGE_WIN_DLL+kiat,USER_IMAGE_PTE_NX|5),8)==
        USER_IMAGE_WIN_DLL2+fixture_export(nt,ne,"RtlInitUnicodeString"));

    /* The loaded NTDLL module's actual absolute operand and writable
     * pointer must both reach the relocated limit value. */
    size_t no=rd(nt+60,4)+24,nt_reloc=file_rva(nt,rd(nt+no+152,4));
    assert(rd(nt+no+24,8)==UINT64_C(0x180000000)&&rd(nt+ne+16,4)==7);
    assert(rd(nt+no+16,4)&&image.win_nt_dll_entry==USER_IMAGE_WIN_DLL2+rd(nt+no+16,4));
    assert(lookup(image.win_nt_dll_entry,5));
    assert(rd(nt+no+156,4)==24&&rd(nt+nt_reloc+4,4)==12&&rd(nt+nt_reloc+16,4)==12);
    uint64_t nrx=rd(nt+nt_reloc,4)+(rd(nt+nt_reloc+8,2)&4095);
    uint64_t nrw=rd(nt+nt_reloc+12,4)+(rd(nt+nt_reloc+20,2)&4095);
    assert(rd(lookup(USER_IMAGE_WIN_DLL2+nrx,5),8)==USER_IMAGE_WIN_DLL2+nrw);
    uint64_t limit=rd(lookup(USER_IMAGE_WIN_DLL2+nrw,USER_IMAGE_PTE_NX|7),8);
    assert(limit==USER_IMAGE_WIN_DLL2+nrw+8&&rd(lookup(limit,USER_IMAGE_PTE_NX|7),4)==65532);
    assert(!rd(lookup(limit+4,USER_IMAGE_PTE_NX|7),4));
    uint64_t tls_r=rd(f+eo+112+9*8,4),tls_vector=0,tls_index=0;
    size_t tls_file=0;
    if(tls_r){
        uint64_t base=rd(f+eo+24,8);
        tls_file=file_rva(f,tls_r);
        tls_vector=rd(f+tls_file+24,8)-base;
        tls_index=rd(f+tls_file+16,8)-base;
        assert(rd(f+eo+116+9*8,4)==40&&image.win_tls_bytes==8&&image.win_tls_zero==8);
        assert(image.win_tls_template==USER_IMAGE_BASE+rd(f+tls_file,8)-base&&image.win_tls_index==USER_IMAGE_BASE+tls_index);
        assert(image.win_tls_callback==USER_IMAGE_BASE+rd(f+file_rva(f,tls_vector),8)-base);
        assert(rd(lookup(image.win_tls_template,USER_IMAGE_PTE_NX|7),8)==NINJA_WIN_TLS_INIT);
        assert(rd(lookup(image.win_tls_index,USER_IMAGE_PTE_NX|7),4)==UINT32_MAX);
        assert(!rd(lookup(USER_IMAGE_WIN_TEB+0x58,USER_IMAGE_PTE_NX|7),8));
    }else assert(!image.win_tls_bytes&&!image.win_tls_callback);
    uint64_t reloc=rd(f+eo+112+5*8,4),reloc_size=rd(f+eo+116+5*8,4);
    size_t reloc_file=0;uint64_t first_target=0;
    if(reloc){
        assert(rd(f+eo+24,8)==UINT64_C(0x140000000));
        reloc_file=file_rva(f,reloc);unsigned count=0,rx=0,rw=0,ro=0;
        for(unsigned at=0;at<reloc_size;){
            uint64_t page=rd(f+reloc_file+at,4),block=rd(f+reloc_file+at+4,4);
            assert(block>=8&&block<=reloc_size-at);
            for(unsigned j=8;j<block;j+=2){
                unsigned item=rd(f+reloc_file+at+j,2);
                if(!(item>>12))continue;
                assert((item>>12)==10);
                uint64_t v=page+(item&4095),pte;
                const uint8_t *mapped;
                assert(user_image_lookup(&image,USER_IMAGE_BASE+v,&pte,&mapped));
                uint64_t original=rd(f+file_rva(f,v),8);
                assert(rd(mapped,8)==USER_IMAGE_BASE+original-UINT64_C(0x140000000));
                if((pte&(USER_IMAGE_PTE_NX|7))==5)rx++;
                else if((pte&(USER_IMAGE_PTE_NX|7))==(USER_IMAGE_PTE_NX|7))rw++;
                else {assert((pte&(USER_IMAGE_PTE_NX|7))==(USER_IMAGE_PTE_NX|5)&&tls_r&&
                         ((v>=tls_r&&v-tls_r<32&&(v-tls_r)%8==0)||v==tls_vector));ro++;}
                if(!count)first_target=v;
                count++;
            }
            at+=block;
        }
        assert(count>=2&&rx&&rw&&ro==(tls_r?5u:0u));
    }
    assert(user_image_win_environment(&image,2,2,"C:\\Ninja","test"));
    if(tls_r){
        assert(!rd(lookup(image.win_tls_index,USER_IMAGE_PTE_NX|7),4));
        assert(rd(lookup(USER_IMAGE_WIN_TEB+0x58,USER_IMAGE_PTE_NX|7),8)==USER_IMAGE_WIN_TLS_VECTOR);
        assert(rd(lookup(USER_IMAGE_WIN_TLS_VECTOR,USER_IMAGE_PTE_NX|7),8)==USER_IMAGE_WIN_TLS_BLOCK);
        const uint8_t *block=lookup(USER_IMAGE_WIN_TLS_BLOCK,USER_IMAGE_PTE_NX|7);
        assert(rd(block,8)==NINJA_WIN_TLS_INIT&&!rd(block+8,8));
    }
    assert(user_task_frame_valid(&image,&frame));
    assert(!user_threads_init(&tasks,&image));
    const uint8_t *peb=lookup(USER_IMAGE_WIN_PEB_DUAL,USER_IMAGE_PTE_NX|7);
    assert(rd(peb+0x30,8)==USER_IMAGE_WIN_HEAP_HANDLE);
#define HA(n,fl) user_image_process_heap_call(&image,NINJA_SYS_WIN_HEAP_ALLOC,USER_IMAGE_WIN_HEAP_HANDLE,(fl),(n),0)
#define HF(p,fl) user_image_process_heap_call(&image,NINJA_SYS_WIN_HEAP_FREE,USER_IMAGE_WIN_HEAP_HANDLE,(fl),(p),0)
#define HR(p,n,fl) user_image_process_heap_call(&image,NINJA_SYS_WIN_HEAP_REALLOC,USER_IMAGE_WIN_HEAP_HANDLE,(fl),(p),(n))
#define HS(p) user_image_process_heap_call(&image,NINJA_SYS_WIN_HEAP_SIZE,USER_IMAGE_WIN_HEAP_HANDLE,0,(p),0)
    unsigned original_frames=image.count;
    assert(!user_image_process_heap_call(&image,NINJA_SYS_WIN_HEAP_ALLOC,0,0,32,0));
    assert(!HA(32,0x80)&&!HA(UINT64_MAX,0)&&HS(0)==UINT64_MAX);
    uint64_t hp=HA(32,8);assert(hp==USER_IMAGE_HEAP_BASE&&HS(hp)==32);
    uint8_t *heap=(uint8_t *)lookup(hp,USER_IMAGE_PTE_NX|7);
    assert(!heap[0]&&!heap[31]);heap[0]=0x5a;heap[31]=0xa5;
    assert(user_image_win_free(&image,hp)==-NINJA_EINVAL);
    assert(!HF(hp+1,0)&&!HF(hp,8)&&HS(hp+1)==UINT64_MAX);
    assert(HR(hp,64,8)==hp&&HS(hp)==64&&!heap[32]&&!heap[63]);
    heap[63]=0x39;
    assert(HR(hp,4000,0x10)==hp&&HS(hp)==4000);
    assert(!HR(hp,5000,0x10)&&HS(hp)==4000&&heap[63]==0x39);
    unsigned allocation_limit=pool.limit;pool.limit=pool.calls+1;
    assert(!HR(hp,5000,8)&&HS(hp)==4000&&heap[0]==0x5a&&heap[31]==0xa5);
    pool.limit=allocation_limit;
    uint64_t moved=HR(hp,5000,8);
    assert(moved&&moved!=hp&&HS(moved)==5000&&HS(hp)==UINT64_MAX);
    uint8_t *m=(uint8_t *)lookup(moved,USER_IMAGE_PTE_NX|7);
    assert(m[0]==0x5a&&m[31]==0xa5&&m[63]==0x39);
    assert(!rd(lookup(moved+4999,USER_IMAGE_PTE_NX|7),1));
    m[4095]=0x42;*(uint8_t *)lookup(moved+4096,USER_IMAGE_PTE_NX|7)=0x43;
    uint64_t moved2=HR(moved,9000,8);
    assert(moved2&&moved2!=moved&&HS(moved2)==9000&&HS(moved)==UINT64_MAX);
    assert(*lookup(moved2+4095,USER_IMAGE_PTE_NX|7)==0x42&&*lookup(moved2+4096,USER_IMAGE_PTE_NX|7)==0x43);
    assert(!*lookup(moved2+8999,USER_IMAGE_PTE_NX|7)&&HF(moved2,0)&&!HF(moved2,0));
    assert(HS(moved2)==UINT64_MAX&&image.count==original_frames);
    uint64_t zero=HA(0,0);assert(zero&&HS(zero)==0&&HF(zero,0));
    uint64_t v=(uint64_t)user_image_win_alloc(&image,32);
    assert(v==USER_IMAGE_HEAP_BASE&&!HF(v,0)&&HS(v)==UINT64_MAX&&!user_image_win_free(&image,v));
    uint64_t blocks[USER_IMAGE_WIN_HEAP_BLOCKS];
    for(unsigned i=0;i<USER_IMAGE_WIN_HEAP_BLOCKS;i++){blocks[i]=HA(1,0);assert(blocks[i]&&HS(blocks[i])==1);}
    assert(!HA(1,0));
    for(unsigned i=0;i<USER_IMAGE_WIN_HEAP_BLOCKS;i++)assert(HF(blocks[i],0));
    assert(image.count==original_frames);
#undef HA
#undef HF
#undef HR
#undef HS

    assert(rd(peb+0x120,8)==USER_IMAGE_WIN_PEB_DUAL+0x210&&rd(peb+0x128,8)==USER_IMAGE_WIN_PEB_DUAL+0xa10);
    assert(rd(peb+0x210,8)==USER_IMAGE_WIN_PEB_DUAL+0x310&&rd(peb+0x218,8)==USER_IMAGE_WIN_PEB_DUAL+0x120);
    assert(rd(peb+0x310,8)==USER_IMAGE_WIN_PEB_DUAL+0xa10&&rd(peb+0x318,8)==USER_IMAGE_WIN_PEB_DUAL+0x210);
    assert(rd(peb+0xa10,8)==USER_IMAGE_WIN_PEB_DUAL+0x120&&rd(peb+0xa18,8)==USER_IMAGE_WIN_PEB_DUAL+0x310);
    assert(rd(peb+0xa30,8)==USER_IMAGE_WIN_DLL2&&rd(peb+0xa50,8)==USER_IMAGE_WIN_PEB_DUAL+0xb00);
    assert(!user_image_win_environment(&image,2,2,"x","x"));
    struct user_syscall_state calls;user_syscall_init(&calls,&image);
    /* 64 real TEB slots, all opaque values; allocation authority is
     * kernel-owned and independent of the static PE TLS vector. */
    const uint8_t *teb=lookup(USER_IMAGE_WIN_TEB,USER_IMAGE_PTE_NX|7);
    uint8_t *slots=(uint8_t *)lookup(USER_IMAGE_WIN_TLS_SLOTS,USER_IMAGE_PTE_NX|7);
    assert(rd(teb+0x60,8)==USER_IMAGE_WIN_PEB_DUAL);
    assert(!user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_GET,0,0)&&rd(teb+0x68,4)==87);
    assert(!user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_SET,0,1)&&rd(teb+0x68,4)==87);
    assert(!user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_FREE,64,0)&&rd(teb+0x68,4)==87);
    wr(slots,0xdeadbeef,8);
    assert(user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_ALLOC,0,0)==0&&!rd(slots,8));
    assert(!user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_GET,0,0)&&!rd(teb+0x68,4));
    assert(user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_SET,0,UINT64_MAX)==1&&rd(slots,8)==UINT64_MAX);
    assert(user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_GET,0,0)==UINT64_MAX&&!rd(teb+0x68,4));
    wr(slots,0x12345678,8);
    assert(user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_GET,0,0)==0x12345678);
    assert(user_win_thread_session_init(&tasks,&image));
    tasks.task[0].state=TASK_RUNNING;
    struct syscall_frame tf=tasks.task[0].frame;
    tf.rsp=image.stack_top-128;
    tf.rax=NINJA_SYS_WIN_EVENT_CREATE;tf.rcx=tf.rdx=tf.r8=tf.r9=0;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax);
    uint64_t auto_event=tf.rax;
    tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rcx=auto_event;tf.rdx=0;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==258);
    tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rdx=UINT32_MAX;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==UINT32_MAX&&rd(teb+0x68,4)==1131);
    tf.rax=NINJA_SYS_WIN_THREAD_CREATE;tf.rcx=tf.rdx=0;tf.r8=image.entry;tf.r9=0x1234;
    uint8_t *args=(uint8_t *)lookup(tf.rsp+40,USER_IMAGE_PTE_NX|7);
    uint8_t *out=(uint8_t *)lookup(image.stack_top-8,USER_IMAGE_PTE_NX|7);
    wr(args,4,8);wr(args+8,image.stack_top-8,8);
    assert(!user_tasks_call(&tasks,&tf)&&!tf.rax&&!tasks.win_thread_handle);
    wr(args,0,8);tf.rax=NINJA_SYS_WIN_THREAD_CREATE;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax&&rd(out,4)==3);
    uint64_t handle=tf.rax;
    assert(tasks.task[1].frame.rip==user_image_win_export(&image,"NinjaThreadStart"));
    const uint8_t *worker_teb=lookup(USER_IMAGE_WIN_TEB_WORKER,USER_IMAGE_PTE_NX|7);
    assert(rd(worker_teb+0x30,8)==USER_IMAGE_WIN_TEB_WORKER&&rd(worker_teb+0x40,8)==2&&rd(worker_teb+0x48,8)==3&&rd(worker_teb+0x60,8)==USER_IMAGE_WIN_PEB_DUAL);
    tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rcx=handle;tf.rdx=0;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==258);
    tf.rax=NINJA_SYS_WIN_THREAD_CODE;tf.rcx=handle;tf.rdx=image.stack_top-8;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1&&rd(out,4)==259);
    tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rcx=auto_event;tf.rdx=UINT32_MAX;
    assert(!user_tasks_call(&tasks,&tf)&&tasks.current==1&&tasks.wait_event_handle==auto_event);
    tf.rax=NINJA_SYS_GETTID;assert(!user_tasks_call(&tasks,&tf)&&tf.rax==3);
    tf.rax=NINJA_SYS_WIN_TLS_GET;tf.rcx=0;assert(!user_tasks_call(&tasks,&tf)&&!tf.rax);
    tf.rax=NINJA_SYS_WIN_TLS_SET;tf.rcx=0;tf.rdx=0x1234;assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1);
    tf.rax=NINJA_SYS_WIN_TLS_GET;tf.rcx=0;assert(!user_tasks_call(&tasks,&tf)&&tf.rax==0x1234);
    tf.rax=NINJA_SYS_WIN_CLOSE;tf.rcx=auto_event;
    assert(!user_tasks_call(&tasks,&tf)&&!tf.rax&&tasks.wait_event_handle==auto_event);
    tf.rax=NINJA_SYS_WIN_EVENT_SET;tf.rcx=auto_event;
    assert(!user_tasks_call(&tasks,&tf)&&!tf.rax&&tasks.current==0&&tasks.switches==2&&!tasks.wait_event_handle);
    tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rcx=auto_event;tf.rdx=0;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==258);
    tf.rax=NINJA_SYS_WIN_THREAD_CODE;tf.rcx=handle;tf.rdx=image.stack_top-8;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1&&rd(out,4)==259);
    tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rcx=handle;tf.rdx=UINT32_MAX;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1&&tasks.current==1&&tasks.switches==3);
    tf.rax=NINJA_SYS_WIN_THREAD_EXIT;tf.rcx=0x4e59;
    assert(!user_tasks_call(&tasks,&tf)&&!tf.rax&&tasks.current==0&&tasks.switches==4);
    tf.rax=NINJA_SYS_WIN_THREAD_CODE;tf.rcx=handle;tf.rdx=image.stack_top-8;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1&&rd(out,4)==0x4e59);
    tf.rax=NINJA_SYS_WIN_CLOSE;tf.rcx=handle;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1&&!tasks.win_thread_handle&&tasks.task[1].state==TASK_EMPTY);
    assert(!rd(worker_teb+0x30,8)&&rd(slots,8)==0x12345678);
    tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rcx=handle;tf.rdx=0;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==UINT32_MAX);
    tf.rax=NINJA_SYS_WIN_CLOSE;tf.rcx=auto_event;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1);
    tf.rax=NINJA_SYS_WIN_EVENT_SET;tf.rcx=auto_event;
    assert(!user_tasks_call(&tasks,&tf)&&!tf.rax&&rd(teb+0x68,4)==6);
    tf.rax=NINJA_SYS_WIN_EVENT_CREATE;tf.rcx=0;tf.rdx=tf.r8=1;tf.r9=1;
    assert(!user_tasks_call(&tasks,&tf)&&!tf.rax);
    tf.rax=NINJA_SYS_WIN_EVENT_CREATE;tf.r9=0;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax&&tf.rax!=auto_event);
    uint64_t manual_event=tf.rax;
    for(unsigned i=0;i<2;i++){
        tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rcx=manual_event;tf.rdx=0;
        assert(!user_tasks_call(&tasks,&tf)&&!tf.rax);
    }
    tf.rax=NINJA_SYS_WIN_EVENT_RESET;tf.rcx=manual_event;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1);
    tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rcx=manual_event;tf.rdx=0;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==258);
    tf.rax=NINJA_SYS_WIN_EVENT_SET;tf.rcx=manual_event;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1);
    tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rcx=manual_event;tf.rdx=10;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==UINT32_MAX);
    tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rcx=manual_event;tf.rdx=0;
    assert(!user_tasks_call(&tasks,&tf)&&!tf.rax);
    uint64_t event_handles[USER_WIN_EVENT_COUNT]={manual_event};
    for(unsigned i=1;i<USER_WIN_EVENT_COUNT;i++){
        tf.rax=NINJA_SYS_WIN_EVENT_CREATE;tf.rcx=tf.rdx=tf.r8=tf.r9=0;
        assert(!user_tasks_call(&tasks,&tf)&&tf.rax);event_handles[i]=tf.rax;
    }
    tf.rax=NINJA_SYS_WIN_EVENT_CREATE;
    assert(!user_tasks_call(&tasks,&tf)&&!tf.rax&&rd(teb+0x68,4)==8);
    for(unsigned i=0;i<USER_WIN_EVENT_COUNT;i++){
        tf.rax=NINJA_SYS_WIN_CLOSE;tf.rcx=event_handles[i];
        assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1);
        tf.rax=NINJA_SYS_WIN_CLOSE;assert(!user_tasks_call(&tasks,&tf)&&!tf.rax);
    }
    /* A worker exiting without signaling cannot deadlock the fixture. */
    tf.rax=NINJA_SYS_WIN_EVENT_CREATE;tf.rcx=tf.rdx=tf.r8=tf.r9=0;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax);auto_event=tf.rax;
    tf.rax=NINJA_SYS_WIN_THREAD_CREATE;tf.rcx=tf.rdx=0;tf.r8=image.entry;tf.r9=0;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax&&rd(out,4)==4);handle=tf.rax;
    tf.rax=NINJA_SYS_WIN_THREAD_WAIT;tf.rcx=auto_event;tf.rdx=UINT32_MAX;
    assert(!user_tasks_call(&tasks,&tf)&&tasks.current==1);
    tf.rax=NINJA_SYS_WIN_THREAD_EXIT;tf.rcx=7;
    assert(!user_tasks_call(&tasks,&tf)&&tf.rax==UINT32_MAX&&tasks.current==0&&rd(teb+0x68,4)==1131);
    tf.rax=NINJA_SYS_WIN_CLOSE;tf.rcx=handle;assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1);
    tf.rax=NINJA_SYS_WIN_CLOSE;tf.rcx=auto_event;assert(!user_tasks_call(&tasks,&tf)&&tf.rax==1);
    assert(user_image_stage_winapi_dual(&other,f,n,k,kn,nt,nn,&a)&&
           user_image_win_environment(&other,3,3,"C:\\Ninja","other"));
    /* Identical virtual heap handles/addresses never share backing RAM. */
    uint64_t first_heap=user_image_process_heap_call(&image,NINJA_SYS_WIN_HEAP_ALLOC,USER_IMAGE_WIN_HEAP_HANDLE,0,4,0);
    uint64_t second_heap=user_image_process_heap_call(&other,NINJA_SYS_WIN_HEAP_ALLOC,USER_IMAGE_WIN_HEAP_HANDLE,0,4,0);
    assert(first_heap&&first_heap==second_heap);
    *(uint8_t *)lookup(first_heap,USER_IMAGE_PTE_NX|7)=0xa5;
    const uint8_t *other_heap_alias;uint64_t other_pte;
    assert(user_image_lookup(&other,second_heap,&other_pte,&other_heap_alias)&&!other_heap_alias[0]);
    assert(user_image_process_heap_call(&image,NINJA_SYS_WIN_HEAP_FREE,USER_IMAGE_WIN_HEAP_HANDLE,0,first_heap,0)==1);
    assert(user_image_process_heap_call(&other,NINJA_SYS_WIN_HEAP_FREE,USER_IMAGE_WIN_HEAP_HANDLE,0,second_heap,0)==1);
    struct user_syscall_state second;user_syscall_init(&second,&other);
    assert(user_win_tls_call(&second,NINJA_SYS_WIN_TLS_ALLOC,0,0)==0);
    assert(!user_win_tls_call(&second,NINJA_SYS_WIN_TLS_GET,0,0));
    assert(user_win_tls_call(&second,NINJA_SYS_WIN_TLS_SET,0,42)==1);
    assert(user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_GET,0,0)==0x12345678);
    assert(user_win_tls_call(&second,NINJA_SYS_WIN_TLS_FREE,0,0)==1&&user_image_discard(&other));
    for(unsigned i=1;i<USER_IMAGE_WIN_TLS_COUNT;i++)assert(user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_ALLOC,0,0)==i);
    assert(image.win_tls_allocated==UINT64_MAX);
    assert(user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_ALLOC,0,0)==UINT32_MAX&&rd(teb+0x68,4)==8);
    assert(!user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_GET,UINT64_MAX,0)&&rd(teb+0x68,4)==87);
    for(unsigned i=0;i<USER_IMAGE_WIN_TLS_COUNT;i++){
        assert(user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_SET,i,(uint64_t)i+1)==1);
        assert(rd(slots+8*i,8)==i+1);
        assert(user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_FREE,i,0)==1&&!rd(slots+8*i,8));
        assert(!user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_FREE,i,0));
    }
    assert(!image.win_tls_allocated&&user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_ALLOC,0,0)==0);
    assert(!user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_GET,0,0)&&!rd(teb+0x68,4));
    assert(user_win_tls_call(&calls,NINJA_SYS_WIN_TLS_FREE,0,0)==1&&!image.win_tls_allocated);
    uint64_t addr=image.stack_top-256;
    uint8_t *scratch=(uint8_t *)lookup(addr,USER_IMAGE_PTE_NX|7);
    const char mod[]="NTDLL.DLL",sym[]="RtlInitUnicodeString";
    for(unsigned i=0;i<sizeof(mod);i++)scratch[i*2]=(uint8_t)mod[i];
    memcpy(scratch+32,sym,sizeof(sym));
    assert(user_win_module_call(&calls,NINJA_SYS_WIN_MODULE,addr,0)==USER_IMAGE_WIN_DLL2);
    uint64_t target=USER_IMAGE_WIN_DLL2+fixture_export(nt,ne,sym);
    assert(user_win_module_call(&calls,NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL2,addr+32)==target);
    wr((uint8_t *)peb+0xa30,0,8); /* writable PEB is not authoritative */
    assert(user_win_module_call(&calls,NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL2,addr+32)==target);
    assert(!user_win_module_call(&calls,NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL2,1));
    assert(user_win_module_call(&calls,NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL2,7)==target);
    assert(user_win_module_call(&calls,NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL2,8)==move_target);
    assert(!user_win_module_call(&calls,NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL2,9));
    unsigned kbase=rd(k+ke+16,4);
    assert(user_win_module_call(&calls,NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL,kbase)==USER_IMAGE_WIN_DLL+rd(k+file_rva(k,rd(k+ke+28,4)),4));
    assert(!user_win_module_call(&calls,NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL,addr+32));
    memcpy(scratch+32,"RtlMoveMemory",sizeof("RtlMoveMemory"));
    assert(user_win_module_call(&calls,NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL,addr+32)==move_target);
    assert(user_win_module_call(&calls,NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL2,addr+32)==move_target);
    /* Locate actual ordinal of the forwarder from its linked EAT. */
    size_t keat=file_rva(k,rd(k+ke+28,4));
    unsigned forward_ordinal=0;
    for(unsigned i=0;i<rd(k+ke+20,4);i++)if(rd(k+keat+4*i,4)==forward_rva)forward_ordinal=kbase+i;
    assert(forward_ordinal&&user_win_module_call(&calls,NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL,forward_ordinal)==move_target);
    assert(!user_win_module_call(&calls,NINJA_SYS_WIN_MODULE,USER_IMAGE_LIMIT,0));
#define MC(op,a,b,c) user_win_module_call_ex(&calls,(op),(a),(b),(c),USER_IMAGE_WIN_TEB)
    /* Resident module references are kernel-owned, never based on PEB
     * mutation. Check mixed case, full path, independent references. */
    memcpy(scratch+32,"KERNEL32.DLL",sizeof("KERNEL32.DLL"));
    assert(MC(NINJA_SYS_WIN_MODULE_A,addr+32,0,0)==USER_IMAGE_WIN_DLL);
    assert(MC(NINJA_SYS_WIN_LOAD_A,addr+32,0,0)==USER_IMAGE_WIN_DLL&&image.win_module_refs[0]==1);
    assert(MC(NINJA_SYS_WIN_LOAD_A,addr+32,0,0)==USER_IMAGE_WIN_DLL&&image.win_module_refs[0]==2);
    assert(MC(NINJA_SYS_WIN_LOAD_W,addr,0,0)==USER_IMAGE_WIN_DLL2&&image.win_module_refs[1]==1);
    memcpy(scratch+32,"c:\\ninja\\ntdll.dll",sizeof("c:\\ninja\\ntdll.dll"));
    assert(MC(NINJA_SYS_WIN_MODULE_A,addr+32,0,0)==USER_IMAGE_WIN_DLL2);
    memcpy(scratch+32,"c:\\other\\ntdll.dll",sizeof("c:\\other\\ntdll.dll"));
    assert(!MC(NINJA_SYS_WIN_LOAD_A,addr+32,0,0)&&rd(teb+0x68,4)==126);
    assert(!MC(NINJA_SYS_WIN_LOAD_A,0,0,0)&&rd(teb+0x68,4)==87);
    assert(!MC(NINJA_SYS_WIN_LOAD_W,USER_IMAGE_LIMIT,0,0)&&rd(teb+0x68,4)==998);
    assert(MC(NINJA_SYS_WIN_MODULE_A,0,0,0)==USER_IMAGE_BASE);
    const char expected[]="C:\\Ninja\\ntdll.dll";
    memset(scratch+64,0xa5,128);
    assert(MC(NINJA_SYS_WIN_MODULE_FILENAME_W,USER_IMAGE_WIN_DLL2,addr+64,64)==sizeof(expected)-1);
    for(unsigned i=0;i<sizeof(expected);i++)assert(rd(scratch+64+2*i,2)==(uint8_t)expected[i]);
    assert(scratch[64+2*sizeof(expected)]==0xa5);
    assert(MC(NINJA_SYS_WIN_MODULE_FILENAME_A,0,addr+64,128)==strlen(image.win_image_path)&&!strcmp((char *)scratch+64,image.win_image_path));
    assert(MC(NINJA_SYS_WIN_MODULE_FILENAME_W,USER_IMAGE_WIN_DLL2,addr+64,2)==2&&rd(scratch+64,2)=='C'&&!rd(scratch+66,2)&&rd(teb+0x68,4)==122);
    assert(!MC(NINJA_SYS_WIN_MODULE_FILENAME_A,0,addr+64,0)&&rd(teb+0x68,4)==122);
    assert(!MC(NINJA_SYS_WIN_MODULE_FILENAME_A,1,addr+64,64)&&rd(teb+0x68,4)==6);
    assert(!MC(NINJA_SYS_WIN_MODULE_FILENAME_A,0,USER_IMAGE_BASE,64)&&rd(teb+0x68,4)==998);
    assert(!MC(NINJA_SYS_WIN_MODULE_FILENAME_W,0,image.stack_top-2,64)&&rd(teb+0x68,4)==998);
    assert(MC(NINJA_SYS_WIN_FREE_LIBRARY,USER_IMAGE_WIN_DLL,0,0)==1&&image.win_module_refs[0]==1);
    assert(MC(NINJA_SYS_WIN_FREE_LIBRARY,USER_IMAGE_WIN_DLL,0,0)==1&&!image.win_module_refs[0]);
    assert(!MC(NINJA_SYS_WIN_FREE_LIBRARY,USER_IMAGE_WIN_DLL,0,0)&&rd(teb+0x68,4)==6);
    assert(MC(NINJA_SYS_WIN_FREE_LIBRARY,USER_IMAGE_WIN_DLL2,0,0)==1&&!image.win_module_refs[1]);
    assert(MC(NINJA_SYS_WIN_PROC,USER_IMAGE_WIN_DLL2,7,0)==target);
#undef MC
    assert(user_image_discard(&image));
    for(unsigned i=0;i<frames;i++){
        reset(i);assert(!user_image_stage_winapi_dual(&image,f,n,k,kn,nt,nn,&a));
        assert(!image.count&&!image.ready);
    }
    /* Same validated export can be imported by name or ordinal.
     * Wrong ordinal, reserved bits, mismatched IAT and duplicate aliases refuse. */
    size_t nlookup=file_rva(f,rd(f+desc+20,4)),niat=file_rva(f,nslot);
    uint64_t ordinal=UINT64_C(0x8000000000000007);
    memcpy(bad,f,n);wr(bad+nlookup,ordinal,8);wr(bad+niat,ordinal,8);
    reset(N);assert(user_image_stage_winapi_dual(&image,bad,n,k,kn,nt,nn,&a));assert(user_image_discard(&image));
    for(unsigned i=0;i<3;i++){
        static const uint64_t wrong[]={UINT64_C(0x8000000000000006),UINT64_C(0x8000000000000009),UINT64_C(0x8000000000010007)};
        memcpy(bad,f,n);wr(bad+nlookup,wrong[i],8);wr(bad+niat,wrong[i],8);
        reset(N);assert(!user_image_stage_winapi_dual(&image,bad,n,k,kn,nt,nn,&a)&&!pool.calls);
    }
    memcpy(bad,f,n);wr(bad+nlookup,ordinal,8);wr(bad+niat,ordinal+1,8);
    reset(N);assert(!user_image_stage_winapi_dual(&image,bad,n,k,kn,nt,nn,&a)&&!pool.calls);
    /* Force a static ordinal import of the forwarded export as well. */
    memcpy(bad,f,n);
    size_t forward_iat=file_rva(f,kslot+8*forward_slot);
    wr(bad+kl+8*forward_slot,UINT64_C(0x8000000000000000)|forward_ordinal,8);
    wr(bad+forward_iat,UINT64_C(0x8000000000000000)|forward_ordinal,8);
    reset(N);assert(user_image_stage_winapi_dual(&image,bad,n,k,kn,nt,nn,&a));
    assert(rd(lookup(USER_IMAGE_BASE+kslot+8*forward_slot,USER_IMAGE_PTE_NX|5),8)==move_target);
    assert(user_image_discard(&image));
    uint8_t *kbad=malloc(kn);assert(kbad);
    /* A nonempty dependency is validated before mapping: reject self
     * cycles, bad thunks, bound imports, and aliasing export metadata. */
#define BAD_DEP(off,value,width) do { memcpy(kbad,k,kn);wr(kbad+(off),(value),(width));reset(N); \
    assert(!user_image_stage_winapi_dual(&image,f,n,kbad,kn,nt,nn,&a)&&!pool.calls); } while(0)
    /* Reject unknown targets, cycle/ordinal syntax, missing terminator,
     * and trying to turn the reviewed forwarder into a direct code RVA. */
    size_t ff=file_rva(k,forward_rva);
    BAD_DEP(ff,'X',1);
    BAD_DEP(ff+6,'#',1);
    BAD_DEP(ff+sizeof("ntdll.RtlMoveMemory")-1,'X',1);
    BAD_DEP(keat+4*(forward_ordinal-kbase),fixture_export(k,ke,"GetCurrentProcessId"),4);
    BAD_DEP(keat+4*(forward_ordinal-kbase),rd(k+ko+112,4),4);
    BAD_DEP(kdesc+4,1,4);
    BAD_DEP(kdesc+20,1,4);
    BAD_DEP(kdesc+16,rd(k+ko+112,4),4);
    BAD_DEP(file_rva(k,kiat),0,8);
    BAD_DEP(file_rva(k,kilt),0,8);
    BAD_DEP(ko+116+12*8,8,4);
    memcpy(kbad,k,kn);
    memcpy(kbad+file_rva(k,rd(k+kdesc+12,4)),"kernel32.dll",13);
    reset(N);assert(!user_image_stage_winapi_dual(&image,f,n,kbad,kn,nt,nn,&a)&&!pool.calls);
#undef BAD_DEP
    free(kbad);
    uint8_t *dbad=malloc(nn);assert(dbad);
    const uint64_t bad_entry[]={16,nrw,rd(nt+no+112,4),rd(nt+no+56,4)};
    for(unsigned i=0;i<sizeof(bad_entry)/sizeof(bad_entry[0]);i++){
        memcpy(dbad,nt,nn);wr(dbad+no+16,bad_entry[i],4);
        reset(N);assert(!user_image_stage_winapi_dual(&image,f,n,k,kn,dbad,nn,&a)&&!pool.calls);
    }
    memcpy(dbad,nt,nn);wr(dbad+nt_reloc+8,0x3000,2);
    reset(N);assert(!user_image_stage_winapi_dual(&image,f,n,k,kn,dbad,nn,&a)&&!pool.calls);
    memcpy(dbad,nt,nn);wr(dbad+file_rva(nt,nrw),0,8);
    reset(N);assert(!user_image_stage_winapi_dual(&image,f,n,k,kn,dbad,nn,&a)&&!pool.calls);
    memcpy(dbad,nt,nn);wr(dbad+nt_reloc,rd(nt+no+112,4)&~UINT64_C(4095),4);
    reset(N);assert(!user_image_stage_winapi_dual(&image,f,n,k,kn,dbad,nn,&a)&&!pool.calls);
    free(dbad);
    /* Descriptor order is not significant. */
    reset(N);memcpy(bad,f,n);memcpy(bad+desc,f+desc+20,20);memcpy(bad+desc+20,f+desc,20);
    assert(user_image_stage_winapi_dual(&image,bad,n,k,kn,nt,nn,&a));assert(user_image_discard(&image));
#define BAD_DUAL(off,value,width) do { memcpy(bad,f,n);wr(bad+(off),(value),(width));reset(N); \
    assert(!user_image_stage_winapi_dual(&image,bad,n,k,kn,nt,nn,&a)&&!pool.calls); } while(0)
    BAD_DUAL(desc+40,1,4); /* Missing terminator. */
    BAD_DUAL(desc+36,kslot,4); /* Aliased IAT. */
    BAD_DUAL(desc+20,rd(f+desc,4),4); /* Aliased lookup. */
    BAD_DUAL(desc+32,rd(f+desc+12,4),4); /* Repeated module. */
    BAD_DUAL(desc+24,1,4); /* Bound descriptor. */
    BAD_DUAL(eo+116+12*8,8,4); /* Inexact IAT directory. */
    if(tls_r){
        uint64_t pref=rd(f+eo+24,8);
        BAD_DUAL(eo+116+9*8,39,4);
        BAD_DUAL(tls_file+8,rd(f+tls_file,8),8);
        BAD_DUAL(tls_file+16,pref+tls_r,8);
        BAD_DUAL(tls_file+24,pref+tls_r,8);
        BAD_DUAL(tls_file+32,USER_IMAGE_WIN_TLS_MAX,4);
        BAD_DUAL(tls_file+36,1,4);
        BAD_DUAL(file_rva(f,tls_vector),pref+tls_r,8);
        BAD_DUAL(file_rva(f,tls_vector)+8,pref+tls_r,8);
        /* Strip one real required DIR64 entry while leaving all others. */
        for(unsigned at=0;at<reloc_size;){
            uint64_t page=rd(f+reloc_file+at,4),size=rd(f+reloc_file+at+4,4);
            for(unsigned j=8;j<size;j+=2){
                unsigned item=rd(f+reloc_file+at+j,2);
                if((item>>12)==10&&page+(item&4095)==tls_r)
                    BAD_DUAL(reloc_file+at+j,0,2);
            }
            at+=size;
        }
    }
    if(reloc){
        BAD_DUAL(reloc_file+8,0x3000,2); /* Unsupported type. */
        BAD_DUAL(file_rva(f,first_target),0,8); /* Out-of-image pointer. */
        BAD_DUAL(reloc_file,kslot&~UINT64_C(4095),4); /* RO import page. */
        BAD_DUAL(reloc_file+8,0xa000|(kslot&4095),2);
    }
#undef BAD_DUAL
    reset(N);assert(!user_image_stage_winapi_pair(&image,f,n,k,kn,&a)&&!pool.calls);
    reset(N);assert(!user_image_stage_winapi_dual(&image,f,n,k,kn,k,kn,&a)&&!pool.calls);
    free(k);free(nt);puts("PASS: PE dependency IAT, real RX export forwarder, static/dynamic TLS, process heap, cooperative thread and event lifecycle, resident module references and filenames, relocation and rollback");return 0;
}
int main(int argc,char **argv){
    assert((argc==5&&!strcmp(argv[2],"windows-dual"))||argc==2||(argc==3&&(!strcmp(argv[2],"sdk-rodata")||!strcmp(argv[2],"windows-pe")||!strcmp(argv[2],"windows-reloc")))||
           (argc==4&&(!strcmp(argv[2],"windows-pair")||!strcmp(argv[2],"windows-api")||!strcmp(argv[2],"windows-lifecycle")||!strcmp(argv[2],"windows-disk")||!strcmp(argv[2],"windows-driver"))));
    const int windows_pe=argc==3&&!strcmp(argv[2],"windows-pe");
    const int sdk_ro=argc==3&&!windows_pe;
    FILE *in=fopen(argv[1],"rb");assert(in);
    assert(!fseek(in,0,SEEK_END));long len=ftell(in);assert(len>0&&len<1000000);
    rewind(in);size_t n=(size_t)len;uint8_t *f=malloc(n),*bad=malloc(n);assert(f&&bad);
    assert(fread(f,1,n,in)==n);fclose(in);
    if(argc==5){int result=test_windows_dual(f,bad,n,argv[3],argv[4]);free(f);free(bad);return result;}
    if(argc==4&&!strcmp(argv[2],"windows-driver")){int result=test_windows_driver(f,bad,n,argv[3]);free(f);free(bad);return result;}
    if(argc==4){int result=test_windows_pair(f,bad,n,argv[3],(!strcmp(argv[2],"windows-lifecycle")?2:!strcmp(argv[2],"windows-disk")?3:!strcmp(argv[2],"windows-api")));free(f);free(bad);return result;}
    if(argc==3&&!strcmp(argv[2],"windows-reloc")){int result=test_windows_reloc(f,bad,n);free(f);free(bad);return result;}
    if(windows_pe){int result=test_windows_pe(f,bad,n);free(f);free(bad);return result;}
    reset(N);assert(user_image_stage(&image,f,n,&a));unsigned frames=image.count;
    assert(image.entry==USER_IMAGE_BASE&&image.stack_top==USER_IMAGE_LIMIT);
    assert(lookup(image.entry,5)[0]==0x90);
    /* Additional SDK text must stay RX and never displace legacy data. */
    const size_t sdk_ph=(size_t)rd(f+32,8)+4*56;
    assert(rd(f+56,2)==(uint64_t)(sdk_ro?7:5)&&rd(f+sdk_ph,4)==1&&rd(f+sdk_ph+4,4)==5);
    const uint64_t sdk_va=rd(f+sdk_ph+16,8);
    assert(sdk_va>=USER_IMAGE_BASE+5*4096);
    assert(lookup(sdk_va,5)[0]==f[rd(f+sdk_ph+8,8)]);
    const size_t sdk_ro_ph=sdk_ph+56;
    if(sdk_ro){
        assert(rd(f+sdk_ro_ph,4)==1&&rd(f+sdk_ro_ph+4,4)==4);
        const uint64_t va=rd(f+sdk_ro_ph+16,8), off=rd(f+sdk_ro_ph+8,8);
        const uint64_t size=rd(f+sdk_ro_ph+32,8), mem=rd(f+sdk_ro_ph+40,8);
        assert(va>=sdk_va+rd(f+sdk_ph+40,8)&&va%4096==0);
        assert(size>0&&size<=mem&&off<=n&&size<=n-off);
        for(uint64_t at=0;at<mem;at+=4096){
            const uint8_t *page=lookup(va+at,USER_IMAGE_PTE_NX|5);
            const uint64_t bytes=at>=size?0:(size-at>4096?4096:size-at);
            assert(!memcmp(page,f+off+(at<size?at:size),(size_t)bytes));
            for(uint64_t i=bytes;i<4096;i++)assert(!page[i]);
        }
        struct user_syscall_state ro_calls;
        user_syscall_init(&ro_calls,&image);
        assert(user_syscall_dispatch(&ro_calls,NINJA_SYS_WRITE,1,va,1)==1);
        assert(user_syscall_dispatch(&ro_calls,NINJA_SYS_READ,0,va,1)==-NINJA_EFAULT);
        assert(!ro_calls.consumed);
        puts("PASS: isolated multi-page upstream constants mapped read-only/NX");
        const size_t data_ph=sdk_ro_ph+56;
        assert(rd(f+data_ph,4)==1&&rd(f+data_ph+4,4)==6);
        const uint64_t dva=rd(f+data_ph+16,8), doff=rd(f+data_ph+8,8);
        const uint64_t dsize=rd(f+data_ph+32,8), dmem=rd(f+data_ph+40,8);
        assert(dva>=va+mem&&dva%4096==0&&dmem>0);
        assert(dsize<=dmem&&doff<=n&&dsize<=n-doff);
        for(uint64_t at=0;at<dmem;at+=4096){
            const uint8_t *page=lookup(dva+at,USER_IMAGE_PTE_NX|7);
            const uint64_t bytes=at>=dsize?0:(dsize-at>4096?4096:dsize-at);
            assert(!memcmp(page,f+doff+(at<dsize?at:dsize),(size_t)bytes));
            for(uint64_t i=bytes;i<4096;i++)assert(!page[i]);
        }
        puts("PASS: isolated upstream writable data and zero-filled BSS mapped RW/NX");
    }
    assert(!memcmp(lookup(USER_IMAGE_BASE+4096,USER_IMAGE_PTE_NX|5),"NINJA-USER",10));
    const uint8_t *data=lookup(USER_IMAGE_BASE+8192,USER_IMAGE_PTE_NX|7);
    assert(rd(data,8)==UINT64_C(0x1122334455667788));for(unsigned i=8;i<4096;i++)assert(!data[i]);
    for(unsigned p=3;p<=4;p++)for(unsigned i=0;i<4096;i++)
        assert(!lookup(USER_IMAGE_BASE+p*4096,USER_IMAGE_PTE_NX|7)[i]);
    for(unsigned p=1;p<=USER_IMAGE_STACK_PAGES;p++)
        for(unsigned i=0;i<4096;i++)assert(!lookup(USER_IMAGE_LIMIT-p*4096,USER_IMAGE_PTE_NX|7)[i]);
    uint64_t pte=0;const uint8_t *bytes=0;
    assert(!user_image_lookup(&image,0x100000,&pte,&bytes));
    assert(!user_image_lookup(&image,USER_IMAGE_LIMIT,&pte,&bytes));
    assert(!user_image_lookup(&image,USER_IMAGE_LIMIT-5*4096,&pte,&bytes));
    assert(!user_image_lookup(&image,UINT64_C(0xffff800000000000),&pte,&bytes));
    uint64_t *root=(uint64_t *)image.frames[0].bytes;
    for(unsigned i=0;i<512;i++)assert((i==32)==!!root[i]);
    /* Hardware may set the accessed bit on a branch. Inspection still works. */
    root[32]|=0x20;
    assert(lookup(image.entry,5)[0]==0x90);
    struct user_syscall_state sc;
    user_syscall_init(&sc,&image);
    #define CALL(n,a,b,c) user_syscall_dispatch(&sc,(n),(a),(b),(c))
    const uint64_t ro=USER_IMAGE_BASE+4096, rw=USER_IMAGE_BASE+8192;
    assert(CALL(NINJA_SYS_VERSION,0,0,0)==NINJA_ABI_VERSION);
    assert(CALL(UINT64_MAX,0,0,0)==-NINJA_ENOSYS);
    assert(CALL(NINJA_SYS_WRITE,0,ro,10)==-NINJA_EBADF);
    assert(CALL(NINJA_SYS_READ,1,rw,10)==-NINJA_EBADF);
    assert(CALL(NINJA_SYS_WRITE,1,ro,UINT64_MAX)==-NINJA_EINVAL);
    assert(CALL(NINJA_SYS_WRITE,1,UINT64_MAX,2)==-NINJA_EFAULT);
    assert(CALL(NINJA_SYS_WRITE,1,0x100000,1)==-NINJA_EFAULT);
    assert(CALL(NINJA_SYS_WRITE,1,USER_IMAGE_LIMIT-2,3)==-NINJA_EFAULT);
    assert(CALL(NINJA_SYS_WRITE,1,USER_IMAGE_LIMIT-5*4096,1)==-NINJA_EFAULT);
    assert(CALL(NINJA_SYS_WRITE,1,0,0)==0);
    assert(!sc.written);
    assert(CALL(NINJA_SYS_WRITE,1,ro,10)==10);
    assert(!memcmp(sc.stream,"NINJA-USER",10));
    assert(CALL(NINJA_SYS_READ,0,ro,10)==-NINJA_EFAULT);
    assert(!sc.consumed);
    const uint8_t *tail=lookup(USER_IMAGE_LIMIT-2,USER_IMAGE_PTE_NX|7);
    assert(CALL(NINJA_SYS_READ,0,USER_IMAGE_LIMIT-2,10)==-NINJA_EFAULT);
    assert(!tail[0]&&!tail[1]&&!sc.consumed);
    const uint64_t cross=rw+4096-5;
    assert(CALL(NINJA_SYS_READ,0,cross,10)==10);
    assert(!memcmp(lookup(cross,USER_IMAGE_PTE_NX|7),"NINJA",5));
    assert(!memcmp(lookup(cross+5,USER_IMAGE_PTE_NX|7),"-USER",5));
    assert(CALL(NINJA_SYS_READ,0,0,10)==0); /* EOF */
    assert(CALL(NINJA_SYS_INFO,rw,23,0)==-NINJA_EINVAL);
    assert(CALL(NINJA_SYS_INFO,ro,24,0)==-NINJA_EFAULT);
    assert(CALL(NINJA_SYS_INFO,USER_IMAGE_LIMIT-2,24,0)==-NINJA_EFAULT);
    assert(!tail[0]&&!tail[1]);
    assert(CALL(NINJA_SYS_INFO,rw+4096-8,24,0)==24);
    assert(rd(lookup(rw+4096-8,USER_IMAGE_PTE_NX|7),8)==NINJA_ABI_VERSION);
    assert(rd(lookup(rw+4096,USER_IMAGE_PTE_NX|7),8)==NINJA_IO_LIMIT);
    assert(rd(lookup(rw+4104,USER_IMAGE_PTE_NX|7),8)==NINJA_FEATURE_TEST_STREAM);
    assert(CALL(NINJA_SYS_WRITE,1,rw,246)==246);
    assert(CALL(NINJA_SYS_WRITE,1,rw,1)==-NINJA_ENOSPC);
    assert(sc.written==256);
    assert(CALL(NINJA_SYS_EXIT,42,0,0)==0&&sc.exited&&sc.exit_status==42);
    assert(CALL(NINJA_SYS_VERSION,0,0,0)==-NINJA_EINVAL);
    user_syscall_init(&sc,&image);
    assert(!sc.written&&!sc.consumed&&!sc.exited&&!sc.calls);
    for(unsigned i=0;i<NINJA_IO_LIMIT;i++)assert(!sc.stream[i]);
    #undef CALL
    puts("PASS: syscall ABI, bounded stream, checked cross-page copies, no partial writes, errors and exit");
    assert(!user_image_stage(&image,f,n,&a));
    assert(user_image_stage(&other,f,n,&a));
    struct user_files files,unrelated;
    user_files_init(&files,&image);user_files_init(&unrelated,&other);
    struct user_syscall_state peer;
    user_syscall_init(&peer,&other);
    assert(!user_syscall_bind_files(&peer,&files));
    assert(user_syscall_bind_files(&peer,&unrelated));
    assert(user_syscall_bind_files(&sc,&files));
    assert(!user_syscall_bind_files(&sc,&unrelated));
    #define FILECALL(n,a,b,c) user_syscall_dispatch(&sc,(n),(a),(b),(c))
    uint64_t path=rw+64;
    memcpy((void *)lookup(path,USER_IMAGE_PTE_NX|7),"/boot/abi",9);
    assert(FILECALL(NINJA_SYS_OPEN,path,9,NINJA_OPEN_WRITE)==-NINJA_EACCES);
    assert(FILECALL(NINJA_SYS_OPEN,path,8,NINJA_OPEN_READ)==-NINJA_ENOENT);
    assert(FILECALL(NINJA_SYS_OPEN,USER_IMAGE_LIMIT-2,9,NINJA_OPEN_READ)==-NINJA_EFAULT);
    int64_t fd=FILECALL(NINJA_SYS_OPEN,path,9,NINJA_OPEN_READ);
    assert(fd==2);
    assert(user_syscall_dispatch(&peer,NINJA_SYS_READ,fd,rw,1)==-NINJA_EBADF);
    assert(FILECALL(NINJA_SYS_READ,fd,ro,10)==-NINJA_EFAULT);
    assert(FILECALL(NINJA_SYS_READ,fd,cross,10)==10);
    assert(!memcmp(lookup(cross,USER_IMAGE_PTE_NX|7),"NINJA",5));
    assert(!memcmp(lookup(cross+5,USER_IMAGE_PTE_NX|7),"-FILE",5));
    assert(FILECALL(NINJA_SYS_READ,fd,0,10)==0);
    assert(FILECALL(NINJA_SYS_SEEK,fd,11,0)==-NINJA_EINVAL);
    assert(FILECALL(NINJA_SYS_SEEK,fd,(uint64_t)-4,2)==6);
    assert(FILECALL(NINJA_SYS_SEEK,fd,(uint64_t)-2,1)==4);
    assert(FILECALL(NINJA_SYS_SEEK,fd,2,1)==6);
    assert(FILECALL(NINJA_SYS_SEEK,fd,UINT64_C(1)<<63,1)==-NINJA_EINVAL);
    assert(FILECALL(NINJA_SYS_SEEK,fd,UINT64_MAX,0)==-NINJA_EINVAL);
    assert(FILECALL(NINJA_SYS_SEEK,fd,0,3)==-NINJA_EINVAL);
    assert(FILECALL(NINJA_SYS_SEEK,fd,0,1)==6);
    assert(FILECALL(NINJA_SYS_SEEK,fd,0,0)==0);
    assert(FILECALL(NINJA_SYS_FSTAT,fd,ro,NINJA_FILE_STAT_SIZE)==-NINJA_EFAULT);
    assert(FILECALL(NINJA_SYS_FSTAT,fd,rw+256,NINJA_FILE_STAT_SIZE)==16);
    assert(rd(lookup(rw+256,USER_IMAGE_PTE_NX|7),8)==10);
    assert(FILECALL(NINJA_SYS_CLOSE,fd,0,0)==0);
    assert(FILECALL(NINJA_SYS_READ,fd,rw,1)==-NINJA_EBADF);
    memcpy((void *)lookup(path,USER_IMAGE_PTE_NX|7),"/tmp/runtime",12);
    fd=FILECALL(NINJA_SYS_OPEN,path,12,3);assert(fd==3);
    assert(FILECALL(NINJA_SYS_READ,fd,rw,1)==0);
    assert(FILECALL(NINJA_SYS_WRITE,fd,USER_IMAGE_LIMIT-2,10)==-NINJA_EFAULT&&!files.length);
    assert(FILECALL(NINJA_SYS_WRITE,fd,ro,10)==10&&files.length==10);
    assert(FILECALL(NINJA_SYS_SEEK,fd,0,0)==0);
    assert(FILECALL(NINJA_SYS_READ,fd,rw+128,10)==10);
    assert(!memcmp(lookup(rw+128,USER_IMAGE_PTE_NX|7),"NINJA-USER",10));
    int64_t fd2=FILECALL(NINJA_SYS_OPEN,path,12,1);assert(fd2==4);
    assert(FILECALL(NINJA_SYS_WRITE,fd2,ro,1)==-NINJA_EACCES);
    assert(FILECALL(NINJA_SYS_READ,fd2,rw+128,1)==1); /* independent offset */
    assert(FILECALL(NINJA_SYS_OPEN,path,12,3)==5);
    assert(FILECALL(NINJA_SYS_OPEN,path,12,3)==6);
    assert(FILECALL(NINJA_SYS_OPEN,path,12,3)==-NINJA_EMFILE);
    assert(FILECALL(NINJA_SYS_SEEK,fd,0,0)==0);
    assert(FILECALL(NINJA_SYS_WRITE,fd,rw,256)==256);
    assert(FILECALL(NINJA_SYS_WRITE,fd,rw,256)==256&&files.length==512);
    assert(FILECALL(NINJA_SYS_WRITE,fd,ro,1)==-NINJA_ENOSPC&&files.length==512);
    assert(FILECALL(NINJA_SYS_CLOSE,fd,0,0)==0);
    assert(FILECALL(NINJA_SYS_OPEN,path,12,3)==7);
    assert(FILECALL(NINJA_SYS_SEEK,fd,0,0)==-NINJA_EBADF);
    /* No truncation on invalid rights or exhausted handle table. */
    assert(FILECALL(NINJA_SYS_OPEN,path,12,NINJA_OPEN_READ|NINJA_OPEN_TRUNC)==-NINJA_EINVAL);
    assert(FILECALL(NINJA_SYS_OPEN,path,12,NINJA_OPEN_WRITE|NINJA_OPEN_TRUNC)==-NINJA_EMFILE);
    assert(files.length==512);
    assert(FILECALL(NINJA_SYS_SEEK,7,400,0)==400);
    assert(FILECALL(NINJA_SYS_CLOSE,5,0,0)==0);
    assert(FILECALL(NINJA_SYS_CLOSE,6,0,0)==0);
    assert(FILECALL(NINJA_SYS_OPEN,path,12,3|NINJA_OPEN_TRUNC)==8);
    assert(!files.length);
    for(unsigned i=0;i<USER_FILE_CAPACITY;i++)assert(!files.ram[i]);
    /* A descriptor beyond the new end stays there, observes EOF, and can
       create a zero-filled gap; failed and zero-length writes do not extend. */
    assert(FILECALL(NINJA_SYS_SEEK,7,0,1)==400);
    assert(FILECALL(NINJA_SYS_READ,7,rw,1)==0);
    assert(FILECALL(NINJA_SYS_WRITE,7,0,0)==0&&!files.length);
    assert(FILECALL(NINJA_SYS_WRITE,7,USER_IMAGE_LIMIT-1,2)==-NINJA_EFAULT&&!files.length);
    assert(FILECALL(NINJA_SYS_WRITE,7,ro,1)==1&&files.length==401);
    for(unsigned i=0;i<400;i++)assert(!files.ram[i]);
    assert(files.ram[400]=='N');
    assert(FILECALL(NINJA_SYS_OPEN,path,12,3|NINJA_OPEN_APPEND)==9);
    assert(FILECALL(NINJA_SYS_SEEK,9,0,0)==0);
    assert(FILECALL(NINJA_SYS_WRITE,9,USER_IMAGE_LIMIT-1,2)==-NINJA_EFAULT);
    assert(FILECALL(NINJA_SYS_SEEK,9,0,1)==0&&files.length==401);
    assert(FILECALL(NINJA_SYS_WRITE,9,ro+1,1)==1&&files.length==402);
    assert(files.ram[401]=='I');
    assert(FILECALL(NINJA_SYS_SEEK,9,0,0)==0);
    assert(FILECALL(NINJA_SYS_WRITE,9,ro+2,1)==1&&files.length==403);
    assert(files.ram[402]=='N');
    assert(FILECALL(NINJA_SYS_SEEK,9,513,0)==-NINJA_EINVAL);
    assert(FILECALL(NINJA_SYS_FSTAT,9,rw+256,NINJA_FILE_STAT_SIZE)==16);
    assert(rd(lookup(rw+256,USER_IMAGE_PTE_NX|7),8)==403);
    assert(rd(lookup(rw+264,USER_IMAGE_PTE_NX|7),8)==3);
    user_syscall_init(&sc,&image);
    user_files_init(&files,&image);
    assert(!files.length&&!files.handle[0].id);
    assert(user_syscall_bind_files(&sc,&files));
    #define SETPATH(s) memcpy((void *)lookup(path,USER_IMAGE_PTE_NX|7),(s),sizeof(s)-1)
    SETPATH("/tmp/test");
    assert(FILECALL(NINJA_SYS_OPEN,path,9,3)==-NINJA_ENOENT);
    assert(FILECALL(NINJA_SYS_OPEN,path,9,3|NINJA_OPEN_EXCL)==-NINJA_EINVAL);
    assert(FILECALL(NINJA_SYS_OPEN,path,9,3|NINJA_OPEN_CREATE|NINJA_OPEN_EXCL)==2);
    assert(FILECALL(NINJA_SYS_WRITE,2,ro,10)==10);
    assert(FILECALL(NINJA_SYS_OPEN,path,9,3|NINJA_OPEN_CREATE|NINJA_OPEN_TRUNC|NINJA_OPEN_EXCL)==-NINJA_EEXIST);
    assert(FILECALL(NINJA_SYS_SEEK,2,0,2)==10);
    assert(FILECALL(NINJA_SYS_SEEK,2,0,0)==0);
    /* The other process uses its own checked user pages and private table. */
    uint64_t peer_pte;const uint8_t *peer_bytes;
    assert(user_image_lookup(&other,path,&peer_pte,&peer_bytes));
    memcpy((void *)peer_bytes,"/tmp/test",9);
    assert(user_syscall_dispatch(&peer,NINJA_SYS_OPEN,path,9,1)==-NINJA_ENOENT);
    assert(FILECALL(NINJA_SYS_UNLINK,path,9,1)==-NINJA_EINVAL);
    assert(FILECALL(NINJA_SYS_UNLINK,USER_IMAGE_LIMIT-1,9,0)==-NINJA_EFAULT);
    assert(FILECALL(NINJA_SYS_UNLINK,path,9,0)==0);
    assert(FILECALL(NINJA_SYS_OPEN,path,9,1)==-NINJA_ENOENT);
    assert(FILECALL(NINJA_SYS_OPEN,path,9,3|NINJA_OPEN_CREATE)==3);
    assert(FILECALL(NINJA_SYS_READ,3,rw,1)==0);
    assert(FILECALL(NINJA_SYS_WRITE,3,ro+1,1)==1);
    assert(FILECALL(NINJA_SYS_READ,2,rw+128,10)==10);
    assert(!memcmp(lookup(rw+128,USER_IMAGE_PTE_NX|7),"NINJA-USER",10));
    assert(FILECALL(NINJA_SYS_SEEK,3,0,0)==0);
    assert(FILECALL(NINJA_SYS_READ,3,rw+128,1)==1);
    assert(*lookup(rw+128,USER_IMAGE_PTE_NX|7)=='I');
    assert(FILECALL(NINJA_SYS_CLOSE,2,0,0)==0);
    assert(!files.named[0].name_len&&!files.named[0].length);
    for(unsigned i=0;i<USER_FILE_CAPACITY;i++)assert(!files.named[0].ram[i]);
    assert(FILECALL(NINJA_SYS_CLOSE,3,0,0)==0);
    assert(FILECALL(NINJA_SYS_UNLINK,path,9,0)==0);
    assert(FILECALL(NINJA_SYS_UNLINK,path,9,0)==-NINJA_ENOENT);
    SETPATH("/tmp/../x");
    assert(FILECALL(NINJA_SYS_OPEN,path,9,3|NINJA_OPEN_CREATE)==-NINJA_ENOENT);
    SETPATH("/tmp/..");
    assert(FILECALL(NINJA_SYS_OPEN,path,7,3|NINJA_OPEN_CREATE)==-NINJA_ENOENT);
    SETPATH("/boot/abi");
    assert(FILECALL(NINJA_SYS_UNLINK,path,9,0)==-NINJA_EACCES);
    SETPATH("/tmp/runtime");
    assert(FILECALL(NINJA_SYS_UNLINK,path,12,0)==-NINJA_EACCES);
    for(unsigned i=0;i<USER_NAMED_FILES;i++){
        SETPATH("/tmp/a");
        *(uint8_t *)lookup(path+5,USER_IMAGE_PTE_NX|7)=(uint8_t)('a'+i);
        int64_t h=FILECALL(NINJA_SYS_OPEN,path,6,3|NINJA_OPEN_CREATE);
        assert(h>=2&&FILECALL(NINJA_SYS_CLOSE,h,0,0)==0);
    }
    SETPATH("/tmp/z");
    assert(FILECALL(NINJA_SYS_OPEN,path,6,3|NINJA_OPEN_CREATE)==-NINJA_ENOSPC);
    SETPATH("/tmp/a");
    assert(FILECALL(NINJA_SYS_UNLINK,path,6,0)==0);
    SETPATH("/tmp/runtime");
    int64_t hold[USER_FILE_SLOTS];
    for(unsigned i=0;i<USER_FILE_SLOTS;i++){
        hold[i]=FILECALL(NINJA_SYS_OPEN,path,12,1);assert(hold[i]>=2);
    }
    SETPATH("/tmp/z");
    assert(FILECALL(NINJA_SYS_OPEN,path,6,3|NINJA_OPEN_CREATE)==-NINJA_EMFILE);
    assert(FILECALL(NINJA_SYS_OPEN,path,6,1)==-NINJA_ENOENT);
    for(unsigned i=0;i<USER_FILE_SLOTS;i++)assert(FILECALL(NINJA_SYS_CLOSE,hold[i],0,0)==0);
    int64_t fresh=FILECALL(NINJA_SYS_OPEN,path,6,3|NINJA_OPEN_CREATE);
    assert(fresh>=2&&FILECALL(NINJA_SYS_READ,fresh,rw,1)==0);
    assert(FILECALL(NINJA_SYS_CLOSE,fresh,0,0)==0);
    assert(FILECALL(NINJA_SYS_UNLINK,path,6,0)==0);
    #undef SETPATH
    #undef FILECALL
    puts("PASS: process file handles, path and rights checks, EOF, independent offsets, bounds, descriptor exhaustion, stale handles, truncate/append, sparse gaps, named create/unlink and isolation");
    struct user_tasks t;
    assert(!user_tasks_init(&t,&image,&image));
    uint64_t save=other.frames[1].phys;
    other.frames[1].phys=image.frames[1].phys;
    assert(!user_tasks_init(&t,&image,&other));
    other.frames[1].phys=save;
    assert(user_tasks_init(&t,&image,&other));
    struct syscall_frame frame=t.task[0].frame;
    frame.rax=NINJA_SYS_GETPID;
    assert(!user_tasks_call(&t,&frame)&&frame.rax==1);
    struct syscall_frame badframe=frame;
    badframe.rip=rw;assert(user_tasks_call(&t,&badframe)==-1);
    badframe=frame;badframe.rsp=USER_IMAGE_LIMIT-5*4096;
    assert(user_tasks_call(&t,&badframe)==-1);
    badframe=frame;badframe.flags|=0x200;
    assert(user_tasks_call(&t,&badframe)==-1);
    frame.rax=NINJA_SYS_WRITE;frame.rdi=1;frame.rsi=ro;frame.rdx=1;
    assert(!user_tasks_call(&t,&frame)&&frame.rax==1);
    frame.rax=NINJA_SYS_YIELD;frame.r12=0x1122334455667788;
    assert(!user_tasks_call(&t,&frame)&&t.current==1&&t.switches==1);
    assert(t.task[0].state==TASK_RUNNABLE&&t.task[1].state==TASK_RUNNING);
    assert(!t.task[1].calls.written&&frame.r12==0);
    frame.rax=NINJA_SYS_GETPID;assert(!user_tasks_call(&t,&frame)&&frame.rax==2);
    frame.rax=NINJA_SYS_INFO;frame.rdi=rw;frame.rsi=NINJA_INFO_SIZE;
    assert(!user_tasks_call(&t,&frame)&&frame.rax==NINJA_INFO_SIZE);
    assert(user_image_lookup(&other,rw+16,&pte,&bytes)&&rd(bytes,8)==3);
    assert(rd(lookup(rw,USER_IMAGE_PTE_NX|7),8)==UINT64_C(0x1122334455667788));
    frame.rax=NINJA_SYS_YIELD;frame.r12=0xaabbccdd;
    assert(!user_tasks_call(&t,&frame)&&t.current==0&&frame.r12==0x1122334455667788&&frame.rax==0);
    frame.rax=NINJA_SYS_EXIT;frame.rdi=123;
    assert(!user_tasks_call(&t,&frame)&&t.current==1&&frame.r12==0xaabbccdd);
    assert(t.task[0].state==TASK_EXITED&&t.task[0].calls.exit_status==123);
    frame.rax=NINJA_SYS_YIELD;
    assert(!user_tasks_call(&t,&frame)&&t.current==1&&t.switches==3);
    frame.rax=NINJA_SYS_EXIT;frame.rdi=45;
    assert(user_tasks_call(&t,&frame)==1&&t.task[1].calls.exit_status==45);
    assert(user_tasks_call(&t,&frame)==-1);
    assert(user_threads_init(&t,&image));
    frame=t.task[0].frame;
    assert(t.task[0].pid==t.task[1].pid&&t.task[0].tid!=t.task[1].tid);
    assert(t.task[0].stack_top!=t.task[1].stack_top&&t.task[0].tls_base!=t.task[1].tls_base);
    frame.rax=NINJA_SYS_ALLOC;frame.rdi=2;frame.rsi=frame.rdx=0;
    unsigned before=image.count;
    assert(!user_tasks_call(&t,&frame)&&frame.rax==USER_IMAGE_HEAP_BASE);
    assert(image.count==before+2);
    const uint8_t *heap=lookup(USER_IMAGE_HEAP_BASE,USER_IMAGE_PTE_NX|7);
    assert(!heap[0]);((uint8_t *)heap)[0]=42;
    assert(!user_image_lookup(&other,USER_IMAGE_HEAP_BASE,&pte,&bytes));
    frame.rax=NINJA_SYS_YIELD;
    assert(!user_tasks_call(&t,&frame)&&t.current==1);
    frame.rax=NINJA_SYS_GETPID;assert(!user_tasks_call(&t,&frame)&&frame.rax==1);
    frame.rax=NINJA_SYS_GETTID;assert(!user_tasks_call(&t,&frame)&&frame.rax==2);
    assert(t.task[1].calls.image==&image&&heap[0]==42);
    badframe=frame;badframe.rsp=USER_IMAGE_LIMIT;assert(user_tasks_call(&t,&badframe)==-1);
    assert(user_image_heap_free(&image,USER_IMAGE_HEAP_BASE+4096,1)==-NINJA_EINVAL);
    assert(user_image_heap_free(&image,USER_IMAGE_HEAP_BASE,1)==-NINJA_EINVAL);
    frame.rax=NINJA_SYS_FREE;frame.rdi=USER_IMAGE_HEAP_BASE;frame.rsi=2;frame.rdx=0;
    assert(!user_tasks_call(&t,&frame)&&frame.rax==0&&image.count==before);
    assert(!user_image_lookup(&image,USER_IMAGE_HEAP_BASE,&pte,&bytes));
    assert(user_image_heap_free(&image,USER_IMAGE_HEAP_BASE,2)==-NINJA_EINVAL);
    assert(user_image_heap_alloc(&image,2)==(int64_t)USER_IMAGE_HEAP_BASE);
    assert(!lookup(USER_IMAGE_HEAP_BASE,USER_IMAGE_PTE_NX|7)[0]);
    assert(user_image_heap_free(&image,USER_IMAGE_HEAP_BASE,2)==0);
    unsigned limit=pool.limit;pool.limit=pool.calls+1;
    assert(user_image_heap_alloc(&image,2)==-NINJA_ENOMEM&&image.count==before);
    assert(!user_image_lookup(&image,USER_IMAGE_HEAP_BASE,&pte,&bytes));
    pool.limit=limit;
    /* Large run rollback after crossing into a second page table. */
    pool.limit=pool.calls+300;
    assert(user_image_heap_alloc(&image,600)==-NINJA_ENOMEM&&image.count==before);
    assert(!user_image_lookup(&image,USER_IMAGE_HEAP_BASE+299*4096,&pte,&bytes));
    pool.limit=UINT32_MAX;
    assert(user_image_heap_alloc(&image,USER_IMAGE_HEAP_PAGES+1)==-NINJA_EINVAL);
    assert(user_image_heap_alloc(&image,USER_IMAGE_HEAP_PAGES)==(int64_t)USER_IMAGE_HEAP_BASE);
    assert(image.count==before+USER_IMAGE_HEAP_PAGES);
    assert(user_image_heap_alloc(&image,1)==-NINJA_ENOMEM);
    assert(user_image_heap_free(&image,USER_IMAGE_HEAP_BASE,255)==-NINJA_EINVAL);
    assert(user_image_heap_free(&image,USER_IMAGE_HEAP_BASE+255*4096,1)==-NINJA_EINVAL);
    assert(user_image_heap_free(&image,USER_IMAGE_HEAP_END,1)==-NINJA_EINVAL);
    for(unsigned i=0;i<USER_IMAGE_HEAP_PAGES;i++){
        uint64_t addr=USER_IMAGE_HEAP_BASE+(uint64_t)i*4096;
        const uint8_t *q=lookup(addr,USER_IMAGE_PTE_NX|7);
        assert(!q[0]&&!q[4095]);
        ((uint8_t *)q)[4095]=0x5a;
        assert(!user_image_lookup(&other,addr,&pte,&bytes));
    }
    assert(!user_image_lookup(&image,USER_IMAGE_HEAP_END,&pte,&bytes)); /* TLS guard */
    invalidations=0;verify_revoked=1;image.invalidate=count_invalidation;
    assert(user_image_heap_free(&image,USER_IMAGE_HEAP_BASE,USER_IMAGE_HEAP_PAGES)==0);
    assert(!verify_revoked&&invalidations==USER_IMAGE_HEAP_PAGES);
    image.invalidate=0;
    assert(image.count==before);
    for(unsigned i=0;i<USER_IMAGE_HEAP_PAGES;i++)
        assert(!user_image_lookup(&image,USER_IMAGE_HEAP_BASE+(uint64_t)i*4096,&pte,&bytes));
    /* Free holes must not admit a run larger than any contiguous vacancy. */
    const unsigned half=USER_IMAGE_HEAP_PAGES/2;
    assert(user_image_heap_alloc(&image,half)==(int64_t)USER_IMAGE_HEAP_BASE);
    assert(user_image_heap_alloc(&image,1)==(int64_t)(USER_IMAGE_HEAP_BASE+(uint64_t)half*4096));
    assert(user_image_heap_free(&image,USER_IMAGE_HEAP_BASE,half)==0);
    assert(user_image_heap_alloc(&image,half+1)==-NINJA_ENOMEM);
    assert(user_image_heap_free(&image,USER_IMAGE_HEAP_BASE+(uint64_t)half*4096,1)==0);
    assert(image.count==before);
    puts("PASS: 4 MiB heap, page-table boundaries, large rollback, fragmentation, TLS guard and revoke-before-release");
    assert(!user_image_lookup(&image,USER_IMAGE_STACK2_TOP-5*4096,&pte,&bytes));
    assert(user_thread_session_init(&t,&image));
    frame=t.task[0].frame;
    assert(t.task[1].state==TASK_EMPTY&&t.next_tid==2);
    frame.rax=NINJA_SYS_GETTLS;assert(!user_tasks_call(&t,&frame)&&frame.rax==USER_IMAGE_TLS_BASE);
    frame.rax=NINJA_SYS_THREAD_JOIN;frame.rdi=2;frame.rsi=frame.rdx=0;
    assert(!user_tasks_call(&t,&frame)&&(int64_t)frame.rax==-NINJA_ESRCH);
    frame.rax=NINJA_SYS_THREAD_START;frame.rdi=rw;frame.rsi=987;
    assert(!user_tasks_call(&t,&frame)&&(int64_t)frame.rax==-NINJA_EFAULT&&t.next_tid==2);
    frame.rax=NINJA_SYS_THREAD_START;frame.rdi=UINT64_MAX;
    assert(!user_tasks_call(&t,&frame)&&(int64_t)frame.rax==-NINJA_EFAULT);
    const uint8_t *st=lookup(USER_IMAGE_STACK2_TOP-4096,USER_IMAGE_PTE_NX|7);
    const uint8_t *tls=lookup(USER_IMAGE_TLS_BASE+4096,USER_IMAGE_PTE_NX|7);
    memset((void *)st,0xaa,4096);memset((void *)tls,0xbb,4096);
    frame.rax=NINJA_SYS_THREAD_START;frame.rdi=image.entry;
    assert(!user_tasks_call(&t,&frame)&&frame.rax==2&&t.task[1].frame.rdi==987);
    for(unsigned i=0;i<4096;i++)assert(!st[i]&&!tls[i]);
    frame.rax=NINJA_SYS_THREAD_START;
    assert(!user_tasks_call(&t,&frame)&&(int64_t)frame.rax==-NINJA_EBUSY);
    frame.rax=NINJA_SYS_EXIT;frame.rdi=12;
    assert(!user_tasks_call(&t,&frame)&&(int64_t)frame.rax==-NINJA_EBUSY);
    frame.rax=NINJA_SYS_THREAD_JOIN;frame.rdi=2;frame.rsi=frame.rdx=0;
    assert(!user_tasks_call(&t,&frame)&&t.current==1&&t.task[0].state==TASK_WAITING);
    frame.rax=NINJA_SYS_THREAD_JOIN;frame.rdi=1;frame.rsi=frame.rdx=0;
    assert(!user_tasks_call(&t,&frame)&&(int64_t)frame.rax==-NINJA_EINVAL);
    frame.rax=NINJA_SYS_EXIT;frame.rdi=UINT64_MAX;
    assert(!user_tasks_call(&t,&frame)&&(int64_t)frame.rax==-NINJA_EINVAL);
    ((uint8_t *)st)[4095]=42;((uint8_t *)tls)[0]=55;
    frame.rax=NINJA_SYS_EXIT;frame.rdi=123;
    assert(!user_tasks_call(&t,&frame)&&t.current==0&&frame.rax==123&&t.task[1].state==TASK_EMPTY);
    frame.rax=NINJA_SYS_THREAD_START;frame.rdi=image.entry;frame.rsi=567;frame.rdx=0;
    assert(!user_tasks_call(&t,&frame)&&frame.rax==3&&t.task[1].frame.rdi==567&&!st[4095]&&!tls[0]);
    frame.rax=NINJA_SYS_YIELD;
    assert(!user_tasks_call(&t,&frame)&&t.current==1);
    frame.rax=NINJA_SYS_EXIT;frame.rdi=456;
    assert(!user_tasks_call(&t,&frame)&&t.current==0&&t.task[1].state==TASK_EXITED);
    frame.rax=NINJA_SYS_THREAD_JOIN;frame.rdi=2;frame.rsi=frame.rdx=0;
    assert(!user_tasks_call(&t,&frame)&&(int64_t)frame.rax==-NINJA_ESRCH);
    frame.rax=NINJA_SYS_THREAD_JOIN;frame.rdi=3;
    assert(!user_tasks_call(&t,&frame)&&frame.rax==456&&t.task[1].state==TASK_EMPTY);
    frame.rax=NINJA_SYS_EXIT;frame.rdi=789;
    assert(user_tasks_call(&t,&frame)==1&&t.task[0].calls.exit_status==789&&t.switches==4);
    puts("PASS: dynamic thread start, validated entry, blocking and immediate join, stale TID, fresh stack/TLS and slot reuse");
    assert(user_image_heap_alloc(&image,2)==(int64_t)USER_IMAGE_HEAP_BASE);
    pool.release_fail=1;
    assert(user_image_heap_free(&image,USER_IMAGE_HEAP_BASE,2)==-NINJA_EIO);
    assert(image.heap_failed&&image.count==before+1);
    assert(!user_image_lookup(&image,USER_IMAGE_HEAP_BASE,&pte,&bytes));
    assert(user_image_heap_alloc(&image,1)==-NINJA_EIO);
    puts("PASS: shared thread contexts, separate stacks/TLS, heap bounds, OOM rollback, zero on reuse, release quarantine");
    assert(user_image_discard(&other));
    puts("PASS: two isolated task contexts, PID, round robin yield, exit, saved GPRs and invalid frames");
    assert(user_image_discard(&image));reset(N);
    for(unsigned i=0;i<frames;i++){reset(i);assert(!user_image_stage(&image,f,n,&a));assert(!image.root&&!image.count);}
    reset(N);assert(user_image_stage(&image,f,n,&a));pool.release_fail=1;
    assert(!user_image_discard(&image)&&!image.ready&&image.count);
    assert(user_image_discard(&image));reset(N);
    const size_t ph=(size_t)rd(f+32,8);
#define BAD(off,v,w) do{memcpy(bad,f,n);wr(bad+(off),(v),(w));refused(bad,n);}while(0)
    refused(f,63);refused(f,ph+55);
    BAD(4,1,1); BAD(5,2,1); BAD(16,3,2); BAD(18,3,2); BAD(24,USER_IMAGE_BASE+4095,8);
    BAD(24,USER_IMAGE_BASE+0x2000,8); BAD(32,UINT64_MAX,8); BAD(56,0xffff,2);
    BAD(ph,3,4); BAD(ph,2,4); BAD(ph,7,4); BAD(ph+4,7,4);
    BAD(ph+8,UINT64_MAX-4095,8); BAD(ph+16,0x100000,8); BAD(ph+16,USER_IMAGE_BASE+1,8);
    BAD(ph+16,USER_IMAGE_HEAP_BASE,8); BAD(ph+16,USER_IMAGE_HEAP_END,8); BAD(ph+16,USER_IMAGE_TLS_BASE,8);
    BAD(ph+16,USER_IMAGE_LIMIT-4096,8); BAD(ph+32,UINT64_MAX,8); BAD(ph+40,UINT64_MAX,8);
    BAD(ph+40,257*4096,8); BAD(ph+48,8192,8); BAD(ph+56+16,USER_IMAGE_BASE,8);
    BAD(ph+3*56+4,7,4); BAD(sdk_ph+4,7,4);
    if(sdk_ro){BAD(sdk_ro_ph+4,7,4);BAD(sdk_ro_ph+16,sdk_va,8);BAD(sdk_ro_ph+56+4,7,4);BAD(sdk_ro_ph+56+16,sdk_va,8);}
    /* Truncation of initialized data is rejected before any physical allocation. */
    refused(f,(size_t)rd(f+ph+2*56+8,8)+7);
    free(f);free(bad);
    puts("PASS: real AMD64 ELF staged in dormant private page tables; RX/R/NX/RW, BSS, stack guard, malformed images, OOM and clean rollback");
}
