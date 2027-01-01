/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_awk.c - prettybox v2 awk: a practical AWK-subset interpreter written from
 * scratch. Supports BEGIN/END and pattern/action rules, fields, variables,
 * arrays, arithmetic/string/regex expressions, control flow and common builtin
 * functions. Regex matching reuses searchpretty's original engine. */
#include "pb.h"
#include "pc.h"
#include "search.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define AWK_ERR 320

typedef struct {
    double num;
    char *str;               /* non-NULL means string value (owned) */
} Value;

typedef struct ArrEntry {
    char *key;
    Value val;
    struct ArrEntry *next;
} ArrEntry;

typedef struct Array {
    ArrEntry *head;
} Array;

typedef struct Var {
    char *name;
    int is_array;
    Value val;
    Array arr;
    struct Var *next;
} Var;

typedef struct {
    Var *vars;
    /* fields[0] is $0, fields[1..nf] are $1..$NF */
    Value *fields;
    int fields_cap;
    int nf;
    int exit_code;
    int exiting;
    int rng_started_dummy;
    char err[AWK_ERR];
} Interp;

static void awk_err(Interp *it, const char *fmt, const char *a)
{
    if (!it->err[0]) {
        if (a) snprintf(it->err, sizeof(it->err), fmt, a);
        else snprintf(it->err, sizeof(it->err), "%s", fmt);
    }
}

static void val_free(Value *v)
{
    if (v->str) free(v->str);
    v->str = NULL;
}

static Value val_num(double d)
{
    Value v;
    v.num = d;
    v.str = NULL;
    return v;
}

static Value val_str(const char *s)
{
    Value v;
    v.num = 0;
    v.str = pb_xstrdup(s ? s : "");
    return v;
}

static Value val_copy(const Value *v)
{
    if (v->str) return val_str(v->str);
    return val_num(v->num);
}

static int str_is_numeric(const char *s)
{
    if (!s) return 0;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\f' || *s == '\v') s++;
    if (!*s) return 0;
    char *end = NULL;
    errno = 0;
    (void)strtod(s, &end);
    if (end == s) return 0;
    while (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r' || *end == '\f' || *end == '\v') end++;
    return *end == '\0';
}

static double val_numof(const Value *v)
{
    if (v->str) return strtod(v->str, NULL);
    return v->num;
}

static const char *val_tostr(const Value *v, char *buf, size_t cap)
{
    if (v->str) return v->str;
    /* AWK prints exact integers exactly (up to the double integer range);
     * other values use the default OFMT/CONVFMT precision %.6g. */
    if (v->num == (double)(long long)v->num && fabs(v->num) < 9007199254740992.0)
        snprintf(buf, cap, "%lld", (long long)v->num);
    else
        snprintf(buf, cap, "%.6g", v->num);
    return buf;
}

static int val_truth(const Value *v)
{
    if (v->str) {
        if (str_is_numeric(v->str)) return strtod(v->str, NULL) != 0.0;
        return v->str[0] != '\0';
    }
    return v->num != 0.0;
}

static int val_compare(const Value *a, const Value *b)
{
    int anum = !a->str || str_is_numeric(a->str);
    int bnum = !b->str || str_is_numeric(b->str);
    if (anum && bnum) {
        double x = val_numof(a), y = val_numof(b);
        return x < y ? -1 : x > y ? 1 : 0;
    }
    char ab[64], bb[64];
    const char *as = val_tostr(a, ab, sizeof(ab));
    const char *bs = val_tostr(b, bb, sizeof(bb));
    int c = strcmp(as, bs);
    return c < 0 ? -1 : c > 0 ? 1 : 0;
}

/* ---------------- lexer ---------------- */
enum {
    T_EOF = 0, T_NEWLINE, T_SEMI, T_NUM, T_STR, T_REGEX, T_IDENT,
    T_LPAREN, T_RPAREN, T_LBRACE, T_RBRACE, T_LBRACKET, T_RBRACKET, T_COMMA,
    T_DOLLAR, T_QUESTION, T_COLON, T_PLUS, T_MINUS, T_STAR, T_SLASH, T_PERCENT,
    T_CARET, T_ASSIGN, T_PLUSEQ, T_MINUSEQ, T_MULEQ, T_DIVEQ, T_MODEQ, T_POWEQ,
    T_EQ, T_NE, T_LT, T_LE, T_GT, T_GE, T_AND, T_OR, T_NOT, T_MATCH, T_NMATCH,
    T_INC, T_DEC, T_BEGIN, T_END, T_IF, T_ELSE, T_WHILE, T_FOR, T_IN, T_BREAK,
    T_CONTINUE, T_NEXT, T_EXIT, T_DELETE, T_PRINT, T_PRINTF
};

typedef struct {
    int type;
    double num;
    char *str;
} Token;

typedef struct {
    const char *src;
    size_t pos;
    int prev;
    char err[256];
} Lexer;

static void tok_free(Token *t)
{
    free(t->str);
    t->str = NULL;
}

static int lex_err(Lexer *lx, const char *msg)
{
    if (!lx->err[0]) snprintf(lx->err, sizeof(lx->err), "%s", msg);
    return -1;
}

static int lex_can_end(int tt)
{
    return tt == T_NUM || tt == T_STR || tt == T_IDENT || tt == T_RPAREN ||
           tt == T_RBRACKET || tt == T_INC || tt == T_DEC || tt == T_REGEX;
}

static int lex_keyword(const char *s)
{
    if (!strcmp(s, "BEGIN")) return T_BEGIN;
    if (!strcmp(s, "END")) return T_END;
    if (!strcmp(s, "if")) return T_IF;
    if (!strcmp(s, "else")) return T_ELSE;
    if (!strcmp(s, "while")) return T_WHILE;
    if (!strcmp(s, "for")) return T_FOR;
    if (!strcmp(s, "in")) return T_IN;
    if (!strcmp(s, "break")) return T_BREAK;
    if (!strcmp(s, "continue")) return T_CONTINUE;
    if (!strcmp(s, "next")) return T_NEXT;
    if (!strcmp(s, "exit")) return T_EXIT;
    if (!strcmp(s, "delete")) return T_DELETE;
    if (!strcmp(s, "print")) return T_PRINT;
    if (!strcmp(s, "printf")) return T_PRINTF;
    return 0;
}

static int lex_string(Lexer *lx, char **out)
{
    size_t cap = 64, len = 0;
    char *b = (char *)malloc(cap);
    if (!b) return lex_err(lx, "out of memory");
    const char *p = lx->src + lx->pos;
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\') {
            char n = *p++;
            if (!n) { free(b); return lex_err(lx, "unterminated string escape"); }
            if (n == 'n') c = '\n';
            else if (n == 't') c = '\t';
            else if (n == 'r') c = '\r';
            else if (n == 'b') c = '\b';
            else if (n == 'f') c = '\f';
            else if (n == 'v') c = '\v';
            else if (n == 'a') c = '\a';
            else if (n == '\\') c = '\\';
            else if (n == '"') c = '"';
            else if (n == '/') c = '/';
            else if (n >= '0' && n <= '7') {
                int v = n - '0';
                for (int k = 0; k < 2 && *p >= '0' && *p <= '7'; k++) v = v * 8 + (*p++ - '0');
                c = (char)v;
            } else c = n;
        }
        if (len + 2 > cap) {
            cap *= 2;
            char *nb = (char *)realloc(b, cap);
            if (!nb) { free(b); return lex_err(lx, "out of memory"); }
            b = nb;
        }
        b[len++] = c;
    }
    if (*p != '"') { free(b); return lex_err(lx, "unterminated string"); }
    p++;
    b[len] = '\0';
    *out = b;
    lx->pos = (size_t)(p - lx->src);
    return 0;
}

static int lex_next(Lexer *lx, Token *t)
{
    memset(t, 0, sizeof(*t));
    const char *s = lx->src;
    for (;;) {
        while (s[lx->pos] == ' ' || s[lx->pos] == '\t' || s[lx->pos] == '\r') lx->pos++;
        if (s[lx->pos] == '\\' && s[lx->pos + 1] == '\n') { lx->pos += 2; continue; }
        if (s[lx->pos] == '\\' && s[lx->pos + 1] == '\r' && s[lx->pos + 2] == '\n') { lx->pos += 3; continue; }
        break;
    }
    char c = s[lx->pos];
    if (!c) { t->type = T_EOF; lx->prev = T_EOF; return 0; }
    if (c == '#') {
        while (s[lx->pos] && s[lx->pos] != '\n') lx->pos++;
        return lex_next(lx, t);
    }
    if (c == '\n') { lx->pos++; t->type = T_NEWLINE; lx->prev = T_NEWLINE; return 0; }
    if (c == ';') { lx->pos++; t->type = T_SEMI; lx->prev = T_SEMI; return 0; }
    if (isdigit((unsigned char)c) || (c == '.' && isdigit((unsigned char)s[lx->pos + 1]))) {
        char *end = NULL;
        double d = strtod(s + lx->pos, &end);
        if (!end || end == s + lx->pos) return lex_err(lx, "bad number");
        t->type = T_NUM;
        t->num = d;
        lx->pos = (size_t)(end - s);
        lx->prev = T_NUM;
        return 0;
    }
    if (c == '"') {
        lx->pos++;
        t->type = T_STR;
        if (lex_string(lx, &t->str) != 0) return -1;
        lx->prev = T_STR;
        return 0;
    }
    if (isalpha((unsigned char)c) || c == '_') {
        size_t start = lx->pos;
        while (isalnum((unsigned char)s[lx->pos]) || s[lx->pos] == '_') lx->pos++;
        size_t n = lx->pos - start;
        char *word = (char *)malloc(n + 1);
        if (!word) return lex_err(lx, "out of memory");
        memcpy(word, s + start, n);
        word[n] = '\0';
        int kw = lex_keyword(word);
        if (kw) { t->type = kw; free(word); }
        else { t->type = T_IDENT; t->str = word; }
        lx->prev = t->type;
        return 0;
    }
    if (c == '/' && !lex_can_end(lx->prev)) {
        size_t p = lx->pos + 1;
        size_t cap = 64, len = 0;
        char *b = (char *)malloc(cap);
        if (!b) return lex_err(lx, "out of memory");
        while (s[p] && s[p] != '/') {
            char x = s[p++];
            if (x == '\\') {
                if (!s[p]) { free(b); return lex_err(lx, "unterminated regex"); }
                char n = s[p++];
                if (n == '/') x = '/';
                else {
                    if (len + 3 > cap) { cap *= 2; b = (char *)realloc(b, cap); if (!b) return lex_err(lx, "out of memory"); }
                    b[len++] = '\\';
                    b[len++] = n;
                    continue;
                }
            }
            if (len + 2 > cap) { cap *= 2; char *nb = (char *)realloc(b, cap); if (!nb) { free(b); return lex_err(lx, "out of memory"); } b = nb; }
            b[len++] = x;
        }
        if (s[p] != '/') { free(b); return lex_err(lx, "unterminated regex"); }
        p++;
        b[len] = '\0';
        t->type = T_REGEX;
        t->str = b;
        lx->pos = p;
        lx->prev = T_REGEX;
        return 0;
    }
    /* multi-character operators */
    char n = s[lx->pos + 1];
    int type = 0, adv = 1;
    if (c == '+') { if (n == '+') { type = T_INC; adv = 2; } else if (n == '=') { type = T_PLUSEQ; adv = 2; } else type = T_PLUS; }
    else if (c == '-') { if (n == '-') { type = T_DEC; adv = 2; } else if (n == '=') { type = T_MINUSEQ; adv = 2; } else type = T_MINUS; }
    else if (c == '*') { if (n == '=') { type = T_MULEQ; adv = 2; } else type = T_STAR; }
    else if (c == '/') { if (n == '=') { type = T_DIVEQ; adv = 2; } else type = T_SLASH; }
    else if (c == '%') { if (n == '=') { type = T_MODEQ; adv = 2; } else type = T_PERCENT; }
    else if (c == '^') { if (n == '=') { type = T_POWEQ; adv = 2; } else type = T_CARET; }
    else if (c == '=') { if (n == '=') { type = T_EQ; adv = 2; } else type = T_ASSIGN; }
    else if (c == '!') { if (n == '=') { type = T_NE; adv = 2; } else if (n == '~') { type = T_NMATCH; adv = 2; } else type = T_NOT; }
    else if (c == '<') { if (n == '=') { type = T_LE; adv = 2; } else type = T_LT; }
    else if (c == '>') { if (n == '=') { type = T_GE; adv = 2; } else type = T_GT; }
    else if (c == '&') { if (n == '&') { type = T_AND; adv = 2; } }
    else if (c == '|') { if (n == '|') { type = T_OR; adv = 2; } }
    else if (c == '~') { type = T_MATCH; }
    else if (c == '(') type = T_LPAREN;
    else if (c == ')') type = T_RPAREN;
    else if (c == '{') type = T_LBRACE;
    else if (c == '}') type = T_RBRACE;
    else if (c == '[') type = T_LBRACKET;
    else if (c == ']') type = T_RBRACKET;
    else if (c == ',') type = T_COMMA;
    else if (c == '$') type = T_DOLLAR;
    else if (c == '?') type = T_QUESTION;
    else if (c == ':') type = T_COLON;
    else {
        char msg[64];
        snprintf(msg, sizeof(msg), "unexpected character '%c'", c);
        return lex_err(lx, msg);
    }
    if (!type) return lex_err(lx, "unexpected operator");
    lx->pos += (size_t)adv;
    t->type = type;
    lx->prev = type;
    return 0;
}

