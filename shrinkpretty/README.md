# shrinkpretty

**A calm little archive manager for ZIP, TAR, TAR.GZ and gzip — written from scratch in C, drawn by its own renderer, and compiled with AndoC.** Part of [prettysuite](../README.md), alongside [mdpretty](../mdpretty/README.md) and [editpretty](../editpretty/README.md).

![shrinkpretty browsing examples/sample.zip with a highlighted source preview](docs/screenshot-browse.png)

<p align="center"><em>Browse, inspect and extract without a terminal tab: a flat archive listing, per-entry metadata, and a syntax-highlighted text preview.</em></p>

## Highlights

- **Look before you extract.** Select any entry to see its size, packed size, method, ratio, modification time and CRC-32, plus a preview: source/text files are shown with line numbers and syntax highlighting, images are decoded and displayed, and folders, links or unsupported entries get a clear explanation.
- **Extract all or only what you marked.** Press **F9** and confirm a destination folder. Mark individual entries with **Space** (or **Ctrl+A** for every entry); the button and prompt automatically become "extract marked" versus "extract all". A dark output drawer reports every entry, skipped files, errors and the final summary.
- **Create archives too.** **New** opens a picker where files and folders can be marked, then a Save As prompt accepts a path ending in `.zip`, `.tar`, `.tar.gz` or `.tgz`. Folders are included recursively, empty folders are kept, and ZIPs use real DEFLATE compression.
- **Four formats, read and/or written.** Read ZIP (Store/Deflate, data descriptors, CP437 and UTF-8 names, ZIP64 fields), TAR (USTAR, GNU long names, PAX path/size/mtime), TAR.GZ/TGZ and single-file GZIP. Write standard ZIP, TAR and TAR.GZ/TGZ.
- **From scratch, with a tiny dependency list.** ZIP, TAR, gzip, DEFLATE (inflate and a fixed-Huffman LZ77 deflater), CRC-32 and path sanitisation live in `src/archive.c` and `src/deflate.c`. No libarchive, no zlib, no minizip, no GUI toolkit. The only third-party code is the three public-domain/MIT `stb` headers used for glyphs, image decoding and PNG screenshots. The archive code is reusable: `archive_open`/`archive_read_entry` feed tablepretty's `.xlsx` importer, the in-memory `archive_zip_pack` writer (Store/Deflate per entry) builds tablepretty's `.xlsx` packages without temporary files, and prettybox's v2 `gzip`/`gunzip`/`zcat`/`tar`/`zip`/`unzip` applets reuse the same `archive.c`/`deflate.c` engine for compression, creation, listing and safe extraction.
- **Safe by default against hostile names.** Entries with absolute paths, drive-letter prefixes or `..` components are flagged and skipped on extraction; symbolic links, hard links and special files are listed but never extracted. Existing symlinks at a destination path are removed before a regular file is written.
- **Same visual language as its siblings.** Warm-paper and deep-slate themes, an accent-coloured primary action, card shadows, a responsive two-pane layout, a status strip and modal scrims — all drawn by the shared software renderer with Ubuntu/DejaVu fonts and raw X11.

| Dark theme, image preview | Output drawer after extracting |
| :---: | :---: |
| ![Dark theme with an image preview](docs/screenshot-dark.png) | ![Output drawer showing a successful extraction](docs/screenshot-extract.png) |
| **Create from marked files** | **Save As prompt** |
| ![Picker marking files for a new archive](docs/screenshot-create.png) | ![Save As prompt for a new archive](docs/screenshot-create-prompt.png) |
| **Open archive picker** | **Extract destination prompt** |
| ![Open archive picker](docs/screenshot-picker.png) | ![Extract destination prompt](docs/screenshot-extract-prompt.png) |

![shrinkpretty welcome state](docs/screenshot-welcome.png)

<p align="center"><em>No archive open yet: open a ZIP, TAR or gzip file, or start a new archive.</em></p>

## Quick start

The project lives in the `shrinkpretty/` folder of prettysuite (next to `../mdpretty/`, `../editpretty/` and the shared `../vendor/andoc/`).

