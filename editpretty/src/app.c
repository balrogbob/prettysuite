/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - editpretty: a small code editor with syntax highlighting and an
 * AndoC build button, grown out of the mdpretty viewer. */
#define _GNU_SOURCE
#include "compiler.h"
#include "editor.h"
#include "font.h"
#include "gfx.h"
#include "highlight.h"
#include "layout.h"
#include "md.h"
#include "theme.h"
#include "x11.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#define TOPBAR_H 62.0f
#define STATUS_H 28.0f
#define CARD_RADIUS 16.0f
#define EDITOR_HEADER_H 38.0f
#define PANEL_HEADER_H 36.0f
#define SB_HIT_W 24.0f

#if defined(__ANDOC_WINDOWS__)
#define EDITPRETTY_WINDOWS_PATHS 1
#define EDITPRETTY_RUN_PREFIX ".\\"
#else
#define EDITPRETTY_WINDOWS_PATHS 0
#define EDITPRETTY_RUN_PREFIX "./"
#endif

static int ep_path_abs(const char *path) {
    if (!path || !path[0]) return 0;
#if EDITPRETTY_WINDOWS_PATHS
    if (path[0] == '/' || path[0] == '\\') return 1;
    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        path[1] == ':')
        return 1;
    return 0;
#else
    return path[0] == '/';
#endif
}

static const char *ep_path_sep(const char *path) {
    const char *s = strrchr(path, '/');
#if EDITPRETTY_WINDOWS_PATHS
    {
        const char *b = strrchr(path, '\\');
        if (b && (!s || b > s)) s = b;
    }
#endif
    return s;
}

static int ep_path_root(const char *path) {
#if EDITPRETTY_WINDOWS_PATHS
    if (strcmp(path, "/") == 0) return 1;
    if (path[0] && path[1] == ':' &&
        (path[2] == '\0' || (path[2] == '/' && path[3] == '\0')))
        return 1;
    return 0;
#else
    return strcmp(path, "/") == 0;
#endif
}

static void ep_path_slashes(char *path) {
#if EDITPRETTY_WINDOWS_PATHS
    for (char *q = path; *q; q++) if (*q == '\\') *q = '/';
#else
    (void)path;
#endif
}

static void ep_path_join(char *out, size_t cap, const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    int need_sep = dl > 0 && dir[dl - 1] != '/' && dir[dl - 1] != '\\';
    if (dl + (size_t)need_sep + nl + 1u > cap) {
        if (cap) out[0] = '\0';
        return;
    }
    memcpy(out, dir, dl);
    if (need_sep) out[dl++] = '/';
    memcpy(out + dl, name, nl + 1u);
}

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

enum {
    BTN_NONE = 0, BTN_OPEN, BTN_SAVE, BTN_COMPILE, BTN_TOGGLE_PREVIEW, BTN_THEME, BTN_COUNT
};
enum { PEND_NONE = 0, PEND_NEW, PEND_QUIT, PEND_OPEN_FILE };
enum { BUILD_NONE = 0, BUILD_OK, BUILD_FAIL, BUILD_INFO };

typedef struct { float x, y, w, h; } RectF;

typedef struct {
    char name[256];
    int is_dir;
    long size;
} PickerEntry;

typedef struct {
    int open;
    char dir[1024];
    PickerEntry *entries;
    int nentries, centries;
    int selected, scroll, hover;
    int rows;
    int msg;
} Picker;

typedef struct {
    int open;
    char text[1024];
    int len;
    int cursor;
    char error[320];
    int after_compile;
} SavePrompt;

typedef struct {
    int open;
    char headline[96];
} ConfirmPrompt;

typedef struct {
    Editor ed;
    int win_w, win_h;
    Theme th;
    Canvas canvas;
    Canvas bg_cache;
    int bg_valid;
    int window_open, running, dirty;

    /* preview mode (Markdown rendering, reusing mdpretty's engine) */
    int preview;
    MdDoc *pv_doc;
    Layout pv_layout;
    int pv_has_layout;
    float pv_scroll, pv_max_scroll, pv_zoom;
    float pv_card_x, pv_card_w, pv_card_y0;

    /* editor metrics */
    int fpx;
    float ed_cell_w, ed_line_h, ed_ascent, ed_descent;
    float ed_scroll_y, ed_scroll_x, ed_max_scroll_y, ed_max_scroll_x;
    float ex_x, ex_y, ex_w, ex_h;
    float ed_body_y, ed_body_h;
    float gutter_w;
    float ed_clip_x0, ed_clip_y0, ed_clip_x1, ed_clip_y1;
    float ed_text_x, ed_text_y, ed_text_w, ed_text_h;
    float ed_sb_x, ed_sb_y, ed_sb_w, ed_sb_h, ed_sb_track_y, ed_sb_track_h;

    /* build output panel */
    int panel_open;
    float panel_x, panel_y, panel_w, panel_h;
    float panel_body_y, panel_body_h;
    float panel_scroll, panel_max_scroll;
    int panel_lines;
    BuildResult build;
    int build_state;
    float build_seconds;
    char build_summary[512];
    char *console_text;
    size_t console_len;

    /* top bar */
    RectF btn[BTN_COUNT];
    int btn_hover;          /* BTN_* under the mouse */
    float chip_x, chip_y, chip_w, chip_h;
    int hover_panel_close;
    int hover_sb;           /* 0 none, 1 thumb, 2 track */
    int cursor_hand;

    /* pointer */
    int mouse_x, mouse_y, mouse_inside, mouse_down;
    int drag_text, drag_sb;
    float drag_off;

    /* modals */
    Picker picker;
    SavePrompt save;
    ConfirmPrompt confirm;
    int pending;            /* PEND_* */
    char pending_path[1024];

    /* status bar message */
    char msg[256];
    double msg_until;

    /* caret blink */
    int caret_visible;
    double caret_next;

    char last_title[384];
} App;

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int point_in(float px, float py, float x, float y, float w, float h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}

static float centered_baseline(FontFace face, int px, float center_y) {
    int asc = font_ascent(face, px);
    int desc = font_descent(face, px);
    return floorf(center_y + (float)(asc - desc) * 0.5f + 0.5f);
}

static int lower_cmp(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static uint32_t mix_rgb(uint32_t a, uint32_t b, float t) {
    return gfx_mix(a, b, t);
}

static void app_refresh_title(App *a) {
    char t[384];
    snprintf(t, sizeof(t), "editpretty \xE2\x80\x94 %s%s%s", a->ed.name[0] ? a->ed.name : "untitled.c",
             a->ed.dirty ? " *" : "", a->preview ? "  (preview)" : "");
    if (strcmp(t, a->last_title) == 0) return;
    snprintf(a->last_title, sizeof(a->last_title), "%s", t);
    if (a->window_open) x11_set_title(t);
}

static void app_reset_caret(App *a) {
    a->caret_visible = 1;
    a->caret_next = now_sec() + 0.53;
}

static void app_message_dur(App *a, double dur, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->msg, sizeof(a->msg), fmt, ap);
    va_end(ap);
    a->msg_until = now_sec() + dur;
    a->dirty = 1;
}

static void app_message(App *a, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->msg, sizeof(a->msg), fmt, ap);
    va_end(ap);
    a->msg_until = now_sec() + 2.6;
    a->dirty = 1;
}

static int any_modal(const App *a) {
    return a->picker.open || a->save.open || a->confirm.open;
}

/* ------------------------------------------------------------------ */
/* Editor colour palettes                                              */
/* ------------------------------------------------------------------ */

static const uint32_t HL_LIGHT[HC_COLOR_COUNT] = {
    /* TEXT */ 0x2B2620, /* COMMENT */ 0x9A8F80, /* KEYWORD */ 0xAE431F,
    /* STRING */ 0x3E7A49, /* NUMBER */ 0xAC601B, /* FUNC */ 0x2D5EA3,
    /* TYPE */ 0x8A5B0E, /* PUNCT */ 0x7B7062, /* TAG */ 0xAE3A4A,
    /* CONST */ 0x893F9B
};
static const uint32_t HL_DARK[HC_COLOR_COUNT] = {
    0xDCE3EE, 0x7E8DA5, 0xC792EA, 0xC3E88D, 0xF78C6C, 0x82AAFF,
    0xFFCB6B, 0x9AA6B8, 0xF07178, 0xF78C6C
};

static uint32_t hl_color(const Theme *th, uint8_t c) {
    if (c >= HC_COLOR_COUNT) c = HC_TEXT;
    return th->dark ? HL_DARK[c] : HL_LIGHT[c];
}

static uint32_t error_color(const Theme *th) { return th->dark ? 0xFF7A6B : 0xCB3A2E; }
static uint32_t success_color(const Theme *th) { return th->dark ? 0x6FD08A : 0x2F8B4F; }
static uint32_t warning_color(const Theme *th) { return th->dark ? 0xE7B85C : 0xA86A16; }

/* ------------------------------------------------------------------ */
/* Geometry                                                            */
/* ------------------------------------------------------------------ */

static int text_lines(const char *s) {
    if (!s || !s[0]) return 0;
    int n = 1;
    for (const char *p = s; *p; p++) if (*p == '\n') n++;
    if (s[0] && s[strlen(s) - 1] == '\n') n--;
    return n > 0 ? n : 1;
}

static void app_update_geom(App *a) {
    Editor *ed = &a->ed;
    float W = (float)a->win_w, H = (float)a->win_h;
    int fpx = clampi(a->fpx, 11, 24);
    float cell = font_glyph(FONT_MONO, fpx, 'M')->advance;
    if (cell <= 0.0f) cell = (float)fpx * 0.6f;
    a->ed_cell_w = cell;
    a->ed_line_h = floorf((float)fpx * 1.68f + 0.5f);
    a->ed_ascent = (float)font_ascent(FONT_MONO, fpx);
    a->ed_descent = (float)font_descent(FONT_MONO, fpx);

    /* ---- top bar buttons (laid out from the right edge) ---- */
    for (int i = 0; i < BTN_COUNT; i++) {
        a->btn[i].x = a->btn[i].y = a->btn[i].w = a->btn[i].h = 0.0f;
    }
    int labels = W >= 1000.0f;
    int show_toggle = (ed->lang == LANG_MARKDOWN) || a->preview;
    int show_compile = !a->preview;
    float right = W - 20.0f;
    float gap = labels ? 8.0f : 7.0f;
    float by = 13.0f, bh = 36.0f;
    a->btn[BTN_THEME].w = 36.0f; a->btn[BTN_THEME].h = bh;
    a->btn[BTN_THEME].x = right - 36.0f; a->btn[BTN_THEME].y = by;
    right = a->btn[BTN_THEME].x - gap;
    if (show_toggle) {
        float w = labels ? 96.0f : 40.0f;
        a->btn[BTN_TOGGLE_PREVIEW] = (RectF){ right - w, by, w, bh };
        right -= w + gap;
    }
    if (show_compile) {
        float w = labels ? (W >= 1120.0f ? 146.0f : 106.0f) : 40.0f;
        a->btn[BTN_COMPILE] = (RectF){ right - w, by, w, bh };
        right -= w + gap;
    }
    {
        float w = labels ? 86.0f : 40.0f;
        a->btn[BTN_SAVE] = (RectF){ right - w, by, w, bh };
        right -= w + gap;
    }
    {
        float w = labels ? 86.0f : 40.0f;
        a->btn[BTN_OPEN] = (RectF){ right - w, by, w, bh };
        right -= w;
    }
    float first_btn_x = right;

    /* file chip between brand and buttons */
    float brand_x = 22.0f + 34.0f + 10.0f;
    float brand_w = gfx_text_width(FONT_SANS_BOLD, 17, "editpretty", 10, -0.1f);
    float chip_x = brand_x + brand_w + 15.0f + 15.0f;
    const char *nm = ed->name[0] ? ed->name : "untitled.c";
    float tw = gfx_text_width(FONT_SANS_BOLD, 12, nm, strlen(nm), 0.0f);
    float desired = tw + 28.0f + 12.0f + 6.0f + (ed->dirty ? 14.0f : 0.0f);
    if (desired > 280.0f) desired = 280.0f;
    float avail = first_btn_x - 12.0f - chip_x;
    if (avail > 280.0f) avail = 280.0f;
    a->chip_x = chip_x;
    a->chip_y = 16.0f;
    a->chip_h = 30.0f;
    if (avail < 60.0f) a->chip_w = 0.0f;
    else a->chip_w = desired < avail ? desired : avail;

    /* ---- workspace and editor card ---- */
    float margin = W >= 900.0f ? 22.0f : (W >= 600.0f ? 16.0f : 10.0f);
    float top_pad = 14.0f, bottom_pad = 12.0f;
    float ws_top = TOPBAR_H + top_pad;
    float ws_bottom = H - STATUS_H - bottom_pad;
    float full_h = ws_bottom - ws_top;
    if (full_h < 80.0f) full_h = 80.0f;
    float x = margin, w = W - 2.0f * margin;
    if (w < 200.0f) { w = W - 16.0f; if (w < 160.0f) w = 160.0f; x = (W - w) * 0.5f; }

    if (a->panel_open) {
        float ph = full_h * 0.28f;
        if (ph < 118.0f) ph = 118.0f;
        if (ph > 188.0f) ph = 188.0f;
        if (full_h - ph - 10.0f < 120.0f) {
            ph = full_h - 130.0f;
            if (ph < 88.0f) ph = 88.0f;
        }
        float eh = full_h - ph - 10.0f;
        if (eh < 80.0f) eh = 80.0f;
        a->ex_x = x; a->ex_y = ws_top; a->ex_w = w; a->ex_h = eh;
        a->panel_x = x; a->panel_y = ws_top + eh + 10.0f; a->panel_w = w; a->panel_h = ph;
    } else {
        a->ex_x = x; a->ex_y = ws_top; a->ex_w = w; a->ex_h = full_h;
        a->panel_x = x; a->panel_y = ws_bottom; a->panel_w = w; a->panel_h = 0.0f;
    }

    int digits = 1, v = ed->nlines;
    while (v >= 10) { digits++; v /= 10; }
    if (digits < 2) digits = 2;
    float gw = 16.0f + (float)digits * cell + 14.0f;
    if (gw < 50.0f) gw = 50.0f;
    a->gutter_w = gw;
    a->ed_body_y = a->ex_y + EDITOR_HEADER_H;
    a->ed_body_h = a->ex_h - EDITOR_HEADER_H;
    if (a->ed_body_h < 30.0f) a->ed_body_h = 30.0f;
    a->ed_clip_x0 = a->ex_x + a->gutter_w + 1.0f;
    a->ed_clip_y0 = a->ed_body_y;
    a->ed_clip_x1 = a->ex_x + a->ex_w - 1.0f;
    a->ed_clip_y1 = a->ex_y + a->ex_h - 11.0f;
    a->ed_text_x = a->ed_clip_x0 + 11.0f;
    a->ed_text_y = a->ed_body_y + 8.0f;
    a->ed_text_w = a->ed_clip_x1 - 12.0f - a->ed_text_x;
    if (a->ed_text_w < 40.0f) a->ed_text_w = 40.0f;
    a->ed_text_h = a->ed_clip_y1 - 6.0f - a->ed_text_y;
    if (a->ed_text_h < 24.0f) a->ed_text_h = 24.0f;

    float total_h = (float)ed->nlines * a->ed_line_h;
    a->ed_max_scroll_y = total_h - a->ed_text_h;
    if (a->ed_max_scroll_y < 0.0f) a->ed_max_scroll_y = 0.0f;
    a->ed_max_scroll_x = (float)ed->max_cols * cell + cell * 2.0f - a->ed_text_w;
    if (a->ed_max_scroll_x < 0.0f) a->ed_max_scroll_x = 0.0f;
    a->ed_scroll_y = clampf(a->ed_scroll_y, 0.0f, a->ed_max_scroll_y);
    a->ed_scroll_x = clampf(a->ed_scroll_x, 0.0f, a->ed_max_scroll_x);

    a->ed_sb_x = a->ex_x + a->ex_w - 12.0f;
    a->ed_sb_w = 6.0f;
    a->ed_sb_track_y = a->ed_body_y + 8.0f;
    a->ed_sb_track_h = a->ed_body_h - 22.0f;
    if (a->ed_sb_track_h < 20.0f) a->ed_sb_track_h = 20.0f;
    if (a->ed_max_scroll_y > 0.5f) {
        float th = a->ed_sb_track_h * a->ed_text_h / (total_h > 1.0f ? total_h : 1.0f);
        if (th < 36.0f) th = 36.0f;
        if (th > a->ed_sb_track_h) th = a->ed_sb_track_h;
        a->ed_sb_h = th;
        a->ed_sb_y = a->ed_sb_track_y + (a->ed_sb_track_h - th) * (a->ed_scroll_y / a->ed_max_scroll_y);
    } else {
        a->ed_sb_h = 0.0f;
        a->ed_sb_y = a->ed_sb_track_y;
    }

    /* ---- build panel ---- */
    a->panel_body_y = a->panel_y + PANEL_HEADER_H;
    a->panel_body_h = a->panel_h - PANEL_HEADER_H;
    if (a->panel_body_h < 10.0f) a->panel_body_h = 10.0f;
    a->panel_lines = text_lines(a->console_text);
    a->panel_max_scroll = (float)a->panel_lines * 19.0f + 10.0f - a->panel_body_h;
    if (a->panel_max_scroll < 0.0f) a->panel_max_scroll = 0.0f;
    a->panel_scroll = clampf(a->panel_scroll, 0.0f, a->panel_max_scroll);

    /* ---- Markdown preview card ---- */
    float pm = W >= 700.0f ? 36.0f : (W >= 480.0f ? 22.0f : 12.0f);
    float pcw = W - 2.0f * pm;
    if (pcw > 840.0f) pcw = 840.0f;
    if (pcw < 200.0f) pcw = W - 24.0f;
    if (pcw < 140.0f) pcw = 140.0f;
    a->pv_card_w = floorf(pcw + 0.5f);
    a->pv_card_x = floorf((W - a->pv_card_w) * 0.5f + 0.5f);
    a->pv_card_y0 = TOPBAR_H + 20.0f;
    if (a->pv_has_layout) {
        a->pv_max_scroll = a->pv_card_y0 + a->pv_layout.height + 26.0f - (H - STATUS_H);
        if (a->pv_max_scroll < 0.0f) a->pv_max_scroll = 0.0f;
    } else {
        a->pv_max_scroll = 0.0f;
    }
    a->pv_scroll = clampf(a->pv_scroll, 0.0f, a->pv_max_scroll);
}

/* Modal layouts, shared by drawing and hit testing. */
typedef struct { float mx, my, mw, mh; float in_x, in_y, in_w, in_h; float save_x, save_y, save_w, save_h; float cancel_x, cancel_y, cancel_w, cancel_h; } SaveGeom;
typedef struct { float mx, my, mw, mh; float save_x, save_y, save_w, save_h; float discard_x, discard_y, discard_w, discard_h; float cancel_x, cancel_y, cancel_w, cancel_h; } ConfirmGeom;
typedef struct { float mx, my, mw, mh; float list_x, list_y, list_w, list_h; int rows; } PickerGeom;

