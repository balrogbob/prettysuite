# searchpretty

**A small live content-search tool: text, glob or regex matching with file/size/date filters, results and a context preview.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, and built on the shared `prettyui` shell and `prettycore` helpers. The search engine, glob/regex matchers and folder walker are written from scratch.

![searchpretty showing live results and a context preview](docs/screenshot-search.png)

<p align="center"><em>Typing <code>parse</code> with the Files filter <code>*.c;*.h</code>: results update live on the left, and the selected match shows six lines of context with the matched span highlighted on the right.</em></p>

![searchpretty in the dark theme using regex mode](docs/screenshot-dark.png)

<p align="center"><em>Dark theme, Regex mode: <code>parse_[a-z]+</code> highlights <code>parse_expression</code>, <code>parse_number</code> and friends; the preview shows the selected declaration in <code>include/parser.h</code>.</em></p>

![searchpretty with an empty query](docs/screenshot-empty.png)

<p align="center"><em>Startup with no query: a calm empty state with hints, ready for live typing.</em></p>

## Highlights

- **Live search as you type.** The query bar is always ready. Each edit schedules a search roughly 110 ms after the last keystroke; results, counts, skipped-file stats and the context preview update automatically. `Enter` searches immediately and moves focus to the results when there are hits. Use the toolbar or `--query` on the command line to start with results already shown.
- **Three content modes.**
  - **Text** — plain byte-substring matching on each line (ASCII case folding unless **Case** is on).
  - **Glob** — whole-line matching with `*`, `?`, `[...]` classes (including `!`/`^` negation and ranges) and `\` escapes. `*parse*` finds lines containing `parse`; the matched line is highlighted as a whole.
  - **Regex** — a from-scratch backtracking regex engine: literals, `.`, `^`, `$`, character classes including ranges/negation, `\d \D \w \W \s \S`, `\n \t \r` and escaped punctuation, groups `(...)` / `(?:...)`, alternation `|`, and greedy quantifiers `*`, `+`, `?`, `{m}`, `{m,}`, `{m,n}`. It runs a step-budgeted bytecode VM, so pathological patterns cannot hang the app; invalid expressions show an inline error instead of a dialog.
  - **Reusable matcher:** `src/search.c` exports the glob compiler/matcher and the regex compiler/search (`se_glob_*`, `se_regex_*`) as a UI-independent engine; prettybox v2's `grep`, `find`, `sed` and `awk` link the same source for pattern matching.- **File-type, size and date filters.** Toolbar buttons open small prompts:
  - **Files:** up to 16 file-name globs separated by spaces, `;` or `,` (e.g. `*.c;*.h`, `Makefile`, `test_*.py`). Patterns match the basename only and honour the **Case** toggle.
  - **Size:** `min:max` using `b`, `k`, `m`, `g`, `t` suffixes (1024-based; e.g. `10k:2m`, `1m`, `:500k`, `:100k`). A single value is a minimum; empty, `*`, `-` or `:` clears the filter. Decimals and reversed ranges are rejected with a clear message.
  - **Date:** relative age `7d`, `24h`, `30m`, `1w` (modified within that window) or `after:YYYY-MM-DD` / `before:YYYY-MM-DD` (local calendar dates, inclusive for `after` and exclusive for `before`). Invalid dates/units are rejected.
  - **Reset** clears Files/Size/Date in one click. Active filter buttons are accented, and the results header spells out the active filter summary and how many files were skipped.
- **Results list + context preview.**
  - Results show a file-type badge, relative path, line number and an excerpt around the match with the match highlighted in amber. Each matching line is one result with the first match span recorded.
  - The preview panel loads the file when you select a result and shows up to six lines before and after the match with line numbers, target-line background, accent bar and the matched span highlighted. Long lines are windowed around the match (up to 520 display bytes); tabs expand to four spaces and control bytes show as `.`.
  - The **MATCH** footer shows the line number, match byte offset and match byte length. If the file has disappeared, grown beyond 2 MB or the line no longer exists, the preview explains the problem inline.
- **Open a match in editpretty.** `Enter` (with results focused), `Ctrl+E`, `Ctrl+Enter`, the topbar **Open** button, or double-clicking a result launches editpretty with `--line N` and the matched file (plus `--theme dark` when searchpretty is dark). Searchpretty stays open for more browsing. `PRETTY_EDITPRETTY` overrides the editor path; otherwise searchpretty looks for `editpretty.exe`/`editpretty` next to itself and in `../editpretty/`. If editpretty is missing, a modal explains how to point to it.
- **Sensible scope and safety.** Read-only over your files; never writes or replaces. Skips `.git`, `.hg`, `.svn`, `.bzr` folders, symlinks, binary files (any NUL byte in the file) and files over 2 MB; caps the walk for responsiveness and labels partial results.
- **Shared shell.** `pui` supplies the topbar (**Folder**, **Rescan**, **Open**), status bar, brand tile (`sr`), light/dark themes (`F2`, `Ctrl+T`), folder picker, prompts and confirmation modals.

## Quick start

This is the `searchpretty/` project in prettysuite, next to `../shared/`, `../editpretty/` and `../vendor/andoc/`.

```powershell
cd prettysuite\searchpretty
.\build.ps1                       # native Windows build -> .\searchpretty.exe
.\run.ps1                         # "parse" in *.c;*.h under examples\project
.\run.ps1 -Query parse_number -Files "*.c;*.h"
.\run.ps1 -Mode regex -Query "parse_[a-z]+"
.\run.ps1 -Query ''               # start empty and type live
.\run.ps1 -Theme dark -Render search.png
```

The optional Linux/WSL build:

```bash
cd prettysuite/searchpretty
./build.sh
./run.sh                                          # same defaults as run.ps1
./run.sh --mode regex --query 'parse_[a-z]+' examples/project
./run.sh --query Search --files '*.md' examples/project
```

Offscreen rendering needs no display:

```powershell
.\searchpretty.exe --render search.png --query parse --files "*.c;*.h" examples\project
.\searchpretty.exe --render dark.png --theme dark --mode regex --query "parse_[a-z]+" examples\project
.\searchpretty.exe --render empty.png examples\project
```

Use `./searchpretty` on Linux/WSL instead of `.\searchpretty.exe`.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `searchpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed. Opening results in editpretty requires an `editpretty.exe` built with `--line` support (the prettysuite version), or `PRETTY_EDITPRETTY` pointing to one.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links `libc.so.6` and `libm.so.6` only; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `SEARCHPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`; `scripts/make-sysroot.sh` (from the suite) can create one.

