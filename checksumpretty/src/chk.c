/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* chk.c - checksumpretty engine: file entries, recursive walking, manifests,
 * verification and headless CLI helpers. */
#define _GNU_SOURCE
#include "chk.h"
#include "pc.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static void set_err(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static char *dup_str(const char *s)
{
    if (!s) s = "";
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1u);
    if (!p) return NULL;
    memcpy(p, s, n + 1u);
    return p;
}

const char *chk_status_text(int status)
{
    switch (status) {
    case CHK_PENDING: return "Pending";
    case CHK_HASHING: return "Hashing";
    case CHK_HASHED: return "Hashed";
    case CHK_MATCH: return "Match";
    case CHK_MISMATCH: return "Mismatch";
    case CHK_MISSING: return "Missing";
    case CHK_ERROR: return "Error";
    default: return "Pending";
    }
}

int chk_is_abs_path(const char *s)
{
    if (!s || !s[0]) return 0;
    if (s[0] == '/' || s[0] == '\\') return 1;
    return isalpha((unsigned char)s[0]) && s[1] == ':';
}

static int resolve_path_impl(const char *in, int trim_ws, int literal_posix,
                             char *out, size_t cap, char *err, size_t errcap)
{
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    if (!in) in = "";
    if (trim_ws) while (*in && isspace((unsigned char)*in)) in++;
    size_t inlen = strlen(in);
    if (trim_ws) while (inlen > 0 && isspace((unsigned char)in[inlen - 1])) inlen--;
    if (inlen == 0) { set_err(err, errcap, "path is empty"); return -1; }
    if (inlen >= CHK_PATH_MAX * 2) { set_err(err, errcap, "path is too long"); return -1; }
    char tmp[CHK_PATH_MAX * 2];
    memcpy(tmp, in, inlen);
    tmp[inlen] = '\0';
    char expanded[CHK_PATH_MAX * 2];
    if (tmp[0] == '~' && (tmp[1] == '\0' || tmp[1] == '/' || tmp[1] == '\\')) {
        const char *rest = tmp + 1;
        while (*rest == '/' || *rest == '\\') rest++;
        if (*rest) {
            if (pc_path_join(expanded, sizeof(expanded), pc_home_dir(), rest) != 0) {
                set_err(err, errcap, "path is too long");
                return -1;
            }
        } else {
            snprintf(expanded, sizeof(expanded), "%s", pc_home_dir());
        }
    } else {
        snprintf(expanded, sizeof(expanded), "%s", tmp);
    }
    char abs[CHK_PATH_MAX * 2];
    if (pc_path_abs(expanded, abs, sizeof(abs)) != 0) {
        set_err(err, errcap, "path is too long");
        return -1;
    }
    /* An escaped GNU manifest filename on a POSIX host may contain a literal
       backslash; do not turn it into a directory separator there. Windows
       cannot represent such names and still normalizes its separators. */
    int normalize = 1;
#if !defined(__ANDOC_WINDOWS__) && !defined(_WIN32)
    if (literal_posix) normalize = 0;
#endif
    if (normalize) pc_path_slashes(abs);
    char real[CHK_PATH_MAX * 2];
    if (realpath(abs, real)) {
        if (normalize) pc_path_slashes(real);
        if (strlen(real) >= cap) { set_err(err, errcap, "path is too long"); return -1; }
        snprintf(out, cap, "%s", real);
    } else {
        if (strlen(abs) >= cap) { set_err(err, errcap, "path is too long"); return -1; }
        snprintf(out, cap, "%s", abs);
    }
    return 0;
}

int chk_resolve_path(const char *in, char *out, size_t cap, char *err, size_t errcap)
{
#if defined(__ANDOC_WINDOWS__) || defined(_WIN32)
    return resolve_path_impl(in, 1, 0, out, cap, err, errcap);
#else
    /* POSIX filenames may contain a literal backslash. */
    return resolve_path_impl(in, 1, 1, out, cap, err, errcap);
#endif
}

