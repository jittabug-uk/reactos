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
images and rollback at each allocation failure. Build 146 passed the PE staging regression in GitHub CI. The subsequent
QEMU boot regression embeds the same PE and starts its entry at CPL3 with
Microsoft x64 stack alignment and shadow space. An unmapped sentinel captures
a controlled RET instruction-fetch fault; only the expected user fault,
RAX=110, stack position, private CR3 and restored kernel state count as a pass.
This is a trusted test-only return boundary, not Windows process termination
or a Windows system-call implementation. QEMU results are required before
claiming the execution checkpoint.
The existing ELF loader and user-mode tests remain required.

## Second PE32+ checkpoint

Build 147 passed 17/17 CI jobs, including the standalone PE user-mode return.
The next checkpoint links a genuine fixed-base PE32+ EXE against a separately
linked, no-entry `ninjaprobe.dll` using a real import library. A restricted
pair loader checks each module's geometry, one import descriptor, matching
module/function names, named export and executable target before allocating.
It patches the IAT via the owned kernel alias while preserving RO/NX, and
stages both images in one private address space. Host tests exercise malformed
tables, forwarders, non-code targets and allocation rollback. The QEMU smoke
test must verify the imported DLL function returns 110 before claiming success.
This is an original test DLL, not a replacement for a Windows system DLL.
Relocation, DLL initialization, ordinal imports, arbitrary modules and Windows
APIs remain unsupported.

## First Win32 API checkpoint

The Windows API fixture imports `GetCurrentProcessId` via a genuine PE
import table from a narrowly scoped, original `kernel32.dll` compatibility
bridge. The public DWORD API contract is documented at
https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getcurrentprocessid .
The bridge queries the existing native kernel task dispatch, not a constant
or a Windows syscall. A host regression verifies binding and distinct
kernel-owned process IDs; a QEMU regression runs the same EXE in two private
address spaces and requires one process ID query per run and distinct IDs.
The bridge is not a system-wide Kernel32 replacement, and the controlled
return sentinel remains test-only, not Windows process exit.

## Multi-import and controlled process termination checkpoint

The next original Kernel32 bridge exports GetCurrentProcessId,
GetCurrentThreadId and ExitProcess. The latter two documented contracts
(https://learn.microsoft.com/en-us/windows/win32/ProcThread/process-and-thread-functions
and https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess)
are implemented only for the current private single-thread process fixture.
Full multithread process termination, DLL detach and handle lifecycle remain
future work. The loader resolves three real imports by export name/ordinal
index, checks all entries and rejects duplicate or malformed tables before
patching IAT slots. The QEMU gate requires all three calls in order and
actual kernel task exit status 514 instead of a return sentinel. The
earlier one-import and static PE regressions remain required.

## Next steps, in order

1. Execute the fixed PE fixture through the new QEMU ring-3 return-boundary regression;
   verify the Microsoft x64 call returns 110 in CI.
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

## Controlled PE32+ base relocation checkpoint

A separately linked AMD64 PE fixture uses the conventional 0x140000000
preferred base, DYNAMIC_BASE, a real linker-generated DIR64 relocation,
and an absolute address operand that reads data and returns 110.
The loader maps it at Ninja's isolated user-image base and patches the
absolute operand through the private kernel alias before activation.
The bounded standalone profile validates the entire base relocation
directory first, refuses unsupported types, out-of-image pointers,
overlapping fixups, page-crossing fixups and malformed blocks, and
preserves executable RX and data RW/NX mappings. The host regression
checks the original file is unchanged and allocation rollback is complete.
The QEMU gate must prove the relocated operand actually works at CPL3.
This is not general relocation support: imported images, arbitrary
load addresses, other relocation types and TLS are not yet covered.

## Initial Windows x64 process environment checkpoint

