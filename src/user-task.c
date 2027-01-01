#include "user-task.h"

static int frame_valid(const struct user_image *im,const struct syscall_frame *f,uint64_t top){
    uint64_t pte;const uint8_t *alias;
    return im&&im->ready&&!im->driver_probe&&(!im->win_multi||im->win_environment)&&f&&f->vector==128&&!f->error&&
        f->cs==0x1b&&f->ss==0x23&&
        f->rsp>=top-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE&&
        f->rsp<=top&&
        !(f->flags&((3u<<12)|(1u<<9)|(1u<<14)|(1u<<17)))&&
        (f->flags&2)&&user_image_lookup(im,f->rip,&pte,&alias)&&
        !(pte&(USER_IMAGE_PTE_NX|USER_IMAGE_PTE_WRITE));
}
int user_task_frame_valid(const struct user_image *im,const struct syscall_frame *f){
    return im&&frame_valid(im,f,im->stack_top);
}
static int task_init(struct user_task *p,struct user_image *im,unsigned i,int shared){
    user_syscall_init(&p->calls,im);
    p->calls.features|=NINJA_FEATURE_COOPERATIVE_TASKS;
    p->pid=shared?1:i+1;p->tid=i+1;
    p->stack_top=shared&&i?USER_IMAGE_STACK2_TOP:im->stack_top;
    p->frame=(struct syscall_frame){.rdi=shared?8:7,.vector=128,.rip=im->entry,
        .cs=0x1b,.flags=2,.rsp=p->stack_top,.ss=0x23};
    if(shared){
        p->calls.features|=NINJA_FEATURE_HEAP|NINJA_FEATURE_THREADS|NINJA_FEATURE_FXSAVE_TLS;
        p->tls_base=USER_IMAGE_TLS_BASE+i*USER_IMAGE_PAGE;
        /* Initial architectural FXSAVE image: empty x87, MXCSR default. */
        p->fx[0]=0x7f;p->fx[1]=3;p->fx[24]=0x80;p->fx[25]=0x1f;
        uint64_t pte;const uint8_t *bytes;
        if(!user_image_lookup(im,p->tls_base,&pte,&bytes)||
           (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
           !user_image_lookup(im,p->stack_top-1,&pte,&bytes)||
           (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    }
    if(!frame_valid(im,&p->frame,p->stack_top))return 0;
    p->state=i?TASK_RUNNABLE:TASK_RUNNING;
    return 1;
}
int user_threads_init(struct user_tasks *t,struct user_image *im){
    if(!t||!im||!im->ready||im->winapi||im->driver_probe)return 0;
    *t=(struct user_tasks){0};t->shared=1;
    for(unsigned i=0;i<USER_TASK_COUNT;i++)if(!task_init(&t->task[i],im,i,1))return 0;
    return 1;
}
/* Reinitialize a reserved private stack and TLS only after validating
 * every page. No heap mapping or physical address is accepted from user mode. */
static int clear_context(struct user_task *p){
    const uint8_t *aliases[USER_IMAGE_STACK_PAGES+1];
    for(unsigned i=0;i<=USER_IMAGE_STACK_PAGES;i++){
        uint64_t va=i==USER_IMAGE_STACK_PAGES?p->tls_base:
            p->stack_top-(i+1)*USER_IMAGE_PAGE;
        uint64_t pte;
        if(!user_image_lookup(p->calls.image,va,&pte,&aliases[i])||
           (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    }
    for(unsigned i=0;i<=USER_IMAGE_STACK_PAGES;i++)
        for(unsigned j=0;j<USER_IMAGE_PAGE;j++)((uint8_t *)aliases[i])[j]=0;
    return 1;
}
int user_thread_session_init(struct user_tasks *t,struct user_image *im){
    if(!t||!im||!im->ready||im->winapi||im->driver_probe)return 0;
    *t=(struct user_tasks){0};t->shared=1;t->dynamic=1;t->next_tid=2;
    if(!task_init(&t->task[0],im,0,1)||!clear_context(&t->task[0]))return 0;
    t->task[0].frame.rdi=9;
    t->task[0].calls.features|=NINJA_FEATURE_THREAD_LIFECYCLE;
    user_files_init(&t->files,im);
    return user_syscall_bind_files(&t->task[0].calls,&t->files);
}
/* Entry is a no-return native trampoline: RDI argument, fresh aligned stack,
 * no return address. The trampoline must EXIT explicitly. */
static int64_t start_thread(struct user_tasks *t,const struct syscall_frame *f){
    if(t->current||f->rdx)return -NINJA_EINVAL;
    if(t->task[1].state!=TASK_EMPTY||t->next_tid>UINT32_MAX)return -NINJA_EBUSY;
    struct user_task q={0};
    if(!task_init(&q,t->task[0].calls.image,1,1))return -NINJA_EFAULT;
    q.tid=t->next_tid;q.frame.rip=f->rdi;q.frame.rdi=f->rsi;
    q.calls.features|=NINJA_FEATURE_THREAD_LIFECYCLE;
    if(!frame_valid(q.calls.image,&q.frame,q.stack_top)||!clear_context(&q)||
       !user_syscall_bind_files(&q.calls,&t->files))
        return -NINJA_EFAULT;
    t->task[1]=q;t->next_tid++;
    return (int64_t)q.tid;
}
int user_tasks_init(struct user_tasks *t,struct user_image *a,struct user_image *b){
    if(!t||!a||!b||a==b||!a->ready||!b->ready||a->driver_probe||b->driver_probe||(a->win_multi&&!a->win_environment)||(b->win_multi&&!b->win_environment)||!a->root||!b->root||
       a->root==b->root||!a->count||!b->count||
       a->count>USER_IMAGE_MAX_FRAMES||b->count>USER_IMAGE_MAX_FRAMES)return 0;
    /* Refuse shared allocator frames, even when the roots differ. */
    for(unsigned i=0;i<a->count;i++)for(unsigned j=0;j<b->count;j++)
        if(a->frames[i].phys==b->frames[j].phys||a->frames[i].bytes==b->frames[j].bytes)return 0;
    struct user_image *images[]={a,b};
    *t=(struct user_tasks){0};
    for(unsigned i=0;i<USER_TASK_COUNT;i++){
        if(!task_init(&t->task[i],images[i],i,0))return 0;
        if(images[i]->winapi){
            user_files_init(&t->win_files[i],images[i]);
            if(!user_syscall_bind_files(&t->task[i].calls,&t->win_files[i]))return 0;
        }
    }
    return 1;
}
/* Only a private initialized Win32 process can use these bridge services.
 * Unsupported parameter combinations fail without touching allocator state. */
static uint64_t win_memory_call(struct user_image *im,struct syscall_frame *f){
    uint64_t pte;const uint8_t *teb;
    if(!im->win_environment||!user_image_lookup(im,USER_IMAGE_WIN_TEB,&pte,&teb)||
       (pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7))return 0;
    int64_t result;unsigned error=87; /* ERROR_INVALID_PARAMETER */
    if(f->rax==NINJA_SYS_WIN_ALLOC){
        if(!f->rdi&&f->rsi&&f->rdx==0x3000&&f->r10==4){
            result=user_image_win_alloc(im,f->rsi);
            if(result>0)return (uint64_t)result;
            if(result==-NINJA_ENOMEM||f->rsi>USER_IMAGE_HEAP_PAGES*USER_IMAGE_PAGE)error=8;
        }
    }else if(!f->rsi&&f->rdx==0x8000){
        result=user_image_win_free(im,f->rdi);
        if(!result)return 1;
        error=487; /* ERROR_INVALID_ADDRESS */
    }
    for(unsigned i=0;i<4;i++)((uint8_t *)teb)[0x68+i]=(uint8_t)(error>>(8*i));
    return 0;
}
int user_tasks_call(struct user_tasks *t,struct syscall_frame *f){
    if(!t||t->current>=USER_TASK_COUNT)return -1;
    struct user_task *p=&t->task[t->current];
    if(p->state!=TASK_RUNNING||!frame_valid(p->calls.image,f,p->stack_top))return -1;
    if(f->rax>=NINJA_SYS_WIN_HEAP_ALLOC&&f->rax<=NINJA_SYS_WIN_HEAP_SIZE){
        f->rax=user_image_process_heap_call(p->calls.image,f->rax,f->rcx,f->rdx,f->r8,f->r9);return 0;
    }
    if(f->rax>=NINJA_SYS_WIN_TLS_ALLOC&&f->rax<=NINJA_SYS_WIN_TLS_SET){
        f->rax=user_win_tls_call(&p->calls,f->rax,f->rcx,f->rdx);return 0;
    }
    if(f->rax==NINJA_SYS_WIN_MODULE||f->rax==NINJA_SYS_WIN_PROC){
        f->rax=user_win_module_call(&p->calls,f->rax,f->rcx,f->rdx);return 0;
    }
    if(f->rax>=NINJA_SYS_WIN_CREATE&&f->rax<=NINJA_SYS_WIN_CLOSE){
        f->rax=user_win_file_call(&p->calls,f->rax,f->rcx,f->rdx,f->r8,f->r9,f->rsp);return 0;
    }
    if(f->rax==NINJA_SYS_WIN_ALLOC||f->rax==NINJA_SYS_WIN_FREE){
        f->rax=win_memory_call(p->calls.image,f);return 0;
    }
    if(f->rax==NINJA_SYS_GETPID){f->rax=p->pid;return 0;}
    if(f->rax==NINJA_SYS_GETTID){f->rax=p->tid;return 0;}
    if(f->rax==NINJA_SYS_GETTLS){f->rax=p->tls_base?p->tls_base:(uint64_t)-NINJA_ENOSYS;return 0;}
    if(f->rax==NINJA_SYS_THREAD_START||f->rax==NINJA_SYS_THREAD_JOIN){
        if(!t->dynamic){f->rax=(uint64_t)-NINJA_ENOSYS;return 0;}
        if(f->rax==NINJA_SYS_THREAD_START){f->rax=start_thread(t,f);return 0;}
        struct user_task *q=&t->task[1];
        if(t->current||f->rsi||f->rdx){f->rax=(uint64_t)-NINJA_EINVAL;return 0;}
        if(q->state==TASK_EMPTY||q->tid!=f->rdi){f->rax=(uint64_t)-NINJA_ESRCH;return 0;}
        if(q->state==TASK_EXITED){
            f->rax=q->calls.exit_status;*q=(struct user_task){0};return 0;
        }
        if(q->state!=TASK_RUNNABLE)return -1;
        p->frame=*f;p->state=TASK_WAITING;
    }else if(f->rax!=NINJA_SYS_YIELD){
        if(t->dynamic&&f->rax==NINJA_SYS_EXIT){
            if(f->rdi>UINT32_MAX){f->rax=(uint64_t)-NINJA_EINVAL;return 0;}
            if(!t->current&&t->task[1].state!=TASK_EMPTY){
                f->rax=(uint64_t)-NINJA_EBUSY;return 0;
            }
        }
        int64_t ret=user_syscall_dispatch(&p->calls,f->rax,f->rdi,f->rsi,f->rdx);
        if(!p->calls.exited){f->rax=(uint64_t)ret;return 0;}
        p->state=TASK_EXITED;
        if(t->dynamic&&t->current==1&&t->task[0].state==TASK_WAITING){
            t->task[0].frame.rax=p->calls.exit_status;
            t->task[0].state=TASK_RUNNABLE;
            *p=(struct user_task){0};
        }
    }else{
        p->yields++;f->rax=0;
        p->frame=*f;p->state=TASK_RUNNABLE;
    }
    for(unsigned step=1;step<=USER_TASK_COUNT;step++){
        unsigned next=(t->current+step)%USER_TASK_COUNT;
        struct user_task *q=&t->task[next];
        if(q->state!=TASK_RUNNABLE)continue;
        if(!frame_valid(q->calls.image,&q->frame,q->stack_top))return -1;
        if(next!=t->current)t->switches++;
        q->state=TASK_RUNNING;t->current=next;*f=q->frame;return 0;
    }
    return 1;
}
