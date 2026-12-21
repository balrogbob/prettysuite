/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_fsutil.c - test/[, expr, basename, dirname, realpath, readlink, pwd. */
#define _GNU_SOURCE
#include "pb.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#if defined(__ANDOC_WINDOWS__)
#define PB_WINDOWS 1
#else
#define PB_WINDOWS 0
#endif

/* ------------------------------------------------------------------ */
/* test / [                                                            */
/* ------------------------------------------------------------------ */

typedef struct {
    char **args;
    int n;
    int pos;
    int err;
} TestParser;

static int test_is_unary(const char *op)
{
    static const char *const ops[] = { "-n", "-z", "-e", "-a", "-f", "-d", "-r", "-w",
        "-x", "-s", "-L", "-h", "-p", "-S", "-b", "-c", "-u", "-g", "-k", "-O", "-G",
        "-t", "-v", "-R", NULL };
    for (int i = 0; ops[i]; i++) if (!strcmp(op, ops[i])) return 1;
    return 0;
}

static int test_is_binary(const char *op)
{
    static const char *const ops[] = { "=", "==", "!=", "<", ">", "-eq", "-ne", "-lt",
        "-le", "-gt", "-ge", "-nt", "-ot", "-ef", NULL };
    for (int i = 0; ops[i]; i++) if (!strcmp(op, ops[i])) return 1;
    return 0;
}

static int test_unary(TestParser *p, const char *op, const char *arg)
{
    struct stat st;
    int have = 0;
    if (!strcmp(op, "-n")) return arg[0] != '\0';
    if (!strcmp(op, "-z")) return arg[0] == '\0';
    if (!strcmp(op, "-L") || !strcmp(op, "-h")) {
        return lstat(arg, &st) == 0 && S_ISLNK(st.st_mode);
    }
    if (!strcmp(op, "-e") || !strcmp(op, "-a")) return stat(arg, &st) == 0;
    if (!strcmp(op, "-f")) { have = stat(arg, &st) == 0; return have && S_ISREG(st.st_mode); }
    if (!strcmp(op, "-d")) { have = stat(arg, &st) == 0; return have && S_ISDIR(st.st_mode); }
    if (!strcmp(op, "-r")) return access(arg, R_OK) == 0;
    if (!strcmp(op, "-w")) return access(arg, W_OK) == 0;
    if (!strcmp(op, "-x")) return access(arg, X_OK) == 0;
    if (!strcmp(op, "-s")) { have = stat(arg, &st) == 0; return have && st.st_size > 0; }
    if (!strcmp(op, "-p")) { have = stat(arg, &st) == 0; return have && S_ISFIFO(st.st_mode); }
    if (!strcmp(op, "-S")) { have = stat(arg, &st) == 0; return have && S_ISSOCK(st.st_mode); }
    if (!strcmp(op, "-b")) { have = stat(arg, &st) == 0; return have && S_ISBLK(st.st_mode); }
    if (!strcmp(op, "-c")) { have = stat(arg, &st) == 0; return have && S_ISCHR(st.st_mode); }
    if (!strcmp(op, "-u")) { have = stat(arg, &st) == 0; return have && (st.st_mode & S_ISUID) != 0; }
    if (!strcmp(op, "-g")) { have = stat(arg, &st) == 0; return have && (st.st_mode & S_ISGID) != 0; }
    if (!strcmp(op, "-k")) { have = stat(arg, &st) == 0; return have && (st.st_mode & S_ISVTX) != 0; }
    if (!strcmp(op, "-O")) { have = stat(arg, &st) == 0; return have && st.st_uid == geteuid(); }
    if (!strcmp(op, "-G")) { have = stat(arg, &st) == 0; return have && st.st_gid == getegid(); }
    if (!strcmp(op, "-t")) {
        long long fd = 0;
        if (pb_parse_ll(arg, &fd) != 0) {
            pb_err("integer expression expected: %s", arg);
            p->err = 1;
            return 0;
        }
        return isatty((int)fd);
    }
    if (!strcmp(op, "-v")) return getenv(arg) != NULL; /* best-effort shell-var analogue */
    if (!strcmp(op, "-R")) return 0;
    return 0;
}

static int test_binary(TestParser *p, const char *left, const char *op, const char *right)
{
    if (!strcmp(op, "=") || !strcmp(op, "==")) return strcmp(left, right) == 0;
    if (!strcmp(op, "!=")) return strcmp(left, right) != 0;
    if (!strcmp(op, "<")) return strcmp(left, right) < 0;
    if (!strcmp(op, ">")) return strcmp(left, right) > 0;
    if (!strcmp(op, "-eq") || !strcmp(op, "-ne") || !strcmp(op, "-lt") ||
        !strcmp(op, "-le") || !strcmp(op, "-gt") || !strcmp(op, "-ge")) {
        long long a = 0, b = 0;
        if (pb_parse_ll(left, &a) != 0 || pb_parse_ll(right, &b) != 0) {
            pb_err("integer expression expected");
            p->err = 1;
            return 0;
        }
        if (!strcmp(op, "-eq")) return a == b;
        if (!strcmp(op, "-ne")) return a != b;
        if (!strcmp(op, "-lt")) return a < b;
        if (!strcmp(op, "-le")) return a <= b;
        if (!strcmp(op, "-gt")) return a > b;
        return a >= b;
    }
    if (!strcmp(op, "-ef") || !strcmp(op, "-nt") || !strcmp(op, "-ot")) {
        struct stat a, b;
        if (stat(left, &a) != 0 || stat(right, &b) != 0) return 0;
        if (!strcmp(op, "-ef")) return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
        if (!strcmp(op, "-nt")) return a.st_mtime > b.st_mtime;
        return a.st_mtime < b.st_mtime;
    }
    return 0;
}

static int test_parse_or(TestParser *p);

static int test_parse_primary(TestParser *p)
{
    if (p->pos >= p->n) {
        pb_err("argument expected");
        p->err = 1;
        return 0;
    }
    const char *tok = p->args[p->pos];
    if (!strcmp(tok, "(")) {
        p->pos++;
        int v = test_parse_or(p);
        if (p->err) return 0;
        if (p->pos >= p->n || strcmp(p->args[p->pos], ")")) {
            pb_err("missing ')'");
            p->err = 1;
            return 0;
        }
        p->pos++;
        return v;
    }
    if (!strcmp(tok, ")")) {
        pb_err("unexpected argument ')'");
        p->err = 1;
        return 0;
    }
    if (p->pos + 1 < p->n && test_is_binary(p->args[p->pos + 1])) {
        if (p->pos + 2 >= p->n) {
            pb_err("argument expected");
            p->err = 1;
            return 0;
        }
        const char *right = p->args[p->pos + 2];
        const char *op = p->args[p->pos + 1];
        p->pos += 3;
        return test_binary(p, tok, op, right);
    }
    if (test_is_unary(tok)) {
        if (p->pos + 1 >= p->n) {
            pb_err("argument expected");
            p->err = 1;
            return 0;
        }
        const char *arg = p->args[p->pos + 1];
        p->pos += 2;
        return test_unary(p, tok, arg);
    }
    p->pos++;
    return tok[0] != '\0';
}

static int test_parse_not(TestParser *p)
{
    if (p->pos < p->n && !strcmp(p->args[p->pos], "!")) {
        p->pos++;
        if (p->pos >= p->n) {
            pb_err("argument expected");
            p->err = 1;
            return 0;
        }
        int v = test_parse_not(p);
        return !v;
    }
    return test_parse_primary(p);
}

static int test_parse_and(TestParser *p)
{
    int v = test_parse_not(p);
    if (p->err) return 0;
    while (p->pos < p->n && !strcmp(p->args[p->pos], "-a")) {
        p->pos++;
        if (p->pos >= p->n) {
            pb_err("argument expected");
            p->err = 1;
            return 0;
        }
        int r = test_parse_not(p);
        if (p->err) return 0;
        v = v && r;
    }
    return v;
}

static int test_parse_or(TestParser *p)
{
    int v = test_parse_and(p);
    if (p->err) return 0;
    while (p->pos < p->n && !strcmp(p->args[p->pos], "-o")) {
        p->pos++;
        if (p->pos >= p->n) {
            pb_err("argument expected");
            p->err = 1;
            return 0;
        }
        int r = test_parse_and(p);
        if (p->err) return 0;
        v = v || r;
    }
    return v;
}

int pb_test(int argc, char **argv, const char *name)
{
    int is_bracket = name && name[0] == '[' && name[1] == '\0';
    char **args = argv + 1;
    int nargs = argc - 1;
    if (is_bracket) {
        if (nargs < 1 || strcmp(args[nargs - 1], "]") != 0) {
            pb_err("missing ']'");
            return 2;
        }
        nargs--;
    }
    if (nargs == 0) return 1;
    if (nargs == 1) return args[0][0] != '\0' ? 0 : 1;
    if (nargs == 2 && (!strcmp(args[1], "-a") || !strcmp(args[1], "-o")))
        return args[0][0] != '\0' ? 0 : 1;
    TestParser p = { args, nargs, 0, 0 };
    int v = test_parse_or(&p);
    if (p.err) return 2;
    if (p.pos < p.n) {
        pb_err("too many arguments");
        return 2;
    }
    return v ? 0 : 1;
}

/* ------------------------------------------------------------------ */
/* expr                                                                */
/* ------------------------------------------------------------------ */

typedef struct {
    char **tok;
    int n;
    int pos;
    int err;
    int status; /* 2 on error */
} Expr;

static char *expr_num(long long v)
{
    char buf[64];
    snprintf(buf, sizeof(buf), "%lld", v);
    return pb_xstrdup(buf);
}

static int expr_truth(const char *s)
{
    if (!s || !s[0]) return 0;
    long long v = 0;
    if (pb_parse_ll(s, &v) == 0) return v != 0;
    return 1;
}

static int expr_is_int(const char *s, long long *v)
{
    if (!s || !s[0]) return 0;
    const char *p = s;
    while (isspace((unsigned char)*p)) p++;
    if (!*p) return 0;
    errno = 0;
    char *end = NULL;
    long long x = strtoll(p, &end, 10);
    if (errno || end == p) return 0;
    while (isspace((unsigned char)*end)) end++;
    if (*end) return 0;
    if (v) *v = x;
    return 1;
}

static void expr_fail(Expr *e, const char *msg)
{
    if (!e->err) pb_err("%s", msg);
    e->err = 1;
    e->status = 2;
}

static char *expr_parse_or(Expr *e);

static char *expr_parse_primary(Expr *e)
{
    if (e->pos >= e->n) { expr_fail(e, "syntax error"); return pb_xstrdup(""); }
    const char *t = e->tok[e->pos];
    if (!strcmp(t, "(")) {
        e->pos++;
        char *v = expr_parse_or(e);
        if (e->err) { free(v); return pb_xstrdup(""); }
        if (e->pos >= e->n || strcmp(e->tok[e->pos], ")")) {
            free(v);
            expr_fail(e, "syntax error: missing ')'");
            return pb_xstrdup("");
        }
        e->pos++;
        return v;
    }
    if (!strcmp(t, "length")) {
        e->pos++;
        if (e->pos >= e->n) { expr_fail(e, "syntax error"); return pb_xstrdup(""); }
        /* length takes one primary-ish token/expression; use parse_primary's argument */
        char *v = expr_parse_primary(e);
        if (e->err) { free(v); return pb_xstrdup(""); }
        char *r = expr_num((long long)strlen(v));
        free(v);
        return r;
    }
    if (!strcmp(t, "index")) {
        e->pos++;
        char *s = expr_parse_primary(e);
        if (e->err) { free(s); return pb_xstrdup(""); }
        char *chars = expr_parse_primary(e);
        if (e->err) { free(s); free(chars); return pb_xstrdup(""); }
        long long idx = 0;
        for (size_t i = 0; i < strlen(s) && !idx; i++) {
            if (strchr(chars, s[i])) idx = (long long)i + 1;
        }
        free(s); free(chars);
        return expr_num(idx);
    }
    if (!strcmp(t, "substr")) {
        e->pos++;
        char *s = expr_parse_primary(e);
        char *ps = e->err ? pb_xstrdup("") : expr_parse_primary(e);
        char *ls = e->err ? pb_xstrdup("") : expr_parse_primary(e);
        if (e->err) { free(s); free(ps); free(ls); return pb_xstrdup(""); }
        long long pos = 1, len = 0;
        if (!expr_is_int(ps, &pos) || !expr_is_int(ls, &len)) {
            expr_fail(e, "non-integer argument");
            free(s); free(ps); free(ls);
            return pb_xstrdup("");
        }
        size_t sl = strlen(s);
        if (len < 0) len = 0;
        size_t n = 0;
        if (pos >= 1) {
            size_t start = (size_t)(pos - 1);
            if (start > sl) start = sl;
            n = (size_t)len;
            if (start + n > sl) n = sl - start;
            char *r = pb_xstrndup(s + start, n);
            free(s); free(ps); free(ls);
            return r;
        }
        free(s); free(ps); free(ls);
        return pb_xstrdup("");
    }
    if (!strcmp(t, "match")) {
        e->pos++;
        /* consumes string and regexp argument; regex not supported */
        char *s = expr_parse_primary(e);
        char *r = e->err ? pb_xstrdup("") : expr_parse_primary(e);
        free(s); free(r);
        expr_fail(e, "match/regexp operator ':' is not implemented");
        return pb_xstrdup("");
    }
    if (!strcmp(t, ":")) {
        expr_fail(e, "match/regexp operator ':' is not implemented");
        return pb_xstrdup("");
    }
    if (!strcmp(t, "+") || !strcmp(t, "-")) {
        char op = *t;
        e->pos++;
        char *v = expr_parse_primary(e);
        if (e->err) { free(v); return pb_xstrdup(""); }
        long long x = 0;
        if (!expr_is_int(v, &x)) { free(v); expr_fail(e, "non-integer argument"); return pb_xstrdup(""); }
        free(v);
        return expr_num(op == '-' ? -x : x);
    }
    e->pos++;
    return pb_xstrdup(t);
}

static char *expr_parse_mul(Expr *e)
{
    char *left = expr_parse_primary(e);
    while (!e->err && e->pos < e->n) {
        const char *op = e->tok[e->pos];
        if (strcmp(op, "*") && strcmp(op, "/") && strcmp(op, "%")) break;
        e->pos++;
        char *right = expr_parse_primary(e);
        if (e->err) { free(left); free(right); return pb_xstrdup(""); }
        long long a, b;
        if (!expr_is_int(left, &a) || !expr_is_int(right, &b)) {
            free(left); free(right);
            expr_fail(e, "non-integer argument");
            return pb_xstrdup("");
        }
        long long r = 0;
        if (!strcmp(op, "*")) r = a * b;
        else if (!strcmp(op, "/")) {
            if (b == 0) { free(left); free(right); expr_fail(e, "division by zero"); return pb_xstrdup(""); }
            r = a / b;
        } else {
            if (b == 0) { free(left); free(right); expr_fail(e, "division by zero"); return pb_xstrdup(""); }
            r = a % b;
        }
        free(left); free(right);
        left = expr_num(r);
    }
    return left;
}

static char *expr_parse_add(Expr *e)
{
    char *left = expr_parse_mul(e);
    while (!e->err && e->pos < e->n) {
        const char *op = e->tok[e->pos];
        if (strcmp(op, "+") && strcmp(op, "-")) break;
        e->pos++;
        char *right = expr_parse_mul(e);
        if (e->err) { free(left); free(right); return pb_xstrdup(""); }
        long long a, b;
        if (!expr_is_int(left, &a) || !expr_is_int(right, &b)) {
            free(left); free(right);
            expr_fail(e, "non-integer argument");
            return pb_xstrdup("");
        }
        long long r = op[0] == '+' ? a + b : a - b;
        free(left); free(right);
        left = expr_num(r);
    }
    return left;
}

static char *expr_parse_cmp(Expr *e)
{
    char *left = expr_parse_add(e);
    while (!e->err && e->pos < e->n) {
        const char *op = e->tok[e->pos];
        if (strcmp(op, "=") && strcmp(op, "==") && strcmp(op, "!=") &&
            strcmp(op, "<") && strcmp(op, "<=") && strcmp(op, ">") && strcmp(op, ">=")) break;
        e->pos++;
        char *right = expr_parse_add(e);
        if (e->err) { free(left); free(right); return pb_xstrdup(""); }
        long long a = 0, b = 0;
        int num = expr_is_int(left, &a) && expr_is_int(right, &b);
        int c;
        if (num) c = a < b ? -1 : (a > b ? 1 : 0);
        else c = strcmp(left, right);
        int r = 0;
        if (!strcmp(op, "=") || !strcmp(op, "==")) r = (c == 0);
        else if (!strcmp(op, "!=")) r = (c != 0);
        else if (!strcmp(op, "<")) r = (c < 0);
        else if (!strcmp(op, "<=")) r = (c <= 0);
        else if (!strcmp(op, ">")) r = (c > 0);
        else r = (c >= 0);
        free(left); free(right);
        left = expr_num(r);
    }
    return left;
}

static char *expr_parse_and(Expr *e)
{
    char *left = expr_parse_cmp(e);
    while (!e->err && e->pos < e->n && !strcmp(e->tok[e->pos], "&")) {
        e->pos++;
        char *right = expr_parse_cmp(e);
        if (e->err) { free(left); free(right); return pb_xstrdup(""); }
        if (expr_truth(left) && expr_truth(right)) {
            free(right);
        } else {
            free(left);
            left = pb_xstrdup("0");
            free(right);
        }
    }
    return left;
}

static char *expr_parse_or(Expr *e)
{
    char *left = expr_parse_and(e);
    while (!e->err && e->pos < e->n && !strcmp(e->tok[e->pos], "|")) {
        e->pos++;
        char *right = expr_parse_and(e);
        if (e->err) { free(left); free(right); return pb_xstrdup(""); }
        if (expr_truth(left)) {
            free(right);
        } else {
            free(left);
            left = right;
        }
    }
    return left;
}

int pb_expr(int argc, char **argv, const char *name)
{
    (void)name;
    if (argc < 2) { pb_err("missing operand"); return 2; }
    Expr e;
    memset(&e, 0, sizeof(e));
    e.tok = argv + 1;
    e.n = argc - 1;
    char *res = expr_parse_or(&e);
    if (!e.err && e.pos < e.n) expr_fail(&e, "syntax error");
    if (e.err) { free(res); return 2; }
    puts(res);
    int rc = expr_truth(res) ? 0 : 1;
    free(res);
    return pb_out_error() ? 2 : rc;
}

/* ------------------------------------------------------------------ */
/* basename / dirname                                                  */
/* ------------------------------------------------------------------ */

static char *strip_trailing_slashes(const char *s)
{
    size_t n = strlen(s);
    while (n > 1 && s[n - 1] == '/') n--;
    return pb_xstrndup(s, n);
}

int pb_basename(int argc, char **argv, const char *name)
{
    (void)name;
    int multiple = 0, zero = 0;
    const char *opt_suffix = NULL;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (!strcmp(a, "-a") || !strcmp(a, "--multiple")) { multiple = 1; continue; }
        if (!strcmp(a, "-z") || !strcmp(a, "--zero")) { zero = 1; continue; }
        if (!strcmp(a, "-s") || !strcmp(a, "--suffix")) {
            if (i + 1 >= argc) { pb_err("option '%s' requires an argument", a); return 1; }
            opt_suffix = argv[++i];
            multiple = 1;
            continue;
        }
        if (!strncmp(a, "--suffix=", 9)) { opt_suffix = a + 9; multiple = 1; continue; }
        if (!strncmp(a, "-s", 2) && a[2]) { opt_suffix = a + 2; multiple = 1; continue; }
        if (a[0] == '-' && a[1]) { pb_err("invalid option -- '%s'", a); return 1; }
        break;
    }
    int nargs = argc - i;
    if (nargs < 1) { pb_err("missing operand"); return 1; }
    if (!multiple) {
        if (nargs > 2) { pb_err("extra operand '%s'", argv[i + 2]); return 1; }
    }
    const char *pos_suffix = (!multiple && nargs == 2) ? argv[i + 1] : NULL;
    const char *suffix = opt_suffix ? opt_suffix : pos_suffix;
    int nnames = (!multiple && nargs == 2) ? 1 : nargs;
    for (int k = 0; k < nnames; k++) {
        const char *path = argv[i + k];
        char *pathn = pb_xstrdup(path);
#if PB_WINDOWS
        for (char *p = pathn; *p; p++) if (*p == '\\') *p = '/';
#endif
        char *trimmed = strip_trailing_slashes(pathn);
        free(pathn);
        const char *slash = strrchr(trimmed, '/');
        const char *base;
        if (trimmed[0] == '/' && trimmed[1] == '\0') base = "/";
        else base = slash ? slash + 1 : trimmed;
        char *res = pb_xstrdup(base);
        if (suffix && suffix[0] && strcmp(res, "/") != 0) {
            size_t bl = strlen(res), sl = strlen(suffix);
            if (sl < bl && !strcmp(res + bl - sl, suffix)) res[bl - sl] = '\0';
        }
        fputs(res, stdout);
        fputc(zero ? '\0' : '\n', stdout);
        free(res);
        free(trimmed);
    }
    return pb_out_error();
}

