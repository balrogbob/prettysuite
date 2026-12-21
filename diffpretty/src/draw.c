/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - layout and drawing for diffpretty's side-by-side/unified diff and directory list. */
#include "app.h"
#include "pc.h"

#include <ctype.h>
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

void dp_layout(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    s->card = (PuiRect){ cx, cy, cw, ch };

    float ty = cy + 10.0f, th = 28.0f;
    float x = cx + 12.0f;
    x = place_btn(&s->r_swap, x, ty, th, "Swap", 11, 8.0f, 40.0f, 5.0f);
    x = place_btn(&s->r_view, x, ty, th, "Unified", 11, 8.0f, 48.0f, 5.0f);
    x = place_btn(&s->r_iws, x, ty, th, "Ignore WS", 11, 8.0f, 56.0f, 5.0f);
    x = place_btn(&s->r_prev, x, ty, th, "Prev", 11, 8.0f, 38.0f, 5.0f);
    x = place_btn(&s->r_next, x, ty, th, "Next", 11, 8.0f, 38.0f, 5.0f);
    x = place_btn(&s->r_copy_lr, x, ty, th, "Copy \xE2\x86\x92", 11, 8.0f, 54.0f, 5.0f);
    x = place_btn(&s->r_copy_rl, x, ty, th, "\xE2\x86\x90 Copy", 11, 8.0f, 54.0f, 5.0f);
    x = place_btn(&s->r_dir, x, ty, th, "Dir", 11, 8.0f, 34.0f, 5.0f);
    x = place_btn(&s->r_list, x, ty, th, "List", 11, 8.0f, 36.0f, 5.0f);

    s->panel = (PuiRect){ cx + 12.0f, cy + 44.0f, cw - 24.0f, ch - 44.0f - 12.0f };
    if (s->panel.w < 80.0f) s->panel.w = 80.0f;
    if (s->panel.h < 80.0f) s->panel.h = 80.0f;
    s->text_area = (PuiRect){ s->panel.x, s->panel.y + 34.0f, s->panel.w, s->panel.h - 34.0f };
    s->rows_visible = (int)floorf(s->text_area.h / DP_ROW_H);
    if (s->rows_visible < 1) s->rows_visible = 1;
    float dh = s->panel.h - 58.0f - 6.0f;
    s->dir_rows_visible = (int)floorf(dh / DP_DIR_ROW_H);
    if (s->dir_rows_visible < 1) s->dir_rows_visible = 1;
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
    int dir_list = s->dir_mode && !s->in_dir_detail && s->ddir_valid;
    int can_diff = s->diff_ready && !dir_list;
    int can_edit = can_diff && !s->diff.binary;
    int has_changes = can_diff && s->diff.nchunks > 0;
    int has_any = s->diff_ready || s->loaded_left || s->loaded_right ||
                  (s->dir_mode && s->ddir_valid);

    draw_bar_btn(c, ui, s->r_swap, "Swap", 0, has_any, 11);
    draw_bar_btn(c, ui, s->r_view, "Unified", s->view_unified, can_edit, 11);
    draw_bar_btn(c, ui, s->r_iws, "Ignore WS", s->ignore_ws, can_edit, 11);
    draw_bar_btn(c, ui, s->r_prev, "Prev", 0, has_changes, 11);
    draw_bar_btn(c, ui, s->r_next, "Next", 0, has_changes, 11);
    draw_bar_btn(c, ui, s->r_copy_lr, "Copy \xE2\x86\x92", 0, has_changes, 11);
    draw_bar_btn(c, ui, s->r_copy_rl, "\xE2\x86\x90 Copy", 0, has_changes, 11);
    draw_bar_btn(c, ui, s->r_dir, "Dir", 0, 1, 11);
    draw_bar_btn(c, ui, s->r_list, "List", 0, s->dir_mode && s->in_dir_detail, 11);

    char sum[260];
    dp_summary_text(s, sum, sizeof(sum));
    if (!sum[0]) return;
    float left = s->r_list.x + s->r_list.w + 12.0f;
    float right = s->card.x + s->card.w - 12.0f;
    float w = gfx_text_width(FONT_SANS, 10, sum, strlen(sum), 0.01f);
    float base = pui_centered_baseline(FONT_SANS, 10, s->r_list.y + s->r_list.h * 0.5f);
    if (right - left >= 30.0f) {
        if (w <= right - left) {
            pui_draw_text_right(c, FONT_SANS, 10, right, base, th->muted, 0.95f, 0.01f,
                                sum, strlen(sum));
        } else {
            pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f,
                              0.01f, sum, strlen(sum));
        }
    }
}

