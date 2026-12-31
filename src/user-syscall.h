#ifndef NINJA_USER_SYSCALL_H
#define NINJA_USER_SYSCALL_H
#include "user-image.h"
#include "user-abi.h"
/* Kernel-owned, bounded process file namespace. No disks or network access.
 * Two fixed names: read-only boot data and a writable process-local RAM file. */
#define USER_FILE_SLOTS 4
#define USER_FILE_CAPACITY 512
struct user_file_handle { uint64_t id; unsigned file,access,offset; };
struct user_files {
    struct user_image *owner;
    uint64_t next_id;
    struct user_file_handle handle[USER_FILE_SLOTS];
    uint8_t ram[USER_FILE_CAPACITY];
    unsigned length;
};
/* The fd 0/1 stream remains a test mailbox. File handles live in the
 * kernel-owned process table, shared by threads in that same image. */
struct user_syscall_state {
    struct user_image *image;
    struct user_files *files;
    uint8_t stream[NINJA_IO_LIMIT];
    size_t written, consumed;
    unsigned calls;
    uint64_t features;
    int exited;
    uint64_t exit_status;
};
void user_syscall_init(struct user_syscall_state *s,struct user_image *image);
void user_files_init(struct user_files *files,struct user_image *image);
int user_syscall_bind_files(struct user_syscall_state *s,struct user_files *files);
/* Only called with stable, kernel-owned tables and no concurrent mutation. */
int64_t user_syscall_dispatch(struct user_syscall_state *s,uint64_t number,
                              uint64_t a,uint64_t b,uint64_t c);
#endif
