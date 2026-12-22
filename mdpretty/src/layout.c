/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* layout.c - turns a Markdown AST into a display list for the software renderer. */
#include "layout.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

/* ------------------------------------------------------------------ */
/* Small utilities                                                     */
/* ------------------------------------------------------------------ */

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int str_eq(const char *a, const char *b) {
    if (!a || !b) return a == b;
    return strcmp(a, b) == 0;
}

static char *lay_strndup(Layout *lay, const char *s, size_t n) {
    char *copy = (char *)malloc(n + 1);
    if (!copy) return NULL;
    memcpy(copy, s, n);
    copy[n] = '\0';
    if (lay->nowned >= lay->cowned) {
        int nc = lay->cowned ? lay->cowned * 2 : 32;
        char **no = (char **)realloc(lay->owned, (size_t)nc * sizeof(char *));
        if (!no) {
            free(copy);
            return NULL;
        }
        lay->owned = no;
        lay->cowned = nc;
    }
    lay->owned[lay->nowned++] = copy;
    return copy;
}

static char *lay_strdup(Layout *lay, const char *s) {
    if (!s) return NULL;
    return lay_strndup(lay, s, strlen(s));
}

static LayoutOp *new_op(Layout *lay) {
    if (lay->nops >= lay->cops) {
        int nc = lay->cops ? lay->cops * 2 : 256;
        LayoutOp *no = (LayoutOp *)realloc(lay->ops, (size_t)nc * sizeof(LayoutOp));
        if (!no) return NULL;
        lay->ops = no;
        lay->cops = nc;
    }
    LayoutOp *op = &lay->ops[lay->nops++];
    memset(op, 0, sizeof(*op));
    return op;
}

static LayoutOp *insert_op(Layout *lay, int idx) {
    if (idx < 0) idx = 0;
    if (idx > lay->nops) idx = lay->nops;
    if (lay->nops >= lay->cops) {
        int nc = lay->cops ? lay->cops * 2 : 256;
        LayoutOp *no = (LayoutOp *)realloc(lay->ops, (size_t)nc * sizeof(LayoutOp));
        if (!no) return NULL;
        lay->ops = no;
        lay->cops = nc;
    }
    if (idx < lay->nops)
        memmove(&lay->ops[idx + 1], &lay->ops[idx],
                (size_t)(lay->nops - idx) * sizeof(LayoutOp));
    lay->nops++;
    LayoutOp *op = &lay->ops[idx];
    memset(op, 0, sizeof(*op));
    return op;
}

static void emit_rect(Layout *lay, float x, float y, float w, float h, float r,
                      uint32_t color, float alpha, int stroke, float thickness) {
    LayoutOp *op = new_op(lay);
    if (!op) return;
    op->kind = OP_RECT;
    op->x = x; op->y = y; op->w = w; op->h = h; op->r = r;
    op->color = color; op->alpha = alpha;
    op->stroke = (uint8_t)(stroke ? 1 : 0);
    op->thickness = thickness;
}

static void insert_rect(Layout *lay, int idx, float x, float y, float w, float h,
                        float r, uint32_t color, float alpha, int stroke, float thickness) {
    LayoutOp *op = insert_op(lay, idx);
    if (!op) return;
    op->kind = OP_RECT;
    op->x = x; op->y = y; op->w = w; op->h = h; op->r = r;
    op->color = color; op->alpha = alpha;
    op->stroke = (uint8_t)(stroke ? 1 : 0);
    op->thickness = thickness;
}

static void emit_text(Layout *lay, float x, float baseline, FontFace face, int px,
                      uint32_t color, float alpha, const char *text, int len,
                      float tracking, int underline, int strike) {
    if (!text || len <= 0) return;
    LayoutOp *op = new_op(lay);
    if (!op) return;
    op->kind = OP_TEXT;
    op->x = x; op->y = baseline; op->r = tracking;
    op->face = face; op->px = px;
    op->color = color; op->alpha = alpha;
    op->text = text; op->len = len;
    op->underline = (uint8_t)(underline ? 1 : 0);
    op->strike = (uint8_t)(strike ? 1 : 0);
}

static void emit_image(Layout *lay, float x, float y, float w, float h, float r,
                       const uint8_t *pixels, int iw, int ih, float alpha) {
    LayoutOp *op = new_op(lay);
    if (!op) return;
    op->kind = OP_IMAGE;
    op->x = x; op->y = y; op->w = w; op->h = h; op->r = r;
    op->pixels = pixels; op->iw = iw; op->ih = ih; op->alpha = alpha;
}

static const char *emit_label(Layout *lay, float x, float baseline, FontFace face, int px,
                              uint32_t color, float alpha, const char *text, float tracking) {
    if (!text) return NULL;
    int len = (int)strlen(text);
    emit_text(lay, x, baseline, face, px, color, alpha, text, len, tracking, 0, 0);
    return text;
}

static void toc_add(Layout *lay, const char *title, const char *anchor, int level, float y) {
    if (level < 1 || level > 3) return;
    if (!anchor) return;
    if (lay->ntoc >= lay->ctoc) {
        int nc = lay->ctoc ? lay->ctoc * 2 : 16;
        TocEntry *nt = (TocEntry *)realloc(lay->toc, (size_t)nc * sizeof(TocEntry));
        if (!nt) return;
        lay->toc = nt;
        lay->ctoc = nc;
    }
    TocEntry *e = &lay->toc[lay->ntoc++];
    e->text = lay_strdup(lay, title ? title : "");
    e->anchor = lay_strdup(lay, anchor);
    e->level = level;
    e->y = y;
}

static void link_add(Layout *lay, const char *url, float x, float y, float w, float h) {
    if (!url || !url[0] || w <= 0.0f) return;
    /* Merge adjacent boxes for the same target on the same line. */
    for (int i = lay->nlinks - 1; i >= 0 && i >= lay->nlinks - 6; i--) {
        LinkRegion *r = &lay->links[i];
        if (str_eq(r->url, url) && fabsf(r->y - y) < 0.75f && fabsf(r->h - h) < 0.75f &&
            x <= r->x + r->w + 14.0f && x + w >= r->x - 1.0f) {
            float nx0 = x < r->x ? x : r->x;
            float nx1 = x + w > r->x + r->w ? x + w : r->x + r->w;
            r->x = nx0;
            r->w = nx1 - nx0;
            return;
        }
    }
    if (lay->nlinks >= lay->clinks) {
        int nc = lay->clinks ? lay->clinks * 2 : 32;
        LinkRegion *nl = (LinkRegion *)realloc(lay->links, (size_t)nc * sizeof(LinkRegion));
        if (!nl) return;
        lay->links = nl;
        lay->clinks = nc;
    }
    LinkRegion *r = &lay->links[lay->nlinks];
    r->url = lay_strdup(lay, url);
    if (!r->url) return;
    r->x = x; r->y = y; r->w = w; r->h = h;
    r->is_anchor = url[0] == '#';
    lay->nlinks++;
}

static int image_register(Layout *lay, uint8_t *pixels) {
    if (lay->nimages >= lay->cimages) {
        int nc = lay->cimages ? lay->cimages * 2 : 8;
        uint8_t **ni = (uint8_t **)realloc(lay->images, (size_t)nc * sizeof(uint8_t *));
        if (!ni) return -1;
        lay->images = ni;
        lay->cimages = nc;
    }
    lay->images[lay->nimages++] = pixels;
    return 0;
}

static void layout_init(Layout *lay) {
    memset(lay, 0, sizeof(*lay));
}

void layout_free(Layout *lay) {
    if (!lay) return;
    /* TOC and link strings are owned through lay->owned. */
    free(lay->toc);
    free(lay->links);
    for (int i = 0; i < lay->nowned; i++) free(lay->owned[i]);
    free(lay->owned);
    for (int i = 0; i < lay->nimages; i++) free(lay->images[i]);
    free(lay->images);
    free(lay->ops);
    memset(lay, 0, sizeof(*lay));
}

/* ------------------------------------------------------------------ */
/* Inline formatting                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
    Layout *lay;
    const Theme *th;
    const MdDoc *doc;
    float x, y, w;
    float zoom;
    int has_prev;
    MdBlockKind prev;
    int list_depth;
    const char *base_dir;
} Ctx;

typedef struct {
    FontFace base_face;
    int base_px;
    int line_h;
    float ascent;
    int code_px;
    uint32_t color;
    uint32_t accent;
    uint32_t code_fg;
    uint32_t code_bg;
    float zoom;
    float space_w;
    int align;          /* 0 left, 1 center, 2 right */
    float max_width;    /* for emergency-split decisions */
} InlineSpec;

typedef struct {
    uint8_t bold, italic, strike;
    const char *url;    /* non-NULL inside a link */
} InlineStyle;

enum {
    TOK_WORD = 0,
    TOK_SPACE,
    TOK_CODE,
    TOK_BR,
    TOK_IMAGE
};

typedef struct {
    uint8_t kind;
    const char *p;
    int len;
    float width;
    float pad;
    FontFace face;
    int px;
    uint32_t color;
    uint8_t underline, strike, is_code;
    const char *url;
} Tok;

typedef struct {
    Tok *v;
    int n, cap;
} TokList;

static int tok_push(TokList *tl, Tok t) {
    if (tl->n >= tl->cap) {
        int nc = tl->cap ? tl->cap * 2 : 64;
        Tok *nv = (Tok *)realloc(tl->v, (size_t)nc * sizeof(Tok));
        if (!nv) return -1;
        tl->v = nv;
        tl->cap = nc;
    }
    tl->v[tl->n++] = t;
    return 0;
}

static FontFace sans_face_for(FontFace base, uint8_t bold, uint8_t italic) {
    if (base == FONT_SERIF || base == FONT_SERIF_BOLD) {
        return FONT_SERIF_BOLD; /* only bold serif is loaded; used for display headings */
    }
    if (base == FONT_SANS_BOLD || base == FONT_SANS_BOLD_ITALIC) bold = 1;
    if (base == FONT_SANS_ITALIC || base == FONT_SANS_BOLD_ITALIC) italic = 1;
    if (bold && italic) return FONT_SANS_BOLD_ITALIC;
    if (bold) return FONT_SANS_BOLD;
    if (italic) return FONT_SANS_ITALIC;
    return FONT_SANS;
}

