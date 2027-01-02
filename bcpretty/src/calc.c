/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* calc.c - bcpretty engine: calculator expression parser/evaluator and
 * curated single-unit conversion/arithmetic. */
#define _GNU_SOURCE
#include "calc.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CALC_PI 3.14159265358979323846
#define CALC_E  2.71828182845904523536
#define CALC_PHI 1.61803398874989484820

void calc_format_number(double v, char *out, size_t cap)
{
    calc_format_number_precision(v, 12, out, cap);
}

void calc_format_number_precision(double v, int significant, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (isnan(v)) { snprintf(out, cap, "nan"); return; }
    if (isinf(v)) { snprintf(out, cap, v < 0 ? "-inf" : "inf"); return; }
    if (v == 0.0) v = 0.0;
    char buf[80];
    if (significant < 1) significant = 1;
    if (significant > 17) significant = 17;
    snprintf(buf, sizeof(buf), "%.*g", significant, v);
    snprintf(out, cap, "%s", buf);
}

static int calc_known_function(const char *name)
{
    static const char *fns[] = {
        "sqrt", "cbrt", "abs", "fabs", "ln", "log", "log2", "exp", "sin", "cos",
        "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "asinh", "acosh",
        "atanh", "floor", "ceil", "round", "trunc", "sign", "deg", "rad",
        "atan2", "pow", "min", "max", "hypot", "xor", "bxor", NULL
    };
    for (int i = 0; fns[i]; i++) if (!strcmp(name, fns[i])) return 1;
    return 0;
}

int calc_is_reserved(const char *name)
{
    if (!name) return 0;
    if (!strcmp(name, "pi") || !strcmp(name, "e") || !strcmp(name, "tau") ||
        !strcmp(name, "phi") || !strcmp(name, "ans")) return 1;
    return calc_known_function(name);
}

int calc_find_var(const CalcVar *vars, int nvars, const char *name)
{
    if (!vars || !name) return -1;
    for (int i = 0; i < nvars; i++)
        if (!strcmp(vars[i].name, name)) return i;
    return -1;
}

/* ------------------------------------------------------------------ */
/* Calculator parser                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *s;
    size_t len, pos;
    CalcVar *vars;
    int nvars;
    double ans;
    char *err;
    size_t errcap;
    int failed;
} CP;

static void cderr(CP *p, const char *fmt, ...)
{
    if (p->failed) return;
    p->failed = 1;
    if (!p->err || p->errcap == 0) return;
    char msg[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    snprintf(p->err, p->errcap, "%s", msg);
}

static void cskip(CP *p)
{
    while (p->pos < p->len && isspace((unsigned char)p->s[p->pos])) p->pos++;
}

static int cident_start(unsigned char c)
{
    return isalpha(c) || c == '_';
}

static int cident_char(unsigned char c)
{
    return isalnum(c) || c == '_';
}

static int c_parse_or(CP *p, double *out);

static int c_read_ident(CP *p, char *out, size_t cap)
{
    cskip(p);
    if (p->pos >= p->len || !cident_start((unsigned char)p->s[p->pos])) return 0;
    size_t start = p->pos;
    while (p->pos < p->len && cident_char((unsigned char)p->s[p->pos])) p->pos++;
    size_t n = p->pos - start;
    if (n >= cap) { cderr(p, "identifier is too long"); return 0; }
    memcpy(out, p->s + start, n);
    out[n] = '\0';
    return 1;
}

static int c_parse_number(CP *p, double *out)
{
    cskip(p);
    size_t start = p->pos;
    /* Explicit base literals: 0x/0X hex, 0b/0B binary, 0o/0O octal. */
    if (p->pos + 1 < p->len && p->s[p->pos] == '0' &&
        (p->s[p->pos + 1] == 'x' || p->s[p->pos + 1] == 'X' ||
         p->s[p->pos + 1] == 'b' || p->s[p->pos + 1] == 'B' ||
         p->s[p->pos + 1] == 'o' || p->s[p->pos + 1] == 'O')) {
        char kind = (char)tolower((unsigned char)p->s[p->pos + 1]);
        int base = kind == 'x' ? 16 : (kind == 'b' ? 2 : 8);
        p->pos += 2;
        size_t digstart = p->pos;
        unsigned long long u = 0;
        int overflow = 0;
        while (p->pos < p->len) {
            unsigned char ch = (unsigned char)p->s[p->pos];
            int d = ch >= '0' && ch <= '9' ? ch - '0' :
                    (ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 :
                     (ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1));
            if (d < 0 || d >= base) break;
            if (u > (0xffffffffffffffffULL - (unsigned)d) / (unsigned)base) overflow = 1;
            else u = u * (unsigned)base + (unsigned)d;
            p->pos++;
        }
        if (p->pos == digstart) {
            cderr(p, "base-%d literal needs digits after '0%c'", base, p->s[start + 1]);
            return -1;
        }
        if (p->pos - start >= 128) { cderr(p, "number is too long"); return -1; }
        if (overflow) { cderr(p, "number is out of range"); return -1; }
        *out = (double)u;
        if (!isfinite(*out)) { cderr(p, "number is out of range"); return -1; }
        return 0;
    }
    int digits = 0;
    while (p->pos < p->len && isdigit((unsigned char)p->s[p->pos])) { p->pos++; digits++; }
    if (p->pos < p->len && p->s[p->pos] == '.') {
        p->pos++;
        while (p->pos < p->len && isdigit((unsigned char)p->s[p->pos])) { p->pos++; digits++; }
    }
    if (!digits) { cderr(p, "expected a number"); return -1; }
    if (p->pos < p->len && (p->s[p->pos] == 'e' || p->s[p->pos] == 'E')) {
        p->pos++;
        if (p->pos < p->len && (p->s[p->pos] == '+' || p->s[p->pos] == '-')) p->pos++;
        if (p->pos >= p->len || !isdigit((unsigned char)p->s[p->pos])) {
            cderr(p, "invalid number: exponent needs digits");
            return -1;
        }
        while (p->pos < p->len && isdigit((unsigned char)p->s[p->pos])) p->pos++;
    }
    size_t n = p->pos - start;
    if (n >= 128) { cderr(p, "number is too long"); return -1; }
    char buf[128];
    memcpy(buf, p->s + start, n);
    buf[n] = '\0';
    char *end = NULL;
    double v = strtod(buf, &end);
    if (!end || *end != '\0') { cderr(p, "invalid number"); return -1; }
    if (!isfinite(v)) { cderr(p, "number is out of range"); return -1; }
    *out = v;
    return 0;
}

