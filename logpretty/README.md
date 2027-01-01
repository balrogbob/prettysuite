# logpretty

**A small log viewer that tails, follows and filters live log files.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, built on the shared `prettyui` shell and `prettycore` helpers. The log store, tail/follow polling, rotation reload, severity/timestamp heuristics and viewer UI are written from scratch.

![logpretty showing a sample log with severity colors and an Inspector](docs/screenshot-log.png)

<p align="center"><em><code>--all examples/sample.log</code>: severity-colored lines with muted timestamps, line numbers, colored severity bars, level chips, the Follow badge and an Inspector showing the selected ERROR line, loaded counts and file state.</em></p>

![logpretty with a level and text filter in the dark theme](docs/screenshot-filter.png)

<p align="center"><em>Dark theme with <code>--all --level info --filter worker</code>: only matching INFO/WARN/ERROR lines are listed, the Debug chip is off, and the Inspector shows the timestamp and full wrapped line.</em></p>

## Highlights

- **Tail and follow live files.** Opening a log loads either its last 500 lines (or `--tail N`; reads the last 4 MiB window for large files) or the whole regular file with `--all` (32 MiB cap). While following, the file is polled every 100 ms; newly appended **complete** lines are appended, and a trailing partial line appears once its newline arrives. If the file shrinks, it is reloaded as rotated. Missing/unreadable files leave the loaded lines in place, show a red `READ ERROR` badge and retry; recovery clears the badge.
- **Pause/resume.** `Ctrl+P` or the topbar **Pause**/**Resume** button stops polling; Resume catches up on everything appended meanwhile and jumps to the newest line. Pausing does not discard the buffer.
- **Severity colors and level filters.** Each loaded line is classified heuristically: ERROR (`fatal`, `panic`, `error`, `exception`, `critical`, `fail`), WARN (`warn`), DEBUG (`debug`, `trace`, `verbose`), otherwise INFO (including plain lines). Rows use red/amber/neutral/muted text with a matching severity bar. Toolbar chips **Err / Warn / Info / Debug** toggle each class independently; **All** resets all four; `--level error|warn|info|debug|all` sets the initial minimum (warn = ERROR+WARN, info = up through INFO, debug/all = everything).
- **Live case-insensitive text filter.** `/`, `Ctrl+F` or clicking the field focuses it; typing filters all loaded lines live. `Left/Right/Home/End`, Backspace and Delete edit the cursor; `Esc` clears the filter and leaves the field; the **Clear** button clears it. The active query and level set are shown in the Inspector.
- **Timestamps separated from messages.** Leading ISO date/time (`YYYY-MM-DD HH:MM:SS`, optional `T`/fraction/zone), bracketed timestamps (`[2026-...]`, `[10:00:00]`), bare `HH:MM:SS[.ms]` and syslog (`Jan  2 15:04:05`) are detected heuristically and drawn muted before the severity-colored message; the selected line's timestamp appears in the Inspector. Timestamp parsing is shape-based, not a full date validator.
- **Selection, scrolling and copy.** Virtualized rows with line numbers, mouse hover/click, `Up/Down`, `PageUp/PageDown`, `Home/End`; wheel or scrollbar drag scrolls the view. Auto-scroll ("sticky tail") keeps the newest line selected while following; scrolling up stops sticky tail and keeps the selection inside the visible window; **Bottom**, `End`, wheel to the bottom or Resume jumps back. `Ctrl+C` copies the selected raw line to the clipboard.
- **Inspector.** Shows the selected line's class, line number, byte length, detected timestamp, full wrapped raw text (up to 10 lines with an ellipsis note; copy gets the whole stored line), summary counts for all loaded lines (err/warn/info/debug), loaded/shown counts, active levels and filter, full file path, bytes read, tail mode and follow/pause/read-error state.
- **Shared shell.** `pui` supplies the topbar (**Open**, **Reload**, **Pause/Resume**), status bar, brand tile (`lg`), file picker, confirms, themes (`F2` / `Ctrl+T`) and consistent focus/hover styling.

## Quick start

This is the `logpretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\logpretty
.\build.ps1 -Clean                       # native Windows build -> .\logpretty.exe
.\run.ps1                                # open examples\sample.log (all lines)
.\run.ps1 -File C:\logs\app.log          # tail last 500 lines and follow
.\run.ps1 -File C:\logs\app.log -Level warn -Pause
.\run.ps1 -Filter worker -All -Render view.png
```

The optional Linux/WSL build:

```bash
cd prettysuite/logpretty
./build.sh
./run.sh                                 # all of examples/sample.log
./run.sh --level warn --filter worker /var/log/app.log
./run.sh --tail 200 --pause /var/log/app.log
./logpretty --all --theme dark --filter error --render view.png examples/sample.log
```

Use `./logpretty` on Linux/WSL instead of `.\logpretty.exe`. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` forwards arguments directly and defaults to `--all examples/sample.log`.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `logpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links only `libc.so.6` and `libm.so.6`; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `LOGPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`.

## Command line

```text
logpretty [options] [logfile]
```

| Option | Meaning |
| :--- | :--- |
| `--tail N` | Load the last N lines initially (1..50000, default 500); when `--all` is not used, only the last 4 MiB of the file is read |
| `--all` | Load the whole regular file (limit 32 MiB) instead of the tail window |
| `--level NAME` | Initial minimum severity filter: `error`, `warn`, `info`, `debug` or `all` (default `all`/`debug`) |
| `--filter TEXT` | Initial case-insensitive substring filter (also `/` or `Ctrl+F`); up to 255 bytes |
| `--pause` | Start paused (do not poll for appended lines until `Ctrl+P`/Resume) |
| `--theme light\|dark` | Start theme (default `light`) |
| `--width N`, `--height N` | Window/render size (default 1280×840, minimum 940×620) |
| `--render OUT.png` | Render the current state offscreen to PNG and exit |
| `--version`, `--help` | Version / full usage, classification/limit notes and GUI key reference |

`--option=value` is accepted for value options. Only one positional log file is allowed; extra paths, unknown options and invalid values exit 2 with a message on stderr. Missing/unreadable inputs (or a directory) exit 1. `~` expands to the home folder; relative paths resolve from the process working directory. With no file the GUI opens in the empty state; there is no headless stdout-print mode.

### Behavior and limits

- **Classification is heuristic.** `ERROR`, `WARN`, `DEBUG` are matched case-insensitively anywhere in a line (e.g. `"error budget"` also becomes ERROR). Every line belongs to exactly one class; plain lines are INFO. The Inspector summary counts all loaded lines, not just the visible subset.
- **Storage caps.** Up to 50,000 lines and 16 MiB are kept; adding beyond a cap drops the oldest quarter in batch. Each stored line is capped at 4,096 bytes; source lines longer than 4,093 bytes are truncated to 4,093 bytes plus `...`. Trailing CR is stripped; text after an embedded NUL is not meaningful. Empty lines and blank lines are preserved.
- **Tail load.** In tail mode only the last 4 MiB window is read and then trimmed to the last N lines, so the earliest part of a very large file is not available without `--all`; `--all` refuses files over 32 MiB.
- **Follow semantics.** Only newline-terminated additions become new rows during live following; a partial trailing line stays pending in the store until its newline arrives. At initial load, a final non-newline-terminated line is shown. If the file shrinks it is reloaded as rotated (preserving `--all`/`--tail`); rotation to an equal/larger file is not detected by inode. Follow errors are retried every 100 ms.
- **Window.** Sticky tail selects the newest visible line; manual scrolling (wheel, scrollbar) or `Up/Down/Home/PageUp` stops sticky tail, and selection is kept within the visible rows. Clicking a row stops sticky tail. `End`, **Bottom**, wheel to the bottom, or Resume retargets the newest matching line.
- **Scope.** Single pane only; two-pane split view, regex search, timestamp/time-range filtering, highlight marks, rename/truncation actions, persistence/config and a built-in file writer are not implemented. The file is only read; copying a selected line to the clipboard is the only external side effect. Filters and level toggles persist while switching files; **Clear**/`All`/`Esc` reset them.

