/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - layout and drawing for paintpretty's editor UI. */
#include "paintapp.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const pp_tool_names[PP_TOOL_COUNT] = {
    "Pencil", "Brush", "Eraser", "Fill", "Pick", "Line",
    "Rect", "Ellipse", "Text", "Select", "Move", "Crop"
};
const char pp_tool_keys[PP_TOOL_COUNT] = { 'p', 'b', 'e', 'g', 'i', 'l', 'r', 'o', 't', 's', 'm', 'c' };
const uint32_t pp_palette[PP_PALETTE_COUNT] = {
    0x000000u, 0xFFFFFFu, 0x808080u, 0xE53935u, 0xFB8C00u, 0xFDD835u,
    0x43A047u, 0x00897Bu, 0x1E88E5u, 0x8E24AAu, 0x6D4C41u, 0xD81B60u
};

#define PP_TOOLBAR_H 70.0f
#define PP_FRAME_H   104.0f
#define PP_BAR_PAD   14.0f

static int in_rect(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)y >= r.y &&
           (float)x < r.x + r.w && (float)y < r.y + r.h;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static float place_btn(PuiRect *r, float x, float y, float h, const char *label, int px,
                       float pad, float minw, float gap)
{
    float w = gfx_text_width(FONT_SANS_BOLD, px, label, strlen(label), 0.05f) + pad * 2.0f;
    if (w < minw) w = minw;
    r->x = x; r->y = y; r->w = w; r->h = h;
    return x + w + gap;
}

void pp_view_origin(App *s, PuiApp *ui, float *ox, float *oy)
{
    float ix = s->vp.x + (s->vp.w - (float)s->doc.w * s->zoom) * 0.5f + s->pan_x;
    float iy = s->vp.y + (s->vp.h - (float)s->doc.h * s->zoom) * 0.5f + s->pan_y;
    if (ox) *ox = ix;
    if (oy) *oy = iy;
    (void)ui;
}

float pp_fit_zoom(App *s, PuiApp *ui, int allow_upscale)
{
    (void)ui;
    float avail_w = s->vp.w - 18.0f;
    float avail_h = s->vp.h - 18.0f;
    if (avail_w < 10.0f) avail_w = 10.0f;
    if (avail_h < 10.0f) avail_h = 10.0f;
    float zx = avail_w / (float)(s->doc.w > 0 ? s->doc.w : 1);
    float zy = avail_h / (float)(s->doc.h > 0 ? s->doc.h : 1);
    float z = zx < zy ? zx : zy;
    if (!allow_upscale && z > 1.0f) z = 1.0f;
    return clampf(z, 0.02f, 32.0f);
}

int pp_screen_to_img(App *s, PuiApp *ui, int sx, int sy, int *ix, int *iy)
{
    if (s->doc.w < 1 || s->doc.h < 1 || s->zoom <= 0.0f) return 0;
    float ox, oy;
    pp_view_origin(s, ui, &ox, &oy);
    float fx = ((float)sx - ox) / s->zoom;
    float fy = ((float)sy - oy) / s->zoom;
    int x = (int)floorf(fx), y = (int)floorf(fy);
    if (x < 0 || y < 0 || x >= s->doc.w || y >= s->doc.h) return 0;
    if (ix) *ix = x;
    if (iy) *iy = y;
    return 1;
}

void pp_ensure_frame_visible(App *s, PuiApp *ui)
{
    (void)ui;
    if (!s || s->doc.nframes < 1) return;
    int maxvis = s->frame_max_vis > 0 ? s->frame_max_vis : 1;
    if (s->doc.cur >= s->doc.nframes) s->doc.cur = s->doc.nframes - 1;
    if (s->doc.cur < 0) s->doc.cur = 0;
    if (s->frame_scroll > s->doc.nframes - 1) s->frame_scroll = s->doc.nframes - 1;
    if (s->frame_scroll < 0) s->frame_scroll = 0;
    if (s->doc.cur < s->frame_scroll) s->frame_scroll = s->doc.cur;
    if (s->doc.cur >= s->frame_scroll + maxvis) s->frame_scroll = s->doc.cur - maxvis + 1;
    if (s->frame_scroll > s->doc.nframes - maxvis) s->frame_scroll = s->doc.nframes - maxvis;
    if (s->frame_scroll < 0) s->frame_scroll = 0;
}