static void tokenize_inlines(Ctx *c, const MdInline *in, TokList *tl,
                             const InlineSpec *sp, InlineStyle st) {
    for (const MdInline *n = in; n; n = n->next) {
        switch (n->kind) {
        case MD_IN_TEXT: {
            const char *s = n->text ? n->text : "";
            int len = (int)strlen(s);
            FontFace face = sans_face_for(sp->base_face, st.bold, st.italic);
            int px = sp->base_px;
            int i = 0;
            while (i < len) {
                unsigned char ch = (unsigned char)s[i];
                if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') {
                    while (i < len) {
                        unsigned char w = (unsigned char)s[i];
                        if (w != ' ' && w != '\t' && w != '\n' && w != '\r') break;
                        i++;
                    }
                    Tok t;
                    memset(&t, 0, sizeof(t));
                    t.kind = TOK_SPACE;
                    t.p = " ";
                    t.len = 1;
                    t.width = sp->space_w;
                    t.face = face; t.px = px; t.color = sp->color;
                    tok_push(tl, t);
                } else {
                    int start = i;
                    while (i < len) {
                        unsigned char w = (unsigned char)s[i];
                        if (w == ' ' || w == '\t' || w == '\n' || w == '\r') break;
                        i++;
                    }
                    Tok t;
                    memset(&t, 0, sizeof(t));
                    t.kind = TOK_WORD;
                    t.p = s + start;
                    t.len = i - start;
                    t.width = font_measure(face, px, t.p, (size_t)t.len);
                    t.face = face; t.px = px;
                    t.color = st.url ? sp->accent : sp->color;
                    t.underline = st.url ? 1 : 0;
                    t.strike = st.strike;
                    t.url = st.url;
                    tok_push(tl, t);
                }
            }
            break;
        }
        case MD_IN_CODE: {
            const char *s = n->text ? n->text : "";
            int len = (int)strlen(s);
            if (len <= 0) break;
            Tok t;
            memset(&t, 0, sizeof(t));
            t.kind = TOK_CODE;
            t.p = s; t.len = len;
            t.is_code = 1;
            t.face = st.bold ? FONT_MONO_BOLD : FONT_MONO;
            t.px = sp->code_px;
            t.pad = 5.0f * sp->zoom;
            t.width = font_measure(t.face, t.px, t.p, (size_t)t.len) + 2.0f * t.pad;
            t.color = sp->code_fg;
            t.strike = st.strike;
            t.url = st.url;
            tok_push(tl, t);
            break;
        }
        case MD_IN_EM: {
            InlineStyle ns = st;
            ns.italic = 1;
            tokenize_inlines(c, n->children, tl, sp, ns);
            break;
        }
        case MD_IN_STRONG: {
            InlineStyle ns = st;
            ns.bold = 1;
            tokenize_inlines(c, n->children, tl, sp, ns);
            break;
        }
        case MD_IN_STRIKE: {
            InlineStyle ns = st;
            ns.strike = 1;
            tokenize_inlines(c, n->children, tl, sp, ns);
            break;
        }
        case MD_IN_LINK: {
            InlineStyle ns = st;
            ns.url = n->url ? n->url : "";
            tokenize_inlines(c, n->children, tl, sp, ns);
            break;
        }
        case MD_IN_IMAGE: {
            char alt[512];
            md_plain_text(n->children, alt, sizeof(alt));
            /* collapse whitespace/newlines in the alt text */
            for (char *q = alt; *q; q++) {
                if (*q == '\n' || *q == '\r' || *q == '\t') *q = ' ';
            }
            size_t alen = strlen(alt);
            while (alen > 0 && alt[alen - 1] == ' ') alt[--alen] = '\0';
            char label[600];
            if (alen > 0) snprintf(label, sizeof(label), "[image: %s]", alt);
            else snprintf(label, sizeof(label), "[image]");
            int llen = (int)strlen(label);
            char *owned = lay_strdup(c->lay, label);
            if (!owned) break;
            Tok t;
            memset(&t, 0, sizeof(t));
            t.kind = TOK_IMAGE;
            t.p = owned; t.len = llen;
            t.face = FONT_SANS_ITALIC;
            t.px = sp->base_px;
            t.width = font_measure(t.face, t.px, t.p, (size_t)t.len);
            t.color = sp->accent;
            t.url = n->url;
            tok_push(tl, t);
            break;
        }
        case MD_IN_BREAK: {
            Tok t;
            memset(&t, 0, sizeof(t));
            t.kind = TOK_BR;
            tok_push(tl, t);
            break;
        }
        default:
            break;
        }
    }
}

typedef struct {
    uint8_t kind;         /* 0 text, 1 code, 2 image */
    const char *p;
    int len;
    float x, w, pad;
    FontFace face;
    int px;
    uint32_t color;
    uint8_t underline, strike, is_code;
    const char *url;
} Place;

typedef struct {
    int start, count;
    float width;
} LineInfo;

typedef struct {
    Place *places;
    int np, cp;
    LineInfo *lines;
    int nl, cl;
} WrapResult;

static int push_place(WrapResult *wr, Place p) {
    if (wr->np >= wr->cp) {
        int nc = wr->cp ? wr->cp * 2 : 64;
        Place *np = (Place *)realloc(wr->places, (size_t)nc * sizeof(Place));
        if (!np) return -1;
        wr->places = np;
        wr->cp = nc;
    }
    wr->places[wr->np++] = p;
    return 0;
}

static int push_line(WrapResult *wr, int start, int count, float width) {
    if (wr->nl >= wr->cl) {
        int nc = wr->cl ? wr->cl * 2 : 16;
        LineInfo *nl = (LineInfo *)realloc(wr->lines, (size_t)nc * sizeof(LineInfo));
        if (!nl) return -1;
        wr->lines = nl;
        wr->cl = nc;
    }
    LineInfo *l = &wr->lines[wr->nl++];
    l->start = start;
    l->count = count;
    l->width = width;
    return 0;
}

static Place place_from_tok(const Tok *t, float x, float w, float pad) {
    Place p;
    memset(&p, 0, sizeof(p));
    p.kind = t->is_code ? 1 : (t->kind == TOK_IMAGE ? 2 : 0);
    p.p = t->p; p.len = t->len;
    p.x = x; p.w = w; p.pad = pad;
    p.face = t->face; p.px = t->px; p.color = t->color;
    p.underline = t->underline; p.strike = t->strike; p.is_code = t->is_code;
    p.url = t->url;
    return p;
}

/* Split an over-long word or code span across several lines. */
static void split_token(Ctx *c, const Tok *t, float maxw, float space_w,
                        WrapResult *wr, int *line_open, int *cur_start, float *cur_w,
                        int *pending_space) {
    (void)c;
    float pad = t->is_code ? t->pad : 0.0f;
    float avail = maxw - 2.0f * pad;
    if (avail < 12.0f) avail = maxw - 2.0f * pad;
    if (avail < 4.0f) avail = 4.0f;
    const char *s = t->p;
    int len = t->len;
    int i = 0;
    (void)space_w;
    while (i < len) {
        int start = i;
        float cw = 0.0f;
        while (i < len) {
            int advbytes = 0;
            uint32_t cp = utf8_decode(s + i, (size_t)(len - i), &advbytes);
            const Glyph *g = font_glyph(t->face, t->px, cp);
            if (cw + g->advance > avail && i > start) break;
            cw += g->advance;
            i += advbytes;
            if (advbytes <= 0) break;
        }
        Tok chunk = *t;
        chunk.p = s + start;
        chunk.len = i - start;
        float w = cw + 2.0f * pad;
        Place p = place_from_tok(&chunk, 0.0f, w, pad);
        if (!p.is_code) { p.underline = t->underline; p.url = t->url; }
        int st = wr->np;
        if (push_place(wr, p) == 0) push_line(wr, st, 1, w);
        if (i <= start) break; /* safety */
    }
    *line_open = 0;
    *cur_start = wr->np;
    *cur_w = 0.0f;
    *pending_space = 0;
}

/* Wrap inline tokens into positioned lines. Returns 0 on success. */
static int inline_wrap(Ctx *c, const MdInline *in, const InlineSpec *sp, float maxw,
                       WrapResult *wr) {
    memset(wr, 0, sizeof(*wr));
    TokList tl;
    memset(&tl, 0, sizeof(tl));
    InlineStyle st;
    memset(&st, 0, sizeof(st));
    tokenize_inlines(c, in, &tl, sp, st);

    int line_open = 0, cur_start = 0, pending_space = 0;
    float cur_w = 0.0f;
    int prev_code = 0;
    float prev_pad = 0.0f;

    for (int k = 0; k < tl.n; k++) {
        Tok *t = &tl.v[k];
        if (t->kind == TOK_SPACE) {
            if (line_open) pending_space = 1;
            prev_code = 0;
            continue;
        }
        if (t->kind == TOK_BR) {
            if (!line_open) {
                cur_start = wr->np;
                line_open = 1;
                cur_w = 0.0f;
            }
            push_line(wr, cur_start, wr->np - cur_start, cur_w);
            line_open = 0;
            cur_w = 0.0f;
            pending_space = 0;
            prev_code = 0;
            continue;
        }
        float gap = 0.0f;
        if (line_open) {
            if (pending_space) {
                gap = sp->space_w;
            } else if (prev_code && t->kind == TOK_WORD && t->len > 0) {
                /* Tuck trailing punctuation into the right padding of inline code. */
                char c0 = t->p[0];
                if (c0 == '.' || c0 == ',' || c0 == ';' || c0 == ':' || c0 == '!' ||
                    c0 == '?' || c0 == ')' || c0 == ']' || c0 == '}')
                    gap = -prev_pad * 0.62f;
            }
        }
        if (line_open && pending_space && cur_w + gap + t->width > maxw + 0.05f) {
            push_line(wr, cur_start, wr->np - cur_start, cur_w);
            line_open = 0;
            cur_w = 0.0f;
            pending_space = 0;
            prev_code = 0;
            gap = 0.0f;
        }
        if (!line_open && t->width > maxw + 0.05f && t->kind != TOK_IMAGE) {
            split_token(c, t, maxw, sp->space_w, wr, &line_open, &cur_start, &cur_w,
                        &pending_space);
            prev_code = 0;
            continue;
        }
        if (!line_open) {
            cur_start = wr->np;
            line_open = 1;
            cur_w = 0.0f;
            gap = 0.0f;
        }
        Place p = place_from_tok(t, cur_w + gap, t->width, t->is_code ? t->pad : 0.0f);
        if (push_place(wr, p) != 0) break;
        cur_w += gap + t->width;
        pending_space = 0;
        prev_code = t->is_code;
        prev_pad = t->pad;
    }
    if (line_open) push_line(wr, cur_start, wr->np - cur_start, cur_w);
    free(tl.v);
    return 0;
}

static void wrap_free(WrapResult *wr) {
    free(wr->places);
    free(wr->lines);
    memset(wr, 0, sizeof(*wr));
}

