/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - datepretty state, calendar navigation, date-expression evaluation,
 * stopwatch, layout, clipboard and CLI. */
#define _GNU_SOURCE
#include "app.h"
#include "pc.h"
#include "x11.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define XK_BackSpace 0xFF08u
#define XK_Return    0xFF0Du
#define XK_Escape    0xFF1Bu
#define XK_Home      0xFF50u
#define XK_Left      0xFF51u
#define XK_Up        0xFF52u
#define XK_Right     0xFF53u
#define XK_Down      0xFF54u
#define XK_PageUp    0xFF55u
#define XK_PageDown  0xFF56u
#define XK_End       0xFF57u
#define XK_Delete    0xFFFFu
#define XK_Tab       0xFF09u
#define XK_space     0x20u
#define XK_KP_Enter  0xFF8Du

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);
static void cb_tick(PuiApp *ui);

static void do_copy(DpApp *s, PuiApp *ui);
static void dp_eval(DpApp *s, PuiApp *ui);
static void hist_ensure(DpApp *s);
static void timer_toggle(DpApp *s, PuiApp *ui);
static void timer_lap(DpApp *s, PuiApp *ui);
static void timer_reset(DpApp *s, PuiApp *ui);
static void select_date(DpApp *s, CivilDate d, PuiApp *ui);
static void move_days(DpApp *s, int delta, PuiApp *ui);
static void move_months(DpApp *s, int delta, PuiApp *ui);

static const char *MONTH_NAMES[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};
static const char *WEEKDAY_NAMES[7] = {
    "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"
};
static const char *WEEKDAY_SHORT[7] = { "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" };

void dp_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

const char *dp_weekday_name(int wd)
{
    if (wd < 0 || wd > 6) return "?";
    return WEEKDAY_NAMES[wd];
}

const char *dp_weekday_short(int wd)
{
    if (wd < 0 || wd > 6) return "?";
    return WEEKDAY_SHORT[wd];
}

const char *dp_month_name(int m)
{
    if (m < 1 || m > 12) return "?";
    return MONTH_NAMES[m - 1];
}

void dp_refresh_now(DpApp *s)
{
    if (!s) return;
    s->now_utc = (int64_t)time(NULL);
    s->now_ms = pc_now_ms();
    date_civil_from_instant(s->now_utc, 0, &s->today.y, &s->today.m, &s->today.d,
                            NULL, NULL, NULL);
}

double dp_timer_elapsed(const DpApp *s)
{
    double e = s->accum_ms + (s->running ? s->now_ms - s->start_ms : 0.0);
    if (e < 0.0) e = 0.0;
    return e;
}

void dp_timer_format_ms(double ms, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (ms < 0.0) ms = 0.0;
    uint64_t tenths = (uint64_t)(ms * 10.0 + 0.5);
    uint64_t h = tenths / 36000u;
    unsigned m = (unsigned)((tenths % 36000u) / 600u);
    unsigned s = (unsigned)((tenths % 600u) / 10u);
    unsigned t = (unsigned)(tenths % 10u);
    snprintf(out, cap, "%02llu:%02u:%02u.%u", (unsigned long long)h, m, s, t);
}

