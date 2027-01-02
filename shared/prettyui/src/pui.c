/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pui.c - prettysuite shared app shell: window lifecycle, top/status bars,
 * theme switching, button hit testing and a small drawing helper set.
 */
#define _GNU_SOURCE
#include "pui_internal.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

enum {
    KS_BACKSPACE = 0xFF08u,
    KS_ESCAPE = 0xFF1Bu,
    KS_F2 = 0xFFBFu
};

static int point_in(float x, float y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

static int key_is_theme_toggle(const PuiApp *a, unsigned int ks, unsigned int state)
{
    if ((state & 4u) && (ks == 't' || ks == 'T')) return 1;
    return !(a && a->spec.f2_edit) && ks == KS_F2;
}

uint32_t pui_color_ok(const Theme *th)
{
    return th->dark ? 0x67D391u : 0x256B43u;
}

uint32_t pui_color_error(const Theme *th)
{
    return th->dark ? 0xFF8078u : 0xA82F24u;
}

uint32_t pui_color_warn(const Theme *th)
{
    return th->dark ? 0xE7B84Bu : 0x806000u;
}

double pui_now_ms(void)
{
    return pc_now_ms();
}

void pui_mark_dirty(PuiApp *a)
{
    if (a) a->dirty = 1;
}

void pui_close(PuiApp *a)
{
    if (a) a->running = 0;
}

/* ------------------------------------------------------------------ */
/* Text helpers                                                        */
/* ------------------------------------------------------------------ */

float pui_centered_baseline(FontFace face, int px, float cy)
{
    float asc = (float)font_ascent(face, px);
    float desc = (float)font_descent(face, px);
    return floorf(cy + (asc - desc) * 0.5f + 0.5f);
}

float pui_draw_text_fit(Canvas *c, FontFace face, int px, float x, float baseline,
                        float max_w, uint32_t color, float alpha, float tracking,
                        const char *s, size_t len)
{
    if (!s) return x;
    if (!len) return x;
    float full = gfx_text_width(face, px, s, len, tracking);
    if (full <= max_w) return gfx_draw_text(c, face, px, x, baseline, color, alpha,
                                            s, len, tracking);
    static const char ell[] = "\xE2\x80\xA6";
    float ew = gfx_text_width(face, px, ell, 3, tracking);
    if (max_w <= ew) return x;
    size_t lo = 0, hi = len;
    while (lo < hi) {
        size_t mid = lo + (hi - lo + 1u) / 2u;
        float w = gfx_text_width(face, px, s, mid, tracking);
        if (w + ew <= max_w) lo = mid;
        else hi = mid - 1u;
    }
    while (lo > 0 && (((unsigned char)s[lo]) & 0xC0u) == 0x80u) lo--;
    float px_w = lo ? gfx_draw_text(c, face, px, x, baseline, color, alpha, s, lo, tracking) - x : 0.0f;
    return gfx_draw_text(c, face, px, x + px_w, baseline, color, alpha, ell, 3, tracking);
}

float pui_draw_text_right(Canvas *c, FontFace face, int px, float right,
                          float baseline, uint32_t color, float alpha,
                          float tracking, const char *s, size_t len)
{
    if (!s) return right;
    float w = gfx_text_width(face, px, s, len, tracking);
    gfx_draw_text(c, face, px, right - w, baseline, color, alpha, s, len, tracking);
    return right - w;
}

float pui_draw_text_tail(Canvas *c, FontFace face, int px, float x, float baseline,
                         float max_w, uint32_t color, float alpha, const char *s)
{
    if (!s) return x;
    size_t len = strlen(s);
    float full = gfx_text_width(face, px, s, len, 0.0f);
    if (full <= max_w || len == 0) {
        gfx_draw_text(c, face, px, x, baseline, color, alpha, s, len, 0.0f);
        return x + full;
    }
    static const char ell[] = "\xE2\x80\xA6";
    float ew = gfx_text_width(face, px, ell, 3, 0.0f);
    if (max_w <= ew) {
        gfx_draw_text(c, face, px, x, baseline, color, alpha, ell, 3, 0.0f);
        return x + ew;
    }
    size_t start = 0;
    while (start < len && gfx_text_width(face, px, s + start, len - start, 0.0f) + ew > max_w) {
        unsigned char ch = (unsigned char)s[start];
        start++;
        if ((ch & 0xC0u) == 0xC0u) {
            int extra = (ch & 0xF8u) == 0xF0u ? 3 : ((ch & 0xE0u) == 0xE0u ? 2 : 1);
            while (extra-- > 0 && start < len && (((unsigned char)s[start]) & 0xC0u) == 0x80u)
                start++;
        }
    }
    float tw = gfx_text_width(face, px, s + start, len - start, 0.0f);
    gfx_draw_text(c, face, px, x, baseline, color, alpha, ell, 3, 0.0f);
    gfx_draw_text(c, face, px, x + ew, baseline, color, alpha, s + start, len - start, 0.0f);
    return x + ew + tw;
}

/* ------------------------------------------------------------------ */
/* Cards / backdrop                                                    */
/* ------------------------------------------------------------------ */

void pui_draw_card(Canvas *c, const Theme *th, float x, float y, float w, float h,
                   float radius, int shadow)
{
    if (shadow) {
        gfx_shadow_round_rect(c, x, y + 10.0f, w, h, radius, 42.0f, 14.0f,
                              th->shadow, th->dark ? 0.52f : 0.20f);
    }
    gfx_fill_round_rect(c, x, y, w, h, radius, th->card, 1.0f);
    gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, radius - 0.5f, 1.0f,
                          th->card_border, 0.9f);
}

