# Build only from the user's own official Windows 11 x64 ISO.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$SourceIso,
    [Parameter(Mandatory=$true)][string]$OutputIso,
    [string]$WorkRoot = 'C:\NinjaBuild'
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($env:OS -ne 'Windows_NT' -or -not [Environment]::Is64BitOperatingSystem) { throw 'Run in a 64-bit Windows VM or PC.' }
$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Open PowerShell as Administrator.' }
$source = (Resolve-Path -LiteralPath $SourceIso).ProviderPath
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputIso)
if ([IO.Path]::GetExtension($source) -ne '.iso' -or [IO.Path]::GetExtension($output) -ne '.iso') { throw 'Use ISO files.' }
if ([string]::Equals($source,$output,[StringComparison]::OrdinalIgnoreCase) -or (Test-Path -LiteralPath $output) -or (Test-Path -LiteralPath "$output.sha256.txt")) { throw 'Output must be a new file, not the source ISO.' }
if (-not (Test-Path -LiteralPath (Split-Path -Parent $output) -PathType Container)) { throw 'Create the output directory first.' }
$root = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($WorkRoot)
if ($root -match '[\s#,]') { throw 'WorkRoot must not contain spaces, # or commas (Oscdimg boot arguments).' }
$stage = Join-Path $root ([Guid]::NewGuid().ToString('N'))
$media = Join-Path $stage 'media'
$temporaryIso = Join-Path $stage 'Ninja-Windows11.iso'
$adk = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\Assessment and Deployment Kit\Deployment Tools\amd64\Oscdimg\oscdimg.exe'
if (-not (Test-Path -LiteralPath $adk -PathType Leaf)) {
    $cmd = Get-Command oscdimg.exe -ErrorAction SilentlyContinue
    if (-not $cmd) { throw 'Install Windows ADK Deployment Tools: https://learn.microsoft.com/windows-hardware/get-started/adk-install' }
    $adk = $cmd.Source
}
$compiler = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if (-not (Test-Path -LiteralPath $compiler -PathType Leaf)) { throw 'Windows .NET Framework C# compiler not found.' }
New-Item -ItemType Directory -Path $media -Force | Out-Null
function Get-IsoRoot([string]$ImagePath) {
    $vol = @(Get-DiskImage -ImagePath $ImagePath | Get-Volume | Where-Object { $_.DriveLetter })
    if ($vol.Count -ne 1) { throw "Expected one mounted ISO volume: $ImagePath" }
    return ($vol[0].DriveLetter + ':\')
}
function Get-FileSha([string]$Path) { return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash }
$mountedSource = $false
$mountedResult = $false
$manifest = @{}
try {
    if (-not (Get-DiskImage -ImagePath $source).Attached) {
        Mount-DiskImage -ImagePath $source -Access ReadOnly | Out-Null
        $mountedSource = $true
    }
    $sourceRoot = Get-IsoRoot $source
    $required = @('setup.exe','sources\boot.wim','boot\etfsboot.com','efi\microsoft\boot\efisys.bin','efi\boot\bootx64.efi')
    $images = @(@('sources\install.wim','sources\install.esd') | Where-Object { Test-Path -LiteralPath (Join-Path $sourceRoot $_) -PathType Leaf })
    if ($images.Count -ne 1) { throw 'Expected one install.wim or install.esd in the official ISO.' }
    $required += $images
    foreach ($r in $required) { if (-not (Test-Path -LiteralPath (Join-Path $sourceRoot $r) -PathType Leaf)) { throw "Missing $r" } }
    # Hash every original file, not just the kernel-containing WIM/ESD.
    Write-Host 'Hashing original Windows media...'
    foreach ($f in (Get-ChildItem -LiteralPath $sourceRoot -Recurse -File -Force)) {
        $relative = $f.FullName.Substring($sourceRoot.Length)
        $manifest[$relative] = Get-FileSha $f.FullName
    }
    Write-Host 'Copying Windows installation media unchanged...'
    & robocopy.exe $sourceRoot $media /E /COPY:DAT /DCOPY:DAT /R:2 /W:1 /NFL /NDL /NJH /NJS /NP
    if ($LASTEXITCODE -gt 7) { throw "Robocopy failed: $LASTEXITCODE" }
    $oem = Join-Path $media 'sources\$OEM$'
    if (Test-Path -LiteralPath $oem) { throw 'Source media already contains an OEM overlay; use an unmodified official ISO.' }
    $payload = Join-Path $oem '$1\Ninja-OS'
    New-Item -ItemType Directory -Path $payload -Force | Out-Null
    $launcher = Join-Path $payload 'NinjaLauncher.exe'
    & $compiler /nologo /target:winexe /platform:x64 /optimize+ /reference:System.Windows.Forms.dll /reference:System.Drawing.dll ("/out:" + $launcher) (Join-Path $PSScriptRoot 'payload\NinjaLauncher.cs')
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $launcher)) { throw 'Launcher compilation failed.' }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'payload\README.txt') -Destination $payload
    $launcherRelative = 'sources\$OEM$\$1\Ninja-OS\NinjaLauncher.exe'
    $readmeRelative = 'sources\$OEM$\$1\Ninja-OS\README.txt'
    $manifest[$launcherRelative] = Get-FileSha $launcher
    $manifest[$readmeRelative] = Get-FileSha (Join-Path $media $readmeRelative)
    # Keep boot-critical files near the start of large optical images.
    $bootOrder = Join-Path $stage 'bootorder.txt'
    $order = @('bootmgr','bootmgr.efi','boot\bcd','boot\boot.sdi','boot\bootfix.bin','boot\etfsboot.com','efi\boot\bootx64.efi','efi\microsoft\boot\efisys.bin','sources\boot.wim') | Where-Object { Test-Path -LiteralPath (Join-Path $media $_) }
    [IO.File]::WriteAllLines($bootOrder, [string[]]$order, [Text.Encoding]::ASCII)
    $bios = Join-Path $media 'boot\etfsboot.com'
    $efi = Join-Path $media 'efi\microsoft\boot\efisys.bin'
    $bootArg = "-bootdata:2#p0,e,b$bios#pEF,e,b$efi"
    Write-Host 'Creating Windows setup ISO with original BIOS and UEFI boot images...'
    & $adk -m -o -u2 -udfver102 -lNINJA_WIN11 ("-yo" + $bootOrder) $bootArg $media $temporaryIso
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $temporaryIso -PathType Leaf)) { throw "Oscdimg failed: $LASTEXITCODE" }
    Mount-DiskImage -ImagePath $temporaryIso -Access ReadOnly | Out-Null
    $mountedResult = $true
    $resultRoot = Get-IsoRoot $temporaryIso
    Write-Host 'Verifying every original Windows file and the additional launcher in the resulting ISO...'
    foreach ($r in $manifest.Keys) {
        $p = Join-Path $resultRoot $r
        if (-not (Test-Path -LiteralPath $p -PathType Leaf) -or (Get-FileSha $p) -ne $manifest[$r]) { throw "ISO verification failed: $r" }
    }
    Dismount-DiskImage -ImagePath $temporaryIso | Out-Null
    $mountedResult = $false
    $sourceHash = Get-FileSha $source
    $outHash = Get-FileSha $temporaryIso
    if ((Test-Path -LiteralPath $output) -or (Test-Path -LiteralPath "$output.sha256.txt")) { throw 'Output appeared during the build; refusing to overwrite.' }
    Move-Item -LiteralPath $temporaryIso -Destination $output
    @("SOURCE SHA256: $sourceHash", "OUTPUT SHA256: $outHash", "Verified file count: $($manifest.Count)", 'Boot/install test: NOT RUN') | Set-Content -LiteralPath "$output.sha256.txt" -Encoding ASCII
    Write-Host "Verified ISO: $output"
    Write-Host 'Next: boot and install in a new test VM. This is not a runtime compatibility test.'
} finally {
    if ($mountedResult) { Dismount-DiskImage -ImagePath $temporaryIso -ErrorAction Continue | Out-Null }
    if ($mountedSource) { Dismount-DiskImage -ImagePath $source -ErrorAction Continue | Out-Null }
    Write-Host "Build files retained for inspection: $stage"
}
