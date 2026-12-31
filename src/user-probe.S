/* Embed a small independently linked ELF for the dormant VM boot self-test. */
.section .rodata,"a"
.global user_probe_start,user_probe_end
user_probe_start:
.incbin "build/user-probe.elf"
user_probe_end:
.section .note.GNU-stack,"",@progbits
