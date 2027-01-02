# tablepretty

**A small, fast table viewer/transformer and spreadsheet workbook.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, and built on the shared `prettyui` shell and `prettycore` helpers. The DSV parser/writer, numeric-aware sort, filter, unique/join/keep/delete transforms, column paste, virtualized table grid, spreadsheet workbook/formula engine, editable sheet grid and Inspector are written from scratch.

It is one app with two faces:

- **Table mode** (default; `tablepretty data.csv`) — CSV/TSV/DSV viewer and transformer.
- **Spreadsheet mode** (`tablepretty --sheet` or any `.ptable`/`.xlsx` file) — multi-sheet editable workbook with formulas, formats, undo/redo, `.ptable` storage and OOXML `.xlsx` import/export.

![tablepretty table mode in the light theme](docs/screenshot-table.png)

<p align="center"><em>Table mode with <code>examples/sample.csv</code>: a virtualized grid with sticky header and row numbers, toolbar transforms, a live filter bar, and an Inspector showing the selected cell, table details and hints.</em></p>

![tablepretty table mode in the dark theme](docs/screenshot-dark.png)

<p align="center"><em>The same table in the dark theme. The shared <code>pui</code> shell supplies the topbar, status bar, modals, file picker and theme toggle (<code>F2</code> / <code>Ctrl+T</code>).</em></p>

![tablepretty at the minimum window size](docs/screenshot-min.png)

<p align="center"><em>At the minimum 940×620 size the grid shows its horizontal scrollbar and clips columns cleanly; the toolbar and Inspector adapt to the narrower layout.</em></p>

![tablepretty spreadsheet face with the budget workbook](docs/screenshot-sheet.png)

<p align="center"><em>Spreadsheet face on <code>examples/budget.ptable</code>: editable variable-size grid with column/row headers, formula bar, toolbar (+Row/-Row/+Col/-Col, Gen/Text/Num/Date, +Sheet/Rename/Del Sheet), styled cell formats, computed formulas and sheet tabs (Budget / Rates).</em></p>

![tablepretty spreadsheet face in the dark theme](docs/screenshot-sheet-dark.png)

<p align="center"><em>The spreadsheet face in the dark theme. Numbers are right-aligned, errors use the error colour, the active cell has an accent border, and sheet tabs show the active sheet. A minimum-size render is in <a href="docs/screenshot-sheet-min.png"><code>docs/screenshot-sheet-min.png</code></a>.</em></p>

![tablepretty opening the sample .xlsx workbook](docs/screenshot-xlsx.png)

<p align="center"><em>Opening <code>examples/sample.xlsx</code> (an .xlsx workbook produced with openpyxl): sheet names, shared strings, numbers, formulas (recalculated: Design 91, Hosting 119.88, Total 210.88), date-formatted cells, booleans and the active sheet are imported into the editable grid; the Notes sheet is preserved as a tab.</em></p>

## Highlights

