/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - datepretty drawing: toolbar, calendar grid, Date Math result and
 * history, stopwatch/laps and the view-specific Inspector. */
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

static void draw_toolbar(DpApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    DpLayout *L = &s->L;
    draw_button(c, ui, L->r_cal, "Calendar", s->view == DP_VIEW_CAL, 10);
    draw_button(c, ui, L->r_math, "Date Math", s->view == DP_VIEW_MATH, 10);
    draw_button(c, ui, L->r_timer, "Timer", s->view == DP_VIEW_TIMER, 10);
    const char *hint = "1/2/3 views \xC2\xB7 Ctrl+G today \xC2\xB7 Ctrl+C copy";
    if (s->view == DP_VIEW_CAL)
        hint = "Arrows move day/week \xC2\xB7 PgUp/PgDn month \xC2\xB7 Shift+Pg year \xC2\xB7 Home today";
    else if (s->view == DP_VIEW_MATH)
        hint = "Enter evaluates \xC2\xB7 Up/Down history \xC2\xB7 1/2/3 views";
    else
        hint = "Space start/pause \xC2\xB7 L lap \xC2\xB7 R reset \xC2\xB7 1/2/3 views";
    float left = L->r_timer.x + L->r_timer.w + 12.0f;
    float right = L->card.x + L->card.w - 12.0f;
    if (right - left >= 100.0f) {
        float base = pui_centered_baseline(FONT_SANS, 10, L->r_cal.y + 14.0f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

/* ------------------------------------------------------------------ */
/* Calendar                                                            */
/* ------------------------------------------------------------------ */

static void draw_calendar_panel(DpApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    DpLayout *L = &s->L;
    PuiRect p = L->main_panel;
    panel_base(c, th, p);
    draw_button(c, ui, L->cal_prev, "<", 0, 12);
    draw_button(c, ui, L->cal_next, ">", 0, 12);
    char title[80];
    snprintf(title, sizeof(title), "%s %d", dp_month_name(s->sel.m), s->sel.y);
    float tw = gfx_text_width(FONT_SANS_BOLD, 15, title, strlen(title), 0.01f);
    float base = pui_centered_baseline(FONT_SANS_BOLD, 15, L->cal_prev.y + 14.0f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 15, p.x + (p.w - tw) * 0.5f, base, p.w - 100.0f,
                      th->ink, 1.0f, 0.01f, title, strlen(title));

    float head_base = L->cal_grid.y - 9.0f;
    pui_draw_text_right(c, FONT_SANS_BOLD, 8, L->cal_grid.x - 7.0f, head_base, th->muted, 0.9f,
                        0.04f, "WK", 2);
    for (int col = 0; col < 7; col++) {
        const char *wd = dp_weekday_short(col);
        float ww = gfx_text_width(FONT_SANS_BOLD, 9, wd, strlen(wd), 0.06f);
        float cx = L->cal_grid.x + (float)col * L->cal_cell_w + (L->cal_cell_w - ww) * 0.5f;
        gfx_draw_text(c, FONT_SANS_BOLD, 9, cx, head_base, th->muted, 0.95f, wd, strlen(wd), 0.06f);
    }
    gfx_fill_rect(c, p.x + 12.0f, L->cal_grid.y - 4.0f, p.w - 24.0f, 1.0f, th->border, 0.6f);

    int wd_first = date_weekday(s->sel.y, s->sel.m, 1);
    int64_t first = date_days_from_civil(s->sel.y, s->sel.m, 1);
    int64_t grid_start = first - wd_first;
    int64_t today_z = date_days_from_civil(s->today.y, s->today.m, s->today.d);
    int64_t sel_z = date_days_from_civil(s->sel.y, s->sel.m, s->sel.d);
    int hov_col = -1, hov_row = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && in_rect(ui->mouse_x, ui->mouse_y, L->cal_grid)) {
        hov_col = (int)(((float)ui->mouse_x - L->cal_grid.x) / L->cal_cell_w);
        hov_row = (int)(((float)ui->mouse_y - L->cal_grid.y) / L->cal_cell_h);
        if (hov_col < 0 || hov_col > 6 || hov_row < 0 || hov_row > 5) { hov_col = -1; hov_row = -1; }
    }
    for (int row = 0; row < 6; row++) {
        int64_t row_start = grid_start + (int64_t)row * 7;
        int wy, wm, wdd;
        date_civil_from_days(row_start, &wy, &wm, &wdd);
        int iy = 0;
        int iw = date_iso_week(wy, wm, wdd, &iy);
        float row_center = L->cal_grid.y + ((float)row + 0.5f) * L->cal_cell_h;
        char wkbuf[16];
        snprintf(wkbuf, sizeof(wkbuf), "%d", iw);
        float wb = pui_centered_baseline(FONT_MONO, 8, row_center);
        pui_draw_text_right(c, FONT_MONO, 8, L->cal_grid.x - 7.0f, wb, th->muted, 0.85f, 0.0f,
                            wkbuf, strlen(wkbuf));
        for (int col = 0; col < 7; col++) {
            int64_t z = row_start + col;
            int y, m, d;
            date_civil_from_days(z, &y, &m, &d);
            float x = L->cal_grid.x + (float)col * L->cal_cell_w;
            float ytop = L->cal_grid.y + (float)row * L->cal_cell_h;
            PuiRect cell = { x + 3.0f, ytop + 2.0f, L->cal_cell_w - 6.0f, L->cal_cell_h - 4.0f };
            if (cell.w < 4.0f || cell.h < 4.0f) continue;
            int in_month = (m == s->sel.m && y == s->sel.y);
            int is_today = (z == today_z);
            int is_sel = (z == sel_z);
            uint32_t fill = 0;
            int has_fill = 0;
            if (is_sel) { fill = th->accent_soft; has_fill = 1; }
            else if (col == hov_col && row == hov_row) { fill = th->button_hover; has_fill = 1; }
            if (has_fill) gfx_fill_round_rect(c, cell.x, cell.y, cell.w, cell.h, 6.0f, fill, 1.0f);
            if (is_sel)
                gfx_stroke_round_rect(c, cell.x + 0.5f, cell.y + 0.5f, cell.w - 1.0f, cell.h - 1.0f,
                                      5.5f, 1.4f, th->accent, 0.9f);
            else if (is_today)
                gfx_stroke_round_rect(c, cell.x + 0.5f, cell.y + 0.5f, cell.w - 1.0f, cell.h - 1.0f,
                                      5.5f, 1.2f, th->accent, 0.7f);
            char num[8];
            snprintf(num, sizeof(num), "%d", d);
            float nx = x + (L->cal_cell_w - gfx_text_width(FONT_MONO, 11, num, strlen(num), 0.0f)) * 0.5f;
            float nb = pui_centered_baseline(FONT_MONO, 11, ytop + L->cal_cell_h * 0.5f);
            uint32_t nc = is_sel ? th->accent : (is_today ? th->accent : (in_month ? th->ink : th->muted));
            float na = in_month ? 1.0f : 0.62f;
            if (is_sel || is_today) {
                pui_draw_text_fit(c, FONT_MONO, 11, nx, nb, L->cal_cell_w - 8.0f, nc, 1.0f, 0.0f,
                                  num, strlen(num));
            } else {
                pui_draw_text_fit(c, FONT_MONO, 11, nx, nb, L->cal_cell_w - 8.0f, nc, na, 0.0f,
                                  num, strlen(num));
            }
            if (is_today && cell.h > 34.0f) {
                float dotw = 4.0f;
                gfx_fill_round_rect(c, x + (L->cal_cell_w - dotw) * 0.5f,
                                    ytop + L->cal_cell_h - 10.0f, dotw, dotw, 2.0f, th->accent, 0.9f);
            }
        }
    }
}

static void draw_calendar_inspector(DpApp *s, PuiApp *ui)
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

    char line[360], buf[80];
    y = section_label(c, th, x, y, "NOW (UTC)");
    int ny, nm, nd, nh, nmi, ns;
    date_civil_from_instant(s->now_utc, 0, &ny, &nm, &nd, &nh, &nmi, &ns);
    date_format_instant(s->now_utc, 0, buf, sizeof(buf));
    pui_draw_text_fit(c, FONT_MONO, 10, x, y, maxw, th->ink, 1.0f, 0.0f, buf, strlen(buf));
    y += 16.0f;
    snprintf(line, sizeof(line), "%s \xC2\xB7 Epoch %lld", dp_weekday_name(date_weekday(ny, nm, nd)),
             (long long)s->now_utc);
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
    y += 18.0f;

    y = section_label(c, th, x, y, "SELECTED DATE");
    date_format(&s->sel, buf, sizeof(buf));
    gfx_draw_text(c, FONT_MONO_BOLD, 17, x, y + 4.0f, th->ink, 1.0f, buf, strlen(buf), 0.0f);
    y += 28.0f;
    int wd = date_weekday(s->sel.y, s->sel.m, s->sel.d);
    snprintf(line, sizeof(line), "%s", dp_weekday_name(wd));
    pui_draw_text_fit(c, FONT_SANS_BOLD, 10, x, y, maxw, th->accent, 1.0f, 0.02f, line, strlen(line));
    y += 17.0f;

    int doy = date_day_of_year(s->sel.y, s->sel.m, s->sel.d);
    int year_days = date_is_leap(s->sel.y) ? 366 : 365;
    snprintf(line, sizeof(line), "Day %d of %d \xC2\xB7 Quarter %d", doy, year_days,
             date_quarter(s->sel.m));
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
    y += 15.0f;
    int iso_y = 0;
    int iw = date_iso_week(s->sel.y, s->sel.m, s->sel.d, &iso_y);
    snprintf(line, sizeof(line), "ISO week %04d-W%02d-%d", iso_y, iw, wd + 1);
    pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
    y += 15.0f;
    snprintf(line, sizeof(line), "%s year \xC2\xB7 %d days this month",
             date_is_leap(s->sel.y) ? "Leap" : "Non-leap", date_dim(s->sel.y, s->sel.m));
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
    y += 15.0f;
    int64_t epoch = date_days_from_civil(s->sel.y, s->sel.m, s->sel.d) * 86400;
    snprintf(line, sizeof(line), "00:00 UTC epoch: %lld", (long long)epoch);
    pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
    y += 16.0f;
    int64_t diff = date_days_from_civil(s->sel.y, s->sel.m, s->sel.d) -
                   date_days_from_civil(s->today.y, s->today.m, s->today.d);
    if (diff == 0) snprintf(line, sizeof(line), "Today (UTC)");
    else if (diff > 0) snprintf(line, sizeof(line), "%lld day%s from today", (long long)diff, diff == 1 ? "" : "s");
    else snprintf(line, sizeof(line), "%lld day%s before today", (long long)-diff, diff == -1 ? "" : "s");
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, x, y, maxw, th->accent, 0.98f, 0.0f, line, strlen(line));
    y += 20.0f;

    if (y + 50.0f < bottom) {
        y = section_label(c, th, x, y, "MONTH");
        int first_wd = date_weekday(s->sel.y, s->sel.m, 1);
        snprintf(line, sizeof(line), "%s %d starts on %s, ends on %s", dp_month_name(s->sel.m),
                 s->sel.y, dp_weekday_name(first_wd),
                 dp_weekday_name(date_weekday(s->sel.y, s->sel.m, date_dim(s->sel.y, s->sel.m))));
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, line, 0.95f);
        y += (float)n * 13.0f + 8.0f;
    }
    static const char *hints[] = {
        "Arrows move a day or week; PgUp/PgDn change month; Shift+PgUp/PgDn year.",
        "Home or Today jumps back to today (UTC); End picks the month's last day.",
        "Click a day cell or the < > arrows; the wheel changes month.",
        "All dates are UTC. Fixed offsets are available in Date Math."
    };
    if (y + 16.0f + 14.0f < bottom) {
        y = section_label(c, th, x, y, "HINTS");
        for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, hints[i], 0.95f);
            y += (float)n * 13.0f + 2.0f;
            if (y > bottom) break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Date Math                                                           */
