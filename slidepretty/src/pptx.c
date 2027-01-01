/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pptx.c - slidepretty .pptx (PresentationML) export using mdpretty's AST
 * and shrinkpretty's reusable in-memory ZIP writer. */
#include "deck.h"
#include "md.h"
#include "pc.h"
#include "archive.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stb_image.h"
#include "stb_image_write.h"

static void px_esc(PcBuf *out, const char *s, size_t n)
{
    if (!s) return;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
        case '&': pc_buf_append(out, "&amp;", strlen("&amp;")); break;
        case '<': pc_buf_append(out, "&lt;", strlen("&lt;")); break;
        case '>': pc_buf_append(out, "&gt;", strlen("&gt;")); break;
        case '"': pc_buf_append(out, "&quot;", strlen("&quot;")); break;
        case '\'': pc_buf_append(out, "&apos;", strlen("&apos;")); break;
        default:
            if (c < 0x20 && c != '\t' && c != '\n' && c != '\r') c = ' ';
            pc_buf_appendc(out, (char)c);
            break;
        }
    }
}

typedef struct { int size; int bold, italic, strike, code, link, quote; } PxStyle;

typedef struct {
    char *url;                  /* resolved source reference (cache key) */
    unsigned char *png;         /* normalized RGBA PNG bytes */
    size_t len;
    int w, h;
} PxMedia;

typedef struct { int media; char *alt; } PxPic;

typedef struct {
    PxPic *pics;
    int npics, cpics;
} PxSlidePics;

typedef struct {
    const char *base_dir;
    PxMedia *media;
    int nmedia, cmedia;
    char **embedded_urls;       /* URLs successfully embedded on this slide */
    int nemb, cemb;
} PxExportCtx;

static PxExportCtx *px_ctx = NULL;

static void px_write_cb(void *ctx, void *data, int size)
{
    if (ctx && data && size > 0) pc_buf_append((PcBuf *)ctx, (const char *)data, (size_t)size);
}

static void px_percent_decode(const char *src, char *dst, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; src && src[i] && o + 1 < cap; i++) {
        if (src[i] == '%' && isxdigit((unsigned char)src[i + 1]) && isxdigit((unsigned char)src[i + 2])) {
            int hi = isdigit((unsigned char)src[i + 1]) ? src[i + 1] - '0' : (tolower((unsigned char)src[i + 1]) - 'a' + 10);
            int lo = isdigit((unsigned char)src[i + 2]) ? src[i + 2] - '0' : (tolower((unsigned char)src[i + 2]) - 'a' + 10);
            dst[o++] = (char)((hi << 4) | lo);
            i += 2;
        } else dst[o++] = src[i];
    }
    dst[o] = '\0';
}

/* Load a local raster image and encode it as RGBA PNG for the media part.
 * Remote/data URLs, missing files and unsupported formats return -1. */
static int px_load_png(PxExportCtx *x, const char *url, unsigned char **out, size_t *outlen, int *ow, int *oh)
{
    if (out) *out = NULL;
    if (outlen) *outlen = 0;
    if (ow) *ow = 0;
    if (oh) *oh = 0;
    if (!x || !url || !url[0]) return -1;
    if (!strncmp(url, "http://", 7) || !strncmp(url, "https://", 8) || !strncmp(url, "data:", 5) || !strncmp(url, "//", 2)) return -1;
    const char *p = url;
    if (!strncmp(p, "file://", 7)) p += 7;
    char decoded[1024], path[2048];
    px_percent_decode(p, decoded, sizeof(decoded));
    if (decoded[0] == '/') snprintf(path, sizeof(path), "%s", decoded);
    else if (x->base_dir && x->base_dir[0]) snprintf(path, sizeof(path), "%s/%s", x->base_dir, decoded);
    else snprintf(path, sizeof(path), "%s", decoded);
    int w = 0, h = 0, n = 0;
    unsigned char *pix = stbi_load(path, &w, &h, &n, 4);
    if (!pix || w <= 0 || h <= 0) { if (pix) stbi_image_free(pix); return -1; }
    PcBuf png;
    memset(&png, 0, sizeof(png));
    pc_buf_init(&png);
    int ok = stbi_write_png_to_func(px_write_cb, &png, w, h, 4, pix, w * 4);
    stbi_image_free(pix);
    if (!ok || png.len == 0) { pc_buf_free(&png); return -1; }
    pc_buf_cstr(&png);
    size_t l = 0;
    unsigned char *bytes = (unsigned char *)pc_buf_take(&png, &l);
    if (!bytes) return -1;
    if (out) *out = bytes; else free(bytes);
    if (outlen) *outlen = l;
    if (ow) *ow = w;
    if (oh) *oh = h;
    return 0;
}

static int px_is_embedded_url(const char *url)
{
    if (!px_ctx || !url) return 0;
    for (int i = 0; i < px_ctx->nemb; i++) if (!strcmp(px_ctx->embedded_urls[i], url)) return 1;
    return 0;
}

static void px_mark_embedded_url(PxExportCtx *x, const char *url)
{
    if (!x || !url) return;
    for (int i = 0; i < x->nemb; i++) if (!strcmp(x->embedded_urls[i], url)) return;
    if (x->nemb == x->cemb) {
        int nc = x->cemb ? x->cemb * 2 : 8;
        char **nv = (char **)realloc(x->embedded_urls, sizeof(char *) * (size_t)nc);
        if (!nv) return;
        x->embedded_urls = nv; x->cemb = nc;
    }
    x->embedded_urls[x->nemb] = pc_strdup(url);
    if (x->embedded_urls[x->nemb]) x->nemb++;
}

