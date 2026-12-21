/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - tablepretty table-mode drawing: toolbar, filter bar, virtualized grid, inspector. */
#include "app.h"
#include "pc.h"

#include <ctype.h>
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

static void draw_button(Canvas *c, PuiApp *ui, PuiRect r, const char *label,
                        int enabled, int active, int danger, int font_px)
{
    const Theme *th = ui->th;
    int hover = enabled && ui->mouse_inside && !pui_modal_active(ui) &&
                in_rect(ui->mouse_x, ui->mouse_y, r);
    uint32_t errc = pui_color_error(th);
    uint32_t fill, border, text;
    float alpha;
    if (danger) {
        fill = hover ? gfx_mix(th->button_bg, errc, 0.14f) : th->button_bg;
        border = enabled ? gfx_mix(th->button_border, errc, 0.65f) : th->button_border;
        text = enabled ? errc : th->muted;
        alpha = enabled ? 1.0f : 0.45f;
    } else if (active) {
        fill = th->accent_soft;
        border = th->accent;
        text = th->accent;
        alpha = 1.0f;
    } else {
        fill = hover ? th->button_hover : th->button_bg;
        border = th->button_border;
        text = enabled ? th->ink : th->muted;
        alpha = enabled ? 1.0f : 0.45f;
    }
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 7.5f, fill, enabled ? 1.0f : 0.55f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 7.0f, 1.0f,
                          border, active ? 0.85f : (enabled ? 0.95f : 0.45f));
    float base = pui_centered_baseline(FONT_SANS_BOLD, font_px, r.y + r.h * 0.5f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, font_px, r.x + 6.0f, base, r.w - 12.0f,
                      text, alpha, 0.02f, label, strlen(label));
}

static void center_msg(Canvas *c, const Theme *th, PuiRect r, const char *title,
                       const char *l1, const char *l2)
{
    int nl = (l1 ? 1 : 0) + (l2 ? 1 : 0);
    float total = 28.0f + (float)nl * 22.0f;
    float cy = r.y + (r.h - total) * 0.5f + 12.0f;
    if (cy - 12.0f < r.y + 8.0f) cy = r.y + 20.0f;
    float tw = gfx_text_width(FONT_SANS_BOLD, 14, title, strlen(title), 0.0f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 14, r.x + (r.w - tw) * 0.5f, cy,
                      r.w - 16.0f, th->ink, 1.0f, 0.0f, title, strlen(title));
    cy += 28.0f;
    if (l1) {
        float w1 = gfx_text_width(FONT_SANS, 11, l1, strlen(l1), 0.0f);
        pui_draw_text_fit(c, FONT_SANS, 11, r.x + (r.w - w1) * 0.5f, cy,
                          r.w - 16.0f, th->muted, 0.96f, 0.0f, l1, strlen(l1));
        cy += 22.0f;
    }
    if (l2) {
        float w2 = gfx_text_width(FONT_SANS, 11, l2, strlen(l2), 0.0f);
        pui_draw_text_fit(c, FONT_SANS, 11, r.x + (r.w - w2) * 0.5f, cy,
                          r.w - 16.0f, th->muted, 0.96f, 0.0f, l2, strlen(l2));
    }
}

/* ------------------------------------------------------------------ */
/* Toolbar / filter bar                                                */
/* ------------------------------------------------------------------ */

