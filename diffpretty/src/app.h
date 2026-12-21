/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - shared state and declarations for diffpretty. */
#ifndef DIFF_APP_H
#define DIFF_APP_H

#include "dircmp.h"
#include "diff.h"
#include "pui.h"

#include <stddef.h>
#include <stdint.h>

#define DP_PATH_MAX 2048
#define DP_ROW_H 17.0f
#define DP_DIR_ROW_H 26.0f

enum {
    DP_BTN_OPEN_LEFT = 1,
    DP_BTN_OPEN_RIGHT = 2,
    DP_BTN_SAVE = 3
};

enum {
    DP_PEND_NONE = 0,
    DP_PEND_CLOSE,
    DP_PEND_OPEN_LEFT_PICK,
    DP_PEND_OPEN_RIGHT_PICK,
    DP_PEND_DIR_PICK,
    DP_PEND_BACK_LIST,
    DP_PEND_OPEN_ROW
};

typedef struct {
    int kind;          /* 0 equal, 1 delete/left, 2 insert/right */
    int left_line;     /* left line index, or -1 */
    int right_line;    /* right line index, or -1 */
    int row_index;     /* index into diff.rows */
    int chunk_index;   /* change chunk index, or -1 */
} DULine;

typedef struct App {
    /* Files in the current comparison (file mode or directory detail). */
    char left_path[DP_PATH_MAX];
    char right_path[DP_PATH_MAX];
    int loaded_left, loaded_right;
    int left_exists, right_exists;
    int left_dirty, right_dirty;
    /* Directory comparison state. */
    char left_dir[DP_PATH_MAX];
    char right_dir[DP_PATH_MAX];
    int dir_mode;       /* both roots are folders */
    int in_dir_detail;  /* showing one file pair from the directory list */
    int ddir_valid;
    DDList ddir;
    int dir_sel, dir_scroll, dir_rows_visible;
    /* Current file comparison. */
    DResult diff;
    int diff_ready;
    int ignore_ws;
    int view_unified;   /* 0 side-by-side, 1 unified */
    int cur_chunk;      /* current change chunk, -1 when identical */
    int scroll;         /* first visible display row (side) / unified line */
    int rows_visible;
    DULine *ulines;
    int nulines;
    int *uchunk_start;
    int nuchunk;
    int rows_total;     /* rows in current view (side rows or unified lines) */

    /* Layout. */
    PuiRect card;
    PuiRect r_swap, r_view, r_iws, r_prev, r_next, r_copy_lr, r_copy_rl, r_dir, r_list;
    PuiRect panel, text_area;

    /* Pending action across discard confirmation / picker stages. */
    int pending_kind;
    int pending_row;
    char pending_dir_left[DP_PATH_MAX];
    int pick_side;      /* 0 left, 1 right */
    char diff_msg[256];
    double last_click_ms;
    int last_click_row;
} App;

void dp_layout(App *s, PuiApp *ui);
void dp_draw(App *s, PuiApp *ui);
void dp_update_labels(App *s, PuiApp *ui);
void dp_update_status_right(App *s, PuiApp *ui);
void dp_show_error(PuiApp *ui, const char *title, const char *msg);
void dp_set_status(PuiApp *ui, double seconds, const char *fmt, ...);
void dp_summary_text(App *s, char *buf, size_t cap);

#endif /* DIFF_APP_H */