static int is_blank_text(const char *s) {
    if (!s) return 1;
    for (; *s; s++) {
        if (*s != ' ' && *s != '\t' && *s != '\n' && *s != '\r') return 0;
    }
    return 1;
}

/* Emit inline content and return its height (lines * line height). */
static float inline_emit(Ctx *c, const MdInline *in, float x0, float maxw, float y0,
                         const InlineSpec *sp, int force_lines) {
    if (!in) return 0.0f;
    WrapResult wr;
    inline_wrap(c, in, sp, maxw, &wr);
    Layout *lay = c->lay;
    const Theme *th = c->th;
    for (int i = 0; i < wr.nl; i++) {
        LineInfo *L = &wr.lines[i];
        float line_y = y0 + (float)i * (float)sp->line_h;
        float off = 0.0f;
        if (sp->align == 1) off = (maxw - L->width) * 0.5f;
        else if (sp->align == 2) off = maxw - L->width;
        if (off < 0.0f) off = 0.0f;
        off = floorf(off + 0.5f);
        float baseline = floorf(line_y + sp->ascent + 0.5f);
        for (int j = 0; j < L->count; j++) {
            Place *p = &wr.places[L->start + j];
            float px_x = x0 + off + p->x;
            float tx = px_x;
            float text_w = p->w;
            if (p->is_code) {
                float ph = (float)p->px + 8.0f * sp->zoom;
                if (ph > (float)sp->line_h - 1.0f) ph = (float)sp->line_h - 1.0f;
                if (ph < 4.0f) ph = 4.0f;
                float py = line_y + ((float)sp->line_h - ph) * 0.5f;
                emit_rect(lay, px_x, py, p->w, ph, 5.0f * sp->zoom, th->inline_code_bg,
                          1.0f, 0, 0.0f);
                tx += p->pad;
                text_w -= 2.0f * p->pad;
            }
            if (p->len > 0 && p->p) {
                emit_text(lay, tx, baseline, p->face, p->px, p->color, 1.0f,
                          p->p, p->len, 0.0f, p->underline && !p->is_code, p->strike);
            }
            if (p->underline && !p->is_code && text_w > 0.0f) {
                emit_rect(lay, tx, baseline + (float)p->px * 0.21f, text_w,
                          fmaxf(1.0f, 1.15f * sp->zoom), 0.0f,
                          sp->accent, 0.55f, 0, 0.0f);
            }
            if (p->strike && text_w > 0.0f) {
                emit_rect(lay, tx, baseline - (float)p->px * 0.29f, text_w,
                          fmaxf(1.0f, 1.3f * sp->zoom), 0.0f,
                          p->color, 0.85f, 0, 0.0f);
            }
            if (p->url && p->url[0]) {
                link_add(lay, p->url, px_x, line_y + 2.0f * sp->zoom, p->w,
                         (float)sp->line_h - 4.0f * sp->zoom);
            }
        }
    }
    int nl = wr.nl;
    wrap_free(&wr);
    if (nl == 0 && force_lines) nl = 1;
    return (float)nl * (float)sp->line_h;
}

/* Natural and minimum widths of inline content (no wrapping vs. longest token). */
static void inline_measure(Ctx *c, const MdInline *in, const InlineSpec *sp,
                           float *out_nat, float *out_min) {
    float nat = 0.0f, mn = 0.0f;
    if (in) {
        InlineSpec big = *sp;
        big.align = 0;
        WrapResult wr;
        inline_wrap(c, in, &big, 1.0e9f, &wr);
        for (int i = 0; i < wr.nl; i++) {
            if (wr.lines[i].width > nat) nat = wr.lines[i].width;
        }
        for (int j = 0; j < wr.np; j++) {
            if (wr.places[j].w > mn) mn = wr.places[j].w;
        }
        wrap_free(&wr);
    }
    *out_nat = nat;
    *out_min = mn;
}

static float inline_height(Ctx *c, const MdInline *in, const InlineSpec *sp, float maxw) {
    if (!in) return 0.0f;
    WrapResult wr;
    inline_wrap(c, in, sp, maxw, &wr);
    float h = (float)wr.nl * (float)sp->line_h;
    wrap_free(&wr);
    return h;
}

static InlineSpec make_spec(Ctx *c, FontFace face, int px, int lh, uint32_t color, int align) {
    InlineSpec sp;
    memset(&sp, 0, sizeof(sp));
    sp.base_face = face;
    sp.base_px = px;
    sp.line_h = lh;
    sp.ascent = (float)font_ascent(face, px);
    sp.code_px = (int)floorf((float)px * 0.86f + 0.5f);
    if (sp.code_px < 10) sp.code_px = 10;
    sp.color = color;
    sp.accent = c->th->accent;
    sp.code_fg = c->th->inline_code_fg;
    sp.code_bg = c->th->inline_code_bg;
    sp.zoom = c->zoom;
    sp.space_w = font_glyph(face, px, ' ')->advance;
    sp.align = align;
    return sp;
}

/* Fit a string into maxw pixels, appending an ellipsis when truncated.
 * Returns an owned copy stored in the layout (never freed by the caller). */
static const char *fit_text(Layout *lay, FontFace face, int px, const char *s,
                            float maxw, float tracking, int *out_len) {
    if (!s) { if (out_len) *out_len = 0; return ""; }
    size_t n = strlen(s);
    float full = gfx_text_width(face, px, s, n, tracking);
    if (full <= maxw) {
        char *whole = lay_strndup(lay, s, n);
        if (out_len) *out_len = whole ? (int)n : 0;
        return whole ? whole : "";
    }
    const char *ell = "\xE2\x80\xA6";
    float ew = gfx_text_width(face, px, ell, 3, tracking);
    char buf[1024];
    size_t bi = 0;
    float w = 0.0f;
    float limit = maxw - ew - tracking;
    size_t i = 0;
    int count = 0;
    while (i < n && bi + 8 < sizeof(buf)) {
        int advb = 0;
        uint32_t cp = utf8_decode(s + i, n - i, &advb);
        const Glyph *g = font_glyph(face, px, cp);
        float add = g->advance + (count > 0 ? tracking : 0.0f);
        if (w + add > limit) break;
        w += add;
        if (i + (size_t)advb > n) advb = (int)(n - i);
        memcpy(buf + bi, s + i, (size_t)advb);
        bi += (size_t)advb;
        i += (size_t)advb;
        count++;
    }
    while (bi > 0 && buf[bi - 1] == ' ') bi--;
    memcpy(buf + bi, ell, 3);
    bi += 3;
    char *owned = lay_strndup(lay, buf, bi);
    if (out_len) *out_len = (int)bi;
    return owned ? owned : "";
}

/* ------------------------------------------------------------------ */
/* Code block syntax highlighting                                      */
/* ------------------------------------------------------------------ */

#define COL_CODE_TEXT   0xDCE3EEu
#define COL_CODE_COMMENT 0x7E8DA5u
#define COL_CODE_KEYWORD 0xC792EAu
#define COL_CODE_STRING 0xC3E88Du
#define COL_CODE_NUMBER 0xF78C6Cu
#define COL_CODE_FUNC   0x82AAFFu
#define COL_CODE_TYPE   0xFFCB6Bu
#define COL_CODE_PUNCT  0x9AA6B8u
#define COL_CODE_TAG    0xF07178u

typedef enum {
    LANG_NONE = 0, LANG_CLIKE, LANG_PYTHON, LANG_SHELL, LANG_JSON,
    LANG_HTML, LANG_CSS, LANG_MARKDOWN, LANG_YAML, LANG_SQL
} LangKind;

