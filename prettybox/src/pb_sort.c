/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_sort.c - sort, uniq, paste. */
#define _GNU_SOURCE
#include "pb.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* sort                                                                */
/* ------------------------------------------------------------------ */

enum {
    SF_NUM = 1u << 0,
    SF_REV = 1u << 1,
    SF_UNIQUE = 1u << 2,
    SF_FOLD = 1u << 3,
    SF_BLANK = 1u << 4,
    SF_STABLE = 1u << 5,
    SF_HUMAN = 1u << 6,
    SF_GENERAL = 1u << 7,
    SF_DICT = 1u << 8,
    SF_IGNORE = 1u << 9
};

typedef struct {
    long long sf, sc;
    long long ef, ec;
    int has_end;
    unsigned flags;
} SortKey;

typedef struct {
    SortKey keys[8];
    int nkeys;
    unsigned gflags;
    int has_t;
    char sep;
    int check;      /* 0 off, 1 -c, 2 -C */
    const char *out;
} SortOpts;

typedef struct {
    char *s;
    size_t len;
    size_t idx;
    long double nums[8];
} SortRec;

typedef struct {
    const SortOpts *o;
    SortRec *recs;
    int nkeys_eff;
} SortCtx;

static SortCtx *g_sort;

static int sort_field_span(const SortOpts *o, const char *s, size_t len, long long field,
                           size_t *fs, size_t *fe)
{
    if (field < 1) return 0;
    size_t pos = 0;
    if (o->has_t) {
        long long cur = 1;
        while (cur < field) {
            const char *q = pos <= len ? (const char *)memchr(s + pos, o->sep, len - pos) : NULL;
            if (!q) return 0;
            pos = (size_t)(q - s) + 1;
            cur++;
        }
        *fs = pos;
        const char *q = pos <= len ? (const char *)memchr(s + pos, o->sep, len - pos) : NULL;
        *fe = q ? (size_t)(q - s) : len;
        return 1;
    }
    long long cur = 0;
    while (pos < len && (s[pos] == ' ' || s[pos] == '\t')) pos++;
    while (pos < len) {
        cur++;
        size_t start = pos;
        while (pos < len && s[pos] != ' ' && s[pos] != '\t') pos++;
        if (cur == field) { *fs = start; *fe = pos; return 1; }
        while (pos < len && (s[pos] == ' ' || s[pos] == '\t')) pos++;
    }
    return 0;
}

static void sort_extract_key(const SortOpts *o, int ki, const char *s, size_t len,
                             const char **out, size_t *outlen)
{
    unsigned flags = o->gflags | (o->nkeys ? o->keys[ki].flags : 0u);
    const char *p = s;
    size_t plen = len;
    if (o->nkeys > 0) {
        const SortKey *k = &o->keys[ki];
        size_t fs = 0, fe = 0;
        if (!sort_field_span(o, s, len, k->sf, &fs, &fe)) {
            *out = s + len;
            *outlen = 0;
            return;
        }
        size_t start = fs;
        long long sc = k->sc < 1 ? 1 : k->sc;
        if ((size_t)(sc - 1) > fe - fs) start = fe;
        else start = fs + (size_t)(sc - 1);
        size_t end = len;
        if (k->has_end) {
            size_t efs = 0, efe = 0;
            if (sort_field_span(o, s, len, k->ef, &efs, &efe)) {
                if (k->ec == 0) end = efe;
                else {
                    size_t eoff = (size_t)k->ec;
                    end = efs + eoff;
                    if (end > len) end = len;
                }
            } else {
                end = len;
            }
        }
        if (end < start) end = start;
        p = s + start;
        plen = end - start;
    }
    if (flags & SF_BLANK) {
        while (plen > 0 && (p[0] == ' ' || p[0] == '\t')) { p++; plen--; }
    }
    *out = p;
    *outlen = plen;
}

static void number_buf(const char *s, size_t len, char **heap, char *stack, size_t stackcap)
{
    char *buf;
    if (len + 1 <= stackcap) buf = stack;
    else { buf = (char *)pb_xmalloc(len + 1); *heap = buf; }
    if (len) memcpy(buf, s, len);
    buf[len] = '\0';
}

