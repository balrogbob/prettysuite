/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_sed.c - prettybox v2 sed subset: stream editor with regular-expression
 * addresses/ranges; commands s/// (with numeric occurrence), y///, a, i, c,
 * r, w, p, d, q, = and { ... } blocks. Regex matching reuses searchpretty's
 * original engine; replacement supports & and escapes. */
#include "pb.h"
#include "pc.h"
#include "search.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct {
    int type;                 /* 0 none, 1 line number, 2 $, 3 /regex/ */
    long num;
    char *pat;
    SeRegex *re;
} SedAddr;

typedef struct {
    int kind;                 /* 's','y','a','i','c','r','w','p','d','q','=','{' */
    SedAddr a1, a2;
    int has_a2, negate, in_range;
    char *pat, *repl;
    SeRegex *sre;
    int global, icase, print_flag;
    int nth;                  /* s///N: 1-based occurrence, 0 = first; g+N = Nth onward */
    int block_end;            /* '{': index of last command inside the block */
    FILE *wfp;                /* 'w': lazily opened output file */
} SedCmd;

typedef struct {
    SedCmd *cmds;
    int n, cap;
} SedProg;

static void sed_addr_free(SedAddr *a)
{
    free(a->pat);
    if (a->re) se_regex_free(a->re);
    a->pat = NULL;
    a->re = NULL;
}

static void sed_prog_free(SedProg *pr)
{
    for (int i = 0; i < pr->n; i++) {
        SedCmd *c = &pr->cmds[i];
        sed_addr_free(&c->a1);
        sed_addr_free(&c->a2);
        free(c->pat);
        free(c->repl);
        if (c->sre) se_regex_free(c->sre);
        if (c->wfp) fclose(c->wfp);
    }
    free(pr->cmds);
    pr->cmds = NULL;
    pr->n = pr->cap = 0;
}

static SedCmd *sed_prog_add(SedProg *pr)
{
    if (pr->n == pr->cap) {
        int nc = pr->cap ? pr->cap * 2 : 8;
        SedCmd *n = (SedCmd *)realloc(pr->cmds, sizeof(SedCmd) * (size_t)nc);
        if (!n) return NULL;
        pr->cmds = n;
        pr->cap = nc;
    }
    SedCmd *c = &pr->cmds[pr->n++];
    memset(c, 0, sizeof(*c));
    return c;
}

static void sed_usage(void)
{
    printf("sed - stream editor (practical subset)\n"
           "Usage: sed [OPTION...] SCRIPT [FILE...]\n"
           "       sed [OPTION...] -e SCRIPT... [-f SCRIPTFILE]... [FILE...]\n"
           "  -n, --quiet, --silent      suppress automatic printing of pattern space\n"
           "  -e SCRIPT                 add a script (repeatable)\n"
           "  -f FILE                   read script from FILE (repeatable)\n"
           "  -i[SUFFIX]                edit files in place, optionally saving SUFFIX backup\n"
           "  -E, -r, --regexp-extended use extended regular expressions\n"
           "  -s, --separate            process files as separate streams\n"
           "Commands: [ADDR[,ADDR2]][!] s<d>REGEX<d>REPL<d>[gipN] | y<d>SRC<d>DST<d>\n"
           "          | a\\ TEXT | i\\ TEXT | c\\ TEXT (GNU-style a TEXT accepted too)\n"
           "          | r FILE | w FILE | p | d | q | = | { COMMANDS }\n"
           "Addresses: line number, $ (last line), /REGEX/; ranges are inclusive.\n"
           "Replacement: & is the whole match; \\&, \\\\, \\n, \\t and delimiter\n"
           "escapes are supported. Flags: g global, p print if substituted,\n"
           "i/I case-insensitive, N (1-based) replace only the Nth match; with g\n"
           "replace the Nth and all following matches. y maps equal-length byte\n"
           "strings (escapes \\n \\t \\r \\\\ \\<delim>). a queues text after the\n"
           "current line, i prints text before it, c writes text and starts a new\n"
           "cycle (once at the start of a range), r queues the raw contents of FILE\n"
           "(missing file is ignored), w writes the pattern space plus newline to\n"
           "FILE (created/truncated on first execution of that w command). Queued\n"
           "a/r output is emitted even with -n and after d/q. a/i/c/r/w text or\n"
           "filename runs to the end of line. { ... } groups commands under their\n"
           "own address/negation and may nest; a group whose address does not\n"
           "match skips its entire body on that line.\n"
           "Scripts may separate commands with ; or newline.\n"
           "\\1..\\9 in the replacement insert groups. Subset: no e command, no\n"
           "q exit code, no -z/--null-data or in-place\n"
           "editing of standard input. Without -E patterns are basic regular\n"
           "expressions: \\( \\) \\{ \\} \\+ \\? \\| are the operators.\n");
}

