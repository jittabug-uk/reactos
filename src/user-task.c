#include "user-task.h"

int user_task_frame_valid(const struct user_image *im,const struct syscall_frame *f){
    uint64_t pte;const uint8_t *alias;
    return im&&im->ready&&f&&f->vector==128&&!f->error&&
        f->cs==0x1b&&f->ss==0x23&&
        f->rsp>=im->stack_top-USER_IMAGE_STACK_PAGES*USER_IMAGE_PAGE&&
        f->rsp<=im->stack_top&&
        !(f->flags&((3u<<12)|(1u<<9)|(1u<<14)|(1u<<17)))&&
        (f->flags&2)&&user_image_lookup(im,f->rip,&pte,&alias)&&
        !(pte&(USER_IMAGE_PTE_NX|USER_IMAGE_PTE_WRITE));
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
        struct user_task *p=&t->task[i];
        user_syscall_init(&p->calls,images[i]);
        p->calls.features|=NINJA_FEATURE_COOPERATIVE_TASKS;
        p->frame=(struct syscall_frame){.rdi=7,.vector=128,.rip=images[i]->entry,
            .cs=0x1b,.flags=2,.rsp=images[i]->stack_top,.ss=0x23};
        if(!user_task_frame_valid(images[i],&p->frame))return 0;
        p->state=i?TASK_RUNNABLE:TASK_RUNNING;
    }
    return 1;
}
int user_tasks_call(struct user_tasks *t,struct syscall_frame *f){
    if(!t||t->current>=USER_TASK_COUNT)return -1;
    struct user_task *p=&t->task[t->current];
    if(p->state!=TASK_RUNNING||!user_task_frame_valid(p->calls.image,f))return -1;
    if(f->rax==NINJA_SYS_GETPID){f->rax=t->current+1;return 0;}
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
        if(!user_task_frame_valid(q->calls.image,&q->frame))return -1;
        if(next!=t->current)t->switches++;
        q->state=TASK_RUNNING;t->current=next;*f=q->frame;return 0;
    }
    return 1;
}
