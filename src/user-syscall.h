#ifndef NINJA_USER_SYSCALL_H
#define NINJA_USER_SYSCALL_H
#include "user-image.h"
#include "user-abi.h"
/* Single-owner synchronous session. No device, file or network handles yet.
 * The read/write stream is a bounded per-session test mailbox, not a console. */
struct user_syscall_state {
    struct user_image *image;
    uint8_t stream[NINJA_IO_LIMIT];
    size_t written, consumed;
    unsigned calls;
    uint64_t features;
    int exited;
    uint64_t exit_status;
};
void user_syscall_init(struct user_syscall_state *s,struct user_image *image);
/* Only called with stable, kernel-owned tables and no concurrent mutation. */
int64_t user_syscall_dispatch(struct user_syscall_state *s,uint64_t number,
                              uint64_t a,uint64_t b,uint64_t c);
#endif