static int sed_ere; /* -E / -r */

/* The engine reads ERE. Without -E a sed pattern is a BRE: there \( \) \{ \} \+ \? \|
 * are the operators and the bare characters are literal. */
static char *sed_to_ere(const char *p)
{
    PcBuf b; size_t n; const char *s = p; int first = 1;
    if (sed_ere) return pb_xstrdup(p);
    pc_buf_init(&b);
    while (*p) {
        if (*p == '\\' && p[1]) {
            if (!strchr("(){}+?|", p[1])) pc_buf_append(&b, p, 1);
            first = p[1] == '(' || p[1] == '|';
            pc_buf_append(&b, p + 1, 1); p += 2; continue;
        }
        if (*p == '[') {
            const char *e = p + 1; if (*e == '^') e++; if (*e == ']') e++;
            while (*e && *e != ']') { if (*e == '[' && e[1] && strchr(":.=", e[1])) { char k = e[1]; for (e += 2; *e && !(*e == k && e[1] == ']'); e++) { } if (*e) e++; } if (*e) e++; }
            if (*e) e++;
            pc_buf_append(&b, p, (size_t)(e - p)); p = e; first = 0; continue;
        }
        if (strchr("(){}+?|", *p) || (*p == '*' && first) || (*p == '^' && !first) || (*p == '$' && p[1] && !(p[1] == '\\' && (p[2] == ')' || p[2] == '|')))) pc_buf_append(&b, "\\", 1);
        first = *p == '^' && (first || p == s);
        pc_buf_append(&b, p++, 1);
    }
    n = b.len; { char *r = pc_buf_take(&b, &n); return r ? r : pb_xstrdup(""); }
}

static int sed_add_regex(SedAddr *a, const char *pat, int icase, char *err, size_t errcap)
{
    if (!pat[0]) { snprintf(err, errcap, "empty regular expression"); return -1; }
    a->pat = pb_xstrdup(pat);
    { char *ere = sed_to_ere(a->pat); a->re = se_regex_compile(ere, icase, err, errcap); free(ere); }
    if (!a->re) return -1;
    return 0;
}

/* Parse a delimiter-terminated string. mode 0 regex (keep regex escapes except
 * an escaped delimiter becomes literal), mode 1 replacement, mode 2 y///
 * transliteration string (escapes \n \t \r and escaped delimiter/backslash
 * become literal bytes). */
static int sed_parse_delimited(const char **pp, char delim, int mode,
                               char **out, int icase, char *err, size_t errcap)
{
    const char *p = *pp;
    PcBuf b;
    pc_buf_init(&b);
    for (;;) {
        if (!*p) { snprintf(err, errcap, "unterminated command"); pc_buf_free(&b); return -1; }
        char c = *p++;
        if (c == delim) break;
        if (c == '\\') {
            if (!*p) { snprintf(err, errcap, "trailing backslash"); pc_buf_free(&b); return -1; }
            char n = *p++;
            if (mode == 1) {
                if (n == 'n') { pc_buf_append(&b, "\n", 1); continue; }
                if (n == 't') { pc_buf_append(&b, "\t", 1); continue; }
                if (n == 'r') { pc_buf_append(&b, "\r", 1); continue; }
                if (n == delim || n == '&' || n == '\\' || (n >= '0' && n <= '9')) {
                    char esc[2] = { '\\', n };
                    pc_buf_append(&b, esc, 2);
                    continue;
                }
                pc_buf_append(&b, &n, 1);
                continue;
            }
            if (mode == 2) {
                if (n == 'n') { pc_buf_append(&b, "\n", 1); continue; }
                if (n == 't') { pc_buf_append(&b, "\t", 1); continue; }
                if (n == 'r') { pc_buf_append(&b, "\r", 1); continue; }
                pc_buf_append(&b, &n, 1);
                continue;
            }
            if (n == delim) { pc_buf_append(&b, &n, 1); continue; }
            char esc[2] = { '\\', n };
            pc_buf_append(&b, esc, 2);
            continue;
        }
        pc_buf_append(&b, &c, 1);
    }
    size_t n = b.len;
    char *s = pc_buf_take(&b, &n);
    if (!s) s = pb_xstrdup("");
    *out = s;
    *pp = p;
    (void)icase;
    return 0;
}

