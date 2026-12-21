/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_text.c - echo, printf, true/false, yes, seq, sleep, tee, cat, wc, head,
 * tail, cut, tr, sort, uniq, paste. */
#define _GNU_SOURCE
#include "pb.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* echo / printf / true / false / yes                                  */
/* ------------------------------------------------------------------ */

static int echo_escape(const char **pp, FILE *out, int *stop)
{
    const char *p = *pp;
    unsigned char c = (unsigned char)*p++;
    switch (c) {
    case 'a': fputc('\a', out); break;
    case 'b': fputc('\b', out); break;
    case 'c': *stop = 1; return 1;
    case 'e': case 'E': fputc(27, out); break;
    case 'f': fputc('\f', out); break;
    case 'n': fputc('\n', out); break;
    case 'r': fputc('\r', out); break;
    case 't': fputc('\t', out); break;
    case 'v': fputc('\v', out); break;
    case '\\': fputc('\\', out); break;
    case '0': {
        int v = 0, n = 0;
        while (n < 3 && *p >= '0' && *p <= '7') { v = v * 8 + (*p - '0'); p++; n++; }
        fputc(v & 255, out);
        break;
    }
    case 'x': {
        int v = 0, n = 0;
        while (n < 2 && isxdigit((unsigned char)*p)) {
            int d = isdigit((unsigned char)*p) ? *p - '0' : (tolower((unsigned char)*p) - 'a' + 10);
            v = v * 16 + d; p++; n++;
        }
        if (n == 0) { fputc('\\', out); fputc('x', out); }
        else fputc(v & 255, out);
        break;
    }
    case '\0': fputc('\\', out); p--; break;
    default: fputc('\\', out); fputc(c, out); break;
    }
    *pp = p;
    return 0;
}

int pb_echo(int argc, char **argv, const char *name)
{
    (void)name;
    int nl = 1, esc = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        int ok = 1;
        for (const char *p = a + 1; *p; p++)
            if (*p != 'n' && *p != 'e' && *p != 'E') { ok = 0; break; }
        if (!ok) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'n') nl = 0;
            else if (*p == 'e') esc = 1;
            else if (*p == 'E') esc = 0;
        }
    }
    int stop = 0;
    for (int k = i; k < argc && !stop; k++) {
        if (k > i) fputc(' ', stdout);
        if (!esc) {
            if (pb_swrite(stdout, argv[k]) != 0) return 1;
        } else {
            const char *p = argv[k];
            while (*p && !stop) {
                if (*p == '\\') {
                    p++;
                    if (!*p) { fputc('\\', stdout); break; }
                    echo_escape(&p, stdout, &stop);
                } else {
                    fputc(*p++, stdout);
                }
            }
        }
    }
    if (nl && !stop) fputc('\n', stdout);
    return pb_out_error();
}

static int decode_arg_num(const char *s, long long *out, unsigned long long *uout, int *is_signed, int *is_neg)
{
    while (isspace((unsigned char)*s)) s++;
    if (!*s) { *out = 0; *uout = 0; if (is_signed) *is_signed = 1; if (is_neg) *is_neg = 0; return 0; }
    if (*s == '\'' && s[1]) {
        *out = (unsigned char)s[1];
        *uout = (unsigned long long)(unsigned char)s[1];
        if (is_signed) *is_signed = 1;
        if (is_neg) *is_neg = 0;
        return 0;
    }
    errno = 0;
    char *end = NULL;
    long long sv = strtoll(s, &end, 0);
    if (end == s || *end || errno == ERANGE) {
        /* fall back to parsing quoted/float-ish? GNU treats invalid as 0 with error */
        return -1;
    }
    if (is_neg) *is_neg = (sv < 0 || (sv == 0 && s[0] == '-'));
    if (out) *out = sv;
    if (uout) *uout = (unsigned long long)sv;
    if (is_signed) *is_signed = 1;
    return 0;
}

typedef struct {
    int left, plus, space, alt, zero;
    int width, have_width;
    int prec, have_prec;
    char conv;
    int star_w, star_p;
} PrintfSpec;

static void out_padding(FILE *out, int count, char ch)
{
    while (count-- > 0) fputc(ch, out);
}

