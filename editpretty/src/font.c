/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* font.c - TrueType font loading, rasterization and glyph cache for mdpretty.
 *
 * Implemented on top of the vendored stb_truetype (public domain / MIT) in
 * third_party/stb_truetype.h.  The stb implementation is compiled exactly
 * once, in this translation unit; this file only contains the mdpretty
 * policy layer: font discovery, fallback chains, metrics, UTF-8 helpers and
 * the glyph cache.
 *
 * Pixel (i,j) of Glyph.alpha is drawn at (pen_x + xoff + i, baseline_y + yoff
 * + j).  stbtt_GetGlyphBitmap returns xoff/yoff in exactly that convention
 * (y down, origin on the baseline), so they are stored unchanged.
 *
 * Scaling is based on unitsPerEm: scale = px / unitsPerEm, hence
 * ascent = hhea ascender * scale and advance = hmtx advance * scale, as
 * required by font.h.  stbtt_ScaleForPixelHeight scales by
 * (ascender - descender) instead, so stbtt_ScaleForMappingEmToPixels is used.
 *
 * Boldness note: the installed Ubuntu fonts (Ubuntu-R.ttf, Ubuntu-B.ttf,
 * Ubuntu-RI.ttf, ...) are symlinks to variable fonts whose default instance
 * is Regular.  stb_truetype ignores variations, so loading Ubuntu-B.ttf would
 * render identical regular outlines.  Bold faces therefore read the regular
 * Ubuntu outlines and synthesize boldness in the rasterizer (horizontal
 * dilation plus a small advance increase).  A font whose OS/2 usWeightClass
 * is already bold (>= 600), e.g. DejaVuSans-Bold.ttf / DejaVuSerif-Bold.ttf /
 * DejaVuSansMono-Bold.ttf, is never synthesized.
 */
#define STB_TRUETYPE_IMPLEMENTATION
/* gcc resolves a quoted include relative to this file, but AndoC resolves it
 * relative to the process working directory.  Pick whichever spelling of the
 * vendored header actually exists so both toolchains work without -I. */
#if defined(__has_include)
# if __has_include("../third_party/stb_truetype.h")
#  include "../third_party/stb_truetype.h"
# elif __has_include("third_party/stb_truetype.h")
#  include "third_party/stb_truetype.h"
# elif __has_include("../../third_party/stb_truetype.h")
#  include "../../third_party/stb_truetype.h"
# else
#  include "../third_party/stb_truetype.h"
# endif
#else
# include "../third_party/stb_truetype.h"
#endif

/* Same cwd-vs-source-dir issue as the stb header above for our own header. */
#if defined(__has_include)
# if __has_include("font.h")
#  include "font.h"
# elif __has_include("../src/font.h")
#  include "../src/font.h"
# elif __has_include("src/font.h")
#  include "src/font.h"
# else
#  include "font.h"
# endif
#else
# include "font.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FONT_MIN_PX   1
#define FONT_MAX_PX   256
#define CACHE_BUCKETS 16384

/* Synthetic bold (see the file header comment). */
#define SYNTH_BOLD_SLOPE   0.035f
#define SYNTH_BOLD_BASE    0.25f
#define SYNTH_BOLD_MIN     0.55f
#define SYNTH_BOLD_MAX     1.5f
#define SYNTH_BOLD_ADVANCE 0.35f

/* One loaded font file. data must stay alive while stbtt_fontinfo is used. */
typedef struct {
    unsigned char *data;
    size_t size;
    stbtt_fontinfo info;
    int loaded;
    unsigned char real_bold; /* OS/2 usWeightClass >= 600 */
} Font;

typedef struct CacheEntry {
    struct CacheEntry *next;
    uint64_t key;
    Glyph glyph;
    uint8_t owns_alpha;
} CacheEntry;

/* Fallback font slots used when a face's primary font lacks a glyph. */
enum {
    FB_SANS = 0,
    FB_SANS_BOLD,
    FB_MONO,
    FB_MONO_BOLD,
    FB_COUNT
};

