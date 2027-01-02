# editpretty

**A calm little code editor with syntax highlighting, a Markdown preview and a built-in AndoC compile button.** It is part of [prettysuite](../README.md), began as a copy of [mdpretty](../mdpretty/README.md) and grew an editor around it — still pure C11, still no toolkit, still drawing every pixel itself.

![editpretty editing examples/hello.c and compiling it with AndoC](docs/screenshot-editor.png)

<p align="center"><em>Light theme: type, press <code>F9</code>, and read AndoC's answer under your code.</em></p>

![editpretty in the dark theme](docs/screenshot-dark.png)

## Highlights

- **Edit code, not just look at it.** A real text buffer with selection (keyboard and mouse drag), undo/redo, auto-indent, brace-aware newlines, automatic dedent when typing `}`, Tab / Shift+Tab block indent, smart Home, word movement, internal horizontal scrolling for long lines and an eased caret.
- **Copy and paste that reaches Windows.** `Ctrl+C`, `Ctrl+X` and `Ctrl+V` go through the X11 `CLIPBOARD` selection. The X11 server bridges that to the Windows clipboard (WSLg for a Linux build, BX for the native Windows build), so code moves both ways between editpretty and Notepad, VS Code, a browser, or whatever else is on the host. UTF-8 text (including non-ASCII such as `café → 世界 ✓`) round-trips, Windows CRLF line endings are normalised to LF on paste, and editpretty keeps an internal clipboard as a fallback.
- **Syntax highlighting** for C, C++, Python, JavaScript, TypeScript, Rust, Go, Java, C#, shell, JSON, HTML, CSS, Markdown, YAML and SQL. Multi-line comments, Python triple-quoted strings, JS template literals, HTML comments and fenced Markdown code blocks keep their state across lines.
- **Compile the open C or C++ file with AndoC / AndoC++ (`F9`).** editpretty saves the buffer, selects `andoc` for `.c` or `andoc++` for C++ sources, runs it for the platform it is running on (Windows-posix `hello.exe` on native Windows; Linux ELF `hello` on Linux/WSL with native tools), and shows the command(s), compiler output, status pill and elapsed time in a console drawer. Errors get red markers in the gutter, a tinted line, and the cursor jumps to the first one.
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
.\build.ps1                       # native Windows build -> .\editpretty.exe
.\run.ps1                         # opens examples\hello.c
.\run.ps1 -File examples\hello.c -Compile
.\run.ps1 -File C:\work\thing.c -Theme dark
```

On startup, with `hello.c` open, press **F9** to compile it. On native Windows that produces `.\examples\hello.exe`:

```powershell
.\examples\hello.exe
```

The same commands with `-Target linux` / `./build.sh` produce the Linux ELF and `./examples/hello` for WSL or a real Linux desktop:

```bash
cd prettysuite/editpretty
./build.sh                        # Linux ELF (native andoc if present, else build.ps1 via PowerShell)
./run.sh examples/hello.c
```

Offscreen rendering needs no display — useful for screenshots and docs:

```powershell
.\editpretty.exe --render out.png --compile examples\hello.c
.\editpretty.exe --render preview.png docs\tour.md
.\editpretty.exe --render picker.png --picker examples examples\hello.c
.\editpretty.exe --render line.png --line 5 examples\hello.c
```

`--line N` opens the file with the caret on line N (clamping to the last line), switching Markdown files to source view so the line is visible. searchpretty uses this for its **Open** action.

On Linux/WSL, use `./editpretty` instead of `.\editpretty.exe`.

### Getting AndoC and the sysroot

`editpretty` uses the vendored AndoC 0.1.0 toolchain under [`../vendor/andoc/`](../vendor/andoc/README.md): `andoc.exe` (C) and `andoc++.exe` (C++) are the same upstream Windows x86_64 driver binary, selected by filename, with the redistributable headers and runtime libraries alongside. The tracked binaries and resources were updated from upstream's successful Windows x86_64 artifact at commit [`58d492ff40cdfb1c09badc21518989436b989ebb`](https://github.com/balrogbob/AndoC/commit/58d492ff40cdfb1c09badc21518989436b989ebb). The package now includes `lib/x86_64-windows-posix/{libandocxx.a,libandocstd.a}`, the equivalent `x86_64-windows` C++ archives, Linux/Android ABI archives, `.def` import lists and 351 C/C++ headers. No separate download is needed for the native Windows build.

- `build.ps1` defaults to native Windows (`--target=x86_64-windows-posix`), with **no sysroot and no WSL**. It searches, in order: `MDPRETTY_ANDOC` / `EDITPRETTY_ANDOC` / `ANDOC` env vars, `-Andoc <path>`, `..\vendor\andoc\andoc.exe` (and `..\..\vendor\andoc\andoc.exe`), legacy `andoc-windows-x86_64\andoc.exe` / `andoc.exe` placements in the project and parent folder, then `PATH`. `-Target linux` selects the old Linux ELF flow and then searches for a sysroot (`EDITPRETTY_SYSROOT` / `ANDOC_SYSROOT`, `-Sysroot <dir>`, `.sysroot\` in the project, then `..\.sysroot\`); `scripts/make-sysroot.sh` can create one from Ubuntu WSL.
- A standalone copy of this folder still works: drop an AndoC package into `andoc-windows-x86_64\` next to `build.ps1` (keep `andoc.exe`, `include\` and `lib\` together), or pass `-Andoc` / `EDITPRETTY_ANDOC` pointing to one. Get AndoC from [github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC).

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `editpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX provides the built-in X server. No WSL, no X server and no sysroot are needed. The same sources still build a 64-bit Linux ELF for WSL or an X desktop (`-Target linux` / `./build.sh`).
- **AndoC / AndoC++ at runtime for compiling:** on native Windows, editpretty invokes the vendored `andoc.exe` for C and the sibling `andoc++.exe` for C++ (found next to `andoc.exe`, in the executable's/ancestor `vendor/andoc/` folders, on `PATH`, or via `EDITPRETTY_ANDOC` / `EDITPRETTY_ANDOCXX`). Both use `--target=x86_64-windows-posix` and stay ready in the status bar without a sysroot; the badge reads `AndoC ready (C/C++)` when both are present. On a native Linux build it uses native `andoc` / `andoc++` on `PATH`; the legacy Linux/WSL flow that runs Windows `andoc.exe` with a sysroot still compiles C but intentionally reports that C++ needs a native `andoc++` rather than silently producing an unusable command. C remains fully supported if only `andoc.exe` is installed (badge `AndoC ready (C only)`).
- **Fonts:** on native Windows, Segoe UI (with Consolas for code and Georgia for serif headings) from `%SystemRoot%\Fonts`, with Arial/Courier/Times as a last resort. On Linux, Ubuntu Sans/Italic/Mono and DejaVu Serif/Sans/Mono fallback from `/usr/share/fonts/truetype/`. No font files are redistributed.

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
| `Ctrl+C`, `Ctrl+X`, `Ctrl+V` | Copy, cut and paste through the **system clipboard** (X11 `CLIPBOARD`, bridged to the Windows host by WSLg or BX). If the system clipboard has no text, paste falls back to editpretty's internal clipboard. See *Clipboard* below. |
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

- **editpretty → Windows:** `Ctrl+C` / `Ctrl+X` put the selected UTF-8 text on the X11 `CLIPBOARD` selection. The X11 server bridges that selection to the Windows clipboard — WSLg's clipboard manager for a Linux build, BX's built-in clipboard bridge for the native Windows build — so `Ctrl+V` works in any Windows application.
- **Windows → editpretty:** copy text in any Windows program, focus editpretty and press `Ctrl+V`. editpretty asks the selection owner (in the order `UTF8_STRING`, `text/plain;charset=utf-8`, `STRING`, `TEXT`, `text/plain`), reads the data and inserts it at the caret. `\r\n` and lone `\r` become `\n`, and stray NUL bytes are dropped.
- **editpretty ↔ editpretty:** works the same way, including across files opened in the same window; the internal clipboard from the last copy/cut is kept as a fallback when no system clipboard text is available.
- **Unicode:** UTF-8 text survives both directions (verified with `café → 世界 ✓` and `héllo → 世界 ✓`).
- **Status feedback:** the footer says `Copied to the clipboard`, `Cut to the clipboard` or `Pasted from the clipboard`.

Verified end-to-end against the Windows host via PowerShell's `Set-Clipboard` / `Get-Clipboard` (the WSLg clipboard bridge uses a selection manager, so the X11 owner after a copy is that manager even though editpretty served the data). AndoC's BX notes also report WSLg-style clipboard tests under Wine for BP/BX; the native Windows build uses the same selection code and BX clipboard bridge.

Limits: like most raw-X11 clients, editpretty transfers clipboard data through window properties without the `INCR` protocol. Copying text larger than the server's single-request property limit (about 256 KB on WSLg) is refused for the system clipboard and only kept internally; pasting non-text or very large `INCR`-based clipboard contents falls back to the internal clipboard. Only the `CLIPBOARD` selection is supported (`PRIMARY` / middle-click paste is not). BX currently has no `INCR` clipboard transfers either, so the same large-text limit applies there.

### Compiling with AndoC and AndoC++

Press **F9**, `Ctrl+B`, or click **Compile** while the editor is showing a compilable C/C++ source file: `.c`, `.cpp`, `.cc`, `.cxx`, `.c++` or `.cp` (extensions are matched case-insensitively, so `.CPP` works too).

1. If the buffer is dirty it is saved first (untitled buffers get the Save As prompt first; after saving, the build continues automatically).
2. The language is chosen from that extension. For C, AndoC compiles to an executable next to the source with `.c` removed: on native Windows `andoc --target=x86_64-windows-posix -O2 -std=c11 -I <dir> hello.c -o hello.exe -lm` runs in one invocation; on Linux/WSL the existing object + `crt1.o`/`libc.so.6`/`-nostdlib` link produces `hello`. For C++, editpretty runs `andoc++ --target=x86_64-windows-posix -O2 -std=c++17 -I <dir> hello.cpp -o hello.exe` (no `-lm` or manual runtime libraries: AndoC++ links its own `libandocxx.a` and `libandocstd.a`). The output drops the full C++ extension: `.cpp`, `.cc`, `.cxx`, `.c++` or `.cp` becomes `hello.exe` (or `hello` on Linux). A native Linux `andoc++` uses the same single invocation against the host; the legacy Windows-`andoc.exe` cross-host path cannot link C++ and shows an INFO/error explanation. Verified with C and all five C++ extensions: each produced a runnable executable, including STL containers/strings/iostreams, `std::unique_ptr`, lambdas and `throw`/`catch` across the C++ runtime.
3. The **Build output** drawer opens under the editor with:
   - a status pill — green `SUCCESS`, red `FAILED`, amber `INFO` — and the elapsed time;
   - a one-line summary (`Build succeeded · hello.c → hello.exe · 168 ms`) and the AndoC command(s) with the compiler's raw stdout/stderr (`error:` lines red, `warning:` amber, linker errors red, context carets tinted red);
   - on success, a `Run it: .\hello.exe` hint on Windows (`./hello` on Linux); on failure, a note that the cursor jumped to the first error line.
4. Error lines named as `<file>:<line>:<col>: error:` for the open file are recorded in the editor: a red dot and red line number in the gutter, a faint red line background, and the caret moves there. Fix the error and press F9 again.

**F8** toggles the build output drawer; the **×** in its header closes it; `Esc` closes it too. `F8` or the footer's `F8 Output` hint brings back the last output. Wheel over the drawer scrolls long logs.

If the file is not a C/C++ source, F9 opens the drawer with an amber `INFO` explanation instead of invoking a compiler. If AndoC or AndoC++ cannot be found — including a C++ file when only the C driver or legacy cross-host Windows `andoc.exe` is available — the drawer explains exactly what is missing (expected `andoc++.exe` location or `EDITPRETTY_ANDOCXX`); no crash, no silent failure. The legacy C cross-host path still requires the source under `/mnt/<drive>/`; native Windows has no such restriction. The generated program is a console-subsystem Windows executable so stdout/stderr work normally.

**Per-file language** is chosen from the extension: `.c` (C, compilable); `.cpp/.c++/.cc/.cxx/.cp` (C++, compilable, including `.CPP` case-insensitively); `.h/.hpp/.hh/.hxx/.objc/.mm` are highlighted as C/C++ headers but are not compiled. Other language families: `.py`, `.js/.jsx/.mjs/.cjs`, `.ts/.tsx`, `.rs`, `.go`, `.java`, `.cs`, `.sh/.bash/.zsh/.ksh`, `.json/.jsonc`, `.html/.htm/.xml/.svg/.xhtml/.vue`, `.css/.scss/.less`, `.md/.markdown/.mdown/.mkd/.mdx`, `.yaml/.yml/.toml/.ini`, `.sql`. Anything else opens as plain text in the editor (syntax highlighting off) with no compile support.

## Editor details

### Architecture

editpretty reuses mdpretty's complete rendering stack for the preview and builds the editor beside it. `src/` contains:

| File | Role |
| :--- | :--- |
| `md.h`, `md.c`, `layout.h`, `layout.c` | Markdown parser and layout/display-list builder, used by the Markdown preview (same sources as mdpretty). |
| `../shared/prettyui/src/` (`font.*`, `gfx.*`, `x11.*`, `theme.h`) | Shared UI stack discussed below: TrueType font layer, RGBA canvas primitives, raw X11 client, palettes. editpretty links the shared `x11.c`, which implements the `CLIPBOARD` selection (ownership, `TARGETS`, `UTF8_STRING`, `text/plain;charset=utf-8`, `STRING`, `TEXT`, `text/plain`, `TIMESTAMP`, serving `SelectionRequest` events, and synchronous `ConvertSelection`/`GetProperty` reads). |
| `highlight.h`, `highlight.c` | **New.** Line-oriented syntax highlighter: takes a language, source line and multi-line state, returns styled spans (`HC_TEXT`, `HC_COMMENT`, `HC_KEYWORD`, `HC_STRING`, `HC_NUMBER`, `HC_FUNC`, `HC_TYPE`, `HC_PUNCT`, `HC_TAG`, `HC_CONST`). |
| `editor.h`, `editor.c` | **New.** The text buffer: line table, UTF-8 caret movement, selections, undo/redo snapshots, auto-indent/newline/brace behaviour, indentation commands, copy/cut/paste, caret/column conversions (tabs and UTF-8 aware), file load/save and error-line bookkeeping. |
| `compiler.h`, `compiler.c` | **New.** Locates AndoC and (for Linux) the sysroot, converts `/mnt/<drive>/` paths to Windows paths when cross-host compiling, runs the platform-appropriate command via `fork`/`execv` with pipes, parses `file:line:col: error:` diagnostics, and returns a log and timing. On native Windows it runs one `--target=x86_64-windows-posix` compile+link step to `<name>.exe`. |
| `app.c` | **New.** The editpretty UI: top bar, editor card with gutter and caret, build drawer, preview mode, file picker, Save As and confirm modals, hover/caret/cursor state, and the event loop. It includes the copied preview drawing code from mdpretty's old app. |

Renderer highlights:

- **Editor view** — every frame draws only the visible line range. Current line gets a faint accent band; error lines get red bands; selections are rounded accent rectangles; syntax spans come from the cached start-of-line highlighter state, so multi-line comments/strings stay correct while editing. Line numbers right-align in a tinted gutter and turn accent on the active line or red on error lines. The caret is a 2 px accent bar with a soft glow and a 0.53 s blink, reset on every edit or click. Empty buffers show an italic hint. Tabs expand to 4-column stops for display, caret math and horizontal scrolling; long lines scroll inside the text viewport (wheel with Shift, or the caret pulls the view).
- **Build drawer** — the same SDF card style as the editor, with a small terminal icon, text pill, command/status summary, close button, and a console body using a dark palette in both themes. Its header and body geometry are shared with hit-testing so the × is clickable and the log scrolls.
- **Modals** — scrim over the whole window, shadowed card, rounded inputs/buttons and hover states. All modals route keyboard and mouse events exclusively to themselves until dismissed.
- **Top bar** — brand tile, file chip with dirty dot (the chip is also a shortcut to Open), and right-aligned buttons whose labels collapse to icons below 1000 px width. The Compile button is the accent-filled primary action with an `F9` keycap when space allows; **Preview/Edit** only appears for Markdown buffers; the theme button is always last.
- **Status bar** — transient messages (open/save/compile/theme/zoom, errors) on the left, AndoC readiness and an `F8 Output` hint on the right.

### Testing performed

- **Editor unit tests (gcc):** init/new, load (CRLF normalisation, BOM, binary rejection without disturbing the current buffer), save/save-as round trip, line joins on Backspace, undo coalescing, undo/redo grouping, auto-indent and brace-pair expansion, auto-dedent on `}`, smart Home, preferred column on Up/Down, page/document movement, word movement, multi-line Tab/Shift+Tab, internal copy/paste, selection deletion. All checks pass.
- **Native Windows:** built with `build.ps1` using the Windows-posix target; opened forward-slash and backslash paths; offscreen rendered; headless `--render --compile examples\hello.c` compiled `examples\hello.exe` through the vendored AndoC and the program ran; `run.ps1` opened a real window with the expected title.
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

Known limitations (by design, for a small editor with an integrated compiler): one buffer at a time, no search/replace, no multiple cursors, no LSP/autocomplete, no soft-wrap in the editor (long lines scroll horizontally), no compile flags/settings UI (the flags are fixed: C uses `-O2 -std=c11 -I <source dir>`, C++ uses `-O2 -std=c++17 -I <source dir>`, native Windows adds `--target=x86_64-windows-posix`, and output is `<name>.exe` on Windows/`<name>` on native Linux), only `.c` and the five C++ source extensions listed above are compiled (headers and other languages are edit/preview only), files over 32 MB are rejected, and key input uses the shared X11/BX event path.

## Building

### Requirements

- Windows 10/11 x86_64 for the native build (no WSL or X server needed). For the optional Linux ELF, x86_64 Linux/WSLg.
- AndoC: the pinned Windows build with BP/BX vendored at [`../vendor/andoc/`](../vendor/andoc/README.md) (searched automatically), legacy placements in `andoc-windows-x86_64\` or on `PATH`, or a native `andoc` on `PATH` for `build.sh`/`-Target linux`. Override with `-Andoc` / `EDITPRETTY_ANDOC`.
- The default native Windows build needs **no Linux sysroot**. Only `-Target linux` (or a Linux-hosted build) needs `.sysroot/`, the shared `../.sysroot/`, or `-Sysroot`; `scripts/make-sysroot.sh` can create one from Ubuntu WSL.
- Fonts: on native Windows, Segoe UI/Consolas/Georgia from the Windows Fonts folder (Arial/Courier/Times fallback). On Linux, Ubuntu and DejaVu under `/usr/share/fonts/truetype/`. No font files are redistributed.

### Build scripts

```powershell
.\build.ps1                 # native Windows: one AndoC invocation -> .\editpretty.exe
.\build.ps1 -Clean          # remove build/ and the old .exe first
.\build.ps1 -Console        # console subsystem (for debugging)
.\build.ps1 -Target linux   # optional legacy Linux ELF flow -> .\editpretty
.\build.ps1 -Andoc C:\tools\andoc\andoc.exe -Sysroot C:\tools\andoc-sysroot
```

The native Windows build runs AndoC once over all nine source files with `--target=x86_64-windows-posix -O2 -std=c11 -mwindows -I src ... -lm` and writes a self-contained `editpretty.exe` (no sysroot; BP and BX are linked in). The `-Target linux` flow compiles `md.c`, `font.c`, `gfx.c`, `layout.c`, `x11.c`, `highlight.c`, `editor.c`, `compiler.c`, `app.c` with `-O2 -std=c11 -I src --sysroot=<sysroot> -c`, then links `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` with `-nostdlib` into `editpretty`. `build.sh` does the same for Linux using a native `andoc` on `PATH` when available, or delegates to `build.ps1 -Target linux` through `powershell.exe`; `./build.sh windows` cross-compiles `editpretty.exe`. `-Clean` clears `build/` and (for the Windows target) the old `.exe`.

The `-Target linux` binary is an x86-64 Linux PIE ELF linked only against `libc.so.6` and `libm.so.6`. The default native binary is a Windows x64 PE linked against Windows system DLLs through BP/BX.

## Project layout

```text
editpretty/
├── build.ps1 / build.sh       compile with AndoC (native Windows default; Linux target optional)
├── run.ps1 / run.sh           launch helpers (run.ps1 native; -Wsl for Linux ELF/WSLg)
├── scripts/
│   └── make-sysroot.sh        build .sysroot/ from the running x86_64 Linux/WSL distro
├── src/                       6 app units (+ shared prettyui font/gfx/x11; see Architecture)
├── examples/
│   ├── hello.c                a small, complete C program to edit and compile
│   └── broken.c               deliberately missing semicolons for the error-view demo
├── docs/
│   ├── tour.md                Markdown preview demo (and rationale of the shortcuts)
│   └── screenshot-*.png       editor, dark theme, errors, picker, preview
├── LICENSE                    Apache License 2.0
├── NOTICE                     attribution (stb is shared via ../shared/prettyui/third_party)
└── README.md
```

This folder is the `editpretty/` project inside [prettysuite](../README.md). Its repository-level siblings are `../mdpretty/` (the Markdown viewer it came from), `../shared/prettyui/` (shared renderer/font/X11/theme/clipboard/stb code) and `../vendor/andoc/` (the pinned AndoC toolchain).

Generated locally and ignored by git: `editpretty`, `editpretty.exe`, `build/`, `.sysroot/`, `examples/hello`, `examples/hello.exe` (compiled demos), and test captures.

## License & third-party

Copyright 2026 balrogbob. The source, documentation and bundled assets in this project are licensed under the **Apache License, Version 2.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).

- [`stb_truetype.h`](../shared/prettyui/third_party/stb_truetype.h), [`stb_image.h`](../shared/prettyui/third_party/stb_image.h) and [`stb_image_write.h`](../shared/prettyui/third_party/stb_image_write.h) are Sean Barrett / stb contributors' public-domain / MIT dual-licensed headers; they remain under those terms (see [`../shared/prettyui/third_party/LICENSE`](../shared/prettyui/third_party/LICENSE)).
- **AndoC** ([github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC)) is the compiler, assembler and linker used to build and run-compile projects. prettysuite vendors a pinned AndoC 0.1.0 Windows build with BP/BX at [`../vendor/andoc/`](../vendor/andoc/README.md); it is required to build editpretty and is distributed under the AndoC License, version 1.1 (source-available; see `vendor/andoc/LICENSE`), not under editpretty's Apache-2.0 license. editpretty is **Compiled with AndoC**, as required by that license's credit condition.
- Fonts are loaded at runtime from the Windows system Fonts folder on native Windows, or from the system's Ubuntu and DejaVu packages on Linux; no font files are redistributed.
- editpretty is derived from mdpretty, also by balrogbob and Apache-2.0 licensed.


### Round 238 verification: AndoC++ integration

- **Vendor toolchain:** updated `vendor/andoc/andoc.exe` and added `vendor/andoc/andoc++.exe` (both 2,412,823 bytes, SHA-256 `fdb3faaf48b4d67ce6deff79f54cd02fe40dd0f010a079df372e9f0fa996d808`), plus the matching 351 headers and runtime archives from upstream run `53278385759` on commit `58d492f...`. Standalone smoke program with iostream/string/vector/stdexcept compiled through `andoc++.exe` and ran (`hello andoc++ 5` / `caught`).
- **editpretty native build:** `.\build.ps1 -Clean` succeeded with updated compiler; badge in rendered screenshot reads `AndoC ready (C/C++)`.
- **Headless `--compile --render` matrix:** `.c`, `.cpp`, `.cc`, `.cxx`, `.c++`, `.cp` (exit-code program) and `.CPP` each compiled to one runnable `.exe`; expected outputs `C-ok 42`, `cpp-ok 42`, `cc-ok`, `cxx-ok 3`, `cplusplus-ok 77`, `.cp` returned 9, `UPPER-ok`. iostreams, `std::string`, `std::vector`, `std::unique_ptr`, range-for/lambdas, exceptions and runtime archive linking all ran natively.
- **Diagnostics:** an intentionally unsupported C++20 library call produced `andoc++ ... -std=c++17` FAILED output with the exact source line highlighted in the gutter and the error parsed into the build panel; correcting it compiled and ran (`sum=21 count=3` / `recovered`).
- **Builds:** all 23 native apps rebuilt against the updated vendor toolchain after the change, and all Linux-facing C++ changes compile in the full Linux build.


### Round 249: vendored AndoC issue #32 runtime/compiler fixes

The vendored AndoC/AndoC++ binaries and runtime archives were refreshed from the successful upstream workflow artifact `andoc-windows-x86_64` of run `53278385759` (commit `58d492ff40cdfb1c09badc21518989436b989ebb`, *"Windows locks, aligned delete[], /dev/urandom; weak functions stay replaceable"*), addressing `balrogbob/AndoC#32`. Headers and the C++ standard-library archive were unchanged; `andoc.exe`, `andoc++.exe`, `libandoc_posix.a` and the four architecture/target `libandocxx.a` archives changed. New binary SHA-256 is `fdb3faaf48b4d67ce6deff79f54cd02fe40dd0f010a079df372e9f0fa996d808`.

Verified directly through the vendored binaries on real Windows: a pthread mutex/rwlock held by the main thread makes a second thread's `pthread_mutex_trylock`, `pthread_rwlock_trywrlock`, `pthread_rwlock_tryrdlock` all return **16 16 16** (previously false successes); aligned `struct alignas(64) B { char c; }; new B[2]; delete[]` combined with `std::random_device rd; rd(); rd();` compiles with vendored `andoc++.exe` and exits 0 without heap corruption or `/dev/urandom` exceptions. All 23 native apps rebuilt cleanly with the refreshed vendor toolchain and the shared suites pass.
