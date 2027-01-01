# datepretty

**A calendar, date expression calculator and stopwatch — one small app covering the `calpretty`/`datepretty` roadmap slot.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, built on the shared `prettyui` shell and `prettycore` helpers. Civil calendar math, ISO weeks, the expression parser and the stopwatch are written from scratch; no `cal`, `date`, timezone or expression library is linked. All dates and times are **UTC**; fixed UTC offsets are supported and no DST/IANA rules are applied.

![datepretty calendar view for December 2026 with the selected day and Inspector details](docs/screenshot-calendar.png)

<p align="center"><em><code>--date 2026-12-21 --view calendar</code>: Monday-first month grid with ISO week numbers, selected-day outline, today dot, and an Inspector with UTC time, weekday, day-of-year, ISO week, quarter, epoch and relative days.</em></p>

![datepretty Date Math view evaluating 2026-01-31 + 1 month](docs/screenshot-datemath.png)

<p align="center"><em>Date Math: <code>2026-01-31 + 1 month</code> → <code>2026-02-28 00:00:00 UTC</code>, with details, results history and a syntax reference in the Inspector.</em></p>

![datepretty timer view ready at 00:00:00.0](docs/screenshot-timer.png)

<p align="center"><em>Timer: a monotonic stopwatch with Start/Pause, Lap and Reset (buttons or Space/L/R) and split/total laps.</em></p>

## Highlights

- **Calendar (`cal`/`calpretty` side).** Month grid starting Monday with ISO week numbers in a left gutter, weekday headers, previous/next month arrows, day selection, today ring/dot, hover feedback, and previous/next month spill-over days muted. Keyboard navigation: arrows by day/week, PageUp/PageDown by month, Shift+PageUp/PageDown by year, Home/Today for today, End for the last day of the selected month. Mouse: click day cells, click `<`/`>`, wheel over the calendar changes month (selection follows). The Inspector shows live UTC now + epoch, the selected date in large type, weekday, day-of-year/total, quarter, ISO week-year/week/day (`YYYY-Www-d`), leap/non-leap year, month length, 00:00 UTC epoch, and relative days from today.
- **Date expression calculator.** A single input evaluates dates, times, durations and differences:
  - atoms `now`, `today`, `YYYY-MM-DD`, optional `HH:MM[:SS]` (space or `T`), optional zone suffix `Z`, `UTC` or directly attached `+HH:MM`/`-HH:MM`;
  - add/subtract durations with `+`/`-` and units `s/sec/second(s)`, `min/minute(s)`, `h/hr/hour(s)`, `d/day(s)`, `w/wk/week(s)`, `mo/month(s)`, `y/yr/year(s)`; multiple terms like `+ 2 weeks 3 days` are allowed;
  - differences with `A to B` (returns B − A) and `A - B` (returns A − B), including after arithmetic (`2026-01-05 + 2 days to 2026-01-10`);
  - calendar months/years add on the civil calendar and clamp the day (`2026-01-31 + 1 month` → `2026-02-28`, leap `2024-01-31 + 1 month` → `2024-02-29`, `2024-02-29 + 1 year` → `2025-02-28`); sub-month units are exact seconds; terms apply left-to-right;
  - fixed-offset arithmetic keeps the display offset (`2026-01-05 10:00+02:00 + 3 hours` → `2026-01-05 13:00:00 +02:00`); differences compare instants.
  - Results appear in a result card and a selectable history (up to 20 entries, newest first); errors show both in the card and Inspector and never add history; editing/selecting clears the error. Up/Down in the focused field loads older/newer history expressions.
- **Stopwatch (timers).** Big `HH:MM:SS.t` display updated every 100 ms while running using the monotonic millisecond clock; Start/Pause (Space), Lap (L) while running and Reset (R) via keys or buttons. Laps store splits (from the previous lap) and totals, keeping the most recent 20 with original lap numbers, shown in a lap table. Copy copies the elapsed time. State is in memory only.
- **Inspector.** Calendar details, Date Math expression/result/details/syntax, or stopwatch state/keys/now. Hints adapt to the view.
- **Clipboard.** `Ctrl+C` / Copy copies the selected calendar date (`YYYY-MM-DD`), the selected Date Math result line (`date_format_instant` or signed duration), or the stopwatch elapsed time.
- **Headless CLI.** `--eval EXPR` evaluates one expression with the current clock, prints one deterministic line (`YYYY-MM-DD HH:MM:SS UTC` or `+5d 00:00:00`) and exits 0/1. `--view`, `--date`, `--expr`, `--theme`, `--width`, `--height` and `--render` configure the GUI/offscreen state.
- **Shared shell.** `pui` provides the topbar (**Today**, **Copy**), status bar, brand tile (`dt`), theme toggle (`F2`/`Ctrl+T`), consistent focus/hover styling and the card/panel look.

