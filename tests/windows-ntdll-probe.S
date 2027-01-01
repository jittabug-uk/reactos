/* Original test-only implementation of the public UNICODE_STRING prefix. */
.text
.global RtlInitUnicodeString
RtlInitUnicodeString:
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

/* A real writable DIR64 pointer and RX absolute operand force DLL
 * relocation before the scan path works. Do not export these data. */
.data
.align 8
.global ninja_nt_limit_ptr,ninja_nt_limit
ninja_nt_limit_ptr: .quad ninja_nt_limit
ninja_nt_limit: .long 65532
