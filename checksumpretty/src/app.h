/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - shared state and declarations for checksumpretty. */
#ifndef CHK_APP_H
#define CHK_APP_H

#include "chk.h"
#include "pui.h"

#include <stdio.h>

#define CHK_APP_PATH_MAX 2048
#define CHK_APP_BUFSZ 65536

enum { CHK_BTN_OPEN = 1, CHK_BTN_SAVE = 2, CHK_BTN_VERIFY = 3 };
enum { CHK_JOB_NONE = 0, CHK_JOB_HASH = 1, CHK_JOB_VERIFY = 2 };
enum { CHK_DRAG_NONE = 0, CHK_DRAG_VSCROLL = 1 };

typedef struct {
    PuiRect card;
    PuiRect r_add_files, r_add_folder, r_hash, r_verify, r_algo, r_clear;
    PuiRect info_bar, progress_rect;
    PuiRect list_panel, insp_panel;
    PuiRect list_header, list_body;
    PuiRect vscroll_track, vscroll_thumb;
    float col_status_x, col_path_x, col_size_x, col_digest_x;
    float status_w, path_w, size_w, digest_w, gap;
    float row_h;
    int visible_rows;
} ChkLayout;

typedef struct ChkApp {
    ChkList list;
    int algo;
    char manifest_path[CHK_APP_PATH_MAX];
    int sel;
    int scroll_row;
    int job_mode;
    int job_index;
    int job_reused;
    FILE *job_fp;
    ChkHash job_hash;
    unsigned char job_buf[CHK_APP_BUFSZ];
    uint64_t job_total, job_done;
    int job_cur_algo;
    int drag_mode;
    double vscroll_grab;
    double last_click_ms;
    int last_click_row;
    int dark;
    ChkLayout L;
} ChkApp;

void chk_app_layout(ChkApp *s, PuiApp *ui);
void chk_app_draw(ChkApp *s, PuiApp *ui);
void chk_app_update_labels(ChkApp *s, PuiApp *ui);
void chk_app_update_status_right(ChkApp *s, PuiApp *ui);
void chk_app_ensure_visible(ChkApp *s);
void chk_app_start_job(ChkApp *s, PuiApp *ui, int mode);
void chk_app_job_step(ChkApp *s, PuiApp *ui);
void chk_status(PuiApp *ui, double seconds, const char *fmt, ...);
void chk_show_error(PuiApp *ui, const char *title, const char *msg);

#endif /* CHK_APP_H */
