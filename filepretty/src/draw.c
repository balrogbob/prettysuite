/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - layout and drawing for filepretty's dual-pane file manager UI. */
#include "fileapp.h"
#include "pc.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FP_PAD 12.0f
#define FP_PREVIEW_H 172.0f
#define FP_TOOLBAR_H 28.0f

static int in_rect(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)y >= r.y &&
           (float)x < r.x + r.w && (float)y < r.y + r.h;
}

static float measure_btn(const char *label, int px, float pad, float minw)
{
    float w = gfx_text_width(FONT_SANS_BOLD, px, label, strlen(label), 0.05f) + pad * 2.0f;
    return w < minw ? minw : w;
}

static float place_btn(PuiRect *r, float x, float y, float h, const char *label, int px,
                       float pad, float minw, float gap)
{
    float w = measure_btn(label, px, pad, minw);
    r->x = x; r->y = y; r->w = w; r->h = h;
    return x + w + gap;
}

void fp_layout(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    s->card = (PuiRect){ cx, cy, cw, ch };

    float toolbar_y = cy + 10.0f;
    float x = cx + FP_PAD;
    x = place_btn(&s->r_copy, x, toolbar_y, FP_TOOLBAR_H, "Copy", 11, 8.0f, 36.0f, 5.0f);
    x = place_btn(&s->r_move, x, toolbar_y, FP_TOOLBAR_H, "Move", 11, 8.0f, 36.0f, 5.0f);
    x = place_btn(&s->r_rename, x, toolbar_y, FP_TOOLBAR_H, "Rename", 11, 8.0f, 46.0f, 5.0f);
    x = place_btn(&s->r_delete, x, toolbar_y, FP_TOOLBAR_H, "Delete", 11, 8.0f, 44.0f, 5.0f);
    x = place_btn(&s->r_chmod, x, toolbar_y, FP_TOOLBAR_H, "Chmod", 11, 8.0f, 44.0f, 5.0f);
    x = place_btn(&s->r_path, x, toolbar_y, FP_TOOLBAR_H, "Path", 11, 8.0f, 36.0f, 5.0f);
    x = place_btn(&s->r_recent, x, toolbar_y, FP_TOOLBAR_H, "Recent", 11, 8.0f, 44.0f, 5.0f);
    x = place_btn(&s->r_filter, x, toolbar_y, FP_TOOLBAR_H, "Filter", 11, 8.0f, 40.0f, 5.0f);

    float panes_y = cy + 44.0f;
    float preview_h = FP_PREVIEW_H;
    if (preview_h > ch * 0.36f) preview_h = ch * 0.36f;
    if (preview_h < 120.0f) preview_h = 120.0f;
    float preview_y = cy + ch - FP_PAD - preview_h;
    float pane_h = preview_y - 8.0f - panes_y;
    if (pane_h < 120.0f) pane_h = 120.0f;
    s->preview_rect = (PuiRect){ cx + FP_PAD, preview_y, cw - 2.0f * FP_PAD, preview_h };
    float pane_w = (cw - 2.0f * FP_PAD - 10.0f) * 0.5f;
    if (pane_w < 100.0f) pane_w = 100.0f;

    for (int i = 0; i < FP_PANE_COUNT; i++) {
        FpPane *p = &s->panes[i];
        float px = cx + FP_PAD + (float)i * (pane_w + 10.0f);
        p->rect = (PuiRect){ px, panes_y, pane_w, pane_h };
        p->header = (PuiRect){ px, panes_y, pane_w, 32.0f };
        p->colhdr = (PuiRect){ px, panes_y + 34.0f, pane_w, 20.0f };
        p->list_area = (PuiRect){ px + 4.0f, panes_y + 56.0f, pane_w - 8.0f, pane_h - 62.0f };
        if (p->list_area.h < FP_ROW_H) p->list_area.h = FP_ROW_H;
        p->rows_visible = (int)floorf(p->list_area.h / FP_ROW_H);
        if (p->rows_visible < 1) p->rows_visible = 1;

        float home_w = measure_btn("Home", 10, 6.0f, 32.0f);
        float up_w = measure_btn("Up", 10, 6.0f, 24.0f);
        float right = p->header.x + p->header.w - 8.0f;
        p->r_home = (PuiRect){ right - home_w, p->header.y + 5.0f, home_w, 22.0f };
        p->r_up = (PuiRect){ p->r_home.x - 4.0f - up_w, p->header.y + 5.0f, up_w, 22.0f };
        p->mark_x = p->list_area.x + 8.0f;
        p->name_x = p->list_area.x + 46.0f;
        p->mod_right = p->list_area.x + p->list_area.w - 8.0f;
        p->size_right = p->mod_right - 118.0f;
    }

    if (s->popup == FP_POPUP_RECENT) {
        float pw = cw - 80.0f;
        if (pw > 680.0f) pw = 680.0f;
        if (pw < 320.0f) pw = 320.0f;
        float rows = (float)(s->nrecent > 0 ? s->nrecent : 1);
        float ph = 42.0f + rows * 30.0f + 38.0f;
        float px = cx + (cw - pw) * 0.5f;
        float py = cy + (ch - ph) * 0.5f;
        if (py < cy + 20.0f) py = cy + 20.0f;
        s->popup_rect = (PuiRect){ px, py, pw, ph };
        s->popup_list_y = py + 42.0f;
    }
}