static void draw_toolbar(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    int has_cols = s->table.ncols > 0;
    int ndata = tp_data_rows(&s->table);
    int sort_asc_active = has_cols && s->sort_col == s->sel_col && s->sort_dir == 1;
    int sort_desc_active = has_cols && s->sort_col == s->sel_col && s->sort_dir == -1;
    draw_button(c, ui, s->L.r_sort_asc, "Sort \xE2\x86\x91", has_cols && ndata > 0,
                sort_asc_active, 0, 11);
    draw_button(c, ui, s->L.r_sort_desc, "Sort \xE2\x86\x93", has_cols && ndata > 0,
                sort_desc_active, 0, 11);
    draw_button(c, ui, s->L.r_unique, "Unique", has_cols && ndata > 0, 0, 0, 11);
    draw_button(c, ui, s->L.r_keep, "Keep col", has_cols && s->table.ncols > 1, 0, 0, 11);
    draw_button(c, ui, s->L.r_delete, "Delete col", has_cols && s->table.ncols > 1, 0, 1, 11);
    draw_button(c, ui, s->L.r_join, "Join\xE2\x80\xA6", has_cols, 0, 0, 11);
    draw_button(c, ui, s->L.r_copy, "Copy", has_cols && s->nview > 0, 0, 0, 11);
    draw_button(c, ui, s->L.r_paste, "Paste col", has_cols, 0, 0, 11);
    const char *hint = "Header selects col \xC2\xB7 double-click sorts";
    float left = s->L.r_paste.x + s->L.r_paste.w + 12.0f;
    float right = s->L.card.x + s->L.card.w - 12.0f;
    if (right - left >= 80.0f) {
        float base = pui_centered_baseline(FONT_SANS, 10, s->L.r_paste.y + s->L.r_paste.h * 0.5f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static void draw_query_bar(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect f = s->L.query_field;
    int focused = s->focus == TP_FOCUS_QUERY;
    gfx_fill_round_rect(c, f.x, f.y, f.w, f.h, 8.0f, th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, f.x + 0.5f, f.y + 0.5f, f.w - 1.0f, f.h - 1.0f, 7.5f,
                          focused ? 1.4f : 1.0f,
                          focused ? th->accent : th->border, focused ? 0.95f : 0.85f);
    float base = pui_centered_baseline(FONT_SANS, 11, f.y + f.h * 0.5f);
    float maxw = f.w - 24.0f;
    if (s->query[0]) {
        pui_draw_text_tail(c, FONT_SANS, 11, f.x + 12.0f, base, maxw,
                           focused ? th->ink : th->ink_soft, 1.0f, s->query);
    } else {
        pui_draw_text_fit(c, FONT_SANS, 11, f.x + 12.0f, base, maxw, th->muted, 0.9f, 0.0f,
                          "Filter rows\xE2\x80\xA6 (Ctrl+F or /)", strlen("Filter rows\xE2\x80\xA6 (Ctrl+F or /)"));
    }
    if (focused) {
        size_t pos = s->qcursor > strlen(s->query) ? strlen(s->query) : s->qcursor;
        float cw = gfx_text_width(FONT_SANS, 11, s->query, pos, 0.0f);
        float cx = f.x + 12.0f + cw;
        if (cx > f.x + f.w - 14.0f) cx = f.x + f.w - 14.0f;
        gfx_fill_rect(c, cx, f.y + 7.0f, 1.6f, f.h - 14.0f, th->accent, 0.95f);
    }
    draw_button(c, ui, s->L.r_scope, s->scope_column ? "This column" : "All columns",
                s->table.ncols > 0, s->scope_column, 0, 10);
    draw_button(c, ui, s->L.r_clear, "Clear", s->query[0] != 0, 0, 0, 10);
}

/* ------------------------------------------------------------------ */
/* Grid                                                                */
/* ------------------------------------------------------------------ */

static int grid_col_at(const App *s, int x)
{
    if (x < (int)s->L.col_x0 || x >= (int)(s->L.col_x0 + s->L.usable_w)) return -1;
    float sx = s->L.col_x0 - s->scroll_x;
    for (int c = 0; c < s->table.ncols && s->colw; c++) {
        float w = (float)s->colw[c];
        if ((float)x >= sx && (float)x < sx + w) return c;
        sx += w;
    }
    return -1;
}

static void draw_scrollbars(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    if (s->L.show_vscroll) {
        PuiRect t = s->L.vscroll_track, h = s->L.vscroll_thumb;
        gfx_fill_round_rect(c, t.x + 2.0f, t.y, 5.0f, t.h, 2.5f, th->border, 0.28f);
        int hover = in_rect(ui->mouse_x, ui->mouse_y, s->L.vscroll_track);
        gfx_fill_round_rect(c, h.x, h.y, h.w, h.h, 2.5f, th->accent, hover || s->drag_mode == 1 ? 0.9f : 0.65f);
    }
    if (s->L.show_hscroll) {
        PuiRect t = s->L.hscroll_track, h = s->L.hscroll_thumb;
        gfx_fill_round_rect(c, t.x, t.y + 2.0f, t.w, 5.0f, 2.5f, th->border, 0.28f);
        int hover = in_rect(ui->mouse_x, ui->mouse_y, s->L.hscroll_track);
        gfx_fill_round_rect(c, h.x, h.y, h.w, h.h, 2.5f, th->accent, hover || s->drag_mode == 2 ? 0.9f : 0.65f);
    }
}

static void draw_grid(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect gp = s->L.grid_panel;
    panel_base(c, th, gp);
    if (s->table.nrows == 0 || s->table.ncols == 0) {
        if (!s->path[0]) {
            center_msg(c, th, gp, "No table loaded",
                       "Open a CSV, TSV or delimited file with Ctrl+O",
                       "or pass a file on the command line.");
        } else {
            center_msg(c, th, gp, "Empty table",
                       "This file contains no rows.",
                       "Open another file (Ctrl+O) or quit with Ctrl+Q.");
        }
        return;
    }
    int ndata = tp_data_rows(&s->table);
    int data_start = tp_data_start(&s->table);
    float hx = s->L.header_x, hy = s->L.header_y, hh = s->L.header_h;
    float bx = s->L.body_x, by = s->L.body_y, rh = s->L.row_h;
    float col_x0 = s->L.col_x0, uw = s->L.usable_w, uh = s->L.usable_h;
    float gutter_w = s->L.gutter_w;

    /* Header gutter corner background. */
    gfx_fill_round_rect(c, hx, hy, gutter_w, hh, 4.0f, th->button_bg, 0.85f);
    float hb = pui_centered_baseline(FONT_SANS_BOLD, 9, hy + hh * 0.5f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, hx + 4.0f, hb, gutter_w - 8.0f, th->muted, 0.95f, 0.05f,
                      "Row", 3);
    gfx_fill_rect(c, col_x0 - 1.0f, hy, 1.0f, hh, th->border, 0.65f);

    int header_hover = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) &&
        (float)ui->mouse_x >= col_x0 && (float)ui->mouse_x < col_x0 + uw &&
        (float)ui->mouse_y >= hy && (float)ui->mouse_y < hy + hh) {
        header_hover = grid_col_at(s, ui->mouse_x);
    }

    int hover_vi = -1, hover_col = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && s->drag_mode == 0 &&
        (float)ui->mouse_x >= col_x0 && (float)ui->mouse_x < col_x0 + uw &&
        (float)ui->mouse_y >= by && (float)ui->mouse_y < by + uh) {
        int j = (int)(((float)ui->mouse_y - by) / rh);
        int vi = s->scroll_row + j;
        if (j >= 0 && j < s->L.visible_rows && vi >= 0 && vi < s->nview) {
            hover_vi = vi;
            hover_col = grid_col_at(s, ui->mouse_x);
        }
    }

    /* Header columns, clipped to the column viewport. */
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)ceilf(col_x0), (int)floorf(hy), (int)ceilf(col_x0 + uw),
                    (int)ceilf(hy + hh));
    float sx = col_x0 - s->scroll_x;
    for (int col = 0; col < s->table.ncols && s->colw; col++) {
        float w = (float)s->colw[col];
        float x = sx;
        sx += w;
        if (x + w <= col_x0 || x >= col_x0 + uw) continue;
        int sel = s->col_selected && col == s->sel_col;
        int hover = col == header_hover;
        uint32_t fill = sel ? th->accent_soft : (hover ? th->button_hover : th->button_bg);
        gfx_fill_rect(c, x, hy, w, hh, fill, sel ? 1.0f : 0.85f);
        gfx_fill_rect(c, x + w - 1.0f, hy, 1.0f, hh, th->border, 0.55f);
        char lab[300];
        tp_column_label(s, col, lab, sizeof(lab));
        int sorted = (s->sort_col == col && s->sort_dir != 0);
        float tmax = w - 16.0f - (sorted ? 12.0f : 0.0f);
        if (tmax < 8.0f) tmax = 8.0f;
        float base = pui_centered_baseline(FONT_SANS_BOLD, 10, hy + hh * 0.5f);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 10, x + 8.0f, base, tmax,
                          sel ? th->accent : th->ink, 1.0f, 0.0f, lab, strlen(lab));
        if (sorted) {
            const char *arrow = s->sort_dir > 0 ? "\xE2\x86\x91" : "\xE2\x86\x93";
            float aw = gfx_text_width(FONT_SANS_BOLD, 10, arrow, strlen(arrow), 0.0f);
            gfx_draw_text(c, FONT_SANS_BOLD, 10, x + w - 8.0f - aw, base,
                          th->accent, 1.0f, arrow, strlen(arrow), 0.0f);
        }
    }
    gfx_fill_rect(c, col_x0, hy + hh - 1.0f, uw, 1.0f, th->border, 0.65f);
    clip_restore(c, ox0, oy0, ox1, oy1);

    /* Body gutter background. */
    gfx_fill_rect(c, bx, by, gutter_w, uh, th->button_bg, 0.35f);
    gfx_fill_rect(c, col_x0 - 1.0f, by, 1.0f, uh, th->border, 0.55f);

    /* Body cells, clipped to columns viewport. */
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)ceilf(col_x0), (int)floorf(by), (int)ceilf(col_x0 + uw),
                    (int)floorf(by + uh));
    for (int j = 0; j < s->L.visible_rows; j++) {
        int vi = s->scroll_row + j;
        if (vi >= s->nview) break;
        int absr = s->view[vi];
        float y = by + (float)j * rh;
        int sel_row = (vi == s->sel_row);
        int hov_row = (vi == hover_vi);
        uint32_t row_fill;
        float row_a;
        if (sel_row) { row_fill = th->accent_soft; row_a = 0.70f; }
        else if (hov_row) { row_fill = th->button_hover; row_a = 0.35f; }
        else { row_fill = th->card; row_a = (j & 1) ? 0.30f : 0.55f; }
        gfx_fill_rect(c, col_x0, y, uw, rh, row_fill, row_a);

        float x = col_x0 - s->scroll_x;
        for (int col = 0; col < s->table.ncols && s->colw; col++) {
            float w = (float)s->colw[col];
            float cx = x;
            x += w;
            if (cx + w <= col_x0 || cx >= col_x0 + uw) continue;
            int sel_col = (s->col_selected && col == s->sel_col);
            if (sel_col) gfx_fill_rect(c, cx, y, w, rh, th->accent_soft, 0.38f);
            if (vi == hover_vi && col == hover_col && !sel_row) {
                gfx_fill_rect(c, cx, y, w, rh, th->button_hover, 0.45f);
            }
            if (s->query[0] && tp_cell_matches(s, absr, col)) {
                uint32_t mf = th->dark ? gfx_mix(th->card, th->accent, 0.30f)
                                       : gfx_mix(th->card, th->accent, 0.18f);
                gfx_fill_rect(c, cx, y, w, rh, mf, 0.95f);
            }
            if (sel_row && col == s->sel_col) {
                gfx_fill_rect(c, cx, y, w, rh, th->accent_soft, 1.0f);
                gfx_stroke_round_rect(c, cx + 0.5f, y + 0.5f, w - 1.0f, rh - 2.0f, 3.0f, 1.6f,
                                      th->accent_bright, 0.95f);
            }
            gfx_fill_rect(c, cx + w - 1.0f, y, 1.0f, rh, th->border, 0.40f);
            if (j > 0) gfx_fill_rect(c, cx, y, w, 1.0f, th->border, 0.25f);
        }
        x = col_x0 - s->scroll_x;
        for (int col = 0; col < s->table.ncols && s->colw; col++) {
            float w = (float)s->colw[col];
            float cx = x;
            x += w;
            if (cx + w <= col_x0 || cx >= col_x0 + uw) continue;
            const char *cell = tp_cell(&s->table, absr, col);
            if (!cell[0]) continue;
            int sel_cell = sel_row && col == s->sel_col;
            float base = pui_centered_baseline(FONT_SANS, 11, y + rh * 0.5f);
            pui_draw_text_fit(c, FONT_SANS, 11, cx + 7.0f, base, w - 14.0f,
                              sel_cell ? th->ink : th->ink_soft, 1.0f, 0.0f, cell, strlen(cell));
        }
    }
    clip_restore(c, ox0, oy0, ox1, oy1);

    /* Row-number gutter. */
    for (int j = 0; j < s->L.visible_rows; j++) {
        int vi = s->scroll_row + j;
        if (vi >= s->nview) break;
        int absr = s->view[vi];
        float y = by + (float)j * rh;
        int sel_row = (vi == s->sel_row);
        int hov_row = (vi == hover_vi);
        if (sel_row) gfx_fill_rect(c, bx, y, gutter_w, rh, th->accent_soft, 0.85f);
        else if (hov_row) gfx_fill_rect(c, bx, y, gutter_w, rh, th->button_hover, 0.35f);
        else if (j & 1) gfx_fill_rect(c, bx, y, gutter_w, rh, th->card, 0.25f);
        gfx_fill_rect(c, bx, y + rh - 1.0f, gutter_w, 1.0f, th->border, 0.30f);
        char num[32];
        snprintf(num, sizeof(num), "%d", absr - data_start + 1);
        float base = pui_centered_baseline(FONT_MONO, 9, y + rh * 0.5f);
        pui_draw_text_right(c, FONT_MONO, 9, bx + gutter_w - 9.0f, base,
                            sel_row ? th->accent : th->muted, 0.95f, 0.0f, num, strlen(num));
    }
    gfx_fill_rect(c, col_x0 - 1.0f, by, 1.0f, uh, th->border, 0.55f);

    /* Empty filtered/header-only states over the body. */
    if (s->nview == 0) {
        PuiRect area = { bx, by, gutter_w + uw, uh };
        if (ndata == 0) {
            center_msg(c, th, area, "No data rows",
                       "This table has a header row but no data rows.",
                       "Open another file (Ctrl+O).");
        } else {
            char l1[360];
            snprintf(l1, sizeof(l1), "No rows match \"%.120s\"", s->query);
            center_msg(c, th, area, "No rows match the filter", l1,
                       "Press Esc or Clear to show all rows.");
        }
    }

    draw_scrollbars(s, ui);
}