static int sed_parse_addr(const char **pp, SedAddr *a, int icase, char *err, size_t errcap)
{
    const char *p = *pp;
    memset(a, 0, sizeof(*a));
    if (isdigit((unsigned char)*p)) {
        long v = 0;
        while (isdigit((unsigned char)*p)) {
            if (v > 100000000L) { snprintf(err, errcap, "line number too large"); return -1; }
            v = v * 10 + (*p - '0');
            p++;
        }
        a->type = 1;
        a->num = v;
        *pp = p;
        return 0;
    }
    if (*p == '$') { a->type = 2; *pp = p + 1; return 0; }
    if (*p == '/') {
        p++;
        char *pat = NULL;
        if (sed_parse_delimited(&p, '/', 0, &pat, icase, err, errcap) != 0) return -1;
        a->type = 3;
        if (sed_add_regex(a, pat, icase, err, errcap) != 0) { free(pat); return -1; }
        free(pat);
        *pp = p;
        return 0;
    }
    snprintf(err, errcap, "invalid address");
    return -1;
}

static int sed_parse_program_ex(SedProg *pr, const char **pp, int icase, int in_block, char *err, size_t errcap)
{
    const char *p = *pp;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ';') p++;
        if (!*p) break;
        if (*p == '#') { while (*p && *p != '\n') p++; continue; }
        if (*p == '}') {
            if (!in_block) { snprintf(err, errcap, "unexpected '}'"); return -1; }
            p++;
            *pp = p;
            return 0;
        }
        SedCmd *c = sed_prog_add(pr);
        if (!c) { snprintf(err, errcap, "out of memory"); return -1; }
        /* Optional addresses. */
        if (isdigit((unsigned char)*p) || *p == '$' || *p == '/') {
            if (sed_parse_addr(&p, &c->a1, icase, err, errcap) != 0) return -1;
            if (*p == ',') {
                p++;
                if (sed_parse_addr(&p, &c->a2, icase, err, errcap) != 0) return -1;
                c->has_a2 = 1;
            }
        }
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '!') { c->negate = 1; p++; while (*p == ' ' || *p == '\t') p++; }
        if (!*p || *p == '\n' || *p == ';' || *p == '#') {
            snprintf(err, errcap, "missing command");
            return -1;
        }
        char cmd = *p++;
        c->kind = cmd;
        if (cmd == '{') {
            int bidx = pr->n - 1;
            c->block_end = bidx;
            if (sed_parse_program_ex(pr, &p, icase, 1, err, errcap) != 0) return -1;
            pr->cmds[bidx].block_end = pr->n - 1;
            continue;
        } else if (cmd == 's') {
            char delim = *p++;
            if (!delim || delim == '\n' || delim == '\\') {
                snprintf(err, errcap, "invalid s command delimiter");
                return -1;
            }
            char *pat = NULL, *repl = NULL;
            if (sed_parse_delimited(&p, delim, 0, &pat, icase, err, errcap) != 0) return -1;
            if (sed_parse_delimited(&p, delim, 1, &repl, icase, err, errcap) != 0) { free(pat); return -1; }
            int ic = icase;
            for (; *p && *p != ';' && *p != '\n' && *p != '}'; p++) {
                char f = *p;
                if (f == ' ' || f == '\t' || f == '\r') continue;
                if (f == 'g') c->global = 1;
                else if (f == 'p') c->print_flag = 1;
                else if (f == 'i' || f == 'I') ic = 1;
                else if (isdigit((unsigned char)f)) {
                    long n = 0;
                    while (isdigit((unsigned char)*p)) {
                        if (n > 100000000L) { snprintf(err, errcap, "occurrence number too large"); free(pat); free(repl); return -1; }
                        n = n * 10 + (*p - '0');
                        p++;
                    }
                    p--;
                    if (n < 1) { snprintf(err, errcap, "invalid occurrence number 0"); free(pat); free(repl); return -1; }
                    c->nth = (int)n;
                }
                else if (f == '#') { while (*p && *p != '\n') p++; break; }
                else {
                    snprintf(err, errcap, "unsupported s flag '%c'", f);
                    free(pat); free(repl);
                    return -1;
                }
            }
            c->pat = pat;
            c->repl = repl;
            c->icase = ic;
            if (!c->pat[0]) { snprintf(err, errcap, "empty regular expression"); free(pat); free(repl); return -1; }
            { char *ere = sed_to_ere(c->pat); c->sre = se_regex_compile(ere, c->icase, err, errcap); free(ere); }
            if (!c->sre) return -1;
            for (const char *r = c->repl; *r; r++) if (*r == '\\' && r[1]) { r++; if (*r >= '0' && *r <= '9' && *r - '0' > se_regex_group_count(c->sre)) { snprintf(err, errcap, "invalid reference \\%c on s command's RHS", *r); return -1; } }
        } else if (cmd == 'y') {
            char delim = *p++;
            if (!delim || delim == '\n' || delim == '\\') {
                snprintf(err, errcap, "invalid y command delimiter");
                return -1;
            }
            char *src = NULL, *dst = NULL;
            if (sed_parse_delimited(&p, delim, 2, &src, icase, err, errcap) != 0) return -1;
            if (sed_parse_delimited(&p, delim, 2, &dst, icase, err, errcap) != 0) { free(src); return -1; }
            size_t sl = strlen(src), dl = strlen(dst);
            if (sl != dl) {
                snprintf(err, errcap, "strings for y command are different lengths");
                free(src); free(dst);
                return -1;
            }
            for (size_t k = 0; k < sl; k++) {
                for (size_t j = k + 1; j < sl; j++) {
                    if (src[k] == src[j]) {
                        snprintf(err, errcap, "duplicate character '%c' in y source", src[k]);
                        free(src); free(dst);
                        return -1;
                    }
                }
            }
            while (*p == ' ' || *p == '\t' || *p == '\r') p++;
            if (*p && *p != ';' && *p != '\n' && *p != '#' && *p != '}') {
                snprintf(err, errcap, "unexpected text after y command");
                free(src); free(dst);
                return -1;
            }
            if (*p == '#') { while (*p && *p != '\n') p++; }
            c->pat = src;
            c->repl = dst;
        } else if (cmd == 'a' || cmd == 'i' || cmd == 'c') {
            if (*p == '\\') {
                p++;
                if (*p == '\n') p++;
                else if (*p == '\r' && p[1] == '\n') p += 2;
            } else {
                while (*p == ' ' || *p == '\t') p++;
            }
            PcBuf text;
            pc_buf_init(&text);
            while (*p && *p != '\n') {
                if (*p == '\\' && p[1] == '\n') {
                    pc_buf_appendc(&text, '\n');
                    p += 2;
                } else if (*p == '\\' && p[1] == '\r' && p[2] == '\n') {
                    pc_buf_appendc(&text, '\n');
                    p += 3;
                } else {
                    pc_buf_appendc(&text, *p++);
                }
            }
            if (*p == '\n') p++;
            size_t tn = text.len;
            char *tp = pc_buf_take(&text, &tn);
            if (!tp) tp = pb_xstrdup("");
            c->pat = tp;
        } else if (cmd == 'r' || cmd == 'w') {
            while (*p == ' ' || *p == '\t') p++;
            PcBuf name;
            pc_buf_init(&name);
            while (*p && *p != '\n') pc_buf_appendc(&name, *p++);
            while (name.len > 0 && (name.s[name.len - 1] == '\r' || name.s[name.len - 1] == ' ' || name.s[name.len - 1] == '\t')) name.len--;
            if (*p == '\n') p++;
            size_t rn = name.len;
            char *rp = pc_buf_take(&name, &rn);
            if (!rp) rp = pb_xstrdup("");
            if (!rp[0]) { snprintf(err, errcap, "missing filename after %c command", cmd); free(rp); return -1; }
            c->pat = rp;
        } else if (cmd == 'p' || cmd == 'd' || cmd == 'q' || cmd == '=') {
            while (*p == ' ' || *p == '\t' || *p == '\r') p++;
            if (*p && *p != ';' && *p != '\n' && *p != '#' && *p != '}') {
                snprintf(err, errcap, "unexpected text after %c command", cmd);
                return -1;
            }
            if (*p == '#') { while (*p && *p != '\n') p++; }
        } else {
            snprintf(err, errcap, "unsupported command '%c'", cmd);
            return -1;
        }
    }
    if (in_block) { snprintf(err, errcap, "missing '}'"); return -1; }
    *pp = p;
    return 0;
}