## Quick start

This is the `datepretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\datepretty
.\build.ps1 -Clean                       # native Windows build -> .\datepretty.exe
.\run.ps1                                # Calendar at today's UTC date
.\run.ps1 -Date 2026-01-05 -View calendar
.\run.ps1 -View timer
.\run.ps1 -Expr "2026-01-31 + 1 month"
.\datepretty.exe --date 2026-01-05 --view calendar --render cal.png
.\datepretty.exe --eval "2026-01-05 10:00+02:00 + 3 hours"
.\datepretty.exe --eval "2026-01-05 to 2026-01-10"
```

The optional Linux/WSL build:

```bash
cd prettysuite/datepretty
./build.sh
./run.sh                                  # Calendar at today's UTC date
./run.sh --date 2026-01-05 --view calendar
./run.sh --view timer
./datepretty --eval '2026-01-31 + 1 month'
./datepretty --eval '2026-01-05 to 2026-01-10'
./datepretty --expr '2026-01-31 + 1 month' --render math.png
```

Use `./datepretty` on Linux/WSL instead of `.\datepretty.exe`. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` forwards arguments (`--view calendar` splits into two arguments; use `--view=math` or `-Expr` for expressions with spaces where needed).

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `datepretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links only `libc.so.6` and `libm.so.6`; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `DATEPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`.

## Command line

```text
datepretty [options]                     GUI (default Calendar at today's UTC date)
datepretty --eval EXPR                   evaluate, print one line, exit 0/1
```

| Option | Meaning |
| :--- | :--- |
| `--eval EXPR` | Headless: evaluate EXPR with the current UTC clock, print the result line and exit 0; evaluation errors exit 1 with a message on stderr. Cannot combine with `--expr`, `--date`, `--view` or `--render` |
| `--view calendar\|math\|timer` | Initial GUI view (default `calendar`; `--expr` forces Date Math) |
| `--date YYYY-MM-DD` | Initial selected calendar date (the displayed month follows it); validated strictly, exit 2 on error |
| `--expr EXPR` | Initial Date Math expression: switches to Date Math, fills the field and evaluates it; errors show as an in-app error state (exit 0) |
| `--theme light\|dark` | GUI start theme (default `light`) |
| `--width N`, `--height N` | GUI/render size (default 1200×800, minimum 940×620) |
| `--render OUT.png` | Render the current GUI state offscreen and exit |
| `--version`, `--help` | Version / full usage, expression reference and GUI keys |

`--option=value` is accepted for value options; unexpected positional arguments exit 2, as do bad option values. `--eval` requires no file and cannot be combined with GUI-only options (`--expr`, `--date`, `--view`, `--render`); other GUI options are ignored by it. `--render` writes only the PNG; nothing else is written and no file is read. In the GUI, expression errors are shown in-app; only `--eval` exits 1.

### Expression language reference

```text
atom     := now | today | YYYY-MM-DD [HH:MM[:SS]] [zone]
zone     := Z | UTC | +HH:MM | -HH:MM          (Z/UTC may be separated by a space)
expr     := atom (('+' | '-') duration)*
          | atom ('to' | '-') atom             difference
duration := N unit [N unit ...]               e.g. + 1 month 12 days
```

- **Naive values are UTC.** A date alone is `00:00:00 UTC`. `today` is today's UTC date at midnight; `now` is the current UTC instant (seconds resolution). `A to B` returns B − A; `A - B` when B is an atom returns A − B; `A - duration` subtracts. `A + B` where B is an atom is an error.
- **Zones are fixed offsets** attached directly to a date/time (`2026-01-05 10:00+02:00`, `2026-01-05 10:00-05:00`, `2026-01-05+02:00`) or `Z`/`UTC` (attached or as the next token). A separated offset (`10:00 +02:00`) is parsed as arithmetic and fails because a number and unit are needed; write `10:00+02:00`. Offsets range −23:59..+23:59. No named time zones, DST transitions, leap seconds or local-time detection.
- **Calendar units:** months and years add on the civil calendar and clamp the day to the target month's length. Years are 12 months. `d`, `w`, `h`, `min`, `s` are exact seconds (a day is always 86400 seconds because offsets are fixed). Terms apply left to right; each step works in the current display offset, which is preserved. Date arithmetic is limited to years 1..9999; out-of-range results are errors.
- **Differences** are signed seconds, displayed as `[+-]<days>d HH:MM:SS`; `--eval` prints this form and Copy copies it. The UI additionally shows magnitudes in days/hours/minutes/seconds, weeks+days and signed seconds. Difference has no calendar-month form.
- **Errors** are descriptive (`invalid date`, `unknown unit 'banana'`, `expected a unit ...`, `result is outside years 1..9999`, `empty expression`, trailing text, bad times/offsets, etc.).
- See [`examples/expressions.txt`](examples/expressions.txt) for a ready-to-try list.

