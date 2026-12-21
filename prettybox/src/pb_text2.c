/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_text2.c - head, tail, cut, tr. */
#define _GNU_SOURCE
#include "pb.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* ------------------------------------------------------------------ */
/* head / tail                                                         */
/* ------------------------------------------------------------------ */

typedef struct {
    int unit;      /* 0 = lines, 1 = bytes */
    int mode;      /* 0 = first/last N, 1 = all but last N, 2 = from +N */
    long long n;
} HtSpec;

static int parse_ht_count(const char *s, int is_tail, HtSpec *sp)
{
    int mode = 0;
    if (*s == '+') { mode = is_tail ? 2 : 0; s++; }
    else if (*s == '-') { mode = is_tail ? 0 : 1; s++; }
    if (!isdigit((unsigned char)*s)) return -1;
    errno = 0;
    char *end = NULL;
    unsigned long long base = strtoull(s, &end, 10);
    if (errno || end == s) return -1;
    unsigned long long mult = 1;
    if (*end) {
        char c = *end;
        if (c == 'b') { mult = 512u; end++; }
        else if (c == 'k' || c == 'K') { mult = 1024u; end++; }
        else if (c == 'm' || c == 'M') { mult = 1024u * 1024u; end++; }
        else if (c == 'g' || c == 'G') { mult = 1024u * 1024u * 1024u; end++; }
        else return -1;
        if (end[0] == 'b' || end[0] == 'B') end++;
        if (end[0] == 'i' || end[0] == 'I') {
            end++;
            if (end[0] == 'b' || end[0] == 'B') end++;
        }
    }
    if (*end) return -1;
    if (base > (unsigned long long)LLONG_MAX / mult) return -1;
    unsigned long long v = base * mult;
    if (v > (unsigned long long)LLONG_MAX) return -1;
    sp->mode = mode;
    sp->n = (long long)v;
    if (is_tail && mode == 2 && sp->n == 0) return -1;
    if (mode == 2 && sp->n == 0) return -1;
    return 0;
}

static void ht_print_header(const char *path, int *printed_any)
{
    if (*printed_any) putchar('\n');
    *printed_any = 1;
    printf("==> %s <==\n", path ? path : "standard input");
}

static int head_bytes(FILE *fp, HtSpec sp, FILE *out)
{
    unsigned char buf[65536];
    if (sp.mode == 0) {
        long long rem = sp.n;
        while (rem > 0) {
            size_t want = sizeof(buf);
            if ((long long)want > rem) want = (size_t)rem;
            size_t n = fread(buf, 1u, want, fp);
            if (n > 0) {
                if (pb_write_all(out, buf, n) != 0) return -1;
                rem -= (long long)n;
            }
            if (n < want) { if (ferror(fp)) return -1; break; }
        }
        return 0;
    }
    if (sp.mode == 2) {
        long long skip = sp.n - 1;
        while (skip > 0) {
            size_t want = sizeof(buf);
            if ((long long)want > skip) want = (size_t)skip;
            size_t n = fread(buf, 1u, want, fp);
            if (n == 0) { if (ferror(fp)) return -1; break; }
            skip -= (long long)n;
        }
        return pb_copy_stream(fp, out);
    }
    /* all but last N bytes: circular delay buffer of N bytes */
    if (sp.n == 0) return pb_copy_stream(fp, out);
    size_t delay = (size_t)sp.n;
    unsigned char *ring = (unsigned char *)pb_xmalloc(delay);
    size_t fill = 0, head = 0;
    unsigned char inbuf[65536];
    for (;;) {
        size_t n = fread(inbuf, 1u, sizeof(inbuf), fp);
        if (n == 0) break;
        size_t off = 0;
        if (n >= delay) {
            if (fill > 0) {
                size_t first = delay - head;
                if (first > fill) first = fill;
                if (pb_write_all(out, ring + head, first) != 0) { free(ring); return -1; }
                if (fill > first && pb_write_all(out, ring, fill - first) != 0) { free(ring); return -1; }
            }
            size_t direct = n - delay;
            if (direct > 0 && pb_write_all(out, inbuf, direct) != 0) { free(ring); return -1; }
            memcpy(ring, inbuf + direct, delay);
            head = 0;
            fill = delay;
            continue;
        }
        while (off < n) {
            size_t room = delay - fill;
            size_t take = (n - off < room) ? (n - off) : room;
            if (take > 0) {
                size_t tail = (head + fill) % delay;
                size_t first = delay - tail;
                if (first > take) first = take;
                memcpy(ring + tail, inbuf + off, first);
                if (take > first) memcpy(ring, inbuf + off + first, take - first);
                fill += take;
                off += take;
            }
            if (fill == delay && off < n) {
                /* emit the oldest pending byte(s) */
                size_t emit = n - off;
                if (emit > fill) emit = fill;
                for (size_t k = 0; k < emit; k++) {
                    if (fputc(ring[head], out) == EOF) { free(ring); return -1; }
                    head = (head + 1) % delay;
                    fill--;
                }
            }
        }
        if (n < sizeof(inbuf)) { if (ferror(fp)) { free(ring); return -1; } break; }
    }
    free(ring);
    return 0;
}

