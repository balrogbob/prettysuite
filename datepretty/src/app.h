/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - datepretty state, layout, calendar/date-math/timer views and CLI. */
#ifndef DATE_APP_H
#define DATE_APP_H

#include "date.h"
#include "pui.h"

#define DP_INPUT_MAX 256
#define DP_HIST_MAX 20
#define DP_LAPS_MAX 20

enum { DP_VIEW_CAL = 0, DP_VIEW_MATH = 1, DP_VIEW_TIMER = 2 };

typedef struct {
    char *expr;
    DateResult res;
} DpHist;

typedef struct {
    double split_ms;
    double total_ms;
} DpLap;

typedef struct {
    PuiRect card;
    PuiRect r_cal, r_math, r_timer;
    PuiRect input_rect, r_eval, r_clear_input;
    PuiRect main_panel, insp_panel;
    PuiRect cal_prev, cal_next, cal_grid;
    float cal_cell_w, cal_cell_h;
    PuiRect math_result, math_hist_header, math_hist_body;
    PuiRect vscroll_track, math_scroll_thumb;
    float hist_row_h;
    int math_vis_rows;
    PuiRect timer_display, r_timer_toggle, r_timer_lap, r_timer_reset;
    PuiRect timer_lap_header, timer_lap_body;
    float timer_lap_row_h;
    int timer_vis_rows;
} DpLayout;

typedef struct {
    int64_t now_utc;
    double now_ms;
    CivilDate today;
    CivilDate sel;
    int view;
    char input[DP_INPUT_MAX];
    size_t cursor;
    int input_focus;
    DpHist hist[DP_HIST_MAX];
    int nhist;
    int sel_hist;
    int hist_scroll;
    char err[240];
    int has_err;
    int hist_drag;          /* 1 while dragging math history/scrollbar */
    double hist_grab;
    int running;
    double accum_ms;
    double start_ms;
    DpLap laps[DP_LAPS_MAX];
    int nlaps;
    int lap_count;
    int dark;
    DpLayout L;
} DpApp;

enum { DP_BTN_TODAY = 1, DP_BTN_COPY = 2 };

void dp_layout(DpApp *s, PuiApp *ui);
void dp_draw(DpApp *s, PuiApp *ui);
void dp_update_labels(DpApp *s, PuiApp *ui);
void dp_update_status_right(DpApp *s, PuiApp *ui);
void dp_status(PuiApp *ui, double seconds, const char *fmt, ...);
double dp_timer_elapsed(const DpApp *s);
void dp_timer_format_ms(double ms, char *out, size_t cap);
const char *dp_weekday_name(int wd);
const char *dp_weekday_short(int wd);
const char *dp_month_name(int m);
void dp_refresh_now(DpApp *s);

#endif /* DATE_APP_H */