/* ---------------- AST ---------------- */
 enum {
    E_NUM, E_STR, E_REGEX, E_VAR, E_FIELD, E_ARRAY, E_ASSIGN, E_BIN,
    E_UNARY, E_CONCAT, E_COND, E_MATCH, E_INCDEC, E_IN, E_CALL
};
enum {
    S_BLOCK, S_EXPR, S_PRINT, S_PRINTF, S_IF, S_WHILE, S_FOR, S_FORIN,
    S_BREAK, S_CONTINUE, S_NEXT, S_EXIT, S_DELETE, S_NOP
};

typedef struct Expr Expr;
typedef struct Stmt Stmt;
typedef struct Rule Rule;
typedef struct Program Program;
struct Expr {
    int kind;
    int op;
    double num;
    char *str;
    char *name;
    Expr *a, *b, *c;
    Expr **args;
    int nargs;
    SeRegex *re;
};
struct Stmt {
    int kind;
    Expr *e1, *e2, *e3;
    Stmt *s1, *s2;
    Stmt **list;
    int nlist, cap;
    Expr **args;
    int nargs;
    char *name;
};
struct Rule {
    Expr *pat, *pat2;
    Stmt *action;
    int in_range;
};
struct Program {
    Stmt *begin, *end;
    Rule *rules;
    int nrules, cap;
    Interp *interp;
};

static void *xzalloc(size_t n)
{
    void *p = calloc(1, n ? n : 1);
    if (!p) { fprintf(stderr, "awk: out of memory\n"); exit(1); }
    return p;
}

static Expr *expr_new(int kind)
{
    Expr *e = (Expr *)xzalloc(sizeof(Expr));
    e->kind = kind;
    return e;
}

static Stmt *stmt_new(int kind)
{
    Stmt *s = (Stmt *)xzalloc(sizeof(Stmt));
    s->kind = kind;
    return s;
}

static void expr_free(Expr *e)
{
    if (!e) return;
    if (e->re) { se_regex_free(e->re); e->re = NULL; }
    free(e->str);
    free(e->name);
    expr_free(e->a);
    expr_free(e->b);
    expr_free(e->c);
    for (int i = 0; i < e->nargs; i++) expr_free(e->args[i]);
    free(e->args);
    free(e);
}

static void stmt_free(Stmt *s)
{
    if (!s) return;
    expr_free(s->e1);
    expr_free(s->e2);
    expr_free(s->e3);
    stmt_free(s->s1);
    stmt_free(s->s2);
    for (int i = 0; i < s->nlist; i++) stmt_free(s->list[i]);
    free(s->list);
    for (int i = 0; i < s->nargs; i++) expr_free(s->args[i]);
    free(s->args);
    free(s->name);
    free(s);
}

static void stmt_list_add(Stmt *b, Stmt *s)
{
    if (b->nlist == b->cap) {
        int nc = b->cap ? b->cap * 2 : 8;
        Stmt **nl = (Stmt **)realloc(b->list, sizeof(Stmt *) * (size_t)nc);
        if (!nl) { fprintf(stderr, "awk: out of memory\n"); exit(1); }
        b->list = nl;
        b->cap = nc;
    }
    b->list[b->nlist++] = s;
}

static void expr_args_add(Expr *e, Expr *arg)
{
    Expr **na = (Expr **)realloc(e->args, sizeof(Expr *) * (size_t)(e->nargs + 1));
    if (!na) { fprintf(stderr, "awk: out of memory\n"); exit(1); }
    e->args = na;
    e->args[e->nargs++] = arg;
}

static void stmt_args_add(Stmt *s, Expr *arg)
{
    Expr **na = (Expr **)realloc(s->args, sizeof(Expr *) * (size_t)(s->nargs + 1));
    if (!na) { fprintf(stderr, "awk: out of memory\n"); exit(1); }
    s->args = na;
    s->args[s->nargs++] = arg;
}

static void program_free(Program *pr)
{
    if (!pr) return;
    stmt_free(pr->begin);
    stmt_free(pr->end);
    for (int i = 0; i < pr->nrules; i++) {
        expr_free(pr->rules[i].pat);
        expr_free(pr->rules[i].pat2);
        stmt_free(pr->rules[i].action);
    }
    free(pr->rules);
    free(pr);
}

/* ---------------- parser ---------------- */
typedef struct {
    Lexer lx;
    Token tok;
    int failed;
    char err[256];
    Program *prog;
} Parser;

static void perr(Parser *p, const char *msg)
{
    if (!p->failed) {
        p->failed = 1;
        snprintf(p->err, sizeof(p->err), "%s", msg);
    }
}

static void advance(Parser *p)
{
    if (p->failed) return;
    tok_free(&p->tok);
    if (lex_next(&p->lx, &p->tok) != 0) {
        p->failed = 1;
        snprintf(p->err, sizeof(p->err), "%s", p->lx.err[0] ? p->lx.err : "lex error");
    }
}

static int peek_type(Parser *p)
{
    Lexer saved = p->lx;
    Token t;
    int ty = T_EOF;
    if (lex_next(&p->lx, &t) == 0) { ty = t.type; tok_free(&t); }
    p->lx = saved;
    return ty;
}

static int expect(Parser *p, int tt, const char *what)
{
    if (p->tok.type != tt) {
        char msg[160];
        snprintf(msg, sizeof(msg), "expected %s", what);
        perr(p, msg);
        return 0;
    }
    advance(p);
    return 1;
}

static void skip_nl(Parser *p) { while (p->tok.type == T_NEWLINE) advance(p); }
static void skip_seps(Parser *p) { while (p->tok.type == T_NEWLINE || p->tok.type == T_SEMI) advance(p); }

static Expr *parse_expr(Parser *p);
static Stmt *parse_stmt(Parser *p);
static Stmt *parse_block(Parser *p);

static void add_compiled_regex(Parser *p, Expr *e, const char *pat)
{
    char err[256] = "";
    e->re = se_regex_compile(pat, 0, err, sizeof(err));
    if (!e->re) {
        char msg[256];
        snprintf(msg, sizeof(msg), "bad regex: %.200s", err);
        perr(p, msg);
    }
}

static Expr *parse_primary(Parser *p)
{
    if (p->failed) return NULL;
    if (p->tok.type == T_NUM) {
        Expr *e = expr_new(E_NUM);
        e->num = p->tok.num;
        advance(p);
        return e;
    }
    if (p->tok.type == T_STR) {
        Expr *e = expr_new(E_STR);
        e->str = pb_xstrdup(p->tok.str ? p->tok.str : "");
        advance(p);
        return e;
    }
    if (p->tok.type == T_REGEX) {
        Expr *e = expr_new(E_REGEX);
        e->str = pb_xstrdup(p->tok.str ? p->tok.str : "");
        add_compiled_regex(p, e, e->str);
        advance(p);
        return e;
    }
    if (p->tok.type == T_DOLLAR) {
        advance(p);
        Expr *e = expr_new(E_FIELD);
        e->a = parse_primary(p);
        if (!e->a) { expr_free(e); return NULL; }
        return e;
    }
    if (p->tok.type == T_LPAREN) {
        advance(p);
        Expr *e = parse_expr(p);
        if (!e) return NULL;
        if (!expect(p, T_RPAREN, "')'")) { expr_free(e); return NULL; }
        return e;
    }
    if (p->tok.type == T_IDENT) {
        char *name = pb_xstrdup(p->tok.str ? p->tok.str : "");
        int next = peek_type(p);
        advance(p);
        if (next == T_LPAREN) {
            advance(p);
            Expr *e = expr_new(E_CALL);
            e->name = name;
            if (p->tok.type != T_RPAREN) {
                for (;;) {
                    Expr *arg = parse_expr(p);
                    if (!arg) { expr_free(e); return NULL; }
                    expr_args_add(e, arg);
                    if (p->tok.type == T_COMMA) { advance(p); continue; }
                    break;
                }
            }
            if (!expect(p, T_RPAREN, "')' after arguments")) { expr_free(e); return NULL; }
            return e;
        }
        if (next == T_LBRACKET) {
            advance(p);
            Expr *e = expr_new(E_ARRAY);
            e->name = name;
            e->a = parse_expr(p);
            if (!e->a) { expr_free(e); return NULL; }
            if (!expect(p, T_RBRACKET, "']'")) { expr_free(e); return NULL; }
            return e;
        }
        Expr *e = expr_new(E_VAR);
        e->name = name;
        return e;
    }
    perr(p, "expected expression");
    return NULL;
}

static Expr *parse_postfix(Parser *p)
{
    Expr *e = parse_primary(p);
    if (!e || p->failed) return e;
    if (p->tok.type == T_INC || p->tok.type == T_DEC) {
        int op = p->tok.type == T_INC ? 1 : -1;
        Expr *n = expr_new(E_INCDEC);
        n->a = e;
        n->op = op;
        n->num = 0; /* postfix */
        advance(p);
        return n;
    }
    return e;
}

static Expr *parse_power(Parser *p);

static Expr *parse_unary(Parser *p)
{
    if (p->tok.type == T_NOT || p->tok.type == T_MINUS || p->tok.type == T_PLUS) {
        int op = p->tok.type;
        advance(p);
        Expr *a = parse_unary(p);
        if (!a) return NULL;
        Expr *e = expr_new(E_UNARY);
        e->op = op;
        e->a = a;
        return e;
    }
    if (p->tok.type == T_INC || p->tok.type == T_DEC) {
        int op = p->tok.type == T_INC ? 1 : -1;
        advance(p);
        Expr *a = parse_unary(p);
        if (!a) return NULL;
        Expr *e = expr_new(E_INCDEC);
        e->a = a;
        e->op = op;
        e->num = 1; /* prefix */
        return e;
    }
    return parse_postfix(p);
}

static Expr *parse_power(Parser *p)
{
    Expr *left = parse_unary(p);
    if (!left) return NULL;
    if (p->tok.type == T_CARET) {
        advance(p);
        Expr *right = parse_power(p);
        if (!right) { expr_free(left); return NULL; }
        Expr *e = expr_new(E_BIN);
        e->op = T_CARET;
        e->a = left;
        e->b = right;
        return e;
    }
    return left;
}

static Expr *parse_mul(Parser *p)
{
    Expr *left = parse_power(p);
    while (left && !p->failed && (p->tok.type == T_STAR || p->tok.type == T_SLASH || p->tok.type == T_PERCENT)) {
        int op = p->tok.type;
        advance(p);
        Expr *right = parse_power(p);
        if (!right) { expr_free(left); return NULL; }
        Expr *e = expr_new(E_BIN);
        e->op = op; e->a = left; e->b = right;
        left = e;
    }
    return left;
}

static Expr *parse_add(Parser *p)
{
    Expr *left = parse_mul(p);
    while (left && !p->failed && (p->tok.type == T_PLUS || p->tok.type == T_MINUS)) {
        int op = p->tok.type;
        advance(p);
        Expr *right = parse_mul(p);
        if (!right) { expr_free(left); return NULL; }
        Expr *e = expr_new(E_BIN);
        e->op = op; e->a = left; e->b = right;
        left = e;
    }
    return left;
}

