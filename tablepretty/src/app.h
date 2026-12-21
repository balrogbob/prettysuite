/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - shared state and declarations for tablepretty. */
#ifndef TP_APP_H
#define TP_APP_H

#include "table.h"
#include "pui.h"

#include <stddef.h>
#include <stdint.h>

#define TP_PATH_MAX 2048
#define TP_QUERY_MAX 256
#define TP_UNDO_MAX 24

enum { TP_FOCUS_GRID = 0, TP_FOCUS_QUERY = 1 };
enum { TP_BTN_OPEN = 1, TP_BTN_SAVE = 2, TP_BTN_SAVE_AS = 3 };

typedef struct {
    PuiRect card;
    PuiRect r_sort_asc, r_sort_desc, r_unique, r_keep, r_delete, r_join, r_copy, r_paste;
    PuiRect query_field, r_scope, r_clear;
    PuiRect grid_panel, insp_panel;
    PuiRect header_row, body_rect;
    PuiRect vscroll_track, vscroll_thumb, hscroll_track, hscroll_thumb;
    float header_x, header_y, header_h;
    float body_x, body_y, row_h, gutter_w;
    float col_x0, usable_w, usable_h;
    int visible_rows;
    int show_vscroll, show_hscroll;
    float total_col_w, max_scroll_x;
    double vscroll_grab, hscroll_grab;
} TpLayout;

typedef struct {
    Table table;
    char action[64];
} TpUndoSnap;

typedef struct App {
    Table table;
    char path[TP_PATH_MAX];
    char delimiter;         /* chosen import/export delimiter */
    int default_header;     /* whether opened files get a header row */
    char query[TP_QUERY_MAX];
    size_t qcursor;
    int focus;
    int scope_column;       /* 0 = all columns, 1 = selected column */
    int filter_col;         /* column captured for the active scoped filter */
    int *view;              /* visible absolute data-row indices */
    int nview;
    int view_cap;
    int sel_row;            /* index into view, or 0 */
    int sel_col;
    int col_selected;
    float scroll_x;
    int scroll_row;
    int sort_col;
    int sort_dir;           /* 1 ascending, -1 descending, 0 none */
    int dirty;
    TpUndoSnap undo[TP_UNDO_MAX];
    int undo_count;
    int undo_cur;
    int undo_saved;
    int *colw;
    int ncols_w;
    int widths_dirty;
    int dark;
    int drag_mode;          /* 0 none, 1 vertical scrollbar, 2 horizontal scrollbar */
    double last_click_ms;
    int last_click_col;
    TpLayout L;
} App;

void tp_app_layout(App *s, PuiApp *ui);
void tp_app_draw(App *s, PuiApp *ui);
void tp_update_labels(App *s, PuiApp *ui);
void tp_update_status_right(App *s, PuiApp *ui);
void tp_error(PuiApp *ui, const char *title, const char *msg);
void tp_status(PuiApp *ui, double seconds, const char *fmt, ...);
void tp_app_rebuild_view(App *s);
void tp_ensure_widths(App *s);
void tp_ensure_visible(App *s, PuiApp *ui);
void tp_column_label(const App *s, int col, char *out, size_t cap);
int tp_cell_matches(const App *s, int abs_row, int col);

#endif /* TP_APP_H */
