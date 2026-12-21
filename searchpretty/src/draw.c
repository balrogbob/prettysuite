/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - layout and drawing for searchpretty's query bar, results and context preview. */
#include "app.h"
#include "pc.h"

#include <ctype.h>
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

void sp_layout(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    s->L.card = (PuiRect){ cx, cy, cw, ch };

    float ty = cy + 10.0f, th = 28.0f;
    float x = cx + 12.0f;
    x = place_btn(&s->L.r_text, x, ty, th, "Text", 11, 8.0f, 38.0f, 5.0f);
    x = place_btn(&s->L.r_glob, x, ty, th, "Glob", 11, 8.0f, 40.0f, 5.0f);
    x = place_btn(&s->L.r_regex, x, ty, th, "Regex", 11, 8.0f, 44.0f, 8.0f);
    x = place_btn(&s->L.r_case, x, ty, th, "Case", 11, 8.0f, 42.0f, 8.0f);
    x = place_btn(&s->L.r_files, x, ty, th, "Files", 11, 8.0f, 42.0f, 5.0f);
    x = place_btn(&s->L.r_size, x, ty, th, "Size", 11, 8.0f, 40.0f, 5.0f);
    x = place_btn(&s->L.r_date, x, ty, th, "Date", 11, 8.0f, 42.0f, 5.0f);
    x = place_btn(&s->L.r_reset, x, ty, th, "Reset", 11, 8.0f, 44.0f, 5.0f);

    s->L.query_rect = (PuiRect){ cx + 12.0f, cy + 46.0f, cw - 24.0f, 34.0f };

    float top = cy + 88.0f;
    float bottom = cy + ch - 12.0f;
    float ph = bottom - top;
    if (ph < 80.0f) ph = 80.0f;
    float pw = cw >= 1100.0f ? 430.0f : 330.0f;
    float avail = cw - 34.0f;
    if (pw > avail * 0.55f) pw = avail * 0.55f;
    if (pw < 220.0f) pw = 220.0f;
    float rw = avail - pw;
    if (rw < 250.0f) {
        rw = 250.0f;
        pw = avail - rw;
        if (pw < 180.0f) pw = 180.0f;
    }
    s->L.results_panel = (PuiRect){ cx + 12.0f, top, rw, ph };
    s->L.preview_panel = (PuiRect){ s->L.results_panel.x + rw + 10.0f, top, pw, ph };
    s->L.list_y = top + 48.0f;
    float list_h = ph - 48.0f - 6.0f;
    s->L.rows_visible = (int)(list_h / SP_ROW_H);
    if (s->L.rows_visible < 1) s->L.rows_visible = 1;
    s->L.preview_body_y = top + 54.0f;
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
                           uint32_t title_col, const char *l1, const char *l2, const char *l3)
{
    int nlines = (l1 ? 1 : 0) + (l2 ? 1 : 0) + (l3 ? 1 : 0);
    float total = 28.0f + (float)nlines * 22.0f;
    float y = r.y + (r.h - total) * 0.5f;
    if (y < r.y + 10.0f) y = r.y + 10.0f;
    float cy = y + 12.0f;
    centered_fit_text(c, FONT_SANS_BOLD, 14, r, cy, title_col, 1.0f, 0.0f, title);
    cy += 28.0f;
    if (l1) { centered_fit_text(c, FONT_SANS, 11, r, cy, th->muted, 0.96f, 0.0f, l1); cy += 22.0f; }
    if (l2) { centered_fit_text(c, FONT_SANS, 11, r, cy, th->muted, 0.96f, 0.0f, l2); cy += 22.0f; }
    if (l3) { centered_fit_text(c, FONT_SANS, 11, r, cy, th->muted, 0.96f, 0.0f, l3); }
}

