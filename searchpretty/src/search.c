/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* search.c - from-scratch text/glob/regex content search, file filters and folder walker. */
#define _GNU_SOURCE
#include "search.h"
#include "pc.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static unsigned char ch_lower(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + 32) : c;
}

static unsigned char ch_upper(unsigned char c)
{
    return (c >= 'a' && c <= 'z') ? (unsigned char)(c - 32) : c;
}

static int byte_eq(unsigned char a, unsigned char b, int icase)
{
    return icase ? ch_lower(a) == ch_lower(b) : a == b;
}

static void trim_copy(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) src = "";
    while (*src && isspace((unsigned char)*src)) src++;
    size_t n = strlen(src);
    while (n > 0 && isspace((unsigned char)src[n - 1])) n--;
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void seterr(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------------ */
/* Character class bitmaps                                             */
/* ------------------------------------------------------------------ */

static void cls_set(uint8_t bits[32], unsigned char c, int icase)
{
    bits[c >> 3] |= (uint8_t)(1u << (c & 7));
    if (icase) {
        unsigned char l = ch_lower(c), u = ch_upper(c);
        bits[l >> 3] |= (uint8_t)(1u << (l & 7));
        bits[u >> 3] |= (uint8_t)(1u << (u & 7));
    }
}

static int cls_has(const uint8_t bits[32], unsigned char c)
{
    return (bits[c >> 3] >> (c & 7)) & 1u;
}

static void cls_invert(uint8_t bits[32])
{
    for (int i = 0; i < 32; i++) bits[i] = (uint8_t)~bits[i];
}

static void cls_add_pred(uint8_t bits[32], int which)
{
    char base = (char)tolower((unsigned char)which);
    int invert = isupper((unsigned char)which) ? 1 : 0;
    for (int i = 0; i < 256; i++) {
        unsigned char c = (unsigned char)i;
        int in = 0;
        if (base == 'd') in = c >= '0' && c <= '9';
        else if (base == 'w') in = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                                  (c >= 'A' && c <= 'Z') || c == '_';
        else if (base == 's') in = c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
                                  c == '\f' || c == '\v';
        if (invert) in = !in;
        if (in) bits[c >> 3] |= (uint8_t)(1u << (c & 7));
    }
}

/* ------------------------------------------------------------------ */
/* Glob matching                                                       */
/* ------------------------------------------------------------------ */

static int glob_tok_add(SeGlob *g, uint8_t kind, unsigned char ch, const uint8_t *bits)
{
    if (g->n >= g->cap) {
        int nc = g->cap ? g->cap * 2 : 16;
        SeGlobTok *nt = (SeGlobTok *)realloc(g->toks, (size_t)nc * sizeof(SeGlobTok));
        if (!nt) return -1;
        g->toks = nt;
        g->cap = nc;
    }
    SeGlobTok *t = &g->toks[g->n++];
    memset(t, 0, sizeof(*t));
    t->kind = kind;
    t->ch = ch;
    if (bits) memcpy(t->cls, bits, 32);
    return 0;
}

int se_glob_compile(SeGlob *g, const char *pattern, int icase, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!g) return -1;
    memset(g, 0, sizeof(*g));
    g->icase = icase ? 1 : 0;
    if (!pattern) pattern = "";
    int len = (int)strlen(pattern);
    int p = 0;
    while (p < len) {
        unsigned char c = (unsigned char)pattern[p];
        if (c == '*') {
            while (p < len && pattern[p] == '*') p++;
            if (glob_tok_add(g, SG_STAR, 0, NULL) != 0) {
                seterr(err, errcap, "out of memory in glob");
                se_glob_free(g);
                return -1;
            }
        } else if (c == '?') {
            if (glob_tok_add(g, SG_ANY, 0, NULL) != 0) {
                seterr(err, errcap, "out of memory in glob");
                se_glob_free(g);
                return -1;
            }
            p++;
        } else if (c == '\\') {
            p++;
            if (p >= len) {
                seterr(err, errcap, "glob ends with a backslash");
                se_glob_free(g);
                return -1;
            }
            if (glob_tok_add(g, SG_CHAR, (unsigned char)pattern[p++], NULL) != 0) {
                seterr(err, errcap, "out of memory in glob");
                se_glob_free(g);
                return -1;
            }
        } else if (c == '[') {
            int start = p;
            p++;
            int neg = 0;
            if (p < len && (pattern[p] == '!' || pattern[p] == '^')) { neg = 1; p++; }
            uint8_t bits[32];
            memset(bits, 0, sizeof(bits));
            int first = 1, closed = 0;
            while (p < len) {
                if (!first && pattern[p] == ']') { p++; closed = 1; break; }
                first = 0;
                unsigned char c1;
                if (pattern[p] == '\\') {
                    p++;
                    if (p >= len) {
                        seterr(err, errcap, "glob class ends with a backslash");
                        se_glob_free(g);
                        return -1;
                    }
                }
                c1 = (unsigned char)pattern[p++];
                if (p + 1 < len && pattern[p] == '-' && pattern[p + 1] != ']') {
                    p++;
                    unsigned char c2;
                    if (pattern[p] == '\\') {
                        p++;
                        if (p >= len) {
                            seterr(err, errcap, "glob class ends with a backslash");
                            se_glob_free(g);
                            return -1;
                        }
                    }
                    c2 = (unsigned char)pattern[p++];
                    if (c2 < c1) {
                        seterr(err, errcap, "reversed range in glob class");
                        se_glob_free(g);
                        return -1;
                    }
                    for (int ch = (int)c1; ch <= (int)c2; ch++) cls_set(bits, (unsigned char)ch, icase);
                } else {
                    cls_set(bits, c1, icase);
                }
            }
            if (!closed) {
                (void)start;
                seterr(err, errcap, "glob class is missing a closing ]");
                se_glob_free(g);
                return -1;
            }
            if (neg) cls_invert(bits);
            if (glob_tok_add(g, SG_CLASS, 0, bits) != 0) {
                seterr(err, errcap, "out of memory in glob");
                se_glob_free(g);
                return -1;
            }
        } else {
            if (glob_tok_add(g, SG_CHAR, c, NULL) != 0) {
                seterr(err, errcap, "out of memory in glob");
                se_glob_free(g);
                return -1;
            }
            p++;
        }
    }
    return 0;
}

int se_glob_match_compiled(const SeGlob *g, const char *text, int len)
{
    if (!g || !text || len < 0) return 0;
    const SeGlobTok *toks = g->toks;
    int n = g->n;
    int ti = 0, si = 0;
    int star_ti = -1, star_si = 0;
    while (si < len) {
        int matched = 0;
        if (ti < n) {
            const SeGlobTok *t = &toks[ti];
            unsigned char c = (unsigned char)text[si];
            if (t->kind == SG_CHAR) { matched = byte_eq(c, t->ch, g->icase); }
            else if (t->kind == SG_ANY) { matched = 1; }
            else if (t->kind == SG_CLASS) { matched = cls_has(t->cls, c); }
        }
        if (matched) { ti++; si++; continue; }
        if (ti < n && toks[ti].kind == SG_STAR) {
            star_ti = ti;
            star_si = si;
            ti++;
            continue;
        }
        if (star_ti >= 0) {
            star_si++;
            si = star_si;
            ti = star_ti + 1;
            continue;
        }
        return 0;
    }
    while (ti < n && toks[ti].kind == SG_STAR) ti++;
    return ti == n;
}

void se_glob_free(SeGlob *g)
{
    if (!g) return;
    free(g->toks);
    memset(g, 0, sizeof(*g));
}

int se_glob_match(const char *pattern, const char *text, int icase)
{
    SeGlob g;
    char err[64];
    if (se_glob_compile(&g, pattern, icase, err, sizeof(err)) != 0) return 0;
    int r = se_glob_match_compiled(&g, text ? text : "", text ? (int)strlen(text) : 0);
    se_glob_free(&g);
    return r;
}