/* ------------------------------------------------------------------ */
/* Small drawing helpers                                               */
/* ------------------------------------------------------------------ */

static void draw_bar_btn(Canvas *c, PuiApp *ui, PuiRect r, const char *label,
                         int active, int enabled, int font_px)
{
    const Theme *th = ui->th;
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

static void canvas_put_rgb(Canvas *c, int x, int y, int r, int g, int b)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    uint8_t *d = c->px + ((size_t)y * (size_t)c->w + (size_t)x) * 4u;
    d[0] = (uint8_t)r; d[1] = (uint8_t)g; d[2] = (uint8_t)b; d[3] = 255;
}

static void draw_preview_image(Canvas *c, const Theme *th, const PreviewData *pv,
                               float dx, float dy, float dw, float dh)
{
    if (!pv->img || pv->img_w < 1 || pv->img_h < 1 || dw <= 0.0f || dh <= 0.0f) return;
    float fx0 = dx < 0 ? 0 : dx, fy0 = dy < 0 ? 0 : dy;
    float fx1 = dx + dw > (float)c->w ? (float)c->w : dx + dw;
    float fy1 = dy + dh > (float)c->h ? (float)c->h : dy + dh;
    if (fx1 <= fx0 || fy1 <= fy0) return;
    int x0 = (int)floorf(fx0), y0 = (int)floorf(fy0);
    int x1 = (int)ceilf(fx1), y1 = (int)ceilf(fy1);
    for (int sy = y0; sy < y1; sy++) {
        int iy = (int)(((float)sy + 0.5f - dy) * (float)pv->img_h / dh);
        if (iy < 0) iy = 0;
        if (iy >= pv->img_h) iy = pv->img_h - 1;
        for (int sx = x0; sx < x1; sx++) {
            int ix = (int)(((float)sx + 0.5f - dx) * (float)pv->img_w / dw);
            if (ix < 0) ix = 0;
            if (ix >= pv->img_w) ix = pv->img_w - 1;
            int br, bg, bb;
            checker_rgb(th, sx, sy, 6, &br, &bg, &bb);
            const uint8_t *p = pv->img + ((size_t)iy * (size_t)pv->img_w + (size_t)ix) * 4u;
            unsigned a = p[3];
            if (a) {
                br = ((int)p[0] * (int)a + br * (255 - (int)a) + 127) / 255;
                bg = ((int)p[1] * (int)a + bg * (255 - (int)a) + 127) / 255;
                bb = ((int)p[2] * (int)a + bb * (255 - (int)a) + 127) / 255;
            }
            canvas_put_rgb(c, sx, sy, br, bg, bb);
        }
    }
}

