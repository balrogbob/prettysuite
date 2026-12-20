/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* editor.h - text buffer, cursor, selection, undo/redo and file I/O. */
#ifndef EDITPRETTY_EDITOR_H
#define EDITPRETTY_EDITOR_H

#include "highlight.h"
#include <stddef.h>

typedef struct {
    size_t start;     /* byte offset of the first character of the line */
    size_t len;       /* byte length excluding the newline */
    int hl_state;     /* highlighter state at the start of the line */
} EdLine;

typedef struct {
    char *data;
    size_t len;
    size_t cursor, anchor;
} EdSnap;

typedef struct {
    char *data;
    size_t len, cap;
    EdLine *lines;
    int nlines, lcap;

    char path[1024];
    char name[256];
    char dir[1024];
    int has_path;
    int dirty;
    LangKind lang;

    size_t cursor, anchor;   /* byte offsets; selection exists when they differ */
    int preferred_col;       /* visual column remembered for Up/Down, -1 = none */

    EdSnap *undo;
    int nundo, cundo;
    EdSnap *redo;
    int nredo, credo;
    int coalesce;
    double coalesce_time;

    int *err_lines;          /* compiler error line numbers (1-based), ascending-ish */
    int nerr, cerr;
    int max_cols;            /* widest line in visual cells, for horizontal scrolling */
} Editor;

enum {
    ED_MOVE_LEFT = 0,
    ED_MOVE_RIGHT,
    ED_MOVE_UP,
    ED_MOVE_DOWN,
    ED_MOVE_HOME,
    ED_MOVE_END,
    ED_MOVE_PAGEUP,
    ED_MOVE_PAGEDOWN,
    ED_MOVE_DOC_HOME,
    ED_MOVE_DOC_END
};

void editor_init(Editor *ed);
void editor_free(Editor *ed);

/* Replace the buffer with a fresh empty untitled document (language C). */
void editor_new(Editor *ed, const char *untitled_name);

/* Load a text file. Returns 0 on success; on failure leaves the editor intact
 * and writes a reason into err. Clears undo history and dirty flag. */
int editor_load(Editor *ed, const char *path, char *err, size_t errcap);
/* Save to the current path. Returns 0, -1 on I/O error, -2 when untitled. */
int editor_save(Editor *ed, char *err, size_t errcap);
/* Save to path (resolved to an absolute path), then make it the current path. */
int editor_save_as(Editor *ed, const char *path, char *err, size_t errcap);

void editor_set_text(Editor *ed, const char *text, size_t len);
void editor_set_lang(Editor *ed, LangKind lang);
void editor_rebuild(Editor *ed);

void editor_clear_errors(Editor *ed);
void editor_add_error_line(Editor *ed, int line1based);
int editor_is_error_line(const Editor *ed, int line1based);

/* Editing. editor_type coalesces consecutive typing into one undo step. */
void editor_type(Editor *ed, const char *bytes, size_t n);
void editor_insert(Editor *ed, const char *s, size_t n);
void editor_newline(Editor *ed);
void editor_tab(Editor *ed, int shift);
void editor_backspace(Editor *ed);
void editor_delete(Editor *ed);
void editor_undo(Editor *ed);
void editor_redo(Editor *ed);
void editor_select_all(Editor *ed);
void editor_copy(Editor *ed);
void editor_cut(Editor *ed);
void editor_paste(Editor *ed);
/* The buffer's internal clipboard (last copy/cut), length in bytes. */
const char *editor_clipboard_data(size_t *len);
int editor_has_clipboard(void);

/* Cursor movement. page_rows is the number of visible text rows. */
void editor_move(Editor *ed, int move, int shift, int ctrl, int page_rows);
void editor_set_cursor(Editor *ed, size_t off, int shift);

/* Geometry helpers. */
int editor_line_of(const Editor *ed, size_t off);
size_t editor_line_start(const Editor *ed, int line);
size_t editor_line_end(const Editor *ed, int line);   /* excluding newline */
size_t editor_sel_start(const Editor *ed);
size_t editor_sel_end(const Editor *ed);
int editor_has_selection(const Editor *ed);
int editor_visual_col(const Editor *ed, size_t off);
int editor_line_cols(const Editor *ed, int line, size_t from, size_t to);
size_t editor_offset_for_col(const Editor *ed, int line, int target_col);

#endif /* EDITPRETTY_EDITOR_H */
