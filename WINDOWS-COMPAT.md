# Ninja-OS Windows compatibility target

The primary compatibility target is Windows 11 x64 applications and, as a
separate long-term effort, compatible Windows kernel drivers. Retain the
independent Ninja kernel, native ELF ABI, desktop, storage and physical
network driver work. Neither the Linux nor the Windows system-call ABI is
currently implemented.

## First PE32+ checkpoint

The test build uses GNU binutils' PE linker to produce a genuine AMD64
Windows-console executable, not an ELF image with a different filename.
The fixture contains a Microsoft x64 integer-register call, caller shadow
space, initialized read-only and writable data, and zero-filled BSS.
It deliberately has no imported DLLs, TLS or relocations.

The PE adapter only accepts a narrow fixed preferred base inside the current
private user-image address range; it uses the existing bounded page allocator
and page-table builder, not a second memory manager. Headers are read-only/NX,
code is RX, initialized data and BSS are RW/NX, with the existing stack guard,
heap and rollback protections. Unsupported directories, malformed file
geometry, overlapping raw/page ranges, writable executable sections, and
entry outside initialized executable code are refused.

The host test checks actual linked PE bytes and mapped rights, malformed
images and rollback at each allocation failure. This checkpoint **stages
the executable only**; the Windows entry point is not yet run in ring 3.
The existing ELF loader and user-mode tests remain required.

## Next steps, in order

1. Execute the fixed PE fixture through a dedicated QEMU ring-3 test exposing
   only a safe test exit boundary; verify the Microsoft x64 call returns 110.
2. Add controlled image relocation, ABI stack/TEB/PEB setup, DLL import/export
   resolution and real Windows API fixtures. Audit and reuse existing
   open-source ReactOS/Wine/MinGW components with appropriate provenance,
   licenses and a documented OS boundary.
3. Implement the process, synchronization, persistent filesystem, registry,
   sockets and graphics capabilities required by actual Windows programs,
   keeping existing physical network behavior intact. Test genuine Helium
   Windows executable startup, rendering, TLS and sandbox as a meaningful
   application target. Do not substitute an imitation browser.
4. Driver compatibility requires a separate NT-style kernel I/O/PnP/power
   and DMA contract, tested first with constrained VM fixtures. Win32 or Wine
   user-mode support does not make an arbitrary Windows driver safe to load.

Do not treat a successful PE staging or test EXE execution as Windows 11
compatibility. Report precise supported interfaces and actual evidence.
