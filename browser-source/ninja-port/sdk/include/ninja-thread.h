#ifndef NINJA_SDK_THREAD_H
#define NINJA_SDK_THREAD_H
#include <stdint.h>
/* Trusted cooperative single-process ABI, one child thread, no timed waits.
 * Objects must be initialized to zero and remain alive until joined/unlocked.
 * Returns positive native errno values, not errno or -1. */
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint64_t tid;
    void *(*entry)(void *);
    void *argument;
    void *result;
} ninja_thread;
typedef struct { uint64_t owner; } ninja_mutex;
typedef struct { uint64_t waiter, sequence; } ninja_condition;
int ninja_thread_start(ninja_thread *, void *(*)(void *), void *);
int ninja_thread_join(ninja_thread *, void **);
uint64_t ninja_thread_self(void);
int ninja_thread_yield(void);
int ninja_mutex_trylock(ninja_mutex *);
int ninja_mutex_lock(ninja_mutex *);
int ninja_mutex_unlock(ninja_mutex *);
int ninja_condition_wait(ninja_condition *, ninja_mutex *);
int ninja_condition_notify(ninja_condition *);
#ifdef __cplusplus
}
#endif
#endif
