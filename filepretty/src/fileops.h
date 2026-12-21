/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* fileops.h - pure POSIX/libc directory listing and file-operation engine for filepretty. */
#ifndef FILE_OPS_H
#define FILE_OPS_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define FO_NAME_MAX 512

typedef struct {
    char name[FO_NAME_MAX];
    int is_dir;      /* follows symlinks for folder-ness */
    int is_link;
    int hidden;
    uint64_t size;
    time_t mtime;
    uint32_t mode;   /* permission bits, 07777 */
} FEntry;

typedef struct {
    FEntry *items;
    int count, cap;
} FListing;

/* Load a folder into out (old contents must already be freed). Folders sort
 * before files, then case-insensitive by name. Returns 0 on success. */
int fl_load(const char *dir, FListing *out, char *err, size_t errcap);
void fl_free(FListing *l);

/* Small direct operations. All return 0 on success. */
int fo_path_exists(const char *path);
int fo_is_dir(const char *path);
int fo_touch(const char *path, char *err, size_t errcap);
int fo_mkdir(const char *path, char *err, size_t errcap);
int fo_rename(const char *from, const char *to, char *err, size_t errcap);
int fo_chmod(const char *path, unsigned mode, char *err, size_t errcap);

/* Asynchronous copy/move/delete plans, advanced in small steps so the UI can
 * show progress. Create with fo_job_new(), plan into an empty job, then call
 * fo_job_step() until it returns 0 (done) or -1 (error). */
typedef struct FJob FJob;
FJob *fo_job_new(void);
void fo_job_free(FJob *job);

/* Count destination conflicts for copying/moving srcs into dst_dir. Sources
 * that resolve to the same path as their destination are counted in same_count
 * and otherwise ignored. Existing destination files (source is a file) are
 * counted in file_conflicts; existing directories or folder/file mismatches in
 * dir_conflicts. first_conflict receives the first conflicting destination
 * name/path ("" if none). Returns 0 (counts are valid) or -1 on error. */
int fo_copy_check(const char *const *srcs, int nsrcs, const char *dst_dir,
                  int *same_count, int *file_conflicts, int *dir_conflicts,
                  char *first_conflict, size_t first_cap, char *err, size_t errcap);

int fo_job_plan_copy(FJob *job, const char *const *srcs, int nsrcs, const char *dst_dir,
                     int overwrite_files, char *err, size_t errcap);
int fo_job_plan_move(FJob *job, const char *const *srcs, int nsrcs, const char *dst_dir,
                     int overwrite_files, char *err, size_t errcap);
int fo_job_plan_delete(FJob *job, const char *const *paths, int npaths,
                       char *err, size_t errcap);

/* Returns 1 while work remains, 0 when the whole job is finished, -1 on error.
 * max_bytes bounds copy work performed by this call. */
int fo_job_step(FJob *job, size_t max_bytes, char *err, size_t errcap);
int fo_job_is_empty(const FJob *job);

void fo_job_progress(const FJob *job, int *op_index, int *op_total,
                     int *files_done, int *files_total,
                     uint64_t *bytes_done, uint64_t *bytes_total,
                     const char **current_path);

#endif /* FILE_OPS_H */
