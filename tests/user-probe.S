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
.section .rodata,"a"
probe_ro:
.ascii "NINJA-USER"
.section .data,"aw"
probe_data:
.quad 0x1122334455667788
.section .bss,"aw",@nobits
probe_info:
.skip 8192
.section .note.GNU-stack,"",@progbits
