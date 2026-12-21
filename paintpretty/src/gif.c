/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* gif.c - from-scratch GIF87a/89a decoder (animation, disposal, transparency)
 * and GIF89a encoder (median-cut palette + LZW) for paintpretty. */
#define _GNU_SOURCE
#include "gif.h"
#include "pc.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GIF_MAX_DIM      8192
#define GIF_MAX_PIXELS   (16u * 1024u * 1024u)
#define GIF_MAX_FRAMES   1024
#define GIF_MAX_TOTAL    (512ull * 1024ull * 1024ull)

static void gif_err(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static int gif_le16(const uint8_t *p) { return (int)p[0] | ((int)p[1] << 8); }

void pgif_free_image(PgifImage *img)
{
    if (!img) return;
    if (img->frames) {
        for (int i = 0; i < img->nframes; i++) free(img->frames[i].px);
        free(img->frames);
    }
    memset(img, 0, sizeof(*img));
}

/* ------------------------------------------------------------------ */
/* Decoding                                                           */
/* ------------------------------------------------------------------ */

/* Read GIF data sub-blocks into b (or skip them when b is NULL). */
static int gif_read_subblocks(const uint8_t *data, size_t len, size_t *pos, PcBuf *b,
                              size_t max_bytes)
{
    size_t total = 0;
    for (;;) {
        if (*pos >= len) return -1;
        unsigned n = data[(*pos)++];
        if (n == 0) break;
        if (*pos + n > len) return -1;
        total += n;
        if (max_bytes && total > max_bytes) return -1;
        if (b && pc_buf_append(b, (const char *)(data + *pos), n) != 0) return -1;
        *pos += n;
    }
    return 0;
}

/* LZW decode into out[0..npix-1].  Returns 0 on success. */
static int gif_lzw_decode(const uint8_t *src, size_t srclen, int min_code_size,
                          uint8_t *out, size_t npix, char *err, size_t errcap)
{
    if (min_code_size < 2 || min_code_size > 8) {
        gif_err(err, errcap, "invalid LZW minimum code size %d", min_code_size);
        return -1;
    }
    uint16_t prefix[4096];
    uint8_t suffix[4096];
    uint8_t stack[4096];
    const int clear = 1 << min_code_size;
    const int end = clear + 1;
    int code_size = min_code_size + 1;
    int next_code = end + 1;
    int prev_code = -1;
    uint8_t first_prev = 0;
    size_t bitpos = 0, outn = 0;
    const size_t total_bits = srclen * 8u;
    (void)prefix;
    (void)suffix;

    while (outn < npix) {
        if (bitpos + (size_t)code_size > total_bits) {
            gif_err(err, errcap, "truncated LZW data");
            return -1;
        }
        uint32_t code = 0;
        for (int i = 0; i < code_size; i++) {
            size_t bp = bitpos + (size_t)i;
            if (src[bp >> 3] & (1u << (bp & 7u))) code |= 1u << i;
        }
        bitpos += (size_t)code_size;

        if (code == (uint32_t)clear) {
            code_size = min_code_size + 1;
            next_code = end + 1;
            prev_code = -1;
            continue;
        }
        if (code == (uint32_t)end) {
            if (outn < npix) {
                gif_err(err, errcap, "LZW end code before all pixels");
                return -1;
            }
            return 0;
        }
        if (prev_code < 0) {
            if (code >= (uint32_t)clear) {
                gif_err(err, errcap, "LZW code before clear is invalid");
                return -1;
            }
            out[outn++] = (uint8_t)code;
            prev_code = (int)code;
            first_prev = (uint8_t)code;
            continue;
        }

        int in_code = (int)code;
        int sp = 0;
        uint8_t first = 0;
        if (code < (uint32_t)next_code) {
            int cur = (int)code;
            while (cur >= clear) {
                if (cur >= 4096 || sp >= 4096) {
                    gif_err(err, errcap, "LZW dictionary chain is corrupt");
                    return -1;
                }
                stack[sp++] = suffix[cur];
                cur = prefix[cur];
            }
            if (cur < 0 || cur >= clear) {
                gif_err(err, errcap, "LZW dictionary chain is corrupt");
                return -1;
            }
            first = (uint8_t)cur;
            if (sp >= 4096) {
                gif_err(err, errcap, "LZW dictionary chain is corrupt");
                return -1;
            }
            stack[sp++] = (uint8_t)cur;
        } else if (code == (uint32_t)next_code) {
            first = first_prev;
            if (sp >= 4096) {
                gif_err(err, errcap, "LZW dictionary chain is corrupt");
                return -1;
            }
            stack[sp++] = first; /* appended after the prev string */
            int cur = prev_code;
            while (cur >= clear) {
                if (cur >= 4096 || sp >= 4096) {
                    gif_err(err, errcap, "LZW dictionary chain is corrupt");
                    return -1;
                }
                stack[sp++] = suffix[cur];
                cur = prefix[cur];
            }
            if (cur < 0 || cur >= clear || sp >= 4096) {
                gif_err(err, errcap, "LZW dictionary chain is corrupt");
                return -1;
            }
            stack[sp++] = (uint8_t)cur;
        } else {
            gif_err(err, errcap, "invalid LZW code %u (next %d)", code, next_code);
            return -1;
        }

        for (int i = sp - 1; i >= 0 && outn < npix; i--) out[outn++] = stack[i];
        if (outn >= npix) break;

        if (next_code < 4096) {
            prefix[next_code] = (uint16_t)prev_code;
            suffix[next_code] = first;
            next_code++;
            if (next_code == (1 << code_size) && code_size < 12) code_size++;
        }
        prev_code = in_code;
        first_prev = first;
    }
    return outn == npix ? 0 : -1;
}

static int gif_interlace_map(int *map, int h)
{
    static const int starts[4] = { 0, 4, 2, 1 };
    static const int steps[4] = { 8, 8, 4, 2 };
    int n = 0;
    for (int p = 0; p < 4; p++)
        for (int r = starts[p]; r < h; r += steps[p]) {
            if (n >= h) return -1;
            map[r] = n++;
        }
    return n == h ? 0 : -1;
}

int pgif_decode(const uint8_t *data, size_t len, PgifImage *out, char *err, size_t errcap)
{
    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    out->loop_count = -1;
    if (!data || len < 13) {
        gif_err(err, errcap, "not a GIF (file is too short)");
        return -1;
    }
    if (memcmp(data, "GIF87a", 6) != 0 && memcmp(data, "GIF89a", 6) != 0) {
        gif_err(err, errcap, "not a GIF87a/GIF89a file");
        return -1;
    }
    int w = gif_le16(data + 6), h = gif_le16(data + 8);
    if (w < 1 || h < 1 || w > GIF_MAX_DIM || h > GIF_MAX_DIM ||
        (uint64_t)w * (uint64_t)h > GIF_MAX_PIXELS) {
        gif_err(err, errcap, "GIF dimensions are out of range (%dx%d)", w, h);
        return -1;
    }
    uint8_t packed = data[10];
    size_t pos = 13;
    uint8_t gct[768];
    int gct_count = 0;
    if (packed & 0x80u) {
        gct_count = 1 << ((packed & 7u) + 1);
        if (pos + (size_t)gct_count * 3u > len) {
            gif_err(err, errcap, "truncated global color table");
            return -1;
        }
        memcpy(gct, data + pos, (size_t)gct_count * 3u);
        pos += (size_t)gct_count * 3u;
    }

    size_t npix = (size_t)w * (size_t)h;
    uint8_t *canvas = (uint8_t *)calloc(npix, 4u);
    if (!canvas) { gif_err(err, errcap, "out of memory"); return -1; }

    uint8_t *saved = NULL;
    PcBuf ext, img;
    pc_buf_init(&ext);
    pc_buf_init(&img);
    PcBuf idxbuf;
    pc_buf_init(&idxbuf);
    int pending_disposal = 0, pending_delay = 0, pending_trans = -1;
    int pending_trans_flag = 0;
    int rc = -1;
    uint64_t total_frame_bytes = 0;
    int have_gce = 0;

    while (pos < len) {
        uint8_t intro = data[pos++];
        if (intro == 0x3B) break;
        if (intro == 0x21) {
            if (pos >= len) { gif_err(err, errcap, "truncated extension"); goto done; }
            uint8_t label = data[pos++];
            pc_buf_clear(&ext);
            if (gif_read_subblocks(data, len, &pos, &ext, 1u << 20) != 0) {
                gif_err(err, errcap, "damaged GIF extension block");
                goto done;
            }
            if (label == 0xF9 && ext.len >= 4u) {
                uint8_t gp = (uint8_t)ext.s[0];
                pending_disposal = (gp >> 2) & 7;
                pending_delay = (uint8_t)ext.s[1] | ((int)(uint8_t)ext.s[2] << 8);
                pending_trans_flag = gp & 1;
                pending_trans = pending_trans_flag ? (uint8_t)ext.s[3] : -1;
                have_gce = 1;
            } else if (label == 0xFF && (ext.len == 14u || ext.len >= 15u)) {
                if ((memcmp(ext.s, "NETSCAPE2.0", 11) == 0 ||
                     memcmp(ext.s, "ANIMEXTS1.0", 11) == 0) &&
                    (uint8_t)ext.s[11] == 1) {
                    out->loop_count = (uint8_t)ext.s[12] | ((int)(uint8_t)ext.s[13] << 8);
                }
            }
            continue;
        }
        if (intro != 0x2C) {
            gif_err(err, errcap, "unexpected GIF block 0x%02X", intro);
            goto done;
        }
        if (pos + 9u > len) { gif_err(err, errcap, "truncated image descriptor"); goto done; }
        int left = gif_le16(data + pos);
        int top = gif_le16(data + pos + 2);
        int iw = gif_le16(data + pos + 4);
        int ih = gif_le16(data + pos + 6);
        uint8_t ipacked = data[pos + 8];
        pos += 9u;
        if (iw < 1 || ih < 1 || iw > GIF_MAX_DIM || ih > GIF_MAX_DIM ||
            (uint64_t)iw * (uint64_t)ih > GIF_MAX_PIXELS) {
            gif_err(err, errcap, "GIF frame dimensions are out of range (%dx%d)", iw, ih);
            goto done;
        }
        uint8_t lct[768];
        const uint8_t *table = gct;
        int table_count = gct_count;
        if (ipacked & 0x80u) {
            table_count = 1 << ((ipacked & 7u) + 1);
            if (pos + (size_t)table_count * 3u > len) {
                gif_err(err, errcap, "truncated local color table");
                goto done;
            }
            memcpy(lct, data + pos, (size_t)table_count * 3u);
            pos += (size_t)table_count * 3u;
            table = lct;
        }
        if (!table || table_count < 1) {
            gif_err(err, errcap, "GIF frame has no color table");
            goto done;
        }
        if (pos >= len) { gif_err(err, errcap, "missing LZW minimum code size"); goto done; }
        int min_code = data[pos++];
        pc_buf_clear(&ext);
        /* The per-frame extension buffer is reused for LZW sub-blocks. */
        pc_buf_clear(&img);
        if (gif_read_subblocks(data, len, &pos, &img, 1u << 30) != 0) {
            gif_err(err, errcap, "damaged GIF image data");
            goto done;
        }
        size_t ipix = (size_t)iw * (size_t)ih;
        if (ipix == 0 || ipix > GIF_MAX_PIXELS) {
            gif_err(err, errcap, "GIF image is too large");
            goto done;
        }
        pc_buf_clear(&idxbuf);
        if (pc_buf_reserve(&idxbuf, ipix) != 0) {
            gif_err(err, errcap, "out of memory");
            goto done;
        }
        idxbuf.len = ipix;
        ((char *)pc_buf_cstr(&idxbuf))[ipix] = '\0';
        if (gif_lzw_decode((const uint8_t *)pc_buf_cstr(&img), img.len, min_code,
                           (uint8_t *)pc_buf_cstr(&idxbuf), ipix, err, errcap) != 0)
            goto done;

        int *r = (int *)malloc((size_t)ih * sizeof(int));
        if (!r) { gif_err(err, errcap, "out of memory"); goto done; }
        if (ipacked & 0x40u) {
            int *tmp = (int *)malloc((size_t)ih * sizeof(int));
            if (!tmp || gif_interlace_map(tmp, ih) != 0) {
                free(tmp); free(r);
                gif_err(err, errcap, "invalid interlaced GIF");
                goto done;
            }
            for (int y = 0; y < ih; y++) r[y] = tmp[y];
            free(tmp);
        } else {
            for (int y = 0; y < ih; y++) r[y] = y;
        }

        if (pending_disposal == 3) {
            free(saved);
            saved = (uint8_t *)malloc(npix * 4u);
            if (!saved) { free(r); gif_err(err, errcap, "out of memory"); goto done; }
            memcpy(saved, canvas, npix * 4u);
        }

        int x0 = left < 0 ? 0 : left;
        int y0 = top < 0 ? 0 : top;
        int x1 = left + iw; if (x1 > w) x1 = w;
        int y1 = top + ih; if (y1 > h) y1 = h;
        for (int y = y0; y < y1; y++) {
            int sy = r[y - top];
            for (int x = x0; x < x1; x++) {
                int sx = x - left;
                int ci = ((const uint8_t *)pc_buf_cstr(&idxbuf))[(size_t)sy * (size_t)iw + (size_t)sx];
                if (pending_trans >= 0 && ci == pending_trans) continue;
                if (ci < 0 || ci >= table_count) {
                    free(r);
                    gif_err(err, errcap, "GIF color index out of range");
                    goto done;
                }
                uint8_t *d = canvas + ((size_t)y * (size_t)w + (size_t)x) * 4u;
                d[0] = table[ci * 3 + 0];
                d[1] = table[ci * 3 + 1];
                d[2] = table[ci * 3 + 2];
                d[3] = 255;
            }
        }
        free(r);

        if (out->nframes >= GIF_MAX_FRAMES ||
            total_frame_bytes + npix * 4u > GIF_MAX_TOTAL) {
            gif_err(err, errcap, "GIF has too many frames");
            goto done;
        }
        PgifFrame *nf = (PgifFrame *)realloc(out->frames, (size_t)(out->nframes + 1) * sizeof(PgifFrame));
        if (!nf) { gif_err(err, errcap, "out of memory"); goto done; }
        out->frames = nf;
        PgifFrame *fr = &out->frames[out->nframes];
        memset(fr, 0, sizeof(*fr));
        fr->px = (uint8_t *)malloc(npix * 4u);
        if (!fr->px) { gif_err(err, errcap, "out of memory"); goto done; }
        memcpy(fr->px, canvas, npix * 4u);
        fr->delay_cs = pending_delay;
        fr->disposal = pending_disposal;
        fr->transparent = pending_trans_flag;
        out->nframes++;
        total_frame_bytes += npix * 4u;

        if (pending_disposal == 2) {
            if (x1 > x0 && y1 > y0) {
                for (int y = y0; y < y1; y++)
                    memset(canvas + ((size_t)y * (size_t)w + (size_t)x0) * 4u, 0,
                           (size_t)(x1 - x0) * 4u);
            }
        } else if (pending_disposal == 3 && saved) {
            memcpy(canvas, saved, npix * 4u);
        }
        pending_disposal = 0;
        pending_delay = 0;
        pending_trans = -1;
        pending_trans_flag = 0;
        have_gce = 0;
        (void)have_gce;
    }

    if (out->nframes < 1) {
        gif_err(err, errcap, "GIF contains no frames");
        goto done;
    }
    out->width = w;
    out->height = h;
    rc = 0;
done:
    free(saved);
    free(canvas);
    pc_buf_free(&ext);
    pc_buf_free(&img);
    pc_buf_free(&idxbuf);
    if (rc != 0) pgif_free_image(out);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Encoding: palette / median cut                                     */
/* ------------------------------------------------------------------ */

typedef struct {
    int r0, r1, g0, g1, b0, b1;
    int rmin, rmax, gmin, gmax, bmin, bmax;
    uint64_t count, rs, gs, bs;
} GifBox;

static void gif_box_recompute(GifBox *bx, const uint32_t *cnt, const uint64_t *rs,
                              const uint64_t *gs, const uint64_t *bs)
{
    bx->count = bx->rs = bx->gs = bx->bs = 0;
    bx->rmin = bx->gmin = bx->bmin = 32;
    bx->rmax = bx->gmax = bx->bmax = -1;
    for (int r = bx->r0; r <= bx->r1; r++)
        for (int g = bx->g0; g <= bx->g1; g++)
            for (int b = bx->b0; b <= bx->b1; b++) {
                int idx = (r << 10) | (g << 5) | b;
                uint32_t c = cnt[idx];
                if (!c) continue;
                bx->count += c;
                bx->rs += rs[idx];
                bx->gs += gs[idx];
                bx->bs += bs[idx];
                if (r < bx->rmin) bx->rmin = r;
                if (r > bx->rmax) bx->rmax = r;
                if (g < bx->gmin) bx->gmin = g;
                if (g > bx->gmax) bx->gmax = g;
                if (b < bx->bmin) bx->bmin = b;
                if (b > bx->bmax) bx->bmax = b;
            }
}

static int gif_axis_counts(const GifBox *bx, int axis, uint64_t axis_counts[32],
                           const uint32_t *cnt)
{
    memset(axis_counts, 0, 32 * sizeof(uint64_t));
    for (int r = bx->r0; r <= bx->r1; r++)
        for (int g = bx->g0; g <= bx->g1; g++)
            for (int b = bx->b0; b <= bx->b1; b++) {
                int idx = (r << 10) | (g << 5) | b;
                uint32_t c = cnt[idx];
                if (!c) continue;
                int v = axis == 0 ? r : (axis == 1 ? g : b);
                axis_counts[v] += c;
            }
    return 0;
}

/* Encode frame indices with GIF LZW.  Writes the min-code-size byte, sub-blocks
 * and the terminating zero block into out. Returns 0 on success. */
static int gif_write_lzw(PcBuf *out, const uint8_t *idx, int npix, int min_code,
                         uint32_t *keys, uint16_t *vals)
{
    const int clear = 1 << min_code;
    const int end = clear + 1;
    const int hash_size = 8192;
    int code_size = min_code + 1;
    int next = end + 1;

    memset(keys, 0xFF, (size_t)hash_size * sizeof(uint32_t));
    uint8_t block[255];
    int block_len = 0;
    uint32_t bits = 0;
    int nbits = 0;
    int oom = 0;

#define BW_PUT_BYTE(byte) do { \
        block[block_len++] = (uint8_t)(byte); \
        if (block_len == 255) { \
            if (pc_buf_appendc(out, (char)255) != 0 || \
                pc_buf_append(out, (const char *)block, 255) != 0) oom = 1; \
            block_len = 0; \
        } \
    } while (0)
#define BW_CODE(code, size) do { \
        bits |= (uint32_t)(code) << nbits; \
        nbits += (size); \
        while (nbits >= 8 && !oom) { \
            BW_PUT_BYTE(bits & 0xFFu); \
            bits >>= 8; \
            nbits -= 8; \
        } \
    } while (0)

    if (pc_buf_appendc(out, (char)min_code) != 0) return -1;
    BW_CODE(clear, code_size);

    int cur = (int)idx[0];
    for (int i = 1; i < npix; i++) {
        int sym = (int)idx[i];
        uint32_t key = ((uint32_t)cur << 8) | (uint32_t)sym;
        uint32_t h = ((key * 2654435761u) >> 19) & (uint32_t)(hash_size - 1);
        int found = -1;
        while (keys[h] != 0xFFFFFFFFu) {
            if (keys[h] == key) { found = vals[h]; break; }
            h = (h + 1u) & (uint32_t)(hash_size - 1);
        }
        if (found >= 0) {
            cur = found;
        } else {
            BW_CODE(cur, code_size);
            if (next < 4096) {
                keys[h] = key;
                vals[h] = (uint16_t)next;
                next++;
                if (next > (1 << code_size) && code_size < 12) code_size++;
            } else {
                BW_CODE(clear, code_size);
                memset(keys, 0xFF, (size_t)hash_size * sizeof(uint32_t));
                next = end + 1;
                code_size = min_code + 1;
            }
            cur = sym;
        }
        if (oom) return -1;
    }
    BW_CODE(cur, code_size);
    BW_CODE(end, code_size);
    if (nbits > 0) BW_PUT_BYTE(bits & 0xFFu);
    if (block_len > 0) {
        if (pc_buf_appendc(out, (char)block_len) != 0 ||
            pc_buf_append(out, (const char *)block, (size_t)block_len) != 0)
            oom = 1;
    }
    if (pc_buf_appendc(out, '\0') != 0) oom = 1;
#undef BW_CODE
#undef BW_PUT_BYTE
    return oom ? -1 : 0;
}

