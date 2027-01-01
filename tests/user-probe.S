/* Fixed trusted ELF test fixture. No arbitrary user programs are admitted. */
#include "../src/user-abi.h"
.section .text,"ax"
.global _start
_start:
    nop
    cmp $0,%rdi
    je 1f
    cmp $1,%rdi
    je 2f
    cmp $2,%rdi
    je 3f
    cmp $3,%rdi
    je 4f
    cmp $4,%rdi
    je 5f
    cmp $5,%rdi
    je 6f
    cmp $6,%rdi
    je 7f
    cmp $7,%rdi
    je .Ltask
    cmp $8,%rdi
    je .Lthread
    cmp $9,%rdi
    je .Llifecycle
    ud2
1:  movabs $0x1122334455667788,%rax
    cmp %rax,probe_data(%rip)
    jne 8f
    cmpb $'N',probe_ro(%rip)
    jne 8f
    push %rax
    pop %rcx
    cmp %rax,%rcx
    jne 8f
    /* Ordinary services resume ring 3, preserving non-result registers. */
    movabs $0xabcdef1234567890,%r12
    mov %r12,%r11
    mov $NINJA_SYS_VERSION,%eax
    std
    int $0x80
    pushfq
    pop %rcx
    cld
    test $0x400,%rcx
    jz 8f
    cmp $NINJA_ABI_VERSION,%rax
    jne 8f
    cmp %r12,%r11
    jne 8f
    mov $NINJA_SYS_WRITE,%eax
    mov $1,%edi
    lea probe_ro(%rip),%rsi
    mov $10,%edx
    int $0x80
    cmp $10,%rax
    jne 8f
    mov $NINJA_SYS_INFO,%eax
    lea probe_info(%rip),%rdi
    mov $NINJA_INFO_SIZE,%esi
    int $0x80
    cmp $NINJA_INFO_SIZE,%rax
    jne 8f
    cmpq $NINJA_ABI_VERSION,probe_info(%rip)
    jne 8f
    cmpq $NINJA_IO_LIMIT,probe_info+8(%rip)
    jne 8f
    cmpq $1,probe_info+16(%rip)
    jne 8f
    mov $NINJA_SYS_READ,%eax
    xor %edi,%edi
    lea probe_info(%rip),%rsi
    mov $10,%edx
    int $0x80
    cmp $10,%rax
    jne 8f
    mov probe_ro(%rip),%rax
    cmp %rax,probe_info(%rip)
    jne 8f
    mov probe_ro+8(%rip),%ax
    cmp %ax,probe_info+8(%rip)
    jne 8f
    mov $NINJA_SYS_WRITE,%eax
    mov $1,%edi
    mov $0x100000,%esi
    mov $1,%edx
    int $0x80
    cmp $-NINJA_EFAULT,%rax
    jne 8f
    mov $NINJA_SYS_INFO,%eax
    lea probe_ro(%rip),%rdi
    mov $NINJA_INFO_SIZE,%esi
    int $0x80
    cmp $-NINJA_EFAULT,%rax
    jne 8f
    mov $0xffff,%eax
    int $0x80
    cmp $-NINJA_ENOSYS,%rax
    jne 8f
    mov $0x4e494e4a,%edi
    xor %eax,%eax
    int $0x80
    ud2
2:  movabs $0x100000,%rax
    mov (%rax),%rax
    jmp 8f
3:  movb $0x90,_start(%rip)
    jmp 8f
4:  lea probe_data(%rip),%rax
    jmp *%rax
5:  movabs $0x0000107fffffb000,%rax
    mov (%rax),%rax
    jmp 8f
6:  cli
    jmp 8f
7:  mov $0xffff,%eax
    int $0x80
    cmp $-NINJA_ENOSYS,%rax
    jne 8f
    mov $0x4e494e4b,%edi
    xor %eax,%eax
    int $0x80
8:  xor %edi,%edi
    xor %eax,%eax
    int $0x80
    ud2
/* Both processes use the exact same VAs. Distinct PID values must remain
 * in their GPRs, private memory, stack and stream through two yields. */
.Ltask:
    mov $NINJA_SYS_GETPID,%eax
    int $0x80
    cmp $1,%rax
    jb 8b
    cmp $2,%rax
    ja 8b
    mov %rax,%r12
    mov %al,probe_data(%rip)
    push %rax
    mov $NINJA_SYS_WRITE,%eax
    mov $1,%edi
    lea probe_data(%rip),%rsi
    mov $1,%edx
    int $0x80
    cmp $1,%rax
    jne 8b
    mov $2,%r13d
