# paintpretty

**A small paint program with real transparency and animated GIF frames.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, our own renderer and raw X11, and a from-scratch GIF codec on top of the shared `prettyui`/`prettycore` libraries.

![paintpretty editing a sunset illustration](docs/screenshot-paint.png)

<p align="center"><em>Light theme: a transparent rounded-corner PNG open in the editor, with checkerboard alpha and the frame strip below.</em></p>

![paintpretty with an animated, transparent GIF and its frame strip](docs/screenshot-animation.png)

<p align="center"><em>The same editor with <code>examples/bounce.gif</code>: six transparent frames, a thumbnail strip, playback and onion-skin controls.</em></p>

![paintpretty in the dark theme](docs/screenshot-dark.png)

## Highlights

- **Paint on an RGBA canvas.** Pencil, round brush with size, eraser, flood fill, eyedropper, line, rectangle, ellipse (outline or filled), one-line text, rectangular selection, move selection, and crop. Undo/redo covers strokes, fills, text, selection edits, frame operations, delays, crops, resizes, rotations and flips.
- **Transparency you can see and export.** The viewport shows a checkerboard wherever the image is transparent. Brushes and fills write opaque colour by default, the eraser clears to alpha 0, text blends coverage against the existing pixels, and PNG saving writes straight RGBA. The toolbar **Flatten** toggle composites over white for opaque PNG/GIF exports.
- **Animated GIFs end to end.** Load a GIF, edit or duplicate its frames, reorder them, change per-frame delay, toggle onion skin, play/pause the animation, and save the whole animation back to GIF. Loop count and delays are preserved. Transparency, disposal methods (0–3), local/global palettes, interlace and NETSCAPE loop extensions are parsed on import; the encoder uses a median-cut palette (up to 255 colours plus transparency), LZW and sub-blocks, with delay/loop output and disposal 2 for full-frame animation.
- **No image library required for GIF.** `gif.c` is original Apache-2.0 code. PNG, JPEG, BMP, TGA and the other stb-supported inputs go through the vendored `stb_image.h`; PNG writing uses `stb_image_write.h`; JPEG/GIF/etc. files opened from disk are decoded to RGBA in memory.
- **Workable canvas view.** Fit, 100%, zoom in/out, wheel zoom anchored under the pointer, middle-button drag pan, nearest-neighbour presentation, and a live status readout with zoom, dimensions, cursor image coordinates and frame number.
- **The suite's shell and themes.** `pui` supplies the brand bar, status bar, light/dark themes (F2, Ctrl+T or the moon/sun button), and the shared prompt/confirm/file-picker modals. No WSL dependency in the native Windows build.
- **Tiny stack.** Only `libc` and `libm` are linked. Fonts are loaded from the system (Ubuntu/DejaVu on Linux/WSL, Segoe UI/Consolas/Georgia or Arial/Courier/Times on native Windows); no font files are redistributed.

| Tools and frame strip | Open image with transparency |
| :---: | :---: |
| ![bounce.gif with six frames](docs/screenshot-animation.png) | ![rounded transparent corners over checkerboard](docs/screenshot-paint.png) |

## Quick start

This is the `paintpretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\paintpretty
.\build.ps1                       # native Windows build -> .\paintpretty.exe
.\run.ps1                         # blank 800x600 transparent canvas
.\run.ps1 -File examples\sunset.png
.\run.ps1 -File examples\bounce.gif
```

The optional Linux/WSL build:

```bash
cd prettysuite/paintpretty
./build.sh
./run.sh examples/bounce.gif
```

Offscreen rendering needs no display and is handy for docs and regression checks:

```powershell
.\paintpretty.exe --render out.png --theme dark examples\sunset.png
```

