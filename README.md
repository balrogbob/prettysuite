# prettysuite

**Tiny, toolkit-free desktop apps and a command-line toolbox for Markdown, code, archives, painting, files, diffs, hex, search, disk usage, tables and scripting.** Eleven pure-C programs that draw or write every byte themselves — ten desktop apps plus the `prettybox` multi-call CLI — and a pinned compiler so they can build C projects without a terminal full of setup.

The ten desktop apps run **natively on Windows** as self-contained GUI `.exe` files using AndoC's `x86_64-windows-posix` target, which links the BP (Balrog POSIX) layer and BX (Balrog X server) into each program. No WSL is needed, and there is no separate X server to install. `prettybox.exe` is the native Windows **console** executable (BP only, no BX/GUI). All eleven still build as 64-bit Linux ELFs; the desktop apps speak the X11 wire protocol directly (no `libX11`, no GTK/Qt/SDL, no browser engine) for WSLg or a real X server, while `prettybox` needs only libc/libm.

| [mdpretty](mdpretty/) | [editpretty](editpretty/) | [shrinkpretty](shrinkpretty/) | [paintpretty](paintpretty/) | [filepretty](filepretty/) | [diffpretty](diffpretty/) | [hexpretty](hexpretty/) | [searchpretty](searchpretty/) | [dupretty](dupretty/) | [tablepretty](tablepretty/) |
| :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| ![mdpretty in the light theme](mdpretty/docs/screenshot-light.png) | ![editpretty editing and compiling a C file](editpretty/docs/screenshot-editor.png) | ![shrinkpretty browsing an archive with a source preview](shrinkpretty/docs/screenshot-browse.png) | ![paintpretty editing a transparent sunset illustration](paintpretty/docs/screenshot-paint.png) | ![filepretty with two folder panes, an image preview and a frame strip](filepretty/docs/screenshot-files.png) | ![diffpretty showing a side-by-side C file comparison with word highlights](diffpretty/docs/screenshot-side.png) | ![hexpretty showing a hex and ASCII dump with annotations and an inspector](hexpretty/docs/screenshot-hex.png) | ![searchpretty showing live search results and a context preview](searchpretty/docs/screenshot-search.png) | ![dupretty showing a colored treemap of a sample folder](dupretty/docs/screenshot-treemap.png) | ![tablepretty showing a CSV table with a filter bar, toolbar and Inspector](tablepretty/docs/screenshot-table.png) |
| A calm, typographic Markdown viewer: serif headings, syntax-highlighted code, local images, TOC, themes, picker, zoom. | A small code editor: syntax highlighting for 16 languages, undo/redo, auto-indent, a file picker, a built-in AndoC **Compile** button, and the mdpretty Markdown preview. | A small archive manager: browse ZIP, TAR, TAR.GZ and gzip archives, preview text and images, extract all or marked entries, and create ZIP/TAR/TAR.GZ archives — archive and DEFLATE code written from scratch. | A small paint program: RGBA transparency with a checkerboard canvas, brush/fill/shape/text/selection/crop tools, undo/redo, and a from-scratch animated GIF codec with a frame strip and playback. | A dual-pane file manager: independent pane histories, recent locations, marks, path/filter prompts, image/text/binary preview, and a chunked copy/move/delete job engine with progress, overwrite checks and chmod confirmation. | A side-by-side/unified diff and line-level merge tool with word highlights, next/previous change, ignore-whitespace, safe saving and recursive folder comparison — diff and directory engines written from scratch. | A read-only-by-default hex viewer/editor: hex + ASCII rows, byte patching with undo/redo, goto, hex/quoted-text search, in-memory annotations and an endianness Inspector. | A live content-search tool: text/glob/regex queries, file/size/date filters, highlighted result excerpts, ±6-line context preview, and open-in-editpretty at the matched line. | A disk-usage explorer: progressive folder scan, squarified treemap, two-ring sunburst, largest-file list, folder drill-down with an Inspector and confirmed symlink-safe recursive delete. | Table and spreadsheet faces: CSV/TSV/DSV viewer/transformer with virtualized grid, filter, numeric-aware sort, column transforms and join; plus a `.ptable` spreadsheet workbook with editable variable-size grid, formula bar, sheets, formats, formulas and undo/redo. |

