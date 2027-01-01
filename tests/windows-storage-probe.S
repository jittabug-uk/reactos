/* Trusted Windows-format disk snapshot reader. Returns FNV-1a of the
 * actual bytes through the imported ExitProcess, not a fixed answer. */
.text
.global windows_storage_entry
windows_storage_entry:
    sub $328,%rsp
    lea path(%rip),%rcx
    mov $0x80000000,%edx
    xor %r8d,%r8d
    xor %r9d,%r9d
    movq $3,32(%rsp)
    movq $0x80,40(%rsp)
    movq $0,48(%rsp)
    call *__imp_CreateFileW(%rip)
    cmp $-1,%rax
    je bad
    mov %rax,%r12
    mov %r12,%rcx
    lea 64(%rsp),%rdx
    mov $256,%r8d
    lea 56(%rsp),%r9
    movq $0,32(%rsp)
    call *__imp_ReadFile(%rip)
    cmp $1,%eax
    jne bad
    mov 56(%rsp),%ecx
    cmp $256,%ecx
    ja bad
    mov $2166136261,%r13d
    lea 64(%rsp),%rdx
    test %ecx,%ecx
    jz eof
loop_hash:
    movzbl (%rdx),%eax
    xor %eax,%r13d
    imul $16777619,%r13d,%r13d
    inc %rdx
    dec %ecx
    jnz loop_hash
eof:
    mov %r12,%rcx
    lea 64(%rsp),%rdx
    mov $256,%r8d
    lea 56(%rsp),%r9
    movq $0,32(%rsp)
    call *__imp_ReadFile(%rip)
    cmp $1,%eax
    jne bad
    cmpl $0,56(%rsp)
    jne bad
    mov %r12,%rcx
    call *__imp_CloseHandle(%rip)
    cmp $1,%eax
    jne bad
    mov %r13d,%ecx
    call *__imp_ExitProcess(%rip)
bad:
    ud2
.balign 2
path: .short 67,58,92,78,105,110,106,97,92,100,105,115,107,46,116,120,116,0