static int head_lines(FILE *fp, HtSpec sp, FILE *out)
{
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;
    if (sp.mode == 0) {
        long long rem = sp.n;
        while (rem > 0 && (n = getline(&line, &cap, fp)) >= 0) {
            if (fwrite(line, 1u, (size_t)n, out) != (size_t)n) { free(line); return -1; }
            rem--;
        }
        int err = ferror(fp);
        free(line);
        return err ? -1 : 0;
    }
    if (sp.mode == 2) {
        long long skip = sp.n - 1;
        while (skip > 0) {
            n = getline(&line, &cap, fp);
            if (n < 0) { int err = ferror(fp); free(line); return err ? -1 : 0; }
            skip--;
        }
        int rc = pb_copy_stream(fp, out);
        free(line);
        return rc;
    }
    /* all but last N lines */
    if (sp.n == 0) {
        char buf[65536];
        for (;;) {
            n = getline(&line, &cap, fp);
            if (n < 0) break;
            if (fwrite(line, 1u, (size_t)n, out) != (size_t)n) { free(line); return -1; }
            (void)buf;
        }
        int err = ferror(fp);
        free(line);
        return err ? -1 : 0;
    }
    long long want = sp.n;
    char **q = (char **)pb_xmalloc(sizeof(char *) * (size_t)(want + 1));
    size_t *ql = (size_t *)pb_xmalloc(sizeof(size_t) * (size_t)(want + 1));
    long long head = 0, count = 0;
    while ((n = getline(&line, &cap, fp)) >= 0) {
        if (count < want) {
            q[count] = (char *)pb_xmalloc((size_t)n);
            memcpy(q[count], line, (size_t)n);
            ql[count] = (size_t)n;
            count++;
        } else {
            /* output oldest */
            if (fwrite(q[head], 1u, ql[head], out) != ql[head]) {
                for (long long i = 0; i < count; i++) free(q[i]);
                free(q); free(ql); free(line);
                return -1;
            }
            free(q[head]);
            q[head] = (char *)pb_xmalloc((size_t)n);
            memcpy(q[head], line, (size_t)n);
            ql[head] = (size_t)n;
            head = (head + 1) % count;
        }
    }
    int err = ferror(fp);
    for (long long i = 0; i < count; i++) free(q[i]);
    free(q); free(ql); free(line);
    return err ? -1 : 0;
}

