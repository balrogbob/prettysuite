# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$Check = 'examples\checksums.sha256',
    [string[]]$Paths = @(),
    [ValidateSet('md5', 'sha1', 'sha256', 'sha512')]
    [string]$Algo = 'sha256',
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1280,
    [int]$Height = 840,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch checksumpretty. Native Windows uses checksumpretty.exe.
# With no -Paths it opens/verifies -Check (default examples\checksums.sha256);
# pass -Paths file1,folder2 to add/hash those targets instead.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $Paths -and -not $Check) { $Check = 'examples\checksums.sha256' }

function Resolve-FromRoot([string]$p) {
    if (-not $p) { return '' }
    if ([System.IO.Path]::IsPathRooted($p)) { return [System.IO.Path]::GetFullPath($p) }
    return [System.IO.Path]::GetFullPath((Join-Path $root $p))
}

function Build-Args([scriptblock]$convert) {
    $a = @()
    if ($Paths.Count -gt 0) {
        $a += @('--algo', $Algo)
        foreach ($p in $Paths) { $a += (& $convert $p) }
    } else {
        $a += @('--check', (& $convert $Check))
    }
    $a += @('--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($Render) { $a += @('--render', (& $convert $Render)) }
    return $a
}

if (-not $Wsl) {
    $exe = Join-Path $root 'checksumpretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "checksumpretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = Build-Args { param($p) Resolve-FromRoot $p }
    function Quote-Arg([string]$s) {
        if ($s -eq '') { return '""' }
        if ($s -match '[\s"]') { return '"' + ($s -replace '"', '\"') + '"' }
        return $s
    }
    $argLine = ($argList | ForEach-Object { Quote-Arg $_ }) -join ' '
    if ($Wait) {
        $p = Start-Process -FilePath $exe -ArgumentList $argLine -WorkingDirectory $root -Wait -PassThru
        exit $p.ExitCode
    }
    Start-Process -FilePath $exe -ArgumentList $argLine -WorkingDirectory $root | Out-Null
    Write-Host "Launched checksumpretty natively."
    exit 0
}

$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the checksumpretty path in WSL distro '$Distro'."; exit 1 }
function Convert-ToUnix([string]$s) {
    if (-not $s) { return '' }
    if ([System.IO.Path]::IsPathRooted($s)) {
        return (& wsl -d $Distro -- wslpath -a -u ($s -replace '\\', '/') 2>$null | Select-Object -First 1)
    }
    return ($s -replace '\\', '/')
}
function Bash-Quote([string]$s) {
    return "'" + ($s.Replace("'", "'\''")) + "'"
}
$opts = Build-Args { param($p) Convert-ToUnix $p }
$cmd = "cd $(Bash-Quote $rootUnix) && if [ ! -x ./checksumpretty ]; then echo 'checksumpretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./checksumpretty"
foreach ($a in $opts) { $cmd += ' ' + (Bash-Quote $a) }
if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched checksumpretty in WSLg."
}