static SaveGeom save_geom(const App *a) {
    SaveGeom g;
    float W = (float)a->win_w, H = (float)a->win_h;
    g.mw = W - 48.0f;
    if (g.mw > 620.0f) g.mw = 620.0f;
    if (g.mw < 260.0f) g.mw = 260.0f;
    g.mh = 208.0f;
    g.mx = floorf((W - g.mw) * 0.5f + 0.5f);
    g.my = floorf((H - g.mh) * 0.5f + 0.5f);
    if (g.my < 8.0f) g.my = 8.0f;
    g.in_x = g.mx + 24.0f; g.in_y = g.my + 68.0f; g.in_w = g.mw - 48.0f; g.in_h = 42.0f;
    g.save_w = 88.0f; g.save_h = 34.0f;
    g.save_x = g.mx + g.mw - 24.0f - g.save_w; g.save_y = g.my + g.mh - 52.0f;
    g.cancel_w = 86.0f; g.cancel_h = 34.0f;
    g.cancel_x = g.save_x - 8.0f - g.cancel_w; g.cancel_y = g.save_y;
    return g;
}

static ConfirmGeom confirm_geom(const App *a) {
    ConfirmGeom g;
    float W = (float)a->win_w, H = (float)a->win_h;
    g.mw = W - 48.0f;
    if (g.mw > 520.0f) g.mw = 520.0f;
    if (g.mw < 260.0f) g.mw = 260.0f;
    g.mh = 194.0f;
    g.mx = floorf((W - g.mw) * 0.5f + 0.5f);
    g.my = floorf((H - g.mh) * 0.5f + 0.5f);
    if (g.my < 8.0f) g.my = 8.0f;
    g.save_w = 86.0f; g.save_h = 34.0f;
    g.save_x = g.mx + g.mw - 24.0f - g.save_w; g.save_y = g.my + g.mh - 50.0f;
    g.discard_w = 88.0f; g.discard_h = 34.0f;
    g.discard_x = g.save_x - 8.0f - g.discard_w; g.discard_y = g.save_y;
    g.cancel_w = 82.0f; g.cancel_h = 34.0f;
    g.cancel_x = g.discard_x - 8.0f - g.cancel_w; g.cancel_y = g.save_y;
    return g;
}

static PickerGeom picker_geom(const App *a) {
    PickerGeom g;
    float W = (float)a->win_w, H = (float)a->win_h;
    g.mw = W - 64.0f;
    if (g.mw > 610.0f) g.mw = 610.0f;
    if (g.mw < 280.0f) g.mw = W - 20.0f;
    if (g.mw < 160.0f) g.mw = 160.0f;
    g.mh = H - 108.0f;
    if (g.mh > 520.0f) g.mh = 520.0f;
    if (g.mh < 230.0f) g.mh = H - 32.0f;
    if (g.mh < 140.0f) g.mh = 140.0f;
    g.mx = floorf((W - g.mw) * 0.5f + 0.5f);
    g.my = floorf((H - g.mh) * 0.5f + 0.5f);
    g.list_x = g.mx + 12.0f;
    g.list_y = g.my + 66.0f;
    g.list_w = g.mw - 24.0f;
    g.list_h = g.mh - 66.0f - 36.0f;
    g.rows = (int)(g.list_h / 36.0f);
    if (g.rows < 1) g.rows = 1;
    return g;
}

/* ------------------------------------------------------------------ */
/* Drawing helpers                                                     */
/* ------------------------------------------------------------------ */

static float draw_text_fit(Canvas *c, FontFace face, int px, float x, float baseline,
                           float maxw, uint32_t color, float alpha, float tracking,
                           const char *s) {
    if (!s) return 0.0f;
    size_t n = strlen(s);
    if (maxw <= 0.0f) return 0.0f;
    float full = gfx_text_width(face, px, s, n, tracking);
    if (full <= maxw) {
        gfx_draw_text(c, face, px, x, baseline, color, alpha, s, n, tracking);
        return full;
    }
    static const char ell[] = "\xE2\x80\xA6";
    float ew = gfx_text_width(face, px, ell, 3, 0.0f);
    float limit = maxw - ew - tracking;
    float w = 0.0f;
    int count = 0;
    size_t i = 0, cut = 0;
    while (i < n) {
        int adv = 0;
        uint32_t cp = utf8_decode(s + i, n - i, &adv);
        const Glyph *g = font_glyph(face, px, cp);
        float add = g->advance + (count > 0 ? tracking : 0.0f);
        if (w + add > limit) break;
        w += add;
        i += (size_t)adv;
        cut = i;
        count++;
    }
    while (cut > 0 && s[cut - 1] == ' ') cut--;
    if (cut > 0) {
        gfx_draw_text(c, face, px, x, baseline, color, alpha, s, cut, tracking);
        w = gfx_text_width(face, px, s, cut, tracking);
    }
    if (cut > 0) w += tracking;
    gfx_draw_text(c, face, px, x + w, baseline, color, alpha, ell, 3, 0.0f);
    return w + ew;
}

static float draw_text_right(Canvas *c, FontFace face, int px, float x_right,
                             float baseline, uint32_t color, float alpha, float tracking,
                             const char *s) {
    float w = gfx_text_width(face, px, s, strlen(s), tracking);
    gfx_draw_text(c, face, px, x_right - w, baseline, color, alpha, s, strlen(s), tracking);
    return w;
}

/* Left-truncated text (keeps the end, e.g. a long directory path). */
static void draw_text_tail(Canvas *c, FontFace face, int px, float x, float baseline,
                           float maxw, uint32_t color, float alpha, const char *s) {
    if (!s || maxw <= 0.0f) return;
    float full = gfx_text_width(face, px, s, strlen(s), 0.0f);
    if (full <= maxw) {
        gfx_draw_text(c, face, px, x, baseline, color, alpha, s, strlen(s), 0.0f);
        return;
    }
    static const char ell[] = "\xE2\x80\xA6";
    float ew = gfx_text_width(face, px, ell, 3, 0.0f);
    float limit = maxw - ew - 2.0f;
    float w = 0.0f;
    size_t n = strlen(s);
    size_t start = n;
    while (start > 0) {
        size_t q = start - 1;
        while (q > 0 && ((unsigned char)s[q] & 0xC0) == 0x80) q--;
        int adv = 0;
        uint32_t cp = utf8_decode(s + q, n - q, &adv);
        const Glyph *g = font_glyph(face, px, cp);
        if (w + g->advance > limit) break;
        w += g->advance;
        start = q;
    }
    gfx_draw_text(c, face, px, x, baseline, color, alpha, ell, 3, 0.0f);
    gfx_draw_text(c, face, px, x + ew + 1.0f, baseline, color, alpha, s + start, n - start, 0.0f);
}

static void draw_doc_icon(Canvas *c, float x, float y, uint32_t color, float alpha) {
    gfx_stroke_round_rect(c, x, y, 11.0f, 14.0f, 2.2f, 1.4f, color, alpha);
    gfx_fill_round_rect(c, x + 2.8f, y + 4.0f, 5.4f, 1.5f, 0.75f, color, alpha * 0.85f);
    gfx_fill_round_rect(c, x + 2.8f, y + 7.2f, 4.0f, 1.5f, 0.75f, color, alpha * 0.85f);
}

static void draw_folder_icon(Canvas *c, float x, float y, float s, uint32_t color, float alpha) {
    gfx_fill_round_rect(c, x, y + 0.12f * s, s * 0.46f, s * 0.26f, s * 0.08f, color, alpha);
    gfx_fill_round_rect(c, x, y + 0.26f * s, s, s * 0.64f, s * 0.12f, color, alpha);
}

static void draw_file_icon(Canvas *c, float x, float y, uint32_t color, float alpha) {
    gfx_stroke_round_rect(c, x + 1.0f, y, 12.0f, 15.0f, 2.4f, 1.5f, color, alpha);
    gfx_fill_round_rect(c, x + 4.0f, y + 4.6f, 6.0f, 1.5f, 0.75f, color, alpha * 0.85f);
    gfx_fill_round_rect(c, x + 4.0f, y + 8.0f, 4.4f, 1.5f, 0.75f, color, alpha * 0.85f);
}

static void draw_chevron_right(Canvas *c, float cx, float cy, float size, uint32_t color,
                               float alpha) {
    gfx_draw_line(c, cx - size * 0.3f, cy - size, cx + size * 0.35f, cy, 1.8f, color, alpha);
    gfx_draw_line(c, cx + size * 0.35f, cy, cx - size * 0.3f, cy + size, 1.8f, color, alpha);
}

static void draw_close_icon(Canvas *c, float cx, float cy, float size, uint32_t color, float alpha) {
    gfx_draw_line(c, cx - size, cy - size, cx + size, cy + size, 1.9f, color, alpha);
    gfx_draw_line(c, cx + size, cy - size, cx - size, cy + size, 1.9f, color, alpha);
}

static void draw_sun_icon(Canvas *c, float cx, float cy, uint32_t color) {
    gfx_fill_circle(c, cx, cy, 4.3f, color, 0.95f);
    for (int i = 0; i < 8; i++) {
        float ang = (float)i * 3.14159265f / 4.0f;
        float ca = cosf(ang), sa = sinf(ang);
        gfx_draw_line(c, cx + ca * 6.8f, cy + sa * 6.8f, cx + ca * 9.2f, cy + sa * 9.2f,
                      1.9f, color, 0.95f);
    }
}

static void draw_moon_icon(Canvas *c, float cx, float cy, uint32_t color, uint32_t bg) {
    gfx_fill_circle(c, cx - 0.8f, cy + 0.4f, 6.6f, color, 0.95f);
    gfx_fill_circle(c, cx + 2.6f, cy - 2.0f, 5.6f, bg, 1.0f);
}

static void draw_save_icon(Canvas *c, float cx, float cy, uint32_t color, float alpha) {
    /* downward arrow into a tray */
    gfx_draw_line(c, cx, cy - 6.5f, cx, cy + 1.5f, 2.0f, color, alpha);
    gfx_draw_line(c, cx - 4.0f, cy - 2.2f, cx, cy + 1.8f, 2.0f, color, alpha);
    gfx_draw_line(c, cx + 4.0f, cy - 2.2f, cx, cy + 1.8f, 2.0f, color, alpha);
    gfx_draw_line(c, cx - 6.5f, cy + 3.0f, cx - 6.5f, cy + 6.2f, 2.0f, color, alpha);
    gfx_draw_line(c, cx - 6.5f, cy + 6.2f, cx + 6.5f, cy + 6.2f, 2.0f, color, alpha);
    gfx_draw_line(c, cx + 6.5f, cy + 3.0f, cx + 6.5f, cy + 6.2f, 2.0f, color, alpha);
}

static void draw_bolt_icon(Canvas *c, float cx, float cy, uint32_t color, float alpha) {
    /* small lightning bolt */
    gfx_draw_line(c, cx + 1.8f, cy - 7.0f, cx - 2.8f, cy + 0.6f, 2.3f, color, alpha);
    gfx_draw_line(c, cx - 2.8f, cy + 0.6f, cx + 0.8f, cy + 0.6f, 2.3f, color, alpha);
    gfx_draw_line(c, cx + 0.8f, cy + 0.6f, cx - 1.4f, cy + 7.0f, 2.3f, color, alpha);
    gfx_fill_circle(c, cx - 2.4f, cy + 0.4f, 1.6f, color, alpha);
    gfx_fill_circle(c, cx + 0.4f, cy + 0.8f, 1.6f, color, alpha);
}

static void draw_eye_icon(Canvas *c, float cx, float cy, uint32_t color, float alpha) {
    float pts_up[5][2] = { {-7.5f, 0.0f}, {-3.6f, -4.0f}, {3.6f, -4.0f}, {7.5f, 0.0f}, {3.6f, 4.0f} };
    gfx_draw_line(c, cx + pts_up[0][0], cy + pts_up[0][1], cx + pts_up[1][0], cy + pts_up[1][1], 1.9f, color, alpha);
    gfx_draw_line(c, cx + pts_up[1][0], cy + pts_up[1][1], cx + pts_up[2][0], cy + pts_up[2][1], 1.9f, color, alpha);
    gfx_draw_line(c, cx + pts_up[2][0], cy + pts_up[2][1], cx + pts_up[3][0], cy + pts_up[3][1], 1.9f, color, alpha);
    gfx_draw_line(c, cx + pts_up[3][0], cy + pts_up[3][1], cx + pts_up[4][0], cy + pts_up[4][1], 1.9f, color, alpha);
    gfx_draw_line(c, cx + pts_up[4][0], cy + pts_up[4][1], cx + pts_up[0][0], cy + pts_up[0][1], 1.9f, color, alpha);
    gfx_fill_circle(c, cx, cy, 2.2f, color, alpha);
}

static void draw_code_icon(Canvas *c, float cx, float cy, uint32_t color, float alpha) {
    gfx_draw_line(c, cx - 2.5f, cy - 4.5f, cx - 7.0f, cy, 1.9f, color, alpha);
    gfx_draw_line(c, cx - 7.0f, cy, cx - 2.5f, cy + 4.5f, 1.9f, color, alpha);
    gfx_draw_line(c, cx + 2.5f, cy - 4.5f, cx + 7.0f, cy, 1.9f, color, alpha);
    gfx_draw_line(c, cx + 7.0f, cy, cx + 2.5f, cy + 4.5f, 1.9f, color, alpha);
    gfx_draw_line(c, cx + 1.4f, cy - 5.0f, cx - 1.4f, cy + 5.0f, 1.8f, color, alpha);
}

static void draw_terminal_icon(Canvas *c, float x, float cy, uint32_t color, float alpha) {
    gfx_draw_line(c, x, cy - 3.2f, x + 3.2f, cy, 1.8f, color, alpha);
    gfx_draw_line(c, x + 3.2f, cy, x, cy + 3.2f, 1.8f, color, alpha);
    gfx_draw_line(c, x + 5.4f, cy + 3.2f, x + 9.2f, cy + 3.2f, 1.8f, color, alpha);
}

static void draw_round_button_bg(App *a, float x, float y, float w, float h, int hovered, int accent) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    if (accent) {
        uint32_t top = mix_rgb(th->accent_bright, 0xFFFFFF, hovered ? 0.14f : 0.03f);
        uint32_t bot = hovered ? mix_rgb(th->accent, 0x000000, 0.05f) : th->accent;
        gfx_shadow_round_rect(c, x, y + 3.0f, w, h, 10.0f, 10.0f, 4.0f, th->accent, 0.28f);
        gfx_fill_round_rect_gradient(c, x, y, w, h, 10.0f, top, bot, 1.0f);
        gfx_fill_round_rect(c, x + 0.75f, y + 0.75f, w - 1.5f, 1.1f, 0.55f, 0xFFFFFF, 0.22f);
    } else {
        gfx_fill_round_rect(c, x, y, w, h, 10.0f, hovered ? th->button_hover : th->button_bg, 1.0f);
        gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 9.5f, 1.0f,
                              th->button_border, 0.95f);
    }
}

static void draw_keycap(App *a, float x, float y, float w, float h, const char *label) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    uint32_t bg = th->dark ? mix_rgb(th->button_hover, th->ink, 0.06f) : mix_rgb(th->chip_bg, 0xFFFFFF, 0.25f);
    gfx_fill_round_rect(c, x, y, w, h, 6.0f, bg, 1.0f);
    gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 5.5f, 1.0f, th->chip_border, 0.95f);
    int px = 10;
    float tw = gfx_text_width(FONT_SANS_BOLD, px, label, strlen(label), 0.2f);
    gfx_draw_text(c, FONT_SANS_BOLD, px, x + (w - tw) * 0.5f,
                  centered_baseline(FONT_SANS_BOLD, px, y + h * 0.5f), th->muted, 1.0f, label,
                  strlen(label), 0.2f);
}

/* ------------------------------------------------------------------ */
/* Background cache                                                    */
/* ------------------------------------------------------------------ */

static void render_background(App *a, Canvas *c) {
    const Theme *th = &a->th;
    float W = (float)a->win_w, H = (float)a->win_h;
    gfx_fill_vertical_gradient(c, 0.0f, 0.0f, W, H, th->bg_top, th->bg_bottom);
    gfx_radial_glow(c, W * 0.86f, -H * 0.06f, fmaxf(420.0f, W * 0.44f), th->glow1,
                    th->dark ? 0.26f : 0.40f);
    gfx_radial_glow(c, W * 0.06f, H * 1.04f, fmaxf(420.0f, W * 0.46f), th->glow2,
                    th->dark ? 0.30f : 0.36f);
    for (int i = 0; i < 3; i++) {
        float rr = 150.0f + (float)i * 58.0f;
        float cx = W - 70.0f, cy = 10.0f;
        const int segs = 64;
        float px = cx + cosf(0.35f) * rr, py = cy + sinf(0.35f) * rr;
        for (int k = 1; k <= segs; k++) {
            float ang = 0.35f + (3.14159265f * 0.5f) * (float)k / (float)segs;
            float nx = cx + cosf(ang) * rr, ny = cy + sinf(ang) * rr;
            gfx_draw_line(c, px, py, nx, ny, 1.0f, th->ink, th->dark ? 0.035f : 0.040f);
            px = nx; py = ny;
        }
    }
}

static void ensure_bg_cache(App *a) {
    if (a->bg_valid && a->bg_cache.w == a->win_w && a->bg_cache.h == a->win_h) return;
    if (a->bg_cache.w != a->win_w || a->bg_cache.h != a->win_h) {
        if (canvas_resize(&a->bg_cache, a->win_w, a->win_h) != 0) {
            a->bg_valid = 0;
            return;
        }
    }
    render_background(a, &a->bg_cache);
    a->bg_valid = 1;
}

/* ------------------------------------------------------------------ */
/* Editor drawing                                                      */
/* ------------------------------------------------------------------ */

