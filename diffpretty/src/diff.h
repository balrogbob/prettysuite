/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* diff.h - line/word diff engine and merge primitives for diffpretty. */
#ifndef DIFF_ENGINE_H
#define DIFF_ENGINE_H

#include <stddef.h>
#include <stdint.h>

#define DIFF_MAX_FILE (8u * 1024u * 1024u)

typedef struct {
    const char *ptr;
    int len;
} DLine;

typedef struct {
    char *data;      /* owned text (LF-normalised) or raw binary bytes, NUL-terminated */
    size_t len;
    DLine *lines;    /* text files only */
    int nlines;
    int binary;
    int ends_nl;     /* text file ended with '\n' */
} DFile;

typedef enum {
    DROW_EQUAL = 0,
    DROW_CHANGE,
    DROW_DELETE,
    DROW_INSERT
} DRowKind;

typedef struct {
    int start;       /* byte offset within the line */
    int len;
} DSpan;

typedef struct {
    DRowKind kind;
    int left_line;   /* index into left.lines, or -1 */
    int right_line;  /* index into right.lines, or -1 */
    DSpan *lspans;   /* word-level changes on left line */
    int nlspans;
    DSpan *rspans;   /* word-level changes on right line */
    int nrspans;
} DRow;

typedef struct {
    int row_start, row_count;
    int l_start, l_count;
    int r_start, r_count;
} DChunk;

typedef struct {
    DFile left, right;
    DRow *rows;
    int nrows;
    DChunk *chunks;
    int nchunks;
    int ignore_ws;
    int binary;
    int identical;
    size_t first_diff;
    int added, removed;
} DResult;

void dfile_init(DFile *f);
void dfile_free(DFile *f);
void dfile_set_empty(DFile *f);
/* Load a file. Text is normalised to LF and split into lines; binary files
 * (NUL or many control bytes in the first 4 KB) keep raw bytes and set binary.
 * Returns 0 on success, -1 with err filled on failure or file > DIFF_MAX_FILE. */
int dfile_load(const char *path, DFile *out, char *err, size_t errcap);

/* Recompute rows/chunks from res->left and res->right (already loaded). Frees
 * old rows/chunks. Returns 0 on success (check res->binary / res->identical). */
int diff_compute(DResult *res, int ignore_ws, char *err, size_t errcap);
void diff_result_clear(DResult *res); /* free rows/chunks only, keep files */
void diff_result_free(DResult *res);  /* free rows/chunks and both files */

/* Apply change chunk chunk_index from one side to the other and recompute.
 * right_to_left=0 copies left lines into right; right_to_left=1 copies right
 * lines into left. Returns 1 if the target was modified, 0 if nothing to do,
 * -1 on error (err filled). */
int diff_apply_chunk(DResult *res, int chunk_index, int right_to_left,
                     char *err, size_t errcap);

#endif /* DIFF_ENGINE_H */
