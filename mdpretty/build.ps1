# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
#
# build.ps1 - compile mdpretty's C sources with AndoC and link the Linux ELF.
#
# Usage:
#   ./build.ps1
#   ./build.ps1 -Clean
#   ./build.ps1 -Andoc C:\tools\andoc.exe -Sysroot C:\tools\andoc-sysroot
#
# prettysuite vendors a pinned AndoC under ../vendor/andoc/. By default this
# script uses it, then legacy local placements (andoc-windows-x86_64\andoc.exe,
# andoc.exe), then PATH. -Andoc and the ANDOC / EDITPRETTY_ANDOC environment
# variables override the search. The first build also populates a Linux sysroot
# (project .sysroot/, the shared repository ../.sysroot/, or one created from
# your Ubuntu WSL distribution) so the Windows AndoC can compile against and
# link with that system's glibc.
param(
    [switch]$Clean,
    [string]$Andoc = '',
    [string]$Sysroot = '',
    [string]$Distro = 'Ubuntu'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = Join-Path $root 'src'
$build = Join-Path $root 'build'

# --- Locate AndoC -----------------------------------------------------------
if (-not $Andoc) {
    $envAndoc = $env:ANDOC
    if (-not $envAndoc) { $envAndoc = $env:EDITPRETTY_ANDOC }
    if ($envAndoc -and (Test-Path -LiteralPath $envAndoc)) { $Andoc = $envAndoc }
}
if (-not $Andoc) {
    $candidates = @(
        (Join-Path $root '..\vendor\andoc\andoc.exe'),
        (Join-Path $root '..\..\vendor\andoc\andoc.exe'),
        (Join-Path $root 'andoc-windows-x86_64\andoc.exe'),
        (Join-Path $root 'andoc.exe')
    )
    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath $candidate) { $Andoc = $candidate; break }
    }
}
if (-not $Andoc) {
    $cmd = Get-Command andoc.exe -ErrorAction SilentlyContinue
    if (-not $cmd) { $cmd = Get-Command andoc -ErrorAction SilentlyContinue }
    if ($cmd) { $Andoc = $cmd.Source }
}
if (-not $Andoc -or -not (Test-Path -LiteralPath $Andoc)) {
    Write-Host 'error: AndoC was not found.' -ForegroundColor Red
    Write-Host '  Expected the vendored compiler at ..\vendor\andoc\andoc.exe,'
    Write-Host '  or pass -Andoc <path-to-andoc.exe>. See https://github.com/balrogbob/AndoC.'
    exit 1
}
$Andoc = (Resolve-Path -LiteralPath $Andoc).Path
Write-Host "[andoc] $Andoc"

# --- Locate or create the Linux sysroot ------------------------------------
$sysrootGiven = [bool]$Sysroot
if (-not $Sysroot) {
    $envSysroot = $env:ANDOC_SYSROOT
    if (-not $envSysroot) { $envSysroot = $env:EDITPRETTY_SYSROOT }
    if ($envSysroot -and (Test-Path -LiteralPath $envSysroot)) { $Sysroot = $envSysroot }
}
if (-not $Sysroot) {
    $local = Join-Path $root '.sysroot'
    $shared = Join-Path $root '..\.sysroot'
    if (Test-Path -LiteralPath (Join-Path $local 'usr\include\stdio.h')) { $Sysroot = $local }
    elseif (Test-Path -LiteralPath (Join-Path $shared 'usr\include\stdio.h')) {
        $Sysroot = (Resolve-Path -LiteralPath $shared).Path
        Write-Host "[sysroot] using $Sysroot"
    } else { $Sysroot = $local }
}
$libdir = Join-Path $Sysroot 'usr\lib\x86_64-linux-gnu'
$incdir = Join-Path $Sysroot 'usr\include'
$need = @(
    (Join-Path $incdir 'stdio.h'),
    (Join-Path $incdir 'x86_64-linux-gnu\sys\socket.h'),
    (Join-Path $libdir 'crt1.o'),
    (Join-Path $libdir 'crti.o'),
    (Join-Path $libdir 'crtn.o'),
    (Join-Path $libdir 'libc.so.6'),
    (Join-Path $libdir 'libm.so.6')
)
function Test-Sysroot {
    param([string[]]$Files)
    foreach ($f in $Files) { if (-not (Test-Path -LiteralPath $f)) { return $false } }
    return $true
}
if (-not (Test-Sysroot $need) -and -not $sysrootGiven) {
    $wslCmd = Get-Command wsl.exe -ErrorAction SilentlyContinue
    if ($wslCmd) {
        Write-Host "[sysroot] creating $Sysroot from WSL distro '$Distro'..."
        $rootUnix = (& wsl.exe -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
        if ($rootUnix) {
            & wsl.exe -d $Distro -- bash "$rootUnix/scripts/make-sysroot.sh"
            if ($LASTEXITCODE -ne 0) {
                Write-Host 'error: scripts/make-sysroot.sh failed.' -ForegroundColor Red
                exit 1
            }
        }
    }
}
if (-not (Test-Sysroot $need)) {
    Write-Host "error: Linux sysroot not found or incomplete at $Sysroot" -ForegroundColor Red
    Write-Host '  Run once inside Ubuntu WSL:  bash scripts/make-sysroot.sh'
    Write-Host '  or pass -Sysroot <dir> pointing at a prepared sysroot.'
    exit 1
}
$Sysroot = (Resolve-Path -LiteralPath $Sysroot).Path
$libdir = Join-Path $Sysroot 'usr\lib\x86_64-linux-gnu'

# --- Compile ----------------------------------------------------------------
if ($Clean -and (Test-Path -LiteralPath $build)) { Remove-Item -LiteralPath $build -Recurse -Force }
New-Item -ItemType Directory -Force -Path $build | Out-Null

$units = @('md', 'font', 'gfx', 'layout', 'x11', 'app')
$objects = @()
foreach ($u in $units) {
    $srcFile = Join-Path $src "$u.c"
    $objFile = Join-Path $build "$u.o"
    Write-Host ("[andoc] {0}.c -> build/{0}.o" -f $u)
    & $Andoc -O2 -std=c11 -I $src "--sysroot=$Sysroot" -c $srcFile -o $objFile
    if ($LASTEXITCODE -ne 0) { Write-Host "error: compile failed: $u.c" -ForegroundColor Red; exit 1 }
    $objects += $objFile
}

# --- Link -------------------------------------------------------------------
$crt1 = Join-Path $libdir 'crt1.o'
$crti = Join-Path $libdir 'crti.o'
$crtn = Join-Path $libdir 'crtn.o'
$libc = Join-Path $libdir 'libc.so.6'
$libm = Join-Path $libdir 'libm.so.6'

$out = Join-Path $root 'mdpretty'
Write-Host '[andoc] linking mdpretty'
$linkArgs = @('-nostdlib', '-o', $out, $crt1, $crti) + $objects + @($libc, $libm, $crtn)
& $Andoc @linkArgs
if ($LASTEXITCODE -ne 0) { Write-Host 'error: link failed' -ForegroundColor Red; exit 1 }

$size = (Get-Item -LiteralPath $out).Length
Write-Host ("[ok] {0} ({1:N0} bytes)" -f $out, $size)
Write-Host '     Launch it with:  ./run.ps1            (or inside WSL: ./run.sh docs/demo.md)'
