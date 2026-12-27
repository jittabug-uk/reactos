# Ninja-OS — independent kernel v0.2

This is the new independent AMD64 kernel second milestone, separate from the former
ReactOS-based prototype. No ReactOS, Windows, or Linux kernel source code is
included. The code is freestanding C and assembly with a small Multiboot2
bootstrap. GRUB is used as a separate third-party bootloader for the first
milestone rather than writing our own firmware loaders immediately.

## Implemented
- Native 64-bit instruction execution on AMD64 / Intel 64 processors.
- BIOS/UEFI boot handoff using Multiboot2 and initial low-4-GiB identity map.
- CPU vendor/signature and firmware memory-map reporting.
- Early VGA text / linear framebuffer diagnostic output when supported.
- Exception handlers for CPU vectors 0–31 and bounded crash-report text in RAM.
- Safe physical page allocation below 4 GiB: firmware memory map, kernel, modules, loader data and video buffer reservations.
- Tested high-half virtual page alias mapped and unmapped without retaining frames.
- Legacy PIC, 100 Hz PIT, PS/2 keyboard and a simple command shell.
- QEMU-only debugcon report capture (no physical serial port and no Ethernet).
- Intentionally trigger invalid opcode exception with the separate test ISO.

## Build on Linux
```sh
sudo apt install gcc binutils make python3 grub-pc-bin grub-efi-amd64-bin grub-common xorriso mtools qemu-system-x86 ovmf
make test
make iso panic-iso
python3 tests/smoke.py build/Ninja-OS-v0.2.iso bios normal 4096 diagnostics/bios
python3 tests/smoke.py build/Ninja-OS-v0.2-panic-test.iso uefi panic 4096 diagnostics/uefi-panic
```
The workflow builds both ISO images and tests normal and intentional-error boot
under BIOS and UEFI. The normal jobs send commands through QEMU keyboard emulation and verify timer advancement. The BIOS matrix also tests an Intel Sandy Bridge CPU model. Only use the normal ISO for hardware smoke testing after
the VM tests pass. This milestone starts a keyboard-driven shell. Type HELP, MEM, TICKS, CPU, ABOUT, CLEAR or HALT. It is not an installer or desktop. Do not expect Secure Boot support.

## Crash reports
The symbol `ninja_report` holds a bounded 16 KiB log with a reserved area for
panic details. The VM test writes `NinjaOS-Boot.txt` or `NinjaOS-Crash.txt`
using the QEMU debug console. This is a host-created file, not an OS file
system feature. On real hardware, use the onscreen report if available.
No storage/USB writes are implemented; the log is volatile and disappears
on power loss. Future work: a safe log export to a designated removable FAT32
volume after the storage driver is working, and additional crash recovery
including a dedicated double fault stack, persistent storage and stack traces.

The hardware-targeted console currently handles VGA text and compatible
24/32-bit RGB framebuffers below 4 GiB. Early failures before the kernel or
framebuffer is ready may need VM diagnostics. The kernel uses one CPU, has only legacy timer and keyboard drivers; no scheduler, USB, storage, login, NTFS, application loader or graphics API. RAM above 4 GiB is excluded from allocation at this stage. It is only a milestone-2 test kernel, not Windows 11.