/* ------------------------------------------------------------------ */

static void math_detail_lines(const DateResult *r, char *l1, size_t c1, char *l2, size_t c2)
{
    l1[0] = l2[0] = '\0';
    if (r->kind == DATE_RES_INSTANT) {
        int y, m, d, hh, mi, ss;
        date_civil_from_instant(r->sec, r->offset_min, &y, &m, &d, &hh, &mi, &ss);
        int wd = date_weekday(y, m, d);
        int doy = date_day_of_year(y, m, d);
        int yd = date_is_leap(y) ? 366 : 365;
        int iy = 0;
        int iw = date_iso_week(y, m, d, &iy);
        snprintf(l1, c1, "Weekday: %s \xC2\xB7 Day %d of %d \xC2\xB7 ISO %04d-W%02d-%d",
                 dp_weekday_name(wd), doy, yd, iy, iw, wd + 1);
        if (r->offset_min != 0) {
            char utcbuf[64];
            date_format_instant(r->sec, 0, utcbuf, sizeof(utcbuf));
            snprintf(l2, c2, "UTC: %s \xC2\xB7 Epoch: %lld", utcbuf, (long long)r->sec);
        } else {
            snprintf(l2, c2, "Epoch: %lld \xC2\xB7 Quarter %d \xC2\xB7 %s year",
                     (long long)r->sec, date_quarter(m), date_is_leap(y) ? "leap" : "non-leap");
        }
    } else {
        int neg = r->diff_sec < 0;
        uint64_t mag = neg ? (uint64_t)(-(r->diff_sec + 1)) + 1u : (uint64_t)r->diff_sec;
        uint64_t days = mag / 86400u;
        uint64_t rem = mag % 86400u;
        unsigned hh = (unsigned)(rem / 3600u), mm = (unsigned)((rem % 3600u) / 60u),
                 ss = (unsigned)(rem % 60u);
        if (mag == 0)
            snprintf(l1, c1, "The two instants are identical.");
        else
            snprintf(l1, c1, "Magnitude: %llu day%s, %02u hours, %02u minutes, %02u seconds",
                     (unsigned long long)days, days == 1 ? "" : "s", hh, mm, ss);
        uint64_t weeks = days / 7u, wd = days % 7u;
        snprintf(l2, c2, "Weeks: %llu week%s %llu day%s \xC2\xB7 Signed seconds: %lld",
                 (unsigned long long)weeks, weeks == 1 ? "" : "s", (unsigned long long)wd,
                 wd == 1 ? "" : "s", (long long)r->diff_sec);
    }
}

