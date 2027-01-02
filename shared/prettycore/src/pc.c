/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pc.c - small non-UI helpers shared by prettysuite apps. */
#define _GNU_SOURCE
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#if defined(__ANDOC_WINDOWS__)
#define PC_WINDOWS 1
#else
#define PC_WINDOWS 0
#endif

static void seterr(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------------ */
/* Growable buffers                                                    */
/* ------------------------------------------------------------------ */

void pc_buf_init(PcBuf *b)
{
    if (b) { b->s = NULL; b->len = 0; b->cap = 0; }
}

void pc_buf_free(PcBuf *b)
{
    if (!b) return;
    free(b->s);
    b->s = NULL;
    b->len = b->cap = 0;
}

void pc_buf_clear(PcBuf *b)
{
    if (!b) return;
    b->len = 0;
    if (b->s) b->s[0] = '\0';
}

int pc_buf_reserve(PcBuf *b, size_t extra)
{
    if (!b) return -1;
    if (extra > (size_t)-1 - b->len - 1u) return -1;
    size_t need = b->len + extra + 1u;
    if (need <= b->cap) return 0;
    size_t nc = b->cap ? b->cap : 128u;
    while (nc < need) {
        if (nc > ((size_t)-1) / 2u) { nc = need; break; }
        nc *= 2u;
    }
    char *ns = (char *)realloc(b->s, nc);
    if (!ns) return -1;
    b->s = ns;
    b->cap = nc;
    return 0;
}

int pc_buf_append(PcBuf *b, const char *data, size_t len)
{
    if (!b || (!data && len)) return -1;
    if (pc_buf_reserve(b, len) != 0) return -1;
    if (len) memcpy(b->s + b->len, data, len);
    b->len += len;
    b->s[b->len] = '\0';
    return 0;
}

int pc_buf_appendc(PcBuf *b, char ch)
{
    return pc_buf_append(b, &ch, 1u);
}

int pc_buf_appendf(PcBuf *b, const char *fmt, ...)
{
    if (!b || !fmt) return -1;
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); return -1; }
    if (pc_buf_reserve(b, (size_t)n) != 0) { va_end(ap2); return -1; }
    vsnprintf(b->s + b->len, (size_t)n + 1u, fmt, ap2);
    va_end(ap2);
    b->len += (size_t)n;
    return 0;
}

const char *pc_buf_cstr(PcBuf *b)
{
    if (!b) return "";
    if (!b->s) {
        if (pc_buf_reserve(b, 0) != 0) return "";
        b->s[0] = '\0';
    }
    return b->s;
}

char *pc_buf_take(PcBuf *b, size_t *out_len)
{
    if (!b) return NULL;
    if (!b->s) {
        if (pc_buf_reserve(b, 0) != 0) return NULL;
        b->s[0] = '\0';
    }
    char *r = b->s;
    if (out_len) *out_len = b->len;
    b->s = NULL;
    b->len = b->cap = 0;
    return r;
}

/* ------------------------------------------------------------------ */
/* Strings                                                             */
/* ------------------------------------------------------------------ */

char *pc_strdup(const char *s)
{
    if (!s) return NULL;
    size_t n = strlen(s) + 1u;
    char *r = (char *)malloc(n);
    if (r) memcpy(r, s, n);
    return r;
}

char *pc_strndup(const char *s, size_t n)
{
    if (!s) return NULL;
    size_t l = 0;
    while (l < n && s[l]) l++;
    char *r = (char *)malloc(l + 1u);
    if (r) { memcpy(r, s, l); r[l] = '\0'; }
    return r;
}

static int lower_ch(int c) { return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c; }

