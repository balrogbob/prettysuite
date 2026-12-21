/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_util.c - shared helpers for prettybox. */
#define _GNU_SOURCE
#include "pb.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

const char *pb_prog = "prettybox";
const char *pb_name = "prettybox";

void pb_err(const char *fmt, ...)
{
    fprintf(stderr, "%s: ", pb_name ? pb_name : pb_prog);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

void pb_warn(const char *fmt, ...)
{
    pb_err(fmt);
}

void *pb_xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1u);
    if (!p) { fprintf(stderr, "%s: out of memory\n", pb_name ? pb_name : pb_prog); exit(1); }
    return p;
}

void *pb_xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1u);
    if (!q) { fprintf(stderr, "%s: out of memory\n", pb_name ? pb_name : pb_prog); exit(1); }
    return q;
}

char *pb_xstrdup(const char *s)
{
    size_t n = s ? strlen(s) : 0u;
    char *p = (char *)pb_xmalloc(n + 1u);
    if (n) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

char *pb_xstrndup(const char *s, size_t n)
{
    char *p = (char *)pb_xmalloc(n + 1u);
    if (n && s) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

char *pb_read_limit(FILE *fp, size_t limit, size_t *out_len)
{
    PcBuf b;
    pc_buf_init(&b);
    unsigned char buf[65536];
    size_t total = 0;
    for (;;) {
        size_t want = sizeof(buf);
        if (limit) {
            if (total >= limit) break;
            size_t rem = limit - total;
            if (rem < want) want = rem;
        }
        size_t got = fread(buf, 1u, want, fp);
        if (got > 0) {
            if (pc_buf_append(&b, (const char *)buf, got) != 0) {
                pc_buf_free(&b);
                errno = ENOMEM;
                return NULL;
            }
            total += got;
        }
        if (got < want) {
            if (ferror(fp)) {
                int e = errno ? errno : EIO;
                pc_buf_free(&b);
                errno = e;
                return NULL;
            }
            break;
        }
        if (limit && total >= limit) break;
    }
    size_t len = 0;
    char *out = pc_buf_take(&b, &len);
    if (!out) {
        out = (char *)pb_xmalloc(1u);
        out[0] = '\0';
        len = 0;
    }
    if (out_len) *out_len = len;
    return out;
}

int pb_write_all(FILE *fp, const void *data, size_t len)
{
    const unsigned char *p = (const unsigned char *)data;
    while (len > 0) {
        size_t chunk = len > (size_t)0x40000000u ? (size_t)0x40000000u : len;
        size_t n = fwrite(p, 1u, chunk, fp);
        if (n == 0) return -1;
        p += n;
        len -= n;
    }
    return 0;
}

int pb_copy_stream(FILE *in, FILE *out)
{
    unsigned char buf[65536];
    for (;;) {
        size_t n = fread(buf, 1u, sizeof(buf), in);
        if (n > 0 && pb_write_all(out, buf, n) != 0) return -1;
        if (n < sizeof(buf)) {
            if (ferror(in)) return -1;
            break;
        }
    }
    return 0;
}

int pb_open_input(const char *path, FILE **out, int *is_stdin)
{
    if (!path || !strcmp(path, "-")) {
        *out = stdin;
        if (is_stdin) *is_stdin = 1;
        return 0;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    *out = fp;
    if (is_stdin) *is_stdin = 0;
    return 0;
}

void pb_close_input(FILE *fp, int is_stdin)
{
    if (fp && !is_stdin) fclose(fp);
}

int pb_parse_ll(const char *s, long long *out)
{
    if (!s) return -1;
    while (isspace((unsigned char)*s)) s++;
    if (!*s) return -1;
    errno = 0;
    char *end = NULL;
    long long v = strtoll(s, &end, 10);
    if (errno || end == s) return -1;
    while (isspace((unsigned char)*end)) end++;
    if (*end) return -1;
    if (out) *out = v;
    return 0;
}

int pb_parse_ull(const char *s, unsigned long long *out)
{
    if (!s) return -1;
    while (isspace((unsigned char)*s)) s++;
    if (!*s || *s == '-') return -1;
    errno = 0;
    char *end = NULL;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno || end == s) return -1;
    while (isspace((unsigned char)*end)) end++;
    if (*end) return -1;
    if (out) *out = v;
    return 0;
}

int pb_parse_dbl(const char *s, double *out)
{
    if (!s) return -1;
    while (isspace((unsigned char)*s)) s++;
    if (!*s) return -1;
    errno = 0;
    char *end = NULL;
    double v = strtod(s, &end);
    if (errno || end == s) return -1;
    while (isspace((unsigned char)*end)) end++;
    if (*end) return -1;
    if (out) *out = v;
    return 0;
}

int pb_parse_size(const char *s, long long *out)
{
    if (!s) return -1;
    while (isspace((unsigned char)*s)) s++;
    if (!*s) return -1;
    errno = 0;
    char *end = NULL;
    long long v = strtoll(s, &end, 10);
    if (errno || end == s || v < 0) return -1;
    long long mult = 1;
    switch (toupper((unsigned char)*end)) {
    case 'k': mult = 1024LL; end++; break;
    case 'm': mult = 1024LL * 1024; end++; break;
    case 'g': mult = 1024LL * 1024 * 1024; end++; break;
    case 't': mult = 1024LL * 1024 * 1024 * 1024; end++; break;
    case 'b': end++; break;
    default: break;
    }
    if (end[0] == 'b' || end[0] == 'B') {
        if (end == s) { /* impossible */ }
        end++;
        if (end[0] == 'i' || end[0] == 'I') end++;
    }
    while (isspace((unsigned char)*end)) end++;
    if (*end) return -1;
    if (v != 0 && mult > LLONG_MAX / v) return -1;
    if (out) *out = v * mult;
    return 0;
}

int pb_ci_eq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

int pb_ci_prefix(const char *s, const char *prefix)
{
    if (!s || !prefix) return 0;
    while (*prefix) {
        if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) return 0;
        s++; prefix++;
    }
    return 1;
}

int pb_suffix(const char *s, const char *suffix)
{
    if (!s || !suffix) return 0;
    size_t n = strlen(s), m = strlen(suffix);
    if (m > n) return 0;
    return strcmp(s + n - m, suffix) == 0;
}

char *pb_base_name(const char *path)
{
    if (!path) return pb_xstrdup("");
    while (*path && isspace((unsigned char)*path)) path++;
    size_t n = strlen(path);
    while (n > 1 && (path[n - 1] == '/' || path[n - 1] == '\\')) n--;
    size_t start = n;
    while (start > 0 && path[start - 1] != '/' && path[start - 1] != '\\') start--;
    return pb_xstrndup(path + start, n - start);
}

const char *pb_skip_ws(const char *s)
{
    while (s && isspace((unsigned char)*s)) s++;
    return s ? s : "";
}

int pb_swrite(FILE *fp, const char *s)
{
    return s ? (fputs(s, fp) == EOF ? -1 : 0) : 0;
}

int pb_out_error(void)
{
    if (ferror(stdout)) {
        pb_err("write error: %s", strerror(errno ? errno : EIO));
        return 1;
    }
    return 0;
}
