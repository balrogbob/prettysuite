/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - bcpretty drawing: toolbar, expression row, result card, history,
 * variables/units Inspector and empty/error states. */
#include "app.h"
#include "pc.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int in_rect(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)x < r.x + r.w &&
           (float)y >= r.y && (float)y < r.y + r.h;
}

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

static void draw_button(Canvas *c, PuiApp *ui, PuiRect r, const char *label, int active, int font_px)
{
    const Theme *th = ui->th;
    int hover = ui->mouse_inside && !pui_modal_active(ui) && in_rect(ui->mouse_x, ui->mouse_y, r);
    uint32_t fill, border, text;
    if (active) {
        fill = gfx_mix(th->button_bg, th->accent, th->dark ? 0.24f : 0.15f);
        border = th->accent;
        text = th->accent;
    } else {
        fill = hover ? th->button_hover : th->button_bg;
        border = th->button_border;
        text = th->ink;
    }
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 7.5f, fill, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 7.0f,
                          active ? 1.3f : 1.0f, border, active ? 0.9f : (hover ? 0.9f : 0.8f));
    float base = pui_centered_baseline(FONT_SANS_BOLD, font_px, r.y + r.h * 0.5f);
    float w = gfx_text_width(FONT_SANS_BOLD, font_px, label, strlen(label), 0.02f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, font_px, r.x + (r.w - w) * 0.5f, base, r.w - 6.0f,
                      text, 1.0f, 0.02f, label, strlen(label));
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
    if (*p && lines >= max_lines) {
        float endw = gfx_text_width(face, px, "\xE2\x80\xA6", 3, 0.0f);
        gfx_draw_text(c, face, px, x + maxw - endw, y - lineh, color, 0.85f, "\xE2\x80\xA6", 3, 0.0f);
    }
    return lines;
}

static float draw_help_lines(Canvas *c, const Theme *th, float x, float y, float maxw, float bottom,
                             const char *const *lines, size_t n, uint32_t color, int max_each)
{
    (void)th;
    for (size_t i = 0; i < n; i++) {
        if (y + 13.0f > bottom) break;
        int nlines = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, max_each, color, lines[i], 0.95f);
        y += (float)nlines * 13.0f + 2.0f;
    }
    return y;
}