void pui_draw_scrim(Canvas *c, const Theme *th, float w, float h)
{
    if (!c || !th) return;
    gfx_fill_rect(c, 0.0f, 0.0f, w, h, th->scrim, th->dark ? 0.58f : 0.38f);
}

/* ------------------------------------------------------------------ */
/* Background cache and layout                                         */
/* ------------------------------------------------------------------ */

static void invalidate_background(PuiPriv *p)
{
    if (p) p->bg_valid = 0;
}

static void ensure_background(PuiApp *a)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    if (!p) return;
    if (p->bg_valid && p->bg_w == a->w && p->bg_h == a->h && p->bg_dark == a->dark)
        return;
    if (p->bg.px == NULL || p->bg.w != a->w || p->bg.h != a->h) {
        canvas_free(&p->bg);
        if (canvas_init(&p->bg, a->w, a->h) != 0) {
            p->bg_valid = 0;
            return;
        }
    }
    const Theme *th = a->th;
    float W = (float)a->w, H = (float)a->h;
    gfx_fill_vertical_gradient(&p->bg, 0.0f, 0.0f, W, H, th->bg_top, th->bg_bottom);
    gfx_radial_glow(&p->bg, W * 0.06f, H * 0.03f, W * 0.62f, th->glow1,
                    th->dark ? 0.24f : 0.38f);
    gfx_radial_glow(&p->bg, W * 0.96f, H * 0.98f, W * 0.62f, th->glow2,
                    th->dark ? 0.20f : 0.30f);
    p->bg_valid = 1;
    p->bg_w = a->w;
    p->bg_h = a->h;
    p->bg_dark = a->dark;
}

static void update_content_rect(PuiApp *a)
{
    float margin = a->w >= 900 ? 22.0f : (a->w >= 600 ? 16.0f : 10.0f);
    float top = PUI_TOPBAR_H + 14.0f;
    float bottom = (float)a->h - PUI_STATUSBAR_H - 12.0f;
    a->content_x = (int)margin;
    a->content_y = (int)top;
    a->content_w = a->w - 2 * (int)margin;
    a->content_h = (int)bottom - a->content_y;
    if (a->content_w < 1) a->content_w = 1;
    if (a->content_h < 1) a->content_h = 1;
}

static const char *brand_glyph_for(const PuiApp *a)
{
    if (a->brand_glyph[0]) return a->brand_glyph;
    return a->brand;
}

static float topbar_button_base_x(PuiApp *a)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    float first = p->theme_rect.x;
    for (int i = 0; i < a->nbuttons; i++) {
        if (a->buttons[i].visible && a->buttons[i].rect.w > 0.0f &&
            a->buttons[i].rect.x < first)
            first = a->buttons[i].rect.x;
    }
    return first;
}

