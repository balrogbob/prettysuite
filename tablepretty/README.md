# tablepretty

**A small, fast table viewer and transformer with CSV/TSV/DSV import and export.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, and built on the shared `prettyui` shell and `prettycore` helpers. The DSV parser/writer, numeric-aware sort, filter, unique/join/keep/delete transforms, column paste, virtualized grid and Inspector are written from scratch.

![tablepretty table mode in the light theme](docs/screenshot-table.png)

<p align="center"><em>Table mode with <code>examples/sample.csv</code>: a virtualized grid with sticky header and row numbers, toolbar transforms, a live filter bar, and an Inspector showing the selected cell, table details and hints.</em></p>

![tablepretty table mode in the dark theme](docs/screenshot-dark.png)

<p align="center"><em>The same table in the dark theme. The shared <code>pui</code> shell supplies the topbar, status bar, modals, file picker and theme toggle (<code>F2</code> / <code>Ctrl+T</code>).</em></p>

![tablepretty at the minimum window size](docs/screenshot-min.png)

<p align="center"><em>At the minimum 940×620 size the grid shows its horizontal scrollbar and clips columns cleanly; the toolbar and Inspector adapt to the narrower layout.</em></p>

## Highlights

- **CSV, TSV and delimited text, handled properly.** The from-scratch parser supports RFC-4180 quoting, escaped quotes (`""`), embedded delimiters and newlines, CRLF/LF/CR line endings, UTF-8 BOM stripping, ragged rows (padded to the widest row), and blank-line skipping. Unterminated quoted fields are reported as errors. Parsing is bounded (64 MiB file read limit, 200,000 rows, 512 columns).
- **Readable virtualized grid.** Only visible rows/columns are drawn, so large tables scroll without allocating widgets. The header row and row-number gutter stay in place; column widths are measured from the header plus sampled rows (clamped 72–320 px); horizontal and vertical scrollbars support click and drag; the mouse wheel scrolls rows and `Shift`+wheel scrolls columns. Empty, empty-file, header-only and no-match states have dedicated messages.
- **Live filter/search.** Type in the filter bar (`Ctrl+F`, `/`, or click it) to filter rows live, case-insensitively. Scope is either **all columns** or **this column**; matched cells get an accent highlight. `Esc` clears the filter (or returns focus to the grid). Filtering is a **view operation**: the Inspector notes that Save exports all rows.
- **Numeric-aware sorting that reorders the table.** `Sort ↑` / `Sort ↓`, `Ctrl+Up` / `Ctrl+Down`, or double-click a column header cycles ascending/descending. Values that both parse as finite numbers compare numerically (so `2` and `02` tie and `10` comes after `2`); otherwise values compare case-insensitively. Blank cells always sort last in both directions, and ties keep their original row order. Unlike filtering, sorting reorders the table data, is undoable and is reflected by Save (with an arrow in the column header).
- **Column selection and transforms.**
  - Click a column header to select the entire column (highlighted); click a cell to select just that cell. `Ctrl+Space` toggles column selection from the keyboard. Arrow keys move the selected cell, `Home`/`End` jump to the first/last column, `Ctrl+Home`/`Ctrl+End` jump to the first/last cell, and `PageUp`/`PageDown` move a screen at a time; selection auto-scrolls into view.
  - **Unique** removes duplicate rows. With a column selected it deduplicates by that column's value (keeping the first row); otherwise it deduplicates whole rows. It operates on the table's current row order and reports how many rows were removed.
  - **Keep col** keeps only the selected column; **Delete col** removes it (refusing to delete the only column). Both are undoable and refresh the view.
  - **Join…** (`Ctrl+J`) prompts for a second CSV/TSV file. It joins on the selected column: when both tables have a header, the selected left header name is matched case-insensitively to a right header; otherwise the same column index is used. It is an inner join that multiplies duplicate keys, omits the right key column, and keeps `left columns + right columns`. Duplicate header names in the added right columns are made unique (`name (2)`, …).
  - **Copy** (`Ctrl+C`) copies the selected cell, or—when a column is selected—all visible values of that column as newline-separated text. **Paste col** (`Ctrl+V`) reads newline-separated clipboard text, takes the first tab-separated field of each line, and overwrites the selected column starting at the selected row, appending empty rows as needed. A pasted column is undoable.
