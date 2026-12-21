/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - jsonpretty drawing: toolbar, query bar, tree/source/diff panels
 * and the Inspector with document/summary/selected value details. */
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

static void center_msg(Canvas *c, const Theme *th, PuiRect r, const char *title,
                       const char *l1, const char *l2)
{
    float total = 28.0f + 44.0f;
    float cy = r.y + (r.h - total) * 0.5f + 14.0f;
    if (cy < r.y + 20.0f) cy = r.y + 20.0f;
    float tw = gfx_text_width(FONT_SANS_BOLD, 14, title, strlen(title), 0.0f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 14, r.x + (r.w - tw) * 0.5f, cy, r.w - 20.0f,
                      th->ink, 1.0f, 0.0f, title, strlen(title));
    cy += 26.0f;
    if (l1) {
        float w = gfx_text_width(FONT_SANS, 11, l1, strlen(l1), 0.0f);
        pui_draw_text_fit(c, FONT_SANS, 11, r.x + (r.w - w) * 0.5f, cy, r.w - 24.0f,
                          th->muted, 0.96f, 0.0f, l1, strlen(l1));
        cy += 22.0f;
    }
    if (l2) {
        float w = gfx_text_width(FONT_SANS, 11, l2, strlen(l2), 0.0f);
        pui_draw_text_fit(c, FONT_SANS, 11, r.x + (r.w - w) * 0.5f, cy, r.w - 24.0f,
                          th->muted, 0.96f, 0.0f, l2, strlen(l2));
    }
}