/* ------------------------------------------------------------------ */
/* Regex: recursive-descent compiler -> Thompson-style bytecode VM     */
/* ------------------------------------------------------------------ */

#define RE_MAX_NODES 512
#define RE_MAX_INST 2048
#define RE_MAX_REPEAT 64
#define RE_MAX_STEPS 300000UL
#define RE_MAX_GROUPS 16

enum { RN_EMPTY, RN_CHAR, RN_ANY, RN_CLASS, RN_START, RN_END, RN_SEQ, RN_ALT, RN_REPEAT, RN_GROUP };
typedef struct {
    uint8_t type;
    uint32_t ch;
    uint8_t cls[32];
    int child, child2, next;
    int min, max;
    int group;
} RNode;

enum { RI_CHAR, RI_ANY, RI_CLASS, RI_START, RI_END, RI_SPLIT, RI_MATCH, RI_SAVE };
typedef struct {
    uint8_t type;
    uint8_t icase;
    uint32_t ch;
    uint8_t cls[32];
    int next, out1, out2;
} RInst;

struct SeRegex {
    int icase;
    int start;
    int ninst;
    int ngroups;
    RInst inst[RE_MAX_INST];
};

typedef struct {
    const char *pat;
    int len, pos, icase, error;
    char msg[128];
    RNode nodes[RE_MAX_NODES];
    int nnodes;
    int ngroups;
} ReParser;

static void re_fail(ReParser *p, const char *msg)
{
    if (p->error) return;
    p->error = 1;
    snprintf(p->msg, sizeof(p->msg), "%s at position %d", msg, p->pos);
}

static int re_new(ReParser *p, int type)
{
    if (p->nnodes >= RE_MAX_NODES) { re_fail(p, "pattern is too complex"); return -1; }
    int i = p->nnodes++;
    memset(&p->nodes[i], 0, sizeof(RNode));
    p->nodes[i].type = (uint8_t)type;
    p->nodes[i].ch = 0;
    p->nodes[i].child = p->nodes[i].child2 = p->nodes[i].next = -1;
    p->nodes[i].min = 1;
    p->nodes[i].max = 1;
    return i;
}

static int re_nullable(const ReParser *p, int ni)
{
    if (ni < 0) return 1;
    const RNode *n = &p->nodes[ni];
    switch (n->type) {
    case RN_EMPTY:
    case RN_START:
    case RN_END:
        return 1;
    case RN_CHAR:
    case RN_ANY:
    case RN_CLASS:
        return 0;
    case RN_SEQ:
        for (int c = n->child; c >= 0; c = p->nodes[c].next)
            if (!re_nullable(p, c)) return 0;
        return 1;
    case RN_ALT:
        return re_nullable(p, n->child) || re_nullable(p, n->child2);
    case RN_REPEAT:
        if (n->min == 0) return 1;
        return re_nullable(p, n->child);
    case RN_GROUP:
        return re_nullable(p, n->child);
    default:
        return 1;
    }
}

static int re_class_char(ReParser *p, unsigned char *out)
{
    if (p->pos >= p->len) { re_fail(p, "unexpected end of character class"); return -1; }
    if (p->pat[p->pos] == '\\') {
        p->pos++;
        if (p->pos >= p->len) { re_fail(p, "trailing backslash in character class"); return -1; }
        char e = p->pat[p->pos++];
        if (e == 'n') *out = '\n';
        else if (e == 't') *out = '\t';
        else if (e == 'r') *out = '\r';
        else if (isalnum((unsigned char)e)) { re_fail(p, "unsupported escape in character class"); return -1; }
        else *out = (unsigned char)e;
    } else {
        *out = (unsigned char)p->pat[p->pos++];
    }
    return 0;
}

static int re_parse_class(ReParser *p)
{
    p->pos++; /* '[' */
    int neg = 0;
    if (p->pos < p->len && p->pat[p->pos] == '^') { neg = 1; p->pos++; }
    uint8_t bits[32];
    memset(bits, 0, sizeof(bits));
    int first = 1, closed = 0;
    while (p->pos < p->len) {
        if (!first && p->pat[p->pos] == ']') { p->pos++; closed = 1; break; }
        first = 0;
        if (p->pat[p->pos] == '\\' && p->pos + 1 < p->len &&
            strchr("dDwWsS", p->pat[p->pos + 1])) {
            char e = p->pat[p->pos + 1];
            p->pos += 2;
            cls_add_pred(bits, e);
            continue;
        }
        unsigned char c1;
        if (re_class_char(p, &c1) != 0) return -1;
        if (p->pos + 1 < p->len && p->pat[p->pos] == '-' && p->pat[p->pos + 1] != ']') {
            p->pos++;
            if (p->pat[p->pos] == '\\' && p->pos + 1 < p->len &&
                strchr("dDwWsS", p->pat[p->pos + 1])) {
                re_fail(p, "cannot use a class escape as a range endpoint");
                return -1;
            }
            unsigned char c2;
            if (re_class_char(p, &c2) != 0) return -1;
            if (c1 > c2) { re_fail(p, "reversed range in character class"); return -1; }
            for (int ch = (int)c1; ch <= (int)c2; ch++)
                cls_set(bits, (unsigned char)ch, p->icase);
        } else {
            cls_set(bits, c1, p->icase);
        }
    }
    if (!closed) { re_fail(p, "unterminated character class"); return -1; }
    if (neg) cls_invert(bits);
    int n = re_new(p, RN_CLASS);
    if (n < 0) return -1;
    memcpy(p->nodes[n].cls, bits, 32);
    return n;
}

static int re_parse_escape(ReParser *p)
{
    p->pos++; /* '\\' */
    if (p->pos >= p->len) { re_fail(p, "trailing backslash"); return -1; }
    char e = p->pat[p->pos++];
    if (strchr("dDwWsS", e)) {
        uint8_t bits[32];
        memset(bits, 0, sizeof(bits));
        cls_add_pred(bits, e);
        int n = re_new(p, RN_CLASS);
        if (n < 0) return -1;
        memcpy(p->nodes[n].cls, bits, 32);
        return n;
    }
    unsigned char c;
    if (e == 'n') c = '\n';
    else if (e == 't') c = '\t';
    else if (e == 'r') c = '\r';
    else if (isalnum((unsigned char)e)) { re_fail(p, "unsupported escape"); return -1; }
    else c = (unsigned char)e;
    int n = re_new(p, RN_CHAR);
    if (n < 0) return -1;
    p->nodes[n].ch = c;
    return n;
}

static int re_parse_literal(ReParser *p)
{
    unsigned char b0 = (unsigned char)p->pat[p->pos];
    int nbytes = 1;
    if (b0 >= 0xC2 && b0 <= 0xDF) nbytes = 2;
    else if (b0 >= 0xE0 && b0 <= 0xEF) nbytes = 3;
    else if (b0 >= 0xF0 && b0 <= 0xF4) nbytes = 4;
    if (p->pos + nbytes > p->len) nbytes = 1;
    for (int k = 1; k < nbytes; k++) {
        unsigned char b = (unsigned char)p->pat[p->pos + k];
        if (b < 0x80 || b > 0xBF) { nbytes = 1; break; }
    }
    if (nbytes == 1) {
        int n = re_new(p, RN_CHAR);
        if (n < 0) return -1;
        p->nodes[n].ch = b0;
        p->pos++;
        return n;
    }
    int first = -1, last = -1;
    for (int k = 0; k < nbytes; k++) {
        int n = re_new(p, RN_CHAR);
        if (n < 0) return -1;
        p->nodes[n].ch = (unsigned char)p->pat[p->pos + k];
        if (first < 0) first = n; else p->nodes[last].next = n;
        last = n;
    }
    p->pos += nbytes;
    int seq = re_new(p, RN_SEQ);
    if (seq < 0) return -1;
    p->nodes[seq].child = first;
    return seq;
}

