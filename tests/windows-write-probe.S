/* Trusted Windows-format writer. Payload is produced in the PE fixture,
 * passed through imported WriteFile, and captured only after CloseHandle. */
.text
.global windows_write_entry
windows_write_entry:
    sub $72,%rsp
    lea path(%rip),%rcx
    mov $0x40000000,%edx
    xor %r8d,%r8d
    xor %r9d,%r9d
    movq $1,32(%rsp)
    movq $0x80,40(%rsp)
    movq $0,48(%rsp)
    call *__imp_CreateFileW(%rip)
    cmp $-1,%rax
    je bad
    mov %rax,%r12
    mov %r12,%rcx
    lea payload(%rip),%rdx
    mov $payload_end-payload,%r8d
    lea 56(%rsp),%r9
    movq $0,32(%rsp)
    call *__imp_WriteFile(%rip)
    cmp $1,%eax
    jne bad
    cmpl $payload_end-payload,56(%rsp)
    jne bad
    mov %r12,%rcx
    call *__imp_CloseHandle(%rip)
    cmp $1,%eax
    jne bad
    mov $0x57494e43,%ecx
    call *__imp_ExitProcess(%rip)
bad:
    ud2
.balign 2
path: .short 67,58,92,78,105,110,106,97,92,100,105,115,107,46,116,120,116,0
payload: .ascii "ninja-os native resident file"
payload_end:
