/* Original native PE DriverEntry: only a controlled CPL3 test is permitted. */
.text
.global DriverEntry
DriverEntry:
.Ldriver_entry:
    sub $56,%rsp
    test %rcx,%rcx
    jz bad
    test %rdx,%rdx
    jz bad
    cmpw $4,(%rcx)
    jne bad
    cmpw $0x150,2(%rcx)
    jne bad
    mov 0x18(%rcx),%rax
    cmpw $0x5a4d,(%rax)
    jne bad
    lea .Ldriver_entry(%rip),%rax
    cmp %rax,0x58(%rcx)
    jne bad
    cmpq $0,0x68(%rcx)
    jne bad
    cmpw $70,(%rdx)
    jne bad
    cmpw $72,2(%rdx)
    jne bad
    mov 8(%rdx),%rax
    cmpw $92,(%rax)
    jne bad
    cmpw $0,70(%rax)
    jne bad
    mov %rcx,48(%rsp)
    lea 32(%rsp),%rcx
    movabs $registry_name,%rdx
    movabs $__imp_RtlInitUnicodeString,%rax
    call *(%rax)
    cmpw $10,32(%rsp)
    jne bad
    cmpw $12,34(%rsp)
    jne bad
    mov 40(%rsp),%rax
    cmpw $'N',(%rax)
    jne bad
    cmpw $0,10(%rax)
    jne bad
    mov 48(%rsp),%rcx
    lea .Lunload(%rip),%rax
    mov %rax,0x68(%rcx)
    xor %eax,%eax
    add $56,%rsp
    ret
bad:
    mov $0xc000000d,%eax
    add $56,%rsp
    ret
.Lunload:
    ret
.global registry_name
registry_name:
.short 78,105,110,106,97,0
