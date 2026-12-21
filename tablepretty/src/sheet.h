/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* sheet.h - tablepretty spreadsheet engine: workbook model, formulas, formats,
 * row/column operations, clipboard ranges and .ptable/CSV file I/O. */
#ifndef TP_SHEET_H
#define TP_SHEET_H

#include <stddef.h>
#include <stdint.h>

#include "table.h"

#define SH_MAX_SHEETS 12
#define SH_MAX_ROWS 4096
#define SH_MAX_COLS 64
#define SH_DEFAULT_ROWS 100
#define SH_DEFAULT_COLS 26
#define SH_DEFAULT_COLW 90
#define SH_DEFAULT_ROWH 26
#define SH_STR_MAX 256

enum { SH_FMT_GENERAL = 0, SH_FMT_TEXT = 1, SH_FMT_NUMBER = 2, SH_FMT_DATE = 3 };

enum {
    SH_VAL_EMPTY = 0,
    SH_VAL_NUM = 1,
    SH_VAL_STR = 2,
    SH_VAL_BOOL = 3,
    SH_VAL_ERR = 4
};

enum {
    SH_ERR_NONE = 0,
    SH_ERR_DIV0,
    SH_ERR_VALUE,
    SH_ERR_REF,
    SH_ERR_NAME,
    SH_ERR_CYCLE
};

typedef struct {
    char *raw;      /* owned input text; formula if it begins with '=' */
    char *disp;     /* owned computed display text */
    double num;     /* numeric result for SH_VAL_NUM / SH_VAL_BOOL */
    uint8_t kind;   /* SH_VAL_* */
    uint8_t fmt;    /* SH_FMT_* */
    uint8_t err;    /* SH_ERR_* when kind == SH_VAL_ERR */
    uint8_t eval;   /* runtime recursion marker (not persisted) */
} ShCell;

typedef struct {
    char name[64];
    int rows, cols;
    ShCell **cells; /* rows*cols pointers, NULL = untouched cell */
    int *colw;      /* cols pixel widths */
    int *rowh;      /* rows pixel heights */
} ShSheet;

typedef struct {
    ShSheet sheets[SH_MAX_SHEETS];
    int nsheets;
    int active;
} ShDoc;

/* Document lifetime and sheets. The caller owns a ShDoc and frees it with
 * sh_doc_free. sh_doc_init gives a completely empty workbook (0 sheets);
 * sh_doc_add_sheet(d, NULL, ...) creates a default-sized SheetN. */
void sh_doc_init(ShDoc *d);
void sh_doc_free(ShDoc *d);
int sh_doc_clone(const ShDoc *src, ShDoc *dst);
int sh_doc_add_sheet(ShDoc *d, const char *name, int *out_index, char *err, size_t errcap);
int sh_doc_delete_sheet(ShDoc *d, int index, char *err, size_t errcap);
int sh_sheet_rename(ShDoc *d, int index, const char *name, char *err, size_t errcap);
int sh_sheet_has_data(const ShDoc *d, int index);
void sh_used_bounds(const ShDoc *d, int sheet, int *max_row, int *max_col);

/* Cell access and mutation. All mutations leave computed display fields stale
 * until sh_recalc is called; UI and tests call sh_recalc after batches. */
ShCell *sh_cell_ensure(ShDoc *d, int sheet, int row, int col);
const ShCell *sh_cell_at(const ShDoc *d, int sheet, int row, int col);
const char *sh_cell_raw(const ShDoc *d, int sheet, int row, int col);
const char *sh_cell_disp(const ShDoc *d, int sheet, int row, int col);
int sh_set_raw(ShDoc *d, int sheet, int row, int col, const char *raw);
int sh_set_format(ShDoc *d, int sheet, int row, int col, int fmt);
int sh_clear_cell(ShDoc *d, int sheet, int row, int col);

/* Recalculate every sheet (formula results, errors, display strings). */
void sh_recalc(ShDoc *d);

/* Recalculate just the active sheet (currently equivalent to all sheets in
 * small workbooks; provided for callers that want explicit intent). */
void sh_recalc_sheet(ShDoc *d, int sheet);

/* Formats and display helpers. */
int sh_cell_kind(const ShDoc *d, int sheet, int row, int col);
int sh_cell_fmt(const ShDoc *d, int sheet, int row, int col);
const char *sh_err_text(int err);
void sh_format_number(double v, int fmt, char *out, size_t cap);
int sh_date_to_serial(const char *s, double *out);
int sh_serial_to_date(double serial, char *out, size_t cap);
void sh_cell_ref_name(int row, int col, char *out, size_t cap);

/* Range operations (inclusive bounds; normalized by callers or here). */
int sh_clear_range(ShDoc *d, int sheet, int r0, int c0, int r1, int c1);
int sh_format_range(ShDoc *d, int sheet, int r0, int c0, int r1, int c1, int fmt);
void sh_range_ref_name(int r0, int c0, int r1, int c1, char *out, size_t cap);
char *sh_range_to_tsv(const ShDoc *d, int sheet, int r0, int c0, int r1, int c1,
                      size_t *out_len);
int sh_paste_tsv(ShDoc *d, int sheet, int at_row, int at_col, const char *tsv,
                 int *out_rows, int *out_cols, char *err, size_t errcap);

/* Row/column editing. Insert positions are 0..rows / 0..cols; delete requires
 * a valid existing index. Formulas in the edited sheet have cell references
 * adjusted; references to a deleted row/column become #REF!. */
int sh_insert_row(ShDoc *d, int sheet, int at, char *err, size_t errcap);
int sh_delete_row(ShDoc *d, int sheet, int at, char *err, size_t errcap);
int sh_insert_col(ShDoc *d, int sheet, int at, char *err, size_t errcap);
int sh_delete_col(ShDoc *d, int sheet, int at, char *err, size_t errcap);
int sh_set_col_width(ShDoc *d, int sheet, int col, int width);
int sh_set_row_height(ShDoc *d, int sheet, int row, int height);

/* File I/O. sh_doc_load auto-detects PTABLE files (by header) and otherwise
 * imports a CSV/TSV/DSV file into a fresh workbook. sh_doc_save writes an
 * own-format file unless the path ends in .csv/.tsv/.tab/.psv/.scsv/.ssv,
 * in which case it exports the active sheet's displayed values delimited. */
int sh_doc_load(ShDoc *d, const char *path, char *err, size_t errcap);
int sh_doc_save(const ShDoc *d, const char *path, char *err, size_t errcap);
int sh_export_active_csv(const ShDoc *d, char delim, char **out, size_t *out_len,
                         char *err, size_t errcap);
int sh_doc_from_table(ShDoc *d, const Table *t, char *err, size_t errcap);

#endif /* TP_SHEET_H */