static int re_parse_atom(ReParser *p);

static int re_try_brace(ReParser *p, int *pmin, int *pmax)
{
    int save = p->pos;
    if (p->pos >= p->len || p->pat[p->pos] != '{') return 0;
    p->pos++;
    if (p->pos >= p->len || !isdigit((unsigned char)p->pat[p->pos])) { p->pos = save; return 0; }
    long long m = 0;
    while (p->pos < p->len && isdigit((unsigned char)p->pat[p->pos])) {
        m = m * 10 + (p->pat[p->pos++] - '0');
        if (m > 1000000) m = 1000000;
    }
    long long n = m;
    int has_n = 1;
    if (p->pos < p->len && p->pat[p->pos] == ',') {
        p->pos++;
        if (p->pos < p->len && isdigit((unsigned char)p->pat[p->pos])) {
            n = 0;
            while (p->pos < p->len && isdigit((unsigned char)p->pat[p->pos])) {
                n = n * 10 + (p->pat[p->pos++] - '0');
                if (n > 1000000) n = 1000000;
            }
        } else {
            n = -1;
            has_n = 0;
        }
    }
    (void)has_n;
    if (p->pos >= p->len || p->pat[p->pos] != '}') { p->pos = save; return 0; }
    p->pos++;
    *pmin = (int)m;
    *pmax = (int)n;
    return 1;
}

static int re_parse_piece(ReParser *p)
{
    int atom = re_parse_atom(p);
    if (atom < 0 || p->error) return -1;
    int q = 0, min = 1, max = 1;
    if (p->pos < p->len) {
        char c = p->pat[p->pos];
        if (c == '*') { min = 0; max = -1; q = 1; p->pos++; }
        else if (c == '+') { min = 1; max = -1; q = 1; p->pos++; }
        else if (c == '?') { min = 0; max = 1; q = 1; p->pos++; }
        else if (c == '{') {
            int bm = 0, bx = 0;
            if (re_try_brace(p, &bm, &bx)) { min = bm; max = bx; q = 1; }
        }
    }
    if (!q) return atom;
    if (p->pos < p->len) {
        char d = p->pat[p->pos];
        if (d == '*' || d == '+' || d == '?') { re_fail(p, "unexpected quantifier"); return -1; }
        if (d == '{') {
            int save = p->pos, bm = 0, bx = 0;
            if (re_try_brace(p, &bm, &bx)) { re_fail(p, "unexpected quantifier"); return -1; }
            p->pos = save;
        }
    }
    int ty = p->nodes[atom].type;
    if (ty == RN_START || ty == RN_END) { re_fail(p, "cannot repeat an anchor"); return -1; }
    if (min > RE_MAX_REPEAT || max > RE_MAX_REPEAT) {
        re_fail(p, "repeat count is too large (maximum 64)");
        return -1;
    }
    if (max >= 0 && max < min) { re_fail(p, "invalid repeat range"); return -1; }
    if (max < 0 && re_nullable(p, atom)) {
        re_fail(p, "cannot repeat an empty-matching expression indefinitely");
        return -1;
    }
    int r = re_new(p, RN_REPEAT);
    if (r < 0) return -1;
    p->nodes[r].child = atom;
    p->nodes[r].min = min;
    p->nodes[r].max = max;
    return r;
}

static int re_parse_seq(ReParser *p)
{
    int first = -1, last = -1;
    while (p->pos < p->len && p->pat[p->pos] != '|' && p->pat[p->pos] != ')') {
        int it = re_parse_piece(p);
        if (it < 0 || p->error) return -1;
        if (first < 0) first = it; else p->nodes[last].next = it;
        last = it;
    }
    if (first < 0) return re_new(p, RN_EMPTY);
    if (first == last) return first;
    int s = re_new(p, RN_SEQ);
    if (s < 0) return -1;
    p->nodes[s].child = first;
    return s;
}

static int re_parse_alt(ReParser *p)
{
    int left = re_parse_seq(p);
    if (left < 0 || p->error) return -1;
    while (p->pos < p->len && p->pat[p->pos] == '|') {
        p->pos++;
        int right = re_parse_seq(p);
        if (right < 0 || p->error) return -1;
        int a = re_new(p, RN_ALT);
        if (a < 0) return -1;
        p->nodes[a].child = left;
        p->nodes[a].child2 = right;
        left = a;
    }
    return left;
}

static int re_parse_atom(ReParser *p)
{
    if (p->pos >= p->len) { re_fail(p, "unexpected end of pattern"); return -1; }
    char c = p->pat[p->pos];
    if (c == '(') {
        p->pos++;
        int capturing = 1;
        if (p->pos + 1 < p->len && p->pat[p->pos] == '?' && p->pat[p->pos + 1] == ':') { p->pos += 2; capturing = 0; }
        else if (p->pos < p->len && p->pat[p->pos] == '?') {
            re_fail(p, "unsupported group syntax (use (?:...))");
            return -1;
        }
        int cgroup = 0;
        if (capturing) { p->ngroups++; cgroup = p->ngroups; }
        int inner = re_parse_alt(p);
        if (inner < 0 || p->error) return -1;
        if (p->pos >= p->len || p->pat[p->pos] != ')') { re_fail(p, "missing closing )"); return -1; }
        p->pos++;
        if (capturing && cgroup > 0 && cgroup < RE_MAX_GROUPS) {
            int g = re_new(p, RN_GROUP);
            if (g < 0) return -1;
            p->nodes[g].child = inner;
            p->nodes[g].group = cgroup;
            return g;
        }
        return inner;
    }
    if (c == '[') return re_parse_class(p);
    if (c == '\\') return re_parse_escape(p);
    if (c == '.') { p->pos++; return re_new(p, RN_ANY); }
    if (c == '^') { p->pos++; return re_new(p, RN_START); }
    if (c == '$') { p->pos++; return re_new(p, RN_END); }
    if (c == '*' || c == '+' || c == '?') { re_fail(p, "nothing to repeat"); return -1; }
    if (c == '|') { re_fail(p, "empty alternative"); return -1; }
    if (c == ')') { re_fail(p, "unmatched )"); return -1; }
    return re_parse_literal(p);
}

typedef struct {
    SeRegex *re;
    const RNode *nodes;
    int error;
    char msg[128];
} ReComp;

static int re_emit(ReComp *c, int type)
{
    if (c->re->ninst >= RE_MAX_INST) {
        if (!c->error) { c->error = 1; snprintf(c->msg, sizeof(c->msg), "pattern is too complex"); }
        return -1;
    }
    int i = c->re->ninst++;
    memset(&c->re->inst[i], 0, sizeof(RInst));
    c->re->inst[i].type = (uint8_t)type;
    c->re->inst[i].next = c->re->inst[i].out1 = c->re->inst[i].out2 = -1;
    return i;
}

static int re_compile_node(ReComp *c, int ni, int next);

static int re_compile_seq(ReComp *c, int ni, int next)
{
    if (c->error) return -1;
    if (ni < 0) return next;
    int rest = re_compile_seq(c, c->nodes[ni].next, next);
    if (c->error || rest < 0) return -1;
    return re_compile_node(c, ni, rest);
}