static void draw_topbar(App *a) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    float W = (float)a->win_w;
    float ch = TOPBAR_H;
    Editor *ed = &a->ed;

    gfx_fill_rect(c, 0.0f, 0.0f, W, ch, th->card, 0.86f);

    /* brand tile: E + text caret */
    float ix = 22.0f, iy = 14.0f, is = 34.0f;
    gfx_shadow_round_rect(c, ix, iy + 2.0f, is, is, 10.0f, 8.0f, 3.0f, th->shadow, th->dark ? 0.45f : 0.22f);
    uint32_t gtop = th->dark ? 0xFF9C70u : 0xE06A3E;
    uint32_t gbot = th->dark ? 0xF06E40u : 0xC34A26;
    gfx_fill_round_rect_gradient(c, ix, iy, is, is, 10.0f, gtop, gbot, 1.0f);
    gfx_fill_round_rect(c, ix + 0.75f, iy + 0.75f, is - 1.5f, 1.2f, 0.6f, 0xFFFFFF, 0.22f);
    gfx_draw_text(c, FONT_SANS_BOLD, 16, ix + 6.0f, iy + 22.0f, 0xFFFFFF, 1.0f, "E", 1, 0.0f);
    gfx_fill_round_rect(c, ix + 22.5f, iy + 16.5f, 2.4f, 10.5f, 1.2f, 0xFFFFFF, 0.95f);

    float brand_x = 22.0f + is + 10.0f;
    float brand_w = gfx_text_width(FONT_SANS_BOLD, 17, "editpretty", 10, -0.1f);
    gfx_draw_text(c, FONT_SANS_BOLD, 17, brand_x, centered_baseline(FONT_SANS_BOLD, 17, ch * 0.5f),
                  th->ink, 1.0f, "editpretty", 10, -0.1f);
    float div_x = brand_x + brand_w + 15.0f;
    gfx_fill_round_rect(c, div_x, 21.0f, 1.0f, 20.0f, 0.5f, th->border, 1.0f);

    if (a->chip_w > 20.0f) {
        int chip_hot = a->mouse_inside &&
                       point_in((float)a->mouse_x, (float)a->mouse_y, a->chip_x, a->chip_y, a->chip_w, a->chip_h);
        gfx_fill_round_rect(c, a->chip_x, a->chip_y, a->chip_w, a->chip_h, 9.0f,
                            chip_hot ? th->button_hover : th->chip_bg, 1.0f);
        gfx_stroke_round_rect(c, a->chip_x + 0.5f, a->chip_y + 0.5f, a->chip_w - 1.0f,
                              a->chip_h - 1.0f, 8.5f, 1.0f, th->chip_border, 0.95f);
        draw_doc_icon(c, a->chip_x + 11.0f, a->chip_y + 8.0f, th->muted, 1.0f);
        const char *nm = ed->name[0] ? ed->name : "untitled.c";
        float dot_w = ed->dirty ? 13.0f : 0.0f;
        float tw = draw_text_fit(c, FONT_SANS_BOLD, 12, a->chip_x + 28.0f,
                                 centered_baseline(FONT_SANS_BOLD, 12, a->chip_y + a->chip_h * 0.5f),
                                 a->chip_w - 40.0f - dot_w, th->ink_soft, 1.0f, 0.0f, nm);
        if (ed->dirty) {
            float dx = a->chip_x + 28.0f + tw + 7.0f;
            if (dx > a->chip_x + a->chip_w - 14.0f) dx = a->chip_x + a->chip_w - 14.0f;
            gfx_fill_circle(c, dx, a->chip_y + a->chip_h * 0.5f, 3.0f, th->accent, 1.0f);
        }
    }

    /* buttons, drawn left to right so nothing overlaps */
    int labels = W >= 1000.0f;
    for (int id = BTN_OPEN; id <= BTN_THEME; id++) {
        RectF r = a->btn[id];
        if (r.w <= 0.0f) continue;
        int hot = (a->btn_hover == id);
        float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        if (id == BTN_THEME) {
            draw_round_button_bg(a, r.x, r.y, r.w, r.h, hot, 0);
            if (th->dark) draw_sun_icon(c, cx, cy, th->ink_soft);
            else draw_moon_icon(c, cx, cy, th->ink_soft, hot ? th->button_hover : th->button_bg);
            continue;
        }
        int accent = (id == BTN_COMPILE);
        draw_round_button_bg(a, r.x, r.y, r.w, r.h, hot, accent);
        uint32_t fg = accent ? 0xFFFFFF : (hot ? th->ink : th->ink_soft);
        float fg_alpha = accent ? 0.98f : 0.95f;
        float ix0 = r.x + 13.0f;
        if (!labels) {
            switch (id) {
            case BTN_OPEN: draw_folder_icon(c, cx - 9.0f, cy - 7.0f, 18.0f, th->accent, 1.0f); break;
            case BTN_SAVE: draw_save_icon(c, cx, cy - 0.2f, fg, 0.95f); break;
            case BTN_COMPILE: draw_bolt_icon(c, cx, cy, 0xFFFFFF, 0.98f); break;
            case BTN_TOGGLE_PREVIEW:
                if (a->preview) draw_code_icon(c, cx, cy, fg, 0.95f);
                else draw_eye_icon(c, cx, cy, fg, 0.95f);
                break;
            default: break;
            }
            continue;
        }
        switch (id) {
        case BTN_OPEN:
            draw_folder_icon(c, ix0 + 1.0f, cy - 8.0f, 18.0f, th->accent, 1.0f);
            gfx_draw_text(c, FONT_SANS_BOLD, 13, ix0 + 25.0f, centered_baseline(FONT_SANS_BOLD, 13, cy),
                          fg, fg_alpha, "Open", 4, 0.0f);
            break;
        case BTN_SAVE:
            draw_save_icon(c, ix0 + 8.0f, cy - 0.2f, fg, 0.92f);
            gfx_draw_text(c, FONT_SANS_BOLD, 13, ix0 + 25.0f, centered_baseline(FONT_SANS_BOLD, 13, cy),
                          fg, fg_alpha, "Save", 4, 0.0f);
            break;
        case BTN_COMPILE: {
            draw_bolt_icon(c, ix0 + 8.0f, cy, 0xFFFFFF, 0.98f);
            gfx_draw_text(c, FONT_SANS_BOLD, 13, ix0 + 25.0f, centered_baseline(FONT_SANS_BOLD, 13, cy),
                          0xFFFFFF, 0.98f, "Compile", 7, 0.0f);
            if (r.w >= 125.0f) {
                const char *kc = "F9";
                float kw = gfx_text_width(FONT_SANS_BOLD, 10, kc, 2, 0.2f) + 16.0f;
                float kx = r.x + r.w - 10.0f - kw, ky = cy - 10.5f;
                gfx_fill_round_rect(c, kx, ky, kw, 21.0f, 6.0f, 0x000000, 0.16f);
                gfx_stroke_round_rect(c, kx + 0.5f, ky + 0.5f, kw - 1.0f, 20.0f, 5.5f, 1.0f, 0xFFFFFF, 0.28f);
                gfx_draw_text(c, FONT_SANS_BOLD, 10, kx + 8.0f, centered_baseline(FONT_SANS_BOLD, 10, cy),
                              0xFFFFFF, 0.90f, kc, 2, 0.2f);
            }
            break;
        }
        case BTN_TOGGLE_PREVIEW:
            if (a->preview) {
                draw_code_icon(c, ix0 + 8.0f, cy, fg, 0.92f);
                gfx_draw_text(c, FONT_SANS_BOLD, 13, ix0 + 25.0f, centered_baseline(FONT_SANS_BOLD, 13, cy),
                              fg, fg_alpha, "Edit", 4, 0.0f);
            } else {
                draw_eye_icon(c, ix0 + 8.0f, cy, fg, 0.92f);
                gfx_draw_text(c, FONT_SANS_BOLD, 13, ix0 + 25.0f, centered_baseline(FONT_SANS_BOLD, 13, cy),
                              fg, fg_alpha, "Preview", 7, 0.0f);
            }
            break;
        default:
            break;
        }
    }

    gfx_fill_rect(c, 0.0f, ch - 1.0f, W, 1.0f, th->border, 0.95f);
}

static void draw_statusbar(App *a, double now) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    float H = (float)a->win_h, W = (float)a->win_w;
    float y0 = H - STATUS_H;
    gfx_fill_rect(c, 0.0f, y0, W, STATUS_H, th->card, 0.72f);
    gfx_fill_rect(c, 0.0f, y0, W, 1.0f, th->border, 0.9f);
    float cy = y0 + STATUS_H * 0.5f;
    int mpx = 11;
    if (a->msg[0] && now < a->msg_until) {
        draw_text_fit(c, FONT_SANS_BOLD, mpx, 22.0f, centered_baseline(FONT_SANS_BOLD, mpx, cy),
                      W * 0.55f, th->accent, 1.0f, 0.25f, a->msg);
    } else {
        gfx_draw_text(c, FONT_SANS_BOLD, mpx, 22.0f, centered_baseline(FONT_SANS_BOLD, mpx, cy),
                      th->muted, 0.95f, "Ready", 5, 0.25f);
    }
    /* right side: AndoC status + output hint */
    float rx = W - 22.0f;
    int have_andoc = compiler_available();
    const char *badge = have_andoc
        ? (compiler_cpp_available() ? "AndoC ready (C/C++)" : "AndoC ready (C only)")
        : "AndoC: not installed (F9 for help)";
    uint32_t dotc = have_andoc ? success_color(th) : th->muted;
    float bw = gfx_text_width(FONT_SANS_BOLD, mpx, badge, strlen(badge), 0.25f);
    draw_text_right(c, FONT_SANS_BOLD, mpx, rx, centered_baseline(FONT_SANS_BOLD, mpx, cy),
                    th->muted, 1.0f, 0.25f, badge);
    gfx_fill_circle(c, rx - bw - 9.0f, cy, 3.3f, dotc, 0.95f);
    if (a->console_text && !a->preview) {
        const char *hint = "F8 Output";
        float hw = gfx_text_width(FONT_SANS_BOLD, mpx, hint, strlen(hint), 0.25f);
        float hxr = rx - bw - 22.0f;
        draw_text_right(c, FONT_SANS_BOLD, mpx, hxr, centered_baseline(FONT_SANS_BOLD, mpx, cy),
                        th->muted, 0.9f, 0.25f, hint);
        gfx_fill_circle(c, hxr - hw - 8.0f, cy, 1.6f, th->faint, 0.8f);
    }
}

static void draw_editor_view(App *a) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    Editor *ed = &a->ed;
    float fpx = (float)a->fpx;
    float ex = a->ex_x, ey = a->ex_y, ew = a->ex_w, eh = a->ex_h;
    if (ew <= 0.0f || eh <= 0.0f) return;

    /* card shadow and surface */
    gfx_shadow_round_rect(c, ex, ey + 8.0f, ew, eh, CARD_RADIUS, 36.0f, 12.0f, th->shadow,
                          th->dark ? 0.50f : 0.18f);
    gfx_fill_round_rect(c, ex, ey, ew, eh, CARD_RADIUS, th->card, 1.0f);

    /* header strip with rounded top corners */
    uint32_t head_bg = th->table_head;
    uint32_t gutter_bg = th->table_alt;
    gfx_fill_round_rect(c, ex + 1.0f, ey + 1.0f, ew - 2.0f, EDITOR_HEADER_H + 14.0f, 14.0f, head_bg, 1.0f);
    gfx_fill_rect(c, ex + 1.0f, ey + 1.0f + EDITOR_HEADER_H - 14.0f, ew - 2.0f, 14.0f, head_bg, 1.0f);
    gfx_fill_rect(c, ex + 1.0f, ey + EDITOR_HEADER_H, ew - 2.0f, 1.0f, th->border, 0.95f);

    /* gutter background with a rounded bottom-left corner */
    float body_bottom = ey + eh - 1.0f;
    float gx0 = ex + 1.0f, gw = a->gutter_w;
    if (a->ed_body_h > 40.0f) {
        gfx_fill_rect(c, gx0, a->ed_body_y, gw, a->ed_body_h - 32.0f, gutter_bg, 1.0f);
        gfx_fill_round_rect(c, gx0, body_bottom - 32.0f, gw + 15.0f, 32.0f, 14.5f, gutter_bg, 1.0f);
        gfx_fill_rect(c, gx0 + gw, body_bottom - 32.0f, 16.0f, 32.0f, th->card, 1.0f);
        gfx_fill_rect(c, gx0 + gw, a->ed_body_y, 1.0f, a->ed_body_h - 12.0f, th->border, 0.85f);
    }
    /* card border on top of the gutter work */
    gfx_stroke_round_rect(c, ex + 0.5f, ey + 0.5f, ew - 1.0f, eh - 1.0f, CARD_RADIUS - 0.5f, 1.0f,
                          th->card_border, 1.0f);

    /* header content */
    {
        float cy = ey + EDITOR_HEADER_H * 0.5f;
        float hx = ex + 16.0f;
        float base = centered_baseline(FONT_SANS_BOLD, 13, cy);
        draw_doc_icon(c, hx, cy - 7.5f, th->muted, 1.0f);
        const char *nm = ed->name[0] ? ed->name : "untitled.c";
        float nw = gfx_text_width(FONT_SANS_BOLD, 13, nm, strlen(nm), 0.0f);
        gfx_draw_text(c, FONT_SANS_BOLD, 13, hx + 19.0f, base, th->ink, 1.0f, nm, strlen(nm), 0.0f);
        float after_name = hx + 19.0f + nw;
        if (ed->dirty) {
            gfx_fill_circle(c, after_name + 8.0f, cy, 3.0f, th->accent, 1.0f);
            after_name += 14.0f;
        }
        /* right-side info */
        char pos[64];
        int line = editor_line_of(ed, ed->cursor);
        int col = editor_visual_col(ed, ed->cursor);
        if (col > 0 && ed->cursor > 0 && ed->cursor <= ed->len && ed->data[ed->cursor - 1] == '\n') {
            /* cursor is at the start of a fresh line */
        }
        snprintf(pos, sizeof(pos), "Ln %d, Col %d", line + 1, col + 1);
        float px_width = gfx_text_width(FONT_SANS_BOLD, 11, pos, strlen(pos), 0.2f);
        float rx = ex + ew - 16.0f;
        draw_text_right(c, FONT_SANS_BOLD, 11, rx, centered_baseline(FONT_SANS_BOLD, 11, cy),
                        th->muted, 1.0f, 0.2f, pos);
        float lang_right = rx - px_width - 16.0f;
        const char *lname = lang_display_name(ed->lang);
        int lpx = 11;
        float ltw = gfx_text_width(FONT_SANS_BOLD, lpx, lname, strlen(lname), 0.25f);
        float pill_w = ltw + 18.0f, pill_h = 21.0f;
        float pill_x = lang_right - pill_w;
        if (pill_x > after_name + 16.0f) {
            float pill_y = cy - pill_h * 0.5f;
            gfx_fill_round_rect(c, pill_x, pill_y, pill_w, pill_h, 6.5f, th->chip_bg, 1.0f);
            gfx_stroke_round_rect(c, pill_x + 0.5f, pill_y + 0.5f, pill_w - 1.0f, pill_h - 1.0f,
                                  6.0f, 1.0f, th->chip_border, 0.95f);
            gfx_draw_text(c, FONT_SANS_BOLD, lpx, pill_x + 9.0f,
                          centered_baseline(FONT_SANS_BOLD, lpx, cy), th->accent, 1.0f, lname,
                          strlen(lname), 0.25f);
        }
        float path_x = after_name + 14.0f;
        float path_room = pill_x - path_x - 12.0f;
        if (path_room > 50.0f) {
            draw_text_tail(c, FONT_SANS, 12, path_x, centered_baseline(FONT_SANS, 12, cy), path_room,
                           th->muted, 0.95f, ed->dir);
        }
    }

    /* ---------------- text + gutter ---------------- */
    float lh = a->ed_line_h, cell = a->ed_cell_w;
    int first = (int)floorf(a->ed_scroll_y / lh);
    if (first < 0) first = 0;
    int rows = (int)ceilf(a->ed_text_h / lh) + 2;
    int last = first + rows;
    if (last > ed->nlines - 1) last = ed->nlines - 1;
    int cline = editor_line_of(ed, ed->cursor);
    size_t sel_a = editor_sel_start(ed), sel_b = editor_sel_end(ed);
    int has_sel = sel_a != sel_b;
    uint32_t accent = th->accent;
    uint32_t errc = error_color(th);
    float base_off = (lh - (a->ed_ascent + a->ed_descent)) * 0.5f;

    /* -- line numbers gutter -- */
    int num_px = clampi(a->fpx - 2, 10, 18);
    canvas_set_clip(c, (int)(ex + 1.0f), (int)a->ed_body_y, (int)(ex + a->gutter_w), (int)(ey + eh - 2.0f));
    for (int i = first; i <= last; i++) {
        float ly = a->ed_text_y + (float)i * lh - a->ed_scroll_y;
        if (ly + lh < a->ed_body_y || ly > ey + eh) continue;
        char num[32];
        snprintf(num, sizeof(num), "%d", i + 1);
        uint32_t col = th->muted;
        FontFace nf = FONT_MONO;
        if (editor_is_error_line(ed, i + 1)) { col = errc; nf = FONT_MONO_BOLD; }
        else if (i == cline) { col = accent; nf = FONT_MONO_BOLD; }
        float tw = gfx_text_width(nf, num_px, num, strlen(num), 0.0f);
        float nx = ex + a->gutter_w - 11.0f - tw;
        float nb = floorf(ly + lh * 0.5f + ((float)font_ascent(nf, num_px) - (float)font_descent(nf, num_px)) * 0.5f + 0.5f);
        gfx_draw_text(c, nf, num_px, nx, nb, col, (i == cline || editor_is_error_line(ed, i + 1)) ? 1.0f : 0.85f,
                      num, strlen(num), 0.0f);
        if (editor_is_error_line(ed, i + 1)) {
            gfx_fill_round_rect(c, ex + 6.0f, ly + lh * 0.5f - 1.6f, 3.2f, 3.2f, 1.6f, errc, 1.0f);
        }
    }
    canvas_reset_clip(c);

    /* -- code area -- */
    canvas_set_clip(c, (int)a->ed_clip_x0, (int)a->ed_clip_y0, (int)(ex + ew - 11.0f), (int)a->ed_clip_y1);
    float band_x = ex + a->gutter_w + 1.0f;
    float band_w = ew - a->gutter_w - 14.0f;
    if (band_w < 10.0f) band_w = 10.0f;

    /* faint 80-column guide: gives an empty editor some structure without
     * competing with the code or the caret */
    {
        float guide_x = a->ed_text_x - a->ed_scroll_x + 80.0f * cell;
        if (guide_x > a->ed_clip_x0 + 4.0f && guide_x < ex + ew - 14.0f) {
            gfx_fill_rect(c, guide_x, a->ed_body_y + 2.0f, 1.0f, a->ed_body_h - 4.0f,
                          th->faint, th->dark ? 0.24f : 0.30f);
        }
    }

    for (int i = first; i <= last; i++) {
        EdLine *L = &ed->lines[i];
        float ly = a->ed_text_y + (float)i * lh - a->ed_scroll_y;
        float base = floorf(ly + base_off + a->ed_ascent + 0.5f);
        int cur = (i == cline);
        int is_err = editor_is_error_line(ed, i + 1);
        if (cur) gfx_fill_rect(c, band_x, ly, band_w, lh, accent, th->dark ? 0.065f : 0.040f);
        if (is_err) gfx_fill_rect(c, band_x, ly, band_w, lh, errc, th->dark ? 0.10f : 0.06f);

        /* selection */
        if (has_sel) {
            size_t ls = L->start, le = ls + L->len;
            size_t nl_end = le + ((le < ed->len && ed->data[le] == '\n') ? 1 : 0);
            if (sel_a < nl_end && sel_b > ls) {
                size_t a0 = sel_a > ls ? sel_a : ls;
                size_t b0 = sel_b < le ? sel_b : le;
                int c0 = editor_line_cols(ed, i, ls, a0);
                int c1 = editor_line_cols(ed, i, ls, b0);
                if (sel_b > le) c1 += 1;
                if (c1 > c0) {
                    float sx = a->ed_text_x - a->ed_scroll_x + (float)c0 * cell;
                    float sw = (float)(c1 - c0) * cell;
                    gfx_fill_round_rect(c, sx, ly + 2.0f, sw, lh - 4.0f, 3.0f,
                                        th->dark ? th->accent : th->accent, th->dark ? 0.28f : 0.20f);
                }
            }
        }

        /* highlighted line text */
        float pen_base = a->ed_text_x - a->ed_scroll_x;
        int col = 0;
        uint32_t defc = hl_color(th, HC_TEXT);
        HlSpan spans[256];
        int st = L->hl_state;
        int ns = 0;
        if (L->len > 0)
            ns = hl_line(ed->lang, ed->data + L->start, (int)L->len, &st, spans, 256);
        int cursor = 0;
        for (int si = 0; si <= ns && cursor < (int)L->len; si++) {
            int seg_start, seg_end;
            uint32_t color = defc;
            if (si < ns) {
                seg_start = spans[si].start;
                seg_end = spans[si].start + spans[si].len;
                color = hl_color(th, spans[si].color);
                if (seg_start < cursor) seg_start = cursor;
                if (seg_end > (int)L->len) seg_end = (int)L->len;
                if (seg_start > (int)L->len) seg_start = (int)L->len;
            } else {
                seg_start = seg_end = (int)L->len;
            }
            for (int part = 0; part < 2; part++) {
                int from = part == 0 ? cursor : seg_start;
                int to = part == 0 ? (seg_start > cursor ? seg_start : cursor) : seg_end;
                uint32_t colr = part == 0 ? defc : color;
                if (to <= from) continue;
                int p = from;
                while (p < to) {
                    if (ed->data[L->start + p] == '\t') {
                        int nc = col + (4 - (col % 4));
                        col = nc;
                        p++;
                    } else {
                        int run = p;
                        while (p < to && ed->data[L->start + p] != '\t') p++;
                        float rx = pen_base + (float)col * cell;
                        gfx_draw_text(c, FONT_MONO, a->fpx, rx, base, colr, 1.0f,
                                      ed->data + L->start + run, (size_t)(p - run), 0.0f);
                        for (int q = run; q < p; q++) {
                            unsigned char ch = (unsigned char)ed->data[L->start + q];
                            if ((ch & 0xC0) != 0x80) col++;
                        }
                    }
                }
            }
            cursor = seg_end;
        }
        /* any bytes not covered by spans (e.g. more than 256 spans) */
        if (cursor < (int)L->len) {
            int p = cursor;
            while (p < (int)L->len) {
                if (ed->data[L->start + p] == '\t') {
                    col += 4 - (col % 4);
                    p++;
                } else {
                    int run = p;
                    while (p < (int)L->len && ed->data[L->start + p] != '\t') p++;
                    float rx = pen_base + (float)col * cell;
                    gfx_draw_text(c, FONT_MONO, a->fpx, rx, base, defc, 1.0f,
                                  ed->data + L->start + run, (size_t)(p - run), 0.0f);
                    for (int q = run; q < p; q++) {
                        unsigned char ch = (unsigned char)ed->data[L->start + q];
                        if ((ch & 0xC0) != 0x80) col++;
                    }
                }
            }
        }
    }

    /* ghost text for an empty buffer */
    if (ed->len == 0) {
        const char *ghost = "Start typing, or press Ctrl+O to open a file.";
        float gy = a->ed_text_y + base_off + a->ed_ascent;
        gfx_draw_text(c, FONT_SANS_ITALIC, clampi(a->fpx, 13, 16), a->ed_text_x + 2.0f, gy + 1.0f,
                      th->muted, 0.9f, ghost, strlen(ghost), 0.0f);
    }

    /* caret */
    if (a->caret_visible) {
        float cy = a->ed_text_y + (float)cline * lh - a->ed_scroll_y;
        int ccol = editor_visual_col(ed, ed->cursor);
        float cx = a->ed_text_x - a->ed_scroll_x + (float)ccol * cell;
        if (cx >= a->ed_clip_x0 - 1.0f && cx <= ex + ew + cell && cy + lh >= a->ed_body_y && cy <= ey + eh) {
            float cw = 2.0f;
            gfx_fill_round_rect(c, cx, cy + 3.0f, cw, lh - 6.0f, 1.0f, th->accent_bright, 1.0f);
            gfx_fill_round_rect(c, cx - 1.0f, cy + 2.0f, cw + 2.0f, lh - 4.0f, 2.0f, th->accent_bright, 0.14f);
        }
    }
    canvas_reset_clip(c);

    /* vertical scrollbar */
    if (a->ed_sb_h > 0.0f) {
        int active = a->drag_sb || a->hover_sb == 1;
        int hover = a->hover_sb != 0;
        float sw = (active || hover) ? 7.0f : 6.0f;
        float sx = a->ed_sb_x - (sw - 6.0f) * 0.5f;
        uint32_t col = (active || hover) ? th->scroll_thumb_hover : th->scroll_thumb;
        gfx_fill_round_rect(c, sx, a->ed_sb_y, sw, a->ed_sb_h, sw * 0.5f, col,
                            active ? 0.95f : (hover ? 0.85f : 0.60f));
    }
}

