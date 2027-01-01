# diffpretty

**A small side-by-side/unified text diff, line-level merge and recursive folder comparison tool.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, and built on the shared `prettyui` shell and `prettycore` helpers. The diff and directory-comparison engines are written from scratch.

![diffpretty showing a side-by-side C file comparison with word highlights](docs/screenshot-side.png)

<p align="center"><em>Side-by-side view: paired changed lines with word-level highlights, inserted lines, and a current-change marker on both sides.</em></p>

![diffpretty in unified view](docs/screenshot-unified.png)

<p align="center"><em>Unified view: one column with both line numbers, <code>-</code>/<code>+</code> signs, and the same word highlights.</em></p>

![diffpretty comparing two folders](docs/screenshot-dir.png)

<p align="center"><em>Folder comparison: changed, only-left, only-right and type-conflict files, with sizes and a summary.</em></p>

![diffpretty in the dark theme](docs/screenshot-dark.png)

## Highlights

- **Side-by-side and unified views.** `V` (or the **Unified** toggle) switches between two-column side-by-side and single-column unified displays. Line numbers are shown on both sides in unified view; long lines clip to their text column rather than wrapping.
- **Line and word highlights.** Changed lines get a red/green (delete/insert) or red + green (paired change) background. For paired changed lines a token-level Myers diff highlights the changed words inside each line.
- **Jump between changes.** `N` / `P` (or **Next** / **Prev**) cycle through change blocks, wrapping at the ends, and scroll the target block into view. The current change has accent markers in the gutter and on the far edge of the row. The toolbar and status bar summarize the changes (`3 changes · +7 -2`).
- **Merge a change, then save when ready.** `F5` copies the current change block from left to right; `F6` copies it from right to left. The target file is updated in memory only, marked with `*` in the header/chip and `unsaved` in the status bar, and the diff is recomputed immediately (so you can keep applying changes from top to bottom). `Ctrl+S` or **Save** writes modified file(s) atomically via `pc_write_file_atomic`.
- **Safe unsaved-change handling.** Opening a side (`Ctrl+O` / `Ctrl+Shift+O`), choosing a folder pair, returning to the folder list, quitting with `Ctrl+Q`, or closing the window while a file is modified asks before discarding changes. `Escape` cancels the confirmation.
- **Ignore whitespace.** `W` (or **Ignore WS**) toggles whitespace-insensitive line matching; existing unsaved edits are preserved and the diff is recomputed. Toggling it back restores whitespace-sensitive matching.
- **Recursive folder comparison.** Pass two folders (or use **Dir** and choose two folders) to compare their file trees:
  - changed files (different byte contents; directory entries include size pair);
  - files only on the left or only on the right (recursively collected);
  - type conflicts (a folder on one side and a file on the other).
  Identical files are counted but not listed, so the list focuses on differences. Entries are sorted by relative path.
  - `↑`/`↓`/`PgUp`/`PgDn`/`Home`/`End` select a row; `Enter` or double-click opens the file pair in the text diff view; `Escape` or **List** returns to the list (refreshing it after merges/saves).
  - The file detail view has the full merge/save/copy/view controls; `Ctrl+S` also refreshes the folder list counts.
- **Binary files.** Text files up to 8 MB are loaded and compared; NUL/control-byte scanning marks binary files, which are summarized as identical or differing with the first differing byte offset and byte counts. Binary merging is refused (the message says so).
- **CRLF normalisation.** Text files have `\r\n` and lone `\r` normalised to `\n` before line splitting; line-ending-only differences are therefore not shown. Saving a merged file writes LF-normalised text.
- **Shared shell and themes.** `pui` supplies the brand bar, status bar, light/dark themes (`F2`, `Ctrl+T`, moon/sun), file pickers, folder pickers and confirmation modals. Topbar: **Open left**, **Open right**, **Save**.
- **Tiny stack.** Only `libc` and `libm` are linked. No diff library, GUI toolkit, `libX11`, zlib or archive library is used. The original line-diff/merge engine in `src/diff.c` is UI-independent and is reused by prettybox's v2 `diff` applet.