static long double sort_parse_num(const char *p, size_t len, int human)
{
    char stack[256];
    char *heap = NULL;
    number_buf(p, len, &heap, stack, sizeof(stack));
    const char *s = heap ? heap : stack;
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) { free(heap); return 0.0L; }
    errno = 0;
    char *end = NULL;
    long double v = strtold(s, &end);
    if (end == s) { free(heap); return 0.0L; }
    if (human) {
        unsigned char c = (unsigned char)*end;
        int shift = 0;
        switch (c) {
        case 'k': case 'K': shift = 1; break;
        case 'm': case 'M': shift = 2; break;
        case 'g': case 'G': shift = 3; break;
        case 't': case 'T': shift = 4; break;
        case 'p': case 'P': shift = 5; break;
        case 'e': case 'E': shift = 6; break;
        default: break;
        }
        if (shift) {
            for (int i = 0; i < shift; i++) v *= 1024.0L;
        }
    }
    free(heap);
    return v;
}

static int sort_compare_str(const char *a, size_t alen, const char *b, size_t blen, unsigned flags)
{
    if (flags & (SF_DICT | SF_IGNORE)) {
        size_t ai = 0, bi = 0;
        for (;;) {
            while (ai < alen) {
                unsigned char c = (unsigned char)a[ai];
                if ((flags & SF_DICT) && !(isalnum(c) || isblank(c))) { ai++; continue; }
                if ((flags & SF_IGNORE) && !isprint(c)) { ai++; continue; }
                break;
            }
            while (bi < blen) {
                unsigned char c = (unsigned char)b[bi];
                if ((flags & SF_DICT) && !(isalnum(c) || isblank(c))) { bi++; continue; }
                if ((flags & SF_IGNORE) && !isprint(c)) { bi++; continue; }
                break;
            }
            if (ai >= alen && bi >= blen) return 0;
            if (ai >= alen) return -1;
            if (bi >= blen) return 1;
            unsigned char ca = (unsigned char)a[ai], cb = (unsigned char)b[bi];
            if (flags & SF_FOLD) { ca = (unsigned char)tolower(ca); cb = (unsigned char)tolower(cb); }
            if (ca != cb) return ca < cb ? -1 : 1;
            ai++; bi++;
        }
    }
    size_t n = alen < blen ? alen : blen;
    for (size_t i = 0; i < n; i++) {
        unsigned char ca = (unsigned char)a[i], cb = (unsigned char)b[i];
        if (flags & SF_FOLD) { ca = (unsigned char)tolower(ca); cb = (unsigned char)tolower(cb); }
        if (ca != cb) return ca < cb ? -1 : 1;
    }
    if (alen < blen) return -1;
    if (alen > blen) return 1;
    return 0;
}

static int sort_cmp_core(const SortCtx *ctx, const SortRec **pa, const SortRec **pb, int fallback)
{
    const SortOpts *o = ctx->o;
    const SortRec *a = *pa, *b = *pb;
    for (int ki = 0; ki < ctx->nkeys_eff; ki++) {
        unsigned flags = o->gflags | (o->nkeys ? o->keys[ki].flags : 0u);
        int r = 0;
        if (flags & (SF_NUM | SF_HUMAN | SF_GENERAL)) {
            long double va = a->nums[ki], vb = b->nums[ki];
            if (va < vb) r = -1;
            else if (va > vb) r = 1;
        } else {
            const char *ka, *kb;
            size_t la, lb;
            sort_extract_key(o, ki, a->s, a->len, &ka, &la);
            sort_extract_key(o, ki, b->s, b->len, &kb, &lb);
            r = sort_compare_str(ka, la, kb, lb, flags);
        }
        if (r != 0) {
            if (flags & SF_REV) r = -r;
            return r;
        }
    }
    if (fallback && !(o->gflags & SF_STABLE)) {
        int r = sort_compare_str(a->s, a->len, b->s, b->len, 0);
        if (r != 0) {
            if (o->gflags & SF_REV) r = -r;
            return r;
        }
    }
    if (a->idx < b->idx) return -1;
    if (a->idx > b->idx) return 1;
    return 0;
}

static int sort_qcmp(const void *pa, const void *pb)
{
    const SortRec *a = (const SortRec *)pa, *b = (const SortRec *)pb;
    return sort_cmp_core(g_sort, &a, &b, 1);
}

