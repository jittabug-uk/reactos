# Actual Helium port for Ninja-OS (source preparation / platform probe)

This is not the existing Ninja Web text reader or a reimplementation of Helium.
It preserves the uploaded Helium 0.23.2 archive, commit
`3a97b388de678b2e0f4f818dbbeb4f477a46b93e`, and its pinned Chromium
159.0.8154.107. The original archive is a separate user-provided input;
it is not included in this branch. No executable browser is produced by
this step.

## Source staging

Place the original `0.23.2 source code.zip` in `browser-source/` (or pass
`--archive /path/to/upload.zip` before the subcommand). Run:

    python3 browser-source/ninja-port/prepare.py audit
    python3 browser-source/ninja-port/prepare.py prepare --output /large-disk/helium-ninja --cache /large-disk/source-cache

Preparation needs Python 3.11+, GNU patch, tar, zstd, upstream archive
extractor tools, access to the pinned Helium/Chromium download endpoints
and substantial free disk space. It invokes the original archive's download
and patch tools, which verify upstream checksums, copies the actual
Helium-owned files and applies its original patch series. A separate
Ninja-OS patch is then applied with zero fuzz. Any mismatch fails the
operation; a partial directory has no success marker and must not be used.
The cache can be reused with a new output directory. A prepared tree is not
a completed GN build or distribution; platform-specific resource generation,
toolchain and third-party dependency setup still remain.

The first patch gives Chromium an explicit `BUILDFLAG(IS_NINJA_OS)`
conditional for a future AMD64 SysV userspace target. It intentionally does
not classify Ninja-OS as Linux, Windows, or POSIX, and requires a 32-bit
wchar_t. The actual compiler target, GN toolchain and runtime are not yet
implemented. Compile-probe tests use exact Chromium headers from the pinned
tag, with the upstream BSD-style LICENSE retained next to the fixtures.
Helium's own GPLv3 and dependency licenses remain untouched in its archive.
Do not ship unreviewed non-free assets, codecs or DRM components.

## Next port stages (not yet implemented)

- Isolated user address spaces (NX/W^X), ELF process loader, scheduler and
  thread context including SIMD/TLS state, syscall boundary with user-copy.
- C/C++ and threading runtime, monotonic/realtime clock and entropy, file
  descriptors and filesystem, shared memory, process IPC and synchronization.
- Socket API over the existing verified Ethernet/lwIP service; no kernel
  DMA or MMIO exposure to browser processes.
- GN target and platform implementations in Chromium base, network and
  sandbox; software Ozone/Skia framebuffer/input backend; then Blink and V8.
- Native secure multiprocess execution and certificate validation; no
  disabling sandbox or weakening TLS to get a browser to start.

Existing Ethernet, Wi-Fi and native browser remain independent; this source
port setup is not added to the bootable ISO as an executable.