static int px_media_index(PxExportCtx *x, const char *url, const unsigned char *png, size_t len, int w, int h)
{
    for (int i = 0; i < x->nmedia; i++) if (!strcmp(x->media[i].url, url)) return i;
    if (x->nmedia == x->cmedia) {
        int nc = x->cmedia ? x->cmedia * 2 : 8;
        PxMedia *nm = (PxMedia *)realloc(x->media, sizeof(PxMedia) * (size_t)nc);
        if (!nm) return -1;
        x->media = nm; x->cmedia = nc;
    }
    unsigned char *copy = (unsigned char *)malloc(len ? len : 1);
    char *urlcopy = pc_strdup(url);
    if (!copy || !urlcopy) { free(copy); free(urlcopy); return -1; }
    if (len) memcpy(copy, png, len);
    PxMedia *m = &x->media[x->nmedia];
    m->url = urlcopy; m->png = copy; m->len = len; m->w = w; m->h = h;
    return x->nmedia++;
}

static void px_add_pic(PxSlidePics *sp, int media, const char *alt)
{
    if (sp->npics == sp->cpics) {
        int nc = sp->cpics ? sp->cpics * 2 : 4;
        PxPic *npics = (PxPic *)realloc(sp->pics, sizeof(PxPic) * (size_t)nc);
        if (!npics) return;
        sp->pics = npics; sp->cpics = nc;
    }
    sp->pics[sp->npics].media = media;
    sp->pics[sp->npics].alt = pc_strdup(alt && alt[0] ? alt : "image");
    if (!sp->pics[sp->npics].alt) return;
    sp->npics++;
}

static void px_free_pics(PxSlidePics *sp)
{
    for (int i = 0; i < sp->npics; i++) free(sp->pics[i].alt);
    free(sp->pics);
    memset(sp, 0, sizeof(*sp));
}

static void px_free_ctx(PxExportCtx *x)
{
    for (int i = 0; i < x->nmedia; i++) { free(x->media[i].url); free(x->media[i].png); }
    free(x->media);
    for (int i = 0; i < x->nemb; i++) free(x->embedded_urls[i]);
    free(x->embedded_urls);
    memset(x, 0, sizeof(*x));
}

static void px_run(PcBuf *out, const char *text, size_t len, const PxStyle *st)
{
    if (!text || len == 0) return;
    int size = st->size < 8 ? 8 : st->size;
    const char *color = st->link ? "B34523" : (st->code ? "9C4221" : (st->quote ? "5B4A3F" : "24201C"));
    const char *face = st->code ? "Consolas" : "Georgia";
    size_t start = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i != len && text[i] != '\n') continue;
        if (i > start) {
            pc_buf_append(out, "<a:r><a:rPr lang=\"en-US\" sz=\"", strlen("<a:r><a:rPr lang=\"en-US\" sz=\""));
            pc_buf_appendf(out, "%d", size * 100);
            pc_buf_append(out, "\"", strlen("\""));
            if (st->bold) pc_buf_append(out, " b=\"1\"", strlen(" b=\"1\""));
            if (st->italic) pc_buf_append(out, " i=\"1\"", strlen(" i=\"1\""));
            if (st->strike) pc_buf_append(out, " strike=\"sngStrike\"", strlen(" strike=\"sngStrike\""));
            if (st->link) pc_buf_append(out, " u=\"sng\"", strlen(" u=\"sng\""));
            pc_buf_append(out, " dirty=\"0\"><a:solidFill><a:srgbClr val=\"", strlen(" dirty=\"0\"><a:solidFill><a:srgbClr val=\""));
            pc_buf_append(out, color, strlen(color));
            pc_buf_append(out, "\"/></a:solidFill><a:latin typeface=\"", strlen("\"/></a:solidFill><a:latin typeface=\""));
            pc_buf_append(out, face, strlen(face));
            pc_buf_append(out, "\"/></a:rPr><a:t xml:space=\"preserve\">", strlen("\"/></a:rPr><a:t xml:space=\"preserve\">"));
            px_esc(out, text + start, i - start);
            pc_buf_append(out, "</a:t></a:r>", strlen("</a:t></a:r>"));
        }
        if (i < len) pc_buf_append(out, "<a:br/>", strlen("<a:br/>"));
        start = i + 1;
    }
}

static void px_inlines(PcBuf *out, MdInline *in, PxStyle st)
{
    for (; in; in = in->next) {
        switch (in->kind) {
        case MD_IN_TEXT:
            px_run(out, in->text ? in->text : "", in->text ? strlen(in->text) : 0, &st);
            break;
        case MD_IN_CODE: {
            PxStyle s2 = st; s2.code = 1;
            px_run(out, in->text ? in->text : "", in->text ? strlen(in->text) : 0, &s2);
            break;
        }
        case MD_IN_EM: {
            PxStyle s2 = st; s2.italic = 1;
            px_inlines(out, in->children, s2);
            break;
        }
        case MD_IN_STRONG: {
            PxStyle s2 = st; s2.bold = 1;
            px_inlines(out, in->children, s2);
            break;
        }
        case MD_IN_STRIKE: {
            PxStyle s2 = st; s2.strike = 1;
            px_inlines(out, in->children, s2);
            break;
        }
        case MD_IN_LINK: {
            PxStyle s2 = st; s2.link = 1;
            px_inlines(out, in->children, s2);
            if (in->url && in->url[0]) {
                PcBuf suffix;
                memset(&suffix, 0, sizeof(suffix)); pc_buf_init(&suffix);
                pc_buf_append(&suffix, " (", strlen(" ("));
                pc_buf_append(&suffix, in->url, strlen(in->url));
                pc_buf_appendc(&suffix, ')');
                pc_buf_cstr(&suffix);
                if (suffix.len) px_run(out, suffix.s, suffix.len, &s2);
                pc_buf_free(&suffix);
            }
            break;
        }
        case MD_IN_IMAGE: {
            if (px_is_embedded_url(in->url)) break; /* exported as a real picture shape */
            char alt[256] = "";
            if (in->children) md_plain_text(in->children, alt, sizeof(alt));
            if (!alt[0] && in->text) snprintf(alt, sizeof(alt), "%s", in->text);
            char label[320];
            snprintf(label, sizeof(label), "[image: %s]", alt[0] ? alt : "image");
            PxStyle s2 = st; s2.italic = 1;
            px_run(out, label, strlen(label), &s2);
            break;
        }
        case MD_IN_BREAK:
            pc_buf_append(out, "<a:br/>", strlen("<a:br/>"));
            break;
        }
    }
}