## Using the GUI

### Layout

- **Topbar:** Open (log file picker, `Ctrl+O`), Reload (`Ctrl+R`), **Pause**/**Resume** (`Ctrl+P`). `F2` / `Ctrl+T` / the titlebar theme button toggles light/dark.
- **Toolbar:** level chips **All**, **Err**, **Warn**, **Info**, **Debug** toggle the severity classes; **Bottom** jumps to the tail and resumes sticky follow. The hint lists wheel/copy/pause shortcuts.
- **Filter row:** focused field with placeholder, a live cursor and a **Clear** button; typed text filters across the whole loaded window as you type.
- **Log panel:** header shows the full path (tail-clipped) and a follow badge (`FOLLOWING`, `PAUSED`, `READ ERROR`); rows show line number (within the loaded window), severity bar, muted timestamp prefix and the message in the class color. The selected row has an accent background; long lines are end-clipped in rows and fully wrapped in the Inspector.
- **Inspector:** selected class/line/bytes, timestamp, full line, loaded/visible counts, per-class counts, active levels, filter, file path/bytes/tail mode/follow state and hints.
- **Empty states:** no file; empty log (waiting vs paused vs read error); no lines match the current filters.

### Mouse and keyboard

| Input | Action |
| :--- | :--- |
| `Ctrl+O` or Open | Pick a log file (loads with current `--tail`/`--all` and filter settings) |
| `Ctrl+R` or Reload | Reload the current file (keeps pause state and filters) |
| `Ctrl+P` or Pause/Resume | Pause or resume 100 ms tail polling |
| `Ctrl+C` | Copy the selected raw line to the clipboard |
| `/` or `Ctrl+F` or click field | Focus the filter field; type to filter live |
| `Esc` (field focused) | Clear the filter and leave the field |
| `Esc` (field not focused) | Clear a non-empty filter |
| `Left/Right/Home/End`, Backspace/Delete (field) | Edit the filter query |
| `Return` (field) | Leave the field without clearing the filter |
| Click level chip / All | Toggle ERROR, WARN, INFO, DEBUG visibility / turn all on |
| Click Bottom / `End` | Select newest matching line and resume sticky tail |
| `Up/Down`, `PageUp/PageDown`, `Home` | Select rows (stops sticky tail) |
| Wheel over the log / drag scrollbar | Scroll rows; wheel to the bottom resumes sticky tail |
| Click a row | Select it and stop sticky tail |
| `Ctrl+Q` or window close | Quit (no document is modified; no guard required) |
| `F2` / `Ctrl+T` / theme button | Toggle light/dark theme |

## Building, layout and tests

```text
logpretty/
├── src/
│   ├── log.h/.c     log store (tail window/all load, line caps/truncation,
│   │                incremental append, follow/rotation/error), severity and
│   │                timestamp heuristics, filter/mask matching
│   ├── app.h/.c     state, layout, 100 ms follow polling, pause/resume,
│   │                filter editing, selection/scroll, clipboard, CLI/main
│   └── draw.c       chips, filter field, follow badge, log rows, scrollbar,
│                    Inspector and empty states
├── examples/sample.log
├── docs/screenshot-log.png, screenshot-filter.png
├── build.ps1, build.sh
├── run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

```powershell
cd logpretty
.\build.ps1 -Clean                        # native -> logpretty.exe (about 1.06 MB)
.\build.ps1 -Target linux -Clean          # Linux ELF -> logpretty (about 394 KB)
.\build.ps1 -Console                      # native console subsystem for debugging
```

`build.sh` builds Linux by default and accepts `windows` / `--console`; if a native `andoc` is not on `PATH` it invokes `build.ps1` through PowerShell interop. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` runs it directly. Native/Linux builds link log, app, draw, pc and the five shared prettyui units (9 sources).

### Verification performed

The test sources live outside the repo (in the suite's `paint-test/` scratch directory); results:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Engine C test (gcc, `-Wall -Wextra`) | 45 | Pass |
| Engine under ASan/UBSan + LeakSanitizer | 45 | Pass, no findings/leaks |
| Native Windows engine harness (AndoC/BP, `F:` paths) | 28 | Pass |
| Synthetic X11 GUI flow (selection, query, level chips + query layering, Clear button, pause/resume follow appends, reload, rotation reload, row clicks, Bottom, picker cancel, quit) | 25 | Pass |
| GUI flow against the built Linux ELF | 25 | Pass |
| GUI flow under ASan/UBSan | 25 | Pass, no sanitizer findings |
| Native CLI + render/window suite (version/help, light/dark/tail/empty/minimum/filter renders, missing/directory errors, option validation, window launch) | 22 | Pass |

The engine suite covers algorithm/class helpers, timestamp detection (ISO, fractions/zones, bracket, time-only, syslog, none), mask/query matching, tail all/last N/CRLF/caps, empty files, final line without newline, long-line truncation, line-count cap and oldest drop, incremental follow (complete, partial, CRLF completion, multiple lines), rotation reload, missing-file error, and 50,000-line tail behavior. Headless CLI tests cover all render states and option errors; the synthetic GUI flow verifies filtering, following and copying through the real X11 clipboard and file appends.

### License

Original logpretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); see [`NOTICE`](NOTICE) for stb attribution and the AndoC build credit.