static int re_compile_node(ReComp *c, int ni, int next)
{
    if (c->error) return -1;
    if (ni < 0) return next;
    const RNode *n = &c->nodes[ni];
    switch (n->type) {
    case RN_EMPTY:
        return next;
    case RN_CHAR: {
        int i = re_emit(c, RI_CHAR);
        if (i < 0) return -1;
        c->re->inst[i].ch = n->ch;
        c->re->inst[i].icase = (uint8_t)c->re->icase;
        c->re->inst[i].next = next;
        return i;
    }
    case RN_ANY: {
        int i = re_emit(c, RI_ANY);
        if (i < 0) return -1;
        c->re->inst[i].next = next;
        return i;
    }
    case RN_CLASS: {
        int i = re_emit(c, RI_CLASS);
        if (i < 0) return -1;
        memcpy(c->re->inst[i].cls, n->cls, 32);
        c->re->inst[i].next = next;
        return i;
    }
    case RN_START:
    case RN_END: {
        int i = re_emit(c, n->type == RN_START ? RI_START : RI_END);
        if (i < 0) return -1;
        c->re->inst[i].next = next;
        return i;
    }
    case RN_SEQ:
        return re_compile_seq(c, n->child, next);
    case RN_ALT: {
        int e2 = re_compile_node(c, n->child2, next);
        if (c->error || e2 < 0) return -1;
        int e1 = re_compile_node(c, n->child, next);
        if (c->error || e1 < 0) return -1;
        int sp = re_emit(c, RI_SPLIT);
        if (sp < 0) return -1;
        c->re->inst[sp].out1 = e1;
        c->re->inst[sp].out2 = e2;
        return sp;
    }
    case RN_GROUP: {
        if (n->group <= 0 || n->group >= RE_MAX_GROUPS) return re_compile_node(c, n->child, next);
        int end = re_emit(c, RI_SAVE);
        if (end < 0) return -1;
        c->re->inst[end].ch = (uint32_t)(2 * n->group + 1);
        c->re->inst[end].next = next;
        int body = re_compile_node(c, n->child, end);
        if (c->error || body < 0) return -1;
        int start = re_emit(c, RI_SAVE);
        if (start < 0) return -1;
        c->re->inst[start].ch = (uint32_t)(2 * n->group);
        c->re->inst[start].next = body;
        return start;
    }
    case RN_REPEAT: {
        int child = n->child, min = n->min, max = n->max;
        if (max == 0) return next;
        if (max < 0) {
            int loop = re_emit(c, RI_SPLIT);
            if (loop < 0) return -1;
            int entry = re_compile_node(c, child, loop);
            if (c->error || entry < 0) return -1;
            c->re->inst[loop].out1 = entry;
            c->re->inst[loop].out2 = next;
            int cont = loop;
            for (int k = 0; k < min; k++) {
                cont = re_compile_node(c, child, cont);
                if (c->error || cont < 0) return -1;
            }
            return cont;
        }
        int cont = next;
        for (int k = 0; k < max - min; k++) {
            int entry = re_compile_node(c, child, cont);
            if (c->error || entry < 0) return -1;
            int sp = re_emit(c, RI_SPLIT);
            if (sp < 0) return -1;
            c->re->inst[sp].out1 = entry;
            c->re->inst[sp].out2 = cont;
            cont = sp;
        }
        for (int k = 0; k < min; k++) {
            cont = re_compile_node(c, child, cont);
            if (c->error || cont < 0) return -1;
        }
        return cont;
    }
    default:
        return next;
    }
}

SeRegex *se_regex_compile(const char *pattern, int icase, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!pattern || !pattern[0]) {
        seterr(err, errcap, "empty expression");
        return NULL;
    }
    if (strlen(pattern) > 1024) {
        seterr(err, errcap, "expression is too long");
        return NULL;
    }
    ReParser *p = (ReParser *)calloc(1, sizeof(ReParser));
    if (!p) { seterr(err, errcap, "out of memory"); return NULL; }
    p->pat = pattern;
    p->len = (int)strlen(pattern);
    p->icase = icase ? 1 : 0;
    int root = re_parse_alt(p);
    if (!p->error && p->pos < p->len) {
        if (p->pat[p->pos] == ')') re_fail(p, "unmatched )");
        else re_fail(p, "unexpected character");
    }
    if (p->error || root < 0) {
        seterr(err, errcap, "%s", p->msg[0] ? p->msg : "invalid expression");
        free(p);
        return NULL;
    }
    SeRegex *re = (SeRegex *)calloc(1, sizeof(SeRegex));
    if (!re) { seterr(err, errcap, "out of memory"); free(p); return NULL; }
    re->icase = icase ? 1 : 0;
    re->ngroups = p->ngroups;
    re->ninst = 1;
    memset(&re->inst[0], 0, sizeof(RInst));
    re->inst[0].type = RI_MATCH;
    re->inst[0].next = re->inst[0].out1 = re->inst[0].out2 = -1;
    ReComp c;
    memset(&c, 0, sizeof(c));
    c.re = re;
    c.nodes = p->nodes;
    re->start = re_compile_node(&c, root, 0);
    if (c.error || re->start < 0) {
        seterr(err, errcap, "%s", c.msg[0] ? c.msg : "pattern is too complex");
        free(re);
        free(p);
        return NULL;
    }
    free(p);
    return re;
}

void se_regex_free(SeRegex *re)
{
    free(re);
}

typedef struct {
    int pc, pos;
    int caps[2 * RE_MAX_GROUPS];
} ReAlt;

typedef struct {
    const SeRegex *re;
    const char *text;
    int len;
    ReAlt *alts;
    int acap;
    int caps[2 * RE_MAX_GROUPS];
    unsigned long steps, limit;
} ReVm;

static int re_vm_push(ReVm *vm, int *sp, int pc, int pos)
{
    if (*sp >= vm->acap) {
        int nc = vm->acap ? vm->acap * 2 : 64;
        if (nc > 262144) return 0;
        ReAlt *na = (ReAlt *)realloc(vm->alts, (size_t)nc * sizeof(ReAlt));
        if (!na) return 0;
        vm->alts = na;
        vm->acap = nc;
    }
    vm->alts[*sp].pc = pc;
    vm->alts[*sp].pos = pos;
    memcpy(vm->alts[*sp].caps, vm->caps, sizeof(vm->caps));
    (*sp)++;
    return 1;
}

static int re_vm_run(ReVm *vm, int start, int *endpos)
{
    int sp = 0;
    int pc = vm->re->start;
    int pos = start;
    for (;;) {
        if (++vm->steps > vm->limit) return 0;
        const RInst *in = &vm->re->inst[pc];
        int failed = 0;
        switch (in->type) {
        case RI_CHAR:
            if (pos < vm->len &&
                byte_eq((unsigned char)vm->text[pos], (unsigned char)in->ch, in->icase)) {
                pos++; pc = in->next;
            } else failed = 1;
            break;
        case RI_ANY:
            if (pos < vm->len) { pos++; pc = in->next; } else failed = 1;
            break;
        case RI_CLASS:
            if (pos < vm->len && cls_has(in->cls, (unsigned char)vm->text[pos])) {
                pos++; pc = in->next;
            } else failed = 1;
            break;
        case RI_START:
            if (pos == 0) pc = in->next; else failed = 1;
            break;
        case RI_END:
            if (pos == vm->len) pc = in->next; else failed = 1;
            break;
        case RI_SPLIT:
            if (!re_vm_push(vm, &sp, in->out2, pos)) return 0;
            pc = in->out1;
            break;
        case RI_SAVE:
            if (in->ch < 2 * RE_MAX_GROUPS) vm->caps[in->ch] = pos;
            pc = in->next;
            break;
        case RI_MATCH:
            *endpos = pos;
            return 1;
        default:
            failed = 1;
            break;
        }
        if (failed) {
            if (sp <= 0) return 0;
            sp--;
            pc = vm->alts[sp].pc;
            pos = vm->alts[sp].pos;
            memcpy(vm->caps, vm->alts[sp].caps, sizeof(vm->caps));
        }
    }
}

