/* Fixed trusted ELF test fixture. No arbitrary user programs are admitted. */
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
7:  mov $1,%eax
    xor %edi,%edi
    int $0x80
8:  ud2
.section .rodata,"a"
probe_ro:
.ascii "NINJA-USER"
.section .data,"aw"
probe_data:
.quad 0x1122334455667788
.section .bss,"aw",@nobits
.skip 8192
.section .note.GNU-stack,"",@progbits
