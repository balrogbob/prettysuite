# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
param(
    [string]$Folder = 'examples\project',
    [string]$Query = 'parse',
    [ValidateSet('text', 'glob', 'regex')]
    [string]$Mode = 'text',
    [switch]$Case,
    [string]$Files = '*.c;*.h',
    [string]$Size = '',
    [string]$Date = '',
    [ValidateSet('light', 'dark')]
    [string]$Theme = 'light',
    [string]$Render = '',
    [int]$Width = 1320,
    [int]$Height = 860,
    [string]$Distro = 'Ubuntu',
    [switch]$Wait,
    [switch]$Wsl
)

# run.ps1 - launch searchpretty. Native Windows uses searchpretty.exe (build
# with build.ps1). -Wsl keeps the legacy WSLg launch of the Linux ELF.
# Defaults search "parse" in *.c;*.h under examples\project. Pass -Query ''
# to start with an empty query, -Files '' for all files.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Resolve-FromRoot([string]$p) {
    if (-not $p) { return '' }
    if ([System.IO.Path]::IsPathRooted($p)) { return [System.IO.Path]::GetFullPath($p) }
    return [System.IO.Path]::GetFullPath((Join-Path $root $p))
}

function Build-Args([bool]$forWsl, [string]$rootUnix, [scriptblock]$convFile) {
    $list = @('--mode', $Mode, '--theme', $Theme, '--width', "$Width", '--height', "$Height")
    if ($Query) { $list += @('--query', $Query) }
    if ($Case) { $list += '--case' }
    if ($Files) { $list += @('--files', $Files) }
    if ($Size) { $list += @('--size', $Size) }
    if ($Date) { $list += @('--date', $Date) }
    if ($Render) {
        $r = if ($forWsl) { & $convFile $Render } else { Resolve-FromRoot $Render }
        $list += @('--render', $r)
    }
    if ($Folder) {
        $f = if ($forWsl) { & $convFile $Folder } else { Resolve-FromRoot $Folder }
        $list += $f
    }
    return $list
}

if (-not $Wsl) {
    $exe = Join-Path $root 'searchpretty.exe'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Error "searchpretty.exe is not built yet - run .\build.ps1 first (or use -Wsl after build.ps1 -Target linux)."
        exit 1
    }
    $argList = Build-Args $false '' { param($p) $p }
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
    Write-Host "Launched searchpretty natively."
    exit 0
}

$rootUnix = (& wsl -d $Distro -- wslpath -a -u ($root -replace '\\', '/') 2>$null | Select-Object -First 1)
if (-not $rootUnix) { Write-Error "Could not resolve the searchpretty path in WSL distro '$Distro'."; exit 1 }
$conv = {
    param($p)
    if (-not $p) { return '' }
    if ([System.IO.Path]::IsPathRooted($p)) {
        return (& wsl -d $Distro -- wslpath -a -u ($p -replace '\\', '/') 2>$null | Select-Object -First 1)
    }
    return ($p -replace '\\', '/')
}
$argList = Build-Args $true $rootUnix $conv
function Bash-Quote([string]$s) {
    return "'" + ($s.Replace("'", "'\''")) + "'"
}
$cmd = "cd $(Bash-Quote $rootUnix) && if [ ! -x ./searchpretty ]; then echo 'searchpretty not built for Linux yet - run .\build.ps1 -Target linux first' >&2; exit 1; fi; exec ./searchpretty"
foreach ($a in $argList) { $cmd += ' ' + (Bash-Quote $a) }
if ($Wait) {
    & wsl -d $Distro -- bash -lc $cmd
} else {
    $quoted = '"' + ($cmd -replace '"', '\"') + '"'
    Start-Process -FilePath 'wsl.exe' -ArgumentList @('-d', $Distro, '--', 'bash', '-lc', $quoted) | Out-Null
    Write-Host "Launched searchpretty in WSLg."
}
