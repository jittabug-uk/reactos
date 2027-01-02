#include "user-syscall.h"

/* Check EVERY page before any copy or mutation. The allocator alias is used
 * only after a successful user page walk; no raw user pointer is dereferenced.
 * Mapping lifetime is synchronous until a process VM lock is implemented. */
static int user_range(const struct user_image *im,uint64_t va,size_t len,int write){
    if(!im||!im->ready)return 0;
    if(!len)return 1;
    if(va<USER_IMAGE_BASE||va>=USER_IMAGE_LIMIT||len>USER_IMAGE_LIMIT-va)return 0;
    while(len){
        uint64_t pte;const uint8_t *alias;
        if(!user_image_lookup(im,va,&pte,&alias)||
           (write&&!(pte&USER_IMAGE_PTE_WRITE)))return 0;
        size_t n=USER_IMAGE_PAGE-(va&(USER_IMAGE_PAGE-1));
        if(n>len)n=len;
        va+=n;len-=n;
    }
    return 1;
}
static int user_copy(struct user_image *im,uint64_t va,uint8_t *buf,size_t len,int out){
    if(!user_range(im,va,len,out))return 0;
    while(len){
        uint64_t pte;const uint8_t *alias;
        if(!user_image_lookup(im,va,&pte,&alias))return 0;
        size_t n=USER_IMAGE_PAGE-(va&(USER_IMAGE_PAGE-1));
        if(n>len)n=len;
        for(size_t i=0;i<n;i++){
            if(out)((uint8_t *)alias)[i]=buf[i];
            else buf[i]=alias[i];
        }
        va+=n;buf+=n;len-=n;
    }
    return 1;
}
void user_syscall_init(struct user_syscall_state *s,struct user_image *image){
    *s=(struct user_syscall_state){.image=image,.features=NINJA_FEATURE_TEST_STREAM};
}
static const uint8_t boot_file[]="NINJA-FILE";
void user_files_init(struct user_files *files,struct user_image *image){
    *files=(struct user_files){.owner=image,.next_id=2};
}
/* Only a trusted kernel caller may expose a complete disk-read snapshot.
 * No writer or device capability is passed to the process. */
int user_files_seed_readonly(struct user_files *f,const uint8_t *data,unsigned length){
    static const char name[]="/tmp/disk.txt";
    if(!f||!f->owner||!f->owner->win_environment||!data||length>NINJA_IO_LIMIT||
       f->named[0].name_len||f->next_id!=2)return 0;
    struct user_named_file *n=&f->named[0];
    n->name_len=sizeof(name)-1;n->length=length;n->readonly=1;
    for(unsigned i=0;i<sizeof(name);i++)n->path[i]=name[i];
    for(unsigned i=0;i<length;i++)n->ram[i]=data[i];
    return 1;
}
int user_syscall_bind_files(struct user_syscall_state *s,struct user_files *files){
    if(!s||!s->image||!s->image->ready||!files||files->owner!=s->image||
       s->exited||s->files)return 0;
    s->files=files;s->features|=NINJA_FEATURE_FILES;return 1;
}
static struct user_file_handle *find_handle(struct user_files *f,uint64_t id){
    if(id<2)return 0;
    for(unsigned i=0;i<USER_FILE_SLOTS;i++)if(f->handle[i].id==id)return &f->handle[i];
    return 0;
}
static int path_equal(const uint8_t *path,size_t n,const char *name,size_t len){
    if(n!=len)return 0;
    for(size_t i=0;i<n;i++)if(path[i]!=(uint8_t)name[i])return 0;
    return 1;
}
/* IDs 0/1 are permanent boot/runtime objects; 2..5 are named slots.
 * An unlinked slot remains reserved until its last handle is closed. */
