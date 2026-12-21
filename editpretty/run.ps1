# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$File = 'examples/hello.c',
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [switch]$Compile,
    [int]$Width = 1180,
    [int]$Height = 820,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch editpretty. Native Windows uses editpretty.exe (build with
# build.ps1; no WSL or X server needed). -Wsl keeps the legacy WSLg launch of
# the Linux ELF (build that with build.ps1 -Target linux).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

if (-not $Wsl) {
    $exe = Join-Path $root 'editpretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "editpretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = @('--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($Compile) { $argList += '--compile' }
    if ($File) {
        if ([System.IO.Path]::IsPathRooted($File)) { $full = [System.IO.Path]::GetFullPath($File) }
        else { $full = [System.IO.Path]::GetFullPath((Join-Path $root $File)) }
        $argList += $full
    }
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
    Write-Host "Launched editpretty natively$(if ($File) { " ($File)" })."
    exit 0
}

# --- Legacy WSL / WSLg launch ----------------------------------------------
$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the editpretty path in WSL distro '$Distro'."; exit 1 }

if (-not $File) { $File = 'examples/hello.c' }
if ([System.IO.Path]::IsPathRooted($File)) {
    $fileUnix = (& wsl -d $Distro -- wslpath -a -u ($File -replace '\\', '/') 2>$null | Select-Object -First 1)
} else {
    $fileUnix = "$rootUnix/$($File -replace '\\', '/')"
}

$extra = ''
if ($Compile) { $extra += ' --compile' }
$cmd = "cd '$rootUnix' && if [ ! -x ./editpretty ]; then echo 'editpretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./editpretty --theme $Theme --width $Width --height $Height$extra '$fileUnix'"

if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched editpretty ($File) in WSLg."
}
