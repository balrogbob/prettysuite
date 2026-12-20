/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* layout.h - Markdown document layout and display list. */
#ifndef MDPRETTY_LAYOUT_H
#define MDPRETTY_LAYOUT_H

#include "gfx.h"
#include "md.h"
#include "theme.h"

typedef enum {
    OP_RECT = 0,
    OP_TEXT,
    OP_IMAGE
} OpKind;

typedef struct {
    OpKind kind;
    /* RECT: x,y,w,h, r = corner radius, stroke (0 fill, 1 outline), thickness.
     * TEXT: x = left, y = baseline, r = letter tracking.
     * IMAGE: x,y,w,h = destination, r = corner radius, pixels = RGBA source. */
    float x, y, w, h, r;
    float thickness;
    uint32_t color;
    float alpha;
    uint8_t stroke;
    FontFace face;
    int px;
    uint8_t underline;
    uint8_t strike;
    const char *text;
    int len;
    const uint8_t *pixels;
    int iw, ih;
} LayoutOp;

typedef struct {
    char *text;       /* plain heading text */
    char *anchor;     /* heading slug (owned) */
    int level;        /* 1..3 included */
    float y;          /* heading top, relative to the card top */
} TocEntry;

typedef struct {
    float x, y, w, h; /* relative to the card top */
    char *url;        /* owned */
    int is_anchor;    /* url starts with '#' */
} LinkRegion;

typedef struct {
    LayoutOp *ops;
    int nops, cops;
    TocEntry *toc;
    int ntoc, ctoc;
    LinkRegion *links;
    int nlinks, clinks;
    char **owned;     /* strings referenced by ops/toc/links */
    int nowned, cowned;
    uint8_t **images; /* decoded RGBA image buffers referenced by OP_IMAGE */
    int nimages, cimages;
    float width;      /* card width */
    float height;     /* total card height */
    float pad_x;
    float pad_top, pad_bottom;
    float content_width;
} Layout;

/* Build the layout. card_width is the full card width in pixels; zoom is a
 * multiplier around 1.0 (e.g. 0.9..1.4). base_dir (may be NULL) is the
 * directory of the Markdown file, used to resolve relative image paths.
 * Returns 0 on success, -1 on OOM. */
int layout_build(Layout *lay, const MdDoc *doc, const Theme *th,
                 const char *base_dir, float card_width, float zoom);
void layout_free(Layout *lay);

#endif /* MDPRETTY_LAYOUT_H */
