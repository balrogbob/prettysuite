/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* docx_import.c - import WordprocessingML .docx files back to Markdown.
 * Reuses shrinkpretty's archive reader for ZIP entries and parses the small
 * XML subset needed for document.xml, document.xml.rels and numbering.xml. */
#include "doc.h"
#include "pc.h"
#include "archive.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Minimal XML DOM                                                     */
/* ------------------------------------------------------------------ */

typedef struct XAttr {
    char *name;
    char *value;
    struct XAttr *next;
} XAttr;

typedef struct XNode {
    char *tag;              /* NULL for a text node */
    char *text;             /* decoded text for a text node */
    struct XNode *parent;
    struct XNode *children, *last, *next;
    XAttr *attrs;
    int is_text;
} XNode;

static void x_free_node(XNode *n)
{
    if (!n) return;
    XNode *c = n->children;
    while (c) { XNode *nx = c->next; x_free_node(c); c = nx; }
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

static int x_ci_equal(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static int x_ci_prefix(const char *s, const char *p)
{
    while (*p) {
        if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*p)) return 0;
        s++; p++;
    }
    return 1;
}

static void xml_utf8(PcBuf *b, unsigned long cp)
{
    char tmp[4];
    int n = 0;
    if (cp <= 0x7F) { tmp[0] = (char)cp; n = 1; }
    else if (cp <= 0x7FF) { tmp[0] = (char)(0xC0 | (cp >> 6)); tmp[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
    else if (cp <= 0xFFFF) { tmp[0] = (char)(0xE0 | (cp >> 12)); tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); tmp[2] = (char)(0x80 | (cp & 0x3F)); n = 3; }
    else if (cp <= 0x10FFFF) { tmp[0] = (char)(0xF0 | (cp >> 18)); tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); tmp[3] = (char)(0x80 | (cp & 0x3F)); n = 4; }
    else { tmp[0] = '?'; n = 1; }
    pc_buf_append(b, tmp, (size_t)n);
}

static void xml_decode(PcBuf *b, const char *s, size_t n)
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
            unsigned long cp = 0;
            int ok = 1;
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
            if (ok) xml_utf8(b, cp);
            else pc_buf_append(b, s + i, j - i + 1);
        } else {
            pc_buf_append(b, s + i, j - i + 1);
        }
        i = j + 1;
    }
}

typedef struct {
    const char *s;
    size_t n, pos;
    char *err;
    size_t errcap;
    size_t nodes;
} XmlParser;

static int xml_fail(XmlParser *p, const char *msg)
{
    if (p->err && p->errcap && !p->err[0]) snprintf(p->err, p->errcap, "%s", msg);
    return -1;
}

static void xml_ws(XmlParser *p)
{
    while (p->pos < p->n && isspace((unsigned char)p->s[p->pos])) p->pos++;
}

static char *xml_name(XmlParser *p)
{
    size_t start = p->pos;
    while (p->pos < p->n) {
        unsigned char c = (unsigned char)p->s[p->pos];
        if (isalnum(c) || c == '_' || c == '-' || c == ':' || c == '.') p->pos++;
        else break;
    }
    if (p->pos == start) return NULL;
    return pc_strndup(p->s + start, p->pos - start);
}

static char *xml_attr_value(XmlParser *p)
{
    xml_ws(p);
    if (p->pos >= p->n) return NULL;
    char q = p->s[p->pos];
    if (q != '"' && q != '\'') return NULL;
    p->pos++;
    size_t start = p->pos;
    while (p->pos < p->n && p->s[p->pos] != q) p->pos++;
    if (p->pos >= p->n) return NULL;
    PcBuf b;
    memset(&b, 0, sizeof(b));
    pc_buf_init(&b);
    xml_decode(&b, p->s + start, p->pos - start);
    p->pos++;
    pc_buf_cstr(&b);
    size_t len = 0;
    char *out = pc_buf_take(&b, &len);
    return out ? out : pc_strdup("");
}

static XNode *x_add_child(XNode *parent, XNode *child)
{
    child->parent = parent;
    if (!parent) return child;
    if (parent->last) parent->last->next = child;
    else parent->children = child;
    parent->last = child;
    return child;
}

static int xml_skip_decl(XmlParser *p, const char *end)
{
    size_t el = strlen(end);
    while (p->pos + el <= p->n) {
        if (!memcmp(p->s + p->pos, end, el)) { p->pos += el; return 0; }
        p->pos++;
    }
    return xml_fail(p, "unterminated XML declaration/comment");
}

static XNode *xml_parse(const char *s, size_t n, char *err, size_t errcap)
{
    XmlParser p;
    memset(&p, 0, sizeof(p));
    p.s = s; p.n = n; p.err = err; p.errcap = errcap;
    if (n >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) p.pos = 3;
    XNode *root = NULL, *cur = NULL;
    while (p.pos < p.n) {
        if (s[p.pos] != '<') {
            size_t start = p.pos;
            while (p.pos < p.n && s[p.pos] != '<') p.pos++;
            if (cur) {
                int allws = 1;
                for (size_t k = start; k < p.pos; k++) if (!isspace((unsigned char)s[k])) { allws = 0; break; }
                if (!allws || (cur->tag && !strcmp(cur->tag, "t"))) {
                    XNode *t = (XNode *)calloc(1, sizeof(XNode));
                    if (!t) { xml_fail(&p, "out of memory parsing XML"); break; }
                    t->is_text = 1;
                    PcBuf b;
                    memset(&b, 0, sizeof(b)); pc_buf_init(&b);
                    xml_decode(&b, s + start, p.pos - start);
                    pc_buf_cstr(&b);
                    size_t len = 0;
                    t->text = pc_buf_take(&b, &len);
                    if (!t->text) t->text = pc_strdup("");
                    x_add_child(cur, t);
                    p.nodes++;
                }
            }
            continue;
        }
        if (p.pos + 4 <= p.n && !memcmp(s + p.pos, "<!--", 4)) {
            p.pos += 4;
            if (xml_skip_decl(&p, "-->") != 0) break;
            continue;
        }
        if (p.pos + 9 <= p.n && !memcmp(s + p.pos, "<![CDATA[", 9)) {
            p.pos += 9;
            size_t start = p.pos;
            while (p.pos + 3 <= p.n && memcmp(s + p.pos, "]]>", 3)) p.pos++;
            if (p.pos + 3 > p.n) { xml_fail(&p, "unterminated CDATA"); break; }
            if (cur) {
                XNode *t = (XNode *)calloc(1, sizeof(XNode));
                if (!t) { xml_fail(&p, "out of memory parsing XML"); break; }
                t->is_text = 1;
                t->text = pc_strndup(s + start, p.pos - start);
                if (!t->text) t->text = pc_strdup("");
                x_add_child(cur, t);
            }
            p.pos += 3;
            continue;
        }
        if (p.pos + 2 <= p.n && s[p.pos + 1] == '?') {
            p.pos += 2;
            if (xml_skip_decl(&p, "?>") != 0) break;
            continue;
        }
        if (p.pos + 2 <= p.n && s[p.pos + 1] == '!') {
            /* DOCTYPE or similar: skip to matching '>' (no internal subsets expected). */
            p.pos += 2;
            while (p.pos < p.n && s[p.pos] != '>') p.pos++;
            if (p.pos < p.n) p.pos++;
            continue;
        }
        if (p.pos + 2 <= p.n && s[p.pos + 1] == '/') {
            p.pos += 2;
            char *nm = xml_name(&p);
            if (!nm) { xml_fail(&p, "malformed closing XML tag"); break; }
            const char *loc = x_local(nm);
            xml_ws(&p);
            if (p.pos < p.n && s[p.pos] == '>') p.pos++;
            if (!cur || !cur->tag || strcmp(cur->tag, loc)) {
                free(nm);
                xml_fail(&p, "mismatched closing XML tag");
                break;
            }
            free(nm);
            cur = cur->parent;
            continue;
        }
        p.pos++;
        char *raw = xml_name(&p);
        if (!raw) { xml_fail(&p, "malformed XML element"); break; }
        const char *loc = x_local(raw);
        XNode *node = (XNode *)calloc(1, sizeof(XNode));
        if (!node) { free(raw); xml_fail(&p, "out of memory parsing XML"); break; }
        node->tag = pc_strdup(loc);
        int selfclose = 0;
        for (;;) {
            xml_ws(&p);
            if (p.pos >= p.n) { x_free_node(node); xml_fail(&p, "unterminated XML start tag"); node = NULL; break; }
            if (s[p.pos] == '>') { p.pos++; break; }
            if (s[p.pos] == '/' && p.pos + 1 < p.n && s[p.pos + 1] == '>') { p.pos += 2; selfclose = 1; break; }
            char *an = xml_name(&p);
            if (!an) { x_free_node(node); xml_fail(&p, "malformed XML attribute"); node = NULL; break; }
            xml_ws(&p);
            if (p.pos >= p.n || s[p.pos] != '=') { free(an); x_free_node(node); xml_fail(&p, "XML attribute lacks value"); node = NULL; break; }
            p.pos++;
            char *av = xml_attr_value(&p);
            if (!av) { free(an); x_free_node(node); xml_fail(&p, "malformed XML attribute value"); node = NULL; break; }
            XAttr *a = (XAttr *)calloc(1, sizeof(XAttr));
            if (!a) { free(an); free(av); x_free_node(node); xml_fail(&p, "out of memory parsing XML"); node = NULL; break; }
            const char *aloc = x_local(an);
            a->name = pc_strdup(aloc);
            a->value = av;
            free(an);
            a->next = node->attrs;
            node->attrs = a;
        }
        free(raw);
        if (!node) break;
        if (!root) root = node;
        else if (cur) x_add_child(cur, node);
        else { x_free_node(node); xml_fail(&p, "multiple XML roots"); break; }
        p.nodes++;
        if (p.nodes > 3000000u) { xml_fail(&p, "XML document has too many nodes"); break; }
        if (!selfclose) cur = node;
    }
    if (!err || !err[0]) {
        if (!root) xml_fail(&p, "empty XML document");
        else if (cur) xml_fail(&p, "unclosed XML element");
    }
    if (err && err[0]) { x_free_node(root); root = NULL; }
    return root;
}

