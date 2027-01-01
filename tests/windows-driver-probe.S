/* Original test driver, standard x64 DriverEntry ABI. Dormant staging only. */
.text
.global DriverEntry
DriverEntry:
    sub $56,%rsp
    lea 32(%rsp),%rcx
    movabs $registry_name,%rdx
    movabs $__imp_RtlInitUnicodeString,%rax
    call *(%rax)
    xor %eax,%eax
    add $56,%rsp
    ret
.global registry_name
registry_name:
.short 78,105,110,106,97,0
