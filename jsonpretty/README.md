# jsonpretty

**A JSON viewer, formatter, path query tool and structural diff.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, built on the shared `prettyui` shell and `prettycore` helpers. The strict JSON parser, formatter, path resolver, structural diff and viewer UI are written from scratch; no jq, JSON library, diff library or GUI toolkit is linked. Files are read-only in the GUI.

![jsonpretty showing the sample document as a tree with the selected node value in the Inspector](docs/screenshot-tree.png)

<p align="center"><em><code>--view tree examples/sample.json</code>: hierarchy with value previews and expand markers, path bar (<code>$</code>), and an Inspector showing document counts and the selected node's formatted value.</em></p>

![jsonpretty showing the formatted source view with syntax coloring](docs/screenshot-source.png)

<p align="center"><em>Source view: pretty-printed JSON with line numbers, key/string/number/literal coloring, line count and an Indent chip (2 / 4 / Tab).</em></p>

![jsonpretty showing a structural diff between two sample documents](docs/screenshot-diff.png)

<p align="center"><em>Diff view for <code>examples/sample.json</code> vs <code>examples/sample-b.json</code>: Added / Removed / Changed rows with paths and change summaries; the Inspector shows full BEFORE/AFTER values for the selected row.</em></p>

## Highlights

- **Strict JSON parser with locations.** Objects, arrays, strings (with `\" \\ \/ \b \f \n \r \t` and `\uXXXX` including surrogate pairs combined to UTF-8), booleans, null and numbers following the JSON grammar (`-`, integer without leading zeros, optional fraction, optional exponent). A UTF-8 BOM and whitespace are accepted. Duplicate object keys are preserved in order. Errors include line and column (`line L, column C: ...`) for unterminated strings/containers, trailing commas, missing commas/colons, bad escapes, unpaired surrogates, unescaped control bytes, bad numbers, unexpected tokens and trailing data.
- **Formatter.** Compact output (`--compact`) or pretty output with 2 spaces (`--indent 2`), 4 spaces (`--indent 4`) or tabs (`--indent tab`). Object key order and original number lexemes (`1.50e1`) are preserved. Empty containers format as `{}` / `[]`.
- **Path queries.** `--query PATH` prints the selected value and exits; the GUI query bar selects the matching tree node (expanding ancestors), searches formatted source lines or jumps to a diff path depending on the view. Paths support `$`/empty root, `$` plus `.key` or `[...]`, bare first keys, zero-based `[index]`, `["quoted key"]` and `['quoted key']` with `\" \\ \n \t \r \b \f \uXXXX` escapes. Dot segments run to the next `.` or `[`, so spaces are allowed there. No wildcards, slices, recursive descent or expressions. Canonical paths use `.ident` for identifier keys and `["..."]` with JSON escapes otherwise; object lookup is exact/case-sensitive.
- **Tree inspection.** Expand/collapse objects and arrays with Enter/Space, Right/Left, or clicking the marker; click a row to select. Rows show marker, key/index, and a color-coded value preview (strings, numbers, booleans, null, container summaries). Selection and expansion survive view switches. Query path selection expands ancestors automatically.
- **Source view.** Pretty-printed document with simple syntax coloring (keys accent, strings green, numbers accent-bright, literals amber, punctuation muted), line numbers and vertical scrolling. Enter on a query searches the formatted lines case-insensitively, highlights and scrolls to the first match. Ctrl+C copies the whole formatted source.
- **Structural diff.** Pass two files (or use Compare, `Ctrl+D`) to list Added / Removed / Changed differences: objects compare by key regardless of order, arrays by index, numbers numerically (`1` equals `1.0`, printed with original lexemes), added/removed subtrees produce one row at their path. Rows show status, path and a compact change summary; the Inspector shows full BEFORE/AFTER compact JSON (values longer than 2048 bytes are clipped in preview). Diff is capped at 5000 rows with truncation reported.
- **Inspector.** Document path, root type, value count, depth, formatted bytes/lines and indent; second document counts and diff totals when comparing; selected node path, type details and pretty value (for small subtrees; large values are summarized with a Copy hint); selected diff path and BEFORE/AFTER values; source search state; context hints.
- **Clipboard.** `Ctrl+C` / Copy: Tree copies the selected node as compact JSON; Source copies the formatted document; Diff copies the selected path.
- **Headless CLI.** `--check` (silent validation, exit 0/1), `--format`/`--compact` (print formatted/compact document), `--query PATH` (print pretty or compact value, exit 1 if not found), `--indent`, `--view tree|source|diff`, `--theme`, `--width`/`--height`, `--render`. The GUI reads JSON files only; no file is written except the `--render` PNG.
- **Shared shell.** `pui` supplies the topbar (**Open**, **Compare**, **Copy**), status bar, brand tile (`jp`), pickers, confirms/errors, themes (`F2` / `Ctrl+T`) and consistent focus/hover styling.