```powershell
cd prettysuite\shrinkpretty
.\build.ps1                       # native Windows build -> .\shrinkpretty.exe
.\run.ps1                         # opens examples\sample.zip
.\run.ps1 -File examples\sample.tar.gz -Theme dark
```

Or inside WSL (Linux ELF):

```bash
cd prettysuite/shrinkpretty
./build.sh
./run.sh examples/sample.zip
```

Headless commands work without X11 or fonts. On native Windows:

```powershell
.\shrinkpretty.exe --list examples\sample.zip
.\shrinkpretty.exe --extract examples\sample.zip F:\temp\sample
.\shrinkpretty.exe --create F:\temp\new.zip examples\source
.\shrinkpretty.exe --render shot.png --select src/deflate.c examples\sample.zip
.\shrinkpretty.exe --render dark.png --theme dark --select assets/preview.png examples\sample.zip
```

On Linux/WSL use `./shrinkpretty` and POSIX paths. Windows forward-slash, backslash and relative paths all work for archives, inputs and extraction destinations.

### Requirements

- **Native Windows:** Windows 10/11 x86_64. `shrinkpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the built-in X server, so no WSL and no separate X server are needed. The same sources also build a Linux ELF for WSL or an X desktop (`-Target linux` / `./build.sh`). Headless commands need neither a display nor fonts.
- **AndoC** — the pinned Windows build with BP/BX vendored at [`../vendor/andoc/`](../vendor/andoc/README.md) is found automatically (`..\vendor\andoc\andoc.exe`). Legacy placements (`andoc-windows-x86_64\andoc.exe`, `andoc.exe`) and a native `andoc` on `PATH` also work. Use `-Andoc` / `SHRINKPRETTY_ANDOC` / `EDITPRETTY_ANDOC` / `ANDOC` to override. The default `build.ps1` target is native Windows and needs **no Linux sysroot**. `-Target linux` keeps the old ELF flow; it uses the shared `../.sysroot/` when present, otherwise creates `.sysroot/` with [`scripts/make-sysroot.sh`](scripts/make-sysroot.sh) through WSL (`-Sysroot` / `-Distro` override this).
- **Fonts:** on native Windows, Segoe UI, Consolas and Georgia from `%SystemRoot%\Fonts`, with Arial/Courier/Times fallback. On Linux, Ubuntu and DejaVu under `/usr/share/fonts/truetype/`. No fonts are redistributed.

### Build options

```powershell
.\build.ps1                  # native Windows -> .\shrinkpretty.exe (GUI subsystem)
.\build.ps1 -Clean           # remove build/ and the old .exe first
.\build.ps1 -Console         # console-subsystem Windows build for debugging
.\build.ps1 -Target linux    # Linux ELF -> .\shrinkpretty
```

`build.sh` builds the Linux ELF by default and accepts `windows` / `--console` for a cross-compiled `.exe`. The Windows `.exe` builds in one AndoC invocation with `--target=x86_64-windows-posix`; BP/BX are linked in and no CRT/sysroot step is involved.

## Using shrinkpretty

### Browsing

- **Open** (`Ctrl+O`, the **Open** button, or the archive chip) opens a file picker. In this mode archive-looking files (`.zip`, `.tar`, `.tar.gz`, `.tgz`, `.gz`) are sorted before other files and drawn with an accent-coloured document icon. Folders come first; use `Enter`/`Right` or a click to enter one and `Backspace`/`Left` to go back.
- The main card lists every entry of the archive, sorted case-insensitively by path, with columns **Name**, **Size**, **Packed**, **Method** and **Modified**. On narrower cards the Modified and Packed columns fold away. Long names are ellipsized.
- **Up/Down/PageUp/PageDown/Home/End** move the selection; clicking a row selects it and refreshes the preview. The mouse wheel scrolls the list. Folders, files, symbolic links and other special entries have distinct icons; unsafe, encrypted and unsupported methods are coloured as warnings.
- **Mark entries** with **Space** or **Enter**, or by clicking the checkbox at the left of a row. Marks survive scrolling and are reflected by a "N marked" pill in the archive header. **Ctrl+A** marks every entry; **Esc** clears marks (when the output drawer isn't open).
- The right-hand card shows the selected entry's metadata and preview. Text is syntax-highlighted using the same language table as editpretty (C, C++, Python, JavaScript, TypeScript, Rust, Go, Java, C#, shell, JSON, HTML, CSS, Markdown, YAML, SQL, plain text). Use the wheel to scroll vertically and **Shift+wheel** for horizontal scrolling of long lines. Images up to 32 MB and 16 million pixels are decoded and fitted to the pane. Folders and links explain why they have no preview.
- At windows narrower than 1040 px the preview card is hidden and the list takes the full width. The layout adapts the header buttons to icons below 1000 px. The window is resizable (minimum 860 × 560).

### Extracting

Press **F9**, `Ctrl+E`, or the accent **Extract** button:

1. If entries are marked, the prompt is titled "Extract N marked entries" and only those are extracted. Otherwise it says "Extract all entries".
2. The prompt is pre-filled with a destination folder derived from the archive path by dropping its extension (for example `examples/sample.zip` → `examples/sample`; a name without a known extension gets `-extracted`). Type a full or relative path, use arrows/Home/End/Backspace/Delete or click in the field, and press **Enter** or **Extract**. Relative paths resolve against the working directory.
3. shrinkpretty creates folders as needed, writes regular files, restores permission bits where the filesystem supports it, and logs every entry. The **Output** drawer opens with a green `SUCCESS` or red `FAILED` pill, the summary and the log. **F8** toggles the drawer, its **×** or **Esc** closes it.

Existing files with the same names are overwritten (the prompt warns about this). Unsafe paths and links are skipped and counted; encrypted or unsupported-compression entries are reported as errors and skipped. Extraction continues past individual failures.

### Creating an archive

Press **Ctrl+N** or **New**:

1. A picker opens at the working directory in **archive creation mode**. Mark the files and/or folders to include with **Space** or by clicking the checkbox; folders are included recursively, including empty folders. `Enter` with marks selected activates **Next (N)**; `Enter` on a single regular file with no marks accepts just that file. `Right` enters the selected folder.
2. A **Save archive as** prompt appears. The extension chooses the format: `.zip` (DEFLATE with a Store fallback per file), `.tar` (uncompressed TAR with GNU long names) or `.tar.gz` / `.tgz` (TAR compressed with gzip). Existing archive files are replaced. Invalid extensions are rejected inside the prompt with an explanation, leaving your text intact for a retry.
3. shrinkpretty builds the archive, writes it through a temporary sibling file and an atomic rename, opens the result in the viewer and shows the creation log. Symbolic links and special files are skipped and counted; the total input size is capped (512 MB).

### Keyboard and mouse

| Input | Action |
| :--- | :--- |
| `Ctrl+O` | Open the archive picker |
| `Ctrl+N` | Start a new archive (creation picker) |
| `F9` or `Ctrl+E` | Extract marked entries, or all entries when none are marked |
| `F8` | Toggle the output drawer |
| `F2` or `Ctrl+T` | Toggle light/dark theme |
| `Ctrl+Q` or window close | Quit (no unsaved-archive state) |
| `Up`/`Down`/`PageUp`/`PageDown`/`Home`/`End` | Move through archive entries (loaded archive) |
| `Space` / `Enter` | Toggle the mark on the selected entry |
| `Ctrl+A` | Mark every entry |
| `Esc` | Close the output drawer; otherwise clear marks |
| Mouse wheel over the list | Scroll the archive list by three rows |
| Mouse wheel over the preview | Scroll text vertically; `Shift`+wheel scrolls horizontally |
| Mouse wheel over the output drawer | Scroll the extraction/creation log |
| Picker: `Up`/`Down`/`PgUp`/`PgDn`/`Home`/`End`, `Enter`, `Right`, `Backspace`/`Left`, `Space`, `Esc` | Move, enter/accept, go up, mark (create mode), cancel |
| Prompt: typing, `Left`/`Right`/`Home`/`End`/`Backspace`/`Delete`, `Ctrl+U`, `Enter`, `Esc` | Edit path, submit, cancel |
| Mouse | Top-bar buttons, archive chip, checkboxes, rows, picker rows/checkboxes/Next button, prompt buttons/input, panel close button |

### Command line

```text
shrinkpretty [options] [archive]
shrinkpretty --list ARCHIVE
shrinkpretty --extract ARCHIVE DEST
shrinkpretty --create OUT.zip|OUT.tar|OUT.tar.gz INPUT...
```

- `--list` prints the format, entry counts, sizes, and a table of every entry (type, size, packed size, method, modified time, name, plus `[encrypted]`, `[unsupported]`, `[unsafe]` and `[zip64]` flags where relevant). Exit code 0 means the archive was parsed; unsupported entries are still listed.
- `--extract` extracts all entries to `DEST`, prints the log to stdout, and exits non-zero if any entry failed.
- `--create` creates an archive from the given files/folders; the format comes from `OUT` (extension must be `.zip`, `.tar`, `.tar.gz` or `.tgz`); inputs become entries by basename. Exit code 0 means success.
- GUI options: `--theme light|dark`, `--width N`, `--height N`, `--select PATH|INDEX` (preselect an entry; accepts a full path, a basename, or a numeric index), `--picker DIR` (open the picker at startup), `--render OUT.png` (offscreen render; no X server needed), `--version`, `--help`.

The example archives in `examples/` are read/write demonstrations; `examples/source/` contains a few small files for trying archive creation.

## Formats

| Format | Read | Write |
| :--- | :--- | :--- |
| **ZIP** | Store and Deflate (raw DEFLATE), data-descriptor entries, UTF-8 and CP437 names, ZIP64 extra fields/EOCD, directories, Unix permission bits, symlink detection; encrypted and other compression methods are listed and marked unsupported | Store/Deflate per file; directories; Unix modes; standard ZIP only (no ZIP64 creation, max 65,534 entries) |
| **TAR** | USTAR, GNU long names, PAX `path`/`size`/`mtime`; regular files, directories, symlinks/hardlinks/special files listed but skipped | Regular files and directories; GNU long-name records; modes and mtimes; two zero blocks at the end |
| **TAR.GZ / TGZ** | TAR inside a gzip member (including concatenated gzip members) | TAR compressed with gzip |
| **GZIP** | Single-file gzip (file name from the gzip header when present, otherwise the archive name minus `.gz`); CRC and length verified | Not standalone (only as the TAR.GZ writer) |

ZIP method names are displayed for the common methods (Store, Deflate, Deflate64, BZip2, LZMA, Zstd, AES, Other). Deflate64, BZip2, LZMA, Zstd and encrypted ZIP entries are not decoded — they appear in the list, their metadata is available and extraction/preview reports why they were skipped. When reading, gzip CRC-32/size and ZIP CRC-32/sizes are verified.

## Archive engine notes

`src/deflate.c` implements CRC-32, a puff-style canonical-Huffman inflater (stored, fixed and dynamic blocks, byte-at-a-time bit reading), a fixed-Huffman LZ77 deflater with a 32 KB window and a stored-block fallback, and the gzip wrapper. `src/archive.c` implements ZIP central-directory parsing (including ZIP64 extra fields, data descriptors, DOS timestamps, CP437→UTF-8 name conversion and Info-ZIP `0x7075` Unicode path extras), TAR parsing (USTAR/GNU/PAX, base-256 numeric fields), path sanitisation, extraction and ZIP/TAR writers. Everything is original Apache-2.0 code in this project.

Limits: the whole archive is loaded into memory; archives and individual extracted files are capped at 512 MB (the creation total is also capped at 512 MB); decompressed gzip data is capped at 512 MB. Text preview is limited to 256 KB; image preview to 32 MB and 16 million decoded pixels.

Path safety: names are converted to forward slashes, components `.` are dropped, leading `/`, drive-letter prefixes and any `..` component set an `unsafe` flag; such entries are shown but skipped on extraction. TAR link entries and ZIP Unix symlinks are never materialised. On extraction, parent folders are created with `mkdir -p`-style checks, existing symlinks at target file paths are unlinked, and files are opened with `O_NOFOLLOW`. Existing regular files are overwritten. The target filesystem must allow symlinks to be created to exercise the link-skipping guarantees (Windows-mounted folders via WSL may translate permissions differently).

## Project layout

```text
shrinkpretty/
├── build.ps1 / build.sh          compile with AndoC (7 units; native Windows default; Linux target optional)
├── run.ps1 / run.sh              launch helpers (run.ps1 native; -Wsl for Linux ELF/WSLg)
├── scripts/make-sysroot.sh       create .sysroot from the running Ubuntu/WSL system
├── src/                          4 app units (+ shared prettyui font/gfx/x11 units)
│   ├── archive.h / archive.c     ZIP/TAR/gzip catalogue, extraction and creation
│   ├── deflate.h / deflate.c     CRC-32, raw DEFLATE inflate/deflate, gzip
│   ├── highlight.h / highlight.c line-oriented syntax highlighting (shared design with editpretty)
│   └── app.c                     window chrome, list, previews, picker, prompts, output drawer, CLI
├── examples/
│   ├── sample.zip                demo archive (built with shrinkpretty)
│   ├── sample.tar.gz             the same demo content as a compressed TAR
│   └── source/                   a few small files to try the creation flow
├── docs/                         screenshots
├── LICENSE                       Apache License 2.0
├── NOTICE                        attribution (stb is shared via ../shared/prettyui/third_party)
└── README.md
```

This folder is the `shrinkpretty/` project inside [prettysuite](../README.md). The shared renderer/font/X11/theme modules and stb headers live in `../shared/prettyui/`. Generated locally and ignored by git: `shrinkpretty`, `shrinkpretty.exe` (binaries), `build/`, `.sysroot/`, extracted demo folders, and test captures.

## Testing performed

- **Native Windows:** built with `build.ps1` using the Windows-posix target; `--list` accepted forward-slash and backslash archive paths; `--extract` created nested folders/files under a Windows destination and extracted the sample archive correctly; `--create` accepted Windows drive paths as inputs and produced ZIP/TAR.GZ archives that listed correctly; offscreen renders opened the GUI state and a picker on Windows paths; `run.ps1` opened a real window. The native font fallback (Segoe UI/Consolas/Georgia) and UTF-8 names (`café-notes.txt`) rendered and round-tripped.
- **DEFLATE and gzip:** 20 sample buffers (empty, repetitive text, real source files, random bytes up to 300 KB) were round-tripped against Python's `zlib` raw-deflate at levels 0/1/6/9 and `gzip`; our inflater accepted every stream and our deflater/gzip output was accepted by Python. All checks pass.
- **Archive interoperability (Python `zipfile`, `tarfile`, `gzip` as the reference):** ZIP Store and Deflate archives; TAR in USTAR, GNU and PAX formats; TAR.GZ; single-file GZIP; extraction and mode preservation on a Linux filesystem; Unicode names and CP437 (legacy, no UTF-8 flag); GNU long paths (>100 characters) in both directions; forced ZIP64 local metadata and a hand-built ZIP64 EOCD archive; streaming ZIP with data descriptors; empty archives; unsafe paths, symlinks and BZip2 entries skipped or reported; mode preservation. Archives created by shrinkpretty (ZIP, TAR, TAR.GZ, including an empty folder) opened cleanly with Python and extracted back identically. All checks pass.
- **Synthetic-input GUI runs** (WSLg, `SHRINKPRETTY_TEST_SYNTHETIC_ONLY=1` so real keystrokes cannot interfere): extract-all via F9 + default destination; mark two files with Space and extract only those; Ctrl+N create a ZIP from marked picker entries through the Save As prompt; mouse-click the **Open** button and open an archive from the picker; create a TAR.GZ with an invalid-extension retry. All five scenarios pass. Captured frames were also used to verify the extraction prompt, the output drawer, F8 closing/reopening it, the creation picker with marks, the Save As prompt, and the open-failure state.
- **What the screenshots show:** offscreen renders (`--render`) for the main light view, dark image preview, picker and welcome state; live X11 window captures for the prompt/drawer/create states. The sample archive is in `examples/sample.zip`.
- **Sanitizers:** full-app and engine ASan/UBSan runs over list/extract/create and offscreen rendering report no diagnostics (leak detection is disabled where ptrace is restricted in this WSL environment).
- **Build:** clean AndoC build via `build.ps1` (vendored AndoC 0.1.0), and gcc `-Wall -Wextra` compiles cleanly apart from harmless path-truncation warnings.

## Limitations

- One archive is open at a time; the contents view is a flat, sorted list rather than a folder tree (paths are shown in full).
- Existing archives cannot be edited: no add/delete/rename/repack inside an open archive, no drag-and-drop, and no delete/rename of files from within the app. Creation always builds a new archive from files on disk.
- Archives and extracted files are capped at 512 MB; the whole archive is held in memory. Standard ZIP writing is limited to 65,534 entries and 4 GB offsets/sizes (ZIP64 is read, not written).
- Only Store and Deflate ZIP compression is decoded; BZip2/LZMA/Zstd/Deflate64/AES entries are listed with metadata but cannot be previewed or extracted. File decryption and password-protected archives are not supported.
- TAR/GZIP support covers regular files, folders and metadata display for links/special files; symbolic and hard links are skipped on extraction and creation. Extended attributes, ACLs, ownership, and extraction timestamps are not restored; permission bits are restored best-effort. Creation records mtimes in ZIP/TAR headers, but extraction does not apply archived mtimes to written files.
- A standalone `.gz` file can be read/previewed/extracted, but only `.tar.gz`/`.tgz` archives can be created; creating a plain single-file gzip is not implemented.
- Preview is intentionally bounded: text up to 256 KB, images up to 32 MB (PNG/JPEG/GIF/BMP/TGA/PSD/HDR/PNM recognized by extension), and image previews over 16 million pixels are refused. No PDF, office, media or binary hex preview.
- The picker hides dotfiles and does not accept a typed path; paths are typed only in the prompt used for extraction destinations and new archive output. Overwriting existing archives/extracted files proceeds after the prompt warning rather than a separate confirmation dialog.
- No zoom control; only light/dark themes. The UI font chain is Ubuntu and DejaVu on Linux, and Segoe UI/Consolas/Georgia on native Windows; glyphs absent from all loaded fonts (for example many CJK characters in file names) are not rendered.
- AndoC is a build tool only; see the repository-level [vendor/andoc/README.md](../vendor/andoc/README.md) for its pinned provenance and licensing status.

## License and credits

Copyright 2026 balrogbob. The source, documentation, example archives and bundled assets in this project are licensed under the **Apache License, Version 2.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).

- [`stb_truetype.h`](../shared/prettyui/third_party/stb_truetype.h), [`stb_image.h`](../shared/prettyui/third_party/stb_image.h) and [`stb_image_write.h`](../shared/prettyui/third_party/stb_image_write.h) are Sean Barrett / stb contributors' public-domain / MIT dual-licensed headers (see [`../shared/prettyui/third_party/LICENSE`](../shared/prettyui/third_party/LICENSE)). They render glyphs, decode preview images and write PNG screenshots, and are shared with the other prettysuite apps.
- The archive engine, DEFLATE implementation, CRC-32 and all UI code are original Apache-2.0 code in this repository. **No zlib, libarchive, minizip or GUI toolkit is linked**. The Linux build links only `libc.so.6` and `libm.so.6`; the native Windows build links the BP/BX runtime through AndoC and only Windows system DLLs.
- **AndoC** ([github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC)) is the compiler used to build shrinkpretty; prettysuite vendors a pinned AndoC 0.1.0 Windows build with BP/BX at [`../vendor/andoc/`](../vendor/andoc/README.md). It is required to build shrinkpretty and is distributed under the AndoC License, version 1.0 (source-available; see `vendor/andoc/LICENSE`), not under shrinkpretty's Apache-2.0 license. shrinkpretty is **Compiled with AndoC**, as required by that license's credit condition.
- Fonts are loaded at runtime from the Windows system Fonts folder on native Windows, or from the system's Ubuntu and DejaVu packages on Linux; none are redistributed. The example archive's `assets/preview.png` is a screenshot of editpretty from this suite.
