/* Original, narrow Kernel32 compatibility implementation.
 * Windows process/thread identity and controlled single-thread ExitProcess under Microsoft x64 ABI.
 * Query the existing kernel-owned process context through Ninja's native
 * ABI. Windows applications import this export, not the native interrupt.
 * This is not a Windows syscall ABI or a complete Windows system DLL. */
#include "user-abi.h"
.text
.global GetCurrentProcessId
GetCurrentProcessId:
    mov $NINJA_SYS_GETPID,%eax
    int $0x80
    mov %eax,%eax
    ret
.global GetCurrentThreadId
GetCurrentThreadId:
    mov $NINJA_SYS_GETTID,%eax
    int $0x80
    mov %eax,%eax
    ret
.global ExitProcess
ExitProcess:
    mov %ecx,%edi
    mov $NINJA_SYS_EXIT,%eax
    int $0x80
    ud2