static int parse_ht_args(int argc, char **argv, int is_tail, HtSpec *sp,
                         int *quiet, int *verbose, int *first_arg)
{
    sp->unit = 0; sp->mode = 0; sp->n = 10;
    *quiet = 0; *verbose = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "-q") || !strcmp(a, "--quiet") || !strcmp(a, "--silent")) { *quiet = 1; continue; }
        if (!strcmp(a, "-v") || !strcmp(a, "--verbose")) { *verbose = 1; continue; }
        if (!strncmp(a, "--lines=", 8) || !strncmp(a, "--bytes=", 8)) {
            int unit = (a[2] == 'b') ? 1 : 0;
            HtSpec t = { unit, 0, 0 };
            if (parse_ht_count(a + (unit ? 8 : 8), is_tail, &t) != 0) {
                pb_err("invalid number of %s: '%s'", unit ? "bytes" : "lines", a + 8);
                return -1;
            }
            *sp = t;
            continue;
        }
        if (!strcmp(a, "-n") || !strcmp(a, "-c") || !strcmp(a, "--lines") || !strcmp(a, "--bytes")) {
            int unit = (a[1] == 'c' || a[2] == 'b') ? 1 : 0;
            if (i + 1 >= argc) { pb_err("option '%s' requires an argument", a); return -1; }
            HtSpec t = { unit, 0, 0 };
            if (parse_ht_count(argv[++i], is_tail, &t) != 0) {
                pb_err("invalid number of %s: '%s'", unit ? "bytes" : "lines", argv[i]);
                return -1;
            }
            *sp = t;
            continue;
        }
        if ((a[1] == 'n' || a[1] == 'c') && a[2]) {
            int unit = a[1] == 'c' ? 1 : 0;
            HtSpec t = { unit, 0, 0 };
            if (parse_ht_count(a + 2, is_tail, &t) != 0) {
                pb_err("invalid number of %s: '%s'", unit ? "bytes" : "lines", a + 2);
                return -1;
            }
            *sp = t;
            continue;
        }
        if (!strcmp(a, "-f") || !strcmp(a, "-F") || !strncmp(a, "--follow", 8)) {
            if (is_tail) { pb_err("following files (-f) is not implemented; use logpretty for live logs"); return -1; }
            pb_err("invalid option -- '%s'", a);
            return -1;
        }
        if (a[0] == '-' && isdigit((unsigned char)a[1])) {
            HtSpec t = { 0, 0, 0 };
            if (parse_ht_count(a + 1, is_tail, &t) != 0) {
                pb_err("invalid number of lines: '%s'", a + 1);
                return -1;
            }
            *sp = t;
            continue;
        }
        pb_err("invalid option -- '%s'", a);
        return -1;
    }
    *first_arg = i;
    return 0;
}

int pb_head(int argc, char **argv, const char *name)
{
    (void)name;
    HtSpec sp;
    int quiet, verbose, first;
    if (parse_ht_args(argc, argv, 0, &sp, &quiet, &verbose, &first) != 0) return 1;
    int nfiles = argc - first;
    int show_headers = verbose || (nfiles > 1 && !quiet);
    int status = 0, printed = 0;
    for (int k = 0; k < (nfiles ? nfiles : 1); k++) {
        const char *path = nfiles ? argv[first + k] : "-";
        int is_stdin = 0;
        FILE *fp = NULL;
        if (pb_open_input(path, &fp, &is_stdin) != 0) {
            pb_err("cannot open '%s' for reading: %s", path, strerror(errno));
            status = 1;
            continue;
        }
        if (show_headers) ht_print_header(is_stdin ? "standard input" : path, &printed);
        int rc = (sp.unit == 1) ? head_bytes(fp, sp, stdout) : head_lines(fp, sp, stdout);
        if (rc != 0) {
            if (ferror(fp)) pb_err("error reading '%s': %s", path, strerror(errno));
            else pb_err("write error: %s", strerror(errno ? errno : EIO));
            status = 1;
        }
        pb_close_input(fp, is_stdin);
    }
    return status || pb_out_error();
}

/* Tail implementation */
static off_t tail_file_line_start(FILE *fp, off_t size, long long n)
{
    if (n <= 0 || size <= 0) return size;
    unsigned char buf[65536];
    int ends_nl = 0;
    if (fseeko(fp, size - 1, SEEK_SET) == 0) {
        int c = fgetc(fp);
        ends_nl = (c == '\n');
    }
    long long target = n;
    if (ends_nl) {
        if (n > (long long)(LLONG_MAX - 1)) return 0;
        target = n + 1;
    }
    off_t pos = size;
    long long seen = 0;
    while (pos > 0) {
        size_t chunk = (pos > (off_t)sizeof(buf)) ? sizeof(buf) : (size_t)pos;
        pos -= (off_t)chunk;
        if (fseeko(fp, pos, SEEK_SET) != 0) return 0;
        if (fread(buf, 1u, chunk, fp) != chunk) return 0;
        for (size_t i = chunk; i > 0; i--) {
            if (buf[i - 1] == '\n') {
                seen++;
                if (seen == target) return pos + (off_t)i;
            }
        }
    }
    return 0;
}

static void tail_from_seek(FILE *fp, off_t start)
{
    if (fseeko(fp, start, SEEK_SET) != 0) return;
    pb_copy_stream(fp, stdout);
}