## Using searchpretty

### Command line

```text
searchpretty [options] [folder]
```

The default folder is `.`; with no query the window opens ready to type. Options:

| Option | Meaning |
| :--- | :--- |
| `--query TEXT` (`-q`) | Initial query (default empty) |
| `--mode text\|glob\|regex` | Content matching mode (default `text`) |
| `--case` | Start with case-sensitive matching |
| `--files GLOB` | File-name globs separated by spaces/semicolons (e.g. `"*.c;*.h"`) |
| `--size MIN:MAX` | Size filter (`b/k/m/g/t` suffixes; e.g. `1k:2m`, `:500k`) |
| `--date FILTER` | `7d`/`24h`/`30m`/`1w`, `after:YYYY-MM-DD`, `before:YYYY-MM-DD` |
| `--theme light\|dark` | Start theme (default `light`) |
| `--width N`, `--height N` | Window/render size (default 1320×860, minimum 940×620) |
| `--render OUT.png` | Render offscreen and exit |
| `--version`, `--help` | Version / usage text |

Invalid option values, filters, modes and dates print a specific error and exit 2; a missing folder exits 1. `~` expands to the home folder and paths are normalised with `realpath` where available.

### Keyboard

| Context | Key | Action |
| :--- | :--- | :--- |
| Any | `Ctrl+O` | Choose the search folder (shared folder picker) |
| Any | `Ctrl+R` | Rescan the current folder/query |
| Any | `Ctrl+E`, `Ctrl+Enter` | Open the selected result in editpretty at its line |
| Any | `Ctrl+Q` | Quit |
| Any | `F2`, `Ctrl+T` | Toggle light/dark theme |
| Any | `Tab` | Switch focus between query (when results exist) and results |
| Query focused | printable keys | Edit the query; live search refreshes after a short debounce |
| Query focused | `Backspace`, `Delete`, `←`/`→`, `Home`/`End` | UTF-8-aware editing and cursor movement |
| Query focused | `Enter` | Search immediately; if there are hits, focus the results |
| Query focused | `↓` | Move focus to the results when there are hits |
| Query focused | `Esc` | Clear the query and results |
| Results focused | `↑`/`↓`, `PgUp`/`PgDn`, `Home`/`End` | Select a result; the preview updates |
| Results focused | `Enter` | Open the selected result in editpretty |
| Results focused | printable keys | Focus the query and append at the end (live search) |
| Results focused | `Backspace` | Focus the query and delete the last character |
| Results focused | `←`, `Tab`, `Esc` | Return focus to the query |
| Any | `Ctrl+L` / `Ctrl+U` | Focus query / clear the query |