static void px_p_begin(PcBuf *out, int align_center)
{
    pc_buf_append(out, "<a:p><a:pPr marL=\"0\" indent=\"0\" algn=\"", strlen("<a:p><a:pPr marL=\"0\" indent=\"0\" algn=\""));
    pc_buf_append(out, align_center ? "ctr" : "l", align_center ? 3 : 1);
    pc_buf_append(out, "\"><a:spcAft><a:spcPts val=\"600\"/></a:spcAft><a:buNone/></a:pPr>", strlen("\"><a:spcAft><a:spcPts val=\"600\"/></a:spcAft><a:buNone/></a:pPr>"));
}

static void px_p_end(PcBuf *out, int size)
{
    pc_buf_append(out, "<a:endParaRPr lang=\"en-US\" sz=\"", strlen("<a:endParaRPr lang=\"en-US\" sz=\""));
    pc_buf_appendf(out, "%d", (size < 8 ? 8 : size) * 100);
    pc_buf_append(out, "\"/></a:p>", strlen("\"/></a:p>"));
}

static void px_blank_p(PcBuf *out, int size)
{
    pc_buf_append(out, "<a:p><a:endParaRPr lang=\"en-US\" sz=\"", strlen("<a:p><a:endParaRPr lang=\"en-US\" sz=\""));
    pc_buf_appendf(out, "%d", (size < 8 ? 8 : size) * 100);
    pc_buf_append(out, "\"/></a:p>", strlen("\"/></a:p>"));
}

static void px_inline_p(PcBuf *out, MdInline *in, PxStyle st, int align_center)
{
    px_p_begin(out, align_center);
    px_inlines(out, in, st);
    px_p_end(out, st.size);
}

static void px_list(PcBuf *out, MdBlock *list, int level, PxStyle base)
{
    if (!list) return;
    int num = list->start > 0 ? list->start : 1;
    for (MdBlock *item = list->children; item; item = item->next) {
        if (item->kind != MD_BLOCK_LIST_ITEM) continue;
        PcBuf prefix;
        memset(&prefix, 0, sizeof(prefix)); pc_buf_init(&prefix);
        for (int k = 0; k < level && k < 8; k++) pc_buf_append(&prefix, "  ", strlen("  "));
        if (list->ordered) pc_buf_appendf(&prefix, "%d. ", num++);
        else pc_buf_append(&prefix, "\xE2\x80\xA2 ", strlen("\xE2\x80\xA2 "));
        if (item->task == 1) pc_buf_append(&prefix, "\xE2\x98\x91 ", strlen("\xE2\x98\x91 "));
        else if (item->task == 0) pc_buf_append(&prefix, "\xE2\x98\x90 ", strlen("\xE2\x98\x90 "));
        int first_para = 1;
        for (MdBlock *c = item->children; c; c = c->next) {
            if (c->kind == MD_BLOCK_LIST) {
                px_list(out, c, level + 1, base);
            } else if (c->kind == MD_BLOCK_PARAGRAPH) {
                px_p_begin(out, 0);
                if (first_para) {
                    PxStyle pref = base; pref.bold = 1;
                    px_run(out, prefix.s ? prefix.s : "", prefix.len, &pref);
                    first_para = 0;
                }
                px_inlines(out, c->inlines, base);
                px_p_end(out, base.size);
            } else if (c->kind == MD_BLOCK_HEADING) {
                PxStyle hs = base; hs.bold = 1; hs.size = 22;
                px_p_begin(out, 0);
                if (first_para) { px_run(out, prefix.s ? prefix.s : "", prefix.len, &base); first_para = 0; }
                px_inlines(out, c->inlines, hs);
                px_p_end(out, hs.size);
            } else if (c->kind == MD_BLOCK_CODE) {
                const char *p = c->text ? c->text : "";
                while (*p) {
                    const char *nl = strchr(p, '\n');
                    size_t n = nl ? (size_t)(nl - p) : strlen(p);
                    PxStyle cs = base; cs.code = 1; cs.size = 14;
                    px_p_begin(out, 0);
                    px_run(out, p, n, &cs);
                    px_p_end(out, cs.size);
                    if (!nl) break;
                    p = nl + 1;
                }
            }
        }
        if (first_para && !item->children) {
            px_p_begin(out, 0);
            px_run(out, prefix.s ? prefix.s : "", prefix.len, &base);
            px_p_end(out, base.size);
        }
        pc_buf_free(&prefix);
    }
}

static void px_table(PcBuf *out, MdTable *t, PxStyle base)
{
    if (!t || t->ncols <= 0) return;
    int rows = t->nrows + 1;
    int cols = t->ncols;
    for (int ri = 0; ri < rows; ri++) {
        px_p_begin(out, 0);
        for (int ci = 0; ci < cols; ci++) {
            if (ci) px_run(out, "  |  ", 5, &base);
            MdTableCell *cell = &t->cells[ri * cols + ci];
            PxStyle st = base;
            st.bold = (ri == 0);
            px_inlines(out, cell->inlines, st);
        }
        px_p_end(out, base.size);
    }
}

