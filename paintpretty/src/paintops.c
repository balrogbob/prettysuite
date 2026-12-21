/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* paintops.c - pure pixel drawing primitives for RGBA frames. */
#include "paintops.h"
#include "font.h"
#include "pc.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

void pop_blend_px(uint8_t *d, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    if (!d || a == 0) return;
    if (a == 255) { d[0] = r; d[1] = g; d[2] = b; d[3] = 255; return; }
    unsigned sa = a;
    unsigned da = d[3];
    unsigned da2 = (da * (255u - sa) + 127u) / 255u;
    unsigned oa = sa + da2;
    if (oa == 0) return;
    d[0] = (uint8_t)(((unsigned)r * sa + (unsigned)d[0] * da2 + oa / 2u) / oa);
    d[1] = (uint8_t)(((unsigned)g * sa + (unsigned)d[1] * da2 + oa / 2u) / oa);
    d[2] = (uint8_t)(((unsigned)b * sa + (unsigned)d[2] * da2 + oa / 2u) / oa);
    d[3] = (uint8_t)oa;
}

static void put_pixel(uint8_t *px, int w, int h, int x, int y, uint8_t r, uint8_t g,
                      uint8_t b, int erase)
{
    if (x < 0 || y < 0 || x >= w || y >= h) return;
    uint8_t *d = px + ((size_t)y * (size_t)w + (size_t)x) * 4u;
    if (erase) { d[0] = d[1] = d[2] = d[3] = 0; }
    else { d[0] = r; d[1] = g; d[2] = b; d[3] = 255; }
}

void pop_stamp_disc(uint8_t *px, int w, int h, float cx, float cy, int size,
                    uint32_t rgb, int erase)
{
    if (!px || w < 1 || h < 1) return;
    if (size < 1) size = 1;
    float rad = (float)size * 0.5f - 0.25f;
    if (rad < 0.25f) rad = 0.25f;
    float rad2 = rad * rad + 0.0001f;
    int x0 = (int)floorf(cx - rad - 1.0f), x1 = (int)ceilf(cx + rad + 1.0f);
    int y0 = (int)floorf(cy - rad - 1.0f), y1 = (int)ceilf(cy + rad + 1.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= w) x1 = w - 1;
    if (y1 >= h) y1 = h - 1;
    uint8_t r = (uint8_t)((rgb >> 16) & 255u);
    uint8_t g = (uint8_t)((rgb >> 8) & 255u);
    uint8_t b = (uint8_t)(rgb & 255u);
    for (int y = y0; y <= y1; y++) {
        float dy = ((float)y + 0.5f) - cy;
        for (int x = x0; x <= x1; x++) {
            float dx = ((float)x + 0.5f) - cx;
            if (dx * dx + dy * dy <= rad2)
                put_pixel(px, w, h, x, y, r, g, b, erase);
        }
    }
}