static int file_referenced(const struct user_files *f,unsigned file){
    for(unsigned i=0;i<USER_FILE_SLOTS;i++)
        if(f->handle[i].id&&f->handle[i].file==file)return 1;
    return 0;
}
static int valid_tmp_path(const uint8_t *path,size_t n){
    if(n<=5||n>USER_FILE_PATH||!path_equal(path,5,"/tmp/",5))return 0;
    if((n==6&&path[5]=='.')||(n==7&&path[5]=='.'&&path[6]=='.'))return 0;
    for(size_t i=5;i<n;i++){
        uint8_t c=path[i];
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||
             (c>='0'&&c<='9')||c=='.'||c=='_'||c=='-'))return 0;
    }
    return 1;
}
static int lookup_file(const struct user_files *f,const uint8_t *path,size_t n){
    if(path_equal(path,n,"/boot/abi",9))return 0;
    if(path_equal(path,n,"/tmp/runtime",12))return 1;
    for(unsigned i=0;i<USER_NAMED_FILES;i++)
        if(f->named[i].name_len&&path_equal(path,n,f->named[i].path,f->named[i].name_len))return (int)i+2;
    return -1;
}
static unsigned *writable_length(struct user_files *f,unsigned file){
    return file==1?&f->length:&f->named[file-2].length;
}
static uint8_t *writable_data(struct user_files *f,unsigned file){
    return file==1?f->ram:f->named[file-2].ram;
}
static void clear_named_if_unused(struct user_files *f,unsigned file){
    if(file>=2&&!f->named[file-2].name_len&&!file_referenced(f,file))
        f->named[file-2]=(struct user_named_file){0};
}
static int64_t file_open(struct user_files *f,const uint8_t *path,size_t b,uint64_t c){
    const uint64_t rights=NINJA_OPEN_READ|NINJA_OPEN_WRITE;
    int file=lookup_file(f,path,b);
        if((file==0||(file>=2&&f->named[file-2].readonly))&&(c&NINJA_OPEN_WRITE))return -NINJA_EACCES;
        if(file>=0&&(c&NINJA_OPEN_EXCL))return -NINJA_EEXIST;
        if(file<0&&(!(c&NINJA_OPEN_CREATE)||!valid_tmp_path(path,(size_t)b)))return -NINJA_ENOENT;
        // Prove descriptor availability before creating or truncating anything.
        unsigned i=0;
        while(i<USER_FILE_SLOTS&&f->handle[i].id)i++;
        if(i==USER_FILE_SLOTS||f->next_id>INT32_MAX)return -NINJA_EMFILE;
        if(file<0){
            unsigned slot=0;
            while(slot<USER_NAMED_FILES&&(f->named[slot].name_len||file_referenced(f,slot+2)))slot++;
            if(slot==USER_NAMED_FILES)return -NINJA_ENOSPC;
            f->named[slot]=(struct user_named_file){0};
            for(unsigned j=0;j<b;j++)f->named[slot].path[j]=(char)path[j];
            f->named[slot].name_len=(unsigned)b;
            file=(int)slot+2;
        }
        if(c&NINJA_OPEN_TRUNC){
            uint8_t *ram=writable_data(f,(unsigned)file);
            for(unsigned j=0;j<USER_FILE_CAPACITY;j++)ram[j]=0;
            *writable_length(f,(unsigned)file)=0;
        }
        f->handle[i]=(struct user_file_handle){f->next_id++,(unsigned)file,
            (unsigned)(c&(rights|NINJA_OPEN_APPEND)),0};
        return (int64_t)f->handle[i].id;
}
static int64_t file_call(struct user_syscall_state *s,uint64_t nr,uint64_t a,uint64_t b,uint64_t c){
    struct user_files *f=s->files;
    if(!f||f->owner!=s->image||!(s->features&NINJA_FEATURE_FILES))return -NINJA_ENOSYS;
    if(nr==NINJA_SYS_OPEN||nr==NINJA_SYS_UNLINK){
        uint8_t path[USER_FILE_PATH];
        const uint64_t rights=NINJA_OPEN_READ|NINJA_OPEN_WRITE;
        const uint64_t update=NINJA_OPEN_TRUNC|NINJA_OPEN_APPEND;
        const uint64_t options=update|NINJA_OPEN_CREATE|NINJA_OPEN_EXCL;
        if(!b||b>sizeof(path))return -NINJA_EINVAL;
        if(nr==NINJA_SYS_OPEN){
            if(!(c&rights)||(c&~(rights|options))||
               ((c&update)&&!(c&NINJA_OPEN_WRITE))||
               ((c&NINJA_OPEN_EXCL)&&!(c&NINJA_OPEN_CREATE)))return -NINJA_EINVAL;
        }else if(c)return -NINJA_EINVAL;
        if(!user_copy(s->image,a,path,(size_t)b,0))return -NINJA_EFAULT;
        int file=lookup_file(f,path,(size_t)b);
        if(nr==NINJA_SYS_UNLINK){
            if(file<0)return -NINJA_ENOENT;
            if(file<2||f->named[file-2].readonly)return -NINJA_EACCES;
            f->named[file-2].name_len=0;
            for(unsigned j=0;j<USER_FILE_PATH;j++)f->named[file-2].path[j]=0;
            clear_named_if_unused(f,(unsigned)file);
            return 0;
        }
        return file_open(f,path,(size_t)b,c);
    }
    struct user_file_handle *h=find_handle(f,a);
    if(!h)return -NINJA_EBADF;
    if(h->file>=USER_NAMED_FILES+2)return -NINJA_EIO;
    unsigned len=h->file?*writable_length(f,h->file):sizeof(boot_file)-1;
    switch(nr){
    case NINJA_SYS_CLOSE:{
        if(b||c)return -NINJA_EINVAL;
        unsigned file=h->file;
        *h=(struct user_file_handle){0};
        clear_named_if_unused(f,file);
        return 0;
    }
    case NINJA_SYS_SEEK:{
        if(c>2)return -NINJA_EINVAL;
        unsigned base=c==0?0:c==1?h->offset:len;
        if(b>>63){
            uint64_t magnitude=0-b;
            if(magnitude>base)return -NINJA_EINVAL;
            h->offset=base-(unsigned)magnitude;
        }else{
            unsigned limit=h->file?USER_FILE_CAPACITY:len;
            if(base>limit||b>limit-base)return -NINJA_EINVAL;
            h->offset=base+(unsigned)b;
        }
        return h->offset;
    }
    case NINJA_SYS_FSTAT:{
        struct ninja_file_stat stat={len,h->access&(NINJA_OPEN_READ|NINJA_OPEN_WRITE)};
        if(c!=sizeof(stat))return -NINJA_EINVAL;
        return user_copy(s->image,b,(uint8_t *)&stat,sizeof(stat),1)?
            (int64_t)sizeof(stat):-NINJA_EFAULT;
    }
    case NINJA_SYS_READ:{
        if(!(h->access&NINJA_OPEN_READ))return -NINJA_EACCES;
        if(c>NINJA_IO_LIMIT)return -NINJA_EINVAL;
        size_t n=h->offset<len?len-h->offset:0;if(n>c)n=(size_t)c;
        const uint8_t *data=h->file?writable_data(f,h->file):boot_file;
        if(n&&!user_copy(s->image,b,(uint8_t *)(data+h->offset),n,1))return -NINJA_EFAULT;
        h->offset+=(unsigned)n;return (int64_t)n;
    }
    case NINJA_SYS_WRITE:{
        if(!h->file||(h->file>=2&&f->named[h->file-2].readonly)||!(h->access&NINJA_OPEN_WRITE))return -NINJA_EACCES;
        if(c>NINJA_IO_LIMIT)return -NINJA_EINVAL;
        if(!c)return 0; // zero-length writes never change length or offset
        unsigned offset=(h->access&NINJA_OPEN_APPEND)?len:h->offset;
        if(offset>USER_FILE_CAPACITY||c>USER_FILE_CAPACITY-offset)return -NINJA_ENOSPC;
        uint8_t *ram=writable_data(f,h->file);
        if(!user_copy(s->image,b,ram+offset,(size_t)c,0))return -NINJA_EFAULT;
        // Successful write only: fill a bounded sparse gap without exposing stale data.
        for(unsigned j=len;j<offset;j++)ram[j]=0;
        h->offset=offset+(unsigned)c;
        if(h->offset>len)*writable_length(f,h->file)=h->offset;
        return (int64_t)c;
    }
    default:return -NINJA_ENOSYS;
    }
}
int64_t user_syscall_dispatch(struct user_syscall_state *s,uint64_t nr,
                              uint64_t a,uint64_t b,uint64_t c){
    if(!s||!s->image||!s->image->ready||s->exited)return -NINJA_EINVAL;
    s->calls++;
    switch(nr){
    case NINJA_SYS_EXIT:
        s->exit_status=a;s->exited=1;return 0;
    case NINJA_SYS_ALLOC:
        if(!(s->features&NINJA_FEATURE_HEAP))return -NINJA_ENOSYS;
        if(b||c)return -NINJA_EINVAL;
        return user_image_heap_alloc(s->image,a);
    case NINJA_SYS_FREE:
        if(!(s->features&NINJA_FEATURE_HEAP))return -NINJA_ENOSYS;
        if(c)return -NINJA_EINVAL;
        return user_image_heap_free(s->image,a,b);
    case NINJA_SYS_VERSION:return NINJA_ABI_VERSION;
    case NINJA_SYS_INFO:{
        struct ninja_abi_info info={NINJA_ABI_VERSION,NINJA_IO_LIMIT,s->features};
        if(b!=sizeof(info))return -NINJA_EINVAL;
        return user_copy(s->image,a,(uint8_t *)&info,sizeof(info),1)?(int64_t)sizeof(info):-NINJA_EFAULT;
    }
    case NINJA_SYS_OPEN:case NINJA_SYS_CLOSE:case NINJA_SYS_SEEK:case NINJA_SYS_FSTAT:case NINJA_SYS_UNLINK:
        return file_call(s,nr,a,b,c);
    case NINJA_SYS_WRITE:
        if(a>=2)return s->files?file_call(s,nr,a,b,c):-NINJA_EBADF;
        if(a!=1)return -NINJA_EBADF;
        if(c>NINJA_IO_LIMIT)return -NINJA_EINVAL;
        if(c>NINJA_IO_LIMIT-s->written)return -NINJA_ENOSPC;
        if(!user_copy(s->image,b,s->stream+s->written,(size_t)c,0))return -NINJA_EFAULT;
        s->written+=(size_t)c;return (int64_t)c;
    case NINJA_SYS_READ:{
        if(a>=2)return s->files?file_call(s,nr,a,b,c):-NINJA_EBADF;
        if(a!=0)return -NINJA_EBADF;
        if(c>NINJA_IO_LIMIT)return -NINJA_EINVAL;
        size_t n=s->written-s->consumed;
        if(n>c)n=(size_t)c;
        if(!user_copy(s->image,b,s->stream+s->consumed,n,1))return -NINJA_EFAULT;
        s->consumed+=n;return (int64_t)n;
    }
    default:return -NINJA_ENOSYS;
    }
}