int se_regex_search(const SeRegex *re, const char *text, int len,
                    int *match_start, int *match_len)
{
    if (!re || !text || len < 0) return 0;
    ReVm vm;
    memset(&vm, 0, sizeof(vm));
    vm.re = re;
    vm.text = text;
    vm.len = len;
    vm.limit = RE_MAX_STEPS;
    int ms = 0, ml = 0, found = 0;
    for (int start = 0; start <= len; start++) {
        if (vm.steps > vm.limit) break;
        int end = start;
        if (re_vm_run(&vm, start, &end)) {
            ms = start;
            ml = end - start;
            found = 1;
            break;
        }
    }
    free(vm.alts);
    if (found) {
        if (match_start) *match_start = ms;
        if (match_len) *match_len = ml;
    }
    return found;
}

int se_regex_search_groups(const SeRegex *re, const char *text, int len,
                           int *match_start, int *match_len,
                           int *caps, int capslots)
{
    if (caps && capslots > 0) for (int i = 0; i < capslots; i++) caps[i] = -1;
    if (!re || !text || len < 0) return 0;
    ReVm vm;
    memset(&vm, 0, sizeof(vm));
    vm.re = re;
    vm.text = text;
    vm.len = len;
    vm.limit = RE_MAX_STEPS;
    int ms = 0, ml = 0, found = 0;
    for (int start = 0; start <= len; start++) {
        if (vm.steps > vm.limit) break;
        for (int i = 0; i < 2 * RE_MAX_GROUPS; i++) vm.caps[i] = -1;
        int end = start;
        if (re_vm_run(&vm, start, &end)) {
            ms = start;
            ml = end - start;
            found = 1;
            break;
        }
    }
    free(vm.alts);
    if (found) {
        if (match_start) *match_start = ms;
        if (match_len) *match_len = ml;
        if (caps && capslots > 0) {
            for (int i = 0; i < capslots && i < 2 * RE_MAX_GROUPS; i++) caps[i] = vm.caps[i];
            caps[0] = ms;
            if (capslots > 1) caps[1] = ms + ml;
        }
    }
    return found;
}

/* ------------------------------------------------------------------ */
/* Size and date filter parsers                                        */
/* ------------------------------------------------------------------ */

static int parse_uint_strict(const char *s, int len, unsigned long long *out)
{
    if (len <= 0) return -1;
    unsigned long long v = 0;
    for (int i = 0; i < len; i++) {
        if (!isdigit((unsigned char)s[i])) return -1;
        unsigned d = (unsigned)(s[i] - '0');
        if (v > (ULLONG_MAX - d) / 10ULL) return -1;
        v = v * 10ULL + d;
    }
    *out = v;
    return 0;
}

static int parse_size_token(const char *s, int len, unsigned long long *out)
{
    while (len > 0 && isspace((unsigned char)s[0])) { s++; len--; }
    while (len > 0 && isspace((unsigned char)s[len - 1])) len--;
    if (len == 0) return 1; /* empty */
    if ((len == 1 && (s[0] == '*' || s[0] == '-')) || (len == 1 && s[0] == '0')) {
        *out = 0;
        return 0;
    }
    int i = 0;
    while (i < len && isdigit((unsigned char)s[i])) i++;
    if (i == 0) return -1;
    unsigned long long v = 0;
    if (parse_uint_strict(s, i, &v) != 0) return -1;
    while (i < len && isspace((unsigned char)s[i])) i++;
    unsigned long long mult = 1;
    int ulen = len - i;
    if (ulen == 0) { mult = 1; }
    else if (ulen == 1) {
        char u = (char)tolower((unsigned char)s[i]);
        if (u == 'b') mult = 1;
        else if (u == 'k') mult = 1024ULL;
        else if (u == 'm') mult = 1024ULL * 1024ULL;
        else if (u == 'g') mult = 1024ULL * 1024ULL * 1024ULL;
        else if (u == 't') mult = 1024ULL * 1024ULL * 1024ULL * 1024ULL;
        else return -1;
    } else if (ulen == 2) {
        char u0 = (char)tolower((unsigned char)s[i]);
        char u1 = (char)tolower((unsigned char)s[i + 1]);
        if (u1 != 'b') return -1;
        if (u0 == 'k') mult = 1024ULL;
        else if (u0 == 'm') mult = 1024ULL * 1024ULL;
        else if (u0 == 'g') mult = 1024ULL * 1024ULL * 1024ULL;
        else if (u0 == 't') mult = 1024ULL * 1024ULL * 1024ULL * 1024ULL;
        else return -1;
    } else {
        return -1;
    }
    if (v > ULLONG_MAX / mult) return -1;
    *out = v * mult;
    return 0;
}

int se_parse_size_range(const char *text, int *has_min, unsigned long long *min,
                        int *has_max, unsigned long long *max, char *err, size_t errcap)
{
    char buf[256];
    trim_copy(buf, sizeof(buf), text);
    int hmin = 0, hmax = 0;
    unsigned long long vmin = 0, vmax = 0;
    if (buf[0]) {
        const char *colon = strchr(buf, ':');
        if (colon) {
            int l1 = (int)(colon - buf);
            int l2 = (int)strlen(colon + 1);
            int r1, r2;
            char t1[128], t2[128];
            if (l1 >= (int)sizeof(t1) || l2 >= (int)sizeof(t2)) {
                seterr(err, errcap, "size filter is too long");
                return -1;
            }
            memcpy(t1, buf, (size_t)l1); t1[l1] = '\0';
            memcpy(t2, colon + 1, (size_t)l2); t2[l2] = '\0';
            r1 = parse_size_token(t1, l1, &vmin);
            r2 = parse_size_token(t2, l2, &vmax);
            if (r1 < 0 || r2 < 0) {
                seterr(err, errcap, "use sizes like 10k, 1m, 1k:2m or :500k (b/k/m/g/t suffixes)");
                return -1;
            }
            if (r1 == 0 && vmin > 0) hmin = 1;
            if (r1 == 0 && t1[0] == '0') hmin = 1;
            if (r2 == 0 && vmax > 0) hmax = 1;
            if (r2 == 0 && t2[0] == '0') hmax = 1;
            /* empty/special tokens (length zero after trim or * / -) clear that bound */
            char a[128];
            trim_copy(a, sizeof(a), t1);
            if (a[0] == '\0' || (a[0] == '*' && !a[1]) || (a[0] == '-' && !a[1])) hmin = 0;
            char b[128];
            trim_copy(b, sizeof(b), t2);
            if (b[0] == '\0' || (b[0] == '*' && !b[1]) || (b[0] == '-' && !b[1])) hmax = 0;
        } else {
            int r = parse_size_token(buf, (int)strlen(buf), &vmin);
            if (r < 0) {
                seterr(err, errcap, "use sizes like 10k, 1m, 1k:2m or :500k (b/k/m/g/t suffixes)");
                return -1;
            }
            if (r == 0 && !strcmp(buf, "*")) hmin = 0;
            else if (r == 0 && !strcmp(buf, "-")) hmin = 0;
            else hmin = 1;
        }
    }
    if (hmin && hmax && vmin > vmax) {
        seterr(err, errcap, "minimum size is larger than maximum size");
        return -1;
    }
    if (has_min) *has_min = hmin;
    if (min) *min = hmin ? vmin : 0;
    if (has_max) *has_max = hmax;
    if (max) *max = hmax ? vmax : 0;
    return 0;
}

static int is_leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static int days_in_month(int y, int m)
{
    static const int dm[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m < 1 || m > 12) return 0;
    if (m == 2 && is_leap(y)) return 29;
    return dm[m - 1];
}

static int parse_ymd(const char *s, int len, int *y, int *m, int *d)
{
    if (len != 10 || s[4] != '-' || s[7] != '-') return -1;
    for (int i = 0; i < 10; i++)
        if (i != 4 && i != 7 && !isdigit((unsigned char)s[i])) return -1;
    int yy = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
    int mm = (s[5] - '0') * 10 + (s[6] - '0');
    int dd = (s[8] - '0') * 10 + (s[9] - '0');
    if (yy < 1900 || yy > 9999 || mm < 1 || mm > 12 || dd < 1 || dd > days_in_month(yy, mm)) return -1;
    *y = yy; *m = mm; *d = dd;
    return 0;
}