`Ctrl+R` and `Enter`-in-query run a search synchronously; live typing is debounced and runs on the UI tick.

### Mouse and toolbar

- **Topbar:** **Folder** (`Ctrl+O`), **Rescan** (`Ctrl+R`), **Open** (`Ctrl+E`, primary). Clicking **Open** with no selected result gives a short status message.
- **Card toolbar:** **Text**, **Glob**, **Regex** (mode, active one accented), **Case** (case-sensitive toggle), **Files**, **Size**, **Date** (filter prompts; accented when set), **Reset** (clears fields; dimmed when no filter is set).
- **Query bar:** click to focus and place the cursor; a blinking-free accent caret marks the insertion point. Long queries scroll to keep the cursor visible.
- **Results panel:** click a row to select it and focus results; double-click opens it in editpretty; mouse wheel scrolls three rows. A scrollbar appears when results exceed the visible rows. The header shows the folder path, `N matches in M files` (plus `· partial` in amber when capped), the filter summary and `skipped N` when files were skipped.
- **Preview panel:** read-only context view with the selected path and line; no horizontal/vertical scrolling (context is fixed to ±6 lines).

### Content matching and limits

`searchpretty` reads each candidate file up to **2 MB**, checks for NUL bytes (binary → skipped), strips CRLF `\r` from line ends and treats the file as lines separated by `\n` (an empty final line after a trailing newline is not invented). Matching operates on each line truncated to **8192 bytes**; a match on a longer line beyond that point is not seen.

- **Text:** byte substring; case-insensitive by default. **Case** makes matching case-sensitive. Empty query performs no search.
- **Glob:** the whole line must match. Syntax in detail below.
- **Regex:** the leftmost match starting at the earliest position is reported (first alternative/order and greedy quantifiers), with a 300,000-step budget per line. If the budget runs out the line is treated as non-matching (no hang). Details below.

For each matching line, the first match is stored with its byte offset/length; the excerpt is built by expanding tabs to four spaces and replacing control bytes with `.`, then windowing around the match (up to 260 display bytes). Results are ordered by a deterministic sorted folder walk (files and subfolders interleaved alphabetically by name) and by line number within each file.

#### Glob syntax (content lines and file filters)

