/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* sheet.c - spreadsheet engine for tablepretty: workbook, formulas, formats,
 * dates, row/column edits, TSV clipboard ranges and .ptable/CSV I/O. */
#define _GNU_SOURCE
#include "sheet.h"
#include "xlsx.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static void sh_err(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static char *sh_dup(const char *s)
{
    if (!s) s = "";
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1u);
    if (!p) return NULL;
    memcpy(p, s, n + 1u);
    return p;
}

static int sh_ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static int sh_name_ok(const char *s, char *err, size_t errcap)
{
    if (!s || !s[0]) { sh_err(err, errcap, "sheet name is empty"); return 0; }
    size_t n = strlen(s);
    if (n >= 64) { sh_err(err, errcap, "sheet name is too long (maximum 63 bytes)"); return 0; }
    for (size_t i = 0; i < n; i++) {
        if ((unsigned char)s[i] < 0x20) {
            sh_err(err, errcap, "sheet name contains a control character");
            return 0;
        }
    }
    return 1;
}

static void sh_cell_free(ShCell *c)
{
    if (!c) return;
    free(c->raw);
    free(c->disp);
    free(c);
}

static void sh_sheet_free(ShSheet *s, int alloc_hint)
{
    (void)alloc_hint;
    if (!s) return;
    if (s->cells) {
        int n = s->rows * s->cols;
        for (int i = 0; i < n; i++) sh_cell_free(s->cells[i]);
        free(s->cells);
    }
    free(s->colw);
    free(s->rowh);
    memset(s, 0, sizeof(*s));
}

static int sh_sheet_alloc(ShSheet *s, const char *name, int rows, int cols)
{
    if (!s || rows < 1 || rows > SH_MAX_ROWS || cols < 1 || cols > SH_MAX_COLS) return -1;
    memset(s, 0, sizeof(*s));
    snprintf(s->name, sizeof(s->name), "%s", name ? name : "Sheet");
    s->rows = rows;
    s->cols = cols;
    s->cells = (ShCell **)calloc((size_t)rows * (size_t)cols, sizeof(ShCell *));
    s->colw = (int *)malloc(sizeof(int) * (size_t)cols);
    s->rowh = (int *)malloc(sizeof(int) * (size_t)rows);
    if (!s->cells || !s->colw || !s->rowh) {
        sh_sheet_free(s, 0);
        return -1;
    }
    for (int c = 0; c < cols; c++) s->colw[c] = SH_DEFAULT_COLW;
    for (int r = 0; r < rows; r++) s->rowh[r] = SH_DEFAULT_ROWH;
    return 0;
}

static int sh_auto_sheet_name(const ShDoc *d, char *out, size_t cap)
{
    for (int n = 1; n < 1000; n++) {
        char cand[32];
        snprintf(cand, sizeof(cand), "Sheet%d", n);
        int exists = 0;
        for (int i = 0; i < d->nsheets; i++) {
            if (sh_ci_eq(d->sheets[i].name, cand)) { exists = 1; break; }
        }
        if (!exists) { snprintf(out, cap, "%s", cand); return 0; }
    }
    return -1;
}

void sh_doc_init(ShDoc *d)
{
    if (d) memset(d, 0, sizeof(*d));
}

void sh_doc_free(ShDoc *d)
{
    if (!d) return;
    for (int i = 0; i < d->nsheets; i++) sh_sheet_free(&d->sheets[i], 0);
    memset(d, 0, sizeof(*d));
}

int sh_doc_clone(const ShDoc *src, ShDoc *dst)
{
    if (!src || !dst) return -1;
    sh_doc_init(dst);
    dst->nsheets = src->nsheets;
    dst->active = src->active;
    for (int si = 0; si < src->nsheets; si++) {
        const ShSheet *ss = &src->sheets[si];
        ShSheet *ds = &dst->sheets[si];
        if (sh_sheet_alloc(ds, ss->name, ss->rows, ss->cols) != 0) { sh_doc_free(dst); return -1; }
        for (int c = 0; c < ss->cols; c++) ds->colw[c] = ss->colw[c];
        for (int r = 0; r < ss->rows; r++) ds->rowh[r] = ss->rowh[r];
        int n = ss->rows * ss->cols;
        for (int i = 0; i < n; i++) {
            const ShCell *sc = ss->cells[i];
            if (!sc) continue;
            ShCell *dc = (ShCell *)calloc(1, sizeof(ShCell));
            if (!dc) { sh_doc_free(dst); return -1; }
            if (sc->raw) {
                dc->raw = sh_dup(sc->raw);
                if (!dc->raw) { free(dc); sh_doc_free(dst); return -1; }
            }
            if (sc->disp) {
                dc->disp = sh_dup(sc->disp);
                if (!dc->disp) { sh_cell_free(dc); sh_doc_free(dst); return -1; }
            }
            dc->num = sc->num;
            dc->kind = sc->kind;
            dc->fmt = sc->fmt;
            dc->err = sc->err;
            dc->eval = 0;
            ds->cells[i] = dc;
        }
    }
    return 0;
}

int sh_doc_add_sheet(ShDoc *d, const char *name, int *out_index, char *err, size_t errcap)
{
    if (!d) return -1;
    if (d->nsheets >= SH_MAX_SHEETS) {
        sh_err(err, errcap, "sheet limit reached (maximum %d)", SH_MAX_SHEETS);
        return -1;
    }
    char nm[64];
    if (!name || !name[0]) {
        if (sh_auto_sheet_name(d, nm, sizeof(nm)) != 0) {
            sh_err(err, errcap, "could not choose a sheet name");
            return -1;
        }
    } else {
        if (!sh_name_ok(name, err, errcap)) return -1;
        for (int i = 0; i < d->nsheets; i++) {
            if (sh_ci_eq(d->sheets[i].name, name)) {
                sh_err(err, errcap, "a sheet named \"%s\" already exists", name);
                return -1;
            }
        }
        snprintf(nm, sizeof(nm), "%s", name);
    }
    int idx = d->nsheets;
    if (sh_sheet_alloc(&d->sheets[idx], nm, SH_DEFAULT_ROWS, SH_DEFAULT_COLS) != 0) {
        sh_err(err, errcap, "out of memory creating sheet");
        return -1;
    }
    d->nsheets++;
    if (d->nsheets == 1) d->active = 0;
    if (out_index) *out_index = idx;
    return 0;
}

int sh_doc_delete_sheet(ShDoc *d, int index, char *err, size_t errcap)
{
    if (!d || index < 0 || index >= d->nsheets) {
        sh_err(err, errcap, "no such sheet");
        return -1;
    }
    if (d->nsheets <= 1) {
        sh_err(err, errcap, "cannot delete the last sheet");
        return -1;
    }
    sh_sheet_free(&d->sheets[index], 0);
    for (int i = index; i + 1 < d->nsheets; i++) d->sheets[i] = d->sheets[i + 1];
    memset(&d->sheets[d->nsheets - 1], 0, sizeof(ShSheet));
    d->nsheets--;
    if (d->active > index) d->active--;
    else if (d->active >= d->nsheets) d->active = d->nsheets - 1;
    return 0;
}

int sh_sheet_rename(ShDoc *d, int index, const char *name, char *err, size_t errcap)
{
    if (!d || index < 0 || index >= d->nsheets) {
        sh_err(err, errcap, "no such sheet");
        return -1;
    }
    if (!sh_name_ok(name, err, errcap)) return -1;
    for (int i = 0; i < d->nsheets; i++) {
        if (i != index && sh_ci_eq(d->sheets[i].name, name)) {
            sh_err(err, errcap, "a sheet named \"%s\" already exists", name);
            return -1;
        }
    }
    snprintf(d->sheets[index].name, sizeof(d->sheets[index].name), "%s", name);
    return 0;
}

int sh_sheet_has_data(const ShDoc *d, int index)
{
    if (!d || index < 0 || index >= d->nsheets) return 0;
    const ShSheet *s = &d->sheets[index];
    int n = s->rows * s->cols;
    for (int i = 0; i < n; i++) {
        const ShCell *c = s->cells[i];
        if (c && c->raw && c->raw[0]) return 1;
    }
    return 0;
}

void sh_used_bounds(const ShDoc *d, int sheet, int *max_row, int *max_col)
{
    int mr = -1, mc = -1;
    if (d && sheet >= 0 && sheet < d->nsheets) {
        const ShSheet *s = &d->sheets[sheet];
        for (int r = 0; r < s->rows; r++) {
            for (int c = 0; c < s->cols; c++) {
                const ShCell *cell = s->cells[r * s->cols + c];
                if (cell && cell->raw && cell->raw[0]) {
                    if (r > mr) mr = r;
                    if (c > mc) mc = c;
                }
            }
        }
    }
    if (max_row) *max_row = mr;
    if (max_col) *max_col = mc;
}

/* ------------------------------------------------------------------ */
/* Cell access and simple mutations                                    */
/* ------------------------------------------------------------------ */

static int sh_valid(const ShDoc *d, int sheet, int row, int col)
{
    return d && sheet >= 0 && sheet < d->nsheets && row >= 0 &&
           row < d->sheets[sheet].rows && col >= 0 && col < d->sheets[sheet].cols;
}

ShCell *sh_cell_ensure(ShDoc *d, int sheet, int row, int col)
{
    if (!sh_valid(d, sheet, row, col)) return NULL;
    ShSheet *s = &d->sheets[sheet];
    int idx = row * s->cols + col;
    if (!s->cells[idx]) {
        ShCell *c = (ShCell *)calloc(1, sizeof(ShCell));
        if (!c) return NULL;
        s->cells[idx] = c;
    }
    return s->cells[idx];
}

const ShCell *sh_cell_at(const ShDoc *d, int sheet, int row, int col)
{
    if (!sh_valid(d, sheet, row, col)) return NULL;
    const ShSheet *s = &d->sheets[sheet];
    return s->cells[row * s->cols + col];
}

const char *sh_cell_raw(const ShDoc *d, int sheet, int row, int col)
{
    const ShCell *c = sh_cell_at(d, sheet, row, col);
    return (c && c->raw) ? c->raw : "";
}

const char *sh_cell_disp(const ShDoc *d, int sheet, int row, int col)
{
    const ShCell *c = sh_cell_at(d, sheet, row, col);
    return (c && c->disp) ? c->disp : "";
}

int sh_cell_kind(const ShDoc *d, int sheet, int row, int col)
{
    const ShCell *c = sh_cell_at(d, sheet, row, col);
    return c ? (int)c->kind : SH_VAL_EMPTY;
}

