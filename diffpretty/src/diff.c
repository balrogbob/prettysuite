/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* diff.c - from-scratch line/word diff engine and line-based merge for diffpretty. */
#define _GNU_SOURCE
#include "diff.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DIFF_MAX_LINES 60000
#define DIFF_LINE_MAX_D 2048
#define TOKEN_MAX 4096
#define TOKEN_MAX_D 512

static void seterr(char *err, size_t errcap, const char *fmt, ...)
{
    if (!err || errcap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errcap, fmt, ap);
    va_end(ap);
}

void dfile_init(DFile *f)
{
    if (f) memset(f, 0, sizeof(*f));
}

void dfile_free(DFile *f)
{
    if (!f) return;
    free(f->data);
    free(f->lines);
    memset(f, 0, sizeof(*f));
}

void dfile_set_empty(DFile *f)
{
    if (!f) return;
    dfile_free(f);
    f->data = (char *)calloc(1, 1);
    f->len = 0;
    f->binary = 0;
    f->nlines = 0;
    f->ends_nl = 0;
}

static int looks_binary(const unsigned char *d, size_t n)
{
    size_t scan = n < 4096u ? n : 4096u;
    size_t bad = 0;
    for (size_t i = 0; i < scan; i++) {
        unsigned char c = d[i];
        if (c == 0) return 1;
        if (c == 0x7F) { bad++; continue; }
        if (c < 0x20 && c != '\t' && c != '\n' && c != '\r' && c != '\f' && c != '\b') bad++;
    }
    return scan > 0 && bad * 10u > scan * 3u;
}

static int split_lines(DFile *f)
{
    f->lines = NULL;
    f->nlines = 0;
    if (f->len == 0) return 0;
    int maxl = 1;
    for (size_t i = 0; i < f->len; i++) if (f->data[i] == '\n') maxl++;
    DLine *lines = (DLine *)malloc((size_t)maxl * sizeof(DLine));
    if (!lines) return -1;
    int n = 0;
    size_t start = 0;
    for (size_t i = 0; i < f->len; i++) {
        if (f->data[i] != '\n') continue;
        lines[n].ptr = f->data + start;
        lines[n].len = (int)(i - start);
        n++;
        start = i + 1;
    }
    if (start < f->len) {
        lines[n].ptr = f->data + start;
        lines[n].len = (int)(f->len - start);
        n++;
    }
    f->lines = lines;
    f->nlines = n;
    return 0;
}

