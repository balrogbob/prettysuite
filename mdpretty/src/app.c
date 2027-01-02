/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - mdpretty: a pure-C Markdown viewer with a hand-drawn interface.
 *
 * Rendering is entirely software: a display list from layout.c is rasterized
 * into an RGBA canvas by gfx.c, and the raw X11 backend presents it. The same
 * code path can render offscreen to a PNG (--render) for screenshots/tests.
 */
#define _GNU_SOURCE
#include "font.h"
#include "gfx.h"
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

/* ------------------------------------------------------------------ */
/* Constants and small helpers                                         */
/* ------------------------------------------------------------------ */

#define TOPBAR_H 62.0f
#define SB_HIT_W 26.0f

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
    int selected;
    int scroll;
    int hover;
    int rows;           /* visible rows, updated by picker_geom */
    int msg;            /* 0 ok, 1 cannot open directory, 2 empty */
} Picker;

typedef struct {
    int win_w, win_h;
    Theme th;
    Canvas canvas;
    Canvas bg_cache;
    int bg_valid;

    MdDoc *doc;
    Layout layout;
    int has_layout;
    char file_path[1024];
    char base_dir[1024];
    char display_name[256];
    int is_builtin;
    double last_reload_mtime;

    float zoom;
    float scroll, scroll_target;
    float anim_from;
    double anim_start, anim_dur;
    int animating;

    int mouse_x, mouse_y;
    int mouse_inside;
    int mouse_down;
    int dragging_scroll;
    float drag_offset;

    int hover_btn;      /* 0 none, 1 open, 2 reload, 3 theme, 4 chip */
    int hover_link;     /* index into layout.links, or -1 */
    int hover_toc;      /* TOC index, or -1 */
    int hover_scrollbar;
    int cursor_hand;

    /* geometry */
    float topbar_h;
    float btn_open_x, btn_open_y, btn_open_w, btn_open_h;
    float btn_reload_x, btn_reload_y, btn_reload_w, btn_reload_h;
    float btn_theme_x, btn_theme_y, btn_theme_w, btn_theme_h;
    float chip_x, chip_y, chip_w, chip_h;
    float card_x, card_w, card_y0;
    float max_scroll;
    int sidebar_visible;
    float sidebar_x, sidebar_y, sidebar_w, toc_row_h, toc_top;
    int active_toc, toc_first, toc_rows;

    float sb_x, sb_y, sb_w, sb_h, sb_track_y, sb_track_h;
    int sb_track_hit;   /* 0 none, 1 thumb, 2 track */

    Picker picker;
    char toast[160];
    double toast_until;

    int window_open;
    int running;
    int dirty;
    unsigned long frames;
} App;

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static float ease_out_cubic(float t) {
    float u = 1.0f - clampf(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

static float centered_baseline(FontFace face, int px, float center_y) {
    int asc = font_ascent(face, px);
    int desc = font_descent(face, px);
    return floorf(center_y + (float)(asc - desc) * 0.5f + 0.5f);
}

static int point_in(float px, float py, float x, float y, float w, float h) {
    return px >= x && px < x + w && py >= y && py < y + h;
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

static int ends_with_ci(const char *s, const char *suffix) {
    size_t ls = strlen(s), lf = strlen(suffix);
    if (ls < lf) return 0;
    return lower_cmp(s + ls - lf, suffix) == 0;
}

static int is_md_name(const char *name) {
    return ends_with_ci(name, ".md") || ends_with_ci(name, ".markdown") ||
           ends_with_ci(name, ".mdown") || ends_with_ci(name, ".mkd") ||
           ends_with_ci(name, ".mdx") || ends_with_ci(name, ".txt") ||
           lower_cmp(name, "readme") == 0;
}

static void app_percent_decode(const char *src, char *dst, size_t cap) {
    size_t o = 0;
    for (size_t i = 0; src[i] && o + 1 < cap; i++) {
        if (src[i] == '%' && isxdigit((unsigned char)src[i + 1]) &&
            isxdigit((unsigned char)src[i + 2])) {
            int hi = isdigit((unsigned char)src[i + 1]) ? src[i + 1] - '0'
                     : (tolower((unsigned char)src[i + 1]) - 'a' + 10);
            int lo = isdigit((unsigned char)src[i + 2]) ? src[i + 2] - '0'
                     : (tolower((unsigned char)src[i + 2]) - 'a' + 10);
            dst[o++] = (char)((hi << 4) | lo);
            i += 2;
        } else {
            dst[o++] = src[i];
        }
    }
    dst[o] = '\0';
}

static void set_toast(App *a, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->toast, sizeof(a->toast), fmt, ap);
    va_end(ap);
    a->toast_until = now_sec() + 2.4;
}

/* ------------------------------------------------------------------ */
/* Drawing helpers (direct canvas)                                     */
/* ------------------------------------------------------------------ */

/* Draw text left aligned at x, truncating with an ellipsis to fit maxw.
 * Returns the drawn width. */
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

/* Draw text right-aligned so that its right edge is at x_right. */
static float draw_text_right(Canvas *c, FontFace face, int px, float x_right,
                             float baseline, uint32_t color, float alpha, float tracking,
                             const char *s) {
    float w = gfx_text_width(face, px, s, strlen(s), tracking);
    gfx_draw_text(c, face, px, x_right - w, baseline, color, alpha, s, strlen(s), tracking);
    return w;
}

static void draw_doc_icon(Canvas *c, float x, float y, uint32_t color, float alpha) {
    gfx_stroke_round_rect(c, x, y, 11.0f, 14.0f, 2.2f, 1.4f, color, alpha);
    gfx_fill_round_rect(c, x + 2.8f, y + 4.0f, 5.4f, 1.5f, 0.75f, color, alpha * 0.85f);
    gfx_fill_round_rect(c, x + 2.8f, y + 7.2f, 4.0f, 1.5f, 0.75f, color, alpha * 0.85f);
}

static void draw_folder_icon(Canvas *c, float x, float y, float s, uint32_t color, float alpha) {
    /* s is roughly the icon width; height is 0.76*s */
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

static void draw_reload_icon(Canvas *c, float cx, float cy, uint32_t color) {
    float r = 6.2f;
    float a0 = -55.0f * 3.14159265f / 180.0f;
    float a1 = 205.0f * 3.14159265f / 180.0f;
    const int segs = 18;
    float px = cx + cosf(a0) * r, py = cy + sinf(a0) * r;
    for (int i = 1; i <= segs; i++) {
        float t = a0 + (a1 - a0) * (float)i / (float)segs;
        float nx = cx + cosf(t) * r, ny = cy + sinf(t) * r;
        gfx_draw_line(c, px, py, nx, ny, 2.0f, color, 0.95f);
        px = nx; py = ny;
    }
    /* Arrow head at the end of the arc (clockwise tangent). */
    float tx = -sinf(a1), ty = cosf(a1);
    float bx = -tx, by = -ty; /* back along the arc */
    for (int s = -1; s <= 1; s += 2) {
        float ang = (float)s * 0.62f;
        float rx = bx * cosf(ang) - by * sinf(ang);
        float ry = bx * sinf(ang) + by * cosf(ang);
        gfx_draw_line(c, cx + cosf(a1) * r, cy + sinf(a1) * r,
                      cx + cosf(a1) * r + rx * 4.6f, cy + sinf(a1) * r + ry * 4.6f,
                      2.0f, color, 0.95f);
    }
}

static void draw_close_icon(Canvas *c, float cx, float cy, float size, uint32_t color, float alpha) {
    gfx_draw_line(c, cx - size, cy - size, cx + size, cy + size, 1.9f, color, alpha);
    gfx_draw_line(c, cx + size, cy - size, cx - size, cy + size, 1.9f, color, alpha);
}

static void draw_button_bg(App *a, float x, float y, float w, float h, int hovered, int radius) {
    const Theme *th = &a->th;
    Canvas *c = &a->canvas;
    uint32_t bg = hovered ? th->button_hover : th->button_bg;
    gfx_fill_round_rect(c, x, y, w, h, (float)radius, bg, 1.0f);
    gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, (float)radius - 0.5f,
                          1.0f, th->button_border, 0.95f);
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
    /* Very faint decorative rings in the upper-right corner. */
    for (int i = 0; i < 3; i++) {
        float rr = 150.0f + (float)i * 58.0f;
        float cx = W - 70.0f, cy = 10.0f;
        const int segs = 64;
        float px = cx + cosf(0.35f) * rr, py = cy + sinf(0.35f) * rr;
        for (int k = 1; k <= segs; k++) {
            float ang = 0.35f + (3.14159265f * 0.5f) * (float)k / (float)segs;
            float nx = cx + cosf(ang) * rr, ny = cy + sinf(ang) * rr;
            gfx_draw_line(c, px, py, nx, ny, 1.0f, th->ink,
                          th->dark ? 0.035f : 0.040f);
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
/* Layout / geometry                                                   */
/* ------------------------------------------------------------------ */

static void choose_card_geometry(int sidebar, int W, float *out_x, float *out_w) {
    float w = (float)W;
    if (sidebar) {
        float side_x = 38.0f, side_w = 220.0f, sep_x = side_x + side_w + 20.0f;
        float area_x = sep_x + 26.0f;
        float area_w = w - area_x - 36.0f;
        if (area_w < 360.0f) area_w = 360.0f;
        float card_w = area_w > 840.0f ? 840.0f : area_w;
        float extra = area_w - card_w;
        *out_x = floorf(area_x + extra * 0.5f + 0.5f);
        *out_w = floorf(card_w + 0.5f);
    } else {
        float margin = W >= 700 ? 36.0f : (W >= 480 ? 22.0f : 12.0f);
        float card_w = w - 2.0f * margin;
        if (card_w > 840.0f) card_w = 840.0f;
        if (card_w < 200.0f) card_w = w - 24.0f > 120.0f ? w - 24.0f : 120.0f;
        *out_x = floorf((w - card_w) * 0.5f + 0.5f);
        *out_w = floorf(card_w + 0.5f);
    }
}

static void clamp_scroll(App *a) {
    if (a->max_scroll < 0.0f) a->max_scroll = 0.0f;
    a->scroll = clampf(a->scroll, 0.0f, a->max_scroll);
    a->scroll_target = clampf(a->scroll_target, 0.0f, a->max_scroll);
}

static void app_compute_topbar(App *a) {
    float W = (float)a->win_w;
    a->topbar_h = TOPBAR_H;
    a->btn_theme_w = 36.0f; a->btn_theme_h = 36.0f;
    a->btn_theme_x = W - 20.0f - a->btn_theme_w; a->btn_theme_y = 13.0f;
    a->btn_reload_w = 36.0f; a->btn_reload_h = 36.0f;
    a->btn_reload_x = a->btn_theme_x - 8.0f - a->btn_reload_w; a->btn_reload_y = 13.0f;
    float open_w = W >= 1000.0f ? 148.0f : (W >= 780.0f ? 102.0f : 40.0f);
    a->btn_open_w = open_w; a->btn_open_h = 36.0f;
    a->btn_open_x = a->btn_reload_x - 10.0f - open_w; a->btn_open_y = 13.0f;

    int px = 17;
    float brand_w = gfx_text_width(FONT_SANS_BOLD, px, "mdpretty", 8, -0.1f);
    float chip_x = 22.0f + 34.0f + 10.0f + brand_w + 15.0f + 15.0f;
    float right = a->btn_open_x - 14.0f;
    const char *nm = a->display_name[0] ? a->display_name : "Welcome";
    float tw = gfx_text_width(FONT_SANS_BOLD, 12, nm, strlen(nm), 0.0f);
    float desired = tw + 12.0f + 6.0f + 14.0f + 16.0f;
    if (desired > 330.0f) desired = 330.0f;
    float avail = right - chip_x;
    if (avail > 230.0f) avail = 230.0f;
    if (avail < 62.0f) {
        a->chip_x = chip_x; a->chip_y = 16.0f; a->chip_w = 0.0f; a->chip_h = 30.0f;
    } else {
        a->chip_x = chip_x; a->chip_y = 16.0f;
        a->chip_w = desired < avail ? desired : avail;
        a->chip_h = 30.0f;
    }
}

/* Recompute sidebar/toc/scrollbar info; assumes layout and card geometry set. */
static void app_update_sidebar(App *a) {
    a->sidebar_visible = (a->win_w >= 1120 && a->layout.ntoc >= 2);
    a->hover_toc = -1;
    a->sidebar_x = 38.0f;
    a->sidebar_y = TOPBAR_H + 36.0f;
    a->sidebar_w = 220.0f;
    a->toc_row_h = 31.0f;
    a->toc_top = a->sidebar_y + 30.0f;
    a->active_toc = 0;
    a->toc_rows = 1;
    if (!a->sidebar_visible) { a->toc_first = 0; return; }
    int ntoc = a->layout.ntoc;
    float threshold = a->scroll + 100.0f;
    for (int i = 0; i < ntoc; i++) {
        if (a->layout.toc[i].y <= threshold) a->active_toc = i;
    }
    float avail_h = (float)a->win_h - a->toc_top - 22.0f;
    int rows = (int)(avail_h / a->toc_row_h);
    if (rows < 1) rows = 1;
    if (rows > ntoc) rows = ntoc;
    a->toc_rows = rows;
    if (a->toc_first > ntoc - rows) a->toc_first = ntoc - rows;
    if (a->toc_first < 0) a->toc_first = 0;
    if (a->active_toc < a->toc_first) a->toc_first = a->active_toc;
    if (a->active_toc >= a->toc_first + rows) a->toc_first = a->active_toc - rows + 1;
    if (a->toc_first < 0) a->toc_first = 0;
    if (a->toc_first > ntoc - rows) a->toc_first = ntoc - rows;
    if (a->toc_first < 0) a->toc_first = 0;
}

static void app_update_scrollbar(App *a) {
    a->sb_x = (float)a->win_w - 19.0f;
    a->sb_w = 6.0f;
    a->sb_track_y = TOPBAR_H + 14.0f;
    a->sb_track_h = (float)a->win_h - TOPBAR_H - 28.0f;
    if (a->sb_track_h < 20.0f) a->sb_track_h = 20.0f;
    if (a->max_scroll <= 0.5f) {
        a->sb_h = 0.0f; a->sb_y = a->sb_track_y;
    } else {
        float viewport = (float)a->win_h - TOPBAR_H;
        float total = a->max_scroll + viewport;
        float th = a->sb_track_h * viewport / total;
        if (th < 42.0f) th = 42.0f;
        if (th > a->sb_track_h) th = a->sb_track_h;
        a->sb_h = th;
        a->sb_y = a->sb_track_y + (a->sb_track_h - th) * (a->scroll / a->max_scroll);
    }
}

static void app_rebuild_layout(App *a) {
    if (!a->doc) return;
    if (a->has_layout) layout_free(&a->layout);
    a->has_layout = 1;
    float cx = 0.0f, cw = 400.0f;
    int trial_sidebar = a->win_w >= 1120;
    choose_card_geometry(trial_sidebar, a->win_w, &cx, &cw);
    layout_build(&a->layout, a->doc, &a->th, a->base_dir, cw, a->zoom);
    if (trial_sidebar && a->layout.ntoc < 2) {
        layout_free(&a->layout);
        choose_card_geometry(0, a->win_w, &cx, &cw);
        layout_build(&a->layout, a->doc, &a->th, a->base_dir, cw, a->zoom);
    }
    int use_sidebar = (a->layout.ntoc >= 2 && a->win_w >= 1120);
    choose_card_geometry(use_sidebar, a->win_w, &cx, &cw);
    a->card_x = cx;
    a->card_w = cw;
    a->card_y0 = TOPBAR_H + 22.0f;
    a->max_scroll = a->card_y0 + a->layout.height + 26.0f - (float)a->win_h;
    if (a->max_scroll < 0.0f) a->max_scroll = 0.0f;
    clamp_scroll(a);
    app_compute_topbar(a);
    app_update_sidebar(a);
    app_update_scrollbar(a);
}

/* ------------------------------------------------------------------ */
/* Scrolling                                                           */
/* ------------------------------------------------------------------ */

static void scroll_animate_to(App *a, float target, double dur) {
    target = clampf(target, 0.0f, a->max_scroll);
    a->scroll_target = target;
    a->anim_from = a->scroll;
    a->anim_start = now_sec();
    a->anim_dur = dur;
    a->animating = fabsf(target - a->scroll) > 0.4f && dur > 0.0005;
    if (!a->animating) a->scroll = target;
}

static void scroll_by(App *a, float delta, double dur) {
    float base = a->animating ? a->scroll_target : a->scroll;
    scroll_animate_to(a, base + delta, dur);
}

static void scroll_to_now(App *a, float v) {
    a->animating = 0;
    a->scroll = a->scroll_target = clampf(v, 0.0f, a->max_scroll);
}

static void scroll_update(App *a, double now) {
    if (!a->animating) return;
    float t = (float)((now - a->anim_start) / a->anim_dur);
    if (t >= 1.0f) {
        a->scroll = a->scroll_target;
        a->animating = 0;
        return;
    }
    if (t < 0.0f) t = 0.0f;
    float e = ease_out_cubic(t);
    a->scroll = a->anim_from + (a->scroll_target - a->anim_from) * e;
}

/* ------------------------------------------------------------------ */
/* File loading                                                        */
/* ------------------------------------------------------------------ */

static char *read_entire_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || n > 64L * 1024L * 1024L) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(buf); return NULL; }
    buf[n] = '\0';
    if (out_len) *out_len = (size_t)n;
    return buf;
}

#if defined(__ANDOC_WINDOWS__)
#define MDPRETTY_WINDOWS_PATHS 1
#else
#define MDPRETTY_WINDOWS_PATHS 0
#endif

static int path_is_absolute(const char *path) {
    if (!path || !path[0]) return 0;
#if MDPRETTY_WINDOWS_PATHS
    if (path[0] == '/' || path[0] == '\\') return 1;
    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        path[1] == ':')
        return 1;
    return 0;
#else
    return path[0] == '/';
#endif
}

static const char *last_path_sep(const char *path) {
    const char *s = strrchr(path, '/');
#if MDPRETTY_WINDOWS_PATHS
    {
        const char *b = strrchr(path, '\\');
        if (b && (!s || b > s)) s = b;
    }
#endif
    return s;
}

static int path_is_root(const char *path) {
#if MDPRETTY_WINDOWS_PATHS
    if (strcmp(path, "/") == 0) return 1;
    if (path[0] && path[1] == ':' &&
        (path[2] == '\0' || (path[2] == '/' && path[3] == '\0')))
        return 1;
    return 0;
#else
    return strcmp(path, "/") == 0;
#endif
}

static void path_slashes(char *path) {
#if MDPRETTY_WINDOWS_PATHS
    for (char *q = path; *q; q++) if (*q == '\\') *q = '/';
#else
    (void)path;
#endif
}

static void path_absolute(const char *path, char *out, size_t cap) {
    if (path_is_absolute(path)) {
        snprintf(out, cap, "%s", path);
        path_slashes(out);
        return;
    }
    char cwd[1024];
    if (!getcwd(cwd, sizeof(cwd))) cwd[0] = '\0';
    if (cwd[0]) snprintf(out, cap, "%s/%s", cwd, path);
    else snprintf(out, cap, "%s", path);
    path_slashes(out);
}

static void set_path_fields(App *a, const char *path) {
    if (!path || !path[0]) {
        a->file_path[0] = '\0';
        a->base_dir[0] = '\0';
        a->display_name[0] = '\0';
        return;
    }
    path_absolute(path, a->file_path, sizeof(a->file_path));
    /* Normalize simple "/./" and double slashes. */
    char norm[1024];
    size_t o = 0;
    for (size_t i = 0; a->file_path[i] && o + 1 < sizeof(norm); i++) {
        if (a->file_path[i] == '/' && o > 0 && norm[o - 1] == '/') continue;
        norm[o++] = a->file_path[i];
    }
    norm[o] = '\0';
    memcpy(a->file_path, norm, o + 1);
    const char *slash = last_path_sep(a->file_path);
    if (slash) {
        size_t dlen = (size_t)(slash - a->file_path);
#if MDPRETTY_WINDOWS_PATHS
        if (dlen == 2 && a->file_path[1] == ':') {
            a->base_dir[0] = a->file_path[0];
            a->base_dir[1] = ':';
            a->base_dir[2] = '/';
            a->base_dir[3] = '\0';
        } else
#endif
        if (dlen == 0) { a->base_dir[0] = '/'; a->base_dir[1] = '\0'; }
        else { if (dlen >= sizeof(a->base_dir)) dlen = sizeof(a->base_dir) - 1; memcpy(a->base_dir, a->file_path, dlen); a->base_dir[dlen] = '\0'; }
        snprintf(a->display_name, sizeof(a->display_name), "%s", slash + 1);
    } else {
        a->base_dir[0] = '.';
        a->base_dir[1] = '\0';
        snprintf(a->display_name, sizeof(a->display_name), "%s", a->file_path);
    }
}

static void app_refresh_title(App *a) {
    char title[512];
    if (a->display_name[0])
        snprintf(title, sizeof(title), "mdpretty \xE2\x80\x94 %s", a->display_name);
    else
        snprintf(title, sizeof(title), "mdpretty");
    if (a->window_open) x11_set_title(title);
}

static void app_load_markdown(App *a, const char *src, size_t len, const char *path,
                              const char *display_name, int reset_view) {
    MdDoc *doc = md_parse(src, len);
    if (!doc) {
        set_toast(a, "Out of memory while parsing");
        return;
    }
    if (a->has_layout) { layout_free(&a->layout); a->has_layout = 0; }
    if (a->doc) { md_free(a->doc); a->doc = NULL; }
    a->doc = doc;
    if (path && path[0]) {
        set_path_fields(a, path);
    } else {
        a->file_path[0] = '\0';
        char cwd[1024];
        if (!getcwd(cwd, sizeof(cwd))) cwd[0] = '.', cwd[1] = '\0';
        snprintf(a->base_dir, sizeof(a->base_dir), "%s", cwd);
        snprintf(a->display_name, sizeof(a->display_name), "%s",
                 display_name ? display_name : "Welcome");
    }
    struct stat st;
    a->last_reload_mtime = (path && path[0] && stat(a->file_path, &st) == 0)
                               ? (double)st.st_mtime : 0.0;
    if (reset_view) scroll_to_now(a, 0.0f);
    a->animating = 0;
    app_rebuild_layout(a);
    app_refresh_title(a);
    a->dirty = 1;
}

static void app_load_error(App *a, const char *path, const char *why) {
    char md[2048];
    char clean[512];
    snprintf(clean, sizeof(clean), "%s", path ? path : "(unknown)");
    for (char *q = clean; *q; q++) if (*q == '`') *q = '\'';
    snprintf(md, sizeof(md),
             "# Could not open that file\n\n"
             "`%s`\n\n"
             "%s\n\n"
             "Check that the file exists and is readable, then press **Ctrl+O** to pick another one.",
             clean, why ? why : "The file could not be read.");
    app_load_markdown(a, md, strlen(md), NULL, "Not found", 1);
}

static void app_open_file(App *a, const char *path) {
    char abs[1024];
    path_absolute(path, abs, sizeof(abs));
    struct stat st;
    if (stat(abs, &st) != 0) {
        app_load_error(a, abs, "The file does not exist, or its folder cannot be read.");
        set_toast(a, "Could not open %s", path);
        return;
    }
    if (S_ISDIR(st.st_mode)) {
        app_load_error(a, abs, "That path is a folder, not a Markdown file.");
        set_toast(a, "Could not open %s", path);
        return;
    }
    size_t len = 0;
    char *buf = read_entire_file(abs, &len);
    if (!buf) {
        app_load_error(a, abs, "The file could not be read. Check permissions or whether it is a directory.");
        set_toast(a, "Could not open %s", path);
        return;
    }
    app_load_markdown(a, buf, len, abs, NULL, 1);
    free(buf);
    set_toast(a, "Opened %s", a->display_name);
}

static void app_reload(App *a) {
    if (!a->file_path[0]) {
        set_toast(a, "Nothing to reload");
        return;
    }
    float keep = a->scroll;
    size_t len = 0;
    char *buf = read_entire_file(a->file_path, &len);
    if (!buf) {
        set_toast(a, "Could not reload %s", a->display_name);
        return;
    }
    app_load_markdown(a, buf, len, a->file_path, NULL, 0);
    free(buf);
    if (a->max_scroll < keep) keep = a->max_scroll;
    scroll_to_now(a, keep);
    set_toast(a, "Reloaded %s", a->display_name);
}

static const char *WELCOME_MD =
    "# Welcome to mdpretty\n\n"
    "A small Markdown viewer written in **pure C** with no GUI toolkit. "
    "Press **Ctrl+O** (or click *Open*) to browse for a `.md` file.\n\n"
    "> Drag the window edge to resize it. The layout reflows live, and the "
    "table of contents appears on wide windows.\n\n"
    "## Quick keys\n\n"
    "| Key | Action |\n"
    "| --- | --- |\n"
    "| `Ctrl+O` | Open a Markdown file |\n"
    "| `Ctrl+R` / `F5` | Reload the current file |\n"
    "| `T` | Toggle light / dark theme |\n"
    "| `Ctrl +` / `Ctrl -` | Zoom in / out |\n"
    "| `Space` / `Page Down` | Scroll down |\n"
    "| `Home` / `End` | Jump to top / bottom |\n\n"
    "## What it renders\n\n"
    "- **Headings, paragraphs, emphasis**, ~~strikethrough~~ and `inline code`\n"
    "- Fenced code blocks with syntax highlighting\n"
    "- Bullet, ordered and task lists with nesting\n"
    "- Blockquotes, tables, horizontal rules and local images\n"
    "- Links: internal anchors scroll to the heading, other links open externally\n\n"
    "```c\n"
    "#include <stdio.h>\n\n"
    "int main(void) {\n"
    "    printf(\"Hello, Markdown!\\n\");\n"
    "    return 0;\n"
    "}\n"
    "```\n\n"
    "---\n\n"
    "Open `docs/demo.md` in the project folder for a longer tour.\n";

/* ------------------------------------------------------------------ */
/* Picker                                                              */
/* ------------------------------------------------------------------ */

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
    if (!path_is_root(p->dir)) {
        PickerEntry e;
        memset(&e, 0, sizeof(e));
        snprintf(e.name, sizeof(e.name), "..");
        e.is_dir = 1;
        if (p->nentries >= p->centries) {
            int nc = p->centries ? p->centries * 2 : 32;
            PickerEntry *ne = (PickerEntry *)realloc(p->entries, (size_t)nc * sizeof(PickerEntry));
            if (ne) { p->entries = ne; p->centries = nc; }
        }
        if (p->nentries < p->centries) p->entries[p->nentries++] = e;
    }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (name[0] == '.') continue;
        char full[2048];
        {
            size_t dl = strlen(p->dir);
            int need_sep = dl > 0 && p->dir[dl - 1] != '/' && p->dir[dl - 1] != '\\';
            snprintf(full, sizeof(full), "%s%s%s", p->dir, need_sep ? "/" : "", name);
        }
        struct stat st;
        if (stat(full, &st) != 0) continue;
        int is_dir = S_ISDIR(st.st_mode);
        if (!is_dir && !is_md_name(name)) continue;
        PickerEntry e;
        memset(&e, 0, sizeof(e));
        snprintf(e.name, sizeof(e.name), "%s", name);
        e.is_dir = is_dir;
        e.size = (long)st.st_size;
        if (p->nentries >= p->centries) {
            int nc = p->centries ? p->centries * 2 : 32;
            PickerEntry *ne = (PickerEntry *)realloc(p->entries, (size_t)nc * sizeof(PickerEntry));
            if (!ne) break;
            p->entries = ne;
            p->centries = nc;
        }
        p->entries[p->nentries++] = e;
    }
    closedir(d);
    if (p->nentries > 0) qsort(p->entries, (size_t)p->nentries, sizeof(PickerEntry), picker_entry_cmp);
    if (p->nentries > 0 && strcmp(p->entries[0].name, "..") == 0 && p->nentries > 1)
        p->selected = 1;
    if (p->nentries == 0) p->msg = 2;
}