On Linux/WSL use `./paintpretty --render out.png ...`.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `paintpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX provides the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links `libc.so.6` and `libm.so.6` only; `build.sh` / `-Target linux` uses a prepared sysroot (see below).
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed to build. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `PAINTPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`; `scripts/make-sysroot.sh` (from the suite) can create one.

## Using paintpretty

### Tools

| Tool | Key | Behaviour |
| :--- | :---: | :--- |
| Pencil | `P` | 1 px freehand stroke in the foreground colour |
| Brush | `B` | Round stamp with the current **Size** (1–64 px) |
| Eraser | `E` | Round stamp that clears pixels to fully transparent |
| Fill | `G` | Flood-fills a contiguous colour/transparent region with the foreground colour |
| Pick | `I` | Eyedropper: picks an opaque pixel into the foreground colour (transparent pixels are reported, not picked) |
| Line | `L` | Straight line; thickness follows Size |
| Rect | `R` | Rectangle outline, or filled when **Fill** is active |
| Ellipse | `O` | Ellipse outline, or filled when **Fill** is active |
| Text | `T` | Click the canvas and type one line; font size follows Size (12–72 px) |
| Select | `S` | Drag a rectangular selection; a click outside the image clears it |
| Move | `M` | Click inside a selection and drag to move its pixels; `Esc` restores the original position |
| Crop | `C` | Drag the crop rectangle; on release the image is cropped to it |

Toolbar controls: foreground/background swatches (click to type a hex colour, e.g. `#E0683C` or `#f80`), **Swap**, twelve palette swatches (left-click sets foreground, right-click sets background), **Size -/+**, **Fill** (shape fill toggle), **Flatten** (opaque export), **Undo/Redo**, then **Fit / 100% / - / +** and **Flip H / Flip V / Rotate 90 / Resize...**.

- **Keyboard:** `[` and `]` change Size; `X` swaps colours; `F` fits, `1` is 100%, `-`/`=` zoom; `Ctrl+R` opens Resize (enter `WxH`, or just `W` / `Wx` to keep the aspect ratio); `Ctrl+Z` undo, `Ctrl+Y` or `Ctrl+Shift+Z` redo; `Ctrl+A` select all; `Ctrl+C` / `Ctrl+X` / `Ctrl+V` copy/cut/paste the rectangular selection through paintpretty's internal clipboard; `Delete`/`Backspace` clears selected pixels; `Esc` cancels a drag or clears a selection. `Space` plays/pauses; `,` and `.` step frames.
- **Mouse:** left drag draws/drags; middle drag pans; wheel over the canvas zooms around the pointer; wheel over the frame strip scrolls thumbnails. Right-click only sets the background from a palette swatch.
- **Status bar:** transient messages on the left, plus persistent zoom, `WxH`, cursor image coordinates and `frame n/N` on the right.

### Frames and animation

The strip at the bottom lists frame thumbnails and has **Add** (blank transparent frame after the current one), **Dup** (duplicate current frame and delay), **Del**, **Delay** (milliseconds, 10–655350; saved as GIF centiseconds), **Move< / Move>** (reorder current frame one slot), **Prev / Next**, **Play / Stop**, and **Onion** (ghost the previous frame while editing/stepping, not while playing). Click a thumbnail to select it. The current frame is highlighted; during playback the displayed frame is highlighted.

New files start as a single transparent frame. Opening a multi-frame GIF loads all frames with their delays and loop count; opening a static image creates one frame. `Play` loops through the frames using their delays for preview. Frame operations are undoable as document snapshots; painting and erasing are undoable as per-frame pixel snapshots. History holds up to 24 undo and 24 redo states.

### Files

- **New (`Ctrl+N`)**: prompts for `WxH`; creates a transparent canvas. If the current document is dirty, a **Discard unsaved changes?** dialog appears first.
- **Open (`Ctrl+O`)**: the shared file picker, starting beside the current file or in the working directory. Supported inputs: PNG, GIF (including animated), JPEG, BMP, TGA, PSD, HDR, PNM and other stb_image formats. Decoding is all-or-nothing: on error the current image stays.
- **Save (`Ctrl+S`)**: saves directly when the current path ends in `.png` or `.gif`; otherwise opens the Save As prompt. **Ctrl+Shift+S** always opens it. A bare name gets `.png` appended.
- **PNG** saves the current frame as 8-bit RGBA, or flattened over white with **Flatten**. **GIF** saves all frames with their delays and loop count, quantised to at most 255 colours plus transparency. GIFs are read and written in full; JPEG output is not offered.
- **Unsaved changes** are guarded for New, Open, quitting with `Ctrl+Q`, and window close. Saving/opening errors appear in a dialog.

## Architecture