static void layout_topbar(PuiApp *a)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    float W = (float)a->w;
    float by = 13.0f, bh = 36.0f, gap = 8.0f;
    float right = W - 22.0f;
    p->theme_rect.x = right - 36.0f;
    p->theme_rect.y = by;
    p->theme_rect.w = 36.0f;
    p->theme_rect.h = bh;
    right = p->theme_rect.x - gap;

    for (int i = a->nbuttons - 1; i >= 0; i--) {
        PuiButton *b = &a->buttons[i];
        if (!b->visible) {
            b->rect = (PuiRect){ 0, 0, 0, 0 };
            continue;
        }
        float lw = gfx_text_width(FONT_SANS_BOLD, 13, b->label, strlen(b->label), 0.0f);
        int show_sc = b->shortcut[0] && W >= 1000.0f;
        float sw = show_sc ? (gfx_text_width(FONT_SANS_BOLD, 10, b->shortcut,
                                              strlen(b->shortcut), 0.2f) + 16.0f) : 0.0f;
        float w = lw + 28.0f + (show_sc ? sw + 12.0f : 0.0f);
        if (w < 72.0f) w = 72.0f;
        b->rect.x = right - w;
        b->rect.y = by;
        b->rect.w = w;
        b->rect.h = bh;
        right = b->rect.x - gap;
    }

    int hover = -1;
    int theme_hover = 0;
    if (a->mouse_inside && !pui_modal_active_i(a)) {
        for (int i = 0; i < a->nbuttons; i++) {
            PuiButton *b = &a->buttons[i];
            if (b->visible && point_in((float)a->mouse_x, (float)a->mouse_y, b->rect)) {
                hover = b->id;
                break;
            }
        }
        theme_hover = point_in((float)a->mouse_x, (float)a->mouse_y, p->theme_rect);
    }
    a->button_hover = hover;
    p->theme_hover = theme_hover;
    (void)topbar_button_base_x;
}

/* ------------------------------------------------------------------ */
/* Top bar and status bar drawing                                      */
/* ------------------------------------------------------------------ */

static void draw_doc_icon(Canvas *c, float x, float y, float size, uint32_t color, float alpha)
{
    float w = size * 0.72f, h = size;
    gfx_stroke_round_rect(c, x + (size - w) * 0.5f, y, w, h, 2.0f, 1.1f, color, alpha);
    if (h >= 9.0f) {
        gfx_fill_rect(c, x + size * 0.36f, y + h * 0.38f, w * 0.42f, 1.0f, color, alpha);
        gfx_fill_rect(c, x + size * 0.36f, y + h * 0.58f, w * 0.32f, 1.0f, color, alpha);
    }
}

static void draw_theme_icon(Canvas *c, float cx, float cy, uint32_t color, float alpha,
                            uint32_t cutout, float dark)
{
    if (!dark) {
        gfx_fill_circle(c, cx - 0.6f, cy, 5.6f, color, alpha);
        gfx_fill_circle(c, cx + 2.4f, cy - 2.0f, 4.9f, cutout, 1.0f);
    } else {
        gfx_fill_circle(c, cx, cy, 3.3f, color, alpha);
        for (int i = 0; i < 8; i++) {
            float ang = (float)i * 3.14159265f / 4.0f;
            float dx = cosf(ang), dy = sinf(ang);
            gfx_fill_circle(c, cx + dx * 6.2f, cy + dy * 6.2f, 1.15f, color, alpha);
        }
    }
}