int sh_cell_fmt(const ShDoc *d, int sheet, int row, int col)
{
    const ShCell *c = sh_cell_at(d, sheet, row, col);
    return c ? (int)c->fmt : SH_FMT_GENERAL;
}

int sh_set_raw(ShDoc *d, int sheet, int row, int col, const char *raw)
{
    if (!sh_valid(d, sheet, row, col)) return -1;
    ShSheet *s = &d->sheets[sheet];
    int idx = row * s->cols + col;
    ShCell *c = s->cells[idx];
    if (!raw || !raw[0]) {
        if (!c) return 0;
        free(c->raw);
        c->raw = NULL;
        free(c->disp);
        c->disp = NULL;
        c->kind = SH_VAL_EMPTY;
        c->num = 0;
        c->err = SH_ERR_NONE;
        c->eval = 0;
        if (c->fmt == SH_FMT_GENERAL) {
            sh_cell_free(c);
            s->cells[idx] = NULL;
        }
        return 0;
    }
    if (!c) {
        c = sh_cell_ensure(d, sheet, row, col);
        if (!c) return -1;
    }
    char *nr = sh_dup(raw);
    if (!nr) return -1;
    free(c->raw);
    c->raw = nr;
    return 0;
}

int sh_set_format(ShDoc *d, int sheet, int row, int col, int fmt)
{
    if (!sh_valid(d, sheet, row, col)) return -1;
    if (fmt < SH_FMT_GENERAL || fmt > SH_FMT_DATE) fmt = SH_FMT_GENERAL;
    ShSheet *s = &d->sheets[sheet];
    int idx = row * s->cols + col;
    ShCell *c = s->cells[idx];
    if (!c) {
        if (fmt == SH_FMT_GENERAL) return 0;
        c = sh_cell_ensure(d, sheet, row, col);
        if (!c) return -1;
    }
    c->fmt = (uint8_t)fmt;
    if (fmt == SH_FMT_GENERAL && !c->raw) {
        sh_cell_free(c);
        s->cells[idx] = NULL;
    }
    return 0;
}

int sh_clear_cell(ShDoc *d, int sheet, int row, int col)
{
    if (!sh_valid(d, sheet, row, col)) return -1;
    ShSheet *s = &d->sheets[sheet];
    int idx = row * s->cols + col;
    if (s->cells[idx]) {
        sh_cell_free(s->cells[idx]);
        s->cells[idx] = NULL;
    }
    return 0;
}

static void sh_norm_range(int *r0, int *c0, int *r1, int *c1)
{
    if (*r0 > *r1) { int t = *r0; *r0 = *r1; *r1 = t; }
    if (*c0 > *c1) { int t = *c0; *c0 = *c1; *c1 = t; }
}

int sh_clear_range(ShDoc *d, int sheet, int r0, int c0, int r1, int c1)
{
    if (!d || sheet < 0 || sheet >= d->nsheets) return -1;
    sh_norm_range(&r0, &c0, &r1, &c1);
    ShSheet *s = &d->sheets[sheet];
    if (r0 < 0) r0 = 0;
    if (c0 < 0) c0 = 0;
    if (r1 >= s->rows) r1 = s->rows - 1;
    if (c1 >= s->cols) c1 = s->cols - 1;
    for (int r = r0; r <= r1; r++)
        for (int c = c0; c <= c1; c++) sh_clear_cell(d, sheet, r, c);
    return 0;
}

int sh_format_range(ShDoc *d, int sheet, int r0, int c0, int r1, int c1, int fmt)
{
    if (!d || sheet < 0 || sheet >= d->nsheets) return -1;
    sh_norm_range(&r0, &c0, &r1, &c1);
    ShSheet *s = &d->sheets[sheet];
    if (r0 < 0) r0 = 0;
    if (c0 < 0) c0 = 0;
    if (r1 >= s->rows) r1 = s->rows - 1;
    if (c1 >= s->cols) c1 = s->cols - 1;
    for (int r = r0; r <= r1; r++)
        for (int c = c0; c <= c1; c++)
            if (sh_set_format(d, sheet, r, c, fmt) != 0) return -1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Dates and number formatting                                         */
/* ------------------------------------------------------------------ */

static int64_t days_from_civil(int y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153u * (m + (m > 2 ? (unsigned)-3 : 9u)) + 2u) / 5u + d - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static void civil_from_days(int64_t z, int *y, unsigned *m, unsigned *d)
{
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    int yy = (int)yoe + (int)(era * 400);
    const unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const unsigned mp = (5u * doy + 2u) / 153u;
    const unsigned dd = doy - (153u * mp + 2u) / 5u + 1u;
    const unsigned mm = mp + (mp < 10u ? 3u : (unsigned)-9u);
    yy += (mm <= 2u);
    *y = yy;
    *m = mm;
    *d = dd;
}

int sh_date_to_serial(const char *s, double *out)
{
    if (!s) return -1;
    while (isspace((unsigned char)*s)) s++;
    const char *p = s;
    int y = 0, digits = 0;
    while (isdigit((unsigned char)*p) && digits < 4) { y = y * 10 + (*p - '0'); p++; digits++; }
    if (digits != 4) return -1;
    char sep = *p;
    if (sep != '-' && sep != '/') return -1;
    p++;
    int m = 0; digits = 0;
    while (isdigit((unsigned char)*p) && digits < 2) { m = m * 10 + (*p - '0'); p++; digits++; }
    if (digits < 1 || digits > 2 || *p != sep) return -1;
    p++;
    int d = 0; digits = 0;
    while (isdigit((unsigned char)*p) && digits < 2) { d = d * 10 + (*p - '0'); p++; digits++; }
    if (digits < 1 || digits > 2) return -1;
    while (isspace((unsigned char)*p)) p++;
    if (*p) return -1;
    if (m < 1 || m > 12 || d < 1 || d > 31) return -1;
    static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int leap = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
    int maxd = mdays[m - 1] + (m == 2 && leap ? 1 : 0);
    if (d > maxd) return -1;
    int64_t days = days_from_civil(y, (unsigned)m, (unsigned)d);
    if (out) *out = (double)days;
    return 0;
}

int sh_serial_to_date(double serial, char *out, size_t cap)
{
    if (!out || cap == 0 || !isfinite(serial)) return -1;
    double f = floor(serial);
    if (fabs(f) > 3.0e9) return -1;
    int y = 0; unsigned m = 0, d = 0;
    civil_from_days((int64_t)f, &y, &m, &d);
    if (y < 1 || y > 9999) return -1;
    snprintf(out, cap, "%04d-%02u-%02u", y, m, d);
    return 0;
}

static void general_number(double v, char *out, size_t cap)
{
    if (v == 0.0) { snprintf(out, cap, "0"); return; }
    if (fabs(v) < 1e15 && v == floor(v)) {
        snprintf(out, cap, "%.0f", v);
        return;
    }
    snprintf(out, cap, "%.12g", v);
}

void sh_format_number(double v, int fmt, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!isfinite(v)) { snprintf(out, cap, "#NUM!"); return; }
    if (fmt == SH_FMT_DATE) {
        if (sh_serial_to_date(v, out, cap) == 0) return;
        general_number(v, out, cap);
        return;
    }
    if (fmt == SH_FMT_NUMBER) {
        snprintf(out, cap, "%.2f", v);
        return;
    }
    general_number(v, out, cap);
}

const char *sh_err_text(int err)
{
    switch (err) {
    case SH_ERR_DIV0: return "#DIV/0!";
    case SH_ERR_VALUE: return "#VALUE!";
    case SH_ERR_REF: return "#REF!";
    case SH_ERR_NAME: return "#NAME?";
    case SH_ERR_CYCLE: return "#CYCLE!";
    default: return "#VALUE!";
    }
}

/* ------------------------------------------------------------------ */
/* Cell reference helpers                                              */
/* ------------------------------------------------------------------ */

static int col_from_letters(const char *s, int n, int *out)
{
    if (n < 1 || n > 3) return 0;
    int v = 0;
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!isalpha(c)) return 0;
        int d = toupper(c) - 'A' + 1;
        v = v * 26 + d;
        if (v > SH_MAX_COLS) return 0;
    }
    if (v < 1 || v > SH_MAX_COLS) return 0;
    if (out) *out = v - 1;
    return 1;
}

/* Parse a whole token as a cell ref A1 / AB12 (row 0-based out, col 0-based). */
static int sh_parse_ref_token(const char *s, int *out_r, int *out_c)
{
    if (!s || !*s) return 0;
    int nl = 0;
    while (isalpha((unsigned char)s[nl])) nl++;
    if (nl < 1 || nl > 3) return 0;
    const char *p = s + nl;
    if (!isdigit((unsigned char)*p)) return 0;
    long row = 0;
    int nd = 0;
    while (isdigit((unsigned char)*p)) {
        if (nd >= 6) return 0;
        row = row * 10 + (*p - '0');
        p++; nd++;
    }
    if (*p) return 0;
    int c = 0;
    if (!col_from_letters(s, nl, &c)) return 0;
    if (row < 1 || row > SH_MAX_ROWS) return 0;
    if (out_r) *out_r = (int)row - 1;
    if (out_c) *out_c = c;
    return 1;
}

void sh_cell_ref_name(int row, int col, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    char letters[8];
    int n = 0;
    int c = col + 1;
    while (c > 0 && n < 7) {
        c--;
        letters[n++] = (char)('A' + (c % 26));
        c /= 26;
    }
    size_t at = 0;
    for (int i = n - 1; i >= 0 && at + 1 < cap; i--) out[at++] = letters[i];
    char num[16];
    snprintf(num, sizeof(num), "%d", row + 1);
    size_t nn = strlen(num);
    for (size_t i = 0; i < nn && at + 1 < cap; i++) out[at++] = num[i];
    out[at] = '\0';
}

void sh_range_ref_name(int r0, int c0, int r1, int c1, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    sh_norm_range(&r0, &c0, &r1, &c1);
    char a[24], b[24];
    sh_cell_ref_name(r0, c0, a, sizeof(a));
    sh_cell_ref_name(r1, c1, b, sizeof(b));
    if (r0 == r1 && c0 == c1) snprintf(out, cap, "%s", a);
    else snprintf(out, cap, "%s:%s", a, b);
}

/* ------------------------------------------------------------------ */
/* Formula evaluator                                                   */
/* ------------------------------------------------------------------ */

