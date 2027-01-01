# mdpretty

**A calm, typographic Markdown viewer written in pure C.** No GUI toolkit, no browser engine, no runtime dependencies — just a small software renderer, a hand-written Markdown parser, and the X11 wire protocol, compiled with [AndoC](https://github.com/balrogbob/AndoC).

![mdpretty, light theme](docs/screenshot-light.png)

<p align="center"><em>Light theme — warm paper, serif display headings, a table of contents on wide windows.</em></p>

![mdpretty, dark theme](docs/screenshot-dark.png)

<p align="center"><em>Dark theme — the same layout in deep slate, switched live with <code>T</code>.</em></p>

## Highlights

- **Feels like a real app.** Native-resizable window, smooth eased scrolling, draggable scrollbar with a percentage pill, reading-progress bar, hover states, toast messages, and a built-in file picker.
- **Typography first.** A measured reading column with generous spacing, DejaVu Serif display headings, Ubuntu text, real bold and italics, inline code pills, and optical punctuation tucking around code spans.
- **Rich Markdown.** Headings, paragraphs, emphasis, strikethrough, code spans, fenced and indented code blocks, blockquotes (nested), bullet / ordered / task lists (nested, loose and tight), GFM tables with alignment, thematic breaks, local images, links, autolinks, reference links and image syntax, front matter, and HTML entities.
- **Syntax-highlighted code blocks.** A dark terminal-style panel with a language label and highlighting for C-like languages, Python, shell, JSON, HTML, CSS, Markdown, YAML and SQL.
- **Local images really render.** PNG, JPEG, GIF, BMP and friends are decoded with `stb_image` and drawn with rounded corners and bilinear scaling. Remote images gracefully fall back to a labelled placeholder.
- **Light and dark themes**, live zoom (`85%`–`145%`), and a responsive layout: the sidebar folds away and margins tighten as the window narrows.
- **Tiny stack.** The viewer links only `libc` and `libm`; there is no `libX11`, SDL, GTK, Cairo or browser underneath. The three public-domain/MIT `stb` headers come from the shared `../shared/prettyui/third_party/` folder.

| Code | File picker |
| :---: | :---: |
| ![Highlighted code block](docs/screenshot-code.png) | ![File picker overlay](docs/screenshot-picker.png) |

## How to build and run

The project builds natively on **Windows** with AndoC's `x86_64-windows-posix` target. Each `.exe` links BP (Balrog POSIX) and BX (Balrog X server) in, so no WSL and no separate X server are required. The same sources also build a 64-bit **Linux ELF** for WSLg or a real X server.

### Requirements

- Windows 10/11 x86_64 for the native build. For the optional Linux ELF, an x86_64 Linux or WSLg environment.
- **AndoC** — vendored at [`../vendor/andoc/andoc.exe`](../vendor/andoc/README.md) in prettysuite (pinned AndoC 0.1.0 with BP/BX; see [`../vendor/andoc/README.md`](../vendor/andoc/README.md)). `build.ps1` finds it automatically; you can also pass `-Andoc <path-to-andoc.exe>`, set `ANDOC` / `MDPRETTY_ANDOC` / `EDITPRETTY_ANDOC`, or put `andoc-windows-x86_64/` beside `build.ps1`. Keep `andoc.exe`, `include/` and `lib/` together when supplying your own copy.
- **Fonts:** on native Windows, Segoe UI, Consolas and Georgia from `%SystemRoot%\Fonts` are used, with Arial/Courier/Times as a last resort. On Linux, Ubuntu and DejaVu families under `/usr/share/fonts/truetype/` are used (DejaVu automatically when Ubuntu is missing). No font files are redistributed.
- **Only for the optional Linux ELF built from Windows:** a Linux sysroot (`-Target linux`). The default Windows build needs neither WSL nor a sysroot. The build checks `mdpretty/.sysroot/`, then `../.sysroot/` at the prettysuite root, and can create the project `.sysroot/` by running [`scripts/make-sysroot.sh`](scripts/make-sysroot.sh) through WSL. `-Sysroot <dir>` / `-Distro <name>` override this.

### Build

```powershell
# From PowerShell in this folder (AndoC found in ..\vendor\andoc\andoc.exe)
.\build.ps1                     # -> mdpretty.exe (native Windows, GUI subsystem)
.\build.ps1 -Clean
.\build.ps1 -Console            # console subsystem for debugging

# Optional: build the Linux ELF (WSLg / X11) instead
.\build.ps1 -Target linux

# Point at AndoC wherever you keep it
.\build.ps1 -Andoc C:\tools\andoc\andoc.exe
```

The native build runs AndoC in one invocation over the app's sources and the shared `font.c`, `gfx.c` and `x11.c` units, producing a self-contained `./mdpretty.exe` that imports only Windows system DLLs. The optional Linux target compiles objects and links `./mdpretty` with AndoC's built-in linker and a sysroot. Inside WSL, `./build.sh` builds the Linux ELF (native `andoc` if present, else `build.ps1 -Target linux` through `powershell.exe`); `./build.sh windows` cross-compiles `mdpretty.exe` when a native `andoc` or PowerShell fallback is available.

`mdpretty.exe`, `mdpretty`, `build/` and `.sysroot/` are build artifacts ignored by git; the pinned AndoC lives in the repository-level [`../vendor/andoc/`](../vendor/andoc/README.md) directory. This folder is the `mdpretty/` project inside [prettysuite](../README.md).

### Run

```powershell
.\run.ps1                              # built-in welcome document
.\run.ps1 -File docs/demo.md           # the showcase document
.\run.ps1 -File C:\notes\todo.md -Theme dark
```

`run.ps1` starts `mdpretty.exe` directly; no WSL is involved. Or from inside WSL after building the Linux target:

```bash
./run.sh docs/demo.md
./mdpretty --help
```

The legacy WSLg launch is still available with `.\run.ps1 -Wsl` after `.\build.ps1 -Target linux`; WSLg then displays the Linux ELF's window.

### Offscreen rendering

No display is needed to produce a PNG — the exact same renderer paints into a memory canvas first:

```powershell
.\mdpretty.exe --render shot.png --width 1180 --height 820 docs\demo.md
.\mdpretty.exe --render dark.png --theme dark docs\demo.md
.\mdpretty.exe --render picker.png --picker docs docs\demo.md
```

On Linux/WSL, use `./mdpretty` in place of `.\mdpretty.exe`. A Windows forward-slash path, backslash path or relative path all work.

Options: `--theme light|dark`, `--zoom PERCENT`, `--width N`, `--height N`, `--scroll N`, `--picker DIR`, `--render OUT.png`, `--version`, `--help`.

## Using it

| Input | Action |
| :--- | :--- |
| `Ctrl+O` or **Open** button / file chip | Open the built-in file picker |
| `Ctrl+R`, `F5`, `R` or reload button | Reload the current file from disk |
| `T` or the theme button | Toggle light / dark theme |
| `Ctrl +` / `Ctrl -` | Zoom in / out (`Ctrl 0` resets to 100%) |
| Mouse wheel, `↑` `↓`, `J` `K` | Scroll (wheel scrolling eases smoothly) |
| `Space`, `Page Down`, `Shift+Space`, `Page Up` | Move by roughly one screen |
| `Home` / `End`, `g` / `G` | Jump to top / bottom |
| Click a TOC entry or an `#anchor` link | Glide to that heading |
| Drag the scrollbar thumb, or click its track | Scrub through the document |
| `Q` or `Ctrl+Q` | Quit (closing the window works too) |

**File picker:** `↑`/`↓` or hover to select, `Enter` or click to open, `Backspace` to go up a folder, `Esc` or click outside to close. It lists folders and Markdown-ish files (`.md`, `.markdown`, `.mdown`, `.mkd`, `.mdx`, `.txt`, `README`).

**Links:** `#fragment` links scroll to the matching heading. Relative links to other Markdown files open them in the viewer. Everything else is handed to `xdg-open`.

## Markdown support

Tested against the bundled `docs/demo.md` and the parser's 165-check suite:

- **Blocks:** ATX and Setext headings, paragraphs, fenced code (backtick or tilde, info string), indented code, blockquotes (nested, blank `>` lines), thematic breaks, bullet / ordered lists (with start numbers), task lists, nested lists, loose/tight lists, GFM tables with `:---` alignment, YAML-ish front matter (`title`, `author`, `date`).
- **Inline:** emphasis, strong, nested emphasis, strikethrough, code spans, inline links (balanced-paren and `<...>` destinations with optional titles), reference / collapsed / shortcut links, images, `<https://…>` and `<email>` autolinks, hard breaks (two spaces or `\`), soft breaks, backslash escapes, numeric entities and the full HTML4 named-entity set (253 names), inline HTML tags / comments stripped (`<br>` becomes a break).
- **Anchors:** GitHub-style heading slugs with `-1`, `-2` de-duplication; consumed by the table of contents and internal links.

**Not implemented:** HTML blocks (they are parsed as paragraph content with tags stripped), lazy continuation lines in blockquotes/lists, bare-URL autolinking, footnotes, math, task-list checkboxes that can be toggled, and remote image fetching. Only local images are decoded; `http(s)` images show a labelled placeholder card.

## Project layout

```text
mdpretty/
├── build.ps1 / build.sh      compile + link with AndoC
├── run.ps1 / run.sh          launch helpers
├── scripts/make-sysroot.sh   create .sysroot from the running Ubuntu/WSL system
├── LICENSE                   Apache License 2.0
├── NOTICE                    attribution (stb is shared via ../shared/prettyui/third_party)
├── src/
│   ├── md.h / md.c           arena-allocated Markdown parser → AST
│   ├── layout.h / layout.c   AST → display list (wrapping, tables, code highlighting, TOC, links)
│   └── app.c                 window chrome, sidebar, picker, scrolling, event loop, CLI
├── docs/                     demo document, illustrations, screenshots
└── tools/make_cover.py       dev helper that drew docs/cover.png (needs Python + Pillow)

Generated locally (ignored by git):
  mdpretty, build/, .sysroot/
```

The shared `font`, `gfx`, `x11`, `theme` and stb modules come from `../shared/prettyui/` (compiled directly into the app by the build scripts); AndoC comes from `../vendor/andoc/`. The sibling `../editpretty/` is the code editor in the same suite.

### How a frame gets made

1. **Parse** — `md_parse()` builds a compact AST in an arena.
2. **Lay out** — `layout_build()` turns it into a flat list of drawing operations (`OP_RECT`, `OP_TEXT`, `OP_IMAGE`) in card coordinates: wrapped inline runs, highlighted code lines, table cells sized from measured content, TOC entries, and link hit regions. Layout is rebuilt only on resize, zoom or theme change.
3. **Paint** — `app.c` composites the background, document card, sidebar and chrome into an RGBA canvas using signed-distance-field primitives and cached glyph bitmaps. The background gradient is cached as a separate canvas.
4. **Present** — `x11.c` converts the canvas to 32-bpp BGRX and streams it to the X server with chunked `PutImage` requests, then serves events from the socket.

### Fonts & bold

`stb_truetype` does not apply variable-font axes. On current Ubuntu packages `Ubuntu-R.ttf`, `Ubuntu-B.ttf`, `Ubuntu-RI.ttf` and `UbuntuMono-R.ttf` are symlinks to variable fonts whose default instance is Regular, so loading `Ubuntu-B.ttf` would silently give regular text. `font.c` therefore loads the Regular/Italic Ubuntu files for every weight and **synthesizes bold** with a subpixel horizontal dilation (which is why headings and `<strong>` look properly heavy). DejaVu Serif Bold and the DejaVu fallback fonts are real static bold files and are not emboldened. Missing glyphs fall back to DejaVu Sans / DejaVu Sans Mono, then to a drawn replacement box.

On native Windows, when the Ubuntu/DejaVu files are absent, `font.c` loads the Windows system fonts instead: Segoe UI (regular/bold/italic/bold-italic) for UI/body text, Consolas for code, Georgia for serif headings, with Arial/Courier/Times as the final fallback. Windows bold faces carry their own bold outlines (`real_bold` is read from the OS/2 weight), so they are not emboldened a second time. The layout adapts to their metrics; no fonts are bundled or redistributed.

### X11 notes

`x11.c` implements just the protocol it needs: setup/handshake (with an `~/.Xauthority` cookie retry), `CreateWindow`, `MapWindow`, atoms and properties, `WM_DELETE_WINDOW`, `WM_NORMAL_HINTS`, `PutImage`, keyboard-mapping lookup, cursor glyphs, and event decoding for keys, buttons, motion, leave, resize and client messages. Transport is the local Unix socket (`/tmp/.X11-unix/XN`); TCP and non-TrueColor visuals are not supported. Keysyms are looked up from the server's keyboard map using the Shift state, so the shortcuts work on remapped layouts.

## Verification notes

- Built with AndoC's `x86_64-windows-posix` target as a self-contained Windows `.exe` (BP/BX linked in) and also with the legacy Linux ELF flow. Native Windows checks: offscreen renders with Segoe UI/Georgia, forward-slash and backslash paths, and a live window opened through `run.ps1` (Win32 window title `mdpretty — demo.md`).
- Offscreen renders at multiple widths (560, 600, 1180 px), scroll positions, themes, zoom levels, error pages and picker overlays were inspected.
- The live window was exercised through synthetic X11 events from a second client: theme toggle, page scrolling, `Ctrl+O` picker, `T`/`Space`/arrow input, clicking a TOC entry and an in-document anchor, resizing to 860×700 and 560×720 (frames captured with `GetImage`), quitting with `Q`, and closing via `WM_DELETE_WINDOW`.
- Parser suite: 165 checks, ASan/UBSan clean, ~9 ms for a 230 KB document. Font wrapper: 6,303 checks including fallback and allocation-failure paths. Full-app offscreen runs passed under AddressSanitizer/UBSan.

Known limitations: the renderer supports the local X11 socket only (under native Windows that socket is answered in-process by BX's embedded X server; remote X servers are not used), no remote image fetching, and no live editing of the document. Native Windows fonts are the Windows system faces rather than the Ubuntu/DejaVu faces used on Linux, so text metrics differ slightly from the Linux screenshots.

## Third-party

- [`stb_truetype.h`](../shared/prettyui/third_party/stb_truetype.h), [`stb_image.h`](../shared/prettyui/third_party/stb_image.h), [`stb_image_write.h`](../shared/prettyui/third_party/stb_image_write.h) — Sean Barrett / stb contributors, dual public domain / MIT (see [`../shared/prettyui/third_party/LICENSE`](../shared/prettyui/third_party/LICENSE)). They are shared with the other prettysuite apps via `shared/prettyui/third_party/` and are not relicensed under Apache 2.0.
- **AndoC** is the compiler, assembler and linker used to build this project: [github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC). prettysuite vendors the unmodified AndoC 0.1.0 Windows compiler, headers and runtime libraries (including BP/BX) at [`../vendor/andoc/`](../vendor/andoc/README.md) (source commit `fefe362574531b808a81abfd31a05ea9e211bfc1`; `vendor/andoc/` is also an upstream Git checkout for pulling updates). It is required to build mdpretty and is distributed under the AndoC License, version 1.0 (source-available; see `vendor/andoc/LICENSE`), not under mdpretty's Apache-2.0 license. mdpretty is **Compiled with AndoC**, as required by that license's credit condition.
- Fonts are loaded at runtime from the Windows system Fonts folder on native Windows, or from the system's Ubuntu and DejaVu packages on Linux; no font files are redistributed.

## License

Copyright 2026 balrogbob.

The source code, documentation and bundled assets in this repository are licensed under the **Apache License, Version 2.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE). The shared `../shared/prettyui/third_party/stb_*.h` headers remain under their own public-domain / MIT terms (see [`../shared/prettyui/third_party/LICENSE`](../shared/prettyui/third_party/LICENSE)). mdpretty is compiled with AndoC; see `LICENSE`'s *Compiled with AndoC* notice and [`../vendor/andoc/README.md`](../vendor/andoc/README.md).
