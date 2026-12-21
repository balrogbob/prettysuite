/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* du.c - progressive folder scanner, usage tree aggregation and safe recursive delete. */
#define _GNU_SOURCE
#include "du.h"
#include "pc.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const DuTree *g_sort_tree;

static void seterr(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static int path_join(const char *a, const char *b, char *out, size_t cap)
{
    if (!a) a = "";
    if (!b) b = "";
    size_t la = strlen(a), lb = strlen(b);
    int sep = lb > 0 && la > 0 && a[la - 1] != '/' && a[la - 1] != '\\';
    if (la + (sep ? 1u : 0u) + lb + 1u > cap) return -1;
    memcpy(out, a, la);
    size_t p = la;
    if (sep) out[p++] = '/';
    memcpy(out + p, b, lb);
    out[p + lb] = '\0';
    return 0;
}

void du_path_for_rel(const char *root, const char *rel, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!root) root = "";
    if (!rel || !rel[0]) { snprintf(out, cap, "%s", root); return; }
    if (path_join(root, rel, out, cap) != 0) { out[0] = '\0'; return; }
}

void du_tree_clear(DuTree *t)
{
    if (!t) return;
    for (int i = 0; i < t->count; i++) free(t->nodes[i].rel);
    free(t->nodes);
    free(t->child_start);
    free(t->children);
    free(t->files);
    memset(t, 0, sizeof(*t));
}

void du_scan_init(DuScan *sc)
{
    if (sc) memset(sc, 0, sizeof(*sc));
}

void du_scan_free(DuScan *sc)
{
    if (!sc) return;
    if (sc->dir) closedir(sc->dir);
    free(sc->dir_path);
    for (int i = 0; i < sc->q_tail; i++) free(sc->q_paths[i]);
    free(sc->q_paths);
    free(sc->q_nodes);
    du_tree_clear(&sc->tree);
    memset(sc, 0, sizeof(*sc));
}

static int queue_push(DuScan *sc, const char *path, int node)
{
    if (sc->q_tail >= sc->q_cap) {
        int nc = sc->q_cap ? sc->q_cap * 2 : 64;
        char **np = (char **)realloc(sc->q_paths, (size_t)nc * sizeof(char *));
        if (!np) return -1;
        sc->q_paths = np;
        int *nn = (int *)realloc(sc->q_nodes, (size_t)nc * sizeof(int));
        if (!nn) return -1;
        sc->q_nodes = nn;
        sc->q_cap = nc;
    }
    char *cp = pc_strdup(path);
    if (!cp) return -1;
    sc->q_paths[sc->q_tail] = cp;
    sc->q_nodes[sc->q_tail] = node;
    sc->q_tail++;
    return 0;
}

static int node_add(DuScan *sc, const char *rel, int parent, int is_dir,
                    uint64_t size, time_t mtime, int depth)
{
    DuTree *t = &sc->tree;
    if (t->count >= DU_MAX_NODES) return -2;
    if (t->count >= t->cap) {
        int nc = t->cap ? t->cap * 2 : 128;
        DuNode *nn = (DuNode *)realloc(t->nodes, (size_t)nc * sizeof(DuNode));
        if (!nn) return -1;
        t->nodes = nn;
        t->cap = nc;
    }
    char *r = pc_strdup(rel);
    if (!r) return -1;
    DuNode *n = &t->nodes[t->count];
    memset(n, 0, sizeof(*n));
    n->rel = r;
    const char *slash = strrchr(r, '/');
    n->name = slash ? slash + 1 : r;
    n->parent = parent;
    n->size = size;
    n->mtime = mtime;
    n->is_dir = (int8_t)(is_dir ? 1 : 0);
    n->depth = (int8_t)(depth > 127 ? 127 : depth);
    if (is_dir) { n->file_count = 0; n->dir_count = 1; }
    else { n->file_count = 1; n->dir_count = 0; }
    sc->tree.count++;
    return sc->tree.count - 1;
}

static void scan_stop(DuScan *sc)
{
    if (sc->dir) { closedir(sc->dir); sc->dir = NULL; }
    free(sc->dir_path);
    sc->dir_path = NULL;
    sc->elapsed_ms = pc_now_ms() - sc->started_ms;
    sc->done = 1;
}

int du_scan_start(DuScan *sc, const char *root, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!sc) return -1;
    if (!root || !root[0]) { seterr(err, errcap, "No folder given"); return -1; }
    if (strlen(root) >= DU_PATH_MAX) { seterr(err, errcap, "Path is too long"); return -1; }
    if (!pc_dir_exists(root)) { seterr(err, errcap, "Folder not found: %.300s", root); return -1; }
    DIR *probe = opendir(root);
    if (!probe) {
        seterr(err, errcap, "Cannot read folder %.300s: %.100s", root, strerror(errno));
        return -1;
    }
    closedir(probe);

    memset(sc, 0, sizeof(*sc));
    snprintf(sc->tree.root, sizeof(sc->tree.root), "%s", root);
    if (node_add(sc, "", -1, 1, 0, 0, 0) < 0) {
        seterr(err, errcap, "Out of memory");
        return -1;
    }
    if (queue_push(sc, root, 0) != 0) {
        du_tree_clear(&sc->tree);
        seterr(err, errcap, "Out of memory");
        return -1;
    }
    sc->started_ms = pc_now_ms();
    return 0;
}