static int sed_parse_program(SedProg *pr, const char *script, int icase, char *err, size_t errcap)
{
    const char *p = script;
    return sed_parse_program_ex(pr, &p, icase, 0, err, errcap);
}

static int sed_addr_match(const SedAddr *a, const char *line, int len, long lineno, long total)
{
    if (a->type == 0) return 1;
    if (a->type == 1) return lineno == a->num;
    if (a->type == 2) return lineno == total;
    if (a->type == 3) {
        int ms = 0, ml = 0;
        return se_regex_search(a->re, line, len, &ms, &ml);
    }
    return 0;
}

static int sed_append(PcBuf *b, const void *data, size_t len)
{
    return len ? pc_buf_append(b, (const char *)data, len) : 0;
}

/* Apply one s/// command; returns 1 if a substitution was made, 0 if none, -1 OOM. */
static int sed_substitute(const SedCmd *c, char **ps, size_t *plen)
{
    const char *line = *ps;
    size_t len = *plen;
    PcBuf out;
    pc_buf_init(&out);
    size_t pos = 0;
    int seen = 0, replaced = 0;
    while (pos < len) {
        int ms = 0, ml = 0, caps[2 * SE_REGEX_MAX_GROUPS];
        /* The regex engine anchors ^ to the supplied substring; sed anchors it
         * to the start of the pattern space, so it cannot match again later. */
        if (pos > 0 && c->pat[0] == '^') break;
        if (!se_regex_search_groups(c->sre, line + pos, (int)(len - pos), &ms, &ml, caps, 2 * SE_REGEX_MAX_GROUPS)) break;
        size_t mstart = pos + (size_t)ms;
        size_t mlen = (size_t)ml;
        if (mstart > len) break;
        if (mstart + mlen > len) mlen = len - mstart;
        seen++;
        int do_repl;
        if (c->nth > 0) do_repl = (seen == c->nth) || (c->global && seen > c->nth);
        else if (c->global) do_repl = 1;
        else do_repl = (seen == 1);
        if (!do_repl) {
            /* Keep this match verbatim and continue looking for the target occurrence. */
            if (sed_append(&out, line + pos, (mstart - pos) + mlen) != 0) { pc_buf_free(&out); return -1; }
            size_t next = mstart + mlen;
            if (mlen == 0) {
                if (next < len) {
                    if (sed_append(&out, line + next, 1) != 0) { pc_buf_free(&out); return -1; }
                    next++;
                } else { pos = len; break; }
            }
            pos = next;
            continue;
        }
        if (sed_append(&out, line + pos, mstart - pos) != 0) { pc_buf_free(&out); return -1; }
        const char *r = c->repl;
        while (*r) {
            if (*r == '&') {
                if (sed_append(&out, line + mstart, mlen) != 0) { pc_buf_free(&out); return -1; }
                r++;
            } else if (*r == '\\' && r[1]) {
                r++;
                if (*r >= '0' && *r <= '9') {
                    int g = *r++ - '0';
                    if (caps[2 * g] >= 0 && sed_append(&out, line + pos + caps[2 * g], (size_t)(caps[2 * g + 1] - caps[2 * g])) != 0) { pc_buf_free(&out); return -1; }
                    continue;
                }
                if (sed_append(&out, r, 1) != 0) { pc_buf_free(&out); return -1; }
                r++;
            } else {
                if (sed_append(&out, r, 1) != 0) { pc_buf_free(&out); return -1; }
                r++;
            }
        }
        replaced++;
        size_t next = mstart + mlen;
        if (mlen == 0) {
            if (next < len) {
                if (sed_append(&out, line + next, 1) != 0) { pc_buf_free(&out); return -1; }
                next++;
            } else {
                pos = len;
                break;
            }
        }
        pos = next;
        if (!c->global && (c->nth == 0 || seen >= c->nth)) break;
    }
    if (replaced == 0) { pc_buf_free(&out); return 0; }
    if (pos < len) {
        if (sed_append(&out, line + pos, len - pos) != 0) { pc_buf_free(&out); return -1; }
    }
    size_t nlen = out.len;
    char *nd = pc_buf_take(&out, &nlen);
    if (!nd && nlen) return -1;
    if (!nd) nd = pb_xstrdup("");
    free(*ps);
    *ps = nd;
    *plen = nlen;
    return 1;
}

