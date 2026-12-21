# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$File = 'examples\sample.log',
    [ValidateSet('debug', 'info', 'warn', 'error', 'all')]
    [string]$Level = 'all',
    [string]$Filter = '',
    [switch]$All,
    [switch]$Pause,
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1280,
    [int]$Height = 840,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch logpretty. Native Windows uses logpretty.exe; otherwise
# -Wsl uses the Linux ELF through WSLg. Logs are loaded with --tail 500 unless
# -All is passed; -Pause starts without tailing new lines.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Resolve-FromRoot([string]$p) {
    if (-not $p) { return '' }
    if ([System.IO.Path]::IsPathRooted($p)) { return [System.IO.Path]::GetFullPath($p) }
    return [System.IO.Path]::GetFullPath((Join-Path $root $p))
}

function Build-Args([scriptblock]$convert) {
    $a = @('--level', $Level, '--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($File) { $a += (& $convert $File) }
    if ($All) { $a += '--all' }
    if ($Pause) { $a += '--pause' }
    if ($Filter) { $a += @('--filter', $Filter) }
    if ($Render) { $a += @('--render', (& $convert $Render)) }
    return $a
}

if (-not $Wsl) {
    $exe = Join-Path $root 'logpretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "logpretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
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
    Write-Host "Launched logpretty natively."
    exit 0
}

$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the logpretty path in WSL distro '$Distro'."; exit 1 }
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
$cmd = "cd $(Bash-Quote $rootUnix) && if [ ! -x ./logpretty ]; then echo 'logpretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./logpretty"
foreach ($a in $opts) { $cmd += ' ' + (Bash-Quote $a) }
if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched logpretty in WSLg."
}