int du_scan_step(DuScan *sc, double budget_ms)
{
    if (!sc) return -1;
    if (sc->failed) return -1;
    if (sc->done) return 1;
    double deadline = pc_now_ms() + (budget_ms > 0.0 ? budget_ms : 0.0);
    int processed = 0;

    for (;;) {
        if (!sc->dir) {
            if (sc->q_head >= sc->q_tail) {
                scan_stop(sc);
                return 1;
            }
            sc->dir_path = sc->q_paths[sc->q_head];
            sc->q_paths[sc->q_head] = NULL;
            sc->dir_node = sc->q_nodes[sc->q_head];
            sc->q_head++;
            sc->dir = opendir(sc->dir_path);
            if (!sc->dir) {
                sc->errors++;
                free(sc->dir_path);
                sc->dir_path = NULL;
                continue;
            }
        }
        struct dirent *de = readdir(sc->dir);
        if (!de) {
            closedir(sc->dir);
            sc->dir = NULL;
            free(sc->dir_path);
            sc->dir_path = NULL;
            continue;
        }
        const char *name = de->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        processed++;
        sc->entries_seen++;

        char full[DU_PATH_MAX * 2];
        char rel[DU_PATH_MAX];
        const char *prel = sc->tree.nodes[sc->dir_node].rel;
        if (path_join(sc->dir_path, name, full, sizeof(full)) != 0 ||
            path_join(prel, name, rel, sizeof(rel)) != 0) {
            sc->errors++;
            continue;
        }
        struct stat st;
        if (lstat(full, &st) != 0) { sc->errors++; continue; }
        if (S_ISLNK(st.st_mode)) { sc->symlinks_skipped++; continue; }

        if (S_ISDIR(st.st_mode)) {
            int depth = sc->tree.nodes[sc->dir_node].depth + 1;
            if (depth > DU_MAX_DEPTH) {
                sc->truncated = 1;
                continue;
            }
            int idx = node_add(sc, rel, sc->dir_node, 1, 0, st.st_mtime, depth);
            if (idx == -2) { sc->truncated = 1; scan_stop(sc); return 1; }
            if (idx < 0) {
                sc->failed = 1;
                snprintf(sc->error, sizeof(sc->error), "Out of memory building the folder tree");
                scan_stop(sc);
                return -1;
            }
            if (queue_push(sc, full, idx) != 0) {
                sc->failed = 1;
                snprintf(sc->error, sizeof(sc->error), "Out of memory queuing folders");
                scan_stop(sc);
                return -1;
            }
            sc->live_dirs++;
        } else if (S_ISREG(st.st_mode)) {
            uint64_t sz = st.st_size > 0 ? (uint64_t)st.st_size : 0;
            int idx = node_add(sc, rel, sc->dir_node, 0, sz, st.st_mtime,
                               sc->tree.nodes[sc->dir_node].depth + 1);
            if (idx == -2) { sc->truncated = 1; scan_stop(sc); return 1; }
            if (idx < 0) {
                sc->failed = 1;
                snprintf(sc->error, sizeof(sc->error), "Out of memory building the folder tree");
                scan_stop(sc);
                return -1;
            }
            sc->live_files++;
        } else {
            sc->other_skipped++;
        }

        if ((processed & 31) == 0 && pc_now_ms() >= deadline) {
            sc->elapsed_ms = pc_now_ms() - sc->started_ms;
            return 0;
        }
    }
}

static int node_index_cmp(const void *pa, const void *pb)
{
    int ia = *(const int *)pa;
    int ib = *(const int *)pb;
    const DuNode *a = &g_sort_tree->nodes[ia];
    const DuNode *b = &g_sort_tree->nodes[ib];
    if (a->size != b->size) return a->size > b->size ? -1 : 1;
    return strcmp(a->rel, b->rel);
}

