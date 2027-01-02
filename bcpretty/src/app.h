/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - bcpretty state, layout, Calculator/Units views and CLI. */
#ifndef BC_APP_H
#define BC_APP_H

#include "calc.h"
#include "pui.h"

#define BCP_INPUT_MAX 256
#define BCP_HIST_MAX 20

enum { BCP_VIEW_CALC = 0, BCP_VIEW_UNITS = 1 };

typedef struct {
    char *expr;
    double value;
    char assigned[CALC_NAME_MAX];
} CalcHist;

typedef struct {
    char *expr;
    char out[120];
    int dim;
    int has_unit;
    char unit[24];
    double value;
    double base;
} UnitHist;

typedef struct {
    PuiRect card;
    PuiRect r_calc, r_units;
    PuiRect input_rect, r_eval, r_clear_input;
    PuiRect main_panel, insp_panel;
    PuiRect result_rect, hist_header, hist_body;
    PuiRect vscroll_track, scroll_thumb;
    float hist_row_h;
    int hist_vis_rows;
} BcLayout;

typedef struct {
    int view;
    char input[BCP_INPUT_MAX];
    size_t cursor;
    int input_focus;
    char err[240];
    int has_err;
    CalcVar vars[CALC_MAX_VARS];
    int nvars;
    double ans;
    int precision;
    CalcHist chist[BCP_HIST_MAX];
    int nchist;
    int csel;
    int cscroll;
    UnitHist uhist[BCP_HIST_MAX];
    int nuhist;
    int usel;
    int uscroll;
    int dark;
    BcLayout L;
} BcApp;

enum { BC_BTN_RESET = 1, BC_BTN_COPY = 2 };

void bc_layout(BcApp *s, PuiApp *ui);
void bc_draw(BcApp *s, PuiApp *ui);
void bc_update_labels(BcApp *s, PuiApp *ui);
void bc_update_status_right(BcApp *s, PuiApp *ui);
void bc_status(PuiApp *ui, double seconds, const char *fmt, ...);
int hist_count(const BcApp *s);
int *hist_sel_ptr(BcApp *s);
int *hist_scroll_ptr(BcApp *s);

#endif /* BC_APP_H */
