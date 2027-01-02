# Resume without copying the Windows media again. Keep all old build files.
[CmdletBinding()]
param(
    [string]$SourceIso = 'C:\NinjaSource\Windows11.iso',
    [string]$WorkRoot = 'C:\NinjaBuild',
    [string]$OutputIso = 'C:\NinjaSource\Ninja-Windows11.iso'
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$source = (Resolve-Path -LiteralPath $SourceIso).ProviderPath
if (Test-Path -LiteralPath $OutputIso) { throw 'Final output already exists; refusing to overwrite.' }
$recover = Join-Path $PSScriptRoot 'Recover-NinjaWindows11.ps1'
if (-not (Test-Path -LiteralPath $recover -PathType Leaf)) { throw 'Recover-NinjaWindows11.ps1 is required in this same folder.' }
$found = @(Get-ChildItem -LiteralPath $WorkRoot -Recurse -File -Filter 'Ninja-Windows11.iso')
if ($found.Count -ne 1) { throw 'Expected one original staged Ninja-Windows11.iso.' }
$candidate = $found[0].FullName
$stage = $found[0].DirectoryName
$media = Join-Path $stage 'media'
function Test-ReadableIso([string]$Path) {
    $mounted = $false
    try {
        Write-Host "Checking ISO: $Path"
        $image = Get-DiskImage -ImagePath $Path -ErrorAction Stop
        if (-not $image.Attached) {
            Mount-DiskImage -ImagePath $Path -Access ReadOnly -ErrorAction Stop | Out-Null
            $mounted = $true
        }
        $volume = $null
        for ($i = 0; $i -lt 15; $i++) {
            $volume = @(Get-DiskImage -ImagePath $Path -ErrorAction Stop | Get-Volume -ErrorAction Stop | Where-Object { $_.DriveLetter })
            if ($volume.Count -eq 1) { break }
            Start-Sleep -Seconds 1
        }
        if ($volume.Count -ne 1) { throw 'No readable mounted volume.' }
        $root = $volume[0].DriveLetter + ':\'
        if (-not (Test-Path -LiteralPath (Join-Path $root 'sources\boot.wim') -PathType Leaf)) { throw 'Missing boot.wim.' }
        Write-Host 'Readable Windows installation media.'
        return $true
    } catch {
        Write-Host "UNREADABLE: $Path"
        Write-Host $_.Exception.Message
        return $false
    } finally {
        if ($mounted) { Dismount-DiskImage -ImagePath $Path -ErrorAction Continue | Out-Null }
    }
}
if (-not (Test-ReadableIso $source)) {
    throw 'The original Windows ISO is unreadable. Replace it with an intact official ISO of the same version before resuming. Staged files have not been changed.'
}
if (Test-ReadableIso $candidate) {
    Write-Host 'Existing candidate mounts. Running complete file verification.'
    & $recover -SourceIso $source -CandidateIso $candidate -OutputIso $OutputIso
    return
}
Write-Host 'The existing candidate is unreadable. Recreating only the optical image from the existing staged media.'
foreach ($r in @('setup.exe','sources\boot.wim','boot\etfsboot.com','efi\microsoft\boot\efisys.bin','sources\$OEM$\$1\Ninja-OS\NinjaLauncher.exe','sources\$OEM$\$1\Ninja-OS\README.txt')) {
    if (-not (Test-Path -LiteralPath (Join-Path $media $r) -PathType Leaf)) { throw "Existing staged file missing: $r" }
}
if (-not ((Test-Path -LiteralPath (Join-Path $media 'sources\install.wim')) -or (Test-Path -LiteralPath (Join-Path $media 'sources\install.esd')))) { throw 'Missing staged Windows install image.' }
$adk = Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Windows Kits\10\Assessment and Deployment Kit\Deployment Tools\amd64\Oscdimg\oscdimg.exe'
if (-not (Test-Path -LiteralPath $adk -PathType Leaf)) { $adk = (Get-Command oscdimg.exe -ErrorAction Stop).Source }
$bootOrder = Join-Path $stage 'bootorder.txt'
if (-not (Test-Path -LiteralPath $bootOrder -PathType Leaf)) { throw 'Missing original boot order file.' }
$bios = Join-Path $media 'boot\etfsboot.com'
$efi = Join-Path $media 'efi\microsoft\boot\efisys.bin'
$bootArg = "-bootdata:2#p0,e,b$bios#pEF,e,b$efi"
$new = Join-Path $stage ('Ninja-Repaired-' + [Guid]::NewGuid().ToString('N') + '.iso')
Write-Host "Creating $new"
& $adk -m -o -u2 -udfver102 -lNINJA_WIN11 ("-yo" + $bootOrder) $bootArg $media $new
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $new -PathType Leaf)) { throw "Oscdimg failed: $LASTEXITCODE" }
if (-not (Test-ReadableIso $new)) { throw 'Rebuilt ISO also unreadable. Check host storage and virtual disk health before another attempt.' }
& $recover -SourceIso $source -CandidateIso $new -OutputIso $OutputIso