static int lower_eq(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static LangKind lang_from_info(const char *info) {
    if (!info || !info[0]) return LANG_NONE;
    if (lower_eq(info, "c") || lower_eq(info, "h") || lower_eq(info, "cpp") ||
        lower_eq(info, "c++") || lower_eq(info, "cc") || lower_eq(info, "hpp") ||
        lower_eq(info, "cxx") || lower_eq(info, "java") || lower_eq(info, "js") ||
        lower_eq(info, "javascript") || lower_eq(info, "jsx") || lower_eq(info, "ts") ||
        lower_eq(info, "typescript") || lower_eq(info, "tsx") || lower_eq(info, "rust") ||
        lower_eq(info, "rs") || lower_eq(info, "go") || lower_eq(info, "golang") ||
        lower_eq(info, "cs") || lower_eq(info, "csharp") || lower_eq(info, "c#") ||
        lower_eq(info, "kotlin") || lower_eq(info, "kt") || lower_eq(info, "swift") ||
        lower_eq(info, "objc") || lower_eq(info, "zig") || lower_eq(info, "dart"))
        return LANG_CLIKE;
    if (lower_eq(info, "py") || lower_eq(info, "python") || lower_eq(info, "python3"))
        return LANG_PYTHON;
    if (lower_eq(info, "sh") || lower_eq(info, "bash") || lower_eq(info, "shell") ||
        lower_eq(info, "zsh") || lower_eq(info, "console") || lower_eq(info, "fish"))
        return LANG_SHELL;
    if (lower_eq(info, "json") || lower_eq(info, "jsonc")) return LANG_JSON;
    if (lower_eq(info, "html") || lower_eq(info, "xml") || lower_eq(info, "svg") ||
        lower_eq(info, "xhtml") || lower_eq(info, "vue"))
        return LANG_HTML;
    if (lower_eq(info, "css") || lower_eq(info, "scss") || lower_eq(info, "less"))
        return LANG_CSS;
    if (lower_eq(info, "md") || lower_eq(info, "markdown") || lower_eq(info, "mdx"))
        return LANG_MARKDOWN;
    if (lower_eq(info, "yaml") || lower_eq(info, "yml") || lower_eq(info, "toml") ||
        lower_eq(info, "ini"))
        return LANG_YAML;
    if (lower_eq(info, "sql") || lower_eq(info, "mysql") || lower_eq(info, "postgres") ||
        lower_eq(info, "postgresql"))
        return LANG_SQL;
    return LANG_NONE;
}

typedef struct {
    Ctx *c;
    float x0, avail, text_top, lh;
    int px;
    float *x;
    int *line;
    float ascent;
    FontFace face;
} CodeOut;

static void code_out_span(CodeOut *co, const char *s, int len, uint32_t color) {
    if (len <= 0) return;
    int i = 0;
    while (i < len) {
        int start = i;
        float w = 0.0f;
        while (i < len) {
            int advb = 0;
            uint32_t cp = utf8_decode(s + i, (size_t)(len - i), &advb);
            const Glyph *g = font_glyph(co->face, co->px, cp);
            if (*co->x + w + g->advance > co->x0 + co->avail + 0.05f &&
                (w > 0.0f || *co->x > co->x0 + 0.5f))
                break;
            w += g->advance;
            i += advb;
            if (advb <= 0) break;
        }
        if (i == start) {
            (*co->line)++;
            *co->x = co->x0;
            continue;
        }
        float baseline = floorf(co->text_top + (float)(*co->line) * co->lh + co->ascent + 0.5f);
        emit_text(co->c->lay, *co->x, baseline, co->face, co->px, color, 1.0f,
                  s + start, i - start, 0.0f, 0, 0);
        *co->x += w;
    }
}

static int word_in(const char *w, int len, const char *const *list) {
    for (int i = 0; list[i]; i++) {
        if ((int)strlen(list[i]) == len && memcmp(list[i], w, (size_t)len) == 0)
            return 1;
    }
    return 0;
}

static const char *const KW_CLIKE[] = {
    "auto","break","case","catch","char","class","const","constexpr","continue",
    "crate","def","default","defer","delete","do","double","else","enum","export",
    "extends","extern","false","final","finally","float","fn","for","from","func",
    "function","go","if","impl","import","in","inline","int","interface","is",
    "lambda","let","long","loop","match","mod","move","mut","namespace","new",
    "nil","none","None","not","null","nullptr","operator","or","package","private",
    "protected","pub","public","range","return","self","Self","short","signed",
    "sizeof","static","struct","super","switch","template","this","throw","trait",
    "true","True","False","try","type","typedef","typename","typeof","union",
    "unsigned","use","using","var","virtual","void","volatile","when","where",
    "while","with","yield","async","await","and","as","elif","except","global",
    "nonlocal","pass","raise","del","assert","print","bool","boolean","string",
    "number","any","unknown","never","readonly","declare","keyof","infer",
    "instanceof","satisfies","override","abstract","sealed","data","val","object",
    "fun","suspend","open","internal","companion","lateinit","init","get","set",
    "map","chan","select","fallthrough","goto","register","restrict","_Atomic",
    NULL
};

static const char *const KW_SQL[] = {
    "SELECT","FROM","WHERE","INSERT","INTO","VALUES","UPDATE","SET","DELETE",
    "CREATE","TABLE","DROP","ALTER","INDEX","JOIN","LEFT","RIGHT","INNER","OUTER",
    "ON","GROUP","BY","ORDER","HAVING","LIMIT","OFFSET","AS","AND","OR","NOT",
    "NULL","IS","IN","LIKE","BETWEEN","DISTINCT","UNION","ALL","CASE","WHEN",
    "THEN","ELSE","END","PRIMARY","KEY","FOREIGN","REFERENCES","DEFAULT","COUNT",
    "SUM","AVG","MIN","MAX","select","from","where","insert","into","values",
    "update","set","delete","create","table","join","on","and","or","not","null",
    "as","group","by","order","limit", NULL
};

static const char *const KW_SH[] = {
    "if","then","else","elif","fi","for","while","until","do","done","case","esac",
    "in","function","select","time","echo","export","local","readonly","return",
    "exit","cd","source","alias","unset","shift","test","printf","read","set",
    "trap","eval","exec","true","false", NULL
};

static int is_ident_start(int c) {
    return isalpha(c) || c == '_' || c == '$';
}

static int is_ident_char(int c) {
    return isalnum(c) || c == '_' || c == '$';
}

/* Scan a quoted string starting at s[i] (which is the opening quote).
 * Returns the index just past the closing quote (or len). */
static int scan_string(const char *s, int len, int i, int *had_close) {
    char q = s[i];
    int j = i + 1;
    while (j < len) {
        if (s[j] == '\\' && j + 1 < len) { j += 2; continue; }
        if (s[j] == q) { j++; if (had_close) *had_close = 1; return j; }
        j++;
    }
    if (had_close) *had_close = 0;
    return len;
}

static void highlight_code_line(CodeOut *co, const char *s, int len, LangKind lang, int *state) {
    int i = 0;
    int at_line_start = 1;

    if (lang == LANG_MARKDOWN) {
        int first = 0;
        while (first < len && s[first] == ' ') first++;
        if (first < len && s[first] == '#') {
            code_out_span(co, s, len, COL_CODE_KEYWORD);
            return;
        }
        while (i < len) {
            if (s[i] == '`') {
                int j = i + 1;
                while (j < len && s[j] != '`') j++;
                if (j < len) j++;
                code_out_span(co, s + i, j - i, COL_CODE_STRING);
                i = j;
            } else if ((s[i] == '*' || s[i] == '_') && i + 1 < len && s[i + 1] == s[i]) {
                int j = i + 2;
                while (j + 1 < len && !(s[j] == s[i] && s[j + 1] == s[i])) j++;
                if (j + 1 < len) j += 2; else j = len;
                code_out_span(co, s + i, j - i, COL_CODE_TYPE);
                i = j;
            } else if (s[i] == '[') {
                int j = i + 1;
                while (j < len && s[j] != ']') j++;
                if (j < len) j++;
                code_out_span(co, s + i, j - i, COL_CODE_FUNC);
                i = j;
            } else {
                int st = i;
                while (i < len && s[i] != '`' && s[i] != '[' &&
                       !((s[i] == '*' || s[i] == '_') && i + 1 < len && s[i + 1] == s[i]))
                    i++;
                if (i == st) i++;
                code_out_span(co, s + st, i - st, COL_CODE_TEXT);
            }
        }
        return;
    }

    if (lang == LANG_HTML) {
        while (i < len) {
            if (*state == 2) {
                int st = i;
                while (i + 2 < len && !(s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>')) i++;
                if (i + 2 < len) { i += 3; *state = 0; } else i = len;
                code_out_span(co, s + st, i - st, COL_CODE_COMMENT);
                continue;
            }
            if (s[i] == '<' && i + 3 < len && s[i + 1] == '!' && s[i + 2] == '-' && s[i + 3] == '-') {
                *state = 2;
                i += 2;
                continue;
            }
            if (s[i] == '<') {
                int st = i;
                int j = i + 1;
                int closing = 0;
                if (j < len && s[j] == '/') { closing = 1; j++; }
                int ns = j;
                while (j < len && (isalnum((unsigned char)s[j]) || s[j] == '-' || s[j] == ':' || s[j] == '_')) j++;
                int ne = j;
                code_out_span(co, s + st, ns - st, COL_CODE_PUNCT);
                if (ne > ns) code_out_span(co, s + ns, ne - ns, closing ? COL_CODE_TAG : COL_CODE_TAG);
                i = ne;
                /* attributes until '>' */
                while (i < len && s[i] != '>') {
                    if (s[i] == '"' || s[i] == '\'') {
                        int st2 = i;
                        i = scan_string(s, len, i, NULL);
                        code_out_span(co, s + st2, i - st2, COL_CODE_STRING);
                    } else if (isalpha((unsigned char)s[i]) || s[i] == '-' || s[i] == '_' || s[i] == ':') {
                        int st2 = i;
                        while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '-' || s[i] == '_' || s[i] == ':' || s[i] == '.')) i++;
                        code_out_span(co, s + st2, i - st2, COL_CODE_TYPE);
                    } else {
                        int st2 = i;
                        i++;
                        code_out_span(co, s + st2, 1, COL_CODE_PUNCT);
                    }
                }
                if (i < len) { code_out_span(co, s + i, 1, COL_CODE_PUNCT); i++; }
                at_line_start = 0;
                continue;
            }
            int st = i;
            while (i < len && s[i] != '<') i++;
            code_out_span(co, s + st, i - st, COL_CODE_TEXT);
        }
        return;
    }

    while (i < len) {
        unsigned char ch = (unsigned char)s[i];

        /* Multi-line C-style comment. */
        if (lang == LANG_CLIKE || lang == LANG_CSS || lang == LANG_SQL) {
            if (*state == 1) {
                int st = i;
                while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++;
                if (i + 1 < len) { i += 2; *state = 0; } else i = len;
                code_out_span(co, s + st, i - st, COL_CODE_COMMENT);
                continue;
            }
            if (ch == '/' && i + 1 < len && s[i + 1] == '*') {
                int st = i;
                i += 2;
                while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++;
                if (i + 1 < len) {
                    i += 2;
                } else {
                    *state = 1;
                    i = len;
                }
                code_out_span(co, s + st, i - st, COL_CODE_COMMENT);
                continue;
            }
        }

        /* Line comments. */
        int is_line_comment = 0;
        if (lang == LANG_CLIKE || lang == LANG_CSS) {
            if (ch == '/' && i + 1 < len && s[i + 1] == '/') is_line_comment = 1;
        } else if (lang == LANG_PYTHON || lang == LANG_SHELL || lang == LANG_YAML) {
            if (ch == '#') is_line_comment = 1;
        } else if (lang == LANG_SQL) {
            if (ch == '-' && i + 1 < len && s[i + 1] == '-') is_line_comment = 1;
        }
        if (is_line_comment) {
            code_out_span(co, s + i, len - i, COL_CODE_COMMENT);
            break;
        }

        /* Strings. */
        if (lang == LANG_PYTHON && (ch == '"' || ch == '\'')) {
            int triple = 0;
            if (i + 2 < len && s[i + 1] == ch && s[i + 2] == ch) triple = 1;
            int st = i;
            if (triple) {
                i += 3;
                while (i + 2 < len && !(s[i] == ch && s[i + 1] == ch && s[i + 2] == ch)) {
                    if (s[i] == '\\' && i + 1 < len) i += 2; else i++;
                }
                if (i + 2 < len) i += 3; else i = len;
            } else {
                i = scan_string(s, len, i, NULL);
            }
            code_out_span(co, s + st, i - st, COL_CODE_STRING);
            at_line_start = 0;
            continue;
        }
        if (ch == '"' || ch == '\'' ||
            (ch == '`' && (lang == LANG_CLIKE || lang == LANG_SHELL))) {
            int st = i;
            i = scan_string(s, len, i, NULL);
            uint32_t col = COL_CODE_STRING;
            if (lang == LANG_JSON && ch == '"') {
                int j = i;
                while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
                if (j < len && s[j] == ':') col = COL_CODE_FUNC;
            }
            code_out_span(co, s + st, i - st, col);
            at_line_start = 0;
            continue;
        }

        /* Shell variables. */
        if (lang == LANG_SHELL && ch == '$') {
            int st = i;
            i++;
            if (i < len && s[i] == '{') {
                while (i < len && s[i] != '}') i++;
                if (i < len) i++;
            } else if (i < len && (s[i] == '?' || s[i] == '#' || s[i] == '@' || s[i] == '*' ||
                                   s[i] == '$' || s[i] == '!')) {
                i++;
            } else {
                while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '_')) i++;
            }
            code_out_span(co, s + st, i - st, COL_CODE_NUMBER);
            at_line_start = 0;
            continue;
        }

        /* Numbers. */
        if (isdigit(ch) && !(i > 0 && (is_ident_char((unsigned char)s[i - 1])))) {
            int st = i;
            if (ch == '0' && i + 1 < len && (s[i + 1] == 'x' || s[i + 1] == 'X' ||
                                             s[i + 1] == 'b' || s[i + 1] == 'B')) {
                i += 2;
                while (i < len && (isxdigit((unsigned char)s[i]) || s[i] == '_')) i++;
            } else {
                while (i < len && (isdigit((unsigned char)s[i]) || s[i] == '_' || s[i] == '.')) i++;
                if (i < len && (s[i] == 'e' || s[i] == 'E')) {
                    i++;
                    if (i < len && (s[i] == '+' || s[i] == '-')) i++;
                    while (i < len && isdigit((unsigned char)s[i])) i++;
                }
                while (i < len && (s[i] == 'f' || s[i] == 'F' || s[i] == 'u' || s[i] == 'U' ||
                                   s[i] == 'l' || s[i] == 'L' || (lang == LANG_CSS && (s[i] == 'p' || s[i] == 'x' || s[i] == 'e' || s[i] == 'm' || s[i] == 'r' || s[i] == 'v' || s[i] == 'h' || s[i] == '%'))))
                    i++;
            }
            code_out_span(co, s + st, i - st, COL_CODE_NUMBER);
            at_line_start = 0;
            continue;
        }

        /* CSS hex colour or id selector. */
        if (lang == LANG_CSS && ch == '#') {
            int st = i;
            i++;
            while (i < len && (isxdigit((unsigned char)s[i]) || isalpha((unsigned char)s[i]) || s[i] == '-' || s[i] == '_')) i++;
            code_out_span(co, s + st, i - st, COL_CODE_NUMBER);
            at_line_start = 0;
            continue;
        }

        /* Identifiers / keywords. */
        if (isalpha(ch) || ch == '_' || (lang == LANG_CSS && ch == '@') ||
            (lang == LANG_CLIKE && ch == '#')) {
            int st = i;
            i++;
            while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '-' ||
                               (lang == LANG_CSS && s[i] == '-')))
                i++;
            int wlen = i - st;
            const char *w = s + st;
            uint32_t col = COL_CODE_TEXT;
            if (lang == LANG_CSS) {
                int j = i;
                while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
                if (w[0] == '@') col = COL_CODE_KEYWORD;
                else if (j < len && s[j] == ':') col = COL_CODE_FUNC;
                else col = COL_CODE_TYPE;
            } else if (lang == LANG_SQL) {
                if (word_in(w, wlen, KW_SQL)) col = COL_CODE_KEYWORD;
                else if (i < len && s[i] == '(') col = COL_CODE_FUNC;
            } else if (lang == LANG_SHELL) {
                if (word_in(w, wlen, KW_SH)) col = COL_CODE_KEYWORD;
                else if (at_line_start) col = COL_CODE_FUNC;
                else if (i < len && s[i] == '=') col = COL_CODE_TYPE;
            } else if (lang == LANG_YAML) {
                int j = i;
                while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
                if (j < len && s[j] == ':') col = COL_CODE_FUNC;
                else if (wlen == 4 && memcmp(w, "true", 4) == 0) col = COL_CODE_KEYWORD;
                else if (wlen == 5 && memcmp(w, "false", 5) == 0) col = COL_CODE_KEYWORD;
                else if (wlen == 4 && memcmp(w, "null", 4) == 0) col = COL_CODE_KEYWORD;
                else if (wlen == 1 && (w[0] == 'y' || w[0] == 'n')) col = COL_CODE_KEYWORD;
            } else if (lang == LANG_JSON) {
                if ((wlen == 4 && memcmp(w, "true", 4) == 0) ||
                    (wlen == 5 && memcmp(w, "false", 5) == 0) ||
                    (wlen == 4 && memcmp(w, "null", 4) == 0))
                    col = COL_CODE_KEYWORD;
            } else {
                if (word_in(w, wlen, KW_CLIKE)) col = COL_CODE_KEYWORD;
                else if (i < len && s[i] == '(') col = COL_CODE_FUNC;
                else if (isupper((unsigned char)w[0])) col = COL_CODE_TYPE;
            }
            code_out_span(co, s + st, i - st, col);
            at_line_start = 0;
            continue;
        }

        /* Punctuation and whitespace. */
        if (ch == ' ' || ch == '\t') {
            int st = i;
            while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
            code_out_span(co, s + st, i - st, COL_CODE_TEXT);
            continue;
        }
        /* Non-ASCII text: keep multi-byte UTF-8 sequences whole. */
        if (ch >= 0x80) {
            int st = i;
            while (i < len && (unsigned char)s[i] >= 0x80) i++;
            code_out_span(co, s + st, i - st, COL_CODE_TEXT);
            at_line_start = 0;
            continue;
        }
        if (lang == LANG_CLIKE || lang == LANG_JSON || lang == LANG_CSS ||
            lang == LANG_SQL || lang == LANG_PYTHON) {
            code_out_span(co, s + i, 1, COL_CODE_PUNCT);
        } else {
            code_out_span(co, s + i, 1, COL_CODE_TEXT);
        }
        i++;
        at_line_start = 0;
    }
}