- **Two faces in one binary.** Table mode is the default for CSV/TSV/DSV files; spreadsheet mode opens automatically for `.ptable` or `.xlsx` files or with `--sheet` / `--mode sheet`. Both share the topbar (Open/Save/Save As), status bar, prompts, picker, brand tile, themes and light/dark palette.
- **Spreadsheet workbook.** Up to 12 sheets, 4,096 rows × 64 columns (default 100 × 26), sparse cells, editable grid with variable column widths (30–400 px) and row heights (18–160 px), formula bar, toolbar, sheet tabs, 24-snapshot undo/redo, dirty guard, and `.ptable`, `.xlsx` plus CSV/TSV/PSV I/O. The workbook engine is in [`sheet.h`](src/sheet.h)/[`sheet.c`](src/sheet.c); the UI is in [`sheetapp.c`](src/sheetapp.c)/[`sheetdraw.c`](src/sheetdraw.c). See **Using the spreadsheet face** below.
- **OOXML `.xlsx` import/export.** Reads `.xlsx` ZIP packages through [shrinkpretty](../shrinkpretty/README.md)'s archive reader/DEFLATE and writes them with its reusable in-memory `archive_zip_pack` writer and DEFLATE. Import handles `xl/workbook.xml` sheet names/order/active tab, workbook relationships and worksheet targets, `sharedStrings.xml`, inline strings, formula cells (recalculated after import), numeric cells, date-formatted serials (converted between Excel's 1900 epoch and the engine's 1970 serial), booleans (`=TRUE`/`=FALSE`), error cells, `styles.xml` cell formats (General/Text/Number/Date from built-in/custom number formats), column widths and row heights. Export writes a minimal valid package: content types, root/workbook relationships, workbook parts, styles (four cell formats), worksheet XML using inline strings, formulas with cached values, dates as Excel serials with the date style, dimensions, column widths/row heights, and the active tab; it uses inline strings so no shared-strings part is needed. Packages were cross-checked against openpyxl 3.1.5 (import of an openpyxl-generated workbook and validation of tablepretty-written files). **Not in this subset:** macros/VBA, merged cells, comments, charts, drawings/images, conditional formatting, data validation, pivot tables, defined names, external links, text styling beyond cell formats, and password protection; ODS remains later.
- **Formulas and recalculation.** Arithmetic (`+ - * / ^`), unary signs, parentheses, comparisons (`= <> < > <= >=`), strings, cell references (`A1`, `AB12`), ranges (`A1:B3`), and `SUM`, `AVERAGE`/`AVG`, `MIN`, `MAX`, `COUNT`, lazy `IF`. Recalculation keeps dependent cells current; errors display as `#DIV/0!`, `#VALUE!`, `#REF!`, `#NAME?` and `#CYCLE!`. Row/column insert/delete rewrites formula references and marks deleted references with `#REF!`.
- **Formats and ranges.** General, Text, Number (two decimals) and Date (`YYYY-MM-DD`; serial days since 1970-01-01). Select cells with click/drag or Shift+arrows, copy/paste rectangular ranges as TSV, clear ranges with Delete, and apply formats to the whole selection.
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
.\run.ps1                         # table mode: examples\sample.csv
.\run.ps1 -Theme dark
.\run.ps1 -File C:\path\data.tsv
.\run.ps1 -Sheet                  # spreadsheet mode: examples\budget.ptable
.\run.ps1 -Sheet -File C:\path\book.ptable
.\run.ps1 -Sheet -File examples\sample.xlsx
.\run.ps1 -Render table.png
```

The optional Linux/WSL build:

```bash
cd prettysuite/tablepretty
./build.sh
./run.sh                                          # table mode: examples/sample.csv
./run.sh --theme dark examples/sample.csv
./run.sh --delimiter semicolon data.txt
./run.sh --sheet examples/budget.ptable           # spreadsheet mode
./run.sh --sheet examples/sample.xlsx
./tablepretty --render table.png examples/sample.csv
./tablepretty --sheet --render sheet.png examples/budget.ptable
./tablepretty --render xlsx.png examples/sample.xlsx
```

Offscreen rendering needs no display:

```powershell
.\tablepretty.exe --render table.png --width 1280 --height 840 examples\sample.csv
.\tablepretty.exe --render dark.png --theme dark examples\sample.csv
.\tablepretty.exe --render min.png --width 940 --height 620 examples\sample.csv
.\tablepretty.exe --sheet --render sheet.png --width 1280 --height 840 examples\budget.ptable
.\tablepretty.exe --render sheet-dark.png --theme dark examples\budget.ptable   # .ptable auto-selects sheet mode
.\tablepretty.exe --render xlsx.png examples\sample.xlsx                       # .xlsx auto-selects sheet mode
```

Use `./tablepretty` on Linux/WSL instead of `.\tablepretty.exe`.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `tablepretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links only `libc.so.6` and `libm.so.6`; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `TABLEPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`.

## Using tablepretty

### Command line

Table face (default; CSV/TSV/DSV files and no-extension paths):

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

Spreadsheet face (selected by `--sheet`, `--mode sheet`, `--mode=sheet`, or a positional `.ptable`/`.xlsx` file; tablepretty catches these before table parsing):

```text
tablepretty --sheet [options] [workbook.ptable|workbook.xlsx|data.csv|data.tsv]
tablepretty [options] workbook.ptable|workbook.xlsx
```

`tablepretty --sheet --help` prints the full spreadsheet option/key reference. The spreadsheet face accepts `--sheet`, `--mode sheet`, the same `--theme`, `--width`, `--height`, `--render`, `--version`, `--help` options, and one file (`.ptable`, `.xlsx`, or CSV/TSV/PSV/DSV imported into Sheet1). `run.ps1 -Sheet` / `run.ps1 -Sheet -File <path>` forwards `--sheet`; with no `-File` it opens `examples\budget.ptable`. Invalid option values exit 2 in both faces; missing/corrupt files exit 1 with a stderr message. `~` expands to the home folder; relative paths resolve from the process working directory.

