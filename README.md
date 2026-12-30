## BCM57785 B0 build 55: register order and DMA isolation

Build 54 reported READ DMA 0x4800 = 0x1003 while host control and register
selector remained 0xf1000000 and 0x50. In the source this failure follows a
successful raw ownership gate: the alternate 16-bit half-word reading is
the likely source of the refusal (raw 0x10030000 inferred, not measured).
TG3 defines low bits 0/1 as DMA reset/enable and high bits 0x10000000
and 0x00030000 as IPv6 LSO and FIFO burst configuration.

Only that exact B0 alternate ambiguity may enter an access-only phase:
check both interpretations of all other ownership registers, isolate PCI
BME and mask INTx with a checked 16-bit command transaction, verify no
pending PCIe transactions and repeat the snapshots. Establish host
register word order using the existing guarded 0x68 operation. Require
a strict fresh canonical snapshot before clearing the selector or reading
firmware SRAM. A real active/reset DMA engine still refuses; never write
RDMA/WDMA registers or make those MMIO pages writable. Firmware signature,
configuration, APE/management and copper PHY guards remain mandatory.
No global reset, EEPROM, DMA start, packet transmission or restoration of
bus mastering. BCMLINK prints raw, hypothetical and canonical RDMA
values plus PCI command before/after to discriminate the two cases.

Sources for register facts and stop ordering: Linux TG3 (tg3.h,
tg3_stop_block, tg3_abort_hw, host register word-swap initialization)
and OpenBSD/FreeBSD BGE (if_bgereg.h, bge_stop). Their full drivers stop
owned engines in a defined order and poll readback; this link-only path
does not own their rings and does not force an engine stop. Independently
written implementation, no imported driver or firmware code. Host tests
model the reported value and inferred raw form, reject true reset/enable,
other active DMA, management, bad selectors and firmware metadata.
Physical hardware confirmation remains necessary.

---

## BCM57785 physical ownership checkpoint

Build #48 advanced past BAR validation but reported an ownership/DMA
refusal; its single generic status cannot establish the failing register.
The source had two unnecessary assumptions: bootcode PHY type must be
explicitly copper (the defined zero value only means unspecified), and
bootcode metadata is available exclusively through the direct SRAM aperture.
The new snapshot gate distinguishes each PCI, management, window, MAC,
RX/TX, coalescing, DMA and command isolation condition. BCMLINK prints
the reason, register and observed value without requiring BCMINFO again.
The original verified BAR, PCI D0, exact ASIC, MMIO and host DMA guards
remain in force. Active DMA, MAC delivery/management engines, pending PCIe
transactions and enabled MSI/MSI-X are still refused; no global reset.
When the direct bootcode aperture is unreadable, a guarded host selector
read of only SRAM words 0xb54/0xb58 is allowed with the memory arbiter
already enabled. The selector must start and finish at zero; the SRAM
data register is never written. Unknown/invalid signature, ASF/APE,
fiber or reserved media type still fails; unspecified media requires the
existing exact actual copper PHY ID before any PHY write. After confirmed
PCI BME-off and INTx masked, only non-DMA MAC RX/TX enable and wake
filters may be cleared with bounded readback. No DMA or MAC enable.
Reference for hardware register facts: Linux v6.12 tg3_read_mem,
tg3_get_eeprom_hw_cfg, tg3_abort_hw and tg3.h. No Linux driver or
firmware source copied. Model tests cover every engine/management gate
and selector restoration including error paths. Further physical
testing is required; the generic build #48 message cannot prove which
guard actually failed. Use BCMLINK once on the new build.

---

## BCM57785 B0 physical BAR correction

Physical build #47 on the Acer Aspire 5750 reported ASIC 0x57785100,
PCI command/status 0x00100006, BAR0/BAR1 0xc430000c/0x00000000
and BAR2/BAR3 0xc440000c/0x00000000. The old decoder rejected bit 3
(prefetchable) even though the memory resource is a valid 64-bit BAR.
Decode both address DWORDs without truncation, accepting prefetchable
and non-prefetchable 32-bit/64-bit memory BARs only. The whole 64 KiB
aperture must still be aligned and fit within the existing
0x80000000–0xffffffff MMIO range. Keep the UC mapping, RAM exclusion,
ASIC/D0/PCI identity, DMA isolation, and write allowlist safeguards.
BAR2 is recorded for diagnostics; no new mapping is added for it.
`BCMLINK` now distinguishes BAR, PCI power, ASIC and VM mapping refusals
without requiring another `BCMINFO` command. The QEMU shell fixture
verifies the expanded HELP list and that BCMLINK safely refuses an
absent device. On the actual Acer, boot the new ISO and run BCMLINK
once. Physical PHY/link or DHCP success is not yet verified.

---

## BCM57785 physical link-only checkpoint

The Acer v0.23-dev desktop boots, but a known-working cable/router has no
link light. The prior Broadcom path was passive only. The explicit
`BCMLINK` console command now attempts a one-shot PHY bring-up without
starting any MAC, transmit, receive, or DMA engine. It does not run at boot.
It checks exact PCI identity/ASIC, D0 and BAR, endpoint capabilities and
pending transactions, idle engines, and the bootcode's copper/no-management
configuration in SRAM. It disables PCI bus mastering and masks INTx with a
16-bit command write and checks the result. Only the MDIO MMIO page is
writable; the other mapped pages remain read-only. It selects the CPMU
management clock, verifies the copper PHY identifier, performs bounded PHY
reset, clears the PHY power shadow, advertises supported 10/100 and full
duplex gigabit modes, restarts autonegotiation and polls the resolved link.
Failure reports its stage; do not repeat a write attempt until reboot.
No EEPROM access, global chip reset, disk write, DMA, DHCP or Wi-Fi change.
This assumes firmware left the chip in a usable D0, quiescent state; if it
did not, the command deliberately refuses rather than bypassing ownership.
A resolved PHY link is not yet working Ethernet packet transport.

Reference for register facts and sequence: Linux v6.12
[drivers/net/ethernet/broadcom/tg3.c](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/broadcom/tg3.c)
and [tg3.h](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/broadcom/tg3.h):
CPMU MDIO clock, PHY identity, copper power, BMCR reset, advertisement and
link restart. Linux tg3 is GPL-2.0; the new code is an independently
written Clause 22 sequence using the existing Ninja callbacks, not a
copy of Linux driver implementation or firmware. Existing OpenBSD
notices remain intact. Host fixture checks reset, negotiation, unknown
PHY refusal, reset timeout and cable-down outcomes; actual Acer hardware
must still be tested.

---

# Physical USB checkpoint — v0.23 development

The Acer Aspire 5750 build #35 reported `HUBS UNSUPPORTED`. Explicit
`USBSCAN` (or U in Storage) now attempts one tier of a configured
high-speed USB 2.0 hub, with at most 16 downstream ports, serialized
port power, debounce/reset, unique device addresses and checked port
status. Only high-speed direct-access SCSI BOT storage with 512-byte
sectors is accepted. Unsupported children are disabled before addressing
the next port. Read operations recheck the selected hub port and stop
on disconnect or status change; existing read-only FAT32/NTFS browsing
is reused. This does not implement split transactions, low/full-speed
children, nested hubs, xHCI, hotplug monitoring, USB HID or media writes.
The existing direct-EHCI path remains intact. Shared DMA buffers are not
modified after failed stop/quarantine. Reference: USB 2.0 specification
chapter 11 (hub descriptors, class requests and status/change fields).
Host-side simulated high-speed hub tests exercise descriptor bounds,
port power, reset, speed gating, unique addresses, child selection,
malformed status, disconnect, overcurrent, reset timeout, disable failure
and fatal probe. These tests do not emulate EHCI hardware or establish
Acer compatibility. Existing QEMU direct-device tests remain required;
physical hub support needs a fresh test ISO and the Acer's USBSCAN result.
No reformat or install is needed to test this read-only feature.

---

# Networking checkpoint — v0.23 development

### Native virtual NIC diagnostic

`NETDHCP` now explicitly starts a legacy RTL8139 adapter **only under
QEMU TCG**, using the existing lwIP Ethernet callback API. The original
polled transport uses fixed, kernel-reserved low DMA buffers, bounded
reset and transmit completion, four transmit slots, receive-ring
bounds, FCS removal, minimum transmit padding, masked IRQs and PCI
bus-master shutdown. Failed shutdown quarantines the buffers until
reboot. The diagnostic detaches after lease acquisition or failure;
it does not provide a persistent connection or enable hardware on
the physical Acer. It does not write to disk.

Register semantics were checked against the Realtek RTL8139(A/B)
programming guide and the RTL8139 driver in the supplied ReactOS and
LiberNT source archives. No GPL driver implementation was copied;
the unchanged BSD lwIP import retains its original notices. Unit tests
exercise DMA ring wrap, incomplete and invalid packets, transmit
padding and descriptor cycling, reset/TX timeout and stop failure.
Build #34 failed virtual DHCP because QEMU's RTL8139 C+ command write
handler latches C+ mode even for zero; the transmit status handler then
routes legacy TSD writes to the tally-counter path. The driver now relies
on reset to clear C+ mode and rejects active C+ engines without writing the
register. This is verified against QEMU v10.2.1 (the CI version) and the
user-supplied v11.2.0 source, both hw/net/rtl8139.c. A register-fixture
regression models that latch. The isolated QEMU smoke test also captures
synthetic Ethernet traffic as virtual-ethernet.pcap, retained on failure;
the actual QEMU DHCP acceptance tests remain mandatory.
The BIOS 1 GiB QEMU smoke test explicitly supplies an RTL8139 with
a restricted SLIRP backend, obtains an actual DHCP lease twice,
checks that no gateway is advertised, and verifies bounded failure
and DMA shutdown with the virtual link disconnected.

### LiberNT source audit (user-supplied archive)

Archive: `LiberNT-master.zip`, SHA-256
`5e832460fc1f22d1a9d59fa4e2ca3811d092d4bd098c8a312c315cfdde414704`.
Its top-level COPYING is GPLv3; individual imported files retain
their own licenses. The RTL8139 register header has identical bytes
to the supplied ReactOS 0.4.16 header (SHA-256
`9c82fa134b583077c4a5ee483d39f0dff500c7ae3cbf8afd0f591bbc8d91dba1`).
Additional candidates include `drivers/network/dd/e1000e` (Intel),
`drivers/network/dd/rt2800usb` (Ralink USB), and
`drivers/network/netadaptercx` (MIT license, Microsoft copyright).
The latter is a possible future Windows network-driver compatibility
reference; it needs the NT/WDF/NDIS dependencies before use. A scan
of the archive's networking INF/source/header files found no exact
BCM57785 (14e4:16b5) or AR9287 (168c:002e) device match.
Do not substitute a model or enable a mismatched driver. The uploaded
archive has not been wholesale imported into Ninja-OS.

**Direct source reuse:** the original lwIP 2.2.0 IPv4 core and required
headers from the supplied ReactOS-0.4.16-src.zip, directory
`drivers/network/tcpip/lwip`, are included in `third_party/lwip` without
modification. The original COPYING and all extracted copyright/license
notices are retained, with notices also placed on the rescue ISO and
installed boot partition. SOURCE-SHA256 records the original file bytes.
The independently written kernel remains the operating-system kernel;
this imports a network protocol library, not the ReactOS kernel.

The new freestanding, polling-only binding builds TCP, UDP, IPv4, ARP,
ICMP, DHCP and DNS. `NETTEST` exercises real protocol code against an
isolated in-memory Ethernet interface: ARP request/reply, ICMP echo/reply,
corrupt checksum refusal, UDP delivery and a DHCP DISCOVER frame.
The host test repeats the full sequence; a BIOS QEMU boot test checks the
kernel command. The native driver boundary in `src/network.h` now exposes
bounded frame send/receive callbacks and an explicitly started polling
DHCP session. Host-side tests exercise the full DHCP DISCOVER/OFFER/
REQUEST/ACK sequence, address-conflict ARP probes, lease parameters and
DNS configuration restoration, timeout (including clock wrap), malformed
frames, RX budgets and driver failures. The server is simulated in memory:
TCP connections, DNS queries, physical hardware transport and Internet
access are not yet verified. No networking is started automatically.

`NETDEVICES` lists detected PCI network controller vendor/device IDs
without configuring or sending traffic to them. On the Acer this identifies
the actual Ethernet and Wi-Fi chipsets to target next.

ReactOS WLAN API implementation is not a ready-to-use radio driver:
`base/services/wlansvc/rpcserver.c` returns ERROR_CALL_NOT_IMPLEMENTED for
_RpcConnect and _RpcDisconnect; the scan request is commented out. Its
NDIS drivers and WLAN RPC service require NT/NDIS facilities missing from
this kernel. The supplied ReactOS 0.4.16 and master archives contain
NDIS drivers for DC21x4, E1000, NE2000, NetKVM (VirtIO), NVNet, PCNet
and RTL8139, but not a matching BCM57785 (14e4:16b5) or AR9287
(168c:002e) driver, the two PCI IDs reported on the Acer Aspire 5750.
The BSD-licensed VirtIO ring and legacy PCI sources are candidates for a
native QEMU test transport; the Windows-specific dependencies must be
adapted, not bypassed. Chipset-specific ports remain necessary for
physical Ethernet and authenticated Wi-Fi. No additional third-party
driver source has been imported in this change. This checkpoint
does not claim Windows driver compatibility or working Wi-Fi.

---

## v0.23-dev — integrated development checkpoint 6

Appearance now supports 100%, 125% and 150% desktop UI scaling relative
to the normal logical canvas (keys 7–9 or the on-screen controls).
Scaling reflows existing windows, keeps notes, apps, selection and
minimized/maximized state, and preserves the pointer's relative position.
Scales that would leave fewer than 640×400 logical pixels are unavailable.
System Overview shows the current logical canvas and scale alongside the
unchanged firmware framebuffer dimensions. No display mode switching,
GPU acceleration, driver installation or persistent settings are implied.
Host tests cover supported/refused scales, reflow and cursor invalidation;
BIOS/UEFI desktop smoke tests check rendered framebuffer screenshots
before/after scaling. No disk I/O or networking changes.

## v0.23-dev — integrated development checkpoint 5

New, explicitly confirmed NTFS quick formats at both supported geometries
(small test image and Acer test SSD) now provision the independent empty
NINJAAPP.BIN catalog and NINJALOG.BIN crash report. Both are independently
validated when building the recipes and reopened by the kernel after
formatting before success is reported. Native file creation protects both
reserved streams, refuses malformed reserved catalog names and still accepts
older prepared volumes without a catalog. Package save/reload QEMU tests
now use the actual format template, not a separately injected catalog.

No existing physical volume is reformatted or automatically migrated.
Volumes created by an older format require separate non-destructive
provisioning of NINJAAPP.BIN before persistent application storage is
available. Only explicitly confirmed writes are supported.

## v0.23-dev — integrated development checkpoint 4

The graphical App Manager (F7) now has Disk Store (P). Select the SATA
disk and primary partition (1–4). Load (L) explicitly replaces the session
catalog; no disk writes occur. Save Preview (S) displays the selected disk
and partition and requires Y or the Confirm Save button within 120 seconds.
N, Escape, unrelated keys or clicks outside confirmation cancel it. The
same identity, NTFS, payload, previous-generation and write verification
checks as the console apply. No formatting, automatic loading, or general
NTFS writes were added. Only the preallocated NINJAAPP.BIN on a prepared
inactive MBR NTFS data volume is writable through this feature; previously
formatted physical volumes lacking that file remain unsupported.

Host tests cover both input paths and modal routing at 640×400 and larger.
The existing two-boot QEMU test now exercises graphical save/cancellation,
graphical reload, and console save while comparing all other disk bytes.

## v0.23-dev — integrated development checkpoint 3

Native package catalogs can be explicitly saved and loaded through the
console on a prepared Ninja-OS NTFS data partition. APPSAVE DISK PART
previews the exact target; APPCONFIRM requires the displayed single-use
token within 120 seconds. APPLOAD DISK PART replaces the in-memory catalog
with the latest valid saved generation, including app slots and counter
state. Only the reserved NINJAAPP.BIN file is written; NINJALOG.BIN, NTFS
metadata and boot sectors are not modified. A two-slot CRC protocol retains
the previous valid slot during writes. No automatic writes or EXE support.

The virtual-disk builder provisions the independent catalog file. Older
physical volumes and the existing format templates do not include it;
APPSAVE refuses missing, ambiguous or invalid stores rather than formatting
or overwriting files. This is a development feature for disposable backed-up
test volumes, not general-purpose NTFS metadata writing. The app catalog
is still explicitly saved/loaded via console, not automatically on boot.
A dedicated QEMU test checks reboot persistence, cancellation, independent
NTFS tools and all sectors outside the catalog file. No ReactOS
implementation imported in this checkpoint.

## v0.23-dev — integrated development checkpoint 2

Storage now supports keyboard and mouse scrolling through all bytes in its
bounded 1024-byte file preview, including wrapped lines; maximizing and
restoring the window clamps the scroll position. The graphical App Manager
can import a complete, validated .NAP native data package directly from
NTFS SATA or FAT32 USB storage. Open the file in Storage (F8), then choose
Import to RAM (I). Import accepts at most 512 bytes, refuses non-.NAP,
truncated, invalid, duplicate or full-catalog packages and opens App
Manager with the registered entry selected. Import and preview are
read-only on disk. The catalog is still RAM-only and does not execute EXE
files. No physical-install guards changed.

Regression coverage adds host checks for preview scroll limits, resize,
mouse import and invalid packages, plus BIOS QEMU tests for actual SATA
and USB package import, launch and source-disk SHA256 preservation.
This is not the final v0.23 release. The work remains on the independent
kernel and no ReactOS implementation was imported for this checkpoint.

## v0.23-dev — integrated development checkpoint 1 (not the final release)

This branch retains the verified v0.17 boot baseline and its milestone-17
boot marker. The final v0.23 milestone will be declared only after the
combined feature set and regression tests pass.

- F11 or the rightmost taskbar button hides visible windows; repeat to
  restore those windows without restoring previously minimized windows.
  Selecting another application discards the pending restore set.
- Clicking the RTC clock opens System Overview. System reports the
  firmware-provided framebuffer dimensions; no mode switching is exposed.
- System > Devices (D, O to return) displays the real bounded PCI snapshot
  from boot, including PCI address, vendor/device ID and class/interface.
  Up/Down scrolls. This is detection, not proof of a working driver: there
  is no device enable/disable action or Wi-Fi connection feature yet.
- No changes to file writes, USB ownership, or physical installation guards.

Host tests exercise these interactions; BIOS/UEFI guest tests check the
real PCI inventory, show/restore desktop and prior regression scenarios.
Artifacts carry the -dev suffix and are for internal testing. Further
work remains on full storage navigation, application installation,
display configuration and networking, including Wi-Fi.

## v0.17 — independent classic desktop shell

The desktop now has a full-area Ninja-OS wallpaper, colorful desktop icons,
a parchment/graphite taskbar, a crimson Start launcher, and light window
surfaces. Each native application has working minimize, maximize/restore
and close buttons. Click an open task button to minimize or restore its
window; minimizing preserves application state. F9 minimizes the focused
window and F10 toggles maximize/restore. Tab cycles through open applications.
The Start menu also provides a working Console command (F4). The existing
clock, pointer-speed settings, Notes, App Manager and storage browser remain.

Architecture reference: reviewed the user's ReactOS 0.4.16 source,
particularly base/shell/explorer/desktop.cpp, traywnd.cpp, taskswnd.cpp,
startmnu.cpp and trayclock.cpp and base/applications/rapps/appview.cpp
and gui.cpp. These demonstrate separate desktop, task-switching, menu,
clock and application-list responsibilities. ReactOS Explorer depends on
Win32 and COM interfaces (for example IShellDesktopTray, window messages,
ShellExecute and ShowWindowAsync). No ReactOS implementation or resources
were imported. Ninja-OS implements these shell behaviors in its own
framebuffer renderer, input loop and app catalog. This is not a Win32
compatibility layer or a ReactOS kernel. Existing disk and USB transports,
write guards and installer logic remain unchanged. Native package support
is still RAM-only; USB and filesystem limitations from v0.16 still apply.

Host tests cover focus, stacking, titlebar controls, taskbar state, note
preservation, storage scrolling after restore, framebuffer clipping and
pixel-exact cursor updates. QEMU BIOS and UEFI tests exercise native
minimize/maximize/restore and preserve the storage, installer and other
regression checks from v0.16.

## v0.16 — Storage browser and experimental USB 2.0 storage

