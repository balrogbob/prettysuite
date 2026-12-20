# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$File = 'examples/sample.zip',
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Select = '',
    [int]$Width = 1180,
    [int]$Height = 820,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait
)

# run.ps1 - launch shrinkpretty inside Ubuntu WSL (WSLg shows the window on Windows).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the shrinkpretty path in WSL distro '$Distro'."; exit 1 }

$fileUnix = ''
if ($File) {
    if ([System.IO.Path]::IsPathRooted($File)) {
        $fileUnix = (& wsl -d $Distro -- wslpath -a -u ($File -replace '\\', '/') 2>$null | Select-Object -First 1)
    } else {
        $fileUnix = "$rootUnix/$($File -replace '\\', '/')"
    }
}

$extra = ''
if ($Select) { $extra += " --select '$($Select -replace "'", "'\\''")'" }
$fileArg = ''
if ($fileUnix) { $fileArg = " '$fileUnix'" }
$cmd = "cd '$rootUnix' && if [ ! -x ./shrinkpretty ]; then echo 'shrinkpretty not built yet - run ./build.ps1 first' >&2; exit 1; fi; exec ./shrinkpretty --theme $Theme --width $Width --height $Height$extra$fileArg"

if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched shrinkpretty ($File) in WSLg."
}
