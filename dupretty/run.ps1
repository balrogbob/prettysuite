# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$Folder = 'examples\sample',
    [ValidateSet('treemap', 'sunburst', 'largest')]
    [string]$View = 'treemap',
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1280,
    [int]$Height = 840,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch dupretty. Native Windows uses dupretty.exe (build with
# build.ps1). -Wsl keeps the legacy WSLg launch of the Linux ELF.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Resolve-FromRoot([string]$p) {
    if (-not $p) { return '' }
    if ([System.IO.Path]::IsPathRooted($p)) { return [System.IO.Path]::GetFullPath($p) }
    return [System.IO.Path]::GetFullPath((Join-Path $root $p))
}

if (-not $Wsl) {
    $exe = Join-Path $root 'dupretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "dupretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = @('--view', $View, '--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($Render) { $argList += @('--render', (Resolve-FromRoot $Render)) }
    if ($Folder) { $argList += (Resolve-FromRoot $Folder) }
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
    Write-Host "Launched dupretty natively."
    exit 0
}

$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the dupretty path in WSL distro '$Distro'."; exit 1 }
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
$opts = @('--view', $View, '--theme', $Theme, '--width', "$Width", '--height', "$Height")
if ($Render) { $opts += @('--render', (Convert-ToUnixFile $Render)) }
if ($Folder) { $opts += (Convert-ToUnixFile $Folder) }
$cmd = "cd $(Bash-Quote $rootUnix) && if [ ! -x ./dupretty ]; then echo 'dupretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./dupretty"
foreach ($a in $opts) { $cmd += ' ' + (Bash-Quote $a) }
if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched dupretty in WSLg."
}