Open Storage (F8 or the desktop launcher). The read-only browser enumerates
supported AHCI SATA drives; select a drive, then an NTFS or FAT32 volume,
then a folder/file. Use Up/Down and Enter or click a row. B goes back.
A text preview displays at most 1024 bytes (only the first screenful is
visible); no general file editing, copying, deletion or format action is
exposed by the GUI. The existing explicitly confirmed shell format and
file-creation paths remain separate.

U in Storage explicitly scans EHCI controllers, obtains firmware ownership,
resets the controller and enumerates a directly attached high-speed USB
mass-storage device (SCSI transparent BOT, LUN 0, 512-byte sectors).
Use a spare USB 2.0 stick and the laptop PS/2 keyboard; the scan can
disconnect devices on the EHCI controller. The boot medium is no longer
needed by the RAM-loaded kernel, but do not disconnect it during boot.
No USB media writes. No hubs, companion controller, xHCI, UAS, USB HID or
hotplug monitoring in this first transport. MBR/GPT primary volumes or
unpartitioned FAT32/NTFS media are supported by the reader; FAT32 lists
short 8.3 names, and NTFS uses the existing bounded reader. exFAT is not
yet supported. The FAT32 reader refuses malformed geometry, bounded
directory limits and bad cluster chains; it does not repair filesystems.
USBSCAN and USBREAD0 are shell diagnostics. If a DMA schedule cannot be
stopped, the permanently reserved DMA buffers are quarantined until reboot.

The EHCI transport follows Intel's public EHCI 1.0 specification and
USB-IF MSC Bulk-Only Transport. All SCSI commands are read/identify
operations; no SCSI write command is implemented. QEMU BIOS desktop tests
attach real NTFS SATA and FAT32 USB fixtures and compare file-preview
checksums plus whole-disk checksums before and after. USB hardware on the
Acer may use internal hubs or a different controller; test results in
QEMU do not establish physical compatibility.

## v0.15 — taskbar, RTC clock and experimental App Manager

This independent kernel retains the existing Ninja-OS desktop and adds an
original Start launcher (click Start or F6), task buttons to focus open
windows, a 24-hour clock read from the PC's RTC, and App Manager (F7).
The clock follows firmware time; no timezone or network synchronization.
An invalid or unavailable RTC is displayed as --:--.

App Manager can install a built-in counter demo, launch it, increment its
value, and remove it. The package catalog persists across desktop sessions
until reboot. There are four RAM-only slots, no native executable loading,
no arbitrary script execution, and no persistent application installation.
To import a complete data-only package from a supported NTFS volume, save
an ASCII text file with LF line endings (including final newline), e.g.:
```
NINJAAPP1
CARD
Welcome
Hello from Ninja-OS.
```
Use `APPADD 0 2 WELCOME.NAP` at the shell if that file is on disk 0,
partition 2, then `DESKTOP` and F7. Verify the actual disk and partition.
The other supported package type is COUNTER. Package size is at most 512
bytes; title up to 24 characters, body up to 240. Invalid, oversized and
duplicate packages are refused. Import is read-only. App Manager uses
I to install the demo, 1–4 to open, B to return, and R to remove the last
selected package (session only). Click controls are also provided.

Host tests exercise RTC decoding, invalid packages, launcher, task
switching and app actions. QEMU tests exercise RTC, GUI and real NTFS
package import. This milestone adds precise read/write LBA and AHCI
failure logging to the guarded installer; it does not resolve the
previous BIOS deploy simulation failure or relax any write boundaries.
Keep physical deployment disabled until simulated deployment succeeds.

## v0.14.1 — native graphical desktop (experimental)

Choose **Ninja-OS - graphical desktop** in the ISO menu, or type
`DESKTOP` at the normal Ninja shell. The installed-disk boot menu also
offers a graphical session. The diagnostic shell remains the default
while this first GUI is validated. No disk writes are available in the
desktop itself.

The graphical session uses a bounded RGB backbuffer, the original
Ninja-OS logo wallpaper, a left app launcher, overlapping movable
windows, a live system-information panel, an editable RAM-only notes
window, and three selectable wallpaper color schemes. F1–F3 open the
built-ins, arrows move the active window, F5 closes it, and F4/Escape
returns to the shell. PS/2 mouse support is initialized only during the
GUI, with keyboard operation retained if no mouse is available.
v0.14.1 restores and repaints only the old and new cursor rectangles
during pointer-only movement, caches the wallpaper for window redraws, and
uses cached scaling coordinates and aligned 32-bit framebuffer stores.
Appearance (F3) offers pointer speeds 1x, 2x (default), and 3x, selectable
with keys 4/5/6 or the corresponding buttons. Settings are session-local.
Notes are discarded on session exit. USB input, GPU acceleration,
general app processes and Windows application APIs are not implemented.
Guest tests capture real QEMU framebuffers and exercise mouse/keyboard input;
host tests check renderer bounds and window state. The existing storage
and installation regressions are unchanged except for version markers.

## v0.13 — guarded installation (experimental)
The independent kernel now has an explicit deployment path for the exact
two-primary-MBR-partition layout tested on the Acer: p1 starts at 2048 and
is 204800 sectors (100 MiB); NTFS p2 begins at 206848. Other layouts are
refused. The ISO embeds a validated boot-area recipe made from the standalone
GRUB BIOS/UEFI virtual disk. It never contains a recipe for replacing p2.

`INSTALL <disk> 1` previews only. A fresh matching `DEPLOY <disk> 1 <token>`
within 120 seconds is required to write. Do not deploy unless both partitions
are backed up and the entire first partition and previous bootloader may be
lost. The installer bounds all writes to sectors 0–206847, flushes and reads
back the boot area, and publishes the MBR last while retaining the disk
signature and p2 table entry. Interruption can leave the boot area unusable.
No transactional rollback is promised. Installed boot media has no deployment
recipe. Secure Boot, GPT, arbitrary partitions and general installation are
not yet supported. Only a disposable virtual disk should be used until the
new CI deployment tests pass; the Acer must be validated separately.

# Ninja-OS — independent kernel v0.11

This is the new independent AMD64 kernel ninth milestone, separate from the former
ReactOS-based prototype. No ReactOS, Windows, or Linux kernel implementation is
included; the later v0.23 networking checkpoint imports third-party lwIP from
the ReactOS source distribution. The code is freestanding C and assembly with a small Multiboot2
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
- AHCI SATA DMA IDENTIFY, bounded LBA28/LBA48 reads, and guarded LBA48 writes/flushes exclusively for the formatter, reserved report file and confirmed small-file creator; requires a firmware-enabled AHCI controller, memory decoding, bus mastering, active directly attached ATA link and an idle port. BIOS handoff when supported; no reset, ATAPI, NCQ or new bus-master enable. DMA buffers are permanently reserved if an engine fails to quiesce.
- Legacy-compatible PCI IDE probing and read-only ATA PIO IDENTIFY and one-sector LBA28 reads. No ATA write commands.
- Read-only MBR primary and GPT primary partition detection with GPT header and entry-array CRC validation. Supports 512-byte logical sectors and up to 128 standard GPT entries; no EBR traversal, backup recovery or partition creation/deletion.
- NTFS and FAT32 boot-sector recognition.
- Read-only NTFS 3.x volume, MFT, directory index and regular file preview (see below).
- Explicit, guarded FAT32 quick format of an existing non-active MBR primary data partition on a supported AHCI disk. The selected partition metadata is written, flushed, and verified before its MBR type byte is changed to 0C; no automatic formatting, raw-write shell command, bootloader installation, secure erase, GPT formatting, or unrestricted raw disk access.
- Guarded NTFS quick format for two exact MBR partition geometries using verified blank-volume metadata recipes generated by the separate ntfs-3g build tools. The freestanding kernel validates recipe CRC, exact geometry and extent bounds, writes only within the selected partition, flushes, verifies the bytes and publishes the primary boot sector last. This is not a general runtime NTFS formatter.
- Legacy PIC, 100 Hz PIT, PS/2 keyboard and a simple command shell.
- QEMU-only debugcon report capture (no physical serial port and no Ethernet).
- Intentionally trigger invalid opcode exception with the separate test ISO.

## Build on Linux
```sh
sudo apt install gcc binutils make python3 grub-pc-bin grub-efi-amd64-bin grub-common xorriso mtools qemu-system-x86 ovmf dosfstools ntfs-3g
make test
make iso panic-iso
python3 tests/smoke.py build/Ninja-OS-v0.11.iso bios normal 4096 diagnostics/bios
python3 tests/smoke.py build/Ninja-OS-v0.11-panic-test.iso uefi panic 4096 diagnostics/uefi-panic
```
The workflow builds both ISO images and tests normal and intentional-error boot
under BIOS and UEFI. The normal jobs send commands through QEMU keyboard emulation and verify timer advancement, high-memory read-back on 4 GiB configurations, PCI enumeration and known sector checksums on synthetic IDE and AHCI disks. BIOS jobs read an attached AHCI SATA fixture and validate its GPT; UEFI validates an IDE MBR; separate 1 GiB boot checks the no-high-RAM path. Original read-only fixture checksums are verified after QEMU exits; those disks use disposable snapshots. The Sandy Bridge job additionally creates a disposable writable MBR disk with an active guard partition and a real mkntfs-created NTFS volume, tests recognition and refusal/cancellation, explicitly formats only the selected volume, verifies all adjacent bytes and the exact MBR type-byte change, and checks the result with fsck.fat and mdir. The BIOS matrix also tests an Intel Sandy Bridge CPU model. Only use the normal ISO for hardware smoke testing after
the VM tests pass. This milestone starts a keyboard-driven shell. Type HELP, MEM, TICKS, CPU, PCI, DISKS, READ0, IDE0, PARTS, VOLUMES, NTFS, DIR, CAT, LOGINFO, SAVELOG, SHOWLOG, MKFILE, CREATE, FORMAT, CANCEL, ABOUT, CLEAR or HALT. DISKS identifies readable IDE and AHCI disks; READ0 reads the first supported AHCI disk or IDE fallback and prints a checksum; IDE0 explicitly selects the first legacy IDE disk. PARTS validates the primary table on the first AHCI disk or IDE fallback. VOLUMES [disk] recognizes filesystem boot sectors on AHCI disks. FORMAT FAT32 disk partition previews a destructive quick-format operation; the exact one-time ERASE confirmation expires after 120 seconds and is cancelled by any other command. It reidentifies the disk and rechecks MBR/VBR before writing. FORMAT NTFS disk partition previews an NTFS quick format only when an exact verified recipe is present. A preview is non-destructive; cancel with CANCEL. The same one-time confirmation and device/table checks apply. No USB block I/O yet. It is not an installer or desktop. Do not expect Secure Boot support.

## Read-only NTFS access
The physical Acer Aspire 5750 test of v0.6 completed the selected NTFS quick
format and kernel read-back verification. v0.10 builds on that snapshot.
The new kernel reader is independently implemented using public on-disk format
documentation (Microsoft Master File Table developer notes and libfsntfs
NTFS format documentation). No third-party kernel filesystem code is included.
Only 512-byte logical sectors, 4 KiB clusters and 4 KiB index buffers with
supported FILE record sizes are accepted. It validates the MFT bootstrap, USA
sector trailers, attribute and runlist bounds, active base records and a clean
NTFS 3.x volume. It reads directory B-tree index entries via $I30 index root and
allocation streams, checks each referenced index block's allocation bitmap
and rejects cycles. It supports unnamed resident and ordinary uncompressed
nonresident file data; uninitialized bytes are zero-filled. Compressed,
encrypted, sparse, reparse, attribute-list and dirty volumes are refused;
no journal recovery, alternate streams, ACL enforcement, path traversal or
general mount. Non-ASCII filenames are displayed as question marks. The
reader has no write callback. Separate bounded writers handle the reserved
report file and confirmed small-file creation.

Commands use AHCI disk number and partition index from DISKS and PARTS:
- `NTFS 0 2` validates MFT/root and prints stream information.
- `DIR 0 2` lists root index entries with their MFT record numbers. The optional
  final number selects a directory record, for example `DIR 0 2 11`.
  The walk is bounded to 128 index buffers and 256 entries; an incomplete
  directory is reported as such rather than silently treated as complete.
- `CAT 0 2 <record-number>` displays at most the first 1024 bytes of an ordinary
  file, with original file size and FNV-1a checksum of the exact preview.
  Control and non-ASCII data are displayed safely rather than interpreted.
  MFT records below 16 are not previewed. No arbitrary disk writes.

The host-side test validates synthetic MFT and directory indexes, resident
and nonresident preview, zero-fill, and malformed metadata rejection.
Each recipe is also reconstructed and parsed by the same reader during
the ISO build. The Sandy Bridge VM test stages a small and a nonresident
file with ntfscp, lists them from the actual NTFS directory, verifies exact
sizes and checksums and proves the source disk has not changed. It then
repeats the earlier guarded formatting tests, including the exact Acer
geometry, and verifies the new root directories.

## Persistent report file (introduced in v0.8)
The kernel can save the current live boot/diagnostic report inside the reserved
root file `NINJALOG.BIN`. No general NTFS allocation, unrestricted creation, resizing,
metadata writes, timestamp updates, journal replay or panic-time disk I/O are
implemented. The reserved file must be an ordinary single-link, fully
initialized 64 KiB nonresident file, with one contiguous allocated run and
valid initial report-slot headers. The kernel checks its exact root name,
file record and cluster allocation bitmap, plus common system-file extents.
The new format recipes create this file automatically. Existing NTFS volumes
can be provisioned **without formatting** by copying the supplied
`NINJALOG.BIN` from the build archive to the root of the desired partition
using a working Windows or Linux NTFS implementation, then safely unmounting
the volume. Do not overwrite an existing saved log or enable compression,
encryption, sparse allocation or hard links. The physical v0.6 formatted
volume does not already contain this file. If the file is absent or the
allocation is unsupported, the commands refuse without writes.

- `LOGINFO 0 2`: validate file/slots, show latest saved generation.
- `SAVELOG 0 2`: explicitly save current live report to the alternate slot.
- `SHOWLOG 0 2`: read latest report and show its last 1024 bytes.

Each half of the file is a 32 KiB slot. The writer invalidates the target
slot header, flushes and verifies its data, then publishes a header containing
sequence, length, dropped-byte count, payload CRC32 and header CRC32. The
previous valid slot is not overwritten during an update. This is a bounded
application-level recovery scheme, not general NTFS transaction logging or
a guarantee against hardware failures. The host test injects I/O failures
at each write/flush stage. The CI persistence job boots QEMU twice with the
same disposable disk, compares the exact checksums and generated file against
ntfscat, verifies previous slot preservation and checks that every disk byte
outside the designated report file is unchanged.

## Experimental native NTFS file creation

`MKFILE 0 2 HELLO.TXT hello world` previews a new root-directory file.
It shows the target disk/partition, file size, allocated MFT record and
single-use confirmation token. Type `CREATE <token>` within 120 seconds,
or `CANCEL`. Other commands cancel the pending preview. Existing names
are refused (case-insensitive). After creation, `DIR 0 2` lists the file
and `CAT 0 2 <MFT record>` reads it back. An empty file is supported.
MKFILE payloads are printable ASCII (maximum 512 bytes), names use an 8.3 ASCII
subset, and these files are resident in their MFT record. See milestone 11 for
first-level directory paths and bounded nonresident test files.

This is intentionally restricted to a non-active primary MBR NTFS data
partition, labeled NINJA-OS, with the seeded reserved report file, an
empty journal, one root index leaf, simple compatible security descriptor,
initialized free MFT records and sufficient space in the leaf. The v0.8
format recipes supply that layout. There is no general MFT expansion,
unrestricted cluster allocation, directory split, deep nesting, deletion,
overwrite, append, Unicode filename support or NTFS journal transaction.
The new file inherits the seed's simple security descriptor and timestamps;
there is no RTC-derived creation time yet. No partition is automatically
formatted, and existing unprepared volumes are refused without writes.

The creator independently validates all target mappings, checks the MFT
mirror, verifies allocation bits and root collation, builds the FILE and
INDX update sequences, sets the volume dirty bit in primary and mirror,
writes and verifies the new file record, MFT bitmap bit and root index,
reads the newly created file through the NTFS reader, and only then
clears the dirty bit in the mirror followed by the primary. A failed
metadata write stops further steps. Power failure or device failure can
still damage metadata; there is no journal replay or full consistency
checker. Use ONLY an expendable, backed-up test volume. If interrupted,
stop using the volume and check it with external NTFS tools. Never use it
on a volume containing important data.

CI tests actual generated NTFS images for the small and exact Acer
geometries. The host test creates two files, rejects reserved/duplicate
names, and injects every write and flush failure. The QEMU test confirms
creation, rejects wrong/missing tokens, reboots, verifies both files
with ntfscat/ntfsls/ntfsinfo/ntfsfix -n, and compares the entire disk
with the independently run host test result and the unchanged regions.
These checks are not equivalent to a full Windows chkdsk test.

## Crash reports
The symbol `ninja_report` holds a bounded 16 KiB log with a reserved area for
panic details. The VM test writes `NinjaOS-Boot.txt` or `NinjaOS-Crash.txt`
using the QEMU debug console. This is a host-created file, not an OS file
system feature. On real hardware, use the onscreen report if available.
Fatal exception reports still remain volatile; there is no safe panic-context
disk writer or USB export. Use SAVELOG during normal shell operation for
persistent diagnostic output. Future work: safe crash-time export and additional crash recovery
including a dedicated double fault stack, persistent storage and stack traces.

The hardware-targeted console currently handles VGA text and compatible
24/32-bit RGB framebuffers below 4 GiB. Early failures before the kernel or
framebuffer is ready may need VM diagnostics. The kernel uses one CPU, legacy timer and keyboard drivers, and storage discovery, read-only legacy IDE I/O, AHCI DMA, primary partition detection, volume recognition and guarded FAT32 and geometry-specific NTFS quick formatting. There is no scheduler, USB storage, partition creation/deletion, general-purpose filesystem mounting or unrestricted file writes, general-purpose NTFS formatting, installer, login, application loader or graphics API. Physical RAM above 64 GiB is not allocated. It is only a milestone-10 test kernel, not Windows 11.

## Destructive operation boundary
The default boot and ordinary read-only commands perform no media writes. SAVELOG explicitly writes only the reserved report file; CREATE changes only the validated small-file metadata after confirmation. The formatter writes only after a successful
explicit ERASE confirmation after FORMAT FAT32 or FORMAT NTFS. Formatting is a quick
format, not a secure erase. Existing files will become inaccessible and a power
loss or I/O fault may leave the selected partition damaged. Back up data first.
The formatter refuses active entries, GPT, extended partitions, small/unsupported
volumes and unsupported controllers, and requires ATA LBA48 + FLUSH CACHE EXT.
The on-disk extent and device identity are checked again before writing. NTFS **formatting**, rather than reading, is deliberately limited to the following 512-byte-sector geometries
with 4096-byte NTFS clusters:

| Test target | Partition start LBA | Sector count |
|---|---:|---:|
| Small VM fixture | 4096 | 131072 |
| Acer Aspire 5750 second partition | 206848 | 468652032 |

Each recipe comes from a freshly formatted sparse regular file made with
mkntfs at build time, never from a user drive. The build validates both the
original and independently reconstructed NTFS volume with ntfsfix -n,
ntfsinfo and ntfsls. Only allocated NTFS metadata clusters and boot sectors
are written; unallocated sectors retain old data, so this is not a secure
erase. Each recipe carries the generated volume serial and must not be reused
to create multiple volumes with identical IDs on one system. The SSD's
partition 1 and neighboring sectors must stay intact. The Sandy Bridge CI
test uses a disposable exact-size sparse disk, checks those neighbor regions
and the written metadata using independent tools. It also checks the small
fixture through FAT32 then NTFS conversion. No general NTFS mount or file
writing yet. There is no actual installer. Do not confirm a destructive
format on a physical device without a verified backup and deliberate
selection of the correct volume.

### Milestone 10: Ninja-OS branding and bounded directory creation
The normal GRUB option displays the provided ninja logo, without cropping, using
the validated RGB framebuffer, and a five-stage kernel progress bar. Diagnostic
mode skips the splash. The crash path restores diagnostic output. No protected
ReactOS or Windows branding is included. Copyright (C) 2027 Ninja-OS.

