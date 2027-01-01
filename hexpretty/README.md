# hexpretty

**A small hex viewer/editor with byte-patch undo, offset search, goto, an inspector and annotations.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, and built on the shared `prettyui` shell and `prettycore` helpers. **Read-only by default** — editing is an explicit mode you toggle on.

![hexpretty showing the sample binary with cursor, inspector and annotations](docs/screenshot-hex.png)

<p align="center"><em>Hex + ASCII view of <code>examples/sample.bin</code>: offset gutter, 16-byte rows with byte-index headings, cursor cell, annotation markers, and the Inspector showing the cursor byte, endianness interpretations and annotations.</em></p>

![hexpretty in the dark theme](docs/screenshot-dark.png)

<p align="center"><em>The same sample in the dark theme with the cursor on the ASCII text and two annotations.</em></p>

![hexpretty showing an empty file](docs/screenshot-empty.png)

<p align="center"><em>Zero-byte files open cleanly with a centred empty-state message; the Inspector still shows the file metadata.</em></p>

## Highlights

- **Hex + ASCII dump.** Sixteen bytes per row in a monospaced grid with 8-digit hex offsets, byte-index column headings (`00`–`0F`), and an ASCII column that shows printable bytes (`0x20`–`0x7E`) and `.` for everything else. The current row's offset is accent-coloured; the cursor byte is highlighted in both the hex and ASCII columns (filled more strongly in edit mode).
- **Read-only by default.** `Ctrl+E`, the **Edit** toolbar toggle, or pressing `Edit` switches to edit mode and back. In read-only mode hex digit keys do nothing; leaving edit mode, reopening or reverting resets to read-only. `Esc` clears a half-typed nibble first, then leaves edit mode, then clears a search match.
- **Byte patching with undo/redo.** In edit mode type two hex digits (`0-9`, `A-F`) to patch the byte under the cursor:
  - the first digit is held as the high nibble (cursor shows a live preview; status bar reports it),
  - the second digit writes the byte, records an undo entry, marks the file dirty and advances the cursor by one byte (clamped to the last byte),
  - identical values are a no-op and do not create an undo entry,
  - `Backspace` clears a pending nibble or moves left one byte; arrows/PageUp/PageDown/Home/End move the byte cursor (`Home`/`End` go to the row edges; `Ctrl+Home`/`Ctrl+End` go to the file edges).
  `Ctrl+Z` / `Undo` steps back, `Ctrl+Y` or `Ctrl+Shift+Z` / `Redo` steps forward (up to 4096 byte edits; the oldest entry is dropped past the cap). Undo/redo move the cursor to the affected byte.
- **Explicit save and dirty guards.** Edits stay in memory and are marked by `*` in the title path/chip and status bar; the mode pill reads `EDIT *` / `READ-ONLY *`. `Ctrl+S` or **Save** writes the whole file atomically via `pc_write_file_atomic` and clears dirty. Opening another file (`Ctrl+O` / **Open**), Revert (`Ctrl+R` / **Revert**), quitting (`Ctrl+Q`) or closing the window while dirty asks before discarding; `Esc` cancels.
- **Revert from disk.** `Ctrl+R` reloads the current file (asking first if dirty), preserving external changes since it was opened. It clears annotations, search pattern, edit history and returns to read-only.
- **Goto offset.** `Ctrl+G` or **Goto** prompts for a decimal or `0x`-prefixed hex offset (e.g. `64`, `0x40`); `--goto OFFSET` does the same on startup. Offsets past the end clamp to the last byte. Empty files cannot be navigated/edited.
- **Byte search.** `Ctrl+F` or **Find** opens a pattern prompt:
  - hex bytes with optional separators and `0x` prefixes: `89 50 4E 47`, `89504e47`, `0x41,0x42:0x43`;
  - or quoted text: `"hello world"` (inner bytes searched verbatim; no escape processing).
  Search starts at the cursor and wraps once; matches are highlighted in amber in both hex and ASCII columns, and the cursor moves to the match. `F3` or **Next** repeats the last pattern from the position after the previous match (wrapping), without reopening the prompt. Reopening Find pre-fills the last pattern text.
- **Inspector panel.** Always visible on the right:
  - **FILE**: path, size (`pc_format_size` + exact byte count), modified time, and the active mode is shown in the header pill;
  - **CURSOR**: offset (`0x%08zX` and decimal), byte value (hex + decimal + printable char or `.`), and 8 bits;
  - **DATA AT CURSOR**: signed 8-bit, little/big-endian 16-, 32- and 64-bit unsigned values, and little-endian `f32` (shown as `--` when fewer bytes remain; floats use `%.6g`);
  - **ANNOTATIONS**: sorted list of offset → note, with `+N more` if they exceed the panel height.