/* Returns 1 if output should stop (\c), 0 otherwise, -1 on error. */
static int printf_fmt_one(FILE *out, const char **pp, int argc, char **argv, int *argi)
{
    const char *fmt = *pp;
    for (;;) {
        if (!*fmt) { *pp = fmt; return 0; }
        if (*fmt != '%') {
            if (*fmt == '\\') {
                int stop = 0;
                const char *p = fmt + 1;
                if (!*p) { fputc('\\', out); fmt++; continue; }
                if (*p == 'c') { *pp = p + 1; return 1; }
                echo_escape(&p, out, &stop);
                fmt = p;
                if (stop) { *pp = fmt; return 1; }
                continue;
            }
            fputc(*fmt++, out);
            continue;
        }
        if (fmt[1] == '%') { fputc('%', out); fmt += 2; continue; }
        fmt++;
        PrintfSpec sp;
        memset(&sp, 0, sizeof(sp));
        int parsing = 1;
        while (parsing) {
            switch (*fmt) {
            case '-': sp.left = 1; fmt++; break;
            case '+': sp.plus = 1; fmt++; break;
            case ' ': sp.space = 1; fmt++; break;
            case '#': sp.alt = 1; fmt++; break;
            case '0': sp.zero = 1; fmt++; break;
            default: parsing = 0; break;
            }
        }
        if (*fmt == '*') {
            sp.star_w = 1; fmt++;
            int v = 0;
            if (*argi < argc) {
                const char *as = argv[(*argi)++];
                if (pb_parse_ll(as, (long long *)&(long long){0}) != 0) {
                    long long got = 0;
                    decode_arg_num(as, &got, NULL, NULL, NULL);
                    v = (int)got;
                } else v = (int)strtoll(as, NULL, 0);
            }
            if (v < 0) { sp.left = 1; v = -v; }
            sp.width = v; sp.have_width = 1;
        } else if (isdigit((unsigned char)*fmt)) {
            long v = 0;
            while (isdigit((unsigned char)*fmt)) { if (v < 1000000) v = v * 10 + (*fmt - '0'); fmt++; }
            sp.width = (int)v; sp.have_width = 1;
        }
        if (*fmt == '.') {
            fmt++;
            sp.have_prec = 1;
            if (*fmt == '*') {
                sp.star_p = 1; fmt++;
                int v = 0;
                if (*argi < argc) {
                    long long got = 0;
                    decode_arg_num(argv[(*argi)++], &got, NULL, NULL, NULL);
                    v = (int)got;
                }
                if (v < 0) { sp.have_prec = 0; sp.prec = 0; }
                else sp.prec = v;
            } else {
                long v = 0;
                while (isdigit((unsigned char)*fmt)) { if (v < 1000000) v = v * 10 + (*fmt - '0'); fmt++; }
                sp.prec = (int)v;
            }
        }
        /* skip length modifiers */
        while (*fmt == 'l' || *fmt == 'h' || *fmt == 'j' || *fmt == 'z' || *fmt == 't') fmt++;
        sp.conv = *fmt;
        if (!sp.conv) { fputc('%', out); *pp = fmt; return 0; }
        fmt++;
        *pp = fmt;
        char spec[64];
        int k = 0;
        spec[k++] = '%';
        if (sp.left) spec[k++] = '-';
        if (sp.plus) spec[k++] = '+';
        if (sp.space) spec[k++] = ' ';
        if (sp.alt) spec[k++] = '#';
        if (sp.zero && !sp.left) spec[k++] = '0';
        if (sp.have_width) k += snprintf(spec + k, sizeof(spec) - (size_t)k, "%d", sp.width);
        if (sp.have_prec) k += snprintf(spec + k, sizeof(spec) - (size_t)k, ".%d", sp.prec);
        char *arg = (*argi < argc) ? argv[(*argi)++] : NULL;
        if (sp.conv == 's' || sp.conv == 'b') {
            if (sp.conv == 's') {
                spec[k++] = 's'; spec[k] = '\0';
                const char *s = arg ? arg : "";
                char small[512];
                if ((size_t)snprintf(small, sizeof(small), spec, s) < sizeof(small)) {
                    fputs(small, out);
                } else {
                    size_t need = (size_t)snprintf(NULL, 0, spec, s);
                    char *big = (char *)pb_xmalloc(need + 1u);
                    snprintf(big, need + 1u, spec, s);
                    fputs(big, out);
                    free(big);
                }
            } else {
                /* %b: process backslash escapes in argument, then apply width */
                const char *s = arg ? arg : "";
                PcBuf b;
                pc_buf_init(&b);
                int stop = 0;
                for (const char *p = s; *p; ) {
                    if (*p == '\\') {
                        p++;
                        if (!*p) { pc_buf_appendc(&b, '\\'); break; }
                        if (*p == 'c') { stop = 1; break; }
                        const char *q = p;
                        /* reuse echo escape into a tmp stream? decode manually via open_memstream */
                        char tmp[8]; size_t tl = 0;
                        unsigned char c = (unsigned char)*q++;
                        switch (c) {
                        case 'a': tmp[tl++] = '\a'; break;
                        case 'b': tmp[tl++] = '\b'; break;
                        case 'e': case 'E': tmp[tl++] = 27; break;
                        case 'f': tmp[tl++] = '\f'; break;
                        case 'n': tmp[tl++] = '\n'; break;
                        case 'r': tmp[tl++] = '\r'; break;
                        case 't': tmp[tl++] = '\t'; break;
                        case 'v': tmp[tl++] = '\v'; break;
                        case '\\': tmp[tl++] = '\\'; break;
                        case '0': {
                            int v = 0, n = 0;
                            while (n < 3 && *q >= '0' && *q <= '7') { v = v * 8 + (*q - '0'); q++; n++; }
                            tmp[tl++] = (char)v;
                            break;
                        }
                        case 'x': {
                            int v = 0, n = 0;
                            while (n < 2 && isxdigit((unsigned char)*q)) {
                                int d = isdigit((unsigned char)*q) ? *q - '0' : tolower((unsigned char)*q) - 'a' + 10;
                                v = v * 16 + d; q++; n++;
                            }
                            if (n == 0) { tmp[tl++] = '\\'; tmp[tl++] = 'x'; }
                            else tmp[tl++] = (char)v;
                            break;
                        }
                        default: tmp[tl++] = '\\'; tmp[tl++] = (char)c; break;
                        }
                        pc_buf_append(&b, tmp, tl);
                        p = q;
                    } else {
                        pc_buf_appendc(&b, *p++);
                    }
                }
                size_t blen = b.len;
                const char *bs = b.s ? b.s : "";
                int w = sp.have_width ? sp.width : 0;
                int pad = w > (int)blen ? w - (int)blen : 0;
                if (!sp.left) out_padding(out, pad, ' ');
                if (blen) fwrite(bs, 1u, blen, out);
                if (sp.left) out_padding(out, pad, ' ');
                pc_buf_free(&b);
                if (stop) return 1;
            }
        } else if (sp.conv == 'c') {
            spec[k++] = 'c'; spec[k] = '\0';
            int ch = 0;
            if (arg && arg[0]) ch = (unsigned char)arg[0];
            char small[512];
            int n = snprintf(small, sizeof(small), spec, ch);
            if (n > 0) fwrite(small, 1u, (size_t)(n < (int)sizeof(small) ? n : (int)sizeof(small)), out);
        } else if (strchr("diouxX", sp.conv)) {
            long long sv = 0;
            unsigned long long uv = 0;
            int is_signed = 1, is_neg = 0;
            if (arg) decode_arg_num(arg, &sv, &uv, &is_signed, &is_neg);
            spec[k++] = 'l'; spec[k++] = 'l'; spec[k++] = sp.conv; spec[k] = '\0';
            char small[512];
            if (sp.conv == 'd' || sp.conv == 'i') {
                int n = snprintf(small, sizeof(small), spec, sv);
                if (n > 0) fwrite(small, 1u, (size_t)(n < (int)sizeof(small) ? n : (int)sizeof(small)), out);
            } else {
                int need = snprintf(small, sizeof(small), spec, uv);
                if (need < 0) continue;
                if (need < (int)sizeof(small)) fwrite(small, 1u, (size_t)need, out);
                else {
                    char *big = (char *)pb_xmalloc((size_t)need + 1u);
                    snprintf(big, (size_t)need + 1u, spec, uv);
                    fwrite(big, 1u, (size_t)need, out);
                    free(big);
                }
            }
        } else if (strchr("fFeEgGaA", sp.conv)) {
            double v = 0.0;
            if (arg) {
                char *end = NULL;
                v = strtod(arg, &end);
                if (end == arg) v = 0.0;
            }
            spec[k++] = sp.conv; spec[k] = '\0';
            int need = snprintf(NULL, 0, spec, v);
            if (need > 0) {
                char *big = (char *)pb_xmalloc((size_t)need + 1u);
                snprintf(big, (size_t)need + 1u, spec, v);
                fwrite(big, 1u, (size_t)need, out);
                free(big);
            }
        } else if (sp.conv == '%') {
            fputc('%', out);
        } else {
            /* unknown conversion: GNU printf warns and emits literal? */
            fputc('%', out);
            fputc(sp.conv, out);
        }
        if (*pp == fmt) { fmt = *pp; continue; }
        fmt = *pp;
    }
}