`MKDIR DISK PART NAME` previews an empty root directory; confirm with the
one-use `CREATE` token. The existing `DIR DISK PART MFT` can list that directory.
`MKFILE` accepts up to 512 printable ASCII bytes if the resident MFT record fits.
Both operations remain restricted to the prepared clean Ninja-OS NTFS profile.
In v0.10, nested writes and nonresident allocation were not implemented.
Index splitting, deletion and journal replay remain unsupported. Only use backed-up test volumes.


### Milestone 11: files inside folders and one-cluster data
No reformat is required for a compatible, clean v0.9/v0.10 prepared data volume.
The existing root directory and all its first-level directories are inspected
before writing. All commands use the existing disk and partition selectors.

- `MKFILE 0 2 DOCS/NOTE.TXT hello ninja` previews a resident file in an existing
  first-level folder. `CREATE <token>` confirms once within 120 seconds.
- `DIR 0 2 DOCS` lists that directory; `CAT 0 2 DOCS/NOTE.TXT` previews the file.
  Numeric MFT selectors remain supported.
- `MKDATA 0 2 DOCS/LARGE.BIN 4096` previews a 513–4096 byte test file filled
  with a deterministic A–Z pattern, stored in one newly allocated cluster.
  The read preview remains limited to 1024 bytes; creation verifies the entire payload.
- The writer validates existing user record references, filename keys and allocation
  bits. It refuses unsupported records, multiple links, index splits, nonempty
  bad-cluster maps, overlaps, and orphan allocated user records. The bounded
  volume-bitmap search and all target extents are checked before writing.
  Nonresident creation has two additional verified writes (data and volume bitmap).
- Child directories use resident indexes only; their capacity is deliberately
  limited. No deep directory creation, arbitrary binary import, file replacement,
  multi-cluster allocation, general NTFS recovery, or OS installation exists yet.
  A real installer will require a bootable on-disk loader and safe multi-cluster
  file installation. The current ISO remains a removable-media boot image.

CI compares independently generated host and QEMU disk images byte for byte,
reads both files using independent NTFS tools, reboots, checks that read-only
navigation does not alter the disk, and injects 18 nonresident write/flush
failures in addition to the original resident-file fault tests.
Only use an expendable, backed-up test volume.

## Milestone 12: bootable virtual hard disk and installation preview

The independent v0.12 kernel targets a standalone FAT32 boot partition
(LBA 2048, 204800 sectors) with standard BIOS GRUB and UEFI fallback loader,
and a separate NTFS data volume. The CI virtual disk is a newly built regular
file with a disposable NTFS fixture: **never flash this whole image over an
existing physical SSD**. The disk boot jobs boot with no ISO/DVD/USB and check
that the NTFS file is readable and that SHA-256 of the whole disk stays identical.
The live ISO supports `INSTALL 0 1` as a **read-only** layout preview for a
validated two-primary-partition MBR AHCI disk. It neither erases nor installs.
The existing format and native NTFS operations retain their own confirmations.
A future real installer must preserve partition 2, explicitly confirm destruction
of the old boot partition and boot code, validate every write extent, and be
tested against fault paths. This milestone does not deliver a physical installer.

### BCM57785 Ethernet development checkpoint (disabled on hardware)

The Acer Aspire 5750 identifies the controller as 14e4:16b5. The original
`src/bcm57785-rings.c` implements the shared-memory transmit, receive producer
and return-ring packet path, with a 32-entry TX ring, 512-entry RX and return
rings, single standard-MTU queue, bounded low-32-bit DMA arena, explicit TX
padding, frame/FCS validation, generation cookies and fault quarantine.
It exposes the existing native lwIP link callbacks. A host-only mock NIC
exercises a complete DHCP exchange through these descriptors, while separate
tests cover queue wrap, TX exhaustion and malformed completion rejection.
No driver is attached to a PCI device, no hardware register is programmed
and no physical Ethernet connection is claimed.

Reference: Broadcom *BCM57785 Family Programmer's Reference Guide*,
57785-PG103-R (24 January 2011), tables 8–14 and 81; public mirror
https://citeseerx.ist.psu.edu/document?doi=afafceaf9ebceda621d17c33bde8a2033d72c08a&repid=rep1&type=pdf .
Before activation, reconcile the exact chip revision with the later PG106-R
guide and implement/verify PCI resource ownership, PHY negotiation, firmware
handshake, reset sequence, RCBs, byte/word ordering, FCS-included RX,
coalescing/status-block synchronization, and safe DMA lifecycle.
The platform must ensure a coherent ordered status snapshot, single queue,
jumbo/RSS/EAV/offload disabled, and hold DMA memory until device shutdown is
confirmed. Detach only disables the software callbacks, not hardware DMA.
Do not instantiate or activate this backend until those prerequisites have
been tested. Existing virtual RTL8139 transport remains unchanged.

### Broadcom management interface and passive hardware probe

The next checkpoint adds bounded Clause 22 MDIO transactions at the documented
fixed internal PHY address, temporary autopoll suspension, timeout quarantine
and conservative 10/100/1000 link resolution from PHY status and advertisements.
These functions have register-model tests but are **not yet invoked on hardware**:
the active controller reset/firmware handoff and DMA setup remain prerequisites.
The explicit shell command `BCMINFO` checks the exact Acer PCI ID, existing
memory decoding, D0 and the standard 64 KiB BAR geometry before mapping only
the first 4 KiB read-only. It reports PCI revision, BAR, MAC-programmed flag,
MII mode/status and TX status. A refused probe does not enable PCI resources.
It neither initiates MDIO nor changes NIC configuration, enables DMA or writes
to a disk. The MAC link indicator is a passive firmware register sample, not
proof of operational networking. The next stage is revision-specific ownership
and reset plus tested register programming and DMA shutdown. See Broadcom
57785-PG103-R, sections 7, 9 and 10 (MAC address setup, PCI configuration
and Ethernet link configuration).

### Broadcom queue register backend (model only)

`src/bcm57785-hw.c` adds the documented standard receive, host send and
receive-return ring control blocks, 32-byte coalescing status address,
producer/consumer mailboxes, and bounded receive producer increments. It
requires exclusive ownership, reset/quiescent hardware, compatible endian
and host-send mode, and disabled bus mastering before staging. All actual
engine starts and stops remain outside this backend. The status buffer now
reserves 128 bytes even though the selected format is 32 bytes. A failed
readback, loss of readiness or invalid status quarantines the instance;
only confirmed hardware shutdown can make its DMA allocation reusable.
A deterministic register model checks addresses, encodings, mailbox wrap
over 1,100 packets, setup refusal and partial-write failure. This is not
a PCI device attachment, controller emulator or physical Ethernet success.
Revision-specific reset/firmware handoff, unused-queue configuration,
coalescing timers, DMA engine startup/shutdown and coherent status
sampling are still required before hardware testing. See 57785-PG103-R,
initialization sequence and host coalescing/mailbox register descriptions;
verify revision-specific details against PG106-R before enabling hardware.

### OpenBSD network driver adaptation checkpoint

The independent kernel now includes narrowly adapted routines from OpenBSD
bge and athn/ar5008, with original copyright notices and license conditions
in the source and `third_party/openbsd/NOTICES.txt` (also copied into the
ISO and the boot disk). This product includes software developed by Bill Paul.

* Broadcom PCI product 14e4:16b5: `BCMINFO` reports the PCI subsystem and
  the ASIC product ID from PCI configuration 0xfc, verified against the
  0x68 ASIC selector. Only 0x57785000 (A0) and 0x57785100 (B0) are accepted
  for the modeled active sequence. Unknown silicon remains unbound.
* The Broadcom reset transaction now models NVRAM request/grant, fastboot
  disable, SRAM firmware magic, PCIe core reset, PCI state restoration,
  memory arbiter and endian setup, the complement firmware handshake and
  A0 delay. It deliberately requires externally verified PCI ownership,
  inactive DMA, no APE management, EEPROM, CPMU and PCIe state; no physical
  reset adapter is attached yet. Timeout or uncertainty quarantines the
  transaction. Host-send mode is separate from reset endian setup.
* The queue model disables both transmit and all four return queues before
  configuring queue zero. The return ring NIC address is zero, unused
  return mailboxes are cleared, jumbo is disabled, and standard replenish
  and coalescing controls are initialized. The small Ninja TX ring uses a
  lower TX coalescing threshold (8) than OpenBSD's larger ring.
* Atheros PCI product 168c:002e: `WIFIINFO` explicitly samples only the
  silicon ID register on already enabled D0 hardware through a read-only
  mapping. The modeled EEPROM engine reads 363 complete ROM words from
  the AR9287 layout, handles both ROM byte orders, verifies XOR checksum,
  version, MAC and chain masks, and refuses on timeout, protection,
  absence or lost ownership. It does not activate the RF, set calibration
  values, scan SSIDs or associate. Explicit `WIFIROM` requires the exact
  D0 device, stable BAR and silicon ID. Verify PCIe endpoint capability,
  disabled MSI/MSI-X and two separated no-pending samples before and
  after clearing only PCI command BME by 16-bit write/readback. An awake
  device must pass the existing idle checks. If the RTC reports a known
  non-awake state, isolate DMA and mask INTx before the bounded
  OpenBSD-derived RTC/MAC reset and PLL initialization. Only the host
  and RTC pages are writable; reset writes are explicitly allowlisted.
  Recheck ownership throughout and verify idle RX/TX/PHY/IRQ before
  reading EEPROM. Unknown state, host-interface timeout, config changes
  or pending transactions stop the sequence, leaving isolation in place.
  No DMA enable, RX/TX start, channel programming or disk writes.
  One attempted transaction per boot; physical wake/EEPROM unverified.

Upstream source provenance (OpenBSD src blob SHA):
* sys/dev/pci/if_bge.c 5ca8a5fd6135f002fba134ff61a1bb719d080dce
* sys/dev/pci/if_bgereg.h 795f526f7f6e50e57ae7237fcb33a27274dc7dd3
* sys/dev/ic/ar5008.c eeadd6eb20daf5f3d94eb51e6025e05e7524ff0b
* sys/dev/ic/ar5008reg.h 817e90df478224963a7c2ce06e962846791dce11
* sys/dev/ic/athn.c ea15ca9618cb1108d916da8f7f4ae848152b9d79
* sys/dev/ic/athnreg.h a5dff33f5024b6a9ba139fc99ae343144a514b5f
* sys/dev/ic/ar9287reg.h bd683eaf2b26620d646346a8b1b30af2e51a9ba2

Neither physical adapter is network-ready. The existing QEMU RTL8139 DHCP
path is unchanged. Both new drivers have deterministic host register
fixtures and the QEMU smoke tests verify rejection when the exact device
is absent. Physical testing of the passive commands is the next checkpoint;
actual ownership/reset, DMA engine lifecycle, packet transfer, and Wi-Fi
RF/calibration/association remain separate gates.


### Acer Aspire 5750 physical checkpoint (build 41)

Physical `WIFIINFO` established AR9287 revision 2, SREV 0x001812ff,
subsystem 0xe034105b and BAR 0xc0600000. `BCMINFO` refused a safe
mapping. The cause was not visible in that build. The revised `BCMINFO`
prints the exact refusal stage and raw PCI command/status and BAR0–BAR3
even if the MMIO mapping fails. No PCI resource enabling or register
writes are implied by this diagnostic. `WIFIROM` attempts read-only EEPROM
validation with the above guards and reports why it refused, if applicable.
The physical Ethernet link and Wi-Fi association remain unverified.


### Acer Aspire 5750 build 42 follow-up

The physical `WIFIROM` command reported PCI bus master enabled. That is
an ownership refusal, not an EEPROM checksum failure. The handoff
above addresses this result without disabling the EEPROM safety checks.
PCIe Device Status Transactions Pending is checked both before and
after the isolated PCI command change. Unexpected or uncertain state
still fails closed. The existing OpenBSD-derived EEPROM reader remains
unchanged; handoff sequencing is covered by host models. Real EEPROM
validation and network link/association are not yet verified.


### Acer Aspire 5750 build 43 follow-up

Physical `WIFIROM` refused because the chip was not awake. The guarded
wake/reset sequence above addresses that distinct initialization step,
with raw initial RTC status and wake stage printed for hardware testing.
The host model checks write order, boundaries, ownership loss and timeout.
The physical Wi-Fi radio and Ethernet link are not yet enabled.

### Acer Aspire 5750 build 44 physical result and receive-path foundations

The hardware photo confirms the existing WIFIROM wake/EEPROM gates passed:
RTC initial 0x31, wake stage 5, awake after reset, bus mastering disabled
and left disabled, EEPROM checksum and MAC validated, EEPROM version
0xe004, length 727, regulatory values 0x65/0x1f, RX/TX masks 3/3.
No RX/TX, DMA enable or disk writes were performed. This is a completed
hardware checkpoint, not a working network connection. It need not be
repeated on the same unchanged hardware/build.

The next code adds OpenBSD-derived AR9287 1.1 2G20/common/RX-gain
initialization tables (666 values) and a data-only board settings plan.
The board plan decodes native/swapped calibration fields, validates pier
ordering and analog fields; it does not apply register settings. The
finite RX burst builder uses aligned, disjoint 32-bit DMA pages and a
non-recycled chain of up to 32 descriptors. Collection requires a
verified DMA stop supplied by a future hardware owner. The bounded
beacon parser validates FCS, frame structure, BSSID, channel and SSID
and extracts privacy/RSN/WPA indicators without claiming association
or authenticated security. Host tests cover these paths and failures.

The OpenBSD ar9287.c source blob is ad2082cd3f753142c5e568e4d220f929a50bad15;
ar9287reg.h is bd683eaf2b26620d646346a8b1b30af2e51a9ba2.
The ISC-style license is retained in the implementation and distribution.
The hardware still needs a complete PHY/channel initialization and
receive-only calibration, regulatory/radio-switch enforcement, exclusive
DMA lifecycle with verified stop/quarantine, and a scan command/UI.
Association, WPA authentication, TX and IP connectivity are later steps.
No new physical scan is claimed by this checkpoint.

### Radio-switch handling (Acer Fn+F3)

The Acer owner reports Fn+F3 as the wireless on/off hotkey. The
AR9287 EEPROM RF-silent word selects a GPIO and polarity if enabled
(OpenBSD ar5008/athn GPIO logic; notices already retained). After the
existing successful WIFIROM ownership and ROM checks, the driver
samples that input three times only if the configured pin is not
driven as output, the device stays awake/idle and bus mastering stays
disabled, and PCIe transactions are drained. Unstable or inaccessible
inputs are reported as unknown; absent RF-silent configuration is
reported separately. This is observation only, not a radio enable
or firmware hotkey implementation. The GPIO result alone does not
prove the Acer platform/ACPI switch is enabled. Neither GPIO nor
PHY control registers are written by the new sample operation.
The future physical scan executor must check both radio policy and
regulatory channel permissions and stop safely on state changes.
Host models exercise both polarities, endianness, unstable input,
direction violations, ownership loss and an unwired board.


### Acer Aspire 5750 build 49 Ethernet ownership checkpoint

The physical BCM57785 B0 (ASIC 0x57785100) reported PCI state 0xf002ff04
at configuration offset 0x70. Linux TG3 v6.12 (tg3.h TG3PCI_PCISTATE,
tg3.c tg3_init_one and tg3_get_eeprom_hw_cfg) and OpenBSD BGE
(if_bgereg.h BGE_PCI_PCISTATE, if_bge.c APE hardware identification)
agree: bits 16, 17 and 18 grant host writes to APE control, shared and
program space, respectively. Bit 17 is set in this sample; it is not
evidence of firmware ownership. Neither upstream APE hardware list
includes BCM57785. No BAR2 APE mapping or APE write is justified.

The independent link-only gate now accepts shared-memory permission
alone on verified B0 silicon. It still rejects control/program
permissions, invalid reads, unknown ASICs with permissions, nonzero
host selectors, management-enabled SRAM configuration or MAC mode,
and unsafe DMA/interrupt/PCIe state. Before PHY access the existing
firmware validation, PCI isolation, readback and quiescence sequence
must all pass. PCI state and APE registers remain untouched.
The regression fixture uses the exact observed PCI state and ASIC;
other register words are modeled, not claimed as physical measurements.
TG3 and BGE were consulted for register semantics only; no Linux code
was incorporated. Existing OpenBSD notices remain unchanged.
Physical link and DMA networking remain unverified.

References:
* https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/broadcom/tg3.h
* https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/broadcom/tg3.c
* https://github.com/openbsd/src/blob/master/sys/dev/pci/if_bgereg.h
* https://github.com/openbsd/src/blob/master/sys/dev/pci/if_bge.c


### Acer Aspire 5750 build 50 SRAM checkpoint

BCMLINK reached the bootcode SRAM signature check and refused: SRAM
0x00000b54 returned 0xf002ff04, identical to the observed PCI state
register. That is not the required 0x4b657654 signature. This suggests
an incorrect MMIO path; it does not establish that PCI configuration
access will succeed on physical hardware.

Linux TG3 v6.12 tg3_read_mem() supports both config-space and MMIO
memory-window transports; OpenBSD bge_readmem_ind() uses PCI config
selector 0x7c and data 0x84 with a zero selector on exit. On validated
BCM57785 B0 the link-only path now uses the config-space transport
first, retaining A0 direct reads when valid. No SRAM data register,
APE register, or unrelated PCI register is written. Selector selection,
readback, data read, post-read selector check and restoration must
succeed; changes or inaccessible words quarantine the transaction.
The exact signature and firmware configuration, MAC/DMA, PCIe,
memory-arbiter and ownership checks are still mandatory.

The regression fixture models the reported alias value, a separate
working PCI config transport, a still-invalid signature, selector
drift, and active management/DMA. The modeled success is not a
physical measurement. Upstream references remain TG3 v6.12 tg3.c/h
and OpenBSD if_bge.c/if_bgereg.h linked above; no upstream code copied.
Only BCMLINK is required for the next physical checkpoint.


### Acer Aspire 5750 build 51 / PXE handoff checkpoint

Build 51 still reports the 0xf002ff04 PCI-state value for SRAM 0xb54.
The same laptop's Broadcom UNDI PXE v14.4.5 reaches PXE-E53 (no boot
filename), strong evidence that firmware can use Ethernet and DHCP.
No further cable, PCI inventory or EEPROM checks are needed.

TG3 v6.12 tg3_get_invariants() programs PCI Misc Host Control before
the first device operation (register word swap, indirect access, IRQ
mask and PCI-state write enable), enables memory arbiter, then obtains
firmware configuration. BGE bge_reset()/bge_chipinit() similarly sets
the host control before indirect SRAM use. Both drivers have a full
reset/firmware handshake; Ninja's link-only preflight cannot safely
invoke that reset without verified management ownership. Instead B0
uses a narrow compare/readback host-control update: enable indirect
access, register word swap and mask PCI interrupts; preserve unrelated
bits, do not replay clear-INT, grant no PCI-state or clock permissions.
Check both PCI/MMIO control and state views, existing zero register and
SRAM selectors, idle engines, no pending transactions, and alternate
word ordering when changing swap. Neither arbiter nor clock is changed.
PCI BME stays untouched until the existing valid firmware metadata
gate passes. The configuration port transport verifies CF8 selection
before/after data and restores CF8, and allows writes only to the
validated host-control update and SRAM selector. If config SRAM still
aliases PCI state, the zero-selector low SRAM aperture is checked after
host setup; neither path can waive the signature or management checks.
The access step leaves the controller masked on any subsequent refusal;
reboot before retry. BCMLINK displays its access revision and sampled
host controls and signature paths, without separate diagnostic commands.

The host test exercises the real CF8/CFC helper with a model of the
reported alias, verified selection, ignored control writes, address
drift and forbidden writes. Modeled host-control initialization and
aperture behavior are not physical measurements. No upstream code
copied. The physical link remains unverified until the Acer is tested.


### Acer Aspire 5750 build 53 selector checkpoint

Physical BCMLINK host access revision 52 reported PCI register selector
0x78 = 0x50, Misc Host Control before and after 0xf1000000. This is a
pre-write refusal, not a failed host-control write. TG3 v6.12
TG3PCI_REG_BASE_ADDR (0x78) selects an indirect register address and
TG3PCI_REG_DATA (0x80) accesses the selected data. Its invariants sequence
explicitly clears the register selector after host setup to prevent
hangs. OpenBSD BGE uses the same register/data pair separately from
SRAM selector 0x7c/data 0x84. Both define 0x8 as register word swap,
0x80 as indirect-access enable and 0x2 as interrupt mask at host control
0x68.

