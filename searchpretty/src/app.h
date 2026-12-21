/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - shared state and declarations for searchpretty. */
#ifndef SEARCH_APP_H
#define SEARCH_APP_H

#include "pui.h"
#include "search.h"

#include <stddef.h>

#define SP_PREVIEW_LINES 13
#define SP_PREVIEW_CONTEXT 6
#define SP_ROW_H 40.0f
#define SP_PV_LINE_H 19.0f

enum {
    SP_BTN_FOLDER = 1,
    SP_BTN_RESCAN = 2,
    SP_BTN_OPEN = 3
};

enum {
    SP_FOCUS_QUERY = 0,
    SP_FOCUS_RESULTS = 1
};

enum {
    SP_PROMPT_NONE = 0,
    SP_PROMPT_FILES,
    SP_PROMPT_SIZE,
    SP_PROMPT_DATE
};

typedef struct {
    int lineno;
    char *text;
    int cut_pre, cut_post;
    int match_start, match_len; /* display offsets inside text; -1 = no highlight */
} SpPvLine;

typedef struct {
    PuiRect card;
    PuiRect r_text, r_glob, r_regex, r_case, r_files, r_size, r_date, r_reset;
    PuiRect query_rect, results_panel, preview_panel;
    float list_y;
    int rows_visible;
    float preview_body_y;
} SpLayout;

typedef struct App {
    char root[SE_PATH_MAX];
    char size_input[80];
    char date_input[80];
    SeOptions opt;
    SeResults res;

    int sel, scroll;
    int focus;                  /* SP_FOCUS_QUERY / SP_FOCUS_RESULTS */
    size_t qcursor;
    int pending_search;
    double search_due;
    int prompt_target;

    int dark;
    int child_pid;
    char exe_dir[SE_PATH_MAX];

    /* preview */
    int preview_state;          /* 0 none, 1 ok, -1 error */
    char preview_error[300];
    int preview_hit;
    SpPvLine pv[SP_PREVIEW_LINES];
    int npv;

    double last_click_ms;
    int last_click_idx;
    SpLayout L;
} App;

void sp_layout(App *s, PuiApp *ui);
void sp_draw(App *s, PuiApp *ui);
void sp_update_labels(App *s, PuiApp *ui);
void sp_update_status_right(App *s, PuiApp *ui);
void sp_show_error(PuiApp *ui, const char *title, const char *msg);
void sp_set_status(PuiApp *ui, double seconds, const char *fmt, ...);

#endif /* SEARCH_APP_H */
