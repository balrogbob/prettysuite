/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - logpretty: log viewer state, layout, input callbacks and CLI. */
#ifndef LOG_APP_H
#define LOG_APP_H

#include "log.h"
#include "pui.h"

#define LOG_APP_PATH_MAX 2048
#define LOG_APP_QUERY_MAX 256

typedef struct LogLayout {
    PuiRect card;
    PuiRect r_all, r_err, r_warn, r_info, r_debug, r_bottom;
    PuiRect query_rect, r_clear_filter;
    PuiRect list_panel, insp_panel, header_rect, list_body;
    PuiRect vscroll_track, vscroll_thumb;
    float gap, row_h, gutter_w, bar_w, text_off;
    int visible_rows;
} LogLayout;

typedef struct LogApp {
    LogStore store;
    int *view;
    int nview, view_cap;
    int cnt_err, cnt_warn, cnt_info, cnt_debug;
    unsigned mask;
    char query[LOG_APP_QUERY_MAX];
    size_t qcursor;
    int query_focus;
    char path[LOG_APP_PATH_MAX];
    int loaded;
    int follow;
    int auto_scroll;
    int sel;          /* row index in view */
    int scroll_row;   /* first view row shown */
    int drag_mode;
    double vscroll_grab;
    int tail_lines;
    int load_all;
    char follow_err[192];
    int dark;
    LogLayout L;
} LogApp;

enum { LOG_BTN_OPEN = 1, LOG_BTN_RELOAD = 2, LOG_BTN_FOLLOW = 3 };
enum { LOG_DRAG_NONE = 0, LOG_DRAG_VSCROLL = 1 };

void log_app_layout(LogApp *s, PuiApp *ui);
void log_app_draw(LogApp *s, PuiApp *ui);
void log_app_update_labels(LogApp *s, PuiApp *ui);
void log_app_update_status_right(LogApp *s, PuiApp *ui);
void log_app_rebuild_view(LogApp *s, PuiApp *ui);
void log_app_ensure_visible(LogApp *s);
void log_app_load_path(LogApp *s, PuiApp *ui, const char *path, int show_modal);
void log_status(PuiApp *ui, double seconds, const char *fmt, ...);
void log_show_error(PuiApp *ui, const char *title, const char *msg);

#endif /* LOG_APP_H */