static const char *x_attr(const XNode *n, const char *name)
{
    if (!n) return NULL;
    for (XAttr *a = n->attrs; a; a = a->next) if (!strcmp(a->name, name)) return a->value;
    return NULL;
}

static XNode *x_child(const XNode *n, const char *tag)
{
    if (!n) return NULL;
    for (XNode *c = n->children; c; c = c->next) {
        if (!c->is_text && c->tag && !strcmp(c->tag, tag)) return c;
    }
    return NULL;
}

static const char *x_child_val(const XNode *n, const char *tag, const char *attr)
{
    XNode *c = x_child(n, tag);
    return c ? x_attr(c, attr) : NULL;
}

static int x_int_child(const XNode *n, const char *tag, const char *attr, int defv)
{
    const char *v = x_child_val(n, tag, attr);
    if (!v || !v[0]) return defv;
    char *end = NULL;
    long x = strtol(v, &end, 10);
    if (!end || *end) return defv;
    return (int)x;
}

/* ------------------------------------------------------------------ */
/* DOCX tables: relationships and numbering                            */
/* ------------------------------------------------------------------ */

typedef struct {
    char *id;
    char *target;
    int is_image;
} DxRel;

typedef struct {
    int numId;
    int fmt[9];      /* 1 bullet, 2 ordered, 0 unresolved */
    int start[9];
} DxNum;

typedef struct {
    int id;
    int fmt[9];
    int start[9];
} DxAbstract;

typedef struct {
    char *rel_id;
    char *media;
    char *file;
    int width, height, channels;
    int ok;
} DxImageRec;

typedef struct {
    int id;
    char *text;
    int used;
} DxFootnote;

typedef struct {
    DxRel *rels;
    int nrels, crels;
    DxNum *nums;
    int nnums, cnums;
    char err[256];
    /* Extended Markdown-export context (all optional). */
    const Archive *arc;
    const char *asset_dir;
    const char *asset_prefix;
    int extract_images;
    DxFootnote *footnotes;
    int nfootnotes, cfootnotes;
    int footnote_refs, footnote_missing;
    DxImageRec *imgs;
    int nimgs, cimgs;
    char **fonts;
    int nfonts, cfonts;
    char **styles;
    int nstyles, cstyles;
    int heading_counts[7];
    int para_count, list_count, task_count, table_count, code_count, quote_count, hr_count, link_count;
    int table_rows[64], table_cols[64], ntable_dims;
    int sections, has_pg;
    int pg_w, pg_h, mar_top, mar_right, mar_bottom, mar_left, mar_header, mar_footer, mar_gutter;
    int header_refs, footer_refs;
} Dxi;

static void dx_clear_err(Dxi *I) { I->err[0] = '\0'; }
static int dx_seterr(Dxi *I, const char *msg)
{
    if (!I->err[0]) snprintf(I->err, sizeof(I->err), "%s", msg);
    return -1;
}

static void dx_free_rels(Dxi *I)
{
    for (int i = 0; i < I->nrels; i++) { free(I->rels[i].id); free(I->rels[i].target); }
    free(I->rels);
    I->rels = NULL; I->nrels = I->crels = 0;
}

static void dx_free_nums(Dxi *I)
{
    free(I->nums);
    I->nums = NULL; I->nnums = I->cnums = 0;
}

static void dx_parse_rels(Dxi *I, XNode *root)
{
    if (!root) return;
    for (XNode *r = root->children; r; r = r->next) {
        if (r->is_text || !r->tag || strcmp(r->tag, "Relationship")) continue;
        const char *id = x_attr(r, "Id");
        if (!id) id = x_attr(r, "id");
        const char *tgt = x_attr(r, "Target");
        if (!id || !tgt) continue;
        if (I->nrels == I->crels) {
            int nc = I->crels ? I->crels * 2 : 16;
            DxRel *nr = (DxRel *)realloc(I->rels, sizeof(DxRel) * (size_t)nc);
            if (!nr) { dx_seterr(I, "out of memory reading DOCX relationships"); return; }
            I->rels = nr; I->crels = nc;
        }
        I->rels[I->nrels].id = pc_strdup(id);
        I->rels[I->nrels].target = pc_strdup(tgt);
        const char *typ = x_attr(r, "Type");
        I->rels[I->nrels].is_image = (typ && strstr(typ, "/image")) || strstr(tgt, "media/") != NULL;
        I->nrels++;
    }
}

static const char *dx_rel_target(Dxi *I, const char *id)
{
    if (!id) return NULL;
    for (int i = 0; i < I->nrels; i++) if (!strcmp(I->rels[i].id, id)) return I->rels[i].target;
    return NULL;
}

static void dx_add_unique(char ***arr, int *n, int *cap, const char *val)
{
    if (!val || !val[0] || val[0] == '+') return;
    for (int i = 0; i < *n; i++) if (!strcmp((*arr)[i], val)) return;
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 12;
        char **na = (char **)realloc(*arr, sizeof(char *) * (size_t)nc);
        if (!na) return;
        *arr = na; *cap = nc;
    }
    (*arr)[*n] = pc_strdup(val);
    if ((*arr)[*n]) (*n)++;
}

static void dx_scan_fonts_node(Dxi *I, const XNode *n)
{
    if (!n) return;
    if (!n->is_text && n->tag) {
        if (!strcmp(n->tag, "rFonts")) {
            static const char *attrs[] = { "ascii", "hAnsi", "eastAsia", "cs" };
            for (int k = 0; k < 4; k++) {
                const char *v = x_attr(n, attrs[k]);
                if (v) dx_add_unique(&I->fonts, &I->nfonts, &I->cfonts, v);
            }
        } else if (!strcmp(n->tag, "latin") || !strcmp(n->tag, "ea") || !strcmp(n->tag, "cs")) {
            const char *v = x_attr(n, "typeface");
            if (v) dx_add_unique(&I->fonts, &I->nfonts, &I->cfonts, v);
        } else if (!strcmp(n->tag, "font")) {
            const char *v = x_attr(n, "name");
            if (v) dx_add_unique(&I->fonts, &I->nfonts, &I->cfonts, v);
        }
    }
    for (const XNode *c = n->children; c; c = c->next) dx_scan_fonts_node(I, c);
}

static void dx_scan_layout_node(Dxi *I, const XNode *n)
{
    if (!n) return;
    if (!n->is_text && n->tag && !strcmp(n->tag, "sectPr")) {
        I->sections++;
        XNode *pg = x_child(n, "pgSz");
        if (pg) {
            I->has_pg = 1;
            const char *w = x_attr(pg, "w"), *h = x_attr(pg, "h");
            if (w) I->pg_w = atoi(w);
            if (h) I->pg_h = atoi(h);
        }
        XNode *pm = x_child(n, "pgMar");
        if (pm) {
            const char *a;
            if ((a = x_attr(pm, "top"))) I->mar_top = atoi(a);
            if ((a = x_attr(pm, "right"))) I->mar_right = atoi(a);
            if ((a = x_attr(pm, "bottom"))) I->mar_bottom = atoi(a);
            if ((a = x_attr(pm, "left"))) I->mar_left = atoi(a);
            if ((a = x_attr(pm, "header"))) I->mar_header = atoi(a);
            if ((a = x_attr(pm, "footer"))) I->mar_footer = atoi(a);
            if ((a = x_attr(pm, "gutter"))) I->mar_gutter = atoi(a);
        }
        for (XNode *c = n->children; c; c = c->next) {
            if (c->is_text || !c->tag) continue;
            if (!strcmp(c->tag, "headerReference")) I->header_refs++;
            else if (!strcmp(c->tag, "footerReference")) I->footer_refs++;
        }
    }
    for (const XNode *c = n->children; c; c = c->next) dx_scan_layout_node(I, c);
}

static DxAbstract *dx_find_abs(DxAbstract *abs, int n, int id)
{
    for (int i = 0; i < n; i++) if (abs[i].id == id) return &abs[i];
    return NULL;
}

static DxNum *dx_find_num(Dxi *I, int numid)
{
    for (int i = 0; i < I->nnums; i++) if (I->nums[i].numId == numid) return &I->nums[i];
    return NULL;
}

static void dx_parse_numbering(Dxi *I, XNode *root)
{
    if (!root) return;
    DxAbstract *abs = NULL;
    int nabs = 0, cabs = 0;
    for (XNode *c = root->children; c; c = c->next) {
        if (c->is_text || !c->tag || strcmp(c->tag, "abstractNum")) continue;
        const char *ids = x_attr(c, "abstractNumId");
        int id = ids ? atoi(ids) : nabs;
        if (nabs == cabs) {
            int nc = cabs ? cabs * 2 : 8;
            DxAbstract *na = (DxAbstract *)realloc(abs, sizeof(DxAbstract) * (size_t)nc);
            if (!na) { dx_seterr(I, "out of memory reading DOCX numbering"); break; }
            abs = na; cabs = nc;
        }
        DxAbstract *a = &abs[nabs++];
        memset(a, 0, sizeof(*a));
        a->id = id;
        for (int k = 0; k < 9; k++) a->start[k] = 1;
        for (XNode *lv = c->children; lv; lv = lv->next) {
            if (lv->is_text || !lv->tag || strcmp(lv->tag, "lvl")) continue;
            int il = x_int_child(lv, "ilvl", "val", 0);
            if (il < 0 || il > 8) continue;
            const char *nf = x_child_val(lv, "numFmt", "val");
            a->fmt[il] = (nf && x_ci_equal(nf, "bullet")) ? 1 : 2;
            a->start[il] = x_int_child(lv, "start", "val", 1);
        }
    }
    for (XNode *c = root->children; c; c = c->next) {
        if (c->is_text || !c->tag || strcmp(c->tag, "num")) continue;
        const char *nids = x_attr(c, "numId");
        if (!nids) continue;
        int nid = atoi(nids);
        int aid = x_int_child(c, "abstractNumId", "val", 0);
        DxAbstract *a = dx_find_abs(abs, nabs, aid);
        if (!a) continue;
        if (I->nnums == I->cnums) {
            int nc = I->cnums ? I->cnums * 2 : 16;
            DxNum *nn = (DxNum *)realloc(I->nums, sizeof(DxNum) * (size_t)nc);
            if (!nn) { dx_seterr(I, "out of memory reading DOCX numbering"); break; }
            I->nums = nn; I->cnums = nc;
        }
        DxNum *n = &I->nums[I->nnums++];
        memset(n, 0, sizeof(*n));
        n->numId = nid;
        for (int k = 0; k < 9; k++) { n->fmt[k] = a->fmt[k]; n->start[k] = a->start[k]; }
        for (XNode *ov = c->children; ov; ov = ov->next) {
            if (ov->is_text || !ov->tag || strcmp(ov->tag, "lvlOverride")) continue;
            int il = x_int_child(ov, "ilvl", "val", 0);
            if (il < 0 || il > 8) continue;
            int so = x_int_child(ov, "startOverride", "val", -1);
            if (so >= 0) n->start[il] = so;
        }
    }
    free(abs);
}