int se_parse_date_filter(const char *text, SeOptions *opt, char *err, size_t errcap)
{
    if (!opt) return -1;
    char buf[128];
    trim_copy(buf, sizeof(buf), text);
    if (!buf[0]) {
        opt->date_kind = SE_DATE_NONE;
        opt->age_seconds = 0;
        opt->year = opt->month = opt->day = 0;
        return 0;
    }
    if (!strncmp(buf, "after:", 6) || !strncmp(buf, "before:", 7)) {
        int is_after = !strncmp(buf, "after:", 6);
        const char *rest = buf + (is_after ? 6 : 7);
        int y = 0, m = 0, d = 0;
        if (parse_ymd(rest, (int)strlen(rest), &y, &m, &d) != 0) {
            seterr(err, errcap, "use dates like after:2026-01-31 or before:2026-02-01 (YYYY-MM-DD)");
            return -1;
        }
        opt->date_kind = is_after ? SE_DATE_AFTER : SE_DATE_BEFORE;
        opt->age_seconds = 0;
        opt->year = y; opt->month = m; opt->day = d;
        return 0;
    }
    int len = (int)strlen(buf);
    char unit = buf[len - 1];
    unsigned long long n = 0;
    if (parse_uint_strict(buf, len - 1, &n) != 0 || n == 0 || n > 1000000ULL) {
        seterr(err, errcap, "use an age like 7d, 24h, 30m, 1w or after:YYYY-MM-DD / before:YYYY-MM-DD");
        return -1;
    }
    unsigned long long secs = 0;
    if (unit == 'd') secs = n * 86400ULL;
    else if (unit == 'h') secs = n * 3600ULL;
    else if (unit == 'm') secs = n * 60ULL;
    else if (unit == 'w') secs = n * 7ULL * 86400ULL;
    else {
        seterr(err, errcap, "use an age like 7d, 24h, 30m, 1w or after:YYYY-MM-DD / before:YYYY-MM-DD");
        return -1;
    }
    if (secs > 1000000000ULL) secs = 1000000000ULL;
    opt->date_kind = SE_DATE_AGE;
    opt->age_seconds = (long long)secs;
    opt->year = opt->month = opt->day = 0;
    return 0;
}

void se_clear_filters(SeOptions *opt)
{
    if (!opt) return;
    opt->file_glob[0] = '\0';
    opt->has_min_size = opt->has_max_size = 0;
    opt->min_size = opt->max_size = 0;
    opt->date_kind = SE_DATE_NONE;
    opt->age_seconds = 0;
    opt->year = opt->month = opt->day = 0;
}

/* ------------------------------------------------------------------ */
/* Display snippets                                                    */
/* ------------------------------------------------------------------ */

int se_display_snippet(const char *raw, int raw_len, int focus_off, int focus_len,
                       int max_disp, char **out, int *out_len, int *out_match_start,
                       int *out_match_len, int *cut_pre, int *cut_post)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (out_match_start) *out_match_start = 0;
    if (out_match_len) *out_match_len = 0;
    if (cut_pre) *cut_pre = 0;
    if (cut_post) *cut_post = 0;
    if (!raw || raw_len < 0 || max_disp < 8) return -1;
    if (focus_off < 0) focus_off = 0;
    if (focus_off > raw_len) focus_off = raw_len;
    if (focus_len < 0) focus_len = 0;
    if (focus_off + focus_len > raw_len) focus_len = raw_len - focus_off;

    size_t cap = (size_t)raw_len * 4u + 16u;
    char *disp = (char *)malloc(cap);
    if (!disp) return -1;
    int dlen = 0;
    int mstart = -1, mend = -1;
    for (int i = 0; i <= raw_len; i++) {
        if (i == focus_off) mstart = dlen;
        if (i == focus_off + focus_len) mend = dlen;
        if (i == raw_len) break;
        unsigned char c = (unsigned char)raw[i];
        if (c == '\t') {
            for (int k = 0; k < 4; k++) disp[dlen++] = ' ';
        } else if (c < 0x20 || c == 0x7f) {
            disp[dlen++] = '.';
        } else {
            disp[dlen++] = (char)c;
        }
    }
    if (mstart < 0) mstart = dlen < focus_off ? dlen : focus_off;
    if (mend < mstart) mend = mstart;
    if (mstart > dlen) mstart = dlen;
    if (mend > dlen) mend = dlen;

    int start = 0, end = dlen;
    if (dlen > max_disp) {
        if (focus_len > 0) {
            int avail = max_disp;
            start = mstart > 60 ? mstart - 60 : 0;
            if (mstart - start + (mend - mstart) > avail) start = mstart;
            end = start + avail;
            if (end > dlen) end = dlen;
            if (end < mend && (mend - mstart) <= avail) {
                int ns = mend - avail;
                if (ns < 0) ns = 0;
                if (ns > mstart) ns = mstart;
                start = ns;
                end = start + avail;
                if (end > dlen) end = dlen;
            }
        } else {
            start = 0;
            end = max_disp;
            if (end > dlen) end = dlen;
        }
        while (start > 0 && start < dlen && ((unsigned char)disp[start] & 0xC0) == 0x80) start++;
        while (end > start && end < dlen && ((unsigned char)disp[end] & 0xC0) == 0x80) end--;
    }
    int outn = end - start;
    if (outn < 0) outn = 0;
    char *res = (char *)malloc((size_t)outn + 1u);
    if (!res) { free(disp); return -1; }
    if (outn > 0) memcpy(res, disp + start, (size_t)outn);
    res[outn] = '\0';
    int ms = mstart - start;
    int me = mend - start;
    if (ms < 0) ms = 0;
    if (me < ms) me = ms;
    if (ms > outn) ms = outn;
    if (me > outn) me = outn;
    if (out) *out = res; else free(res);
    if (out_len) *out_len = outn;
    if (out_match_start) *out_match_start = ms;
    if (out_match_len) *out_match_len = me - ms;
    if (cut_pre) *cut_pre = start > 0;
    if (cut_post) *cut_post = end < dlen;
    free(disp);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Folder walker and search                                            */
/* ------------------------------------------------------------------ */

typedef struct {
    const SeOptions *opt;
    SeResults *res;
    const char *root;
    SeGlob fglobs[SE_MAX_PATTERNS];
    int nfg;
    SeGlob cglob;
    int have_cglob;
    SeRegex *regex;
    int stop;
    char error[256];
    double start_ms;
} SearchCtx;

static int path_join_alloc(char *dst, size_t cap, const char *a, const char *b)
{
    if (!a) a = "";
    if (!b) b = "";
    size_t la = strlen(a), lb = strlen(b);
    int need_sep = la > 0 && a[la - 1] != '/' && a[la - 1] != '\\';
    if (la + (need_sep ? 1u : 0u) + lb + 1u > cap) return -1;
    memcpy(dst, a, la);
    size_t p = la;
    if (need_sep) dst[p++] = '/';
    memcpy(dst + p, b, lb);
    dst[p + lb] = '\0';
    return 0;
}

void se_results_clear(SeResults *res)
{
    if (!res) return;
    for (int i = 0; i < res->count; i++) {
        free(res->hits[i].rel);
        free(res->hits[i].path);
        free(res->hits[i].snippet);
    }
    free(res->hits);
    memset(res, 0, sizeof(*res));
}

static int ctx_error(SearchCtx *c, const char *msg)
{
    if (!c->error[0]) snprintf(c->error, sizeof(c->error), "%s", msg);
    c->stop = 1;
    return -1;
}

