#requires -Version 5.1
<#
.SYNOPSIS
Build every Pretty Suite app with its own build.ps1.
.DESCRIPTION
Runs the existing per-app native Windows and/or Linux ELF build scripts in
succession and reports a summary. No external tools are downloaded. Use -Apps
to build a subset and -DryRun to preview commands.
#>
[CmdletBinding()]
param(
    [ValidateSet('windows','linux','all')]
    [string]$Target = 'windows',
    [string[]]$Apps,
    [switch]$Clean,
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
$RepoRoot = (Resolve-Path -LiteralPath (Split-Path -Parent $PSScriptRoot)).Path
$AllApps = @(
    'bcpretty','checksumpretty','datepretty','diffpretty','docpretty','dupretty',
    'editpretty','filepretty','hexpretty','jsonpretty','logpretty','mdpretty',
    'netpretty','paintpretty','prettybox','prettyhub','searchpretty','sedpretty',
    'shellpretty','shrinkpretty','slidepretty','tablepretty','toppretty'
)
if ($Apps -and $Apps.Count -gt 0) {
    $selected = @()
    foreach ($a in $Apps) { $selected += ($a -split ',') | ForEach-Object { $_.Trim() } | Where-Object { $_ } }
    $bad = @($selected | Where-Object { $AllApps -notcontains $_ })
    if ($bad.Count -gt 0) { throw "Unknown app(s): $($bad -join ', '). Known apps: $($AllApps -join ', ')" }
} else {
    $selected = $AllApps
}
$results = @()
foreach ($app in $selected) {
    $buildScript = Join-Path $RepoRoot (Join-Path $app 'build.ps1')
    if (-not (Test-Path -LiteralPath $buildScript -PathType Leaf)) {
        Write-Warning "skip ${app}: missing $buildScript"
        $results += [pscustomobject]@{ App = $app; Target = $Target; Result = 'missing build.ps1' }
        continue
    }
    $targets = @()
    if ($Target -eq 'windows' -or $Target -eq 'all') { $targets += 'windows' }
    if ($Target -eq 'linux' -or $Target -eq 'all') { $targets += 'linux' }
    foreach ($t in $targets) {
        $bargs = @{}
        if ($Clean) { $bargs['Clean'] = $true }
        if ($t -eq 'linux') { $bargs['Target'] = 'linux' }
        if ($DryRun) {
            $shown = @()
            if ($Clean) { $shown += '-Clean' }
            if ($t -eq 'linux') { $shown += '-Target linux' }
            Write-Host ("[dry-run] {0}\build.ps1 {1}" -f $app, ($shown -join ' '))
            $results += [pscustomobject]@{ App = $app; Target = $t; Result = 'dry-run' }
            continue
        }
        Write-Host ("=== building {0} ({1}) ===" -f $app, $t)
        $sw = [Diagnostics.Stopwatch]::StartNew()
        try {
            & $buildScript @bargs
            if ($LASTEXITCODE -ne 0) { throw "build.ps1 exited with $LASTEXITCODE" }
            $sw.Stop()
            $results += [pscustomobject]@{ App = $app; Target = $t; Result = ("ok ({0:n1}s)" -f $sw.Elapsed.TotalSeconds) }
        } catch {
            $sw.Stop()
            Write-Warning ("{0} ({1}) failed: {2}" -f $app, $t, $_)
            $results += [pscustomobject]@{ App = $app; Target = $t; Result = 'FAILED' }
        }
    }
}
Write-Host "`nPretty Suite build summary:"
$results | Format-Table -AutoSize | Out-String | Write-Host
$failed = @($results | Where-Object { $_.Result -eq 'FAILED' })
if ($failed.Count -gt 0) { throw "$($failed.Count) build(s) failed" }
if (-not $DryRun) {
    Write-Host "Built $($results.Count) target(s) under $RepoRoot. Package with: python scripts\package-release.py --target windows|linux"
}
