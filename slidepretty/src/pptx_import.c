/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pptx_import.c - import PowerPoint .pptx (PresentationML) text boxes back to
 * a Markdown-slide deck using shrinkpretty's archive reader and a small XML
 * DOM parser. */
#include "deck.h"
#include "pc.h"
#include "archive.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stb_image.h"
#include "stb_image_write.h"

/* ------------------------------------------------------------------ */
/* Small XML DOM (tags keep local names, attributes keep full names)   */
/* ------------------------------------------------------------------ */

typedef struct XAttr { char *name; char *value; struct XAttr *next; } XAttr;
typedef struct XNode {
    char *tag;
    char *text;
    struct XNode *parent, *children, *last, *next;
    XAttr *attrs;
    int is_text;
} XNode;

static void x_free(XNode *n)
{
    if (!n) return;
    XNode *c = n->children;
    while (c) { XNode *nx = c->next; x_free(c); c = nx; }
    XAttr *a = n->attrs;
    while (a) { XAttr *nx = a->next; free(a->name); free(a->value); free(a); a = nx; }
    free(n->tag);
    free(n->text);
    free(n);
}

static const char *x_local(const char *name)
{
    const char *c = strrchr(name, ':');
    return c ? c + 1 : name;
}

static int ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static int contains_ci(const char *s, const char *needle)
{
    if (!s || !needle || !needle[0]) return 0;
    size_t nl = strlen(needle);
    for (const char *p = s; *p; p++) {
        size_t k = 0;
        while (k < nl && p[k] && tolower((unsigned char)p[k]) == tolower((unsigned char)needle[k])) k++;
        if (k == nl) return 1;
    }
    return 0;
}

static void x_utf8(PcBuf *b, unsigned long cp)
{
    char tmp[4]; int n = 0;
    if (cp <= 0x7F) { tmp[0] = (char)cp; n = 1; }
    else if (cp <= 0x7FF) { tmp[0] = (char)(0xC0 | (cp >> 6)); tmp[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
    else if (cp <= 0xFFFF) { tmp[0] = (char)(0xE0 | (cp >> 12)); tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); tmp[2] = (char)(0x80 | (cp & 0x3F)); n = 3; }
    else if (cp <= 0x10FFFF) { tmp[0] = (char)(0xF0 | (cp >> 18)); tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); tmp[3] = (char)(0x80 | (cp & 0x3F)); n = 4; }
    else { tmp[0] = '?'; n = 1; }
    pc_buf_append(b, tmp, (size_t)n);
}

static void x_decode(PcBuf *b, const char *s, size_t n)
{
    for (size_t i = 0; i < n; ) {
        if (s[i] != '&') { pc_buf_appendc(b, s[i++]); continue; }
        size_t j = i + 1;
        while (j < n && j - i < 16 && s[j] != ';' && !isspace((unsigned char)s[j])) j++;
        if (j >= n || s[j] != ';') { pc_buf_appendc(b, '&'); i++; continue; }
        size_t el = j - i - 1;
        const char *e = s + i + 1;
        if (el == 3 && !memcmp(e, "amp", 3)) pc_buf_appendc(b, '&');
        else if (el == 2 && !memcmp(e, "lt", 2)) pc_buf_appendc(b, '<');
        else if (el == 2 && !memcmp(e, "gt", 2)) pc_buf_appendc(b, '>');
        else if (el == 4 && !memcmp(e, "quot", 4)) pc_buf_appendc(b, '"');
        else if (el == 4 && !memcmp(e, "apos", 4)) pc_buf_appendc(b, '\'');
        else if (el > 1 && e[0] == '#') {
            unsigned long cp = 0; int ok = 1;
            if (el > 2 && (e[1] == 'x' || e[1] == 'X')) {
                for (size_t k = 2; k < el; k++) {
                    char c = e[k];
                    if (!isxdigit((unsigned char)c)) { ok = 0; break; }
                    cp = cp * 16 + (unsigned)(isdigit((unsigned char)c) ? c - '0' : (tolower((unsigned char)c) - 'a' + 10));
                    if (cp > 0x10FFFF) { ok = 0; break; }
                }
            } else {
                for (size_t k = 1; k < el; k++) {
                    if (!isdigit((unsigned char)e[k])) { ok = 0; break; }
                    cp = cp * 10 + (unsigned)(e[k] - '0');
                    if (cp > 0x10FFFF) { ok = 0; break; }
                }
            }
            if (ok) x_utf8(b, cp);
            else pc_buf_append(b, s + i, j - i + 1);
        } else pc_buf_append(b, s + i, j - i + 1);
        i = j + 1;
    }
}

typedef struct { const char *s; size_t n, pos, nodes; char *err; size_t errcap; } Parser;

static int p_fail(Parser *p, const char *msg)
{
    if (p->err && p->errcap && !p->err[0]) snprintf(p->err, p->errcap, "%s", msg);
    return -1;
}

static void p_ws(Parser *p) { while (p->pos < p->n && isspace((unsigned char)p->s[p->pos])) p->pos++; }

static char *p_name(Parser *p)
{
    size_t st = p->pos;
    while (p->pos < p->n) {
        unsigned char c = (unsigned char)p->s[p->pos];
        if (isalnum(c) || c == '_' || c == '-' || c == ':' || c == '.') p->pos++;
        else break;
    }
    return p->pos > st ? pc_strndup(p->s + st, p->pos - st) : NULL;
}

static char *p_attrval(Parser *p)
{
    p_ws(p);
    if (p->pos >= p->n || (p->s[p->pos] != '"' && p->s[p->pos] != '\'')) return NULL;
    char q = p->s[p->pos++];
    size_t st = p->pos;
    while (p->pos < p->n && p->s[p->pos] != q) p->pos++;
    if (p->pos >= p->n) return NULL;
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    x_decode(&b, p->s + st, p->pos - st);
    p->pos++;
    pc_buf_cstr(&b);
    size_t l = 0; char *r = pc_buf_take(&b, &l);
    return r ? r : pc_strdup("");
}

static void x_attach(XNode *parent, XNode *child)
{
    child->parent = parent;
    if (parent->last) parent->last->next = child;
    else parent->children = child;
    parent->last = child;
}

static int p_skip_to(Parser *p, const char *end)
{
    size_t el = strlen(end);
    while (p->pos + el <= p->n) {
        if (!memcmp(p->s + p->pos, end, el)) { p->pos += el; return 0; }
        p->pos++;
    }
    return p_fail(p, "unterminated XML comment/declaration");
}

