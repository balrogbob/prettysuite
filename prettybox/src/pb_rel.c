/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_rel.c - comm and join. */
#define _GNU_SOURCE
#include "pb.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* comm                                                                */
/* ------------------------------------------------------------------ */

typedef struct {
    char **v;
    int n, cap;
} LineVec;

static int lv_read(FILE *fp, LineVec *lv)
{
    char *buf = NULL;
    size_t cap = 0;
    ssize_t n;
    while ((n = getline(&buf, &cap, fp)) >= 0) {
        size_t len = (size_t)n;
        if (len > 0 && buf[len - 1] == '\n') len--;
        if (lv->n == lv->cap) {
            lv->cap = lv->cap ? lv->cap * 2 : 64;
            lv->v = (char **)pb_xrealloc(lv->v, sizeof(char *) * (size_t)lv->cap);
        }
        lv->v[lv->n] = pb_xstrndup(buf, len);
        lv->n++;
    }
    int err = ferror(fp);
    free(buf);
    return err ? -1 : 0;
}

static void lv_free(LineVec *lv)
{
    for (int i = 0; i < lv->n; i++) free(lv->v[i]);
    free(lv->v);
}

int pb_comm(int argc, char **argv, const char *name)
{
    (void)name;
    int suppress[3] = { 0, 0, 0 };
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--check-order") || !strcmp(a, "--nocheck-order")) continue;
        if (!strcmp(a, "--total")) { pb_err("--total is not implemented"); return 1; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            if (*p >= '1' && *p <= '3') suppress[*p - '1'] = 1;
            else { pb_err("invalid option -- '%c'", *p); return 1; }
        }
    }
    if (argc - i != 2) { pb_err("missing operand"); return 1; }
    const char *p1 = argv[i], *p2 = argv[i + 1];
    if (!strcmp(p1, "-") && !strcmp(p2, "-")) { pb_err("both files cannot be standard input"); return 1; }
    int is_stdin = 0, status = 0;
    FILE *f1 = NULL, *f2 = NULL;
    if (pb_open_input(p1, &f1, &is_stdin) != 0) { pb_err("%s: %s", p1, strerror(errno)); return 1; }
    int is_stdin1 = is_stdin;
    if (pb_open_input(p2, &f2, &is_stdin) != 0) {
        pb_err("%s: %s", p2, strerror(errno));
        pb_close_input(f1, is_stdin1);
        return 1;
    }
    int is_stdin2 = is_stdin;
    LineVec a = { NULL, 0, 0 }, b = { NULL, 0, 0 };
    if (lv_read(f1, &a) != 0) { pb_err("%s: %s", p1, strerror(errno)); status = 1; }
    if (lv_read(f2, &b) != 0) { pb_err("%s: %s", p2, strerror(errno)); status = 1; }
    pb_close_input(f1, is_stdin1);
    pb_close_input(f2, is_stdin2);
    int ia = 0, ib = 0;
    while (ia < a.n || ib < b.n) {
        int col;
        const char *line = NULL;
        if (ia >= a.n) { col = 1; line = b.v[ib++]; }
        else if (ib >= b.n) { col = 0; line = a.v[ia++]; }
        else {
            int c = strcmp(a.v[ia], b.v[ib]);
            if (c < 0) { col = 0; line = a.v[ia++]; }
            else if (c > 0) { col = 1; line = b.v[ib++]; }
            else { col = 2; line = a.v[ia]; ia++; ib++; }
        }
        if (suppress[col]) continue;
        int tabs = 0;
        for (int k = 0; k < col; k++) if (!suppress[k]) tabs++;
        for (int k = 0; k < tabs; k++) fputc('\t', stdout);
        fputs(line, stdout);
        fputc('\n', stdout);
    }
    lv_free(&a);
    lv_free(&b);
    return status || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* join                                                                */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *p;
    size_t len;
} JField;

typedef struct {
    JField *f;
    int n, cap;
} JFields;

static void jf_clear(JFields *jf) { jf->n = 0; }

static void jf_push(JFields *jf, const char *p, size_t len)
{
    if (jf->n == jf->cap) {
        jf->cap = jf->cap ? jf->cap * 2 : 8;
        jf->f = (JField *)pb_xrealloc(jf->f, sizeof(JField) * (size_t)jf->cap);
    }
    jf->f[jf->n].p = p;
    jf->f[jf->n].len = len;
    jf->n++;
}

