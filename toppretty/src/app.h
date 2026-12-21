/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - toppretty: process viewer state, layout, callbacks and CLI. */
#ifndef TOP_APP_H
#define TOP_APP_H

#include "pui.h"
#include "top.h"

#define TOP_APP_FILTER_MAX 256
#define TOP_APP_CMD_MAX 512

typedef struct TopLayout {
    PuiRect card;
    PuiRect r_tree, r_term, r_kill, r_hup, r_int;
    PuiRect query_rect, r_clear_filter;
    PuiRect list_panel, insp_panel, header_rect, list_body;
    PuiRect vscroll_track, vscroll_thumb;
    PuiRect h_pid, h_user, h_cpu, h_mem, h_rss, h_cmd;
    float row_h;
    int visible_rows;
} TopLayout;

typedef struct {
    int pid;
    int depth;
} TopRow;

typedef struct TopApp {
    TopModel model;
    TopRow *rows;
    int nrows, rowcap;
    int sort_key, sort_desc;
    int tree;
    char filter[TOP_APP_FILTER_MAX];
    size_t fcursor;
    int filter_focus;
    int sel;
    int scroll_row;
    int paused;
    int interval_ms;
    double last_refresh_ms;
    int root_explicit;
    int pending_pid, pending_sig;
    int drag_mode;
    double vscroll_grab;
    int dark;
    TopLayout L;
} TopApp;

enum { TOP_BTN_REFRESH = 1, TOP_BTN_PAUSE = 2 };
enum { TOP_DRAG_NONE = 0, TOP_DRAG_VSCROLL = 1 };

void top_app_layout(TopApp *s, PuiApp *ui);
void top_app_draw(TopApp *s, PuiApp *ui);
void top_app_update_labels(TopApp *s, PuiApp *ui);
void top_app_update_status_right(TopApp *s, PuiApp *ui);
void top_app_rebuild_rows(TopApp *s, PuiApp *ui, int reset_view);
void top_app_refresh(TopApp *s, PuiApp *ui);
void top_app_ensure_visible(TopApp *s);
void top_status(PuiApp *ui, double seconds, const char *fmt, ...);
void top_show_error(PuiApp *ui, const char *title, const char *msg);

#endif /* TOP_APP_H */