static XNode *xml_parse(const char *s, size_t n, char *err, size_t errcap)
{
    Parser p; memset(&p, 0, sizeof(p));
    p.s = s; p.n = n; p.err = err; p.errcap = errcap;
    if (n >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) p.pos = 3;
    XNode *root = NULL, *cur = NULL;
    while (p.pos < p.n) {
        if (s[p.pos] != '<') {
            size_t st = p.pos;
            while (p.pos < p.n && s[p.pos] != '<') p.pos++;
            if (cur) {
                int allws = 1;
                for (size_t k = st; k < p.pos; k++) if (!isspace((unsigned char)s[k])) { allws = 0; break; }
                if (!allws || (cur->tag && !strcmp(cur->tag, "t"))) {
                    XNode *t = (XNode *)calloc(1, sizeof(XNode));
                    if (!t) { p_fail(&p, "out of memory parsing XML"); break; }
                    t->is_text = 1;
                    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
                    x_decode(&b, s + st, p.pos - st);
                    pc_buf_cstr(&b);
                    size_t l = 0; t->text = pc_buf_take(&b, &l);
                    if (!t->text) t->text = pc_strdup("");
                    x_attach(cur, t);
                    p.nodes++;
                }
            }
            continue;
        }
        if (p.pos + 4 <= p.n && !memcmp(s + p.pos, "<!--", 4)) { p.pos += 4; if (p_skip_to(&p, "-->") != 0) break; continue; }
        if (p.pos + 9 <= p.n && !memcmp(s + p.pos, "<![CDATA[", 9)) {
            p.pos += 9; size_t st = p.pos;
            while (p.pos + 3 <= p.n && memcmp(s + p.pos, "]]>", 3)) p.pos++;
            if (p.pos + 3 > p.n) { p_fail(&p, "unterminated CDATA"); break; }
            if (cur) {
                XNode *t = (XNode *)calloc(1, sizeof(XNode));
                if (!t) { p_fail(&p, "out of memory parsing XML"); break; }
                t->is_text = 1; t->text = pc_strndup(s + st, p.pos - st);
                if (!t->text) t->text = pc_strdup("");
                x_attach(cur, t);
            }
            p.pos += 3; continue;
        }
        if (p.pos + 2 <= p.n && s[p.pos + 1] == '?') { p.pos += 2; if (p_skip_to(&p, "?>") != 0) break; continue; }
        if (p.pos + 2 <= p.n && s[p.pos + 1] == '!') { p.pos += 2; while (p.pos < p.n && s[p.pos] != '>') p.pos++; if (p.pos < p.n) p.pos++; continue; }
        if (p.pos + 2 <= p.n && s[p.pos + 1] == '/') {
            p.pos += 2; char *nm = p_name(&p);
            if (!nm) { p_fail(&p, "malformed closing XML tag"); break; }
            int match = (cur && cur->tag && !strcmp(cur->tag, x_local(nm)));
            free(nm); p_ws(&p); if (p.pos < p.n && s[p.pos] == '>') p.pos++;
            if (!match) { p_fail(&p, "mismatched closing XML tag"); break; }
            cur = cur->parent; continue;
        }
        p.pos++;
        char *raw = p_name(&p);
        if (!raw) { p_fail(&p, "malformed XML element"); break; }
        const char *loc = x_local(raw);
        XNode *node = (XNode *)calloc(1, sizeof(XNode));
        if (!node) { free(raw); p_fail(&p, "out of memory parsing XML"); break; }
        node->tag = pc_strdup(loc);
        int selfclose = 0;
        for (;;) {
            p_ws(&p);
            if (p.pos >= p.n) { x_free(node); node = NULL; p_fail(&p, "unterminated XML start tag"); break; }
            if (s[p.pos] == '>') { p.pos++; break; }
            if (s[p.pos] == '/' && p.pos + 1 < p.n && s[p.pos + 1] == '>') { p.pos += 2; selfclose = 1; break; }
            char *an = p_name(&p);
            if (!an) { x_free(node); node = NULL; p_fail(&p, "malformed XML attribute"); break; }
            p_ws(&p);
            if (p.pos >= p.n || s[p.pos] != '=') { free(an); x_free(node); node = NULL; p_fail(&p, "XML attribute lacks value"); break; }
            p.pos++;
            char *av = p_attrval(&p);
            if (!av) { free(an); x_free(node); node = NULL; p_fail(&p, "malformed XML attribute value"); break; }
            XAttr *a = (XAttr *)calloc(1, sizeof(XAttr));
            if (!a) { free(an); free(av); x_free(node); node = NULL; p_fail(&p, "out of memory parsing XML"); break; }
            a->name = an; a->value = av; a->next = node->attrs; node->attrs = a;
        }
        free(raw);
        if (!node) break;
        if (!root) root = node;
        else if (cur) x_attach(cur, node);
        else { x_free(node); p_fail(&p, "multiple XML roots"); break; }
        p.nodes++;
        if (p.nodes > 2000000u) { p_fail(&p, "XML document has too many nodes"); break; }
        if (!selfclose) cur = node;
    }
    if (!err || !err[0]) {
        if (!root) p_fail(&p, "empty XML document");
        else if (cur) p_fail(&p, "unclosed XML element");
    }
    if (err && err[0]) { x_free(root); root = NULL; }
    return root;
}

static const char *xa(const XNode *n, const char *name)
{
    if (!n) return NULL;
    for (XAttr *a = n->attrs; a; a = a->next) if (!strcmp(a->name, name)) return a->value;
    return NULL;
}

static XNode *xch(const XNode *n, const char *tag)
{
    if (!n) return NULL;
    for (XNode *c = n->children; c; c = c->next) if (!c->is_text && c->tag && !strcmp(c->tag, tag)) return c;
    return NULL;
}

