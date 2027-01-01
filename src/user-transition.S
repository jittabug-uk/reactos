/* Single-CPU, synchronous, trusted QEMU fixture transition. No scheduler. */
.section .text,"ax"
.code64
.global user_probe_enter
.type user_probe_enter,@function
/* rdi = private CR3, rsi = entry, rdx = user stack, rcx = test selector. */
user_probe_enter:
    cli
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp,probe_kernel_rsp(%rip)
    movq %cr3,%rax
    movq %rax,probe_kernel_cr3(%rip)
    movq $1,probe_active(%rip)
    movq %rdi,%cr3
    pushq $0x23
    pushq %rdx
    pushq $2                 /* IF=0, IOPL=0, no kernel flags exposed */
    pushq $0x1b
    pushq %rsi
    movq %rcx,%rdi
    xor %eax,%eax
    xor %ebx,%ebx
    xor %ecx,%ecx
    xor %edx,%edx
    xor %esi,%esi
    xor %ebp,%ebp
    xor %r8d,%r8d
    xor %r9d,%r9d
    xor %r10d,%r10d
    xor %r11d,%r11d
    xor %r12d,%r12d
    xor %r13d,%r13d
    xor %r14d,%r14d
    xor %r15d,%r15d
    iretq
.size user_probe_enter,.-user_probe_enter

.global user_probe_enter_ms
.type user_probe_enter_ms,@function
/* rdi = private CR3, rsi = entry, rdx = user stack, rcx = first MS x64 argument, r8 = second. */
user_probe_enter_ms:
    xor %r9d,%r9d
    jmp user_probe_enter_ms3
.size user_probe_enter_ms,.-user_probe_enter_ms

.global user_probe_enter_ms3
.type user_probe_enter_ms3,@function
/* SysV sixth argument R9 is Microsoft x64 third argument R8. */
user_probe_enter_ms3:
    cli
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp,probe_kernel_rsp(%rip)
    movq %cr3,%rax
    movq %rax,probe_kernel_cr3(%rip)
    movq $1,probe_active(%rip)
    movq %rdi,%cr3
    pushq $0x23
    pushq %rdx
    pushq $2                 /* IF=0, IOPL=0, no kernel flags exposed */
    pushq $0x1b
    pushq %rsi
    movq %r8,%rdx
    xor %edi,%edi
    xor %eax,%eax
    xor %ebx,%ebx
    xor %esi,%esi
    xor %ebp,%ebp
    mov %r9,%r8
    xor %r9d,%r9d
    xor %r10d,%r10d
    xor %r11d,%r11d
    xor %r12d,%r12d
    xor %r13d,%r13d
    xor %r14d,%r14d
    xor %r15d,%r15d
    iretq
.size user_probe_enter_ms3,.-user_probe_enter_ms3

.global user_probe_int
user_probe_int:
    /* An interrupt from ring 3 has RIP,CS,RFLAGS,RSP,SS, no error. */
    testb $3,8(%rsp)
    jz .Lunexpected
    cmpq $1,probe_active(%rip)
    jne .Lunexpected
    pushq $0
    pushq $128
    /* Save all GPRs before calling C. DF is user-controlled; clear it on
     * entry. IRETQ restores the user's original flags on normal return. */
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rbp
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    cld
    movq %rsp,%rdi
    movq %rsp,%r12
    andq $-16,%rsp
    call user_probe_syscall
    movq %r12,%rsp
    test %eax,%eax
    /* POP does not modify flags. Keep the dispatch decision through restore. */
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rdi
    popq %rsi
    popq %rbp
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    jnz .Lreturn
    addq $16,%rsp
    iretq
.global user_probe_gp
user_probe_gp:
    testb $3,16(%rsp)
    jz isr_13
    cmpq $1,probe_active(%rip)
    jne isr_13
    pushq $13
    jmp .Lreturn
.global user_probe_pf
user_probe_pf:
    testb $3,16(%rsp)
    jz isr_14
    cmpq $1,probe_active(%rip)
    jne isr_14
    pushq $14
.Lreturn:
    cli
    cld
    /* vector, error, RIP, CS, RFLAGS, user RSP, SS */
    movq %rax,probe_result+0(%rip)
    movq %rdi,probe_result+8(%rip)
    movq 0(%rsp),%rax
    movq %rax,probe_result+16(%rip)
    movq 8(%rsp),%rax
    movq %rax,probe_result+24(%rip)
    movq 16(%rsp),%rax
    movq %rax,probe_result+32(%rip)
    movq 24(%rsp),%rax
    movq %rax,probe_result+40(%rip)
    movq 32(%rsp),%rax
    movq %rax,probe_result+48(%rip)
    movq 40(%rsp),%rax
    movq %rax,probe_result+56(%rip)
    movq %cr2,%rax
    movq %rax,probe_result+64(%rip)
    movq %cr3,%rax
    movq %rax,probe_result+72(%rip)
    movq probe_kernel_cr3(%rip),%rax
    movq %rax,%cr3
    movq probe_kernel_rsp(%rip),%rsp
    movq $0,probe_active(%rip)
    /* Long-mode privilege change can leave null SS; restore kernel selectors. */
    mov $0x10,%ax
    mov %ax,%ss
    mov %ax,%ds
    mov %ax,%es
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    ret
.Lunexpected:
    ud2
.section .bss
.balign 8
probe_kernel_rsp: .skip 8
probe_kernel_cr3: .skip 8
.global probe_active
probe_active: .skip 8
.global probe_result
probe_result: .skip 80
.section .note.GNU-stack,"",@progbits