| File | Role |
| :--- | :--- |
| `src/gif.h`, `src/gif.c` | From-scratch GIF87a/89a decoder and encoder: sub-block I/O, global/local colour tables, graphics-control extensions (delay, transparency index, disposal 0–3), NETSCAPE loop extension, interlace mapping, LZW decode/encode, median-cut + 5-bit-histogram palette quantisation, optional flatten-over-white. |
| `src/paintdoc.h`, `src/paintdoc.c` | RGBA document model: multi-frame array, per-frame delay, loop count; GIF/PNG/stb loading; atomic PNG/GIF saving (PNG through a `PcBuf` sink and `pc_write_file_atomic`); crop; nearest-neighbour scale; frame add/duplicate/delete/move; undo/redo snapshot stacks (pixel-level for painting, document-level for structural operations). |
| `src/paintops.h`, `src/paintops.c` | Pure pixel operations: straight-alpha source-over blending, round stamps, Bresenham lines, rectangles, filled/outlined ellipses, scanline flood fill with a dynamic seed stack, and font-glyph text stamping through shared `font_glyph`. |
| `src/paintapp.h`, `src/draw.c` | Shared app state, layout and all drawing: card, two toolbar rows, tool rail, viewport with checkerboard/zoom/pan/onion skin/selection/crop/cursor preview, frame strip thumbnails and button hover states. |
| `src/app.c` | Event handling and actions: tools, prompts (new size, resize, colour, text, delay), file open/save/picker flows, unsaved-change confirmations, undo/redo, frame strip and playback, keyboard shortcuts, CLI parsing, `--render`, and docs/version output. |
| `../shared/prettyui/src/` | Shared `font`, `gfx`, raw `x11`, `theme`, `pui` app shell and modal widgets; the app builds with `font,gfx,x11,pui,pui_modal`. |
| `../shared/prettycore/src/pc.c` | Shared `PcBuf`, path/file helpers, atomic writes, parsing and formatting. |

The application is compiled by the native Windows build in one AndoC invocation over 11 sources (`app.c draw.c gif.c paintdoc.c paintops.c` plus `font.c gfx.c x11.c pui.c pui_modal.c pc.c`). The optional Linux flow compiles each unit then links `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` with `-nostdlib`.

### Renderer and app details

- The canvas is always a whole RGBA frame; the viewport samples it with nearest-neighbour scaling into a themed checkerboard panel, clipping to the viewport rectangle. Transparency is visible immediately; onion skin blends the previous frame at 28% under the current one.
- Selection outlines and the crop marquee are dashed accent rectangles in image space transformed to screen space. Shape tools snapshot the current frame and restore it while dragging so line/rect/ellipse previews are live and undoable.
- Animated playback is driven by a 33 ms tick; frame advances consume the actual elapsed time against each frame's delay, so playback rate follows GIF centisecond delays independently of tick jitter.
- The viewport preview ring/crosshair follows the active brush diameter and tool. All toolbar/rail/frame buttons use shared theme tokens and hover/active/disabled states.
- Modals (prompts, colour entry, confirmations, file picker) are the shared `pui` widgets; while open they own all keyboard and mouse input.

## Testing performed

- **GIF codec (gcc, Linux):** encode/decode round trips for 3-frame animation with transparency and varied delays, loop count 0 and loop omitted, all-transparent frames, 256-colour noisy images that exercise LZW code-size growth, and a 160×100 alpha gradient quantised with a max channel error documented at 18/255. Disposal methods 0–3 and loop count 7 were validated by patching GCE disposal fields and checking the displayed composited frames after keep/clear/restore-previous transitions. Random fixtures were cross-checked against `stb_image`'s independent GIF decoder (pixels and alpha agree on opaque/transparent regions), and system static GIFs under `/usr/share/tcltk` decode with identical dimensions and pixels — including the interlaced `tai-ku.gif`. Malformed/truncated inputs are rejected. A 4×2 three-colour animation fixture was later round-tripped through the app's frame operations.
- **Document layer (gcc):** PNG RGBA round trip, flattened PNG pixels, PNG alpha preserved, GIF round trip with exact pixels, animated GIF save/load with frame counts/delays/loop, pixel undo/redo, document undo/redo for crop/scale/frame add/delete/move, and malformed/missing files leave the existing document untouched.
- **Pixel ops (gcc):** line/stamp coverage and colour, flood fill over transparent and bounded regions, rectangle/ellipse fill and outline, alpha blending over opaque pixels.
- **Live WSLg sessions driven by synthetic raw-X11 events** (shared `PRETTY_TEST_SYNTHETIC_ONLY=1` hook):
  - **Painting/files:** typed a `#ff0000` foreground colour in the colour prompt, dragged a red brush stroke, erased its middle with the eraser, saved PNG, undid and redid the eraser with Ctrl+Z/Ctrl+Y (verified by pixel inspection at each step), then used Ctrl+Shift+S to change `.png` to `.gif` and inspected the saved transparent indexed GIF.
  - **Frames:** started from a 4×2, 3-frame fixture (red/green/blue, delays 10/20/30 cs); clicked Next, Move<, Add, Del, selected the first thumbnail, Dup, changed the duplicate's delay to 250 ms through the Delay prompt, toggled Onion, ran Play/Stop, and saved. The written GIF contained `[green 20, green 25, red 10, blue 30]`, loop 0, all exact.
  - **Tools/geometry:** resized 800×600 to 64×48 via Ctrl+R, drew a line, rectangle outline and ellipse outline, added text through the Text prompt, bucket-filled the rectangle interior, saved; cropped to 48×40; clicked **Rotate 90** and **Flip H** on the toolbar; inspected PNG dimensions and remapped pixels after each step. All checks passed.
