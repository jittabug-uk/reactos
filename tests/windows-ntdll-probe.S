/* Original test-only implementation of the public UNICODE_STRING prefix. */
.text
.global RtlInitUnicodeString
RtlInitUnicodeString:
    cmpl $1,ninja_nt_attached(%rip)
    jne 4f
    xor %eax,%eax
    test %rdx,%rdx
    jz 2f
1:  cmpw $0,(%rdx,%rax)
    je 2f
    add $2,%eax
    movabs $ninja_nt_limit_ptr,%r10
    mov (%r10),%r10
    cmp (%r10),%eax
    jb 1b
2:  mov %ax,(%rcx)
    test %rdx,%rdx
    jz 3f
    add $2,%eax
3:  mov %ax,2(%rcx)
    movl $0,4(%rcx)
    mov %rdx,8(%rcx)
    ret
4:  movq $0,(%rcx)
    movq $0,8(%rcx)
    ret

.global NinjaDllEntry
NinjaDllEntry:
    xor %eax,%eax
    movabs $0x1000000c0000,%r9
    cmp %r9,%rcx
    jne 5f
    test %r8,%r8
    jz 5f
    cmp %gs:0x60,%r8
    jne 5f
    cmp $1,%edx
    je 6f
    test %edx,%edx
    jne 5f
    cmpl $1,ninja_nt_attached(%rip)
    jne 5f
    movl $0,ninja_nt_attached(%rip)
    mov $1,%eax
    ret
6:  cmpl $0,ninja_nt_attached(%rip)
    jne 5f
    movl $1,ninja_nt_attached(%rip)
    mov $1,%eax
5:  ret

/* Original overlap-safe byte copy, Microsoft x64 RCX/RDX/R8 ABI.
 * Only volatile registers are used; do not alter the direction flag. */
.global RtlMoveMemory
RtlMoveMemory:
    test %r8,%r8
    jz .Lmove_done
    cmp %rdx,%rcx
    je .Lmove_done
    ja .Lmove_backward
    xor %r9d,%r9d
.Lmove_forward:
    mov (%rdx,%r9),%r10b
    mov %r10b,(%rcx,%r9)
    inc %r9
    cmp %r8,%r9
    jb .Lmove_forward
    ret
.Lmove_backward:
    dec %r8
    mov (%rdx,%r8),%r10b
    mov %r10b,(%rcx,%r8)
    test %r8,%r8
    jnz .Lmove_backward
.Lmove_done:
    ret

/* A real writable DIR64 pointer and RX absolute operand force DLL
 * relocation before the scan path works. Do not export these data. */
.data
.align 8
.global ninja_nt_limit_ptr,ninja_nt_limit
ninja_nt_limit_ptr: .quad ninja_nt_limit
ninja_nt_limit: .long 65532

ninja_nt_attached: .long 0