static off_t tail_buf_line_start(const char *buf, size_t len, long long n)
{
    if (n <= 0 || len == 0) return (off_t)len;
    int ends_nl = (buf[len - 1] == '\n');
    long long target = n + (ends_nl ? 1 : 0);
    long long seen = 0;
    for (size_t i = len; i > 0; i--) {
        if (buf[i - 1] == '\n') {
            seen++;
            if (seen == target) return (off_t)i;
        }
    }
    return 0;
}

static int tail_lines_stream(FILE *fp, HtSpec sp, FILE *out)
{
    if (sp.mode == 2) {
        long long skip = sp.n - 1;
        char *line = NULL;
        size_t cap = 0;
        while (skip > 0) {
            ssize_t n = getline(&line, &cap, fp);
            if (n < 0) { int err = ferror(fp); free(line); return err ? -1 : 0; }
            skip--;
        }
        free(line);
        return pb_copy_stream(fp, out);
    }
    size_t len = 0;
    char *all = pb_read_limit(fp, 0, &len);
    if (!all) return -1;
    off_t start = tail_buf_line_start(all, len, sp.n);
    int rc = 0;
    if ((size_t)start < len && pb_write_all(out, all + start, len - (size_t)start) != 0) rc = -1;
    free(all);
    return rc;
}

int pb_tail(int argc, char **argv, const char *name)
{
    (void)name;
    HtSpec sp;
    int quiet, verbose, first;
    if (parse_ht_args(argc, argv, 1, &sp, &quiet, &verbose, &first) != 0) return 1;
    int nfiles = argc - first;
    int show_headers = verbose || (nfiles > 1 && !quiet);
    int status = 0, printed = 0;
    for (int k = 0; k < (nfiles ? nfiles : 1); k++) {
        const char *path = nfiles ? argv[first + k] : "-";
        int is_stdin = 0;
        FILE *fp = NULL;
        if (pb_open_input(path, &fp, &is_stdin) != 0) {
            pb_err("cannot open '%s' for reading: %s", path, strerror(errno));
            status = 1;
            continue;
        }
        if (show_headers) ht_print_header(is_stdin ? "standard input" : path, &printed);
        struct stat st;
        int regular = (!is_stdin && fstat(fileno(fp), &st) == 0 && S_ISREG(st.st_mode));
        int rc = 0;
        if (!regular) {
            if (sp.unit == 1) {
                size_t len = 0;
                char *all = pb_read_limit(fp, 0, &len);
                if (!all) rc = -1;
                else {
                    size_t start = 0;
                    if (sp.mode == 2) start = (sp.n > 1) ? (size_t)(sp.n - 1) : 0;
                    else start = (sp.n >= (long long)len) ? 0 : len - (size_t)sp.n;
                    if (start < len && pb_write_all(stdout, all + start, len - start) != 0) rc = -1;
                    free(all);
                }
            } else {
                rc = tail_lines_stream(fp, sp, stdout);
            }
        } else if (sp.unit == 1) {
            off_t size = st.st_size;
            off_t start;
            if (sp.mode == 2) {
                start = (off_t)(sp.n - 1);
                if (start > size) start = size;
            } else {
                if (sp.n >= (long long)size) start = 0;
                else start = size - (off_t)sp.n;
            }
            tail_from_seek(fp, start);
        } else {
            off_t start;
            if (sp.mode == 2) {
                if (sp.n <= 1) start = 0;
                else {
                    long long skip = sp.n - 1;
                    start = 0;
                    if (fseeko(fp, 0, SEEK_SET) == 0) {
                        char *line = NULL;
                        size_t cap = 0;
                        while (skip > 0) {
                            ssize_t n = getline(&line, &cap, fp);
                            if (n < 0) { start = st.st_size; break; }
                            skip--;
                        }
                        start = ftello(fp);
                        free(line);
                    }
                }
            } else {
                start = tail_file_line_start(fp, st.st_size, sp.n);
            }
            tail_from_seek(fp, start);
        }
        if (rc != 0) {
            if (ferror(fp)) pb_err("error reading '%s': %s", path, strerror(errno));
            else pb_err("write error: %s", strerror(errno ? errno : EIO));
            status = 1;
        }
        pb_close_input(fp, is_stdin);
    }
    return status || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* cut                                                                 */
/* ------------------------------------------------------------------ */

typedef struct { long long a, b; } CutRange;
typedef struct { CutRange *r; int n, cap; } CutRanges;

static int cut_add(CutRanges *cr, long long a, long long b)
{
    if (cr->n == cr->cap) {
        cr->cap = cr->cap ? cr->cap * 2 : 8;
        cr->r = (CutRange *)pb_xrealloc(cr->r, sizeof(CutRange) * (size_t)cr->cap);
    }
    cr->r[cr->n].a = a;
    cr->r[cr->n].b = b;
    cr->n++;
    return 0;
}

static int cut_parse_list(const char *list, CutRanges *cr)
{
    const char *p = list;
    if (!*p) return -1;
    while (*p) {
        if (*p == ',') return -1;
        long long a = 1, b = 1;
        int got = 0;
        if (*p == '-') {
            p++;
            if (!isdigit((unsigned char)*p)) return -1;
            errno = 0;
            b = strtoll(p, (char **)&p, 10);
            if (errno || b < 1) return -1;
            a = 1; got = 1;
        } else {
            if (!isdigit((unsigned char)*p)) return -1;
            errno = 0;
            a = strtoll(p, (char **)&p, 10);
            if (errno || a < 1) return -1;
            b = a;
            got = 1;
            if (*p == '-') {
                p++;
                if (isdigit((unsigned char)*p)) {
                    errno = 0;
                    b = strtoll(p, (char **)&p, 10);
                    if (errno || b < 1) return -1;
                } else {
                    b = LLONG_MAX;
                }
            }
        }
        if (!got || b < a) return -1;
        cut_add(cr, a, b);
        if (*p == ',') { p++; if (!*p) return -1; }
        else if (*p) return -1;
    }
    /* sort by start, merge overlaps */
    for (int i = 1; i < cr->n; i++) {
        CutRange key = cr->r[i];
        int j = i - 1;
        while (j >= 0 && (cr->r[j].a > key.a || (cr->r[j].a == key.a && cr->r[j].b > key.b))) {
            cr->r[j + 1] = cr->r[j];
            j--;
        }
        cr->r[j + 1] = key;
    }
    int out = 0;
    for (int i = 0; i < cr->n; i++) {
        if (out > 0 && cr->r[i].a <= cr->r[out - 1].b) {
            if (cr->r[i].b > cr->r[out - 1].b) cr->r[out - 1].b = cr->r[i].b;
        } else {
            cr->r[out++] = cr->r[i];
        }
    }
    cr->n = out;
    return 0;
}

static void cut_complement(CutRanges *cr)
{
    CutRanges out = { NULL, 0, 0 };
    long long next = 1;
    for (int i = 0; i < cr->n; i++) {
        if (cr->r[i].a > next) cut_add(&out, next, cr->r[i].a - 1);
        if (cr->r[i].b == LLONG_MAX) { next = LLONG_MAX; goto done_cover; }
        next = cr->r[i].b + 1;
    }
    cut_add(&out, next, LLONG_MAX);
done_cover:
    free(cr->r);
    *cr = out;
}

static int cut_in(const CutRanges *cr, long long pos)
{
    int lo = 0, hi = cr->n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (pos < cr->r[mid].a) hi = mid - 1;
        else if (pos > cr->r[mid].b) lo = mid + 1;
        else return 1;
    }
    return 0;
}

