/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* dircmp.c - recursive directory/file comparison for diffpretty. */
#define _GNU_SOURCE
#include "dircmp.h"
#include "pc.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#define DD_PATH_MAX 4096
#define DD_MAX_DEPTH 64
#define DD_MAX_ENTRIES 100000

static void seterr(char *err, size_t errcap, const char *fmt, ...)
{
    if (!err || errcap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errcap, fmt, ap);
    va_end(ap);
}

typedef struct {
    char **v;
    int n, cap;
} Names;

static void names_free(Names *nl)
{
    for (int i = 0; i < nl->n; i++) free(nl->v[i]);
    free(nl->v);
    memset(nl, 0, sizeof(*nl));
}

static int name_cmp(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int read_names(const char *dir, Names *nl, char *err, size_t errcap)
{
    memset(nl, 0, sizeof(*nl));
    DIR *d = opendir(dir);
    if (!d) {
        seterr(err, errcap, "Cannot open folder %s: %s", dir, strerror(errno));
        return -1;
    }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (!name || !strcmp(name, ".") || !strcmp(name, "..")) continue;
        if (nl->n >= nl->cap) {
            int nc = nl->cap ? nl->cap * 2 : 32;
            char **nv = (char **)realloc(nl->v, (size_t)nc * sizeof(char *));
            if (!nv) { closedir(d); names_free(nl); seterr(err, errcap, "Out of memory"); return -1; }
            nl->v = nv; nl->cap = nc;
        }
        char *copy = pc_strdup(name);
        if (!copy) { closedir(d); names_free(nl); seterr(err, errcap, "Out of memory"); return -1; }
        nl->v[nl->n++] = copy;
    }
    closedir(d);
    if (nl->n > 1) qsort(nl->v, (size_t)nl->n, sizeof(char *), name_cmp);
    return 0;
}

static int make_rel(const char *parent, const char *name, char *out, size_t cap)
{
    if (!parent || !parent[0]) {
        if (strlen(name) >= cap) return -1;
        strcpy(out, name);
        return 0;
    }
    int n = snprintf(out, cap, "%s/%s", parent, name);
    return (n < 0 || (size_t)n >= cap) ? -1 : 0;
}

static int make_abs(const char *dir, const char *name, char *out, size_t cap)
{
    return pc_path_join(out, cap, dir, name) == 0 ? 0 : -1;
}

static int entry_push(DDList *out, const char *rel, int status, int ldir, int rdir,
                      uint64_t lsize, uint64_t rsize, char *err, size_t errcap)
{
    if (out->count >= DD_MAX_ENTRIES) {
        seterr(err, errcap, "Too many differing files to list (limit %d)", DD_MAX_ENTRIES);
        return -1;
    }
    if (out->count >= out->cap) {
        int nc = out->cap ? out->cap * 2 : 64;
        DDEntry *ni = (DDEntry *)realloc(out->items, (size_t)nc * sizeof(DDEntry));
        if (!ni) { seterr(err, errcap, "Out of memory"); return -1; }
        out->items = ni; out->cap = nc;
    }
    DDEntry *e = &out->items[out->count++];
    memset(e, 0, sizeof(*e));
    snprintf(e->rel, sizeof(e->rel), "%s", rel);
    e->status = status;
    e->left_is_dir = ldir;
    e->right_is_dir = rdir;
    e->left_size = lsize;
    e->right_size = rsize;
    if (status == DD_CHANGED) out->n_changed++;
    else if (status == DD_ONLY_LEFT) out->n_only_left++;
    else if (status == DD_ONLY_RIGHT) out->n_only_right++;
    else if (status == DD_TYPE) out->n_type++;
    return 0;
}

static int compare_file_contents(const char *lp, const char *rp,
                                 const struct stat *ls, const struct stat *rs, int *same)
{
    *same = 0;
    if (!S_ISREG(ls->st_mode) || !S_ISREG(rs->st_mode)) {
        /* Symlinks and special files are reported conservatively as differing. */
        *same = 0;
        return 0;
    }
    if (ls->st_size != rs->st_size) return 0;
    FILE *a = fopen(lp, "rb"), *b = fopen(rp, "rb");
    if (!a || !b) { if (a) fclose(a); if (b) fclose(b); return 0; }
    unsigned char ba[65536], bb[65536];
    int eq = 1;
    for (;;) {
        size_t na = fread(ba, 1, sizeof(ba), a);
        size_t nb = fread(bb, 1, sizeof(bb), b);
        if (na != nb || (na > 0 && memcmp(ba, bb, na) != 0)) { eq = 0; break; }
        if (na < sizeof(ba)) break;
    }
    fclose(a); fclose(b);
    *same = eq;
    return 0;
}