int pb_printf(int argc, char **argv, const char *name)
{
    (void)name;
    if (argc < 2) { pb_err("missing operand"); return 1; }
    const char *fmt = argv[1];
    int argi = 2;
    int first = 1;
    for (;;) {
        if (!first && argi >= argc) break;
        first = 0;
        const char *p = fmt;
        int last = argi;
        for (;;) {
            int r = printf_fmt_one(stdout, &p, argc, argv, &argi);
            if (r < 0) return 1;
            if (r == 1) return pb_out_error();
            if (!*p) break;
        }
        if (argi == last) break; /* no conversions consumed: avoid infinite loop */
        if (argi >= argc) break;
    }
    return pb_out_error();
}

int pb_true(int argc, char **argv, const char *name)
{
    (void)argc; (void)argv; (void)name;
    return 0;
}

int pb_false(int argc, char **argv, const char *name)
{
    (void)argc; (void)argv; (void)name;
    return 1;
}

int pb_yes(int argc, char **argv, const char *name)
{
    (void)name;
    size_t cap = 64;
    for (int i = 1; i < argc; i++) cap += strlen(argv[i]) + 1u;
    char *line = (char *)pb_xmalloc(cap + 2u);
    line[0] = '\0';
    if (argc <= 1) strcpy(line, "y");
    else {
        size_t at = 0;
        for (int i = 1; i < argc; i++) {
            if (i > 1) line[at++] = ' ';
            size_t n = strlen(argv[i]);
            memcpy(line + at, argv[i], n);
            at += n;
        }
        line[at] = '\0';
    }
    size_t len = strlen(line);
    line[len] = '\n';
    len++;
    /* Build a large block for speed. */
    size_t reps = 8192u / len;
    if (reps < 1) reps = 1;
    size_t block_len = len * reps;
    char *block = (char *)pb_xmalloc(block_len);
    for (size_t i = 0; i < reps; i++) memcpy(block + i * len, line, len);
    for (;;) {
        if (pb_write_all(stdout, block, block_len) != 0) { free(block); free(line); return 1; }
    }
}

