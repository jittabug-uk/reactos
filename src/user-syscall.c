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
    case NINJA_SYS_WRITE:
        if(a!=1)return -NINJA_EBADF;
        if(c>NINJA_IO_LIMIT)return -NINJA_EINVAL;
        if(c>NINJA_IO_LIMIT-s->written)return -NINJA_ENOSPC;
        if(!user_copy(s->image,b,s->stream+s->written,(size_t)c,0))return -NINJA_EFAULT;
        s->written+=(size_t)c;return (int64_t)c;
    case NINJA_SYS_READ:{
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