static void side_label(const App *s, int side, char *out, size_t cap)
{
    const char *p = side ? s->right_path : s->left_path;
    int dirty = side ? s->right_dirty : s->left_dirty;
    int exists = side ? s->right_exists : s->left_exists;
    if (!p[0]) snprintf(out, cap, "(not opened)");
    else if (!exists) snprintf(out, cap, "%s (missing)", p);
    else snprintf(out, cap, "%s%s", p, dirty ? " *" : "");
}

static void panel_base(Canvas *c, const Theme *th, PuiRect r)
{
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 10.0f, th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 9.5f, 1.0f,
                          th->border, 0.9f);
}

static void draw_message_center(Canvas *c, const Theme *th, PuiRect r, const char *title,
                                const char *line1, const char *line2, uint32_t title_color)
{
    float cy = r.y + r.h * 0.5f;
    float ty = cy - (line1 || line2 ? 12.0f : 0.0f);
    float base = pui_centered_baseline(FONT_SANS_BOLD, 14, ty);
    float tw = gfx_text_width(FONT_SANS_BOLD, 14, title, strlen(title), 0.0f);
    float tx = r.x + (r.w - tw) * 0.5f;
    if (tx < r.x + 8.0f) tx = r.x + 8.0f;
    pui_draw_text_fit(c, FONT_SANS_BOLD, 14, tx, base, r.w - 16.0f, title_color, 0.98f, 0.0f,
                      title, strlen(title));
    if (line1) {
        float b1 = pui_centered_baseline(FONT_SANS, 11, ty + 28.0f);
        pui_draw_text_fit(c, FONT_SANS, 11, r.x + 18.0f, b1, r.w - 36.0f, th->muted, 0.95f,
                          0.0f, line1, strlen(line1));
    }
    if (line2) {
        float b2 = pui_centered_baseline(FONT_SANS, 11, ty + 46.0f);
        pui_draw_text_fit(c, FONT_SANS, 11, r.x + 18.0f, b2, r.w - 36.0f, th->muted, 0.95f,
                          0.0f, line2, strlen(line2));
    }
}

static void draw_welcome(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    panel_base(c, th, s->panel);
    if (s->loaded_left && s->loaded_right) {
        draw_message_center(c, th, s->text_area, "Cannot compare these files",
                            s->diff_msg[0] ? s->diff_msg : "The files could not be compared.",
                            "Try opening smaller text files or check the file paths.", pui_color_error(th));
        return;
    }
    if (s->loaded_left && !s->loaded_right) {
        const char *name = pc_basename(s->left_path);
        char line[600];
        snprintf(line, sizeof(line), "Left: %.420s", s->left_path);
        draw_message_center(c, th, s->text_area, "Left file loaded",
                            "Use Open right (Ctrl+Shift+O) to choose a file to compare.",
                            line, th->ink);
        (void)name;
    } else if (!s->loaded_left && s->loaded_right) {
        char line[600];
        snprintf(line, sizeof(line), "Right: %.420s", s->right_path);
        draw_message_center(c, th, s->text_area, "Right file loaded",
                            "Use Open left (Ctrl+O) to choose a file to compare.",
                            line, th->ink);
    } else {
        draw_message_center(c, th, s->text_area, "Open two files to compare",
                            "Use Open left (Ctrl+O) and Open right (Ctrl+Shift+O), or run: diffpretty FILE1 FILE2",
                            "Pass two folders to browse a recursive directory comparison. Changes can be merged line-by-line and saved with Ctrl+S.",
                            th->ink);
    }
}