/* ------------------------------------------------------------------ */
/* Inspector                                                           */
/* ------------------------------------------------------------------ */

static float section_label(Canvas *c, const Theme *th, float x, float y, const char *label)
{
    gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, th->muted, 1.0f, label, strlen(label), 0.14f);
    return y + 16.0f;
}

/* Wrap UTF-8 text within maxw; draws up to max_lines; returns number of lines used. */
static int draw_wrapped(Canvas *c, const Theme *th, FontFace face, int px,
                        float x, float y, float maxw, float lineh, int max_lines,
                        uint32_t color, const char *s)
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
        if (*q == '\n') {
            line_end = q;
            resume = q + 1;
        } else if (*q) {
            if (last_space && last_space > line_start) {
                line_end = last_space;
                resume = last_space + 1;
            } else {
                line_end = q;
                resume = q;
            }
        }
        if (line_end == line_start && *q && *q != '\n') {
            int adv = 1;
            pc_utf8_decode(q, strlen(q), &adv);
            if (adv < 1) adv = 1;
            line_end = q + adv;
            resume = line_end;
        }
        if (line_end > line_start) {
            size_t len = (size_t)(line_end - line_start);
            gfx_draw_text(c, face, px, x, y, color, 1.0f, line_start, len, 0.0f);
            y += lineh;
            lines++;
        }
        p = resume;
        while (*p == ' ' || *p == '\t') p++;
    }
    if (*p && lines > 0) {
        /* indicate truncation on the last line */
        (void)th;
    }
    return lines;
}