On the independently verified BCM57785 B0, permit only the observed
0x50-to-zero register-selector transition during initial host-access
preparation. No write to register data 0x80. Reject unknown selectors,
unexpected changes, inaccessible mirrors, or a nonzero selector after
preparation. Require two idle/PCIe snapshots, retain management/DMA
checks and verify host setup before an address-checked PCI config
compare-and-clear. Check both PCI and MMIO selector views are zero
afterward and throughout the session. Only documented PCI-state
INT_NOT_ACTIVE status bit 1 may differ after interrupt masking; APE
permissions and other PCI-state bits remain checked. BME is unchanged
until valid firmware metadata is established; no core reset, clock,
arbiter or SRAM data writes. A0 keeps its existing access path.

Regression fixtures use the exact reported initial host control and
register selector plus the earlier SRAM alias. The modeled sequence
requires host control and selector clear, checks readback, wrong-value
refusal, ignored writes, no selected-data writes, CF8 restoration and
continued firmware/DMA refusal. This is not proof of physical SRAM
or PHY operation. Trace revision 54 shows both selector views before
and after within BCMLINK, keeping the absent-device QEMU output intact.

### Build 56 — BCM57785 physical DMA preparation (not wire traffic)

Build 55's link-only initialization and ownership checks remain unchanged.
`BCMDMA` reuses a successful isolated link session (or initializes it once
on a fresh boot), checks the live PCI command, host access, bootcode and
queue engine isolation, then allocates a contiguous low-32-bit physical
DMA arena from firmware-approved, identity-mapped RAM. The arena holds
512 TX, 512 standard RX and 512 return descriptors, 511 RX buffers, TX
buffers and the aligned legacy status block. It remains pinned for the
boot. No address is published to the NIC, no engine is enabled and BME
remains off. It deliberately does not attach network callbacks.
A queue that is enabled, resetting, unreadable or whose ownership changes
causes refusal, not an attempt to clear an unknown queue.

Register/geometry cross-checks: Linux TG3
([tg3.c](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/broadcom/tg3.c),
[tg3.h](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/broadcom/tg3.h),
GPL-2.0) and OpenBSD BGE
([if_bge.c](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_bge.c),
[if_bgereg.h](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_bgereg.h)).
The new ring and preflight changes are original implementations of
register/interface facts; no Linux implementation copied. Existing BGE
attribution retained. TG3 uses 512 TX slots and BGE documents
128/256/512, not 32. The queue mode checks follow their family-specific
stop lists, excluding old 5700-only blocks and the SRAM memory arbiter.
The RCB model disables each ring before changing its addresses and writes
the final flags last. RX validates return producer against fetched
buffers, rejects unexpected jumbo/mini returns, error bits and unsupported
VLANs; regression tests cover geometry, wraps, ownership, error/drop
paths, invalid status and contiguous allocation across reserved holes.

Physical MAC TX/RX, ARP, DHCP and ping are **not yet enabled** on BCM57785.
A PHY link and bootcode signature do not certify that firmware-owned
descriptor addresses and FTQs have been reset. The next activation stage
must establish complete chip reset/firmware handover, PCI restoration,
FTQ and buffer management setup, MAC mode, errata and engine start/stop,
and verify all hardware RCB/status and DMA isolation conditions before
bus mastering can be enabled. The existing register and Ethernet models
continue to exercise TX/RX without exposing unverified physical DMA.

### Build 57 — delayed carrier and experimental BCM57785 B0 physical network

The Acer build 56 observation was an initialized copper PHY that had not
resolved link, followed by refusal at DMA preparation. A valid isolated
session now survives the bounded negotiation timeout; BCMDMA continues
with read-only PHY polling and can prepare its pinned arena even without
carrier. It still publishes no DMA addresses.

The new explicitly requested shell command `BCMNET` attempts actual physical
Ethernet TX/RX and a bounded lwIP DHCP lease, then detaches and isolates PCI
bus mastering. It is experimental and has **not been validated on physical
hardware**. Only exact BCM57785 B0 (14e4:16b5, ASIC 57785100) is supported by
this PCI path. The command uses the existing Build 55 access and ownership
gates, verifies a valid programmed unicast MAC, config-space SRAM transport,
idle queues, NVRAM arbitration and previous bootcode mailbox completion.
It executes the reset transaction with PCI master disabled, restores
isolated PCI command, cache/PCIe device control and host access, checks
firmware complement handshake and reinitializes the PHY only after core
reset. It refuses absent carrier before activation. An indirect SRAM
writer is limited to the bootcode mailbox and supported TX/return RCBs;
the MMIO mapping remains UC with SRAM read-only and a register writer
allowlist. No unrestricted PCI/SRAM write command is exposed.

Buffer manager watermarks, FTQ reset, B0 CPMU PadRing and RDMA FIFO-overrun
workaround precede RCB/status staging. Unused ring addresses/mailboxes
are disabled/cleared, and all host DMA allocations remain in reserved
contiguous low RAM. The PCI master bit is enabled only after verified
reset and ring staging, and queue engine readbacks precede attachment of
the polling TX/RX callbacks. On every activation failure, detach and
attempt verified PCI isolation before stopping owned engines; never
reuse the DMA allocation. The command prints actual producer/consumer
indices after DHCP, not just a software 'sent' message. No disk writes.

Changes were cross-checked against Linux TG3 v6.12 `tg3_chip_reset`,
`tg3_abort_hw`, queue geometry and register definitions, and OpenBSD BGE
`bge_reset`, `bge_chipinit`, `bge_blockinit`, `bge_stop` and
`if_bgereg.h` (existing BGE attribution retained). The new original
implementation uses register facts, not copied Linux driver code.
Model tests cover delayed negotiation without a PHY rewrite, narrow SRAM
transactions and selector restoration, pre-master queue refusal, verified
RCB staging, TX/RX completion, failure after BME activation and shutdown.
QEMU without matching hardware must refuse BCMNET. QEMU cannot verify
actual BCM57785 transactions, reset or wire traffic; hardware behavior
is pending. ARP/ICMP against a real network remain subsequent work.

### Build 58: BCM57785 pre-reset control readback

Physical Acer BCM57785 B0 (ASIC 0x57785100), build 57: BCMNET refused
at GRC_MISC_CFG (0x6804), reading 0x20080000 with PCI bus mastering off.
The previous reset helper required exact equality with 0x20000000.
Linux TG3 v6.12 (tg3_chip_reset, tg3.h) and OpenBSD BGE (bge_reset,
if_bgereg.h) both pre-arm bit 29 before global reset to prevent PCIe
retraining; neither requires whole-register equality. Bit 19 is not
classified by those reference definitions. Build 58 checks the named
reset, prescaler, PHY power and retrain controls (mask 0x242000ff),
retaining invalid-read and ownership refusals. The reset command remains
exactly 0x20000083; unclassified readback bits are never replayed.
PCI restoration, NVRAM arbitration, firmware mailbox complement, PHY and
DMA safety gates remain in place. BCMNET now identifies the failed reset
phase in addition to the register readback.

References:
- https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/broadcom/tg3.c
- https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/broadcom/tg3.h
- https://github.com/openbsd/src/blob/master/sys/dev/pci/if_bge.c
- https://github.com/openbsd/src/blob/master/sys/dev/pci/if_bgereg.h

The register-model regression includes the exact physical readback, lost
bit 29, unexpected reset/prescaler/PHY-control bits, invalid/failed reads,
lost writes and post-reset restoration/handshake refusal. Actual physical
reset and packet traffic must still be validated on the Acer. No Linux
implementation code was copied; existing BGE licence notice is retained.

### Build 59: DMA initialization ordering and primary failure capture

Physical BCM57785 B0 Build 58 reached BCMNET's DMA/RCB stage and
reported register 0x4c00, observed 0x20a00000, PCI bus mastering off.
The previous start failure path called stop before the caller captured
the last MMIO access, so the printed word could be a rollback readback,
not the original failure. It does not prove WDMA was the first failing
engine. Capture the primary register/value before rollback, and print
the actual DMA phase. No additional physical enumeration is needed.

TG3 v6.12 (tg3_reset_hw, tg3_stop_block, tg3.h) and OpenBSD BGE
(bge_blockinit, bge_stop_block, if_bgereg.h) start host coalescing and
RX placement, configure MAC DMA/header paths, then WDMA and RDMA.
They flush and delay the DMA mode writes and stop by polling the enable
bit. Match that order, leaving MAC TX/RX enable and producer publication
last, with complete RCB/arena verification and PCI bus-master gate
unchanged. Verify documented WDMA/RDMA controls, including reset,
enable, attentions, tag fix and burst configuration; check both DMA
status registers. The two extra WDMA bits in 0x20a00000 are unclassified
by the reference definitions, not assumed writable, and not replayed.
That exact word meets the disabled-state test, but is **not** an enabled
mode; missing enables, unexpected documented bits, invalid reads or
DMA error attentions still fail closed. Bus mastering is disabled before
engine shutdown and DMA storage remains pinned. Existing host-endian
control, descriptor byte order and Build 58 reset logic are unchanged.

See Build 58 reference links above. The original changes use documented
register facts, retaining the existing BGE licence notices. Model
fixtures exercise an exact shutdown readback, a true disabled startup
readback, preservation of an earlier distinct failure through rollback,
MAC-before-DMA ordering, unknown-bit handling, status faults, invalid
reads, missing controls and stuck shutdown. Physical startup and wire
traffic remain unverified until the updated ISO runs on the Acer.

### Build 60: BCM57785 B0 resource watermarks and buffer/FTQ readiness

Physical Build 59: BCMNET, BUFFER MANAGER AND FTQ, register 0x4434
(expected 5, observed zero), BME off. TG3 v6.12 tg3_reset_hw and
OpenBSD/FreeBSD bge_blockinit all program these legacy resource
watermarks (0x4434=5 and 0x4438=10), but do not require their echo.
They do not establish that the registers are unimplemented on B0;
the actual zero is a non-mirroring readback, not proof of absence.
Both drivers skip legacy explicit pool base/size setup on this family
and poll buffer-manager enable. BGE also polls FTQ reset completion.

Keep the reference writes, accepting only the requested values or
zero at these two non-address registers on exact ASIC 0x57785100.
A0 still requires exact readback. MBUF watermarks 0x4410/14/18 remain
strict, as do DMA addresses, RCBs, queue disable, ownership and endian
checks. Poll buffer-manager enable and documented controls, reject
buffer-manager error/low-resource status before DMA, poll FTQ_RESET
until zero, and recheck readiness just before BME. Bound polling to
200 attempts of 100 us nominal (the physical PIT rounds up delays).
Preserve the first failure phase and value through rollback.

Downstream audit against TG3/BGE: standard RCB geometry stays at the
BGE 512 entries/1518-byte frame setting; unused TX and return RCBs
and mailboxes remain disabled; standard/jumbo low-water threshold
settings, B0 pad-ring and RDMA FIFO workarounds, 32-byte host status,
MAC-before-DMA order, WDMA/RDMA controls, attention status and final
MAC TX/RX activation remain guarded. Program exact disabled jumbo
flags and exact 32-byte coalescing configuration instead of carrying
stale flags forward. Retain settling delays for early engine enables.
Live guard now also checks buffer manager, FTQ, status format and
documented DMA modes, with the actual register/value on refusal.
No additional DMA destinations, new offloads or firmware ownership
relaxations. Existing BGE attribution retained; reference register
facts used for the original code.

Regression: exact 0x4434=0 B0 fixture; companion 0x4438 zero/echo;
A0 refusal; nonzero mismatch and unreadable values; delayed/stuck
manager or FTQ, manager error/control mismatch and loss before BME;
stale jumbo/coalescing flags. Existing reset, descriptor bounds,
ownership, rollback and packet model tests retained. Physical
initialization and wire traffic still require the Acer test.

### Build 61: disabled jumbo RCB and final DMA destination verification

Physical BCM57785 B0 Build 60 reached RCB AND HOST STATUS STAGING,
register 0x2448, observed 2 after writing 3, PCI BME off. TG3 v6.12
tg3_reset_hw programs RCVDBDI_JUMBO_BD + TG3_BDINFO_MAXLEN_FLAGS
with BDINFO_FLAGS_DISABLED (2) when jumbo reception is off; bit 0
selects extended RX descriptors only when used. OpenBSD BGE sets
both flags for its separately allocated extended jumbo ring. Ninja
does not allocate an extended jumbo ring. Write and verify exactly
2, never accept a missing disable bit or a partially matching value.
Zero the inactive jumbo host base and producer, and leave its
unused NIC-local SRAM address unchanged as TG3 does. Remove its
unnecessary write from the platform allowlist. The NIC-local field
is not a host DMA address; its inactive ring has no DMA destination.
No change to active standard RX, TX, or return ring geometry.

Downstream audit: TG3 tg3_tx_rcbs_disable / tg3_rx_ret_rcbs_disable
and BGE bge_blockinit agree on two send and four return rings for
this family, host-based send RCB at 0x100, return RCB at 0x200,
standard RX RCB at 0x2450, and standard NIC RX address 0x6000,
TX NIC address 0x4000, host-only return NIC address zero. Retain
the BGE 512-entry/1518-byte standard RX geometry, disabled spare
RCBs, mailbox strides/zero initialization, producer increment
workaround, normal-MTU MAC and queue configuration. TG3's 1536-byte
standard receive size is a different valid reference choice;
Ninja retains BGE's 1518-byte maximum, not a speculative change.
Host coalescing follows BGE's 32-byte legacy mode and host status
address 0x3c38/3c3c. Add explicit coalescing error status checks
before BME, after coalescer enable and live. Preserve the verified
buffer manager, FTQ, ownership, reset, endian, status format and
WDMA/RDMA control and status checks from previous builds.

Before enabling PCI DMA, reread every programmed ring-control
block, host DMA address, unused-ring disable, initial mailbox and
status-block base while BME is off; any drift fails closed. Live
MMIO additionally checks standard and disabled jumbo geometry,
host status base and host coalescer error status. No live SRAM
window transactions. Phase diagnostics distinguish jumbo disable,
standard RX, send/return, status staging and final verification.
No new DMA destination, no jumbo/offload enabled, no relaxation
of the external DMA address or ownership gates.

Regression fixtures simulate bit 0 hardwired clear at 0x2448 and
an inactive NIC-local address of 0x7000. Check exact write 2,
zero inactive host addresses and no NIC-local rewrite; reject
0, 1, 3, unrelated and all-ones readback. Inject address, flags,
mailbox and status-format drift before BME plus pre/live coalescer
errors. Existing physical Build 59/60 fixtures, buffer readiness,
reset/firmware ownership and descriptor fault tests retained.
See Build 58 reference links (TG3/BGE); existing BGE license
attribution retained. Actual hardware and packet flow still
require testing on the Acer.

### Build 62: BCM57785 B0 receive replenish watermark and host coalescer

Physical Build 61 reached HOST STATUS AND MAILBOXES, register
0x2d00 observed zero after a write of 4, with PCI bus mastering off.
This is STD_REPLENISH_LWM (RX BD cache replenish low watermark),
not HOSTCC_MODE (0x3c00). TG3 v6.12 tg3_setup_rxbd_thresholds
programs standard/jumbo low watermarks for its 57765_PLUS class
(using its cache sizes 128/64); OpenBSD BGE bge_blockinit programs
4/4 for BGE_IS_5717_PLUS, including its BCM57765/57785 ASIC family.
Neither reference demands an echo from these watermark writes.
Retain the existing BGE conservative threshold 8 and requested
low watermarks 4/4. Accept only exact 4 or zero for these two
non-address registers on the observed 57785100 B0 revision;
A0 remains strict. The companion jumbo LWM is a scoped analogous
compatibility case, not a separate physical observation. Jumbo is
disabled, and any other value, unreadable register or lost guard
still fails. This does not assert that the register is absent.
The active standard replenish threshold remains exact, and all
three fields are checked again before PCI bus mastering.

TG3 tg3_reset_hw and BGE bge_blockinit explicitly disable the
host coalescer before configuring it. After the existing idle
gate, write and verify disabled mode, configure documented
5705+ coalescing tick/frame settings, set the exact host status
DMA address, then stage the 32-byte legacy format while disabled.
Keep legacy statistics DMA and obsolete interrupt-tick fields
unconfigured. Reverify all coalescing values, status address
and format, ring addresses and mailbox state before enabling BME.
Retain the BGE normal-MTU, non-offload MAC/WDMA/RDMA/queue order;
TG3 uses extra optional attention/offload controls not required
by BGE's basic configuration. Add documented RX BD initiator
RCB attention (0x2c04 bit 2), RX data/BD initiator invalid-ring
size (0x2404 bit 4), and RX BD completion error (0x3004 bit 2)
checks after engine start before MAC TX/RX/attach and during live
MMIO checks. No new DMA addresses or relaxed engine enable,
ownership, firmware, allocation, bus mastering or status gates.
Preserve primary failure register/value before rollback.

Regression: B0 standard 0x2d00 zero fixture, companion zero/echo
combinations, A0 zero refusal, nonmatching and unreadable values;
revalidate active threshold, both scoped LWMs and all six HC
parameters against drift; require HC disabled before status
address installation; inject each new queue attention before
producer publication. Original build 55 through 61 physical
fixtures and guard tests retained. Controller startup and real
wire traffic remain to be validated on the physical Acer.

### Build 63: BCM57785 B0 MAC backoff seed and downstream checks

Build 62 passed physical RCB, RX replenish and host status/mailbox
staging, then refused at MAC ADDRESS AND CLASSIFIER: 0x0438 read
back 0x003f, PCI BME off. Linux TG3 v6.12 __tg3_set_mac_addr
and OpenBSD BGE bge_blockinit define this register as the transmit
collision-backoff seed, both use a 10-bit mask and the sum of the
MAC octets, and neither checks exact echo. Normal programming
is retained. For BCM57785100 B0 only, if the first guarded
write returns exactly 0x3f instead of the requested seed, retry
once with the legal seed 0x3f and require an exact readback.
A0 remains strict; no acceptance of other readbacks, all-ones
MMIO, ownership loss or failed retry. No assumption that the
hardware implements only six bits. Seed selection is not a DMA
address and affects collision backoff (not gigabit full duplex).
The hardware fixture uses a synthetic MAC to produce a non-0x3f
seed; the actual laptop MAC/initial requested seed is not known.

Downstream MAC/classifier audit: BGE and TG3 agree on normal
MTU/slot/IPG, default receive class, receive-list configuration,
host-coalescer and MAC DMA before WDMA/RDMA, and subsequent queue
and TX/RX enables. Retain BGE's 1518-byte non-jumbo geometry,
0x2620 TX lengths, receive class 8, list config 0x181, receive/send
stats masks and controls, 0x504 value 1 for 57765-class. TG3 uses
different stats enable policy and optional attention/offload bits;
retain BGE basic configuration and no legacy statistics DMA,
RSS/jumbo/APE/interrupt/offload enable. No unsupported MAC register
mismatch is silently ignored. Separate diagnostics for station
address, backoff, classifier and final MAC configuration. Reread
all those settings (including the resolved seed) before BME, after
the existing ring/status proof. No host address or ring guard is
relaxed.

The reference drivers settle the MAC/DMA control writes before
advancing. For host coalescing, RX placement, MAC DMA, queue and
MAC TX/RX controls, flush posted writes and delay before exact
readback; allow bounded polling only when the sole difference
is the requested enable bit not yet set. Reset, unexpected
control bits, all-ones reads, missing enable at deadline and
lost ownership fail closed. Retain the existing DMA-specific
WDMA/RDMA masks and status checks. Check the documented TX BD
selector/initiator error and RX list map-out-of-range status
before producer publication and live, in addition to previous RX
queue attentions. Live MAC TX/RX modes also verify documented
controls rather than just enable/reset. No new DMA destination
or BME/rollback relaxation. Primary register/value is recorded
before shutdown as before.

Regression: exact physical 0x438=0x3f B0 fixture, legal retry
echo, normal ten-bit echo, A0 refusal, failed retry, other and
all-ones readbacks, final MAC drift, delayed/stuck queue enable,
unexpected controls, and TX/classifier queue attentions before
publication. Earlier physical fixtures and safety tests retained.
Physical completion and wire packet traffic remain unverified.

### Build 64: field-aware seed and optional statistics readbacks

Build 63 physically stopped at MAC BACKOFF SEED 0x0438, observed
0x03bc, BME off; Build 62 observed 0x003f at the same register.
Both are within TG3/BGE's documented TX backoff seed field
(mask 0x000003ff). TG3 v6.12 __tg3_set_mac_addr and OpenBSD BGE
bge_blockinit write the MAC-octet sum without requiring an echo.
These observations invalidate the fixed 0x003f retry; they do
not by themselves establish the silicon's update mechanism.
For both supported ASIC revisions, write the original ten-bit
MAC-derived seed once under the existing BME-off ownership
guard, require a successful read of a value wholly within the
ten-bit field and recheck that range before bus mastering.
Do not require equality between observations or rewrite the
readback as a seed. Reject upper bits, all-ones, failed access,
lost ownership or failed write. This changes a collision-backoff
parameter only, not addresses, descriptor or DMA controls.

