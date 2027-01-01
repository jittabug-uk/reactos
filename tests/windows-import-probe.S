/* Genuine PE executable: the linker emits an import descriptor and IAT. */
.text
.global windows_import_entry
windows_import_entry:
    sub $40,%rsp
    mov $52,%ecx
    mov $58,%edx
    call *__imp_NinjaProbeAdd(%rip)
    add $40,%rsp
    ret
