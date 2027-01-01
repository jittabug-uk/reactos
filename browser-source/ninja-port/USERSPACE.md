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

## Build 122 — fixed ring-3 transition regression

The loader's staged tables are still not accepted from arbitrary callers.
The QEMU-only boot regression now temporarily borrows the existing supervisor
PML4 identity branch, checks AMD64 NX and CR0.WP, enables EFER.NXE and enters
the single embedded static test image through IRETQ. It installs a static
TSS with RSP0, a GDT with DPL3 selectors and no I/O permissions, and opens
only a temporary DPL3 INT 0x80 gate. No hardware or driver is presented
to the application. Maskable IRQs are disabled: the fixture is known,
finite and not a general process scheduler. No browser code runs here.

The regression requires a successful token return, a supervisor read fault,
a read-only code write fault, an NX instruction-fetch fault, a guard-page
fault, a denied CLI instruction, and receipt of an unsupported service
number without servicing it. Fault gates only capture CPL3 faults during
the active probe; all CPL0 faults go to existing exception handlers.
Each return restores the prior CR3 and privileged stack. The test removes
the temporary gates and supervisor root entry, restores EFER, scrubs and
frees owned pages, and verifies PMM balance. If CR3 is not restored it does
not free the active root. The new valid GDT/TSS remains for the QEMU
kernel; the physical laptop path never installs it at this stage.

This is not a general syscall ABI or production sandbox. Arbitrary code,
preemption, concurrent tasks, process handles, dynamic linking, SIMD/FPU
context saving, user-copy validation, actual application sockets, and
graphics remain disabled/unimplemented until reviewed. The original
Helium and Chromium tree is retained.

## Build 123 — native syscall ABI v1

The fixed ring-3 regression now makes multiple resumable INT 0x80 calls.
RAX contains the service number and signed result; RDI, RSI and RDX
contain arguments. All other GPRs and the hardware interrupt frame are
preserved on ordinary returns; the handler clears DF before calling C.
Exit terminates the synchronous fixture instead of returning to user mode.

The shared numeric contract is in src/user-abi.h. VERSION and INFO
report the interface version and bounded test-stream capability. WRITE
(fd 1) appends to a private 256-byte session mailbox; READ (fd 0) consumes
it. These are deliberately not file, console, or socket handles. Unknown
calls, invalid descriptors, lengths, permissions and unmapped ranges
return negative error numbers. Every page is checked before copying via
kernel-owned RAM aliases, including writable permission for copy-out.
Cross-page failure cannot partially modify output in this single-owner
context. Zero byte transfers need no pointer; the entire state is reset
between fixtures. Host tests cover boundaries, overflow, guard pages,
cross-page copies and rollback; the ring-3 test exercises actual resume,
register/DF preservation, and successful and refused services.

The ABI is native, not Linux or Windows compatible. No new arbitrary ELF
execution path is opened: the fixed test is still QEMU-only with IRQs off.
Scheduling, SIMD/TLS context, process and handle ownership, real file and
socket calls, runtime and graphics are future prerequisites for Helium.

## Build 124 — cooperative process execution foundation

Two independently staged copies of the trusted ELF fixture now have separate
physical pages, user stacks, saved register/IRET frames, and syscall state.
The scheduler refuses duplicate physical or allocator-alias frames and checks
the saved executable address, stack bounds, selectors and privilege flags.
Native ABI v1 adds GETPID (5) and YIELD (6) in this cooperative test context;
INFO advertises the cooperative-task capability only for these tasks.

YIELD saves the current frame, selects the next runnable task in round-robin
order, selects its private CR3 and returns through IRETQ. EXIT removes a task
from rotation; the final exit returns to the existing kernel root. The boot
regression verifies five real address-space switches, two yields per task,
distinct PID values at identical virtual addresses, preserved stack/register
values, independent stream contents and clean PMM accounting. Host tests
exercise the scheduler separately, including invalid frames and last-task
yield/exit. Any unexpected fault aborts the synchronous regression.

This is a single-CPU cooperative test with maskable IRQs off, not a production
scheduler: preemption, arbitrary process creation, shared-address-space
threads, SIMD/FPU/TLS state, blocking/wake queues and per-process handles
remain unimplemented. No driver or physical boot path changes.