enum { TK_END = 0, TK_NUM, TK_STR, TK_IDENT, TK_ERR, TK_OP };
typedef struct {
    unsigned char type;
    double num;
    char text[96];
} ShTok;

#define SH_TOK_MAX 192

typedef struct {
    ShDoc *doc;
    int sheet, row, col;
    ShTok *t;
    int nt, at;
    int syntax;
} ShP;

typedef struct {
    int kind;
    double num;
    int err;
    char str[SH_STR_MAX];
} ShVal;

static ShVal val_empty(void) { ShVal v; memset(&v, 0, sizeof(v)); v.kind = SH_VAL_EMPTY; return v; }
static ShVal val_num(double n) { ShVal v; memset(&v, 0, sizeof(v)); v.kind = SH_VAL_NUM; v.num = n; return v; }
static ShVal val_bool(int b) { ShVal v; memset(&v, 0, sizeof(v)); v.kind = SH_VAL_BOOL; v.num = b ? 1.0 : 0.0; return v; }
static ShVal val_err(int e) { ShVal v; memset(&v, 0, sizeof(v)); v.kind = SH_VAL_ERR; v.err = e ? e : SH_ERR_VALUE; return v; }
static ShVal val_str(const char *s)
{
    ShVal v; memset(&v, 0, sizeof(v)); v.kind = SH_VAL_STR;
    snprintf(v.str, sizeof(v.str), "%s", s ? s : "");
    return v;
}

static int tok_op(const ShP *p, const char *op)
{
    if (!p->t || p->at >= p->nt) return 0;
    return p->t[p->at].type == TK_OP && strcmp(p->t[p->at].text, op) == 0;
}
static void p_adv(ShP *p) { if (p->at < p->nt - 1) p->at++; }
static int p_expect(ShP *p, const char *op)
{
    if (tok_op(p, op)) { p_adv(p); return 1; }
    p->syntax = 1;
    return 0;
}

static int lex_formula(const char *s, ShTok *toks, int max, int *out_n)
{
    int n = 0;
    const char *p = s;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        if (n >= max - 1) return -1;
        ShTok *t = &toks[n];
        memset(t, 0, sizeof(*t));
        if (*p == '"') {
            p++;
            size_t tl = 0;
            int closed = 0;
            while (*p) {
                if (*p == '\\' && p[1]) {
                    p++;
                    char c = *p++;
                    if (c == 'n') c = '\n';
                    else if (c == 't') c = '\t';
                    if (tl + 1 >= sizeof(t->text)) return -1;
                    t->text[tl++] = c;
                    continue;
                }
                if (*p == '"') {
                    if (p[1] == '"') {
                        if (tl + 1 >= sizeof(t->text)) return -1;
                        t->text[tl++] = '"';
                        p += 2;
                        continue;
                    }
                    p++;
                    closed = 1;
                    break;
                }
                if (tl + 1 >= sizeof(t->text)) return -1;
                t->text[tl++] = *p++;
            }
            if (!closed) return -1;
            t->text[tl] = '\0';
            t->type = TK_STR;
            n++;
            continue;
        }
        if (isdigit((unsigned char)*p) || (*p == '.' && isdigit((unsigned char)p[1]))) {
            char *end = NULL;
            double v = strtod(p, &end);
            if (!end || end == p) return -1;
            p = end;
            t->type = TK_NUM;
            t->num = v;
            n++;
            continue;
        }
        if (*p == '#') {
            size_t tl = 0;
            t->text[tl++] = *p++;
            while (*p && *p != '!' && *p != '?' && *p != ' ' && *p != ',' && *p != ')') {
                if (tl + 1 >= sizeof(t->text)) return -1;
                t->text[tl++] = *p++;
            }
            if (*p == '!' || *p == '?') {
                if (tl + 1 >= sizeof(t->text)) return -1;
                t->text[tl++] = *p++;
            }
            t->text[tl] = '\0';
            t->type = TK_ERR;
            n++;
            continue;
        }
        if (isalpha((unsigned char)*p) || *p == '_') {
            size_t tl = 0;
            while (*p && (isalnum((unsigned char)*p) || *p == '_')) {
                if (tl + 1 >= sizeof(t->text)) return -1;
                t->text[tl++] = *p++;
            }
            t->text[tl] = '\0';
            t->type = TK_IDENT;
            n++;
            continue;
        }
        const char *op2 = NULL;
        if ((p[0] == '<' && (p[1] == '=' || p[1] == '>')) ||
            (p[0] == '>' && p[1] == '=')) {
            op2 = p;
            p += 2;
            t->text[0] = op2[0];
            t->text[1] = op2[1];
            t->text[2] = '\0';
            t->type = TK_OP;
            n++;
            continue;
        }
        if (strchr("+-*/^(),:=<>", *p)) {
            t->text[0] = *p++;
            t->text[1] = '\0';
            t->type = TK_OP;
            n++;
            continue;
        }
        return -1;
    }
    if (n >= max) return -1;
    toks[n].type = TK_END;
    toks[n].num = 0;
    toks[n].text[0] = '\0';
    n++;
    *out_n = n;
    return 0;
}

static void eval_cell(ShDoc *d, int sheet, int row, int col, ShVal *out);

static int val_to_num(const ShVal *v, double *out)
{
    switch (v->kind) {
    case SH_VAL_NUM: *out = v->num; return 0;
    case SH_VAL_BOOL: *out = v->num != 0.0 ? 1.0 : 0.0; return 0;
    case SH_VAL_EMPTY: *out = 0.0; return 0;
    case SH_VAL_STR:
        if (tp_parse_number(v->str, out) == 0) return 0;
        return -1;
    default:
        return -1;
    }
}

static int val_is_num(const ShVal *v, double *out)
{
    if (v->kind == SH_VAL_NUM) { if (out) *out = v->num; return 1; }
    return 0;
}

static int val_truthy(const ShVal *v)
{
    switch (v->kind) {
    case SH_VAL_NUM: return v->num != 0.0;
    case SH_VAL_BOOL: return v->num != 0.0;
    case SH_VAL_STR: return v->str[0] != '\0';
    case SH_VAL_EMPTY: return 0;
    default: return 0;
    }
}

static void val_text(const ShVal *v, char *out, size_t cap)
{
    switch (v->kind) {
    case SH_VAL_STR: snprintf(out, cap, "%s", v->str); break;
    case SH_VAL_BOOL: snprintf(out, cap, "%s", v->num != 0.0 ? "TRUE" : "FALSE"); break;
    case SH_VAL_NUM: sh_format_number(v->num, SH_FMT_GENERAL, out, cap); break;
    case SH_VAL_ERR: snprintf(out, cap, "%s", sh_err_text(v->err)); break;
    default: out[0] = '\0'; break;
    }
}

static int val_cmp(const ShVal *a, const ShVal *b)
{
    double na = 0, nb = 0;
    int an = val_to_num(a, &na) == 0;
    int bn = val_to_num(b, &nb) == 0;
    if (an && bn) {
        if (na < nb) return -1;
        if (na > nb) return 1;
        return 0;
    }
    char ta[SH_STR_MAX], tb[SH_STR_MAX];
    val_text(a, ta, sizeof(ta));
    val_text(b, tb, sizeof(tb));
    int r = strcmp(ta, tb);
    return r < 0 ? -1 : (r > 0 ? 1 : 0);
}

static ShVal p_expr(ShP *p, int eval, int depth);

