/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* gfx.h - software RGBA canvas and anti-aliased drawing primitives. */
#ifndef MDPRETTY_GFX_H
#define MDPRETTY_GFX_H

#include "font.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int w, h;
    uint8_t *px;                 /* RGBA8, row-major, top-down */
    int clip_x0, clip_y0;        /* inclusive */
    int clip_x1, clip_y1;        /* exclusive */
} Canvas;

/* Colors are 0xRRGGBB. Alpha arguments are 0..1. */
int canvas_init(Canvas *c, int w, int h);
int canvas_resize(Canvas *c, int w, int h);
void canvas_free(Canvas *c);
void canvas_set_clip(Canvas *c, int x0, int y0, int x1, int y1);
void canvas_reset_clip(Canvas *c);
void canvas_clear(Canvas *c, uint32_t color);

void gfx_fill_rect(Canvas *c, float x, float y, float w, float h,
                   uint32_t color, float alpha);
void gfx_fill_round_rect(Canvas *c, float x, float y, float w, float h, float r,
                         uint32_t color, float alpha);
void gfx_fill_round_rect_gradient(Canvas *c, float x, float y, float w, float h,
                                  float r, uint32_t top, uint32_t bottom, float alpha);
void gfx_stroke_round_rect(Canvas *c, float x, float y, float w, float h, float r,
                           float thickness, uint32_t color, float alpha);
/* Soft drop shadow: the rect itself is shadowed with a blur radius and y offset. */
void gfx_shadow_round_rect(Canvas *c, float x, float y, float w, float h, float r,
                           float blur, float dy, uint32_t color, float alpha);
void gfx_fill_vertical_gradient(Canvas *c, float x, float y, float w, float h,
                                uint32_t top, uint32_t bottom);
void gfx_radial_glow(Canvas *c, float cx, float cy, float radius,
                     uint32_t color, float alpha);
void gfx_fill_circle(Canvas *c, float cx, float cy, float r,
                     uint32_t color, float alpha);
/* Anti-aliased capsule (round-capped) line, thickness in pixels. */
void gfx_draw_line(Canvas *c, float x0, float y0, float x1, float y1,
                   float thickness, uint32_t color, float alpha);

/* Draw an RGBA image scaled into a rounded rectangle (bilinear sampling). */
void gfx_draw_image_rounded(Canvas *c, const uint8_t *rgba, int iw, int ih,
                            float x, float y, float w, float h, float r, float alpha);

/* Text helpers. tracking is extra pixels between characters. */
float gfx_text_width(FontFace face, int px, const char *s, size_t len, float tracking);
float gfx_draw_text(Canvas *c, FontFace face, int px, float x, float baseline,
                    uint32_t color, float alpha, const char *s, size_t len,
                    float tracking);

/* Linear interpolation of two 0xRRGGBB colours. */
uint32_t gfx_mix(uint32_t a, uint32_t b, float t);

#endif /* MDPRETTY_GFX_H */
