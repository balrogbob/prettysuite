/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* paintdoc.c - paintpretty document model, PNG/GIF I/O and undo history. */
#define _GNU_SOURCE
#include "paintdoc.h"
#include "pc.h"
#include "gif.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "stb_image_write.h"

#define PDOC_MAX_FILE (256u * 1024u * 1024u)

static void seterr(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static int dims_ok(int w, int h)
{
    return w >= 1 && h >= 1 && w <= PDOC_MAX_DIM && h <= PDOC_MAX_DIM &&
           (uint64_t)(unsigned)w * (uint64_t)(unsigned)h <= PDOC_MAX_PIXELS;
}

void pdoc_init(PaintDoc *d)
{
    if (d) memset(d, 0, sizeof(*d));
}

void pdoc_free(PaintDoc *d)
{
    if (!d) return;
    if (d->frames) {
        for (int i = 0; i < d->nframes; i++) free(d->frames[i].px);
        free(d->frames);
    }
    memset(d, 0, sizeof(*d));
}

int pdoc_new(PaintDoc *d, int w, int h)
{
    if (!d) return -1;
    pdoc_free(d);
    if (!dims_ok(w, h)) return -1;
    PaintFrame *fr = (PaintFrame *)calloc(1, sizeof(PaintFrame));
    if (!fr) return -1;
    size_t n = (size_t)w * (size_t)h * 4u;
    fr->px = (uint8_t *)calloc(1, n);
    if (!fr->px) { free(fr); return -1; }
    fr->delay_cs = 10;
    d->w = w;
    d->h = h;
    d->cur = 0;
    d->nframes = 1;
    d->cap = 1;
    d->frames = fr;
    d->loop_count = 0;
    return 0;
}

PaintFrame *pdoc_frame(PaintDoc *d, int index)
{
    if (!d || index < 0 || index >= d->nframes) return NULL;
    return &d->frames[index];
}

uint8_t *pdoc_cur_px(PaintDoc *d)
{
    if (!d || d->cur < 0 || d->cur >= d->nframes) return NULL;
    return d->frames[d->cur].px;
}

int pdoc_add_frame(PaintDoc *d, int after, int duplicate)
{
    if (!d || d->nframes < 1 || d->nframes >= PDOC_MAX_FRAMES) return -1;
    if (after < 0) after = 0;
    if (after >= d->nframes) after = d->nframes - 1;
    size_t n = (size_t)d->w * (size_t)d->h * 4u;
    uint8_t *px = (uint8_t *)malloc(n);
    if (!px) return -1;
    int new_delay = 10;
    if (duplicate) {
        memcpy(px, d->frames[after].px, n);
        new_delay = d->frames[after].delay_cs;
    } else {
        memset(px, 0, n);
    }
    PaintFrame *nf = (PaintFrame *)realloc(d->frames, (size_t)(d->nframes + 1) * sizeof(PaintFrame));
    if (!nf) { free(px); return -1; }
    d->frames = nf;
    int idx = after + 1;
    memmove(&d->frames[idx + 1], &d->frames[idx],
            (size_t)(d->nframes - idx) * sizeof(PaintFrame));
    d->frames[idx].px = px;
    d->frames[idx].delay_cs = new_delay;
    d->nframes++;
    d->cap = d->nframes;
    if (d->nframes > 1 && d->loop_count < 0) d->loop_count = 0;
    return idx;
}

int pdoc_delete_frame(PaintDoc *d, int index)
{
    if (!d || d->nframes <= 1 || index < 0 || index >= d->nframes) return -1;
    free(d->frames[index].px);
    memmove(&d->frames[index], &d->frames[index + 1],
            (size_t)(d->nframes - index - 1) * sizeof(PaintFrame));
    d->nframes--;
    if (d->cur > index) d->cur--;
    else if (d->cur >= d->nframes) d->cur = d->nframes - 1;
    if (d->cur < 0) d->cur = 0;
    return 0;
}

int pdoc_move_frame(PaintDoc *d, int from, int to)
{
    if (!d || from < 0 || to < 0 || from >= d->nframes || to >= d->nframes) return -1;
    if (from == to) return 0;
    PaintFrame tmp = d->frames[from];
    if (from < to)
        memmove(&d->frames[from], &d->frames[from + 1], (size_t)(to - from) * sizeof(PaintFrame));
    else
        memmove(&d->frames[to + 1], &d->frames[to], (size_t)(from - to) * sizeof(PaintFrame));
    d->frames[to] = tmp;
    if (d->cur == from) d->cur = to;
    else if (from < to && d->cur > from && d->cur <= to) d->cur--;
    else if (from > to && d->cur >= to && d->cur < from) d->cur++;
    return 0;
}

int pdoc_crop(PaintDoc *d, int x, int y, int w, int h)
{
    if (!d || d->nframes < 1) return -1;
    if (x < 0 || y < 0 || w < 1 || h < 1 || x + w > d->w || y + h > d->h) return -1;
    if (w == d->w && h == d->h) return 0;
    PaintFrame *nf = (PaintFrame *)calloc((size_t)d->nframes, sizeof(PaintFrame));
    if (!nf) return -1;
    size_t row = (size_t)w * 4u;
    for (int i = 0; i < d->nframes; i++) {
        nf[i].px = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
        if (!nf[i].px) {
            for (int k = 0; k < i; k++) free(nf[k].px);
            free(nf);
            return -1;
        }
        nf[i].delay_cs = d->frames[i].delay_cs;
        for (int yy = 0; yy < h; yy++) {
            memcpy(nf[i].px + (size_t)yy * row,
                   d->frames[i].px + ((size_t)(y + yy) * (size_t)d->w + (size_t)x) * 4u,
                   row);
        }
    }
    for (int i = 0; i < d->nframes; i++) free(d->frames[i].px);
    free(d->frames);
    d->frames = nf;
    d->w = w;
    d->h = h;
    d->cap = d->nframes;
    return 0;
}

int pdoc_scale(PaintDoc *d, int nw, int nh)
{
    if (!d || d->nframes < 1) return -1;
    if (!dims_ok(nw, nh)) return -1;
    if (nw == d->w && nh == d->h) return 0;
    PaintFrame *nf = (PaintFrame *)calloc((size_t)d->nframes, sizeof(PaintFrame));
    if (!nf) return -1;
    size_t npx = (size_t)nw * (size_t)nh * 4u;
    for (int i = 0; i < d->nframes; i++) {
        nf[i].px = (uint8_t *)malloc(npx);
        if (!nf[i].px) {
            for (int k = 0; k < i; k++) free(nf[k].px);
            free(nf);
            return -1;
        }
        nf[i].delay_cs = d->frames[i].delay_cs;
        const uint8_t *src = d->frames[i].px;
        for (int yy = 0; yy < nh; yy++) {
            int sy = (int)((long long)yy * d->h / nh);
            for (int xx = 0; xx < nw; xx++) {
                int sx = (int)((long long)xx * d->w / nw);
                memcpy(nf[i].px + ((size_t)yy * (size_t)nw + (size_t)xx) * 4u,
                       src + ((size_t)sy * (size_t)d->w + (size_t)sx) * 4u, 4u);
            }
        }
    }
    for (int i = 0; i < d->nframes; i++) free(d->frames[i].px);
    free(d->frames);
    d->frames = nf;
    d->w = nw;
    d->h = nh;
    d->cap = d->nframes;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Loading                                                            */
/* ------------------------------------------------------------------ */

int pdoc_load(PaintDoc *d, const char *path, char *err, size_t errcap)
{
    if (!d || !path) return -1;
    size_t len = 0;
    char *data = pc_read_text(path, PDOC_MAX_FILE, &len, err, errcap);
    if (!data) return -1;
    PaintDoc tmp;
    pdoc_init(&tmp);
    int rc = -1;

    if (len >= 6u && (memcmp(data, "GIF87a", 6) == 0 || memcmp(data, "GIF89a", 6) == 0)) {
        PgifImage gi;
        if (pgif_decode((const uint8_t *)data, len, &gi, err, errcap) != 0) {
            free(data);
            return -1;
        }
        if (gi.nframes < 1 || gi.nframes > PDOC_MAX_FRAMES || !dims_ok(gi.width, gi.height)) {
            seterr(err, errcap, "GIF is too large");
            pgif_free_image(&gi);
            free(data);
            return -1;
        }
        uint64_t total = (uint64_t)gi.width * (uint64_t)gi.height * 4ull * (uint64_t)gi.nframes;
        if (total > PDOC_MAX_TOTAL) {
            seterr(err, errcap, "GIF frames exceed the document memory limit");
            pgif_free_image(&gi);
            free(data);
            return -1;
        }
        PaintFrame *frames = (PaintFrame *)calloc((size_t)gi.nframes, sizeof(PaintFrame));
        if (!frames) {
            seterr(err, errcap, "out of memory");
            pgif_free_image(&gi);
            free(data);
            return -1;
        }
        for (int i = 0; i < gi.nframes; i++) {
            frames[i].px = gi.frames[i].px;
            gi.frames[i].px = NULL;
            frames[i].delay_cs = gi.frames[i].delay_cs;
        }
        tmp.w = gi.width;
        tmp.h = gi.height;
        tmp.cur = 0;
        tmp.nframes = gi.nframes;
        tmp.cap = gi.nframes;
        tmp.frames = frames;
        tmp.loop_count = gi.loop_count;
        pgif_free_image(&gi);
        rc = 0;
    } else {
        int w = 0, h = 0, channels = 0;
        unsigned char *loaded = stbi_load_from_memory((const unsigned char *)data, (int)len,
                                                      &w, &h, &channels, 4);
        if (!loaded) {
            const char *why = stbi_failure_reason();
            seterr(err, errcap, "could not decode image: %s", why ? why : "unsupported format");
        } else if (!dims_ok(w, h)) {
            seterr(err, errcap, "image dimensions are out of range (%dx%d)", w, h);
            stbi_image_free(loaded);
        } else {
            PaintFrame *fr = (PaintFrame *)calloc(1, sizeof(PaintFrame));
            if (!fr) {
                seterr(err, errcap, "out of memory");
            } else {
                fr->px = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
                if (!fr->px) {
                    free(fr);
                    seterr(err, errcap, "out of memory");
                } else {
                    memcpy(fr->px, loaded, (size_t)w * (size_t)h * 4u);
                    fr->delay_cs = 10;
                    tmp.w = w;
                    tmp.h = h;
                    tmp.cur = 0;
                    tmp.nframes = 1;
                    tmp.cap = 1;
                    tmp.frames = fr;
                    tmp.loop_count = 0;
                    rc = 0;
                }
            }
            stbi_image_free(loaded);
        }
    }
    free(data);
    if (rc == 0) {
        pdoc_free(d);
        *d = tmp;
    } else {
        pdoc_free(&tmp);
    }
    return rc;
}

/* ------------------------------------------------------------------ */
/* Saving                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    PcBuf b;
    int fail;
} PngSink;

static void png_sink_write(void *ctx, void *data, int size)
{
    PngSink *s = (PngSink *)ctx;
    if (s->fail || size <= 0) return;
    if (pc_buf_append(&s->b, (const char *)data, (size_t)size) != 0) s->fail = 1;
}

static uint8_t *flatten_frame(const PaintFrame *fr, int w, int h)
{
    size_t np = (size_t)w * (size_t)h;
    uint8_t *out = (uint8_t *)malloc(np * 4u);
    if (!out) return NULL;
    for (size_t i = 0; i < np; i++) {
        const uint8_t *p = fr->px + i * 4u;
        uint8_t *q = out + i * 4u;
        unsigned a = p[3];
        q[0] = (uint8_t)(((unsigned)p[0] * a + 255u * (255u - a) + 127u) / 255u);
        q[1] = (uint8_t)(((unsigned)p[1] * a + 255u * (255u - a) + 127u) / 255u);
        q[2] = (uint8_t)(((unsigned)p[2] * a + 255u * (255u - a) + 127u) / 255u);
        q[3] = 255;
    }
    return out;
}

int pdoc_save_png(const PaintDoc *d, int frame, int flatten, const char *path,
                  char *err, size_t errcap)
{
    if (!d || !path || d->nframes < 1) return -1;
    if (frame < 0) frame = d->cur;
    if (frame < 0 || frame >= d->nframes) {
        seterr(err, errcap, "no such frame");
        return -1;
    }
    const PaintFrame *fr = &d->frames[frame];
    uint8_t *flat = NULL;
    const uint8_t *src = fr->px;
    if (flatten) {
        flat = flatten_frame(fr, d->w, d->h);
        if (!flat) { seterr(err, errcap, "out of memory"); return -1; }
        src = flat;
    }
    PngSink sink;
    memset(&sink, 0, sizeof(sink));
    pc_buf_init(&sink.b);
    int ok = stbi_write_png_to_func(png_sink_write, &sink, d->w, d->h, 4, src, d->w * 4);
    free(flat);
    if (!ok || sink.fail) {
        seterr(err, errcap, "could not encode PNG");
        pc_buf_free(&sink.b);
        return -1;
    }
    int rc = pc_write_file_atomic(path, sink.b.s ? sink.b.s : "", sink.b.len, err, errcap);
    pc_buf_free(&sink.b);
    return rc;
}

int pdoc_save_gif(const PaintDoc *d, int flatten, const char *path,
                  char *err, size_t errcap)
{
    if (!d || !path || d->nframes < 1) return -1;
    size_t np = (size_t)d->w * (size_t)d->h * 4u;
    if ((uint64_t)np * (uint64_t)d->nframes > PDOC_MAX_TOTAL) {
        seterr(err, errcap, "animation is too large to encode");
        return -1;
    }
    uint8_t *all = (uint8_t *)malloc(np * (size_t)d->nframes);
    int *delays = (int *)malloc((size_t)d->nframes * sizeof(int));
    if (!all || !delays) {
        free(all); free(delays);
        seterr(err, errcap, "out of memory");
        return -1;
    }
    for (int i = 0; i < d->nframes; i++) {
        memcpy(all + (size_t)i * np, d->frames[i].px, np);
        delays[i] = d->frames[i].delay_cs;
    }
    uint8_t *gif = NULL;
    size_t glen = 0;
    int rc = pgif_encode(all, d->nframes, d->w, d->h, delays,
                         d->nframes > 1 ? d->loop_count : -1, flatten,
                         &gif, &glen, err, errcap);
    free(all);
    free(delays);
    if (rc != 0) return -1;
    rc = pc_write_file_atomic(path, gif, glen, err, errcap);
    free(gif);
    return rc;
}

int pdoc_save(PaintDoc *d, const char *path, int frame, int flatten,
              char *err, size_t errcap)
{
    if (!d || !path || !path[0]) { seterr(err, errcap, "no output path"); return -1; }
    if (pc_ci_ends_with(path, ".gif"))
        return pdoc_save_gif(d, flatten, path, err, errcap);
    if (pc_ci_ends_with(path, ".png"))
        return pdoc_save_png(d, frame, flatten, path, err, errcap);
    seterr(err, errcap, "unsupported output extension (use .png or .gif)");
    return -1;
}

/* ------------------------------------------------------------------ */
/* Undo / redo                                                        */
/* ------------------------------------------------------------------ */

enum { PDOC_HK_PIXEL = 1, PDOC_HK_DOC = 2 };
#define PDOC_HIST_MAX 24

struct PdocSnap {
    int kind;
    int frame;
    int w, h;
    int nframes, cur, loop_count;
    int *delays;
    uint8_t *pixels;
};

void pdoc_history_init(PdocHistory *h)
{
    if (h) memset(h, 0, sizeof(*h));
}

static void snap_free(PdocSnap *s)
{
    if (!s) return;
    free(s->delays);
    free(s->pixels);
    s->delays = NULL;
    s->pixels = NULL;
}

static void stack_clear(PdocStack *st)
{
    if (!st) return;
    for (int i = 0; i < st->count; i++) snap_free(&st->items[i]);
    free(st->items);
    st->items = NULL;
    st->count = st->cap = 0;
}

void pdoc_history_clear(PdocHistory *h)
{
    if (!h) return;
    stack_clear(&h->undo);
    stack_clear(&h->redo);
}

void pdoc_history_free(PdocHistory *h)
{
    pdoc_history_clear(h);
}

static int stack_push(PdocStack *st, PdocSnap *snap)
{
    if (!st || !snap) return -1;
    while (st->count >= PDOC_HIST_MAX) {
        snap_free(&st->items[0]);
        memmove(&st->items[0], &st->items[1],
                (size_t)(st->count - 1) * sizeof(PdocSnap));
        st->count--;
    }
    if (st->count >= st->cap) {
        int nc = st->cap ? st->cap * 2 : 8;
        PdocSnap *ni = (PdocSnap *)realloc(st->items, (size_t)nc * sizeof(PdocSnap));
        if (!ni) return -1;
        st->items = ni;
        st->cap = nc;
    }
    st->items[st->count++] = *snap;
    memset(snap, 0, sizeof(*snap));
    return 0;
}

static PdocSnap *snap_pixel(const PaintDoc *d, int frame)
{
    if (!d || frame < 0 || frame >= d->nframes) return NULL;
    PdocSnap *s = (PdocSnap *)calloc(1, sizeof(PdocSnap));
    if (!s) return NULL;
    size_t n = (size_t)d->w * (size_t)d->h * 4u;
    s->pixels = (uint8_t *)malloc(n);
    if (!s->pixels) { free(s); return NULL; }
    memcpy(s->pixels, d->frames[frame].px, n);
    s->kind = PDOC_HK_PIXEL;
    s->frame = frame;
    s->w = d->w;
    s->h = d->h;
    s->nframes = d->nframes;
    s->cur = frame;
    s->loop_count = d->loop_count;
    return s;
}

static PdocSnap *snap_doc(const PaintDoc *d)
{
    if (!d || d->nframes < 1) return NULL;
    PdocSnap *s = (PdocSnap *)calloc(1, sizeof(PdocSnap));
    if (!s) return NULL;
    size_t np = (size_t)d->w * (size_t)d->h * 4u;
    s->pixels = (uint8_t *)malloc(np * (size_t)d->nframes);
    s->delays = (int *)malloc((size_t)d->nframes * sizeof(int));
    if (!s->pixels || !s->delays) {
        snap_free(s);
        free(s);
        return NULL;
    }
    for (int i = 0; i < d->nframes; i++) {
        memcpy(s->pixels + (size_t)i * np, d->frames[i].px, np);
        s->delays[i] = d->frames[i].delay_cs;
    }
    s->kind = PDOC_HK_DOC;
    s->frame = 0;
    s->w = d->w;
    s->h = d->h;
    s->nframes = d->nframes;
    s->cur = d->cur;
    s->loop_count = d->loop_count;
    return s;
}

int pdoc_push_pixel(PdocHistory *h, const PaintDoc *d)
{
    if (!h || !d) return -1;
    PdocSnap *s = snap_pixel(d, d->cur);
    if (!s) return -1;
    stack_clear(&h->redo);
    if (stack_push(&h->undo, s) != 0) {
        snap_free(s);
        free(s);
        return -1;
    }
    free(s);
    return 0;
}

int pdoc_push_doc(PdocHistory *h, const PaintDoc *d)
{
    if (!h || !d) return -1;
    PdocSnap *s = snap_doc(d);
    if (!s) return -1;
    stack_clear(&h->redo);
    if (stack_push(&h->undo, s) != 0) {
        snap_free(s);
        free(s);
        return -1;
    }
    free(s);
    return 0;
}

static PdocSnap *capture_like(const PaintDoc *d, const PdocSnap *like)
{
    if (like->kind == PDOC_HK_PIXEL) return snap_pixel(d, like->frame);
    return snap_doc(d);
}

static int restore_snap(PaintDoc *d, const PdocSnap *s)
{
    if (!d || !s) return 0;
    if (s->kind == PDOC_HK_PIXEL) {
        if (s->frame < 0 || s->frame >= d->nframes || s->w != d->w || s->h != d->h ||
            !s->pixels)
            return 0;
        memcpy(d->frames[s->frame].px, s->pixels, (size_t)d->w * (size_t)d->h * 4u);
        d->cur = s->frame;
        return 1;
    }
    if (s->nframes < 1 || !s->pixels || !s->delays) return 0;
    size_t np = (size_t)s->w * (size_t)s->h * 4u;
    PaintFrame *nf = (PaintFrame *)calloc((size_t)s->nframes, sizeof(PaintFrame));
    if (!nf) return 0;
    for (int i = 0; i < s->nframes; i++) {
        nf[i].px = (uint8_t *)malloc(np);
        if (!nf[i].px) {
            for (int k = 0; k < i; k++) free(nf[k].px);
            free(nf);
            return 0;
        }
        memcpy(nf[i].px, s->pixels + (size_t)i * np, np);
        nf[i].delay_cs = s->delays[i];
    }
    if (d->frames) {
        for (int i = 0; i < d->nframes; i++) free(d->frames[i].px);
        free(d->frames);
    }
    d->frames = nf;
    d->w = s->w;
    d->h = s->h;
    d->nframes = s->nframes;
    d->cap = s->nframes;
    d->cur = s->cur < 0 ? 0 : (s->cur >= s->nframes ? s->nframes - 1 : s->cur);
    d->loop_count = s->loop_count;
    return 1;
}

int pdoc_undo(PdocHistory *h, PaintDoc *d)
{
    if (!h || !d || h->undo.count <= 0) return 0;
    PdocSnap s = h->undo.items[--h->undo.count];
    PdocSnap *inv = capture_like(d, &s);
    if (!inv) {
        h->undo.items[h->undo.count++] = s;
        return 0;
    }
    if (!restore_snap(d, &s)) {
        snap_free(inv); free(inv);
        h->undo.items[h->undo.count++] = s;
        return 0;
    }
    if (stack_push(&h->redo, inv) != 0) snap_free(inv);
    free(inv);
    snap_free(&s);
    return 1;
}

int pdoc_redo(PdocHistory *h, PaintDoc *d)
{
    if (!h || !d || h->redo.count <= 0) return 0;
    PdocSnap s = h->redo.items[--h->redo.count];
    PdocSnap *inv = capture_like(d, &s);
    if (!inv) {
        h->redo.items[h->redo.count++] = s;
        return 0;
    }
    if (!restore_snap(d, &s)) {
        snap_free(inv); free(inv);
        h->redo.items[h->redo.count++] = s;
        return 0;
    }
    if (stack_push(&h->undo, inv) != 0) snap_free(inv);
    free(inv);
    snap_free(&s);
    return 1;
}

int pdoc_can_undo(const PdocHistory *h) { return h && h->undo.count > 0; }
int pdoc_can_redo(const PdocHistory *h) { return h && h->redo.count > 0; }