static void draw_button(Canvas *c, PuiApp *ui, PuiRect r, const char *label, int active,
                        uint32_t accent, int font_px)
{
    const Theme *th = ui->th;
    int hover = ui->mouse_inside && !pui_modal_active(ui) && in_rect(ui->mouse_x, ui->mouse_y, r);
    uint32_t fill, border, text;
    if (active) {
        fill = gfx_mix(th->button_bg, accent, th->dark ? 0.24f : 0.15f);
        border = accent;
        text = accent;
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

static void draw_toolbar(JsonApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    JsonLayout *L = &s->L;
    draw_button(c, ui, L->r_tree, "Tree", s->view == JP_VIEW_TREE, th->accent, 10);
    draw_button(c, ui, L->r_source, "Source", s->view == JP_VIEW_SOURCE, th->accent, 10);
    draw_button(c, ui, L->r_diff, "Diff", s->view == JP_VIEW_DIFF, th->accent, 10);
    char ilabel[40];
    snprintf(ilabel, sizeof(ilabel), "Indent: %s",
             s->indent < 0 ? "Tab" : (s->indent == 4 ? "4" : "2"));
    draw_button(c, ui, L->r_indent, ilabel, 0, th->accent, 10);
    float left = L->r_indent.x + L->r_indent.w + 12.0f;
    float right = L->card.x + L->card.w - 12.0f;
    if (right - left >= 100.0f) {
        const char *hint = "Enter runs query \xC2\xB7 Ctrl+C copy \xC2\xB7 Ctrl+D compare";
        float base = pui_centered_baseline(FONT_SANS, 10, L->r_tree.y + 14.0f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static void draw_query(JsonApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    JsonLayout *L = &s->L;
    PuiRect q = L->query_rect;
    gfx_fill_round_rect(c, q.x, q.y, q.w, q.h, 8.0f, th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, q.x + 0.5f, q.y + 0.5f, q.w - 1.0f, q.h - 1.0f, 7.5f,
                          s->query_focus ? 1.5f : 1.0f,
                          s->query_focus ? th->accent : th->button_border,
                          s->query_focus ? 0.95f : 0.9f);
    float base = pui_centered_baseline(FONT_MONO, 10, q.y + q.h * 0.5f);
    float inner_x = q.x + 10.0f;
    float inner_w = q.w - 20.0f;
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(q.x + 3.0f), (int)floorf(q.y + 2.0f),
                    (int)ceilf(q.x + q.w - 3.0f), (int)ceilf(q.y + q.h - 2.0f));
    const char *qtext = s->query;
    size_t qlen = strlen(qtext);
    size_t cur = s->qcursor > qlen ? qlen : s->qcursor;
    if (qlen == 0) {
        const char *ph = "Path query \xE2\x80\xA6  e.g. $.store.book[0].title  (Enter)";
        if (s->view == JP_VIEW_SOURCE)
            ph = "Search formatted source \xE2\x80\xA6  (Enter, case-insensitive)";
        else if (s->view == JP_VIEW_DIFF)
            ph = "Jump to diff path containing \xE2\x80\xA6  (Enter)";
        gfx_draw_text(c, FONT_SANS, 10, inner_x, base, th->muted, 0.85f, ph, strlen(ph), 0.0f);
    } else {
        float pref = gfx_text_width(FONT_MONO, 10, qtext, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 6.0f) off = pref - (inner_w - 6.0f);
        gfx_draw_text(c, FONT_MONO, 10, inner_x - off, base, th->ink, 1.0f, qtext, qlen, 0.0f);
    }
    if (s->query_focus) {
        float pref = gfx_text_width(FONT_MONO, 10, qtext, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 6.0f) off = pref - (inner_w - 6.0f);
        float cx = inner_x + pref - off;
        if (cx < inner_x) cx = inner_x;
        if (cx > q.x + q.w - 8.0f) cx = q.x + q.w - 8.0f;
        gfx_fill_rect(c, cx, q.y + 7.0f, 1.5f, q.h - 14.0f, th->accent, 1.0f);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    draw_button(c, ui, L->r_clear_query, "Clear", 0, th->accent, 9);
}

static void preview_string(const JNode *n, char *out, size_t cap)
{
    size_t pos = 0;
    if (cap == 0) return;
    out[pos++] = '"';
    for (size_t i = 0; i < n->len; i++) {
        unsigned char c = (unsigned char)n->str[i];
        const char *esc = NULL;
        char ubuf[8];
        switch (c) {
        case '"': esc = "\\\""; break;
        case '\\': esc = "\\\\"; break;
        case '\n': esc = "\\n"; break;
        case '\r': esc = "\\r"; break;
        case '\t': esc = "\\t"; break;
        case '\b': esc = "\\b"; break;
        case '\f': esc = "\\f"; break;
        default:
            if (c < 0x20) { snprintf(ubuf, sizeof(ubuf), "\\u%04x", c); esc = ubuf; }
            break;
        }
        size_t el = esc ? strlen(esc) : 1;
        if (pos + el + 6 >= cap) {
            out[pos++] = '.'; out[pos++] = '.'; out[pos++] = '.';
            break;
        }
        if (esc) memcpy(out + pos, esc, el);
        else out[pos] = (char)c;
        pos += el;
    }
    if (pos + 1 < cap) out[pos++] = '"';
    out[pos] = '\0';
}

static void value_preview(const JNode *n, char *out, size_t cap)
{
    if (!n || cap == 0) return;
    switch (n->type) {
    case JSON_NULL: snprintf(out, cap, "null"); break;
    case JSON_BOOL: snprintf(out, cap, "%s", n->bval ? "true" : "false"); break;
    case JSON_NUMBER: snprintf(out, cap, "%.80s", n->raw ? n->raw : "0"); break;
    case JSON_STRING: preview_string(n, out, cap); break;
    case JSON_ARRAY:
        if (n->nkids == 0) snprintf(out, cap, "[]");
        else snprintf(out, cap, "[...] %d item%s", n->nkids, n->nkids == 1 ? "" : "s");
        break;
    default:
        if (n->nkids == 0) snprintf(out, cap, "{}");
        else snprintf(out, cap, "{...} %d key%s", n->nkids, n->nkids == 1 ? "" : "s");
        break;
    }
}

static uint32_t value_color(const Theme *th, const JNode *n)
{
    switch (n->type) {
    case JSON_STRING: return pui_color_ok(th);
    case JSON_NUMBER: return th->accent_bright;
    case JSON_BOOL: return pui_color_warn(th);
    case JSON_NULL: return th->muted;
    default: return th->ink_soft;
    }
}

static int tree_max_in_depth(float body_w)
{
    int maxd = (int)((body_w - 100.0f) / 12.0f);
    if (maxd < 0) maxd = 0;
    return maxd;
}

static void tree_name(const JsonApp *s, int row, char *out, size_t cap)
{
    const JRow *r = &s->rows[row];
    const JNode *n = r->node;
    if (!n->parent) { snprintf(out, cap, "$"); return; }
    if (n->parent->type == JSON_ARRAY) {
        snprintf(out, cap, "[%d]:", n->kid_index);
        return;
    }
    size_t pos = 0;
    for (size_t i = 0; i < n->keylen && pos + 5 < cap; i++) {
        unsigned char c = (unsigned char)n->key[i];
        out[pos++] = (c < 0x20 || c == 0x7f) ? '?' : (char)c;
    }
    if (pos + 4 < cap) { out[pos++] = ':'; }
    out[pos] = '\0';
}

static void draw_tree_panel(JsonApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    JsonLayout *L = &s->L;
    if (!s->doca.root) {
        if (s->patha[0]) {
            center_msg(c, th, L->list_panel, "Invalid JSON", s->erra,
                       "Open another file (Ctrl+O) or pass a valid JSON file.");
        } else {
            center_msg(c, th, L->list_panel, "No JSON file open",
                       "Open a file with Ctrl+O or pass one on the command line.",
                       "Read-only viewer: format, tree inspect, path query and compare.");
        }
        return;
    }
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(L->list_body.x), (int)floorf(L->list_body.y),
                    (int)ceilf(L->list_body.x + L->list_body.w),
                    (int)ceilf(L->list_body.y + L->list_body.h));
    int hover_vi = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && s->drag_mode == JP_DRAG_NONE &&
        (float)ui->mouse_x >= L->list_body.x && (float)ui->mouse_x < L->list_body.x + L->list_body.w &&
        (float)ui->mouse_y >= L->list_body.y && (float)ui->mouse_y < L->list_body.y + L->list_body.h) {
        int row = (int)(((float)ui->mouse_y - L->list_body.y) / L->row_h);
        if (row >= 0 && row < L->visible_rows) {
            hover_vi = s->scroll_row + row;
            if (hover_vi >= s->nrows) hover_vi = -1;
        }
    }
    int maxd = tree_max_in_depth(L->list_body.w);
    for (int j = 0; j < L->visible_rows; j++) {
        int idx = s->scroll_row + j;
        if (idx >= s->nrows) break;
        const JRow *r = &s->rows[idx];
        const JNode *n = r->node;
        float y = L->list_body.y + (float)j * L->row_h;
        int selected = idx == s->sel;
        if (selected)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->accent_soft, 0.9f);
        else if (idx == hover_vi)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->button_hover, 0.35f);
        else if (j & 1)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->card, 0.25f);
        gfx_fill_rect(c, L->list_body.x, y + L->row_h - 1.0f, L->list_body.w, 1.0f, th->border, 0.18f);

        int depth = r->depth;
        if (depth > maxd) depth = maxd;
        float marker_x = L->list_body.x + 4.0f + (float)depth * 12.0f;
        float base = pui_centered_baseline(FONT_MONO, 10, y + L->row_h * 0.5f);
        if (n->nkids > 0) {
            const char *mk = n->expanded ? "v" : ">";
            gfx_draw_text(c, FONT_SANS_BOLD, 9, marker_x, base, th->accent, 1.0f, mk, 1, 0.0f);
        }
        char name[200];
        tree_name(s, idx, name, sizeof(name));
        float name_x = marker_x + 13.0f;
        float avail = L->list_body.x + L->list_body.w - name_x - 6.0f;
        float name_w = gfx_text_width(FONT_MONO, 10, name, strlen(name), 0.0f);
        float name_show = name_w;
        float name_max = avail * 0.45f;
        if (name_show > name_max) name_show = name_max;
        if (name_show < 8.0f) name_show = 8.0f;
        pui_draw_text_fit(c, FONT_MONO, 10, name_x, base, name_show,
                          n->parent ? (selected ? th->ink : th->ink_soft) : th->accent, 1.0f, 0.0f,
                          name, strlen(name));
        char val[160];
        value_preview(n, val, sizeof(val));
        float vx = name_x + name_show + 6.0f;
        float vw = L->list_body.x + L->list_body.w - vx - 6.0f;
        if (!n->parent) vx = name_x + name_w + 8.0f, vw = L->list_body.x + L->list_body.w - vx - 6.0f;
        if (vw > 4.0f)
            pui_draw_text_fit(c, FONT_MONO, 10, vx, base, vw, value_color(th, n), 1.0f, 0.0f,
                              val, strlen(val));
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
}

static void draw_json_line(Canvas *c, const Theme *th, const char *txt, int len, float x,
                           float base, float maxw)
{
    float xend = x + maxw;
    int i = 0;
    while (i < len && x < xend - 1.0f) {
        int st = i;
        uint32_t col = th->ink_soft;
        unsigned char ch = (unsigned char)txt[i];
        if (ch == '"') {
            i++;
            while (i < len) {
                if (txt[i] == '\\' && i + 1 < len) { i += 2; continue; }
                if (txt[i] == '"') { i++; break; }
                i++;
            }
            int j = i;
            while (j < len && (txt[j] == ' ' || txt[j] == '\t')) j++;
            col = (j < len && txt[j] == ':') ? th->accent : pui_color_ok(th);
        } else if (ch == '-' || (ch >= '0' && ch <= '9')) {
            i++;
            while (i < len) {
                unsigned char d = (unsigned char)txt[i];
                if ((d >= '0' && d <= '9') || d == '.' || d == 'e' || d == 'E' || d == '+' || d == '-')
                    i++;
                else break;
            }
            col = th->accent_bright;
        } else if (ch == 't' || ch == 'f' || ch == 'n') {
            i++;
            while (i < len && ((txt[i] >= 'a' && txt[i] <= 'z') || (txt[i] >= 'A' && txt[i] <= 'Z')))
                i++;
            col = pui_color_warn(th);
        } else {
            i++;
            col = th->muted;
        }
        if (i == st) i++;
        size_t tl = (size_t)(i - st);
        float tw = gfx_text_width(FONT_MONO, 9, txt + st, tl, 0.0f);
        if (x + tw > xend) {
            pui_draw_text_fit(c, FONT_MONO, 9, x, base, xend - x, col, 1.0f, 0.0f, txt + st, tl);
            break;
        }
        gfx_draw_text(c, FONT_MONO, 9, x, base, col, 1.0f, txt + st, tl, 0.0f);
        x += tw;
    }
}

static void draw_source_panel(JsonApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    JsonLayout *L = &s->L;
    if (!s->doca.root) {
        if (s->patha[0]) {
            center_msg(c, th, L->list_panel, "Invalid JSON", s->erra,
                       "Open another file (Ctrl+O) or pass a valid JSON file.");
        } else {
            center_msg(c, th, L->list_panel, "No JSON file open",
                       "Open a file with Ctrl+O or pass one on the command line.",
                       "Read-only viewer: format, tree inspect, path query and compare.");
        }
        return;
    }
    if (s->nlines == 0 || !s->source) {
        center_msg(c, th, L->list_panel, "No formatted source",
                   "The formatted document is empty.", "Open another file.");
        return;
    }
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(L->list_body.x), (int)floorf(L->list_body.y),
                    (int)ceilf(L->list_body.x + L->list_body.w),
                    (int)ceilf(L->list_body.y + L->list_body.h));
    for (int j = 0; j < L->visible_rows; j++) {
        int idx = s->scroll_row + j;
        if (idx >= s->nlines) break;
        float y = L->list_body.y + (float)j * L->row_h;
        if (idx == s->src_match_line)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->accent_soft, 0.9f);
        else if (j & 1)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->card, 0.22f);
        float base = pui_centered_baseline(FONT_MONO, 9, y + L->row_h * 0.5f);
        char num[24];
        snprintf(num, sizeof(num), "%d", idx + 1);
        pui_draw_text_right(c, FONT_MONO, 8, L->list_body.x + 34.0f, base, th->muted, 0.9f, 0.0f,
                            num, strlen(num));
        float tx = L->list_body.x + 44.0f;
        float tw = L->list_body.w - 48.0f;
        if (tw > 10.0f) draw_json_line(c, th, s->source + s->line_off[idx], s->line_len[idx], tx, base, tw);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
}