void pp_layout(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    s->card = (PuiRect){ cx, cy, cw, ch };
    s->toolbar_h = PP_TOOLBAR_H;
    s->strip_h = PP_FRAME_H;
    s->strip_y = cy + ch - s->strip_h;
    s->body_top = cy + s->toolbar_h + 2.0f;
    s->body_bottom = s->strip_y - 6.0f;
    if (s->body_bottom < s->body_top + 80.0f) s->body_bottom = s->body_top + 80.0f;

    /* ---- row 1 ------------------------------------------------------ */
    float x = cx + PP_BAR_PAD;
    float y1 = cy + 8.0f, bh = 26.0f;
    s->r_fg = (PuiRect){ x, y1 + 1.0f, 24.0f, 24.0f };
    s->r_bg = (PuiRect){ x + 14.0f, y1 + 5.0f, 24.0f, 24.0f };
    x += 42.0f + 5.0f;
    x = place_btn(&s->r_swap, x, y1, bh, "Swap", 11, 8.0f, 36.0f, 5.0f);
    x += 5.0f;
    for (int i = 0; i < PP_PALETTE_COUNT; i++) {
        s->r_pal[i] = (PuiRect){ x, y1 + 3.0f, 20.0f, 20.0f };
        x += 23.0f;
    }
    x += 4.0f;
    s->size_label_x = x;
    x += gfx_text_width(FONT_SANS_BOLD, 11, "Size", 4, 0.05f) + 5.0f;
    s->r_size_minus = (PuiRect){ x, y1, 24.0f, bh };
    x += 24.0f + 4.0f;
    s->size_val_x = x;
    x += 28.0f;
    s->r_size_plus = (PuiRect){ x, y1, 24.0f, bh };
    x += 24.0f + 8.0f;
    x = place_btn(&s->r_fill, x, y1, bh, "Fill", 11, 8.0f, 34.0f, 5.0f);
    x = place_btn(&s->r_flatten, x, y1, bh, "Flatten", 11, 8.0f, 46.0f, 5.0f);
    x = place_btn(&s->r_undo, x, y1, bh, "Undo", 11, 8.0f, 38.0f, 5.0f);
    x = place_btn(&s->r_redo, x, y1, bh, "Redo", 11, 8.0f, 38.0f, 5.0f);

    /* ---- row 2 ------------------------------------------------------ */
    x = cx + PP_BAR_PAD;
    float y2 = cy + 39.0f;
    x = place_btn(&s->r_fit, x, y2, bh, "Fit", 11, 8.0f, 32.0f, 5.0f);
    x = place_btn(&s->r_100, x, y2, bh, "100%", 11, 8.0f, 40.0f, 5.0f);
    x = place_btn(&s->r_zoom_out, x, y2, bh, "-", 11, 8.0f, 26.0f, 5.0f);
    x = place_btn(&s->r_zoom_in, x, y2, bh, "+", 11, 8.0f, 26.0f, 10.0f);
    x = place_btn(&s->r_fliph, x, y2, bh, "Flip H", 11, 8.0f, 44.0f, 5.0f);
    x = place_btn(&s->r_flipv, x, y2, bh, "Flip V", 11, 8.0f, 44.0f, 5.0f);
    x = place_btn(&s->r_rot90, x, y2, bh, "Rotate 90", 11, 8.0f, 62.0f, 5.0f);
    x = place_btn(&s->r_resize, x, y2, bh, "Resize...", 11, 8.0f, 54.0f, 5.0f);

    /* ---- tool rail -------------------------------------------------- */
    s->rail_x = cx + 12.0f;
    s->rail_y = s->body_top;
    s->rail_w = 92.0f;
    s->rail_h = s->body_bottom - s->body_top;
    float ty = s->rail_y + 2.0f;
    for (int i = 0; i < PP_TOOL_COUNT; i++) {
        s->r_tools[i] = (PuiRect){ s->rail_x + 4.0f, ty, s->rail_w - 8.0f, 28.0f };
        ty += 32.0f;
    }

    /* ---- canvas viewport -------------------------------------------- */
    s->vp.x = s->rail_x + s->rail_w + 10.0f;
    s->vp.y = s->body_top + 2.0f;
    s->vp.w = (cx + cw - 12.0f) - s->vp.x;
    s->vp.h = (s->body_bottom - s->body_top) - 4.0f;
    if (s->vp.w < 40.0f) s->vp.w = 40.0f;
    if (s->vp.h < 40.0f) s->vp.h = 40.0f;

    /* ---- frame strip ------------------------------------------------ */
    float sy = s->strip_y + 2.0f;
    s->frames_label_x = cx + PP_BAR_PAD;
    float label_w = gfx_text_width(FONT_SANS_BOLD, 10, "FRAMES", 6, 0.25f) + 12.0f;
    x = s->frames_label_x + label_w;
    x = place_btn(&s->r_fr_add, x, sy, 24.0f, "Add", 10, 7.0f, 28.0f, 4.0f);
    x = place_btn(&s->r_fr_dup, x, sy, 24.0f, "Dup", 10, 7.0f, 28.0f, 4.0f);
    x = place_btn(&s->r_fr_del, x, sy, 24.0f, "Del", 10, 7.0f, 28.0f, 4.0f);
    x = place_btn(&s->r_fr_delay, x, sy, 24.0f, "Delay", 10, 7.0f, 32.0f, 4.0f);
    x = place_btn(&s->r_fr_left, x, sy, 24.0f, "Move<", 10, 6.0f, 42.0f, 4.0f);
    x = place_btn(&s->r_fr_right, x, sy, 24.0f, "Move>", 10, 6.0f, 42.0f, 4.0f);
    x = place_btn(&s->r_fr_prev, x, sy, 24.0f, "Prev", 10, 7.0f, 30.0f, 4.0f);
    x = place_btn(&s->r_fr_next, x, sy, 24.0f, "Next", 10, 7.0f, 30.0f, 4.0f);
    x = place_btn(&s->r_fr_play, x, sy, 24.0f, "Play", 10, 7.0f, 34.0f, 4.0f);
    x = place_btn(&s->r_fr_onion, x, sy, 24.0f, "Onion", 10, 7.0f, 36.0f, 4.0f);

    s->frame_area_x = cx + PP_BAR_PAD;
    s->frame_area_y = sy + 28.0f;
    s->frame_cell_w = 80.0f;
    s->frame_thumb_h = 58.0f;
    float avail = cw - 2.0f * PP_BAR_PAD;
    int maxvis = (int)floorf((avail + 6.0f) / (s->frame_cell_w + 6.0f));
    if (maxvis < 1) maxvis = 1;
    s->frame_max_vis = maxvis;
    if (s->frame_scroll < 0) s->frame_scroll = 0;
    pp_ensure_frame_visible(s, ui);
}

