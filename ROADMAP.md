# prettysuite roadmap

> Small, fast, pure-C desktop tools for everyday file, text, media, office and
> development work. The long-term goal is a suite whose installed set can cover
> a normal desktop user's daily work without reaching for a separate GNU
> utility GUI, a bulky office suite, or a non-free/paywalled tool.

This is the durable todo list for prettysuite. It records the programs,
cross-app infrastructure and conventions agreed for the suite. Existing shipped
work is marked done; everything else is backlog.

## Vision and guardrails

- **Small and focused.** Each app does one job well. No app should become a
  Photoshop, a video editor or a full IDE platform; features that need a large
  team (video timelines, advanced image compositing, full office suites) stay
  out of scope.
- **Pure C, no GUI toolkit.** Apps use our own software renderer and raw X11,
  built with the vendored AndoC. Native Windows `.exe`s use AndoC's
  `x86_64-windows-posix` target, which links the BP (Balrog POSIX) layer and
  BX (Balrog X server) in. The optional Linux/WSL builds use `libc`, `libm`,
  system fonts and WSLg/X11. No GUI toolkit is linked.
- **Permissive dependencies only.** Original code is Apache-2.0. Third-party
  code must be public domain, MIT, zlib or Apache-2.0 licensed. No GPL code.
  `stb` remains the model for small vendored headers. No libarchive, zlib or
  third-party GUI toolkit is linked by the existing apps; archive/DEFLATE is
  our own code. New components (e.g. GIF LZW, hashes) are either written from
  scratch or selected from a tiny permissively-licensed implementation after
  review.
- **A complete pretty-only install.** A user should be able to install only
  pretty apps — GUI apps, `prettybox` for scripting, the launcher and start-menu
  shortcuts — and not need additional utilities for routine work. The OS
  shell, libc and Windows/WSLg plumbing remain platform dependencies.
- **Same visual and interaction language.** Shared theme, icons, window chrome,
  pickers, prompts, output drawer, keyboard habits and docs layout across every
  app.

## Shipped

- [x] **mdpretty** — Markdown viewer: typography, TOC, syntax-highlighted
  code, local images, picker, light/dark themes, zoom.
- [x] **editpretty** — code editor: 16-language highlighting, undo/redo,
  auto-indent, picker, Save As/unsaved prompts, and an AndoC compile button
  with an error/line-jump output drawer. Shares the Markdown preview engine.
- [x] **shrinkpretty** — archive manager: browse/preview/extract ZIP, TAR,
  TAR.GZ/TGZ and GZIP; extract marked entries; create ZIP, TAR and TAR.GZ;
  from-scratch DEFLATE, gzip, CRC-32, ZIP and TAR engines; CLI modes.
- [x] **paintpretty** — paint program on the shared `pui` shell: RGBA
  transparency/checkerboard, pencil/brush/eraser/fill/eyedropper, line/rect/
  ellipse/text, rectangular selection with move/copy/cut/delete/paste, crop,
  flip/rotate/resize with aspect option, undo/redo, PNG save (RGBA or flattened)
  and a from-scratch animated GIF codec with frame add/duplicate/delete/reorder,
  delays, loop count, playback, onion skin and exact PNG/GIF import. Unit codec/
  document/pixel tests, synthetic-WSLg GUI runs, ASan/UBSan passes and native
  Windows builds/renders are recorded in `paintpretty/README.md`.
- [x] **filepretty** — dual-pane file manager on the shared `pui` shell and
  `prettycore`: independent pane listings/histories, marks, path/filter prompts,
  recent-locations popup, image/text/binary preview, recursive copy/move/delete
  planned as chunked jobs with a live progress panel, overwrite checks, new
  folder/file, rename, permissions prompt + confirmation, and native/Linux
  builds. Engine unit tests, preview tests, synthetic-WSLg GUI scenarios,
  ASan/UBSan runs, native console harness/window/render checks are recorded in
  `filepretty/README.md`. Open with…, persistent recent lists and job cancel/
  resume remain backlog items below.
- [x] **diffpretty** — side-by-side/unified diff on the shared `pui` shell:
  from-scratch Myers line diff with word-level highlights, next/previous
  change, ignore-whitespace, line-block copy left↔right into an in-memory draft
  with dirty guards and atomic `Ctrl+S` save, binary summaries, recursive
  folder comparison, folder-list detail open/back with list refresh, file/folder
  pickers and CLI/`--render`. Unit diff/dircmp tests, synthetic-WSLg merge/guard/
  folder sessions, ASan/UBSan runs, native console harness/window/renders and
  Linux ELF build are recorded in `diffpretty/README.md`. Integration with
  editpretty/filepretty "open diff" remains backlog.
- [x] **hexpretty** — hex/ASCII viewer/editor on the shared `pui` shell:
  read-only by default, 16-byte rows with offsets/ASCII, edit-mode nibble
  patching with a 4096-entry undo/redo stack, atomic `Ctrl+S` save, dirty
  guards on open/revert/quit/close, decimal/0x goto, hex/quoted-text find with
  `F3` next and wrap, in-memory annotations with gutter markers, and an
  Inspector for file/cursor/endianness values. Unit helper tests, synthetic-
  WSLg edit/guard/revert/search/annotate/mouse sessions, ASan/UBSan runs,
  native build/render/window/error checks and Linux ELF build are recorded in
  `hexpretty/README.md`. Persistent annotations, insert/delete and selection
  copy/paste remain backlog/out of scope.
- [x] **searchpretty** — live content search on the shared `pui` shell:
  text/glob/regex modes, from-scratch regex parser + step-budgeted VM, glob
  matcher, file/size/date filters, debounced live search, results list with
  highlighted excerpts, context preview ±6 lines, folder/rescan/open topbar,
  shared folder picker and prompts. Opens matches in editpretty via a new
  `--line N` option. Engine/cap unit suites, ASan/UBSan runs, synthetic-WSLg
  open/prompt/mode/mouse sessions, real editpretty spawn, native
  build/render/window/error checks and Linux ELF build are recorded in
  `searchpretty/README.md`. An embedded project-search panel inside editpretty
  and replace-in-files remain backlog.
- [x] **dupretty** — disk-usage explorer on the shared `pui` shell:
  progressive unchanged-slice folder scanner with node/depth caps, usage tree
  with deterministic size/rel ordering, squarified treemap (dominant folder
  colours, labels, tooltips), two-ring anti-aliased sunburst rasterizer,
  virtualized largest-file list, folder drill-down / Up, Inspector with
  selected/folder/scan summaries and colour legend, explicit view switching,
  and confirmed symlink-safe recursive delete with rescans. Engine/caps/delete
  unit suites, native console harness, ASan/UBSan runs, synthetic-WSLg
  flow/view/mouse/delete sessions, native build/render/window/error checks and
  Linux ELF build are recorded in `dupretty/README.md`. Block-allocation
  reporting, multi-select/trash and cross-app actions remain out of scope.