static Font g_faces[FONT_FACE_COUNT];
static Font g_fallbacks[FB_COUNT];
static CacheEntry *g_cache[CACHE_BUCKETS];

/* Bold Ubuntu faces intentionally use the regular-weight files (see the
 * boldness note above); the rasterizer synthesizes the weight. */
static const char *const kFaceNames[FONT_FACE_COUNT] = {
    "Ubuntu-R.ttf",
    "Ubuntu-R.ttf",
    "Ubuntu-RI.ttf",
    "Ubuntu-RI.ttf",
    "UbuntuMono-R.ttf",
    "UbuntuMono-R.ttf",
    "DejaVuSerif.ttf",
    "DejaVuSerif-Bold.ttf"
};

static const int kFaceIsBold[FONT_FACE_COUNT] = { 0, 1, 0, 1, 0, 1, 0, 1 };

/* Used when the Ubuntu fonts are not installed. */
static const char *const kFaceFallbackNames[FONT_FACE_COUNT] = {
    "DejaVuSans.ttf",
    "DejaVuSans-Bold.ttf",
    "DejaVuSans-Oblique.ttf",
    "DejaVuSans-BoldOblique.ttf",
    "DejaVuSansMono.ttf",
    "DejaVuSansMono-Bold.ttf",
    "DejaVuSans.ttf",
    "DejaVuSans-Bold.ttf"
};

/* Last resort if the preferred fallback files are absent (for example
 * fonts-dejavu-core ships no Oblique variants): upright regular/bold DejaVu
 * Sans.  A face loaded this way still renders all glyphs, just not slanted. */
static const char *const kFaceFallbackNames2[FONT_FACE_COUNT] = {
    "DejaVuSans.ttf",
    "DejaVuSans-Bold.ttf",
    "DejaVuSans.ttf",
    "DejaVuSans-Bold.ttf",
    "DejaVuSansMono.ttf",
    "DejaVuSansMono-Bold.ttf",
    "DejaVuSans.ttf",
    "DejaVuSans-Bold.ttf"
};

static const char *const kFallbackNames[FB_COUNT] = {
    "DejaVuSans.ttf",
    "DejaVuSans-Bold.ttf",
    "DejaVuSansMono.ttf",
    "DejaVuSansMono-Bold.ttf"
};

/* Windows system fonts, used when the Linux Ubuntu/DejaVu packages are not
 * installed (for example in a native x86_64-windows-posix build).  Segoe UI,
 * Consolas and Georgia are the Win10/11 defaults; the classic Arial/Courier/
 * Times files are a last resort.  Windows' font directory is case-insensitive.
 * The is_bold mapping in kFaceIsBold applies to these real bold files too;
 * real_bold is read from each font's OS/2 weight so they are not emboldened
 * a second time. */
static const char *const kFaceWindowsNames[FONT_FACE_COUNT] = {
    "segoeui.ttf",
    "segoeuib.ttf",
    "segoeuii.ttf",
    "segoeuiz.ttf",
    "consola.ttf",
    "consolab.ttf",
    "georgia.ttf",
    "georgiab.ttf"
};

static const char *const kFaceWindowsFallbackNames[FONT_FACE_COUNT] = {
    "arial.ttf",
    "arialbd.ttf",
    "ariali.ttf",
    "arialbi.ttf",
    "lucon.ttf",
    "courbd.ttf",
    "times.ttf",
    "timesbd.ttf"
};

static const char *const kFallbackWindowsNames[FB_COUNT] = {
    "segoeui.ttf",
    "segoeuib.ttf",
    "consola.ttf",
    "consolab.ttf"
};

/* Glyph fallback chains (slots tried in order; -1 ends the list).
 * The bold faces of the last-resort chains prefer the bold DejaVu variant. */
