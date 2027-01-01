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
.global windows_import_start,windows_import_end,windows_dll_start,windows_dll_end
windows_import_start:
.incbin "build/windows-import-probe.exe"
windows_import_end:
windows_dll_start:
.incbin "build/ninjaprobe.dll"
windows_dll_end:
.global windows_api_start,windows_api_end,windows_kernel32_start,windows_kernel32_end
windows_api_start:
.incbin "build/windows-api-probe.exe"
windows_api_end:
windows_kernel32_start:
.incbin "build/kernel32.dll"
windows_kernel32_end:
.global windows_lifecycle_start,windows_lifecycle_end
windows_lifecycle_start:
.incbin "build/windows-lifecycle-probe.exe"
windows_lifecycle_end:
.global windows_reloc_start,windows_reloc_end
windows_reloc_start:
.incbin "build/windows-reloc-probe.exe"
windows_reloc_end:
 .global windows_storage_start,windows_storage_end
windows_storage_start:
.incbin "build/windows-storage-probe.exe"
windows_storage_end:
.global windows_write_start,windows_write_end
windows_write_start:
.incbin "build/windows-write-probe.exe"
windows_write_end:
.global windows_driver_start,windows_driver_end,windows_ntkernel_start,windows_ntkernel_end
windows_driver_start:
.incbin "build/windows-driver-probe.sys"
windows_driver_end:
windows_ntkernel_start:
.incbin "build/ntoskrnl.exe"
windows_ntkernel_end:
.global windows_dual_start,windows_dual_end,windows_ntdll_start,windows_ntdll_end
windows_dual_start:
.incbin "build/windows-dual-probe.exe"
windows_dual_end:
windows_ntdll_start:
.incbin "build/ntdll.dll"
windows_ntdll_end:
.global windows_kernel32_dual_start,windows_kernel32_dual_end
windows_kernel32_dual_start:
.incbin "build/dual/kernel32.dll"
windows_kernel32_dual_end:
.section .note.GNU-stack,"",@progbits