- [x] **prettybox (v1 + v2 search/comparison/archive/sed/awk/df)** — BusyBox-style multi-call CLI
  binary in pure C for scripting and pretty-only installs: argv[0] alias +
  `prettybox MODE` + `--mode/-m` dispatch, `--list`/`--help`/`--version`/
  per-mode help, and all roadmap v1 modes implemented from scratch
  (text/stream filters, field/sort/join/relational tools, test/[, expr, path
  canonicalization, env/system helpers, base32/base64, MD5/SHA-1/SHA-256/
  SHA-512, od/hexdump/xxd, and chmod/chown/mkdir/rm/cp/mv/ln), plus `cat`
  and the v2 `grep`/`find`/`xargs`, `sed`, `awk`, `cmp`/`diff`/`stat`/`du`/`df`
  and `gzip`/`gunzip`/`zcat`/`tar`/`zip`/`unzip` subsets (66 modes total;
  regex/glob from searchpretty's engine, line diff from diffpretty's engine,
  archive and DEFLATE/gzip from shrinkpretty's engine), plus extended `find`
  (`-delete`, `-exec ... ;`) and `xargs` (`-L`, `-d`, `-P`). 426 Linux checks
  plus 57-check grep/find/xargs, 52-check cmp/diff/stat/du, 66-check archive,
  66-check sed/df, 73-check awk and 53-check extended find/xargs suites (793
  total), the same under ASan/UBSan, 165 native Windows console checks plus 25
  native search, 27 native v2fs, 53 native archive, 39 native sed/df, 48 native
  awk and 31 native extended find/xargs checks (388 native total) pass; strict
  gcc compile clean; Linux ELF via both build routes. **Round 45** extends
  `find` with `-newer FILE` (strict whole-second mtime vs stat'ed reference)
  and `-printf FORMAT` (raw escapes `\n\t\r\0\a\b\f\v\\\c`, directives `%%`,
  `%p %f %h %H %P %s %m %n %i %u %g %d %y %Y %l`, ctime-style `%t %a %c`,
  `%T/%A/%C` with `@`, `+` or strftime letters; unknown escapes/directives
  literal, no field widths) and `xargs` with `-a FILE`/`--arg-file`,
  `-E EOF` (item/line marker, empty disables, ignored with `-0`/`-d`),
  `-s MAX` (1..1048576 exact argv+NUL bytes with `-I`/`-L` checks) and
  `-x`/`--exit` (exit 1 `argument list too long` on overflow; single oversize
  and oversized `-I`/`-L` invocations always fail). Verified: 46-check Linux
  ELF suite (also ASan/UBSan+LeakSanitizer clean), 40-check native Windows
  suite; rebuilt regressions pass (ELF search 57 + extended 53, native search
  25 + extended 31, ELF core suites `pb_test1/2`, broad native-vs-ELF suite).
  Round 45 final native total 428 checks; sizes `prettybox.exe` 925,184 bytes,
  Linux ELF `prettybox` 686,024 bytes. **Round 46** extends `sed` with
  `y<d>SRC<d>DST<d>` byte transliteration (equal-length source/dest, duplicate
  source rejected, `\n\t\r\\\<delim>` escapes), `a`/`i`/`c` text commands
  (leading backslash or GNU-style plain text, backslash-newline continuation;
  `a` queues after cycle output, `i` prints before it, `c` prints and deletes
  with range-start-only text), `r FILE` raw-file queueing (missing ignored),
  and `s///N` numeric occurrence flags (Nth only; with `g` Nth and following;
  combined with `g`/`p`/`i/I`; invalid 0/huge numbers rejected). Queued `a`/`r`
  output survives `-n`/`d`/`q` and preserves command order. Verified: 63-check
  Linux ELF suite comparing GNU sed, 58-check native Windows suite including
  in-place `-i`/`-i.bak`; new Linux suite ASan/UBSan+LeakSanitizer clean;
  rebuilt existing sed suite 58 checks and native sed/df 39 checks pass. Round 46
  final sizes native `prettybox.exe` 930,816 bytes, Linux ELF `prettybox`
  691,656 bytes; native total 486 checks. **Round 47** extends `sed` with
  nestable `{ ... }` blocks carrying their own address/range/`!` gates
  (grouped commands keep own addresses; non-matching group skips body without
  evaluating inner addresses; inline `}` after simple/s/y commands, newline
  after text/filename commands; d/q/c short-circuit; range start/end wrapping)
  and `w FILE` (writes pattern space plus newline for every matched execution
  to a per-command handle opened/truncated with wb on first execution; works
  inside blocks, with -n/-i, after s/y and before q; missing filename and
  unwritable paths error; lazy creation differs from GNU startup truncation,
  documented). Verified: 42-check Linux ELF GNU-comparison suite (also
  ASan/UBSan+LeakSanitizer clean), 38-check native Windows suite incl.
  in-place `-i` with block+`w`; rebuilt regressions pass: existing ELF sed 58,
  round46 ELF 63, round46 native 58, native sed/df 39. Final sizes native
  `prettybox.exe` 932,352 bytes, Linux ELF `prettybox` 693,544 bytes; native
  total 524 checks. Subsequent rounds shipped `xargs -p`, find `-exec ... +`/`-execdir ... ;`, df extended modes and other additions below. Backlog then was find `-execdir ... +`/`-ok`/
  `-user`/`-group`/`-perm`/`-empty`/`-depth`/printf widths, sed capture
  backreferences/`e`/`s///w`/`y///w` flags/`q` exit code/`-z` and other
  extended options below. See `prettybox/README.md`; further extended options
  and alias-installer links remain backlog.
- [x] **tablepretty (table mode + spreadsheet face + `.xlsx`)** — table
  viewer/transformer and spreadsheet workbook with OOXML import/export; both
  faces and `.xlsx` shipped and verified (see *Recently shipped applications*
  and `tablepretty/README.md`).
- [x] **checksumpretty** — from-scratch streaming MD5/SHA-1/SHA-256/SHA-512,
  recursive file/folder hashing, GNU-style manifests, progressive GUI
  verification with Inspector/status pills, headless write/verify CLI,
  tests and screenshots; see *Recently shipped applications* and
  `checksumpretty/README.md`.
- [x] **logpretty** — from-scratch log store, tail/follow polling and rotation
  reload, pause/resume, heuristic severity/timestamp coloring, live text and
  level filters, clipboard copy, Inspector and single-pane viewer; see
  *Recently shipped applications* and `logpretty/README.md`.
- [x] **toppretty** — from-scratch procfs reader, CPU/memory/load/uptime
  summary, sortable/filterable process list, parent/child tree with
  ancestor-preserving filters, confirmed TERM/KILL/HUP/INT with PID-1 refusal
  and fixture/custom-root signal isolation, pause/resume refresh, Inspector,
  clipboard copy, deterministic fixture root and native unavailable state; see
  *Recently shipped applications* and `toppretty/README.md`.
- [x] **sedpretty** — dry-run-first find/replace and bulk rename: from-scratch
  byte-oriented regex engine (classes, escapes, `* + ?`, alternation, groups,
  anchors) and literal mode, capture replacements, case/All/First/EOL options,
  file/folder sets, immediate preview list with status pills/counts, changed
  line before/after (or old/new rename path) Preview panel, confirmed atomic
  apply, rename conflict/validation checks, one-step undo and deterministic
  sample examples; see *Recently shipped applications* and
  `sedpretty/README.md`.
- [x] **jsonpretty** — strict JSON parser (line/column errors, size/depth/value
  caps, escapes/surrogates/BOM), compact and 2/4/tab formatter, tree view with
  expand/collapse/value previews, colored Source view, path query bar, raw-line/
  compact-JSON clipboard copy, structural Diff (Added/Removed/Changed, 5000-row
  cap), Inspector and headless `--check`/`--format`/`--compact`/`--query` CLI;
  see *Recently shipped applications* and `jsonpretty/README.md`.
- [x] **datepretty / calpretty** — one app covering both: UTC month calendar
  with ISO weeks and navigation, date expression calculator (fixed offsets,
  calendar-clamped durations, differences, history), stopwatch with laps,
  Inspector, headless `--eval`; see *Recently shipped applications* and
  `datepretty/README.md`.
- [x] **bcpretty / unitspretty** — one app covering both: from-scratch
  expression calculator with history/variables/`ans` and function library;
  curated 14-dimension unit converter with conversion/arithmetic, affine
  temperatures and aliases; Inspector, headless `--eval`/`--convert`; see
  *Recently shipped applications* and `bcpretty/README.md`.
- [x] **netpretty** — socket table viewer + plain-HTTP inspector: /proc/net
  parsing (IPv4/IPv6, TCP/UDP states, PID/command mapping), filter/refresh/
  copy table, nonblocking HTTP GET/HEAD client, headless `--list-sockets`/
  `--headers`/`--fetch`; see *Recently shipped applications* and
  `netpretty/README.md`.
- [x] **prettyhub** (v1) — launcher/dashboard catalog of all 20 desktop apps:
  suite-root and ready/missing binary discovery, search, file picker for the 10
  compatible apps, detached launching, command preview/copy, docs paths,
  session recents, Inspector, headless `--list-apps`/`--launch`; see *Recently
  shipped applications* and `prettyhub/README.md`.
- [x] **docpretty** (v1) — split Markdown document editor/preview: editable
  UTF-8 buffer with selection/cursor/clipboard, coalesced 200-snapshot
  undo/redo, dirty guard, atomic Open/Save/Save As, split preview reusing
  mdpretty's `md.c`/`layout.c`, Inspector stats/outline/cheatsheet, standalone
  HTML export and headless `--html`; see *Recently shipped applications* and
  `docpretty/README.md`.
- [x] **slidepretty** (v1) — Markdown-slide presentation editor/presenter:
  `---` split decks, slide list with Add/Delete/Up/Down and keyboard
  add/delete/reorder/select, 16:9 slide canvas using mdpretty's parser/layout,
  current-slide editor, F5 presentation view with navigation/clicks/wheel,
  deck atomic Open/Save/Save As/New with dirty guards, presentation HTML
  export (arrow/space/Home/End navigation, fullscreen, print styles) and
  headless `--html`; see *Recently shipped applications* and
  `slidepretty/README.md`.
- [x] **Vendored AndoC** — updated to the new AndoC 0.1.0 compiler built from
  the upstream source repository at commit `fefe362574531b808a81abfd31a05ea9e211bfc1`
  (2026-12-25): `vendor/andoc/andoc.exe`, redistributable headers/libraries,
  `README.md` and `LICENSE`; `vendor/andoc/` is a proper clone of upstream,
  pulled independently, with only the compiler binary and needed redistributable
  headers/runtime libraries tracked by prettysuite. Includes BP (Balrog POSIX)
  and BX (Balrog X), plus the new AVX2/SSE optimizations and C23/C++17
  support. All twenty-two projects were rebuilt natively on Windows with
  `build.ps1` (no WSL or external X server; twenty-one GUI apps with BP/BX and
  `prettybox.exe` as a console BP-only binary) and as Linux ELFs; Linux build
  commands now pass `--target=x86_64-linux-gnu` explicitly. editpretty's
  Compile button builds Windows `.exe`s. Verification on the rebuilt binaries:
  all 22 native and ELF executables report version 1.0; 14 native CLI suites
  pass with 0 failures; prettybox passes 793 Linux checks
  (178+135+113+57+52+66+66+73+53) plus 388 native checks
  (165+25+27+53+39+48+31). AndoC self-host check: the Windows compiler built
  itself byte-identically (SHA-256 `b6454e92072cd68ce9fb879260d78838419cdfbe06b88725bcc0af886816a35a`).
- [x] **AndoC pull + license refresh** — `vendor/andoc/` upstream checkout
  fast-forwarded from `fefe362574531b808a81abfd31a05ea9e211bfc1` to
  `58939c81ed93b0ed00245cafb8c6a505f519dd6f` (2027-01-01): syncs AndoC
  License 1.1 (`LICENSE`), the new Apache-2.0 `LICENSE-APACHE` for BP/BX,
  upstream README, SPDX headers on the POSIX headers and the updated C++
  headers (`shared_ptr.h`, `string`) into prettysuite's redistributable
  `vendor/andoc/include/`. Root `LICENSE`/`NOTICE`/`README.md`, `docs/RELEASE.md`,
  app `LICENSE`/`NOTICE`/README license notes updated to AndoC License 1.1
  with BP/BX's separate Apache-2.0 terms. The tracked `andoc.exe` binary and
  runtime libraries remain the earlier self-hosted `fefe362` build (binary SHA
  unchanged; no compiler rebuild in this pull).

## Settled architecture decisions

### 1. Shared `prettyui` library

Adopt a shared pure-C library so new apps do not copy the renderer and
controls. Target contents:

- [x] `font`, `gfx`, raw `x11`, palettes/theme, brand tiles, buttons, cards,
  status bar, theme toggle, prompt/confirm/file-picker modals and the `pui`
  app shell are implemented in `shared/prettyui/`; `shared/prettycore/` holds
  original non-UI helpers (`PcBuf`, paths, files, formatting, UTF-8).
- [ ] Icons beyond the shell's built-ins; reusable list/table rows and
  scrollbars beyond the picker; output drawer/toast widgets.
- [ ] Shared helpers: shared CLI option parsing for
  `--help`/`--version`/`--theme`/`--width`/`--height`/`--render`. *(prettycore
  config/recent persistence is implemented and tested, Round 258; shared CLI
  parsing remains backlog.)*
- [x] Test hook: offscreen `pui_render_png` and
  `PRETTY_TEST_SYNTHETIC_ONLY=1` synthetic-input filtering are in the shell.

Migration status:

- [x] Extracted `font`, `gfx`, `x11`, `theme` and the stb headers into
  `shared/prettyui/`; `shared/prettycore/` created.
- [x] Migrated **mdpretty**, **editpretty** and **shrinkpretty** to the shared
  modules (their duplicate `font/gfx/x11/theme` sources and app `third_party/`
  folders are removed) and updated both Windows and Linux build scripts;
  functional smoke tests pass.
- [x] New apps consume `prettyui` from day one; **paintpretty**,
  **filepretty**, **diffpretty**, **hexpretty**, **searchpretty** and
  **dupretty** use `pui`, `pui_modal`, `prettycore` and the shared module set
  (subsequent GUI apps follow the same recipe). The CLI **prettybox** links
  only `prettycore`'s `pc.c` (no GUI modules).
- [x] Duplicate `gfx.c`/`font.c` copies and diverging `x11.c` copies are gone;
  `tests/test_source_layout.py` rejects new duplicates and runs in release CI
  (Round 239).
- [x] Keep domain engines app-local (`md`/layout, editor/compiler, archive/deflate,
  paint canvas/GIF in `paintpretty/src/gif.c`, `paintdoc.c`, `paintops.c`;
  listing/file jobs in `filepretty/src/fileops.c`; preview loading in
  `filepretty/src/preview.c`; Myers diff/merge in `diffpretty/src/diff.c`;
  folder comparison in `diffpretty/src/dircmp.c`) so they can be reused
  headlessly or by future apps.
- [ ] High-DPI scaling and rectangle-based presentation (see *Cross-cutting UX,
  performance and accessibility*) still need to be added to `prettyui`.

### 2. One testing pattern

- [x] A shared testing toolkit under `tests/` (Python for fixtures/drivers only;
  no Python runtime dependency in shipped apps): `tests/lib/prettytest.py` and
  `tests/lib/x11_driver.py`, documented in `tests/README.md` (Round 239).
- [x] Unified synthetic-input hook: `PRETTY_TEST_SYNTHETIC_ONLY=1` is honoured
  by the shared `pui` shell and by legacy mdpretty/editpretty/shrinkpretty;
  the old per-app variables remain accepted as aliases (Round 239).
- [x] Reusable raw-X11 driver (`tests/lib/x11_driver.py`: ctypes libX11,
  synthetic keys/clicks/drag, window discovery, `XGetImage` PNG capture) and
  shared offscreen `--render` PNG validation in `prettytest.py` (Round 239).
- [ ] Each app ships: unit tests for its domain engine, format/interop tests
  against reference tools where useful, synthetic GUI scenarios, ASan/UBSan
  runs, and a fresh-clone build check.
- [x] `tests/run_all.py` plus `scripts/test-all.ps1` / `scripts/test-all.sh`
  entry points, run as a pre-packaging step in both jobs of the release
  workflow (Round 239).

### 3. Cross-app "Open with…" and recent files

- [ ] Shared recent-files store and settings in XDG-style locations under
  `~/.config/prettysuite/` and `~/.local/share/prettysuite/` (no telemetry). *(Reusable `PcRecentList`/`PcSettings` XDG
  storage is implemented in prettycore and tested, Round 258; migrating every
  app's UI/menus to consume the shared store remains backlog.)*
- [ ] Extension→app associations (`.md` → mdpretty/editpretty, images →
  paintpretty, archives → shrinkpretty, `.c` → editpretty, etc.) and an
  "Open with…" submenu/dialog listing installed pretty apps.
- [ ] A small launch helper so apps can hand a file (and optionally a line or
  entry) to another pretty app.
- [ ] Recent files and "Open with…" exposed consistently: file chip menus,
  pickers, filepretty, `prettyhub`, and editpretty's IDE integration.
- [ ] Keep hand-off local and dependency-free: no D-Bus requirement; a simple
  subprocess/config protocol.

### 4. Shared format, theme and behaviour conventions

- [ ] One shared palette set and typography scale (light/dark), one icon and
  brand-tile style, one window chrome layout (62px top bar, 28px status bar,
  cards, accent primary action, F2 theme).
- [ ] One CLI surface: `--help`, `--version`, `--theme light|dark`, `--width`,
  `--height`, `--picker`, `--select`, `--render OUT.png`, headless modes where
  meaningful; `PRETTY_*` environment variables, with legacy aliases.
- [ ] One keyboard convention: `Ctrl+O/N/S/Q`, `F2` theme, `F8` output drawer,
  `Esc` dismiss/clear, arrows/PageUp/PageDown/Home/End navigation, consistent
  marks/checkbox behaviour.
- [ ] One project layout per app (`src/`, `docs/`, `examples/`,
  `build.ps1`, `build.sh`, `run.ps1`, `run.sh`, README, LICENSE, NOTICE; shared
  third-party headers live in `shared/prettyui/third_party/` rather than being
  copied per app) and a standard README/screenshot structure.
- [ ] Shared file formats where apps overlap (text encoding/line endings, CSV/
  TSV, archive use of ZIP for office formats, error/result logs as plain text).
- [ ] Config and CLI docs centralized in `docs/`.

### 5. Installer, start menu and shortcuts

- [x] `install.ps1` / `install.sh` install built apps, `prettyhub` and docs
  into a chosen private prefix, create prettybox mode aliases/wrappers
  (`.cmd` wrappers on Windows, relative symlinks on WSL/Linux), and create
  Windows Start Menu shortcuts in a "Pretty Suite" folder (or a custom
  `-StartMenuDir`; `-NoStartMenu` disables). `install.sh` also writes
  `pretty-<app>.desktop` entries for installed GUI apps (default
  `$XDG_DATA_HOME/applications`; `--desktop-dir`/`--no-desktop` overrides) with
  `%f` for file-accepting apps and records them in `desktop-entries.txt`.
  Tested with temporary prefixes, Start Menu and desktop folders. OS file
  associations remain backlog.
- [x] Generated icons from the shared brand tiles (PNG/ICO) and a Start Menu
  folder named "Pretty Suite": `scripts/gen-icons.py` renders the pui.c rounded
  orange gradient tile with white hub-catalog glyphs (`pb`/`ph` for
  prettybox/prettyhub) into `icons/<app>.png` (256×256 RGBA) and
  `icons/<app>.ico` (16/24/32/48/64/128/256 px) for all 22 apps. Windows
  shortcuts use the installed `.ico`; WSL/Linux desktop entries use the `.png`.
  Verification: 177 icon checks (unique files, dimensions, RGBA/ICO sizes,
  transparent corners, gradient, white glyph ink) plus installer checks.
- [x] Prettyhub persistent recent files and settings (round 44): XDG-style
  `prettyhub/settings.conf` (or `PRETTYHUB_CONFIG_DIR`/`--config`, disabled by
  `--no-config`) stores theme, selected app id and up to 8 deduplicated recent
  absolute paths; real GUI sessions save on exit and restore on launch while
  explicit `--theme`/`--select` override for the run; `--render` neither writes
  config nor alters saved state; malformed lines/invalid ids/duplicates/over-cap
  recents are sanitized on load; saves create nested parent directories and
  write atomically; blocked paths report an error. Headless diagnostics
  `--show-settings` prints config path/theme/select/recents, `--list-recents`
  prints newest-first paths, `--forget-recents` clears only recents while
  keeping theme/select. Verified: 18-check `HubSettings` engine C test under
  gcc `-Wall -Wextra` and ASan/UBSan + LeakSanitizer clean; 24-check ELF CLI +
  render suite; 16-check native Windows CLI + Pillow render suite; 9-check native real-GUI
  WM_CLOSE persistence suite (fresh session saves theme/select/file recent;
  relaunch restores them and prepends a newer recent; no-override relaunch
  keeps saved state; explicit theme/select overrides persist with recents
  retained; `--no-config` session writes no config; clean exit 0); existing
  27-check engine and 44-check native CLI/render/window suites re-run pass.
  Final sizes native `prettyhub.exe` 1,227,264 bytes, Linux ELF 351,312 bytes.
- [ ] Advanced prettyhub features: OS "Open with" integration, prettybox mode
  launcher, install/update status, clickable docs links, custom per-app icons
  and per-app launcher presets (v1 hub plus persistent settings/recents are
  shipped).
- [x] Uninstall/update scripts that do not delete user documents or settings:
  `uninstall.ps1` and `uninstall.sh` remove only manifest-listed installed
  files (including copied brand icons and docs), Windows shortcut `.lnk` paths
  created by the installer and WSL/Linux `pretty-*.desktop` entries listed in
  `desktop-entries.txt`, clean empty installer folders, refuse to guess without
  a manifest, and leave settings/documents/user files in the prefix and
  unrelated `.desktop` entries intact. Update = rebuild and re-run the installer
  with the same prefix; tested with `-DryRun`/`--dry-run` and sentinel
  settings/documents/desktop files.
- [x] A documented "pretty-only install" profile that prefers pretty apps on
  `PATH` for the CLI utilities they replace: `env-pretty.ps1`/`env-pretty.sh`
  prepend the private `aliases` and `bin` dirs for the current session only,
  with duplicate-entry guard in shell profile; `docs/INSTALL.md` documents the
  Windows and WSL/Linux flows, wrapper/symlink aliases and safe uninstall.

## Recently shipped applications

### paintpretty (shipped)

A Windows-Paint-level paint program with RGBA transparency and animated GIF
support, in the prettysuite style. Implemented and verified; see
[`paintpretty/README.md`](paintpretty/README.md). The desktop utility set is
complete; **prettybox v1** (multi-call CLI toolbox), both faces of
**tablepretty** (table mode and spreadsheet workbook), **checksumpretty**
(hash/manifest verifier), **logpretty** (live log viewer), **toppretty**
(process/system overview), **sedpretty** (dry-run find/replace + bulk rename),
**jsonpretty** (JSON viewer/formatter/query/diff), **datepretty** (calendar +
date calculator + stopwatch, covering calpretty), **bcpretty** (expression
calculator + unit converter, covering unitspretty), **netpretty** (socket
table + plain-HTTP inspector), **prettyhub** (v1 launcher/dashboard),
**docpretty** (v1 document editor/preview + HTML export), **slidepretty**
(v1 Markdown-slide editor/presenter + HTML export) and **tablepretty `.xlsx`**
(OOXML import/export) have shipped since, and next are docpretty/slidepretty
v2 features and remaining prettybox v2 modes. filepretty,
diffpretty, hexpretty, searchpretty, dupretty, prettybox, tablepretty,
checksumpretty, logpretty, toppretty, sedpretty, jsonpretty, datepretty,
bcpretty, netpretty, prettyhub, docpretty and slidepretty shipped after
paintpretty.

- [x] Shared `prettyui` shell; paintpretty is the first app built on `pui`
  (plus `pui_modal` and `prettycore`).
- [x] RGBA canvas: new/open/save, resize/crop (with single-value aspect lock),
  foreground/background colors, palette swatches, color prompt and eyedropper.
- [x] Tools: pencil, brush with size choices, eraser, flood fill, line,
  rectangle, ellipse, text, selection rectangle with move/copy/cut/paste/delete,
  crop, flip H/V, rotate 90, resize, undo/redo stack, zoom/pan. (Polygon
  selection/lasso remains out of scope for the small tool set.)
- [x] Transparency: checkerboard for alpha in the canvas, alpha-aware drawing
  and erasing, PNG read/write via `stb_image`/`stb_image_write`, GIF
  transparency (single-frame and animated), optional white-background flattening
  for opaque exports.
- [x] Animated GIF: from-scratch GIF LZW decode/encode, frame model with
  duration, disposal method, loop count, transparency index (import), frame
  strip with add/delete/reorder/duplicate, delay prompt, play/pause preview,
  onion skin, import/export (encoder full frames, disposal 2).
- [x] File formats: PNG (RGBA), GIF/GIF89a (static + animated); BMP/TGA/JPEG/
  PSD/HDR/PNM etc. via `stb_image` for import/preview. JPEG output is not
  offered.
- [x] Tests: round-trip reference PNG/GIF (including animation, transparency,
  disposal, loop counts), malformed-file handling, pixel-op/document unit tests,
  synthetic-input GUI painting scenarios on WSLg, ASan/UBSan runs, native
  Windows build and offscreen renders.

### filepretty (shipped)

A small dual-pane file manager in the prettysuite style. Implemented and
verified; see [`filepretty/README.md`](filepretty/README.md).

- [x] Shared `pui` shell/topbar/modals with two panes: folders-first listing,
  size/mtime/mode columns, active-pane accent, scrollbars, double-click folder
  open, Enter/Backspace parent navigation, Up/Home buttons, Tab pane switch.
- [x] Marks (`Space`, `Ctrl+A`, `Esc`), case-insensitive folder filter
  (`Ctrl+F`), path prompt (`Ctrl+L`/`/`, `~` expansion), per-pane history
  (`Alt+Left`/`Alt+Right`) and in-session recent-locations popup (`Ctrl+H`).
- [x] Preview panel: image previews via vendored `stb_image.h` over a
  checkerboard (PNG/JPEG/BMP/TGA/GIF first frame/PSD/HDR/PNM, capped), text
  previews of the first 128 KB, binary detection, folder hint and metadata
  (size/time/mode/image dimensions/path).
- [x] File operations: new folder (`F7`), new file (`Shift+F7`), rename (`F4`),
  chmod octal prompt + confirmation (`F8`), delete with danger confirmation,
  selected-or-marked copy (`F5`) and move (`F6`) to the other pane. Recursive
  folder plans, same-path skip, file-overwrite confirmation, directory-collision
  refusal, and a chunked `FJob` stepper with live progress panel; symlink
  copy/move refused safely.
- [x] Tests: file-operation engine unit tests (including tiny-step copy plan),
  preview loader tests, two synthetic-WSLg GUI scenarios, native Windows
  fileops/preview console harness, native window launch/render checks, Linux
  ELF build/render and ASan/UBSan runs.
- [ ] Open with… launcher, persistent recent/config store, job cancel/resume,
  symlink copy and file-watcher auto-refresh remain backlog items (shared
  cross-app infrastructure is tracked under sections 2–3).

### diffpretty (shipped)

A side-by-side/unified text diff, line-level merge and folder comparison tool
in the prettysuite style. Implemented and verified; see
[`diffpretty/README.md`](diffpretty/README.md).

- [x] From-scratch Myers line diff with prefix/suffix trimming, edit-distance
  cap and middle-block fallback; paired change rows, deletions and insertions;
  token-level Myers word highlights.
- [x] Side-by-side and unified views with docked paths, change summary, line
  numbers/signs, current-change markers, scrollbars and arrows/PgUp/PgDn/Home/
  End navigation; `V` toggles the view.
- [x] Next/previous change (`N`/`P`), ignore-whitespace toggle (`W`), side swap
  (`X`), binary detection with first differing byte, CRLF normalisation, and
  clear inline errors for oversized files.
- [x] Line-block merge: `F5` left→right, `F6` right→left into an in-memory
  draft; per-side dirty markers, discard confirmations on open/swap-away/
  folder-list return/quit/close, and atomic `Ctrl+S` save (LF-normalised).
- [x] Recursive folder comparison (`Dir` picker or two folder arguments):
  changed/only-left/only-right/type-conflict rows with sizes and summary,
  identical-file counts, selection/double-click/Enter detail, `Escape`/`List`
  return with list refresh, and directory/detail swap.
- [x] Tests: diff and dircmp unit suites, synthetic-WSLg merge both directions,
  dirty guard, toggles, folder detail/merge/back sessions, native console
  harness, native renders/window launch, Linux ELF build and ASan/UBSan runs.
- [ ] Cross-app integration (open in editpretty/filepretty, use as editpretty's
  diff view) and a file watcher remain backlog (sections 2 and IDE work).

### hexpretty (shipped)

A read-only-by-default hex viewer/editor with byte-patch undo, search, goto,
an endianness Inspector and annotations, in the prettysuite style.
Implemented and verified; see [`hexpretty/README.md`](hexpretty/README.md).

- [x] Hex + ASCII view: 16-byte rows, hex offsets, byte-index headers, ASCII
  column, cursor cell highlighting, row-edge/file-edge navigation, mouse
  row/byte selection, wheel scrolling, virtual rows and scrollbar.
- [x] Safe editing: read-only default with explicit Edit mode; two-digit hex
  nibble patching (high-nibble preview, cursor auto-advance, same-value
  no-op), Backspace/arrow navigation, 4096-entry undo/redo stack, dirty
  markers and guards on open/revert/quit/close, atomic `Ctrl+S` save and
  `Ctrl+R` revert from disk.
- [x] Helpers: decimal/0x goto prompt and `--goto`; hex/quoted-text pattern
  find (256-byte cap) with amber match highlighting, wrap and `F3`/Next;
  in-memory annotations (`Ctrl+B`, sorted, one per offset, gutter markers,
  empty removes) and `--annotate` CLI seeding.
- [x] Inspector: file path/size/modified time, cursor offset/byte/bits,
  `i8`, `u16`/`u32`/`u64` LE+BE and `f32` LE views, and the annotation list.
- [x] Tests: helper unit suite (parsers, annotations, edit-stack cap/truncate,
  file loading), synthetic-WSLg edit/undo/redo/goto/save, dirty guard, revert,
  search+F3, annotation prompt and mouse scenarios, ASan/UBSan runs, native
  build/render/window/error checks and Linux ELF build.
- [ ] Insert/delete, multi-byte selection/clipboard, persistent annotations
  and file watching remain out of scope/backlog.

### searchpretty (shipped)

A live content-search tool with text/glob/regex modes, file/size/date
filters, a results list, context preview and editpretty hand-off, in the
prettysuite style. Implemented and verified; see
[`searchpretty/README.md`](searchpretty/README.md).

- [x] Engine: from-scratch glob compiler/matcher and backtracking regex
  parser → bytecode VM with step budget; text substring matching; byte/ASCII
  case folding; file-name globs, size range parser and relative/after/before
  date filters; sorted recursive walker with VCS/symlink/binary/size skipping
  and file/result/time/depth caps.
- [x] UI: live debounced query editing (UTF-8-aware), focus switching and
  result navigation, mode/Case/Filter/Reset toolbar, filter prompts, folder
  picker, context preview with ±6 lines, line numbers, match highlight and
  byte/line details, counts/filter summary/skipped markers and empty/error/
  no-match states.
- [x] editpretty hand-off: `Ctrl+E`/`Ctrl+Enter`/Enter/Open/double-click spawns
  `editpretty --line N --theme ... <file>` (with `PRETTY_EDITPRETTY` and
  sibling-path discovery); editpretty gained `--line N` (source view, clamped
  line, status message).
- [x] Tests: engine suite (glob, regex, size/date, snippets, end-to-end walker),
  cap suite, ASan/UBSan; synthetic-WSLg open/prompt/mode/mouse sessions;
  real-editpretty spawn; native build/render/window/error checks; Linux ELF.
- [ ] Deep editpretty integration (embedded project-search panel, passing
  selections back), replace-in-files, background/cancellable search and
  persistent settings remain backlog.

### dupretty (shipped)

A disk-usage explorer with progressive scanning, treemap/sunburst/largest-file
views, folder drill-down, an Inspector and safe confirmed delete, in the
prettysuite style. Implemented and verified; see
[`dupretty/README.md`](dupretty/README.md).

- [x] Scanner/tree: progressive UI-tick scanner with queue + open-directory
  state, live file/folder/entry counters, elapsed timing, symlink and
  non-regular skipping, node/depth caps, reverse-pass aggregation, sorted
  children/files arrays, logical sizes and deterministic ordering.
- [x] Views: squarified treemap with dominant folder categories and labels;
  anti-aliased two-ring sunburst rasterizer with centre medallion, labels and
  arc outlines; virtualized largest-file list with size/path/share and
  scroll; tooltips, selection/hover outlines, empty/partial/error states.
- [x] Navigation/UI: click/double-click hit testing, keyboard selection/
  drill/up/reveal, view switching (1/2/3/Tab/toolbar), path bar with summary,
  Inspector (selected, folder/root, scan stats/skips, colour legend), folder
  picker, F5/Ctrl+R rescan, wheel scrolling and clean quit.
- [x] Safe delete: danger confirmation with item/size details, recursive
  symlink-safe deletion through `lstat`/`unlink`/`rmdir`, refusal of root /
  `.` / `..` / absolute paths, error reporting and rescan with preserved
  folder; GUI-only.
- [x] Tests: engine/caps/delete unit suites (plus ASan/UBSan), native console
  harness on `F:` paths, synthetic-WSLg keyboard/view/mouse/delete/folder-
  picker/wheel sessions, native build/render/window/error checks, ASan app
  renders and Linux ELF build, all recorded in `dupretty/README.md`.
- [ ] Allocated-block accounting (`du` blocks), volume/free-space list,
  multi-select/batch actions, trash/undo, search/filter and cross-app
  "open in" actions remain backlog/out of scope.

### prettybox (v1 + v2 search/comparison/archive/sed/awk/df subsets shipped)

A BusyBox-style multi-call CLI executable in pure C for scripting and
pretty-only installs: one native Windows console binary (BP only, no BX/GUI)
or Linux ELF, with 66 applet modes and alias dispatch. Implemented and
verified; see [`prettybox/README.md`](prettybox/README.md).

- [x] Dispatch: `prettybox MODE`, `--mode/-m MODE`, `argv[0]` aliases (`wc`,
  `prettywc`, optional `.exe`) and `[`, `--list`, `--help`, per-mode help,
  `--version`, exit-code conventions (127 unknown applet, 2 usage/expression
  errors, 125–127 env command failures).
- [x] v1 modes written from scratch: echo, printf, true, false, yes, seq,
  sleep, tee, cat, wc, head, tail, cut, tr, sort, uniq, paste, comm, join,
  test/[ , expr, basename, dirname, realpath, readlink, pwd, env, printenv,
  mktemp, uname, id, whoami, date, base64, base32, md5sum, sha1sum, sha256sum,
  sha512sum, od, hexdump, xxd, chmod, chown, mkdir, rm, cp, mv, ln.
- [x] v2 search/scripting subset: `grep` (fixed/regex via searchpretty's
  original matcher, `-E/-F/-i/-v/-n/-c/-l/-L/-q/-o/-w/-x/-r/-h/-H/-s/-m/-e/-f`,
  recursive include/exclude globs, GNU-compatible exit semantics),
  `find` (sorted symlink-safe walk; `-name/-iname/-path/-type/-size/-mtime/
  -maxdepth/-mindepth`, `!`, `-a`, `-o`, parentheses, `-print`/`-print0`) and
  `xargs` (`-0/-n/-I/-r/-t`, quote/backslash splitting, built-in default echo,
  batching, `posix_spawnp` with 123/124/125/126/127 exit mapping). Added to
  `pb_main.c`, `pb.h`, new `pb_search.c`; prettybox builds now also compile
  `../searchpretty/src/search.c`.
- [x] v2 comparison/disk subset: `cmp` (byte compare, `-l` width-aligned octal
  listing, `-s`, `-i`/positional skips, EOF handling, first difference
  byte/line), `diff` (normal/unified `-u`/`-U N` output, binary detection,
  `-q`, `-w`/`-b`, no-newline markers; reuses diffpretty's `diff.c` engine;
  directories remain unsupported), `stat` (`-L`, `-c`/`--printf` with
  `%n/%N/%s/%b/%B/%f/%a/%A/%u/%U/%g/%G/%h/%F/%y/%Y/%x/%X/%z/%Z/%d/%D/%i`,
  mode strings, link targets) and `du` (`-a/-s/-h/-b/-k/-c/-d N`,
  symlink-safe sorted post-order walk, apparent-size directory rule matching
  GNU). Added in new `pb_v2fs.c`; prettybox builds also compile
  `../diffpretty/src/diff.c`.
- [x] v2 archive/compression subset: `gzip` (stdin/stdout, in-place `.gz`
  compress/decompress, `-c/-d/-k/-f/-t`, levels accepted, `.tgz`→`.tar`,
  concatenated members, no external tools), `gunzip`/`zcat` aliases, `tar`
  (create/list/extract `.tar`, `.tar.gz`, `.tgz`; old-style clusters, `-c/-x/-t/
  -z/-v/-f/-C` and long options; safe extraction), `zip` (store/deflate archive
  creation, recursive directories, `-r/-q`, summary) and `unzip` (`-l` list,
  `-q`, `-o`, `-d DIR`, shell-glob member selection). All reuse shrinkpretty's
  original `archive.c`/`deflate.c` engine; new front end `pb_archive.c`, and
  prettybox builds now compile those two sources too. Unsafe paths/symlinks/
  special files follow the shared engine's skip rules; archive applets never
  spawn external commands.
- [x] v2 stream-editor and filesystem-usage subset: `sed` (`s///[gip]` with
  `i`/`I`, `p`, `d`, `q`, `=`; addresses `N`, `$`, `/REGEX/`, inclusive ranges
  and `!`; multiple `-e`/`-f`, `-n`, `-E`/`-r`, `-s`, `-i[SUFFIX]` with
  backup; `&` and escapes in replacements; preserves missing final newline;
  script syntax is ERE-style via searchpretty engine; no capture-group
  backrefs/y/a/i/c/w/e/{} in this subset) and `df` (`statvfs` columns for
  filesystem/1K blocks or human sizes/used/available/use%/mount point; mount
  point by st_dev walking, Linux `/proc/self/mounts` device lookup, `-h/-k/-P`,
  multiple paths, current path default; no all-filesystem enumeration/-T/-i).
  Added `pb_sed.c` and `pb_df.c`; sed links the existing searchpretty engine.
- [x] v2 pattern-scanning language subset: `awk` implemented from scratch in
  `pb_awk.c` with a hand-written lexer, recursive-descent parser, AST
  interpreter and value/array/field runtime. Supports `BEGIN`/`END` and
  pattern/action rules (regex, expression, inclusive ranges, action-only and
  default print), `$0/$n` fields with assignment rebuilding `$0`/`NF`,
  scalar/associative-array variables, `in`/`for (k in a)`/`delete a[k]`,
  `NR`/`FNR`/`NF`/`FS`/`OFS`/`ORS`/`RS`/`FILENAME`, arithmetic/string/regex
  expressions and comparison/logical/concat/ternary operators, assignments and
  `++/--`, `print`/`printf`/`sprintf`, `if`/`else`, `while`, `for(;;)`,
  `break`/`continue`/`next`/`exit` with END/status semantics, and builtins
  `length/substr/index/split/sub/gsub/match/toupper/tolower/int/sqrt/exp/log/
  sin/cos/atan2/fabs/floor/ceil/rand/srand`. `-F`, repeatable `-v`, `-f`
  program files and multiple inputs supported; regex matching reuses
  searchpretty's engine (prettybox now compiles 18 own sources + 5 shared
  sources = 23). Documented subset limits: no user-defined functions,
  `getline`, output redirection/pipes/`system()`, whole-array `delete arr`,
  multidimensional subscripts, `ARGV`/`ARGC`/`ENVIRON`, multi-character `RS`
  or `-e` program chunks.
- [x] Extended find/xargs options: `find -delete` (implies depth-first removal
  so matched directories disappear after contents; rmdir/unlink errors report
  and set exit status), `find -exec COMMAND ARGS... ';'` (every `{}` replaced in
  each argument, sequential posix_spawnp, command nonzero/signal makes -exec
  false without failing find status, spawn/wait failures set error status;
  `-exec ... +` explicitly rejected), `xargs -L N` (whitespace/quote/backslash
  items grouped by up to N nonblank input lines, blank lines skipped),
  `xargs -d DELIM` (single char or `\n`/`\t`/`\r`/`\0`/`\\`, preserves spaces
  and empty items, trailing delimiter no phantom item, conflicts with -0
  rejected), and `xargs -P N` (1–256 concurrent posix_spawnp children with
  bounded active-job queue, status merging and child-failure mapping 123/124/
  125/126/127). Help rows document the new options.
- [x] Tests: 426 checks against the system coreutils implementation (uutils
  0.10.0, GNU-compatible CLI), util-linux xxd/hexdump and Python hashlib/
  codecs; same 426 under ASan/UBSan; 57-check grep/find/xargs suite compared
  with GNU grep/find/xargs, 52-check cmp/diff/stat/du suite compared with
  GNU cmp/diff/stat/du, 66-check archive suite using Python gzip/tarfile/
  zipfile plus GNU tar interoperability and unsafe-path tests, 66-check
  sed/df suite (58 GNU sed exact-output/exit comparisons including in-place
  editing + 8 GNU df numeric/shape checks), 73-check awk suite compared with
  GNU awk 5.3.2, and 53-check extended find/xargs suite compared with GNU
  find/xargs (delete/exec/line/delimiter/parallel modes, concurrency timing,
  exit mapping and errors); all 793 checks pass under gcc and ASan/UBSan;
  165 native Windows console checks (including stdin parity with the Linux
  build, aliases, `F:` path drive canonicalization, hashes/check mode, dumps,
  file ops and system tools) plus 25 native grep/find/xargs, 27 native
  cmp/diff/stat/du, 53 native archive, 39 native sed/df, 48 native awk and 31
  native extended find/xargs checks (388 native total, Python stdlib
  cross-checks, unicode/binary data and unsafe-path tests); strict gcc compile
  for prettybox sources; Linux ELF via `build.ps1 -Target linux` and
  `build.sh`; no GPL/third-party utility dependency (only shared prettycore
  pc.c, searchpretty search.c, diffpretty diff.c, shrinkpretty
  archive.c/deflate.c + libc/libm + BP). Native `prettybox.exe` is 915,968
  bytes; Linux ELF 674,920 bytes.
- [ ] Further v2 backlog (all principal modes are now present): extended
  `awk` (user functions, getline, redirection/pipes/system, multidimensional
  subscripts, ARGV/ENVIRON), grep
  extended `sed` commands/backrefs/options,
  remaining find/xargs options
  (`find -user`/`-group`/`-perm`/`-empty`/`-depth`; find
  `-printf`/`-newer`/`-exec ... +`/single-action `-execdir ... ;`/`-ok ... ;`/
  `-okdir ... ;`, and `xargs -a/-E/-s/-x/-p` already ship;
  `-execdir/-ok/-okdir ... +` remain backlog),
  and extended archive options (tar append/update/delete or bzip2/xz, encrypted
  ZIP). *(Recursive `diff -r` with directory traversal,
  only-in reports, normal/unified/brief/binary modes and clustered flags is
  implemented and tested on Windows + Linux, Round 247. Portable `stat -f`
  filesystem output and format directives are implemented and tested, Round
  248. gzip `-l` size listing, `-S/--suffix` and recursive `-r` directory
  compression/decompression/listing are implemented and tested, Round 250.
  df `-i`, `-T`, human inode/quantity formatting and custom `--output`
  fields/order are implemented and tested, Round 251. `-a`/`-l` now enumerate
  `/proc/self/mounts` on Linux (all vs local/network filtering) and fall back
  to the current filesystem on native Windows, Round 252. grep context output
  `-A/-B/-C`, long forms and legacy `-NUM` with grouping/prefixes/max-count
  is implemented and tested, Round 253. Opt-in binary-file modes
  (`-I`, `-a`, `--binary-files=text|binary|without-match`) with summary
  output and summary-mode interactions are implemented and tested, Round 261.
  `-z`/`--null-data` NUL-delimited record input/output including context and
  `-o` is implemented and tested, Round 262.
  `--group-separator=SEP` / `--no-group-separator` context separators are
  implemented and tested, Round 264. `--label=LABEL` / `--label LABEL`
  naming for standard input across grep output modes is implemented and tested,
  Round 265. `-m 0`/`--max-count=0` no-selection semantics (and separate
  `--max-count N`) are fixed and tested, Round 266.
  find `-exec ... {} +` batching with traversal-order argument vectors is
  implemented and tested, Round 255. Per-directory `-execdir ... ';'` with
  cwd restoration and `./basename` substitution is implemented and tested,
  Round 256. xargs `-p`/`--interactive` confirmation for explicit, echo,
  replacement and batched invocations with serial prompting is implemented and
  tested, Round 257. find `-ok ... ';'` interactive per-match confirmation
  with substitution-preserving prompts is implemented and tested, Round 259.
  `-okdir ... ';'` combines that prompt with per-directory `./basename`
  execution and cwd restoration, tested Round 260.)*
- [x] Installer/profile alias symlinks/wrappers for a pretty-only PATH (suite
  root `install.ps1`/`install.sh` create `.cmd` wrappers or relative symlinks
  for all 69 modes, plus `env-pretty` private PATH profiles); natural-language/
  relative `date` phrases, regex `expr :`, `tail -f`, `sort -m/-z`,
  `cp` ownership/xattrs and other options listed in `prettybox/README.md`
  limits remain backlog.
- [x] Not a shell: multi-call tool only; `/bin/sh` remains an OS/WSL
  dependency, and no applet invokes a shell for its behaviour.

### tablepretty (table mode + spreadsheet face + `.xlsx` shipped)

One app with two faces: the table viewer/transformer and the spreadsheet
workbook, both in the prettysuite style, now with OOXML `.xlsx` import/export.
Implemented and verified; see [`tablepretty/README.md`](tablepretty/README.md).
ODS and richer workbook features remain optional backlog.

- [x] DSV/CSV/TSV import/export written from scratch: RFC-4180 quoting and
  escaped quotes, embedded delimiters/newlines, CRLF/LF/CR, UTF-8 BOM,
  ragged-row padding, blank-line skipping, unterminated-quote errors, 64 MiB
  read limit, 200,000-row and 512-column caps; extension-based delimiter
  hints, first-line auto-detection, explicit `--delimiter`, and export
  delimiter chosen by output extension/current delimiter.
- [x] Virtualized grid: sticky header and row-number gutter, sampled column
  widths clamped 72–320 px, zebra rows, hover/selection highlights, matched-
  filter-cell highlights, clip-safe partial columns/rows, horizontal and
  vertical scrollbars with drag/click, row/`Shift` wheel, empty/empty-file/
  no-match states.
- [x] Live filter/search: `Ctrl+F` / `/` focus, typed input, all-columns vs
  this-column scope, matched-cell highlighting, `Esc`/Clear to reset, and
  view-only filtering (Save keeps all rows).
- [x] Numeric-aware stable sorting: double-click header cycles asc/desc,
  toolbar buttons, `Ctrl+Up`/`Ctrl+Down`; both-numeric compare, case-insensitive
  text fallback, blanks last in both directions, original-order ties; sort
  reorders table data and shows an arrow in the header.
- [x] Column selection (click header or `Ctrl+Space`) and transforms:
  Unique (whole row or selected column), Keep column, Delete column, Join…
  (prompt for second file, selected column name matched case-insensitively
  when headers exist else same index, inner join, right key column dropped,
  duplicate header names suffixed), Copy cell/column, Paste column from
  clipboard (first tab field of each line, overwrite from selected row and
  append rows as needed).
- [x] Undo/redo: up to 24 full-table snapshots with action names; `Ctrl+Z`,
  `Ctrl+Y` / `Ctrl+Shift+Z`; sorting/transforms push snapshots; saved-state
  tracking, dirty `*` marker and discard confirmation on `Ctrl+Q`/window close.
- [x] Inspector: selected cell value wrapped up to eight lines, row/column
  position, table path, data-row/column counts, header mode, export delimiter,
  filter/scope, sort state, undo/redo availability and hints.
- [x] Tests and builds: 65-check engine suite (gcc + ASan/UBSan), 34-check
  synthetic-WSLg GUI suite (flow, unique, navigation, wheel; also on the built
  Linux ELF and under ASan/UBSan), 23-check native engine harness, 24-check
  native CLI/render/window suite; native `tablepretty.exe` and Linux ELF built
  via `build.ps1` and `build.sh`; screenshots in `tablepretty/docs/`.
- [x] Spreadsheet engine (`src/sheet.h/.c`) implementing the workbook model:
  up to 12 sheets, 4,096×64 cap, default 100×26, sparse cells, add/auto-name/
  rename/delete (not last), active sheet, deep clone, per-sheet column widths
  (30–400 px) and row heights (18–160 px), used bounds/data checks; General/
  Text/Number/Date formats with ISO dates (days since 1970-01-01); formula
  parser/evaluator for arithmetic, unary signs, parentheses, comparisons,
  strings, cell refs, ranges, `SUM`/`AVERAGE`/`AVG`/`MIN`/`MAX`/`COUNT`/`IF`
  (lazy branches), error propagation and cycle detection; recalculation;
  row/column insert/delete with cell movement and formula reference rewriting
  (`#REF!` for deleted refs); range clear/format; TSV range clipboard copy/paste
  with quoting, blank rows and sheet growth; `PTABLE 1` length-prefixed format
  plus CSV/TSV/PSV/DSV import and active-sheet export.
- [x] Spreadsheet engine verification: 138-check C suite (gcc clean under
  `-Wall -Wextra`, ASan/UBSan + LeakSanitizer clean) and a 36-check native
  Windows AndoC/BP harness on `F:` paths.
- [x] Spreadsheet face UI (`src/sheetapp.h/.c`, `src/sheetdraw.c`): editable
  variable-size virtualized grid (column widths 30–400 px, row heights
  18–160 px), cell edit buffer with UTF-8 insert/delete/cursor keys, F2 /
  double-click / formula-bar editing, formula bar with range reference and
  horizontal cursor scrolling, range selection via click-drag and Shift+arrows
  and row/column headers, TSV range copy/paste/clear, toolbar (+Row/-Row/+Col/
  -Col, Gen/Text/Num/Date with uniform-format active state, +Sheet/Rename/
  Del Sheet), sheet tabs with click switching and delete confirmation when
  data exists, column/row separator drag resizing, wheel/scrollbar scrolling,
  Ctrl+PageUp/PageDown sheet switching, Ctrl+Home/Ctrl+End, 24-snapshot
  workbook undo/redo with action names and dirty `*` guard, `--sheet` /
  `--mode sheet` / `.ptable` auto-detection, `--sheet --help`, sheet CLI and
  `run.ps1 -Sheet`; shared `PuiSpec.f2_edit` flag keeps F2 for editing here
  while other apps keep F2 theme toggling (`Ctrl+T` still toggles theme).
- [x] Spreadsheet UI verification: 34-check synthetic-WSLg GUI flow passing on
  the built Linux ELF and under ASan/UBSan (typing/formulas/recalc, F2 edit,
  formula-bar click edit, undo/redo, Number/Date formats, row/column insert
  with reference shifts, add/switch/rename/delete-confirm/undo sheets, TSV
  range clipboard, Delete/undo, column and row resize drag, Ctrl+End, dirty
  quit guard), 20-check native CLI/render/window suite, plus table-mode
  regression suites (34 GUI, 24 native CLI). Native `tablepretty.exe` is about
  1.44 MB and the Linux ELF about 774 KB; screenshots in `tablepretty/docs/`.
- [x] `.xlsx` (OOXML) import/export using shrinkpretty's ZIP/DEFLATE (plus its
  new reusable `archive_zip_pack` writer) and an XML subset: workbook sheet
  names/order/active tab, relationships/worksheet targets, shared strings,
  inline strings, formula cells recalculated after import, numeric cells,
  Excel 1900-date serial conversion, booleans (`=TRUE`/`=FALSE`), error cells,
  cell formats (General/Text/Number/Date from built-in/custom number formats),
  column widths and row heights on import; content types, relationships,
  workbook, styles and worksheets (inline strings, formulas with cached values,
  dates with date style, widths/heights, active tab) on export. Verified:
  35-check `.xlsx` engine suite (gcc/ASan/native), 12-check openpyxl-generated
  workbook import test, openpyxl 3.1.5 validation of written packages, 2-check
  synthetic-WSLg `.xlsx` edit/save flow validated with openpyxl, 10-check native
  `.xlsx` CLI/render/window suite, plus `examples/sample.xlsx` and
  `docs/screenshot-xlsx.png`. Not in this subset: macros/VBA, merged cells,
  comments, charts, drawings/images, conditional formatting, data validation,
  pivot tables, defined names, external links, styling beyond cell formats,
  password protection.
- [ ] Optional ODS read/write and richer workbook features (merged cells, more
  number formats, styling) later only if worthwhile.
- [ ] Minor table-mode follow-ups from the README limits: typed column format
  display/alignment (number right-alignment), saved sort/filter presets, range
  selection, larger undo budgets for small tables. *(Headless
  `--export-visible` with `--filter`/`--filter-col`/`--sort`/`--sort-dir` is
  implemented and tested on Windows + Linux, Round 242.)*

### checksumpretty (shipped)

A checksum hasher and manifest verifier on the shared `pui` shell: from-scratch
MD5/SHA-1/SHA-256/SHA-512, recursive folder hashing, GNU-style manifests,
progressive jobs and headless CLI write/verify. Implemented and verified; see
[`checksumpretty/README.md`](checksumpretty/README.md).

- [x] Hash core (`src/hash.h/.c`): streaming MD5, SHA-1, SHA-256 and SHA-512
  with known-vector verification (empty, abc, fox, 200,000-byte chunked file)
  and `chk_hash_file` with size/mtime/error reporting; algorithm names/ids/
  parsing/hex lengths.
- [x] Entry engine (`src/chk.h/.c`): recursive folder walk with sorted
  traversal, regular files only, symlink skipping, hidden files included,
  20,000-entry cap and dedupe; relative display paths; entry status
  (Pending/Hashing/Hashed/Match/Mismatch/Missing/Error), actual/expected
  digest algorithms, summary counts.
- [x] Manifests: GNU-style `<hex>  <path>` read/build/write, binary ` *path`
  marker, MD5/SHA-1/SHA-256/SHA-512 detection per line, mixed algorithms,
  comments/blank lines/CRLF/BOM, uppercase normalization, relative paths
  against the manifest folder (absolute outside), spaces in names, save
  preference for actual digests with expected fallback, missing-digest and
  newline-path/escaped-line errors, 16 MiB cap.
- [x] GUI (`src/app.h/.c`, `src/draw.c`): topbar Open/Save/Verify, toolbar Add
  files (multi-pick), Add folder (dir pick), Hash, Verify, Algo cycle, Clear;
  progressive hashing/verifying in ~12 ms work slices on a 40 ms tick with
  progress bar/file/percent, automatic hash on add and verify on manifest
  open, Esc cancel, status pills, digest/size columns, virtualized list with
  wheel/scrollbar/keyboard selection, Inspector (paths, sizes, modified,
  expected/actual wrapped digests, errors, summary, hints), empty state and
  theme support.
- [x] CLI: GUI `--check MANIFEST`, positional files/folders, `--algo`,
  `--theme`, `--width`/`--height`, `--render`, `--help`, `--version`;
  headless `--write-manifest OUT` (writes, prints manifest to stdout, exit 0)
  and `--verify-manifest MANIFEST` (`<path>: OK|FAILED|MISSING|ERROR`, exit
  0 only when all match).
- [x] Tests and builds: 58-check engine suite (gcc clean, ASan/UBSan +
  LeakSanitizer clean), 23-check native AndoC/BP engine harness on `F:`
  paths, 15-check synthetic-WSLg GUI flow passing on dev gcc, built Linux ELF
  and under ASan/UBSan, and 25-check native CLI/render/window suite; native
  `checksumpretty.exe` about 1.09 MB and Linux ELF about 422 KB; screenshots
  and examples in `checksumpretty/docs/` and `checksumpretty/examples/`.
- [ ] Optional backlog: merge/compare a filepretty pane/mode, selected-entry
  or two-tree compare, sorting/filter columns, re-checking changed files
  incrementally. *(GNU escaped manifest paths for newlines/backslashes/CR are
  implemented and round-trip verified, Round 240. Incremental GUI verification
  reuses cached digests for unchanged size+mtime and rehashes changed entries,
  Round 241.)*

### logpretty (shipped)

A live log viewer on the shared `pui` shell: tail/follow, pause/resume,
severity colors and level toggles, live text filter, timestamp separation,
clipboard copy and an Inspector. Implemented and verified; see
[`logpretty/README.md`](logpretty/README.md).

- [x] Log engine (`src/log.h/.c`): dynamic line store with 50,000-line / 16 MiB
  caps and oldest-quarter dropping, 4,096-byte stored-line truncation with
  `...`, tail load (last 500 or `--tail N` from a 4 MiB end window), `--all`
  load up to 32 MiB, CRLF stripping, final non-newline line at load, empty
  files, incremental append with pending partial line and newline completion,
  rotation reload when the file shrinks, missing/unreadable file errors,
  severity heuristic (ERROR/WARN/DEBUG/INFO), timestamp-prefix detection
  (ISO/fraction/zone, bracketed, HH:MM:SS, syslog) and mask/query matching.
- [x] GUI (`src/app.h/.c`, `src/draw.c`): topbar Open/Reload/Pause-Resume,
  toolbar All/Err/Warn/Info/Debug chips + Bottom, live filter field with
  cursor/edit keys and Clear button, 100 ms follow polling, pause/resume with
  catch-up, sticky tail vs manual scroll/selection, follow badge
  (FOLLOWING/PAUSED/READ ERROR), line numbers, severity bars, muted timestamps
  and severity-colored messages, wheel/scrollbar drag, row click, `Ctrl+C`
  raw-line clipboard copy, empty/empty-log/no-match states, themes and
  Inspector (selected class/line/bytes/timestamp/full line, loaded and
  per-class counts, levels/filter, file path/bytes, tail/follow state, hints).
- [x] CLI: positional log file, `--tail N`, `--all`, `--level`, `--filter`,
  `--pause`, `--theme`, `--width`/`--height`, `--render`, `--help`,
  `--version`; `--option=value` forms; validation exits 2, missing/directory
  inputs exit 1.
- [x] Tests and builds: 45-check engine suite (gcc clean, ASan/UBSan +
  LeakSanitizer clean), 28-check native AndoC/BP engine harness on `F:` paths,
  25-check synthetic-WSLg GUI flow passing on dev gcc, built Linux ELF and
  under ASan/UBSan, and 22-check native CLI/render/window suite; native
  `logpretty.exe` about 1.06 MB and Linux ELF about 394 KB; screenshots and
  sample log in `logpretty/docs/` and `logpretty/examples/`.
- [ ] Optional backlog: split-pane view for two logs, regex/highlight marks,
  timestamp/time-range filters, rotation detection for same/larger inode,
  persistent recent files/config, multi-select line copy and live search hit
  counts.

### toppretty (shipped)

A WSL/Linux procfs process and system overview on the shared `pui` shell, with
a deterministic fixture root for native Windows demos and tests. Implemented
and verified; see [`toppretty/README.md`](toppretty/README.md).

- [x] Procfs engine (`src/top.h/.c`): reads `<root>/{stat,meminfo,uptime,
  loadavg}` and `<root>/<pid>/{stat,status,cmdline}`; parses comm/state/ppid/
  utime/stime/threads/vsize/rss, NUL cmdline fallback `[comm]`, `/etc/passwd`
  names with numeric fallback, aggregate and per-process CPU deltas across
  refreshes (first snapshot 0, per-process may exceed 100%), MemAvailable/
  fallback memory accounting, swap, uptime/load, task state counts, pid hash
  lookup, case-insensitive matching and stable PID tie-break sorting; refuses
  PID 1 signals and signals only on real `/proc` POSIX hosts.
- [x] GUI (`src/app.h/.c`, `src/draw.c`): topbar Refresh/Pause-Resume,
  toolbar Tree + TERM/KILL/HUP/INT (red confirmation dialogs, cancel, failure
  dialogs), filter field with Clear/edit cursor, sortable PID/USER/CPU%/MEM%/
  RSS/COMMAND headers with active arrows, flat list and tree rows with
  `|-` indentation, ancestor-preserving filters, cycle/unreachable fallback,
  selection preserved by PID, pause/resume refresh at `--interval`, clipboard
  copy of `<pid> <command>`, system summary with CPU/memory bars and selected
  process Inspector, unavailable/empty/no-match states and themes.
- [x] CLI: `--proc-root`, `--filter`, `--sort`, `--order`, `--tree`, `--pause`,
  `--interval`, `--theme`, `--width`/`--height`, `--render`, `--help`,
  `--version`; explicit unreadable roots exit 1, invalid options/values and
  positional args exit 2; default `/proc` unavailable on native Windows shows
  the unavailable state.
- [x] Fixture and docs: `examples/proc-sample` nine-process snapshot with
  meminfo/uptime/loadavg/stat; docs screenshots light and dark tree-filter.
- [x] Tests and builds: 35-check engine suite (gcc clean, ASan/UBSan +
  LeakSanitizer clean, includes real `/proc` self check), 26-check native
  AndoC/BP engine harness on `F:` paths, 20-check synthetic-WSLg GUI flow
  (fixture selection/sort/pause/resume/tree-filter; real `/proc` spawned-sleep
  TERM cancel/confirm and KILL confirm; Ctrl+Q) passing on dev gcc, built
  Linux ELF and ASan/UBSan, and 26-check native CLI/render/window suite; native
  `toppretty.exe` about 1.11 MB and Linux ELF about 406 KB.
- [ ] Optional backlog: thread-level rows, per-process IO/disk stats, disk/
  network charts, kill-all/renice, configurable signal set, persisted sort/
  filter presets, host-aware native Windows backend (e.g., toolhelp/WMI),
  per-user aggregates and history sparklines.

### sedpretty (shipped)

A dry-run-first find/replace and bulk-rename app on the shared `pui` shell:
byte-oriented regex/literal matching, capture replacements, preview list and
before/after panel, confirmed atomic apply and one-step undo. Implemented and
verified; see [`sedpretty/README.md`](sedpretty/README.md).

- [x] Engine (`src/sed.h/.c`): AST regex parser with bytecode compiler and
  backtracking VM (chars with ASCII case folding, `.`, classes with ranges and
  escaped shorthands, `^`/`$` per line, `* + ?` greedy, `|`, capturing and
  non-capturing groups, step budget); literal matcher; line-by-line replacement
  with `$1..$9`/`\1..\9`, `$&`/`\0` and escapes; all/first per line; `--eol`
  Keep/LF/CRLF conversion with final-line preservation; file-size cap; basename
  rename target computation and validation (empty/`.`/`..`/separators/control
  chars/path length).
- [x] GUI (`src/app.h/.c`, `src/draw.c`): topbar Open/Undo/Apply; toolbar Add
  folder/Clear, Replace/Rename mode chips, Regex, Ignore case, All/First, EOL
  cycle; Find/Replace fields with focus, caret, horizontal scroll and Tab
  switching; virtualized file list with status pills (Unchanged/Will
  change/Rename/Conflict/Error), detail counts/target/error and path tail;
  Preview panel with selected status/path, changed line pairs before/after,
  old/new rename paths, conflict/error text and footer option/undo summary;
  confirmation dialog before apply; atomic writes; rename conflict skipping;
  one-step undo with 64 MiB backup cap; folder recursion (sorted, symlinks
  skipped, cap 256/depth 16); empty/pattern-error states and themes.
- [x] CLI: `--mode`, `--find`, `--replace`, `--literal`/`--regex`,
  `--ignore-case`/`--case-sensitive`, `--first`/`--all`, `--eol`,
  `--theme`, `--width`/`--height`, `--render`, `--help`, `--version`; file and
  folder positional inputs; invalid options exit 2, missing inputs exit 1; no
  headless apply (apply is interactive only).
- [x] Examples/docs: `examples/sample/` (`todo.txt`, `draft.txt`, `report.md`)
  and light replace/dark rename screenshots.
- [x] Tests and builds: 80-check engine suite (gcc clean, ASan/UBSan +
  LeakSanitizer clean), 80-check native AndoC/BP engine harness, 19-check
  synthetic-WSLg GUI flow (typing/Tab, preview non-writing, apply confirm,
  case-sensitive vs ignore-case, undo twice, picker cancels/Clear; rename
  target/conflict/apply/undo; Ctrl+Q) passing on dev gcc, built Linux ELF and
  ASan/UBSan, and 22-check native CLI/render/window suite; native
  `sedpretty.exe` about 1.10 MB and Linux ELF about 431 KB.
- [ ] Optional backlog: `{m,n}` quantifiers/lazy quantifiers, Unicode-aware
  classes/case folding, regex lookaround, newline insertion in replacements,
  encoding conversions (UTF-16/Latin-1), rename chain/swap resolution, regex
  match highlighting (beyond line diff), multi-step undo, headless CLI/write
  mode, undo backups on disk for large batches.

### jsonpretty (shipped)

A read-only JSON viewer, formatter, path query and structural diff app on the
shared `pui` shell. Implemented and verified; see
[`jsonpretty/README.md`](jsonpretty/README.md).

- [x] Engine (`src/json.h/.c`): strict parser with line/column diagnostics
  (objects/arrays/strings/escapes/surrogate pairs/numbers/booleans/null, BOM,
  duplicate keys, 16 MiB/512 depth/500k value caps, trailing-data rejection);
  compact and 2/4/tab formatter preserving key order and number lexemes;
  canonical path writer and resolver (dot keys, `[index]`, quoted keys with
  escapes); structural equality; diff builder producing Added/Removed/Changed
  rows with compact old/new snapshots, object key matching, array indices,
  numeric equality and a 5000-row truncation cap.
- [x] GUI (`src/app.h/.c`, `src/draw.c`): topbar Open/Compare/Copy; toolbar
  Tree/Source/Diff chips + Indent 2/4/Tab cycle; path/query bar with view-aware
  placeholders and Clear; Tree view with expand markers, indentation, key/index
  labels, color-coded value previews and marker/row click handling; Source view
  with line numbers, syntax coloring, scrolling and search highlight; Diff view
  with status pills/path/change summaries and selection; document/node/diff
  Inspector; empty, invalid-JSON, second-file-error and no-differences states;
  clipboard copy (Tree compact JSON, Source formatted doc, Diff path);
  selection/expansion preservation and query-driven ancestor expansion; themes.
- [x] CLI: headless `--check`, `--format`, `--compact`, `--query PATH`,
  `--indent 2|4|tab`; GUI `--view tree|source|diff`, `--theme`,
  `--width`/`--height`, `--render`, positional A/[B]; conflicts/arg errors
  exit 2, headless read/parse/path errors exit 1; GUI invalid initial files
  show error states.
- [x] Examples/docs: `examples/sample.json`, `examples/sample-b.json`;
  tree/source/diff screenshots.
- [x] Tests and builds: 56-check engine suite (gcc clean, ASan/UBSan +
  LeakSanitizer clean), 56-check native AndoC/BP engine harness, 20-check
  synthetic-WSLg GUI flow (tree copy/expand/query/navigation, Source indent/
  copy/search, view switches, picker cancels; Diff selection/query jump;
  Ctrl+Q) passing on dev gcc, built Linux ELF and ASan/UBSan, and 38-check
  native CLI/render/window suite; native `jsonpretty.exe` about 1.11 MB and
  Linux ELF about 448 KB.
- [ ] Optional backlog: YAML/TOML, JSON5/comments, jq-style filters/wildcards/
  recursive descent, in-app editing/save, whole-document copy in Tree/Diff
  views, diff color highlighting within values, per-node search in large
  documents. *(Optional strict UTF-8 validation via engine API and
  `--validate-utf8` is implemented and tested, Round 246. Ascending/descending recursive stable object-key
  sorting via engine API, `--sort-keys` and Ctrl+K is implemented and verified,
  Round 243. Whole-document copy via Ctrl+Shift+C in Tree/Diff and recursive
  expand-all/collapse-all via Ctrl+E / Ctrl+Shift+E are implemented and
  exercised through raw X11, Round 244.)*

### datepretty / calpretty (shipped)

One app on the shared `pui` shell covering calendar, date/time arithmetic and
timers; it serves the roadmap's `datepretty`/`calpretty` slot (no separate
`calpretty` binary). Implemented and verified; see
[`datepretty/README.md`](datepretty/README.md).

- [x] Engine (`src/date.h/.c`): proleptic Gregorian civil math (leap years,
  month lengths, date validity, days-from-civil/civil-from-days including
  negative days), Monday-based weekdays, day-of-year, ISO week/year around year
  boundaries, quarters, strict date/time parse/format, fixed-offset instant
  conversion both ways, signed duration formatting, and a from-scratch date
  expression parser/evaluator: `now`, `today`, dates with optional `T`/space
  times, `Z`/`UTC`/attached `±HH:MM` offsets, duration `+`/`-` with
  s/min/h/d/w/mo/y aliases and multi-term chains, calendar month/year addition
  with day clamping, offset-preserving arithmetic, `A to B` (B-A) and `A - B`
  (A-B) differences, and range/overflow/error handling (years 1..9999, fixed
  offsets ±23:59; UTC only, no DST/IANA/tzdata).
- [x] GUI (`src/app.h/.c`, `src/draw.c`): topbar Today/Copy; Calendar / Date
  Math / Timer chips (keys 1/2/3) and view hints; Calendar month grid (Monday
  first, ISO week gutter, `<`/`>` arrows, selected/today/hover cells,
  day/week/month/year keyboard navigation, End, Home/Today, day-cell clicks,
  wheel month change) with UTC Inspector (now/epoch, selected date, weekday,
  day-of-year, quarter, ISO week-date, leap, month length, midnight epoch,
  relative days); Date Math expression field + Clear/Evaluate, result card,
  virtualized 20-entry history with selectable rows and scrollbar, syntax
  help/error Inspector; Timer large elapsed display, Start/Pause, Lap, Reset,
  lap table with splits/totals (20 most recent, original numbering), keys
  Space/L/R, pointer buttons and stopwatch Inspector; 100 ms tick; empty/error
  states; clipboard copy for date/result/elapsed.
- [x] CLI: headless `--eval EXPR` printing one instant or signed-duration line
  with documented exit codes (0/1/2); GUI `--view calendar|math|timer`,
  `--date YYYY-MM-DD`, `--expr EXPR`, `--theme`, `--width`/`--height`,
  `--render`, `--version`, `--help`.
- [x] Examples/docs: `examples/expressions.txt`; calendar/Date Math/timer
  screenshots.
- [x] Tests and builds: 126-check engine suite (gcc clean under `-Wall
  -Wextra`, ASan/UBSan + LeakSanitizer clean), 126-check native AndoC engine
  harness, 36-check synthetic-WSLg GUI flow (calendar navigation/clicks/wheel/
  Today/Ctrl+G, Date Math clamps/offsets/differences/error/history/Clear/Copy,
  timer start/pause/laps/reset/paused stability/mouse/Ctrl+Q) passing on dev
  gcc, built Linux ELF and ASan/UBSan, and 37-check native CLI/render/window
  suite; native `datepretty.exe` about 1.10 MB and Linux ELF about 431 KB.
- [ ] Optional backlog: local/IANA timezone database and DST rules, local-time
  display, countdown/alarm timers, events/holidays, configurable week start,
  year/multi-month view, persisted history/settings, verbal date expressions,
  fractional seconds, leap-second tables.

### bcpretty / unitspretty (shipped)

One app on the shared `pui` shell covering expression calculation and unit
conversion; it serves the roadmap's `bcpretty`/`unitspretty` slot (no separate
`unitspretty` binary). Implemented and verified; see
[`bcpretty/README.md`](bcpretty/README.md).

- [x] Engine (`src/calc.h/.c`): Calculator recursive-descent parser/evaluator
  (decimal/scientific numbers, precedence, right-associative `^`, unary signs,
  parentheses, `+ - * / %`, functions, constants, one assignment per input,
  `ans`, reserved-name checks, domain/arity/finite errors, 12-significant-digit
  formatting); Units table of 14 dimensions with aliases and affine
  temperatures, parser supporting quantity literals/signs, same-dimension
  `+`/`-`, scalar `*`/`/`, final `to` conversion, scalar arithmetic, proper
  error messages and result fields (dimension, unit, value, canonical base).
- [x] GUI (`src/app.h/.c`, `src/draw.c`): topbar Reset/Copy; Calculator and
  Units chips (keys 1/2, Ctrl+1/2) with hints; focusable expression row with
  Clear/Evaluate; result card showing selected history entry, primary result,
  assignment/ans or dimension/base details, and empty/error states; 20-entry
  virtualized selectable history per view with scrollbar and wheel scrolling;
  Inspector with selected expression/result/details, Calculator variable list
  and function/constant/operator reference, Units dimension/base and full unit
  list; clipboard copy; Reset clears active view (history/input; Calculator
  also variables/ans); editable field with UTF-8, cursor keys, history loading.
- [x] CLI: headless `--eval EXPR` (Calculator) and `--convert EXPR` (Units) with
  0/1/2 exit codes and conflict checks; GUI `--view calc|units`, `--expr EXPR`,
  `--theme`, `--width`/`--height`, `--render`, `--version`, `--help`.
- [x] Examples/docs: `examples/calculations.txt`; Calculator and Units
  screenshots.
- [x] Tests and builds: 231-check engine suite (gcc clean under `-Wall -Wextra`,
  ASan/UBSan + LeakSanitizer clean), 231-check native AndoC engine harness,
  26-check synthetic-WSLg GUI flow (Calculator typing/Enter/Evaluate,
  precedence/power/sqrt, assignments/`ans`, formatting, constant pi, division
  error, history click/Down/Home, Enter load/re-evaluate; Units km→mi, F→C,
  same-dimension add, compound speed, binary units, incompatible error, history
  click/Down, reset; view-switch variable persistence; reset clearing
  variables/ans; Ctrl+Q) passing on dev gcc, built Linux ELF and ASan/UBSan,
  and 51-check native CLI/render/window suite; native `bcpretty.exe` about
  1.09 MB and Linux ELF about 474 KB.
- [ ] Optional backlog: statement lists, user-defined functions,
  arbitrary-precision arithmetic, complex numbers, currencies/live rates, full
  compound-unit algebra (beyond built-in speed units), auto-prefix selection.
  *(Hex/binary/octal literals and `--base N` output,
  bitwise/shift/complement/logical-not operators, `xor`/`bxor`, and RPN stack
  evaluator via `--rpn` are implemented and tested, Round 245. Decimal
  `--precision N` (1..17 significant digits) for eval/RPN is implemented and
  tested, Round 263; the same precision now applies to GUI Calculator output,
  verified by offscreen renders, Round 267.)*

### netpretty (shipped)

Socket table viewer and plain-HTTP header/response inspector on the shared
`pui` shell. Implemented and verified; see
[`netpretty/README.md`](netpretty/README.md).

- [x] Engine (`src/net.h/.c`): /proc/net parser for tcp/tcp6/udp/udp6 with
  IPv4 little-endian-word and IPv6 16-byte decoding, RFC 5952 IPv6 formatting,
  port `*` for zero, TCP state mapping and UDP UNCONN/ESTABLISHED mapping,
  socket inode→PID/command mapping via `pid-inodes` fixture or `/proc/<pid>/fd`
  + comm scanning, deterministic sort, formatted-line helper and
  case-insensitive filter; plain-HTTP client with URL/method parser (GET/HEAD,
  bracketed IPv6, path/query/fragment rules, clear errors), getaddrinfo across
  addresses, nonblocking connect/send/read with a 5 s deadline, 4 MiB raw cap
  (truncation flag), status/header/body split, Content-Type extraction,
  resolved numeric address/family, elapsed time and protocol/format errors.
- [x] GUI (`src/app.h/.c`, `src/draw.c`): topbar Refresh/Copy; Connections/HTTP
  chips and Ctrl+1/2; view-specific input row (filter/URL) with Clear and
  Refresh/Fetch; virtualized socket table with columns, state colors,
  selection/hover/zebra, wheel/scrollbar, live filtering, selection preserved
  by inode across refresh/filter, empty/no-match/scan-error states; HTTP status
  summary card (status pill, method, elapsed, resolved, bytes, truncation),
  raw response lines (header name accenting, body), empty/error states;
  Inspectors for selected socket/scan summary or request/response details,
  hints; clipboard copy of line/raw response.
- [x] CLI: `--list-sockets` (fixture/live, optional `--filter`), `--headers URL`,
  `--fetch URL`, `--proc-root`, `--filter`, GUI `--view conn|http`, `--url`,
  `--theme`, `--width`/`--height`, `--render`, `--version`, `--help` with
  documented conflict/exit-code rules.
- [x] Fixture/docs: `examples/net-sample` (tcp/tcp6/udp/udp6/pid-inodes);
  Connections and HTTP screenshots.
- [x] Tests and builds: 42-check engine suite (gcc clean under `-Wall -Wextra`;
  ASan/UBSan + LeakSanitizer clean), 42-check native AndoC engine harness,
  15-check synthetic-WSLg GUI flow against a local Python HTTP server and the
  fixture (selection/filter/refresh/HTTP 200 Copy/HEAD/404/refused error/view
  switch/Ctrl+Q) passing on dev gcc, built Linux ELF and ASan/UBSan, and
  41-check native CLI/render/window suite (list/filters/errors; HTTP
  200/HEAD/404/refused/HTTPS/malformed; usage conflicts; renders; window);
  real `/proc` socket scan and WSL CLI HTTP checks; native `netpretty.exe`
  about 1.12 MB and Linux ELF about 422 KB.
- [ ] Optional backlog: HTTPS/TLS, HTTP/2, chunked/compression decoding,
  redirect following, POST/custom headers, DNS/ping diagnostics, unix sockets,
  auto-refresh/live follow, richer process ownership, BSD/macOS proc tables,
  packet capture.

### prettyhub (shipped v1)

Launcher and dashboard for the prettysuite desktop apps. Implemented and
verified; see [`prettyhub/README.md`](prettyhub/README.md). v2 items
(persistent recents, OS file associations, prettybox modes, icons, docs
opening, install/update status) remain in the roadmap.

- [x] Catalog/launch engine (`src/hub.h/.c`): 18-app catalog with glyph,
  category, one-line purpose and positional-file support (10 apps); suite-root
  candidates (cwd, exe dir, parent of exe dir, parent of cwd) scored by known
  app binaries; Windows/Linux binary lookup forms and expected missing paths;
  case-insensitive catalog find/match; shell-quoted command preview; detached
  `posix_spawn` launcher (SIGCHLD ignored on Linux, child stdin/stdout/stderr
  redirected to `/dev/null` via file actions).
- [x] GUI (`src/app.h/.c`, `src/draw.c`): topbar Open File / Launch / Copy;
  live search field with Clear; list header/counts; app rows with glyph tiles,
  names, purposes, ready/missing dots/labels; selection/hover/zebra, wheel,
  scrollbar; empty/no-match states; Inspector with selected app,
  binary/status/path, launch command preview, file argument details, docs path,
  suite counts/root, session recent files and hints; shared file picker flow;
  detach-safe launching; command copy; Ctrl+R rescan.
- [x] CLI: `--list-apps` (tab-separated id/status/path/category/purpose with
  filter), `--launch APP [--file PATH]`; GUI `--suite-root`, `--filter`,
  `--select`, `--file`, `--theme`, `--width`/`--height`, `--render`,
  `--version`, `--help` with documented conflicts and exit codes.
- [x] Tests and builds: 27-check engine suite (gcc clean under `-Wall -Wextra`,
  ASan/UBSan + LeakSanitizer clean), 27-check native AndoC engine harness,
  14-check synthetic-WSLg GUI flow (command Copy with file, End/Home selection,
  picker cancel, filter, Enter launch of jsonpretty with a file and datepretty
  with child-window detection/cleanup, Clear preserving selection, second Esc
  clearing file, no-match, Ctrl+R, Ctrl+Q) passing on dev gcc, built Linux ELF
  and ASan/UBSan, and 44-check native CLI/render/window suite (list/status/
  filters/auto discovery/conflicts; native launch of datepretty and mdpretty
  with file + child-process verification; selected/file/missing/filtered/
  no-match/dark/minimum renders; window). Native `prettyhub.exe` about 1.06 MB,
  Linux ELF about 393 KB.
- [x] Round 44 persistent settings/recents (details above): XDG-style config
  (`theme`, `select`, up to 8 `recent` paths), GUI restore + save on exit,
  `--config`/`--no-config`/`--show-settings`/`--list-recents`/`--forget-recents`,
  atomic writes, sanitizing loader, tests and sizes above.
- [ ] v2 backlog: OS file associations and desktop "Open with" registration,
  prettybox mode launcher, custom per-app icons, clickable docs opening,
  install/update status, multi-file/per-app arguments, installer integration.

### docpretty (shipped v1 + v2 DOCX export/import)

Split Markdown document editor/preview, standalone HTML export and Word
`.docx` export/import. See [`docpretty/README.md`](docpretty/README.md). v2 items
(WYSIWYG formatting, print/PDF, find/replace, soft wrap) remain in the roadmap.

- [x] Engine (`src/doc.h/.c`): UTF-8 text buffer, selection (copy/cut/replace),
  cursor/word/line movement with goal column, snapshot undo/redo (200
  snapshots / 16 MiB, typing coalescing, redo clearing), dirty-vs-saved
  tracking, line/word/byte and cursor stats, line bounds, Markdown-to-HTML
  export walking mdpretty's AST (escaped text/attributes, title, headings,
  strong/em/del/code, lists/tasks, quotes, language-tagged code blocks,
  tables with alignment, links/images, hr, dark-mode stylesheet).
