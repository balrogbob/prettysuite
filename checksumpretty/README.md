# checksumpretty

**A small checksum hasher and manifest verifier for files and folders.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, and built on the shared `prettyui` shell and `prettycore` helpers. MD5, SHA-1, SHA-256 and SHA-512, the recursive file walker, GNU-style checksum manifests, verification and the progressively hashed GUI are written from scratch.

![checksumpretty verifying a manifest in the light theme](docs/screenshot-check.png)

<p align="center"><em>Verifying <code>examples/checksums.sha256</code>: status pills, file sizes, digest column, summary counts and an Inspector with the full paths and expected/actual digests. <code>examples/notes.txt</code> is selected (Match · SHA-256).</em></p>

![checksumpretty hashing files in the dark theme](docs/screenshot-hash.png)

<p align="center"><em>Hashed entries in the dark theme after adding files/folders from the command line with <code>--algo sha256</code>. Newly added targets start hashing automatically; the Inspector shows the computed digest and the summary panel shows counts and the manifest state.</em></p>

## Highlights

- **Four hash algorithms from scratch.** Streaming MD5 (RFC 1321), SHA-1, SHA-256 and SHA-512 (FIPS 180-4) are implemented in `src/hash.c` with a shared incremental API. No OpenSSL, libcrypto, coreutils or external tool is invoked. Known test vectors (empty input, `"abc"`, the quick brown fox, and a 200,000-byte chunked file) pass for all four algorithms.
- **Files and recursive folders.** Add individual files (multi-select picker) or a folder; folders are walked recursively with sorted traversal, regular files only, symlinks skipped (no cycles), hidden files included, and a 20,000-entry cap. Duplicate paths are skipped. Entries show relative paths when they are under the folder/manifest base.
- **Progressive hashing that keeps the UI alive.** A new job (auto-started when files/folders are added, or via the **Hash**/**Verify** buttons and `Ctrl+R`/`F5`) processes one 64 KiB chunk at a time in short ~12 ms work slices on a 40 ms tick, updating the chunked progress bar, current file, percent and per-row status. `Esc` cancels a running job (current file goes back to Pending). The UI stays responsive during large files.
- **Manifests.** Load (auto-verify) and save GNU-style checksum files: one line per file, `<hex digest>  <path>` (two spaces; the binary marker ` *path` is accepted on load). Digests are MD5/SHA-1/SHA-256/SHA-512 by length (32/40/64/128 hex chars); uppercase hex is normalized; comments (`#`), blank lines, CRLF and a UTF-8 BOM are accepted. Relative paths resolve against the manifest's folder; saving writes paths relative to the target manifest's folder when inside it, else absolute. Mixed-algorithm manifests verify each entry with its own algorithm. GNU escaped filenames are supported in both directions: paths containing backslash, newline or CR are written with a leading backslash marker and `\\`, `\n`, `\r` escapes (matching coreutils output), and escaped lines decode those sequences when loaded; malformed escapes are rejected with a line number.
- **Verification with clear outcomes.** Each row shows a status pill — Pending, Hashing, Hashed, Match, Mismatch, Missing, Error — plus size and digest. Mismatches/errors use the error colour, matches use green, missing uses amber warnings. The Inspector shows the selected entry's name, wrapped full path, size/modified time, expected digest (with algorithm), actual digest, error text and status; the Summary section shows counts (OK/mismatch/missing/errors/hashed/pending), total size, current new-hash algorithm and the manifest path. Verify uses each entry's expected algorithm when a digest is loaded, otherwise the selected algorithm; Hash uses the selected algorithm. Saving prefers computed actual digests and falls back to expected digests; it refuses when an entry has no digest at all.
- **Headless CLI for scripts.** `--write-manifest OUT` hashes files/folders with `--algo`, writes the manifest and prints it to stdout. `--verify-manifest MANIFEST` verifies without a GUI, printing `<path>: OK` / `FAILED` / `MISSING` / `ERROR (...)` lines and exiting 0 only if every entry matches. GUI launches accept `--check MANIFEST` (auto-verify), positional files/folders (auto-hash), `--render`, `--theme`, `--width` and `--height`.
- **Shared shell.** `pui` supplies the topbar (**Open**, **Save**, **Verify**), status bar, brand tile (`ck`), prompt, file/folder/multi-file pickers, confirms, themes (`F2` / `Ctrl+T`) and consistent focus/hover styling.

## Quick start

This is the `checksumpretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\checksumpretty
.\build.ps1 -Clean                       # native Windows build -> .\checksumpretty.exe
.\run.ps1                                # open/verify examples\checksums.sha256
.\run.ps1 -Paths examples\notes.txt,examples\sub
.\run.ps1 -Render check.png
.\checksumpretty.exe --verify-manifest examples\checksums.sha256
.\checksumpretty.exe --write-manifest examples\checksums.sha256 --algo sha256 examples\notes.txt examples\data.csv examples\sub
```

The optional Linux/WSL build:

```bash
cd prettysuite/checksumpretty
./build.sh
./run.sh                                             # open/verify examples/checksums.sha256
./run.sh --algo md5 examples/notes.txt examples/sub   # GUI: hash targets
./run.sh --check examples/checksums.sha256
./checksumpretty --verify-manifest examples/checksums.sha256
./checksumpretty --write-manifest out.sha256 --algo sha256 examples/notes.txt examples/sub
./checksumpretty --check examples/checksums.sha256 --render check.png
```

Use `./checksumpretty` on Linux/WSL instead of `.\checksumpretty.exe`. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` forwards arguments directly.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `checksumpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links only `libc.so.6` and `libm.so.6`; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `CHKSUMPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`.

## Command line

```text
checksumpretty [options] [file|folder ...]
checksumpretty --check MANIFEST [options]
checksumpretty --write-manifest OUT [--algo NAME] file|folder ...
checksumpretty --verify-manifest MANIFEST
```

| Option | Meaning |
| :--- | :--- |
| `--algo md5\|sha1\|sha256\|sha512` | Algorithm for new hashing (default `sha256`); also `--algo=NAME` |
| `--check MANIFEST` | Open the GUI with manifest entries and start verification automatically |
| `--write-manifest OUT` | Headless: hash all input paths with `--algo`, write `OUT`, print the manifest lines to stdout, exit 0 |
| `--verify-manifest MANIFEST` | Headless: verify all entries; print one line per entry; exit 0 only if all match (missing/mismatch/error → exit 1) |
| `--theme light\|dark` | Start theme (default `light`) |
| `--width N`, `--height N` | Window/render size (default 1280×840, minimum 940×620) |
| `--render OUT.png` | Render the current state offscreen to PNG and exit (runs any pending hash/verify job to completion first) |
| `--version`, `--help` | Version / full usage, manifest notes and GUI key reference |

Only one mode flag (`--check`, `--write-manifest`, `--verify-manifest`) may be used at a time. Invalid option values, unknown options and conflicting modes exit 2 with a message on stderr. Missing/unreadable inputs or manifests exit 1. `--verify-manifest` does not accept positional input paths. `~` expands to the home folder; relative paths resolve from the process working directory.

### Manifest format

```text
36f6e855c41352e3e2accaa79b27ead697c2cf88f333dc09ff13a44a77da7cd7  notes.txt
64cbc8cf50346d067f5d13c2d866d9e13c126ec69cbea14f8865c02a57160d97  data.csv
357a0cb2ba3839a3ef1a516ba313a51f68936df85e4d3f9e3059c576826512f4  sub/nested.txt
```

- Each data line starts with a 32/40/64/128-character hex digest (MD5/SHA-1/SHA-256/SHA-512), followed by a space and then either a second space or `*` and the path. Comments (`#...`), blank lines, CRLF and a UTF-8 BOM are ignored/accepted.
- Relative paths are resolved relative to the manifest's folder; absolute paths are used as-is. Saving writes each path relative to the saved manifest's folder when it is inside that folder (with `/` separators), otherwise absolute.
- Saving writes each entry's computed actual digest when available, otherwise its loaded expected digest. If any entry has neither, saving fails with a message (`hash files before saving`). A successful verification then Save can preserve the original manifest; a mismatch then Save records the current file's digest.
- Empty files and files with spaces in their names work; leading/trailing spaces in manifest paths are not trimmed (including filenames that end in a newline or carriage return when GNU-escaped).
- GNU escaped lines begin with `\` before the digest; within the path `\\` decodes to a literal backslash, `\n` to newline and `\r` to carriage return. Tabs and spaces are not escaped. Unknown or trailing escapes fail with a line number. `--write-manifest` emits this form automatically for names requiring it, and `--verify-manifest` round-trips both its own and coreutils-style escaped manifests.
- Round 240 verification: on Linux/WSL, manifests for `plain.txt`, `back\slash.txt`, `new\nline.txt`, `car\rriage.txt` and `ta\tb.txt` matched the installed coreutils output byte-for-byte. A recursive `weirddir` with trailing-newline, leading/trailing-space and nested-backslash names wrote valid escaped lines and re-verified every entry. A tampered backslash-named file was reported `FAILED`; invalid `\q` produced a line-numbered error. Native Windows manifest write/verify/tamper and escaped-separator loading passed 6 checks; the shared `tests/test_checksum_manifests.py` module passed 14 Linux checks.


### Incremental verification (Round 241)

Pressing **Verify** (`Ctrl+R` / `F5`) in the GUI now reuses each entry's cached digest and judgment when its cached regular-file size and mtime still match a fresh `stat`. Unchanged files are not reopened or rehashed. New entries, changed size or mtime, previously missing/error entries and entries needing a different algorithm take the normal streaming hash path; a deleted file is still reported missing. The status reports how many unchanged files were reused, e.g. `Verified 2 files: all match (2 unchanged reused)`. The **Hash** button clears cached digests and rehashes everything as before, and the headless `--verify-manifest` command remains a fresh full verification.

Engine API: `chk_entry_reuse_if_unchanged(entry, algorithm)` in `src/chk.c`; `ChkEntry.reused` marks entries skipped by the progressive job. Round 241 added `tests/c/chk_reuse_test.c` (compiled by the shared test module on POSIX with `gcc -Wall -Wextra`), covering unchanged reuse, digest preservation, algorithm mismatch, same-size content change with new mtime, cached mismatch reuse, independent untouched entry reuse, deletion, and a size-only change with the old mtime forced back. The native engine unit passes **38 assertions**.

## Using the GUI

### Layout

- **Topbar:** Open (load manifest), Save (save manifest prompt), Verify (primary, `Ctrl+R`). **F2** / `Ctrl+T` / the titlebar theme button toggle light/dark.
- **Toolbar:** Add files (multi-file picker; Space marks files, Enter chooses), Add folder (recursive regular files; symlinks skipped), Hash (selected algorithm), Verify (expected algorithms when loaded), `Algo: MD5/SHA-1/SHA-256/SHA-512` (cycles), Clear. The toolbar hint summarizes auto-hash and shortcuts.
- **Info row:** left shows the selected algorithm, entry count and total size; while working it shows Hashing/Verifying, current file position and a progress bar with percent; when idle and results exist it shows OK/mismatch/missing/error counts.
- **Entry list:** virtualized rows with columns STATUS, FILE, SIZE, DIGEST; status pills are colour-coded; paths show their tails when long; digests show the actual hash when computed, else the expected hash, with the full text in the Inspector. Rows scroll with the wheel, scrollbar drag or keyboard selection; the scrollbar reserves a strip on the right.
- **Inspector:** selected status/algorithm, filename, wrapped full path, size/modified time, full expected digest with algorithm, full actual digest, error text, summary (entries, total size, OK/mismatch/missing/errors/hashed/pending, new-hash algorithm, manifest path) and hints.
- **Empty state:** explains adding files/folders or opening a manifest.

### Mouse and keyboard

| Input | Action |
| :--- | :--- |
| Click row / `Up` / `Down` | Select entry |
| `PageUp` / `PageDown` / `Home` / `End` | Move selection by screen / to first / last entry |
| Mouse wheel over list / drag scrollbar | Scroll entries |
| `Ctrl+O` or Open | Pick a checksum manifest; loading starts Verify automatically |
| `Ctrl+S` or Save | Prompt for manifest path and save current actual/expected digests |
| `Ctrl+R` or `F5` or Verify | Verify entries (expected algorithm per entry when loaded, else selected) |
| Toolbar Hash / `Ctrl+H` | Rehash all entries with the selected algorithm |
| Toolbar Algo | Cycle selected algorithm for new hashing; loaded expected algorithms are kept for Verify |
| Toolbar Clear | Clear the entry list and manifest path |
| `Esc` while a job runs | Cancel the job (processed rows keep their results; the in-flight row returns to Pending) |
| Topbar Open/add pickers `Esc` | Cancel the picker |
| `Ctrl+Q` or window close | Quit immediately (no unsaved-document model; save a manifest explicitly) |
| `F2` / `Ctrl+T` / theme button | Toggle light/dark theme |

### Behaviour notes

- Adding files or a folder automatically starts hashing with the selected algorithm. Loading a manifest starts verification automatically. Verifying loaded entries uses each entry's expected algorithm, so a later Algo change only affects new hashing/Hash until Verify is run again.
- Entries keep their expected and actual algorithms separately: Hash with a different algorithm computes a new actual digest and shows Hashed until Verify or Save; it does not corrupt the loaded expected digest. Mismatch/Missing/Error rows are highlighted; the Summary and status bar track counts.
- Directories are walked synchronously when added (sorted names, regular files only, symlinks skipped, hidden files included, depth cap 32, entry cap 20,000). Hashing/verification itself is progressive; very large directories may pause briefly while enumerating.
- No config/state is persisted between runs; files are not modified except when the user saves a manifest. Passwords, signatures and encryption are intentionally out of scope.

## Building, layout and tests

```text
checksumpretty/
├── src/
│   ├── hash.h/.c    streaming MD5, SHA-1, SHA-256, SHA-512 + file hashing
│   ├── chk.h/.c     entry list, recursive folder walk, GNU manifest
│   │                read/build/write, headless verify/write helpers
│   ├── app.h/.c     state, layout, progressive job, pickers/prompts,
│   │                editing of manifest path, input callbacks, CLI/main
│   └── draw.c       toolbar, info/progress row, list + pills/scrollbar,
│                    Inspector and empty state
├── examples/        notes.txt, data.csv, sub/nested.txt, checksums.sha256
├── docs/screenshot-check.png, screenshot-hash.png
├── build.ps1, build.sh
├── run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

```powershell
cd checksumpretty
.\build.ps1 -Clean                        # native -> checksumpretty.exe (about 1.09 MB)
.\build.ps1 -Target linux -Clean          # Linux ELF -> checksumpretty (about 422 KB)
.\build.ps1 -Console                      # native console subsystem for debugging
```

`build.sh` builds Linux by default and accepts `windows` / `--console`; if a native `andoc` is not on `PATH` it invokes `build.ps1` through PowerShell interop. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` runs it directly. Native/Linux builds link hash, chk, app, draw, pc and the five shared prettyui units (10 sources).

### Verification performed

The test sources live outside the repo (in the suite's `paint-test/` scratch directory); results:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Engine C test (gcc, `-Wall -Wextra`) | 58 | Pass |
| Engine under ASan/UBSan + LeakSanitizer | 58 | Pass, no findings/leaks |
| Native Windows engine harness (AndoC/BP, `F:` paths, manifests/verify) | 23 | Pass |
| Synthetic X11 GUI flow (auto-verify mismatch, Save actual digest, Verify restore, Algo cycle + Hash SHA-512, picker cancels, selection, Clear, quit) | 15 | Pass |
| GUI flow against the built Linux ELF | 15 | Pass |
| GUI flow under ASan/UBSan | 15 | Pass, no sanitizer findings |
| Native CLI + render/window suite (headless write/verify, tamper/missing detection, options/errors, GUI check/render light+dark+min+mismatch+new, window launch) | 25 | Pass |

The engine suite covers: algorithm metadata/parsing, known MD5/SHA-1/SHA-256/SHA-512 vectors (empty, `"abc"`, fox, 200,000-byte chunked file), empty/missing/directory files, recursive folder listing order/symlink skipping/dedupe, entry hashing and summaries, manifest relative-path build/write with spaces, all-OK/tamper/missing verification and output lines, MD5 CLI manifest writing, custom CRLF/comments/uppercase/binary-marker/mixed-algorithm manifests, invalid/missing/escaped manifests, missing-digest errors, and list clear. Headless CLI tests and the GUI suite use known digests from Python hashlib in the driver to check the saved manifests.

### License

Original checksumpretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); see [`NOTICE`](NOTICE) for stb attribution and the AndoC build credit.
