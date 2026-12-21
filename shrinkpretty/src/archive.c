/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* archive.c - from-scratch archive engine for shrinkpretty.
 *
 * Supports reading ZIP (store/deflate), TAR, TAR.GZ and single-file gzip, and
 * writing ZIP (deflate), TAR and TAR.GZ. DEFLATE and CRC-32 live in
 * deflate.c. Only libc is used here; no libarchive, minizip or zlib.
 */
#define _GNU_SOURCE
#include "archive.h"
#include "deflate.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#if defined(__ANDOC_WINDOWS__)
#define SHRINKPRETTY_WINDOWS_PATHS 1
#else
#define SHRINKPRETTY_WINDOWS_PATHS 0
#endif

/* Filesystem paths in archive headers and log lines use forward slashes. On
 * native Windows callers may pass C:\... paths; normalise them before using
 * them for file operations or building child paths. */
static void normalize_fs_path(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return;
    if (!in) { out[0] = '\0'; return; }
    snprintf(out, cap, "%s", in);
#if SHRINKPRETTY_WINDOWS_PATHS
    for (char *p = out; *p; p++) if (*p == '\\') *p = '/';
#else
    (void)in;
#endif
}

/* ------------------------------------------------------------------ */
/* Small byte buffer                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
    uint8_t *data;
    size_t len, cap;
    int failed;
} Buf;

static int buf_reserve(Buf *b, size_t extra) {
    if (b->failed) return -1;
    if (extra > SIZE_MAX - b->len) { b->failed = 1; return -1; }
    size_t need = b->len + extra;
    if (need <= b->cap) return 0;
    size_t cap = b->cap ? b->cap : 4096;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) { cap = need; break; }
        cap *= 2;
    }
    uint8_t *p = (uint8_t *)realloc(b->data, cap);
    if (!p) { b->failed = 1; return -1; }
    b->data = p;
    b->cap = cap;
    return 0;
}

static int buf_put(Buf *b, const void *p, size_t n) {
    if (n == 0) return b->failed ? -1 : 0;
    if (buf_reserve(b, n) != 0) return -1;
    memcpy(b->data + b->len, p, n);
    b->len += n;
    return 0;
}

static int buf_u8(Buf *b, uint8_t v) { return buf_put(b, &v, 1); }

static int buf_u16(Buf *b, uint16_t v) {
    uint8_t p[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
    return buf_put(b, p, 2);
}

static int buf_u32(Buf *b, uint32_t v) {
    uint8_t p[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    return buf_put(b, p, 4);
}

static int buf_pad(Buf *b, size_t align) {
    size_t rem = b->len % align;
    if (rem == 0) return b->failed ? -1 : 0;
    size_t n = align - rem;
    static const uint8_t zero[512] = { 0 };
    while (n > 0) {
        size_t k = n > sizeof(zero) ? sizeof(zero) : n;
        if (buf_put(b, zero, k) != 0) return -1;
        n -= k;
    }
    return 0;
}

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const uint8_t *p) {
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static void seterr(char *err, size_t cap, const char *fmt, ...) {
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static char *xstrdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1u;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static char *xstrndup(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1u);
    if (!p) return NULL;
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

/* ------------------------------------------------------------------ */
/* Result log and public formatting helpers                            */
/* ------------------------------------------------------------------ */

void archive_result_init(ArchiveResult *res) {
    if (res) memset(res, 0, sizeof(*res));
}

void archive_result_reset(ArchiveResult *res) {
    if (!res) return;
    free(res->log);
    memset(res, 0, sizeof(*res));
}

void archive_result_free(ArchiveResult *res) {
    archive_result_reset(res);
}

static void res_vlog(ArchiveResult *r, int detail, const char *fmt, va_list ap) {
    if (!r) return;
    enum { HARD_MAX = 2 * 1024 * 1024, DETAIL_MAX = 1024 * 1024 };
    if (detail && r->log_len >= DETAIL_MAX) return;
    char tmp[1024];
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    if (n <= 0) return;
    size_t add = (size_t)n;
    if (add >= sizeof(tmp)) add = sizeof(tmp) - 1u;
    if (r->log_len + add + 1u > HARD_MAX) return;
    if (r->log_len + add + 2u > r->log_cap) {
        size_t cap = r->log_cap ? r->log_cap : 4096;
        while (cap < r->log_len + add + 2u) {
            if (cap > SIZE_MAX / 2) { cap = r->log_len + add + 2u; break; }
            cap *= 2;
        }
        if (cap > HARD_MAX) cap = HARD_MAX;
        char *p = (char *)realloc(r->log, cap);
        if (!p) return;
        r->log = p;
        r->log_cap = cap;
    }
    memcpy(r->log + r->log_len, tmp, add);
    r->log_len += add;
    r->log[r->log_len++] = '\n';
    r->log[r->log_len] = '\0';
}

static void res_log(ArchiveResult *r, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    res_vlog(r, 0, fmt, ap);
    va_end(ap);
}

static void res_log_detail(ArchiveResult *r, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    res_vlog(r, 1, fmt, ap);
    va_end(ap);
}

const char *archive_kind_name(ArchiveKind kind) {
    switch (kind) {
    case ARCHIVE_ZIP: return "ZIP";
    case ARCHIVE_TAR: return "TAR";
    case ARCHIVE_TGZ: return "TAR.GZ";
    case ARCHIVE_GZIP: return "GZIP";
    default: return "Archive";
    }
}

const char *archive_entry_type_name(ArchiveEntryType type) {
    switch (type) {
    case ARC_FILE: return "File";
    case ARC_DIR: return "Folder";
    case ARC_SYMLINK: return "Symbolic link";
    case ARC_LINK: return "Hard link";
    default: return "Special file";
    }
}

