# Ninja-OS — independent kernel v0.5

This is the new independent AMD64 kernel fifth milestone, separate from the former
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
- AHCI SATA DMA IDENTIFY, bounded LBA28/LBA48 reads, and guarded LBA48 writes/flushes exclusively for the formatter; requires a firmware-enabled AHCI controller, memory decoding, bus mastering, active directly attached ATA link and an idle port. BIOS handoff when supported; no reset, ATAPI, NCQ or new bus-master enable. DMA buffers are permanently reserved if an engine fails to quiesce.
- Legacy-compatible PCI IDE probing and read-only ATA PIO IDENTIFY and one-sector LBA28 reads. No ATA write commands.
- Read-only MBR primary and GPT primary partition detection with GPT header and entry-array CRC validation. Supports 512-byte logical sectors and up to 128 standard GPT entries; no EBR traversal, backup recovery or partition creation/deletion.
- NTFS and FAT32 boot-sector recognition, not filesystem mounting.
- Explicit, guarded FAT32 quick format of an existing non-active MBR primary data partition on a supported AHCI disk. The selected partition metadata is written, flushed, and verified before its MBR type byte is changed to 0C; no automatic formatting, raw-write shell command, bootloader installation, secure erase, GPT formatting, or NTFS formatter.
- Legacy PIC, 100 Hz PIT, PS/2 keyboard and a simple command shell.
- QEMU-only debugcon report capture (no physical serial port and no Ethernet).
- Intentionally trigger invalid opcode exception with the separate test ISO.

## Build on Linux
```sh
sudo apt install gcc binutils make python3 grub-pc-bin grub-efi-amd64-bin grub-common xorriso mtools qemu-system-x86 ovmf dosfstools ntfs-3g
make test
make iso panic-iso
python3 tests/smoke.py build/Ninja-OS-v0.5.iso bios normal 4096 diagnostics/bios
python3 tests/smoke.py build/Ninja-OS-v0.5-panic-test.iso uefi panic 4096 diagnostics/uefi-panic
```
The workflow builds both ISO images and tests normal and intentional-error boot
under BIOS and UEFI. The normal jobs send commands through QEMU keyboard emulation and verify timer advancement, high-memory read-back on 4 GiB configurations, PCI enumeration and known sector checksums on synthetic IDE and AHCI disks. BIOS jobs read an attached AHCI SATA fixture and validate its GPT; UEFI validates an IDE MBR; separate 1 GiB boot checks the no-high-RAM path. Original read-only fixture checksums are verified after QEMU exits; those disks use disposable snapshots. The Sandy Bridge job additionally creates a disposable writable MBR disk with an active guard partition and a real mkntfs-created NTFS volume, tests recognition and refusal/cancellation, explicitly formats only the selected volume, verifies all adjacent bytes and the exact MBR type-byte change, and checks the result with fsck.fat and mdir. The BIOS matrix also tests an Intel Sandy Bridge CPU model. Only use the normal ISO for hardware smoke testing after
the VM tests pass. This milestone starts a keyboard-driven shell. Type HELP, MEM, TICKS, CPU, PCI, DISKS, READ0, IDE0, PARTS, VOLUMES, FORMAT, CANCEL, ABOUT, CLEAR or HALT. DISKS identifies readable IDE and AHCI disks; READ0 reads the first supported AHCI disk or IDE fallback and prints a checksum; IDE0 explicitly selects the first legacy IDE disk. PARTS validates the primary table on the first AHCI disk or IDE fallback. VOLUMES [disk] recognizes filesystem boot sectors on AHCI disks. FORMAT FAT32 disk partition previews a destructive quick-format operation; the exact one-time ERASE confirmation expires after 120 seconds and is cancelled by any other command. It reidentifies the disk and rechecks MBR/VBR before writing. FORMAT NTFS is refused. No USB block I/O yet. It is not an installer or desktop. Do not expect Secure Boot support.

## Crash reports
The symbol `ninja_report` holds a bounded 16 KiB log with a reserved area for
panic details. The VM test writes `NinjaOS-Boot.txt` or `NinjaOS-Crash.txt`
using the QEMU debug console. This is a host-created file, not an OS file
system feature. On real hardware, use the onscreen report if available.
No filesystem file-export or USB writes are implemented; the log is volatile and disappears
on power loss. Future work: a safe log export to a designated removable FAT32
volume after the storage driver is working, and additional crash recovery
including a dedicated double fault stack, persistent storage and stack traces.

The hardware-targeted console currently handles VGA text and compatible
24/32-bit RGB framebuffers below 4 GiB. Early failures before the kernel or
framebuffer is ready may need VM diagnostics. The kernel uses one CPU, legacy timer and keyboard drivers, and storage discovery, read-only legacy IDE I/O, AHCI DMA, primary partition detection, volume recognition and guarded FAT32 formatting. There is no scheduler, USB storage, partition creation/deletion, filesystem mount/file I/O, NTFS formatting, installer, login, application loader or graphics API. Physical RAM above 64 GiB is not allocated. It is only a milestone-5 test kernel, not Windows 11.

## Destructive operation boundary
The default boot and ordinary commands perform no media writes. Only a successful
explicit ERASE confirmation after FORMAT FAT32 can write sectors. This is a quick
format, not a secure erase. Existing files will become inaccessible and a power
loss or I/O fault may leave the selected partition damaged. Back up data first.
The formatter refuses active entries, GPT, extended partitions, small/unsupported
volumes and unsupported controllers, and requires ATA LBA48 + FLUSH CACHE EXT.
The on-disk extent and device identity are checked again before writing. The
formatting path cannot be used to format NTFS; that remains a future milestone.