static int starts_expr(int tt)
{
    return tt == T_NUM || tt == T_STR || tt == T_IDENT || tt == T_LPAREN ||
           tt == T_DOLLAR || tt == T_NOT || tt == T_PLUS || tt == T_MINUS ||
           tt == T_INC || tt == T_DEC || tt == T_REGEX;
}

static Expr *parse_concat(Parser *p)
{
    Expr *left = parse_add(p);
    while (left && !p->failed && starts_expr(p->tok.type)) {
        Expr *right = parse_add(p);
        if (!right) { expr_free(left); return NULL; }
        Expr *e = expr_new(E_CONCAT);
        e->a = left; e->b = right;
        left = e;
    }
    return left;
}

static Expr *parse_compare(Parser *p)
{
    Expr *left = parse_concat(p);
    if (!left) return NULL;
    int tt = p->tok.type;
    if (tt == T_LT || tt == T_LE || tt == T_GT || tt == T_GE || tt == T_EQ || tt == T_NE ||
        tt == T_MATCH || tt == T_NMATCH || tt == T_IN) {
        if (tt == T_IN) {
            advance(p);
            if (p->tok.type != T_IDENT) { perr(p, "expected array name after in"); expr_free(left); return NULL; }
            Expr *e = expr_new(E_IN);
            e->a = left;
            e->name = pb_xstrdup(p->tok.str ? p->tok.str : "");
            advance(p);
            return e;
        }
        advance(p);
        Expr *right = parse_concat(p);
        if (!right) { expr_free(left); return NULL; }
        Expr *e = expr_new(tt == T_MATCH || tt == T_NMATCH ? E_MATCH : E_BIN);
        e->op = tt; e->a = left; e->b = right;
        return e;
    }
    return left;
}

static Expr *parse_and(Parser *p)
{
    Expr *left = parse_compare(p);
    while (left && p->tok.type == T_AND) {
        advance(p);
        Expr *right = parse_compare(p);
        if (!right) { expr_free(left); return NULL; }
        Expr *e = expr_new(E_BIN); e->op = T_AND; e->a = left; e->b = right; left = e;
    }
    return left;
}

static Expr *parse_or(Parser *p)
{
    Expr *left = parse_and(p);
    while (left && p->tok.type == T_OR) {
        advance(p);
        Expr *right = parse_and(p);
        if (!right) { expr_free(left); return NULL; }
        Expr *e = expr_new(E_BIN); e->op = T_OR; e->a = left; e->b = right; left = e;
    }
    return left;
}

static Expr *parse_cond(Parser *p)
{
    Expr *c = parse_or(p);
    if (c && p->tok.type == T_QUESTION) {
        advance(p);
        Expr *a = parse_expr(p);
        if (!a) { expr_free(c); return NULL; }
        if (!expect(p, T_COLON, "':' in conditional")) { expr_free(c); expr_free(a); return NULL; }
        Expr *b = parse_expr(p);
        if (!b) { expr_free(c); expr_free(a); return NULL; }
        Expr *e = expr_new(E_COND);
        e->a = c; e->b = a; e->c = b;
        return e;
    }
    return c;
}

static int is_assign_op(int tt)
{
    return tt == T_ASSIGN || tt == T_PLUSEQ || tt == T_MINUSEQ || tt == T_MULEQ ||
           tt == T_DIVEQ || tt == T_MODEQ || tt == T_POWEQ;
}

static Expr *parse_expr(Parser *p)
{
    Expr *left = parse_cond(p);
    if (!left) return NULL;
    if (is_assign_op(p->tok.type)) {
        if (left->kind != E_VAR && left->kind != E_ARRAY && left->kind != E_FIELD) {
            perr(p, "assignment target is not an lvalue");
            expr_free(left);
            return NULL;
        }
        int op = p->tok.type;
        advance(p);
        Expr *right = parse_expr(p);
        if (!right) { expr_free(left); return NULL; }
        Expr *e = expr_new(E_ASSIGN);
        e->op = op; e->a = left; e->b = right;
        return e;
    }
    return left;
}

static Stmt *parse_block(Parser *p)
{
    if (!expect(p, T_LBRACE, "'{'")) return NULL;
    Stmt *b = stmt_new(S_BLOCK);
    for (;;) {
        skip_seps(p);
        if (p->failed) { stmt_free(b); return NULL; }
        if (p->tok.type == T_RBRACE) { advance(p); return b; }
        if (p->tok.type == T_EOF) { perr(p, "unterminated block"); stmt_free(b); return NULL; }
        Stmt *s = parse_stmt(p);
        if (!s) { stmt_free(b); return NULL; }
        stmt_list_add(b, s);
        if (p->tok.type == T_SEMI || p->tok.type == T_NEWLINE) advance(p);
    }
}

static void skip_ws_nl(Parser *p) { while (p->tok.type == T_NEWLINE) advance(p); }

static Stmt *parse_stmt(Parser *p)
{
    if (p->failed) return NULL;
    if (p->tok.type == T_LBRACE) return parse_block(p);
    if (p->tok.type == T_PRINT || p->tok.type == T_PRINTF) {
        int is_printf = p->tok.type == T_PRINTF;
        advance(p);
        Stmt *s = stmt_new(is_printf ? S_PRINTF : S_PRINT);
        int tt = p->tok.type;
        if (tt != T_SEMI && tt != T_NEWLINE && tt != T_RBRACE && tt != T_EOF) {
            for (;;) {
                Expr *a = parse_expr(p);
                if (!a) { stmt_free(s); return NULL; }
                stmt_args_add(s, a);
                if (p->tok.type == T_COMMA) { advance(p); continue; }
                break;
            }
        }
        return s;
    }
    if (p->tok.type == T_IF) {
        advance(p);
        if (!expect(p, T_LPAREN, "'(' after if")) return NULL;
        Expr *cond = parse_expr(p);
        if (!cond) return NULL;
        if (!expect(p, T_RPAREN, "')' after if condition")) { expr_free(cond); return NULL; }
        skip_ws_nl(p);
        Stmt *s1 = parse_stmt(p);
        if (!s1) { expr_free(cond); return NULL; }
        Stmt *s = stmt_new(S_IF);
        s->e1 = cond; s->s1 = s1;
        skip_nl(p);
        if (p->tok.type == T_SEMI && peek_type(p) == T_ELSE) advance(p);
        skip_nl(p);
        if (p->tok.type == T_ELSE) {
            advance(p);
            skip_ws_nl(p);
            Stmt *s2 = parse_stmt(p);
            if (!s2) { stmt_free(s); return NULL; }
            s->s2 = s2;
        }
        return s;
    }
    if (p->tok.type == T_WHILE) {
        advance(p);
        if (!expect(p, T_LPAREN, "'(' after while")) return NULL;
        Expr *cond = parse_expr(p);
        if (!cond) return NULL;
        if (!expect(p, T_RPAREN, "')' after while condition")) { expr_free(cond); return NULL; }
        skip_ws_nl(p);
        Stmt *body = parse_stmt(p);
        if (!body) { expr_free(cond); return NULL; }
        Stmt *s = stmt_new(S_WHILE);
        s->e1 = cond; s->s1 = body;
        return s;
    }
    if (p->tok.type == T_FOR) {
        advance(p);
        if (!expect(p, T_LPAREN, "'(' after for")) return NULL;
        if (p->tok.type == T_IDENT && peek_type(p) == T_IN) {
            char *keyname = pb_xstrdup(p->tok.str ? p->tok.str : "");
            advance(p); /* ident */
            advance(p); /* in */
            if (p->tok.type != T_IDENT) { perr(p, "expected array name after in"); free(keyname); return NULL; }
            Expr *arr = expr_new(E_VAR);
            arr->name = pb_xstrdup(p->tok.str ? p->tok.str : "");
            advance(p);
            if (!expect(p, T_RPAREN, "')' after for-in")) { free(keyname); expr_free(arr); return NULL; }
            skip_ws_nl(p);
            Stmt *body = parse_stmt(p);
            if (!body) { free(keyname); expr_free(arr); return NULL; }
            Stmt *s = stmt_new(S_FORIN);
            s->name = keyname; s->e1 = arr; s->s1 = body;
            return s;
        }
        Stmt *s = stmt_new(S_FOR);
        if (p->tok.type != T_SEMI) {
            s->e1 = parse_expr(p);
            if (!s->e1) { stmt_free(s); return NULL; }
        }
        if (!expect(p, T_SEMI, "';' in for")) { stmt_free(s); return NULL; }
        if (p->tok.type != T_SEMI) {
            s->e2 = parse_expr(p);
            if (!s->e2) { stmt_free(s); return NULL; }
        }
        if (!expect(p, T_SEMI, "';' in for")) { stmt_free(s); return NULL; }
        if (p->tok.type != T_RPAREN) {
            s->e3 = parse_expr(p);
            if (!s->e3) { stmt_free(s); return NULL; }
        }
        if (!expect(p, T_RPAREN, "')' in for")) { stmt_free(s); return NULL; }
        skip_ws_nl(p);
        s->s1 = parse_stmt(p);
        if (!s->s1) { stmt_free(s); return NULL; }
        return s;
    }
    if (p->tok.type == T_BREAK || p->tok.type == T_CONTINUE || p->tok.type == T_NEXT) {
        int kind = p->tok.type == T_BREAK ? S_BREAK : p->tok.type == T_CONTINUE ? S_CONTINUE : S_NEXT;
        advance(p);
        return stmt_new(kind);
    }
    if (p->tok.type == T_EXIT) {
        advance(p);
        Stmt *s = stmt_new(S_EXIT);
        int tt = p->tok.type;
        if (tt != T_SEMI && tt != T_NEWLINE && tt != T_RBRACE && tt != T_EOF) {
            s->e1 = parse_expr(p);
            if (!s->e1) { stmt_free(s); return NULL; }
        }
        return s;
    }
    if (p->tok.type == T_DELETE) {
        advance(p);
        if (p->tok.type != T_IDENT) { perr(p, "expected array name after delete"); return NULL; }
        Stmt *s = stmt_new(S_DELETE);
        s->name = pb_xstrdup(p->tok.str ? p->tok.str : "");
        advance(p);
        if (!expect(p, T_LBRACKET, "'[' after array name")) { stmt_free(s); return NULL; }
        s->e1 = parse_expr(p);
        if (!s->e1) { stmt_free(s); return NULL; }
        if (!expect(p, T_RBRACKET, "']' after delete key")) { stmt_free(s); return NULL; }
        return s;
    }
    Expr *e = parse_expr(p);
    if (!e) return NULL;
    Stmt *s = stmt_new(S_EXPR);
    s->e1 = e;
    return s;
}

static Rule *program_add_rule(Program *pr)
{
    if (pr->nrules == pr->cap) {
        int nc = pr->cap ? pr->cap * 2 : 8;
        Rule *nr = (Rule *)realloc(pr->rules, sizeof(Rule) * (size_t)nc);
        if (!nr) { fprintf(stderr, "awk: out of memory\n"); exit(1); }
        pr->rules = nr;
        pr->cap = nc;
    }
    Rule *r = &pr->rules[pr->nrules++];
    memset(r, 0, sizeof(*r));
    return r;
}

static void prog_append_begin(Program *pr, Stmt *block)
{
    if (!pr->begin) pr->begin = stmt_new(S_BLOCK);
    stmt_list_add(pr->begin, block);
}

static void prog_append_end(Program *pr, Stmt *block)
{
    if (!pr->end) pr->end = stmt_new(S_BLOCK);
    stmt_list_add(pr->end, block);
}

static int parse_program(Parser *p)
{
    p->prog = (Program *)xzalloc(sizeof(Program));
    advance(p);
    while (!p->failed) {
        skip_seps(p);
        if (p->tok.type == T_EOF) break;
        if (p->tok.type == T_BEGIN) {
            advance(p);
            Stmt *b = parse_block(p);
            if (!b) return -1;
            prog_append_begin(p->prog, b);
            continue;
        }
        if (p->tok.type == T_END) {
            advance(p);
            Stmt *b = parse_block(p);
            if (!b) return -1;
            prog_append_end(p->prog, b);
            continue;
        }
        Rule *r = program_add_rule(p->prog);
        if (p->tok.type == T_LBRACE) {
            r->action = parse_block(p);
            if (!r->action) return -1;
        } else {
            r->pat = parse_expr(p);
            if (!r->pat) return -1;
            if (p->tok.type == T_COMMA) {
                advance(p);
                r->pat2 = parse_expr(p);
                if (!r->pat2) return -1;
            }
            if (p->tok.type == T_LBRACE) {
                r->action = parse_block(p);
                if (!r->action) return -1;
            }
        }
    }
    return p->failed ? -1 : 0;
}

