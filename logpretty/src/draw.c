/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - logpretty drawing: level chips, filter field, log rows with
 * severity colors/timestamps, header/follow badge, Inspector and empty states. */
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

static uint32_t severity_color(const Theme *th, int cls)
{
    switch (cls) {
    case LOG_CLASS_ERROR: return pui_color_error(th);
    case LOG_CLASS_WARN: return pui_color_warn(th);
    case LOG_CLASS_DEBUG: return th->muted;
    default: return th->ink_soft;
    }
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

static void draw_plain_button(Canvas *c, PuiApp *ui, PuiRect r, const char *label,
                              int enabled, int font_px)
{
    const Theme *th = ui->th;
    int hover = enabled && ui->mouse_inside && !pui_modal_active(ui) &&
                in_rect(ui->mouse_x, ui->mouse_y, r);
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 7.5f,
                        hover ? th->button_hover : th->button_bg, enabled ? 1.0f : 0.55f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 7.0f, 1.0f,
                          th->button_border, enabled ? 0.95f : 0.45f);
    float base = pui_centered_baseline(FONT_SANS_BOLD, font_px, r.y + r.h * 0.5f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, font_px, r.x + 5.0f, base, r.w - 10.0f,
                      enabled ? th->ink : th->muted, enabled ? 1.0f : 0.45f, 0.01f, label,
                      strlen(label));
}

static void draw_chip(Canvas *c, PuiApp *ui, PuiRect r, const char *label, int active,
                      uint32_t color)
{
    const Theme *th = ui->th;
    int hover = ui->mouse_inside && !pui_modal_active(ui) && in_rect(ui->mouse_x, ui->mouse_y, r);
    uint32_t fill, border, text;
    if (active) {
        fill = gfx_mix(th->button_bg, color, th->dark ? 0.24f : 0.15f);
        border = color;
        text = color;
        if (color == th->muted) text = th->ink_soft;
    } else {
        fill = hover ? th->button_hover : th->button_bg;
        border = th->button_border;
        text = hover ? th->ink_soft : th->muted;
    }
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 7.5f, fill, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 7.0f, active ? 1.3f : 1.0f,
                          border, active ? 0.9f : 0.8f);
    float base = pui_centered_baseline(FONT_SANS_BOLD, 10, r.y + r.h * 0.5f);
    float w = gfx_text_width(FONT_SANS_BOLD, 10, label, strlen(label), 0.01f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 10, r.x + (r.w - w) * 0.5f, base, r.w - 6.0f, text,
                      1.0f, 0.01f, label, strlen(label));
}