int pc_ci_eq(const char *a, const char *b)
{
    if (!a || !b) return a == b;
    while (*a && *b) {
        if (lower_ch((unsigned char)*a) != lower_ch((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == *b;
}

int pc_ci_ends_with(const char *s, const char *suffix)
{
    if (!s || !suffix) return 0;
    size_t ls = strlen(s), lf = strlen(suffix);
    if (ls < lf) return 0;
    for (size_t i = 0; i < lf; i++)
        if (lower_ch((unsigned char)s[ls - lf + i]) != lower_ch((unsigned char)suffix[i]))
            return 0;
    return 1;
}

int pc_starts_with(const char *s, const char *prefix)
{
    if (!s || !prefix) return 0;
    size_t lp = strlen(prefix);
    return strncmp(s, prefix, lp) == 0;
}

int pc_ci_contains(const char *hay, const char *needle)
{
    if (!hay || !needle) return 0;
    size_t nl = strlen(needle);
    if (nl == 0) return 1;
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] &&
               lower_ch((unsigned char)p[i]) == lower_ch((unsigned char)needle[i]))
            i++;
        if (i == nl) return 1;
    }
    return 0;
}

void pc_str_lower(char *s)
{
    if (!s) return;
    for (; *s; s++) *s = (char)lower_ch((unsigned char)*s);
}

void pc_str_upper(char *s)
{
    if (!s) return;
    for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s = (char)(*s - ('a' - 'A'));
}

/* ------------------------------------------------------------------ */
/* Paths                                                               */
/* ------------------------------------------------------------------ */

void pc_path_slashes(char *path)
{
    if (!path) return;
#if PC_WINDOWS
    for (; *path; path++) if (*path == '\\') *path = '/';
#else
    (void)path;
#endif
}

int pc_path_is_abs(const char *path)
{
    if (!path || !path[0]) return 0;
#if PC_WINDOWS
    if (path[0] == '/' || path[0] == '\\') return 1;
    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        path[1] == ':')
        return 1;
    return 0;
#else
    return path[0] == '/';
#endif
}

int pc_path_is_root(const char *path)
{
    if (!path || !path[0]) return 0;
#if PC_WINDOWS
    if (strcmp(path, "/") == 0) return 1;
    if (path[0] && path[1] == ':' &&
        (path[2] == '\0' || ((path[2] == '/' || path[2] == '\\') && path[3] == '\0')))
        return 1;
    return 0;
#else
    return strcmp(path, "/") == 0;
#endif
}

const char *pc_basename(const char *path)
{
    if (!path) return "";
    const char *s = strrchr(path, '/');
#if PC_WINDOWS
    const char *b = strrchr(path, '\\');
    if (b && (!s || b > s)) s = b;
#endif
    return s ? s + 1 : path;
}

void pc_dirname(const char *path, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!path || !path[0]) { snprintf(out, cap, "."); return; }
    const char *s = strrchr(path, '/');
#if PC_WINDOWS
    const char *b = strrchr(path, '\\');
    if (b && (!s || b > s)) s = b;
#endif
    if (!s) { snprintf(out, cap, "."); return; }
    if (s == path) {
        snprintf(out, cap, "%c", *s);
        return;
    }
#if PC_WINDOWS
    if (s == path + 2 && path[1] == ':') {
        snprintf(out, cap, "%.*s/", 2, path);
        return;
    }
#endif
    size_t n = (size_t)(s - path);
    if (n >= cap) n = cap - 1u;
    memcpy(out, path, n);
    out[n] = '\0';
}

int pc_path_join(char *out, size_t cap, const char *dir, const char *name)
{
    if (!out || cap == 0) return -1;
    if (!dir || !dir[0]) {
        if (snprintf(out, cap, "%s", name ? name : "") >= (int)cap) return -1;
        pc_path_slashes(out);
        return 0;
    }
    if (!name || !name[0]) {
        if (snprintf(out, cap, "%s", dir) >= (int)cap) return -1;
        pc_path_slashes(out);
        return 0;
    }
    if (pc_path_is_abs(name)) {
        if (snprintf(out, cap, "%s", name) >= (int)cap) return -1;
        pc_path_slashes(out);
        return 0;
    }
    size_t dl = strlen(dir), nl = strlen(name);
    int need_sep = dl > 0 && dir[dl - 1] != '/' && dir[dl - 1] != '\\';
    if (dl + (size_t)need_sep + nl + 1u > cap) return -1;
    memcpy(out, dir, dl);
    size_t p = dl;
    if (need_sep) out[p++] = '/';
    memcpy(out + p, name, nl + 1u);
    pc_path_slashes(out);
    return 0;
}