int pgif_encode(const uint8_t *rgba_frames, int nframes, int w, int h,
                const int *delays_cs, int loop_count, int flatten,
                uint8_t **out, size_t *out_len, char *err, size_t errcap)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (!rgba_frames || nframes < 1 || w < 1 || h < 1 ||
        w > GIF_MAX_DIM || h > GIF_MAX_DIM ||
        (uint64_t)w * (uint64_t)h > GIF_MAX_PIXELS || nframes > GIF_MAX_FRAMES) {
        gif_err(err, errcap, "invalid GIF image/frame size");
        return -1;
    }
    size_t npix = (size_t)w * (size_t)h;
    int rc = -1;
    uint32_t *cnt = (uint32_t *)calloc(32768, sizeof(uint32_t));
    uint64_t *rs = (uint64_t *)calloc(32768, sizeof(uint64_t));
    uint64_t *gs = (uint64_t *)calloc(32768, sizeof(uint64_t));
    uint64_t *bs = (uint64_t *)calloc(32768, sizeof(uint64_t));
    uint8_t *map = (uint8_t *)calloc(32768, 1);
    uint32_t *keys = (uint32_t *)malloc(8192 * sizeof(uint32_t));
    uint16_t *vals = (uint16_t *)malloc(8192 * sizeof(uint16_t));
    uint8_t *idx = (uint8_t *)malloc(npix);
    uint8_t pal_r[256], pal_g[256], pal_b[256];
    memset(pal_r, 0, sizeof(pal_r));
    memset(pal_g, 0, sizeof(pal_g));
    memset(pal_b, 0, sizeof(pal_b));
    if (!cnt || !rs || !gs || !bs || !map || !keys || !vals || !idx) {
        gif_err(err, errcap, "out of memory");
        goto cleanup;
    }
    memset(keys, 0xFF, 8192 * sizeof(uint32_t));

    int has_trans = 0;
    uint64_t hist_total = 0;
    for (int f = 0; f < nframes; f++) {
        const uint8_t *px = rgba_frames + (size_t)f * npix * 4u;
        for (size_t i = 0; i < npix; i++) {
            const uint8_t *p = px + i * 4u;
            uint32_t r, g, b;
            int opaque;
            if (flatten) {
                opaque = 1;
                unsigned a = p[3];
                r = (uint32_t)(((unsigned)p[0] * a + 255u * (255u - a) + 127u) / 255u);
                g = (uint32_t)(((unsigned)p[1] * a + 255u * (255u - a) + 127u) / 255u);
                b = (uint32_t)(((unsigned)p[2] * a + 255u * (255u - a) + 127u) / 255u);
            } else if (p[3] < 128) {
                has_trans = 1;
                opaque = 0;
                r = g = b = 0;
            } else {
                opaque = 1;
                r = p[0]; g = p[1]; b = p[2];
            }
            if (!opaque) continue;
            int bi = ((int)(r >> 3) << 10) | ((int)(g >> 3) << 5) | (int)(b >> 3);
            cnt[bi]++;
            rs[bi] += r;
            gs[bi] += g;
            bs[bi] += b;
            hist_total++;
        }
    }

    int base = has_trans ? 1 : 0;
    int max_colors = 256 - base;
    GifBox boxes[256];
    int nboxes = 0;
    if (hist_total > 0) {
        boxes[0] = (GifBox){ 0, 31, 0, 31, 0, 31, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        gif_box_recompute(&boxes[0], cnt, rs, gs, bs);
        nboxes = 1;
        while (nboxes < max_colors) {
            int best = -1;
            uint64_t best_score = 0;
            for (int i = 0; i < nboxes; i++) {
                GifBox *bx = &boxes[i];
                if (bx->count == 0) continue;
                int sr = bx->rmax - bx->rmin;
                int sg = bx->gmax - bx->gmin;
                int sb = bx->bmax - bx->bmin;
                if (sr < 0 || sg < 0 || sb < 0) continue;
                if (sr + sg + sb <= 0) continue;
                uint64_t score = bx->count * (uint64_t)(sr + sg + sb + 1);
                if (score > best_score) { best_score = score; best = i; }
            }
            if (best < 0) break;
            GifBox orig = boxes[best];
            int sr = orig.rmax - orig.rmin;
            int sg = orig.gmax - orig.gmin;
            int sb = orig.bmax - orig.bmin;
            int axis = (sr >= sg && sr >= sb) ? 0 : (sg >= sb ? 1 : 2);
            int lo = axis == 0 ? orig.rmin : (axis == 1 ? orig.gmin : orig.bmin);
            int hi = axis == 0 ? orig.rmax : (axis == 1 ? orig.gmax : orig.bmax);
            if (lo >= hi) continue;
            uint64_t ac[32];
            gif_axis_counts(&orig, axis, ac, cnt);
            uint64_t target = (orig.count + 1u) / 2u;
            uint64_t cum = 0;
            int split = lo;
            for (int c = lo; c <= hi; c++) {
                cum += ac[c];
                if (cum >= target) { split = c; break; }
            }
            if (split >= hi) split = hi - 1;
            if (split < lo) split = lo;
            GifBox left = orig, right = orig;
            if (axis == 0) { left.r1 = split; right.r0 = split + 1; }
            else if (axis == 1) { left.g1 = split; right.g0 = split + 1; }
            else { left.b1 = split; right.b0 = split + 1; }
            gif_box_recompute(&left, cnt, rs, gs, bs);
            gif_box_recompute(&right, cnt, rs, gs, bs);
            if (left.count == 0 || right.count == 0) break;
            boxes[best] = left;
            boxes[nboxes++] = right;
        }
    }
    int ncolors = nboxes;
    int pal_count = base + ncolors;
    for (int i = 0; i < ncolors; i++) {
        GifBox *bx = &boxes[i];
        pal_r[base + i] = (uint8_t)((bx->rs + bx->count / 2u) / bx->count);
        pal_g[base + i] = (uint8_t)((bx->gs + bx->count / 2u) / bx->count);
        pal_b[base + i] = (uint8_t)((bx->bs + bx->count / 2u) / bx->count);
    }
    for (int bi = 0; bi < 32768; bi++) {
        if (!cnt[bi]) continue;
        int rc0 = ((bi >> 10) & 31) * 8 + 4;
        int gc0 = ((bi >> 5) & 31) * 8 + 4;
        int bc0 = (bi & 31) * 8 + 4;
        int best = 0;
        unsigned bestd = 0xFFFFFFFFu;
        for (int i = 0; i < ncolors; i++) {
            int dr = (int)pal_r[base + i] - rc0;
            int dg = (int)pal_g[base + i] - gc0;
            int db = (int)pal_b[base + i] - bc0;
            unsigned d = (unsigned)(dr * dr + dg * dg + db * db);
            if (d < bestd) { bestd = d; best = i; if (d == 0) break; }
        }
        map[bi] = (uint8_t)(base + best);
    }

    int table_size = 2;
    while (table_size < pal_count && table_size < 256) table_size <<= 1;
    int size_code = 0;
    while ((1 << (size_code + 1)) < table_size) size_code++;
    int min_code = 2;
    while ((1 << min_code) < pal_count && min_code < 8) min_code++;

    PcBuf b;
    pc_buf_init(&b);
#define GPUT(expr) do { if ((expr) != 0) { gif_err(err, errcap, "out of memory"); goto enc_fail; } } while (0)
#define GPUTC(c) GPUT(pc_buf_appendc(&b, (char)(c)))
#define GPUT16(v) do { unsigned vv = (unsigned)(v); GPUTC(vv & 255u); GPUTC((vv >> 8) & 255u); } while (0)

    GPUT(pc_buf_append(&b, "GIF89a", 6));
    GPUT16(w);
    GPUT16(h);
    GPUTC(0x80u | 0x70u | (unsigned)size_code);
    GPUTC(0);
    GPUTC(0);
    for (int i = 0; i < table_size; i++) {
        int pi = i < pal_count ? i : 0;
        GPUTC(pi < pal_count ? pal_r[pi] : 0);
        GPUTC(pi < pal_count ? pal_g[pi] : 0);
        GPUTC(pi < pal_count ? pal_b[pi] : 0);
    }
    if (nframes > 1 && loop_count >= 0) {
        GPUTC(0x21); GPUTC(0xFF); GPUTC(0x0B);
        GPUT(pc_buf_append(&b, "NETSCAPE2.0", 11));
        GPUTC(0x03); GPUTC(0x01);
        GPUT16((unsigned)loop_count & 0xFFFFu);
        GPUTC(0x00);
    }
    for (int f = 0; f < nframes; f++) {
        const uint8_t *px = rgba_frames + (size_t)f * npix * 4u;
        for (size_t i = 0; i < npix; i++) {
            const uint8_t *p = px + i * 4u;
            if (!flatten && p[3] < 128) {
                idx[i] = 0;
            } else {
                uint32_t r, g, bl;
                if (flatten) {
                    unsigned a = p[3];
                    r = (uint32_t)(((unsigned)p[0] * a + 255u * (255u - a) + 127u) / 255u);
                    g = (uint32_t)(((unsigned)p[1] * a + 255u * (255u - a) + 127u) / 255u);
                    bl = (uint32_t)(((unsigned)p[2] * a + 255u * (255u - a) + 127u) / 255u);
                } else { r = p[0]; g = p[1]; bl = p[2]; }
                int bi = ((int)(r >> 3) << 10) | ((int)(g >> 3) << 5) | (int)(bl >> 3);
                idx[i] = map[bi];
            }
        }
        int delay = delays_cs ? delays_cs[f] : 10;
        if (delay < 0) delay = 10;
        if (delay > 65535) delay = 65535;
        GPUTC(0x21); GPUTC(0xF9); GPUTC(0x04);
        GPUTC((unsigned)((2 << 2) | (has_trans ? 1 : 0)));
        GPUT16((unsigned)delay);
        GPUTC(0);
        GPUTC(0);
        GPUTC(0x2C);
        GPUT16(0); GPUT16(0); GPUT16(w); GPUT16(h);
        GPUTC(0);
        if (gif_write_lzw(&b, idx, (int)npix, min_code, keys, vals) != 0) {
            gif_err(err, errcap, "out of memory");
            goto enc_fail;
        }
    }
    GPUTC(0x3B);
#undef GPUTC
#undef GPUT16
#undef GPUT
    {
        size_t len = 0;
        char *data = pc_buf_take(&b, &len);
        if (!data) { gif_err(err, errcap, "out of memory"); goto cleanup; }
        rc = 0;
        if (out) *out = (uint8_t *)data;
        else free(data);
        if (out_len) *out_len = len;
    }
    goto cleanup;
enc_fail:
    pc_buf_free(&b);
cleanup:
    free(cnt); free(rs); free(gs); free(bs); free(map);
    free(keys); free(vals); free(idx);
    if (rc != 0) {
        if (out) { free(*out); *out = NULL; }
        if (out_len) *out_len = 0;
    }
    return rc;
}