- **Native Windows:** `build.ps1` built `paintpretty.exe` (1.29 MB, 11 sources) with the vendored AndoC, `--version` works, and `--render` produced light/dark screenshots with Windows system fonts. The native executable is built with `STBI_NO_SIMD` because AndoC's bundled headers reject SIMD intrinsics. `pc_write_file_atomic` was exercised natively (overwriting an existing file and reading back the new content), and a native window launched via `Start-Process` reported the title `paintpretty — untitled` and closed cleanly. (The UI was exercised with synthetic events on the Linux/WSLg build; the app has no platform-specific code beyond the shared layers.)
- **ASan/UBSan:** the GIF codec tests, document-model tests, pixel-operation tests and offscreen renders (both themes, static and animated sources) ran under `-fsanitize=address,undefined` with leak detection disabled (the environment blocks ptrace) and reported no sanitizer diagnostics.
- **Strict compile:** `gcc -std=c11 -O2 -Wall -Wextra` builds all app and shared units cleanly, including the shared `pui_modal` truncation warning fix. The optional Linux ELF also links through AndoC with `STBI_NO_THREAD_LOCALS` (required because the sysroot does not provide `__tls_get_addr` to the direct linker path) and renders correctly.

## Known limitations

- **One image at a time**, no layers, no non-rectangular selections, no lasso/magic wand, no polygon tool, no gradients, no shapes other than line/rect/ellipse, and no transformations besides flip H/V, rotate 90°, crop and resize. Text is a single unstyled line placed at a click (size follows Brush Size); there is no text cursor editing after placement.
- **GIF output** is limited to 255 colours plus one transparent index, always full-frame with disposal 2; there is no dithering or per-frame local palette optimisation, and flattening replaces alpha before quantisation. PNG export is current-frame only (animations save as GIF). JPEG/WebP output is not implemented.
- **Editing loaded GIFs** flattens imported animation frames to full-canvas RGBA according to GIF disposal rules; resaving re-encodes them as full frames. Sub-frame optimisations and original palette order are not preserved.
- **Undo history** is capped at 24 entries and stores full-frame or whole-document copies, so very large images/animations make history memory-heavy (document limits: 8192 px per side, 16 megapixels, 512 frames, 256 MB total).
- **Clipboard** is internal to paintpretty; system clipboard selection integration is not wired into this app yet. Copy/paste works for rectangular selections within paintpretty, but not across apps.
- **High-DPI scaling and partial redraws** are not yet implemented in shared `prettyui`; at 200% Windows scaling the window will look small, and each frame is presented in full. These remain suite-wide roadmap items.
- **Input** is keyboard/mouse; no touch, tablet pressure, IME text composition or file drag-and-drop. The file picker and font stack are shared with the rest of prettysuite.

## Building

### Requirements

- Windows 10/11 x86_64 for the native build (no WSL, X server or sysroot needed). For the optional Linux ELF: x86_64 Linux/WSLg.
- AndoC: the vendored Windows build at [`../vendor/andoc/`](../vendor/andoc/README.md), legacy local placements, or a native `andoc` on `PATH` for `build.sh` / `-Target linux`. Override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `PAINTPRETTY_ANDOC`.
- A Linux sysroot only for `-Target linux` / `build.sh` (`.sysroot/` in this folder, `../.sysroot/`, `-Sysroot`, or `PRETTY_SYSROOT` / `ANDOC_SYSROOT` / `PAINTPRETTY_SYSROOT`).
- Fonts as described under *Runtime requirements*. `stb_truetype.h`, `stb_image.h` and `stb_image_write.h` are already sourced from `../shared/prettyui/third_party/`.
- No extra packages for the native build. WSLg or an X server is needed only to display the Linux build.

