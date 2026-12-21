/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* fileapp.h - shared state and UI declarations for filepretty. */
#ifndef FILE_APP_H
#define FILE_APP_H

#include "fileops.h"
#include "preview.h"
#include "pui.h"

#include <stddef.h>
#include <stdint.h>

#define FP_PATH_MAX 2048
#define FP_FILTER_MAX 160
#define FP_RECENT_MAX 8
#define FP_HIST_MAX 24
#define FP_ROW_H 26.0f
#define FP_PANE_COUNT 2

enum {
    FP_BTN_NEW_FOLDER = 1,
    FP_BTN_NEW_FILE = 2,
    FP_BTN_DELETE = 3
};

enum {
    FP_PEND_NONE = 0,
    FP_PEND_COPY_OVERWRITE,
    FP_PEND_MOVE_OVERWRITE,
    FP_PEND_DELETE,
    FP_PEND_CHMOD
};

enum { FP_POPUP_NONE = 0, FP_POPUP_RECENT = 1 };

typedef struct {
    char **v;
    int n, cap;
} FpPathList;

typedef struct {
    char path[FP_PATH_MAX];
    FListing list;
    int *view;
    int nview, view_cap;
    unsigned char *marks;
    int marks_cap;
    int mark_count;
    int sel, scroll;
    char filter[FP_FILTER_MAX];
    char back[FP_HIST_MAX][FP_PATH_MAX];
    int nback;
    char fwd[FP_HIST_MAX][FP_PATH_MAX];
    int nfwd;

    PuiRect rect, header, list_area, colhdr;
    PuiRect r_up, r_home;
    float mark_x, name_x, size_right, mod_right;
    int rows_visible;
} FpPane;

typedef struct App {
    FpPane panes[FP_PANE_COUNT];
    int active;
    PreviewData preview;

    FpPathList pend_paths;
    int pend_kind;
    char pend_dst[FP_PATH_MAX];
    char pend_src[FP_PATH_MAX];
    char pend_name[FO_NAME_MAX];
    unsigned pend_mode;
    int pend_pane;
    int pend_dest_pane;

    FJob *job;
    char job_label[32];
    int job_dest_pane;

    char recent[FP_RECENT_MAX][FP_PATH_MAX];
    int nrecent;
    int popup;
    int popup_sel;
    PuiRect popup_rect;
    float popup_list_y;

    PuiRect card;
    PuiRect r_copy, r_move, r_rename, r_delete, r_chmod, r_path, r_recent, r_filter;
    PuiRect preview_rect;

    int prompt_pane;
    int rename_pane;
    char rename_src[FP_PATH_MAX];
    char rename_old[FO_NAME_MAX];

    double last_click_ms;
    int last_click_pane;
    int last_click_row;
} App;

void fp_layout(App *s, PuiApp *ui);
void fp_draw(App *s, PuiApp *ui);
void fp_update_labels(App *s, PuiApp *ui);
void fp_update_status_right(App *s, PuiApp *ui);
void fp_show_error(PuiApp *ui, const char *title, const char *msg);
void fp_set_status(PuiApp *ui, double seconds, const char *fmt, ...);

int fp_pane_selected_index(App *s, int pi);
FEntry *fp_active_entry(App *s);

#endif /* FILE_APP_H */