static void draw_math_input(DpApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    DpLayout *L = &s->L;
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
        const char *ph = "Date expression \xE2\x80\xA6  e.g. 2026-01-31 + 1 month  \xC2\xB7  today to 2026-12-31  (Enter)";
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

static void draw_math_panel(DpApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    DpLayout *L = &s->L;
    PuiRect p = L->main_panel;
    panel_base(c, th, p);
    PuiRect r = L->math_result;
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
                          "Expression error", 16);
        y += 20.0f;
        int n = draw_wrapped(c, FONT_MONO, 10, x, y, maxw, 15.0f, 3, pui_color_error(th),
                             s->err[0] ? s->err : "invalid expression", 1.0f);
        (void)n;
    } else if (s->nhist <= 0 || s->sel_hist < 0 || s->sel_hist >= s->nhist ||
               !s->hist[s->sel_hist].expr) {
        pui_draw_text_fit(c, FONT_SANS_BOLD, 12, x, y, maxw, th->ink, 1.0f, 0.0f,
                          "No expression yet", 16);
        y += 21.0f;
        int n = draw_wrapped(c, FONT_SANS, 10, x, y, maxw, 15.0f, 2, th->muted,
                             "Type a date or expression above and press Enter, or click Evaluate. "
                             "Examples: 2026-01-31 + 1 month, today to 2026-12-31, now - 90 minutes.",
                             0.95f);
        (void)n;
    } else {
        const DpHist *h = &s->hist[s->sel_hist];
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.95f, 0.0f, h->expr, strlen(h->expr));
        y += 10.0f;
        char prim[100];
        if (h->res.kind == DATE_RES_INSTANT)
            date_format_instant(h->res.sec, h->res.offset_min, prim, sizeof(prim));
        else
            date_format_duration(h->res.diff_sec, prim, sizeof(prim));
        y += 18.0f;
        pui_draw_text_fit(c, FONT_MONO_BOLD, 15, x, y, maxw, th->accent, 1.0f, 0.0f, prim, strlen(prim));
        y += 23.0f;
        char l1[260], l2[260];
        math_detail_lines(&h->res, l1, sizeof(l1), l2, sizeof(l2));
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, l1, strlen(l1));
        y += 15.0f;
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, l2, strlen(l2));
    }

    /* History */
    PuiRect hh = L->math_hist_header;
    gfx_draw_text(c, FONT_SANS_BOLD, 9, hh.x, hh.y + 14.0f, th->muted, 1.0f, "HISTORY", 7, 0.14f);
    char cnt[48];
    snprintf(cnt, sizeof(cnt), "%d of %d", s->nhist, DP_HIST_MAX);
    pui_draw_text_right(c, FONT_SANS, 9, hh.x + hh.w, hh.y + 14.0f, th->muted, 0.9f, 0.0f,
                        cnt, strlen(cnt));
    gfx_fill_rect(c, p.x + 12.0f, hh.y + 18.0f, p.w - 24.0f, 1.0f, th->border, 0.5f);

    if (s->nhist == 0) {
        pui_draw_text_fit(c, FONT_SANS, 10, p.x + 16.0f, hh.y + 48.0f, p.w - 32.0f, th->muted, 0.95f,
                          0.0f, "Evaluated expressions appear here.", 33);
        return;
    }
    PuiRect body = L->math_hist_body;
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(body.x), (int)floorf(body.y), (int)ceilf(body.x + body.w),
                    (int)ceilf(body.y + body.h));
    for (int j = 0; j < L->math_vis_rows; j++) {
        int idx = s->hist_scroll + j;
        if (idx >= s->nhist) break;
        const DpHist *e = &s->hist[idx];
        float yrow = body.y + (float)j * L->hist_row_h;
        int selected = idx == s->sel_hist;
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
        pui_draw_text_fit(c, FONT_MONO, 9, body.x + 6.0f, base, ew - 10.0f,
                          selected ? th->ink : th->ink_soft, 1.0f, 0.0f, e->expr ? e->expr : "",
                          strlen(e->expr ? e->expr : ""));
        char sum[80];
        if (e->res.kind == DATE_RES_INSTANT)
            date_format_instant(e->res.sec, e->res.offset_min, sum, sizeof(sum));
        else
            date_format_duration(e->res.diff_sec, sum, sizeof(sum));
        pui_draw_text_fit(c, FONT_MONO, 9, body.x + ew + 6.0f, base, body.w - ew - 14.0f,
                          selected ? th->accent : th->muted, 0.98f, 0.0f, sum, strlen(sum));
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    if (L->math_scroll_thumb.h > 0.0f) {
        gfx_fill_round_rect(c, L->vscroll_track.x + 2.0f, L->vscroll_track.y, 4.0f,
                            L->vscroll_track.h, 2.0f, th->border, 0.25f);
        gfx_fill_round_rect(c, L->math_scroll_thumb.x, L->math_scroll_thumb.y,
                            L->math_scroll_thumb.w, L->math_scroll_thumb.h, 2.5f, th->accent, 0.7f);
    }
}