/* Bounded synchronous Win32 file bridge. All stack arguments and buffers
 * are read through the owned user-page walker, never raw user pointers. */
static unsigned win_file_error(int64_t r){
    switch(-r){
    case NINJA_ENOENT:return 2;
    case NINJA_EACCES:return 5;
    case NINJA_EBADF:return 6;
    case NINJA_EMFILE:return 4;
    case NINJA_EEXIST:return 80;
    case NINJA_ENOSPC:return 112;
    case NINJA_EFAULT:return 998;
    default:return 87;
    }
}
static uint64_t stack_arg(const uint8_t *p){
    uint64_t v=0;for(unsigned i=0;i<8;i++)v|=(uint64_t)p[i]<<(8*i);return v;
}
static unsigned win_path(struct user_image *im,uint64_t ptr,uint8_t *out){
    static const char prefix[]="c:\\ninja\\";
    unsigned n=0,terminated=0;
    for(unsigned i=0;i<USER_FILE_PATH+4;i++){
        uint8_t w[2];
        if(ptr>UINT64_MAX-2*i||!user_copy(im,ptr+2*i,w,2,0)||w[1])return 0;
        unsigned c=w[0];if(c>='A'&&c<='Z')c+=32;
        if(i<sizeof(prefix)-1){if(c!=(uint8_t)prefix[i])return 0;continue;}
        if(!c){if(!n)return 0;terminated=1;break;}
        if(n>=USER_FILE_PATH-5)return 0;
        out[5+n++]=(uint8_t)c;
    }
    if(!terminated||!n||n>=USER_FILE_PATH-5)return 0;
    for(unsigned i=0;i<5;i++)out[i]=(uint8_t)"/tmp/"[i];
    if(!valid_tmp_path(out,5+n)||path_equal(out,5+n,"/tmp/runtime",12))return 0;
    return 5+n;
}
uint64_t user_win_file_call(struct user_syscall_state *s,uint64_t nr,uint64_t a,uint64_t b,uint64_t c,uint64_t d,uint64_t sp){
    uint64_t failure=nr==NINJA_SYS_WIN_CREATE?UINT64_MAX:0;
    if(!s||!s->image||!s->image->win_environment||!s->files||s->files->owner!=s->image)return failure;
    struct user_image *im=s->image;
    uint64_t pte;const uint8_t *teb;
    if(!user_image_lookup(im,USER_IMAGE_WIN_TEB,&pte,&teb)||!(pte&USER_IMAGE_PTE_WRITE))return failure;
    int64_t r=-NINJA_EINVAL;
    unsigned error=0;
    if(nr==NINJA_SYS_WIN_CREATE){
        uint8_t extra[24],path[USER_FILE_PATH];
        if(sp>UINT64_MAX-40||!user_copy(im,sp+40,extra,sizeof(extra),0))r=-NINJA_EFAULT;
        else{
            uint64_t disposition=stack_arg(extra),flags=stack_arg(extra+8),template=stack_arg(extra+16);
            if(!c&&!d&&!template&&!(b&~UINT64_C(0xc0000000))&&b&&
               (flags==0||flags==0x80)&&(disposition==1||disposition==3)){
                unsigned n=win_path(im,a,path);
                if(n){
                    int file=lookup_file(s->files,path,n);
                    if(file>=0&&disposition==1)r=-NINJA_EEXIST;
                    else if(file>=0&&file_referenced(s->files,(unsigned)file))error=32;
                    else{
                        uint64_t rights=((b&0x80000000)?NINJA_OPEN_READ:0)|((b&0x40000000)?NINJA_OPEN_WRITE:0);
                        if(disposition==1)rights|=NINJA_OPEN_CREATE|NINJA_OPEN_EXCL;
                        r=file_open(s->files,path,n,rights);
                        if(r>=2)return (uint64_t)r;
                    }
                }else r=-NINJA_ENOENT;
            }
        }
    }else if(nr==NINJA_SYS_WIN_CLOSE){
        r=file_call(s,NINJA_SYS_CLOSE,a,0,0);
        if(!r)return 1;
    }else{
        uint8_t extra[8],count[4]={0};
        if(sp>UINT64_MAX-40||!user_copy(im,sp+40,extra,8,0)||!d||
           !user_range(im,d,4,1))r=-NINJA_EFAULT;
        else if(stack_arg(extra)||c>NINJA_IO_LIMIT)r=-NINJA_EINVAL;
        else if(!user_range(im,b,(size_t)c,nr==NINJA_SYS_WIN_READ)||
                (c&&b<d+4&&d<b+c))r=-NINJA_EFAULT;
        else{
            r=file_call(s,nr==NINJA_SYS_WIN_READ?NINJA_SYS_READ:NINJA_SYS_WRITE,a,b,c);
            if(r>=0){
                for(unsigned i=0;i<4;i++)count[i]=(uint8_t)((uint64_t)r>>(8*i));
                if(user_copy(im,d,count,4,1))return 1;
                r=-NINJA_EFAULT;
            }else (void)user_copy(im,d,count,4,1);
        }
    }
    if(!error)error=win_file_error(r);
    for(unsigned i=0;i<4;i++)((uint8_t *)teb)[0x68+i]=(uint8_t)(error>>(8*i));
    return failure;
}