/* ------------------------------------------------------------------ */
/* Build output panel                                                  */
/* ------------------------------------------------------------------ */

static uint32_t build_state_color(const App *a) {
    if (a->build_state == BUILD_OK) return success_color(&a->th);
    if (a->build_state == BUILD_FAIL) return error_color(&a->th);
    return warning_color(&a->th);
}

static const char *build_state_label(const App *a) {
    if (a->build_state == BUILD_OK) return "SUCCESS";
    if (a->build_state == BUILD_FAIL) return "FAILED";
    if (a->build_state == BUILD_INFO) return "INFO";
    return "IDLE";
}

static void draw_build_panel(App *a) {
    if (!a->panel_open || a->panel_h <= 0.0f) return;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    float px = a->panel_x, py = a->panel_y, pw = a->panel_w, ph = a->panel_h;
    uint32_t stc = build_state_color(a);

    gfx_shadow_round_rect(c, px, py + 6.0f, pw, ph, 14.0f, 26.0f, 10.0f, th->shadow,
                          th->dark ? 0.45f : 0.18f);
    gfx_fill_round_rect(c, px, py, pw, ph, 14.0f, th->code_panel, 1.0f);
    gfx_stroke_round_rect(c, px + 0.5f, py + 0.5f, pw - 1.0f, ph - 1.0f, 13.5f, 1.0f, th->code_border, 0.95f);
    gfx_fill_round_rect(c, px + 1.0f, py + 1.0f, pw - 2.0f, PANEL_HEADER_H + 12.0f, 12.0f, th->code_header, 1.0f);
    gfx_fill_rect(c, px + 1.0f, py + PANEL_HEADER_H - 11.0f, pw - 2.0f, 11.0f, th->code_header, 1.0f);
    gfx_fill_rect(c, px + 1.0f, py + PANEL_HEADER_H, pw - 2.0f, 1.0f, th->code_border, 0.9f);

    float cy = py + PANEL_HEADER_H * 0.5f;
    draw_terminal_icon(c, px + 18.0f, cy, th->code_muted, 1.0f);
    float tx = px + 36.0f;
    const char *lab = "BUILD OUTPUT";
    float lw = gfx_text_width(FONT_SANS_BOLD, 10, lab, strlen(lab), 1.5f);
    gfx_draw_text(c, FONT_SANS_BOLD, 10, tx, centered_baseline(FONT_SANS_BOLD, 10, cy), th->code_muted,
                  0.98f, lab, strlen(lab), 1.5f);
    tx += lw + 14.0f;

    /* status pill */
    const char *sl = build_state_label(a);
    int spx = 10;
    float sw = gfx_text_width(FONT_SANS_BOLD, spx, sl, strlen(sl), 0.9f) + 18.0f;
    float sh = 21.0f;
    float sy = cy - sh * 0.5f;
    uint32_t pill_bg = mix_rgb(th->code_header, stc, 0.22f);
    gfx_fill_round_rect(c, tx, sy, sw, sh, 10.5f, pill_bg, 1.0f);
    gfx_stroke_round_rect(c, tx + 0.5f, sy + 0.5f, sw - 1.0f, sh - 1.0f, 10.0f, 1.0f, stc, 0.55f);
    gfx_draw_text(c, FONT_SANS_BOLD, spx, tx + 9.0f, centered_baseline(FONT_SANS_BOLD, spx, cy), stc,
                  1.0f, sl, strlen(sl), 0.9f);
    tx += sw + 14.0f;

    /* close button */
    float clx = px + pw - 14.0f - 28.0f, cly = py + 4.0f;
    if (a->hover_panel_close) gfx_fill_round_rect(c, clx, cly, 28.0f, 28.0f, 8.0f, th->code_border, 0.55f);
    draw_close_icon(c, clx + 14.0f, cly + 14.0f, 4.6f, a->hover_panel_close ? 0xFFFFFF : th->code_muted, 0.95f);

    /* summary on the right of the header */
    {
        float dx = clx - 10.0f;
        float room = dx - tx;
        if (room > 40.0f && a->build_summary[0]) {
            float tw = gfx_text_width(FONT_MONO, 11, a->build_summary, strlen(a->build_summary), 0.0f);
            if (tw <= room) {
                gfx_draw_text(c, FONT_MONO, 11, dx - tw, centered_baseline(FONT_MONO, 11, cy),
                              th->code_muted, 0.95f, a->build_summary, strlen(a->build_summary), 0.0f);
            }
        }
    }

    /* console body */
    if (!a->console_text) return;
    float bx = px + 16.0f;
    float by = a->panel_body_y;
    float bh = a->panel_body_h;
    canvas_set_clip(c, (int)bx, (int)by, (int)(px + pw - 12.0f), (int)(py + ph - 8.0f));
    int cpx = 12;
    float clh = 19.0f;
    int first = (int)floorf(a->panel_scroll / clh);
    if (first < 0) first = 0;
    int rows = (int)ceilf(bh / clh) + 2;
    const char *p = a->console_text;
    int idx = 0;
    while (*p && idx < first + rows) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (idx >= first) {
            float ly = by + 7.0f + (float)(idx - first) * clh - fmodf(a->panel_scroll, clh);
            float base = floorf(ly + ((clh - ((float)font_ascent(FONT_MONO, cpx) + (float)font_descent(FONT_MONO, cpx))) * 0.5f) + (float)font_ascent(FONT_MONO, cpx) + 0.5f);
            char line[1024];
            size_t cp = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
            memcpy(line, p, cp);
            line[cp] = '\0';
            uint32_t col = th->code_text;
            FontFace face = FONT_MONO;
            float alpha = 0.94f;
            if (idx == 0) {
                col = stc; face = FONT_MONO_BOLD; alpha = 1.0f;
            } else if (idx == 1 && line[0] == '\0') {
                /* spacer line */
            } else if (strstr(line, "error:")) {
                col = 0xFF7B72; alpha = 1.0f;
            } else if (strstr(line, "warning:")) {
                col = 0xE3B341; alpha = 1.0f;
            } else if (strstr(line, "undefined reference") || strstr(line, "ld:") ||
                       strstr(line, "cannot find") || strstr(line, "No such file")) {
                col = 0xFF7B72; alpha = 1.0f;
            } else if (line[0] == '[') {
                col = 0x8FA3BF;
            } else if (line[0] == '^' || line[0] == '~') {
                col = 0xF08A82; alpha = 0.9f;
            } else if (line[0] == 'R' && line[1] == 'u' && line[2] == 'n') {
                col = 0x8FD3A3;
            } else if (line[0] == 'T' && line[1] == 'i') {
                col = 0x8FA3BF;
            }
            gfx_draw_text(c, face, cpx, bx, base, col, alpha, line, cp, 0.0f);
        }
        if (!e) break;
        p = e + 1;
        idx++;
    }
    /* panel scrollbar */
    if (a->panel_max_scroll > 0.5f) {
        float track_y = by + 4.0f, track_h = bh - 12.0f;
        if (track_h > 10.0f) {
            float thh = track_h * (bh / ((float)a->panel_lines * clh + 10.0f));
            if (thh < 24.0f) thh = 24.0f;
            float thy = track_y + (track_h - thh) * (a->panel_scroll / a->panel_max_scroll);
            gfx_fill_round_rect(c, px + pw - 9.0f, thy, 4.0f, thh, 2.0f, th->scroll_thumb, 0.6f);
        }
    }
    canvas_reset_clip(c);
}

/* ------------------------------------------------------------------ */
/* Markdown preview (ported from mdpretty)                             */
/* ------------------------------------------------------------------ */

static void preview_free(App *a) {
    if (a->pv_has_layout) layout_free(&a->pv_layout);
    if (a->pv_doc) md_free(a->pv_doc);
    a->pv_doc = NULL;
    a->pv_has_layout = 0;
}

static void preview_build(App *a) {
    preview_free(a);
    a->pv_has_layout = 0;
    app_update_geom(a);
    MdDoc *doc = md_parse(a->ed.data, a->ed.len);
    if (!doc) return;
    a->pv_doc = doc;
    a->pv_has_layout = 1;
    layout_build(&a->pv_layout, doc, &a->th, a->ed.dir[0] ? a->ed.dir : ".", a->pv_card_w, a->pv_zoom);
    app_update_geom(a);
}

static void draw_preview(App *a) {
    if (!a->pv_has_layout) return;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    Layout *lay = &a->pv_layout;
    float card_x = a->pv_card_x, card_w = a->pv_card_w;
    float card_y = a->pv_card_y0 - a->pv_scroll;
    float card_h = lay->height;
    float top = TOPBAR_H;
    float bottom = (float)a->win_h - STATUS_H;

    canvas_set_clip(c, 0, (int)top, a->win_w, (int)bottom);
    gfx_shadow_round_rect(c, card_x, card_y + 10.0f, card_w, card_h, 20.0f, 46.0f, 16.0f,
                          th->shadow, th->dark ? 0.55f : 0.20f);
    gfx_fill_round_rect(c, card_x, card_y, card_w, card_h, 20.0f, th->card, 1.0f);
    gfx_stroke_round_rect(c, card_x + 0.5f, card_y + 0.5f, card_w - 1.0f, card_h - 1.0f, 19.5f,
                          1.0f, th->card_border, 1.0f);

    for (int i = 0; i < lay->nops; i++) {
        LayoutOp *op = &lay->ops[i];
        if (op->kind == OP_RECT) {
            float y = card_y + op->y;
            if (y + op->h < top - 2.0f || y > bottom + 2.0f) continue;
            float x = card_x + op->x;
            if (x + op->w < -2.0f || x > (float)a->win_w + 2.0f) continue;
            if (op->stroke)
                gfx_stroke_round_rect(c, x, y, op->w, op->h, op->r, op->thickness, op->color, op->alpha);
            else
                gfx_fill_round_rect(c, x, y, op->w, op->h, op->r, op->color, op->alpha);
        } else if (op->kind == OP_TEXT) {
            float y = card_y + op->y;
            if (y < top - 8.0f || y - (float)op->px * 1.5f > bottom + 8.0f) continue;
            float x = card_x + op->x;
            if (x > (float)a->win_w + 8.0f) continue;
            if (op->text && op->len > 0) {
                float xend = gfx_draw_text(c, op->face, op->px, x, y, op->color, op->alpha,
                                           op->text, (size_t)op->len, op->r);
                if (xend < -8.0f) continue;
                float tw = xend - x - (op->r != 0.0f ? op->r : 0.0f);
                if (op->underline)
                    gfx_fill_round_rect(c, x, y + (float)op->px * 0.25f, tw, fmaxf(1.0f, 1.2f * a->pv_zoom),
                                        0.5f, th->accent, 0.55f);
                if (op->strike)
                    gfx_fill_round_rect(c, x, y - (float)op->px * 0.29f, tw, fmaxf(1.0f, 1.3f * a->pv_zoom),
                                        0.5f, op->color, 0.85f);
            }
        } else if (op->kind == OP_IMAGE) {
            float y = card_y + op->y;
            if (y + op->h < top - 2.0f || y > bottom + 2.0f) continue;
            float x = card_x + op->x;
            gfx_draw_image_rounded(c, op->pixels, op->iw, op->ih, x, y, op->w, op->h, op->r, op->alpha);
        }
    }
    canvas_reset_clip(c);

    /* slim preview scrollbar */
    if (a->pv_max_scroll > 0.5f) {
        float view_h = bottom - top;
        float track_y = top + 16.0f, track_h = view_h - 32.0f;
        float thh = track_h * view_h / (a->pv_max_scroll + view_h);
        if (thh < 42.0f) thh = 42.0f;
        float thy = track_y + (track_h - thh) * (a->pv_scroll / a->pv_max_scroll);
        gfx_fill_round_rect(c, (float)a->win_w - 18.0f, thy, 6.0f, thh, 3.0f, th->scroll_thumb, 0.6f);
    }
}

/* ------------------------------------------------------------------ */
/* Picker                                                              */
/* ------------------------------------------------------------------ */

static int looks_binary_file(const char *full);

static int picker_entry_cmp(const void *pa, const void *pb) {
    const PickerEntry *a = (const PickerEntry *)pa;
    const PickerEntry *b = (const PickerEntry *)pb;
    int a_up = strcmp(a->name, "..") == 0;
    int b_up = strcmp(b->name, "..") == 0;
    if (a_up != b_up) return a_up ? -1 : 1;
    if (a->is_dir != b->is_dir) return a->is_dir ? -1 : 1;
    return lower_cmp(a->name, b->name);
}

static void picker_free_entries(Picker *p) {
    free(p->entries);
    p->entries = NULL;
    p->nentries = 0;
    p->centries = 0;
}

static int picker_add(Picker *p, const char *name, int is_dir, long size) {
    if (p->nentries >= p->centries) {
        int nc = p->centries ? p->centries * 2 : 32;
        PickerEntry *ne = (PickerEntry *)realloc(p->entries, (size_t)nc * sizeof(PickerEntry));
        if (!ne) return -1;
        p->entries = ne;
        p->centries = nc;
    }
    PickerEntry *e = &p->entries[p->nentries++];
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->is_dir = is_dir;
    e->size = size;
    return 0;
}

static void picker_scan(App *a) {
    Picker *p = &a->picker;
    picker_free_entries(p);
    p->msg = 0;
    p->selected = 0;
    p->scroll = 0;
    p->hover = -1;
    DIR *d = opendir(p->dir);
    if (!d) {
        p->msg = 1;
        return;
    }
    if (!ep_path_root(p->dir)) picker_add(p, "..", 1, 0);
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (name[0] == '.') continue;
        char full[2048];
        ep_path_join(full, sizeof(full), p->dir, name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            picker_add(p, name, 1, 0);
        } else if (S_ISREG(st.st_mode) && st.st_size <= 32L * 1024L * 1024L) {
            if (!looks_binary_file(full)) picker_add(p, name, 0, (long)st.st_size);
        }
    }
    closedir(d);
    if (p->nentries > 0) qsort(p->entries, (size_t)p->nentries, sizeof(PickerEntry), picker_entry_cmp);
    if (p->nentries > 0 && strcmp(p->entries[0].name, "..") == 0 && p->nentries > 1) p->selected = 1;
    if (p->nentries == 0) p->msg = 2;
}