- **Undo/redo and unsaved-change protection.** Up to 24 full-table snapshots are kept in memory with action names shown in the status bar. `Ctrl+Z` undoes; `Ctrl+Y` or `Ctrl+Shift+Z` redoes. Sorting, Unique, Keep/Delete column, Join and Paste column push snapshots. Closing the window or `Ctrl+Q` with unsaved changes asks for confirmation; cancelling leaves the app open, and the title/chip show `*` while dirty.
- **Inspector panel.** Shows the selected column/row and the full cell value (wrapped, with an ellipsis when longer than eight lines), table path, row/column counts, header mode, export delimiter, active filter/scope, sort state, undo/redo counts and keyboard/mouse hints.
- **Shared shell.** `pui` supplies the topbar (**Open**, **Save**, **Save As**), status bar, brand tile (`tb`), prompts, confirms, file picker, light/dark themes and consistent focus/hover styling.

## Quick start

This is the `tablepretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\tablepretty
.\build.ps1                       # native Windows build -> .\tablepretty.exe
.\run.ps1                         # opens examples\sample.csv
.\run.ps1 -Theme dark
.\run.ps1 -File C:\path\data.tsv
.\run.ps1 -Render table.png
```

The optional Linux/WSL build:

```bash
cd prettysuite/tablepretty
./build.sh
./run.sh                                          # opens examples/sample.csv
./run.sh --theme dark examples/sample.csv
./run.sh --delimiter semicolon data.txt
./tablepretty --render table.png examples/sample.csv
```

Offscreen rendering needs no display:

```powershell
.\tablepretty.exe --render table.png --width 1280 --height 840 examples\sample.csv
.\tablepretty.exe --render dark.png --theme dark examples\sample.csv
.\tablepretty.exe --render min.png --width 940 --height 620 examples\sample.csv
```

