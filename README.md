# prettysuite

**Tiny, toolkit-free desktop apps for Markdown, code and archives.** Three pure-C programs that draw every pixel themselves and link only against `libc`/`libm` — plus a pinned compiler so they can build C projects without a terminal full of setup.

| [mdpretty](mdpretty/) | [editpretty](editpretty/) | [shrinkpretty](shrinkpretty/) |
| :---: | :---: | :---: |
| ![mdpretty in the light theme](mdpretty/docs/screenshot-light.png) | ![editpretty editing and compiling a C file](editpretty/docs/screenshot-editor.png) | ![shrinkpretty browsing an archive with a source preview](shrinkpretty/docs/screenshot-browse.png) |
| A calm, typographic Markdown viewer: serif headings, syntax-highlighted code, local images, TOC, themes, picker, zoom. | A small code editor: syntax highlighting for 16 languages, undo/redo, auto-indent, a file picker, a built-in AndoC **Compile** button, and the mdpretty Markdown preview. | A small archive manager: browse ZIP, TAR, TAR.GZ and gzip archives, preview text and images, extract all or marked entries, and create ZIP/TAR/TAR.GZ archives — archive and DEFLATE code written from scratch. |

All three apps run as 64-bit Linux ELFs under WSLg and speak the X11 wire protocol directly (no `libX11`, no GTK/Qt/SDL, no browser engine).

## Repository layout

```text
prettysuite/
├── mdpretty/          Markdown viewer (see mdpretty/README.md)
├── editpretty/        code editor + compiler front end (see editpretty/README.md)
├── shrinkpretty/      archive manager (see shrinkpretty/README.md)
├── vendor/
│   └── andoc/         pinned AndoC 0.1.0 Windows x86_64 build + include/ + lib/
├── README.md          this overview
├── ROADMAP.md         suite plan, shared architecture and backlog
├── LICENSE            Apache License 2.0 (all three apps)
└── NOTICE             attribution, including the vendored AndoC
```

`mdpretty/`, `editpretty/` and `shrinkpretty/` are standalone projects; each has its own `src/`, `build.ps1`, `build.sh`, `run.ps1`, `run.sh`, `third_party/`, `docs/`, `LICENSE` and `NOTICE`. The shared bits live at the top level:

- `vendor/andoc/` — a **pinned** AndoC Windows build. See [`vendor/andoc/PIN`](vendor/andoc/PIN) for the upstream commit, version (`andoc (AndoC) 0.1.0`), artifact description and the reason it is bundled. `SHA256SUMS` pins every file; verify with `cd vendor/andoc && sha256sum -c SHA256SUMS`.
- `.sysroot/` — *not tracked*. The first Windows-AndoC build creates it from your Ubuntu WSL's headers, CRT objects, glibc and libm. All three projects automatically reuse `../.sysroot/` when it exists. Building from WSL with a native `andoc` on `PATH` does not need a sysroot.

## Quick start

Requirements: Windows 10/11 with WSLg and an x86_64 Ubuntu (or similar) WSL distro; Ubuntu/DejaVu fonts under `/usr/share/fonts/truetype/` at runtime. No separate AndoC download is needed — it is vendored.

From PowerShell:

```powershell
cd prettysuite\mdpretty
.\build.ps1 -Clean              # uses ..\vendor\andoc\andoc.exe
.\run.ps1                       # optional: .\run.ps1 -File docs\demo.md

cd ..\editpretty
.\build.ps1 -Clean
.\run.ps1                       # opens examples\hello.c; press F9 to compile

cd ..\shrinkpretty
.\build.ps1 -Clean
.\run.ps1                       # opens examples\sample.zip
```

From WSL:

```bash
cd /mnt/f/prettysuite/mdpretty && ./run.sh docs/demo.md
cd /mnt/f/prettysuite/editpretty && ./run.sh examples/hello.c
cd /mnt/f/prettysuite/shrinkpretty && ./run.sh examples/sample.zip
```

`build.sh` inside WSL uses a native `andoc` on `PATH` if present, otherwise delegates to `build.ps1` via `powershell.exe`. Each project's README covers its controls, architecture, tests and limitations in detail; `editpretty` also has a [feature tour](editpretty/docs/tour.md).

## Roadmap