static void draw_toolbar(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    int has_filter = s->opt.file_glob[0] != '\0' || s->opt.has_min_size ||
                     s->opt.has_max_size || s->opt.date_kind != SE_DATE_NONE;
    draw_bar_btn(c, ui, s->L.r_text, "Text", s->opt.mode == SE_MODE_TEXT, 1, 11);
    draw_bar_btn(c, ui, s->L.r_glob, "Glob", s->opt.mode == SE_MODE_GLOB, 1, 11);
    draw_bar_btn(c, ui, s->L.r_regex, "Regex", s->opt.mode == SE_MODE_REGEX, 1, 11);
    draw_bar_btn(c, ui, s->L.r_case, "Case", s->opt.case_sensitive, 1, 11);
    draw_bar_btn(c, ui, s->L.r_files, "Files", s->opt.file_glob[0] != '\0', 1, 11);
    draw_bar_btn(c, ui, s->L.r_size, "Size", s->opt.has_min_size || s->opt.has_max_size, 1, 11);
    draw_bar_btn(c, ui, s->L.r_date, "Date", s->opt.date_kind != SE_DATE_NONE, 1, 11);
    draw_bar_btn(c, ui, s->L.r_reset, "Reset", 0, has_filter, 11);

    const char *hint = s->focus == SP_FOCUS_QUERY
        ? "Enter searches \xC2\xB7 Tab / \xE2\x86\x93 results \xC2\xB7 Ctrl+E opens in editpretty"
        : "\xE2\x86\x91\xE2\x86\x93 select \xC2\xB7 Enter opens in editpretty \xC2\xB7 type to refine";
    float left = s->L.r_reset.x + s->L.r_reset.w + 12.0f;
    float right = s->L.card.x + s->L.card.w - 12.0f;
    if (right - left >= 100.0f) {
        float base = pui_centered_baseline(FONT_SANS, 10, s->L.r_reset.y + s->L.r_reset.h * 0.5f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static size_t query_next(const char *s, size_t len, size_t pos)
{
    if (pos >= len) return len;
    int adv = 1;
    pc_utf8_decode(s + pos, len - pos, &adv);
    if (adv < 1) adv = 1;
    if (pos + (size_t)adv > len) adv = (int)(len - pos);
    return pos + (size_t)adv;
}

static void draw_query_bar(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect q = s->L.query_rect;
    int focused = s->focus == SP_FOCUS_QUERY;
    gfx_fill_round_rect(c, q.x, q.y, q.w, q.h, 10.0f, th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, q.x + 0.5f, q.y + 0.5f, q.w - 1.0f, q.h - 1.0f, 9.5f, 1.3f,
                          focused ? th->accent : th->border, focused ? 0.9f : 0.85f);
    float cy = q.y + q.h * 0.5f;
    float ix = q.x + 18.0f, iy = cy - 1.0f;
    uint32_t icon_col = focused ? th->accent : th->muted;
    gfx_fill_circle(c, ix, iy, 5.2f, icon_col, 0.9f);
    gfx_fill_circle(c, ix, iy, 3.6f, th->table_alt, 1.0f);
    gfx_draw_line(c, ix + 3.5f, iy + 3.5f, ix + 8.0f, iy + 8.0f, 1.7f, icon_col, 0.9f);

    float tx = q.x + 38.0f;
    float avail = q.w - 38.0f - 16.0f;
    float base = pui_centered_baseline(FONT_SANS, 13, cy);
    const char *query = s->opt.query;
    size_t len = strlen(query);
    if (!strcmp(query, "")) {
        const char *ph = "Search file contents\xE2\x80\xA6";
        gfx_draw_text(c, FONT_SANS, 13, tx, base, th->muted, 0.72f, ph, strlen(ph), 0.0f);
        if (focused) {
            gfx_fill_round_rect(c, tx - 1.0f, q.y + 8.0f, 2.0f, q.h - 16.0f, 1.0f, th->accent, 0.95f);
        }
        return;
    }
    float total = gfx_text_width(FONT_SANS, 13, query, len, 0.0f);
    float caret_x = tx;
    if (total <= avail) {
        gfx_draw_text(c, FONT_SANS, 13, tx, base, th->ink, 1.0f, query, len, 0.0f);
        float pw = gfx_text_width(FONT_SANS, 13, query, s->qcursor, 0.0f);
        caret_x = tx + pw;
    } else {
        float ellw = gfx_text_width(FONT_SANS, 13, "\xE2\x80\xA6", 3, 0.0f);
        float eff = avail - ellw - 4.0f;
        if (eff < 30.0f) eff = 30.0f;
        size_t start = 0;
        while (start < s->qcursor &&
               gfx_text_width(FONT_SANS, 13, query + start, s->qcursor - start, 0.0f) > eff)
            start = query_next(query, len, start);
        size_t end = start;
        while (end < len) {
            size_t ne = query_next(query, len, end);
            if (gfx_text_width(FONT_SANS, 13, query + start, ne - start, 0.0f) > eff) break;
            end = ne;
        }
        float dx = tx;
        if (start > 0) {
            gfx_draw_text(c, FONT_SANS, 13, dx, base, th->muted, 0.8f, "\xE2\x80\xA6", 3, 0.0f);
            dx += ellw + 3.0f;
        }
        if (end > start)
            gfx_draw_text(c, FONT_SANS, 13, dx, base, th->ink, 1.0f, query + start, end - start, 0.0f);
        float pw = gfx_text_width(FONT_SANS, 13, query + start, s->qcursor - start, 0.0f);
        caret_x = dx + pw;
    }
    if (focused) {
        if (caret_x > q.x + q.w - 12.0f) caret_x = q.x + q.w - 12.0f;
        gfx_fill_round_rect(c, caret_x - 1.0f, q.y + 8.0f, 2.0f, q.h - 16.0f, 1.0f, th->accent, 0.95f);
    }
}

/* Draw UTF-8 text clipped to maxw, with an optional amber highlight over [hl_start, hl_start+hl_len). */
static void draw_highlighted(Canvas *c, FontFace face, int px, float x, float y, float h,
                            float maxw, const char *s, int slen, int hl_start, int hl_len,
                            uint32_t color, uint32_t hl_bg)
{
    if (!s || slen <= 0) return;
    float base = pui_centered_baseline(face, px, y + h * 0.5f);
    float ellw = gfx_text_width(face, px, "\xE2\x80\xA6", 3, 0.0f);
    float x0 = x, used = 0.0f;
    int i = 0;
    while (i < slen) {
        int adv = 1;
        pc_utf8_decode(s + i, (size_t)(slen - i), &adv);
        if (adv < 1) adv = 1;
        if (i + adv > slen) adv = slen - i;
        float w = gfx_text_width(face, px, s + i, (size_t)adv, 0.0f);
        int more = (i + adv < slen);
        if (used + w > maxw - (more ? ellw : 0.0f)) {
            if (used + ellw <= maxw)
                gfx_draw_text(c, face, px, x0 + used, base, color, 0.75f, "\xE2\x80\xA6", 3, 0.0f);
            break;
        }
        int in_hl = hl_start >= 0 && i >= hl_start && i < hl_start + hl_len;
        if (in_hl)
            gfx_fill_round_rect(c, x0 + used - 1.0f, y + 1.0f, w + 2.0f, h - 2.0f, 2.0f, hl_bg, 0.32f);
        gfx_draw_text(c, face, px, x0 + used, base, in_hl ? color : color, 1.0f, s + i, (size_t)adv, 0.0f);
        used += w;
        i += adv;
    }
}

static void ext_label(const char *rel, char *out, size_t cap)
{
    const char *base = strrchr(rel, '/');
    base = base ? base + 1 : rel;
    const char *dot = strrchr(base, '.');
    if (dot && dot[1]) {
        const char *e = dot + 1;
        size_t n = strlen(e);
        if (n > 4) n = 4;
        if (n >= cap) n = cap - 1;
        for (size_t i = 0; i < n; i++) out[i] = (char)toupper((unsigned char)e[i]);
        out[n] = '\0';
    } else {
        snprintf(out, cap, "FILE");
    }
}

static void build_filter_summary(const App *s, char *out, size_t cap)
{
    char a[SE_MAX_FILTER + 16], b[128], c[128];
    if (s->opt.file_glob[0]) snprintf(a, sizeof(a), "files %s", s->opt.file_glob);
    else snprintf(a, sizeof(a), "all files");
    if (s->size_input[0]) snprintf(b, sizeof(b), "size %s", s->size_input);
    else snprintf(b, sizeof(b), "any size");
    if (s->date_input[0]) snprintf(c, sizeof(c), "date %s", s->date_input);
    else snprintf(c, sizeof(c), "any date");
    snprintf(out, cap, "%s \xC2\xB7 %s \xC2\xB7 %s", a, b, c);
}

static void draw_results(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.results_panel;
    panel_base(c, th, p);

    char counts[128] = "";
    uint32_t ccol = th->muted;
    if (s->res.error[0]) {
        snprintf(counts, sizeof(counts), "search error");
        ccol = pui_color_error(th);
    } else if (s->opt.query[0]) {
        snprintf(counts, sizeof(counts), "%d match%s in %d file%s%s",
                 s->res.count, s->res.count == 1 ? "" : "es",
                 s->res.files_matched, s->res.files_matched == 1 ? "" : "s",
                 s->res.truncated ? " \xC2\xB7 partial" : "");
        if (s->res.truncated) ccol = pui_color_warn(th);
    }
    float cw = gfx_text_width(FONT_SANS_BOLD, 10, counts, strlen(counts), 0.02f);
    if (counts[0])
        pui_draw_text_right(c, FONT_SANS_BOLD, 10, p.x + p.w - 14.0f, p.y + 20.0f,
                            ccol, 0.98f, 0.02f, counts, strlen(counts));
    float rootmax = p.w - 28.0f - (counts[0] ? cw + 12.0f : 0.0f);
    if (rootmax < 40.0f) rootmax = 40.0f;
    pui_draw_text_tail(c, FONT_SANS_BOLD, 11, p.x + 14.0f, p.y + 21.0f, rootmax, th->ink, 1.0f, s->root);

    char filt[SE_MAX_FILTER + 320];
    build_filter_summary(s, filt, sizeof(filt));
    int skipped = s->res.files_binary + s->res.files_too_large + s->res.files_error + s->res.symlinks_skipped;
    char skipbuf[64] = "";
    if (skipped > 0) snprintf(skipbuf, sizeof(skipbuf), "skipped %d", skipped);
    float skipw = skipbuf[0] ? gfx_text_width(FONT_SANS, 9, skipbuf, strlen(skipbuf), 0.01f) + 12.0f : 0.0f;
    if (skipbuf[0])
        pui_draw_text_right(c, FONT_SANS, 9, p.x + p.w - 14.0f, p.y + 37.0f, th->muted, 0.95f,
                            0.01f, skipbuf, strlen(skipbuf));
    pui_draw_text_fit(c, FONT_SANS, 9, p.x + 14.0f, p.y + 37.0f, p.w - 28.0f - skipw,
                      th->muted, 0.95f, 0.01f, filt, strlen(filt));
    gfx_fill_rect(c, p.x + 10.0f, p.y + 45.0f, p.w - 20.0f, 1.0f, th->border, 0.55f);

    PuiRect body = { p.x, s->L.list_y - 2.0f, p.w, p.y + p.h - s->L.list_y - 2.0f };
    if (!s->opt.query[0]) {
        center_message(c, th, body, "Search file contents", th->ink,
                       "Type a query above \xE2\x80\x94 results update as you type.",
                       "Text, glob or regex \xC2\xB7 narrow with Files, Size and Date filters.",
                       "Tab moves to results \xC2\xB7 Enter opens in editpretty \xC2\xB7 Ctrl+O folder");
        return;
    }
    if (s->res.error[0]) {
        char line[260];
        snprintf(line, sizeof(line), "%.220s", s->res.error);
        center_message(c, th, body, "Search error", pui_color_error(th),
                       line, "Fix the query or filter; results refresh as you type.", NULL);
        return;
    }
    if (s->res.count == 0) {
        char line[160];
        char qshort[96];
        snprintf(qshort, sizeof(qshort), "%.80s", s->opt.query);
        snprintf(line, sizeof(line), "No matching lines for \"%s\".", qshort);
        center_message(c, th, body, "No matches", th->ink,
                       line, "Try another query, turn Case off, relax filters, or rescan (Ctrl+R).", NULL);
        return;
    }

    if (s->sel < 0) s->sel = 0;
    if (s->sel >= s->res.count) s->sel = s->res.count - 1;
    int maxscroll = s->res.count > s->L.rows_visible ? s->res.count - s->L.rows_visible : 0;
    if (s->scroll > maxscroll) s->scroll = maxscroll;
    if (s->scroll < 0) s->scroll = 0;

    int show_sb = s->res.count > s->L.rows_visible;
    int hover_idx = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && in_rect(ui->mouse_x, ui->mouse_y, p)) {
        int j = (int)(((float)ui->mouse_y - s->L.list_y) / SP_ROW_H);
        int idx = s->scroll + j;
        if (j >= 0 && j < s->L.rows_visible && idx >= 0 && idx < s->res.count) hover_idx = idx;
    }
    for (int j = 0; j < s->L.rows_visible; j++) {
        int idx = s->scroll + j;
        if (idx >= s->res.count) break;
        const SeHit *h = &s->res.hits[idx];
        int selected = (idx == s->sel);
        float rx = p.x + 4.0f;
        float ry = s->L.list_y + (float)j * SP_ROW_H;
        float rw = p.w - 12.0f - (show_sb ? 6.0f : 0.0f);
        float rh = SP_ROW_H - 2.0f;
        if (selected)
            gfx_fill_round_rect(c, rx, ry, rw, rh, 8.0f, th->accent_soft, 1.0f);
        else if (idx == hover_idx)
            gfx_fill_round_rect(c, rx, ry, rw, rh, 8.0f, th->button_hover, 0.55f);
        if (selected)
            gfx_fill_round_rect(c, rx + 4.0f, ry + 7.0f, 3.0f, rh - 14.0f, 1.5f, th->accent, 0.95f);

        float px = rx + 14.0f, py = ry + 6.0f, pw = 38.0f, ph = 18.0f;
        gfx_fill_round_rect(c, px, py, pw, ph, 5.0f, th->card, selected ? 0.95f : 0.8f);
        gfx_stroke_round_rect(c, px + 0.5f, py + 0.5f, pw - 1.0f, ph - 1.0f, 4.5f, 1.0f,
                              selected ? th->accent : th->border, 0.8f);
        char ext[8];
        ext_label(h->rel, ext, sizeof(ext));
        float ew = gfx_text_width(FONT_SANS_BOLD, 8, ext, strlen(ext), 0.05f);
        float eb = pui_centered_baseline(FONT_SANS_BOLD, 8, py + ph * 0.5f);
        if (ew > pw - 6.0f)
            pui_draw_text_fit(c, FONT_SANS_BOLD, 8, px + 3.0f, eb, pw - 6.0f,
                              selected ? th->accent : th->ink_soft, 0.95f, 0.05f, ext, strlen(ext));
        else
            gfx_draw_text(c, FONT_SANS_BOLD, 8, px + (pw - ew) * 0.5f, eb,
                          selected ? th->accent : th->ink_soft, 0.95f, ext, strlen(ext), 0.05f);

        float tx = rx + 62.0f;
        float right = rx + rw - 10.0f;
        char num[24];
        snprintf(num, sizeof(num), ":%d", h->line);
        float nw = gfx_text_width(FONT_MONO_BOLD, 10, num, strlen(num), 0.0f);
        pui_draw_text_right(c, FONT_MONO_BOLD, 10, right, ry + 16.0f, selected ? th->accent : th->muted,
                            0.95f, 0.0f, num, strlen(num));
        float pathmax = right - tx - nw - 6.0f;
        if (pathmax < 20.0f) pathmax = 20.0f;
        pui_draw_text_tail(c, FONT_SANS_BOLD, 11, tx, ry + 16.0f, pathmax, th->ink, 1.0f, h->rel);

        float sx = tx;
        float smax = right - tx;
        float sy = ry + 21.0f, sh = 16.0f;
        if (h->snip_cut_pre) {
            gfx_draw_text(c, FONT_MONO, 10, sx, pui_centered_baseline(FONT_MONO, 10, sy + sh * 0.5f),
                          th->muted, 0.9f, "\xE2\x80\xA6", 3, 0.0f);
            float ew2 = gfx_text_width(FONT_MONO, 10, "\xE2\x80\xA6", 3, 0.0f);
            sx += ew2 + 2.0f;
            smax -= ew2 + 2.0f;
        }
        if (h->snippet_len <= 0 || !h->snippet || !h->snippet[0]) {
            const char *empty = "(empty line)";
            gfx_draw_text(c, FONT_SANS_ITALIC, 9, sx, pui_centered_baseline(FONT_SANS_ITALIC, 9, sy + sh * 0.5f),
                          th->muted, 0.9f, empty, strlen(empty), 0.0f);
        } else if (smax > 4.0f) {
            draw_highlighted(c, FONT_MONO, 10, sx, sy, sh, smax, h->snippet, h->snippet_len,
                             h->snip_match_start, h->snip_match_len,
                             selected ? th->ink_soft : th->ink_soft, pui_color_warn(th));
        }
    }
    if (show_sb) {
        float track_x = p.x + p.w - 7.0f;
        float track_y = s->L.list_y + 2.0f;
        float track_h = p.h - 48.0f - 12.0f;
        float thumb_h = track_h * (float)s->L.rows_visible / (float)s->res.count;
        if (thumb_h < 20.0f) thumb_h = 20.0f;
        float frac = maxscroll > 0 ? (float)s->scroll / (float)maxscroll : 0.0f;
        float thumb_y = track_y + (track_h - thumb_h) * frac;
        gfx_fill_round_rect(c, track_x, track_y, 3.0f, track_h, 1.5f, th->border, 0.35f);
        gfx_fill_round_rect(c, track_x, thumb_y, 3.0f, thumb_h, 1.5f, th->accent, 0.75f);
    }
}

static void draw_preview(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.preview_panel;
    panel_base(c, th, p);

    const SeHit *hit = (s->sel >= 0 && s->sel < s->res.count) ? &s->res.hits[s->sel] : NULL;
    gfx_draw_text(c, FONT_SANS_BOLD, 9, p.x + 14.0f, p.y + 20.0f, th->muted, 1.0f, "PREVIEW", 7, 0.14f);
    if (hit) {
        char lb[32];
        snprintf(lb, sizeof(lb), "line %d", hit->line);
        pui_draw_text_right(c, FONT_SANS_BOLD, 10, p.x + p.w - 14.0f, p.y + 20.0f,
                            th->accent, 0.98f, 0.02f, lb, strlen(lb));
        pui_draw_text_tail(c, FONT_SANS_BOLD, 11, p.x + 14.0f, p.y + 38.0f, p.w - 28.0f,
                           th->ink, 1.0f, hit->rel);
    } else {
        gfx_draw_text(c, FONT_SANS_BOLD, 11, p.x + 14.0f, p.y + 38.0f, th->muted, 0.95f,
                      "No match selected", 17, 0.0f);
    }
    gfx_fill_rect(c, p.x + 10.0f, p.y + 46.0f, p.w - 20.0f, 1.0f, th->border, 0.55f);

    PuiRect body = { p.x, s->L.preview_body_y - 4.0f, p.w, p.y + p.h - s->L.preview_body_y };
    if (!s->opt.query[0]) {
        center_message(c, th, body, "Context preview", th->ink,
                       "Select a match to see surrounding lines here.",
                       "Type a query above to start searching.", NULL);
        return;
    }
    if (s->res.error[0]) {
        center_message(c, th, body, "Preview unavailable", pui_color_error(th),
                       "Fix the query to preview matches.", NULL, NULL);
        return;
    }
    if (!hit) {
        center_message(c, th, body, "No preview", th->ink,
                       "No matching line is selected.", "Try another query or relax the filters.", NULL);
        return;
    }
    if (s->preview_state < 0) {
        center_message(c, th, body, "Cannot preview file", pui_color_error(th),
                       s->preview_error[0] ? s->preview_error : "The file could not be read.",
                       "The file may have changed; press Ctrl+R to rescan.", NULL);
        return;
    }
    if (s->preview_state == 0) {
        center_message(c, th, body, "No preview", th->ink,
                       "The matched line is no longer available.", "Press Ctrl+R to rescan.", NULL);
        return;
    }

    float body_top = s->L.preview_body_y;
    float text_x = p.x + 68.0f;
    float text_r = p.x + p.w - 14.0f;
    float maxw = text_r - text_x;
    for (int i = 0; i < s->npv; i++) {
        const SpPvLine *pl = &s->pv[i];
        float ly = body_top + (float)i * SP_PV_LINE_H;
        if (ly + SP_PV_LINE_H > p.y + p.h - 8.0f) break;
        int target = pl->match_start >= 0;
        if (target) {
            gfx_fill_round_rect(c, p.x + 6.0f, ly - 1.0f, p.w - 12.0f, SP_PV_LINE_H + 2.0f,
                                4.5f, th->accent_soft, 0.85f);
            gfx_fill_round_rect(c, p.x + 8.0f, ly + 2.0f, 3.0f, SP_PV_LINE_H - 4.0f,
                                1.5f, th->accent, 0.95f);
        }
        char nb[24];
        snprintf(nb, sizeof(nb), "%d", pl->lineno);
        float base = pui_centered_baseline(FONT_MONO, 9, ly + SP_PV_LINE_H * 0.5f);
        pui_draw_text_right(c, FONT_MONO, 9, p.x + 56.0f, base,
                            target ? th->accent : th->muted, 0.95f, 0.0f, nb, strlen(nb));
        float sx = text_x;
        float smax = maxw;
        if (pl->cut_pre) {
            gfx_draw_text(c, FONT_MONO, 10, sx, pui_centered_baseline(FONT_MONO, 10, ly + SP_PV_LINE_H * 0.5f),
                          th->muted, 0.9f, "\xE2\x80\xA6", 3, 0.0f);
            float ew = gfx_text_width(FONT_MONO, 10, "\xE2\x80\xA6", 3, 0.0f);
            sx += ew + 2.0f;
            smax -= ew + 2.0f;
        }
        if (pl->text && smax > 4.0f) {
            draw_highlighted(c, FONT_MONO, 10, sx, ly, SP_PV_LINE_H, smax,
                             pl->text, (int)strlen(pl->text),
                             target ? pl->match_start : -1, target ? pl->match_len : 0,
                             target ? th->ink : th->ink_soft, pui_color_warn(th));
        }
    }

    float dy = body_top + (float)s->npv * SP_PV_LINE_H + 12.0f;
    if (dy + 40.0f < p.y + p.h - 6.0f) {
        gfx_fill_rect(c, p.x + 10.0f, dy, p.w - 20.0f, 1.0f, th->border, 0.55f);
        dy += 14.0f;
        gfx_draw_text(c, FONT_SANS_BOLD, 9, p.x + 14.0f, dy, th->muted, 1.0f, "MATCH", 5, 0.14f);
        dy += 15.0f;
        char line[200];
        snprintf(line, sizeof(line), "line %d \xC2\xB7 byte %d \xC2\xB7 %d byte%s",
                 hit->line, hit->match_off, hit->match_len, hit->match_len == 1 ? "" : "s");
        pui_draw_text_fit(c, FONT_MONO, 9, p.x + 14.0f, dy, p.w - 28.0f, th->ink_soft, 0.95f,
                          0.0f, line, strlen(line));
    }
}

void sp_draw(App *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    sp_layout(s, ui);
    Canvas *c = &ui->canvas;
    pui_draw_card(c, ui->th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_query_bar(s, ui);
    draw_results(s, ui);
    draw_preview(s, ui);
}