static void jf_split(JFields *jf, const char *line, char sep, int has_sep)
{
    jf_clear(jf);
    size_t len = strlen(line);
    if (has_sep) {
        size_t start = 0;
        for (size_t i = 0; i <= len; i++) {
            if (i == len || line[i] == sep) {
                jf_push(jf, line + start, i - start);
                start = i + 1;
            }
        }
        return;
    }
    size_t i = 0;
    while (i < len) {
        while (i < len && isspace((unsigned char)line[i])) i++;
        if (i >= len) break;
        size_t start = i;
        while (i < len && !isspace((unsigned char)line[i])) i++;
        jf_push(jf, line + start, i - start);
    }
}

static JField jf_get(const JFields *jf, long long idx)
{
    JField e = { "", 0 };
    if (idx >= 1 && idx <= jf->n) return jf->f[idx - 1];
    return e;
}

static int join_key_cmp(JField a, JField b, int ignore_case)
{
    size_t n = a.len < b.len ? a.len : b.len;
    for (size_t i = 0; i < n; i++) {
        unsigned char ca = (unsigned char)a.p[i], cb = (unsigned char)b.p[i];
        if (ignore_case) { ca = (unsigned char)tolower(ca); cb = (unsigned char)tolower(cb); }
        if (ca != cb) return ca < cb ? -1 : 1;
    }
    if (a.len < b.len) return -1;
    if (a.len > b.len) return 1;
    return 0;
}

static void join_emit_field(PcBuf *b, JField f, const char *empty_repl, int *first,
                            const char *outsep, int missing)
{
    if (!*first) pc_buf_append(b, outsep, strlen(outsep));
    *first = 0;
    if (missing) {
        if (empty_repl) pc_buf_append(b, empty_repl, strlen(empty_repl));
        return;
    }
    pc_buf_append(b, f.p, f.len);
}

static void join_emit_custom(PcBuf *out, const char *const *items, int n,
                             JField key, const JFields *fa, const JFields *fb,
                             int fa_present, int fb_present,
                             const char *empty_repl, const char *outsep)
{
    int first = 1;
    for (int k = 0; k < n; k++) {
        const char *it = items[k];
        if (!strcmp(it, "0")) {
            join_emit_field(out, key, empty_repl, &first, outsep, 0);
            continue;
        }
        int side = it[0] - '0';
        long long fn = strtoll(it + 2, NULL, 10);
        const JFields *fs = side == 1 ? fa : fb;
        int present = side == 1 ? fa_present : fb_present;
        if (!present || !fs || fn < 1 || fn > fs->n) {
            JField none = { "", 0 };
            join_emit_field(out, none, empty_repl, &first, outsep, 1);
        } else {
            join_emit_field(out, jf_get(fs, fn), empty_repl, &first, outsep, 0);
        }
    }
}