/* ------------------------------------------------------------------ */
/* seq                                                                 */
/* ------------------------------------------------------------------ */

static void seq_format_default(long double v, int prec, char *out, size_t cap)
{
    if (prec < 0) {
        snprintf(out, cap, "%.15Lg", v);
    } else {
        if (prec > 30) prec = 30;
        snprintf(out, cap, "%.*Lf", prec, v);
    }
}

static int seq_operand_info(const char *s, long double *val, int *prec, int *has_exp, int *is_int)
{
    char *end = NULL;
    errno = 0;
    long double v = strtold(s, &end);
    if (errno || end == s) return -1;
    while (isspace((unsigned char)*end)) end++;
    if (*end) return -1;
    *val = v;
    const char *p = s;
    int neg = 0;
    while (isspace((unsigned char)*p)) p++;
    if (*p == '+' || *p == '-') { neg = 1; p++; }
    (void)neg;
    int has_dot = 0, dp = 0, exp = 0, digits = 0;
    while (isdigit((unsigned char)*p)) { digits++; p++; }
    if (*p == '.') {
        has_dot = 1; p++;
        while (isdigit((unsigned char)*p)) { dp++; p++; }
    }
    if (*p == 'e' || *p == 'E') { exp = 1; p++; }
    (void)has_dot;
    *prec = dp;
    *has_exp = exp;
    *is_int = (dp == 0 && !exp && digits <= 18);
    return 0;
}

