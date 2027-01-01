#requires -Version 5.1
<#
.SYNOPSIS
Remove files installed by install.ps1 without touching user documents or settings.
.DESCRIPTION
Reads <Prefix>\installed-files.txt and removes only the listed installed files
and Start Menu .lnk shortcuts created by the installer. Any other files (recent
lists, settings, documents, or files the user placed in the prefix) are kept.
Empty installer directories are removed, but the prefix itself is kept if it
contains user data.
#>
[CmdletBinding()]
param(
    [string]$Prefix = (Join-Path $env:LOCALAPPDATA 'PrettySuite'),
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
$Prefix = [IO.Path]::GetFullPath($Prefix).TrimEnd('\')
$manifest = Join-Path $Prefix 'installed-files.txt'
if (-not (Test-Path -LiteralPath $manifest -PathType Leaf)) {
    throw "No installer manifest found at $manifest. Refusing to guess which files belong to Pretty Suite."
}
$prefixWithSep = $Prefix + '\'
function Get-SafeInstalledPath([string]$rel) {
    if (-not $rel) { return $null }
    $candidate = [IO.Path]::GetFullPath((Join-Path $Prefix $rel))
    if (-not $candidate.StartsWith($prefixWithSep, [StringComparison]::OrdinalIgnoreCase)) {
        Write-Warning "skip path outside prefix: $rel"
        return $null
    }
    return $candidate
}
$lines = Get-Content -LiteralPath $manifest
$removed = 0
$shortcutList = Join-Path $Prefix 'start-menu-shortcuts.txt'
if (Test-Path -LiteralPath $shortcutList -PathType Leaf) {
    foreach ($lnk in (Get-Content -LiteralPath $shortcutList)) {
        $lnk = $lnk.Trim()
        if (-not $lnk.EndsWith('.lnk', [StringComparison]::OrdinalIgnoreCase)) { continue }
        if (Test-Path -LiteralPath $lnk -PathType Leaf) {
            if ($DryRun) { Write-Host "would remove shortcut: $lnk" }
            else { Remove-Item -LiteralPath $lnk -Force; $removed++ }
        }
        $dir = Split-Path -Parent $lnk
        if ($dir -and (Test-Path -LiteralPath $dir -PathType Container) -and -not $DryRun) {
            $left = @(Get-ChildItem -LiteralPath $dir -Force -ErrorAction SilentlyContinue)
            if ($left.Count -eq 0) { Remove-Item -LiteralPath $dir -Force -ErrorAction SilentlyContinue }
        }
    }
}
foreach ($rel in $lines) {
    $full = Get-SafeInstalledPath $rel.Trim()
    if (-not $full) { continue }
    if (Test-Path -LiteralPath $full -PathType Leaf) {
        if ($DryRun) { Write-Host "would remove: $full" }
        else { Remove-Item -LiteralPath $full -Force; $removed++ }
    }
}
if ($DryRun) {
    Write-Host "Dry run complete; no files were removed."
    return
}
if (Test-Path -LiteralPath $manifest -PathType Leaf) { Remove-Item -LiteralPath $manifest -Force }
# Clean only empty installer directories; never recurse into user data.
foreach ($sub in @('aliases','bin','share\pretty-suite\icons','share\pretty-suite','share')) {
    $d = Join-Path $Prefix $sub
    if (Test-Path -LiteralPath $d -PathType Container) {
        $left = @(Get-ChildItem -LiteralPath $d -Force -ErrorAction SilentlyContinue)
        if ($left.Count -eq 0) { Remove-Item -LiteralPath $d -Force -ErrorAction SilentlyContinue }
    }
}
if (Test-Path -LiteralPath $Prefix -PathType Container) {
    $left = @(Get-ChildItem -LiteralPath $Prefix -Force -ErrorAction SilentlyContinue)
    if ($left.Count -eq 0) { Remove-Item -LiteralPath $Prefix -Force -ErrorAction SilentlyContinue }
    else { Write-Host "Kept $Prefix because it contains non-installer files (settings/documents preserved)." }
}
Write-Host "Uninstalled Pretty Suite files from $Prefix ($removed file(s) removed)."
