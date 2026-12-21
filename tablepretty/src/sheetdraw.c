/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* sheetdraw.c - drawing for tablepretty's spreadsheet face. */
#include "sheetapp.h"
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
    pui_draw_text_fit(c, FONT_SANS_BOLD, font_px, r.x + 5.0f, base, r.w - 10.0f,
                      text, alpha, 0.01f, label, strlen(label));
}

static void col_letters(int col, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    char tmp[8];
    int n = 0, c = col + 1;
    while (c > 0 && n < 6) {
        c--;
        tmp[n++] = (char)('A' + (c % 26));
        c /= 26;
    }
    size_t at = 0;
    for (int i = n - 1; i >= 0 && at + 1 < cap; i--) out[at++] = tmp[i];
    out[at] = '\0';
}

/* Uniform format of the selection: -1 when mixed. */
static int selection_format(SheetApp *s)
{
    int r0, c0, r1, c1;
    sheet_sel_bounds(s, &r0, &c0, &r1, &c1);
    int fmt = -2;
    for (int r = r0; r <= r1; r++) {
        for (int c = c0; c <= c1; c++) {
            const ShCell *cell = sh_cell_at(&s->doc, s->doc.active, r, c);
            int cur = cell ? (int)cell->fmt : SH_FMT_GENERAL;
            if (fmt == -2) fmt = cur;
            else if (cur != fmt) return -1;
        }
    }
    return fmt == -2 ? SH_FMT_GENERAL : fmt;
}