/* ------------------------------------------------------------------ */
/* Draw helpers                                                       */
/* ------------------------------------------------------------------ */

static void checker_rgb(const Theme *th, int sx, int sy, int cell, int *r, int *g, int *b)
{
    int on = ((sx / cell) + (sy / cell)) & 1;
    uint32_t c;
    if (th->dark) c = on ? 0x343A44u : 0x282E37u;
    else c = on ? 0xF5F1EAu : 0xDED8CDu;
    *r = (int)((c >> 16) & 255u);
    *g = (int)((c >> 8) & 255u);
    *b = (int)(c & 255u);
}

static void over_base(int *br, int *bg, int *bb, const uint8_t *p, float scale)
{
    float a = (float)p[3] / 255.0f * scale;
    if (a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    int ai = (int)(a * 255.0f + 0.5f);
    *br = ((int)p[0] * ai + *br * (255 - ai) + 127) / 255;
    *bg = ((int)p[1] * ai + *bg * (255 - ai) + 127) / 255;
    *bb = ((int)p[2] * ai + *bb * (255 - ai) + 127) / 255;
}

static void canvas_put_rgb(Canvas *c, int x, int y, int r, int g, int b)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    uint8_t *d = c->px + ((size_t)y * (size_t)c->w + (size_t)x) * 4u;
    d[0] = (uint8_t)r; d[1] = (uint8_t)g; d[2] = (uint8_t)b; d[3] = 255;
}