int pb_dirname(int argc, char **argv, const char *name)
{
    (void)name;
    int zero = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (!strcmp(a, "-z") || !strcmp(a, "--zero")) { zero = 1; continue; }
        if (a[0] == '-' && a[1]) { pb_err("invalid option -- '%s'", a); return 1; }
        break;
    }
    if (i >= argc) { pb_err("missing operand"); return 1; }
    for (; i < argc; i++) {
        char *norm = pb_xstrdup(argv[i]);
#if PB_WINDOWS
        for (char *p = norm; *p; p++) if (*p == '\\') *p = '/';
#endif
        char *t = strip_trailing_slashes(norm);
        free(norm);
        char *slash = strrchr(t, '/');
        char *res;
        if (!slash) {
            res = pb_xstrdup(".");
        } else if (slash == t) {
            res = pb_xstrdup("/");
        } else {
            *slash = '\0';
            size_t n = strlen(t);
            while (n > 1 && t[n - 1] == '/') n--;
            res = pb_xstrndup(t, n);
        }
        fputs(res, stdout);
        fputc(zero ? '\0' : '\n', stdout);
        free(res);
        free(t);
    }
    return pb_out_error();
}

/* ------------------------------------------------------------------ */
/* canonical path resolution / realpath / readlink / pwd               */
/* ------------------------------------------------------------------ */