static const char *diff_status_text(int st)
{
    switch (st) {
    case JSON_DIFF_ADDED: return "Added";
    case JSON_DIFF_REMOVED: return "Removed";
    default: return "Changed";
    }
}

static uint32_t diff_status_color(const Theme *th, int st)
{
    if (st == JSON_DIFF_ADDED) return pui_color_ok(th);
    if (st == JSON_DIFF_REMOVED) return pui_color_error(th);
    return pui_color_warn(th);
}

static void draw_diff_header(Canvas *c, const Theme *th, JsonLayout *L)
{
    PuiRect h = L->header_rect;
    gfx_fill_round_rect(c, h.x, h.y, h.w, h.h, 6.0f, th->button_bg, 0.82f);
    float base = pui_centered_baseline(FONT_SANS_BOLD, 9, h.y + h.h * 0.5f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, L->h_status.x + 4.0f, base, L->h_status.w - 8.0f,
                      th->muted, 0.98f, 0.05f, "STATUS", 6);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, L->h_path.x + 4.0f, base, L->h_path.w - 6.0f,
                      th->muted, 0.98f, 0.05f, "PATH", 4);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, L->h_change.x + 4.0f, base, L->h_change.w - 6.0f,
                      th->muted, 0.98f, 0.05f, "CHANGE", 6);
}