static int c_apply_function(CP *p, const char *name, const double *args, int nargs,
                            double *out)
{
    int need = 0;
    static const char *one[] = {
        "sqrt", "cbrt", "abs", "fabs", "ln", "log", "log2", "exp", "sin", "cos",
        "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "asinh", "acosh",
        "atanh", "floor", "ceil", "round", "trunc", "sign", "deg", "rad", NULL
    };
    static const char *two[] = { "atan2", "pow", "min", "max", "hypot", "xor", "bxor", NULL };
    for (int i = 0; one[i]; i++) if (!strcmp(name, one[i])) { need = 1; break; }
    if (!need) for (int i = 0; two[i]; i++) if (!strcmp(name, two[i])) { need = 2; break; }
    if (!need) { cderr(p, "unknown function '%s()'", name); return -1; }
    if (nargs != need) {
        cderr(p, "%s() expects %d argument%s, got %d", name, need, need == 1 ? "" : "s", nargs);
        return -1;
    }
    double a = args[0], b = need == 2 ? args[1] : 0.0, r = 0.0;
    if (!strcmp(name, "sqrt")) {
        if (a < 0.0) { cderr(p, "sqrt() of a negative number"); return -1; }
        r = sqrt(a);
    } else if (!strcmp(name, "cbrt")) r = cbrt(a);
    else if (!strcmp(name, "abs") || !strcmp(name, "fabs")) r = fabs(a);
    else if (!strcmp(name, "ln")) {
        if (a <= 0.0) { cderr(p, "ln() of a non-positive number"); return -1; }
        r = log(a);
    } else if (!strcmp(name, "log")) {
        if (a <= 0.0) { cderr(p, "log() of a non-positive number"); return -1; }
        r = log10(a);
    } else if (!strcmp(name, "log2")) {
        if (a <= 0.0) { cderr(p, "log2() of a non-positive number"); return -1; }
        r = log2(a);
    } else if (!strcmp(name, "exp")) r = exp(a);
    else if (!strcmp(name, "sin")) r = sin(a);
    else if (!strcmp(name, "cos")) r = cos(a);
    else if (!strcmp(name, "tan")) r = tan(a);
    else if (!strcmp(name, "asin")) {
        if (a < -1.0 || a > 1.0) { cderr(p, "asin() argument outside [-1, 1]"); return -1; }
        r = asin(a);
    } else if (!strcmp(name, "acos")) {
        if (a < -1.0 || a > 1.0) { cderr(p, "acos() argument outside [-1, 1]"); return -1; }
        r = acos(a);
    } else if (!strcmp(name, "atan")) r = atan(a);
    else if (!strcmp(name, "sinh")) r = sinh(a);
    else if (!strcmp(name, "cosh")) r = cosh(a);
    else if (!strcmp(name, "tanh")) r = tanh(a);
    else if (!strcmp(name, "asinh")) r = asinh(a);
    else if (!strcmp(name, "acosh")) {
        if (a < 1.0) { cderr(p, "acosh() argument below 1"); return -1; }
        r = acosh(a);
    } else if (!strcmp(name, "atanh")) {
        if (a <= -1.0 || a >= 1.0) { cderr(p, "atanh() argument outside (-1, 1)"); return -1; }
        r = atanh(a);
    } else if (!strcmp(name, "floor")) r = floor(a);
    else if (!strcmp(name, "ceil")) r = ceil(a);
    else if (!strcmp(name, "round")) r = round(a);
    else if (!strcmp(name, "trunc")) r = trunc(a);
    else if (!strcmp(name, "sign")) r = (a > 0.0) - (a < 0.0);
    else if (!strcmp(name, "deg")) r = a * 180.0 / CALC_PI;
    else if (!strcmp(name, "rad")) r = a * CALC_PI / 180.0;
    else if (!strcmp(name, "atan2")) r = atan2(a, b);
    else if (!strcmp(name, "pow")) r = pow(a, b);
    else if (!strcmp(name, "min")) r = a < b ? a : b;
    else if (!strcmp(name, "max")) r = a > b ? a : b;
    else if (!strcmp(name, "hypot")) r = hypot(a, b);
    else if (!strcmp(name, "xor") || !strcmp(name, "bxor")) {
        if (a != trunc(a) || b != trunc(b) || fabs(a) > 9007199254740992.0 || fabs(b) > 9007199254740992.0) {
            cderr(p, "%s() needs integers in the exact double range", name);
            return -1;
        }
        r = (double)((long long)a ^ (long long)b);
    }
    if (!isfinite(r)) { cderr(p, "result is not finite"); return -1; }
    *out = r;
    return 0;
}

static int c_parse_primary(CP *p, double *out)
{
    cskip(p);
    if (p->pos >= p->len) { cderr(p, "expected an expression"); return -1; }
    char ch = p->s[p->pos];
    if (ch == '(') {
        p->pos++;
        if (c_parse_or(p, out) != 0) return -1;
        cskip(p);
        if (p->pos >= p->len || p->s[p->pos] != ')') { cderr(p, "expected ')'"); return -1; }
        p->pos++;
        return 0;
    }
    if (isdigit((unsigned char)ch) ||
        (ch == '.' && p->pos + 1 < p->len && isdigit((unsigned char)p->s[p->pos + 1])))
        return c_parse_number(p, out);
    if (cident_start((unsigned char)ch)) {
        char name[64];
        if (!c_read_ident(p, name, sizeof(name))) return -1;
        cskip(p);
        if (p->pos < p->len && p->s[p->pos] == '(') {
            p->pos++;
            double args[16];
            int nargs = 0;
            cskip(p);
            if (p->pos < p->len && p->s[p->pos] == ')') {
                p->pos++;
            } else {
                for (;;) {
                    double v = 0.0;
                    if (c_parse_or(p, &v) != 0) return -1;
                    if (nargs < (int)(sizeof(args) / sizeof(args[0]))) args[nargs] = v;
                    nargs++;
                    cskip(p);
                    if (p->pos < p->len && p->s[p->pos] == ',') { p->pos++; continue; }
                    if (p->pos < p->len && p->s[p->pos] == ')') { p->pos++; break; }
                    cderr(p, "expected ',' or ')' in function call");
                    return -1;
                }
            }
            if (nargs > (int)(sizeof(args) / sizeof(args[0]))) {
                cderr(p, "too many function arguments");
                return -1;
            }
            return c_apply_function(p, name, args, nargs, out);
        }
        if (!strcmp(name, "pi")) { *out = CALC_PI; return 0; }
        if (!strcmp(name, "e")) { *out = CALC_E; return 0; }
        if (!strcmp(name, "tau")) { *out = 2.0 * CALC_PI; return 0; }
        if (!strcmp(name, "phi")) { *out = CALC_PHI; return 0; }
        if (!strcmp(name, "ans")) { *out = p->ans; return 0; }
        int idx = calc_find_var(p->vars, p->nvars, name);
        if (idx >= 0) { *out = p->vars[idx].value; return 0; }
        if (calc_known_function(name)) {
            cderr(p, "function '%s' needs parentheses", name);
            return -1;
        }
        cderr(p, "unknown variable '%s'", name);
        return -1;
    }
    cderr(p, "unexpected character '%c'", ch);
    return -1;
}

static int c_parse_power(CP *p, double *out);

static int c_bit_int(CP *p, double v, long long *out, const char *op)
{
    if (!isfinite(v) || v != trunc(v) || fabs(v) > 9007199254740992.0) {
        cderr(p, "operator %s needs an integer in the exact double range", op);
        return -1;
    }
    *out = (long long)v;
    return 0;
}

