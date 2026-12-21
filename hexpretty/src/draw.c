/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - layout and drawing for hexpretty's hex dump and inspector. */
#include "app.h"
#include "pc.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

void hp_layout(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    s->card = (PuiRect){ cx, cy, cw, ch };

    float ty = cy + 10.0f, th = 28.0f;
    float x = cx + 12.0f;
    x = place_btn(&s->r_edit, x, ty, th, "Edit", 11, 8.0f, 36.0f, 5.0f);
    x = place_btn(&s->r_undo, x, ty, th, "Undo", 11, 8.0f, 38.0f, 5.0f);
    x = place_btn(&s->r_redo, x, ty, th, "Redo", 11, 8.0f, 38.0f, 5.0f);
    x = place_btn(&s->r_goto, x, ty, th, "Goto", 11, 8.0f, 38.0f, 5.0f);
    x = place_btn(&s->r_find, x, ty, th, "Find", 11, 8.0f, 36.0f, 5.0f);
    x = place_btn(&s->r_next, x, ty, th, "Next", 11, 8.0f, 36.0f, 5.0f);
    x = place_btn(&s->r_annot, x, ty, th, "Annotate", 11, 8.0f, 60.0f, 5.0f);

    float iw = cw >= 1100.0f ? 310.0f : 250.0f;
    if (iw > cw * 0.40f) iw = cw * 0.40f;
    if (iw < 180.0f) iw = 180.0f;
    float hw = cw - 24.0f - 10.0f - iw;
    if (hw < 220.0f) hw = 220.0f;
    s->hex_panel = (PuiRect){ cx + 12.0f, cy + 44.0f, hw, ch - 44.0f - 12.0f };
    if (s->hex_panel.h < 100.0f) s->hex_panel.h = 100.0f;
    s->insp_panel = (PuiRect){ s->hex_panel.x + s->hex_panel.w + 10.0f, s->hex_panel.y,
                               iw, s->hex_panel.h };
    s->rows_y = s->hex_panel.y + 56.0f;
    float rh = s->hex_panel.h - 56.0f - 6.0f;
    s->rows_visible = (int)floorf(rh / HP_ROW_H);
    if (s->rows_visible < 1) s->rows_visible = 1;

    float mono = gfx_text_width(FONT_MONO, 11, "0", 1, 0.0f);
    if (mono < 3.0f) mono = 6.5f;
    float offw = gfx_text_width(FONT_MONO, 10, "00000000", 8, 0.0f);
    float hexstep = gfx_text_width(FONT_MONO, 11, "00 ", 3, 0.0f);
    s->col_offset_x = s->hex_panel.x + 14.0f;
    s->col_hex_x = s->col_offset_x + offw + 14.0f;
    s->col_hex_step = hexstep;
    s->col_ascii_x = s->col_hex_x + 16.0f * hexstep + 10.0f;
    s->col_ascii_step = mono;
}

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