static ShVal p_primary(ShP *p, int eval, int depth)
{
    if (!p->t || p->at >= p->nt || p->t[p->at].type == TK_END) {
        p->syntax = 1;
        return val_err(SH_ERR_VALUE);
    }
    ShTok *t = &p->t[p->at];
    if (t->type == TK_NUM) {
        double n = t->num;
        p_adv(p);
        return val_num(n);
    }
    if (t->type == TK_STR) {
        char s[SH_STR_MAX];
        snprintf(s, sizeof(s), "%s", t->text);
        p_adv(p);
        return val_str(s);
    }
    if (t->type == TK_ERR) {
        int e = SH_ERR_NAME;
        if (!strcmp(t->text, "#REF!")) e = SH_ERR_REF;
        else if (!strcmp(t->text, "#DIV/0!")) e = SH_ERR_DIV0;
        else if (!strcmp(t->text, "#VALUE!")) e = SH_ERR_VALUE;
        else if (!strcmp(t->text, "#CYCLE!")) e = SH_ERR_CYCLE;
        else if (!strcmp(t->text, "#NAME?")) e = SH_ERR_NAME;
        p_adv(p);
        return val_err(e);
    }
    if (t->type == TK_IDENT) {
        char name[96];
        snprintf(name, sizeof(name), "%s", t->text);
        p_adv(p);
        if (tok_op(p, "(")) {
            p_adv(p);
            if (sh_ci_eq(name, "IF")) {
                ShVal cond = p_expr(p, eval, depth + 1);
                if (!p_expect(p, ",")) return val_err(SH_ERR_VALUE);
                int choose = 0, has_err = 0;
                if (eval) {
                    if (cond.kind == SH_VAL_ERR) has_err = cond.err;
                    else choose = val_truthy(&cond);
                }
                ShVal tv = p_expr(p, eval && !has_err && choose, depth + 1);
                ShVal fv = val_bool(0);
                int have_false = 0;
                if (tok_op(p, ",")) {
                    p_adv(p);
                    fv = p_expr(p, eval && !has_err && !choose, depth + 1);
                    have_false = 1;
                }
                (void)p_expect(p, ")");
                if (!eval) return val_empty();
                if (has_err) return val_err(has_err);
                if (choose) return tv;
                return have_false ? fv : val_bool(0);
            }
            int agg = 0;
            if (sh_ci_eq(name, "SUM")) agg = 1;
            else if (sh_ci_eq(name, "AVERAGE") || sh_ci_eq(name, "AVG")) agg = 2;
            else if (sh_ci_eq(name, "MIN")) agg = 3;
            else if (sh_ci_eq(name, "MAX")) agg = 4;
            else if (sh_ci_eq(name, "COUNT")) agg = 5;
            if (agg == 0) {
                /* unknown function: parse arguments without evaluating */
                if (!tok_op(p, ")")) {
                    for (;;) {
                        (void)p_expr(p, 0, depth + 1);
                        if (p->syntax) break;
                        if (tok_op(p, ",")) { p_adv(p); continue; }
                        break;
                    }
                }
                (void)p_expect(p, ")");
                return val_err(SH_ERR_NAME);
            }
            double sum = 0.0, mn = 0.0, mx = 0.0;
            int count = 0, err = SH_ERR_NONE;
            if (!tok_op(p, ")")) {
                for (;;) {
                    if (p->syntax) break;
                    int is_range = 0, r1 = 0, c1 = 0, r2 = 0, c2 = 0;
                    if (p->at + 2 < p->nt && p->t[p->at].type == TK_IDENT &&
                        p->t[p->at + 1].type == TK_OP && !strcmp(p->t[p->at + 1].text, ":") &&
                        p->t[p->at + 2].type == TK_IDENT &&
                        sh_parse_ref_token(p->t[p->at].text, &r1, &c1) &&
                        sh_parse_ref_token(p->t[p->at + 2].text, &r2, &c2)) {
                        p->at += 3;
                        is_range = 1;
                    }
                    if (is_range) {
                        if (eval && err == SH_ERR_NONE && p->doc && p->sheet >= 0 && p->sheet < p->doc->nsheets) {
                            ShSheet *sh = &p->doc->sheets[p->sheet];
                            if (r1 < 0 || r2 < 0 || c1 < 0 || c2 < 0 ||
                                r1 >= sh->rows || r2 >= sh->rows || c1 >= sh->cols || c2 >= sh->cols) {
                                err = SH_ERR_REF;
                            } else {
                                if (r1 > r2) { int tmp = r1; r1 = r2; r2 = tmp; }
                                if (c1 > c2) { int tmp = c1; c1 = c2; c2 = tmp; }
                                for (int rr = r1; rr <= r2 && err == SH_ERR_NONE; rr++) {
                                    for (int cc = c1; cc <= c2; cc++) {
                                        ShVal cv;
                                        eval_cell(p->doc, p->sheet, rr, cc, &cv);
                                        if (cv.kind == SH_VAL_ERR) { err = cv.err; break; }
                                        double nv = 0;
                                        if (val_is_num(&cv, &nv)) {
                                            sum += nv;
                                            if (count == 0 || nv < mn) mn = nv;
                                            if (count == 0 || nv > mx) mx = nv;
                                            count++;
                                        }
                                    }
                                }
                            }
                        }
                    } else {
                        int do_eval = eval && err == SH_ERR_NONE;
                        ShVal v = p_expr(p, do_eval, depth + 1);
                        if (do_eval) {
                            if (v.kind == SH_VAL_ERR) err = v.err;
                            double nv = 0;
                            if (val_is_num(&v, &nv)) {
                                sum += nv;
                                if (count == 0 || nv < mn) mn = nv;
                                if (count == 0 || nv > mx) mx = nv;
                                count++;
                            }
                        }
                    }
                    if (p->syntax) break;
                    if (tok_op(p, ",")) { p_adv(p); continue; }
                    break;
                }
            }
            (void)p_expect(p, ")");
            if (!eval) return val_empty();
            if (err != SH_ERR_NONE) return val_err(err);
            switch (agg) {
            case 1: return val_num(sum);
            case 2: return count == 0 ? val_err(SH_ERR_DIV0) : val_num(sum / count);
            case 3: return val_num(count == 0 ? 0.0 : mn);
            case 4: return val_num(count == 0 ? 0.0 : mx);
            default: return val_num(count);
            }
        }
        if (sh_ci_eq(name, "TRUE")) return val_bool(1);
        if (sh_ci_eq(name, "FALSE")) return val_bool(0);
        int rr = 0, cc = 0;
        if (!sh_parse_ref_token(name, &rr, &cc)) return val_err(SH_ERR_NAME);
        if (!eval) return val_empty();
        if (!p->doc || p->sheet < 0 || p->sheet >= p->doc->nsheets) return val_err(SH_ERR_REF);
        if (rr >= p->doc->sheets[p->sheet].rows || cc >= p->doc->sheets[p->sheet].cols)
            return val_err(SH_ERR_REF);
        ShVal out;
        eval_cell(p->doc, p->sheet, rr, cc, &out);
        return out;
    }
    if (t->type == TK_OP && !strcmp(t->text, "(")) {
        p_adv(p);
        ShVal v = p_expr(p, eval, depth + 1);
        (void)p_expect(p, ")");
        return v;
    }
    p->syntax = 1;
    p_adv(p);
    return val_err(SH_ERR_VALUE);
}

static ShVal p_unary(ShP *p, int eval, int depth)
{
    int sign = 1;
    while (tok_op(p, "+") || tok_op(p, "-")) {
        if (tok_op(p, "-")) sign = -sign;
        p_adv(p);
    }
    ShVal v = p_primary(p, eval, depth);
    if (!eval) return v;
    if (v.kind == SH_VAL_ERR) return v;
    if (sign < 0) {
        double n = 0;
        if (val_to_num(&v, &n) != 0) return val_err(SH_ERR_VALUE);
        return val_num(-n);
    }
    return v;
}

static ShVal p_power(ShP *p, int eval, int depth)
{
    ShVal base = p_unary(p, eval, depth);
    if (!tok_op(p, "^")) return base;
    p_adv(p);
    int do_eval = eval && base.kind != SH_VAL_ERR;
    ShVal ex = p_unary(p, do_eval, depth);
    if (!eval) return base;
    if (base.kind == SH_VAL_ERR) return base;
    if (ex.kind == SH_VAL_ERR) return ex;
    double a = 0, b = 0;
    if (val_to_num(&base, &a) != 0 || val_to_num(&ex, &b) != 0) return val_err(SH_ERR_VALUE);
    double r = pow(a, b);
    if (!isfinite(r)) return val_err(SH_ERR_VALUE);
    return val_num(r);
}

static ShVal p_mul(ShP *p, int eval, int depth)
{
    ShVal left = p_power(p, eval, depth);
    while (tok_op(p, "*") || tok_op(p, "/")) {
        int div = tok_op(p, "/");
        p_adv(p);
        int do_eval = eval && left.kind != SH_VAL_ERR;
        ShVal right = p_power(p, do_eval, depth);
        if (!eval) continue;
        if (left.kind == SH_VAL_ERR) continue;
        if (right.kind == SH_VAL_ERR) { left = right; continue; }
        double a = 0, b = 0;
        if (val_to_num(&left, &a) != 0 || val_to_num(&right, &b) != 0) {
            left = val_err(SH_ERR_VALUE);
            continue;
        }
        if (div && b == 0.0) { left = val_err(SH_ERR_DIV0); continue; }
        double r = div ? a / b : a * b;
        if (!isfinite(r)) { left = val_err(SH_ERR_VALUE); continue; }
        left = val_num(r);
    }
    return left;
}

static ShVal p_add(ShP *p, int eval, int depth)
{
    ShVal left = p_mul(p, eval, depth);
    while (tok_op(p, "+") || tok_op(p, "-")) {
        int sub = tok_op(p, "-");
        p_adv(p);
        int do_eval = eval && left.kind != SH_VAL_ERR;
        ShVal right = p_mul(p, do_eval, depth);
        if (!eval) continue;
        if (left.kind == SH_VAL_ERR) continue;
        if (right.kind == SH_VAL_ERR) { left = right; continue; }
        double a = 0, b = 0;
        if (val_to_num(&left, &a) != 0 || val_to_num(&right, &b) != 0) {
            left = val_err(SH_ERR_VALUE);
            continue;
        }
        double r = sub ? a - b : a + b;
        if (!isfinite(r)) { left = val_err(SH_ERR_VALUE); continue; }
        left = val_num(r);
    }
    return left;
}

static ShVal p_cmp(ShP *p, int eval, int depth)
{
    ShVal left = p_add(p, eval, depth);
    while (tok_op(p, "=") || tok_op(p, "<>") || tok_op(p, "<") ||
           tok_op(p, ">") || tok_op(p, "<=") || tok_op(p, ">=")) {
        char op[3];
        snprintf(op, sizeof(op), "%.2s", p->t[p->at].text);
        p_adv(p);
        int do_eval = eval && left.kind != SH_VAL_ERR;
        ShVal right = p_add(p, do_eval, depth);
        if (!eval) continue;
        if (left.kind == SH_VAL_ERR) continue;
        if (right.kind == SH_VAL_ERR) { left = right; continue; }
        int c = val_cmp(&left, &right);
        int res = 0;
        if (!strcmp(op, "=")) res = c == 0;
        else if (!strcmp(op, "<>")) res = c != 0;
        else if (!strcmp(op, "<")) res = c < 0;
        else if (!strcmp(op, ">")) res = c > 0;
        else if (!strcmp(op, "<=")) res = c <= 0;
        else if (!strcmp(op, ">=")) res = c >= 0;
        left = val_bool(res);
    }
    return left;
}

static ShVal p_expr(ShP *p, int eval, int depth)
{
    if (depth > 32) {
        p->syntax = 1;
        return val_err(SH_ERR_CYCLE);
    }
    return p_cmp(p, eval, depth);
}

static void store_disp(ShCell *cell, const ShVal *v)
{
    char buf[SH_STR_MAX];
    free(cell->disp);
    cell->disp = NULL;
    switch (v->kind) {
    case SH_VAL_ERR:
        cell->err = (uint8_t)(v->err ? v->err : SH_ERR_VALUE);
        snprintf(buf, sizeof(buf), "%s", sh_err_text(cell->err));
        break;
    case SH_VAL_STR:
        cell->err = SH_ERR_NONE;
        snprintf(buf, sizeof(buf), "%s", v->str);
        break;
    case SH_VAL_BOOL:
        cell->err = SH_ERR_NONE;
        snprintf(buf, sizeof(buf), "%s", v->num != 0.0 ? "TRUE" : "FALSE");
        break;
    case SH_VAL_NUM:
        cell->err = SH_ERR_NONE;
        sh_format_number(v->num, cell->fmt, buf, sizeof(buf));
        break;
    default:
        cell->err = SH_ERR_NONE;
        buf[0] = '\0';
        break;
    }
    cell->disp = sh_dup(buf);
}

static void eval_plain_cell(ShCell *cell, ShVal *out)
{
    const char *raw = cell->raw ? cell->raw : "";
    double n = 0;
    if (cell->fmt == SH_FMT_TEXT) {
        *out = val_str(raw);
        return;
    }
    if (cell->fmt == SH_FMT_DATE) {
        if (sh_date_to_serial(raw, &n) == 0) { *out = val_num(n); return; }
        if (tp_parse_number(raw, &n) == 0) { *out = val_num(n); return; }
        *out = val_str(raw);
        return;
    }
    if (tp_parse_number(raw, &n) == 0) { *out = val_num(n); return; }
    *out = val_str(raw);
}