static XNode *xfind(const XNode *n, const char *tag)
{
    if (!n) return NULL;
    for (XNode *c = n->children; c; c = c->next) {
        if (c->is_text || !c->tag) continue;
        if (!strcmp(c->tag, tag)) return c;
        XNode *r = xfind(c, tag);
        if (r) return r;
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Slide text -> Markdown                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    char *text;
    size_t len;
    int bold, italic, strike, code;
} RSeg;

typedef struct { RSeg *v; int n, cap; } RList;

static void rl_free(RList *r)
{
    for (int i = 0; i < r->n; i++) free(r->v[i].text);
    free(r->v);
    memset(r, 0, sizeof(*r));
}

static int rl_add(RList *r, const char *text, size_t len, int b, int i, int s, int code)
{
    if (len == 0) return 0;
    if (r->n > 0) {
        RSeg *last = &r->v[r->n - 1];
        if (last->bold == b && last->italic == i && last->strike == s && last->code == code) {
            char *nt = (char *)realloc(last->text, last->len + len + 1);
            if (!nt) return -1;
            memcpy(nt + last->len, text, len); last->len += len; nt[last->len] = '\0'; last->text = nt;
            return 0;
        }
    }
    if (r->n == r->cap) {
        int nc = r->cap ? r->cap * 2 : 12;
        RSeg *nv = (RSeg *)realloc(r->v, sizeof(RSeg) * (size_t)nc);
        if (!nv) return -1;
        r->v = nv; r->cap = nc;
    }
    RSeg *d = &r->v[r->n];
    memset(d, 0, sizeof(*d));
    d->text = (char *)malloc(len + 1);
    if (!d->text) return -1;
    memcpy(d->text, text, len); d->text[len] = '\0'; d->len = len;
    d->bold = b; d->italic = i; d->strike = s; d->code = code;
    r->n++;
    return 0;
}

static int rl_plain(RList *r, PcBuf *out)
{
    for (int i = 0; i < r->n; i++) if (pc_buf_append(out, r->v[i].text, r->v[i].len) != 0) return -1;
    pc_buf_cstr(out);
    return 0;
}

static int rl_skip(RList *r, size_t nchars)
{
    int idx = 0;
    while (nchars > 0 && idx < r->n) {
        RSeg *s = &r->v[idx];
        if (s->len <= nchars) { nchars -= s->len; idx++; }
        else {
            memmove(s->text, s->text + nchars, s->len - nchars + 1);
            s->len -= nchars; nchars = 0;
        }
    }
    if (idx > 0) {
        for (int k = 0; k < idx; k++) free(r->v[k].text);
        memmove(r->v, r->v + idx, sizeof(RSeg) * (size_t)(r->n - idx));
        r->n -= idx;
    }
    return 0;
}

static int md_append_escaped(PcBuf *out, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\\' || c == '*' || c == '_' || c == '`' || c == '~') {
            if (pc_buf_appendc(out, '\\') != 0) return -1;
        }
        if (pc_buf_appendc(out, (char)c) != 0) return -1;
    }
    return 0;
}

static int md_emit_runs(PcBuf *out, const RList *r)
{
    int ab = 0, ai = 0, as = 0;
    for (int k = 0; k < r->n; k++) {
        const RSeg *s = &r->v[k];
        if (s->code) {
            if (ai) { pc_buf_appendc(out, '*'); ai = 0; }
            if (ab) { pc_buf_append(out, "**", 2); ab = 0; }
            if (as) { pc_buf_append(out, "~~", 2); as = 0; }
            pc_buf_appendc(out, '`');
            if (pc_buf_append(out, s->text, s->len) != 0) return -1;
            pc_buf_appendc(out, '`');
            continue;
        }
        int om = (as ? 4 : 0) | (ab ? 2 : 0) | (ai ? 1 : 0);
        int nm = (s->strike ? 4 : 0) | (s->bold ? 2 : 0) | (s->italic ? 1 : 0);
        if (om != nm) {
            if ((om & ~nm) == 0) {
                if (s->strike && !as) { pc_buf_append(out, "~~", 2); as = 1; }
                if (s->bold && !ab) { pc_buf_append(out, "**", 2); ab = 1; }
                if (s->italic && !ai) { pc_buf_appendc(out, '*'); ai = 1; }
            } else if ((nm & ~om) == 0) {
                if (ai && !s->italic) { pc_buf_appendc(out, '*'); ai = 0; }
                if (ab && !s->bold) { pc_buf_append(out, "**", 2); ab = 0; }
                if (as && !s->strike) { pc_buf_append(out, "~~", 2); as = 0; }
            } else {
                if (ai) { pc_buf_appendc(out, '*'); ai = 0; }
                if (ab) { pc_buf_append(out, "**", 2); ab = 0; }
                if (as) { pc_buf_append(out, "~~", 2); as = 0; }
                if (s->strike) { pc_buf_append(out, "~~", 2); as = 1; }
                if (s->bold) { pc_buf_append(out, "**", 2); ab = 1; }
                if (s->italic) { pc_buf_appendc(out, '*'); ai = 1; }
            }
        }
        if (md_append_escaped(out, s->text, s->len) != 0) return -1;
    }
    if (ai) pc_buf_appendc(out, '*');
    if (ab) pc_buf_append(out, "**", 2);
    if (as) pc_buf_append(out, "~~", 2);
    return 0;
}

/* Gather runs from one drawing paragraph. */
static void para_runs(XNode *para, RList *runs, int *all_bold, int *all_code, int *max_size)
{
    *all_bold = 1; *all_code = 1; *max_size = 0;
    int any = 0;
    for (XNode *c = para->children; c; c = c->next) {
        if (c->is_text || !c->tag) continue;
        if (!strcmp(c->tag, "br")) { rl_add(runs, "\n", 1, 0, 0, 0, 0); continue; }
        if (strcmp(c->tag, "r") && strcmp(c->tag, "fld")) continue;
        XNode *rp = xch(c, "rPr");
        int b = 0, i = 0, st = 0, code = 0, sz = 0;
        if (rp) {
            const char *v;
            if ((v = xa(rp, "b")) && (!strcmp(v, "1") || ci_eq(v, "true"))) b = 1;
            if ((v = xa(rp, "i")) && (!strcmp(v, "1") || ci_eq(v, "true"))) i = 1;
            if ((v = xa(rp, "strike")) && strcmp(v, "noStrike")) st = 1;
            if ((v = xa(rp, "sz"))) sz = atoi(v);
            XNode *lat = xch(rp, "latin");
            if (lat && xa(lat, "typeface") && ci_eq(xa(lat, "typeface"), "Consolas")) code = 1;
        }
        PcBuf text; memset(&text, 0, sizeof(text)); pc_buf_init(&text);
        for (XNode *x = c->children; x; x = x->next) {
            if (x->is_text || !x->tag) continue;
            if (!strcmp(x->tag, "t")) {
                for (XNode *t = x->children; t; t = t->next) if (t->is_text && t->text) pc_buf_append(&text, t->text, strlen(t->text));
            } else if (!strcmp(x->tag, "tab")) pc_buf_append(&text, "    ", 4);
            else if (!strcmp(x->tag, "br")) pc_buf_appendc(&text, '\n');
        }
        int nonspace = 0;
        for (size_t z = 0; z < text.len; z++) if (!isspace((unsigned char)text.s[z])) { nonspace = 1; break; }
        if (nonspace) {
            any = 1;
            if (!b) *all_bold = 0;
            if (!code) *all_code = 0;
            if (sz > *max_size) *max_size = sz;
            rl_add(runs, text.s ? text.s : "", text.len, b, i, st, code);
        } else if (text.len) {
            rl_add(runs, text.s ? text.s : "", text.len, b, i, st, code);
        }
        pc_buf_free(&text);
    }
    if (!any) { *all_bold = 0; *all_code = 0; }
}