static void draw_topbar(PuiApp *a)
{
    Canvas *c = &a->canvas;
    const Theme *th = a->th;
    PuiPriv *p = (PuiPriv *)a->priv;
    float W = (float)a->w;
    float ch = PUI_TOPBAR_H;

    gfx_fill_rect(c, 0.0f, 0.0f, W, ch, th->card, 0.86f);

    /* brand tile */
    float ix = 22.0f, iy = 14.0f, is = 34.0f;
    gfx_shadow_round_rect(c, ix, iy + 2.0f, is, is, 10.0f, 8.0f, 3.0f, th->shadow,
                          th->dark ? 0.45f : 0.22f);
    uint32_t gtop = th->dark ? 0xFF9C70u : 0xE06A3Eu;
    uint32_t gbot = th->dark ? 0xF06E40u : 0xC34A26u;
    gfx_fill_round_rect_gradient(c, ix, iy, is, is, 10.0f, gtop, gbot, 1.0f);
    gfx_fill_round_rect(c, ix + 0.75f, iy + 0.75f, is - 1.5f, 1.2f, 0.6f, 0xFFFFFF, 0.22f);
    const char *glyph = brand_glyph_for(a);
    size_t glen = strlen(glyph);
    int gpx = glen <= 1 ? 17 : 12;
    float gw = gfx_text_width(FONT_SANS_BOLD, gpx, glyph, glen, 0.0f);
    float gx = ix + (is - gw) * 0.5f;
    float gy = pui_centered_baseline(FONT_SANS_BOLD, gpx, iy + is * 0.5f);
    gfx_draw_text(c, FONT_SANS_BOLD, gpx, gx, gy, 0xFFFFFF, 0.98f, glyph, glen, 0.0f);

    /* brand name */
    float brand_x = ix + is + 10.0f;
    float brand_w = gfx_text_width(FONT_SANS_BOLD, 17, a->brand, strlen(a->brand), -0.1f);
    gfx_draw_text(c, FONT_SANS_BOLD, 17, brand_x, pui_centered_baseline(FONT_SANS_BOLD, 17, ch * 0.5f),
                  th->ink, 1.0f, a->brand, strlen(a->brand), -0.1f);
    float div_x = brand_x + brand_w + 15.0f;
    gfx_fill_round_rect(c, div_x, 21.0f, 1.0f, 20.0f, 0.5f, th->border, 1.0f);

    /* file/state chip, if there is room before the buttons */
    float first_btn_x = topbar_button_base_x(a);
    float chip_x = div_x + 15.0f;
    float chip_avail = first_btn_x - 12.0f - chip_x;
    if (a->chip[0] && chip_avail >= 70.0f) {
        float tw = gfx_text_width(FONT_SANS_BOLD, 12, a->chip, strlen(a->chip), 0.0f);
        float cw = tw + 42.0f;
        if (cw > chip_avail) cw = chip_avail;
        if (cw > 360.0f) cw = 360.0f;
        float cy = 16.0f, chh = 30.0f;
        gfx_fill_round_rect(c, chip_x, cy, cw, chh, 9.0f, th->chip_bg, 1.0f);
        gfx_stroke_round_rect(c, chip_x + 0.5f, cy + 0.5f, cw - 1.0f, chh - 1.0f, 8.5f,
                              1.0f, th->chip_border, 0.95f);
        draw_doc_icon(c, chip_x + 10.0f, cy + 8.0f, 14.0f, th->muted, 0.95f);
        float baseline = pui_centered_baseline(FONT_SANS_BOLD, 12, cy + chh * 0.5f);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 12, chip_x + 29.0f, baseline, cw - 38.0f,
                          th->ink, 1.0f, 0.0f, a->chip, strlen(a->chip));
    }

    /* app buttons */
    for (int i = 0; i < a->nbuttons; i++) {
        PuiButton *b = &a->buttons[i];
        if (!b->visible || b->rect.w <= 0.0f) continue;
        PuiRect r = b->rect;
        int hover = a->mouse_inside && !pui_modal_active_i(a) &&
                    point_in((float)a->mouse_x, (float)a->mouse_y, r);
        int down = a->button_down == b->id && hover;
        float cy = r.y + r.h * 0.5f;
        float baseline = pui_centered_baseline(FONT_SANS_BOLD, 13, cy);
        if (b->style == PUI_BTN_PRIMARY) {
            uint32_t top = th->accent_bright;
            uint32_t bot = th->accent;
            if (hover) top = gfx_mix(top, 0xFFFFFF, 0.12f);
            if (down) { top = gfx_mix(top, 0x000000, 0.10f); bot = gfx_mix(bot, 0x000000, 0.08f); }
            gfx_shadow_round_rect(c, r.x, r.y + 3.0f, r.w, r.h, 12.0f, 12.0f, 4.0f,
                                  th->accent, th->dark ? 0.30f : 0.25f);
            gfx_fill_round_rect_gradient(c, r.x, r.y, r.w, r.h, 12.0f, top, bot, 1.0f);
            gfx_fill_round_rect(c, r.x + 1.0f, r.y + 1.0f, r.w - 2.0f, 1.1f, 0.55f,
                                0xFFFFFF, 0.22f);
            gfx_draw_text(c, FONT_SANS_BOLD, 13, r.x + 14.0f, baseline, 0xFFFFFF, 0.98f,
                          b->label, strlen(b->label), 0.0f);
        } else {
            gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 11.0f,
                                hover ? th->button_hover : th->button_bg, 1.0f);
            gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f,
                                  10.5f, 1.0f, th->button_border, 0.95f);
            gfx_draw_text(c, FONT_SANS_BOLD, 13, r.x + 14.0f, baseline, th->ink, 1.0f,
                          b->label, strlen(b->label), 0.0f);
        }
        int show_sc = b->shortcut[0] && W >= 1000.0f;
        if (show_sc) {
            float sw = gfx_text_width(FONT_SANS_BOLD, 10, b->shortcut,
                                      strlen(b->shortcut), 0.2f) + 16.0f;
            float px = r.x + r.w - 8.0f - sw;
            float py = cy - 10.0f;
            gfx_fill_round_rect(c, px, py, sw, 20.0f, 6.0f,
                                b->style == PUI_BTN_PRIMARY ? 0x000000 : th->chip_bg,
                                b->style == PUI_BTN_PRIMARY ? 0.16f : 1.0f);
            gfx_stroke_round_rect(c, px + 0.5f, py + 0.5f, sw - 1.0f, 19.0f, 5.5f, 1.0f,
                                  b->style == PUI_BTN_PRIMARY ? 0xFFFFFF : th->chip_border,
                                  b->style == PUI_BTN_PRIMARY ? 0.26f : 0.95f);
            gfx_draw_text(c, FONT_SANS_BOLD, 10, px + 8.0f,
                          pui_centered_baseline(FONT_SANS_BOLD, 10, cy),
                          b->style == PUI_BTN_PRIMARY ? 0xFFFFFF : th->muted,
                          b->style == PUI_BTN_PRIMARY ? 0.92f : 1.0f,
                          b->shortcut, strlen(b->shortcut), 0.2f);
        }
    }

    /* theme toggle */
    {
        PuiRect tr = p->theme_rect;
        uint32_t fill = p->theme_hover ? th->button_hover : th->button_bg;
        gfx_fill_round_rect(c, tr.x, tr.y, tr.w, tr.h, 11.0f, fill, 1.0f);
        draw_theme_icon(c, tr.x + tr.w * 0.5f, tr.y + tr.h * 0.5f, th->ink, 0.92f,
                        fill, (float)a->dark);
        gfx_stroke_round_rect(c, tr.x + 0.5f, tr.y + 0.5f, tr.w - 1.0f, tr.h - 1.0f,
                              10.5f, 1.0f, th->button_border, 0.95f);
    }

    gfx_fill_rect(c, 0.0f, ch - 1.0f, W, 1.0f, th->border, 0.95f);
}

