# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$File = 'examples\sample.json',
    [string]$Compare = '',
    [ValidateSet('', 'tree', 'source', 'diff')]
    [string]$View = '',
    [ValidateSet('2', '4', 'tab')]
    [string]$Indent = '2',
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1280,
    [int]$Height = 840,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch jsonpretty. Defaults to the sample file in Tree view.
# Pass -Compare for a second document (and optionally -View diff/source/tree).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Resolve-FromRoot([string]$p) {
    if (-not $p) { return '' }
    if ([System.IO.Path]::IsPathRooted($p)) { return [System.IO.Path]::GetFullPath($p) }
    return [System.IO.Path]::GetFullPath((Join-Path $root $p))
}

if (-not $Wsl) {
    $exe = Join-Path $root 'jsonpretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "jsonpretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = @('--indent', $Indent, '--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($View) { $argList += @('--view', $View) }
    if ($Render) { $argList += @('--render', (Resolve-FromRoot $Render)) }
    if ($File) { $argList += (Resolve-FromRoot $File) }
    if ($Compare) { $argList += (Resolve-FromRoot $Compare) }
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
    Write-Host "Launched jsonpretty natively."
    exit 0
}

$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the jsonpretty path in WSL distro '$Distro'."; exit 1 }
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
$opts = @('--indent', $Indent, '--theme', $Theme, '--width', "$Width", '--height', "$Height")
if ($View) { $opts += @('--view', $View) }
if ($Render) { $opts += @('--render', (Convert-ToUnix $Render)) }
if ($File) { $opts += (Convert-ToUnix $File) }
if ($Compare) { $opts += (Convert-ToUnix $Compare) }
$cmd = "cd $(Bash-Quote $rootUnix) && if [ ! -x ./jsonpretty ]; then echo 'jsonpretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./jsonpretty"
foreach ($a in $opts) { $cmd += ' ' + (Bash-Quote $a) }
if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched jsonpretty in WSLg."
}
