/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - slidepretty drawing: slide list/buttons, 16:9 slide canvas using
 * mdpretty's layout display list, current-slide Markdown editor, Inspector
 * and the presentation view. */
#include "app.h"
#include "stb_image_write.h"
#include "pc.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void panel_base(Canvas *c, const Theme *th, PuiRect r)
{
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 10.0f, th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 9.5f, 1.0f,
                          th->border, 0.9f);
}

static void clip_save(Canvas *c, int *x0, int *y0, int *x1, int *y1)
{
    *x0 = c->clip_x0; *y0 = c->clip_y0; *x1 = c->clip_x1; *y1 = c->clip_y1;
}

static void clip_restore(Canvas *c, int x0, int y0, int x1, int y1)
{
    canvas_set_clip(c, x0, y0, x1, y1);
}

static void header_text(Canvas *c, const Theme *th, PuiRect h, const char *title, const char *right,
                        uint32_t right_color, float right_alpha)
{
    gfx_draw_text(c, FONT_SANS_BOLD, 9, h.x + 2.0f, h.y + 16.0f, th->muted, 1.0f, title,
                  strlen(title), 0.14f);
    if (right && right[0])
        pui_draw_text_right(c, FONT_SANS, 9, h.x + h.w - 2.0f, h.y + 16.0f, right_color, right_alpha,
                            0.0f, right, strlen(right));
}

static void draw_scrollbar(Canvas *c, const Theme *th, PuiRect track, float content, float view,
                           float scroll)
{
    if (track.h <= 0.0f || content <= view || content <= 1.0f) return;
    gfx_fill_round_rect(c, track.x + 2.0f, track.y, 4.0f, track.h, 2.0f, th->border, 0.25f);
    float thh = track.h * view / content;
    if (thh < 28.0f) thh = 28.0f;
    if (thh > track.h) thh = track.h;
    float maxs = content - view;
    float frac = maxs > 0.0f ? scroll / maxs : 0.0f;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    float y = track.y + (track.h - thh) * frac;
    gfx_fill_round_rect(c, track.x, y, track.w, thh, 2.5f, th->accent, 0.72f);
}

static float section_label(Canvas *c, const Theme *th, float x, float y, const char *label)
{
    gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, th->muted, 1.0f, label, strlen(label), 0.14f);
    return y + 15.0f;
}

static int draw_wrapped(Canvas *c, FontFace face, int px, float x, float y, float maxw,
                        float lineh, int max_lines, uint32_t color, const char *s, float alpha)
{
    if (!s || !s[0]) return 0;
    int lines = 0;
    const char *p = s;
    while (*p && lines < max_lines) {
        const char *line_start = p;
        const char *last_space = NULL;
        const char *q = p;
        while (*q) {
            if (*q == '\n') break;
            int adv = 1;
            pc_utf8_decode(q, strlen(q), &adv);
            if (adv < 1) adv = 1;
            const char *next = q + adv;
            if (gfx_text_width(face, px, line_start, (size_t)(next - line_start), 0.0f) > maxw) break;
            if (*q == ' ' || *q == '\t') last_space = q;
            q = next;
        }
        const char *line_end = q;
        const char *resume = q;
        if (*q == '\n') { line_end = q; resume = q + 1; }
        else if (*q) {
            if (last_space && last_space > line_start) { line_end = last_space; resume = last_space + 1; }
            else { line_end = q; resume = q; }
        }
        if (line_end == line_start && *q && *q != '\n') {
            int adv = 1;
            pc_utf8_decode(q, strlen(q), &adv);
            if (adv < 1) adv = 1;
            line_end = q + adv;
            resume = line_end;
        }
        if (line_end > line_start) {
            gfx_draw_text(c, face, px, x, y, color, alpha, line_start,
                          (size_t)(line_end - line_start), 0.0f);
            y += lineh;
            lines++;
        }
        p = resume;
        while (*p == ' ' || *p == '\t') p++;
    }
    return lines;
}