static int c_parse_unary(CP *p, double *out)
{
    cskip(p);
    if (p->pos < p->len && (p->s[p->pos] == '+' || p->s[p->pos] == '-' ||
                            p->s[p->pos] == '~' || p->s[p->pos] == '!')) {
        char op = p->s[p->pos++];
        double v = 0.0;
        if (c_parse_unary(p, &v) != 0) return -1;
        if (op == '~') {
            long long iv = 0;
            if (c_bit_int(p, v, &iv, "~") != 0) return -1;
            *out = (double)(~iv);
        } else if (op == '!') {
            *out = v == 0.0 ? 1.0 : 0.0;
        } else {
            *out = op == '-' ? -v : v;
        }
        return 0;
    }
    return c_parse_power(p, out);
}

static int c_parse_power(CP *p, double *out)
{
    double base = 0.0;
    if (c_parse_primary(p, &base) != 0) return -1;
    cskip(p);
    if (p->pos < p->len && p->s[p->pos] == '^') {
        p->pos++;
        double expv = 0.0;
        if (c_parse_unary(p, &expv) != 0) return -1;
        double r = pow(base, expv);
        if (!isfinite(r)) { cderr(p, "result is not finite"); return -1; }
        *out = r;
        return 0;
    }
    *out = base;
    return 0;
}

static int c_parse_term(CP *p, double *out)
{
    double a = 0.0;
    if (c_parse_unary(p, &a) != 0) return -1;
    for (;;) {
        cskip(p);
        if (p->pos >= p->len) break;
        char op = p->s[p->pos];
        if (op != '*' && op != '/' && op != '%') break;
        p->pos++;
        double b = 0.0;
        if (c_parse_unary(p, &b) != 0) return -1;
        double r = 0.0;
        if (op == '*') r = a * b;
        else if (op == '/') {
            if (b == 0.0) { cderr(p, "division by zero"); return -1; }
            r = a / b;
        } else {
            if (b == 0.0) { cderr(p, "modulo by zero"); return -1; }
            r = fmod(a, b);
        }
        if (!isfinite(r)) { cderr(p, "result is not finite"); return -1; }
        a = r;
    }
    *out = a;
    return 0;
}

static int c_parse_add(CP *p, double *out)
{
    double a = 0.0;
    if (c_parse_term(p, &a) != 0) return -1;
    for (;;) {
        cskip(p);
        if (p->pos >= p->len) break;
        char op = p->s[p->pos];
        if (op != '+' && op != '-') break;
        p->pos++;
        double b = 0.0;
        if (c_parse_term(p, &b) != 0) return -1;
        double r = op == '+' ? a + b : a - b;
        if (!isfinite(r)) { cderr(p, "result is not finite"); return -1; }
        a = r;
    }
    *out = a;
    return 0;
}

static int c_parse_shift(CP *p, double *out)
{
    double a = 0.0;
    if (c_parse_add(p, &a) != 0) return -1;
    for (;;) {
        cskip(p);
        if (p->pos + 1 >= p->len) break;
        int left = p->s[p->pos] == '<' && p->s[p->pos + 1] == '<';
        int right = p->s[p->pos] == '>' && p->s[p->pos + 1] == '>';
        if (!left && !right) break;
        const char *op = left ? "<<" : ">>";
        p->pos += 2;
        double b = 0.0;
        if (c_parse_add(p, &b) != 0) return -1;
        long long ia = 0, ib = 0;
        if (c_bit_int(p, a, &ia, op) != 0 || c_bit_int(p, b, &ib, op) != 0) return -1;
        if (ib < 0 || ib >= 64) { cderr(p, "shift count must be 0..63"); return -1; }
        if (left) a = (double)(long long)((unsigned long long)ia << (unsigned)ib);
        else a = (double)(ia >> (unsigned)ib);
    }
    *out = a;
    return 0;
}

static int c_parse_bitand(CP *p, double *out)
{
    double a = 0.0;
    if (c_parse_shift(p, &a) != 0) return -1;
    for (;;) {
        cskip(p);
        if (p->pos >= p->len || p->s[p->pos] != '&' ||
            (p->pos + 1 < p->len && p->s[p->pos + 1] == '&')) break;
        p->pos++;
        double b = 0.0;
        if (c_parse_shift(p, &b) != 0) return -1;
        long long ia = 0, ib = 0;
        if (c_bit_int(p, a, &ia, "&") != 0 || c_bit_int(p, b, &ib, "&") != 0) return -1;
        a = (double)(ia & ib);
    }
    *out = a;
    return 0;
}

static int c_parse_or(CP *p, double *out)
{
    double a = 0.0;
    if (c_parse_bitand(p, &a) != 0) return -1;
    for (;;) {
        cskip(p);
        if (p->pos >= p->len || p->s[p->pos] != '|' ||
            (p->pos + 1 < p->len && p->s[p->pos + 1] == '|')) break;
        p->pos++;
        double b = 0.0;
        if (c_parse_bitand(p, &b) != 0) return -1;
        long long ia = 0, ib = 0;
        if (c_bit_int(p, a, &ia, "|") != 0 || c_bit_int(p, b, &ib, "|") != 0) return -1;
        a = (double)(ia | ib);
    }
    *out = a;
    return 0;
}

int calc_eval(const char *expr, CalcVar *vars, int nvars, double ans, CalcResult *out,
              char *err, size_t errcap)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!expr) { if (err && errcap) snprintf(err, errcap, "no expression"); return -1; }
    CP p;
    memset(&p, 0, sizeof(p));
    p.s = expr;
    p.len = strlen(expr);
    p.vars = vars;
    p.nvars = nvars;
    p.ans = ans;
    p.err = err;
    p.errcap = errcap;
    if (err && errcap) err[0] = '\0';
    cskip(&p);
    if (p.pos >= p.len) { cderr(&p, "empty expression"); return -1; }

    /* Assignment: IDENT '=' expression (single '=' only). */
    size_t save = p.pos;
    int is_assign = 0;
    char name[64] = "";
    if (cident_start((unsigned char)p.s[p.pos])) {
        if (c_read_ident(&p, name, sizeof(name))) {
            cskip(&p);
            if (p.pos < p.len && p.s[p.pos] == '=' &&
                (p.pos + 1 >= p.len || p.s[p.pos + 1] != '=')) {
                is_assign = 1;
                p.pos++;
            }
        }
        if (p.failed) return -1;
    }
    if (is_assign) {
        if (strlen(name) >= CALC_NAME_MAX) {
            cderr(&p, "variable name is too long (max %d characters)", CALC_NAME_MAX - 1);
            return -1;
        }
        if (calc_is_reserved(name)) {
            cderr(&p, "cannot assign to reserved name '%s'", name);
            return -1;
        }
        double v = 0.0;
        if (c_parse_or(&p, &v) != 0) return -1;
        cskip(&p);
        if (p.pos < p.len) { cderr(&p, "unexpected trailing text near '%.12s'", p.s + p.pos); return -1; }
        if (out) {
            out->value = v;
            out->assigned = 1;
            snprintf(out->assign_name, sizeof(out->assign_name), "%.*s",
                     (int)(sizeof(out->assign_name) - 1), name);
        }
        return 0;
    }
    p.pos = save;
    double v = 0.0;
    if (c_parse_or(&p, &v) != 0) return -1;
    cskip(&p);
    if (p.pos < p.len) { cderr(&p, "unexpected trailing text near '%.12s'", p.s + p.pos); return -1; }
    if (out) out->value = v;
    return 0;
}