static void eval_cell(ShDoc *d, int sheet, int row, int col, ShVal *out)
{
    *out = val_empty();
    if (!sh_valid(d, sheet, row, col)) return;
    ShSheet *sh = &d->sheets[sheet];
    ShCell *cell = sh->cells[row * sh->cols + col];
    if (!cell || !cell->raw || !cell->raw[0]) return;
    if (cell->eval == 2) {
        if (cell->kind == SH_VAL_ERR) { *out = val_err(cell->err); return; }
        if (cell->kind == SH_VAL_STR) { *out = val_str(cell->disp ? cell->disp : ""); return; }
        if (cell->kind == SH_VAL_BOOL) { *out = val_bool(cell->num != 0.0); return; }
        if (cell->kind == SH_VAL_NUM) { *out = val_num(cell->num); return; }
        *out = val_empty();
        return;
    }
    if (cell->eval == 1) {
        *out = val_err(SH_ERR_CYCLE);
        return;
    }
    cell->eval = 1;
    ShVal v = val_empty();
    if (cell->raw[0] == '=') {
        ShTok *toks = (ShTok *)calloc(SH_TOK_MAX, sizeof(ShTok));
        if (!toks) {
            v = val_err(SH_ERR_VALUE);
        } else {
            int nt = 0;
            if (lex_formula(cell->raw + 1, toks, SH_TOK_MAX, &nt) != 0) {
                v = val_err(SH_ERR_VALUE);
            } else {
                ShP p;
                memset(&p, 0, sizeof(p));
                p.doc = d;
                p.sheet = sheet;
                p.row = row;
                p.col = col;
                p.t = toks;
                p.nt = nt;
                p.at = 0;
                v = p_expr(&p, 1, 0);
                if (p.syntax || p.t[p.at].type != TK_END) v = val_err(SH_ERR_VALUE);
                else if (v.kind == SH_VAL_ERR && v.err == 0) v.err = SH_ERR_VALUE;
            }
            free(toks);
        }
    } else {
        eval_plain_cell(cell, &v);
        if (v.kind == SH_VAL_STR) {
            /* Preserve long plain text in the display cell; only references
             * through formulas use the bounded SH_STR_MAX value buffer. */
            const char *raw = cell->raw ? cell->raw : "";
            cell->kind = SH_VAL_STR;
            cell->num = 0;
            cell->err = SH_ERR_NONE;
            free(cell->disp);
            cell->disp = sh_dup(raw);
            cell->eval = 2;
            *out = val_str(raw);
            return;
        }
    }
    cell->kind = (uint8_t)v.kind;
    cell->num = v.num;
    store_disp(cell, &v);
    cell->eval = 2;
    if (v.kind == SH_VAL_ERR) *out = val_err(cell->err);
    else if (v.kind == SH_VAL_STR) *out = val_str(cell->disp ? cell->disp : "");
    else *out = v;
}

void sh_recalc(ShDoc *d)
{
    if (!d) return;
    for (int si = 0; si < d->nsheets; si++) {
        ShSheet *s = &d->sheets[si];
        int n = s->rows * s->cols;
        for (int i = 0; i < n; i++) {
            ShCell *c = s->cells[i];
            if (!c) continue;
            free(c->disp);
            c->disp = NULL;
            c->kind = SH_VAL_EMPTY;
            c->num = 0;
            c->err = SH_ERR_NONE;
            c->eval = 0;
        }
    }
    for (int si = 0; si < d->nsheets; si++) {
        ShSheet *s = &d->sheets[si];
        for (int r = 0; r < s->rows; r++) {
            for (int c = 0; c < s->cols; c++) {
                ShCell *cell = s->cells[r * s->cols + c];
                if (!cell || !cell->raw || !cell->raw[0]) continue;
                ShVal v;
                eval_cell(d, si, r, c, &v);
            }
        }
    }
}

void sh_recalc_sheet(ShDoc *d, int sheet)
{
    (void)sheet;
    sh_recalc(d);
}

/* ------------------------------------------------------------------ */
/* Formula reference adjustment for row/column edits                   */
/* ------------------------------------------------------------------ */

static void pc_put(PcBuf *b, const char *s) { if (s && *s) pc_buf_append(b, s, strlen(s)); }

/* Rewrite cell refs in a formula for a row/column insertion or deletion.
 * is_row selects rows vs columns; insert=1 inserts at index at, insert=0
 * deletes the index at. Returns a malloc'd string (may equal raw contents). */
static char *adjust_formula(const char *raw, int is_row, int insert, int at)
{
    if (!raw || raw[0] != '=') return NULL;
    PcBuf b;
    pc_buf_init(&b);
    const char *p = raw;
    pc_buf_appendc(&b, '=');
    p++;
    while (*p) {
        if (*p == '"') {
            pc_buf_appendc(&b, *p++);
            while (*p) {
                if (*p == '\\' && p[1]) {
                    pc_buf_appendc(&b, *p++);
                    pc_buf_appendc(&b, *p++);
                    continue;
                }
                if (*p == '"') {
                    if (p[1] == '"') {
                        pc_buf_appendc(&b, *p++);
                        pc_buf_appendc(&b, *p++);
                        continue;
                    }
                    pc_buf_appendc(&b, *p++);
                    break;
                }
                pc_buf_appendc(&b, *p++);
            }
            continue;
        }
        if (isalpha((unsigned char)*p) || *p == '_') {
            size_t n = 0;
            while (isalnum((unsigned char)p[n]) || p[n] == '_') n++;
            char tok[64];
            if (n >= sizeof(tok)) n = sizeof(tok) - 1;
            memcpy(tok, p, n);
            tok[n] = '\0';
            int r = 0, c = 0;
            if (n < sizeof(tok) - 1 && sh_parse_ref_token(tok, &r, &c)) {
                int dead = 0;
                if (is_row) {
                    if (insert) {
                        if (r >= at) r++;
                    } else {
                        if (r == at) dead = 1;
                        else if (r > at) r--;
                    }
                } else {
                    if (insert) {
                        if (c >= at) c++;
                    } else {
                        if (c == at) dead = 1;
                        else if (c > at) c--;
                    }
                }
                if (dead || r < 0 || r >= SH_MAX_ROWS || c < 0 || c >= SH_MAX_COLS) {
                    pc_put(&b, "#REF!");
                } else {
                    char nm[24];
                    sh_cell_ref_name(r, c, nm, sizeof(nm));
                    pc_put(&b, nm);
                }
            } else {
                pc_buf_append(&b, tok, n);
            }
            p += n;
            continue;
        }
        pc_buf_appendc(&b, *p++);
    }
    size_t len = 0;
    char *res = pc_buf_take(&b, &len);
    if (!res) res = sh_dup("");
    return res;
}

static int sheet_adjust_formulas(ShSheet *s, int is_row, int insert, int at, char *err, size_t errcap)
{
    int n = s->rows * s->cols;
    for (int i = 0; i < n; i++) {
        ShCell *c = s->cells[i];
        if (!c || !c->raw || c->raw[0] != '=') continue;
        char *nr = adjust_formula(c->raw, is_row, insert, at);
        if (!nr) { sh_err(err, errcap, "out of memory adjusting formulas"); return -1; }
        if (strcmp(nr, c->raw) != 0) {
            free(c->raw);
            c->raw = nr;
        } else {
            free(nr);
        }
    }
    return 0;
}

int sh_insert_row(ShDoc *d, int sheet, int at, char *err, size_t errcap)
{
    if (!d || sheet < 0 || sheet >= d->nsheets) { sh_err(err, errcap, "no such sheet"); return -1; }
    ShSheet *s = &d->sheets[sheet];
    if (at < 0 || at > s->rows) { sh_err(err, errcap, "row position is out of range"); return -1; }
    if (s->rows >= SH_MAX_ROWS) { sh_err(err, errcap, "row limit reached (maximum %d)", SH_MAX_ROWS); return -1; }
    int nr = s->rows + 1, nc = s->cols;
    ShCell **nmat = (ShCell **)calloc((size_t)nr * (size_t)nc, sizeof(ShCell *));
    int *nrowh = (int *)realloc(s->rowh, sizeof(int) * (size_t)nr);
    if (!nmat) { sh_err(err, errcap, "out of memory inserting row"); return -1; }
    if (!nrowh) { free(nmat); sh_err(err, errcap, "out of memory inserting row"); return -1; }
    s->rowh = nrowh;
    if (sheet_adjust_formulas(s, 1, 1, at, err, errcap) != 0) { free(nmat); return -1; }
    for (int r = 0; r < s->rows; r++) {
        int dst = r < at ? r : r + 1;
        for (int c = 0; c < nc; c++) nmat[dst * nc + c] = s->cells[r * nc + c];
    }
    for (int r = s->rows; r > at; r--) s->rowh[r] = s->rowh[r - 1];
    s->rowh[at] = SH_DEFAULT_ROWH;
    free(s->cells);
    s->cells = nmat;
    s->rows = nr;
    return 0;
}

int sh_delete_row(ShDoc *d, int sheet, int at, char *err, size_t errcap)
{
    if (!d || sheet < 0 || sheet >= d->nsheets) { sh_err(err, errcap, "no such sheet"); return -1; }
    ShSheet *s = &d->sheets[sheet];
    if (at < 0 || at >= s->rows) { sh_err(err, errcap, "row position is out of range"); return -1; }
    if (s->rows <= 1) { sh_err(err, errcap, "cannot delete the last row"); return -1; }
    if (sheet_adjust_formulas(s, 1, 0, at, err, errcap) != 0) return -1;
    int nr = s->rows - 1, nc = s->cols;
    ShCell **nmat = (ShCell **)calloc((size_t)nr * (size_t)nc, sizeof(ShCell *));
    if (!nmat) { sh_err(err, errcap, "out of memory deleting row"); return -1; }
    for (int c = 0; c < nc; c++) sh_cell_free(s->cells[at * nc + c]);
    for (int r = 0; r < s->rows; r++) {
        if (r == at) continue;
        int dst = r < at ? r : r - 1;
        for (int c = 0; c < nc; c++) nmat[dst * nc + c] = s->cells[r * nc + c];
    }
    for (int r = at; r + 1 < s->rows; r++) s->rowh[r] = s->rowh[r + 1];
    free(s->cells);
    s->cells = nmat;
    s->rows = nr;
    return 0;
}