static void draw_toolbar(BcApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    BcLayout *L = &s->L;
    int calc = s->view == BCP_VIEW_CALC;
    draw_button(c, ui, L->r_calc, "Calculator", calc, 10);
    draw_button(c, ui, L->r_units, "Units", !calc, 10);
    const char *hint = calc
        ? "Enter evaluates \xC2\xB7 x = expr sets a variable \xC2\xB7 Ctrl+C copy"
        : "Enter converts \xC2\xB7 e.g. 10 km to mi \xC2\xB7 1/2 views";
    float left = L->r_units.x + L->r_units.w + 12.0f;
    float right = L->card.x + L->card.w - 12.0f;
    if (right - left >= 100.0f) {
        float base = pui_centered_baseline(FONT_SANS, 10, L->r_calc.y + 14.0f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static void draw_input(BcApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    BcLayout *L = &s->L;
    PuiRect q = L->input_rect;
    gfx_fill_round_rect(c, q.x, q.y, q.w, q.h, 9.0f, th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, q.x + 0.5f, q.y + 0.5f, q.w - 1.0f, q.h - 1.0f, 8.5f,
                          s->input_focus ? 1.5f : 1.0f,
                          s->input_focus ? th->accent : th->button_border,
                          s->input_focus ? 0.95f : 0.9f);
    float base = pui_centered_baseline(FONT_MONO, 11, q.y + q.h * 0.5f);
    float inner_x = q.x + 12.0f;
    float inner_w = q.w - 24.0f;
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(q.x + 3.0f), (int)floorf(q.y + 2.0f),
                    (int)ceilf(q.x + q.w - 3.0f), (int)ceilf(q.y + q.h - 2.0f));
    size_t qlen = strlen(s->input);
    size_t cur = s->cursor > qlen ? qlen : s->cursor;
    if (qlen == 0) {
        const char *ph = s->view == BCP_VIEW_CALC
            ? "Expression \xE2\x80\xA6  e.g. 2^10 + sqrt(9), x = 3 * 7, ans / 2  (Enter)"
            : "Conversion \xE2\x80\xA6  e.g. 10 km to mi, 32 F to C, 5 ft + 3 in  (Enter)";
        gfx_draw_text(c, FONT_SANS, 10, inner_x, base, th->muted, 0.85f, ph, strlen(ph), 0.0f);
    } else {
        float pref = gfx_text_width(FONT_MONO, 11, s->input, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 8.0f) off = pref - (inner_w - 8.0f);
        gfx_draw_text(c, FONT_MONO, 11, inner_x - off, base, th->ink, 1.0f, s->input, qlen, 0.0f);
    }
    if (s->input_focus) {
        float pref = gfx_text_width(FONT_MONO, 11, s->input, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 8.0f) off = pref - (inner_w - 8.0f);
        float cx = inner_x + pref - off;
        if (cx < inner_x) cx = inner_x;
        if (cx > q.x + q.w - 8.0f) cx = q.x + q.w - 8.0f;
        gfx_fill_rect(c, cx, q.y + 8.0f, 1.5f, q.h - 16.0f, th->accent, 1.0f);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    draw_button(c, ui, L->r_clear_input, "Clear", 0, 10);
    draw_button(c, ui, L->r_eval, "Evaluate", 1, 10);
}

static void draw_result_card(BcApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    BcLayout *L = &s->L;
    int calc = s->view == BCP_VIEW_CALC;
    PuiRect r = L->result_rect;
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 9.0f, th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 8.5f, 1.0f,
                          th->border, 0.9f);
    float x = r.x + 14.0f;
    float maxw = r.w - 28.0f;
    float y = r.y + 20.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, th->muted, 1.0f, "RESULT", 6, 0.14f);
    y += 15.0f;
    if (s->has_err) {
        pui_draw_text_fit(c, FONT_SANS_BOLD, 11, x, y, maxw, pui_color_error(th), 1.0f, 0.01f,
                          calc ? "Expression error" : "Conversion error", 16);
        y += 20.0f;
        draw_wrapped(c, FONT_MONO, 10, x, y, maxw, 15.0f, 3, pui_color_error(th),
                     s->err[0] ? s->err : "invalid expression", 1.0f);
        return;
    }
    int count = hist_count(s);
    int sel = *hist_sel_ptr(s);
    if (count <= 0 || sel < 0 || sel >= count) {
        const char *empty_title = calc ? "No result yet" : "No conversion yet";
        pui_draw_text_fit(c, FONT_SANS_BOLD, 12, x, y, maxw, th->ink, 1.0f, 0.0f,
                          empty_title, strlen(empty_title));
        y += 21.0f;
        const char *ex = calc
            ? "Type an expression above and press Enter, or click Evaluate. Examples: 2^10 + sqrt(9), "
              "x = 3 * 7, ans / 2."
            : "Type a conversion above and press Enter, or click Evaluate. Examples: 10 km to mi, "
              "32 F to C, 5 ft + 3 in.";
        draw_wrapped(c, FONT_SANS, 10, x, y, maxw, 15.0f, 2, th->muted, ex, 0.95f);
        return;
    }
    char buf[160], l1[240], l2[160];
    if (calc) {
        const CalcHist *h = &s->chist[sel];
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.95f, 0.0f, h->expr ? h->expr : "",
                          strlen(h->expr ? h->expr : ""));
        y += 10.0f;
        calc_format_number(h->value, buf, sizeof(buf));
        y += 18.0f;
        pui_draw_text_fit(c, FONT_MONO_BOLD, 15, x, y, maxw, th->accent, 1.0f, 0.0f, buf, strlen(buf));
        y += 23.0f;
        if (h->assigned[0])
            snprintf(l1, sizeof(l1), "Assigned %s = %s \xC2\xB7 ans updated", h->assigned, buf);
        else
            snprintf(l1, sizeof(l1), "ans = %s", buf);
        snprintf(l2, sizeof(l2), "Variables: %d of %d \xC2\xB7 History: %d of %d", s->nvars, CALC_MAX_VARS,
                 s->nchist, BCP_HIST_MAX);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, l1, strlen(l1));
        y += 15.0f;
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, l2, strlen(l2));
    } else {
        const UnitHist *h = &s->uhist[sel];
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.95f, 0.0f, h->expr ? h->expr : "",
                          strlen(h->expr ? h->expr : ""));
        y += 10.0f;
        y += 18.0f;
        pui_draw_text_fit(c, FONT_MONO_BOLD, 15, x, y, maxw, th->accent, 1.0f, 0.0f, h->out, strlen(h->out));
        y += 23.0f;
        if (h->has_unit) {
            char bnum[80];
            calc_format_number(h->base, bnum, sizeof(bnum));
            snprintf(l1, sizeof(l1), "Dimension: %s \xC2\xB7 base: %s %s", units_dim_name(h->dim), bnum,
                     units_dim_base(h->dim));
        } else {
            snprintf(l1, sizeof(l1), "Plain number (no unit)");
        }
        snprintf(l2, sizeof(l2), "History: %d of %d", s->nuhist, BCP_HIST_MAX);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, l1, strlen(l1));
        y += 15.0f;
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, l2, strlen(l2));
    }
}