/* ---------------- interpreter ---------------- */
enum { FC_NORMAL = 0, FC_BREAK, FC_CONTINUE, FC_NEXT, FC_EXIT };

static Var *env_find(Interp *it, const char *name)
{
    for (Var *v = it->vars; v; v = v->next) if (!strcmp(v->name, name)) return v;
    return NULL;
}

static Var *env_get(Interp *it, const char *name)
{
    Var *v = env_find(it, name);
    if (v) return v;
    v = (Var *)xzalloc(sizeof(Var));
    v->name = pb_xstrdup(name);
    v->val = val_str("");
    v->next = it->vars;
    it->vars = v;
    return v;
}

static Var *env_array(Interp *it, const char *name)
{
    Var *v = env_get(it, name);
    if (!v->is_array) {
        /* Converting a scalar to an array is an error in awk; flag and reset. */
        if (v->val.str && v->val.str[0]) awk_err(it, "cannot use scalar %s as an array", name);
        val_free(&v->val);
        v->is_array = 1;
    }
    return v;
}

static ArrEntry *array_find(Array *a, const char *key)
{
    for (ArrEntry *e = a->head; e; e = e->next) if (!strcmp(e->key, key)) return e;
    return NULL;
}

static ArrEntry *array_get(Array *a, const char *key)
{
    ArrEntry *e = array_find(a, key);
    if (e) return e;
    e = (ArrEntry *)xzalloc(sizeof(ArrEntry));
    e->key = pb_xstrdup(key);
    e->val = val_str("");
    e->next = a->head;
    a->head = e;
    return e;
}

static void array_delete(Array *a, const char *key)
{
    ArrEntry **pp = &a->head;
    while (*pp) {
        ArrEntry *e = *pp;
        if (!strcmp(e->key, key)) {
            *pp = e->next;
            val_free(&e->val);
            free(e->key);
            free(e);
            return;
        }
        pp = &e->next;
    }
}

static void array_free(Array *a)
{
    ArrEntry *e = a->head;
    while (e) {
        ArrEntry *n = e->next;
        val_free(&e->val);
        free(e->key);
        free(e);
        e = n;
    }
    a->head = NULL;
}

static Value *field_ptr(Interp *it, int idx)
{
    if (idx < 0) idx = 0;
    if (idx >= it->fields_cap) {
        int nc = it->fields_cap ? it->fields_cap * 2 : 16;
        while (nc <= idx) nc *= 2;
        Value *nf = (Value *)realloc(it->fields, sizeof(Value) * (size_t)nc);
        if (!nf) { fprintf(stderr, "awk: out of memory\n"); exit(1); }
        for (int i = it->fields_cap; i < nc; i++) nf[i] = val_str("");
        it->fields = nf;
        it->fields_cap = nc;
    }
    if (!it->fields[idx].str) it->fields[idx] = val_str("");
    return &it->fields[idx];
}

/* Split text according to FS. Returns array of malloc'd strings and count. */
static int split_text(const char *text, int len, const char *fs, char ***out, int *count, char *err, size_t errcap)
{
    (void)err; (void)errcap;
    char **list = NULL;
    int n = 0;
    if (!fs || !fs[0]) fs = " ";
    if (!strcmp(fs, " ")) {
        int i = 0;
        while (i < len) {
            while (i < len && (text[i] == ' ' || text[i] == '\t' || text[i] == '\n')) i++;
            if (i >= len) break;
            int start = i;
            while (i < len && text[i] != ' ' && text[i] != '\t' && text[i] != '\n') i++;
            char *f = (char *)malloc((size_t)(i - start) + 1);
            if (!f) { for (int k = 0; k < n; k++) free(list[k]); free(list); return -1; }
            memcpy(f, text + start, (size_t)(i - start));
            f[i - start] = '\0';
            char **nl = (char **)realloc(list, sizeof(char *) * (size_t)(n + 1));
            if (!nl) { free(f); for (int k = 0; k < n; k++) free(list[k]); free(list); return -1; }
            list = nl;
            list[n++] = f;
        }
    } else if (fs[1] == '\0') {
        int start = 0;
        for (int i = 0; i <= len; i++) {
            if (i == len || text[i] == fs[0]) {
                int flen = i - start;
                char *f = (char *)malloc((size_t)flen + 1);
                if (!f) { for (int k = 0; k < n; k++) free(list[k]); free(list); return -1; }
                memcpy(f, text + start, (size_t)flen);
                f[flen] = '\0';
                char **nl = (char **)realloc(list, sizeof(char *) * (size_t)(n + 1));
                if (!nl) { free(f); for (int k = 0; k < n; k++) free(list[k]); free(list); return -1; }
                list = nl;
                list[n++] = f;
                start = i + 1;
            }
        }
        if (len == 0) { /* one empty field */ }
    } else {
        char re_err[256] = "";
        SeRegex *re = se_regex_compile(fs, 0, re_err, sizeof(re_err));
        if (!re) return -1;
        int start = 0, pos = 0;
        while (pos <= len) {
            int ms = 0, ml = 0;
            if (pos >= len || !se_regex_search(re, text + pos, len - pos, &ms, &ml)) break;
            int mstart = pos + ms;
            if (mstart >= len) break;
            int flen = mstart - start;
            char *f = (char *)malloc((size_t)flen + 1);
            if (!f) { se_regex_free(re); for (int k = 0; k < n; k++) free(list[k]); free(list); return -1; }
            memcpy(f, text + start, (size_t)flen);
            f[flen] = '\0';
            char **nl = (char **)realloc(list, sizeof(char *) * (size_t)(n + 1));
            if (!nl) { free(f); se_regex_free(re); for (int k = 0; k < n; k++) free(list[k]); free(list); return -1; }
            list = nl;
            list[n++] = f;
            start = mstart + ml;
            pos = start + (ml == 0 ? 1 : 0);
            if (ml == 0) start++;
        }
        int flen = len - start;
        if (flen < 0) flen = 0;
        char *f = (char *)malloc((size_t)flen + 1);
        if (!f) { se_regex_free(re); for (int k = 0; k < n; k++) free(list[k]); free(list); return -1; }
        memcpy(f, text + start, (size_t)flen);
        f[flen] = '\0';
        char **nl = (char **)realloc(list, sizeof(char *) * (size_t)(n + 1));
        if (!nl) { free(f); se_regex_free(re); for (int k = 0; k < n; k++) free(list[k]); free(list); return -1; }
        list = nl;
        list[n++] = f;
        se_regex_free(re);
    }
    *out = list;
    *count = n;
    return 0;
}

static void free_fields(char **list, int n)
{
    for (int i = 0; i < n; i++) free(list[i]);
    free(list);
}

static const char *get_str_var(Interp *it, const char *name, char *buf, size_t cap)
{
    Var *v = env_find(it, name);
    if (!v || v->is_array) return "";
    return val_tostr(&v->val, buf, cap);
}

static const char *fs_value(Interp *it, char *buf, size_t cap)
{
    const char *f = get_str_var(it, "FS", buf, cap);
    return f[0] ? f : " ";
}

static int resplit_fields(Interp *it)
{
    char fsbuf[64];
    const char *fs = fs_value(it, fsbuf, sizeof(fsbuf));
    const char *rec = it->fields[0].str ? it->fields[0].str : "";
    int rlen = (int)strlen(rec);
    char **list = NULL;
    int n = 0;
    if (split_text(rec, rlen, fs, &list, &n, it->err, sizeof(it->err)) != 0) return -1;
    for (int i = 1; i < it->fields_cap; i++) val_free(&it->fields[i]);
    if (n + 1 >= it->fields_cap) {
        int nc = it->fields_cap ? it->fields_cap * 2 : 16;
        while (nc <= n + 1) nc *= 2;
        Value *nf = (Value *)realloc(it->fields, sizeof(Value) * (size_t)nc);
        if (!nf) { free_fields(list, n); fprintf(stderr, "awk: out of memory\n"); exit(1); }
        for (int i = it->fields_cap; i < nc; i++) nf[i] = val_str("");
        it->fields = nf;
        it->fields_cap = nc;
    }
    for (int i = 1; i < it->fields_cap; i++) it->fields[i] = val_str("");
    for (int i = 0; i < n; i++) {
        val_free(&it->fields[i + 1]);
        it->fields[i + 1].str = list[i];
        it->fields[i + 1].num = 0;
    }
    free(list);
    it->nf = n;
    Var *nfv = env_get(it, "NF");
    val_free(&nfv->val);
    nfv->val = val_num((double)n);
    return 0;
}

static void rebuild_record(Interp *it)
{
    char ofsbuf[64];
    const char *ofs = get_str_var(it, "OFS", ofsbuf, sizeof(ofsbuf));
    size_t cap = 64, len = 0;
    char *b = (char *)malloc(cap);
    if (!b) { fprintf(stderr, "awk: out of memory\n"); exit(1); }
    for (int i = 1; i <= it->nf; i++) {
        char nbuf[64];
        const char *s = val_tostr(&it->fields[i], nbuf, sizeof(nbuf));
        size_t sl = strlen(s), ol = i > 1 ? strlen(ofs) : 0;
        while (len + ol + sl + 1 > cap) { cap *= 2; char *nb = (char *)realloc(b, cap); if (!nb) { fprintf(stderr, "awk: out of memory\n"); exit(1); } b = nb; }
        if (ol) { memcpy(b + len, ofs, ol); len += ol; }
        memcpy(b + len, s, sl); len += sl;
    }
    b[len] = '\0';
    val_free(&it->fields[0]);
    it->fields[0].str = b;
    it->fields[0].num = 0;
    Var *nfv = env_get(it, "NF");
    val_free(&nfv->val);
    nfv->val = val_num((double)it->nf);
}

/* LValue */
typedef struct {
    int kind; /* 1 var scalar, 2 array entry, 3 field */
    Var *var;
    ArrEntry *entry;
    int field;
} LValue;

static int eval_expr(Interp *it, Expr *e, Value *out);

static int eval_lvalue(Interp *it, Expr *e, LValue *lv)
{
    memset(lv, 0, sizeof(*lv));
    if (e->kind == E_VAR) {
        Var *v = env_get(it, e->name);
        if (v->is_array) { awk_err(it, "cannot use array %s as scalar", e->name); return -1; }
        lv->kind = 1; lv->var = v;
        return 0;
    }
    if (e->kind == E_ARRAY) {
        Value key;
        if (eval_expr(it, e->a, &key) != 0) return -1;
        char kbuf[64];
        const char *ks = val_tostr(&key, kbuf, sizeof(kbuf));
        Var *v = env_array(it, e->name);
        if (it->err[0]) { val_free(&key); return -1; }
        ArrEntry *en = array_get(&v->arr, ks);
        val_free(&key);
        lv->kind = 2; lv->entry = en;
        return 0;
    }
    if (e->kind == E_FIELD) {
        Value idxv;
        if (eval_expr(it, e->a, &idxv) != 0) return -1;
        double d = val_numof(&idxv);
        val_free(&idxv);
        int idx = (int)d;
        if (idx < 0) { awk_err(it, "negative field index", NULL); return -1; }
        field_ptr(it, idx);
        lv->kind = 3; lv->field = idx;
        return 0;
    }
    awk_err(it, "not an lvalue", NULL);
    return -1;
}

static Value *lv_get(Interp *it, LValue *lv)
{
    if (lv->kind == 1) return &lv->var->val;
    if (lv->kind == 2) return &lv->entry->val;
    return field_ptr(it, lv->field);
}

