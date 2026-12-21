/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* log.c - logpretty log store, tail/follow and severity/timestamp helpers. */
#define _GNU_SOURCE
#include "log.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static void set_err(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static int has_ci(const char *hay, const char *needle)
{
    if (!hay || !needle || !needle[0]) return 0;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) ==
                                 tolower((unsigned char)needle[i])) i++;
        if (i == nl) return 1;
    }
    return 0;
}

const char *log_class_name(int cls)
{
    switch (cls) {
    case LOG_CLASS_DEBUG: return "DEBUG";
    case LOG_CLASS_WARN: return "WARN";
    case LOG_CLASS_ERROR: return "ERROR";
    default: return "INFO";
    }
}

int log_line_severity(const char *line)
{
    if (!line) return LOG_CLASS_INFO;
    if (has_ci(line, "fatal") || has_ci(line, "panic") || has_ci(line, "error") ||
        has_ci(line, "exception") || has_ci(line, "critical") || has_ci(line, "fail"))
        return LOG_CLASS_ERROR;
    if (has_ci(line, "warn")) return LOG_CLASS_WARN;
    if (has_ci(line, "debug") || has_ci(line, "trace") || has_ci(line, "verbose"))
        return LOG_CLASS_DEBUG;
    return LOG_CLASS_INFO;
}

static int digit_at(const char *s, size_t n, size_t i)
{
    return i < n && isdigit((unsigned char)s[i]);
}

static size_t time_fraction(const char *s, size_t n, size_t e)
{
    if (e < n && s[e] == '.' && digit_at(s, n, e + 1)) {
        e++;
        while (e < n && isdigit((unsigned char)s[e])) e++;
    }
    return e;
}

/* YYYY-MM-DD[T ]HH:MM:SS[.frac][Z|+HH:MM|-HH:MM] */
static size_t parse_iso_part(const char *s, size_t n)
{
    if (n < 19) return 0;
    if (!digit_at(s, n, 0) || !digit_at(s, n, 1) || !digit_at(s, n, 2) || !digit_at(s, n, 3) ||
        s[4] != '-' || !digit_at(s, n, 5) || !digit_at(s, n, 6) || s[7] != '-' ||
        !digit_at(s, n, 8) || !digit_at(s, n, 9) || (s[10] != ' ' && s[10] != 'T') ||
        !digit_at(s, n, 11) || !digit_at(s, n, 12) || s[13] != ':' ||
        !digit_at(s, n, 14) || !digit_at(s, n, 15) || s[16] != ':' ||
        !digit_at(s, n, 17) || !digit_at(s, n, 18))
        return 0;
    size_t e = time_fraction(s, n, 19);
    if (e < n && s[e] == 'Z') return e + 1;
    if (e + 5 < n && (s[e] == '+' || s[e] == '-') && digit_at(s, n, e + 1) &&
        digit_at(s, n, e + 2) && s[e + 3] == ':' && digit_at(s, n, e + 4) &&
        digit_at(s, n, e + 5))
        return e + 6;
    return e;
}

static size_t parse_hms_part(const char *s, size_t n)
{
    if (n < 8 || !digit_at(s, n, 0) || !digit_at(s, n, 1) || s[2] != ':' ||
        !digit_at(s, n, 3) || !digit_at(s, n, 4) || s[5] != ':' ||
        !digit_at(s, n, 6) || !digit_at(s, n, 7))
        return 0;
    return time_fraction(s, n, 8);
}

size_t log_line_timestamp_len(const char *line)
{
    if (!line) return 0;
    size_t n = strlen(line);
    size_t e = parse_iso_part(line, n);
    if (e) return e;
    if (line[0] == '[') {
        e = parse_iso_part(line + 1, n > 1 ? n - 1 : 0);
        if (!e) e = parse_hms_part(line + 1, n > 1 ? n - 1 : 0);
        if (e && 1 + e < n && line[1 + e] == ']') return 1 + e + 1;
    }
    e = parse_hms_part(line, n);
    if (e) return e;
    if (n >= 15 && line[3] == ' ') {
        static const char *mons[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                      "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
        int mon = 0;
        for (int i = 0; i < 12; i++) {
            if (!strncasecmp(line, mons[i], 3)) { mon = 1; break; }
        }
        if (mon && (line[4] == ' ' || isdigit((unsigned char)line[4])) &&
            isdigit((unsigned char)line[5]) && line[6] == ' ' &&
            digit_at(line, n, 7) && digit_at(line, n, 8) && line[9] == ':' &&
            digit_at(line, n, 10) && digit_at(line, n, 11) && line[12] == ':' &&
            digit_at(line, n, 13) && digit_at(line, n, 14))
            return 15;
    }
    return 0;
}

int log_line_matches(const char *line, unsigned mask, const char *query)
{
    if (!line) return 0;
    int cls = log_line_severity(line);
    if (!(mask & (1u << cls))) return 0;
    if (query && query[0] && !has_ci(line, query)) return 0;
    return 1;
}

void log_store_init(LogStore *st, int tail_lines, int load_all)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
    pc_buf_init(&st->partial);
    st->tail_lines = tail_lines > 0 ? tail_lines : LOG_DEFAULT_TAIL;
    st->load_all = load_all ? 1 : 0;
}

