# toppretty

**A process and system overview for WSL/Linux procfs (with fixture roots for demos and tests).** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, built on the shared `prettyui` shell and `prettycore` helpers. The procfs reader, CPU delta accounting, user mapping, sorting/filtering, tree view, signal confirmation and viewer UI are written from scratch. There is no `libproc`, procps or system-monitor library.

![toppretty showing the sample proc fixture with CPU sort and an Inspector](docs/screenshot-top.png)

<p align="center"><em><code>--proc-root examples/proc-sample</code>: PID/USER/CPU%/MEM%/RSS/COMMAND columns, color-coded utilizations, the sortable header, signal buttons (disabled for fixture roots), system summary with CPU/memory bars and a selected-process Inspector.</em></p>

![toppretty in tree view with a filter in the dark theme](docs/screenshot-tree.png)

<p align="center"><em>Dark theme with <code>--tree --filter python --sort mem</code>: the filter keeps <code>python3</code> and its ancestor chain, tree rows indent children, the MEM header is active, and the Inspector shows the system and process details.</em></p>

## Highlights

- **Procfs reader from scratch.** Reads `<root>/stat` (aggregate CPU jiffies and `cpuN` count), `<root>/meminfo`, `<root>/uptime`, `<root>/loadavg` and `<root>/<pid>/{stat,status,cmdline}`. Numeric process directories with a readable `stat` are listed; `comm` is parsed between `(` and the last `)`, with state/ppid/utime/stime/threads/vsize/rss taken from the following tokens. `cmdline` NUL/control bytes become spaces; an empty cmdline shows `[comm]`. Usernames come from `/etc/passwd`, falling back to the numeric uid.
- **CPU/memory accounting.** Aggregate CPU% is the busy delta between the previous and current `<root>/stat` snapshot; per-process CPU% is its utime+stime delta scaled by core count (so one busy thread shows 100%; values can exceed 100% across cores; the first snapshot is 0%). Memory% is RSS / MemTotal; swap used = SwapTotal − SwapFree; paths accept `MemAvailable` or fall back to `MemFree + Buffers + Cached`.
- **Sortable columns.** Click **PID**, **USER**, **CPU%**, **MEM%**, **RSS** or **COMMAND** to sort; clicking the active column again reverses direction. Defaults: descending for CPU/MEM/RSS, ascending for PID/USER/COMMAND; ties break by PID ascending. Selection is preserved by PID across refreshes and sorting when possible.
- **Live filter and tree view.** `/` or `Ctrl+F` filters live on PID, user, name, command and full command line (case-insensitive). The **Tree** toolbar button (or `--tree`) shows parent/child indentation; siblings use the active sort order, and a filter keeps matching processes plus their ancestor chain. Cycles fall back to flat rows; unroutable entries are still shown.
- **Signals with confirmation.** **TERM**, **KILL**, **HUP** and **INT** toolbar buttons send POSIX signals to the selected process only after a red confirmation dialog. Cancel with Esc; failures show an error dialog; PID 1 is always refused. Signals are enabled only when the root is exactly `/proc` on a host with POSIX signals — custom/fixture roots disable signal buttons so fixture PIDs can never touch real processes. Confirmations and signal choices are never bypassed.
- **Pause/resume and refresh.** Automatic refresh runs every 1000 ms (`--interval MS`, 100..60000); **Pause/Resume** (topbar button or `Ctrl+P`) freezes polling and Resume refreshes immediately. **Refresh** (`Ctrl+R`/`F5`) refreshes now. Selection stays on the same PID when it still exists.
- **Inspector.** System summary (uptime, load average, CPU% + bar + core count, memory used/total + bar, swap used/total, task counts running/sleeping/zombie, refresh interval/paused state, root path) and selected process (PID/state, user/uid/threads, PPID and parent comm, CPU%/MEM%, RSS/VSZ, wrapped full command). Clipboard copy (`Ctrl+C`) copies `<pid> <command>`.
- **Host boundary made visible.** Native Windows has no `/proc`: the app opens an explicit *Process list unavailable* state explaining that procfs is unavailable and how to use a fixture root. With `--proc-root` pointing at a procfs snapshot (such as `examples/proc-sample`), the full UI renders and works natively on Windows, with signals disabled. The sample fixture is deterministic for docs/tests; on Linux/WSL, plain `run.sh` or `run.ps1 -Wsl` uses the real `/proc`.
- **Shared shell.** `pui` supplies the topbar (**Refresh**, **Pause/Resume**), status bar, brand tile (`tp`), confirms/errors, themes (`F2` / `Ctrl+T`) and consistent focus/hover styling.

