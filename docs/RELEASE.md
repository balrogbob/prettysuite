# Building and packaging a Pretty Suite release

Local build and packaging use the app build scripts, the vendored AndoC
compiler/runtime in `vendor/andoc/` or the host gcc on Linux, and Python 3
standard library only. GitHub Actions installs distro build packages and the
pinned signed Inno Setup compiler; no shipped app downloads updates/tools or
requires network access at runtime except `netpretty`'s optional plain-HTTP
inspector when the user explicitly requests a URL.

## Release version and CI packaging

**Recommended first public release: `v1.0.0`** (packaging version `1.0.0`,
tag `v1.0.0`). Every executable reports `1.0`, `package-release.py` already
defaults to `1.0.0`, and all 23 applications are present.
Use a SemVer prerelease such as `v1.0.0-rc.1` while the macOS backend is still
unavailable; publish a non-draft `v1.0.0` only when the release owner accepts
the supported-platform matrix. `workflow_dispatch` accepts any version
matching `1.0.0`, `1.0.0-rc.1`, etc.

`.github/workflows/release.yml` is the release CI:

- Triggers on pushes to `main`, pull requests, tags `v*`, and manual
  `workflow_dispatch` with a version input (default `1.0.0`). Branch/PR runs
  use `0.0.0-ci.<run_number>` and only upload workflow artifacts.
- Tag pushes additionally merge both platform artifact sets, generate one
  `SHA256SUMS`, and create a **draft** GitHub Release with generated notes
  (`--prerelease` automatically for versions containing `-`). Review the draft
  and publish it manually; the workflow never publishes an unreviewed draft
  or creates a tag.
- Windows artifacts: native `.exe` builds packaged as per-app and suite zips,
  release manifest, and `PrettySuite-Setup-<version>-windows-x64.exe`.
- Linux artifacts: native amd64 ELF builds packaged as per-app and suite zips,
  release manifest, and `pretty-suite_<version>_amd64.deb`.

### Windows installer (Inno Setup 7, x64)

CI downloads the official signed **Inno Setup 7.1.1 x64** installer from
`jrsoftware/issrc` release tag `is-7_1_1`, checks SHA-256
`8a5a6711c3766a6e5fb74f280ba0e3551e719ce94538d901fdbd1f8f9920b3f0`, and installs
it per-runner. It does **not** use the preinstalled Inno Setup 6 compiler:
Setup 6 is 32-bit and its generated stub caused Windows Defender flags.

`scripts/build-windows-installer.ps1` locates `ISCC.exe`, verifies its banner
is Inno Setup 7, requires all 23 built `.exe` files, derives the numeric
four-part version resource, and compiles
[`installer/windows/pretty-suite.iss`](../installer/windows/pretty-suite.iss).
The script sets `SetupArchitecture=x64` (new in Inno Setup 7), which also makes
`ArchitecturesAllowed=x64compatible` and `ArchitecturesInstallIn64BitMode=x64compatible`
the defaults, producing a PE32+ AMD64 setup executable rather than a 32-bit
installer. CI asserts the resulting PE machine is `0x8664`.

Installer contents/behaviour:

- 23 binaries in `<install>\bin` (`prettybox.exe`, `shellpretty.exe` and the
  21 GUI apps), docs/licenses/notices including every app README, all generated
  PNG/ICO icons, Start Menu shortcuts for the GUI apps plus documentation and
  uninstaller, optional Desktop shortcut task for Pretty Hub.
- Default install directory `{autopf}\Pretty Suite`, non-admin by default with
  elevation override allowed, Windows 10+ x64 only, uninstaller and icon.
- CI smoke-installs silently to a temporary directory, checks all 23
  executables exist, runs installed `prettybox --version` and
  `shellpretty --version`, then runs the uninstaller silently.
- Local validation compiled the script with 64-bit Inno Setup 7.1.1: output
  PE machine `0x8664`, 7,173,778 bytes at version 1.0.0, smoke install found
  23/23 apps + 44 icons, both CLI checks returned `1.0`, and silent uninstall
  completed with exit 0. CI's exact workflow run still requires GitHub runners.