int sh_insert_col(ShDoc *d, int sheet, int at, char *err, size_t errcap)
{
    if (!d || sheet < 0 || sheet >= d->nsheets) { sh_err(err, errcap, "no such sheet"); return -1; }
    ShSheet *s = &d->sheets[sheet];
    if (at < 0 || at > s->cols) { sh_err(err, errcap, "column position is out of range"); return -1; }
    if (s->cols >= SH_MAX_COLS) { sh_err(err, errcap, "column limit reached (maximum %d)", SH_MAX_COLS); return -1; }
    int nr = s->rows, nc = s->cols + 1;
    ShCell **nmat = (ShCell **)calloc((size_t)nr * (size_t)nc, sizeof(ShCell *));
    int *ncolw = (int *)realloc(s->colw, sizeof(int) * (size_t)nc);
    if (!nmat) { sh_err(err, errcap, "out of memory inserting column"); return -1; }
    if (!ncolw) { free(nmat); sh_err(err, errcap, "out of memory inserting column"); return -1; }
    s->colw = ncolw;
    if (sheet_adjust_formulas(s, 0, 1, at, err, errcap) != 0) { free(nmat); return -1; }
    for (int r = 0; r < nr; r++) {
        for (int c = 0; c < s->cols; c++) {
            int dst = c < at ? c : c + 1;
            nmat[r * nc + dst] = s->cells[r * s->cols + c];
        }
    }
    for (int c = s->cols; c > at; c--) s->colw[c] = s->colw[c - 1];
    s->colw[at] = SH_DEFAULT_COLW;
    free(s->cells);
    s->cells = nmat;
    s->cols = nc;
    return 0;
}

int sh_delete_col(ShDoc *d, int sheet, int at, char *err, size_t errcap)
{
    if (!d || sheet < 0 || sheet >= d->nsheets) { sh_err(err, errcap, "no such sheet"); return -1; }
    ShSheet *s = &d->sheets[sheet];
    if (at < 0 || at >= s->cols) { sh_err(err, errcap, "column position is out of range"); return -1; }
    if (s->cols <= 1) { sh_err(err, errcap, "cannot delete the last column"); return -1; }
    if (sheet_adjust_formulas(s, 0, 0, at, err, errcap) != 0) return -1;
    int nr = s->rows, nc = s->cols - 1;
    ShCell **nmat = (ShCell **)calloc((size_t)nr * (size_t)nc, sizeof(ShCell *));
    if (!nmat) { sh_err(err, errcap, "out of memory deleting column"); return -1; }
    for (int r = 0; r < nr; r++) {
        sh_cell_free(s->cells[r * s->cols + at]);
        for (int c = 0; c < s->cols; c++) {
            if (c == at) continue;
            int dst = c < at ? c : c - 1;
            nmat[r * nc + dst] = s->cells[r * s->cols + c];
        }
    }
    for (int c = at; c + 1 < s->cols; c++) s->colw[c] = s->colw[c + 1];
    free(s->cells);
    s->cells = nmat;
    s->cols = nc;
    return 0;
}

int sh_set_col_width(ShDoc *d, int sheet, int col, int width)
{
    if (!sh_valid(d, sheet, 0, col)) return -1;
    if (width < 30) width = 30;
    if (width > 400) width = 400;
    d->sheets[sheet].colw[col] = width;
    return 0;
}

int sh_set_row_height(ShDoc *d, int sheet, int row, int height)
{
    if (!sh_valid(d, sheet, row, 0)) return -1;
    if (height < 18) height = 18;
    if (height > 160) height = 160;
    d->sheets[sheet].rowh[row] = height;
    return 0;
}

/* ------------------------------------------------------------------ */
/* TSV clipboard ranges                                                */
/* ------------------------------------------------------------------ */

static void tsv_append_field(PcBuf *b, const char *s)
{
    if (!s) s = "";
    size_t n = strlen(s);
    int quote = 0;
    if (n > 0 && (s[0] == ' ' || s[0] == '\t')) quote = 1;
    if (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) quote = 1;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == '"') { quote = 1; break; }
    }
    if (!quote) { if (n) pc_buf_append(b, s, n); return; }
    pc_buf_appendc(b, '"');
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '"') pc_buf_appendc(b, '"');
        pc_buf_appendc(b, s[i]);
    }
    pc_buf_appendc(b, '"');
}

char *sh_range_to_tsv(const ShDoc *d, int sheet, int r0, int c0, int r1, int c1,
                      size_t *out_len)
{
    if (out_len) *out_len = 0;
    if (!d || sheet < 0 || sheet >= d->nsheets) return sh_dup("");
    sh_norm_range(&r0, &c0, &r1, &c1);
    const ShSheet *s = &d->sheets[sheet];
    if (r0 < 0) r0 = 0;
    if (c0 < 0) c0 = 0;
    if (r1 >= s->rows) r1 = s->rows - 1;
    if (c1 >= s->cols) c1 = s->cols - 1;
    if (r0 > r1 || c0 > c1) return sh_dup("");
    PcBuf b;
    pc_buf_init(&b);
    for (int r = r0; r <= r1; r++) {
        if (r > r0) pc_buf_appendc(&b, '\n');
        for (int c = c0; c <= c1; c++) {
            if (c > c0) pc_buf_appendc(&b, '\t');
            tsv_append_field(&b, sh_cell_disp(d, sheet, r, c));
        }
    }
    size_t len = 0;
    char *res = pc_buf_take(&b, &len);
    if (!res) res = sh_dup("");
    if (out_len) *out_len = len;
    return res;
}

typedef struct {
    char ***rows;
    int *counts;
    int nrows, cap;
} TsvGrid;

static void tsv_grid_free(TsvGrid *g)
{
    if (!g) return;
    for (int r = 0; r < g->nrows; r++) {
        if (!g->rows[r]) continue;
        for (int c = 0; c < g->counts[r]; c++) free(g->rows[r][c]);
        free(g->rows[r]);
    }
    free(g->rows);
    free(g->counts);
    memset(g, 0, sizeof(*g));
}

static int tsv_grid_push_row(TsvGrid *g, char **cells, int n)
{
    if (g->nrows >= SH_MAX_ROWS) return -1;
    if (g->nrows == g->cap) {
        int ncap = g->cap ? g->cap * 2 : 32;
        if (ncap > SH_MAX_ROWS) ncap = SH_MAX_ROWS;
        char ***nr = (char ***)realloc(g->rows, sizeof(char **) * (size_t)ncap);
        if (!nr) return -1;
        g->rows = nr;
        int *nc = (int *)realloc(g->counts, sizeof(int) * (size_t)ncap);
        if (!nc) return -1;
        g->counts = nc;
        g->cap = ncap;
    }
    g->rows[g->nrows] = cells;
    g->counts[g->nrows] = n;
    g->nrows++;
    return 0;
}

static int tsv_push_cell(char ***cells, int *n, int *cap, const char *s, size_t len)
{
    if (*n >= SH_MAX_COLS) return -1;
    if (*n == *cap) {
        int ncap = *cap ? *cap * 2 : 8;
        if (ncap > SH_MAX_COLS) ncap = SH_MAX_COLS;
        char **nc = (char **)realloc(*cells, sizeof(char *) * (size_t)ncap);
        if (!nc) return -1;
        *cells = nc;
        *cap = ncap;
    }
    char *v = (char *)malloc(len + 1u);
    if (!v) return -1;
    if (len) memcpy(v, s, len);
    v[len] = '\0';
    (*cells)[(*n)++] = v;
    return 0;
}

/* Parse TSV clipboard text preserving empty rows and quoted fields. */
static int parse_tsv_grid(const char *tsv, TsvGrid *g, char *err, size_t errcap)
{
    memset(g, 0, sizeof(*g));
    size_t len = strlen(tsv);
    size_t i = 0;
    char **cells = NULL;
    int nc = 0, ccap = 0;
    PcBuf field;
    pc_buf_init(&field);
    int in_quotes = 0, row_started = 0;
    while (i <= len) {
        char ch = i < len ? tsv[i] : '\0';
        if (in_quotes) {
            if (ch == '"') {
                if (i + 1 < len && tsv[i + 1] == '"') { pc_buf_appendc(&field, '"'); i += 2; continue; }
                in_quotes = 0; i++; continue;
            }
            if (ch == '\0') break;
            if (ch == '\r' && i + 1 < len && tsv[i + 1] == '\n') { pc_buf_appendc(&field, '\n'); i += 2; continue; }
            pc_buf_appendc(&field, ch); i++; continue;
        }
        if (ch == '"' && field.len == 0) { in_quotes = 1; row_started = 1; i++; continue; }
        if (ch == '\t') {
            if (tsv_push_cell(&cells, &nc, &ccap, field.s ? field.s : "", field.len) != 0) goto oom;
            pc_buf_clear(&field);
            row_started = 1; i++; continue;
        }
        if (ch == '\n' || ch == '\r' || ch == '\0') {
            if (ch == '\r' && i + 1 < len && tsv[i + 1] == '\n') i++;
            if (row_started || field.len > 0 || nc > 0) {
                if (tsv_push_cell(&cells, &nc, &ccap, field.s ? field.s : "", field.len) != 0) goto oom;
                if (tsv_grid_push_row(g, cells, nc) != 0) goto oom;
                cells = NULL; nc = 0; ccap = 0;
                row_started = 0;
            } else if (i + 1 < len) {
                if (tsv_push_cell(&cells, &nc, &ccap, "", 0) != 0) goto oom;
                if (tsv_grid_push_row(g, cells, nc) != 0) goto oom;
                cells = NULL; nc = 0; ccap = 0;
            }
            pc_buf_clear(&field);
            i++;
            if (i > len) break;
            continue;
        }
        pc_buf_appendc(&field, ch);
        row_started = 1;
        i++;
    }
    if (in_quotes) {
        pc_buf_free(&field);
        if (cells) { for (int c = 0; c < nc; c++) free(cells[c]); free(cells); }
        tsv_grid_free(g);
        sh_err(err, errcap, "unterminated quoted clipboard field");
        return -1;
    }
    if (cells) { for (int c = 0; c < nc; c++) free(cells[c]); free(cells); }
    pc_buf_free(&field);
    return 0;
oom:
    pc_buf_free(&field);
    if (cells) { for (int c = 0; c < nc; c++) free(cells[c]); free(cells); }
    tsv_grid_free(g);
    sh_err(err, errcap, "out of memory parsing clipboard");
    return -1;
}