static float draw_help_lines(Canvas *c, float x, float y, float maxw, float bottom,
                             const char *const *lines, size_t n, uint32_t color)
{
    for (size_t i = 0; i < n; i++) {
        if (y + 13.0f > bottom) break;
        int nlines = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, color, lines[i], 0.95f);
        y += (float)nlines * 13.0f + 2.0f;
    }
    return y;
}

static void draw_button(Canvas *c, PuiApp *ui, PuiRect r, const char *label, int enabled, int primary)
{
    const Theme *th = ui->th;
    int hover = enabled && ui->mouse_inside && !pui_modal_active(ui) &&
                (float)ui->mouse_x >= r.x && (float)ui->mouse_x < r.x + r.w &&
                (float)ui->mouse_y >= r.y && (float)ui->mouse_y < r.y + r.h;
    uint32_t fill, border, text;
    if (!enabled) {
        fill = th->button_bg; border = th->button_border; text = th->muted;
    } else if (primary) {
        fill = hover ? gfx_mix(th->accent, th->card, 0.16f) : th->accent;
        border = th->accent; text = th->card;
    } else {
        fill = hover ? th->button_hover : th->button_bg; border = th->button_border; text = th->ink;
    }
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 7.0f, fill, enabled ? 1.0f : 0.55f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 6.5f, 1.0f, border,
                          enabled ? 0.9f : 0.5f);
    float tw = gfx_text_width(FONT_SANS_BOLD, 9, label, strlen(label), 0.01f);
    float base = pui_centered_baseline(FONT_SANS_BOLD, 9, r.y + r.h * 0.5f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, r.x + (r.w - tw) * 0.5f, base, r.w - 6.0f, text,
                      enabled ? 1.0f : 0.6f, 0.01f, label, strlen(label));
}

/* ------------------------------------------------------------------ */
/* Slide list                                                          */
/* ------------------------------------------------------------------ */

static void draw_sidebar(SlideApp *a, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    SlideLayout *L = &a->L;
    panel_base(c, th, L->side_panel);
    char right[40];
    snprintf(right, sizeof(right), "%d total", a->deck.nslides);
    header_text(c, th, L->side_header, "SLIDES", right, th->muted, 0.95f);
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(L->side_body.x), (int)floorf(L->side_body.y),
                    (int)ceilf(L->side_body.x + L->side_body.w),
                    (int)ceilf(L->side_body.y + L->side_body.h));
    for (int j = 0; j < L->slide_vis_rows; j++) {
        int idx = a->slide_scroll + j;
        if (idx >= a->deck.nslides) break;
        float y = L->side_body.y + (float)j * 34.0f;
        int selected = idx == a->cur;
        if (selected)
            gfx_fill_round_rect(c, L->side_body.x + 1.0f, y + 2.0f, L->side_body.w - 2.0f, 30.0f, 6.0f,
                                th->accent_soft, 0.9f);
        else if (j & 1)
            gfx_fill_rect(c, L->side_body.x, y, L->side_body.w, 34.0f, th->card, 0.2f);
        float tile_x = L->side_body.x + 6.0f, tile_y = y + 6.0f;
        gfx_fill_round_rect(c, tile_x, tile_y, 22.0f, 22.0f, 6.0f,
                            gfx_mix(th->button_bg, th->accent, th->dark ? 0.28f : 0.14f), 1.0f);
        char num[16];
        snprintf(num, sizeof(num), "%d", idx + 1);
        float nw = gfx_text_width(FONT_SANS_BOLD, 9, num, strlen(num), 0.02f);
        float nb = pui_centered_baseline(FONT_SANS_BOLD, 9, y + 17.0f);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 9, tile_x + (22.0f - nw) * 0.5f, nb, 20.0f,
                          selected ? th->accent : th->ink_soft, 1.0f, 0.02f, num, strlen(num));
        char title[100];
        deck_slide_title(&a->deck, idx, title, sizeof(title));
        float tb = pui_centered_baseline(FONT_SANS, 10, y + 17.0f);
        pui_draw_text_fit(c, selected ? FONT_SANS_BOLD : FONT_SANS, 10, L->side_body.x + 34.0f, tb,
                          L->side_body.w - 38.0f, selected ? th->ink : th->ink_soft, 0.98f, 0.0f, title,
                          strlen(title));
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    draw_scrollbar(c, th, L->side_scroll_track, (float)a->deck.nslides, (float)L->slide_vis_rows,
                   (float)a->slide_scroll);
    draw_button(c, ui, L->side_btn_add, "Add", a->deck.nslides < SLIDE_MAX_SLIDES, 1);
    draw_button(c, ui, L->side_btn_del, "Delete", a->deck.nslides > 1, 0);
    draw_button(c, ui, L->side_btn_up, "Up", a->cur > 0, 0);
    draw_button(c, ui, L->side_btn_down, "Down", a->cur + 1 < a->deck.nslides, 0);
}

