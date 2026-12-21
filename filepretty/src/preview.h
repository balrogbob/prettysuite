/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* preview.h - lightweight text/image preview loading for filepretty. */
#ifndef FILE_PREVIEW_H
#define FILE_PREVIEW_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    PV_NONE = 0,
    PV_TEXT,
    PV_IMAGE,
    PV_BINARY,
    PV_DIR,
    PV_ERROR
} PreviewKind;

typedef struct {
    PreviewKind kind;
    char *text;
    size_t text_len;
    unsigned char *img;
    int img_w, img_h;
    char msg[240];
} PreviewData;

void preview_free(PreviewData *pv);
/* Load a preview of path (folder flag suppresses reading as a file). */
void preview_load(PreviewData *pv, const char *path, int is_dir);

#endif /* FILE_PREVIEW_H */