static void draw_statusbar(PuiApp *a)
{
    Canvas *c = &a->canvas;
    const Theme *th = a->th;
    float H = (float)a->h, W = (float)a->w;
    float y0 = H - PUI_STATUSBAR_H;
    gfx_fill_rect(c, 0.0f, y0, W, PUI_STATUSBAR_H, th->card, 0.72f);
    gfx_fill_rect(c, 0.0f, y0, W, 1.0f, th->border, 0.9f);
    float cy = y0 + PUI_STATUSBAR_H * 0.5f;
    int mpx = 11;
    double now = pui_now_ms();
    int msg_active = a->status[0] && (a->status_until < 0.0 || now < a->status_until);
    if (msg_active) {
        pui_draw_text_fit(c, FONT_SANS_BOLD, mpx, 22.0f,
                          pui_centered_baseline(FONT_SANS_BOLD, mpx, cy),
                          W * 0.55f, th->accent, 1.0f, 0.25f, a->status, strlen(a->status));
    } else {
        pui_draw_text_fit(c, FONT_SANS_BOLD, mpx, 22.0f,
                          pui_centered_baseline(FONT_SANS_BOLD, mpx, cy),
                          W * 0.55f, th->muted, 0.95f, 0.25f, "Ready", 5);
    }
    if (a->status_right[0]) {
        pui_draw_text_right(c, FONT_SANS_BOLD, mpx, W - 22.0f,
                            pui_centered_baseline(FONT_SANS_BOLD, mpx, cy),
                            th->muted, 0.95f, 0.25f, a->status_right,
                            strlen(a->status_right));
    }
}

/* ------------------------------------------------------------------ */
/* Frame drawing                                                       */
/* ------------------------------------------------------------------ */

void pui_draw_frame(PuiApp *a)
{
    if (!a || !a->canvas.px) return;
    PuiPriv *p = (PuiPriv *)a->priv;
    ensure_background(a);
    if (p && p->bg.px && p->bg.w == a->w && p->bg.h == a->h) {
        memcpy(a->canvas.px, p->bg.px, (size_t)a->w * (size_t)a->h * 4u);
    }
    canvas_reset_clip(&a->canvas);
    if (a->spec.on_draw) a->spec.on_draw(a);
    canvas_reset_clip(&a->canvas);
    layout_topbar(a);
    draw_topbar(a);
    draw_statusbar(a);
    if (pui_modal_active_i(a)) pui_modal_draw(a);
    canvas_reset_clip(&a->canvas);
}

/* ------------------------------------------------------------------ */
/* Public setters                                                      */
/* ------------------------------------------------------------------ */

void pui_set_title(PuiApp *a, const char *fmt, ...)
{
    if (!a || !fmt) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->window_title, sizeof(a->window_title), fmt, ap);
    va_end(ap);
    if (a->window_open) x11_set_title(a->window_title);
}

void pui_set_chip(PuiApp *a, const char *fmt, ...)
{
    if (!a || !fmt) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->chip, sizeof(a->chip), fmt, ap);
    va_end(ap);
    pui_mark_dirty(a);
}

void pui_clear_chip(PuiApp *a)
{
    if (!a) return;
    a->chip[0] = '\0';
    pui_mark_dirty(a);
}

void pui_set_status(PuiApp *a, double seconds, const char *fmt, ...)
{
    if (!a) return;
    if (!fmt || !fmt[0]) {
        a->status[0] = '\0';
        a->status_until = 0.0;
        pui_mark_dirty(a);
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->status, sizeof(a->status), fmt, ap);
    va_end(ap);
    a->status_until = seconds > 0.0 ? pui_now_ms() + seconds * 1000.0 : -1.0;
    pui_mark_dirty(a);
}

