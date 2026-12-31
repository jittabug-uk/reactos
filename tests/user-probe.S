/* Native ELF fixture only. Never executed by the kernel in this milestone. */
.section .text,"ax"
.global _start
_start:
    nop
    ud2
.section .rodata,"a"
.ascii "NINJA-USER"
.section .data,"aw"
.quad 0x1122334455667788
.section .bss,"aw",@nobits
.skip 8192
.section .note.GNU-stack,"",@progbits