static int sort_key_equal(const SortCtx *ctx, const SortRec *a, const SortRec *b)
{
    const SortOpts *o = ctx->o;
    for (int ki = 0; ki < ctx->nkeys_eff; ki++) {
        unsigned flags = o->gflags | (o->nkeys ? o->keys[ki].flags : 0u);
        if (flags & (SF_NUM | SF_HUMAN | SF_GENERAL)) {
            if (a->nums[ki] != b->nums[ki]) return 0;
        } else {
            const char *ka, *kb;
            size_t la, lb;
            sort_extract_key(o, ki, a->s, a->len, &ka, &la);
            sort_extract_key(o, ki, b->s, b->len, &kb, &lb);
            if (sort_compare_str(ka, la, kb, lb, flags & ~SF_REV) != 0) return 0;
        }
    }
    return 1;
}

static int sort_parse_keydef(const char *s, SortKey *k)
{
    memset(k, 0, sizeof(*k));
    k->sc = 1;
    const char *p = s;
    if (!isdigit((unsigned char)*p)) return -1;
    long long v = 0;
    while (isdigit((unsigned char)*p)) { v = v * 10 + (*p - '0'); p++; }
    if (v < 1 || v > 1000000000LL) return -1;
    k->sf = v;
    if (*p == '.') {
        p++;
        if (!isdigit((unsigned char)*p)) return -1;
        long long c = 0;
        while (isdigit((unsigned char)*p)) { c = c * 10 + (*p - '0'); p++; }
        k->sc = c < 1 ? 1 : c;
    }
    while (isalpha((unsigned char)*p)) {
        switch (*p) {
        case 'n': k->flags |= SF_NUM; break;
        case 'r': k->flags |= SF_REV; break;
        case 'f': k->flags |= SF_FOLD; break;
        case 'b': k->flags |= SF_BLANK; break;
        case 'h': k->flags |= SF_HUMAN; break;
        case 'g': k->flags |= SF_GENERAL; break;
        case 'd': k->flags |= SF_DICT; break;
        case 'i': k->flags |= SF_IGNORE; break;
        default: return -1;
        }
        p++;
    }
    if (*p == ',') {
        p++;
        if (!isdigit((unsigned char)*p)) return -1;
        k->has_end = 1;
        long long ev = 0;
        while (isdigit((unsigned char)*p)) { ev = ev * 10 + (*p - '0'); p++; }
        if (ev < 1 || ev > 1000000000LL) return -1;
        k->ef = ev;
        if (*p == '.') {
            p++;
            if (!isdigit((unsigned char)*p)) return -1;
            long long ec = 0;
            while (isdigit((unsigned char)*p)) { ec = ec * 10 + (*p - '0'); p++; }
            k->ec = ec;
        }
        while (isalpha((unsigned char)*p)) {
            switch (*p) {
            case 'n': k->flags |= SF_NUM; break;
            case 'r': k->flags |= SF_REV; break;
            case 'f': k->flags |= SF_FOLD; break;
            case 'b': k->flags |= SF_BLANK; break;
            case 'h': k->flags |= SF_HUMAN; break;
            case 'g': k->flags |= SF_GENERAL; break;
            case 'd': k->flags |= SF_DICT; break;
            case 'i': k->flags |= SF_IGNORE; break;
            default: return -1;
            }
            p++;
        }
    }
    return *p ? -1 : 0;
}

