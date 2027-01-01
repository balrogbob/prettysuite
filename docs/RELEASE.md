# Building and packaging a Pretty Suite release

All build and packaging steps use local files only: the app build scripts, the
vendored AndoC compiler/runtime in `vendor/andoc/`, and (for packaging) Python 3
standard library only. Nothing downloads tools, and no app requires network
access at runtime except `netpretty`'s optional plain-HTTP inspector when the
user explicitly requests a URL.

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

Optional future release polish not required for a local source release: OS
file-association registration, code signing, and an installer that bundles the
packaged binaries directly.