static void picker_ensure_visible(Picker *p, int rows) {
    if (rows < 1) rows = 1;
    if (p->nentries <= 0) { p->selected = 0; p->scroll = 0; return; }
    p->selected = clampi(p->selected, 0, p->nentries - 1);
    if (p->selected < p->scroll) p->scroll = p->selected;
    if (p->selected >= p->scroll + rows) p->scroll = p->selected - rows + 1;
    if (p->scroll > p->nentries - rows) p->scroll = p->nentries - rows;
    if (p->scroll < 0) p->scroll = 0;
}

static void fmt_size(long sz, char *buf, size_t cap) {
    if (sz < 1024) snprintf(buf, cap, "%ld B", sz);
    else if (sz < 1024L * 1024L) snprintf(buf, cap, "%.1f KB", (double)sz / 1024.0);
    else snprintf(buf, cap, "%.1f MB", (double)sz / (1024.0 * 1024.0));
}

static int looks_binary_file(const char *full) {
    FILE *f = fopen(full, "rb");
    if (!f) return 0;
    unsigned char buf[512];
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    return n > 0 && memchr(buf, 0, n) != NULL;
}

static void picker_open_at(App *a, const char *dir) {
    Picker *p = &a->picker;
    a->save.open = 0;
    a->confirm.open = 0;
    p->open = 1;
    char cwd[1024];
    if (!getcwd(cwd, sizeof(cwd))) { cwd[0] = '.'; cwd[1] = '\0'; }
    if (!dir || !dir[0] || strcmp(dir, ".") == 0) {
        snprintf(p->dir, sizeof(p->dir), "%s", cwd);
    } else if (ep_path_abs(dir)) {
        snprintf(p->dir, sizeof(p->dir), "%s", dir);
    } else {
        snprintf(p->dir, sizeof(p->dir), "%s/%s", cwd, dir);
    }
    ep_path_slashes(p->dir);
    picker_scan(a);
    a->dirty = 1;
}

static void picker_close(App *a) {
    a->picker.open = 0;
    a->dirty = 1;
}

/* ------------------------------------------------------------------ */
/* Modal drawing                                                       */
/* ------------------------------------------------------------------ */

static void draw_picker(App *a) {
    Picker *p = &a->picker;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    PickerGeom g = picker_geom(a);
    p->rows = g.rows;
    picker_ensure_visible(p, g.rows);

    canvas_reset_clip(c);
    gfx_fill_rect(c, 0.0f, 0.0f, (float)a->win_w, (float)a->win_h, th->scrim, th->dark ? 0.64f : 0.40f);
    gfx_shadow_round_rect(c, g.mx, g.my + 8.0f, g.mw, g.mh, 18.0f, 46.0f, 16.0f, th->shadow,
                          th->dark ? 0.55f : 0.30f);
    gfx_fill_round_rect(c, g.mx, g.my, g.mw, g.mh, 18.0f, th->card, 1.0f);
    gfx_stroke_round_rect(c, g.mx + 0.5f, g.my + 0.5f, g.mw - 1.0f, g.mh - 1.0f, 17.5f, 1.0f, th->border, 1.0f);

    gfx_draw_text(c, FONT_SANS_BOLD, 17, g.mx + 24.0f, g.my + 30.0f, th->ink, 1.0f,
                  "Open a file", 11, 0.0f);
    draw_text_tail(c, FONT_MONO, 11, g.mx + 24.0f, g.my + 50.0f, g.mw - 84.0f, th->muted, 1.0f, p->dir);

    float cbx = g.mx + g.mw - 44.0f, cby = g.my + 15.0f;
    int close_hover = point_in((float)a->mouse_x, (float)a->mouse_y, cbx, cby, 30.0f, 30.0f);
    if (close_hover) gfx_fill_round_rect(c, cbx, cby, 30.0f, 30.0f, 8.0f, th->button_hover, 1.0f);
    draw_close_icon(c, cbx + 15.0f, cby + 15.0f, 5.0f, close_hover ? th->ink : th->muted, 1.0f);
    gfx_fill_rect(c, g.mx + 16.0f, g.list_y - 8.0f, g.mw - 32.0f, 1.0f, th->border, 0.9f);

    canvas_set_clip(c, (int)g.list_x, (int)g.list_y, (int)(g.list_x + g.list_w), (int)(g.list_y + g.list_h));
    if (p->nentries == 0) {
        const char *msg = p->msg == 1 ? "Cannot open this folder" : "This folder is empty";
        float tw = gfx_text_width(FONT_SANS, 14, msg, strlen(msg), 0.0f);
        gfx_draw_text(c, FONT_SANS, 14, g.list_x + (g.list_w - tw) * 0.5f, g.list_y + g.list_h * 0.5f,
                      th->muted, 1.0f, msg, strlen(msg), 0.0f);
    } else {
        for (int r = 0; r < g.rows; r++) {
            int idx = p->scroll + r;
            if (idx >= p->nentries) break;
            PickerEntry *e = &p->entries[idx];
            float ry = g.list_y + (float)r * 36.0f;
            float rx = g.list_x + 2.0f, rw = g.list_w - 8.0f;
            int sel = idx == p->selected;
            if (sel) {
                uint32_t sbg = gfx_mix(th->card, th->accent, th->dark ? 0.20f : 0.10f);
                gfx_fill_round_rect(c, rx, ry + 2.0f, rw, 32.0f, 9.0f, sbg, 1.0f);
                gfx_fill_round_rect(c, rx, ry + 8.0f, 3.0f, 20.0f, 1.5f, th->accent, 1.0f);
            }
            float cy = ry + 18.0f;
            float icon_x = rx + 14.0f;
            if (e->is_dir) draw_folder_icon(c, icon_x, cy - 8.5f, 18.0f, th->accent, sel ? 1.0f : 0.80f);
            else draw_file_icon(c, icon_x - 1.0f, cy - 8.5f, sel ? th->accent : th->muted, 1.0f);
            float name_x = rx + 44.0f;
            float right_reserve = 78.0f;
            draw_text_fit(c, e->is_dir ? FONT_SANS_BOLD : FONT_SANS, 14, name_x, floorf(cy + 5.0f + 0.5f),
                          rw - 44.0f - right_reserve, sel ? th->ink : th->ink_soft, 1.0f, 0.0f, e->name);
            if (e->is_dir) {
                draw_chevron_right(c, rx + rw - 20.0f, cy, 4.6f, sel ? th->accent : th->faint, 1.0f);
            } else {
                char szbuf[32];
                fmt_size(e->size, szbuf, sizeof(szbuf));
                draw_text_right(c, FONT_SANS, 11, rx + rw - 14.0f, cy + 4.0f, th->muted, 1.0f, 0.0f, szbuf);
            }
        }
    }
    canvas_reset_clip(c);

    if (p->nentries > g.rows) {
        float track_y = g.list_y + 6.0f, track_h = g.list_h - 12.0f;
        float th_h = track_h * (float)g.rows / (float)p->nentries;
        if (th_h < 28.0f) th_h = 28.0f;
        float th_y = track_y + (track_h - th_h) * (float)p->scroll / (float)(p->nentries - g.rows);
        gfx_fill_round_rect(c, g.list_x + g.list_w - 6.0f, th_y, 4.0f, th_h, 2.0f, th->scroll_thumb, 0.55f);
    }

    const char *hint = "\xE2\x86\x91\xE2\x86\x93 navigate   \xC2\xB7   Enter open   \xC2\xB7   Backspace up   \xC2\xB7   Esc close";
    draw_text_fit(c, FONT_SANS, 11, g.mx + 24.0f, g.my + g.mh - 15.0f, g.mw - 110.0f, th->muted, 1.0f, 0.2f, hint);
    if (p->nentries > 0) {
        int count = p->nentries - (strcmp(p->entries[0].name, "..") == 0 ? 1 : 0);
        char cnt[48];
        snprintf(cnt, sizeof(cnt), "%d item%s", count, count == 1 ? "" : "s");
        draw_text_right(c, FONT_SANS_BOLD, 11, g.mx + g.mw - 22.0f, g.my + g.mh - 15.0f, th->muted, 1.0f, 0.3f, cnt);
    }
}

static void draw_modal_button(App *a, float x, float y, float w, float h, int accent, int hovered,
                              const char *label) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    if (accent) {
        uint32_t top = mix_rgb(th->accent_bright, 0xFFFFFF, hovered ? 0.14f : 0.03f);
        uint32_t bot = hovered ? mix_rgb(th->accent, 0x000000, 0.05f) : th->accent;
        gfx_fill_round_rect_gradient(c, x, y, w, h, 10.0f, top, bot, 1.0f);
        gfx_draw_text(c, FONT_SANS_BOLD, 13, x + (w - gfx_text_width(FONT_SANS_BOLD, 13, label, strlen(label), 0.0f)) * 0.5f,
                      centered_baseline(FONT_SANS_BOLD, 13, y + h * 0.5f), 0xFFFFFF, 0.98f, label, strlen(label), 0.0f);
    } else {
        gfx_fill_round_rect(c, x, y, w, h, 10.0f, hovered ? th->button_hover : th->button_bg, 1.0f);
        gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 9.5f, 1.0f, th->button_border, 0.95f);
        gfx_draw_text(c, FONT_SANS_BOLD, 13, x + (w - gfx_text_width(FONT_SANS_BOLD, 13, label, strlen(label), 0.0f)) * 0.5f,
                      centered_baseline(FONT_SANS_BOLD, 13, y + h * 0.5f), th->ink, 0.95f, label, strlen(label), 0.0f);
    }
}

static void draw_save_prompt(App *a) {
    SavePrompt *s = &a->save;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    SaveGeom g = save_geom(a);
    canvas_reset_clip(c);
    gfx_fill_rect(c, 0.0f, 0.0f, (float)a->win_w, (float)a->win_h, th->scrim, th->dark ? 0.64f : 0.40f);
    gfx_shadow_round_rect(c, g.mx, g.my + 8.0f, g.mw, g.mh, 18.0f, 44.0f, 16.0f, th->shadow, th->dark ? 0.55f : 0.30f);
    gfx_fill_round_rect(c, g.mx, g.my, g.mw, g.mh, 18.0f, th->card, 1.0f);
    gfx_stroke_round_rect(c, g.mx + 0.5f, g.my + 0.5f, g.mw - 1.0f, g.mh - 1.0f, 17.5f, 1.0f, th->border, 1.0f);

    gfx_draw_text(c, FONT_SANS_BOLD, 18, g.mx + 24.0f, g.my + 32.0f, th->ink, 1.0f, "Save file as", 12, 0.0f);
    draw_text_fit(c, FONT_SANS, 12, g.mx + 24.0f, g.my + 54.0f, g.mw - 48.0f, th->muted, 1.0f, 0.0f,
                  "Full path or a name relative to the current folder.");

    /* input */
    gfx_fill_round_rect(c, g.in_x, g.in_y, g.in_w, g.in_h, 10.0f, th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, g.in_x + 0.75f, g.in_y + 0.75f, g.in_w - 1.5f, g.in_h - 1.5f, 9.5f, 1.5f,
                          th->accent, 0.9f);
    int mpx = 13;
    float cell = font_glyph(FONT_MONO, mpx, 'M')->advance;
    if (cell <= 0.0f) cell = 8.0f;
    float prefix_w = 0.0f;
    if (s->len > 0) prefix_w = gfx_text_width(FONT_MONO, mpx, s->text, (size_t)s->cursor, 0.0f);
    float inner_w = g.in_w - 26.0f;
    float hscroll = prefix_w > inner_w - 12.0f ? prefix_w - (inner_w - 12.0f) : 0.0f;
    float tb = centered_baseline(FONT_MONO, mpx, g.in_y + g.in_h * 0.5f);
    canvas_set_clip(c, (int)(g.in_x + 12.0f), (int)g.in_y, (int)(g.in_x + g.in_w - 12.0f), (int)(g.in_y + g.in_h));
    if (s->len > 0)
        gfx_draw_text(c, FONT_MONO, mpx, g.in_x + 13.0f - hscroll, tb, th->ink, 1.0f, s->text, (size_t)s->len, 0.0f);
    if (s->cursor == 0) prefix_w = 0.0f;
    float caret_x = g.in_x + 13.0f - hscroll + prefix_w;
    gfx_fill_round_rect(c, caret_x, tb - (float)font_ascent(FONT_MONO, mpx) - 1.0f, 2.0f,
                        (float)(font_ascent(FONT_MONO, mpx) + font_descent(FONT_MONO, mpx)) + 2.0f,
                        1.0f, th->accent_bright, 0.95f);
    canvas_reset_clip(c);

    if (s->error[0]) {
        draw_text_fit(c, FONT_SANS_BOLD, 12, g.mx + 24.0f, g.my + 136.0f, g.mw - 48.0f, error_color(th), 1.0f, 0.0f, s->error);
    } else {
        draw_text_fit(c, FONT_SANS, 12, g.mx + 24.0f, g.my + 136.0f, g.mw - 48.0f, th->muted, 0.95f, 0.0f,
                      "Ctrl+U clears the field  \xC2\xB7  Enter saves  \xC2\xB7  Esc cancels");
    }

    int hot_save = point_in((float)a->mouse_x, (float)a->mouse_y, g.save_x, g.save_y, g.save_w, g.save_h);
    int hot_cancel = point_in((float)a->mouse_x, (float)a->mouse_y, g.cancel_x, g.cancel_y, g.cancel_w, g.cancel_h);
    draw_modal_button(a, g.cancel_x, g.cancel_y, g.cancel_w, g.cancel_h, 0, hot_cancel, "Cancel");
    draw_modal_button(a, g.save_x, g.save_y, g.save_w, g.save_h, 1, hot_save, "Save");
}

static void draw_confirm(App *a) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    ConfirmGeom g = confirm_geom(a);
    canvas_reset_clip(c);
    gfx_fill_rect(c, 0.0f, 0.0f, (float)a->win_w, (float)a->win_h, th->scrim, th->dark ? 0.64f : 0.40f);
    gfx_shadow_round_rect(c, g.mx, g.my + 8.0f, g.mw, g.mh, 18.0f, 44.0f, 16.0f, th->shadow, th->dark ? 0.55f : 0.30f);
    gfx_fill_round_rect(c, g.mx, g.my, g.mw, g.mh, 18.0f, th->card, 1.0f);
    gfx_stroke_round_rect(c, g.mx + 0.5f, g.my + 0.5f, g.mw - 1.0f, g.mh - 1.0f, 17.5f, 1.0f, th->border, 1.0f);

    gfx_draw_text(c, FONT_SANS_BOLD, 18, g.mx + 24.0f, g.my + 35.0f, th->ink, 1.0f, "Unsaved changes", 15, 0.0f);
    char line1[256];
    snprintf(line1, sizeof(line1), "\xE2\x80\x9C%s\xE2\x80\x9D has unsaved changes.", a->ed.name[0] ? a->ed.name : "untitled.c");
    draw_text_fit(c, FONT_SANS, 13, g.mx + 24.0f, g.my + 66.0f, g.mw - 48.0f, th->ink_soft, 1.0f, 0.0f, line1);
    gfx_draw_text(c, FONT_SANS, 13, g.mx + 24.0f, g.my + 88.0f, th->muted, 1.0f, a->confirm.headline, strlen(a->confirm.headline), 0.0f);

    int hs = point_in((float)a->mouse_x, (float)a->mouse_y, g.save_x, g.save_y, g.save_w, g.save_h);
    int hd = point_in((float)a->mouse_x, (float)a->mouse_y, g.discard_x, g.discard_y, g.discard_w, g.discard_h);
    int hc = point_in((float)a->mouse_x, (float)a->mouse_y, g.cancel_x, g.cancel_y, g.cancel_w, g.cancel_h);
    draw_modal_button(a, g.cancel_x, g.cancel_y, g.cancel_w, g.cancel_h, 0, hc, "Cancel");
    draw_modal_button(a, g.discard_x, g.discard_y, g.discard_w, g.discard_h, 0, hd, "Discard");
    draw_modal_button(a, g.save_x, g.save_y, g.save_w, g.save_h, 1, hs, "Save");
}

/* ------------------------------------------------------------------ */
/* Main rendering                                                      */
/* ------------------------------------------------------------------ */

static void render_app(App *a) {
    if (!a->canvas.px || a->canvas.w != a->win_w || a->canvas.h != a->win_h) {
        if (canvas_resize(&a->canvas, a->win_w, a->win_h) != 0) return;
    }
    app_update_geom(a);
    ensure_bg_cache(a);
    if (a->bg_valid) memcpy(a->canvas.px, a->bg_cache.px, (size_t)a->win_w * (size_t)a->win_h * 4u);
    else render_background(a, &a->canvas);
    canvas_reset_clip(&a->canvas);

    if (a->preview) draw_preview(a);
    else {
        draw_editor_view(a);
        if (a->panel_open) draw_build_panel(a);
    }
    draw_topbar(a);
    draw_statusbar(a, now_sec());
    if (a->picker.open) draw_picker(a);
    else if (a->save.open) draw_save_prompt(a);
    else if (a->confirm.open) draw_confirm(a);
    a->dirty = 0;
}

/* ------------------------------------------------------------------ */
/* Small conversions and hit tests                                     */
/* ------------------------------------------------------------------ */

static int keysym_to_utf8(unsigned int ks, char out[8]) {
    uint32_t cp = 0;
    if (ks >= 0x20u && ks <= 0x7Eu) cp = ks;
    else if (ks >= 0xA0u && ks <= 0xFFu) cp = ks;
    else if (ks >= 0xFFB0u && ks <= 0xFFB9u) cp = '0' + (ks - 0xFFB0u);
    else if (ks == 0xFFABu) cp = '+';
    else if (ks == 0xFFADu) cp = '-';
    else if (ks == 0xFFAAu) cp = '*';
    else if (ks == 0xFFAFu) cp = '/';
    else if (ks >= 0x01000000u && ks <= 0x0110FFFFu) cp = ks - 0x01000000u;
    else return 0;
    if (cp == 0) return 0;
    return utf8_encode(cp, out);
}

static int hit_editor_sb(App *a, int mx, int my) {
    if (a->ed_max_scroll_y <= 0.5f) return 0;
    if ((float)mx < a->ed_sb_x - 9.0f || (float)mx > a->ed_sb_x + a->ed_sb_w + 9.0f) return 0;
    if ((float)my < a->ed_sb_track_y - 5.0f || (float)my > a->ed_sb_track_y + a->ed_sb_track_h + 5.0f) return 0;
    if ((float)my >= a->ed_sb_y - 3.0f && (float)my <= a->ed_sb_y + a->ed_sb_h + 3.0f) return 1;
    return 2;
}

static int hit_panel_close(App *a, int mx, int my) {
    if (!a->panel_open || a->panel_w <= 0.0f) return 0;
    return point_in((float)mx, (float)my, a->panel_x + a->panel_w - 42.0f, a->panel_y + 4.0f, 28.0f, 28.0f);
}

