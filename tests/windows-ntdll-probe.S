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

/* A real writable DIR64 pointer and RX absolute operand force DLL
 * relocation before the scan path works. Do not export these data. */
.data
.align 8
.global ninja_nt_limit_ptr,ninja_nt_limit
ninja_nt_limit_ptr: .quad ninja_nt_limit
ninja_nt_limit: .long 65532

ninja_nt_attached: .long 0