### Delimiters and formats

- **Auto-detection (CSV/TSV/DSV import):** a `.tsv`/`.tab` file uses Tab, `.csv` uses comma, `.psv`/`.pipe` uses pipe and `.scsv`/`.ssv` uses semicolon. For other extensions (or when no hint matches), the first line is scanned outside quotes and the most frequent of Tab/comma/semicolon/pipe wins (ties favour Tab, then comma, semicolon, pipe); no delimiter found means comma. `--delimiter` overrides detection in table mode.
- **Table-mode Save/Save As export:** the delimiter comes from the output extension using the same extension map, falling back to the delimiter in use. Thus `Save As` to `.tsv` converts a comma CSV to tabs, and `.csv` converts a TSV to commas. Fields containing the delimiter, a quote, CR/LF, or leading/trailing spaces/tabs are quoted with doubled quotes; rows end in `\n`.
- **Header mode (table mode):** `--no-header` (and the interactive Open/Join default stored from it) parses without a header. When there is no header, column labels are generated `A`, `B`, … `Z`, `AA`, … and all rows are data rows. A header row containing empty cells shows the generated letter in the grid while preserving the empty cell on save.
- **Document format:** table mode opens and saves CSV/TSV/DSV text. Spreadsheet mode reads/writes the native length-prefixed `PTABLE 1` workbook format (all sheets, raw/formula text, formats, column widths and row heights), imports/exports OOXML `.xlsx` (sheet names/order/active tab, raw values/formulas, formats, widths/heights; see the `.xlsx` highlight above for the supported subset), opening `.csv`/`.tsv`/`.psv`/... in spreadsheet mode imports all rows as values into Sheet1, and saving a spreadsheet to those extensions exports the active sheet's displayed values. ODS remains a later roadmap item.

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
- **Table mode is read-only for cells.** Use the spreadsheet face (`--sheet` or a `.ptable` file) when you need to edit cell values, add/delete/resize rows and columns, format cells, manage multiple sheets or use formulas; table mode keeps its dedicated filter/sort/transform workflow.

## Using the spreadsheet face

Launch it with `tablepretty --sheet` (new workbook), `tablepretty --sheet data.csv` (CSV imported into Sheet1), `tablepretty --sheet book.ptable`, `tablepretty --sheet book.xlsx`, `tablepretty book.ptable`, `tablepretty book.xlsx`, or `tablepretty --mode sheet ...`; `.ptable`/`.xlsx` positional files auto-select the spreadsheet face. `run.ps1 -Sheet` uses `examples\budget.ptable` by default.

### Layout

- **Topbar:** Open, Save, Save As (shared shell); `Ctrl+T` or the titlebar theme button toggles light/dark. (In the spreadsheet face `F2` is reserved for cell editing, so it does not toggle the theme there.)
- **Toolbar:** `+Row`, `-Row`, `+Col`, `-Col`, `Gen`, `Text`, `Num`, `Date`, `+Sheet`, `Rename`, `Del Sheet`. The active format button highlights when the entire selection shares that format. Disabled buttons grey out at row/column/sheet limits. The toolbar hint shows the editing/range shortcuts.
- **Formula bar:** a reference box (`A1`, or `A1:B3` for a range) and an editable field showing the active cell's raw input (formula text if it starts with `=`). Click the field to edit the current cell.
- **Grid:** column headers (letters A, B, … BL) across the top, row numbers in the left gutter, scrollbars on the right/bottom, and active-cell/selection highlights. Numbers/booleans/errors are right-aligned; text is left-aligned. Values are fitted inside each cell (with ellipsis when clipped); the formula bar shows the full raw input.
- **Sheet tabs:** below the grid; click a tab to switch, or use `Ctrl+PageUp` / `Ctrl+PageDown`.

### Editing and navigation

- **Select:** click a cell; drag to select a rectangular range; `Shift`+arrows extend from the active cell; click a column/row header to select the whole column/row.
- **Edit:** type any printable character to replace the active cell's contents and enter editing; `F2`, double-click, or clicking the formula bar edits the existing contents. While editing, the formula bar shows a cursor and the active cell previews the edit text.
- **While editing:** `Enter` commits and moves down (`Shift+Enter` up), `Tab` commits and moves right (`Shift+Tab` left), `Esc` cancels, `Up`/`Down` commit and move, `Backspace`/`Delete` edit the text, `Left`/`Right`/`Home`/`End` move the edit cursor, and typing inserts UTF-8 characters. `Ctrl+S` commits then saves.
- **Grid keys:** arrows move (clearing the range); `Shift`+arrows extend the range; `Tab`/`Shift+Tab` move right/left; `Enter`/`Shift+Enter` move down/up; `PageUp`/`PageDown` move one screen; `Home`/`End` go to the first/last used column (`Shift` extends); `Ctrl+Home` goes to A1; `Ctrl+End` goes to the bottom-right of the used bounds; `Delete`/`Backspace` clear the selection (contents and formats); `Esc` collapses a range to the active cell.
- **Copy/paste ranges:** `Ctrl+C` serializes the selection as TSV using displayed values (tabs/newlines/quotes quoted); `Ctrl+V` parses TSV (including quoted fields and blank rows), grows the sheet if needed, and writes raw values starting at the active cell (pasting formulas evaluates them). The selection becomes the pasted rectangle.
- **Formats:** `Gen`, `Text`, `Num` (two decimals), `Date` (`YYYY-MM-DD`, serial days since 1970-01-01 where `0` is `1970-01-01`) apply to the whole selection. Text preserves numeric-looking input as literal text (e.g. `007`); Number falls back to text for non-numeric input; Date parses ISO dates or numeric serials. Formatting an empty cell keeps the format for the value entered later.
- **Row/column structure:** `+Row`/`-Row` insert above/delete the active row; `+Col`/`-Col` insert left/delete the active column. Inserting shifts cells and rewrites formula references; deleting replaces references to the removed row/column with `#REF!`. Deleting the last row/column is refused. `+Sheet` adds the next auto-named `SheetN`, `Rename` prompts for a unique name, and `Del Sheet` deletes the active sheet (asking first when it contains data; the last sheet cannot be deleted).
- **Resize:** drag a column-header separator to change that column's width (clamped 30–400 px); drag a row-number separator to change that row's height (clamped 18–160 px). Resize changes are undoable.
- **Undo/redo:** `Ctrl+Z` / `Ctrl+Y` (or `Ctrl+Shift+Z`) with up to 24 full-workbook snapshots. Edits, paste, clear, format, row/column insert/delete/resize, sheet add/rename/delete and resize push snapshots; switching sheets, scrolling and selection do not. Save records the saved snapshot; undo/redo after Save updates `*`/dirty state accurately. `Ctrl+Q` or window close with unsaved changes asks before discarding.
- **Open/Save:** Open picks `.ptable`, CSV/TSV/PSV/DSV; `.ptable` files load all sheets/formulas/formats/sizes; DSV files import all rows as values into Sheet1 (100×26 minimum/default dimensions). Save writes `.ptable` unless the path ends in `.csv`/`.tsv`/`.tab`/`.psv`/`.scsv`/`.ssv`/`.pipe`, in which case the active sheet's displayed values are exported with that delimiter (truncated to the used range; empty sheet writes an empty file). Save As with no path defaults to `table.ptable`.
- **CLI:** `tablepretty --sheet --help` lists the face's options and keys; `tablepretty --sheet --version` prints `tablepretty 1.0`.

### Formulas, formats and limits

- **Workbook limits:** 12 sheets, 4,096 rows × 64 columns; default 100 × 26; default column width 90 px and row height 26 px.
- **Formulas:** start with `=`; support `+ - * / ^`, unary signs, parentheses, comparisons (`= <> < > <= >=`), string literals (doubled or backslash-escaped quotes), cell references `A1`/`AB12`, ranges `A1:B3` in function arguments, booleans `TRUE`/`FALSE`, and case-insensitive `SUM`, `AVERAGE`/`AVG`, `MIN`, `MAX`, `COUNT`, `IF` (lazy branches). Errors propagate and display as `#DIV/0!`, `#VALUE!`, `#REF!`, `#NAME?`, `#CYCLE!`; circular references are detected. Recalculation runs after every edit/structural change across the workbook.
- **Known limitations:** only A1-style relative references (no `$A$1` absolute mode), no cross-sheet references, no named ranges, no string concatenation operator, and values read through formulas are capped at 255 bytes (long plain text still displays in full). Grid text is clipped per cell rather than overflowing. CSV export includes only the active sheet and trimmed used bounds; CSV import creates one sheet of values. `.xlsx` and ODS are not supported yet.

## Phase status: both faces and .xlsx shipped

Roadmap item **tablepretty + spreadsheet** now ships **both faces and `.xlsx` import/export** end-to-end: table mode (CSV/TSV/DSV import/export, virtualized grid, filter/search, numeric-aware sort, column selection, Unique/Keep/Delete/Join, copy/paste column, undo/redo, Inspector, unsaved-change guard) and spreadsheet mode (editable multi-sheet workbook grid, formula bar, toolbar, sheet tabs, formulas/recalculation, formats, row/column edits with ref rewriting, range clipboard, resize dragging, undo/redo, dirty guard, `.ptable` + `.xlsx` + CSV/TSV I/O, CLI/launch integration). Both build natively for Windows and as Linux ELF. ODS and richer workbook features remain optional backlog. See [`ROADMAP.md`](../ROADMAP.md). No macros, pivot tables, cloud collaboration or internet.

### Spreadsheet engine (implemented)

The engine is a complete, UI-independent workbook model written from scratch:

- **Workbook and sheets:** up to 12 sheets (1-based row/column limits 4,096 × 64; default sheet 100 × 26, default column width 90 px, row height 26 px), add/auto-name/rename/delete (not the last), active sheet, deep clone for undo snapshots, per-sheet column widths and row heights, and used-range/has-data helpers.
- **Cells and formats:** sparse cells store raw input (plain value or `=formula`), computed display text, numeric value, result kind (empty/number/text/boolean/error) and per-cell format: General, Text, Number (fixed two decimals) and Date (ISO `YYYY-MM-DD`; dates parse/format as days since 1970-01-01, with `0` = `1970-01-01`). Long plain text is preserved in full for display; values referenced through formulas are bounded to 255 bytes.
- **Formulas and recalculation:** arithmetic `+ - * / ^`, unary signs, parentheses, comparisons (`= <> < > <= >=`), string literals (doubled or backslash-escaped quotes), cell references (`A1`/`AB12`), ranges in function arguments (`A1:B3`), and case-insensitive functions `SUM`, `AVERAGE`/`AVG`, `MIN`, `MAX`, `COUNT`, `IF` (lazy branches). Errors propagate and render as `#DIV/0!`, `#VALUE!`, `#REF!`, `#NAME?` and `#CYCLE!`; recursive references detect cycles per recalculation pass. Recalculation evaluates all sheets and caches display values on cells.
- **Row/column edits:** insert/delete row or column with matrix/cell movement; formulas in the edited sheet have cell references rewritten, ranges/endpoints adjusted, and references to a deleted row/column replaced with `#REF!` inside the formula. Resize helpers clamp column widths 30–400 px and row heights 18–160 px. (Absolute `$A$1` references, cross-sheet references and general range rewriting are not supported.)
- **Clipboard ranges:** serialize a rectangular range to TSV using computed display values with quoting for tabs/newlines/quotes; parse TSV back (preserving blank rows and quoted fields), grow the sheet up to limits, and write raw values into the target cells. Clear and format rectangular ranges as well.
- **Files:** a versioned length-prefixed own format `PTABLE 1` stores active sheet, sheet names, dimensions, column widths, row heights, and cells (raw bytes length-prefixed so tabs/newlines/quotes survive). `.xlsx` imports/exports OOXML (see the `.xlsx` highlight above; import converts Excel date serials to the engine's 1970-based dates and recalculates formulas; export writes inline strings, formulas with cached values, dates as Excel serials and four cell formats via shrinkpretty's archive/DEFLATE). CSV/TSV/DSV import loads all rows as data into Sheet1; saving to `.csv`/`.tsv`/`.tab`/`.psv`/`.scsv` exports the active sheet's displayed values with the corresponding delimiter. Saving to `.ptable` (or any other extension) writes the own format.
- **Verification:** a 138-check engine suite (gcc `-Wall -Wextra`, ASan/UBSan and LeakSanitizer clean) covers workbook/sheet lifecycle, formats and dates, arithmetic/precedence/comparisons, all functions and ranges, lazy `IF`, error propagation, cycles and resolution, insert/delete row/column reference rewriting with `#REF!`, width/height clamps, range clear/format, TSV clipboard roundtrips with blank rows/quoting/growth, clone independence, `.ptable` roundtrips (multiple sheets, newlines, formats, sizes), CSV/TSV/PSV import/export, tiny-sheet delete refusal and corrupt/missing file errors. A 36-check native Windows (AndoC/BP) harness exercises the engine on `F:` paths with `PTABLE`/TSV/CSV roundtrips. A 35-check `.xlsx` engine suite covers export/import roundtrips and rejection paths, a 12-check test imports an openpyxl-generated workbook, and openpyxl 3.1.5 validates tablepretty-written `.xlsx` packages (values, formulas, date types, booleans, formats, widths/heights, active sheet, cached values).

ODS and richer workbook features (merged cells, more number formats, styling) remain optional backlog after the shipped `.xlsx` import/export. No macros, pivot tables, cloud collaboration or internet.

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
│   ├── sheetapp.h/.c spreadsheet face: workbook state, 24-snapshot undo/redo,
│   │                 edit buffer, range selection, toolbar actions, sheet tabs,
│   │                 resize/scroll dragging, clipboard, file I/O, CLI dispatch
│   ├── sheetdraw.c   spreadsheet drawing: toolbar, formula bar, variable-size
│   │                 grid, headers, selection, scrollbars, sheet tabs
│   ├── app.h/.c      table face state, undo/redo snapshots, layout geometry,
│   │                 filter/sort wiring, transforms, clipboard, table CLI/main
│   └── draw.c        table toolbar, filter bar, virtualized grid, scrollbars,
│                     Inspector
├── examples/sample.csv, budget.ptable
├── docs/screenshot-{table,dark,min,sheet,sheet-dark,sheet-min}.png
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
.\tablepretty.exe --sheet --render sheet.png examples\budget.ptable
```

`build.sh` builds Linux by default and accepts `windows` / `--console`; if a native `andoc` is not on `PATH` it invokes `build.ps1` through PowerShell interop. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` runs it directly. Native/Linux builds link table, sheet, xlsx, shrinkpretty's archive/deflate, sheetapp, sheetdraw, draw, app, pc and the five shared prettyui units (15 sources natively). The shared `PuiSpec.f2_edit` flag lets the spreadsheet face keep `F2` for editing while other apps keep `F2` as the theme shortcut. Building now needs `../shrinkpretty/src` present (for `archive.c`, `deflate.c` and `archive.h`), in addition to `../shared/` and `../vendor/andoc/`.

### Verification performed