static int hit_topbar_btn(App *a, int mx, int my) {
    if (my < 0 || (float)my >= TOPBAR_H) return BTN_NONE;
    for (int id = BTN_OPEN; id < BTN_COUNT; id++) {
        RectF r = a->btn[id];
        if (r.w > 0.0f && point_in((float)mx, (float)my, r.x, r.y, r.w, r.h)) return id;
    }
    if (a->chip_w > 0.0f && point_in((float)mx, (float)my, a->chip_x, a->chip_y, a->chip_w, a->chip_h))
        return BTN_OPEN;
    return BTN_NONE;
}

static int modal_clickable(App *a, int mx, int my) {
    if (a->picker.open) {
        PickerGeom g = picker_geom(a);
        if (point_in((float)mx, (float)my, g.mx + g.mw - 44.0f, g.my + 15.0f, 30.0f, 30.0f)) return 1;
        if (point_in((float)mx, (float)my, g.list_x, g.list_y, g.list_w, g.list_h) && a->picker.nentries > 0)
            return 1;
        return 0;
    }
    if (a->save.open) {
        SaveGeom g = save_geom(a);
        return point_in((float)mx, (float)my, g.save_x, g.save_y, g.save_w, g.save_h) ||
               point_in((float)mx, (float)my, g.cancel_x, g.cancel_y, g.cancel_w, g.cancel_h) ||
               point_in((float)mx, (float)my, g.in_x, g.in_y, g.in_w, g.in_h);
    }
    if (a->confirm.open) {
        ConfirmGeom g = confirm_geom(a);
        return point_in((float)mx, (float)my, g.save_x, g.save_y, g.save_w, g.save_h) ||
               point_in((float)mx, (float)my, g.discard_x, g.discard_y, g.discard_w, g.discard_h) ||
               point_in((float)mx, (float)my, g.cancel_x, g.cancel_y, g.cancel_w, g.cancel_h);
    }
    return 0;
}

static void app_update_hover(App *a) {
    int hand = 0, b = 0, hpc = 0, sb = 0;
    if (a->mouse_inside) {
        if (any_modal(a)) {
            hand = modal_clickable(a, a->mouse_x, a->mouse_y);
        } else {
            b = hit_topbar_btn(a, a->mouse_x, a->mouse_y);
            if (!b && !a->preview) {
                if (hit_panel_close(a, a->mouse_x, a->mouse_y)) hpc = 1;
                else sb = hit_editor_sb(a, a->mouse_x, a->mouse_y);
            }
            hand = (b != 0) || hpc || (sb != 0);
        }
    }
    a->btn_hover = b;
    a->hover_panel_close = hpc;
    a->hover_sb = sb;
    if (hand != a->cursor_hand) {
        a->cursor_hand = hand;
        if (a->window_open) x11_set_cursor(hand);
    }
}

static void app_ensure_caret_visible(App *a) {
    Editor *ed = &a->ed;
    int line = editor_line_of(ed, ed->cursor);
    int col = editor_visual_col(ed, ed->cursor);
    float top = (float)line * a->ed_line_h;
    float bottom = top + a->ed_line_h;
    if (top < a->ed_scroll_y) a->ed_scroll_y = top;
    if (bottom > a->ed_scroll_y + a->ed_text_h) a->ed_scroll_y = bottom - a->ed_text_h;
    float cx = (float)col * a->ed_cell_w;
    if (cx - a->ed_cell_w * 2.0f < a->ed_scroll_x) a->ed_scroll_x = cx - a->ed_cell_w * 2.0f;
    if (cx + a->ed_cell_w * 3.0f > a->ed_scroll_x + a->ed_text_w)
        a->ed_scroll_x = cx + a->ed_cell_w * 3.0f - a->ed_text_w;
    a->ed_scroll_x = clampf(a->ed_scroll_x, 0.0f, a->ed_max_scroll_x);
    a->ed_scroll_y = clampf(a->ed_scroll_y, 0.0f, a->ed_max_scroll_y);
    app_update_geom(a);
}

static size_t editor_offset_from_point(App *a, int mx, int my) {
    Editor *ed = &a->ed;
    if ((float)mx < a->ed_clip_x0) {
        int line = (int)floorf(((float)my - a->ed_text_y + a->ed_scroll_y) / a->ed_line_h);
        line = clampi(line, 0, ed->nlines - 1);
        return editor_line_start(ed, line);
    }
    int line = (int)floorf(((float)my - a->ed_text_y + a->ed_scroll_y) / a->ed_line_h);
    line = clampi(line, 0, ed->nlines - 1);
    int col = (int)floorf(((float)mx - a->ed_text_x + a->ed_scroll_x) / a->ed_cell_w + 0.5f);
    if (col < 0) col = 0;
    return editor_offset_for_col(ed, line, col);
}

/* ------------------------------------------------------------------ */
/* Actions                                                             */
/* ------------------------------------------------------------------ */

static void app_open_path(App *a, const char *path);
static void app_execute_pending(App *a);

static void app_toggle_theme(App *a) {
    a->th = a->th.dark ? THEME_LIGHT : THEME_DARK;
    a->bg_valid = 0;
    if (a->preview) {
        float keep = a->pv_scroll;
        preview_build(a);
        a->pv_scroll = keep;
        app_update_geom(a);
    } else {
        app_update_geom(a);
        app_ensure_caret_visible(a);
    }
    app_message(a, a->th.dark ? "Dark theme" : "Light theme");
    a->dirty = 1;
}

static void app_zoom_step(App *a, int dir) {
    if (a->preview) {
        static const float steps[] = { 0.85f, 0.90f, 1.00f, 1.10f, 1.20f, 1.30f, 1.45f };
        int n = (int)(sizeof(steps) / sizeof(steps[0]));
        int best = 2;
        float bd = 1e9f;
        for (int i = 0; i < n; i++) {
            float d = fabsf(steps[i] - a->pv_zoom);
            if (d < bd) { bd = d; best = i; }
        }
        best = clampi(best + dir, 0, n - 1);
        if (fabsf(a->pv_zoom - steps[best]) > 0.001f) {
            a->pv_zoom = steps[best];
            float keep = a->pv_scroll;
            preview_build(a);
            a->pv_scroll = clampf(keep, 0.0f, a->pv_max_scroll);
            app_update_geom(a);
        }
        app_message(a, "Preview zoom %d%%", (int)floorf(a->pv_zoom * 100.0f + 0.5f));
    } else {
        int nf = clampi(a->fpx + dir * 1, 11, 24);
        if (nf != a->fpx) {
            a->fpx = nf;
            app_update_geom(a);
            app_ensure_caret_visible(a);
            app_reset_caret(a);
            app_message(a, "Font size %d px", nf);
        }
    }
    a->dirty = 1;
}

static void app_zoom_reset(App *a) {
    if (a->preview) {
        a->pv_zoom = 1.0f;
        float keep = a->pv_scroll;
        preview_build(a);
        a->pv_scroll = clampf(keep, 0.0f, a->pv_max_scroll);
        app_update_geom(a);
        app_message(a, "Preview zoom 100%%");
    } else {
        a->fpx = 14;
        app_update_geom(a);
        app_ensure_caret_visible(a);
        app_reset_caret(a);
        app_message(a, "Font size 14 px");
    }
    a->dirty = 1;
}

static void app_toggle_preview(App *a) {
    if (a->preview) {
        a->preview = 0;
        a->panel_open = 0;
        app_update_geom(a);
        app_ensure_caret_visible(a);
        app_reset_caret(a);
        app_message(a, "Editing %s", a->ed.name[0] ? a->ed.name : "untitled.c");
    } else if (a->ed.lang == LANG_MARKDOWN) {
        a->preview = 1;
        a->panel_open = 0;
        app_update_geom(a);
        preview_build(a);
        a->pv_scroll = 0.0f;
        app_update_geom(a);
        app_message(a, "Markdown preview \xC2\xB7 press F6 or click Edit to return");
    } else {
        app_message(a, "Preview is available for Markdown files");
        return;
    }
    app_refresh_title(a);
    app_update_hover(a);
    a->dirty = 1;
}

static void save_prompt_open(App *a, int after_compile) {
    SavePrompt *s = &a->save;
    memset(s, 0, sizeof(*s));
    s->open = 1;
    s->after_compile = after_compile;
    a->picker.open = 0;
    a->confirm.open = 0;
    if (a->ed.has_path) {
        snprintf(s->text, sizeof(s->text), "%s", a->ed.path);
    } else {
        const char *dir = a->ed.dir[0] ? a->ed.dir : ".";
        ep_path_join(s->text, sizeof(s->text), dir, a->ed.name[0] ? a->ed.name : "untitled.c");
    }
    s->len = (int)strlen(s->text);
    s->cursor = s->len;
    a->dirty = 1;
}

static void save_prompt_cancel(App *a) {
    a->save.open = 0;
    a->save.after_compile = 0;
    if (a->pending != PEND_NONE) a->pending = PEND_NONE;
    app_reset_caret(a);
    a->dirty = 1;
}

static void app_panel_info(App *a, const char *fmt, ...) {
    char body[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    free(a->build.log);
    memset(&a->build, 0, sizeof(a->build));
    char first[512];
    snprintf(first, sizeof(first), "Build not started");
    size_t n = strlen(first) + 2 + strlen(body) + 2;
    char *text = (char *)malloc(n + 1);
    if (text) {
        snprintf(text, n + 1, "%s\n\n%s\n", first, body);
        free(a->console_text);
        a->console_text = text;
        a->console_len = strlen(text);
    }
    a->build_state = BUILD_INFO;
    a->build_seconds = 0.0f;
    a->build_summary[0] = '\0';
    a->panel_open = 1;
    a->panel_scroll = 0.0f;
    app_update_geom(a);
    a->dirty = 1;
}

static void app_run_compile(App *a) {
    BuildResult r;
    compiler_compile_c(a->ed.path, &r);
    free(a->build.log);
    a->build = r;
    a->build_seconds = (float)r.seconds;

    editor_clear_errors(&a->ed);
    for (int i = 0; i < r.n_error_lines; i++) editor_add_error_line(&a->ed, r.error_lines[i]);

    a->build_state = r.ok ? BUILD_OK : (r.attempted ? BUILD_FAIL : BUILD_INFO);
    const char *srcb = ep_path_sep(a->ed.path);
    srcb = srcb ? srcb + 1 : a->ed.path;
    const char *outb = "";
    if (r.output[0]) {
        const char *p = ep_path_sep(r.output);
        outb = p ? p + 1 : r.output;
    }

    char first[512];
    if (r.ok) {
        snprintf(first, sizeof(first), "Build succeeded  \xC2\xB7  %s \xE2\x86\x92 %s  \xC2\xB7  %.0f ms", srcb, outb, r.seconds * 1000.0);
        snprintf(a->build_summary, sizeof(a->build_summary), "%s \xE2\x86\x92 %s  \xC2\xB7  %.0f ms", srcb, outb, r.seconds * 1000.0);
    } else if (r.attempted) {
        snprintf(first, sizeof(first), "Build failed  \xC2\xB7  %d error%s  \xC2\xB7  %.0f ms", r.error_count,
                 r.error_count == 1 ? "" : "s", r.seconds * 1000.0);
        snprintf(a->build_summary, sizeof(a->build_summary), "%s  \xC2\xB7  %d error%s  \xC2\xB7  %.0f ms", srcb,
                 r.error_count, r.error_count == 1 ? "" : "s", r.seconds * 1000.0);
    } else {
        snprintf(first, sizeof(first), "AndoC was not run");
        a->build_summary[0] = '\0';
    }

    const char *log = r.log ? r.log : "";
    char extra[512];
    extra[0] = '\0';
    if (r.ok) {
        snprintf(extra, sizeof(extra), "\nRun it:  " EDITPRETTY_RUN_PREFIX "%s\n", outb);
    } else if (r.attempted) {
        if (r.n_error_lines > 0)
            snprintf(extra, sizeof(extra), "\nJumped to line %d. Fix the error and press F9 again.\n", r.error_lines[0]);
        else
            snprintf(extra, sizeof(extra), "\nPress F9 to try again.\n");
    } else {
        snprintf(extra, sizeof(extra), "\n");
    }
    size_t n = strlen(first) + 2 + strlen(log) + strlen(extra) + 2;
    char *text = (char *)malloc(n + 1);
    if (text) {
        snprintf(text, n + 1, "%s\n\n%s%s", first, log, extra);
        free(a->console_text);
        a->console_text = text;
        a->console_len = strlen(text);
    }
    a->panel_open = 1;
    a->panel_scroll = 0.0f;

    if (r.ok) {
        app_message(a, "Compiled %s \xE2\x86\x92 %s", srcb, outb);
    } else if (r.attempted) {
        app_message_dur(a, 3.5, "Build failed: %d error%s", r.error_count, r.error_count == 1 ? "" : "s");
        if (r.n_error_lines > 0) {
            int line = clampi(r.error_lines[0] - 1, 0, a->ed.nlines - 1);
            a->ed.cursor = a->ed.anchor = editor_line_start(&a->ed, line);
            a->ed.preferred_col = -1;
        }
    } else {
        app_message_dur(a, 4.0, "AndoC could not be run");
    }
    if (!a->preview) app_ensure_caret_visible(a);
    app_update_geom(a);
    app_reset_caret(a);
    app_refresh_title(a);
    app_update_hover(a);
    a->dirty = 1;
}

static void app_compile_prepare(App *a) {
    Editor *ed = &a->ed;
    if (a->preview) return;
    if (ed->lang != LANG_C && ed->lang != LANG_CPP) {
        app_panel_info(a, "Nothing to compile: AndoC and AndoC++ build C/C++ source files (.c, .cpp, .cc, .cxx, .c++, .cp).\nThis file is %s.",
                       lang_display_name(ed->lang));
        app_message(a, "Nothing to compile (not a C/C++ source file)");
        return;
    }
    if (!ed->has_path) {
        save_prompt_open(a, 1);
        return;
    }
    if (ed->dirty) {
        char err[320];
        if (editor_save(ed, err, sizeof(err)) != 0) {
            app_panel_info(a, "Could not save %s before compiling:\n%s", ed->name, err);
            return;
        }
        app_message(a, "Saved %s", ed->name);
    }
    app_run_compile(a);
}

static int app_save_current(App *a) {
    if (!a->ed.has_path) return -2;
    char err[320];
    if (editor_save(&a->ed, err, sizeof(err)) != 0) {
        app_message_dur(a, 4.0, "%s", err);
        return -1;
    }
    app_message(a, "Saved %s", a->ed.path);
    app_refresh_title(a);
    a->dirty = 1;
    return 0;
}

static void app_do_save(App *a) {
    int rc = app_save_current(a);
    if (rc == -2) save_prompt_open(a, 0);
}

static void save_prompt_submit(App *a) {
    SavePrompt *s = &a->save;
    char path[1024];
    snprintf(path, sizeof(path), "%s", s->text);
    size_t n = strlen(path);
    while (n > 0 && (path[n - 1] == ' ' || path[n - 1] == '\t')) path[--n] = '\0';
    char *p = path;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) {
        snprintf(s->error, sizeof(s->error), "Enter a file name.");
        a->dirty = 1;
        return;
    }
    char err[320];
    if (editor_save_as(&a->ed, p, err, sizeof(err)) != 0) {
        snprintf(s->error, sizeof(s->error), "%s", err);
        a->dirty = 1;
        return;
    }
    int after = s->after_compile;
    s->open = 0;
    s->after_compile = 0;
    s->error[0] = '\0';
    app_message(a, "Saved %s", a->ed.name);
    app_update_geom(a);
    app_ensure_caret_visible(a);
    app_reset_caret(a);
    app_refresh_title(a);
    if (after) app_run_compile(a);
    if (a->pending != PEND_NONE) app_execute_pending(a);
    app_update_hover(a);
    a->dirty = 1;
}

static void app_execute_pending(App *a) {
    int p = a->pending;
    a->pending = PEND_NONE;
    if (p == PEND_QUIT) {
        a->running = 0;
        return;
    }
    if (p == PEND_NEW) {
        a->preview = 0;
        a->panel_open = 0;
        preview_free(a);
        editor_new(&a->ed, "untitled.c");
        a->ed_scroll_x = 0.0f;
        a->ed_scroll_y = 0.0f;
        app_update_geom(a);
        app_reset_caret(a);
        app_message(a, "New file");
        app_refresh_title(a);
        app_update_hover(a);
        a->dirty = 1;
        return;
    }
    if (p == PEND_OPEN_FILE) {
        char path[1024];
        snprintf(path, sizeof(path), "%s", a->pending_path);
        app_open_path(a, path);
    }
}

static void app_confirm_save(App *a) {
    if (!a->confirm.open) return;
    a->confirm.open = 0;
    app_update_hover(a);
    if (a->ed.has_path) {
        if (app_save_current(a) == 0) {
            app_execute_pending(a);
        } else {
            /* Could not save: keep the pending action and ask again. */
            a->confirm.open = 1;
        }
    } else {
        save_prompt_open(a, 0);
    }
}

static void app_confirm_discard(App *a) {
    if (!a->confirm.open) return;
    a->confirm.open = 0;
    app_execute_pending(a);
}

static void app_confirm_cancel(App *a) {
    if (!a->confirm.open) return;
    a->confirm.open = 0;
    a->pending = PEND_NONE;
    app_update_hover(a);
    app_reset_caret(a);
    a->dirty = 1;
}

static void app_confirm_set(App *a, int pending, const char *path, const char *headline) {
    a->pending = pending;
    if (path) snprintf(a->pending_path, sizeof(a->pending_path), "%s", path);
    else a->pending_path[0] = '\0';
    a->confirm.open = 1;
    snprintf(a->confirm.headline, sizeof(a->confirm.headline), "%s", headline);
    a->picker.open = 0;
    a->save.open = 0;
    app_update_hover(a);
    app_reset_caret(a);
    a->dirty = 1;
}

static void app_request_new(App *a) {
    if (a->ed.dirty) app_confirm_set(a, PEND_NEW, NULL, "Save before starting a new file?");
    else {
        a->pending = PEND_NEW;
        app_execute_pending(a);
    }
}

static void app_request_quit(App *a) {
    if (a->ed.dirty) app_confirm_set(a, PEND_QUIT, NULL, "Save before quitting?");
    else a->running = 0;
}

static void app_request_open(App *a, const char *path) {
    if (a->ed.dirty) app_confirm_set(a, PEND_OPEN_FILE, path, "Save before opening another file?");
    else app_open_path(a, path);
}

static void app_open_path(App *a, const char *path) {
    char err[320];
    if (editor_load(&a->ed, path, err, sizeof(err)) != 0) {
        app_message_dur(a, 4.5, "%s", err);
        app_update_hover(a);
        a->dirty = 1;
        return;
    }
    a->pending = PEND_NONE;
    a->ed_scroll_x = 0.0f;
    a->ed_scroll_y = 0.0f;
    a->preview = 0;
    a->panel_open = 0;
    a->pv_scroll = 0.0f;
    preview_free(a);
    app_update_geom(a);
    if (a->ed.lang == LANG_MARKDOWN) {
        a->preview = 1;
        preview_build(a);
        a->pv_scroll = 0.0f;
        app_update_geom(a);
    } else {
        app_ensure_caret_visible(a);
    }
    app_reset_caret(a);
    app_refresh_title(a);
    app_message(a, "Opened %s", a->ed.name);
    app_update_hover(a);
    a->dirty = 1;
}