typedef struct {
    char **v;
    int n, cap;
} CompList;

static void comp_push(CompList *cl, const char *s, size_t n)
{
    if (cl->n == cl->cap) {
        cl->cap = cl->cap ? cl->cap * 2 : 16;
        cl->v = (char **)pb_xrealloc(cl->v, sizeof(char *) * (size_t)cl->cap);
    }
    cl->v[cl->n++] = pb_xstrndup(s, n);
}

static void comp_pop(CompList *cl)
{
    if (cl->n > 0) { free(cl->v[--cl->n]); }
}

static void comp_free(CompList *cl)
{
    for (int i = 0; i < cl->n; i++) free(cl->v[i]);
    free(cl->v);
}

/* mode: 0 default (last may be missing), 1 require all exist, 2 allow missing */
int pb_canonicalize_path(const char *in, int mode, int strip_links, char *out, size_t cap, int *err_out)
{
    if (!in || !in[0]) { if (err_out) *err_out = ENOENT; return -1; }
    char *in_norm = pb_xstrdup(in);
#if PB_WINDOWS
    for (char *p = in_norm; *p; p++) if (*p == '\\') *p = '/';
#endif
    int in_abs = in_norm[0] == '/';
#if PB_WINDOWS
    if (isalpha((unsigned char)in_norm[0]) && in_norm[1] == ':') in_abs = 1;
#endif
    char cwd[4096];
    char *abs = NULL;
    if (in_abs) {
        abs = pb_xstrdup(in_norm);
    } else {
        if (!getcwd(cwd, sizeof(cwd))) { free(in_norm); if (err_out) *err_out = errno; return -1; }
#if PB_WINDOWS
        for (char *p = cwd; *p; p++) if (*p == '\\') *p = '/';
#endif
        size_t cwl = strlen(cwd), il = strlen(in_norm);
        int sep = cwl > 0 && cwd[cwl - 1] != '/';
        abs = (char *)pb_xmalloc(cwl + (size_t)sep + il + 1);
        memcpy(abs, cwd, cwl);
        size_t at = cwl;
        if (sep) abs[at++] = '/';
        memcpy(abs + at, in_norm, il + 1);
    }
    free(in_norm);
    char prefix[8];
    int drive = 0;
#if PB_WINDOWS
    if (isalpha((unsigned char)abs[0]) && abs[1] == ':') drive = 1;
#endif
    if (drive) {
        prefix[0] = abs[0];
        prefix[1] = ':';
        prefix[2] = '\0';
    } else {
        prefix[0] = '/';
        prefix[1] = '\0';
    }
    CompList cl;
    memset(&cl, 0, sizeof(cl));
    char *pending_base = abs;
    char *pending = abs + (drive ? 2 : 0);
    int links = 0;
    int err = 0;
    while (pending && *pending) {
        while (*pending == '/') pending++;
        if (!*pending) break;
        const char *start = pending;
        while (*pending && *pending != '/') pending++;
        size_t clen = (size_t)(pending - start);
        if (clen == 1 && start[0] == '.') continue;
        if (clen == 2 && start[0] == '.' && start[1] == '.') { comp_pop(&cl); continue; }
        /* build candidate path */
        size_t need = strlen(prefix) + 2;
        for (int i = 0; i < cl.n; i++) need += strlen(cl.v[i]) + 1;
        need += clen + 1;
        char *cand = (char *)pb_xmalloc(need);
        size_t at = strlen(prefix);
        memcpy(cand, prefix, at);
        for (int i = 0; i < cl.n; i++) {
            if (at == 0 || cand[at - 1] != '/') cand[at++] = '/';
            size_t l = strlen(cl.v[i]);
            memcpy(cand + at, cl.v[i], l);
            at += l;
        }
        if (at == 0 || cand[at - 1] != '/') cand[at++] = '/';
        memcpy(cand + at, start, clen);
        at += clen;
        cand[at] = '\0';
        struct stat st;
        if (lstat(cand, &st) == 0) {
            if (S_ISLNK(st.st_mode) && !strip_links) {
                links++;
                if (links > 40) { err = ELOOP; free(cand); break; }
                size_t bcap = 4096;
                char *target = NULL;
                for (;;) {
                    target = (char *)pb_xmalloc(bcap);
                    ssize_t rl = readlink(cand, target, bcap - 1);
                    if (rl < 0) { err = errno; free(target); target = NULL; break; }
                    if ((size_t)rl < bcap - 1) { target[rl] = '\0'; break; }
                    free(target); target = NULL;
                    if (bcap > 65536) { err = ENAMETOOLONG; break; }
                    bcap *= 2;
                }
                free(cand);
                if (!target) break;
#if PB_WINDOWS
                for (char *tp = target; *tp; tp++) if (*tp == '\\') *tp = '/';
#endif
                const char *tgt = target;
                int tabs = 0;
#if PB_WINDOWS
                if (isalpha((unsigned char)tgt[0]) && tgt[1] == ':') {
                    tabs = 1;
                    prefix[0] = tgt[0]; prefix[1] = ':'; prefix[2] = '\0';
                    tgt += 2;
                    comp_free(&cl); memset(&cl, 0, sizeof(cl));
                } else
#endif
                if (tgt[0] == '/') {
                    tabs = 1;
                    prefix[0] = '/'; prefix[1] = '\0';
                    comp_free(&cl); memset(&cl, 0, sizeof(cl));
                }
                (void)tabs;
                size_t tl = strlen(tgt), pl = strlen(pending);
                char *np = (char *)pb_xmalloc(tl + 1 + pl + 1);
                memcpy(np, tgt, tl);
                np[tl] = '/';
                memcpy(np + tl + 1, pending, pl + 1);
                free(target);
                free(pending_base);
                pending = np;
                pending_base = np;
                continue;
            }
            comp_push(&cl, start, clen);
            free(cand);
            continue;
        }
        err = errno;
        free(cand);
        if (err == ENOENT || err == ENOTDIR) {
            if (mode == 2) {
                comp_push(&cl, start, clen);
                err = 0;
                continue;
            }
            /* Determine whether anything meaningful remains after this component. */
            const char *q = pending;
            while (*q == '/') q++;
            int has_more = (*q != '\0');
            if (err == ENOENT && !has_more && mode == 0) {
                comp_push(&cl, start, clen);
                err = 0;
                break;
            }
            break;
        }
        break;
    }
    int rc = 0;
    if (err) {
        if (err_out) *err_out = err;
        rc = -1;
    } else {
        size_t plen = strlen(prefix);
        size_t need = plen + 3;
        for (int i = 0; i < cl.n; i++) need += strlen(cl.v[i]) + 1;
        if (need > cap) {
            if (err_out) *err_out = ENAMETOOLONG;
            rc = -1;
        } else {
            size_t at = 0;
            memcpy(out, prefix, plen);
            at = plen;
            if (cl.n == 0) {
                if (prefix[0] != '/') out[at++] = '/';
            } else {
                for (int i = 0; i < cl.n; i++) {
                    if (at == 0 || out[at - 1] != '/') out[at++] = '/';
                    size_t l = strlen(cl.v[i]);
                    memcpy(out + at, cl.v[i], l);
                    at += l;
                }
            }
            out[at] = '\0';
        }
    }
    comp_free(&cl);
    free(pending_base);
    return rc;
}