int calc_format_radix(double v, int base, char *out, size_t cap)
{
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    if (base < 2 || base > 36) return -1;
    if (base == 10) { calc_format_number(v, out, cap); return 0; }
    if (!isfinite(v) || v != trunc(v) || fabs(v) > 9007199254740992.0) return -1;
    long long iv = (long long)v;
    int neg = iv < 0;
    unsigned long long u = neg ? (unsigned long long)(-iv) : (unsigned long long)iv;
    static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    char rev[72];
    int n = 0;
    do { rev[n++] = digits[u % (unsigned)base]; u /= (unsigned)base; } while (u && n < (int)sizeof(rev));
    const char *prefix = base == 2 ? "0b" : (base == 8 ? "0o" : (base == 16 ? "0x" : ""));
    size_t need = strlen(prefix) + (size_t)n + (size_t)neg + 1;
    if (need > cap) return -1;
    char *p = out;
    if (neg) *p++ = '-';
    while (*prefix) *p++ = *prefix++;
    while (n) *p++ = rev[--n];
    *p = '\0';
    return 0;
}

static char *rpn_dup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *r = (char *)malloc(n);
    if (r) memcpy(r, s, n);
    return r;
}

int calc_eval_rpn(const char *expr, CalcResult *out, char *err, size_t errcap)
{
    if (out) memset(out, 0, sizeof(*out));
    if (err && errcap) err[0] = '\0';
    if (!expr) { snprintf(err, errcap, "empty RPN expression"); return -1; }
    size_t elen = strlen(expr);
    char *work = (char *)malloc(elen * 4 + 512);
    if (!work) { snprintf(err, errcap, "out of memory"); return -1; }
    char *stack[128];
    int sp = 0;
    const char *p = expr;
    int failed = 0;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        const char *st = p;
        while (*p && !isspace((unsigned char)*p)) p++;
        size_t n = (size_t)(p - st);
        char tok[160];
        if (n >= sizeof(tok)) { snprintf(err, errcap, "RPN token is too long"); failed = 1; break; }
        memcpy(tok, st, n); tok[n] = '\0';
        int binary = !strcmp(tok, "+") || !strcmp(tok, "-") || !strcmp(tok, "*") ||
                     !strcmp(tok, "/") || !strcmp(tok, "%") || !strcmp(tok, "^") ||
                     !strcmp(tok, "&") || !strcmp(tok, "|") || !strcmp(tok, "<<") ||
                     !strcmp(tok, ">>") || !strcmp(tok, "xor") || !strcmp(tok, "bxor");
        int unary = !strcmp(tok, "~") || !strcmp(tok, "!") || !strcmp(tok, "neg");
        if (binary) {
            if (sp < 2) { snprintf(err, errcap, "RPN stack underflow at '%s'", tok); failed = 1; break; }
            char *b = stack[--sp], *a = stack[--sp];
            if (!strcmp(tok, "xor") || !strcmp(tok, "bxor")) {
                size_t need = strlen(a) + strlen(b) + 16;
                char *v = (char *)malloc(need);
                if (!v) failed = 1;
                else { snprintf(v, need, "xor(%s,%s)", a, b); stack[sp++] = v; }
            } else {
                size_t need = strlen(a) + strlen(b) + 8;
                char *v = (char *)malloc(need);
                if (!v) failed = 1;
                else { snprintf(v, need, "(%s%s%s)", a, tok, b); stack[sp++] = v; }
            }
            free(a); free(b);
            if (failed) { snprintf(err, errcap, "out of memory"); break; }
        } else if (unary) {
            if (sp < 1) { snprintf(err, errcap, "RPN stack underflow at '%s'", tok); failed = 1; break; }
            char *a = stack[--sp];
            size_t need = strlen(a) + 8;
            char *v = (char *)malloc(need);
            if (!v) { free(a); snprintf(err, errcap, "out of memory"); failed = 1; break; }
            if (!strcmp(tok, "neg")) snprintf(v, need, "(-%s)", a);
            else snprintf(v, need, "(%s%s)", tok, a);
            free(a); stack[sp++] = v;
        } else {
            if (sp >= (int)(sizeof(stack) / sizeof(stack[0]))) {
                snprintf(err, errcap, "RPN stack is too deep"); failed = 1; break;
            }
            stack[sp] = rpn_dup(tok);
            if (!stack[sp]) { snprintf(err, errcap, "out of memory"); failed = 1; break; }
            sp++;
        }
    }
    if (!failed && sp == 0) { snprintf(err, errcap, "empty RPN expression"); failed = 1; }
    if (!failed && sp != 1) { snprintf(err, errcap, "RPN expression left %d values on the stack", sp); failed = 1; }
    if (!failed) {
        snprintf(work, elen * 4 + 512, "%s", stack[0]);
        if (calc_eval(work, NULL, 0, 0.0, out, err, errcap) != 0) failed = 1;
    }
    for (int i = 0; i < sp; i++) free(stack[i]);
    free(work);
    return failed ? -1 : 0;
}