- [x] GUI (`src/app.h/.c`, `src/draw.c`): split source editor (line numbers,
  selection highlight, caret, horizontal/vertical follow, mouse click/drag,
  wheel, copy/cut/paste, Tab/Enter/backspace/delete, Shift+arrows,
  Ctrl+Home/End, Ctrl+A/Z/Y, Esc) + mdpretty-rendered scrolling preview +
  Inspector (path, saved/unsaved, counts, cursor, outline, Markdown
  cheatsheet, shortcut reference); Open/Save/Save As/New/Export prompts;
  atomic writes and dirty guards on close/quit/open/new; themes.
- [x] CLI: headless `--html FILE`, `--docx FILE`, `--import-docx FILE` and
  `--export-md INPUT [OUTPUT]` (alias `--to-md`; stdout export/import or file
  export with PNG asset extraction and layout/resources report), missing/read
  errors exit 1; GUI `--theme`, `--width`/`--height`, `--render`, optional
  positional FILE (Markdown or imported `.docx`), `--version`, `--help` with
  usage conflicts and exit codes.
- [x] v2 DOCX export (`src/docx.c`, `doc_export_docx`): Markdown AST to Office
  Open XML WordprocessingML package via shrinkpretty's reusable
  `archive_zip_pack`: `[Content_Types].xml`, root/document rels, `document.xml`,
  `styles.xml`, `numbering.xml`, `core.xml`, `app.xml` and deterministic
  manifest. Headings map to `Heading1`–`Heading6` outline styles; paragraphs;
  bold/italic/strike/inline-code runs (Consolas + shading); real external
  hyperlink relationships; code blocks as shaded per-line paragraphs; bullet/
  decimal/nested/task lists with distinct numbering ids, multi-level formats,
  `startOverride` for ordered starts 5+ and task `[x]`/`[ ]` prefixes; Quote
  and HorizontalRule border styles; real Word tables with `tblHeader`, cell
  borders/shading/widths and left/center/right alignment; images rendered as
  italic alt-text placeholders; escaped XML/Unicode text; US Letter section
  margins; deterministic bytes. Wired into GUI Ctrl+E when the export path ends
  `.docx` (atomic write) and headless `--docx FILE` binary stdout with
  missing/conflict exit codes; help/table and `--html` regression preserved.