/* Draw one side (0 left, 1 right) of a side-by-side row. */
static void draw_side_row(Canvas *c, App *s, const Theme *th, int side, const DRow *row,
                          float y, float col_x, float col_w, float text_x, float num_right,
                          float sign_x, int is_cur)
{
    const DFile *file = side ? &s->diff.right : &s->diff.left;
    int line_idx = side ? row->right_line : row->left_line;
    if (line_idx < 0 || line_idx >= file->nlines) return;
    const DLine *ln = &file->lines[line_idx];
    float mid = y + DP_ROW_H * 0.5f;
    char nbuf[24];
    snprintf(nbuf, sizeof(nbuf), "%d", line_idx + 1);
    float nbase = pui_centered_baseline(FONT_MONO, 9, mid);
    pui_draw_text_right(c, FONT_MONO, 9, num_right, nbase, th->muted, 0.9f, 0.0f,
                        nbuf, strlen(nbuf));

    int is_del = (row->kind == DROW_DELETE || row->kind == DROW_CHANGE);
    int is_ins = (row->kind == DROW_INSERT || row->kind == DROW_CHANGE);
    int show_sign = side ? is_ins : is_del;
    if (show_sign) {
        const char *sg = side ? "+" : "-";
        uint32_t col = side ? pui_color_ok(th) : pui_color_error(th);
        float sbase = pui_centered_baseline(FONT_MONO_BOLD, 11, mid);
        gfx_draw_text(c, FONT_MONO_BOLD, 11, sign_x, sbase, col, 1.0f, sg, 1, 0.0f);
    }

    float base = pui_centered_baseline(FONT_MONO, 11, mid);
    const DSpan *spans = side ? row->rspans : row->lspans;
    int nspans = side ? row->nrspans : row->nlspans;
    uint32_t span_col = side ? pui_color_ok(th) : pui_color_error(th);

    int cx0 = (int)floorf(text_x);
    int cy0 = (int)floorf(y);
    int cx1 = (int)ceilf(col_x + col_w - 7.0f);
    int cy1 = (int)ceilf(y + DP_ROW_H);
    canvas_set_clip(c, cx0, cy0, cx1, cy1);
    for (int i = 0; i < nspans; i++) {
        int st = spans[i].start, len = spans[i].len;
        if (st < 0) st = 0;
        if (st >= ln->len || len <= 0) continue;
        if (st + len > ln->len) len = ln->len - st;
        float px = gfx_text_width(FONT_MONO, 11, ln->ptr, (size_t)st, 0.0f);
        float pw = gfx_text_width(FONT_MONO, 11, ln->ptr + st, (size_t)len, 0.0f);
        gfx_fill_round_rect(c, text_x + px - 1.0f, y + 1.5f, pw + 2.0f, DP_ROW_H - 3.0f,
                            2.0f, span_col, 0.30f);
    }
    if (ln->len > 0)
        gfx_draw_text(c, FONT_MONO, 11, text_x, base, th->ink, 0.96f, ln->ptr,
                      (size_t)ln->len, 0.0f);
    (void)is_cur;
    canvas_reset_clip(c);
}