## Build 125 — cooperative threads, TLS/SIMD and anonymous pages

The existing isolated-process fixture is retained. A second QEMU-only
fixture runs two cooperative contexts in the same address space with one PID
and distinct TIDs, separate guarded stacks and two dedicated TLS pages.
On switching between these contexts the kernel saves/restores x87 and
SSE state with FXSAVE64/FXRSTOR64 and sets IA32_FS_BASE to the next TLS page.
The original kernel control registers, FS base and FPU state are restored.
This test is restricted to legacy x87/SSE (no XSAVE/AVX) and IRQs off.

The native ABI adds GETTID (7), ALLOC (8: page count) and FREE (9: exact
address/page count). The test session advertises the available features.
The reserved 16-page heap can allocate contiguous virtual ranges from
zeroed owned RAM; separate roots remain isolated. Only RW/NX mappings
are permitted. Allocation commits after all frames are obtained, frees
invalidate the active TLB before scrubbing/release, and release failure
quarantines an owned frame until image discard. ELF segments cannot
overlap the reserved heap, TLS or stack area. Host regressions cover
allocation, exact-run validation, OOM rollback, isolation and zero on reuse.
The live fixture tests shared heap access, reallocation, separate stack
and FS values and XMM preservation over five thread-context switches.

This remains a controlled two-thread boot test, not general application
thread creation, a preemptive scheduler, complete TLS ABI or production
VM allocator. No physical driver or normal laptop boot path changed.

## Build 126 — callable thread lifecycle

The trusted ring-3 test now starts with one main thread and creates a
worker using THREAD_START (10: executable trampoline VA, RDI argument,
zero). The worker receives fresh stack, TLS and initial x87/SSE state;
the kernel validates the entry and every reserved writable NX page.
THREAD_JOIN (11: TID, zero, zero) blocks the main thread cooperatively
until the worker exits, or immediately consumes an already exited worker.
The result is an unsigned 32-bit exit status or a negative ABI error.
In this session EXIT rejects wider statuses, and the main thread cannot
exit while a worker remains unjoined. The slot can be reused after join
with a new monotonically increasing TID; stale joins fail. The raw entry
trampoline must explicitly EXIT, not return like an ordinary C function.

Host tests and the QEMU fixture cover invalid entry, occupied slot,
join-before-exit and join-after-exit, stale IDs, fresh TLS/stack on reuse,
and preservation of main-thread SIMD/TLS. The fixture runs only with
interrupts disabled and a single worker slot. This is not pthreads,
preemption, general wait queues, or an arbitrary application runner.
The existing network and physical boot paths remain unchanged.

## Build 127 — process-owned file descriptor interface

The trusted dynamic-thread session now owns a bounded kernel file table
(shared by threads, never shared across different image owners). New
native calls OPEN (12: path VA, byte length, access bits), CLOSE (13:
handle, zero, zero), SEEK (14: handle, absolute offset, zero) and FSTAT
(15: handle, output VA, 16) complement READ and WRITE. Access bits are
1=read, 2=write, or both. The stat result contains two uint64 values:
current size and granted access. Nonnegative values are results; negative
values are ABI errors. Close invalidates the handle; a monotonic handle ID
is never reused within a session. Four simultaneous handles have separate
offsets; fd 0 and 1 retain their original test-stream meaning.

This initial backend exposes exactly /boot/abi (immutable kernel data)
and /tmp/runtime (512-byte process-local RAM file). No disk filesystem,
arbitrary path creation, sparse files, truncation, or sockets are exposed.
Seek accepts only absolute offsets within the file. Writes are bounded and
all source pages are checked before any mutation; failed read copy-out
does not advance the cursor. The table is reset on fixture completion.
Host tests cover cross-page I/O, access rights, EOF, path rejection,
capacity, stale IDs, independent cursors and owner mismatch. The live
worker writes to a descriptor opened by its parent; the parent joins,
stats, seeks, reads and closes it. Both use the same process table.

The native file ABI is a prerequisite for a real filesystem provider and
Helium runtime, not yet disk-backed application I/O. No drivers, existing
disk commands or physical boot paths are changed.

## Build 128 — first C++ compatibility SDK against pinned Chromium

