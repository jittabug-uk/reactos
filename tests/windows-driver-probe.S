/* Original native PE DriverEntry: only a controlled CPL3 test is permitted. */
.text
.global DriverEntry
DriverEntry:
.Ldriver_entry:
    sub $88,%rsp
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
    mov %rcx,64(%rsp)
    lea 72(%rsp),%rcx
    movabs $registry_name,%rdx
    movabs $__imp_RtlInitUnicodeString,%rax
    call *(%rax)
    cmpw $10,72(%rsp)
    jne bad
    cmpw $12,74(%rsp)
    jne bad
    mov 80(%rsp),%rax
    cmpw $'N',(%rax)
    jne bad
    cmpw $0,10(%rax)
    jne bad
    movq $0,56(%rsp)
    mov 64(%rsp),%rcx
    mov $32,%edx
    xor %r8d,%r8d
    mov $0x22,%r9d
    movq $0,32(%rsp)
    movq $0,40(%rsp)
    lea 56(%rsp),%rax
    mov %rax,48(%rsp)
    movabs $__imp_IoCreateDevice,%rax
    call *(%rax)
    test %eax,%eax
    jne bad
    mov 56(%rsp),%rax
    test %rax,%rax
    jz bad
    mov 64(%rsp),%rcx
    cmp %rax,8(%rcx)
    jne bad
    cmpw $3,(%rax)
    jne bad
    cmp %rcx,8(%rax)
    jne bad
    cmpl $0x22,0x48(%rax)
    jne bad
    mov 0x40(%rax),%rdx
    cmpq $0,(%rdx)
    jne bad
    movb $0x5a,(%rdx)
    mov 64(%rsp),%rcx
    mov $32,%edx
    xor %r8d,%r8d
    mov $0x22,%r9d
    movabs $__imp_IoCreateDevice,%rax
    call *(%rax)
    cmp $0xc000009a,%eax
    jne bad
    mov 56(%rsp),%rcx
    movabs $__imp_IoDeleteDevice,%rax
    call *(%rax)
    mov 64(%rsp),%rcx
    cmpq $0,8(%rcx)
    jne bad
    lea .Lunload(%rip),%rax
    mov %rax,0x68(%rcx)
    xor %eax,%eax
    add $88,%rsp
    ret
bad:
    mov $0xc000000d,%eax
    add $88,%rsp
    ret
.Lunload:
    ret
.global registry_name
registry_name:
.short 78,105,110,106,97,0