/* Windows dynamic TLS: one private initial thread, the 64 standard
 * TEB slots and a kernel-owned allocation bitmap. Values are opaque
 * user data, never dereferenced by the kernel. No expansion slots. */
uint64_t user_win_tls_call_at(struct user_syscall_state *s,uint64_t nr,uint64_t index,uint64_t value,uint64_t teb_base){
    uint64_t failure=nr==NINJA_SYS_WIN_TLS_ALLOC?UINT32_MAX:0;
    if(!s||!s->image||!s->image->win_environment||!s->image->win_multi)return failure;
    struct user_image *im=s->image;
    const uint8_t *teb,*slots,*primary,*worker;uint64_t pte;
    if((teb_base!=USER_IMAGE_WIN_TEB&&teb_base!=USER_IMAGE_WIN_TEB_WORKER)||
       !user_image_lookup(im,teb_base,&pte,&teb)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
       !user_image_lookup(im,USER_IMAGE_WIN_TLS_SLOTS,&pte,&primary)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
       !user_image_lookup(im,USER_IMAGE_WIN_TEB_WORKER+0x1480,&pte,&worker)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return failure;
    slots=teb_base==USER_IMAGE_WIN_TEB?primary:worker;
    unsigned error=87; /* ERROR_INVALID_PARAMETER */
    uint64_t result=failure;
    if(nr==NINJA_SYS_WIN_TLS_ALLOC){
        error=8; /* ERROR_NOT_ENOUGH_MEMORY */
        for(unsigned i=0;i<USER_IMAGE_WIN_TLS_COUNT;i++)if(!(im->win_tls_allocated&(UINT64_C(1)<<i))){
            index=i;im->win_tls_allocated|=UINT64_C(1)<<i;
            for(unsigned j=0;j<8;j++)((uint8_t *)primary)[8*i+j]=((uint8_t *)worker)[8*i+j]=0;
            return index;
        }
    }else if(index<USER_IMAGE_WIN_TLS_COUNT&&(im->win_tls_allocated&(UINT64_C(1)<<index))){
        uint8_t *slot=(uint8_t *)slots+8*index;
        if(nr==NINJA_SYS_WIN_TLS_FREE){
            for(unsigned j=0;j<8;j++)((uint8_t *)primary)[8*index+j]=((uint8_t *)worker)[8*index+j]=0;
            im->win_tls_allocated&=~(UINT64_C(1)<<index);return 1;
        }
        if(nr==NINJA_SYS_WIN_TLS_SET){
            for(unsigned j=0;j<8;j++)slot[j]=(uint8_t)(value>>(8*j));
            return 1;
        }
        if(nr==NINJA_SYS_WIN_TLS_GET){
            result=stack_arg(slot);error=0; /* Success clears LastError even for NULL. */
        }
    }
    for(unsigned i=0;i<4;i++)((uint8_t *)teb)[0x68+i]=(uint8_t)(error>>(8*i));
    return result;
}

uint64_t user_win_tls_call(struct user_syscall_state *s,uint64_t nr,uint64_t index,uint64_t value){
    return user_win_tls_call_at(s,nr,index,value,USER_IMAGE_WIN_TEB);
}

/* Narrow process-local module discovery. Never trust user-writable PEB
 * module entries or caller-provided export tables for a callable address. */
static unsigned module_fold(unsigned c){return c>='A'&&c<='Z'?c+'a'-'A':c;}
static int module_same(const char *a,const char *b){
    for(unsigned i=0;i<128;i++){
        if(module_fold((uint8_t)a[i])!=module_fold((uint8_t)b[i]))return 0;
        if(!a[i])return 1;
    }
    return 0;
}
static const char *module_leaf(const char *path){
    const char *leaf=path;
    for(unsigned i=0;path[i];i++)if(path[i]=='\\'||path[i]=='/')leaf=path+i+1;
    return leaf;
}
static const char *module_path(const struct user_image *im,unsigned index){
    static const char dll[]="C:\\Ninja\\kernel32.dll",nt[]="C:\\Ninja\\ntdll.dll";
    return index==0?im->win_image_path:index==1?dll:nt;
}
static uint64_t module_base(unsigned index){return index==0?USER_IMAGE_BASE:index==1?USER_IMAGE_WIN_DLL:USER_IMAGE_WIN_DLL2;}
static int module_index(const struct user_image *im,uint64_t base){
    for(unsigned i=0;i<(im->win_multi?3u:2u);i++)if(base==module_base(i))return (int)i;
    return -1;
}
uint64_t user_win_module_call_ex(struct user_syscall_state *s,uint64_t nr,uint64_t a,uint64_t b,uint64_t c,uint64_t teb_base){
    if(!s||!s->image||!s->image->win_environment)return 0;
    struct user_image *im=s->image;
    uint64_t pte;const uint8_t *teb;
    if((teb_base!=USER_IMAGE_WIN_TEB&&teb_base!=USER_IMAGE_WIN_TEB_WORKER)||
       !user_image_lookup(im,teb_base,&pte,&teb)||!(pte&USER_IMAGE_PTE_WRITE))return 0;
    unsigned error=126; /* ERROR_MOD_NOT_FOUND */
    if(nr==NINJA_SYS_WIN_MODULE||nr==NINJA_SYS_WIN_MODULE_A||nr==NINJA_SYS_WIN_LOAD_W||nr==NINJA_SYS_WIN_LOAD_A){
        int load=nr==NINJA_SYS_WIN_LOAD_W||nr==NINJA_SYS_WIN_LOAD_A;
        unsigned wide=nr==NINJA_SYS_WIN_MODULE||nr==NINJA_SYS_WIN_LOAD_W;
        if(!a){if(!load)return USER_IMAGE_BASE;error=87;goto fail;}
        char name[128];unsigned i;
        for(i=0;i<sizeof(name);i++){
            uint8_t w[2]={0};unsigned stride=wide?2u:1u;
            if(a>UINT64_MAX-stride*i||!user_copy(im,a+stride*i,w,stride,0)){error=998;goto fail;}
            if(w[1]||w[0]>127)goto fail;
            name[i]=(char)w[0];if(!w[0])break;
        }
        if(i==sizeof(name)||!name[0])goto fail;
        for(unsigned m=load?1u:0u;m<(im->win_multi?3u:2u);m++){
            const char *path=module_path(im,m);
            if(!module_same(name,path)&&!module_same(name,module_leaf(path)))continue;
            if(load){
                if(im->win_module_refs[m-1]==UINT32_MAX){error=8;goto fail;}
                im->win_module_refs[m-1]++;
            }
            return module_base(m);
        }
    }else if(nr==NINJA_SYS_WIN_FREE_LIBRARY){
        int index=module_index(im,a);
        if(index<=0||!im->win_module_refs[index-1]){error=6;goto fail;}
        im->win_module_refs[index-1]--;return 1;
    }else if(nr==NINJA_SYS_WIN_MODULE_FILENAME_W||nr==NINJA_SYS_WIN_MODULE_FILENAME_A){
        int index=a?module_index(im,a):0;
        if(index<0){error=6;goto fail;}
        if(!c||c>UINT32_MAX){error=122;goto fail;}
        unsigned wide=nr==NINJA_SYS_WIN_MODULE_FILENAME_W,stride=wide?2u:1u;
        const char *path=module_path(im,(unsigned)index);unsigned len=0;
        while(path[len])len++;
        unsigned n=len<c?len:(unsigned)c-1;
        uint8_t out[256]={0};
        for(unsigned i=0;i<n;i++)out[i*stride]=(uint8_t)path[i];
        if(!user_copy(im,b,out,(n+1)*stride,1)){error=998;goto fail;}
        if(n==len)return len;
        for(unsigned i=0;i<4;i++)((uint8_t *)teb)[0x68+i]=(uint8_t)(122u>>(8*i));
        return c;
    }else if(nr==NINJA_SYS_WIN_PROC&&(a==USER_IMAGE_WIN_DLL||(im->win_multi&&a==USER_IMAGE_WIN_DLL2))){
        error=127; /* ERROR_PROC_NOT_FOUND */
        if(b<=65535){
            const uint8_t *code;uint64_t resolved=user_image_win_ordinal(im,a,b);
            if(resolved&&user_image_lookup(im,resolved,&pte,&code)&&(pte&(USER_IMAGE_PTE_NX|7))==5)return resolved;
        }else{
            char name[64];unsigned i;
            for(i=0;i<sizeof(name);i++){
                uint8_t c;
                if(b>UINT64_MAX-i||!user_copy(im,b+i,&c,1,0)){error=998;break;}
                name[i]=(char)c;
                if(!c){
                    uint64_t address=a==USER_IMAGE_WIN_DLL2?user_image_win_nt_export(im,name):user_image_win_export(im,name);
                    const uint8_t *code;
                    if(address&&user_image_lookup(im,address,&pte,&code)&&
                       (pte&(USER_IMAGE_PTE_NX|7))==5)return address;
                    break;
                }
            }
        }
    }
fail:
    for(unsigned i=0;i<4;i++)((uint8_t *)teb)[0x68+i]=(uint8_t)(error>>(8*i));
    return 0;
}
uint64_t user_win_module_call(struct user_syscall_state *s,uint64_t nr,uint64_t a,uint64_t b){
    return user_win_module_call_ex(s,nr,a,b,0,USER_IMAGE_WIN_TEB);
}

/* Kernel-owned, single unnamed synthetic device associated only with the
 * reviewed driver fixture. No hardware or kernel pointers. */
static void nt_put(uint8_t *p,uint64_t v,unsigned n){
    for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(v>>(8*i));
}
/* Validate the exact completed IRP and fixed buffer contents both at
 * IofCompleteRequest and again before consuming/scrubbing the result. */
static int nt_irp_completed(const uint8_t *irp,unsigned major){
    if(irp[0]!=6||irp[1]||irp[2]!=0xd0||irp[3]||stack_arg(irp+0x30)||
       stack_arg(irp+0xb8)!=USER_IMAGE_DRIVER_IO_STACK||
       irp[0x200]!=major||stack_arg(irp+0x228)!=USER_IMAGE_DRIVER_DEVICE)return 0;
    if(major==14){
        return stack_arg(irp+0x38)==4&&stack_arg(irp+0x10)==0x10&&
            stack_arg(irp+0x18)==USER_IMAGE_DRIVER_IO_BUFFER&&
            stack_arg(irp+0x208)==UINT64_C(0x0000000400000004)&&
            stack_arg(irp+0x210)==NINJA_NT_TEST_IOCTL&&!stack_arg(irp+0x218)&&
            stack_arg(irp+0x300)==NINJA_NT_TEST_OUTPUT;
    }
    return !stack_arg(irp+0x38)&&!stack_arg(irp+0x10)&&!stack_arg(irp+0x18);
}
/* Read a counted AMD64 UNICODE_STRING into a canonical, kernel-owned
 * ASCII namespace key. This accepts a single leaf, never traverses paths
 * or trusts a caller's buffer after the syscall returns. */
static int nt_driver_name(struct user_image *im,uint64_t ptr,const char *prefix,char out[USER_IMAGE_DRIVER_NAME_MAX]){
    uint8_t desc[16],str[2*(USER_IMAGE_DRIVER_NAME_MAX-1)];
    if(!ptr||!user_copy(im,ptr,desc,sizeof(desc),0))return 0;
    unsigned len=(unsigned)desc[0]|(unsigned)desc[1]<<8,max=(unsigned)desc[2]|(unsigned)desc[3]<<8;
    if(!len||(len&1)||(max&1)||len>max||len>sizeof(str)||max>2*USER_IMAGE_DRIVER_NAME_MAX||
       !user_copy(im,stack_arg(desc+8),str,len,0))return 0;
    unsigned prefix_len=0;while(prefix[prefix_len])prefix_len++;
    if(len/2<=prefix_len)return 0;
    for(unsigned i=0;i<len/2;i++){
        unsigned c=str[2*i];if(str[2*i+1]||!c)return 0;
        if(c>='A'&&c<='Z')c+='a'-'A';
        if(i<prefix_len){if(c!=(unsigned char)prefix[i])return 0;}
        else if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'))return 0;
        out[i]=(char)c;
    }
    out[len/2]=0;return 1;
}
static int nt_name_equal(const char *a,const char *b){
    for(unsigned i=0;i<USER_IMAGE_DRIVER_NAME_MAX;i++){
        if(a[i]!=b[i])return 0;
        if(!a[i])return 1;
    }
    return 0;
}
uint64_t user_nt_device_call(struct user_image *im,uint64_t nr,uint64_t a,uint64_t b,uint64_t c,uint64_t d,uint64_t sp){
    const uint64_t invalid=UINT64_C(0xc000000d),resource=UINT64_C(0xc000009a);
    if(!im||!im->ready||!im->driver_probe||!im->driver_environment||im->winapi)return nr==NINJA_SYS_NT_POOL_ALLOC?0:invalid;
    uint64_t pte;const uint8_t *alias;
    if(!user_image_lookup(im,USER_IMAGE_DRIVER_OBJECT,&pte,&alias)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return invalid;
    uint8_t *page=(uint8_t *)alias;
    /* Dedicated RW/NX pool backing; no kernel pointers or real pool
     * privilege. Only the reviewed nonpaged, zeroed allocation contract. */
    if(nr==NINJA_SYS_NT_POOL_ALLOC||nr==NINJA_SYS_NT_POOL_FREE){
        const uint8_t *pool;
        if(!user_image_lookup(im,USER_IMAGE_DRIVER_POOL,&pte,&pool)||
           (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return nr==NINJA_SYS_NT_POOL_ALLOC?0:invalid;
        if(nr==NINJA_SYS_NT_POOL_ALLOC){
            if(a!=NINJA_NT_POOL_NONPAGED||!b||b>USER_IMAGE_DRIVER_POOL_SLOT||!c||c>UINT32_MAX)return 0;
            for(unsigned i=0;i<USER_IMAGE_DRIVER_POOL_COUNT;i++)if(!im->driver_pool_tag[i]){
                for(unsigned j=0;j<USER_IMAGE_DRIVER_POOL_SLOT;j++)((uint8_t *)pool)[i*USER_IMAGE_DRIVER_POOL_SLOT+j]=0;
                im->driver_pool_tag[i]=(uint32_t)c;
                return USER_IMAGE_DRIVER_POOL+i*USER_IMAGE_DRIVER_POOL_SLOT;
            }
            return 0;
        }
        if(a<USER_IMAGE_DRIVER_POOL||a>=USER_IMAGE_DRIVER_POOL+USER_IMAGE_PAGE||
           (a-USER_IMAGE_DRIVER_POOL)%USER_IMAGE_DRIVER_POOL_SLOT||!b||b>UINT32_MAX)return invalid;
        unsigned i=(unsigned)((a-USER_IMAGE_DRIVER_POOL)/USER_IMAGE_DRIVER_POOL_SLOT);
        if(im->driver_pool_tag[i]!=(uint32_t)b)return invalid;
        for(unsigned j=0;j<USER_IMAGE_DRIVER_POOL_SLOT;j++)((uint8_t *)pool)[i*USER_IMAGE_DRIVER_POOL_SLOT+j]=0;
        im->driver_pool_tag[i]=0;return 0;
    }
    if(nr==NINJA_SYS_NT_LINK_CREATE||nr==NINJA_SYS_NT_LINK_DELETE){
        char link[USER_IMAGE_DRIVER_NAME_MAX]={0},target[USER_IMAGE_DRIVER_NAME_MAX]={0};
        const uint64_t not_found=UINT64_C(0xc0000034),collision=UINT64_C(0xc0000035);
        if(!nt_driver_name(im,a,"\\dosdevices\\",link))return invalid;
        if(nr==NINJA_SYS_NT_LINK_CREATE){
            if(!nt_driver_name(im,b,"\\device\\",target))return invalid;
            if(!im->driver_device_live||!im->driver_device_name[0]||!nt_name_equal(target,im->driver_device_name))return not_found;
            if(im->driver_link_name[0])return nt_name_equal(link,im->driver_link_name)?collision:resource;
            for(unsigned i=0;i<USER_IMAGE_DRIVER_NAME_MAX;i++)im->driver_link_name[i]=link[i];
            return 0;
        }
        if(!im->driver_link_name[0]||!nt_name_equal(link,im->driver_link_name))return not_found;
        for(unsigned i=0;i<USER_IMAGE_DRIVER_NAME_MAX;i++)im->driver_link_name[i]=0;
        return 0;
    }
    if(nr==NINJA_SYS_NT_DEVICE_CREATE){
        uint8_t args[24],value[8];
        char name[USER_IMAGE_DRIVER_NAME_MAX]={0};
        if(a!=USER_IMAGE_DRIVER_OBJECT||b>64||d!=0x22||
           (c&&!nt_driver_name(im,c,"\\device\\",name))||
           sp<im->stack_top-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE||sp>im->stack_top-64||
           !user_copy(im,sp+40,args,24,0)||stack_arg(args)||stack_arg(args+8))return invalid;
        uint64_t out=stack_arg(args+16);
        if(out<sp+64||out>im->stack_top-8||
           (out&7)||!user_range(im,out,8,1))return invalid;
        if(im->driver_device_live)return resource;
        /* Device prefix and dedicated extension are kept inside the one
         * private object page. Kernel state is not inferred from fields. */
        for(unsigned i=0x500;i<0x740;i++)page[i]=0;
        uint8_t *dev=page+0x500;
        nt_put(dev,3,2);nt_put(dev+2,0x150,2);
        nt_put(dev+8,USER_IMAGE_DRIVER_OBJECT,8);
        nt_put(dev+0x30,0x80,4); /* DO_DEVICE_INITIALIZING */
        if(b)nt_put(dev+0x40,USER_IMAGE_DRIVER_EXTENSION,8);
        nt_put(dev+0x48,0x22,4);dev[0x4c]=1;
        nt_put(value,USER_IMAGE_DRIVER_DEVICE,8);
        if(!user_copy(im,out,value,8,1)){
            for(unsigned i=0x500;i<0x740;i++)page[i]=0;
            return invalid;
        }
        nt_put(page+8,USER_IMAGE_DRIVER_DEVICE,8);
        for(unsigned i=0;i<USER_IMAGE_DRIVER_NAME_MAX;i++)im->driver_device_name[i]=name[i];
        im->driver_device_live=1;return 0;
    }
    if(nr==NINJA_SYS_NT_IRP_COMPLETE){
        int state=im->driver_irp_state;
        if(a!=USER_IMAGE_DRIVER_IRP||b||(state!=1&&state!=4&&state!=7)||!im->driver_device_live)return invalid;
        const uint8_t *irp;
        if(!user_image_lookup(im,USER_IMAGE_DRIVER_IRP,&pte,&irp)||
           (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
           !nt_irp_completed(irp,state==1?0:state==4?14:2))return invalid;
        im->driver_irp_state++;return 0;
    }
    if(nr==NINJA_SYS_NT_DEVICE_DELETE&&a==USER_IMAGE_DRIVER_DEVICE&&im->driver_device_live&&
       !im->driver_link_name[0]&&(im->driver_irp_state==0||im->driver_irp_state==9)){
        for(unsigned i=0x500;i<0x740;i++)page[i]=0;
        nt_put(page+8,0,8);
        for(unsigned i=0;i<USER_IMAGE_DRIVER_NAME_MAX;i++)im->driver_device_name[i]=0;
        im->driver_device_live=0;return 0;
    }
    return invalid;
}

/* Sequential synchronous CREATE, METHOD_BUFFERED DEVICE_CONTROL and
 * CLOSE. The private IRP page contains the stack and four-byte buffer.
 * No real device I/O, arbitrary control codes or external pointers. */
static int nt_irp_begin(struct user_image *im,unsigned major){
    uint64_t pte;const uint8_t *alias,*object;
    unsigned prior=major==0?0:major==14?3:6;
    if(!im||!im->driver_probe||!im->driver_environment||!im->driver_device_live||im->driver_irp_state!=(int)prior||
       !user_image_lookup(im,USER_IMAGE_DRIVER_OBJECT,&pte,&object)||
       (object[0x530]&0x80)||stack_arg(object+8)!=USER_IMAGE_DRIVER_DEVICE||
       !user_image_lookup(im,USER_IMAGE_DRIVER_IRP,&pte,&alias)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    for(unsigned i=0;i<USER_IMAGE_PAGE;i++)if(alias[i])return 0;
    uint8_t *p=(uint8_t *)alias;
    nt_put(p,6,2);nt_put(p+2,0xd0,2);
    nt_put(p+0x30,0x103,4); /* STATUS_PENDING */
    p[0x42]=p[0x43]=1;p[0x200]=(uint8_t)major;
    nt_put(p+0xb8,USER_IMAGE_DRIVER_IO_STACK,8);
    nt_put(p+0x228,USER_IMAGE_DRIVER_DEVICE,8);
    if(major==14){
        nt_put(p+0x10,0x10,4); /* IRP_BUFFERED_IO */
        nt_put(p+0x18,USER_IMAGE_DRIVER_IO_BUFFER,8);
        nt_put(p+0x208,4,4);nt_put(p+0x20c,4,4);
        nt_put(p+0x210,NINJA_NT_TEST_IOCTL,4);
        nt_put(p+0x300,NINJA_NT_TEST_INPUT,4);
    }
    im->driver_irp_state=(int)prior+1;return 1;
}
int user_nt_irp_begin(struct user_image *im){return nt_irp_begin(im,0);}
int user_nt_irp_begin_ioctl(struct user_image *im){return nt_irp_begin(im,14);}
int user_nt_irp_begin_close(struct user_image *im){return nt_irp_begin(im,2);}
int user_nt_irp_finish(struct user_image *im){
    uint64_t pte;const uint8_t *alias;
    if(!im||(im->driver_irp_state!=2&&im->driver_irp_state!=5&&im->driver_irp_state!=8)||!im->driver_device_live||
       !user_image_lookup(im,USER_IMAGE_DRIVER_IRP,&pte,&alias)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
       !nt_irp_completed(alias,im->driver_irp_state==2?0:im->driver_irp_state==5?14:2))return 0;
    for(unsigned i=0;i<USER_IMAGE_PAGE;i++)((uint8_t *)alias)[i]=0;
    im->driver_irp_state++;return 1;
}