/* Expand tabs to 4-column stops. Caller frees the result. */
static char *expand_tabs_alloc(const char *src, int len, int *out_len) {
    size_t cap = (size_t)len * 4 + 16;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    int col = 0, o = 0;
    for (int i = 0; i < len; i++) {
        if (src[i] == '\t') {
            int n = 4 - (col % 4);
            for (int k = 0; k < n; k++) out[o++] = ' ';
            col += n;
        } else {
            out[o++] = src[i];
            if (src[i] == '\n') col = 0;
            else if (((unsigned char)src[i] & 0xC0) != 0x80) col++; /* per character, not byte */
        }
    }
    out[o] = '\0';
    *out_len = o;
    return out;
}

/* ------------------------------------------------------------------ */
/* Block layout                                                        */
/* ------------------------------------------------------------------ */

static void layout_block(Ctx *c, const MdBlock *b);
static void layout_blocks(Ctx *c, const MdBlock *b);

static float gap_before(Ctx *c, MdBlockKind kind, int level) {
    float z = c->zoom;
    if (!c->has_prev) return 0.0f;
    MdBlockKind p = c->prev;
    switch (kind) {
    case MD_BLOCK_HEADING:
        if (p == MD_BLOCK_HEADING) return 18.0f * z;
        if (level <= 1) return 36.0f * z;
        if (level == 2) return 34.0f * z;
        if (level == 3) return 26.0f * z;
        if (level == 4) return 20.0f * z;
        return 16.0f * z;
    case MD_BLOCK_PARAGRAPH:
        if (p == MD_BLOCK_HEADING) return 0.0f;
        if (p == MD_BLOCK_LIST) return 12.0f * z;
        if (p == MD_BLOCK_HR) return 14.0f * z;
        return 15.0f * z;
    case MD_BLOCK_CODE:
        return (p == MD_BLOCK_HEADING) ? 4.0f * z : (p == MD_BLOCK_CODE ? 16.0f * z : 16.0f * z);
    case MD_BLOCK_QUOTE:
        return (p == MD_BLOCK_HEADING) ? 4.0f * z : 16.0f * z;
    case MD_BLOCK_LIST:
        if (p == MD_BLOCK_HEADING) return 2.0f * z;
        if (p == MD_BLOCK_LIST) return 12.0f * z;
        return 6.0f * z;
    case MD_BLOCK_TABLE:
        return (p == MD_BLOCK_HEADING) ? 6.0f * z : 16.0f * z;
    case MD_BLOCK_HR:
        return 24.0f * z;
    default:
        return 0.0f;
    }
}

static void layout_blocks(Ctx *c, const MdBlock *b) {
    for (const MdBlock *cur = b; cur; cur = cur->next) {
        layout_block(c, cur);
    }
}

static void layout_heading(Ctx *c, const MdBlock *b) {
    float z = c->zoom;
    int lvl = clampi(b->level, 1, 6);
    FontFace face;
    int px, lh;
    uint32_t color = c->th->ink;
    float tracking = 0.0f;
    switch (lvl) {
    case 1:
        face = FONT_SERIF_BOLD;
        px = (int)floorf(34.0f * z + 0.5f);
        lh = (int)floorf(44.0f * z + 0.5f);
        tracking = -0.2f * z;
        break;
    case 2:
        face = FONT_SANS_BOLD;
        px = (int)floorf(24.0f * z + 0.5f);
        lh = (int)floorf(33.0f * z + 0.5f);
        tracking = -0.2f * z;
        break;
    case 3:
        face = FONT_SANS_BOLD;
        px = (int)floorf(19.5f * z + 0.5f);
        lh = (int)floorf(28.0f * z + 0.5f);
        break;
    case 4:
        face = FONT_SANS_BOLD;
        px = (int)floorf(17.0f * z + 0.5f);
        lh = (int)floorf(25.0f * z + 0.5f);
        break;
    case 5:
        face = FONT_SANS_BOLD;
        px = (int)floorf(15.0f * z + 0.5f);
        lh = (int)floorf(22.0f * z + 0.5f);
        color = c->th->ink_soft;
        break;
    default:
        face = FONT_SANS_BOLD;
        px = (int)floorf(14.0f * z + 0.5f);
        lh = (int)floorf(21.0f * z + 0.5f);
        color = c->th->muted;
        break;
    }
    float top = c->y;
    InlineSpec sp = make_spec(c, face, px, lh, color, 0);
    float h = inline_emit(c, b->inlines, c->x, c->w, top, &sp, 1);
    if (h <= 0.0f) h = (float)lh;
    c->y = top + h;

    if (lvl <= 3) {
        char buf[512];
        md_plain_text(b->inlines, buf, sizeof(buf));
        char *q = buf;
        while (*q == ' ' || *q == '\t' || *q == '\n') q++;
        size_t n = strlen(q);
        while (n > 0 && (q[n - 1] == ' ' || q[n - 1] == '\n' || q[n - 1] == '\t')) q[--n] = '\0';
        toc_add(c->lay, q, b->anchor, lvl, top);
    }

    switch (lvl) {
    case 1: c->y += 14.0f * z; break;
    case 2:
        emit_rect(c->lay, c->x, c->y + 7.0f * z, c->w, 1.0f, 0.0f, c->th->border, 1.0f, 0, 0.0f);
        c->y += 18.0f * z;
        break;
    case 3: c->y += 8.0f * z; break;
    case 4: c->y += 6.0f * z; break;
    default: c->y += 4.0f * z; break;
    }
}

