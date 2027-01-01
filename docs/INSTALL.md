# Installing Pretty Suite

Pretty Suite is a local, dependency-free desktop suite. These installers copy
already-built executables into a **private prefix**; they never download
anything, never edit the Windows registry or system PATH, and never create or
overwrite your documents. Uninstalling removes only files listed in the
installer manifest.

## 1. Build first

Each app builds natively on Windows with PowerShell and the vendored AndoC:

```powershell
cd F:\mdpretty
foreach ($app in @('prettybox','mdpretty','editpretty','docpretty','slidepretty','shrinkpretty','tablepretty','paintpretty','filepretty','diffpretty','hexpretty','searchpretty','dupretty','prettyhub','checksumpretty','logpretty','toppretty','jsonpretty','datepretty','bcpretty','netpretty','sedpretty')) {
    & "$app\build.ps1"
}
```

On WSL/Linux, build Linux ELFs with `./build.sh` inside each app (or
`./build.ps1 -Target linux` from WSL). `prettybox/build.sh` builds the complete
toolbox with all 66 modes. The installers only copy binaries that exist; they
skip missing apps with a warning.

## 2. Windows install (`install.ps1`)

```powershell
# Default private prefix: %LOCALAPPDATA%\PrettySuite
powershell -ExecutionPolicy Bypass -File .\install.ps1

# Custom prefix and no Start Menu changes:
.\install.ps1 -Prefix D:\Tools\PrettySuite -NoStartMenu
```

What gets installed:

| Path | Contents |
| --- | --- |
| `<Prefix>\bin\` | All built Pretty Suite `.exe` files (including `prettybox.exe` and `prettyhub.exe`) |
| `<Prefix>\aliases\` | One `.cmd` wrapper per prettybox mode (`grep.cmd`, `sed.cmd`, `awk.cmd`, `tar.cmd`, …) |
| `<Prefix>\share\pretty-suite\` | README, LICENSE, NOTICE and this install guide |
| `<Prefix>\env-pretty.ps1` | Private PATH profile for the current PowerShell session |
| `<Prefix>\env-pretty.sh` | Equivalent profile for WSL/bash |
| `<Prefix>\installed-files.txt` | Manifest used by the uninstaller |
| `<Prefix>\start-menu-shortcuts.txt` | Shortcut paths created in the Start Menu |
| `Windows Start Menu\Programs\Pretty Suite\` | Shortcuts for the desktop apps (created unless `-NoStartMenu`) |

Options: `-Prefix DIR`, `-RepoRoot DIR` (use a different build tree),
`-NoAliases`, `-NoDocs`, `-NoStartMenu`, `-StartMenuDir DIR` (custom/test
shortcut folder). Shortcuts use each executable's own icon.

### Pretty-only profile (Windows)

```powershell
. C:\Users\<you>\AppData\Local\PrettySuite\env-pretty.ps1
```

This prepends `<Prefix>\aliases` and `<Prefix>\bin` to PATH **for that session
only**. `awk`, `sed`, `grep`, `tar`, `zip`, `find`, `wc`, and the other
prettybox modes now resolve to the pure Pretty Suite implementations before
system utilities, while the full GUI suite is on PATH too. Nothing is written
to your persistent environment variables or PowerShell profile unless you add
that line yourself. Remove the line (or close the session) to restore PATH.

## 3. WSL / Linux install (`install.sh`)

```bash
cd /mnt/f/mdpretty
bash install.sh --prefix "$HOME/.local/pretty-suite"
. "$HOME/.local/pretty-suite/env-pretty.sh"
```

The installer copies each built `<app>/<app>` Linux ELF (all 22 suite ELFs when
built), creates relative alias symlinks in `<prefix>/aliases/` for every
prettybox mode reported by `prettybox --list`, writes `env-pretty.sh`, and
copies docs/LICENSE into `<prefix>/share/pretty-suite`. Options: `--prefix DIR`,
`--repo DIR`, `--no-aliases`, `--no-docs`, `--help`.

Sourcing `env-pretty.sh` prepends `<prefix>/aliases` and `<prefix>/bin` to
`PATH` for the current shell only. The generated profile has the absolute
prefix embedded, so it works from any directory. For WSLg desktop entries,
install the Linux ELFs in the chosen distro; Windows Start Menu shortcuts are
created by `install.ps1` for the Windows `.exe` builds.

## 4. Update and uninstall

- **Update:** rebuild, then re-run `install.ps1` (or `install.sh`) with the same
  prefix. Built executables/aliases are overwritten; docs are refreshed.
- **Windows uninstall:**
  ```powershell
  .\uninstall.ps1 -Prefix "$env:LOCALAPPDATA\PrettySuite"
  .\uninstall.ps1 -Prefix "$env:LOCALAPPDATA\PrettySuite" -DryRun  # preview only
  ```
  Reads `installed-files.txt`, removes only listed files under the prefix and
  the `.lnk` shortcuts listed in `start-menu-shortcuts.txt`, then removes empty
  installer folders. User settings, recent lists and documents are never
  deleted; if the prefix contains anything else it is kept.
- **WSL/Linux uninstall:**
  ```bash
  bash uninstall.sh --prefix "$HOME/.local/pretty-suite"
  bash uninstall.sh --prefix "$HOME/.local/pretty-suite" --dry-run
  ```
  Removes only manifest-listed files and empty folders; non-installer files in
  the prefix survive.

## 5. Verification performed

The installers are exercised by the round-32 installer test: Windows install
with a temporary prefix and temporary Start Menu folder (22 exes copied, 66
mode wrappers created, shortcuts generated), wrapper execution (`awk.cmd`,
`wc.cmd`), private PATH profile works in PowerShell, manifest ownership and
dry-run, then uninstall with a sentinel settings file left intact. The WSL/Linux
installer is tested in a temporary prefix with all built ELFs, relative alias
symlinks, `env-pretty.sh` sourcing, manifest dry-run, and uninstall leaving user
files intact. See the release/installation notes in the root README and
ROADMAP for current status.
