/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pui_internal.h - shared private state between pui.c and pui_modal.c. */
#ifndef PRETTYUI_PUI_INTERNAL_H
#define PRETTYUI_PUI_INTERNAL_H

#include "pui.h"
#include "pc.h"

typedef struct {
    char name[256];
    int is_dir;
    int special;      /* 0 normal, 1 "Use this folder", 2 ".." */
    long long size;
} PuiPickEntry;

typedef struct {
    Canvas bg;
    int bg_valid;
    int bg_dark;
    int bg_w, bg_h;

    PuiRect theme_rect;
    int theme_hover;

    /* single-line prompt */
    int prompt_open;
    char prompt_title[160];
    char prompt_hint[240];
    char prompt_text[1024];
    size_t prompt_len, prompt_cursor;
    PuiPromptFn prompt_fn;

    /* confirmation dialog */
    int confirm_open;
    char confirm_title[160];
    char confirm_msg[800];
    char confirm_label[48];
    int confirm_danger;
    PuiConfirmFn confirm_fn;
    PuiRect confirm_ok_rect, confirm_cancel_rect;
    int confirm_hover;   /* 0 none, 1 cancel, 2 ok */

    /* file/folder picker */
    int picker_open;
    char picker_title[160];
    char picker_dir[2048];
    char picker_filter[256];
    int picker_mode;
    PuiPickFn picker_fn;
    PuiPickEntry *entries;
    int nentries, centries;
    int selected, scroll;
    char **marks;
    int nmarks, cmark;
    char picker_msg[256];
    double picker_click_ms;
    int picker_click_idx;
    PuiRect picker_close_rect;
    PuiRect picker_use_rect;
} PuiPriv;

/* Implemented in pui_modal.c. */
void pui_modal_clear(PuiApp *a);
int pui_modal_active_i(PuiApp *a);
int pui_modal_key(PuiApp *a, unsigned int keysym, unsigned int state);
void pui_modal_click(PuiApp *a, int x, int y, int button);
void pui_modal_move(PuiApp *a, int x, int y);
void pui_modal_wheel(PuiApp *a, int x, int y, int delta, unsigned int state);
void pui_modal_draw(PuiApp *a);

#endif /* PRETTYUI_PUI_INTERNAL_H */
