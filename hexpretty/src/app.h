/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - shared state and declarations for hexpretty. */
#ifndef HEX_APP_H
#define HEX_APP_H

#include "pui.h"

#include <stddef.h>
#include <stdint.h>

#define HP_PATH_MAX 2048
#define HP_MAX_FILE (32u * 1024u * 1024u)
#define HP_ROW_BYTES 16
#define HP_ROW_H 18.0f
#define HP_MAX_EDITS 4096
#define HP_MAX_PATTERN 256

enum {
    HP_BTN_OPEN = 1,
    HP_BTN_REVERT = 2,
    HP_BTN_SAVE = 3
};

enum {
    HP_PEND_NONE = 0,
    HP_PEND_CLOSE,
    HP_PEND_OPEN_PICK,
    HP_PEND_REVERT
};

typedef struct {
    size_t offset;
    char *note;
} HpAnnot;

typedef struct {
    size_t offset;
    uint8_t oldv, newv;
} HpEdit;

typedef struct App {
    uint8_t *data;
    size_t len;
    int have_file;
    char path[HP_PATH_MAX];
    long long mtime;
    int dirty;

    int edit_mode;
    int pending_nibble; /* -1 none, 0..15 high nibble typed */
    size_t cursor;
    int scroll;

    HpEdit *edits;
    int edit_count, edit_cap, edit_pos;

    HpAnnot *annots;
    int annot_count, annot_cap;

    uint8_t *pattern;
    int pat_len;
    char pat_input[600];
    int have_pat;
    size_t last_find_pos;
    int find_active;
    size_t find_off;
    int find_len;

    size_t annot_off;
    int pending_kind;

    /* layout */
    PuiRect card;
    PuiRect r_edit, r_undo, r_redo, r_goto, r_find, r_next, r_annot;
    PuiRect hex_panel, insp_panel;
    float rows_y;
    int rows_visible;
    float col_offset_x, col_hex_x, col_hex_step, col_ascii_x, col_ascii_step;
} App;

void hp_layout(App *s, PuiApp *ui);
void hp_draw(App *s, PuiApp *ui);
void hp_update_labels(App *s, PuiApp *ui);
void hp_update_status_right(App *s, PuiApp *ui);
void hp_show_error(PuiApp *ui, const char *title, const char *msg);
void hp_set_status(PuiApp *ui, double seconds, const char *fmt, ...);

#endif /* HEX_APP_H */