typedef struct { char *text; int kind; } MdBlock;   /* 1 normal, 2 list, 3 code */
typedef struct { MdBlock *v; int n, cap; } MdBuf;

static void mb_free(MdBuf *m)
{
    for (int i = 0; i < m->n; i++) free(m->v[i].text);
    free(m->v); memset(m, 0, sizeof(*m));
}

typedef struct { char *id; char *target; } Rel;

typedef struct { char *part; char *file; int ok; } PxAsset;

typedef struct {
    const Archive *arc;
    char dir[2048];
    char prefix[256];
    PxAsset *assets;
    int nassets, cassets;
    char err[256];
} PxImport;

static int px_import_picture(PxImport *imp, const char *part, char *out_name, size_t cap);

static int mb_add(MdBuf *m, int kind, const PcBuf *b)
{
    if (m->n == m->cap) {
        int nc = m->cap ? m->cap * 2 : 16;
        MdBlock *nv = (MdBlock *)realloc(m->v, sizeof(MdBlock) * (size_t)nc);
        if (!nv) return -1;
        m->v = nv; m->cap = nc;
    }
    char *copy = (char *)malloc(b->len + 1);
    if (!copy) return -1;
    if (b->len) memcpy(copy, b->s, b->len);
    copy[b->len] = '\0';
    m->v[m->n].text = copy; m->v[m->n].kind = kind; m->n++;
    return 0;
}

static int text_starts(const char *s, const char *prefix)
{
    return !strncmp(s, prefix, strlen(prefix));
}

static void body_paragraph(MdBuf *m, RList *runs, int all_bold, int all_code, int max_size, PcBuf *code_acc, int *code_lines, int *in_code)
{
    PcBuf plain; memset(&plain, 0, sizeof(plain)); pc_buf_init(&plain);
    rl_plain(runs, &plain);
    const char *pt = plain.s ? plain.s : "";
    size_t plen = plain.len;
    while (plen > 0 && isspace((unsigned char)pt[plen - 1])) plen--;
    char *trim = pc_strndup(pt, plen);
    if (!trim) { pc_buf_free(&plain); return; }
    /* Empty paragraph: close any code block. */
    if (!trim[0]) {
        if (*in_code) { PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); pc_buf_appendc(&b, '`'); pc_buf_append(&b, "``\n", 3); if (code_acc->len) pc_buf_append(&b, code_acc->s, code_acc->len); pc_buf_append(&b, "\n```", 4); mb_add(m, 3, &b); pc_buf_free(&b); pc_buf_clear(code_acc); *code_lines = 0; *in_code = 0; }
        free(trim); pc_buf_free(&plain); return;
    }
    /* Code block line: all non-space runs are Consolas and <= 14pt. */
    if (all_code && max_size > 0 && max_size <= 1400) {
        if (*code_lines > 0) pc_buf_appendc(code_acc, '\n');
        pc_buf_append(code_acc, pt, plain.len);
        (*code_lines)++; *in_code = 1;
        free(trim); pc_buf_free(&plain); return;
    }
    if (*in_code) {
        PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
        pc_buf_append(&b, "```\n", 4);
        if (code_acc->len) pc_buf_append(&b, code_acc->s, code_acc->len);
        pc_buf_append(&b, "\n```", 4);
        mb_add(m, 3, &b); pc_buf_free(&b); pc_buf_clear(code_acc); *code_lines = 0; *in_code = 0;
    }
    PcBuf out; memset(&out, 0, sizeof(out)); pc_buf_init(&out);
    /* Horizontal rule glyph line. */
    int only_hr = 1;
    for (size_t i = 0; i < plen; ) {
        if (i + 3 <= plen && (unsigned char)pt[i] == 0xE2 && (unsigned char)pt[i + 1] == 0x94 && (unsigned char)pt[i + 2] == 0x80) i += 3;
        else { only_hr = 0; break; }
    }
    if (only_hr && plen >= 3) {
        pc_buf_append(&out, "***", 3);
        mb_add(m, 1, &out);
        pc_buf_free(&out); free(trim); pc_buf_free(&plain); return;
    }
    /* Blockquote glyph. */
    if (text_starts(pt, "\xE2\x80\x9C ")) {
        rl_skip(runs, 4);
        pc_buf_append(&out, "> ", 2);
        md_emit_runs(&out, runs);
        mb_add(m, 1, &out);
        pc_buf_free(&out); free(trim); pc_buf_free(&plain); return;
    }
    /* List prefixes. */
    size_t lead = 0;
    while (lead < plen && pt[lead] == ' ') lead++;
    if (lead + (size_t)4 <= plen && !memcmp(pt + lead, "\xE2\x80\xA2 ", 4)) {
        int level = (int)(lead / 2);
        size_t restoff = lead + 4;
        const char *rest = pt + restoff;
        size_t restlen = plen - restoff;
        PcBuf prefix; memset(&prefix, 0, sizeof(prefix)); pc_buf_init(&prefix);
        for (int k = 0; k < level; k++) pc_buf_append(&prefix, "  ", 2);
        int task = -1;
        if (restlen >= 4 && !memcmp(rest, "\xE2\x98\x91 ", 4)) { task = 1; restoff += 4; restlen -= 4; }
        else if (restlen >= 4 && !memcmp(rest, "\xE2\x98\x90 ", 4)) { task = 0; restoff += 4; restlen -= 4; }
        if (task >= 0) pc_buf_append(&prefix, task ? "- [x] " : "- [ ] ", 6);
        else pc_buf_append(&prefix, "- ", 2);
        pc_buf_append(&out, prefix.s ? prefix.s : "", prefix.len);
        rl_skip(runs, restoff);
        md_emit_runs(&out, runs);
        mb_add(m, 2, &out);
        pc_buf_free(&prefix); pc_buf_free(&out); free(trim); (void)rest; pc_buf_free(&plain); return;
    }
    int digits = 0;
    while (lead + (size_t)digits < plen && isdigit((unsigned char)pt[lead + digits])) digits++;
    if (digits > 0 && lead + (size_t)digits + 2 <= plen && pt[lead + digits] == '.' && pt[lead + digits + 1] == ' ') {
        int level = (int)(lead / 2);
        size_t restoff = lead + (size_t)digits + 2;
        PcBuf prefix; memset(&prefix, 0, sizeof(prefix)); pc_buf_init(&prefix);
        for (int k = 0; k < level; k++) pc_buf_append(&prefix, "  ", 2);
        pc_buf_append(&prefix, pt + lead, (size_t)digits);
        pc_buf_append(&prefix, ". ", 2);
        pc_buf_append(&out, prefix.s ? prefix.s : "", prefix.len);
        rl_skip(runs, restoff);
        md_emit_runs(&out, runs);
        mb_add(m, 4, &out);
        pc_buf_free(&prefix); pc_buf_free(&out); free(trim); pc_buf_free(&plain); return;
    }
    /* Headings from large all-bold runs (exported body headings). */
    int level = 0;
    if (all_bold && max_size >= 2000) {
        if (max_size >= 2600) level = 1;
        else if (max_size >= 2400) level = 2;
        else if (max_size >= 2200) level = 3;
        else level = 4;
    }
    if (level > 0) {
        for (int k = 0; k < level; k++) pc_buf_appendc(&out, '#');
        pc_buf_appendc(&out, ' ');
    }
    md_emit_runs(&out, runs);
    mb_add(m, 1, &out);
    pc_buf_free(&out); free(trim); pc_buf_free(&plain);
}