/* Draw a frame scaled into dest (including checkerboard), clipped to cliprect. */
static void draw_scaled_frame(Canvas *c, const Theme *th, const PaintFrame *fr,
                              const PaintFrame *prev, int fw, int fh,
                              float dx, float dy, float dw, float dh,
                              PuiRect clip, int checker_cell, int onion)
{
    if (!fr || fw < 1 || fh < 1 || dw <= 0.0f || dh <= 0.0f) return;
    float fx0 = dx > clip.x ? dx : clip.x;
    float fy0 = dy > clip.y ? dy : clip.y;
    float fx1 = dx + dw < clip.x + clip.w ? dx + dw : clip.x + clip.w;
    float fy1 = dy + dh < clip.y + clip.h ? dy + dh : clip.y + clip.h;
    if (fx1 <= fx0 || fy1 <= fy0) return;
    int x0 = (int)floorf(fx0), y0 = (int)floorf(fy0);
    int x1 = (int)ceilf(fx1), y1 = (int)ceilf(fy1);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    for (int sy = y0; sy < y1; sy++) {
        int iy = (int)(((float)sy + 0.5f - dy) * (float)fh / dh);
        if (iy < 0) iy = 0;
        if (iy >= fh) iy = fh - 1;
        for (int sx = x0; sx < x1; sx++) {
            int ix = (int)(((float)sx + 0.5f - dx) * (float)fw / dw);
            if (ix < 0) ix = 0;
            if (ix >= fw) ix = fw - 1;
            int br, bg, bb;
            checker_rgb(th, sx, sy, checker_cell, &br, &bg, &bb);
            if (onion && prev) {
                const uint8_t *pp = prev->px + ((size_t)iy * (size_t)fw + (size_t)ix) * 4u;
                over_base(&br, &bg, &bb, pp, 0.28f);
            }
            const uint8_t *p = fr->px + ((size_t)iy * (size_t)fw + (size_t)ix) * 4u;
            over_base(&br, &bg, &bb, p, 1.0f);
            canvas_put_rgb(c, sx, sy, br, bg, bb);
        }
    }
}

static void draw_dashed_rect(Canvas *c, float x, float y, float w, float h,
                             float thickness, uint32_t color, float alpha)
{
    if (w <= 0.0f || h <= 0.0f) return;
    const float on = 6.0f, off = 4.0f, period = on + off;
    for (float p = 0.0f; p < w; p += period) {
        float seg = w - p < on ? w - p : on;
        gfx_fill_rect(c, x + p, y, seg, thickness, color, alpha);
        gfx_fill_rect(c, x + p, y + h - thickness, seg, thickness, color, alpha);
    }
    for (float p = 0.0f; p < h; p += period) {
        float seg = h - p < on ? h - p : on;
        gfx_fill_rect(c, x, y + p, thickness, seg, color, alpha);
        gfx_fill_rect(c, x + w - thickness, y + p, thickness, seg, color, alpha);
    }
}

static void draw_ring(Canvas *c, float cx, float cy, float r, uint32_t color, float alpha)
{
    if (r < 1.0f) r = 1.0f;
    int n = (int)(r * 3.0f) + 20;
    if (n < 24) n = 24;
    if (n > 180) n = 180;
    float px = cx + r, py = cy;
    for (int i = 1; i <= n; i++) {
        float a = 6.2831853f * (float)i / (float)n;
        float nx = cx + cosf(a) * r, ny = cy + sinf(a) * r;
        gfx_draw_line(c, px, py, nx, ny, 1.2f, color, alpha);
        px = nx; py = ny;
    }
}