int pb_sort(int argc, char **argv, const char *name)
{
    (void)name;
    SortOpts o;
    memset(&o, 0, sizeof(o));
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--check") || !strcmp(a, "--check=diagnose-first")) { o.check = 1; continue; }
        if (!strcmp(a, "--check=quiet") || !strcmp(a, "--check=silent")) { o.check = 2; continue; }
        if (!strcmp(a, "--numeric-sort")) { o.gflags |= SF_NUM; continue; }
        if (!strcmp(a, "--general-numeric-sort")) { o.gflags |= SF_GENERAL; continue; }
        if (!strcmp(a, "--human-numeric-sort")) { o.gflags |= SF_HUMAN; continue; }
        if (!strcmp(a, "--reverse")) { o.gflags |= SF_REV; continue; }
        if (!strcmp(a, "--unique")) { o.gflags |= SF_UNIQUE; continue; }
        if (!strcmp(a, "--ignore-case")) { o.gflags |= SF_FOLD; continue; }
        if (!strcmp(a, "--ignore-leading-blanks")) { o.gflags |= SF_BLANK; continue; }
        if (!strcmp(a, "--stable")) { o.gflags |= SF_STABLE; continue; }
        if (!strcmp(a, "--dictionary-order")) { o.gflags |= SF_DICT; continue; }
        if (!strcmp(a, "--ignore-nonprinting")) { o.gflags |= SF_IGNORE; continue; }
        if (!strncmp(a, "--key=", 6)) {
            if (o.nkeys >= 8 || sort_parse_keydef(a + 6, &o.keys[o.nkeys]) != 0) { pb_err("invalid key '%s'", a + 6); return 2; }
            o.nkeys++; continue;
        }
        if (!strcmp(a, "--key")) {
            if (i + 1 >= argc) { pb_err("option '--key' requires an argument"); return 2; }
            if (o.nkeys >= 8 || sort_parse_keydef(argv[++i], &o.keys[o.nkeys]) != 0) { pb_err("invalid key '%s'", argv[i]); return 2; }
            o.nkeys++; continue;
        }
        if (!strncmp(a, "--field-separator=", 18)) {
            const char *s = a + 18;
            if (strlen(s) != 1) { pb_err("multi-character tab '%s'", s); return 2; }
            o.has_t = 1; o.sep = s[0]; continue;
        }
        if (!strcmp(a, "--field-separator")) {
            if (i + 1 >= argc) { pb_err("option '--field-separator' requires an argument"); return 2; }
            const char *s = argv[++i];
            if (strlen(s) != 1) { pb_err("multi-character tab '%s'", s); return 2; }
            o.has_t = 1; o.sep = s[0]; continue;
        }
        if (!strncmp(a, "--output=", 9)) { o.out = a + 9; continue; }
        if (!strcmp(a, "--output")) {
            if (i + 1 >= argc) { pb_err("option '--output' requires an argument"); return 2; }
            o.out = argv[++i]; continue;
        }
        if (!strcmp(a, "--merge")) { pb_err("--merge is not implemented"); return 2; }
        if (!strcmp(a, "--zero-terminated")) { pb_err("--zero-terminated is not implemented"); return 2; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 2; }
        for (const char *p = a + 1; *p; p++) {
            char c = *p;
            switch (c) {
            case 'n': o.gflags |= SF_NUM; break;
            case 'g': o.gflags |= SF_GENERAL; break;
            case 'h': o.gflags |= SF_HUMAN; break;
            case 'r': o.gflags |= SF_REV; break;
            case 'u': o.gflags |= SF_UNIQUE; break;
            case 'f': o.gflags |= SF_FOLD; break;
            case 'b': o.gflags |= SF_BLANK; break;
            case 's': o.gflags |= SF_STABLE; break;
            case 'd': o.gflags |= SF_DICT; break;
            case 'i': o.gflags |= SF_IGNORE; break;
            case 'c': o.check = 1; break;
            case 'C': o.check = 2; break;
            case 'k': case 't': case 'o': {
                const char *val;
                if (p[1]) { val = p + 1; p += strlen(p + 1); }
                else {
                    if (i + 1 >= argc) { pb_err("option requires an argument -- '%c'", c); return 2; }
                    val = argv[++i];
                }
                if (c == 'k') {
                    if (o.nkeys >= 8 || sort_parse_keydef(val, &o.keys[o.nkeys]) != 0) { pb_err("invalid key '%s'", val); return 2; }
                    o.nkeys++;
                } else if (c == 't') {
                    if (strlen(val) != 1) { pb_err("multi-character tab '%s'", val); return 2; }
                    o.has_t = 1; o.sep = val[0];
                } else {
                    o.out = val;
                }
                break;
            }
            case 'm': pb_err("-m/--merge is not implemented"); return 2;
            case 'z': pb_err("-z/--zero-terminated is not implemented"); return 2;
            default: pb_err("invalid option -- '%c'", c); return 2;
            }
        }
    }
    int nfiles = argc - i;
    const char *stdin_name = "-";
    SortRec *recs = NULL;
    int nrecs = 0, caprecs = 0;
    for (int fi = 0; fi < (nfiles ? nfiles : 1); fi++) {
        const char *path = nfiles ? argv[i + fi] : "-";
        int is_stdin = 0;
        FILE *fp = NULL;
        if (pb_open_input(path, &fp, &is_stdin) != 0) {
            pb_err("%s: %s", path, strerror(errno));
            for (int k = 0; k < nrecs; k++) free(recs[k].s);
            free(recs);
            return 2;
        }
        char *line = NULL;
        size_t cap = 0;
        ssize_t n;
        while ((n = getline(&line, &cap, fp)) >= 0) {
            size_t len = (size_t)n;
            if (len > 0 && line[len - 1] == '\n') len--;
            if (nrecs == caprecs) {
                caprecs = caprecs ? caprecs * 2 : 256;
                recs = (SortRec *)pb_xrealloc(recs, sizeof(SortRec) * (size_t)caprecs);
            }
            SortRec *r = &recs[nrecs];
            memset(r, 0, sizeof(*r));
            r->s = (char *)pb_xmalloc(len + 1u);
            if (len) memcpy(r->s, line, len);
            r->s[len] = '\0';
            r->len = len;
            r->idx = (size_t)nrecs;
            nrecs++;
        }
        if (ferror(fp)) {
            pb_err("%s: %s", path, strerror(errno));
            free(line);
            pb_close_input(fp, is_stdin);
            for (int k = 0; k < nrecs; k++) free(recs[k].s);
            free(recs);
            return 2;
        }
        free(line);
        pb_close_input(fp, is_stdin);
        (void)stdin_name;
    }
    SortCtx ctx;
    ctx.o = &o;
    ctx.recs = recs;
    ctx.nkeys_eff = o.nkeys ? o.nkeys : 1;
    /* Precompute numeric keys. */
    for (int r = 0; r < nrecs; r++) {
        for (int ki = 0; ki < ctx.nkeys_eff; ki++) {
            unsigned flags = o.gflags | (o.nkeys ? o.keys[ki].flags : 0u);
            if (flags & (SF_NUM | SF_HUMAN | SF_GENERAL)) {
                const char *kp;
                size_t kl;
                sort_extract_key(&o, ki, recs[r].s, recs[r].len, &kp, &kl);
                recs[r].nums[ki] = sort_parse_num(kp, kl, (flags & SF_HUMAN) != 0);
            }
        }
    }
    g_sort = &ctx;
    if (o.check) {
        int bad = -1;
        for (int r = 1; r < nrecs; r++) {
            const SortRec *a = &recs[r - 1], *b = &recs[r];
            int c = sort_cmp_core(&ctx, &a, &b, 1);
            if (c > 0) { bad = r; break; }
            if ((o.gflags & SF_UNIQUE) && sort_key_equal(&ctx, a, b)) { bad = r; break; }
        }
        int rc = 0;
        if (bad >= 0) {
            if (o.check == 1) {
                const char *disp = nfiles ? argv[i] : "-";
                pb_err("%s:%d: disorder: %s", disp, bad + 1, recs[bad].s);
            }
            rc = 1;
        }
        for (int k = 0; k < nrecs; k++) free(recs[k].s);
        free(recs);
        return rc;
    }
    if (nrecs > 0) qsort(recs, (size_t)nrecs, sizeof(SortRec), sort_qcmp);
    FILE *out = stdout;
    if (o.out && strcmp(o.out, "-") != 0) {
        out = fopen(o.out, "wb");
        if (!out) {
            pb_err("%s: %s", o.out, strerror(errno));
            for (int k = 0; k < nrecs; k++) free(recs[k].s);
            free(recs);
            return 2;
        }
    }
    int status = 0;
    for (int r = 0; r < nrecs; r++) {
        if (r > 0 && (o.gflags & SF_UNIQUE)) {
            const SortRec *a = &recs[r - 1], *b = &recs[r];
            if (sort_key_equal(&ctx, a, b)) continue;
        }
        if ((recs[r].len && fwrite(recs[r].s, 1u, recs[r].len, out) != recs[r].len) ||
            fputc('\n', out) == EOF) { status = 1; break; }
    }
    if (out != stdout) {
        if (fclose(out) != 0) { pb_err("%s: write error: %s", o.out, strerror(errno)); status = 1; }
    } else if (fflush(out) != 0) status = 1;
    for (int k = 0; k < nrecs; k++) free(recs[k].s);
    free(recs);
    return status;
}