typedef struct {
    RList runs;
    PcBuf plain;
    int all_bold, all_code, max_size;
} ParaTmp;

/* Append one pipe-table row from plain text cells separated by "  |  ".
 * Cells are trimmed and internal pipes escaped. Returns 0 or -1 on mismatch. */
static int pipe_table_row(PcBuf *out, const char *plain, int want_cols, int *out_cols)
{
    int cols = 1;
    for (const char *q = plain; (q = strstr(q, "  |  ")) != NULL; q += 5) cols++;
    if (out_cols) *out_cols = cols;
    if (want_cols > 0 && cols != want_cols) return -1;
    pc_buf_appendc(out, '|');
    const char *p = plain;
    for (;;) {
        const char *sep = strstr(p, "  |  ");
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        while (len > 0 && (p[0] == ' ' || p[0] == '\t')) { p++; len--; }
        while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
        pc_buf_appendc(out, ' ');
        for (size_t k = 0; k < len; k++) {
            if (p[k] == '|') pc_buf_appendc(out, '\\');
            pc_buf_appendc(out, p[k]);
        }
        pc_buf_append(out, " |", 2);
        if (!sep) break;
        p = sep + 5;
    }
    return 0;
}

static int pipe_table_block(PcBuf *out, ParaTmp *paras, int start, int avail, int *used)
{
    *used = 0;
    if (avail < 1) return 0;
    const char *hdr = paras[start].plain.s ? paras[start].plain.s : "";
    if (!strstr(hdr, "  |  ")) return 0;
    int header_bold = 0;
    for (int ri = 0; ri < paras[start].runs.n; ri++) {
        const RSeg *rs = &paras[start].runs.v[ri];
        if (!rs->len || !strcmp(rs->text, "  |  ")) continue;
        int only_space = 1;
        for (size_t z = 0; z < rs->len; z++) if (!isspace((unsigned char)rs->text[z])) { only_space = 0; break; }
        if (only_space) continue;
        if (!rs->bold) { header_bold = 0; break; }
        header_bold = 1;
    }
    int cols = 0;
    PcBuf head; memset(&head, 0, sizeof(head)); pc_buf_init(&head);
    if (pipe_table_row(&head, hdr, 0, &cols) != 0 || cols < 2) { pc_buf_free(&head); return 0; }
    PcBuf rows; memset(&rows, 0, sizeof(rows)); pc_buf_init(&rows);
    int count = 1;
    while (start + count < start + avail) {
        const char *rp = paras[start + count].plain.s ? paras[start + count].plain.s : "";
        if (!strstr(rp, "  |  ")) break;
        PcBuf row; memset(&row, 0, sizeof(row)); pc_buf_init(&row);
        if (pipe_table_row(&row, rp, cols, NULL) != 0) { pc_buf_free(&row); break; }
        pc_buf_appendc(&rows, '\n');
        pc_buf_append(&rows, row.s ? row.s : "", row.len);
        pc_buf_free(&row);
        count++;
    }
    if (count < 2 && !header_bold) { pc_buf_free(&head); pc_buf_free(&rows); return 0; }
    pc_buf_append(out, head.s ? head.s : "", head.len);
    pc_buf_append(out, "\n|", 2);
    for (int c = 0; c < cols; c++) pc_buf_append(out, " --- |", strlen(" --- |"));
    pc_buf_append(out, rows.s ? rows.s : "", rows.len);
    pc_buf_free(&head);
    pc_buf_free(&rows);
    *used = count;
    return 1;
}

static void free_para(ParaTmp *t)
{
    rl_free(&t->runs);
    pc_buf_free(&t->plain);
    memset(t, 0, sizeof(*t));
}