static void draw_crosshair(Canvas *c, float cx, float cy, float arm, uint32_t color, float alpha)
{
    gfx_draw_line(c, cx - arm, cy, cx + arm, cy, 1.2f, color, alpha);
    gfx_draw_line(c, cx, cy - arm, cx, cy + arm, 1.2f, color, alpha);
}

static void draw_bar_btn(Canvas *c, App *s, PuiApp *ui, PuiRect r, const char *label,
                         int active, int enabled, int font_px)
{
    const Theme *th = ui->th;
    (void)s;
    int hover = enabled && ui->mouse_inside && !pui_modal_active(ui) &&
                in_rect(ui->mouse_x, ui->mouse_y, r);
    uint32_t fill = active ? th->accent_soft : (hover ? th->button_hover : th->button_bg);
    uint32_t border = active ? th->accent : th->button_border;
    uint32_t text = active ? th->accent : (enabled ? th->ink : th->muted);
    float alpha = enabled ? 1.0f : 0.45f;
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 7.5f, fill, enabled ? 1.0f : 0.55f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 7.0f, 1.0f,
                          border, active ? 0.85f : (enabled ? 0.95f : 0.45f));
    float tw = gfx_text_width(FONT_SANS_BOLD, font_px, label, strlen(label), 0.05f);
    float baseline = pui_centered_baseline(FONT_SANS_BOLD, font_px, r.y + r.h * 0.5f);
    if (tw > r.w - 6.0f) {
        pui_draw_text_fit(c, FONT_SANS_BOLD, font_px, r.x + 3.0f, baseline, r.w - 6.0f,
                          text, alpha, 0.05f, label, strlen(label));
    } else {
        gfx_draw_text(c, FONT_SANS_BOLD, font_px, r.x + (r.w - tw) * 0.5f, baseline,
                      text, alpha, label, strlen(label), 0.05f);
    }
}