.Lyield:
    mov $NINJA_SYS_YIELD,%eax
    int $0x80
    test %rax,%rax
    jne 8b
    cmp %r12,(%rsp)
    jne 8b
    cmp %r12b,probe_data(%rip)
    jne 8b
    mov $NINJA_SYS_GETPID,%eax
    int $0x80
    cmp %r12,%rax
    jne 8b
    dec %r13
    jnz .Lyield
    pop %rax
    mov $NINJA_SYS_READ,%eax
    xor %edi,%edi
    lea probe_info(%rip),%rsi
    mov $1,%edx
    int $0x80
    cmp $1,%rax
    jne 8b
    cmp %r12b,probe_info(%rip)
    jne 8b
    mov %r12,%rdi
    mov $NINJA_SYS_EXIT,%eax
    int $0x80
    ud2
/* Same process, distinct thread stack, FS base and XMM register.
 * The first thread allocates two pages; the second uses the same mapping. */
.Lthread:
    mov $NINJA_SYS_GETPID,%eax
    int $0x80
    cmp $1,%rax
    jne 8b
    mov $NINJA_SYS_GETTID,%eax
    int $0x80
    cmp $1,%rax
    jb 8b
    cmp $2,%rax
    ja 8b
    mov %rax,%r12
    mov %rax,%fs:0
    movq %rax,%xmm0
    push %rax
    movabs $0x0000100000100000,%r14
    cmp $1,%r12
    jne .Lthread2
    mov $NINJA_SYS_ALLOC,%eax
    mov $2,%edi
    xor %esi,%esi
    xor %edx,%edx
    int $0x80
    cmp %r14,%rax
    jne 8b
    cmpq $0,(%r14)
    jne 8b
    cmpq $0,4096(%r14)
    jne 8b
    movq $123,(%r14)
    movb $2,probe_data(%rip)
    jmp .Lthread_yields
.Lthread2:
    cmpq $123,(%r14)
    jne 8b
    cmpb $2,probe_data(%rip)
    jne 8b
    movq $456,4096(%r14)
    movb $3,probe_data(%rip)
.Lthread_yields:
    mov $2,%r13d
.Lthread_loop:
    mov $NINJA_SYS_YIELD,%eax
    int $0x80
    test %rax,%rax
    jne 8b
    cmp %r12,(%rsp)
    jne 8b
    cmp %r12,%fs:0
    jne 8b
    movq %xmm0,%rax
    cmp %r12,%rax
    jne 8b
    cmpb $3,probe_data(%rip)
    jne 8b
    dec %r13
    jnz .Lthread_loop
    pop %rax
    cmp $1,%r12
    jne .Lthread_realloc
    cmpq $456,4096(%r14)
    jne 8b
    jmp .Lthread_free
.Lthread_realloc:
    /* The first thread exited after freeing. A checked syscall must refuse
     * the old address, and reuse must expose zeroed pages. */
    mov $NINJA_SYS_WRITE,%eax
    mov $1,%edi
    mov %r14,%rsi
    mov $1,%edx
    int $0x80
    cmp $-NINJA_EFAULT,%rax
    jne 8b
    mov $NINJA_SYS_ALLOC,%eax
    mov $2,%edi
    xor %esi,%esi
    xor %edx,%edx
    int $0x80
    cmp %r14,%rax
    jne 8b
    cmpq $0,(%r14)
    jne 8b
    cmpq $0,4096(%r14)
    jne 8b
.Lthread_free:
    mov $NINJA_SYS_FREE,%eax
    mov %r14,%rdi
    mov $2,%esi
    xor %edx,%edx
    int $0x80
    test %rax,%rax
    jne 8b
    mov %r12,%rdi
    mov $NINJA_SYS_EXIT,%eax
    int $0x80
    ud2
