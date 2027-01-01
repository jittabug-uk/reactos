/* Real three-import Win32 fixture. The executable has no native syscalls. */
.text
.global windows_lifecycle_entry
windows_lifecycle_entry:
    sub $40,%rsp
    call *__imp_GetCurrentProcessId(%rip)
    mov %eax,32(%rsp)
    call *__imp_GetCurrentThreadId(%rip)
    mov 32(%rsp),%ecx
    shl $8,%ecx
    or %eax,%ecx
    call *__imp_ExitProcess(%rip)
    ud2