The uploaded Helium 0.23.2 archive (commit
3a97b388de678b2e0f4f818dbbeb4f477a46b93e) is a source overlay and patch set
requiring Chromium 159.0.8154.107. The complete patched Chromium checkout
and its generated GN/Ninja dependencies are not present in the workspace.
This is a compatibility build against its real upstream platform code,
not a build of the browser executable.

The `chromium-probe` directory contains the original Chromium
`base/posix/eintr_wrapper.h`, `build/buildflag.h`, and a minimally modified
`build/build_config.h` from that exact tag, with the Chromium BSD license.
The modification recognizes __ninja__ and IS_NINJA instead of identifying
the target as Linux; the experimental configuration opts into POSIX-style
code only for initial SDK testing. The complete GN platform target does
not exist yet. Source blob IDs before modification:
aad0534f30762abbfe34eaab6fa32b6d9fca062a (EINTR wrapper),
634697986ceae78f0c9239e8824f40f551332b8c (buildflag),
0e3bcb4558393b36ac8b5b62693ed1fcbdf13e6b (build_config).

The separate freestanding C++ SDK supplies open/read/write/close/lseek
and a minimal size-only fstat together with per-thread errno on the
native INT 0x80 ABI. GETTLS returns the current user TLS VA; the prototype
reserves offset 128 for errno. SEEK supports signed offsets relative to
start/current/end, refuses underflow/overflow and holes. The descriptor ID
range is capped at INT32_MAX for the C interface. Unsupported open flags
are explicitly refused. Read/write may return a short transfer capped at
256 bytes. The SDK is NOT a complete POSIX libc, does not expose disk
creation or sockets and requires an active native TLS session.
C++ exceptions, RTTI, TLS relocations, stdlib and dynamic linking remain
unsupported.

The embedded trusted ELF now links a C++ compatibility test without host
libc or libstdc++. It exercises Chromium's actual HANDLE_EINTR/IGNORE_EINTR
macros, the file wrappers, seek, EOF and error translation in ring 3.
The host loader regression still verifies separate RX/R/RW segments; the
boot marker requires the C++ test to finish before the worker/file tests.

To reproduce the separate original Helium source check, run
`python3 browser-source/ninja-port/check-helium-source.py <archive>`.
The check compiled the uploaded archive's importer_constants.h and
helium_services/pref_names.h against the Ninja platform flags. A real
Helium frame_corner_radius.cc syntax build stopped at the missing
chrome/browser/ui/layout_constants.h from the required patched Chromium
tree. No stub was substituted. Next obtain the full matching prepared
Chromium tree, apply Helium's patch series, configure GN for Ninja and
continue filling real dependencies (socket/event loop, filesystem,
threads, IPC, graphics, sandbox, clocks and C++ runtime). Keep the
original Helium archive unchanged and the existing Ethernet/Wi-Fi paths
untouched.

## Prepared upstream tree — verified source integration

The original user-supplied archive is pinned by SHA-256
`5a7422a649e7d27fce7b18233bba90bb1c54f6330284f4311163e10fc6b36bb6`.
The matching prepared Chromium download is
`chromium-159.0.8154.107-base.tar.zst` (2,046,110,271 bytes), verified against
upstream SHA-256
`42ea0b80973b7d765ad4fadcfabd839cac55dd09f8be454f8ab1a88384957c5d`.
In a disposable workspace with adequate disk space, extract the Helium ZIP
and run these commands from its root, creating an empty source directory and
download cache first:

```sh
python3 utils/downloads.py retrieve -i downloads.ini -c /path/to/cache
python3 utils/downloads.py unpack -i downloads.ini -c /path/to/cache /path/to/source
python3 utils/downloads.py retrieve -i deps.ini -c /path/to/cache
python3 utils/downloads.py unpack -i deps.ini -c /path/to/cache /path/to/source
python3 utils/patches.py apply --no-fuzz /path/to/source patches
```

The actual run verified the base and all three dependency hashes, extracted
the full tree, mounted the original overlay and applied all 453 patches
without fuzz. The prepared tree and upstream assets remain outside GitHub;
respect the original licenses (including separately licensed nonfree assets).
The earlier missing layout_constants.h and kHeliumBasePadding are now present.