static void px_blocks(PcBuf *out, MdBlock *blk, PxStyle base, int in_quote)
{
    for (; blk; blk = blk->next) {
        switch (blk->kind) {
        case MD_BLOCK_DOCUMENT:
            px_blocks(out, blk->children, base, in_quote);
            break;
        case MD_BLOCK_HEADING: {
            int lvl = blk->level < 1 ? 1 : (blk->level > 6 ? 6 : blk->level);
            PxStyle st = base;
            st.bold = 1;
            st.size = lvl <= 1 ? 26 : (lvl == 2 ? 24 : (lvl == 3 ? 22 : 20));
            px_inline_p(out, blk->inlines, st, 0);
            break;
        }
        case MD_BLOCK_PARAGRAPH: {
            PxStyle st = base;
            st.quote = in_quote;
            st.italic = in_quote;
            px_p_begin(out, 0);
            if (in_quote) px_run(out, "\xE2\x80\x9C ", 4, &st);
            px_inlines(out, blk->inlines, st);
            px_p_end(out, st.size);
            break;
        }
        case MD_BLOCK_CODE: {
            const char *p = blk->text ? blk->text : "";
            if (!*p) { px_blank_p(out, 14); break; }
            for (;;) {
                const char *nl = strchr(p, '\n');
                size_t n = nl ? (size_t)(nl - p) : strlen(p);
                PxStyle cs = base; cs.code = 1; cs.size = 14;
                px_p_begin(out, 0);
                px_run(out, p, n, &cs);
                px_p_end(out, cs.size);
                if (!nl) break;
                p = nl + 1;
                if (!*p) break;
            }
            break;
        }
        case MD_BLOCK_QUOTE:
            if (blk->children) px_blocks(out, blk->children, base, 1);
            else px_blank_p(out, base.size);
            break;
        case MD_BLOCK_LIST:
            px_list(out, blk, 0, base);
            break;
        case MD_BLOCK_LIST_ITEM:
            px_inline_p(out, blk->inlines, base, 0);
            break;
        case MD_BLOCK_HR: {
            PxStyle st = base; st.quote = 1;
            px_p_begin(out, 1);
            px_run(out, "\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80", 24, &st);
            px_p_end(out, st.size);
            break;
        }
        case MD_BLOCK_TABLE:
            px_table(out, blk->table, base);
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Image pre-scan (embedded pictures)                                  */
/* ------------------------------------------------------------------ */

static void px_scan_inlines(PxExportCtx *x, MdInline *in, PxSlidePics *sp);

static void px_scan_image(PxExportCtx *x, MdInline *in, PxSlidePics *sp)
{
    if (!in->url || !in->url[0]) return;
    unsigned char *png = NULL;
    size_t len = 0;
    int w = 0, h = 0;
    if (px_load_png(x, in->url, &png, &len, &w, &h) != 0) return;
    int media = px_media_index(x, in->url, png, len, w, h);
    free(png);
    if (media < 0) return;
    char alt[512] = "";
    if (in->children) md_plain_text(in->children, alt, sizeof(alt));
    if (!alt[0] && in->text) snprintf(alt, sizeof(alt), "%s", in->text);
    for (char *q = alt; *q; q++) if (*q == '\n' || *q == '\r' || *q == '\t') *q = ' ';
    px_add_pic(sp, media, alt[0] ? alt : "image");
    px_mark_embedded_url(x, in->url);
}

static void px_scan_inlines(PxExportCtx *x, MdInline *in, PxSlidePics *sp)
{
    for (; in; in = in->next) {
        if (in->kind == MD_IN_IMAGE) px_scan_image(x, in, sp);
        if (in->children) px_scan_inlines(x, in->children, sp);
    }
}

static void px_scan_blocks(PxExportCtx *x, MdBlock *b, PxSlidePics *sp)
{
    for (; b; b = b->next) {
        if (b->inlines) px_scan_inlines(x, b->inlines, sp);
        if (b->children) px_scan_blocks(x, b->children, sp);
        if (b->kind == MD_BLOCK_TABLE && b->table) {
            int cells = (b->table->nrows + 1) * b->table->ncols;
            for (int i = 0; i < cells; i++) px_scan_inlines(x, b->table->cells[i].inlines, sp);
        }
    }
}

static void px_scan_doc(PxExportCtx *x, MdDoc *doc, PxSlidePics *sp)
{
    if (!doc || !doc->blocks) return;
    px_scan_blocks(x, doc->blocks->children, sp);
}

static const char *PX_CONTENT_TYPES_HEAD =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
    "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
    "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
    "<Default Extension=\"png\" ContentType=\"image/png\"/>"
    "<Default Extension=\"txt\" ContentType=\"text/plain\"/>"
    "<Override PartName=\"/ppt/presentation.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.presentation.main+xml\"/>"
    "<Override PartName=\"/ppt/slideMasters/slideMaster1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slideMaster+xml\"/>"
    "<Override PartName=\"/ppt/slideLayouts/slideLayout1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slideLayout+xml\"/>"
    "<Override PartName=\"/ppt/theme/theme1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.theme+xml\"/>"
    "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
    "<Override PartName=\"/docProps/app.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.extended-properties+xml\"/>";

static const char *PX_ROOT_RELS =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
    "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"ppt/presentation.xml\"/>"
    "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
    "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/extended-properties\" Target=\"docProps/app.xml\"/>"
    "</Relationships>";

static const char *PX_THEME =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" name=\"Pretty Suite\">"
    "<a:themeElements>"
    "<a:clrScheme name=\"Pretty Suite\">"
    "<a:dk1><a:srgbClr val=\"1F1D1A\"/></a:dk1><a:lt1><a:srgbClr val=\"FFFFFF\"/></a:lt1>"
    "<a:dk2><a:srgbClr val=\"3E3A35\"/></a:dk2><a:lt2><a:srgbClr val=\"F7F3EC\"/></a:lt2>"
    "<a:accent1><a:srgbClr val=\"C7522B\"/></a:accent1><a:accent2><a:srgbClr val=\"2F6F6B\"/></a:accent2>"
    "<a:accent3><a:srgbClr val=\"B8863B\"/></a:accent3><a:accent4><a:srgbClr val=\"4B5D8A\"/></a:accent4>"
    "<a:accent5><a:srgbClr val=\"8E5C9F\"/></a:accent5><a:accent6><a:srgbClr val=\"4C8A55\"/></a:accent6>"
    "<a:hlink><a:srgbClr val=\"B34523\"/></a:hlink><a:folHlink><a:srgbClr val=\"7A5C9E\"/></a:folHlink>"
    "</a:clrScheme>"
    "<a:fontScheme name=\"Pretty Suite\">"
    "<a:majorFont><a:latin typeface=\"Georgia\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:majorFont>"
    "<a:minorFont><a:latin typeface=\"Calibri\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:minorFont>"
    "</a:fontScheme>"
    "<a:fmtScheme name=\"Pretty Suite\">"
    "<a:fillStyleLst><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>"
    "<a:solidFill><a:schemeClr val=\"phClr\"><a:tint val=\"50000\"/></a:schemeClr></a:solidFill>"
    "<a:solidFill><a:schemeClr val=\"phClr\"><a:shade val=\"50000\"/></a:schemeClr></a:solidFill></a:fillStyleLst>"
    "<a:lnStyleLst><a:ln w=\"6350\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln>"
    "<a:ln w=\"12700\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln>"
    "<a:ln w=\"19050\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln></a:lnStyleLst>"
    "<a:effectStyleLst><a:effectStyle><a:effectLst/></a:effectStyle><a:effectStyle><a:effectLst/></a:effectStyle><a:effectStyle><a:effectLst/></a:effectStyle></a:effectStyleLst>"
    "<a:bgFillStyleLst><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>"
    "<a:solidFill><a:schemeClr val=\"phClr\"><a:tint val=\"95000\"/></a:schemeClr></a:solidFill>"
    "<a:solidFill><a:schemeClr val=\"phClr\"><a:shade val=\"90000\"/></a:schemeClr></a:solidFill></a:bgFillStyleLst>"
    "</a:fmtScheme>"
    "</a:themeElements><a:objectDefaults/><a:extraClrSchemeLst/></a:theme>";

static const char *PX_MASTER =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<p:sldMaster xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
    "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
    "xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\">"
    "<p:cSld name=\"Pretty Master\"><p:spTree>"
    "<p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>"
    "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>"
    "</p:spTree></p:cSld>"
    "<p:clrMap bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\" accent1=\"accent1\" accent2=\"accent2\" accent3=\"accent3\" accent4=\"accent4\" accent5=\"accent5\" accent6=\"accent6\" hlink=\"hlink\" folHlink=\"folHlink\"/>"
    "<p:sldLayoutIdLst><p:sldLayoutId id=\"2147483649\" r:id=\"rId1\"/></p:sldLayoutIdLst>"
    "<p:txStyles><p:titleStyle><a:lvl1pPr><a:defRPr sz=\"3200\" b=\"1\"><a:solidFill><a:srgbClr val=\"1F2937\"/></a:solidFill><a:latin typeface=\"Georgia\"/></a:defRPr></a:lvl1pPr></p:titleStyle>"
    "<p:bodyStyle><a:lvl1pPr><a:defRPr sz=\"1800\"><a:solidFill><a:srgbClr val=\"24201C\"/></a:solidFill><a:latin typeface=\"Georgia\"/></a:defRPr></a:lvl1pPr></p:bodyStyle>"
    "<p:otherStyle><a:lvl1pPr><a:defRPr sz=\"1800\"/></a:lvl1pPr></p:otherStyle></p:txStyles>"
    "</p:sldMaster>";

static const char *PX_MASTER_RELS =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
    "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slideLayout\" Target=\"../slideLayouts/slideLayout1.xml\"/>"
    "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/theme\" Target=\"../theme/theme1.xml\"/>"
    "</Relationships>";

static const char *PX_LAYOUT =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<p:sldLayout xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
    "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
    "xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\" type=\"blank\" preserve=\"1\">"
    "<p:cSld name=\"Blank\"><p:spTree>"
    "<p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>"
    "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>"
    "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sldLayout>";

static const char *PX_LAYOUT_RELS =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
    "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slideMaster\" Target=\"../slideMasters/slideMaster1.xml\"/>"
    "</Relationships>";

static const char *PX_SLIDE_RELS =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
    "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slideLayout\" Target=\"../slideLayouts/slideLayout1.xml\"/>"
    "</Relationships>";

static void px_text_shape(PcBuf *out, int id, const char *name, long x, long y, long cx, long cy,
                          const char *anchor, const PcBuf *paragraphs)
{
    pc_buf_append(out, "<p:sp><p:nvSpPr><p:cNvPr id=\"", strlen("<p:sp><p:nvSpPr><p:cNvPr id=\""));
    pc_buf_appendf(out, "%d", id);
    pc_buf_append(out, "\" name=\"", strlen("\" name=\""));
    pc_buf_append(out, name, strlen(name));
    pc_buf_append(out, "\"/><p:cNvSpPr txBox=\"1\"/><p:nvPr/></p:nvSpPr><p:spPr><a:xfrm><a:off x=\"", strlen("\"/><p:cNvSpPr txBox=\"1\"/><p:nvPr/></p:nvSpPr><p:spPr><a:xfrm><a:off x=\""));
    pc_buf_appendf(out, "%ld", x);
    pc_buf_append(out, "\" y=\"", strlen("\" y=\""));
    pc_buf_appendf(out, "%ld", y);
    pc_buf_append(out, "\"/><a:ext cx=\"", strlen("\"/><a:ext cx=\""));
    pc_buf_appendf(out, "%ld", cx);
    pc_buf_append(out, "\" cy=\"", strlen("\" cy=\""));
    pc_buf_appendf(out, "%ld", cy);
    pc_buf_append(out, "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom><a:noFill/><a:ln><a:noFill/></a:ln></p:spPr>"
                     "<p:txBody><a:bodyPr wrap=\"square\" lIns=\"0\" tIns=\"0\" rIns=\"0\" bIns=\"0\" anchor=\"", strlen("\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom><a:noFill/><a:ln><a:noFill/></a:ln></p:spPr>"
                     "<p:txBody><a:bodyPr wrap=\"square\" lIns=\"0\" tIns=\"0\" rIns=\"0\" bIns=\"0\" anchor=\""));
    pc_buf_append(out, anchor, strlen(anchor));
    pc_buf_append(out, "\"><a:normAutofit/></a:bodyPr><a:lstStyle/>", strlen("\"><a:normAutofit/></a:bodyPr><a:lstStyle/>"));
    if (paragraphs->s && paragraphs->len) pc_buf_append(out, paragraphs->s, paragraphs->len);
    else px_blank_p(out, 18);
    pc_buf_append(out, "</p:txBody></p:sp>", strlen("</p:txBody></p:sp>"));
}

static void px_picture_xml(PcBuf *out, int id, int rid, const char *alt, long x, long y, long cx, long cy)
{
    pc_buf_append(out, "<p:pic><p:nvPicPr><p:cNvPr id=\"", strlen("<p:pic><p:nvPicPr><p:cNvPr id=\""));
    pc_buf_appendf(out, "%d", id);
    pc_buf_append(out, "\" name=\"Picture ", strlen("\" name=\"Picture "));
    pc_buf_appendf(out, "%d", id - 3);
    pc_buf_append(out, "\" descr=\"", strlen("\" descr=\""));
    px_esc(out, alt ? alt : "", alt ? strlen(alt) : 0);
    pc_buf_append(out, "\"/><p:cNvPicPr><a:picLocks noChangeAspect=\"1\"/></p:cNvPicPr><p:nvPr/></p:nvPicPr>", strlen("\"/><p:cNvPicPr><a:picLocks noChangeAspect=\"1\"/></p:cNvPicPr><p:nvPr/></p:nvPicPr>"));
    pc_buf_append(out, "<p:blipFill><a:blip r:embed=\"rId", strlen("<p:blipFill><a:blip r:embed=\"rId"));
    pc_buf_appendf(out, "%d", rid);
    pc_buf_append(out, "\"/><a:stretch><a:fillRect/></a:stretch></p:blipFill>", strlen("\"/><a:stretch><a:fillRect/></a:stretch></p:blipFill>"));
    pc_buf_append(out, "<p:spPr><a:xfrm><a:off x=\"", strlen("<p:spPr><a:xfrm><a:off x=\""));
    pc_buf_appendf(out, "%ld", x);
    pc_buf_append(out, "\" y=\"", strlen("\" y=\""));
    pc_buf_appendf(out, "%ld", y);
    pc_buf_append(out, "\"/><a:ext cx=\"", strlen("\"/><a:ext cx=\""));
    pc_buf_appendf(out, "%ld", cx);
    pc_buf_append(out, "\" cy=\"", strlen("\" cy=\""));
    pc_buf_appendf(out, "%ld", cy);
    pc_buf_append(out, "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr></p:pic>", strlen("\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr></p:pic>"));
}

static void px_slide_xml(PcBuf *out, const Deck *d, int idx, PxExportCtx *ctx, PxSlidePics *sp)
{
    char title[512];
    deck_slide_title(d, idx, title, sizeof(title));
    MdDoc *doc = md_parse(d->slides[idx].src ? d->slides[idx].src : "", d->slides[idx].len);
    px_ctx = ctx;
    if (doc) px_scan_doc(ctx, doc, sp);
    PcBuf body;
    memset(&body, 0, sizeof(body)); pc_buf_init(&body);
    PxStyle base = { 18, 0, 0, 0, 0, 0, 0 };
    if (doc && doc->blocks) {
        MdBlock *b = doc->blocks->children;
        if (b && (b->kind == MD_BLOCK_HEADING || b->kind == MD_BLOCK_PARAGRAPH)) b = b->next;
        px_blocks(&body, b, base, 0);
    }
    if (body.len == 0) px_blank_p(&body, 18);
    pc_buf_append(out, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n", strlen("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"));
    pc_buf_append(out, "<p:sld xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\">"
                       "<p:cSld name=\"", strlen("<p:sld xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\">"
                       "<p:cSld name=\""));
    px_esc(out, title, strlen(title));
    pc_buf_append(out, "\"><p:spTree><p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>"
                       "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>",
                 strlen("\"><p:spTree><p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>"
                        "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>"));
    int tlen = (int)strlen(title);
    int tsize = tlen <= 48 ? 32 : (tlen <= 78 ? 28 : 24);
    PcBuf title_p;
    memset(&title_p, 0, sizeof(title_p)); pc_buf_init(&title_p);
    px_p_begin(&title_p, 0);
    PxStyle ts = { tsize, 1, 0, 0, 0, 0, 0 };
    px_run(&title_p, title, strlen(title), &ts);
    px_p_end(&title_p, tsize);
    px_text_shape(out, 2, "Title", 548640, 320040, 11094600, 731520, "t", &title_p);
    int has_pics = sp->npics > 0;
    px_text_shape(out, 3, "Content", 685800, 1188720, 10820400, has_pics ? 2310000 : 5212080, "t", &body);
    if (has_pics) {
        const long rx = 685800, ry = 3860000, rw = 10820400, rh = 2490000;
        long cell_w = rw / sp->npics;
        for (int j = 0; j < sp->npics; j++) {
            const PxMedia *m = &ctx->media[sp->pics[j].media];
            long avail_w = cell_w - 120000;
            long avail_h = rh - 120000;
            long cx = avail_w, cy = (long)((double)m->h * (double)avail_w / (double)m->w);
            if (cy > avail_h) { cy = avail_h; cx = (long)((double)m->w * (double)avail_h / (double)m->h); }
            if (cx < 10000) cx = 10000;
            if (cy < 10000) cy = 10000;
            long x = rx + (long)j * cell_w + (cell_w - cx) / 2;
            long y = ry + (rh - cy) / 2;
            px_picture_xml(out, 4 + j, 2 + j, sp->pics[j].alt, x, y, cx, cy);
        }
    }
    pc_buf_append(out, "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>",
                 strlen("</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>"));
    pc_buf_free(&title_p);
    pc_buf_free(&body);
    if (doc) md_free(doc);
    px_ctx = NULL;
}

static void px_core(PcBuf *out, const char *title)
{
    const char *start =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\" "
        "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:dcterms=\"http://purl.org/dc/terms/\" "
        "xmlns:dcmitype=\"http://purl.org/dc/dcmitype/\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\">"
        "<dc:title>";
    const char *end =
        "</dc:title><dc:creator>Pretty Suite slidepretty</dc:creator><cp:lastModifiedBy>Pretty Suite slidepretty</cp:lastModifiedBy>"
        "<dcterms:created xsi:type=\"dcterms:W3CDTF\">2026-01-01T00:00:00Z</dcterms:created>"
        "<dcterms:modified xsi:type=\"dcterms:W3CDTF\">2026-01-01T00:00:00Z</dcterms:modified></cp:coreProperties>";
    pc_buf_append(out, start, strlen(start));
    px_esc(out, title, strlen(title));
    pc_buf_append(out, end, strlen(end));
}

int deck_export_pptx_ex(const Deck *d, const char *title_hint, const char *base_dir,
                        unsigned char **out, size_t *out_len, char *err, size_t errcap)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (err && errcap) err[0] = '\0';
    if (!out || !out_len || !d) return -1;
    int n = d->nslides > 0 ? d->nslides : 1;
    if (n > SLIDE_MAX_SLIDES) n = SLIDE_MAX_SLIDES;
    const char *title = (title_hint && title_hint[0]) ? title_hint : "Presentation";

    PcBuf content_types, presentation, pres_rels, app, core, manifest;
    memset(&content_types, 0, sizeof(content_types)); pc_buf_init(&content_types);
    memset(&presentation, 0, sizeof(presentation)); pc_buf_init(&presentation);
    memset(&pres_rels, 0, sizeof(pres_rels)); pc_buf_init(&pres_rels);
    memset(&app, 0, sizeof(app)); pc_buf_init(&app);
    memset(&core, 0, sizeof(core)); pc_buf_init(&core);
    memset(&manifest, 0, sizeof(manifest)); pc_buf_init(&manifest);
    PxExportCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.base_dir = (base_dir && base_dir[0]) ? base_dir : ".";
    PcBuf *slide_xml = (PcBuf *)calloc((size_t)n, sizeof(PcBuf));
    PcBuf *slide_relbuf = (PcBuf *)calloc((size_t)n, sizeof(PcBuf));
    PxSlidePics *slide_pics = (PxSlidePics *)calloc((size_t)n, sizeof(PxSlidePics));
    ZipPackEntry *entries = NULL;
    char **names = NULL;
    int rc = -1;
    if (!slide_xml || !slide_relbuf || !slide_pics) {
        if (err && errcap) snprintf(err, errcap, "out of memory");
        goto done;
    }
    for (int i = 0; i < n; i++) { pc_buf_init(&slide_xml[i]); pc_buf_init(&slide_relbuf[i]); }
    for (int i = 0; i < n; i++) px_slide_xml(&slide_xml[i], d, i, &ctx, &slide_pics[i]);

    const char *ct_head = PX_CONTENT_TYPES_HEAD;
    pc_buf_append(&content_types, ct_head, strlen(ct_head));
    for (int i = 0; i < n; i++) {
        pc_buf_appendf(&content_types, "<Override PartName=\"/ppt/slides/slide%d.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slide+xml\"/>", i + 1);
    }
    pc_buf_append(&content_types, "</Types>", strlen("</Types>"));

    const char *pres_head =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<p:presentation xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
        "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
        "xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\" saveSubsetFonts=\"1\">"
        "<p:sldMasterIdLst><p:sldMasterId id=\"2147483648\" r:id=\"rId1\"/></p:sldMasterIdLst><p:sldIdLst>";
    pc_buf_append(&presentation, pres_head, strlen(pres_head));
    for (int i = 0; i < n; i++) {
        pc_buf_appendf(&presentation, "<p:sldId id=\"%d\" r:id=\"rId%d\"/>", 256 + i, i + 3);
    }
    const char *pres_end =
        "</p:sldIdLst><p:sldSz cx=\"12192000\" cy=\"6858000\" type=\"screen16x9\"/>"
        "<p:notesSz cx=\"6858000\" cy=\"9144000\"/>"
        "<p:defaultTextStyle><a:lvl1pPr><a:defRPr sz=\"1800\"/></a:lvl1pPr></p:defaultTextStyle>"
        "</p:presentation>";
    pc_buf_append(&presentation, pres_end, strlen(pres_end));

    const char *rels_head =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slideMaster\" Target=\"slideMasters/slideMaster1.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/theme\" Target=\"theme/theme1.xml\"/>";
    pc_buf_append(&pres_rels, rels_head, strlen(rels_head));
    for (int i = 0; i < n; i++) {
        pc_buf_appendf(&pres_rels, "<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slide\" Target=\"slides/slide%d.xml\"/>", i + 3, i + 1);
    }
    pc_buf_append(&pres_rels, "</Relationships>", strlen("</Relationships>"));

    px_core(&core, title);
    pc_buf_appendf(&app,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\" "
        "xmlns:vt=\"http://schemas.openxmlformats.org/officeDocument/2006/docPropsVTypes\">"
        "<Application>Pretty Suite slidepretty</Application><Slides>%d</Slides><AppVersion>1.0</AppVersion></Properties>", n);
    pc_buf_appendf(&manifest, "Pretty Suite pptx export\napp=slidepretty\ntitle=");
    px_esc(&manifest, title, strlen(title));
    pc_buf_appendf(&manifest, "\nslides=%d\ncreated=2026-01-01T00:00:00Z\n", n);

    entries = (ZipPackEntry *)calloc((size_t)(16 + 2 * n + ctx.nmedia), sizeof(ZipPackEntry));
    names = (char **)calloc((size_t)(2 * n + ctx.nmedia), sizeof(char *));
    if (!entries || !names) {
        if (err && errcap) snprintf(err, errcap, "out of memory");
        goto done;
    }
    int ne = 0;
#define PX_ADD(nm_, buf_, len_) do { entries[ne].name = (nm_); entries[ne].data = (const uint8_t *)(buf_); entries[ne].len = (len_); ne++; } while (0)
    PX_ADD("[Content_Types].xml", content_types.s ? content_types.s : "", content_types.len);
    PX_ADD("_rels/.rels", PX_ROOT_RELS, strlen(PX_ROOT_RELS));
    PX_ADD("docProps/core.xml", core.s ? core.s : "", core.len);
    PX_ADD("docProps/app.xml", app.s ? app.s : "", app.len);
    PX_ADD("ppt/presentation.xml", presentation.s ? presentation.s : "", presentation.len);
    PX_ADD("ppt/_rels/presentation.xml.rels", pres_rels.s ? pres_rels.s : "", pres_rels.len);
    PX_ADD("ppt/theme/theme1.xml", PX_THEME, strlen(PX_THEME));
    PX_ADD("ppt/slideMasters/slideMaster1.xml", PX_MASTER, strlen(PX_MASTER));
    PX_ADD("ppt/slideMasters/_rels/slideMaster1.xml.rels", PX_MASTER_RELS, strlen(PX_MASTER_RELS));
    PX_ADD("ppt/slideLayouts/slideLayout1.xml", PX_LAYOUT, strlen(PX_LAYOUT));
    PX_ADD("ppt/slideLayouts/_rels/slideLayout1.xml.rels", PX_LAYOUT_RELS, strlen(PX_LAYOUT_RELS));
    int ok = 1;
    for (int i = 0; i < n; i++) {
        char nm[64], nr[96];
        snprintf(nm, sizeof(nm), "ppt/slides/slide%d.xml", i + 1);
        snprintf(nr, sizeof(nr), "ppt/slides/_rels/slide%d.xml.rels", i + 1);
        names[2 * i] = pc_strdup(nm);
        names[2 * i + 1] = pc_strdup(nr);
        if (!names[2 * i] || !names[2 * i + 1]) { ok = 0; if (err && errcap) snprintf(err, errcap, "out of memory"); break; }
        PX_ADD(names[2 * i], slide_xml[i].s ? slide_xml[i].s : "", slide_xml[i].len);
        const char *rdata = PX_SLIDE_RELS;
        size_t rlen = strlen(PX_SLIDE_RELS);
        if (slide_pics[i].npics > 0) {
            PcBuf *rb = &slide_relbuf[i];
            pc_buf_append(rb, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                              "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                              "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slideLayout\" Target=\"../slideLayouts/slideLayout1.xml\"/>", strlen("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                              "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                              "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slideLayout\" Target=\"../slideLayouts/slideLayout1.xml\"/>"));
            for (int j = 0; j < slide_pics[i].npics; j++) {
                int media = slide_pics[i].pics[j].media;
                pc_buf_appendf(rb, "<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"../media/image%d.png\"/>", j + 2, media + 1);
            }
            pc_buf_append(rb, "</Relationships>", strlen("</Relationships>"));
            rdata = rb->s ? rb->s : ""; rlen = rb->len;
        }
        PX_ADD(names[2 * i + 1], rdata, rlen);
    }
    for (int i = 0; i < ctx.nmedia && ok; i++) {
        char nm[64];
        snprintf(nm, sizeof(nm), "ppt/media/image%d.png", i + 1);
        names[2 * n + i] = pc_strdup(nm);
        if (!names[2 * n + i]) { ok = 0; if (err && errcap) snprintf(err, errcap, "out of memory"); break; }
        PX_ADD(names[2 * n + i], ctx.media[i].png, ctx.media[i].len);
    }
    if (ok) PX_ADD("docProps/pretty-manifest.txt", manifest.s ? manifest.s : "", manifest.len);
#undef PX_ADD
    if (ok) {
        uint8_t *packed = NULL;
        size_t packed_len = 0;
        char zerr[256] = "";
        if (archive_zip_pack(entries, ne, &packed, &packed_len, zerr, sizeof(zerr)) == 0) {
            *out = packed;
            *out_len = packed_len;
            rc = 0;
        } else if (err && errcap) snprintf(err, errcap, "%s", zerr[0] ? zerr : "ZIP packaging failed");
    }
    if (names) for (int i = 0; i < 2 * n + ctx.nmedia; i++) free(names[i]);
    free(names);
done:
    free(entries);
    if (slide_pics) for (int i = 0; i < n; i++) px_free_pics(&slide_pics[i]);
    free(slide_pics);
    if (slide_relbuf) for (int i = 0; i < n; i++) pc_buf_free(&slide_relbuf[i]);
    free(slide_relbuf);
    if (slide_xml) for (int i = 0; i < n; i++) pc_buf_free(&slide_xml[i]);
    free(slide_xml);
    px_free_ctx(&ctx);
    pc_buf_free(&content_types); pc_buf_free(&presentation); pc_buf_free(&pres_rels);
    pc_buf_free(&app); pc_buf_free(&core); pc_buf_free(&manifest);
    return rc;
}

int deck_export_pptx(const Deck *d, const char *title_hint, unsigned char **out,
                     size_t *out_len, char *err, size_t errcap)
{
    return deck_export_pptx_ex(d, title_hint, ".", out, out_len, err, errcap);
}