int pc_path_abs(const char *path, char *out, size_t cap)
{
    if (!out || cap == 0) return -1;
    if (!path) path = "";
    if (pc_path_is_abs(path)) {
        if (snprintf(out, cap, "%s", path) >= (int)cap) return -1;
        pc_path_slashes(out);
        return 0;
    }
    char cwd[2048];
    if (!getcwd(cwd, sizeof(cwd))) {
        if (snprintf(out, cap, "%s", path) >= (int)cap) return -1;
        pc_path_slashes(out);
        return 0;
    }
    if (pc_path_join(out, cap, cwd, path) != 0) return -1;
    return 0;
}

const char *pc_home_dir(void)
{
    static char home[2048];
    if (home[0]) return home;
    const char *h = getenv("HOME");
    if (!h || !h[0]) h = getenv("USERPROFILE");
    if (!h || !h[0]) h = getenv("HOMEDRIVE");
    if (!h || !h[0]) h = ".";
    snprintf(home, sizeof(home), "%s", h);
#if PC_WINDOWS
    if (home[0] && home[1] == '\0' && getenv("HOMEPATH")) {
        snprintf(home, sizeof(home), "%s%s", getenv("HOMEDRIVE") ? getenv("HOMEDRIVE") : "", getenv("HOMEPATH"));
    }
    pc_path_slashes(home);
#endif
    return home;
}

const char *pc_config_dir(void)
{
    static char dir[2048];
    if (dir[0]) return dir;
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) snprintf(dir, sizeof(dir), "%s/prettysuite", xdg);
    else pc_path_join(dir, sizeof(dir), pc_home_dir(), ".config/prettysuite");
    return dir;
}

const char *pc_data_dir(void)
{
    static char dir[2048];
    if (dir[0]) return dir;
    const char *xdg = getenv("XDG_DATA_HOME");
    if (xdg && xdg[0]) snprintf(dir, sizeof(dir), "%s/prettysuite", xdg);
    else pc_path_join(dir, sizeof(dir), pc_home_dir(), ".local/share/prettysuite");
    return dir;
}

/* ------------------------------------------------------------------ */
/* Files and directories                                               */
/* ------------------------------------------------------------------ */

int pc_file_exists(const char *path)
{
    struct stat st;
    return path && stat(path, &st) == 0;
}

int pc_dir_exists(const char *path)
{
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int pc_is_file(const char *path)
{
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

int pc_is_dir(const char *path) { return pc_dir_exists(path); }

long pc_file_size(const char *path)
{
    struct stat st;
    if (!path || stat(path, &st) != 0) return -1;
    return (long)st.st_size;
}

long long pc_file_mtime(const char *path)
{
    struct stat st;
    if (!path || stat(path, &st) != 0) return 0;
    return (long long)st.st_mtime;
}

static char *pc_mkdir_scan_start(char *p)
{
#if PC_WINDOWS
    if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) &&
        p[1] == ':' && (p[2] == '/' || p[2] == '\\'))
        return p + 3;
#endif
    return p + 1;
}