Run `python3 browser-source/ninja-port/probe-prepared-helium.py /path/to/source`
against that disposable tree. This checks the precise Chromium version and
only installs our platform header if the original Git blob matches or the
adapted header is already present. Actual Helium headers pass with the
Ninja platform flag without host headers. Original frame_corner_radius.cc
also passes a hosted GCC 14 C++23 syntax diagnostic with the complete
Chromium dependencies; compiling it freestanding still fails because
hosted standard C++ facilities are needed. This is not an executable,
native libc/stdlib implementation or a browser build. The GN Ninja-OS
target, native C/C++ runtime, process/IPC, sockets, and graphics platform
integration remain to be implemented and tested.

## Build 130 — bounded native C memory runtime

The native SDK now supplies malloc, calloc, realloc, free, memcpy,
memmove, memset, memcmp and strlen. The allocator uses exact anonymous
RW/NX page runs via the existing native ALLOC/FREE syscalls, with a
process-local 16-entry allocation table, page alignment, checked size
arithmetic and explicit ENOMEM on exhaustion. The trusted cooperative
fixture has a 64 KiB total heap; allocations each consume at least one
page. Realloc preserves data and the old pointer on ordinary allocation
failure. Invalid non-null free/realloc inputs are rejected by the
prototype. There is no heap expansion, general-purpose libc, preemptive
thread safety, standard C++ library or native browser executable yet.

The original assembly fixture retains its fixed RX/R/RW addresses; a
new separate RX load segment holds the growing SDK and C++ probe.
W^X and old fixture data/stack guard assertions remain intact. Host ELF
regressions verify the extra segment, including rejection of W+X.
The ring-3 boot probe now covers allocation alignment, calloc, overlapping
memmove in both directions, realloc data preservation and failure,
overflow, exhaustion, release and zeroed reuse. Local kernel linkage
and ELF/syscall regressions passed; live execution is the CI boot gate.
No Ethernet/Wi-Fi code or DMA safety gate is changed.

## Build 131 — 4 MiB native allocation arena

The maximum trusted-process heap grows from 16 to 1024 4 KiB pages
(64 KiB to 4 MiB, 64x). The kernel and freestanding C SDK share the
geometry through user-abi.h. Physical pages are still allocated only on
request; staging reserves the necessary page-table leaves, not 4 MiB of
data. TLS follows a new unmapped guard page beyond the heap. The loader
refuses image segments overlapping the heap, guard or TLS reservation;
existing fixture addresses and permissions are unchanged.

Run lengths now use uint16_t and an out-of-range continuation marker.
The allocator searches contiguous virtual holes in one pass, stages
all physical frames before publishing any mappings and rolls back on
allocation failure. Free validates every leaf and exact-run ownership,
revokes all mappings and invalidates translations before releasing
any frame. A release failure retains quarantine semantics. Allocation
and free use constant-size stack scratch rather than giant page arrays:
the ring-0 syscall stack remains 16 KiB. The SDK tracks up to 1024 page
runs per trusted process. One page per small allocation remains inefficient;
general-purpose suballocation, demand mapping, preemptive thread safety,
and hosted C++ library support are not implemented by this change.

Host tests exercise a full 1024-page run crossing multiple page tables,
300-page rollback, fragmented holes, exact lengths and continuation
entries, isolated address spaces, the TLS guard, and invalidate-before-
release ordering. The live C++ probe fills and checks every page of a
4 MiB run, tests allocation refusal while full, then checks zeroed 256 KiB
reuse and realloc growth to 512 KiB. Local kernel link and sanitizer-backed
ELF/syscall tests passed; live execution remains gated by CI.
No networking drivers or existing DMA safety gates were changed.

## Build 132 — small-object allocator and C++ allocation ABI

The native SDK now packs allocations of 1–1024 bytes into power-of-two
size classes (16, 32, 64, 128, 256, 512 and 1024). A 4 KiB slab reserves
512 bytes for bounded per-slot requested lengths; larger allocations
continue using exact native page runs. Empty slabs are immediately
returned to the kernel. Free and realloc verify exact occupied slots,
calloc clears reused storage, realloc preserves the requested byte count,
and an uncertain page release poisons the SDK allocator before further
slab access. The native heap remains 4 MiB with RW/NX and TLS guard
enforced by the kernel. The metadata belongs to the trusted process;
this is not a hardened or preemptive allocator.