static int slide_markdown(PxImport *imp, XNode *slide, PcBuf *md, const Rel *rels, int nrels)
{
    XNode *tree = xfind(slide, "spTree");
    if (!tree) return -1;
    PcBuf title; memset(&title, 0, sizeof(title)); pc_buf_init(&title);
    int has_title = 0;
    MdBuf body; memset(&body, 0, sizeof(body));
    PcBuf code_acc; memset(&code_acc, 0, sizeof(code_acc)); pc_buf_init(&code_acc);
    PcBuf pics_md; memset(&pics_md, 0, sizeof(pics_md)); pc_buf_init(&pics_md);
    int code_lines = 0, in_code = 0;
    int fatal_pic = 0;
    for (XNode *node = tree->children; node; node = node->next) {
        if (node->is_text || !node->tag) continue;
        if (!strcmp(node->tag, "pic")) {
            XNode *nvp = xch(node, "nvPicPr");
            XNode *cnv = nvp ? xch(nvp, "cNvPr") : NULL;
            const char *alt0 = cnv ? xa(cnv, "descr") : NULL;
            if (!alt0 || !alt0[0]) alt0 = cnv ? xa(cnv, "name") : "image";
            if (!alt0 || !alt0[0]) alt0 = "image";
            char alt[256];
            snprintf(alt, sizeof(alt), "%s", alt0);
            for (char *q = alt; *q; q++) if (*q == '[' || *q == ']' || *q == '\n' || *q == '\r' || *q == '\t') *q = ' ';
            XNode *bf = xch(node, "blipFill");
            XNode *blip = bf ? xch(bf, "blip") : NULL;
            const char *rid = blip ? xa(blip, "r:embed") : NULL;
            if (!rid && blip) rid = xa(blip, "embed");
            if (rid) {
                const char *target = NULL;
                for (int ri = 0; ri < nrels; ri++) if (!strcmp(rels[ri].id, rid)) { target = rels[ri].target; break; }
                if (target) {
                    char part[1024];
                    if (!strncmp(target, "../", 3)) snprintf(part, sizeof(part), "ppt/%s", target + 3);
                    else if (target[0] == '/') snprintf(part, sizeof(part), "%s", target[1] ? target + 1 : target);
                    else if (!strncmp(target, "ppt/", 4)) snprintf(part, sizeof(part), "%s", target);
                    else snprintf(part, sizeof(part), "ppt/slides/%s", target);
                    char file[512];
                    int pr = px_import_picture(imp, part, file, sizeof(file));
                    if (pr == -2) { fatal_pic = 1; break; }
                    if (pr == 0) {
                        if (pics_md.len > 0) pc_buf_append(&pics_md, "\n\n", 2);
                        pc_buf_append(&pics_md, "![", 2);
                        pc_buf_append(&pics_md, alt, strlen(alt));
                        pc_buf_append(&pics_md, "](", 2);
                        pc_buf_append(&pics_md, file, strlen(file));
                        pc_buf_appendc(&pics_md, ')');
                    } else if (pr == -1) {
                        if (pics_md.len > 0) pc_buf_append(&pics_md, "\n\n", 2);
                        pc_buf_append(&pics_md, "[image: ", 8);
                        pc_buf_append(&pics_md, alt, strlen(alt));
                        pc_buf_appendc(&pics_md, ']');
                    }
                }
            }
            continue;
        }
        if (strcmp(node->tag, "sp")) continue;
        XNode *nv = xch(node, "nvSpPr");
        XNode *cnv = nv ? xch(nv, "cNvPr") : NULL;
        const char *name = cnv ? xa(cnv, "name") : NULL;
        int is_title = 0;
        XNode *nvpr = nv ? xch(nv, "nvPr") : NULL;
        XNode *ph = nvpr ? xch(nvpr, "ph") : NULL;
        if (ph && xa(ph, "type") && (contains_ci(xa(ph, "type"), "title"))) is_title = 1;
        if (name && ci_eq(name, "Title")) is_title = 1;
        XNode *tx = xch(node, "txBody");
        if (!tx) continue;
        ParaTmp *paras = NULL;
        int nparas = 0, cparas = 0;
        for (XNode *para = tx->children; para; para = para->next) {
            if (para->is_text || !para->tag || strcmp(para->tag, "p")) continue;
            ParaTmp p;
            memset(&p, 0, sizeof(p));
            pc_buf_init(&p.plain);
            para_runs(para, &p.runs, &p.all_bold, &p.all_code, &p.max_size);
            rl_plain(&p.runs, &p.plain);
            if (is_title) {
                if (p.plain.len > 0) {
                    if (has_title) pc_buf_appendc(&title, ' ');
                    pc_buf_append(&title, p.plain.s, p.plain.len);
                    has_title = 1;
                }
                free_para(&p);
                continue;
            }
            if (p.plain.len == 0) { free_para(&p); continue; }
            if (nparas == cparas) {
                int nc = cparas ? cparas * 2 : 8;
                ParaTmp *np = (ParaTmp *)realloc(paras, sizeof(ParaTmp) * (size_t)nc);
                if (!np) { free_para(&p); for (int z = 0; z < nparas; z++) free_para(&paras[z]); free(paras); fatal_pic = 1; snprintf(imp->err, sizeof(imp->err), "out of memory reading slide paragraphs"); break; }
                paras = np; cparas = nc;
            }
            paras[nparas++] = p;
        }
        if (fatal_pic) break;
        for (int k = 0; k < nparas; ) {
            const char *kp = paras[k].plain.s ? paras[k].plain.s : "";
            int is_code_line = paras[k].all_code && paras[k].max_size > 0 && paras[k].max_size <= 1400;
            if (in_code && !is_code_line && strstr(kp, "  |  ")) {
                /* Close a pending fenced code block before recognizing table rows. */
                RList empty_runs; memset(&empty_runs, 0, sizeof(empty_runs));
                body_paragraph(&body, &empty_runs, 0, 0, 0, &code_acc, &code_lines, &in_code);
            }
            if (!in_code && !is_code_line && strstr(kp, "  |  ")) {
                PcBuf tbl; memset(&tbl, 0, sizeof(tbl)); pc_buf_init(&tbl);
                int used = 0;
                if (pipe_table_block(&tbl, paras, k, nparas - k, &used)) {
                    mb_add(&body, 1, &tbl);
                    pc_buf_free(&tbl);
                    for (int z = 0; z < used; z++) free_para(&paras[k + z]);
                    k += used;
                    continue;
                }
                pc_buf_free(&tbl);
            }
            body_paragraph(&body, &paras[k].runs, paras[k].all_bold, paras[k].all_code, paras[k].max_size, &code_acc, &code_lines, &in_code);
            free_para(&paras[k]);
            k++;
        }
        free(paras);
    }
    if (fatal_pic) {
        pc_buf_free(&title); pc_buf_free(&code_acc); pc_buf_free(&pics_md);
        mb_free(&body);
        return -1;
    }
    if (in_code) {
        PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
        pc_buf_append(&b, "```\n", 4);
        if (code_acc.len) pc_buf_append(&b, code_acc.s, code_acc.len);
        pc_buf_append(&b, "\n```", 4);
        mb_add(&body, 3, &b); pc_buf_free(&b);
    }
    if (pics_md.len > 0) mb_add(&body, 1, &pics_md);
    pc_buf_free(&code_acc);
    pc_buf_free(&pics_md);
    if (has_title) {
        pc_buf_append(md, "# ", 2);
        pc_buf_append(md, title.s ? title.s : "", title.len);
        if (body.n > 0) pc_buf_append(md, "\n\n", 2);
    }
    for (int i = 0; i < body.n; i++) {
        if (i > 0) {
            if ((body.v[i - 1].kind == 2 && body.v[i].kind == 2) || (body.v[i - 1].kind == 4 && body.v[i].kind == 4)) pc_buf_appendc(md, '\n');
            else pc_buf_append(md, "\n\n", 2);
        }
        pc_buf_append(md, body.v[i].text, strlen(body.v[i].text));
    }
    pc_buf_free(&title);
    mb_free(&body);
    return 0;
}
/* ------------------------------------------------------------------ */
/* Package reading                                                     */
/* ------------------------------------------------------------------ */

