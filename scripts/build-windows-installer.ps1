#requires -Version 5.1
<#
.SYNOPSIS
Build the Windows x64 Pretty Suite installer with Inno Setup 7.
.DESCRIPTION
Refuses Inno Setup 6 (the 32-bit compiler that triggers Defender flags in the
old local setup). Install the signed 64-bit Inno Setup 7 from
https://jrsoftware.org/isdl.php or let the release workflow install it.
#>
param(
    [string]$Version = '1.0.0',
    [string]$OutputDir = '',
    [string]$Iscc = '',
    [string]$RepoRoot = ''
)
$ErrorActionPreference = 'Stop'
if (-not $RepoRoot) { $RepoRoot = Split-Path -Parent $PSScriptRoot }
$RepoRoot = (Resolve-Path -LiteralPath $RepoRoot).Path
if (-not $OutputDir) { $OutputDir = Join-Path $RepoRoot 'dist\release' }
$OutputDir = [IO.Path]::GetFullPath($OutputDir)
$Version = $Version.Trim()
if ($Version.StartsWith('v')) { $Version = $Version.Substring(1) }
if ($Version -notmatch '^[0-9]+\.[0-9]+\.[0-9]+([-.][0-9A-Za-z.-]+)?$') {
    throw "Installer version must look like 1.0.0 or 1.0.0-rc.1 (got '$Version')"
}
if (-not $Iscc) {
    foreach ($name in @('INNO_SETUP_ISCC', 'PRETTY_ISCC')) {
        $v = [Environment]::GetEnvironmentVariable($name)
        if ($v -and (Test-Path -LiteralPath $v -PathType Leaf)) { $Iscc = $v; break }
    }
}
if (-not $Iscc) {
    $candidates = @(
        (Join-Path $env:ProgramFiles 'Inno Setup 7\ISCC.exe'),
        (Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 7\ISCC.exe'),
        (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 7\ISCC.exe')
    )
    foreach ($c in $candidates) { if ($c -and (Test-Path -LiteralPath $c -PathType Leaf)) { $Iscc = $c; break } }
}
if (-not $Iscc) {
    $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($cmd) { $Iscc = $cmd.Source }
}
if (-not $Iscc -or -not (Test-Path -LiteralPath $Iscc -PathType Leaf)) {
    throw 'Inno Setup 7 ISCC.exe not found. Install Signed 64-bit Inno Setup 7 or pass -Iscc / set INNO_SETUP_ISCC. Inno Setup 6 is intentionally rejected.'
}
$Iscc = (Resolve-Path -LiteralPath $Iscc).Path
# ISCC.exe carries no useful Win32 FileVersion resource; its banner is the
# authoritative compiler version (Inno Setup 6 prints "Inno Setup 6 ...").
$oldEap = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
$banner = (& $Iscc /? 2>&1 | Out-String)
$ErrorActionPreference = $oldEap
if ($banner -notmatch 'Inno Setup 7 Command-Line Compiler') {
    throw "Refusing compiler at $Iscc; Pretty Suite requires Inno Setup 7 (the old 32-bit Inno Setup 6 compiler is not acceptable)."
}
$isX64Edition = Test-Path -LiteralPath (Join-Path (Split-Path -Parent $Iscc) 'is7z-x64.dll') -PathType Leaf
Write-Host "[inno] $Iscc (Inno Setup 7 $(if ($isX64Edition) { 'x64 edition' } else { '32-bit edition' }), building 64-bit installer)"
$rose = $Version -replace '-.*$', ''
$parts = @($rose -split '\.')
while ($parts.Count -lt 4) { $parts += '0' }
if ($parts.Count -gt 4) { $parts = $parts[0..3] }
$numeric = $parts -join '.'
if ($numeric -notmatch '^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$') { throw "Could not derive numeric installer version from '$Version'" }
$apps = 'bcpretty','checksumpretty','datepretty','diffpretty','docpretty','dupretty','editpretty','filepretty','hexpretty','jsonpretty','logpretty','mdpretty','netpretty','paintpretty','prettybox','prettyhub','searchpretty','sedpretty','shellpretty','shrinkpretty','slidepretty','tablepretty','toppretty'
$missing = @()
foreach ($app in $apps) { if (-not (Test-Path -LiteralPath (Join-Path $RepoRoot "$app\$app.exe") -PathType Leaf)) { $missing += "$app\$app.exe" } }
if ($missing.Count -gt 0) { throw "Missing built Windows binaries: $($missing -join ', '). Run scripts\build-all.ps1 -Target windows first." }
if (-not (Test-Path -LiteralPath (Join-Path $RepoRoot 'installer\windows\pretty-suite.iss') -PathType Leaf)) { throw 'Missing installer\windows\pretty-suite.iss' }
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
$iss = Join-Path $RepoRoot 'installer\windows\pretty-suite.iss'
& $Iscc "/DAppVersion=$Version" "/DAppVersionNumeric=$numeric" "/DRepoRoot=$RepoRoot" "/DOutputDir=$OutputDir" $iss
if ($LASTEXITCODE -ne 0) { throw "ISCC failed with exit code $LASTEXITCODE" }
$setup = Join-Path $OutputDir "PrettySuite-Setup-$Version-windows-x64.exe"
if (-not (Test-Path -LiteralPath $setup -PathType Leaf)) { throw "Expected installer was not produced: $setup" }
$fi = Get-Item -LiteralPath $setup
$sha = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Host ("[ok] {0} ({1:N0} bytes, SHA256 {2})" -f $fi.FullName, $fi.Length, $sha)
