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
/* Initial thread plus one synchronous cooperative Windows worker.
 * Keep the native scheduler and isolated legacy process paths intact. */
int user_win_thread_session_init(struct user_tasks *t,struct user_image *im){
    if(!t||!im||!im->ready||!im->win_multi||!im->win_environment)return 0;
    *t=(struct user_tasks){0};t->shared=t->win_threads=1;t->next_tid=3;t->next_event_id=1;
    if(!task_init(&t->task[0],im,0,0))return 0;
    t->task[0].pid=t->task[0].tid=2;t->task[0].tls_base=USER_IMAGE_WIN_TEB;
    t->task[0].fx[0]=0x7f;t->task[0].fx[1]=3;t->task[0].fx[24]=0x80;t->task[0].fx[25]=0x1f;
    user_files_init(&t->win_files[0],im);
    return user_syscall_bind_files(&t->task[0].calls,&t->win_files[0]);
}
#define WIN_THREAD_TAG UINT64_C(0x4e54000000000000)
#define WIN_EVENT_TAG UINT64_C(0x4e45000000000000)
static void win_thread_error(struct user_task *p,unsigned error){
    const uint8_t *teb;uint64_t pte;
    if(user_image_lookup(p->calls.image,p->tls_base,&pte,&teb)&&(pte&(USER_IMAGE_PTE_NX|7))==(USER_IMAGE_PTE_NX|7))
        for(unsigned i=0;i<4;i++)((uint8_t *)teb)[0x68+i]=(uint8_t)(error>>(8*i));
}
static const uint8_t *win_thread_dword(struct user_image *im,uint64_t va){
    const uint8_t *b;uint64_t pte;
    return va%4==0&&user_image_lookup(im,va,&pte,&b)&&(pte&(USER_IMAGE_PTE_NX|7))==(USER_IMAGE_PTE_NX|7)?b:0;
}
static uint64_t win_thread_read64(const uint8_t *p){uint64_t v=0;for(unsigned i=0;i<8;i++)v|=(uint64_t)p[i]<<(8*i);return v;}
static void win_thread_write32(const uint8_t *p,uint64_t v){for(unsigned i=0;i<4;i++)((uint8_t *)p)[i]=(uint8_t)(v>>(8*i));}
/* Read the two real Win64 stack arguments without crossing a page or
 * accepting a stack address outside the current private stack. */