static void rels_free(Rel *r, int n)
{
    for (int i = 0; i < n; i++) { free(r[i].id); free(r[i].target); }
    free(r);
}

static int read_part(const Archive *arc, const char *name, uint8_t **data, size_t *len,
                     int *found, char *err, size_t errcap)
{
    *data = NULL; *len = 0; *found = 0;
    for (size_t i = 0; i < arc->nentries; i++) {
        const ArchiveEntry *e = &arc->entries[i];
        if (e->type != ARC_FILE || strcmp(e->name, name)) continue;
        *found = 1;
        if (archive_read_entry(arc, e, data, len, err, errcap) != 0) return -1;
        return 0;
    }
    return 0;
}

static void px_write_png_cb(void *ctx, void *data, int size)
{
    if (ctx && data && size > 0) pc_buf_append((PcBuf *)ctx, (const char *)data, (size_t)size);
}

static int px_import_picture(PxImport *imp, const char *part, char *out_name, size_t cap)
{
    if (!imp || !part || !part[0]) return -1;
    for (int i = 0; i < imp->nassets; i++) {
        if (strcmp(imp->assets[i].part, part)) continue;
        if (!imp->assets[i].ok) return -1;
        if (out_name && cap) snprintf(out_name, cap, "%s", imp->assets[i].file);
        return 0;
    }
    if (imp->nassets == imp->cassets) {
        int nc = imp->cassets ? imp->cassets * 2 : 8;
        PxAsset *na = (PxAsset *)realloc(imp->assets, sizeof(PxAsset) * (size_t)nc);
        if (!na) { snprintf(imp->err, sizeof(imp->err), "out of memory reading embedded images"); return -2; }
        imp->assets = na; imp->cassets = nc;
    }
    PxAsset *rec = &imp->assets[imp->nassets++];
    memset(rec, 0, sizeof(*rec));
    rec->part = pc_strdup(part);
    if (!rec->part) { imp->nassets--; snprintf(imp->err, sizeof(imp->err), "out of memory reading embedded images"); return -2; }
    uint8_t *data = NULL; size_t len = 0; int found = 0;
    char rerr[256] = "";
    if (read_part(imp->arc, part, &data, &len, &found, rerr, sizeof(rerr)) != 0 || !found) { free(data); return -1; }
    int w = 0, h = 0, n = 0;
    unsigned char *pix = stbi_load_from_memory(data, (int)len, &w, &h, &n, 4);
    free(data);
    if (!pix || w <= 0 || h <= 0) { if (pix) stbi_image_free(pix); return -1; }
    PcBuf png; memset(&png, 0, sizeof(png)); pc_buf_init(&png);
    int ok = stbi_write_png_to_func(px_write_png_cb, &png, w, h, 4, pix, w * 4);
    stbi_image_free(pix);
    if (!ok || png.len == 0) { pc_buf_free(&png); return -1; }
    char fname[512], path[4096];
    snprintf(fname, sizeof(fname), "%s-image%d.png", imp->prefix, imp->nassets);
    if (pc_path_join(path, sizeof(path), imp->dir[0] ? imp->dir : ".", fname) != 0) {
        pc_buf_free(&png); snprintf(imp->err, sizeof(imp->err), "image output path is too long"); return -2;
    }
    if (pc_write_file_atomic(path, png.s ? png.s : "", png.len, imp->err, sizeof(imp->err)) != 0) {
        pc_buf_free(&png); return -2;
    }
    pc_buf_free(&png);
    rec->file = pc_strdup(fname);
    if (!rec->file) { snprintf(imp->err, sizeof(imp->err), "out of memory reading embedded images"); return -2; }
    rec->ok = 1;
    if (out_name && cap) snprintf(out_name, cap, "%s", fname);
    return 0;
}

static void normalize_target(const char *target, char *out, size_t cap)
{
    while (*target == '/') target++;
    if (!strncmp(target, "ppt/", 4)) snprintf(out, cap, "%s", target);
    else if (!strncmp(target, "slides/", 7)) snprintf(out, cap, "ppt/%s", target);
    else if (!strncmp(target, "../slides/", 11)) snprintf(out, cap, "ppt/slides/%s", target + 11);
    else snprintf(out, cap, "ppt/%s", target);
}