/* ------------------------------------------------------------------ */
/* uniq                                                                */
/* ------------------------------------------------------------------ */

typedef struct {
    int count, only_dup, only_uniq, ignore_case;
    long long skip_fields, skip_chars, max_chars;
    int have_max;
} UniqOpts;

static const char *uniq_key(const UniqOpts *o, const char *s, size_t len, size_t *outlen)
{
    size_t pos = 0;
    for (long long f = 0; f < o->skip_fields; f++) {
        while (pos < len && (s[pos] == ' ' || s[pos] == '\t')) pos++;
        while (pos < len && s[pos] != ' ' && s[pos] != '\t') pos++;
    }
    if (o->skip_chars > 0) {
        if ((size_t)o->skip_chars > len - pos) pos = len;
        else pos += (size_t)o->skip_chars;
    }
    size_t rem = len - pos;
    if (o->have_max && (size_t)o->max_chars < rem) rem = (size_t)o->max_chars;
    *outlen = rem;
    return s + pos;
}

static int uniq_same(const UniqOpts *o, const char *a, size_t alen, const char *b, size_t blen)
{
    size_t ka_len, kb_len;
    const char *ka = uniq_key(o, a, alen, &ka_len);
    const char *kb = uniq_key(o, b, blen, &kb_len);
    if (ka_len != kb_len) return 0;
    if (o->ignore_case) {
        for (size_t i = 0; i < ka_len; i++)
            if (tolower((unsigned char)ka[i]) != tolower((unsigned char)kb[i])) return 0;
        return 1;
    }
    return memcmp(ka, kb, ka_len) == 0;
}