static int lv_set(Interp *it, LValue *lv, const Value *val)
{
    if (lv->kind == 1) {
        if (!strcmp(lv->var->name, "NF")) {
            int n = (int)val_numof(val);
            if (n < 0) n = 0;
            field_ptr(it, n);
            for (int i = n + 1; i <= it->nf; i++) {
                val_free(&it->fields[i]);
                it->fields[i] = val_str("");
            }
            it->nf = n;
            rebuild_record(it);
            Var *v = env_get(it, "NF");
            val_free(&v->val);
            v->val = val_num((double)n);
            return 0;
        }
        Value cp = val_copy(val);
        val_free(&lv->var->val);
        lv->var->val = cp;
        return 0;
    }
    if (lv->kind == 2) {
        Value cp = val_copy(val);
        val_free(&lv->entry->val);
        lv->entry->val = cp;
        return 0;
    }
    if (lv->kind == 3) {
        if (lv->field == 0) {
            Value cp = val_copy(val);
            val_free(&it->fields[0]);
            it->fields[0] = cp;
            if (resplit_fields(it) != 0) return -1;
            return 0;
        }
        Value cp = val_copy(val);
        field_ptr(it, lv->field);
        if (lv->field > it->nf) it->nf = lv->field;
        val_free(&it->fields[lv->field]);
        it->fields[lv->field] = cp;
        rebuild_record(it);
        return 0;
    }
    return -1;
}

static int regex_match_pattern(Interp *it, const char *pattern, const char *text, int *mlen)
{
    char err[256] = "";
    SeRegex *re = se_regex_compile(pattern, 0, err, sizeof(err));
    if (!re) { awk_err(it, err, NULL); return -1; }
    int ms = 0, ml = 0;
    int m = se_regex_search(re, text, (int)strlen(text), &ms, &ml);
    se_regex_free(re);
    if (mlen) *mlen = ml;
    return m ? 1 : 0;
}

static int eval_match(Interp *it, Expr *e, Value *out)
{
    Value lv, rv;
    if (eval_expr(it, e->a, &lv) != 0) return -1;
    if (eval_expr(it, e->b, &rv) != 0) { val_free(&lv); return -1; }
    char lb[64], rb[64];
    const char *ls = val_tostr(&lv, lb, sizeof(lb));
    int matched = 0;
    if (e->b->kind == E_REGEX && e->b->re) {
        int ms = 0, ml = 0;
        matched = se_regex_search(e->b->re, ls, (int)strlen(ls), &ms, &ml) ? 1 : 0;
    } else {
        const char *rs = val_tostr(&rv, rb, sizeof(rb));
        int m = regex_match_pattern(it, rs, ls, NULL);
        if (m < 0) { val_free(&lv); val_free(&rv); return -1; }
        matched = m;
    }
    val_free(&lv);
    val_free(&rv);
    if (e->op == T_NMATCH) matched = !matched;
    *out = val_num((double)matched);
    return 0;
}

/* Build string from printf-style format and values; returns malloc'd string. */
static char *awk_format(Interp *it, const char *fmt, Value *args, int nargs)
{
    size_t cap = 128, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    int ai = 0;
    const char *p = fmt;
    while (*p) {
        if (*p != '%') {
            if (len + 2 > cap) { cap *= 2; char *nb = (char *)realloc(out, cap); if (!nb) { free(out); return NULL; } out = nb; }
            out[len++] = *p++;
            continue;
        }
        if (p[1] == '%') {
            if (len + 2 > cap) { cap *= 2; char *nb = (char *)realloc(out, cap); if (!nb) { free(out); return NULL; } out = nb; }
            out[len++] = '%'; p += 2; continue;
        }
        const char *start = p++;
        char spec[64];
        size_t si = 0;
        spec[si++] = '%';
        while (*p && strchr("-+ #0'", *p)) { if (si + 2 < sizeof(spec)) spec[si++] = *p; p++; }
        while (isdigit((unsigned char)*p)) { if (si + 2 < sizeof(spec)) spec[si++] = *p; p++; }
        if (*p == '.') { if (si + 2 < sizeof(spec)) spec[si++] = *p; p++; while (isdigit((unsigned char)*p)) { if (si + 2 < sizeof(spec)) spec[si++] = *p; p++; } }
        while (*p && strchr("hlLzjt", *p)) p++;
        if (!*p) break;
        char conv = *p++;
        spec[si++] = conv;
        spec[si] = '\0';
        Value v = ai < nargs ? args[ai++] : val_num(0);
        char tmp[512];
        int n = 0;
        if (conv == 's') {
            char vb[64];
            const char *vs = val_tostr(&v, vb, sizeof(vb));
            n = snprintf(tmp, sizeof(tmp), spec, vs);
        } else if (conv == 'd' || conv == 'i') {
            n = snprintf(tmp, sizeof(tmp), spec, (int)val_numof(&v));
        } else if (conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X') {
            n = snprintf(tmp, sizeof(tmp), spec, (unsigned int)val_numof(&v));
        } else if (conv == 'c') {
            if (v.str) n = snprintf(tmp, sizeof(tmp), "%c", v.str[0]);
            else n = snprintf(tmp, sizeof(tmp), "%c", (int)val_numof(&v));
        } else if (conv == 'f' || conv == 'F' || conv == 'e' || conv == 'E' || conv == 'g' || conv == 'G') {
            n = snprintf(tmp, sizeof(tmp), spec, val_numof(&v));
        } else {
            n = snprintf(tmp, sizeof(tmp), "%%%c", conv);
        }
        (void)start;
        if (n < 0) n = 0;
        if (len + (size_t)n + 1 > cap) {
            while (len + (size_t)n + 1 > cap) cap *= 2;
            char *nb = (char *)realloc(out, cap);
            if (!nb) { free(out); return NULL; }
            out = nb;
        }
        if ((size_t)n >= sizeof(tmp)) n = (int)sizeof(tmp) - 1;
        memcpy(out + len, tmp, (size_t)n);
        len += (size_t)n;
    }
    out[len] = '\0';
    (void)it;
    return out;
}

static char *replace_matches(Interp *it, const char *text, const char *pattern, const char *repl, int global, int *count)
{
    char err[256] = "";
    SeRegex *re = se_regex_compile(pattern, 0, err, sizeof(err));
    if (!re) { awk_err(it, err, NULL); return NULL; }
    size_t cap = strlen(text) + 64, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) { se_regex_free(re); return NULL; }
    int pos = 0, n = (int)strlen(text), hits = 0;
    while (pos <= n) {
        int ms = 0, ml = 0;
        if (!se_regex_search(re, text + pos, n - pos, &ms, &ml)) break;
        int mstart = pos + ms;
        size_t plen = (size_t)(mstart - pos);
        /* append prefix */
        if (len + plen + 1 > cap) { while (len + plen + 1 > cap) cap *= 2; char *nb = (char *)realloc(out, cap); if (!nb) { free(out); se_regex_free(re); return NULL; } out = nb; }
        memcpy(out + len, text + pos, plen); len += plen;
        /* append replacement with & expansion */
        for (const char *r = repl; *r; r++) {
            if (*r == '&') {
                if (len + (size_t)ml + 1 > cap) { while (len + (size_t)ml + 1 > cap) cap *= 2; char *nb = (char *)realloc(out, cap); if (!nb) { free(out); se_regex_free(re); return NULL; } out = nb; }
                memcpy(out + len, text + mstart, (size_t)ml); len += (size_t)ml;
            } else if (*r == '\\' && r[1]) {
                r++;
                if (len + 2 > cap) { cap *= 2; char *nb = (char *)realloc(out, cap); if (!nb) { free(out); se_regex_free(re); return NULL; } out = nb; }
                out[len++] = *r;
            } else {
                if (len + 2 > cap) { cap *= 2; char *nb = (char *)realloc(out, cap); if (!nb) { free(out); se_regex_free(re); return NULL; } out = nb; }
                out[len++] = *r;
            }
        }
        hits++;
        if (!global) { pos = mstart + ml; break; }
        if (ml == 0) {
            if (mstart < n) {
                if (len + 2 > cap) { cap *= 2; char *nb = (char *)realloc(out, cap); if (!nb) { free(out); se_regex_free(re); return NULL; } out = nb; }
                out[len++] = text[mstart];
                pos = mstart + 1;
            } else { pos = n; break; }
        } else pos = mstart + ml;
    }
    if (pos < n) {
        size_t plen = (size_t)(n - pos);
        if (len + plen + 1 > cap) { while (len + plen + 1 > cap) cap *= 2; char *nb = (char *)realloc(out, cap); if (!nb) { free(out); se_regex_free(re); return NULL; } out = nb; }
        memcpy(out + len, text + pos, plen); len += plen;
    }
    out[len] = '\0';
    se_regex_free(re);
    if (count) *count = hits;
    return out;
}