Audit of the remaining MAC/DMA readback gates: BGE selects
0x007bffff for RX-list and send-data statistics; TG3 selects
0xffffff for send and on 5750+ preserves receive selection
while clearing DACK_FIX (bit 18). Both omit echo comparisons.
Retain BGE requests for the two local optional counter-selection
registers 0x2018 and 0x0c0c; accept only a subset of requested
bits, never unexpected enabled bits (including DACK_FIX).
This allows unavailable optional counters but does not modify
statistics engine controls, DMA address or coalescing fields.
The driver does not consume these optional hardware counters;
packet counters and descriptor validation are unchanged. Both
selection masks are checked again before BME. This is a
reference-based compatibility precaution, not an observed
physical statistics-register failure.

All other MAC configuration (station address, MTU, timing,
default class, list configuration, statistics controls, frame
watermark), host coalescer parameters, RCBs, DMA base addresses,
unused ring disable/zero, mailbox indices, engine enable/reset,
mode and attention/status gates stay strict under the existing
policies. The pre-master ownership, BMAN/FTQ, arena and queue
idle proof, bounded settle, WDMA/RDMA masks, and live quarantine
checks remain unchanged. No new permissive general register
helper, no change to host DMA destinations or rollback order.
Keep primary failure register/value and phase before shutdown.

Regression: every one of the 1024 valid seeds at initial and
pre-BME verification, with distinct subsequent values, for A0
and B0 (2048 complete modeled start/stop cycles); named 0x003f
and 0x03bc observations, a single MAC-derived write, upper-bit/
all-ones/failed-read/failed-write/lost-guard refusal at the
appropriate phase. Optional statistics counter subset at both
checks, unexpected bit/DACK and unreadable refusal; original
RCB/descriptor/engine fault and drift tests retained. The
physical MAC and requested seed are not known; the model uses
a synthetic MAC. Physical initialization and real traffic still
require the Acer test.

### BCM57785 Build 65 — queue mode verification

Physical Build 64 B0 (ASIC 0x57785100) reports 0x1800=0x12
at QUEUE ENGINES. Linux TG3 v6.12 tg3.h SNDBDI_MODE and
OpenBSD BGE if_bgereg.h BGE_SBDI_MODE identify 0x1800 as send
buffer-descriptor initiator (not RX data/BD initiator, 0x2400).
Both define reset 1, enable 2, attention 4; TG3 additionally
defines multi-TXQ 0x20. Neither defines bit 0x10 at 0x1800
or requires identical full-word echo. Its silicon meaning
remains unknown. Retain the enable-only write and allow only
0x10 as a B0-only observed readback difference, including
bounded enable settling and shutdown. Never write this bit.
Retain send descriptor error status 0x1804 bit 2 and all
RCB, BME, DMA status, ownership and mailbox gates.

TG3/BGE audit: send data initiator 0x0c00, send completion
0x1000, send BD selector 0x1400, send BD completion 0x1c00,
RX list placement 0x2000, RX data/BD initiator 0x2400,
RX data completion 0x2800, RX BD initiator 0x2c00,
RX BD completion 0x3000 and host coalescer 0x3c00 have
distinct controls. In particular 0x2400 bit 0x10 controls
invalid ring size attention. Do not apply the 0x1800 mask
elsewhere. BGE's queue enable order is retained, with host
coalescing and RX placement before DMA, MAC TX/RX and
producer publication last. Live verification now uses the
same queue mode policy as start, including single-queue and
legacy status settings. On rollback, BME is disabled first,
queue modes are cleared without replaying unclassified bits,
and stop readbacks are bounded; preserve primary diagnostics.

Model fixtures cover exact 0x12/0x10 B0 enable/disable,
enable lag/stuck, A0 refusal, reset/attention/multi-TXQ
and unrelated bits, unreadable modes, every single-bit
difference for all queue modes on A0 and B0, receive
engine incompatibilities, send initiator error status,
live drift/quarantine and stuck stop. Successful model TX/RX
does not establish physical DMA or wire traffic.

### Build 66: packet path and host-stack readiness

Physical Build 65: BCM57785 B0 DMA online at 1000 Mbps, TX producer
4 / TX hardware consumer 4, RX completion consumer 0, DHCP no lease,
safe shutdown. This establishes descriptor consumption, not Ethernet
wire transmission. Preserve all of Build 65's reset, PHY, ownership,
queue mode, DMA addresses, status and shutdown guards.

Audit: Linux TG3 v6.12 (tg3_init_rings, tg3_reset_hw, tg3_rx,
__tg3_set_rx_mode, tg3_periodic_fetch_stats, tg3.h) and OpenBSD BGE
(bge_newbuf_std, bge_blockinit, bge_init, bge_iff, if_bgereg.h).
Reference register facts only for new changes; existing OpenBSD
attribution/licenses retained. Two definite initialization differences:
the host stack ready bit GRC_MODE[16] was not set, and standard RX
offers omitted the END flag (both references set it, respectively
before or after engine setup and on every single-buffer receive
descriptor). Assert HOST_STACKUP under the existing pre-BME guard
after successful RCB/MAC verification, exact readback, verify live,
clear during BME-off rollback. Do not enable APE, interrupt delivery,
offloads or promiscuous mode. Adopt TG3's 1536-byte standard receive
DMA limit in both the BCM57765-class RCB and every RX descriptor,
while keeping the allocated 2048-byte buffers, MTU, FCS trimming and
generation/address checks unchanged. These are source-verified
differences, not proof that any one caused the physical no-lease.

TX frame byte/word swap (0x34), descriptor length/end/coalesce
flags and network byte-order payload, standard producer and return
consumer low-dword mailboxes, 32-byte coalescing layout and bounded
producer increments match the reference layouts; retain them.
Station/broadcast reception needs no promiscuous or multicast-all
mode. Explicitly clear the four multicast hashes and disable rules
0, 1, 4..7 (TG3 5705+; do not touch reserved rules 2/3).
Keep default class 0x08, unicast address, VLAN policy and frame limit.
Neither reference requires changing the working TX/RX mode enable
or WDMA/RDMA controls for this symptom.

Before DHCP, read-to-clear MAC counters as in the reference
statistics routines; at close, take one final guarded, ordered
status snapshot and sample MAC TX/RX unicast and broadcast,
RX FCS, no-buffer and discard counters. Unreadable or unavailable
counters are identified, never converted to zero. Counters are
diagnostic and not DMA safety predicates. Report RX standard
producer, hardware consumer, return producer/consumer, delivered
and dropped completions in addition to the existing TX indexes.
Counter sampling makes no new DMA publication. Physical MAC
counters are not a substitute for an independent network capture.

Regression: exact 4/4/0 observation with no RX completion, every
initial posted descriptor END/1536/arena layout, valid and
errored receive completions, final polling counters, stack-ready
write refusal with BME still off, stale classifier/hash reset,
post-stop stack flag clear, counter validity and unavailable reads.
The existing actual lwIP DHCP exchange over RAM-only descriptor
transport also checks broadcast TX MAC and the changed RX offer
format. Real wire packet transmission, receive and lease still
require the Acer hardware test.

### Build 67: persistent guarded Ethernet and native network services

Physical Build 66 (Acer, BCM57785 B0): 1000 Mbps, DHCP 192.168.0.123,
gateway 192.168.0.1, 8 TX / 7 RX, zero RX errors/drops, clean DMA shutdown.
Build 67 retains the proven reset, firmware, RCB, ring and live DMA checks.
BCMNET now keeps a successful DHCP session attached. The kernel pumps
bounded Ethernet RX and lwIP timers during both shell idle and desktop
operation. The existing 60-second ownership interval is renewed only
after the full live guard passes; a stale interval or failure disconnects.
The dedicated BCM MMIO mapping is separated from temporary MMIO mappings;
overlapping temporary map requests are refused. On explicit NETDOWN or
HALT, stop the protocol stack and isolate PCI DMA using the existing
shutdown sequence. Panic attempts PCI bus-master isolation without delay
or releasing the pinned arena. Restarting the physical controller after
disconnect still requires reboot; the existing one-claim policy is retained.
The polling model is cooperative, not a real-time driver: a synchronous
storage command can postpone servicing and cause the stale guard to fail
closed when control returns.

    BCMNET
    IPCONFIG
    NETSTAT
    PING 192.168.0.1
    PING 1.1.1.1
    DNS example.com
    TCPCONNECT example.com 443
    DESKTOP
    NETDOWN

IPCONFIG reports DHCP address, mask, gateway and DNS. NETSTAT adds live
software descriptor/packet counters; read-to-clear hardware MAC counters
are sampled at disconnect, not consumed by NETSTAT. PING uses one
checksum-validated ICMP echo with matching source, sequence and payload;
DNS uses the DHCP-configured lwIP resolver; TCPCONNECT checks TCP SYN-ACK
reachability and releases the diagnostic PCB. All are bounded to eight
seconds at the shell and user initiated. The desktop System overview
shows lease state and address, and wide taskbars show the state. A DHCP
lease does not by itself prove Internet connectivity; external probes
must be tested on the physical machine. No automatic Internet traffic
beyond necessary Ethernet/DHCP operations is initiated.

Regression coverage: existing BCM ring, reset, register and ownership
fixtures; isolated peer generates real DHCP, ARP, DNS, ICMP and TCP
responses; lease remains active beyond 60 seconds of simulated protocol
time; timeout and disconnect refusal; desktop state and offline shell
commands. The native service boundary is a foundation for future
applications but not a POSIX or Chromium sockets ABI, HTTP/TLS, browser
sandbox, or user-process implementation. No Helium executable is included.

### Build 68: native application transports and bounded HTTP download

Physical Build 67: Acer BCM57785 B0, gigabit DHCP 192.168.0.123,
gateway 192.168.0.1, external ICMP/DNS and TCP port 443 to ebay.com,
21 TX completions, 18 RX delivered, zero drops/FCS errors, safe shutdown.
Build 68 preserves the proven first-open BCM initialization and DMA guards.

Native application API in network.h: one bounded IPv4 TCP byte stream or
connected UDP datagram endpoint, explicit open/send/read/status/close,
TCP backpressure and receive-window accounting, one UDP datagram with
source/port checks, timeout and lease-loss teardown. No POSIX sockets,
user-mode ABI, task isolation or TLS credentials. The compatibility BIO
adapter implements Mbed TLS's nonblocking send/recv return conventions
(WANT_READ, WANT_WRITE, EOF and errors) and rejects stale session handles.
Public callback contract reference: Mbed TLS 3.6.4,
https://github.com/Mbed-TLS/mbedtls/blob/mbedtls-3.6.4/include/mbedtls/ssl.h
(Mbed TLS upstream is Apache-2.0 OR GPL-2.0-or-later; no cryptographic
implementation or upstream source file is copied into this change).
The cryptographic provider, securely seeded DRBG, trusted CA store,
certificate/hostname validation, and validated wall clock are NOT
integrated. HTTPSGET explicitly refuses and never falls back to plaintext.
A future provider must install the BIO callbacks and perform mandatory
certificate and hostname verification; no insecure verification mode.

    BCMNET
    HTTPGET example.com /
    HTTPREAD
    UDPSEND 192.168.0.1 7 hello
    HTTPSGET example.com /
    NETDOWN
    BCMNET

HTTPGET performs a real HTTP/1.0 GET on port 80 using DNS and native TCP.
The response body stays in RAM (max 16 KiB, headers max 2 KiB); HTTPREAD
prints a sanitized 512-byte preview. No implicit disk writes, credentials,
redirects, compression, chunking or HTML rendering. Only status 200 with
exact Content-Length or close-delimited body is accepted. HTTP is not
HTTPS and example.com may redirect; a plain HTTP test server on the LAN
can serve a small uncompressed file. UDPSEND sends one printable token
and waits for a reply; UDP port 7 echo is optional and many routers do not
provide it.

NETDOWN can authorize up to two additional hardware opens per boot ONLY
after an explicitly requested clean disconnect, verified healthy/drained
TX ring, successful engine stop, BME-off readback, unchanged ownership,
idle DMA and no pending PCIe transaction. A fresh pinned low-memory DMA
arena is allocated for every reconnect; old arenas remain quarantined
and are never freed/reused. Reopen consumes authorization before any
hardware action and re-enters the existing complete reset, firmware and
DMA-readback path; failed/implicit shutdown or restart requires reboot.
This is guarded and register-model tested, not yet verified on the Acer.

AR9287: WIFISCAN builds a passive survey candidate plan only from an
already validated EEPROM snapshot cached during this boot (no repeat
EEPROM/PCI diagnostics or new hardware access). Candidate channel centres
are constrained by calibration pier coverage. These are NOT permitted
channels or a live scan: the platform radio state, regulatory policy,
channel programming and isolated RX executor are not verified. No radio
writes, DMA, association or wireless TX. Existing beacon/FCS and board
fixtures remain intact; the survey planner has a separate regression.

Regression coverage: exact TCP/UDP payloads via lwIP and RAM peer,
nonblocking BIO semantics and stale handle, actual HTTP GET response,
strict length/framing/redirect/compression/truncation handling, lease
and timeout behavior; all prior DMA safety tests and reconnect gate
truth table, passive survey planning and offline command refusal.

### Build 69 — AR9287 receive-control executor (model only)

Added a finite receive-only register sequencer using the AR9002 offsets
and bit meanings in OpenBSD athnreg.h, athn.c and ar5008.c (see OpenBSD
notices). No physical backend is registered, and WIFISCAN remains an
offline plan. No PCI/MMIO or RF writes are added to the running kernel.
The future backend must freshly verify the exact device, exclusive
ownership, D0, interrupt isolation, calibrated 20 MHz PHY, regulatory
permission and platform radio state, including lack of autonomous TX;
it must also prove exclusive pinned coherent DMA mappings and provide
independent PCI bus-master readback and DMA-drain checks.

The sequencer refuses active RX/TX, queued frames, TX descriptor
pointers, timers, byte-swapping, interrupts or dangerous diagnostic
modes. It blocks PCU receive, disables automatic ACK/CTS and crypto,
stages a beacon/broadcast filter, 128-byte DMA burst and validated
descriptor pointer, then allows DMA only through the guarded backend.
The dwell is bounded, with continuous guard and TX-state checks.
RX is blocked and the engine stopped before disabling bus mastering,
draining DMA and publishing validated beacon results. Failure retains
the original phase/register readback and quarantines the arena; PCI
isolation alone is not proof of engine shutdown. No TX or association.

The host-side register model exercises 16 success/refusal cases:
valid beacon completion, RF/arena denial, endian mismatch, pending TX,
timer, stale completion, ACK bit or RXDP readback failure, partial
bus-master enable failure, RF/ownership loss, stuck RX stop, stuck
drain, corrupt descriptor, isolation failure and unexpected live TX.
These are synthetic tests, not evidence of actual RF reception.
Physical channel/PHY initialization, calibration, regulatory policy,
radio switch integration, a verified MMIO/DMA backend, association
and WPA authentication remain outstanding. BCM57785 Ethernet code is
unchanged. No repeated PCI enumeration or EEPROM diagnostics required.

### Build 70 — Ninja Web and Helium port dependency audit

The previously uploaded archive named `0.23.2 source code.zip` is
Helium (imputnet-helium-3a97b38, Git archive commit
3a97b388de678b2e0f4f818dbbeb4f477a46b93e; SHA-256
5a7422a649e7d27fce7b18233bba90bb1c54f6330284f4311163e10fc6b36bb6).
Its chromium_version.txt pins Chromium 159.0.8154.107. Inspection of
CONTRIBUTING.md, downloads.ini, deps.ini, flags.gn and the licenses
confirms that this is the cross-platform patch/resource/tooling repo,
NOT the complete Chromium build tree or a platform distribution.
The base Chromium tarball, platform build environment and additional
assets/dependencies are separately retrieved. The top-level Helium
license is GPLv3, with separate BSD-3-Clause ungoogled-chromium and
other dependency notices. No Helium source, branding or non-free assets
are copied into Ninja-OS; the new browser reader is independent code.

Actual native browser: start a working Ethernet session with BCMNET
in the shell, then DESKTOP. Open WEB BROWSER (F12, icon or Start item 6).
Enter an explicit `http://host/path` on port 80 and press Enter or GO.
Use Up/Down to scroll, Backspace to edit, STOP to cancel, F5 to close.
The current browser is an ASCII text reader for small HTTP/1.0 or 1.1
200 responses using the existing strict RAM HTTP transport. It accepts
explicit text/plain or text/html content types, extracts inert text
from basic markup, skips scripts/styles/embedded objects, and bounds
the download at 16 KiB and text at 8 KiB. It has no scripting,
external resources, CSS, forms, clickable links, cookies, persistent
history, downloads to disk, credentials, automatic redirects or TLS.
HTTP is plaintext; HTTPS and all other schemes are refused rather than
downgraded. Cancellation, window close and desktop exit cancel only the
browser's in-flight HTTP request; they do not disconnect Ethernet.
Network callbacks remain in the existing serialized pump; no driver
initialization, DMA safety, or Wi-Fi code was changed.

Full Helium requires a separate platform port: supported C/C++ runtime
and user-process ABI, threads/synchronization, timers, virtual memory
and shared memory/IPC, sandbox/process permissions, filesystem/syscall
and socket compatibility, graphics/compositing/fonts/input, certificate
trust and verified wall clock, CSPRNG and TLS, plus platform packaging
and the pinned Chromium/V8/Blink/Skia dependency tree. The prototype is
NOT a Helium/Chromium build and cannot open modern HTTPS sites.

Tests cover URL parsing and injection refusal, text media type policy,
malformed and oversized pages, script suppression, scrolling, native
desktop address entry and cancellation, and real HTTP headers/body
over lwIP in the RAM peer. The BIOS/UEFI QEMU desktop test exercises
physical-keyboard scan-code punctuation, offline navigation and HTTPS
refusal. Physical Acer browser networking has not yet been verified.

### Build 71 — AR9287 revision 2 channel and PHY calibration model

Target the physical Acer's AR9287 1.2 (SREV 0x001812ff). The candidate
channel planner computes the 2.4 GHz HT20 fractional synthesizer word
and OFDM normal/short-GI timing coefficients only for channels 1–13
within the validated EEPROM calibration range. Channel 14, additional
revisions, HT40 and other bands are deliberately not covered. WIFISCAN
can show the candidate synthesizer value without touching hardware.
For example, channel 6 (2437 MHz) uses SYNTH low 30 bits 0x30a27777,
TIMING3 masked value 0xa8146000 and HALFGI masked value 0x0004ba23.
The top SYNTH bits and unrelated timing bits are preserved.

The new receiver PHY executor is **model only**, layered after a future
verified cold reset/PLL/INI/board/spur configuration and before the
existing RX DMA executor. It requires fresh exclusive ownership, exact
revision, D0, BME off, interrupt and DMA isolation, platform radio and
regulatory authorization, no autonomous TX, and a prepared active
baseband with RX blocked and ACK/CTS disabled. Preflight verifies mode,
chain mask, queue pointers/pending frames, timers, RF-bus and idle
calibration state. It requests the RF bus, waits for grant, programs
normal CCK FIR and synthesizer, waits measured settling time, releases
and checks the grant, writes OFDM slopes, and starts bounded AGC,
initial noise-floor and single-sample IQ calibration. AR9287 revision
2 does not toggle legacy ADC power-down (verified against Linux).
Measured NF outside the conservative -127..-97 dBm reference range
is refused; invalid IQ denominators are refused. IQ corrections are
masked and applied only after valid measurements. Self-clearing starts
must be observed before completion; an ignored or unobservable fast
trigger is not accepted as success. RF-bus release on failure is
attempted only while ownership remains valid; primary diagnostics
survive, BME isolation is independently checked and the session
quarantined. No PHY failure publishes partial calibrated results.

References (register meanings and algorithms, not copied Linux code):
* OpenBSD ar9280.c, blob 60f8eb9ad02a235af218632d6234a0990f22a287
  (ISC notices already retained; ar9287 uses ar9280_set_synth).
* OpenBSD ar5008.c, blob eeadd6eb20daf5f3d94eb51e6025e05e7524ff0b,
  athn.c, blob ea15ca9618cb1108d916da8f7f4ae848152b9d79.
