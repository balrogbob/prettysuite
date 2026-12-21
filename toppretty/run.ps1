# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$ProcRoot = '',
    [string]$Filter = '',
    [ValidateSet('pid', 'user', 'cpu', 'mem', 'rss', 'cmd')]
    [string]$Sort = 'cpu',
    [ValidateSet('', 'asc', 'desc')]
    [string]$Order = '',
    [switch]$Tree,
    [switch]$Pause,
    [int]$Interval = 1000,
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1280,
    [int]$Height = 840,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch toppretty. Native Windows defaults to the sample fixture
# examples\proc-sample (there is no /proc); -Wsl defaults to the real /proc.
# Pass -ProcRoot explicitly to choose another procfs snapshot/root.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Resolve-FromRoot([string]$p) {
    if (-not $p) { return '' }
    if ([System.IO.Path]::IsPathRooted($p)) { return [System.IO.Path]::GetFullPath($p) }
    return [System.IO.Path]::GetFullPath((Join-Path $root $p))
}

if (-not $Wsl) {
    $exe = Join-Path $root 'toppretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "toppretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    if (-not $ProcRoot) { $ProcRoot = 'examples\proc-sample' }
    $rootArg = Resolve-FromRoot $ProcRoot
    $argList = @('--proc-root', $rootArg, '--sort', $Sort, '--interval', "$Interval",
                 '--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($Order) { $argList += @('--order', $Order) }
    if ($Filter) { $argList += @('--filter', $Filter) }
    if ($Tree) { $argList += '--tree' }
    if ($Pause) { $argList += '--pause' }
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
    Write-Host "Launched toppretty natively."
    exit 0
}

$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the toppretty path in WSL distro '$Distro'."; exit 1 }
function Convert-ToUnix([string]$s) {
    if (-not $s) { return '' }
    if ([System.IO.Path]::IsPathRooted($s)) {
        return (& wsl -d $Distro -- wslpath -a -u ($s -replace '\\', '/') 2>$null | Select-Object -First 1)
    }
    return ($s -replace '\\', '/')
}
if (-not $ProcRoot) {
    $rootArg = '/proc'
} elseif ($ProcRoot.StartsWith('/')) {
    $rootArg = $ProcRoot
} elseif ([System.IO.Path]::IsPathRooted($ProcRoot)) {
    $rootArg = Convert-ToUnix $ProcRoot
} else {
    $rootArg = $ProcRoot -replace '\\', '/'
}
function Bash-Quote([string]$s) {
    return "'" + ($s.Replace("'", "'\''")) + "'"
}
$opts = @('--proc-root', $rootArg, '--sort', $Sort, '--interval', "$Interval",
          '--theme', $Theme, '--width', "$Width", '--height', "$Height")
if ($Order) { $opts += @('--order', $Order) }
if ($Filter) { $opts += @('--filter', $Filter) }
if ($Tree) { $opts += '--tree' }
if ($Pause) { $opts += '--pause' }
if ($Render) { $opts += @('--render', (Convert-ToUnix $Render)) }
$cmd = "cd $(Bash-Quote $rootUnix) && if [ ! -x ./toppretty ]; then echo 'toppretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./toppretty"
foreach ($a in $opts) { $cmd += ' ' + (Bash-Quote $a) }
if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched toppretty in WSLg."
}