## Quick start

This is the `toppretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\toppretty
.\build.ps1 -Clean                       # native Windows build -> .\toppretty.exe
.\run.ps1                                # native: renders the sample fixture UI (no /proc)
.\run.ps1 -Wsl                           # real /proc through WSLg
.\run.ps1 -Wsl -Tree -Sort mem -Filter python -Render view.png
.\toppretty.exe --proc-root examples\proc-sample --render view.png
```

The optional Linux/WSL build:

```bash
cd prettysuite/toppretty
./build.sh
./run.sh                                 # real /proc
./run.sh --tree --sort mem --filter python
./run.sh --interval 500 --pause
./toppretty --proc-root examples/proc-sample --render sample.png
```

On native Windows, `run.ps1` defaults `-ProcRoot` to `examples\proc-sample` so the demo is visible without `/proc`; pass `-ProcRoot <dir>` for another snapshot. On WSL, `run.ps1` defaults to `/proc` (so `-Wsl` shows the live process table). `run.sh` runs the ELF directly and takes arguments as-is. Use `./toppretty` on Linux/WSL instead of `.\toppretty.exe`.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `toppretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed. Real procfs and signals are unavailable natively; use fixture roots for rendering/demo.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window; real `/proc`, `/etc/passwd` names and POSIX signals are used there. The ELF links only `libc.so.6` and `libm.so.6`; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `TOPPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`.

## Command line

```text
toppretty [options]
```

| Option | Meaning |
| :--- | :--- |
| `--proc-root DIR` | Procfs-like root (default `/proc`). On native Windows `/proc` is unavailable (unavailable state); use a fixture such as `examples/proc-sample`. An explicit unreadable root exits 1. |
| `--filter TEXT` | Initial case-insensitive filter on PID, user, name/command (up to 255 bytes) |
| `--sort NAME` | Sort key: `pid`, `user`, `cpu`, `mem`, `rss` or `cmd` (default `cpu`) |
| `--order asc\|desc` | Sort direction (default: descending for cpu/mem/rss, ascending for pid/user/cmd) |
| `--tree` | Start in tree view |
| `--pause` | Start paused (no automatic refresh until `Ctrl+P`/Resume) |
| `--interval MS` | Refresh interval, 100..60000 ms (default 1000) |
| `--theme light\|dark` | Start theme (default `light`) |
| `--width N`, `--height N` | Window/render size (default 1280×840, minimum 940×620) |
| `--render OUT.png` | Render the current state offscreen to PNG and exit |
| `--version`, `--help` | Version / full usage, procfs format notes, signal rules and GUI key reference |

`--option=value` is accepted for value options. Positional arguments, unknown options and invalid values exit 2 with a message on stderr; an explicitly requested root that cannot be read exits 1. With the default `/proc` unavailable on native Windows, the app renders/opens the unavailable state and exits 0 when rendering. There is no headless text-output mode.

### Procfs subset and fixture

- **System files:** `<root>/stat` (first `cpu ` line aggregate; `cpuN` lines count cores; fields user/nice/system/idle/iowait/irq/softirq/steal sum into total, idle+iowait into idle), `<root>/meminfo`, `<root>/uptime`, `<root>/loadavg`.
- **Processes:** each numeric directory with a readable `stat` is one process. `stat` must have `(comm)` and at least 24 fields. RSS is assumed to be in 4 KiB pages (Linux default) and displayed via `pc_format_size`; VSZ is bytes/1024. `uid` comes from `status` `Uid:`; names come from `/etc/passwd` if readable, otherwise numeric uids (so native fixture renders show numeric users).
- **`examples/proc-sample`** is a deterministic nine-process snapshot: systemd (PID 1) with sshd/bash/python3/worker/sleep children, Xorg, a kernel worker with empty cmdline and a zombie. Its `meminfo` (4 GiB memory, 1 GiB swap), `uptime` (1d 02:03:04), `loadavg` (0.42/0.35/0.28), and two-core `stat` drive the summary; CPU% starts at 0 until deltas exist. The fixture root is also used by the native engine/CLI tests.
- **Fixture roots** (`--proc-root` anything other than `/proc`) never permit signals, even on Linux, even if a fixture pid matches a real process. The toolbar signal buttons are disabled and status notes the reason.

## Signals and safety

- Signal buttons are enabled only when the model's root is exactly `/proc` (normalized) and the build targets a POSIX host (`_WIN32` builds disable them). On Linux/WSL that means live processes from the real procfs.
- Clicking **TERM**, **KILL**, **HUP** or **INT** opens a red confirmation dialog with the signal name/number, PID and comm. `Esc` cancels; `Return`/the Send button confirms.
- **PID 1 is refused** before any confirmation, with a status message. Self/other apps are not special-cased beyond that (sending KILL to a process cannot be undone).
- Signal failures (e.g., process exited, permission denied) show an error dialog. Successful signals report `Sent SIG… to PID N` and refresh the list.
- Fixture/custom roots never send signals. This keeps sample snapshots and tests safe even if fixture PIDs collide with live processes.

## Using the GUI

### Layout

- **Topbar:** Refresh (`Ctrl+R`), **Pause**/**Resume** (`Ctrl+P`). `F2` / `Ctrl+T` / the titlebar theme button toggles light/dark.
- **Toolbar:** **Tree** toggle (accent when on), **TERM**, **KILL**, **HUP**, **INT** signal buttons (red-tinted for TERM/KILL; disabled without a selectable process or signal support), and a hint line.
- **Filter row:** focused field with cursor, placeholder, and **Clear** button; filtering matches PID text, user, comm, command and cmdline (case-insensitive). Matches are shown as a flat filtered list or filtered tree with ancestors.
- **Process list:** sortable header row (active column shows `^`/`v`), rows with PID, USER, CPU%, MEM% colored red ≥50, amber ≥10, RSS (formatted), and COMMAND (monospace, tail-clipped; zombies shown amber; tree rows prefixed with `|- ` indentation). Selected row uses the accent background; hover and zebra stripes are subtle.
- **Inspector:** system summary with bars; selected process details and full wrapped command; hints when space allows.
- **Empty/unavailable states:** proc root unreadable (shows the error and fixture guidance), empty proc root, no filter matches; unavailable/fixture signal states are visible via the disabled buttons and status messages.
- **No file operations:** toppretty only reads procfs data and sends signals after confirmation; it never modifies files.

### Mouse and keyboard

| Input | Action |
| :--- | :--- |
| `Ctrl+R` / `F5` / Refresh | Refresh now |
| `Ctrl+P` / Pause/Resume | Pause or resume automatic refresh |
| `Ctrl+C` | Copy selected `<pid> <command>` to the clipboard |
| `/` / `Ctrl+F` / click field | Focus the filter field; type to filter live |
| `Esc` (field focused) | Clear the filter and leave the field |
| `Esc` (field not focused) | Clear a non-empty filter |
| `Left/Right/Home/End`, Backspace/Delete | Edit the filter while focused |
| `Return` / `Tab` (field) | Leave the field without clearing |
| `Up/Down`, `PageUp/PageDown`, `Home/End` | Select rows (scrolls as needed) |
| Click column header | Sort by that column; click the active header again to reverse |
| Tree button | Toggle flat/tree view |
| Click TERM/KILL/HUP/INT | Open the confirmation dialog for the selected process |
| `Esc` in confirmation | Cancel the signal |
| `Return` in confirmation | Confirm the signal (danger button) |
| Wheel over list / drag scrollbar | Scroll the list; selection is kept inside the visible rows |
| Click a row | Select the process |
| `Ctrl+Q` or window close | Quit (no document state; no dirty guard) |
| `F2` / `Ctrl+T` / theme button | Toggle light/dark theme |

### Behavior notes and limits

- **One procfs snapshot per refresh.** Processes that vanish between refreshes disappear; selection is matched by PID and falls back to the same row index/clamped first row. Filter/sort/tree changes reset scroll to the top and keep the selected PID if still visible.
- **Tree details.** Siblings follow the active sort order. Filtering includes matching nodes and their ancestor chain; roots are ordered by sort too. Parent lookup uses a pid→index hash; up to 8 levels are indented (deeper rows clamp indentation), and unreachable/cyclic nodes are appended flat so nothing is silently dropped.
- **No threads, per-process I/O, disk or network stats, no kill-all/renice, no per-user aggregate.** Process `status` beyond `Uid` is not read. Username mapping requires `/etc/passwd`; flat `/proc` fields are used as-is. Uptime/load/memory values depend on the selected root's files.
- **CPU% is refresh-interval dependent** (first snapshot 0; sampling artifacts on very short/long intervals) and can exceed 100% per process. Aggregate CPU% is clamped 0..100. RSS assumes 4 KiB pages.
- **PID 1 and fixtures** are protected as described above. The app has no persistence/config, no custom signal dialog beyond the four buttons, no search highlighting, and no sort/filter presets.

## Building, layout and tests

```text
toppretty/
├── src/
│   ├── top.h/.c     procfs model: directory scan, stat/status/cmdline/meminfo/
│   │                uptime/loadavg/stat parsing, CPU deltas, /etc/passwd names,
│   │                filtering, sorting, signal dispatch and safety checks
│   ├── app.h/.c     state, layout, flat/tree row builder (hash pid→parent,
│   │                ancestor inclusion, cycle handling), refresh tick, filter
│   │                editing, header sorting, confirmation callback, CLI/main
│   └── draw.c       toolbar/chips, filter field, sortable process list with
│                    tree indentation, system/process Inspector and states
├── examples/proc-sample/   deterministic procfs snapshot (9 processes + system files)
├── docs/screenshot-top.png, screenshot-tree.png
├── build.ps1, build.sh
├── run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

