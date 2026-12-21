/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* preview.c - text/image/binary preview for filepretty (stb_image for raster files). */
#define _GNU_SOURCE
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STB_IMAGE_IMPLEMENTATION
#include "preview.h"
#include "pc.h"
#include "stb_image.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PV_TEXT_MAX (128u * 1024u)
#define PV_MAX_DIM 8192
#define PV_MAX_PIXELS (8u * 1024u * 1024u)

void preview_free(PreviewData *pv)
{
    if (!pv) return;
    free(pv->text);
    free(pv->img);
    memset(pv, 0, sizeof(*pv));
}

static int image_ext(const char *path)
{
    static const char *const exts[] = {
        ".png", ".jpg", ".jpeg", ".jpe", ".jfif", ".bmp", ".dib", ".tga",
        ".gif", ".psd", ".hdr", ".pic", ".pnm", ".pgm", ".ppm", ".pbm", NULL
    };
    for (int i = 0; exts[i]; i++)
        if (pc_ci_ends_with(path, exts[i])) return 1;
    return 0;
}

static int looks_binary(const unsigned char *d, size_t n)
{
    size_t scan = n < 4096u ? n : 4096u;
    size_t bad = 0;
    for (size_t i = 0; i < scan; i++) {
        unsigned char c = d[i];
        if (c == 0) return 1;
        if (c == 0x7F) { bad++; continue; }
        if (c < 0x20 && c != '\t' && c != '\n' && c != '\r' && c != '\f' && c != '\b') bad++;
    }
    return scan > 0 && bad * 10u > scan * 3u;
}

void preview_load(PreviewData *pv, const char *path, int is_dir)
{
    if (!pv) return;
    preview_free(pv);
    if (is_dir) {
        pv->kind = PV_DIR;
        return;
    }
    if (!path || !path[0]) return;

    if (image_ext(path)) {
        int iw = 0, ih = 0, comp = 0;
        if (stbi_info(path, &iw, &ih, &comp)) {
            if (iw < 1 || ih < 1 || iw > PV_MAX_DIM || ih > PV_MAX_DIM ||
                (uint64_t)(unsigned)iw * (uint64_t)(unsigned)ih > PV_MAX_PIXELS) {
                pv->kind = PV_ERROR;
                snprintf(pv->msg, sizeof(pv->msg),
                         "Image is too large to preview (%dx%d)", iw, ih);
                return;
            }
            unsigned char *px = stbi_load(path, &iw, &ih, &comp, 4);
            if (!px) {
                pv->kind = PV_ERROR;
                const char *why = stbi_failure_reason();
                snprintf(pv->msg, sizeof(pv->msg), "Cannot decode image: %s",
                         why ? why : "unsupported format");
                return;
            }
            pv->kind = PV_IMAGE;
            pv->img = px;
            pv->img_w = iw;
            pv->img_h = ih;
            return;
        }
        /* Not an image stb recognises: fall through and preview as text/binary. */
    }

    FILE *f = fopen(path, "rb");
    if (!f) {
        pv->kind = PV_ERROR;
        snprintf(pv->msg, sizeof(pv->msg), "Cannot open file: %s", strerror(errno));
        return;
    }
    unsigned char *buf = (unsigned char *)malloc(PV_TEXT_MAX + 1u);
    if (!buf) {
        fclose(f);
        pv->kind = PV_ERROR;
        snprintf(pv->msg, sizeof(pv->msg), "Out of memory");
        return;
    }
    size_t n = fread(buf, 1, PV_TEXT_MAX, f);
    if (ferror(f)) {
        fclose(f);
        free(buf);
        pv->kind = PV_ERROR;
        snprintf(pv->msg, sizeof(pv->msg), "Cannot read file: %s", strerror(errno));
        return;
    }
    fclose(f);
    buf[n] = '\0';
    if (looks_binary(buf, n)) {
        free(buf);
        pv->kind = PV_BINARY;
        return;
    }
    pv->kind = PV_TEXT;
    pv->text = (char *)buf;
    pv->text_len = n;
}