**Command line:** [`prettybox/`](prettybox/README.md) is a single multi-call executable (50 modes, plus `prettybox MODE` / `--mode MODE` / alias names such as `wc`, `prettywc`). It implements the roadmap v1 scripting toolbox from scratch: text/stream filters, base32/base64, MD5/SHA-1/SHA-256/SHA-512, od/hexdump/xxd, `test`/`expr`, path/canonical helpers, `env`/`date`/`mktemp`/`uname`/`id`, and safe `chmod`/`chown`/`mkdir`/`rm`/`cp`/`mv`/`ln`. See [`prettybox/README.md`](prettybox/README.md) for the full mode table, examples and test log.

**Table + spreadsheet faces:** [`tablepretty/`](tablepretty/README.md) ships both faces of the roadmap app. **Table mode** (CSV/TSV/DSV): virtualized grid, live filter/search with highlights, numeric-aware sort, column selection, Unique/Keep/Delete/Join, copy/paste column, undo/redo and an Inspector. **Spreadsheet mode** (`--sheet` or `.ptable`): editable multi-sheet workbook grid with variable column widths/row heights, formula bar, toolbar insert/delete row+column, General/Text/Number/Date formats, row/column resize dragging, TSV range copy/paste, sheet add/rename/delete, 24-snapshot undo/redo and dirty guard, `.ptable` storage plus CSV/TSV/PSV import/export, and formulas/recalculation (arithmetic, comparisons, refs/ranges, `SUM`/`AVERAGE`/`MIN`/`MAX`/`COUNT`/`IF`, cycles). Engine and UI are original code; tests cover engine, both GUI faces, ASan/UBSan and native/Linux builds. `.xlsx` remains the next tablepretty item.

## Repository layout

```text
prettysuite/
├── mdpretty/           Markdown viewer (see mdpretty/README.md)
├── editpretty/         code editor + compiler front end (see editpretty/README.md)
├── shrinkpretty/       archive manager (see shrinkpretty/README.md)
├── paintpretty/        paint program with transparency and animated GIFs (see paintpretty/README.md)
├── filepretty/         dual-pane file manager with preview and file jobs (see filepretty/README.md)
├── diffpretty/         side-by-side/unified diff, merge and folder compare (see diffpretty/README.md)
├── hexpretty/          hex/ASCII viewer/editor, byte-patch undo, search, inspector, annotations (see hexpretty/README.md)
├── searchpretty/       live text/glob/regex content search with filters and context preview (see searchpretty/README.md)
├── dupretty/           disk-usage explorer: treemap, sunburst, largest files, drill-down, safe delete (see dupretty/README.md)
├── tablepretty/        table viewer/transformer + spreadsheet workbook: DSV/grid/filter/sort/transforms + formulas/.ptable (see tablepretty/README.md)
├── prettybox/          multi-call CLI toolbox: text/stream filters, codecs, hashes, dumps, paths, file ops (see prettybox/README.md)
├── shared/
│   ├── prettyui/       shared renderer, fonts, raw X11, themes, app shell + modals, stb third_party
│   └── prettycore/     shared buffers, paths, files, formatting and UTF-8 helpers
├── vendor/
│   └── andoc/          pinned AndoC 0.1.0 (Windows host) + headers + BP/BX libs + LICENSE
├── README.md           this overview
├── ROADMAP.md          suite plan, shared architecture and backlog
├── LICENSE             Apache License 2.0 (all eleven projects)
└── NOTICE              attribution, including the vendored AndoC
```

`mdpretty/`, `editpretty/`, `shrinkpretty/`, `paintpretty/`, `filepretty/`, `diffpretty/`, `hexpretty/`, `searchpretty/`, `dupretty/`, `tablepretty/` and `prettybox/` are standalone projects; each has its own `src/`, `build.ps1`, `build.sh`, `run.ps1`, `run.sh`, `LICENSE` and `NOTICE` (the desktop apps also ship `docs/`). Code shared by the suite lives in `shared/` (see [`shared/README.md`](shared/README.md)):

