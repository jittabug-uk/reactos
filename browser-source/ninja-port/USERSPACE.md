# Ninja-OS native application foundation — first ELF staging

The original Helium source is prepared (see README). This step implements a
small kernel-internal loader prerequisite, not a replacement browser and not
yet a user-process executor.

The supported initial image is little-endian ELF64 ET_EXEC / AMD64 / SysV
with page-aligned, nonoverlapping PT_LOAD segments and a non-executable stack.
The loader validates all file bounds, virtual bounds, segment page overlap,
segment rights, initialized executable entry, and total resource budgets
before requesting any physical memory. It rejects interpreters, dynamic
linking, TLS and other unsupported program-header types. The fixed virtual
range is an otherwise unused lower canonical PML4 slot (16 TiB to 16.5 TiB);
it is NOT the kernel physical identity map.

Fresh private physical pages hold both page tables and image bytes.
No bytes or physical addresses from the application may become page-table
entries. The input p_paddr is deliberately ignored. Pages are cleared on
allocation, initialized data copied, BSS/padding zeroed, RX/R/RW/NX
permissions installed, and a four-page NX stack with one unmapped guard
page reserved. The root initially maps only the dedicated user range; it
does not contain kernel/MMIO/DMA aliases. This is a **dormant** staged image,
not a process-ready CR3. There is no CR3 switch, user-mode entry, privilege
transition, syscall or scheduler. Page table NX bits are staged, not
activated, and future activation must require CPUID NX and EFER.NXE.

The initial loader resource budget is 256 program pages plus stack and
page tables: sufficient for a small test program, not Chromium. The
allocator is a trusted, serialized kernel interface supplying distinct
normal-RAM pages; this is not a user-facing API. On allocation or mapping
failure all acquired frames are scrubbed and released. If trusted release
fails, remaining pages are retained without an active root or ready state.
The real QEMU boot self-test verifies this path with PMM-backed RAM before
network drivers start, checks CR3 unchanged, and frees every test frame.
Physical laptop boot does not run the new experimental boot probe.

Regression tests use a genuine independently linked AMD64 ELF fixture,
test permissions and content, guard pages, malformed/unsupported images,
all allocation failure positions and release failure. No program executes.
Next: process address-space ownership with supervisor-only kernel mappings,
NX enablement and proof, ring-3 GDT/TSS/interrupt return and safe syscall
boundary, context switching with SIMD/TLS and scheduling, then runtime,
PIE/relocations and sockets. Do not install a staged root as CR3 before these
are implemented and tested. Preserve Ethernet/Wi-Fi and existing native
browser functionality throughout.