static void draw_mark_box(Canvas *c, const Theme *th, float x, float y, int marked)
{
    gfx_fill_round_rect(c, x, y, 12.0f, 12.0f, 3.0f, marked ? th->accent : th->card, 1.0f);
    gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, 11.0f, 11.0f, 2.7f, 1.2f,
                          marked ? th->accent : th->button_border, 1.0f);
    if (marked) {
        gfx_draw_line(c, x + 3.0f, y + 6.2f, x + 5.4f, y + 8.6f, 1.6f, 0xFFFFFFu, 1.0f);
        gfx_draw_line(c, x + 5.4f, y + 8.6f, x + 9.2f, y + 3.5f, 1.6f, 0xFFFFFFu, 1.0f);
    }
}

static void draw_folder_icon(Canvas *c, const Theme *th, float gx, float cy)
{
    gfx_fill_round_rect(c, gx, cy - 5.0f, 7.0f, 5.0f, 1.5f, th->accent, 0.78f);
    gfx_fill_round_rect(c, gx, cy - 3.0f, 14.0f, 10.0f, 2.0f, th->accent, 0.94f);
}

static void draw_file_icon(Canvas *c, const Theme *th, float gx, float cy)
{
    gfx_stroke_round_rect(c, gx + 2.0f, cy - 7.0f, 10.0f, 13.0f, 2.0f, 1.2f, th->muted, 0.9f);
    gfx_draw_line(c, gx + 5.0f, cy - 2.0f, gx + 9.0f, cy - 2.0f, 1.0f, th->muted, 0.6f);
    gfx_draw_line(c, gx + 5.0f, cy + 1.5f, gx + 9.0f, cy + 1.5f, 1.0f, th->muted, 0.6f);
}

/* ------------------------------------------------------------------ */
/* Toolbar / panes / preview                                           */
/* ------------------------------------------------------------------ */

static void draw_toolbar(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    draw_bar_btn(c, ui, s->r_copy, "Copy", 0, s->job == NULL, 11);
    draw_bar_btn(c, ui, s->r_move, "Move", 0, s->job == NULL, 11);
    draw_bar_btn(c, ui, s->r_rename, "Rename", 0, s->job == NULL, 11);
    draw_bar_btn(c, ui, s->r_delete, "Delete", 0, s->job == NULL, 11);
    draw_bar_btn(c, ui, s->r_chmod, "Chmod", 0, s->job == NULL, 11);
    draw_bar_btn(c, ui, s->r_path, "Path", 0, s->job == NULL, 11);
    draw_bar_btn(c, ui, s->r_recent, "Recent", 0, s->job == NULL && s->nrecent > 0, 11);
    draw_bar_btn(c, ui, s->r_filter, "Filter", s->panes[s->active].filter[0] != '\0',
                 s->job == NULL, 11);

    const char *hint = "F5 Copy \xC2\xB7 F6 Move \xC2\xB7 F4 Rename \xC2\xB7 Del Delete";
    float hw = gfx_text_width(FONT_SANS, 10, hint, strlen(hint), 0.02f);
    float hint_left = s->r_filter.x + s->r_filter.w + 14.0f;
    float hint_right = s->card.x + s->card.w - FP_PAD - 2.0f;
    if (hint_right - hint_left >= hw) {
        float baseline = pui_centered_baseline(FONT_SANS, 10,
                                               s->r_filter.y + s->r_filter.h * 0.5f);
        gfx_draw_text(c, FONT_SANS, 10, hint_right - hw, baseline, th->muted, 0.85f,
                      hint, strlen(hint), 0.02f);
    }
}

