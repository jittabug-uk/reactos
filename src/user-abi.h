#ifndef NINJA_USER_ABI_H
#define NINJA_USER_ABI_H
/* Native Ninja AMD64 ABI v1. INT 0x80: RAX number, RDI/RSI/RDX arguments.
 * RAX signed result; other GPRs preserved. Not Linux or Windows syscall ABI. */
#define NINJA_ABI_VERSION 1
#define NINJA_SYS_EXIT 0
#define NINJA_SYS_VERSION 1
#define NINJA_SYS_WRITE 2
#define NINJA_SYS_INFO 3
#define NINJA_SYS_READ 4
#define NINJA_SYS_GETPID 5
#define NINJA_SYS_YIELD 6
#define NINJA_SYS_GETTID 7
#define NINJA_SYS_ALLOC 8
#define NINJA_SYS_FREE 9
#define NINJA_SYS_THREAD_START 10
#define NINJA_SYS_THREAD_JOIN 11
#define NINJA_SYS_OPEN 12
#define NINJA_SYS_CLOSE 13
#define NINJA_SYS_SEEK 14
#define NINJA_SYS_FSTAT 15
#define NINJA_SYS_GETTLS 16
#define NINJA_SYS_UNLINK 17
/* Private Win32 bridge, not NT syscall numbers. */
#define NINJA_SYS_WIN_ALLOC 18
#define NINJA_SYS_WIN_FREE 19
#define NINJA_SYS_WIN_CREATE 20
#define NINJA_SYS_WIN_READ 21
#define NINJA_SYS_WIN_WRITE 22
#define NINJA_SYS_WIN_CLOSE 23
#define NINJA_SYS_WIN_MODULE 24
#define NINJA_SYS_WIN_PROC 25
/* Original PE TLS fixture state values. */
#define NINJA_WIN_TLS_INIT 0x11223344
#define NINJA_WIN_TLS_ATTACHED 0x13579bdf
#define NINJA_WIN_TLS_RAN 0x2468ace0
#define NINJA_WIN_TLS_DETACHED 0x76543210
#define NINJA_SYS_NT_DEVICE_CREATE 26
#define NINJA_SYS_NT_DEVICE_DELETE 27
#define NINJA_SYS_NT_IRP_COMPLETE 28
#define NINJA_SYS_WIN_TLS_ALLOC 29
#define NINJA_SYS_WIN_TLS_FREE 30
#define NINJA_SYS_WIN_TLS_GET 31
#define NINJA_SYS_WIN_TLS_SET 32
#define NINJA_SYS_WIN_HEAP_ALLOC 33
#define NINJA_SYS_WIN_HEAP_FREE 34
#define NINJA_SYS_WIN_HEAP_REALLOC 35
#define NINJA_SYS_WIN_HEAP_SIZE 36
#define NINJA_SYS_WIN_THREAD_CREATE 37
#define NINJA_SYS_WIN_THREAD_WAIT 38
#define NINJA_SYS_WIN_THREAD_CODE 39
#define NINJA_SYS_WIN_THREAD_EXIT 40
#define NINJA_SYS_NT_POOL_ALLOC 41
#define NINJA_SYS_NT_POOL_FREE 42
#define NINJA_SYS_NT_LINK_CREATE 43
#define NINJA_SYS_NT_LINK_DELETE 44
#define NINJA_SYS_WIN_EVENT_CREATE 45
#define NINJA_SYS_WIN_EVENT_SET 46
#define NINJA_SYS_WIN_EVENT_RESET 47
#define NINJA_SYS_WIN_MODULE_A 48
#define NINJA_SYS_WIN_LOAD_W 49
#define NINJA_SYS_WIN_LOAD_A 50
#define NINJA_SYS_WIN_FREE_LIBRARY 51
#define NINJA_SYS_WIN_MODULE_FILENAME_W 52
#define NINJA_SYS_WIN_MODULE_FILENAME_A 53
#define NINJA_NT_POOL_NONPAGED 0x40
#define NINJA_NT_POOL_TEST_TAG 0x616a694e
/* Reviewed private METHOD_BUFFERED control request, not hardware I/O. */
#define NINJA_NT_TEST_IOCTL 0x222000
#define NINJA_NT_TEST_INPUT 0x4e494e4a
#define NINJA_NT_TEST_XOR 0x01020304
#define NINJA_NT_TEST_OUTPUT (NINJA_NT_TEST_INPUT ^ NINJA_NT_TEST_XOR)
/* Anonymous RW/NX heap geometry for ABI v1. */
#define NINJA_ABI_PAGE_SIZE 4096u
#define NINJA_HEAP_MAX_PAGES 1024u
#define NINJA_OPEN_READ 1
#define NINJA_OPEN_WRITE 2
/* Optional flags for writable RAM objects. */
#define NINJA_OPEN_TRUNC 0x10
#define NINJA_OPEN_APPEND 0x20
#define NINJA_OPEN_CREATE 0x40
#define NINJA_OPEN_EXCL 0x80
#define NINJA_FILE_STAT_SIZE 16
#define NINJA_ENOENT 2
#define NINJA_EACCES 13
#define NINJA_EMFILE 24
#define NINJA_EBUSY 16
#define NINJA_EEXIST 17
#define NINJA_ESRCH 3
#define NINJA_EIO 5
#define NINJA_ENOMEM 12
#define NINJA_IO_LIMIT 256
#define NINJA_INFO_SIZE 24
#define NINJA_EBADF 9
#define NINJA_EFAULT 14
#define NINJA_EINVAL 22
#define NINJA_ENOSPC 28
#define NINJA_ENOSYS 38
#ifndef __ASSEMBLER__
#include <stdint.h>
struct ninja_abi_info {
    uint64_t version, io_limit, features;
};
#define NINJA_FEATURE_TEST_STREAM 1
#define NINJA_FEATURE_COOPERATIVE_TASKS 2
#define NINJA_FEATURE_HEAP 4
#define NINJA_FEATURE_THREADS 8
#define NINJA_FEATURE_FXSAVE_TLS 16
#define NINJA_FEATURE_THREAD_LIFECYCLE 32
#define NINJA_FEATURE_FILES 64
struct ninja_file_stat { uint64_t size,access; };
#ifdef __cplusplus
static_assert(sizeof(struct ninja_file_stat)==NINJA_FILE_STAT_SIZE,"file stat layout");
static_assert(sizeof(struct ninja_abi_info)==NINJA_INFO_SIZE,"ABI layout");
#else
_Static_assert(sizeof(struct ninja_file_stat)==NINJA_FILE_STAT_SIZE,"file stat layout");
_Static_assert(sizeof(struct ninja_abi_info)==NINJA_INFO_SIZE,"ABI layout");
#endif
#endif
#endif