## Quick start

This is the `jsonpretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\jsonpretty
.\build.ps1 -Clean                       # native Windows build -> .\jsonpretty.exe
.\run.ps1                                # opens examples\sample.json (Tree)
.\run.ps1 -View source
.\run.ps1 -Compare examples\sample-b.json -View diff
.\jsonpretty.exe --format examples\sample.json
.\jsonpretty.exe --query "$.users[1].roles[0]" examples\sample.json
.\jsonpretty.exe --check examples\sample.json
.\jsonpretty.exe --view diff examples\sample.json examples\sample-b.json --render diff.png
```

The optional Linux/WSL build:

```bash
cd prettysuite/jsonpretty
./build.sh
./run.sh                                 # examples/sample.json (Tree)
./run.sh --view source
./run.sh --view diff examples/sample.json examples/sample-b.json
./jsonpretty --query '$.users[0].name' examples/sample.json
./jsonpretty --compact --query '$.limits' examples/sample.json
./jsonpretty --check examples/sample.json
```

Use `./jsonpretty` on Linux/WSL instead of `.\jsonpretty.exe`. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` forwards arguments and defaults to `examples/sample.json`.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `jsonpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links only `libc.so.6` and `libm.so.6`; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `JSONPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`.

## Command line

```text
jsonpretty [options] [file.json [compare.json]]
jsonpretty --format [--indent N|tab] [--compact] FILE
jsonpretty --check FILE
jsonpretty --query PATH [--compact] FILE
```

| Option | Meaning |
| :--- | :--- |
| `--format` | Headless: print the formatted document (default indent 2) and exit 0 |
| `--compact` | Headless: compact output with no whitespace; implies headless action when no `--format`/`--query` |
| `--check` | Headless: validate silently; exit 0 on valid, 1 on read/parse error (stderr message). Cannot combine with `--format`/`--compact`/`--query` |
| `--query PATH` | Headless: resolve PATH and print the value (pretty unless `--compact`); exit 1 if not found. Cannot combine with `--format` or `--check` |
| `--indent 2\|4\|tab` | Indent for formatted/query output and the GUI Source view (default 2) |
| `--view tree\|source\|diff` | Initial GUI view (default: Tree; two files default to Diff) |
| `--theme light\|dark` | GUI start theme (default `light`) |
| `--width N`, `--height N` | GUI/render size (default 1280×840, minimum 940×620) |
| `--render OUT.png` | Render the current GUI state offscreen and exit |
| `--version`, `--help` | Version / full usage, JSON/path/diff notes and GUI keys |

`--option=value` is accepted for value options; `--` ends option parsing. Headless actions require exactly one file; the GUI accepts up to two files (one primary, one compare) and none (empty state). Invalid options, conflicting actions, wrong arg counts and bad values exit 2; read/parse/path failures in headless actions exit 1 with a message on stderr. GUI read/parse failures **do not exit**: an initial invalid file shows an *Invalid JSON* state; picker failures keep the previous state and show an error dialog. A second-file initial failure shows *Cannot compare* in Diff view. The GUI never modifies input files; `--render` only writes the PNG.

### JSON parsing and formatting details

- Strict RFC-style grammar: no comments, no trailing commas, no single-quoted strings, no `NaN`/`Infinity`, no leading `+`, no leading zeros, digits required around `.`/exponent. Numbers are stored as their original lexeme and parsed with `strtod` for numeric comparison.
- Strings decode escapes to UTF-8; `\uD800`..`\uDBFF` must be followed by a low surrogate and low surrogates alone are rejected. `\u0000` is allowed and preserved with an explicit byte length. Raw bytes ≥ 0x20 (including non-ASCII UTF-8) are passed through without UTF-8 validation; raw control bytes are rejected. Formatter escapes control characters, quotes and backslashes and leaves UTF-8 bytes as-is.
- Duplicate object keys are kept in order. Path lookup, object diff and equality use the first matching unused key; formatting prints all members in source order.
- Limits: 16 MiB file, 512 nesting depth, 500,000 values (all reported as errors or "too large" read errors). The parser is recursive; deep input at the limit is handled safely by the depth check.
- GUI source formatting uses the current Indent chip; tree value previews are capped (small subtrees are formatted, large ones show a summary and `Copy` still produces the full compact JSON); diff BEFORE/AFTER compact strings are capped at 2048 bytes.