static int eval_call(Interp *it, Expr *e, Value *out)
{
    const char *fn = e->name;
    int na = e->nargs;
    if (!strcmp(fn, "length")) {
        if (na == 0) {
            const char *rec = it->fields[0].str ? it->fields[0].str : "";
            *out = val_num((double)strlen(rec));
            return 0;
        }
        if (na == 1 && e->args[0]->kind == E_VAR) {
            Var *v = env_find(it, e->args[0]->name);
            if (v && v->is_array) {
                int n = 0;
                for (ArrEntry *en = v->arr.head; en; en = en->next) n++;
                *out = val_num((double)n);
                return 0;
            }
        }
        if (na != 1) { awk_err(it, "length takes zero or one argument", NULL); return -1; }
        Value v;
        if (eval_expr(it, e->args[0], &v) != 0) return -1;
        char vb[64];
        const char *vs = val_tostr(&v, vb, sizeof(vb));
        int n = (int)strlen(vs);
        val_free(&v);
        *out = val_num((double)n);
        return 0;
    }
    if (!strcmp(fn, "substr")) {
        if (na < 2 || na > 3) { awk_err(it, "substr takes 2 or 3 arguments", NULL); return -1; }
        Value sv, st, ln;
        if (eval_expr(it, e->args[0], &sv) != 0) return -1;
        if (eval_expr(it, e->args[1], &st) != 0) { val_free(&sv); return -1; }
        char vb[64];
        const char *s = val_tostr(&sv, vb, sizeof(vb));
        int slen = (int)strlen(s);
        int start = (int)val_numof(&st);
        val_free(&st);
        int length = slen - (start - 1);
        if (na == 3) {
            if (eval_expr(it, e->args[2], &ln) != 0) { val_free(&sv); return -1; }
            length = (int)val_numof(&ln);
            val_free(&ln);
        }
        if (start < 1) start = 1;
        if (length < 0) length = 0;
        if (start > slen) length = 0;
        if (start - 1 + length > slen) length = slen - (start - 1);
        char *r = (char *)malloc((size_t)length + 1);
        if (!r) { val_free(&sv); return -1; }
        if (length > 0) memcpy(r, s + start - 1, (size_t)length);
        r[length] = '\0';
        val_free(&sv);
        out->num = 0; out->str = r;
        return 0;
    }
    if (!strcmp(fn, "index")) {
        if (na != 2) { awk_err(it, "index takes 2 arguments", NULL); return -1; }
        Value a, b;
        if (eval_expr(it, e->args[0], &a) != 0) return -1;
        if (eval_expr(it, e->args[1], &b) != 0) { val_free(&a); return -1; }
        char ab[64], bb[64];
        const char *as = val_tostr(&a, ab, sizeof(ab));
        const char *bs = val_tostr(&b, bb, sizeof(bb));
        const char *p = strstr(as, bs);
        int r = p ? (int)(p - as) + 1 : 0;
        val_free(&a); val_free(&b);
        *out = val_num((double)r);
        return 0;
    }
    if (!strcmp(fn, "split")) {
        if (na < 2 || na > 3 || e->args[1]->kind != E_VAR) { awk_err(it, "split takes string, array[, fs]", NULL); return -1; }
        Value sv, pv;
        if (eval_expr(it, e->args[0], &sv) != 0) return -1;
        const char *fs = NULL;
        char fsbuf[64];
        if (na == 3) {
            if (e->args[2]->kind == E_REGEX && e->args[2]->str) {
                pv = val_str(e->args[2]->str);
            } else if (eval_expr(it, e->args[2], &pv) != 0) { val_free(&sv); return -1; }
            fs = val_tostr(&pv, fsbuf, sizeof(fsbuf));
        } else fs = fs_value(it, fsbuf, sizeof(fsbuf));
        char sbuf[64];
        const char *s = val_tostr(&sv, sbuf, sizeof(sbuf));
        char **list = NULL; int n = 0;
        int sr = split_text(s, (int)strlen(s), fs, &list, &n, it->err, sizeof(it->err));
        val_free(&sv);
        if (na == 3) val_free(&pv);
        if (sr != 0) return -1;
        Var *arr = env_array(it, e->args[1]->name);
        array_free(&arr->arr);
        for (int i = 0; i < n; i++) {
            char key[32]; snprintf(key, sizeof(key), "%d", i + 1);
            ArrEntry *en = array_get(&arr->arr, key);
            val_free(&en->val);
            en->val.str = list[i];
            en->val.num = 0;
        }
        free(list);
        *out = val_num((double)n);
        return 0;
    }
    if (!strcmp(fn, "sub") || !strcmp(fn, "gsub")) {
        int global = fn[0] == 'g';
        if (na < 2 || na > 3) { awk_err(it, "sub/gsub takes regex, replacement[, target]", NULL); return -1; }
        Value pv, rv;
        if (e->args[0]->kind == E_REGEX && e->args[0]->str) pv = val_str(e->args[0]->str);
        else if (eval_expr(it, e->args[0], &pv) != 0) return -1;
        if (eval_expr(it, e->args[1], &rv) != 0) { val_free(&pv); return -1; }
        char pb[64], rb[64];
        const char *ps = val_tostr(&pv, pb, sizeof(pb));
        const char *rs = val_tostr(&rv, rb, sizeof(rb));
        LValue lv; memset(&lv, 0, sizeof(lv));
        Value oldv, newv;
        if (na == 3) {
            if (eval_lvalue(it, e->args[2], &lv) != 0) { val_free(&pv); val_free(&rv); return -1; }
            oldv = val_copy(lv_get(it, &lv));
        } else {
            lv.kind = 3; lv.field = 0;
            oldv = val_copy(field_ptr(it, 0));
        }
        char ob[64];
        const char *os = val_tostr(&oldv, ob, sizeof(ob));
        int hits = 0;
        char *ns = replace_matches(it, os, ps, rs, global, &hits);
        val_free(&oldv);
        val_free(&pv); val_free(&rv);
        if (!ns) return -1;
        newv.num = 0; newv.str = ns;
        if (lv_set(it, &lv, &newv) != 0) { val_free(&newv); return -1; }
        val_free(&newv);
        *out = val_num((double)hits);
        return 0;
    }
    if (!strcmp(fn, "toupper") || !strcmp(fn, "tolower")) {
        if (na != 1) { awk_err(it, "toupper/tolower take 1 argument", NULL); return -1; }
        Value v;
        if (eval_expr(it, e->args[0], &v) != 0) return -1;
        char vb[64];
        const char *s = val_tostr(&v, vb, sizeof(vb));
        int is_upper = !strcmp(fn, "toupper");
        char *r = pb_xstrdup(s);
        for (char *q = r; *q; q++) *q = is_upper ? (char)toupper((unsigned char)*q) : (char)tolower((unsigned char)*q);
        val_free(&v);
        out->num = 0; out->str = r;
        return 0;
    }
    if (!strcmp(fn, "sprintf")) {
        if (na < 1) { awk_err(it, "sprintf needs a format", NULL); return -1; }
        Value *vals = (Value *)xzalloc(sizeof(Value) * (size_t)na);
        int ok = 1;
        for (int i = 0; i < na; i++) if (eval_expr(it, e->args[i], &vals[i]) != 0) { ok = 0; break; }
        if (!ok) { for (int i = 0; i < na; i++) val_free(&vals[i]); free(vals); return -1; }
        char fb[64];
        const char *fmt = val_tostr(&vals[0], fb, sizeof(fb));
        char *r = awk_format(it, fmt, vals + 1, na - 1);
        for (int i = 0; i < na; i++) val_free(&vals[i]);
        free(vals);
        if (!r) return -1;
        out->num = 0; out->str = r;
        return 0;
    }
    if (!strcmp(fn, "match")) {
        if (na != 2) { awk_err(it, "match takes 2 arguments", NULL); return -1; }
        Value sv, pv;
        if (eval_expr(it, e->args[0], &sv) != 0) return -1;
        if (e->args[1]->kind == E_REGEX && e->args[1]->str) pv = val_str(e->args[1]->str);
        else if (eval_expr(it, e->args[1], &pv) != 0) { val_free(&sv); return -1; }
        char sb[64], pb[64];
        const char *ss = val_tostr(&sv, sb, sizeof(sb));
        const char *ps = val_tostr(&pv, pb, sizeof(pb));
        char err[256] = "";
        SeRegex *re = se_regex_compile(ps, 0, err, sizeof(err));
        int rstart = 0, rlength = -1;
        if (!re) { awk_err(it, err, NULL); val_free(&sv); val_free(&pv); return -1; }
        int ms = 0, ml = 0;
        if (se_regex_search(re, ss, (int)strlen(ss), &ms, &ml)) { rstart = ms + 1; rlength = ml; }
        se_regex_free(re);
        val_free(&sv); val_free(&pv);
        Var *v = env_get(it, "RSTART"); val_free(&v->val); v->val = val_num((double)rstart);
        v = env_get(it, "RLENGTH"); val_free(&v->val); v->val = val_num((double)rlength);
        *out = val_num((double)rstart);
        return 0;
    }
    /* numeric math builtins */
    if (!strcmp(fn, "int") || !strcmp(fn, "sqrt") || !strcmp(fn, "exp") || !strcmp(fn, "log") ||
        !strcmp(fn, "sin") || !strcmp(fn, "cos") || !strcmp(fn, "atan2") || !strcmp(fn, "fabs") ||
        !strcmp(fn, "floor") || !strcmp(fn, "ceil") || !strcmp(fn, "rand") || !strcmp(fn, "srand")) {
        double x = 0, y = 0;
        if (!strcmp(fn, "rand")) {
            *out = val_num((double)rand() / ((double)RAND_MAX + 1.0));
            return 0;
        }
        if (!strcmp(fn, "srand")) {
            unsigned seed = 1;
            if (na >= 1) { Value v; if (eval_expr(it, e->args[0], &v) != 0) return -1; seed = (unsigned)val_numof(&v); val_free(&v); }
            srand(seed);
            *out = val_num((double)seed);
            return 0;
        }
        if (na >= 1) {
            Value v;
            if (eval_expr(it, e->args[0], &v) != 0) return -1;
            x = val_numof(&v); val_free(&v);
        }
        if (!strcmp(fn, "atan2") && na >= 2) {
            Value v;
            if (eval_expr(it, e->args[1], &v) != 0) return -1;
            y = val_numof(&v); val_free(&v);
        }
        if (!strcmp(fn, "int")) *out = val_num((double)(long long)x);
        else if (!strcmp(fn, "sqrt")) *out = val_num(x < 0 ? 0 : sqrt(x));
        else if (!strcmp(fn, "exp")) *out = val_num(exp(x));
        else if (!strcmp(fn, "log")) *out = val_num(x > 0 ? log(x) : 0);
        else if (!strcmp(fn, "sin")) *out = val_num(sin(x));
        else if (!strcmp(fn, "cos")) *out = val_num(cos(x));
        else if (!strcmp(fn, "atan2")) *out = val_num(atan2(x, y));
        else if (!strcmp(fn, "fabs")) *out = val_num(fabs(x));
        else if (!strcmp(fn, "floor")) *out = val_num(floor(x));
        else if (!strcmp(fn, "ceil")) *out = val_num(ceil(x));
        else *out = val_num(x);
        return 0;
    }
    awk_err(it, "unknown function %s", fn);
    return -1;
}

static int eval_expr(Interp *it, Expr *e, Value *out)
{
    if (it->err[0]) return -1;
    switch (e->kind) {
    case E_NUM: *out = val_num(e->num); return 0;
    case E_STR: *out = val_str(e->str ? e->str : ""); return 0;
    case E_REGEX: {
        const char *rec = it->fields[0].str ? it->fields[0].str : "";
        int ms = 0, ml = 0;
        int m = e->re ? se_regex_search(e->re, rec, (int)strlen(rec), &ms, &ml) : 0;
        *out = val_num((double)(m ? 1 : 0));
        return 0;
    }
    case E_VAR: {
        if (!strcmp(e->name, "NF")) {
            *out = val_num((double)it->nf);
            return 0;
        }
        Var *v = env_get(it, e->name);
        if (v->is_array) { awk_err(it, "cannot use array %s as scalar", e->name); return -1; }
        *out = val_copy(&v->val);
        return 0;
    }
    case E_FIELD: {
        Value idxv;
        if (eval_expr(it, e->a, &idxv) != 0) return -1;
        int idx = (int)val_numof(&idxv);
        val_free(&idxv);
        if (idx < 0) { awk_err(it, "negative field index", NULL); return -1; }
        *out = val_copy(field_ptr(it, idx));
        return 0;
    }
    case E_ARRAY: {
        LValue lv;
        if (eval_lvalue(it, e, &lv) != 0) return -1;
        *out = val_copy(lv_get(it, &lv));
        return 0;
    }
    case E_ASSIGN: {
        LValue lv;
        if (eval_lvalue(it, e->a, &lv) != 0) return -1;
        Value rv;
        if (eval_expr(it, e->b, &rv) != 0) return -1;
        Value nv;
        if (e->op == T_ASSIGN) nv = val_copy(&rv);
        else {
            Value old = val_copy(lv_get(it, &lv));
            double a = val_numof(&old), b = val_numof(&rv), r = 0;
            if (e->op == T_PLUSEQ) r = a + b;
            else if (e->op == T_MINUSEQ) r = a - b;
            else if (e->op == T_MULEQ) r = a * b;
            else if (e->op == T_DIVEQ) r = b == 0 ? 0 : a / b;
            else if (e->op == T_MODEQ) r = b == 0 ? 0 : fmod(a, b);
            else if (e->op == T_POWEQ) r = pow(a, b);
            val_free(&old);
            nv = val_num(r);
        }
        val_free(&rv);
        if (lv_set(it, &lv, &nv) != 0) { val_free(&nv); return -1; }
        *out = nv;
        return 0;
    }
    case E_BIN: {
        if (e->op == T_AND) {
            Value a;
            if (eval_expr(it, e->a, &a) != 0) return -1;
            int t = val_truth(&a); val_free(&a);
            if (!t) { *out = val_num(0); return 0; }
            Value b;
            if (eval_expr(it, e->b, &b) != 0) return -1;
            int u = val_truth(&b); val_free(&b);
            *out = val_num(u ? 1 : 0);
            return 0;
        }
        if (e->op == T_OR) {
            Value a;
            if (eval_expr(it, e->a, &a) != 0) return -1;
            int t = val_truth(&a); val_free(&a);
            if (t) { *out = val_num(1); return 0; }
            Value b;
            if (eval_expr(it, e->b, &b) != 0) return -1;
            int u = val_truth(&b); val_free(&b);
            *out = val_num(u ? 1 : 0);
            return 0;
        }
        Value a, b;
        if (eval_expr(it, e->a, &a) != 0) return -1;
        if (eval_expr(it, e->b, &b) != 0) { val_free(&a); return -1; }
        int cmp = 0;
        switch (e->op) {
        case T_PLUS: *out = val_num(val_numof(&a) + val_numof(&b)); break;
        case T_MINUS: *out = val_num(val_numof(&a) - val_numof(&b)); break;
        case T_STAR: *out = val_num(val_numof(&a) * val_numof(&b)); break;
        case T_SLASH: { double d = val_numof(&b); *out = val_num(d == 0 ? 0 : val_numof(&a) / d); break; }
        case T_PERCENT: { double d = val_numof(&b); *out = val_num(d == 0 ? 0 : fmod(val_numof(&a), d)); break; }
        case T_CARET: *out = val_num(pow(val_numof(&a), val_numof(&b))); break;
        case T_LT: cmp = val_compare(&a, &b) < 0; *out = val_num(cmp); break;
        case T_LE: cmp = val_compare(&a, &b) <= 0; *out = val_num(cmp); break;
        case T_GT: cmp = val_compare(&a, &b) > 0; *out = val_num(cmp); break;
        case T_GE: cmp = val_compare(&a, &b) >= 0; *out = val_num(cmp); break;
        case T_EQ: cmp = val_compare(&a, &b) == 0; *out = val_num(cmp); break;
        case T_NE: cmp = val_compare(&a, &b) != 0; *out = val_num(cmp); break;
        default: *out = val_num(0); break;
        }
        val_free(&a); val_free(&b);
        return 0;
    }
    case E_UNARY: {
        Value a;
        if (eval_expr(it, e->a, &a) != 0) return -1;
        if (e->op == T_NOT) *out = val_num(val_truth(&a) ? 0 : 1);
        else if (e->op == T_MINUS) *out = val_num(-val_numof(&a));
        else *out = val_num(val_numof(&a));
        val_free(&a);
        return 0;
    }
    case E_CONCAT: {
        Value a, b;
        if (eval_expr(it, e->a, &a) != 0) return -1;
        if (eval_expr(it, e->b, &b) != 0) { val_free(&a); return -1; }
        char ab[64], bb[64];
        const char *as = val_tostr(&a, ab, sizeof(ab));
        const char *bs = val_tostr(&b, bb, sizeof(bb));
        size_t al = strlen(as), bl = strlen(bs);
        char *s = (char *)malloc(al + bl + 1);
        if (!s) { val_free(&a); val_free(&b); return -1; }
        memcpy(s, as, al); memcpy(s + al, bs, bl); s[al + bl] = '\0';
        val_free(&a); val_free(&b);
        out->num = 0; out->str = s;
        return 0;
    }
    case E_COND: {
        Value c;
        if (eval_expr(it, e->a, &c) != 0) return -1;
        int t = val_truth(&c); val_free(&c);
        return eval_expr(it, t ? e->b : e->c, out);
    }
    case E_MATCH: return eval_match(it, e, out);
    case E_INCDEC: {
        LValue lv;
        if (eval_lvalue(it, e->a, &lv) != 0) return -1;
        double old = val_numof(lv_get(it, &lv));
        double nv = old + (e->op == 1 ? 1.0 : -1.0);
        Value v = val_num(nv);
        if (lv_set(it, &lv, &v) != 0) return -1;
        *out = val_num(e->num != 0 ? nv : old);
        return 0;
    }
    case E_IN: {
        Value k;
        if (eval_expr(it, e->a, &k) != 0) return -1;
        char kb[64];
        const char *ks = val_tostr(&k, kb, sizeof(kb));
        Var *v = env_get(it, e->name);
        int found = v->is_array && array_find(&v->arr, ks) != NULL;
        val_free(&k);
        *out = val_num(found ? 1 : 0);
        return 0;
    }
    case E_CALL: return eval_call(it, e, out);
    default:
        awk_err(it, "internal expression error", NULL);
        return -1;
    }
}