int pc_mkdir_p(const char *path)
{
    if (!path || !path[0]) return -1;
    char tmp[4096];
    if (snprintf(tmp, sizeof(tmp), "%s", path) >= (int)sizeof(tmp)) return -1;
    pc_path_slashes(tmp);
    size_t n = strlen(tmp);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = '\0';
    if (n == 0) return 0;
    for (char *p = pc_mkdir_scan_start(tmp); *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (tmp[0] && !pc_path_is_root(tmp) && mkdir(tmp, 0755) != 0 && errno != EEXIST)
            return -1;
        if (!pc_path_is_root(tmp) && !pc_dir_exists(tmp)) return -1;
        *p = '/';
    }
    if (!pc_path_is_root(tmp) && mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
    return pc_dir_exists(tmp) ? 0 : -1;
}

int pc_remove_file(const char *path)
{
    return path ? unlink(path) : -1;
}

int pc_rename_file(const char *from, const char *to)
{
    return (from && to) ? rename(from, to) : -1;
}

unsigned char *pc_read_file(const char *path, size_t max_bytes, size_t *out_len,
                            char *err, size_t errcap)
{
    if (out_len) *out_len = 0;
    if (!path || !path[0]) { seterr(err, errcap, "no file path given"); return NULL; }
    size_t cap = max_bytes ? max_bytes : 256u * 1024u * 1024u;
    FILE *f = fopen(path, "rb");
    if (!f) {
        seterr(err, errcap, "cannot open %s: %s", path, strerror(errno));
        return NULL;
    }
    struct stat st;
    long long fsize = -1;
    if (fstat(fileno(f), &st) == 0 && S_ISREG(st.st_mode)) fsize = (long long)st.st_size;
    if (fsize >= 0 && (unsigned long long)fsize > cap) {
        fclose(f);
        seterr(err, errcap, "%s is too large (limit %llu bytes)", path,
               (unsigned long long)cap);
        return NULL;
    }
    size_t alloc = fsize > 0 ? (size_t)fsize + 1u : 4096u;
    if (alloc > cap + 1u) alloc = cap + 1u;
    unsigned char *data = (unsigned char *)malloc(alloc);
    if (!data) { fclose(f); seterr(err, errcap, "out of memory reading %s", path); return NULL; }
    size_t len = 0;
    for (;;) {
        if (len + 1u >= alloc) {
            if (len >= cap) {
                free(data);
                fclose(f);
                seterr(err, errcap, "%s exceeds the read limit (%llu bytes)", path,
                       (unsigned long long)cap);
                return NULL;
            }
            size_t na = alloc * 2u;
            if (na > cap + 1u) na = cap + 1u;
            unsigned char *nd = (unsigned char *)realloc(data, na);
            if (!nd) {
                free(data);
                fclose(f);
                seterr(err, errcap, "out of memory reading %s", path);
                return NULL;
            }
            data = nd;
            alloc = na;
        }
        size_t got = fread(data + len, 1, alloc - 1u - len, f);
        len += got;
        if (got == 0) {
            if (ferror(f)) {
                free(data);
                fclose(f);
                seterr(err, errcap, "read failed for %s: %s", path, strerror(errno));
                return NULL;
            }
            break;
        }
    }
    fclose(f);
    data[len] = '\0';
    if (out_len) *out_len = len;
    return data;
}

char *pc_read_text(const char *path, size_t max_bytes, size_t *out_len,
                   char *err, size_t errcap)
{
    return (char *)pc_read_file(path, max_bytes, out_len, err, errcap);
}

int pc_write_file(const char *path, const void *data, size_t len, char *err, size_t errcap)
{
    if (!path || !path[0]) { seterr(err, errcap, "no file path given"); return -1; }
    FILE *f = fopen(path, "wb");
    if (!f) { seterr(err, errcap, "cannot write %s: %s", path, strerror(errno)); return -1; }
    if (len && fwrite(data, 1, len, f) != len) {
        seterr(err, errcap, "write failed for %s: %s", path, strerror(errno));
        fclose(f);
        return -1;
    }
    if (fclose(f) != 0) {
        seterr(err, errcap, "cannot finish writing %s: %s", path, strerror(errno));
        return -1;
    }
    return 0;
}

int pc_write_file_atomic(const char *path, const void *data, size_t len,
                         char *err, size_t errcap)
{
    if (!path || !path[0]) { seterr(err, errcap, "no file path given"); return -1; }
    char tmp[4096];
    if (snprintf(tmp, sizeof(tmp), "%s.prettysuite.tmp", path) >= (int)sizeof(tmp)) {
        seterr(err, errcap, "path is too long: %s", path);
        return -1;
    }
    if (pc_write_file(tmp, data, len, err, errcap) != 0) {
        unlink(tmp);
        return -1;
    }
    if (rename(tmp, path) != 0) {
        seterr(err, errcap, "cannot replace %s: %s", path, strerror(errno));
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Formatting                                                          */
/* ------------------------------------------------------------------ */

void pc_format_size(uint64_t bytes, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    static const char *units[] = { "B", "KB", "MB", "GB", "TB", "PB" };
    double v = (double)bytes;
    int u = 0;
    while (v >= 1024.0 && u < 5) { v /= 1024.0; u++; }
    if (u == 0) snprintf(out, cap, "%llu B", (unsigned long long)bytes);
    else if (v < 10.0) snprintf(out, cap, "%.2f %s", v, units[u]);
    else if (v < 100.0) snprintf(out, cap, "%.1f %s", v, units[u]);
    else snprintf(out, cap, "%.0f %s", v, units[u]);
}

void pc_format_count(uint64_t n, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    char rev[48];
    int rn = 0, digits = 0;
    if (n == 0) rev[rn++] = '0';
    while (n > 0 && rn < (int)sizeof(rev)) {
        if (digits > 0 && digits % 3 == 0) rev[rn++] = ',';
        rev[rn++] = (char)('0' + (n % 10u));
        n /= 10u;
        digits++;
    }
    size_t o = 0;
    while (rn > 0 && o + 1 < cap) out[o++] = rev[--rn];
    out[o] = '\0';
}

void pc_format_time(time_t t, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    struct tm tmv;
    struct tm *lt = localtime(&t);
    if (!lt) { snprintf(out, cap, "—"); return; }
    tmv = *lt;
    strftime(out, cap, "%Y-%m-%d %H:%M", &tmv);
}

void pc_format_duration(double seconds, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (seconds < 0.0) seconds = 0.0;
    if (seconds < 1.0) snprintf(out, cap, "%.0f ms", seconds * 1000.0);
    else if (seconds < 60.0) snprintf(out, cap, "%.2f s", seconds);
    else snprintf(out, cap, "%.0f min %.0f s", seconds / 60.0,
                  seconds - 60.0 * (double)(int)(seconds / 60.0));
}

double pc_now_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0.0;
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

int pc_parse_i64(const char *s, long long *out)
{
    if (!s || !s[0] || !out) return -1;
    char *end = NULL;
    errno = 0;
    long long v = strtoll(s, &end, 0);
    if (errno || end == s || (end && *end)) return -1;
    *out = v;
    return 0;
}

int pc_parse_double(const char *s, double *out)
{
    if (!s || !s[0] || !out) return -1;
    char *end = NULL;
    errno = 0;
    double v = strtod(s, &end);
    if (errno || end == s || (end && *end)) return -1;
    *out = v;
    return 0;
}

/* ------------------------------------------------------------------ */
/* UTF-8                                                               */
/* ------------------------------------------------------------------ */

uint32_t pc_utf8_decode(const char *s, size_t len, int *consumed)
{
    if (consumed) *consumed = 1;
    if (!s || len == 0) return 0xFFFDu;
    const unsigned char *p = (const unsigned char *)s;
    unsigned c = p[0];
    if (c < 0x80u) return c;
    if ((c & 0xE0u) == 0xC0u && len >= 2u && (p[1] & 0xC0u) == 0x80u) {
        if (consumed) *consumed = 2;
        return ((uint32_t)(c & 0x1Fu) << 6) | (uint32_t)(p[1] & 0x3Fu);
    }
    if ((c & 0xF0u) == 0xE0u && len >= 3u && (p[1] & 0xC0u) == 0x80u &&
        (p[2] & 0xC0u) == 0x80u) {
        if (consumed) *consumed = 3;
        return ((uint32_t)(c & 0x0Fu) << 12) | ((uint32_t)(p[1] & 0x3Fu) << 6) |
               (uint32_t)(p[2] & 0x3Fu);
    }
    if ((c & 0xF8u) == 0xF0u && len >= 4u && (p[1] & 0xC0u) == 0x80u &&
        (p[2] & 0xC0u) == 0x80u && (p[3] & 0xC0u) == 0x80u) {
        if (consumed) *consumed = 4;
        return ((uint32_t)(c & 0x07u) << 18) | ((uint32_t)(p[1] & 0x3Fu) << 12) |
               ((uint32_t)(p[2] & 0x3Fu) << 6) | (uint32_t)(p[3] & 0x3Fu);
    }
    return 0xFFFDu;
}

int pc_utf8_encode(uint32_t cp, char out[4])
{
    if (!out) return 0;
    if (cp <= 0x7Fu) { out[0] = (char)cp; return 1; }
    if (cp <= 0x7FFu) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp <= 0xFFFFu) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    if (cp <= 0x10FFFFu) {
        out[0] = (char)(0xF0u | (cp >> 18));
        out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[3] = (char)(0x80u | (cp & 0x3Fu));
        return 4;
    }
    return 0;
}

int pc_utf8_chars(const char *s, size_t len)
{
    if (!s) return 0;
    int n = 0;
    for (size_t i = 0; i < len;) {
        int adv = 1;
        pc_utf8_decode(s + i, len - i, &adv);
        if (adv < 1) adv = 1;
        i += (size_t)adv;
        n++;
    }
    return n;
}

size_t pc_utf8_truncate(const char *s, size_t len, size_t max_bytes)
{
    if (!s || max_bytes == 0) return 0;
    if (len > max_bytes) len = max_bytes;
    /* Back up past continuation bytes so we never cut inside a sequence. */
    while (len > 0 && (((unsigned char)s[len]) & 0xC0u) == 0x80u) len--;
    return len;
}

/* ------------------------------------------------------------------ */
/* Shared per-app recents and settings                                 */
/* ------------------------------------------------------------------ */

static int pc_pref_fail(char *err, size_t cap, const char *msg)
{
    if (err && cap) snprintf(err, cap, "%s", msg ? msg : "preference error");
    return -1;
}

static int pc_pref_app_ok(const char *app)
{
    if (!app || !app[0] || strlen(app) > 63) return 0;
    if (!strcmp(app, ".") || !strcmp(app, "..")) return 0;
    for (const unsigned char *p = (const unsigned char *)app; *p; p++) {
        if (!(isalnum(*p) || *p == '.' || *p == '_' || *p == '-')) return 0;
    }
    return 1;
}

static int pc_pref_key_ok(const char *key)
{
    if (!key || !key[0] || strlen(key) > 63) return 0;
    for (const unsigned char *p = (const unsigned char *)key; *p; p++) {
        if (!(isalnum(*p) || *p == '.' || *p == '_' || *p == '-')) return 0;
    }
    return 1;
}

static void pc_pref_append_encoded(PcBuf *b, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '%' || *p == '\n' || *p == '\r') {
            char e[3] = { '%', hex[*p >> 4], hex[*p & 15] };
            pc_buf_append(b, e, 3);
        } else {
            pc_buf_appendc(b, (char)*p);
        }
    }
}

