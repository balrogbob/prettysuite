/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* fileops.c - directory listing and planned copy/move/delete jobs for filepretty. */
#define _GNU_SOURCE
#include "fileops.h"
#include "pc.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define FO_PATH_MAX 4096
#define FO_MAX_DEPTH 64

static void seterr(char *err, size_t errcap, const char *fmt, ...)
{
    if (!err || errcap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errcap, fmt, ap);
    va_end(ap);
}

static int ci_cmp(const char *a, const char *b)
{
    for (;;) {
        unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
        int la = tolower(ca), lb = tolower(cb);
        if (la != lb) return la - lb;
        if (!ca) return 0;
    }
}

static int entry_cmp(const void *pa, const void *pb)
{
    const FEntry *a = (const FEntry *)pa, *b = (const FEntry *)pb;
    if (a->is_dir != b->is_dir) return a->is_dir ? -1 : 1;
    int c = ci_cmp(a->name, b->name);
    if (c) return c;
    return strcmp(a->name, b->name);
}

static int join_path(char *out, size_t cap, const char *a, const char *b,
                     char *err, size_t errcap)
{
    if (pc_path_join(out, cap, a, b) != 0) {
        seterr(err, errcap, "path is too long");
        return -1;
    }
    return 0;
}

int fl_load(const char *dir, FListing *out, char *err, size_t errcap)
{
    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    if (!dir || !dir[0]) { seterr(err, errcap, "no folder path"); return -1; }
    DIR *d = opendir(dir);
    if (!d) { seterr(err, errcap, "cannot open folder %s: %s", dir, strerror(errno)); return -1; }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (!name || !strcmp(name, ".") || !strcmp(name, "..")) continue;
        size_t nl = strlen(name);
        if (nl == 0 || nl >= FO_NAME_MAX) continue;
        char full[FO_PATH_MAX];
        if (join_path(full, sizeof(full), dir, name, err, errcap) != 0) {
            closedir(d);
            fl_free(out);
            return -1;
        }
        struct stat lst, st;
        if (lstat(full, &lst) != 0) continue;
        int is_link = S_ISLNK(lst.st_mode);
        int is_dir = S_ISDIR(lst.st_mode);
        if (is_link && stat(full, &st) == 0) is_dir = S_ISDIR(st.st_mode);
        else st = lst;
        if (out->count >= out->cap) {
            int nc = out->cap ? out->cap * 2 : 32;
            FEntry *ni = (FEntry *)realloc(out->items, (size_t)nc * sizeof(FEntry));
            if (!ni) {
                closedir(d);
                fl_free(out);
                seterr(err, errcap, "out of memory");
                return -1;
            }
            out->items = ni;
            out->cap = nc;
        }
        FEntry *e = &out->items[out->count++];
        memset(e, 0, sizeof(*e));
        memcpy(e->name, name, nl + 1u);
        e->is_dir = is_dir;
        e->is_link = is_link;
        e->hidden = name[0] == '.';
        e->size = is_dir ? 0u : (uint64_t)(st.st_size > 0 ? st.st_size : 0);
        e->mtime = st.st_mtime;
        e->mode = (uint32_t)(st.st_mode & 07777);
    }
    closedir(d);
    if (out->count > 1) qsort(out->items, (size_t)out->count, sizeof(FEntry), entry_cmp);
    return 0;
}

void fl_free(FListing *l)
{
    if (!l) return;
    free(l->items);
    l->items = NULL;
    l->count = l->cap = 0;
}

int fo_path_exists(const char *path)
{
    struct stat st;
    return path && path[0] && stat(path, &st) == 0;
}