/* ------------------------------------------------------------------ */
/* Slide canvas                                                        */
/* ------------------------------------------------------------------ */

static void draw_op(Canvas *c, LayoutOp *op, float x0, float y0, float vy0, float vy1)
{
    if (op->kind == OP_RECT) {
        float y = y0 + op->y;
        if (y + op->h < vy0 - 2.0f || y > vy1 + 2.0f) return;
        float x = x0 + op->x;
        if (op->stroke)
            gfx_stroke_round_rect(c, x, y, op->w, op->h, op->r, op->thickness, op->color, op->alpha);
        else
            gfx_fill_round_rect(c, x, y, op->w, op->h, op->r, op->color, op->alpha);
    } else if (op->kind == OP_TEXT) {
        float y = y0 + op->y;
        if (y < vy0 - 8.0f || y - (float)op->px * 1.5f > vy1 + 8.0f) return;
        float x = x0 + op->x;
        if (op->text && op->len > 0) {
            float xend = gfx_draw_text(c, op->face, op->px, x, y, op->color, op->alpha, op->text,
                                       (size_t)op->len, op->r);
            if (xend < -8.0f) return;
            float tw = xend - x - (op->r != 0.0f ? op->r : 0.0f);
            if (op->underline)
                gfx_fill_round_rect(c, x, y + (float)op->px * 0.25f, tw, fmaxf(1.0f, 1.2f), 0.5f,
                                    op->color, 0.55f);
            if (op->strike)
                gfx_fill_round_rect(c, x, y - (float)op->px * 0.29f, tw, fmaxf(1.0f, 1.3f), 0.5f,
                                    op->color, 0.85f);
        }
    } else if (op->kind == OP_IMAGE) {
        float y = y0 + op->y;
        if (y + op->h < vy0 - 2.0f || y > vy1 + 2.0f) return;
        float x = x0 + op->x;
        gfx_draw_image_rounded(c, op->pixels, op->iw, op->ih, x, y, op->w, op->h, op->r, op->alpha);
    }
}

static void draw_slide_canvas(SlideApp *a, PuiApp *ui, PuiRect r, int presenting)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    if (r.w < 10.0f || r.h < 10.0f) return;
    gfx_fill_round_rect(c, r.x + 3.0f, r.y + 5.0f, r.w, r.h, 14.0f, th->shadow, 0.22f);
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 13.0f, th->card, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 12.5f, 1.0f,
                          th->card_border, 0.95f);
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(r.x), (int)floorf(r.y), (int)ceilf(r.x + r.w),
                    (int)ceilf(r.y + r.h));
    /* Basic slide decorations (accent pill + soft corner circles). */
    float pill = fmaxf(20.0f, r.h * 0.035f);
    gfx_fill_round_rect(c, r.x + 24.0f, r.y + 18.0f, pill * 2.0f, pill * 0.55f, pill * 0.28f,
                        th->accent, 0.9f);
    gfx_fill_circle(c, r.x + r.w - 54.0f, r.y + r.h - 46.0f, r.h * 0.22f, th->accent, 0.055f);
    gfx_fill_circle(c, r.x + r.w - 42.0f, r.y + r.h - 40.0f, r.h * 0.12f, th->accent, 0.06f);
    if (a->cur < 0 || a->cur >= a->deck.nslides) {
        /* no slide */
    } else if (a->deck.slides[a->cur].len == 0) {
        const char *msg = "Empty slide";
        const char *sub = presenting ? "" : "Write Markdown in the slide source below.";
        float mw = gfx_text_width(FONT_SANS_BOLD, 14, msg, strlen(msg), 0.0f);
        float by = r.y + r.h * 0.5f - 6.0f;
        gfx_draw_text(c, FONT_SANS_BOLD, 14, r.x + (r.w - mw) * 0.5f, by, th->muted, 0.95f, msg,
                      strlen(msg), 0.0f);
        if (sub[0]) {
            float sw = gfx_text_width(FONT_SANS, 10, sub, strlen(sub), 0.0f);
            gfx_draw_text(c, FONT_SANS, 10, r.x + (r.w - sw) * 0.5f, by + 22.0f, th->muted, 0.82f, sub,
                          strlen(sub), 0.0f);
        }
    } else if (a->layout_valid) {
        for (int i = 0; i < a->layout.nops; i++)
            draw_op(c, &a->layout.ops[i], r.x, r.y, r.y, r.y + r.h);
    } else {
        const char *msg = a->preview_error[0] ? a->preview_error : "Cannot render this slide.";
        float mw = gfx_text_width(FONT_SANS_BOLD, 11, msg, strlen(msg), 0.0f);
        gfx_draw_text(c, FONT_SANS_BOLD, 11, r.x + (r.w - mw) * 0.5f, r.y + r.h * 0.5f, th->muted,
                      0.95f, msg, strlen(msg), 0.0f);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
}