static void draw_history(BcApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    BcLayout *L = &s->L;
    int calc = s->view == BCP_VIEW_CALC;
    int count = hist_count(s);
    int sel = *hist_sel_ptr(s);
    PuiRect hh = L->hist_header;
    gfx_draw_text(c, FONT_SANS_BOLD, 9, hh.x, hh.y + 14.0f, th->muted, 1.0f, "HISTORY", 7, 0.14f);
    char cnt[48];
    snprintf(cnt, sizeof(cnt), "%d of %d", count, BCP_HIST_MAX);
    pui_draw_text_right(c, FONT_SANS, 9, hh.x + hh.w, hh.y + 14.0f, th->muted, 0.9f, 0.0f, cnt,
                        strlen(cnt));
    gfx_fill_rect(c, L->main_panel.x + 12.0f, hh.y + 18.0f, L->main_panel.w - 24.0f, 1.0f,
                  th->border, 0.5f);
    PuiRect body = L->hist_body;
    if (count == 0) {
        const char *empty = calc ? "Evaluated expressions appear here."
                                 : "Converted quantities appear here.";
        pui_draw_text_fit(c, FONT_SANS, 10, body.x + 4.0f, body.y + 20.0f, body.w, th->muted, 0.95f,
                          0.0f, empty, strlen(empty));
        return;
    }
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(body.x), (int)floorf(body.y), (int)ceilf(body.x + body.w),
                    (int)ceilf(body.y + body.h));
    int scroll = *hist_scroll_ptr(s);
    for (int j = 0; j < L->hist_vis_rows; j++) {
        int idx = scroll + j;
        if (idx >= count) break;
        float yrow = body.y + (float)j * L->hist_row_h;
        int selected = idx == sel;
        int hover = ui->mouse_inside && !pui_modal_active(ui) &&
                    in_rect(ui->mouse_x, ui->mouse_y, body) &&
                    (int)(((float)ui->mouse_y - body.y) / L->hist_row_h) == j;
        if (selected)
            gfx_fill_rect(c, body.x, yrow, body.w, L->hist_row_h, th->accent_soft, 0.9f);
        else if (hover)
            gfx_fill_rect(c, body.x, yrow, body.w, L->hist_row_h, th->button_hover, 0.4f);
        else if (j & 1)
            gfx_fill_rect(c, body.x, yrow, body.w, L->hist_row_h, th->card, 0.25f);
        float base = pui_centered_baseline(FONT_MONO, 9, yrow + L->hist_row_h * 0.5f);
        float ew = body.w * 0.56f;
        const char *expr = "";
        char sum[140] = "";
        if (calc) {
            const CalcHist *h = &s->chist[idx];
            expr = h->expr ? h->expr : "";
            calc_format_number(h->value, sum, sizeof(sum));
        } else {
            const UnitHist *h = &s->uhist[idx];
            expr = h->expr ? h->expr : "";
            snprintf(sum, sizeof(sum), "%s", h->out);
        }
        pui_draw_text_fit(c, FONT_MONO, 9, body.x + 6.0f, base, ew - 10.0f,
                          selected ? th->ink : th->ink_soft, 1.0f, 0.0f, expr, strlen(expr));
        pui_draw_text_fit(c, FONT_MONO, 9, body.x + ew + 6.0f, base, body.w - ew - 14.0f,
                          selected ? th->accent : th->muted, 0.98f, 0.0f, sum, strlen(sum));
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    if (L->scroll_thumb.h > 0.0f) {
        gfx_fill_round_rect(c, L->vscroll_track.x + 2.0f, L->vscroll_track.y, 4.0f,
                            L->vscroll_track.h, 2.0f, th->border, 0.25f);
        gfx_fill_round_rect(c, L->scroll_thumb.x, L->scroll_thumb.y, L->scroll_thumb.w,
                            L->scroll_thumb.h, 2.5f, th->accent, 0.7f);
    }
}

