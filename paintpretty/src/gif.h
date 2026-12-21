/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* gif.h - from-scratch GIF87a/89a reader and animated GIF writer for paintpretty. */
#ifndef PAINT_GIF_H
#define PAINT_GIF_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *px;        /* full-canvas RGBA, w*h*4, alpha 0 for transparency */
    int delay_cs;       /* frame delay in centiseconds */
    int disposal;       /* disposal method from source (informational) */
    int transparent;    /* 1 if the source frame used a transparent index */
} PgifFrame;

typedef struct {
    int width, height;
    int loop_count;     /* 0 = forever, >0 finite, -1 = no loop extension */
    PgifFrame *frames;
    int nframes;
} PgifImage;

void pgif_free_image(PgifImage *img);

/* Decode a GIF87a/GIF89a byte stream into full-canvas RGBA frames.  Returns 0
 * on success; on error fills err and leaves out empty. */
int pgif_decode(const uint8_t *data, size_t len, PgifImage *out, char *err, size_t errcap);

/* Encode nframes full-canvas RGBA frames as an animated GIF89a.
 *   delays_cs may be NULL or point to nframes delays (negative -> 10 cs).
 *   loop_count: 0 = loop forever, >0 finite loops, <0 = omit loop extension.
 *   flatten: if nonzero, alpha is flattened over white and no transparency is
 *            emitted; otherwise alpha < 128 becomes the transparent index.
 * Returns a malloc'd GIF buffer in *out (caller frees) and its size. */
int pgif_encode(const uint8_t *rgba_frames, int nframes, int w, int h,
                const int *delays_cs, int loop_count, int flatten,
                uint8_t **out, size_t *out_len, char *err, size_t errcap);

#endif /* PAINT_GIF_H */