static void draw_canvas_panel(SlideApp *a, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    SlideLayout *L = &a->L;
    panel_base(c, th, L->canvas_panel);
    int overflow = a->layout_valid && a->layout.height > L->slide_rect.h + 0.5f &&
                   a->deck.slides[a->cur].len > 0;
    char right[80];
    if (overflow)
        snprintf(right, sizeof(right), "%d / %d \xC2\xB7 overflow", a->cur + 1, a->deck.nslides);
    else
        snprintf(right, sizeof(right), "%d / %d", a->cur + 1, a->deck.nslides);
    header_text(c, th, L->canvas_header, "SLIDE", right,
                overflow ? pui_color_warn(th) : th->muted, 0.95f);
    draw_slide_canvas(a, ui, L->slide_rect, 0);
}

/* ------------------------------------------------------------------ */
/* Slide source editor                                                 */
/* ------------------------------------------------------------------ */

static void draw_source(SlideApp *a, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    SlideLayout *L = &a->L;
    panel_base(c, th, L->source_panel);
    char right[60];
    snprintf(right, sizeof(right), "%d lines", doc_line_count(&a->ed));
    header_text(c, th, L->source_header, "SLIDE SOURCE", right, th->muted, 0.95f);
    PuiRect b = L->source_body;
    gfx_fill_round_rect(c, b.x, b.y, b.w, b.h, 8.0f, th->code_panel, 1.0f);
    gfx_stroke_round_rect(c, b.x + 0.5f, b.y + 0.5f, b.w - 1.0f, b.h - 1.0f, 7.5f, 1.0f,
                          th->code_border, 0.9f);
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(b.x), (int)floorf(b.y), (int)ceilf(b.x + b.w),
                    (int)ceilf(b.y + b.h));
    int nlines = doc_line_count(&a->ed);
    int vis = L->ed_vis_lines;
    float text_x = b.x + 38.0f;
    float hscroll = a->ed_hscroll;
    int cur_line = 1, cur_col = 1;
    doc_cursor_line_col(&a->ed, &cur_line, &cur_col);
    (void)cur_col;
    for (int j = 0; j < vis; j++) {
        int idx = a->ed_top_line + j;
        if (idx >= nlines) break;
        float cy = b.y + (float)j * L->line_h + L->line_h * 0.5f;
        float base = pui_centered_baseline(FONT_MONO, 9, cy);
        char num[32];
        snprintf(num, sizeof(num), "%d", idx + 1);
        uint32_t col = (idx == cur_line - 1) ? th->accent : th->code_muted;
        pui_draw_text_right(c, FONT_MONO, 9, b.x + 30.0f, base, col, 0.95f, 0.0f, num, strlen(num));
    }
    canvas_set_clip(c, (int)floorf(text_x - 1.0f), (int)floorf(b.y),
                    (int)ceilf(b.x + b.w), (int)ceilf(b.y + b.h));
    size_t sel_a = doc_sel_start(&a->ed), sel_b = doc_sel_end(&a->ed);
    for (int j = 0; j < vis; j++) {
        int idx = a->ed_top_line + j;
        if (idx >= nlines) break;
        size_t ls = 0, le = 0;
        doc_line_bounds(&a->ed, idx, &ls, &le);
        float y = b.y + (float)j * L->line_h;
        float cy = y + L->line_h * 0.5f;
        float base = pui_centered_baseline(FONT_MONO, 10, cy);
        if (sel_b > sel_a) {
            size_t s1 = sel_a > ls ? sel_a : ls;
            size_t s2 = sel_b < le ? sel_b : le;
            if (s2 > s1) {
                float x1 = text_x + gfx_text_width(FONT_MONO, 10, a->ed.text + ls, s1 - ls, 0.0f) -
                           hscroll;
                float x2 = text_x + gfx_text_width(FONT_MONO, 10, a->ed.text + ls, s2 - ls, 0.0f) -
                           hscroll;
                if (x2 > x1) gfx_fill_rect(c, x1, y + 2.0f, x2 - x1, L->line_h - 4.0f, th->selection,
                                           0.75f);
            } else if (ls == le && sel_a <= ls && sel_b > le) {
                gfx_fill_rect(c, text_x - hscroll, y + 2.0f, 4.0f, L->line_h - 4.0f, th->selection,
                              0.75f);
            }
        }
        if (le > ls)
            gfx_draw_text(c, FONT_MONO, 10, text_x - hscroll, base, th->code_text, 1.0f,
                          a->ed.text + ls, le - ls, 0.0f);
        else if (a->ed.len == 0) {
            const char *ph = "Write Markdown for this slide \xE2\x80\xA6";
            gfx_draw_text(c, FONT_MONO, 10, text_x, base, th->code_muted, 0.72f, ph, strlen(ph), 0.0f);
        }
        if (idx == cur_line - 1) {
            size_t cp = a->ed.cursor;
            if (cp < ls) cp = ls;
            if (cp > le) cp = le;
            float cx = text_x + gfx_text_width(FONT_MONO, 10, a->ed.text + ls, cp - ls, 0.0f) -
                       hscroll;
            if (cx >= text_x - 1.0f && cx <= b.x + b.w)
                gfx_fill_rect(c, cx, y + 2.0f, 1.5f, L->line_h - 4.0f, th->accent, 1.0f);
        }
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    draw_scrollbar(c, th, L->source_scroll_track, (float)nlines, (float)vis, (float)a->ed_top_line);
}