- **Annotations.** `Ctrl+B` or **Annotate** prompts for a label at the current cursor offset (pre-filled when one exists; submitting an empty/whitespace label removes it). Annotated rows get an accent bar in the left gutter. Annotations are **in-memory helpers only**, not written into the file; they are cleared by open/revert and are not dirty. `--annotate OFFSET:TEXT` (repeatable) seeds them on the command line for demos and tests.
- **Navigation and mouse.** Mouse wheel scrolls three rows; clicking the offset gutter, a hex byte cell, or an ASCII character cell selects that byte/row; clicking toolbar buttons invokes the action. A virtual scrollbar appears when the file is taller than the view. Keyboard `Home`/`End` are row edges and `Ctrl+Home`/`Ctrl+End` file edges.
- **Shared shell.** `pui` supplies the topbar (**Open**, **Revert**, **Save**), status bar, brand tile (`0x`), light/dark themes (`F2`, `Ctrl+T`), the file picker, prompts and confirmations.

## Quick start

This is the `hexpretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\hexpretty
.\build.ps1                       # native Windows build -> .\hexpretty.exe
.\run.ps1                         # opens examples\sample.bin
.\run.ps1 -File examples\empty.bin
.\run.ps1 -Goto 0x40 -Annotate "0x40:ASCII sample text starts here"
.\run.ps1 -Theme dark -Render hex.png
```

The optional Linux/WSL build:

```bash
cd prettysuite/hexpretty
./build.sh
./run.sh examples/sample.bin
./run.sh --goto 0x40 --annotate '0x40:ASCII sample text starts here' examples/sample.bin
```

Offscreen rendering needs no display:

```powershell
.\hexpretty.exe --render hex.png examples\sample.bin
.\hexpretty.exe --render dark.png --theme dark --goto 0x4A examples\sample.bin
```