/* ------------------------------------------------------------------ */
/* Picker events                                                       */
/* ------------------------------------------------------------------ */

static void picker_dir_up(Picker *p) {
    char *slash = (char *)ep_path_sep(p->dir);
    if (!slash) return;
#if EDITPRETTY_WINDOWS_PATHS
    if (slash == p->dir + 2 && p->dir[1] == ':') {
        if (slash[1] == '\0') return;
        slash[1] = '\0';
        return;
    }
#endif
    if (slash == p->dir) p->dir[1] = '\0';
    else *slash = '\0';
}

static void picker_activate(App *a) {
    Picker *p = &a->picker;
    if (p->nentries <= 0) return;
    picker_ensure_visible(p, p->rows);
    if (p->selected < 0 || p->selected >= p->nentries) return;
    PickerEntry *e = &p->entries[p->selected];
    if (strcmp(e->name, "..") == 0) {
        picker_dir_up(p);
        picker_scan(a);
        return;
    }
    char path[2048];
    ep_path_join(path, sizeof(path), p->dir, e->name);
    if (e->is_dir) {
        snprintf(p->dir, sizeof(p->dir), "%s", path);
        picker_scan(a);
        return;
    }
    p->open = 0;
    app_update_hover(a);
    app_request_open(a, path);
}

static void picker_key(App *a, unsigned int ks, unsigned int state) {
    Picker *p = &a->picker;
    PickerGeom g = picker_geom(a);
    p->rows = g.rows;
    (void)state;
    if (ks == 0xFF1Bu) { p->open = 0; app_update_hover(a); a->dirty = 1; return; }
    if (ks == 0xFF0Du || ks == 0xFF8Du) { picker_activate(a); a->dirty = 1; return; }
    if (ks == 0xFF08u) {
        if (!ep_path_root(p->dir)) {
            picker_dir_up(p);
            picker_scan(a);
        }
        a->dirty = 1;
        return;
    }
    if (p->nentries <= 0) return;
    if (ks == 0xFF52u) p->selected--;
    else if (ks == 0xFF54u) p->selected++;
    else if (ks == 0xFF55u) p->selected -= g.rows;
    else if (ks == 0xFF56u) p->selected += g.rows;
    else if (ks == 0xFF50u) p->selected = 0;
    else if (ks == 0xFF57u) p->selected = p->nentries - 1;
    else if (ks == 0xFF51u) { /* left: parent directory */ if (!ep_path_root(p->dir)) { picker_dir_up(p); picker_scan(a); } }
    else return;
    p->selected = clampi(p->selected, 0, p->nentries - 1);
    picker_ensure_visible(p, g.rows);
    p->hover = p->selected;
    a->dirty = 1;
}

static void picker_click(App *a, int mx, int my) {
    Picker *p = &a->picker;
    PickerGeom g = picker_geom(a);
    p->rows = g.rows;
    float cbx = g.mx + g.mw - 44.0f, cby = g.my + 15.0f;
    if (point_in((float)mx, (float)my, cbx, cby, 30.0f, 30.0f)) {
        p->open = 0;
        app_update_hover(a);
        a->dirty = 1;
        return;
    }
    if (!point_in((float)mx, (float)my, g.mx, g.my, g.mw, g.mh)) {
        p->open = 0;
        app_update_hover(a);
        a->dirty = 1;
        return;
    }
    if (point_in((float)mx, (float)my, g.list_x, g.list_y, g.list_w, g.list_h)) {
        int r = (int)(((float)my - g.list_y) / 36.0f);
        int idx = p->scroll + r;
        if (idx >= 0 && idx < p->nentries) {
            p->selected = idx;
            picker_activate(a);
        }
    }
}

