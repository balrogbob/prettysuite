#requires -Version 5.1
<#
.SYNOPSIS
Install the built Pretty Suite Windows executables into a private prefix.
.DESCRIPTION
Copies built <app>\<app>.exe files (plus docs), creates prettybox mode wrappers
in <Prefix>\aliases, writes private PATH profile helpers, and optionally creates
Start Menu shortcuts in a "Pretty Suite" folder. It never edits the registry or
the user PATH, and never downloads anything.
.PARAMETER Prefix
Installation directory (default: %LOCALAPPDATA%\PrettySuite).
.PARAMETER RepoRoot
Repository root containing the built app directories (default: script folder).
.PARAMETER NoAliases
Do not create prettybox mode wrappers in <Prefix>\aliases.
.PARAMETER NoDocs
Do not copy README/LICENSE/NOTICE into <Prefix>\share\pretty-suite.
.PARAMETER NoStartMenu
Do not create Start Menu shortcuts.
.PARAMETER StartMenuDir
Override the Start Menu folder (useful for tests or a custom profile).
#>
[CmdletBinding()]
param(
    [string]$Prefix = (Join-Path $env:LOCALAPPDATA 'PrettySuite'),
    [string]$RepoRoot = $PSScriptRoot,
    [switch]$NoAliases,
    [switch]$NoDocs,
    [switch]$NoStartMenu,
    [string]$StartMenuDir
)
$ErrorActionPreference = 'Stop'
$Apps = @(
    'bcpretty','checksumpretty','datepretty','diffpretty','docpretty','dupretty',
    'editpretty','filepretty','hexpretty','jsonpretty','logpretty','mdpretty',
    'netpretty','paintpretty','prettybox','prettyhub','searchpretty','sedpretty',
    'shellpretty','shrinkpretty','slidepretty','tablepretty','toppretty'
)
$GuiApps = @('mdpretty','editpretty','docpretty','slidepretty','shrinkpretty','tablepretty','paintpretty','filepretty','diffpretty','hexpretty','searchpretty','dupretty','prettyhub','checksumpretty','logpretty','toppretty','jsonpretty','datepretty','bcpretty','netpretty','sedpretty')
if (-not $RepoRoot) { $RepoRoot = $PSScriptRoot }
$RepoRoot = (Resolve-Path -LiteralPath $RepoRoot).Path
$Prefix = [IO.Path]::GetFullPath($Prefix)
$binDir = Join-Path $Prefix 'bin'
$aliasDir = Join-Path $Prefix 'aliases'
$shareDir = Join-Path $Prefix 'share\pretty-suite'
foreach ($d in @($binDir, $aliasDir, $shareDir)) { New-Item -ItemType Directory -Force -Path $d | Out-Null }
$installed = New-Object System.Collections.Generic.List[string]
$installedApps = New-Object System.Collections.Generic.List[string]
$manifestPath = Join-Path $Prefix 'installed-files.txt'
$utf8 = New-Object System.Text.UTF8Encoding($false)
function Add-Installed([string]$rel) { $installed.Add(($rel -replace '\\','/')) }

$copied = 0
foreach ($app in $Apps) {
    $src = Join-Path $RepoRoot (Join-Path $app ($app + '.exe'))
    if (-not (Test-Path -LiteralPath $src -PathType Leaf)) {
        Write-Warning "skip missing built executable: $app\$app.exe (build it first with $app\build.ps1)"
        continue
    }
    $dst = Join-Path $binDir ($app + '.exe')
    Copy-Item -LiteralPath $src -Destination $dst -Force
    Add-Installed "bin/$app.exe"
    $installedApps.Add($app)
    $copied++
}
if ($copied -eq 0) { throw "No built Pretty Suite executables found under $RepoRoot. Build the apps first (for example: cd prettybox; .\build.ps1)." }

# Brand-tile icons generated from the shared definition (icons/<app>.ico,
# created by scripts/gen-icons.py). Copied for every installed app; shortcuts
# use the .ico when present and fall back to the executable icon.
$iconSrcDir = Join-Path $RepoRoot 'icons'
$iconDir = Join-Path $shareDir 'icons'
$haveIcons = Test-Path -LiteralPath $iconSrcDir -PathType Container
if ($haveIcons) { New-Item -ItemType Directory -Force -Path $iconDir | Out-Null }
foreach ($app in $installedApps) {
    if (-not $haveIcons) { break }
    $icoSrc = Join-Path $iconSrcDir ($app + '.ico')
    if (Test-Path -LiteralPath $icoSrc -PathType Leaf) {
        Copy-Item -LiteralPath $icoSrc -Destination (Join-Path $iconDir ($app + '.ico')) -Force
        Add-Installed "share/pretty-suite/icons/$app.ico"
    }
}