static int dx_num_info(Dxi *I, int numid, int lvl, int *fmt, int *start)
{
    if (lvl < 0) lvl = 0;
    if (lvl > 8) lvl = 8;
    DxNum *n = dx_find_num(I, numid);
    if (n && n->fmt[lvl]) {
        *fmt = n->fmt[lvl];
        *start = n->start[lvl] > 0 ? n->start[lvl] : 1;
        return 1;
    }
    /* Fallback for documents without numbering.xml or with unexpected level formats. */
    *fmt = (numid == 1) ? 1 : 2;
    *start = 1;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Markdown block collection                                           */
/* ------------------------------------------------------------------ */

enum { MDB_PARA = 1, MDB_LIST = 2, MDB_CODE = 3, MDB_TABLE = 4, MDB_HR = 5 };

typedef struct {
    char *text;
    size_t len;
    int kind;
    int list_level;
    int list_type;
    int list_numid;
} DxBlock;

typedef struct {
    DxBlock *blocks;
    int nblocks, cblocks;
    int list_init[9];
    int list_numid[9];
    int list_fmt[9];
    int list_counter[9];
} DxOut;

static void dx_out_free(DxOut *o)
{
    for (int i = 0; i < o->nblocks; i++) free(o->blocks[i].text);
    free(o->blocks);
    memset(o, 0, sizeof(*o));
}

static int dx_add_block(Dxi *I, DxOut *o, int kind, const char *text, size_t len)
{
    if (o->nblocks == o->cblocks) {
        int nc = o->cblocks ? o->cblocks * 2 : 32;
        DxBlock *nb = (DxBlock *)realloc(o->blocks, sizeof(DxBlock) * (size_t)nc);
        if (!nb) return dx_seterr(I, "out of memory building Markdown");
        o->blocks = nb; o->cblocks = nc;
    }
    char *copy = (char *)malloc(len + 1);
    if (!copy) return dx_seterr(I, "out of memory building Markdown");
    if (len) memcpy(copy, text, len);
    copy[len] = '\0';
    o->blocks[o->nblocks].text = copy;
    o->blocks[o->nblocks].len = len;
    o->blocks[o->nblocks].kind = kind;
    o->blocks[o->nblocks].list_level = 0;
    o->blocks[o->nblocks].list_type = 0;
    o->blocks[o->nblocks].list_numid = 0;
    o->nblocks++;
    if (kind != MDB_LIST) memset(o->list_init, 0, sizeof(o->list_init));
    return 0;
}

/* ------------------------------------------------------------------ */
/* Inline rendering                                                    */
/* ------------------------------------------------------------------ */

static int dx_append_plain(PcBuf *out, const char *s, size_t n)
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

static int dx_append_code(PcBuf *out, const char *s, size_t n, int force_fence)
{
    size_t maxrun = 0, run = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '`') { run++; if (run > maxrun) maxrun = run; }
        else run = 0;
    }
    size_t fence = maxrun + 1;
    if (fence < 1) fence = 1;
    char f[64];
    if (fence >= sizeof(f)) fence = sizeof(f) - 1;
    memset(f, '`', fence);
    if (!force_fence && n > 0 && (s[0] == '`' || s[n - 1] == '`' || isspace((unsigned char)s[0]) || isspace((unsigned char)s[n - 1]))) {
        if (pc_buf_append(out, f, fence) != 0 || pc_buf_appendc(out, ' ') != 0) return -1;
        if (pc_buf_append(out, s, n) != 0 || pc_buf_appendc(out, ' ') != 0) return -1;
    } else {
        if (pc_buf_append(out, f, fence) != 0 || pc_buf_append(out, s, n) != 0) return -1;
    }
    return pc_buf_append(out, f, fence) != 0 ? -1 : 0;
}

typedef struct {
    char *text;
    size_t len;
    int bold, italic, strike, code, raw;
} DxSeg;

typedef struct {
    DxSeg *v;
    int n, cap;
} SegVec;

static void seg_free(SegVec *s)
{
    for (int i = 0; i < s->n; i++) free(s->v[i].text);
    free(s->v);
    memset(s, 0, sizeof(*s));
}

static int seg_add(SegVec *s, const char *text, size_t len, int bold, int italic,
                   int strike, int code, int raw)
{
    if (len == 0) return 0;
    if (s->n > 0) {
        DxSeg *last = &s->v[s->n - 1];
        if (last->bold == bold && last->italic == italic && last->strike == strike &&
            last->code == code && last->raw == raw) {
            char *nt = (char *)realloc(last->text, last->len + len + 1);
            if (!nt) return -1;
            memcpy(nt + last->len, text, len);
            last->len += len;
            nt[last->len] = '\0';
            last->text = nt;
            return 0;
        }
    }
    if (s->n == s->cap) {
        int nc = s->cap ? s->cap * 2 : 16;
        DxSeg *nv = (DxSeg *)realloc(s->v, sizeof(DxSeg) * (size_t)nc);
        if (!nv) return -1;
        s->v = nv; s->cap = nc;
    }
    DxSeg *d = &s->v[s->n];
    memset(d, 0, sizeof(*d));
    d->text = (char *)malloc(len + 1);
    if (!d->text) return -1;
    memcpy(d->text, text, len);
    d->text[len] = '\0';
    d->len = len;
    d->bold = bold; d->italic = italic; d->strike = strike; d->code = code; d->raw = raw;
    s->n++;
    return 0;
}

static int seg_append(SegVec *dst, const SegVec *src)
{
    for (int i = 0; i < src->n; i++) {
        const DxSeg *s = &src->v[i];
        if (seg_add(dst, s->text, s->len, s->bold, s->italic, s->strike, s->code, s->raw) != 0) return -1;
    }
    return 0;
}

static int dx_read_part(const Archive *arc, const char *name, uint8_t **data, size_t *len,
                        int *found, char *err, size_t errcap);

static XNode *dx_find_desc(XNode *n, const char *tag)
{
    if (!n) return NULL;
    for (XNode *c = n->children; c; c = c->next) {
        if (c->is_text || !c->tag) continue;
        if (!strcmp(c->tag, tag)) return c;
        XNode *r = dx_find_desc(c, tag);
        if (r) return r;
    }
    return NULL;
}

static void dx_md_alt(char *dst, size_t cap, const char *src)
{
    size_t j = 0;
    if (!src || !src[0]) src = "image";
    for (size_t i = 0; src[i] && j + 1 < cap; i++) {
        unsigned char ch = (unsigned char)src[i];
        if (ch == '[' || ch == ']' || ch == '\n' || ch == '\r') ch = ' ';
        dst[j++] = (char)ch;
    }
    dst[j] = '\0';
    if (!j) snprintf(dst, cap, "image");
}

static int dx_collect_image(Dxi *I, XNode *node, SegVec *segs, int in_del)
{
    XNode *blip = dx_find_desc(node, "blip");
    const char *rid = blip ? x_attr(blip, "embed") : NULL;
    if (!rid && blip) rid = x_attr(blip, "link");
    if (!rid) {
        XNode *imd = dx_find_desc(node, "imagedata");
        if (imd) rid = x_attr(imd, "id");
    }
    if (!rid) return 0;
    const char *alt = NULL;
    XNode *dp = dx_find_desc(node, "docPr");
    if (dp) {
        alt = x_attr(dp, "descr");
        if (!alt || !alt[0]) alt = x_attr(dp, "name");
    }
    char alts[256];
    dx_md_alt(alts, sizeof(alts), alt);
    DxImageRec *rec = NULL;
    int ridx = -1;
    for (int i = 0; i < I->nimgs; i++) {
        if (I->imgs[i].rel_id && !strcmp(I->imgs[i].rel_id, rid)) { rec = &I->imgs[i]; ridx = i; break; }
    }
    if (!rec) {
        if (I->nimgs == I->cimgs) {
            int nc = I->cimgs ? I->cimgs * 2 : 8;
            DxImageRec *ni = (DxImageRec *)realloc(I->imgs, sizeof(DxImageRec) * (size_t)nc);
            if (!ni) return dx_seterr(I, "out of memory collecting DOCX images");
            I->imgs = ni; I->cimgs = nc;
        }
        rec = &I->imgs[I->nimgs];
        memset(rec, 0, sizeof(*rec));
        rec->rel_id = pc_strdup(rid ? rid : "");
        ridx = I->nimgs;
        I->nimgs++;
        const char *tgt = dx_rel_target(I, rid);
        if (tgt) {
            char media[1024];
            if (tgt[0] == '/') tgt++;
            if (!strncmp(tgt, "word/", 5)) snprintf(media, sizeof(media), "%s", tgt);
            else if (!strncmp(tgt, "media/", 6)) snprintf(media, sizeof(media), "word/%s", tgt);
            else snprintf(media, sizeof(media), "word/%s", tgt);
            rec->media = pc_strdup(media);
            if (I->extract_images && I->asset_dir && I->asset_dir[0] && I->arc) {
                const char *prefix = (I->asset_prefix && I->asset_prefix[0]) ? I->asset_prefix : "image";
                char fname[256], outpath[2048];
                snprintf(fname, sizeof(fname), "%s%d.png", prefix, ridx + 1);
                char pjoinerr[128] = "";
                if (pc_path_join(outpath, sizeof(outpath), I->asset_dir, fname) == 0) {
                    uint8_t *data = NULL; size_t dlen = 0; int found = 0;
                    char derr[160] = "";
                    if (dx_read_part(I->arc, media, &data, &dlen, &found, derr, sizeof(derr)) == 0 && found && data) {
                        int w = 0, h = 0, ch = 0;
                        char werr[160] = "";
                        if (doc_write_image_png(data, dlen, outpath, &w, &h, &ch, werr, sizeof(werr)) == 0) {
                            rec->ok = 1;
                            rec->width = w; rec->height = h; rec->channels = ch;
                            rec->file = pc_strdup(fname);
                        }
                    }
                    free(data);
                }
                (void)pjoinerr;
            }
        }
    }
    if (rec && rec->ok && rec->file && !in_del) {
        PcBuf link;
        memset(&link, 0, sizeof(link)); pc_buf_init(&link);
        pc_buf_append(&link, "![", 2);
        pc_buf_append(&link, alts, strlen(alts));
        pc_buf_append(&link, "](", 2);
        pc_buf_append(&link, rec->file, strlen(rec->file));
        pc_buf_appendc(&link, ')');
        int rc = 0;
        if (seg_add(segs, link.s ? link.s : "", link.len, 0, 0, 0, 0, 1) != 0) rc = -1;
        pc_buf_free(&link);
        return rc;
    }
    PcBuf ph;
    memset(&ph, 0, sizeof(ph)); pc_buf_init(&ph);
    pc_buf_append(&ph, "[image: ", 8);
    pc_buf_append(&ph, alts, strlen(alts));
    pc_buf_appendc(&ph, ']');
    int rc = seg_add(segs, ph.s ? ph.s : "", ph.len, 0, 1, 0, 0, 0);
    pc_buf_free(&ph);
    return rc;
}