- [x] v2 DOCX import (`src/docx_import.c`, `doc_import_docx`): reads `.docx`
  ZIP parts in memory via shrinkpretty's `archive_open`/`archive_read_entry`
  (no extraction to disk or macro execution), parses `word/document.xml`,
  optional `word/_rels/document.xml.rels` and optional `word/numbering.xml`
  with an original bounded XML DOM parser (local names/namespaces, named and
  numeric entities, UTF-8, CDATA/comments, 3M-node cap). Maps WordprocessingML
  to Markdown: `Heading1`–`Heading6`/`Title` → ATX headings; styled runs →
  bold/italic/both/strike/inline code with a stateful segment emitter that
  keeps adjacent/nested runs clean (`**bold *nested* text**`, no marker
  pileup) and escapes literal Markdown characters; `Hyperlink` relationships →
  `[text](url)` (angle-wrapped URLs with spaces/parens); `tab`/`br`/`cr`/
  no-break hyphens; consecutive code-style paragraphs (`CodeBlock`, `Code`,
  `SourceCode`, `HTMLPreformatted`, `Preformatted`) → fenced code blocks with
  dynamic backtick fence length; direct `w:numPr` plus parsed `numbering.xml`
  abstract levels/numFmt/start/`startOverride` (and `ListBullet`/`ListNumber`
  style-name fallback) → bullet/decimal/nested lists with per-level counters,
  ordered start values and `[x]`/`[ ]` task markers; `Quote`/`IntenseQuote`/
  `BlockText` → blockquotes; `HorizontalRule` → `---`; `w:tbl` → pipe tables
  (first row header, `w:jc` alignment separators, multi-paragraph cells joined
  with `<br>`, escaped pipes/newlines); fields/insertions/smart tags/content
  controls included, deletions (`w:del`) skipped; blocks separated correctly
  for paragraphs vs lists, consecutive lists joined tightly and different list
  types/ids separated by blank lines. Unsupported drawings/images/footnotes/
  comments/equations/custom objects are ignored or reduced to text.
  Integration: GUI Ctrl+O file picker now accepts `.docx` and imports into an
  unsaved Markdown buffer with a clear status (original Word file never
  overwritten; Ctrl+S prompts a Markdown path); headless `--import-docx FILE`
  writes Markdown to stdout with missing-value/conflict exit 2, corrupt/missing
  part/XML errors exit 1 with part-specific messages, and updated `--help`.