static int ensure_dims(ShDoc *d, int sheet, int rows, int cols)
{
    ShSheet *s = &d->sheets[sheet];
    if (rows <= s->rows && cols <= s->cols) return 0;
    if (rows > SH_MAX_ROWS || cols > SH_MAX_COLS) return -1;
    int nr = rows > s->rows ? rows : s->rows;
    int nc = cols > s->cols ? cols : s->cols;
    ShCell **nmat = (ShCell **)calloc((size_t)nr * (size_t)nc, sizeof(ShCell *));
    int *ncolw = (int *)realloc(s->colw, sizeof(int) * (size_t)nc);
    if (!nmat) return -1;
    if (!ncolw) { free(nmat); return -1; }
    s->colw = ncolw;
    int *nrowh = (int *)realloc(s->rowh, sizeof(int) * (size_t)nr);
    if (!nrowh) { free(nmat); return -1; }
    s->rowh = nrowh;
    for (int r = 0; r < s->rows; r++)
        for (int c = 0; c < s->cols; c++)
            nmat[r * nc + c] = s->cells[r * s->cols + c];
    for (int c = s->cols; c < nc; c++) s->colw[c] = SH_DEFAULT_COLW;
    for (int r = s->rows; r < nr; r++) s->rowh[r] = SH_DEFAULT_ROWH;
    free(s->cells);
    s->cells = nmat;
    s->rows = nr;
    s->cols = nc;
    return 0;
}

int sh_paste_tsv(ShDoc *d, int sheet, int at_row, int at_col, const char *tsv,
                 int *out_rows, int *out_cols, char *err, size_t errcap)
{
    if (out_rows) *out_rows = 0;
    if (out_cols) *out_cols = 0;
    if (!d || sheet < 0 || sheet >= d->nsheets) { sh_err(err, errcap, "no such sheet"); return -1; }
    if (!tsv || !tsv[0]) { sh_err(err, errcap, "clipboard is empty"); return -1; }
    if (at_row < 0 || at_col < 0) { sh_err(err, errcap, "paste position is out of range"); return -1; }
    TsvGrid g;
    if (parse_tsv_grid(tsv, &g, err, errcap) != 0) return -1;
    int nrows = g.nrows;
    int ncols = 0;
    if (nrows > 0) {
        for (int r = 0; r < nrows; r++) if (g.counts[r] > ncols) ncols = g.counts[r];
    }
    if (nrows <= 0 || ncols <= 0) {
        tsv_grid_free(&g);
        sh_err(err, errcap, "clipboard has no cells");
        return -1;
    }
    if (at_row + nrows > SH_MAX_ROWS || at_col + ncols > SH_MAX_COLS ||
        ensure_dims(d, sheet, at_row + nrows, at_col + ncols) != 0) {
        tsv_grid_free(&g);
        sh_err(err, errcap, "pasted range exceeds sheet limits (%d rows, %d columns)", SH_MAX_ROWS, SH_MAX_COLS);
        return -1;
    }
    for (int r = 0; r < nrows; r++) {
        for (int c = 0; c < ncols; c++) {
            const char *val = c < g.counts[r] ? g.rows[r][c] : "";
            if (sh_set_raw(d, sheet, at_row + r, at_col + c, val) != 0) {
                tsv_grid_free(&g);
                sh_err(err, errcap, "out of memory pasting values");
                return -1;
            }
        }
    }
    if (out_rows) *out_rows = nrows;
    if (out_cols) *out_cols = ncols;
    tsv_grid_free(&g);
    return 0;
}

/* ------------------------------------------------------------------ */
/* .ptable and CSV/DSV I/O                                             */
/* ------------------------------------------------------------------ */

static void buf_printf(PcBuf *b, const char *fmt, ...)
{
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n > 0) pc_buf_append(b, tmp, (size_t)n < sizeof(tmp) ? (size_t)n : sizeof(tmp) - 1u);
}

static int sh_save_ptable(const ShDoc *d, const char *path, char *err, size_t errcap)
{
    PcBuf b;
    pc_buf_init(&b);
    buf_printf(&b, "PTABLE 1\nactive %d\nsheets %d\n", d->active, d->nsheets);
    for (int si = 0; si < d->nsheets; si++) {
        const ShSheet *s = &d->sheets[si];
        buf_printf(&b, "sheet %s\n", s->name);
        buf_printf(&b, "dims %d %d\n", s->rows, s->cols);
        for (int c = 0; c < s->cols; c++) buf_printf(&b, "col %d %d\n", c, s->colw[c]);
        for (int r = 0; r < s->rows; r++) buf_printf(&b, "row %d %d\n", r, s->rowh[r]);
        for (int r = 0; r < s->rows; r++) {
            for (int c = 0; c < s->cols; c++) {
                const ShCell *cell = s->cells[r * s->cols + c];
                if (!cell) continue;
                const char *raw = cell->raw ? cell->raw : "";
                size_t rl = strlen(raw);
                if (rl == 0 && cell->fmt == SH_FMT_GENERAL) continue;
                buf_printf(&b, "cell %d %d %d %zu\n", r, c, (int)cell->fmt, rl);
                if (rl) pc_buf_append(&b, raw, rl);
                pc_buf_appendc(&b, '\n');
            }
        }
        buf_printf(&b, "endsheet\n");
    }
    size_t len = 0;
    char *data = pc_buf_take(&b, &len);
    if (!data) { sh_err(err, errcap, "out of memory writing file"); return -1; }
    int rc = pc_write_file_atomic(path, data, len, err, errcap);
    free(data);
    return rc;
}

typedef struct {
    const char *p;
    const char *end;
    int lineno;
} PtCursor;

static int pt_next_line(PtCursor *c, const char **line, size_t *llen)
{
    if (c->p >= c->end) return 0;
    const char *start = c->p;
    const char *nl = (const char *)memchr(c->p, '\n', (size_t)(c->end - c->p));
    const char *stop = nl ? nl : c->end;
    const char *ls = start, *le = stop;
    if (le > ls && le[-1] == '\r') le--;
    c->p = nl ? nl + 1 : c->end;
    c->lineno++;
    *line = ls;
    *llen = (size_t)(le - ls);
    return 1;
}

static int line_eq(const char *l, size_t n, const char *s)
{
    size_t sn = strlen(s);
    return n == sn && memcmp(l, s, sn) == 0;
}
static int line_prefix(const char *l, size_t n, const char *pre, const char **rest, size_t *restlen)
{
    size_t pn = strlen(pre);
    if (n < pn || memcmp(l, pre, pn) != 0) return 0;
    if (rest) *rest = l + pn;
    if (restlen) *restlen = n - pn;
    return 1;
}

static int parse_ptable(const char *data, size_t len, ShDoc *out, char *err, size_t errcap)
{
    PtCursor cur;
    cur.p = data;
    cur.end = data + len;
    cur.lineno = 0;
    const char *rawline = NULL;
    size_t ll = 0;
    if (!pt_next_line(&cur, &rawline, &ll) || !line_eq(rawline, ll, "PTABLE 1")) {
        sh_err(err, errcap, "not a PTABLE 1 file");
        return -1;
    }
    ShDoc tmp;
    sh_doc_init(&tmp);
    int expected = -1, active = 0;
    int block = 0;
    char pending_name[64] = "";
    int in_sheet = 0;
    while (pt_next_line(&cur, &rawline, &ll)) {
        char lbuf[512];
        if (ll >= sizeof(lbuf)) {
            sh_err(err, errcap, "ptable line too long at line %d", cur.lineno);
            sh_doc_free(&tmp);
            return -1;
        }
        memcpy(lbuf, rawline, ll);
        lbuf[ll] = '\0';
        const char *line = lbuf;
        if (!in_sheet) {
            if (line_prefix(line, ll, "active ", &line, &ll)) {
                char *endp = NULL;
                long v = strtol(line, &endp, 10);
                active = (int)v;
                continue;
            }
            if (line_prefix(line, ll, "sheets ", &line, &ll)) {
                long v = strtol(line, NULL, 10);
                if (v < 1 || v > SH_MAX_SHEETS) { sh_err(err, errcap, "invalid ptable sheet count"); sh_doc_free(&tmp); return -1; }
                expected = (int)v;
                continue;
            }
            if (line_prefix(line, ll, "sheet ", &line, &ll)) {
                if (tmp.nsheets >= SH_MAX_SHEETS) { sh_err(err, errcap, "too many sheets in ptable"); sh_doc_free(&tmp); return -1; }
                if (ll == 0 || ll >= sizeof(pending_name)) { sh_err(err, errcap, "invalid ptable sheet name"); sh_doc_free(&tmp); return -1; }
                memcpy(pending_name, line, ll);
                pending_name[ll] = '\0';
                if (!sh_name_ok(pending_name, err, errcap)) { sh_doc_free(&tmp); return -1; }
                for (int i = 0; i < tmp.nsheets; i++) {
                    if (sh_ci_eq(tmp.sheets[i].name, pending_name)) {
                        sh_err(err, errcap, "duplicate sheet name in ptable");
                        sh_doc_free(&tmp);
                        return -1;
                    }
                }
                in_sheet = 1;
                continue;
            }
            sh_err(err, errcap, "unexpected ptable line %d", cur.lineno);
            sh_doc_free(&tmp);
            return -1;
        }
        /* inside a sheet block */
        if (line_eq(line, ll, "endsheet")) {
            if (block <= 0) { sh_err(err, errcap, "ptable sheet has no dimensions"); sh_doc_free(&tmp); return -1; }
            in_sheet = 0;
            pending_name[0] = '\0';
            block = 0;
            continue;
        }
        const char *rest = NULL;
        size_t rl = 0;
        if (line_prefix(line, ll, "dims ", &rest, &rl)) {
            if (block > 0) { sh_err(err, errcap, "duplicate ptable dims"); sh_doc_free(&tmp); return -1; }
            int rows = 0, cols = 0;
            if (sscanf(rest, "%d %d", &rows, &cols) != 2 ||
                rows < 1 || rows > SH_MAX_ROWS || cols < 1 || cols > SH_MAX_COLS) {
                sh_err(err, errcap, "invalid ptable dimensions");
                sh_doc_free(&tmp);
                return -1;
            }
            if (sh_sheet_alloc(&tmp.sheets[tmp.nsheets], pending_name, rows, cols) != 0) {
                sh_err(err, errcap, "out of memory loading ptable");
                sh_doc_free(&tmp);
                return -1;
            }
            tmp.nsheets++;
            block = tmp.nsheets;
            continue;
        }
        if (block <= 0) {
            sh_err(err, errcap, "ptable sheet data before dims");
            sh_doc_free(&tmp);
            return -1;
        }
        ShSheet *sh = &tmp.sheets[block - 1];
        if (line_prefix(line, ll, "col ", &rest, &rl)) {
            int idx = -1, v = 0;
            if (sscanf(rest, "%d %d", &idx, &v) != 2 || idx < 0 || idx >= sh->cols) {
                sh_err(err, errcap, "invalid ptable column width line");
                sh_doc_free(&tmp);
                return -1;
            }
            if (v < 30) v = 30;
            if (v > 400) v = 400;
            sh->colw[idx] = v;
            continue;
        }
        if (line_prefix(line, ll, "row ", &rest, &rl)) {
            int idx = -1, v = 0;
            if (sscanf(rest, "%d %d", &idx, &v) != 2 || idx < 0 || idx >= sh->rows) {
                sh_err(err, errcap, "invalid ptable row height line");
                sh_doc_free(&tmp);
                return -1;
            }
            if (v < 18) v = 18;
            if (v > 160) v = 160;
            sh->rowh[idx] = v;
            continue;
        }
        if (line_prefix(line, ll, "cell ", &rest, &rl)) {
            int r = -1, c = -1, fmt = 0;
            size_t rawlen = 0;
            char tail[8] = "";
            int nf = sscanf(rest, "%d %d %d %zu %7s", &r, &c, &fmt, &rawlen, tail);
            if (nf != 4 || r < 0 || r >= sh->rows || c < 0 || c >= sh->cols ||
                fmt < 0 || fmt > 3 || rawlen > TP_MAX_FILE_BYTES ||
                (size_t)(cur.end - cur.p) < rawlen) {
                sh_err(err, errcap, "invalid ptable cell line at line %d", cur.lineno);
                sh_doc_free(&tmp);
                return -1;
            }
            char *raw = (char *)malloc(rawlen + 1u);
            if (!raw) { sh_err(err, errcap, "out of memory loading ptable"); sh_doc_free(&tmp); return -1; }
            if (rawlen) memcpy(raw, cur.p, rawlen);
            raw[rawlen] = '\0';
            cur.p += rawlen;
            if (cur.p < cur.end && *cur.p == '\r') cur.p++;
            if (cur.p >= cur.end || *cur.p != '\n') {
                free(raw);
                sh_err(err, errcap, "malformed ptable cell payload");
                sh_doc_free(&tmp);
                return -1;
            }
            cur.p++;
            if (sh_set_format(&tmp, block - 1, r, c, fmt) != 0 ||
                sh_set_raw(&tmp, block - 1, r, c, raw) != 0) {
                free(raw);
                sh_err(err, errcap, "out of memory loading ptable");
                sh_doc_free(&tmp);
                return -1;
            }
            free(raw);
            continue;
        }
        sh_err(err, errcap, "unexpected ptable line %d", cur.lineno);
        sh_doc_free(&tmp);
        return -1;
    }
    if (in_sheet || tmp.nsheets < 1 || (expected >= 0 && tmp.nsheets != expected) ||
        active < 0 || active >= tmp.nsheets) {
        sh_err(err, errcap, "truncated or inconsistent ptable file");
        sh_doc_free(&tmp);
        return -1;
    }
    tmp.active = active;
    sh_recalc(&tmp);
    sh_doc_free(out);
    *out = tmp;
    return 0;
}