## Using the GUI

### Layout

- **Topbar:** Open (`Ctrl+O`, replaces A and clears B/diff), Compare (`Ctrl+D`, picks B using the current A and switches to Diff), Copy (`Ctrl+C`). `F2` / `Ctrl+T` / the titlebar theme button toggles light/dark. The title shows the primary basename, or *A vs B* in Diff view.
- **Toolbar:** **Tree** / **Source** / **Diff** chips; **Indent: 2/4/Tab** cycles and rebuilds the formatted source; hint line.
- **Query bar:** one field with a view-specific placeholder and **Clear** button. Focus by clicking, `/` or `Ctrl+F`. Placeholder text: path query (Tree), formatted-source search (Source), diff-path jump (Diff). Editing supports Left/Right/Home/End, Backspace/Delete, printable UTF-8 input (up to 511 bytes). Enter executes; Esc leaves the field, then clears the query/highlight.
- **List panel:**
  - **Tree:** rows with `v`/`>` expand markers, indentation (clamped on narrow panels), key/index labels and colored value previews. Root is `$`. Selected row accent background; hover/zebra subtle; click marker toggles, click row selects.
  - **Source:** formatted lines with line numbers, syntax colors, zebra rows and an accent highlight on a search match; wheel/scrollbar/keyboard scrolling.
  - **Diff:** header STATUS / PATH / CHANGE; status pills green Added, red Removed, amber Changed; path and compact change summary (`+ value`, `- value`, `old → new`); selected row updates the Inspector.
  - **Scrollbar** always reflects the current view's row count; wheel scrolls 3 rows.
- **Inspector:** document summary for A and B, diff totals, selected node/diff details and hints; varies by view and available height.
- **Empty/error states:** no file, invalid JSON (with line/column), no comparison yet, cannot compare second file, no differences.

### Mouse and keyboard

| Input | Action |
| :--- | :--- |
| `Ctrl+O` or Open | Open primary JSON file (picker; replaces A, clears B/diff) |
| `Ctrl+D` or Compare | Choose second JSON file (requires A) and enter Diff view |
| `Ctrl+C` or Copy | Tree: selected node compact JSON; Source: whole formatted source; Diff: selected path |
| `Ctrl+F`, `/` or click query field | Focus query bar |
| `Enter` in query bar | Tree: resolve path + select node (expands ancestors); Source: search formatted lines (case-insensitive) and scroll/highlight first match; Diff: select first row whose path contains the query |
| `Esc` | Leave query field; then clear query/search highlight |
| `Left/Right/Home/End`, Backspace/Delete | Edit focused query |
| Tree `Up/Down`, `PageUp/PageDown`, `Home/End` | Move selection and scroll |
| Tree `Enter`/`Space` | Toggle expand/collapse of selected container |
| Tree `Right` / `Left` | Expand or move to first child / collapse or move to parent |
| Tree click marker / row | Toggle container / select node |
| Source `Up/Down`, `PageUp/PageDown`, `Home/End` | Scroll formatted lines |
| Diff `Up/Down`, `PageUp/PageDown`, `Home/End` | Move diff selection |
| Click Tree/Source/Diff chip | Switch view (selection/expansion preserved; query cleared for Source/Diff) |
| Click Indent chip | Cycle 2 → 4 → Tab and rebuild source |
| Wheel over list / drag scrollbar | Scroll current view |
| `Ctrl+Q` or window close | Quit (read-only viewer) |
| `F2` / `Ctrl+T` / theme button | Toggle light/dark theme |

### Behavior notes and limits