**[ROADMAP.md](ROADMAP.md)** is the durable todo list and design plan for the suite. The next app is **paintpretty** (paint program with RGBA transparency and animated GIF support). The plan also covers a shared `prettyui` library, cross-app Open with/recent files, one testing pattern, start-menu shortcuts, a BusyBox-style `prettybox` CLI for scripting utilities, a `tablepretty` table/spreadsheet app, small office apps (`docpretty`, `slidepretty`), and growing editpretty into a light IDE workbench around the smaller pretty apps. The aim is a focused, pure-C set of tools that covers ordinary work without video/Photoshop-scale programs.

## AndoC, pinned

- **Vendored:** `vendor/andoc/andoc.exe` (Windows x86_64) plus AndoC's `include/`, `lib/` and `README.md`.
- **Version:** `andoc (AndoC) 0.1.0`.
- **Source pin:** upstream [`balrogbob/AndoC`](https://github.com/balrogbob/AndoC) commit `226742547c4f192949806aaef70dd83902b9ae8f` (*"CI: build the compiler for Linux, macOS and Windows on x86_64 and arm64"*). The README shipped in this package matches that commit's README (git blob `a926efc57e2a20d7d5da2c11ba357e8d79fac220`).
- **Verify:** `cd vendor/andoc && sha256sum -c SHA256SUMS` — the main binary is `D5CAB16882C74079742BFA091FB6FE1981DC572872B7149F703A0A4942C9873D`.
- **Override:** `-Andoc <path>` or the `ANDOC` / `EDITPRETTY_ANDOC` environment variables. `mdpretty/build.ps1`, `editpretty/build.ps1` and `shrinkpretty/build.ps1` find `../vendor/andoc/andoc.exe` automatically; `editpretty` also finds it at runtime for its F9 compiles and falls back to other placements or `PATH`.

**License note:** upstream AndoC has no `LICENSE` file at the pinned commit. It is included here by the prettysuite author (the upstream owner) as the build tool for these projects and is not relicensed under prettysuite's Apache-2.0 license. See [`vendor/andoc/PIN`](vendor/andoc/PIN). If you distribute AndoC by itself, add a license upstream first.

## Testing

The projects were developed and exercised on Windows 11 + WSLg:

- **mdpretty:** rendering at many window sizes and both themes, scrolling, table of contents, picker, zoom, links, image loading, and live WSLg sessions; parser/font/layout unit and leak checks.
- **editpretty:** editor unit tests (editing, movement, indentation, undo/redo, save/load), offscreen render checks for success/error/picker/preview, live WSLg sessions driven by synthetic X11 input (compile + run, Save As flow, unsaved-changes dialog, resizing), ASan/UBSan offscreen runs, and clipboard copy/paste verified both ways against the Windows clipboard, including Unicode.
- **shrinkpretty:** the from-scratch archive engine (ZIP Store/Deflate, TAR USTAR/GNU/PAX, TAR.GZ, single-file GZIP, ZIP64 metadata, data descriptors, CP437/UTF-8 names) and its DEFLATE/gzip code were round-tripped against Python's `zipfile`, `tarfile`, `gzip` and `zlib`; GUI flows were driven with synthetic X11 input (extract all, extract marked, create ZIP and TAR.GZ via the picker and Save As prompt, mouse-clicking Open, invalid-extension retry), with ASan/UBSan runs and a fresh-clone build. Archive and UI screenshots are in `shrinkpretty/docs/`.
- Automated live sessions use `EDITPRETTY_TEST_SYNTHETIC_ONLY=1` (editpretty) or `SHRINKPRETTY_TEST_SYNTHETIC_ONLY=1` (shrinkpretty), which ignore real keyboard/mouse input so stray keypresses cannot contaminate a test.

## License and credits

- `mdpretty`, `editpretty` and `shrinkpretty` — Copyright 2026 balrogbob, **Apache License 2.0** ([LICENSE](LICENSE)).
- `stb_truetype.h`, `stb_image.h`, `stb_image_write.h` in each project's `third_party/` — public domain / MIT (Sean Barrett and contributors); see the project `NOTICE` and `third_party/LICENSE`. shrinkpretty's archive engine, DEFLATE implementation and CRC-32 are original code and link no zlib, libarchive or minizip.
- **AndoC** — Copyright 2026 balrogbob, vendored under [`vendor/andoc/`](vendor/andoc/); no separate license file upstream at the pinned commit (see [`vendor/andoc/PIN`](vendor/andoc/PIN)).
- Fonts are loaded at runtime from the system's Ubuntu and DejaVu packages; none are redistributed.
