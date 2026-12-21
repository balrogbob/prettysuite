/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* sheetapp.h - tablepretty spreadsheet face: UI state, layout, callbacks and CLI. */
#ifndef TP_SHEETAPP_H
#define TP_SHEETAPP_H

#include "pui.h"
#include "sheet.h"

#include <stddef.h>

#define SH_APP_PATH_MAX 2048
#define SH_APP_UNDO_MAX 24
#define SH_APP_EDIT_MAX 4096

enum { SHUI_BTN_OPEN = 1, SHUI_BTN_SAVE = 2, SHUI_BTN_SAVEAS = 3 };
enum {
    SHUI_DRAG_NONE = 0,
    SHUI_DRAG_VSCROLL = 1,
    SHUI_DRAG_HSCROLL = 2,
    SHUI_DRAG_CELLS = 3,
    SHUI_DRAG_COLW = 4,
    SHUI_DRAG_ROWH = 5
};

typedef struct {
    PuiRect card;
    PuiRect r_add_row, r_del_row, r_add_col, r_del_col;
    PuiRect r_fmt_gen, r_fmt_text, r_fmt_num, r_fmt_date;
    PuiRect r_add_sheet, r_rename_sheet, r_del_sheet;
    PuiRect r_ref, r_formula;
    PuiRect grid_panel;
    PuiRect vscroll_track, vscroll_thumb, hscroll_track, hscroll_thumb;
    PuiRect tab_rects[SH_MAX_SHEETS];
    float gx, gy, inner_w, inner_h;
    float col_x0, body_x, body_y, usable_w, usable_h;
    float gutter_w, header_h;
    float total_w, total_h, max_scroll_x, max_scroll_y;
    int first_row, last_row, first_col, last_col;
    float vscroll_grab, hscroll_grab;
    int resize_index, resize_start_px, resize_orig_px, resize_changed;
} SheetLayout;

typedef struct {
    ShDoc doc;
    char action[64];
} SheetUndoSnap;

typedef struct SheetApp {
    ShDoc doc;
    char path[SH_APP_PATH_MAX];
    int dirty;
    SheetUndoSnap undo[SH_APP_UNDO_MAX];
    int undo_count, undo_cur, undo_saved;
    int cur_r, cur_c, end_r, end_c;
    int editing;
    char edit[SH_APP_EDIT_MAX];
    size_t edit_len, edit_cursor;
    float scroll_x, scroll_y;
    int *colpx, *rowpx; /* prefix pixel sums for the active sheet */
    int colpx_cap, rowpx_cap;
    int drag_mode;
    double last_click_ms;
    int last_click_r, last_click_c;
    int dark;
    SheetLayout L;
} SheetApp;

void sheet_app_layout(SheetApp *s, PuiApp *ui);
void sheet_app_draw(SheetApp *s, PuiApp *ui);
void sheet_app_ensure_visible(SheetApp *s, PuiApp *ui);
void sheet_sel_bounds(const SheetApp *s, int *r0, int *c0, int *r1, int *c1);
void sheet_update_labels(SheetApp *s, PuiApp *ui);
void sheet_update_status_right(SheetApp *s, PuiApp *ui);
void sheet_status(PuiApp *ui, double seconds, const char *fmt, ...);
void sheet_error(PuiApp *ui, const char *title, const char *msg);

/* Returns 1 when arguments ask for the spreadsheet face (--sheet, --mode
 * sheet/--mode=sheet, or a positional .ptable file). */
int sheet_args_requested(int argc, char **argv);
int sheet_cli_main(int argc, char **argv);

#endif /* TP_SHEETAPP_H */