Use `./tablepretty` on Linux/WSL instead of `.\tablepretty.exe`.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `tablepretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links only `libc.so.6` and `libm.so.6`; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/PIN), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `TABLEPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`.

## Using tablepretty

### Command line

```text
tablepretty [options] [table.csv|table.tsv|...]
```

With no file an empty table opens and the Save button asks for a path. Options:

| Option | Meaning |
| :--- | :--- |
| `--delimiter CHAR\|NAME` | Import delimiter: a single character, `tab`/`tsv`/`\\t`, `comma`/`csv`, `semicolon`, `pipe`/`psv`, or `space` |
| `--no-header` | Treat the first row as data. Default: the first row is the header row |
| `--theme light\|dark` | Start theme (default `light`) |
| `--width N`, `--height N` | Window/render size (default 1280×840, minimum 940×620) |
| `--render OUT.png` | Render the current table offscreen to a PNG and exit |
| `--version`, `--help` | Version / full usage text (includes keys and limits) |

Invalid option values exit 2; a missing/unreadable file exits 1 with a message on stderr. `~` expands to the home folder; relative paths resolve from the process working directory.

### Delimiters and formats

- **Auto-detection:** a `.tsv`/`.tab` file uses Tab, `.csv` uses comma, `.psv`/`.pipe` uses pipe and `.scsv`/`.ssv` uses semicolon. For other extensions (or when no hint matches), the first line is scanned outside quotes and the most frequent of Tab/comma/semicolon/pipe wins (ties favour Tab, then comma, semicolon, pipe); no delimiter found means comma. `--delimiter` overrides detection.
- **Save/Save As export:** the delimiter comes from the output extension using the same extension map, falling back to the delimiter in use. Thus `Save As` to `.tsv` converts a comma CSV to tabs, and `.csv` converts a TSV to commas. Fields containing the delimiter, a quote, CR/LF, or leading/trailing spaces/tabs are quoted with doubled quotes; rows end in `\n`.
- **Header mode:** `--no-header` (and the interactive Open/Join default stored from it) parses without a header. When there is no header, column labels are generated `A`, `B`, … `Z`, `AA`, … and all rows are data rows. A header row containing empty cells shows the generated letter in the grid while preserving the empty cell on save.
- **Document format:** table mode opens and saves CSV/TSV/DSV text. A native `.ptable` document format and `.xlsx` import/export belong to the spreadsheet phase below; there is no hidden metadata or proprietary format in this phase.

### Keyboard and mouse

| Input | Action |
| :--- | :--- |
| Click cell / click row number | Select that cell (row number selects the row's current column) |
| Click column header | Select the whole column; double-click cycles sort ascending/descending |
| Click filter bar or `Ctrl+F` or `/` | Focus the filter bar (`Tab` also toggles grid/filter focus) |
| Type in filter | Live filter; `Enter`/`Down` returns to the grid |
| `Esc` in filter | Clears the filter if non-empty, else returns focus to the grid |
| `Esc` in grid | Clears column selection, or the filter if one is active |
| Arrows, `PageUp`/`PageDown` | Move the selected cell one cell / one screen |
| `Home` / `End` | First / last column in the current row |
| `Ctrl+Home` / `Ctrl+End` | First cell / last cell of the visible grid |
| `Ctrl+Space` | Toggle whole-column selection for the current column |
| `Ctrl+Up` / `Ctrl+Down` | Sort the selected column ascending / descending |
| `Ctrl+U` | Unique (by selected column when a column is selected, else whole rows) |
| `Ctrl+K` | Keep only the selected column |
| `Ctrl+Delete` | Delete the selected column |
| `Ctrl+J` | Join with another CSV/TSV file (prompt for path) |
| `Ctrl+C` | Copy selected cell, or visible values of a selected column |
| `Ctrl+V` | Paste clipboard lines' first tab field into the selected column from the selected row |
| `Ctrl+Z` / `Ctrl+Y` / `Ctrl+Shift+Z` | Undo / redo / redo |
| `Ctrl+O` / `Ctrl+S` / `Ctrl+Shift+S` | Open picker / Save / Save As prompt |
| `Ctrl+Q` or window close | Quit; asks before discarding unsaved changes |
| Mouse wheel / `Shift`+wheel | Scroll rows / columns; drag or click the scrollbars |
| `F2` / `Ctrl+T` | Toggle light/dark theme (shared shell) |

Toolbar buttons mirror Sort ↑, Sort ↓, Unique, Keep col, Delete col, Join…, Copy and Paste col; the filter row has the search field, the **All columns / This column** scope toggle, and **Clear**.

### Working with a table

1. **Open** a file with `Ctrl+O` (file picker) or pass it on the command line. The chip/title show the basename and the status bar shows the counts. Empty files and header-only files still open and can be saved.
2. **Inspect** any cell: the Inspector shows its full value and position; the status bar's right side shows `visible of total rows · columns` while a filter is active.
3. **Select a column** by clicking its header (or `Ctrl+Space`), then apply a transform. **Unique**, **Keep col**, **Delete col**, **Join…**, **Copy** and **Paste col** all act on the selected column where relevant. Selecting a cell instead makes Unique whole-row.
4. **Filter** by typing in the bar and optionally switch scope to `This column`. Typing while scoped captures the currently selected column for the scoped filter; changing the scope or typing with another column selected updates it. Matched cells are highlighted.
5. **Sort** by double-clicking a column header (alternates ascending/descending), using the toolbar, or `Ctrl+Up`/`Ctrl+Down`. Sorting writes rows into the new table order; the header keeps a small arrow for the sort column.
6. **Save** (`Ctrl+S`) or **Save As** (`Ctrl+Shift+S`). Save writes the whole table in its stored order using the delimiter chosen for the output path; filtering does not remove rows from the saved file. Quitting with unsaved changes shows a danger-styled confirmation.

### Behaviour notes and limits

- **Limits:** 64 MiB input read cap, 200,000 rows and 512 columns (including the header row); 24 undo snapshots kept in memory. Joins that would exceed the row or column caps fail with a message. Allocation failures are reported with an error modal where practical.
- **Sort details:** values are compared numerically only if both sides parse as finite numbers after trimming surrounding spaces; otherwise case-insensitive text comparison is used. Whitespace-only cells count as blank and sort last. Ties preserve the pre-sort row order. Sorting pushes an undo snapshot and clears the prior sort indicator.
- **Unique details:** with a column selected, equality is exact string equality on that column; without one, every column must be equal. Rows are kept in current table order. No duplicates is a no-op and does not dirty the table.
- **Join details:** inner join; keys compare as exact strings (no trimming or case folding); duplicate right keys repeat the left row; the right key column is removed; if a left row has no match it is dropped entirely; right-only rows are ignored. Headerless joins use the same column index in both tables. `Join…` uses the same header flag as the current table when parsing the second file (auto delimiter detection still applies).
- **Paste column details:** clipboard text is split into lines (`\r` stripped); the first tab-separated field of each line is used; an empty clipboard is reported; pasting starts at the selected row's underlying table row (or appends when no rows are visible) and appends rows when needed. Copying a column emits plain newline-separated values (no CSV quoting) and includes only currently visible rows.
- **Clipboard** uses the X11 `CLIPBOARD` selection via the shared raw X11 client; on WSLg it is bridged to the Windows clipboard. Clipboard failures show a status message instead of crashing.
- **Save/quit:** `Save` without a path opens the Save As prompt. Successful Save updates the current path, delimiter and dirty marker. `Ctrl+Q` / window close prompts only when there are unsaved changes; `Esc` cancels.
- **Table mode is read-only for cells.** Editing values, adding/deleting rows, multiple sheets, formatting and formulas belong to the spreadsheet phase; in table mode, transformations plus paste-column are the data-change tools.

## Phase status: table mode shipped, spreadsheet engine in place, UI next

Roadmap item **tablepretty + spreadsheet** is one app with two faces. This release ships the **table face** end-to-end: CSV/TSV/DSV import/export, virtualized grid, live filter/search, numeric-aware sort, column selection, Unique/Keep/Delete/Join, copy/paste-column, undo/redo (24 snapshots), Inspector, unsaved-change guard and native/Linux builds. The **spreadsheet engine** is now in place under `src/sheet.h` and `src/sheet.c` and is compiled into both builds; the next step is wiring the spreadsheet grid/editor UI to it and exposing the `--sheet` face and `.ptable` auto-open. See [`ROADMAP.md`](../ROADMAP.md).

### Spreadsheet engine (implemented, UI wiring pending)

The engine is a complete, UI-independent workbook model written from scratch:

- **Workbook and sheets:** up to 12 sheets (1-based row/column limits 4,096 × 64; default sheet 100 × 26, default column width 90 px, row height 26 px), add/auto-name/rename/delete (not the last), active sheet, deep clone for undo snapshots, per-sheet column widths and row heights, and used-range/has-data helpers.
- **Cells and formats:** sparse cells store raw input (plain value or `=formula`), computed display text, numeric value, result kind (empty/number/text/boolean/error) and per-cell format: General, Text, Number (fixed two decimals) and Date (ISO `YYYY-MM-DD`; dates parse/format as days since 1970-01-01, with `0` = `1970-01-01`). Long plain text is preserved in full for display; values referenced through formulas are bounded to 255 bytes.
- **Formulas and recalculation:** arithmetic `+ - * / ^`, unary signs, parentheses, comparisons (`= <> < > <= >=`), string literals (doubled or backslash-escaped quotes), cell references (`A1`/`AB12`), ranges in function arguments (`A1:B3`), and case-insensitive functions `SUM`, `AVERAGE`/`AVG`, `MIN`, `MAX`, `COUNT`, `IF` (lazy branches). Errors propagate and render as `#DIV/0!`, `#VALUE!`, `#REF!`, `#NAME?` and `#CYCLE!`; recursive references detect cycles per recalculation pass. Recalculation evaluates all sheets and caches display values on cells.
- **Row/column edits:** insert/delete row or column with matrix/cell movement; formulas in the edited sheet have cell references rewritten, ranges/endpoints adjusted, and references to a deleted row/column replaced with `#REF!` inside the formula. Resize helpers clamp column widths 30–400 px and row heights 18–160 px. (Absolute `$A$1` references, cross-sheet references and general range rewriting are not supported.)
- **Clipboard ranges:** serialize a rectangular range to TSV using computed display values with quoting for tabs/newlines/quotes; parse TSV back (preserving blank rows and quoted fields), grow the sheet up to limits, and write raw values into the target cells. Clear and format rectangular ranges as well.
- **Files:** a versioned length-prefixed own format `PTABLE 1` stores active sheet, sheet names, dimensions, column widths, row heights, and cells (raw bytes length-prefixed so tabs/newlines/quotes survive). CSV/TSV/DSV import loads all rows as data into Sheet1; saving to `.csv`/`.tsv`/`.tab`/`.psv`/`.scsv` exports the active sheet's displayed values with the corresponding delimiter. Saving to `.ptable` (or any other extension) writes the own format.
- **Verification:** a 138-check engine suite (gcc `-Wall -Wextra`, ASan/UBSan and LeakSanitizer clean) covers workbook/sheet lifecycle, formats and dates, arithmetic/precedence/comparisons, all functions and ranges, lazy `IF`, error propagation, cycles and resolution, insert/delete row/column reference rewriting with `#REF!`, width/height clamps, range clear/format, TSV clipboard roundtrips with blank rows/quoting/growth, clone independence, `.ptable` roundtrips (multiple sheets, newlines, formats, sizes), CSV/TSV/PSV import/export, tiny-sheet delete refusal and corrupt/missing file errors. A 36-check native Windows (AndoC/BP) harness exercises the engine on `F:` paths with `PTABLE`/TSV/CSV roundtrips.