static void draw_diff_panel(JsonApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    JsonLayout *L = &s->L;
    if (!s->doca.root) {
        if (s->patha[0]) {
            center_msg(c, th, L->list_panel, "Invalid JSON", s->erra,
                       "Open another file (Ctrl+O) or pass a valid JSON file.");
        } else {
            center_msg(c, th, L->list_panel, "No JSON file open",
                       "Open a file with Ctrl+O or pass one on the command line.",
                       "Read-only viewer: format, tree inspect, path query and compare.");
        }
        return;
    }
    if (!s->have_b) {
        if (s->pathb[0]) {
            center_msg(c, th, L->list_panel, "Cannot compare", s->errb,
                       "Fix the second file and choose Compare (Ctrl+D) again.");
        } else {
            center_msg(c, th, L->list_panel, "No comparison yet",
                       "Open a file, then click Compare (Ctrl+D) or pass two files.",
                       "The diff lists Added / Removed / Changed paths.");
        }
        return;
    }
    if (s->diffs.n == 0) {
        center_msg(c, th, L->list_panel, "No differences",
                   "The two documents are structurally equal.",
                   "Object key order and 1 vs 1.0 numeric values do not count as changes.");
        return;
    }
    if (L->has_header) draw_diff_header(c, th, L);
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(L->list_body.x), (int)floorf(L->list_body.y),
                    (int)ceilf(L->list_body.x + L->list_body.w),
                    (int)ceilf(L->list_body.y + L->list_body.h));
    int hover_vi = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && s->drag_mode == JP_DRAG_NONE &&
        (float)ui->mouse_x >= L->list_body.x && (float)ui->mouse_x < L->list_body.x + L->list_body.w &&
        (float)ui->mouse_y >= L->list_body.y && (float)ui->mouse_y < L->list_body.y + L->list_body.h) {
        int row = (int)(((float)ui->mouse_y - L->list_body.y) / L->row_h);
        if (row >= 0 && row < L->visible_rows) {
            hover_vi = s->scroll_row + row;
            if (hover_vi >= s->diffs.n) hover_vi = -1;
        }
    }
    for (int j = 0; j < L->visible_rows; j++) {
        int idx = s->scroll_row + j;
        if (idx >= s->diffs.n) break;
        const JsonDiff *d = &s->diffs.v[idx];
        float y = L->list_body.y + (float)j * L->row_h;
        int selected = idx == s->dsel;
        if (selected)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->accent_soft, 0.9f);
        else if (idx == hover_vi)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->button_hover, 0.35f);
        else if (j & 1)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->card, 0.25f);
        gfx_fill_rect(c, L->list_body.x, y + L->row_h - 1.0f, L->list_body.w, 1.0f, th->border, 0.18f);

        uint32_t sc = diff_status_color(th, d->status);
        PuiRect pill = { L->list_body.x + 2.0f, y + 4.0f, L->status_w - 8.0f, L->row_h - 8.0f };
        gfx_fill_round_rect(c, pill.x, pill.y, pill.w, pill.h, 5.0f,
                            gfx_mix(th->table_alt, sc, th->dark ? 0.22f : 0.12f), 1.0f);
        gfx_stroke_round_rect(c, pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f, 4.5f,
                              1.0f, sc, 0.55f);
        const char *st = diff_status_text(d->status);
        float base = pui_centered_baseline(FONT_MONO, 9, y + L->row_h * 0.5f);
        float pb = pui_centered_baseline(FONT_SANS_BOLD, 9, y + L->row_h * 0.5f);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 9, pill.x + 4.0f, pb, pill.w - 8.0f, sc, 1.0f, 0.02f,
                          st, strlen(st));
        pui_draw_text_fit(c, FONT_MONO, 9, L->h_path.x + 4.0f, base, L->h_path.w - 6.0f,
                          selected ? th->ink : th->ink_soft, 1.0f, 0.0f,
                          d->path ? d->path : "", strlen(d->path ? d->path : ""));
        char sum[700];
        if (d->status == JSON_DIFF_ADDED)
            snprintf(sum, sizeof(sum), "+ %.600s", d->new_json ? d->new_json : "");
        else if (d->status == JSON_DIFF_REMOVED)
            snprintf(sum, sizeof(sum), "- %.600s", d->old_json ? d->old_json : "");
        else
            snprintf(sum, sizeof(sum), "%.300s \xE2\x86\x92 %.300s",
                     d->old_json ? d->old_json : "", d->new_json ? d->new_json : "");
        pui_draw_text_fit(c, FONT_MONO, 9, L->h_change.x + 4.0f, base, L->h_change.w - 6.0f,
                          th->ink_soft, 1.0f, 0.0f, sum, strlen(sum));
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
}