static void draw_toolbar(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    float cx = s->card.x, cy = s->card.y, cw = s->card.w;
    char buf[32];

    gfx_fill_rect(c, cx + PP_BAR_PAD, cy + PP_TOOLBAR_H - 1.0f, cw - 2.0f * PP_BAR_PAD,
                  1.0f, th->border, 0.75f);

    /* FG/BG swatches */
    gfx_fill_round_rect(c, s->r_bg.x, s->r_bg.y, s->r_bg.w, s->r_bg.h, 4.0f, s->bg, 1.0f);
    gfx_stroke_round_rect(c, s->r_bg.x + 0.5f, s->r_bg.y + 0.5f, s->r_bg.w - 1.0f,
                          s->r_bg.h - 1.0f, 3.5f, 1.2f, th->ink_soft, 0.75f);
    gfx_fill_round_rect(c, s->r_fg.x, s->r_fg.y, s->r_fg.w, s->r_fg.h, 4.0f, s->fg, 1.0f);
    gfx_stroke_round_rect(c, s->r_fg.x + 0.5f, s->r_fg.y + 0.5f, s->r_fg.w - 1.0f,
                          s->r_fg.h - 1.0f, 3.5f, 1.2f, th->ink_soft, 0.90f);
    draw_bar_btn(c, s, ui, s->r_swap, "Swap", 0, 1, 11);

    for (int i = 0; i < PP_PALETTE_COUNT; i++) {
        PuiRect r = s->r_pal[i];
        gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 4.0f, pp_palette[i], 1.0f);
        if (pp_palette[i] == s->fg)
            gfx_stroke_round_rect(c, r.x - 1.0f, r.y - 1.0f, r.w + 2.0f, r.h + 2.0f, 5.0f,
                                  1.6f, th->accent, 1.0f);
        else
            gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 3.5f,
                                  1.0f, th->button_border, 0.9f);
    }

    float row1_cy = s->r_size_minus.y + s->r_size_minus.h * 0.5f;
    gfx_draw_text(c, FONT_SANS_BOLD, 11, s->size_label_x,
                  pui_centered_baseline(FONT_SANS_BOLD, 11, row1_cy), th->muted, 1.0f,
                  "Size", 4, 0.05f);
    snprintf(buf, sizeof(buf), "%d", s->brush_size);
    gfx_draw_text(c, FONT_SANS_BOLD, 11, s->size_val_x,
                  pui_centered_baseline(FONT_SANS_BOLD, 11, row1_cy), th->accent, 1.0f,
                  buf, strlen(buf), 0.05f);
    draw_bar_btn(c, s, ui, s->r_size_minus, "-", 0, s->brush_size > 1, 11);
    draw_bar_btn(c, s, ui, s->r_size_plus, "+", 0, s->brush_size < 64, 11);
    draw_bar_btn(c, s, ui, s->r_fill, "Fill", s->shape_fill, 1, 11);
    draw_bar_btn(c, s, ui, s->r_flatten, "Flatten", s->flatten, 1, 11);
    draw_bar_btn(c, s, ui, s->r_undo, "Undo", 0, pdoc_can_undo(&s->hist), 11);
    draw_bar_btn(c, s, ui, s->r_redo, "Redo", 0, pdoc_can_redo(&s->hist), 11);

    draw_bar_btn(c, s, ui, s->r_fit, "Fit", 0, 1, 11);
    draw_bar_btn(c, s, ui, s->r_100, "100%", 0, 1, 11);
    draw_bar_btn(c, s, ui, s->r_zoom_out, "-", 0, s->zoom > 0.021f, 11);
    draw_bar_btn(c, s, ui, s->r_zoom_in, "+", 0, s->zoom < 31.9f, 11);
    draw_bar_btn(c, s, ui, s->r_fliph, "Flip H", 0, 1, 11);
    draw_bar_btn(c, s, ui, s->r_flipv, "Flip V", 0, 1, 11);
    draw_bar_btn(c, s, ui, s->r_rot90, "Rotate 90", 0, 1, 11);
    draw_bar_btn(c, s, ui, s->r_resize, "Resize...", 0, 1, 11);
}

static void draw_tool_rail(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    for (int i = 0; i < PP_TOOL_COUNT; i++) {
        draw_bar_btn(c, s, ui, s->r_tools[i], pp_tool_names[i], s->tool == i, 1, 12);
    }
}