void log_store_clear(LogStore *st)
{
    if (!st) return;
    for (int i = 0; i < st->n; i++) free(st->lines[i]);
    st->n = 0;
    st->total_bytes = 0;
    if (st->partial.s) pc_buf_clear(&st->partial);
    st->partial_trunc = 0;
    st->offset = 0;
}

void log_store_free(LogStore *st)
{
    if (!st) return;
    for (int i = 0; i < st->n; i++) free(st->lines[i]);
    free(st->lines);
    pc_buf_free(&st->partial);
    memset(st, 0, sizeof(*st));
}

static int store_push_line(LogStore *st, const char *data, size_t len)
{
    /* Drop a quarter of the oldest lines when over the line/byte cap. */
    while (st->n > 0 && (st->n >= LOG_MAX_LINES || st->total_bytes + len + 1u > LOG_MAX_BYTES)) {
        int drop = st->n / 4;
        if (drop < 1) drop = 1;
        if (drop > st->n) drop = st->n;
        for (int i = 0; i < drop; i++) {
            size_t l = strlen(st->lines[i]);
            st->total_bytes -= l + 1u;
            free(st->lines[i]);
        }
        memmove(st->lines, st->lines + drop, sizeof(char *) * (size_t)(st->n - drop));
        st->n -= drop;
    }
    if (st->n == st->cap) {
        int ncap = st->cap ? st->cap * 2 : 256;
        if (ncap > 200000) ncap = 200000;
        char **nl = (char **)realloc(st->lines, sizeof(char *) * (size_t)ncap);
        if (!nl) return -1;
        st->lines = nl;
        st->cap = ncap;
    }
    char *s = (char *)malloc(len + 1u);
    if (!s) return -1;
    if (len) memcpy(s, data, len);
    s[len] = '\0';
    st->lines[st->n++] = s;
    st->total_bytes += len + 1u;
    return 0;
}

static void append_partial(LogStore *st, const char *data, size_t len)
{
    if (len == 0) return;
    size_t cap = LOG_MAX_LINE - 3u;
    size_t room = cap > st->partial.len ? cap - st->partial.len : 0;
    size_t take = len < room ? len : room;
    if (take) pc_buf_append(&st->partial, data, take);
    if (take < len) st->partial_trunc = 1;
}

static int finalize_line(LogStore *st)
{
    if (!st->partial_trunc && st->partial.len > 0 && st->partial.s &&
        st->partial.s[st->partial.len - 1] == '\r') {
        st->partial.len--;
        st->partial.s[st->partial.len] = '\0';
    }
    size_t len = st->partial.len;
    int trunc = st->partial_trunc;
    char *buf = (char *)malloc(len + (trunc ? 4u : 1u));
    if (!buf) { pc_buf_clear(&st->partial); st->partial_trunc = 0; return -1; }
    if (len) memcpy(buf, st->partial.s ? st->partial.s : "", len);
    if (trunc) {
        buf[len++] = '.';
        buf[len++] = '.';
        buf[len++] = '.';
    }
    buf[len] = '\0';
    int rc = store_push_line(st, buf, len);
    free(buf);
    pc_buf_clear(&st->partial);
    st->partial_trunc = 0;
    return rc;
}

static int append_bytes(LogStore *st, const char *data, size_t len)
{
    size_t pos = 0;
    while (pos < len) {
        const char *nl = (const char *)memchr(data + pos, '\n', len - pos);
        size_t seg = nl ? (size_t)(nl - (data + pos)) : len - pos;
        append_partial(st, data + pos, seg);
        if (!nl) break;
        if (finalize_line(st) != 0) return -1;
        pos += seg + 1u;
    }
    return 0;
}

static void trim_tail(LogStore *st, int keep)
{
    if (keep <= 0 || st->n <= keep) return;
    int drop = st->n - keep;
    for (int i = 0; i < drop; i++) {
        st->total_bytes -= strlen(st->lines[i]) + 1u;
        free(st->lines[i]);
    }
    memmove(st->lines, st->lines + drop, sizeof(char *) * (size_t)keep);
    st->n = keep;
}