int pb_seq(int argc, char **argv, const char *name)
{
    (void)name;
    const char *sep = "\n";
    char *sep_owned = NULL;
    const char *fmt = NULL;
    int equal_width = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "-w") || !strcmp(a, "--equal-width")) { equal_width = 1; continue; }
        if (!strcmp(a, "-s") || !strcmp(a, "--separator")) {
            if (i + 1 >= argc) { pb_err("option '%s' requires an argument", a); return 1; }
            sep = argv[++i]; continue;
        }
        if (!strncmp(a, "-s", 2) && a[2]) { sep = a + 2; continue; }
        if (!strncmp(a, "--separator=", 12)) { sep = a + 12; continue; }
        if (!strcmp(a, "-f") || !strcmp(a, "--format")) {
            if (i + 1 >= argc) { pb_err("option '%s' requires an argument", a); return 1; }
            fmt = argv[++i]; continue;
        }
        if (!strncmp(a, "-f", 2) && a[2]) { fmt = a + 2; continue; }
        if (!strncmp(a, "--format=", 9)) { fmt = a + 9; continue; }
        /* Negative numeric operand is allowed as FIRST. */
        if (a[1] == '-' || isdigit((unsigned char)a[1]) || a[1] == '.') {
            char *end = NULL;
            strtold(a, &end);
            if (end != a && *end == '\0') break;
        }
        pb_err("invalid option -- '%s'", a);
        return 1;
    }
    int nops = argc - i;
    if (nops < 1 || nops > 3) { pb_err("missing or extra operand"); return 1; }
    char *ops[3];
    for (int k = 0; k < nops; k++) ops[k] = argv[i + k];
    long double first = 1.0L, inc = 1.0L, last = 1.0L;
    int pr[3] = {0, 0, 0}, ex[3] = {0, 0, 0}, isint[3] = {1, 1, 1};
    if (nops == 1) {
        if (seq_operand_info(ops[0], &last, &pr[0], &ex[0], &isint[0]) != 0)
            { pb_err("invalid floating point argument: '%s'", ops[0]); return 1; }
    } else if (nops == 2) {
        if (seq_operand_info(ops[0], &first, &pr[0], &ex[0], &isint[0]) != 0 ||
            seq_operand_info(ops[1], &last, &pr[1], &ex[1], &isint[1]) != 0)
            { pb_err("invalid floating point argument"); return 1; }
    } else {
        for (int k = 0; k < 3; k++) {
            if (seq_operand_info(ops[k], k == 0 ? &first : (k == 1 ? &inc : &last), &pr[k], &ex[k], &isint[k]) != 0)
                { pb_err("invalid floating point argument: '%s'", ops[k]); return 1; }
        }
    }
    if (inc == 0.0L) { pb_err("invalid Zero increment value: '0'"); return 1; }
    if (fmt) {
        /* validate: allow %% and one/more float conversions */
        int convs = 0;
        for (const char *p = fmt; *p; p++) {
            if (*p != '%') continue;
            p++;
            if (*p == '%') continue;
            while (*p && strchr("-+ #0'", *p)) p++;
            while (isdigit((unsigned char)*p)) p++;
            if (*p == '.') { p++; while (isdigit((unsigned char)*p)) p++; }
            if (*p && strchr("eEfFgGaA", *p)) convs++;
            else { pb_err("format %s has unknown/invalid directive", fmt); return 1; }
        }
        if (convs == 0) { pb_err("format %s has no %% directive", fmt); return 1; }
    }
    int prec = 0;
    int use_g = 0;
    if (!fmt) {
        if (ex[0] || ex[1] || ex[2]) use_g = 1;
        prec = pr[0];
        if (nops >= 2 && pr[1] > prec) prec = pr[1];
        if (nops >= 3 && pr[2] > prec) prec = pr[2];
        if (isint[0] && isint[1] && isint[2]) prec = 0;
    }
    if (fmt) {
        /* apply defaults; GNU warns about leading '+', '-' or space in format, ignore */
    }
    long double q = (last - first) / inc;
    if (q < 0) return 0;
    if (!(q < 1e18L)) { pb_err("number of steps is too large"); return 1; }
    long long count = (long long)floorl(q + 1e-10L + 1e-10L * fabsl(q)) + 1;
    char *sep_buf = NULL;
    if (sep != argv[i - 1] || 1) {
        /* interpret simple backslash escapes in separator */
        PcBuf b;
        pc_buf_init(&b);
        for (const char *p = sep; *p; ) {
            if (*p == '\\' && p[1]) {
                p++;
                switch (*p) {
                case 'n': pc_buf_appendc(&b, '\n'); break;
                case 't': pc_buf_appendc(&b, '\t'); break;
                case 'r': pc_buf_appendc(&b, '\r'); break;
                case '\\': pc_buf_appendc(&b, '\\'); break;
                default: pc_buf_appendc(&b, '\\'); pc_buf_appendc(&b, *p); break;
                }
                p++;
            } else pc_buf_appendc(&b, *p++);
        }
        if (!b.s) pc_buf_append(&b, "", 0);
        sep_owned = pc_buf_take(&b, NULL);
        sep_buf = sep_owned;
    }
    if (sep_buf) sep = sep_buf;
    int width = 0;
    char num[256];
    if (!fmt && equal_width) {
        char tmp[256];
        seq_format_default(use_g ? first : first, use_g ? -1 : prec, tmp, sizeof(tmp));
        width = (int)strlen(tmp);
        seq_format_default(use_g ? last : last, use_g ? -1 : prec, tmp, sizeof(tmp));
        if ((int)strlen(tmp) > width) width = (int)strlen(tmp);
        if (first < 0 || last < 0) width++;
    }
    for (long long k = 0; k < count; k++) {
        long double v = first + (long double)k * inc;
        if (fmt) {
            int need = snprintf(NULL, 0, fmt, (double)v);
            if (need < 0) { free(sep_owned); return 1; }
            char *buf = (char *)pb_xmalloc((size_t)need + 1u);
            snprintf(buf, (size_t)need + 1u, fmt, (double)v);
            fputs(buf, stdout);
            free(buf);
        } else {
            if (use_g) {
                snprintf(num, sizeof(num), "%.15Lg", v);
            } else {
                if (prec > 30) prec = 30;
                snprintf(num, sizeof(num), "%.*Lf", prec, v);
            }
            if (equal_width && (int)strlen(num) < width) {
                int pad = width - (int)strlen(num);
                if (num[0] == '-') { fputc('-', stdout); out_padding(stdout, pad, '0'); fputs(num + 1, stdout); }
                else { out_padding(stdout, pad, '0'); fputs(num, stdout); }
            } else {
                fputs(num, stdout);
            }
        }
        if (k + 1 < count) fputs(sep, stdout);
    }
    if (count > 0) fputc('\n', stdout);
    if (fmt && ferror(stdout)) { free(sep_owned); return 1; }
    free(sep_owned);
    return pb_out_error();
}