- [x] v2 Markdown export (`src/md_export.c`, `--export-md INPUT [OUT]` /
  `--to-md`): converts supported files into a Markdown file and appends a
  brief original-layout/resources report:
  - DOCX path reuses the XML importer with extended options: resolves
    `word/media/*` via document relationships, decodes embedded images with
    stb_image (PNG/JPEG/GIF/BMP/etc) and atomically writes normalized RGBA PNG
    assets beside the output as `<output-stem>-imageN.png` (deduplicated on
    relationship id, linked in original order with alt text from `docPr`);
    unsupported image data stays an alt-text placeholder with a skip note.
    Report includes source format; section count, page size twips with
    Letter/A4 note, margins top/right/bottom/left, header/footer/gutter,
    header/footer reference counts; heading counts H1–H6, paragraphs, list/
    task items, table count and dimensions, code blocks, blockquotes, rules,
    hyperlinks; paragraph/character styles used; fonts declared/referenced in
    document/styles/numbering/fontTable/theme XML; and each embedded image's
    file name, pixel dimensions, source media path and decoded channel count.
  - Raster image input (stb_image-decodable, extension or magic sniffed):
    re-encodes to RGBA PNG `<stem>-image1.png` beside the Markdown and creates
    title/alt heading + image link + report (original format/bytes, W×H px,
    source channels, exported PNG resource, no fonts).
  - Markdown/plain-text input (`.md`/`.markdown`/`.txt` or any NUL-free
    text-like file): original text preserved as Markdown, appended report gives
    source bytes/lines, word count, heading/list/table/code-block/blockquote/
    rule counts, linked-image/hyperlink counts, and notes that fonts/styles are
    not embedded; plain text reports lines with no embedded resources.
  - Output naming: `.docx`/`.txt`/image extension replaced with `.md`;
    `.md`/`.markdown` exports to `<stem>.export.md` (never overwrite source);
    explicit OUT supported, output/asset directory created. Atomic writes,
    stdout `wrote OUTPUT`. Distinct clear failure exit codes with specific
    stderr messages and no output written: **exit 1** I/O (missing input,
    write failure); **exit 2** usage/conflicts/extra positional/missing value;
    **exit 3** unsupported format (PDF/HTML/RTF/ODT/ODS/ODP/legacy Office/
    PPTX/XLSX/archives/unsupported image variants WebP/TIFF/SVG/EMF/WMF/ICO/
    AVIF/HEIC/JXL/unrecognized binary), naming the file/format and listing
    supported formats; **exit 4** damaged/corrupt input (bad/missing-part/
    malformed-XML DOCX, undecodable supported raster image, Markdown/text with
    binary/NUL data), with DOCX/image/text-specific explanations; **exit 5**
    password-protected/encrypted input (encrypted DOCX ZIP entries, PDF with
    `/Encrypt`, legacy/encrypted OLE compound Office files), advising to
    decrypt first. `--help` documents these codes. Existing `--import-docx`
    pure-stdout output stays unchanged (placeholders, no report).