static void dx_add_footnote_ref(Dxi *I, SegVec *segs, const char *idv)
{
    if (!idv || !idv[0]) return;
    char *end = NULL;
    long id = strtol(idv, &end, 10);
    if (!end || *end || id <= 0) return;
    char mark[40];
    snprintf(mark, sizeof(mark), "[^%ld]", id);
    if (seg_add(segs, mark, strlen(mark), 0, 0, 0, 0, 1) != 0) return;
    I->footnote_refs++;
    int found = 0;
    for (int i = 0; i < I->nfootnotes; i++) {
        if (I->footnotes[i].id == (int)id) { I->footnotes[i].used = 1; found = 1; break; }
    }
    if (!found) I->footnote_missing++;
}

static int dx_collect_run(Dxi *I, XNode *run, SegVec *segs)
{
    int bold = 0, italic = 0, strike = 0, code = 0;
    XNode *rPr = x_child(run, "rPr");
    if (rPr) {
        XNode *b = x_child(rPr, "b");
        if (b && !(x_attr(b, "val") && (!strcmp(x_attr(b, "val"), "0") || x_ci_equal(x_attr(b, "val"), "false")))) bold = 1;
        XNode *it = x_child(rPr, "i");
        if (it && !(x_attr(it, "val") && (!strcmp(x_attr(it, "val"), "0") || x_ci_equal(x_attr(it, "val"), "false")))) italic = 1;
        XNode *st = x_child(rPr, "strike");
        if (st && !(x_attr(st, "val") && (!strcmp(x_attr(st, "val"), "0") || x_ci_equal(x_attr(st, "val"), "false")))) strike = 1;
        const char *rs = x_child_val(rPr, "rStyle", "val");
        if (rs) dx_add_unique(&I->styles, &I->nstyles, &I->cstyles, rs);
        if (rs && x_ci_equal(rs, "CodeChar")) code = 1;
        XNode *rf = x_child(rPr, "rFonts");
        if (rf) {
            const char *fa = x_attr(rf, "ascii");
            if (!fa) fa = x_attr(rf, "hAnsi");
            if (fa && x_ci_equal(fa, "Consolas")) code = 1;
        }
    }
    PcBuf text;
    memset(&text, 0, sizeof(text));
    pc_buf_init(&text);
    for (XNode *c = run->children; c; c = c->next) {
        if (c->is_text) {
            if (c->text) pc_buf_append(&text, c->text, strlen(c->text));
            continue;
        }
        if (!c->tag) continue;
        if (!strcmp(c->tag, "t")) {
            for (XNode *t = c->children; t; t = t->next)
                if (t->is_text && t->text) pc_buf_append(&text, t->text, strlen(t->text));
        } else if (!strcmp(c->tag, "tab")) {
            pc_buf_appendc(&text, '\t');
        } else if (!strcmp(c->tag, "br") || !strcmp(c->tag, "cr")) {
            pc_buf_append(&text, "  \n", 3);
        } else if (!strcmp(c->tag, "noBreakHyphen")) {
            pc_buf_appendc(&text, '-');
        } else if (!strcmp(c->tag, "footnoteReference") || !strcmp(c->tag, "endnoteReference")) {
            if (text.len > 0) {
                if (seg_add(segs, text.s ? text.s : "", text.len, bold, italic, strike, code, 0) != 0) {
                    pc_buf_free(&text);
                    return -1;
                }
                pc_buf_free(&text);
                memset(&text, 0, sizeof(text));
                pc_buf_init(&text);
            }
            dx_add_footnote_ref(I, segs, x_attr(c, "id"));
        } else if (!strcmp(c->tag, "drawing") || !strcmp(c->tag, "pict") || !strcmp(c->tag, "object")) {
            if (text.len > 0) {
                if (seg_add(segs, text.s ? text.s : "", text.len, bold, italic, strike, code, 0) != 0) {
                    pc_buf_free(&text);
                    return -1;
                }
                pc_buf_free(&text);
                memset(&text, 0, sizeof(text));
                pc_buf_init(&text);
            }
            if (dx_collect_image(I, c, segs, 0) != 0) { pc_buf_free(&text); return -1; }
        }
    }
    int rc = 0;
    if (text.len > 0) rc = seg_add(segs, text.s, text.len, bold, italic, strike, code, 0);
    pc_buf_free(&text);
    return rc;
}

static int dx_emit_segments(PcBuf *out, const DxSeg *segs, int n)
{
    int ab = 0, ai = 0, as = 0;
    for (int k = 0; k < n; k++) {
        const DxSeg *s = &segs[k];
        if (s->raw || s->code) {
            if (ai) { if (pc_buf_appendc(out, '*') != 0) return -1; ai = 0; }
            if (ab) { if (pc_buf_append(out, "**", 2) != 0) return -1; ab = 0; }
            if (as) { if (pc_buf_append(out, "~~", 2) != 0) return -1; as = 0; }
            if (s->code) {
                if (dx_append_code(out, s->text, s->len, 0) != 0) return -1;
            } else {
                if (pc_buf_append(out, s->text, s->len) != 0) return -1;
            }
            continue;
        }
        int om = (as ? 4 : 0) | (ab ? 2 : 0) | (ai ? 1 : 0);
        int nm = (s->strike ? 4 : 0) | (s->bold ? 2 : 0) | (s->italic ? 1 : 0);
        if (om != nm) {
            if ((om & ~nm) == 0) {
                if (s->strike && !as) { if (pc_buf_append(out, "~~", 2) != 0) return -1; as = 1; }
                if (s->bold && !ab) { if (pc_buf_append(out, "**", 2) != 0) return -1; ab = 1; }
                if (s->italic && !ai) { if (pc_buf_appendc(out, '*') != 0) return -1; ai = 1; }
            } else if ((nm & ~om) == 0) {
                if (ai && !s->italic) { if (pc_buf_appendc(out, '*') != 0) return -1; ai = 0; }
                if (ab && !s->bold) { if (pc_buf_append(out, "**", 2) != 0) return -1; ab = 0; }
                if (as && !s->strike) { if (pc_buf_append(out, "~~", 2) != 0) return -1; as = 0; }
            } else {
                if (ai) { if (pc_buf_appendc(out, '*') != 0) return -1; ai = 0; }
                if (ab) { if (pc_buf_append(out, "**", 2) != 0) return -1; ab = 0; }
                if (as) { if (pc_buf_append(out, "~~", 2) != 0) return -1; as = 0; }
                if (s->strike) { if (pc_buf_append(out, "~~", 2) != 0) return -1; as = 1; }
                if (s->bold) { if (pc_buf_append(out, "**", 2) != 0) return -1; ab = 1; }
                if (s->italic) { if (pc_buf_appendc(out, '*') != 0) return -1; ai = 1; }
            }
        }
        if (dx_append_plain(out, s->text, s->len) != 0) return -1;
    }
    if (ai) { if (pc_buf_appendc(out, '*') != 0) return -1; }
    if (ab) { if (pc_buf_append(out, "**", 2) != 0) return -1; }
    if (as) { if (pc_buf_append(out, "~~", 2) != 0) return -1; }
    return 0;
}

static int dx_collect_children(Dxi *I, XNode *parent, SegVec *segs, int in_del);