static void format_delim(char d, char *out, size_t cap)
{
    switch (d) {
    case '\t': snprintf(out, cap, "Tab"); break;
    case ',': snprintf(out, cap, "Comma ( , )"); break;
    case ';': snprintf(out, cap, "Semicolon ( ; )"); break;
    case '|': snprintf(out, cap, "Pipe ( | )"); break;
    case ' ': snprintf(out, cap, "Space"); break;
    default: snprintf(out, cap, "'%c'", d); break;
    }
}

static void draw_inspector(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.insp_panel;
    panel_base(c, th, p);
    float x = p.x + 14.0f;
    float maxw = p.w - 28.0f;
    float y = p.y + 22.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;

    int ndata = tp_data_rows(&s->table);
    char line[420];

    y = section_label(c, th, x, y, "SELECTED CELL");
    if (s->nview > 0 && s->table.ncols > 0) {
        int absr = s->view[s->sel_row];
        char lab[300];
        tp_column_label(s, s->sel_col, lab, sizeof(lab));
        pui_draw_text_fit(c, FONT_SANS_BOLD, 11, x, y, maxw, th->ink, 1.0f, 0.0f, lab, strlen(lab));
        y += 15.0f;
        snprintf(line, sizeof(line), "Row %d \xC2\xB7 column %d of %d",
                 absr - tp_data_start(&s->table) + 1, s->sel_col + 1, s->table.ncols);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.96f, 0.0f, line, strlen(line));
        y += 15.0f;
        const char *cell = tp_cell(&s->table, absr, s->sel_col);
        float limit_y = p.y + p.h * 0.42f;
        int max_lines = (int)((limit_y - y) / 15.0f);
        if (max_lines < 2) max_lines = 2;
        if (max_lines > 8) max_lines = 8;
        if (!cell[0]) {
            pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->muted, 0.96f, 0.0f,
                              "(empty cell)", 12);
            y += 16.0f;
        } else {
            int used = draw_wrapped(c, th, FONT_SANS, 10, x, y, maxw, 15.0f, max_lines,
                                    th->ink, cell);
            y += (float)used * 15.0f + 2.0f;
            if ((size_t)used * 14u < strlen(cell) && used >= max_lines) {
                pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                                  "\xE2\x80\xA6 (cell text truncated)", 26);
                y += 14.0f;
            }
        }
        y += 6.0f;
    } else {
        pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->ink_soft, 0.96f, 0.0f,
                          "No cell selected", 16);
        y += 16.0f;
        const char *hint = s->table.nrows == 0 ? "Open a table with Ctrl+O and click a cell."
                                               : "No rows match this filter.";
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, hint, strlen(hint));
        y += 18.0f;
    }

    y += 6.0f;
    y = section_label(c, th, x, y, "TABLE");
    pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.95f,
                       s->path[0] ? s->path : "untitled table");
    y += 15.0f;
    snprintf(line, sizeof(line), "%d data rows \xC2\xB7 %d columns", ndata, s->table.ncols);
    pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
    y += 15.0f;
    char d[64];
    format_delim(s->delimiter, d, sizeof(d));
    snprintf(line, sizeof(line), "Header: %s \xC2\xB7 Export: %s",
             s->table.has_header ? "first row" : "none", d);
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.95f, 0.0f, line, strlen(line));
    y += 15.0f;
    if (s->query[0]) {
        char q[120];
        snprintf(q, sizeof(q), "%.100s", s->query);
        if (s->scope_column) {
            char lab[160];
            tp_column_label(s, s->filter_col, lab, sizeof(lab));
            snprintf(line, sizeof(line), "Filter: \"%s\" in %s", q, lab);
        } else {
            snprintf(line, sizeof(line), "Filter: \"%s\" in all columns", q);
        }
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->accent, 0.98f, 0.0f, line, strlen(line));
        y += 15.0f;
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                          "Filtering is view-only; Save exports all rows.",
                          strlen("Filtering is view-only; Save exports all rows."));
        y += 15.0f;
    } else {
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                          "Filter: off", 11);
        y += 15.0f;
    }
    if (s->sort_col >= 0 && s->sort_dir != 0 && s->sort_col < s->table.ncols) {
        char lab[220];
        tp_column_label(s, s->sort_col, lab, sizeof(lab));
        snprintf(line, sizeof(line), "Sorted by %s %s", lab, s->sort_dir > 0 ? "ascending" : "descending");
    } else {
        snprintf(line, sizeof(line), "Sort: none");
    }
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.95f, 0.0f, line, strlen(line));
    y += 15.0f;
    int nundo = s->undo_cur;
    int nredo = s->undo_count > s->undo_cur + 1 ? s->undo_count - s->undo_cur - 1 : 0;
    snprintf(line, sizeof(line), "Undo: %d available \xC2\xB7 Redo: %d", nundo, nredo);
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
    y += 18.0f;

    float need = 16.0f + 4.0f * 15.0f + 8.0f;
    if (y + need < p.y + p.h - 8.0f) {
        y = section_label(c, th, x, y, "HINTS");
        static const char *hints[] = {
            "Click a header to select its column; double-click sorts it.",
            "Tab or / filters; Esc clears the filter and returns focus.",
            "Ctrl+C copies a cell or column; Ctrl+V pastes a column of values.",
            "Ctrl+Z / Ctrl+Y undo and redo; Ctrl+S saves; Ctrl+O opens."
        };
        for (int i = 0; i < 4; i++) {
            int used = draw_wrapped(c, th, FONT_SANS, 9, x, y, maxw, 14.0f, 2,
                                    th->muted, hints[i]);
            y += (float)used * 14.0f + 2.0f;
            if (y > p.y + p.h - 10.0f) break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Top-level draw                                                      */
/* ------------------------------------------------------------------ */

void tp_app_draw(App *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    tp_app_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_query_bar(s, ui);
    draw_grid(s, ui);
    draw_inspector(s, ui);
}