static char *pc_pref_decode(const char *s, size_t len)
{
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '%') {
            if (i + 2 >= len) { free(out); return NULL; }
            int hi = -1, lo = -1;
            unsigned char a = (unsigned char)s[i + 1], b = (unsigned char)s[i + 2];
            if (a >= '0' && a <= '9') hi = a - '0'; else if (a >= 'A' && a <= 'F') hi = a - 'A' + 10;
            if (b >= '0' && b <= '9') lo = b - '0'; else if (b >= 'A' && b <= 'F') lo = b - 'A' + 10;
            if (hi < 0 || lo < 0) { free(out); return NULL; }
            c = (unsigned char)((hi << 4) | lo);
            if (c == 0) { free(out); return NULL; }
            i += 2;
        }
        out[o++] = (char)c;
    }
    out[o] = '\0';
    return out;
}

void pc_recent_init(PcRecentList *list)
{
    if (list) memset(list, 0, sizeof(*list));
}

void pc_recent_free(PcRecentList *list)
{
    if (!list) return;
    for (int i = 0; i < list->count; i++) free(list->paths[i]);
    memset(list, 0, sizeof(*list));
}

static int pc_recent_path(const char *app, char *out, size_t cap, char *err, size_t errcap)
{
    if (!pc_pref_app_ok(app)) return pc_pref_fail(err, errcap, "invalid app name");
    char dir[2048];
    if (pc_path_join(dir, sizeof(dir), pc_data_dir(), app) != 0 ||
        pc_path_join(out, cap, dir, "recent.txt") != 0)
        return pc_pref_fail(err, errcap, "recent path is too long");
    return 0;
}