int fo_is_dir(const char *path)
{
    struct stat st;
    return path && path[0] && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int fo_touch(const char *path, char *err, size_t errcap)
{
    FILE *f = fopen(path, "ab");
    if (!f) { seterr(err, errcap, "cannot create %s: %s", path, strerror(errno)); return -1; }
    if (fclose(f) != 0) { seterr(err, errcap, "cannot finish creating %s: %s", path, strerror(errno)); return -1; }
    return 0;
}

int fo_mkdir(const char *path, char *err, size_t errcap)
{
    if (mkdir(path, 0755) != 0) {
        if (errno == EEXIST) seterr(err, errcap, "already exists: %s", path);
        else seterr(err, errcap, "cannot create folder %s: %s", path, strerror(errno));
        return -1;
    }
    return 0;
}

int fo_rename(const char *from, const char *to, char *err, size_t errcap)
{
    if (rename(from, to) != 0) {
        seterr(err, errcap, "cannot rename %s to %s: %s", from, to, strerror(errno));
        return -1;
    }
    return 0;
}

int fo_chmod(const char *path, unsigned mode, char *err, size_t errcap)
{
    if (chmod(path, (mode_t)(mode & 07777u)) != 0) {
        seterr(err, errcap, "cannot change permissions of %s: %s", path, strerror(errno));
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Job engine                                                         */
/* ------------------------------------------------------------------ */

enum { FOP_MKDIR = 1, FOP_COPY, FOP_UNLINK, FOP_RMDIR };

typedef struct {
    int kind;
    char *src;
    char *dst;
    uint64_t size;
} FJobOp;

struct FJob {
    FJobOp *ops;
    int count, cap;
    int cur;
    int files_done, files_total;
    uint64_t bytes_done, bytes_total;
    FILE *in, *out;
    int copy_active;
    const char *current_ptr;
    int done;
};

typedef struct {
    char **v;
    int n, cap;
} NameList;

static void names_free(NameList *nl)
{
    for (int i = 0; i < nl->n; i++) free(nl->v[i]);
    free(nl->v);
    nl->v = NULL;
    nl->n = nl->cap = 0;
}

static int names_add(NameList *nl, const char *name, char *err, size_t errcap)
{
    if (nl->n >= nl->cap) {
        int nc = nl->cap ? nl->cap * 2 : 16;
        char **nv = (char **)realloc(nl->v, (size_t)nc * sizeof(char *));
        if (!nv) { seterr(err, errcap, "out of memory"); return -1; }
        nl->v = nv;
        nl->cap = nc;
    }
    char *copy = pc_strdup(name);
    if (!copy) { seterr(err, errcap, "out of memory"); return -1; }
    nl->v[nl->n++] = copy;
    return 0;
}

static int name_cmp(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int list_dir_names(const char *dir, NameList *nl, char *err, size_t errcap)
{
    memset(nl, 0, sizeof(*nl));
    DIR *d = opendir(dir);
    if (!d) { seterr(err, errcap, "cannot open folder %s: %s", dir, strerror(errno)); return -1; }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (!name || !strcmp(name, ".") || !strcmp(name, "..")) continue;
        if (names_add(nl, name, err, errcap) != 0) { closedir(d); names_free(nl); return -1; }
    }
    closedir(d);
    if (nl->n > 1) qsort(nl->v, (size_t)nl->n, sizeof(char *), name_cmp);
    return 0;
}

static int path_same(const char *a, const char *b)
{
    char ra[FO_PATH_MAX], rb[FO_PATH_MAX];
    if (realpath(a, ra) && realpath(b, rb)) {
        pc_path_slashes(ra);
        pc_path_slashes(rb);
        return strcmp(ra, rb) == 0;
    }
    char aa[FO_PATH_MAX], ab[FO_PATH_MAX];
    if (pc_path_abs(a, aa, sizeof(aa)) != 0 || pc_path_abs(b, ab, sizeof(ab)) != 0) return 0;
    pc_path_slashes(aa);
    pc_path_slashes(ab);
    return strcmp(aa, ab) == 0;
}

FJob *fo_job_new(void)
{
    return (FJob *)calloc(1, sizeof(FJob));
}

static void job_close_files(FJob *job)
{
    if (job->in) { fclose(job->in); job->in = NULL; }
    if (job->out) { fclose(job->out); job->out = NULL; }
    job->copy_active = 0;
}

static void job_clear(FJob *job)
{
    if (!job) return;
    job_close_files(job);
    for (int i = 0; i < job->count; i++) {
        free(job->ops[i].src);
        free(job->ops[i].dst);
    }
    free(job->ops);
    memset(job, 0, sizeof(*job));
}

void fo_job_free(FJob *job)
{
    if (!job) return;
    job_clear(job);
    free(job);
}

static int job_push(FJob *job, int kind, const char *src, const char *dst, uint64_t size,
                    char *err, size_t errcap)
{
    if (job->count >= job->cap) {
        int nc = job->cap ? job->cap * 2 : 32;
        FJobOp *no = (FJobOp *)realloc(job->ops, (size_t)nc * sizeof(FJobOp));
        if (!no) { seterr(err, errcap, "out of memory"); return -1; }
        job->ops = no;
        job->cap = nc;
    }
    FJobOp *op = &job->ops[job->count];
    op->kind = kind;
    op->src = src ? pc_strdup(src) : NULL;
    op->dst = dst ? pc_strdup(dst) : NULL;
    op->size = size;
    if ((src && !op->src) || (dst && !op->dst)) {
        free(op->src); free(op->dst);
        seterr(err, errcap, "out of memory");
        return -1;
    }
    job->count++;
    return 0;
}

static int plan_delete_tree(FJob *job, const char *path, int depth, char *err, size_t errcap)
{
    if (depth > FO_MAX_DEPTH) { seterr(err, errcap, "folder nesting is too deep: %s", path); return -1; }
    struct stat st;
    if (lstat(path, &st) != 0) {
        seterr(err, errcap, "cannot inspect %s: %s", path, strerror(errno));
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        NameList nl;
        if (list_dir_names(path, &nl, err, errcap) != 0) return -1;
        for (int i = 0; i < nl.n; i++) {
            char child[FO_PATH_MAX];
            if (join_path(child, sizeof(child), path, nl.v[i], err, errcap) != 0 ||
                plan_delete_tree(job, child, depth + 1, err, errcap) != 0) {
                names_free(&nl);
                return -1;
            }
        }
        names_free(&nl);
        return job_push(job, FOP_RMDIR, path, NULL, 0, err, errcap);
    }
    return job_push(job, FOP_UNLINK, path, NULL, 0, err, errcap);
}

static int plan_copy_tree(FJob *job, const char *src, const char *dst, int overwrite,
                          int depth, char *err, size_t errcap)
{
    if (depth > FO_MAX_DEPTH) { seterr(err, errcap, "folder nesting is too deep: %s", src); return -1; }
    struct stat st;
    if (lstat(src, &st) != 0) {
        seterr(err, errcap, "cannot inspect %s: %s", src, strerror(errno));
        return -1;
    }
    if (S_ISLNK(st.st_mode)) {
        seterr(err, errcap, "symbolic links are not supported by copy/move: %s", src);
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        if (fo_path_exists(dst)) {
            seterr(err, errcap, "destination already exists: %s", dst);
            return -1;
        }
        if (job_push(job, FOP_MKDIR, NULL, dst, 0, err, errcap) != 0) return -1;
        NameList nl;
        if (list_dir_names(src, &nl, err, errcap) != 0) return -1;
        for (int i = 0; i < nl.n; i++) {
            char cs[FO_PATH_MAX], cd[FO_PATH_MAX];
            if (join_path(cs, sizeof(cs), src, nl.v[i], err, errcap) != 0 ||
                join_path(cd, sizeof(cd), dst, nl.v[i], err, errcap) != 0 ||
                plan_copy_tree(job, cs, cd, 0, depth + 1, err, errcap) != 0) {
                names_free(&nl);
                return -1;
            }
        }
        names_free(&nl);
        return 0;
    }
    if (!S_ISREG(st.st_mode)) {
        seterr(err, errcap, "unsupported file type: %s", src);
        return -1;
    }
    if (fo_path_exists(dst)) {
        if (!overwrite) {
            seterr(err, errcap, "destination already exists: %s", dst);
            return -1;
        }
        struct stat dst_st;
        if (stat(dst, &dst_st) != 0 || !S_ISREG(dst_st.st_mode)) {
            seterr(err, errcap, "destination is not a regular file: %s", dst);
            return -1;
        }
        if (job_push(job, FOP_UNLINK, dst, NULL, 0, err, errcap) != 0) return -1;
    }
    if (job_push(job, FOP_COPY, src, dst, (uint64_t)(st.st_size > 0 ? st.st_size : 0),
                 err, errcap) != 0)
        return -1;
    job->files_total++;
    job->bytes_total += (uint64_t)(st.st_size > 0 ? st.st_size : 0);
    return 0;
}

int fo_copy_check(const char *const *srcs, int nsrcs, const char *dst_dir,
                  int *same_count, int *file_conflicts, int *dir_conflicts,
                  char *first_conflict, size_t first_cap, char *err, size_t errcap)
{
    if (same_count) *same_count = 0;
    if (file_conflicts) *file_conflicts = 0;
    if (dir_conflicts) *dir_conflicts = 0;
    if (first_conflict && first_cap) first_conflict[0] = '\0';
    if (!fo_is_dir(dst_dir)) {
        seterr(err, errcap, "destination is not a folder: %s", dst_dir ? dst_dir : "");
        return -1;
    }
    if (nsrcs <= 0) { seterr(err, errcap, "nothing selected"); return -1; }
    for (int i = 0; i < nsrcs; i++) {
        const char *src = srcs[i];
        struct stat st;
        if (!src || lstat(src, &st) != 0) {
            seterr(err, errcap, "cannot inspect %s: %s", src ? src : "", strerror(errno));
            return -1;
        }
        if (S_ISLNK(st.st_mode)) {
            seterr(err, errcap, "symbolic links are not supported by copy/move: %s", src);
            return -1;
        }
        char dst[FO_PATH_MAX];
        if (join_path(dst, sizeof(dst), dst_dir, pc_basename(src), err, errcap) != 0) return -1;
        if (path_same(src, dst)) {
            if (same_count) (*same_count)++;
            continue;
        }
        if (!fo_path_exists(dst)) continue;
        struct stat dst_st;
        int dst_is_dir = stat(dst, &dst_st) == 0 && S_ISDIR(dst_st.st_mode);
        if (S_ISDIR(st.st_mode) || dst_is_dir) {
            if (dir_conflicts) (*dir_conflicts)++;
        } else {
            if (file_conflicts) (*file_conflicts)++;
        }
        if (first_conflict && first_cap && !first_conflict[0])
            snprintf(first_conflict, first_cap, "%s", pc_basename(src));
    }
    return 0;
}

static int plan_copy_move(FJob *job, const char *const *srcs, int nsrcs, const char *dst_dir,
                          int overwrite, int move, char *err, size_t errcap)
{
    if (!job || !srcs || nsrcs <= 0) { seterr(err, errcap, "nothing selected"); return -1; }
    job_clear(job);
    if (!fo_is_dir(dst_dir)) {
        seterr(err, errcap, "destination is not a folder: %s", dst_dir ? dst_dir : "");
        return -1;
    }
    for (int i = 0; i < nsrcs; i++) {
        const char *src = srcs[i];
        if (!src || !src[0]) { seterr(err, errcap, "empty source path"); job_clear(job); return -1; }
        struct stat st;
        if (lstat(src, &st) != 0) {
            seterr(err, errcap, "cannot inspect %s: %s", src, strerror(errno));
            job_clear(job);
            return -1;
        }
        if (S_ISLNK(st.st_mode)) {
            seterr(err, errcap, "symbolic links are not supported by copy/move: %s", src);
            job_clear(job);
            return -1;
        }
        char dst[FO_PATH_MAX];
        if (join_path(dst, sizeof(dst), dst_dir, pc_basename(src), err, errcap) != 0) {
            job_clear(job);
            return -1;
        }
        if (path_same(src, dst)) continue;
        if (plan_copy_tree(job, src, dst, overwrite, 0, err, errcap) != 0) {
            job_clear(job);
            return -1;
        }
    }
    if (move) {
        for (int i = 0; i < nsrcs; i++) {
            const char *src = srcs[i];
            char dst[FO_PATH_MAX];
            if (join_path(dst, sizeof(dst), dst_dir, pc_basename(src), err, errcap) != 0) {
                job_clear(job);
                return -1;
            }
            if (path_same(src, dst)) continue;
            if (plan_delete_tree(job, src, 0, err, errcap) != 0) {
                job_clear(job);
                return -1;
            }
        }
    }
    return 0;
}

int fo_job_plan_copy(FJob *job, const char *const *srcs, int nsrcs, const char *dst_dir,
                     int overwrite_files, char *err, size_t errcap)
{
    return plan_copy_move(job, srcs, nsrcs, dst_dir, overwrite_files, 0, err, errcap);
}

int fo_job_plan_move(FJob *job, const char *const *srcs, int nsrcs, const char *dst_dir,
                     int overwrite_files, char *err, size_t errcap)
{
    return plan_copy_move(job, srcs, nsrcs, dst_dir, overwrite_files, 1, err, errcap);
}

int fo_job_plan_delete(FJob *job, const char *const *paths, int npaths,
                       char *err, size_t errcap)
{
    if (!job || !paths || npaths <= 0) { seterr(err, errcap, "nothing selected"); return -1; }
    job_clear(job);
    for (int i = 0; i < npaths; i++) {
        if (!paths[i] || !paths[i][0]) { seterr(err, errcap, "empty path"); job_clear(job); return -1; }
        if (plan_delete_tree(job, paths[i], 0, err, errcap) != 0) {
            job_clear(job);
            return -1;
        }
    }
    return 0;
}

int fo_job_is_empty(const FJob *job)
{
    return !job || job->count == 0;
}

static int copy_fail(FJob *job, FJobOp *op, char *err, size_t errcap,
                     const char *what, int e)
{
    seterr(err, errcap, "%s %s: %s", what, op->src ? op->src : op->dst, strerror(e));
    if (job->in) { fclose(job->in); job->in = NULL; }
    if (job->out) { fclose(job->out); job->out = NULL; }
    if (op->dst) unlink(op->dst);
    job->copy_active = 0;
    return -1;
}

int fo_job_step(FJob *job, size_t max_bytes, char *err, size_t errcap)
{
    if (!job) { seterr(err, errcap, "no job"); return -1; }
    if (job->cur >= job->count) { job->done = 1; return 0; }
    if (max_bytes == 0) max_bytes = 65536u;
    unsigned char buf[65536];
    size_t moved = 0;

    while (job->cur < job->count) {
        FJobOp *op = &job->ops[job->cur];
        if (op->kind == FOP_COPY) {
            if (moved >= max_bytes) return 1;
            if (!job->copy_active) {
                job->in = fopen(op->src, "rb");
                if (!job->in) {
                    seterr(err, errcap, "cannot open %s: %s", op->src, strerror(errno));
                    return -1;
                }
                job->out = fopen(op->dst, "wb");
                if (!job->out) {
                    int e = errno;
                    fclose(job->in); job->in = NULL;
                    seterr(err, errcap, "cannot create %s: %s", op->dst, strerror(e));
                    return -1;
                }
                job->copy_active = 1;
                job->current_ptr = op->src;
            }
            for (;;) {
                if (moved >= max_bytes) return 1;
                size_t want = max_bytes - moved;
                if (want > sizeof(buf)) want = sizeof(buf);
                size_t n = fread(buf, 1, want, job->in);
                if (n > 0) {
                    if (fwrite(buf, 1, n, job->out) != n)
                        return copy_fail(job, op, err, errcap, "cannot write", errno);
                    moved += n;
                    job->bytes_done += n;
                }
                if (n < want) {
                    if (ferror(job->in))
                        return copy_fail(job, op, err, errcap, "cannot read", errno);
                    fclose(job->in); job->in = NULL;
                    int cerr = fclose(job->out);
                    job->out = NULL;
                    job->copy_active = 0;
                    if (cerr != 0) {
                        unlink(op->dst);
                        seterr(err, errcap, "cannot finish writing %s: %s", op->dst, strerror(errno));
                        return -1;
                    }
                    job->files_done++;
                    job->cur++;
                    if (job->cur >= job->count) { job->done = 1; return 0; }
                    break;
                }
            }
            continue;
        }
        if (moved >= max_bytes) return 1;
        int rc = 0;
        if (op->kind == FOP_MKDIR) {
            if (mkdir(op->dst, 0755) != 0) rc = errno;
            job->current_ptr = op->dst;
        } else if (op->kind == FOP_UNLINK) {
            if (unlink(op->src) != 0 && errno != ENOENT) rc = errno;
            job->current_ptr = op->src;
        } else if (op->kind == FOP_RMDIR) {
            if (rmdir(op->src) != 0 && errno != ENOENT) rc = errno;
            job->current_ptr = op->src;
        }
        if (rc != 0) {
            const char *what = op->kind == FOP_MKDIR ? "cannot create folder" :
                               (op->kind == FOP_UNLINK ? "cannot delete" : "cannot remove folder");
            seterr(err, errcap, "%s %s: %s", what, op->src ? op->src : op->dst, strerror(rc));
            return -1;
        }
        job->cur++;
        if (job->cur >= job->count) { job->done = 1; return 0; }
    }
    job->done = 1;
    return 0;
}

void fo_job_progress(const FJob *job, int *op_index, int *op_total,
                     int *files_done, int *files_total,
                     uint64_t *bytes_done, uint64_t *bytes_total,
                     const char **current_path)
{
    if (op_index) *op_index = job ? job->cur : 0;
    if (op_total) *op_total = job ? job->count : 0;
    if (files_done) *files_done = job ? job->files_done : 0;
    if (files_total) *files_total = job ? job->files_total : 0;
    if (bytes_done) *bytes_done = job ? job->bytes_done : 0;
    if (bytes_total) *bytes_total = job ? job->bytes_total : 0;
    if (current_path) *current_path = (job && job->current_ptr) ? job->current_ptr : "";
}