- [x] Tests and builds: 78-check engine suite passing under gcc `-Wall -Wextra`
  and ASan/UBSan + LeakSanitizer; 78-check native AndoC engine harness; 11-check
  synthetic-WSLg GUI flow (selection + real clipboard copy, type/undo/redo +
  save verified on disk, HTML export prompt verified on disk, Save As prompt
  cancel, dirty title `*`, dirty New confirmation cancel, save after cancel,
  Ctrl+Q, untitled Ctrl+S prompt saving `untitled.md`, Ctrl+O picker cancel,
  clean Ctrl+Q) passing on dev gcc, built Linux ELF and ASan/UBSan; 20-check
  native CLI/render/window suite (re-run after DOCX integration: headless HTML
  export/error/usage cases; light/dark/minimum/empty/missing-input/README
  renders; window). New DOCX checks: 58-check Linux ELF suite (ZIP CRC, all
  XML/rels well-formedness, content types/core props, styles/runs/code blocks,
  nested/task/ordered lists and start overrides, quote/hr, 3×3 table header/
  alignment/cells, link rel, Unicode, deterministic bytes, empty/missing/
  conflict/help and HTML regression), 2-run gcc ASan/UBSan writer check
  (sample output byte-identical, empty package, zero diagnostics), 18-check
  native Windows suite (binary stdout, ZIP CRC, python-docx opening with 29
  paragraphs/3×3 table/title/UTF-8, deterministic, byte-identical to ELF,
  empty/error/conflict/help/HTML cases). Round 37 DOCX import adds: 48-check
  Linux ELF import suite (our exported sample H1–H6, bold/italic/both/strike/
  inline code, clean nested emphasis, Unicode, hard break, hyperlink rels,
  bullets/nested/tasks/ordered counters/startOverride=5, quote, fenced code
  grouping, table header/alignment/cells, hr, image placeholder; byte-stable
  `import→export→import`; imported Markdown through HTML export; separately
  python-docx generated fixture with Heading 1/Quote/ListBullet/ListNumber/
  table/Unicode/bold+italic; empty input; missing/non-ZIP/partless/malformed
  XML/malformed rels/no-body errors; conflicts/help; determinism), 4-run gcc
  ASan/UBSan importer check with zero findings, 24-check native Windows import
  suite (byte-identical to ELF for sample and python-docx fixture, feature/
  error/conflict/usage/help checks), native GUI `--render` of imported DOCX
  producing a 194,594-byte preview PNG; existing export suites 58 Linux + 18
  native and native CLI/render suite 20/20 still pass. Round 38 Markdown export
  adds: 51-check Linux ELF suite (DOCX with embedded PNG+JPEG+reused image
  extracting deduplicated RGBA PNGs, links/report page/sections/margins/styles/
  fonts/content counts/table dims/image sources+channels; no-image DOCX;
  standalone PNG/JPEG to Markdown+PNG+report; Markdown passthrough/stats/
  links/images/fonts; plain text; default `.export.md` naming for `.md`,
  `.md` replacement for `.txt`/`.docx`; `--to-md=` alias; nested output dirs;
  full error-code matrix: missing input exit 1; unsupported binary/PDF/PPTX/
  WebP exit 3; damaged DOCX missing-body-part/corrupt ZIP, damaged PNG,
  binary-in-text exit 4; encrypted DOCX, encrypted PDF and OLE compound input
  exit 5; specific messages and no output written; missing-value/extra-
  positional/conflicts exit 2; help; `--import-docx` regression), 4-run gcc
  ASan/UBSan export/image check clean and byte-identical report, 23-check
  native Windows suite (copied executable: DOCX/JPEG export, PNG dimensions,
  links/report, Markdown+PNG assets byte-identical to ELF, `.export.md`
  default, plain text, exit 1 missing input, exit 3 unsupported binary/PDF,
  exit 4 damaged DOCX/PNG, exit 5 encrypted DOCX/PDF, no failed outputs,
  missing-value/extra-positional/help). Re-ran existing 58-check Linux DOCX
  export, 48-check Linux import, 18-check native export, 24-check native
  import, 78-check engine and 20-check native CLI suites — all pass. Native
  `docpretty.exe` 1,668,096 bytes (~1.67 MB), Linux ELF 860,320 bytes (~860 KB),
  now 16 sources (adds md_export.c with mdpretty/gcc stb_image decode + shared
  stb_image_write PNG encoder and shrinkpretty ZIP/DEFLATE reuse).
- [x] Issue #3 fixes (round 41): `docx_import.c` XML parser double-free on
  malformed attributes removed (unclosed/unescaped XML now clean exit 4, no
  crash); optional `word/footnotes.xml` imported: in-body
  `w:footnoteReference`/`w:endnoteReference` -> `[^id]` markers, used
  definitions appended at end (`[^id]: text`, paragraphs joined, inline
  formatting/escaped literal Markdown preserved, separator and unused notes
  skipped, missing definition counted); export report mentions footnote
  reference/definition counts and missing definitions; OLE compound signature
  checked before `.docx` extension dispatch so OLE `.docx` exits 5 with
  password-protected/legacy message; docs document PowerShell scripting
  (`build.ps1 -Console`, `cmd /c`, `Start-Process -Wait`). Verified: 15-check
  Linux ELF issue3 suite, 13-check native Windows issue3 suite (malformed XML
  clean exit 4, footnotes byte-identical to ELF, OLE `.docx` exit 5), 6-run
  gcc ASan/UBSan+LeakSanitizer issue3 check clean plus 120 deterministic
  damaged-DOCX fuzz variants without crash/sanitizer findings; existing
  Markdown export 51 Linux + 23 native, DOCX import 48 Linux + 24 native,
  DOCX export 58 Linux + 18 native regressions pass. Final sizes native
  `docpretty.exe` 1,674,240 bytes, Linux ELF 866,848 bytes, 16 sources.
- [x] Find/replace (round 42): engine `doc_find`/`doc_replace_all` in doc.c/h:
  forward/backward literal search from selection end/start (or cursor),
  ASCII case-insensitive default or DOC_FIND_MATCH_CASE, optional
  DOC_FIND_WRAP boundary handling, UTF-8 byte-exact matches, match selection
  and returned start/length; replace-all non-overlapping mixed-case matches,
  empty deletion/expansion/shrink, identical/absent no-op without undo,
  atomic DOC_MAX_FILE check, one undo snapshot/redo, dirty/saved baseline
  semantics. GUI in app.c: Ctrl+F Find prompt (prefilled), F3 next/Shift+F3
  previous, typing replaces selected match, Ctrl+H two-prompt Replace all
  (find then replacement, may be empty), status messages, `--help` and
  docs updated. Verified: 50-check Linux engine suite (`-Wall -Wextra`) and
  ASan/UBSan + LeakSanitizer run clean, 50-check native Windows AndoC harness,
  synthetic X11 GUI flow exercising all shortcuts/replace-all/undo/redo/save
  (9 interactions across runs; later whole-driver reruns hit a WSLg synthetic
  input stall affecting the pre-existing GUI driver too). Existing DOCX
  export 58 Linux + 18 native, DOCX import 48 Linux + 24 native, Markdown
  export 51 Linux + 23 native, issue3 15 Linux + 13 native, engine 78 and
  native CLI suites pass. Final sizes native `docpretty.exe` 1,680,384 bytes,
  Linux ELF 874,216 bytes, 16 sources.
- [ ] v2 backlog: WYSIWYG rich-text formatting and direct block editing,
  print/PDF, spell-check, footnote/comment editing, soft-wrap
  source, multiple tabs, embedded images in HTML/DOCX export and image
  extraction during interactive import, DOCX macro/VBA or encrypted package
  support, table cell editing UI; Markdown export further converters (ODT,
  HTML, PPTX/XLSX, PDF-text/OCR) and embedded-font binary extraction remain
  backlog (current `--export-md` covers DOCX, raster images, Markdown/plain
  text with clear exit 3/4/5 errors for unsupported, damaged and encrypted
  inputs, and reports referenced fonts/embedded images).

### slidepretty (shipped v1 + v2 PPTX import/export and slide image export)

Markdown-slide presentation editor, 16:9 presenter and standalone HTML /
PowerPoint `.pptx` / PNG slide exporter, with `.pptx` import. See
[`slidepretty/README.md`](slidepretty/README.md). Remaining v2 items (direct
object editing/arbitrary shapes, native picture/table PowerPoint objects,
transitions/animations, speaker notes) stay in the roadmap.

- [x] Deck engine (`src/deck.h/.c`): Markdown-slide split on `---` lines
  (CRLF/padding tolerant, empty slides, separator-only input), canonical join,
  slide set/add/delete/move with bounds and 500-slide limit, first-line title
  extraction (heading/list/quote/code/plain/fallback), and standalone
  presentation HTML export using docpretty's reusable Markdown fragment
  converter (16:9 sections, inline CSS, nav buttons/counter, arrow/space/
  PageUp/PageDown/Home/End keys, fullscreen button/F key, fit transform,
  print stylesheet, escaped title).
- [x] GUI (`src/app.h/.c`, `src/draw.c`): slide sidebar with numbered titles
  and Add/Delete/Up/Down buttons plus click selection; 16:9 slide canvas from
  mdpretty layout ops with accent decorations and overflow warnings;
  current-slide Markdown editor reusing docpretty's Doc engine (selection,
  mouse drag, clipboard, undo/redo, line numbers, horizontal follow);
  presentation mode (F5/Esc, arrows/space/PageUp/PageDown/Home/End, slide-half
  clicks, wheel); Ctrl+Enter add, Ctrl+Shift+D delete, Ctrl+Up/Down move,
  Ctrl+PageUp/PageDown select; Open/Save/Save As/New/Export prompts, atomic
  writes, dirty guards; Inspector.
- [x] CLI: headless `--html FILE` and `--pptx FILE` (stdout HTML / binary
  PresentationML, exit 1 on read/split/export error, conflicts exit 2); GUI
  optional positional FILE, `--present`, `--theme`, `--width`/`--height`,
  `--render`, `--version`, `--help` with documented conflicts and exit codes.
- [x] v2 PowerPoint `.pptx` export (`src/pptx.c`, `deck_export_pptx`): each
  deck slide becomes a 16:9 PresentationML slide via shrinkpretty's
  `archive_zip_pack` (deterministic ZIP): `[Content_Types].xml`, root rels,
  core/app props/manifest, `ppt/presentation.xml` (16:9 12192000×6858000,
  sldMasterId, sldId 256+N list), presentation rels (master/theme/slides),
  original theme1.xml (colour/font/format schemes), slideMaster1.xml + rels,
  blank slideLayout1.xml + rels, per-slide `slideN.xml` + rels. Each slide
  has a Title text box (first-line deck title, bold Georgia, responsive
  32/28/24pt) and Content text box (first heading/paragraph omitted when used
  as title). Markdown body maps to styled DrawingML paragraphs/runs: headings
  26/24/22/20pt bold; bold/italic/strike/Consolas inline-code runs; link
  text + URL suffix in accent colour/underline; nested bullet/ordered/task
  list markers with indentation and ☑/☐ glyphs; italic blockquotes with quote
  glyph; per-line Consolas 14pt code blocks; horizontal-rule glyph lines;
  tables as pipe-separated rows with bold headers; image alt-text
  placeholders; Unicode/XML escaping; theme colours/fonts, 16:9 screen size,
  `normAutofit` text boxes. Wired into GUI Ctrl+E when export path ends
  `.pptx` (atomic write, status reports PPTX bytes) and headless `--pptx FILE`
  binary stdout; `--html` remains the default derived extension and previous
  HTML/help tests pass.
- [x] v2 PowerPoint `.pptx` import (`src/pptx_import.c`, `deck_import_pptx`):
  opens ZIP via shrinkpretty `archive_open`/`archive_read_entry` (no
  extraction/macros), parses package XML with an original DOM parser
  preserving full attribute names, resolves `ppt/presentation.xml` sldIdLst
  order through `ppt/_rels/presentation.xml.rels` and reads each slide.
  Recognizes title shapes (`p:ph type="title|ctrTitle"` or name `Title`) and
  body text from Content/other placeholders and custom text boxes (`p:sp` /
  `p:txBody/a:p`). Recovers emphasis runs (bold/italic/strike, Consolas code),
  blockquote glyphs, fenced code blocks from consecutive Consolas 14pt
  paragraphs preserving indentation, literal bullet/ordered/task markers back
  to nested Markdown lists/tasks, horizontal-rule glyphs, large bold headings,
  table text rows, Unicode/XML entity escaping; writes `# Title` plus body
  blocks per slide and joins with `---`. External hyperlinks remain visible
  text (URL suffix for exported links), pictures/charts/SmartArt ignored.
  Wired into headless `--import-pptx FILE` (Markdown deck on stdout) and GUI
  Ctrl+O `.pptx` (picker filter includes pptx; imported deck is unsaved
  untitled Markdown; Ctrl+S prompts .md). Clear classification: missing input
  exit 1; non-pptx to import exit 3 unsupported; non-ZIP/missing presentation/
  malformed XML/empty slide list/missing slide part/zero-slide deck exit 4
  damaged with parser details; encrypted ZIP entries and OLE compound
  containers exit 5 password-protected/encrypted with decrypt-first guidance.
- [x] v2 slide image directory export (`slide_export_deck_pngs` in draw.c,
  CLI `--export-images DIR FILE` alias `--images`): headless offscreen
  rendering (no window/X server, only fonts needed); accepts `.pptx` (imports
  to Markdown first) or Markdown/plain-text `.md/.markdown/.txt/.text/.log/
  .slides`/text-like decks; writes deterministic `slide-01.png` …
  `slide-NN.png` at 1280×720 RGBA PNG (8-bit, opaque, chunk CRC valid) via
  stb_image_write; creates nested output dirs, overwrites existing files,
  stdout `exported N slide images (1280x720 PNG) to DIR`. Each slide is laid
  out at 1280px with mdpretty layout and drawn on a clean 16:9 theme card
  with soft corner accent circles, full heading/emphasis/code/table/quote/
  relative-image rendering; `--theme dark` yields dark slide backgrounds.
  Input classification for image export: missing/unreadable/blocked output
  exit 1; non-PDF HTML/RTF/Office/archive/image/unknown binary/DOCX/PPTX-
  without-import exit 3 unsupported; non-ZIP or missing/malformed PPTX parts/
  zero-slide deck or text deck with binary/NUL data exit 4 damaged; encrypted
  PPTX ZIP, PDF with `/Encrypt`, or OLE compound Office doc exit 5
  password-protected/encrypted; rejected inputs create no PNG directory.
  Usage errors (missing dir/file, empty dir, extra positional, conflicts with
  headless modes/--render/--present) exit 2; help documents codes 3/4/5.