int sh_export_active_csv(const ShDoc *d, char delim, char **out, size_t *out_len,
                         char *err, size_t errcap)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (!d || d->active < 0 || d->active >= d->nsheets) {
        sh_err(err, errcap, "no active sheet");
        return -1;
    }
    int mr = -1, mc = -1;
    sh_used_bounds(d, d->active, &mr, &mc);
    Table t;
    tp_table_init(&t);
    if (mr >= 0 && mc >= 0) {
        t.ncols = mc + 1;
        for (int r = 0; r <= mr; r++) {
            char **row = (char **)calloc((size_t)t.ncols, sizeof(char *));
            if (!row) { tp_table_free(&t); sh_err(err, errcap, "out of memory exporting CSV"); return -1; }
            for (int c = 0; c < t.ncols; c++) {
                row[c] = sh_dup(sh_cell_disp(d, d->active, r, c));
                if (!row[c]) {
                    for (int k = 0; k < c; k++) free(row[k]);
                    free(row);
                    tp_table_free(&t);
                    sh_err(err, errcap, "out of memory exporting CSV");
                    return -1;
                }
            }
            if (t.nrows == t.cap) {
                int ncap = t.cap ? t.cap * 2 : 64;
                if (ncap > TP_MAX_ROWS) ncap = TP_MAX_ROWS;
                char ***nr = (char ***)realloc(t.rows, sizeof(char **) * (size_t)ncap);
                if (!nr) {
                    for (int k = 0; k < t.ncols; k++) free(row[k]);
                    free(row);
                    tp_table_free(&t);
                    sh_err(err, errcap, "out of memory exporting CSV");
                    return -1;
                }
                t.rows = nr;
                t.cap = ncap;
            }
            t.rows[t.nrows++] = row;
        }
    }
    char *data = NULL;
    size_t len = 0;
    int rc = tp_serialize_dsv(&t, delim ? delim : ',', &data, &len);
    tp_table_free(&t);
    if (rc != 0) {
        sh_err(err, errcap, "out of memory exporting CSV");
        return -1;
    }
    if (out) *out = data; else free(data);
    if (out_len) *out_len = len;
    return 0;
}

int sh_doc_from_table(ShDoc *d, const Table *t, char *err, size_t errcap)
{
    if (!d || !t) return -1;
    if (t->nrows > SH_MAX_ROWS || t->ncols > SH_MAX_COLS) {
        sh_err(err, errcap, "table exceeds spreadsheet limits (%d rows, %d columns)", SH_MAX_ROWS, SH_MAX_COLS);
        return -1;
    }
    ShDoc tmp;
    sh_doc_init(&tmp);
    int idx = 0;
    if (sh_doc_add_sheet(&tmp, "Sheet1", &idx, err, errcap) != 0) { sh_doc_free(&tmp); return -1; }
    int rows = t->nrows > SH_DEFAULT_ROWS ? t->nrows : SH_DEFAULT_ROWS;
    int cols = t->ncols > SH_DEFAULT_COLS ? t->ncols : SH_DEFAULT_COLS;
    if (rows > SH_MAX_ROWS) rows = SH_MAX_ROWS;
    if (cols > SH_MAX_COLS) cols = SH_MAX_COLS;
    if (rows > tmp.sheets[0].rows || cols > tmp.sheets[0].cols) {
        ShSheet *s = &tmp.sheets[0];
        ShCell **nmat = (ShCell **)calloc((size_t)rows * (size_t)cols, sizeof(ShCell *));
        int *ncolw = (int *)realloc(s->colw, sizeof(int) * (size_t)cols);
        int *nrowh = (int *)realloc(s->rowh, sizeof(int) * (size_t)rows);
        if (!nmat || !ncolw || !nrowh) {
            free(nmat); if (!ncolw) { /* old colw still owned by sheet */ } else s->colw = ncolw;
            if (nrowh) s->rowh = nrowh;
            sh_doc_free(&tmp);
            sh_err(err, errcap, "out of memory importing table");
            return -1;
        }
        s->colw = ncolw;
        s->rowh = nrowh;
        for (int r = 0; r < s->rows; r++)
            for (int c = 0; c < s->cols; c++)
                nmat[r * cols + c] = s->cells[r * s->cols + c];
        for (int c = s->cols; c < cols; c++) s->colw[c] = SH_DEFAULT_COLW;
        for (int r = s->rows; r < rows; r++) s->rowh[r] = SH_DEFAULT_ROWH;
        free(s->cells);
        s->cells = nmat;
        s->rows = rows;
        s->cols = cols;
    }
    for (int r = 0; r < t->nrows; r++) {
        for (int c = 0; c < t->ncols; c++) {
            const char *v = tp_cell(t, r, c);
            if (v[0] && sh_set_raw(&tmp, 0, r, c, v) != 0) {
                sh_doc_free(&tmp);
                sh_err(err, errcap, "out of memory importing table");
                return -1;
            }
        }
    }
    sh_recalc(&tmp);
    sh_doc_free(d);
    *d = tmp;
    return 0;
}

int sh_doc_load(ShDoc *d, const char *path, char *err, size_t errcap)
{
    if (!d || !path) { sh_err(err, errcap, "no file path"); return -1; }
    {
        size_t plen = strlen(path);
        if (plen >= 5 && sh_ci_eq(path + plen - 5, ".xlsx"))
            return tp_xlsx_import(d, path, err, errcap);
    }
    size_t len = 0;
    unsigned char *data = pc_read_file(path, TP_MAX_FILE_BYTES, &len, err, errcap);
    if (!data) return -1;
    if (len >= 7 && memcmp(data, "PTABLE ", 7) == 0) {
        int rc = parse_ptable((const char *)data, len, d, err, errcap);
        free(data);
        return rc;
    }
    char delim = tp_delim_from_path_hint(path);
    if (!delim) delim = tp_detect_delimiter((const char *)data, len);
    Table t;
    int rc = tp_parse_dsv((const char *)data, len, delim, 0, &t, err, errcap);
    free(data);
    if (rc != 0) return -1;
    rc = sh_doc_from_table(d, &t, err, errcap);
    tp_table_free(&t);
    return rc;
}

int sh_doc_save(const ShDoc *d, const char *path, char *err, size_t errcap)
{
    if (!d || !path) { sh_err(err, errcap, "no file path"); return -1; }
    if (d->nsheets <= 0) { sh_err(err, errcap, "workbook has no sheets"); return -1; }
    {
        size_t plen = strlen(path);
        if (plen >= 5 && sh_ci_eq(path + plen - 5, ".xlsx"))
            return tp_xlsx_export(d, path, err, errcap);
    }
    char delim = tp_delim_from_path_hint(path);
    if (delim) {
        char *data = NULL;
        size_t len = 0;
        if (sh_export_active_csv(d, delim, &data, &len, err, errcap) != 0) return -1;
        int rc = pc_write_file_atomic(path, data, len, err, errcap);
        free(data);
        return rc;
    }
    return sh_save_ptable(d, path, err, errcap);
}
