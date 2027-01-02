# Ninja-OS — Windows 11 foundation

This edition uses the genuine Microsoft Windows 11 x64 installation media supplied by its owner. It is separate from the independent Ninja-OS kernel project. It does not emulate, replace, extract or patch Windows kernel or system binaries. The project contains only original build scripts and launcher code; Microsoft media is never committed to the repository. Windows remains Windows and requires valid licensing. Keep the installer for authorized personal use.

## Build on an Intel Mac

1. Use a Windows 11 x64 VM, for example VMware Fusion on a compatible Intel Mac. Create a fresh VM using the official ISO, with UEFI, Secure Boot, virtual TPM 2.0, at least two vCPUs and 4 GB RAM (8 GB recommended if the host has enough RAM). A compatible CPU is required. Use a virtual disk of at least 100 GB for the build and allow sufficient free host storage. Do not bypass setup requirements.
2. Install Windows normally, with the appropriate license. Copy the original ISO and this `windows11` directory into the guest (e.g., `C:\NinjaSource`). Verify the original ISO hash against Microsoft's published hash, if available.
3. Install the Microsoft Windows ADK **Deployment Tools** feature from https://learn.microsoft.com/windows-hardware/get-started/adk-install. Use an Administrator Windows PowerShell window. Check that ~25 GB of working space is free in addition to Windows and the original ISO.
4. Run, adjusting filenames:

```powershell
cd C:\NinjaSource\windows11
.\Build-NinjaWindows11.ps1 -SourceIso C:\NinjaSource\Windows11.iso -OutputIso C:\NinjaSource\Ninja-Windows11.iso
```

If a trusted downloaded script is blocked by PowerShell, inspect it, then use `Unblock-File .\Build-NinjaWindows11.ps1` and, if needed, `Set-ExecutionPolicy -Scope Process RemoteSigned`. Do not change machine-wide policy.

The builder stages the media, adds only `sources\$OEM$\$1\Ninja-OS` with an original WinForms launcher, creates a dual boot-entry ISO with Oscdimg, remounts it, and compares SHA-256 hashes of the original media files and the new launcher. The input ISO stays unchanged. No unattended partitioning, activation changes or security/hardware bypass is included. The output and SHA-256 report are created only after file verification. Working files are retained for troubleshooting; after successful testing, remove only the GUID-named folder printed by the builder if desired.

## Verify the ISO in a fresh VM

- Boot fresh UEFI/Secure Boot/vTPM VM from the generated ISO; complete Windows Setup and normal activation.
- Confirm Windows boots, `winver` is the expected Windows 11 build and Windows Update works.
- Check `C:\Ninja-OS\NinjaLauncher.exe` exists; launch it and test all six buttons. Explorer remains default. Pin a shortcut manually if desired.
- Install and run representative Windows x64 apps; install properly signed compatible drivers on appropriate hardware. Test graphics/DirectX and games on suitable physical hardware: a VM cannot guarantee GPU, anti-cheat or vendor driver compatibility.
- Check Windows security (Secure Boot/TPM, Defender), reboot and reinstall if needed.

The scripts have not yet been run with actual Windows media in a Windows VM. File verification does not establish successful boot or runtime compatibility. Windows hardware and driver support requirements continue to apply. The physical Acer test laptop may not qualify; do not overwrite an existing disk before checking supported hardware and backing up data.

References: https://www.microsoft.com/en-gb/software-download/windows11 ; https://learn.microsoft.com/windows-hardware/manufacture/desktop/oscdimg-command-line-options ; https://learn.microsoft.com/windows-hardware/manufacture/desktop/windows-setup-automation-overview ; https://learn.microsoft.com/windows/whats-new/windows-11-requirements .