int du_scan_finish(DuScan *sc)
{
    if (!sc || sc->failed) return -1;
    if (!sc->done) return -1;
    DuTree *t = &sc->tree;
    if (t->finalized) return 0;
    if (t->count <= 0) return -1;

    for (int i = t->count - 1; i >= 1; i--) {
        int p = t->nodes[i].parent;
        if (p >= 0 && p < i) {
            t->nodes[p].size += t->nodes[i].size;
            t->nodes[p].file_count += t->nodes[i].file_count;
            t->nodes[p].dir_count += t->nodes[i].dir_count;
        }
    }
    t->total_files = (int)t->nodes[0].file_count;
    t->total_dirs = (int)(t->nodes[0].dir_count - 1);

    int n = t->count;
    int *start = (int *)calloc((size_t)n + 1u, sizeof(int));
    int *pos = (int *)calloc((size_t)n, sizeof(int));
    if (!start || !pos) { free(start); free(pos); return -1; }
    for (int i = 1; i < n; i++) {
        int p = t->nodes[i].parent;
        if (p >= 0 && p < n) start[p + 1]++;
    }
    for (int i = 1; i <= n; i++) start[i] += start[i - 1];
    int total_children = start[n];
    int *children = NULL;
    if (total_children > 0) {
        children = (int *)malloc((size_t)total_children * sizeof(int));
        if (!children) { free(start); free(pos); return -1; }
    }
    memcpy(pos, start, (size_t)n * sizeof(int));
    for (int i = 1; i < n; i++) {
        int p = t->nodes[i].parent;
        if (p >= 0 && p < n) children[pos[p]++] = i;
    }
    free(pos);
    g_sort_tree = t;
    for (int i = 0; i < n; i++) {
        int a = start[i], b = start[i + 1];
        if (b - a > 1) qsort(&children[a], (size_t)(b - a), sizeof(int), node_index_cmp);
    }
    int *files = NULL;
    int nf = 0;
    if (t->total_files > 0) {
        files = (int *)malloc((size_t)t->total_files * sizeof(int));
        if (!files) { free(start); free(children); return -1; }
        for (int i = 1; i < n; i++)
            if (!t->nodes[i].is_dir) files[nf++] = i;
        if (nf > 1) qsort(files, (size_t)nf, sizeof(int), node_index_cmp);
    }
    t->child_start = start;
    t->children = children;
    t->files = files;
    t->nfiles = nf;
    t->finalized = 1;
    return 0;
}

int du_find_rel(const DuTree *t, const char *rel)
{
    if (!t) return -1;
    if (!rel) rel = "";
    if (!rel[0]) return 0;
    for (int i = 1; i < t->count; i++)
        if (!strcmp(t->nodes[i].rel, rel)) return i;
    return -1;
}

int du_path_for_node(const DuTree *t, int node, char *out, size_t cap)
{
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    if (!t || node < 0 || node >= t->count) return -1;
    if (path_join(t->root, t->nodes[node].rel, out, cap) != 0) return -1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Safe recursive delete                                               */
/* ------------------------------------------------------------------ */

static int delete_rec(const char *path, DuDeleteStats *st, char *err, size_t errcap)
{
    struct stat lst;
    if (lstat(path, &lst) != 0) {
        seterr(err, errcap, "Cannot inspect %.300s: %.100s", path, strerror(errno));
        return -1;
    }
    if (S_ISDIR(lst.st_mode)) {
        DIR *d = opendir(path);
        if (!d) {
            seterr(err, errcap, "Cannot read folder %.300s: %.100s", path, strerror(errno));
            return -1;
        }
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char child[DU_PATH_MAX * 2];
            if (path_join(path, de->d_name, child, sizeof(child)) != 0) {
                seterr(err, errcap, "Path is too long under %.250s", path);
                closedir(d);
                return -1;
            }
            if (delete_rec(child, st, err, errcap) != 0) {
                closedir(d);
                return -1;
            }
        }
        closedir(d);
        if (rmdir(path) != 0) {
            seterr(err, errcap, "Cannot remove folder %.300s: %.100s", path, strerror(errno));
            return -1;
        }
        st->dirs++;
        return 0;
    }
    if (unlink(path) != 0) {
        seterr(err, errcap, "Cannot remove %.300s: %.100s", path, strerror(errno));
        return -1;
    }
    st->files++;
    return 0;
}

static int bad_rel(const char *rel)
{
    if (!rel || !rel[0]) return 1;
    if (rel[0] == '/' || rel[0] == '\\') return 1;
    const char *p = rel;
    while (*p) {
        const char *seg = p;
        while (*p && *p != '/' && *p != '\\') p++;
        size_t n = (size_t)(p - seg);
        if (n == 1 && seg[0] == '.') return 1;
        if (n == 2 && seg[0] == '.' && seg[1] == '.') return 1;
        if (*p) p++;
    }
    return 0;
}

int du_delete_rel(const char *root, const char *rel, DuDeleteStats *st,
                  char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (st) { st->files = 0; st->dirs = 0; }
    if (!root || !root[0] || bad_rel(rel)) {
        seterr(err, errcap, "Refusing to delete that path");
        return -1;
    }
    char path[DU_PATH_MAX * 2];
    if (path_join(root, rel, path, sizeof(path)) != 0) {
        seterr(err, errcap, "Path is too long");
        return -1;
    }
    DuDeleteStats local;
    if (!st) st = &local;
    return delete_rec(path, st, err, errcap);
}
