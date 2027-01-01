# dupretty

**A small disk-usage explorer with a treemap, sunburst, largest-file list, folder drill-down and safe delete.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, and built on the shared `prettyui` shell and `prettycore` helpers. The progressive folder scanner, usage tree, treemap squarify layout, sunburst rasterizer and recursive delete are written from scratch.

![dupretty treemap view of the sample tree](docs/screenshot-treemap.png)

<p align="center"><em>Treemap view of <code>examples/sample</code>: folders coloured by their dominant content category, labels with size and share, and an Inspector showing the current folder, scan summary and colour legend.</em></p>

![dupretty sunburst view in the dark theme](docs/screenshot-sunburst.png)

<p align="center"><em>Sunburst view in the dark theme: the inner ring is the current folder's children (folders in the accent colour), the outer ring breaks directories down into their children, and the centre shows the current folder and size.</em></p>

![dupretty largest-files view](docs/screenshot-largest.png)

<p align="center"><em>Largest-files view: every regular file sorted by size with category swatches, relative paths and root-share percentages; the selected file is detailed in the Inspector.</em></p>

## Highlights

- **Progressive scanning that keeps the window alive.** The folder tree is built incrementally in small UI-thread batches (about 12 ms per 50 ms tick), so opening a large tree shows an animated “Scanning folder…” state with live file/folder/entry counts and skipped-entry counts instead of freezing. When done, totals, sorted children and the largest-file index are finalized once. A cap (100,000 nodes, depth 32) stops runaway scans and labels the result partial.
- **Three ways to look at the same tree.**
  - **Treemap (`1`)** — a squarified treemap of the current folder's children. Area is proportional to logical size; each block shows its name and size/percentage when it is large enough. Folder blocks take the colour of their dominant content category so the root chart shows what the disk is actually full of; files use their own category colour. Tiny blocks form an `other (N)` aggregate block.
  - **Sunburst (`2`)** — a two-ring radial chart rasterized pixel by pixel with anti-aliased ring/arc edges. The inner ring is the current folder's children; the outer ring breaks directories into their children (up to 16 per folder, grouped as `other`). The centre medallion shows the current folder name and total size. Larger inner arcs carry horizontal labels that fit inside the arc; the selected arc and its outer children are outlined.
  - **Largest (`3`)** — the global list of regular files under the scan root, sorted by size (ties by relative path), showing category swatch, formatted size, relative path and share of the root total. Virtualized with a scrollbar; `Enter` or double-click reveals the file's folder in the Treemap.
- **Folder drill-down and breadcrumb.** Click a block or arc to select it; `Enter` or double-click a folder enters it. `Backspace` / `Left` or the **Up** button returns to the parent and selects the folder you came from. The path bar shows `root / relative / path` and the current folder's size, file count and subfolder count. The Largest view is rooted at the scan root; **Up** is disabled there.
- **Inspector panel.** Always visible on the right:
  - **SELECTED**: name, full path, category/type, formatted and exact byte size, share of the current folder (or root in Largest view) with a proportional bar, modified time, `Contains: N files · M folders` for folders, and a view-specific hint.
  - **FOLDER / ROOT**: current folder name, full path, size and counts.
  - **SCAN**: scan root, total files/folders/size, elapsed scan time, a partial-scan warning if a limit was hit, and skipped-entry counts (symlinks, other non-regular entries, read errors).
  - **COLORS**: two-column legend for Folder, Code, Docs, Data, Media, Archive, Logs and Other, shown when there is room.
  - While scanning, the Inspector shows live progress instead.
- **Safe, deliberate delete.** `Delete` or the red **Delete** toolbar button opens a danger-styled confirmation with the item's name, relative path and size. Confirmed deletion happens immediately (no trash/recycle bin), recursively for folders, and uses `lstat`/`unlink`/`rmdir`: symlinks inside the folder are removed as links and never followed, the scan root and `..`/absolute relative paths are refused, and the first error aborts with a message. On success the folder is rescanned and the status reports how many files and folders were removed. `Esc` cancels the confirmation. Empty selection is a no-op with a status hint.
- **Clear colours and tooltips.** Hovering a treemap block or sunburst arc shows a tooltip with name, size, percentage, type and the relevant action hint. The selected block/arc is outlined; the hovered one gets a stronger fill/stroke. In the Largest list, hovering highlights a row.
- **Shared shell.** `pui` supplies the topbar (**Folder**, **Rescan**), status bar, brand tile (`du`), light/dark themes (`F2`, `Ctrl+T`), folder picker, prompts and confirmation modals. Rescan (`F5`, `Ctrl+R`, topbar) and **Folder** (`Ctrl+O`) preserve or reset drill state appropriately.

