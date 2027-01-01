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

/* Literal search/replace (find/replace v2). Flags: DOC_FIND_MATCH_CASE makes
 * matching case-sensitive (default folds ASCII A-Z/a-z; non-ASCII bytes match
 * exactly); DOC_FIND_WRAP allows search to wrap around document ends. */
#define DOC_FIND_MATCH_CASE 1u
#define DOC_FIND_WRAP 2u
/* Search for needle from the current selection (after its end forward, before
 * its start backward) or from the cursor when there is no selection. On a
 * match selects it (anchor=start, cursor=end) and returns 1 with start/len;
 * returns 0 for no match, -1 for empty/invalid needle or bad arguments. */
int doc_find(Doc *d, const char *needle, size_t needle_len, int flags,
             int backward, size_t *out_start, size_t *out_len);
/* Replace every non-overlapping literal occurrence of needle with repl as a
 * single undoable edit. Returns 0 on success (out_count set to replacements
 * made, 0 when none or when text would not change), -1 on invalid arguments,
 * allocation failure or when the result would exceed DOC_MAX_FILE. */
int doc_replace_all(Doc *d, const char *needle, size_t needle_len,
                    const char *repl, size_t repl_len, int flags,
                    size_t *out_count);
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

/* Extended .docx import used by Markdown export: optionally extracts embedded
 * images as PNG files into asset_dir (linked as <asset_prefix><N>.png) and
 * returns a Markdown fragment describing the original page layout, styles,
 * referenced fonts and embedded-image resources. */
typedef struct {
    const char *asset_dir;
    const char *asset_prefix;   /* default "image" */
    int extract_images;
} DocxImportOptions;
int doc_import_docx_opts(const char *path, const DocxImportOptions *opts,
                         char **out_markdown, size_t *out_len,
                         char **out_report, char *err, size_t errcap);

/* Decode an image (PNG/JPEG/BMP/GIF/etc via stb_image) and write it as a
 * normalized RGBA PNG. Returns 0 on success; reports pixel dimensions and the
 * source channel count. */
int doc_write_image_png(const unsigned char *data, size_t len, const char *out_path,
                        int *width, int *height, int *channels, char *err, size_t errcap);
/* Return codes for doc_export_markdown_file / CLI --export-md. */
#define DOC_EXPORT_OK 0
#define DOC_EXPORT_ERR_IO 1          /* missing/unreadable input or write failure */
#define DOC_EXPORT_ERR_USAGE 2       /* CLI usage error (reported by app.c) */
#define DOC_EXPORT_ERR_UNSUPPORTED 3 /* format not supported for Markdown export */
#define DOC_EXPORT_ERR_DAMAGED 4     /* malformed/corrupt document, image or text */
#define DOC_EXPORT_ERR_ENCRYPTED 5   /* password-protected/encrypted input */
/* Convert a source document/image/plain-text file to Markdown at output_path,
 * writing any extracted images as PNG files beside it and appending a brief
 * layout and resources report. Returns DOC_EXPORT_OK or one of the clear
 * error codes above; err receives a human-readable explanation. */
int doc_export_markdown_file(const char *input_path, const char *output_path,
                             char *err, size_t errcap);

/* Reusable inner HTML fragment (blocks only, no wrapper/CSS), used by
 * slidepretty's presentation export. Caller frees *out. */
int doc_markdown_to_html_fragment(const char *markdown, size_t len, char **out,
                                  size_t *out_len, char *err, size_t errcap);

#endif /* DOC_H */
