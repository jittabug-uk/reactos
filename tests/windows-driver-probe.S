/* Original native PE DriverEntry: only a controlled CPL3 test is permitted. */
#include "user-abi.h"
.text
.global DriverEntry
DriverEntry:
.Ldriver_entry:
    sub $104,%rsp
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
    movl $0,76(%rsp)
    movw $(.Ldevice_end-.Ldevice_name-2),72(%rsp)
    movw $(.Ldevice_end-.Ldevice_name),74(%rsp)
    lea .Ldevice_name(%rip),%rax
    mov %rax,80(%rsp)
    movq $0,56(%rsp)
    mov 64(%rsp),%rcx
    mov $32,%edx
    lea 72(%rsp),%r8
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
    mov 64(%rsp),%rcx
    mov 8(%rcx),%rax
    andl $~0x80,0x30(%rax)
    mov $NINJA_NT_POOL_NONPAGED,%ecx
    mov $64,%edx
    mov $NINJA_NT_POOL_TEST_TAG,%r8d
    movabs $__imp_ExAllocatePool2,%rax
    call *(%rax)
    test %rax,%rax
    jz bad
    cmpq $0,(%rax)
    jne bad
    cmpb $0,63(%rax)
    jne bad
    movb $0x6a,(%rax)
    movb $0xa6,63(%rax)
    mov 64(%rsp),%rcx
    mov 8(%rcx),%r9
    mov 0x40(%r9),%r9
    mov %rax,8(%r9)
    movl $0,92(%rsp)
    movw $(.Llink_end-.Llink_name-2),88(%rsp)
    movw $(.Llink_end-.Llink_name),90(%rsp)
    lea .Llink_name(%rip),%rax
    mov %rax,96(%rsp)
    lea 88(%rsp),%rcx
    lea 72(%rsp),%rdx
    movabs $__imp_IoCreateSymbolicLink,%rax
    call *(%rax)
    test %eax,%eax
    jne bad
    mov 64(%rsp),%rcx
    lea .Ldispatch_create(%rip),%rax
    mov %rax,0x70(%rcx)
    lea .Ldispatch_close(%rip),%rax
    mov %rax,0x80(%rcx)
    lea .Ldispatch_ioctl(%rip),%rax
    mov %rax,0xe0(%rcx)
    lea .Lunload(%rip),%rax
    mov %rax,0x68(%rcx)
    xor %eax,%eax
    add $104,%rsp
    ret
bad:
    mov $0xc000000d,%eax
    add $104,%rsp
    ret
.Ldispatch_create:
    xor %r8d,%r8d
    jmp .Ldispatch
.Ldispatch_close:
    mov $2,%r8d
    jmp .Ldispatch
.Ldispatch_ioctl:
    mov $14,%r8d
.Ldispatch:
    sub $40,%rsp
    test %rcx,%rcx
    jz bad_dispatch
    test %rdx,%rdx
    jz bad_dispatch
    cmpw $6,(%rdx)
    jne bad_dispatch
    cmpw $0xd0,2(%rdx)
    jne bad_dispatch
    cmpl $0x103,0x30(%rdx)
    jne bad_dispatch
    mov 0xb8(%rdx),%rax
    cmp %r8b,(%rax)
    jne bad_dispatch
    cmp %rcx,0x28(%rax)
    jne bad_dispatch
    mov 0x40(%rcx),%r9
    mov 8(%r9),%r9
    test %r9,%r9
    jz bad_dispatch
    cmpb $0x6a,(%r9)
    jne bad_dispatch
    cmpb $0xa6,63(%r9)
    jne bad_dispatch
    cmp $14,%r8d
    je .Lioctl_state
    mov 0x40(%rcx),%rax
    test %r8d,%r8d
    jnz .Lclose_state
    cmpb $0x5a,(%rax)
    jne bad_dispatch
    movb $0x5c,(%rax)
    jmp .Lcomplete
.Lclose_state:
    cmpb $0x5d,(%rax)
    jne bad_dispatch
    movb $0x5b,(%rax)
    jmp .Lcomplete
.Lioctl_state:
    cmpl $4,8(%rax)
    jne bad_dispatch
    cmpl $4,12(%rax)
    jne bad_dispatch
    cmpl $NINJA_NT_TEST_IOCTL,16(%rax)
    jne bad_dispatch
    cmpq $0,24(%rax)
    jne bad_dispatch
    cmpl $0x10,0x10(%rdx)
    jne bad_dispatch
    mov 0x18(%rdx),%rax
    test %rax,%rax
    jz bad_dispatch
    cmpl $NINJA_NT_TEST_INPUT,(%rax)
    jne bad_dispatch
    mov 0x40(%rcx),%r9
    cmpb $0x5c,(%r9)
    jne bad_dispatch
    xorl $NINJA_NT_TEST_XOR,(%rax)
    movb $0x5d,(%r9)
    movq $4,0x38(%rdx)
    jmp .Lstatus
.Lcomplete:
    movq $0,0x38(%rdx)
.Lstatus:
    movq $0,0x30(%rdx)
    mov %rdx,%rcx
    xor %edx,%edx
    movabs $__imp_IofCompleteRequest,%rax
    call *(%rax)
    xor %eax,%eax
    add $40,%rsp
    ret
bad_dispatch:
    mov $0xc000000d,%eax
    add $40,%rsp
    ret
.Lunload:
    sub $56,%rsp
    mov %rcx,48(%rsp)
    movl $0,36(%rsp)
    movw $(.Llink_end-.Llink_name-2),32(%rsp)
    movw $(.Llink_end-.Llink_name),34(%rsp)
    lea .Llink_name(%rip),%rax
    mov %rax,40(%rsp)
    lea 32(%rsp),%rcx
    movabs $__imp_IoDeleteSymbolicLink,%rax
    call *(%rax)
    test %eax,%eax
    jne .Lunload_done
    mov 48(%rsp),%rcx
    mov 8(%rcx),%rcx
    mov 0x40(%rcx),%rcx
    mov 8(%rcx),%rcx
    mov $NINJA_NT_POOL_TEST_TAG,%edx
    movabs $__imp_ExFreePoolWithTag,%rax
    call *(%rax)
    mov 48(%rsp),%rcx
    mov 8(%rcx),%rcx
    movabs $__imp_IoDeleteDevice,%rax
    call *(%rax)
    xor %eax,%eax
.Lunload_done:
    add $56,%rsp
    ret
.global registry_name
registry_name:
.short 78,105,110,106,97,0

.Ldevice_name:
.short 92,68,101,118,105,99,101,92,78,105,110,106,97,80,114,111,98,101,0
.Ldevice_end:
.Llink_name:
.short 92,68,111,115,68,101,118,105,99,101,115,92,78,105,110,106,97,80,114,111,98,101,0
.Llink_end:
