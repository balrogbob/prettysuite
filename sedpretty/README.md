# sedpretty

**A dry-run-first find/replace and bulk-rename tool for file sets.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, built on the shared `prettyui` shell and `prettycore` helpers. The byte-oriented regex engine, literal/regex replacement, line-ending conversion, rename target computation, preview/apply/undo logic and UI are written from scratch; no sed, GNU regex, PCRE or file-rewriting library is linked.

![sedpretty previewing a case-insensitive replace across sample files](docs/screenshot-replace.png)

<p align="center"><em><code>--find error --replace ERROR --ignore-case examples/sample</code>: every file is scanned into a dry-run preview; the list shows status and line/hit counts, and the Preview panel shows changed lines before (red) and after (green). Nothing is written until Apply is confirmed.</em></p>

![sedpretty previewing a bulk rename in the dark theme](docs/screenshot-rename.png)

<p align="center"><em><code>--mode rename --find "\\.txt$" --replace .md examples/sample</code>: basenames are transformed only; Rename and Unchanged rows show the proposed target name and the Preview panel shows the full old and new paths.</em></p>

## Highlights

- **Two modes.** **Replace** edits file contents line by line. **Rename** transforms each file's basename (its directory is kept) using the same pattern/replacement logic. Switch with the toolbar chips or `--mode`.
- **Regex or literal.** The default regex engine is written from scratch and supports literals, `.`, `^`/`$` per line, character classes `[abc]` / `[^a-z]` with ranges, escapes `\d \D \w \W \s \S \n \r \t \\`, greedy quantifiers `* + ?`, alternation `|`, capturing groups `(...)` and non-capturing `(?:...)`. Literal mode matches exact bytes. `Ignore case` uses ASCII case folding (both regex and literal modes). `All`/`First` toggles replacing every match on a line/name or only the first. Matching is byte-oriented and line-by-line (`^`/`$` are line anchors; `.` does not cross newlines).
- **Replacement syntax.** Literal text plus capture references `$1`..`$9` or `\1`..`\9`, whole match `$&` / `\0`, and escapes `\\`, `\$`, `\&`; `$$`, `\n` etc. are not special beyond those (a backslash before another char emits that char). In literal mode the replacement is taken literally. Newline insertion is not supported.
- **Line endings.** `EOL: Keep/LF/CRLF` (`--eol keep|lf|crlf`) normalizes line endings in content mode when Apply runs. `Keep` preserves each line's original ending (CRLF or LF); conversion applies to lines that had an ending; a final line without a newline stays without one. EOL-only changes appear as `EOL only` / "Line endings will change" even with no text match.
- **Immediate dry-run previews.** Every change to files, Find, Replace, mode, options or EOL rescans the file set synchronously. The list shows `Unchanged`, `Will change`, `Rename`, `Conflict` or `Error`, plus per-file line/hit counts (content) or target basename (rename). The Preview panel shows the selected file's full path, status, error/conflict text, changed line pairs with line numbers (before in red, after in green; very long lines are clipped to 512 bytes for preview only), or full old/new rename paths. Nothing touches disk until Apply.
- **Safe apply.** Apply (`Ctrl+Enter` or the topbar button) opens a red confirmation dialog with the count of files to change/rename. Content mode writes each changed file **atomically** (`pc_write_file_atomic`), preserving bytes outside matches. Rename mode re-checks that each target still does not exist; conflicts and errors are skipped/reported, valid targets are renamed, and duplicates/existing targets/other-selected-file targets are marked `Conflict` in preview. Empty names, `.`/`..`, path separators and control characters are rejected.
- **One-step undo.** `Ctrl+Z`/Undo reverts the last applied operation: content mode rewrites the saved original bytes atomically; rename mode renames files back and updates the list paths. The original content is kept in memory for one undo step; batches whose original bytes would exceed 64 MiB are refused before writing. Undo is cleared on the next Apply.
- **File sets and input.** Topbar Open adds files (multi-select picker); toolbar Add folder recursively adds regular files in sorted order (symlinks skipped, hidden files included, depth cap 16); toolbar Clear empties the list (options and undo are kept). CLI accepts files and folders; relative paths and `~` resolve from the process working directory/home. Up to 256 files, each up to 16 MiB, are supported.
- **Shared shell.** `pui` supplies the topbar (**Open**, **Undo**, **Apply**), status bar, brand tile (`sd`), pickers, confirms/errors, themes (`F2` / `Ctrl+T`) and consistent focus/hover styling.

## Quick start

This is the `sedpretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\sedpretty
.\build.ps1 -Clean                       # native Windows build -> .\sedpretty.exe
.\run.ps1                                # preview examples\sample: error -> ERROR (ignore case)
.\run.ps1 -Paths examples\sample -Find error -Replace ERROR -IgnoreCase
.\run.ps1 -Mode rename -Find "\.txt$" -Replace ".md" -Paths examples\sample
.\run.ps1 -Find error -Replace ERROR -IgnoreCase -Paths examples\sample -Render preview.png
```

The optional Linux/WSL build:

```bash
cd prettysuite/sedpretty
./build.sh
./run.sh                                 # preview error -> ERROR (ignore case) on examples/sample
./run.sh --find error --replace ERROR --ignore-case examples/sample
./run.sh --mode rename --find '\.txt$' --replace .md examples/sample
./sedpretty --find error --replace ERROR --ignore-case examples/sample --render preview.png
```

Use `./sedpretty` on Linux/WSL instead of `.\sedpretty.exe`. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` forwards arguments directly and defaults to the sample preview. With `-Paths` omitted, `run.ps1` previews `examples\sample` with Find=`error`, Replace=`ERROR`, IgnoreCase on; pass `-Paths` to work on other inputs.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `sedpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links only `libc.so.6` and `libm.so.6`; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `SEDPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`.

## Command line

```text
sedpretty [options] [file|folder ...]
```

| Option | Meaning |
| :--- | :--- |
| `--mode replace\|rename` | Replace file contents (default) or rename basenames |
| `--find PATTERN` | Find pattern (max 511 bytes) |
| `--replace TEXT` | Replacement text (max 511 bytes) |
| `--literal` / `--regex` | Literal substring matching / regex matching (default regex) |
| `--ignore-case` / `--case-sensitive` | ASCII case handling for matching (default case-sensitive) |
| `--first` / `--all` | Replace first match per line/name or all matches (default all) |
| `--eol keep\|lf\|crlf` | Line-ending handling in replace mode (default keep) |
| `--theme light\|dark` | Start theme (default `light`) |
| `--width N`, `--height N` | Window/render size (default 1280×840, minimum 940×620) |
| `--render OUT.png` | Render the current preview state offscreen to PNG and exit |
| `--version`, `--help` | Version / full usage, regex notes, apply/undo rules and GUI keys |

`--option=value` is accepted for value options; `--` ends option parsing. Unknown options and invalid values exit 2. Unreadable/missing input paths and folder scan failures exit 1. No positional files opens the empty state. There is no headless apply mode: applying changes always goes through the interactive preview and confirmation; `--render` only reads files and writes a PNG. Files are only added by CLI/pickers; folders recurse in sorted order, symlinks skipped, up to 256 files.

### Regex and replacement details

- **Supported:** literals, `.` (any byte except newline; lines never contain newlines), `^`/`$` line anchors, `[...]`/`[^...]` classes with ranges and escapes, `\d \D \w \W \s \S \n \r \t \\`, `* + ?` greedy quantifiers, `|`, capturing `(...)` up to 16 groups, non-capturing `(?:...)`. Escaped other characters are literal.
- **Not supported:** `{m,n}` braces (treated as literal characters), lazy quantifiers, lookaround, backreferences inside the pattern, named groups, POSIX Unicode classes, Unicode case folding. The engine is byte-oriented; UTF-8 passes through but `.`/classes operate on bytes and case folding is ASCII.
- **Step limit:** a 1,000,000-step budget per operation; extremely complex patterns report an error (`regex is too complex...`) instead of hanging. Empty matches are replaced once and then advance a byte (standard global-replace behavior).
- **Replacement:** `$1`..`$9`/`\1`..`\9` insert captures (empty for an unmatched/unknown group), `$&`/`\0` insert the whole match, `\\`, `\$`, `\&` are escapes; `$$` gives `$`. Other characters are literal. No newline insertion.
- **Rename validation:** the transformed basename must be non-empty, not `.`/`..`, contain no `/`/`\` or control characters; target collisions with existing paths, duplicate targets, or another selected file's path are `Conflict`. Rename chains/swaps are intentionally not resolved (treated as conflicts).

### Limits and safety

- 256 files, 16 MiB per file; file reads larger than the cap are `Error` and skipped for Apply; folder recursion depth cap 16; previews are computed synchronously on every edit (large sets may pause briefly).
- Apply is confirmed first. Content writes are atomic per file; if a mid-batch write fails, earlier applied files remain and are still undoable via the saved backups; an error dialog reports the failure.
- Undo stores original file bytes in memory; the whole batch is refused if original bytes would exceed 64 MiB. Rename undo restores names and updates list paths. Only one operation is undoable.
- Apply in replace mode writes the entire transformed output, including EOL normalization, so open-in-vim style binary quirks are not interpreted; files are treated as text/byte streams.
- Clear only empties the list; it never deletes files and keeps Undo. Closing the window never writes files.

## Using the GUI

### Layout

- **Topbar:** Open (`Ctrl+O`, add files), Undo (`Ctrl+Z`), **Apply** (`Ctrl+Enter`). `F2` / `Ctrl+T` / titlebar theme button toggles light/dark.
- **Toolbar:** Add folder (recursive dir picker), Clear, **Replace**/**Rename** mode chips, **Regex** toggle (accent = regex, plain = literal), **Ignore case** toggle, **All**/**First** chip (All highlighted when replacing all; shows First otherwise), **EOL: Keep/LF/CRLF** chip (accent when not Keep), and a hint line.
- **Find/Replace row:** two monospace fields with placeholders; the focused field has an accent border and caret. `/` or `Ctrl+F` focuses Find; `Ctrl+H` focuses Replace; Tab switches fields while focused. Long text scrolls to keep the caret visible.
- **File list:** columns STATUS, DETAIL, FILE (FILE (old path) in rename mode). Status pills use accent for Will change/Rename, amber for Conflict, red for Error and muted for Unchanged. DETAIL shows counts (content), target basename for rename, or the error/conflict reason. FILE shows the full path tail-clipped. Rows are virtualized; wheel/scrollbar/keys scroll; the selected row uses the accent background.
- **Preview panel:** pattern error (if any); selected status, full path wrapped; content mode shows changed line pairs `- Ln`/`+ Ln` with `… N more changed lines` when clipped; rename mode shows BEFORE and AFTER paths (or conflict reason); footer shows current mode/options (`Rename basenames · Regex · Case-sensitive · All · EOL Keep`), undo availability and a dry-run reminder.
- **Empty states:** no files; pattern empty ("Enter a Find pattern to preview changes"); unchanged file; error file; pattern error.

### Mouse and keyboard

| Input | Action |
| :--- | :--- |
| `Ctrl+O` or Open | Add files (multi-select picker) |
| Add folder button | Recursively add regular files from a folder |
| Clear button | Empty the file list (options/undo kept) |
| Click a row / `Up/Down` / `PageUp/PageDown` / `Home/End` | Select file and update Preview |
| Wheel over list / drag scrollbar | Scroll files |
| Click Find / Replace field, `/`, `Ctrl+F`, `Ctrl+H` | Focus field (caret at end) |
| `Tab` while a field is focused | Switch Find ↔ Replace |
| `Left/Right/Home/End`, Backspace/Delete, printable chars | Edit focused field (limits 511/511 bytes; live preview) |
| `Esc` | Leave the focused field (does not clear text) |
| Replace / Rename chip | Switch mode |
| Regex / Ignore case chips | Toggle regex vs literal; toggle ASCII case folding |
| All / First chip | Toggle all matches vs first per line/name |
| EOL chip | Cycle Keep → LF → CRLF |
| `Ctrl+Enter` or Apply | Confirm and apply pending changes/renames |
| `Return` in confirmation | Confirm; `Esc` cancels |
| `Ctrl+Z` or Undo | Undo the last applied operation |
| `Ctrl+Q` or window close | Quit (no writes; no dirty guard) |
| `F2` / `Ctrl+T` / theme button | Toggle light/dark theme |

## Building, layout and tests

```text
sedpretty/
├── src/
│   ├── sed.h/.c     byte-oriented regex parser + bytecode/backtracking VM,
│   │                literal/regex line replacement, EOL conversion, rename
│   │                target computation and validation
│   ├── app.h/.c     state, file set + recursive folder add, dry-run preview
│   │                refresh, selected-line diff preview, apply/undo, pickers,
│   │                options, callbacks and CLI/main
│   └── draw.c       toolbar/chips, Find/Replace fields, status-pill file list,
│                    Preview panel with before/after lines and footer summary
├── examples/sample/ todo.txt, draft.txt, report.md
├── docs/screenshot-replace.png, screenshot-rename.png
├── build.ps1, build.sh
├── run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

```powershell
cd sedpretty
.\build.ps1 -Clean                        # native -> sedpretty.exe (about 1.10 MB)
.\build.ps1 -Target linux -Clean          # Linux ELF -> sedpretty (about 431 KB)
.\build.ps1 -Console                      # native console subsystem for debugging
```

`build.sh` builds Linux by default and accepts `windows` / `--console`; if a native `andoc` is not on `PATH` it invokes `build.ps1` through PowerShell interop. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` runs it directly. Native/Linux builds link sed, app, draw, pc and the five shared prettyui units (9 sources).

### Verification performed

The test sources live outside the repo (in the suite's `paint-test/` scratch directory); results:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Engine C test (gcc, `-Wall -Wextra`) | 80 | Pass |
| Engine under ASan/UBSan + LeakSanitizer | 80 | Pass, no findings/leaks |
| Native Windows engine harness (AndoC/BP, same suite) | 80 | Pass |
| Synthetic X11 GUI flow (field focus/Tab typing, dry-run preview does not write, apply confirm, case-sensitive vs ignore-case results, undo twice, picker cancels, Clear; rename mode target/conflict/rename/undo with preseeded conflict; Ctrl+Q) | 19 | Pass |
| GUI flow against the built Linux ELF | 19 | Pass |
| GUI flow under ASan/UBSan | 19 | Pass, no sanitizer findings |
| Native CLI + render/window suite (version/help, replace/rename/literal/first/eol/minimum/no-files/invalid-pattern/space-pattern renders, missing input exit, option errors, window launch) | 22 | Pass |

The engine suite covers: defaults/EOL names and parsing, validation errors (empty pattern, invalid groups/classes/repeats/syntax, file cap), literal replacement with case/all/first and CRLF/LF/CRLF conversion plus EOL-only changes, final lines without newline, regex operators/classes/escapes/anchors/alternation/quantifiers, capture references `$n`/`\n`, `$&`, `\0` and replacement escapes, zero-length/duplicate match handling, non-capturing groups, ignore case, rename targets (literal/regex/captures/case, relative/root/backslash paths, unchanged), invalid rename results (empty, `.`/`..`, separators, control chars, invalid regex, bad path/output buffer), and error paths. The GUI flow runs on a copied fixture and verifies real disk contents after apply and undo in both replace and rename modes. Native render screenshots are pixel-readable in `docs/`.

### License

Original sedpretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); see [`NOTICE`](NOTICE) for stb attribution and the AndoC build credit.