static int write_value(Interp *it, const Value *v)
{
    char buf[64];
    const char *s = val_tostr(v, buf, sizeof(buf));
    if (fwrite(s, 1, strlen(s), stdout) != strlen(s)) { awk_err(it, "write error", NULL); return -1; }
    return 0;
}

static int exec_stmt(Interp *it, Stmt *s);

static int exec_block(Interp *it, Stmt *b)
{
    if (!b) return FC_NORMAL;
    for (int i = 0; i < b->nlist; i++) {
        int fc = exec_stmt(it, b->list[i]);
        if (fc != FC_NORMAL) return fc;
        if (it->err[0]) return FC_EXIT;
    }
    return FC_NORMAL;
}

static int exec_stmt(Interp *it, Stmt *s)
{
    if (!s || it->err[0]) return it->err[0] ? FC_EXIT : FC_NORMAL;
    switch (s->kind) {
    case S_BLOCK: return exec_block(it, s);
    case S_NOP: return FC_NORMAL;
    case S_EXPR: {
        Value v;
        if (eval_expr(it, s->e1, &v) != 0) return FC_EXIT;
        val_free(&v);
        return FC_NORMAL;
    }
    case S_PRINT:
    case S_PRINTF: {
        if (s->kind == S_PRINTF) {
            if (s->nargs < 1) { awk_err(it, "printf needs a format", NULL); return FC_EXIT; }
            Value *vals = (Value *)xzalloc(sizeof(Value) * (size_t)s->nargs);
            int ok = 1;
            for (int i = 0; i < s->nargs; i++) if (eval_expr(it, s->args[i], &vals[i]) != 0) { ok = 0; break; }
            if (!ok) { for (int i = 0; i < s->nargs; i++) val_free(&vals[i]); free(vals); return FC_EXIT; }
            char fb[64];
            const char *fmt = val_tostr(&vals[0], fb, sizeof(fb));
            char *r = awk_format(it, fmt, vals + 1, s->nargs - 1);
            for (int i = 0; i < s->nargs; i++) val_free(&vals[i]);
            free(vals);
            if (!r) { awk_err(it, "out of memory", NULL); return FC_EXIT; }
            if (fwrite(r, 1, strlen(r), stdout) != strlen(r)) { awk_err(it, "write error", NULL); free(r); return FC_EXIT; }
            free(r);
            return FC_NORMAL;
        }
        char ofsbuf[64], orsbuf[64];
        const char *ofs = get_str_var(it, "OFS", ofsbuf, sizeof(ofsbuf));
        const char *ors = get_str_var(it, "ORS", orsbuf, sizeof(orsbuf));
        if (s->nargs == 0) {
            char buf[64];
            const char *rec = val_tostr(field_ptr(it, 0), buf, sizeof(buf));
            if (fwrite(rec, 1, strlen(rec), stdout) != strlen(rec)) goto werr;
        } else {
            for (int i = 0; i < s->nargs; i++) {
                Value v;
                if (eval_expr(it, s->args[i], &v) != 0) return FC_EXIT;
                if (i > 0 && fwrite(ofs, 1, strlen(ofs), stdout) != strlen(ofs)) { val_free(&v); goto werr; }
                if (write_value(it, &v) != 0) { val_free(&v); return FC_EXIT; }
                val_free(&v);
            }
        }
        if (fwrite(ors, 1, strlen(ors), stdout) != strlen(ors)) goto werr;
        return FC_NORMAL;
    werr:
        awk_err(it, "write error", NULL);
        return FC_EXIT;
    }
    case S_IF: {
        Value c;
        if (eval_expr(it, s->e1, &c) != 0) return FC_EXIT;
        int t = val_truth(&c); val_free(&c);
        if (t) return exec_stmt(it, s->s1);
        if (s->s2) return exec_stmt(it, s->s2);
        return FC_NORMAL;
    }
    case S_WHILE: {
        for (;;) {
            Value c;
            if (eval_expr(it, s->e1, &c) != 0) return FC_EXIT;
            int t = val_truth(&c); val_free(&c);
            if (!t) break;
            int fc = exec_stmt(it, s->s1);
            if (fc == FC_BREAK) break;
            if (fc == FC_CONTINUE) continue;
            if (fc != FC_NORMAL) return fc;
        }
        return FC_NORMAL;
    }
    case S_FOR: {
        if (s->e1) {
            Value v;
            if (eval_expr(it, s->e1, &v) != 0) return FC_EXIT;
            val_free(&v);
        }
        for (;;) {
            if (s->e2) {
                Value c;
                if (eval_expr(it, s->e2, &c) != 0) return FC_EXIT;
                int t = val_truth(&c); val_free(&c);
                if (!t) break;
            }
            int fc = exec_stmt(it, s->s1);
            if (fc == FC_BREAK) break;
            if (fc != FC_NORMAL && fc != FC_CONTINUE) return fc;
            if (s->e3) {
                Value v;
                if (eval_expr(it, s->e3, &v) != 0) return FC_EXIT;
                val_free(&v);
            }
        }
        return FC_NORMAL;
    }
    case S_FORIN: {
        Var *v = env_get(it, s->e1->name);
        if (!v->is_array) return FC_NORMAL;
        /* snapshot keys so deletes during the loop are safe */
        int n = 0;
        for (ArrEntry *e = v->arr.head; e; e = e->next) n++;
        char **keys = (char **)malloc(sizeof(char *) * (size_t)(n ? n : 1));
        if (!keys) { awk_err(it, "out of memory", NULL); return FC_EXIT; }
        int i = 0;
        for (ArrEntry *e = v->arr.head; e; e = e->next) keys[i++] = pb_xstrdup(e->key);
        int fc = FC_NORMAL;
        for (i = 0; i < n; i++) {
            Var *kv = env_get(it, s->name);
            val_free(&kv->val);
            kv->val = val_str(keys[i]);
            fc = exec_stmt(it, s->s1);
            if (fc == FC_BREAK) { fc = FC_NORMAL; break; }
            if (fc == FC_CONTINUE) continue;
            if (fc != FC_NORMAL) break;
        }
        for (i = 0; i < n; i++) free(keys[i]);
        free(keys);
        return fc;
    }
    case S_BREAK: return FC_BREAK;
    case S_CONTINUE: return FC_CONTINUE;
    case S_NEXT: return FC_NEXT;
    case S_EXIT: {
        int code = it->exit_code;
        if (s->e1) {
            Value v;
            if (eval_expr(it, s->e1, &v) != 0) return FC_EXIT;
            code = (int)val_numof(&v);
            val_free(&v);
        }
        it->exit_code = code;
        it->exiting = 1;
        return FC_EXIT;
    }
    case S_DELETE: {
        Value k;
        if (eval_expr(it, s->e1, &k) != 0) return FC_EXIT;
        char kb[64];
        const char *ks = val_tostr(&k, kb, sizeof(kb));
        Var *v = env_get(it, s->name);
        if (v->is_array) array_delete(&v->arr, ks);
        val_free(&k);
        return FC_NORMAL;
    }
    default: return FC_NORMAL;
    }
}

static int run_rules(Interp *it, Program *pr)
{
    for (int i = 0; i < pr->nrules; i++) {
        Rule *r = &pr->rules[i];
        int selected = 0;
        if (!r->pat) selected = 1;
        else if (r->pat2) {
            if (!r->in_range) {
                Value v;
                if (eval_expr(it, r->pat, &v) != 0) return FC_EXIT;
                int t = val_truth(&v); val_free(&v);
                if (t) {
                    r->in_range = 1;
                    selected = 1;
                    Value v2;
                    if (eval_expr(it, r->pat2, &v2) != 0) return FC_EXIT;
                    int t2 = val_truth(&v2); val_free(&v2);
                    if (t2) r->in_range = 0;
                }
            } else {
                selected = 1;
                Value v2;
                if (eval_expr(it, r->pat2, &v2) != 0) return FC_EXIT;
                int t2 = val_truth(&v2); val_free(&v2);
                if (t2) r->in_range = 0;
            }
        } else {
            Value v;
            if (eval_expr(it, r->pat, &v) != 0) return FC_EXIT;
            selected = val_truth(&v);
            val_free(&v);
        }
        if (selected) {
            int fc;
            if (r->action) fc = exec_stmt(it, r->action);
            else {
                char ofsbuf[64], orsbuf[64];
                (void)ofsbuf; (void)orsbuf;
                const char *rec = it->fields[0].str ? it->fields[0].str : "";
                if (fwrite(rec, 1, strlen(rec), stdout) != strlen(rec)) { awk_err(it, "write error", NULL); return FC_EXIT; }
                const char *ors = get_str_var(it, "ORS", orsbuf, sizeof(orsbuf));
                if (fwrite(ors, 1, strlen(ors), stdout) != strlen(ors)) { awk_err(it, "write error", NULL); return FC_EXIT; }
                fc = FC_NORMAL;
            }
            if (fc == FC_NEXT) return FC_NORMAL;
            if (fc == FC_EXIT) return FC_EXIT;
            if (fc == FC_BREAK || fc == FC_CONTINUE) continue;
        }
    }
    return FC_NORMAL;
}

static int set_record(Interp *it, const char *data, int len)
{
    val_free(&it->fields[0]);
    char *r = (char *)malloc((size_t)len + 1);
    if (!r) return -1;
    memcpy(r, data, (size_t)len); r[len] = '\0';
    it->fields[0].str = r; it->fields[0].num = 0;
    return resplit_fields(it);
}