/* ------------------------------------------------------------------ */
/* Inspector                                                           */
/* ------------------------------------------------------------------ */

static void draw_inspector(SlideApp *a, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = a->L.insp_panel;
    panel_base(c, th, p);
    float x = p.x + 12.0f;
    float maxw = p.w - 24.0f;
    float y = p.y + 22.0f;
    float bottom = p.y + p.h - 10.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;

    y = section_label(c, th, x, y, "DECK");
    if (a->path[0]) pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 1.0f, a->path);
    else {
        const char *u = "Untitled";
        pui_draw_text_fit(c, FONT_SANS_BOLD, 10, x, y, maxw, th->ink, 1.0f, 0.0f, u, strlen(u));
    }
    y += 16.0f;
    {
        int dirty = slide_app_dirty(a);
        const char *st = dirty ? "Unsaved changes" : "Saved";
        pui_draw_text_fit(c, FONT_SANS_BOLD, 9, x, y, maxw,
                          dirty ? pui_color_warn(th) : pui_color_ok(th), 1.0f, 0.01f, st, strlen(st));
        y += 15.0f;
    }
    char line[200];
    snprintf(line, sizeof(line), "%d slides \xC2\xB7 current %d", a->deck.nslides, a->cur + 1);
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
    y += 20.0f;

    if (y + 22.0f < bottom) {
        y = section_label(c, th, x, y, "SLIDE");
        char title[100];
        deck_slide_title(&a->deck, a->cur, title, sizeof(title));
        pui_draw_text_fit(c, FONT_SANS_BOLD, 10, x, y, maxw, th->ink, 1.0f, 0.01f, title,
                          strlen(title));
        y += 16.0f;
        int words = a->md ? (int)md_word_count(a->md) : 0;
        size_t bytes = (a->cur >= 0 && a->cur < a->deck.nslides) ? a->deck.slides[a->cur].len : 0;
        snprintf(line, sizeof(line), "%d words \xC2\xB7 %zu bytes", words, bytes);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
        y += 14.0f;
        if (a->layout_valid) {
            int overflow = a->layout.height > a->L.slide_rect.h + 0.5f && bytes > 0;
            if (overflow) {
                snprintf(line, sizeof(line), "Overflows slide (%d > %d px)", (int)a->layout.height,
                         (int)a->L.slide_rect.h);
                pui_draw_text_fit(c, FONT_SANS_BOLD, 9, x, y, maxw, pui_color_warn(th), 1.0f, 0.0f,
                                  line, strlen(line));
            } else {
                const char *ok = bytes > 0 ? "Fits the 16:9 slide" : "Empty slide";
                pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw,
                                  bytes > 0 ? pui_color_ok(th) : th->muted, 0.95f, 0.0f, ok, strlen(ok));
            }
            y += 14.0f;
        }
        y += 6.0f;
    }

    if (y + 20.0f < bottom) {
        y = section_label(c, th, x, y, "VIEW");
        const char *mode = a->presenting ? "Presentation (F5/Esc exits)"
                                         : "Editing (F5 presents)";
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, mode, strlen(mode));
        y += 14.0f;
        snprintf(line, sizeof(line), "Theme: %s \xC2\xB7 F2/Ctrl+T toggles", ui->dark ? "dark" : "light");
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
        y += 20.0f;
    }

    if (y + 20.0f < bottom) {
        y = section_label(c, th, x, y, "SHORTCUTS");
        static const char *keys[] = {
            "F5 presentation; arrows/space/PageUp/PageDown navigate; Esc exits",
            "Ctrl+Enter add slide; Ctrl+Shift+D delete slide",
            "Ctrl+PageUp/PageDown previous/next slide; Ctrl+Up/Down move slide",
            "Ctrl+O open; Ctrl+S save; Ctrl+Shift+S save as; Ctrl+E export HTML",
            "Ctrl+N new; Ctrl+Q quit; Ctrl+Z undo; Ctrl+Y / Ctrl+Shift+Z redo",
            "Editor: drag selects; Ctrl+C/X/V; Ctrl+A; Tab = 2 spaces"
        };
        y = draw_help_lines(c, x, y, maxw, bottom, keys, sizeof(keys) / sizeof(keys[0]), th->muted);
        y += 8.0f;
    }
    if (y + 20.0f < bottom) {
        y = section_label(c, th, x, y, "DECK FORMAT");
        static const char *fmt[] = {
            "Slides are Markdown separated by a line ---",
            "Each slide: headings, lists, images, tables, quotes, code, rules",
            "Preview/export use mdpretty's parser and layout",
            "HTML export is a standalone 16:9 deck with arrow keys and fullscreen",
            "No .pptx import/export or transition editor in v1"
        };
        draw_help_lines(c, x, y, maxw, bottom, fmt, sizeof(fmt) / sizeof(fmt[0]), th->muted);
    }
}