- [`shared/prettyui/`](shared/prettyui/README.md) — original Apache-2.0 UI stack: software renderer, TrueType font layer, raw X11 client with clipboard, themes, a reusable app shell with top/status bars and prompt/confirm/file-picker modals, plus the vendored stb headers in `third_party/`. mdpretty, editpretty and shrinkpretty are migrated to the shared `font`, `gfx`, `x11`, `theme` and stb modules; paintpretty is the first app built on the full `pui` shell and coherent module set, and filepretty/diffpretty/hexpretty/searchpretty/dupretty/tablepretty follow the same pattern (tablepretty also uses the shared prompt Delete-key handling).
- [`shared/prettycore/`](shared/prettycore/README.md) — original Apache-2.0 non-UI helpers (`PcBuf`, paths, file I/O, formatting, UTF-8) used by `prettyui` and apps; paintpretty, filepretty, diffpretty, hexpretty, searchpretty, dupretty and tablepretty link `pc.c` for atomic saves, path handling, formatting and timing, and the CLI `prettybox` links `pc.c` for buffers, parsing, UTF-8 and timing (no `prettyui` GUI modules).

The other shared pieces live at the top level:

- `vendor/andoc/` — a **pinned** AndoC Windows build. See [`vendor/andoc/PIN`](vendor/andoc/PIN) for the upstream commit, version (`andoc (AndoC) 0.1.0`), artifact contents and the reason it is bundled. The package includes the BP (Balrog POSIX) runtime and BX X server for `x86_64-windows-posix`, plus AndoC's own [`LICENSE`](vendor/andoc/LICENSE). `SHA256SUMS` pins every file; verify with `cd vendor/andoc && sha256sum -c SHA256SUMS`.
- `.sysroot/` — *not tracked*. Only needed for the optional Linux ELF build driven from Windows (`build.ps1 -Target linux`). The default native Windows build (`build.ps1`) needs no sysroot and no WSL. The Linux build can create `.sysroot/` from Ubuntu WSL; all eleven projects automatically reuse `../.sysroot/` when it exists.

## Quick start

Requirements: Windows 10/11 x86_64. **No WSL and no X server are needed.** The apps use the Windows system fonts (Segoe UI, Consolas and Georgia; classic Arial/Courier/Times as fallback). No separate AndoC download is needed — it is vendored.

From PowerShell:

```powershell
cd prettysuite\mdpretty
.\build.ps1 -Clean              # uses ..\vendor\andoc\andoc.exe -> mdpretty.exe
.\run.ps1                       # optional: .\run.ps1 -File docs\demo.md

cd ..\editpretty
.\build.ps1 -Clean              # -> editpretty.exe
.\run.ps1                       # opens examples\hello.c; press F9 to compile to hello.exe

cd ..\shrinkpretty
.\build.ps1 -Clean              # -> shrinkpretty.exe
.\run.ps1                       # opens examples/sample.zip

cd ..\paintpretty
.\build.ps1 -Clean              # -> paintpretty.exe
.\run.ps1                       # blank transparent canvas; or -File examples\sunset.png

cd ..\filepretty
.\build.ps1 -Clean              # -> filepretty.exe
.\run.ps1                       # left: examples/, right: home folder; try F5/F6 with the sample files

cd ..\diffpretty
.\build.ps1 -Clean              # -> diffpretty.exe
.\run.ps1                       # compares examples\left.c and examples\right.c
.\run.ps1 -Left examples\dir-a -Right examples\dir-b

cd ..\hexpretty
.\build.ps1 -Clean              # -> hexpretty.exe
.\run.ps1                       # opens examples\sample.bin (read-only; Ctrl+E edits)
.\run.ps1 -Goto 0x40 -Annotate "0x40:ASCII sample text starts here"

cd ..\searchpretty
.\build.ps1 -Clean              # -> searchpretty.exe
.\run.ps1                       # queries "parse" in *.c;*.h under examples\project
.\run.ps1 -Mode regex -Query "parse_[a-z]+"

cd ..\dupretty
.\build.ps1 -Clean              # -> dupretty.exe
.\run.ps1                       # scans examples\sample in Treemap view
.\run.ps1 -View sunburst -Theme dark

cd ..\tablepretty
.\build.ps1 -Clean              # -> tablepretty.exe
.\run.ps1                       # opens examples\sample.csv (table mode)
.\run.ps1 -Theme dark

cd ..\prettybox
.\build.ps1 -Clean              # -> prettybox.exe (console, BP only; no BX/X11)
.\run.ps1 --version
.\run.ps1 --list
.\run.ps1 sha256sum .\README.md
.\run.ps1 sort -nr .\README.md
```