## Quick start

This is the `dupretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\dupretty
.\build.ps1                       # native Windows build -> .\dupretty.exe
.\run.ps1                         # scans examples\sample in Treemap view
.\run.ps1 -View sunburst -Theme dark
.\run.ps1 -View largest
.\run.ps1 -Folder C:\Users\you\Downloads
.\run.ps1 -Render tree.png
```

The optional Linux/WSL build:

```bash
cd prettysuite/dupretty
./build.sh
./run.sh                                          # Treemap on examples/sample
./run.sh --view sunburst --theme dark examples/sample
./run.sh --view largest examples/sample
```

Offscreen rendering needs no display:

```powershell
.\dupretty.exe --render treemap.png --view treemap examples\sample
.\dupretty.exe --render sunburst.png --view sunburst --theme dark examples\sample
.\dupretty.exe --render largest.png --view largest examples\sample
```

Use `./dupretty` on Linux/WSL instead of `.\dupretty.exe`. Rendering drives the scan to completion synchronously before drawing.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `dupretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links `libc.so.6` and `libm.so.6` only; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `DUPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`; `scripts/make-sysroot.sh` (from the suite) can create one.

## Using dupretty

### Command line

```text
dupretty [options] [folder]
```

With no folder the current directory is scanned. Options:

| Option | Meaning |
| :--- | :--- |
| `--view treemap\|sunburst\|largest` | Starting view (default `treemap`) |
| `--theme light\|dark` | Start theme (default `light`) |
| `--width N`, `--height N` | Window/render size (default 1280×840, minimum 940×620) |
| `--render OUT.png` | Scan, render offscreen to a PNG and exit |
| `--version`, `--help` | Version / usage text |

Invalid option values exit 2; a missing folder exits 1. `~` expands to the home folder and paths are resolved with `realpath` where available.

### Keyboard and mouse

| Input | Action |
| :--- | :--- |
| `1` / `2` / `3` | Switch to Treemap / Sunburst / Largest view |
| `Tab` | Cycle views Treemap → Sunburst → Largest → Treemap |
| `↑` / `↓` | Move selection among visible blocks/arcs (Treemap/Sunburst) or files (Largest) |
| `PgUp` / `PgDn` | Move selection by 5 in Treemap/Sunburst or by a page in Largest |
| `Home` / `End` | Select the first/last visible child (Treemap/Sunburst) or file (Largest) |
| `Enter` | Open the selected folder in Treemap/Sunburst; in Largest, reveal the selected file's folder in Treemap |
| `Backspace` or `Left` or **Up** | Go to the parent folder and select the folder just left (Treemap/Sunburst) |
| `Delete` or **Delete** | Delete the selected file/folder after confirmation |
| `F5`, `Ctrl+R` or **Rescan** | Rescan the current scan root (preserving the current folder/selection when it still exists) |
| `Ctrl+O` or **Folder** | Choose another folder with the shared folder picker |
| `Ctrl+Q` | Quit |
| `F2`, `Ctrl+T` | Toggle light/dark theme |
| Click block/arc/row | Select it; updates the Inspector |
| Double-click block/arc/row | Folder: enter it. File in Largest: reveal its folder in Treemap |
| Mouse wheel in Largest | Scroll the list by 3 rows |
| Hover | Highlight block/arc/row and show a tooltip (Treemap/Sunburst) |

While a scan is running, view switches still work, but selection/Enter/Delete are ignored until the tree is ready; **Folder** and **Rescan** remain available. The Inspector and main panel show live progress.

### Toolbar and topbar

- **Topbar:** **Folder** (`Ctrl+O`, normal), **Rescan** (`Ctrl+R`, primary), plus the theme button added by the shell.
- **Card toolbar:** **Treemap**, **Sunburst**, **Largest** (view selector, active one accented), **Up** (parent folder; dimmed at root and in Largest), **Delete** (danger-outlined red; dimmed when nothing is selected), and a shortcut hint line.
- **Path bar:** current breadcrumb (`sample`, `sample / build`, `sample · all files`) on the left; current folder size/files/folders (or root files/size in Largest) on the right.
- **Main panel:** Treemap / Sunburst / Largest files view, or the scanning/empty/error states.
- **Inspector:** selected item, current folder/root, scan summary with skip counts, and the colour legend.

### What is measured

- **Logical file size** (`st_size`), not allocated disk blocks: sparse files count their full logical length, and filesystem block overhead / cluster slack is not included (`du`-style block accounting is not implemented).
- **Hard links are counted once per path** (no inode de-duplication). Directory sizes are the sum of all regular files below them.
- **Files only:** only regular files contribute bytes; symlinks and non-regular entries (FIFOs, sockets, devices) are skipped and reported in the Inspector's skipped counters. Symlinks are never followed, including the scan root (roots are resolved with `realpath` first, so a root symlink points at its target).
- **Empty files and empty folders** are included in the tree, counts and Largest list (zero-size files sort last). They are not charted in Treemap/Sunburst because they have zero area; a folder whose only content has zero bytes shows a “Nothing to chart” message.
- **Top-level entries of the scan root and all subfolders** are scanned (VCS folders are included; there is no ignore list).
- Scan time shown is elapsed wall time from the start of the scan to completion. On slow mounts (for example a Windows drive mounted under WSL) per-entry `lstat` calls dominate.

### Scan caps, grouping and ordering

- Caps: **100,000 nodes** (root + entries), **depth 32** (`DU_MAX_NODES`, `DU_MAX_DEPTH`). Reaching either marks the scan `Partial`, stops adding further entries, and still finalizes/shows what was collected. Unreadable entries/folders increment the error counter and scanning continues.
- The scanner walks directories in filesystem `readdir` order but builds deterministic views: each folder's children are sorted by size descending, ties by relative path ascending; the Largest list is sorted the same way over all regular files.
- Treemap shows at most **120** positive-size blocks per folder; the rest of the folder's bytes are aggregated into an `other (N)` block (unless the folder has fewer than 120 positive children). Sunburst shows at most **48** positive-size inner arcs and up to **16** outer arcs per directory, with a global outer-arc cap of 384; remaining children are aggregated into `other (N)` arcs. Synthetic `other` blocks/arcs are visual only: clicking them shows a “Grouped smaller items” status, they cannot be selected/drilled, and they are excluded from Up/Down cycling.
- Treemap layout is a squarified treemap over the visible children's sizes in the inner view rectangle (1.5 px gaps drawn inside each cell). Sunburst geometry uses an inner hole radius of 0.34 R, inner ring 0.34–0.68 R, outer ring 0.68 R + 4 px to 0.94 R, with gaps between arcs; angles start at the top and grow clockwise.

### Colours and legend

- File categories come from the extension (case-insensitive): **Code** (C/C++/Python/JS/TS/Rust/Go/Java/C#/shell/HTML/CSS/…), **Docs** (md/txt/pdf/doc/docx/…), **Data** (json/csv/tsv/ini/cfg/xml/yaml/sql/db/…), **Media** (images, audio, video, PSD), **Archive** (zip/tar/gz/xz/7z/rar/pak/bin/iso/…), **Logs** (`.log`) and **Other**.
- In the **Treemap**, a folder block is coloured by the dominant category of the bytes beneath it (the category with the largest total size; ties favour the earlier legend category), so a folder full of source files reads as Code and one full of images as Media. Individual file blocks use their own category.
- In the **Sunburst**, inner folder arcs use the accent colour; outer arcs use each child's category (nested folders use the accent colour). Files that are direct children of the current folder appear as inner arcs in their own category colour.
- The Inspector's **Colors** legend lists all categories with their swatches. Selected blocks/arcs get an accent-bright outline; hovered ones get a stronger fill and a tooltip. The Largest list uses a category swatch on each row.

### Deleting safely

- Selecting any non-root node (a folder in Treemap/Sunburst, any file in Largest) enables **Delete** and the `Delete` key. The confirmation dialog is danger-styled, names the item and shows its size; folders warn that everything inside is removed recursively and that symlinks are not followed. `Enter` or `y` confirms; `Esc`, `n` or Cancel cancels.
- The delete helper (`du_delete_rel`) receives the item's relative path under the scan root. It refuses empty paths, absolute paths, any `.` or `..` path segment, and resolves the full target under the stored root; the UI only offers scanned nodes (root is not selectable).
- Deleting folders walks recursively with `lstat`: directories are emptied and removed with `rmdir`; files, symlinks and other leaf entries are removed with `unlink` (a symlink is removed itself, never its target). The first error stops and is reported; entries removed before the error stay removed (no rollback, no trash).
- After a successful delete, dupretty rescans the root, preserving the current folder if it still exists and clearing the selection. The status line reports `Deleted <rel> (N files, M folders)`. Any delete confirmation is shown only after the scan is complete.
- Nothing is deleted from the command line; deletion is GUI-only with confirmation, and `--render` never deletes.

### Inspector details

- **Selected** values reflect the current tree (snapshot at scan time): name, full path (`root/rel`), category/type, `Size: <formatted> (<n> bytes)`, `Share: x.xx% of this folder|root` with a proportion bar, `Contains:` for folders, and `Modified:` from the file/folder `mtime`. Hints differ by view: Treemap/Sunburst folders open with Enter/double-click; Largest files reveal their folder on Enter/double-click.
- **Folder/Root** and **Scan** sections always describe a valid snapshot even if no item is selected. The scan's partial warning and skipped counts make it clear when results are capped or when entries were skipped.
- Tooltips in Treemap/Sunburst show the top-level child under the pointer (name, formatted size, share, category/folder hint). The outer sunburst ring is a breakdown of the owning inner arc; hovering/clicking the outer ring maps to that owner.

## Limits

- **Logical sizes only**: no allocated-block accounting, compression, filesystem quotas, free space (`df`) or volume list; `dupretty` scans folders, not whole drives/volumes, and shows no mount table.
- **Snapshot, not a watcher**: results reflect the last scan. External changes require `F5`/`Ctrl+R`; deleted/moved files after a scan only matter when deleting/inspecting (delete acts on the actual path and reports errors). There is no auto-refresh or file-change notification.
- **Caps**: 100,000 nodes and depth 32; scans are partial beyond that. Visualizations group smaller children (Treemap 120/level, Sunburst 48 inner + 16 outer per folder, 384 outer arcs total). Huge directories cannot be fully charted at once; the Largest list still has all scanned files. Visualized slice angles/areas use those grouped totals, so `other` can dominate.
- **No filtering/search, multi-select or batch actions**: one selection at a time, one delete at a time; no marking, no move/copy/rename, no open-in-filepretty/hexpretty actions, no CLI report/JSON/manifest output. Deleting requires confirmation and cannot be undone (no trash); partial recursive failures are not rolled back.
- **Symlinks/non-regular entries**: never followed and not counted as bytes; skipped counts are shown. Hard links count per path. Files >2 GB are fine as logical sizes (64-bit), but memory/time scale with node count and per-entry filesystem costs.
- **Rendering**: full-frame software drawing; the sunburst rasterizes its bounding box each redraw (hover/animation continuously redraws), which is fine for normal window sizes but not optimized for very large windows. No high-DPI scaling or partial redraws (shared `prettyui` roadmap).
- **No persistence**: no remembered folder, view, window size or theme across launches; no config file. No "Open with…" integration yet.

## Architecture

| File | Role |
| :--- | :--- |
| `src/du.h`, `src/du.c` | From-scratch progressive scanner and usage tree: queue of pending directories, one open `DIR*`, node creation with relative paths and `lstat` metadata, live counters, elapsed timing, symlink/other/error counting, node/depth caps; reverse-pass size/file/folder aggregation; children/files sorting; `du_path_for_node`/`du_find_rel`; safe recursive `du_delete_rel` with path validation and symlink-safe deletion. |
| `src/app.h` | App state, view enums, treemap block/sunburst arc records, layout rects, geometry and draw declarations. |
| `src/draw.c` | Layout-independent drawing: treemap (squarified blocks, dominant-folder category colours, labels, selection/hover, tooltips), sunburst (pixel rasterizer with anti-aliased ring/arc coverage, centre medallion, arc labels, outlines, tooltips), largest list (virtual rows, swatches, sizes, percentages, scrollbar), Inspector sections and colour legend, scanning/empty/error states, toolbar/path bar buttons. |
| `src/app.c` | Layout and geometry builder (squarify, sunburst arcs, hit testing), scan lifecycle/pumping and state restoration, view switching, selection/navigation/drill-down, delete confirmation flow, folder picker callback, key/mouse/wheel/tick events, CLI and `main`. |
| `../shared/prettyui/src/` | Shared `font`, `gfx`, raw `x11`, `theme`, `pui` app shell and modal widgets (`font,gfx,x11,pui,pui_modal` compiled). |
| `../shared/prettycore/src/pc.c` | Shared `PcBuf`, path helpers, file functions, formatting (`pc_format_size`, `pc_format_time`) and timing (`pc_now_ms`). |

The native Windows build compiles 9 sources in one AndoC invocation (`du.c draw.c app.c` plus shared `font.c gfx.c x11.c pui.c pui_modal.c pc.c`). The optional Linux flow compiles each unit and links `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` with `-nostdlib`.

### Geometry and rendering notes

- **Progressive scan:** `du_scan_step` keeps a FIFO of `(full path, node index)` tasks and at most one open `DIR*` across calls. It stops after roughly the `budget_ms` passed by the UI tick (the check happens every 32 entries, so at least that many are processed per call). New nodes are appended after their parent, so the reverse index pass can aggregate subtree sizes/counts into parents without recursion. The UI tick calls it with a 12 ms budget.
- **Treemap:** `collect_items` takes the visible positive-size children of the current folder (top 119 + grouped `other`, sorted desc), converts sizes to pixel areas and runs a squarified row-building loop with the worst-aspect-ratio test. Blocks are stored in an array reused for drawing and hit testing (point-in-rect over the top-level blocks).
- **Sunburst:** `build_sunburst` builds inner arcs from the same `collect_items` grouping and outer arcs from each directory's children. Drawing iterates the outer bounding box, computes radius and angle at each pixel, finds an arc by binary search over sorted `a0` starts, derives radial and angular edge coverage for anti-aliasing and alpha-blends the category colour. Hit testing uses the same radius/angle mapping and binary search, mapping the outer ring to its owning inner slot.
- **Category colouring:** extension-to-category maps are small static string lists; treemap folder colour uses a recursive dominant-category pass over subtree bytes (disjoint subtrees make the total per-frame cost O(nodes) on the current view's top-level children).
- **Deletion:** path validation rejects empty/absolute/`.`/`..` segments; `delete_rec` uses `lstat`, recurses into real directories only, `unlink`s files and symlinks and `rmdir`s emptied folders, with `errno`-based error messages.

## Testing performed

- **Engine/caps unit suites (gcc, Linux, and ASan/UBSan):**
  - **Fixture tree:** files of 100/300/0/200/50/40/60 bytes, nested/empty directories, a file symlink and directory symlink to an outside folder, and a FIFO. Progressive steps with tiny budgets; verified node count (14), total size (750), 7 files, 6 folders, symlink/FIFO skip counts, entries seen, elapsed timing, root/child/subtree totals and counts, deterministic size-desc/rel-asc child and file ordering, name/relative/full path helpers, empty file/folder handling, nested lookup, missing root and empty root errors, and repeat-safe finalization.
  - **Progressive scan:** 100 files in a folder with a 0 ms budget takes multiple steps and still produces 100 files / 100 bytes / sorted order.
  - **Delete tests:** recursive deletion of a directory containing files, a nested folder, a file symlink and a directory symlink pointing to an outside folder — verified symlinks removed as links, outside target preserved, sibling folder preserved, returned file/dir counts; single-file deletion; refusal of empty, `.`, `..`, absolute and missing targets with the folder left intact; NULL root refusal. Printed `DU ENGINE TESTS PASS`.
  - **Cap tests** (compiled with `DU_MAX_NODES=4`, `DU_MAX_DEPTH=1`): node-cap scan stops at exactly 4 nodes with partial totals and `truncated=1`; depth-cap scan keeps `d1/ok.txt` and root file but omits `d1/d2` and its file with partial size 12 and `truncated=1`. Printed `DU CAP TESTS PASS`.
  - **ASan/UBSan:** both suites ran under `-fsanitize=address,undefined` (leak detection disabled because the environment blocks ptrace) with no diagnostics.
- **Synthetic WSLg GUI sessions** (raw-X11 input, `PRETTY_TEST_SYNTHETIC_ONLY=1`; temp copy of `examples/sample`):
  - **flow:** keyboard navigation selects `build`, `Enter` drills in, `Down` picks `output.bin`, `3` switches to Largest, `Enter` reveals it back in Treemap; `Delete` + `Esc` cancels without removing the file; `Delete` + `Enter` removes `output.bin` while `build/cache.pak` remains; `Backspace` goes to root with `build` selected; `Delete` + `Enter` removes the whole `build` folder while `assets/poster.png` remains; `3` + `End` selects and deletes `empty.txt` while `README.md` remains; `2`/`1` view switches, `F5` and `Ctrl+R` rescans, `Ctrl+O` opens and `Esc` cancels the folder picker, mouse wheel scrolling and clean quit all succeed.
  - **sunburst_mouse:** double-clicking the largest inner arc's mid-radius point enters `build`; `Down`, `Delete`, `Enter` removes `build/output.bin` while `cache.pak` and unrelated folders remain; switching views, `Backspace`, quit.
  - **treemap_mouse:** double-clicking the big left treemap block enters `build`; same child delete confirmation checks; quit.
  - **largest_mouse:** clicking the first row (`output.bin`) and pressing `Enter` reveals its folder in Treemap; `Delete` + `Enter` deletes only that file; quit.
- **Native Windows:** `build.ps1` built `dupretty.exe` (9 sources, 1.10 MB); `--version` prints `dupretty 1.0`; native renders of treemap light, sunburst dark and largest were generated and inspected; `run.ps1` launched a real native window titled `dupretty — sample` and closed cleanly; bad `--view`/`--width` exit 2 and a missing folder exits 1 with specific messages.
- **Native Windows console harness:** `du_native_test` scans a `F:` fixture (nested files/dirs), checks 4 files, 3 folders, 475 bytes, largest-file ordering and path building, deletes a nested folder recursively with counts, verifies siblings survive and root deletion is refused. Printed `NATIVE DUPRETTY ENGINE PASS`.
- **Linux ELF:** `build.ps1 -Target linux` built `dupretty` (436 KB) via AndoC and the sysroot; version and a treemap render were verified; all synthetic GUI sessions used the Linux gcc build.
- **ASan/UBSan app renders:** treemap, dark sunburst, largest, empty folder, and minimum-size (940×620) renders ran under `-fsanitize=address,undefined` with no diagnostics.
- **Strict compile:** `gcc -std=c11 -O2 -Wall -Wextra` builds all app/shared units without warnings.
- **Scripts:** `bash -n` passes for `build.sh`/`run.sh`; `run.ps1 -Wsl -Wait -Render` rendered a dark sunburst PNG successfully.

## Known limitations

- No allocated-block/du report, volume/free-space view, mount list, or system-wide `df`; no filters/search, multi-selection, batch deletion, move/rename/copy, or open-in-other-app actions.
- No auto-refresh/watchers, persistence of settings, trash/recycle bin, rollback on partial recursive delete, or delete from the CLI.
- Visualizations cap/group children; zero-byte files and empty folders are invisible in Treemap/Sunburst (present in counts and Largest for files). Hard links count per path; symlinks/non-regular entries are skipped.
- Scanning runs in UI-thread slices (about 12 ms per tick); a filesystem call that itself blocks (slow network mount) still blocks that slice, and total scan time can be long for 100k nodes. The 100k node/depth 32 caps mark results partial.
- No high-DPI scaling or partial redraws; sunburst redraws by rasterizing its bounding box each frame.

## Building

### Requirements

- Windows 10/11 x86_64 for the native build (no WSL, X server or sysroot needed). For the optional Linux ELF: x86_64 Linux/WSLg.
- AndoC: the vendored Windows build at [`../vendor/andoc/`](../vendor/andoc/README.md), legacy local placements, or a native `andoc` on `PATH` for `build.sh` / `-Target linux`. Override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `DUPRETTY_ANDOC`.
- A Linux sysroot only for `-Target linux` / `build.sh` (`.sysroot/` in this folder, `../.sysroot/`, `-Sysroot`, or `PRETTY_SYSROOT` / `ANDOC_SYSROOT` / `DUPRETTY_SYSROOT`).
- Fonts as described under *Runtime requirements*. No additional libraries are needed.

### Build scripts

```powershell
.\build.ps1                 # native Windows: one AndoC invocation -> .\dupretty.exe
.\build.ps1 -Clean          # remove build/ and the old .exe first
.\build.ps1 -Console        # console subsystem (for debugging)
.\build.ps1 -Target linux   # optional Linux ELF -> .\dupretty
.\build.ps1 -Andoc C:\tools\andoc\andoc.exe -Sysroot C:\tools\andoc-sysroot
```

`build.ps1` defaults to `--target=x86_64-windows-posix` with `-O2 -std=c11 -mwindows -I src -I ../shared/prettyui/src -I ../shared/prettyui/third_party -I ../shared/prettycore/src ... -lm`, linking BP and BX into one self-contained PE. The `-Target linux` flow compiles app and shared units separately with `--sysroot`, then links with `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` and `-nostdlib`.

`build.sh` defaults to the Linux ELF using a native `andoc` when present, otherwise it delegates to `build.ps1` via PowerShell interop; `./build.sh windows` cross-compiles `dupretty.exe`. `run.ps1` launches the native `.exe`; `-Wsl` launches the Linux ELF in WSLg. `run.sh` is the WSL/Linux launcher and defaults to `--view treemap examples/sample` when given no arguments. `run.ps1` accepts `-Folder`, `-View`, `-Theme`, `-Render`, `-Width`, `-Height`.

## Project layout

```text
dupretty/
├── build.ps1 / build.sh         compile with AndoC (native Windows default; Linux optional)
├── run.ps1 / run.sh             launch helpers (native Windows default; -Wsl for Linux ELF)
├── src/
│   ├── du.h / du.c              progressive folder scanner, usage tree and safe recursive delete
│   ├── app.h                    state, view geometry records, layout and declarations
│   ├── draw.c                   treemap, sunburst rasterizer, largest list, inspector, toolbar/path bar
│   └── app.c                    layout/geometry, scan lifecycle, navigation, delete flow, input, CLI
├── examples/
│   └── sample/                  generated sample tree: 22 files, 7 folders, 1.60 MB
│       ├── src/ include/ docs/ assets/ data/ logs/ build/
│       └── README.md LICENSE empty.txt
├── docs/
│   ├── screenshot-treemap.png   light treemap view
│   ├── screenshot-sunburst.png  dark sunburst view
│   └── screenshot-largest.png   light largest-files view
├── LICENSE                      Apache License 2.0, plus the "Compiled with AndoC" credit
├── NOTICE                       attribution
└── README.md
```

Generated locally and ignored by git: `dupretty`, `dupretty.exe`, `build/`, `.sysroot/`.

The `examples/sample` files contain synthetic, repetitive content chosen only to produce realistic file sizes and category mixes; they are not meant to be opened as real source/media files.

## License & third-party

Copyright 2026 balrogbob. The source, documentation and bundled assets in this project are licensed under the **Apache License, Version 2.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).

- [`stb_truetype.h`](../shared/prettyui/third_party/stb_truetype.h), [`stb_image.h`](../shared/prettyui/third_party/stb_image.h) and [`stb_image_write.h`](../shared/prettyui/third_party/stb_image_write.h) are Sean Barrett / stb contributors' public-domain / MIT dual-licensed headers (see [`../shared/prettyui/third_party/LICENSE`](../shared/prettyui/third_party/LICENSE)). dupretty itself does not decode images; the shared `prettyui` build links the stb headers.
- dupretty's progressive scanner, usage tree, squarify treemap, sunburst rasterizer, largest-file list, Inspector, safe delete and UI are original Apache-2.0 code written for prettysuite; no disk-usage, treemap, archive or GUI-toolkit library is linked.
- The generated sample in `examples/sample/` was created for this project and is covered by the project's Apache-2.0 license.
- **AndoC** ([github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC)) is the compiler, assembler and linker used to build and run-compile projects. prettysuite vendors a pinned AndoC 0.1.0 Windows build with BP/BX at [`../vendor/andoc/`](../vendor/andoc/README.md); it is distributed under the AndoC License, version 1.0 (source-available; see `vendor/andoc/LICENSE`), not under dupretty's Apache-2.0 license. dupretty is **Compiled with AndoC**, as required by that license's credit condition.
- Fonts are loaded at runtime from the Windows system Fonts folder on native Windows, or Ubuntu/DejaVu system packages on Linux; no font files are redistributed.
