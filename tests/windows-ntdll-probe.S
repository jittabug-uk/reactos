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
    cmp $65532,%eax
    jb 1b
2:  mov %ax,(%rcx)
    test %rdx,%rdx
    jz 3f
    add $2,%eax
3:  mov %ax,2(%rcx)
    movl $0,4(%rcx)
    mov %rdx,8(%rcx)
    ret
