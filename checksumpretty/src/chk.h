/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* chk.h - checksumpretty engine: file entries, recursive walking, manifests,
 * verification and headless CLI helpers. */
#ifndef CHK_CHK_H
#define CHK_CHK_H

#include "hash.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define CHK_PATH_MAX 2048
#define CHK_MAX_ENTRIES 20000
#define CHK_MANIFEST_MAX (16u * 1024u * 1024u)

enum {
    CHK_PENDING = 0,
    CHK_HASHING,
    CHK_HASHED,
    CHK_MATCH,
    CHK_MISMATCH,
    CHK_MISSING,
    CHK_ERROR
};

typedef struct {
    char *path;          /* normalized absolute filesystem path */
    char *rel;           /* display path (relative to the list base dir when possible) */
    uint64_t size;
    int64_t mtime;
    int expected_algo;   /* -1 when there is no expected digest */
    int actual_algo;     /* -1 when no digest has been computed */
    char expected[129];  /* lowercase hex, empty when unknown */
    char actual[129];
    int status;
    int reused;          /* unchanged metadata reused by incremental verify */
    int exists;
    char error[192];
} ChkEntry;

typedef struct {
    ChkEntry *v;
    int n, cap;
    char base_dir[CHK_PATH_MAX];
} ChkList;

void chk_list_init(ChkList *l);
void chk_list_free(ChkList *l);
void chk_list_clear(ChkList *l);
void chk_list_set_base(ChkList *l, const char *dir);
const char *chk_status_text(int status);
void chk_entry_refresh(ChkEntry *e);
/* Incremental verification helper: when e has a digest from a previous
 * verification of want_algo and its regular-file size+mtime still match the
 * cached values, keep that digest, refresh its MATCH/MISMATCH status and mark
 * reused. Returns 1 when reused, 0 when the file must be hashed again. */
int chk_entry_reuse_if_unchanged(ChkEntry *e, int want_algo);
void chk_entry_apply_actual(ChkEntry *e, int algo, const char *hex);
void chk_entry_apply_missing(ChkEntry *e, const char *msg);
void chk_entry_apply_error(ChkEntry *e, const char *msg, int exists);
void chk_list_summary(const ChkList *l, int *matched, int *mismatched, int *missing,
                      int *errors, int *hashed, int *pending);

/* Resolve a path (expands ~, makes absolute, normalizes slashes, uses
 * realpath where available). */
int chk_resolve_path(const char *in, char *out, size_t cap, char *err, size_t errcap);
int chk_make_relative(const char *base_dir, const char *path, char *out, size_t cap);
int chk_is_abs_path(const char *s);

/* Add one regular file without stat-ing it yet is not exposed; add targets
 * (file or recursive folder) and deduplicate existing file entries. */
int chk_list_add_file(ChkList *l, const char *path, char *err, size_t errcap);
int chk_list_add_target(ChkList *l, const char *raw_path, int *added, char *err,
                        size_t errcap);

/* GNU-style checksum manifests: "<hex>  <path>" (also accepts " *" binary
 * marker). Paths are stored relative to the target manifest's directory when
 * inside it, else absolute. Loading resolves relative entries against the
 * manifest's directory. GNU escaped filenames are supported: a leading '\'
 * marks a path whose backslash/newline/CR bytes are written as \\, \n, \r. */
int chk_manifest_load(ChkList *l, const char *path, char *err, size_t errcap);
char *chk_manifest_build(const ChkList *l, const char *target_path, size_t *out_len,
                         char *err, size_t errcap);
int chk_manifest_write(const ChkList *l, const char *path, char *err, size_t errcap);

/* Hash one entry with the given algorithm (also updates size/mtime/status). */
int chk_hash_entry(ChkEntry *e, int algo, char *err, size_t errcap);

/* Headless helpers. chk_verify_manifest returns 0 on success (counts say
 * whether entries matched), -1 if the manifest could not be read. */
int chk_verify_manifest(const char *manifest_path, FILE *out, int *ok, int *failed,
                        int *missing, int *errors, char *err, size_t errcap);
int chk_write_manifest_cli(const char *out_path, char **targets, int ntargets, int algo,
                           FILE *print_out, char *err, size_t errcap);

#endif /* CHK_CHK_H */