`build.ps1` defaults to the native Windows target (single AndoC invocation, no sysroot). The desktop apps default to the GUI subsystem (`-Console` builds a console-subsystem debug `.exe`); `prettybox` is always a native console executable. Use `.\build.ps1 -Target linux` to build a Linux ELF (desktop apps launch with `.\run.ps1 -Wsl` on WSLg; run `prettybox` directly under WSL/Linux). If you do want Linux/WSL:

```bash
cd /mnt/f/prettysuite/mdpretty && ./build.sh && ./run.sh docs/demo.md
cd /mnt/f/prettysuite/editpretty && ./build.sh && ./run.sh examples/hello.c
cd /mnt/f/prettysuite/shrinkpretty && ./build.sh && ./run.sh examples/sample.zip
cd /mnt/f/prettysuite/paintpretty && ./build.sh && ./run.sh examples/bounce.gif
cd /mnt/f/prettysuite/filepretty && ./build.sh && ./run.sh --left examples --right ../paintpretty/examples --select notes.txt
cd /mnt/f/prettysuite/diffpretty && ./build.sh && ./run.sh examples/left.c examples/right.c
cd /mnt/f/prettysuite/hexpretty && ./build.sh && ./run.sh examples/sample.bin
cd /mnt/f/prettysuite/searchpretty && ./build.sh && ./run.sh
cd /mnt/f/prettysuite/dupretty && ./build.sh && ./run.sh
cd /mnt/f/prettysuite/tablepretty && ./build.sh && ./run.sh
cd /mnt/f/prettysuite/prettybox && ./build.sh && ./run.sh --list
```

`build.sh` defaults to the Linux ELF; `./build.sh windows` cross-compiles a Windows `.exe` when a native `andoc` (or PowerShell fallback) is available. On native Windows, `editpretty`'s Compile button also uses the Windows-posix target and produces a `.exe` next to the source. Each project's README covers its controls, architecture, tests and limitations in detail; `editpretty` also has a [feature tour](editpretty/docs/tour.md).

## Roadmap

**[ROADMAP.md](ROADMAP.md)** is the durable todo list and design plan for the suite. The shared `prettyui`/`prettycore` libraries, the desktop utility set — **paintpretty**, **filepretty**, **diffpretty**, **hexpretty**, **searchpretty**, **dupretty** — **tablepretty** (table mode and spreadsheet face), and **prettybox v1** (the multi-call CLI toolbox) are now implemented. Remaining work includes `.xlsx` for tablepretty, `prettybox` v2 modes (`grep`, `sed`, `awk`, `find`, `xargs`, `diff`/`cmp`, archive/gzip/zip, `stat`/`du`/`df`), `sedpretty`, `logpretty`, `checksumpretty`, `toppretty`, the shared testing toolkit/conventions/cross-app Open with/recent files, high-DPI/partial-redraw/clipboard-INCR work, small office apps (`docpretty`, `slidepretty`), `prettyhub`, and growing editpretty into a light IDE workbench around the smaller pretty apps. The aim is a focused, pure-C set of tools that covers ordinary work without video/Photoshop-scale programs.

## AndoC, pinned

