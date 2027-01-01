# filepretty

**A calm dual-pane file manager with previews, location history and chunked copy/move/delete jobs.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, and built on the shared `prettyui` shell and `prettycore` helpers.

![filepretty showing an image preview and two folder panes](docs/screenshot-files.png)

<p align="center"><em>Light theme: the active left pane shows <code>bounce.gif</code> with a checkerboard image preview, while the right pane lists a source folder.</em></p>

![filepretty showing a text preview](docs/screenshot-text.png)

<p align="center"><em>Text preview for <code>notes.txt</code>: metadata on the left, the first lines of the file in a monospaced pane on the right.</em></p>

![filepretty in the dark theme](docs/screenshot-dark.png)

## Highlights

- **Two independent panes.** Each pane has its own folder, listing, selection, marks, filter, scroll position, back/forward history and home/up navigation. `Tab` switches the active pane; the active pane has an accent border. Folders sort before files, names compare case-insensitively, hidden files are dimmed, and every entry shows a folder/file glyph, mark box, size and modification time.
- **A real file-operation engine, written from scratch.** Copy (`F5`), move (`F6`), and delete (`Delete`/topbar) are planned into a list of directory-create, file-copy, unlink and rmdir steps. The job runs in small steps from the 33 ms UI tick, so the window stays responsive and a progress panel shows the current path, file counts and a live progress bar. Copy work is chunked (256 KB per step, several steps per tick); folder trees copy recursively. Move is implemented as copy-then-delete so it works across filesystems and never deletes a source before the copy plan succeeds.
- **Safe overwrite handling.** Before copying/moving, destination collisions are inspected:
  - an existing destination file (source and destination both files) triggers an **Overwrite existing files?** confirmation; confirmed files are replaced;
  - an existing destination folder, or a file/folder mismatch, is refused with a clear message before anything is touched;
  - copying or moving a source onto itself is detected and skipped, so the same-folder operation cannot delete data.
- **Marks and bulk operations.** `Space` marks/unmarks the current item and advances; `Ctrl+A` marks all visible items; `Escape` clears marks or the filter. Copy, move and delete operate on all marked items when any are marked, otherwise on the selected item.
- **Preview panel.** Select a file and the bottom panel shows its name, size, modification time, permission bits, image dimensions (for images) and parent folder:
  - **Images:** PNG, JPEG, BMP, TGA, GIF (first frame), PSD, HDR and PNM/PPM/PGM/PBM are decoded with the shared vendored `stb_image.h` and shown fit inside the preview area over a checkerboard so transparency is visible. Previews over 8192 px per side or 8 megapixels are refused rather than decoded.
  - **Text:** up to the first 128 KB of any non-binary file, displayed as monospaced lines with tabs expanded and control characters replaced. Empty files are labelled.
  - **Binaries:** detected by NUL/control-byte scan and labelled as binary; errors (missing, unreadable, oversized image) are shown inline.
  - **Folders:** shown as a folder hint; enter or double-click to open them.
- **Location tools.**
  - `Ctrl+L` or `/` opens a path prompt (full paths, relative paths anchored at the current pane, and `~` for home).
  - Click **Up** or press `Backspace` for the parent folder; **Home** jumps to the home folder.
  - `Alt+Left` / `Alt+Right` walk each pane's back/forward history.
  - `Ctrl+H` or **Recent** opens an in-app recent-locations popup (up to 8 unique folders, most recent first; arrows/Enter/Esc or click).
  - `Ctrl+F` or **Filter** filters the active folder by a case-insensitive name substring; the pane header/status show the active filter and `Escape` or an empty filter clears it.
  - `Ctrl+R` refreshes the active folder, preserving selection and filter where possible.
- **Everyday file actions.**
  - `F7` / **New folder** and `Shift+F7` / **New file** prompt for a name in the active pane; invalid names (slashes, colons, controls, `.`/`..`) are rejected, and existing names are refused.
  - `F4` / **Rename** prompts for a new name; existing destinations are refused.
  - `F8` / **Chmod** opens an octal permissions prompt, then a confirmation dialog before applying the mode.
  - **Delete** and topbar **Delete** require a danger confirmation; folders are removed recursively bottom-up.
  - After each job the affected panes refresh and the status bar reports completion.