static int dx_collect_node(Dxi *I, XNode *c, SegVec *segs, int in_del)
{
    if (c->is_text || !c->tag) return 0;
    if (!strcmp(c->tag, "pPr")) return 0;
    if (!strcmp(c->tag, "r")) return dx_collect_run(I, c, segs);
    if (!strcmp(c->tag, "footnoteReference") || !strcmp(c->tag, "endnoteReference")) {
        dx_add_footnote_ref(I, segs, x_attr(c, "id"));
        return 0;
    }
    if (!strcmp(c->tag, "hyperlink")) {
        const char *id = x_attr(c, "id");
        const char *url = dx_rel_target(I, id);
        SegVec sub;
        memset(&sub, 0, sizeof(sub));
        if (dx_collect_children(I, c, &sub, in_del) != 0) { seg_free(&sub); return -1; }
        int rc = 0;
        if (url && url[0] && !in_del) {
            I->link_count++;
            PcBuf rendered;
            memset(&rendered, 0, sizeof(rendered)); pc_buf_init(&rendered);
            if (dx_emit_segments(&rendered, sub.v, sub.n) != 0) rc = -1;
            pc_buf_cstr(&rendered);
            PcBuf link;
            memset(&link, 0, sizeof(link)); pc_buf_init(&link);
            if (!rc && pc_buf_appendc(&link, '[') != 0) rc = -1;
            if (!rc && pc_buf_append(&link, rendered.s ? rendered.s : "", rendered.len) != 0) rc = -1;
            if (!rc && pc_buf_append(&link, "](", 2) != 0) rc = -1;
            int need_angle = 0;
            for (size_t k = 0; url[k]; k++) if (isspace((unsigned char)url[k]) || url[k] == '(' || url[k] == ')') { need_angle = 1; break; }
            if (!rc && need_angle && pc_buf_appendc(&link, '<') != 0) rc = -1;
            if (!rc && pc_buf_append(&link, url, strlen(url)) != 0) rc = -1;
            if (!rc && need_angle && pc_buf_appendc(&link, '>') != 0) rc = -1;
            if (!rc && pc_buf_appendc(&link, ')') != 0) rc = -1;
            if (!rc && seg_add(segs, link.s ? link.s : "", link.len, 0, 0, 0, 0, 1) != 0) rc = -1;
            pc_buf_free(&link);
            pc_buf_free(&rendered);
        } else if (!rc) {
            rc = seg_append(segs, &sub);
        }
        seg_free(&sub);
        return rc;
    }
    if (!strcmp(c->tag, "del") || !strcmp(c->tag, "moveFrom") || !strcmp(c->tag, "commentReference")) return 0;
    if (!strcmp(c->tag, "ins") || !strcmp(c->tag, "moveTo") || !strcmp(c->tag, "smartTag") ||
        !strcmp(c->tag, "sdt") || !strcmp(c->tag, "sdtContent") || !strcmp(c->tag, "fldSimple") ||
        !strcmp(c->tag, "dir") || !strcmp(c->tag, "bdo") || !strcmp(c->tag, "customXml") ||
        !strcmp(c->tag, "AlternateContent")) {
        return dx_collect_children(I, c, segs, in_del);
    }
    if (!strcmp(c->tag, "bookmarkStart") || !strcmp(c->tag, "bookmarkEnd") ||
        !strcmp(c->tag, "proofErr") || !strcmp(c->tag, "commentRangeStart") ||
        !strcmp(c->tag, "commentRangeEnd")) return 0;
    return 0;
}

static int dx_collect_children(Dxi *I, XNode *parent, SegVec *segs, int in_del)
{
    for (XNode *c = parent->children; c; c = c->next) {
        if (dx_collect_node(I, c, segs, in_del) != 0) return -1;
    }
    return 0;
}