/* ------------------------------------------------------------------ */
/* Units tables                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *name;
    const char *symbol;
    int dim;
    double factor;
    double offset;
} UnitDef;

#define UF_F 0.55555555555555555556
#define UF_FO 255.3722222222222

static const UnitDef UNITS[] = {
    /* length (base m) */
    { "m", "m", UDIM_LEN, 1.0, 0.0 },
    { "meter", "m", UDIM_LEN, 1.0, 0.0 },
    { "meters", "m", UDIM_LEN, 1.0, 0.0 },
    { "metre", "m", UDIM_LEN, 1.0, 0.0 },
    { "metres", "m", UDIM_LEN, 1.0, 0.0 },
    { "mm", "mm", UDIM_LEN, 0.001, 0.0 },
    { "millimeter", "mm", UDIM_LEN, 0.001, 0.0 },
    { "millimeters", "mm", UDIM_LEN, 0.001, 0.0 },
    { "cm", "cm", UDIM_LEN, 0.01, 0.0 },
    { "centimeter", "cm", UDIM_LEN, 0.01, 0.0 },
    { "centimeters", "cm", UDIM_LEN, 0.01, 0.0 },
    { "km", "km", UDIM_LEN, 1000.0, 0.0 },
    { "kilometer", "km", UDIM_LEN, 1000.0, 0.0 },
    { "kilometers", "km", UDIM_LEN, 1000.0, 0.0 },
    { "kilometre", "km", UDIM_LEN, 1000.0, 0.0 },
    { "in", "in", UDIM_LEN, 0.0254, 0.0 },
    { "inch", "in", UDIM_LEN, 0.0254, 0.0 },
    { "inches", "in", UDIM_LEN, 0.0254, 0.0 },
    { "ft", "ft", UDIM_LEN, 0.3048, 0.0 },
    { "foot", "ft", UDIM_LEN, 0.3048, 0.0 },
    { "feet", "ft", UDIM_LEN, 0.3048, 0.0 },
    { "yd", "yd", UDIM_LEN, 0.9144, 0.0 },
    { "yard", "yd", UDIM_LEN, 0.9144, 0.0 },
    { "yards", "yd", UDIM_LEN, 0.9144, 0.0 },
    { "mi", "mi", UDIM_LEN, 1609.344, 0.0 },
    { "mile", "mi", UDIM_LEN, 1609.344, 0.0 },
    { "miles", "mi", UDIM_LEN, 1609.344, 0.0 },
    { "nmi", "nmi", UDIM_LEN, 1852.0, 0.0 },
    { "nauticalmile", "nmi", UDIM_LEN, 1852.0, 0.0 },
    { "nauticalmiles", "nmi", UDIM_LEN, 1852.0, 0.0 },
    /* mass (base kg) */
    { "mg", "mg", UDIM_MASS, 1e-6, 0.0 },
    { "g", "g", UDIM_MASS, 0.001, 0.0 },
    { "gram", "g", UDIM_MASS, 0.001, 0.0 },
    { "grams", "g", UDIM_MASS, 0.001, 0.0 },
    { "kg", "kg", UDIM_MASS, 1.0, 0.0 },
    { "kilogram", "kg", UDIM_MASS, 1.0, 0.0 },
    { "kilograms", "kg", UDIM_MASS, 1.0, 0.0 },
    { "t", "t", UDIM_MASS, 1000.0, 0.0 },
    { "tonne", "t", UDIM_MASS, 1000.0, 0.0 },
    { "tonnes", "t", UDIM_MASS, 1000.0, 0.0 },
    { "oz", "oz", UDIM_MASS, 0.028349523125, 0.0 },
    { "ounce", "oz", UDIM_MASS, 0.028349523125, 0.0 },
    { "ounces", "oz", UDIM_MASS, 0.028349523125, 0.0 },
    { "lb", "lb", UDIM_MASS, 0.45359237, 0.0 },
    { "lbs", "lb", UDIM_MASS, 0.45359237, 0.0 },
    { "pound", "lb", UDIM_MASS, 0.45359237, 0.0 },
    { "pounds", "lb", UDIM_MASS, 0.45359237, 0.0 },
    { "st", "st", UDIM_MASS, 6.35029318, 0.0 },
    { "stone", "st", UDIM_MASS, 6.35029318, 0.0 },
    { "stones", "st", UDIM_MASS, 6.35029318, 0.0 },
    /* time (base s) */
    { "ms", "ms", UDIM_TIME, 0.001, 0.0 },
    { "millisecond", "ms", UDIM_TIME, 0.001, 0.0 },
    { "milliseconds", "ms", UDIM_TIME, 0.001, 0.0 },
    { "s", "s", UDIM_TIME, 1.0, 0.0 },
    { "sec", "s", UDIM_TIME, 1.0, 0.0 },
    { "secs", "s", UDIM_TIME, 1.0, 0.0 },
    { "second", "s", UDIM_TIME, 1.0, 0.0 },
    { "seconds", "s", UDIM_TIME, 1.0, 0.0 },
    { "min", "min", UDIM_TIME, 60.0, 0.0 },
    { "minute", "min", UDIM_TIME, 60.0, 0.0 },
    { "minutes", "min", UDIM_TIME, 60.0, 0.0 },
    { "h", "h", UDIM_TIME, 3600.0, 0.0 },
    { "hr", "h", UDIM_TIME, 3600.0, 0.0 },
    { "hrs", "h", UDIM_TIME, 3600.0, 0.0 },
    { "hour", "h", UDIM_TIME, 3600.0, 0.0 },
    { "hours", "h", UDIM_TIME, 3600.0, 0.0 },
    { "d", "d", UDIM_TIME, 86400.0, 0.0 },
    { "day", "d", UDIM_TIME, 86400.0, 0.0 },
    { "days", "d", UDIM_TIME, 86400.0, 0.0 },
    { "week", "week", UDIM_TIME, 604800.0, 0.0 },
    { "weeks", "week", UDIM_TIME, 604800.0, 0.0 },
    { "month", "month", UDIM_TIME, 2629800.0, 0.0 },
    { "months", "month", UDIM_TIME, 2629800.0, 0.0 },
    { "mo", "month", UDIM_TIME, 2629800.0, 0.0 },
    { "year", "yr", UDIM_TIME, 31557600.0, 0.0 },
    { "years", "yr", UDIM_TIME, 31557600.0, 0.0 },
    { "yr", "yr", UDIM_TIME, 31557600.0, 0.0 },
    { "yrs", "yr", UDIM_TIME, 31557600.0, 0.0 },
    /* temperature (base K, affine) */
    { "C", "C", UDIM_TEMP, 1.0, 273.15 },
    { "celsius", "C", UDIM_TEMP, 1.0, 273.15 },
    { "degC", "C", UDIM_TEMP, 1.0, 273.15 },
    { "F", "F", UDIM_TEMP, UF_F, UF_FO },
    { "fahrenheit", "F", UDIM_TEMP, UF_F, UF_FO },
    { "degF", "F", UDIM_TEMP, UF_F, UF_FO },
    { "K", "K", UDIM_TEMP, 1.0, 0.0 },
    { "kelvin", "K", UDIM_TEMP, 1.0, 0.0 },
    { "R", "R", UDIM_TEMP, UF_F, 0.0 },
    { "rankine", "R", UDIM_TEMP, UF_F, 0.0 },
    /* information (base byte) */
    { "bit", "bit", UDIM_INFO, 0.125, 0.0 },
    { "bits", "bit", UDIM_INFO, 0.125, 0.0 },
    { "b", "bit", UDIM_INFO, 0.125, 0.0 },
    { "B", "B", UDIM_INFO, 1.0, 0.0 },
    { "byte", "B", UDIM_INFO, 1.0, 0.0 },
    { "bytes", "B", UDIM_INFO, 1.0, 0.0 },
    { "KB", "KB", UDIM_INFO, 1e3, 0.0 },
    { "MB", "MB", UDIM_INFO, 1e6, 0.0 },
    { "GB", "GB", UDIM_INFO, 1e9, 0.0 },
    { "TB", "TB", UDIM_INFO, 1e12, 0.0 },
    { "KiB", "KiB", UDIM_INFO, 1024.0, 0.0 },
    { "MiB", "MiB", UDIM_INFO, 1048576.0, 0.0 },
    { "GiB", "GiB", UDIM_INFO, 1073741824.0, 0.0 },
    { "TiB", "TiB", UDIM_INFO, 1099511627776.0, 0.0 },
    /* area (base m2) */
    { "m2", "m2", UDIM_AREA, 1.0, 0.0 },
    { "sqm", "m2", UDIM_AREA, 1.0, 0.0 },
    { "squaremeter", "m2", UDIM_AREA, 1.0, 0.0 },
    { "squaremeters", "m2", UDIM_AREA, 1.0, 0.0 },
    { "cm2", "cm2", UDIM_AREA, 1e-4, 0.0 },
    { "sqcm", "cm2", UDIM_AREA, 1e-4, 0.0 },
    { "km2", "km2", UDIM_AREA, 1e6, 0.0 },
    { "sqkm", "km2", UDIM_AREA, 1e6, 0.0 },
    { "ha", "ha", UDIM_AREA, 10000.0, 0.0 },
    { "hectare", "ha", UDIM_AREA, 10000.0, 0.0 },
    { "hectares", "ha", UDIM_AREA, 10000.0, 0.0 },
    { "acre", "acre", UDIM_AREA, 4046.8564224, 0.0 },
    { "acres", "acre", UDIM_AREA, 4046.8564224, 0.0 },
    { "sqft", "sqft", UDIM_AREA, 0.09290304, 0.0 },
    { "ft2", "sqft", UDIM_AREA, 0.09290304, 0.0 },
    { "sqmi", "sqmi", UDIM_AREA, 2589988.110336, 0.0 },
    { "mi2", "sqmi", UDIM_AREA, 2589988.110336, 0.0 },
    { "sqyd", "sqyd", UDIM_AREA, 0.83612736, 0.0 },
    { "yd2", "sqyd", UDIM_AREA, 0.83612736, 0.0 },
    /* volume (base m3) */
    { "m3", "m3", UDIM_VOL, 1.0, 0.0 },
    { "cbm", "m3", UDIM_VOL, 1.0, 0.0 },
    { "L", "L", UDIM_VOL, 0.001, 0.0 },
    { "l", "L", UDIM_VOL, 0.001, 0.0 },
    { "liter", "L", UDIM_VOL, 0.001, 0.0 },
    { "liters", "L", UDIM_VOL, 0.001, 0.0 },
    { "litre", "L", UDIM_VOL, 0.001, 0.0 },
    { "litres", "L", UDIM_VOL, 0.001, 0.0 },
    { "mL", "mL", UDIM_VOL, 1e-6, 0.0 },
    { "ml", "mL", UDIM_VOL, 1e-6, 0.0 },
    { "milliliter", "mL", UDIM_VOL, 1e-6, 0.0 },
    { "millilitre", "mL", UDIM_VOL, 1e-6, 0.0 },
    { "gal", "gal", UDIM_VOL, 0.003785411784, 0.0 },
    { "gallon", "gal", UDIM_VOL, 0.003785411784, 0.0 },
    { "gallons", "gal", UDIM_VOL, 0.003785411784, 0.0 },
    { "qt", "qt", UDIM_VOL, 0.000946352946, 0.0 },
    { "quart", "qt", UDIM_VOL, 0.000946352946, 0.0 },
    { "quarts", "qt", UDIM_VOL, 0.000946352946, 0.0 },
    { "pt", "pt", UDIM_VOL, 0.000473176473, 0.0 },
    { "pint", "pt", UDIM_VOL, 0.000473176473, 0.0 },
    { "pints", "pt", UDIM_VOL, 0.000473176473, 0.0 },
    { "cup", "cup", UDIM_VOL, 0.0002365882365, 0.0 },
    { "cups", "cup", UDIM_VOL, 0.0002365882365, 0.0 },
    { "floz", "floz", UDIM_VOL, 0.0000295735295625, 0.0 },
    /* speed (base m/s) */
    { "m/s", "m/s", UDIM_SPEED, 1.0, 0.0 },
    { "mps", "m/s", UDIM_SPEED, 1.0, 0.0 },
    { "km/h", "km/h", UDIM_SPEED, 0.27777777777777777778, 0.0 },
    { "kph", "km/h", UDIM_SPEED, 0.27777777777777777778, 0.0 },
    { "mi/h", "mi/h", UDIM_SPEED, 0.44704, 0.0 },
    { "mph", "mi/h", UDIM_SPEED, 0.44704, 0.0 },
    { "ft/s", "ft/s", UDIM_SPEED, 0.3048, 0.0 },
    { "kn", "kn", UDIM_SPEED, 0.51444444444444444444, 0.0 },
    { "knot", "kn", UDIM_SPEED, 0.51444444444444444444, 0.0 },
    { "knots", "kn", UDIM_SPEED, 0.51444444444444444444, 0.0 },
    /* angle (base rad) */
    { "rad", "rad", UDIM_ANGLE, 1.0, 0.0 },
    { "radian", "rad", UDIM_ANGLE, 1.0, 0.0 },
    { "radians", "rad", UDIM_ANGLE, 1.0, 0.0 },
    { "deg", "deg", UDIM_ANGLE, CALC_PI / 180.0, 0.0 },
    { "degree", "deg", UDIM_ANGLE, CALC_PI / 180.0, 0.0 },
    { "degrees", "deg", UDIM_ANGLE, CALC_PI / 180.0, 0.0 },
    { "grad", "grad", UDIM_ANGLE, CALC_PI / 200.0, 0.0 },
    { "gradian", "grad", UDIM_ANGLE, CALC_PI / 200.0, 0.0 },
    { "gradians", "grad", UDIM_ANGLE, CALC_PI / 200.0, 0.0 },
    { "turn", "turn", UDIM_ANGLE, 2.0 * CALC_PI, 0.0 },
    { "turns", "turn", UDIM_ANGLE, 2.0 * CALC_PI, 0.0 },
    /* pressure (base Pa) */
    { "Pa", "Pa", UDIM_PRESS, 1.0, 0.0 },
    { "pascal", "Pa", UDIM_PRESS, 1.0, 0.0 },
    { "pascals", "Pa", UDIM_PRESS, 1.0, 0.0 },
    { "kPa", "kPa", UDIM_PRESS, 1000.0, 0.0 },
    { "MPa", "MPa", UDIM_PRESS, 1e6, 0.0 },
    { "bar", "bar", UDIM_PRESS, 1e5, 0.0 },
    { "mbar", "mbar", UDIM_PRESS, 100.0, 0.0 },
    { "atm", "atm", UDIM_PRESS, 101325.0, 0.0 },
    { "psi", "psi", UDIM_PRESS, 6894.757293168361, 0.0 },
    { "mmHg", "mmHg", UDIM_PRESS, 133.322387415, 0.0 },
    { "torr", "torr", UDIM_PRESS, 133.32236842105263, 0.0 },
    /* energy (base J) */
    { "J", "J", UDIM_ENERGY, 1.0, 0.0 },
    { "joule", "J", UDIM_ENERGY, 1.0, 0.0 },
    { "joules", "J", UDIM_ENERGY, 1.0, 0.0 },
    { "kJ", "kJ", UDIM_ENERGY, 1000.0, 0.0 },
    { "MJ", "MJ", UDIM_ENERGY, 1e6, 0.0 },
    { "cal", "cal", UDIM_ENERGY, 4.184, 0.0 },
    { "calorie", "cal", UDIM_ENERGY, 4.184, 0.0 },
    { "calories", "cal", UDIM_ENERGY, 4.184, 0.0 },
    { "kcal", "kcal", UDIM_ENERGY, 4184.0, 0.0 },
    { "Wh", "Wh", UDIM_ENERGY, 3600.0, 0.0 },
    { "kWh", "kWh", UDIM_ENERGY, 3.6e6, 0.0 },
    { "BTU", "BTU", UDIM_ENERGY, 1055.05585262, 0.0 },
    /* power (base W) */
    { "W", "W", UDIM_POWER, 1.0, 0.0 },
    { "watt", "W", UDIM_POWER, 1.0, 0.0 },
    { "watts", "W", UDIM_POWER, 1.0, 0.0 },
    { "kW", "kW", UDIM_POWER, 1000.0, 0.0 },
    { "MW", "MW", UDIM_POWER, 1e6, 0.0 },
    { "GW", "GW", UDIM_POWER, 1e9, 0.0 },
    { "hp", "hp", UDIM_POWER, 745.69987158227022, 0.0 },
    /* force (base N) */
    { "N", "N", UDIM_FORCE, 1.0, 0.0 },
    { "newton", "N", UDIM_FORCE, 1.0, 0.0 },
    { "newtons", "N", UDIM_FORCE, 1.0, 0.0 },
    { "kN", "kN", UDIM_FORCE, 1000.0, 0.0 },
    { "lbf", "lbf", UDIM_FORCE, 4.4482216152605, 0.0 },
    { "kgf", "kgf", UDIM_FORCE, 9.80665, 0.0 },
    /* frequency (base Hz) */
    { "Hz", "Hz", UDIM_FREQ, 1.0, 0.0 },
    { "hertz", "Hz", UDIM_FREQ, 1.0, 0.0 },
    { "kHz", "kHz", UDIM_FREQ, 1000.0, 0.0 },
    { "MHz", "MHz", UDIM_FREQ, 1e6, 0.0 },
    { "GHz", "GHz", UDIM_FREQ, 1e9, 0.0 }
};