- **The suite's shell and themes.** Native Windows and Linux/WSL builds use the shared `pui` app shell, top/status bars and light/dark themes (`F2`, `Ctrl+T` or moon/sun); prompts and confirmations are the shared modals (the shell also supplies the suite's file picker).
- **Tiny stack.** Only `libc` and `libm` are linked. No GUI toolkit, no `libX11` (raw X11 protocol client), no archive or image-process library (stb headers are vendored under `../shared/prettyui/third_party/`).

## Quick start

This is the `filepretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\filepretty
.\build.ps1                       # native Windows build -> .\filepretty.exe
.\run.ps1                         # left: examples/, right: home folder
.\run.ps1 -Left examples -Right ..\paintpretty\examples
.\run.ps1 -Left examples -Right src -Select notes.txt
```

The optional Linux/WSL build:

```bash
cd prettysuite/filepretty
./build.sh
./run.sh --left examples --right ../paintpretty/examples --select notes.txt
```

Offscreen rendering needs no display and is useful for docs and visual checks:

```powershell
.\filepretty.exe --render out.png --theme dark --left examples --right src --select notes.txt
```

Use `.\filepretty` on Linux/WSL instead of `.\filepretty.exe`.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `filepretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX provides the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links `libc.so.6` and `libm.so.6` only; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `FILEPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`; `scripts/make-sysroot.sh` (from the suite) can create one.

## Using filepretty

### Keyboard

| Key | Action |
| :--- | :--- |
| `Tab` | Switch active pane |
| `↑` / `↓`, `PgUp` / `PgDn`, `Home` / `End` | Move the selection in the active pane |
| `Enter` | Open the selected folder (or double-click it) |
| `Backspace` | Go to the parent folder |
| `Space` | Mark/unmark the current item and move down |
| `Ctrl+A` | Mark all visible items |
| `Ctrl+F` | Filter the active folder by name substring |
| `Ctrl+L` or `/` | Go to folder prompt (paths; `~` is home) |
| `Ctrl+H` | Recent locations popup |
| `Alt+Left` / `Alt+Right` | Back / forward in the active pane's history |
| `Ctrl+R` | Refresh the active folder |
| `F5` / `F6` | Copy / move marked (or selected) items to the other pane |
| `F4` | Rename selected item |
| `F7` / `Shift+F7` | New folder / new empty file |
| `F8` | Permissions prompt (octal) with confirmation |
| `Delete` | Delete marked (or selected) items after confirmation |
| `Escape` | Clear the active filter, or else clear marks |
| `Ctrl+Q` / window close | Quit (blocked while a file job is running) |
| `F2` / `Ctrl+T` | Toggle light/dark theme |

### Mouse and toolbar

- Click a pane to make it active; click a row to select it. Double-click a folder to open it.
- Click **Up** / **Home** in either pane header; both work on the pane you click.
- Mouse wheel over a pane scrolls its list by three rows (a thin scrollbar shows the position when the list is longer than the pane).
- Card toolbar: **Copy**, **Move**, **Rename**, **Delete**, **Chmod**, **Path**, **Recent**, **Filter** apply to the active pane. Topbar buttons: **New folder**, **New file**, **Delete**.

### Prompts and confirmations

Prompts and confirmations are the shared `pui` modals: `Enter` submits/confirms, `Esc` cancels, `Backspace`/`Delete`/arrows edit prompt text, and `Ctrl+V` pastes. New-folder/new-file/rename names are single names (no path separators); create or navigate to a folder first. Chmod accepts 1–4 octal digits (for example `755`, `0644`, `600`), then asks you to confirm before applying. Permissions are POSIX mode bits; on native Windows, `chmod` is handled by the BP runtime and may have limited effect on the Windows filesystem.

### File operation details and limits

- Copy/move planning validates every source and destination before the job starts; a plan error opens a dialog and leaves both panes untouched. During execution, failures (permission denied, disk full, a removed source) are shown in an error dialog; partial destination files from the failed copy are removed, but a move that fails during its delete phase may leave some sources in place after their copies completed.
- A job cannot be cancelled interactively yet, and closing the window is blocked until it finishes. Jobs are not persisted across restarts.
- Symbolic links are listed (following them for folder-ness and preview) but copying or moving a symlink is refused to avoid cycles. Deleting a symlink removes the link.
- Directories are copied recursively with no merge: if the destination folder already exists, the operation is refused and the destination is left unchanged.
- Overwrite confirmation applies to regular-file destinations only; directories are never replaced recursively.
- Copy/move does not preserve timestamps, ownership or permission bits on destination files; directories are created with mode 0755.
- No default application launcher / "Open with…" integration yet. The shared cross-app "Open with…" and recent-files infrastructure is tracked in the root roadmap; filepretty currently previews files and navigates folders.
- Names are single-component names with `/`, `\`, `:` and control characters rejected. Paths are resolved to absolute paths with `realpath` where available.

## Architecture

| File | Role |
| :--- | :--- |
| `src/fileops.h`, `src/fileops.c` | Pure libc/POSIX engine: `fl_load` directory listing (folders first, case-insensitive, hidden flag, size/mtime/mode via `lstat`/`stat`), direct helpers (`fo_touch`, `fo_mkdir`, `fo_rename`, `fo_chmod`, existence checks), `fo_copy_check` conflict counting, recursive planning for copy/move/delete, and the chunked `FJob` stepper/progress API. |
| `src/preview.h`, `src/preview.c` | Preview loader: `stb_image`-backed image previews with dimension/pixel caps, safe first-128 KB text read, binary sniffing, folder/error states. Defines `STBI_NO_SIMD` and `STBI_NO_THREAD_LOCALS` for AndoC. |
| `src/fileapp.h`, `src/draw.c` | App state and layout/drawing: two pane cards with address bars, column headers, rows, marks, glyphs, scrollbars and hover states; bottom preview panel with image/text/binary/folder modes; popup scrims/cards; progress overlay; theme-aware button widgets. |
| `src/app.c` | Actions and input: loading/navigation/filter/history/recent; marks and selection; prompt/confirm callbacks; path and name validation; job planning/start; tick step loop and refresh; toolbar/topbar/keys/mouse/wheel; CLI parsing and `--render`. |
| `../shared/prettyui/src/` | Shared `font`, `gfx`, raw `x11`, `theme`, `pui` app shell and modal widgets (`font,gfx,x11,pui,pui_modal` are compiled). |
| `../shared/prettycore/src/pc.c` | Shared `PcBuf`, path/file helpers, atomic writes, parsing and formatting. |

The native Windows build compiles 10 sources in one AndoC invocation: `app.c draw.c fileops.c preview.c` plus shared `font.c gfx.c x11.c pui.c pui_modal.c pc.c`. The optional Linux flow compiles each unit and links `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` with `-nostdlib`.

### UI notes

- The layout is computed from the `pui` content rectangle; panes and preview scale with window size (default 1280×840, minimum 940×620). Pane rows have a fixed 26 px height; the list clips cleanly when scrolling.
- Text preview uses `FONT_MONO`, image preview uses nearest-neighbour sampling with alpha composited over a themed checkerboard, and long paths are tail-truncated with an ellipsis so the deepest folder stays visible in headers and popups.
- The recent-locations popup is an in-app overlay drawn over the content area (since `pui` owns the top/status bars and modals); it routes mouse and keyboard input while open and closes on `Esc` or a click outside.
- While a `FJob` is active, content clicks/keys are ignored and the progress card shows percent, current path, file/byte counts (or item counts for deletes) and a themed progress bar. The job advances from `on_tick` at 33 ms; up to 16 × 256 KB copy steps are processed per tick.

## Testing performed

- **File-operation engine (gcc, Linux):** directory listing with folders-first sorting, hidden flag, sizes/modes, missing/file-target errors; mkdir/touch/rename/chmod helpers; recursive copy plan executed with a 3-byte step budget (many steps), verifying nested files, empty directories, hidden files and zero-byte files; copy/move/delete/overwrite cases; overwrite-without-flag refusal; same-path detection producing an empty plan; destination-directory collision counts and refusal; missing-source and missing-destination errors; move plan removing sources only after copies. All checks pass.
- **Preview loader (gcc):** text, NUL-containing binary, large text truncated at exactly 128 KB, PNG image dimensions/data, folder state, corrupt `.png` falling back to binary, and missing-file error state. All checks pass.
- **Live WSLg session A — file actions (synthetic raw-X11 input, shared `PRETTY_TEST_SYNTHETIC_ONLY=1` hook):** started with left folder containing `sub/inner.txt`, files `alpha.txt`, `beta.txt`, `gamma.txt`, `pic.png` and an empty right folder. F5 copied the `sub` tree; Down + F6 moved `alpha.txt` across (source removed); F7 created `newdir`; F4 renamed it to `renameddir`; Shift+F7 created `fresh.txt`; F8 + prompt + confirmation changed its mode to 0600; Delete + confirmation removed it; Ctrl+F filter `bet` selected only `beta.txt` and Delete removed it; Escape cleared the filter; Shift+F7 created an empty `alpha.txt`, then F5 triggered the overwrite confirmation for the existing right `alpha.txt` and replaced its content with the empty file. Every check passed by reading the filesystem and file modes.
- **Live WSLg session B — navigation/preview/history/recent/path/filter/double-click:** Enter opened `sub` and F7 created a folder inside; Backspace returned; `Alt+Left` went back into `sub` and another F7 created `histmark`; `Alt+Right` returned; Ctrl+H recent popup (Down, Down, Enter) navigated the active pane to the right folder and F7 created `recentdir` there; Ctrl+L path prompt replaced the path with the left folder and F7 created `pathmark`; Ctrl+F filtered to `notes.txt`, F4 renamed it to `notes2.txt`; double-clicking row 1 (`sub`) opened it and F7 created `dblmark`. All checks passed.
- **Native Windows file operations/preview harness (console `.exe` built with AndoC):** mkdir/touch/listing/sort/copy-tree with nested files/move/rename, chmod (call path checked), native text and PNG previews, and recursive delete job all passed on `F:` paths through BP.
- **Native Windows app:** `build.ps1` built `filepretty.exe` (1.25 MB, 10 sources); `--render` produced screenshots for image and text previews in light/dark themes; `run.ps1` launched a real native window with title `filepretty — F:/mdpretty/filepretty/examples` and closed cleanly; `--version` prints `filepretty 1.0`.
- **ASan/UBSan:** file-operation tests, preview tests and offscreen renders (image and text previews) ran under `-fsanitize=address,undefined` with leak detection disabled (the environment blocks ptrace) and reported no sanitizer diagnostics.
- **Strict compile:** `gcc -std=c11 -O2 -Wall -Wextra` builds all app and shared units cleanly.
- **Optional Linux ELF:** `build.ps1 -Target linux` built `filepretty` (595 KB) via AndoC and the sysroot; the ELF printed its version and rendered a PNG through the same render path.

## Known limitations

- No file watcher or automatic refresh: press `Ctrl+R` after files change outside filepretty.
- No tabs, bookmarks, drag-and-drop, multi-window or persistent settings/recent lists yet. History is in-memory per pane and recent locations are in-memory per process.
- No copy/move cancel, pause, resume or conflict-per-file prompts. Symlinks are not copyable. Recursive directory merge is not implemented.
- Preview limits: images up to 8192 px per side and 8 megapixels; text only the first 128 KB; animated GIFs preview only their first frame; no PDF/office/archive content preview. Preview uses stb image support (PNG/JPEG/BMP/TGA/GIF/PSD/HDR/PNM); SVG and other formats fall back to text/binary.
- No "Open with…" launcher yet (shared cross-app infrastructure remains in the roadmap).
- No inline command palette or rename-in-place; file names are edited through prompts.
- High-DPI scaling and partial redraws remain shared `prettyui` roadmap items; the window uses full-frame presentation.
- Native Windows permission handling is subject to BP's POSIX emulation; POSIX mode bits are clearly meaningful on Linux/WSL.

## Building

### Requirements

- Windows 10/11 x86_64 for the native build (no WSL, X server or sysroot needed). For the optional Linux ELF: x86_64 Linux/WSLg.
- AndoC: the vendored Windows build at [`../vendor/andoc/`](../vendor/andoc/README.md), legacy local placements, or a native `andoc` on `PATH` for `build.sh` / `-Target linux`. Override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `FILEPRETTY_ANDOC`.
- A Linux sysroot only for `-Target linux` / `build.sh` (`.sysroot/` in this folder, `../.sysroot/`, `-Sysroot`, or `PRETTY_SYSROOT` / `ANDOC_SYSROOT` / `FILEPRETTY_SYSROOT`).
- Fonts as described under *Runtime requirements*. `stb_image.h` is already sourced from `../shared/prettyui/third_party/`; no extra download is needed.

### Build scripts

```powershell
.\build.ps1                 # native Windows: one AndoC invocation -> .\filepretty.exe
.\build.ps1 -Clean          # remove build/ and the old .exe first
.\build.ps1 -Console        # console subsystem (for debugging)
.\build.ps1 -Target linux   # optional Linux ELF -> .\filepretty
.\build.ps1 -Andoc C:\tools\andoc\andoc.exe -Sysroot C:\tools\andoc-sysroot
```

`build.ps1` defaults to `--target=x86_64-windows-posix` with `-O2 -std=c11 -mwindows -I src -I ../shared/prettyui/src -I ../shared/prettyui/third_party -I ../shared/prettycore/src ... -lm`, linking BP and BX into one self-contained PE. The `-Target linux` flow compiles app and shared units separately with `--sysroot`, then links with `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` and `-nostdlib`.

`build.sh` defaults to the Linux ELF using a native `andoc` when present, otherwise it delegates to `build.ps1` via PowerShell interop; `./build.sh windows` cross-compiles `filepretty.exe`. `run.ps1` launches the native `.exe`; `-Wsl` launches the Linux ELF in WSLg. `run.sh` is the WSL/Linux launcher. `run.ps1` accepts `-Left`, `-Right`, `-Select`, `-Theme`, `-Width`, `-Height` and `-Render`.

## Project layout

```text
filepretty/
├── build.ps1 / build.sh         compile with AndoC (native Windows default; Linux optional)
├── run.ps1 / run.sh             launch helpers (native Windows default; -Wsl for Linux ELF)
├── src/
│   ├── app.c                    actions, prompts/confirmations, input, CLI and main
│   ├── draw.c                   layout and drawing (panes, preview, popups, progress)
│   ├── fileops.c / fileops.h    directory listing, direct helpers, job planner/stepper
│   ├── preview.c / preview.h    stb_image/text/binary preview loader
│   └── fileapp.h                shared internal app state
├── examples/
│   ├── notes.txt                multi-line text preview sample
│   ├── todo.txt                 second sample text file
│   ├── sunset.png               rounded transparent illustration (from paintpretty examples)
│   └── bounce.gif               transparent animated GIF (from paintpretty examples)
├── docs/
│   ├── screenshot-files.png     light theme, image preview
│   ├── screenshot-text.png      light theme, text preview
│   └── screenshot-dark.png      dark theme, text preview
├── LICENSE                      Apache License 2.0, plus the "Compiled with AndoC" credit
├── NOTICE                       attribution
└── README.md
```

Generated locally and ignored by git: `filepretty`, `filepretty.exe`, `build/`, `.sysroot/`.

## License & third-party

Copyright 2026 balrogbob. The source, documentation and bundled assets in this project are licensed under the **Apache License, Version 2.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).

- [`stb_image.h`](../shared/prettyui/third_party/stb_image.h) (and the other stb headers used by shared `prettyui`) are Sean Barrett / stb contributors' public-domain / MIT dual-licensed headers (see [`../shared/prettyui/third_party/LICENSE`](../shared/prettyui/third_party/LICENSE)).
- `fileops.c`/`fileops.h` and `preview.c`/`preview.h` are original Apache-2.0 code written for prettysuite; no archive, GUI toolkit or image-processing library is linked.
- `examples/sunset.png` and `examples/bounce.gif` are copied from `paintpretty/examples/` and remain under the project's Apache-2.0 license; `notes.txt` and `todo.txt` were written for this project.
- **AndoC** ([github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC)) is the compiler, assembler and linker used to build and run-compile projects. prettysuite vendors a pinned AndoC 0.1.0 Windows build with BP/BX at [`../vendor/andoc/`](../vendor/andoc/README.md); it is distributed under the AndoC License, version 1.1 (source-available; see `vendor/andoc/LICENSE`), not under filepretty's Apache-2.0 license. filepretty is **Compiled with AndoC**, as required by that license's credit condition.
- Fonts are loaded at runtime from the Windows system Fonts folder on native Windows, or Ubuntu/DejaVu system packages on Linux; no font files are redistributed.