static int dx_inline_para(Dxi *I, XNode *p, PcBuf *out)
{
    SegVec segs;
    memset(&segs, 0, sizeof(segs));
    if (dx_collect_children(I, p, &segs, 0) != 0) { seg_free(&segs); return -1; }
    int rc = dx_emit_segments(out, segs.v, segs.n);
    seg_free(&segs);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Block rendering                                                     */
/* ------------------------------------------------------------------ */

static XNode *dx_ppr(XNode *p) { return x_child(p, "pPr"); }

static const char *dx_style(XNode *p)
{
    XNode *pPr = dx_ppr(p);
    return pPr ? x_child_val(pPr, "pStyle", "val") : NULL;
}

static int dx_heading_level(const char *style)
{
    if (!style) return 0;
    if (x_ci_prefix(style, "Heading")) {
        const char *s = style + 7;
        while (*s == ' ') s++;
        if (*s >= '1' && *s <= '6' && !s[1]) return *s - '0';
    }
    if (x_ci_equal(style, "Title")) return 1;
    return 0;
}

static int dx_is_quote_style(const char *s)
{
    return s && (x_ci_equal(s, "Quote") || x_ci_equal(s, "IntenseQuote") || x_ci_equal(s, "BlockText") || x_ci_equal(s, "BlockQuote"));
}

static int dx_is_code_style(const char *s)
{
    return s && (x_ci_equal(s, "CodeBlock") || x_ci_equal(s, "Code") || x_ci_equal(s, "SourceCode") ||
                 x_ci_equal(s, "HTMLPreformatted") || x_ci_equal(s, "Preformatted") || x_ci_equal(s, "MacHTML" ));
}

static int dx_is_hr_style(const char *s)
{
    return s && (x_ci_equal(s, "HorizontalRule") || x_ci_equal(s, "Horizontal Rule"));
}

static void dx_trim(PcBuf *b)
{
    if (!b->s) return;
    size_t start = 0, end = b->len;
    while (start < end && (b->s[start] == ' ' || b->s[start] == '\t' || b->s[start] == '\r' || b->s[start] == '\n')) start++;
    while (end > start && (b->s[end - 1] == ' ' || b->s[end - 1] == '\t' || b->s[end - 1] == '\r' || b->s[end - 1] == '\n')) end--;
    if (start > 0) memmove(b->s, b->s + start, end - start);
    b->len = end - start;
    if (b->s) b->s[b->len] = '\0';
}

static int dx_collect_footnotes(Dxi *I, XNode *root)
{
    if (!root) return 0;
    for (XNode *fn = root->children; fn; fn = fn->next) {
        if (fn->is_text || !fn->tag || strcmp(fn->tag, "footnote")) continue;
        const char *type = x_attr(fn, "type");
        if (type && (x_ci_equal(type, "separator") || x_ci_equal(type, "continuationSeparator") ||
                     x_ci_equal(type, "continuationNotice"))) continue;
        const char *idv = x_attr(fn, "id");
        if (!idv || !idv[0]) continue;
        char *end = NULL;
        long id = strtol(idv, &end, 10);
        if (!end || *end || id <= 0) continue;
        PcBuf txt;
        memset(&txt, 0, sizeof(txt));
        pc_buf_init(&txt);
        for (XNode *p = fn->children; p; p = p->next) {
            if (p->is_text || !p->tag || strcmp(p->tag, "p")) continue;
            if (txt.len > 0) pc_buf_appendc(&txt, ' ');
            if (dx_inline_para(I, p, &txt) != 0) {
                pc_buf_free(&txt);
                return dx_seterr(I, "out of memory reading footnote");
            }
        }
        dx_trim(&txt);
        if (txt.len > 0) {
            if (I->nfootnotes == I->cfootnotes) {
                int nc = I->cfootnotes ? I->cfootnotes * 2 : 8;
                DxFootnote *nf = (DxFootnote *)realloc(I->footnotes, sizeof(DxFootnote) * (size_t)nc);
                if (!nf) { pc_buf_free(&txt); return dx_seterr(I, "out of memory reading footnotes"); }
                I->footnotes = nf;
                I->cfootnotes = nc;
            }
            pc_buf_cstr(&txt);
            size_t l = 0;
            char *copy = pc_buf_take(&txt, &l);
            if (!copy) { pc_buf_free(&txt); return dx_seterr(I, "out of memory reading footnote"); }
            I->footnotes[I->nfootnotes].id = (int)id;
            I->footnotes[I->nfootnotes].text = copy;
            I->footnotes[I->nfootnotes].used = 0;
            I->nfootnotes++;
        }
        pc_buf_free(&txt);
    }
    return 0;
}

static int dx_emit_paragraph(Dxi *I, DxOut *O, XNode *p)
{
    if (!p || !p->tag || strcmp(p->tag, "p")) return 0;
    const char *style = dx_style(p);
    if (style) dx_add_unique(&I->styles, &I->nstyles, &I->cstyles, style);
    if (dx_is_hr_style(style)) { I->hr_count++; return dx_add_block(I, O, MDB_HR, "---", 3); }
    if (dx_is_code_style(style)) return 0; /* handled with consecutive code paragraphs */

    XNode *pPr = dx_ppr(p);
    int level = 0, fmt = 0, numid = 0, start = 1;
    XNode *numPr = pPr ? x_child(pPr, "numPr") : NULL;
    if (numPr) {
        int lvl = x_int_child(numPr, "ilvl", "val", 0);
        int nid = x_int_child(numPr, "numId", "val", 0);
        if (lvl < 0) lvl = 0;
        if (lvl > 8) lvl = 8;
        if (nid > 0) {
            level = lvl; numid = nid;
            dx_num_info(I, numid, level, &fmt, &start);
        }
    }
    if (!numid && style) {
        if (x_ci_prefix(style, "ListBullet") || x_ci_prefix(style, "ListContinue")) {
            fmt = 1; numid = -1;
            const char *tail = style + strlen("ListBullet");
            if (x_ci_prefix(style, "ListContinue")) tail = style + strlen("ListContinue");
            if (*tail >= '1' && *tail <= '9' && !tail[1]) level = *tail - '1';
        } else if (x_ci_prefix(style, "ListNumber")) {
            fmt = 2; numid = -2;
            const char *tail = style + strlen("ListNumber");
            if (*tail >= '1' && *tail <= '9' && !tail[1]) level = *tail - '1';
        }
    }

    PcBuf content;
    memset(&content, 0, sizeof(content));
    pc_buf_init(&content);
    if (dx_inline_para(I, p, &content) != 0) { pc_buf_free(&content); return -1; }
    dx_trim(&content);
    if (content.len == 0) { pc_buf_free(&content); return 0; }

    int heading = dx_heading_level(style);
    if (heading > 0) {
        if (heading > 6) heading = 6;
        I->heading_counts[heading]++;
        PcBuf line;
        memset(&line, 0, sizeof(line)); pc_buf_init(&line);
        for (int k = 0; k < heading; k++) pc_buf_appendc(&line, '#');
        pc_buf_appendc(&line, ' ');
        pc_buf_append(&line, content.s ? content.s : "", content.len);
        int rc = dx_add_block(I, O, MDB_PARA, line.s ? line.s : "", line.len);
        pc_buf_free(&line); pc_buf_free(&content);
        return rc;
    }
    if (dx_is_quote_style(style)) {
        I->quote_count++;
        PcBuf line;
        memset(&line, 0, sizeof(line)); pc_buf_init(&line);
        size_t pos = 0;
        while (pos <= content.len) {
            size_t eol = pos;
            while (eol < content.len && content.s[eol] != '\n') eol++;
            pc_buf_append(&line, "> ", 2);
            pc_buf_append(&line, content.s + pos, eol - pos);
            if (eol < content.len) pc_buf_appendc(&line, '\n');
            if (eol >= content.len) break;
            pos = eol + 1;
        }
        int rc = dx_add_block(I, O, MDB_PARA, line.s ? line.s : "", line.len);
        pc_buf_free(&line); pc_buf_free(&content);
        return rc;
    }
    if (fmt == 1 || fmt == 2) {
        I->list_count++;
        if (fmt == 1 && content.len >= 4 && content.s[0] == '[' && content.s[2] == ']' && content.s[3] == ' ' &&
            (content.s[1] == 'x' || content.s[1] == 'X' || content.s[1] == ' ')) I->task_count++;
        if (level < 0) level = 0;
        if (level > 8) level = 8;
        for (int d = level + 1; d < 9; d++) O->list_init[d] = 0;
        if (!O->list_init[level] || O->list_numid[level] != numid || O->list_fmt[level] != fmt) {
            O->list_init[level] = 1;
            O->list_numid[level] = numid;
            O->list_fmt[level] = fmt;
            O->list_counter[level] = start > 0 ? start : 1;
        }
        char marker[64];
        if (fmt == 1) snprintf(marker, sizeof(marker), "%s", "- ");
        else {
            int num = O->list_counter[level]++;
            snprintf(marker, sizeof(marker), "%d. ", num);
        }
        PcBuf line;
        memset(&line, 0, sizeof(line)); pc_buf_init(&line);
        for (int k = 0; k < level; k++) pc_buf_append(&line, "    ", 4);
        if (fmt == 1 && content.len >= 4 && content.s[0] == '[' && content.s[2] == ']' && content.s[3] == ' ' &&
            (content.s[1] == 'x' || content.s[1] == 'X' || content.s[1] == ' ')) {
            if (content.s[1] == ' ') pc_buf_append(&line, "- [ ] ", 6);
            else pc_buf_append(&line, "- [x] ", 6);
            pc_buf_append(&line, content.s + 4, content.len - 4);
        } else {
            pc_buf_append(&line, marker, strlen(marker));
            pc_buf_append(&line, content.s, content.len);
        }
        int rc = dx_add_block(I, O, MDB_LIST, line.s ? line.s : "", line.len);
        if (rc == 0 && O->nblocks > 0) {
            DxBlock *lb = &O->blocks[O->nblocks - 1];
            lb->list_level = level;
            lb->list_type = fmt;
            lb->list_numid = numid;
        }
        pc_buf_free(&line); pc_buf_free(&content);
        return rc;
    }
    I->para_count++;
    int rc = dx_add_block(I, O, MDB_PARA, content.s ? content.s : "", content.len);
    pc_buf_free(&content);
    return rc;
}

static void dx_code_text(Dxi *I, XNode *p, PcBuf *out)
{
    (void)I;
    for (XNode *c = p->children; c; c = c->next) {
        if (c->is_text || !c->tag) continue;
        if (!strcmp(c->tag, "pPr")) continue;
        if (!strcmp(c->tag, "r")) {
            for (XNode *t = c->children; t; t = t->next) {
                if (t->is_text || !t->tag) continue;
                if (!strcmp(t->tag, "t")) {
                    for (XNode *x = t->children; x; x = x->next)
                        if (x->is_text && x->text) pc_buf_append(out, x->text, strlen(x->text));
                } else if (!strcmp(t->tag, "tab")) {
                    pc_buf_appendc(out, '\t');
                } else if (!strcmp(t->tag, "br") || !strcmp(t->tag, "cr")) {
                    pc_buf_appendc(out, '\n');
                } else if (!strcmp(t->tag, "noBreakHyphen")) {
                    pc_buf_appendc(out, '-');
                }
            }
        } else if (!strcmp(c->tag, "hyperlink") || !strcmp(c->tag, "ins") || !strcmp(c->tag, "sdt")) {
            dx_code_text(I, c, out);
        }
    }
}

static int dx_is_whitespace_node(XNode *n)
{
    if (!n) return 1;
    if (!n->is_text) return 0;
    if (!n->text) return 1;
    for (const char *p = n->text; *p; p++) if (!isspace((unsigned char)*p)) return 0;
    return 1;
}

static void dx_cell_text(Dxi *I, XNode *tc, PcBuf *out, int *align_out)
{
    if (align_out) *align_out = 0;
    int first = 1;
    for (XNode *c = tc->children; c; c = c->next) {
        if (c->is_text || !c->tag) continue;
        if (!strcmp(c->tag, "p")) {
            PcBuf cell;
            memset(&cell, 0, sizeof(cell)); pc_buf_init(&cell);
            dx_inline_para(I, c, &cell);
            dx_trim(&cell);
            /* Replace newlines with <br> and pipes with escaped pipes. */
            PcBuf esc;
            memset(&esc, 0, sizeof(esc)); pc_buf_init(&esc);
            for (size_t k = 0; cell.s && k < cell.len; k++) {
                char ch = cell.s[k];
                if (ch == '|') pc_buf_append(&esc, "\\|", 2);
                else if (ch == '\n') pc_buf_append(&esc, "<br>", 4);
                else pc_buf_appendc(&esc, ch);
            }
            pc_buf_cstr(&esc);
            if (!first) pc_buf_append(out, "<br>", 4);
            if (esc.len) pc_buf_append(out, esc.s, esc.len);
            if (align_out && *align_out == 0) {
                XNode *pPr = dx_ppr(c);
                const char *jc = pPr ? x_child_val(pPr, "jc", "val") : NULL;
                if (jc && x_ci_equal(jc, "center")) *align_out = 1;
                else if (jc && x_ci_equal(jc, "right")) *align_out = 2;
            }
            pc_buf_free(&esc);
            pc_buf_free(&cell);
            first = 0;
        }
    }
}

static void dx_emit_table(Dxi *I, DxOut *O, XNode *tbl)
{
    typedef struct { char *cells[64]; int ncols; int align[64]; } RowDraft;
    RowDraft *rows = NULL;
    int nrows = 0, crows = 0, maxcols = 0;
    for (XNode *tr = tbl->children; tr; tr = tr->next) {
        if (tr->is_text || !tr->tag || strcmp(tr->tag, "tr")) continue;
        if (nrows == crows) {
            int nc = crows ? crows * 2 : 8;
            RowDraft *nr = (RowDraft *)realloc(rows, sizeof(RowDraft) * (size_t)nc);
            if (!nr) { dx_seterr(I, "out of memory reading DOCX table"); goto done; }
            rows = nr; crows = nc;
        }
        RowDraft *r = &rows[nrows];
        memset(r, 0, sizeof(*r));
        int ncols = 0;
        for (XNode *tc = tr->children; tc; tc = tc->next) {
            if (tc->is_text || !tc->tag || strcmp(tc->tag, "tc")) continue;
            if (ncols >= 64) break;
            PcBuf cell;
            memset(&cell, 0, sizeof(cell)); pc_buf_init(&cell);
            int align = 0;
            dx_cell_text(I, tc, &cell, &align);
            pc_buf_cstr(&cell);
            r->cells[ncols] = pc_buf_take(&cell, NULL);
            if (!r->cells[ncols]) r->cells[ncols] = pc_strdup(""); 
            r->align[ncols] = align;
            ncols++;
        }
        r->ncols = ncols;
        if (ncols > maxcols) maxcols = ncols;
        nrows++;
    }
    if (nrows == 0 || maxcols == 0) goto done;
    I->table_count++;
    if (I->ntable_dims < 64) {
        I->table_rows[I->ntable_dims] = nrows;
        I->table_cols[I->ntable_dims] = maxcols;
        I->ntable_dims++;
    }
    PcBuf out;
    memset(&out, 0, sizeof(out)); pc_buf_init(&out);
    for (int ri = 0; ri < nrows; ri++) {
        RowDraft *r = &rows[ri];
        pc_buf_appendc(&out, '|');
        for (int ci = 0; ci < maxcols; ci++) {
            pc_buf_appendc(&out, ' ');
            if (ci < r->ncols && r->cells[ci]) pc_buf_append(&out, r->cells[ci], strlen(r->cells[ci]));
            pc_buf_append(&out, " |", 2);
        }
        pc_buf_appendc(&out, '\n');
        if (ri == 0) {
            pc_buf_appendc(&out, '|');
            for (int ci = 0; ci < maxcols; ci++) {
                int al = ci < r->ncols ? r->align[ci] : 0;
                if (al == 1) pc_buf_append(&out, " :---: |", 8);
                else if (al == 2) pc_buf_append(&out, " ---: |", 7);
                else pc_buf_append(&out, " :--- |", 7);
            }
            pc_buf_appendc(&out, '\n');
        }
    }
    pc_buf_cstr(&out);
    size_t len = out.len;
    if (len > 0 && out.s[len - 1] == '\n') len--;
    dx_add_block(I, O, MDB_TABLE, out.s ? out.s : "", len);
    pc_buf_free(&out);
done:
    for (int ri = 0; ri < nrows; ri++) for (int ci = 0; ci < rows[ri].ncols; ci++) free(rows[ri].cells[ci]);
    free(rows);
}

static int dx_blocks(Dxi *I, DxOut *O, XNode *container)
{
    if (!container) return 0;
    XNode *c = container->children;
    while (c) {
        if (c->is_text || !c->tag) { c = c->next; continue; }
        if (!strcmp(c->tag, "p")) {
            const char *style = dx_style(c);
            if (dx_is_code_style(style)) {
                PcBuf code;
                memset(&code, 0, sizeof(code)); pc_buf_init(&code);
                size_t maxrun = 0, run = 0;
                int firstline = 1;
                XNode *scan = c;
                while (scan) {
                    if (!scan->is_text && scan->tag && !strcmp(scan->tag, "p") && dx_is_code_style(dx_style(scan))) {
                        PcBuf line;
                        memset(&line, 0, sizeof(line)); pc_buf_init(&line);
                        dx_code_text(I, scan, &line);
                        pc_buf_cstr(&line);
                        for (size_t k = 0; k < line.len; k++) {
                            if (line.s[k] == '`') { run++; if (run > maxrun) maxrun = run; }
                            else run = 0;
                        }
                        if (!firstline) pc_buf_appendc(&code, '\n');
                        if (line.len) pc_buf_append(&code, line.s, line.len);
                        pc_buf_free(&line);
                        firstline = 0;
                        scan = scan->next;
                        while (scan && dx_is_whitespace_node(scan)) scan = scan->next;
                    } else if (scan == c) {
                        scan = scan->next;
                    } else break;
                }
                /* Put the opening fence on its own line, then code lines, then closing fence. */
                PcBuf wrapped;
                memset(&wrapped, 0, sizeof(wrapped)); pc_buf_init(&wrapped);
                size_t fence = maxrun + 1;
                if (fence < 3) fence = 3;
                char fs[64];
                if (fence >= sizeof(fs)) fence = sizeof(fs) - 1;
                memset(fs, '`', fence);
                pc_buf_append(&wrapped, fs, fence);
                pc_buf_appendc(&wrapped, '\n');
                if (code.len) pc_buf_append(&wrapped, code.s, code.len);
                if (code.len) pc_buf_appendc(&wrapped, '\n');
                pc_buf_append(&wrapped, fs, fence);
                pc_buf_cstr(&wrapped);
                I->code_count++;
                dx_add_block(I, O, MDB_CODE, wrapped.s ? wrapped.s : "", wrapped.len);
                pc_buf_free(&wrapped);
                pc_buf_free(&code);
                c = scan;
                continue;
            }
            if (dx_emit_paragraph(I, O, c) != 0) return -1;
            c = c->next;
            continue;
        }
        if (!strcmp(c->tag, "tbl")) { dx_emit_table(I, O, c); c = c->next; continue; }
        if (!strcmp(c->tag, "sdt")) {
            XNode *sc = x_child(c, "sdtContent");
            if (sc) { if (dx_blocks(I, O, sc) != 0) return -1; }
            c = c->next; continue;
        }
        if (!strcmp(c->tag, "ins") || !strcmp(c->tag, "customXml") || !strcmp(c->tag, "smartTag")) {
            if (dx_blocks(I, O, c) != 0) return -1;
            c = c->next; continue;
        }
        c = c->next;
    }
    return 0;
}

static int dx_join(Dxi *I, DxOut *O, PcBuf *out)
{
    for (int i = 0; i < O->nblocks; i++) {
        if (i > 0) {
            int single = 0;
            if (O->blocks[i - 1].kind == MDB_LIST && O->blocks[i].kind == MDB_LIST) {
                const DxBlock *a = &O->blocks[i - 1];
                const DxBlock *b = &O->blocks[i];
                if (b->list_level > 0 || a->list_level > 0) single = 1;
                else if (a->list_type == b->list_type && a->list_numid == b->list_numid) single = 1;
            }
            if (single) {
                if (pc_buf_appendc(out, '\n') != 0) return dx_seterr(I, "out of memory building Markdown");
            } else {
                if (pc_buf_append(out, "\n\n", 2) != 0) return dx_seterr(I, "out of memory building Markdown");
            }
        }
        if (O->blocks[i].len && pc_buf_append(out, O->blocks[i].text, O->blocks[i].len) != 0)
            return dx_seterr(I, "out of memory building Markdown");
    }
    if (O->nblocks > 0 && (out->len == 0 || out->s[out->len - 1] != '\n')) {
        if (pc_buf_appendc(out, '\n') != 0) return dx_seterr(I, "out of memory building Markdown");
    }
    pc_buf_cstr(out);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Package helpers and public entry point                              */
/* ------------------------------------------------------------------ */

static int dx_read_part(const Archive *arc, const char *name, uint8_t **data, size_t *len,
                        int *found, char *err, size_t errcap)
{
    *data = NULL; *len = 0; *found = 0;
    for (size_t i = 0; i < arc->nentries; i++) {
        const ArchiveEntry *e = &arc->entries[i];
        if (e->type != ARC_FILE) continue;
        if (!strcmp(e->name, name)) {
            *found = 1;
            if (archive_read_entry(arc, e, data, len, err, errcap) != 0) return -1;
            return 0;
        }
    }
    return 0;
}

static void dx_free_extended(Dxi *I)
{
    for (int i = 0; i < I->nimgs; i++) {
        free(I->imgs[i].rel_id);
        free(I->imgs[i].media);
        free(I->imgs[i].file);
    }
    free(I->imgs);
    I->imgs = NULL; I->nimgs = I->cimgs = 0;
    for (int i = 0; i < I->nfonts; i++) free(I->fonts[i]);
    free(I->fonts); I->fonts = NULL; I->nfonts = I->cfonts = 0;
    for (int i = 0; i < I->nstyles; i++) free(I->styles[i]);
    free(I->styles); I->styles = NULL; I->nstyles = I->cstyles = 0;
    for (int i = 0; i < I->nfootnotes; i++) free(I->footnotes[i].text);
    free(I->footnotes); I->footnotes = NULL; I->nfootnotes = I->cfootnotes = 0;
}

static int dx_build_report(Dxi *I, char **out_report)
{
    PcBuf r;
    memset(&r, 0, sizeof(r)); pc_buf_init(&r);
    const char *nl = "\n";
    pc_buf_append(&r, "## Original document layout and resources\n\n", strlen("## Original document layout and resources\n\n"));
    pc_buf_append(&r, "- **Source format:** Microsoft Word `.docx` (Office Open XML WordprocessingML)", strlen("- **Source format:** Microsoft Word `.docx` (Office Open XML WordprocessingML)")); pc_buf_append(&r, nl, 1);
    int headings = 0;
    for (int k = 1; k <= 6; k++) headings += I->heading_counts[k];
    pc_buf_append(&r, "- **Page layout:** ", strlen("- **Page layout:** "));
    if (I->sections > 0) {
        pc_buf_appendf(&r, "%d section(s); page %d×%d twips", I->sections, I->pg_w, I->pg_h);
        if (I->pg_w == 12240 && I->pg_h == 15840) pc_buf_append(&r, " (US Letter, 8.5×11 in)", strlen(" (US Letter, 8.5×11 in)"));
        else if (I->pg_w == 11906 && I->pg_h == 16838) pc_buf_append(&r, " (A4, 210×297 mm)", strlen(" (A4, 210×297 mm)"));
        pc_buf_appendf(&r, "; margins top/right/bottom/left %d/%d/%d/%d twips; header/footer %d/%d twips; gutter %d; header/footer references %d/%d.",
                       I->mar_top, I->mar_right, I->mar_bottom, I->mar_left, I->mar_header, I->mar_footer,
                       I->mar_gutter, I->header_refs, I->footer_refs);
    } else {
        pc_buf_append(&r, "no page/section properties recorded in the document XML.", strlen("no page/section properties recorded in the document XML."));
    }
    pc_buf_append(&r, nl, 1);
    pc_buf_appendf(&r, "- **Content structure:** %d heading(s)", headings);
    for (int k = 1; k <= 6; k++) {
        if (I->heading_counts[k]) pc_buf_appendf(&r, ", H%d×%d", k, I->heading_counts[k]);
    }
    pc_buf_appendf(&r, "; %d paragraph(s); %d list item(s)", I->para_count, I->list_count);
    if (I->task_count) pc_buf_appendf(&r, " (%d task item(s))", I->task_count);
    pc_buf_appendf(&r, "; %d table(s)", I->table_count);
    for (int k = 0; k < I->ntable_dims && k < 8; k++) {
        pc_buf_appendf(&r, "%s%d×%d", k ? ", " : " (", I->table_rows[k], I->table_cols[k]);
    }
    if (I->ntable_dims > 0) pc_buf_append(&r, ")", strlen(")"));
    else if (I->table_count > I->ntable_dims) pc_buf_append(&r, " (dimensions unavailable)", strlen(" (dimensions unavailable)"));
    pc_buf_appendf(&r, "; %d code block(s); %d blockquote paragraph(s); %d horizontal rule(s); %d hyperlink(s).",
                   I->code_count, I->quote_count, I->hr_count, I->link_count);
    int used_footnotes = 0;
    for (int i = 0; i < I->nfootnotes; i++) if (I->footnotes[i].used) used_footnotes++;
    if (I->footnote_refs > 0 || I->nfootnotes > 0) {
        pc_buf_appendf(&r, " Footnotes: %d reference(s) rendered as [^n]; %d definition(s) appended at the end of the Markdown.",
                       I->footnote_refs, used_footnotes);
        if (I->footnote_missing > 0)
            pc_buf_appendf(&r, " %d reference(s) had no matching definition in word/footnotes.xml.", I->footnote_missing);
    }
    pc_buf_append(&r, nl, 1);
    pc_buf_append(&r, "- **Styles used:** ", strlen("- **Styles used:** "));
    if (I->nstyles == 0) pc_buf_append(&r, "none (default Normal paragraphs only)", strlen("none (default Normal paragraphs only)"));
    else for (int i = 0; i < I->nstyles; i++) pc_buf_appendf(&r, "%s%s", i ? ", " : "", I->styles[i]);
    pc_buf_append(&r, nl, 1);
    pc_buf_append(&r, "- **Fonts declared/referenced in package:** ", strlen("- **Fonts declared/referenced in package:** "));
    if (I->nfonts == 0) pc_buf_append(&r, "none explicitly referenced (application default)", strlen("none explicitly referenced (application default)"));
    else for (int i = 0; i < I->nfonts; i++) pc_buf_appendf(&r, "%s%s", i ? ", " : "", I->fonts[i]);
    pc_buf_append(&r, nl, 1);
    pc_buf_append(&r, "- **Embedded images:** ", strlen("- **Embedded images:** "));
    if (I->nimgs == 0) {
        pc_buf_append(&r, "none detected", strlen("none detected"));
    } else {
        pc_buf_appendc(&r, '\n');
        for (int i = 0; i < I->nimgs; i++) {
            DxImageRec *im = &I->imgs[i];
            if (im->ok && im->file) {
                pc_buf_appendf(&r, "  - `%s` — %d×%d px PNG extracted from `%s` (decoded from %d-channel source, linked in the Markdown above).\n",
                               im->file, im->width, im->height, im->media ? im->media : "embedded media", im->channels);
            } else {
                pc_buf_appendf(&r, "  - `%s` — embedded image could not be decoded to PNG (kept as a text placeholder).\n",
                               im->media ? im->media : "embedded media");
            }
        }
        /* Remove the final newline so the report joins consistently. */
        if (r.len > 0 && r.s[r.len - 1] == '\n') r.len--;
        if (r.s) r.s[r.len] = '\0';
    }
    pc_buf_append(&r, "\n\n*Layout and resource summary generated by docpretty Markdown export.*\n", strlen("\n\n*Layout and resource summary generated by docpretty Markdown export.*\n"));
    pc_buf_cstr(&r);
    size_t len = 0;
    char *result = pc_buf_take(&r, &len);
    if (!result) return -1;
    *out_report = result;
    return 0;
}

int doc_import_docx_opts(const char *path, const DocxImportOptions *opts,
                         char **out_markdown, size_t *out_len,
                         char **out_report, char *err, size_t errcap)
{
    if (out_markdown) *out_markdown = NULL;
    if (out_len) *out_len = 0;
    if (out_report) *out_report = NULL;
    if (err && errcap) err[0] = '\0';
    if (!out_markdown || !out_len) return -1;
    Archive arc;
    memset(&arc, 0, sizeof(arc));
    if (archive_open(path, &arc) != 0) {
        if (err && errcap) snprintf(err, errcap, "%s", arc.error[0] ? arc.error : "cannot open DOCX archive");
        archive_close(&arc);
        return -1;
    }
    if (arc.kind != ARCHIVE_ZIP) {
        if (err && errcap) snprintf(err, errcap, "not a ZIP-based .docx package");
        archive_close(&arc);
        return -1;
    }
    uint8_t *docxml = NULL, *relsxml = NULL, *numxml = NULL;
    uint8_t *stylesxml = NULL, *fontxml = NULL, *themexml = NULL, *footxml = NULL;
    size_t doclen = 0, relslen = 0, numlen = 0, styleslen = 0, fontlen = 0, themelen = 0, footlen = 0;
    int found = 0, rc = -1;
    char aerr[256] = "";
    if (dx_read_part(&arc, "word/document.xml", &docxml, &doclen, &found, aerr, sizeof(aerr)) != 0) {
        if (err && errcap) snprintf(err, errcap, "%s", aerr[0] ? aerr : "cannot read word/document.xml");
        goto done_arc;
    }
    if (!found) {
        if (err && errcap) snprintf(err, errcap, "not a Word document: missing word/document.xml");
        goto done_arc;
    }
    int rfound = 0, nfound = 0, sfound = 0, ffound = 0, tfound = 0, ftnfound = 0;
    if (dx_read_part(&arc, "word/_rels/document.xml.rels", &relsxml, &relslen, &rfound, aerr, sizeof(aerr)) != 0) {
        if (err && errcap) snprintf(err, errcap, "%s", aerr[0] ? aerr : "cannot read document relationships");
        goto done_arc;
    }
    if (dx_read_part(&arc, "word/numbering.xml", &numxml, &numlen, &nfound, aerr, sizeof(aerr)) != 0) {
        if (err && errcap) snprintf(err, errcap, "%s", aerr[0] ? aerr : "cannot read numbering definitions");
        goto done_arc;
    }
    if (dx_read_part(&arc, "word/styles.xml", &stylesxml, &styleslen, &sfound, aerr, sizeof(aerr)) != 0) stylesxml = NULL;
    if (dx_read_part(&arc, "word/fontTable.xml", &fontxml, &fontlen, &ffound, aerr, sizeof(aerr)) != 0) fontxml = NULL;
    if (dx_read_part(&arc, "word/theme/theme1.xml", &themexml, &themelen, &tfound, aerr, sizeof(aerr)) != 0) themexml = NULL;
    if (dx_read_part(&arc, "word/footnotes.xml", &footxml, &footlen, &ftnfound, aerr, sizeof(aerr)) != 0) {
        if (err && errcap) snprintf(err, errcap, "%s", aerr[0] ? aerr : "cannot read footnotes");
        goto done_arc;
    }
    Dxi I;
    memset(&I, 0, sizeof(I));
    I.arc = &arc;
    if (opts) {
        I.extract_images = opts->extract_images;
        I.asset_dir = opts->asset_dir;
        I.asset_prefix = opts->asset_prefix;
    }
    XNode *rels = NULL, *nums = NULL, *doc = NULL, *stylesdoc = NULL, *fontdoc = NULL, *themedoc = NULL, *footdoc = NULL;
    if (relsxml && relslen) {
        rels = xml_parse((const char *)relsxml, relslen, I.err, sizeof(I.err));
        if (!rels) { if (err && errcap) snprintf(err, errcap, "invalid DOCX relationships XML: %s", I.err[0] ? I.err : "parse error"); goto done_parse; }
        dx_parse_rels(&I, rels);
        if (I.err[0]) { if (err && errcap) snprintf(err, errcap, "%s", I.err); goto done_parse; }
    }
    if (numxml && numlen) {
        nums = xml_parse((const char *)numxml, numlen, I.err, sizeof(I.err));
        if (!nums) { if (err && errcap) snprintf(err, errcap, "invalid DOCX numbering XML: %s", I.err[0] ? I.err : "parse error"); goto done_parse; }
        dx_parse_numbering(&I, nums);
        if (I.err[0]) { if (err && errcap) snprintf(err, errcap, "%s", I.err); goto done_parse; }
    }
    char oerr[256];
    if (stylesxml && styleslen) { oerr[0] = '\0'; stylesdoc = xml_parse((const char *)stylesxml, styleslen, oerr, sizeof(oerr)); }
    if (fontxml && fontlen) { oerr[0] = '\0'; fontdoc = xml_parse((const char *)fontxml, fontlen, oerr, sizeof(oerr)); }
    if (themexml && themelen) { oerr[0] = '\0'; themedoc = xml_parse((const char *)themexml, themelen, oerr, sizeof(oerr)); }
    if (footxml && footlen) {
        footdoc = xml_parse((const char *)footxml, footlen, I.err, sizeof(I.err));
        if (!footdoc) {
            if (err && errcap) snprintf(err, errcap, "invalid DOCX footnotes XML: %s", I.err[0] ? I.err : "parse error");
            goto done_parse;
        }
        if (dx_collect_footnotes(&I, footdoc) != 0) {
            if (err && errcap) snprintf(err, errcap, "%s", I.err[0] ? I.err : "failed to read footnotes");
            goto done_parse;
        }
    }
    doc = xml_parse((const char *)docxml, doclen, I.err, sizeof(I.err));
    if (!doc) { if (err && errcap) snprintf(err, errcap, "invalid DOCX document XML: %s", I.err[0] ? I.err : "parse error"); goto done_parse; }
    XNode *body = x_child(doc, "body");
    if (!body) { if (err && errcap) snprintf(err, errcap, "Word document has no body"); goto done_parse; }
    dx_scan_fonts_node(&I, doc);
    dx_scan_fonts_node(&I, stylesdoc);
    dx_scan_fonts_node(&I, nums);
    dx_scan_fonts_node(&I, fontdoc);
    dx_scan_fonts_node(&I, themedoc);
    dx_scan_layout_node(&I, doc);
    DxOut O;
    memset(&O, 0, sizeof(O));
    if (dx_blocks(&I, &O, body) != 0 || I.err[0]) {
        if (err && errcap) snprintf(err, errcap, "%s", I.err[0] ? I.err : "failed to convert DOCX");
        dx_out_free(&O);
        goto done_parse;
    }
    PcBuf md;
    memset(&md, 0, sizeof(md)); pc_buf_init(&md);
    if (dx_join(&I, &O, &md) != 0) {
        if (err && errcap) snprintf(err, errcap, "%s", I.err[0] ? I.err : "out of memory");
        pc_buf_free(&md);
        dx_out_free(&O);
        goto done_parse;
    }
    /* Append definitions for footnotes/endnotes referenced in the body. */
    int first_footnote = 1;
    for (int fi = 0; fi < I.nfootnotes; fi++) {
        if (!I.footnotes[fi].used) continue;
        if (first_footnote) {
            first_footnote = 0;
            if (md.len > 0 && pc_buf_appendc(&md, '\n') != 0) {
                if (err && errcap) snprintf(err, errcap, "out of memory appending footnote definitions");
                pc_buf_free(&md); dx_out_free(&O); goto done_parse;
            }
        }
        if (pc_buf_appendf(&md, "[^%d]: %s\n\n", I.footnotes[fi].id, I.footnotes[fi].text ? I.footnotes[fi].text : "") != 0) {
            if (err && errcap) snprintf(err, errcap, "out of memory appending footnote definitions");
            pc_buf_free(&md);
            dx_out_free(&O);
            goto done_parse;
        }
    }
    char *result = NULL;
    size_t result_len = 0;
    if (md.len > 0) result = pc_buf_take(&md, &result_len);
    else result = pc_strdup("");
    if (!result) {
        if (err && errcap) snprintf(err, errcap, "out of memory");
        pc_buf_free(&md);
        dx_out_free(&O);
        goto done_parse;
    }
    if (out_report) {
        char *report = NULL;
        if (dx_build_report(&I, &report) != 0) {
            free(result);
            if (err && errcap) snprintf(err, errcap, "out of memory building layout report");
            dx_out_free(&O);
            goto done_parse;
        }
        *out_report = report;
    }
    *out_markdown = result;
    *out_len = result_len;
    rc = 0;
    pc_buf_free(&md);
    dx_out_free(&O);
done_parse:
    x_free_node(doc);
    x_free_node(rels);
    x_free_node(nums);
    x_free_node(stylesdoc);
    x_free_node(fontdoc);
    x_free_node(themedoc);
    x_free_node(footdoc);
    free(docxml); free(relsxml); free(numxml);
    free(stylesxml); free(fontxml); free(themexml); free(footxml);
    dx_free_rels(&I);
    dx_free_nums(&I);
    dx_free_extended(&I);
done_arc:
    archive_close(&arc);
    return rc;
}

int doc_import_docx(const char *path, char **out_markdown, size_t *out_len,
                    char *err, size_t errcap)
{
    return doc_import_docx_opts(path, NULL, out_markdown, out_len, NULL, err, errcap);
}
