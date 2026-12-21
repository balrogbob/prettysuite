/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* table.c - tablepretty's table model, DSV parser/writer and pure transforms. */
#define _GNU_SOURCE
#include "table.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static void tp_err(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static char *tp_dup(const char *s)
{
    if (!s) s = "";
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1u);
    if (!p) return NULL;
    memcpy(p, s, n + 1u);
    return p;
}

static int tp_ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static int tp_ci_contains(const char *hay, const char *needle)
{
    if (!needle || !needle[0]) return 1;
    for (const char *p = hay; *p; p++) {
        const char *h = p, *q = needle;
        while (*h && *q && tolower((unsigned char)*h) == tolower((unsigned char)*q)) {
            h++; q++;
        }
        if (!*q) return 1;
    }
    return 0;
}

void tp_table_init(Table *t)
{
    if (!t) return;
    memset(t, 0, sizeof(*t));
}

void tp_table_free(Table *t)
{
    if (!t) return;
    for (int r = 0; r < t->nrows; r++) {
        if (!t->rows[r]) continue;
        for (int c = 0; c < t->ncols; c++) free(t->rows[r][c]);
        free(t->rows[r]);
    }
    free(t->rows);
    memset(t, 0, sizeof(*t));
}

int tp_cell_valid(const Table *t, int row, int col)
{
    return t && row >= 0 && row < t->nrows && col >= 0 && col < t->ncols;
}

const char *tp_cell(const Table *t, int row, int col)
{
    if (!tp_cell_valid(t, row, col) || !t->rows[row] || !t->rows[row][col]) return "";
    return t->rows[row][col];
}

int tp_data_start(const Table *t)
{
    return (t && t->has_header && t->nrows > 0) ? 1 : 0;
}

int tp_data_rows(const Table *t)
{
    if (!t || t->nrows <= 0) return 0;
    int d = t->nrows - tp_data_start(t);
    return d > 0 ? d : 0;
}

/* Append an owned ncols row to an initialized table. */
static int tp_append_owned_row(Table *t, char **cells)
{
    if (!t) return -1;
    if (t->nrows >= TP_MAX_ROWS) return -1;
    if (t->nrows == t->cap) {
        int ncap = t->cap ? t->cap * 2 : 64;
        if (ncap > TP_MAX_ROWS) ncap = TP_MAX_ROWS;
        char ***nr = (char ***)realloc(t->rows, sizeof(char **) * (size_t)ncap);
        if (!nr) return -1;
        t->rows = nr;
        t->cap = ncap;
    }
    t->rows[t->nrows++] = cells;
    return 0;
}

int tp_add_empty_row(Table *t)
{
    if (!t || t->nrows >= TP_MAX_ROWS) return -1;
    char **row = (char **)calloc((size_t)(t->ncols > 0 ? t->ncols : 1), sizeof(char *));
    if (!row) return -1;
    for (int c = 0; c < t->ncols; c++) {
        row[c] = tp_dup("");
        if (!row[c]) {
            for (int k = 0; k < c; k++) free(row[k]);
            free(row);
            return -1;
        }
    }
    if (tp_append_owned_row(t, row) != 0) {
        for (int c = 0; c < t->ncols; c++) free(row[c]);
        free(row);
        return -1;
    }
    return 0;
}