static void draw_math_inspector(DpApp *s, PuiApp *ui)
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

    char line[360];
    if (s->has_err) {
        y = section_label(c, th, x, y, "ERROR");
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, pui_color_error(th),
                             s->err[0] ? s->err : "invalid expression", 1.0f);
        y += (float)n * 13.0f + 6.0f;
        y = section_label(c, th, x, y, "INPUT");
        n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->ink_soft,
                         s->input[0] ? s->input : "(empty)", 1.0f);
        y += (float)n * 13.0f + 8.0f;
    } else if (s->nhist > 0 && s->sel_hist >= 0 && s->sel_hist < s->nhist) {
        const DpHist *h = &s->hist[s->sel_hist];
        y = section_label(c, th, x, y, "EXPRESSION");
        int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 3, th->ink_soft,
                             h->expr ? h->expr : "", 1.0f);
        y += (float)n * 13.0f + 6.0f;
        y = section_label(c, th, x, y, "RESULT");
        char prim[100];
        if (h->res.kind == DATE_RES_INSTANT)
            date_format_instant(h->res.sec, h->res.offset_min, prim, sizeof(prim));
        else
            date_format_duration(h->res.diff_sec, prim, sizeof(prim));
        n = draw_wrapped(c, FONT_MONO_BOLD, 11, x, y, maxw, 15.0f, 2, th->accent, prim, 1.0f);
        y += (float)n * 15.0f + 5.0f;
        y = section_label(c, th, x, y, "DETAILS");
        char l1[260], l2[260];
        math_detail_lines(&h->res, l1, sizeof(l1), l2, sizeof(l2));
        n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, th->ink_soft, l1, 0.96f);
        y += (float)n * 13.0f + 3.0f;
        n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, th->muted, l2, 0.95f);
        y += (float)n * 13.0f + 6.0f;
        if (h->res.kind == DATE_RES_INSTANT && h->res.offset_min != 0) {
            snprintf(line, sizeof(line), "Fixed display offset: %s (no DST/IANA rules).",
                     h->res.offset_min > 0 ? "ahead of UTC" : "behind UTC");
            n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, line, 0.95f);
            y += (float)n * 13.0f + 4.0f;
        }
    } else {
        y = section_label(c, th, x, y, "DATE MATH");
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, th->muted,
                             "Enter an expression in the field above and press Enter. Results appear "
                             "in the card and history; select a history row to inspect it here.",
                             0.95f);
        y += (float)n * 13.0f + 8.0f;
    }

    if (y + 80.0f < bottom) {
        y = section_label(c, th, x, y, "SYNTAX");
        static const char *syn[] = {
            "now, today, YYYY-MM-DD [HH:MM[:SS]] [Z|UTC|+HH:MM|-HH:MM]",
            "Add/subtract: + 2 weeks 3 days, - 1 month (calendar clamp)",
            "Difference: A to B returns B-A; A - B returns A-B",
            "Units: s sec min h hr d day w week mo month y year (plural ok)",
            "Naive date/times are UTC; trailing offsets are fixed (no DST)",
            "Invalid dates, unknown units and years outside 1..9999 are errors."
        };
        for (size_t i = 0; i < sizeof(syn) / sizeof(syn[0]); i++) {
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, syn[i], 0.95f);
            y += (float)n * 13.0f + 1.0f;
            if (y > bottom) break;
        }
        y += 5.0f;
    }
    static const char *hints[] = {
        "Enter or Evaluate runs the expression; Clear empties the field.",
        "Up/Down in the field load older/newer history expressions.",
        "History: click or Up/Down/PageUp/PageDown/Home/End; Enter loads; wheel scrolls.",
        "The result card shows the selected history entry; 20 entries are kept."
    };
    if (y + 16.0f + 14.0f < bottom) {
        y = section_label(c, th, x, y, "HINTS");
        for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, hints[i], 0.95f);
            y += (float)n * 13.0f + 2.0f;
            if (y > bottom) break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Timer                                                               */
