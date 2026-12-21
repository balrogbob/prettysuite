# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$Left = 'examples\left.c',
    [string]$Right = 'examples\right.c',
    [switch]$Unified,
    [switch]$IgnoreWS,
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1280,
    [int]$Height = 840,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch diffpretty. Native Windows uses diffpretty.exe (build with
# build.ps1; no WSL or X server needed). -Wsl keeps the legacy WSLg launch of
# the Linux ELF (build that with build.ps1 -Target linux).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

if (-not $Wsl) {
    $exe = Join-Path $root 'diffpretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "diffpretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = @('--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($Unified) { $argList += '--unified' }
    if ($IgnoreWS) { $argList += '--ignore-ws' }
    if ($Render) {
        $fullRender = if ([System.IO.Path]::IsPathRooted($Render)) { $Render }
                      else { Join-Path $root $Render }
        $argList += @('--render', $fullRender)
    }
    foreach ($pair in @(@('--left', $Left), @('--right', $Right))) {
        if ($pair[1]) {
            $full = if ([System.IO.Path]::IsPathRooted($pair[1])) { [System.IO.Path]::GetFullPath($pair[1]) }
                    else { [System.IO.Path]::GetFullPath((Join-Path $root $pair[1])) }
            $argList += @($pair[0], $full)
        }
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
    Write-Host "Launched diffpretty natively."
    exit 0
}

# --- Legacy WSL / WSLg launch ----------------------------------------------
$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the diffpretty path in WSL distro '$Distro'."; exit 1 }

function Convert-ToUnix([string]$s) {
    if (-not $s) { return '' }
    if ([System.IO.Path]::IsPathRooted($s)) {
        return (& wsl -d $Distro -- wslpath -a -u ($s -replace '\\', '/') 2>$null | Select-Object -First 1)
    }
    # Default options are relative to the project root.
    return ($s -replace '\\', '/')
}
$extra = ''
if ($Unified) { $extra += ' --unified' }
if ($IgnoreWS) { $extra += ' --ignore-ws' }
if ($Render) {
    $renderUnix = Convert-ToUnix $Render
    if (-not [System.IO.Path]::IsPathRooted($Render)) { $renderUnix = "$rootUnix/$Render" }
    $extra += " --render '$renderUnix'"
}
$leftUnix = Convert-ToUnix $Left
$rightUnix = Convert-ToUnix $Right
if ($leftUnix) { $extra += " --left '$leftUnix'" }
if ($rightUnix) { $extra += " --right '$rightUnix'" }
$cmd = "cd '$rootUnix' && if [ ! -x ./diffpretty ]; then echo 'diffpretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./diffpretty --theme $Theme --width $Width --height $Height$extra"

if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched diffpretty in WSLg."
}
