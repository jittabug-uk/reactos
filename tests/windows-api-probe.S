/* Genuine Windows API import, independent of Ninja's native syscall ABI. */
.text
.global windows_api_entry
windows_api_entry:
    sub $40,%rsp
    call *__imp_GetCurrentProcessId(%rip)
    add $40,%rsp
    ret

/* Ordinary x64 stack-allocation unwind metadata. GNU PE linker places
 * .text/.rdata/.pdata/.xdata at RVAs 1000/2000/3000/4000 respectively;
 * the post-link fixture validator checks the exact final geometry. */
api_end:
.section .pdata,"a"
.long 0x1000, 0x1000+api_end-windows_api_entry, 0x4000
.section .xdata,"a"
.byte 1,4,1,0,4,0x42,0,0