### Build scripts

```powershell
.\build.ps1                 # native Windows: one AndoC invocation -> .\paintpretty.exe
.\build.ps1 -Clean          # remove build/ and the old .exe first
.\build.ps1 -Console        # console subsystem (for debugging)
.\build.ps1 -Target linux   # optional Linux ELF -> .\paintpretty
.\build.ps1 -Andoc C:\tools\andoc\andoc.exe -Sysroot C:\tools\andoc-sysroot
```

`build.ps1` defaults to `--target=x86_64-windows-posix` with `-O2 -std=c11 -mwindows -I src -I ../shared/prettyui/src -I ../shared/prettyui/third_party -I ../shared/prettycore/src ... -lm`, linking BP and BX into one self-contained PE. The `-Target linux` flow compiles the app units and shared `font/gfx/x11/pui/pui_modal/pc` units separately with `--sysroot`, then links with `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` and `-nostdlib`.

`build.sh` defaults to the Linux ELF using a native `andoc` when present, otherwise it delegates to `build.ps1` via PowerShell interop. `./build.sh windows` cross-compiles `paintpretty.exe` the same way. `run.ps1` launches the native `.exe`; `-Wsl` launches the Linux ELF in WSLg; `run.sh` is the WSL/Linux launcher.

## Project layout

```text
paintpretty/
├── build.ps1 / build.sh         compile with AndoC (native Windows default; Linux optional)
├── run.ps1 / run.sh             launch helpers (native Windows default; -Wsl for Linux ELF)
├── src/
│   ├── app.c                    UI actions, input, prompts, CLI and main
│   ├── draw.c                   layout and drawing
│   ├── gif.c / gif.h            original GIF decoder/encoder
│   ├── paintdoc.c / paintdoc.h  RGBA document, image I/O, undo/redo
│   ├── paintops.c / paintops.h  pixel drawing primitives
│   └── paintapp.h               shared internal app state
├── examples/
│   ├── sunset.png               rounded transparent PNG illustration (480×320)
│   └── bounce.gif               bouncing-ball transparent animation (64×48, 6 frames)
├── docs/
│   ├── screenshot-paint.png     light theme with sunset.png
│   ├── screenshot-animation.png animation and frame strip with bounce.gif
│   └── screenshot-dark.png      dark theme with sunset.png
├── LICENSE                      Apache License 2.0, plus the "Compiled with AndoC" credit
├── NOTICE                       attribution
└── README.md
```

This folder is the `paintpretty/` project inside [prettysuite](../README.md). Its siblings are the mature viewers/editors (`mdpretty`, `editpretty`, `shrinkpretty`), the shared `../shared/` libraries, and the vendored AndoC under `../vendor/andoc/`.

Generated locally and ignored by git: `paintpretty`, `paintpretty.exe`, `build/`, `.sysroot/`.

## License & third-party

Copyright 2026 balrogbob. The source, documentation and bundled assets in this project are licensed under the **Apache License, Version 2.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).

- [`stb_truetype.h`](../shared/prettyui/third_party/stb_truetype.h), [`stb_image.h`](../shared/prettyui/third_party/stb_image.h) and [`stb_image_write.h`](../shared/prettyui/third_party/stb_image_write.h) are Sean Barrett / stb contributors' public-domain / MIT dual-licensed headers (see [`../shared/prettyui/third_party/LICENSE`](../shared/prettyui/third_party/LICENSE)).
- `gif.c`/`gif.h` and `paintdoc`/`paintops` are original Apache-2.0 code written for prettysuite; no GIF, PNG or image library is linked.
- **AndoC** ([github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC)) is the compiler, assembler and linker used to build and run-compile projects. prettysuite vendors a pinned AndoC 0.1.0 Windows build with BP/BX at [`../vendor/andoc/`](../vendor/andoc/README.md); it is distributed under the AndoC License, version 1.1 (source-available; see `vendor/andoc/LICENSE`), not under paintpretty's Apache-2.0 license. paintpretty is **Compiled with AndoC**, as required by that license's credit condition.
- Fonts are loaded at runtime from the Windows system Fonts folder on native Windows, or Ubuntu/DejaVu system packages on Linux; no font files are redistributed.
- `examples/sunset.png` and `examples/bounce.gif` were generated for prettysuite by original scripts and are covered by the project's Apache-2.0 license.