Remaining spreadsheet UI/face work (next round): spreadsheet grid drawing/editing and keyboard model, toolbar (insert/delete row/column, formats, sheet add/rename/delete), formula bar, sheet tabs, range selection/drag and copy/paste wiring, column/row resize dragging, undo/redo snapshots, `--sheet`/`.ptable` launch integration, CLI options and docs/tests. Then `.xlsx` (OOXML) import/export using the suite's ZIP/DEFLATE + XML subset, followed by ODS only if worthwhile. No macros, pivot tables, cloud collaboration or internet.

## Building, layout and tests

`tablepretty/` layout:

```text
tablepretty/
├── src/
│   ├── table.h/.c    table model, DSV parser/serializer, limits, numeric parse,
│   │                 sort comparator, filter matching, unique/reorder/keep/delete/
│   │                 join/paste-column transforms
│   ├── sheet.h/.c    spreadsheet engine: workbooks/sheets, sparse cells, formats,
│   │                 dates, formula parser/evaluator + recalculation, cycles,
│   │                 row/column edits with ref rewriting, TSV range clipboard,
│   │                 PTABLE 1 and CSV/TSV/PSV import/export
│   ├── app.h/.c      app state, undo/redo snapshots, layout geometry, filter/sort
│   │                 wiring, transforms, file open/save, clipboard, CLI/main
│   └── draw.c        toolbar, filter bar, virtualized grid, scrollbars, Inspector
├── examples/sample.csv
├── docs/screenshot-{table,dark,min}.png
├── build.ps1, build.sh
├── run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

Build and checks:

```powershell
cd tablepretty
.\build.ps1 -Clean                          # native -> tablepretty.exe
.\build.ps1 -Target linux -Clean            # Linux ELF -> tablepretty
.\build.ps1 -Console                        # native console subsystem for debugging
.\tablepretty.exe --render out.png examples\sample.csv
```

`build.sh` builds Linux by default and accepts `windows` / `--console`; if a native `andoc` is not on `PATH` it invokes `build.ps1` through PowerShell interop. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` runs it directly.

