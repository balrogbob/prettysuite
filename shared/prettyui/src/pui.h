/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pui.h - shared app shell, widgets and modals for prettysuite apps.
 *
 * PuiApp owns the window, rendering funnel, top bar, status bar and a small set
 * of reusable modals (single-line prompt, confirm, file/folder picker).  An app
 * supplies callbacks and draws its own content in the area described by
 * content_x/content_y/content_w/content_h.
 *
 * Coordinates passed to app callbacks are window coordinates (the same ones
 * x11_poll reports).  The framework draws background, then calls on_draw, then
 * paints top/status bars and any open modal over the top.
 */
#ifndef PRETTYUI_PUI_H
#define PRETTYUI_PUI_H

#include "font.h"
#include "gfx.h"
#include "theme.h"
#include "x11.h"

#include <stddef.h>
#include <stdint.h>

#define PUI_TOPBAR_H 62.0f
#define PUI_STATUSBAR_H 28.0f
#define PUI_MAX_BUTTONS 10

typedef struct PuiApp PuiApp;

typedef struct {
    float x, y, w, h;
} PuiRect;

enum { PUI_BTN_NORMAL = 0, PUI_BTN_PRIMARY = 1 };
enum { PUI_PICK_OPEN = 0, PUI_PICK_DIR = 1, PUI_PICK_MULTI = 2 };

typedef struct {
    int id;
    char label[48];
    char shortcut[24];
    int style;
    int visible;
    PuiRect rect;
} PuiButton;

typedef void (*PuiDrawFn)(PuiApp *a);
typedef void (*PuiKeyFn)(PuiApp *a, unsigned int keysym, unsigned int state);
typedef void (*PuiClickFn)(PuiApp *a, int x, int y, int button);
typedef void (*PuiReleaseFn)(PuiApp *a, int x, int y, int button);
typedef void (*PuiMoveFn)(PuiApp *a, int x, int y);
typedef void (*PuiWheelFn)(PuiApp *a, int x, int y, int delta, unsigned int state);
typedef void (*PuiResizeFn)(PuiApp *a);
typedef void (*PuiTickFn)(PuiApp *a);
typedef int (*PuiCloseFn)(PuiApp *a);
typedef void (*PuiButtonFn)(PuiApp *a, int id);
typedef void (*PuiCleanupFn)(PuiApp *a);

typedef void (*PuiPromptFn)(PuiApp *a, const char *text);
typedef void (*PuiConfirmFn)(PuiApp *a, int yes);
/* Receives a temporary array of full paths / marked file paths.  Copy a path
 * (pc_strdup or open the file) inside the callback; the array and strings are
 * released when the callback returns. */
typedef void (*PuiPickFn)(PuiApp *a, char **paths, int count);

typedef struct {
    const char *name;          /* brand/executable name, e.g. "filepretty" */
    const char *brand_glyph;   /* 1-2 glyphs for the brand tile, e.g. "fi" */
    int width, height;         /* initial window size; also offscreen render size */
    int min_width, min_height;
    int dark;                  /* start in the dark theme */
    int tick_ms;               /* 0: no periodic tick; else poll timeout for on_tick */
    void *user;                /* app context (copied to PuiApp.user) */
    PuiDrawFn on_draw;         /* draw content only */
    PuiKeyFn on_key;           /* return void; mark_dirty if needed */
    PuiClickFn on_click;
    PuiReleaseFn on_release;
    PuiMoveFn on_move;
    PuiWheelFn on_wheel;
    PuiResizeFn on_resize;
    PuiTickFn on_tick;
    PuiCloseFn on_close;       /* optional: return 1 to keep the window open */
    PuiButtonFn on_button;
    PuiCleanupFn on_cleanup;
    int f2_edit;               /* 1: deliver F2 to on_key (theme toggle stays Ctrl+T/button) */
} PuiSpec;