int pc_recent_load(PcRecentList *list, const char *app, char *err, size_t errcap)
{
    if (!list) return pc_pref_fail(err, errcap, "missing recent list");
    char path[4096];
    if (pc_recent_path(app, path, sizeof(path), err, errcap) != 0) return -1;
    if (!pc_file_exists(path)) { pc_recent_free(list); return 0; }
    size_t len = 0;
    char rerr[128] = "";
    char *data = pc_read_text(path, 1048576, &len, rerr, sizeof(rerr));
    if (!data) return pc_pref_fail(err, errcap, rerr[0] ? rerr : "cannot read recent list");
    PcRecentList tmp;
    pc_recent_init(&tmp);
    size_t pos = 0;
    while (pos < len) {
        size_t end = pos;
        while (end < len && data[end] != '\n') end++;
        size_t ll = end - pos;
        if (ll && data[pos + ll - 1] == '\r') ll--;
        if (ll) {
            char *decoded = pc_pref_decode(data + pos, ll);
            if (!decoded) {
                pc_recent_free(&tmp);
                free(data);
                return pc_pref_fail(err, errcap, "malformed recent-list entry");
            }
            int dup = 0;
            for (int i = 0; i < tmp.count; i++)
                if (!strcmp(tmp.paths[i], decoded)) { dup = 1; break; }
            if (dup || tmp.count >= PC_RECENT_MAX) free(decoded);
            else tmp.paths[tmp.count++] = decoded;
        }
        pos = end < len ? end + 1 : end;
    }
    free(data);
    pc_recent_free(list);
    *list = tmp;
    return 0;
}