int pb_join(int argc, char **argv, const char *name)
{
    (void)name;
    int has_sep = 0;
    char sep = 0;
    long long j1 = 1, j2 = 1;
    int a1 = 0, a2 = 0, v1 = 0, v2 = 0, ignore_case = 0;
    const char *empty_repl = NULL;
    const char *o_format = NULL;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--ignore-case")) { ignore_case = 1; continue; }
        if (!strcmp(a, "--header")) { pb_err("--header is not implemented"); return 1; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            char c = *p;
            if (c == 'i') { ignore_case = 1; continue; }
            const char *val = NULL;
            if (c == 't' || c == '1' || c == '2' || c == 'j' || c == 'a' || c == 'v' || c == 'e' || c == 'o') {
                if (p[1]) { val = p + 1; p += strlen(p + 1); }
                else {
                    if (i + 1 >= argc) { pb_err("option requires an argument -- '%c'", c); return 1; }
                    val = argv[++i];
                }
            }
            if (c == 't') {
                if (strlen(val) != 1) { pb_err("multi-character tab '%s'", val); return 1; }
                has_sep = 1; sep = val[0];
            } else if (c == '1' || c == '2' || c == 'j' || c == 'a' || c == 'v') {
                char *end = NULL;
                long long v = strtoll(val, &end, 10);
                if (end == val || *end) { pb_err("invalid field/arg: '%s'", val); return 1; }
                if (c == '1') j1 = v;
                else if (c == '2') j2 = v;
                else if (c == 'j') { j1 = v; j2 = v; }
                else if (c == 'a') {
                    if (v == 1) a1 = 1;
                    else if (v == 2) a2 = 1;
                    else { pb_err("invalid file number in -a: '%s'", val); return 1; }
                } else {
                    if (v == 1) v1 = 1;
                    else if (v == 2) v2 = 1;
                    else { pb_err("invalid file number in -v: '%s'", val); return 1; }
                }
            } else if (c == 'e') {
                empty_repl = val;
            } else if (c == 'o') {
                o_format = val;
            } else {
                pb_err("invalid option -- '%c'", c);
                return 1;
            }
            break;
        }
    }
    if (j1 < 1 || j2 < 1) { pb_err("invalid join field number"); return 1; }
    const char *o_items[64];
    int no_items = 0;
    if (o_format) {
        /* split on commas or whitespace */
        char *copy = pb_xstrdup(o_format);
        char *p = copy;
        while (*p && no_items < 64) {
            while (*p == ',' || isspace((unsigned char)*p)) p++;
            if (!*p) break;
            o_items[no_items++] = p;
            while (*p && *p != ',' && !isspace((unsigned char)*p)) p++;
            if (*p) *p++ = '\0';
        }
        /* Note: pointers point into copy; keep copy alive until done */
        for (int k = 0; k < no_items; k++) {
            const char *it = o_items[k];
            if (!strcmp(it, "0")) continue;
            if ((it[0] == '1' || it[0] == '2') && it[1] == '.') {
                char *end = NULL;
                long long fn = strtoll(it + 2, &end, 10);
                if (end == it + 2 || *end || fn < 1) { pb_err("invalid field specifier: '%s'", it); free(copy); return 1; }
            } else if (!strcmp(it, "auto")) {
                pb_err("-o auto is not implemented"); free(copy); return 1;
            } else {
                pb_err("invalid field specifier: '%s'", it); free(copy); return 1;
            }
        }
    } else {
        o_items[0] = NULL;
    }
    char *o_copy = NULL;
    if (o_format) {
        /* We need the split copy after the loop above; it was allocated and not freed. */
    }
    if (argc - i != 2) { pb_err("missing operand"); free(o_copy); return 1; }
    const char *p1 = argv[i], *p2 = argv[i + 1];
    if (!strcmp(p1, "-") && !strcmp(p2, "-")) { pb_err("both files cannot be standard input"); return 1; }
    int is_stdin = 0, status = 0;
    FILE *f1 = NULL, *f2 = NULL;
    if (pb_open_input(p1, &f1, &is_stdin) != 0) { pb_err("%s: %s", p1, strerror(errno)); return 1; }
    int s1 = is_stdin;
    if (pb_open_input(p2, &f2, &is_stdin) != 0) {
        pb_err("%s: %s", p2, strerror(errno));
        pb_close_input(f1, s1);
        return 1;
    }
    int s2 = is_stdin;
    LineVec la = { NULL, 0, 0 }, lb = { NULL, 0, 0 };
    if (lv_read(f1, &la) != 0) { pb_err("%s: %s", p1, strerror(errno)); status = 1; }
    if (lv_read(f2, &lb) != 0) { pb_err("%s: %s", p2, strerror(errno)); status = 1; }
    pb_close_input(f1, s1);
    pb_close_input(f2, s2);
    JFields fa, fb, tf;
    memset(&fa, 0, sizeof(fa));
    memset(&fb, 0, sizeof(fb));
    memset(&tf, 0, sizeof(tf));
    /* Check that each input is sorted by its join field (as GNU join does). */
    {
        const LineVec *vecs[2] = { &la, &lb };
        const char *names[2] = { p1, p2 };
        long long jfields[2] = { j1, j2 };
        for (int side = 0; side < 2 && status == 0; side++) {
            const LineVec *lv = vecs[side];
            for (int r = 1; r < lv->n; r++) {
                jf_split(&tf, lv->v[r - 1], sep, has_sep);
                JField kprev = jf_get(&tf, jfields[side]);
                jf_split(&tf, lv->v[r], sep, has_sep);
                JField kcur = jf_get(&tf, jfields[side]);
                if (join_key_cmp(kprev, kcur, ignore_case) > 0) {
                    pb_err("%s:%d: is not sorted: %s", names[side], r + 1, lv->v[r]);
                    pb_err("input is not in sorted order");
                    status = 1;
                    break;
                }
            }
        }
    }
    char sep_str[2] = { sep, 0 };
    const char *out_sep = has_sep ? sep_str : " ";
    int paired_allowed = !(v1 || v2);

    /* Determine key fields quickly by splitting on demand. */
    #define SPLIT_AT(vec, idx, fields) do { \
        jf_split(&(fields), (vec).v[(idx)], sep, has_sep); \
    } while (0)

    PcBuf out;
    pc_buf_init(&out);
    int ia = 0, ib = 0;
    while (status == 0 && (ia < la.n || ib < lb.n)) {
        int action = 0; /* 1 = unpaired1, 2 = unpaired2, 3 = equal group */
        if (ia >= la.n) action = 2;
        else if (ib >= lb.n) action = 1;
        else {
            SPLIT_AT(la, ia, fa);
            SPLIT_AT(lb, ib, fb);
            JField k1 = jf_get(&fa, j1), k2 = jf_get(&fb, j2);
            int c = join_key_cmp(k1, k2, ignore_case);
            if (c < 0) action = 1;
            else if (c > 0) action = 2;
            else action = 3;
        }
        if (action == 1) {
            if (a1 || v1) {
                jf_split(&fa, la.v[ia], sep, has_sep);
                pc_buf_clear(&out);
                JField key = jf_get(&fa, j1);
                if (o_format) {
                    join_emit_custom(&out, o_items, no_items, key, &fa, &fb, 1, 0,
                                     empty_repl, out_sep);
                } else {
                    int first = 1;
                    join_emit_field(&out, key, NULL, &first, out_sep, 0);
                    for (int k = 1; k <= fa.n; k++) {
                        if (k == j1) continue;
                        join_emit_field(&out, fa.f[k - 1], NULL, &first, out_sep, 0);
                    }
                }
                pc_buf_appendc(&out, '\n');
                fwrite(out.s ? out.s : "", 1u, out.len, stdout);
            }
            ia++;
            continue;
        }
        if (action == 2) {
            if (a2 || v2) {
                jf_split(&fb, lb.v[ib], sep, has_sep);
                pc_buf_clear(&out);
                JField key = jf_get(&fb, j2);
                if (o_format) {
                    join_emit_custom(&out, o_items, no_items, key, &fa, &fb, 0, 1,
                                     empty_repl, out_sep);
                } else {
                    int first = 1;
                    join_emit_field(&out, key, NULL, &first, out_sep, 0);
                    for (int k = 1; k <= fb.n; k++) {
                        if (k == j2) continue;
                        join_emit_field(&out, fb.f[k - 1], NULL, &first, out_sep, 0);
                    }
                }
                pc_buf_appendc(&out, '\n');
                fwrite(out.s ? out.s : "", 1u, out.len, stdout);
            }
            ib++;
            continue;
        }
        /* equal group */
        int i2 = ia + 1;
        while (i2 < la.n) {
            jf_split(&fa, la.v[i2], sep, has_sep);
            SPLIT_AT(lb, ib, fb);
            if (join_key_cmp(jf_get(&fa, j1), jf_get(&fb, j2), ignore_case) != 0) break;
            i2++;
        }
        int j2end = ib + 1;
        while (j2end < lb.n) {
            SPLIT_AT(lb, j2end, fb);
            SPLIT_AT(la, ia, fa);
            if (join_key_cmp(jf_get(&fa, j1), jf_get(&fb, j2), ignore_case) != 0) break;
            j2end++;
        }
        if (paired_allowed) {
            for (int x = ia; x < i2; x++) {
                jf_split(&fa, la.v[x], sep, has_sep);
                for (int y = ib; y < j2end; y++) {
                    jf_split(&fb, lb.v[y], sep, has_sep);
                    pc_buf_clear(&out);
                    int first = 1;
                    JField key = jf_get(&fa, j1);
                    if (o_format) {
                        join_emit_custom(&out, o_items, no_items, key, &fa, &fb, 1, 1,
                                         empty_repl, out_sep);
                    } else {
                        join_emit_field(&out, key, NULL, &first, out_sep, 0);
                        for (int k = 1; k <= fa.n; k++) {
                            if (k == j1) continue;
                            join_emit_field(&out, fa.f[k - 1], NULL, &first, out_sep, 0);
                        }
                        for (int k = 1; k <= fb.n; k++) {
                            if (k == j2) continue;
                            join_emit_field(&out, fb.f[k - 1], NULL, &first, out_sep, 0);
                        }
                    }
                    pc_buf_appendc(&out, '\n');
                    fwrite(out.s ? out.s : "", 1u, out.len, stdout);
                }
            }
        }
        ia = i2;
        ib = j2end;
    }
    pc_buf_free(&out);
    free(fa.f);
    free(fb.f);
    free(tf.f);
    lv_free(&la);
    lv_free(&lb);
    return status || pb_out_error();
}
