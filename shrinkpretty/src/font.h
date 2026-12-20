/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* font.h - small TrueType rasterizer and glyph cache for mdpretty.
 * No external libraries: reads .ttf files directly, outlines TrueType
 * quadratic curves, rasterizes with supersampled anti-aliasing.
 */
#ifndef MDPRETTY_FONT_H
#define MDPRETTY_FONT_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    FONT_SANS = 0,
    FONT_SANS_BOLD,
    FONT_SANS_ITALIC,
    FONT_SANS_BOLD_ITALIC,
    FONT_MONO,
    FONT_MONO_BOLD,
    FONT_SERIF,
    FONT_SERIF_BOLD,
    FONT_FACE_COUNT
} FontFace;

typedef struct {
    int w, h;              /* bitmap size in pixels; 0x0 for blank glyphs (space) */
    int xoff, yoff;        /* bitmap top-left relative to pen origin on the baseline */
    float advance;         /* horizontal advance in pixels */
    const uint8_t *alpha;  /* w*h coverage, row-major, owned by the glyph cache */
} Glyph;

/* Load fonts. font_dir may be NULL to use the built-in search paths
 * (/usr/share/fonts/truetype/ubuntu and /usr/share/fonts/truetype/dejavu).
 * Returns 0 on success (at least the sans family loaded), -1 on failure. */
int font_init(const char *font_dir);
void font_shutdown(void);

/* Vertical metrics in pixels for a face at a pixel size. */
int font_ascent(FontFace face, int px);
int font_descent(FontFace face, int px);
int font_line_height(FontFace face, int px);

/* Decode one UTF-8 codepoint. *advance receives bytes consumed (>= 1).
 * Invalid sequences decode to U+FFFD and consume one byte. */
uint32_t utf8_decode(const char *s, size_t len, int *advance);

/* Encode a codepoint as UTF-8. Returns number of bytes (1..4). */
int utf8_encode(uint32_t cp, char out[4]);

/* Cached, anti-aliased glyph. Never returns NULL for a valid face/px.
 * Missing glyphs fall back to DejaVu Sans, then to U+FFFD. */
const Glyph *font_glyph(FontFace face, int px, uint32_t codepoint);

/* Width in pixels of a UTF-8 string at the given face and size. */
float font_measure(FontFace face, int px, const char *s, size_t len);

#endif /* MDPRETTY_FONT_H */