For the existing single-thread Win32 lifecycle fixture, initialize a
minimal TEB prefix and PEB prefix in two private RW/NX pages. The
trusted kernel task supplies IDs; the TEB includes stack bounds, self,
client IDs and the PEB pointer, and the PEB holds the actual image base.
The native shared-thread FS/TLS path refuses a Win32 image. This uses
the x64 layout described in the public Microsoft winternl TEB/PEB docs
and the established x64 field offsets documented at
https://reverseengineering.wiki/index.php/Platform:Windows/PEB_and_TEB
(https://learn.microsoft.com/en-us/windows/win32/api/winternl/ns-winternl-teb
and https://learn.microsoft.com/en-us/windows/win32/api/winternl/ns-winternl-peb).
The boot test sets GS base only for the trusted lifecycle execution,
restores the kernel's GS base, and verifies actual CPL3 GS-relative
reads, stack bounds, a PEB image pointer to mapped PE headers, and
client IDs matching imported API returns before ExitProcess status 514.
Host tests verify values, private process isolation, rejected bad IDs,
reinitialization and native shared-thread misuse. This is only a
prefix, not a full TEB/PEB implementation: loader lists, process
parameters, TLS arrays, multi-thread Windows scheduling and arbitrary
application use remain unimplemented. QEMU verification is required.

## Windows loader module list and process parameters

For the existing private single-thread Win32 fixture, the PEB now points
to a bounded loader structure containing a circular doubly-linked
InMemoryOrder list for the actual mapped EXE and original Kernel32
bridge. Each entry has its mapped base and UTF-16LE full name; the PEB
also points to the initial ImagePathName and CommandLine descriptors.
The two logical C:\Ninja fixture paths and test command line are trusted
metadata, not evidence of an installed filesystem or Windows DLL.
Input accepts bounded printable ASCII metadata converted into UTF-16LE,
and rejects empty, overlength or invalid input prior to mutation.
The limited layout follows Microsoft's documented public structure
prefixes:
https://learn.microsoft.com/en-us/windows/win32/api/winternl/ns-winternl-peb_ldr_data
https://learn.microsoft.com/en-us/windows/win32/api/winternl/ns-winternl-rtl_user_process_parameters
Host regression checks both private process contexts, all link pointers,
both mapped bases, descriptor lengths, exact UTF-16 data and terminators.
The actual Windows-format CPL3 fixture tests the circular list, mapped PE
headers, module name, parameters, and prior ID/exit requirements. Full
loader lists, arbitrary DLL load/unload, full process parameters, actual
path resolution and general Unicode arguments are not implemented yet.

## First Win32 virtual memory API checkpoint

The original Kernel32 bridge now exports VirtualAlloc, VirtualFree and
GetLastError, in addition to the existing identity and exit APIs.
The narrow supported contract is NULL requested base, nonzero bounded
byte count, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE; the private page
allocator returns zeroed RW/NX pages at a 64 KiB-aligned base. MEM_RELEASE
requires the original region base and zero size. Unsupported modes
(including executable allocations) fail; the private TEB LastErrorValue
provides failure information. Free revokes mappings and invalidates TLB
entries before scrubbing and releasing frames. Kernel dispatch is limited
to an initialized private Windows fixture. Windows nonvolatile RSI/RDI
are preserved by the x64 bridge. See Microsoft's documented API contracts:
https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc
https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualfree

Host checks exercise invalid flags, oversize and allocation failure,
exact base release, invalid interior/double free, alignment, private
address spaces, data zeroing and reuse. The real PE fixture calls the
imported APIs, tests actual cross-page writes, failure codes, preserved
registers and reallocation before its existing exit status. The QEMU gate
must pass before claiming ring-3 execution. Separate reserve/commit,
decommit, protect, file mappings, arbitrary addresses and general NT
memory manager semantics are not supported.

## Initial synchronous Windows file API checkpoint

The original Kernel32 bridge adds CreateFileW, ReadFile, WriteFile and
CloseHandle. Microsoft x64 register and stack arguments remain intact;
kernel code copies stack arguments, checks the complete buffer and
byte-count destination before I/O, and uses the existing native file
namespace and handle engine. Only initialized private Win32 processes
are admitted; each owns its own file table. Supported profile:
case-insensitive ASCII filenames passed as UTF-16 under C:\Ninja\,
translated to private /tmp named RAM files, CREATE_NEW or OPEN_EXISTING,
GENERIC_READ/WRITE, sharing disabled, normal attributes, null security
and template handles, synchronous I/O with no OVERLAPPED. Each file is
bounded to 512 bytes; per-call I/O is at most 256 bytes. No actual disk
path or persistent file is represented by these logical test paths.
The fixture creates a file, writes four bytes, closes, reopens, reads,
closes, and checks stale handle failure; the host also checks duplicate
create, exclusive sharing, invalid out pointer before read, EOF,
per-process isolation, and prior memory/native ELF regressions.
API contract references:
https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilew
https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile
https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-writefile
https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-closehandle
QEMU verification is required. Persistent NTFS, general path/Unicode
handling, sharing modes, asynchronous I/O and larger files remain future
work.

## First persistent NTFS-to-Win32 read checkpoint

The QEMU-only explicit WINREAD DISK PART PATH command selects an existing
NTFS partition through the existing bounded read-only NTFS reader and
obtains a complete file of at most 256 bytes. It exposes that snapshot
only as a read-only private C:\Ninja\disk.txt alias, not the disk itself.
A separately linked genuine Windows PE32+ fixture imports CreateFileW,
ReadFile, CloseHandle and ExitProcess, hashes the actual bytes at CPL3,
checks EOF, closes the handle, and returns the checksum through the
existing process termination service. A second controlled ring-3
transition runs after device discovery; IRQs, GS, EFER, CR3, IDT and
owned pages are restored and verified. No writer or physical disk
access reaches the application. The host regression checks exact binary
bytes, denied write access, oversize and duplicate snapshot refusal.
The native-file-create CI scenario opens a root file after reboot and
a nested file, compares independently computed hashes, rejects a missing
or larger file, and retains the existing exact disk-image comparisons.
QEMU must pass before claiming persistent NTFS read execution.
This is a bounded snapshot bridge, NOT direct/general NTFS access,
persistent WriteFile, arbitrary PE loading from disk or an installer.

## Confirmed persistent Windows file creation checkpoint

WINCREATE DISK PART PATH is an explicit QEMU-only command. It stages a
separately linked genuine PE32+ writer using CreateFileW, WriteFile,
CloseHandle and ExitProcess. The application writes into its own private
RAM object; only after successful termination and closure does the
kernel capture the bounded output. It passes those bytes through the
existing read-only NTFS create preview and identity/metadata checks.
Disk writes still require the existing one-use CREATE token and retain
all partition/flush/metadata constraints; physical WINCREATE is refused.
Neither a disk pointer nor an NTFS writer is exposed to user mode.

The native-file-create CI scenario now uses WINCREATE for HELLO.TXT,
first rejects a wrong token, then confirms a fresh preview. Independent
NTFS tools compare the exact file contents and existing full-image
comparison checks all disk sectors against the native reference. A new
boot reads it via the Windows reader checkpoint. Local host tests load
both four-import PE disk fixtures and verify IAT permissions and
rollback; existing host tests validate RAM WriteFile and native/Win32
regressions. QEMU confirmation is required. This is staged creation of
a new bounded file with explicit trusted confirmation, not ordinary
persistent WriteFile, arbitrary overwrite, concurrent I/O, or broad
application filesystem compatibility.

## First PE executable loaded from NTFS disk

WINRUN DISK PART PATH is an explicit QEMU-only controlled launch.
The NTFS reader obtains the complete ordinary file (up to 64 KiB),
refusing unsupported streams, uninitialized tails or oversized files.
A failed sector read leaves no usable length and scrubs partial data.
The new launcher admits only an exact byte match to the bundled trusted
Windows writer fixture. It stages the supplied disk bytes themselves
through the existing PE/DLL loader, not the embedded reference. The
existing controlled CPL3 sequence then calls the actual Win32 imports
and returns its private RAM output checksum without any disk write.

A separate disposable NTFS image is seeded using independent ntfscp
with the actual linked PE from CI and a same-length changed copy.
The QEMU gate requires successful execution and output checksum for the
original, refusal for the altered and missing files, and byte-for-byte
unchanged disks. Host tests cover complete resident/nonresident reads,
capacity, uninitialized tail, directory refusal, and partial read scrub.
Existing PE/Win32/native host tests pass. This is the first controlled
disk-loading checkpoint, not arbitrary third-party Windows EXE support;
the original bridge DLL remains bundled and only reviewed fixture
execution is authorized.

## Relocatable PE with genuine Windows API imports

The controlled disk writer now links at the conventional x64 preferred
base 0x140000000, with DYNAMIC_BASE and six DIR64 relocations. It requires
both relocation and named kernel32 import resolution to run at the
existing private Ninja-OS user address. The complete fixup table is
checked before allocating an image, including sorted nonoverlapping
in-image pointers and initialized targets. Imported-image relocations
are limited to RX or RW section bytes, never the read-only import
metadata or IAT. Both relocation and IAT patches use private kernel
aliases without granting user write access to executable pages.
Host tests verify the actual path, payload and imported call operands
after relocation, IAT permissions, malformed blocks and targets,
and allocation rollback. Existing disk execution and persistence QEMU
gates now exercise this same relocated writer fixture. This is still a
restricted one-module, reviewed-fixture profile, not general ASLR or
arbitrary third-party Windows application execution.

## Runtime module and API discovery

The original kernel32 bridge exports 14 functions. GetModuleHandleW
supports NULL (main executable) or the case-insensitive kernel32.dll
basename. GetProcAddress resolves supported case-sensitive named exports
from the already validated kernel32 export table, retained in the
kernel-owned image object; it never trusts a user-writable PEB module
list or caller-controlled export table. Unsupported modules and ordinals
fail, malformed user pointers are checked, and returned addresses must
still be user RX. GetCommandLineW returns the private process parameter
string, and SetLastError updates the calling TEB. The genuine lifecycle
EXE imports all fourteen, dynamically calls a resolved function, checks
the command line, and verifies error handling. Host tests exercise
module/ordinal/name/pointer errors and a corrupted PEB module pointer.
This is initial runtime discovery, not LoadLibrary, ordinal exports,
a full loader, or general third-party application execution.

## Unbound PE import geometry variants

The named import loader now bounds import descriptors independently of
the thunk/name storage rather than requiring one contiguous declared
directory. An absent OriginalFirstThunk is handled by the unbound
FirstThunk table. The optional IAT data-directory entry may be absent;
when present, it must match the validated, null-terminated IAT length.
DLL basenames match case-insensitively while export symbol matching
remains case-sensitive. Tables and strings stay in initialized read-only
non-executable sections, and the IAT cannot overlap descriptors, an
independent lookup table or import names. Bound, ordinal, duplicate,
multi-module, malformed, and unsupported imports remain refused.

The actual linked Windows API probe is post-linked to use uppercase
KERNEL32.DLL, a descriptor-only directory, no OriginalFirstThunk and
no optional IAT directory; its machine code and imported PID function
are unchanged. Both existing QEMU process-isolation executions therefore
require the broader loader. Host regression additionally covers separate
lookup tables with a descriptor-only directory, wrong lengths,
misalignment, aliasing, missing terminators, and existing rollback.

## AMD64 function and unwind metadata admission

The named-import PE profile now validates and maps read-only AMD64
RUNTIME_FUNCTION records and version-1 UNWIND_INFO with no handlers or
chaining. The runtime function table is bounded, sorted and nonoverlapping,
and each function range must be initialized RX code. Unwind data is
bounded, aligned, initialized RO/NX, and must not alias the runtime table
or patched IAT entries. Basic nonvolatile-register save, frame setup and
stack-allocation operations are structurally checked including extra slots
and prologue offsets. Unsupported flags, operations and malformed entries
are rejected before page allocation. The actual linked PID probe now
includes .pdata and .xdata describing its real 40-byte stack allocation;
both QEMU PID contexts must load this image. Host tests check mapped
metadata and malformed records. This is metadata admission only, not
stack unwinding, structured exception handling (SEH) or arbitrary
Windows executable support.

## Native x64 driver-format admission (dormant)

A separately linked original Windows native-subsystem .sys test image
with the standard x64 DriverEntry symbol now enters a separate restricted
driver-format admission path. It imports RtlInitUnicodeString by name from
an original test export image named ntoskrnl.exe (not Microsoft code);
the loader validates both native-subsystem images, resolves the import,
applies DIR64 relocations and stages private user-address pages with
RX/R/NX/RW protection. Driver-format images are marked and denied by
user task/frame initialization, and never activated or mapped into the
kernel. The boot self-test stages, verifies and discards the driver before
any ring-3 execution, checking that all physical pages are returned.
Host tests validate both relocated operands, IAT export, wrong subsystem
and import rejection, rollback, and denied task creation. Both standard
and libc++ kernel fixture builds carry the driver resources.
This is a first driver-loader format checkpoint only: DriverEntry is not
called; no WDM/KMDF, NT kernel object, IRQ, DMA, PnP, or actual third-party
Windows driver execution is provided.

## Controlled DriverEntry ABI execution

The original native-subsystem driver fixture now validates a synthetic
x64 DRIVER_OBJECT (Type, Size, DriverStart, DriverInit and initially
null DriverUnload) and its UNICODE_STRING registry argument. It calls
its resolved RtlInitUnicodeString import, checks actual length and
buffer contents, installs a fixture-local unload pointer, and returns
STATUS_SUCCESS. Only the boot-embedded fixture may be entered from the
QEMU-only regression path: it receives its two Microsoft x64 arguments
in RCX/RDX and 32 bytes of caller shadow space at CPL3, with no native
syscalls, driver tasks, IRQs or device capabilities available. The
return must hit the non-present guard sentinel with exact fault
geometry and NTSTATUS zero; the unload pointer must resolve to an RX
byte of the staged driver. The test restores CR3, EFER, CR2 and IDT
and discards the owned pages. The unload routine is not executed.
An ordinary host executable runs the original assembly under the
Microsoft x64 ABI (including error cases) independently of the
PE-staging test. This tests the first DriverEntry ABI, not ring-0
third-party driver execution, PnP, WDM or KMDF.

## First bounded NT device-object services

The original native driver fixture now imports IoCreateDevice and
IoDeleteDevice as well as RtlInitUnicodeString. The restricted kernel
bridge accepts one unnamed FILE_DEVICE_UNKNOWN object, with at most
64 bytes of extension data, no characteristics/exclusive mode, and a
checked output slot on the private driver stack. It creates the device
prefix, links DriverObject.DeviceObject and zeroes the extension.
A duplicate create returns STATUS_INSUFFICIENT_RESOURCES; deleting
the exact live device scrubs both object and extension and clears the
link. The live state is kernel-owned, not inferred from writable fields.
The reviewed DriverEntry fixture calls create twice and delete once,
checks the returned object and zero extension, writes a test byte,
checks status and cleanup. The CPL3 test admits only these three calls
in order, then checks the object/extension bytes are zero and NTSTATUS
is zero. Host tests separately exercise the kernel service with invalid
parameters, output pointers, duplicate creation and incorrect deletion;
the original assembled DriverEntry also runs against a host stand-in.
This is a bounded private device-object test, not a general I/O manager,
device registration, IRPs, PnP, WDM/KMDF, or real hardware driver support.

## First synchronous IRP and unload lifecycle

The trusted driver now registers a real fixture-local IRP_MJ_CREATE
dispatch callback and retains its synthetic device at DriverEntry
return. The boot harness validates its registration and maps a
bounded partial x64 IRP plus IO_STACK_LOCATION in a separate private
page, with one pending request and the live device address. The
CPL3 callback receives the device and request in RCX/RDX, validates
the request and extension, sets IO_STATUS_BLOCK status/information
to zero, and calls the new named IofCompleteRequest export.
Kernel-owned pending/completed state rejects invalid, duplicate, or
premature completion/deletion, and the completed IRP page is scrubbed.
A third isolated invocation executes the registered DriverUnload;
it calls IoDeleteDevice, and the harness verifies the private
device/extension/link are scrubbed. Each invocation must return
through the exact checked guard fault, with the four expected
kernel bridge calls in order (create, duplicate create, complete,
delete). The original assembly is exercised by a host MS ABI test
with a stand-in, while host kernel service tests independently cover
pending status, wrong IRP, duplicate completion, early deletion,
and zeroing. Boot smoke requires the new lifecycle marker.
This is a single synchronous synthetic CREATE request, not a complete
IRP/IO_STACK_LOCATION implementation, I/O manager, real device
registration, asynchronous/completion routines, PnP or general WDM.

## Two-module Windows import graph (dormant)

A separately linked genuine Windows PE32+ executable imports
GetCurrentProcessId from the original Kernel32 test bridge and
RtlInitUnicodeString from an original, independently linked ntdll test
bridge. The latter contains no Microsoft code. Two bounded descriptors
may appear in either order; validation matches each DLL by name,
resolves named RX exports, checks both metadata graphs are disjoint,
and verifies the optional combined IAT directory and termination.
Both DLLs map into distinct private fixed-base ranges, with IAT writes
through kernel-only aliases and atomic rollback of the entire image.
The multi-module image is explicitly denied by the existing process
environment, native thread and task-frame admission paths. The host test
checks both actual IAT destinations, reversed descriptors, rejected
aliasing/repeated names/bound imports/malformed IAT, all allocation
failure boundaries and task refusal. This is a loader checkpoint only:
no three-module PEB, runtime loading, recursive dependencies, DLL entry,
ordinal imports, forwarders or execution yet.

## Release roadmap (acceptance gates, not percentages)

| Milestone | Release evidence required |
| --- | --- |
| Base OS | BIOS/UEFI QEMU boot, desktop, reboot, physical test where safe |
| Persistent installation | Real SSD install/reboot, NTFS integrity, recoverable failures |
| Windows loader | Unmodified AMD64 applications, multiple dependency DLLs, relocations, TLS, exception handling, loader lifecycle |
| NT and Win32 runtime | Real process/thread/synchronization, memory, files and registry; reuse compatible licensed upstream components; run external application binaries |
| Application installer | Real Windows package install/uninstall and persistence, not RAM-only staging |
| GUI/browser | Genuine Windows Helium binary starts, renders, uses TLS/network and sandbox correctly |
| NT driver ABI | Controlled VM driver load/unload, device and IRP lifecycle, PnP/power, interrupts, DMA isolation; then supported third-party driver hardware tests |
| Graphics/games | Real graphics stack, DirectX/Vulkan, sound/input and representative games; specify unsupported anti-cheat and driver dependencies |
| Release | Verified ISO, regression suite, physical hardware compatibility matrix, explicitly supported app/driver list |

Windows 11 x64 apps and drivers remain the primary target. Run locally
validated related changes as integration batches, retain complete CI
gates, and prepare subsequent changes off the active branch. A passing
development ISO is not a Windows-11-compatible release.

## Two-module Windows execution and dynamic discovery checkpoint

The existing dual DLL fixture now initializes a bounded three-entry
InMemoryOrder module list (EXE, Kernel32, NTDLL) in the private PEB, with
UTF-16 paths and mapped module bases. The fixed NTDLL base is admitted
only for an image with both validated modules and a completed process
environment; native thread admission remains refused. GetModuleHandleW
recognizes the NTDLL basename case-insensitively and GetProcAddress
resolves the already validated NTDLL named export from kernel-owned
metadata, not the writable PEB. Existing Kernel32 dynamic exports remain
available. The host checks the complete doubly-linked list, actual
IATs, dynamic lookup, malicious PEB edits, wrong module/ordinal/pointer
and previous rollback cases.

The QEMU-only boot fixture uses both independently linked PE DLLs,
reads the third module from the actual GS-relative PEB, calls
RtlInitUnicodeString through the IAT and then through an address obtained
with GetModuleHandleW and GetProcAddress, compares results, queries the
actual PID matching the TEB, and calls ExitProcess with status 0x4e54.
The separate controlled transition verifies four ordered kernel calls,
restores GS, EFER, CR2, IDT and CR3, and discards all pages. Both normal and
upstream kernel fixture builds embed the new PE files. Host regression
and changed freestanding objects pass; QEMU execution must be confirmed
by CI before claiming success. This is still an original reviewed test
fixture, not an external Windows application, general NTDLL, arbitrary
DLL loads, recursive module dependencies, full loader lifecycle or SEH.

## Batched compiler-generated PE and driver CREATE/CLOSE checkpoint

Build 165 passed the three-module PEB and original two-module assembly
execution tests. The next integration batch retains that fixed-base
assembly fixture as a host regression and replaces the QEMU fixture
with compiler-generated C code. GCC emits Microsoft x64 ABI machine
code; GNU objcopy and the PE linker produce a relocatable AMD64
Windows-console image at preferred base 0x140000000, with two actual
DLL import descriptors and DIR64 fixups covering executable operands and
an initialized writable pointer. Public symbols avoid ELF local-section
relocation ambiguity during object conversion. The loader validates all
fixups before mapping the three images, applies the bounded fixups
through kernel aliases, and binds both IATs. The host checks every
linked fixup, original fixed-base regression, malformed type/pointer
and import-page fixup refusal and allocation rollback. The C program
checks the relocated pointer, three-entry PEB, static/dynamic NTDLL
calls, PID, and exits with status 0x4e54. Compiler-generated test code
is not an external Windows application; real third-party dependencies,
general TLS/SEH, DLL lifecycle and Win32 API coverage are still needed.

The driver fixture additionally registers IRP_MJ_CLOSE and handles it
after a completed CREATE. Kernel-owned states enforce ordering:
idle, CREATE pending/completed/scrubbed, CLOSE pending/completed/scrubbed.
The CLOSE stack MajorFunction must be 2, and a second completion,
early CLOSE, premature delete and repeated dispatch are refused.
The trusted callback checks and updates its device extension across
both requests before unload; the harness requires five ordered kernel
calls and all pages scrubbed. The actual original driver assembly host
ABI test calls the separate CREATE and CLOSE callbacks. The kernel host
regression tests the wrong major function, early deletion and clean
request reuse. QEMU verification required. Still synthetic only; no
third-party driver execution, general file-object lifecycle, device I/O,
PnP, or DMA support.

Build 166 stopped before QEMU: the runner's GNU objcopy rejected an ELF
symbol-index relocation while converting the compiler-generated C object
to COFF. Link the original Microsoft-ABI ELF object directly with GNU
PE linker instead, avoiding the fragile intermediate conversion. The
resulting PE retains both import descriptors and all 11 linked DIR64
fixups, locally verified through the actual loader and malformed-image
tests. The full CI and QEMU gates remain unchanged.

## Relocatable DLLs and bounded ordinal lookup

Build 167 passed all 17 workflow jobs including QEMU. Next integration
batch generalizes the existing bounded DIR64 planner to each module's
actual base. The two-module profile can independently relocate either
DLL from its aligned preferred base, validating all tables before any
mapping. The RX/RW fixups remain disjoint from RO export/import tables;
application and DLL fixups are applied through owned kernel aliases
before the IAT is published. The original NTDLL bridge now links at
0x180000000 and its string routine actually dereferences a relocated
RX absolute operand and a writable initialized internal pointer.
Its export is explicitly limited to RtlInitUnicodeString at ordinal 7
using an original module definition file.

The bounded dual-module profile validates ordinal thunk encodings
against the explicit export ordinal base and the already verified
named-export table. Reserved bits, wrong ordinals or IAT/ILT mismatches
fail; repeated imports through aliases remain refused. Runtime
GetProcAddress accepts ordinals only for the validated dual-module
profile, using kernel-owned metadata and RX checks. The old single
module named-only profile remains unchanged. The C fixture's actual
NTDLL import is switched from its linked name to ordinal 7 by a
checked fixture-only post-link script; the assembly host regression
retains named imports. C execution must also look up the same export
by name and ordinal through GetProcAddress, call it, check PID and
exit normally. The QEMU gate requires the new marker and five ordered
kernel calls. Host tests check actual DLL fixups, both binding methods,
runtime aliases, wrong ordinal/reserved bits, wrong relocation target,
rollback and earlier ELF/PE/driver test paths.

This is bounded support for relocated reviewed DLLs and ordinal
resolution, not general Windows API-set forwarding, recursive DLL
dependency loading, DLL initialization or third-party application
execution. Full QEMU verification is required before claiming success.

## Bounded DLL process lifecycle

The reviewed relocatable NTDLL fixture now has an actual PE entry
point. It must point to initialized executable bytes, never a
header, data, export table or unmapped address. The isolated CPL3
transition invokes it using the Microsoft x64 three-argument ABI
before the C application runs, and after its verified ExitProcess.
A private nonzero static-load reserved argument, module base and GS
TEB context are checked by the fixture. Its string routine refuses
to initialize until attachment succeeds. Each callback must return
through an exact unmapped sentinel with the expected stack and
boolean result, with native and Win32 kernel calls disabled.
The ordinary driver callback ABI and existing smoke gates remain.
Host tests exercise malformed entry addresses and the original
assembly under the Microsoft ABI. QEMU must verify the real
privilege transitions and the separate attach/detach marker.

This does not yet implement recursive dependency initialization,
thread notifications, dynamic LoadLibrary/FreeLibrary, TLS callbacks,
or general third-party DLL or driver loading.

## Real inter-DLL dependency edge

The dual-module profile admits one checked KERNEL32.DLL -> NTDLL.DLL
dependency. Resolve the provider's import descriptor and readonly IAT
using its own image base before resolving the executable's imports.
NTDLL must remain an import leaf. Reject incorrect provider names,
bound imports, malformed terminators/thunks, inconsistent IAT geometry
and overlapping export/import metadata before allocating any pages.
Only after all module plans and relocations are valid are the EXE
and dependent DLL IATs populated through owned aliases.
The legacy standalone Kernel32 used by existing storage and process
fixtures is unchanged.

The dual Kernel32 build has a real linked NTDLL import.
GetCommandLineW uses that IAT to call RtlInitUnicodeString, and the
compiler-generated Windows EXE must obtain the existing UTF-16
command line through this path after process attach. The host ABI
test also invokes the dependency code before attach, during attachment,
and after detach; the loader host test verifies the actual PE IAT
target and malformed dependency rejection with zero allocations.
A separate QEMU success marker is required. This is one genuine
transitive edge, not a complete recursive loader, dependency graph,
API-set resolver, or external application compatibility claim.

## Buffered native driver control request

The reviewed native SYS fixture registers an independent
IRP_MJ_DEVICE_CONTROL callback (major 14) in addition to CREATE,
CLOSE and unload. The private I/O manager test prepares a synchronous
METHOD_BUFFERED request with one original control code, an exact
four-byte input/output length and a private SystemBuffer. It validates
the actual driver-written transformed four-byte result and information
count at IofCompleteRequest and again before clearing the full IRP
page. Bad lengths, control code, buffer address, major, information,
output and duplicate requests are refused. CLOSE cannot precede
successful DEVICE_CONTROL completion. Unload scrubs the device
and its extension after all three requests. The original SYS code
runs in the existing guarded CPL3 harness with six ordered NT bridge
calls. The host test executes its real MS x64 callback with negative
cases; the kernel host test checks independent state and malformed
completion, and QEMU requires a new success marker.

This is controlled in-memory I/O manager progress, not arbitrary
IOCTL handling, PnP, real kernel-mode drivers, DMA or hardware access.

## Validated PE forwarded exports

The dual Kernel32 DLL now has an actual export directory forwarder
string for RtlMoveMemory -> ntdll.RtlMoveMemory rather than a code
stub. The loader resolves the NTDLL leaf export table first and
allows only this reviewed forwarder edge, with the complete string
bounded to initialized RO export bytes, disjoint from export arrays.
It publishes the already validated NTDLL RX address, never the
string's address; named and ordinal IAT and GetProcAddress use the
same trusted resolution. Unknown destinations, malformed/cyclic
strings, direct-code substitution and non-RX targets refuse before
allocation. The original legacy 14-export Kernel32 remains unchanged.
The NTDLL export table now has two real exports (ordinals 7 and 8).

The actual compiler-linked C EXE imports Kernel32 RtlMoveMemory,
checks an overlapping backwards copy, compares dynamic name lookup
from both DLLs against its static IAT, and calls the resolved routine
for the forward copy. The fixed-base assembly probe imports the same
forwarder. Host tests also bind its actual ordinal, reject malformed
forwarders and execute the original overlap-safe routine under
Microsoft x64 ABI, including zero-length and identical-buffer cases.
QEMU must verify the seven ordered Win32 bridge calls and new marker.

This is a real bounded forwarder, not yet a general API-set or
recursive forwarder resolver, and does not establish third-party
Windows executable or driver compatibility.

## PE static TLS initialization and process callbacks

The reviewed relocatable dual-module C executable has a genuine
linked IMAGE_TLS_DIRECTORY64 with initialized template bytes, zero
fill, a writable index and an RO callback vector. Validate directory
geometry, preferred-base VAs, exact initialized template and index
mappings, maximum 256 bytes, a terminated single RX callback, and
disjoint import/relocation metadata before allocation. Require all
five actual DIR64 metadata fixups, including the exclusive template
end; allow only those exact RO targets, keeping other RO import
metadata protected. Non-dual profiles remain TLS-denied.

The private TEB now exposes ThreadLocalStoragePointer at GS:0x58,
with slot zero pointing to a separate RW/NX block inside the same
private page. The initialized template is copied after relocation,
the requested tail remains zero, and the actual PE index is set to
zero. The CPL3 loader calls the one application TLS process-attach
callback after NTDLL attach, with the Microsoft x64 callback ABI
and reserved argument zero; it must establish the expected state
before the C entry runs. The C fixture actually reads the GS vector
and index and updates the TLS block. After verified ExitProcess,
the TLS detach callback must see that update and set the expected
termination state before NTDLL detach. Both callbacks use the exact
return sentinel and have no kernel service access.

Host tests exercise the original callback machine code under the
Microsoft ABI and reject malformed directory size/template/index/
callback/zero-fill, non-RX callback and missing required relocations
before allocation. The fixed-base no-TLS assembly PE is preserved.
QEMU must verify the new TLS lifecycle marker as well as existing
Windows and driver gates. This supports only the initial thread and
one reviewed EXE TLS block/callback, not dynamic TLS APIs, multiple
DLL TLS slots, thread notifications, CRT initialization in general
or arbitrary Windows applications.

## Dynamic TLS bridge and real TEB slots

The dual compatibility image reserves two TEB pages and a separate
third PEB page, leaving the original one-page TEB/PEB layout for
legacy fixtures unchanged. The actual x64 TEB TLS slots at offset
0x1480 are private RW/NX storage, separate from the static TLS
vector at GS:0x58. Kernel-owned allocation state tracks 64 slots
independently for each image. The four original Kernel32 exports
TlsAlloc, TlsFree, TlsGetValue and TlsSetValue use the reviewed
Microsoft x64 bridge. Values are opaque 64-bit user data, never
dereferenced by the kernel. Allocation/reuse initializes to zero,
free clears the slot, invalid indices fail with ERROR_INVALID_PARAMETER,
exhaustion returns TLS_OUT_OF_INDEXES, and successful TlsGetValue
clears LastError even when the value is NULL.

The linked C PE exercises eight ordered TLS calls, checks direct
GS:0x1480 visibility and stale-index rejection, preserves the static
TLS callback lifecycle, and must free its allocation before exit.
Host tests allocate all 64 slots, test exhaustion, invalid/repeated
free, stale reads, direct slot updates, zero-on-reuse and two-image
isolation; earlier single-module paths keep the original export
count. The bounded import table capacity grows to 24, still with
checked ordinal/name bitmap and strict metadata validation.
QEMU must verify the new marker and 15 ordered Win32 calls.
This covers only the initial thread's 64 ordinary dynamic TLS slots,
not expansion slots, Windows thread creation, FLS or a general CRT.

## Initial Win32 process heap for compiler runtimes

The reviewed dual executable now has GetProcessHeap, HeapAlloc,
HeapFree, HeapReAlloc and HeapSize through genuine linked Kernel32
exports. The PEB ProcessHeap field holds an opaque private handle;
the kernel validates the fixed per-image handle independently of
writable PEB data. Up to 64 kernel-owned heap records track exact
allocation bases and requested lengths, separate from VirtualAlloc
ownership. Backing is private RW/NX page-granular memory, with no
user-writable allocation headers. Allocation supports zero length
and HEAP_ZERO_MEMORY; reallocation within committed pages preserves
the address, zeroes newly exposed bytes when requested, and growing
beyond capacity moves/copies only the old requested bytes. In-place
only growth cannot silently move. OOM leaves the original run
untouched; allocator release failures quarantine the image. Free
revokes/scrubs the run; VirtualFree refuses process heap records,
and HeapFree refuses virtual allocations/interior and stale pointers.
Unknown flags and invalid handles fail without allocating.

The C PE exercises eight ordered process-heap calls, checks actual
user-memory contents, moving and same-address reallocation, invalid
free and stale size, and exits with no live heap records. The
existing kernel invalidation hook is enabled during this transition.
Host regressions check cross-page copying, zero-on-grow, OOM rollback,
64-record exhaustion, zero-size allocation, invalid pointers, separate
virtual allocations and physical backing isolation between two images.
The 24-export dual Kernel32 is still within the bounded import parser;
legacy Kernel32 remains unchanged. QEMU must verify a new marker and
23 total ordered Win32 bridge calls.

This is an initial process heap, not a complete Windows heap engine:
no custom heaps, small-block suballocation, concurrent locking or full
CRT/third-party application support.

## Cooperative Win32 worker thread checkpoint

The dual-module compatibility profile adds actual CreateThread,
WaitForSingleObject, GetExitCodeThread and ExitThread exports with an
internal NinjaThreadStart trampoline. A single worker uses its own
reserved stack, TEB, static TLS template and 64 dynamic TLS slots, with
the same process address space, PEB and allocation bitmap. Creation
checks the real Microsoft x64 stack arguments and executable start
address. The initial thread can poll (zero timeout), wait indefinitely,
retrieve the worker's exit status, then close its handle and scrub the
worker storage. Context switches preserve registers, GS and legacy FPU
state. The compiler-generated PE fixture requires a worker to execute
and return a known exit code and checks that the parent's TLS is intact.

This is not a general Windows scheduler: only one cooperative worker,
default stack, no security attributes, no creation flags, no finite
nonzero timeout, no thread attach/detach notifications or preemption,
and no general waitable-object implementation. Other worker API paths
are not verified. Full process termination with live threads is not
implemented. Host tests and the BIOS/UEFI ring-3 gate are separate.

## NT driver tagged nonpaged pool checkpoint

The controlled native PE driver fixture now imports ExAllocatePool2 and
ExFreePoolWithTag from Ninja's original narrow ntoskrnl bridge. The
allocation contract admits only POOL_FLAG_NON_PAGED (zeroed, nonexecutable),
a nonzero 32-bit tag and 1–512 bytes. Eight aligned private slots are
backed by one reserved RW/NX page; kernel-owned tags track live allocations.
Allocation and free scrub entire slots. Exhaustion, zero sizes, unknown
flags, wrong tags, interior pointers, stale frees and out-of-range
addresses cannot modify a live slot. Each driver image has isolated
backing. No physical addresses or host kernel pool objects are exposed.

The actual DriverEntry allocates a 64-byte region, checks zeroing, writes
end markers, retains it across CREATE, IOCTL and CLOSE dispatch, and frees
it before IoDeleteDevice in unload. The QEMU gate requires the full
eight-request sequence, successful callbacks and an empty, scrubbed pool.
Host tests cover exhaustion, reuse, wrong-tag/interior/double-free,
isolation, and real fixture instructions under Microsoft x64 ABI.

This is a bounded CPL3 test contract, not support for arbitrary kernel
drivers. No executable pool, general-purpose allocator, IRQL, paged pool,
PnP/power, DMA or hardware access is provided by this change.

## NT named device and symbolic-link lifecycle

The controlled NT driver profile now accepts a counted x64 UNICODE_STRING
device name in IoCreateDevice, together with the actual IoCreateSymbolicLink
and IoDeleteSymbolicLink exports. Each image has one kernel-owned device
name and one DOS-device alias. The bridge validates the descriptor and
bounded UTF-16 buffer before copying a canonical case-insensitive ASCII
key. It accepts a single leaf under the Device or DosDevices prefix,
rejects invalid lengths, pointers, non-ASCII characters and nested paths,
and supports only a target matching the actual live device. Duplicate
aliases are rejected; deletion requires the matching link; device deletion
is refused while the alias remains live. No global namespace is exposed.

DriverEntry creates the named device, allocates the previously tested
pool block, and creates its DOS alias. The existing CREATE, buffered
IOCTL and CLOSE lifecycle remains unchanged; unload deletes the alias
before freeing the pool block and deleting the device. The QEMU gate
requires all ten bridge requests and empty device/link/pool metadata.
Host tests exercise invalid descriptors, case folding, wrong targets,
duplicate and stale names, mutation of caller buffers and teardown order.

This is a per-image test namespace, not the Windows Object Manager or
an externally addressable Win32 device path. It does not provide
arbitrary driver access, PnP, or I/O from third-party Windows programs.

## Win32 anonymous event objects and cooperative waits

The dual Kernel32 adds CreateEventW, SetEvent and ResetEvent (32 exports).
WaitForSingleObject and CloseHandle distinguish tagged event handles
from the existing thread and file handles. Eight process-local event
records use monotonically increasing IDs; manual-reset events remain
signaled until ResetEvent and auto-reset events consume one successful
wait. Zero-time polls and an indefinite parent wait with a runnable
worker are supported. A worker calling SetEvent wakes that parent,
saves its own syscall return frame, and yields cooperatively. The
parent can then join the worker to resume and finish it. Waits without
a runnable signaler fail with ERROR_POSSIBLE_DEADLOCK rather than
hanging the controlled boot fixture. Invalid/stale handles, capacity,
unsupported names/security attributes and nonzero finite timeouts
are refused without changing event state.

The actual compiler-generated PE test waits on an auto-reset event,
has its worker signal it, verifies the auto-reset consumption, joins
and closes the worker, then tests manual-reset persistence/reset.
It requires 50 ordered bridge requests and four scheduler switches,
unchanged TLS and heap tests, and closed handles. Host tests cover
worker-to-parent wake, resumed return value, exhaustion, stale handles,
manual reset, timeout refusal and worker exit without signaling.
This is not a preemptive Windows dispatcher: no named/global events,
multiple waiters, timed waits, arbitrary thread waits or WaitForMultipleObjects.

## Win32 resident module references and filename queries

The dual profile adds GetModuleHandleA, LoadLibraryA/W, FreeLibrary and
GetModuleFileNameA/W (38 exports). These calls operate only on the
already loaded and validated Kernel32 and NTDLL, with the main executable
also available for module-handle and filename queries. Name matching is
case-insensitive for the registered basename or exact registered full
path. LoadLibrary increments a per-image kernel-owned reference count;
FreeLibrary decrements only acquired references. The initial dependency
mappings stay pinned. Unknown DLLs, wrong full paths, bad pointers,
reference exhaustion and unmatched frees fail. File-name queries copy
the original kernel-owned launch/module path, not the writable PEB,
respect buffer capacity, terminate truncated output and set
ERROR_INSUFFICIENT_BUFFER on truncation. New module calls use the
current thread's TEB for error reporting.

The PE loader's bounded import/export table capacity is increased from
32 to 48, using 64-bit duplicate masks to validate all export indices.
The actual C PE fixture acquires both DLLs, queries names in ANSI and
Unicode, tests truncation, balances references, and rejects unknown
libraries. The ring-3 gate requires 60 ordered bridge requests,
four cooperative context switches, and zero extra module references.
Host tests cover malformed strings, wrong paths, bad output pointers,
bounds, duplicate references and unchanged export resolution.

This is not arbitrary dynamic DLL loading, DLL search-path processing,
unloading pinned modules, Unicode filename support beyond the bounded
ASCII fixture metadata, or the full Windows loader.
