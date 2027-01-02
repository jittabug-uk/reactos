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

/* Preserve Windows nonvolatile RSI/RDI while adapting the calling convention. */
.global VirtualAlloc
VirtualAlloc:
    push %rdi
    push %rsi
    mov %rcx,%rdi
    mov %rdx,%rsi
    mov %r8d,%edx
    mov %r9d,%r10d
    mov $NINJA_SYS_WIN_ALLOC,%eax
    int $0x80
    pop %rsi
    pop %rdi
    ret
.global VirtualFree
VirtualFree:
    push %rdi
    push %rsi
    mov %rcx,%rdi
    mov %rdx,%rsi
    mov %r8d,%edx
    mov $NINJA_SYS_WIN_FREE,%eax
    int $0x80
    pop %rsi
    pop %rdi
    ret
.global GetLastError
GetLastError:
    mov %gs:0x68,%eax
    ret

/* Keep original Microsoft x64 registers and stack arguments intact.
 * The kernel checks the caller's stack and all user buffers. */
.global CreateFileW
CreateFileW:
    mov $NINJA_SYS_WIN_CREATE,%eax
    int $0x80
    ret
.global ReadFile
ReadFile:
    mov $NINJA_SYS_WIN_READ,%eax
    int $0x80
    ret
.global WriteFile
WriteFile:
    mov $NINJA_SYS_WIN_WRITE,%eax
    int $0x80
    ret
.global CloseHandle
CloseHandle:
    mov $NINJA_SYS_WIN_CLOSE,%eax
    int $0x80
    ret

.global GetModuleHandleW
GetModuleHandleW:
    mov $NINJA_SYS_WIN_MODULE,%eax
    int $0x80
    ret
.global GetProcAddress
GetProcAddress:
    mov $NINJA_SYS_WIN_PROC,%eax
    int $0x80
    ret
.global GetCommandLineW
GetCommandLineW:
    mov %gs:0x60,%rax
    mov 0x20(%rax),%rax
    mov 0x78(%rax),%rax
#ifdef NINJA_DUAL_DEP
    /* Both DLLs are loaded and NTDLL attached before this service runs.
     * Use the genuine dependency IAT for the Unicode initializer. */
    sub $56,%rsp
    mov %rax,%rdx
    lea 32(%rsp),%rcx
    call *__imp_RtlInitUnicodeString(%rip)
    mov 40(%rsp),%rax
    add $56,%rsp
#endif
    ret
.global SetLastError
SetLastError:
    mov %ecx,%gs:0x68
    ret

#ifdef NINJA_DUAL_DEP
.global TlsAlloc
TlsAlloc:
    mov $NINJA_SYS_WIN_TLS_ALLOC,%eax
    int $0x80
    ret
.global TlsFree
TlsFree:
    mov %ecx,%ecx
    mov $NINJA_SYS_WIN_TLS_FREE,%eax
    int $0x80
    ret
.global TlsGetValue
TlsGetValue:
    mov %ecx,%ecx
    mov $NINJA_SYS_WIN_TLS_GET,%eax
    int $0x80
    ret
.global TlsSetValue
TlsSetValue:
    mov %ecx,%ecx
    mov $NINJA_SYS_WIN_TLS_SET,%eax
    int $0x80
    ret
#endif

#ifdef NINJA_DUAL_DEP
.global GetProcessHeap
GetProcessHeap:
    mov %gs:0x60,%rax
    mov 0x30(%rax),%rax
    ret
.global HeapAlloc
HeapAlloc:
    mov %edx,%edx
    mov $NINJA_SYS_WIN_HEAP_ALLOC,%eax
    int $0x80
    ret
.global HeapFree
HeapFree:
    mov %edx,%edx
    mov $NINJA_SYS_WIN_HEAP_FREE,%eax
    int $0x80
    ret
.global HeapReAlloc
HeapReAlloc:
    mov %edx,%edx
    mov $NINJA_SYS_WIN_HEAP_REALLOC,%eax
    int $0x80
    ret
.global HeapSize
HeapSize:
    mov %edx,%edx
    mov $NINJA_SYS_WIN_HEAP_SIZE,%eax
    int $0x80
    ret
#endif

#ifdef NINJA_DUAL_DEP
.global CreateThread
CreateThread:
    mov $NINJA_SYS_WIN_THREAD_CREATE,%eax
    int $0x80
    ret
.global WaitForSingleObject
WaitForSingleObject:
    mov %edx,%edx
    mov $NINJA_SYS_WIN_THREAD_WAIT,%eax
    int $0x80
    ret
.global GetExitCodeThread
GetExitCodeThread:
    mov $NINJA_SYS_WIN_THREAD_CODE,%eax
    int $0x80
    ret
.global ExitThread
ExitThread:
    mov %ecx,%ecx
    mov $NINJA_SYS_WIN_THREAD_EXIT,%eax
    int $0x80
    ud2
.global NinjaThreadStart
NinjaThreadStart:
    sub $40,%rsp
    mov %rcx,%rax
    mov %rdx,%rcx
    call *%rax
    mov %eax,%ecx
    jmp ExitThread
#endif

#ifdef NINJA_DUAL_DEP
.global CreateEventW
CreateEventW:
    mov %edx,%edx
    mov %r8d,%r8d
    mov $NINJA_SYS_WIN_EVENT_CREATE,%eax
    int $0x80
    ret
.global SetEvent
SetEvent:
    mov $NINJA_SYS_WIN_EVENT_SET,%eax
    int $0x80
    ret
.global ResetEvent
ResetEvent:
    mov $NINJA_SYS_WIN_EVENT_RESET,%eax
    int $0x80
    ret
#endif

#ifdef NINJA_DUAL_DEP
.global GetModuleHandleA
GetModuleHandleA:
    mov $NINJA_SYS_WIN_MODULE_A,%eax
    int $0x80
    ret
.global LoadLibraryW
LoadLibraryW:
    mov $NINJA_SYS_WIN_LOAD_W,%eax
    int $0x80
    ret
.global LoadLibraryA
LoadLibraryA:
    mov $NINJA_SYS_WIN_LOAD_A,%eax
    int $0x80
    ret
.global FreeLibrary
FreeLibrary:
    mov $NINJA_SYS_WIN_FREE_LIBRARY,%eax
    int $0x80
    ret
.global GetModuleFileNameW
GetModuleFileNameW:
    mov %r8d,%r8d
    mov $NINJA_SYS_WIN_MODULE_FILENAME_W,%eax
    int $0x80
    ret
.global GetModuleFileNameA
GetModuleFileNameA:
    mov %r8d,%r8d
    mov $NINJA_SYS_WIN_MODULE_FILENAME_A,%eax
    int $0x80
    ret
#endif