/* ------------------------------------------------------------------ */
/* sleep                                                               */
/* ------------------------------------------------------------------ */

int pb_sleep(int argc, char **argv, const char *name)
{
    (void)name;
    if (argc < 2) { pb_err("missing operand"); return 1; }
    double total = 0.0;
    for (int i = 1; i < argc; i++) {
        const char *s = argv[i];
        if (!strcmp(s, "--")) continue;
        char *end = NULL;
        errno = 0;
        double v = strtod(s, &end);
        if (errno || end == s || v < 0) { pb_err("invalid time interval '%s'", s); return 1; }
        double mult = 1.0;
        if (*end) {
            switch (*end) {
            case 's': mult = 1.0; end++; break;
            case 'm': mult = 60.0; end++; break;
            case 'h': mult = 3600.0; end++; break;
            case 'd': mult = 86400.0; end++; break;
            default: pb_err("invalid time interval '%s'", s); return 1;
            }
            if (*end) { pb_err("invalid time interval '%s'", s); return 1; }
        }
        total += v * mult;
        if (!isfinite(total)) { pb_err("invalid time interval '%s'", s); return 1; }
    }
    struct timespec req;
    req.tv_sec = (time_t)total;
    req.tv_nsec = (long)((total - (double)req.tv_sec) * 1e9);
    if (req.tv_nsec < 0) req.tv_nsec = 0;
    if (req.tv_nsec > 999999999L) req.tv_nsec = 999999999L;
    while (nanosleep(&req, &req) != 0) {
        if (errno != EINTR) { pb_err("nanosleep: %s", strerror(errno)); return 1; }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* tee                                                                 */
/* ------------------------------------------------------------------ */

int pb_tee(int argc, char **argv, const char *name)
{
    (void)name;
    int append = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "-a") || !strcmp(a, "--append")) { append = 1; continue; }
        if (!strcmp(a, "-i") || !strcmp(a, "--ignore-interrupts")) continue;
        if (a[0] == '-' && a[1] == 'a') { append = 1; continue; }
        pb_err("invalid option -- '%s'", a);
        return 1;
    }
    int nfiles = argc - i;
    FILE **fps = nfiles > 0 ? (FILE **)pb_xmalloc(sizeof(FILE *) * (size_t)nfiles) : NULL;
    const char **names = nfiles > 0 ? (const char **)pb_xmalloc(sizeof(char *) * (size_t)nfiles) : NULL;
    int nopen = 0;
    int status = 0;
    for (int k = 0; k < nfiles; k++) {
        const char *fname = argv[i + k];
        if (!strcmp(fname, "-")) {
            names[k] = fname;
            fps[k] = stdout;
            nopen++;
            continue;
        }
        FILE *fp = fopen(fname, append ? "ab" : "wb");
        if (!fp) {
            pb_err("%s: %s", fname, strerror(errno));
            status = 1;
            names[k] = NULL;
            fps[k] = NULL;
            continue;
        }
        names[k] = fname;
        fps[k] = fp;
        nopen++;
    }
    unsigned char buf[65536];
    for (;;) {
        size_t n = fread(buf, 1u, sizeof(buf), stdin);
        if (n == 0) break;
        if (pb_write_all(stdout, buf, n) != 0) { status = 1; break; }
        for (int k = 0; k < nfiles; k++) {
            if (!fps[k]) continue;
            if (pb_write_all(fps[k], buf, n) != 0) {
                pb_err("%s: write error: %s", names[k] ? names[k] : "-", strerror(errno ? errno : EIO));
                status = 1;
            }
        }
        if (n < sizeof(buf)) {
            if (ferror(stdin)) { status = 1; break; }
            break;
        }
    }
    for (int k = 0; k < nfiles; k++) {
        if (fps[k] && fps[k] != stdout && fclose(fps[k]) != 0) {
            pb_err("%s: write error: %s", names[k], strerror(errno));
            status = 1;
        }
    }
    free(fps);
    free(names);
    return status || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* cat                                                                 */