int deck_import_pptx(const char *path, Deck *d, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!path || !d) return -1;
    Archive arc; memset(&arc, 0, sizeof(arc));
    if (archive_open(path, &arc) != 0) {
        if (err && errcap) snprintf(err, errcap, "%s", arc.error[0] ? arc.error : "cannot open PPTX archive");
        archive_close(&arc); return -1;
    }
    if (arc.kind != ARCHIVE_ZIP) {
        if (err && errcap) snprintf(err, errcap, "not a ZIP-based .pptx package");
        archive_close(&arc); return -1;
    }
    PxImport imp;
    memset(&imp, 0, sizeof(imp));
    imp.arc = &arc;
    pc_dirname(path, imp.dir, sizeof(imp.dir));
    if (!imp.dir[0]) snprintf(imp.dir, sizeof(imp.dir), ".");
    {
        const char *bn = pc_basename(path);
        if (!bn || !bn[0]) bn = "presentation";
        char stem[256];
        snprintf(stem, sizeof(stem), "%s", bn);
        char *dot = strrchr(stem, '.');
        if (dot && dot != stem) *dot = '\0';
        snprintf(imp.prefix, sizeof(imp.prefix), "%s", stem);
    }
    uint8_t *presxml = NULL, *relsxml = NULL;
    size_t preslen = 0, relslen = 0;
    int found = 0, rfound = 0, rc = -1;
    char aerr[256] = "";
    if (read_part(&arc, "ppt/presentation.xml", &presxml, &preslen, &found, aerr, sizeof(aerr)) != 0 || !found) {
        if (err && errcap) snprintf(err, errcap, "%s", aerr[0] ? aerr : "not a PowerPoint document: missing ppt/presentation.xml");
        goto done;
    }
    if (read_part(&arc, "ppt/_rels/presentation.xml.rels", &relsxml, &relslen, &rfound, aerr, sizeof(aerr)) != 0 || !rfound) {
        if (err && errcap) snprintf(err, errcap, "%s", aerr[0] ? aerr : "PowerPoint relationships part is missing or unreadable");
        goto done;
    }
    char xerr[256] = "";
    XNode *pres = xml_parse((const char *)presxml, preslen, xerr, sizeof(xerr));
    if (!pres) { if (err && errcap) snprintf(err, errcap, "invalid PPTX presentation XML: %s", xerr[0] ? xerr : "parse error"); goto done; }
    XNode *rels = xml_parse((const char *)relsxml, relslen, xerr, sizeof(xerr));
    if (!rels) { if (err && errcap) snprintf(err, errcap, "invalid PPTX relationships XML: %s", xerr[0] ? xerr : "parse error"); x_free(pres); goto done; }
    Rel *relv = NULL; int nrels = 0, crels = 0;
    for (XNode *r = rels->children; r; r = r->next) {
        if (r->is_text || !r->tag || strcmp(r->tag, "Relationship")) continue;
        const char *id = xa(r, "Id"); if (!id) id = xa(r, "id");
        const char *tgt = xa(r, "Target");
        if (!id || !tgt) continue;
        if (nrels == crels) {
            int nc = crels ? crels * 2 : 16;
            Rel *nr = (Rel *)realloc(relv, sizeof(Rel) * (size_t)nc);
            if (!nr) { if (err && errcap) snprintf(err, errcap, "out of memory reading relationships"); goto done_rels; }
            relv = nr; crels = nc;
        }
        relv[nrels].id = pc_strdup(id); relv[nrels].target = pc_strdup(tgt); nrels++;
    }
    XNode *list = xch(pres, "sldIdLst");
    PcBuf deckmd; memset(&deckmd, 0, sizeof(deckmd)); pc_buf_init(&deckmd);
    int nslides = 0;
    for (XNode *sid = list ? list->children : NULL; sid; sid = sid->next) {
        if (sid->is_text || !sid->tag || strcmp(sid->tag, "sldId")) continue;
        const char *rid = xa(sid, "r:id"); if (!rid) rid = xa(sid, "id");
        if (!rid) rid = NULL;
        /* The unprefixed id is the numeric slide id; look for the r:id attr explicitly. */
        for (XAttr *a = sid->attrs; a; a = a->next) if (!strcmp(a->name, "r:id")) { rid = a->value; break; }
        if (!rid) continue;
        const char *target = NULL;
        for (int i = 0; i < nrels; i++) if (!strcmp(relv[i].id, rid)) { target = relv[i].target; break; }
        if (!target) {
            if (err && errcap) snprintf(err, errcap, "PowerPoint slide relationship %s is missing", rid);
            goto done_deck;
        }
        char part[1024];
        normalize_target(target, part, sizeof(part));
        uint8_t *sxml = NULL; size_t slen = 0; int sfound = 0;
        if (read_part(&arc, part, &sxml, &slen, &sfound, aerr, sizeof(aerr)) != 0 || !sfound) {
            if (err && errcap) snprintf(err, errcap, "%s", aerr[0] ? aerr : "PowerPoint slide part is missing or unreadable");
            free(sxml);
            goto done_deck;
        }
        XNode *slide = xml_parse((const char *)sxml, slen, xerr, sizeof(xerr));
        free(sxml);
        if (!slide) { if (err && errcap) snprintf(err, errcap, "invalid PowerPoint slide XML (%s): %s", part, xerr[0] ? xerr : "parse error"); goto done_deck; }
        /* Optional per-slide relationships (image links and hyperlinks). */
        char rpart[1200];
        const char *slash = strrchr(part, '/');
        if (slash) snprintf(rpart, sizeof(rpart), "%.*s/_rels/%s.rels", (int)(slash - part), part, slash + 1);
        else rpart[0] = '\0';
        uint8_t *srelsxml = NULL; size_t srelslen = 0; int srfound = 0;
        Rel *srelv = NULL; int nsrels = 0, csrels = 0;
        XNode *srels = NULL;
        if (rpart[0] && read_part(&arc, rpart, &srelsxml, &srelslen, &srfound, aerr, sizeof(aerr)) != 0) {
            if (err && errcap) snprintf(err, errcap, "%s", aerr[0] ? aerr : "cannot read slide relationships");
            free(srelsxml); x_free(slide); goto done_deck;
        }
        if (srfound && srelslen) {
            srels = xml_parse((const char *)srelsxml, srelslen, xerr, sizeof(xerr));
            free(srelsxml); srelsxml = NULL;
            if (!srels) {
                if (err && errcap) snprintf(err, errcap, "invalid PowerPoint slide relationships XML (%s): %s", rpart, xerr[0] ? xerr : "parse error");
                x_free(slide); goto done_deck;
            }
            for (XNode *r = srels->children; r; r = r->next) {
                if (r->is_text || !r->tag || strcmp(r->tag, "Relationship")) continue;
                const char *id = xa(r, "Id"); if (!id) id = xa(r, "id");
                const char *tgt = xa(r, "Target");
                if (!id || !tgt) continue;
                if (nsrels == csrels) {
                    int nc = csrels ? csrels * 2 : 8;
                    Rel *nr = (Rel *)realloc(srelv, sizeof(Rel) * (size_t)nc);
                    if (!nr) { if (err && errcap) snprintf(err, errcap, "out of memory reading slide relationships"); rels_free(srelv, nsrels); x_free(srels); x_free(slide); goto done_deck; }
                    srelv = nr; csrels = nc;
                }
                srelv[nsrels].id = pc_strdup(id); srelv[nsrels].target = pc_strdup(tgt); nsrels++;
            }
        }
        free(srelsxml);
        if (nslides > 0) pc_buf_append(&deckmd, "\n\n---\n\n", 7);
        if (slide_markdown(&imp, slide, &deckmd, srelv, nsrels) != 0) {
            if (err && errcap) snprintf(err, errcap, "%s", imp.err[0] ? imp.err : "PowerPoint slide has no shape tree or cannot be read");
            rels_free(srelv, nsrels); x_free(srels); x_free(slide); goto done_deck;
        }
        rels_free(srelv, nsrels);
        x_free(srels);
        x_free(slide);
        nslides++;
    }
    if (nslides == 0) {
        if (err && errcap) snprintf(err, errcap, "PowerPoint deck contains no slides");
        goto done_deck;
    }
    pc_buf_cstr(&deckmd);
    Deck nd; deck_init(&nd);
    if (deck_split(&nd, deckmd.s ? deckmd.s : "", deckmd.len) != 0) {
        if (err && errcap) snprintf(err, errcap, "cannot split imported deck into slides");
        deck_free(&nd); goto done_deck;
    }
    deck_free(d);
    *d = nd;
    rc = 0;
done_deck:
    pc_buf_free(&deckmd);
done_rels:
    for (int ai = 0; ai < imp.nassets; ai++) { free(imp.assets[ai].part); free(imp.assets[ai].file); }
    free(imp.assets);
    rels_free(relv, nrels);
    x_free(pres);
    x_free(rels);
done:
    free(presxml); free(relsxml);
    archive_close(&arc);
    return rc;
}
