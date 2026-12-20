# editpretty

**A calm little code editor with syntax highlighting, a Markdown preview and a built-in AndoC compile button.** It is part of [prettysuite](../README.md), began as a copy of [mdpretty](../mdpretty/README.md) and grew an editor around it — still pure C11, still no toolkit, still drawing every pixel itself.

![editpretty editing examples/hello.c and compiling it with AndoC](docs/screenshot-editor.png)

<p align="center"><em>Light theme: type, press <code>F9</code>, and read AndoC's answer under your code.</em></p>

![editpretty in the dark theme](docs/screenshot-dark.png)

## Highlights

- **Edit code, not just look at it.** A real text buffer with selection (keyboard and mouse drag), undo/redo, auto-indent, brace-aware newlines, automatic dedent when typing `}`, Tab / Shift+Tab block indent, smart Home, word movement, internal horizontal scrolling for long lines and an eased caret.
- **Copy and paste that reaches Windows.** `Ctrl+C`, `Ctrl+X` and `Ctrl+V` go through the X11 `CLIPBOARD` selection, which WSLg bridges to the Windows clipboard — so code moves both ways between editpretty and Notepad, VS Code, a browser, or whatever else is on the host. UTF-8 text (including non-ASCII such as `café → 世界 ✓`) round-trips, Windows CRLF line endings are normalised to LF on paste, and editpretty keeps an internal clipboard as a fallback.
- **Syntax highlighting** for C, C++, Python, JavaScript, TypeScript, Rust, Go, Java, C#, shell, JSON, HTML, CSS, Markdown, YAML and SQL. Multi-line comments, Python triple-quoted strings, JS template literals, HTML comments and fenced Markdown code blocks keep their state across lines.
- **Compile the open C file with AndoC (`F9`).** editpretty saves the buffer, runs AndoC, links against the Linux CRT / `libc` / `libm`, and shows the commands, compiler output, status pill and elapsed time in a console drawer. Errors get red markers in the gutter, a tinted line, and the cursor jumps to the first one.
- **Markdown preview (`F6`).** Opening a `.md` file starts in the rendered preview (the mdpretty layout engine is still here); press `F6` or **Edit** to edit its source with Markdown highlighting, and `F6` again to see the result. Theme, zoom, picker and save all work in both views.
- **Files that feel handled.** Built-in file picker (`Ctrl+O`) with folders, relative navigation and binary files filtered out; Save and Save as (`Ctrl+S`, `Ctrl+Shift+S`); New file (`Ctrl+N`); a Save As prompt for untitled buffers; a Save / Discard / Cancel dialog before anything would throw away unsaved work — including window close, quit, opening another file and creating a new one.
- **Two carefully drawn themes**, light paper and deep slate, toggled live with `F2`, `Ctrl+T` or the moon/sun button. Plus editor font sizing `11–24 px`, preview zoom, a live `Ln / Col` readout, dirty-file dot in the title bar, word-level status messages in the footer, and an AndoC readiness indicator.
- **Same tiny stack as mdpretty.** Only `libc` and `libm` are linked. The bundled public-domain/MIT `stb` headers handle TrueType glyphs, image decoding and PNG writing; the X11 wire protocol is spoken directly, with no `libX11`.

| Build failure with gutter markers | Markdown preview |
| :---: | :---: |
| ![A failed build in the output panel](docs/screenshot-errors.png) | ![Markdown preview of docs/tour.md](docs/screenshot-preview.png) |

![File picker overlay](docs/screenshot-picker.png)

## Quick start

The project lives in the `editpretty/` folder of the prettysuite repository (next to `../mdpretty/` and the shared `../vendor/andoc/`).

```powershell
cd prettysuite\editpretty
./build.ps1                       # AndoC compile + link -> ./editpretty
./run.ps1                         # opens examples/hello.c
./run.ps1 -File examples/hello.c -Compile
./run.ps1 -File C:\work\thing.c -Theme dark
```

On startup, with `hello.c` open, press **F9** to compile it and run `./examples/hello` from WSL:

```bash
wsl -d Ubuntu -- bash -lc 'cd /mnt/f/prettysuite/editpretty && ./examples/hello'
```

Or work directly inside WSL:

```bash
cd prettysuite/editpretty
./build.sh                        # native andoc if present, else build.ps1 via PowerShell
./editpretty examples/hello.c
./run.sh examples/hello.c
```