| Token | Meaning |
| :--- | :--- |
| `*` | Any sequence of bytes (including empty) |
| `?` | Any single byte |
| `[abc]`, `[a-z]`, `[!a-c]`, `[^a-c]` | Character class, ranges; `!` or `^` negates |
| `\x` | Literal `x` (escape `*`, `?`, `[`, `\`) |

- **Content globs** are anchored to the whole line (`int *` matches lines beginning with `int `; `*parse*` matches anywhere).
- **File filters** are split on whitespace, `;` and `,`; up to **16** patterns; each is matched against the file basename. An empty filter means all files.
- Malformed classes (missing `]`), a trailing backslash, reversed class ranges, and more than 16 patterns are rejected by the filter prompts/CLI and shown as inline search errors for content globs.
- Both content globs and file filters honour **Case** (case-insensitive by default; ASCII folding for letters; class ranges are folded accordingly).

#### Regex syntax

Supported: literal bytes/UTF-8 sequences, `.` (any single byte), `^` (start of line), `$` (end of line), character classes `[...]` (ranges, `^` negation, escapes, `\d \D \w \W \s \S`), escapes outside classes (`\d \D \w \W \s \S`, `\n`, `\t`, `\r`, escaped punctuation; unknown alphanumeric escapes are errors), grouping `(...)` and `(?:...)`, alternation `|`, greedy quantifiers `*`, `+`, `?`, `{m}`, `{m,}`, `{m,n}` (repeat counts up to **64**).

Not supported: backreferences, lookahead/lookbehind, lazy quantifiers (`*?` etc.), inline flags, `\b`, `\xHH`, POSIX classes, recursive/balancing groups. Repeating an expression that can match empty with an unbounded quantifier (e.g. `(a*)*`) is rejected; use a bounded form. Quantifying anchors is rejected. Invalid expressions such as an unclosed `(`/`[`, a reversed range, a leading `*` or a double quantifier report the reason and position inline (`regex: missing closing ) at position 1`).

Regexes are byte-oriented: `.` matches one byte, and a literal multi-byte UTF-8 character is compiled as its byte sequence (so a quantifier applies to the whole code point). Case-insensitive matching folds ASCII letters in literals and classes. A pattern may be up to 1024 bytes with 512 AST nodes and 2048 instructions; queries longer than 255 bytes are refused by the query field.

### File filters

- **Files:** pattern prompt with the current filter; submit empty to clear. The prompt uses the same glob syntax as content globs; invalid patterns show a modal and leave the previous filter active.
- **Size:** prompt accepts tokens like `10k:2m`, `1m` (minimum), `:500k` (maximum), or empty/`*`/`-`/`:` to clear. Suffixes are 1024-based (`b`, `k`/`kb`, `m`/`mb`, `g`/`gb`, `t`/`tb`, case-insensitive); only integer values; `min > max` is rejected. Sizes compare against the file's `st_size`.
- **Date:** prompt accepts `Nd`, `Nh`, `Nm`, `Nw` (age relative to now; `N` from 1 to 1,000,000; the age window is capped at 1e9 seconds) or `after:YYYY-MM-DD` / `before:YYYY-MM-DD` (valid calendar dates 1900–9999, leap years handled). Empty clears. Comparisons use local time; a file modified on the `before` date is excluded, and `after` includes that date.
- Empty/whitespace input clears the corresponding filter; **Reset** clears Files, Size and Date together. Active filter values are shown in the results header (e.g. `files *.c;*.h · size 1k:2m · date 7d`).
- Filtering order: folder walk → skip symlinks/non-regular/VCS dirs → file-name globs → size → date → file-count cap → read → binary sniff → search. `files_checked` counts regular files that passed name/size/date filters; the header's `skipped N` combines binary, too-large, read-error and symlink skips.

### Search caps and skipped entries

To keep live typing responsive, a single search scans at most:

- **5000 files** passing the filters (`SE_MAX_FILES`),
- **2 MB per file** (`SE_MAX_FILE_SIZE`; the file is skipped as too large and counted),
- **500 matching lines** (`SE_MAX_RESULTS`),
- **1.5 seconds** of wall time (`SE_SEARCH_TIME_MS`),
- recursion depth **32**.

Reaching a file/result/time/depth cap sets `partial`; the results shown are kept. Skipped entirely: `.git`, `.hg`, `.svn`, `.bzr` directory subtrees, symlinks (counted), non-regular files (sockets/devices) and files containing any NUL byte (counted as binary). Hidden files/folders are otherwise searched; there is no `.gitignore` interpretation.

### Preview and editpretty hand-off

- Selecting a result loads that file at selection time and extracts the target line ±6 lines. It reads at most 2 MB; if the file is missing, larger, or the target line no longer exists, the preview shows the error inline and suggests `Ctrl+R`. The preview is not a live file watcher.
- The results list stores relative paths (POSIX `/` separators) and full paths; preview text has tabs expanded and control bytes replaced; the target line's match span is clipped/windowed consistently with the excerpt.
- **Open** spawns `editpretty --line N --theme light|dark <full path>` with a `fork`/`execv`; searchpretty does not wait for it and reaps the child on later ticks. It searches for the editor in this order: `PRETTY_EDITPRETTY`, `<exe dir>/editpretty.exe`, `<exe dir>/editpretty`, `<exe dir>/../editpretty/editpretty.exe`, `<exe dir>/../editpretty/editpretty`. A failed launch or a missing file shows an error modal; a missing editor explains the env/path options.
- editpretty's `--line N` option (added for this integration) opens the file, disables the Markdown preview if necessary, moves the caret to the start of line N (clamped to the last line), scrolls it into view and shows `Ln N, Col 1`. Invalid `--line` values exit 2 with a message.

## Limits

- Search caps above are per search: 5000 files, 2 MB/file, 8192 bytes/line, 500 results, 1.5 s, depth 32. A single search runs synchronously in the UI thread (bounded by those caps and the regex step budget), so very large trees can pause the window for up to the time budget; there is no cancel/progress dialog or background worker.
- Live search is debounced, not a background index; pressing `Enter`/`Ctrl+R` forces a fresh synchronous scan. Results are not persisted, and there is no `locate`/index database, file watcher, or incremental update.
- No replacement/editing; no file selection or copy/clipboard menu; no context-line count setting; no multi-root search, include/exclude directory globs or `.gitignore` support. VCS directories are always skipped; symlinked files/folders are never followed; binary or >2 MB files are never searched.
- Regex has no backreferences, lookaround, lazy quantifiers, inline flags, word boundaries, `\xHH` or POSIX classes; repeat counts cap at 64 and pathological patterns can exhaust the step budget and report no match. Text/glob/regex matching is byte-oriented with ASCII case folding, not full Unicode case folding; lines are capped at 8192 bytes for matching and previews excerpt 520 display bytes.
- File filters match basenames only and are limited to 16 patterns / 256 bytes; size filters disallow decimals; date filters use local time and support only relative age or single after/before dates (no arbitrary ranges, creation time, or time-of-day). Size/date input fields are limited to 79 bytes.
- The preview reads the file independently at selection time and does not watch for changes or preserve scroll; the results list shows only the first match per line and has no grouping by file.
- editpretty integration is via `--line` spawn only; an embedded search panel/“project search” inside editpretty, passing a selection back, and replace-in-files remain cross-app roadmap work.
- No persistent settings/recent folders; no high-DPI scaling or partial redraws (shared `prettyui` roadmap items).

## Architecture

| File | Role |
| :--- | :--- |
| `src/search.h`, `src/search.c` | From-scratch search engine: glob compiler/matcher (bitmap classes), backtracking regex parser → bytecode compiler → step-budgeted VM, size/date filter parsers, display-snippet expansion (`se_display_snippet`), recursive sorted folder walker with caps and result collection. |
| `src/app.h` | App state, preview line records, layout rects and declarations for the UI. |
| `src/draw.c` | Layout, toolbar/query bars, highlighted results list with type badges/scrollbars, context preview with line numbers and match details, centred empty/error/no-match states. |
| `src/app.c` | Live query editing (UTF-8-aware), focus handling, debounced search scheduling and tick child reaping, filter prompts and validation, folder picker callback, preview loader, editpretty discovery/spawn, mouse/wheel/key input, CLI and `main`. |
| `../shared/prettyui/src/` | Shared `font`, `gfx`, raw `x11`, `theme`, `pui` app shell and modal widgets (`font,gfx,x11,pui,pui_modal` compiled). |
| `../shared/prettycore/src/pc.c` | Shared buffers, paths, file reads, time formatting and UTF-8 helpers. |

The native Windows build compiles 9 sources in one AndoC invocation (`search.c draw.c app.c` plus shared `font.c gfx.c x11.c pui.c pui_modal.c pc.c`). The optional Linux flow compiles each unit and links `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` with `-nostdlib`.

### Engine notes

- **Glob:** patterns compile to a flat token list (`STAR`, `ANY`, `CHAR`, `CLASS`), with class bitmaps built at compile time and ASCII case folding applied to literals and class bits. Matching uses the standard `*` backtracking cursor (linear, no recursion); length-aware matching lets the same engine test line slices without copying them.
- **Regex:** a recursive-descent parser builds an AST (empty/char/any/class/anchors/sequence/alternation/repeat), validates quantifier placement, repeat limits and nullable-unbounded repeats, then compiles fragments to instructions with continuations (`CHAR`, `ANY`, `CLASS`, `START`, `END`, `SPLIT`, `MATCH`). The VM is iterative (explicit backtracking stack) with a global instruction budget of 300,000 steps per line; `se_regex_search` tries start offsets left to right and reports the first match span.
- **Folder walker:** collects directory entry names, sorts them, recursively walks in order, uses `lstat` to avoid symlink loops, and streams file reads as full buffers (`pc_read_file`) bounded by 2 MB. The walker checks the time budget between files and every 256 lines, and stats counters track visited/checked/scanned/binary/too-large/error/symlink counts and distinct matched files.
- **Preview/excerpt:** `se_display_snippet` expands tabs and control bytes, tracks the match mapping through expansion, selects a window around the match (or the start for context lines) snapped to UTF-8 boundaries, and returns display offsets for highlighting.

## Testing performed

- **Engine unit suite (`search_engine_test.c`, gcc, Linux):**
  - **Glob:** `*.c`, `?`, middle/multiple `*`, empty patterns, classes/ranges/negation (`!` and `^`), literal `]`/`-`/escaped chars, case-sensitive vs insensitive literals/classes, invalid classes/trailing backslash/reversed ranges, compiled length checks.
  - **Regex:** literals, `.`, anchors, classes/negation, `\d/D/w/W/s/S`, escapes, greedy `* + ? {m} {m,} {m,n} {0}`, empty matches, backtracking (`a+ab`), groups/alternation order and non-capturing groups, repeated groups, `.*`, case-insensitive classes, UTF-8 literal/repeated code point, bounded catastrophic pattern, empty alternative and zero-length anchor matches; rejects unclosed groups/classes, unmatched `)`, leading `*`, double quantifiers, bad brace ranges, repeat >64, `(?=...)`, unknown escapes, nullable unbounded repeats, trailing backslash, empty pattern, reversed ranges, class-escape ranges and quantified anchors.
  - **Filters:** size parser (`1k`, `1k:2m`, `:500K`, `2mb:`, spaces, clearing forms, reversed/bad/overflow inputs); date parser (`7d`, `24h`, `30m`, `1w`, after/before dates with leap-year validation, invalid/zero/huge/negative inputs, failed parse leaves options unchanged, clearing).
  - **Snippets:** tab expansion and offset mapping, control replacement, long-line windowing around focus (contains match, cut flags), UTF-8 boundary snapping, no-focus truncation, NULL rejection.
  - **End-to-end walker on a fixture tree:** text search (case-insensitive/sensitive), counts and ordering across `.c/.h/.md/.tmp` files, binary/too-large/symlink/VCS-dir skipping, file globs (`*.c;*.h`, multi separators), size min/max filters, age and after/before date filters, glob whole-line matching (`*parse*`, `int *`) and case behavior, regex `parse_[a-z]+` spans and `^int ` hits, invalid regex/glob inline errors, no-match stats, empty-query no-op, missing-root error, long-line snippet metadata, CRLF stripping with `$`, expanded-tab snippet offsets. Printed `SEARCH ENGINE TESTS PASS`.
- **Cap tests (`search_caps_test.c`, compiled with `SE_MAX_RESULTS=3`/`SE_MAX_FILES=2`):** result cap returns 3 hits with `truncated`; file cap stops before the third file with `truncated` and `files_checked == 2`. Printed `SEARCH CAP TESTS PASS`.
- **ASan/UBSan:** helper/engine suite and cap tests ran under `-fsanitize=address,undefined` (leak detection disabled because the environment blocks ptrace) with no diagnostics.
- **Synthetic WSLg GUI sessions** (raw-X11 input, `PRETTY_TEST_SYNTHETIC_ONLY=1`; fake `PRETTY_EDITPRETTY` script captures spawn arguments):
  - **open_flow:** initial query `parse` + `*.c;*.h` → `Ctrl+E` opens `include/parser.h:1`; `Enter` moves focus to results, five `Down`s → `src/main.c:1`; `End` → `src/util.c:6`; `Home`, `Tab`, type `_number` refines to `parse_number` → `include/parser.h:5`; `Ctrl+U`, retype `parse` → `include/parser.h:1`; `Esc` clears results and `Ctrl+E` does nothing; `Esc`/typing focus behavior and clean quit.
  - **prompts_modes:** toolbar clicks open Files/Size/Date prompts; typed `*.c;*.h`, `:1`, `after:2030-01-01` filter results; Reset restores; Regex mode + `parse_[a-z]+` opens `include/parser.h:4`; Case on with `PARSE_[A-Z]+` yields no matches; Case off finds `include/parser.h:4`; `Ctrl+O` opens the folder picker and `Esc` cancels it.
  - **mouse_flow:** clicking result row 1 (`parser.h:3`) + `Ctrl+E`; double-clicking row 5 (`main.c:1`) opens it; `Ctrl+U` + typing starts a new live query and opens the first hit.
  - **real_open:** with `PRETTY_EDITPRETTY` set to the built Linux editpretty ELF, `Ctrl+E` spawns a real `editpretty — parser.h` window while searchpretty stays alive, then both close cleanly.
- **editpretty `--line`:** native and Linux builds succeed with the new option; `--render --line 34 src/parser.c` produced an editor screenshot with caret at line 34 (`Ln 34, Col 1`, status `Opened parser.c at line 34`); `--line N` on a Markdown file switches to source view; `--line 0` prints a specific error and exits 2.
- **Native Windows:** `build.ps1` built `searchpretty.exe` (9 sources, 1.11 MB); `--version` prints `searchpretty 1.0`; light default, dark regex and empty renders were produced and inspected; `run.ps1` launched a real native window titled `searchpretty — project` and closed cleanly; native CLI validation errors for bad `--mode`, missing folder, reversed `--size`, bad `--date` and invalid `--files` print specific messages.
- **Linux ELF:** `build.ps1 -Target linux` built `searchpretty` (445 KB) via AndoC and the sysroot; version and renders work with the ELF, and all synthetic GUI sessions used the Linux gcc build (matching sources).
- **Strict compile:** `gcc -std=c11 -O2 -Wall -Wextra` builds all searchpretty app/shared units without warnings.

## Known limitations

- Search is bounded and synchronous per run (up to ~1.5 s pause on large trees); no cancel/background progress, index, persisted results or watcher. See *Limits* above for exact caps and skipped entries.
- Regex/glob support is deliberately compact (no backreferences/lookaround/lazy quantifiers; byte/ASCII case folding); huge minified lines are only matched in their first 8192 bytes.
- File filters are basename globs only; there are no path filters, exclude-folder patterns, hidden-file toggles or `.gitignore` handling beyond always skipping VCS folders.
- Preview is a fixed ±6-line view with excerpt truncation, not a full editor; no syntax highlighting or wrapping; changes to files on disk require `Ctrl+R`.
- Integration with editpretty is a one-way open-at-line handoff (`--line`). A project-search panel embedded in editpretty, “find in files” key binding inside editpretty, replace-in-files, and searchpretty-launched-from-editpretty UI remain backlog items under the cross-app/IDE roadmap.
- No persistent settings/recent folders or high-DPI/partial-redraw support yet (shared `prettyui` roadmap).

## Building

### Requirements

- Windows 10/11 x86_64 for the native build (no WSL, X server or sysroot needed). For the optional Linux ELF: x86_64 Linux/WSLg.
- AndoC: the vendored Windows build at [`../vendor/andoc/`](../vendor/andoc/README.md), legacy local placements, or a native `andoc` on `PATH` for `build.sh` / `-Target linux`. Override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `SEARCHPRETTY_ANDOC`.
- A Linux sysroot only for `-Target linux` / `build.sh` (`.sysroot/` in this folder, `../.sysroot/`, `-Sysroot`, or `PRETTY_SYSROOT` / `ANDOC_SYSROOT` / `SEARCHPRETTY_SYSROOT`).
- Fonts as described under *Runtime requirements*. No additional libraries are needed.

### Build scripts

```powershell
.\build.ps1                 # native Windows: one AndoC invocation -> .\searchpretty.exe
.\build.ps1 -Clean          # remove build/ and the old .exe first
.\build.ps1 -Console        # console subsystem (for debugging)
.\build.ps1 -Target linux   # optional Linux ELF -> .\searchpretty
.\build.ps1 -Andoc C:\tools\andoc\andoc.exe -Sysroot C:\tools\andoc-sysroot
```

`build.ps1` defaults to `--target=x86_64-windows-posix` with `-O2 -std=c11 -mwindows -I src -I ../shared/prettyui/src -I ../shared/prettyui/third_party -I ../shared/prettycore/src ... -lm`, linking BP and BX into one self-contained PE. The `-Target linux` flow compiles app and shared units separately with `--sysroot`, then links with `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` and `-nostdlib`.

`build.sh` defaults to the Linux ELF using a native `andoc` when present, otherwise it delegates to `build.ps1` via PowerShell interop; `./build.sh windows` cross-compiles `searchpretty.exe`. `run.ps1` launches the native `.exe`; `-Wsl` launches the Linux ELF in WSLg. `run.sh` is the WSL/Linux launcher and defaults to `--query parse --files '*.c;*.h' examples/project` when given no arguments. `run.ps1` accepts `-Folder`, `-Query`, `-Mode`, `-Case`, `-Files`, `-Size`, `-Date`, `-Theme`, `-Render`, `-Width`, `-Height`.

## Project layout

```text
searchpretty/
├── build.ps1 / build.sh         compile with AndoC (native Windows default; Linux optional)
├── run.ps1 / run.sh             launch helpers (native Windows default; -Wsl for Linux ELF)
├── src/
│   ├── search.h / search.c      glob/regex/text engine, filter parsers, snippet builder, folder walker
│   ├── draw.c                   layout and drawing (toolbar, query bar, results, preview, messages)
│   ├── app.h                    state structs, preview records, layout and declarations
│   └── app.c                    live query, focus, filters, preview loader, editpretty spawn, input, CLI
├── examples/
│   └── project/                 sample C project (include/parser.h, src/*.c, docs/notes.md, config.ini)
├── docs/
│   ├── screenshot-search.png    light theme, query parse with *.c;*.h
│   ├── screenshot-dark.png      dark theme, regex parse_[a-z]+
│   └── screenshot-empty.png     empty-query welcome state
├── LICENSE                      Apache License 2.0, plus the "Compiled with AndoC" credit
├── NOTICE                       attribution
└── README.md
```

Generated locally and ignored by git: `searchpretty`, `searchpretty.exe`, `build/`, `.sysroot/`.

## License & third-party

Copyright 2026 balrogbob. The source, documentation and bundled assets in this project are licensed under the **Apache License, Version 2.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).

- [`stb_truetype.h`](../shared/prettyui/third_party/stb_truetype.h), [`stb_image.h`](../shared/prettyui/third_party/stb_image.h) and [`stb_image_write.h`](../shared/prettyui/third_party/stb_image_write.h) are Sean Barrett / stb contributors' public-domain / MIT dual-licensed headers (see [`../shared/prettyui/third_party/LICENSE`](../shared/prettyui/third_party/LICENSE)). searchpretty itself does not decode images; the shared `prettyui` build links the stb headers.
- searchpretty's glob/regex/text engine, folder walker, filters, preview loader and UI are original Apache-2.0 code written for prettysuite; no grep, regex, indexing or GUI-toolkit library is linked.
- The sample project in `examples/project/` was written for this project and is covered by the project's Apache-2.0 license.
- **AndoC** ([github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC)) is the compiler, assembler and linker used to build and run-compile projects. prettysuite vendors a pinned AndoC 0.1.0 Windows build with BP/BX at [`../vendor/andoc/`](../vendor/andoc/README.md); it is distributed under the AndoC License, version 1.1 (source-available; see `vendor/andoc/LICENSE`), not under searchpretty's Apache-2.0 license. searchpretty is **Compiled with AndoC**, as required by that license's credit condition.
- Fonts are loaded at runtime from the Windows system Fonts folder on native Windows, or Ubuntu/DejaVu system packages on Linux; no font files are redistributed.