int pc_recent_save(const PcRecentList *list, const char *app, char *err, size_t errcap)
{
    if (!list) return pc_pref_fail(err, errcap, "missing recent list");
    char path[4096], dir[2048];
    if (pc_recent_path(app, path, sizeof(path), err, errcap) != 0) return -1;
    if (pc_path_join(dir, sizeof(dir), pc_data_dir(), app) != 0)
        return pc_pref_fail(err, errcap, "recent directory path is too long");
    PcBuf b;
    pc_buf_init(&b);
    for (int i = 0; i < list->count; i++) {
        pc_pref_append_encoded(&b, list->paths[i]);
        pc_buf_appendc(&b, '\n');
    }
    int rc = 0;
    if (pc_mkdir_p(dir) != 0) rc = pc_pref_fail(err, errcap, "cannot create recent directory");
    else if (pc_write_file_atomic(path, b.s ? b.s : "", b.len, err, errcap) != 0) rc = -1;
    pc_buf_free(&b);
    return rc;
}

int pc_recent_add(PcRecentList *list, const char *app, const char *path, char *err, size_t errcap)
{
    if (!list || !path || !path[0]) return pc_pref_fail(err, errcap, "missing recent path");
    for (int i = 0; i < list->count; i++) {
        if (!strcmp(list->paths[i], path)) {
            free(list->paths[i]);
            if (i + 1 < list->count)
                memmove(&list->paths[i], &list->paths[i + 1], sizeof(char *) * (size_t)(list->count - i - 1));
            list->count--;
            break;
        }
    }
    if (list->count >= PC_RECENT_MAX) free(list->paths[--list->count]);
    memmove(&list->paths[1], &list->paths[0], sizeof(char *) * (size_t)list->count);
    list->paths[0] = pc_strdup(path);
    if (!list->paths[0]) return pc_pref_fail(err, errcap, "out of memory");
    list->count++;
    return pc_recent_save(list, app, err, errcap);
}

int pc_recent_remove(PcRecentList *list, const char *app, const char *path, char *err, size_t errcap)
{
    if (!list || !path) return pc_pref_fail(err, errcap, "missing recent path");
    for (int i = 0; i < list->count; i++) {
        if (!strcmp(list->paths[i], path)) {
            free(list->paths[i]);
            if (i + 1 < list->count)
                memmove(&list->paths[i], &list->paths[i + 1], sizeof(char *) * (size_t)(list->count - i - 1));
            list->count--;
            return pc_recent_save(list, app, err, errcap);
        }
    }
    return 0;
}

int pc_recent_clear(PcRecentList *list, const char *app, char *err, size_t errcap)
{
    if (!list) return pc_pref_fail(err, errcap, "missing recent list");
    for (int i = 0; i < list->count; i++) free(list->paths[i]);
    list->count = 0;
    return pc_recent_save(list, app, err, errcap);
}

void pc_settings_init(PcSettings *settings)
{
    if (settings) memset(settings, 0, sizeof(*settings));
}

void pc_settings_free(PcSettings *settings)
{
    if (!settings) return;
    for (int i = 0; i < settings->count; i++) {
        free(settings->keys[i]);
        free(settings->values[i]);
    }
    memset(settings, 0, sizeof(*settings));
}

const char *pc_settings_get(const PcSettings *settings, const char *key)
{
    if (!settings || !key) return NULL;
    for (int i = 0; i < settings->count; i++)
        if (!strcmp(settings->keys[i], key)) return settings->values[i];
    return NULL;
}

