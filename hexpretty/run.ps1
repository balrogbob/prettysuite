# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$File = 'examples\sample.bin',
    [string]$Goto = '',
    [string]$Annotate = '',
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1280,
    [int]$Height = 840,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch hexpretty. Native Windows uses hexpretty.exe (build with
# build.ps1; no WSL or X server needed). -Wsl keeps the legacy WSLg launch of
# the Linux ELF (build that with build.ps1 -Target linux).
# -File '' opens with no file; -Goto 0x40 moves the cursor; -Annotate
# '0x40:note' adds an annotation (used for docs/tests).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Resolve-FromRoot([string]$p) {
    if (-not $p) { return '' }
    if ([System.IO.Path]::IsPathRooted($p)) { return [System.IO.Path]::GetFullPath($p) }
    return [System.IO.Path]::GetFullPath((Join-Path $root $p))
}

if (-not $Wsl) {
    $exe = Join-Path $root 'hexpretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "hexpretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = @('--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($Goto) { $argList += @('--goto', $Goto) }
    if ($Annotate) { $argList += @('--annotate', $Annotate) }
    if ($Render) { $argList += @('--render', (Resolve-FromRoot $Render)) }
    if ($File) { $argList += (Resolve-FromRoot $File) }
    if ($Wait) {
        & $exe @argList
        exit $LASTEXITCODE
    }
    function Quote-Arg([string]$s) {
        if ($s -eq '') { return '""' }
        if ($s -match '[\s"]') { return '"' + ($s -replace '"', '\"') + '"' }
        return $s
    }
    $argLine = ($argList | ForEach-Object { Quote-Arg $_ }) -join ' '
    Start-Process -FilePath $exe -ArgumentList $argLine -WorkingDirectory $root | Out-Null
    Write-Host "Launched hexpretty natively."
    exit 0
}

# --- Legacy WSL / WSLg launch ----------------------------------------------
$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the hexpretty path in WSL distro '$Distro'."; exit 1 }

function Convert-ToUnixFile([string]$s) {
    if (-not $s) { return '' }
    if ([System.IO.Path]::IsPathRooted($s)) {
        return (& wsl -d $Distro -- wslpath -a -u ($s -replace '\\', '/') 2>$null | Select-Object -First 1)
    }
    return "$rootUnix/$($s -replace '\\', '/')"
}
function Bash-Quote([string]$s) {
    "'" + ($s -replace "'", "'\''") + "'"
}
$parts = @("cd $(Bash-Quote $rootUnix)", '&&', 'if', '[', '!', '-x', './hexpretty', '];', 'then', 'echo', "'hexpretty not built for Linux yet - run .\build.ps1 -Target linux first'", '>&2;', 'exit', '1;', 'fi;', 'exec', './hexpretty')
$opts = @('--theme', $Theme, '--width', "$Width", '--height', "$Height")
if ($Goto) { $opts += @('--goto', $Goto) }
if ($Annotate) { $opts += @('--annotate', $Annotate) }
if ($Render) {
    $renderUnix = Convert-ToUnixFile $Render
    $opts += @('--render', $renderUnix)
}
if ($File) {
    $fileUnix = Convert-ToUnixFile $File
    $opts += $fileUnix
}
$cmd = ($parts + ($opts | ForEach-Object { Bash-Quote $_ })) -join ' '
if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched hexpretty in WSLg."
}
