/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - jsonpretty: state, layout, tree/source/diff views and CLI. */
#ifndef JSON_APP_H
#define JSON_APP_H

#include "json.h"
#include "pui.h"

#define JP_APP_PATH_MAX 2048
#define JP_QUERY_MAX 512

enum { JP_VIEW_TREE = 0, JP_VIEW_SOURCE = 1, JP_VIEW_DIFF = 2 };

typedef struct {
    JNode *node;
    int depth;
} JRow;

typedef struct {
    PuiRect card;
    PuiRect r_tree, r_source, r_diff, r_indent;
    PuiRect query_rect, r_clear_query;
    PuiRect list_panel, insp_panel, header_rect, list_body;
    PuiRect vscroll_track, vscroll_thumb;
    PuiRect h_status, h_path, h_change;
    float row_h, status_w, path_w, change_off, change_w;
    int visible_rows;
    int has_header;
} JsonLayout;

typedef struct {
    JsonDoc doca, docb;
    char patha[JP_APP_PATH_MAX];
    char pathb[JP_APP_PATH_MAX];
    int have_a;             /* doca.root != NULL */
    int have_b;             /* docb.root != NULL */
    char erra[300];
    char errb[300];
    int view;               /* JP_VIEW_* */
    int indent;             /* 2, 4, or -1 for tab */
    JRow *rows;
    int nrows, rowcap;
    int sel;                /* tree row */
    int dsel;               /* diff row */
    int scroll_row;
    int query_focus;
    char query[JP_QUERY_MAX];
    size_t qcursor;
    char *source;
    size_t source_len;
    int *line_off;
    int *line_len;
    int nlines;
    int src_match_line;
    int keys_sorted;        /* 0 original, 1 ascending, -1 descending */
    JsonDiffList diffs;
    int drag_mode;
    double vscroll_grab;
    int dark;
    JsonLayout L;
} JsonApp;

enum { JP_BTN_OPEN = 1, JP_BTN_COMPARE = 2, JP_BTN_COPY = 3 };
enum { JP_DRAG_NONE = 0, JP_DRAG_VSCROLL = 1 };

void json_app_layout(JsonApp *s, PuiApp *ui);
void json_app_draw(JsonApp *s, PuiApp *ui);
void json_app_update_labels(JsonApp *s, PuiApp *ui);
void json_app_update_status_right(JsonApp *s, PuiApp *ui);
void json_status(PuiApp *ui, double seconds, const char *fmt, ...);
void json_show_error(PuiApp *ui, const char *title, const char *msg);

#endif /* JSON_APP_H */