static void draw_viewport(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    float vx = s->vp.x, vy = s->vp.y, vw = s->vp.w, vh = s->vp.h;
    gfx_fill_round_rect(c, vx, vy, vw, vh, 10.0f, th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, vx + 0.5f, vy + 0.5f, vw - 1.0f, vh - 1.0f, 9.5f, 1.0f,
                          th->border, 0.95f);
    if (s->doc.nframes < 1 || s->doc.w < 1 || s->doc.h < 1) return;

    int disp = s->playing ? s->play_frame : s->doc.cur;
    if (disp < 0) disp = 0;
    if (disp >= s->doc.nframes) disp = s->doc.nframes - 1;
    const PaintFrame *fr = &s->doc.frames[disp];
    const PaintFrame *prev = (s->onion && !s->playing && disp > 0)
                             ? &s->doc.frames[disp - 1] : NULL;

    float ox, oy;
    pp_view_origin(s, ui, &ox, &oy);
    float iw = (float)s->doc.w * s->zoom;
    float ih = (float)s->doc.h * s->zoom;
    draw_scaled_frame(c, th, fr, prev, s->doc.w, s->doc.h, ox, oy, iw, ih,
                      s->vp, 10, s->onion && !s->playing);

    /* clip overlays to the viewport */
    canvas_set_clip(c, (int)floorf(vx), (int)floorf(vy), (int)ceilf(vx + vw),
                    (int)ceilf(vy + vh));
    gfx_fill_rect(c, ox, oy, iw, 1.0f, th->border, 0.85f);
    gfx_fill_rect(c, ox, oy + ih - 1.0f, iw, 1.0f, th->border, 0.85f);
    gfx_fill_rect(c, ox, oy, 1.0f, ih, th->border, 0.85f);
    gfx_fill_rect(c, ox + iw - 1.0f, oy, 1.0f, ih, th->border, 0.85f);

    if (s->has_selection && s->sel_w > 0 && s->sel_h > 0) {
        draw_dashed_rect(c, ox + (float)s->sel_x * s->zoom, oy + (float)s->sel_y * s->zoom,
                         (float)s->sel_w * s->zoom, (float)s->sel_h * s->zoom,
                         1.8f, th->accent_bright, 0.98f);
    }
    if (s->drag == PP_DRAG_CROP) {
        int x0 = s->crop_x0 < s->crop_x1 ? s->crop_x0 : s->crop_x1;
        int x1 = s->crop_x0 < s->crop_x1 ? s->crop_x1 : s->crop_x0;
        int y0 = s->crop_y0 < s->crop_y1 ? s->crop_y0 : s->crop_y1;
        int y1 = s->crop_y0 < s->crop_y1 ? s->crop_y1 : s->crop_y0;
        draw_dashed_rect(c, ox + (float)x0 * s->zoom, oy + (float)y0 * s->zoom,
                         (float)(x1 - x0 + 1) * s->zoom, (float)(y1 - y0 + 1) * s->zoom,
                         2.0f, th->accent_bright, 1.0f);
    }

    if (ui->mouse_inside && !pui_modal_active(ui) && !s->playing) {
        int ix, iy;
        if (in_rect(ui->mouse_x, ui->mouse_y, s->vp) &&
            pp_screen_to_img(s, ui, ui->mouse_x, ui->mouse_y, &ix, &iy)) {
            float mx = (float)ui->mouse_x + 0.5f, my = (float)ui->mouse_y + 0.5f;
            if (s->tool == PP_TOOL_BRUSH || s->tool == PP_TOOL_ERASER) {
                float rad = (float)s->brush_size * 0.5f * s->zoom;
                if (rad < 1.5f) rad = 1.5f;
                draw_ring(c, mx, my, rad, th->accent_bright, 0.95f);
            } else if (s->tool == PP_TOOL_PENCIL) {
                draw_crosshair(c, mx, my, 4.0f, th->accent_bright, 0.9f);
            } else if (s->tool == PP_TOOL_LINE || s->tool == PP_TOOL_RECT ||
                       s->tool == PP_TOOL_ELLIPSE) {
                draw_crosshair(c, mx, my, 7.0f, th->accent_bright, 0.9f);
            }
        }
    }
    canvas_reset_clip(c);
}

