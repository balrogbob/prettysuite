/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - docpretty state, layout, editor/preview behavior and CLI. */
#ifndef DOC_APP_H
#define DOC_APP_H

#include "doc.h"
#include "layout.h"
#include "pui.h"

#define DOC_PATH_MAX 1024

typedef struct {
    PuiRect card;
    PuiRect ed_panel, ed_header, ed_body;
    PuiRect pv_panel, pv_header, pv_body;
    PuiRect insp_panel;
    PuiRect ed_scroll_track, pv_scroll_track;
    float line_h;
    float char_w;
    int ed_vis_lines;
} DocLayout;

typedef struct {
    Doc doc;
    char path[DOC_PATH_MAX];
    int ed_top_line;
    float ed_hscroll;
    int preview_scroll;
    int ed_drag;
    MdDoc *md;
    Layout layout;
    int layout_valid;
    int layout_dirty;
    float layout_width;
    char layout_base[DOC_PATH_MAX];
    char preview_error[200];
    int prompt_mode;            /* DOC_PROMPT_* */
    int pending;                /* DOC_PENDING_* */
    char pending_path[DOC_PATH_MAX];
    char last_error[300];
    int dark;
    char find_text[512];        /* last Ctrl+F / Ctrl+H literal search */
    char replace_text[512];     /* last replace-all replacement */
    DocLayout L;
} DocApp;

enum { DOC_BTN_OPEN = 1, DOC_BTN_SAVE = 2, DOC_BTN_EXPORT = 3 };
enum { DOC_PROMPT_NONE = 0, DOC_PROMPT_SAVE_AS = 1, DOC_PROMPT_EXPORT = 2, DOC_PROMPT_FIND = 3, DOC_PROMPT_REPLACE_FIND = 4, DOC_PROMPT_REPLACE_WITH = 5 };
enum { DOC_PENDING_NONE = 0, DOC_PENDING_NEW = 1, DOC_PENDING_OPEN = 2, DOC_PENDING_QUIT = 3 };

void doc_app_layout(DocApp *a, PuiApp *ui);
void doc_app_preview_rebuild(DocApp *a, PuiApp *ui, float width);
void doc_app_draw(DocApp *a, PuiApp *ui);
void doc_app_update_labels(DocApp *a, PuiApp *ui);
void doc_app_update_status_right(DocApp *a, PuiApp *ui);
void doc_status(PuiApp *ui, double seconds, const char *fmt, ...);

#endif /* DOC_APP_H */