void pop_line(uint8_t *px, int w, int h, int x0, int y0, int x1, int y1,
              int thickness, uint32_t rgb, int erase)
{
    if (!px || w < 1 || h < 1) return;
    if (thickness < 1) thickness = 1;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        pop_stamp_disc(px, w, h, (float)x0 + 0.5f, (float)y0 + 0.5f, thickness, rgb, erase);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void pop_rect(uint8_t *px, int w, int h, int x0, int y0, int x1, int y1,
              int filled, int thickness, uint32_t rgb, int erase)
{
    if (!px || w < 1 || h < 1) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (x1 < 0 || y1 < 0 || x0 >= w || y0 >= h) return;
    int cx0 = clampi(x0, 0, w - 1), cx1 = clampi(x1, 0, w - 1);
    int cy0 = clampi(y0, 0, h - 1), cy1 = clampi(y1, 0, h - 1);
    if (filled) {
        uint8_t r = (uint8_t)((rgb >> 16) & 255u);
        uint8_t g = (uint8_t)((rgb >> 8) & 255u);
        uint8_t b = (uint8_t)(rgb & 255u);
        for (int y = cy0; y <= cy1; y++)
            for (int x = cx0; x <= cx1; x++)
                put_pixel(px, w, h, x, y, r, g, b, erase);
        return;
    }
    if (thickness < 1) thickness = 1;
    pop_line(px, w, h, cx0, cy0, cx1, cy0, thickness, rgb, erase);
    pop_line(px, w, h, cx0, cy1, cx1, cy1, thickness, rgb, erase);
    pop_line(px, w, h, cx0, cy0, cx0, cy1, thickness, rgb, erase);
    pop_line(px, w, h, cx1, cy0, cx1, cy1, thickness, rgb, erase);
}

void pop_ellipse(uint8_t *px, int w, int h, int x0, int y0, int x1, int y1,
                 int filled, int thickness, uint32_t rgb, int erase)
{
    if (!px || w < 1 || h < 1) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (x1 < 0 || y1 < 0 || x0 >= w || y0 >= h) return;
    if (x1 - x0 < 2 || y1 - y0 < 2) {
        pop_rect(px, w, h, x0, y0, x1, y1, filled, thickness, rgb, erase);
        return;
    }
    float cx = ((float)x0 + (float)x1) * 0.5f;
    float cy = ((float)y0 + (float)y1) * 0.5f;
    float rx = ((float)x1 - (float)x0) * 0.5f;
    float ry = ((float)y1 - (float)y0) * 0.5f;
    if (filled) {
        uint8_t r = (uint8_t)((rgb >> 16) & 255u);
        uint8_t g = (uint8_t)((rgb >> 8) & 255u);
        uint8_t b = (uint8_t)(rgb & 255u);
        int yy0 = clampi((int)ceilf(cy - ry), 0, h - 1);
        int yy1 = clampi((int)floorf(cy + ry), 0, h - 1);
        for (int y = yy0; y <= yy1; y++) {
            float dy = ((float)y - cy) / ry;
            float q = 1.0f - dy * dy;
            if (q < 0.0f) continue;
            float hw = rx * sqrtf(q);
            int xx0 = clampi((int)ceilf(cx - hw), 0, w - 1);
            int xx1 = clampi((int)floorf(cx + hw), 0, w - 1);
            for (int x = xx0; x <= xx1; x++)
                put_pixel(px, w, h, x, y, r, g, b, erase);
        }
        return;
    }
    if (thickness < 1) thickness = 1;
    int steps = (int)(6.2831853f * (rx + ry)) + 32;
    if (steps < 32) steps = 32;
    if (steps > 200000) steps = 200000;
    for (int i = 0; i < steps; i++) {
        float a = 6.2831853f * (float)i / (float)steps;
        float sx = cx + rx * cosf(a);
        float sy = cy + ry * sinf(a);
        pop_stamp_disc(px, w, h, sx, sy, thickness, rgb, erase);
    }
}

int pop_fill(uint8_t *px, int w, int h, int sx, int sy, uint32_t rgb)
{
    if (!px || w < 1 || h < 1 || sx < 0 || sy < 0 || sx >= w || sy >= h) return 0;
    uint8_t target[4];
    memcpy(target, px + ((size_t)sy * (size_t)w + (size_t)sx) * 4u, 4u);
    uint8_t fill[4] = { (uint8_t)((rgb >> 16) & 255u), (uint8_t)((rgb >> 8) & 255u),
                        (uint8_t)(rgb & 255u), 255 };
    if (target[3] == 255 && target[0] == fill[0] && target[1] == fill[1] && target[2] == fill[2])
        return 0;
    size_t cap = 2048, top = 0;
    int *stack = (int *)malloc(cap * sizeof(int));
    if (!stack) return -1;
    stack[top++] = (sy << 16) | sx;
    while (top > 0) {
        int code = stack[--top];
        int x = code & 0xFFFF;
        int y = (code >> 16) & 0xFFFF;
        uint8_t *p = px + ((size_t)y * (size_t)w + (size_t)x) * 4u;
        int match = (target[3] == 0) ? (p[3] == 0)
                    : (p[0] == target[0] && p[1] == target[1] && p[2] == target[2] && p[3] == target[3]);
        if (!match) continue;
        int lx = x, rx = x;
        for (;;) {
            int q = lx - 1;
            if (q < 0) break;
            uint8_t *pp = px + ((size_t)y * (size_t)w + (size_t)q) * 4u;
            int m = (target[3] == 0) ? (pp[3] == 0)
                    : (pp[0] == target[0] && pp[1] == target[1] && pp[2] == target[2] && pp[3] == target[3]);
            if (!m) break;
            lx = q;
        }
        for (;;) {
            int q = rx + 1;
            if (q >= w) break;
            uint8_t *pp = px + ((size_t)y * (size_t)w + (size_t)q) * 4u;
            int m = (target[3] == 0) ? (pp[3] == 0)
                    : (pp[0] == target[0] && pp[1] == target[1] && pp[2] == target[2] && pp[3] == target[3]);
            if (!m) break;
            rx = q;
        }
        for (int i = lx; i <= rx; i++)
            memcpy(px + ((size_t)y * (size_t)w + (size_t)i) * 4u, fill, 4u);

        for (int dir = -1; dir <= 1; dir += 2) {
            int ny = y + dir;
            if (ny < 0 || ny >= h) continue;
            int i = lx;
            while (i <= rx) {
                const uint8_t *pp = px + ((size_t)ny * (size_t)w + (size_t)i) * 4u;
                int m = (target[3] == 0) ? (pp[3] == 0)
                        : (pp[0] == target[0] && pp[1] == target[1] && pp[2] == target[2] && pp[3] == target[3]);
                if (!m) { i++; continue; }
                if (top >= cap) {
                    size_t nc = cap * 2u;
                    int *ns = (int *)realloc(stack, nc * sizeof(int));
                    if (!ns) { free(stack); return -1; }
                    stack = ns;
                    cap = nc;
                }
                stack[top++] = (ny << 16) | i;
                while (i <= rx) {
                    pp = px + ((size_t)ny * (size_t)w + (size_t)i) * 4u;
                    m = (target[3] == 0) ? (pp[3] == 0)
                        : (pp[0] == target[0] && pp[1] == target[1] && pp[2] == target[2] && pp[3] == target[3]);
                    if (!m) break;
                    i++;
                }
            }
        }
    }
    free(stack);
    return 1;
}

void pop_draw_text(uint8_t *px, int w, int h, int x, int y, const char *text,
                   uint32_t rgb, int font_px)
{
    if (!px || w < 1 || h < 1 || !text || !text[0]) return;
    if (font_px < 4) font_px = 4;
    if (font_px > 256) font_px = 256;
    FontFace face = FONT_SANS_BOLD;
    int asc = font_ascent(face, font_px);
    int baseline = y + asc;
    float pen = (float)x;
    uint8_t cr = (uint8_t)((rgb >> 16) & 255u);
    uint8_t cg = (uint8_t)((rgb >> 8) & 255u);
    uint8_t cb = (uint8_t)(rgb & 255u);
    size_t len = strlen(text), i = 0;
    while (i < len) {
        int adv = 1;
        uint32_t cp = pc_utf8_decode(text + i, len - i, &adv);
        if (adv < 1) adv = 1;
        i += (size_t)adv;
        const Glyph *g = font_glyph(face, font_px, cp);
        if (!g) continue;
        if (g->alpha) {
            int ox = (int)lroundf(pen) + g->xoff;
            int oy = baseline + g->yoff;
            for (int gy = 0; gy < g->h; gy++) {
                int dy = oy + gy;
                if (dy < 0 || dy >= h) continue;
                for (int gx = 0; gx < g->w; gx++) {
                    uint8_t cov = g->alpha[(size_t)gy * (size_t)g->w + (size_t)gx];
                    if (!cov) continue;
                    int dx = ox + gx;
                    if (dx < 0 || dx >= w) continue;
                    uint8_t *d = px + ((size_t)dy * (size_t)w + (size_t)dx) * 4u;
                    pop_blend_px(d, cr, cg, cb, cov);
                }
            }
        }
        pen += g->advance;
    }
}
