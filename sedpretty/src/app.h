/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - sedpretty: state, layout, preview model, undo and CLI. */
#ifndef SED_APP_H
#define SED_APP_H

#include "pui.h"
#include "sed.h"

#define SED_APP_PATH_MAX 2048
#define SED_UNDO_CAP (64u * 1024u * 1024u)
#define SED_PREVIEW_LINES 32
#define SED_PREVIEW_LINE_MAX 512

enum { SED_ST_UNCHANGED = 0, SED_ST_CHANGE = 1, SED_ST_RENAME = 2, SED_ST_CONFLICT = 3, SED_ST_ERROR = 4 };

typedef struct {
    char *path;
    int status;
    int matches;
    int lines_changed;
    int changed;
    char newpath[SED_APP_PATH_MAX];
    char err[200];
} SedFile;

typedef struct {
    int line_no;
    char *before;
    char *after;
} SedPrevLine;

typedef struct {
    int is_rename;
    char *old_path;
    char *new_path;
    char *old_data;
    size_t old_len;
} SedUndoItem;

typedef struct {
    PuiRect card;
    PuiRect r_add_folder, r_clear, r_replace, r_rename, r_regex, r_icase, r_all, r_eol;
    PuiRect find_rect, repl_rect;
    PuiRect list_panel, insp_panel, header_rect, list_body;
    PuiRect vscroll_track, vscroll_thumb;
    float status_w, detail_w, file_off, file_w, row_h;
    int visible_rows;
} SedLayout;

typedef struct {
    SedOptions opt;
    SedFile *files;
    int nfiles, filecap;
    int sel, scroll_row;
    int focus_field;      /* 0 none, 1 find, 2 replace */
    size_t find_cursor, repl_cursor;
    char pattern_err[220];
    SedPrevLine *plines;
    int nplines, plinecap;
    int ptotal_changed;
    int peol_only;
    SedUndoItem *undo;
    int nundo;
    int undo_valid;
    int drag_mode;
    double vscroll_grab;
    int dark;
    SedLayout L;
} SedApp;

enum { SED_BTN_OPEN = 1, SED_BTN_UNDO = 2, SED_BTN_APPLY = 3 };
enum { SED_DRAG_NONE = 0, SED_DRAG_VSCROLL = 1 };

void sed_app_layout(SedApp *s, PuiApp *ui);
void sed_app_draw(SedApp *s, PuiApp *ui);
void sed_app_update_labels(SedApp *s, PuiApp *ui);
void sed_app_update_status_right(SedApp *s, PuiApp *ui);
void sed_app_ensure_visible(SedApp *s);
void sed_status(PuiApp *ui, double seconds, const char *fmt, ...);
void sed_show_error(PuiApp *ui, const char *title, const char *msg);

#endif /* SED_APP_H */
