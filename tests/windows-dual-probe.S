/* Real PE imports in two separately linked modules; dormant fixture. */
.text
.global windows_dual_entry
windows_dual_entry:
    sub $56,%rsp
    lea 32(%rsp),%rcx
    lea name(%rip),%rdx
    call *__imp_RtlInitUnicodeString(%rip)
    cmpw $4,32(%rsp)
    jne 1f
    cmpw $6,34(%rsp)
    jne 1f
    call *__imp_GetCurrentProcessId(%rip)
    add $56,%rsp
    ret
1:  xor %eax,%eax
    add $56,%rsp
    ret
name: .short 78,84,0