/* ------------------------------------------------------------------ */

static void draw_timer_panel(DpApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    DpLayout *L = &s->L;
    PuiRect p = L->main_panel;
    panel_base(c, th, p);
    int running = s->running;
    const char *state = running ? "RUNNING" : (s->accum_ms > 0.0 ? "PAUSED" : "READY");
    float sw = gfx_text_width(FONT_SANS_BOLD, 10, state, strlen(state), 0.14f);
    float sbase = pui_centered_baseline(FONT_SANS_BOLD, 10, p.y + 18.0f);
    gfx_draw_text(c, FONT_SANS_BOLD, 10, p.x + (p.w - sw) * 0.5f, sbase,
                  running ? th->accent : th->muted, 1.0f, state, strlen(state), 0.14f);

    char timebuf[64];
    dp_timer_format_ms(dp_timer_elapsed(s), timebuf, sizeof(timebuf));
    float tw = gfx_text_width(FONT_MONO_BOLD, 42, timebuf, strlen(timebuf), 0.0f);
    float tbase = pui_centered_baseline(FONT_MONO_BOLD, 42,
                                        L->timer_display.y + L->timer_display.h * 0.58f);
    if (tw > L->timer_display.w - 20.0f) {
        pui_draw_text_fit(c, FONT_MONO_BOLD, 42, p.x + 16.0f, tbase, p.w - 32.0f, th->ink, 1.0f,
                          0.0f, timebuf, strlen(timebuf));
    } else {
        gfx_draw_text(c, FONT_MONO_BOLD, 42, p.x + (p.w - tw) * 0.5f, tbase, th->ink, 1.0f,
                      timebuf, strlen(timebuf), 0.0f);
    }
    draw_button(c, ui, L->r_timer_toggle, running ? "Pause" : "Start", running, 11);
    draw_button(c, ui, L->r_timer_lap, "Lap", 0, 11);
    draw_button(c, ui, L->r_timer_reset, "Reset", 0, 11);

    PuiRect hh = L->timer_lap_header;
    gfx_fill_rect(c, p.x + 12.0f, hh.y + 18.0f, p.w - 24.0f, 1.0f, th->border, 0.5f);
    float col_x[3];
    col_x[0] = hh.x + 8.0f;
    col_x[1] = hh.x + hh.w * 0.30f;
    col_x[2] = hh.x + hh.w * 0.64f;
    gfx_draw_text(c, FONT_SANS_BOLD, 9, col_x[0], hh.y + 13.0f, th->muted, 1.0f, "LAP", 3, 0.12f);
    gfx_draw_text(c, FONT_SANS_BOLD, 9, col_x[1], hh.y + 13.0f, th->muted, 1.0f, "SPLIT", 5, 0.12f);
    gfx_draw_text(c, FONT_SANS_BOLD, 9, col_x[2], hh.y + 13.0f, th->muted, 1.0f, "TOTAL", 5, 0.12f);

    PuiRect body = L->timer_lap_body;
    if (s->nlaps == 0) {
        pui_draw_text_fit(c, FONT_SANS, 10, body.x, body.y + 28.0f, body.w, th->muted, 0.95f, 0.0f,
                          "No laps yet \xE2\x80\x94 press L or click Lap while running.",
                          strlen("No laps yet \xE2\x80\x94 press L or click Lap while running."));
        return;
    }
    int start = s->nlaps > L->timer_vis_rows ? s->nlaps - L->timer_vis_rows : 0;
    for (int i = start; i < s->nlaps; i++) {
        int j = i - start;
        if (j >= L->timer_vis_rows) break;
        float y = body.y + (float)j * L->timer_lap_row_h;
        if (j & 1)
            gfx_fill_rect(c, body.x, y, body.w, L->timer_lap_row_h, th->card, 0.25f);
        float base = pui_centered_baseline(FONT_MONO, 9, y + L->timer_lap_row_h * 0.5f);
        int lap_no = s->lap_count - s->nlaps + 1 + i;
        char lbuf[24], sbuf[40], tbuf[40];
        snprintf(lbuf, sizeof(lbuf), "#%d", lap_no);
        dp_timer_format_ms(s->laps[i].split_ms, sbuf, sizeof(sbuf));
        dp_timer_format_ms(s->laps[i].total_ms, tbuf, sizeof(tbuf));
        gfx_draw_text(c, FONT_MONO, 9, col_x[0], base, th->ink_soft, 1.0f, lbuf, strlen(lbuf), 0.0f);
        gfx_draw_text(c, FONT_MONO, 9, col_x[1], base, th->ink_soft, 1.0f, sbuf, strlen(sbuf), 0.0f);
        gfx_draw_text(c, FONT_MONO, 9, col_x[2], base, th->ink, 1.0f, tbuf, strlen(tbuf), 0.0f);
    }
}

