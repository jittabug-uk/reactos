# Verify and recover an existing Ninja-OS ISO without rebuilding.
[CmdletBinding()]
param(
    [string]$SourceIso = 'C:\NinjaSource\Windows11.iso',
    [string]$WorkRoot = 'C:\NinjaBuild',
    [string]$OutputIso = 'C:\NinjaSource\Ninja-Windows11.iso',
    [string]$CandidateIso
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$source = (Resolve-Path -LiteralPath $SourceIso).ProviderPath
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputIso)
if ((Test-Path -LiteralPath $output) -or (Test-Path -LiteralPath "$output.sha256.txt")) {
    throw 'Final output already exists. Refusing to overwrite.'
}
if (-not $CandidateIso) {
    $found = @(Get-ChildItem -LiteralPath $WorkRoot -Recurse -File -Filter 'Ninja-Windows11.iso')
    if ($found.Count -ne 1) { throw 'Expected exactly one staged ISO. Specify -CandidateIso with the full path.' }
    $CandidateIso = $found[0].FullName
}
$candidate = (Resolve-Path -LiteralPath $CandidateIso).ProviderPath
$stage = Join-Path (Split-Path -Parent $candidate) 'media'
if ($source -eq $candidate -or $output -eq $candidate -or $output -eq $source) { throw 'Source, candidate and output must be separate files.' }
if (-not (Test-Path -LiteralPath (Split-Path -Parent $output) -PathType Container)) { throw 'Output directory does not exist.' }
Write-Host "Recovering: $candidate"
Write-Host "Candidate bytes: $((Get-Item -LiteralPath $candidate).Length)"
$mountedByUs = New-Object 'System.Collections.Generic.List[string]'
function Open-Iso([string]$Path) {
    if (-not (Get-DiskImage -ImagePath $Path).Attached) {
        Mount-DiskImage -ImagePath $Path -Access ReadOnly | Out-Null
        $mountedByUs.Add($Path)
    }
    for ($i = 0; $i -lt 15; $i++) {
        $v = @(Get-DiskImage -ImagePath $Path | Get-Volume | Where-Object { $_.DriveLetter })
        if ($v.Count -eq 1) { return ($v[0].DriveLetter + ':\') }
        Start-Sleep -Seconds 1
    }
    throw "Cannot obtain mounted drive letter: $Path"
}
function Hash([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { throw "Missing file: $Path" }
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
}
$count = 0
try {
    $original = Open-Iso $source
    $result = Open-Iso $candidate
    $files = @(Get-ChildItem -LiteralPath $original -Recurse -File -Force)
    if ($files.Count -eq 0) { throw 'Original ISO appears empty.' }
    $expected = @{}
    Write-Host "Comparing $($files.Count) original Windows files. This can take several minutes."
    foreach ($f in $files) {
        $relative = $f.FullName.Substring($original.Length)
        $expected[$relative] = $true
        $count++
        Write-Progress -Activity 'Comparing original Windows files' -Status "$count of $($files.Count): $relative" -PercentComplete (100 * $count / $files.Count)
        if ((Hash $f.FullName) -ne (Hash (Join-Path $result $relative))) { throw "Windows file mismatch: $relative" }
    }
    Write-Progress -Activity 'Comparing original Windows files' -Completed
    foreach ($relative in @('sources\$OEM$\$1\Ninja-OS\NinjaLauncher.exe','sources\$OEM$\$1\Ninja-OS\README.txt')) {
        if ((Hash (Join-Path $stage $relative)) -ne (Hash (Join-Path $result $relative))) { throw "Ninja-OS payload mismatch: $relative" }
        $expected[$relative] = $true
        $count++
    }
    foreach ($f in (Get-ChildItem -LiteralPath $result -Recurse -File -Force)) {
        $relative = $f.FullName.Substring($result.Length)
        if (-not $expected.ContainsKey($relative)) { throw "Unexpected extra ISO file: $relative" }
    }
    Write-Host "PASS: $count files verified."
} finally {
    foreach ($p in $mountedByUs) { Dismount-DiskImage -ImagePath $p -ErrorAction Continue | Out-Null }
}
Write-Host 'Hashing ISO images and copying verified candidate. Original and temporary files will be retained.'
$sourceHash = Hash $source
$candidateHash = Hash $candidate
[IO.File]::Copy($candidate,$output,$false)
if ((Hash $output) -ne $candidateHash) { throw 'Output copy hash mismatch. Do not boot the output.' }
@("SOURCE SHA256: $sourceHash","OUTPUT SHA256: $candidateHash","Verified file count: $count",'Boot/install test: NOT RUN') | Set-Content -LiteralPath "$output.sha256.txt" -Encoding ASCII
Write-Host "Verified ISO: $output"
Write-Host 'Next: boot and install in a fresh VM.'
