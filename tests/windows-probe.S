/* A small real PE32+ fixture, deliberately no Windows DLL imports.
 * Microsoft AMD64 calling convention: four integer argument registers,
 * 32 bytes of caller shadow space and 16-byte aligned call stack. */
.text
.global windows_entry
windows_entry:
    sub $40,%rsp
    mov $11,%ecx
    mov $22,%edx
    mov $33,%r8d
    mov $44,%r9d
    call windows_sum
    add $40,%rsp
    ret
windows_sum:
    mov %rsp,%rax
    and $15,%eax
    cmp $8,%eax
    jne bad_stack
    mov %ecx,8(%rsp)
    mov %edx,16(%rsp)
    mov %r8d,24(%rsp)
    mov %r9d,32(%rsp)
    mov 8(%rsp),%eax
    add 16(%rsp),%eax
    add 24(%rsp),%eax
    add 32(%rsp),%eax
    ret
bad_stack:
    mov $-1,%eax
    ret
.section .rdata,"a"
.ascii "NINJA-PE"
.data
.quad 0x1122334455667788
.bss
.skip 8192