int tp_table_clone(const Table *src, Table *dst)
{
    if (!src || !dst) return -1;
    tp_table_init(dst);
    dst->ncols = src->ncols;
    dst->has_header = src->has_header;
    for (int r = 0; r < src->nrows; r++) {
        char **row = (char **)calloc((size_t)(src->ncols > 0 ? src->ncols : 1), sizeof(char *));
        if (!row) { tp_table_free(dst); return -1; }
        for (int c = 0; c < src->ncols; c++) {
            row[c] = tp_dup(tp_cell(src, r, c));
            if (!row[c]) {
                for (int k = 0; k < c; k++) free(row[k]);
                free(row);
                tp_table_free(dst);
                return -1;
            }
        }
        if (tp_append_owned_row(dst, row) != 0) {
            for (int c = 0; c < src->ncols; c++) free(row[c]);
            free(row);
            tp_table_free(dst);
            return -1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* DSV parsing / serialization                                         */
/* ------------------------------------------------------------------ */

char tp_delim_from_path_hint(const char *path)
{
    if (!path) return '\0';
    const char *base = strrchr(path, '/');
    if (!base) base = strrchr(path, '\\');
    base = base ? base + 1 : path;
    const char *dot = strrchr(base, '.');
    if (!dot || !dot[1]) return '\0';
    if (!strcasecmp(dot, ".tsv") || !strcasecmp(dot, ".tab")) return '\t';
    if (!strcasecmp(dot, ".csv")) return ',';
    if (!strcasecmp(dot, ".psv") || !strcasecmp(dot, ".pipe")) return '|';
    if (!strcasecmp(dot, ".scsv") || !strcasecmp(dot, ".ssv")) return ';';
    return '\0';
}

char tp_delim_for_path(const char *path, char fallback)
{
    char h = tp_delim_from_path_hint(path);
    return h ? h : fallback;
}

char tp_detect_delimiter(const char *data, size_t len)
{
    if (!data || len == 0) return ',';
    size_t count[4] = { 0, 0, 0, 0 }; /* tab, comma, semicolon, pipe */
    int in_quotes = 0;
    for (size_t i = 0; i < len; i++) {
        char c = data[i];
        if (in_quotes) {
            if (c == '"') {
                if (i + 1 < len && data[i + 1] == '"') i++;
                else in_quotes = 0;
            }
            continue;
        }
        if (c == '"') { in_quotes = 1; continue; }
        if (c == '\n' || c == '\r') break;
        if (c == '\t') count[0]++;
        else if (c == ',') count[1]++;
        else if (c == ';') count[2]++;
        else if (c == '|') count[3]++;
    }
    size_t best = count[0];
    char ch = '\t';
    if (count[1] > best) { best = count[1]; ch = ','; }
    if (count[2] > best) { best = count[2]; ch = ';'; }
    if (count[3] > best) { best = count[3]; ch = '|'; }
    if (best == 0) return ',';
    return ch;
}

/* Push a field copy into the current row cells. */
static int row_push_cell(char ***cells, int *n, int *cap, const char *data, size_t len)
{
    if (*n >= TP_MAX_COLS) return -1;
    if (*n == *cap) {
        int ncap = *cap ? *cap * 2 : 8;
        if (ncap > TP_MAX_COLS) ncap = TP_MAX_COLS;
        char **nc = (char **)realloc(*cells, sizeof(char *) * (size_t)ncap);
        if (!nc) return -1;
        *cells = nc;
        *cap = ncap;
    }
    char *s = (char *)malloc(len + 1u);
    if (!s) return -1;
    if (len) memcpy(s, data, len);
    s[len] = '\0';
    (*cells)[(*n)++] = s;
    return 0;
}

int tp_parse_dsv(const char *data, size_t len, char delim, int has_header,
                 Table *out, char *err, size_t errcap)
{
    if (!out) return -1;
    tp_table_init(out);
    if (!data) { data = ""; len = 0; }
    if (delim == '\0') delim = ',';
    size_t pos = 0;
    if (len >= 3 && (unsigned char)data[0] == 0xEF &&
        (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF) pos = 3;

    char ***rows = NULL;
    int *counts = NULL;
    int nrows = 0, caprows = 0;
    char **cells = NULL;
    int ncells = 0, capcells = 0;
    PcBuf field;
    pc_buf_init(&field);
    int in_quotes = 0;
    int row_started = 0;

    #define CLEANUP_PARSE() do { \
        if (cells) { \
            for (int _k = 0; _k < ncells; _k++) free(cells[_k]); \
            free(cells); \
        } \
        if (rows) { \
            for (int _r = 0; _r < nrows; _r++) { \
                for (int _c = 0; _c < counts[_r]; _c++) free(rows[_r][_c]); \
                free(rows[_r]); \
            } \
            free(rows); \
        } \
        free(counts); \
        pc_buf_free(&field); \
    } while (0)

    #define PUSH_FIELD() do { \
        if (row_push_cell(&cells, &ncells, &capcells, field.s ? field.s : "", field.len) != 0) { \
            tp_err(err, errcap, "out of memory or too many columns (limit %d)", TP_MAX_COLS); \
            CLEANUP_PARSE(); return -1; \
        } \
        pc_buf_clear(&field); \
    } while (0)

    #define PUSH_ROW() do { \
        if (nrows >= TP_MAX_ROWS) { \
            tp_err(err, errcap, "too many rows (limit %d)", TP_MAX_ROWS); \
            CLEANUP_PARSE(); return -1; \
        } \
        if (nrows == caprows) { \
            int ncap = caprows ? caprows * 2 : 64; \
            if (ncap > TP_MAX_ROWS) ncap = TP_MAX_ROWS; \
            char ***nr = (char ***)realloc(rows, sizeof(char **) * (size_t)ncap); \
            if (!nr) { tp_err(err, errcap, "out of memory"); CLEANUP_PARSE(); return -1; } \
            rows = nr; \
            int *ncn = (int *)realloc(counts, sizeof(int) * (size_t)ncap); \
            if (!ncn) { tp_err(err, errcap, "out of memory"); CLEANUP_PARSE(); return -1; } \
            counts = ncn; caprows = ncap; \
        } \
        rows[nrows] = cells; counts[nrows] = ncells; nrows++; \
        cells = NULL; ncells = 0; capcells = 0; \
    } while (0)

    for (size_t i = pos; i < len; i++) {
        unsigned char c = (unsigned char)data[i];
        if (in_quotes) {
            if (c == '"') {
                if (i + 1 < len && data[i + 1] == '"') {
                    pc_buf_appendc(&field, '"');
                    i++;
                } else {
                    in_quotes = 0;
                }
            } else if (c == '\r' && i + 1 < len && data[i + 1] == '\n') {
                pc_buf_appendc(&field, '\n');
                i++;
            } else if (c != '\0') {
                pc_buf_appendc(&field, (char)c);
            }
            continue;
        }
        if (c == '"' && field.len == 0) {
            in_quotes = 1;
            row_started = 1;
        } else if (c == (unsigned char)delim) {
            PUSH_FIELD();
            row_started = 1;
        } else if (c == '\n') {
            if (row_started || field.len > 0 || ncells > 0) {
                PUSH_FIELD();
                PUSH_ROW();
            }
            row_started = 0;
        } else if (c == '\r') {
            if (i + 1 < len && data[i + 1] == '\n') continue;
            if (row_started || field.len > 0 || ncells > 0) {
                PUSH_FIELD();
                PUSH_ROW();
            }
            row_started = 0;
        } else if (c != '\0') {
            pc_buf_appendc(&field, (char)c);
            row_started = 1;
        }
    }
    if (in_quotes) {
        tp_err(err, errcap, "unterminated quoted field");
        CLEANUP_PARSE();
        return -1;
    }
    if (row_started || field.len > 0 || ncells > 0) {
        PUSH_FIELD();
        PUSH_ROW();
    }
    #undef PUSH_FIELD
    #undef PUSH_ROW

    int ncols = 0;
    for (int r = 0; r < nrows; r++) if (counts[r] > ncols) ncols = counts[r];
    if (ncols > TP_MAX_COLS) {
        tp_err(err, errcap, "too many columns (limit %d)", TP_MAX_COLS);
        CLEANUP_PARSE();
        return -1;
    }
    if (nrows == 0) ncols = 0;
    out->ncols = ncols;
    out->has_header = has_header && nrows > 0;
    for (int r = 0; r < nrows; r++) {
        char **row = (char **)calloc((size_t)(ncols > 0 ? ncols : 1), sizeof(char *));
        if (!row) { tp_err(err, errcap, "out of memory"); CLEANUP_PARSE(); tp_table_free(out); return -1; }
        for (int c = 0; c < ncols; c++) {
            row[c] = tp_dup(c < counts[r] ? rows[r][c] : "");
            if (!row[c]) {
                for (int k = 0; k < c; k++) free(row[k]);
                free(row);
                tp_err(err, errcap, "out of memory");
                CLEANUP_PARSE();
                tp_table_free(out);
                return -1;
            }
        }
        if (tp_append_owned_row(out, row) != 0) {
            for (int c = 0; c < ncols; c++) free(row[c]);
            free(row);
            tp_err(err, errcap, "out of memory");
            CLEANUP_PARSE();
            tp_table_free(out);
            return -1;
        }
    }
    CLEANUP_PARSE();
    #undef CLEANUP_PARSE
    return 0;
}

int tp_parse_file(const char *path, char delimiter, int has_header, Table *out,
                  char *err, size_t errcap, char *used_delim)
{
    tp_table_init(out);
    size_t len = 0;
    unsigned char *data = pc_read_file(path, TP_MAX_FILE_BYTES, &len, err, errcap);
    if (!data) return -1;
    char delim = delimiter;
    if (!delim) {
        delim = tp_delim_from_path_hint(path);
        if (!delim) delim = tp_detect_delimiter((const char *)data, len);
    }
    int rc = tp_parse_dsv((const char *)data, len, delim, has_header, out, err, errcap);
    free(data);
    if (rc == 0 && used_delim) *used_delim = delim;
    return rc;
}

int tp_serialize_dsv(const Table *t, char delim, char **out, size_t *out_len)
{
    if (!t || !out) return -1;
    *out = NULL;
    if (out_len) *out_len = 0;
    PcBuf b;
    pc_buf_init(&b);
    if (!delim) delim = ',';
    for (int r = 0; r < t->nrows; r++) {
        for (int c = 0; c < t->ncols; c++) {
            if (c > 0) pc_buf_appendc(&b, delim);
            const char *s = tp_cell(t, r, c);
            size_t n = strlen(s);
            int quote = 0;
            if (n > 0 && (s[0] == ' ' || s[0] == '\t' || s[n - 1] == ' ' || s[n - 1] == '\t')) quote = 1;
            for (size_t i = 0; i < n; i++) {
                if (s[i] == delim || s[i] == '"' || s[i] == '\n' || s[i] == '\r') { quote = 1; break; }
            }
            if (quote) {
                pc_buf_appendc(&b, '"');
                for (size_t i = 0; i < n; i++) {
                    if (s[i] == '"') pc_buf_appendc(&b, '"');
                    pc_buf_appendc(&b, s[i]);
                }
                pc_buf_appendc(&b, '"');
            } else {
                pc_buf_append(&b, s, n);
            }
        }
        pc_buf_appendc(&b, '\n');
    }
    size_t len = 0;
    char *res = pc_buf_take(&b, &len);
    if (!res) {
        res = (char *)malloc(1u);
        if (!res) return -1;
        res[0] = '\0';
        len = 0;
    }
    *out = res;
    if (out_len) *out_len = len;
    return 0;
}

int tp_write_table(const char *path, const Table *t, char fallback_delim,
                   char *err, size_t errcap)
{
    if (!path || !t) { tp_err(err, errcap, "no output path"); return -1; }
    char delim = tp_delim_for_path(path, fallback_delim);
    char *data = NULL;
    size_t len = 0;
    if (tp_serialize_dsv(t, delim, &data, &len) != 0) {
        tp_err(err, errcap, "out of memory serializing table");
        return -1;
    }
    int rc = pc_write_file_atomic(path, data, len, err, errcap);
    free(data);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Numeric parsing, sorting, filtering                                 */
/* ------------------------------------------------------------------ */

int tp_parse_number(const char *s, double *out)
{
    if (!s) return -1;
    while (isspace((unsigned char)*s)) s++;
    if (!*s) return -1;
    const char *p = s;
    int digits = 0;
    while (*p && !isspace((unsigned char)*p)) {
        unsigned char c = (unsigned char)*p;
        if (isdigit(c)) digits = 1;
        else if (c != '+' && c != '-' && c != '.' && c != 'e' && c != 'E') return -1;
        p++;
    }
    if (!digits) return -1;
    char *end = NULL;
    errno = 0;
    double v = strtod(s, &end);
    if (errno || end == s || end != p) return -1;
    while (isspace((unsigned char)*end)) end++;
    if (*end) return -1;
    if (!isfinite(v)) return -1;
    if (out) *out = v;
    return 0;
}

static int cell_is_blank(const char *s)
{
    if (!s) return 1;
    while (*s) {
        if (!isspace((unsigned char)*s)) return 0;
        s++;
    }
    return 1;
}

static const Table *g_sort_t;
static int g_sort_col;
static int g_sort_dir;

static int sort_row_cmp(int ra, int rb)
{
    const char *a = tp_cell(g_sort_t, ra, g_sort_col);
    const char *b = tp_cell(g_sort_t, rb, g_sort_col);
    int ba = cell_is_blank(a), bb = cell_is_blank(b);
    if (ba || bb) {
        if (ba && bb) return ra < rb ? -1 : (ra > rb ? 1 : 0);
        return ba ? 1 : -1; /* blanks last in both directions */
    }
    double na = 0, nb = 0;
    int cmp = 0;
    if (tp_parse_number(a, &na) == 0 && tp_parse_number(b, &nb) == 0) {
        if (na < nb) cmp = -1;
        else if (na > nb) cmp = 1;
    } else {
        const char *pa = a, *pb = b;
        while (*pa && *pb) {
            int ca = tolower((unsigned char)*pa), cb = tolower((unsigned char)*pb);
            if (ca != cb) { cmp = ca < cb ? -1 : 1; break; }
            pa++; pb++;
        }
        if (cmp == 0) {
            if (*pa) cmp = 1;
            else if (*pb) cmp = -1;
        }
    }
    if (cmp == 0) return ra < rb ? -1 : (ra > rb ? 1 : 0);
    if (g_sort_dir < 0) cmp = -cmp;
    return cmp;
}

static int sort_cmp_q(const void *pa, const void *pb)
{
    int ra = *(const int *)pa;
    int rb = *(const int *)pb;
    return sort_row_cmp(ra, rb);
}

int tp_sort_order(const Table *t, int *order, int norder, int col, int dir)
{
    if (!t || !order || norder <= 1 || col < 0 || col >= t->ncols) return 0;
    g_sort_t = t;
    g_sort_col = col;
    g_sort_dir = dir < 0 ? -1 : 1;
    qsort(order, (size_t)norder, sizeof(int), sort_cmp_q);
    return 0;
}

int tp_row_matches(const Table *t, int row, const char *query, int scope_col)
{
    if (!t || row < 0 || row >= t->nrows) return 0;
    if (!query || !query[0]) return 1;
    if (scope_col >= 0 && scope_col < t->ncols)
        return tp_ci_contains(tp_cell(t, row, scope_col), query);
    for (int c = 0; c < t->ncols; c++)
        if (tp_ci_contains(tp_cell(t, row, c), query)) return 1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Row/column transformations                                          */
/* ------------------------------------------------------------------ */

static uint64_t fnv_bytes(uint64_t h, const char *s)
{
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 1099511628211ULL;
    }
    return h;
}

static uint64_t row_key_hash(const Table *t, int row, int key_col)
{
    uint64_t h = 1469598103934665603ULL;
    if (key_col >= 0) return fnv_bytes(h, tp_cell(t, row, key_col));
    for (int c = 0; c < t->ncols; c++) {
        h = fnv_bytes(h, tp_cell(t, row, c));
        h ^= 0xFFu;
        h *= 1099511628211ULL;
    }
    return h;
}

static int row_key_equal(const Table *t, int ra, int rb, int key_col)
{
    if (key_col >= 0) return strcmp(tp_cell(t, ra, key_col), tp_cell(t, rb, key_col)) == 0;
    for (int c = 0; c < t->ncols; c++)
        if (strcmp(tp_cell(t, ra, c), tp_cell(t, rb, c)) != 0) return 0;
    return 1;
}

static int copy_row_to(Table *dst, const Table *src, int r, int skip_col, int only_col)
{
    int nc = only_col >= 0 ? 1 : (dst->ncols);
    char **row = (char **)calloc((size_t)(nc > 0 ? nc : 1), sizeof(char *));
    if (!row) return -1;
    if (only_col >= 0) {
        row[0] = tp_dup(tp_cell(src, r, only_col));
        if (!row[0]) { free(row); return -1; }
    } else {
        int at = 0;
        for (int c = 0; c < src->ncols; c++) {
            if (c == skip_col) continue;
            row[at] = tp_dup(tp_cell(src, r, c));
            if (!row[at]) {
                for (int k = 0; k < at; k++) free(row[k]);
                free(row);
                return -1;
            }
            at++;
        }
    }
    if (tp_append_owned_row(dst, row) != 0) {
        for (int c = 0; c < nc; c++) free(row[c]);
        free(row);
        return -1;
    }
    return 0;
}

int tp_unique_table(const Table *src, const int *order, int norder, int key_col,
                    Table *out, char *err, size_t errcap)
{
    if (!src || !out) return -1;
    tp_table_init(out);
    out->has_header = src->has_header;
    out->ncols = src->ncols;
    if (src->has_header && src->nrows > 0) {
        if (copy_row_to(out, src, 0, -1, -1) != 0) {
            tp_err(err, errcap, "out of memory"); tp_table_free(out); return -1;
        }
    }
    if (norder <= 0 || src->ncols == 0) return 0;
    size_t nb = 16;
    while (nb < (size_t)norder * 2u) nb *= 2u;
    int *buckets = (int *)malloc(sizeof(int) * nb);
    int *next = (int *)malloc(sizeof(int) * (size_t)src->nrows);
    if (!buckets || !next) {
        free(buckets); free(next);
        tp_err(err, errcap, "out of memory"); tp_table_free(out); return -1;
    }
    for (size_t i = 0; i < nb; i++) buckets[i] = -1;
    for (int r = 0; r < src->nrows; r++) next[r] = -1;
    for (int k = 0; k < norder; k++) {
        int r = order[k];
        if (r < 0 || r >= src->nrows) continue;
        uint64_t h = row_key_hash(src, r, key_col);
        size_t b = (size_t)(h & (nb - 1u));
        int dup = 0;
        for (int q = buckets[b]; q != -1; q = next[q]) {
            if (row_key_equal(src, q, r, key_col)) { dup = 1; break; }
        }
        if (dup) continue;
        next[r] = buckets[b];
        buckets[b] = r;
        if (copy_row_to(out, src, r, -1, -1) != 0) {
            free(buckets); free(next);
            tp_err(err, errcap, "out of memory"); tp_table_free(out); return -1;
        }
    }
    free(buckets);
    free(next);
    return 0;
}

int tp_reorder_table(const Table *src, const int *order, int norder, Table *out,
                     char *err, size_t errcap)
{
    if (!src || !out) return -1;
    tp_table_init(out);
    out->has_header = src->has_header;
    out->ncols = src->ncols;
    if (src->has_header && src->nrows > 0) {
        if (copy_row_to(out, src, 0, -1, -1) != 0) {
            tp_err(err, errcap, "out of memory"); tp_table_free(out); return -1;
        }
    }
    for (int k = 0; k < norder; k++) {
        int r = order ? order[k] : -1;
        if (r < 0 || r >= src->nrows) continue;
        if (copy_row_to(out, src, r, -1, -1) != 0) {
            tp_err(err, errcap, "out of memory"); tp_table_free(out); return -1;
        }
    }
    return 0;
}

int tp_keep_column(const Table *src, int col, Table *out, char *err, size_t errcap)
{
    if (!src || !out) return -1;
    tp_table_init(out);
    if (col < 0 || col >= src->ncols) { tp_err(err, errcap, "no column selected"); return -1; }
    out->has_header = src->has_header;
    out->ncols = 1;
    for (int r = 0; r < src->nrows; r++) {
        if (copy_row_to(out, src, r, -1, col) != 0) {
            tp_err(err, errcap, "out of memory"); tp_table_free(out); return -1;
        }
    }
    return 0;
}

int tp_delete_column(const Table *src, int col, Table *out, char *err, size_t errcap)
{
    if (!src || !out) return -1;
    tp_table_init(out);
    if (col < 0 || col >= src->ncols) { tp_err(err, errcap, "no column selected"); return -1; }
    if (src->ncols <= 1) { tp_err(err, errcap, "cannot delete the only column"); return -1; }
    out->has_header = src->has_header;
    out->ncols = src->ncols - 1;
    for (int r = 0; r < src->nrows; r++) {
        if (copy_row_to(out, src, r, col, -1) != 0) {
            tp_err(err, errcap, "out of memory"); tp_table_free(out); return -1;
        }
    }
    return 0;
}

static void make_unique_header(char **cells, int start_col, int ncols)
{
    for (int c = start_col; c < ncols; c++) {
        int dup = 1;
        int attempt = 1;
        while (dup && attempt < 100) {
            dup = 0;
            for (int j = 0; j < c; j++) {
                if (tp_ci_eq(cells[j], cells[c])) { dup = 1; break; }
            }
            if (!dup) break;
            attempt++;
            const char *base = cells[c];
            size_t bl = strlen(base);
            char *nn = (char *)malloc(bl + 16u);
            if (!nn) return;
            snprintf(nn, bl + 16u, "%s (%d)", base, attempt);
            free(cells[c]);
            cells[c] = nn;
        }
    }
}

int tp_join_tables(const Table *left, const Table *right, int left_key, int right_key,
                   Table *out, char *err, size_t errcap)
{
    if (!left || !right || !out) return -1;
    tp_table_init(out);
    if (left_key < 0 || left_key >= left->ncols) { tp_err(err, errcap, "select a key column in the left table"); return -1; }
    if (right_key < 0 || right_key >= right->ncols) { tp_err(err, errcap, "right table has no usable key column"); return -1; }
    if (right->ncols == 0) { tp_err(err, errcap, "right table has no columns"); return -1; }
    int rc_cols = right->ncols - 1;
    if (left->ncols + rc_cols > TP_MAX_COLS) {
        tp_err(err, errcap, "joined table would have too many columns (limit %d)", TP_MAX_COLS);
        return -1;
    }
    out->ncols = left->ncols + rc_cols;
    out->has_header = left->has_header;
    if (left->has_header && left->nrows > 0) {
        char **hdr = (char **)calloc((size_t)out->ncols, sizeof(char *));
        if (!hdr) { tp_err(err, errcap, "out of memory"); return -1; }
        int at = 0;
        for (int c = 0; c < left->ncols; c++) hdr[at++] = tp_dup(tp_cell(left, 0, c));
        for (int c = 0; c < right->ncols; c++) {
            if (c == right_key) continue;
            hdr[at++] = tp_dup(tp_cell(right, 0, c));
        }
        for (int c = 0; c < at; c++) {
            if (!hdr[c]) {
                for (int k = 0; k < c; k++) free(hdr[k]);
                free(hdr);
                tp_err(err, errcap, "out of memory"); return -1;
            }
        }
        make_unique_header(hdr, left->ncols, out->ncols);
        if (tp_append_owned_row(out, hdr) != 0) {
            for (int c = 0; c < out->ncols; c++) free(hdr[c]);
            free(hdr);
            tp_err(err, errcap, "out of memory"); return -1;
        }
    }
    int lstart = tp_data_start(left);
    int rstart = tp_data_start(right);
    int nr = right->nrows - rstart;
    if (nr <= 0) return 0;
    size_t nb = 16;
    while (nb < (size_t)nr * 2u) nb *= 2u;
    int *buckets = (int *)malloc(sizeof(int) * nb);
    int *next = (int *)malloc(sizeof(int) * (size_t)right->nrows);
    if (!buckets || !next) {
        free(buckets); free(next);
        tp_err(err, errcap, "out of memory"); tp_table_free(out); return -1;
    }
    for (size_t i = 0; i < nb; i++) buckets[i] = -1;
    for (int r = 0; r < right->nrows; r++) next[r] = -1;
    for (int r = rstart; r < right->nrows; r++) {
        uint64_t h = fnv_bytes(1469598103934665603ULL, tp_cell(right, r, right_key));
        size_t b = (size_t)(h & (nb - 1u));
        next[r] = buckets[b];
        buckets[b] = r;
    }
    for (int lr = lstart; lr < left->nrows; lr++) {
        const char *key = tp_cell(left, lr, left_key);
        uint64_t h = fnv_bytes(1469598103934665603ULL, key);
        size_t b = (size_t)(h & (nb - 1u));
        for (int rr = buckets[b]; rr != -1; rr = next[rr]) {
            if (strcmp(tp_cell(right, rr, right_key), key) != 0) continue;
            if (out->nrows >= TP_MAX_ROWS) {
                free(buckets); free(next);
                tp_err(err, errcap, "joined table has too many rows (limit %d)", TP_MAX_ROWS);
                tp_table_free(out); return -1;
            }
            char **row = (char **)calloc((size_t)out->ncols, sizeof(char *));
            if (!row) {
                free(buckets); free(next);
                tp_err(err, errcap, "out of memory"); tp_table_free(out); return -1;
            }
            int at = 0, ok = 1;
            for (int c = 0; c < left->ncols && ok; c++) {
                row[at] = tp_dup(tp_cell(left, lr, c));
                if (!row[at]) ok = 0; else at++;
            }
            for (int c = 0; c < right->ncols && ok; c++) {
                if (c == right_key) continue;
                row[at] = tp_dup(tp_cell(right, rr, c));
                if (!row[at]) ok = 0; else at++;
            }
            if (!ok || tp_append_owned_row(out, row) != 0) {
                for (int c = 0; c < out->ncols; c++) free(row[c]);
                free(row);
                free(buckets); free(next);
                tp_err(err, errcap, "out of memory"); tp_table_free(out); return -1;
            }
        }
    }
    free(buckets);
    free(next);
    return 0;
}

int tp_paste_column(Table *t, int col, int start_row_abs, const char *clipboard,
                    char *err, size_t errcap)
{
    if (!t || col < 0 || col >= t->ncols) { tp_err(err, errcap, "no column selected"); return -1; }
    if (!clipboard || !clipboard[0]) { tp_err(err, errcap, "clipboard is empty"); return -1; }
    /* Split clipboard into lines; take the first tab-separated field of each. */
    int cap = 32, n = 0;
    char **vals = (char **)malloc(sizeof(char *) * (size_t)cap);
    if (!vals) { tp_err(err, errcap, "out of memory"); return -1; }
    const char *p = clipboard;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t ll = eol ? (size_t)(eol - p) : strlen(p);
        size_t vl = 0;
        while (vl < ll && p[vl] != '\t') vl++;
        while (vl > 0 && p[vl - 1] == '\r') vl--;
        if (n == cap) {
            cap *= 2;
            char **nv = (char **)realloc(vals, sizeof(char *) * (size_t)cap);
            if (!nv) { for (int i = 0; i < n; i++) free(vals[i]); free(vals); tp_err(err, errcap, "out of memory"); return -1; }
            vals = nv;
        }
        char *v = (char *)malloc(vl + 1u);
        if (!v) {
            for (int i = 0; i < n; i++) free(vals[i]);
            free(vals);
            tp_err(err, errcap, "out of memory");
            return -1;
        }
        if (vl) memcpy(v, p, vl);
        v[vl] = '\0';
        vals[n++] = v;
        if (!eol) break;
        p = eol + 1;
    }
    if (n == 0) {
        free(vals);
        tp_err(err, errcap, "clipboard is empty");
        return -1;
    }
    int ds = tp_data_start(t);
    if (start_row_abs < ds) start_row_abs = ds;
    if (start_row_abs > t->nrows) start_row_abs = t->nrows;
    if (start_row_abs + n > TP_MAX_ROWS) {
        for (int i = 0; i < n; i++) free(vals[i]);
        free(vals);
        tp_err(err, errcap, "pasting would exceed the row limit (%d)", TP_MAX_ROWS);
        return -1;
    }
    for (int k = 0; k < n; k++) {
        int target = start_row_abs + k;
        while (target >= t->nrows) {
            if (tp_add_empty_row(t) != 0) {
                for (int i = k; i < n; i++) free(vals[i]);
                free(vals);
                tp_err(err, errcap, "out of memory");
                return -1;
            }
        }
        char *old = t->rows[target][col];
        t->rows[target][col] = vals[k];
        vals[k] = NULL;
        free(old);
    }
    free(vals);
    return 0;
}