static const int UNIT_COUNT = (int)(sizeof(UNITS) / sizeof(UNITS[0]));

static const UnitDef *unit_find(const char *name)
{
    if (!name || !name[0]) return NULL;
    for (int i = 0; i < UNIT_COUNT; i++)
        if (!strcmp(UNITS[i].name, name)) return &UNITS[i];
    return NULL;
}

const char *units_dim_name(int dim)
{
    switch (dim) {
    case UDIM_LEN: return "length";
    case UDIM_MASS: return "mass";
    case UDIM_TIME: return "time";
    case UDIM_TEMP: return "temperature";
    case UDIM_INFO: return "information";
    case UDIM_AREA: return "area";
    case UDIM_VOL: return "volume";
    case UDIM_SPEED: return "speed";
    case UDIM_ANGLE: return "angle";
    case UDIM_PRESS: return "pressure";
    case UDIM_ENERGY: return "energy";
    case UDIM_POWER: return "power";
    case UDIM_FORCE: return "force";
    case UDIM_FREQ: return "frequency";
    default: return "unknown";
    }
}

const char *units_dim_base(int dim)
{
    switch (dim) {
    case UDIM_LEN: return "m";
    case UDIM_MASS: return "kg";
    case UDIM_TIME: return "s";
    case UDIM_TEMP: return "K";
    case UDIM_INFO: return "byte";
    case UDIM_AREA: return "m2";
    case UDIM_VOL: return "m3";
    case UDIM_SPEED: return "m/s";
    case UDIM_ANGLE: return "rad";
    case UDIM_PRESS: return "Pa";
    case UDIM_ENERGY: return "J";
    case UDIM_POWER: return "W";
    case UDIM_FORCE: return "N";
    case UDIM_FREQ: return "Hz";
    default: return "?";
    }
}