static const char *cut_unescape_delim(const char *s, size_t *len)
{
    /* -d accepts a single character; GNU accepts '' as NUL. */
    *len = strlen(s);
    return s;
}

int pb_cut(int argc, char **argv, const char *name)
{
    (void)name;
    int mode = 0; /* 0 unset, 'b','c','f' */
    CutRanges ranges = { NULL, 0, 0 };
    char delim = '\t';
    int have_delim = 0;
    const char *out_delim = NULL;
    size_t out_delim_len = 0;
    int suppress = 0, complement = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (!strcmp(a, "--complement")) { complement = 1; continue; }
        if (!strncmp(a, "--output-delimiter=", 19)) {
            out_delim = a + 19; out_delim_len = strlen(out_delim); continue;
        }
        if (!strcmp(a, "--output-delimiter")) {
            if (i + 1 >= argc) { pb_err("option '--output-delimiter' requires an argument"); return 1; }
            out_delim = argv[++i]; out_delim_len = strlen(out_delim); continue;
        }
        if (a[0] != '-' || !a[1] || !strcmp(a, "-")) break;
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            char c = *p;
            if (c == 's') { suppress = 1; continue; }
            if (c == 'b' || c == 'c' || c == 'f' || c == 'd') {
                const char *val = NULL;
                if (p[1]) { val = p + 1; p += strlen(p + 1); }
                else {
                    if (i + 1 >= argc) { pb_err("option requires an argument -- '%c'", c); free(ranges.r); return 1; }
                    val = argv[++i];
                }
                if (c == 'd') {
                    size_t dl = 0;
                    const char *dv = cut_unescape_delim(val, &dl);
                    if (dl == 1) delim = dv[0];
                    else if (dl == 0) delim = '\0';
                    else { pb_err("the delimiter must be a single character"); free(ranges.r); return 1; }
                    have_delim = 1;
                } else {
                    if (mode && mode != c) { pb_err("only one type of list may be specified"); free(ranges.r); return 1; }
                    mode = c;
                    free(ranges.r);
                    memset(&ranges, 0, sizeof(ranges));
                    if (cut_parse_list(val, &ranges) != 0) {
                        pb_err("invalid byte or field list: '%s'", val);
                        free(ranges.r);
                        return 1;
                    }
                }
                break;
            }
            pb_err("invalid option -- '%c'", c);
            free(ranges.r);
            return 1;
        }
    }
    if (!mode) { pb_err("you must specify a list of bytes, characters, or fields"); free(ranges.r); return 1; }
    (void)have_delim;
    if (complement) cut_complement(&ranges);
    if (!out_delim) {
        if (mode == 'f') { out_delim_len = 1; out_delim = &delim; }
        else { out_delim = ""; out_delim_len = 0; }
    }
    int nfiles = argc - i;
    int status = 0;
    for (int fi = 0; fi < (nfiles ? nfiles : 1); fi++) {
        const char *path = nfiles ? argv[i + fi] : "-";
        int is_stdin = 0;
        FILE *fp = NULL;
        if (pb_open_input(path, &fp, &is_stdin) != 0) {
            pb_err("%s: %s", path, strerror(errno));
            status = 1;
            continue;
        }
        char *line = NULL;
        size_t cap = 0;
        ssize_t n;
        while ((n = getline(&line, &cap, fp)) >= 0) {
            size_t len = (size_t)n;
            if (len > 0 && line[len - 1] == '\n') len--;
            if (mode == 'b') {
                for (size_t pos = 0; pos < len; pos++) {
                    if (cut_in(&ranges, (long long)pos + 1)) fputc(line[pos], stdout);
                }
                fputc('\n', stdout);
            } else if (mode == 'c') {
                size_t pos = 0;
                long long idx = 0;
                while (pos < len) {
                    unsigned char c = (unsigned char)line[pos];
                    size_t adv = 1;
                    if (c >= 0xC2 && c <= 0xDF && pos + 1 < len && ((unsigned char)line[pos + 1] & 0xC0) == 0x80) adv = 2;
                    else if (c >= 0xE0 && c <= 0xEF && pos + 2 < len && ((unsigned char)line[pos + 1] & 0xC0) == 0x80 && ((unsigned char)line[pos + 2] & 0xC0) == 0x80) adv = 3;
                    else if (c >= 0xF0 && c <= 0xF4 && pos + 3 < len && ((unsigned char)line[pos + 1] & 0xC0) == 0x80 && ((unsigned char)line[pos + 2] & 0xC0) == 0x80 && ((unsigned char)line[pos + 3] & 0xC0) == 0x80) adv = 4;
                    idx++;
                    if (cut_in(&ranges, idx) && fwrite(line + pos, 1u, adv, stdout) != adv) { status = 1; break; }
                    pos += adv;
                }
                fputc('\n', stdout);
            } else {
                /* fields */
                int has_delim = 0;
                for (size_t k = 0; k < len; k++) if (line[k] == delim) { has_delim = 1; break; }
                if (!has_delim) {
                    if (!suppress) {
                        fwrite(line, 1u, len, stdout);
                        fputc('\n', stdout);
                    }
                    continue;
                }
                long long fld = 1;
                int selected_any = 0;
                size_t k = 0;
                while (1) {
                    size_t start = k;
                    while (k < len && line[k] != delim) k++;
                    int selected = cut_in(&ranges, fld);
                    if (selected) {
                        if (selected_any) fwrite(out_delim, 1u, out_delim_len, stdout);
                        fwrite(line + start, 1u, k - start, stdout);
                        selected_any = 1;
                    }
                    if (k >= len) break;
                    k++; /* skip delimiter */
                    fld++;
                }
                fputc('\n', stdout);
            }
        }
        if (ferror(fp)) { pb_err("%s: %s", path, strerror(errno)); status = 1; }
        free(line);
        pb_close_input(fp, is_stdin);
    }
    free(ranges.r);
    return status || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* tr                                                                  */
