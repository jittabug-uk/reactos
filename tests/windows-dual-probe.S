/* Real PE imports in two independently linked modules. Validate the
 * three-module PEB, call the NTDLL import and its dynamically resolved
 * address, and terminate using the actual Kernel32 process service. */
.text
.global windows_dual_entry
windows_dual_entry:
    sub $56,%rsp
    mov %gs:0x60,%rax
    test %rax,%rax
    jz fail
    mov 0x18(%rax),%rax
    lea 0x20(%rax),%r10
    mov (%r10),%r11
    mov (%r11),%r11
    mov (%r11),%r11
    cmp %r10,(%r11)
    jne fail
    mov 0x20(%r11),%rax
    movabs $0x1000000c0000,%rcx
    cmp %rcx,%rax
    jne fail
    cmpw $0x5a4d,(%rax)
    jne fail
    lea 32(%rsp),%rcx
    lea name(%rip),%rdx
    call *__imp_RtlInitUnicodeString(%rip)
    cmpw $4,32(%rsp)
    jne fail
    cmpw $6,34(%rsp)
    jne fail
    lea name(%rip),%rax
    cmp %rax,40(%rsp)
    jne fail
    lea module(%rip),%rcx
    call *__imp_GetModuleHandleW(%rip)
    movabs $0x1000000c0000,%rcx
    cmp %rcx,%rax
    jne fail
    mov %rax,%rcx
    lea symbol(%rip),%rdx
    call *__imp_GetProcAddress(%rip)
    cmp __imp_RtlInitUnicodeString(%rip),%rax
    jne fail
    lea 32(%rsp),%rcx
    xor %edx,%edx
    call *%rax
    cmpq $0,32(%rsp)
    jne fail
    cmpq $0,40(%rsp)
    jne fail
    call *__imp_GetCommandLineW(%rip)
    test %rax,%rax
    jz fail
    cmpw $119,(%rax)
    jne fail
    movl $0x04030201,32(%rsp)
    lea 33(%rsp),%rcx
    lea 32(%rsp),%rdx
    mov $3,%r8d
    call *__imp_RtlMoveMemory(%rip)
    cmpl $0x03020101,32(%rsp)
    jne fail
    call *__imp_GetCurrentProcessId(%rip)
    cmp %gs:0x40,%rax
    jne fail
    cmp $2,%eax
    jne fail
    mov $0x4e54,%ecx
    call *__imp_ExitProcess(%rip)
fail:
    xor %ecx,%ecx
    call *__imp_ExitProcess(%rip)
    add $56,%rsp
    ret
name: .short 78,84,0
module: .short 78,84,68,76,76,46,68,76,76,0
symbol: .asciz "RtlInitUnicodeString"