- **Read-only:** no editing, saving, JSON patch application or file creation. Only `--render` writes a PNG.
- **Views:** Source always shows the primary document A. Tree shows A. Diff requires A and B; if either is missing/invalid a centered message explains what to do. Switching to Tree while B is loaded keeps B and the diff, so returning to Diff restores it.
- **Query semantics differ by view** as described (Tree exact path, Source substring search, Diff path substring jump). Tree selection updates the query bar to the canonical path unless the query field is focused.
- **Diff** is structural: object key order and numeric formatting differences (`1` vs `1.0`) do not count; values longer than the preview cap are shown clipped; full JSON equality is exact by structure with numeric comparison via double (very large integers beyond double precision compare equal if mathematically equal numerically under double arithmetic). Added/removed subtrees are one row. Diff rows are capped at 5000.
- **Tree** expansion state is kept per node; there is no Expand-all/Collapse-all. Very deep nodes clamp indentation but remain selectable. The root is expanded on load; all other nodes start collapsed, and path queries expand ancestors.
- **Optional strict UTF-8 validation** via `--validate-utf8` (see Round 246 below); without it non-ASCII bytes pass through as before. No Unicode case folding, YAML/TOML, JSON5, JSONPath expressions, wildcards, editing or export besides formatted output/clipboard. (Recursive object-key sorting is available via `--sort-keys` / Ctrl+K; see Round 243 below.)

## Building, layout and tests

```text
jsonpretty/
├── src/
│   ├── json.h/.c    strict JSON parser (line/column errors, depth/size caps,
│   │                escapes/surrogates, BOM), formatter (compact/2/4/tab),
│   │                canonical path helpers and resolver, structural equality
│   │                and diff builder (capped, compact old/new snapshots)
│   ├── app.h/.c     state, A/B loading, tree flatten/expand/selection, source
│   │                lines + syntax search, diff selection, clipboard,
│   │                query execution, pickers, callbacks, headless CLI and GUI CLI
│   └── draw.c       toolbar/chips, query field, tree/source/diff panels, diff
│                    header, document/node/diff Inspector and states
├── examples/sample.json, sample-b.json
├── docs/screenshot-tree.png, screenshot-source.png, screenshot-diff.png
├── build.ps1, build.sh
├── run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

```powershell
cd jsonpretty
.\build.ps1 -Clean                        # native -> jsonpretty.exe (about 1.11 MB)
.\build.ps1 -Target linux -Clean          # Linux ELF -> jsonpretty (about 448 KB)
.\build.ps1 -Console                      # native console subsystem for debugging
```

`build.sh` builds Linux by default and accepts `windows` / `--console`; if a native `andoc` is not on `PATH` it invokes `build.ps1` through PowerShell interop. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` runs it directly. Native/Linux builds link json, app, draw, pc and the five shared prettyui units (9 sources).

### Verification performed

The test sources live outside the repo (in the suite's `paint-test/` scratch directory); results:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Engine C test (gcc, `-Wall -Wextra`) | 56 | Pass |
| Engine under ASan/UBSan + LeakSanitizer | 56 | Pass, no findings/leaks |
| Native Windows engine harness (AndoC/BP, same suite) | 56 | Pass |
| Synthetic X11 GUI flow (root copy, marker expand, path query, tree navigation, invalid path keeps selection, container expand/collapse/toggle, Source view 4-space + Tab copy, Source search, view switching, picker cancels; Diff first/End/Home/Down selection, query jump, view switching, Ctrl+Q) | 20 | Pass |
| GUI flow against the built Linux ELF | 20 | Pass |
| GUI flow under ASan/UBSan | 20 | Pass, no sanitizer findings |
| Native CLI/render/window suite (version/help, check valid/invalid, format 2/4/tab/compact, query nested/array/quoted/compact/root/missing, invalid/missing files, action conflicts, option errors, render tree/source-tab/diff/diff-dark/min/invalid/second-file-error, sample file untouched, window launch) | 38 | Pass |

The engine suite covers scalar/container parsing, escapes and surrogate pairs, embedded NUL, BOM, parent/child links, counts/depth, a broad set of malformed documents with line/column diagnostics, depth limit, compact/2/4/tab formatting and roundtrip equality, path resolution/canonicalization including quoted/dotted/control keys, equality rules, and diff rows for changed/added/removed scalars, arrays, objects, type changes, subtrees, truncation and identical documents. GUI copy checks read real X11 clipboard contents; native renders are pixel-readable and in `docs/`.

### License

Original jsonpretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); see [`NOTICE`](NOTICE) for stb attribution and the AndoC build credit.


### Recursive object-key sorting (Round 243)

