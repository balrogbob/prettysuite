# prettyhub

**A launcher and dashboard for the prettysuite desktop apps.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, built on the shared `prettyui` shell and `prettycore` helpers. The catalog, suite-root/binary discovery, command preview and detached process launching are written from scratch; no launcher, desktop-environment, shell or GUI-toolkit library is linked, and no shell is invoked to launch an app.

![prettyhub showing the app list with mdpretty selected and a file argument in the Inspector](docs/screenshot-hub.png)

<p align="center"><em>The hub with all 20 desktop apps detected under the suite root: glyph tiles, names, one-line purposes, ready status, search/filter bar, and an Inspector showing the selected app, binary, quoted launch command, file argument, docs path and session recent files.</em></p>

![prettyhub filtered to jsonpretty](docs/screenshot-hub-filter.png)

<p align="center"><em>Live search/filter: <code>json</code> narrows the list and the Inspector follows the selection.</em></p>

## Highlights

- **Catalog of all 20 desktop apps.** Each entry carries a two-letter glyph, category, name, one-line purpose and whether it accepts one positional file: mdpretty, editpretty, shrinkpretty, paintpretty, filepretty, diffpretty, hexpretty, searchpretty, dupretty, tablepretty, checksumpretty, logpretty, toppretty, sedpretty, jsonpretty, datepretty, bcpretty, netpretty, docpretty and slidepretty. `prettybox` (CLI) is intentionally not in the launch catalog in this version; run it from a terminal.
- **Suite-root and binary discovery.** `--suite-root DIR` overrides; otherwise the hub tries cwd, the executable's directory, the parent of the executable's directory and the parent of cwd, and picks the candidate with the most known app binaries. Within a root, Windows-native builds look for `<app>/<app>.exe`, `<app>.exe`, `<app>/<app>` and `<app>` in that order; Linux builds look for `<app>/<app>` then `<app>`. The hub works from the project layout (`<suite-root>/<app>/<app>[.exe]`) or a flat layout, and reports **ready** or **missing** per app. `Ctrl+R` rescans after building; missing binaries display their expected path.
- **Filter and selection.** A search field filters case-insensitively over name, category and purpose as you type; `/` or a click focuses it; Enter in the field launches the selected result; Esc leaves the field, then clears the filter, then clears the chosen file. Up/Down/PageUp/PageDown/Home/End select apps, click selects a row, the wheel scrolls (selection follows the visible window), and a scrollbar shows position. Selection is preserved while filtering/refreshing when the app remains visible; with an empty filter the first app is selected initially.
- **Launching.** Enter, the **Launch** topbar button or `Ctrl+Enter` starts the selected app when it is ready; missing binaries are refused with a status message. Launches are detached: on Linux/WSL the child is spawned with `posix_spawn` (SIGCHLD ignored) and stdin/stdout/stderr redirected to `/dev/null`; on native Windows AndoC BP's `posix_spawn` uses `CreateProcessW` and the same `/dev/null` redirection so a launched GUI app never keeps a script's stdout pipe open. No shell, command string or working-directory changes are involved; the child receives the absolute binary path and, when applicable, the chosen file path.
- **File arguments ("Open with").** **Open File** (`Ctrl+O`) opens the shared file picker (starting at the chosen file's directory or the suite root); cancelling leaves the previous file untouched. Twelve apps accept one positional file and receive it as their first argument: **mdpretty, editpretty, shrinkpretty, paintpretty, hexpretty, tablepretty, checksumpretty, logpretty, sedpretty, jsonpretty, docpretty, slidepretty**. Folder-oriented/two-path apps (filepretty, diffpretty, searchpretty, dupretty), toppretty, datepretty, bcpretty and netpretty launch without a file; in the GUI a chosen file is ignored for them with a note in the Inspector/status, and headless `--launch APP --file PATH` rejects that combination with exit 2. A chosen file is global across selections until cleared.
- **Inspector.** Selected app glyph/name/category/purpose; **BINARY** ready/missing state, path and build hint when missing; **LAUNCH COMMAND** preview with shell-safe quoting; **FILE ARGUMENT** path and whether it will be passed; **DOCS** path (`<suite-root>/<app>/README.md`); **SUITE** root and ready/shown counts; **RECENT FILES** (up to 8 recorded, newest first, persisted across sessions; up to 4 shown); **SUITE** root and ready/shown counts; contextual hints. Long text wraps/truncates safely within the side panel.
- **Copy command.** `Ctrl+C` / **Copy** copies the quoted launch command for the selected app (including the file only when the app accepts it), even if the binary is missing (status notes that). Useful for scripts, terminals or checking the resolved path.
- **Headless modes.** `--list-apps` prints `id<TAB>ready|missing<TAB>binary path<TAB>category<TAB>purpose` for matching apps; `--launch APP [--file PATH]` starts one app with the same detached spawn path and prints the command; `--suite-root`/`--filter`/`--select`/`--file` configure discovery/GUI. Exit codes 0/1/2 are documented below.
- **Persistent settings and recents.** A real GUI session saves the current theme, selected app and up to 8 recent files to an XDG-style settings file on exit and restores them next launch. `--theme`/`--select` override saved values for that run; `--render` is side-effect free. `--config FILE`, `--no-config`, `--show-settings`, `--list-recents` and `--forget-recents` expose/control persistence. Only settings are written (plus `--render` PNGs); launched apps run detached.
- **Shared shell.** `pui` supplies the topbar (**Open File**, **Launch**, **Copy**), status bar, brand tile (`ph`), theme toggle (`F2`/`Ctrl+T`) and consistent card/panel styling.

## Quick start

This is the `prettyhub/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\prettyhub
.\build.ps1 -Clean                       # native Windows build -> .\prettyhub.exe
.\run.ps1                                # discovers the suite root from .\.. (project layout)
.\run.ps1 -Select mdpretty -File ..\mdpretty\README.md
.\run.ps1 -Filter json
.\run.ps1 -SuiteRoot .. -Select datepretty
.\prettyhub.exe --list-apps --suite-root ..
.\prettyhub.exe --list-apps --suite-root .. --filter json
.\prettyhub.exe --launch datepretty --suite-root ..
.\prettyhub.exe --launch mdpretty --file ..\mdpretty\README.md --suite-root ..
```

The optional Linux/WSL build:

```bash
cd prettysuite/prettyhub
./build.sh
./run.sh                                  # discovers the suite root from ..
./run.sh --select mdpretty --file ../mdpretty/README.md
./run.sh --filter json
./prettyhub --list-apps --suite-root ..
./prettyhub --list-apps --suite-root .. --filter json
./prettyhub --launch datepretty --suite-root ..
./prettyhub --launch mdpretty --file ../mdpretty/README.md --suite-root ..
```

Use `./prettyhub` on Linux/WSL instead of `.\prettyhub.exe`. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` forwards arguments. On WSL, the detected binaries are the Linux ELFs in each app directory; on native Windows they are the `.exe` files. Because the project checkout has both forms on the same filesystem, each platform's lookup prefers its own form.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `prettyhub.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer (including `posix_spawn`) and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links only `libc.so.6` and `libm.so.6`; `build.sh` / `-Target linux` uses a prepared sysroot. Launched Linux apps inherit `DISPLAY` and open on the same display.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `PRETTYHUB_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`.

## Command line

```text
prettyhub [options]                   GUI app hub
prettyhub --list-apps [options]       list catalog entries and binary status
prettyhub --launch APP [--file PATH]  launch one app and exit
```

| Option | Meaning |
| :--- | :--- |
| `--suite-root DIR` | Suite root containing app directories/binaries; must be an existing directory. Without it the hub scores cwd, exe dir, parent of exe dir and parent of cwd and uses the candidate with the most known app binaries |
| `--filter TEXT` | Initial search (matches name, category, purpose; max 127 bytes); also filters `--list-apps`. Not allowed with `--launch` |
| `--select APP` | Initial selected app id (e.g. `mdpretty`); unknown app or an app hidden by `--filter` exits 2 |
| `--file PATH` | Chosen file. GUI: must exist (else exit 2), resolved to an absolute `/`-separated path, recorded in session recents. `--launch`: must exist (else exit 1) and the app must accept a file (else exit 2). `--list-apps`: conflict (exit 2) |
| `--list-apps` | Headless: print one tab-separated line per matching app: `id`, `ready` or `missing`, binary path (found or expected), category, purpose; exit 0. Conflicts with `--launch`, `--render`, `--select`, `--file` |
| `--launch APP` | Headless: launch APP (with `--file` if accepted), print `launched <command>` and exit 0. Unknown APP/usage conflicts exit 2; missing binary/file or spawn failure exits 1. Conflicts with `--filter`, `--select`, `--render`, `--list-apps` |
| `--theme light\|dark` | GUI theme (default `light`, or saved preference when `--theme` is omitted) |
| `--config FILE` | Settings file path; default resolution: `PRETTYHUB_CONFIG_DIR/settings.conf`, else `XDG_CONFIG_HOME/prettyhub/settings.conf`, else `HOME/.config/prettyhub/settings.conf` (or `USERPROFILE`); path is slash-normalized |
| `--no-config` | Disable loading and saving settings; conflicts with `--config` (exit 2) |
| `--show-settings` | Headless: print `config=…`, `theme=…`, `select=…` and one `recent=…` line per saved recent, then exit 0; never creates a config file |
| `--list-recents` | Headless: print saved recent paths one per line, newest first, then exit 0 |
| `--forget-recents` | Headless: load settings, clear only the saved recents (keeping theme/selection), write atomically, print `recents cleared`; write errors exit 1 |
| `--width N`, `--height N` | GUI/render size (default 1040×720, minimum 800×560) |
| `--render OUT.png` | Render the current GUI state offscreen and exit; reads saved settings but never writes them |
| `--version`, `--help` | Version / full usage, catalog notes, GUI keys, persistence notes and CLI exit codes |

`--option=value` is accepted for value options. Unknown options, unexpected positional arguments, bad theme/size values, overlong filters, missing suite root, unknown `--select`/`--launch` app, conflicts and a file argument for a no-file app exit 2. Missing launch binary or file and spawn failures exit 1. In GUI mode `--file`/`--select` validation errors exit 2; launching errors are shown in the status bar and do not exit.

### Catalog, discovery and launch details

- **Entries (20 desktop apps):**
  - Documents/Code/Archives/Graphics: mdpretty, editpretty, shrinkpretty, paintpretty
  - Files/Diffs/Hex/Search/Disk: filepretty, diffpretty, hexpretty, searchpretty, dupretty
  - Tables/Checksums/Logs/Processes: tablepretty, checksumpretty, logpretty, toppretty
  - Find-Replace/JSON/Dates/Calculators/Network: sedpretty, jsonpretty, datepretty, bcpretty, netpretty
  - Documents/Presentations: docpretty, slidepretty
  - File-accepting entries (12): mdpretty, editpretty, shrinkpretty, paintpretty, hexpretty, tablepretty, checksumpretty, logpretty, sedpretty, jsonpretty, docpretty, slidepretty. All others launch with no positional arguments.
- **Lookup forms:** Windows-native (`__ANDOC_WINDOWS__`): `<root>/<app>/<app>.exe`, `<root>/<app>.exe`, `<root>/<app>/<app>`, `<root>/<app>`; Linux: `<root>/<app>/<app>`, `<root>/<app>`. A found file must be a regular file; executable permission is not checked (spawn failure is reported). Missing binaries report the expected path `<root>/<app>/<app>.exe` or `<root>/<app>/<app>`.
- **Launch argv:** `argv = { binary, file?, NULL }`. No extra flags, environment changes, shell expansion or quoting are applied to argv; the file path is passed as-is (absolute after GUI/picker resolution). The command preview and Copy apply display quoting only.
- **Detachment:** `posix_spawn` with no wait; on Linux `SIGCHLD` is ignored; stdin/stdout/stderr of the child are opened to `/dev/null` with file actions when supported. The hub exits independently of launched apps. On native Windows, BP maps `posix_spawn` to `CreateProcessW` and supports file actions; the `/dev/null` redirection prevents children from holding caller pipes.
- **Recent files and settings:** up to 8 absolute slash-separated paths, newest first, de-duplicated; recorded from the picker and GUI `--file`, shown in the Inspector and persisted across sessions. The settings file (`prettyhub-config 1`) stores `theme=light|dark`, optional `select=<app-id>` and `recent=<path>` lines. Loading ignores comments, malformed lines and unknown keys, validates theme/app ids, skips empty/overlong/duplicate recents and caps at 8. Saving creates missing parent directories and writes atomically (`pc_write_file_atomic`). A real GUI session (not `--render`) saves theme, selected app and recents on exit; headless `--list-apps`/`--launch` do not write settings and record no recents. `--show-settings`/`--list-recents` are read-only diagnostics; `--forget-recents` rewrites the file with recents cleared; `--no-config` disables both loading and saving. A config-resolution failure or unwritable path in a GUI session is reported as a warning on stderr without failing the session.
- **Docs:** the Inspector shows the expected `README.md` path; it does not open a browser/editor. Library docs are not indexed.
- **prettybox:** not a launchable row in this version; see the repo README for CLI use.

## Using the GUI

### Layout

- **Topbar:** **Open File** (`Ctrl+O`, picker), **Launch** (`Enter`/`Ctrl+Enter`, primary), **Copy** (`Ctrl+C`), theme toggle (`F2`/`Ctrl+T`); title `prettyhub — App Hub`, chip `hub`.
- **Search row:** full-width filter field with **Clear**; placeholder shows the search hint; the focus ring highlights while editing.
- **Apps panel:** header `APPS` with `N shown · M ready`, then a scrollable list of rows. Each row has a tinted glyph tile, app name, one-line purpose, and a right-aligned ready/missing dot and label. Selected rows use the accent soft fill; hover/zebra styling; scrollbar thumb appears when the list overflows. Empty filter results show a centered message with the current query and Esc hint.
- **Inspector:** selected app summary, binary, launch command, file argument, docs, suite counts/root, recent files and hints as described in Highlights; when the list is empty it explains how to clear/change the search.
- **Empty/missing states:** missing binaries remain listed (with `missing`), can be selected/copied as a command preview, but Launch reports why it cannot start. A suite root with no built apps shows a status-bar hint and all rows missing.

### Mouse and keyboard

| Input | Action |
| :--- | :--- |
| `/` or click filter field | Focus the search field |
| Filter typing, Left/Right/Home/End, Backspace/Delete | Edit the search (UTF-8, up to 127 bytes); list filters live |
| `Enter` in filter | Leave the field and launch the selected app |
| `Tab` in filter | Leave the field |
| **Clear** button | Empty the search and keep focus in the field |
| `Up`/`Down`, `PageUp`/`PageDown`, `Home`/`End` (not editing) | Select previous/next/page first/last app; scrolls to show it |
| Click a row / wheel over list | Select / scroll (selection follows visible window) |
| `Enter` / `Ctrl+Enter` / **Launch** button | Launch the selected app with the chosen file when accepted |
| `Ctrl+O` / **Open File** button | Choose a file via the shared picker (cancel leaves the previous file) |
| `Ctrl+C` / **Copy** button | Copy the quoted launch command for the selected app |
| `Esc` | Leave filter; else clear filter; else clear chosen file |
| `Ctrl+R` | Rescan binaries for the suite root (ready/missing may change) |
| `Ctrl+Q` or window close | Quit (only `--render` writes a file) |
| `F2` / `Ctrl+T` / theme button | Toggle light/dark theme |

### Behavior notes and limits (v1)

- **Scope of this version:** desktop app catalog + launcher/dashboard, suite-root discovery, ready/missing status, search, file picker and command copy. **Not yet implemented:** clickable docs/opening docs from the hub, OS file associations / "Open with" registration, start-menu/desktop shortcuts, install/update status (no network/package checks), prettybox mode launcher, per-app icons beyond glyph tiles, per-app launcher presets, folder arguments for folder-oriented apps, selecting multiple files/apps, per-app arguments beyond one positional file, Windows Store/MSIX packaging, and a graphical install/update flow. Persistent recent files, saved theme/selection and config management (`--config`/`--no-config`/`--show-settings`/`--list-recents`/`--forget-recents`) shipped in round 44. The remaining items stay on the roadmap.
- **Process lifetime:** the hub is a launcher, not a supervisor; it does not track, wait for or restart launched apps, and closing the hub does not close them (they are detached).
- **Read-only:** no config is written; the session recent list, selection and filter live only in memory. No network access.
- **Platform behavior:** native Windows can only launch `.exe` binaries; Linux ELF builds launch extensionless ELFs. A copied hub with no sibling apps shows all rows missing until `--suite-root` points at a suite; `Ctrl+R` does not change the root, only rescans it.
- **Argv safety:** paths are passed as argv entries without shell parsing; the displayed/Copy command quotes spaces and shell metacharacters for convenience but is not executed by the hub.

## Building, layout and tests

```text
prettyhub/
├── src/
│   ├── hub.h/.c     built-in catalog (20 apps with glyph/category/purpose and
│   │                file-argument flag), suite-root candidate scoring,
│   │                platform-aware binary lookup, expected binary path,
│   │                quoted launch-command preview and detached posix_spawn
│   │                launcher with /dev/null stdio redirection
│   ├── app.h/.c     state, layout, live filtering/selection/scrolling, file
│   │                picker flow, session recent files, launch/copy/rescan,
│   │                keyboard/mouse/wheel handling, headless --list-apps/
│   │                --launch and GUI CLI
│   └── draw.c       topbar wiring, filter row, app list with glyph tiles and
│                    ready/missing status, Inspector, empty states
├── docs/screenshot-hub.png, screenshot-hub-filter.png
├── build.ps1, build.sh
├── run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

```powershell
cd prettyhub
.\build.ps1 -Clean                        # native -> prettyhub.exe (1,227,264 bytes, about 1.17 MB)
.\build.ps1 -Target linux -Clean          # Linux ELF -> prettyhub (351,312 bytes, about 343 KB)
.\build.ps1 -Console                      # native console subsystem for debugging
```

`build.sh` builds Linux by default and accepts `windows` / `--console`; if a native `andoc` is not on `PATH` it invokes `build.ps1` through PowerShell interop. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` runs it directly. Native/Linux builds link hub, app, draw, pc and the five shared prettyui units (9 sources).

### Verification performed

The test sources live outside the repo (in the suite's `paint-test/` scratch directory); results:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Engine C test (gcc, `-Wall -Wextra`) | 27 | Pass |
| Engine under ASan/UBSan + LeakSanitizer | 27 | Pass, no findings/leaks |
| Native Windows engine harness (AndoC, same suite + fixture) | 27 | Pass |
| Synthetic X11 GUI flow (initial command+file, End/Home selection, file picker cancel, live filter, Enter launch of jsonpretty with file, Clear preserving selection, second Esc clearing file, filter/launch datepretty, no-match state, Ctrl+R rescan, Ctrl+Q; child windows detected and killed) | 14 | Pass on dev gcc, built Linux ELF and ASan/UBSan |
| Native CLI/render/window suite (version/help; fixture list counts/status/path/filter by id, purpose, category and no-match; empty root; auto suite-root discovery; root/usage conflicts; unknown app/filter-hidden select; launch missing binary/file; file for no-file app; native launch of datepretty and mdpretty with file + process existence; renders selected/file/missing/filtered/no-match/dark/minimum; window launch) | 44 | Pass (re-run round 44) |
| Round 44 settings engine C test (`hub_settings_test.c`, gcc `-Wall -Wextra`; defaults/missing file, save+load theme/select/8 recents with UTF-8/space paths, nested directory creation, CRLF/manual malformed config with invalid ids, dedup/empty/cap recents, overwrite with zero recents, blocked parent path error, empty path rejection, `PRETTYHUB_CONFIG_DIR` and `XDG_CONFIG_HOME` path resolution) | 18 | Pass; ASan/UBSan + LeakSanitizer clean, no leaks/findings |
| Round 44 Linux ELF settings CLI + render suite (`hub_settings_cli_test.py`: env default path/missing defaults, invalid/duplicate/over-cap config sanitization, `--show-settings`, `--list-recents`, `--forget-recents` preserves theme/select, `--config` override, `--no-config`, saved-dark vs light render, explicit `--theme light` override, render leaves settings untouched, no-config creates no dir, unwritable config exit 1, usage conflicts exit 2, help) | 24 | Pass |
| Round 44 native Windows settings CLI + render suite using Pillow (`hub_settings_native_test.py`: defaults, manual Unicode/space config, show/list/forget, saved-dark and override renders with background pixel checks and image difference, untouched config after render, `PRETTYHUB_CONFIG_DIR`, no-config creates nothing, unwritable path exit 1, conflicts exit 2, help) | 16 | Pass |
| Round 44 native real-GUI persistence suite (`hub_settings_gui_native_test.py`: launches copied `prettyhub.exe` with real window; first session `--theme dark --select jsonpretty --file README.md` then WM_CLOSE saves theme/select/recent; second session adds ROADMAP.md recent while restoring theme/select; third session with no overrides keeps saved state and both recents; explicit light/mdpretty overrides persist while recents retained; `--no-config` real GUI session creates no config; clean exit code 0) | 9 | Pass |
| Round 44 regression: existing hub engine suite against fixture root, native CLI/render/window suite | 27 + 44 | Pass |

The engine suite covers catalog count/fields/bounds, file-accept count (12), find/match helpers, fixture binary lookup with platform preference (found for datepretty/mdpretty, expected path for missing bcpretty, count=4), command quoting (spaces, file skipping, shell metacharacters) and explicit/auto suite-root discovery. Round 44 adds `HubSettings` engine tests, headless/native persistence, theme-render and CLI diagnostics above, plus nine checks driving the real native GUI through four WM_CLOSE sessions to verify save-on-exit, restore on relaunch, recents prepend/dedup, explicit overrides and `--no-config`. Headless and GUI launch tests verify real process creation on both Linux/WSL and native Windows; the driver detects launched child windows and kills them. GUI Copy checks read real X11 clipboard contents; renders are pixel-readable and in `docs/`. Note: the synthetic X11 GUI flow was not rerun this round due the previously documented WSLg synthetic-input stall; real native GUI launch/render and the persistent-settings engine were covered by the suites above.

### License

Original prettyhub code is Apache-2.0 (see [`LICENSE`](LICENSE)); see [`NOTICE`](NOTICE) for stb attribution and the AndoC build credit.