static void uniq_flush(FILE *out, const UniqOpts *o, const char *line, size_t len,
                       unsigned long long count, int *status)
{
    if (o->only_dup && count < 2) return;
    if (o->only_uniq && count > 1) return;
    if (o->count) {
        if (fprintf(out, "%7llu ", count) < 0) { *status = 1; return; }
    }
    if ((len && fwrite(line, 1u, len, out) != len) || fputc('\n', out) == EOF) *status = 1;
}

int pb_uniq(int argc, char **argv, const char *name)
{
    (void)name;
    UniqOpts o;
    memset(&o, 0, sizeof(o));
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--count")) { o.count = 1; continue; }
        if (!strcmp(a, "--repeated")) { o.only_dup = 1; continue; }
        if (!strcmp(a, "--unique")) { o.only_uniq = 1; continue; }
        if (!strcmp(a, "--ignore-case")) { o.ignore_case = 1; continue; }
        if (!strncmp(a, "--skip-fields=", 14)) { char *end; o.skip_fields = strtoll(a + 14, &end, 10); if (*end || o.skip_fields < 0) { pb_err("invalid number of fields to skip: '%s'", a + 14); return 1; } continue; }
        if (!strncmp(a, "--skip-chars=", 13)) { char *end; o.skip_chars = strtoll(a + 13, &end, 10); if (*end || o.skip_chars < 0) { pb_err("invalid number of bytes to skip: '%s'", a + 13); return 1; } continue; }
        if (!strncmp(a, "--check-chars=", 14)) { char *end; o.max_chars = strtoll(a + 14, &end, 10); if (*end || o.max_chars < 0) { pb_err("invalid number of bytes to compare: '%s'", a + 14); return 1; } o.have_max = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            char c = *p;
            switch (c) {
            case 'c': o.count = 1; break;
            case 'd': o.only_dup = 1; break;
            case 'u': o.only_uniq = 1; break;
            case 'i': o.ignore_case = 1; break;
            case 'f': case 's': case 'w': {
                const char *val;
                if (p[1]) { val = p + 1; p += strlen(p + 1); }
                else {
                    if (i + 1 >= argc) { pb_err("option requires an argument -- '%c'", c); return 1; }
                    val = argv[++i];
                }
                char *end = NULL;
                errno = 0;
                long long v = strtoll(val, &end, 10);
                if (errno || end == val || *end || v < 0) { pb_err("invalid number: '%s'", val); return 1; }
                if (c == 'f') o.skip_fields = v;
                else if (c == 's') o.skip_chars = v;
                else { o.max_chars = v; o.have_max = 1; }
                break;
            }
            default: pb_err("invalid option -- '%c'", c); return 1;
            }
        }
    }
    int nargs = argc - i;
    if (nargs > 2) { pb_err("extra operand '%s'", argv[i + 2]); return 1; }
    const char *inpath = nargs >= 1 ? argv[i] : "-";
    const char *outpath = nargs >= 2 ? argv[i + 1] : "-";
    int is_stdin = 0;
    FILE *in = NULL;
    if (pb_open_input(inpath, &in, &is_stdin) != 0) {
        pb_err("%s: %s", inpath, strerror(errno));
        return 1;
    }
    FILE *out = stdout;
    if (strcmp(outpath, "-") != 0) {
        out = fopen(outpath, "wb");
        if (!out) {
            pb_err("%s: %s", outpath, strerror(errno));
            pb_close_input(in, is_stdin);
            return 1;
        }
    }
    char *line = NULL, *cur = NULL;
    size_t cap = 0, curlen = 0, curcap = 0;
    unsigned long long count = 0;
    int status = 0, have = 0;
    ssize_t n;
    while ((n = getline(&line, &cap, in)) >= 0) {
        size_t len = (size_t)n;
        if (len > 0 && line[len - 1] == '\n') len--;
        if (have && uniq_same(&o, cur, curlen, line, len)) {
            count++;
            continue;
        }
        if (have) uniq_flush(out, &o, cur, curlen, count, &status);
        if (len + 1 > curcap) {
            curcap = len + 64;
            cur = (char *)pb_xrealloc(cur, curcap);
        }
        memcpy(cur, line, len);
        cur[len] = '\0';
        curlen = len;
        count = 1;
        have = 1;
    }
    if (ferror(in)) { pb_err("%s: %s", inpath, strerror(errno)); status = 1; }
    if (have) uniq_flush(out, &o, cur, curlen, count, &status);
    free(line);
    free(cur);
    pb_close_input(in, is_stdin);
    if (out != stdout) {
        if (fclose(out) != 0) { pb_err("%s: write error: %s", outpath, strerror(errno)); status = 1; }
    } else if (fflush(out) != 0) status = 1;
    return status || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* paste                                                               */