static void draw_inspector(BcApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.insp_panel;
    panel_base(c, th, p);
    float x = p.x + 14.0f;
    float maxw = p.w - 28.0f;
    float y = p.y + 22.0f;
    float bottom = p.y + p.h - 10.0f;
    int calc = s->view == BCP_VIEW_CALC;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;

    char line[260];
    if (s->has_err) {
        y = section_label(c, th, x, y, "ERROR");
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, pui_color_error(th),
                             s->err[0] ? s->err : "invalid expression", 1.0f);
        y += (float)n * 13.0f + 6.0f;
        y = section_label(c, th, x, y, "INPUT");
        n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->ink_soft,
                         s->input[0] ? s->input : "(empty)", 1.0f);
        y += (float)n * 13.0f + 8.0f;
    } else {
        int count = hist_count(s);
        int sel = *hist_sel_ptr(s);
        if (count > 0 && sel >= 0 && sel < count) {
            y = section_label(c, th, x, y, "EXPRESSION");
            const char *expr = calc ? s->chist[sel].expr : s->uhist[sel].expr;
            int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 3, th->ink_soft,
                                 expr ? expr : "", 1.0f);
            y += (float)n * 13.0f + 6.0f;
            y = section_label(c, th, x, y, "RESULT");
            char prim[160];
            if (calc) calc_format_number(s->chist[sel].value, prim, sizeof(prim));
            else snprintf(prim, sizeof(prim), "%s", s->uhist[sel].out);
            n = draw_wrapped(c, FONT_MONO_BOLD, 11, x, y, maxw, 15.0f, 2, th->accent, prim, 1.0f);
            y += (float)n * 15.0f + 5.0f;
            y = section_label(c, th, x, y, "DETAILS");
            if (calc) {
                if (s->chist[sel].assigned[0])
                    snprintf(line, sizeof(line), "Assignment to '%s' (variables update).", s->chist[sel].assigned);
                else
                    snprintf(line, sizeof(line), "Stored in ans (previous result).");
                n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->ink_soft, line, 0.96f);
                y += (float)n * 13.0f + 3.0f;
                snprintf(line, sizeof(line), "Variables: %d of %d\xC2\xB7 History: %d of %d", s->nvars,
                         CALC_MAX_VARS, s->nchist, BCP_HIST_MAX);
                n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, line, 0.95f);
                y += (float)n * 13.0f + 6.0f;
            } else {
                if (s->uhist[sel].has_unit) {
                    char bnum[80];
                    calc_format_number(s->uhist[sel].base, bnum, sizeof(bnum));
                    snprintf(line, sizeof(line), "Dimension: %s", units_dim_name(s->uhist[sel].dim));
                    n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->ink_soft, line, 0.96f);
                    y += (float)n * 13.0f + 3.0f;
                    snprintf(line, sizeof(line), "Canonical base: %s %s", bnum,
                             units_dim_base(s->uhist[sel].dim));
                    n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->muted, line, 0.95f);
                    y += (float)n * 13.0f + 3.0f;
                    snprintf(line, sizeof(line), "Display unit: %s \xC2\xB7 History: %d of %d",
                             s->uhist[sel].unit, s->nuhist, BCP_HIST_MAX);
                    n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, line, 0.95f);
                    y += (float)n * 13.0f + 6.0f;
                } else {
                    snprintf(line, sizeof(line), "Plain number (no unit)\xC2\xB7 History: %d of %d", s->nuhist,
                             BCP_HIST_MAX);
                    n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->ink_soft, line, 0.96f);
                    y += (float)n * 13.0f + 6.0f;
                }
            }
        } else {
            y = section_label(c, th, x, y, calc ? "CALCULATOR" : "UNITS");
            const char *intro = calc
                ? "Enter an expression above and press Enter. Results appear in the card and history; "
                  "select a history row to inspect it here."
                : "Enter a conversion or quantity calculation above and press Enter. Results appear in "
                  "the card and history; select a row to inspect it here.";
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, th->muted, intro, 0.95f);
            y += (float)n * 13.0f + 8.0f;
        }
    }

    if (calc && y + 40.0f < bottom) {
        y = section_label(c, th, x, y, "VARIABLES");
        if (s->nvars == 0) {
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted,
                                 "No variables yet. Use name = expression (e.g. x = 3 * 7).", 0.95f);
            y += (float)n * 13.0f + 5.0f;
        } else {
            int shown = 0;
            for (int i = 0; i < s->nvars; i++) {
                if (y + 13.0f > bottom || shown >= 10) break;
                char num[80];
                calc_format_number(s->vars[i].value, num, sizeof(num));
                snprintf(line, sizeof(line), "%s = %s", s->vars[i].name, num);
                pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 1.0f, 0.0f, line, strlen(line));
                y += 14.0f;
                shown++;
            }
            if (shown < s->nvars && y + 13.0f <= bottom) {
                snprintf(line, sizeof(line), "\xE2\x80\xA6 and %d more", s->nvars - shown);
                pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
                y += 14.0f;
            }
            y += 4.0f;
        }
    }

    if (y + 28.0f < bottom) {
        static const char *const calc_ref[] = {
            "Operators: + - * / % ^, unary + -, parentheses. ^ binds tighter than unary minus and is right-associative.",
            "Constants: pi, e, tau, phi, ans (previous result).",
            "One argument: sqrt cbrt abs fabs ln log log2 exp sin cos tan asin acos atan sinh cosh tanh asinh acosh atanh floor ceil round trunc sign deg rad",
            "Two arguments: atan2(y,x) pow(x,y) min(a,b) max(a,b) hypot(a,b)",
            "Trigonometric functions use radians; deg(x) converts radians to degrees and rad(x) degrees to radians.",
            "Assignment: name = expression; names start with a letter or _, use letters/digits/_ (max 31), case-sensitive; reserved names cannot be assigned.",
            "Division/modulo by zero, function domain errors, unknown names and non-finite results are errors."
        };
        static const char *const unit_ref[] = {
            "Length: m km cm mm in ft yd mi nmi",
            "Mass: mg g kg t oz lb st",
            "Time: ms s min h d week month yr (mo=30.4375 d, yr=365.25 d)",
            "Temperature: C F K R (conversion only, e.g. 32 F to C)",
            "Information: bit B KB MB GB TB KiB MiB GiB TiB",
            "Area: m2 km2 cm2 ha acre sqft sqmi sqyd",
            "Volume: m3 L mL gal qt pt cup floz",
            "Speed: m/s km/h mi/h ft/s kn (aliases mps kph mph)",
            "Angle: rad deg grad turn \xC2\xB7 Pressure: Pa kPa MPa bar atm psi mmHg torr",
            "Energy: J kJ MJ cal kcal Wh kWh BTU \xC2\xB7 Power: W kW MW GW hp",
            "Force: N kN lbf kgf \xC2\xB7 Frequency: Hz kHz MHz GHz",
            "Add/subtract same dimensions (keeps the left unit); multiply/divide a quantity by a plain number; 'to' converts. No compound units or temperature arithmetic."
        };
        y = section_label(c, th, x, y, calc ? "FUNCTIONS & CONSTANTS" : "UNITS");
        if (calc) y = draw_help_lines(c, th, x, y, maxw, bottom, calc_ref,
                                      sizeof(calc_ref) / sizeof(calc_ref[0]), th->muted, 3);
        else y = draw_help_lines(c, th, x, y, maxw, bottom, unit_ref,
                                 sizeof(unit_ref) / sizeof(unit_ref[0]), th->muted, 3);
        y += 5.0f;
    }
    if (y + 30.0f < bottom) {
        static const char *const calc_hints[] = {
            "Enter/Evaluate runs the expression; Clear empties only the field.",
            "Up/Down in the field load older/newer expressions; Up/Down outside the field select history rows.",
            "Enter on a history row loads its expression into the field; wheel scrolls history.",
            "Ctrl+L resets variables and history; Ctrl+C copies the selected numeric result."
        };
        static const char *const unit_hints[] = {
            "Enter/Evaluate converts; Clear empties only the field.",
            "Up/Down in the field load older/newer expressions; Up/Down outside the field select history rows.",
            "Enter on a history row loads its expression into the field; wheel scrolls history.",
            "Ctrl+L clears Units history; Ctrl+C copies the selected converted result line."
        };
        y = section_label(c, th, x, y, "HINTS");
        if (calc) draw_help_lines(c, th, x, y, maxw, bottom, calc_hints,
                                  sizeof(calc_hints) / sizeof(calc_hints[0]), th->muted, 2);
        else draw_help_lines(c, th, x, y, maxw, bottom, unit_hints,
                             sizeof(unit_hints) / sizeof(unit_hints[0]), th->muted, 2);
    }
}

void bc_draw(BcApp *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    bc_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_input(s, ui);
    panel_base(c, th, s->L.main_panel);
    draw_result_card(s, ui);
    draw_history(s, ui);
    draw_inspector(s, ui);
}