if (-not $NoDocs) {
    foreach ($name in @('README.md','LICENSE','NOTICE')) {
        $src = Join-Path $RepoRoot $name
        if (Test-Path -LiteralPath $src -PathType Leaf) {
            Copy-Item -LiteralPath $src -Destination (Join-Path $shareDir $name) -Force
            Add-Installed "share/pretty-suite/$name"
        }
    }
    $installDoc = Join-Path $RepoRoot 'docs\INSTALL.md'
    if (Test-Path -LiteralPath $installDoc -PathType Leaf) {
        Copy-Item -LiteralPath $installDoc -Destination (Join-Path $shareDir 'INSTALL.md') -Force
        Add-Installed 'share/pretty-suite/INSTALL.md'
    }
}

$pb = Join-Path $binDir 'prettybox.exe'
if (-not $NoAliases) {
    if (-not (Test-Path -LiteralPath $pb -PathType Leaf)) {
        Write-Warning 'prettybox.exe was not built; skipping alias wrappers'
    } else {
        $modes = @(& $pb --list 2>$null | ForEach-Object { $_.Trim() } | Where-Object { $_ })
        if ($LASTEXITCODE -ne 0 -or $modes.Count -eq 0) { throw "Could not list prettybox modes from $pb" }
        foreach ($mode in $modes) {
            if ($mode -notmatch '^[A-Za-z0-9_\[\]-]+$') { Write-Warning "skip unusual mode name: $mode"; continue }
            # .cmd wrapper invokes prettybox with the mode as argv[1], so it
            # works without symlink privileges and without changing PATH itself.
            $wrapper = "@echo off`r`n`"%~dp0..\bin\prettybox.exe`" `"$mode`" %*`r`n"
            $path = Join-Path $aliasDir ($mode + '.cmd')
            [IO.File]::WriteAllText($path, $wrapper, (New-Object System.Text.ASCIIEncoding))
            Add-Installed "aliases/$mode.cmd"
        }
    }
}

$envPs1 = @'
# Pretty Suite private PATH profile. Source this file: . .\env-pretty.ps1
$PrettySuiteHome = $PSScriptRoot
if (-not $PrettySuiteHome) { $PrettySuiteHome = Split-Path -Parent $MyInvocation.MyCommand.Path }
$env:PATH = "$PrettySuiteHome\aliases;$PrettySuiteHome\bin;$env:PATH"
'@
[IO.File]::WriteAllText((Join-Path $Prefix 'env-pretty.ps1'), $envPs1, $utf8)
Add-Installed 'env-pretty.ps1'
$envSh = @'
# Pretty Suite private PATH profile. Source this file: . ./env-pretty.sh
_pretty_home="$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]:-$0}")" && pwd)"
case ":$PATH:" in
  *":$_pretty_home/aliases:"*) ;;
  *) PATH="$_pretty_home/aliases:$_pretty_home/bin:$PATH" ;;
esac
export PATH
unset _pretty_home
'@
[IO.File]::WriteAllText((Join-Path $Prefix 'env-pretty.sh'), ($envSh -replace "`r`n","`n"), $utf8)
Add-Installed 'env-pretty.sh'

$shortcutList = Join-Path $Prefix 'start-menu-shortcuts.txt'
if (-not $NoStartMenu) {
    if ($StartMenuDir) { $smDir = [IO.Path]::GetFullPath($StartMenuDir) }
    else { $smDir = Join-Path ([Environment]::GetFolderPath('Programs')) 'Pretty Suite' }
    New-Item -ItemType Directory -Force -Path $smDir | Out-Null
    $wsh = New-Object -ComObject WScript.Shell
    $shortcuts = New-Object System.Collections.Generic.List[string]
    foreach ($app in $GuiApps) {
        if (-not $installedApps.Contains($app)) { continue }
        $target = Join-Path $binDir ($app + '.exe')
        $lnkPath = Join-Path $smDir ($app + '.lnk')
        $sc = $wsh.CreateShortcut($lnkPath)
        $sc.TargetPath = $target
        $sc.WorkingDirectory = $binDir
        $sc.Description = "Pretty Suite - $app"
        $ico = Join-Path $iconDir ($app + '.ico')
        if (Test-Path -LiteralPath $ico -PathType Leaf) { $sc.IconLocation = "$ico,0" }
        else { $sc.IconLocation = "$target,0" }
        $sc.Save()
        $shortcuts.Add($lnkPath)
    }
    [IO.File]::WriteAllText($shortcutList, (($shortcuts -join "`n") + "`n"), $utf8)
    Add-Installed 'start-menu-shortcuts.txt'
    Write-Host "Start Menu shortcuts: $($shortcuts.Count) in $smDir"
}

[IO.File]::WriteAllText($manifestPath, (($installed -join "`n") + "`n"), $utf8)
Write-Host "Installed $copied Pretty Suite app(s) into $Prefix"
Write-Host "  apps:     $binDir"
Write-Host "  aliases:  $aliasDir  (run: $Prefix\env-pretty.ps1 to prepend both to PATH for this session)"
Write-Host "  docs:     $shareDir"
Write-Host "Update by re-running install.ps1 after rebuilding; uninstall with uninstall.ps1 -Prefix `"$Prefix`"."