/* ------------------------------------------------------------------ */

typedef struct { unsigned char set[256]; unsigned char *order; size_t n; } TrSet;

static void tr_set_add(TrSet *s, unsigned char c)
{
    if (!s->set[c]) {
        s->set[c] = 1;
        s->order = (unsigned char *)pb_xrealloc(s->order, s->n + 1);
        s->order[s->n++] = c;
    }
}

static void tr_add_class(TrSet *s, const char *cl)
{
    for (int c = 0; c < 256; c++) {
        int ok = 0;
        if (!strcmp(cl, "alpha")) ok = isalpha(c);
        else if (!strcmp(cl, "alnum")) ok = isalnum(c);
        else if (!strcmp(cl, "digit")) ok = isdigit(c);
        else if (!strcmp(cl, "lower")) ok = islower(c);
        else if (!strcmp(cl, "upper")) ok = isupper(c);
        else if (!strcmp(cl, "space")) ok = isspace(c);
        else if (!strcmp(cl, "blank")) ok = (c == ' ' || c == '\t');
        else if (!strcmp(cl, "punct")) ok = ispunct(c);
        else if (!strcmp(cl, "print")) ok = isprint(c);
        else if (!strcmp(cl, "graph")) ok = isgraph(c);
        else if (!strcmp(cl, "cntrl")) ok = iscntrl(c);
        else if (!strcmp(cl, "xdigit")) ok = isxdigit(c);
        else if (!strcmp(cl, "ascii")) ok = (c < 128);
        if (ok) tr_set_add(s, (unsigned char)c);
    }
}