static long sed_count_lines(const char *data, size_t len)
{
    if (len == 0) return 0;
    long n = 0;
    for (size_t i = 0; i < len; i++) if (data[i] == '\n') n++;
    if (data[len - 1] != '\n') n++;
    return n;
}

static int sed_read_all(const char *path, PcBuf *out);

/* Run program over a buffer, appending output. Returns 0 okay, -1 OOM. */
static int sed_run_buffer(SedProg *pr, const char *data, size_t len, int quiet, PcBuf *out)
{
    for (int i = 0; i < pr->n; i++) pr->cmds[i].in_range = 0;
    long total = sed_count_lines(data, len);
    long lineno = 0;
    size_t pos = 0;
    PcBuf pending;
    memset(&pending, 0, sizeof(pending));
    pc_buf_init(&pending);
    while (pos < len) {
        size_t line_start = pos;
        while (pos < len && data[pos] != '\n') pos++;
        size_t content_len = pos - line_start;
        int had_nl = pos < len && data[pos] == '\n';
        if (had_nl) pos++;
        lineno++;
        char *ps = (char *)malloc(content_len + 1);
        if (!ps) { pc_buf_free(&pending); return -1; }
        if (content_len) memcpy(ps, data + line_start, content_len);
        ps[content_len] = '\0';
        size_t plen = content_len;
        int deleted = 0, quit = 0, skip_until = -1;
        for (int i = 0; i < pr->n; i++) {
            if (skip_until >= i) {
                i = skip_until;
                skip_until = -1;
                continue;
            }
            SedCmd *c = &pr->cmds[i];
            int matched = 0, end_range = 0;
            int was_in_range = c->in_range;
            if (c->a1.type == 0) {
                matched = 1;
            } else if (c->has_a2) {
                if (!c->in_range) {
                    if (sed_addr_match(&c->a1, ps, (int)plen, lineno, total)) {
                        c->in_range = 1;
                        matched = 1;
                        if (sed_addr_match(&c->a2, ps, (int)plen, lineno, total)) end_range = 1;
                    }
                } else {
                    matched = 1;
                    if (sed_addr_match(&c->a2, ps, (int)plen, lineno, total)) end_range = 1;
                }
            } else {
                matched = sed_addr_match(&c->a1, ps, (int)plen, lineno, total);
            }
            if (c->negate) matched = !matched;
            if (c->kind == '{') {
                if (!matched) {
                    if (end_range) c->in_range = 0;
                    if (c->block_end > i) skip_until = c->block_end;
                } else if (end_range) {
                    c->in_range = 0;
                }
                continue;
            }
            if (matched) {
                if (c->kind == '=') {
                    char nb[64];
                    int n = snprintf(nb, sizeof(nb), "%ld\n", lineno);
                    if (n > 0 && sed_append(out, nb, (size_t)n) != 0) { pc_buf_free(&pending); free(ps); return -1; }
                } else if (c->kind == 'p') {
                    if (sed_append(out, ps, plen) != 0 || sed_append(out, "\n", 1) != 0) { pc_buf_free(&pending); free(ps); return -1; }
                } else if (c->kind == 'd') {
                    deleted = 1;
                    if (end_range) c->in_range = 0;
                    break;
                } else if (c->kind == 'q') {
                    quit = 1;
                    if (end_range) c->in_range = 0;
                    break;
                } else if (c->kind == 's') {
                    int r = sed_substitute(c, &ps, &plen);
                    if (r < 0) { pc_buf_free(&pending); free(ps); return -1; }
                    if (r && c->print_flag) {
                        if (sed_append(out, ps, plen) != 0 || sed_append(out, "\n", 1) != 0) { pc_buf_free(&pending); free(ps); return -1; }
                    }
                } else if (c->kind == 'y') {
                    size_t sl = strlen(c->pat);
                    for (size_t k = 0; k < plen; k++) {
                        const char *hit = (const char *)memchr(c->pat, ps[k], sl);
                        if (hit) ps[k] = c->repl[hit - c->pat];
                    }
                } else if (c->kind == 'i') {
                    if (sed_append(out, c->pat, strlen(c->pat)) != 0 || sed_append(out, "\n", 1) != 0) { pc_buf_free(&pending); free(ps); return -1; }
                } else if (c->kind == 'a') {
                    if (sed_append(&pending, c->pat, strlen(c->pat)) != 0 || sed_append(&pending, "\n", 1) != 0) { pc_buf_free(&pending); free(ps); return -1; }
                } else if (c->kind == 'r') {
                    PcBuf rf;
                    memset(&rf, 0, sizeof(rf));
                    pc_buf_init(&rf);
                    if (sed_read_all(c->pat, &rf) == 0 && rf.len > 0) {
                        if (sed_append(&pending, rf.s, rf.len) != 0) { pc_buf_free(&rf); pc_buf_free(&pending); free(ps); return -1; }
                    }
                    pc_buf_free(&rf);
                } else if (c->kind == 'w') {
                    if (!c->wfp) c->wfp = fopen(c->pat, "wb");
                    if (!c->wfp) {
                        pb_err("%s: %s", c->pat, strerror(errno));
                        pc_buf_free(&pending); free(ps); return -1;
                    }
                    if (plen && fwrite(ps, 1, plen, c->wfp) != plen) {
                        pb_err("%s: write error", c->pat);
                        pc_buf_free(&pending); free(ps); return -1;
                    }
                    if (fputc('\n', c->wfp) == EOF) {
                        pb_err("%s: write error", c->pat);
                        pc_buf_free(&pending); free(ps); return -1;
                    }
                } else if (c->kind == 'c') {
                    int emit = !(c->has_a2 && was_in_range);
                    if (emit && (sed_append(out, c->pat, strlen(c->pat)) != 0 || sed_append(out, "\n", 1) != 0)) { pc_buf_free(&pending); free(ps); return -1; }
                    deleted = 1;
                    if (end_range) c->in_range = 0;
                    break;
                }
            }
            if (end_range) c->in_range = 0;
        }
        if (!quiet && !deleted) {
            if (sed_append(out, ps, plen) != 0 ||
                (had_nl && sed_append(out, "\n", 1) != 0)) { pc_buf_free(&pending); free(ps); return -1; }
        }
        if (pending.len) {
            if (sed_append(out, pending.s, pending.len) != 0) { pc_buf_free(&pending); free(ps); return -1; }
            pc_buf_clear(&pending);
        }
        free(ps);
        if (quit) break;
    }
    pc_buf_free(&pending);
    return 0;
}