int log_store_load(LogStore *st, const char *path, char *err, size_t errcap)
{
    if (!st || !path) { set_err(err, errcap, "no file path"); return -1; }
    log_store_clear(st);
    struct stat sb;
    if (stat(path, &sb) != 0) {
        set_err(err, errcap, "cannot open %s: %s", path, strerror(errno));
        return -1;
    }
    if (!S_ISREG(sb.st_mode)) {
        set_err(err, errcap, "%s is not a regular file", path);
        return -1;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        set_err(err, errcap, "cannot open %s: %s", path, strerror(errno));
        return -1;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        set_err(err, errcap, "cannot seek %s", path);
        fclose(fp);
        return -1;
    }
    long szl = ftell(fp);
    if (szl < 0) {
        set_err(err, errcap, "cannot size %s", path);
        fclose(fp);
        return -1;
    }
    long long size = (long long)szl;
    if (st->load_all && (unsigned long long)size > LOG_READ_CAP) {
        set_err(err, errcap, "%s is too large for --all (limit %u MiB); use --tail",
                path, (unsigned)(LOG_READ_CAP / (1024u * 1024u)));
        fclose(fp);
        return -1;
    }
    long long start = 0;
    if (!st->load_all && (unsigned long long)size > LOG_TAIL_WINDOW)
        start = size - (long long)LOG_TAIL_WINDOW;
    if (fseek(fp, (long)start, SEEK_SET) != 0) {
        set_err(err, errcap, "cannot seek %s", path);
        fclose(fp);
        return -1;
    }
    char buf[65536];
    int skip_first = start > 0;
    int rc = 0;
    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), fp);
        if (n > 0) {
            const char *data = buf;
            if (skip_first) {
                const char *nl = (const char *)memchr(buf, '\n', n);
                if (!nl) continue;
                skip_first = 0;
                data = nl + 1;
                n -= (size_t)(data - buf);
            }
            if (n > 0 && append_bytes(st, data, n) != 0) {
                set_err(err, errcap, "out of memory reading %s", path);
                rc = -1;
                break;
            }
        }
        if (n < sizeof(buf)) {
            if (ferror(fp)) {
                set_err(err, errcap, "read error on %s", path);
                rc = -1;
            }
            break;
        }
    }
    fclose(fp);
    if (rc != 0) {
        log_store_clear(st);
        return -1;
    }
    if ((st->partial.len > 0 || st->partial_trunc) && finalize_line(st) != 0) {
        set_err(err, errcap, "out of memory reading %s", path);
        return -1;
    }
    if (!st->load_all && st->tail_lines > 0) trim_tail(st, st->tail_lines);
    st->offset = size;
    return 0;
}

int log_store_follow(LogStore *st, const char *path, int *changed, int *rotated,
                     char *err, size_t errcap)
{
    if (changed) *changed = 0;
    if (rotated) *rotated = 0;
    if (!st || !path) { set_err(err, errcap, "no file path"); return -1; }
    struct stat sb;
    if (stat(path, &sb) != 0) {
        set_err(err, errcap, "cannot stat %s: %s", path, strerror(errno));
        return -1;
    }
    if (!S_ISREG(sb.st_mode)) {
        set_err(err, errcap, "%s is not a regular file", path);
        return -1;
    }
    long long size = (long long)sb.st_size;
    if (size < st->offset) {
        if (log_store_load(st, path, err, errcap) != 0) return -1;
        if (changed) *changed = 1;
        if (rotated) *rotated = 1;
        return 0;
    }
    if (size == st->offset) return 0;
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        set_err(err, errcap, "cannot open %s: %s", path, strerror(errno));
        return -1;
    }
    if (fseek(fp, (long)st->offset, SEEK_SET) != 0) {
        set_err(err, errcap, "cannot seek %s", path);
        fclose(fp);
        return -1;
    }
    int old_n = st->n;
    long long added = 0;
    char buf[65536];
    int rc = 0;
    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), fp);
        if (n > 0) {
            added += (long long)n;
            if (append_bytes(st, buf, n) != 0) {
                set_err(err, errcap, "out of memory reading %s", path);
                rc = -1;
                break;
            }
        }
        if (n < sizeof(buf)) {
            if (ferror(fp)) {
                set_err(err, errcap, "read error on %s", path);
                rc = -1;
            }
            break;
        }
    }
    fclose(fp);
    st->offset += added;
    if (st->n != old_n && changed) *changed = 1;
    return rc;
}