static int tr_parse_set(const char *str, TrSet *s)
{
    memset(s, 0, sizeof(*s));
    const unsigned char *p = (const unsigned char *)str;
    while (*p) {
        if (*p == '[' && p[1]) {
            if (p[1] == ':') {
                const char *start = (const char *)p + 2;
                const char *end = strstr(start, ":]");
                if (end) {
                    size_t len = (size_t)(end - start);
                    char cl[32];
                    if (len < sizeof(cl)) {
                        memcpy(cl, start, len);
                        cl[len] = '\0';
                        tr_add_class(s, cl);
                    }
                    p = (const unsigned char *)(end + 2);
                    continue;
                }
            } else if (p[1] == '=') {
                const char *start = (const char *)p + 2;
                const char *end = strstr(start, "=]");
                if (end && end > start) {
                    tr_set_add(s, (unsigned char)*start);
                    p = (const unsigned char *)(end + 2);
                    continue;
                }
            } else if (p[1] == 'c' && p[2] == '*') {
                tr_add_class(s, "cntrl");
                p += 4;
                continue;
            } else {
                /* [c*n] repeat construct */
                const char *q = (const char *)p + 1;
                const char *star = strchr(q, '*');
                const char *close = strchr(q, ']');
                if (star && close && star < close && q < star) {
                    char cls[16];
                    size_t clen = (size_t)(star - q);
                    long cnt = strtol(star + 1, NULL, 10);
                    if (clen < sizeof(cls) && cnt > 0) {
                        memcpy(cls, q, clen); cls[clen] = '\0';
                        for (long k = 0; k < cnt && k < 65536; k++) {
                            if (clen == 1) tr_set_add(s, (unsigned char)cls[0]);
                            else tr_add_class(s, cls);
                        }
                        p = (const unsigned char *)(close + 1);
                        continue;
                    }
                }
            }
        }
        unsigned char c;
        if (*p == '\\') {
            p++;
            if (!*p) { tr_set_add(s, '\\'); break; }
            unsigned char e = *p++;
            switch (e) {
            case 'a': c = '\a'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'v': c = '\v'; break;
            case '\\': c = '\\'; break;
            default:
                if (e >= '0' && e <= '7') {
                    int v = e - '0', k = 0;
                    while (k < 2 && *p >= '0' && *p <= '7') { v = v * 8 + (*p - '0'); p++; k++; }
                    c = (unsigned char)v;
                } else c = e;
                break;
            }
        } else {
            c = *p++;
        }
        if (*p == '-' && p[1]) {
            p++;
            unsigned char d;
            if (*p == '\\') {
                p++;
                if (!*p) { tr_set_add(s, c); tr_set_add(s, '-'); break; }
                unsigned char e = *p++;
                switch (e) {
                case 'n': d = '\n'; break;
                case 't': d = '\t'; break;
                case 'r': d = '\r'; break;
                case '\\': d = '\\'; break;
                default:
                    if (e >= '0' && e <= '7') {
                        int v = e - '0', k = 0;
                        while (k < 2 && *p >= '0' && *p <= '7') { v = v * 8 + (*p - '0'); p++; k++; }
                        d = (unsigned char)v;
                    } else d = e;
                    break;
                }
            } else {
                d = *p++;
            }
            if (d < c) {
                pb_err("range-endpoints of '%c-%c' are in reverse collating sequence order", c, d);
                return -1;
            }
            for (int x = c; x <= d; x++) tr_set_add(s, (unsigned char)x);
        } else {
            tr_set_add(s, c);
        }
    }
    return 0;
}