int dfile_load(const char *path, DFile *out, char *err, size_t errcap)
{
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(path, "rb");
    if (!f) { seterr(err, errcap, "Cannot open %s: %s", path, strerror(errno)); return -1; }
    size_t cap = 65536, len = 0;
    char *data = (char *)malloc(cap);
    if (!data) { fclose(f); seterr(err, errcap, "Out of memory reading %s", path); return -1; }
    unsigned char chunk[65536];
    for (;;) {
        size_t n = fread(chunk, 1, sizeof(chunk), f);
        if (n > 0) {
            if (len + n > DIFF_MAX_FILE) {
                free(data); fclose(f);
                seterr(err, errcap, "%s is too large (limit %u MB)", path,
                       (unsigned)(DIFF_MAX_FILE / (1024u * 1024u)));
                return -1;
            }
            if (len + n + 1u > cap) {
                size_t nc = cap;
                while (nc < len + n + 1u) nc *= 2u;
                char *nd = (char *)realloc(data, nc);
                if (!nd) { free(data); fclose(f); seterr(err, errcap, "Out of memory reading %s", path); return -1; }
                data = nd; cap = nc;
            }
            memcpy(data + len, chunk, n);
            len += n;
        }
        if (n < sizeof(chunk)) {
            if (ferror(f)) {
                free(data); fclose(f);
                seterr(err, errcap, "Cannot read %s: %s", path, strerror(errno));
                return -1;
            }
            break;
        }
    }
    fclose(f);
    data[len] = '\0';
    out->data = data;
    out->len = len;
    if (looks_binary((const unsigned char *)data, len)) {
        out->binary = 1;
        out->lines = NULL;
        out->nlines = 0;
        return 0;
    }
    /* Normalise CRLF and lone CR to LF, in place. */
    size_t j = 0;
    for (size_t i = 0; i < len; i++) {
        if (data[i] == '\r') {
            if (i + 1u < len && data[i + 1u] == '\n') continue;
            data[j++] = '\n';
        } else {
            data[j++] = data[i];
        }
    }
    data[j] = '\0';
    out->len = j;
    out->ends_nl = (j > 0 && data[j - 1u] == '\n');
    if (split_lines(out) != 0) {
        free(data);
        memset(out, 0, sizeof(*out));
        seterr(err, errcap, "Out of memory splitting %s", path);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Myers shortest edit script over hash sequences                     */
/* ------------------------------------------------------------------ */

enum { STEP_EQUAL = 0, STEP_DELETE = 1, STEP_INSERT = 2 };

typedef struct {
    int kind;
    int a; /* left index for equal/delete, else -1 */
    int b; /* right index for equal/insert, else -1 */
} DStep;

typedef struct {
    DStep *v;
    int n, cap;
} StepBuf;

static int step_push(StepBuf *sb, int kind, int a, int b)
{
    if (sb->n >= sb->cap) {
        int nc = sb->cap ? sb->cap * 2 : 64;
        DStep *nv = (DStep *)realloc(sb->v, (size_t)nc * sizeof(DStep));
        if (!nv) return -1;
        sb->v = nv; sb->cap = nc;
    }
    sb->v[sb->n].kind = kind;
    sb->v[sb->n].a = a;
    sb->v[sb->n].b = b;
    sb->n++;
    return 0;
}

static int myers_steps(const uint64_t *a, int n, const uint64_t *b, int m,
                       int max_d, DStep **out, int *out_n)
{
    *out = NULL;
    *out_n = 0;
    StepBuf sb = { 0, 0, 0 };
    int p = 0;
    while (p < n && p < m && a[p] == b[p]) p++;
    int s = 0;
    while (s < n - p && s < m - p && a[n - 1 - s] == b[m - 1 - s]) s++;
    int n2 = n - p - s, m2 = m - p - s;

    for (int i = 0; i < p; i++)
        if (step_push(&sb, STEP_EQUAL, i, i) != 0) goto oom;

    if (n2 > 0 || m2 > 0) {
        if (n2 == 0) {
            for (int j = 0; j < m2; j++)
                if (step_push(&sb, STEP_INSERT, -1, p + j) != 0) goto oom;
        } else if (m2 == 0) {
            for (int i = 0; i < n2; i++)
                if (step_push(&sb, STEP_DELETE, p + i, -1) != 0) goto oom;
        } else {
            int cap_d = max_d > 0 ? max_d : 0;
            int **trace = (int **)calloc((size_t)cap_d + 1u, sizeof(int *));
            if (!trace) goto oom;
            int D = -1;
            int x = 0, y = 0;
            while (x < n2 && y < m2 && a[p + x] == b[p + y]) { x++; y++; }
            trace[0] = (int *)malloc(sizeof(int));
            if (!trace[0]) { free(trace); goto oom; }
            trace[0][0] = x;
            if (x >= n2 && y >= m2) D = 0;
            for (int d = 1; D < 0 && d <= cap_d; d++) {
                int len = 2 * d + 1;
                int *vd = (int *)malloc((size_t)len * sizeof(int));
                if (!vd) {
                    for (int k = 0; k <= d - 1; k++) free(trace[k]);
                    free(trace);
                    goto oom;
                }
                trace[d] = vd;
                int *prev = trace[d - 1];
                int found = 0;
                for (int k = -d; k <= d; k += 2) {
                    int xv;
                    if (k == -d || (k != d && prev[k - 1 + (d - 1)] < prev[k + 1 + (d - 1)]))
                        xv = prev[k + 1 + (d - 1)];
                    else
                        xv = prev[k - 1 + (d - 1)] + 1;
                    int yv = xv - k;
                    while (xv < n2 && yv < m2 && a[p + xv] == b[p + yv]) { xv++; yv++; }
                    vd[k + d] = xv;
                    if (xv >= n2 && yv >= m2) found = 1;
                }
                if (found) D = d;
            }
            if (D < 0) {
                /* The edit distance exceeds the cap: replace the middle block. */
                for (int i = 0; i < n2; i++)
                    if (step_push(&sb, STEP_DELETE, p + i, -1) != 0) {
                        for (int k = 0; k <= cap_d; k++) free(trace[k]);
                        free(trace);
                        goto oom;
                    }
                for (int j = 0; j < m2; j++)
                    if (step_push(&sb, STEP_INSERT, -1, p + j) != 0) {
                        for (int k = 0; k <= cap_d; k++) free(trace[k]);
                        free(trace);
                        goto oom;
                    }
                for (int k = 0; k <= cap_d; k++) free(trace[k]);
                free(trace);
            } else {
                StepBuf rev = { 0, 0, 0 };
                int cx = n2, cy = m2;
                for (int d = D; d >= 1; d--) {
                    int k = cx - cy;
                    int *prev = trace[d - 1];
                    int pk;
                    if (k == -d || (k != d && prev[k - 1 + (d - 1)] < prev[k + 1 + (d - 1)]))
                        pk = k + 1;
                    else
                        pk = k - 1;
                    int px = prev[pk + (d - 1)];
                    int py = px - pk;
                    while (cx > px && cy > py) {
                        if (step_push(&rev, STEP_EQUAL, p + cx - 1, p + cy - 1) != 0) {
                            free(rev.v);
                            for (int q = 0; q <= D; q++) free(trace[q]);
                            free(trace);
                            goto oom;
                        }
                        cx--; cy--;
                    }
                    if (cx == px) {
                        if (step_push(&rev, STEP_INSERT, -1, p + cy - 1) != 0) {
                            free(rev.v);
                            for (int q = 0; q <= D; q++) free(trace[q]);
                            free(trace);
                            goto oom;
                        }
                        cy--;
                    } else {
                        if (step_push(&rev, STEP_DELETE, p + cx - 1, -1) != 0) {
                            free(rev.v);
                            for (int q = 0; q <= D; q++) free(trace[q]);
                            free(trace);
                            goto oom;
                        }
                        cx--;
                    }
                }
                while (cx > 0 && cy > 0) {
                    if (step_push(&rev, STEP_EQUAL, p + cx - 1, p + cy - 1) != 0) {
                        free(rev.v);
                        for (int q = 0; q <= D; q++) free(trace[q]);
                        free(trace);
                        goto oom;
                    }
                    cx--; cy--;
                }
                while (cx > 0) {
                    if (step_push(&rev, STEP_DELETE, p + cx - 1, -1) != 0) {
                        free(rev.v);
                        for (int q = 0; q <= D; q++) free(trace[q]);
                        free(trace);
                        goto oom;
                    }
                    cx--;
                }
                while (cy > 0) {
                    if (step_push(&rev, STEP_INSERT, -1, p + cy - 1) != 0) {
                        free(rev.v);
                        for (int q = 0; q <= D; q++) free(trace[q]);
                        free(trace);
                        goto oom;
                    }
                    cy--;
                }
                for (int i = rev.n - 1; i >= 0; i--)
                    if (step_push(&sb, rev.v[i].kind, rev.v[i].a, rev.v[i].b) != 0) {
                        free(rev.v);
                        for (int q = 0; q <= D; q++) free(trace[q]);
                        free(trace);
                        goto oom;
                    }
                free(rev.v);
                for (int q = 0; q <= D; q++) free(trace[q]);
                free(trace);
            }
        }
    }
    for (int t = 0; t < s; t++)
        if (step_push(&sb, STEP_EQUAL, n - s + t, m - s + t) != 0) goto oom;

    *out = sb.v;
    *out_n = sb.n;
    return 0;
oom:
    free(sb.v);
    return -1;
}

/* ------------------------------------------------------------------ */
/* Line hashing and word-level spans                                  */
/* ------------------------------------------------------------------ */

static uint64_t fnv_bytes(const char *p, size_t n, uint64_t h)
{
    for (size_t i = 0; i < n; i++) {
        h ^= (unsigned char)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static uint64_t hash_line(const DLine *ln, int ignore_ws)
{
    uint64_t h = 1469598103934665603ULL;
    if (!ignore_ws) {
        h = fnv_bytes(ln->ptr, (size_t)ln->len, h);
        h ^= (uint64_t)(unsigned)ln->len + 0x9E3779B97F4A7C15ULL;
        h *= 1099511628211ULL;
        return h;
    }
    int i = 0;
    while (i < ln->len && isspace((unsigned char)ln->ptr[i])) i++;
    int end = ln->len;
    while (end > i && isspace((unsigned char)ln->ptr[end - 1])) end--;
    int in_ws = 0;
    for (; i < end; i++) {
        unsigned char c = (unsigned char)ln->ptr[i];
        if (isspace(c)) {
            if (!in_ws) { h = fnv_bytes(" ", 1, h); in_ws = 1; }
        } else {
            in_ws = 0;
            h = fnv_bytes((const char *)&ln->ptr[i], 1, h);
        }
    }
    h ^= 0xA24BAED4963EE407ULL;
    return h;
}

typedef struct {
    int start, len;
    uint64_t hash;
} DTok;

static int tokenize_line(const DLine *ln, DTok **out, int *out_n)
{
    *out = NULL;
    *out_n = 0;
    int cap = 64, n = 0;
    DTok *toks = (DTok *)malloc((size_t)cap * sizeof(DTok));
    if (!toks) return -1;
    int i = 0;
    while (i < ln->len) {
        int start = i;
        unsigned char c = (unsigned char)ln->ptr[i];
        if (isspace(c)) {
            while (i < ln->len && isspace((unsigned char)ln->ptr[i])) i++;
        } else if (isalnum(c) || c == '_' || c >= 0x80) {
            while (i < ln->len) {
                unsigned char d = (unsigned char)ln->ptr[i];
                if (!(isalnum(d) || d == '_' || d >= 0x80)) break;
                i++;
            }
        } else {
            i++;
        }
        if (n >= TOKEN_MAX) { free(toks); return -1; }
        if (n >= cap) {
            int nc = cap * 2;
            DTok *nt = (DTok *)realloc(toks, (size_t)nc * sizeof(DTok));
            if (!nt) { free(toks); return -1; }
            toks = nt; cap = nc;
        }
        toks[n].start = start;
        toks[n].len = i - start;
        uint64_t h = 1469598103934665603ULL;
        h = fnv_bytes(ln->ptr + start, (size_t)(i - start), h);
        h ^= (uint64_t)(unsigned)(i - start) * 0x9E3779B97F4A7C15ULL;
        toks[n].hash = h;
        n++;
    }
    *out = toks;
    *out_n = n;
    return 0;
}

static void set_whole_spans(DRow *row, const DLine *a, const DLine *b)
{
    if (a && a->len > 0) {
        row->lspans = (DSpan *)malloc(sizeof(DSpan));
        if (row->lspans) { row->lspans[0].start = 0; row->lspans[0].len = a->len; row->nlspans = 1; }
    }
    if (b && b->len > 0) {
        row->rspans = (DSpan *)malloc(sizeof(DSpan));
        if (row->rspans) { row->rspans[0].start = 0; row->rspans[0].len = b->len; row->nrspans = 1; }
    }
}

static void compute_word_spans(const DLine *a, const DLine *b, DRow *row)
{
    DTok *ta = NULL, *tb = NULL;
    int na = 0, nb = 0;
    if (tokenize_line(a, &ta, &na) != 0 || tokenize_line(b, &tb, &nb) != 0) {
        free(ta); free(tb);
        set_whole_spans(row, a, b);
        return;
    }
    if (na == 0 && nb == 0) { free(ta); free(tb); return; }
    uint64_t *ha = (uint64_t *)malloc((size_t)(na > 0 ? na : 1) * sizeof(uint64_t));
    uint64_t *hb = (uint64_t *)malloc((size_t)(nb > 0 ? nb : 1) * sizeof(uint64_t));
    unsigned char *ca = (unsigned char *)calloc((size_t)(na > 0 ? na : 1), 1u);
    unsigned char *cb = (unsigned char *)calloc((size_t)(nb > 0 ? nb : 1), 1u);
    if (!ha || !hb || !ca || !cb) goto done;
    for (int i = 0; i < na; i++) ha[i] = ta[i].hash;
    for (int i = 0; i < nb; i++) hb[i] = tb[i].hash;
    DStep *steps = NULL;
    int nsteps = 0;
    if (myers_steps(ha, na, hb, nb, TOKEN_MAX_D, &steps, &nsteps) != 0) goto done;
    for (int i = 0; i < nsteps; i++) {
        if (steps[i].kind == STEP_DELETE && steps[i].a >= 0) ca[steps[i].a] = 1;
        else if (steps[i].kind == STEP_INSERT && steps[i].b >= 0) cb[steps[i].b] = 1;
    }
    free(steps);
    /* Build merged spans for changed token runs. */
    if (na > 0) {
        row->lspans = (DSpan *)malloc((size_t)na * sizeof(DSpan));
        if (row->lspans) {
            int i = 0;
            while (i < na) {
                if (!ca[i]) { i++; continue; }
                int st = i;
                while (i < na && ca[i]) i++;
                row->lspans[row->nlspans].start = ta[st].start;
                row->lspans[row->nlspans].len = ta[i - 1].start + ta[i - 1].len - ta[st].start;
                row->nlspans++;
            }
        }
    }
    if (nb > 0) {
        row->rspans = (DSpan *)malloc((size_t)nb * sizeof(DSpan));
        if (row->rspans) {
            int i = 0;
            while (i < nb) {
                if (!cb[i]) { i++; continue; }
                int st = i;
                while (i < nb && cb[i]) i++;
                row->rspans[row->nrspans].start = tb[st].start;
                row->rspans[row->nrspans].len = tb[i - 1].start + tb[i - 1].len - tb[st].start;
                row->nrspans++;
            }
        }
    }
done:
    free(ta); free(tb); free(ha); free(hb); free(ca); free(cb);
}

/* ------------------------------------------------------------------ */
/* Row / chunk construction                                           */
/* ------------------------------------------------------------------ */

typedef struct {
    DRow *v;
    int n, cap;
} RowBuf;

typedef struct {
    DChunk *v;
    int n, cap;
} ChunkBuf;

static DRow *row_add(RowBuf *rb)
{
    if (rb->n >= rb->cap) {
        int nc = rb->cap ? rb->cap * 2 : 64;
        DRow *nv = (DRow *)realloc(rb->v, (size_t)nc * sizeof(DRow));
        if (!nv) return NULL;
        rb->v = nv; rb->cap = nc;
    }
    DRow *r = &rb->v[rb->n++];
    memset(r, 0, sizeof(*r));
    r->left_line = -1;
    r->right_line = -1;
    return r;
}

static int chunk_add(ChunkBuf *cb, DChunk c)
{
    if (cb->n >= cb->cap) {
        int nc = cb->cap ? cb->cap * 2 : 16;
        DChunk *nv = (DChunk *)realloc(cb->v, (size_t)nc * sizeof(DChunk));
        if (!nv) return -1;
        cb->v = nv; cb->cap = nc;
    }
    cb->v[cb->n++] = c;
    return 0;
}

void diff_result_clear(DResult *res)
{
    if (!res) return;
    for (int i = 0; i < res->nrows; i++) {
        free(res->rows[i].lspans);
        free(res->rows[i].rspans);
    }
    free(res->rows);
    free(res->chunks);
    res->rows = NULL;
    res->nrows = 0;
    res->chunks = NULL;
    res->nchunks = 0;
    res->binary = 0;
    res->identical = 0;
    res->first_diff = 0;
    res->added = res->removed = 0;
}

void diff_result_free(DResult *res)
{
    if (!res) return;
    diff_result_clear(res);
    dfile_free(&res->left);
    dfile_free(&res->right);
}

int diff_compute(DResult *res, int ignore_ws, char *err, size_t errcap)
{
    if (!res) return -1;
    diff_result_clear(res);
    res->ignore_ws = ignore_ws ? 1 : 0;
    if (res->left.binary || res->right.binary) {
        res->binary = 1;
        res->identical = (res->left.len == res->right.len &&
                          (res->left.len == 0 || memcmp(res->left.data, res->right.data, res->left.len) == 0));
        size_t n = res->left.len < res->right.len ? res->left.len : res->right.len;
        size_t fd = n;
        for (size_t i = 0; i < n; i++) {
            if (res->left.data[i] != res->right.data[i]) { fd = i; break; }
        }
        res->first_diff = res->identical ? 0 : fd;
        return 0;
    }
    int n = res->left.nlines, m = res->right.nlines;
    if (n > DIFF_MAX_LINES || m > DIFF_MAX_LINES) {
        seterr(err, errcap, "Too many lines to diff (limit %d per file)", DIFF_MAX_LINES);
        return -1;
    }
    uint64_t *ha = (uint64_t *)malloc((size_t)(n > 0 ? n : 1) * sizeof(uint64_t));
    uint64_t *hb = (uint64_t *)malloc((size_t)(m > 0 ? m : 1) * sizeof(uint64_t));
    if (!ha || !hb) { free(ha); free(hb); seterr(err, errcap, "Out of memory"); return -1; }
    for (int i = 0; i < n; i++) ha[i] = hash_line(&res->left.lines[i], res->ignore_ws);
    for (int i = 0; i < m; i++) hb[i] = hash_line(&res->right.lines[i], res->ignore_ws);
    DStep *steps = NULL;
    int nsteps = 0;
    if (myers_steps(ha, n, hb, m, DIFF_LINE_MAX_D, &steps, &nsteps) != 0) {
        free(ha); free(hb);
        seterr(err, errcap, "Out of memory");
        return -1;
    }
    free(ha); free(hb);

    RowBuf rb = { 0, 0, 0 };
    ChunkBuf cb = { 0, 0, 0 };
    int left_seen = 0, right_seen = 0;
    int rc = -1;
    int i = 0;
    while (i < nsteps) {
        if (steps[i].kind == STEP_EQUAL) {
            DRow *r = row_add(&rb);
            if (!r) goto fail;
            r->kind = DROW_EQUAL;
            r->left_line = steps[i].a;
            r->right_line = steps[i].b;
            left_seen++;
            right_seen++;
            i++;
            continue;
        }
        int block_start = i;
        while (i < nsteps && steps[i].kind != STEP_EQUAL) i++;
        int ndel = 0, nins = 0;
        for (int k = block_start; k < i; k++) {
            if (steps[k].kind == STEP_DELETE) ndel++;
            else if (steps[k].kind == STEP_INSERT) nins++;
        }
        int *ldel = (int *)malloc((size_t)(ndel > 0 ? ndel : 1) * sizeof(int));
        int *rins = (int *)malloc((size_t)(nins > 0 ? nins : 1) * sizeof(int));
        if (!ldel || !rins) { free(ldel); free(rins); goto fail; }
        int di = 0, ii = 0;
        for (int k = block_start; k < i; k++) {
            if (steps[k].kind == STEP_DELETE) ldel[di++] = steps[k].a;
            else if (steps[k].kind == STEP_INSERT) rins[ii++] = steps[k].b;
        }
        int l_start = left_seen, r_start = right_seen;
        int row_start = rb.n;
        int pairs = ndel < nins ? ndel : nins;
        for (int p = 0; p < pairs; p++) {
            DRow *r = row_add(&rb);
            if (!r) { free(ldel); free(rins); goto fail; }
            r->kind = DROW_CHANGE;
            r->left_line = ldel[p];
            r->right_line = rins[p];
            compute_word_spans(&res->left.lines[ldel[p]], &res->right.lines[rins[p]], r);
        }
        for (int p = pairs; p < ndel; p++) {
            DRow *r = row_add(&rb);
            if (!r) { free(ldel); free(rins); goto fail; }
            r->kind = DROW_DELETE;
            r->left_line = ldel[p];
        }
        for (int p = pairs; p < nins; p++) {
            DRow *r = row_add(&rb);
            if (!r) { free(ldel); free(rins); goto fail; }
            r->kind = DROW_INSERT;
            r->right_line = rins[p];
        }
        DChunk c;
        c.row_start = row_start;
        c.row_count = rb.n - row_start;
        c.l_start = l_start;
        c.l_count = ndel;
        c.r_start = r_start;
        c.r_count = nins;
        left_seen += ndel;
        right_seen += nins;
        free(ldel);
        free(rins);
        if (chunk_add(&cb, c) != 0) goto fail;
    }
    rc = 0;
fail:
    free(steps);
    if (rc != 0) {
        for (int k = 0; k < rb.n; k++) {
            free(rb.v[k].lspans);
            free(rb.v[k].rspans);
        }
        free(rb.v);
        free(cb.v);
        seterr(err, errcap, "Out of memory");
        return -1;
    }
    res->rows = rb.v;
    res->nrows = rb.n;
    res->chunks = cb.v;
    res->nchunks = cb.n;
    res->identical = (cb.n == 0);
    res->added = 0;
    res->removed = 0;
    for (int c = 0; c < cb.n; c++) {
        res->added += cb.v[c].r_count;
        res->removed += cb.v[c].l_count;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Merge                                                              */
/* ------------------------------------------------------------------ */

int diff_apply_chunk(DResult *res, int chunk_index, int right_to_left,
                     char *err, size_t errcap)
{
    if (!res) return -1;
    if (res->binary) { seterr(err, errcap, "Binary files cannot be merged as text"); return -1; }
    if (chunk_index < 0 || chunk_index >= res->nchunks) return 0;
    const DChunk *c = &res->chunks[chunk_index];
    DFile *target = right_to_left ? &res->left : &res->right;
    DFile *source = right_to_left ? &res->right : &res->left;
    int t_start = right_to_left ? c->l_start : c->r_start;
    int t_count = right_to_left ? c->l_count : c->r_count;
    int s_start = right_to_left ? c->r_start : c->l_start;
    int s_count = right_to_left ? c->r_count : c->l_count;
    if (t_start < 0 || t_count < 0 || t_start + t_count > target->nlines ||
        s_start < 0 || s_count < 0 || s_start + s_count > source->nlines) {
        seterr(err, errcap, "Internal diff range error");
        return -1;
    }
    int out_n = target->nlines - t_count + s_count;
    DLine *nl = (DLine *)malloc((size_t)(out_n > 0 ? out_n : 1) * sizeof(DLine));
    if (!nl) { seterr(err, errcap, "Out of memory"); return -1; }
    int at = 0;
    for (int i = 0; i < t_start; i++) nl[at++] = target->lines[i];
    for (int j = 0; j < s_count; j++) nl[at++] = source->lines[s_start + j];
    for (int i = t_start + t_count; i < target->nlines; i++) nl[at++] = target->lines[i];

    size_t total = 0;
    for (int i = 0; i < out_n; i++) total += (size_t)nl[i].len;
    int want_nl = out_n > 0 && (target->nlines == 0 ? source->ends_nl : target->ends_nl);
    if (out_n > 1) total += (size_t)(out_n - 1);
    if (want_nl) total += 1u;
    char *data = (char *)malloc(total + 1u);
    if (!data) { free(nl); seterr(err, errcap, "Out of memory"); return -1; }
    size_t pos = 0;
    for (int i = 0; i < out_n; i++) {
        int ln = nl[i].len;
        const char *srcp = nl[i].ptr;
        if (ln > 0) memcpy(data + pos, srcp, (size_t)ln);
        nl[i].ptr = data + pos;
        pos += (size_t)ln;
        if (i + 1 < out_n || want_nl) data[pos++] = '\n';
    }
    data[pos] = '\0';
    free(target->data);
    free(target->lines);
    target->data = data;
    target->len = pos;
    target->lines = nl;
    target->nlines = out_n;
    target->ends_nl = want_nl;
    target->binary = 0;
    if (diff_compute(res, res->ignore_ws, err, errcap) != 0) return -1;
    return 1;
}
