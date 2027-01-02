# prettyui

Shared UI stack for prettysuite apps: a software RGBA canvas, TrueType text,
raw X11 client with clipboard, shared themes, and a small app shell with
top/status bars, theme switching and reusable modals.

```text
shared/prettyui/
├── src/
│   ├── font.h/.c      font discovery + fallback chains + stb_truetype rasterizer + glyph cache
│   ├── gfx.h/.c       RGBA canvas primitives (rounded rects, shadows, glows, lines, images, text)
│   ├── theme.h        THEME_LIGHT / THEME_DARK palettes
│   ├── x11.h/.c       raw X11 protocol client: window, events, PutImage, clipboard, WM_CLASS
│   ├── pui.h          app shell + agent-facing modal/drawing API
│   ├── pui.c          window lifecycle, event loop, background cache, top/status bars, buttons
│   ├── pui_modal.c    prompt, confirm and file/folder picker modals
│   └── pui_internal.h shared private state between pui.c and pui_modal.c
└── third_party/       stb_truetype.h, stb_image.h, stb_image_write.h + LICENSE
```

## Using the low-level modules

`font.*`, `gfx.*`, `x11.*` and `theme.h` are used by mdpretty, editpretty,
shrinkpretty, paintpretty, filepretty, diffpretty, hexpretty, searchpretty,
dupretty, tablepretty, checksumpretty, logpretty, toppretty, sedpretty,
jsonpretty, datepretty, bcpretty, netpretty, prettyhub, docpretty and
slidepretty. paintpretty was the first app built on the full shell (`pui.c`,
`pui_modal.c`) together with `prettycore`'s `pc.c`; filepretty, diffpretty,
hexpretty, searchpretty, dupretty, tablepretty, checksumpretty, logpretty,
toppretty, sedpretty, jsonpretty, datepretty, bcpretty, netpretty, prettyhub,
docpretty and slidepretty follow the same recipe (and use `stb_image.h` for
raster previews where needed). Compile the needed shared units alongside the
app and pass:

```text
-I shared/prettyui/src -I shared/prettyui/third_party
```

Fonts are searched in the system Ubuntu/DejaVu directories first and fall back
to Segoe UI / Consolas / Georgia in the Windows Fonts folder on native Windows.
Call `x11_set_wm_class("appname")` before `x11_open(...)`.

## Using the app shell (`pui`)

A new app fills a `PuiSpec` with its name, brand glyph, default size and
callbacks (`on_draw`, `on_key`, `on_click`, `on_release`, `on_move`, `on_wheel`,
`on_resize`, `on_tick`, `on_button`, `on_close`, `on_cleanup`), then:

```c
PuiApp app;
pui_app_init(&app, &spec);                  // allocates canvas, calls on_resize
pui_add_button(&app, ID_OPEN, "Open", "Ctrl+O", PUI_BTN_NORMAL);
pui_set_chip(&app, "notes.txt");
pui_set_status_right(&app, "12 items");
if (render_path) pui_render_png(&app, render_path);
else pui_run(&app);
pui_app_shutdown(&app);
```

The shell draws the background (cached per size/theme), calls `on_draw` for the
content area (`content_x/y/w/h`), then paints the top bar (brand tile, chip,
buttons, hideable keyboard pills, theme toggle) and status bar. `F2` / `Ctrl+T`
and the theme button toggle light/dark palettes. Set `spec.f2_edit = 1` to keep
`F2` for the app's `on_key` (tablepretty's spreadsheet face uses it for cell
editing); `Ctrl+T` and the theme button still toggle the theme.

### Modals

- `pui_prompt_open(a, title, initial, hint, fn)` — single-line text prompt with
  UTF-8 editing, cursor movement, clipboard paste (`Ctrl+V`), Enter/Esc. `fn`
  receives the submitted text.
- `pui_confirm_open(a, title, message, confirm_label, danger, fn)` — message
  dialog with Cancel/Confirm buttons; Enter/Esc and mouse clicks work. `fn`
  receives 1 for confirm and 0 for cancel.
- `pui_picker_open(a, title, start_dir, mode, filter_exts, fn)` — directory
  browser with keyboard/mouse navigation, double-click activation, multi-marking
  (`Space`, `PUI_PICK_MULTI`), filtered file lists, folder selection
  (`PUI_PICK_DIR`, "Use this folder"), and a close button. `fn` receives a
  temporary array of full paths to copy/open before returning.

Only one modal is active at a time; callbacks run after the modal closes and may
open another. Drawing helpers (`pui_draw_text_fit`, `pui_draw_text_tail`,
`pui_draw_text_right`, `pui_centered_baseline`, `pui_draw_card`,
`pui_draw_scrim`, colour helpers) are exposed in `pui.h`.

## Dependencies

Compile `pui.c` and `pui_modal.c` with `pc.c` from
[`../prettycore`](../prettycore/README.md), plus `font.c`, `gfx.c`, `x11.c` and
`-I shared/prettyui/third_party`. No GUI toolkit, no libX11, no zlib.

## Test hook

When `PRETTY_TEST_SYNTHETIC_ONLY=1`, the `pui` event loop ignores keyboard,
mouse and leave events that did not come from another X client's `SendEvent`.
This lets automated X11 drivers exercise a live window without stray physical
input contaminating the session.

## Planned library work

High-DPI scaling, rectangle-based partial presentation (damage tracking) and
X11 clipboard `INCR` transfers are tracked in the root `ROADMAP.md`. They belong
in `gfx`/`font`/`x11`/`pui` so every app inherits them.

## Motion-event coalescing and responsiveness

`pui_run` keeps all motion callbacks but draws at most once per drained motion
burst. On a MotionNotify it invokes `handle_motion` for that sample, then drains
immediately available queued motion packets with zero-timeout `x11_poll` calls,
invoking `handle_motion` for each so freehand painting and drag gestures still
receive every point. The first non-motion event is retained in a one-slot
pending variable and processed on the next iteration; exposure/error flags are
preserved. The loop then reaches its normal single `pui_draw_frame` /
`x11_present` pass for the accumulated dirty state.

This prevents high-polling mice (or BX's startup mouse-motion burst when a
window appears under the pointer) from forcing hundreds of full-window software
redraws: previously every MotionNotify set dirty and each main-loop iteration
rendered and presented before polling again, pegging one core and making the
native apps appear frozen until the queued events drained. Verified after
rebuilding all native GUI executables: prettyhub startup fell from continuous
100% CPU to ~0.2 CPU-seconds total and 0 ms during a later one-second idle
sample; its native Close button exits cleanly (no Task Manager kill needed).
All 21 native GUI apps launched and sampled idle with no continuous full-core
spin (bcpretty/checksumpretty/some search/sed/slide apps show only modest
timer/tick work of roughly 30-550 ms per one-second sample while idle).
