/* Native cooperative threading adapter. Not POSIX pthread or SMP support. */
#include "user-abi.h"
#include <ninja-thread.h>
#include <errno.h>

namespace {
#ifdef NINJA_THREAD_HOST_TEST
extern "C" long ninja_thread_test_call(uint64_t,uint64_t,uint64_t);
#endif
long call(uint64_t n,uint64_t a=0,uint64_t b=0){
#ifdef NINJA_THREAD_HOST_TEST
    return ninja_thread_test_call(n,a,b);
#else
    __asm__ volatile("int $0x80":"+a"(n):"D"(a),"S"(b),"d"(0ULL):"cc","memory");
    return static_cast<long>(n);
#endif
}
int error(long value){return value<0?static_cast<int>(-value):0;}
}
extern "C" void ninja_thread_trampoline();
#ifndef NINJA_THREAD_HOST_TEST
// Kernel starts with RSP aligned, not the SysV call-entry RSP+8 alignment.
asm(".pushsection .text\n"
    ".global ninja_thread_trampoline\n"
    "ninja_thread_trampoline:\n"
    "call ninja_thread_run\n"
    "ud2\n"
    ".popsection\n");
#else
// Host test drives the native synchronization routines, not native start/join.
extern "C" void ninja_thread_trampoline(){__builtin_trap();}
#endif
extern "C" [[noreturn]] void ninja_thread_run(ninja_thread *t){
    if(!t||!t->entry)__builtin_trap();
    t->result=t->entry(t->argument);
    call(NINJA_SYS_EXIT,0);
    __builtin_trap();
}
extern "C" uint64_t ninja_thread_self(){
    long id=call(NINJA_SYS_GETTID);
    return id>0?static_cast<uint64_t>(id):0;
}
extern "C" int ninja_thread_yield(){return error(call(NINJA_SYS_YIELD));}
extern "C" int ninja_thread_start(ninja_thread *t,void *(*entry)(void *),void *arg){
    if(!t||!entry)return EINVAL;
    if(t->tid)return EBUSY;
    // Kernel only permits the parent to start a second task, which cannot
    // execute before the parent explicitly yields or joins.
    t->entry=entry;t->argument=arg;t->result=nullptr;
    long id=call(NINJA_SYS_THREAD_START,reinterpret_cast<uint64_t>(ninja_thread_trampoline),
                 reinterpret_cast<uint64_t>(t));
    if(id<=0){t->entry=nullptr;t->argument=nullptr;return id<0?error(id):EIO;}
    t->tid=static_cast<uint64_t>(id);
    return 0;
}
extern "C" int ninja_thread_join(ninja_thread *t,void **result){
    if(!t||!t->tid)return ESRCH;
    if(t->tid==ninja_thread_self())return EDEADLK;
    long status=call(NINJA_SYS_THREAD_JOIN,t->tid);
    if(status<0)return error(status);
    if(result)*result=t->result;
    *t={};
    return status==0?0:EIO;
}
extern "C" int ninja_mutex_trylock(ninja_mutex *m){
    if(!m)return EINVAL;
    uint64_t self=ninja_thread_self(),expected=0;
    if(!self)return ENOSYS;
    if(__atomic_compare_exchange_n(&m->owner,&expected,self,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return 0;
    return expected==self?EDEADLK:EBUSY;
}
extern "C" int ninja_mutex_lock(ninja_mutex *m){
    for(;;){
        int r=ninja_mutex_trylock(m);
        if(r!=EBUSY)return r;
        r=ninja_thread_yield();if(r)return r;
    }
}
extern "C" int ninja_mutex_unlock(ninja_mutex *m){
    if(!m)return EINVAL;
    uint64_t self=ninja_thread_self(),expected=self;
    if(!self)return ENOSYS;
    return __atomic_compare_exchange_n(&m->owner,&expected,0,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED)?0:EPERM;
}
extern "C" int ninja_condition_wait(ninja_condition *c,ninja_mutex *m){
    if(!c||!m)return EINVAL;
    uint64_t self=ninja_thread_self(),expected=0;
    if(!self)return ENOSYS;
    if(__atomic_load_n(&m->owner,__ATOMIC_RELAXED)!=self)return EPERM;
    uint64_t seq=__atomic_load_n(&c->sequence,__ATOMIC_ACQUIRE);
    if(!__atomic_compare_exchange_n(&c->waiter,&expected,self,false,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))
        return EBUSY;
    int r=ninja_mutex_unlock(m);
    if(r){__atomic_store_n(&c->waiter,0,__ATOMIC_RELEASE);return r;}
    while(__atomic_load_n(&c->sequence,__ATOMIC_ACQUIRE)==seq){
        r=ninja_thread_yield();if(r)break;
    }
    int locked=ninja_mutex_lock(m);
    __atomic_store_n(&c->waiter,0,__ATOMIC_RELEASE);
    return locked?locked:r;
}
extern "C" int ninja_condition_notify(ninja_condition *c){
    if(!c)return EINVAL;
    __atomic_fetch_add(&c->sequence,1,__ATOMIC_RELEASE);
    return 0;
}