int pb_awk(int argc, char **argv, const char *name)
{
    (void)name;
    const char *progtext = NULL;
    PcBuf fs_arg, progfile;
    pc_buf_init(&fs_arg); pc_buf_init(&progfile);
    char **assigns = (char **)xzalloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1));
    int nassigns = 0;
    char **files = (char **)xzalloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1));
    int nfiles = 0;
    int endopts = 0, have_f = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!endopts && !strcmp(a, "--")) { endopts = 1; continue; }
        if (!endopts && !strcmp(a, "--help")) {
            printf("awk - pattern scanning and processing language (practical subset)\n"
                   "Usage: awk [-F fs] [-v var=val] 'program' [FILE...]\n"
                   "       awk [-F fs] [-v var=val] -f progfile [FILE...]\n"
                   "Patterns: BEGIN { ... }, END { ... }, expr { ... }, /regex/ { ... },\n"
                   "  expr,expr { ... }, action-only { ... }; default action prints $0.\n"
                   "Statements: print/printf, if/else, while, for(;;), for(k in arr), break,\n"
                   "  continue, next, exit [code], delete arr[k], blocks, assignments.\n"
                   "Expressions: fields $0/$n, vars, arrays, NR/FNR/NF/FS/OFS/ORS/FILENAME,\n"
                   "  + - * / %% ^, ++/--, comparisons, && || !, ?:, ~ !~, in, string concat.\n"
                   "Builtins: length, substr, index, split, sub, gsub, match, sprintf,\n"
                   "  toupper, tolower, int, sqrt, exp, log, sin, cos, atan2, fabs, floor, ceil, rand, srand.\n"
                   "Subset limits: no user-defined functions, getline, output redirection/pipes,\n"
                   "  multi-char RS, nextfile, delete arr (whole array), or -safe/--csv.\n");
            free(assigns); free(files); pc_buf_free(&fs_arg); pc_buf_free(&progfile);
            return 0;
        }
        if (!endopts && a[0] == '-' && a[1]) {
            if (a[1] == 'F') {
                const char *v = a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : NULL);
                if (!v) { pb_err("-F requires an argument"); goto usage_err; }
                pc_buf_free(&fs_arg); pc_buf_init(&fs_arg);
                for (const char *q = v; *q; q++) {
                    if (q[0] == '\\' && q[1] == 't') { pc_buf_append(&fs_arg, "\t", 1); q++; }
                    else if (q[0] == '\\' && q[1] == 'n') { pc_buf_append(&fs_arg, "\n", 1); q++; }
                    else pc_buf_append(&fs_arg, q, 1);
                }
                continue;
            }
            if (a[1] == 'v') {
                const char *v = a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : NULL);
                if (!v) { pb_err("-v requires var=value"); goto usage_err; }
                assigns[nassigns++] = (char *)v;
                continue;
            }
            if (a[1] == 'f') {
                const char *v = a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : NULL);
                if (!v) { pb_err("-f requires a file"); goto usage_err; }
                PcBuf sf; pc_buf_init(&sf);
                FILE *fp = NULL; int isin = 0;
                if (pb_open_input(v, &fp, &isin) != 0) { pb_err("%s: %s", v, strerror(errno)); pc_buf_free(&sf); goto usage_err; }
                size_t got = 0; char *sd = pb_read_limit(fp, 0, &got);
                pb_close_input(fp, isin);
                if (!sd) { pc_buf_free(&sf); pb_err("read error"); goto usage_err; }
                if (progfile.len) pc_buf_append(&progfile, "\n", 1);
                pc_buf_append(&progfile, sd, got);
                free(sd); pc_buf_free(&sf);
                have_f = 1;
                continue;
            }
            pb_err("unsupported option %s", a);
            goto usage_err;
        }
        if (progtext == NULL && !have_f) { progtext = a; continue; }
        if (a[0] != '-' && strchr(a, '=')) {
            /* bare var=value operands: apply among files in order (append as assignment) */
            files[nfiles++] = a;
        } else files[nfiles++] = a;
    }
    if (!have_f && !progtext) { pb_err("missing program"); goto usage_err; }
    char script[65536];
    if (have_f) {
        if (progfile.len >= sizeof(script)) { pb_err("program too large"); goto usage_err; }
        memcpy(script, progfile.s ? progfile.s : "", progfile.len);
        script[progfile.len] = '\0';
    } else {
        if (strlen(progtext) >= sizeof(script)) { pb_err("program too large"); goto usage_err; }
        strcpy(script, progtext);
    }
    Interp it;
    memset(&it, 0, sizeof(it));
    it.fields_cap = 16;
    it.fields = (Value *)xzalloc(sizeof(Value) * (size_t)it.fields_cap);
    for (int i = 0; i < it.fields_cap; i++) it.fields[i] = val_str("");
    /* defaults */
    Var *v;
    v = env_get(&it, "FS"); val_free(&v->val); v->val = val_str(fs_arg.len ? (fs_arg.s ? fs_arg.s : "") : " ");
    v = env_get(&it, "OFS"); val_free(&v->val); v->val = val_str(" ");
    v = env_get(&it, "ORS"); val_free(&v->val); v->val = val_str("\n");
    v = env_get(&it, "RS"); val_free(&v->val); v->val = val_str("\n");
    v = env_get(&it, "OFMT"); val_free(&v->val); v->val = val_str("%.6g");
    v = env_get(&it, "CONVFMT"); val_free(&v->val); v->val = val_str("%.6g");
    v = env_get(&it, "SUBSEP"); val_free(&v->val); v->val = val_str("\034");
    v = env_get(&it, "NR"); val_free(&v->val); v->val = val_num(0);
    v = env_get(&it, "FNR"); val_free(&v->val); v->val = val_num(0);
    v = env_get(&it, "NF"); val_free(&v->val); v->val = val_num(0);
    v = env_get(&it, "FILENAME"); val_free(&v->val); v->val = val_str("");
    v = env_get(&it, "RSTART"); val_free(&v->val); v->val = val_num(0);
    v = env_get(&it, "RLENGTH"); val_free(&v->val); v->val = val_num(-1);
    for (int i = 0; i < nassigns; i++) {
        char *eq = strchr(assigns[i], '=');
        if (!eq) { pb_err("-v expects var=value: %s", assigns[i]); goto parse_err; }
        char nm[128];
        size_t nl = (size_t)(eq - assigns[i]);
        if (nl >= sizeof(nm)) nl = sizeof(nm) - 1;
        memcpy(nm, assigns[i], nl); nm[nl] = '\0';
        Var *av = env_get(&it, nm);
        val_free(&av->val);
        const char *val = eq + 1;
        if (str_is_numeric(val)) av->val = val_num(strtod(val, NULL));
        else av->val = val_str(val);
    }
    Program *pr = NULL;
    Parser p;
    memset(&p, 0, sizeof(p));
    p.lx.src = script;
    p.lx.prev = T_EOF;
    p.prog = NULL;
    if (parse_program(&p) != 0 || p.failed) {
        pb_err("%s", p.err[0] ? p.err : "syntax error");
        tok_free(&p.tok);
        goto parse_err;
    }
    tok_free(&p.tok);
    pr = p.prog;
    it.rng_started_dummy = 0;
    /* BEGIN */
    int fc = FC_NORMAL;
    if (pr->begin) fc = exec_block(&it, pr->begin);
    if (fc == FC_EXIT) it.exiting = 1;
    if (it.err[0]) { pb_err("%s", it.err); goto run_err; }
    if (!it.exiting && nfiles == 0) {
        PcBuf input; pc_buf_init(&input);
        FILE *fp = NULL; int isin = 0;
        if (pb_open_input("-", &fp, &isin) != 0) { pc_buf_free(&input); pb_err("read error on standard input"); goto run_err; }
        size_t got = 0; char *data = pb_read_limit(fp, 0, &got);
        pb_close_input(fp, isin);
        if (!data) { pc_buf_free(&input); pb_err("read error on standard input"); goto run_err; }
        Var *fv = env_get(&it, "FILENAME"); val_free(&fv->val); fv->val = val_str("-");
        Var *nr = env_get(&it, "NR");
        char rsbuf[64];
        const char *rs = get_str_var(&it, "RS", rsbuf, sizeof(rsbuf));
        if (!rs[0]) rs = "\n";
        char sep = rs[0];
        size_t pos = 0;
        while (pos < got && !it.exiting) {
            size_t start = pos;
            while (pos < got && data[pos] != sep) pos++;
            int rlen = (int)(pos - start);
            int had = pos < got && data[pos] == sep;
            if (set_record(&it, data + start, rlen) != 0) { free(data); pc_buf_free(&input); goto run_err; }
            if (had) pos++;
            double nrv = nr->val.str ? strtod(nr->val.str, NULL) : nr->val.num;
            val_free(&nr->val); nr->val = val_num(nrv + 1.0);
            Var *fnr = env_get(&it, "FNR");
            double frv = fnr->val.str ? strtod(fnr->val.str, NULL) : fnr->val.num;
            val_free(&fnr->val); fnr->val = val_num(frv + 1.0);
            int rfc = run_rules(&it, pr);
            if (rfc == FC_EXIT) { it.exiting = 1; break; }
            if (it.err[0]) break;
        }
        free(data); pc_buf_free(&input);
    } else if (!it.exiting) {
        for (int fi = 0; fi < nfiles && !it.exiting; fi++) {
            char *a = files[fi];
            char *eq = strchr(a, '=');
            if (eq && a[0] != '/' && a[0] != '.') {
                /* inline var=value operand between files */
            }
            FILE *fp = NULL; int isin = 0;
            if (pb_open_input(a, &fp, &isin) != 0) {
                pb_err("%s: %s", a, strerror(errno));
                it.exit_code = 2; it.exiting = 1; break;
            }
            size_t got = 0; char *data = pb_read_limit(fp, 0, &got);
            pb_close_input(fp, isin);
            if (!data) { pb_err("%s: read error", a); it.exit_code = 2; it.exiting = 1; break; }
            Var *fv = env_get(&it, "FILENAME"); val_free(&fv->val); fv->val = val_str(a);
            Var *fnr = env_get(&it, "FNR"); val_free(&fnr->val); fnr->val = val_num(0);
            char rsbuf[64];
            const char *rs = get_str_var(&it, "RS", rsbuf, sizeof(rsbuf));
            if (!rs[0]) rs = "\n";
            char sep = rs[0];
            size_t pos = 0;
            while (pos < got && !it.exiting) {
                size_t start = pos;
                while (pos < got && data[pos] != sep) pos++;
                int rlen = (int)(pos - start);
                int had = pos < got && data[pos] == sep;
                if (set_record(&it, data + start, rlen) != 0) { free(data); it.exit_code = 2; it.exiting = 1; break; }
                if (had) pos++;
                Var *nr = env_get(&it, "NR");
                double nrv = nr->val.str ? strtod(nr->val.str, NULL) : nr->val.num;
                val_free(&nr->val); nr->val = val_num(nrv + 1.0);
                Var *fnr = env_get(&it, "FNR");
                double frv = fnr->val.str ? strtod(fnr->val.str, NULL) : fnr->val.num;
                val_free(&fnr->val); fnr->val = val_num(frv + 1.0);
                int rfc = run_rules(&it, pr);
                if (rfc == FC_EXIT) { it.exiting = 1; break; }
                if (it.err[0]) break;
            }
            free(data);
        }
    }
    if (it.err[0]) { pb_err("%s", it.err); goto run_err; }
    /* END runs even after exit, unless a runtime error occurred */
    if (pr->end) {
        it.exiting = 0;
        exec_block(&it, pr->end);
        if (it.err[0]) { pb_err("%s", it.err); goto run_err; }
    }
    {
        int rc = it.exit_code;
        program_free(pr);
        /* free environment and fields */
        for (Var *vv = it.vars; vv; ) {
            Var *nx = vv->next;
            val_free(&vv->val);
            if (vv->is_array) array_free(&vv->arr);
            free(vv->name);
            free(vv);
            vv = nx;
        }
        for (int i = 0; i < it.fields_cap; i++) val_free(&it.fields[i]);
        free(it.fields);
        free(assigns); free(files); pc_buf_free(&fs_arg); pc_buf_free(&progfile);
        return rc;
    }
run_err:
    if (pr) program_free(pr);
    for (Var *vv = it.vars; vv; ) {
        Var *nx = vv->next;
        val_free(&vv->val);
        if (vv->is_array) array_free(&vv->arr);
        free(vv->name);
        free(vv);
        vv = nx;
    }
    for (int i = 0; i < it.fields_cap; i++) val_free(&it.fields[i]);
    free(it.fields);
    free(assigns); free(files); pc_buf_free(&fs_arg); pc_buf_free(&progfile);
    return it.exit_code ? it.exit_code : 2;
parse_err:
    for (Var *vv = it.vars; vv; ) {
        Var *nx = vv->next;
        val_free(&vv->val);
        if (vv->is_array) array_free(&vv->arr);
        free(vv->name);
        free(vv);
        vv = nx;
    }
    for (int i = 0; i < it.fields_cap; i++) val_free(&it.fields[i]);
    free(it.fields);
usage_err:
    free(assigns); free(files); pc_buf_free(&fs_arg); pc_buf_free(&progfile);
    return 2;
}