A minimal freestanding <new> allocation ABI supplies scalar/array
new/delete, sized deletion, placement new, nonthrowing allocation and
adjusted alignment up to 4096 bytes. Required new traps on failure
because this process has no exception unwinder; nothrow returns null.
The header is an SDK bootstrap subset, not Chromium's actual hosted
libc++ implementation. No standard-library containers, exceptions,
general static initialization, RTTI or browser executable are claimed.

The new sanitizer-backed host test links the actual SDK implementation
with renamed C symbols and a simulated exact-run kernel page service,
checking packing (300 24-byte allocations occupy three pages rather
than 300), invalid/free rejection, reuse, realloc/OOM, whole arena and
quarantine. The trusted native probe exercises these allocation paths
and actual C++ new/delete expressions, alignment and full heap recovery.
Kernel link, host SDK test and existing ELF/syscall tests pass locally;
physical execution and native boot are separate verification stages.
Network drivers and DMA safeguards remain unchanged.

## Genuine Chromium libc++ bootstrap

The optional `helium-libcxx-test` target uses the actual prepared Helium
Chromium source tree, not replacement container implementations. It uses
Chromium's pinned libc++ 24 headers and upstream algorithm.cpp
(libc++ DEPS revision def01bd012f56d2fd8f5e2dc75dc28a846ab9cdb),
with the matching Clang 24 revision c3223914b50811fb3be915840f06456acb83d096.
Upstream code remains in the prepared tree under its original licenses
(LLVM Apache-2.0 WITH LLVM-exception); the script does not redistribute
the compiler or copy the library source into this repository.

Run from the repository root, using the previously prepared tree and
matching compiler:

    make helium-libcxx-test HELIUM_LIBCXX_TREE=/path/to/chromium HELIUM_CLANGXX=/path/to/clang++

The script checks the upstream config hash and compiler/library versions,
retains Chromium's __Cr ABI namespace, and explicitly disables unsupported
hosted features. Native target compilation has no host include paths,
host libc or host C++ standard library. The optional ring-3 fixture tests
real std::array, span, optional, vector (including allocation, reserve,
erase and destruction), string_view and an out-of-line upstream sort
specialization. User-only compiler flags allow baseline x87/SSE, not AVX;
kernel flags are unchanged. The ELF linker explicitly places Clang's
large-model sections under the existing segment permission/bounds checks.

The optional Linux AMD64 harness executes the same target objects 100 times
with the actual Ninja allocator and simulated page syscalls, checking that
each iteration releases all page runs. The normal loader regression also
stages the alternate ELF; an alternate kernel embeds that fixture as
build/kernel-libcxx.elf. This is not a native boot result or a browser ISO.
The ordinary kernel/ISO and CI targets retain their existing fixture and
require no upstream downloads.

This is a partial freestanding library bring-up, not a full hosted C++
standard library: std::string's out-of-line implementation needs numeric
conversion and formatting APIs, and threading, time, filesystem, random
device, localization, wide-character conversion, exceptions/RTTI and
unwinding remain unavailable. At that stage the SDK remove() explicitly returned ENOSYS.
No networking/DMA code changed. Do not mark Helium or the hosted library
complete until its actual dependencies link and native execution passes.

## Native cooperative C++ threading adapter

The SDK now exposes native thread start/join, identity and yield,
an acquire/release owner-checked mutex, and a single-waiter condition
variable. The AMD64 entry trampoline adjusts the kernel's fresh-stack
convention to the SysV C++ call ABI. The parent keeps its thread object
alive until join; the child stores a pointer result and explicitly exits
through the native syscall. The native boot fixture adds a third worker
after the existing two lifecycle checks: it contends on the parent's
mutex, verifies wrong-owner rejection, waits cooperatively, signals the
parent's condition, returns its argument and joins. The kernel verifies
the exact eight context switches, five next-thread ID and final state.