struct PuiApp {
    PuiSpec spec;
    Canvas canvas;
    const Theme *th;
    int dark;
    int w, h;
    int window_open;
    int running;
    int dirty;
    int mouse_x, mouse_y;
    int mouse_inside;
    int content_x, content_y, content_w, content_h;
    char brand[24];
    char brand_glyph[8];
    char window_title[256];
    char chip[300];
    char status[256];
    char status_right[200];
    double status_until;
    PuiButton buttons[PUI_MAX_BUTTONS];
    int nbuttons;
    int button_hover;          /* id or -1 */
    int button_down;           /* id or -1 */
    void *user;
    int exit_code;
    int argc;
    char **argv;
    void *priv;                /* modal/background private state */
};

/* Create the app state, allocate the canvas and call on_resize once.
 * Returns 0 on success, -1 on failure. */
int pui_app_init(PuiApp *a, const PuiSpec *spec);
void pui_app_shutdown(PuiApp *a);

/* Open the window and run until closed.  Returns the process exit code. */
int pui_run(PuiApp *a);

/* Draw one frame into an offscreen canvas and write a PNG.  No window or X
 * server is needed.  Returns 0 on success. */
int pui_render_png(PuiApp *a, const char *path);

/* Render one frame into a->canvas (without presenting).  Mostly for tests. */
void pui_draw_frame(PuiApp *a);

/* Mark the window for redraw. */
void pui_mark_dirty(PuiApp *a);
void pui_toggle_theme(PuiApp *a);
void pui_close(PuiApp *a);
double pui_now_ms(void);

/* Top bar / status / buttons. */
void pui_set_title(PuiApp *a, const char *fmt, ...);
void pui_set_chip(PuiApp *a, const char *fmt, ...);
void pui_clear_chip(PuiApp *a);
void pui_set_status(PuiApp *a, double seconds, const char *fmt, ...);
void pui_set_status_right(PuiApp *a, const char *fmt, ...);
int pui_add_button(PuiApp *a, int id, const char *label, const char *shortcut, int style);
void pui_set_button_visible(PuiApp *a, int id, int visible);
void pui_set_button_label(PuiApp *a, int id, const char *label);
void pui_set_button_shortcut(PuiApp *a, int id, const char *shortcut);
int pui_button_hover(PuiApp *a); /* id of button under the mouse, or -1 */

/* Modals.  Callbacks run after the modal has been dismissed and may open a new
 * modal.  pui_modal_active() is true while any modal is up. */
void pui_prompt_open(PuiApp *a, const char *title, const char *initial,
                     const char *hint, PuiPromptFn fn);
void pui_confirm_open(PuiApp *a, const char *title, const char *message,
                      const char *confirm_label, int danger, PuiConfirmFn fn);
void pui_picker_open(PuiApp *a, const char *title, const char *start_dir,
                     int mode, const char *filter_exts, PuiPickFn fn);
int pui_modal_active(PuiApp *a);
void pui_modal_cancel(PuiApp *a);

/* Drawing helpers useful to app content.  Colors are 0xRRGGBB. */
float pui_centered_baseline(FontFace face, int px, float cy);
float pui_draw_text_fit(Canvas *c, FontFace face, int px, float x, float baseline,
                        float max_w, uint32_t color, float alpha, float tracking,
                        const char *s, size_t len);
float pui_draw_text_right(Canvas *c, FontFace face, int px, float right,
                          float baseline, uint32_t color, float alpha,
                          float tracking, const char *s, size_t len);
float pui_draw_text_tail(Canvas *c, FontFace face, int px, float x, float baseline,
                         float max_w, uint32_t color, float alpha, const char *s);
void pui_draw_scrim(Canvas *c, const Theme *th, float w, float h);
void pui_draw_card(Canvas *c, const Theme *th, float x, float y, float w, float h,
                   float radius, int shadow);
uint32_t pui_color_ok(const Theme *th);
uint32_t pui_color_error(const Theme *th);
uint32_t pui_color_warn(const Theme *th);

#endif /* PRETTYUI_PUI_H */