The test sources live outside the repo (in the suite's `paint-test/` scratch directory); results:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Table engine C test (gcc, `-Wall -Wextra`) | 65 | Pass |
| Table engine under ASan/UBSan | 65 | Pass, no sanitizer findings |
| Native Windows table engine test (AndoC/BP, `F:` paths, file roundtrip) | 23 | Pass |
| Synthetic X11 table GUI flow (sort/undo/redo/filter/clipboard/copy/paste/join/Save As/TSV export/quit guard) | 20 | Pass |
| Synthetic table GUI unique-column + undo/restore | 3 | Pass |
| Synthetic table GUI keyboard navigation / column copy | 7 | Pass |
| Synthetic table GUI wheel + Shift+wheel / scrollbar | 4 | Pass |
| All four table GUI suites against the built Linux ELF | 34 | Pass |
| All four table GUI suites under ASan/UBSan | 34 | Pass, no sanitizer findings |
| Spreadsheet engine C test (gcc, `-Wall -Wextra`) | 138 | Pass |
| Spreadsheet engine under ASan/UBSan + LeakSanitizer | 138 | Pass, no findings/leaks |
| Native Windows spreadsheet engine harness (AndoC/BP, `F:` paths) | 36 | Pass |
| `.xlsx` export/import engine C test (values, formulas, dates, booleans, errors, text/XML escaping, formats, widths/heights, active sheet, second sheet, bad-file rejection) | 35 | Pass under gcc `-Wall -Wextra`, ASan/UBSan + LeakSanitizer, and native AndoC/BP |
| `openpyxl`-generated workbook import test (shared strings, dates, booleans, SUM/arithmetic formulas, widths/heights, multiple sheets) | 12 | Pass under gcc/ASan and native AndoC/BP |
| `.xlsx` packages written by tablepretty validated with `openpyxl` 3.1.5 (values, formulas, date types, booleans, number formats, widths/heights, active sheet, cached values) | — | Pass |
| Synthetic X11 spreadsheet GUI flow on an imported `.xlsx` (open `xlsx-gui.xlsx`, edit Notes!A6 via F2/navigation, Ctrl+S, Ctrl+Q; `openpyxl` validates the saved workbook) | 2 | Pass on the built Linux ELF and ASan/UBSan |
| Native `.xlsx` CLI/render suite (auto sheet-face detection, dark/minimum/uppercase-extension/exported-workbook renders, source hash unchanged, missing/corrupt rejection, window launch) | 10 | Pass |
| Synthetic X11 spreadsheet GUI flow (typing/formulas/F2/formula-bar edit/recalc, undo/redo, Number/Date formats, row/column insert with ref shifts, sheets add/rename/delete-confirm/undo, TSV range copy/paste/clear, column/row resize dragging, scroll/Ctrl+End, dirty quit guard) | 34 | Pass |
| Spreadsheet GUI flow against the built Linux ELF | 34 | Pass |
| Spreadsheet GUI flow under ASan/UBSan | 34 | Pass, no sanitizer findings |
| Native CLI + render suite (table mode) | 24 | Pass |
| Native CLI + render suite (sheet mode: options/errors, .ptable auto-detect, --sheet/--mode/mode=sheet, CSV import, empty/new/min/dark renders, run.ps1 -Sheet, window launch) | 20 | Pass |

The native binary is about 1.44 MB (`tablepretty.exe`, both faces, the spreadsheet engine plus shrinkpretty's ZIP/DEFLATE units linked); the Linux ELF is about 774 KB. The table engine suite covers quoting/embedded newlines/escapes, BOM+CRLF+blank lines, ragged padding, empty/header-only/unterminated input, auto-detection, CSV/TSV serialization and file roundtrips, clone, numeric-aware stable sorting with blanks last, filter matching, whole-row and per-column Unique, Keep/Delete, inner Join (header matching, unique header names, no match, headerless), paste-column overwrite/append/tab handling, and filter matching. The spreadsheet engine suite covers the workbook/formula/format/file model listed above. The `.xlsx` engine suite writes a two-sheet workbook (numbers, formulas, error/boolean formulas, dates, Unicode and XML-special text, Text/Number/Date formats, widths/heights, active sheet), reloads it, checks every value/format/dimension, rejects a non-ZIP file while leaving the target unchanged, and rejects an empty workbook export; the separate openpyxl-generated workbook test validates shared strings, Excel date serial conversion, booleans, SUM recalculation, widths and heights. Table and spreadsheet GUI tests use the shared synthetic X11 driver (libX11 `XSendEvent` under WSLg) and the Windows clipboard bridge, verifying real key/mouse/drag/wheel paths, clipboard copy/paste, prompts, and saved file bytes; the table wheel scenario also exercises the shared `pui` wheel-state forwarding used by `Shift`+wheel column scrolling. The `.xlsx` GUI flow edits an imported workbook and validates the saved file with openpyxl (including the untouched second sheet and formulas).

### License

Original tablepretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); see [`NOTICE`](NOTICE) for stb attribution and the AndoC build credit.


## Headless `xlsx` to CSV conversion (command line)

The spreadsheet engine can convert an OOXML workbook without opening a window, mouse or X server:

```sh
tablepretty --xlsx-to-csv book.xlsx                 # CSV for the workbook's active sheet -> stdout
tablepretty --xlsx-to-csv book.xlsx report.csv      # write a CSV file atomically
tablepretty --xlsx-to-csv=report.csv book.xlsx      # same, option=value form
tablepretty book.xlsx --xlsx-to-csv -               # input-first and explicit stdout

tablepretty --xlsx-to-csv book.xlsx --list-sheets   # names, one per line
tablepretty --xlsx-to-csv book.xlsx --sheet-name Notes report.csv
tablepretty --xlsx-to-csv book.xlsx --sheet-index 2 --delimiter tab report.tsv
tablepretty --xlsx-to-csv book.xlsx --output report.csv --delimiter ';'
```

- `--xlsx-to-csv IN.xlsx [OUT]` reads the same `.xlsx` importer as the GUI: shared/inline strings, numbers, booleans, dates, formula cells, number formats, widths/heights and active-sheet selection. Formula cells export their calculated/displayed values, just as spreadsheet Save As CSV does.
- `OUT` omitted or `-` writes CSV to standard output. A file path is written with the existing atomic file writer. CSV quoting/escaping is the shared `tp_serialize_dsv` implementation (quotes, delimiters, embedded newlines preserved).
- Default worksheet is `doc.active` (the workbook's `activeTab`, falling back to the first sheet). Select another with `--sheet-name NAME` (exact match, then case-insensitive) or `--sheet-index N` (1-based). They are mutually exclusive.
- `--list-sheets` prints worksheet names and exits; combine with the same input/flag order shown above.
- `--delimiter CHAR|NAME` defaults to comma and accepts a single character or `tab`/`tsv`, `comma`/`csv`, `pipe`/`psv`, `semicolon`, `space` (also `--delimiter=...`). `-o FILE` / `--output FILE` are aliases for the positional output; `--xlsx-to-csv=FILE` is also accepted.
- Errors go to stderr with a non-zero exit code: missing input (2), non-`.xlsx` input (2), invalid/unknown option (2), unreadable/corrupt workbook (1), unknown worksheet, out-of-range index (2), conflicting selectors (2), or output write failure (1).
- Verified on the native Windows binary against `examples/sample.xlsx`: stdout and file output are byte-identical CSV (Budget: formulas recalculated to 91 / 119.88 / 210.88 with ISO dates and `Approved,TRUE`), `--list-sheets` prints `Budget` and `Notes`, named/indexed Notes export quotes the embedded comma, tab conversion writes real tabs, and all error cases above return the documented codes. The binary is rebuilt from the same 15 sources as the GUI and the change is shared by Windows and Linux builds.


### Export visible rows headlessly (Round 242)

Table mode now has a scriptable counterpart to GUI Save: `--export-visible FILE` writes a header row (when present) followed only by the data rows currently visible after an optional filter and sort. It is read-only on the source table and does not open a window, load fonts or require a display.

```sh
# all rows, delimiter follows output extension (.csv/.tsv/.tab/.psv/.scsv); '-' is stdout
tablepretty --export-visible - report.csv
# case-insensitive substring across all columns
tablepretty --export-visible - --filter eng report.csv
# restrict the filter to a 1-based column index or a header name
tablepretty --export-visible - --filter a --filter-col Name report.csv
tablepretty --export-visible - --filter sales --filter-col 2 report.csv
# numeric-aware stable sort by header or 1-based/index syntax; asc default
tablepretty --export-visible - --sort Score report.csv
tablepretty --export-visible - --sort Score:desc report.csv
tablepretty --export-visible - --sort '#3' --sort-dir desc report.csv
# combine: filter first, then order the visible rows
tablepretty --export-visible out.tsv --filter eng --sort Score:desc report.csv
```

- `--export-visible FILE` accepts `FILE` or `--export-visible=FILE`; `-` writes to stdout using the input delimiter. Files use `tp_delim_for_path` (`.tsv/.tab` tab, `.psv` pipe, `.scsv` semicolon, otherwise the input delimiter) and `pc_write_file_atomic`.
- `--filter QUERY` is the same case-insensitive substring match as the GUI filter. `--filter-col COLUMN` scopes it to one column (1-based number, `#N`, or case-insensitive header name) and requires a non-empty query. With `--no-header`, rows are data only and no header is synthesized.
- `--sort COLUMN[:asc|desc]` or `--sort-col` sorts only the visible view with `tp_sort_order` (numeric-aware, stable, blanks last), so unlike GUI Sort it does not rewrite the source table. `--sort-dir asc|desc` sets direction; `#N`/plain `N` selects 1-based columns, names resolve against the header. Filtering runs before sorting; a zero-match filter exports just the header (if any).
- These view options are valid only with `--export-visible`; usage errors exit 2 (`--filter` without export, missing input/values, invalid direction). Runtime errors such as unknown column, invalid non-numeric index, missing input file or write failure exit 1 with a `tablepretty:` stderr message and no stdout.
- Verification: `tests/test_table_visible_export.py` runs the same **22 checks** on native Windows and Linux ELF (unfiltered identity/source unchanged, all-column and scoped case-insensitive filters by name/index, numeric asc/desc/`#3`, filter+sort, header-only zero matches, TSV file atomic output, headerless `--no-header`, and all nine error cases). Both native and Linux binaries were rebuilt; all 23 Linux apps still compile.