/* Detect a paragraph that consists of a single image (optionally linked). */
typedef struct {
    const MdInline *img;
    const char *link_url;
} SingleImage;

static int scan_single_image(const MdInline *in, SingleImage *out) {
    const MdInline *img = NULL;
    int found = 0;
    for (const MdInline *n = in; n; n = n->next) {
        if (n->kind == MD_IN_TEXT) {
            if (!is_blank_text(n->text)) return 0;
            continue;
        }
        if (n->kind == MD_IN_BREAK) continue;
        if (n->kind == MD_IN_IMAGE) {
            if (found) return 0;
            img = n;
            found = 1;
            continue;
        }
        if (n->kind == MD_IN_LINK) {
            SingleImage sub;
            if (!scan_single_image(n->children, &sub)) return 0;
            if (found) return 0;
            img = sub.img;
            found = 1;
            out->link_url = n->url;
            continue;
        }
        return 0;
    }
    if (!found) return 0;
    out->img = img;
    return 1;
}

static void percent_decode(const char *src, char *dst, size_t cap) {
    size_t o = 0;
    for (size_t i = 0; src[i] && o + 1 < cap; i++) {
        if (src[i] == '%' && isxdigit((unsigned char)src[i + 1]) &&
            isxdigit((unsigned char)src[i + 2])) {
            int hi = isdigit((unsigned char)src[i + 1]) ? src[i + 1] - '0'
                     : (tolower((unsigned char)src[i + 1]) - 'a' + 10);
            int lo = isdigit((unsigned char)src[i + 2]) ? src[i + 2] - '0'
                     : (tolower((unsigned char)src[i + 2]) - 'a' + 10);
            dst[o++] = (char)((hi << 4) | lo);
            i += 2;
        } else {
            dst[o++] = src[i];
        }
    }
    dst[o] = '\0';
}

/* Load a local image; returns malloc'ed RGBA pixels (also registered in the
 * layout) and sets dimensions. Returns NULL for remote/unsupported/failed. */
static uint8_t *load_image(Ctx *c, const char *url, int *iw, int *ih) {
    *iw = 0; *ih = 0;
    if (!url || !url[0]) return NULL;
    if (strncmp(url, "http://", 7) == 0 || strncmp(url, "https://", 8) == 0 ||
        strncmp(url, "data:", 5) == 0 || strncmp(url, "//", 2) == 0)
        return NULL;
    const char *p = url;
    if (strncmp(p, "file://", 7) == 0) p += 7;
    char decoded[1024];
    percent_decode(p, decoded, sizeof(decoded));
    char path[2048];
    if (decoded[0] == '/') {
        snprintf(path, sizeof(path), "%s", decoded);
    } else if (c->base_dir && c->base_dir[0]) {
        snprintf(path, sizeof(path), "%s/%s", c->base_dir, decoded);
    } else {
        snprintf(path, sizeof(path), "%s", decoded);
    }
    int w = 0, h = 0, n = 0;
    unsigned char *pix = stbi_load(path, &w, &h, &n, 4);
    if (!pix || w <= 0 || h <= 0) return NULL;
    if (image_register(c->lay, (uint8_t *)pix) != 0) {
        stbi_image_free(pix);
        return NULL;
    }
    *iw = w; *ih = h;
    return (uint8_t *)pix;
}

static void layout_image_block(Ctx *c, const MdBlock *b, const SingleImage *si) {
    float z = c->zoom;
    const MdInline *img = si->img;
    char alt[512];
    md_plain_text(img->children, alt, sizeof(alt));
    for (char *q = alt; *q; q++) {
        if (*q == '\n' || *q == '\r' || *q == '\t') *q = ' ';
    }
    const char *link_url = si->link_url ? si->link_url : img->url;
    int iw = 0, ih = 0;
    uint8_t *pix = load_image(c, img->url, &iw, &ih);
    float top = c->y;

    if (pix && iw > 0 && ih > 0) {
        float max_h = 460.0f * z;
        float bw = (float)iw, bh = (float)ih;
        if (bw > c->w) { bh *= c->w / bw; bw = c->w; }
        if (bh > max_h) { bw *= max_h / bh; bh = max_h; }
        if (bw < 24.0f) bw = 24.0f;
        if (bh < 24.0f) bh = 24.0f;
        float bx = c->x + floorf((c->w - bw) * 0.5f + 0.5f);
        emit_image(c->lay, bx, top, bw, bh, 12.0f * z, pix, iw, ih, 1.0f);
        emit_rect(c->lay, bx, top, bw, bh, 12.0f * z, c->th->border, 0.85f, 1, 1.0f);
        if (link_url && link_url[0])
            link_add(c->lay, link_url, bx, top, bw, bh);
        c->y = top + bh;
    } else {
        float ph = 116.0f * z;
        uint32_t bg = gfx_mix(c->th->card, c->th->accent_soft, c->th->dark ? 0.75f : 0.6f);
        emit_rect(c->lay, c->x, top, c->w, ph, 12.0f * z, bg, 1.0f, 0, 0.0f);
        emit_rect(c->lay, c->x, top, c->w, ph, 12.0f * z, c->th->border, 0.9f, 1, 1.0f);
        int lpx = (int)floorf(10.5f * z + 0.5f);
        const char *lab = "IMAGE";
        int labw = (int)gfx_text_width(FONT_SANS_BOLD, lpx, lab, 5, 1.8f * z);
        emit_text(c->lay, c->x + (c->w - (float)labw) * 0.5f, top + 27.0f * z,
                  FONT_SANS_BOLD, lpx, c->th->accent, 1.0f, lab, 5, 1.8f * z, 0, 0);
        const char *alt_fit = alt[0] ? alt : "Untitled image";
        int alen = 0;
        const char *alt_show = fit_text(c->lay, FONT_SANS_BOLD, (int)floorf(15.0f * z + 0.5f),
                                        alt_fit, c->w - 48.0f * z, 0.0f, &alen);
        if (!alt_show) { alt_show = alt_fit; alen = (int)strlen(alt_fit); }
        float aw = gfx_text_width(FONT_SANS_BOLD, (int)floorf(15.0f * z + 0.5f), alt_show, (size_t)alen, 0.0f);
        emit_text(c->lay, c->x + (c->w - aw) * 0.5f, top + 55.0f * z,
                  FONT_SANS_BOLD, (int)floorf(15.0f * z + 0.5f), c->th->ink, 1.0f,
                  alt_show, alen, 0.0f, 0, 0);
        const char *url_txt = img->url ? img->url : "";
        int ulen = 0;
        const char *u_show = fit_text(c->lay, FONT_MONO, (int)floorf(12.0f * z + 0.5f),
                                      url_txt, c->w - 48.0f * z, 0.0f, &ulen);
        if (!u_show) { u_show = url_txt; ulen = (int)strlen(url_txt); }
        float uw = gfx_text_width(FONT_MONO, (int)floorf(12.0f * z + 0.5f), u_show, (size_t)ulen, 0.0f);
        emit_text(c->lay, c->x + (c->w - uw) * 0.5f, top + 79.0f * z,
                  FONT_MONO, (int)floorf(12.0f * z + 0.5f), c->th->muted, 1.0f,
                  u_show, ulen, 0.0f, 0, 0);
        if (link_url && link_url[0])
            link_add(c->lay, link_url, c->x, top, c->w, ph);
        c->y = top + ph;
    }
    (void)b;
    c->has_prev = 1;
    c->prev = MD_BLOCK_PARAGRAPH;
}

static void layout_paragraph(Ctx *c, const MdBlock *b) {
    SingleImage si;
    memset(&si, 0, sizeof(si));
    if (b->inlines && scan_single_image(b->inlines, &si) && si.img) {
        layout_image_block(c, b, &si);
        return;
    }
    float z = c->zoom;
    int is_lead = b->next == NULL && c->has_prev && c->prev == MD_BLOCK_HEADING &&
                  c->list_depth == 0;
    (void)is_lead;
    int px = (int)floorf(16.0f * z + 0.5f);
    int lh = (int)floorf(27.0f * z + 0.5f);
    uint32_t color = c->th->ink_soft;
    InlineSpec sp = make_spec(c, FONT_SANS, px, lh, color, 0);
    float top = c->y;
    float h = inline_emit(c, b->inlines, c->x, c->w, top, &sp, 0);
    c->y = top + h;
    if (h <= 0.0f) c->y += (float)lh * 0.5f;
}

static void layout_hr(Ctx *c) {
    float z = c->zoom;
    float y = c->y;
    emit_rect(c->lay, c->x, y, c->w, 1.0f, 0.0f, c->th->border, 1.0f, 0, 0.0f);
    float pill_w = 34.0f * z;
    emit_rect(c->lay, c->x + (c->w - pill_w) * 0.5f, y - 1.5f * z, pill_w, 4.0f * z,
              2.0f * z, c->th->accent, 0.85f, 0, 0.0f);
    c->y = y + 6.0f * z;
}

static void layout_quote(Ctx *c, const MdBlock *b) {
    float z = c->zoom;
    float pad_l = 24.0f * z, pad_r = 20.0f * z, pad_t = 12.0f * z, pad_b = 14.0f * z;
    int mark = c->lay->nops;
    float oy = c->y;
    Ctx inner = *c;
    inner.x = c->x + pad_l;
    inner.w = c->w - pad_l - pad_r;
    inner.y = oy + pad_t;
    inner.has_prev = 0;
    inner.prev = MD_BLOCK_PARAGRAPH;
    inner.list_depth = c->list_depth;
    if (inner.w < 60.0f) inner.w = 60.0f;
    layout_blocks(&inner, b->children);
    float ih = inner.y - (oy + pad_t);
    float total = pad_t + ih + pad_b;
    insert_rect(c->lay, mark, c->x, oy, c->w, total, 12.0f * z, c->th->quote_bg, 1.0f, 0, 0.0f);
    insert_rect(c->lay, mark + 1, c->x, oy + 12.0f * z, 3.0f * z, total - 24.0f * z,
                1.5f * z, c->th->accent, 0.9f, 0, 0.0f);
    c->y = oy + total;
}