- Actual GitHub run [53261278053](https://github.com/balrogbob/prettysuite/actions/runs/53261278053)
  (commit `32e843b`) completed both platform jobs successfully and uploaded
  `pretty-suite-windows` (34,676,120 bytes) and `pretty-suite-linux`
  (14,034,072 bytes). The Windows job installed Inno Setup 7.1.1 x64, compiled
  and smoke-installed the installer; the Linux job built the Debian package and
  passed `test-deb.sh`.
- The installer is currently unsigned (no code-signing certificate in this
  repository); Windows SmartScreen may warn until an Authenticode certificate
  and signing secret are configured. Inno 7 output itself is a 64-bit stub and
  the local Defender-flagged Inno 6 build is not used.

### Linux Debian package

`scripts/build-linux-native.sh` builds all 23 apps with host `gcc` on Ubuntu
(the Windows `vendor/andoc/andoc.exe` cannot execute on a Linux runner). This
path was exercised locally in WSL: 23 succeeded, 0 failed.

`scripts/build-deb.sh --version 1.0.0 --out dist/linux` stages a policy-layout
Debian package and runs `dpkg-deb --build --root-owner-group`:

| Path | Contents |
| --- | --- |
| `/usr/bin/<app>` | all 23 executables mode 0755 |
| `/usr/lib/pretty-suite/aliases/<mode>` | relative symlinks to `/usr/bin/prettybox` for all 68 modes (private dir so coreutils on PATH is not shadowed) |
| `/usr/share/applications/pretty-<app>.desktop` | 21 GUI entries (`%f` for file-accepting apps, matching `install.sh`) |
| `/usr/share/icons/hicolor/256x256/apps/pretty-suite-<app>.png` | 21 generated brand icons |
| `/usr/share/doc/pretty-suite/` | README, ROADMAP, INSTALL, RELEASE, copyright/LICENSE, NOTICE and every app README |

Control metadata: package `pretty-suite`, `Architecture: amd64`,
`Depends: libc6 (>= 2.34)`, `Recommends: fonts-dejavu-core`,
`Section: utils`, homepage/license links. `scripts/test-deb.sh` extracts the
package without root and checks all 23 binaries are executable mode 0755 and
answer `--version` with `1.0`, 21 desktop entries + 21 icons + 68 alias
symlinks, and docs. Local run: **DEB CHECK OK: 23 apps, 21 desktop entries,
21 icons, 68 alias symlinks, 2,360,186 bytes**.

### macOS status (blocking, no fake job)

macOS `.dmg`/`.pkg` builds are **not yet possible** with this repository's
current compiler/runtime and are intentionally not represented as a green CI
job:

1. Vendored AndoC 0.1.0 builds/runs on macOS as a host, but its output targets
   are only Linux/Android ELF and Windows PE. Its README target table and
   source tree contain no Mach-O writer. There is no macOS version of the
   existing `.exe`/ELF apps to package.
2. The GUI uses raw X11 plus Linux-style `/proc`/`/tmp/.X11-unix` assumptions
   and bundled BP/BX only on Windows; macOS would need XQuartz and platform
   font/display fixes at minimum, or a native Cocoa/Quartz backend.
3. Signing/notarization would additionally require an Apple Developer ID
certificate and notarization credentials; universal2 or separate arm64/x86_64
artifacts would need a Mach-O toolchain.

Unblocking macOS is a separate porting project: add a Mach-O backend (or use
Apple clang/Xcode for the app C sources), port `shared/prettyui` fonts/X11
presentation, add a macOS build script/package format (`.app` bundle in a
signed/notarized `.dmg`), then add a `macos-14`/`macos-15` job and include its
artifact in the release bundle. Do not label Linux ELFs built on a macOS host
as macOS applications.

## 1. Build all apps

### Windows native executables (PowerShell)

```powershell
pwsh -File scripts\build-all.ps1 -Target windows
# or Windows PowerShell: powershell -ExecutionPolicy Bypass -File scripts\build-all.ps1 -Target windows
```

Options: `-Target windows|linux|all` (default `windows`), `-Apps prettybox,mdpretty`
(subset), `-Clean`, `-DryRun`. Each app is built with its own `build.ps1`; a
summary table reports success/failure and the script exits non-zero if any
selected target failed. `-Clean` passes `-Clean` to each app build. `-DryRun`
prints the commands without building.

### WSL/Linux ELF executables (bash)

```bash
scripts/build-all.sh --target linux
# optional: --apps prettybox,mdpretty --clean --dry-run
```

Options mirror the PowerShell wrapper: `--target linux|windows|all` (default
`linux`), `--apps LIST`, `--clean` (removes only each selected app's `build/`
directory first), `--dry-run`, `--help`. Each app is built with its own
`build.sh`; failures are counted and make the script exit non-zero.

Native Windows builds need no sysroot. Linux ELF builds use the vendored
Windows AndoC with a sysroot: `build.ps1 -Target linux` looks in the app's
`.sysroot/`, the repository `.sysroot/`, `-Sysroot PATH`, or `ANDOC_SYSROOT`;
`scripts/make-sysroot.sh` can create one. In WSL, `build.sh` uses a native
`andoc` if present or falls back to the PowerShell build script. Linux compile
and link lines explicitly pass `--target=x86_64-linux-gnu` because the Windows
AndoC driver otherwise defaults to Windows.

## 2. Package releases

`scripts/package-release.py` (Python 3, standard library only) packages built
binaries into reproducible, checksummed zip archives:

```bash
python3 scripts/package-release.py --target windows --version 1.0.0
python3 scripts/package-release.py --target linux   --version 1.0.0
# subset and custom output directory:
python3 scripts/package-release.py --target linux --version 1.0.0 --apps prettybox,mdpretty --out dist/test
```

On Windows the bundled Python or any Python 3 can be used. Default output is
`dist/v<version>/`; all outputs are local and `dist/` is not tracked (remove it
or keep release artifacts outside the source checkout).

For each built app (`--target windows` selects `<app>/<app>.exe`, `--target
linux` selects `<app>/<app>` ELF; missing binaries are skipped with a warning):

| Artifact | Contents |
| --- | --- |
| `pretty-<app>-<version>-<target>.zip` | Root folder `<app>-<version>/`: the app binary, `README.md`, `LICENSE`, `NOTICE`, `INSTALL.md`, `icons/<app>.png`, `icons/<app>.ico`, and a `PACKAGE.txt` with binary SHA-256, source commit and timestamp |
| `pretty-suite-<version>-<target>.zip` | Root folder `pretty-suite-<version>-<target>/`: root `README.md`/`LICENSE`/`NOTICE`, `docs/INSTALL.md`, all 44 generated icons, `apps/<app>/<app binary>` plus each app's README, and `MANIFEST.txt` listing apps/binaries/SHA-256 |
| `release-manifest-<version>-<target>.json` | Version, target, UTC timestamp, source commit (and dirty flag), per-app binary size/SHA-256/zip name, archive checksums and package-format notes |
| `SHA256SUMS` | `<sha256>  <archive name>` lines for all zips in the output directory; repeated packaging runs merge entries by archive name |

Linux binary entries carry Unix mode `0755` in their zip external attributes,
so supporting extractors restore an executable permission; documentation,
icons and text are `0644`. Archives use deflate compression (`compresslevel=9`).
A combined suite zip contains only apps that were successfully packaged; a run
with no built binaries for the selected target exits non-zero.

Verify downloads locally with:

```bash
sha256sum -c SHA256SUMS                 # WSL/Linux
Get-FileHash * -Algorithm SHA256         # PowerShell (compare with SHA256SUMS)
```

## 3. Release checklist

- **No downloads/network at build or runtime:** app builds invoke the vendored
  `vendor/andoc/andoc.exe` (or native `andoc` when explicitly used in WSL);
  package-release.py uses only the Python standard library. Runtime network
  use is limited to user-initiated HTTP in `netpretty`; there is no telemetry,
  update check or background network code in the suite.
- **Licensing/attribution audit:** apps and generated icons/scripts/docs are
  Apache-2.0 (root `LICENSE`), with each app's `LICENSE`/`NOTICE` included in
  packages; the root `NOTICE` records the vendored AndoC (AndoC License 1.1;
  BP/BX separately Apache-2.0, see `vendor/andoc/LICENSE-APACHE`),
  the public-domain/MIT `stb` headers in `shared/prettyui/third_party/`, and
  original in-repository engines reused by prettybox (searchpretty regex/glob,
  diffpretty line diff, shrinkpretty archive/DEFLATE), docpretty's DOCX
  export/import plus `--export-md` image/PNG extraction (mdpretty AST,
  shrinkpretty ZIP/DEFLATE reader-writer, public-domain/MIT stb_image and
  stb_image_write), and slidepretty's PPTX export/import plus offscreen PNG
  offscreen PNG slide export, PPTX picture embedding/extraction and pipe-table
  reconstruction (mdpretty AST, docpretty HTML converter, shrinkpretty
  ZIP/DEFLATE, stb_image/stb_image_write). Prettyhub persistent settings and
  recents use shared prettycore file/path helpers with no external config
  library. No GPL utilities,
  zlib/libarchive/OpenSSL or third-party GUI toolkits are linked for applet
  behaviour.
- **Safe extraction/overwrite behaviour:** archive importers skip absolute and
  `..` traversal entries and symlinks/special files; prettybox's archive suite
  includes explicit malicious-tar/zip traversal tests with safe-member
  extraction, in-place gzip refusal/overwrite rules, and corrupt-input errors;
  shrinkpretty/tablepretty/checksumpretty have their own extraction/import
  bounds and overwrite-policy tests recorded in their READMEs. Re-run the
  suites before publishing a build.
- **Memory/undefined behaviour:** ASan/UBSan suites are recorded per app in
  each app README; prettybox's complete 793-check gcc suite (including awk,
  sed, archive, v2 tools and extended find/xargs) passed under
  `-O1 -g -fsanitize=address,undefined` with zero sanitizer diagnostics in
  rounds 29–35.
- **Installer/icon/packaging checks:** brand icons (177 checks), Windows and
  WSL/Linux installers/uninstallers (22 + 28 = 50 checks), release packaging
  (294 checks: all 22 apps × both targets, per-app/suite zip contents, byte
  equality, executable mode bits, manifests, SHA256SUMS, subset packaging and
  running extracted prettybox), plus `scripts/build-all.ps1`/`.sh` dry-runs and
  actual single-app builds. After the round-35 extended find/xargs changes the
  PowerShell wrapper rebuilt `prettybox.exe` byte-identically (915,968 bytes)
  and the bash wrapper rebuilt the Linux ELF (674,920 bytes).
- **Sysroot hygiene:** `.sysroot/` and local build binaries/artifacts remain
  untracked; release packages are generated under untracked `dist/` or a custom
  `--out` directory.

Optional future release polish: Windows Authenticode signing (the Inno 7
installer is built and smoke-tested but currently unsigned), Apple
Developer ID signing/notarization after the macOS port, and OS
file-association registration.