/* ------------------------------------------------------------------ */

int pb_cat(int argc, char **argv, const char *name)
{
    (void)name;
    int number = 0, nonblank = 0, squeeze = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        int ok = 1;
        for (const char *p = a + 1; *p; p++)
            if (*p != 'n' && *p != 'b' && *p != 's') { ok = 0; break; }
        if (!ok) { pb_err("invalid option -- '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'n') number = 1;
            else if (*p == 'b') nonblank = 1;
            else if (*p == 's') squeeze = 1;
        }
    }
    if (nonblank) number = 1;
    int nfiles = argc - i;
    int status = 0;
    int plain = (!number && !squeeze);
    for (int fi = 0; fi < (nfiles ? nfiles : 1); fi++) {
        const char *path = nfiles ? argv[i + fi] : "-";
        int is_stdin = 0;
        FILE *fp = NULL;
        if (pb_open_input(path, &fp, &is_stdin) != 0) {
            pb_err("%s: %s", path, strerror(errno));
            status = 1;
            continue;
        }
        if (plain) {
            if (pb_copy_stream(fp, stdout) != 0) {
                if (ferror(fp)) { pb_err("%s: %s", path, strerror(errno)); status = 1; }
                else { pb_err("write error: %s", strerror(errno ? errno : EIO)); status = 1; }
            }
        } else {
            char *line = NULL;
            size_t cap = 0;
            ssize_t n;
            unsigned long long lineno = 0;
            int prev_blank = 0;
            while ((n = getline(&line, &cap, fp)) >= 0) {
                int has_nl = (n > 0 && line[n - 1] == '\n');
                size_t content_len = (size_t)n - (has_nl ? 1u : 0u);
                int blank = (content_len == 0);
                if (squeeze && blank && prev_blank) continue;
                prev_blank = blank;
                if (number && (!nonblank || !blank)) {
                    lineno++;
                    fprintf(stdout, "%6llu\t", lineno);
                }
                if (content_len) fwrite(line, 1u, content_len, stdout);
                if (has_nl) fputc('\n', stdout);
            }
            if (ferror(fp)) { pb_err("%s: %s", path, strerror(errno)); status = 1; }
            free(line);
        }
        pb_close_input(fp, is_stdin);
    }
    return status || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* wc                                                                  */
/* ------------------------------------------------------------------ */

typedef struct {
    char *name;
    unsigned long long lines, words, bytes, chars, maxline;
    int ok;
} WcStat;

static void wc_count_buf(const unsigned char *buf, size_t len, WcStat *st)
{
    st->bytes += len;
    int in_word = 0;
    unsigned long long cur = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = buf[i];
        if (c == '\n') {
            st->lines++;
            if (cur > st->maxline) st->maxline = cur;
            cur = 0;
            in_word = 0;
        } else {
            if (c == '\t') {
                cur = (cur / 8u + 1u) * 8u;
            } else if (c == '\r' || c == '\f' || c == '\v') {
                /* display width 0-ish; count as one for simplicity */
                cur++;
            } else if (c >= 32 && c != 127) {
                cur++;
            }
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
                in_word = 0;
            } else if (!in_word) {
                in_word = 1;
                st->words++;
            }
        }
    }
    if (cur > st->maxline) st->maxline = cur;
    /* chars decoded separately if needed */
    size_t i = 0;
    while (i < len) {
        unsigned char c = buf[i];
        size_t adv = 1;
        if (c >= 0xC2 && c <= 0xDF && i + 1 < len && (buf[i + 1] & 0xC0) == 0x80) adv = 2;
        else if (c >= 0xE0 && c <= 0xEF && i + 2 < len && (buf[i + 1] & 0xC0) == 0x80 && (buf[i + 2] & 0xC0) == 0x80) adv = 3;
        else if (c >= 0xF0 && c <= 0xF4 && i + 3 < len && (buf[i + 1] & 0xC0) == 0x80 && (buf[i + 2] & 0xC0) == 0x80 && (buf[i + 3] & 0xC0) == 0x80) adv = 4;
        st->chars++;
        i += adv;
    }
}

static int wc_count_fp(FILE *fp, WcStat *st)
{
    unsigned char buf[65536];
    for (;;) {
        size_t n = fread(buf, 1u, sizeof(buf), fp);
        if (n > 0) wc_count_buf(buf, n, st);
        if (n < sizeof(buf)) {
            if (ferror(fp)) return -1;
            break;
        }
    }
    return 0;
}

static int digits_u64(unsigned long long v)
{
    int d = 1;
    while (v >= 10) { v /= 10; d++; }
    return d;
}