int chk_make_relative(const char *base_dir, const char *path, char *out, size_t cap)
{
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    if (!path) return -1;
    char b[CHK_PATH_MAX * 2];
    snprintf(b, sizeof(b), "%s", base_dir ? base_dir : ".");
    pc_path_slashes(b);
    size_t bl = strlen(b);
    if (bl > 1 && b[bl - 1] == '/') {
        if (!(bl == 3 && b[1] == ':')) { b[--bl] = '\0'; }
    }
    int ci = (bl > 1 && b[1] == ':');
    if (!(bl == 1 && b[0] == '/') && !(bl == 3 && b[1] == ':' && b[2] == '/')) {
        if (bl + 1 < sizeof(b)) { b[bl++] = '/'; b[bl] = '\0'; }
    }
    int match = ci ? (strncasecmp(path, b, bl) == 0) : (strncmp(path, b, bl) == 0);
    if (match && path[bl]) {
        snprintf(out, cap, "%s", path + bl);
        return 0;
    }
    snprintf(out, cap, "%s", path);
    return 0;
}

void chk_list_set_base(ChkList *l, const char *dir)
{
    if (!l) return;
    char b[CHK_PATH_MAX];
    if (dir && dir[0]) snprintf(b, sizeof(b), "%s", dir);
    else snprintf(b, sizeof(b), ".");
    pc_path_slashes(b);
    snprintf(l->base_dir, sizeof(l->base_dir), "%s", b);
    char rel[CHK_PATH_MAX];
    for (int i = 0; i < l->n; i++) {
        chk_make_relative(l->base_dir, l->v[i].path, rel, sizeof(rel));
        free(l->v[i].rel);
        l->v[i].rel = dup_str(rel);
        if (!l->v[i].rel) l->v[i].rel = dup_str("");
    }
}

void chk_list_init(ChkList *l)
{
    if (!l) return;
    memset(l, 0, sizeof(*l));
    char cwd[CHK_PATH_MAX];
    if (getcwd(cwd, sizeof(cwd))) {
        pc_path_slashes(cwd);
        snprintf(l->base_dir, sizeof(l->base_dir), "%s", cwd);
    } else {
        snprintf(l->base_dir, sizeof(l->base_dir), ".");
    }
}

void chk_list_clear(ChkList *l)
{
    if (!l) return;
    for (int i = 0; i < l->n; i++) {
        free(l->v[i].path);
        free(l->v[i].rel);
    }
    free(l->v);
    l->v = NULL;
    l->n = 0;
    l->cap = 0;
}

void chk_list_free(ChkList *l)
{
    if (!l) return;
    chk_list_clear(l);
    l->base_dir[0] = '\0';
}

static ChkEntry *list_new(ChkList *l)
{
    if (l->n >= CHK_MAX_ENTRIES) return NULL;
    if (l->n == l->cap) {
        int ncap = l->cap ? l->cap * 2 : 32;
        if (ncap > CHK_MAX_ENTRIES) ncap = CHK_MAX_ENTRIES;
        ChkEntry *nv = (ChkEntry *)realloc(l->v, sizeof(ChkEntry) * (size_t)ncap);
        if (!nv) return NULL;
        l->v = nv;
        l->cap = ncap;
    }
    ChkEntry *e = &l->v[l->n];
    memset(e, 0, sizeof(*e));
    e->expected_algo = -1;
    e->actual_algo = -1;
    e->status = CHK_PENDING;
    return e;
}

/* Add an entry from a resolved path. allow_dup=1 keeps duplicate manifest
 * lines; allow_dup=0 skips duplicates for added targets. require_exists=1
 * rejects missing/non-regular paths. Returns 1 added, 0 duplicate, -1 error. */