static void picker_open_at(App *a, const char *dir) {
    Picker *p = &a->picker;
    p->open = 1;
    snprintf(p->dir, sizeof(p->dir), "%s", (dir && dir[0]) ? dir : ".");
    path_slashes(p->dir);
    picker_scan(a);
    a->dirty = 1;
}

static void picker_close(App *a) {
    a->picker.open = 0;
    a->hover_link = -1;
    a->hover_toc = -1;
    a->dirty = 1;
}

static void picker_dir_up(Picker *p) {
    char *slash = (char *)last_path_sep(p->dir);
    if (!slash) return;
#if MDPRETTY_WINDOWS_PATHS
    if (slash == p->dir + 2 && p->dir[1] == ':') {
        if (slash[1] == '\0') return;
        slash[1] = '\0';
        return;
    }
#endif
    if (slash == p->dir) {
        p->dir[1] = '\0';
    } else {
        *slash = '\0';
    }
}

typedef struct {
    float mx, my, mw, mh;
    float list_x, list_y, list_w, list_h;
    int rows;
} PickerGeom;

static PickerGeom picker_geom(App *a) {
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

static void picker_ensure_visible(Picker *p, int rows) {
    if (rows < 1) rows = 1;
    if (p->nentries <= 0) { p->selected = 0; p->scroll = 0; return; }
    if (p->selected < 0) p->selected = 0;
    if (p->selected >= p->nentries) p->selected = p->nentries - 1;
    if (p->selected < p->scroll) p->scroll = p->selected;
    if (p->selected >= p->scroll + rows) p->scroll = p->selected - rows + 1;
    if (p->scroll > p->nentries - rows) p->scroll = p->nentries - rows;
    if (p->scroll < 0) p->scroll = 0;
}

static void picker_activate(App *a) {
    Picker *p = &a->picker;
    if (p->nentries <= 0 || p->selected < 0 || p->selected >= p->nentries) return;
    PickerEntry *e = &p->entries[p->selected];
    if (strcmp(e->name, "..") == 0) {
        picker_dir_up(p);
        picker_scan(a);
        return;
    }
    char path[2048];
    snprintf(path, sizeof(path), "%s%s%s", p->dir, strcmp(p->dir, "/") == 0 ? "" : "/", e->name);
    if (e->is_dir) {
        snprintf(p->dir, sizeof(p->dir), "%s", path);
        picker_scan(a);
        picker_ensure_visible(p, p->rows);
        return;
    }
    picker_close(a);
    app_open_file(a, path);
}

static void fmt_size(long sz, char *buf, size_t cap) {
    if (sz < 1024) snprintf(buf, cap, "%ld B", sz);
    else if (sz < 1024L * 1024L) snprintf(buf, cap, "%.1f KB", (double)sz / 1024.0);
    else snprintf(buf, cap, "%.1f MB", (double)sz / (1024.0 * 1024.0));
}

static void draw_picker(App *a) {
    Picker *p = &a->picker;
    if (!p->open) return;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    PickerGeom g = picker_geom(a);
    p->rows = g.rows;
    picker_ensure_visible(p, g.rows);

    canvas_reset_clip(c);
    gfx_fill_rect(c, 0.0f, 0.0f, (float)a->win_w, (float)a->win_h, th->scrim,
                  th->dark ? 0.64f : 0.40f);

    gfx_shadow_round_rect(c, g.mx, g.my + 8.0f, g.mw, g.mh, 18.0f, 46.0f, 16.0f, th->shadow,
                          th->dark ? 0.55f : 0.30f);
    gfx_fill_round_rect(c, g.mx, g.my, g.mw, g.mh, 18.0f, th->card, 1.0f);
    gfx_stroke_round_rect(c, g.mx + 0.5f, g.my + 0.5f, g.mw - 1.0f, g.mh - 1.0f, 17.5f,
                          1.0f, th->border, 1.0f);

    /* Header */
    gfx_draw_text(c, FONT_SANS_BOLD, 17, g.mx + 24.0f, g.my + 30.0f, th->ink, 1.0f,
                  "Open a Markdown file", 20, 0.0f);
    draw_text_fit(c, FONT_MONO, 11, g.mx + 24.0f, g.my + 50.0f, g.mw - 84.0f, th->muted,
                  1.0f, 0.0f, p->dir);

    /* Close button */
    float cbx = g.mx + g.mw - 44.0f, cby = g.my + 15.0f;
    int close_hover = point_in((float)a->mouse_x, (float)a->mouse_y, cbx, cby, 30.0f, 30.0f);
    if (close_hover) gfx_fill_round_rect(c, cbx, cby, 30.0f, 30.0f, 8.0f, th->button_hover, 1.0f);
    draw_close_icon(c, cbx + 15.0f, cby + 15.0f, 5.0f, close_hover ? th->ink : th->muted, 1.0f);

    /* Divider under the header */
    gfx_fill_rect(c, g.mx + 16.0f, g.list_y - 8.0f, g.mw - 32.0f, 1.0f, th->border, 0.9f);

    /* List */
    canvas_set_clip(c, (int)g.list_x, (int)g.list_y, (int)(g.list_x + g.list_w), (int)(g.list_y + g.list_h));
    if (p->nentries == 0) {
        const char *msg = p->msg == 1 ? "Cannot open this folder" : "No Markdown files in this folder";
        float tw = gfx_text_width(FONT_SANS, 14, msg, strlen(msg), 0.0f);
        gfx_draw_text(c, FONT_SANS, 14, g.list_x + (g.list_w - tw) * 0.5f,
                      g.list_y + g.list_h * 0.5f, th->muted, 1.0f, msg, strlen(msg), 0.0f);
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
            if (e->is_dir) {
                draw_folder_icon(c, icon_x, cy - 8.5f, 18.0f, sel ? th->accent : th->accent, sel ? 1.0f : 0.80f);
            } else {
                draw_file_icon(c, icon_x - 1.0f, cy - 8.5f, sel ? th->accent : th->muted, 1.0f);
            }
            float name_x = rx + 44.0f;
            float right_reserve = 76.0f;
            draw_text_fit(c, e->is_dir ? FONT_SANS_BOLD : FONT_SANS, 14, name_x,
                          floorf(cy + 5.0f + 0.5f), rw - 44.0f - right_reserve,
                          sel ? th->ink : th->ink_soft, 1.0f, 0.0f, e->name);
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

    /* Small list scrollbar */
    if (p->nentries > g.rows) {
        float track_y = g.list_y + 6.0f, track_h = g.list_h - 12.0f;
        float th_h = track_h * (float)g.rows / (float)p->nentries;
        if (th_h < 28.0f) th_h = 28.0f;
        float th_y = track_y + (track_h - th_h) * (float)p->scroll / (float)(p->nentries - g.rows);
        gfx_fill_round_rect(c, g.list_x + g.list_w - 6.0f, th_y, 4.0f, th_h, 2.0f, th->scroll_thumb, 0.55f);
    }

    /* Footer */
    const char *hint = "\xE2\x86\x91\xE2\x86\x93 navigate   \xC2\xB7   Enter open   \xC2\xB7   Backspace up   \xC2\xB7   Esc close";
    draw_text_fit(c, FONT_SANS, 11, g.mx + 24.0f, g.my + g.mh - 15.0f, g.mw - 120.0f,
                  th->muted, 1.0f, 0.2f, hint);
    if (p->nentries > 0) {
        char cnt[48];
        snprintf(cnt, sizeof(cnt), "%d item%s", p->nentries - (strcmp(p->entries[0].name, "..") == 0 ? 1 : 0),
                 (p->nentries - (strcmp(p->entries[0].name, "..") == 0 ? 1 : 0)) == 1 ? "" : "s");
        draw_text_right(c, FONT_SANS_BOLD, 11, g.mx + g.mw - 22.0f, g.my + g.mh - 15.0f,
                        th->muted, 1.0f, 0.3f, cnt);
    }
}

static void picker_click(App *a, int mx, int my) {
    Picker *p = &a->picker;
    PickerGeom g = picker_geom(a);
    float cbx = g.mx + g.mw - 44.0f, cby = g.my + 15.0f;
    if (point_in((float)mx, (float)my, cbx, cby, 30.0f, 30.0f)) {
        picker_close(a);
        return;
    }
    if (!point_in((float)mx, (float)my, g.mx, g.my, g.mw, g.mh)) {
        picker_close(a);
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

static void picker_key(App *a, unsigned int keysym, unsigned int state) {
    Picker *p = &a->picker;
    PickerGeom g = picker_geom(a);
    p->rows = g.rows;
    (void)state;
    if (keysym == 0xFF1B) { picker_close(a); return; }
    if (keysym == 0xFF0D || keysym == 0xFF8D) { picker_activate(a); return; }
    if (keysym == 0xFF08) {
        if (strcmp(p->dir, "/") != 0) {
            picker_dir_up(p);
            picker_scan(a);
        }
        return;
    }
    if (p->nentries <= 0) return;
    if (keysym == 0xFF52) { if (p->selected > 0) p->selected--; }
    else if (keysym == 0xFF54) { if (p->selected < p->nentries - 1) p->selected++; }
    else if (keysym == 0xFF55) { p->selected -= g.rows; if (p->selected < 0) p->selected = 0; }
    else if (keysym == 0xFF56) { p->selected += g.rows; if (p->selected >= p->nentries) p->selected = p->nentries - 1; }
    else if (keysym == 0xFF50) { p->selected = 0; }
    else if (keysym == 0xFF57) { p->selected = p->nentries - 1; }
    else return;
    picker_ensure_visible(p, g.rows);
    a->dirty = 1;
}

/* ------------------------------------------------------------------ */
/* Hit testing                                                         */
/* ------------------------------------------------------------------ */

static float link_view_top(App *a) { return a->card_y0 - a->scroll; }

static int hit_link(App *a, int mx, int my) {
    if (!a->has_layout || my < (int)TOPBAR_H) return -1;
    float cx = (float)mx - a->card_x;
    float cy = (float)my - link_view_top(a);
    for (int i = 0; i < a->layout.nlinks; i++) {
        LinkRegion *r = &a->layout.links[i];
        if (cx >= r->x - 2.0f && cx <= r->x + r->w + 2.0f &&
            cy >= r->y - 1.0f && cy <= r->y + r->h + 1.0f)
            return i;
    }
    return -1;
}

static int hit_sidebar(App *a, int mx, int my) {
    if (!a->sidebar_visible) return -1;
    float x0 = a->sidebar_x - 16.0f, x1 = a->sidebar_x + a->sidebar_w + 8.0f;
    if ((float)mx < x0 || (float)mx > x1) return -1;
    float y = (float)my - a->toc_top;
    if (y < -4.0f) return -1;
    int r = (int)(y / a->toc_row_h);
    if (r < 0 || r >= a->toc_rows) return -1;
    int idx = a->toc_first + r;
    if (idx < 0 || idx >= a->layout.ntoc) return -1;
    return idx;
}

static int hit_scrollbar(App *a, int mx, int my) {
    if (a->max_scroll <= 0.5f) return 0;
    if ((float)mx < (float)a->win_w - SB_HIT_W || !a->mouse_inside) return 0;
    float y = (float)my;
    if (y < a->sb_track_y - 6.0f || y > a->sb_track_y + a->sb_track_h + 6.0f) return 0;
    if (y >= a->sb_y - 3.0f && y <= a->sb_y + a->sb_h + 3.0f) return 1;
    return 2;
}

static int hit_topbar(App *a, int mx, int my) {
    if (my >= (int)TOPBAR_H) return 0;
    if (point_in((float)mx, (float)my, a->btn_open_x, a->btn_open_y, a->btn_open_w, a->btn_open_h)) return 1;
    if (point_in((float)mx, (float)my, a->btn_reload_x, a->btn_reload_y, a->btn_reload_w, a->btn_reload_h)) return 2;
    if (point_in((float)mx, (float)my, a->btn_theme_x, a->btn_theme_y, a->btn_theme_w, a->btn_theme_h)) return 3;
    if (a->chip_w > 0.0f && point_in((float)mx, (float)my, a->chip_x, a->chip_y, a->chip_w, a->chip_h)) return 4;
    return 0;
}

static void app_update_hover(App *a) {
    int old_hand = a->cursor_hand;
    int btn = 0, link = -1, toc = -1;
    if (a->picker.open) {
        PickerGeom g = picker_geom(a);
        int over = a->mouse_inside && point_in((float)a->mouse_x, (float)a->mouse_y, g.mx, g.my, g.mw, g.mh);
        int clickable = over && (point_in((float)a->mouse_x, (float)a->mouse_y, g.list_x, g.list_y, g.list_w, g.list_h) ||
                                 point_in((float)a->mouse_x, (float)a->mouse_y, g.mx + g.mw - 44.0f, g.my + 15.0f, 30.0f, 30.0f));
        a->hover_btn = 0; a->hover_link = -1; a->hover_toc = -1; a->sb_track_hit = 0;
        a->cursor_hand = clickable || (over && a->picker.hover >= 0);
        if (a->cursor_hand != old_hand && a->window_open) x11_set_cursor(a->cursor_hand);
        return;
    }
    if (a->mouse_inside) {
        btn = hit_topbar(a, a->mouse_x, a->mouse_y);
        if (!btn) link = hit_link(a, a->mouse_x, a->mouse_y);
        if (!btn && link < 0) toc = hit_sidebar(a, a->mouse_x, a->mouse_y);
        a->sb_track_hit = hit_scrollbar(a, a->mouse_x, a->mouse_y);
    } else {
        a->sb_track_hit = 0;
    }
    a->hover_btn = btn;
    a->hover_link = link;
    a->hover_toc = toc;
    a->cursor_hand = (btn != 0) || (link >= 0) || (toc >= 0) || (a->sb_track_hit != 0) || a->dragging_scroll;
    if (a->cursor_hand != old_hand && a->window_open) x11_set_cursor(a->cursor_hand);
}

/* ------------------------------------------------------------------ */
/* Drawing the application                                             */
/* ------------------------------------------------------------------ */

static void draw_topbar(App *a) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    float W = (float)a->win_w, H = (float)a->win_h;
    float ch = a->topbar_h;

    gfx_fill_rect(c, 0.0f, 0.0f, W, ch, th->card, th->dark ? 0.86f : 0.86f);

    /* Brand mark: gradient tile with M and a down arrow. */
    float ix = 22.0f, iy = 14.0f, is = 34.0f;
    gfx_shadow_round_rect(c, ix, iy + 2.0f, is, is, 10.0f, 8.0f, 3.0f, th->shadow, th->dark ? 0.45f : 0.22f);
    uint32_t gtop = th->dark ? 0xFF9C70u : 0xE06A3E;
    uint32_t gbot = th->dark ? 0xF06E40u : 0xC34A26;
    gfx_fill_round_rect_gradient(c, ix, iy, is, is, 10.0f, gtop, gbot, 1.0f);
    gfx_fill_round_rect(c, ix + 0.75f, iy + 0.75f, is - 1.5f, 1.2f, 0.6f, 0xFFFFFF, 0.22f);
    gfx_draw_text(c, FONT_SANS_BOLD, 16, ix + 5.0f, iy + 22.0f, 0xFFFFFF, 1.0f, "M", 1, 0.0f);
    float ax = ix + 25.0f;
    gfx_draw_line(c, ax, iy + 9.5f, ax, iy + 22.5f, 2.3f, 0xFFFFFF, 0.98f);
    gfx_draw_line(c, ax - 4.2f, iy + 18.4f, ax, iy + 22.6f, 2.3f, 0xFFFFFF, 0.98f);
    gfx_draw_line(c, ax + 4.2f, iy + 18.4f, ax, iy + 22.6f, 2.3f, 0xFFFFFF, 0.98f);

    /* Brand name and divider */
    float brand_x = 22.0f + is + 10.0f;
    int bpx = 17;
    float b_cy = ch * 0.5f;
    gfx_draw_text(c, FONT_SANS_BOLD, bpx, brand_x, centered_baseline(FONT_SANS_BOLD, bpx, b_cy),
                  th->ink, 1.0f, "mdpretty", 8, -0.1f);
    float brand_w = gfx_text_width(FONT_SANS_BOLD, bpx, "mdpretty", 8, -0.1f);
    float div_x = brand_x + brand_w + 15.0f;
    gfx_fill_round_rect(c, div_x, 21.0f, 1.0f, 20.0f, 0.5f, th->border, 1.0f);

    /* File chip */
    if (a->chip_w > 20.0f) {
        int chip_hover = a->hover_btn == 4;
        gfx_fill_round_rect(c, a->chip_x, a->chip_y, a->chip_w, a->chip_h, 9.0f,
                            chip_hover ? th->button_hover : th->chip_bg, 1.0f);
        gfx_stroke_round_rect(c, a->chip_x + 0.5f, a->chip_y + 0.5f, a->chip_w - 1.0f,
                              a->chip_h - 1.0f, 8.5f, 1.0f, th->chip_border, 0.95f);
        draw_doc_icon(c, a->chip_x + 11.0f, a->chip_y + 8.0f, th->muted, 1.0f);
        const char *nm = a->display_name[0] ? a->display_name : "Welcome";
        draw_text_fit(c, FONT_SANS_BOLD, 12, a->chip_x + 28.0f,
                      centered_baseline(FONT_SANS_BOLD, 12, a->chip_y + a->chip_h * 0.5f),
                      a->chip_w - 40.0f, th->ink_soft, 1.0f, 0.0f, nm);
    }

    /* Theme button */
    int th_hover = a->hover_btn == 3;
    draw_button_bg(a, a->btn_theme_x, a->btn_theme_y, a->btn_theme_w, a->btn_theme_h, th_hover, 10);
    float tcx = a->btn_theme_x + a->btn_theme_w * 0.5f, tcy = a->btn_theme_y + a->btn_theme_h * 0.5f;
    if (th->dark) draw_sun_icon(c, tcx, tcy, th->ink_soft);
    else draw_moon_icon(c, tcx, tcy, th->ink_soft, th_hover ? th->button_hover : th->button_bg);

    /* Reload button */
    int rl_hover = a->hover_btn == 2;
    draw_button_bg(a, a->btn_reload_x, a->btn_reload_y, a->btn_reload_w, a->btn_reload_h, rl_hover, 10);
    draw_reload_icon(c, a->btn_reload_x + a->btn_reload_w * 0.5f, a->btn_reload_y + a->btn_reload_h * 0.5f,
                     rl_hover ? th->ink : th->ink_soft);

    /* Open button */
    int op_hover = a->hover_btn == 1;
    draw_button_bg(a, a->btn_open_x, a->btn_open_y, a->btn_open_w, a->btn_open_h, op_hover, 10);
    float obx = a->btn_open_x, oby = a->btn_open_y, obw = a->btn_open_w, obh = a->btn_open_h;
    if (obw >= 90.0f) {
        draw_folder_icon(c, obx + 13.0f, oby + 11.0f, 18.0f, th->accent, 1.0f);
        gfx_draw_text(c, FONT_SANS_BOLD, 13, obx + 37.0f, centered_baseline(FONT_SANS_BOLD, 13, oby + obh * 0.5f),
                      th->ink, 1.0f, "Open", 4, 0.0f);
        if (obw >= 140.0f) {
            const char *kc = "Ctrl O";
            float kw = gfx_text_width(FONT_SANS_BOLD, 10, kc, 6, 0.2f) + 16.0f;
            float kx = obx + obw - 10.0f - kw, ky = oby + (obh - 21.0f) * 0.5f;
            gfx_fill_round_rect(c, kx, ky, kw, 21.0f, 6.0f, th->chip_bg, 1.0f);
            gfx_stroke_round_rect(c, kx + 0.5f, ky + 0.5f, kw - 1.0f, 20.0f, 5.5f, 1.0f, th->chip_border, 0.95f);
            gfx_draw_text(c, FONT_SANS_BOLD, 10, kx + 8.0f, centered_baseline(FONT_SANS_BOLD, 10, ky + 10.5f),
                          th->muted, 1.0f, kc, 6, 0.2f);
        }
    } else {
        draw_folder_icon(c, obx + (obw - 18.0f) * 0.5f, oby + 11.0f, 18.0f, th->accent, 1.0f);
    }

    /* Bottom hairline and reading-progress bar. */
    gfx_fill_rect(c, 0.0f, ch - 1.0f, W, 1.0f, th->border, 0.95f);
    if (a->max_scroll > 0.5f) {
        float prog = clampf(a->scroll / a->max_scroll, 0.0f, 1.0f);
        if (prog > 0.001f) {
            gfx_fill_round_rect(c, 0.0f, ch - 2.5f, W * prog, 2.5f, 1.25f, th->accent, 0.95f);
        }
    }
    (void)H;
}

static void draw_sidebar(App *a) {
    if (!a->sidebar_visible) return;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    float x = a->sidebar_x, w = a->sidebar_w;

    /* Separator line between sidebar and document. */
    float sep_x = x + w + 21.0f;
    gfx_fill_rect(c, sep_x, TOPBAR_H + 34.0f, 1.0f, (float)a->win_h - TOPBAR_H - 62.0f, th->border, 0.75f);

    canvas_set_clip(c, (int)(x - 14.0f), (int)(TOPBAR_H + 1.0f), (int)(x + w + 12.0f), a->win_h);
    float hpx = 10.5f;
    int hp = 10;
    gfx_draw_text(c, FONT_SANS_BOLD, hp, x + 1.0f, floorf(a->toc_top - 14.0f + 0.5f),
                  th->accent, 1.0f, "ON THIS PAGE", 11, 1.5f);
    (void)hpx;

    for (int r = 0; r < a->toc_rows; r++) {
        int idx = a->toc_first + r;
        if (idx >= a->layout.ntoc) break;
        TocEntry *e = &a->layout.toc[idx];
        float ry = a->toc_top + (float)r * a->toc_row_h;
        int active = (idx == a->active_toc);
        int hover = (idx == a->hover_toc);
        if (hover && !active) {
            gfx_fill_round_rect(c, x - 10.0f, ry, w + 16.0f, 27.0f, 8.0f, th->button_hover, 0.75f);
        }
        if (active) {
            gfx_fill_round_rect(c, x - 13.0f, ry + 5.0f, 3.0f, 17.0f, 1.5f, th->accent, 1.0f);
        }
        float indent = (float)(e->level - 1) * 12.0f;
        int px = e->level == 1 ? 13 : (e->level == 2 ? 13 : 12);
        FontFace face = (active || e->level == 1) ? FONT_SANS_BOLD : FONT_SANS;
        uint32_t col = active ? th->ink : (hover ? th->ink_soft : th->muted);
        draw_text_fit(c, face, px, x + 2.0f + indent, floorf(ry + 19.0f + 0.5f), w - indent - 10.0f,
                      col, 1.0f, 0.0f, e->text);
    }
    canvas_reset_clip(c);
}

static void draw_document(App *a) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    if (!a->has_layout) return;
    Layout *lay = &a->layout;
    float card_x = a->card_x;
    float card_w = a->card_w;
    float card_y = link_view_top(a);
    float card_h = lay->height;
    float top = TOPBAR_H;
    float H = (float)a->win_h;

    canvas_set_clip(c, 0, (int)top, a->win_w, a->win_h);
    gfx_shadow_round_rect(c, card_x, card_y + 10.0f, card_w, card_h, 20.0f, 48.0f, 16.0f,
                          th->shadow, th->dark ? 0.55f : 0.20f);
    gfx_fill_round_rect(c, card_x, card_y, card_w, card_h, 20.0f, th->card, 1.0f);
    gfx_stroke_round_rect(c, card_x + 0.5f, card_y + 0.5f, card_w - 1.0f, card_h - 1.0f, 19.5f,
                          1.0f, th->card_border, 1.0f);

    /* Draw ops visible in the viewport (with a little overscan). */
    for (int i = 0; i < lay->nops; i++) {
        LayoutOp *op = &lay->ops[i];
        if (op->kind == OP_RECT) {
            float y = card_y + op->y;
            if (y + op->h < top - 2.0f || y > H + 2.0f) continue;
            float x = card_x + op->x;
            if (x + op->w < -2.0f || x > (float)a->win_w + 2.0f) continue;
            if (op->stroke)
                gfx_stroke_round_rect(c, x, y, op->w, op->h, op->r, op->thickness, op->color, op->alpha);
            else
                gfx_fill_round_rect(c, x, y, op->w, op->h, op->r, op->color, op->alpha);
        } else if (op->kind == OP_TEXT) {
            float y = card_y + op->y;
            if (y < top - 8.0f || y - (float)op->px * 1.5f > H + 8.0f) continue;
            float x = card_x + op->x;
            if (x > (float)a->win_w + 8.0f) continue;
            if (op->text && op->len > 0) {
                float xend = gfx_draw_text(c, op->face, op->px, x, y, op->color, op->alpha,
                                           op->text, (size_t)op->len, op->r);
                if (xend < -8.0f) continue;
                float tw = xend - x - (op->r != 0.0f ? op->r : 0.0f);
                if (op->underline) {
                    gfx_fill_round_rect(c, x, y + (float)op->px * 0.25f, tw,
                                        fmaxf(1.0f, 1.2f * a->zoom), 0.5f, th->accent, 0.55f);
                }
                if (op->strike) {
                    gfx_fill_round_rect(c, x, y - (float)op->px * 0.29f, tw,
                                        fmaxf(1.0f, 1.3f * a->zoom), 0.5f, op->color, 0.85f);
                }
            }
        } else if (op->kind == OP_IMAGE) {
            float y = card_y + op->y;
            if (y + op->h < top - 2.0f || y > H + 2.0f) continue;
            float x = card_x + op->x;
            gfx_draw_image_rounded(c, op->pixels, op->iw, op->ih, x, y, op->w, op->h,
                                   op->r, op->alpha);
        }
    }

    /* Emphasise the hovered link with a thicker underline. */
    if (a->hover_link >= 0 && a->hover_link < lay->nlinks) {
        LinkRegion *r = &lay->links[a->hover_link];
        float y = card_y + r->y + r->h - 2.5f;
        if (y > top && y < H) {
            gfx_fill_round_rect(c, card_x + r->x, y, r->w, 2.0f, 1.0f, th->accent_bright, 0.95f);
        }
    }
    canvas_reset_clip(c);
}

static void draw_scrollbar(App *a) {
    if (a->max_scroll <= 0.5f || a->sb_h <= 0.0f) return;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    int active = a->dragging_scroll || a->sb_track_hit == 1;
    int hover = a->sb_track_hit != 0;
    float w = active || hover ? 7.0f : 6.0f;
    float x = a->sb_x - (w - 6.0f) * 0.5f;
    uint32_t col = (active || hover) ? th->scroll_thumb_hover : th->scroll_thumb;
    gfx_fill_round_rect(c, x, a->sb_y, w, a->sb_h, w * 0.5f, col, active ? 0.95f : (hover ? 0.85f : 0.60f));

    /* While hovering or dragging, show the reading percentage in a small pill. */
    if (active || hover) {
        char pct[16];
        snprintf(pct, sizeof(pct), "%d%%", (int)floorf(clampf(a->scroll / a->max_scroll, 0.0f, 1.0f) * 100.0f + 0.5f));
        float tw = gfx_text_width(FONT_SANS_BOLD, 11, pct, strlen(pct), 0.2f);
        float pw = tw + 20.0f, ph = 25.0f;
        float px = (float)a->win_w - 34.0f - pw;
        float py = clampf(a->sb_y + a->sb_h * 0.5f - ph * 0.5f, TOPBAR_H + 8.0f, (float)a->win_h - ph - 8.0f);
        gfx_shadow_round_rect(c, px, py + 2.0f, pw, ph, 8.0f, 10.0f, 3.0f, th->shadow, 0.25f);
        gfx_fill_round_rect(c, px, py, pw, ph, 8.0f, th->toast_bg, 0.96f);
        gfx_draw_text(c, FONT_SANS_BOLD, 11, px + 10.0f, centered_baseline(FONT_SANS_BOLD, 11, py + ph * 0.5f),
                      th->toast_ink, 1.0f, pct, strlen(pct), 0.2f);
    }
}

static void draw_toast(App *a, double now) {
    if (!a->window_open || !a->toast[0] || now >= a->toast_until) return;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    float remain = (float)(a->toast_until - now);
    float alpha = remain < 0.35f ? clampf(remain / 0.35f, 0.0f, 1.0f) : 1.0f;
    float tw = gfx_text_width(FONT_SANS_BOLD, 12, a->toast, strlen(a->toast), 0.1f);
    float maxw = (float)a->win_w - 80.0f;
    if (tw > maxw) tw = maxw;
    float pw = tw + 36.0f, ph = 36.0f;
    float px = floorf(((float)a->win_w - pw) * 0.5f + 0.5f);
    float py = (float)a->win_h - 58.0f;
    gfx_shadow_round_rect(c, px, py + 2.0f, pw, ph, 11.0f, 16.0f, 5.0f, th->shadow, 0.30f * alpha);
    gfx_fill_round_rect(c, px, py, pw, ph, 11.0f, th->toast_bg, 0.96f * alpha);
    draw_text_fit(c, FONT_SANS_BOLD, 12, px + 18.0f, centered_baseline(FONT_SANS_BOLD, 12, py + ph * 0.5f),
                  tw, th->toast_ink, alpha, 0.1f, a->toast);
}

static void render_app(App *a) {
    if (!a->canvas.px || a->canvas.w != a->win_w || a->canvas.h != a->win_h) {
        if (canvas_resize(&a->canvas, a->win_w, a->win_h) != 0) return;
    }
    app_update_sidebar(a);
    app_update_scrollbar(a);
    ensure_bg_cache(a);
    if (a->bg_valid) {
        memcpy(a->canvas.px, a->bg_cache.px, (size_t)a->win_w * (size_t)a->win_h * 4u);
    } else {
        render_background(a, &a->canvas);
    }
    canvas_reset_clip(&a->canvas);
    draw_document(a);
    draw_sidebar(a);
    draw_scrollbar(a);
    draw_topbar(a);
    draw_toast(a, now_sec());
    if (a->picker.open) draw_picker(a);
    if (a->cursor_hand && a->window_open && a->frames == 0) x11_set_cursor(1);
    a->frames++;
    a->dirty = 0;
}

/* ------------------------------------------------------------------ */
/* Actions                                                             */
/* ------------------------------------------------------------------ */

static void toggle_theme(App *a) {
    a->th = a->th.dark ? THEME_LIGHT : THEME_DARK;
    a->bg_valid = 0;
    app_rebuild_layout(a);
    set_toast(a, a->th.dark ? "Dark theme" : "Light theme");
}

static void set_zoom(App *a, float nz) {
    if (nz < 0.85f) nz = 0.85f;
    if (nz > 1.45f) nz = 1.45f;
    if (fabsf(nz - a->zoom) < 0.001f) return;
    a->zoom = nz;
    float keep = a->scroll;
    app_rebuild_layout(a);
    scroll_to_now(a, keep);
    set_toast(a, "Zoom %d%%", (int)floorf(nz * 100.0f + 0.5f));
}

static void zoom_step(App *a, int dir) {
    static const float steps[] = {0.85f, 0.90f, 1.00f, 1.10f, 1.20f, 1.30f, 1.45f};
    int n = (int)(sizeof(steps) / sizeof(steps[0]));
    int best = 2;
    float bestd = 1e9f;
    for (int i = 0; i < n; i++) {
        float d = fabsf(steps[i] - a->zoom);
        if (d < bestd) { bestd = d; best = i; }
    }
    int ni = best + dir;
    if (ni < 0) ni = 0;
    if (ni >= n) ni = n - 1;
    set_zoom(a, steps[ni]);
}

static void follow_link(App *a, const LinkRegion *lr) {
    if (!lr || !lr->url) return;
    if (lr->is_anchor) {
        const char *want = lr->url + 1;
        for (int i = 0; i < a->layout.ntoc; i++) {
            if (lower_cmp(a->layout.toc[i].anchor, want) == 0) {
                scroll_animate_to(a, a->layout.toc[i].y - 30.0f, 0.34);
                return;
            }
        }
        /* Percent-decoded and lowercased comparison fallback. */
        char dec[256];
        app_percent_decode(want, dec, sizeof(dec));
        for (int i = 0; i < a->layout.ntoc; i++) {
            if (lower_cmp(a->layout.toc[i].anchor, dec) == 0) {
                scroll_animate_to(a, a->layout.toc[i].y - 30.0f, 0.34);
                return;
            }
        }
        return;
    }
    const char *u = lr->url;
    int has_scheme = strstr(u, "://") != NULL || strncmp(u, "mailto:", 7) == 0;
    if (!has_scheme) {
        /* Relative link to another Markdown file: open it in the viewer. */
        if (ends_with_ci(u, ".md") || ends_with_ci(u, ".markdown") || ends_with_ci(u, ".mdown")) {
            char rel[1024], full[2048];
            app_percent_decode(u, rel, sizeof(rel));
            snprintf(full, sizeof(full), "%s/%s", a->base_dir, rel);
            struct stat st;
            if (stat(full, &st) == 0 && !S_ISDIR(st.st_mode)) {
                app_open_file(a, full);
                return;
            }
        }
    }
    pid_t pid = fork();
    if (pid == 0) {
        execlp("xdg-open", "xdg-open", u, (char *)NULL);
        _exit(127);
    }
    set_toast(a, "Opening link in browser");
}

static void app_handle_click(App *a, unsigned int button, int x, int y) {
    if (button == 4 || button == 5) {
        float dir = button == 4 ? -1.0f : 1.0f;
        if (a->picker.open) {
            PickerGeom g = picker_geom(a);
            a->picker.selected += (int)dir * 3;
            picker_ensure_visible(&a->picker, g.rows);
            a->dirty = 1;
            return;
        }
        scroll_by(a, dir * 92.0f, 0.16);
        a->dirty = 1;
        return;
    }
    if (button != 1) return;
    a->mouse_down = 1;
    a->mouse_x = x; a->mouse_y = y;
    if (a->picker.open) { picker_click(a, x, y); app_update_hover(a); return; }
    int btn = hit_topbar(a, x, y);
    if (btn == 1 || btn == 4) { picker_open_at(a, a->base_dir[0] ? a->base_dir : "."); app_update_hover(a); return; }
    if (btn == 2) { app_reload(a); app_update_hover(a); return; }
    if (btn == 3) { toggle_theme(a); app_update_hover(a); return; }
    int sb = hit_scrollbar(a, x, y);
    if (sb == 1) {
        a->dragging_scroll = 1;
        a->drag_offset = (float)y - a->sb_y;
        a->animating = 0;
        return;
    }
    if (sb == 2) {
        float viewport = (float)a->win_h - TOPBAR_H;
        float total = a->max_scroll + viewport;
        float th = a->sb_track_h * viewport / total;
        if (th < 42.0f) th = 42.0f;
        float ratio = clampf(((float)y - a->sb_track_y - th * 0.5f) / (a->sb_track_h - th), 0.0f, 1.0f);
        scroll_to_now(a, ratio * a->max_scroll);
        a->dragging_scroll = 1;
        a->drag_offset = th * 0.5f;
        a->dirty = 1;
        return;
    }
    int toc = hit_sidebar(a, x, y);
    if (toc >= 0) {
        scroll_animate_to(a, a->layout.toc[toc].y - 30.0f, 0.32);
        a->dirty = 1;
        return;
    }
    int lk = hit_link(a, x, y);
    if (lk >= 0) {
        follow_link(a, &a->layout.links[lk]);
        a->dirty = 1;
        return;
    }
}

static void app_handle_motion(App *a, int x, int y) {
    a->mouse_x = x; a->mouse_y = y;
    if (a->dragging_scroll && a->mouse_down && a->max_scroll > 0.5f) {
        float avail = a->sb_track_h - a->sb_h;
        if (avail < 1.0f) avail = 1.0f;
        float ratio = clampf(((float)y - a->drag_offset - a->sb_track_y) / avail, 0.0f, 1.0f);
        scroll_to_now(a, ratio * a->max_scroll);
        a->dirty = 1;
    }
    if (a->picker.open) picker_motion(a, x, y);
    app_update_hover(a);
    a->dirty = 1;
}

static void app_handle_key(App *a, unsigned int keysym, unsigned int state) {
    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    (void)shift;
    if (a->picker.open) {
        if (ctrl && (keysym == 'o' || keysym == 'O')) return;
        picker_key(a, keysym, state);
        return;
    }
    float page = ((float)a->win_h - TOPBAR_H) * 0.86f;
    switch (keysym) {
    case 0xFF1B: /* Escape */
        if (a->animating) { a->animating = 0; a->scroll = a->scroll_target; a->dirty = 1; }
        return;
    case 0xFF52: /* Up */
    case 'k':
        scroll_by(a, -72.0f, 0.14); a->dirty = 1; return;
    case 0xFF54: /* Down */
    case 'j':
        scroll_by(a, 72.0f, 0.14); a->dirty = 1; return;
    case 0xFF55: /* Page Up */
        scroll_by(a, -page, 0.22); a->dirty = 1; return;
    case 0xFF56: /* Page Down */
        scroll_by(a, page, 0.22); a->dirty = 1; return;
    case ' ': /* Space */
        if (shift) scroll_by(a, -page, 0.22); else scroll_by(a, page, 0.22);
        a->dirty = 1; return;
    case 0xFF50: /* Home */
        scroll_animate_to(a, 0.0f, 0.26); a->dirty = 1; return;
    case 0xFF57: /* End */
    case 'G':
        scroll_animate_to(a, a->max_scroll, 0.30); a->dirty = 1; return;
    case 'g':
        scroll_animate_to(a, 0.0f, 0.26); a->dirty = 1; return;
    case 'd':
        if (!ctrl) { scroll_by(a, page * 0.5f, 0.16); a->dirty = 1; return; }
        break;
    case 'u':
        if (!ctrl) { scroll_by(a, -page * 0.5f, 0.16); a->dirty = 1; return; }
        break;
    default:
        break;
    }
    if (ctrl && (keysym == 'o' || keysym == 'O')) {
        picker_open_at(a, a->base_dir[0] ? a->base_dir : ".");
        return;
    }
    if (ctrl && (keysym == 'q' || keysym == 'Q')) { a->running = 0; return; }
    if (keysym == 0xFFC2) { app_reload(a); a->dirty = 1; return; } /* F5 */
    if (ctrl && (keysym == 'r' || keysym == 'R')) { app_reload(a); a->dirty = 1; return; }
    if (!ctrl && (keysym == 'r' || keysym == 'R')) { app_reload(a); a->dirty = 1; return; }
    if (!ctrl && (keysym == 't' || keysym == 'T')) { toggle_theme(a); a->dirty = 1; return; }
    if (!ctrl && (keysym == 'q' || keysym == 'Q')) { a->running = 0; return; }
    if (ctrl && (keysym == '=' || keysym == '+' || keysym == 0xFFAB)) { zoom_step(a, +1); a->dirty = 1; return; }
    if (ctrl && (keysym == '-' || keysym == 0xFFAD)) { zoom_step(a, -1); a->dirty = 1; return; }
    if (ctrl && (keysym == '0' || keysym == 0xFFB0)) { set_zoom(a, 1.0f); a->dirty = 1; return; }
    if (!ctrl && (keysym == '=' || keysym == '+')) { zoom_step(a, +1); a->dirty = 1; return; }
    if (!ctrl && (keysym == '-' || keysym == '_')) { zoom_step(a, -1); a->dirty = 1; return; }
    if (!ctrl && keysym == 0xFF0D) { /* Enter: no-op */ }
}

/* Shared test hook: ignore physical input when only synthetic X events are wanted. */
static int g_synthetic_only = 0;

static void app_handle_event(App *a, const X11Event *ev) {
    if (g_synthetic_only && !ev->synthetic &&
        (ev->type == 2 || ev->type == 3 || ev->type == 4 || ev->type == 5 ||
         ev->type == 6 || ev->type == 8))
        return;
    switch (ev->type) {
    case 2: /* KeyPress */
        app_handle_key(a, ev->keysym, ev->state);
        break;
    case 4: /* ButtonPress */
        a->mouse_inside = 1;
        app_handle_click(a, ev->detail, ev->x, ev->y);
        app_update_hover(a);
        a->dirty = 1;
        break;
    case 5: /* ButtonRelease */
        if (ev->detail == 1) {
            a->mouse_down = 0;
            a->dragging_scroll = 0;
            a->dirty = 1;
        }
        break;
    case 6: /* MotionNotify */
        a->mouse_inside = 1;
        app_handle_motion(a, ev->x, ev->y);
        break;
    case 8: /* LeaveNotify */
        if (!a->dragging_scroll) {
            a->mouse_inside = 0;
            a->mouse_x = -1000; a->mouse_y = -1000;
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
            app_rebuild_layout(a);
            app_update_hover(a);
            a->dirty = 1;
        }
        break;
    case 33: /* ClientMessage (WM_DELETE_WINDOW) */
        if (ev->detail == 1) a->running = 0;
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

static void print_help(void) {
    printf("mdpretty - a pure-C Markdown viewer\n"
           "\n"
           "Usage: mdpretty [options] [file.md]\n"
           "\n"
           "Options:\n"
           "  --theme light|dark    Start with the given theme (default: light)\n"
           "  --zoom PERCENT        Initial zoom, 85..145 (default: 100)\n"
           "  --width N             Window width (default: 1180)\n"
           "  --height N            Window height (default: 820)\n"
           "  --render OUT.png      Render offscreen to a PNG and exit (no X server needed)\n"
           "  --picker DIR          Open the file picker on DIR (useful with --render)\n"
           "  --scroll N            Initial scroll offset in pixels\n"
           "  --version             Print the version\n"
           "  --help                Show this help\n"
           "\n"
           "Keys: Ctrl+O open   Ctrl+R/F5 reload   T theme   Ctrl+/- zoom\n"
           "      Up/Down/PageUp/PageDown/Space/Home/End scroll   Q quit\n");
}

static int opt_value(int argc, char **argv, int *i, const char *name, const char **out) {
    if (*i + 1 >= argc) {
        fprintf(stderr, "mdpretty: option %s requires a value\n", name);
        return -1;
    }
    const char *v = argv[(*i) + 1];
    if (v[0] == '-' && v[1] == '-' && v[2] != '\0') {
        fprintf(stderr, "mdpretty: option %s requires a value (got %s)\n", name, v);
        return -1;
    }
    (*i)++;
    *out = v;
    return 0;
}

static int parse_float_arg(const char *s, float *out) {
    char *end = NULL;
    errno = 0;
    double v = strtod(s, &end);
    if (end == s || *end != '\0' || errno == ERANGE) return -1;
    *out = (float)v;
    return 0;
}

static int parse_int_arg(const char *s, int *out) {
    char *end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || errno == ERANGE || v < -2147483647L || v > 2147483647L)
        return -1;
    *out = (int)v;
    return 0;
}

int main(int argc, char **argv) {
    const char *file = NULL;
    const char *render_out = NULL;
    const char *theme_opt = "light";
    const char *picker_dir = NULL;
    int width = 1180, height = 820;
    float zoom = 1.0f;
    float initial_scroll = 0.0f;
    const char *val = NULL;

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) { print_help(); return 0; }
        else if (strcmp(arg, "--version") == 0) { printf("mdpretty 1.0\n"); return 0; }
        else if (strcmp(arg, "--render") == 0) { if (opt_value(argc, argv, &i, arg, &val)) return 2; render_out = val; }
        else if (strcmp(arg, "--theme") == 0) { if (opt_value(argc, argv, &i, arg, &val)) return 2; theme_opt = val; }
        else if (strcmp(arg, "--zoom") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) return 2;
            float z = 1.0f;
            if (parse_float_arg(val, &z) != 0) { fprintf(stderr, "mdpretty: --zoom needs a number (got %s)\n", val); return 2; }
            zoom = z / 100.0f;
        }
        else if (strcmp(arg, "--width") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) return 2;
            if (parse_int_arg(val, &width) != 0) { fprintf(stderr, "mdpretty: --width needs an integer (got %s)\n", val); return 2; }
        }
        else if (strcmp(arg, "--height") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) return 2;
            if (parse_int_arg(val, &height) != 0) { fprintf(stderr, "mdpretty: --height needs an integer (got %s)\n", val); return 2; }
        }
        else if (strcmp(arg, "--picker") == 0) { if (opt_value(argc, argv, &i, arg, &val)) return 2; picker_dir = val; }
        else if (strcmp(arg, "--scroll") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) return 2;
            if (parse_float_arg(val, &initial_scroll) != 0) { fprintf(stderr, "mdpretty: --scroll needs a number (got %s)\n", val); return 2; }
        }
        else if (arg[0] == '-' && arg[1] != '\0') { fprintf(stderr, "mdpretty: unknown option %s (try --help)\n", arg); return 2; }
        else if (!file) file = arg;
        else { fprintf(stderr, "mdpretty: only one input file is supported (got %s and %s)\n", file, arg); return 2; }
    }
    if (zoom < 0.85f) zoom = 0.85f;
    if (zoom > 1.45f) zoom = 1.45f;
    if (strcmp(theme_opt, "light") != 0 && strcmp(theme_opt, "dark") != 0) {
        fprintf(stderr, "mdpretty: --theme must be 'light' or 'dark'\n");
        return 2;
    }
    if (width < 420) width = 420;
    if (height < 360) height = 360;
    signal(SIGCHLD, SIG_IGN);
    if (font_init(NULL) != 0) {
        fprintf(stderr, "mdpretty: could not load fonts (looked in Ubuntu/DejaVu and Windows system font folders)\n");
        return 1;
    }

    App *app = (App *)calloc(1, sizeof(App));
    if (!app) { font_shutdown(); return 1; }
    app->win_w = width;
    app->win_h = height;
    app->th = (strcmp(theme_opt, "dark") == 0) ? THEME_DARK : THEME_LIGHT;
    app->zoom = zoom;
    app->hover_link = -1;
    app->hover_toc = -1;
    app->picker.selected = -1;
    app->picker.hover = -1;
    if (getenv("PRETTY_TEST_SYNTHETIC_ONLY") || getenv("MDPRETTY_TEST_SYNTHETIC_ONLY"))
        g_synthetic_only = 1;
    app->running = 1;
    app->card_y0 = TOPBAR_H + 22.0f;
    app_compute_topbar(app);

    if (file) {
        app_open_file(app, file);
    } else {
        app_load_markdown(app, WELCOME_MD, strlen(WELCOME_MD), NULL, "Welcome", 1);
    }
    if (initial_scroll > 0.0f) scroll_to_now(app, initial_scroll);
    if (picker_dir) picker_open_at(app, picker_dir);

    if (render_out) {
        if (canvas_init(&app->canvas, app->win_w, app->win_h) != 0) {
            fprintf(stderr, "mdpretty: out of memory\n");
            return 1;
        }
        app->bg_valid = 0;
        render_app(app);
        if (!stbi_write_png(render_out, app->win_w, app->win_h, 4, app->canvas.px, app->win_w * 4)) {
            fprintf(stderr, "mdpretty: could not write %s\n", render_out);
            return 1;
        }
        printf("rendered %dx%d -> %s\n", app->win_w, app->win_h, render_out);
    } else {
        x11_set_wm_class("mdpretty");
        if (x11_open(app->win_w, app->win_h, 460, 380, "mdpretty") != 0) {
            fprintf(stderr, "mdpretty: could not open the X11 display (is DISPLAY set?)\n");
            return 1;
        }
        app->window_open = 1;
        app->win_w = x11_width();
        app->win_h = x11_height();
        canvas_init(&app->canvas, app->win_w, app->win_h);
        app_rebuild_layout(app);
        app_refresh_title(app);
        app_update_hover(app);
        double last_now = now_sec();
        for (int guard = 0; guard < 100000 && app->running; guard++) {
            X11Event ev;
            int rc;
            while ((rc = x11_poll(&ev, 0)) == 1) {
                app_handle_event(app, &ev);
            }
            if (rc < 0) break;
            if (x11_take_expose()) app->dirty = 1;
            double now = now_sec();
            if (app->animating) {
                scroll_update(app, now);
                app_update_sidebar(app);
                app_update_scrollbar(app);
                app->dirty = 1;
            }
            if (app->toast[0] && now < app->toast_until + 0.1) {
                if (now - last_now > 0.03) app->dirty = 1;
            }
            last_now = now;
            if (app->dirty) {
                render_app(app);
                x11_present((const uint32_t *)app->canvas.px, app->win_w, app->win_h);
            }
            int timeout = app->animating ? 8 : 120;
            rc = x11_poll(&ev, timeout);
            if (rc < 0) break;
            if (rc == 1) {
                app_handle_event(app, &ev);
                while ((rc = x11_poll(&ev, 0)) == 1) app_handle_event(app, &ev);
                if (rc < 0) break;
            }
            now = now_sec();
            if (app->animating) {
                scroll_update(app, now);
                app_update_sidebar(app);
                app_update_scrollbar(app);
                app->dirty = 1;
            }
            if (app->toast[0] && now < app->toast_until + 0.1) {
                if (now - last_now > 0.03) app->dirty = 1;
            }
            last_now = now;
            if (app->dirty || x11_take_expose()) {
                app->dirty = 1;
                render_app(app);
                x11_present((const uint32_t *)app->canvas.px, app->win_w, app->win_h);
            }
        }
        x11_close();
    }

    if (app->has_layout) layout_free(&app->layout);
    if (app->doc) md_free(app->doc);
    canvas_free(&app->canvas);
    canvas_free(&app->bg_cache);
    picker_free_entries(&app->picker);
    free(app);
    font_shutdown();
    return 0;
}
