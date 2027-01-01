/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* doc.h - docpretty engine: UTF-8 text buffer with selection, cursor
 * movement, snapshot undo/redo, saved-state tracking, line/word stats and
 * Markdown-to-HTML export (via mdpretty's Markdown AST). */
#ifndef DOC_H
#define DOC_H

#include <stddef.h>

#define DOC_MAX_FILE (2u * 1024u * 1024u)
#define DOC_UNDO_MAX 200
#define DOC_UNDO_BYTES (16u * 1024u * 1024u)

typedef struct DocSnap {
    char *text;
    size_t len;
    size_t cursor;
    size_t anchor;
    int goal_x;
} DocSnap;

typedef struct {
    char *text;
    size_t len, cap;
    size_t cursor;
    size_t anchor;
    int goal_x;                 /* desired column for Up/Down, -1 if unset */
    int undo_coalesce;          /* last mutation was coalescable typing */
    char *saved;
    size_t saved_len;
    DocSnap *undo;
    int nundo, cundo;
    size_t undo_bytes;
    DocSnap *redo;
    int nredo, credo;
} Doc;

void doc_init(Doc *d);
void doc_free(Doc *d);
int doc_set_text(Doc *d, const char *text, size_t len, int mark_saved);
void doc_mark_saved(Doc *d);
int doc_dirty(const Doc *d);

size_t doc_sel_start(const Doc *d);
size_t doc_sel_end(const Doc *d);
int doc_has_selection(const Doc *d);
void doc_select_all(Doc *d);
void doc_clear_selection(Doc *d);
void doc_set_cursor(Doc *d, size_t pos, int extend);

int doc_insert_char(Doc *d, const char *bytes, size_t n);
int doc_insert_newline(Doc *d);
int doc_backspace(Doc *d);
int doc_delete(Doc *d);
int doc_replace_selection(Doc *d, const char *text, size_t len);
int doc_copy_selection(const Doc *d, char **out, size_t *out_len);
int doc_cut_selection(Doc *d, char **out, size_t *out_len);

void doc_move_left(Doc *d, int extend);
void doc_move_right(Doc *d, int extend);
void doc_move_vertical(Doc *d, int lines, int extend);
void doc_move_home(Doc *d, int extend);
void doc_move_end(Doc *d, int extend);
void doc_move_doc_start(Doc *d, int extend);
void doc_move_doc_end(Doc *d, int extend);
void doc_move_word(Doc *d, int direction, int extend);

int doc_undo(Doc *d);
int doc_redo(Doc *d);
int doc_can_undo(const Doc *d);
int doc_can_redo(const Doc *d);

int doc_line_count(const Doc *d);
void doc_cursor_line_col(const Doc *d, int *line, int *col);
void doc_line_bounds(const Doc *d, int line, size_t *start, size_t *end);

int doc_export_html(const char *markdown, size_t len, const char *title_hint,
                    char **out, size_t *out_len, char *err, size_t errcap);
/* Headless .docx (Office Open XML WordprocessingML) export via mdpretty's
 * AST and shrinkpretty's reusable ZIP writer. Caller frees *out. */
int doc_export_docx(const char *markdown, size_t len, const char *title_hint,
                    unsigned char **out, size_t *out_len, char *err, size_t errcap);

/* Headless .docx import: convert word/document.xml in a .docx package to
 * Markdown. Caller frees *out_markdown. */
int doc_import_docx(const char *path, char **out_markdown, size_t *out_len,
                    char *err, size_t errcap);

/* Reusable inner HTML fragment (blocks only, no wrapper/CSS), used by
 * slidepretty's presentation export. Caller frees *out. */
int doc_markdown_to_html_fragment(const char *markdown, size_t len, char **out,
                                  size_t *out_len, char *err, size_t errcap);

#endif /* DOC_H */
