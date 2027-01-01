/* Genuine Windows API import, independent of Ninja's native syscall ABI. */
.text
.global windows_api_entry
windows_api_entry:
    sub $40,%rsp
    call *__imp_GetCurrentProcessId(%rip)
    add $40,%rsp
    ret