static void picker_motion(App *a, int mx, int my) {
    Picker *p = &a->picker;
    PickerGeom g = picker_geom(a);
    if (point_in((float)mx, (float)my, g.list_x, g.list_y, g.list_w, g.list_h)) {
        int r = (int)(((float)my - g.list_y) / 36.0f);
        int idx = p->scroll + r;
        if (idx >= 0 && idx < p->nentries) {
            p->selected = idx;
            p->hover = idx;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Save prompt and confirm events                                      */
/* ------------------------------------------------------------------ */

static void save_prompt_key(App *a, unsigned int ks, unsigned int state) {
    SavePrompt *s = &a->save;
    int ctrl = (state & 4u) != 0;
    if (ks == 0xFF1Bu) { save_prompt_cancel(a); return; }
    if (ks == 0xFF0Du || ks == 0xFF8Du) { save_prompt_submit(a); return; }
    if (ctrl) {
        if (ks == 'u' || ks == 'U') { s->len = 0; s->cursor = 0; s->text[0] = '\0'; s->error[0] = '\0'; a->dirty = 1; }
        else if (ks == 'a' || ks == 'A') {
            /* move to the start; a second press is harmless */
            s->cursor = 0;
            a->dirty = 1;
        }
        return;
    }
    if (ks == 0xFF50u) { s->cursor = 0; a->dirty = 1; return; }
    if (ks == 0xFF57u) { s->cursor = s->len; a->dirty = 1; return; }
    if (ks == 0xFF51u) {
        if (s->cursor > 0) {
            s->cursor--;
            while (s->cursor > 0 && ((unsigned char)s->text[s->cursor] & 0xC0) == 0x80) s->cursor--;
        }
        a->dirty = 1; return;
    }
    if (ks == 0xFF53u) {
        if (s->cursor < s->len) {
            s->cursor++;
            while (s->cursor < s->len && ((unsigned char)s->text[s->cursor] & 0xC0) == 0x80) s->cursor++;
        }
        a->dirty = 1; return;
    }
    if (ks == 0xFF08u) {
        if (s->cursor > 0) {
            int prev = s->cursor - 1;
            while (prev > 0 && ((unsigned char)s->text[prev] & 0xC0) == 0x80) prev--;
            memmove(s->text + prev, s->text + s->cursor, (size_t)(s->len - s->cursor));
            s->len -= s->cursor - prev;
            s->cursor = prev;
            s->text[s->len] = '\0';
            s->error[0] = '\0';
        }
        a->dirty = 1; return;
    }
    if (ks == 0xFFFFu) {
        if (s->cursor < s->len) {
            int nx = s->cursor + 1;
            while (nx < s->len && ((unsigned char)s->text[nx] & 0xC0) == 0x80) nx++;
            memmove(s->text + s->cursor, s->text + nx, (size_t)(s->len - nx));
            s->len -= nx - s->cursor;
            s->text[s->len] = '\0';
            s->error[0] = '\0';
        }
        a->dirty = 1; return;
    }
    char u[8];
    int n = keysym_to_utf8(ks, u);
    if (n > 0) {
        if (s->len + n < (int)sizeof(s->text)) {
            memmove(s->text + s->cursor + n, s->text + s->cursor, (size_t)(s->len - s->cursor));
            memcpy(s->text + s->cursor, u, (size_t)n);
            s->len += n;
            s->cursor += n;
            s->text[s->len] = '\0';
            s->error[0] = '\0';
        }
        a->dirty = 1;
    }
}

static void save_prompt_click(App *a, int mx, int my) {
    SavePrompt *s = &a->save;
    SaveGeom g = save_geom(a);
    if (point_in((float)mx, (float)my, g.save_x, g.save_y, g.save_w, g.save_h)) {
        save_prompt_submit(a);
        return;
    }
    if (point_in((float)mx, (float)my, g.cancel_x, g.cancel_y, g.cancel_w, g.cancel_h)) {
        save_prompt_cancel(a);
        return;
    }
    if (point_in((float)mx, (float)my, g.in_x, g.in_y, g.in_w, g.in_h)) {
        int mpx = 13;
        float cell = font_glyph(FONT_MONO, mpx, 'M')->advance;
        if (cell <= 0.0f) cell = 8.0f;
        float prefix_w = 0.0f;
        if (s->len > 0) prefix_w = gfx_text_width(FONT_MONO, mpx, s->text, (size_t)s->cursor, 0.0f);
        float inner_w = g.in_w - 26.0f;
        float hscroll = prefix_w > inner_w - 12.0f ? prefix_w - (inner_w - 12.0f) : 0.0f;
        float target = ((float)mx - (g.in_x + 13.0f - hscroll)) / cell;
        if (target < 0.0f) target = 0.0f;
        int best = 0;
        float bestd = 1e9f;
        int col = 0;
        int p = 0;
        for (;;) {
            float d = fabsf((float)col - target);
            if (d < bestd) { bestd = d; best = p; }
            if (p >= s->len) break;
            unsigned char c = (unsigned char)s->text[p];
            col++;
            p++;
            while (p < s->len && ((unsigned char)s->text[p] & 0xC0) == 0x80) p++;
            (void)c;
        }
        s->cursor = best;
        a->dirty = 1;
        return;
    }
    if (!point_in((float)mx, (float)my, g.mx, g.my, g.mw, g.mh)) save_prompt_cancel(a);
}

static void confirm_key(App *a, unsigned int ks) {
    if (ks == 0xFF1Bu) { app_confirm_cancel(a); return; }
    if (ks == 0xFF0Du || ks == 0xFF8Du || ks == 's' || ks == 'S') { app_confirm_save(a); return; }
    if (ks == 'd' || ks == 'D') { app_confirm_discard(a); return; }
}

static void confirm_click(App *a, int mx, int my) {
    ConfirmGeom g = confirm_geom(a);
    if (point_in((float)mx, (float)my, g.save_x, g.save_y, g.save_w, g.save_h)) { app_confirm_save(a); return; }
    if (point_in((float)mx, (float)my, g.discard_x, g.discard_y, g.discard_w, g.discard_h)) { app_confirm_discard(a); return; }
    if (point_in((float)mx, (float)my, g.cancel_x, g.cancel_y, g.cancel_w, g.cancel_h)) { app_confirm_cancel(a); return; }
}

/* ------------------------------------------------------------------ */
/* Scrolling                                                           */
/* ------------------------------------------------------------------ */

static void editor_scroll_by(App *a, float dx, float dy) {
    a->ed_scroll_x = clampf(a->ed_scroll_x + dx, 0.0f, a->ed_max_scroll_x);
    a->ed_scroll_y = clampf(a->ed_scroll_y + dy, 0.0f, a->ed_max_scroll_y);
    app_update_geom(a);
    a->dirty = 1;
}

static void preview_scroll_by(App *a, float dy) {
    a->pv_scroll = clampf(a->pv_scroll + dy, 0.0f, a->pv_max_scroll);
    a->dirty = 1;
}

static void panel_scroll_by(App *a, float dy) {
    a->panel_scroll = clampf(a->panel_scroll + dy, 0.0f, a->panel_max_scroll);
    a->dirty = 1;
}

/* ------------------------------------------------------------------ */
/* Keyboard                                                            */
/* ------------------------------------------------------------------ */

static void app_after_editor_key(App *a) {
    app_update_geom(a);
    app_ensure_caret_visible(a);
    a->caret_visible = 1;
    a->caret_next = now_sec() + 0.53;
    app_refresh_title(a);
    a->dirty = 1;
}

static void app_handle_key(App *a, unsigned int ks, unsigned int state) {
    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    int alt = (state & 8u) != 0;
    Editor *ed = &a->ed;

    if (a->picker.open) { picker_key(a, ks, state); a->dirty = 1; return; }
    if (a->save.open) { save_prompt_key(a, ks, state); a->dirty = 1; return; }
    if (a->confirm.open) { confirm_key(a, ks); a->dirty = 1; return; }

    a->caret_visible = 1;
    a->caret_next = now_sec() + 0.53;

    /* function keys that work in both modes */
    if (ks == 0xFFC5u) { /* F8: build panel */
        if (!a->preview) {
            a->panel_open = !a->panel_open;
            app_update_geom(a);
            if (a->panel_open) app_ensure_caret_visible(a);
            a->dirty = 1;
        }
        return;
    }
    if (ks == 0xFFC3u) { app_toggle_preview(a); return; }           /* F6 */
    if (ks == 0xFFBFu) { app_toggle_theme(a); return; }            /* F2 */
    if (ks == 0xFFC6u) {                                            /* F9 */
        if (!a->preview) app_compile_prepare(a);
        return;
    }
    if (ks == 0xFF1Bu) {                                            /* Escape */
        if (a->preview) return;
        if (a->panel_open) {
            a->panel_open = 0;
            app_update_geom(a);
            app_ensure_caret_visible(a);
            a->dirty = 1;
        } else if (editor_has_selection(ed)) {
            ed->anchor = ed->cursor;
            a->dirty = 1;
        }
        return;
    }

    /* Ctrl shortcuts */
    if (ctrl) {
        unsigned int ck = ks;
        if (ck >= 'A' && ck <= 'Z') ck = ck - 'A' + 'a';
        if (ck == 'o') { picker_open_at(a, ed->dir[0] ? ed->dir : "."); return; }
        if (ck == 's') {
            if (shift) save_prompt_open(a, 0);
            else app_do_save(a);
            return;
        }
        if (ck == 'n') { app_request_new(a); return; }
        if (ck == 'q') { app_request_quit(a); return; }
        if (ck == 't') { app_toggle_theme(a); return; }
        if (ck == 'e') { app_toggle_preview(a); return; }
        if (ck == 'b') { if (!a->preview) app_compile_prepare(a); return; }
        if (ck == 'z') { if (!a->preview) { if (shift) editor_redo(ed); else editor_undo(ed); app_after_editor_key(a); } return; }
        if (ck == 'y') { if (!a->preview) { editor_redo(ed); app_after_editor_key(a); } return; }
        if (ck == 'a') { if (!a->preview) { editor_select_all(ed); app_after_editor_key(a); } return; }
        if (ck == 'c') {
            if (!a->preview && editor_has_selection(ed)) {
                size_t n = 0;
                const char *data;
                editor_copy(ed);
                data = editor_clipboard_data(&n);
                if (data && n > 0) {
                    if (x11_clipboard_set(data, n) == 0)
                        app_message(a, "Copied to the clipboard");
                    else
                        app_message_dur(a, 3.5, "Copied inside editpretty (system clipboard rejected the text)");
                }
            }
            return;
        }
        if (ck == 'x') {
            if (!a->preview && editor_has_selection(ed)) {
                size_t n = 0;
                const char *data;
                editor_cut(ed);
                data = editor_clipboard_data(&n);
                if (data && n > 0) {
                    if (x11_clipboard_set(data, n) == 0)
                        app_message(a, "Cut to the clipboard");
                    else
                        app_message_dur(a, 3.5, "Cut inside editpretty (system clipboard rejected the text)");
                }
                app_after_editor_key(a);
            }
            return;
        }
        if (ck == 'v') {
            if (!a->preview) {
                char *ext = NULL;
                size_t extlen = 0;
                int pasted = 0;
                if (x11_clipboard_get(&ext, &extlen) == 0 && ext && extlen > 0) {
                    /* Windows clipboard text may use CRLF and may carry NULs. */
                    char *clean = (char *)malloc(extlen + 1);
                    if (clean) {
                        size_t cn = 0;
                        for (size_t i = 0; i < extlen; i++) {
                            unsigned char c = (unsigned char)ext[i];
                            if (c == 0) continue;
                            if (c == '\r') {
                                if (i + 1 < extlen && ext[i + 1] == '\n') i++;
                                c = '\n';
                            }
                            clean[cn++] = (char)c;
                        }
                        if (cn > 0) {
                            editor_insert(ed, clean, cn);
                            pasted = 1;
                            app_message(a, "Pasted from the clipboard");
                        }
                        free(clean);
                    }
                }
                free(ext);
                if (!pasted && editor_has_clipboard()) {
                    size_t before = ed->len;
                    editor_paste(ed);
                    if (ed->len != before) {
                        pasted = 1;
                        app_message(a, "Pasted from editpretty's internal clipboard");
                    }
                }
                if (!pasted) app_message(a, "The clipboard has no text to paste");
                if (pasted) app_after_editor_key(a);
            }
            return;
        }
        if (ks == '=' || ks == '+' || ks == 0xFFABu) { app_zoom_step(a, +1); return; }
        if (ks == '-' || ks == '_' || ks == 0xFFADu) { app_zoom_step(a, -1); return; }
        if (ks == '0' || ks == 0xFFB0u) { app_zoom_reset(a); return; }
        /* other Ctrl combos (arrows, Home/End, PgUp/PgDn) fall through */
    }

    if (a->preview) {
        float page = (float)a->win_h - STATUS_H - TOPBAR_H - 70.0f;
        if (page < 80.0f) page = 80.0f;
        float dy = 0.0f;
        int jump = -1;
        if (ks == 0xFF52u || ks == 'k') dy = -64.0f;
        else if (ks == 0xFF54u || ks == 'j') dy = 64.0f;
        else if (ks == 0xFF55u) dy = -page;
        else if (ks == 0xFF56u) dy = page;
        else if (ks == ' ' && !shift) dy = page;
        else if (ks == ' ' && shift) dy = -page;
        else if (ks == 0xFF50u || ks == 'g') jump = 0;
        else if (ks == 0xFF57u || ks == 'G') jump = 1;
        else if (ks == 't' || ks == 'T') { app_toggle_theme(a); return; }
        else if (ks == 'q' || ks == 'Q') { app_request_quit(a); return; }
        else return;
        if (jump == 0) a->pv_scroll = 0.0f;
        else if (jump == 1) a->pv_scroll = a->pv_max_scroll;
        else a->pv_scroll = clampf(a->pv_scroll + dy, 0.0f, a->pv_max_scroll);
        a->dirty = 1;
        return;
    }

    /* ---- editor mode ---- */
    int page_rows = (int)(a->ed_text_h / a->ed_line_h);
    if (page_rows < 1) page_rows = 1;
    switch (ks) {
    case 0xFF09u: /* Tab */
    case 0xFE20u: /* ISO_Left_Tab */
        editor_tab(ed, ks == 0xFE20u ? 1 : shift);
        app_after_editor_key(a);
        return;
    case 0xFF0Du: /* Return */
    case 0xFF8Du: /* KP_Enter */
        editor_newline(ed);
        app_after_editor_key(a);
        return;
    case 0xFF08u: /* BackSpace */
        editor_backspace(ed);
        app_after_editor_key(a);
        return;
    case 0xFFFFu: /* Delete */
        editor_delete(ed);
        app_after_editor_key(a);
        return;
    case 0xFF51u: /* Left */
        editor_move(ed, ED_MOVE_LEFT, shift, ctrl, 0);
        app_after_editor_key(a);
        return;
    case 0xFF53u: /* Right */
        editor_move(ed, ED_MOVE_RIGHT, shift, ctrl, 0);
        app_after_editor_key(a);
        return;
    case 0xFF52u: /* Up */
        editor_move(ed, ED_MOVE_UP, shift, ctrl, 0);
        app_after_editor_key(a);
        return;
    case 0xFF54u: /* Down */
        editor_move(ed, ED_MOVE_DOWN, shift, ctrl, 0);
        app_after_editor_key(a);
        return;
    case 0xFF55u: /* Page Up */
        editor_move(ed, ED_MOVE_PAGEUP, shift, ctrl, page_rows);
        app_after_editor_key(a);
        return;
    case 0xFF56u: /* Page Down */
        editor_move(ed, ED_MOVE_PAGEDOWN, shift, ctrl, page_rows);
        app_after_editor_key(a);
        return;
    case 0xFF50u: /* Home */
        editor_move(ed, ED_MOVE_HOME, shift, ctrl, 0);
        app_after_editor_key(a);
        return;
    case 0xFF57u: /* End */
        editor_move(ed, ED_MOVE_END, shift, ctrl, 0);
        app_after_editor_key(a);
        return;
    default:
        break;
    }
    if (!ctrl && !alt) {
        char u[8];
        int n = keysym_to_utf8(ks, u);
        if (n > 0) {
            editor_type(ed, u, (size_t)n);
            app_after_editor_key(a);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Mouse                                                               */
/* ------------------------------------------------------------------ */

static void app_run_button(App *a, int id) {
    switch (id) {
    case BTN_OPEN: picker_open_at(a, a->ed.dir[0] ? a->ed.dir : "."); break;
    case BTN_SAVE: app_do_save(a); break;
    case BTN_COMPILE: app_compile_prepare(a); break;
    case BTN_TOGGLE_PREVIEW: app_toggle_preview(a); break;
    case BTN_THEME: app_toggle_theme(a); break;
    default: break;
    }
}

static void app_handle_click(App *a, unsigned int button, int x, int y, unsigned int state) {
    a->mouse_x = x;
    a->mouse_y = y;
    a->mouse_inside = 1;

    if (a->picker.open) {
        if (button == 4 || button == 5) {
            PickerGeom g = picker_geom(a);
            a->picker.selected += (button == 4) ? -3 : 3;
            picker_ensure_visible(&a->picker, g.rows);
            a->dirty = 1;
        } else if (button == 1) picker_click(a, x, y);
        return;
    }
    if (a->save.open) {
        if (button == 1) save_prompt_click(a, x, y);
        return;
    }
    if (a->confirm.open) {
        if (button == 1) confirm_click(a, x, y);
        return;
    }

    int shift = (state & 1u) != 0;

    if (button == 4 || button == 5 || button == 6 || button == 7) {
        if (a->preview) {
            if (button == 4) preview_scroll_by(a, -92.0f);
            else if (button == 5) preview_scroll_by(a, 92.0f);
            return;
        }
        if (a->panel_open && (float)y >= a->panel_y && (float)y <= a->panel_y + a->panel_h &&
            (float)x >= a->panel_x && (float)x <= a->panel_x + a->panel_w) {
            if (button == 4) panel_scroll_by(a, -57.0f);
            else if (button == 5) panel_scroll_by(a, 57.0f);
            return;
        }
        float dx = 0.0f, dy = 0.0f;
        int horiz = shift || button == 6 || button == 7;
        if (horiz) dx = (button == 4 || button == 6) ? -a->ed_cell_w * 4.0f : a->ed_cell_w * 4.0f;
        else dy = (button == 4) ? -a->ed_line_h * 3.0f : a->ed_line_h * 3.0f;
        if (button == 4 || button == 5 || button == 6 || button == 7) editor_scroll_by(a, dx, dy);
        return;
    }

    if (button != 1) return;
    a->mouse_down = 1;

    if ((float)y < TOPBAR_H) {
        int id = hit_topbar_btn(a, x, y);
        if (id) app_run_button(a, id);
        app_update_hover(a);
        return;
    }

    if (a->preview) return;

    /* build panel close button */
    if (hit_panel_close(a, x, y)) {
        a->panel_open = 0;
        app_update_geom(a);
        app_ensure_caret_visible(a);
        app_update_hover(a);
        a->dirty = 1;
        return;
    }

    /* editor scrollbar */
    int sb = hit_editor_sb(a, x, y);
    if (sb == 1) {
        a->drag_sb = 1;
        a->drag_off = (float)y - a->ed_sb_y;
        return;
    }
    if (sb == 2) {
        float avail = a->ed_sb_track_h - a->ed_sb_h;
        if (avail > 1.0f) {
            float ratio = clampf(((float)y - a->ed_sb_track_y - a->ed_sb_h * 0.5f) / avail, 0.0f, 1.0f);
            a->ed_scroll_y = ratio * a->ed_max_scroll_y;
            app_update_geom(a);
        }
        a->drag_sb = 1;
        a->drag_off = a->ed_sb_h * 0.5f;
        a->dirty = 1;
        return;
    }

    /* text area / gutter */
    if ((float)x >= a->ex_x && (float)x <= a->ex_x + a->ex_w - 12.0f &&
        (float)y >= a->ed_body_y && (float)y <= a->ed_clip_y1 + 2.0f) {
        size_t off = editor_offset_from_point(a, x, y);
        editor_set_cursor(&a->ed, off, shift);
        a->drag_text = 1;
        app_update_geom(a);
        app_ensure_caret_visible(a);
        app_reset_caret(a);
        app_refresh_title(a);
        a->dirty = 1;
    }
}

static void app_handle_motion(App *a, int x, int y) {
    a->mouse_x = x;
    a->mouse_y = y;
    a->mouse_inside = 1;
    if (a->picker.open) {
        picker_motion(a, x, y);
        app_update_hover(a);
        a->dirty = 1;
        return;
    }
    if (a->save.open || a->confirm.open) {
        app_update_hover(a);
        a->dirty = 1;
        return;
    }
    if (a->preview) {
        app_update_hover(a);
        a->dirty = 1;
        return;
    }
    if (a->drag_sb && a->mouse_down) {
        float avail = a->ed_sb_track_h - a->ed_sb_h;
        if (avail < 1.0f) avail = 1.0f;
        float ratio = clampf(((float)y - a->drag_off - a->ed_sb_track_y) / avail, 0.0f, 1.0f);
        a->ed_scroll_y = ratio * a->ed_max_scroll_y;
        app_update_geom(a);
    } else if (a->drag_text && a->mouse_down) {
        /* auto-scroll when dragging near the edges */
        if ((float)y < a->ed_text_y + 6.0f) a->ed_scroll_y -= a->ed_line_h;
        else if ((float)y > a->ed_clip_y1 - 6.0f) a->ed_scroll_y += a->ed_line_h;
        a->ed_scroll_y = clampf(a->ed_scroll_y, 0.0f, a->ed_max_scroll_y);
        app_update_geom(a);
        size_t off = editor_offset_from_point(a, x, y);
        editor_set_cursor(&a->ed, off, 1);
        app_update_geom(a);
        a->caret_visible = 1;
        a->caret_next = now_sec() + 0.53;
        app_refresh_title(a);
    }
    app_update_hover(a);
    a->dirty = 1;
}

/* ------------------------------------------------------------------ */
/* X11 events                                                          */
/* ------------------------------------------------------------------ */

/* Shared test hook: PRETTY_TEST_SYNTHETIC_ONLY=1; legacy per-app name kept. */
static int g_synthetic_only = 0;

static void app_handle_event(App *a, const X11Event *ev) {
    if (g_synthetic_only && !ev->synthetic &&
        (ev->type == 2 || ev->type == 3 || ev->type == 4 || ev->type == 5 ||
         ev->type == 6 || ev->type == 8))
        return;
    switch (ev->type) {
    case 2: /* KeyPress */
        app_handle_key(a, ev->keysym, ev->state);
        app_update_hover(a);
        a->dirty = 1;
        break;
    case 4: /* ButtonPress */
        app_handle_click(a, ev->detail, ev->x, ev->y, ev->state);
        app_update_hover(a);
        a->dirty = 1;
        break;
    case 5: /* ButtonRelease */
        if (ev->detail == 1) {
            a->mouse_down = 0;
            a->drag_text = 0;
            a->drag_sb = 0;
            a->dirty = 1;
        }
        break;
    case 6: /* MotionNotify */
        app_handle_motion(a, ev->x, ev->y);
        break;
    case 8: /* LeaveNotify */
        if (!a->mouse_down) {
            a->mouse_inside = 0;
            a->mouse_x = -1000;
            a->mouse_y = -1000;
            app_update_hover(a);
            a->dirty = 1;
        }
        break;
    case 22: /* ConfigureNotify */
        if (ev->width > 0 && ev->height > 0 &&
            (ev->width != a->win_w || ev->height != a->win_h)) {
            a->win_w = ev->width;
            a->win_h = ev->height;
            canvas_resize(&a->canvas, a->win_w, a->win_h);
            a->bg_valid = 0;
            if (a->preview && a->pv_has_layout) {
                float keep = a->pv_scroll;
                app_update_geom(a);
                preview_build(a);
                a->pv_scroll = clampf(keep, 0.0f, a->pv_max_scroll);
                app_update_geom(a);
            } else {
                app_update_geom(a);
                app_ensure_caret_visible(a);
            }
            app_update_hover(a);
            a->dirty = 1;
        }
        break;
    case 33: /* ClientMessage (WM_DELETE_WINDOW) */
        if (ev->detail == 1) app_request_quit(a);
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

static int parse_int_arg(const char *s, int *out) {
    char *end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || errno == ERANGE || v < -2147483647L || v > 2147483647L)
        return -1;
    *out = (int)v;
    return 0;
}

static int opt_value(int argc, char **argv, int *i, const char *name, const char **out) {
    if (*i + 1 >= argc) {
        fprintf(stderr, "editpretty: option %s requires a value\n", name);
        return -1;
    }
    const char *v = argv[(*i) + 1];
    if (v[0] == '-' && v[1] == '-' && v[2] != '\0') {
        fprintf(stderr, "editpretty: option %s requires a value (got %s)\n", name, v);
        return -1;
    }
    (*i)++;
    *out = v;
    return 0;
}

static void print_help(void) {
    printf("editpretty - a small code editor with syntax highlighting and an AndoC build button\n"
           "\n"
           "Usage: editpretty [options] [file]\n"
           "\n"
           "Options:\n"
           "  --theme light|dark    Start with the given theme (default: light)\n"
           "  --font-size N         Editor font size in pixels, 11..24 (default: 14)\n"
           "  --width N             Window width (default: 1180)\n"
           "  --height N            Window height (default: 820)\n"
           "  --compile             Save and compile the file with AndoC on startup\n"
           "  --picker DIR          Open the file picker on DIR at startup\n"
           "  --line N              Place the cursor on line N on startup (used by searchpretty)\n"
           "  --render OUT.png      Render offscreen to a PNG and exit (no X server needed)\n"
           "  --version             Print the version\n"
           "  --help                Show this help\n"
           "\n"
           "Editing:  arrows/Home/End/PageUp/PageDown move  Shift+arrows select  Tab/Shift+Tab indent\n"
           "          Ctrl+Z undo  Ctrl+Shift+Z / Ctrl+Y redo  Ctrl+C/X/V copy/cut/paste via the system clipboard\n"
           "Files:    Ctrl+O open  Ctrl+S save  Ctrl+Shift+S save as  Ctrl+N new  Ctrl+Q quit\n"
"Build:    F9 or Ctrl+B compile the open C/C++ source file  F8 toggle build output  Esc close output\n"
           "View:     F6 or Ctrl+E toggles the Markdown preview  F2 or Ctrl+T toggles the theme\n"
           "          Ctrl+= / Ctrl+- zoom (editor font size or preview zoom), Ctrl+0 resets\n"
           "Mouse:    click and drag to select, wheel scrolls, Shift+wheel scrolls sideways\n");
}

int main(int argc, char **argv) {
    const char *file = NULL;
    const char *render_out = NULL;
    const char *theme_opt = "light";
    const char *picker_dir = NULL;
    int width = 1180, height = 820, font_size = 14;
    int compile_on_start = 0;
    int start_line = 0;
    const char *val = NULL;

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) { print_help(); return 0; }
        else if (strcmp(arg, "--version") == 0) { printf("editpretty 1.0\n"); return 0; }
        else if (strcmp(arg, "--compile") == 0) compile_on_start = 1;
        else if (strcmp(arg, "--render") == 0) { if (opt_value(argc, argv, &i, arg, &val)) return 2; render_out = val; }
        else if (strcmp(arg, "--theme") == 0) { if (opt_value(argc, argv, &i, arg, &val)) return 2; theme_opt = val; }
        else if (strcmp(arg, "--font-size") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) return 2;
            if (parse_int_arg(val, &font_size) != 0) { fprintf(stderr, "editpretty: --font-size needs an integer (got %s)\n", val); return 2; }
        }
        else if (strcmp(arg, "--width") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) return 2;
            if (parse_int_arg(val, &width) != 0) { fprintf(stderr, "editpretty: --width needs an integer (got %s)\n", val); return 2; }
        }
        else if (strcmp(arg, "--height") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) return 2;
            if (parse_int_arg(val, &height) != 0) { fprintf(stderr, "editpretty: --height needs an integer (got %s)\n", val); return 2; }
        }
        else if (strcmp(arg, "--picker") == 0) { if (opt_value(argc, argv, &i, arg, &val)) return 2; picker_dir = val; }
        else if (strcmp(arg, "--line") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) return 2;
            if (parse_int_arg(val, &start_line) != 0 || start_line < 1) {
                fprintf(stderr, "editpretty: --line needs a positive line number (got %s)\n", val);
                return 2;
            }
        }
        else if (arg[0] == '-' && arg[1] != '\0') { fprintf(stderr, "editpretty: unknown option %s (try --help)\n", arg); return 2; }
        else if (!file) file = arg;
        else { fprintf(stderr, "editpretty: only one input file is supported (got %s and %s)\n", file, arg); return 2; }
    }
    if (strcmp(theme_opt, "light") != 0 && strcmp(theme_opt, "dark") != 0) {
        fprintf(stderr, "editpretty: --theme must be 'light' or 'dark'\n");
        return 2;
    }
    if (start_line > 0 && !file) {
        fprintf(stderr, "editpretty: --line needs a file to open\n");
        return 2;
    }
    width = clampi(width, 460, 10000);
    height = clampi(height, 380, 10000);
    font_size = clampi(font_size, 11, 24);

    if (font_init(NULL) != 0) {
        fprintf(stderr, "editpretty: could not load fonts (looked in Ubuntu/DejaVu and Windows system font folders)\n");
        return 1;
    }
    if (getenv("PRETTY_TEST_SYNTHETIC_ONLY") || getenv("EDITPRETTY_TEST_SYNTHETIC_ONLY"))
        g_synthetic_only = 1;
    compiler_init();

    App *app = (App *)calloc(1, sizeof(App));
    if (!app) { font_shutdown(); return 1; }
    app->win_w = width;
    app->win_h = height;
    app->th = (strcmp(theme_opt, "dark") == 0) ? THEME_DARK : THEME_LIGHT;
    app->fpx = font_size;
    app->pv_zoom = 1.0f;
    app->running = 1;
    app->caret_visible = 1;
    app->caret_next = now_sec() + 0.53;
    app->hover_sb = 0;
    editor_init(&app->ed);
    app_update_geom(app);

    if (file) {
        app_open_path(app, file);
        if (start_line > 0 && app->ed.nlines > 0) {
            int line = clampi(start_line - 1, 0, app->ed.nlines - 1);
            if (app->preview) {
                app->preview = 0;
                preview_free(app);
                app_update_geom(app);
            }
            app->ed.cursor = app->ed.anchor = editor_line_start(&app->ed, line);
            app->ed.preferred_col = -1;
            app->ed_scroll_x = 0.0f;
            app_ensure_caret_visible(app);
            app_reset_caret(app);
            app_message(app, "Opened %s at line %d", app->ed.name, line + 1);
            app_refresh_title(app);
            app->dirty = 1;
        }
    } else {
        app_message(app, "New file \xC2\xB7 Ctrl+O opens an existing file");
    }
    if (compile_on_start && !app->preview) app_compile_prepare(app);
    if (picker_dir) picker_open_at(app, picker_dir);

    if (render_out) {
        if (canvas_init(&app->canvas, app->win_w, app->win_h) != 0) {
            fprintf(stderr, "editpretty: out of memory\n");
            return 1;
        }
        app->bg_valid = 0;
        render_app(app);
        if (!stbi_write_png(render_out, app->win_w, app->win_h, 4, app->canvas.px, app->win_w * 4)) {
            fprintf(stderr, "editpretty: could not write %s\n", render_out);
            return 1;
        }
        printf("rendered %dx%d -> %s\n", app->win_w, app->win_h, render_out);
    } else {
        x11_set_wm_class("editpretty");
        if (x11_open(app->win_w, app->win_h, 460, 380, "editpretty") != 0) {
            fprintf(stderr, "editpretty: could not open the X11 display (is DISPLAY set?)\n");
            return 1;
        }
        app->window_open = 1;
        app->last_title[0] = '\0';
        app->win_w = x11_width();
        app->win_h = x11_height();
        canvas_init(&app->canvas, app->win_w, app->win_h);
        app->bg_valid = 0;
        app_update_geom(app);
        if (app->preview && app->pv_has_layout) {
            preview_build(app);
        } else {
            app_ensure_caret_visible(app);
        }
        app_refresh_title(app);
        app_update_hover(app);
        app->dirty = 1;

        double now = now_sec();
        for (;;) {
            if (!app->running) break;
            if (!app->preview && !any_modal(app)) {
                if (now >= app->caret_next) {
                    app->caret_visible = !app->caret_visible;
                    app->caret_next = now + 0.53;
                    app->dirty = 1;
                }
            } else if (!app->caret_visible) {
                app->caret_visible = 1;
                app->dirty = 1;
            }
            if (app->msg[0] && now >= app->msg_until) app->dirty = 1;

            if (app->dirty) {
                render_app(app);
                x11_present((const uint32_t *)app->canvas.px, app->win_w, app->win_h);
            }

            int timeout = 500;
            if (!app->preview && !any_modal(app) && app->window_open) {
                int rem = (int)((app->caret_next - now) * 1000.0);
                if (rem < 1) rem = 1;
                if (rem < timeout) timeout = rem;
            }
            if (app->msg[0] && now < app->msg_until) {
                int rem = (int)((app->msg_until - now) * 1000.0) + 1;
                if (rem < timeout) timeout = rem;
            }
            X11Event ev;
            int rc = x11_poll(&ev, timeout);
            if (rc < 0) break;
            if (rc == 0) { now = now_sec(); continue; }
            app_handle_event(app, &ev);
            while ((rc = x11_poll(&ev, 0)) == 1) app_handle_event(app, &ev);
            if (rc < 0) break;
            if (x11_take_expose()) app->dirty = 1;
            now = now_sec();
        }
        x11_close();
    }

    int exit_code = 0;
    preview_free(app);
    editor_free(&app->ed);
    free(app->console_text);
    compiler_free_result(&app->build);
    picker_free_entries(&app->picker);
    canvas_free(&app->canvas);
    canvas_free(&app->bg_cache);
    free(app);
    font_shutdown();
    return exit_code;
}
