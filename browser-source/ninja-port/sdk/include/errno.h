#ifndef NINJA_SDK_ERRNO_H
#define NINJA_SDK_ERRNO_H
/* Native SDK prototype: errno is kept in the current Ninja TLS page. */
#ifdef __cplusplus
extern "C" {
#endif
int *ninja_errno_location(void);
#ifdef __cplusplus
}
#endif
#define errno (*ninja_errno_location())
#define EPERM 1
#define ENOENT 2
#define ESRCH 3
#define EINTR 4
#define EIO 5
#define EBADF 9
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define EINVAL 22
#define EMFILE 24
#define ENOSPC 28
#define EDEADLK 35
#define ENOSYS 38
#endif