int pb_wc(int argc, char **argv, const char *name)
{
    (void)name;
    int do_l = 0, do_w = 0, do_c = 0, do_m = 0, do_L = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--lines")) { do_l = 1; continue; }
        if (!strcmp(a, "--words")) { do_w = 1; continue; }
        if (!strcmp(a, "--bytes")) { do_c = 1; do_m = 0; continue; }
        if (!strcmp(a, "--chars")) { do_m = 1; do_c = 0; continue; }
        if (!strcmp(a, "--max-line-length")) { do_L = 1; continue; }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'l': do_l = 1; break;
            case 'w': do_w = 1; break;
            case 'c': do_c = 1; do_m = 0; break;
            case 'm': do_m = 1; do_c = 0; break;
            case 'L': do_L = 1; break;
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    int any = do_l || do_w || do_c || do_m || do_L;
    if (!any) { do_l = do_w = do_c = 1; }
    int nfiles = argc - i;
    /* Always compute all counts for simplicity. */
    (void)do_c; (void)do_m;
    int nrows = nfiles > 0 ? nfiles + (nfiles > 1 ? 1 : 0) : 1;
    WcStat *rows = (WcStat *)calloc((size_t)nrows + 1u, sizeof(WcStat));
    if (!rows) { pb_err("out of memory"); return 1; }
    WcStat *total = nfiles > 1 ? &rows[nfiles] : &rows[0];
    int status = 0;
    if (nfiles == 0) {
        rows[0].name = NULL;
        if (wc_count_fp(stdin, &rows[0]) != 0) { pb_err("standard input: %s", strerror(errno)); status = 1; }
        rows[0].ok = 1;
    } else {
        for (int k = 0; k < nfiles; k++) {
            const char *path = argv[i + k];
            rows[k].name = (char *)path;
            int is_stdin = 0;
            FILE *fp = NULL;
            if (pb_open_input(path, &fp, &is_stdin) != 0) {
                pb_err("%s: %s", path, strerror(errno));
                rows[k].ok = 0;
                status = 1;
                continue;
            }
            rows[k].ok = 1;
            if (wc_count_fp(fp, &rows[k]) != 0) {
                pb_err("%s: %s", path, strerror(errno));
                status = 1;
                rows[k].ok = 0;
            }
            pb_close_input(fp, is_stdin);
            if (rows[k].ok && nfiles > 1) {
                total->lines += rows[k].lines;
                total->words += rows[k].words;
                total->bytes += rows[k].bytes;
                total->chars += rows[k].chars;
                if (rows[k].maxline > total->maxline) total->maxline = rows[k].maxline;
            }
        }
        if (nfiles > 1) total->name = (char *)"total";
    }
    int ncols = (do_l ? 1 : 0) + (do_w ? 1 : 0) + (do_c ? 1 : 0) + (do_m ? 1 : 0) + (do_L ? 1 : 0);
    int width = 1;
    if (nfiles == 0) {
        width = ncols > 1 ? 7 : 1;
    } else if (nfiles == 1) {
        width = 1;
        for (int r = 0; r < nfiles; r++) {
            if (!rows[r].ok) continue;
            if (do_l) { int d = digits_u64(rows[r].lines); if (d > width) width = d; }
            if (do_w) { int d = digits_u64(rows[r].words); if (d > width) width = d; }
            if (do_c) { int d = digits_u64(rows[r].bytes); if (d > width) width = d; }
            if (do_m) { int d = digits_u64(rows[r].chars); if (d > width) width = d; }
            if (do_L) { int d = digits_u64(rows[r].maxline); if (d > width) width = d; }
        }
    } else {
        width = digits_u64(total->bytes);
    }
    for (int r = 0; r < nrows; r++) {
        if (nfiles > 0 && r < nfiles && !rows[r].ok) continue;
        if (nfiles > 1 && r == nfiles && nfiles == 0) continue;
        int ci = 0;
        if (do_l) { if (ci) putchar(' '); printf("%*llu", width, rows[r].lines); ci++; }
        if (do_w) { if (ci) putchar(' '); printf("%*llu", width, rows[r].words); ci++; }
        if (do_c) { if (ci) putchar(' '); printf("%*llu", width, rows[r].bytes); ci++; }
        if (do_m) { if (ci) putchar(' '); printf("%*llu", width, rows[r].chars); ci++; }
        if (do_L) { if (ci) putchar(' '); printf("%*llu", width, rows[r].maxline); ci++; }
        if (nfiles > 0) {
            if (rows[r].name) printf(" %s", rows[r].name);
        }
        putchar('\n');
    }
    free(rows);
    return status || pb_out_error();
}