* Linux v6.12 ath9k ar9002_phy.c, blob
  23ac6b7c2cbd025360abb49cbafd9f6c0d055b91,
  ar9002_calib.c, blob c8b3f3aaa45bc6bbb9faf4d0445e3a6b60de15eb,
  and ar9002_phy.h, blob 2b58245f774a64cb13396a5a661195cc9bc0af61.

The model covers exact channel words across the 13-channel range,
native/swapped ROM and refusal outside calibration coverage, and 23
success/failure cases for RF grant/request/release, synth readback,
idle/ownership guards, ignored/stalled AGC/NF/IQ triggers, invalid
measurements and isolation. The previous 16 RX control regression cases,
Ethernet and browser tests are unchanged. These are not physical RF
test results. No live PCI/MMIO backend is wired; no RF, TX or DMA is
enabled by WIFISCAN. Remaining: guarded cold PHY initialization and
spur/PLL proof, NF loading/history and hardware calibration validation,
platform RF and regulatory policy, isolated hardware RX integration,
real scanning, association, WPA2 and wireless networking.

### Build 72: desktop Wi-Fi panel foundation

The native desktop has a separate Wi-Fi tray icon next to the clock,
also accessible through Start / W. The panel exposes the existing
same-boot PCI inventory and cached AR9287 EEPROM/radio snapshot, with
the count of calibration-covered candidate channels (not regulatory
authorization). It does not repeat PCI enumeration or EEPROM reads.
The Scan button currently refuses live work explicitly: no physical
scan backend is registered, no RF or DMA is enabled, and no synthetic
network names are shown at runtime.

A bounded result view is ready to accept completed driver survey
snapshots, with SSID, channel, raw RSSI and privacy/RSN/WPA indicators,
hidden SSID handling and scrolling. Invalid metadata is rejected;
non-result states clear old results. This is a network list foundation,
not association or credential support. Keyboard and mouse controls,
the existing Ethernet status, browser, and desktop window behavior
are retained. Synthetic AP fixtures are used only in host tests.
The desktop boot smoke checks the panel and explicit scan refusal.

Next: connect a guarded cold PHY setup and verified passive RX
backend to real multi-channel results, then association, WPA2 and
wireless IP networking. Physical validation remains necessary.

### Build 73: automatic network preparation and survey publication model

Build 72 physical Acer results: AR9287 detected, board calibration
successfully cached with 13 candidate channels, BCM57785 DHCP leased,
and the native desktop browser fetched and rendered the public HTTP
example.com response. All 16 Build 72 CI jobs passed. No live wireless
scan was performed.

On first desktop entry, a unique exact BCM57785 14e4:16b5 Ethernet
endpoint in a complete cached PCI inventory can request the existing
guarded initialization. Hardware setup is synchronous and bounded;
DHCP runs through the existing desktop poll loop. A manual BCMNET or
NETDOWN consumes the automatic startup opportunity for the boot;
failure is not retried automatically. The driver still controls
isolation, reset, DMA, and explicit reconnect authorization. Boot
with the cable attached for this physical test. No generic NIC
autostart or hotplug retry is introduced.

The Wi-Fi panel's explicit Scan request can now prepare the AR9287
168c:002e calibration once via the existing guarded WIFIROM path when
no current-boot snapshot is cached. No new PCI enumeration, EEPROM
writes, or RF/DMA operations are authorized; the driver's established
handover/wake and EEPROM-read guards remain mandatory. The old shell
commands are available and a valid cached ROM is reused. A failed
automatic preparation is not repeated and the panel reports refusal.

The new multi-channel survey publication model accepts only a mask
provided by a future independently verified regulatory policy,
limited to calibration-covered channels. Each selected channel must
report successful same-channel PHY and RX completion with isolation,
RF-bus release, verified RX stop and no quarantine; a refusal,
duplicate, malformed entry or partial survey cannot be published.
The Acer 13-channel shape, explicit mask restrictions, empty result,
invalid metadata and failed PHY/RX trace fixtures run in host tests.
The model is NOT a physical scan backend and cannot itself certify
hardware ownership, RF permission, fresh DMA arenas or final shutdown.
Remaining live work: cold PHY reset, PLL/INI/board/spur configuration,
platform switch and regulatory policy, isolated passive RX and actual
scan result integration, authentication and wireless IP. HTTPS and
Helium remain separate work.

### Build 74: live inactive MAC reset and clock preparation

Build 73 physical Acer photo shows Ethernet leased and Wi-Fi board
calibration cached with 13 candidate channels; all 16 CI jobs passed.
The next explicit desktop Scan request now attempts a **new physical
inactive MAC/PLL preparation stage** once per boot, after calibration,
only on the uniquely identified AR9287 1.2 / SREV 0x001812ff and Acer
subsystem 0xe034105b. No second EEPROM read or PCI enumeration is needed.
The cached switch reading is not authorization: fresh idle-state GPIO
sampling must report ON before and after the preparation. No PHY activation,
channel tuning, autonomous transmission, receive DMA or association is
permitted by this stage.

The live PCI bridge revalidates identity, class/BAR/command, D0,
MSI/MSI-X and pending transactions, requires BME already off, and
verifies PCI INTx disable with a command-only write if needed. It uses
the existing UC temporary mapping with writable AHB/RTC pages only.
The independent reset executor verifies idle and RTC ON, rejects host
interface timeout cause or already asserted reset, forces wake,
asserts AHB and MAC warm reset, waits at least 100 us (PIT-backed
longer delay on hardware), releases reset, programs and verifies
2.4 GHz PLL value 0x142c and derived clock, and checks final idle and
isolation. Refused or unobservable reset readbacks fail closed;
no MMIO cleanup on guard loss, no new DMA authorized, no retry.
The desktop shows either MAC RESET / PLL VERIFIED with PHY inactive,
or numeric phase, register and observation for the first refusal.
Physical success of this new stage is not assumed.

Upstream review corrected the previously offline INI table order:
OpenBSD ar5008_hw_init specifies modal, RX gain, TX gain, common;
the plan now includes the 45 TX gain pairs, 711 total. These are data
only and are not written to hardware by Build 74. The same ISC copyright
notice and license are retained in ar9287-ini-data.h. The upstream
high PHY register range (including 0xc968) requires separately guarded
mapping before actual INI programming; no extra writable pages opened.
The next prerequisites are a verified INI/board executor, spur and
power-calibration handling, PCU RX disable/no-autonomous-TX proof,
platform/regulatory policy, PHY calibration and actual passive RX DMA.
No completed live scan is claimed.

Reference versions verified by blob SHA:
- OpenBSD sys/dev/ic/athn.c ea15ca9618cb1108d916da8f7f4ae848152b9d79
  (athn_reset, athn_init_pll).
- OpenBSD sys/dev/ic/ar5008.c eeadd6eb20daf5f3d94eb51e6025e05e7524ff0b
  (ar5008_hw_init).
- OpenBSD sys/dev/ic/ar9287.c ad2082cd3f753142c5e568e4d220f929a50bad15
  and ar9287reg.h bd683eaf2b26620d646346a8b1b30af2e51a9ba2
  (AR9287 gain tables and setup; ISC notice retained).
- Linux v6.12 ath9k hw.c c3a6368bfc68abd3f04a907b02445f5e1cd11456
  and reg.h 9f5b8a538071158fb2186408a4bb89411c38f86e (reset register
  semantics and delay cross-check; no Linux code copied).

Host register model exercises one success and 13 refusal cases:
wrong SREV, active/ownership/timeout, ignored wake/AHB/reset clocks,
stalled release, lost guard, failed final idle or isolation.
Host desktop render tests show the new ready/refusal states, and QEMU
smoke refuses physical setup when the corresponding endpoint is absent.

### Build 75: inactive AR9287 INI and EEPROM board staging executor

Build 74 physical Acer confirmed MAC reset / PLL verified, PHY inactive,
13 candidate channels, Ethernet leased. Do not repeat physical tests
until the consolidated hardware-test ISO is ready.

Added a model-tested, isolated 2G20 executor for the 711 existing OpenBSD
INI words, preserving modal/RX gain/TX gain/common order. It preserves
receive blocking and no ACK/CTS, masks async/sync interrupts, disables
timer and self-generation masks, and suppresses calibration triggers
during staging. It performs ordered analog settling, HT20 and chain
setup and masked EEPROM board-word application, then verifies critical
inactive-state readbacks. Every access is guarded, and failure preserves
the first register/phase/index and independently verifies PCI isolation.
The upstream HWWAR1/HWWAR2 PCU workaround is applied. Reject unsupported
revision, invalid board data or unverified reset/PLL. Source references:
OpenBSD ar5008.c eeadd6eb20daf5f3d94eb51e6025e05e7524ff0b,
ar5008reg.h 817e90df478224963a7c2ce06e962846791dce11 and
athnreg.h a5dff33f5024b6a9ba139fc99ae343144a514b5f.
Existing ISC notices retained.

Native and byte-swapped board fixtures exercise 746 writes and every
possible write-position guard loss, ignored critical register writes,
wrong SREV, active PHY, delay refusal and invalid EEPROM data.
The physical backend is deliberately NOT registered: the extended
MMIO mapping, full board/power/spur setup and live RF/DMA authorization
remain prerequisites. No actual Wi-Fi RX, SSID detection, association
or HTTPS success is claimed. Existing Ethernet and HTTP paths unchanged.

### Build 76: physical inactive AR9287 INI bridge

Build 75 passed all 16 CI jobs. After a verified same-boot reset, a
desktop Scan request may now stage the AR9287 1.2/Acer INI and EEPROM
board settings on the exact physical device. No new PCI enumeration,
EEPROM read or separate physical test is required. The physical bridge
uses the exact successful reset token, rechecks BAR and subsystem,
PCI command, D0, interrupt isolation, pending traffic, RTC/PLL,
inactive PHY/TX/RX and RF-silent input direction/level on every access.
The extended temporary UC mapping covers 0xe000 bytes with writable
pages 0,1,4,7,8,9,A,B,C,D; every page and split entry is verified,
and the actual register writes are restricted to upstream table or
explicit board/initialization registers. No EEPROM aperture writes.
Preserve firmware-selected GPIO muxes 0x4060/0x4064 rather than replay
those two common-table values, preventing changes to platform radio
routing. The adjusted host model tests 744 writes and all write-position
ownership failures, exact register/page allowlist, ignored writes and
native/swapped board fixtures. QEMU tests the temporary page mapping
without accessing nonexistent PCI hardware; absent-device desktop
smoke must not attempt INI. Real hardware success remains unverified.
The desktop shows INI staging or first refusal phase/index/register.
No PHY activation, RF calibration, wireless DMA, SSID results or
association is authorized yet. The working Ethernet path is unchanged.
The remaining live-scan work is validated spur/power handling, PHY
activation/calibration, regulatory permission, a physically isolated
RX arena/backend and verified survey publication. Hold physical tests
until the consolidated ISO.

### Build 77: AR9287 cold radio activation and calibration probe

Build 76 passed all 16 CI jobs. Added cold receiver preparation, distinct
from the existing hot-channel RF-bus executor. The cold path requires
inactive PHY and a fresh authorized channel, calculates delta slope and
EEPROM modal spur mitigation, programs the 2G20 synthesizer and CCK FIR
before baseband activation, waits the reference 100us + RX delay, runs
AGC/filter, initial NF and IQ corrections, then verifies PHY deactivation
and PCI isolation before publishing a diagnostic snapshot. Cold snapshot
cannot be reused as proof of a live RX session. No hot-channel request
during cold synth setup. Clear stale pilot/channel/Viterbi masks when no
spur applies. Preserve the unusual negative-bin register packing shared
by OpenBSD and Linux. HT20 needs neither the HT40 ADC gain/DC corrections
nor AR9285/AR9271 PA calibration, as checked in Linux ar9002_calib.c.
No TX power programming or TX authorization; periodic noise-floor loading
and calibration history remain outstanding for operational receive.

Physical one-shot cold probe backend is implemented using the successful
INI same-boot token, exact PCI identity and mapping, fresh endpoint and
radio switch checks, PCU blocking, empty RX/TX descriptor pointers,
no autonomous TX and all IRQ/PCI DMA disabled. Register allowlist excludes
TX and DMA controls. It requires a separately verified board/regional
passive-channel mask, NOT the candidate-channel list. No desktop/shell
caller supplies such a policy yet, so this build will NOT activate RF
on the physical Acer by default. No claim of physical calibration,
beacons, Wi-Fi association or HTTPS. On guard loss quarantine, do not
perform unsafe MMIO cleanup, verify PCI isolation independently.

Tests include positive/negative/out-of-range and sentinel spur words,
byte-swapped EEPROM, stale-mask clearing, inactive tune/activation order,
AGC/NF/IQ success, activation/deactivation refusal, timeouts, blocked
TX/RX/IRQ prereqs, every write-position ownership loss, rejection of
deactivated snapshots for survey publication and existing hot-path
fixtures. Existing Ethernet/HTTP paths unchanged.

Audited source blob references (OpenBSD ISC material retains notice):
- OpenBSD athn.c ea15ca9618cb1108d916da8f7f4ae848152b9d79,
  ar9280.c 60f8eb9ad02a235af218632d6234a0990f22a287,
  ar9287reg.h bd683eaf2b26620d646346a8b1b30af2e51a9ba2.
- Linux v6.12 ar9002_calib.c c8b3f3aaa45bc6bbb9faf4d0445e3a6b60de15eb,
  ar9002_phy.c 23ac6b7c2cbd025360abb49cbafd9f6c0d055b91,
  ar5008_phy.c 7a45f5f628269825dc0575911f03d19efe233589;
  independent implementation, register semantics cross-checked.

### Build 78: physical one-channel passive RX DMA transaction

Build 77 passed all 16 CI jobs. Added an exact-Acer AR9287 physical
receive-only DMA backend with an atomic cold-calibrate / receive /
deactivate transaction. It requires the previous same-boot INI token
and a separately verified regional/board passive-channel mask. The
desktop does not yet supply such a mask, so no automatic RF/DMA is
authorized. Unlike the stopped cold diagnostic probe, the transaction
keeps calibration and receive in the same live session, then verifies
RXE stop, command-only BME clear, pending-transaction drain, descriptor
pointer/filter detachment and PHY deactivation before publishing.
Failure preserves stage traces and never publishes partial results.

Allocate one contiguous 33-page low-4-GiB arena: 32 finite 64-byte RX
descriptors on a private page and 32 independent 3872-byte buffers,
with guarded slack. Check PMM allocation ownership and actual identity
WB page-table mappings; explicit cache-line clean/invalidate of only
this arena before BME and after stop/drain. No recycling or freeing,
including failure (pinned for the boot). Check descriptor immutable
fields and padding; guard bytes detect overflow into page slack.
Allow RXDP only in the finite chain or terminal zero, no TX write
registers; enable BME only after blocked PCU, exact staged RXDP,
broadcast/beacon filter, 128-byte DMA burst, 512-byte RX FIFO threshold
and allocated arena. Verify identity and
command-only PCI write/readback; clear BME even on lost RF or MMIO
guard, provided exact PCI endpoint remains identifiable. No IOMMU
exists in this kernel; this is trusted-device/allocator isolation,
not arbitrary device containment. PCIe pending excludes posted writes:
RXE stop plus independent BME/pending checks and bounded PIT wait
before collection; the arena is retained regardless.

Physical listening uses ten bounded PIT waits (at least 100ms; nominal
100-200ms) and is single-channel, one attempt per boot. No physical
receive, networks discovered, multi-channel scanning, TX power,
association or HTTPS claimed. Regulatory policy, operational NF
handling and multi-channel orchestration remain to be integrated.
Keep existing Ethernet sessions and desktop unchanged.

Host tests cover complete cold/RX/stop session, rejected malformed
DMA, missing arena, BME enable/disable failure, guard loss, stuck RX
and failed PHY deactivation without publishing stale/partial output.
QEMU verifies actual DMA WB identity mapping and PMM allocated extent
without physical PCI accesses, alongside existing Ethernet/browser/
desktop suites. Upstream OpenBSD athn.c ea15ca9618cb1108d916da8f7f4ae848152b9d79
(athn_rx_start, athn_stop_rx_dma), ar5008.c
eeadd6eb20daf5f3d94eb51e6025e05e7524ff0b (ar5008_rx_enable),
and ar5008reg.h 817e90df478224963a7c2ce06e962846791dce11 (RX descriptor)
reference semantics checked; ISC notices retained.

### Build 79: automatic passive channel survey and desktop publication

The Acer Aspire 5750 physical build 44 reported regulatory pair
0x65/0x1f. Linux ath/regd_common.h identifies 0x65 as WOR5_ETSIC and
ath/regd.c ath_world_regdom_63_65 includes 2.4 GHz channels 1–13;
channels 12/13 are no-IR. Reference:
https://codebrowser.dev/linux/linux/drivers/net/wireless/ath/regd.c.html
and https://wireless.docs.kernel.org/en/latest/en/users/drivers/ath.html.
Independent exact-profile receive-only policy, intersected with validated
calibration coverage. No country inference, channel 14, 5 GHz, active
probes, ACKs, association, TX power or any TX authorisation. Unknown
profiles refuse. Preserve live RF switch, PCI, MAC/PHY, DMA and IRQ gates.

Explicit desktop Scan stages the existing same-boot calibration/reset/INI
once, then starts a single campaign. Advance one authorised channel per
main-loop iteration and service existing Ethernet/browser between channels.
Each cold tune/calibration/listen/stop transaction has fresh low memory
(33 pages per channel; at most 429 pages / 1716 KiB pinned for the boot).
All arenas remain pinned even after success; no reuse. Each channel
listens for 15 bounded PIT waits (>=150 ms, nominal 150–300 ms excluding
calibration). Each step must prove RX stopped, BME off, descriptor pointer
detached and PHY inactive before continuing. Revoke the INI token at
completion, refusal or cancellation; reboot required to run a new survey.
Closing the panel/desktop cancels at the next channel boundary. Individual
channel time remains bounded by the existing 25-second PCI deadline;
UI/network service can pause during one channel. No IOMMU isolation.

Only after every authorized channel succeeds does the desktop display the
bounded, deduplicated BSSID/channel list (SSID, raw RSSI, channel and
security hints). Show completed/authorized channel count, useful failure
phase/register/observed values, and no stale/partial results. No beacons
received is not proof there are no networks. List capacity and finite
listen/dma budgets limit discovery. WIFISCAN reports passive mask and
completed survey counters; hardware scan initiation is via desktop only.

Host regression fixtures cover exact policy, 13 successive real model
PHY/RX sessions retaining register state using distinct DMA addresses,
failure at every channel, missing proof, policy change, cancellation,
no restart, and desktop progress/results. No physical RF/DMA or real
SSID discovery confirmed. Operational NF history/loading beyond initial
calibration still unverified; do not mistake CI for a working WLAN.

### Build 80: nearby Wi-Fi access-point display

Build 79 passed all 16 GitHub Actions jobs. The desktop now sorts its
copy of a completed isolated passive survey by strongest valid observed
RSSI, then channel/BSSID; raw signed-negative combined RSSI (including
0x80 invalid sentinel) is shown N/A, never promoted to a top result.
Keep the strongest valid sample per BSSID/channel across received
beacons. The relative four-bar thresholds are UI heuristics, not dBm,
calibrated signal quality or a link indication. Reference Linux ath9k
hw.h (ATH9K_RSSI_BAD) and common.c RSSI handling:
https://codebrowser.dev/linux/linux/drivers/net/wireless/ath/ath9k/hw.h.html
and https://codebrowser.dev/linux/linux/drivers/net/wireless/ath/ath9k/common.c.html.

Show distinct BSSID/channel rows, bounded ASCII-safe SSIDs (hidden
networks and non-printable bytes explicitly represented), channel, raw
RSSI, lock icon, and OPEN/PROTECTED/WPA/RSN/RSN+WPA advertisement hints.
Do not infer WPA2 or WPA3 or trusted authentication from RSN alone.
Arrow-key/button or mouse row selection reveals the exact BSSID,
without issuing association, TX, password prompt or connect action.
Show completed channel count, accepted/dropped beacon counters, visible
range and finite buffer/list limits. Count fully consumed RX chains as
possible discovery saturation; completed empty survey does not prove
no networks exist. Cached results remain per boot; a new scan requires
reboot. Cancel on hiding the scanning panel as well as explicit close.
Clear invalid or failed snapshots, never use fabricated networks in
the running OS. CI uploads synthetic host-rendered fixture screenshots
for visual regression (not a real wireless scan).

