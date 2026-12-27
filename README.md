# Ninja-OS — independent kernel v0.4

This is the new independent AMD64 kernel fourth milestone, separate from the former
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
- Safe physical page allocation in mapped RAM up to 64 GiB, including firmware-remapped RAM above 4 GiB: firmware memory map, kernel, modules, loader data and video buffer reservations.
- Tested high-half virtual page alias mapped and unmapped without retaining frames.
- Read-only PCI configuration enumeration and storage-controller detection.
- Read-only AHCI SATA DMA IDENTIFY and one-sector LBA28/LBA48 reads; requires a firmware-enabled AHCI controller, memory decoding, bus mastering, active directly attached ATA link and an idle port. BIOS handoff when supported; no reset, ATAPI, NCQ, new bus-master enable, or media-write command. DMA buffers are permanently reserved if an engine fails to quiesce.
- Legacy-compatible PCI IDE probing and read-only ATA PIO IDENTIFY and one-sector LBA28 reads. No ATA write commands.
- Read-only MBR primary and GPT primary partition detection with GPT header and entry-array CRC validation. Supports 512-byte logical sectors and up to 128 standard GPT entries; no EBR traversal, backup recovery or partition edits.
- Legacy PIC, 100 Hz PIT, PS/2 keyboard and a simple command shell.
- QEMU-only debugcon report capture (no physical serial port and no Ethernet).
- Intentionally trigger invalid opcode exception with the separate test ISO.

## Build on Linux
```sh
sudo apt install gcc binutils make python3 grub-pc-bin grub-efi-amd64-bin grub-common xorriso mtools qemu-system-x86 ovmf
make test
make iso panic-iso
python3 tests/smoke.py build/Ninja-OS-v0.4.iso bios normal 4096 diagnostics/bios
python3 tests/smoke.py build/Ninja-OS-v0.4-panic-test.iso uefi panic 4096 diagnostics/uefi-panic
```
The workflow builds both ISO images and tests normal and intentional-error boot
under BIOS and UEFI. The normal jobs send commands through QEMU keyboard emulation and verify timer advancement, high-memory read-back on 4 GiB configurations, PCI enumeration and known sector checksums on synthetic IDE and AHCI disks. BIOS jobs read an attached AHCI SATA fixture and validate its GPT; UEFI validates an IDE MBR; separate 1 GiB boot checks the no-high-RAM path. Original fixture checksums are verified after QEMU exits; all guest disk writes would be redirected to disposable snapshots. The BIOS matrix also tests an Intel Sandy Bridge CPU model. Only use the normal ISO for hardware smoke testing after
the VM tests pass. This milestone starts a keyboard-driven shell. Type HELP, MEM, TICKS, CPU, PCI, DISKS, READ0, IDE0, PARTS, ABOUT, CLEAR or HALT. DISKS identifies readable IDE and AHCI disks; READ0 reads the first supported AHCI disk or IDE fallback and prints a checksum; IDE0 explicitly selects the first legacy IDE disk. PARTS validates the primary table on the first AHCI disk or IDE fallback. No USB block I/O yet. It is not an installer or desktop. Do not expect Secure Boot support.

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
framebuffer is ready may need VM diagnostics. The kernel uses one CPU, legacy timer and keyboard drivers, and read-only storage discovery, legacy IDE I/O, AHCI DMA and primary partition detection. There is no scheduler, USB storage, formatting, partition edits, filesystem, installer, login, NTFS, application loader or graphics API. Physical RAM above 64 GiB is not allocated. It is only a milestone-4 test kernel, not Windows 11.
