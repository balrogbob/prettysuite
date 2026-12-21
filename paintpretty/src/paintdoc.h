/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* paintdoc.h - RGBA image/animation document, PNG/GIF I/O and undo history for paintpretty. */
#ifndef PAINT_DOC_H
#define PAINT_DOC_H

#include <stddef.h>
#include <stdint.h>

#define PDOC_MAX_DIM      8192
#define PDOC_MAX_PIXELS   (16u * 1024u * 1024u)
#define PDOC_MAX_FRAMES   512
#define PDOC_MAX_TOTAL    (256ull * 1024ull * 1024ull)

typedef struct {
    uint8_t *px;      /* w*h*4 straight RGBA, owned */
    int delay_cs;     /* GIF frame delay, centiseconds */
} PaintFrame;

typedef struct {
    int w, h;
    int cur;          /* selected frame */
    int nframes, cap;
    PaintFrame *frames;
    int loop_count;   /* GIF: 0 forever, >0 finite, <0 no loop extension */
} PaintDoc;

typedef struct PdocSnap PdocSnap;

typedef struct {
    PdocSnap *items;
    int count, cap;
} PdocStack;

typedef struct {
    PdocStack undo, redo;
} PdocHistory;

void pdoc_init(PaintDoc *d);
void pdoc_free(PaintDoc *d);
int pdoc_new(PaintDoc *d, int w, int h);
/* Returns 0 on success and leaves d unchanged on failure. */
int pdoc_load(PaintDoc *d, const char *path, char *err, size_t errcap);

PaintFrame *pdoc_frame(PaintDoc *d, int index);
uint8_t *pdoc_cur_px(PaintDoc *d);

/* Frame operations (call pdoc_push_doc before them from the app for undo). */
int pdoc_add_frame(PaintDoc *d, int after, int duplicate);
int pdoc_delete_frame(PaintDoc *d, int index);
int pdoc_move_frame(PaintDoc *d, int from, int to);
int pdoc_crop(PaintDoc *d, int x, int y, int w, int h);
int pdoc_scale(PaintDoc *d, int nw, int nh);

/* Save.  PNG writes the selected/requested frame (with optional flatten over
 * white); GIF writes all frames (loop_count/delays) with optional flatten. */
int pdoc_save_png(const PaintDoc *d, int frame, int flatten, const char *path,
                  char *err, size_t errcap);
int pdoc_save_gif(const PaintDoc *d, int flatten, const char *path,
                  char *err, size_t errcap);
int pdoc_save(PaintDoc *d, const char *path, int frame, int flatten,
              char *err, size_t errcap);

/* Undo/redo. Push the current state BEFORE a mutation. */
void pdoc_history_init(PdocHistory *h);
void pdoc_history_free(PdocHistory *h);
void pdoc_history_clear(PdocHistory *h);
int pdoc_push_pixel(PdocHistory *h, const PaintDoc *d);
int pdoc_push_doc(PdocHistory *h, const PaintDoc *d);
int pdoc_undo(PdocHistory *h, PaintDoc *d);
int pdoc_redo(PdocHistory *h, PaintDoc *d);
int pdoc_can_undo(const PdocHistory *h);
int pdoc_can_redo(const PdocHistory *h);

#endif /* PAINT_DOC_H */
