#ifndef NINJA_USER_TASK_H
#define NINJA_USER_TASK_H
#include "user-syscall.h"
/* Kernel-owned frame from INT 0x80; matches user-transition.S exactly. */
struct syscall_frame {
    uint64_t r15,r14,r13,r12,r11,r10,r9,r8,rdi,rsi,rbp,rdx,rcx,rbx,rax;
    uint64_t vector,error,rip,cs,flags,rsp,ss;
};
_Static_assert(offsetof(struct syscall_frame,rax)==112,"syscall GPR frame");
_Static_assert(offsetof(struct syscall_frame,rip)==136,"syscall iret frame");
_Static_assert(sizeof(struct syscall_frame)==176,"syscall frame size");
#define USER_TASK_COUNT 2
#define USER_WIN_EVENT_COUNT 8u
struct user_win_event {uint64_t handle;int manual,signaled;};
enum task_state { TASK_EMPTY,TASK_RUNNABLE,TASK_RUNNING,TASK_WAITING,TASK_EXITED };
struct user_task {
    struct syscall_frame frame;
    struct user_syscall_state calls;
    enum task_state state;
    unsigned yields;
    uint64_t stack_top,pid,tid,tls_base;
    _Alignas(16) uint8_t fx[512];
};
struct user_tasks {
    struct user_task task[USER_TASK_COUNT];
    struct user_files files;
    struct user_files win_files[USER_TASK_COUNT];
    unsigned current,switches;
    int shared,dynamic,win_threads;
    uint64_t next_tid,win_thread_handle,next_event_id,wait_event_handle;
    struct user_win_event win_event[USER_WIN_EVENT_COUNT];
};
/* Only synchronous, kernel-owned, trusted fixture images. */
int user_win_thread_session_init(struct user_tasks *t,struct user_image *im);
int user_tasks_init(struct user_tasks *t,struct user_image *a,struct user_image *b);
int user_threads_init(struct user_tasks *t,struct user_image *im);
int user_thread_session_init(struct user_tasks *t,struct user_image *im);
int user_task_frame_valid(const struct user_image *im,const struct syscall_frame *f);
/* 0 resume (possibly another task), 1 all exited, -1 invalid context. */
int user_tasks_call(struct user_tasks *t,struct syscall_frame *f);
#endif