static void draw_pane(App *s, PuiApp *ui, int pi)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    FpPane *p = &s->panes[pi];
    int active = s->active == pi;

    gfx_fill_round_rect(c, p->rect.x, p->rect.y, p->rect.w, p->rect.h, 10.0f,
                        th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, p->rect.x + 0.5f, p->rect.y + 0.5f, p->rect.w - 1.0f,
                          p->rect.h - 1.0f, 9.5f, active ? 1.6f : 1.0f,
                          active ? th->accent : th->border, active ? 0.95f : 0.85f);

    /* address row */
    float path_max = p->r_up.x - p->header.x - 20.0f;
    if (path_max < 40.0f) path_max = 40.0f;
    float hbase = pui_centered_baseline(FONT_SANS_BOLD, 12,
                                        p->header.y + p->header.h * 0.5f);
    pui_draw_text_tail(c, FONT_SANS_BOLD, 12, p->header.x + 12.0f, hbase, path_max,
                       th->ink, 1.0f, p->path[0] ? p->path : ".");
    draw_bar_btn(c, ui, p->r_up, "Up", 0, !pc_path_is_root(p->path), 10);
    draw_bar_btn(c, ui, p->r_home, "Home", 0, 1, 10);

    /* column headers */
    float cbase = pui_centered_baseline(FONT_SANS_BOLD, 9,
                                        p->colhdr.y + p->colhdr.h * 0.5f);
    gfx_draw_text(c, FONT_SANS_BOLD, 9, p->name_x, cbase, th->muted, 1.0f, "Name", 4, 0.12f);
    const char *sz = "Size", *md = "Modified";
    pui_draw_text_right(c, FONT_SANS_BOLD, 9, p->size_right, cbase, th->muted, 1.0f,
                        0.12f, sz, strlen(sz));
    pui_draw_text_right(c, FONT_SANS_BOLD, 9, p->mod_right, cbase, th->muted, 1.0f,
                        0.12f, md, strlen(md));
    gfx_fill_rect(c, p->rect.x + 8.0f, p->colhdr.y + p->colhdr.h - 1.0f,
                  p->rect.w - 16.0f, 1.0f, th->border, 0.7f);

    /* rows */
    float name_max = p->size_right - 58.0f - p->name_x;
    if (name_max < 24.0f) name_max = 24.0f;
    int hover_row = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && s->job == NULL &&
        in_rect(ui->mouse_x, ui->mouse_y, p->list_area)) {
        hover_row = (int)floorf(((float)ui->mouse_y - p->list_area.y) / FP_ROW_H);
    }
    canvas_set_clip(c, (int)floorf(p->list_area.x), (int)floorf(p->list_area.y),
                    (int)ceilf(p->list_area.x + p->list_area.w),
                    (int)ceilf(p->list_area.y + p->list_area.h));
    for (int j = 0; j < p->rows_visible; j++) {
        int idx = p->scroll + j;
        if (idx >= p->nview) break;
        int vi = p->view[idx];
        if (vi < 0 || vi >= p->list.count) continue;
        const FEntry *e = &p->list.items[vi];
        float ry = p->list_area.y + (float)j * FP_ROW_H;
        if (idx == p->sel) {
            uint32_t fill = active ? th->accent_soft : th->button_bg;
            gfx_fill_round_rect(c, p->list_area.x + 2.0f, ry + 1.0f,
                                p->list_area.w - 6.0f, FP_ROW_H - 2.0f, 6.0f,
                                fill, active ? 1.0f : 0.95f);
            if (active) {
                gfx_fill_round_rect(c, p->list_area.x + 2.0f, ry + 5.0f, 2.5f,
                                    FP_ROW_H - 10.0f, 1.25f, th->accent, 1.0f);
            }
        } else if (hover_row == j) {
            gfx_fill_round_rect(c, p->list_area.x + 2.0f, ry + 1.0f,
                                p->list_area.w - 6.0f, FP_ROW_H - 2.0f, 6.0f,
                                th->button_hover, 0.65f);
        }
        int marked = (p->marks && vi < p->marks_cap) ? p->marks[vi] : 0;
        draw_mark_box(c, th, p->mark_x, ry + 7.0f, marked);
        float gx = p->list_area.x + 26.0f;
        float mid = ry + FP_ROW_H * 0.5f;
        if (e->is_dir) draw_folder_icon(c, th, gx, mid);
        else draw_file_icon(c, th, gx, mid);

        float nbase = pui_centered_baseline(FONT_SANS, 12, mid);
        uint32_t name_color = e->hidden ? th->ink_soft : th->ink;
        pui_draw_text_tail(c, FONT_SANS, 12, p->name_x, nbase, name_max, name_color,
                           e->is_link ? 0.8f : 1.0f, e->name);

        char buf[64];
        float mbase = pui_centered_baseline(FONT_MONO, 9, mid);
        if (e->is_dir) {
            gfx_draw_text(c, FONT_MONO, 9, p->size_right - 12.0f, mbase, th->muted, 0.8f,
                          "--", 2, 0.0f);
        } else {
            pc_format_size(e->size, buf, sizeof(buf));
            pui_draw_text_right(c, FONT_MONO, 9, p->size_right, mbase, th->ink_soft, 0.9f,
                                0.0f, buf, strlen(buf));
        }
        pc_format_time(e->mtime, buf, sizeof(buf));
        pui_draw_text_right(c, FONT_MONO, 9, p->mod_right, mbase, th->muted, 0.95f,
                            0.0f, buf, strlen(buf));
    }
    if (p->nview == 0) {
        const char *msg = p->filter[0] ? "No entries match the filter"
                                       : "This folder is empty";
        float w = gfx_text_width(FONT_SANS_ITALIC, 11, msg, strlen(msg), 0.0f);
        float mx = p->list_area.x + (p->list_area.w - w) * 0.5f;
        if (mx < p->list_area.x + 8.0f) mx = p->list_area.x + 8.0f;
        gfx_draw_text(c, FONT_SANS_ITALIC, 11, mx, p->list_area.y + 30.0f, th->muted,
                      0.9f, msg, strlen(msg), 0.0f);
    }
    canvas_reset_clip(c);

    /* scrollbar */
    if (p->nview > p->rows_visible && p->rows_visible > 0) {
        float track_x = p->list_area.x + p->list_area.w - 2.0f;
        float track_h = p->list_area.h;
        float thumb_h = track_h * (float)p->rows_visible / (float)p->nview;
        if (thumb_h < 18.0f) thumb_h = 18.0f;
        int maxscroll = p->nview - p->rows_visible;
        float frac = maxscroll > 0 ? (float)p->scroll / (float)maxscroll : 0.0f;
        float thumb_y = p->list_area.y + (track_h - thumb_h) * frac;
        gfx_fill_round_rect(c, track_x, p->list_area.y, 3.0f, track_h, 1.5f,
                            th->border, 0.35f);
        gfx_fill_round_rect(c, track_x, thumb_y, 3.0f, thumb_h, 1.5f,
                            th->accent, 0.75f);
    }
}

