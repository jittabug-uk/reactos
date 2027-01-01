.text
.global windows_reloc_entry
windows_reloc_entry:
    movabs $value,%rax
    mov (%rax),%eax
    ret
.data
value: .long 110