### Verification performed

The test sources live outside the repo (in the suite's `paint-test/` scratch directory); results:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Table engine C test (gcc, `-Wall -Wextra`) | 65 | Pass |
| Table engine under ASan/UBSan | 65 | Pass, no sanitizer findings |
| Native Windows table engine test (AndoC/BP, `F:` paths, file roundtrip) | 23 | Pass |
| Synthetic X11 GUI flow (sort/undo/redo/filter/clipboard/copy/paste/join/Save As/TSV export/quit guard) | 20 | Pass |
| Synthetic GUI unique-column + undo/restore | 3 | Pass |
| Synthetic GUI keyboard navigation / column copy | 7 | Pass |
| Synthetic GUI wheel + Shift+wheel / scrollbar | 4 | Pass |
| All GUI suites against the built Linux ELF | 34 | Pass |
| All four GUI suites under ASan/UBSan | 34 | Pass, no sanitizer findings |
| Spreadsheet engine C test (gcc, `-Wall -Wextra`) | 138 | Pass |
| Spreadsheet engine under ASan/UBSan + LeakSanitizer | 138 | Pass, no findings/leaks |
| Native Windows spreadsheet engine harness (AndoC/BP, `F:` paths) | 36 | Pass |
| Native CLI + render suite (table mode) | 24 | Pass |

The native binary is about 1.22 MB (`tablepretty.exe`, now also linking the spreadsheet engine); the Linux ELF is about 534 KB. The table engine suite covers quoting/embedded newlines/escapes, BOM+CRLF+blank lines, ragged padding, empty/header-only/unterminated input, auto-detection, CSV/TSV serialization and file roundtrips, clone, numeric-aware stable sorting with blanks last, filter matching, whole-row and per-column Unique, Keep/Delete, inner Join (header matching, unique header names, no match, headerless), paste-column overwrite/append/tab handling, and filter matching. The spreadsheet engine suite covers the workbook/formula/format/file model listed above; see the engine section for details. GUI tests use the shared synthetic X11 driver (libX11 `XSendEvent` under WSLg) and the Windows clipboard bridge, verifying real key/mouse/wheel paths, clipboard copy/paste, prompts and saved file bytes; the wheel scenario also exercises the shared `pui` wheel-state forwarding used by `Shift`+wheel column scrolling.

### License

Original tablepretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); see [`NOTICE`](NOTICE) for stb attribution and the AndoC build credit.