static int list_add_resolved(ChkList *l, const char *abs, int allow_dup,
                             int require_exists, char *err, size_t errcap)
{
    if (!allow_dup) {
        for (int i = 0; i < l->n; i++) {
            if (strcmp(l->v[i].path, abs) == 0) return 0;
        }
    }
    struct stat st;
    int exists = 0;
    uint64_t size = 0;
    int64_t mtime = 0;
    if (stat(abs, &st) == 0) {
        exists = 1;
        size = (uint64_t)st.st_size;
        mtime = (int64_t)st.st_mtime;
    } else if (require_exists) {
        set_err(err, errcap, "cannot access %s: %s", abs, strerror(errno));
        return -1;
    }
    if (exists && !S_ISREG(st.st_mode)) {
        if (require_exists) {
            set_err(err, errcap, "%s is not a regular file", abs);
            return -1;
        }
        exists = 0;
    }
    if (l->n >= CHK_MAX_ENTRIES) {
        set_err(err, errcap, "too many files (maximum %d)", CHK_MAX_ENTRIES);
        return -1;
    }
    ChkEntry *e = list_new(l);
    if (!e) { set_err(err, errcap, "out of memory adding files"); return -1; }
    e->path = dup_str(abs);
    char rel[CHK_PATH_MAX];
    chk_make_relative(l->base_dir, abs, rel, sizeof(rel));
    e->rel = dup_str(rel);
    if (!e->path || !e->rel) {
        free(e->path); free(e->rel);
        set_err(err, errcap, "out of memory adding files");
        return -1;
    }
    e->size = size;
    e->mtime = mtime;
    e->exists = exists;
    l->n++;
    return 1;
}

int chk_list_add_file(ChkList *l, const char *path, char *err, size_t errcap)
{
    if (!l) return -1;
    char full[CHK_PATH_MAX];
    if (chk_resolve_path(path, full, sizeof(full), err, errcap) != 0) return -1;
    int rc = list_add_resolved(l, full, 0, 1, err, errcap);
    return rc < 0 ? -1 : 0;
}

