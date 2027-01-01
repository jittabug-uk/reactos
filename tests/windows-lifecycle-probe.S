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
    mov %rax,%r10
    mov 0x10(%r10),%rax
    cmpw $0x5a4d,(%rax)
    jne bad_env
    /* Walk the documented circular InMemoryOrder module list both ways. */
    mov 0x18(%r10),%r11
    lea 0x20(%r11),%r11
    mov (%r11),%r8
    mov 8(%r11),%r9
    cmp %r11,8(%r8)
    jne bad_env
    cmp %r9,(%r8)
    jne bad_env
    cmp %r8,8(%r9)
    jne bad_env
    cmp %r11,(%r9)
    jne bad_env
    cmp %rax,0x20(%r8)
    jne bad_env
    mov 0x20(%r9),%rdx
    cmpw $0x5a4d,(%rdx)
    jne bad_env
    sub %rax,%rdx
    cmp $0x80000,%rdx
    jne bad_env
    /* Module name and process parameters must be actual UTF-16 data. */
    cmpw $42,0x38(%r9)
    jne bad_env
    mov 0x40(%r9),%rdx
    cmpw $'C',(%rdx)
    jne bad_env
    cmpw $'k',18(%rdx)
    jne bad_env
    cmpw $0,42(%rdx)
    jne bad_env
    mov 0x20(%r10),%r11
    cmpw $72,0x60(%r11)
    jne bad_env
    mov 0x68(%r11),%rdx
    cmpw $'C',(%rdx)
    jne bad_env
    cmpw $0,72(%rdx)
    jne bad_env
    cmpw $78,0x70(%r11)
    jne bad_env
    mov 0x78(%r11),%rdx
    cmpw $'w',(%rdx)
    jne bad_env
    cmpw $'-',56(%rdx)
    jne bad_env
    cmpw $0,78(%rdx)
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