static void draw_timer_inspector(DpApp *s, PuiApp *ui)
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

    char line[360], buf[80];
    y = section_label(c, th, x, y, "STOPWATCH");
    const char *state = s->running ? "Running" : (s->accum_ms > 0.0 ? "Paused" : "Ready");
    snprintf(line, sizeof(line), "State: %s", state);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, x, y, maxw, th->accent, 0.98f, 0.0f, line, strlen(line));
    y += 15.0f;
    dp_timer_format_ms(dp_timer_elapsed(s), buf, sizeof(buf));
    snprintf(line, sizeof(line), "Elapsed: %s", buf);
    pui_draw_text_fit(c, FONT_MONO, 10, x, y, maxw, th->ink, 1.0f, 0.0f, line, strlen(line));
    y += 16.0f;
    snprintf(line, sizeof(line), "Laps kept: %d (%d total)", s->nlaps, s->lap_count);
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
    y += 16.0f;
    int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted,
                         "Up to 20 laps are kept; when full, the oldest row is dropped. Splits are "
                         "measured from the previous lap.", 0.95f);
    y += (float)n * 13.0f + 8.0f;

    y = section_label(c, th, x, y, "KEYS");
    static const char *keys[] = {
        "Space or Start/Pause toggles the stopwatch.",
        "L or Lap records a split and total while running.",
        "R or Reset clears the elapsed time and laps.",
        "Ctrl+C copies the elapsed time; 1/2/3 switch views."
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->ink_soft, keys[i], 0.96f);
        y += (float)n * 13.0f + 3.0f;
    }
    y += 5.0f;
    if (y + 50.0f < bottom) {
        y = section_label(c, th, x, y, "NOW (UTC)");
        int ny, nm, nd, nh, nmi, ns;
        date_civil_from_instant(s->now_utc, 0, &ny, &nm, &nd, &nh, &nmi, &ns);
        snprintf(line, sizeof(line), "%04d-%02d-%02d %02d:%02d:%02d UTC", ny, nm, nd, nh, nmi, ns);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
        snprintf(line, sizeof(line), "%s \xC2\xB7 Epoch %lld", dp_weekday_name(date_weekday(ny, nm, nd)),
                 (long long)s->now_utc);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
        y += 16.0f;
    }
    if (y + 34.0f < bottom) {
        n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, th->muted,
                         "The stopwatch uses the monotonic millisecond clock; it is independent of "
                         "the UTC clock shown above. Timer state is in memory only.", 0.95f);
        (void)n;
    }
}

void dp_draw(DpApp *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    dp_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    if (s->view == DP_VIEW_CAL) {
        draw_calendar_panel(s, ui);
        draw_calendar_inspector(s, ui);
    } else if (s->view == DP_VIEW_MATH) {
        draw_math_input(s, ui);
        draw_math_panel(s, ui);
        draw_math_inspector(s, ui);
    } else {
        draw_timer_panel(s, ui);
        draw_timer_inspector(s, ui);
    }
}