static int ctx_expired(SearchCtx *c)
{
    if (c->res->truncated) return 1;
    if (pc_now_ms() - c->start_ms > SE_SEARCH_TIME_MS) {
        c->res->truncated = 1;
        c->stop = 1;
        return 1;
    }
    return 0;
}

static int hit_append(SearchCtx *c, const char *rel, const char *path, int line,
                      const char *raw, int raw_len, int moff, int mlen)
{
    SeResults *res = c->res;
    if (res->count >= SE_MAX_RESULTS) {
        res->truncated = 1;
        c->stop = 1;
        return 0;
    }
    if (res->count >= res->cap) {
        int nc = res->cap ? res->cap * 2 : 32;
        SeHit *nh = (SeHit *)realloc(res->hits, (size_t)nc * sizeof(SeHit));
        if (!nh) return ctx_error(c, "out of memory collecting results");
        res->hits = nh;
        res->cap = nc;
    }
    char *snip = NULL;
    int snip_len = 0, ms = 0, ml = 0, cut_pre = 0, cut_post = 0;
    if (se_display_snippet(raw, raw_len, moff, mlen, 260, &snip, &snip_len,
                           &ms, &ml, &cut_pre, &cut_post) != 0)
        return ctx_error(c, "out of memory building a result");
    char *r = pc_strdup(rel);
    char *p = pc_strdup(path);
    if (!r || !p) {
        free(snip); free(r); free(p);
        return ctx_error(c, "out of memory storing a result");
    }
    int new_file = res->count == 0 ||
                   strcmp(res->hits[res->count - 1].path, path) != 0;
    SeHit *h = &res->hits[res->count++];
    memset(h, 0, sizeof(*h));
    if (new_file) res->files_matched++;
    h->rel = r;
    h->path = p;
    h->line = line;
    h->match_off = moff;
    h->match_len = mlen;
    h->snippet = snip;
    h->snippet_len = snip_len;
    h->snip_cut_pre = cut_pre;
    h->snip_cut_post = cut_post;
    h->snip_match_start = ms;
    h->snip_match_len = ml;
    return 0;
}

static int find_sub(const char *hay, int hlen, const char *needle, int nlen, int icase)
{
    if (nlen <= 0 || nlen > hlen) return -1;
    unsigned char f = (unsigned char)needle[0];
    for (int i = 0; i + nlen <= hlen; i++) {
        if (icase) {
            if (ch_lower((unsigned char)hay[i]) != ch_lower(f)) continue;
        } else {
            if ((unsigned char)hay[i] != f) continue;
        }
        int ok = 1;
        for (int k = 1; k < nlen; k++) {
            if (icase) {
                if (ch_lower((unsigned char)hay[i + k]) != ch_lower((unsigned char)needle[k])) { ok = 0; break; }
            } else if (hay[i + k] != needle[k]) { ok = 0; break; }
        }
        if (ok) return i;
    }
    return -1;
}

static int line_matches(SearchCtx *c, const char *line, int len, int *moff, int *mlen)
{
    const SeOptions *o = c->opt;
    int icase = !o->case_sensitive;
    if (o->mode == SE_MODE_TEXT) {
        int qlen = (int)strlen(o->query);
        int p = find_sub(line, len, o->query, qlen, icase);
        if (p < 0) return 0;
        *moff = p; *mlen = qlen;
        return 1;
    }
    if (o->mode == SE_MODE_GLOB) {
        if (!c->have_cglob) return 0;
        if (!se_glob_match_compiled(&c->cglob, line, len)) return 0;
        *moff = 0; *mlen = len;
        return 1;
    }
    if (o->mode == SE_MODE_REGEX) {
        if (!c->regex) return 0;
        int ms = 0, ml = 0;
        if (!se_regex_search(c->regex, line, len, &ms, &ml)) return 0;
        *moff = ms; *mlen = ml;
        return 1;
    }
    return 0;
}

static void scan_file(SearchCtx *c, const char *rel, const char *full, const struct stat *st)
{
    SeResults *res = c->res;
    if (c->stop) return;
    if (st->st_size > (off_t)SE_MAX_FILE_SIZE) {
        res->files_too_large++;
        return;
    }
    char err[256] = "";
    size_t len = 0;
    unsigned char *data = pc_read_file(full, SE_MAX_FILE_SIZE, &len, err, sizeof(err));
    if (!data) {
        res->files_error++;
        return;
    }
    if (len > 0 && memchr(data, 0, len) != NULL) {
        res->files_binary++;
        free(data);
        return;
    }
    res->files_scanned++;
    int line_no = 1;
    size_t pos = 0;
    int lines_this_file = 0;
    while (pos < len && !c->stop) {
        const char *line = (const char *)data + pos;
        const unsigned char *nl = (const unsigned char *)memchr(line, '\n', len - pos);
        size_t lend = nl ? (size_t)(nl - (const unsigned char *)line) : (len - pos);
        size_t next = nl ? lend + 1u : lend;
        if (lend > 0 && line[lend - 1] == '\r') lend--;
        int llen = (int)(lend > SE_MAX_LINE ? SE_MAX_LINE : lend);
        int mo = 0, ml = 0;
        if (line_matches(c, line, llen, &mo, &ml)) {
            if (hit_append(c, rel, full, line_no, line, llen, mo, ml) < 0) {
                free(data);
                return;
            }
        }
        pos += next;
        line_no++;
        lines_this_file++;
        if ((lines_this_file & 255) == 0 && ctx_expired(c)) break;
    }
    free(data);
}

static int is_skipped_dir(const char *name)
{
    return !strcmp(name, ".git") || !strcmp(name, ".hg") || !strcmp(name, ".svn") ||
           !strcmp(name, ".bzr");
}

typedef struct {
    char **names;
    int count, cap;
} NameList;

static void names_free(NameList *l)
{
    for (int i = 0; i < l->count; i++) free(l->names[i]);
    free(l->names);
    memset(l, 0, sizeof(*l));
}

static int names_add(NameList *l, const char *name)
{
    if (l->count >= l->cap) {
        int nc = l->cap ? l->cap * 2 : 32;
        char **nn = (char **)realloc(l->names, (size_t)nc * sizeof(char *));
        if (!nn) return -1;
        l->names = nn;
        l->cap = nc;
    }
    char *cp = pc_strdup(name);
    if (!cp) return -1;
    l->names[l->count++] = cp;
    return 0;
}