static const int kFaceFallbackChain[FONT_FACE_COUNT][4] = {
    { FB_SANS, -1, -1, -1 },
    { FB_SANS_BOLD, FB_SANS, -1, -1 },
    { FB_SANS, -1, -1, -1 },
    { FB_SANS_BOLD, FB_SANS, -1, -1 },
    { FB_MONO, FB_SANS, -1, -1 },
    { FB_MONO_BOLD, FB_SANS_BOLD, FB_SANS, -1 },
    { FB_SANS, -1, -1, -1 },
    { FB_SANS_BOLD, FB_SANS, -1, -1 }
};

static const char *const kSystemFontDirs[2] = {
    "/usr/share/fonts/truetype/ubuntu",
    "/usr/share/fonts/truetype/dejavu"
};

/* ------------------------------------------------------------------ */
/* Font loading                                                       */
/* ------------------------------------------------------------------ */

static int make_path(char *dst, size_t cap, const char *dir, const char *name)
{
    size_t a = strlen(dir);
    size_t b = strlen(name);
    size_t p;
    int sep = (a > 0 && dir[a - 1] != '/' && dir[a - 1] != '\\');

    if (a + (size_t)sep + b + 1u > cap)
        return 0;
    memcpy(dst, dir, a);
    p = a;
    if (sep)
        dst[p++] = '/';
    memcpy(dst + p, name, b);
    dst[p + b] = '\0';
    return 1;
}

/* Read OS/2.usWeightClass (1..1000) so real bold fonts are not emboldened.
 * Returns 400 (regular) when the table is absent or malformed. */
static int font_usweight(const Font *f)
{
    const unsigned char *d = f->data;
    size_t base = (size_t)f->info.fontstart;
    unsigned int n, i;

    if (d == NULL || base + 12u > f->size)
        return 400;
    n = ((unsigned int)d[base + 4] << 8) | (unsigned int)d[base + 5];
    if ((size_t)n * 16u + base + 12u > f->size)
        return 400;
    for (i = 0; i < n; i++) {
        const unsigned char *rec = d + base + 12u + (size_t)i * 16u;
        if (rec[0] == 'O' && rec[1] == 'S' && rec[2] == '/' && rec[3] == '2') {
            uint32_t off = ((uint32_t)rec[8] << 24) |
                           ((uint32_t)rec[9] << 16) |
                           ((uint32_t)rec[10] << 8) | (uint32_t)rec[11];
            uint32_t len = ((uint32_t)rec[12] << 24) |
                           ((uint32_t)rec[13] << 16) |
                           ((uint32_t)rec[14] << 8) | (uint32_t)rec[15];
            if (len >= 6u && (size_t)off + 6u <= f->size)
                return (int)(((unsigned int)d[off + 4] << 8) |
                             (unsigned int)d[off + 5]);
            return 400;
        }
    }
    return 400;
}

/* Read a whole font file and initialize stb_truetype on it. */
static int font_load(Font *f, const char *path)
{
    FILE *fp;
    long sz;
    unsigned char *data;
    int offset;

    memset(f, 0, sizeof(*f));
    fp = fopen(path, "rb");
    if (fp == NULL)
        return 0;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return 0;
    }
    sz = ftell(fp);
    if (sz < 12 || sz > 64L * 1024L * 1024L) {
        fclose(fp);
        return 0;
    }
    rewind(fp);
    data = (unsigned char *)malloc((size_t)sz);
    if (data == NULL) {
        fclose(fp);
        return 0;
    }
    if (fread(data, 1, (size_t)sz, fp) != (size_t)sz) {
        free(data);
        fclose(fp);
        return 0;
    }
    fclose(fp);
    /* Offset 0 for a plain .ttf; supports a .ttc's first font too. */
    offset = stbtt_GetFontOffsetForIndex(data, 0);
    if (offset < 0)
        offset = 0;
    if (!stbtt_InitFont(&f->info, data, offset)) {
        free(data);
        memset(f, 0, sizeof(*f));
        return 0;
    }
    f->data = data;
    f->size = (size_t)sz;
    f->real_bold = (unsigned char)(font_usweight(f) >= 600);
    f->loaded = 1;
    return 1;
}