static void draw_frame_strip(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    float cx = s->card.x, cw = s->card.w;

    gfx_fill_rect(c, cx + PP_BAR_PAD, s->strip_y - 5.0f, cw - 2.0f * PP_BAR_PAD, 1.0f,
                  th->border, 0.75f);
    float label_cy = s->r_fr_add.y + s->r_fr_add.h * 0.5f;
    gfx_draw_text(c, FONT_SANS_BOLD, 10, s->frames_label_x,
                  pui_centered_baseline(FONT_SANS_BOLD, 10, label_cy), th->muted, 1.0f,
                  "FRAMES", 6, 0.25f);
    int multi = s->doc.nframes > 1;
    draw_bar_btn(c, s, ui, s->r_fr_add, "Add", 0, s->doc.nframes < PDOC_MAX_FRAMES, 10);
    draw_bar_btn(c, s, ui, s->r_fr_dup, "Dup", 0, s->doc.nframes < PDOC_MAX_FRAMES, 10);
    draw_bar_btn(c, s, ui, s->r_fr_del, "Del", 0, multi, 10);
    draw_bar_btn(c, s, ui, s->r_fr_delay, "Delay", 0, 1, 10);
    draw_bar_btn(c, s, ui, s->r_fr_left, "Move<", 0, multi, 10);
    draw_bar_btn(c, s, ui, s->r_fr_right, "Move>", 0, multi, 10);
    draw_bar_btn(c, s, ui, s->r_fr_prev, "Prev", 0, multi, 10);
    draw_bar_btn(c, s, ui, s->r_fr_next, "Next", 0, multi, 10);
    draw_bar_btn(c, s, ui, s->r_fr_play, s->playing ? "Stop" : "Play", s->playing, multi, 10);
    draw_bar_btn(c, s, ui, s->r_fr_onion, "Onion", s->onion, multi, 10);

    if (s->doc.nframes < 1) return;
    int maxvis = s->frame_max_vis > 0 ? s->frame_max_vis : 1;
    int target = s->playing ? s->play_frame : s->doc.cur;
    for (int j = 0; j < maxvis; j++) {
        int i = s->frame_scroll + j;
        if (i >= s->doc.nframes) break;
        float cell_x = s->frame_area_x + (float)j * (s->frame_cell_w + 6.0f);
        float cell_y = s->frame_area_y;
        gfx_fill_round_rect(c, cell_x, cell_y, s->frame_cell_w, s->frame_thumb_h, 8.0f,
                            th->table_alt, 0.75f);
        PaintFrame *fr = &s->doc.frames[i];
        float avail_w = s->frame_cell_w - 8.0f, avail_h = s->frame_thumb_h - 6.0f;
        float sc = avail_w / (float)s->doc.w;
        float sy = avail_h / (float)s->doc.h;
        if (sy < sc) sc = sy;
        float dw = (float)s->doc.w * sc, dh = (float)s->doc.h * sc;
        float dx = cell_x + (s->frame_cell_w - dw) * 0.5f;
        float dy = cell_y + (s->frame_thumb_h - dh) * 0.5f;
        PuiRect cell_clip = { dx, dy, dw, dh };
        draw_scaled_frame(c, th, fr, NULL, s->doc.w, s->doc.h, dx, dy, dw, dh,
                          cell_clip, 6, 0);
        int hover = ui->mouse_inside && !pui_modal_active(ui) &&
                    in_rect(ui->mouse_x, ui->mouse_y,
                            (PuiRect){ cell_x, cell_y, s->frame_cell_w, s->frame_thumb_h });
        if (i == target) {
            gfx_stroke_round_rect(c, cell_x + 0.5f, cell_y + 0.5f, s->frame_cell_w - 1.0f,
                                  s->frame_thumb_h - 1.0f, 7.5f, 2.0f, th->accent, 1.0f);
        } else if (hover) {
            gfx_stroke_round_rect(c, cell_x + 0.5f, cell_y + 0.5f, s->frame_cell_w - 1.0f,
                                  s->frame_thumb_h - 1.0f, 7.5f, 1.5f, th->button_border, 1.0f);
        }
        char num[24];
        snprintf(num, sizeof(num), "%d", i + 1);
        float nw = gfx_text_width(FONT_SANS_BOLD, 9, num, strlen(num), 0.0f) + 10.0f;
        gfx_fill_round_rect(c, cell_x + 3.0f, cell_y + 3.0f, nw, 15.0f, 5.0f, th->card, 0.86f);
        gfx_draw_text(c, FONT_SANS_BOLD, 9, cell_x + 8.0f,
                      pui_centered_baseline(FONT_SANS_BOLD, 9, cell_y + 10.5f),
                      i == s->doc.cur ? th->accent : th->ink_soft, 1.0f, num, strlen(num), 0.0f);
    }
}

void pp_draw(App *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    pp_layout(s, ui);
    Canvas *c = &ui->canvas;
    pui_draw_card(c, ui->th, s->card.x, s->card.y, s->card.w, s->card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_tool_rail(s, ui);
    draw_viewport(s, ui);
    draw_frame_strip(s, ui);
}
