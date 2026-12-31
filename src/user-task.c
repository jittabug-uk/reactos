#include "user-task.h"

static int frame_valid(const struct user_image *im,const struct syscall_frame *f,uint64_t top){
    uint64_t pte;const uint8_t *alias;
    return im&&im->ready&&f&&f->vector==128&&!f->error&&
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
    if(!t||!im||!im->ready)return 0;
    *t=(struct user_tasks){0};t->shared=1;
    for(unsigned i=0;i<USER_TASK_COUNT;i++)if(!task_init(&t->task[i],im,i,1))return 0;
    return 1;
}
int user_tasks_init(struct user_tasks *t,struct user_image *a,struct user_image *b){
    if(!t||!a||!b||a==b||!a->ready||!b->ready||!a->root||!b->root||
       a->root==b->root||!a->count||!b->count||
       a->count>USER_IMAGE_MAX_FRAMES||b->count>USER_IMAGE_MAX_FRAMES)return 0;
    /* Refuse shared allocator frames, even when the roots differ. */
    for(unsigned i=0;i<a->count;i++)for(unsigned j=0;j<b->count;j++)
        if(a->frames[i].phys==b->frames[j].phys||a->frames[i].bytes==b->frames[j].bytes)return 0;
    struct user_image *images[]={a,b};
    *t=(struct user_tasks){0};
    for(unsigned i=0;i<USER_TASK_COUNT;i++){
        if(!task_init(&t->task[i],images[i],i,0))return 0;
    }
    return 1;
}
int user_tasks_call(struct user_tasks *t,struct syscall_frame *f){
    if(!t||t->current>=USER_TASK_COUNT)return -1;
    struct user_task *p=&t->task[t->current];
    if(p->state!=TASK_RUNNING||!frame_valid(p->calls.image,f,p->stack_top))return -1;
    if(f->rax==NINJA_SYS_GETPID){f->rax=p->pid;return 0;}
    if(f->rax==NINJA_SYS_GETTID){f->rax=p->tid;return 0;}
    if(f->rax!=NINJA_SYS_YIELD){
        int64_t ret=user_syscall_dispatch(&p->calls,f->rax,f->rdi,f->rsi,f->rdx);
        if(!p->calls.exited){f->rax=(uint64_t)ret;return 0;}
        p->state=TASK_EXITED;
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