/* Windows system font directory (%SystemRoot%\Fonts, usually C:/Windows/Fonts). */
static int find_in_windows_fonts(Font *f, const char *name)
{
    char dir[1024];
    char path[1024];
    const char *sysroot = getenv("SystemRoot");

    if (sysroot == NULL || sysroot[0] == '\0')
        sysroot = getenv("WINDIR");
    if (sysroot == NULL || sysroot[0] == '\0')
        sysroot = "C:/Windows";
    if (!make_path(dir, sizeof(dir), sysroot, "Fonts"))
        return 0;
    if (!make_path(path, sizeof(path), dir, name))
        return 0;
    return font_load(f, path);
}

/* Search font_dir (when given), then the system Ubuntu and DejaVu dirs, then
 * the Windows system fonts (only present on a native Windows build). */
static int find_and_load(Font *f, const char *font_dir, const char *name)
{
    char path[1024];
    int i;

    if (font_dir != NULL && font_dir[0] != '\0' &&
        make_path(path, sizeof(path), font_dir, name)) {
        if (font_load(f, path))
            return 1;
    }
    for (i = 0; i < 2; i++) {
        if (make_path(path, sizeof(path), kSystemFontDirs[i], name) &&
            font_load(f, path))
            return 1;
    }
    if (find_in_windows_fonts(f, name))
        return 1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Glyph lookup with fallback chains                                  */
/* ------------------------------------------------------------------ */

static int glyph_in_font(Font *f, uint32_t cp, Font **out_font, int *out_gid)
{
    int gid;

    if (!f->loaded || cp > 0x10FFFFu)
        return 0;
    gid = stbtt_FindGlyphIndex(&f->info, (int)cp);
    if (gid == 0) /* 0 is .notdef: treat as missing */
        return 0;
    *out_font = f;
    *out_gid = gid;
    return 1;
}

static int find_glyph_in_face_and_chain(int face, uint32_t cp, Font **out_font,
                                        int *out_gid)
{
    int i;

    if (glyph_in_font(&g_faces[face], cp, out_font, out_gid))
        return 1;
    for (i = 0; i < 4; i++) {
        int idx = kFaceFallbackChain[face][i];
        if (idx < 0 || idx >= FB_COUNT)
            continue;
        if (glyph_in_font(&g_fallbacks[idx], cp, out_font, out_gid))
            return 1;
    }
    return 0;
}

static int find_any_glyph(uint32_t cp, Font **out_font, int *out_gid)
{
    int i;

    for (i = 0; i < FONT_FACE_COUNT; i++) {
        if (glyph_in_font(&g_faces[i], cp, out_font, out_gid))
            return 1;
    }
    for (i = 0; i < FB_COUNT; i++) {
        if (glyph_in_font(&g_fallbacks[i], cp, out_font, out_gid))
            return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Glyph construction                                                 */
/* ------------------------------------------------------------------ */

/* Static replacement returned only when a cache/bitmap allocation fails. */
static const unsigned char g_static_box[64] = {
    0xFF, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0xFF
};
static const Glyph g_oom_glyph = { 8, 8, 0, -8, 8.0f, g_static_box };

/* Draw a hollow replacement box for a codepoint that no loaded font covers. */
static int make_box(int px, Glyph *g, int *owns_alpha)
{
    float em = (float)px;
    int w, h, xoff, yoff, desc, border, i, j;
    unsigned char *alpha;

    w = (int)(em * 0.55f + 0.5f);
    if (w < 3)
        w = 3;
    h = (int)(em * 0.70f + 0.5f);
    if (h < 4)
        h = 4;
    xoff = (int)(em * 0.075f + 0.5f);
    if (xoff < 1)
        xoff = 1;
    desc = (int)(em * 0.08f + 0.5f);
    if (desc < 1)
        desc = 1;
    if (desc > h / 2)
        desc = h / 2;
    yoff = -(h - desc);
    border = px / 12;
    if (border < 1)
        border = 1;
    alpha = (unsigned char *)malloc((size_t)w * (size_t)h);
    if (alpha == NULL)
        return 0;
    for (j = 0; j < h; j++) {
        for (i = 0; i < w; i++) {
            int on = (i < border || i >= w - border || j < border ||
                      j >= h - border);
            alpha[(size_t)j * (size_t)w + (size_t)i] = on ? 255u : 0u;
        }
    }
    g->w = w;
    g->h = h;
    g->xoff = xoff;
    g->yoff = yoff;
    g->advance = (float)(2 * xoff + w);
    g->alpha = alpha;
    *owns_alpha = 1;
    return 1;
}

/* Synthetic bold width in pixels: s = clamp(0.035*px + 0.25, 0.55, 1.5). */
static float synth_bold_amount(int px)
{
    float s = SYNTH_BOLD_SLOPE * (float)px + SYNTH_BOLD_BASE;
    if (s < SYNTH_BOLD_MIN)
        s = SYNTH_BOLD_MIN;
    if (s > SYNTH_BOLD_MAX)
        s = SYNTH_BOLD_MAX;
    return s;
}

/* Linear sample of a coverage row at x=p, with 0 outside [0,w). */
static float sample_alpha(const unsigned char *row, int w, float p)
{
    int i0, i1;
    float f, a, b;

    if (p <= -1.0f || p >= (float)w)
        return 0.0f;
    if (p <= 0.0f) {
        i0 = -1;
        i1 = 0;
        f = p + 1.0f;
    } else if (p >= (float)(w - 1)) {
        i0 = w - 1;
        i1 = w;
        f = p - (float)(w - 1);
    } else {
        i0 = (int)floorf(p);
        i1 = i0 + 1;
        f = p - (float)i0;
    }
    a = (i0 >= 0 && i0 < w) ? (float)row[i0] : 0.0f;
    b = (i1 >= 0 && i1 < w) ? (float)row[i1] : 0.0f;
    return a + (b - a) * f;
}

/* Horizontal dilation: out[x] = max over t in [0,s] of orig(x - t), sampled
 * at t = 0, s/2 and s with linear interpolation.  The bitmap is widened by
 * ceil(s)+1 pixels on the right; xoff is kept, so the glyph stays left
 * aligned and the added weight grows to the right.  All reads are bounded
 * by sample_alpha. */
static unsigned char *embolden_bitmap(const unsigned char *src, int w, int h,
                                      float s, int *out_w)
{
    int extra = (int)ceilf(s) + 1;
    int w2 = w + extra;
    unsigned char *dst;
    int x, y;

    if (w <= 0 || h <= 0 || w2 <= w)
        return NULL;
    dst = (unsigned char *)malloc((size_t)w2 * (size_t)h);
    if (dst == NULL)
        return NULL;
    for (y = 0; y < h; y++) {
        const unsigned char *row = src + (size_t)y * (size_t)w;
        unsigned char *orow = dst + (size_t)y * (size_t)w2;
        for (x = 0; x < w2; x++) {
            float best = (x < w) ? (float)row[x] : 0.0f;
            float v = sample_alpha(row, w, (float)x - s);
            if (v > best)
                best = v;
            v = sample_alpha(row, w, (float)x - 0.5f * s);
            if (v > best)
                best = v;
            if (best < 0.0f)
                best = 0.0f;
            if (best > 255.0f)
                best = 255.0f;
            orow[x] = (unsigned char)(best + 0.5f);
        }
    }
    *out_w = w2;
    return dst;
}

/* Build one glyph from the supplying font at px.  Advance comes from that
 * font's hmtx; when want_bold is set and the font's own weight is regular,
 * the coverage is dilated and the advance grows by s*0.35.  Blank glyphs
 * (space) have w=h=0 and alpha=NULL.  Returns 1 on success and 0 when a
 * bitmap allocation failed. */
static int make_glyph(Font *f, int gid, int px, int want_bold, Glyph *out,
                      int *owns_alpha)
{
    float scale;
    int adv = 0, lsb = 0;
    int w = 0, h = 0, xoff = 0, yoff = 0;
    int synth = want_bold && !f->real_bold;
    float bold_s = 0.0f;
    unsigned char *bmp;

    memset(out, 0, sizeof(*out));
    *owns_alpha = 0;
    scale = stbtt_ScaleForMappingEmToPixels(&f->info, (float)px);
    stbtt_GetGlyphHMetrics(&f->info, gid, &adv, &lsb);
    out->advance = (float)adv * scale;
    if (synth) {
        bold_s = synth_bold_amount(px);
        out->advance += bold_s * SYNTH_BOLD_ADVANCE;
    }

    /* Integer pen positioning: no subpixel shifts. */
    bmp = stbtt_GetGlyphBitmap(&f->info, scale, scale, gid, &w, &h, &xoff,
                               &yoff);
    if (w <= 0 || h <= 0 || bmp == NULL) {
        if (bmp != NULL)
            stbtt_FreeBitmap(bmp, NULL);
        if (w > 0 && h > 0)
            return 0; /* allocation failure */
        return 1; /* blank glyph */
    }
    if (synth) {
        int new_w = 0;
        unsigned char *wide = embolden_bitmap(bmp, w, h, bold_s, &new_w);
        stbtt_FreeBitmap(bmp, NULL);
        if (wide == NULL)
            return 0;
        bmp = wide;
        w = new_w;
    }
    out->w = w;
    out->h = h;
    out->xoff = xoff;
    out->yoff = yoff;
    out->alpha = bmp;
    *owns_alpha = 1;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Glyph cache                                                        */
/* ------------------------------------------------------------------ */

static size_t cache_bucket(uint64_t key)
{
    uint64_t h = key * 11400714819323198485ULL;
    return (size_t)((h >> 50) & (uint64_t)(CACHE_BUCKETS - 1));
}

const Glyph *font_glyph(FontFace face, int px, uint32_t codepoint)
{
    int fi = (int)face;
    uint64_t key;
    size_t bucket;
    CacheEntry *e;
    Glyph g;
    int owns = 0, found = 0;
    Font *font = NULL;
    int gid = 0;

    if (fi < 0 || fi >= FONT_FACE_COUNT)
        fi = FONT_SANS;
    if (px < FONT_MIN_PX)
        px = FONT_MIN_PX;
    else if (px > FONT_MAX_PX)
        px = FONT_MAX_PX;
    if (codepoint > 0x10FFFFu)
        codepoint = 0xFFFDu; /* invalid scalar value */
    key = (uint64_t)codepoint | ((uint64_t)(unsigned)px << 21) |
          ((uint64_t)(unsigned)fi << 30);

    bucket = cache_bucket(key);
    for (e = g_cache[bucket]; e != NULL; e = e->next) {
        if (e->key == key)
            return &e->glyph;
    }

    e = (CacheEntry *)malloc(sizeof(CacheEntry));
    if (e == NULL)
        return &g_oom_glyph;
    memset(e, 0, sizeof(*e));
    e->key = key;

    /* Primary font, then the face's fallback chain, then U+FFFD from any
     * loaded font.  If even that is missing, draw a replacement box. */
    if (codepoint != 0xFFFDu)
        found = find_glyph_in_face_and_chain(fi, codepoint, &font, &gid);
    if (!found) {
        found = find_glyph_in_face_and_chain(fi, 0xFFFDu, &font, &gid);
        if (!found)
            found = find_any_glyph(0xFFFDu, &font, &gid);
    }
    if (found) {
        if (!make_glyph(font, gid, px, kFaceIsBold[fi], &g, &owns)) {
            free(e);
            return &g_oom_glyph;
        }
    } else {
        if (!make_box(px, &g, &owns)) {
            free(e);
            return &g_oom_glyph;
        }
    }
    e->glyph = g;
    e->owns_alpha = (uint8_t)owns;
    e->next = g_cache[bucket];
    g_cache[bucket] = e;
    return &e->glyph;
}

/* ------------------------------------------------------------------ */
/* Public lifecycle and metrics                                       */
/* ------------------------------------------------------------------ */

int font_init(const char *font_dir)
{
    int i;

    font_shutdown();
    for (i = 0; i < FONT_FACE_COUNT; i++) {
        if (find_and_load(&g_faces[i], font_dir, kFaceNames[i])) continue;
        if (find_and_load(&g_faces[i], font_dir, kFaceFallbackNames[i])) continue;
        if (find_and_load(&g_faces[i], font_dir, kFaceFallbackNames2[i])) continue;
        if (find_and_load(&g_faces[i], font_dir, kFaceWindowsNames[i])) continue;
        (void)find_and_load(&g_faces[i], font_dir, kFaceWindowsFallbackNames[i]);
    }
    for (i = 0; i < FB_COUNT; i++) {
        if (!find_and_load(&g_fallbacks[i], font_dir, kFallbackNames[i]))
            (void)find_and_load(&g_fallbacks[i], font_dir, kFallbackWindowsNames[i]);
    }
    return (g_faces[FONT_SANS].loaded && g_faces[FONT_SANS_BOLD].loaded) ? 0
                                                                         : -1;
}

void font_shutdown(void)
{
    size_t b;

    for (b = 0; b < (size_t)CACHE_BUCKETS; b++) {
        CacheEntry *e = g_cache[b];
        while (e != NULL) {
            CacheEntry *next = e->next;
            if (e->owns_alpha)
                stbtt_FreeBitmap((unsigned char *)e->glyph.alpha, NULL);
            free(e);
            e = next;
        }
        g_cache[b] = NULL;
    }
    for (b = 0; b < (size_t)FONT_FACE_COUNT; b++) {
        free(g_faces[b].data);
        memset(&g_faces[b], 0, sizeof(Font));
    }
    for (b = 0; b < (size_t)FB_COUNT; b++) {
        free(g_fallbacks[b].data);
        memset(&g_fallbacks[b], 0, sizeof(Font));
    }
}

static int clamp_px(int px)
{
    if (px < FONT_MIN_PX)
        return FONT_MIN_PX;
    if (px > FONT_MAX_PX)
        return FONT_MAX_PX;
    return px;
}

static int roundi(float v)
{
    return (int)(v >= 0.0f ? v + 0.5f : v - 0.5f);
}

/* Metrics for a failed face come from the first loaded font in that face's
 * fallback chain, then from any loaded font. */
static Font *metrics_font(int face)
{
    int i;
    if (face >= 0 && face < FONT_FACE_COUNT) {
        if (g_faces[face].loaded)
            return &g_faces[face];
        for (i = 0; i < 4; i++) {
            int idx = kFaceFallbackChain[face][i];
            if (idx >= 0 && idx < FB_COUNT && g_fallbacks[idx].loaded)
                return &g_fallbacks[idx];
        }
    }
    for (i = 0; i < FB_COUNT; i++) {
        if (g_fallbacks[i].loaded)
            return &g_fallbacks[i];
    }
    for (i = 0; i < FONT_FACE_COUNT; i++) {
        if (g_faces[i].loaded)
            return &g_faces[i];
    }
    return NULL;
}

int font_ascent(FontFace face, int px)
{
    Font *f;
    int asc, ascent = 0, descent = 0, line_gap = 0;
    float scale;

    px = clamp_px(px);
    f = metrics_font((int)face);
    if (f != NULL) {
        stbtt_GetFontVMetrics(&f->info, &ascent, &descent, &line_gap);
        scale = stbtt_ScaleForMappingEmToPixels(&f->info, (float)px);
        asc = roundi((float)ascent * scale);
        if (asc < 1)
            asc = 1;
        if (asc > px * 4)
            asc = px * 4;
        return asc;
    }
    /* No fonts loaded: plausible defaults so the viewer can still lay out. */
    asc = (px * 4 + 2) / 5;
    if (asc < 1)
        asc = 1;
    return asc;
}

int font_descent(FontFace face, int px)
{
    Font *f;
    int desc, ascent = 0, descent = 0, line_gap = 0;
    float scale;

    px = clamp_px(px);
    f = metrics_font((int)face);
    if (f != NULL) {
        stbtt_GetFontVMetrics(&f->info, &ascent, &descent, &line_gap);
        scale = stbtt_ScaleForMappingEmToPixels(&f->info, (float)px);
        desc = roundi(-(float)descent * scale);
        if (desc < 0)
            desc = 0;
        if (desc > px * 4)
            desc = px * 4;
        return desc;
    }
    desc = (px + 2) / 5;
    return desc;
}

int font_line_height(FontFace face, int px)
{
    return font_ascent(face, px) + font_descent(face, px);
}

/* ------------------------------------------------------------------ */
/* UTF-8 handling and text measurement                                */
/* ------------------------------------------------------------------ */

uint32_t utf8_decode(const char *s, size_t len, int *advance)
{
    const uint8_t *b = (const uint8_t *)s;
    uint32_t cp;
    uint32_t min_cp;
    int need;
    int i;

    if (advance != NULL)
        *advance = 1;
    if (s == NULL || len == 0) {
        if (advance != NULL)
            *advance = 0;
        return 0xFFFDu;
    }
    if (b[0] < 0x80u)
        return (uint32_t)b[0];
    if (b[0] >= 0xC2u && b[0] <= 0xDFu) {
        cp = (uint32_t)(b[0] & 0x1Fu);
        need = 1;
        min_cp = 0x80u;
    } else if (b[0] >= 0xE0u && b[0] <= 0xEFu) {
        cp = (uint32_t)(b[0] & 0x0Fu);
        need = 2;
        min_cp = 0x800u;
    } else if (b[0] >= 0xF0u && b[0] <= 0xF4u) {
        cp = (uint32_t)(b[0] & 0x07u);
        need = 3;
        min_cp = 0x10000u;
    } else {
        return 0xFFFDu; /* stray continuation or invalid lead byte */
    }
    if ((size_t)need >= len)
        return 0xFFFDu; /* truncated sequence: consume just the lead byte */
    for (i = 1; i <= need; i++) {
        if ((b[i] & 0xC0u) != 0x80u)
            return 0xFFFDu;
        cp = (cp << 6) | (uint32_t)(b[i] & 0x3Fu);
    }
    if (cp < min_cp || cp > 0x10FFFFu ||
        (cp >= 0xD800u && cp <= 0xDFFFu))
        return 0xFFFDu; /* overlong, out of range, or surrogate */
    if (advance != NULL)
        *advance = need + 1;
    return cp;
}

int utf8_encode(uint32_t cp, char out[4])
{
    if (out == NULL)
        return 0;
    if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu))
        cp = 0xFFFDu; /* never emit invalid UTF-8 */
    if (cp < 0x80u) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800u) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    out[3] = (char)(0x80u | (cp & 0x3Fu));
    out[0] = (char)(0xF0u | (cp >> 18));
    out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
    out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    return 4;
}

float font_measure(FontFace face, int px, const char *s, size_t len)
{
    size_t pos = 0;
    float total = 0.0f;

    if (s == NULL || len == 0)
        return 0.0f;
    while (pos < len) {
        int adv = 1;
        uint32_t cp = utf8_decode(s + pos, len - pos, &adv);
        const Glyph *g = font_glyph(face, px, cp);
        if (g != NULL)
            total += g->advance;
        if (adv < 1)
            adv = 1;
        pos += (size_t)adv;
    }
    return total;
}