static int sed_read_all(const char *path, PcBuf *out)
{
    FILE *fp = NULL;
    int is_stdin = 0;
    if (pb_open_input(path, &fp, &is_stdin) != 0) return -1;
    size_t n = 0;
    char *p = pb_read_limit(fp, 0, &n);
    pb_close_input(fp, is_stdin);
    if (!p) return -1;
    int rc = pc_buf_append(out, p, n);
    free(p);
    return rc == 0 ? 0 : -1;
}

static int sed_write_output(const char *path, const char *data, size_t len)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    int ok = pb_write_all(fp, data, len) == 0;
    if (fclose(fp) != 0) ok = 0;
    if (!ok) remove(path);
    return ok ? 0 : -1;
}

static int sed_in_place(SedProg *pr, const char *path, const char *suffix, int quiet)
{
    PcBuf input;
    pc_buf_init(&input);
    if (sed_read_all(path, &input) != 0) {
        pb_err("%s: %s", path, strerror(errno));
        pc_buf_free(&input);
        return 1;
    }
    PcBuf out;
    pc_buf_init(&out);
    int rc = sed_run_buffer(pr, input.s ? input.s : "", input.len, quiet, &out);
    pc_buf_free(&input);
    if (rc != 0) { pc_buf_free(&out); pb_err("out of memory"); return 1; }
    size_t tmplen = strlen(path) + 16;
    char *tmp = (char *)malloc(tmplen);
    if (!tmp) { pc_buf_free(&out); pb_err("out of memory"); return 1; }
    snprintf(tmp, tmplen, "%s.pbsedtmp", path);
    size_t outlen = out.len;
    char *outdata = pc_buf_take(&out, &outlen);
    int wrc = sed_write_output(tmp, outdata ? outdata : "", outlen);
    free(outdata);
    pc_buf_free(&out);
    if (wrc != 0) {
        pb_err("%s: cannot write temporary file", tmp);
        free(tmp);
        return 1;
    }
    if (suffix && suffix[0]) {
        size_t blen = strlen(path) + strlen(suffix) + 1;
        char *bak = (char *)malloc(blen);
        if (!bak) { remove(tmp); free(tmp); pb_err("out of memory"); return 1; }
        snprintf(bak, blen, "%s%s", path, suffix);
        remove(bak);
        if (rename(path, bak) != 0) {
            pb_err("%s: cannot create backup %s: %s", path, bak, strerror(errno));
            remove(tmp);
            free(bak);
            free(tmp);
            return 1;
        }
        free(bak);
    } else {
        remove(path);
    }
    if (rename(tmp, path) != 0) {
        pb_err("%s: cannot replace file: %s", path, strerror(errno));
        remove(tmp);
        free(tmp);
        return 1;
    }
    free(tmp);
    return 0;
}

