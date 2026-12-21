/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* paintops.h - pure pixel drawing primitives for paintpretty's RGBA frames. */
#ifndef PAINT_OPS_H
#define PAINT_OPS_H

#include <stdint.h>

void pop_blend_px(uint8_t *d, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void pop_stamp_disc(uint8_t *px, int w, int h, float cx, float cy, int size,
                    uint32_t rgb, int erase);
void pop_line(uint8_t *px, int w, int h, int x0, int y0, int x1, int y1,
              int thickness, uint32_t rgb, int erase);
void pop_rect(uint8_t *px, int w, int h, int x0, int y0, int x1, int y1,
              int filled, int thickness, uint32_t rgb, int erase);
void pop_ellipse(uint8_t *px, int w, int h, int x0, int y0, int x1, int y1,
                 int filled, int thickness, uint32_t rgb, int erase);
/* Returns 1 if pixels changed, 0 if the seed already had the fill colour/looks
 * identical or is out of bounds, -1 if out of memory. */
int pop_fill(uint8_t *px, int w, int h, int sx, int sy, uint32_t rgb);
/* Draw one line of text using the shared prettyui font stack.  Requires font_init(). */
void pop_draw_text(uint8_t *px, int w, int h, int x, int y, const char *text,
                   uint32_t rgb, int font_px);

#endif /* PAINT_OPS_H */