/* ------------------------------------------------------------------ */
/* Units parser                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *s;
    size_t len, pos;
    char *err;
    size_t errcap;
    int failed;
} UP;

typedef struct {
    int has_unit;
    int dim;
    const UnitDef *unit;
    double base;
} UVal;

static void uderr(UP *p, const char *fmt, ...)
{
    if (p->failed) return;
    p->failed = 1;
    if (!p->err || p->errcap == 0) return;
    char msg[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    snprintf(p->err, p->errcap, "%s", msg);
}

static void uskip(UP *p)
{
    while (p->pos < p->len && isspace((unsigned char)p->s[p->pos])) p->pos++;
}

static int u_parse_number(UP *p, double *out)
{
    uskip(p);
    size_t start = p->pos;
    int digits = 0;
    while (p->pos < p->len && isdigit((unsigned char)p->s[p->pos])) { p->pos++; digits++; }
    if (p->pos < p->len && p->s[p->pos] == '.') {
        p->pos++;
        while (p->pos < p->len && isdigit((unsigned char)p->s[p->pos])) { p->pos++; digits++; }
    }
    if (!digits) { uderr(p, "expected a number"); return -1; }
    if (p->pos < p->len && (p->s[p->pos] == 'e' || p->s[p->pos] == 'E')) {
        p->pos++;
        if (p->pos < p->len && (p->s[p->pos] == '+' || p->s[p->pos] == '-')) p->pos++;
        if (p->pos >= p->len || !isdigit((unsigned char)p->s[p->pos])) {
            uderr(p, "invalid number: exponent needs digits");
            return -1;
        }
        while (p->pos < p->len && isdigit((unsigned char)p->s[p->pos])) p->pos++;
    }
    size_t n = p->pos - start;
    if (n >= 128) { uderr(p, "number is too long"); return -1; }
    char buf[128];
    memcpy(buf, p->s + start, n);
    buf[n] = '\0';
    char *end = NULL;
    double v = strtod(buf, &end);
    if (!end || *end != '\0') { uderr(p, "invalid number"); return -1; }
    if (!isfinite(v)) { uderr(p, "number is out of range"); return -1; }
    *out = v;
    return 0;
}

static int u_read_unit(UP *p, char *out, size_t cap)
{
    uskip(p);
    if (p->pos >= p->len || !isalpha((unsigned char)p->s[p->pos])) return 0;
    size_t start = p->pos;
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->s[p->pos];
        if (isalpha(c) || isdigit(c) || c == '/') p->pos++;
        else break;
    }
    size_t n = p->pos - start;
    if (n >= cap) { uderr(p, "unit name is too long"); return 0; }
    memcpy(out, p->s + start, n);
    out[n] = '\0';
    return 1;
}

static int u_to_word(UP *p, const char *word)
{
    size_t n = strlen(word);
    if (p->pos + n > p->len) return 0;
    if (strncasecmp(p->s + p->pos, word, n) != 0) return 0;
    if (p->pos + n < p->len) {
        unsigned char c = (unsigned char)p->s[p->pos + n];
        if (isalnum(c) || c == '_' || c == '/') return 0;
    }
    return 1;
}

static int u_parse_addsub(UP *p, UVal *out);

static int u_parse_factor(UP *p, UVal *out)
{
    uskip(p);
    int sign = 1;
    while (p->pos < p->len && (p->s[p->pos] == '+' || p->s[p->pos] == '-')) {
        if (p->s[p->pos] == '-') sign = -sign;
        p->pos++;
        uskip(p);
    }
    double num = 0.0;
    if (u_parse_number(p, &num) != 0) return -1;
    num *= (double)sign;
    size_t save = p->pos;
    uskip(p);
    char uname[32] = "";
    int has = 0;
    if (p->pos < p->len && isalpha((unsigned char)p->s[p->pos])) {
        if (!u_read_unit(p, uname, sizeof(uname))) return -1;
        has = 1;
    } else {
        p->pos = save;
    }
    memset(out, 0, sizeof(*out));
    if (!has) {
        out->has_unit = 0;
        out->dim = 0;
        out->unit = NULL;
        out->base = num;
        return 0;
    }
    const UnitDef *u = unit_find(uname);
    if (!u) { uderr(p, "unknown unit '%s'", uname); return -1; }
    out->has_unit = 1;
    out->dim = u->dim;
    out->unit = u;
    out->base = u->dim == UDIM_TEMP ? num * u->factor + u->offset : num * u->factor;
    if (!isfinite(out->base)) { uderr(p, "result is not finite"); return -1; }
    return 0;
}

static int u_parse_term(UP *p, UVal *out)
{
    UVal a;
    if (u_parse_factor(p, &a) != 0) return -1;
    for (;;) {
        uskip(p);
        if (p->pos >= p->len) break;
        char op = p->s[p->pos];
        if (op != '*' && op != '/') break;
        p->pos++;
        UVal b;
        if (u_parse_factor(p, &b) != 0) return -1;
        UVal r;
        memset(&r, 0, sizeof(r));
        if (op == '*') {
            if (a.has_unit && b.has_unit) {
                uderr(p, "cannot multiply two quantities (compound units are not supported)");
                return -1;
            }
            if (!a.has_unit && !b.has_unit) {
                r.has_unit = 0;
                r.base = a.base * b.base;
            } else {
                UVal q = a.has_unit ? a : b;
                double s = a.has_unit ? b.base : a.base;
                if (q.dim == UDIM_TEMP) {
                    uderr(p, "temperature arithmetic is not supported (convert instead)");
                    return -1;
                }
                r = q;
                r.base = q.base * s;
            }
        } else {
            if (b.has_unit) { uderr(p, "cannot divide by a quantity"); return -1; }
            if (b.base == 0.0) { uderr(p, "division by zero"); return -1; }
            if (!a.has_unit) {
                r.has_unit = 0;
                r.base = a.base / b.base;
            } else {
                if (a.dim == UDIM_TEMP) {
                    uderr(p, "temperature arithmetic is not supported (convert instead)");
                    return -1;
                }
                r = a;
                r.base = a.base / b.base;
            }
        }
        if (!isfinite(r.base)) { uderr(p, "result is not finite"); return -1; }
        a = r;
    }
    *out = a;
    return 0;
}

static int u_parse_addsub(UP *p, UVal *out)
{
    UVal a;
    if (u_parse_term(p, &a) != 0) return -1;
    for (;;) {
        uskip(p);
        if (p->pos >= p->len) break;
        char op = p->s[p->pos];
        if (op != '+' && op != '-') break;
        p->pos++;
        UVal b;
        if (u_parse_term(p, &b) != 0) return -1;
        if (!a.has_unit && !b.has_unit) {
            a.base = op == '+' ? a.base + b.base : a.base - b.base;
        } else if (a.has_unit && b.has_unit) {
            if (a.dim != b.dim) {
                uderr(p, "incompatible units: %s and %s", units_dim_name(a.dim),
                      units_dim_name(b.dim));
                return -1;
            }
            if (a.dim == UDIM_TEMP) {
                uderr(p, "temperature arithmetic is not supported (convert instead)");
                return -1;
            }
            a.base = op == '+' ? a.base + b.base : a.base - b.base;
        } else {
            uderr(p, "cannot combine a plain number with a quantity");
            return -1;
        }
        if (!isfinite(a.base)) { uderr(p, "result is not finite"); return -1; }
    }
    *out = a;
    return 0;
}

static double u_display_value(const UVal *v, const UnitDef *u)
{
    if (!u) return v->base;
    if (v->dim == UDIM_TEMP) return (v->base - u->offset) / u->factor;
    return v->base / u->factor;
}

int units_eval(const char *expr, UResult *out, char *err, size_t errcap)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!expr) { if (err && errcap) snprintf(err, errcap, "no expression"); return -1; }
    UP p;
    memset(&p, 0, sizeof(p));
    p.s = expr;
    p.len = strlen(expr);
    p.err = err;
    p.errcap = errcap;
    if (err && errcap) err[0] = '\0';
    uskip(&p);
    if (p.pos >= p.len) { uderr(&p, "empty expression"); return -1; }
    UVal v;
    if (u_parse_addsub(&p, &v) != 0) return -1;
    uskip(&p);
    if (u_to_word(&p, "to")) {
        p.pos += 2;
        uskip(&p);
        if (!v.has_unit) { uderr(&p, "a quantity with a unit is required before 'to'"); return -1; }
        char tname[32];
        if (!u_read_unit(&p, tname, sizeof(tname))) {
            if (!p.failed) uderr(&p, "expected a unit after 'to'");
            return -1;
        }
        const UnitDef *t = unit_find(tname);
        if (!t) { uderr(&p, "unknown unit '%s'", tname); return -1; }
        if (t->dim != v.dim) {
            uderr(&p, "cannot convert %s to %s", units_dim_name(v.dim), units_dim_name(t->dim));
            return -1;
        }
        uskip(&p);
        if (p.pos < p.len) { uderr(&p, "unexpected text after conversion"); return -1; }
        if (out) {
            out->has_unit = 1;
            out->dim = v.dim;
            out->base = v.base;
            out->value = u_display_value(&v, t);
            snprintf(out->unit, sizeof(out->unit), "%s", t->symbol);
            if (!isfinite(out->value)) { uderr(&p, "result is not finite"); return -1; }
        }
        return 0;
    }
    if (p.pos < p.len) { uderr(&p, "unexpected trailing text near '%.12s'", p.s + p.pos); return -1; }
    if (out) {
        out->has_unit = v.has_unit;
        out->dim = v.dim;
        out->base = v.base;
        if (v.has_unit) {
            out->value = u_display_value(&v, v.unit);
            snprintf(out->unit, sizeof(out->unit), "%s", v.unit->symbol);
        } else {
            out->value = v.base;
            out->unit[0] = '\0';
        }
        if (!isfinite(out->value)) { uderr(&p, "result is not finite"); return -1; }
    }
    return 0;
}

void units_format_result(const UResult *r, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!r) { snprintf(out, cap, "?"); return; }
    char num[80];
    calc_format_number(r->value, num, sizeof(num));
    if (r->has_unit) snprintf(out, cap, "%s %s", num, r->unit);
    else snprintf(out, cap, "%s", num);
}