void pui_set_status_right(PuiApp *a, const char *fmt, ...)
{
    if (!a || !fmt) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->status_right, sizeof(a->status_right), fmt, ap);
    va_end(ap);
    pui_mark_dirty(a);
}

void pui_toggle_theme(PuiApp *a)
{
    if (!a) return;
    a->dark = !a->dark;
    a->th = a->dark ? &THEME_DARK : &THEME_LIGHT;
    PuiPriv *p = (PuiPriv *)a->priv;
    invalidate_background(p);
    pui_mark_dirty(a);
}

int pui_add_button(PuiApp *a, int id, const char *label, const char *shortcut, int style)
{
    if (!a || a->nbuttons >= PUI_MAX_BUTTONS) return -1;
    PuiButton *b = &a->buttons[a->nbuttons];
    memset(b, 0, sizeof(*b));
    b->id = id;
    snprintf(b->label, sizeof(b->label), "%s", label ? label : "");
    snprintf(b->shortcut, sizeof(b->shortcut), "%s", shortcut ? shortcut : "");
    b->style = style;
    b->visible = 1;
    pui_mark_dirty(a);
    return a->nbuttons++;
}

static PuiButton *find_button(PuiApp *a, int id)
{
    for (int i = 0; i < a->nbuttons; i++)
        if (a->buttons[i].id == id) return &a->buttons[i];
    return NULL;
}

void pui_set_button_visible(PuiApp *a, int id, int visible)
{
    PuiButton *b = find_button(a, id);
    if (b) { b->visible = !!visible; pui_mark_dirty(a); }
}

void pui_set_button_label(PuiApp *a, int id, const char *label)
{
    PuiButton *b = find_button(a, id);
    if (b) { snprintf(b->label, sizeof(b->label), "%s", label ? label : ""); pui_mark_dirty(a); }
}

void pui_set_button_shortcut(PuiApp *a, int id, const char *shortcut)
{
    PuiButton *b = find_button(a, id);
    if (b) { snprintf(b->shortcut, sizeof(b->shortcut), "%s", shortcut ? shortcut : ""); pui_mark_dirty(a); }
}