static void draw_toolbar(SheetApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    SheetLayout *L = &s->L;
    ShSheet *sh = (s->doc.active >= 0 && s->doc.active < s->doc.nsheets)
                      ? &s->doc.sheets[s->doc.active] : NULL;
    int rows = sh ? sh->rows : 0, cols = sh ? sh->cols : 0;
    int fmt = selection_format(s);
    draw_button(c, ui, L->r_add_row, "+Row", rows < SH_MAX_ROWS, 0, 0, 10);
    draw_button(c, ui, L->r_del_row, "-Row", rows > 1, 0, 0, 10);
    draw_button(c, ui, L->r_add_col, "+Col", cols < SH_MAX_COLS, 0, 0, 10);
    draw_button(c, ui, L->r_del_col, "-Col", cols > 1, 0, 0, 10);
    draw_button(c, ui, L->r_fmt_gen, "Gen", sh != NULL, fmt == SH_FMT_GENERAL, 0, 10);
    draw_button(c, ui, L->r_fmt_text, "Text", sh != NULL, fmt == SH_FMT_TEXT, 0, 10);
    draw_button(c, ui, L->r_fmt_num, "Num", sh != NULL, fmt == SH_FMT_NUMBER, 0, 10);
    draw_button(c, ui, L->r_fmt_date, "Date", sh != NULL, fmt == SH_FMT_DATE, 0, 10);
    draw_button(c, ui, L->r_add_sheet, "+Sheet", s->doc.nsheets < SH_MAX_SHEETS, 0, 0, 10);
    draw_button(c, ui, L->r_rename_sheet, "Rename", sh != NULL, 0, 0, 10);
    draw_button(c, ui, L->r_del_sheet, "Del Sheet", s->doc.nsheets > 1, 0, 1, 10);
    const char *hint = "F2 edits \xC2\xB7 type replaces \xC2\xB7 Ctrl+C/V ranges";
    float left = L->r_del_sheet.x + L->r_del_sheet.w + 12.0f;
    float right = L->card.x + L->card.w - 12.0f;
    if (right - left >= 80.0f) {
        float base = pui_centered_baseline(FONT_SANS, 10, L->r_add_row.y + 14.0f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static void draw_formula(SheetApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    SheetLayout *L = &s->L;
    int r0, c0, r1, c1;
    sheet_sel_bounds(s, &r0, &c0, &r1, &c1);
    char ref[64];
    sh_range_ref_name(r0, c0, r1, c1, ref, sizeof(ref));

    PuiRect rr = L->r_ref;
    gfx_fill_round_rect(c, rr.x, rr.y, rr.w, rr.h, 8.0f, th->button_bg, 0.85f);
    gfx_stroke_round_rect(c, rr.x + 0.5f, rr.y + 0.5f, rr.w - 1.0f, rr.h - 1.0f, 7.5f, 1.0f,
                          th->border, 0.85f);
    float rb = pui_centered_baseline(FONT_MONO, 10, rr.y + rr.h * 0.5f);
    pui_draw_text_fit(c, FONT_MONO, 10, rr.x + 8.0f, rb, rr.w - 16.0f, th->ink, 1.0f, 0.0f,
                      ref, strlen(ref));

    PuiRect f = L->r_formula;
    gfx_fill_round_rect(c, f.x, f.y, f.w, f.h, 8.0f, th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, f.x + 0.5f, f.y + 0.5f, f.w - 1.0f, f.h - 1.0f, 7.5f,
                          s->editing ? 1.4f : 1.0f,
                          s->editing ? th->accent : th->border, s->editing ? 0.95f : 0.85f);
    float base = pui_centered_baseline(FONT_MONO, 11, f.y + f.h * 0.5f);
    float maxw = f.w - 24.0f;
    if (s->editing) {
        size_t cur = s->edit_cursor > s->edit_len ? s->edit_len : s->edit_cursor;
        float curx = gfx_text_width(FONT_MONO, 11, s->edit, cur, 0.0f);
        float off = 0.0f;
        if (curx > maxw - 8.0f) off = curx - (maxw - 8.0f);
        int ox0, oy0, ox1, oy1;
        clip_save(c, &ox0, &oy0, &ox1, &oy1);
        canvas_set_clip(c, (int)ceilf(f.x + 6.0f), (int)floorf(f.y + 2.0f),
                        (int)floorf(f.x + f.w - 6.0f), (int)ceilf(f.y + f.h - 2.0f));
        gfx_draw_text(c, FONT_MONO, 11, f.x + 12.0f - off, base, th->ink, 1.0f,
                      s->edit, s->edit_len, 0.0f);
        gfx_fill_rect(c, f.x + 12.0f + curx - off, f.y + 7.0f, 1.6f, f.h - 14.0f,
                      th->accent, 0.95f);
        clip_restore(c, ox0, oy0, ox1, oy1);
    } else if (s->doc.active >= 0 && s->doc.active < s->doc.nsheets) {
        const char *raw = sh_cell_raw(&s->doc, s->doc.active, s->cur_r, s->cur_c);
        if (raw[0]) {
            pui_draw_text_tail(c, FONT_MONO, 11, f.x + 12.0f, base, maxw, th->ink, 1.0f, raw);
        } else {
            const char *ph = "Type a value or =formula\xE2\x80\xA6";
            pui_draw_text_fit(c, FONT_MONO, 11, f.x + 12.0f, base, maxw, th->muted, 0.85f, 0.0f,
                              ph, strlen(ph));
        }
    }
}

static int draw_hit_cell(const SheetApp *s, int x, int y, int *out_r, int *out_c)
{
    ShSheet *sh = (s->doc.active >= 0 && s->doc.active < s->doc.nsheets)
                      ? (ShSheet *)&s->doc.sheets[s->doc.active] : NULL;
    if (!sh) return 0;
    const SheetLayout *L = &s->L;
    if ((float)x < L->col_x0 || (float)x >= L->col_x0 + L->usable_w ||
        (float)y < L->body_y || (float)y >= L->body_y + L->usable_h) return 0;
    float tx = (float)x - L->col_x0 + s->scroll_x;
    float ty = (float)y - L->body_y + s->scroll_y;
    int r = -1, c = -1;
    for (int i = 0; i < sh->cols; i++)
        if (tx >= (float)s->colpx[i] && tx < (float)s->colpx[i + 1]) { c = i; break; }
    for (int i = 0; i < sh->rows; i++)
        if (ty >= (float)s->rowpx[i] && ty < (float)s->rowpx[i + 1]) { r = i; break; }
    if (r < 0 || c < 0) return 0;
    *out_r = r; *out_c = c;
    return 1;
}

static void draw_grid(SheetApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    SheetLayout *L = &s->L;
    panel_base(c, th, L->grid_panel);
    ShSheet *sh = (s->doc.active >= 0 && s->doc.active < s->doc.nsheets)
                      ? &s->doc.sheets[s->doc.active] : NULL;
    if (!sh) {
        float base = pui_centered_baseline(FONT_SANS_BOLD, 13, L->grid_panel.y + L->grid_panel.h * 0.5f);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 13, L->grid_panel.x + 12.0f, base, L->grid_panel.w - 24.0f,
                          th->muted, 1.0f, 0.0f, "No sheet", 8);
        return;
    }
    int r0, c0, r1, c1;
    sheet_sel_bounds(s, &r0, &c0, &r1, &c1);
    int hover_r = -1, hover_c = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && s->drag_mode == SHUI_DRAG_NONE)
        (void)draw_hit_cell(s, ui->mouse_x, ui->mouse_y, &hover_r, &hover_c);
    int hover_col = -1, hover_row = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) &&
        (float)ui->mouse_y >= L->gy && (float)ui->mouse_y < L->gy + L->header_h &&
        (float)ui->mouse_x >= L->col_x0 && (float)ui->mouse_x < L->col_x0 + L->usable_w) {
        float tx = (float)ui->mouse_x - L->col_x0 + s->scroll_x;
        for (int i = 0; i < sh->cols; i++)
            if (tx >= (float)s->colpx[i] && tx < (float)s->colpx[i + 1]) { hover_col = i; break; }
    }
    if (ui->mouse_inside && !pui_modal_active(ui) &&
        (float)ui->mouse_x >= L->body_x && (float)ui->mouse_x < L->body_x + L->gutter_w &&
        (float)ui->mouse_y >= L->body_y && (float)ui->mouse_y < L->body_y + L->usable_h) {
        float ty = (float)ui->mouse_y - L->body_y + s->scroll_y;
        for (int i = 0; i < sh->rows; i++)
            if (ty >= (float)s->rowpx[i] && ty < (float)s->rowpx[i + 1]) { hover_row = i; break; }
    }

    /* Corner + column headers. */
    gfx_fill_round_rect(c, L->gx, L->gy, L->gutter_w, L->header_h, 4.0f, th->button_bg, 0.85f);
    gfx_fill_rect(c, L->col_x0, L->gy, L->usable_w, L->header_h, th->button_bg, 0.85f);
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)ceilf(L->col_x0), (int)floorf(L->gy),
                    (int)ceilf(L->col_x0 + L->usable_w), (int)ceilf(L->gy + L->header_h));
    for (int col = L->first_col; col <= L->last_col && col >= 0 && col < sh->cols; col++) {
        float x = L->col_x0 + (float)s->colpx[col] - s->scroll_x;
        float w = (float)sh->colw[col];
        int sel = col >= c0 && col <= c1;
        int act = col == s->cur_c;
        if (sel) gfx_fill_rect(c, x, L->gy, w, L->header_h, th->accent_soft, act ? 0.95f : 0.55f);
        else if (col == hover_col) gfx_fill_rect(c, x, L->gy, w, L->header_h, th->button_hover, 0.55f);
        gfx_fill_rect(c, x + w - 1.0f, L->gy, 1.0f, L->header_h, th->border, 0.55f);
        char lab[12];
        col_letters(col, lab, sizeof(lab));
        float base = pui_centered_baseline(FONT_SANS_BOLD, 10, L->gy + L->header_h * 0.5f);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 10, x + 6.0f, base, w - 12.0f,
                          act ? th->accent : th->ink_soft, 1.0f, 0.02f, lab, strlen(lab));
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    gfx_fill_rect(c, L->col_x0 - 1.0f, L->gy, 1.0f, L->header_h, th->border, 0.65f);
    gfx_fill_rect(c, L->col_x0, L->gy + L->header_h - 1.0f, L->usable_w, 1.0f, th->border, 0.65f);

    /* Row gutter background and row headers. */
    gfx_fill_rect(c, L->body_x, L->body_y, L->gutter_w, L->usable_h, th->button_bg, 0.35f);
    for (int r = L->first_row; r <= L->last_row && r >= 0 && r < sh->rows; r++) {
        float y = L->body_y + (float)s->rowpx[r] - s->scroll_y;
        float h = (float)sh->rowh[r];
        int sel = r >= r0 && r <= r1;
        int act = r == s->cur_r;
        if (sel) gfx_fill_rect(c, L->body_x, y, L->gutter_w, h, th->accent_soft, act ? 0.95f : 0.55f);
        else if (r == hover_row) gfx_fill_rect(c, L->body_x, y, L->gutter_w, h, th->button_hover, 0.5f);
        gfx_fill_rect(c, L->body_x, y + h - 1.0f, L->gutter_w, 1.0f, th->border, 0.35f);
        char num[24];
        snprintf(num, sizeof(num), "%d", r + 1);
        float base = pui_centered_baseline(FONT_MONO, 9, y + h * 0.5f);
        pui_draw_text_right(c, FONT_MONO, 9, L->body_x + L->gutter_w - 9.0f, base,
                            act ? th->accent : th->muted, 0.95f, 0.0f, num, strlen(num));
    }
    gfx_fill_rect(c, L->col_x0 - 1.0f, L->body_y, 1.0f, L->usable_h, th->border, 0.55f);

    /* Body cells clipped to the column viewport. */
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)ceilf(L->col_x0), (int)floorf(L->body_y),
                    (int)ceilf(L->col_x0 + L->usable_w), (int)floorf(L->body_y + L->usable_h));
    for (int r = L->first_row; r <= L->last_row && r >= 0 && r < sh->rows; r++) {
        float y = L->body_y + (float)s->rowpx[r] - s->scroll_y;
        float h = (float)sh->rowh[r];
        gfx_fill_rect(c, L->col_x0, y, L->usable_w, h, th->card, (r & 1) ? 0.28f : 0.50f);
        for (int col = L->first_col; col <= L->last_col && col >= 0 && col < sh->cols; col++) {
            float x = L->col_x0 + (float)s->colpx[col] - s->scroll_x;
            float w = (float)sh->colw[col];
            int in_sel = (r >= r0 && r <= r1 && col >= c0 && col <= c1);
            int active = (r == s->cur_r && col == s->cur_c);
            if (in_sel) gfx_fill_rect(c, x, y, w, h, th->accent_soft, active ? 1.0f : 0.38f);
            else if (r == hover_r && col == hover_c)
                gfx_fill_rect(c, x, y, w, h, th->button_hover, 0.42f);
            if (active) {
                gfx_fill_rect(c, x, y, w, h, th->accent_soft, 1.0f);
                gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 3.0f, 1.6f,
                                      th->accent_bright, 0.95f);
            }
            gfx_fill_rect(c, x + w - 1.0f, y, 1.0f, h, th->border, 0.32f);
            gfx_fill_rect(c, x, y + h - 1.0f, w, 1.0f, th->border, 0.25f);
            int editing_here = s->editing && active;
            const char *text = editing_here ? s->edit : sh_cell_disp(&s->doc, s->doc.active, r, col);
            if (!text[0]) continue;
            size_t tl = editing_here ? s->edit_len : strlen(text);
            int kind = sh_cell_kind(&s->doc, s->doc.active, r, col);
            uint32_t color = (kind == SH_VAL_ERR) ? pui_color_error(th) : th->ink_soft;
            if (active) color = (kind == SH_VAL_ERR && !editing_here) ? pui_color_error(th) : th->ink;
            float base = pui_centered_baseline(FONT_SANS, 11, y + h * 0.5f);
            if (!editing_here && (kind == SH_VAL_NUM || kind == SH_VAL_BOOL || kind == SH_VAL_ERR))
                pui_draw_text_right(c, FONT_SANS, 11, x + w - 7.0f, base, color, 1.0f, 0.0f, text, tl);
            else
                pui_draw_text_fit(c, FONT_SANS, 11, x + 7.0f, base, w - 14.0f, color, 1.0f, 0.0f, text, tl);
        }
    }
    clip_restore(c, ox0, oy0, ox1, oy1);

    /* Scrollbars. */
    if (L->vscroll_track.w > 0.0f) {
        PuiRect t = L->vscroll_track, h = L->vscroll_thumb;
        gfx_fill_round_rect(c, t.x, t.y, t.w, t.h, 3.0f, th->border, 0.25f);
        gfx_fill_round_rect(c, h.x, h.y, h.w, h.h, 2.5f, th->accent,
                            (s->drag_mode == SHUI_DRAG_VSCROLL ||
                             in_rect(ui->mouse_x, ui->mouse_y, L->vscroll_track)) ? 0.9f : 0.65f);
    }
    if (L->hscroll_track.w > 0.0f) {
        PuiRect t = L->hscroll_track, h = L->hscroll_thumb;
        gfx_fill_round_rect(c, t.x, t.y, t.w, t.h, 3.0f, th->border, 0.25f);
        gfx_fill_round_rect(c, h.x, h.y, h.w, h.h, 2.5f, th->accent,
                            (s->drag_mode == SHUI_DRAG_HSCROLL ||
                             in_rect(ui->mouse_x, ui->mouse_y, L->hscroll_track)) ? 0.9f : 0.65f);
    }
}

static void draw_tabs(SheetApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    SheetLayout *L = &s->L;
    for (int i = 0; i < s->doc.nsheets && i < SH_MAX_SHEETS; i++) {
        PuiRect r = L->tab_rects[i];
        if (r.w <= 0.0f) continue;
        int active = i == s->doc.active;
        int hover = ui->mouse_inside && !pui_modal_active(ui) && in_rect(ui->mouse_x, ui->mouse_y, r);
        uint32_t fill = active ? th->accent_soft : (hover ? th->button_hover : th->button_bg);
        gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 7.0f, fill, active ? 1.0f : 0.9f);
        gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 7.0f, 1.0f,
                              active ? th->accent : th->button_border, active ? 0.9f : 0.85f);
        float base = pui_centered_baseline(FONT_SANS_BOLD, 10, r.y + r.h * 0.5f);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 10, r.x + 10.0f, base, r.w - 20.0f,
                          active ? th->accent : th->ink_soft, 1.0f, 0.01f,
                          s->doc.sheets[i].name, strlen(s->doc.sheets[i].name));
    }
}

void sheet_app_draw(SheetApp *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    sheet_app_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_formula(s, ui);
    draw_grid(s, ui);
    draw_tabs(s, ui);
}
