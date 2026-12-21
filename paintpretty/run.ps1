# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$File = '',
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1280,
    [int]$Height = 860,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch paintpretty. Native Windows uses paintpretty.exe (build with
# build.ps1; no WSL or X server needed). -Wsl keeps the legacy WSLg launch of
# the Linux ELF (build that with build.ps1 -Target linux).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

if (-not $Wsl) {
    $exe = Join-Path $root 'paintpretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "paintpretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = @('--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($Render) {
        $fullRender = if ([System.IO.Path]::IsPathRooted($Render)) { $Render }
                      else { Join-Path $root $Render }
        $argList += @('--render', $fullRender)
    }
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
    Write-Host "Launched paintpretty natively$(if ($File) { " ($File)" })."
    exit 0
}

# --- Legacy WSL / WSLg launch ----------------------------------------------
$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the paintpretty path in WSL distro '$Distro'."; exit 1 }

$extra = ''
if ($Render) {
    if ([System.IO.Path]::IsPathRooted($Render)) {
        $renderUnix = (& wsl -d $Distro -- wslpath -a -u ($Render -replace '\\', '/') 2>$null | Select-Object -First 1)
    } else {
        $renderUnix = "$rootUnix/$($Render -replace '\\', '/')"
    }
    $extra += " --render '$renderUnix'"
}
$fileUnix = ''
if ($File) {
    if ([System.IO.Path]::IsPathRooted($File)) {
        $fileUnix = (& wsl -d $Distro -- wslpath -a -u ($File -replace '\\', '/') 2>$null | Select-Object -First 1)
    } else {
        $fileUnix = "$rootUnix/$($File -replace '\\', '/')"
    }
}
$cmd = "cd '$rootUnix' && if [ ! -x ./paintpretty ]; then echo 'paintpretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./paintpretty --theme $Theme --width $Width --height $Height$extra" + $(if ($fileUnix) { " '$fileUnix'" } else { '' })

if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched paintpretty$(if ($File) { " ($File)" }) in WSLg."
}