A host test executes the same synchronization code across real host
threads for 100 contended wait/notify cycles; only gettid/yield are
adapted. The trusted ring-3 ELF and existing loader/allocator tests
are independent regression gates. The ring-3 test is not claimed
executed until the QEMU boot jobs pass. This is a cooperative, one-child
thread API, not POSIX pthread nor full std::thread/std::mutex support.
Timed waits, TLS destructors, preemptive/SMP operation, additional
threads, and libc++ integration remain outstanding.

## Unbuffered native C stream subset

The SDK implements fopen (existing files, read or update), fclose,
fread/fwrite, fseek/ftell, fgetc/fputc, fflush, feof/ferror and clearerr.
Transfers are split into native 256-byte calls and preserve complete-item
counts, sticky errors, and EOF semantics. The host regression executes
the actual stream adapter and same fixture against temporary host files
with bounded low-level calls; the ring-3 fixture runs against the native
read-only boot file and process-local runtime RAM file. It checks partial
items, read-only refusal, unsupported modes, overflow, and a 300-byte
round trip across the syscall boundary. The kernel checks every byte and
that no descriptor remains open at exit.

This is not a full libc stdio or C++ iostream implementation. The file
service is limited to two named objects, with 512 bytes of writable RAM;
creation, append, truncation, directory traversal, persistent storage,
formatted I/O, buffering, and libc++ filesystem/iostream integration
remain unsupported. Native execution requires a passing QEMU boot job.

## Bounded RAM file update modes

The fixed writable RAM object now supports native truncate-on-open and
append-on-write, and bounded sparse seeks to its 512-byte capacity.
The SDK exposes O_TRUNC/O_APPEND and stdio w/w+/a/a+ (including binary
spellings). Append selects the current end on every write, even after a
seek; truncation clears all old bytes only after allocating a valid
handle. Other open offsets survive truncation. Reads beyond the new end
return EOF, zero-length or failed writes do not extend the file, and
successful sparse writes zero-fill the gap. Boot data remains read-only.
Tests cover handle exhaustion without truncation, partial/failed copies,
old offsets, zero-fill, append after seek, and stream-level round trips.

This extends the existing sandbox object only: O_CREAT, arbitrary file
names, directories, persistent storage and C++ filesystem/iostream
remain unimplemented. It does not provide a general POSIX filesystem.

## Private named RAM files

The native file service now has four additional 512-byte named objects
per dynamic process, shared only by that process's cooperating threads.
O_CREAT and O_EXCL, the unlink syscall, SDK unlink/remove and exclusive
stdio write modes are implemented. Names are flat, case-sensitive ASCII
leaves in /tmp (letters, digits, dot, underscore, hyphen; no dot/dot-dot,
slashes, traversal or arbitrary paths). The immutable boot object and
the original runtime object cannot be removed. Creation and truncation
require a free descriptor; exhausted slots do not change existing data.
Unlink removes the name immediately, but an open handle retains its
original object until close; recreating a name allocates a different
object. The last close of an unlinked object clears its data and slot.
All mappings and user copies remain checked and bounded.

Host regression runs the native syscall implementation and the actual
SDK stream adapter independently, including capacity, namespace isolation,
failed creation, exclusive creation, unlink-while-open and name reuse.
The ring-3 boot fixture exercises the SDK path and checks that all
temporary bytes and descriptors have been reclaimed. This is a private
volatile RAM namespace, not an on-disk filesystem, directory API or
full C++ filesystem/iostream port. File permissions are process-private,
not a general POSIX mode/ownership implementation.

## Reproducible genuine upstream library CI

The independent-kernel workflow includes a separate helium-upstream job.
It obtains only the original Chromium-pinned libc++, libc++abi, libunwind
and LLVM libc source repositories at exact DEPS revisions. It verifies
Chromium's configuration SHA-256 and the matching 58,862,184-byte Clang
package SHA-256 and revision before running the existing
helium-libcxx-test target, then boots the alternate kernel in QEMU with
the same tested ISO fixtures. Source licenses remain in the original
checkouts. There is no upload of the downloaded third-party compiler.
Regular release ISO and existing tests are unchanged.

The currently linked upstream subset still tests containers and algorithms;
libc++abi, libunwind and LLVM libc are provisioned for subsequent integration,
not yet linked. Neither the complete hosted runtime, full std::string nor
Helium browser is claimed by this gate. Any download, compilation or boot
failure fails this job independently; it is not silently treated as success.
