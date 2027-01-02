# prettysuite shared tests

Python here is used only for fixtures, process supervision and synthetic-input
drivers. No shipped application embeds Python and none of these helpers are
copied into release binaries.

## Run

From the repository root, with Python 3 (standard library only):

```sh
python tests/run_all.py              # every tests/test_*.py module
python tests/run_all.py --list       # names only
python tests/run_all.py test_cli_xlsx test_editpretty_compiler
./scripts/test-all.sh                # Linux / WSL wrapper
.\scripts\test-all.ps1               # Windows PowerShell wrapper
```

Each module prints `OK name: N checks`, or `SKIP ...` when the binary/OS needed
is absent. The runner exits non-zero on any failure and is suitable for a
release preflight. `PRETTY_TEST_PYTHON` overrides the interpreter used by the
`scripts/test-all.*` wrappers.

## Layout

- `lib/prettytest.py` — repository/binary discovery, temp workspaces, captured
  subprocess results, PNG signature/IHDR validation, synthetic environment and
  a small `Checks` assertion/report helper.
- `lib/x11_driver.py` — reusable raw-X11 driver using `ctypes` and the system
  `libX11.so.6` only (not Python-Xlib/PIL). It discovers a window by title,
  sends synthetic key/button/motion/drag events with `send_event=1`, and
  captures a window with `XGetImage` to a zlib-compressed 8-bit RGB PNG.
- `test_cli_xlsx.py` — built native Windows `tablepretty` conversion matrix:
  stdout/file equality, recalculation, sheet selection/listing, delimiter,
  quoting, input-first ordering and error exits.
- `test_editpretty_compiler.py` — built native Windows `editpretty`: real C and
  C++17 compile/link/run through `--compile --render`, every C++ extension,
  vendored runtime presence, PNG output and failed-build diagnostics.
- `test_checksum_manifests.py` — checksumpretty GNU escaped manifest
  round-trips on POSIX/Windows plus compilation and execution of the native C
  engine unit in `c/chk_reuse_test.c` (38 assertions for incremental verify
  cache reuse/invalidation).
- `test_json_validate.py` — jsonpretty optional strict UTF-8 validation for strings/keys in headless and GUI states (48 checks, Windows + Linux).
- `test_prettybox_grep_maxzero.py` — grep `-m 0`/`--max-count=0` no-selection semantics with count/list/quiet and validation (14 checks, Windows + Linux).
- `test_prettybox_grep_label.py` — grep `--label` naming for standard input across prefix/context/count/list/only-match/binary output (13 checks, Windows + Linux).
- `test_prettybox_grep_separator.py` — grep context `--group-separator=SEP`/`--no-group-separator`, empty/spaced separators and NUL records (10 checks, Windows + Linux).
- `test_prettybox_grep_zero.py` — grep -z/--null-data NUL record matching, context, only-matching and stdin (14 checks, Windows + Linux).
- `test_prettybox_grep_binary.py` — grep -I/-a/--binary-files modes, binary summaries, count/list/quiet interactions and legacy default (17 checks, Windows + Linux).
- `test_prettybox_find_ok.py` — find -ok/-okdir substitution prompts, selective execution, per-directory cwd, EOF decline and error handling on Windows + Linux (24 checks).
- `test_prettybox_xargs_interactive.py` — xargs -p/--interactive prompts, selective skipping, default echo, -I/-r/-P and status handling on Windows + Linux (25 checks).
- `test_prettybox_find_execdir.py` — find per-directory execution, ./-prefixed substitution, cwd restoration and errors on Windows + Linux (17 checks).
- `test_prettybox_find_exec_plus.py` — find batched `-exec ... {} +` with real child processes, ordering, failure exits and semicolon regression (17 checks, Windows + Linux).
- `test_prettybox_neobalrog.py` — neobalrog system-fetch JSON/platform fields, environment overrides, original artwork, plain/ANSI layout and options (62 checks, Windows + Linux).
- `test_prettybox_grep_context.py` — grep -A/-B/-C/--context grouping, prefixes, max-count and summary-mode interactions on Windows and Linux (47 checks).
- `test_prettybox_stat_f.py` — portable filesystem status/output directives via `prettybox stat -f` on Windows and Linux (29 checks).
- `test_andoc_vendor_fixes.py` — compiles and runs AndoC issue #32 regressions natively through the vendored `andoc.exe`/`andoc++.exe`: held pthread mutex/rwlock try-lock results, aligned `new[]`/`delete[]`, and `std::random_device`.
- `test_prettybox_df_modes.py` — df inode/type/human modes and custom `--output` columns; signed drvfs inode accounting on Linux (56 Windows / 53 Linux checks); mount-table enumeration for `-a/-l` on Linux with native fallback.
- `test_prettybox_gzip_ext.py` — gzip size listing, custom compression suffix and recursive directory transform on Windows and Linux (42 checks).
- `test_prettybox_diff_r.py` — recursive directory diff reports/modes and exit codes on Windows and Linux (24 checks).
- `test_pc_prefs.py` — compiles and runs `tests/c/pc_prefs_test.c` for shared prettycore XDG recent-list/settings persistence on Windows (AndoC BP) and Linux (gcc), 114 assertions.
- `test_bcpretty_engine.py` — bcpretty radix literals/output, bitwise/shift/complement operators, XOR functions, RPN stack mode, configurable decimal `--precision` (CLI and offscreen GUI) and error handling (78 checks, Windows + Linux).
- `test_json_sort.py` — jsonpretty recursive/stable key sorting via `--sort-keys` in format/query modes and offscreen Source/Tree renders on Windows and Linux; on WSLg it also sends real Ctrl+E / Ctrl+Shift+E / Ctrl+Shift+C to a live window and checks distinct PNG captures.
- `test_table_visible_export.py` — tablepretty `--export-visible` matrix
  (unfiltered identity, scoped/global case-insensitive filters, numeric-aware
  sorting, filter+sort, header-only result, TSV atomic file, `--no-header`,
  stdout and error codes) on both Windows and Linux builds.

## Synthetic-input hook

Set `PRETTY_TEST_SYNTHETIC_ONLY=1` (also included by
`prettytest.synthetic_env()`) to make the shared `pui` apps and legacy
mdpretty/editpretty/shrinkpretty ignore physical key, mouse and leave events;
only events with the X11 synthetic (`send_event`) flag are accepted. The old
per-app `MDPRETTY_TEST_SYNTHETIC_ONLY`, `EDITPRETTY_TEST_SYNTHETIC_ONLY` and
`SHRINKPRETTY_TEST_SYNTHETIC_ONLY` variables remain accepted as aliases.

Example on WSLg/Xorg:

```python
from tests.lib.x11_driver import X11Driver
with X11Driver() as x:
    win = x.find_window("editpretty")
    x.key(win, "n", ctrl=True)
    x.click(win, 200, 180)
    x.type_text(win, "hello")
    x.screenshot_png(win, "editpretty.png")
```

The driver is for tests on a real X server (WSLg, Xorg or Xvfb). Native Windows
builds use their in-process BX server instead; their deterministic checks use
`--render` PNG captures and headless CLI modes. Nothing in this directory is a
runtime dependency of prettysuite.