`--sort-keys` (ascending) or `--sort-keys=desc` recurses through objects and object members inside arrays, sorting members by key in raw UTF-8 byte order (ASCII uppercase before lowercase, then non-ASCII). Array element order is never changed. Duplicate keys are stable: equal keys retain their original relative order. The input file is read-only and untouched.

- Headless: applies to `--format` and `--query` output (`jsonpretty --format --compact --sort-keys data.json`; `--query .a --sort-keys`). Works with `--indent`, `--compact`; invalid `--sort-keys=sideways` exits 2.
- GUI: `--sort-keys[=asc|desc]` sorts both loaded documents at startup and rebuilds Source/Tree; `Ctrl+K` sorts the loaded document(s) ascending at runtime and reports the status. Diff compares objects by key independent of order. The GUI remains read-only.
- Engine: `json_sort_keys(JNode *node, int descending)` in `src/json.c` performs a stable in-place member sort, recursively updates every child `kid_index`, and leaves arrays in order.
- Verification: `tests/test_json_sort.py` passes **14 checks on native Windows and Linux ELF** (compact/shorthand asc, explicit desc, nested arrays-of-objects, duplicate-key stability, UTF-8 key ordering, query output, original order without flag, read-only source, invalid direction, deterministic 1280×840 Source and Tree PNG renders, and visible difference from the unsorted Source render). Both native and Linux jsonpretty were rebuilt; all 23 Linux apps still compile.

### Whole-document copy and expand/collapse all (Round 244)

- **`Ctrl+Shift+C`** copies the complete current document as formatted JSON (respecting the selected indentation and any key sorting) from Tree or Diff as well as Source. Plain `Ctrl+C` keeps its view-specific behavior: selected node compact JSON in Tree, whole formatted source in Source, selected path in Diff. The status confirms `Copied whole formatted document (N bytes)` or reports no document/clipboard unavailable.
- **`Ctrl+E`** expands every object/array node recursively; **`Ctrl+Shift+E`** collapses all descendants so only the root row remains. Both reset selection/scroll to the root, rebuild the tree and refresh the query path; the read-only file is never changed.
- Verification: `tests/test_json_sort.py` now drives a built Linux jsonpretty window through the shared raw-X11 synthetic driver: **19 WSL checks** versus **14 Windows headless checks**. Real Ctrl+E, Ctrl+Shift+E and Ctrl+Shift+C events produced distinct valid 1000×700 PNG captures for expanded, collapsed and whole-document-copy status states. Native Windows and Linux binaries were rebuilt; all 23 Linux apps still compile.


### Strict UTF-8 validation (Round 246)

`--validate-utf8` asks jsonpretty to reject malformed raw UTF-8 bytes in decoded string values and object keys, in headless modes (`--format`, `--compact`, `--query`, `--check`) and GUI startup (initial file error state or picker error dialog). It validates JSON's unescaped raw bytes after escape decoding, so valid `\uXXXX` surrogate-pair escapes remain accepted and become well-formed UTF-8.

- Rejects lone continuation bytes, invalid lead bytes (`C0/C1/F5..FF`), truncated 2/3/4-byte sequences, bad continuation bytes, overlong forms (`E0 80 ..`), UTF-8 encoded surrogates (`ED A0..BF`), values above `U+10FFFF` (`F4 90..`) and surrogates encoded in UTF-8. Accepts NUL escapes and all canonical boundary sequences (`U+0080`, `U+07FF`, `U+0800`, `U+D7FF`, `U+E000`, `U+FFFF`, `U+10000`, `U+10FFFF`).
- Default behavior is unchanged/permissive for raw non-ASCII bytes; the input file is never modified. JSON syntax errors still report the parser's own line/column diagnostic before UTF-8 validation.
- Engine API: `json_utf8_valid(const char *s, size_t len)` and `json_validate_utf8(const JNode *node)` in `src/json.c`.
- Verification: `tests/test_json_validate.py` passes **48 checks on native Windows and Linux ELF**: seven valid documents (ASCII, escapes/emoji, raw accented/Unicode, Unicode keys, NUL, boundary sequences), twelve malformed value/key cases each rejected with `--format --validate-utf8` and `--check --validate-utf8` while remaining permissive without the flag, parser-error precedence, and deterministic GUI error-state versus valid-state 1280×840 PNG captures. Native and Linux jsonpretty rebuilt; all 23 Linux apps compile.
