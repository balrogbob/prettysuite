# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$File = '',
    [switch]$Sheet,
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1280,
    [int]$Height = 840,
    [string]$Delimiter = '',
    [switch]$NoHeader,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch tablepretty. Native Windows uses tablepretty.exe (build
# with build.ps1). -Sheet launches the spreadsheet face; -Wsl keeps the WSLg
# launch of the Linux ELF.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $File) {
    if ($Sheet) { $File = 'examples\budget.ptable' } else { $File = 'examples\sample.csv' }
}

function Resolve-FromRoot([string]$p) {
    if (-not $p) { return '' }
    if ([System.IO.Path]::IsPathRooted($p)) { return [System.IO.Path]::GetFullPath($p) }
    return [System.IO.Path]::GetFullPath((Join-Path $root $p))
}

if (-not $Wsl) {
    $exe = Join-Path $root 'tablepretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "tablepretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = @()
    if ($Sheet) { $argList += '--sheet' }
    $argList += @('--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if (-not $Sheet) {
        if ($Delimiter) { $argList += @('--delimiter', $Delimiter) }
        if ($NoHeader) { $argList += '--no-header' }
    }
    if ($Render) { $argList += @('--render', (Resolve-FromRoot $Render)) }
    if ($File) { $argList += (Resolve-FromRoot $File) }
    function Quote-Arg([string]$s) {
        if ($s -eq '') { return '""' }
        if ($s -match '[\s"]') { return '"' + ($s -replace '"', '\"') + '"' }
        return $s
    }
    $argLine = ($argList | ForEach-Object { Quote-Arg $_ }) -join ' '
    if ($Wait) {
        # Start-Process -Wait is required for a GUI-subsystem exe: calling it
        # with & can return before the process exits in Windows PowerShell.
        $p = Start-Process -FilePath $exe -ArgumentList $argLine -WorkingDirectory $root -Wait -PassThru
        exit $p.ExitCode
    }
    Start-Process -FilePath $exe -ArgumentList $argLine -WorkingDirectory $root | Out-Null
    Write-Host "Launched tablepretty natively."
    exit 0
}

$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the tablepretty path in WSL distro '$Distro'."; exit 1 }
function Convert-ToUnixFile([string]$s) {
    if (-not $s) { return '' }
    if ([System.IO.Path]::IsPathRooted($s)) {
        return (& wsl -d $Distro -- wslpath -a -u ($s -replace '\\', '/') 2>$null | Select-Object -First 1)
    }
    return ($s -replace '\\', '/')
}
function Bash-Quote([string]$s) {
    return "'" + ($s.Replace("'", "'\''")) + "'"
}
$opts = @()
if ($Sheet) { $opts += '--sheet' }
$opts += @('--theme', $Theme, '--width', "$Width", '--height', "$Height")
if (-not $Sheet) {
    if ($Delimiter) { $opts += @('--delimiter', $Delimiter) }
    if ($NoHeader) { $opts += '--no-header' }
}
if ($Render) { $opts += @('--render', (Convert-ToUnixFile $Render)) }
if ($File) { $opts += (Convert-ToUnixFile $File) }
$cmd = "cd $(Bash-Quote $rootUnix) && if [ ! -x ./tablepretty ]; then echo 'tablepretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./tablepretty"
foreach ($a in $opts) { $cmd += ' ' + (Bash-Quote $a) }
if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched tablepretty in WSLg."
}