Host fixtures cover RSSI sentinel handling, strongest observation,
full receive chains, duplicate BSSID rejection, deterministic order,
malformed entries, keyboard/mouse selection, hidden/32-byte SSIDs,
scan cancellation and minimum 640x400 layout. No DMA or RF sequencing
or working Ethernet/HTTP path changed. Physical SSID reception,
operational NF loading, association and WPA remain unverified.

### Build 81: masked Wi-Fi password entry (format preview)

Selecting a named access point advertising RSN enables a password
dialog. RSN alone does not prove PSK support. Open, hidden and legacy
WPA-only entries cannot open this preview. The dialog displays the
selected SSID/BSSID, masks every typed character, and accepts 8–63
printable ASCII characters or exactly 64 hexadecimal digits for a
format check; a 65th character is rejected without silently truncating.
Reference: https://chromium.googlesource.com/chromiumos/third_party/hostap/+/master/wpa_supplicant/wpa_supplicant.conf

Use a disposable test password only. Checking the format does not
authenticate, derive a key, send a packet, associate, or save a secret.
The entry buffer is explicitly wiped after checking, cancellation,
panel closing, snapshot replacement, desktop exit and panic. Consumed
keyboard queue slots are cleared; leaving the modal discards queued
keys. Panic register dumps are suppressed while the modal is active.
This is not a guarantee against forensic recovery from RAM or
hardware buffers. Keyboard layout remains unchanged.

Host fixtures cover entry length boundaries, invalid hex, overflow,
backspace, equal-length masking, modal focus, network selection and
credential clearing. Synthetic screenshots are included in CI.
No change to wireless RF/DMA or Ethernet/HTTP paths is intended.
Actual hardware scanning, WPA authentication, key installation,
association and wireless IP connectivity are not confirmed.

### Build 82: WPA2-Personal authentication protocol foundation

Recognize a deliberately narrow RSN profile: single CCMP group and
pairwise ciphers, PSK AKM, no required protected management frames or
unsupported extensions. Other valid RSN advertisements remain visible
but unqualified. The password dialog displays the advertised profile,
not verified security or connection state.

Add an offline, one-shot supplicant protocol model with explicit
cryptographic provider callbacks: passphrase PBKDF2-HMAC-SHA1 (4096
iterations, 32-byte PMK) or a 64-digit hexadecimal PMK; ordered address
and nonce PTK derivation; strict RSN EAPOL-Key message 1 parsing and
message 2 construction with HMAC-SHA1-128; message 3 peer, nonce,
monotonic replay counter, encrypted-key-data framing and MIC checks.
Unexpected, replayed, malformed or provider-failed frames are terminal.
Wipe session secrets on failure, cancellation and even successful M3
MIC verification; do not export a connected state or attempt key
installation. Reference protocol semantics:
https://mail.w1.fi/wpa_supplicant/devel/wpa__common_8c.html
and https://www.w1.fi/wpa_supplicant/devel/wpa__common_8h_source.html.
Independent framing code, no copied hostap crypto.

Host regression tests use OpenSSL libcrypto only on the test host;
known PBKDF2 and independently generated Python HMAC/PTK/M2/M3
fixtures, every byte of M3 mutated, truncation, peer mismatch,
MIC-valid stale replay/nonce change, provider failures and erasure.
OpenSSL is not linked into the kernel. M3 ciphertext in the fixture is
synthetic; no AES unwrap or authenticated GTK yet. The protocol model
is compiled in the kernel but NOT called by the desktop, RX or TX.
The provided nonce is a test fixture, not kernel entropy. No retransmit,
PMKID, WPA3, enterprise, required PMF, mixed cipher negotiation or
rekey support. A real supplicant still needs reviewed kernel crypto,
CSPRNG, verified association and TX, authenticated key-data unwrap,
GTK and CCMP key lifecycle, M4, and controlled-port gating. Password UI
remains format-only: use disposable test values, not actual router
credentials. No alteration to passive radio/DMA authorization or the
working Ethernet transport.

### Build 83: wireless DHCP and application transport foundation

Add a restricted infrastructure station data adapter between the existing
lwIP Ethernet callback boundary and a future authenticated Wi-Fi backend.
Independent three-address non-QoS, unfragmented data framing maps station,
BSSID and destination/source addresses and uses RFC 1042 LLC/SNAP for IPv4
and ARP. Reject unsupported EtherTypes, QoS, fragmentation, four-address,
unprotected, wrong-peer and oversized frames. Reference:
https://codebrowser.dev/linux/linux/net/wireless/util.c.html
and https://codebrowser.dev/linux/linux/include/linux/ieee80211.h.html.

A transport MUST verify controlled-port authorization, installed CCMP keys
and association/key generation before and after I/O; the backend must
atomically enforce these on every call. TX staging bytes are NOT encrypted
frames and must never be submitted directly to hardware. RX callbacks may
only return normalized plaintext after verified CCMP integrity and replay
checks, not raw receiver DMA buffers. A protected frame-control bit alone
is never evidence of authentication. The Build 82 M3 MIC-only result does
not authorize this adapter. No physical Wi-Fi backend is provided.

Reuse the single lwIP session with exact context ownership; refuse a new
Wi-Fi session while Ethernet owns it. On failure, authorization loss,
generation change, explicit disconnect or DHCP timeout, clear lease and
transport state, abort pending applications, and stop only the owned
session. No automatic reconnect or fallback. Existing Ethernet code is
unchanged apart from the read-only context ownership query. DNS cache
and outstanding-query isolation across real network changes still need
review (the fixture uses a unique DNS name). IPv6, QoS, multicast key
handling, roaming and rekey are outside this restricted model.

Host test exercises the actual lwIP DHCP discover/offer/request/ack and
ARP through the adapter and a RAM-only AP fixture, plus real lwIP DNS,
ICMP, TCP port 443 probe, UDP payload, TCP data and HTTP response. Test
all Ethernet frame sizes 14–1514, malformed frame rejection, bounded
drop draining, unauthorized start, generation and authorization loss,
DHCP timeout, explicit stop and stale ownership against Ethernet.
The fixture's authorization is synthetic and its responses are local,
not internet servers. No on-air transmission, live DHCP, IP lease,
wireless browsing, HTTPS or hardware claim. Before enabling the adapter,
complete regulatory-gated TX, association, secure entropy and crypto,
WPA2 key installation/M4, CCMP data protection and hardware validation.

### Build 84: HTTPS transport with real TLS host validation

Add a bounded, explicit TLS-provider contract and HTTPS request controller.
The existing nonblocking TCP BIO adapter supplies wire bytes to a trusted
TLS provider. The HTTPS path selects TCP 443 after DNS, never retries via
HTTP/port 80, and only passes the GET to the provider after successful
handshake and peer-policy verification. Require DNS hostname, TLS 1.2 or
newer, verified certificate chain and hostname, trusted time and secure
entropy at the provider boundary. Do not permit early data or insecure
fallback. Require an authenticated TLS close_notify even for a complete
Content-Length response; unexpected TCP EOF, unsupported HTTP framing,
time out, cancellation, stale transport and verification failure are errors.
Keep the existing bounded response/parser and free provider state on
success or failure. This deliberately restrictive response policy may
reject servers without close_notify, or redirect/chunked/compressed pages.

Host-only OpenSSL provider in tests/https-test.c performs actual TLS 1.2
and 1.3 handshakes over a fragmented RAM wire to a local TLS server, uses
SSL_VERIFY_PEER, SNI, hostname and certificate validity checks against a
generated fixture root and explicit fixture time, and exchanges encrypted
HTTP bytes. Test wrong host, unknown CA, expired certificate, invalid
clock, unclean close, incomplete body, timeout and cancellation. The
actual lwIP transport also tests no-provider refusal and port 443
connection/provider-init refusal with no application plaintext transmitted.
OpenSSL documentation references:
https://docs.openssl.org/master/man3/SSL_CTX_set_verify/
https://docs.openssl.org/master/man3/SSL_set1_host/
https://docs.openssl.org/master/man3/SSL_get_error/

OpenSSL is linked ONLY into the host regression test, not the bootable
kernel. No kernel TLS library, CSPRNG, trusted calendar/clock, production
CA bundle, revocation policy or HTTPS browser activation is included.
The built-in HTTPSGET and browser still explicitly refuse HTTPS rather
than silently weaken verification or downgrade to HTTP. The next phase
must integrate a freestanding, maintained crypto library and establish
trusted entropy/time and roots before enabling the provider. No on-air
or external HTTPS test, and no change to Ethernet/WLAN DMA authorization.

### Build 85: guarded AR9287 transmit descriptor and queue model

Add a freestanding single-frame TX foundation for the AR9287/AR9002
descriptor layout: 96 hardware bytes in a 128-byte stride, distinct
page-aligned 32-bit DMA addresses, one 6 Mbps OFDM rate/attempt, hardware
FCS generation and no aggregation or cryptographic key programming.
The only supported frame is a unicast open-system authentication request
(transaction 1), built from an explicitly bound station and BSSID.
This is the initial 802.11 management exchange used before WPA2, not a
password transmission or proof of network authentication.

An isolated callback executor checks ownership, queue/pointer idleness,
coherent pinned DMA arena, active-channel regulatory authorization, exact
calibrated per-rate power/chain/airtime, and RX/autonomous-TX isolation.
It stages TXDP with BME off, enables a single queue, waits at most 50
one-millisecond polls, verifies queue stop, clears BME and drains before
reading completion, clears the pointer, and requires independent radio
silence and PCI isolation. Descriptor/frame mutation, unexpected status,
other queues starting, no completion and ownership loss quarantine the
arena and invoke independent isolation; no further MMIO after detected
guard loss. ACK and retry exhaustion are distinguished only after safe
completion. The callback contract is not a production hardware backend.

Reference register facts (independent implementation, no Linux source
copied): Linux ath9k mac.h, reg.h, ar9002_mac.c and mac.c:
https://codebrowser.dev/linux/linux/drivers/net/wireless/ath/ath9k/mac.h.html
https://codebrowser.dev/linux/linux/drivers/net/wireless/ath/ath9k/reg.h.html

Host sanitizer fixture covers exact descriptor/frame bytes, bad geometry,
bad MAC/channel/chain/power/sequence, ACK, retry exhaustion, timeout,
foreign queue, stale pointer, guard loss, failed bus master, bad
completion, immutable data corruption and isolation refusal.
The kernel links this module but no caller can arm it on physical hardware.
No changes to the existing Ethernet, passive scanning, DMA or WPA2
safety gates. Real TX power programming, regulatory active permission,
physical queue/DCU setup, association exchange, WPA2 key installation and
wireless data transmission remain required before enabling on-air TX.

### Build 86: WPA2 CCMP key installation and M4 lifecycle model

Keep the existing MIC-only M3 API and its terminal erasure behavior.
Capture the exact accepted AP RSN profile at handshake start. Add a
separate, guarded one-shot key-installation API. Verify M3 descriptor,
peer, ANonce, increasing replay counter and HMAC-SHA1-128 before asking a
trusted provider to unwrap the encrypted key data with the PTK KEK
(RFC 3394 AES-128 key wrap with integrity). Require the exact association
RSN IE and one 16-byte CCMP GTK KDE; reject duplicate/unknown KDEs,
invalid key flags, reserved bytes, malformed padding and invalid RSC
reserved bytes. Build the 99-byte M4 with the M3 replay counter and
KCK-authenticated MIC. Give only TK and receive-only GTK to the isolated
backend, together with the group key index and six-byte receive counter.
Never send PMK, PTK, KEK, KCK or GTK in M4.

The backend contract requires exclusive validated association ownership,
fresh entropy, generation/key anti-reuse history, verified CCMP,
closed controlled port and independently verified revocation. Stage
both keys with controlled data blocked, confirm M4 transmission and
recheck ownership before opening the port. Do not reinstall on a
repeated M3 or reset any PN for previously used keys, even across
generations. Preserve the highest group receive PN when a GTK is
retained. Disconnect revokes both keys; partial installation or failed
M4/open rolls back, and a failed revoke quarantines the session.
The generation tombstone survives disconnect. No automatic M3
retransmission, group rekey, PMF, WPA3 or enterprise authentication.

The sanitizer host tests use OpenSSL for genuine AES wrap/unwrap and HMAC:
RFC 3394 known-answer vector, signed encrypted GTK M3, exact TK/GTK/RSC
and M4 fields/MIC, malformed signed KDEs, failed unwrap, peer/ownership
loss, failed stage/send/open, rollback and quarantine, replay and
same-TK reuse refusal, fresh nonce reconnect, and explicit disconnect.
This is model-only: no kernel AES provider, CSPRNG, physical radio TX,
association confirmation, CCMP frame engine, hardware key-cache
programming or production controlled-port backend is enabled.
The Linux/hostap implementation was used as a protocol reference;
no source was copied. See https://www.rfc-editor.org/info/rfc3394/ and
https://chromium.googlesource.com/chromiumos/third_party/hostap/+/master/src/rsn_supp/wpa.c.
Existing passive scanning and Ethernet paths are unchanged.

### Build 87: physical Acer AR9287 noise-floor calibration mode

Physical Acer hardware (user photo) reports the first passive scan
channel refused, 0/13 complete, PHY phase 7 (NF), RX phase 1
(preflight), register 0x9860 and observed 0x000c0d20. Ethernet remained
NET: LEASED. No channel or SSID has been verified on hardware yet.

Cross-check Linux ath9k v6.12 calib.c (ath9k_hw_start_nfcal versus
ath9k_hw_loadnf) and OpenBSD ar5008.c (ar5008_bb_load_noisefloor versus
ar5008_do_noisefloor_calib). With ENABLE_NF clear, the NF trigger
requests a baseband noise-floor LOAD; it can clear immediately, which
matches the hardware refusal. The old path accidentally used that
mode for a measurement. Select ENABLE_NF with NO_UPDATE_NF clear before
starting measured calibration (ath9k update=true), require trigger
observation, bounded self-clear and verified mode, read each enabled
chain's signed AR9287 CCA result, enforce its existing -127..-97
accepted range, and clear measurement mode before IQ calibration and
passive DMA. Require both NF mode bits clear at the physical RX gate
and completion. Do not turn an immediate/ignored trigger into success.
No guessed CCA substitution or relaxation of RF, PCI/DMA, queue or
regulatory gates. No physical TX, association or WPA2 activation.

Host model now distinguishes a quick NF load from real NF measurement
and publishes CCA only after a successful measurement. Exact Acer
0x000c0d20 fixture reproduces the old 0x000c0d22 load auto-clear,
then verifies measurement, valid CCA and shutdown in the new mode.
Ignored trigger, ignored enable bit, stuck mode, timeout and invalid
CCA all fail closed. Existing per-write ownership-loss, 13-channel
consecutive-session, no-partial-publication and RX isolation fixtures
remain passing. This is a verified mode correction and a plausible
explanation of the recorded refusal, not proof of actual hardware
success. Next test is a fresh boot and one desktop passive survey.
References (register behavior, independent implementation):
https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/ath/ath9k/calib.c
https://github.com/openbsd/src/blob/master/sys/dev/ic/ar5008.c

### Build 88: passive scan with verified EEPROM IQ correction

Physical Build 87 on Acer: the previous NF refusal is cleared. Channel
1 reaches PHY phase 8 (IQ), RX phase 1, register 0x9920 observed
0x0491a000. The DO_CAL bit (0x10000) remains set, not an ignored
trigger. Zero of 13 channels completed; Ethernet remains leased.
The exact reason runtime IQ is still busy is not proven by this value.

Linux ath9k ar9002_calib.c starts runtime IQ measurement and later
collects it asynchronously (30s calibration timeout), rather than
waiting for its completion before starting reception. The AR9287
board setup in Linux eeprom_9287.c and OpenBSD ar9287.c programs
factory chain-specific I/Q correction fields from the validated EEPROM.
Use this factory correction for the finite passive-only RX survey;
keep the standalone measured IQ calibration executor and its refusal
checks intact. Verify no runtime calibration is pending, reapply
the exact 11-bit I/Q coefficients on each enabled receive chain, enable
correction and verify readback before RX. No default or invented
coefficients. Preserve the previous successful AGC and measured NF
sequence. Physical RX rechecks exact factory coefficients and the
idle IQ trigger throughout DMA in addition to every existing ownership,
RF, queue, regulatory, interrupt, descriptor and DMA isolation gate.

Separate iq_factory from iq_done: factory correction does not attest
live IQ measurement. The passive campaign binds expected factory
coefficients and chain mask to its initial accepted board; refuses
missing/mismatched coefficients or a false live measurement claim.
No TX, active probes, association, WPA2, or live IQ authorization.
Runtime calibration scheduling during normal operation remains future
work. This matches the upstream initialization distinction; it does
not prove the Acer will receive a beacon.

Sanitizer fixture reproduces the exact 0491a000 busy readback on
channel 1 and the old bounded failure. New passive path uses signed
factory examples, never starts runtime IQ, verifies both chains,
and runs RX + shutdown; ignored chain coefficient programming and
mismatched proof refuse. Existing consecutive 13-channel, guard
loss, DMA isolation, no-partial-publication and Ethernet tests pass.
References (independent code, no upstream source copied):
https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/ath/ath9k/ar9002_calib.c
https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/ath/ath9k/eeprom_9287.c
https://github.com/openbsd/src/blob/master/sys/dev/ic/ar9287.c

### Build 89: truthful radio indicator and receive shutdown ordering

Physical Build 88 completed 10 of 13 passive channels; channel 11
failed at RX phase 5 (stop), PHY phase 13, CR 0x0008 = 0x00000024
(RXE and RXD). Ethernet still had its DHCP lease. This is not proof
of an empty Wi-Fi environment or a disabled radio.

The desktop Wi-Fi slash now denotes confirmed RF switch off or absent
adapter, not lack of association. Radio on is an unslashed normal icon;
unverified/unwired radio is muted, with an explicit unknown panel
status. A bounded read-only GPIO sample refreshes at two-second
intervals after valid board calibration on the exact supported Acer
endpoint, only while the existing idle/ownership checks permit it.
A scan retains its last verified state while running; no polling
interleaves with DMA. Scan failure, association and Ethernet lease
remain separate from the RF switch. No EEPROM rereads or GPIO writes.

Linux ath9k v6.12 mac.c (ath9k_hw_setrxabort) waits for
AR_OBS_BUS_1 (0x806c) receive state mask 0x01f00000 to become idle;
OpenBSD athn.c (athn_switch_chan) clears the receive filter before RXD.
Apply these prerequisites before RX DMA shutdown. The physical MMIO
allowlist permits only a zero receive filter write during bus mastering,
with RX blocked and verified PCU idle. RXD still requires RXE to clear;
stuck PCU or RXE preserves the primary diagnostic and quarantines DMA.
No forced success, reset, partial publication or transmit authorization.

Host tests verify slash pixels independently of scan/connection state,
and the exact channel 11 CR 0x24 permanent refusal plus a delayed
PCU/RXE transition that succeeds only after proper shutdown ordering.
The exact cause of the physical RXE stall and hardware switch
transitions remain to be verified on the Acer.

### Build 90: physical passive survey milestone, UK keyboard and software Wi-Fi switch

Physical Build 89 on the Acer completed all 13 channels, found 24
access points, accepted 53 beacons and counted 40 drops, with wired
DHCP still leased. Live passive scanning and the unslashed indicator
are now hardware-confirmed; this is not association, WPA2 or IP over Wi-Fi.

The translated PS/2 keyboard now defaults to UK ISO ASCII punctuation:
Shift+apostrophe = @, Shift+2 = double quote, ISO extra key =
backslash/pipe, and the key next to Enter = hash/tilde. The shell
KEYMAP UK / KEYMAP US commands retain both layouts for this boot;
the existing US combination Shift+2 = @ remains available in US mode.
The console includes a real @ glyph. Non-ASCII pound and not signs
are not silently substituted in passwords; Unicode input is future work.

The Wi-Fi panel has TURN OFF / TURN ON (T in the panel). This is a
same-boot software authorization switch, independent of the physical
RF GPIO: off blocks new scan/preparation, clears credential input,
and cancels a running survey between safely isolated channel sessions.
The icon is crossed out when software-disabled or physical RF-off.
The panel explicitly distinguishes software disable from the physical
switch, and shows no cached network list while disabled. Re-enabling
does not authorize new DMA, override RF-off, clear quarantine, or bypass
the one-survey-per-boot guard. Ethernet is unaffected. The Acer Fn+F3
event is not yet supported: its actual firmware notification path
must be identified before any ACPI/WMI/EC control is attempted.
Do not intercept the ordinary F3 desktop function or invent an EC write.