Offscreen rendering needs no display — useful for screenshots and docs:

```bash
./editpretty --render out.png --compile examples/hello.c
./editpretty --render preview.png docs/tour.md
./editpretty --render picker.png --picker examples examples/hello.c
```

### Getting AndoC and the sysroot

`editpretty` calls the same AndoC compiler as mdpretty. prettysuite **vendors** a pinned AndoC 0.1.0 Windows build under [`../vendor/andoc/`](../vendor/andoc/PIN) (upstream commit [`226742547c4f192949806aaef70dd83902b9ae8f`](https://github.com/balrogbob/AndoC/commit/226742547c4f192949806aaef70dd83902b9ae8f); checksums in `SHA256SUMS`), so no separate download is needed.

- `build.ps1` searches, in order: `EDITPRETTY_ANDOC` / `ANDOC` env vars, `-Andoc <path>`, `..\vendor\andoc\andoc.exe` (and `..\..\vendor\andoc\andoc.exe`), legacy `andoc-windows-x86_64\andoc.exe` / `andoc.exe` placements in the project and parent folder, then `PATH`.
- For the Linux sysroot it checks `EDITPRETTY_SYSROOT` / `ANDOC_SYSROOT`, `-Sysroot <dir>`, `.sysroot\` in the project, then the shared `..\.sysroot\` at the prettysuite root. If none exists it runs [`scripts/make-sysroot.sh`](scripts/make-sysroot.sh) inside the `Ubuntu` WSL distro (`-Distro` changes it) to collect that distro's headers, CRT objects and glibc/libm.
- A standalone copy of this folder still works: drop a Windows AndoC build into `andoc-windows-x86_64\` next to `build.ps1` (keep `andoc.exe`, `include\` and `lib\` together), or pass `-Andoc` / `EDITPRETTY_ANDOC` pointing to one. Get AndoC from [github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC).

### Runtime requirements

- Windows 10/11 with WSLg and an x86_64 Ubuntu (or similar) distro. editpretty is a 64-bit Linux ELF; its window appears through WSLg.
- AndoC at runtime for compiling: either a **native `andoc` on `PATH`** (shown in the status bar as ready, no sysroot needed), or the **Windows `andoc.exe`** plus a Linux sysroot. At startup editpretty looks at `EDITPRETTY_ANDOC`, the vendored `../vendor/andoc/andoc.exe` relative to the executable (and from the current directory), legacy `andoc-windows-x86_64/andoc.exe` / `andoc.exe` placements, `PATH`, `EDITPRETTY_SYSROOT`, and `.sysroot/` next to the executable, its parent, or the shared prettysuite root. In this repository it finds `../vendor/andoc/andoc.exe` and `../.sysroot` automatically.
- Fonts under `/usr/share/fonts/truetype/`: Ubuntu Sans/Italic/Mono and DejaVu Serif/Sans/Mono fallback. If Ubuntu is missing, DejaVu is used.

## Using editpretty

### Editing

| Input | Action |
| :--- | :--- |
| Printable keys, `Enter`, `Tab`, `Backspace`, `Delete` | Type, newline (auto-indent; expands `{` … `}` pairs when you close them), insert spaces to the next 4-column stop, delete. Typing `}` on a spaces-only line dedents it one level. |
| `Shift+Tab` | Dedent selected lines (or the current line) |
| Arrows, `Home`, `End`, `PageUp`, `PageDown` | Move the caret; `Home` toggles between the first non-space and column 0 |
| `Ctrl+←` / `Ctrl+→`, `Ctrl+Home` / `Ctrl+End` | Word-wise / document-wise movement |
| `Shift` + movement, mouse click, mouse drag | Extend the selection; click-drag in the gutter or text to select |
| `Ctrl+A` | Select all |
| `Ctrl+C`, `Ctrl+X`, `Ctrl+V` | Copy, cut and paste through the **system clipboard** (X11 `CLIPBOARD`, bridged to the Windows host by WSLg). If the system clipboard has no text, paste falls back to editpretty's internal clipboard. See *Clipboard* below. |
| `Ctrl+Z`, `Ctrl+Shift+Z` / `Ctrl+Y` | Undo / redo (consecutive typing is grouped into one undo step) |
| Mouse wheel, `Shift`+wheel | Scroll vertically, or sideways for long lines; wheel over the output drawer scrolls the build log |

### Files

| Shortcut / control | Action |
| :--- | :--- |
| `Ctrl+O`, **Open** button, file chip | Open the file picker at the current buffer's folder. `↑`/`↓`/`PgUp`/`PgDn`/`Home`/`End` move, `Enter` or click opens, `Backspace` or `←` goes up a folder, `Esc`/close button/click outside cancels. Binary files and very large files are hidden; all folders and text files are shown. |
| `Ctrl+S`, **Save** button | Save to the current path, or open the Save As prompt if the buffer is untitled |
| `Ctrl+Shift+S` | Save As prompt (pre-filled with the current path, or `<folder>/untitled.c`) |
| `Ctrl+N` | New untitled C buffer |
| `Ctrl+Q`, window close | Quit; if the buffer is dirty a dialog offers **Save**, **Discard** or **Cancel** (`Enter`/`S`, `D`, `Esc`, or click). The same dialog guards opening a file into a dirty buffer and creating a new file. |
| Save As prompt | Type a full path or a name relative to the folder editpretty was started in. `Enter` saves, `Ctrl+U` clears, arrows/`Home`/`End`/`Backspace`/`Delete` edit, clicks in the field place the caret, `Esc` cancels. Existing files are overwritten; errors appear inside the prompt. |

Opening a `.md` / `.markdown` file shows its **preview** first. Press **F6** or the **Edit** button to work on its source; press F6 again to preview. The button only appears for Markdown files and while in preview. Saving a buffer under a new extension updates its language and button set.

### Clipboard

Copy, cut and paste are wired to the real system clipboard:

- **editpretty → Windows:** `Ctrl+C` / `Ctrl+X` put the selected UTF-8 text on the X11 `CLIPBOARD` selection. WSLg's clipboard manager picks it up and makes it the Windows clipboard, so `Ctrl+V` works in any Windows application.
- **Windows → editpretty:** copy text in any Windows program, focus editpretty and press `Ctrl+V`. editpretty asks the selection owner (in the order `UTF8_STRING`, `text/plain;charset=utf-8`, `STRING`, `TEXT`, `text/plain`), reads the data and inserts it at the caret. `\r\n` and lone `\r` become `\n`, and stray NUL bytes are dropped.
- **editpretty ↔ editpretty:** works the same way, including across files opened in the same window; the internal clipboard from the last copy/cut is kept as a fallback when no system clipboard text is available.
- **Unicode:** UTF-8 text survives both directions (verified with `café → 世界 ✓` and `héllo → 世界 ✓`).
- **Status feedback:** the footer says `Copied to the clipboard`, `Cut to the clipboard` or `Pasted from the clipboard`.

Verified end-to-end against the Windows host via PowerShell's `Set-Clipboard` / `Get-Clipboard` (the WSLg clipboard bridge uses a selection manager, so the X11 owner after a copy is that manager even though editpretty served the data).

Limits: like most raw-X11 clients, editpretty transfers clipboard data through window properties without the `INCR` protocol. Copying text larger than the server's single-request property limit (about 256 KB on WSLg) is refused for the system clipboard and only kept internally; pasting non-text or very large `INCR`-based clipboard contents falls back to the internal clipboard. Only the `CLIPBOARD` selection is supported (`PRIMARY` / middle-click paste is not).

### Compiling with AndoC

Press **F9**, `Ctrl+B`, or click **Compile** while the editor is showing a `.c` file:

1. If the buffer is dirty it is saved first (untitled buffers get the Save As prompt first; after saving, the build continues automatically).
2. AndoC compiles the file to `<name>.editpretty.o`, then links it with `crt1.o`, `crti.o`, `libc.so.6`, `libm.so.6`, `crtn.o` and `-nostdlib` — the same recipe the build scripts use — into an executable next to the source with `.c` removed: `hello.c → hello`.
3. The **Build output** drawer opens under the editor with:
   - a status pill — green `SUCCESS`, red `FAILED`, amber `INFO` — and the elapsed time;
   - a one-line summary (`Build succeeded · hello.c → hello · 168 ms`) and the two command steps with the compiler's raw stdout/stderr (`error:` lines red, `warning:` amber, linker errors red, context carets tinted red);
   - on success, a `Run it: ./hello` hint; on failure, a note that the cursor jumped to the first error line.
4. Error lines named as `<file>:<line>:<col>: error:` for the open file are recorded in the editor: a red dot and red line number in the gutter, a faint red line background, and the caret moves there. Fix the error and press F9 again.

**F8** toggles the build output drawer; the **×** in its header closes it; `Esc` closes it too. `F8` or the footer's `F8 Output` hint brings back the last output. Wheel over the drawer scrolls long logs.

If the file is not a C source, F9 opens the drawer with an amber `INFO` explanation instead of running AndoC. If AndoC cannot be found, or its Windows build is used for a file outside `/mnt/<drive>/` (which is all the Windows process can reach), the drawer explains exactly what is missing — no crash, no silent failure.

**Per-file language** is chosen from the extension: `.c` (compilable), `.h/.cpp/.cc/.cxx/.hpp/.hh/.hxx/.objc/.mm`, `.py`, `.js/.jsx/.mjs/.cjs`, `.ts/.tsx`, `.rs`, `.go`, `.java`, `.cs`, `.sh/.bash/.zsh/.ksh`, `.json/.jsonc`, `.html/.htm/.xml/.svg/.xhtml/.vue`, `.css/.scss/.less`, `.md/.markdown/.mdown/.mkd/.mdx`, `.yaml/.yml/.toml/.ini`, `.sql`. Anything else opens as plain text in the editor (Shift-free syntax highlighting off) with no compile support.

## Editor details

### Architecture

editpretty reuses mdpretty's complete rendering stack for the preview and builds the editor beside it. `src/` contains:

| File | Role |
| :--- | :--- |
| `md.h`, `md.c`, `layout.h`, `layout.c`, `theme.h` | Copied from mdpretty: Markdown parser, layout/display-list builder, palettes. Used by the Markdown preview. |
| `font.h`, `font.c`, `gfx.h`, `gfx.c`, `x11.h`, `x11.c` | Copied from mdpretty: `stb_truetype` wrapper with synthetic bold, RGBA canvas primitives, raw X11 protocol client. editpretty's `x11.c` additionally implements the `CLIPBOARD` selection (ownership, `TARGETS`, `UTF8_STRING`, `text/plain;charset=utf-8`, `STRING`, `TEXT`, `text/plain`, `TIMESTAMP`, serving `SelectionRequest` events, and synchronous `ConvertSelection`/`GetProperty` reads), plus a test hook that ignores non-synthetic input when `EDITPRETTY_TEST_SYNTHETIC_ONLY=1`. |
| `highlight.h`, `highlight.c` | **New.** Line-oriented syntax highlighter: takes a language, source line and multi-line state, returns styled spans (`HC_TEXT`, `HC_COMMENT`, `HC_KEYWORD`, `HC_STRING`, `HC_NUMBER`, `HC_FUNC`, `HC_TYPE`, `HC_PUNCT`, `HC_TAG`, `HC_CONST`). |
| `editor.h`, `editor.c` | **New.** The text buffer: line table, UTF-8 caret movement, selections, undo/redo snapshots, auto-indent/newline/brace behaviour, indentation commands, copy/cut/paste, caret/column conversions (tabs and UTF-8 aware), file load/save and error-line bookkeeping. |
| `compiler.h`, `compiler.c` | **New.** Locates AndoC and the sysroot, converts `/mnt/<drive>/` paths to Windows paths when needed, runs compile + link via `fork`/`execv` with pipes, parses `file:line:col: error:` diagnostics, and returns a log and timing. |
| `app.c` | **New.** The editpretty UI: top bar, editor card with gutter and caret, build drawer, preview mode, file picker, Save As and confirm modals, hover/caret/cursor state, and the event loop. It includes the copied preview drawing code from mdpretty's old app. |

Renderer highlights:

- **Editor view** — every frame draws only the visible line range. Current line gets a faint accent band; error lines get red bands; selections are rounded accent rectangles; syntax spans come from the cached start-of-line highlighter state, so multi-line comments/strings stay correct while editing. Line numbers right-align in a tinted gutter and turn accent on the active line or red on error lines. The caret is a 2 px accent bar with a soft glow and a 0.53 s blink, reset on every edit or click. Empty buffers show an italic hint. Tabs expand to 4-column stops for display, caret math and horizontal scrolling; long lines scroll inside the text viewport (wheel with Shift, or the caret pulls the view).
- **Build drawer** — the same SDF card style as the editor, with a small terminal icon, text pill, command/status summary, close button, and a console body using a dark palette in both themes. Its header and body geometry are shared with hit-testing so the × is clickable and the log scrolls.
- **Modals** — scrim over the whole window, shadowed card, rounded inputs/buttons and hover states. All modals route keyboard and mouse events exclusively to themselves until dismissed.
- **Top bar** — brand tile, file chip with dirty dot (the chip is also a shortcut to Open), and right-aligned buttons whose labels collapse to icons below 1000 px width. The Compile button is the accent-filled primary action with an `F9` keycap when space allows; **Preview/Edit** only appears for Markdown buffers; the theme button is always last.
- **Status bar** — transient messages (open/save/compile/theme/zoom, errors) on the left, AndoC readiness and an `F8 Output` hint on the right.

### Testing performed

- **Editor unit tests (gcc):** init/new, load (CRLF normalisation, BOM, binary rejection without disturbing the current buffer), save/save-as round trip, line joins on Backspace, undo coalescing, undo/redo grouping, auto-indent and brace-pair expansion, auto-dedent on `}`, smart Home, preferred column on Up/Down, page/document movement, word movement, multi-line Tab/Shift+Tab, internal copy/paste, selection deletion. All checks pass.
- **Offscreen renders** at 1180×820 and smaller sizes, both themes, with compile success, compile failure, picker overlay, and Markdown preview of `docs/tour.md` and mdpretty's demo.
- **Live WSLg sessions driven with synthetic X11 events** (raw protocol test client):
  - clicked into the editor, typed a complete C function with `{`/`}` auto-indent and auto-dedent, saved with `Ctrl+S`, compiled with `F9` — the built binary ran as expected;
  - undo/redo, `Ctrl+O` picker (overlay captured, `Esc` closed), Save As overlay, copy/paste of a line, second successful compile;
  - quit with unsaved changes → confirm dialog → `Enter` saved and exited with code 0 (file verified);
  - untitled startup → typed a full C program → `F9` → Save As prompt → typed a `/mnt/f/...` path → `Enter` saved, compiled automatically and the binary printed its expected output;
  - picker navigation opened `b.c` from a buffer showing `a.c`; window resized to 900×680; preview ↔ source toggle with `F6` in both directions; window title updated correctly.
- **Full-app ASan/UBSan** offscreen runs (compile success + failure, preview, picker) with no diagnostics (leak detection is skipped where ptrace is blocked in this WSL environment; the parser and font modules have their own leak-tested suites).
- **Clipboard, verified against the Windows host:**
  - `Set-Clipboard 'FROM_WINDOWS_123'` in Windows → `Ctrl+V` in editpretty → saved file contained the pasted text;
  - select two lines in editpretty → `Ctrl+C` → Windows `Get-Clipboard` returned exactly those lines;
  - Unicode: `Set-Clipboard 'héllo → 世界 ✓'` pasted correctly, and copying the resulting file text returned `café → 世界` / `héllo → 世界 ✓` in Windows;
  - a separate raw-X11 test client requested `TARGETS` and `UTF8_STRING` from editpretty and received the full buffer, confirming the selection protocol independently of the Windows bridge.
  - Automated live sessions run with `EDITPRETTY_TEST_SYNTHETIC_ONLY=1`, which makes the app ignore real keyboard/mouse input so stray human keypresses cannot contaminate a test.
- **A note from testing:** early live sessions produced puzzling stray keystrokes because the human at the keyboard was typing into the freshly opened test window — not an editor bug. The automated runs after that (with the synthetic-input hook) are clean.

Known limitations (by design, for a small pure-C editor): one buffer at a time, no search/replace, no multiple cursors, no LSP/autocomplete, no soft-wrap in the editor (long lines scroll horizontally), no compile flags/settings UI (the AndoC flags are fixed: `-O2 -std=c11 -I <source dir>` then link with `libc`/`libm`), only `.c` files are compiled, files over 32 MB are rejected, and key input is built from X11 keysyms (printable ASCII, Latin-1 and Unicode keysyms; no dead-key composition or IME). Clipboard transfers rely on direct X11 properties: very large text (over roughly 256 KB) or owners that use the `INCR` protocol are not supported by the system clipboard path (the internal clipboard still works up to memory limits), and `PRIMARY` selection is not implemented. The Windows AndoC build can only reach files on mounted Windows drives (`/mnt/<drive>/...`); a native Linux `andoc` on `PATH` has no such restriction.

## Building

### Requirements

- Windows 10/11 with WSLg and an x86_64 Ubuntu (or similar) WSL distro.
- AndoC: the pinned Windows build vendored at [`../vendor/andoc/`](../vendor/andoc/PIN) (searched automatically), legacy placements in `andoc-windows-x86_64\` or on `PATH`, or a native `andoc` on `PATH` for `build.sh`. Override with `-Andoc` / `EDITPRETTY_ANDOC`.
- A Linux sysroot for the Windows AndoC: editpretty uses `.sysroot/` in the project or the shared `../.sysroot/` at the prettysuite root when present; otherwise `scripts/make-sysroot.sh` creates one from the running Ubuntu, or pass `-Sysroot`.
- Ubuntu and DejaVu fonts under `/usr/share/fonts/truetype/` at runtime.

### Build scripts

```powershell
./build.ps1                 # compile all 9 units with AndoC and link ./editpretty
./build.ps1 -Clean          # remove build/ first
./build.ps1 -Andoc C:\tools\andoc\andoc.exe -Sysroot C:\tools\andoc-sysroot
./build.ps1 -Distro MyUbuntu   # WSL distro used if .sysroot must be created
```

`build.ps1` compiles `md.c`, `font.c`, `gfx.c`, `layout.c`, `x11.c`, `highlight.c`, `editor.c`, `compiler.c`, `app.c` with `-O2 -std=c11 -I src --sysroot=<sysroot> -c`, then links `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` with `-nostdlib` into `editpretty`. `build.sh` does the same using a native `andoc` on `PATH` when available, or delegates to `build.ps1` through `powershell.exe` from WSL. `-Clean` only clears `build/`.

The built binary is an x86-64 Linux PIE ELF linked only against `libc.so.6` and `libm.so.6`.

## Project layout

```text
editpretty/
├── build.ps1 / build.sh       compile + link with AndoC
├── run.ps1 / run.sh           launch helpers (run.ps1 converts Windows paths for WSL)
├── scripts/
│   └── make-sysroot.sh        build .sysroot/ from the running x86_64 Linux/WSL distro
├── src/                       9 translation units (see Architecture)
├── third_party/               vendored stb_truetype.h, stb_image.h, stb_image_write.h + LICENSE
├── examples/
│   ├── hello.c                a small, complete C program to edit and compile
│   └── broken.c               deliberately missing semicolons for the error-view demo
├── docs/
│   ├── tour.md                Markdown preview demo (and rationale of the shortcuts)
│   └── screenshot-*.png       editor, dark theme, errors, picker, preview
├── LICENSE                    Apache License 2.0
├── NOTICE                     third-party attribution for stb
└── README.md
```

This folder is the `editpretty/` project inside [prettysuite](../README.md). Its repository-level siblings are `../mdpretty/` (the Markdown viewer it came from) and `../vendor/andoc/` (the pinned AndoC toolchain).

Generated locally and ignored by git: `editpretty` (binary), `build/`, `.sysroot/`, `examples/hello` (compiled demo), and test captures.

## License & third-party

Copyright 2026 balrogbob. The source, documentation and bundled assets in this project are licensed under the **Apache License, Version 2.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).

- [`stb_truetype.h`](third_party/stb_truetype.h), [`stb_image.h`](third_party/stb_image.h) and [`stb_image_write.h`](third_party/stb_image_write.h) are Sean Barrett / stb contributors' public-domain / MIT dual-licensed headers; they remain under those terms (see [`third_party/LICENSE`](third_party/LICENSE)).
- **AndoC** ([github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC)) is the compiler, assembler and linker used to build and run-compile projects. prettysuite vendors a pinned AndoC 0.1.0 Windows build at [`../vendor/andoc/`](../vendor/andoc/PIN); it is not part of editpretty's Apache-2.0 sources and has no separate upstream license file at the pinned commit.
- Fonts are loaded at runtime from the system's Ubuntu and DejaVu packages; no font files are redistributed.
- editpretty is derived from mdpretty, also by balrogbob and Apache-2.0 licensed.