static char *dp_strdup(const char *s)
{
    if (!s) s = "";
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static void dp_result_text(const DateResult *r, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (r->kind == DATE_RES_INSTANT) date_format_instant(r->sec, r->offset_min, out, cap);
    else date_format_duration(r->diff_sec, out, cap);
}

void dp_update_labels(DpApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    const char *v = s->view == DP_VIEW_CAL ? "Calendar" : (s->view == DP_VIEW_MATH ? "Date Math" : "Timer");
    pui_set_title(ui, "datepretty \xE2\x80\x94 %s", v);
    pui_set_chip(ui, "UTC");
}

void dp_update_status_right(DpApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    int y, m, d, hh, mi, ss;
    date_civil_from_instant(s->now_utc, 0, &y, &m, &d, &hh, &mi, &ss);
    pui_set_status_right(ui, "%04d-%02d-%02d %02d:%02d:%02d UTC", y, m, d, hh, mi, ss);
}

/* ------------------------------------------------------------------ */
/* Date navigation                                                     */
/* ------------------------------------------------------------------ */

static int64_t floor_div(int64_t a, int64_t b)
{
    int64_t q = a / b, r = a % b;
    if (r < 0) q--;
    return q;
}

static void select_date(DpApp *s, CivilDate d, PuiApp *ui)
{
    if (!date_valid(d.y, d.m, d.d)) return;
    s->sel = d;
    dp_status(ui, 2.5, "Selected %04d-%02d-%02d (%s)", d.y, d.m, d.d,
              dp_weekday_name(date_weekday(d.y, d.m, d.d)));
    pui_mark_dirty(ui);
}

static void move_days(DpApp *s, int delta, PuiApp *ui)
{
    int64_t z = date_days_from_civil(s->sel.y, s->sel.m, s->sel.d) + delta;
    CivilDate d;
    date_civil_from_days(z, &d.y, &d.m, &d.d);
    if (date_valid(d.y, d.m, d.d)) select_date(s, d, ui);
}

static void move_months(DpApp *s, int delta, PuiApp *ui)
{
    int64_t total = (int64_t)s->sel.y * 12 + (s->sel.m - 1) + delta;
    int64_t ny = floor_div(total, 12);
    int nm = (int)(total - ny * 12) + 1;
    if (ny < 1 || ny > 9999) return;
    CivilDate d = s->sel;
    d.y = (int)ny;
    d.m = nm;
    int dim = date_dim(d.y, d.m);
    if (d.d > dim) d.d = dim;
    select_date(s, d, ui);
}

/* ------------------------------------------------------------------ */
/* History and evaluation                                              */
/* ------------------------------------------------------------------ */

static void hist_ensure(DpApp *s)
{
    int vis = s->L.math_vis_rows > 0 ? s->L.math_vis_rows : 1;
    if (s->nhist <= 0) {
        s->sel_hist = -1;
        s->hist_scroll = 0;
        return;
    }
    if (s->sel_hist < 0) s->sel_hist = 0;
    if (s->sel_hist >= s->nhist) s->sel_hist = s->nhist - 1;
    if (s->sel_hist < s->hist_scroll) s->hist_scroll = s->sel_hist;
    if (s->sel_hist >= s->hist_scroll + vis) s->hist_scroll = s->sel_hist - vis + 1;
    int maxs = s->nhist > vis ? s->nhist - vis : 0;
    if (s->hist_scroll > maxs) s->hist_scroll = maxs;
    if (s->hist_scroll < 0) s->hist_scroll = 0;
}

void dp_layout(DpApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    DpLayout *L = &s->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    L->card = (PuiRect){ cx, cy, cw, ch };
    L->r_cal = (PuiRect){ cx + 12.0f, cy + 10.0f, 86.0f, 28.0f };
    L->r_math = (PuiRect){ L->r_cal.x + L->r_cal.w + 5.0f, cy + 10.0f, 86.0f, 28.0f };
    L->r_timer = (PuiRect){ L->r_math.x + L->r_math.w + 5.0f, cy + 10.0f, 64.0f, 28.0f };

    L->r_eval = (PuiRect){ cx + cw - 12.0f - 84.0f, cy + 46.0f, 84.0f, 36.0f };
    L->r_clear_input = (PuiRect){ L->r_eval.x - 6.0f - 64.0f, cy + 46.0f, 64.0f, 36.0f };
    float input_w = L->r_clear_input.x - 8.0f - (cx + 12.0f);
    if (input_w < 140.0f) input_w = 140.0f;
    L->input_rect = (PuiRect){ cx + 12.0f, cy + 46.0f, input_w, 36.0f };

    float top = cy + 92.0f;
    float bottom = cy + ch - 14.0f;
    float ph = bottom - top;
    if (ph < 140.0f) ph = 140.0f;
    float iw = cw >= 1100.0f ? 320.0f : 270.0f;
    float lw = cw - 24.0f - iw - 10.0f;
    if (lw < 360.0f) {
        lw = 360.0f;
        iw = cw - 24.0f - lw - 10.0f;
        if (iw < 200.0f) iw = 200.0f;
    }
    L->main_panel = (PuiRect){ cx + 12.0f, top, lw, ph };
    L->insp_panel = (PuiRect){ L->main_panel.x + lw + 10.0f, top, iw, ph };

    /* Calendar geometry */
    L->cal_prev = (PuiRect){ L->main_panel.x + 12.0f, L->main_panel.y + 12.0f, 30.0f, 28.0f };
    L->cal_next = (PuiRect){ L->main_panel.x + L->main_panel.w - 42.0f, L->main_panel.y + 12.0f,
                             30.0f, 28.0f };
    L->cal_grid = (PuiRect){ L->main_panel.x + 38.0f, L->main_panel.y + 78.0f,
                             L->main_panel.w - 52.0f, L->main_panel.h - 90.0f };
    if (L->cal_grid.h < 120.0f) L->cal_grid.h = 120.0f;
    L->cal_cell_w = L->cal_grid.w / 7.0f;
    L->cal_cell_h = L->cal_grid.h / 6.0f;

    /* Date Math geometry */
    L->math_result = (PuiRect){ L->main_panel.x + 12.0f, L->main_panel.y + 12.0f,
                                L->main_panel.w - 24.0f, 118.0f };
    L->math_hist_header = (PuiRect){ L->main_panel.x + 12.0f, L->math_result.y + L->math_result.h + 8.0f,
                                     L->main_panel.w - 24.0f, 20.0f };
    float hist_y = L->math_hist_header.y + 22.0f;
    float hist_h = L->main_panel.y + L->main_panel.h - 12.0f - hist_y;
    if (hist_h < 22.0f) hist_h = 22.0f;
    L->math_hist_body = (PuiRect){ L->main_panel.x + 12.0f, hist_y,
                                   L->main_panel.w - 26.0f, hist_h };
    L->hist_row_h = 26.0f;
    L->math_vis_rows = (int)(hist_h / L->hist_row_h);
    if (L->math_vis_rows < 1) L->math_vis_rows = 1;
    L->vscroll_track = (PuiRect){ L->main_panel.x + L->main_panel.w - 12.0f, hist_y, 8.0f, hist_h };
    if (s->nhist > L->math_vis_rows) {
        float th = hist_h * (float)L->math_vis_rows / (float)s->nhist;
        if (th < 26.0f) th = 26.0f;
        int maxs = s->nhist - L->math_vis_rows;
        float frac = maxs > 0 ? (float)s->hist_scroll / (float)maxs : 0.0f;
        L->math_scroll_thumb = (PuiRect){ L->vscroll_track.x,
                                          L->vscroll_track.y + (hist_h - th) * frac, 6.0f, th };
    } else {
        L->math_scroll_thumb = (PuiRect){ 0, 0, 0, 0 };
    }
    hist_ensure(s);

    /* Timer geometry */
    L->timer_display = (PuiRect){ L->main_panel.x + 12.0f, L->main_panel.y + 22.0f,
                                  L->main_panel.w - 24.0f, 64.0f };
    float by = L->timer_display.y + L->timer_display.h + 18.0f;
    float bw = 112.0f + 10.0f + 72.0f + 10.0f + 96.0f;
    float bx = L->main_panel.x + (L->main_panel.w - bw) * 0.5f;
    if (bx < L->main_panel.x + 8.0f) bx = L->main_panel.x + 8.0f;
    L->r_timer_toggle = (PuiRect){ bx, by, 112.0f, 34.0f };
    L->r_timer_lap = (PuiRect){ bx + 122.0f, by, 72.0f, 34.0f };
    L->r_timer_reset = (PuiRect){ bx + 204.0f, by, 96.0f, 34.0f };
    L->timer_lap_header = (PuiRect){ L->main_panel.x + 12.0f, by + 48.0f,
                                     L->main_panel.w - 24.0f, 20.0f };
    float lap_y = L->timer_lap_header.y + 22.0f;
    float lap_h = L->main_panel.y + L->main_panel.h - 12.0f - lap_y;
    if (lap_h < 22.0f) lap_h = 22.0f;
    L->timer_lap_body = (PuiRect){ L->main_panel.x + 12.0f, lap_y,
                                   L->main_panel.w - 24.0f, lap_h };
    L->timer_lap_row_h = 22.0f;
    L->timer_vis_rows = (int)(lap_h / L->timer_lap_row_h);
    if (L->timer_vis_rows < 1) L->timer_vis_rows = 1;
}

static void dp_eval(DpApp *s, PuiApp *ui)
{
    s->input_focus = 0;
    DateResult r;
    char err[240] = "";
    if (date_eval(s->input, s->now_utc, &r, err, sizeof(err)) != 0) {
        s->has_err = 1;
        snprintf(s->err, sizeof(s->err), "%.200s", err[0] ? err : "invalid expression");
        dp_layout(s, ui);
        dp_status(ui, 4.0, "Expression error: %.150s", s->err);
        pui_mark_dirty(ui);
        return;
    }
    char *copy = dp_strdup(s->input);
    if (!copy) {
        s->has_err = 1;
        snprintf(s->err, sizeof(s->err), "out of memory");
        pui_mark_dirty(ui);
        return;
    }
    if (s->nhist == DP_HIST_MAX) {
        free(s->hist[DP_HIST_MAX - 1].expr);
        s->hist[DP_HIST_MAX - 1].expr = NULL;
        s->nhist = DP_HIST_MAX - 1;
    }
    memmove(&s->hist[1], &s->hist[0], (size_t)s->nhist * sizeof(DpHist));
    s->hist[0].expr = copy;
    s->hist[0].res = r;
    s->nhist++;
    s->sel_hist = 0;
    s->hist_scroll = 0;
    s->has_err = 0;
    s->err[0] = '\0';
    dp_layout(s, ui);
    char sum[100];
    dp_result_text(&r, sum, sizeof(sum));
    dp_status(ui, 3.0, "Result: %.90s", sum);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Timer                                                               */
/* ------------------------------------------------------------------ */

static void timer_toggle(DpApp *s, PuiApp *ui)
{
    if (s->running) {
        s->accum_ms += s->now_ms - s->start_ms;
        s->running = 0;
        char buf[40];
        dp_timer_format_ms(dp_timer_elapsed(s), buf, sizeof(buf));
        dp_status(ui, 2.5, "Paused at %s", buf);
    } else {
        s->start_ms = s->now_ms;
        s->running = 1;
        dp_status(ui, 2.5, "Stopwatch running");
    }
    pui_mark_dirty(ui);
}

static void timer_lap(DpApp *s, PuiApp *ui)
{
    if (!s->running) {
        dp_status(ui, 2.2, "Start the stopwatch before taking a lap");
        return;
    }
    double total = dp_timer_elapsed(s);
    double prev = s->nlaps > 0 ? s->laps[s->nlaps - 1].total_ms : 0.0;
    double split = total - prev;
    if (split < 0.0) split = 0.0;
    if (s->nlaps == DP_LAPS_MAX) {
        memmove(&s->laps[0], &s->laps[1], sizeof(DpLap) * (DP_LAPS_MAX - 1));
        s->nlaps = DP_LAPS_MAX - 1;
    }
    s->laps[s->nlaps].split_ms = split;
    s->laps[s->nlaps].total_ms = total;
    s->nlaps++;
    s->lap_count++;
    char sbuf[40];
    dp_timer_format_ms(split, sbuf, sizeof(sbuf));
    dp_status(ui, 2.5, "Lap %d \xC2\xB7 split %s", s->lap_count, sbuf);
    dp_layout(s, ui);
    pui_mark_dirty(ui);
}

static void timer_reset(DpApp *s, PuiApp *ui)
{
    s->running = 0;
    s->accum_ms = 0.0;
    s->start_ms = 0.0;
    s->nlaps = 0;
    s->lap_count = 0;
    dp_status(ui, 2.2, "Stopwatch reset");
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Copy and topbar actions                                             */
/* ------------------------------------------------------------------ */

static void clip_copy(PuiApp *ui, const char *text, const char *what)
{
    if (x11_clipboard_set(text ? text : "", text ? strlen(text) : 0) == 0)
        dp_status(ui, 2.2, "Copied %s", what);
    else
        dp_status(ui, 2.4, "Clipboard unavailable");
}

static void do_copy(DpApp *s, PuiApp *ui)
{
    if (s->view == DP_VIEW_CAL) {
        char buf[32];
        date_format(&s->sel, buf, sizeof(buf));
        clip_copy(ui, buf, "date");
    } else if (s->view == DP_VIEW_MATH) {
        if (s->has_err) {
            dp_status(ui, 2.2, "Fix the expression before copying");
            return;
        }
        if (s->nhist <= 0 || s->sel_hist < 0 || s->sel_hist >= s->nhist) {
            dp_status(ui, 2.2, "No result to copy");
            return;
        }
        char buf[80];
        dp_result_text(&s->hist[s->sel_hist].res, buf, sizeof(buf));
        clip_copy(ui, buf, "result");
    } else {
        char buf[48];
        dp_timer_format_ms(dp_timer_elapsed(s), buf, sizeof(buf));
        clip_copy(ui, buf, "elapsed time");
    }
}

static void switch_view(DpApp *s, PuiApp *ui, int view)
{
    s->view = view;
    if (view == DP_VIEW_MATH) {
        s->input_focus = 1;
        s->cursor = strlen(s->input);
    } else {
        s->input_focus = 0;
    }
    s->has_err = 0;
    dp_layout(s, ui);
    dp_update_labels(s, ui);
    if (view == DP_VIEW_CAL)
        dp_status(ui, 2.0, "Calendar \xC2\xB7 %s %d", dp_month_name(s->sel.m), s->sel.y);
    else if (view == DP_VIEW_MATH)
        dp_status(ui, 2.5, "Date Math \xC2\xB7 Enter evaluates");
    else
        dp_status(ui, 2.5, "Timer \xC2\xB7 Space start/pause \xC2\xB7 L lap \xC2\xB7 R reset");
    pui_mark_dirty(ui);
}

static void go_today(DpApp *s, PuiApp *ui)
{
    s->view = DP_VIEW_CAL;
    s->input_focus = 0;
    date_civil_from_instant(s->now_utc, 0, &s->today.y, &s->today.m, &s->today.d, NULL, NULL, NULL);
    s->sel = s->today;
    dp_layout(s, ui);
    dp_update_labels(s, ui);
    dp_status(ui, 2.5, "Today is %s, %04d-%02d-%02d (UTC)", dp_weekday_name(date_weekday(s->sel.y, s->sel.m, s->sel.d)),
              s->sel.y, s->sel.m, s->sel.d);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Input editing helpers                                               */
/* ------------------------------------------------------------------ */

static size_t u8_prev(const char *s, size_t pos)
{
    if (!s || pos == 0) return 0;
    pos--;
    while (pos > 0 && ((unsigned char)s[pos] & 0xC0u) == 0x80u) pos--;
    return pos;
}

static size_t u8_next(const char *s, size_t len, size_t pos)
{
    if (!s || pos >= len) return len;
    int adv = 1;
    pc_utf8_decode(s + pos, len - pos, &adv);
    if (adv < 1) adv = 1;
    if (pos + (size_t)adv > len) return len;
    return pos + (size_t)adv;
}

static void input_set(DpApp *s, const char *text)
{
    snprintf(s->input, sizeof(s->input), "%.*s", (int)(sizeof(s->input) - 1), text ? text : "");
    s->cursor = strlen(s->input);
    s->has_err = 0;
    s->err[0] = '\0';
}

static void hist_load(DpApp *s, int idx)
{
    if (idx < 0 || idx >= s->nhist || !s->hist[idx].expr) return;
    s->sel_hist = idx;
    input_set(s, s->hist[idx].expr);
    s->input_focus = 1;
}

static void input_clear(DpApp *s)
{
    s->input[0] = '\0';
    s->cursor = 0;
    s->has_err = 0;
    s->err[0] = '\0';
    s->input_focus = 1;
}

static void history_select(DpApp *s, PuiApp *ui, int idx)
{
    if (s->nhist <= 0) return;
    if (idx < 0) idx = 0;
    if (idx >= s->nhist) idx = s->nhist - 1;
    s->sel_hist = idx;
    s->has_err = 0;
    s->err[0] = '\0';
    hist_ensure(s);
    pui_mark_dirty(ui);
}

static void cb_tick(PuiApp *ui)
{
    DpApp *s = (DpApp *)ui->user;
    if (!s) return;
    int64_t old = s->now_utc;
    dp_refresh_now(s);
    if (s->running || old != s->now_utc) {
        dp_update_status_right(s, ui);
        pui_mark_dirty(ui);
    }
}

/* ------------------------------------------------------------------ */
/* Input callbacks                                                     */
/* ------------------------------------------------------------------ */

static void cb_draw(PuiApp *ui)
{
    DpApp *s = (DpApp *)ui->user;
    if (s) dp_draw(s, ui);
}

static int pui_in_rect(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)x < r.x + r.w &&
           (float)y >= r.y && (float)y < r.y + r.h;
}

static void cb_button(PuiApp *ui, int id)
{
    DpApp *s = (DpApp *)ui->user;
    if (!s) return;
    if (id == DP_BTN_TODAY) go_today(s, ui);
    else if (id == DP_BTN_COPY) do_copy(s, ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    DpApp *s = (DpApp *)ui->user;
    if (!s) return;
    dp_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (k == 'g') { go_today(s, ui); return; }
        if (k == 'c') { do_copy(s, ui); return; }
        if (k == 'q') { pui_close(ui); return; }
    }
    if (keysym == XK_Escape) {
        if (s->view == DP_VIEW_MATH && s->input_focus) {
            s->input_focus = 0;
            pui_mark_dirty(ui);
            return;
        }
        if (s->view == DP_VIEW_MATH) {
            input_clear(s);
            s->input_focus = 0;
            pui_mark_dirty(ui);
            return;
        }
        return;
    }
    if (s->view == DP_VIEW_MATH && s->input_focus) {
        size_t qlen = strlen(s->input);
        if (s->cursor > qlen) s->cursor = qlen;
        if (keysym == XK_Return || keysym == XK_KP_Enter) { dp_eval(s, ui); return; }
        if (keysym == XK_Tab) { s->input_focus = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_Left) { s->cursor = u8_prev(s->input, s->cursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Right) { s->cursor = u8_next(s->input, qlen, s->cursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Home) { s->cursor = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_End) { s->cursor = qlen; pui_mark_dirty(ui); return; }
        if (keysym == XK_Up) {
            if (s->nhist > 0 && s->sel_hist < s->nhist - 1) hist_load(s, s->sel_hist + 1);
            pui_mark_dirty(ui);
            return;
        }
        if (keysym == XK_Down) {
            if (s->nhist > 0 && s->sel_hist > 0) hist_load(s, s->sel_hist - 1);
            pui_mark_dirty(ui);
            return;
        }
        if (keysym == XK_BackSpace) {
            if (s->cursor > 0) {
                size_t prev = u8_prev(s->input, s->cursor);
                memmove(s->input + prev, s->input + s->cursor, qlen - s->cursor + 1u);
                s->cursor = prev;
                s->has_err = 0;
                pui_mark_dirty(ui);
            }
            return;
        }
        if (keysym == XK_Delete) {
            if (s->cursor < qlen) {
                size_t next = u8_next(s->input, qlen, s->cursor);
                memmove(s->input + s->cursor, s->input + next, qlen - next + 1u);
                s->has_err = 0;
                pui_mark_dirty(ui);
            }
            return;
        }
        if (ctrl) return;
        uint32_t cp = 0;
        if (keysym >= 0x20u && keysym <= 0x7Eu) cp = keysym;
        else if (keysym >= 0xA0u && keysym <= 0xFFu) cp = keysym;
        else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
        if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) {
            char enc[4];
            int n = pc_utf8_encode(cp, enc);
            if (n > 0 && qlen + (size_t)n < DP_INPUT_MAX) {
                memmove(s->input + s->cursor + (size_t)n, s->input + s->cursor,
                        qlen - s->cursor + 1u);
                memcpy(s->input + s->cursor, enc, (size_t)n);
                s->cursor += (size_t)n;
                s->has_err = 0;
                pui_mark_dirty(ui);
            }
        }
        return;
    }

    /* Global view shortcuts when not editing text */
    if (!ctrl && (keysym == '1' || keysym == '2' || keysym == '3')) {
        switch_view(s, ui, keysym == '1' ? DP_VIEW_CAL : (keysym == '2' ? DP_VIEW_MATH : DP_VIEW_TIMER));
        return;
    }

    if (s->view == DP_VIEW_CAL) {
        if (keysym == XK_Left) { move_days(s, -1, ui); return; }
        if (keysym == XK_Right) { move_days(s, 1, ui); return; }
        if (keysym == XK_Up) { move_days(s, -7, ui); return; }
        if (keysym == XK_Down) { move_days(s, 7, ui); return; }
        if (keysym == XK_PageUp) { move_months(s, shift ? -12 : -1, ui); return; }
        if (keysym == XK_PageDown) { move_months(s, shift ? 12 : 1, ui); return; }
        if (keysym == XK_Home) { go_today(s, ui); return; }
        if (keysym == XK_End) {
            CivilDate d = s->sel;
            d.d = date_dim(d.y, d.m);
            select_date(s, d, ui);
            return;
        }
        if (keysym == XK_Return || keysym == XK_space) {
            select_date(s, s->sel, ui);
            return;
        }
        return;
    }
    if (s->view == DP_VIEW_MATH) {
        int vis = s->L.math_vis_rows > 0 ? s->L.math_vis_rows : 1;
        if (keysym == XK_Up) { history_select(s, ui, s->sel_hist - 1); return; }
        if (keysym == XK_Down) { history_select(s, ui, s->sel_hist + 1); return; }
        if (keysym == XK_PageUp) { history_select(s, ui, s->sel_hist - (vis > 1 ? vis - 1 : 1)); return; }
        if (keysym == XK_PageDown) { history_select(s, ui, s->sel_hist + (vis > 1 ? vis - 1 : 1)); return; }
        if (keysym == XK_Home) { history_select(s, ui, 0); return; }
        if (keysym == XK_End) { history_select(s, ui, s->nhist - 1); return; }
        if (keysym == XK_Return || keysym == XK_KP_Enter) {
            if (s->nhist > 0 && s->sel_hist >= 0 && s->sel_hist < s->nhist) {
                hist_load(s, s->sel_hist);
                pui_mark_dirty(ui);
            } else {
                s->input_focus = 1;
                s->cursor = strlen(s->input);
                pui_mark_dirty(ui);
            }
            return;
        }
        return;
    }
    if (s->view == DP_VIEW_TIMER) {
        if (keysym == XK_space) { timer_toggle(s, ui); return; }
        if (k == 'r') { timer_reset(s, ui); return; }
        if (k == 'l') { timer_lap(s, ui); return; }
        return;
    }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    DpApp *s = (DpApp *)ui->user;
    if (!s || button != 1) return;
    if (pui_modal_active(ui)) return;
    dp_layout(s, ui);
    DpLayout *L = &s->L;
    if (!pui_in_rect(x, y, L->card)) return;

    if (pui_in_rect(x, y, L->r_cal)) { switch_view(s, ui, DP_VIEW_CAL); return; }
    if (pui_in_rect(x, y, L->r_math)) { switch_view(s, ui, DP_VIEW_MATH); return; }
    if (pui_in_rect(x, y, L->r_timer)) { switch_view(s, ui, DP_VIEW_TIMER); return; }

    if (s->view == DP_VIEW_MATH) {
        if (pui_in_rect(x, y, L->input_rect)) {
            s->input_focus = 1;
            s->cursor = strlen(s->input);
            pui_mark_dirty(ui);
            return;
        }
        if (pui_in_rect(x, y, L->r_clear_input)) {
            input_clear(s);
            pui_mark_dirty(ui);
            return;
        }
        if (pui_in_rect(x, y, L->r_eval)) {
            dp_eval(s, ui);
            return;
        }
        if (pui_in_rect(x, y, L->math_hist_body) || pui_in_rect(x, y, L->vscroll_track)) {
            if (pui_in_rect(x, y, L->math_hist_body)) {
                int row = (int)(((float)y - L->math_hist_body.y) / L->hist_row_h);
                if (row >= 0 && row < L->math_vis_rows) {
                    int idx = s->hist_scroll + row;
                    if (idx >= 0 && idx < s->nhist) history_select(s, ui, idx);
                }
            }
            return;
        }
        s->input_focus = 0;
        return;
    }
    if (s->view == DP_VIEW_CAL) {
        if (pui_in_rect(x, y, L->cal_prev)) { move_months(s, -1, ui); return; }
        if (pui_in_rect(x, y, L->cal_next)) { move_months(s, 1, ui); return; }
        if (pui_in_rect(x, y, L->cal_grid)) {
            int col = (int)(((float)x - L->cal_grid.x) / L->cal_cell_w);
            int row = (int)(((float)y - L->cal_grid.y) / L->cal_cell_h);
            if (col < 0 || col > 6 || row < 0 || row > 5) return;
            int wd = date_weekday(s->sel.y, s->sel.m, 1);
            int64_t start = date_days_from_civil(s->sel.y, s->sel.m, 1) - wd;
            CivilDate d;
            date_civil_from_days(start + row * 7 + col, &d.y, &d.m, &d.d);
            if (date_valid(d.y, d.m, d.d)) select_date(s, d, ui);
            return;
        }
        return;
    }
    if (s->view == DP_VIEW_TIMER) {
        if (pui_in_rect(x, y, L->r_timer_toggle)) { timer_toggle(s, ui); return; }
        if (pui_in_rect(x, y, L->r_timer_lap)) { timer_lap(s, ui); return; }
        if (pui_in_rect(x, y, L->r_timer_reset)) { timer_reset(s, ui); return; }
        s->input_focus = 0;
        return;
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    DpApp *s = (DpApp *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    DpApp *s = (DpApp *)ui->user;
    if (!s) return;
    s->hist_drag = 0;
    pui_mark_dirty(ui);
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    DpApp *s = (DpApp *)ui->user;
    if (!s || pui_modal_active(ui)) return;
    dp_layout(s, ui);
    DpLayout *L = &s->L;
    if (!pui_in_rect(x, y, L->main_panel)) return;
    if (s->view == DP_VIEW_CAL) {
        move_months(s, delta > 0 ? -1 : 1, ui);
    } else if (s->view == DP_VIEW_MATH) {
        int vis = L->math_vis_rows > 0 ? L->math_vis_rows : 1;
        int maxs = s->nhist > vis ? s->nhist - vis : 0;
        s->hist_scroll += delta > 0 ? -2 : 2;
        if (s->hist_scroll < 0) s->hist_scroll = 0;
        if (s->hist_scroll > maxs) s->hist_scroll = maxs;
        if (s->nhist > 0) {
            if (s->sel_hist < s->hist_scroll) s->sel_hist = s->hist_scroll;
            if (s->sel_hist >= s->hist_scroll + vis) s->sel_hist = s->hist_scroll + vis - 1;
            if (s->sel_hist >= s->nhist) s->sel_hist = s->nhist - 1;
            s->has_err = 0;
        }
        pui_mark_dirty(ui);
    }
}

static void cb_resize(PuiApp *ui)
{
    DpApp *s = (DpApp *)ui->user;
    if (!s) return;
    dp_layout(s, ui);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* CLI / main                                                          */
/* ------------------------------------------------------------------ */

static void print_help(void)
{
    printf(
"datepretty - calendar, date expression calculator and stopwatch (covers calpretty)\n"
"\n"
"Usage:\n"
"  datepretty [options]                      GUI (starts in Calendar)\n"
"  datepretty --eval EXPR                    evaluate EXPR, print one line, exit 0/1\n"
"\n"
"Options:\n"
"  --eval EXPR               Headless: evaluate a date expression and print it\n"
"  --view calendar|math|timer  Initial GUI view (default calendar)\n"
"  --date YYYY-MM-DD         Initial selected calendar date (displayed month follows it)\n"
"  --expr EXPR               Initial Date Math expression (switches to Date Math)\n"
"  --theme light|dark        GUI theme (default light)\n"
"  --width N, --height N     GUI/render size (default 1200x800, minimum 940x620)\n"
"  --render OUT.png          Render the current GUI state offscreen and exit\n"
"  --version, --help         Version / this help\n"
"\n"
"Date expressions:\n"
"  atom  := now | today | YYYY-MM-DD [HH:MM[:SS]] [Z|UTC|+HH:MM|-HH:MM]\n"
"  expr  := atom (('+'|'-') duration)*\n"
"         | atom ('to' | '-') atom          difference\n"
"  duration := N unit [N unit ...]          e.g. + 1 month 12 days\n"
"  Units (case-insensitive): s/sec/second(s), min/minute(s), h/hr/hour(s),\n"
"  d/day(s), w/wk/week(s), mo/month(s), y/yr/year(s).\n"
"  A naive date or date-time is UTC. Date-only is 00:00:00. A trailing Z,\n"
"  UTC or directly attached +HH:MM/-HH:MM sets a fixed display offset\n"
"  (seconds are added/subtracted in that offset; no DST or IANA zone rules).\n"
"  Months and years add on the civil calendar and clamp the day (Jan 31 +\n"
"  1 month = Feb 28; leap day + 1 year = Feb 28). Other units are exact\n"
"  seconds. Chains apply left to right. A - B returns A minus B; A to B\n"
"  returns B minus A. Difference output is signed seconds formatted as\n"
"  [+-]<days>d HH:MM:SS. Results outside years 1..9999 are errors.\n"
"  Offsets are -23:59..+23:59; the attached offset cannot have a space\n"
"  after the sign. Percent signs are never needed. Examples:\n"
"     2026-01-31 + 1 month\n"
"     2026-01-05 10:00+02:00 + 3 hours\n"
"     today to 2026-12-31\n"
"     now - 90 minutes\n"
"     2026-01-05 - 2026-01-10\n"
"\n"
"GUI:\n"
"  Toolbar / keys 1,2,3       Calendar, Date Math, Timer\n"
"  Calendar: Left/Right day; Up/Down week; PageUp/PageDown month;\n"
"  Shift+PageUp/PageDown year; Home/Today topbar goes to today; End = last\n"
"  day of the selected month; click a day cell; click < > month arrows;\n"
"  mouse wheel over the calendar changes month (selection follows).\n"
"  Calendar Inspector shows weekday, day-of-year, ISO week/year/day,\n"
"  quarter, leap status, month length, epoch of 00:00 UTC and relative days.\n"
"  Date Math: click the expression field or switch to the view to focus;\n"
"  Enter/Evaluate runs it; Esc leaves the field, then clears input/error;\n"
"  Up/Down in the field load older/newer history expressions; Left/Right/\n"
"  Home/End/Backspace/Delete edit; Clear empties the field. History rows:\n"
"  click or Up/Down/PageUp/PageDown/Home/End select; Enter loads the selected\n"
"  expression into the field; wheel scrolls history; up to 20 results kept.\n"
"  Timer: Space/Start Pause toggles the stopwatch; L/Lap takes a lap (splits\n"
"  and totals, most recent 20 kept); R/Reset clears. Mouse buttons mirror\n"
"  these. The elapsed time updates every 100 ms while running.\n"
"  Ctrl+G / Today            Switch to Calendar and select today (UTC)\n"
"  Ctrl+C / Copy             Copy selected date, selected result, or elapsed time\n"
"  Ctrl+Q or window close    Quit (nothing is written except --render)\n"
"\n"
"CLI exit codes: 0 success, 1 expression evaluation error (stderr), 2 bad usage.\n"
"All GUI dates/times are UTC; fixed offsets are applied explicitly. No file\n"
"is read or written; --render only writes the PNG.\n");
}

static int parse_size_arg(const char *v, long long lo, long long hi, int *out)
{
    long long n = 0;
    if (pc_parse_i64(v, &n) != 0 || n < lo || n > hi) return -1;
    *out = (int)n;
    return 0;
}

static int parse_view_arg(const char *v)
{
    if (!strcmp(v, "calendar")) return DP_VIEW_CAL;
    if (!strcmp(v, "math")) return DP_VIEW_MATH;
    if (!strcmp(v, "timer")) return DP_VIEW_TIMER;
    return -1;
}

static void app_free(DpApp *s)
{
    if (!s) return;
    for (int i = 0; i < DP_HIST_MAX; i++) {
        free(s->hist[i].expr);
        s->hist[i].expr = NULL;
    }
}

int main(int argc, char **argv)
{
    const char *eval_expr = NULL;
    const char *gui_expr = NULL;
    const char *date_arg = NULL;
    int view = DP_VIEW_CAL;
    int view_set = 0;
    int dark = 0;
    const char *render_out = NULL;
    int width = 1200, height = 800;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("datepretty 1.0\n"); return 0; }
        if (!strcmp(a, "--eval") || !strcmp(a, "--view") || !strcmp(a, "--date") ||
            !strcmp(a, "--expr") || !strcmp(a, "--theme") || !strcmp(a, "--render") ||
            !strcmp(a, "--width") || !strcmp(a, "--height")) {
            if (i + 1 >= argc) { fprintf(stderr, "datepretty: %s needs a value\n", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--eval")) eval_expr = v;
            else if (!strcmp(a, "--expr")) {
                if (strlen(v) >= DP_INPUT_MAX) { fprintf(stderr, "datepretty: expression is too long\n"); return 2; }
                gui_expr = v;
            } else if (!strcmp(a, "--date")) date_arg = v;
            else if (!strcmp(a, "--view")) {
                view = parse_view_arg(v);
                if (view < 0) { fprintf(stderr, "datepretty: --view must be calendar, math or timer\n"); return 2; }
                view_set = 1;
            } else if (!strcmp(a, "--theme")) {
                if (!strcmp(v, "dark")) dark = 1;
                else if (!strcmp(v, "light")) dark = 0;
                else { fprintf(stderr, "datepretty: --theme must be light or dark\n"); return 2; }
            } else if (!strcmp(a, "--render")) render_out = v;
            else if (!strcmp(a, "--width")) {
                if (parse_size_arg(v, 940, 8192, &width) != 0) {
                    fprintf(stderr, "datepretty: --width must be 940..8192\n"); return 2;
                }
            } else if (!strcmp(a, "--height")) {
                if (parse_size_arg(v, 620, 8192, &height) != 0) {
                    fprintf(stderr, "datepretty: --height must be 620..8192\n"); return 2;
                }
            }
            continue;
        }
        if (!strncmp(a, "--eval=", 7)) { eval_expr = a + 7; continue; }
        if (!strncmp(a, "--expr=", 7)) {
            if (strlen(a + 7) >= DP_INPUT_MAX) { fprintf(stderr, "datepretty: expression is too long\n"); return 2; }
            gui_expr = a + 7;
            continue;
        }
        if (!strncmp(a, "--date=", 7)) { date_arg = a + 7; continue; }
        if (!strncmp(a, "--view=", 7)) {
            view = parse_view_arg(a + 7);
            if (view < 0) { fprintf(stderr, "datepretty: --view must be calendar, math or timer\n"); return 2; }
            view_set = 1;
            continue;
        }
        if (!strncmp(a, "--theme=", 8)) {
            if (!strcmp(a + 8, "dark")) dark = 1;
            else if (!strcmp(a + 8, "light")) dark = 0;
            else { fprintf(stderr, "datepretty: --theme must be light or dark\n"); return 2; }
            continue;
        }
        if (!strncmp(a, "--render=", 9)) { render_out = a + 9; continue; }
        if (!strncmp(a, "--width=", 8)) {
            if (parse_size_arg(a + 8, 940, 8192, &width) != 0) {
                fprintf(stderr, "datepretty: --width must be 940..8192\n"); return 2;
            }
            continue;
        }
        if (!strncmp(a, "--height=", 9)) {
            if (parse_size_arg(a + 9, 620, 8192, &height) != 0) {
                fprintf(stderr, "datepretty: --height must be 620..8192\n"); return 2;
            }
            continue;
        }
        fprintf(stderr, "datepretty: unexpected argument %s (try --help)\n", a);
        return 2;
    }

    CivilDate initial;
    if (date_arg) {
        if (date_parse(date_arg, &initial) != 0) {
            fprintf(stderr, "datepretty: --date must be YYYY-MM-DD (year 1..9999)\n");
            return 2;
        }
    } else {
        initial.y = 1970; initial.m = 1; initial.d = 1;
    }
    if (eval_expr) {
        if (gui_expr || date_arg || render_out || view_set) {
            fprintf(stderr, "datepretty: --eval cannot be combined with --expr/--date/--view/--render\n");
            return 2;
        }
        DateResult r;
        char err[240] = "";
        if (date_eval(eval_expr, (int64_t)time(NULL), &r, err, sizeof(err)) != 0) {
            fprintf(stderr, "datepretty: %s\n", err[0] ? err : "invalid expression");
            return 1;
        }
        char out[80];
        dp_result_text(&r, out, sizeof(out));
        printf("%s\n", out);
        return 0;
    }

    DpApp *s = (DpApp *)calloc(1, sizeof(DpApp));
    if (!s) { fprintf(stderr, "datepretty: out of memory\n"); return 1; }
    dp_refresh_now(s);
    s->sel = s->today;
    if (date_arg) s->sel = initial;
    s->dark = dark;
    s->view = view;
    s->input_focus = 0;
    s->sel_hist = -1;
    if (gui_expr) {
        s->view = DP_VIEW_MATH;
        input_set(s, gui_expr);
        s->input_focus = 0;
    } else if (view == DP_VIEW_MATH) {
        s->input_focus = 1;
    }
    if (s->sel.y < 1) s->sel = s->today;

    if (font_init(NULL) != 0) {
        fprintf(stderr, "datepretty: could not load fonts\n");
        app_free(s); free(s);
        return 1;
    }
    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "datepretty";
    spec.brand_glyph = "dt";
    spec.width = width;
    spec.height = height;
    spec.min_width = 940;
    spec.min_height = 620;
    spec.dark = s->dark;
    spec.tick_ms = 100;
    spec.user = s;
    spec.on_draw = cb_draw;
    spec.on_key = cb_key;
    spec.on_click = cb_click;
    spec.on_release = cb_release;
    spec.on_move = cb_move;
    spec.on_wheel = cb_wheel;
    spec.on_resize = cb_resize;
    spec.on_tick = cb_tick;
    spec.on_button = cb_button;

    PuiApp ui;
    if (pui_app_init(&ui, &spec) != 0) {
        fprintf(stderr, "datepretty: could not initialize UI\n");
        app_free(s); free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, DP_BTN_TODAY, "Today", "Ctrl+G", PUI_BTN_NORMAL);
    pui_add_button(&ui, DP_BTN_COPY, "Copy", "Ctrl+C", PUI_BTN_PRIMARY);
    dp_layout(s, &ui);
    dp_update_labels(s, &ui);
    dp_update_status_right(s, &ui);
    if (gui_expr) {
        dp_eval(s, &ui);
    } else if (s->view == DP_VIEW_CAL) {
        dp_status(&ui, 3.0, "Today is %s, %04d-%02d-%02d (UTC)",
                  dp_weekday_name(date_weekday(s->today.y, s->today.m, s->today.d)),
                  s->today.y, s->today.m, s->today.d);
    } else if (s->view == DP_VIEW_MATH) {
        dp_status(&ui, 3.0, "Enter a date expression \xE2\x80\x94 e.g. 2026-01-31 + 1 month");
    } else {
        dp_status(&ui, 3.0, "Stopwatch ready \xE2\x80\x94 Space starts");
    }

    int rc = 0;
    if (render_out) {
        pui_mark_dirty(&ui);
        rc = pui_render_png(&ui, render_out) == 0 ? 0 : 1;
    } else {
        rc = pui_run(&ui);
    }
    pui_app_shutdown(&ui);
    app_free(s);
    free(s);
    font_shutdown();
    return rc;
}