static void draw_diff_view(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    if (!s->diff_ready) { draw_welcome(s, ui); return; }
    panel_base(c, th, s->panel);

    /* header: the two sides */
    PuiRect pr = s->panel;
    float half = floorf((pr.w - 1.0f) * 0.5f);
    char ll[DP_PATH_MAX + 32], rl[DP_PATH_MAX + 32];
    side_label(s, 0, ll, sizeof(ll));
    side_label(s, 1, rl, sizeof(rl));
    float hbase = pui_centered_baseline(FONT_SANS_BOLD, 11, pr.y + 17.0f);
    pui_draw_text_tail(c, FONT_SANS_BOLD, 11, pr.x + 12.0f, hbase, half - 24.0f,
                       s->left_dirty ? th->accent : th->ink, 1.0f, ll);
    pui_draw_text_tail(c, FONT_SANS_BOLD, 11, pr.x + half + 12.0f, hbase, pr.w - half - 24.0f,
                       s->right_dirty ? th->accent : th->ink, 1.0f, rl);
    gfx_fill_rect(c, pr.x + 8.0f, pr.y + 32.0f, pr.w - 16.0f, 1.0f, th->border, 0.7f);
    if (!s->view_unified)
        gfx_fill_rect(c, pr.x + half, pr.y + 1.0f, 1.0f, pr.h - 2.0f, th->border, 0.65f);

    PuiRect ta = s->text_area;
    if (s->diff.binary) {
        char t[128], l1[200], l2[200];
        if (s->diff.identical) {
            snprintf(t, sizeof(t), "Binary files are identical");
            snprintf(l1, sizeof(l1), "%zu bytes on each side", s->diff.left.len);
            l2[0] = '\0';
        } else {
            snprintf(t, sizeof(t), "Binary files differ");
            snprintf(l1, sizeof(l1), "First difference at byte %zu", s->diff.first_diff);
            snprintf(l2, sizeof(l2), "Left: %zu bytes \xC2\xB7 Right: %zu bytes",
                     s->diff.left.len, s->diff.right.len);
        }
        draw_message_center(c, th, ta, t, l1, l2[0] ? l2 : NULL, th->ink);
        return;
    }

    int total = s->view_unified ? s->nulines : s->diff.nrows;
    s->rows_total = total;
    int max_scroll = total > s->rows_visible ? total - s->rows_visible : 0;
    if (s->scroll > max_scroll) s->scroll = max_scroll;
    if (s->scroll < 0) s->scroll = 0;
    if (total == 0) {
        draw_message_center(c, th, ta, s->diff.identical ? "Files are identical" : "No lines to show",
                            "(empty files)", NULL, th->ink);
        return;
    }

    const DChunk *curc = (s->cur_chunk >= 0 && s->cur_chunk < s->diff.nchunks)
                         ? &s->diff.chunks[s->cur_chunk] : NULL;

    if (!s->view_unified) {
        float col_w = half;
        float rx = pr.x + half + 1.0f;
        float rw = pr.w - half - 1.0f;
        const float text_off = 58.0f, num_off = 40.0f, sign_off = 46.0f;
        for (int j = 0; j < s->rows_visible; j++) {
            int ri = s->scroll + j;
            if (ri >= s->diff.nrows) break;
            const DRow *row = &s->diff.rows[ri];
            float y = ta.y + (float)j * DP_ROW_H;
            int is_cur = curc && ri >= curc->row_start && ri < curc->row_start + curc->row_count;
            if (is_cur)
                gfx_fill_round_rect(c, pr.x + 3.0f, y + 0.5f, pr.w - 6.0f, DP_ROW_H - 1.0f,
                                    3.0f, th->accent, 0.06f);
            if (row->left_line >= 0) {
                if (row->kind == DROW_DELETE || row->kind == DROW_CHANGE)
                    gfx_fill_round_rect(c, pr.x + 1.5f, y + 0.5f, col_w - 2.5f, DP_ROW_H - 1.0f,
                                        3.0f, pui_color_error(th), 0.10f);
                if (is_cur)
                    gfx_fill_round_rect(c, pr.x + 1.5f, y + 2.0f, 2.5f, DP_ROW_H - 4.0f,
                                        1.25f, th->accent, 0.95f);
            }
            if (row->right_line >= 0) {
                if (row->kind == DROW_INSERT || row->kind == DROW_CHANGE)
                    gfx_fill_round_rect(c, rx + 1.0f, y + 0.5f, rw - 2.0f, DP_ROW_H - 1.0f,
                                        3.0f, pui_color_ok(th), 0.10f);
                if (is_cur)
                    gfx_fill_round_rect(c, pr.x + pr.w - 4.0f, y + 2.0f, 2.5f, DP_ROW_H - 4.0f,
                                        1.25f, th->accent, 0.95f);
            }
            draw_side_row(c, s, th, 0, row, y, pr.x, col_w, pr.x + text_off,
                          pr.x + num_off, pr.x + sign_off, is_cur);
            draw_side_row(c, s, th, 1, row, y, rx, rw, rx + text_off,
                          rx + num_off, rx + sign_off, is_cur);
        }
        gfx_fill_rect(c, pr.x + half, pr.y + 33.0f, 1.0f, pr.h - 34.0f, th->border, 0.55f);
    } else {
        const float text_x = pr.x + 102.0f;
        const float num_l_right = pr.x + 40.0f;
        const float num_r_right = pr.x + 82.0f;
        const float sign_x = pr.x + 88.0f;
        for (int j = 0; j < s->rows_visible; j++) {
            int li = s->scroll + j;
            if (li >= s->nulines) break;
            const DULine *u = &s->ulines[li];
            float y = ta.y + (float)j * DP_ROW_H;
            int is_cur = (u->chunk_index >= 0 && u->chunk_index == s->cur_chunk);
            uint32_t bg = 0;
            if (u->kind == 1) bg = pui_color_error(th);
            else if (u->kind == 2) bg = pui_color_ok(th);
            if (bg)
                gfx_fill_round_rect(c, pr.x + 1.5f, y + 0.5f, pr.w - 3.0f, DP_ROW_H - 1.0f,
                                    3.0f, bg, 0.10f);
            if (is_cur) {
                gfx_fill_round_rect(c, pr.x + 1.5f, y + 0.5f, pr.w - 3.0f, DP_ROW_H - 1.0f,
                                    3.0f, th->accent, 0.055f);
                gfx_fill_round_rect(c, pr.x + 1.5f, y + 2.0f, 2.5f, DP_ROW_H - 4.0f,
                                    1.25f, th->accent, 0.95f);
            }
            char nb[24];
            float mid = y + DP_ROW_H * 0.5f;
            float nbase = pui_centered_baseline(FONT_MONO, 9, mid);
            if (u->left_line >= 0) {
                snprintf(nb, sizeof(nb), "%d", u->left_line + 1);
                pui_draw_text_right(c, FONT_MONO, 9, num_l_right, nbase, th->muted, 0.9f,
                                    0.0f, nb, strlen(nb));
            }
            if (u->right_line >= 0) {
                snprintf(nb, sizeof(nb), "%d", u->right_line + 1);
                pui_draw_text_right(c, FONT_MONO, 9, num_r_right, nbase, th->muted, 0.9f,
                                    0.0f, nb, strlen(nb));
            }
            if (u->kind != 0) {
                const char *sg = u->kind == 1 ? "-" : "+";
                uint32_t col = u->kind == 1 ? pui_color_error(th) : pui_color_ok(th);
                float sbase = pui_centered_baseline(FONT_MONO_BOLD, 11, mid);
                gfx_draw_text(c, FONT_MONO_BOLD, 11, sign_x, sbase, col, 1.0f, sg, 1, 0.0f);
            }
            const DLine *ln = NULL;
            const DSpan *spans = NULL;
            int nspans = 0;
            uint32_t span_col = 0;
            if (u->kind == 2) {
                if (u->right_line >= 0 && u->right_line < s->diff.right.nlines)
                    ln = &s->diff.right.lines[u->right_line];
                if (u->row_index >= 0 && u->row_index < s->diff.nrows) {
                    spans = s->diff.rows[u->row_index].rspans;
                    nspans = s->diff.rows[u->row_index].nrspans;
                }
                span_col = pui_color_ok(th);
            } else {
                if (u->left_line >= 0 && u->left_line < s->diff.left.nlines)
                    ln = &s->diff.left.lines[u->left_line];
                if (u->kind == 1 && u->row_index >= 0 && u->row_index < s->diff.nrows) {
                    spans = s->diff.rows[u->row_index].lspans;
                    nspans = s->diff.rows[u->row_index].nlspans;
                }
                span_col = pui_color_error(th);
            }
            if (!ln) continue;
            float base = pui_centered_baseline(FONT_MONO, 11, mid);
            canvas_set_clip(c, (int)floorf(text_x), (int)floorf(y),
                            (int)ceilf(pr.x + pr.w - 8.0f), (int)ceilf(y + DP_ROW_H));
            for (int i = 0; i < nspans; i++) {
                int st = spans[i].start, len = spans[i].len;
                if (st < 0) st = 0;
                if (st >= ln->len || len <= 0) continue;
                if (st + len > ln->len) len = ln->len - st;
                float px = gfx_text_width(FONT_MONO, 11, ln->ptr, (size_t)st, 0.0f);
                float pw = gfx_text_width(FONT_MONO, 11, ln->ptr + st, (size_t)len, 0.0f);
                gfx_fill_round_rect(c, text_x + px - 1.0f, y + 1.5f, pw + 2.0f,
                                    DP_ROW_H - 3.0f, 2.0f, span_col, 0.30f);
            }
            if (ln->len > 0)
                gfx_draw_text(c, FONT_MONO, 11, text_x, base, th->ink, 0.96f, ln->ptr,
                              (size_t)ln->len, 0.0f);
            canvas_reset_clip(c);
        }
    }

    /* scrollbar */
    if (total > s->rows_visible) {
        float track_x = pr.x + pr.w - 4.0f;
        float track_y = ta.y + 2.0f;
        float track_h = ta.h - 4.0f;
        float thumb_h = track_h * (float)s->rows_visible / (float)total;
        if (thumb_h < 18.0f) thumb_h = 18.0f;
        float frac = max_scroll > 0 ? (float)s->scroll / (float)max_scroll : 0.0f;
        float thumb_y = track_y + (track_h - thumb_h) * frac;
        gfx_fill_round_rect(c, track_x, track_y, 3.0f, track_h, 1.5f, th->border, 0.35f);
        gfx_fill_round_rect(c, track_x, thumb_y, 3.0f, thumb_h, 1.5f, th->accent, 0.75f);
    }
}

