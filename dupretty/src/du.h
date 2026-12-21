/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* du.h - disk-usage scan tree, progressive scanner and safe delete helpers. */
#ifndef DU_H
#define DU_H

#include <dirent.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define DU_PATH_MAX 2048
#ifndef DU_MAX_NODES
#define DU_MAX_NODES 100000
#endif
#ifndef DU_MAX_DEPTH
#define DU_MAX_DEPTH 32
#endif

typedef struct {
    char *rel;                /* relative path from root with '/' separators; root is "" */
    const char *name;         /* basename pointer inside rel (root: "") */
    int parent;               /* -1 for root */
    uint64_t size;            /* logical bytes for files; subtree total for folders */
    uint64_t file_count;      /* regular files in subtree (self=1 for files) */
    uint64_t dir_count;       /* folders in subtree including self (1 for dirs) */
    time_t mtime;
    int8_t is_dir;
    int8_t depth;
} DuNode;

typedef struct {
    DuNode *nodes;
    int count, cap;
    int *child_start;         /* count+1 offsets into children (valid after finish) */
    int *children;            /* all non-root node indices grouped by parent, sorted by size desc */
    int *files;               /* regular-file node indices sorted by size desc */
    int nfiles;
    int total_files;
    int total_dirs;           /* excludes root itself */
    char root[DU_PATH_MAX];
    int finalized;
} DuTree;

typedef struct {
    DuTree tree;
    char **q_paths;
    int *q_nodes;
    int q_cap;
    int q_head, q_tail;
    DIR *dir;
    char *dir_path;
    int dir_node;
    int entries_seen;
    int live_files;
    int live_dirs;
    int symlinks_skipped;
    int other_skipped;
    int errors;
    int truncated;
    int done;
    int failed;
    char error[256];
    double started_ms;
    double elapsed_ms;
} DuScan;

void du_scan_init(DuScan *sc);
void du_scan_free(DuScan *sc);
int du_scan_start(DuScan *sc, const char *root, char *err, size_t errcap);
/* Advance the scan by about budget_ms (always makes some progress).
 * Returns 1 when complete (or stopped at a cap), 0 if more work remains, -1 on error. */
int du_scan_step(DuScan *sc, double budget_ms);
/* Aggregate folder totals and build sorted children/files arrays. Call once after completion. */
int du_scan_finish(DuScan *sc);
void du_tree_clear(DuTree *t);

int du_find_rel(const DuTree *t, const char *rel);
int du_path_for_node(const DuTree *t, int node, char *out, size_t cap);
void du_path_for_rel(const char *root, const char *rel, char *out, size_t cap);

typedef struct {
    int files; /* regular files and symlinks removed */
    int dirs;  /* folders removed */
} DuDeleteStats;

/* Recursively delete root/rel without following symlinks. Root itself and ".." are refused. */
int du_delete_rel(const char *root, const char *rel, DuDeleteStats *st,
                  char *err, size_t errcap);

#endif /* DU_H */
