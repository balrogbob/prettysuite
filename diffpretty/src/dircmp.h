/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* dircmp.h - recursive directory comparison for diffpretty. */
#ifndef DIRCMP_H
#define DIRCMP_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    DD_CHANGED = 0,
    DD_ONLY_LEFT,
    DD_ONLY_RIGHT,
    DD_TYPE
} DDStatus;

#define DD_REL_MAX 1024

typedef struct {
    char rel[DD_REL_MAX];
    int status;
    int left_is_dir, right_is_dir;
    uint64_t left_size, right_size;
} DDEntry;

typedef struct {
    DDEntry *items;
    int count, cap;
    int n_changed, n_only_left, n_only_right, n_type, n_same;
} DDList;

/* Recursively compare two folders. Only differing / one-sided / type-mismatch
 * files are stored; identical files are counted in n_same. Empty folders and
 * identical folder trees produce an empty item list. Returns 0 on success. */
int ddir_compare(const char *left_dir, const char *right_dir, DDList *out,
                 char *err, size_t errcap);
void ddir_free(DDList *l);
const char *ddir_status_label(int status);

#endif /* DIRCMP_H */