void slide_app_draw(SlideApp *a, PuiApp *ui)
{
    if (!a || !ui || !ui->canvas.px) return;
    slide_app_layout(a, ui);
    slide_app_preview_rebuild(a, ui, a->L.slide_rect.w);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    if (a->presenting) {
        pui_draw_card(c, th, a->L.card.x, a->L.card.y, a->L.card.w, a->L.card.h, 16.0f, 1);
        draw_slide_canvas(a, ui, a->L.present_rect, 1);
        return;
    }
    pui_draw_card(c, th, a->L.card.x, a->L.card.y, a->L.card.w, a->L.card.h, 16.0f, 1);
    draw_sidebar(a, ui);
    draw_canvas_panel(a, ui);
    draw_source(a, ui);
    draw_inspector(a, ui);
}

/* ------------------------------------------------------------------ */
/* Headless PNG slide export                                           */
/* ------------------------------------------------------------------ */

int slide_export_deck_pngs(const Deck *deck, const char *base_dir, int dark,
                           const char *outdir, int width, int height, int *out_count,
                           char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (out_count) *out_count = 0;
    if (!deck || !outdir || !outdir[0]) {
        if (err && errcap) snprintf(err, errcap, "output directory is required");
        return -1;
    }
    if (width < 320 || height < 180 || width > 7680 || height > 4320) {
        if (err && errcap) snprintf(err, errcap, "image size %dx%d is outside 320x180..7680x4320", width, height);
        return -1;
    }
    if (pc_mkdir_p(outdir) != 0) {
        if (err && errcap) snprintf(err, errcap, "cannot create output directory %s", outdir);
        return -1;
    }
    const Theme *th = dark ? &THEME_DARK : &THEME_LIGHT;
    int n = deck->nslides > 0 ? deck->nslides : 1;
    int digits = n >= 100 ? 3 : 2;
    for (int i = 0; i < n; i++) {
        const Slide *s = (i < deck->nslides) ? &deck->slides[i] : NULL;
        MdDoc *md = NULL;
        Layout lay;
        memset(&lay, 0, sizeof(lay));
        int valid = 0;
        int empty = !s || s->len == 0;
        if (!empty) {
            md = md_parse(s->src ? s->src : "", s->len);
            if (!md) {
                if (err && errcap) snprintf(err, errcap, "cannot parse slide %d", i + 1);
                return -1;
            }
            if (layout_build(&lay, md, th, (base_dir && base_dir[0]) ? base_dir : ".", (float)width, 1.0f) == 0) {
                valid = 1;
            } else {
                if (err && errcap) snprintf(err, errcap, "cannot lay out slide %d", i + 1);
                layout_free(&lay);
                md_free(md);
                return -1;
            }
        }
        Canvas cv;
        if (canvas_init(&cv, width, height) != 0) {
            if (err && errcap) snprintf(err, errcap, "out of memory allocating %dx%d canvas", width, height);
            if (valid) layout_free(&lay);
            if (md) md_free(md);
            return -1;
        }
        canvas_clear(&cv, th->card);
        float h = (float)height, w = (float)width;
        gfx_fill_circle(&cv, w - h * 0.075f, h - h * 0.064f, h * 0.22f, th->accent, 0.055f);
        gfx_fill_circle(&cv, w - h * 0.058f, h - h * 0.056f, h * 0.12f, th->accent, 0.06f);
        if (empty) {
            const char *msg = "Empty slide";
            float mw = gfx_text_width(FONT_SANS_BOLD, 22, msg, strlen(msg), 0.0f);
            gfx_draw_text(&cv, FONT_SANS_BOLD, 22, (w - mw) * 0.5f, h * 0.5f, th->muted, 0.95f, msg, strlen(msg), 0.0f);
        } else if (valid) {
            for (int k = 0; k < lay.nops; k++) draw_op(&cv, &lay.ops[k], 0.0f, 0.0f, 0.0f, h);
        }
        char name[64], path[SLIDE_PATH_MAX];
        snprintf(name, sizeof(name), "slide-%0*d.png", digits, i + 1);
        if (pc_path_join(path, sizeof(path), outdir, name) != 0) {
            if (err && errcap) snprintf(err, errcap, "output path too long");
            canvas_free(&cv); if (valid) layout_free(&lay); if (md) md_free(md);
            return -1;
        }
        if (!stbi_write_png(path, width, height, 4, cv.px, width * 4)) {
            if (err && errcap) snprintf(err, errcap, "cannot write PNG %s", path);
            canvas_free(&cv); if (valid) layout_free(&lay); if (md) md_free(md);
            return -1;
        }
        if (out_count) (*out_count)++;
        canvas_free(&cv);
        if (valid) layout_free(&lay);
        if (md) md_free(md);
    }
    return 0;
}