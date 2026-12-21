/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* table.h - tablepretty's table model, DSV parser/serializer and pure transformations. */
#ifndef TP_TABLE_H
#define TP_TABLE_H

#include <stddef.h>
#include <stdint.h>

#define TP_MAX_ROWS 200000
#define TP_MAX_COLS 512
#define TP_MAX_FILE_BYTES (64u * 1024u * 1024u)

typedef struct {
    char ***rows;      /* rows[row][col], each cell is an owned NUL-terminated UTF-8 string */
    int nrows;
    int ncols;
    int cap;
    int has_header;    /* row 0 (when present) is the header row */
} Table;

void tp_table_init(Table *t);
void tp_table_free(Table *t);
int tp_cell_valid(const Table *t, int row, int col);
const char *tp_cell(const Table *t, int row, int col);
int tp_data_start(const Table *t);
int tp_data_rows(const Table *t);
int tp_table_clone(const Table *src, Table *dst);
int tp_add_empty_row(Table *t); /* append row of ncols empty strings */

char tp_detect_delimiter(const char *data, size_t len);
char tp_delim_from_path_hint(const char *path);
char tp_delim_for_path(const char *path, char fallback);

/* Parse in-memory DSV text (handles BOM, CRLF/LF/CR, RFC-4180 quoting, escaped
 * quotes, embedded delimiters/newlines, blank-line skipping, ragged rows padded).
 * On error returns -1 and writes err. */
int tp_parse_dsv(const char *data, size_t len, char delim, int has_header,
                 Table *out, char *err, size_t errcap);
/* Read a file and parse it. delimiter==0 means auto (extension hint or first-line
 * detection). used_delim receives the chosen delimiter when non-NULL. */
int tp_parse_file(const char *path, char delimiter, int has_header, Table *out,
                  char *err, size_t errcap, char *used_delim);
int tp_serialize_dsv(const Table *t, char delim, char **out, size_t *out_len);
int tp_write_table(const char *path, const Table *t, char fallback_delim,
                   char *err, size_t errcap);

int tp_parse_number(const char *s, double *out);
/* Sort an array of absolute data-row indices in-place. Ascending/descending
 * with numeric detection, case-insensitive text fallback, empty cells last in
 * both directions, stable ties (original row order). dir<0 means descending. */
int tp_sort_order(const Table *t, int *order, int norder, int col, int dir);
int tp_row_matches(const Table *t, int row, const char *query, int scope_col);

/* Pure row/column transforms. Inputs are not modified; outputs are freshly
 * initialized Tables (free with tp_table_free). Return 0 or -1 + err. */
int tp_unique_table(const Table *src, const int *order, int norder, int key_col,
                    Table *out, char *err, size_t errcap);
int tp_reorder_table(const Table *src, const int *order, int norder, Table *out,
                     char *err, size_t errcap);
int tp_keep_column(const Table *src, int col, Table *out, char *err, size_t errcap);
int tp_delete_column(const Table *src, int col, Table *out, char *err, size_t errcap);
int tp_join_tables(const Table *left, const Table *right, int left_key, int right_key,
                   Table *out, char *err, size_t errcap);
/* Overwrite col with newline-separated (first tab field) clipboard values
 * starting at absolute row start_row_abs, appending empty rows as needed. */
int tp_paste_column(Table *t, int col, int start_row_abs, const char *clipboard,
                    char *err, size_t errcap);

#endif /* TP_TABLE_H */