int pb_sed(int argc, char **argv, const char *name)
{
    (void)name;
    int quiet = 0, separate = 0, icase = 0, inplace = 0;
    const char *suffix = "";
    PcBuf script;
    pc_buf_init(&script);
    int have_script = 0;
    char **files = (char **)malloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1));
    if (!files) { pb_err("out of memory"); return 1; }
    int nfiles = 0;
    int i = 1;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { sed_usage(); free(files); pc_buf_free(&script); return 0; }
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (a[0] == '-' && a[1] == '-') {
            if (!strcmp(a, "--quiet") || !strcmp(a, "--silent")) quiet = 1;
            else if (!strcmp(a, "--regexp-extended")) sed_ere = 1;
            else if (!strcmp(a, "--separate")) separate = 1;
            else { pb_err("unsupported option %s", a); free(files); pc_buf_free(&script); return 2; }
            continue;
        }
        for (size_t k = 1; a[k]; k++) {
            char c = a[k];
            if (c == 'n') quiet = 1;
            else if (c == 'E' || c == 'r') sed_ere = 1;
            else if (c == 's') separate = 1;
            else if (c == 'i') {
                inplace = 1;
                suffix = a + k + 1;
                break;
            } else if (c == 'e' || c == 'f') {
                const char *v;
                if (a[k + 1]) v = a + k + 1;
                else if (i + 1 < argc) v = argv[++i];
                else { pb_err("-%c requires an argument", c); free(files); pc_buf_free(&script); return 2; }
                if (have_script) pc_buf_append(&script, "\n", 1);
                if (c == 'e') {
                    pc_buf_append(&script, v, strlen(v));
                } else {
                    PcBuf sf;
                    pc_buf_init(&sf);
                    if (sed_read_all(v, &sf) != 0) {
                        pb_err("%s: %s", v, strerror(errno));
                        pc_buf_free(&sf); free(files); pc_buf_free(&script);
                        return 2;
                    }
                    if (sf.len) pc_buf_append(&script, sf.s ? sf.s : "", sf.len);
                    pc_buf_free(&sf);
                }
                have_script = 1;
                break;
            } else if (c == 'z') {
                pb_err("-z/--null-data is not supported");
                free(files); pc_buf_free(&script); return 2;
            } else {
                pb_err("unsupported option -%c", c);
                free(files); pc_buf_free(&script); return 2;
            }
        }
    }
    if (!have_script) {
        if (i >= argc) {
            pb_err("missing script");
            free(files); pc_buf_free(&script); return 2;
        }
        pc_buf_append(&script, argv[i], strlen(argv[i]));
        have_script = 1;
        i++;
    }
    for (; i < argc; i++) files[nfiles++] = argv[i];
    if (inplace && nfiles == 0) {
        pb_err("-i requires file operands (in-place editing of stdin is not supported)");
        free(files); pc_buf_free(&script); return 2;
    }
    SedProg pr;
    memset(&pr, 0, sizeof(pr));
    char err[256] = "";
    size_t script_len = script.len;
    char *script_text = pc_buf_take(&script, &script_len);
    if (sed_parse_program(&pr, script_text ? script_text : "", icase, err, sizeof(err)) != 0) {
        pb_err("%s", err[0] ? err : "script error");
        free(script_text);
        sed_prog_free(&pr);
        free(files);
        return 1;
    }
    free(script_text);
    int rc = 0;
    if (inplace) {
        for (int fi = 0; fi < nfiles; fi++) {
            int r = sed_in_place(&pr, files[fi], suffix, quiet);
            if (r != 0) rc = r;
        }
    } else if (separate) {
        for (int fi = 0; fi < nfiles; fi++) {
            PcBuf input, out;
            pc_buf_init(&input); pc_buf_init(&out);
            if (sed_read_all(files[fi], &input) != 0) {
                pb_err("%s: %s", files[fi], strerror(errno));
                rc = 1;
            } else if (sed_run_buffer(&pr, input.s ? input.s : "", input.len, quiet, &out) != 0) {
                pb_err("out of memory"); rc = 1;
            } else if (out.len) {
                size_t outlen = out.len;
                char *od = pc_buf_take(&out, &outlen);
                if (od && pb_write_all(stdout, od, outlen) != 0) rc = 1;
                free(od);
            }
            pc_buf_free(&input); pc_buf_free(&out);
        }
        if (nfiles == 0) {
            PcBuf input, out;
            pc_buf_init(&input); pc_buf_init(&out);
            if (sed_read_all("-", &input) != 0) { pb_err("read error on standard input"); rc = 1; }
            else if (sed_run_buffer(&pr, input.s ? input.s : "", input.len, quiet, &out) != 0) { pb_err("out of memory"); rc = 1; }
            else if (out.len) {
                size_t outlen = out.len;
                char *od = pc_buf_take(&out, &outlen);
                if (od && pb_write_all(stdout, od, outlen) != 0) rc = 1;
                free(od);
            }
            pc_buf_free(&input); pc_buf_free(&out);
        }
    } else {
        PcBuf input, out;
        pc_buf_init(&input); pc_buf_init(&out);
        int read_err = 0;
        if (nfiles == 0) {
            if (sed_read_all("-", &input) != 0) { pb_err("read error on standard input"); read_err = 1; }
        } else {
            for (int fi = 0; fi < nfiles; fi++) {
                if (sed_read_all(files[fi], &input) != 0) {
                    pb_err("%s: %s", files[fi], strerror(errno));
                    read_err = 1;
                }
            }
        }
        if (read_err) rc = 1;
        if (sed_run_buffer(&pr, input.s ? input.s : "", input.len, quiet, &out) != 0) {
            pb_err("out of memory"); rc = 1;
        } else if (out.len && !read_err) {
            size_t outlen = out.len;
            char *od = pc_buf_take(&out, &outlen);
            if (od && pb_write_all(stdout, od, outlen) != 0) { pb_err("write error"); rc = 1; }
            free(od);
        }
        pc_buf_free(&input); pc_buf_free(&out);
    }
    sed_prog_free(&pr);
    free(files);
    pc_buf_free(&script);
    return rc;
}
