# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$Left = 'examples',
    [string]$Right = '',
    [string]$Select = '',
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1280,
    [int]$Height = 840,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch filepretty. Native Windows uses filepretty.exe (build with
# build.ps1; no WSL or X server needed). -Wsl keeps the legacy WSLg launch of
# the Linux ELF (build that with build.ps1 -Target linux).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

if (-not $Wsl) {
    $exe = Join-Path $root 'filepretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "filepretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = @('--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($Render) {
        $fullRender = if ([System.IO.Path]::IsPathRooted($Render)) { $Render }
                      else { Join-Path $root $Render }
        $argList += @('--render', $fullRender)
    }
    if ($Left) {
        $fullLeft = if ([System.IO.Path]::IsPathRooted($Left)) { [System.IO.Path]::GetFullPath($Left) }
                    else { [System.IO.Path]::GetFullPath((Join-Path $root $Left)) }
        $argList += @('--left', $fullLeft)
    }
    if ($Right) {
        $fullRight = if ([System.IO.Path]::IsPathRooted($Right)) { [System.IO.Path]::GetFullPath($Right) }
                     else { [System.IO.Path]::GetFullPath((Join-Path $root $Right)) }
        $argList += @('--right', $fullRight)
    }
    if ($Select) { $argList += @('--select', $Select) }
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
    Write-Host "Launched filepretty natively$(if ($Left) { " ($Left)" })."
    exit 0
}

# --- Legacy WSL / WSLg launch ----------------------------------------------
$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the filepretty path in WSL distro '$Distro'."; exit 1 }

function Convert-ToUnix([string]$s) {
    if (-not $s) { return '' }
    if ([System.IO.Path]::IsPathRooted($s)) {
        return (& wsl -d $Distro -- wslpath -a -u ($s -replace '\\', '/') 2>$null | Select-Object -First 1)
    }
    return $s
}
$extra = ''
if ($Render) {
    $renderUnix = Convert-ToUnix $Render
    if (-not [System.IO.Path]::IsPathRooted($Render)) { $renderUnix = "$rootUnix/$($Render -replace '\\', '/')" }
    $extra += " --render '$renderUnix'"
}
if ($Left) {
    $leftUnix = Convert-ToUnix $Left
    $extra += " --left '$leftUnix'"
}
if ($Right) {
    $rightUnix = Convert-ToUnix $Right
    $extra += " --right '$rightUnix'"
}
if ($Select) { $extra += " --select '$Select'" }
$cmd = "cd '$rootUnix' && if [ ! -x ./filepretty ]; then echo 'filepretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./filepretty --theme $Theme --width $Width --height $Height$extra"

if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched filepretty$(if ($Left) { " ($Left)" }) in WSLg."
}