static void draw_list_panel(JsonApp *s, PuiApp *ui)
{
    JsonLayout *L = &s->L;
    panel_base(&ui->canvas, ui->th, L->list_panel);
    if (s->view == JP_VIEW_TREE) draw_tree_panel(s, ui);
    else if (s->view == JP_VIEW_SOURCE) draw_source_panel(s, ui);
    else draw_diff_panel(s, ui);
    if (L->vscroll_thumb.h > 0.0f) {
        Canvas *c = &ui->canvas;
        const Theme *th = ui->th;
        PuiRect t = L->vscroll_track, h = L->vscroll_thumb;
        gfx_fill_round_rect(c, t.x + 2.0f, t.y, 4.0f, t.h, 2.0f, th->border, 0.25f);
        int hov = in_rect(ui->mouse_x, ui->mouse_y, L->vscroll_track);
        gfx_fill_round_rect(c, h.x, h.y, h.w, h.h, 2.5f, th->accent,
                            (s->drag_mode == JP_DRAG_VSCROLL || hov) ? 0.9f : 0.65f);
    }
}

/* ------------------------------------------------------------------ */
/* Inspector                                                           */
/* ------------------------------------------------------------------ */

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

static int preview_budget(const JNode *n, int *nodes, size_t *bytes)
{
    if (!n) return 1;
    (*nodes)++;
    if (*nodes > 160 || *bytes > 3500) return 0;
    switch (n->type) {
    case JSON_STRING: *bytes += n->len + 2; break;
    case JSON_NUMBER: *bytes += strlen(n->raw ? n->raw : "0"); break;
    case JSON_BOOL: *bytes += 5; break;
    case JSON_NULL: *bytes += 4; break;
    case JSON_ARRAY:
    case JSON_OBJECT:
        for (int i = 0; i < n->nkids; i++) {
            if (n->type == JSON_OBJECT) *bytes += n->kids[i]->keylen + 4;
            if (!preview_budget(n->kids[i], nodes, bytes)) return 0;
        }
        break;
    default: break;
    }
    return 1;
}