- **Vendored:** `vendor/andoc/andoc.exe` (Windows x86_64) plus AndoC's `include/`, `lib/`, `LICENSE` and `README.md`. The runtime library includes BP (Balrog POSIX) and BX for `--target=x86_64-windows-posix`.
- **Version:** `andoc (AndoC) 0.1.0` (binary SHA-256 `77c8c9a0a0872a2ca6bf62365d61da822c06aa459ce5484640ff11f8e27f9c70`).
- **Source pin:** upstream [`balrogbob/AndoC`](https://github.com/balrogbob/AndoC) commit `3717d7dab922711ebd0a9b70f5953c1bce19a981` (*"docs/BX.md: measured PutImage range"*, PR #12), built by the "Build compiler" workflow run `50727402642`. PR #12 merged into upstream main at `9ba4d4fdd83aa691a5a29416a23063496a877af1`; main has since merged unrelated arm64/fuzz work.
- **Verify:** `cd vendor/andoc && sha256sum -c SHA256SUMS`.
- **Override:** `-Andoc <path>` or the `ANDOC` / `MDPRETTY_ANDOC` / `EDITPRETTY_ANDOC` / `PAINTPRETTY_ANDOC` / `FILEPRETTY_ANDOC` / `DIFFPRETTY_ANDOC` / `HEXPRETTY_ANDOC` / `SEARCHPRETTY_ANDOC` / `DUPRETTY_ANDOC` / `TABLEPRETTY_ANDOC` / `PRETTYBOX_ANDOC` environment variables. All eleven `build.ps1` scripts find `../vendor/andoc/andoc.exe` automatically; `editpretty` also finds it at runtime for its F9 compiles and falls back to other placements or `PATH`.

**License note:** AndoC is Copyright 2026 Joshua Richards (GitHub: balrogbob) and is distributed under the **AndoC License, version 1.0** — see [`vendor/andoc/LICENSE`](vendor/andoc/LICENSE). That is a **source-available** license, not an OSI open-source license; it restricts distribution of modified AndoC versions but permits redistributing unmodified compiled binaries, runtime components and headers with the LICENSE file. The license requires compiled output to carry the credit **"Compiled with AndoC"**, which prettysuite's LICENSE/NOTICE/docs provide. Prettysuite's own code remains Apache-2.0 and is not relicensed. See [`vendor/andoc/PIN`](vendor/andoc/PIN).

## Testing

The projects were developed and exercised on Windows 11, first under WSLg and then as native Windows executables with AndoC's BP/BX layers:

- **Native Windows (no WSL):** all eleven `.exe` files build with their default `build.ps1` (ten GUI apps plus the `prettybox.exe` console binary, BP only); offscreen renders of mdpretty, editpretty, shrinkpretty, paintpretty, filepretty, diffpretty, hexpretty, searchpretty, dupretty and tablepretty run and are pixel-readable; mdpretty accepts Windows forward-slash, backslash and relative paths; shrinkpretty's `--list`, `--extract` and `--create` were exercised with native/backslash paths and extracted files match; editpretty's headless `--compile` flow built `examples/hello.exe` with the windows-posix target and the resulting program ran; editpretty `--line N` opens a file at that line (rendered and verified; Markdown files switch to source view; invalid values exit 2); paintpretty launches and closes a real native window and writes light/dark renders with Windows system fonts; filepretty launches a real native window (title checked), renders image/text previews in both themes, and its fileops/preview engine passed a native console harness exercising recursive copy/move/delete, rename, listing and previews on `F:` paths; diffpretty launches a real native window (title checked), renders side-by-side/unified/folder views in light/dark themes, and its diff/dircmp engine passed a native console harness covering merge/save and folder comparison on `F:` paths; hexpretty launches and closes a real native window (title checked), renders annotated light/dark and empty-file views, and rejects missing/folder paths; searchpretty launches and closes a real native window (title checked), renders light/dark-regex/empty views, and rejects bad modes, missing folders and invalid filters; dupretty launches and closes a real native window (title checked), renders treemap/sunburst/largest views, rejects bad views/widths and missing folders, and its scan/delete engine passed a native console harness on `F:` paths; tablepretty launches a real native window in both table and spreadsheet faces, renders table light/dark/minimum-size/empty/no-file/headerless-TSV/pipe/semicolon/BOM/quoted views and spreadsheet light/dark/min/new/empty/CSV-import views (including `.ptable` auto-detection and `--sheet`/`--mode`), rejects bad options/paths, passes a 24-check native table CLI/render suite, a 20-check native spreadsheet CLI/render suite, a 23-check native table engine harness on `F:` paths (DSV roundtrips, sort, filter, unique, keep/delete, join, paste) and a 36-check native spreadsheet engine harness (workbook/sheets, formulas, formats, row/column edits, TSV ranges, PTABLE/CSV/TSV roundtrips); prettybox.exe passed a 165-check native console suite (aliases prettywc.exe/wc.exe, stdin parity with the Linux build for text filters/codecs/hashes/dumps/test/expr, file hashing/checking/dumps, `F:` drive path realpath/readlink/mktemp/cp/mv/rm/ln/chmod/chown/mkdir/test/pwd plus sysname/id/whoami/date/env/printenv); all GUI windows open from `run.ps1` (checked via their Win32 window titles) and prettybox runs via `run.ps1` forwarding arguments. Native fonts fall back to the Windows system fonts (Segoe UI/Consolas/Georgia) when Ubuntu/DejaVu are absent.
- **mdpretty:** rendering at many window sizes and both themes, scrolling, table of contents, picker, zoom, links, image loading, and live WSLg sessions; parser/font/layout unit and leak checks.
- **editpretty:** editor unit tests (editing, movement, indentation, undo/redo, save/load), offscreen render checks for success/error/picker/preview, live WSLg sessions driven by synthetic X11 input (compile + run, Save As flow, unsaved-changes dialog, resizing), ASan/UBSan offscreen runs, and clipboard copy/paste verified both ways against the Windows clipboard, including Unicode. `--line N` (added for searchpretty) was verified with native/Linux offscreen renders, Markdown source-view switching and invalid-value rejection.
- **shrinkpretty:** the from-scratch archive engine (ZIP Store/Deflate, TAR USTAR/GNU/PAX, TAR.GZ, single-file GZIP, ZIP64 metadata, data descriptors, CP437/UTF-8 names) and its DEFLATE/gzip code were round-tripped against Python's `zipfile`, `tarfile`, `gzip` and `zlib`; GUI flows were driven with synthetic X11 input (extract all, extract marked, create ZIP and TAR.GZ via the picker and Save As prompt, mouse-clicking Open, invalid-extension retry), with ASan/UBSan runs and a fresh-clone build. Archive and UI screenshots are in `shrinkpretty/docs/`.
- **paintpretty:** from-scratch GIF LZW/quantisation/disposal/loop codec tests (including cross-checks against `stb_image` and system GIFs), document model/undo tests (PNG RGBA, flattened PNG, exact GIF round trips, animated GIF delays/loop/frames, crop/scale/frame operations), pixel-operation tests and malformed-input handling; synthetic-WSLg sessions verified colour prompts, brush/eraser strokes, undo/redo, Save As to GIF, line/rect/ellipse/text/fill, resize, crop, rotate 90 and flip H by inspecting saved files; ASan/UBSan runs of unit tests and offscreen renders; native Windows build, `--version`, window launch and offscreen light/dark renders. Screenshots and examples are in `paintpretty/docs/` and `paintpretty/examples/`.
- **filepretty:** file-operation engine unit tests (folder listing/sorting/hidden/meta, direct helpers, recursive copy with a tiny step budget, move/delete/overwrite, same-path and collision cases, error paths), preview loader tests (text, binary, 128 KB truncation, PNG image, folder, corrupt image, missing file), two synthetic-WSLg GUI scenarios covering copy/move of folders/files, overwrite confirmation, marks/filter, new folder/file, rename, chmod confirmation, delete, typing/double-click navigation, path prompt, history and recent-locations popup, plus a native Windows console harness for the same fileops/preview engine, ASan/UBSan unit and offscreen render runs, native build/window launch and light/dark renders. Screenshots and examples are in `filepretty/docs/` and `filepretty/examples/`.
- **diffpretty:** diff engine unit tests (identical, single/multi-block changes, word spans, insert/delete/empty files, ignore whitespace, trailing-newline preservation, CRLF normalisation, binary detection/first difference/refusal, fallback for a 2300-line total rewrite, both merge directions to identical files), directory-comparison unit tests (recursive changed/only-left/only-right/type-conflict/identical trees, sorted paths, swap/error cases), synthetic-WSLg GUI sessions for F5/F6 merges and saving, dirty-guard confirmation/cancel/exit, view/whitespace toggles and folder-detail merge/back, a native Windows console harness for merge/atomic-save/folder compare on `F:` paths, ASan/UBSan unit and render runs, and native build/window/render checks. Screenshots and examples are in `diffpretty/docs/` and `diffpretty/examples/`.
- **hexpretty:** helper unit tests for offset/pattern parsing (hex, separators, `0x` prefixes, quoted text, caps and invalid inputs), annotation sorting/update/remove and trimming, the byte-edit stack (same-value no-op, redo truncation after undo, 4096-entry cap), and binary/empty/missing/directory file loads; synthetic-WSLg sessions covering read-only vs edit mode, nibble patching, undo/redo, goto (hex and decimal), save, dirty guards on revert/close, revert reloading an external change, hex search + F3 second match, annotation prompt add/replace, and mouse click on the offset gutter; native build/window/render/error checks and ASan/UBSan runs of the helper suite and renders. Screenshots and examples are in `hexpretty/docs/` and `hexpretty/examples/`.
- **searchpretty:** search-engine unit tests for glob matching, regex compilation/matching (anchors, classes, escapes, groups/alternation, greedy quantifiers/backtracking, UTF-8 literals, invalid patterns, nullable repeats, catastrophic step budget), size/date filter parsers, display snippets and an end-to-end walker fixture (case, file globs, size/age/date filters, glob/regex modes, CRLF, tabs, binary/too-large/symlink/VCS skipping); cap tests for result and file limits; ASan/UBSan runs of the engine/cap suites; synthetic-WSLg sessions covering live typing and delays, keyboard navigation, filter prompts (Files/Size/Date/Reset), mode/Case toggles, mouse selection/double-click, folder picker open/cancel, and spawning both a fake editor and the real `editpretty --line` Linux ELF; native build/render/window/error checks and Linux ELF build. Screenshots and examples are in `searchpretty/docs/` and `searchpretty/examples/`.
- **dupretty:** scanner/aggregation unit tests (file/folder totals, symlink/FIFO skipping, deterministic size/rel ordering, progressive multi-step scans, empty files/dirs, missing-root errors), cap tests (node and depth limits), and safe-delete tests (recursive delete counts, symlink-not-followed safety, refusal of root/`..`/absolute/missing paths); ASan/UBSan engine/cap suites; synthetic-WSLg sessions for keyboard navigation, treemap/sunburst/largest view switching, drill-down/up, confirmed/cancelled file and folder deletion, rescan keys, folder picker cancel, wheel, and hit-tested double-click in both the treemap and sunburst plus Largest-row reveal; native console harness for scan/delete on `F:` paths; native build/render/window/error checks; ASan/UBSan app renders; Linux ELF build. Screenshots and examples are in `dupretty/docs/` and `dupretty/examples/`.
- **tablepretty (table mode + spreadsheet face):** 65-check table engine suite (quoted/embedded delimiters/newlines, escapes, BOM+CRLF+blank lines, ragged padding, empty/header-only/error inputs, delimiter detection, CSV/TSV serialization and file roundtrips, clone, numeric-aware stable sort with blanks last, scoped filter matching, whole-row and per-column unique, keep/delete, inner join with header matching and unique names, paste-column overwrite/append), passing under gcc and ASan/UBSan; a 34-check synthetic-WSLg table GUI suite covering double-click header sort, undo/redo, live filter and copy, Escape clear, toolbar Delete/Keep column, column copy, clipboard paste, Join prompt, Save As prompt and `.tsv` delimiter export, unsaved-change quit guard, unique, arrow/Home/End/Ctrl+End/Ctrl+Home navigation, Ctrl+Space column selection/copy, and wheel/Shift+wheel scrolling; all table GUI suites pass against the built Linux ELF and under ASan/UBSan; **spreadsheet engine** 138 checks (gcc and ASan/UBSan + LeakSanitizer clean) covering workbook/sheets, formats/dates, arithmetic/precedence/comparisons/strings/errors, all functions/ranges/lazy IF, cycle detection/resolution, row/column insert/delete with reference rewriting and `#REF!`, width/height clamps, range clear/format, TSV clipboard copy/paste/blank rows/quoting/growth, clone independence, `PTABLE 1` roundtrips (two sheets/newlines/formats/sizes), CSV/TSV/PSV import/export, tiny-sheet delete refusal and corrupt/missing files, plus a 36-check native AndoC/BP engine harness on `F:` paths; **spreadsheet GUI** 34-check synthetic-WSLg flow covering typing/formulas/recalc, F2 edit, formula-bar click edit, undo/redo, Number/Date formats on ranges, row/column insert with reference rewriting, sheet add/tab-switch/rename/delete-confirm/undo, TSV range copy/paste/clear, column and row resize dragging, Ctrl+End editing, wheel, and dirty quit guard — passing on the built Linux ELF and under ASan/UBSan; 23-check native table engine harness and 24-check native table CLI/render/window suite (options, errors, light/dark/min/empty/no-file/TSV/PSV/semicolon/BOM/quoted renders, window launch, run.ps1 wait); 20-check native spreadsheet CLI/render/window suite (options, errors, `.ptable` auto-detect, `--sheet`/`--mode`/`--mode=sheet`, CSV import, dark/min/new/empty renders, run.ps1 -Sheet, window launch). Screenshots and examples are in `tablepretty/docs/` and `tablepretty/examples/`.
- **prettybox:** 50-mode multi-call CLI tested against the system coreutils implementation (uutils 0.10.0, GNU-compatible CLI), util-linux xxd/hexdump and Python hashlib/base64/base32: 426 Linux checks across dispatch/aliases, all text/field/sort/uniq/paste/comm/join filters, codecs, all four hash algorithms and check mode, od/hexdump/xxd (incl. reverse), test/expr/file/path/system modes, chmod/chown/mkdir/rm/cp/mv/ln with tree snapshots, and safety refusals; the same 426 checks pass under ASan/UBSan; strict `-Wall -Wextra` compile clean; native Windows console build (BP only) passed 165 checks incl. stdin parity with Linux, aliases, `F:` path filesystem/system/hash/dump/date/env behaviour; Linux ELF built via both `build.ps1 -Target linux` and `build.sh`; `run.ps1`/`run.sh` verified. Full mode/option reference, deliberate reference divergences and v2 backlog are in [`prettybox/README.md`](prettybox/README.md).
- Automated live sessions use `EDITPRETTY_TEST_SYNTHETIC_ONLY=1` (editpretty), `SHRINKPRETTY_TEST_SYNTHETIC_ONLY=1` (shrinkpretty) or the shared `pui` shell's `PRETTY_TEST_SYNTHETIC_ONLY=1` (paintpretty, filepretty, diffpretty, hexpretty, searchpretty, dupretty and tablepretty); these ignore real keyboard/mouse input so stray keypresses cannot contaminate a test.

## License and credits

- `mdpretty`, `editpretty`, `shrinkpretty`, `paintpretty`, `filepretty`, `diffpretty`, `hexpretty`, `searchpretty`, `dupretty`, `tablepretty`, `prettybox` and the shared `prettyui`/`prettycore` code — Copyright 2026 balrogbob, **Apache License 2.0** ([LICENSE](LICENSE)).
- `stb_truetype.h`, `stb_image.h`, `stb_image_write.h` in [`shared/prettyui/third_party/`](shared/prettyui/third_party/) — public domain / MIT (Sean Barrett and contributors); see [`NOTICE`](NOTICE) and [`shared/prettyui/third_party/LICENSE`](shared/prettyui/third_party/LICENSE). shrinkpretty's archive engine, DEFLATE implementation and CRC-32 are original code and link no zlib, libarchive or minizip. paintpretty's GIF codec, document model and pixel operations are original code and link no image or GIF library; stb handles PNG/GIF/JPEG/other raster imports and PNG export. filepretty's directory-listing, job engine and preview loader are original code; stb_image handles raster previews. diffpretty's diff/merge engine, folder comparison and UI are original code and link no diff/merge library. hexpretty's hex/ASCII view, byte-edit model, parsers, search, annotations, Inspector and UI are original code and link no hex-editor library. searchpretty's glob/regex/text engine, filters, folder walker, preview and UI are original code and link no grep/regex/indexing library. dupretty's progressive scanner, usage tree, treemap/sunburst rendering, largest-file list, safe recursive delete and UI are original code and link no disk-usage/treemap library. tablepretty's DSV parser/writer, numeric-aware sort, filter, unique/reorder/keep/delete/join/paste transforms, spreadsheet workbook/formula/format engine, editable spreadsheet grid/formula bar/sheet-tab UI, virtualized table grid and table UI are original code and link no spreadsheet/CSV/database library. prettybox's dispatcher, applets, hash algorithms, codecs, dump formatters, expression evaluator, path canonicalizer and file operations are original code; it links only shared `pc.c`, libc and libm and invokes no GNU/BusyBox binary, shell, OpenSSL or archive/grep library for applet behaviour.
- **AndoC** — Copyright 2026 Joshua Richards (GitHub: balrogbob), vendored under [`vendor/andoc/`](vendor/andoc/) under the **AndoC License, version 1.0** (source-available; see [`vendor/andoc/LICENSE`](vendor/andoc/LICENSE) and [`vendor/andoc/PIN`](vendor/andoc/PIN)). All prettysuite programs are **Compiled with AndoC**, as required by that license's credit condition; the credit also appears in [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).
- Fonts are loaded at runtime from the Windows system Fonts folder on native Windows, or from the system's Ubuntu and DejaVu packages on Linux; none are redistributed.
