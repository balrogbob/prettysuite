/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* gfx.c - software RGBA canvas with SDF-based anti-aliased primitives. */
#include "gfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int clamp_int(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

uint32_t gfx_mix(uint32_t a, uint32_t b, float t) {
    t = clampf(t, 0.0f, 1.0f);
    int ar = (int)((a >> 16) & 255), ag = (int)((a >> 8) & 255), ab = (int)(a & 255);
    int br = (int)((b >> 16) & 255), bg = (int)((b >> 8) & 255), bb = (int)(b & 255);
    int r = (int)(ar + (br - ar) * t + 0.5f);
    int g = (int)(ag + (bg - ag) * t + 0.5f);
    int bl = (int)(ab + (bb - ab) * t + 0.5f);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

int canvas_init(Canvas *c, int w, int h) {
    memset(c, 0, sizeof(*c));
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    c->px = (uint8_t *)calloc((size_t)w * (size_t)h * 4u, 1);
    if (!c->px) return -1;
    c->w = w;
    c->h = h;
    c->clip_x0 = 0;
    c->clip_y0 = 0;
    c->clip_x1 = w;
    c->clip_y1 = h;
    return 0;
}

int canvas_resize(Canvas *c, int w, int h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (c->px && c->w == w && c->h == h) {
        canvas_reset_clip(c);
        return 0;
    }
    uint8_t *npx = (uint8_t *)realloc(c->px, (size_t)w * (size_t)h * 4u);
    if (!npx) return -1;
    c->px = npx;
    c->w = w;
    c->h = h;
    canvas_reset_clip(c);
    return 0;
}

void canvas_free(Canvas *c) {
    free(c->px);
    memset(c, 0, sizeof(*c));
}

void canvas_set_clip(Canvas *c, int x0, int y0, int x1, int y1) {
    c->clip_x0 = clamp_int(x0, 0, c->w);
    c->clip_y0 = clamp_int(y0, 0, c->h);
    c->clip_x1 = clamp_int(x1, 0, c->w);
    c->clip_y1 = clamp_int(y1, 0, c->h);
}

void canvas_reset_clip(Canvas *c) {
    c->clip_x0 = 0;
    c->clip_y0 = 0;
    c->clip_x1 = c->w;
    c->clip_y1 = c->h;
}

void canvas_clear(Canvas *c, uint32_t color) {
    uint8_t r = (uint8_t)((color >> 16) & 255);
    uint8_t g = (uint8_t)((color >> 8) & 255);
    uint8_t b = (uint8_t)(color & 255);
    size_t n = (size_t)c->w * (size_t)c->h;
    uint8_t *p = c->px;
    for (size_t i = 0; i < n; i++, p += 4) {
        p[0] = r;
        p[1] = g;
        p[2] = b;
        p[3] = 255;
    }
}

/* Blend a straight (unpremultiplied) colour with coverage into one pixel. */
static inline void blend_px(Canvas *c, int x, int y, uint32_t color, float cov) {
    if (cov <= 0.0f) return;
    if (cov > 1.0f) cov = 1.0f;
    uint8_t *p = c->px + ((size_t)y * (size_t)c->w + (size_t)x) * 4u;
    float a = cov;
    float inv = 1.0f - a;
    float sr = (float)((color >> 16) & 255);
    float sg = (float)((color >> 8) & 255);
    float sb = (float)(color & 255);
    p[0] = (uint8_t)(sr * a + (float)p[0] * inv + 0.5f);
    p[1] = (uint8_t)(sg * a + (float)p[1] * inv + 0.5f);
    p[2] = (uint8_t)(sb * a + (float)p[2] * inv + 0.5f);
    p[3] = 255;
}

/* Signed distance from a point to a rounded rectangle (negative inside). */
static inline float sd_round_rect(float px, float py, float x, float y,
                                  float w, float h, float r) {
    float hw = w * 0.5f, hh = h * 0.5f;
    if (r > hw) r = hw;
    if (r > hh) r = hh;
    if (r < 0.0f) r = 0.0f;
    float qx = fabsf(px - (x + hw)) - (hw - r);
    float qy = fabsf(py - (y + hh)) - (hh - r);
    float ax = qx > 0.0f ? qx : 0.0f;
    float ay = qy > 0.0f ? qy : 0.0f;
    float inside = qx > qy ? qx : qy;
    if (inside > 0.0f) inside = 0.0f;
    return sqrtf(ax * ax + ay * ay) + inside - r;
}

static int clip_bounds(Canvas *c, float x, float y, float w, float h,
                       int *ix0, int *iy0, int *ix1, int *iy1) {
    int x0 = (int)floorf(x);
    int y0 = (int)floorf(y);
    int x1 = (int)ceilf(x + w);
    int y1 = (int)ceilf(y + h);
    if (x0 < c->clip_x0) x0 = c->clip_x0;
    if (y0 < c->clip_y0) y0 = c->clip_y0;
    if (x1 > c->clip_x1) x1 = c->clip_x1;
    if (y1 > c->clip_y1) y1 = c->clip_y1;
    *ix0 = x0;
    *iy0 = y0;
    *ix1 = x1;
    *iy1 = y1;
    return x0 < x1 && y0 < y1;
}

void gfx_fill_rect(Canvas *c, float x, float y, float w, float h,
                   uint32_t color, float alpha) {
    if (w <= 0.0f || h <= 0.0f || alpha <= 0.0f) return;
    int ix0, iy0, ix1, iy1;
    if (!clip_bounds(c, x, y, w, h, &ix0, &iy0, &ix1, &iy1)) return;
    uint8_t r = (uint8_t)((color >> 16) & 255);
    uint8_t g = (uint8_t)((color >> 8) & 255);
    uint8_t b = (uint8_t)(color & 255);
    for (int py = iy0; py < iy1; py++) {
        float cy = (float)py + 0.5f;
        float cov_y = clampf(fminf(cy + 0.5f, y + h) - fmaxf(cy - 0.5f, y), 0.0f, 1.0f);
        if (cov_y <= 0.0f) continue;
        uint8_t *row = c->px + ((size_t)py * (size_t)c->w) * 4u;
        for (int px = ix0; px < ix1; px++) {
            float cx = (float)px + 0.5f;
            float cov_x = clampf(fminf(cx + 0.5f, x + w) - fmaxf(cx - 0.5f, x), 0.0f, 1.0f);
            float cov = cov_x * cov_y * alpha;
            if (cov <= 0.0f) continue;
            uint8_t *p = row + (size_t)px * 4u;
            float inv = 1.0f - cov;
            p[0] = (uint8_t)((float)r * cov + (float)p[0] * inv + 0.5f);
            p[1] = (uint8_t)((float)g * cov + (float)p[1] * inv + 0.5f);
            p[2] = (uint8_t)((float)b * cov + (float)p[2] * inv + 0.5f);
            p[3] = 255;
        }
    }
}

void gfx_fill_round_rect(Canvas *c, float x, float y, float w, float h, float r,
                         uint32_t color, float alpha) {
    if (w <= 0.0f || h <= 0.0f || alpha <= 0.0f) return;
    if (r <= 0.0f) {
        gfx_fill_rect(c, x, y, w, h, color, alpha);
        return;
    }
    int ix0, iy0, ix1, iy1;
    if (!clip_bounds(c, x, y, w, h, &ix0, &iy0, &ix1, &iy1)) return;
    for (int py = iy0; py < iy1; py++) {
        float cy = (float)py + 0.5f;
        uint8_t *row = c->px + ((size_t)py * (size_t)c->w) * 4u;
        for (int px = ix0; px < ix1; px++) {
            float cx = (float)px + 0.5f;
            float d = sd_round_rect(cx, cy, x, y, w, h, r);
            float cov = clampf(0.5f - d, 0.0f, 1.0f) * alpha;
            if (cov <= 0.0f) continue;
            uint8_t *p = row + (size_t)px * 4u;
            float inv = 1.0f - cov;
            p[0] = (uint8_t)((float)((color >> 16) & 255) * cov + (float)p[0] * inv + 0.5f);
            p[1] = (uint8_t)((float)((color >> 8) & 255) * cov + (float)p[1] * inv + 0.5f);
            p[2] = (uint8_t)((float)(color & 255) * cov + (float)p[2] * inv + 0.5f);
            p[3] = 255;
        }
    }
}

void gfx_fill_round_rect_gradient(Canvas *c, float x, float y, float w, float h,
                                  float r, uint32_t top, uint32_t bottom, float alpha) {
    if (w <= 0.0f || h <= 0.0f || alpha <= 0.0f) return;
    int ix0, iy0, ix1, iy1;
    if (!clip_bounds(c, x, y, w, h, &ix0, &iy0, &ix1, &iy1)) return;
    for (int py = iy0; py < iy1; py++) {
        float cy = (float)py + 0.5f;
        float t = clampf((cy - y) / h, 0.0f, 1.0f);
        uint32_t col = gfx_mix(top, bottom, t);
        float cr = (float)((col >> 16) & 255);
        float cg = (float)((col >> 8) & 255);
        float cb = (float)(col & 255);
        uint8_t *row = c->px + ((size_t)py * (size_t)c->w) * 4u;
        for (int px = ix0; px < ix1; px++) {
            float cx = (float)px + 0.5f;
            float d = r > 0.0f ? sd_round_rect(cx, cy, x, y, w, h, r)
                               : fmaxf(fabsf(cx - (x + w * 0.5f)) - w * 0.5f,
                                       fabsf(cy - (y + h * 0.5f)) - h * 0.5f);
            float cov = clampf(0.5f - d, 0.0f, 1.0f) * alpha;
            if (cov <= 0.0f) continue;
            uint8_t *p = row + (size_t)px * 4u;
            float inv = 1.0f - cov;
            p[0] = (uint8_t)(cr * cov + (float)p[0] * inv + 0.5f);
            p[1] = (uint8_t)(cg * cov + (float)p[1] * inv + 0.5f);
            p[2] = (uint8_t)(cb * cov + (float)p[2] * inv + 0.5f);
            p[3] = 255;
        }
    }
}

void gfx_stroke_round_rect(Canvas *c, float x, float y, float w, float h, float r,
                           float thickness, uint32_t color, float alpha) {
    if (w <= 0.0f || h <= 0.0f || thickness <= 0.0f || alpha <= 0.0f) return;
    float half = thickness * 0.5f;
    /* Grow the affected bounds by half the thickness. */
    int ix0, iy0, ix1, iy1;
    if (!clip_bounds(c, x - half - 1.0f, y - half - 1.0f, w + thickness + 2.0f,
                     h + thickness + 2.0f, &ix0, &iy0, &ix1, &iy1)) return;
    for (int py = iy0; py < iy1; py++) {
        float cy = (float)py + 0.5f;
        uint8_t *row = c->px + ((size_t)py * (size_t)c->w) * 4u;
        for (int px = ix0; px < ix1; px++) {
            float cx = (float)px + 0.5f;
            float d = fabsf(sd_round_rect(cx, cy, x + half, y + half,
                                          w - thickness, h - thickness,
                                          r > half ? r - half : 0.0f)) - half;
            float cov = clampf(0.5f - d, 0.0f, 1.0f) * alpha;
            if (cov <= 0.0f) continue;
            uint8_t *p = row + (size_t)px * 4u;
            float inv = 1.0f - cov;
            p[0] = (uint8_t)((float)((color >> 16) & 255) * cov + (float)p[0] * inv + 0.5f);
            p[1] = (uint8_t)((float)((color >> 8) & 255) * cov + (float)p[1] * inv + 0.5f);
            p[2] = (uint8_t)((float)(color & 255) * cov + (float)p[2] * inv + 0.5f);
            p[3] = 255;
        }
    }
}

void gfx_shadow_round_rect(Canvas *c, float x, float y, float w, float h, float r,
                           float blur, float dy, uint32_t color, float alpha) {
    if (blur <= 0.0f || alpha <= 0.0f) return;
    float sx = x, sy = y + dy;
    int ix0, iy0, ix1, iy1;
    if (!clip_bounds(c, sx - blur, sy - blur, w + 2.0f * blur, h + 2.0f * blur,
                     &ix0, &iy0, &ix1, &iy1)) return;
    for (int py = iy0; py < iy1; py++) {
        float cy = (float)py + 0.5f;
        uint8_t *row = c->px + ((size_t)py * (size_t)c->w) * 4u;
        for (int px = ix0; px < ix1; px++) {
            float cx = (float)px + 0.5f;
            float d = sd_round_rect(cx, cy, sx, sy, w, h, r);
            if (d < 0.0f) d = 0.0f;
            float t = 1.0f - d / blur;
            if (t <= 0.0f) continue;
            float a = t * t * (3.0f - 2.0f * t);
            float cov = a * a * alpha;
            if (cov <= 0.0f) continue;
            uint8_t *p = row + (size_t)px * 4u;
            float inv = 1.0f - cov;
            p[0] = (uint8_t)((float)((color >> 16) & 255) * cov + (float)p[0] * inv + 0.5f);
            p[1] = (uint8_t)((float)((color >> 8) & 255) * cov + (float)p[1] * inv + 0.5f);
            p[2] = (uint8_t)((float)(color & 255) * cov + (float)p[2] * inv + 0.5f);
            p[3] = 255;
        }
    }
}

void gfx_fill_vertical_gradient(Canvas *c, float x, float y, float w, float h,
                                uint32_t top, uint32_t bottom) {
    if (w <= 0.0f || h <= 0.0f) return;
    int ix0, iy0, ix1, iy1;
    if (!clip_bounds(c, x, y, w, h, &ix0, &iy0, &ix1, &iy1)) return;
    for (int py = iy0; py < iy1; py++) {
        float t = ((float)py + 0.5f - y) / h;
        uint32_t col = gfx_mix(top, bottom, clampf(t, 0.0f, 1.0f));
        uint8_t r = (uint8_t)((col >> 16) & 255);
        uint8_t g = (uint8_t)((col >> 8) & 255);
        uint8_t b = (uint8_t)(col & 255);
        uint8_t *row = c->px + ((size_t)py * (size_t)c->w) * 4u;
        for (int px = ix0; px < ix1; px++) {
            uint8_t *p = row + (size_t)px * 4u;
            p[0] = r;
            p[1] = g;
            p[2] = b;
            p[3] = 255;
        }
    }
}

void gfx_radial_glow(Canvas *c, float cx, float cy, float radius,
                     uint32_t color, float alpha) {
    if (radius <= 0.0f || alpha <= 0.0f) return;
    int ix0, iy0, ix1, iy1;
    if (!clip_bounds(c, cx - radius, cy - radius, 2.0f * radius, 2.0f * radius,
                     &ix0, &iy0, &ix1, &iy1)) return;
    float inv_r = 1.0f / radius;
    for (int py = iy0; py < iy1; py++) {
        float dy = (float)py + 0.5f - cy;
        uint8_t *row = c->px + ((size_t)py * (size_t)c->w) * 4u;
        for (int px = ix0; px < ix1; px++) {
            float dx = (float)px + 0.5f - cx;
            float dist = sqrtf(dx * dx + dy * dy) * inv_r;
            if (dist >= 1.0f) continue;
            float a = 1.0f - dist;
            float cov = a * a * a * alpha;
            if (cov <= 0.0f) continue;
            uint8_t *p = row + (size_t)px * 4u;
            float inv = 1.0f - cov;
            p[0] = (uint8_t)((float)((color >> 16) & 255) * cov + (float)p[0] * inv + 0.5f);
            p[1] = (uint8_t)((float)((color >> 8) & 255) * cov + (float)p[1] * inv + 0.5f);
            p[2] = (uint8_t)((float)(color & 255) * cov + (float)p[2] * inv + 0.5f);
            p[3] = 255;
        }
    }
}

void gfx_fill_circle(Canvas *c, float cx, float cy, float r,
                     uint32_t color, float alpha) {
    if (r <= 0.0f || alpha <= 0.0f) return;
    int ix0, iy0, ix1, iy1;
    if (!clip_bounds(c, cx - r - 1.0f, cy - r - 1.0f, 2.0f * r + 2.0f,
                     2.0f * r + 2.0f, &ix0, &iy0, &ix1, &iy1)) return;
    for (int py = iy0; py < iy1; py++) {
        float dy = (float)py + 0.5f - cy;
        for (int px = ix0; px < ix1; px++) {
            float dx = (float)px + 0.5f - cx;
            float d = sqrtf(dx * dx + dy * dy) - r;
            float cov = clampf(0.5f - d, 0.0f, 1.0f) * alpha;
            blend_px(c, px, py, color, cov);
        }
    }
}

void gfx_draw_line(Canvas *c, float x0, float y0, float x1, float y1,
                   float thickness, uint32_t color, float alpha) {
    if (thickness <= 0.0f || alpha <= 0.0f) return;
    float half = thickness * 0.5f;
    float minx = fminf(x0, x1) - half - 1.0f, maxx = fmaxf(x0, x1) + half + 1.0f;
    float miny = fminf(y0, y1) - half - 1.0f, maxy = fmaxf(y0, y1) + half + 1.0f;
    int ix0, iy0, ix1, iy1;
    if (!clip_bounds(c, minx, miny, maxx - minx, maxy - miny, &ix0, &iy0, &ix1, &iy1)) return;
    float dx = x1 - x0, dy = y1 - y0;
    float len2 = dx * dx + dy * dy;
    for (int py = iy0; py < iy1; py++) {
        float cy = (float)py + 0.5f;
        for (int px = ix0; px < ix1; px++) {
            float cx = (float)px + 0.5f;
            float t = 0.0f;
            if (len2 > 1e-6f) {
                t = ((cx - x0) * dx + (cy - y0) * dy) / len2;
                t = clampf(t, 0.0f, 1.0f);
            }
            float qx = cx - (x0 + t * dx);
            float qy = cy - (y0 + t * dy);
            float d = sqrtf(qx * qx + qy * qy) - half;
            float cov = clampf(0.5f - d, 0.0f, 1.0f) * alpha;
            blend_px(c, px, py, color, cov);
        }
    }
}

void gfx_draw_image_rounded(Canvas *c, const uint8_t *rgba, int iw, int ih,
                            float x, float y, float w, float h, float r, float alpha) {
    if (!rgba || iw <= 0 || ih <= 0 || w <= 0.0f || h <= 0.0f || alpha <= 0.0f) return;
    int ix0, iy0, ix1, iy1;
    if (!clip_bounds(c, x, y, w, h, &ix0, &iy0, &ix1, &iy1)) return;
    for (int py = iy0; py < iy1; py++) {
        float cy = (float)py + 0.5f;
        for (int px = ix0; px < ix1; px++) {
            float cx = (float)px + 0.5f;
            float edge = 1.0f;
            if (r > 0.0f) {
                float d = sd_round_rect(cx, cy, x, y, w, h, r);
                edge = clampf(0.5f - d, 0.0f, 1.0f);
                if (edge <= 0.0f) continue;
            }
            float u = (cx - x) / w * (float)iw - 0.5f;
            float v = (cy - y) / h * (float)ih - 0.5f;
            if (u < 0.0f) u = 0.0f;
            if (v < 0.0f) v = 0.0f;
            if (u > (float)(iw - 1)) u = (float)(iw - 1);
            if (v > (float)(ih - 1)) v = (float)(ih - 1);
            int x0 = (int)u, y0 = (int)v;
            int x1 = x0 + 1 < iw ? x0 + 1 : x0;
            int y1 = y0 + 1 < ih ? y0 + 1 : y0;
            float fx = u - (float)x0, fy = v - (float)y0;
            const uint8_t *p00 = rgba + ((size_t)y0 * (size_t)iw + (size_t)x0) * 4u;
            const uint8_t *p10 = rgba + ((size_t)y0 * (size_t)iw + (size_t)x1) * 4u;
            const uint8_t *p01 = rgba + ((size_t)y1 * (size_t)iw + (size_t)x0) * 4u;
            const uint8_t *p11 = rgba + ((size_t)y1 * (size_t)iw + (size_t)x1) * 4u;
            float w00 = (1.0f - fx) * (1.0f - fy), w10 = fx * (1.0f - fy);
            float w01 = (1.0f - fx) * fy, w11 = fx * fy;
            float sr = p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11;
            float sg = p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11;
            float sb = p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11;
            float sa = (p00[3] * w00 + p10[3] * w10 + p01[3] * w01 + p11[3] * w11) / 255.0f;
            float cov = edge * alpha * sa;
            blend_px(c, px, py, ((uint32_t)(sr + 0.5f) << 16) |
                               ((uint32_t)(sg + 0.5f) << 8) | (uint32_t)(sb + 0.5f), cov);
        }
    }
}

float gfx_text_width(FontFace face, int px, const char *s, size_t len, float tracking) {
    float w = 0.0f;
    size_t i = 0;
    int count = 0;
    while (i < len) {
        int adv = 0;
        uint32_t cp = utf8_decode(s + i, len - i, &adv);
        const Glyph *g = font_glyph(face, px, cp);
        w += g->advance;
        if (count > 0) w += tracking;
        count++;
        i += (size_t)adv;
    }
    return w;
}

float gfx_draw_text(Canvas *c, FontFace face, int px, float x, float baseline,
                    uint32_t color, float alpha, const char *s, size_t len,
                    float tracking) {
    if (alpha <= 0.0f || len == 0) return x;
    int base_y = (int)floorf(baseline + 0.5f);
    float pen = x;
    int idx = 0;
    size_t i = 0;
    uint8_t cr = (uint8_t)((color >> 16) & 255);
    uint8_t cg = (uint8_t)((color >> 8) & 255);
    uint8_t cb = (uint8_t)(color & 255);
    while (i < len) {
        int adv = 0;
        uint32_t cp = utf8_decode(s + i, len - i, &adv);
        const Glyph *g = font_glyph(face, px, cp);
        if (idx > 0) pen += tracking;
        i += (size_t)adv;
        idx++;
        if (g->w > 0 && g->h > 0 && g->alpha) {
            int gx = (int)floorf(pen + 0.5f) + g->xoff;
            int gy = base_y + g->yoff;
            int x0 = gx < c->clip_x0 ? c->clip_x0 : gx;
            int y0 = gy < c->clip_y0 ? c->clip_y0 : gy;
            int x1 = gx + g->w > c->clip_x1 ? c->clip_x1 : gx + g->w;
            int y1 = gy + g->h > c->clip_y1 ? c->clip_y1 : gy + g->h;
            for (int py = y0; py < y1; py++) {
                const uint8_t *arow = g->alpha + (size_t)(py - gy) * (size_t)g->w + (size_t)(x0 - gx);
                uint8_t *drow = c->px + ((size_t)py * (size_t)c->w + (size_t)x0) * 4u;
                for (int px_i = x0; px_i < x1; px_i++, arow++, drow += 4) {
                    float cov = ((float)*arow * (1.0f / 255.0f)) * alpha;
                    if (cov <= 0.0f) continue;
                    float inv = 1.0f - cov;
                    drow[0] = (uint8_t)((float)cr * cov + (float)drow[0] * inv + 0.5f);
                    drow[1] = (uint8_t)((float)cg * cov + (float)drow[1] * inv + 0.5f);
                    drow[2] = (uint8_t)((float)cb * cov + (float)drow[2] * inv + 0.5f);
                    drow[3] = 255;
                }
            }
        }
        pen += g->advance;
    }
    return pen;
}