static int name_cmp(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int walk_dir(ChkList *l, const char *dir, int depth, int *added,
                    char *err, size_t errcap)
{
    if (depth > 32) return 0;
    DIR *dp = opendir(dir);
    if (!dp) {
        set_err(err, errcap, "cannot read folder %s: %s", dir, strerror(errno));
        return -1;
    }
    char **names = NULL;
    int n = 0, cap = 0;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (n == cap) {
            int ncap = cap ? cap * 2 : 32;
            char **nn = (char **)realloc(names, sizeof(char *) * (size_t)ncap);
            if (!nn) {
                closedir(dp);
                for (int i = 0; i < n; i++) free(names[i]);
                free(names);
                set_err(err, errcap, "out of memory listing folder");
                return -1;
            }
            names = nn;
            cap = ncap;
        }
        names[n] = dup_str(de->d_name);
        if (!names[n]) { closedir(dp); for (int i = 0; i < n; i++) free(names[i]); free(names); set_err(err, errcap, "out of memory listing folder"); return -1; }
        n++;
    }
    closedir(dp);
    qsort(names, (size_t)n, sizeof(char *), name_cmp);
    int rc = 0;
    for (int i = 0; i < n && rc == 0; i++) {
        char full[CHK_PATH_MAX * 2];
        if (pc_path_join(full, sizeof(full), dir, names[i]) != 0) {
            set_err(err, errcap, "path is too long");
            rc = -1;
            break;
        }
        pc_path_slashes(full);
        struct stat st;
        if (lstat(full, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) continue;
        if (S_ISDIR(st.st_mode)) {
            rc = walk_dir(l, full, depth + 1, added, err, errcap);
            continue;
        }
        if (!S_ISREG(st.st_mode)) continue;
        int a = list_add_resolved(l, full, 0, 1, err, errcap);
        if (a < 0) { rc = -1; break; }
        if (a == 1 && added) (*added)++;
    }
    for (int i = 0; i < n; i++) free(names[i]);
    free(names);
    return rc;
}

int chk_list_add_target(ChkList *l, const char *raw_path, int *added, char *err, size_t errcap)
{
    if (!l) return -1;
    char full[CHK_PATH_MAX];
    if (chk_resolve_path(raw_path, full, sizeof(full), err, errcap) != 0) return -1;
    struct stat st;
    if (stat(full, &st) != 0) {
        set_err(err, errcap, "cannot access %s: %s", full, strerror(errno));
        return -1;
    }
    if (S_ISREG(st.st_mode)) {
        int a = list_add_resolved(l, full, 0, 1, err, errcap);
        if (a < 0) return -1;
        if (a == 1 && added) (*added)++;
        return 0;
    }
    if (S_ISDIR(st.st_mode)) return walk_dir(l, full, 0, added, err, errcap);
    set_err(err, errcap, "%s is not a regular file or folder", full);
    return -1;
}

void chk_entry_refresh(ChkEntry *e)
{
    if (!e) return;
    if (e->status == CHK_MISSING || e->status == CHK_ERROR || e->status == CHK_HASHING) return;
    if (e->actual[0]) {
        if (e->expected[0] && e->expected_algo == e->actual_algo)
            e->status = (strcmp(e->expected, e->actual) == 0) ? CHK_MATCH : CHK_MISMATCH;
        else
            e->status = CHK_HASHED;
    } else {
        e->status = CHK_PENDING;
    }
}

int chk_entry_reuse_if_unchanged(ChkEntry *e, int want_algo)
{
    if (!e || !e->path || !e->actual[0] || e->actual_algo != want_algo) return 0;
    struct stat st;
    if (stat(e->path, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    if (e->size != (uint64_t)st.st_size || e->mtime != (int64_t)st.st_mtime) return 0;
    e->reused = 1;
    e->exists = 1;
    e->error[0] = '\0';
    e->status = CHK_HASHED;
    chk_entry_refresh(e);
    return 1;
}

void chk_entry_apply_actual(ChkEntry *e, int algo, const char *hex)
{
    if (!e) return;
    snprintf(e->actual, sizeof(e->actual), "%s", hex ? hex : "");
    chk_hex_lower(e->actual);
    e->actual_algo = algo;
    e->error[0] = '\0';
    e->exists = 1;
    e->status = CHK_HASHED;
    chk_entry_refresh(e);
}

void chk_entry_apply_missing(ChkEntry *e, const char *msg)
{
    if (!e) return;
    e->actual[0] = '\0';
    e->actual_algo = -1;
    e->exists = 0;
    e->status = CHK_MISSING;
    snprintf(e->error, sizeof(e->error), "%s", msg && msg[0] ? msg : "file not found");
}

void chk_entry_apply_error(ChkEntry *e, const char *msg, int exists)
{
    if (!e) return;
    e->actual[0] = '\0';
    e->actual_algo = -1;
    e->exists = exists;
    e->status = CHK_ERROR;
    snprintf(e->error, sizeof(e->error), "%s", msg && msg[0] ? msg : "read error");
}

void chk_list_summary(const ChkList *l, int *matched, int *mismatched, int *missing,
                      int *errors, int *hashed, int *pending)
{
    int m = 0, mm = 0, mi = 0, er = 0, ha = 0, pe = 0;
    if (l) {
        for (int i = 0; i < l->n; i++) {
            switch (l->v[i].status) {
            case CHK_MATCH: m++; break;
            case CHK_MISMATCH: mm++; break;
            case CHK_MISSING: mi++; break;
            case CHK_ERROR: er++; break;
            case CHK_HASHED: ha++; break;
            default: pe++; break;
            }
        }
    }
    if (matched) *matched = m;
    if (mismatched) *mismatched = mm;
    if (missing) *missing = mi;
    if (errors) *errors = er;
    if (hashed) *hashed = ha;
    if (pending) *pending = pe;
}

int chk_hash_entry(ChkEntry *e, int algo, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!e || !e->path) return -1;
    e->actual[0] = '\0';
    e->actual_algo = -1;
    e->error[0] = '\0';
    e->status = CHK_HASHING;
    if (algo < CHK_MD5 || algo > CHK_SHA512) algo = CHK_SHA256;
    char hex[129], e2[160] = "";
    uint64_t size = 0;
    int64_t mtime = 0;
    if (chk_hash_file(e->path, algo, hex, &size, &mtime, e2, sizeof(e2)) != 0) {
        struct stat st;
        int exists = (stat(e->path, &st) == 0);
        if (!exists) chk_entry_apply_missing(e, e2[0] ? e2 : "file not found");
        else chk_entry_apply_error(e, e2[0] ? e2 : "read error", exists);
        if (err && errcap) snprintf(err, errcap, "%s", e->error);
        return -1;
    }
    e->size = size;
    e->mtime = mtime;
    e->exists = 1;
    chk_entry_apply_actual(e, algo, hex);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Manifests                                                           */
/* ------------------------------------------------------------------ */

int chk_manifest_load(ChkList *l, const char *path, char *err, size_t errcap)
{
    if (!l) return -1;
    char full[CHK_PATH_MAX];
    if (chk_resolve_path(path, full, sizeof(full), err, errcap) != 0) return -1;
    size_t len = 0;
    unsigned char *data = pc_read_file(full, CHK_MANIFEST_MAX, &len, err, errcap);
    if (!data) return -1;
    char base[CHK_PATH_MAX];
    pc_dirname(full, base, sizeof(base));
    ChkList tmp;
    chk_list_init(&tmp);
    chk_list_set_base(&tmp, base);
    size_t pos = 0;
    if (len >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) pos = 3;
    int lineno = 0;
    int rc = 0;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && data[pos] != '\n') pos++;
        size_t end = pos;
        if (pos < len && data[pos] == '\n') pos++;
        lineno++;
        if (end > start && data[end - 1] == '\r') end--;
        size_t ls = start;
        while (ls < end && (data[ls] == ' ' || data[ls] == '\t')) ls++;
        if (ls >= end) continue;
        if (data[ls] == '#') continue;
        /* GNU coreutils prefixes the digest with '\' when the filename needed
           escaping, then encodes backslash/newline/CR as \\, \n and \r. */
        int escaped = 0;
        if (data[ls] == '\\') { escaped = 1; ls++; }
        size_t hs = ls;
        size_t he = hs;
        while (he < end && isxdigit((unsigned char)data[he])) he++;
        size_t hlen = he - hs;
        int algo = chk_algo_from_hex_len(hlen);
        if (algo < 0 || he >= end || data[he] != ' ') {
            set_err(err, errcap, "line %d: expected a 32/40/64/128-character hex digest followed by a space", lineno);
            rc = -1;
            break;
        }
        size_t ps = he + 1;
        if (ps < end && data[ps] == '*') ps++;
        else if (ps < end && data[ps] == ' ') ps++;
        else {
            set_err(err, errcap, "line %d: malformed digest separator", lineno);
            rc = -1;
            break;
        }
        if (ps >= end) {
            set_err(err, errcap, "line %d: missing filename", lineno);
            rc = -1;
            break;
        }
        char pbuf[CHK_PATH_MAX];
        size_t plen = 0;
        if (!escaped) {
            plen = end - ps;
            if (plen >= CHK_PATH_MAX) {
                set_err(err, errcap, "line %d: path is too long", lineno);
                rc = -1;
                break;
            }
            memcpy(pbuf, data + ps, plen);
            pbuf[plen] = '\0';
        } else {
            for (size_t k = ps; k < end; k++) {
                unsigned char ch = data[k];
                if (ch == '\\') {
                    if (++k >= end) {
                        set_err(err, errcap, "line %d: trailing backslash in escaped filename", lineno);
                        rc = -1;
                        break;
                    }
                    ch = data[k];
                    if (ch == '\\') ch = '\\';
                    else if (ch == 'n') ch = '\n';
                    else if (ch == 'r') ch = '\r';
                    else {
                        set_err(err, errcap, "line %d: invalid escape '\\%c' in filename", lineno, ch);
                        rc = -1;
                        break;
                    }
                }
                if (plen + 1 >= sizeof(pbuf)) {
                    set_err(err, errcap, "line %d: path is too long", lineno);
                    rc = -1;
                    break;
                }
                pbuf[plen++] = (char)ch;
            }
            if (rc != 0) break;
            pbuf[plen] = '\0';
        }
        char joined[CHK_PATH_MAX * 2];
        if (chk_is_abs_path(pbuf)) snprintf(joined, sizeof(joined), "%s", pbuf);
        else if (pc_path_join(joined, sizeof(joined), base, pbuf) != 0) {
            set_err(err, errcap, "line %d: path is too long", lineno);
            rc = -1;
            break;
        }
        char abs[CHK_PATH_MAX], e2[200] = "";
        /* Decoded manifest names are literal: do not trim trailing whitespace
           (a GNU-escaped filename may legitimately end in \n or \r). */
        if (resolve_path_impl(joined, 0, escaped, abs, sizeof(abs), e2, sizeof(e2)) != 0) {
            set_err(err, errcap, "line %d: %s", lineno, e2);
            rc = -1;
            break;
        }
        int a = list_add_resolved(&tmp, abs, 1, 0, err, errcap);
        if (a < 0) { rc = -1; break; }
        ChkEntry *e = &tmp.v[tmp.n - 1];
        char hx[129];
        memcpy(hx, data + hs, hlen);
        hx[hlen] = '\0';
        chk_hex_lower(hx);
        snprintf(e->expected, sizeof(e->expected), "%s", hx);
        e->expected_algo = algo;
        e->status = CHK_PENDING;
    }
    free(data);
    if (rc != 0) {
        chk_list_free(&tmp);
        return -1;
    }
    chk_list_free(l);
    *l = tmp;
    return 0;
}

char *chk_manifest_build(const ChkList *l, const char *target_path, size_t *out_len,
                         char *err, size_t errcap)
{
    if (out_len) *out_len = 0;
    if (!l) return NULL;
    char full[CHK_PATH_MAX], e2[200] = "";
    if (chk_resolve_path(target_path, full, sizeof(full), e2, sizeof(e2)) != 0) {
        set_err(err, errcap, "%s", e2[0] ? e2 : "invalid manifest path");
        return NULL;
    }
    char base[CHK_PATH_MAX];
    pc_dirname(full, base, sizeof(base));
    PcBuf b;
    pc_buf_init(&b);
    for (int i = 0; i < l->n; i++) {
        const ChkEntry *e = &l->v[i];
        const char *digest = e->actual[0] ? e->actual : e->expected;
        if (!digest[0]) {
            pc_buf_free(&b);
            set_err(err, errcap, "no digest for %s (hash files before saving)", e->rel ? e->rel : e->path);
            return NULL;
        }
        char rel[CHK_PATH_MAX];
        chk_make_relative(base, e->path, rel, sizeof(rel));
        /* Match GNU coreutils: a path needing escapes gets a leading '\' on
           the line and backslash/newline/CR become \\, \n and \r. */
        int escaped = strpbrk(rel, "\\\n\r") != NULL;
        if (escaped) pc_buf_appendc(&b, '\\');
        pc_buf_append(&b, digest, strlen(digest));
        pc_buf_append(&b, "  ", 2);
        if (!escaped) {
            pc_buf_append(&b, rel, strlen(rel));
        } else {
            for (const unsigned char *q = (const unsigned char *)rel; *q; q++) {
                if (*q == '\\') pc_buf_append(&b, "\\\\", 2);
                else if (*q == '\n') pc_buf_append(&b, "\\n", 2);
                else if (*q == '\r') pc_buf_append(&b, "\\r", 2);
                else pc_buf_appendc(&b, (char)*q);
            }
        }
        pc_buf_appendc(&b, '\n');
    }
    size_t len = 0;
    char *res = pc_buf_take(&b, &len);
    if (!res) res = dup_str("");
    if (!res) { set_err(err, errcap, "out of memory building manifest"); return NULL; }
    if (out_len) *out_len = len;
    return res;
}

int chk_manifest_write(const ChkList *l, const char *path, char *err, size_t errcap)
{
    char full[CHK_PATH_MAX], e2[200] = "";
    if (chk_resolve_path(path, full, sizeof(full), e2, sizeof(e2)) != 0) {
        set_err(err, errcap, "%s", e2[0] ? e2 : "invalid manifest path");
        return -1;
    }
    size_t len = 0;
    char *data = chk_manifest_build(l, full, &len, err, errcap);
    if (!data) return -1;
    int rc = pc_write_file_atomic(full, data, len, err, errcap);
    free(data);
    return rc;
}

int chk_verify_manifest(const char *manifest_path, FILE *out, int *ok, int *failed,
                        int *missing, int *errors, char *err, size_t errcap)
{
    if (ok) *ok = 0;
    if (failed) *failed = 0;
    if (missing) *missing = 0;
    if (errors) *errors = 0;
    ChkList l;
    chk_list_init(&l);
    if (chk_manifest_load(&l, manifest_path, err, errcap) != 0) {
        chk_list_free(&l);
        return -1;
    }
    FILE *fp = out ? out : stdout;
    int nok = 0, nfail = 0, nmiss = 0, nerr = 0;
    for (int i = 0; i < l.n; i++) {
        ChkEntry *e = &l.v[i];
        char e2[200] = "";
        int algo = e->expected_algo >= CHK_MD5 && e->expected_algo <= CHK_SHA512
                       ? e->expected_algo : CHK_SHA256;
        int rc = chk_hash_entry(e, algo, e2, sizeof(e2));
        const char *name = (e->rel && e->rel[0]) ? e->rel : e->path;
        if (rc == 0 && e->status == CHK_MATCH) {
            fprintf(fp, "%s: OK\n", name);
            nok++;
        } else if (e->status == CHK_MISSING) {
            fprintf(fp, "%s: MISSING\n", name);
            nmiss++;
        } else if (e->status == CHK_ERROR) {
            fprintf(fp, "%s: ERROR (%s)\n", name, e->error);
            nerr++;
        } else {
            fprintf(fp, "%s: FAILED\n", name);
            nfail++;
        }
    }
    chk_list_free(&l);
    if (ok) *ok = nok;
    if (failed) *failed = nfail;
    if (missing) *missing = nmiss;
    if (errors) *errors = nerr;
    return 0;
}

int chk_write_manifest_cli(const char *out_path, char **targets, int ntargets, int algo,
                           FILE *print_out, char *err, size_t errcap)
{
    if (ntargets <= 0) {
        set_err(err, errcap, "no input files or folders");
        return -1;
    }
    ChkList l;
    chk_list_init(&l);
    for (int i = 0; i < ntargets; i++) {
        int added = 0;
        if (chk_list_add_target(&l, targets[i], &added, err, errcap) != 0) {
            chk_list_free(&l);
            return -1;
        }
    }
    if (l.n == 0) {
        chk_list_free(&l);
        set_err(err, errcap, "no files matched");
        return -1;
    }
    for (int i = 0; i < l.n; i++) {
        char e2[200] = "";
        if (chk_hash_entry(&l.v[i], algo, e2, sizeof(e2)) != 0) {
            set_err(err, errcap, "%s: %s", l.v[i].rel ? l.v[i].rel : l.v[i].path,
                    e2[0] ? e2 : "hash failed");
            chk_list_free(&l);
            return -1;
        }
    }
    char full[CHK_PATH_MAX], e2[200] = "";
    if (chk_resolve_path(out_path, full, sizeof(full), e2, sizeof(e2)) != 0) {
        set_err(err, errcap, "%s", e2[0] ? e2 : "invalid manifest path");
        chk_list_free(&l);
        return -1;
    }
    size_t len = 0;
    char *data = chk_manifest_build(&l, full, &len, err, errcap);
    if (!data) { chk_list_free(&l); return -1; }
    int rc = pc_write_file_atomic(full, data, len, err, errcap);
    if (rc == 0 && print_out && len > 0) fwrite(data, 1, len, print_out);
    free(data);
    chk_list_free(&l);
    return rc;
}
