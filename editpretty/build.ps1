# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
#
# build.ps1 - build editpretty on Windows.
#
# Native Windows (default): AndoC's x86_64-windows-posix target links the BP
# (Balrog POSIX) layer and BX (Balrog X) server into one self-contained .exe.
# No WSL, sysroot or separate CRT link step is needed:
#
#     .\build.ps1              # editpretty.exe, GUI subsystem
#     .\build.ps1 -Console     # console subsystem (useful when debugging)
#     .\build.ps1 -Clean
#
# Linux/WSL ELF (optional, for a real Linux host or WSLg):
#
#     .\build.ps1 -Target linux [-Clean] [-Sysroot <dir>] [-Distro Ubuntu]
#
# prettysuite vendors a pinned AndoC under ../vendor/andoc/. By default this
# script uses it, then legacy local placements, then PATH. -Andoc and the
# ANDOC / MDPRETTY_ANDOC / EDITPRETTY_ANDOC environment variables override the
# search.
param(
    [switch]$Clean,
    [ValidateSet('windows', 'linux')]
    [string]$Target = 'windows',
    [switch]$Console,
    [string]$Andoc = '',
    [string]$Sysroot = '',
    [string]$Distro = 'Ubuntu'
)

$ErrorActionPreference = 'Stop'
$app = 'editpretty'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = Join-Path $root 'src'
$build = Join-Path $root 'build'
$outExe = Join-Path $root "$app.exe"
$outLinux = Join-Path $root $app
$sharedRoot = Join-Path $root '..\shared\prettyui'
$sharedSrc = Join-Path $sharedRoot 'src'
$sharedThirdParty = Join-Path $sharedRoot 'third_party'
$sharedUnits = @('font', 'gfx', 'x11')

# --- Locate AndoC -----------------------------------------------------------
if (-not $Andoc) {
    foreach ($name in @('PRETTY_ANDOC', 'ANDOC', 'MDPRETTY_ANDOC', 'EDITPRETTY_ANDOC', 'SHRINKPRETTY_ANDOC')) {
        $value = [Environment]::GetEnvironmentVariable($name)
        if ($value -and (Test-Path -LiteralPath $value)) { $Andoc = $value; break }
    }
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

# Let an installed-style AndoC package (or an unpacked source tree) find its
# bundled headers and runtime libraries even when launched by full path.
$andocDir = Split-Path -Parent $Andoc
if (-not $env:ANDOC_RESOURCE_DIR -and
    (Test-Path -LiteralPath (Join-Path $andocDir 'include')) -and
    (Test-Path -LiteralPath (Join-Path $andocDir 'lib'))) {
    $env:ANDOC_RESOURCE_DIR = $andocDir
}

# --- Windows native: x86_64-windows-posix -----------------------------------
if ($Target -eq 'windows') {
    if ($Clean) {
        if (Test-Path -LiteralPath $build) { Remove-Item -LiteralPath $build -Recurse -Force }
        if (Test-Path -LiteralPath $outExe) { Remove-Item -LiteralPath $outExe -Force }
    }
    $sources = @(Get-ChildItem -LiteralPath $src -Filter *.c |
        Sort-Object Name |
        ForEach-Object { $_.FullName })
    $sources += @($sharedUnits | ForEach-Object { Join-Path $sharedSrc "$_.c" })
    if ($sources.Count -eq 0) {
        Write-Host "error: no C sources found in $src" -ForegroundColor Red
        exit 1
    }
    $mode = if ($Console) { 'console' } else { 'GUI' }
    Write-Host ("[andoc] x86_64-windows-posix -> $app.exe ({0} sources, $mode subsystem)" -f $sources.Count)
    $a = @('--target=x86_64-windows-posix', '-O2', '-std=c11')
    if (-not $Console) { $a += '-mwindows' }
    $a += @('-I', $src, '-I', $sharedSrc, '-I', $sharedThirdParty)
    $a += $sources
    $a += @('-o', $outExe, '-lm')
    & $Andoc @a
    if ($LASTEXITCODE -ne 0) {
        Write-Host "error: compile failed: $app.exe" -ForegroundColor Red
        exit 1
    }
    $size = (Get-Item -LiteralPath $outExe).Length
    Write-Host ("[ok] {0} ({1:N0} bytes)" -f $outExe, $size)
    Write-Host ("     Launch it with:  .\run.ps1  (native Windows, no WSL)")
    exit 0
}

# --- Linux / WSL: compile objects, then link with the Linux sysroot ---------
$sysrootGiven = [bool]$Sysroot
if (-not $Sysroot) {
    foreach ($name in @('PRETTY_SYSROOT', 'ANDOC_SYSROOT', 'MDPRETTY_SYSROOT', 'EDITPRETTY_SYSROOT', 'SHRINKPRETTY_SYSROOT')) {
        $value = [Environment]::GetEnvironmentVariable($name)
        if ($value -and (Test-Path -LiteralPath $value)) { $Sysroot = $value; break }
    }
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

if ($Clean -and (Test-Path -LiteralPath $build)) { Remove-Item -LiteralPath $build -Recurse -Force }
New-Item -ItemType Directory -Force -Path $build | Out-Null

$units = @('md', 'font', 'gfx', 'layout', 'x11', 'highlight', 'editor', 'compiler', 'app')
$objects = @()
foreach ($u in $units) {
    $isShared = $sharedUnits -contains $u
    $srcFile = if ($isShared) { Join-Path $sharedSrc "$u.c" } else { Join-Path $src "$u.c" }
    $objFile = Join-Path $build "$u.o"
    $from = if ($isShared) { 'shared/prettyui/src' } else { 'src' }
    Write-Host ("[andoc] $from/{0}.c -> build/{0}.o" -f $u)
    & $Andoc --target=x86_64-linux-gnu -O2 -std=c11 -I $src -I $sharedSrc -I $sharedThirdParty "--sysroot=$Sysroot" -c $srcFile -o $objFile
    if ($LASTEXITCODE -ne 0) { Write-Host "error: compile failed: $u.c" -ForegroundColor Red; exit 1 }
    $objects += $objFile
}

$crt1 = Join-Path $libdir 'crt1.o'
$crti = Join-Path $libdir 'crti.o'
$crtn = Join-Path $libdir 'crtn.o'
$libc = Join-Path $libdir 'libc.so.6'
$libm = Join-Path $libdir 'libm.so.6'

Write-Host "[andoc] linking $app (Linux ELF)"
$linkArgs = @('-nostdlib', '-o', $outLinux, $crt1, $crti) + $objects + @($libc, $libm, $crtn)
& $Andoc --target=x86_64-linux-gnu @linkArgs
if ($LASTEXITCODE -ne 0) { Write-Host 'error: link failed' -ForegroundColor Red; exit 1 }

$size = (Get-Item -LiteralPath $outLinux).Length
Write-Host ("[ok] {0} ({1:N0} bytes)" -f $outLinux, $size)
Write-Host '     Launch it with:  .\run.ps1 -Wsl   (or inside WSL: ./run.sh)'
