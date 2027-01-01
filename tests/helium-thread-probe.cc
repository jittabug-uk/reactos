// Native boot fixture, executes as the trusted parent and its child.
#include <ninja-thread.h>
#include <errno.h>
namespace {
struct Shared {
    ninja_mutex mutex;
    ninja_condition condition;
    int ready, failure;
};
void *worker(void *arg){
    auto *s=static_cast<Shared *>(arg);
    if(ninja_mutex_trylock(&s->mutex)!=EBUSY||
       ninja_mutex_unlock(&s->mutex)!=EPERM)s->failure=1;
    if(ninja_mutex_lock(&s->mutex)){s->failure=2;return nullptr;}
    s->ready=42;
    if(ninja_condition_notify(&s->condition)||ninja_mutex_unlock(&s->mutex))s->failure=3;
    return arg;
}
}
extern "C" int helium_thread_probe(){
    Shared state{};
    ninja_thread child{};
    if(ninja_thread_self()!=1||ninja_mutex_lock(&state.mutex)||
       ninja_mutex_trylock(&state.mutex)!=EDEADLK||
       ninja_condition_wait(nullptr,&state.mutex)!=EINVAL)return 1;
    if(ninja_thread_start(&child,worker,&state)||child.tid!=4||
       ninja_thread_start(&child,worker,&state)!=EBUSY)return 2;
    if(ninja_thread_yield()||state.ready||state.failure)return 3;
    // Worker has tried the locked mutex and yielded back to parent.
    // Wait releases the mutex, permitting it to acquire, signal, and exit.
    while(!state.ready)if(ninja_condition_wait(&state.condition,&state.mutex))return 4;
    if(state.ready!=42||state.failure||ninja_mutex_unlock(&state.mutex))return 5;
    void *result=nullptr;
    if(ninja_thread_join(&child,&result)||result!=&state||child.tid||
       ninja_thread_join(&child,nullptr)!=ESRCH)return 6;
    return 0;
}