static int win_thread_create(struct user_tasks *t,struct syscall_frame *f){
    struct user_task *p=&t->task[0];struct user_image *im=p->calls.image;
    uint64_t pte,sp=f->rsp;const uint8_t *args,*out=0,*code;
    uint64_t start=user_image_win_export(im,"NinjaThreadStart");
    if(t->current||t->win_thread_handle||t->task[1].state!=TASK_EMPTY||t->next_tid>UINT32_MAX||
       f->rcx||f->rdx||sp>p->stack_top-56||sp<p->stack_top-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE||
       (sp+40)%8||(sp+40)%USER_IMAGE_PAGE>USER_IMAGE_PAGE-16||
       !user_image_lookup(im,sp+40,&pte,&args)||(pte&(USER_IMAGE_PTE_NX|7))!=(USER_IMAGE_PTE_NX|7)||
       (uint32_t)win_thread_read64(args)||!start||f->r8<USER_IMAGE_BASE||f->r8>=USER_IMAGE_WIN_DLL||
       !user_image_lookup(im,f->r8,&pte,&code)||(pte&(USER_IMAGE_PTE_NX|7))!=5){
        win_thread_error(&t->task[t->current],87);f->rax=0;return 0;
    }
    uint64_t tid_ptr=win_thread_read64(args+8);
    if(tid_ptr&&((tid_ptr>=USER_IMAGE_WIN_TEB_WORKER&&tid_ptr<USER_IMAGE_WIN_TEB_WORKER+2*USER_IMAGE_PAGE)||(tid_ptr>=USER_IMAGE_STACK2_TOP-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE&&tid_ptr<USER_IMAGE_STACK2_TOP)||!(out=win_thread_dword(im,tid_ptr)))){win_thread_error(p,87);f->rax=0;return 0;}
    struct user_task q={0};
    if(!task_init(&q,im,1,0)||!user_image_win_thread_environment(im,p->pid,t->next_tid)||
       !user_syscall_bind_files(&q.calls,&t->win_files[0])){win_thread_error(p,8);f->rax=0;return 0;}
    q.pid=p->pid;q.tid=t->next_tid;q.tls_base=USER_IMAGE_WIN_TEB_WORKER;q.stack_top=USER_IMAGE_STACK2_TOP;
    q.frame.rip=start;q.frame.rsp=q.stack_top-40;q.frame.rcx=f->r8;q.frame.rdx=f->r9;q.frame.rdi=0;
    q.fx[0]=0x7f;q.fx[1]=3;q.fx[24]=0x80;q.fx[25]=0x1f;
    if(!frame_valid(im,&q.frame,q.stack_top)){win_thread_error(p,87);f->rax=0;return 0;}
    if(out)win_thread_write32(out,q.tid);
    t->task[1]=q;t->next_tid++;t->win_thread_handle=WIN_THREAD_TAG|q.tid;
    f->rax=t->win_thread_handle;return 0;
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
    if(t->win_threads){
        struct user_task *q=&t->task[1];uint64_t op=f->rax;
        if(op==NINJA_SYS_WIN_THREAD_CREATE)return win_thread_create(t,f);
        if(op==NINJA_SYS_WIN_EVENT_CREATE){
            /* Anonymous, process-local handles; BOOLs are already
             * zero-extended by the Microsoft ABI bridge. */
            if(f->rcx||f->r9||f->rdx>UINT32_MAX||f->r8>UINT32_MAX){win_thread_error(p,87);f->rax=0;return 0;}
            for(unsigned i=0;i<USER_WIN_EVENT_COUNT;i++)if(!t->win_event[i].handle&&t->next_event_id<=UINT32_MAX){
                struct user_win_event *e=&t->win_event[i];
                e->handle=WIN_EVENT_TAG|t->next_event_id++;e->manual=!!f->rdx;e->signaled=!!f->r8;
                f->rax=e->handle;return 0;
            }
            win_thread_error(p,8);f->rax=0;return 0;
        }
        if(op==NINJA_SYS_WIN_EVENT_SET||op==NINJA_SYS_WIN_EVENT_RESET||
           ((op==NINJA_SYS_WIN_THREAD_WAIT||op==NINJA_SYS_WIN_CLOSE)&&
            (f->rcx&UINT64_C(0xffffffff00000000))==WIN_EVENT_TAG)){
            struct user_win_event *e=0;
            for(unsigned i=0;i<USER_WIN_EVENT_COUNT;i++)if(t->win_event[i].handle&&t->win_event[i].handle==f->rcx)e=&t->win_event[i];
            uint64_t failure=op==NINJA_SYS_WIN_THREAD_WAIT?UINT32_MAX:0;
            if(!e){win_thread_error(p,6);f->rax=failure;return 0;}
            if(op==NINJA_SYS_WIN_CLOSE){
                if(t->wait_event_handle==e->handle){win_thread_error(p,87);f->rax=0;return 0;}
                *e=(struct user_win_event){0};f->rax=1;return 0;
            }
            if(op==NINJA_SYS_WIN_EVENT_RESET){e->signaled=0;f->rax=1;return 0;}
            if(op==NINJA_SYS_WIN_EVENT_SET){
                e->signaled=1;f->rax=1;
                if(t->current==1&&t->wait_event_handle==e->handle&&t->task[0].state==TASK_WAITING){
                    if(!e->manual)e->signaled=0;
                    t->wait_event_handle=0;t->task[0].frame.rax=0;t->task[0].state=TASK_RUNNABLE;
                    p->frame=*f;p->state=TASK_RUNNABLE;goto schedule;
                }
                return 0;
            }
            if(f->rdx!=0&&f->rdx!=UINT32_MAX){win_thread_error(p,87);f->rax=UINT32_MAX;return 0;}
            if(e->signaled){if(!e->manual)e->signaled=0;f->rax=0;return 0;}
            if(!f->rdx){f->rax=258;return 0;}
            if(t->current||q->state!=TASK_RUNNABLE||t->wait_event_handle){
                win_thread_error(p,1131);f->rax=UINT32_MAX;return 0;
            }
            t->wait_event_handle=e->handle;p->frame=*f;p->state=TASK_WAITING;goto schedule;
        }
        if(op==NINJA_SYS_WIN_THREAD_WAIT||op==NINJA_SYS_WIN_THREAD_CODE||
           (op==NINJA_SYS_WIN_CLOSE&&(f->rcx&UINT64_C(0xffffffff00000000))==WIN_THREAD_TAG)){
            int valid=!t->current&&t->win_thread_handle&&f->rcx==t->win_thread_handle&&q->state!=TASK_EMPTY;
            if(op==NINJA_SYS_WIN_THREAD_WAIT){
                if(!valid||(f->rdx!=0&&f->rdx!=UINT32_MAX)){win_thread_error(p,87);f->rax=UINT32_MAX;return 0;}
                if(q->state==TASK_EXITED){f->rax=0;return 0;}
                if(!f->rdx){f->rax=258;return 0;}
                if(q->state!=TASK_RUNNABLE)return -1;
                p->frame=*f;p->frame.rax=0;p->state=TASK_WAITING;goto schedule;
            }
            if(op==NINJA_SYS_WIN_THREAD_CODE){
                const uint8_t *out=valid?win_thread_dword(p->calls.image,f->rdx):0;
                if(!out){win_thread_error(p,87);f->rax=0;return 0;}
                win_thread_write32(out,q->state==TASK_EXITED?q->calls.exit_status:259);f->rax=1;return 0;
            }
            if(!valid||q->state!=TASK_EXITED||!user_image_win_thread_clear(p->calls.image)){
                win_thread_error(p,6);f->rax=0;return 0;
            }
            *q=(struct user_task){0};t->win_thread_handle=0;f->rax=1;return 0;
        }
        if(op==NINJA_SYS_WIN_THREAD_EXIT){
            if(t->current!=1||f->rcx>UINT32_MAX||t->task[0].state!=TASK_WAITING)return -1;
            p->calls.exit_status=f->rcx;p->calls.exited=1;p->state=TASK_EXITED;
            if(t->wait_event_handle){
                t->wait_event_handle=0;t->task[0].frame.rax=UINT32_MAX;
                win_thread_error(&t->task[0],1131); /* no runnable signaler */
            }
            t->task[0].state=TASK_RUNNABLE;goto schedule;
        }
        if(op==NINJA_SYS_EXIT){
            if(t->current||t->win_thread_handle||t->wait_event_handle)return -1;
            for(unsigned i=0;i<USER_WIN_EVENT_COUNT;i++)if(t->win_event[i].handle)return -1;
        }
    }
    if(f->rax>=NINJA_SYS_WIN_HEAP_ALLOC&&f->rax<=NINJA_SYS_WIN_HEAP_SIZE){
        f->rax=user_image_process_heap_call(p->calls.image,f->rax,f->rcx,f->rdx,f->r8,f->r9);return 0;
    }
    if(f->rax>=NINJA_SYS_WIN_TLS_ALLOC&&f->rax<=NINJA_SYS_WIN_TLS_SET){
        f->rax=user_win_tls_call_at(&p->calls,f->rax,f->rcx,f->rdx,t->win_threads?p->tls_base:USER_IMAGE_WIN_TEB);return 0;
    }
    if(f->rax==NINJA_SYS_WIN_MODULE||f->rax==NINJA_SYS_WIN_PROC||
       (f->rax>=NINJA_SYS_WIN_MODULE_A&&f->rax<=NINJA_SYS_WIN_MODULE_FILENAME_A)){
        f->rax=user_win_module_call_ex(&p->calls,f->rax,f->rcx,f->rdx,f->r8,t->win_threads?p->tls_base:USER_IMAGE_WIN_TEB);return 0;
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
schedule:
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