Use `./hexpretty` on Linux/WSL instead of `.\hexpretty.exe`.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `hexpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links `libc.so.6` and `libm.so.6` only; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `HEXPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`; `scripts/make-sysroot.sh` (from the suite) can create one.

## Using hexpretty

### Command line

```text
hexpretty [options] [file]
```

With no file the window opens empty; use **Open** (`Ctrl+O`). Options:

| Option | Meaning |
| :--- | :--- |
| `--goto OFFSET` | Move the cursor to `OFFSET` (decimal or `0x` hex; needs a file) |
| `--annotate OFF:TEXT` | Add an annotation at `OFF` (repeatable, up to 32; needs a file and `OFF` inside the file) |
| `--theme light\|dark` | Start theme (default `light`) |
| `--width N`, `--height N` | Window/render size (default 1280×840, minimum 940×620) |
| `--render OUT.png` | Render offscreen and exit |
| `--version`, `--help` | Version / usage text |

Only regular files can be opened (missing paths and folders report an error); files above **32 MB** are rejected with an inline error. `~` expands to the home folder and paths are made absolute with `realpath` where available.

### Mouse and toolbar

- **Topbar:** **Open** (`Ctrl+O`), **Revert** (`Ctrl+R`), **Save** (`Ctrl+S`, primary).
- **Card toolbar:** **Edit** (toggle, active when editing), **Undo** (`Ctrl+Z`), **Redo** (`Ctrl+Y`/`Ctrl+Shift+Z`), **Goto** (`Ctrl+G`), **Find** (`Ctrl+F`), **Next** (`F3`), **Annotate** (`Ctrl+B`). Disabled controls are dimmed. A hint line to the right summarizes the shortcuts, or the edit-mode rule in edit mode.
- **Hex panel header:** full path (+ `*` when dirty) and a mode pill (`READ-ONLY`, `READ-ONLY *`, `EDIT`, `EDIT *`).
- Clicking the offset gutter selects the first byte of that row; hex/ASCII cells select their byte. The mouse wheel scrolls three rows. The hex panel clips to the visible rows and draws a scrollbar when needed.
- The Inspector is read-only (not clickable).

### Key reference

| Key | Action |
| :--- | :--- |
| `↑`/`↓` | Cursor ±16 bytes |
| `←`/`→` | Cursor ±1 byte |
| `PgUp`/`PgDn` | Cursor ±(visible rows − 1) × 16 bytes |
| `Home`/`End` | Start/end of the current 16-byte row |
| `Ctrl+Home`/`Ctrl+End` | First/last byte of the file |
| `Ctrl+E` or **Edit** | Toggle read-only / edit mode |
| `0-9`, `A-F` in edit mode | Type two hex digits to patch the cursor byte |
| `Backspace` in edit mode | Clear a pending high nibble, else move left one byte |
| `Esc` | Clear pending nibble; else leave edit mode; else clear search highlight |
| `Ctrl+Z` / `Ctrl+Y` / `Ctrl+Shift+Z` | Undo / redo byte patch |
| `Ctrl+G` or **Goto** | Go to offset prompt |
| `Ctrl+F` or **Find** | Find hex bytes / quoted text |
| `F3` or **Next** | Find next occurrence |
| `Ctrl+B` or **Annotate** | Add/replace/clear annotation at the cursor |
| `Ctrl+S` or **Save** | Atomically write the patched file |
| `Ctrl+R` or **Revert** | Reload from disk (confirming if dirty) |
| `Ctrl+O` or **Open** | Open another file via the picker (confirming if dirty) |
| `Ctrl+Q` | Quit (confirming if dirty) |
| `F2` / `Ctrl+T` | Toggle light/dark theme |

### Editing and saving details

- Mode starts read-only on every open/revert. Toggling edit mode requires a non-empty file (`Empty file has no bytes to edit`). Empty files cannot be navigated, edited or annotated; the Inspector and file metadata still work.
- Nibble order is high then low; the high nibble previews in the cursor cell (both hex and ASCII) and the status bar. Moving the cursor, clicking, undo/redo, save, revert, open, toggling edit mode or pressing `Esc` cancels a pending high nibble without changing the file.
- Patching replaces bytes only **in place**: file length never changes; there is no insert/delete, file extension, or multi-byte cut/paste.
- Edits are recorded as `(offset, old, new)` entries. Undo restores the old byte and redo applies the new byte; making a new edit after undoing truncates the redo tail. At the 4096-entry cap the oldest entry is discarded. Undo/redo mark the file dirty even if the visible bytes happen to match what was last saved; save whenever you want to persist and clear the dirty state.
- Save writes the full buffer with `pc_write_file_atomic` (sibling temp + rename) and reports failures in a modal; on success `*` disappears from the title/chip/pill/status bar and the undo history remains available.
- Revert, Open, Ctrl+Q and window close share the discard confirmation when `dirty`; cancelling keeps memory state (and unsaved edits) untouched. Revert also reloads file metadata (size/mtime); Open switches to the new file and resets cursor, scroll, edit mode, search and annotations.
- External modifications are not watched; `Ctrl+R` picks them up. If a save fails (e.g. read-only target), the dirty state is retained so nothing is silently lost.

### Search and goto details

- `Ctrl+G` initial value is the current offset as `0x%08zX`; the prompt does not pre-select it, so clear it with Backspace/Delete or `Home`+`Delete` before typing a different offset. Invalid input shows an "Invalid offset" dialog.
- Find accepts:
  - hex bytes, ignoring spaces, tabs, `,`, `:`, `_` and `0x` prefixes between bytes; an odd nibble count, non-hex characters, an empty input, or a bare trailing `0x` is rejected;
  - quoted text: leading/trailing whitespace around `"..."` is ignored, the bytes inside are searched literally, and an empty/unterminated quote is rejected. Patterns are capped at 256 bytes.
- Search starts at the current cursor and wraps once around the end. The first match sets the amber highlight and moves the cursor; `F3` starts after the previous match's start (`last_find_pos + 1`, wrapping to 0), so a single match is found again on the next wrap. A failed search clears the highlight and says `Pattern not found`.
- The Find prompt pre-fills `pat_input` from the last accepted pattern; `F3` with no pattern reports `No search pattern (Ctrl+F finds)`.
- The search highlight is cleared when the cursor is moved/clicked, when bytes are edited, or on `Esc`; the pattern itself stays available for `F3` until a new file/revert clears it.

### Annotations and Inspector

- Annotations are sorted by offset, one per offset; submitting a new non-empty label replaces the old one, and submitting an empty/whitespace label removes it. At most one accent bar is drawn in a row even when several annotations fall inside that 16-byte row.
- Annotation notes can contain any text; display truncates with an ellipsis to the panel width and lists later annotations as `+N more`.
- Annotations are not persisted to disk, are ignored by dirty tracking/save, and are cleared on open/revert (use `--annotate` for reproducible demo setups).
- Inspector values are read from the in-memory buffer at the cursor (so they reflect pending edits after commit). Endianness helpers use only the bytes that remain in the file; shorter files show `--` for wider fields. `f32` is formatted with `%.6g`; non-finite values appear as `nan`/`inf` as printed by the C library.
- The Inspector shows file size and modified time from the load; it does not refresh metadata after saving until a reload/revert.

## Limits

- File size limit: **32 MB** (`HP_MAX_FILE`); regular files only. Address offsets are displayed as 8 hex digits (sufficient for the 32 MB limit). Files are loaded completely into memory; no streaming or huge-file mode.
- Byte patches only; **no insert/delete/resize**, no overwrite-vs-insert distinction, no multi-byte selection, copy/paste, fill, search-and-replace, or character-set/encoding editing.
- Edit history is capped at **4096** entries; oldest entries are dropped silently. Undo/redo does not track a "saved" pointer: after saving, one undo still marks the file dirty.
- Annotations are in-memory only (no persistence, not written into the file, cleared on open/revert), one per offset, no editing UI beyond the prompt. CLI `--annotate` is limited to 32 entries and requires the offset to be inside the file.
- Search is a literal byte-pattern search (hex or quoted text), case-sensitive; no regex, wildcards, or case-insensitive option. `F3`/Next re-searches from after the preceding match, so with a single match it wraps back to the same occurrence.
- No file watcher/auto-reload, file tabs, multiple documents, print/export, or drag selection; resizing/moving the window does not preserve cursor in the middle of a partially visible row beyond normal scrolling.
- Path handling supports `~`; no hex offset history, no goto-line-relative syntax, no bookmark persistence.
- High-DPI scaling and partial redraws remain shared `prettyui` roadmap items; each frame is drawn in full.

## Architecture

| File | Role |
| :--- | :--- |
| `src/app.h` | State structs (`HpEdit` byte-patch undo records, `HpAnnot` annotations), layout rects, limits and public helper declarations. |
| `src/draw.c` | Layout (`hp_layout`), theme-aware toolbar/topbar hints, hex+ASCII panel with row virtualisation, cursor/search/annotation visuals, scrollbar, Inspector sections (file, cursor, endianness views, annotation list) and centred empty/welcome states. |
| `src/app.c` | Path/file loading (`pc_read_file`/`pc_file_mtime`), offset and pattern parsers, edit stack with undo/redo, save/revert, search/next, annotation helpers, prompts and confirmations, mouse/keyboard/wheel input, CLI parsing and `main`. |
| `../shared/prettyui/src/` | Shared `font`, `gfx`, raw `x11`, `theme`, `pui` app shell and modal widgets (`font,gfx,x11,pui,pui_modal` compiled). |
| `../shared/prettycore/src/pc.c` | Shared `PcBuf`, path helpers, file reads/atomic writes/formatting. |

The native Windows build compiles 8 sources in one AndoC invocation (`draw.c app.c` plus shared `font.c gfx.c x11.c pui.c pui_modal.c pc.c`). The optional Linux flow compiles each unit and links `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` with `-nostdlib`.

### Drawing notes

- Row geometry uses `FONT_MONO` 11 for bytes/ASCII and `FONT_MONO` 10 for offsets, measured once per layout so column positions follow the actual loaded mono font metrics. Sixteen byte columns at `width("00 ")` fit the hex panel at the 940 px minimum window (the Inspector narrows from 310 to 250 px below 1100 px content width).
- Rows are virtualised: only `rows_visible = floor((panel height − 62) / 18)` rows are drawn, starting at `scroll`; the scrollbar thumb reflects `scroll / (rows − rows_visible)`. Search and cursor highlights are rounded rectangles drawn before the hex/ASCII glyphs; annotation markers are 3 px accent bars in the left gutter.
- The status bar shows the mode (+ `*`), byte count (or `empty file`) and cursor offset; the chip/title show the basename (+ `*`). The header pill mirrors the mode/dirty state inside the hex panel.

## Testing performed

- **Helper unit suite (gcc, Linux, and ASan/UBSan):**
  - offset parser accepts `0x40`, decimal `64`, `0X2A` with spaces, `08`, `0`, `0x0`; rejects `0x`, empty/spaces, negatives, `4g`, `0x12z`, and overflow;
  - pattern parser accepts spaced/compact/0x/separator hex (`41 42 43`, `414243`, `0x41,0x42:0x43`, `89_50 4e 47`), quoted text including spaces and surrounding whitespace, exact-cap 256-byte pattern; rejects empty quotes/input, unterminated quotes, trailing junk, odd nibbles, non-hex, bare/trailing `0x`, and 257-byte patterns;
  - annotation helper trims notes, inserts in offset order, updates in place, removes via blank/empty text, ignores removal of missing offsets; annotations clear correctly;
  - byte-edit stack: applies changes, ignores same-value and out-of-range edits, truncates redo tail on a new edit after undo, and caps at 4096 entries after 4116 edits;
  - file loading: binary content round trip with embedded NULs, transient state reset, reload clears annotations, missing file and directory failures, zero-byte file load. Printed `HEXPRETTY HELPER TESTS PASS`.
- **Synthetic WSLg GUI sessions (raw-X11 input, shared `PRETTY_TEST_SYNTHETIC_ONLY=1` hook):**
  - **Read-only + edit/save:** typing hex in read-only mode left the file untouched; `Ctrl+E`, `Ctrl+G` to `0x10`, typed `a5 5a` (disk still original), undid twice, redid once, `Ctrl+S` — only byte `0x10` changed to `A5`; decimal goto `32` + `0f` + save changed `0x20`; `Esc` returned to read-only and more typing was ignored; clean quit exited 0;
  - **Dirty guards:** edit byte 0 without saving; `Ctrl+R` and `Ctrl+Q` each opened confirm, `Esc` cancelled both and kept the app/cached edit alive; `Ctrl+Q` + Return exited 0 and the file on disk was still original;
  - **Revert from disk:** externally changed byte `0x10` to `99`, pressed `Ctrl+R`, then patched `0x20` to `DD` and saved — disk ended with `0x10 == 99` (reload preserved the external change) and `0x20 == DD`;
  - **Search + Next:** fixture with `ABC` at `0x10` and `0x30`; `Ctrl+F` typed `41 42 43`, `F3` found the second match, edit mode typed `58 59` and saved — bytes `0x30/0x31` became `X`/`Y`, the earlier `0x10` occurrence was untouched;
  - **Annotations:** `Ctrl+B` prompted for `hello world`, accepted; a second prompt on the same offset was cleared (Backspace ×11) and replaced with `note two`; file remained unchanged and clean quit did not prompt;
  - **Mouse:** clicked the offset gutter for row `0xA0` (x=65, y=365 at 1280×840), toggled edit, typed `42`, saved — only byte `0xA0` changed to `0x42`.
- **Native Windows build/app:** `build.ps1` built `hexpretty.exe` (8 sources, 1.06 MB); `--version` prints `hexpretty 1.0`; rendered and inspected light (annotated), dark and empty-file screenshots with Windows system fonts; `run.ps1` launched a real native window titled `hexpretty — sample.bin` and closed cleanly; missing-file and folder arguments print explicit errors and exit 1.
- **ASan/UBSan:** helper suite, the synthetic edit/undo/redo/goto/save GUI session, and offscreen renders (light annotated, dark, empty, minimum size) ran under `-fsanitize=address,undefined` with leak detection disabled (the environment blocks ptrace) with no sanitizer diagnostics.
- **Strict compile:** `gcc -std=c11 -O2 -Wall -Wextra` builds app and shared units without warnings.
- **Optional Linux ELF:** `build.ps1 -Target linux` built `hexpretty` via AndoC and the sysroot; its `--version` and renders work.

## Known limitations

- Hex edits are byte replacements only; no insert/delete, resize, multi-byte selection, clipboard copy/paste, or undo-to-saved marker. See *Limits* above for the full list (32 MB cap, 4096 undo entries, in-memory annotations, literal search).
- Not a disk/raw-device editor: only regular files (`pc_is_file`); no sector view, no write-through mode, no backup copies beyond the atomic temp-and-rename write.
- `--annotate` is intended for demos/tests and requires offsets inside the file; annotations are never written to disk.
- No file picker options beyond the shared `pui` picker; no project integration or “open in editpretty/filepretty/diffpretty” actions yet (cross-app roadmap work).
- High-DPI scaling and partial redraws are not yet implemented in shared `prettyui`.

## Building

### Requirements

- Windows 10/11 x86_64 for the native build (no WSL, X server or sysroot needed). For the optional Linux ELF: x86_64 Linux/WSLg.
- AndoC: the vendored Windows build at [`../vendor/andoc/`](../vendor/andoc/README.md), legacy local placements, or a native `andoc` on `PATH` for `build.sh` / `-Target linux`. Override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `HEXPRETTY_ANDOC`.
- A Linux sysroot only for `-Target linux` / `build.sh` (`.sysroot/` in this folder, `../.sysroot/`, `-Sysroot`, or `PRETTY_SYSROOT` / `ANDOC_SYSROOT` / `HEXPRETTY_SYSROOT`).
- Fonts as described under *Runtime requirements*. No additional libraries are needed.

### Build scripts

```powershell
.\build.ps1                 # native Windows: one AndoC invocation -> .\hexpretty.exe
.\build.ps1 -Clean          # remove build/ and the old .exe first
.\build.ps1 -Console        # console subsystem (for debugging)
.\build.ps1 -Target linux   # optional Linux ELF -> .\hexpretty
.\build.ps1 -Andoc C:\tools\andoc\andoc.exe -Sysroot C:\tools\andoc-sysroot
```

`build.ps1` defaults to `--target=x86_64-windows-posix` with `-O2 -std=c11 -mwindows -I src -I ../shared/prettyui/src -I ../shared/prettyui/third_party -I ../shared/prettycore/src ... -lm`, linking BP and BX into one self-contained PE. The `-Target linux` flow compiles app and shared units separately with `--sysroot`, then links with `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` and `-nostdlib`.

`build.sh` defaults to the Linux ELF using a native `andoc` when present, otherwise it delegates to `build.ps1` via PowerShell interop; `./build.sh windows` cross-compiles `hexpretty.exe`. `run.ps1` launches the native `.exe`; `-Wsl` launches the Linux ELF in WSLg. `run.sh` is the WSL/Linux launcher and defaults to `examples/sample.bin` when given no arguments. `run.ps1` accepts `-File`, `-Goto`, `-Annotate`, `-Theme`, `-Render`, `-Width`, `-Height`.

## Project layout

```text
hexpretty/
├── build.ps1 / build.sh         compile with AndoC (native Windows default; Linux optional)
├── run.ps1 / run.sh             launch helpers (native Windows default; -Wsl for Linux ELF)
├── src/
│   ├── app.c                    actions, file load/save, edit stack, parsers, search, prompts, CLI
│   ├── draw.c                   layout and drawing (hex panel, Inspector, toolbar, messages)
│   └── app.h                    state structs, limits and declarations
├── examples/
│   ├── sample.bin               512-byte annotated sample with header bytes, ASCII text and a ramp
│   └── empty.bin                zero-byte example
├── docs/
│   ├── screenshot-hex.png       light theme, sample.bin with cursor and annotations
│   ├── screenshot-dark.png      dark theme with cursor on ASCII text
│   └── screenshot-empty.png     zero-byte empty state
├── LICENSE                      Apache License 2.0, plus the "Compiled with AndoC" credit
├── NOTICE                       attribution
└── README.md
```

Generated locally and ignored by git: `hexpretty`, `hexpretty.exe`, `build/`, `.sysroot/`.

## License & third-party

Copyright 2026 balrogbob. The source, documentation and bundled assets in this project are licensed under the **Apache License, Version 2.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).

- [`stb_truetype.h`](../shared/prettyui/third_party/stb_truetype.h), [`stb_image.h`](../shared/prettyui/third_party/stb_image.h) and [`stb_image_write.h`](../shared/prettyui/third_party/stb_image_write.h) are Sean Barrett / stb contributors' public-domain / MIT dual-licensed headers (see [`../shared/prettyui/third_party/LICENSE`](../shared/prettyui/third_party/LICENSE)). hexpretty itself does not decode images; the shared `prettyui` build links the stb headers.
- hexpretty's hex/ASCII view, byte-edit model, parsers, search, annotations, Inspector and UI are original Apache-2.0 code written for prettysuite; no hex-editor, diff, archive or GUI-toolkit library is linked.
- The example files in `examples/` were generated for this project (see `examples/sample.bin` layout in the README/tests) and are covered by the project's Apache-2.0 license.
- **AndoC** ([github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC)) is the compiler, assembler and linker used to build and run-compile projects. prettysuite vendors a pinned AndoC 0.1.0 Windows build with BP/BX at [`../vendor/andoc/`](../vendor/andoc/README.md); it is distributed under the AndoC License, version 1.1 (source-available; see `vendor/andoc/LICENSE`), not under hexpretty's Apache-2.0 license. hexpretty is **Compiled with AndoC**, as required by that license's credit condition.
- Fonts are loaded at runtime from the Windows system Fonts folder on native Windows, or Ubuntu/DejaVu system packages on Linux; no font files are redistributed.
