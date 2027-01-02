#ifndef NINJA_USER_SYSCALL_H
#define NINJA_USER_SYSCALL_H
#include "user-image.h"
#include "user-abi.h"
/* Kernel-owned, bounded process file namespace. No disks or network access.
 * Two fixed names plus four private named /tmp objects. */
#define USER_FILE_SLOTS 4
#define USER_FILE_CAPACITY 512
#define USER_NAMED_FILES 4
#define USER_FILE_PATH 32
struct user_named_file {
    char path[USER_FILE_PATH];
    unsigned name_len,length;
    int readonly;
    uint8_t ram[USER_FILE_CAPACITY];
};
struct user_file_handle { uint64_t id; unsigned file,access,offset; };
struct user_files {
    struct user_image *owner;
    uint64_t next_id;
    struct user_file_handle handle[USER_FILE_SLOTS];
    uint8_t ram[USER_FILE_CAPACITY];
    unsigned length;
    struct user_named_file named[USER_NAMED_FILES];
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
int user_files_seed_readonly(struct user_files *files,const uint8_t *data,unsigned length);
void user_files_init(struct user_files *files,struct user_image *image);
int user_syscall_bind_files(struct user_syscall_state *s,struct user_files *files);
/* Only called with stable, kernel-owned tables and no concurrent mutation. */
int user_nt_irp_begin(struct user_image *im);
int user_nt_irp_begin_ioctl(struct user_image *im);
int user_nt_irp_begin_close(struct user_image *im);
int user_nt_irp_finish(struct user_image *im);
uint64_t user_nt_device_call(struct user_image *im,uint64_t nr,uint64_t a,uint64_t b,uint64_t c,uint64_t d,uint64_t sp);
uint64_t user_win_tls_call_at(struct user_syscall_state *s,uint64_t nr,uint64_t index,uint64_t value,uint64_t teb_base);
uint64_t user_win_tls_call(struct user_syscall_state *s,uint64_t nr,uint64_t index,uint64_t value);
uint64_t user_win_module_call(struct user_syscall_state *s,uint64_t nr,uint64_t a,uint64_t b);
uint64_t user_win_module_call_ex(struct user_syscall_state *s,uint64_t nr,uint64_t a,uint64_t b,uint64_t c,uint64_t teb_base);
uint64_t user_win_file_call(struct user_syscall_state *s,uint64_t nr,uint64_t a,uint64_t b,uint64_t c,uint64_t d,uint64_t sp);
int64_t user_syscall_dispatch(struct user_syscall_state *s,uint64_t number,
                              uint64_t a,uint64_t b,uint64_t c);
#endif
