/* Ninja-OS original bootstrap. Multiboot2 protocol, not ReactOS code. */
.section .multiboot2,"a"
.balign 8
mb_header:
.long 0xe85250d6, 0, mb_end-mb_header, -(0xe85250d6+(mb_end-mb_header))
/* Optional preferred linear framebuffer. */
.short 5, 1
.long 20, 1024, 768, 32
.balign 8
.short 0, 0
.long 8
mb_end:

.section .text.boot,"ax"
.code32
.global _start
.type _start,@function
_start:
    cli
    cld
    mov $stack_top, %esp
    mov %eax, boot_magic
    mov %ebx, boot_info
    mov $0x80000000,%eax
    cpuid
    cmp $0x80000001,%eax
    jb unsupported
    mov $0x80000001,%eax
    cpuid
    test $0x20000000,%edx
    jz unsupported

    /* Four GiB identity map with 2 MiB pages. */
    mov $pml4,%edi
    xor %eax,%eax
    mov $(6*4096/4),%ecx
    rep stosl
    mov $pdpt,%eax
    or $3,%eax
    mov %eax,pml4
    mov $pd0,%eax
    or $3,%eax
    mov $pdpt,%edi
    mov $4,%ecx
1:  mov %eax,(%edi)
    add $4096,%eax
    add $8,%edi
    loop 1b
    mov $pd0,%edi
    mov $0x83,%eax
    mov $2048,%ecx
2:  mov %eax,(%edi)
    add $0x200000,%eax
    add $8,%edi
    loop 2b

    lgdt gdt_pointer
    mov %cr4,%eax
    or $0x20,%eax
    mov %eax,%cr4
    mov $pml4,%eax
    mov %eax,%cr3
    mov $0xc0000080,%ecx
    rdmsr
    or $0x100,%eax
    wrmsr
    mov %cr0,%eax
    or $0x80010000,%eax
    mov %eax,%cr0
    ljmp $0x08,$long_entry
unsupported:
3:  hlt
    jmp 3b

.code64
long_entry:
    mov $0x10,%ax
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%ss
    xor %eax,%eax
    mov %ax,%fs
    mov %ax,%gs
    lea stack_top(%rip),%rsp
    xor %ebp,%ebp
    mov boot_magic(%rip),%edi
    mov boot_info(%rip),%esi
    call kernel_main
4:  cli
    hlt
    jmp 4b
.size _start,.-_start

.balign 8
gdt:
.quad 0
.quad 0x00af9a000000ffff
.quad 0x00cf92000000ffff
gdt_pointer:
.word .-gdt-1
.long gdt

.section .data
.balign 4
boot_magic: .long 0
boot_info: .long 0

.section .bss
.balign 4096
.global pml4
pml4: .skip 4096
.global pdpt
pdpt: .skip 4096
pd0: .skip 4*4096
.balign 16
stack_bottom: .skip 32768
stack_top:
.section .note.GNU-stack,"",@progbits