```powershell
cd toppretty
.\build.ps1 -Clean                        # native -> toppretty.exe (about 1.11 MB)
.\build.ps1 -Target linux -Clean          # Linux ELF -> toppretty (about 406 KB)
.\build.ps1 -Console                      # native console subsystem for debugging
```

`build.sh` builds Linux by default and accepts `windows` / `--console`; if a native `andoc` is not on `PATH` it invokes `build.ps1` through PowerShell interop. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` runs it directly. Native/Linux builds link top, app, draw, pc and the five shared prettyui units (9 sources).

### Verification performed

The test sources live outside the repo (in the suite's `paint-test/` scratch directory); results:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Engine C test (gcc, `-Wall -Wextra`) | 35 | Pass; fixture proc tree plus real `/proc` self check |
| Engine under ASan/UBSan + LeakSanitizer | 35 | Pass, no findings/leaks |
| Native Windows engine harness (AndoC/BP, `F:` fixture + repo fixture) | 26 | Pass |
| Synthetic X11 GUI flow — fixture view (selection/navigation, header sort toggles, pause/resume with a newly added fixture process, tree+filter ancestor chain, row click) and real-`/proc` signals (TERM cancel, TERM confirm on spawned sleep, filter retarget, KILL confirm, Ctrl+Q) | 20 | Pass |
| GUI flow against the built Linux ELF | 20 | Pass |
| GUI flow under ASan/UBSan | 20 | Pass, no sanitizer findings |
| Native CLI + render/window suite (version/help, light/dark/tree/filter/space-filter/minimum/paused/unavailable/empty-root renders, missing-root and option errors, fixture window launch) | 26 | Pass |

The engine suite covers uptime/sort/signal-name helpers, refusal of PID 1 and signaling nonexistent PIDs, fixture parsing (meminfo/swap/uptime/loadavg/two-core stat), process fields and cmdline fallback, filter matching, PID/RSS/CMD sorting with tie-breaks, aggregate and per-process CPU deltas across new processes, unreadable root state, and the checked-in `examples/proc-sample` fixture. The synthetic GUI flow uses a writable copy of the fixture for pause/resume and tree/filter checks, and spawns real `sleep` children only for the confirmed TERM/KILL signal checks on the real `/proc`; cleanup kills any leftovers after tests.

### License

Original toppretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); see [`NOTICE`](NOTICE) for stb attribution and the AndoC build credit.