/* ------------------------------------------------------------------ */

typedef struct {
    unsigned char *d;
    size_t n;
    size_t idx;
} PasteDelims;

static void paste_parse_delims(const char *s, PasteDelims *pd)
{
    PcBuf b;
    pc_buf_init(&b);
    for (const char *p = s; *p; ) {
        if (*p == '\\' && p[1]) {
            p++;
            unsigned char c;
            switch (*p) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case '\\': c = '\\'; break;
            case '0': c = '\0'; break;
            default: c = (unsigned char)*p; break;
            }
            pc_buf_appendc(&b, (char)c);
            p++;
        } else {
            pc_buf_appendc(&b, *p++);
        }
    }
    pd->n = b.len;
    pd->d = (unsigned char *)b.s;
    b.s = NULL;
    b.len = b.cap = 0;
    pc_buf_free(&b);
}

static unsigned char paste_next_delim(PasteDelims *pd)
{
    if (!pd->d || pd->n == 0) return '\0';
    unsigned char c = pd->d[pd->idx % pd->n];
    pd->idx++;
    return c;
}

typedef struct {
    char *s;
    size_t len;
    int has_data;
} PasteLine;

static int paste_read_line(FILE *fp, char **buf, size_t *cap, PasteLine *pl)
{
    ssize_t n = getline(buf, cap, fp);
    if (n < 0) { pl->has_data = 0; return 0; }
    size_t len = (size_t)n;
    if (len > 0 && (*buf)[len - 1] == '\n') len--;
    pl->s = *buf;
    pl->len = len;
    pl->has_data = 1;
    return 1;
}