static int only_tree(DDList *out, const char *rel, const char *abs, int is_left,
                     int depth, char *err, size_t errcap)
{
    if (depth > DD_MAX_DEPTH) { seterr(err, errcap, "Folder nesting is too deep: %s", abs); return -1; }
    struct stat st;
    if (lstat(abs, &st) != 0) {
        seterr(err, errcap, "Cannot inspect %s: %s", abs, strerror(errno));
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        Names nl;
        if (read_names(abs, &nl, err, errcap) != 0) return -1;
        for (int i = 0; i < nl.n; i++) {
            char cr[DD_REL_MAX], ca[DD_PATH_MAX];
            if (make_rel(rel, nl.v[i], cr, sizeof(cr)) != 0 ||
                make_abs(abs, nl.v[i], ca, sizeof(ca)) != 0) {
                names_free(&nl);
                seterr(err, errcap, "Path is too long");
                return -1;
            }
            if (only_tree(out, cr, ca, is_left, depth + 1, err, errcap) != 0) {
                names_free(&nl);
                return -1;
            }
        }
        names_free(&nl);
        return 0;
    }
    uint64_t sz = (uint64_t)(st.st_size > 0 ? st.st_size : 0);
    return entry_push(out, rel, is_left ? DD_ONLY_LEFT : DD_ONLY_RIGHT,
                      is_left ? 0 : 0, 0,
                      is_left ? sz : 0, is_left ? 0 : sz, err, errcap);
}

static int compare_dir(DDList *out, const char *rel, const char *ldir, const char *rdir,
                       int depth, char *err, size_t errcap)
{
    if (depth > DD_MAX_DEPTH) { seterr(err, errcap, "Folder nesting is too deep: %s", rel); return -1; }
    Names ln, rn;
    if (read_names(ldir, &ln, err, errcap) != 0) return -1;
    if (read_names(rdir, &rn, err, errcap) != 0) { names_free(&ln); return -1; }
    int i = 0, j = 0, rc = 0;
    while (i < ln.n || j < rn.n) {
        const char *name;
        int inL = 0, inR = 0;
        if (i < ln.n && (j >= rn.n || strcmp(ln.v[i], rn.v[j]) < 0)) { name = ln.v[i++]; inL = 1; }
        else if (j < rn.n && (i >= ln.n || strcmp(ln.v[i], rn.v[j]) > 0)) { name = rn.v[j++]; inR = 1; }
        else { name = ln.v[i]; i++; j++; inL = inR = 1; }
        char cr[DD_REL_MAX], lp[DD_PATH_MAX], rp[DD_PATH_MAX];
        if (make_rel(rel, name, cr, sizeof(cr)) != 0 ||
            make_abs(ldir, name, lp, sizeof(lp)) != 0 ||
            make_abs(rdir, name, rp, sizeof(rp)) != 0) {
            seterr(err, errcap, "Path is too long");
            rc = -1;
            break;
        }
        if (inL && inR) {
            struct stat ls, rs;
            if (lstat(lp, &ls) != 0 || lstat(rp, &rs) != 0) {
                seterr(err, errcap, "Cannot inspect %s: %s", name, strerror(errno));
                rc = -1;
                break;
            }
            int lisdir = S_ISDIR(ls.st_mode), risdir = S_ISDIR(rs.st_mode);
            if (lisdir && risdir) {
                if (compare_dir(out, cr, lp, rp, depth + 1, err, errcap) != 0) { rc = -1; break; }
                continue;
            }
            if (lisdir != risdir) {
                uint64_t lsz = (uint64_t)(ls.st_size > 0 ? ls.st_size : 0);
                uint64_t rsz = (uint64_t)(rs.st_size > 0 ? rs.st_size : 0);
                if (entry_push(out, cr, DD_TYPE, lisdir, risdir, lsz, rsz, err, errcap) != 0) { rc = -1; break; }
                continue;
            }
            int same = 0;
            compare_file_contents(lp, rp, &ls, &rs, &same);
            if (same) { out->n_same++; continue; }
            uint64_t lsz = (uint64_t)(ls.st_size > 0 ? ls.st_size : 0);
            uint64_t rsz = (uint64_t)(rs.st_size > 0 ? rs.st_size : 0);
            if (entry_push(out, cr, DD_CHANGED, 0, 0, lsz, rsz, err, errcap) != 0) { rc = -1; break; }
        } else if (inL) {
            if (only_tree(out, cr, lp, 1, depth + 1, err, errcap) != 0) { rc = -1; break; }
        } else {
            if (only_tree(out, cr, rp, 0, depth + 1, err, errcap) != 0) { rc = -1; break; }
        }
    }
    names_free(&ln);
    names_free(&rn);
    return rc;
}

static int entry_cmp(const void *pa, const void *pb)
{
    const DDEntry *a = (const DDEntry *)pa, *b = (const DDEntry *)pb;
    return strcmp(a->rel, b->rel);
}

int ddir_compare(const char *left_dir, const char *right_dir, DDList *out,
                 char *err, size_t errcap)
{
    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    if (!left_dir || !left_dir[0] || !right_dir || !right_dir[0]) {
        seterr(err, errcap, "Two folders are required");
        return -1;
    }
    if (compare_dir(out, "", left_dir, right_dir, 0, err, errcap) != 0) {
        ddir_free(out);
        return -1;
    }
    if (out->count > 1) qsort(out->items, (size_t)out->count, sizeof(DDEntry), entry_cmp);
    return 0;
}

void ddir_free(DDList *l)
{
    if (!l) return;
    free(l->items);
    memset(l, 0, sizeof(*l));
}

const char *ddir_status_label(int status)
{
    switch (status) {
    case DD_CHANGED: return "changed";
    case DD_ONLY_LEFT: return "only left";
    case DD_ONLY_RIGHT: return "only right";
    case DD_TYPE: return "type";
    default: return "?";
    }
}