static void draw_toolbar(LogApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    LogLayout *L = &s->L;
    unsigned m = s->mask;
    draw_chip(c, ui, L->r_all, "All", m == LOG_MASK_ALL, th->accent);
    draw_chip(c, ui, L->r_err, "Err", (m & LOG_MASK_ERROR) != 0, pui_color_error(th));
    draw_chip(c, ui, L->r_warn, "Warn", (m & LOG_MASK_WARN) != 0, pui_color_warn(th));
    draw_chip(c, ui, L->r_info, "Info", (m & LOG_MASK_INFO) != 0, th->accent);
    draw_chip(c, ui, L->r_debug, "Debug", (m & LOG_MASK_DEBUG) != 0, th->muted);
    draw_plain_button(c, ui, L->r_bottom, "Bottom", s->loaded && s->nview > 0, 10);

    float left = L->r_bottom.x + L->r_bottom.w + 12.0f;
    float right = L->card.x + L->card.w - 12.0f;
    if (right - left >= 100.0f) {
        const char *hint = "Wheel/PgUp scrolls \xC2\xB7 Ctrl+C copies selected line \xC2\xB7 Ctrl+P pause";
        float base = pui_centered_baseline(FONT_SANS, 10, L->r_all.y + 14.0f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static void draw_query(LogApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    LogLayout *L = &s->L;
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
        const char *ph = "Filter lines\xE2\x80\xA6  (/ or Ctrl+F)";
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
    draw_plain_button(c, ui, L->r_clear_filter, "Clear", s->query[0] != '\0' || s->query_focus, 9);
}

static void draw_pill(Canvas *c, const Theme *th, float x, float y, float w, float h,
                      const char *text, uint32_t color)
{
    gfx_fill_round_rect(c, x, y, w, h, h * 0.5f, gfx_mix(th->table_alt, color, th->dark ? 0.22f : 0.12f),
                        1.0f);
    gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, h * 0.5f - 0.5f, 1.0f,
                          color, 0.55f);
    float base = pui_centered_baseline(FONT_SANS_BOLD, 9, y + h * 0.5f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, x + 5.0f, base, w - 10.0f, color, 1.0f, 0.03f,
                      text, strlen(text));
}

static void draw_log_panel(LogApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    LogLayout *L = &s->L;
    panel_base(c, th, L->list_panel);

    if (!s->loaded) {
        center_msg(c, th, L->list_panel, "No log file open",
                   "Open a log file with Ctrl+O or pass one on the command line.",
                   "Following tails appended lines; Pause with Ctrl+P.");
        return;
    }

    /* Panel header: path and follow/read badge. */
    PuiRect hd = L->header_rect;
    float hb = pui_centered_baseline(FONT_MONO, 9, hd.y + hd.h * 0.5f);
    float pathx = hd.x + 4.0f;
    float pathw = hd.w - 118.0f;
    if (pathw > 60.0f)
        pui_draw_text_tail(c, FONT_MONO, 9, pathx, hb, pathw, th->ink_soft, 1.0f, s->path);
    uint32_t badge_col;
    const char *badge;
    if (s->follow && s->follow_err[0]) { badge = "READ ERROR"; badge_col = pui_color_error(th); }
    else if (!s->follow) { badge = "PAUSED"; badge_col = pui_color_warn(th); }
    else { badge = "FOLLOWING"; badge_col = pui_color_ok(th); }
    draw_pill(c, th, hd.x + hd.w - 100.0f, hd.y + 4.0f, 100.0f, 18.0f, badge, badge_col);
    gfx_fill_rect(c, L->list_panel.x + 10.0f, L->header_rect.y + L->header_rect.h + 2.0f,
                  L->list_panel.w - 20.0f, 1.0f, th->border, 0.5f);

    if (s->nview == 0) {
        if (s->store.n == 0) {
            char l2[220];
            if (s->follow && s->follow_err[0])
                snprintf(l2, sizeof(l2), "Read error: %.150s", s->follow_err);
            else if (s->follow)
                snprintf(l2, sizeof(l2), "Waiting for new lines\xE2\x80\xA6");
            else
                snprintf(l2, sizeof(l2), "Paused; press Ctrl+P to resume tailing.");
            center_msg(c, th, L->list_panel, "Empty log", "No lines loaded yet.", l2);
        } else {
            center_msg(c, th, L->list_panel, "No lines match",
                       "The level chips or filter hide every loaded line.",
                       "Clear the filter (Esc) or click All to show every level.");
        }
        return;
    }

    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(L->list_body.x), (int)floorf(L->list_body.y),
                    (int)ceilf(L->list_body.x + L->list_body.w),
                    (int)ceilf(L->list_body.y + L->list_body.h));
    int hover_vi = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && s->drag_mode == LOG_DRAG_NONE &&
        (float)ui->mouse_x >= L->list_body.x && (float)ui->mouse_x < L->list_body.x + L->list_body.w &&
        (float)ui->mouse_y >= L->list_body.y && (float)ui->mouse_y < L->list_body.y + L->list_body.h) {
        int row = (int)(((float)ui->mouse_y - L->list_body.y) / L->row_h);
        if (row >= 0 && row < L->visible_rows) {
            hover_vi = s->scroll_row + row;
            if (hover_vi >= s->nview) hover_vi = -1;
        }
    }
    float text_x = L->list_body.x + L->gutter_w + 9.0f;
    float text_w = L->list_body.w - L->gutter_w - 11.0f;
    for (int j = 0; j < L->visible_rows; j++) {
        int vi = s->scroll_row + j;
        if (vi >= s->nview) break;
        float y = L->list_body.y + (float)j * L->row_h;
        int selected = vi == s->sel;
        if (selected)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->accent_soft, 0.9f);
        else if (vi == hover_vi)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->button_hover, 0.35f);
        else if (j & 1)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->card, 0.25f);
        gfx_fill_rect(c, L->list_body.x, y + L->row_h - 1.0f, L->list_body.w, 1.0f, th->border, 0.2f);

        int ri = s->view[vi];
        const char *raw = s->store.lines[ri];
        int cls = log_line_severity(raw);
        uint32_t scol = severity_color(th, cls);
        float base = pui_centered_baseline(FONT_MONO, 10, y + L->row_h * 0.5f);
        char num[24];
        snprintf(num, sizeof(num), "#%d", ri + 1);
        pui_draw_text_right(c, FONT_MONO, 9, L->list_body.x + L->gutter_w - 6.0f, base,
                            selected ? th->ink_soft : th->muted, 0.95f, 0.0f, num, strlen(num));
        gfx_fill_round_rect(c, L->list_body.x + L->gutter_w, y + 4.0f, L->bar_w,
                            L->row_h - 8.0f, 1.5f, scol, 0.9f);

        size_t len = strlen(raw);
        if (len == 0) {
            pui_draw_text_fit(c, FONT_MONO, 10, text_x, base, text_w, th->muted, 0.75f, 0.0f,
                              "\xE2\x80\x94", 3);
        } else {
            size_t ts = log_line_timestamp_len(raw);
            if (ts >= len) ts = 0;
            int drew_ts = 0;
            if (ts > 0 && ts < len) {
                float tw = gfx_text_width(FONT_MONO, 10, raw, ts, 0.0f);
                if (tw < text_w - 48.0f) {
                    gfx_draw_text(c, FONT_MONO, 10, text_x, base, th->muted, 0.95f, raw, ts, 0.0f);
                    pui_draw_text_fit(c, FONT_MONO, 10, text_x + tw + 2.0f, base,
                                      text_w - tw - 2.0f, scol, 1.0f, 0.0f, raw + ts, len - ts);
                    drew_ts = 1;
                }
            }
            if (!drew_ts)
                pui_draw_text_fit(c, FONT_MONO, 10, text_x, base, text_w, scol, 1.0f, 0.0f,
                                  raw, len);
        }
    }
    clip_restore(c, ox0, oy0, ox1, oy1);

    if (L->vscroll_thumb.h > 0.0f) {
        PuiRect t = L->vscroll_track, h = L->vscroll_thumb;
        gfx_fill_round_rect(c, t.x + 2.0f, t.y, 4.0f, t.h, 2.0f, th->border, 0.25f);
        int hov = in_rect(ui->mouse_x, ui->mouse_y, L->vscroll_track);
        gfx_fill_round_rect(c, h.x, h.y, h.w, h.h, 2.5f, th->accent,
                            (s->drag_mode == LOG_DRAG_VSCROLL || hov) ? 0.9f : 0.65f);
    }
}