static void layout_list(Ctx *c, const MdBlock *b) {
    float z = c->zoom;
    int depth = c->list_depth;
    float lh = (float)(int)floorf(27.0f * z + 0.5f);
    int ascent = font_ascent(FONT_SANS, (int)floorf(16.0f * z + 0.5f));
    int ordered = b->ordered;
    int number = b->start > 0 ? b->start : 1;
    int idx = 0;
    for (const MdBlock *item = b->children; item; item = item->next, idx++) {
        if (item->kind != MD_BLOCK_LIST_ITEM) continue;
        float item_top = c->y;
        int is_task = item->task >= 0;
        float marker_w;
        if (is_task) marker_w = 27.0f * z;
        else if (ordered) marker_w = 34.0f * z;
        else marker_w = 24.0f * z;

        Ctx inner = *c;
        inner.x = c->x + marker_w;
        inner.w = c->w - marker_w;
        inner.y = item_top;
        inner.has_prev = 0;
        inner.prev = MD_BLOCK_PARAGRAPH;
        inner.list_depth = depth + 1;
        if (inner.w < 60.0f) inner.w = 60.0f;
        layout_blocks(&inner, item->children);
        float ih = inner.y - item_top;
        if (ih <= 0.0f) ih = lh;
        float first_line_mid = item_top + lh * 0.5f;
        int first_px = (int)floorf(16.0f * z + 0.5f);
        int first_ascent = font_ascent(FONT_SANS, first_px);
        float first_baseline = item_top + (float)first_ascent;

        if (is_task) {
            float box = 17.0f * z;
            float bx = c->x + 1.0f * z;
            float by = first_line_mid - box * 0.5f;
            if (item->task == 1) {
                emit_rect(c->lay, bx, by, box, box, 5.0f * z, c->th->accent, 1.0f, 0, 0.0f);
                int cpx = (int)floorf(12.5f * z + 0.5f);
                if (cpx < 8) cpx = 8;
                static const char check[] = "\xE2\x9C\x93";
                float tw = gfx_text_width(FONT_SANS_BOLD, cpx, check, 3, 0.0f);
                float base = floorf(by + box * 0.5f + (float)font_ascent(FONT_SANS_BOLD, cpx) * 0.5f - 1.0f * z + 0.5f);
                emit_text(c->lay, bx + (box - tw) * 0.5f, base, FONT_SANS_BOLD, cpx, 0xFFFDF8,
                          1.0f, check, 3, 0.0f, 0, 0);
            } else {
                emit_rect(c->lay, bx, by, box, box, 5.0f * z, c->th->faint, 0.55f, 1, 1.5f * z);
            }
        } else if (ordered) {
            char num[24];
            snprintf(num, sizeof(num), "%d.", number + idx);
            int mpx = (int)floorf(15.0f * z + 0.5f);
            char *owned = lay_strdup(c->lay, num);
            if (owned) {
                float mw = gfx_text_width(FONT_SANS_BOLD, mpx, owned, strlen(owned), 0.0f);
                float mx = c->x + marker_w - 11.0f * z - mw;
                if (mx < c->x) mx = c->x;
                emit_text(c->lay, mx, first_baseline, FONT_SANS_BOLD, mpx, c->th->accent,
                          1.0f, owned, (int)strlen(owned), 0.0f, 0, 0);
            }
        } else {
            float bcx = c->x + 7.0f * z;
            float bcy = first_line_mid;
            if (depth % 3 == 0) {
                float d = 6.0f * z;
                emit_rect(c->lay, bcx - d * 0.5f, bcy - d * 0.5f, d, d, d * 0.5f,
                          c->th->accent, 1.0f, 0, 0.0f);
            } else if (depth % 3 == 1) {
                float d = 7.0f * z;
                emit_rect(c->lay, bcx - d * 0.5f, bcy - d * 0.5f, d, d, d * 0.5f,
                          c->th->accent, 0.85f, 1, 1.6f * z);
            } else {
                float d = 5.0f * z;
                emit_rect(c->lay, bcx - d * 0.5f, bcy - d * 0.5f, d, d, 1.2f * z,
                          c->th->accent, 0.85f, 0, 0.0f);
            }
        }
        c->y = item_top + ih;
        float gap = b->tight ? 7.0f * z : 15.0f * z;
        if (item->next) c->y += gap;
    }
    (void)ascent;
}

static void layout_code_block(Ctx *c, const MdBlock *b) {
    float z = c->zoom;
    int mark = c->lay->nops;
    float x = c->x, w = c->w, oy = c->y;
    float header_h = 35.0f * z;
    float pad_x = 19.0f * z, pad_top = 13.0f * z, pad_bottom = 15.0f * z;
    int px = (int)floorf(14.0f * z + 0.5f);
    if (px < 10) px = 10;
    float lh = floorf(22.0f * z + 0.5f);
    float text_top = oy + header_h + pad_top;
    const char *code = b->text ? b->text : "";
    int clen = (int)strlen(code);
    int elen = 0;
    char *expanded = expand_tabs_alloc(code, clen, &elen);
    if (!expanded) { expanded = lay_strdup(c->lay, code); elen = (int)strlen(code); }
    else {
        /* move into layout-owned memory so it lives as long as text ops need it */
        char *owned = lay_strndup(c->lay, expanded, (size_t)elen);
        free(expanded);
        expanded = (char *)owned;
        elen = expanded ? (int)strlen(expanded) : 0;
    }
    if (!expanded) { expanded = ""; elen = 0; }

    LangKind lang = lang_from_info(b->info);
    int state = 0;
    CodeOut co;
    memset(&co, 0, sizeof(co));
    co.c = c;
    co.x0 = x + pad_x;
    co.avail = w - 2.0f * pad_x;
    if (co.avail < 40.0f) co.avail = 40.0f;
    co.text_top = text_top;
    co.lh = lh;
    co.px = px;
    co.ascent = (float)font_ascent(FONT_MONO, px);
    co.face = FONT_MONO;
    float cx = co.x0;
    int line = 0;
    co.x = &cx;
    co.line = &line;
    int pos = 0;
    /* iterate source lines, including a trailing empty line */
    for (;;) {
        int start = pos;
        while (pos < elen && expanded[pos] != '\n') pos++;
        int llen = pos - start;
        /* expanded is owned by the layout, so text ops can point into it. */
        highlight_code_line(&co, expanded + start, llen, lang, &state);
        if (pos >= elen) break;
        pos++; /* skip newline */
        line++;
        cx = co.x0;
        co.x = &cx;
        /* co.line already points to line */
    }
    int nlines = line + 1;
    float code_h = (float)nlines * lh;
    float total_h = header_h + pad_top + code_h + pad_bottom;

    /* Insert panel background before the text ops. */
    insert_rect(c->lay, mark, x, oy, w, total_h, 13.0f * z, c->th->code_panel, 1.0f, 0, 0.0f);
    insert_rect(c->lay, mark + 1, x, oy, w, total_h, 13.0f * z, c->th->code_border, 0.9f, 1, 1.0f);
    insert_rect(c->lay, mark + 2, x + 1.0f, oy + 1.0f, w - 2.0f, header_h + 12.0f * z,
                12.0f * z, c->th->code_header, 1.0f, 0, 0.0f);
    insert_rect(c->lay, mark + 3, x + 1.0f, oy + header_h - 12.0f * z + 1.0f, w - 2.0f,
                12.0f * z - 1.0f, 0.0f, c->th->code_header, 1.0f, 0, 0.0f);
    insert_rect(c->lay, mark + 4, x + 1.0f, oy + header_h, w - 2.0f, 1.0f, 0.0f,
                c->th->code_border, 0.9f, 0, 0.0f);

    /* Header: traffic-light dots and language label. */
    float dot_d = 8.5f * z;
    float dot_y = oy + header_h * 0.5f - dot_d * 0.5f;
    static const uint32_t dot_cols[3] = { 0xE46A5C, 0xE4B34A, 0x5BBF73 };
    for (int i = 0; i < 3; i++) {
        emit_rect(c->lay, x + (19.0f + (float)i * 14.5f) * z, dot_y, dot_d, dot_d,
                  dot_d * 0.5f, dot_cols[i], 0.95f, 0, 0.0f);
    }
    char langbuf[24];
    const char *info = (b->info && b->info[0]) ? b->info : "TEXT";
    int li = 0;
    for (; info[li] && li < 15; li++) langbuf[li] = (char)toupper((unsigned char)info[li]);
    langbuf[li] = '\0';
    char *lang_owned = lay_strndup(c->lay, langbuf, (size_t)li);
    int lpx = (int)floorf(10.5f * z + 0.5f);
    if (lpx < 8) lpx = 8;
    float track = 1.5f * z;
    float lw = gfx_text_width(FONT_MONO_BOLD, lpx, langbuf, (size_t)li, track);
    if (lang_owned) {
        emit_text(c->lay, x + w - 18.0f * z - lw,
                  floorf(oy + header_h * 0.5f + (float)lpx * 0.36f + 0.5f),
                  FONT_MONO_BOLD, lpx, c->th->code_muted, 1.0f, lang_owned, li, track, 0, 0);
    }
    (void)state;
    c->y = oy + total_h;
}

