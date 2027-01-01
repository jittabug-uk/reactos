// Host execution of exact cooperative SDK synchronization code; only
// gettid/yield are adapted to real host threads. Native lifecycle is separate.
#include "../browser-source/ninja-port/sdk/include/ninja-thread.h"
#include "user-abi.h"
#include <atomic>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <thread>

thread_local uint64_t tid=1;
extern "C" long ninja_thread_test_call(uint64_t nr,uint64_t,uint64_t){
    if(nr==NINJA_SYS_GETTID)return tid;
    if(nr==NINJA_SYS_YIELD){std::this_thread::yield();return 0;}
    return -NINJA_ENOSYS;
}
int main(){
    for(unsigned i=0;i<100;++i){
        ninja_mutex m{};
        ninja_condition c{};
        int value=0;
        std::atomic<bool> tried{false};
        assert(ninja_mutex_lock(&m)==0);
        assert(ninja_mutex_trylock(&m)==EDEADLK);
        std::thread worker([&]{
            tid=2;
            assert(ninja_mutex_trylock(&m)==EBUSY);
            assert(ninja_mutex_unlock(&m)==EPERM);
            assert(ninja_condition_wait(&c,&m)==EPERM);
            tried.store(true,std::memory_order_release);
            assert(ninja_mutex_lock(&m)==0);
            value=42;
            assert(ninja_condition_notify(&c)==0);
            assert(ninja_mutex_unlock(&m)==0);
        });
        while(!tried.load(std::memory_order_acquire))std::this_thread::yield();
        assert(value==0);
        while(value==0)assert(ninja_condition_wait(&c,&m)==0);
        assert(value==42);
        assert(ninja_mutex_unlock(&m)==0);
        worker.join();
        assert(m.owner==0&&c.waiter==0);
    }
    ninja_thread t{};
    assert(ninja_thread_start(&t,[](void *p){return p;},nullptr)==ENOSYS);
    assert(!t.tid&&!t.entry&&!t.argument);
    assert(ninja_thread_join(&t,nullptr)==ESRCH);
    assert(ninja_mutex_lock(nullptr)==EINVAL);
    puts("PASS: native SDK mutex and condition wait, ownership errors, 100 contended wakeups");
}