static void draw_preview(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect pr = s->preview_rect;
    gfx_fill_round_rect(c, pr.x, pr.y, pr.w, pr.h, 10.0f, th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, pr.x + 0.5f, pr.y + 0.5f, pr.w - 1.0f, pr.h - 1.0f, 9.5f,
                          1.0f, th->border, 0.9f);

    FEntry *e = fp_active_entry(s);
    if (!e) {
        const char *msg = "Select a file or folder to see its preview";
        float w = gfx_text_width(FONT_SANS_ITALIC, 12, msg, strlen(msg), 0.0f);
        float mx = pr.x + (pr.w - w) * 0.5f;
        if (mx < pr.x + 10.0f) mx = pr.x + 10.0f;
        gfx_draw_text(c, FONT_SANS_ITALIC, 12, mx,
                      pui_centered_baseline(FONT_SANS_ITALIC, 12, pr.y + pr.h * 0.5f),
                      th->muted, 0.95f, msg, strlen(msg), 0.0f);
        return;
    }

    float left_w = 288.0f;
    if (pr.w < 720.0f) left_w = pr.w * 0.36f;
    if (left_w < 180.0f) left_w = 180.0f;
    float lx = pr.x + 14.0f;
    float title_base = pr.y + 25.0f;
    pui_draw_text_fit(c, FONT_SANS_BOLD, 13, lx, title_base, left_w - 28.0f, th->ink, 1.0f,
                      0.02f, e->name, strlen(e->name));

    char buf[256], tbuf[64];
    pc_format_time(e->mtime, tbuf, sizeof(tbuf));
    if (e->is_dir)
        snprintf(buf, sizeof(buf), "Folder \xC2\xB7 %s", tbuf);
    else {
        char sbuf[32];
        pc_format_size(e->size, sbuf, sizeof(sbuf));
        snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s", sbuf, tbuf);
    }
    pui_draw_text_fit(c, FONT_SANS, 10, lx, pr.y + 46.0f, left_w - 28.0f, th->ink_soft, 0.95f,
                      0.01f, buf, strlen(buf));

    snprintf(buf, sizeof(buf), "Mode %04o%s", (unsigned)(e->mode & 07777u),
             e->is_link ? " \xC2\xB7 symlink" : "");
    pui_draw_text_fit(c, FONT_MONO, 9, lx, pr.y + 64.0f, left_w - 28.0f, th->muted, 0.95f,
                      0.0f, buf, strlen(buf));
    if (s->preview.kind == PV_IMAGE) {
        snprintf(buf, sizeof(buf), "%dx%d pixels", s->preview.img_w, s->preview.img_h);
        pui_draw_text_fit(c, FONT_MONO, 9, lx, pr.y + 79.0f, left_w - 28.0f, th->muted, 0.95f,
                          0.0f, buf, strlen(buf));
    }

    /* parent path tail */
    FpPane *p = &s->panes[s->active];
    pui_draw_text_fit(c, FONT_MONO, 9, lx, pr.y + pr.h - 14.0f, left_w - 28.0f,
                      th->muted, 0.85f, 0.0f, p->path, strlen(p->path));

    float divx = pr.x + left_w + 4.0f;
    gfx_fill_rect(c, divx, pr.y + 12.0f, 1.0f, pr.h - 24.0f, th->border, 0.65f);

    float cx = divx + 14.0f;
    float cy = pr.y + 10.0f;
    float cw = pr.x + pr.w - 14.0f - cx;
    float ch = pr.h - 20.0f;
    if (cw < 30.0f) cw = 30.0f;
    const PreviewData *pv = &s->preview;
    switch (pv->kind) {
    case PV_IMAGE: {
        float sc = cw / (float)pv->img_w;
        float sy = ch / (float)pv->img_h;
        if (sy < sc) sc = sy;
        float dw = (float)pv->img_w * sc, dh = (float)pv->img_h * sc;
        float dx = cx + (cw - dw) * 0.5f, dy = cy + (ch - dh) * 0.5f;
        draw_preview_image(c, th, pv, dx, dy, dw, dh);
        gfx_stroke_round_rect(c, dx - 0.5f, dy - 0.5f, dw + 1.0f, dh + 1.0f, 3.0f,
                              1.0f, th->border, 0.8f);
        break;
    }
    case PV_TEXT: {
        int max_lines = (int)floorf(ch / 16.0f);
        if (max_lines < 1) max_lines = 1;
        size_t pos = 0;
        int line = 0;
        const char *text = pv->text ? pv->text : "";
        while (pos < pv->text_len && line < max_lines) {
            size_t start = pos;
            while (pos < pv->text_len && text[pos] != '\n') pos++;
            size_t end = pos;
            if (pos < pv->text_len) pos++;
            if (end > start && text[end - 1] == '\r') end--;
            char lbuf[512];
            size_t llen = 0;
            for (size_t i = start; i < end && llen + 5u < sizeof(lbuf); i++) {
                unsigned char b = (unsigned char)text[i];
                if (b == '\t') {
                    size_t add = 4u - (llen % 4u);
                    while (add-- > 0 && llen + 1u < sizeof(lbuf)) lbuf[llen++] = ' ';
                } else if (b < 0x20) {
                    lbuf[llen++] = ' ';
                } else {
                    lbuf[llen++] = (char)b;
                }
            }
            float base = cy + 12.0f + (float)line * 16.0f;
            pui_draw_text_fit(c, FONT_MONO, 10, cx, base, cw, th->ink, 0.95f, 0.0f,
                              lbuf, llen);
            line++;
        }
        if (pv->text_len == 0) {
            gfx_draw_text(c, FONT_SANS_ITALIC, 11, cx, cy + 18.0f, th->muted, 0.9f,
                          "(empty file)", 12, 0.0f);
        }
        break;
    }
    case PV_DIR: {
        const char *msg = "Folder \xE2\x80\x94 double-click or press Enter to open";
        pui_draw_text_fit(c, FONT_SANS_ITALIC, 11, cx,
                          pui_centered_baseline(FONT_SANS_ITALIC, 11, cy + ch * 0.5f),
                          cw, th->muted, 0.95f, 0.0f, msg, strlen(msg));
        break;
    }
    case PV_BINARY: {
        const char *msg = "Binary file \xE2\x80\x94 no text preview";
        pui_draw_text_fit(c, FONT_SANS_ITALIC, 11, cx,
                          pui_centered_baseline(FONT_SANS_ITALIC, 11, cy + ch * 0.5f),
                          cw, th->muted, 0.95f, 0.0f, msg, strlen(msg));
        break;
    }
    case PV_ERROR: {
        pui_draw_text_fit(c, FONT_SANS, 11, cx,
                          pui_centered_baseline(FONT_SANS, 11, cy + ch * 0.5f),
                          cw, pui_color_error(th), 1.0f, 0.0f,
                          pv->msg[0] ? pv->msg : "Cannot preview this file",
                          strlen(pv->msg[0] ? pv->msg : "Cannot preview this file"));
        break;
    }
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Overlays                                                            */
/* ------------------------------------------------------------------ */

static void draw_popup(App *s, PuiApp *ui)
{
    if (s->popup != FP_POPUP_RECENT) return;
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    gfx_fill_round_rect(c, s->card.x, s->card.y, s->card.w, s->card.h, 16.0f,
                        0x000000u, th->dark ? 0.35f : 0.16f);
    pui_draw_card(c, th, s->popup_rect.x, s->popup_rect.y, s->popup_rect.w,
                  s->popup_rect.h, 14.0f, 1);
    PuiRect pr = s->popup_rect;
    gfx_draw_text(c, FONT_SANS_BOLD, 14, pr.x + 18.0f, pr.y + 27.0f, th->ink, 1.0f,
                  "Recent locations", 16, 0.01f);
    const char *hint = "Enter open \xC2\xB7 Esc close";
    pui_draw_text_right(c, FONT_SANS, 10, pr.x + pr.w - 18.0f, pr.y + 26.0f, th->muted,
                        0.95f, 0.01f, hint, strlen(hint));
    if (s->nrecent == 0) {
        gfx_draw_text(c, FONT_SANS_ITALIC, 11, pr.x + 18.0f, s->popup_list_y + 17.0f,
                      th->muted, 0.9f, "No recent folders yet", 22, 0.0f);
        return;
    }
    for (int i = 0; i < s->nrecent; i++) {
        float ry = s->popup_list_y + (float)i * 30.0f;
        if (i == s->popup_sel) {
            gfx_fill_round_rect(c, pr.x + 10.0f, ry + 1.0f, pr.w - 20.0f, 28.0f, 7.0f,
                                th->accent_soft, 1.0f);
            gfx_fill_round_rect(c, pr.x + 10.0f, ry + 6.0f, 2.5f, 18.0f, 1.25f,
                                th->accent, 1.0f);
        }
        float base = pui_centered_baseline(FONT_SANS, 12, ry + 15.0f);
        pui_draw_text_tail(c, FONT_SANS, 12, pr.x + 22.0f, base, pr.w - 44.0f,
                           i == s->popup_sel ? th->accent : th->ink, 1.0f,
                           s->recent[i]);
    }
}

static void draw_job(App *s, PuiApp *ui)
{
    if (!s->job) return;
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    int op_i = 0, op_n = 0, fdone = 0, ftotal = 0;
    uint64_t bdone = 0, btotal = 0;
    const char *cur = "";
    fo_job_progress(s->job, &op_i, &op_n, &fdone, &ftotal, &bdone, &btotal, &cur);
    float frac = 0.0f;
    if (btotal > 0) frac = (float)((double)bdone / (double)btotal);
    else if (op_n > 0) frac = (float)op_i / (float)op_n;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;

    gfx_fill_round_rect(c, s->card.x, s->card.y, s->card.w, s->card.h, 16.0f,
                        0x000000u, th->dark ? 0.40f : 0.20f);
    float pw = s->card.w - 80.0f;
    if (pw > 580.0f) pw = 580.0f;
    if (pw < 340.0f) pw = 340.0f;
    float ph = 158.0f;
    float px = s->card.x + (s->card.w - pw) * 0.5f;
    float py = s->card.y + (s->card.h - ph) * 0.5f;
    pui_draw_card(c, th, px, py, pw, ph, 14.0f, 1);

    char title[64];
    snprintf(title, sizeof(title), "%s\xE2\x80\xA6", s->job_label[0] ? s->job_label : "Working");
    gfx_draw_text(c, FONT_SANS_BOLD, 14, px + 20.0f, py + 30.0f, th->ink, 1.0f,
                  title, strlen(title), 0.01f);
    char pct[32];
    snprintf(pct, sizeof(pct), "%d%%", (int)lroundf(frac * 100.0f));
    pui_draw_text_right(c, FONT_MONO_BOLD, 11, px + pw - 20.0f, py + 29.0f, th->accent,
                        1.0f, 0.0f, pct, strlen(pct));

    pui_draw_text_tail(c, FONT_MONO, 10, px + 20.0f, py + 54.0f, pw - 40.0f,
                       th->ink_soft, 0.95f, cur[0] ? cur : "\xE2\x80\xA6");

    char line[192];
    if (btotal > 0) {
        char a[32], b[32];
        pc_format_size(bdone, a, sizeof(a));
        pc_format_size(btotal, b, sizeof(b));
        snprintf(line, sizeof(line), "%d / %d files \xC2\xB7 %s / %s", fdone, ftotal, a, b);
    } else {
        snprintf(line, sizeof(line), "%d / %d items", op_i, op_n);
    }
    gfx_draw_text(c, FONT_SANS, 10, px + 20.0f, py + 78.0f, th->muted, 0.95f,
                  line, strlen(line), 0.01f);

    float bx = px + 20.0f, by = py + 102.0f, bw = pw - 40.0f, bh = 12.0f;
    gfx_fill_round_rect(c, bx, by, bw, bh, 6.0f, th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, bx + 0.5f, by + 0.5f, bw - 1.0f, bh - 1.0f, 5.5f, 1.0f,
                          th->button_border, 0.8f);
    if (frac > 0.0f) {
        float fw = bw * frac;
        if (fw < 4.0f) fw = 4.0f;
        if (fw > bw) fw = bw;
        gfx_fill_round_rect(c, bx, by, fw, bh, 6.0f, th->accent, 1.0f);
    }
    const char *hint = "Working\xE2\x80\xA6 the window will refresh when this finishes";
    gfx_draw_text(c, FONT_SANS, 9, px + 20.0f, py + 134.0f, th->muted, 0.85f,
                  hint, strlen(hint), 0.01f);
}

void fp_draw(App *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    fp_layout(s, ui);
    Canvas *c = &ui->canvas;
    pui_draw_card(c, ui->th, s->card.x, s->card.y, s->card.w, s->card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    for (int i = 0; i < FP_PANE_COUNT; i++) draw_pane(s, ui, i);
    draw_preview(s, ui);
    if (s->popup != FP_POPUP_NONE) draw_popup(s, ui);
    if (s->job) draw_job(s, ui);
}
