/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* sed.c - sedpretty engine: a small byte-oriented regex engine with
 * backtracking VM, literal/regex line replacement, EOL conversion and rename
 * target computation. */
#define _GNU_SOURCE
#include "sed.h"
#include "pc.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SED_MAX_GROUPS 16
#define SED_MAX_CAPS (2 * (SED_MAX_GROUPS + 1))
#define SED_STEP_BUDGET 1000000

static void set_err(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

void sed_options_default(SedOptions *opt)
{
    if (!opt) return;
    memset(opt, 0, sizeof(*opt));
    opt->mode = SED_MODE_REPLACE;
    opt->regex = 1;
    opt->replace_all = 1;
    opt->eol = SED_EOL_KEEP;
}

const char *sed_eol_name(int eol)
{
    switch (eol) {
    case SED_EOL_LF: return "LF";
    case SED_EOL_CRLF: return "CRLF";
    default: return "Keep";
    }
}

int sed_eol_from_name(const char *name)
{
    if (!name) return -1;
    if (!strcmp(name, "keep")) return SED_EOL_KEEP;
    if (!strcmp(name, "lf")) return SED_EOL_LF;
    if (!strcmp(name, "crlf")) return SED_EOL_CRLF;
    return -1;
}

/* ------------------------------------------------------------------ */
/* Regex AST                                                           */
/* ------------------------------------------------------------------ */

enum {
    RN_EMPTY, RN_CHAR, RN_ANY, RN_CLASS, RN_BOL, RN_EOL,
    RN_SEQ, RN_ALT, RN_REPEAT, RN_GROUP
};

typedef struct RNode {
    int type;
    unsigned char ch;
    unsigned char cls[32];
    int fold;
    int neg;
    int min, max;
    int group;
    struct RNode **kids;
    int nkids;
    struct RNode *child;
} RNode;

static RNode *new_node(int type)
{
    RNode *n = (RNode *)calloc(1, sizeof(RNode));
    if (n) n->type = type;
    return n;
}

static void free_node(RNode *n)
{
    if (!n) return;
    for (int i = 0; i < n->nkids; i++) free_node(n->kids[i]);
    free(n->kids);
    free_node(n->child);
    free(n);
}

static void bm_set(unsigned char cls[32], unsigned char c)
{
    cls[c >> 3] |= (unsigned char)(1u << (c & 7u));
}

static void bm_all(unsigned char cls[32])
{
    memset(cls, 0xFF, 32);
}

static int bm_has(const unsigned char cls[32], unsigned char c)
{
    return (cls[c >> 3] >> (c & 7u)) & 1u;
}

static unsigned char lower_ascii(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') return (unsigned char)(c + 32);
    return c;
}

static void add_digit(unsigned char cls[32])
{
    for (int c = '0'; c <= '9'; c++) bm_set(cls, (unsigned char)c);
}

static void add_word(unsigned char cls[32])
{
    for (int c = 'a'; c <= 'z'; c++) bm_set(cls, (unsigned char)c);
    for (int c = 'A'; c <= 'Z'; c++) bm_set(cls, (unsigned char)c);
    for (int c = '0'; c <= '9'; c++) bm_set(cls, (unsigned char)c);
    bm_set(cls, '_');
}

static void add_space(unsigned char cls[32])
{
    bm_set(cls, ' ');
    bm_set(cls, '\t');
    bm_set(cls, '\n');
    bm_set(cls, '\r');
    bm_set(cls, '\v');
    bm_set(cls, '\f');
}

static void add_shorthand(unsigned char cls[32], unsigned char e)
{
    unsigned char tmp[32];
    memset(tmp, 0, sizeof(tmp));
    if (e == 'd' || e == 'D') add_digit(tmp);
    else if (e == 'w' || e == 'W') add_word(tmp);
    else add_space(tmp);
    if (e == 'D' || e == 'W' || e == 'S') {
        unsigned char all[32];
        bm_all(all);
        for (int i = 0; i < 32; i++) all[i] &= (unsigned char)~tmp[i];
        for (int i = 0; i < 32; i++) cls[i] |= all[i];
    } else {
        for (int i = 0; i < 32; i++) cls[i] |= tmp[i];
    }
}

typedef struct {
    const char *pat;
    size_t len, pos;
    int ignore_case;
    int ngroups;
    int failed;
    char *err;
    size_t errcap;
} Parser;

static void perr(Parser *p, const char *fmt, ...)
{
    if (p->failed) return;
    p->failed = 1;
    if (!p->err || p->errcap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->err, p->errcap, fmt, ap);
    va_end(ap);
}

static RNode *parse_alt(Parser *p);

static RNode *parse_class(Parser *p)
{
    p->pos++; /* [ */
    unsigned char bits[32];
    memset(bits, 0, sizeof(bits));
    int neg = 0;
    if (p->pos < p->len && p->pat[p->pos] == '^') { neg = 1; p->pos++; }
    int first = 1, closed = 0;
    while (p->pos < p->len) {
        if (p->pat[p->pos] == ']' && !first) { p->pos++; closed = 1; break; }
        first = 0;
        unsigned char c = (unsigned char)p->pat[p->pos++];
        int simple = 1;
        unsigned char lit = c;
        if (c == '\\') {
            if (p->pos >= p->len) { perr(p, "trailing backslash in character class"); return NULL; }
            unsigned char e = (unsigned char)p->pat[p->pos++];
            if (e == 'd' || e == 'D' || e == 'w' || e == 'W' || e == 's' || e == 'S') {
                add_shorthand(bits, e);
                simple = 0;
            } else if (e == 'n') lit = '\n';
            else if (e == 'r') lit = '\r';
            else if (e == 't') lit = '\t';
            else lit = e;
        }
        if (!simple) continue;
        if (p->pos + 1 < p->len && p->pat[p->pos] == '-' && p->pat[p->pos + 1] != ']') {
            p->pos++; /* - */
            unsigned char c2 = (unsigned char)p->pat[p->pos++];
            unsigned char lit2 = c2;
            int simple2 = 1;
            if (c2 == '\\') {
                if (p->pos >= p->len) { perr(p, "trailing backslash in character class"); return NULL; }
                unsigned char e = (unsigned char)p->pat[p->pos++];
                if (e == 'd' || e == 'D' || e == 'w' || e == 'W' || e == 's' || e == 'S') {
                    bm_set(bits, lit);
                    bm_set(bits, '-');
                    add_shorthand(bits, e);
                    simple2 = 0;
                } else if (e == 'n') lit2 = '\n';
                else if (e == 'r') lit2 = '\r';
                else if (e == 't') lit2 = '\t';
                else lit2 = e;
            }
            if (!simple2) continue;
            if (lit2 < lit) { unsigned char t = lit; lit = lit2; lit2 = t; }
            for (int x = lit; x <= (int)lit2; x++) bm_set(bits, (unsigned char)x);
        } else {
            bm_set(bits, lit);
        }
    }
    if (!closed) { perr(p, "unterminated character class '['"); return NULL; }
    if (p->ignore_case) {
        for (int c = 'a'; c <= 'z'; c++) {
            if (bm_has(bits, (unsigned char)c)) bm_set(bits, (unsigned char)(c - 32));
            if (bm_has(bits, (unsigned char)(c - 32))) bm_set(bits, (unsigned char)c);
        }
    }
    RNode *n = new_node(RN_CLASS);
    if (!n) { perr(p, "out of memory"); return NULL; }
    memcpy(n->cls, bits, sizeof(bits));
    n->neg = neg;
    return n;
}

static RNode *parse_atom(Parser *p)
{
    if (p->pos >= p->len) return new_node(RN_EMPTY);
    unsigned char c = (unsigned char)p->pat[p->pos];
    if (c == '(') {
        p->pos++;
        int group = 0;
        if (p->pos + 1 < p->len && p->pat[p->pos] == '?' && p->pat[p->pos + 1] == ':') {
            p->pos += 2;
        } else if (p->pos < p->len && p->pat[p->pos] == '?') {
            perr(p, "unsupported group syntax '(?'");
            return NULL;
        } else {
            group = ++p->ngroups;
            if (group > SED_MAX_GROUPS) {
                perr(p, "too many capture groups (max %d)", SED_MAX_GROUPS);
                return NULL;
            }
        }
        RNode *inner = parse_alt(p);
        if (!inner || p->failed) { free_node(inner); return NULL; }
        if (p->pos >= p->len || p->pat[p->pos] != ')') {
            perr(p, "unmatched '('");
            free_node(inner);
            return NULL;
        }
        p->pos++;
        if (!group) return inner;
        RNode *g = new_node(RN_GROUP);
        if (!g) { perr(p, "out of memory"); free_node(inner); return NULL; }
        g->group = group;
        g->child = inner;
        return g;
    }
    if (c == '[') return parse_class(p);
    if (c == '.') { p->pos++; return new_node(RN_ANY); }
    if (c == '^') { p->pos++; return new_node(RN_BOL); }
    if (c == '$') { p->pos++; return new_node(RN_EOL); }
    if (c == '*' || c == '+' || c == '?') {
        perr(p, "nothing to repeat before '%c'", c);
        return NULL;
    }
    if (c == '\\') {
        p->pos++;
        if (p->pos >= p->len) { perr(p, "trailing backslash"); return NULL; }
        unsigned char e = (unsigned char)p->pat[p->pos++];
        if (e == 'd' || e == 'D' || e == 'w' || e == 'W' || e == 's' || e == 'S') {
            RNode *n = new_node(RN_CLASS);
            if (!n) { perr(p, "out of memory"); return NULL; }
            add_shorthand(n->cls, e);
            return n;
        }
        RNode *n = new_node(RN_CHAR);
        if (!n) { perr(p, "out of memory"); return NULL; }
        if (e == 'n') n->ch = '\n';
        else if (e == 'r') n->ch = '\r';
        else if (e == 't') n->ch = '\t';
        else n->ch = e;
        n->fold = p->ignore_case;
        return n;
    }
    p->pos++;
    RNode *n = new_node(RN_CHAR);
    if (!n) { perr(p, "out of memory"); return NULL; }
    n->ch = c;
    n->fold = p->ignore_case;
    return n;
}

static RNode *parse_repeat(Parser *p)
{
    RNode *atom = parse_atom(p);
    if (!atom || p->failed) { free_node(atom); return NULL; }
    if (p->pos < p->len) {
        char q = p->pat[p->pos];
        if (q == '*' || q == '+' || q == '?') {
            p->pos++;
            int mn = 0, mx = -1;
            if (q == '+') mn = 1;
            else if (q == '?') { mn = 0; mx = 1; }
            RNode *rep = new_node(RN_REPEAT);
            if (!rep) { perr(p, "out of memory"); free_node(atom); return NULL; }
            rep->min = mn;
            rep->max = mx;
            rep->child = atom;
            return rep;
        }
    }
    return atom;
}

static RNode *parse_seq(Parser *p)
{
    RNode *seq = new_node(RN_SEQ);
    if (!seq) { perr(p, "out of memory"); return NULL; }
    while (p->pos < p->len && p->pat[p->pos] != '|' && p->pat[p->pos] != ')') {
        RNode *r = parse_repeat(p);
        if (!r || p->failed) {
            free_node(r);
            free_node(seq);
            return NULL;
        }
        if (r->type == RN_EMPTY) { free_node(r); continue; }
        RNode **nk = (RNode **)realloc(seq->kids, sizeof(RNode *) * (size_t)(seq->nkids + 1));
        if (!nk) { free_node(r); free_node(seq); perr(p, "out of memory"); return NULL; }
        seq->kids = nk;
        seq->kids[seq->nkids++] = r;
    }
    if (seq->nkids == 0) { free_node(seq); return new_node(RN_EMPTY); }
    if (seq->nkids == 1) {
        RNode *only = seq->kids[0];
        free(seq->kids);
        free(seq);
        return only;
    }
    return seq;
}

static RNode *parse_alt(Parser *p)
{
    RNode *first = parse_seq(p);
    if (!first || p->failed) { free_node(first); return NULL; }
    if (p->pos >= p->len || p->pat[p->pos] != '|') return first;
    RNode *alt = new_node(RN_ALT);
    if (!alt) { perr(p, "out of memory"); free_node(first); return NULL; }
    alt->kids = (RNode **)malloc(sizeof(RNode *));
    if (!alt->kids) { perr(p, "out of memory"); free_node(first); free(alt); return NULL; }
    alt->kids[0] = first;
    alt->nkids = 1;
    while (p->pos < p->len && p->pat[p->pos] == '|') {
        p->pos++;
        RNode *next = parse_seq(p);
        if (!next || p->failed) { free_node(next); free_node(alt); return NULL; }
        RNode **nk = (RNode **)realloc(alt->kids, sizeof(RNode *) * (size_t)(alt->nkids + 1));
        if (!nk) { perr(p, "out of memory"); free_node(next); free_node(alt); return NULL; }
        alt->kids = nk;
        alt->kids[alt->nkids++] = next;
    }
    return alt;
}

/* ------------------------------------------------------------------ */
/* Regex bytecode + VM                                                 */
/* ------------------------------------------------------------------ */

enum { OP_CHAR, OP_ANY, OP_CLASS, OP_BOL, OP_EOL, OP_SPLIT, OP_JMP, OP_SAVE, OP_MATCH };

typedef struct {
    unsigned char op;
    unsigned char ch;
    unsigned char fold;
    unsigned char neg;
    unsigned char cls[32];
    int x, y;
} Inst;

typedef struct {
    Inst *code;
    int n;
    int ngroups;
} SedRegex;

typedef struct {
    Inst *code;
    int n, cap;
    int failed;
} Compiler;

static int emit(Compiler *c, unsigned char op)
{
    if (c->n == c->cap) {
        int ncap = c->cap ? c->cap * 2 : 64;
        Inst *ni = (Inst *)realloc(c->code, sizeof(Inst) * (size_t)ncap);
        if (!ni) { c->failed = 1; return 0; }
        c->code = ni;
        c->cap = ncap;
    }
    Inst *in = &c->code[c->n];
    memset(in, 0, sizeof(*in));
    in->op = op;
    in->x = in->y = -1;
    return c->n++;
}

static void compile_node(Compiler *c, const RNode *n)
{
    if (!n || c->failed) return;
    switch (n->type) {
    case RN_EMPTY:
        break;
    case RN_CHAR: {
        int i = emit(c, OP_CHAR);
        if (c->failed) return;
        c->code[i].ch = n->ch;
        c->code[i].fold = (unsigned char)(n->fold ? 1 : 0);
        break;
    }
    case RN_ANY:
        emit(c, OP_ANY);
        break;
    case RN_CLASS: {
        int i = emit(c, OP_CLASS);
        if (c->failed) return;
        memcpy(c->code[i].cls, n->cls, 32);
        c->code[i].neg = (unsigned char)(n->neg ? 1 : 0);
        break;
    }
    case RN_BOL:
        emit(c, OP_BOL);
        break;
    case RN_EOL:
        emit(c, OP_EOL);
        break;
    case RN_SEQ:
        for (int i = 0; i < n->nkids && !c->failed; i++) compile_node(c, n->kids[i]);
        break;
    case RN_ALT: {
        if (n->nkids <= 0) break;
        int *jmps = (int *)malloc(sizeof(int) * (size_t)(n->nkids > 1 ? n->nkids - 1 : 1));
        if (!jmps) { c->failed = 1; return; }
        for (int i = 0; i < n->nkids - 1 && !c->failed; i++) {
            int sp = emit(c, OP_SPLIT);
            if (c->failed) break;
            c->code[sp].x = c->n;
            compile_node(c, n->kids[i]);
            int j = emit(c, OP_JMP);
            if (c->failed) break;
            jmps[i] = j;
            c->code[sp].y = c->n;
        }
        if (!c->failed) compile_node(c, n->kids[n->nkids - 1]);
        if (!c->failed) {
            for (int i = 0; i < n->nkids - 1; i++) c->code[jmps[i]].x = c->n;
        }
        free(jmps);
        break;
    }
    case RN_GROUP: {
        int s = emit(c, OP_SAVE);
        if (c->failed) return;
        c->code[s].x = 2 * n->group;
        compile_node(c, n->child);
        if (c->failed) return;
        int e = emit(c, OP_SAVE);
        if (c->failed) return;
        c->code[e].x = 2 * n->group + 1;
        break;
    }
    case RN_REPEAT: {
        int min = n->min, max = n->max;
        for (int i = 0; i < min && !c->failed; i++) compile_node(c, n->child);
        if (c->failed) break;
        if (max < 0) {
            int sp = emit(c, OP_SPLIT);
            if (c->failed) break;
            c->code[sp].x = c->n;
            compile_node(c, n->child);
            if (c->failed) break;
            emit(c, OP_JMP);
            if (c->failed) break;
            c->code[c->n - 1].x = sp;
            c->code[sp].y = c->n;
        } else {
            int count = max - min;
            int *splits = NULL;
            if (count > 0) {
                splits = (int *)malloc(sizeof(int) * (size_t)count);
                if (!splits) { c->failed = 1; break; }
            }
            for (int i = 0; i < count && !c->failed; i++) {
                int sp = emit(c, OP_SPLIT);
                if (c->failed) break;
                splits[i] = sp;
                c->code[sp].x = c->n;
                compile_node(c, n->child);
            }
            if (!c->failed) {
                for (int i = 0; i < count; i++) c->code[splits[i]].y = c->n;
            }
            free(splits);
        }
        break;
    }
    default:
        break;
    }
}

static void regex_free(SedRegex *re)
{
    if (!re) return;
    free(re->code);
    free(re);
}

static int regex_compile(const char *pat, int ignore_case, SedRegex **out,
                         char *err, size_t errcap)
{
    *out = NULL;
    if (!pat || !pat[0]) { set_err(err, errcap, "pattern is empty"); return -1; }
    Parser p;
    memset(&p, 0, sizeof(p));
    p.pat = pat;
    p.len = strlen(pat);
    p.ignore_case = ignore_case;
    p.err = err;
    p.errcap = errcap;
    RNode *root = parse_alt(&p);
    if (!root || p.failed) {
        free_node(root);
        if (!p.failed) set_err(err, errcap, "invalid pattern");
        return -1;
    }
    if (p.pos < p.len) {
        if (p.pat[p.pos] == ')') set_err(err, errcap, "unmatched ')'");
        else set_err(err, errcap, "unexpected pattern character");
        free_node(root);
        return -1;
    }
    Compiler c;
    memset(&c, 0, sizeof(c));
    int s = emit(&c, OP_SAVE);
    if (!c.failed) c.code[s].x = 0;
    compile_node(&c, root);
    if (!c.failed) {
        int e = emit(&c, OP_SAVE);
        if (!c.failed) c.code[e].x = 1;
    }
    if (!c.failed) emit(&c, OP_MATCH);
    free_node(root);
    if (c.failed) {
        free(c.code);
        set_err(err, errcap, "pattern is too large");
        return -1;
    }
    SedRegex *re = (SedRegex *)calloc(1, sizeof(SedRegex));
    if (!re) {
        free(c.code);
        set_err(err, errcap, "out of memory");
        return -1;
    }
    re->code = c.code;
    re->n = c.n;
    re->ngroups = p.ngroups;
    *out = re;
    return 0;
}

typedef struct {
    int pc;
    size_t sp;
    int trail;
} BtFrame;

typedef struct {
    int slot;
    int old;
} TrailEnt;

typedef struct {
    BtFrame *bt;
    int nbt, capbt;
    TrailEnt *trail;
    int ntrail, captrail;
} RegexExec;

static void regex_exec_free(RegexExec *ex)
{
    if (!ex) return;
    free(ex->bt);
    free(ex->trail);
    memset(ex, 0, sizeof(*ex));
}

static int bt_push(RegexExec *ex, int pc, size_t sp)
{
    if (ex->nbt == ex->capbt) {
        int ncap = ex->capbt ? ex->capbt * 2 : 256;
        if (ncap > SED_STEP_BUDGET + 16) ncap = SED_STEP_BUDGET + 16;
        if (ex->nbt >= ncap) return -1;
        BtFrame *nb = (BtFrame *)realloc(ex->bt, sizeof(BtFrame) * (size_t)ncap);
        if (!nb) return -1;
        ex->bt = nb;
        ex->capbt = ncap;
    }
    ex->bt[ex->nbt].pc = pc;
    ex->bt[ex->nbt].sp = sp;
    ex->bt[ex->nbt].trail = ex->ntrail;
    ex->nbt++;
    return 0;
}

static int trail_push(RegexExec *ex, int slot, int old)
{
    if (ex->ntrail == ex->captrail) {
        int ncap = ex->captrail ? ex->captrail * 2 : 256;
        if (ncap > SED_STEP_BUDGET + 16) ncap = SED_STEP_BUDGET + 16;
        if (ex->ntrail >= ncap) return -1;
        TrailEnt *nt = (TrailEnt *)realloc(ex->trail, sizeof(TrailEnt) * (size_t)ncap);
        if (!nt) return -1;
        ex->trail = nt;
        ex->captrail = ncap;
    }
    ex->trail[ex->ntrail].slot = slot;
    ex->trail[ex->ntrail].old = old;
    ex->ntrail++;
    return 0;
}

/* Try to match starting at start. Returns 1 on match, 0 no match, -1 limit/OOM. */
static int vm_attempt(RegexExec *ex, const SedRegex *re, const char *text, size_t len,
                      size_t start, int *steps, int *caps, int ncaps)
{
    int pc = 0;
    size_t sp = start;
    ex->nbt = 0;
    ex->ntrail = 0;
    for (int i = 0; i < ncaps; i++) caps[i] = -1;
    for (;;) {
        if (++(*steps) > SED_STEP_BUDGET) return -1;
        const Inst *in = &re->code[pc];
        switch (in->op) {
        case OP_CHAR:
            if (sp < len) {
                unsigned char a = (unsigned char)text[sp], b = in->ch;
                if (in->fold) { a = lower_ascii(a); b = lower_ascii(b); }
                if (a == b) { pc++; sp++; continue; }
            }
            goto fail;
        case OP_ANY:
            if (sp < len && text[sp] != '\n') { pc++; sp++; continue; }
            goto fail;
        case OP_CLASS:
            if (sp < len) {
                unsigned char ch = (unsigned char)text[sp];
                int inb = bm_has(in->cls, ch);
                if (in->neg) inb = !inb;
                if (inb) { pc++; sp++; continue; }
            }
            goto fail;
        case OP_BOL:
            if (sp == 0) { pc++; continue; }
            goto fail;
        case OP_EOL:
            if (sp == len) { pc++; continue; }
            goto fail;
        case OP_JMP:
            pc = in->x;
            continue;
        case OP_SAVE:
            if (trail_push(ex, in->x, caps[in->x]) != 0) return -1;
            caps[in->x] = (int)sp;
            pc++;
            continue;
        case OP_SPLIT:
            if (bt_push(ex, in->y, sp) != 0) return -1;
            pc = in->x;
            continue;
        case OP_MATCH:
            return 1;
        default:
            return 0;
        }
    fail:
        if (ex->nbt <= 0) return 0;
        {
            BtFrame f = ex->bt[--ex->nbt];
            while (ex->ntrail > f.trail) {
                ex->ntrail--;
                caps[ex->trail[ex->ntrail].slot] = ex->trail[ex->ntrail].old;
            }
            pc = f.pc;
            sp = f.sp;
        }
    }
}

static int regex_find(RegexExec *ex, const SedRegex *re, const char *text, size_t len,
                      size_t from, int *caps, int ncaps, int *mstart, int *mend)
{
    int steps = 0;
    for (size_t start = from; start <= len; start++) {
        int r = vm_attempt(ex, re, text, len, start, &steps, caps, ncaps);
        if (r < 0) return -1;
        if (r == 1) {
            *mstart = caps[0];
            *mend = caps[1];
            return 1;
        }
        if (start == len) break;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Replacement building                                                */
/* ------------------------------------------------------------------ */

static void append_capture(PcBuf *out, const char *line, const int *caps, int group,
                           int ngroups)
{
    if (group < 0 || group > ngroups) return;
    int s = caps[2 * group], e = caps[2 * group + 1];
    if (s >= 0 && e > s) pc_buf_append(out, line + s, (size_t)(e - s));
}

static void append_replacement(PcBuf *out, const char *rep, const char *line,
                               const int *caps, int ngroups)
{
    size_t rl = strlen(rep);
    for (size_t i = 0; i < rl; i++) {
        char c = rep[i];
        if (c == '\\' && i + 1 < rl) {
            char n = rep[i + 1];
            if (n >= '0' && n <= '9') {
                append_capture(out, line, caps, n - '0', ngroups);
                i++;
                continue;
            }
            if (n == '\\' || n == '$' || n == '&') { pc_buf_appendc(out, n); i++; continue; }
            pc_buf_appendc(out, n);
            i++;
            continue;
        }
        if (c == '$' && i + 1 < rl) {
            char n = rep[i + 1];
            if (n == '&') { append_capture(out, line, caps, 0, ngroups); i++; continue; }
            if (n >= '0' && n <= '9') {
                append_capture(out, line, caps, n - '0', ngroups);
                i++;
                continue;
            }
            if (n == '$') { pc_buf_appendc(out, '$'); i++; continue; }
        }
        pc_buf_appendc(out, c);
    }
}

static int literal_equal(const char *a, const char *b, size_t n, int icase)
{
    if (!icase) return memcmp(a, b, n) == 0;
    for (size_t i = 0; i < n; i++) {
        if (lower_ascii((unsigned char)a[i]) != lower_ascii((unsigned char)b[i])) return 0;
    }
    return 1;
}

/* Replace within a single line (no newline bytes) appending to out. */
static int transform_line(const SedOptions *opt, const SedRegex *re, RegexExec *ex,
                          const char *line, size_t len, PcBuf *out, int *matches,
                          char *err, size_t errcap)
{
    pc_buf_clear(out);
    if (opt->regex) {
        int ncaps = 2 * (re->ngroups + 1);
        size_t search = 0, last = 0;
        while (search <= len) {
            int caps[SED_MAX_CAPS];
            int ms = 0, me = 0;
            int r = regex_find(ex, re, line, len, search, caps, ncaps, &ms, &me);
            if (r < 0) {
                set_err(err, errcap, "regex is too complex (step limit) or out of memory");
                return -1;
            }
            if (r == 0) break;
            if (ms < 0) ms = 0;
            if (me < ms) me = ms;
            if ((size_t)ms > len) ms = (int)len;
            if ((size_t)me > len) me = (int)len;
            if ((size_t)ms > last) pc_buf_append(out, line + last, (size_t)ms - last);
            append_replacement(out, opt->replacement, line, caps, re->ngroups);
            (*matches)++;
            last = (size_t)me;
            if (!opt->replace_all) break;
            if (me == ms) {
                if ((size_t)ms < len) {
                    pc_buf_appendc(out, line[ms]);
                    last = (size_t)ms + 1;
                    search = last;
                } else {
                    last = len;
                    break;
                }
            } else {
                search = (size_t)me;
            }
        }
        if (last < len) pc_buf_append(out, line + last, len - last);
    } else {
        size_t plen = strlen(opt->pattern);
        if (plen == 0) { set_err(err, errcap, "pattern is empty"); return -1; }
        size_t search = 0, last = 0;
        while (search <= len) {
            if (plen > len) break;
            size_t found = (size_t)-1;
            for (size_t i = search; i + plen <= len; i++) {
                if (literal_equal(line + i, opt->pattern, plen, opt->ignore_case)) {
                    found = i;
                    break;
                }
            }
            if (found == (size_t)-1) break;
            if (found > last) pc_buf_append(out, line + last, found - last);
            pc_buf_append(out, opt->replacement, strlen(opt->replacement));
            (*matches)++;
            last = found + plen;
            if (!opt->replace_all) break;
            search = last;
        }
        if (last < len) pc_buf_append(out, line + last, len - last);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Public transforms                                                   */
/* ------------------------------------------------------------------ */

int sed_validate_options(const SedOptions *opt, char *err, size_t errcap)
{
    if (!opt) { set_err(err, errcap, "no options"); return -1; }
    if (!opt->pattern[0]) { set_err(err, errcap, "pattern is empty"); return -1; }
    if (opt->mode != SED_MODE_REPLACE && opt->mode != SED_MODE_RENAME) {
        set_err(err, errcap, "unknown mode");
        return -1;
    }
    if (opt->regex) {
        SedRegex *re = NULL;
        if (regex_compile(opt->pattern, opt->ignore_case, &re, err, errcap) != 0) return -1;
        regex_free(re);
    }
    return 0;
}

void sed_result_free(SedResult *res)
{
    if (!res) return;
    free(res->out);
    memset(res, 0, sizeof(*res));
}

int sed_transform_text(const char *in, size_t in_len, const SedOptions *opt,
                       SedResult *res, char *err, size_t errcap)
{
    if (!res) return -1;
    memset(res, 0, sizeof(*res));
    if (!opt) { set_err(err, errcap, "no options"); return -1; }
    if (!opt->pattern[0]) { set_err(err, errcap, "pattern is empty"); return -1; }
    if (!in && in_len > 0) { set_err(err, errcap, "no input data"); return -1; }
    if (in_len > SED_MAX_FILE) {
        set_err(err, errcap, "file is larger than %u MiB", (unsigned)(SED_MAX_FILE / (1024u * 1024u)));
        return -1;
    }
    SedRegex *re = NULL;
    if (opt->regex) {
        if (regex_compile(opt->pattern, opt->ignore_case, &re, err, errcap) != 0) return -1;
    }
    RegexExec ex;
    memset(&ex, 0, sizeof(ex));
    PcBuf out, lineout;
    pc_buf_init(&out);
    pc_buf_init(&lineout);
    int matches = 0, lines_changed = 0;
    int rc = 0;
    size_t pos = 0;
    while (pos < in_len) {
        const char *nl = (const char *)memchr(in + pos, '\n', in_len - pos);
        size_t content_end = nl ? (size_t)(nl - in) : in_len;
        size_t next_pos = nl ? content_end + 1 : in_len;
        int crlf = content_end > pos && in[content_end - 1] == '\r';
        size_t content_len = content_end - pos - (crlf ? 1u : 0u);
        int line_matches = 0;
        if (transform_line(opt, re, &ex, in + pos, content_len, &lineout, &line_matches,
                           err, errcap) != 0) {
            rc = -1;
            break;
        }
        matches += line_matches;
        if (lineout.len != content_len ||
            (content_len && memcmp(lineout.s ? lineout.s : "", in + pos, content_len) != 0))
            lines_changed++;
        if (lineout.len) {
            if (pc_buf_append(&out, lineout.s, lineout.len) != 0) {
                set_err(err, errcap, "out of memory");
                rc = -1;
                break;
            }
        }
        if (nl) {
            int use_crlf;
            if (opt->eol == SED_EOL_KEEP) use_crlf = crlf;
            else use_crlf = opt->eol == SED_EOL_CRLF;
            if (pc_buf_append(&out, use_crlf ? "\r\n" : "\n", use_crlf ? 2u : 1u) != 0) {
                set_err(err, errcap, "out of memory");
                rc = -1;
                break;
            }
        }
        pos = next_pos;
    }
    if (rc == 0) {
        size_t got = 0;
        char *data = pc_buf_take(&out, &got);
        if (!data && got == 0) {
            data = (char *)malloc(1);
            if (data) data[0] = '\0';
        }
        if (!data) {
            set_err(err, errcap, "out of memory");
            rc = -1;
        } else {
            res->out = data;
            res->out_len = got;
            res->matches = matches;
            res->lines_changed = lines_changed;
            res->changed = (got != in_len) || (in_len > 0 && memcmp(data, in, in_len) != 0);
        }
    }
    pc_buf_free(&out);
    pc_buf_free(&lineout);
    regex_exec_free(&ex);
    if (re) regex_free(re);
    return rc;
}

int sed_rename_target(const char *path, const SedOptions *opt, char *newpath, size_t cap,
                      int *changed, char *err, size_t errcap)
{
    if (changed) *changed = 0;
    if (!path || !path[0]) { set_err(err, errcap, "no file name"); return -1; }
    if (!newpath || cap == 0) { set_err(err, errcap, "no output buffer"); return -1; }
    if (!opt) { set_err(err, errcap, "no options"); return -1; }
    if (!opt->pattern[0]) { set_err(err, errcap, "pattern is empty"); return -1; }
    const char *slash = strrchr(path, '/');
    const char *bs = strrchr(path, '\\');
    if (bs && (!slash || bs > slash)) slash = bs;
    const char *base = slash ? slash + 1 : path;
    if (!base[0]) { set_err(err, errcap, "file path has no basename"); return -1; }
    SedRegex *re = NULL;
    if (opt->regex) {
        if (regex_compile(opt->pattern, opt->ignore_case, &re, err, errcap) != 0) return -1;
    }
    RegexExec ex;
    memset(&ex, 0, sizeof(ex));
    PcBuf out;
    pc_buf_init(&out);
    int matches = 0;
    int rc = transform_line(opt, re, &ex, base, strlen(base), &out, &matches, err, errcap);
    if (rc != 0) {
        pc_buf_free(&out);
        regex_exec_free(&ex);
        if (re) regex_free(re);
        return -1;
    }
    size_t nlen = out.len;
    const char *name = out.s ? out.s : "";
    if (nlen == 0) { set_err(err, errcap, "renamed file name would be empty"); rc = -1; }
    else if ((nlen == 1 && name[0] == '.') || (nlen == 2 && name[0] == '.' && name[1] == '.')) {
        set_err(err, errcap, "renamed file name would be '.' or '..'");
        rc = -1;
    }
    for (size_t i = 0; i < nlen && rc == 0; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c == '/' || c == '\\') { set_err(err, errcap, "renamed file name contains a path separator"); rc = -1; }
        else if (c < 0x20 || c == 0x7f) { set_err(err, errcap, "renamed file name contains a control character"); rc = -1; }
    }
    if (rc == 0) {
        if (slash) {
            size_t dl = (size_t)(slash - path);
            if (dl == 0) {
                int n = snprintf(newpath, cap, "%c%.*s", *slash, (int)nlen, name);
                if (n < 0 || (size_t)n >= cap) { set_err(err, errcap, "renamed path is too long"); rc = -1; }
            } else {
                int n = snprintf(newpath, cap, "%.*s%c%.*s", (int)dl, path, *slash, (int)nlen, name);
                if (n < 0 || (size_t)n >= cap) { set_err(err, errcap, "renamed path is too long"); rc = -1; }
            }
        } else {
            int n = snprintf(newpath, cap, "%.*s", (int)(nlen > cap - 1 ? cap - 1 : nlen), name);
            if (n < 0 || (size_t)n >= cap) { set_err(err, errcap, "renamed path is too long"); rc = -1; }
        }
        if (rc == 0 && changed) *changed = strcmp(newpath, path) != 0;
    }
    pc_buf_free(&out);
    regex_exec_free(&ex);
    if (re) regex_free(re);
    return rc;
}
