# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$Find = '',
    [string]$Replace = '',
    [ValidateSet('replace', 'rename')]
    [string]$Mode = 'replace',
    [switch]$Literal,
    [switch]$IgnoreCase,
    [switch]$First,
    [ValidateSet('keep', 'lf', 'crlf')]
    [string]$Eol = 'keep',
    [string[]]$Paths = @(),
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1280,
    [int]$Height = 840,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch sedpretty. With no -Paths it previews the repo sample files
# (examples\sample) with Find=error -> Replace=ERROR and IgnoreCase on. Pass
# -Paths file1,folder2 to work on other inputs (options then default to empty
# pattern unless given).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Resolve-FromRoot([string]$p) {
    if (-not $p) { return '' }
    if ([System.IO.Path]::IsPathRooted($p)) { return [System.IO.Path]::GetFullPath($p) }
    return [System.IO.Path]::GetFullPath((Join-Path $root $p))
}

$findArg = $Find
$replaceArg = $Replace
$ignoreArg = [bool]$IgnoreCase
if ($Paths.Count -eq 0) {
    $Paths = @('examples\sample')
    if (-not $findArg -and -not $replaceArg) {
        $findArg = 'error'
        $replaceArg = 'ERROR'
        $ignoreArg = $true
    }
}

if (-not $Wsl) {
    $exe = Join-Path $root 'sedpretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "sedpretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = @('--mode', $Mode, '--eol', $Eol, '--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($Literal) { $argList += '--literal' }
    if ($ignoreArg) { $argList += '--ignore-case' }
    if ($First) { $argList += '--first' }
    if ($findArg) { $argList += @('--find', $findArg) }
    if ($replaceArg) { $argList += @('--replace', $replaceArg) }
    if ($Render) { $argList += @('--render', (Resolve-FromRoot $Render)) }
    foreach ($p in $Paths) { $argList += (Resolve-FromRoot $p) }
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
    Write-Host "Launched sedpretty natively."
    exit 0
}

$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the sedpretty path in WSL distro '$Distro'."; exit 1 }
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
$opts = @('--mode', $Mode, '--eol', $Eol, '--theme', $Theme, '--width', "$Width", '--height', "$Height")
if ($Literal) { $opts += '--literal' }
if ($ignoreArg) { $opts += '--ignore-case' }
if ($First) { $opts += '--first' }
if ($findArg) { $opts += @('--find', $findArg) }
if ($replaceArg) { $opts += @('--replace', $replaceArg) }
if ($Render) { $opts += @('--render', (Convert-ToUnix $Render)) }
foreach ($p in $Paths) { $opts += (Convert-ToUnix $p) }
$cmd = "cd $(Bash-Quote $rootUnix) && if [ ! -x ./sedpretty ]; then echo 'sedpretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./sedpretty"
foreach ($a in $opts) { $cmd += ' ' + (Bash-Quote $a) }
if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched sedpretty in WSLg."
}
