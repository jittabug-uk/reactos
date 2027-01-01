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
    lea (%rcx,%rdx),%eax
    add %r8d,%eax
    add %r9d,%eax
    ret
.section .rdata,"a"
.ascii "NINJA-PE"
.data
.quad 0x1122334455667788
.bss
.skip 8192