## Using the GUI

### Layout

- **Topbar:** **Today** (`Ctrl+G`, switches to Calendar and selects today's UTC date), **Copy** (`Ctrl+C`), and the theme toggle (`F2`/`Ctrl+T`). The title shows the active view; the chip is `UTC`.
- **Toolbar:** **Calendar** / **Date Math** / **Timer** chips (also keys `1` / `2` / `3`); hint line describes the active view's keys. In Calendar/Timer views no expression row is shown; in Date Math the expression row sits between the toolbar and the panels.
- **Calendar main panel:** month title with `<` / `>` buttons, weekday headers (Mon..Sun), ISO week numbers in the gutter, 6×7 day cells. Selected cell: accent soft fill + accent outline; today: accent outline + small dot below the day number; out-of-month days are muted; hovered cell gets a subtle fill. The selected date always belongs to the displayed month, so navigation keeps both in sync.
- **Date Math main panel:** expression row (input field, **Clear**, **Evaluate**), result card, then **HISTORY** with count (`n of 20`), rows (`expression` left, result summary right), selection/hover/zebra styling and a scrollbar thumb when history overflows. Clearing empties the field and focuses it; Evaluate runs the current field.
- **Timer main panel:** status word (READY/RUNNING/PAUSED), large elapsed time, **Start/Pause**, **Lap**, **Reset** buttons, and a LAP/SPLIT/TOTAL table showing the most recent laps that fit (up to 20 kept; oldest dropped when full; lap numbers are preserved).
- **Inspector:** view-specific summaries and hints (see Highlights). Text wraps within the side panel.
- **Empty/error states:** Date Math with no history shows "No expression yet" with examples; an invalid expression shows "Expression error" in the card and ERROR/INPUT in the Inspector while keeping the history visible and selectable.

### Mouse and keyboard

| Input | Action |
| :--- | :--- |
| `1` / `2` / `3` or toolbar chip | Switch Calendar / Date Math / Timer (`2` focuses the expression field) |
| Calendar `Left`/`Right` | Previous/next day |
| Calendar `Up`/`Down` | Previous/next week |
| Calendar `PageUp`/`PageDown` | Previous/next month |
| Calendar `Shift+PageUp`/`Shift+PageDown` | Previous/next year |
| Calendar `Home` or **Today** (`Ctrl+G`) | Today (UTC), switching to Calendar |
| Calendar `End` | Last day of the selected month |
| Calendar click cell / `<` `>` / wheel over panel | Select date / change month / change month (selection follows) |
| Date Math click field | Focus the expression field, cursor at end |
| Date Math typing, Left/Right, Home/End, Backspace/Delete | Edit the expression (UTF-8, up to 255 bytes) |
| Date Math `Enter` (field) or **Evaluate** | Evaluate; on success append to history, select newest, leave field focus; on error show error |
| Date Math `Esc` (field) / `Esc` (not field) | Leave field / clear field and error |
| Date Math `Up`/`Down` in field | Load older/newer history expression into the field |
| Date Math **Clear** | Empty the field, clear error and focus it |
| Date Math history: click or `Up`/`Down`/`PageUp`/`PageDown`/`Home`/`End` | Select history row (clears an active error display) |
| Date Math `Enter` (not field) on a history row | Load its expression into the field and focus it |
| Date Math wheel over panel | Scroll history; selection moves to stay visible when scrolling past it |
| Timer `Space` or Start/Pause | Start/pause the stopwatch |
| Timer `L` or Lap | Record a lap while running (ignored when not running) |
| Timer `R` or Reset | Clear elapsed time and laps |
| `Ctrl+C` or **Copy** | Copy selected date / selected math result / elapsed timer |
| `Ctrl+Q` or window close | Quit (nothing is written except `--render`) |
| `F2` / `Ctrl+T` / theme button | Toggle light/dark theme |

### Behavior notes and limits

- **UTC only with fixed offsets.** The calendar and `today` use the system UTC clock; there is no local timezone conversion, DST handling, IANA/tzdata loading, leap-second table or historical calendar switch (proleptic Gregorian). The Timer measures monotonic elapsed time, independent of the UTC clock.
- **Date range:** years 1..9999 for parsed and computed dates; valid proleptic Gregorian dates only. Offsets ±23:59.
- **Expression grammar** is intentionally small: no named zones, no `years ago`/verbal forms, no time-only atoms, no variables/functions, no fractional seconds, no month-fraction arithmetic, no calendar-aware duration comparison beyond seconds. Difference after `to` must be the end of the expression; chains of `+`/`-` durations and one atom subtraction/to are supported as described.
- **History** is capped at 20 expressions in memory; the app never persists settings, history, timers or files. Date Math input up to 255 bytes; case-insensitive keywords and units.
- **Calendar** is a pure month grid: no events, notes, holidays, week-start setting (always Monday, ISO 8601) or multi-month year view. The wheel changes month rather than scrolling (the grid always fits).
- **Timer** laps: 20 stored; lap count continues for numbering even after old rows drop, until Reset. No countdown/alarm, no sound, no persistence.
- **No files and no config**; the only file write is `--render`'s PNG.

## Building, layout and tests

```text
datepretty/
├── src/
│   ├── date.h/.c    civil date/time math (leap years, days-in-month, days
│   │                from civil / civil from days, weekdays Monday-based,
│   │                day-of-year, ISO week/year, quarters), strict date/time
│   │                parsing and formatting, fixed-offset instant conversion,
│   │                signed duration formatting, and the date-expression
│   │                parser/evaluator with range/overflow checks
│   ├── app.h/.c     state, layout, calendar navigation, Date Math input and
│   │                20-entry history, expression evaluation, stopwatch/laps,
│   │                clipboard, click/wheel/key handling, tick, headless
│   │                --eval and GUI CLI
│   └── draw.c       toolbar/chips, calendar grid and Inspector, expression
│                    row/result card/history, stopwatch display/buttons/laps,
│                    Date Math and Timer Inspectors, empty/error states
├── examples/expressions.txt
├── docs/screenshot-calendar.png, screenshot-datemath.png, screenshot-timer.png
├── build.ps1, build.sh
├── run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

```powershell
cd datepretty
.\build.ps1 -Clean                        # native -> datepretty.exe (about 1.10 MB)
.\build.ps1 -Target linux -Clean          # Linux ELF -> datepretty (about 431 KB)
.\build.ps1 -Console                      # native console subsystem for debugging
```

`build.sh` builds Linux by default and accepts `windows` / `--console`; if a native `andoc` is not on `PATH` it invokes `build.ps1` through PowerShell interop. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` runs it directly. Native/Linux builds link date, app, draw, pc and the five shared prettyui units (9 sources).

### Verification performed

The test sources live outside the repo (in the suite's `paint-test/` scratch directory); results:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Engine C test (gcc, `-Wall -Wextra`) | 126 | Pass |
| Engine under ASan/UBSan + LeakSanitizer | 126 | Pass, no findings/leaks |
| Native Windows engine harness (AndoC, same suite) | 126 | Pass |
| Synthetic X11 GUI flow (calendar day/week/month/year navigation, arrows/cell clicks, wheel, End/Today/Ctrl+G; Date Math month clamp, offset addition, `to` and `-` differences, invalid-date error, history click/Down/Home, Enter-load/re-evaluate, Clear, Copy; timer Space start/pause/resume/reset, L laps, mouse Start/Lap/Pause/Reset, paused stability, Ctrl+Q) | 36 | Pass on dev gcc, built Linux ELF and ASan/UBSan |
| Native CLI/render/window suite (version/help; `--eval` month/leap clamps, offsets, T/Z, chained units, differences, today/now, invalid/unknown-unit/empty/overflow errors; conflict/usage errors; renders calendar, Date Math result/error/empty, timer, dark, minimum-size calendar; window launch) | 37 | Pass |

The engine suite covers leap years, month lengths, date validity, days-from-civil/civil-from-days roundtrips including negative days, weekday names, day-of-year, ISO week/year around year boundaries, quarters, strict date/time parsing and formatting, offset formatting, instant conversions in both directions with positive/negative offsets, duration formatting, and 60+ expression cases (all atoms/zones, calendar clamping, aliases, chained units, offset preservation, `to`/`-` differences across offsets/durations, every error class, overflow and out-of-range). GUI copy checks read real X11 clipboard contents; renders are pixel-readable and in `docs/`.

### License

Original datepretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); see [`NOTICE`](NOTICE) for stb attribution and the AndoC build credit.
