/* Real three-import Win32 fixture. The executable has no native syscalls. */
.text
.global windows_lifecycle_entry
windows_lifecycle_entry:
    /* Validate GS-based Windows process/thread environment directly. */
    mov %gs:0x30,%rax
    test %rax,%rax
    jz bad_env
    cmp %rax,0x30(%rax)
    jne bad_env
    mov %gs:0x60,%rax
    test %rax,%rax
    jz bad_env
    mov 0x10(%rax),%rax
    cmpw $0x5a4d,(%rax)
    jne bad_env
    cmp %gs:0x08,%rsp
    jae bad_env
    cmp %gs:0x10,%rsp
    jb bad_env
    sub $40,%rsp
    call *__imp_GetCurrentProcessId(%rip)
    cmp %gs:0x40,%eax
    jne bad_env
    mov %eax,32(%rsp)
    call *__imp_GetCurrentThreadId(%rip)
    cmp %gs:0x48,%eax
    jne bad_env
    mov 32(%rsp),%ecx
    shl $8,%ecx
    or %eax,%ecx
    call *__imp_ExitProcess(%rip)
bad_env:
    ud2