int pc_settings_set(PcSettings *settings, const char *key, const char *value)
{
    if (!settings || !pc_pref_key_ok(key) || !value) return -1;
    for (int i = 0; i < settings->count; i++) {
        if (!strcmp(settings->keys[i], key)) {
            char *v = pc_strdup(value);
            if (!v) return -1;
            free(settings->values[i]);
            settings->values[i] = v;
            return 0;
        }
    }
    if (settings->count >= PC_SETTINGS_MAX) return -1;
    char *k = pc_strdup(key), *v = pc_strdup(value);
    if (!k || !v) { free(k); free(v); return -1; }
    int i = settings->count++;
    settings->keys[i] = k;
    settings->values[i] = v;
    return 0;
}

static int pc_settings_path(const char *app, char *out, size_t cap, char *err, size_t errcap)
{
    if (!pc_pref_app_ok(app)) return pc_pref_fail(err, errcap, "invalid app name");
    char dir[2048];
    if (pc_path_join(dir, sizeof(dir), pc_config_dir(), app) != 0 ||
        pc_path_join(out, cap, dir, "settings.conf") != 0)
        return pc_pref_fail(err, errcap, "settings path is too long");
    return 0;
}

int pc_settings_load(PcSettings *settings, const char *app, char *err, size_t errcap)
{
    if (!settings) return pc_pref_fail(err, errcap, "missing settings");
    char path[4096];
    if (pc_settings_path(app, path, sizeof(path), err, errcap) != 0) return -1;
    if (!pc_file_exists(path)) { pc_settings_free(settings); return 0; }
    size_t len = 0;
    char rerr[128] = "";
    char *data = pc_read_text(path, 4194304, &len, rerr, sizeof(rerr));
    if (!data) return pc_pref_fail(err, errcap, rerr[0] ? rerr : "cannot read settings");
    PcSettings tmp;
    pc_settings_init(&tmp);
    size_t pos = 0;
    while (pos < len) {
        size_t end = pos;
        while (end < len && data[end] != '\n') end++;
        size_t ll = end - pos;
        if (ll && data[pos + ll - 1] == '\r') ll--;
        if (ll) {
            const char *eq = memchr(data + pos, '=', ll);
            if (!eq) {
                pc_settings_free(&tmp); free(data);
                return pc_pref_fail(err, errcap, "malformed settings line (missing '=')");
            }
            size_t kl = (size_t)(eq - (data + pos));
            char *k = pc_pref_decode(data + pos, kl);
            char *v = pc_pref_decode(eq + 1, ll - kl - 1);
            if (!k || !v || pc_settings_set(&tmp, k, v) != 0) {
                free(k); free(v); pc_settings_free(&tmp); free(data);
                return pc_pref_fail(err, errcap, "invalid settings entry");
            }
            free(k); free(v);
        }
        pos = end < len ? end + 1 : end;
    }
    free(data);
    pc_settings_free(settings);
    *settings = tmp;
    return 0;
}

int pc_settings_save(const PcSettings *settings, const char *app, char *err, size_t errcap)
{
    if (!settings) return pc_pref_fail(err, errcap, "missing settings");
    char path[4096], dir[2048];
    if (pc_settings_path(app, path, sizeof(path), err, errcap) != 0) return -1;
    for (int i = 0; i < settings->count; i++)
        if (!pc_pref_key_ok(settings->keys[i]))
            return pc_pref_fail(err, errcap, "invalid setting key");
    if (pc_path_join(dir, sizeof(dir), pc_config_dir(), app) != 0)
        return pc_pref_fail(err, errcap, "settings directory path is too long");
    PcBuf b;
    pc_buf_init(&b);
    for (int i = 0; i < settings->count; i++) {
        pc_buf_append(&b, settings->keys[i], strlen(settings->keys[i]));
        pc_buf_appendc(&b, '=');
        pc_pref_append_encoded(&b, settings->values[i]);
        pc_buf_appendc(&b, '\n');
    }
    int rc = 0;
    if (pc_mkdir_p(dir) != 0) rc = pc_pref_fail(err, errcap, "cannot create settings directory");
    else if (pc_write_file_atomic(path, b.s ? b.s : "", b.len, err, errcap) != 0) rc = -1;
    pc_buf_free(&b);
    return rc;
}