## Quick start

This is the `diffpretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\diffpretty
.\build.ps1                       # native Windows build -> .\diffpretty.exe
.\run.ps1                         # examples\left.c vs examples\right.c
.\run.ps1 -Left examples\left.c -Right examples\right.c -Unified
.\run.ps1 -Left examples\dir-a -Right examples\dir-b
.\run.ps1 -Theme dark
```

The optional Linux/WSL build:

```bash
cd prettysuite/diffpretty
./build.sh
./run.sh examples/left.c examples/right.c
./run.sh --unified examples/left.c examples/right.c
./run.sh examples/dir-a examples/dir-b
```

Offscreen rendering needs no display:

```powershell
.\diffpretty.exe --render side.png examples\left.c examples\right.c
.\diffpretty.exe --render unified.png --unified --theme dark examples\left.c examples\right.c
.\diffpretty.exe --render folders.png examples\dir-a examples\dir-b
```

Use `./diffpretty` on Linux/WSL instead of `.\diffpretty.exe`.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `diffpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links `libc.so.6` and `libm.so.6` only; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `DIFFPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`; `scripts/make-sysroot.sh` (from the suite) can create one.

## Using diffpretty

### Command line

```text
diffpretty [options] <left> <right>
diffpretty [options] --left <path> --right <path>
```

Both paths must be readable files or both must be folders. With no paths the window starts empty; use **Open left** and **Open right** (or **Dir**). Options:

| Option | Meaning |
| :--- | :--- |
| `--left PATH`, `--right PATH` | Left/right file or folder |
| `--unified` | Start in unified view |
| `--ignore-ws` | Start with whitespace-insensitive matching |
| `--theme light\|dark` | Start theme (default `light`) |
| `--width N`, `--height N` | Window/render size (default 1280×840, minimum 940×620) |
| `--render OUT.png` | Render offscreen and exit |
| `--version`, `--help` | Version / usage text |

### Keyboard — file diff

| Key | Action |
| :--- | :--- |
| `↑` / `↓`, `PgUp` / `PgDn`, `Home` / `End` | Scroll the diff |
| `N` / `P` | Next / previous change block |
| `V` | Toggle side-by-side / unified view |
| `W` | Toggle ignoring whitespace |
| `F5` | Copy current change left → right (in memory) |
| `F6` | Copy current change right → left (in memory) |
| `Ctrl+S` | Save modified file(s) |
| `Ctrl+O` / `Ctrl+Shift+O` | Open left / right file picker |
| `X` | Swap sides (paths, text, dirty flags and diff) |
| `Ctrl+Q` | Quit, confirming first if there are unsaved changes |
| `F2` / `Ctrl+T` | Toggle light/dark theme |

### Keyboard — folder comparison

| Key | Action |
| :--- | :--- |
| `↑` / `↓`, `PgUp` / `PgDn`, `Home` / `End` | Select a differing file row |
| `Enter` or double-click | Open the selected file pair in the diff view |
| `Escape` | Return to the folder list (confirming if a detail merge is unsaved) |
| `Dir` button | Choose a new left/right folder pair |
| `Swap` (`X`) | Swap the two folders and recompute the list |

Once a file pair is open, all file-diff controls apply (including `V`, `W`, `N`/`P`, `F5`/`F6`, `Ctrl+S`, `Save`, `Open left/right`). Opening a file via the topbar picker or choosing **Dir** switches out of a folder comparison. **List** (or `Escape`) returns from a file detail to the folder list; the list is re-compared as it is shown.

### Mouse and toolbar

- Topbar: **Open left** (`Ctrl+O`), **Open right** (`Ctrl+Shift+O`), **Save** (`Ctrl+S`, primary).
- Card toolbar: **Swap**, **Unified** toggle (active in unified view), **Ignore WS** toggle, **Prev**, **Next**, **Copy →**, **← Copy**, **Dir**, **List**.
- Wheel scrolls the diff or folder list by three rows. Folder rows highlight on hover and can be selected by click or opened by double-click.
- File pickers use the shared `pui` file browser; **Dir** opens two folder pickers in sequence (left, then right).
- Disabled controls are dimmed; clicking most unavailable controls produces a short status message instead of an action.

### Merge and save semantics

- A **change block** is a maximal run of non-equal rows in the diff: paired changed lines plus any extra deleted or inserted lines. `F5`/`F6` replace the target side's lines for that block with the source side's lines for the same block. For a pure insertion (right-only lines), left → right removes those lines from the right; for a pure deletion (left-only lines), left → right inserts them into the right. A right-only entry in folder detail merges into a new left file on save; a left-only entry merges into a new right file on save.
- After copying, chunks are recomputed and the current-change index is clamped; if no changes remain the files are reported identical (possibly with `ignore_ws` on, while whitespace-only differences still exist on disk).
- Merges are line-based: word highlights are visual only, and a changed line is replaced as a whole when copied. There is no character-level or three-way merge.
- Target files keep their existing final-newline style; an empty target adopts the source's final-newline style when filled. Newly written lines use LF, and saving writes the normalised in-memory text.
- Save uses `pc_write_file_atomic` (sibling temporary + rename) and reports failures in a dialog. In folder detail, saving also refreshes the directory summary.
- Dirty tracking is per side (`*` in the side header and chip accent, `unsaved` in the status bar). **Swap** carries dirty flags with the files; opening new files / choosing a new folder pair / returning to the folder list / quitting / closing the window confirm before discarding.
- Binary files cannot be merged; **Copy** refuses with a status message. Type-conflict folder rows cannot be opened as text pairs.

### Limits

- Text file limit: **8 MB** per file and 60,000 lines; larger files or too many lines report an error instead of diffing. Very large edit distances (more than 2048 line edits) fall back to a middle-block replace (prefix/suffix still matched); word-level highlighting has its own token and edit-distance caps and falls back to whole-line highlighting.
- The text diff engine uses 64-bit line/token hashes for matching; a collision is extremely unlikely and would only misalign a highlighted/diffed line.
- Directory comparison streams file contents for equality (no text size limit for the compare itself) but only reports differing/one-sided/type-conflict entries; identical files and empty folders are counted/ignored. Non-regular entries such as symlinks are conservatively reported as differing; folder symlinks are not followed recursively. File contents cannot be previewed or hex-dumped from the folder list.
- No undo/redo stack for merges (re-open the file or discard changes before saving); no three-way merge, patch export/apply, syntax highlighting, character-level diff, side-scroll for very long lines, or file watcher. Saved files are fixed LF and do not preserve original CRLF endings.
- Paths are resolved to absolute paths with `realpath` where available; `~` expands to the home folder. File pickers are the shared `pui` browser.
- High-DPI scaling and partial redraws remain shared `prettyui` roadmap items; the window uses full-frame presentation.

## Architecture

| File | Role |
| :--- | :--- |
| `src/diff.h`, `src/diff.c` | Original diff engine and merger: file loading with CRLF/CR normalisation and binary detection; line hashing (including whitespace-insensitive normalisation); Myers shortest-edit-script over hashes with common prefix/suffix trimming, an edit-distance cap with middle-block fallback, and trace storage; tokeniser and word-level Myers spans; row/chunk construction (paired changes, deletions, insertions); `diff_apply_chunk` line-block replacement and recompute; binary first-difference reporting. |
| `src/dircmp.h`, `src/dircmp.c` | Recursive folder comparison: sorted name merge from both folders, recursive descent for common subfolders, streaming 64 KB file-content comparison, one-sided tree collection, type-conflict detection, relative-path sorting and summary counts. Symlinks/special files are reported conservatively. |
| `src/app.h`, `src/draw.c` | App state, layout and drawing: toolbar; side-by-side and unified diff panels with line numbers, signs, word/line highlight backgrounds, current-change markers and scrollbar; folder comparison list with status pills and size hints; welcome/error/binary messages; theme-aware controls. |
| `src/app.c` | Actions and input: path resolution, file/folder loading, unified-line cache construction, merge copy and save, dirty checking and discard confirmations, swap, view/ignore toggles, change navigation, folder list navigation and detail open/back, file/folder pickers, CLI parsing, `--render`, `--help`. |
| `../shared/prettyui/src/` | Shared `font`, `gfx`, raw `x11`, `theme`, `pui` app shell and modal widgets (`font,gfx,x11,pui,pui_modal` compiled). |
| `../shared/prettycore/src/pc.c` | Shared `PcBuf`, path helpers, atomic file writes, parsing and formatting. |

The native Windows build compiles 10 sources in one AndoC invocation (`diff.c dircmp.c draw.c app.c` plus shared `font.c gfx.c x11.c pui.c pui_modal.c pc.c`). The optional Linux flow compiles each unit and links `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` with `-nostdlib`.

### Renderer notes

- The side-by-side panel is split into two independently clipped text columns with a shared row grid, gutter line numbers, sign columns (`-`/`+`) and word-span highlight rectangles drawn behind the monospaced text. Unified rows reuse the same spans from `DResult` rows and show left/right line-number columns.
- Text is drawn with `FONT_MONO` at 11 px on a 17 px row grid and clipped per side/text column, so long lines never bleed into the other column. Word-span rectangles are positioned with `gfx_text_width` on the prefix bytes, avoiding UTF-8 byte/character width assumptions.
- Scroll positions are displayed-row indices (not source-line numbers) so scrolling is smooth across inserts/deletes; Next/Prev scrolls to the current chunk's start via a precomputed unified chunk index or the chunk's row start in side view.
- The folder list is virtualised to the visible row count with a thin scrollbar, status pills coloured by kind (amber changed, red only-left, green only-right, accent type), and right-aligned sizes (`L → R` for changed files).

## Testing performed

- **Diff engine (gcc, Linux):** identical files; single-line change with left/right word spans (`two`/`TWO`; `brave`/`bold`); pure insertion and deletion; empty-vs-content both directions; multi-chunk merge all left→right and all right→left converging to byte-identical files; whitespace-sensitive vs insensitive matching; trailing-newline preservation and empty-target newline adoption; CRLF normalisation; binary equality and first-difference offset with merge refusal; missing-file errors; 2300-line totally different files triggering the edit-distance fallback and still merging. All checks pass.
- **Directory comparison (gcc, Linux):** changed files (including equal-size different content), nested changed files, recursive only-left and only-right trees, identical-file and identical-subtree counts, type conflict (folder vs file), empty folders ignored, sorted relative paths, swapped-side semantics, and missing-folder errors. All checks pass.
- **Live WSLg session — file merge (synthetic raw-X11 input, shared `PRETTY_TEST_SYNTHETIC_ONLY=1` hook):** started on `examples/left.c` / `examples/right.c`; sent eight `F5` presses, confirmed the on-disk right file was still original before saving, `Ctrl+S`, and verified the right file byte-equals the left. Repeated fresh with `F6` copying right→left; verified the left file byte-equals the right and the right source stayed unchanged.
- **Live WSLg session — dirty guard:** pressed `F5` once (target on disk unchanged), `Ctrl+Q` and confirmed the app stayed open with the discard prompt, `Escape` kept it open, then `Ctrl+Q` + `Return` exited cleanly and the target file was still unchanged.
- **Live WSLg session — toggles:** toggled unified view, ignore-whitespace, next change, previous change, and back again without issue; `Ctrl+S` on clean files and `Ctrl+Q` exited cleanly.
- **Live WSLg session — folder comparison:** opened two folders, `Enter` opened the first differing file (`a.txt`) in detail, `F5` copied the change in memory (right file still unmerged on disk), `Ctrl+S` wrote the merged right file, `Escape` returned to the refreshed list (the now-identical entry gone), `Enter` opened the only-left entry in detail, `Escape` returned, and `Ctrl+Q` exited cleanly.
- **Native Windows engine harness (console `.exe` built with AndoC):** file load/diff/apply-to-identical/atomic-save/reload round trip and recursive folder comparison counts on `F:` paths. Printed `NATIVE DIFFPRETTY ENGINE PASS`.
- **Native Windows app:** `build.ps1` built `diffpretty.exe` (1.1 MB, 10 sources); `--version` prints `diffpretty 1.0`; light/dark and file/folder renders were produced and inspected; `run.ps1` launched a real native window titled `diffpretty — left.c vs right.c` and closed cleanly.
- **ASan/UBSan:** diff engine tests, directory-comparison tests and offscreen renders (file side-by-side/unified and folder list) ran under `-fsanitize=address,undefined` with leak detection disabled (the environment blocks ptrace) and reported no sanitizer diagnostics.
- **Strict compile:** `gcc -std=c11 -O2 -Wall -Wextra` builds all app and shared units cleanly.
- **Optional Linux ELF:** `build.ps1 -Target linux` built `diffpretty` (426 KB) via AndoC and the sysroot; the ELF printed its version and rendered a PNG through the same render path.

## Known limitations

- Merge is line-block based with no hunk-level undo/redo; there is no three-way merge, patch file import/export, manual edit mode, or character-level replacement. Word highlights do not affect what gets copied.
- File comparison is limited to files up to 8 MB / 60,000 lines (read in full); larger files fail with an inline error. Diff alignment uses 64-bit hashes; word spans are skipped (whole-line highlight fallback) when token/edit caps are exceeded.
- Binary files are only summarized (identical vs first differing byte); no hex view, and binary merge is not supported. Folder comparison treats symlinks and other non-regular files conservatively as differing and does not recurse into symlinked folders.
- Saving merged files normalises all line endings to LF and writes the entire file atomically; it does not preserve CRLF. Permission bits and timestamps are left to the filesystem / `pc_write_file_atomic` (no permission preservation logic).
- No file watcher/auto-reload, inline editing, line selection, folding, horizontal scrolling for very long lines, syntax highlighting, or shared/global undo history. Undoing an applied chunk is done by applying the opposite direction before saving or discarding and reloading.
- Folder detail and list share a single in-memory dirty state; returning to the list discards unsaved detail edits after confirmation. The list refreshes on return and after saving in detail, but external changes require re-running **Dir** or opening the folders again.
- No project integration or “open in editpretty/filepretty” buttons yet; those belong to the shared cross-app roadmap work.
- High-DPI scaling and partial redraws are not yet implemented in shared `prettyui`.

## Building

### Requirements

- Windows 10/11 x86_64 for the native build (no WSL, X server or sysroot needed). For the optional Linux ELF: x86_64 Linux/WSLg.
- AndoC: the vendored Windows build at [`../vendor/andoc/`](../vendor/andoc/README.md), legacy local placements, or a native `andoc` on `PATH` for `build.sh` / `-Target linux`. Override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `DIFFPRETTY_ANDOC`.
- A Linux sysroot only for `-Target linux` / `build.sh` (`.sysroot/` in this folder, `../.sysroot/`, `-Sysroot`, or `PRETTY_SYSROOT` / `ANDOC_SYSROOT` / `DIFFPRETTY_SYSROOT`).
- Fonts as described under *Runtime requirements*. No additional libraries are needed.

### Build scripts

```powershell
.\build.ps1                 # native Windows: one AndoC invocation -> .\diffpretty.exe
.\build.ps1 -Clean          # remove build/ and the old .exe first
.\build.ps1 -Console        # console subsystem (for debugging)
.\build.ps1 -Target linux   # optional Linux ELF -> .\diffpretty
.\build.ps1 -Andoc C:\tools\andoc\andoc.exe -Sysroot C:\tools\andoc-sysroot
```

`build.ps1` defaults to `--target=x86_64-windows-posix` with `-O2 -std=c11 -mwindows -I src -I ../shared/prettyui/src -I ../shared/prettyui/third_party -I ../shared/prettycore/src ... -lm`, linking BP and BX into one self-contained PE. The `-Target linux` flow compiles app and shared units separately with `--sysroot`, then links with `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` and `-nostdlib`.

`build.sh` defaults to the Linux ELF using a native `andoc` when present, otherwise it delegates to `build.ps1` via PowerShell interop; `./build.sh windows` cross-compiles `diffpretty.exe`. `run.ps1` launches the native `.exe`; `-Wsl` launches the Linux ELF in WSLg. `run.sh` is the WSL/Linux launcher. `run.ps1` accepts `-Left`, `-Right`, `-Unified`, `-IgnoreWS`, `-Theme`, `-Width`, `-Height` and `-Render`.

## Project layout

```text
diffpretty/
├── build.ps1 / build.sh         compile with AndoC (native Windows default; Linux optional)
├── run.ps1 / run.sh             launch helpers (native Windows default; -Wsl for Linux ELF)
├── src/
│   ├── app.c                    actions, merge/save, input, CLI and main
│   ├── draw.c                   layout and drawing (diff panels, folder list, toolbar)
│   ├── diff.c / diff.h          from-scratch Myers line/word diff engine and merge primitives
│   ├── dircmp.c / dircmp.h      recursive folder comparison
│   └── app.h                    shared internal app state
├── examples/
│   ├── left.c / right.c         C file pair with word, line and insertion changes
│   ├── dir-a/                   sample folder: config.txt, nested/app.txt, only-left.txt, same.txt
│   └── dir-b/                   sample folder: config.txt, nested/app.txt, only-right.txt, same.txt
├── docs/
│   ├── screenshot-side.png      light theme, side-by-side diff
│   ├── screenshot-unified.png   light theme, unified diff
│   ├── screenshot-dir.png       sample folder comparison
│   └── screenshot-dark.png      dark theme, side-by-side diff
├── LICENSE                      Apache License 2.0, plus the "Compiled with AndoC" credit
├── NOTICE                       attribution
└── README.md
```

Generated locally and ignored by git: `diffpretty`, `diffpretty.exe`, `build/`, `.sysroot/`.

## License & third-party

Copyright 2026 balrogbob. The source, documentation and bundled assets in this project are licensed under the **Apache License, Version 2.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).

- [`stb_truetype.h`](../shared/prettyui/third_party/stb_truetype.h), [`stb_image.h`](../shared/prettyui/third_party/stb_image.h) and [`stb_image_write.h`](../shared/prettyui/third_party/stb_image_write.h) are Sean Barrett / stb contributors' public-domain / MIT dual-licensed headers (see [`../shared/prettyui/third_party/LICENSE`](../shared/prettyui/third_party/LICENSE)). diffpretty itself does not decode images; the shared `prettyui` build links the stb headers.
- `diff.c`/`diff.h`, `dircmp.c`/`dircmp.h`, `draw.c` and `app.c` are original Apache-2.0 code written for prettysuite; no diff, merge, archive or GUI toolkit library is linked.
- The example files in `examples/` were written for this project and are covered by the project's Apache-2.0 license.
- **AndoC** ([github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC)) is the compiler, assembler and linker used to build and run-compile projects. prettysuite vendors a pinned AndoC 0.1.0 Windows build with BP/BX at [`../vendor/andoc/`](../vendor/andoc/README.md); it is distributed under the AndoC License, version 1.1 (source-available; see `vendor/andoc/LICENSE`), not under diffpretty's Apache-2.0 license. diffpretty is **Compiled with AndoC**, as required by that license's credit condition.
- Fonts are loaded at runtime from the Windows system Fonts folder on native Windows, or Ubuntu/DejaVu system packages on Linux; no font files are redistributed.
