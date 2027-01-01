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

For a one-command build of every app (and release packaging) use
`scripts/build-all.ps1` on Windows or `scripts/build-all.sh` on WSL/Linux; see
[`RELEASE.md`](RELEASE.md) for options, per-app/suite zip packaging with
`scripts/package-release.py`, sysroot notes and the release checklist.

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
| `<Prefix>\share\pretty-suite\icons\` | 22 generated brand-tile `.ico` files (from `icons/`), used by the shortcuts |
| `<Prefix>\share\pretty-suite\` | README, LICENSE, NOTICE and this install guide |
| `<Prefix>\env-pretty.ps1` | Private PATH profile for the current PowerShell session |
| `<Prefix>\env-pretty.sh` | Equivalent profile for WSL/bash |
| `<Prefix>\installed-files.txt` | Manifest used by the uninstaller |
| `<Prefix>\start-menu-shortcuts.txt` | Shortcut paths created in the Start Menu |
| `Windows Start Menu\Programs\Pretty Suite\` | Shortcuts for the desktop apps (created unless `-NoStartMenu`); each uses its generated brand `.ico` |

Options: `-Prefix DIR`, `-RepoRoot DIR` (use a different build tree),
`-NoAliases`, `-NoDocs`, `-NoStartMenu`, `-StartMenuDir DIR` (custom/test
shortcut folder). Shortcuts use the generated `share\pretty-suite\icons\<app>.ico`
brand-tile icon, falling back to the executable's icon if the repo `icons/`
directory is absent.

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
prettybox mode reported by `prettybox --list`, copies generated PNG brand icons
into `<prefix>/share/pretty-suite/icons/`, writes `pretty-<app>.desktop`
entries for installed GUI apps (21 entries) into `--desktop-dir` (default
`$XDG_DATA_HOME/applications` or `~/.local/share/applications`; `--no-desktop`
skips them), writes `env-pretty.sh`, and copies docs/LICENSE into
`<prefix>/share/pretty-suite`. Desktop entries point at the installed ELF,
include the PNG icon, `Terminal=false`, `Type=Application`, a description and
`%f` for the twelve file-accepting apps, and are recorded in
`<prefix>/desktop-entries.txt` for safe removal. Options: `--prefix DIR`,
`--repo DIR`, `--no-aliases`, `--no-docs`, `--desktop-dir DIR`, `--no-desktop`,
`--help`.

Sourcing `env-pretty.sh` prepends `<prefix>/aliases` and `<prefix>/bin` to
`PATH` for the current shell only. The generated profile has the absolute
prefix embedded, so it works from any directory. For WSLg desktop entries,
install the Linux ELFs in the chosen distro (the generated `.desktop` entries
appear in your WSL applications); Windows Start Menu shortcuts are created by
`install.ps1` for the Windows `.exe` builds.

## 4. Update and uninstall

- **Update:** rebuild, then re-run `install.ps1` (or `install.sh`) with the same
  prefix. Built executables/aliases are overwritten; docs are refreshed.
- **Windows uninstall:**
  ```powershell
  .\uninstall.ps1 -Prefix "$env:LOCALAPPDATA\PrettySuite"
  .\uninstall.ps1 -Prefix "$env:LOCALAPPDATA\PrettySuite" -DryRun  # preview only
  ```
  Reads `installed-files.txt`, removes only listed files under the prefix
  (including copied brand icons and docs) and the `.lnk` shortcuts listed in
  `start-menu-shortcuts.txt`, then removes empty installer folders. User
  settings, recent lists and documents are never deleted; if the prefix contains
  anything else it is kept.
- **WSL/Linux uninstall:**
  ```bash
  bash uninstall.sh --prefix "$HOME/.local/pretty-suite"
  bash uninstall.sh --prefix "$HOME/.local/pretty-suite" --dry-run
  ```
  Removes only manifest-listed files, empty folders and the
  `pretty-*.desktop` entries listed in `<prefix>/desktop-entries.txt`; unrelated
  files (including other `.desktop` entries in the same applications folder) and
  settings/documents in the prefix are preserved.

## 5. Brand icons

`icons/<app>.png` (256×256 RGBA) and `icons/<app>.ico` (16–256 px multi-size)
are generated from the shared brand tile definition by
`scripts/gen-icons.py` (rounded orange gradient tile + white two-letter glyph);
all 22 apps have unique glyphs (`pb` prettybox, `ph` prettyhub, and the hub
catalog glyphs for the other twenty). Regenerate with Pillow installed:
`python scripts/gen-icons.py`. Both installers copy the generated assets and
use them for Start Menu shortcuts / desktop entries.

## 6. Verification performed

- **Icon validation:** 177 checks pass — 22 PNGs are 256×256 RGBA with
  transparent corners, orange gradient tile and white glyph ink; 22 ICOs open
  with 16/32/48/256 px sizes; all 22 PNG hashes and all 22 ICO hashes are
  unique.
- **Windows installer suite (`pb_install_win_test.ps1`):** 22 checks pass —
  temporary prefix + temporary Start Menu folder; 22 exes, 66 `.cmd` wrappers,
  21 shortcuts, 22 `.ico` icons, shortcut target/working dir/ICO icon, helper
  docs, safe manifest, `awk.cmd`/`wc.cmd` execution, fresh-session
  `env-pretty.ps1` PATH + wrappers, session-only PATH, dry-run, real uninstall
  removing installed files/icons/shortcuts while preserving settings and
  documents, `-NoStartMenu` install/update/clean-prefix removal, missing-manifest
  refusal.
- **WSL/Linux installer suite (`pb_install_test.py`):** 28 checks pass —
  temporary prefix + explicit `--desktop-dir`; help/unknown options; 22 ELFs and
  22 PNG icons installed; 66 relative alias symlinks; 21 desktop entries with
  correct Exec/Icon/name and `%f` handling; exact desktop manifest; alias
  execution (`awk`, `wc`, `grep`); idempotent `env-pretty.sh` PATH; dry-run
  previewing files and desktop entries; uninstall removing installed files,
  icons and its desktop entries while keeping an unrelated `.desktop` and user
  settings/documents; `--no-aliases --no-docs --no-desktop`; clean empty prefix
  removal; refusal without a manifest.

See the release/installation notes in the root README and ROADMAP for current
status.