- [x] Tests and builds: 51-check deck engine suite and 78-check docpretty
  engine recheck passing under gcc `-Wall -Wextra` and ASan/UBSan +
  LeakSanitizer; 51-check native AndoC engine harness; 15-check synthetic-WSLg
  GUI flow (slide copy, sidebar clicks, Ctrl+PageDown, F5 presentation
  navigation, Ctrl+Up reorder + Ctrl+S on disk, Ctrl+Enter add with dirty `*`
  and save check, Ctrl+Shift+D delete, Ctrl+E HTML export section count,
  Save As/Open picker cancels, dirty New guard cancel, save after cancel,
  Ctrl+Q) passing on dev gcc, built Linux ELF and ASan/UBSan; 24-check native
  CLI/render/window suite (headless export/errors/usage; edit/presentation/
  dark/minimum/empty/missing-input/image-slide/README renders; edit and
  presentation window launches). Round 39 PPTX export adds: 60-check Linux ELF
  structural suite (20 ZIP parts/CRC, all XML/relationships well-formed,
  content types, 16:9 sldSz, slide ids/rels, core/app props, deterministic
  bytes; Title/Content split, skipped title heading, Unicode, bold/italic/
  strike/Consolas/link-color runs, title styling; bullets/nested/tasks/
  ordered; quote/code/table content and Consolas 14pt indented code runs;
  XML-special title escape; empty deck one valid slide; missing/extra/conflict
  exit codes/help; HTML regression), 1-run gcc ASan/UBSan exporter check
  (generated package CRC/XML re-parsed, zero diagnostics), 23-check native
  Windows suite via python-pptx (native output byte-identical to ELF; opens 4
  slides at 12192000×6858000 with Title+Content shapes, core title/author,
  titles including `<>&`, bold/italic/Consolas runs, link URL, Unicode,
  bullets/nested/tasks/ordered, quote/code/table, deterministic, empty deck,
  exit-1/exit-2 error/conflict/help, HTML regression); existing 51-check
  engine and 24-check native CLI/render suites re-run pass. Round 40 PPTX
  import + slide image export adds: 33-check Linux ELF import suite (rich
  exported PPTX round-trip titles/inline styles/link text/Unicode/lists/
  tasks/quote/code/table rows/XML-special title, second-generation import
  stability; generic python-pptx placeholders, nested levels, text boxes and
  blank-layout slide; missing input exit 1; non-ZIP/missing presentation/
  malformed XML/no slides/missing slide part exit 4 with specific messages;
  encrypted PPTX + OLE exit 5; non-PPTX import exit 3; usage/conflicts exit 2;
  help), 7-run gcc ASan/UBSan + LeakSanitizer importer check clean with no
  leaks, 43-check Linux ELF slide image export suite (4 PNGs exact names/
  signature/chunk CRC/IHDR 1280×720 8-bit RGBA opaque/distinct bytes/full
  canvas size/light background; dark-theme dark background; PPTX generic and
  rich inputs to images; relative-image example deck; nested output directory;
  single empty slide; existing dir reuse; blocked path exit 1; unsupported
  PDF/HTML/DOCX/unknown binary exit 3 with specific messages; damaged PPTX/
  binary-NUL Markdown exit 4; encrypted PPTX/PDF/OLE exit 5, all with no
  output directory; usage/conflict/missing dir exit 2; help), 28-check native
  Windows suite via Pillow (native import Markdown byte-identical to ELF;
  imported titles/styles/structure; image export from Markdown and PPTX →
  4 distinct non-trivial PNGs decoded 1280×720 RGBA; light/dark backgrounds;
  exit 1/3/4/5 error cases with specific messages and no output dir; usage/
  conflict/help). Existing 60-check Linux PPTX export, 23-check native PPTX
  export, 51-check engine and 24-check native CLI/render suites all re-run
  pass. Native `slidepretty.exe` 1,665,536 bytes (~1.67 MB), Linux ELF
  851,032 bytes (~851 KB), 16 sources (adds pptx_import.c and keeps
  shrinkpretty archive.c/deflate.c).
- [x] Issue #4 fix (round 42): removed the same XML parser double-free in
  `pptx_import.c` attribute-loop error paths (element name freed once after
  the loop); malformed attribute values/names or truncated tags in
  presentation/slide/relationships/master XML now return clean exit 4
  damaged with parser detail for `--import-pptx` and `--export-images`,
  without native heap corruption or any output. Verified: 10-check Linux ELF
  issue4 suite, 17-check native Windows issue4 suite (five damaged fixtures
  through import and image export plus valid regressions), 7-run gcc
  ASan/UBSan+LeakSanitizer importer clean and 150 deterministic damaged-PPTX
  fuzz variants with zero sanitizer/crash/hang findings. Remaining round-trip
  fidelity notes from #4 (tables as text rows, image alt placeholders, no
  media part) are addressed by the round 43 work below. Round 42 final sizes
  were native `slidepretty.exe` 1,668,608 bytes, Linux ELF 854,536 bytes,
  16 sources.
- [x] Round 43 issue #4 round-trip fidelity: PPTX export embeds decodable
  local raster images (`src/pptx.c`): resolves relative/`file://` and
  percent-encoded URLs via `deck_export_pptx_ex` base dir, decodes with
  stb_image, normalizes to RGBA PNG with stb_image_write, deduplicates by URL
  into `ppt/media/imageN.png`, declares PNG in content types, adds per-slide
  image relationships and real DrawingML `<p:pic>` shapes (alt text, `a:blip
  r:embed`, positioned/scaled image strip) while omitting the old placeholder
  text; unresolvable/remote images remain placeholders with no media part.
  CLI `--pptx` and GUI Ctrl+E pass the deck directory. Import
  (`src/pptx_import.c`): reads per-slide rels, resolves picture relationships,
  decodes embedded media with stb_image and writes normalized RGBA PNGs beside
  the input as `<stem>-imageN.png` (dedup per media part), links them as
  `![alt](file)` in slide order, keeps undecodable images as placeholders;
  reconstructs consecutive pipe-separated paragraphs (`"  |  "`) into
  Markdown pipe tables (multi-row header/delimiter/body and bold header-only),
  flushing pending fenced code correctly; GUI imported decks keep the source
  directory as relative image base. Verified: 37-check Linux ELF roundtrip
  suite (relative example sunset picture embedded and re-imported, multi-image
  deck with dedup/order/alt/rIds/missing placeholder, full table restoration,
  second-generation roundtrip, generic python-pptx `add_picture` fixture,
  PPTX->slide PNG export with picture); 2 exports + 5 imports under gcc
  ASan/UBSan+LeakSanitizer clean; 21-check native Windows suite via
  python-pptx/Pillow (native multi-image export byte-identical to ELF, real
  PICTURE shapes with PNG blobs/dimensions/alt/rIds, extracted RGBA assets,
  byte-identical import Markdown, examples, placeholder fallback); existing
  suites re-run pass: PPTX export 60 Linux + 23 native, PPTX import 33, slide
  image export 43, issue4 10 Linux + 17 native, native features 28, deck
  engine 51. Final sizes native `slidepretty.exe` 1,688,064 bytes (~1.69 MB),
  Linux ELF 878,464 bytes (~878 KB), 16 sources.
- [ ] v2 backlog: direct slide-object editing and arbitrary/movable shapes,
  native PowerPoint table objects (tables export as text rows and are
  reconstructed heuristically on import), SmartArt/charts,
  templates/themes beyond app light/dark/PPTX theme, transitions and
  animations, speaker notes, per-slide undo across switches and deck-level
  undo for add/delete/move, OS borderless fullscreen in the GUI.

## Desktop utility apps

Each item lists the GNU/Unix counterparts it replaces.

- [x] **filepretty** — dual-pane file manager: `ls`, `cp`, `mv`, `rm`,
  `mkdir`, `touch`, folder find/filter. Preview pane (images/text via shared
  engines), chunked copy/move progress jobs, permissions dialog with
  confirmation, rename, new folder/file, filename filter, in-session recent
  locations and history. Shipped (see *Recently shipped applications*); the
  cross-app "Open with…" launcher and persistent recent/config store remain
  under sections 2–3.
- [x] **diffpretty** — `diff`, `cmp`: side-by-side and unified views with
  word/line highlights, next/previous change, copy change left↔right with
  dirty guard + atomic save, binary summaries, recursive directory comparison,
  file/folder pickers and CLI/render modes. Shipped (see *Recently shipped
  applications*); opening files from editpretty/filepretty remains under
  cross-app integration and IDE work.
- [x] **hexpretty** — `xxd`, `od`, `hexdump`: hex + ASCII view with offsets,
  cursor byte cell and ASCII column; edit mode with two-nibble byte patching,
  undo/redo, dirty guards and atomic save (read-only by default); decimal/0x
  goto; hex or quoted-text search with `F3` next and wrap; `BACKSPACE`/arrow
  navigation; endianness Inspector; in-memory annotations with gutter markers.
  Shipped (see *Recently shipped applications*); insert/delete, selection
  clipboard, persistent annotations and file watching remain out of scope or
  backlog.
- [x] **searchpretty** — `grep`, `find`, `locate`: live text/glob/regex content
  search, file-name/size/date filters, sorted result list with highlighted
  excerpts and ±6-line context preview, folder/rescan/open topbar, caps for
  responsiveness, and open-in-editpretty at the matched line. Shipped (see
  *Recently shipped applications*); the editpretty-side project-search panel
  and replace-in-files remain backlog under the IDE section.
- [x] **dupretty** — `du`, `df`, `ls -S`: progressive folder scan with
  logical sizes, treemap and two-ring sunburst views, largest-file list,
  folder drill-down/back/reveal, Inspector with category legend, and
  confirmed symlink-safe recursive delete with rescan. Shipped (see *Recently
  shipped applications*); allocated-block/volume reporting, multi-select,
  trash and cross-app actions remain backlog.
- [x] **tablepretty (table mode)** — `sort`, `cut`, `join`, `paste`, `uniq`,
  `wc`, `column`, and CSV/TSV table work: virtualized grid, live filter/search,
  numeric-aware sort, column selection, Unique/Keep/Delete/Join, copy/paste
  column, undo/redo, Inspector, native/Linux builds and tests. Shipped (see
  *Recently shipped applications*); the spreadsheet face and `.ptable`/`.xlsx`
  continue under Office apps below.
- [x] **sedpretty** — `sed`, `tr`, bulk-rename/replace: dry-run-first find and
  replace across files/folders with a from-scratch byte-oriented regex engine
  (or literal mode), case/All/First/EOL options, capture replacements,
  immediate preview list with statuses/counts, before/after changed-line and
  old/new rename Preview panel, confirmed atomic apply, rename conflict
  detection, one-step undo and sample files; see *Recently shipped
  applications* and `sedpretty/README.md`. Backlog: braces/lazy quantifiers,
  Unicode, lookaround, newline insertion, encoding conversion, chain/swap
  rename resolution, multi-step undo, headless CLI write mode.
- [x] **logpretty** — `tail`, `head`, follow/filter: single-pane live log
  viewer with 100 ms follow polling, `--tail N`/`--all`, pause/resume,
  rotation reload, read-error retry, severity colors and toggle chips, live
  text filter, timestamp separation, raw-line clipboard copy, Inspector and
  headless `--render`; see *Recently shipped applications* and
  `logpretty/README.md`. Backlog: split view for two logs, regex/highlight
  marks and timestamp/time-range filters.
- [x] **checksumpretty** — `md5sum`, `sha*sum`, `cmp`-style verification:
  from-scratch streaming MD5/SHA-1/SHA-256/SHA-512, recursive file/folder
  hashing (symlink-safe, sorted, 20k cap), GNU-style manifest load/save with
  relative paths and mixed algorithms, progressive GUI hashing/verification
  with progress bar/status pills/Inspector, headless `--write-manifest` and
  `--verify-manifest` CLI, examples/screenshots, plus 58 engine checks (gcc +
  ASan/UBSan + LeakSanitizer), 23 native engine checks, 15 GUI checks
  (dev/ELF/ASan) and 25 native CLI/render/window checks. Shipped (see
  *Recently shipped applications* and `checksumpretty/README.md`); merging into
  filepretty as a pane/mode and extra compare/filter options remain backlog.
- [x] **toppretty** — `ps`, `top`, `kill`, `free`, `uptime`: WSL/Linux procfs
  process/system overview with from-scratch procfs reader, CPU delta and
  memory/swap/load/uptime summary, sortable filterable process table,
  parent/child tree with ancestor-preserving filters, pause/resume refresh,
  TERM/KILL/HUP/INT with confirmation and PID-1 refusal, fixture/custom-root
  signal isolation, clipboard copy, Inspector and a deterministic fixture root
  (`examples/proc-sample`) for native mode; see *Recently shipped applications*
  and `toppretty/README.md`. Optional backlog: threads, IO/disk/network charts,
  renice/kill-all, native Windows backend, persisted presets.
- [x] **jsonpretty** — practical read-only data inspector: strict JSON parser
  with line/column errors, compact/2/4/tab formatter, expandable tree with
  value previews, syntax-colored Source view, path query bar, clipboard copy,
  structural Diff (Added/Removed/Changed, 5000-row cap), Inspector and headless
  `--check`/`--format`/`--compact`/`--query`; see *Recently shipped
  applications* and `jsonpretty/README.md`. Backlog: YAML/TOML, JSON5,
  jq-style expressions, key sorting, editing/save, Expand-all, whole-doc copy.
- [x] **bcpretty / unitspretty** — one app serving the calculator/units slot:
  from-scratch recursive-descent expression parser/evaluator (decimals/scientific
  literals, `+ - * / % ^`, unary signs, parentheses, right-associative power
  binding tighter than unary minus, constants pi/e/tau/phi, `ans`, 27 one-argument
  and 5 two-argument functions with domain/arity/finite checks, case-sensitive
  variable assignment up to 64 variables, 12-digit formatting); curated
  14-dimension unit table with aliases (length, mass, time, temperature,
  information, area, volume, speed, angle, pressure, energy, power, force,
  frequency), affine temperature conversions, same-dimension `+`/`-` keeping
  the left unit, scalar `*`/`/`, `to` conversions and explicit errors; Calculator
  and Units views with focused expression row, result card, 20-entry selectable
  history/scrolling, variables/unit Inspector, clipboard copy and Reset;
  headless `--eval`/`--convert`, GUI `--view`/`--expr`/`--render`; see *Recently
  shipped applications* and `bcpretty/README.md`. Covers both `bcpretty` and
  `unitspretty` functionality in one app (no separate `unitspretty` binary).
  Backlog: hex/binary/RPN modes, statement lists, user functions, arbitrary
  precision, complex/bitwise ops, currencies/live rates, full compound-unit
  algebra and auto-prefix selection, configurable month/year factors.
- [x] **datepretty / calpretty** — one app serving the calendar/date-calculation
  slot: UTC month calendar with ISO week numbers, day/week/month/year navigation,
  wheel month changes and Inspector details; from-scratch date expression
  evaluator (`now`, `today`, strict dates/times, fixed offsets, duration `+`/`-`
  with calendar-clamped months/years, `A to B` and `A - B` differences, 20-entry
  history, error states, headless `--eval`); monotonic stopwatch with
  Start/Pause/Lap/Reset, splits and total laps; CLI `--view`/`--date`/`--expr`/
  `--render`; see *Recently shipped applications* and `datepretty/README.md`.
  Covers both `datepretty` and `calpretty` functionality in one app (no separate
  `calpretty` binary). Backlog: local/IANA zones + DST, countdown/alarm, events/
  holidays, week-start option, multi-month year view, history persistence,
  verbal date parsing, fractional seconds.
- [x] **netpretty** — network utilities slot, shipped as a socket table viewer
  and plain-HTTP header/response inspector: parses Linux /proc/net/{tcp,tcp6,
  udp,udp6} with IPv4/IPv6 hex decoding and RFC 5952 formatting, TCP/UDP state
  names, PID/command mapping via /proc/<pid>/fd or fixture pid-inodes, sorting
  and case-insensitive filtering; fixture under examples/net-sample; Virtualized
  table UI with refresh preserving selection and clipboard copy; from-scratch
  plain-HTTP client (GET/HEAD prefix, URL parser, bracketed IPv6, nonblocking
  connect/send/read with 5-second timeout, raw response up to 4 MiB,
  status/header/body split, Content-Type, resolved address, elapsed, truncation
  reporting, in-app errors) with status pill, raw line viewer, Copy and
  Inspector; CLI --list-sockets/--headers/--fetch, --proc-root/--filter/--url,
  --view/--render; see *Recently shipped applications* and
  `netpretty/README.md`. Backlog: HTTPS/TLS, HTTP/2, chunked/compression
  decoding, redirect following, POST/custom headers, DNS/ping diagnostics,
  unix sockets, auto-refresh/live follow, process socket ownership beyond
  inode mapping, BSD/macOS proc tables, packet capture. Not implemented as
  part of v1.

## Planned interactive shell and terminal: `ascpretty` (not yet implemented)

`ascpretty` is a new optional Pretty Suite application: a from-scratch,
Bash-compatible interactive shell/terminal front end that ships alongside the
windowless `shellpretty` engine and `prettybox` applets. It is the missing glue
for launching a shellpretty session in GUI mode and getting a usable Unix-like
terminal on Linux, macOS and Windows (AndoC BP/BX targets only). The existing
agent-friendly script modes and direct `shellpretty`/`shellpretty.exe` launch
paths stay untouched: `ascpretty` must never become a prerequisite for them,
replace them, or change their windowless behaviour.

- [ ] **New `ascpretty/` application.** A shared-`prettyui` (`pui`) GUI
  terminal executable built for native Windows (BP/BX) and Linux/macOS
  toolchains, with the standard suite layout, build scripts, installer entry,
  docs and tests. `ascpretty` is the interactive GUI host; `shellpretty`
  remains the reusable, headless shell engine.