static void type_detail(const JNode *n, char *out, size_t cap)
{
    switch (n->type) {
    case JSON_NULL: snprintf(out, cap, "null"); break;
    case JSON_BOOL: snprintf(out, cap, "boolean \xC2\xB7 %s", n->bval ? "true" : "false"); break;
    case JSON_NUMBER: snprintf(out, cap, "number \xC2\xB7 %.100s", n->raw ? n->raw : "0"); break;
    case JSON_STRING:
        snprintf(out, cap, "string \xC2\xB7 %zu byte%s", n->len, n->len == 1 ? "" : "s");
        break;
    case JSON_ARRAY:
        snprintf(out, cap, "array \xC2\xB7 %d item%s", n->nkids, n->nkids == 1 ? "" : "s");
        break;
    default:
        snprintf(out, cap, "object \xC2\xB7 %d key%s", n->nkids, n->nkids == 1 ? "" : "s");
        break;
    }
}

static void draw_inspector(JsonApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.insp_panel;
    panel_base(c, th, p);
    float x = p.x + 14.0f;
    float maxw = p.w - 28.0f;
    float y = p.y + 22.0f;
    float bottom = p.y + p.h - 10.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;

    char line[420];
    y = section_label(c, th, x, y, "DOCUMENT");
    if (s->patha[0]) {
        int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->ink_soft, s->patha, 1.0f);
        y += (float)n * 13.0f + 3.0f;
    }
    if (s->doca.root) {
        snprintf(line, sizeof(line), "%s \xC2\xB7 %d values \xC2\xB7 depth %d",
                 json_type_name(s->doca.root->type), s->doca.node_count, s->doca.max_depth);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
        y += 14.0f;
        snprintf(line, sizeof(line), "%zu bytes \xC2\xB7 %d formatted line%s",
                 s->source_len, s->nlines, s->nlines == 1 ? "" : "s");
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
        y += 14.0f;
        snprintf(line, sizeof(line), "Indent: %s",
                 s->indent < 0 ? "Tab" : (s->indent == 4 ? "4 spaces" : "2 spaces"));
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
    } else if (s->patha[0]) {
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 4, pui_color_error(th),
                             s->erra[0] ? s->erra : "invalid JSON", 1.0f);
        y += (float)n * 13.0f + 4.0f;
    } else {
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                          "No document open", 16);
        y += 15.0f;
    }
    if (s->pathb[0]) {
        int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->ink_soft, s->pathb, 0.96f);
        y += (float)n * 13.0f + 2.0f;
        if (s->docb.root) {
            snprintf(line, sizeof(line), "B: %s \xC2\xB7 %d values", json_type_name(s->docb.root->type),
                     s->docb.node_count);
            pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
            y += 14.0f;
            if (s->have_b && s->doca.root) {
                int na = 0, nr = 0, nch = 0;
                for (int i = 0; i < s->diffs.n; i++) {
                    if (s->diffs.v[i].status == JSON_DIFF_ADDED) na++;
                    else if (s->diffs.v[i].status == JSON_DIFF_REMOVED) nr++;
                    else nch++;
                }
                snprintf(line, sizeof(line), "%d diff%s \xC2\xB7 +%d -%d ~%d%s", s->diffs.n,
                         s->diffs.n == 1 ? "" : "s", na, nr, nch,
                         s->diffs.truncated ? " (truncated)" : "");
                pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
                y += 14.0f;
            }
        } else if (s->errb[0]) {
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, pui_color_error(th),
                                 s->errb, 1.0f);
            y += (float)n * 13.0f + 3.0f;
        }
    }
    y += 4.0f;

    if (s->view == JP_VIEW_TREE && s->sel >= 0 && s->sel < s->nrows) {
        JNode *n = s->rows[s->sel].node;
        PcBuf pathb;
        pc_buf_init(&pathb);
        json_path_of(n, &pathb);
        y = section_label(c, th, x, y, "SELECTED NODE");
        int nlines = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 3, th->ink_soft,
                                  pathb.s ? pathb.s : "$", 1.0f);
        y += (float)nlines * 13.0f + 3.0f;
        pc_buf_free(&pathb);
        char det[180];
        type_detail(n, det, sizeof(det));
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->accent, 0.98f, 0.0f, det, strlen(det));
        y += 16.0f;
        int nodes = 0;
        size_t bytes = 0;
        if (preview_budget(n, &nodes, &bytes)) {
            PcBuf val;
            pc_buf_init(&val);
            json_format(n, &val, s->indent);
            y = section_label(c, th, x, y, "VALUE");
            int left = (int)((bottom - y) / 13.0f);
            if (left > 14) left = 14;
            if (left < 1) left = 1;
            int used = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, left, value_color(th, n),
                                    val.s ? val.s : "", 1.0f);
            y += (float)used * 13.0f + 4.0f;
            pc_buf_free(&val);
        } else {
            pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                              "Value is large; use Copy (Ctrl+C) for compact JSON.", 58);
            y += 16.0f;
        }
    } else if (s->view == JP_VIEW_SOURCE) {
        y = section_label(c, th, x, y, "SOURCE SEARCH");
        if (s->src_match_line >= 0)
            snprintf(line, sizeof(line), "Highlighted line %d (of %d)", s->src_match_line + 1, s->nlines);
        else
            snprintf(line, sizeof(line), "%d formatted line%s", s->nlines, s->nlines == 1 ? "" : "s");
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
        y += 16.0f;
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted,
                             "Type a substring and press Enter to search the formatted source; Esc clears.",
                             0.95f);
        y += (float)n * 13.0f + 4.0f;
    } else if (s->view == JP_VIEW_DIFF && s->have_b && s->dsel >= 0 && s->dsel < s->diffs.n) {
        const JsonDiff *d = &s->diffs.v[s->dsel];
        uint32_t sc = diff_status_color(th, d->status);
        y = section_label(c, th, x, y, "SELECTED DIFF");
        pui_draw_text_fit(c, FONT_SANS_BOLD, 10, x, y, maxw, sc, 1.0f, 0.0f,
                          diff_status_text(d->status), strlen(diff_status_text(d->status)));
        y += 15.0f;
        int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 3, th->ink_soft,
                             d->path ? d->path : "", 1.0f);
        y += (float)n * 13.0f + 6.0f;
        y = section_label(c, th, x, y, "BEFORE (A)");
        if (d->old_json) {
            n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 5, pui_color_error(th), d->old_json, 1.0f);
            y += (float)n * 13.0f + 5.0f;
        } else {
            pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, "(not present)", 13);
            y += 15.0f;
        }
        y = section_label(c, th, x, y, "AFTER (B)");
        if (d->new_json) {
            n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 5, pui_color_ok(th), d->new_json, 1.0f);
            y += (float)n * 13.0f + 5.0f;
        } else {
            pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, "(not present)", 13);
            y += 15.0f;
        }
    } else if (s->view == JP_VIEW_DIFF && s->doca.root && !s->have_b) {
        y = section_label(c, th, x, y, "DIFF");
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, th->muted,
                             "Load a second JSON file with Compare (Ctrl+D) to list Added, Removed and Changed paths.",
                             0.95f);
        y += (float)n * 13.0f + 4.0f;
    }

    static const char *hints[] = {
        "Path bar: $.store.book[0].title or $[\"weird key\"]; Enter selects.",
        "Tree: Enter/Space toggles expand; Right/Left expand/collapse or move.",
        "Source: Enter searches formatted lines (case-insensitive).",
        "Diff: Enter jumps to the first diff whose path contains the query.",
        "Ctrl+C: Tree node compact JSON; Source formatted document; Diff path.",
        "Ctrl+O opens A; Ctrl+D chooses B; the viewer never writes files."
    };
    if (y + 16.0f + 3.0f * 14.0f < bottom) {
        y = section_label(c, th, x, y, "HINTS");
        for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, hints[i], 0.95f);
            y += (float)n * 13.0f + 2.0f;
            if (y > bottom) break;
        }
    }
}

void json_app_draw(JsonApp *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    json_app_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_query(s, ui);
    draw_list_panel(s, ui);
    draw_inspector(s, ui);
}