static void draw_toolbar(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    int has_data = s->have_file && s->len > 0;
    int has_pat = has_data && s->have_pat && s->pat_len > 0;
    draw_bar_btn(c, ui, s->r_edit, "Edit", s->edit_mode, s->have_file, 11);
    draw_bar_btn(c, ui, s->r_undo, "Undo", 0, s->edit_pos > 0, 11);
    draw_bar_btn(c, ui, s->r_redo, "Redo", 0, s->edit_pos < s->edit_count, 11);
    draw_bar_btn(c, ui, s->r_goto, "Goto", 0, has_data, 11);
    draw_bar_btn(c, ui, s->r_find, "Find", 0, has_data, 11);
    draw_bar_btn(c, ui, s->r_next, "Next", 0, has_pat, 11);
    draw_bar_btn(c, ui, s->r_annot, "Annotate", 0, s->have_file, 11);

    const char *hint = s->edit_mode
        ? "Hex digits patch the byte at the cursor \xC2\xB7 Esc leaves edit mode"
        : "Read-only \xC2\xB7 Ctrl+E edit \xC2\xB7 Ctrl+G goto \xC2\xB7 Ctrl+F find \xC2\xB7 Ctrl+B annotate";
    float left = s->r_annot.x + s->r_annot.w + 12.0f;
    float right = s->card.x + s->card.w - 12.0f;
    if (right - left >= 60.0f) {
        float base = pui_centered_baseline(FONT_SANS, 10, s->r_annot.y + s->r_annot.h * 0.5f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static void panel_base(Canvas *c, const Theme *th, PuiRect r)
{
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 10.0f, th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 9.5f, 1.0f,
                          th->border, 0.9f);
}

static void centered_fit_text(Canvas *c, FontFace face, int px, PuiRect r, float cy,
                              uint32_t color, float alpha, float tracking, const char *s)
{
    float tw = gfx_text_width(face, px, s, strlen(s), tracking);
    float tx = r.x + (r.w - tw) * 0.5f;
    if (tx < r.x + 8.0f) tx = r.x + 8.0f;
    pui_draw_text_fit(c, face, px, tx, pui_centered_baseline(face, px, cy),
                      r.w - 16.0f, color, alpha, tracking, s, strlen(s));
}

static void center_message(Canvas *c, const Theme *th, PuiRect r, const char *title,
                           const char *l1, const char *l2)
{
    float cy = r.y + r.h * 0.5f;
    float ty = cy - (l2 ? 26.0f : (l1 ? 12.0f : 0.0f));
    centered_fit_text(c, FONT_SANS_BOLD, 14, r, ty, th->ink, 1.0f, 0.0f, title);
    if (l1)
        centered_fit_text(c, FONT_SANS, 11, r, ty + 28.0f, th->muted, 0.95f, 0.0f, l1);
    if (l2)
        centered_fit_text(c, FONT_SANS, 11, r, ty + 46.0f, th->muted, 0.95f, 0.0f, l2);
}

static void draw_hex_panel(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect pr = s->hex_panel;
    panel_base(c, th, pr);

    char modetext[48];
    if (s->edit_mode) snprintf(modetext, sizeof(modetext), "%s", s->dirty ? "EDIT *" : "EDIT");
    else snprintf(modetext, sizeof(modetext), "%s", s->dirty ? "READ-ONLY *" : "READ-ONLY");
    float mw = gfx_text_width(FONT_SANS_BOLD, 9, modetext, strlen(modetext), 0.06f);
    float pillw = mw + 18.0f;
    PuiRect pill = { pr.x + pr.w - 12.0f - pillw, pr.y + 7.0f, pillw, 22.0f };
    uint32_t pfill = s->edit_mode ? th->accent_soft : th->button_bg;
    uint32_t pborder = (s->edit_mode || s->dirty) ? th->accent : th->button_border;
    uint32_t ptext = s->edit_mode ? th->accent : (s->dirty ? th->accent : th->muted);
    gfx_fill_round_rect(c, pill.x, pill.y, pill.w, pill.h, 11.0f, pfill, 1.0f);
    gfx_stroke_round_rect(c, pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f, 10.5f,
                          1.0f, pborder, 0.9f);
    gfx_draw_text(c, FONT_SANS_BOLD, 9, pill.x + 9.0f,
                  pui_centered_baseline(FONT_SANS_BOLD, 9, pill.y + pill.h * 0.5f), ptext, 1.0f,
                  modetext, strlen(modetext), 0.06f);

    float hbase = pui_centered_baseline(FONT_SANS_BOLD, 11, pr.y + 18.0f);
    if (s->have_file) {
        char label[HP_PATH_MAX + 4];
        snprintf(label, sizeof(label), "%s%s", s->path, s->dirty ? " *" : "");
        pui_draw_text_tail(c, FONT_SANS_BOLD, 11, pr.x + 14.0f, hbase,
                           pill.x - (pr.x + 14.0f) - 10.0f, th->ink, 1.0f, label);
    } else {
        gfx_draw_text(c, FONT_SANS_BOLD, 11, pr.x + 14.0f, hbase, th->muted, 1.0f,
                      "No file open", 12, 0.0f);
    }
    gfx_fill_rect(c, pr.x + 12.0f, pr.y + 31.0f, pr.w - 24.0f, 1.0f, th->border, 0.7f);

    if (!s->have_file) {
        PuiRect msg = { pr.x, pr.y + 34.0f, pr.w, pr.h - 34.0f };
        center_message(c, th, msg, "Open a file to inspect",
                       "Ctrl+O opens a file, or pass FILE on the command line.",
                       "Read-only by default \xE2\x80\x94 Ctrl+E enables hex digit editing.");
        return;
    }
    if (s->len == 0) {
        PuiRect msg = { pr.x, pr.y + 34.0f, pr.w, pr.h - 34.0f };
        center_message(c, th, msg, "Empty file (0 bytes)",
                       "There are no bytes to show or edit.",
                       "Use Revert after an external change, or open another file.");
        return;
    }

    float chead = pui_centered_baseline(FONT_SANS_BOLD, 9, pr.y + 45.0f);
    gfx_draw_text(c, FONT_SANS_BOLD, 9, s->col_offset_x, chead, th->muted, 1.0f, "Offset", 6, 0.10f);
    for (int i = 0; i < HP_ROW_BYTES; i++) {
        char ib[4];
        snprintf(ib, sizeof(ib), "%02X", i);
        gfx_draw_text(c, FONT_MONO_BOLD, 9, s->col_hex_x + (float)i * s->col_hex_step, chead,
                      th->muted, 1.0f, ib, 2, 0.0f);
    }
    gfx_draw_text(c, FONT_SANS_BOLD, 9, s->col_ascii_x, chead, th->muted, 1.0f, "ASCII", 5, 0.10f);
    gfx_fill_rect(c, pr.x + 10.0f, pr.y + 52.0f, pr.w - 20.0f, 1.0f, th->border, 0.55f);

    int nrows = (int)((s->len + HP_ROW_BYTES - 1u) / HP_ROW_BYTES);
    int maxscroll = nrows > s->rows_visible ? nrows - s->rows_visible : 0;
    if (s->scroll > maxscroll) s->scroll = maxscroll;
    if (s->scroll < 0) s->scroll = 0;
    size_t cursor = s->cursor < s->len ? s->cursor : 0;
    float hex2 = gfx_text_width(FONT_MONO, 11, "00", 2, 0.0f);
    float mono = s->col_ascii_step;

    for (int j = 0; j < s->rows_visible; j++) {
        int row = s->scroll + j;
        if (row >= nrows) break;
        size_t base = (size_t)row * HP_ROW_BYTES;
        float y = s->rows_y + (float)j * HP_ROW_H;
        float mid = y + HP_ROW_H * 0.5f;
        float base11 = pui_centered_baseline(FONT_MONO, 11, mid);
        float base10 = pui_centered_baseline(FONT_MONO, 10, mid);

        int has_ann = 0;
        for (int a = 0; a < s->annot_count; a++)
            if (s->annots[a].offset >= base && s->annots[a].offset < base + HP_ROW_BYTES &&
                s->annots[a].offset < s->len) { has_ann = 1; break; }
        if (has_ann)
            gfx_fill_round_rect(c, pr.x + 5.0f, y + 3.0f, 3.0f, HP_ROW_H - 6.0f, 1.5f,
                                th->accent, 0.9f);

        char offbuf[24];
        snprintf(offbuf, sizeof(offbuf), "%08zX", base);
        int cur_row = ((size_t)row == cursor / HP_ROW_BYTES);
        gfx_draw_text(c, FONT_MONO, 10, s->col_offset_x, base10,
                      cur_row ? th->accent : th->muted, 0.95f, offbuf, strlen(offbuf), 0.0f);

        for (int i = 0; i < HP_ROW_BYTES; i++) {
            size_t off = base + (size_t)i;
            if (off >= s->len) break;
            float hx = s->col_hex_x + (float)i * s->col_hex_step;
            float ax = s->col_ascii_x + (float)i * s->col_ascii_step;
            PuiRect hc = { hx - 2.5f, y + 1.5f, hex2 + 5.0f, HP_ROW_H - 3.0f };
            PuiRect ac = { ax - 1.0f, y + 1.5f, mono + 2.0f, HP_ROW_H - 3.0f };
            int is_match = s->find_active && off >= s->find_off &&
                           off < s->find_off + (size_t)s->find_len;
            if (is_match) {
                gfx_fill_round_rect(c, hc.x, hc.y, hc.w, hc.h, 3.0f, pui_color_warn(th), 0.30f);
                gfx_fill_round_rect(c, ac.x, ac.y, ac.w, ac.h, 3.0f, pui_color_warn(th), 0.30f);
            }
            if (off == cursor) {
                gfx_fill_round_rect(c, hc.x, hc.y, hc.w, hc.h, 3.0f,
                                    s->edit_mode ? th->accent : th->accent_soft,
                                    s->edit_mode ? 0.34f : 1.0f);
                gfx_stroke_round_rect(c, hc.x + 0.5f, hc.y + 0.5f, hc.w - 1.0f, hc.h - 1.0f,
                                      2.7f, 1.2f, th->accent, 0.95f);
                gfx_fill_round_rect(c, ac.x, ac.y, ac.w, ac.h, 2.0f, th->accent_soft, 0.85f);
            }
            uint8_t v = s->data[off];
            uint8_t disp = v;
            if (s->edit_mode && off == cursor && s->pending_nibble >= 0)
                disp = (uint8_t)(((s->pending_nibble & 0xF) << 4) | (v & 0x0F));
            char hb[4];
            snprintf(hb, sizeof(hb), "%02X", disp);
            gfx_draw_text(c, FONT_MONO, 11, hx, base11, th->ink, 0.97f, hb, 2, 0.0f);
            char ch = (disp >= 0x20 && disp <= 0x7E) ? (char)disp : '.';
            uint32_t acol = (disp >= 0x20 && disp <= 0x7E) ? th->ink : th->muted;
            gfx_draw_text(c, FONT_MONO, 11, ax, base11, acol,
                          (disp >= 0x20 && disp <= 0x7E) ? 0.97f : 0.8f, &ch, 1, 0.0f);
        }
    }

    if (nrows > s->rows_visible) {
        float track_x = pr.x + pr.w - 6.0f;
        float track_y = s->rows_y + 2.0f;
        float track_h = pr.h - 56.0f - 10.0f;
        float thumb_h = track_h * (float)s->rows_visible / (float)nrows;
        if (thumb_h < 18.0f) thumb_h = 18.0f;
        float frac = maxscroll > 0 ? (float)s->scroll / (float)maxscroll : 0.0f;
        float thumb_y = track_y + (track_h - thumb_h) * frac;
        gfx_fill_round_rect(c, track_x, track_y, 3.0f, track_h, 1.5f, th->border, 0.35f);
        gfx_fill_round_rect(c, track_x, thumb_y, 3.0f, thumb_h, 1.5f, th->accent, 0.75f);
    }
}

static uint64_t read_le(const uint8_t *p, int n)
{
    uint64_t v = 0;
    for (int i = n - 1; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

static uint64_t read_be(const uint8_t *p, int n)
{
    uint64_t v = 0;
    for (int i = 0; i < n; i++) v = (v << 8) | p[i];
    return v;
}

static void draw_inspector(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect pr = s->insp_panel;
    panel_base(c, th, pr);
    float x = pr.x + 12.0f;
    float maxw = pr.w - 24.0f;
    float right = pr.x + pr.w - 12.0f;
    float y = pr.y + 22.0f;

    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, pr.x + 10.0f, y, pr.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;

    /* FILE */
    gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, th->muted, 1.0f, "FILE", 4, 0.14f);
    y += 16.0f;
    if (s->have_file) {
        pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.95f, s->path);
        y += 15.0f;
        char sizebuf[32], line[160];
        pc_format_size(s->len, sizebuf, sizeof(sizebuf));
        snprintf(line, sizeof(line), "Size: %s (%zu bytes)", sizebuf, s->len);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
        if (s->mtime > 0) {
            char tb[48];
            pc_format_time((time_t)s->mtime, tb, sizeof(tb));
            snprintf(line, sizeof(line), "Modified: %s", tb);
        } else {
            snprintf(line, sizeof(line), "Modified: --");
        }
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
    } else {
        gfx_draw_text(c, FONT_MONO, 9, x, y, th->muted, 0.95f, "No file open", 12, 0.0f);
        y += 15.0f;
    }

    /* CURSOR */
    y += 6.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, th->muted, 1.0f, "CURSOR", 6, 0.14f);
    y += 16.0f;
    int have_byte = s->have_file && s->len > 0 && s->cursor < s->len;
    uint8_t byte = have_byte ? s->data[s->cursor] : 0;
    if (have_byte) {
        char line[160];
        snprintf(line, sizeof(line), "Offset: 0x%08zX (%zu)", s->cursor, s->cursor);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
        char ch = (byte >= 0x20 && byte <= 0x7E) ? (char)byte : '.';
        snprintf(line, sizeof(line), "Byte:   0x%02X  dec %3u  '%c'", byte, (unsigned)byte, ch);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
        char bits[9];
        for (int i = 0; i < 8; i++) bits[i] = (byte & (0x80 >> i)) ? '1' : '0';
        bits[8] = '\0';
        snprintf(line, sizeof(line), "Bits:   %s", bits);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
    } else {
        gfx_draw_text(c, FONT_MONO, 9, x, y, th->muted, 0.95f, "Offset: --", 10, 0.0f);
        y += 15.0f;
    }

    /* DATA AT CURSOR */
    y += 6.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, th->muted, 1.0f, "DATA AT CURSOR", 14, 0.14f);
    y += 16.0f;
    if (have_byte) {
        char line[160];
        size_t left = s->len - s->cursor;
        const uint8_t *p = s->data + s->cursor;
        snprintf(line, sizeof(line), "i8      %d", (int)(int8_t)byte);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
        if (left >= 2) {
            snprintf(line, sizeof(line), "u16 LE  0x%04X", (unsigned)read_le(p, 2));
            pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
            y += 15.0f;
            snprintf(line, sizeof(line), "u16 BE  0x%04X", (unsigned)read_be(p, 2));
            pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
            y += 15.0f;
        } else {
            gfx_draw_text(c, FONT_MONO, 9, x, y, th->muted, 0.9f, "u16 LE  --", 10, 0.0f);
            y += 15.0f;
            gfx_draw_text(c, FONT_MONO, 9, x, y, th->muted, 0.9f, "u16 BE  --", 10, 0.0f);
            y += 15.0f;
        }
        if (left >= 4) {
            snprintf(line, sizeof(line), "u32 LE  0x%08X", (unsigned)read_le(p, 4));
            pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
            y += 15.0f;
            snprintf(line, sizeof(line), "u32 BE  0x%08X", (unsigned)read_be(p, 4));
            pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
            y += 15.0f;
        } else {
            gfx_draw_text(c, FONT_MONO, 9, x, y, th->muted, 0.9f, "u32 LE  --", 10, 0.0f);
            y += 15.0f;
            gfx_draw_text(c, FONT_MONO, 9, x, y, th->muted, 0.9f, "u32 BE  --", 10, 0.0f);
            y += 15.0f;
        }
        if (left >= 8) {
            snprintf(line, sizeof(line), "u64 LE  0x%016llX",
                     (unsigned long long)read_le(p, 8));
            pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
            y += 15.0f;
            snprintf(line, sizeof(line), "u64 BE  0x%016llX",
                     (unsigned long long)read_be(p, 8));
            pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
            y += 15.0f;
        } else {
            gfx_draw_text(c, FONT_MONO, 9, x, y, th->muted, 0.9f, "u64 LE  --", 10, 0.0f);
            y += 15.0f;
            gfx_draw_text(c, FONT_MONO, 9, x, y, th->muted, 0.9f, "u64 BE  --", 10, 0.0f);
            y += 15.0f;
        }
        if (left >= 4) {
            uint32_t bits32 = (uint32_t)read_le(p, 4);
            float fv = 0.0f;
            memcpy(&fv, &bits32, sizeof(fv));
            snprintf(line, sizeof(line), "f32 LE  %.6g", (double)fv);
            pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
            y += 15.0f;
        } else {
            gfx_draw_text(c, FONT_MONO, 9, x, y, th->muted, 0.9f, "f32 LE  --", 10, 0.0f);
            y += 15.0f;
        }
    } else {
        gfx_draw_text(c, FONT_MONO, 9, x, y, th->muted, 0.9f, "No byte under cursor", 20, 0.0f);
        y += 15.0f;
    }

    /* ANNOTATIONS */
    y += 6.0f;
    char title[48];
    snprintf(title, sizeof(title), "ANNOTATIONS (%d)", s->annot_count);
    gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, th->muted, 1.0f, title, strlen(title), 0.14f);
    y += 16.0f;
    if (s->annot_count == 0) {
        const char *none = "None \xE2\x80\x94 Ctrl+B adds one at the cursor";
        gfx_draw_text(c, FONT_SANS_ITALIC, 9, x, y, th->muted, 0.92f, none, strlen(none), 0.0f);
        return;
    }
    float limit = pr.y + pr.h - 14.0f;
    for (int i = 0; i < s->annot_count; i++) {
        if (y > limit) {
            int more = s->annot_count - i;
            char mb[32];
            snprintf(mb, sizeof(mb), "+%d more", more);
            pui_draw_text_right(c, FONT_MONO, 9, right, y, th->muted, 0.95f, 0.0f, mb, strlen(mb));
            break;
        }
        char offbuf[24];
        snprintf(offbuf, sizeof(offbuf), "0x%08zX", s->annots[i].offset);
        gfx_draw_text(c, FONT_MONO, 9, x, y, th->accent, 1.0f, offbuf, strlen(offbuf), 0.0f);
        float ox = gfx_text_width(FONT_MONO, 9, offbuf, strlen(offbuf), 0.0f) + 10.0f;
        pui_draw_text_fit(c, FONT_SANS, 9, x + ox, y, right - (x + ox), th->ink_soft, 0.95f,
                          0.0f, s->annots[i].note, strlen(s->annots[i].note));
        y += 15.0f;
    }
}

void hp_draw(App *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    hp_layout(s, ui);
    Canvas *c = &ui->canvas;
    pui_draw_card(c, ui->th, s->card.x, s->card.y, s->card.w, s->card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_hex_panel(s, ui);
    draw_inspector(s, ui);
}