void archive_fmt_size(uint64_t bytes, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    if (bytes < 1024u) snprintf(buf, cap, "%llu B", (unsigned long long)bytes);
    else if (bytes < 1024u * 1024u) snprintf(buf, cap, "%.1f KB", (double)bytes / 1024.0);
    else if (bytes < 1024u * 1024u * 1024u)
        snprintf(buf, cap, "%.1f MB", (double)bytes / (1024.0 * 1024.0));
    else snprintf(buf, cap, "%.2f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
}

void archive_fmt_time(uint64_t t, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    if (t == 0) { snprintf(buf, cap, "\xE2\x80\x94"); return; }
    time_t tt = (time_t)t;
    struct tm tmv;
    if (!localtime_r(&tt, &tmv)) { snprintf(buf, cap, "\xE2\x80\x94"); return; }
    snprintf(buf, cap, "%04d-%02d-%02d %02d:%02d", tmv.tm_year + 1900, tmv.tm_mon + 1,
             tmv.tm_mday, tmv.tm_hour, tmv.tm_min);
}

/* ------------------------------------------------------------------ */
/* Text / path sanitisation                                            */
/* ------------------------------------------------------------------ */

/* CP437 bytes 0x80..0xFF as Unicode code points. */
static const uint16_t cp437_high[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7,
    0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
    0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9,
    0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192,
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA,
    0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556,
    0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F,
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B,
    0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
    0x03B1, 0x00DF, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4,
    0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,
    0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248,
    0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0
};

static int utf8_emit(Buf *out, uint32_t cp) {
    uint8_t b[4];
    size_t n;
    if (cp < 0x80) { b[0] = (uint8_t)cp; n = 1; }
    else if (cp < 0x800) {
        b[0] = (uint8_t)(0xC0 | (cp >> 6));
        b[1] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        b[0] = (uint8_t)(0xE0 | (cp >> 12));
        b[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        b[0] = (uint8_t)(0xF0 | (cp >> 18));
        b[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
        b[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        b[3] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 4;
    }
    return buf_put(out, b, n);
}

/* Decode one UTF-8 sequence; returns bytes consumed or 0 if invalid. */
static int utf8_decode_one(const uint8_t *s, size_t n, uint32_t *cp) {
    if (n == 0) return 0;
    unsigned char c = s[0];
    if (c < 0x80) { *cp = c; return 1; }
    if ((c & 0xE0) == 0xC0) {
        if (n < 2 || (s[1] & 0xC0) != 0x80) return 0;
        uint32_t v = ((uint32_t)(c & 0x1F) << 6) | (s[1] & 0x3F);
        if (v < 0x80) return 0;
        *cp = v;
        return 2;
    }
    if ((c & 0xF0) == 0xE0) {
        if (n < 3 || (s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80) return 0;
        uint32_t v = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) |
                     (s[2] & 0x3F);
        if (v < 0x800 || (v >= 0xD800 && v <= 0xDFFF)) return 0;
        *cp = v;
        return 3;
    }
    if ((c & 0xF8) == 0xF0) {
        if (n < 4 || (s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80 ||
            (s[3] & 0xC0) != 0x80)
            return 0;
        uint32_t v = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) |
                     ((uint32_t)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        if (v < 0x10000 || v > 0x10FFFF) return 0;
        *cp = v;
        return 4;
    }
    return 0;
}

/* Produce sanitised UTF-8 from raw bytes (CP437 or UTF-8). */
static int mask_to_utf8(Buf *out, const uint8_t *s, size_t n, int cp437) {
    size_t i = 0;
    while (i < n) {
        uint32_t cp;
        if (cp437) {
            unsigned char c = s[i++];
            if (c == 0) continue;
            if (c < 0x20 || c == 0x7F) cp = '?';
            else if (c < 0x80) cp = c;
            else cp = cp437_high[c - 0x80];
        } else {
            int used = utf8_decode_one(s + i, n - i, &cp);
            if (used == 0) {
                i++;
                cp = '?';
            } else {
                i += (size_t)used;
            }
            if (cp < 0x20 || cp == 0x7F) cp = '?';
        }
        if (utf8_emit(out, cp) != 0) return -1;
    }
    return 0;
}

/* Turn a raw archive name into a clean display path. Marks paths that must
 * not be extracted (absolute, drive-prefixed or containing ".."). */
static char *clean_entry_name(const uint8_t *raw, size_t raw_len, int cp437,
                              int *unsafe_out, int *trailing_dir) {
    Buf tmp;
    memset(&tmp, 0, sizeof(tmp));
    *unsafe_out = 0;
    *trailing_dir = 0;
    if (raw_len > 65535u) raw_len = 65535u;
    if (mask_to_utf8(&tmp, raw, raw_len, cp437) != 0 || buf_u8(&tmp, 0) != 0) {
        free(tmp.data);
        return NULL;
    }
    tmp.len--;
    char *u = (char *)tmp.data;
    size_t ulen = tmp.len;
    if (ulen > 0 && u[ulen - 1] == '/') *trailing_dir = 1;

    Buf out;
    memset(&out, 0, sizeof(out));
    if (ulen > 0 && u[0] == '/') *unsafe_out = 1;
    size_t i = 0;
    int comps = 0;
    while (i < ulen) {
        while (i < ulen && (u[i] == '/' || u[i] == '\\')) i++;
        size_t start = i;
        while (i < ulen && u[i] != '/' && u[i] != '\\') i++;
        size_t clen = i - start;
        if (clen == 0) continue;
        if (clen == 1 && u[start] == '.') continue;
        if (clen == 2 && u[start] == '.' && u[start + 1] == '.') {
            *unsafe_out = 1;
            continue;
        }
        if (comps == 0 && clen >= 2 && isalpha((unsigned char)u[start]) &&
            u[start + 1] == ':')
            *unsafe_out = 1;
        if (comps > 0 && buf_u8(&out, '/') != 0) { free(u); free(out.data); return NULL; }
        if (buf_put(&out, u + start, clen) != 0) { free(u); free(out.data); return NULL; }
        comps++;
    }
    free(u);
    if (buf_u8(&out, 0) != 0) { free(out.data); return NULL; }
    out.len--;
    if (out.len == 0) { free(out.data); return xstrdup(""); }
    return (char *)out.data;
}

static char *clean_plain_name(const char *s, int *unsafe_out) {
    int trail = 0;
    char *r = clean_entry_name((const uint8_t *)s, strlen(s), 0, unsafe_out, &trail);
    return r;
}

/* ------------------------------------------------------------------ */
/* Filesystem helpers                                                  */
/* ------------------------------------------------------------------ */

static int join_path(char *out, size_t cap, const char *base, const char *rel) {
    if (!out || cap == 0) return -1;
    size_t bl = strlen(base);
    size_t rl = strlen(rel);
    if (bl == 0) {
        if (rl + 1u > cap) return -1;
        memcpy(out, rel, rl + 1u);
        return 0;
    }
    size_t need = bl + rl + 2u;
    if (need > cap) return -1;
    memcpy(out, base, bl);
    if (out[bl - 1] != '/') out[bl++] = '/';
    memcpy(out + bl, rel, rl + 1u);
    return 0;
}

/* Create all leading directories of path (the path itself is not required to
 * be a directory). Returns 0 if every component exists as a directory. */
/* Where to start scanning path components when creating directories.  On
 * Windows a drive root such as F:/ already exists and must not be mkdir'd
 * (mkdir("F:") is not the drive root). */
static char *mkdir_scan_start(char *path) {
#if SHRINKPRETTY_WINDOWS_PATHS
    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        path[1] == ':' && (path[2] == '/' || path[2] == '\\'))
        return path + 3;
#endif
    return path + 1;
}

static int mkdir_parents(const char *path) {
    char tmp[4096];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof(tmp)) return -1;
    memcpy(tmp, path, n + 1u);
    char *slash = strrchr(tmp, '/');
    if (!slash) return 0;
    if (slash == tmp) return 0;
    *slash = '\0';
#if SHRINKPRETTY_WINDOWS_PATHS
    if (tmp[0] && tmp[1] == ':' && (tmp[2] == '\0' || (tmp[2] == '/' && tmp[3] == '\0')))
        return 0;
#endif
    for (char *p = mkdir_scan_start(tmp); *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
        struct stat st;
        if (stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
        *p = '/';
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
    {
        struct stat st;
        if (stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
    }
    return 0;
}

/* mkdir -p for directory names (including the final component). */
static int mkdir_p(const char *path) {
    if (!path || !path[0]) return -1;
    char tmp[4096];
    size_t n = strlen(path);
    if (n >= sizeof(tmp)) return -1;
    memcpy(tmp, path, n + 1u);
    if (tmp[n - 1] == '/') tmp[n - 1] = '\0';
    for (char *p = mkdir_scan_start(tmp); *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
        struct stat st;
        if (stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
        *p = '/';
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
    {
        struct stat st;
        if (stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
    }
    return 0;
}

static int read_file_all(const char *path, size_t max, uint8_t **out, size_t *out_len,
                         char *err, size_t errcap) {
    *out = NULL;
    *out_len = 0;
    FILE *f = fopen(path, "rb");
    if (!f) {
        seterr(err, errcap, "cannot open %s: %s", path, strerror(errno));
        return -1;
    }
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode)) {
        fclose(f);
        seterr(err, errcap, "%s is not a regular file", path);
        return -1;
    }
    if (st.st_size < 0 || (uint64_t)st.st_size > max) {
        fclose(f);
        seterr(err, errcap, "%s is too large (limit %s)", path,
               "512 MB");
        return -1;
    }
    size_t size = (size_t)st.st_size;
    uint8_t *buf = (uint8_t *)malloc(size ? size : 1);
    if (!buf) {
        fclose(f);
        seterr(err, errcap, "out of memory reading %s", path);
        return -1;
    }
    size_t got = 0;
    while (got < size) {
        size_t r = fread(buf + got, 1, size - got, f);
        if (r == 0) break;
        got += r;
    }
    int bad = ferror(f) != 0;
    fclose(f);
    if (got != size || bad) {
        free(buf);
        seterr(err, errcap, "could not read all of %s", path);
        return -1;
    }
    *out = buf;
    *out_len = size;
    return 0;
}

static int write_all_fd(int fd, const uint8_t *data, size_t len) {
    size_t at = 0;
    while (at < len) {
        ssize_t w = write(fd, data + at, len - at);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (w == 0) return -1;
        at += (size_t)w;
    }
    return 0;
}

/* Write data to out_path through a sibling temp file and rename. */
static int write_file_atomic(const char *out_path, const uint8_t *data, size_t len,
                             char *err, size_t errcap) {
    size_t pl = strlen(out_path);
    if (pl == 0 || pl + 32u >= 4096u) {
        seterr(err, errcap, "invalid output path");
        return -1;
    }
    char tmp[4096];
    snprintf(tmp, sizeof(tmp), "%s.shrinkpretty.tmp", out_path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        seterr(err, errcap, "cannot create %s: %s", out_path, strerror(errno));
        return -1;
    }
    if (write_all_fd(fd, data, len) != 0) {
        int e = errno;
        close(fd);
        unlink(tmp);
        seterr(err, errcap, "cannot write %s: %s", out_path, strerror(e));
        return -1;
    }
    if (close(fd) != 0) {
        int e = errno;
        unlink(tmp);
        seterr(err, errcap, "cannot finish %s: %s", out_path, strerror(e));
        return -1;
    }
    if (rename(tmp, out_path) != 0) {
        int e = errno;
        unlink(tmp);
        seterr(err, errcap, "cannot replace %s: %s", out_path, strerror(e));
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Archive entry helpers                                               */
/* ------------------------------------------------------------------ */

static ArchiveEntry *arc_add_entry(Archive *arc) {
    ArchiveEntry *ne = (ArchiveEntry *)realloc(arc->entries,
                                               (arc->nentries + 1u) * sizeof(ArchiveEntry));
    if (!ne) return NULL;
    arc->entries = ne;
    ArchiveEntry *e = &arc->entries[arc->nentries++];
    memset(e, 0, sizeof(*e));
    return e;
}

static void arc_free_entries(Archive *arc) {
    if (arc->entries) {
        for (size_t i = 0; i < arc->nentries; i++) free(arc->entries[i].name);
        free(arc->entries);
    }
    arc->entries = NULL;
    arc->nentries = 0;
}

static int entry_name_cmp(const void *pa, const void *pb) {
    const ArchiveEntry *a = (const ArchiveEntry *)pa;
    const ArchiveEntry *b = (const ArchiveEntry *)pb;
    const unsigned char *x = (const unsigned char *)a->name;
    const unsigned char *y = (const unsigned char *)b->name;
    for (;;) {
        int cx = x ? tolower(*x) : 0;
        int cy = y ? tolower(*y) : 0;
        if (cx != cy) return cx - cy;
        if (cx == 0) break;
        x++;
        y++;
    }
    return strcmp(a->name, b->name);
}

static void archive_sort_and_stats(Archive *arc) {
    if (arc->nentries > 1)
        qsort(arc->entries, arc->nentries, sizeof(ArchiveEntry), entry_name_cmp);
    arc->total_size = arc->total_packed = 0;
    arc->nfiles = arc->ndirs = arc->nlinks = arc->nunsupported = 0;
    for (size_t i = 0; i < arc->nentries; i++) {
        ArchiveEntry *e = &arc->entries[i];
        if (e->type == ARC_FILE) {
            arc->nfiles++;
            arc->total_size += e->size;
            if (e->has_packed) arc->total_packed += e->packed;
        } else if (e->type == ARC_DIR) {
            arc->ndirs++;
        } else {
            arc->nlinks++;
        }
        if (e->unsupported) arc->nunsupported++;
    }
}

static void set_method_label(ArchiveEntry *e, const char *label) {
    snprintf(e->method_label, sizeof(e->method_label), "%s", label ? label : "");
}

static const char *zip_method_label(uint16_t method) {
    switch (method) {
    case 0: return "Store";
    case 8: return "Deflate";
    case 9: return "Deflate64";
    case 12: return "BZip2";
    case 14: return "LZMA";
    case 20: return "Zstd";
    case 93: return "Zstd";
    case 99: return "AES";
    default: return "Other";
    }
}

static uint64_t dos_to_unix(uint16_t date, uint16_t time) {
    struct tm tmv;
    memset(&tmv, 0, sizeof(tmv));
    int year = 1980 + ((date >> 9) & 0x7F);
    int mon = (date >> 5) & 0x0F;
    int day = date & 0x1F;
    int hour = (time >> 11) & 0x1F;
    int min = (time >> 5) & 0x3F;
    int sec = (int)(time & 0x1F) * 2;
    if (mon < 1 || mon > 12 || day < 1 || day > 31 || hour > 23 || min > 59 || sec > 60)
        return 0;
    tmv.tm_year = year - 1900;
    tmv.tm_mon = mon - 1;
    tmv.tm_mday = day;
    tmv.tm_hour = hour;
    tmv.tm_min = min;
    tmv.tm_sec = sec;
    tmv.tm_isdst = -1;
    time_t t = mktime(&tmv);
    return t > 0 ? (uint64_t)t : 0;
}

static void unix_to_dos(uint64_t mtime, uint16_t *date_out, uint16_t *time_out) {
    time_t t = mtime ? (time_t)mtime : time(NULL);
    struct tm tmv;
    if (!localtime_r(&t, &tmv)) {
        *date_out = (uint16_t)((0 << 9) | (1 << 5) | 1);
        *time_out = 0;
        return;
    }
    int year = tmv.tm_year + 1900;
    if (year < 1980) { year = 1980; tmv.tm_mon = 0; tmv.tm_mday = 1; tmv.tm_hour = 0; tmv.tm_min = 0; tmv.tm_sec = 0; }
    if (year > 2107) { year = 2107; tmv.tm_mon = 11; tmv.tm_mday = 31; tmv.tm_hour = 23; tmv.tm_min = 59; tmv.tm_sec = 58; }
    *date_out = (uint16_t)(((year - 1980) << 9) | ((tmv.tm_mon + 1) << 5) | tmv.tm_mday);
    *time_out = (uint16_t)((tmv.tm_hour << 11) | (tmv.tm_min << 5) | (tmv.tm_sec / 2));
}

static const char *path_basename(const char *path) {
    if (!path) return "";
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static double now_mono(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

/* ------------------------------------------------------------------ */
/* ZIP reader                                                          */
/* ------------------------------------------------------------------ */

#define ZIP_LOCAL_SIG 0x04034b50u
#define ZIP_CENTRAL_SIG 0x02014b50u
#define ZIP_EOCD_SIG 0x06054b50u
#define ZIP_EOCD64_SIG 0x06064b50u
#define ZIP_LOCATOR_SIG 0x07064b50u

static int parse_zip(Archive *arc, char *err, size_t errcap) {
    const uint8_t *b = arc->raw;
    size_t len = arc->raw_len;
    if (len < 22u) {
        seterr(err, errcap, "not a ZIP archive");
        return -1;
    }
    size_t search_min = len > 22u + 65535u ? len - (22u + 65535u) : 0;
    size_t eocd = SIZE_MAX;
    for (size_t i = len - 22u + 1u; i-- > search_min;) {
        if (rd32(b + i) == ZIP_EOCD_SIG) {
            uint16_t clen = rd16(b + i + 20);
            if (i + 22u + clen == len) { eocd = i; break; }
        }
    }
    if (eocd == SIZE_MAX) {
        seterr(err, errcap, "ZIP end-of-central-directory record not found");
        return -1;
    }
    uint16_t disk_no = rd16(b + eocd + 4);
    uint16_t cd_disk = rd16(b + eocd + 6);
    uint16_t entries_disk = rd16(b + eocd + 8);
    uint16_t entries16 = rd16(b + eocd + 10);
    uint32_t cd_size32 = rd32(b + eocd + 12);
    uint32_t cd_off32 = rd32(b + eocd + 16);
    uint64_t total_entries = entries16;
    uint64_t entries_disk_count = entries_disk;
    uint64_t cd_size = cd_size32;
    uint64_t cd_off = cd_off32;
    int is_zip64 = 0;
    int need_zip64 = (entries16 == 0xFFFFu || cd_size32 == 0xFFFFFFFFu ||
                      cd_off32 == 0xFFFFFFFFu || entries_disk == 0xFFFFu);
    if (need_zip64) {
        if (eocd < 20 || rd32(b + eocd - 20) != ZIP_LOCATOR_SIG) {
            seterr(err, errcap, "ZIP64 archive is missing its locator");
            return -1;
        }
        const uint8_t *loc = b + eocd - 20;
        uint32_t loc_disk = rd32(loc + 4);
        uint64_t eocd64_off = rd64(loc + 8);
        if (loc_disk != 0 || eocd64_off > len || len - eocd64_off < 56 ||
            rd32(b + eocd64_off) != ZIP_EOCD64_SIG) {
            seterr(err, errcap, "invalid ZIP64 end-of-central-directory record");
            return -1;
        }
        const uint8_t *e64 = b + eocd64_off;
        disk_no = (uint16_t)rd32(e64 + 16);
        cd_disk = (uint16_t)rd32(e64 + 20);
        entries_disk_count = rd64(e64 + 24);
        total_entries = rd64(e64 + 32);
        cd_size = rd64(e64 + 40);
        cd_off = rd64(e64 + 48);
        is_zip64 = 1;
    }
    if (disk_no != 0 || cd_disk != 0 || entries_disk_count != total_entries) {
        seterr(err, errcap, "multi-disk ZIP archives are not supported");
        return -1;
    }
    if (total_entries > 500000u) {
        seterr(err, errcap, "ZIP archive has too many entries");
        return -1;
    }
    if (cd_off > len || cd_size > len - cd_off) {
        seterr(err, errcap, "ZIP central directory is outside the file");
        return -1;
    }
    uint64_t p = cd_off;
    uint64_t cd_end = cd_off + cd_size;
    for (uint64_t ei = 0; ei < total_entries; ei++) {
        if (p + 46u > cd_end || p + 46u > len) {
            seterr(err, errcap, "truncated ZIP central directory");
            return -1;
        }
        const uint8_t *c = b + p;
        if (rd32(c) != ZIP_CENTRAL_SIG) {
            seterr(err, errcap, "bad ZIP central directory entry");
            return -1;
        }
        uint16_t version_made = rd16(c + 4);
        uint16_t flags = rd16(c + 8);
        uint16_t method = rd16(c + 10);
        uint16_t dmtime = rd16(c + 12);
        uint16_t dmdate = rd16(c + 14);
        uint32_t crc = rd32(c + 16);
        uint32_t csize32 = rd32(c + 20);
        uint32_t usize32 = rd32(c + 24);
        uint16_t nlen = rd16(c + 28);
        uint16_t elen = rd16(c + 30);
        uint16_t clen = rd16(c + 32);
        uint32_t disk_start = rd16(c + 34);
        uint32_t ext_attr = rd32(c + 38);
        uint32_t loff32 = rd32(c + 42);
        uint64_t extra_off = p + 46u + nlen;
        uint64_t next = extra_off + elen + clen;
        if (next > cd_end || next > len) {
            seterr(err, errcap, "truncated ZIP central directory entry");
            return -1;
        }
        const uint8_t *name_raw = c + 46;
        const uint8_t *extra = b + extra_off;
        int need_u = usize32 == 0xFFFFFFFFu;
        int need_c = csize32 == 0xFFFFFFFFu;
        int need_o = loff32 == 0xFFFFFFFFu;
        int need_d = disk_start == 0xFFFFu;
        uint64_t usize = usize32, csize = csize32, loff = loff32;
        uint64_t disk = disk_start;
        int got_u = !need_u, got_c = !need_c, got_o = !need_o, got_d = !need_d;
        const uint8_t *uname = NULL;
        size_t uname_len = 0;
        for (size_t ep = 0; ep + 4u <= elen;) {
            uint16_t id = rd16(extra + ep);
            uint16_t sz = rd16(extra + ep + 2);
            ep += 4u;
            if (ep + sz > elen) break;
            if (id == 0x0001u) {
                size_t q = ep, qend = ep + sz;
                if (need_u && !got_u) {
                    if (q + 8u > qend) break;
                    usize = rd64(extra + q); q += 8u; got_u = 1;
                }
                if (need_c && !got_c) {
                    if (q + 8u > qend) break;
                    csize = rd64(extra + q); q += 8u; got_c = 1;
                }
                if (need_o && !got_o) {
                    if (q + 8u > qend) break;
                    loff = rd64(extra + q); q += 8u; got_o = 1;
                }
                if (need_d && !got_d) {
                    if (q + 4u > qend) break;
                    disk = rd32(extra + q); q += 4u; got_d = 1;
                }
            } else if (id == 0x7075u && sz >= 5u && extra[ep] == 1) {
                uint32_t name_crc = rd32(extra + ep + 1);
                if (name_crc == crc32_buf(name_raw, nlen)) {
                    uname = extra + ep + 5;
                    uname_len = sz - 5u;
                }
            }
            ep += sz;
        }
        if ((need_u && !got_u) || (need_c && !got_c) ||
            (need_o && !got_o) || (need_d && !got_d)) {
            seterr(err, errcap, "ZIP64 extra field is incomplete");
            return -1;
        }
        if (disk != 0) {
            seterr(err, errcap, "multi-disk ZIP archives are not supported");
            return -1;
        }
        int unsafe = 0, trailing = 0;
        const uint8_t *name_src = uname ? uname : name_raw;
        size_t name_len = uname ? uname_len : nlen;
        int cp437 = uname ? 0 : ((flags & 0x0800u) == 0);
        char *clean = clean_entry_name(name_src, name_len, cp437, &unsafe, &trailing);
        if (!clean) {
            seterr(err, errcap, "out of memory reading ZIP names");
            return -1;
        }
        if (clean[0] == '\0') {
            /* Root directory markers ("/", "./") carry no useful entry. */
            free(clean);
            p = next;
            continue;
        }
        uint32_t unix_mode = (uint32_t)(ext_attr >> 16);
        uint32_t ftype = unix_mode & 0170000u;
        int is_slash_dir = trailing;
        int is_unix_dir = ftype == 0040000u;
        int is_dos_dir = (ext_attr & 0x10u) != 0 && version_made != 0 && unix_mode == 0;
        int is_dir = is_slash_dir || is_unix_dir || is_dos_dir;
        ArchiveEntryType etype;
        if (is_dir) etype = ARC_DIR;
        else if (ftype == 0120000u) etype = ARC_SYMLINK;
        else if (ftype != 0 && ftype != 0100000u) etype = ARC_OTHER;
        else etype = ARC_FILE;

        /* Locate the local file header and data. */
        if (loff > len || len - loff < 30u) {
            free(clean);
            seterr(err, errcap, "ZIP entry data is outside the file");
            return -1;
        }
        const uint8_t *lh = b + (size_t)loff;
        if (rd32(lh) != ZIP_LOCAL_SIG) {
            seterr(err, errcap, "bad ZIP local file header for %s", clean);
            free(clean);
            return -1;
        }
        uint16_t lnlen = rd16(lh + 26);
        uint16_t lelen = rd16(lh + 28);
        uint64_t data_off = loff + 30u + lnlen + lelen;
        if (data_off > len || csize > len - data_off) {
            seterr(err, errcap, "ZIP entry data for %s is truncated", clean);
            free(clean);
            return -1;
        }
        ArchiveEntry *e = arc_add_entry(arc);
        if (!e) {
            free(clean);
            seterr(err, errcap, "out of memory reading ZIP entries");
            return -1;
        }
        e->name = clean;
        e->type = etype;
        e->size = usize;
        e->packed = csize;
        e->has_packed = 1;
        e->crc = crc;
        e->has_crc = 1;
        e->method = method;
        set_method_label(e, zip_method_label(method));
        e->mtime = dos_to_unix(dmdate, dmtime);
        e->mode = unix_mode & 0777u;
        e->encrypted = (flags & 1u) != 0;
        e->unsupported = (method != 0 && method != 8) || e->encrypted;
        e->unsafe = unsafe;
        e->offset = data_off;
        e->comp_size = csize;
        e->source = 0;
        e->zip64 = is_zip64 || need_u || need_c || need_o;
        p = next;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* TAR reader                                                          */
/* ------------------------------------------------------------------ */

static int is_zero_block(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) if (p[i] != 0) return 0;
    return 1;
}

static int tar_parse_octal(const uint8_t *p, size_t n, uint64_t *out) {
    *out = 0;
    if (n == 0) return -1;
    if (p[0] & 0x80u) {
        if (p[0] & 0x40u) return -1; /* negative or too large */
        uint64_t v = 0;
        for (size_t i = 1; i < n; i++) {
            if (v > (UINT64_MAX >> 8)) return -1;
            v = (v << 8) | p[i];
        }
        *out = v;
        return 0;
    }
    size_t i = 0;
    while (i < n && (p[i] == ' ' || p[i] == '\0')) i++;
    uint64_t v = 0;
    int any = 0;
    while (i < n && p[i] >= '0' && p[i] <= '7') {
        if (v > (UINT64_MAX >> 3)) return -1;
        v = (v << 3) | (uint64_t)(p[i] - '0');
        any = 1;
        i++;
    }
    while (i < n && (p[i] == ' ' || p[i] == '\0')) i++;
    if (i != n && any) return -1;
    if (!any) {
        for (size_t k = 0; k < n; k++)
            if (p[k] != '\0' && p[k] != ' ') return -1;
    }
    *out = v;
    return 0;
}

static int tar_checksum_valid(const uint8_t *h) {
    uint64_t stored = 0;
    if (tar_parse_octal(h + 148, 8, &stored) != 0) return 0;
    uint64_t usum = 0;
    int64_t ssum = 0;
    for (int i = 0; i < 512; i++) {
        unsigned char c = (i >= 148 && i < 156) ? (unsigned char)' ' : h[i];
        usum += c;
        ssum += (signed char)c;
    }
    return stored == usum || (ssum >= 0 && stored == (uint64_t)ssum);
}

static int tar_looks_like(const uint8_t *b, size_t len) {
    if (len < 512u) return 0;
    if (is_zero_block(b, 512u)) return 1;
    return tar_checksum_valid(b);
}

static int tar_advance(size_t *off, uint64_t data_off, uint64_t size, size_t len) {
    if (size > (uint64_t)SIZE_MAX - 511u) return -1;
    uint64_t padded = (size + 511u) & ~(uint64_t)511u;
    if (data_off > (uint64_t)len || padded > (uint64_t)len - data_off) return -1;
    uint64_t next = data_off + padded;
    if (next > (uint64_t)SIZE_MAX) return -1;
    *off = (size_t)next;
    return 0;
}

static char *tar_field_str(const uint8_t *p, size_t n) {
    size_t len = 0;
    while (len < n && p[len] != '\0') len++;
    return xstrndup((const char *)p, len);
}

static int pax_parse(const uint8_t *data, size_t len, char **path,
                     uint64_t *size, int *has_size, uint64_t *mtime, int *has_mtime,
                     char *err, size_t errcap) {
    size_t pos = 0;
    while (pos < len) {
        size_t start = pos;
        uint64_t rlen = 0;
        int digits = 0;
        while (pos < len && data[pos] >= '0' && data[pos] <= '9') {
            if (rlen > (UINT64_MAX - 9u) / 10u) {
                seterr(err, errcap, "invalid PAX record length");
                return -1;
            }
            rlen = rlen * 10u + (uint64_t)(data[pos] - '0');
            pos++;
            digits = 1;
        }
        if (!digits || pos >= len || data[pos] != ' ') {
            seterr(err, errcap, "malformed PAX extended header");
            return -1;
        }
        pos++;
        if (rlen == 0 || rlen > len - start) {
            seterr(err, errcap, "PAX record length is out of range");
            return -1;
        }
        size_t end = start + (size_t)rlen;
        size_t key_start = pos;
        while (pos < end && data[pos] != '=') pos++;
        if (pos >= end) {
            seterr(err, errcap, "PAX record has no '='");
            return -1;
        }
        size_t key_len = pos - key_start;
        pos++; /* '=' */
        size_t val_start = pos;
        size_t val_end = end;
        if (val_end > val_start && data[val_end - 1] == '\n') val_end--;
        if (key_len == 4 && memcmp(data + key_start, "path", 4) == 0) {
            char *np = xstrndup((const char *)data + val_start, val_end - val_start);
            if (!np) {
                seterr(err, errcap, "out of memory reading PAX path");
                return -1;
            }
            free(*path);
            *path = np;
        } else if (key_len == 4 && memcmp(data + key_start, "size", 4) == 0) {
            uint64_t v = 0;
            int any = 0;
            for (size_t i = val_start; i < val_end && data[i] >= '0' && data[i] <= '9'; i++) {
                if (v > (UINT64_MAX - 9u) / 10u) {
                    seterr(err, errcap, "PAX size is too large");
                    return -1;
                }
                v = v * 10u + (uint64_t)(data[i] - '0');
                any = 1;
            }
            if (any) { *size = v; *has_size = 1; }
        } else if (key_len == 5 && memcmp(data + key_start, "mtime", 5) == 0) {
            uint64_t v = 0;
            int any = 0;
            for (size_t i = val_start; i < val_end && data[i] >= '0' && data[i] <= '9'; i++) {
                if (v > (UINT64_MAX - 9u) / 10u) break;
                v = v * 10u + (uint64_t)(data[i] - '0');
                any = 1;
            }
            if (any) { *mtime = v; *has_mtime = 1; }
        }
        pos = end;
    }
    return 0;
}

static int parse_tar(Archive *arc, const uint8_t *buf, size_t len, int source,
                     ArchiveKind kind, char *err, size_t errcap) {
    size_t off = 0;
    char *pax_path = NULL;
    uint64_t pax_size = 0, pax_mtime = 0;
    int has_pax_size = 0, has_pax_mtime = 0;
    char *gnu_name = NULL;

    while (off + 512u <= len) {
        const uint8_t *h = buf + off;
        if (is_zero_block(h, 512u)) break;
        if (!tar_checksum_valid(h)) {
            seterr(err, errcap, "corrupt TAR header");
            goto fail;
        }
        char typeflag = (char)h[156];
        uint64_t hsize = 0;
        if (tar_parse_octal(h + 124, 12, &hsize) != 0) {
            seterr(err, errcap, "invalid TAR entry size");
            goto fail;
        }
        uint64_t data_off = (uint64_t)off + 512u;
        if (data_off > (uint64_t)len || hsize > (uint64_t)len - data_off) {
            seterr(err, errcap, "truncated TAR entry");
            goto fail;
        }
        if (typeflag == 'x' || typeflag == 'g') {
            if (typeflag == 'x') {
                if (pax_parse(buf + (size_t)data_off, (size_t)hsize, &pax_path,
                              &pax_size, &has_pax_size, &pax_mtime, &has_pax_mtime,
                              err, errcap) != 0)
                    goto fail;
            }
            if (tar_advance(&off, data_off, hsize, len) != 0) {
                seterr(err, errcap, "truncated TAR extended header");
                goto fail;
            }
            continue;
        }
        if (typeflag == 'L') {
            free(gnu_name);
            gnu_name = tar_field_str(buf + (size_t)data_off, (size_t)hsize);
            if (!gnu_name) { seterr(err, errcap, "out of memory"); goto fail; }
            if (tar_advance(&off, data_off, hsize, len) != 0) {
                seterr(err, errcap, "truncated TAR long name");
                goto fail;
            }
            continue;
        }
        if (typeflag == 'K') {
            if (tar_advance(&off, data_off, hsize, len) != 0) {
                seterr(err, errcap, "truncated TAR long link name");
                goto fail;
            }
            continue;
        }

        uint64_t size = has_pax_size ? pax_size : hsize;
        uint64_t mtime = 0;
        if (has_pax_mtime) mtime = pax_mtime;
        else (void)tar_parse_octal(h + 136, 12, &mtime);

        char *name_field = tar_field_str(h, 100);
        if (!name_field) { seterr(err, errcap, "out of memory"); goto fail; }
        char *prefix = NULL;
        char *composed = NULL;
        const uint8_t *name_use = (const uint8_t *)name_field;
        size_t name_use_len = strlen(name_field);
        int pref_len = 0;
        if (memcmp(h + 257, "ustar", 5) == 0) {
            prefix = tar_field_str(h + 345, 155);
            if (prefix && prefix[0]) pref_len = (int)strlen(prefix);
        }
        if (pax_path) {
            name_use = (const uint8_t *)pax_path;
            name_use_len = strlen(pax_path);
        } else if (gnu_name) {
            name_use = (const uint8_t *)gnu_name;
            name_use_len = strlen(gnu_name);
        } else if (pref_len > 0) {
            size_t total = (size_t)pref_len + 1u + name_use_len;
            composed = (char *)malloc(total + 1u);
            if (!composed) { free(name_field); free(prefix); seterr(err, errcap, "out of memory"); goto fail; }
            memcpy(composed, prefix, (size_t)pref_len);
            composed[pref_len] = '/';
            memcpy(composed + pref_len + 1, name_field, name_use_len + 1u);
            name_use = (const uint8_t *)composed;
            name_use_len = total;
        }
        free(prefix);
        int unsafe = 0, trailing = 0;
        char *clean = clean_entry_name(name_use, name_use_len, 0, &unsafe, &trailing);
        free(name_field);
        free(composed);
        if (!clean) { seterr(err, errcap, "out of memory reading TAR names"); goto fail; }
        if (clean[0] == '\0') {
            free(clean);
            free(pax_path); pax_path = NULL;
            free(gnu_name); gnu_name = NULL;
            has_pax_size = has_pax_mtime = 0;
            if (tar_advance(&off, data_off, size, len) != 0) {
                seterr(err, errcap, "truncated TAR entry"); goto fail;
            }
            continue;
        }

        ArchiveEntryType etype;
        int is_dir = 0;
        if (typeflag == '5') is_dir = 1;
        else if ((typeflag == '0' || typeflag == '\0') && trailing) is_dir = 1;
        if (is_dir) etype = ARC_DIR;
        else if (typeflag == '2') etype = ARC_SYMLINK;
        else if (typeflag == '1') etype = ARC_LINK;
        else if (typeflag == '0' || typeflag == '\0' || typeflag == '7') etype = ARC_FILE;
        else etype = ARC_OTHER;

        uint64_t mode64 = 0;
        (void)tar_parse_octal(h + 100, 8, &mode64);
        ArchiveEntry *e = arc_add_entry(arc);
        if (!e) { free(clean); seterr(err, errcap, "out of memory reading TAR entries"); goto fail; }
        e->name = clean;
        e->type = etype;
        e->size = etype == ARC_FILE ? size : 0;
        e->packed = 0;
        e->has_packed = 0;
        e->has_crc = 0;
        e->method = 0;
        set_method_label(e, kind == ARCHIVE_TGZ ? "Tar+Gzip" : "Tar");
        e->mtime = mtime;
        e->mode = (uint32_t)(mode64 & 0777u);
        e->unsafe = unsafe;
        e->offset = data_off;
        e->comp_size = etype == ARC_FILE ? size : 0;
        e->source = source;

        free(pax_path); pax_path = NULL;
        free(gnu_name); gnu_name = NULL;
        has_pax_size = has_pax_mtime = 0;
        if (tar_advance(&off, data_off, size, len) != 0) {
            seterr(err, errcap, "truncated TAR entry");
            goto fail;
        }
    }
    free(pax_path);
    free(gnu_name);
    return 0;

fail:
    free(pax_path);
    free(gnu_name);
    return -1;
}

/* ------------------------------------------------------------------ */
/* Opening archives                                                    */
/* ------------------------------------------------------------------ */

static int zip_looks_like(const uint8_t *b, size_t len) {
    if (len >= 4u && rd32(b) == ZIP_LOCAL_SIG) return 1;
    if (len < 22u) return 0;
    size_t search_min = len > 22u + 65535u ? len - (22u + 65535u) : 0;
    for (size_t i = len - 22u + 1u; i-- > search_min;) {
        if (rd32(b + i) == ZIP_EOCD_SIG) return 1;
    }
    return 0;
}

static int load_gzip_archive(Archive *arc, char *err, size_t errcap) {
    uint8_t *dec = NULL;
    size_t declen = 0;
    char gzname[256] = "";
    if (gzip_decompress(arc->raw, arc->raw_len, &dec, &declen, ARCHIVE_MAX_TOTAL,
                        gzname, sizeof(gzname), err, errcap) != 0)
        return -1;
    arc->decoded = dec;
    arc->decoded_len = declen;
    if (declen >= 512u && tar_looks_like(dec, declen)) {
        arc->kind = ARCHIVE_TGZ;
        if (parse_tar(arc, dec, declen, 1, ARCHIVE_TGZ, err, errcap) != 0)
            return -1;
    } else {
        arc->kind = ARCHIVE_GZIP;
        char base[256];
        if (gzname[0]) snprintf(base, sizeof(base), "%s", gzname);
        else {
            snprintf(base, sizeof(base), "%s", arc->name);
            size_t bl = strlen(base);
            if (bl > 3u && base[bl - 3] == '.' &&
                tolower((unsigned char)base[bl - 2]) == 'g' &&
                tolower((unsigned char)base[bl - 1]) == 'z')
                base[bl - 3] = '\0';
            if (base[0] == '\0') snprintf(base, sizeof(base), "data");
        }
        int unsafe = 0, trailing = 0;
        char *nm = clean_entry_name((const uint8_t *)base, strlen(base), 0, &unsafe, &trailing);
        if (!nm) { seterr(err, errcap, "out of memory"); return -1; }
        if (nm[0] == '\0') {
            free(nm);
            nm = xstrdup("data");
            if (!nm) { seterr(err, errcap, "out of memory"); return -1; }
        }
        ArchiveEntry *e = arc_add_entry(arc);
        if (!e) { free(nm); seterr(err, errcap, "out of memory"); return -1; }
        e->name = nm;
        e->type = ARC_FILE;
        e->size = declen;
        e->packed = arc->raw_len;
        e->has_packed = 1;
        e->crc = crc32_buf(dec, declen);
        e->has_crc = 1;
        e->method = 0;
        set_method_label(e, "Gzip");
        e->mode = 0644;
        e->offset = 0;
        e->comp_size = declen;
        e->source = 1;
        e->unsafe = unsafe;
    }
    archive_sort_and_stats(arc);
    return 0;
}

int archive_open(const char *path, Archive *arc) {
    if (!arc) return -1;
    memset(arc, 0, sizeof(*arc));
    arc->kind = ARCHIVE_NONE;
    if (!path || !path[0]) {
        seterr(arc->error, sizeof(arc->error), "No archive path was given");
        return -1;
    }
    char fs_path[4096];
    normalize_fs_path(path, fs_path, sizeof(fs_path));
    snprintf(arc->path, sizeof(arc->path), "%s", fs_path);
    snprintf(arc->name, sizeof(arc->name), "%s", path_basename(fs_path));
    char err[512] = "";
    if (read_file_all(fs_path, ARCHIVE_MAX_FILE, &arc->raw, &arc->raw_len, err, sizeof(err)) != 0) {
        seterr(arc->error, sizeof(arc->error), "%s", err);
        arc->raw = NULL;
        return -1;
    }
    int ok = -1;
    const uint8_t *b = arc->raw;
    size_t len = arc->raw_len;
    if (len >= 2u && b[0] == 0x1f && b[1] == 0x8b) {
        ok = load_gzip_archive(arc, err, sizeof(err));
    } else if (zip_looks_like(b, len)) {
        arc->kind = ARCHIVE_ZIP;
        ok = parse_zip(arc, err, sizeof(err));
        if (ok == 0) archive_sort_and_stats(arc);
    } else if (tar_looks_like(b, len)) {
        arc->kind = ARCHIVE_TAR;
        ok = parse_tar(arc, b, len, 0, ARCHIVE_TAR, err, sizeof(err));
        if (ok == 0) archive_sort_and_stats(arc);
    } else {
        seterr(err, sizeof(err),
               "Unrecognized archive format (supported: ZIP, TAR, TAR.GZ/TGZ, GZIP)");
        ok = -1;
    }
    if (ok != 0) {
        char emsg[512];
        snprintf(emsg, sizeof(emsg), "%s", err[0] ? err : "Could not read the archive");
        archive_close(arc);
        arc->kind = ARCHIVE_NONE;
        seterr(arc->error, sizeof(arc->error), "%s", emsg);
        return -1;
    }
    return 0;
}

void archive_close(Archive *arc) {
    if (!arc) return;
    arc_free_entries(arc);
    free(arc->raw);
    free(arc->decoded);
    memset(arc, 0, sizeof(*arc));
}

/* ------------------------------------------------------------------ */
/* Entry data access                                                   */
/* ------------------------------------------------------------------ */

int archive_read_entry(const Archive *arc, const ArchiveEntry *e,
                       uint8_t **data, size_t *len, char *err, size_t errcap) {
    if (data) *data = NULL;
    if (len) *len = 0;
    if (!arc || !e || !data || !len) {
        seterr(err, errcap, "invalid entry read");
        return -1;
    }
    if (e->type != ARC_FILE) {
        seterr(err, errcap, "%s is not a regular file", e->name);
        return -1;
    }
    if (e->encrypted) {
        seterr(err, errcap, "%s is encrypted and cannot be read", e->name);
        return -1;
    }
    if (e->unsupported) {
        seterr(err, errcap, "%s uses an unsupported compression method", e->name);
        return -1;
    }
    if (e->size > ARCHIVE_MAX_ENTRY) {
        seterr(err, errcap, "%s is too large to extract", e->name);
        return -1;
    }
    const uint8_t *base = e->source == 0 ? arc->raw : arc->decoded;
    size_t blen = e->source == 0 ? arc->raw_len : arc->decoded_len;
    if (!base || e->offset > (uint64_t)blen ||
        e->comp_size > (uint64_t)blen - e->offset) {
        seterr(err, errcap, "%s has data outside the archive", e->name);
        return -1;
    }
    size_t size = (size_t)e->size;
    uint8_t *out = NULL;
    if (arc->kind == ARCHIVE_ZIP) {
        if (e->method == 0) {
            if (e->comp_size != e->size) {
                seterr(err, errcap, "%s has inconsistent stored sizes", e->name);
                return -1;
            }
            out = (uint8_t *)malloc(size + 1u);
            if (!out) { seterr(err, errcap, "out of memory"); return -1; }
            if (size) memcpy(out, base + (size_t)e->offset, size);
            out[size] = '\0';
        } else if (e->method == 8) {
            char ierr[256] = "";
            uint8_t *dec = NULL;
            size_t dlen = 0;
            if (inflate_raw(base + (size_t)e->offset, (size_t)e->comp_size, NULL,
                            &dec, &dlen, (size_t)e->size, ierr, sizeof(ierr)) != 0) {
                seterr(err, errcap, "%s: %s", e->name, ierr[0] ? ierr : "decompression failed");
                return -1;
            }
            if (dlen != size) {
                free(dec);
                seterr(err, errcap, "%s has an unexpected decompressed size", e->name);
                return -1;
            }
            uint8_t *p = (uint8_t *)realloc(dec, size + 1u);
            if (!p) {
                free(dec);
                seterr(err, errcap, "out of memory");
                return -1;
            }
            p[size] = '\0';
            out = p;
        } else {
            seterr(err, errcap, "%s uses an unsupported compression method", e->name);
            return -1;
        }
    } else {
        out = (uint8_t *)malloc(size + 1u);
        if (!out) { seterr(err, errcap, "out of memory"); return -1; }
        if (size) memcpy(out, base + (size_t)e->offset, size);
        out[size] = '\0';
    }
    if (e->has_crc) {
        uint32_t crc = crc32_buf(out, size);
        if (crc != e->crc) {
            free(out);
            seterr(err, errcap, "%s failed its CRC check", e->name);
            return -1;
        }
    }
    *data = out;
    *len = size;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Extraction                                                          */
/* ------------------------------------------------------------------ */

int archive_extract(const Archive *arc, const char *dest_dir, const unsigned char *marks,
                    ArchiveResult *res) {
    if (!arc || !dest_dir || !dest_dir[0] || !res) return -1;
    archive_result_reset(res);
    double t0 = now_mono();
    char dest_norm[4096];
    normalize_fs_path(dest_dir, dest_norm, sizeof(dest_norm));
    dest_dir = dest_norm;
    size_t selected = 0;
    for (size_t i = 0; i < arc->nentries; i++)
        if (!marks || marks[i]) selected++;
    if (selected == 0) {
        res_log(res, "Nothing selected to extract.");
        res->seconds = now_mono() - t0;
        return 0;
    }
    char err[512] = "";
    if (mkdir_p(dest_dir) != 0) {
        seterr(err, sizeof(err), "cannot create destination folder %s: %s", dest_dir,
               strerror(errno));
        res->errors++;
        res_log(res, "Failed: %s", err);
        res->seconds = now_mono() - t0;
        return -1;
    }
    res_log(res, "Destination: %s", dest_dir);
    char target[4096];

    for (size_t i = 0; i < arc->nentries; i++) {
        if (marks && !marks[i]) continue;
        const ArchiveEntry *e = &arc->entries[i];
        if (e->unsafe) {
            res->skipped++;
            res_log_detail(res, "  skipped (unsafe path): %s", e->name);
            continue;
        }
        if (e->type == ARC_DIR) {
            if (join_path(target, sizeof(target), dest_dir, e->name) != 0 ||
                mkdir_p(target) != 0) {
                res->errors++;
                res_log(res, "  failed to create folder: %s", e->name);
                continue;
            }
            res->dirs++;
            res_log_detail(res, "  %s/", e->name);
            continue;
        }
        if (e->type != ARC_FILE) {
            res->skipped++;
            res_log_detail(res, "  skipped (%s): %s", archive_entry_type_name(e->type), e->name);
            continue;
        }
        if (e->encrypted || e->unsupported) {
            res->errors++;
            res_log(res, "  failed: %s (%s)", e->name,
                    e->encrypted ? "encrypted" : "unsupported compression method");
            continue;
        }
        uint8_t *data = NULL;
        size_t dlen = 0;
        if (archive_read_entry(arc, e, &data, &dlen, err, sizeof(err)) != 0) {
            res->errors++;
            res_log(res, "  failed: %s (%s)", e->name, err);
            continue;
        }
        if (join_path(target, sizeof(target), dest_dir, e->name) != 0 ||
            mkdir_parents(target) != 0) {
            res->errors++;
            res_log(res, "  failed to create parent folder for: %s", e->name);
            free(data);
            continue;
        }
        struct stat lst;
        if (lstat(target, &lst) == 0 && S_ISLNK(lst.st_mode)) {
            if (unlink(target) != 0) {
                res->errors++;
                res_log(res, "  failed to replace symbolic link: %s", e->name);
                free(data);
                continue;
            }
        }
        int fd = open(target, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0666);
        if (fd < 0) {
            res->errors++;
            res_log(res, "  failed: %s (%s)", e->name, strerror(errno));
            free(data);
            continue;
        }
        int wrote_ok = write_all_fd(fd, data, dlen) == 0;
        int save_errno = errno;
        if (close(fd) != 0 && wrote_ok) { wrote_ok = 0; save_errno = errno; }
        if (!wrote_ok) {
            res->errors++;
            res_log(res, "  failed: %s (%s)", e->name, strerror(save_errno));
            free(data);
            continue;
        }
        if (e->mode) (void)chmod(target, (mode_t)(e->mode & 0777u));
        res->files++;
        res->bytes += dlen;
        char sz[32];
        archive_fmt_size(dlen, sz, sizeof(sz));
        res_log_detail(res, "  %s (%s)", e->name, sz);
        free(data);
    }
    char sz[32];
    archive_fmt_size(res->bytes, sz, sizeof(sz));
    res->seconds = now_mono() - t0;
    res_log(res, "Extracted %d file%s, %d folder%s \xC2\xB7 %s \xC2\xB7 skipped %d \xC2\xB7 %d error%s \xC2\xB7 %.0f ms",
            res->files, res->files == 1 ? "" : "s", res->dirs, res->dirs == 1 ? "" : "s",
            sz, res->skipped, res->errors, res->errors == 1 ? "" : "s", res->seconds * 1000.0);
    return res->errors > 0 ? -1 : 0;
}

/* ------------------------------------------------------------------ */
/* Archive creation: gathering inputs                                  */
/* ------------------------------------------------------------------ */

typedef struct {
    char *name;     /* clean path inside the archive, without a trailing slash */
    char *path;     /* filesystem path (only needed while building) */
    int is_dir;
    uint64_t size;
    uint32_t mode;
    uint64_t mtime;
} SrcItem;

typedef struct {
    SrcItem *items;
    size_t n, cap;
    uint64_t total;
} SrcList;

static void src_free(SrcList *list) {
    if (!list) return;
    for (size_t i = 0; i < list->n; i++) {
        free(list->items[i].name);
        free(list->items[i].path);
    }
    free(list->items);
    list->items = NULL;
    list->n = list->cap = 0;
    list->total = 0;
}

static int src_add(SrcList *list, const char *name, const char *path, int is_dir,
                   uint64_t size, uint32_t mode, uint64_t mtime) {
    if (list->n >= list->cap) {
        size_t nc = list->cap ? list->cap * 2u : 64u;
        SrcItem *ni = (SrcItem *)realloc(list->items, nc * sizeof(SrcItem));
        if (!ni) return -1;
        list->items = ni;
        list->cap = nc;
    }
    SrcItem *it = &list->items[list->n];
    memset(it, 0, sizeof(*it));
    it->name = xstrdup(name);
    it->path = xstrdup(path);
    if (!it->name || !it->path) {
        free(it->name);
        free(it->path);
        return -1;
    }
    it->is_dir = is_dir;
    it->size = size;
    it->mode = mode;
    it->mtime = mtime;
    list->n++;
    return 0;
}

static int name_cmp(const void *pa, const void *pb) {
    const char *a = *(const char *const *)pa;
    const char *b = *(const char *const *)pb;
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (;;) {
        int cx = tolower(*x), cy = tolower(*y);
        if (cx != cy) return cx - cy;
        if (cx == 0) break;
        x++;
        y++;
    }
    return strcmp(a, b);
}

static int collect_path(SrcList *list, const char *fs_path, const char *arc_name,
                        int depth, ArchiveResult *res, char *err, size_t errcap) {
    if (depth > 64) {
        seterr(err, errcap, "folder nesting is too deep at %s", fs_path);
        return -1;
    }
    struct stat st;
    if (lstat(fs_path, &st) != 0) {
        seterr(err, errcap, "cannot inspect %s: %s", fs_path, strerror(errno));
        return -1;
    }
    if (S_ISREG(st.st_mode)) {
        if (st.st_size < 0 || (uint64_t)st.st_size > ARCHIVE_MAX_FILE) {
            seterr(err, errcap, "%s is too large (limit 512 MB per file)", fs_path);
            return -1;
        }
        uint64_t size = (uint64_t)st.st_size;
        if (size > ARCHIVE_MAX_TOTAL - list->total) {
            seterr(err, errcap, "selected files exceed the archive size limit (512 MB)");
            return -1;
        }
        if (src_add(list, arc_name, fs_path, 0, size, (uint32_t)(st.st_mode & 0777u),
                    st.st_mtime > 0 ? (uint64_t)st.st_mtime : 0) != 0) {
            seterr(err, errcap, "out of memory");
            return -1;
        }
        list->total += size;
        return 0;
    }
    if (!S_ISDIR(st.st_mode)) {
        res->skipped++;
        res_log_detail(res, "  skipped (%s): %s", S_ISLNK(st.st_mode) ? "symbolic link" : "special file",
                       arc_name);
        return 0;
    }
    if (src_add(list, arc_name, fs_path, 1, 0, (uint32_t)(st.st_mode & 0777u),
                st.st_mtime > 0 ? (uint64_t)st.st_mtime : 0) != 0) {
        seterr(err, errcap, "out of memory");
        return -1;
    }
    DIR *d = opendir(fs_path);
    if (!d) {
        seterr(err, errcap, "cannot open folder %s: %s", fs_path, strerror(errno));
        return -1;
    }
    char **names = NULL;
    size_t nnames = 0, cnames = 0;
    struct dirent *de;
    int rc = 0;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        if (nnames >= cnames) {
            size_t nc = cnames ? cnames * 2u : 32u;
            char **nn = (char **)realloc(names, nc * sizeof(char *));
            if (!nn) { rc = -1; seterr(err, errcap, "out of memory"); break; }
            names = nn;
            cnames = nc;
        }
        names[nnames] = xstrdup(de->d_name);
        if (!names[nnames]) { rc = -1; seterr(err, errcap, "out of memory"); break; }
        nnames++;
    }
    closedir(d);
    if (rc == 0 && nnames > 1) qsort(names, nnames, sizeof(char *), name_cmp);
    for (size_t i = 0; rc == 0 && i < nnames; i++) {
        char child_fs[4096];
        int unsafe = 0;
        char *clean = clean_plain_name(names[i], &unsafe);
        if (!clean) { rc = -1; seterr(err, errcap, "out of memory"); break; }
        if (unsafe || clean[0] == '\0') {
            res->skipped++;
            res_log_detail(res, "  skipped (unsafe name): %s", names[i]);
            free(clean);
            continue;
        }
        size_t alen = strlen(arc_name) + 1u + strlen(clean) + 1u;
        char *child_arc = (char *)malloc(alen);
        if (!child_arc) { free(clean); rc = -1; seterr(err, errcap, "out of memory"); break; }
        snprintf(child_arc, alen, "%s/%s", arc_name, clean);
        free(clean);
        if (join_path(child_fs, sizeof(child_fs), fs_path, names[i]) != 0) {
            free(child_arc);
            rc = -1;
            seterr(err, errcap, "path is too long: %s/%s", fs_path, names[i]);
            break;
        }
        if (collect_path(list, child_fs, child_arc, depth + 1, res, err, errcap) != 0)
            rc = -1;
        free(child_arc);
    }
    for (size_t i = 0; i < nnames; i++) free(names[i]);
    free(names);
    return rc;
}

static int has_suffix_ci(const char *s, const char *suffix) {
    size_t sl = strlen(s), xl = strlen(suffix);
    if (sl < xl) return 0;
    return strcasecmp(s + sl - xl, suffix) == 0;
}

static ArchiveKind create_kind_for_path(const char *out_path) {
    if (has_suffix_ci(out_path, ".zip")) return ARCHIVE_ZIP;
    if (has_suffix_ci(out_path, ".tar.gz") || has_suffix_ci(out_path, ".tgz")) return ARCHIVE_TGZ;
    if (has_suffix_ci(out_path, ".tar")) return ARCHIVE_TAR;
    return ARCHIVE_NONE;
}

static int input_basename(const char *input, char *out, size_t cap, char *err, size_t errcap) {
    char tmp[4096];
    normalize_fs_path(input, tmp, sizeof(tmp));
    size_t n = strlen(tmp);
    if (n == 0 || n >= sizeof(tmp)) {
        seterr(err, errcap, "invalid input path");
        return -1;
    }
    while (n > 1u && tmp[n - 1] == '/') tmp[--n] = '\0';
    const char *base = path_basename(tmp);
    if (base[0] == '\0' || strcmp(base, ".") == 0 || strcmp(base, "..") == 0) {
        char resolved[4096];
        if (!realpath(tmp, resolved)) {
            seterr(err, errcap, "cannot resolve %s: %s", input, strerror(errno));
            return -1;
        }
        base = path_basename(resolved);
    }
    if (base[0] == '\0' || strcmp(base, ".") == 0 || strcmp(base, "..") == 0) {
        seterr(err, errcap, "cannot determine an archive name for %s", input);
        return -1;
    }
    int unsafe = 0;
    char *clean = clean_plain_name(base, &unsafe);
    if (!clean) { seterr(err, errcap, "out of memory"); return -1; }
    if (unsafe || clean[0] == '\0' || strchr(clean, '/') != NULL) {
        free(clean);
        seterr(err, errcap, "unsupported name for %s", input);
        return -1;
    }
    if (strlen(clean) + 1u > cap) {
        free(clean);
        seterr(err, errcap, "name is too long for %s", input);
        return -1;
    }
    memcpy(out, clean, strlen(clean) + 1u);
    free(clean);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Archive creation: ZIP                                               */
/* ------------------------------------------------------------------ */

static int build_zip(const SrcList *list, Buf *out, Buf *central,
                     ArchiveResult *res, char *err, size_t errcap) {
    size_t count = 0;
    char flags_name[4096];

    for (size_t i = 0; i < list->n; i++) {
        const SrcItem *it = &list->items[i];
        if (count >= 65534u) {
            seterr(err, errcap, "too many entries for a standard ZIP archive");
            return -1;
        }
        const char *name = it->name;
        size_t nlen = strlen(name);
        if (it->is_dir) {
            if (nlen + 2u > sizeof(flags_name)) {
                seterr(err, errcap, "archive path is too long: %s", name);
                return -1;
            }
            snprintf(flags_name, sizeof(flags_name), "%s/", name);
            name = flags_name;
            nlen = strlen(name);
        }
        if (nlen == 0 || nlen > 65535u) {
            seterr(err, errcap, "archive path is too long: %s", it->name);
            return -1;
        }

        uint8_t *data = NULL;
        size_t len = 0;
        if (!it->is_dir) {
            if (read_file_all(it->path, ARCHIVE_MAX_FILE, &data, &len, err, errcap) != 0)
                return -1;
        }
        uint32_t crc = it->is_dir ? 0u : crc32_buf(data, len);
        uint16_t method = 0;
        uint8_t *comp = NULL;
        size_t clen = 0;
        if (!it->is_dir && len > 0) {
            if (deflate_raw(data, len, &comp, &clen) != 0) {
                free(data);
                seterr(err, errcap, "out of memory compressing %s", it->name);
                return -1;
            }
            if (clen < len) method = 8;
            else { free(comp); comp = NULL; clen = 0; }
        }
        uint64_t csize = method == 8 ? clen : len;
        uint64_t usize = len;
        if (usize > 0xFFFFFFFEull || csize > 0xFFFFFFFEull) {
            free(data); free(comp);
            seterr(err, errcap, "%s is too large for a standard ZIP archive", it->name);
            return -1;
        }
        if (out->len > 0xFFFFFFFEull) {
            free(data); free(comp);
            seterr(err, errcap, "archive is too large for a standard ZIP (ZIP64 creation is not supported)");
            return -1;
        }
        uint32_t local_off = (uint32_t)out->len;
        uint16_t ddate, dtime;
        unix_to_dos(it->mtime, &ddate, &dtime);
        if (buf_u32(out, ZIP_LOCAL_SIG) != 0 || buf_u16(out, 20) != 0 ||
            buf_u16(out, 0x0800u) != 0 || buf_u16(out, method) != 0 ||
            buf_u16(out, dtime) != 0 || buf_u16(out, ddate) != 0 ||
            buf_u32(out, crc) != 0 || buf_u32(out, (uint32_t)csize) != 0 ||
            buf_u32(out, (uint32_t)usize) != 0 || buf_u16(out, (uint16_t)nlen) != 0 ||
            buf_u16(out, 0) != 0 || buf_put(out, name, nlen) != 0 ||
            (method == 8 ? buf_put(out, comp, clen) : buf_put(out, data, len)) != 0) {
            free(data); free(comp);
            seterr(err, errcap, "out of memory building the ZIP archive");
            return -1;
        }
        uint32_t unix_mode = (it->is_dir ? 0040000u : 0100000u) |
                             (it->mode ? (it->mode & 0777u) : (it->is_dir ? 0755u : 0644u));
        uint32_t ext_attr = (unix_mode << 16) | (it->is_dir ? 0x10u : 0u);
        if (buf_u32(central, ZIP_CENTRAL_SIG) != 0 || buf_u16(central, 0x0314u) != 0 ||
            buf_u16(central, 20) != 0 || buf_u16(central, 0x0800u) != 0 ||
            buf_u16(central, method) != 0 || buf_u16(central, dtime) != 0 ||
            buf_u16(central, ddate) != 0 || buf_u32(central, crc) != 0 ||
            buf_u32(central, (uint32_t)csize) != 0 || buf_u32(central, (uint32_t)usize) != 0 ||
            buf_u16(central, (uint16_t)nlen) != 0 || buf_u16(central, 0) != 0 ||
            buf_u16(central, 0) != 0 || buf_u16(central, 0) != 0 || buf_u16(central, 0) != 0 ||
            buf_u32(central, ext_attr) != 0 || buf_u32(central, local_off) != 0 ||
            buf_put(central, name, nlen) != 0) {
            free(data); free(comp);
            seterr(err, errcap, "out of memory building the ZIP directory");
            return -1;
        }
        if (it->is_dir) {
            res->dirs++;
            res_log_detail(res, "  %s/", it->name);
        } else {
            res->files++;
            res->bytes += len;
            char sz[32];
            archive_fmt_size(len, sz, sizeof(sz));
            res_log_detail(res, "  %s (%s)", it->name, sz);
        }
        free(data);
        free(comp);
        count++;
    }
    if (central->len > 0xFFFFFFFEull || out->len > 0xFFFFFFFEull) {
        seterr(err, errcap, "archive is too large for a standard ZIP (ZIP64 creation is not supported)");
        return -1;
    }
    uint32_t cd_off = (uint32_t)out->len;
    size_t cd_size = central->len;
    if (buf_put(out, central->data, central->len) != 0 ||
        buf_u32(out, ZIP_EOCD_SIG) != 0 || buf_u16(out, 0) != 0 || buf_u16(out, 0) != 0 ||
        buf_u16(out, (uint16_t)count) != 0 || buf_u16(out, (uint16_t)count) != 0 ||
        buf_u32(out, (uint32_t)cd_size) != 0 || buf_u32(out, cd_off) != 0 ||
        buf_u16(out, 0) != 0) {
        seterr(err, errcap, "out of memory finishing the ZIP archive");
        return -1;
    }
    return 0;
}

int archive_zip_pack(const ZipPackEntry *entries, int nentries, uint8_t **out, size_t *out_len,
                     char *err, size_t errcap) {
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (err && errcap) err[0] = '\0';
    if (!out || !out_len) return -1;
    if (!entries || nentries <= 0) {
        seterr(err, errcap, "no ZIP entries were given");
        return -1;
    }
    if (nentries > 65534) {
        seterr(err, errcap, "too many entries for a standard ZIP archive");
        return -1;
    }
    Buf o, cd;
    memset(&o, 0, sizeof(o));
    memset(&cd, 0, sizeof(cd));
    size_t count = 0;
    int failed = 0;
    for (int i = 0; i < nentries && !failed; i++) {
        const char *name = entries[i].name;
        if (!name || !name[0]) {
            seterr(err, errcap, "ZIP entry has no name");
            failed = 1;
            break;
        }
        size_t nlen = strlen(name);
        if (nlen > 65535u) {
            seterr(err, errcap, "ZIP entry name is too long: %s", name);
            failed = 1;
            break;
        }
        const uint8_t *data = entries[i].data;
        size_t len = entries[i].len;
        if (!data && len > 0) {
            seterr(err, errcap, "ZIP entry %s has no data", name);
            failed = 1;
            break;
        }
        uint32_t crc = crc32_buf(data ? data : (const uint8_t *)"", len);
        uint8_t *comp = NULL;
        size_t clen = 0;
        uint16_t method = 0;
        if (len > 0 && deflate_raw(data, len, &comp, &clen) == 0 && comp && clen < len) {
            method = 8;
        } else {
            free(comp);
            comp = NULL;
            clen = 0;
        }
        uint64_t csize = method == 8 ? clen : len;
        uint64_t usize = len;
        if (usize > 0xFFFFFFFEull || csize > 0xFFFFFFFEull) {
            free(comp);
            seterr(err, errcap, "%s is too large for a standard ZIP archive", name);
            failed = 1;
            break;
        }
        if (o.len > 0xFFFFFFFEull) {
            free(comp);
            seterr(err, errcap, "archive is too large for a standard ZIP (ZIP64 creation is not supported)");
            failed = 1;
            break;
        }
        uint32_t local_off = (uint32_t)o.len;
        uint16_t ddate = 0x0021u; /* 1980-01-01 */
        uint16_t dtime = 0u;
        if (buf_u32(&o, ZIP_LOCAL_SIG) != 0 || buf_u16(&o, 20) != 0 ||
            buf_u16(&o, 0x0800u) != 0 || buf_u16(&o, method) != 0 ||
            buf_u16(&o, dtime) != 0 || buf_u16(&o, ddate) != 0 ||
            buf_u32(&o, crc) != 0 || buf_u32(&o, (uint32_t)csize) != 0 ||
            buf_u32(&o, (uint32_t)usize) != 0 || buf_u16(&o, (uint16_t)nlen) != 0 ||
            buf_u16(&o, 0) != 0 || buf_put(&o, name, nlen) != 0 ||
            (method == 8 ? buf_put(&o, comp, clen)
                         : buf_put(&o, data ? data : (const uint8_t *)"", len)) != 0) {
            free(comp);
            seterr(err, errcap, "out of memory building the ZIP archive");
            failed = 1;
            break;
        }
        uint32_t ext_attr = (uint32_t)(0100644u << 16);
        if (buf_u32(&cd, ZIP_CENTRAL_SIG) != 0 || buf_u16(&cd, 0x0314u) != 0 ||
            buf_u16(&cd, 20) != 0 || buf_u16(&cd, 0x0800u) != 0 ||
            buf_u16(&cd, method) != 0 || buf_u16(&cd, dtime) != 0 ||
            buf_u16(&cd, ddate) != 0 || buf_u32(&cd, crc) != 0 ||
            buf_u32(&cd, (uint32_t)csize) != 0 || buf_u32(&cd, (uint32_t)usize) != 0 ||
            buf_u16(&cd, (uint16_t)nlen) != 0 || buf_u16(&cd, 0) != 0 ||
            buf_u16(&cd, 0) != 0 || buf_u16(&cd, 0) != 0 || buf_u16(&cd, 0) != 0 ||
            buf_u32(&cd, ext_attr) != 0 || buf_u32(&cd, local_off) != 0 ||
            buf_put(&cd, name, nlen) != 0) {
            free(comp);
            seterr(err, errcap, "out of memory building the ZIP directory");
            failed = 1;
            break;
        }
        free(comp);
        count++;
    }
    if (!failed && (cd.len > 0xFFFFFFFEull || o.len > 0xFFFFFFFEull)) {
        seterr(err, errcap, "archive is too large for a standard ZIP (ZIP64 creation is not supported)");
        failed = 1;
    }
    if (!failed) {
        uint32_t cd_off = (uint32_t)o.len;
        size_t cd_size = cd.len;
        if (buf_put(&o, cd.data, cd.len) != 0 || buf_u32(&o, ZIP_EOCD_SIG) != 0 ||
            buf_u16(&o, 0) != 0 || buf_u16(&o, 0) != 0 ||
            buf_u16(&o, (uint16_t)count) != 0 || buf_u16(&o, (uint16_t)count) != 0 ||
            buf_u32(&o, (uint32_t)cd_size) != 0 || buf_u32(&o, cd_off) != 0 ||
            buf_u16(&o, 0) != 0) {
            seterr(err, errcap, "out of memory finishing the ZIP archive");
            failed = 1;
        }
    }
    free(cd.data);
    if (failed || o.failed) {
        free(o.data);
        return -1;
    }
    *out = o.data;
    *out_len = o.len;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Archive creation: TAR / TAR.GZ                                      */
/* ------------------------------------------------------------------ */
static int put_octal_field(uint8_t *dst, size_t width, uint64_t v) {
    if (width < 2) return -1;
    size_t digits = width - 1u;
    uint64_t limit = 1;
    for (size_t i = 0; i < digits; i++) {
        if (limit > UINT64_MAX / 8u) { limit = UINT64_MAX; break; }
        limit *= 8u;
    }
    if (v >= limit) return -1;
    dst[width - 1u] = '\0';
    for (size_t i = digits; i-- > 0;) {
        dst[i] = (uint8_t)('0' + (v & 7u));
        v >>= 3;
    }
    return 0;
}

static int tar_write_header(Buf *out, const char *name, char typeflag, uint64_t size,
                            uint64_t mtime, uint32_t mode, char *err, size_t errcap) {
    uint8_t h[512];
    memset(h, 0, sizeof(h));
    size_t nl = strlen(name);
    if (nl > 100u) nl = 100u;
    memcpy(h, name, nl);
    if (put_octal_field(h + 100, 8, mode & 0777u) != 0 ||
        put_octal_field(h + 108, 8, 0) != 0 ||
        put_octal_field(h + 116, 8, 0) != 0 ||
        put_octal_field(h + 124, 12, size) != 0 ||
        put_octal_field(h + 136, 12, mtime > 077777777777ull ? 0 : mtime) != 0 ||
        put_octal_field(h + 329, 8, 0) != 0 || put_octal_field(h + 337, 8, 0) != 0) {
        seterr(err, errcap, "value is too large for a TAR header");
        return -1;
    }
    h[156] = (uint8_t)typeflag;
    memcpy(h + 257, "ustar", 5);
    h[262] = '\0';
    memcpy(h + 263, "00", 2);
    memcpy(h + 265, "root", 4);
    memcpy(h + 297, "root", 4);
    memset(h + 148, ' ', 8);
    uint64_t sum = 0;
    for (size_t i = 0; i < 512; i++) sum += h[i];
    for (int i = 5; i >= 0; i--) {
        h[148 + i] = (uint8_t)('0' + (sum & 7u));
        sum >>= 3;
    }
    h[154] = '\0';
    h[155] = ' ';
    if (buf_put(out, h, 512) != 0) {
        seterr(err, errcap, "out of memory building the TAR archive");
        return -1;
    }
    return 0;
}

static int tar_write_gnu_longname(Buf *out, const char *name, uint64_t mtime,
                                  char *err, size_t errcap) {
    size_t len = strlen(name) + 1u;
    if (tar_write_header(out, "././@LongLink", 'L', len, mtime, 0644u, err, errcap) != 0)
        return -1;
    if (buf_put(out, name, len) != 0 || buf_pad(out, 512) != 0) {
        seterr(err, errcap, "out of memory building the TAR long name");
        return -1;
    }
    return 0;
}

static int build_tar(const SrcList *list, Buf *out, ArchiveResult *res,
                     char *err, size_t errcap) {
    for (size_t i = 0; i < list->n; i++) {
        const SrcItem *it = &list->items[i];
        char namebuf[4096];
        const char *name;
        if (it->is_dir) {
            if (strlen(it->name) + 2u > sizeof(namebuf)) {
                seterr(err, errcap, "archive path is too long: %s", it->name);
                return -1;
            }
            snprintf(namebuf, sizeof(namebuf), "%s/", it->name);
            name = namebuf;
        } else {
            name = it->name;
        }
        if (strlen(name) > 4000u) {
            seterr(err, errcap, "archive path is too long for TAR: %s", it->name);
            return -1;
        }
        uint64_t mtime = it->mtime;
        if (strlen(name) > 100u) {
            if (tar_write_gnu_longname(out, name, mtime, err, errcap) != 0) return -1;
        }
        uint32_t mode = it->mode ? (it->mode & 0777u) : (it->is_dir ? 0755u : 0644u);
        uint8_t *data = NULL;
        size_t len = 0;
        if (!it->is_dir) {
            if (read_file_all(it->path, ARCHIVE_MAX_FILE, &data, &len, err, errcap) != 0)
                return -1;
        }
        if (tar_write_header(out, name, it->is_dir ? '5' : '0', it->is_dir ? 0 : len,
                             mtime, mode, err, errcap) != 0) {
            free(data);
            return -1;
        }
        if (!it->is_dir) {
            if (buf_put(out, data, len) != 0 || buf_pad(out, 512) != 0) {
                free(data);
                seterr(err, errcap, "out of memory building the TAR archive");
                return -1;
            }
            res->files++;
            res->bytes += len;
            char sz[32];
            archive_fmt_size(len, sz, sizeof(sz));
            res_log_detail(res, "  %s (%s)", it->name, sz);
        } else {
            res->dirs++;
            res_log_detail(res, "  %s/", it->name);
        }
        free(data);
    }
    static const uint8_t zero[1024] = { 0 };
    if (buf_put(out, zero, sizeof(zero)) != 0) {
        seterr(err, errcap, "out of memory finishing the TAR archive");
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* archive_create                                                      */
/* ------------------------------------------------------------------ */

int archive_create(const char *out_path, const char *const *inputs, int ninputs,
                   ArchiveResult *res) {
    if (!res) return -1;
    archive_result_reset(res);
    double t0 = now_mono();
    char err[512] = "";
    char out_norm[4096];
    normalize_fs_path(out_path, out_norm, sizeof(out_norm));
    out_path = out_norm;
    SrcList list;
    memset(&list, 0, sizeof(list));
    Buf zip_buf, zip_central, tar_buf;
    memset(&zip_buf, 0, sizeof(zip_buf));
    memset(&zip_central, 0, sizeof(zip_central));
    memset(&tar_buf, 0, sizeof(tar_buf));
    uint8_t *final_blob = NULL;
    size_t final_len = 0;

    if (!out_path || !out_path[0]) {
        seterr(err, sizeof(err), "no output path was given");
        goto fail;
    }
    ArchiveKind kind = create_kind_for_path(out_path);
    if (kind == ARCHIVE_NONE) {
        seterr(err, sizeof(err), "archive name must end in .zip, .tar, .tar.gz or .tgz");
        goto fail;
    }
    if (ninputs <= 0 || !inputs) {
        seterr(err, sizeof(err), "no files or folders were selected");
        goto fail;
    }
    res_log(res, "Creating %s (%s)", out_path, archive_kind_name(kind));
    for (int i = 0; i < ninputs; i++) {
        if (!inputs[i] || !inputs[i][0]) {
            seterr(err, sizeof(err), "empty input path");
            goto fail;
        }
        char in_norm[4096];
        normalize_fs_path(inputs[i], in_norm, sizeof(in_norm));
        char base[256];
        if (input_basename(in_norm, base, sizeof(base), err, sizeof(err)) != 0)
            goto fail;
        if (collect_path(&list, in_norm, base, 0, res, err, sizeof(err)) != 0)
            goto fail;
    }
    if (kind == ARCHIVE_ZIP) {
        if (build_zip(&list, &zip_buf, &zip_central, res, err, sizeof(err)) != 0)
            goto fail;
        final_blob = zip_buf.data;
        final_len = zip_buf.len;
        zip_buf.data = NULL;
    } else {
        if (build_tar(&list, &tar_buf, res, err, sizeof(err)) != 0)
            goto fail;
        if (kind == ARCHIVE_TGZ) {
            if (gzip_compress(tar_buf.data, tar_buf.len, &final_blob, &final_len) != 0) {
                seterr(err, sizeof(err), "out of memory compressing the TAR.GZ archive");
                goto fail;
            }
        } else {
            final_blob = tar_buf.data;
            final_len = tar_buf.len;
            tar_buf.data = NULL;
        }
    }
    if (write_file_atomic(out_path, final_blob, final_len, err, sizeof(err)) != 0)
        goto fail;

    res->seconds = now_mono() - t0;
    {
        char in_sz[32], out_sz[32];
        archive_fmt_size(list.total, in_sz, sizeof(in_sz));
        archive_fmt_size(final_len, out_sz, sizeof(out_sz));
        if (list.total > 0 && final_len < list.total) {
            int pct = (int)((1.0 - (double)final_len / (double)list.total) * 100.0 + 0.5);
            res_log(res, "Created %d file%s, %d folder%s \xC2\xB7 skipped %d \xC2\xB7 %s \xE2\x86\x92 %s (%d%% smaller) \xC2\xB7 %.0f ms",
                    res->files, res->files == 1 ? "" : "s", res->dirs,
                    res->dirs == 1 ? "" : "s", res->skipped, in_sz, out_sz, pct,
                    res->seconds * 1000.0);
        } else {
            res_log(res, "Created %d file%s, %d folder%s \xC2\xB7 skipped %d \xC2\xB7 %s \xE2\x86\x92 %s \xC2\xB7 %.0f ms",
                    res->files, res->files == 1 ? "" : "s", res->dirs,
                    res->dirs == 1 ? "" : "s", res->skipped, in_sz, out_sz,
                    res->seconds * 1000.0);
        }
    }
    free(final_blob);
    free(zip_central.data);
    free(tar_buf.data);
    free(zip_buf.data);
    src_free(&list);
    return 0;

fail:
    res->errors++;
    res->seconds = now_mono() - t0;
    res_log(res, "Failed: %s", err[0] ? err : "could not create the archive");
    free(final_blob);
    free(zip_central.data);
    free(tar_buf.data);
    free(zip_buf.data);
    src_free(&list);
    return -1;
}
