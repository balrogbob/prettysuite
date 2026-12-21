# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$SuiteRoot = '',
    [string]$Filter = '',
    [string]$Select = '',
    [string]$File = '',
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1040,
    [int]$Height = 720,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch prettyhub. Suite root defaults to discovery from cwd/exe dir.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Resolve-FromRoot([string]$p) {
    if (-not $p) { return '' }
    if ([System.IO.Path]::IsPathRooted($p)) { return [System.IO.Path]::GetFullPath($p) }
    return [System.IO.Path]::GetFullPath((Join-Path $root $p))
}

if (-not $Wsl) {
    $exe = Join-Path $root 'prettyhub.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "prettyhub.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = @('--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($SuiteRoot) { $argList += @('--suite-root', (Resolve-FromRoot $SuiteRoot)) }
    if ($Filter) { $argList += @('--filter', $Filter) }
    if ($Select) { $argList += @('--select', $Select) }
    if ($File) { $argList += @('--file', (Resolve-FromRoot $File)) }
    if ($Render) { $argList += @('--render', (Resolve-FromRoot $Render)) }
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
    Write-Host "Launched prettyhub natively."
    exit 0
}

$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the prettyhub path in WSL distro '$Distro'."; exit 1 }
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
$opts = @('--theme', $Theme, '--width', "$Width", '--height', "$Height")
if ($SuiteRoot) { $opts += @('--suite-root', (Convert-ToUnix $SuiteRoot)) }
if ($Filter) { $opts += @('--filter', $Filter) }
if ($Select) { $opts += @('--select', $Select) }
if ($File) { $opts += @('--file', (Convert-ToUnix $File)) }
if ($Render) { $opts += @('--render', (Convert-ToUnix $Render)) }
$cmd = "cd $(Bash-Quote $rootUnix) && if [ ! -x ./prettyhub ]; then echo 'prettyhub not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./prettyhub"
foreach ($a in $opts) { $cmd += ' ' + (Bash-Quote $a) }
if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched prettyhub in WSLg."
}