Host regressions exercise raw Set-1 UK and US scan codes, Shift/Caps
Lock, extended keys, @, the extra ISO key, unsupported non-ASCII,
and red-slash/scan/password gating independently of RF GPIO. The
physical keyboard and software toggle still require testing on Acer.

### Build 91: complete printable ASCII punctuation rendering

The physical user reported shifted keys appearing as question marks.
The shared console/desktop font was missing 14 punctuation glyphs
which the browser previously had privately. The decoder could already
return valid ASCII while the console substituted its fallback glyph.
Move all these glyphs to the shared font so shell, Notes and browser
agree, and explicitly define the literal question mark. There is no
change to the keyboard layout, password bytes, Ethernet or live Wi-Fi
driver. UK non-ASCII pound/not signs are still outside the ASCII input
ABI; do not inject substitute characters into passwords.

Regression checks verify all 32 printable ASCII punctuation glyphs
are nonempty and pairwise distinct, and that every supported shifted
numeric/punctuation key in both UK and US layouts decodes correctly.
Build 90 CI: build, desktop, install/deployment and persistence passed
(12 of 16 jobs); four normal-boot jobs all refused at the stale exact
HELP marker because KEYMAP was added. Update that marker and exercise
actual PS/2 UK and US shifted input plus layout switching in the full
QEMU smoke test before the existing hardware/storage/network checks.

### Build 92: shell KEYMAP argument dispatch

Build 91 produced its ISO and 12/16 jobs passed, including the desktop
and font tests. The four normal-boot jobs reached the shell and its
new KEYMAP test but failed with UNEXPECTED COMMAND ARGUMENT. The
generic no-argument guard was reached before the KEYMAP handler.
Move KEYMAP to the argument-taking dispatch area; validate at most one
UK or US token before modifying the current layout, preserve query-only
KEYMAP, and refuse invalid or extra arguments without state changes.
Add smoke coverage of the invalid-extra-token refusal and layout
query. Existing physical Wi-Fi and Ethernet paths are unchanged.

### Build 93: bounded passive RX headroom on busy channels

Acer Build 92 hardware confirmed working keyboard and desktop Wi-Fi
power toggle, but Fn+F3 still does not deliver a supported hotkey event.
The passive survey stopped after 10/13 channels at channel 11, PHY
phase 13, RX phase 5, AR_CR 0x0008 = 0x00000024 (RXE and RXD).
Build 89 previously completed 13/13 and saw 24 APs, so this is not
evidence of an unsupported channel or a permanently broken receiver.

One possible contributor is finite-chain exhaustion under traffic.
Expand each pinned RX arena from 32 to 63 descriptors (one descriptor
page, still with a 64-byte tail guard, and 63 separate buffer pages).
Read only the hardware RXDP during dwell; if zero or within the last
16 descriptors, block receive and run the existing full verified stop.
Never self-link or modify descriptors while DMA owns them. A shortened
dwell is explicitly marked as limited coverage, even if it yields valid
beacons after drain. The last sampled RXDP is diagnostic only.
No result publication on any genuine RXE stall, invalid pointer,
failed isolation or corrupted arena. No unsafe reset/reuse fallback.
The exact cause of the physical stall remains unconfirmed; this is a
headroom mitigation, not proof of reliable hardware shutdown.
Linux ath9k v6.12 recv.c/mac.c and OpenBSD athn referenced for finite
chain and DMA stop semantics; no Linux implementation copied.
Fn+F3 firmware event support is not implemented by this change.

Regression fixtures: channel 11 near-tail and zero-pointer early stop,
out-of-chain pointer refusal, and persistent 0x24 even after early
stop, preserving primary failure and suppressing all partial results.

### Build 94: AR9287 transmit calibration prerequisites

Physical Build 93 passed the Acer 13/13-channel passive survey (20 APs,
41 accepted beacons, 44 dropped frames); WPA2 PSK/CCMP selection and
password format clearing were also verified. All 16 CI jobs passed.
Keep the working survey, Ethernet, UI and software switch unchanged.

Add independent offline decoding for the AR9287's legacy 6 Mbps OFDM
target group and its exact 11g CTL index. Use the actual 4-edge AR9287
CTL row per chain count rather than the generic 8-edge layout. Intersect
the interpolated target, explicit matching CTL edge(s) and caller-
supplied EIRP ceiling (conservative positive antenna-gain reduction).
Reject missing, malformed, out-of-range and unflagged regulatory
intervals; no default/deduced active-channel policy. Only single-chain
candidates are supported. The result is a conducted-power ceiling,
not a descriptor field or permission to transmit.

Decode the open-loop factory reference from the selected chain's
40-byte pier records, using the enclosing reference mean, initial
PDADC and XPD/temperature fields. Refuse extrapolation, closed-loop
EEPROM, nonstandard power-table offset and unusable detector data
rather than guessing. A snapshot is not a calibrated output power.
Sources consulted: Linux v6.12 ath9k eeprom.h, eeprom_9287.c, eeprom.c,
and OpenBSD sys/dev/ic/ar9287.c. No upstream code copied.

Synthetic native/swapped byte-array fixtures cover CTL row bounds,
duplicate CTL limits, missing CTL, prohibited extrapolation, reduced
EIRP, invalid geometry, and open-loop reference/temperature decoding.
This is a prerequisite only: no physical TX, association, key writes,
password use or data path enabled. Real power programming, temperature
compensation, active regulatory authorization, queue/DCU configuration,
management response handling and key lifecycle are still outstanding.

### Build 95: guarded transmit queue and management association

Build 94 passed all 16 CI jobs. Keep the physically verified 13-channel
passive scan, Ethernet, keyboard and desktop switch unchanged.

The model-only one-frame TX executor now stages QCU/DCU queue 0
with BME off: clear all queue mappings, configure contention/retry,
disable CBR/ready-time/burst scheduling, select normal DCF backoff,
and verify the sole queue mapping. Recheck ownership before each
MMIO access and clear the queue mapping after verified stop, isolation
and drain. Register fields independently checked against Linux ath9k
v6.12 reg.h/mac.c. No physical transmit backend is connected.

Add a separate WPA2 infrastructure management exchange. Require a fresh
FCS-verified beacon from the selected AP with exact SSID/channel, supported
legacy rates and the narrow WPA2 PSK/CCMP profile. Send open-system
authentication followed by association request using the same station RSN
IE as the existing M2 builder. Validate both real response formats,
peer addresses, FCS, status and association ID; an ACK alone is never
association. A bounded polling window, monotonic generation and
independent teardown refuse timeout, corruption, policy/ownership loss
and incompatible responses. Accepted association does not open the
controlled port or authorize DHCP. Tests use a simulated transport,
not on-air authentication; no real credentials are used.

The physical active-radio backend, calibrated TX power programming,
regulatory permission, duplex RX/TX, key installation/data protection
and integration into the desktop connection path remain outstanding.
No physical test requested until wireless DHCP and internet access
are implemented.

### Build 96: protected wireless DHCP and application traffic fixture

Keep the working Ethernet, keyboard, passive survey and all radio/DMA
gates unchanged. Add restricted non-QoS three-address CCMP-128 framing
with explicit AES-CCM provider boundary, correct PN/key-ID header,
13-byte nonce, masked 22-byte AAD and eight-byte authentication tag.
Consume TX PN before encryption (including failed encryption), refuse
wrap, reject replay, and advance RX PN only on authenticated success.
The caller owns distinct buffers, authenticated peer/generation, FCS,
key selection, persistent counters, and key lifecycle. This codec is
not a production controlled-port or radio implementation.

Use OpenSSL EVP AES-CCM in host tests only and compare with an
independently generated AESCCM reference vector. Test tampered header,
ciphertext, MIC, wrong key, replay, key ID, PN exhaustion and failed
encryption; exercise maximum size and group-key frames. Upgrade the
existing isolated AP fixture so real lwIP DHCP DISCOVER/OFFER/REQUEST/
ACK, ARP, DNS, ICMP, TCP, UDP and HTTP traffic traverses actual
encryption and authentication in both directions. Retain Ethernet
ownership isolation and simulated port revocation tests. The fixture
uses synthetic keys, no real credentials or RF; no physical Wi-Fi
or internet connection is claimed. CCMP framing checked against Linux
mac80211 wpa.c; implementation independently written.

The remaining production blockers are a calibrated and regulatory-
authorized live AR9287 TX/RX backend, verified kernel crypto/entropy,
WPA2 key lifecycle bound to the physical session, controlled-port
integration, and radio disconnect/reconnect. No hardware retest until
the integrated wireless connection and DHCP path are implemented.

### Build 97: AR9287 protected data driver bridge

Build 96 passed all 16 CI jobs. Preserve Ethernet and physically verified
passive survey and its no-ACK RF/DMA constraints. Extend the AR9002
transmit descriptor and existing guarded one-frame executor for bounded
already encrypted non-QoS ToDS data (exact station/AP, sequence, CCMP
key ID zero and nonzero PN). No hardware encryption or key index;
frame length includes generated FCS, buffer length excludes it. Require
a separate per-frame authorization before every guarded MMIO access.
Snapshot immutable ciphertext and compare after verified isolation.
The legacy authentication frame and its checks are unchanged.

Factor immutable RX chain validation and add a protected MPDU extraction
path, requiring ordered completions, verified stop/isolation, no
quarantine, unfragmented FCS-valid FromDS data and matching receiver/AP.
The caller must provide raw hardware-crypto-bypassed capture from the
current association. FCS is stripped before software CCMP. Passive
beacon collection retains its behavior.

Add an AR9287 data bridge compiled into the kernel: connect the accepted
join and installed-key generation, externally owned persistent PN/key
bank and raw driver callbacks to the CCMP codec and actual lwIP adapter.
Enforce independent physical guards every operation, bounded RX, replay
counters, monotonic attachment generations, explicit revocation and
quarantine. No DHCP before verified controlled-port authorization.
Host integration uses simulated AR9002 DMA completions with real
descriptor validation and AES-CCM; DHCP, DNS, ping, TCP/UDP and HTTP
passed along with generation/key revocation and existing regressions.
Register layout checked against ath9k ar9002_mac.c.

No production active-radio caller or kernel crypto provider is wired:
the PCI receive backend remains passive-only and its guard forbids
TX/automatic ACK. Do not relax that guard. Calibrated TX power,
active regulatory policy, duplex MAC/ACK handling, physical association,
kernel crypto/entropy and live key-store binding remain blockers.
No on-air frames or physical internet connection claimed; no hardware
retest requested.

### Build 98: freestanding WPA2 crypto provider

Build 97 passed all 16 CI jobs. Add the pinned, MIT-licensed BearSSL
constant-time integer AES, CCM, SHA-1 and HMAC subset from snapshot
3c040368f6791553610e362401db1efff4b4c5b8. Retain upstream notices,
verify every imported file against its Git blob hash and add a SHA-256
manifest checked by make test. No TLS or platform entropy code is linked.
Compile with the kernel's general-register-only flags and explicitly
disable SSE, AES-NI and unaligned word casts. The initial sanitizer run
found an unaligned word access in the upstream fast path; disabling that
path and rerunning with halt-on-error passed.

Add native provider wrappers for WPA2 PBKDF2-HMAC-SHA1 (4096 iterations),
HMAC-SHA1, RFC3394 AES-128 unwrap and CCMP AES-CCM-128. Wipe temporary
contexts, refuse bounds violations and fail closed on unwrap/tag failure.
Use the same provider in the WPA2 host fixtures and the station side of
the AR9287 driver bridge; keep OpenSSL as the independent AP/reference
provider. Verified PMK/PTK/M2/M3/M4, wrapped key/GTK and replay/refusal
fixtures, CCMP reference and tampering, and real lwIP DHCP/DNS/ping/
TCP/UDP/HTTP on the simulated radio. Crypto sources also compile and
link relocatably with freestanding AMD64 flags.

This is an actual kernel-capable crypto provider, not a live WPA2
connection. Entropy, secure key lifecycle, calibrated TX power, active
regulatory authorization and duplex MAC/automatic ACK/physical DMA
integration remain. The Acer passive receiver and Ethernet are
unchanged; no hardware test requested.

### Build 99: freestanding linker repair and inactive OLPC staging

Build 98 CI exposed fortified hosted libc symbols (__memcpy_chk and
__memset_chk) in BearSSL's freestanding objects. Use a private string
declaration header for kernel crypto compilation, backed by the existing
kernel runtime. Host test builds retain the system C library. Forced
_FORTIFY_SOURCE=2 compilation and a combined relocatable crypto link
show only memcpy/memset runtime dependencies.

Implement isolated AR9287 open-loop gain and reference staging based on
the register definitions and sequencing in Linux v6.12 ath9k
(eeprom_9287.c, ar9002_phy.h, ar9002_calib.c). Validate both EEPROM chains
before writes, preserve unrelated register bits, verify each masked
readback and stop on guard loss. Add bounded signed temperature
compensation encoding for fresh, valid detector samples. Model tests
cover both EEPROM byte orders, each write guard-loss point, failed
readback, active PHY refusal and bad detector samples.

This executor has no physical caller and does not authorize or start
transmission. Rate and automatic ACK power programming, active-region
policy, physical TX/RX association and WPA2/DHCP remain unverified.
No Ethernet or passive scan path changes; no hardware retest requested.

### Build 100: inactive legacy OFDM rate power staging

Build 99 passed all 16 GitHub CI jobs. Add the exact AR9287 legacy
OFDM target-rate group mapping and -5 dB table-offset encoding, checked
against Linux v6.12 ath9k eeprom_9287.c and ar9002_phy.h. Intersect each
rate with the existing conservative CTL and antenna-adjusted EIRP
ceilings, rejecting invalid or unrepresentable values rather than
wrapping six-bit fields. Stage only RATE1 and RATE2 using masked writes,
verified OLPC reference readback, halted PHY, blocked PCU and DMA safety
contracts. Verify readbacks and isolate on failure. Both byte-order
fixtures, distinct rates, reserved bits, absent OLPC, guard loss and
ignored writes pass the offline register tests. No physical caller;
CCK/HT and automatic ACK/CTS power, active regulatory authorization,
physical association and wireless DHCP still require integration.

### Build 101: complete inactive 20 MHz rate-table staging

Build 100 CI succeeded. Extend the bounded single-chain open-loop power
planner and isolated register executor to all six 20 MHz OFDM/CCK/HT20
rate words. Require exact independent CTL matches for each mode (11b,
11g and HT20), validate every EEPROM target row, retain conservative
interpolation and the antenna-adjusted conducted power ceiling.
Reference register/rate mapping: Linux v6.12 ath9k eeprom_9287.c,
eeprom.h and ar9002_phy.h. No copied GPL implementation. Preserve
unrelated register bits, verify OLPC prerequisites and each readback,
recheck all six fields, and isolate on failures and guard loss.

Both byte orders, absent/malformed CTL and targets, distinct rate values,
reserved bits, all six guard-loss points and refused readback are
covered by new host fixtures. Freestanding AMD64 compile and existing
scan, TX and WPA2 tests pass. No physical caller, no HT40, automatic
ACK/CTS power or active RF authorization; no new hardware-test request.

### Build 102: guarded pre-key TX framing and MAC timing

Build 101 passed CI. Add the missing narrow association-request TX
descriptor and M2/M4 EAPOL-to-802.11 encapsulation, using the existing
one-frame isolated TX executor, exact station/AP/sequence, WPA2 profile,
bounded length and independent generation/closed-port authorization.
Other unencrypted data remains refused; a nonzero MIC field is only a
shape check, not cryptographic proof, and the backend must bind the
exact current protocol output. No physical backend is wired.

Stage revision 1.2 44MHz MAC SIFS, long-slot and ACK/CTS timeout fields
against Linux v6.12 ath9k hw.c/hw.h and reg.h and the existing OpenBSD INI
latency/EIFS values. Refuse async FIFO mode, unexpected clock/latency,
loss of guard and ignored readback. Preserve reserved bits and verify
isolation. No automatic response power, active channel permission or
live radio association granted. Both new suites pass host tests and
freestanding compilation; earlier physical Ethernet/passive survey
paths are unchanged.

### Build 103: bounded WPA2 association and key-exchange coordinator

Build 102 passed all 16 CI jobs. Connect fresh-beacon association to the
existing WPA2 M1/M2 and M3/M4 key-install functions through explicit
transport and trusted nonce callbacks. Check raw infrastructure EAPOL
frame addressing, direction, FCS and fragmentation; bound polling and
refuse stale generations. Close the controlled port before aborting
association, preserve quarantine if either revocation fails, and erase
transient nonce, EAPOL and session secrets.

Host fixtures cover a complete simulated exchange, missing entropy,
foreign peer, bad FCS/MIC, both receive timeouts, M2 failure, guard loss,
key revocation failure and association abort failure. Host UBSan/bounds
suite and direct freestanding AMD64 compilation pass. No physical AR9287
backend, CSPRNG binding, rekey or wireless DHCP authorization is added;
no claim of live WPA2 or Internet connectivity. Ethernet and passive
scan paths are unchanged. Do not request intermediate hardware testing.

### Build 104: handshake RX extraction and inactive station identity

Build 103 passed all 16 CI jobs. Add FCS-bearing RX descriptor extraction
for the selected infrastructure beacon, authentication and association
responses, and FromDS EAPOL. Require verified stopped/isolated/drained
arena, contiguous completions, immutable descriptors, valid length, no
split/error, exact peer/address direction and FCS; reject inconsistent
EAPOL length. No cached scan data qualifies as a fresh handshake.

Stage the EEPROM station address, exact BSSID and mask, and AID 0 or
verified association AID 1..2007 while PHY, RX, DMA, IRQ and autonomous
TX remain blocked. Register definitions checked against Linux v6.12
ath/reg.h, ath9k/reg.h and hw.c (independent implementation). Verify all
readbacks; exact all-ones BSSID mask requires a readable intermediate
pattern and separate SREV witness, without weakening other MMIO checks.
Host scan/TX regressions and freestanding compilation passed. No physical
active caller, ACK enablement or DHCP authorized; real connection still
requires calibrated duplex transport and entropy. Passive survey and
Ethernet unchanged; no intermediate hardware test requested.

### Build 105: owned WPA2-to-CCMP-to-DHCP station lifecycle

Build 104 passed all 16 CI jobs. Connect the actual WPA2 coordinator to
an owned software CCMP key bank and the existing lwIP bridge. Require
verified association, M4 completion and backend port authorization;
never attach over an existing Ethernet session. On disconnect, stop
network ownership, close port, carry forward group-key replay floor,
wipe bank and revoke radio plus association. Retain bounded per-boot
key fingerprints, reject pairwise reuse (including prior group keys),
permit group-key reuse only for the same AP/station with preserved
replay floor, and refuse exhaustion or quarantine. No eviction or rekey.

Full RAM AP fixture uses a signed RFC3394-wrapped M3, checks exact M2
and M4 MIC, real AES-CCMP and lwIP DHCP/DNS/ping, fresh TK reconnect,
GTK replay floor preservation, old TK refusal, revocation failure and
Ethernet ownership preflight. All network suite tests and freestanding
AMD64 compilation pass. Physical calibrated duplex backend and trusted
entropy remain necessary; no physical association, DHCP or internet
claim. No intermediate Acer test requested.

### Build 106: trusted entropy and private one-time seed input

Build 105 passed all 16 CI jobs. Provide serialized bounded cryptographic
random output with CPUID-gated RDSEED/RDRAND, carry checks, finite retries,
obvious broken-word rejection and zero-on-failure. No clock or lwIP PRNG
fallback. For older CPUs, allow one explicit 48-byte fresh trusted
external CSPRNG seed per boot via a private shell RNGSEED prompt, never
on the command line. Use BearSSL SHA256 HMAC_DRBG, erase input and state,
bound usage and refuse reuse of the import slot. RNGINFO reports source
availability, not a proof of entropy. The operator must generate a new
secret seed on a trusted computer; never reuse or share it. No disk save.

Vendor unmodified BearSSL SHA256 and HMAC_DRBG files from the existing
pinned MIT snapshot; verified Git blob hashes and SHA256 manifest. Host
fixtures cover CPU retry/fallback/failure, zeroization, rejected seeds,
independently generated DRBG vectors and exhaustion; freestanding kernel
and crypto objects compile. CPU support and actual physical entropy
remain unverified. Export WPA2 nonce callback for future physical radio
backend, not a claim of wireless connection or native TLS. Ethernet and
passive scanning remain unchanged; no hardware retest requested.