int pui_button_hover(PuiApp *a)
{
    return a ? a->button_hover : -1;
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                           */
/* ------------------------------------------------------------------ */

int pui_app_init(PuiApp *a, const PuiSpec *spec)
{
    if (!a || !spec || !spec->name) return -1;
    memset(a, 0, sizeof(*a));
    a->spec = *spec;
    a->user = spec->user;
    a->dark = spec->dark ? 1 : 0;
    a->th = a->dark ? &THEME_DARK : &THEME_LIGHT;
    snprintf(a->brand, sizeof(a->brand), "%s", spec->name);
    if (spec->brand_glyph && spec->brand_glyph[0]) {
        snprintf(a->brand_glyph, sizeof(a->brand_glyph), "%s", spec->brand_glyph);
    } else if (a->brand[0]) {
        char ch = a->brand[0];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        a->brand_glyph[0] = ch;
        a->brand_glyph[1] = '\0';
    }
    snprintf(a->window_title, sizeof(a->window_title), "%s", a->brand);
    a->w = spec->width > 0 ? spec->width : 1180;
    a->h = spec->height > 0 ? spec->height : 820;
    a->mouse_x = a->mouse_y = -1;
    a->button_hover = -1;
    a->button_down = -1;
    a->priv = calloc(1, sizeof(PuiPriv));
    if (!a->priv) return -1;
    PuiPriv *p = (PuiPriv *)a->priv;
    p->picker_click_idx = -1;
    if (canvas_init(&a->canvas, a->w, a->h) != 0) {
        free(a->priv);
        a->priv = NULL;
        return -1;
    }
    update_content_rect(a);
    layout_topbar(a);
    if (a->spec.on_resize) a->spec.on_resize(a);
    return 0;
}

static void resize_canvas_and_layout(PuiApp *a, int w, int h)
{
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (w != a->w || h != a->h) {
        a->w = w;
        a->h = h;
        if (canvas_resize(&a->canvas, w, h) != 0) return;
    }
    PuiPriv *p = (PuiPriv *)a->priv;
    invalidate_background(p);
    update_content_rect(a);
    layout_topbar(a);
}

void pui_app_shutdown(PuiApp *a)
{
    if (!a) return;
    if (a->window_open) {
        x11_close();
        a->window_open = 0;
    }
    if (a->spec.on_cleanup) a->spec.on_cleanup(a);
    pui_modal_clear(a);
    PuiPriv *p = (PuiPriv *)a->priv;
    if (p) {
        canvas_free(&p->bg);
        free(p);
        a->priv = NULL;
    }
    canvas_free(&a->canvas);
    a->running = 0;
}

int pui_render_png(PuiApp *a, const char *path)
{
    if (!a || !path) return -1;
    if (!a->canvas.px && canvas_init(&a->canvas, a->w, a->h) != 0) return -1;
    pui_draw_frame(a);
    if (!stbi_write_png(path, a->w, a->h, 4, a->canvas.px, a->w * 4)) {
        fprintf(stderr, "pui: could not write %s\n", path);
        return -1;
    }
    printf("rendered %dx%d -> %s\n", a->w, a->h, path);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Event loop                                                          */
/* ------------------------------------------------------------------ */

static int hit_button(PuiApp *a, int x, int y)
{
    for (int i = 0; i < a->nbuttons; i++) {
        PuiButton *b = &a->buttons[i];
        if (b->visible && point_in((float)x, (float)y, b->rect)) return b->id;
    }
    return -1;
}

static int ignore_real_input(void)
{
    static int cached = -1;
    if (cached < 0) {
        const char *v = getenv("PRETTY_TEST_SYNTHETIC_ONLY");
        cached = v && v[0] && strcmp(v, "0") != 0;
    }
    return cached;
}

static void handle_key(PuiApp *a, unsigned int keysym, unsigned int state)
{
    if (pui_modal_active_i(a)) {
        pui_modal_key(a, keysym, state);
        return;
    }
    if (key_is_theme_toggle(a, keysym, state)) {
        pui_toggle_theme(a);
        return;
    }
    if (a->spec.on_key) a->spec.on_key(a, keysym, state);
    pui_mark_dirty(a);
}

static void handle_press(PuiApp *a, int x, int y, int button, unsigned int state)
{
    a->mouse_x = x;
    a->mouse_y = y;
    a->mouse_inside = 1;
    if (button == 4 || button == 5) {
        int delta = button == 4 ? 1 : -1;
        if (pui_modal_active_i(a)) pui_modal_wheel(a, x, y, delta, state);
        else if (a->spec.on_wheel) {
            a->spec.on_wheel(a, x, y, delta, state);
            pui_mark_dirty(a);
        }
        return;
    }
    if (pui_modal_active_i(a)) {
        pui_modal_click(a, x, y, button);
        return;
    }
    layout_topbar(a);
    PuiPriv *p = (PuiPriv *)a->priv;
    if (y < (int)PUI_TOPBAR_H) {
        if (button == 1 && point_in((float)x, (float)y, p->theme_rect)) {
            a->button_down = -1;
            pui_toggle_theme(a);
            return;
        }
        int hit = button == 1 ? hit_button(a, x, y) : -1;
        if (hit >= 0) {
            a->button_down = hit;
            if (a->spec.on_button) a->spec.on_button(a, hit);
            pui_mark_dirty(a);
            return;
        }
        return;
    }
    if (a->spec.on_click) {
        a->spec.on_click(a, x, y, button);
        pui_mark_dirty(a);
    }
}

static void handle_release(PuiApp *a, int x, int y, int button)
{
    if (button == 4 || button == 5) return;
    if (pui_modal_active_i(a)) return;
    a->mouse_x = x;
    a->mouse_y = y;
    if (a->button_down >= 0) {
        a->button_down = -1;
        pui_mark_dirty(a);
        return;
    }
    if (a->spec.on_release) {
        a->spec.on_release(a, x, y, button);
        pui_mark_dirty(a);
    }
}

static void handle_motion(PuiApp *a, int x, int y)
{
    a->mouse_x = x;
    a->mouse_y = y;
    a->mouse_inside = 1;
    if (pui_modal_active_i(a)) {
        pui_modal_move(a, x, y);
        return;
    }
    PuiPriv *p = (PuiPriv *)a->priv;
    int old_b = a->button_hover, old_t = p->theme_hover;
    layout_topbar(a);
    if (a->spec.on_move) a->spec.on_move(a, x, y);
    if (a->button_hover != old_b || p->theme_hover != old_t || a->spec.on_move)
        pui_mark_dirty(a);
}

int pui_run(PuiApp *a)
{
    if (!a) return 1;
    int w = a->w, h = a->h;
    int minw = a->spec.min_width > 0 ? a->spec.min_width : 460;
    int minh = a->spec.min_height > 0 ? a->spec.min_height : 380;
    x11_set_wm_class(a->brand);
    a->running = 1;
    a->exit_code = 0;
    if (x11_open(w, h, minw, minh, a->window_title) != 0) {
        fprintf(stderr, "%s: could not open the X11 display (is DISPLAY set?)\n", a->brand);
        a->running = 0;
        return 1;
    }
    a->window_open = 1;
    a->mouse_inside = 0;
    a->mouse_x = a->mouse_y = -1;
    a->button_down = -1;
    a->button_hover = -1;
    int actual_w = x11_width(), actual_h = x11_height();
    if (actual_w > 0 && actual_h > 0) {
        resize_canvas_and_layout(a, actual_w, actual_h);
        if (a->spec.on_resize) a->spec.on_resize(a);
    }
    a->dirty = 1;

    /* Keep one already-read non-motion event while coalescing a burst of
       MotionNotify packets. Every motion callback still runs (freehand paint
       needs all sample points), but a high-polling mouse cannot force one
       expensive full-window software redraw per 1 kHz sample. */
    X11Event pending_ev;
    int have_pending_ev = 0;
    while (a->running) {
        double now = pui_now_ms();
        if (a->status[0] && a->status_until >= 0.0 && now >= a->status_until) {
            a->status[0] = '\0';
            a->dirty = 1;
        }
        if (a->dirty) {
            pui_draw_frame(a);
            x11_present((const uint32_t *)a->canvas.px, a->w, a->h);
            a->dirty = 0;
        }
        int timeout = a->spec.tick_ms > 0 ? a->spec.tick_ms : 200;
        now = pui_now_ms();
        if (a->status[0] && a->status_until >= 0.0) {
            int rem = (int)(a->status_until - now);
            if (rem < 0) rem = 0;
            if (rem < timeout) timeout = rem;
        }
        X11Event ev;
        int r;
        if (have_pending_ev) {
            ev = pending_ev;
            have_pending_ev = 0;
            r = 1;
        } else {
            r = x11_poll(&ev, timeout);
        }
        if (x11_take_expose()) a->dirty = 1;
        if (r < 0) break;
        if (r == 0) {
            now = pui_now_ms();
            if (a->status[0] && a->status_until >= 0.0 && now >= a->status_until) {
                a->status[0] = '\0';
                a->dirty = 1;
            }
            if (a->spec.on_tick && a->spec.tick_ms > 0) a->spec.on_tick(a);
            continue;
        }
        if ((ev.type == 2 || ev.type == 4 || ev.type == 5 || ev.type == 6 || ev.type == 8) &&
            ignore_real_input() && !ev.synthetic)
            continue;
        if (ev.type == 22) { /* ConfigureNotify */
            int nw = x11_width(), nh = x11_height();
            if (nw > 0 && nh > 0 && (nw != a->w || nh != a->h)) {
                resize_canvas_and_layout(a, nw, nh);
                if (a->spec.on_resize) a->spec.on_resize(a);
                a->dirty = 1;
            }
        } else if (ev.type == 2) { /* KeyPress */
            handle_key(a, ev.keysym, ev.state);
        } else if (ev.type == 4) { /* ButtonPress (and wheel) */
            handle_press(a, ev.x, ev.y, (int)ev.detail, ev.state);
        } else if (ev.type == 5) { /* ButtonRelease */
            handle_release(a, ev.x, ev.y, (int)ev.detail);
        } else if (ev.type == 6) { /* MotionNotify */
            handle_motion(a, ev.x, ev.y);
            /* Drain immediately available motion samples into this frame.
               Stop at the first other event and process it next iteration. */
            for (;;) {
                X11Event next_ev;
                int nr = x11_poll(&next_ev, 0);
                if (nr < 0) {
                    r = -1;
                    break;
                }
                if (nr == 0)
                    break;
                if (next_ev.type == 6) {
                    if (ignore_real_input() && !next_ev.synthetic)
                        continue;
                    handle_motion(a, next_ev.x, next_ev.y);
                    continue;
                }
                pending_ev = next_ev;
                have_pending_ev = 1;
                break;
            }
            if (x11_take_expose())
                a->dirty = 1;
        } else if (ev.type == 8) { /* LeaveNotify */
            a->mouse_inside = 0;
            a->mouse_x = a->mouse_y = -1;
            layout_topbar(a);
            if (a->spec.on_move) a->spec.on_move(a, -1, -1);
            a->dirty = 1;
        } else if (ev.type == 33) { /* ClientMessage */
            if (ev.detail == 1) {
                if (a->spec.on_close && a->spec.on_close(a)) {
                    a->running = 1;
                } else {
                    a->running = 0;
                }
            }
        }
        if (r < 0)
            break;
    }
    if (a->window_open) {
        x11_close();
        a->window_open = 0;
    }
    return a->exit_code;
}