int pb_tr(int argc, char **argv, const char *name)
{
    (void)name;
    int comp = 0, del = 0, squeeze = 0, trunc = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'c': case 'C': comp = 1; break;
            case 'd': del = 1; break;
            case 's': squeeze = 1; break;
            case 't': trunc = 1; break;
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    int nsets = argc - i;
    if (nsets < 1 || nsets > 2) { pb_err("missing or extra operand"); return 1; }
    if (del && nsets > 1) { pb_err("extra operand"); return 1; }
    TrSet s1, s2;
    if (tr_parse_set(argv[i], &s1) != 0) { free(s1.order); return 1; }
    memset(&s2, 0, sizeof(s2));
    if (nsets == 2) {
        if (tr_parse_set(argv[i + 1], &s2) != 0) { free(s1.order); free(s2.order); return 1; }
    }
    if (comp) {
        TrSet c = { {0}, NULL, 0 };
        for (int b = 0; b < 256; b++) if (!s1.set[b]) tr_set_add(&c, (unsigned char)b);
        free(s1.order);
        s1 = c;
    }
    unsigned char map[256], squeeze_set[256], del_set[256];
    for (int b = 0; b < 256; b++) map[b] = (unsigned char)b;
    memset(squeeze_set, 0, sizeof(squeeze_set));
    memset(del_set, 0, sizeof(del_set));
    if (del) {
        for (size_t k = 0; k < s1.n; k++) del_set[s1.order[k]] = 1;
        if (squeeze) for (size_t k = 0; k < s1.n; k++) squeeze_set[s1.order[k]] = 1;
    } else if (nsets == 2) {
        if (s2.n == 0) { pb_err("second string is empty"); free(s1.order); free(s2.order); return 1; }
        size_t lim = s1.n < s2.n ? s1.n : s2.n;
        for (size_t k = 0; k < lim; k++) map[s1.order[k]] = s2.order[k];
        if (!trunc) {
            for (size_t k = lim; k < s1.n; k++) map[s1.order[k]] = s2.order[s2.n - 1];
        }
        if (squeeze) for (size_t k = 0; k < s2.n; k++) squeeze_set[s2.order[k]] = 1;
    } else {
        if (squeeze) for (size_t k = 0; k < s1.n; k++) squeeze_set[s1.order[k]] = 1;
    }
    unsigned char buf[65536];
    int have_prev = 0;
    unsigned char prev = 0;
    for (;;) {
        size_t n = fread(buf, 1u, sizeof(buf), stdin);
        if (n == 0) break;
        for (size_t k = 0; k < n; k++) {
            unsigned char c = buf[k];
            if (del && del_set[c]) continue;
            if (!del) c = map[c];
            if (squeeze && have_prev && c == prev && squeeze_set[c]) continue;
            if (fputc(c, stdout) == EOF) { free(s1.order); free(s2.order); return 1; }
            prev = c; have_prev = 1;
        }
        if (n < sizeof(buf)) { if (ferror(stdin)) { free(s1.order); free(s2.order); return 1; } break; }
    }
    free(s1.order);
    free(s2.order);
    return pb_out_error();
}