static const char *dir_status_label_color(int status) { return ddir_status_label(status); }

static uint32_t status_color(const Theme *th, int status)
{
    switch (status) {
    case DD_CHANGED: return pui_color_warn(th);
    case DD_ONLY_LEFT: return pui_color_error(th);
    case DD_ONLY_RIGHT: return pui_color_ok(th);
    case DD_TYPE: return th->accent;
    default: return th->muted;
    }
}

static void draw_dir_list(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    panel_base(c, th, s->panel);
    PuiRect pr = s->panel;
    float half = floorf((pr.w - 1.0f) * 0.5f);
    float hbase = pui_centered_baseline(FONT_SANS_BOLD, 11, pr.y + 17.0f);
    pui_draw_text_tail(c, FONT_SANS_BOLD, 11, pr.x + 12.0f, hbase, half - 24.0f,
                       th->ink, 1.0f, s->left_dir);
    pui_draw_text_tail(c, FONT_SANS_BOLD, 11, pr.x + half + 12.0f, hbase, pr.w - half - 24.0f,
                       th->ink, 1.0f, s->right_dir);
    gfx_fill_rect(c, pr.x + half, pr.y + 1.0f, 1.0f, 54.0f, th->border, 0.65f);
    gfx_fill_rect(c, pr.x + 8.0f, pr.y + 56.0f, pr.w - 16.0f, 1.0f, th->border, 0.7f);

    float chead = pui_centered_baseline(FONT_SANS_BOLD, 9, pr.y + 45.0f);
    gfx_draw_text(c, FONT_SANS_BOLD, 9, pr.x + 14.0f, chead, th->muted, 1.0f, "Status", 6, 0.12f);
    gfx_draw_text(c, FONT_SANS_BOLD, 9, pr.x + 108.0f, chead, th->muted, 1.0f, "File", 4, 0.12f);

    int total = s->ddir.count;
    int max_scroll = total > s->dir_rows_visible ? total - s->dir_rows_visible : 0;
    if (s->dir_scroll > max_scroll) s->dir_scroll = max_scroll;
    if (s->dir_scroll < 0) s->dir_scroll = 0;
    float list_y = pr.y + 58.0f;
    int hover_row = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && in_rect(ui->mouse_x, ui->mouse_y, pr)) {
        float ly = (float)ui->mouse_y - list_y;
        if (ly >= 0.0f) hover_row = (int)floorf(ly / DP_DIR_ROW_H);
    }
    if (total == 0) {
        draw_message_center(c, th, s->text_area, "Folders are identical",
                            s->ddir.n_same ? "All compared files have the same contents." : "No files found in either folder.",
                            NULL, th->ink);
        return;
    }
    for (int j = 0; j < s->dir_rows_visible; j++) {
        int idx = s->dir_scroll + j;
        if (idx >= total) break;
        const DDEntry *e = &s->ddir.items[idx];
        float y = list_y + (float)j * DP_DIR_ROW_H;
        if (idx == s->dir_sel)
            gfx_fill_round_rect(c, pr.x + 4.0f, y + 1.0f, pr.w - 8.0f, DP_DIR_ROW_H - 2.0f,
                                6.0f, th->accent_soft, 1.0f);
        else if (idx == hover_row)
            gfx_fill_round_rect(c, pr.x + 4.0f, y + 1.0f, pr.w - 8.0f, DP_DIR_ROW_H - 2.0f,
                                6.0f, th->button_hover, 0.65f);
        if (idx == s->dir_sel)
            gfx_fill_round_rect(c, pr.x + 4.0f, y + 5.0f, 2.5f, DP_DIR_ROW_H - 10.0f,
                                1.25f, th->accent, 1.0f);

        uint32_t col = status_color(th, e->status);
        float pw = 80.0f;
        gfx_fill_round_rect(c, pr.x + 12.0f, y + 4.0f, pw, 18.0f, 9.0f, col, 0.16f);
        gfx_stroke_round_rect(c, pr.x + 12.5f, y + 4.5f, pw - 1.0f, 17.0f, 8.5f, 1.0f, col, 0.55f);
        const char *lbl = dir_status_label_color(e->status);
        float lw = gfx_text_width(FONT_SANS_BOLD, 9, lbl, strlen(lbl), 0.02f);
        float lbase = pui_centered_baseline(FONT_SANS_BOLD, 9, y + 13.0f);
        gfx_draw_text(c, FONT_SANS_BOLD, 9, pr.x + 12.0f + (pw - lw) * 0.5f, lbase, col, 1.0f,
                      lbl, strlen(lbl), 0.02f);

        char detail[160];
        detail[0] = '\0';
        if (e->status == DD_CHANGED) {
            char a[32], b[32];
            pc_format_size(e->left_size, a, sizeof(a));
            pc_format_size(e->right_size, b, sizeof(b));
            snprintf(detail, sizeof(detail), "%s \xE2\x86\x92 %s", a, b);
        } else if (e->status == DD_ONLY_LEFT) {
            pc_format_size(e->left_size, detail, sizeof(detail));
        } else if (e->status == DD_ONLY_RIGHT) {
            pc_format_size(e->right_size, detail, sizeof(detail));
        } else if (e->status == DD_TYPE) {
            snprintf(detail, sizeof(detail), "%s / %s",
                     e->left_is_dir ? "folder" : "file",
                     e->right_is_dir ? "folder" : "file");
        }
        float detail_w = detail[0] ? 160.0f : 0.0f;
        float path_max = pr.w - 108.0f - detail_w - 16.0f;
        if (path_max < 40.0f) path_max = 40.0f;
        float mbase = pui_centered_baseline(FONT_MONO, 11, y + 13.0f);
        pui_draw_text_tail(c, FONT_MONO, 11, pr.x + 108.0f, mbase, path_max, th->ink, 0.96f,
                           e->rel);
        if (detail[0]) {
            float dbase = pui_centered_baseline(FONT_MONO, 9, y + 13.0f);
            pui_draw_text_right(c, FONT_MONO, 9, pr.x + pr.w - 12.0f, dbase, th->muted, 0.95f,
                                0.0f, detail, strlen(detail));
        }
    }
    if (total > s->dir_rows_visible) {
        float track_x = pr.x + pr.w - 8.0f;
        float track_y = list_y + 2.0f;
        float track_h = pr.h - 58.0f - 8.0f;
        float thumb_h = track_h * (float)s->dir_rows_visible / (float)total;
        if (thumb_h < 18.0f) thumb_h = 18.0f;
        float frac = max_scroll > 0 ? (float)s->dir_scroll / (float)max_scroll : 0.0f;
        float thumb_y = track_y + (track_h - thumb_h) * frac;
        gfx_fill_round_rect(c, track_x, track_y, 3.0f, track_h, 1.5f, th->border, 0.35f);
        gfx_fill_round_rect(c, track_x, thumb_y, 3.0f, thumb_h, 1.5f, th->accent, 0.75f);
    }
}

void dp_draw(App *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    dp_layout(s, ui);
    Canvas *c = &ui->canvas;
    pui_draw_card(c, ui->th, s->card.x, s->card.y, s->card.w, s->card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    if (s->dir_mode && !s->in_dir_detail && s->ddir_valid) draw_dir_list(s, ui);
    else draw_diff_view(s, ui);
}
