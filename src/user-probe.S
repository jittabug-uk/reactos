/* Embed a small independently linked ELF for the dormant VM boot self-test. */
.section .rodata,"a"
.global user_probe_start,user_probe_end
user_probe_start:
#ifndef NINJA_USER_PROBE_FILE
#define NINJA_USER_PROBE_FILE "build/user-probe.elf"
#endif
.incbin NINJA_USER_PROBE_FILE
user_probe_end:
.global windows_probe_start,windows_probe_end
windows_probe_start:
.incbin "build/windows-probe.exe"
windows_probe_end:
.section .note.GNU-stack,"",@progbits