/* A trusted no-return worker trampoline, dynamically started twice. */
.Llifecycle:
    call helium_compat_probe
    test %eax,%eax
    jne .Llife_fail
    /* Open a process-private RAM file, then let the worker write it. */
    mov $NINJA_SYS_OPEN,%eax
    lea .Lram_path(%rip),%rdi
    mov $12,%esi
    mov $3,%edx
    int $0x80
    cmp $3,%rax
    jne .Llife_fail
    mov %rax,probe_info+32(%rip)
    movq $99,%fs:0
    mov $99,%eax
    movq %rax,%xmm0
    mov $NINJA_SYS_THREAD_START,%eax
    lea probe_data(%rip),%rdi
    xor %esi,%esi
    xor %edx,%edx
    int $0x80
    cmp $-NINJA_EFAULT,%rax
    jne .Llife_fail
    mov $NINJA_SYS_THREAD_START,%eax
    lea .Lworker(%rip),%rdi
    mov $2,%esi
    xor %edx,%edx
    int $0x80
    cmp $2,%rax
    jne .Llife_fail
    mov $NINJA_SYS_THREAD_START,%eax
    int $0x80
    cmp $-NINJA_EBUSY,%rax
    jne .Llife_fail
    mov $NINJA_SYS_THREAD_JOIN,%eax
    mov $2,%edi
    xor %esi,%esi
    xor %edx,%edx
    int $0x80
    cmp $102,%rax
    jne .Llife_fail
    mov $NINJA_SYS_FSTAT,%eax
    mov probe_info+32(%rip),%rdi
    lea probe_info+48(%rip),%rsi
    mov $NINJA_FILE_STAT_SIZE,%edx
    int $0x80
    cmp $NINJA_FILE_STAT_SIZE,%rax
    jne .Llife_fail
    cmpq $10,probe_info+48(%rip)
    jne .Llife_fail
    mov $NINJA_SYS_SEEK,%eax
    mov probe_info+32(%rip),%rdi
    xor %esi,%esi
    xor %edx,%edx
    int $0x80
    test %rax,%rax
    jne .Llife_fail
    mov $NINJA_SYS_READ,%eax
    lea probe_info+64(%rip),%rsi
    mov $10,%edx
    int $0x80
    cmp $10,%rax
    jne .Llife_fail
    mov probe_ro(%rip),%rax
    cmp %rax,probe_info+64(%rip)
    jne .Llife_fail
    mov probe_ro+8(%rip),%ax
    cmp %ax,probe_info+72(%rip)
    jne .Llife_fail
    mov $NINJA_SYS_CLOSE,%eax
    xor %esi,%esi
    xor %edx,%edx
    int $0x80
    test %rax,%rax
    jne .Llife_fail
    mov $NINJA_SYS_READ,%eax
    lea probe_info+64(%rip),%rsi
    mov $1,%edx
    int $0x80
    cmp $-NINJA_EBADF,%rax
    jne .Llife_fail
    cmpq $99,%fs:0
    jne .Llife_fail
    movq %xmm0,%rax
    cmp $99,%rax
    jne .Llife_fail
    mov $NINJA_SYS_THREAD_START,%eax
    lea .Lworker(%rip),%rdi
    mov $3,%esi
    xor %edx,%edx
    int $0x80
    cmp $3,%rax
    jne .Llife_fail
    /* This time worker exits before the join. */
    mov $NINJA_SYS_YIELD,%eax
    int $0x80
    mov $NINJA_SYS_THREAD_JOIN,%eax
    mov $2,%edi
    xor %esi,%esi
    xor %edx,%edx
    int $0x80
    cmp $-NINJA_ESRCH,%rax
    jne .Llife_fail
    mov $NINJA_SYS_THREAD_JOIN,%eax
    mov $3,%edi
    int $0x80
    cmp $103,%rax
    jne .Llife_fail
    cmpq $99,%fs:0
    jne .Llife_fail
    movq %xmm0,%rax
    cmp $99,%rax
    jne .Llife_fail
    call helium_thread_probe
    test %eax,%eax
    jne .Llife_fail
    call helium_stream_probe
    test %eax,%eax
    jne .Llife_fail
    mov $0x126,%edi
    mov $NINJA_SYS_EXIT,%eax
    int $0x80
    ud2
.Lworker:
    mov %rdi,%r12
    cmpq $0,%fs:0
    jne .Llife_fail
    cmpq $0,-8(%rsp)
    jne .Llife_fail
    movq %xmm0,%rax
    test %rax,%rax
    jne .Llife_fail
    mov $NINJA_SYS_GETTID,%eax
    int $0x80
    cmp %r12,%rax
    jne .Llife_fail
    mov %r12,%fs:0
    mov %r12,-8(%rsp)
    movq %r12,%xmm0
    cmp $2,%r12
    jne .Lworker_exit
    mov $NINJA_SYS_WRITE,%eax
    mov probe_info+32(%rip),%rdi
    lea probe_ro(%rip),%rsi
    mov $10,%edx
    int $0x80
    cmp $10,%rax
    jne .Llife_fail
.Lworker_exit:
    lea 100(%r12),%rdi
    mov $NINJA_SYS_EXIT,%eax
    int $0x80
    ud2
.Llife_fail:
    /* A denied privileged instruction terminates the fixture even if
     * parent cannot EXIT while a child is outstanding. */
    cli
    ud2
.section .rodata,"a"
probe_ro:
.ascii "NINJA-USER"
.Lram_path:
.ascii "/tmp/runtime"
.section .data,"aw"
probe_data:
.quad 0x1122334455667788
.section .bss,"aw",@nobits
probe_info:
.skip 8192
.section .note.GNU-stack,"",@progbits
