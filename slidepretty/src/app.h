/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - slidepretty state, layout, editor/presenter behavior and CLI. */
#ifndef SLIDE_APP_H
#define SLIDE_APP_H

#include "deck.h"
#include "doc.h"
#include "layout.h"
#include "pui.h"

#define SLIDE_PATH_MAX 1024

typedef struct {
    PuiRect card;
    PuiRect side_panel, side_header, side_body;
    PuiRect side_btn_add, side_btn_del, side_btn_up, side_btn_down;
    PuiRect side_scroll_track;
    PuiRect canvas_panel, canvas_header, slide_rect;
    PuiRect source_panel, source_header, source_body, source_scroll_track;
    PuiRect insp_panel;
    PuiRect present_rect;
    float line_h, char_w;
    int ed_vis_lines;
    int slide_vis_rows;
} SlideLayout;

typedef struct {
    Deck deck;
    Doc ed;
    int cur;
    int slide_scroll;
    int ed_top_line;
    float ed_hscroll;
    int presenting;
    char path[SLIDE_PATH_MAX];
    char asset_base[SLIDE_PATH_MAX]; /* base for relative images in an imported unsaved deck */
    char *saved_deck;
    size_t saved_len;
    MdDoc *md;
    Layout layout;
    int layout_valid;
    int layout_dirty;
    float layout_width;
    int layout_dark;
    char layout_base[SLIDE_PATH_MAX];
    char preview_error[200];
    int ed_drag;
    int prompt_mode;
    int pending;
    char pending_path[SLIDE_PATH_MAX];
    char last_error[300];
    int dark;
    SlideLayout L;
} SlideApp;

enum { SLIDE_BTN_OPEN = 1, SLIDE_BTN_SAVE = 2, SLIDE_BTN_EXPORT = 3 };
enum { SLIDE_PROMPT_NONE = 0, SLIDE_PROMPT_SAVE_AS = 1, SLIDE_PROMPT_EXPORT = 2 };
enum { SLIDE_PENDING_NONE = 0, SLIDE_PENDING_NEW = 1, SLIDE_PENDING_OPEN = 2, SLIDE_PENDING_QUIT = 3 };

void slide_app_layout(SlideApp *a, PuiApp *ui);
void slide_app_preview_rebuild(SlideApp *a, PuiApp *ui, float width);
void slide_app_draw(SlideApp *a, PuiApp *ui);
void slide_app_update_labels(SlideApp *a, PuiApp *ui);
int slide_app_dirty(SlideApp *a);
void slide_app_update_status_right(SlideApp *a, PuiApp *ui);
void slide_status(PuiApp *ui, double seconds, const char *fmt, ...);

/* Headless slide image export: lay out every deck slide at width x height and
 * write slide-01.png, slide-02.png, ... in outdir. Works without a window/X
 * server (fonts must be initialized). Returns 0 on success; -1 with err text
 * for invalid deck/layout, directory or PNG write failures. */
int slide_export_deck_pngs(const Deck *deck, const char *base_dir, int dark,
                           const char *outdir, int width, int height, int *out_count,
                           char *err, size_t errcap);

#endif /* SLIDE_APP_H */