int pb_realpath(int argc, char **argv, const char *name)
{
    (void)name;
    int mode = 0, quiet = 0, strip = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--canonicalize-existing")) { mode = 1; continue; }
        if (!strcmp(a, "--canonicalize-missing")) { mode = 2; continue; }
        if (!strcmp(a, "--quiet")) { quiet = 1; continue; }
        if (!strcmp(a, "--strip") || !strcmp(a, "--no-symlinks")) { strip = 1; continue; }
        if (!strcmp(a, "--logical")) { strip = 1; continue; }
        if (!strcmp(a, "--physical")) { strip = 0; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'e': mode = 1; break;
            case 'm': mode = 2; break;
            case 'q': quiet = 1; break;
            case 's': strip = 1; break;
            case 'L': strip = 1; break;
            case 'P': strip = 0; break;
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    if (i >= argc) { pb_err("missing operand"); return 1; }
    int status = 0;
    for (; i < argc; i++) {
        char out[8192];
        int err = 0;
        if (pb_canonicalize_path(argv[i], mode, strip, out, sizeof(out), &err) != 0) {
            if (!quiet) pb_err("%s: %s", argv[i], strerror(err));
            status = 1;
            continue;
        }
        puts(out);
    }
    return status || pb_out_error();
}

int pb_readlink(int argc, char **argv, const char *name)
{
    (void)name;
    int mode = 0, quiet = 0, no_newline = 0, full = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--canonicalize")) { full = 1; mode = 0; continue; }
        if (!strcmp(a, "--canonicalize-existing")) { full = 1; mode = 1; continue; }
        if (!strcmp(a, "--canonicalize-missing")) { full = 1; mode = 2; continue; }
        if (!strcmp(a, "--no-newline")) { no_newline = 1; continue; }
        if (!strcmp(a, "--quiet") || !strcmp(a, "--silent")) { quiet = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'f': full = 1; mode = 0; break;
            case 'e': full = 1; mode = 1; break;
            case 'm': full = 1; mode = 2; break;
            case 'n': no_newline = 1; break;
            case 'q': case 's': quiet = 1; break;
            case 'v': quiet = 0; break;
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    if (i >= argc) { pb_err("missing operand"); return 1; }
    int status = 0;
    for (; i < argc; i++) {
        const char *path = argv[i];
        if (full) {
            char out[8192];
            int err = 0;
            if (pb_canonicalize_path(path, mode, 0, out, sizeof(out), &err) != 0) {
                if (!quiet) pb_err("%s: %s", path, strerror(err));
                status = 1;
                continue;
            }
            fputs(out, stdout);
            if (!no_newline) fputc('\n', stdout);
        } else {
            size_t cap = 4096;
            char *buf = NULL;
            ssize_t n = -1;
            for (;;) {
                if (buf) free(buf);
                buf = (char *)pb_xmalloc(cap + 1);
                n = readlink(path, buf, cap);
                if (n < 0) { free(buf); buf = NULL; break; }
                if ((size_t)n < cap) { buf[n] = '\0'; break; }
                if (cap >= 65536) { free(buf); buf = NULL; errno = ENAMETOOLONG; n = -1; break; }
                cap *= 2;
            }
            if (n < 0) {
                if (!quiet) {
                    if (errno == EINVAL) pb_err("%s: not a symbolic link", path);
                    else pb_err("%s: %s", path, strerror(errno));
                }
                status = 1;
                if (buf) free(buf);
                continue;
            }
            fwrite(buf, 1u, (size_t)n, stdout);
            if (!no_newline) fputc('\n', stdout);
            free(buf);
        }
    }
    return status || pb_out_error();
}

int pb_pwd(int argc, char **argv, const char *name)
{
    (void)name;
    int physical = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) {
            if (i + 1 < argc) { pb_err("extra operand '%s'", argv[i + 1]); return 1; }
            break;
        }
        if (!strcmp(a, "-P") || !strcmp(a, "--physical")) { physical = 1; continue; }
        if (!strcmp(a, "-L") || !strcmp(a, "--logical")) { physical = 0; continue; }
        pb_err("invalid option -- '%s'", a);
        return 1;
    }
    char buf[8192];
    if (!physical) {
        const char *pwd = getenv("PWD");
        if (pwd && pwd[0] == '/') {
            struct stat a, b;
            if (stat(pwd, &a) == 0 && stat(".", &b) == 0 &&
                a.st_dev == b.st_dev && a.st_ino == b.st_ino) {
                puts(pwd);
                return pb_out_error();
            }
        }
    }
    if (!getcwd(buf, sizeof(buf))) {
        pb_err("getcwd: %s", strerror(errno));
        return 1;
    }
    puts(buf);
    return pb_out_error();
}