int pb_paste(int argc, char **argv, const char *name)
{
    (void)name;
    int serial = 0;
    const char *delimspec = NULL;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "-s") || !strcmp(a, "--serial")) { serial = 1; continue; }
        if (!strcmp(a, "-d") || !strcmp(a, "--delimiters")) {
            if (i + 1 >= argc) { pb_err("option '%s' requires an argument", a); return 1; }
            delimspec = argv[++i]; continue;
        }
        if (!strncmp(a, "-d", 2) && a[2]) { delimspec = a + 2; continue; }
        if (!strncmp(a, "-sd", 3)) { serial = 1; if (a[3]) { delimspec = a + 3; continue; } if (i + 1 >= argc) { pb_err("option '-d' requires an argument"); return 1; } delimspec = argv[++i]; continue; }
        if (!strncmp(a, "--delimiters=", 13)) { delimspec = a + 13; continue; }
        if (!strcmp(a, "-z") || !strcmp(a, "--zero-terminated")) { pb_err("-z is not implemented"); return 1; }
        pb_err("invalid option -- '%s'", a);
        return 1;
    }
    PasteDelims pd;
    memset(&pd, 0, sizeof(pd));
    if (delimspec) paste_parse_delims(delimspec, &pd);
    else {
        pd.d = (unsigned char *)pb_xmalloc(1);
        pd.d[0] = '\t';
        pd.n = 1;
    }
    int nfiles = argc - i;
    if (nfiles == 0) {
        /* use a single stdin operand " - " */
        static char *dash = (char *)"-";
        argv = (char **)pb_xmalloc(sizeof(char *) * 2);
        argv[0] = dash;
        argv[1] = dash;
        i = 1;
        nfiles = 1;
    }
    FILE **fps = (FILE **)pb_xmalloc(sizeof(FILE *) * (size_t)nfiles);
    int *is_stdin = (int *)pb_xmalloc(sizeof(int) * (size_t)nfiles);
    int *opened = (int *)pb_xmalloc(sizeof(int) * (size_t)nfiles);
    char **bufs = (char **)calloc((size_t)nfiles, sizeof(char *));
    size_t *caps = (size_t *)calloc((size_t)nfiles, sizeof(size_t));
    PasteLine *lines = (PasteLine *)calloc((size_t)nfiles, sizeof(PasteLine));
    int status = 0;
    for (int k = 0; k < nfiles; k++) {
        const char *path = argv[i + k];
        opened[k] = 0;
        if (!strcmp(path, "-")) {
            fps[k] = stdin; is_stdin[k] = 1; opened[k] = 1;
        } else {
            fps[k] = fopen(path, "rb");
            is_stdin[k] = 0;
            if (!fps[k]) {
                pb_err("%s: %s", path, strerror(errno));
                status = 1;
            } else opened[k] = 1;
        }
    }
    if (status) goto cleanup;
    if (serial) {
        for (int k = 0; k < nfiles; k++) {
            if (!opened[k]) continue;
            pd.idx = 0;
            int wrote = 0;
            for (;;) {
                if (!paste_read_line(fps[k], &bufs[k], &caps[k], &lines[k])) break;
                if (wrote) fputc((int)paste_next_delim(&pd), stdout);
                if (lines[k].len) fwrite(lines[k].s, 1u, lines[k].len, stdout);
                wrote = 1;
                if (ferror(fps[k])) { status = 1; break; }
            }
            fputc('\n', stdout);
        }
    } else {
        int *eof = (int *)calloc((size_t)nfiles, sizeof(int));
        for (;;) {
            int any = 0;
            for (int k = 0; k < nfiles; k++) {
                if (eof[k]) { lines[k].has_data = 0; continue; }
                if (!paste_read_line(fps[k], &bufs[k], &caps[k], &lines[k])) {
                    eof[k] = 1; lines[k].has_data = 0;
                    if (ferror(fps[k])) status = 1;
                } else {
                    any = 1;
                }
            }
            if (!any) break;
            pd.idx = 0;
            for (int k = 0; k < nfiles; k++) {
                if (k > 0) fputc((int)paste_next_delim(&pd), stdout);
                if (lines[k].has_data && lines[k].len)
                    fwrite(lines[k].s, 1u, lines[k].len, stdout);
            }
            fputc('\n', stdout);
        }
        free(eof);
    }
    for (int k = 0; k < nfiles; k++) if (opened[k] && !is_stdin[k]) fclose(fps[k]);
cleanup:
    for (int k = 0; k < nfiles; k++) {
        free(bufs[k]);
        if (!opened[k] && fps[k] && !is_stdin[k]) fclose(fps[k]);
    }
    free(fps); free(is_stdin); free(opened); free(bufs); free(caps); free(lines);
    free(pd.d);
    return status || pb_out_error();
}