static int cmp_names(const void *a, const void *b)
{
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

static int date_passes(const SeOptions *o, time_t mt)
{
    if (o->date_kind == SE_DATE_NONE) return 1;
    if (o->date_kind == SE_DATE_AGE) {
        time_t now = time(NULL);
        double age = difftime(now, mt);
        return age <= (double)o->age_seconds;
    }
struct tm *lt = localtime(&mt);
    if (!lt) return 1;
    int y = lt->tm_year + 1900, m = lt->tm_mon + 1, d = lt->tm_mday;
    int cmp = (y != o->year) ? (y < o->year ? -1 : 1)
            : (m != o->month) ? (m < o->month ? -1 : 1)
            : (d != o->day) ? (d < o->day ? -1 : 1) : 0;
    if (o->date_kind == SE_DATE_AFTER) return cmp >= 0;
    return cmp < 0;
}

static void walk_dir(SearchCtx *c, const char *dir, const char *rel, int depth)
{
    SeResults *res = c->res;
    if (c->stop) return;
    if (depth > SE_MAX_DEPTH) { res->truncated = 1; return; }
    if (ctx_expired(c)) return;
    DIR *dp = opendir(dir);
    if (!dp) {
        if (depth == 0) ctx_error(c, "cannot read the search folder");
        else res->files_error++;
        return;
    }
    NameList list;
    memset(&list, 0, sizeof(list));
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (names_add(&list, de->d_name) != 0) {
            ctx_error(c, "out of memory listing a folder");
            break;
        }
    }
    closedir(dp);
    if (!c->stop && list.count > 1) qsort(list.names, (size_t)list.count, sizeof(char *), cmp_names);

    for (int i = 0; i < list.count && !c->stop; i++) {
        const char *name = list.names[i];
        char full[SE_PATH_MAX], rpath[SE_PATH_MAX];
        if (path_join_alloc(full, sizeof(full), dir, name) != 0 ||
            path_join_alloc(rpath, sizeof(rpath), rel, name) != 0) {
            res->truncated = 1;
            continue;
        }
        struct stat st;
        if (lstat(full, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) { res->symlinks_skipped++; continue; }
        if (S_ISDIR(st.st_mode)) {
            if (is_skipped_dir(name)) continue;
            if (depth >= SE_MAX_DEPTH) { res->truncated = 1; continue; }
            walk_dir(c, full, rpath, depth + 1);
            continue;
        }
        if (!S_ISREG(st.st_mode)) continue;
        res->files_visited++;

        if (c->nfg > 0) {
            int ok = 0;
            for (int g = 0; g < c->nfg; g++) {
                if (se_glob_match_compiled(&c->fglobs[g], name, (int)strlen(name))) { ok = 1; break; }
            }
            if (!ok) continue;
        }
        unsigned long long sz = (unsigned long long)st.st_size;
        if (c->opt->has_min_size && sz < c->opt->min_size) continue;
        if (c->opt->has_max_size && sz > c->opt->max_size) continue;
        if (!date_passes(c->opt, st.st_mtime)) continue;

        if (res->files_checked >= SE_MAX_FILES) {
            res->truncated = 1;
            c->stop = 1;
            break;
        }
        res->files_checked++;
        scan_file(c, rpath, full, &st);
        if (ctx_expired(c)) break;
    }
    names_free(&list);
}

int se_validate_file_filter(const char *text, int icase, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    char buf[SE_MAX_FILTER];
    trim_copy(buf, sizeof(buf), text ? text : "");
    if (!buf[0]) return 0;
    const char *p = buf;
    int count = 0;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ';' || *p == ',')) p++;
        if (!*p) break;
        if (count >= SE_MAX_PATTERNS) {
            seterr(err, errcap, "too many file filter patterns (max %d)", SE_MAX_PATTERNS);
            return -1;
        }
        const char *s = p;
        while (*p && !isspace((unsigned char)*p) && *p != ';' && *p != ',') p++;
        char pat[SE_MAX_FILTER];
        size_t n = (size_t)(p - s);
        if (n >= sizeof(pat)) { seterr(err, errcap, "file filter pattern is too long"); return -1; }
        memcpy(pat, s, n);
        pat[n] = '\0';
        SeGlob g;
        char gerr[128] = "";
        if (se_glob_compile(&g, pat, icase, gerr, sizeof(gerr)) != 0) {
            seterr(err, errcap, "file filter %s: %s", pat, gerr);
            return -1;
        }
        se_glob_free(&g);
        count++;
    }
    return 0;
}

static int compile_file_filters(SearchCtx *c, char *err, size_t errcap)
{
    char buf[SE_MAX_FILTER];
    trim_copy(buf, sizeof(buf), c->opt->file_glob);
    if (!buf[0]) return 0;
    const char *p = buf;
    while (*p && c->nfg < SE_MAX_PATTERNS) {
        while (*p && (isspace((unsigned char)*p) || *p == ';' || *p == ',')) p++;
        if (!*p) break;
        const char *s = p;
        while (*p && !isspace((unsigned char)*p) && *p != ';' && *p != ',') p++;
        size_t n = (size_t)(p - s);
        if (n == 0) continue;
        char pat[SE_MAX_FILTER];
        if (n >= sizeof(pat)) { seterr(err, errcap, "file filter pattern is too long"); return -1; }
        memcpy(pat, s, n);
        pat[n] = '\0';
        char gerr[128] = "";
        if (se_glob_compile(&c->fglobs[c->nfg], pat, !c->opt->case_sensitive,
                            gerr, sizeof(gerr)) != 0) {
            seterr(err, errcap, "file filter %s: %s", pat, gerr);
            return -1;
        }
        c->nfg++;
    }
    if (*p) {
        seterr(err, errcap, "too many file filter patterns (max %d)", SE_MAX_PATTERNS);
        return -1;
    }
    return 0;
}

int se_search(const char *root, const SeOptions *opt, SeResults *res,
              char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!res) return -1;
    se_results_clear(res);
    if (!opt) { seterr(err, errcap, "missing search options"); return -1; }
    if (!opt->query[0]) return 0;
    if (opt->mode != SE_MODE_TEXT && opt->mode != SE_MODE_GLOB && opt->mode != SE_MODE_REGEX) {
        seterr(err, errcap, "invalid search mode");
        snprintf(res->error, sizeof(res->error), "%s", err ? err : "invalid search mode");
        return -1;
    }
    if (!root || !root[0] || !pc_dir_exists(root)) {
        seterr(err, errcap, "search folder was not found");
        snprintf(res->error, sizeof(res->error), "%s", err ? err : "search folder was not found");
        return -1;
    }
    if (opt->has_min_size && opt->has_max_size && opt->min_size > opt->max_size) {
        seterr(err, errcap, "minimum size is larger than maximum size");
        snprintf(res->error, sizeof(res->error), "%s", err ? err : "invalid size filter");
        return -1;
    }

    SearchCtx c;
    memset(&c, 0, sizeof(c));
    c.opt = opt;
    c.res = res;
    c.root = root;
    c.start_ms = pc_now_ms();

    char tmp_err[256] = "";
    if (compile_file_filters(&c, tmp_err, sizeof(tmp_err)) != 0) {
        seterr(err, errcap, "%s", tmp_err);
        snprintf(res->error, sizeof(res->error), "%s", tmp_err);
        goto fail;
    }
    if (opt->mode == SE_MODE_GLOB) {
        if (se_glob_compile(&c.cglob, opt->query, !opt->case_sensitive,
                            tmp_err, sizeof(tmp_err)) != 0) {
            seterr(err, errcap, "glob: %s", tmp_err);
            snprintf(res->error, sizeof(res->error), "glob: %.200s", tmp_err);
            goto fail;
        }
        c.have_cglob = 1;
    } else if (opt->mode == SE_MODE_REGEX) {
        c.regex = se_regex_compile(opt->query, !opt->case_sensitive,
                                   tmp_err, sizeof(tmp_err));
        if (!c.regex) {
            seterr(err, errcap, "regex: %s", tmp_err);
            snprintf(res->error, sizeof(res->error), "regex: %.200s", tmp_err);
            goto fail;
        }
    }
    DIR *probe = opendir(root);
    if (!probe) {
        seterr(err, errcap, "cannot read the search folder");
        snprintf(res->error, sizeof(res->error), "%s", err ? err : "cannot read the search folder");
        goto fail;
    }
    closedir(probe);
    walk_dir(&c, root, "", 0);
    if (c.error[0]) {
        seterr(err, errcap, "%s", c.error);
        snprintf(res->error, sizeof(res->error), "%s", c.error);
        goto fail;
    }
    se_glob_free(&c.cglob);
    for (int i = 0; i < c.nfg; i++) se_glob_free(&c.fglobs[i]);
    se_regex_free(c.regex);
    return 0;

fail:
    se_glob_free(&c.cglob);
    for (int i = 0; i < c.nfg; i++) se_glob_free(&c.fglobs[i]);
    se_regex_free(c.regex);
    {
        char ebuf[256];
        snprintf(ebuf, sizeof(ebuf), "%s", res->error);
        se_results_clear(res);
        snprintf(res->error, sizeof(res->error), "%s", ebuf);
    }
    return -1;
}

int se_regex_group_count(const SeRegex *re)
{
    return re ? re->ngroups : 0;
}
