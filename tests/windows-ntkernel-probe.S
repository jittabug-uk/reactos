/* Original bounded test export; not Microsoft's ntoskrnl or a driver runtime.
 * The fixture is never activated. x64 UNICODE_STRING has 16-byte layout. */
.text
.global RtlInitUnicodeString
RtlInitUnicodeString:
    xor %eax,%eax
    test %rdx,%rdx
    jz done
scan:
    cmpw $0,(%rdx,%rax)
    je done
    add $2,%eax
    cmp $65532,%eax
    jb scan
done:
    mov %ax,(%rcx)
    test %rdx,%rdx
    jz store
    add $2,%eax
store:
    mov %ax,2(%rcx)
    movl $0,4(%rcx)
    mov %rdx,8(%rcx)
    ret