static float section_label(Canvas *c, const Theme *th, float x, float y, const char *label)
{
    gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, th->muted, 1.0f, label, strlen(label), 0.14f);
    return y + 15.0f;
}

static int draw_wrapped(Canvas *c, FontFace face, int px, float x, float y, float maxw,
                        float lineh, int max_lines, uint32_t color, const char *s)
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
            gfx_draw_text(c, face, px, x, y, color, 1.0f, line_start,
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

static void level_names(unsigned mask, char *out, size_t cap)
{
    out[0] = '\0';
    struct { unsigned bit; const char *name; } names[] = {
        { LOG_MASK_ERROR, "ERR" }, { LOG_MASK_WARN, "WARN" },
        { LOG_MASK_INFO, "INFO" }, { LOG_MASK_DEBUG, "DEBUG" }
    };
    size_t used = 0;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (!(mask & names[i].bit)) continue;
        if (used && used + 1 < cap) { out[used++] = '+'; out[used] = '\0'; }
        size_t nl = strlen(names[i].name);
        if (used + nl >= cap) break;
        memcpy(out + used, names[i].name, nl);
        used += nl;
        out[used] = '\0';
    }
    if (used == 0) snprintf(out, cap, "none");
}

static void draw_inspector(LogApp *s, PuiApp *ui)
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

    char line[420];
    y = section_label(c, th, x, y, "SELECTED LINE");
    int have_sel = s->sel >= 0 && s->sel < s->nview;
    if (have_sel) {
        int ri = s->view[s->sel];
        const char *raw = s->store.lines[ri];
        int cls = log_line_severity(raw);
        uint32_t scol = severity_color(th, cls);
        size_t len = strlen(raw);
        snprintf(line, sizeof(line), "%s \xC2\xB7 #%d \xC2\xB7 %zu bytes",
                 log_class_name(cls), ri + 1, len);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 10, x, y, maxw, scol, 1.0f, 0.0f, line, strlen(line));
        y += 16.0f;
        size_t ts = log_line_timestamp_len(raw);
        if (ts >= len) ts = 0;
        if (ts > 0) {
            char tbuf[96];
            size_t cp = ts < sizeof(tbuf) - 1 ? ts : sizeof(tbuf) - 1;
            memcpy(tbuf, raw, cp);
            tbuf[cp] = '\0';
            snprintf(line, sizeof(line), "Timestamp: %s", tbuf);
            pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.96f, 0.0f, line, strlen(line));
            y += 14.0f;
        } else {
            pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                              "Timestamp: none detected", 24);
            y += 14.0f;
        }
        y += 4.0f;
        if (len == 0) {
            pui_draw_text_fit(c, FONT_MONO, 10, x, y, maxw, th->muted, 0.9f, 0.0f,
                              "(empty line)", 12);
            y += 18.0f;
        } else {
            int maxlines = 10;
            int used = draw_wrapped(c, FONT_MONO, 10, x, y, maxw, 14.0f, maxlines, scol, raw);
            y += (float)used * 14.0f + 3.0f;
            if (used >= maxlines)
                pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.9f, 0.0f,
                                  "\xE2\x80\xA6 Ctrl+C copies the full raw line", 34);
            y += 16.0f;
        }
        y += 4.0f;
    } else {
        pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->ink_soft, 0.96f, 0.0f,
                          s->loaded ? "No line selected" : "No log file open", 22);
        y += 17.0f;
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                          s->loaded ? "Select a visible line to inspect it and copy it."
                                    : "Open a log file to start filtering and tailing.", 44);
        y += 22.0f;
    }

    y = section_label(c, th, x, y, "SUMMARY");
    snprintf(line, sizeof(line), "%d loaded \xC2\xB7 %d shown", s->store.n, s->nview);
    pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
    y += 15.0f;
    snprintf(line, sizeof(line), "%d err \xC2\xB7 %d warn \xC2\xB7 %d info \xC2\xB7 %d debug",
             s->cnt_err, s->cnt_warn, s->cnt_info, s->cnt_debug);
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw,
                      s->cnt_err ? pui_color_error(th) : th->ink_soft, 0.96f, 0.0f,
                      line, strlen(line));
    y += 14.0f;
    char lv[80];
    level_names(s->mask, lv, sizeof(lv));
    snprintf(line, sizeof(line), "Levels: %s", lv);
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.95f, 0.0f, line, strlen(line));
    y += 14.0f;
    if (s->query[0]) snprintf(line, sizeof(line), "Filter: %.90s", s->query);
    else snprintf(line, sizeof(line), "Filter: none");
    pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.96f, line);
    y += 18.0f;

    y = section_label(c, th, x, y, "FILE");
    const char *fpath = s->loaded ? s->path : "no file open";
    int used = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 4,
                            s->loaded ? th->ink_soft : th->muted, fpath);
    y += (float)used * 13.0f + 4.0f;
    if (s->loaded) {
        char sz[32];
        pc_format_size((uint64_t)(s->store.offset > 0 ? s->store.offset : 0), sz, sizeof(sz));
        snprintf(line, sizeof(line), "%s read \xC2\xB7 %s", sz,
                 s->load_all ? "all" : "tail window");
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.95f, 0.0f, line, strlen(line));
        y += 14.0f;
        snprintf(line, sizeof(line), "Tail: %s \xC2\xB7 Follow: %s",
                 s->load_all ? "all" : "last lines",
                 s->follow ? (s->follow_err[0] ? "read error" : "on") : "paused");
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
        y += 14.0f;
        if (s->follow && s->follow_err[0]) {
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, pui_color_error(th),
                                 s->follow_err);
            y += (float)n * 13.0f + 4.0f;
        }
    }
    y += 6.0f;

    static const char *hints[] = {
        "Ctrl+C copies the selected raw line to the clipboard.",
        "/ or Ctrl+F filters lines case-insensitively; Esc clears the filter.",
        "Click Err/Warn/Info/Debug chips to toggle levels; All resets.",
        "Bottom, End or wheel to the end resumes sticky tailing.",
        "Pause/Resume (Ctrl+P) stops or catches up tail polling.",
        "Read errors and rotation are retried; a shrunken file reloads."
    };
    if (y + 16.0f + 4.0f * 15.0f < p.y + p.h - 8.0f) {
        y = section_label(c, th, x, y, "HINTS");
        for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, hints[i]);
            y += (float)n * 13.0f + 2.0f;
            if (y > p.y + p.h - 10.0f) break;
        }
    }
}

void log_app_draw(LogApp *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    log_app_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_query(s, ui);
    draw_log_panel(s, ui);
    draw_inspector(s, ui);
}