static void layout_table(Ctx *c, const MdBlock *b) {
    MdTable *t = b->table;
    if (!t || t->ncols <= 0) return;
    float z = c->zoom;
    int ncols = t->ncols;
    int nrows = t->nrows + 1; /* including header */
    int cpx = (int)floorf(14.0f * z + 0.5f);
    if (cpx < 10) cpx = 10;
    int clh = (int)floorf(22.0f * z + 0.5f);
    float cell_pad_x = 14.0f * z;
    float cell_pad_y = 10.0f * z;
    float avail = c->w;
    if (avail < 80.0f) avail = 80.0f;

    float *nat = (float *)calloc((size_t)ncols, sizeof(float));
    float *mn = (float *)calloc((size_t)ncols, sizeof(float));
    float *colw = (float *)calloc((size_t)ncols, sizeof(float));
    float *rowh = (float *)calloc((size_t)nrows, sizeof(float));
    float *colx = (float *)calloc((size_t)ncols, sizeof(float));
    if (!nat || !mn || !colw || !rowh || !colx) {
        free(nat); free(mn); free(colw); free(rowh); free(colx);
        return;
    }
    for (int r = 0; r < nrows; r++) {
        int hdr = r == 0;
        FontFace face = hdr ? FONT_SANS_BOLD : FONT_SANS;
        uint32_t color = hdr ? c->th->ink : c->th->ink_soft;
        MdAlign align = t->align ? t->align[0] : MD_ALIGN_LEFT;
        float maxh = 0.0f;
        for (int col = 0; col < ncols; col++) {
            MdTableCell *cell = &t->cells[(size_t)r * (size_t)ncols + (size_t)col];
            align = t->align ? t->align[col] : MD_ALIGN_LEFT;
            InlineSpec sp = make_spec(c, face, cpx, clh, color, (int)align);
            float nw = 0.0f, mw = 0.0f;
            inline_measure(c, cell->inlines, &sp, &nw, &mw);
            nw += 2.0f * cell_pad_x;
            mw += 2.0f * cell_pad_x;
            if (nw < 56.0f) nw = 56.0f;
            if (mw < 56.0f) mw = 56.0f;
            if (mw > nw) mw = nw;
            if (nw > nat[col]) nat[col] = nw;
            if (mw > mn[col]) mn[col] = mw;
        }
        (void)align;
        (void)maxh;
    }

    float sum_nat = 0.0f, sum_min = 0.0f;
    for (int col = 0; col < ncols; col++) {
        if (mn[col] > nat[col]) mn[col] = nat[col];
        sum_nat += nat[col];
        sum_min += mn[col];
    }
    if (sum_min > avail) {
        float sc = avail / sum_min;
        for (int col = 0; col < ncols; col++) colw[col] = mn[col] * sc;
    } else if (sum_nat <= avail) {
        float extra = avail - sum_nat;
        for (int col = 0; col < ncols; col++) {
            float share = sum_nat > 0.0f ? nat[col] / sum_nat : 1.0f / (float)ncols;
            colw[col] = nat[col] + extra * share;
        }
    } else {
        for (int col = 0; col < ncols; col++) colw[col] = nat[col];
        float excess = sum_nat - avail;
        for (int guard = 0; guard < 1000 && excess > 0.05f; guard++) {
            int best = -1;
            float best_flex = 0.0f;
            for (int col = 0; col < ncols; col++) {
                float flex = colw[col] - mn[col];
                if (flex > best_flex + 0.01f) { best_flex = flex; best = col; }
            }
            if (best < 0) break;
            float take = excess < best_flex ? excess : best_flex;
            colw[best] -= take;
            excess -= take;
        }
    }
    float table_w = 0.0f;
    for (int col = 0; col < ncols; col++) {
        colx[col] = table_w;
        table_w += colw[col];
    }
    if (table_w > avail) table_w = avail;

    /* Row heights. */
    float total_h = 0.0f;
    for (int r = 0; r < nrows; r++) {
        int hdr = r == 0;
        FontFace face = hdr ? FONT_SANS_BOLD : FONT_SANS;
        uint32_t color = hdr ? c->th->ink : c->th->ink_soft;
        float maxh = (float)clh;
        for (int col = 0; col < ncols; col++) {
            MdTableCell *cell = &t->cells[(size_t)r * (size_t)ncols + (size_t)col];
            InlineSpec sp = make_spec(c, face, cpx, clh, color,
                                      t->align ? (int)t->align[col] : 0);
            float cw = colw[col] - 2.0f * cell_pad_x;
            if (cw < 16.0f) cw = 16.0f;
            float ch = inline_height(c, cell->inlines, &sp, cw);
            if (ch > maxh) maxh = ch;
        }
        rowh[r] = maxh + 2.0f * cell_pad_y;
        total_h += rowh[r];
    }

    float x = c->x, oy = c->y;
    /* Structure: header fill, separators, outer border. */
    float hh = rowh[0];
    emit_rect(c->lay, x + 1.0f, oy + 1.0f, table_w - 2.0f, hh + 10.0f, 10.0f * z,
              c->th->table_head, 1.0f, 0, 0.0f);
    emit_rect(c->lay, x + 1.0f, oy + 1.0f + hh - 10.0f * z, table_w - 2.0f,
              10.0f * z, 0.0f, c->th->table_head, 1.0f, 0, 0.0f);
    float ry = oy + hh;
    for (int r = 0; r < nrows - 1; r++) {
        emit_rect(c->lay, x + 1.0f, ry, table_w - 2.0f, 1.0f, 0.0f, c->th->border, 0.85f, 0, 0.0f);
        ry += rowh[r + 1];
    }
    emit_rect(c->lay, x, oy, table_w, total_h, 10.0f * z, c->th->border, 0.95f, 1, 1.0f);

    /* Cell content. */
    float top = oy;
    for (int r = 0; r < nrows; r++) {
        int hdr = r == 0;
        FontFace face = hdr ? FONT_SANS_BOLD : FONT_SANS;
        uint32_t color = hdr ? c->th->ink : c->th->ink_soft;
        for (int col = 0; col < ncols; col++) {
            if (t->align && t->align[col] == MD_ALIGN_CENTER) color = color;
            MdTableCell *cell = &t->cells[(size_t)r * (size_t)ncols + (size_t)col];
            InlineSpec sp = make_spec(c, face, cpx, clh, color,
                                      t->align ? (int)t->align[col] : 0);
            float cw = colw[col] - 2.0f * cell_pad_x;
            if (cw < 16.0f) cw = 16.0f;
            inline_emit(c, cell->inlines, x + colx[col] + cell_pad_x, cw,
                        top + cell_pad_y, &sp, 0);
        }
        top += rowh[r];
    }
    c->y = oy + total_h;
    free(nat); free(mn); free(colw); free(rowh); free(colx);
}

static void layout_block(Ctx *c, const MdBlock *b) {
    if (!b) return;
    float z = c->zoom;
    if (b->kind == MD_BLOCK_HEADING || b->kind == MD_BLOCK_PARAGRAPH ||
        b->kind == MD_BLOCK_CODE || b->kind == MD_BLOCK_QUOTE ||
        b->kind == MD_BLOCK_LIST || b->kind == MD_BLOCK_HR ||
        b->kind == MD_BLOCK_TABLE) {
        float gap = gap_before(c, b->kind, b->level);
        c->y += gap;
        /* Headings have trailing space already; lists hug preceding headings. */
        if (b->kind == MD_BLOCK_LIST && c->has_prev && c->prev == MD_BLOCK_HEADING) {
            /* no extra gap */
        }
    }
    switch (b->kind) {
    case MD_BLOCK_HEADING: layout_heading(c, b); break;
    case MD_BLOCK_PARAGRAPH: layout_paragraph(c, b); break;
    case MD_BLOCK_CODE: layout_code_block(c, b); break;
    case MD_BLOCK_QUOTE: layout_quote(c, b); break;
    case MD_BLOCK_LIST: layout_list(c, b); break;
    case MD_BLOCK_HR: layout_hr(c); break;
    case MD_BLOCK_TABLE: layout_table(c, b); break;
    default: return;
    }
    c->has_prev = 1;
    c->prev = b->kind;
    (void)z;
}

/* ------------------------------------------------------------------ */
/* Document entry                                                      */
/* ------------------------------------------------------------------ */

int layout_build(Layout *lay, const MdDoc *doc, const Theme *th,
                 const char *base_dir, float card_width, float zoom) {
    if (!lay || !doc || !th) return -1;
    layout_init(lay);
    if (card_width < 200.0f) card_width = 200.0f;
    if (zoom < 0.7f) zoom = 0.7f;
    if (zoom > 1.8f) zoom = 1.8f;
    float z = zoom;
    float pad_x = card_width >= 700.0f ? 58.0f : (card_width >= 520.0f ? 40.0f : 26.0f);
    lay->width = card_width;
    lay->pad_x = pad_x;
    lay->pad_top = 30.0f * z;
    lay->pad_bottom = 46.0f * z;
    lay->content_width = card_width - 2.0f * pad_x;
    if (lay->content_width < 80.0f) lay->content_width = 80.0f;

    Ctx c;
    memset(&c, 0, sizeof(c));
    c.lay = lay;
    c.th = th;
    c.doc = doc;
    c.x = pad_x;
    c.w = lay->content_width;
    c.y = lay->pad_top;
    c.zoom = z;
    c.base_dir = base_dir;
    c.prev = MD_BLOCK_PARAGRAPH;

    /* Meta strip: DOCUMENT · N MIN READ · M WORDS [· BY AUTHOR] */
    float meta_y = c.y;
    float mpx = 11.0f * z;
    int mp = (int)floorf(mpx + 0.5f);
    if (mp < 9) mp = 9;
    float baseline = floorf(meta_y + (float)font_ascent(FONT_SANS_BOLD, mp) + 0.5f);
    float cursor = c.x;
    float track = 1.6f * z;
    emit_text(lay, cursor, baseline, FONT_SANS_BOLD, mp, th->accent, 1.0f, "DOCUMENT", 8,
              track, 0, 0);
    cursor += gfx_text_width(FONT_SANS_BOLD, mp, "DOCUMENT", 8, track);

    size_t words = md_word_count(doc);
    int minutes = (int)((words + 199) / 200);
    if (minutes < 1) minutes = 1;
    char meta[160];
    snprintf(meta, sizeof(meta), "  \xC2\xB7  %d MIN READ  \xC2\xB7  %d WORDS", minutes,
             (int)words);
    if (doc->author && doc->author[0]) {
        size_t cur = strlen(meta);
        snprintf(meta + cur, sizeof(meta) - cur, "  \xC2\xB7  BY %s", doc->author);
    }
    float mtrack = 1.25f * z;
    /* fit the remaining meta text into the content width */
    char *meta_owned = (char *)fit_text(lay, FONT_SANS_BOLD, mp, meta,
                                        c.w - (cursor - c.x), mtrack, NULL);
    if (meta_owned && meta_owned[0]) {
        emit_text(lay, cursor, baseline, FONT_SANS_BOLD, mp, th->muted, 1.0f, meta_owned,
                  (int)strlen(meta_owned), mtrack, 0, 0);
    }
    c.y = meta_y + (float)mp + 24.0f * z;

    MdBlock *first = doc->blocks ? doc->blocks->children : NULL;
    int first_is_h1 = first && first->kind == MD_BLOCK_HEADING && first->level == 1;

    /* Front matter title becomes a hero heading when the body has no H1. */
    if (!first_is_h1 && doc->title && doc->title[0]) {
        int tpx = (int)floorf(34.0f * z + 0.5f);
        int tlh = (int)floorf(44.0f * z + 0.5f);
        float top = c.y;
        int blen = 0;
        const char *tshow = fit_text(lay, FONT_SERIF_BOLD, tpx, doc->title, c.w, -0.2f * z, &blen);
        if (!tshow) { tshow = doc->title; blen = (int)strlen(doc->title); }
        float base = floorf(top + (float)font_ascent(FONT_SERIF_BOLD, tpx) + 0.5f);
        emit_text(lay, c.x, base, FONT_SERIF_BOLD, tpx, th->ink, 1.0f, tshow, blen,
                  -0.2f * z, 0, 0);
        c.y = top + (float)tlh + 14.0f * z;
    }

    layout_blocks(&c, first);
    lay->height = c.y + lay->pad_bottom;
    if (lay->height < 220.0f) lay->height = 220.0f;
    return 0;
}