- [ ] **Shellpretty as the interactive engine.** Drive the existing
  `shellpretty` parser, expansion, builtins, redirections, pipelines,
  functions, traps and exit-status handling from an interactive session
  without forking the language into a second implementation. Keep `prettybox`
  applet fallback, PATH lookup and external-command execution consistent with
  both existing direct launch paths.
- [ ] **Interactive shell loop.** Prompting (`PS1`/simple default), reading
  commands from the terminal, multiline continuation for unclosed quotes,
  groups and compound commands, persistent history in the prettysuite config
  location, history navigation/search, completion for builtins, commands,
  paths and prettybox modes, and predictable `exit`/EOF/trap behaviour.
- [ ] **Real terminal session glue.** Attach `shellpretty`/child commands to a
  console or pseudo-terminal per platform (Windows ConPTY/BP or equivalent;
  POSIX PTY on Linux/macOS), consume terminal output as a byte stream instead
  of captured one-shot files, propagate terminal dimensions, UTF-8 input,
  environment and exit status, and keep shell state inside the live session.
  This is the bridge from the existing script-oriented engine to a usable
  terminal and must report unsupported host facilities explicitly rather than
  pretending success.
- [ ] **ANSI/VT terminal emulation.** A from-scratch screen model and parser
  covering printable Unicode/wide cells, cursor motion, erase/scroll regions,
  SGR colors and shared light/dark palettes, alternate screen, carriage
  return/backspace/tabs, line wrapping and resize/reflow, plus bounded main
  scrollback. It renders in `pui` rather than delegating to a host terminal,
  browser or PowerShell/cmd.exe.
- [ ] **Interactive terminal UX.** Keyboard input including control keys and
  shortcuts, bracketed-paste-safe clipboard copy/paste, mouse selection,
  scrollback navigation, find in scrollback, title/working-directory
  reporting, theme toggle and clean suspend/close/exit. Only the existing
  synthetic-input hooks and local configuration are used; no telemetry,
  network service or D-Bus dependency.
- [ ] **Shell semantics parity for interactive use.** Cover Bash-compatible
  quoting, variables, command substitution, pipelines/status variables,
  functions, aliases where supported, job control basics (foreground process
  groups, Ctrl+C interrupt, Ctrl+D EOF), and integration tests running the
  same fixtures through `shellpretty` scripts, direct launches and interactive
  `ascpretty` sessions. Explicitly document the supported Bash subset and any
  intentional gaps.
- [ ] **Optional-shell installation.** `ascpretty` can be selected as an
  optional default/login shell on each supported platform without modifying
  an existing user's login shell automatically. Installer aliases, profile
  snippets and docs are opt-in; removing or declining `ascpretty` leaves every
  current `shellpretty` script/direct invocation unchanged.
- [ ] **Verification.** Engine/session unit tests, raw-terminal-stream parser
  fixtures, UTF-8/wide-glyph and resize tests, synthetic GUI typing/run/
  scroll/copy/resize scenarios, Windows BP/BX native build and Linux/macOS
  builds where available, ASan/UBSan runs, large-output performance checks
  and a parity suite against the existing headless launch paths. Until these
  land, `ascpretty` is planned work only and is not advertised as shipped.

## `prettybox`: BusyBox-style CLI binary (v1 shipped)

**Round 254 addition:** the original **`neobalrog`** system-information fetch applet joins prettybox as mode 69, with Pretty Suite gem artwork, OS/kernel/architecture/uptime/shell/terminal/CPU/memory/runtime fields on Linux and native Windows BP, ANSI color, plain and `--json` output. No external neofetch dependency is used.

A single multi-call executable, compiled with AndoC, providing CLI-only GNU
utility modes for scripting and "pretty-only" installs, with no GUI. **v1 is
implemented and verified** (see *Recently shipped applications* and
[`prettybox/README.md`](prettybox/README.md)); the checkboxes below record the
roadmap scope.

- [x] Multi-call dispatch: if `argv[0]` basename matches a known utility (or
  the `pretty<name>` alias form), run that mode; otherwise select from the
  first argument (`prettybox wc ...`) or `--mode`/`-m`; `--list` shows modes.
- [x] `--help`, `--version`, per-mode `--help`; exit codes and stdout/stderr
  follow normal Unix conventions.
- [x] v1 modes (scripting primitives and small text/file helpers):
  `echo`, `printf`, `true`, `false`, `yes`, `seq`, `sleep`, `tee`, `test`/`[`,
  `expr`, `basename`, `dirname`, `realpath`, `readlink`, `pwd`, `env`,
  `printenv`, `mktemp`, `uname`, `id`, `whoami`, `date`, `wc`, `head`, `tail`,
  `cut`, `tr`, `sort`, `uniq`, `paste`, `join`, `comm`, `base64`, `base32`,
  `md5sum`, `sha1sum`, `sha256sum`, `sha512sum`, `od`, `hexdump`/`xxd`-style
  output, and `chmod`/`chown`/`mkdir`/`rm`/`cp`/`mv`/`ln` for scripting.
- [x] v2 search, comparison/disk, stream-editor, awk and archive subsets for
  scripting-heavy filters: `grep`, `find`, `xargs`, `cmp`, `diff`, `stat`,
  `du`, `df`, `sed`, `awk`, `gzip`/`gunzip`/`zcat`, `tar`, `zip`, `unzip`
  shipped with practical options and tests (see *Recently shipped applications*
  and `prettybox/README.md`).
- [ ] Extended v2 options remain backlog: extended `awk` (user functions,
  getline, redirection/pipes/system, multidimensional subscripts), extended
  `sed` commands/backreferences/options, extended `df` options, extended
  archive options and safe extraction edge cases (see prettybox README
  limits).
- [x] Installer creates alias symlinks/wrappers in a private Pretty Suite
  `PATH` (`install.ps1` `.cmd` wrappers, `install.sh` relative symlinks for all
  69 modes), and sourceable `env-pretty` profile helpers let a pretty-only
  environment use either `prettybox <mode>` or direct utility names.
- [x] Tests: reference output for common flags, edge cases, pipelines, binary
  data, large files, and strict no-GPL-dependency checks (system coreutils
  uutils 0.10.0 + util-linux xxd/hexdump + hashlib; see prettybox README).
- [ ] Not a shell: `prettybox` is a multi-call tool, not an interactive shell;
  `/bin/sh` remains an OS/WSL dependency for now. (Principle holds in v1.)

## Office apps (small and focused)

- [x] **tablepretty + spreadsheet** — one app, two faces (table mode, spreadsheet face and `.xlsx` interoperability shipped):
  - [x] Table mode: sort/filter/search, column selection, CSV/TSV/DSV import
    and export, `cut`/`join`/`paste`/`uniq`/`column`-style transformations
    (Keep/Delete column, Join, Copy/Paste column, Unique), undo/redo and
    Inspector. Shipped.
  - [x] Spreadsheet mode: editable multi-sheet workbook grid with variable
    column/row sizes, formula bar, cell editing, formats, formulas and
    recalculation, row/column insert/delete with reference rewriting, TSV range
    clipboard, sheet tabs, resize dragging, 24-snapshot undo/redo, dirty guard,
    `.ptable` own format and CSV/TSV/PSV import/export, `--sheet`/`.ptable`
    launch. Shipped (see *Recently shipped applications* and
    `tablepretty/README.md`).
  - [x] `.xlsx` (OOXML) import/export using shrinkpretty's ZIP/DEFLATE + XML
    subset with `archive_zip_pack`, sheet names/order/active tab, shared/inline
    strings, formulas, dates, booleans, formats, widths/heights; openpyxl
    cross-checks and GUI/CLI tests shipped (see *Recently shipped
    applications* and `tablepretty/README.md`). ODS and macros/pivot
    tables/cloud/internet remain out of scope.
- [x] **docpretty** (v1) — Markdown-style document workspace: headings, lists,
  tables, images, bold/italic (rendered preview via mdpretty's parser/layout),
  editable source, selection/cursor/clipboard, undo/redo, Inspector/outline,
  Open/Save/Save As with atomic writes and dirty guards, HTML export (plus
  headless `--html`), split editor/preview UI. See *Recently shipped
  applications* and `docpretty/README.md`.
- [ ] **docpretty** v2 — direct rich-text/WYSIWYG editing and formatting
  controls, simple `.docx` import/export, print/PDF, find/replace, soft wrap,
  spell-check/footnotes and further document polish.
- [x] **slidepretty** (v1) — simple Markdown-slide presentation editor and
  presenter: slides with text/lists/images/tables/code, `---` splitting,
  numbered slide list with Add/Delete/Up/Down and reorder shortcuts, 16:9 slide
  canvas from mdpretty's parser/layout, current-slide Markdown editor,
  F5 presentation navigation, atomic deck files and dirty guards, standalone
  HTML presentation export (keyboard navigation/fullscreen/print) and headless
  `--html`. See *Recently shipped applications* and `slidepretty/README.md`.
- [ ] **slidepretty** v2 — OOXML `.pptx` import/export, object editing and
  arbitrary shapes, templates/themes, transitions/animations, speaker notes,
  deck-level undo and OS borderless fullscreen.
- [x] **Documents with existing tools:** Markdown writing and preview stay in
  editpretty + mdpretty; docpretty reuses those engines (mdpretty's
  `md.c`/`layout.c`) rather than duplicating Markdown parsing.
- [ ] Out of scope: video editor, professional raster/vector image editor,
  PDF editor/creator, full Microsoft Office compatibility, macros, cloud/real-
  time collaboration.

## editpretty as the IDE workbench

Grow editpretty from a single-file editor into a light IDE that wires the
other small pretty apps together (still small, still pure C):

- [ ] Shared project sidebar/file tree (filepretty engine) with open/recent
  files and "Open with…".
- [ ] Multiple editor tabs and recent files; preserve single-buffer
  simplicity underneath.
- [ ] Project-wide search and replace inside editpretty (searchpretty/sedpretty
  engines) with results and jump-to-match. searchpretty v1 and editpretty's
  `--line` hand-off are shipped; an embedded panel and replace remain open.
- [ ] Diff view (diffpretty) for external changes or file comparisons; open
  selected files from the file tree; binary files hand off to hexpretty.
- [ ] Build/task panel already started with AndoC; extend to project builds,
  run tasks, compiler presets and an output/log drawer. Integrate `prettybox`
  for build helper commands where appropriate.
- [ ] Markdown preview and image preview modes (mdpretty/layout and paintpretty
  preview engines) alongside code.
- [ ] Configuration/settings (recent files, associations, editor font, theme)
  in shared XDG config.
- [ ] Optional later: outline/symbol navigation, simple completion helpers,
  integrated terminal view; avoid becoming a heavyweight language-platform.

## Cross-cutting UX, performance and accessibility

Follow-ups raised from prettysuite user feedback. The scale and damage/present
APIs should be part of `prettyui` so all apps get them consistently.

- [ ] **High-DPI scaling.** There is no UI scale factor today, and BX maps X
  pixels to screen pixels, so 4K / 200% Windows displays will look tiny.
  Detect a scale from the X server's pixel-vs-millimetre screen size and/or a
  `PRETTY_SCALE` environment variable; scale layout, font sizes, icons,
  hit-testing, window geometry and canvas presentation. Verify at 100%, 150%
  and 200% on native Windows and X11.
- [ ] **Partial redraws.** `x11_present` currently uploads the whole frame on
  every change. Add a "present only this rectangle" call plus damage tracking;
  use it for cursor blink, typing and other small UI changes, with the current
  full-frame upload as a correctness fallback. Measure with typing/caret blink
  on BX and Xorg.
- [ ] **Clipboard INCR transfers.** Both editor apps reject X11 `INCR`
  transfers, so pasting more than roughly 256 KB from a real X server (Xorg)
  fails. Implement INCR receive (and, where practical, send) in the shared
  X11/clipboard layer with protocol tests; BX currently has no INCR support,
  so Xorg/Xephyr is needed for those tests.
- [x] **Stop renderer/X11 copy drift.** `gfx.c`, `font.c`, the X11 client and
  the stb headers now live once in `shared/prettyui/`; the existing apps link
  them, and paintpretty, filepretty and diffpretty also link
  `pui`/`pui_modal`/`prettycore`. `tests/test_source_layout.py` now guards
  against new duplicate renderer/X11/shell or per-app third_party copies, and
  the release workflow runs it before packaging (Round 239).
- [x] **Editpretty visual polish (first pass):**
  - [x] Give the Compile button more room so the F9 shortcut badge no longer
    crowds the label.
  - [x] Guide the eye in an empty editor with a faint 80-column margin rule and
    a clearer, generic grey "Start typing..." prompt.
  - [x] Replace the red "AndoC not found" status with a neutral
    "AndoC: not installed (F9 for help)" badge and muted dot.
  - [x] Darken the light-theme `muted` text for WCAG AA contrast on cream and
    table-header backgrounds; use it for mdpretty's level-3 TOC entries too.

## Pretty-only install and suite finish

- [x] `prettyhub` v1 launcher/dashboard: catalog of all 20 desktop apps with
  glyph tiles, categories and one-line purposes; suite-root and ready/missing
  binary discovery; live search; selection/scrolling; shared file picker for
  the 12 file-accepting apps; detached `posix_spawn` launching with no shell
  and redirected child stdio; quoted command preview/Copy; docs paths; session
  recent files; Inspector; and headless `--list-apps`/`--launch` (see *Recently
  shipped applications* and `prettyhub/README.md`).
- [ ] `prettyhub` v2: persistent recent files, OS file associations / "Open
  with…" registration, launch of `prettybox` modes, custom per-app icons,
  clickable docs links, install/update status, multi-file/per-app arguments,
  and tighter installer/profile integration.
- [x] Fresh install scripts for WSL/Windows (`install.ps1`, `install.sh`):
  install already-built binaries into a private prefix, create Windows Start
  Menu shortcuts in a "Pretty Suite" folder using generated brand `.ico` icons,
  create WSL/Linux `pretty-*.desktop` entries using the generated PNG icons,
  prettybox aliases (`.cmd` wrappers / relative symlinks), copy brand icons and
  docs, and provide a sample "only pretty" PATH profile
  (`env-pretty.ps1`/`env-pretty.sh`); manifest-based uninstallers remove
  installed files/icons/desktop entries and keep user settings. Verified with
  temporary prefixes/Start Menu/desktop folders (50 installer checks) and 177
  icon checks.
- [x] Release packaging and build orchestration: `scripts/build-all.ps1`
  (Windows `-Target windows|linux|all`, `-Apps`, `-Clean`, `-DryRun`) and
  `scripts/build-all.sh` (WSL/Linux, same options) run every app's own build
  script with a result summary; `scripts/package-release.py` (stdlib only)
  packages built apps into per-app and combined suite zips with README/LICENSE/
  NOTICE/INSTALL, generated PNG/ICO icons, `PACKAGE.txt`/`MANIFEST.txt`,
  `release-manifest-*.json`, merged `SHA256SUMS`, and `0755` mode bits on Linux
  binaries. `docs/RELEASE.md` documents the vendored AndoC/sysroot setup and
  artifact layout. `.sysroot` and local binaries/artifacts stay untracked;
  verified with 294 packaging checks plus actual wrapper rebuilds. OS file
  association registration remains backlog.
- [x] Documentation index: root README (suite index, install/build links,
  testing), per-app READMEs with screenshots and reference docs, plus
  `docs/INSTALL.md` (installation and pretty-only profile) and
  `docs/RELEASE.md` (build/package workflow and release checklist) cover the
  whole suite; a separate generated HTML site was not required.
- [x] Security/release checklist documented in `docs/RELEASE.md`: no build or
  background runtime downloads/telemetry, Apache-2.0/AndoC/stb licensing audit
  and NOTICE coverage, archive traversal/zip-bomb/overwrite safeguards and
  tests referenced per app (prettybox malicious tar/zip traversal suite), and
  ASan/UBSan evidence per app (prettybox 793 checks passing under sanitizers).
  Optional code signing/OS file associations remain future release polish.

## Suggested order

1. **Foundation + desktop utilities (done)**: shared `prettyui`/`prettycore`
   (low-level modules, `pui` shell and modals), existing-app migration,
   **paintpretty**, **filepretty**, **diffpretty**, **hexpretty**,
   **searchpretty** and **dupretty** are complete. Next: launch-grade test
   harness/config/recent helper and high-DPI/damage-rectangle hooks in
   `prettyui`.
2. Unified conventions and test harness, shared config/recent files + "Open
   with…", start-menu/installer skeleton; finish high-DPI and partial redraws
   in `prettyui`.
3. **Desktop utility set complete** (hexpretty, searchpretty, dupretty);
   remaining small-app phase starts with step 4.
4. **prettybox v1** (scripting utilities, shipped), **tablepretty** (both
   table mode and spreadsheet face, shipped), **checksumpretty** (shipped),
   **logpretty** (shipped), **toppretty** (shipped), **sedpretty** (shipped),
   **jsonpretty** (shipped), **datepretty** (shipped; covers calpretty),
   **bcpretty** (shipped; covers unitspretty), **netpretty** (shipped),
   **prettyhub** (v1 plus persistent settings/recents shipped round 44), **docpretty** (v1 shipped) and **slidepretty**
   (v1 shipped) are complete; next are docpretty/slidepretty v2 features and
   prettybox v2.
5. **prettybox v2** CLI filter modes; logpretty split-pane view and other
   optional app backlogs (ODS/richer xlsx features remain optional).
6. docpretty/slidepretty v2, **editpretty** IDE integrations, remaining
   prettyhub v2 features (persistent settings/recents shipped round 44),
   full pretty-only install profile.
7. **All planned fill-in apps shipped** (`bcpretty/unitspretty`,
   `datepretty/calpretty`, `netpretty`); reassess scope based on real usage.
8. **`ascpretty` optional interactive shell/terminal** (new, planned): build
   the GUI session/terminal glue around the existing `shellpretty` engine and
   `prettybox` applets for Linux, macOS and Windows BP/BX only. Keep the
   existing agent-friendly scripts and direct executable launch paths
   untouched; see the dedicated `ascpretty` roadmap section above.

## Not in scope (for now)

- Video editors, professional raster/vector compositing programs, 3D tools.
- Web browsers, email clients, full Office replacements, cloud services.
- Interactive shells: `/bin/sh` and the WSL/Windows platform remain platform
  dependencies; `prettybox` covers utilities only.
- Privileged system administration (`mount`, `passwd`, `su`, boot/OS tools).
  Interactive permission edits belong in filepretty with confirmation; CLI
  `chmod`/`chown` may exist in prettybox for scripting.
- Any GPL or otherwise non-permissive dependency.
