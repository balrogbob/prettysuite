/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_search.c - prettybox v2 scripting applets: grep, find and xargs.
 * grep/find reuse searchpretty's original regex and glob matchers. */
#define _GNU_SOURCE
#include "pb.h"
#include "search.h"
#include "pc.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

/* ================================================================== */
/* grep                                                               */
/* ================================================================== */

#define GREP_MAX_PATS 64
#define GREP_MAX_FILTERS 32

typedef struct {
    char *text;
    SeRegex *re;
    int fixed;
} GrepPat;

typedef struct {
    GrepPat pats[GREP_MAX_PATS];
    int npats;
    int fixed, icase, invert, only, line_num, count, list_match, list_nomatch;
    int quiet, no_messages, with_name, no_name, recursive;
    int word, whole;
    int have_max;
    int max_count;
    char *includes[GREP_MAX_FILTERS];
    int nincludes;
    char *excludes[GREP_MAX_FILTERS];
    int nexcludes;
    int any_selected;
    int had_error;
} GrepOpts;

static void grep_opts_free(GrepOpts *o)
{
    for (int i = 0; i < o->npats; i++) {
        free(o->pats[i].text);
        if (o->pats[i].re) se_regex_free(o->pats[i].re);
    }
    for (int i = 0; i < o->nincludes; i++) free(o->includes[i]);
    for (int i = 0; i < o->nexcludes; i++) free(o->excludes[i]);
    memset(o, 0, sizeof(*o));
}

static int grep_add_filter(char **arr, int *n, const char *pat)
{
    if (*n >= GREP_MAX_FILTERS) {
        pb_err("too many --include/--exclude patterns");
        return -1;
    }
    arr[(*n)++] = pb_xstrdup(pat);
    return 0;
}

static int grep_compile(GrepOpts *o, char *err, size_t errcap)
{
    for (int i = 0; i < o->npats; i++) {
        GrepPat *p = &o->pats[i];
        p->fixed = o->fixed;
        if (p->text[0] == '\0') {
            /* GNU grep's empty pattern matches every line; the regex engine
             * rejects empty expressions, so use the fixed empty pattern. */
            p->fixed = 1;
            p->re = NULL;
            continue;
        }
        if (o->fixed) {
            p->re = NULL;
            if (o->whole) continue;
            continue;
        }
        char *pat = p->text;
        char wrapped[SE_MAX_QUERY * 2 + 16];
        if (o->whole) {
            if (strlen(pat) + 8 >= sizeof(wrapped)) {
                snprintf(err, errcap, "pattern too long");
                return -1;
            }
            snprintf(wrapped, sizeof(wrapped), "^(?:%s)$", pat);
            pat = wrapped;
        }
        p->re = se_regex_compile(pat, o->icase, err, errcap);
        if (!p->re) return -1;
    }
    return 0;
}

static int grep_add_pattern_text(GrepOpts *o, const char *text, size_t len, char *err, size_t errcap)
{
    if (o->npats >= GREP_MAX_PATS) {
        snprintf(err, errcap, "too many patterns");
        return -1;
    }
    char *copy = (char *)malloc(len + 1);
    if (!copy) { snprintf(err, errcap, "out of memory"); return -1; }
    if (len) memcpy(copy, text, len);
    copy[len] = '\0';
    o->pats[o->npats++].text = copy;
    return 0;
}

static int grep_pattern_file(GrepOpts *o, const char *path, char *err, size_t errcap)
{
    FILE *fp = strcmp(path, "-") ? fopen(path, "rb") : stdin;
    if (!fp) {
        snprintf(err, errcap, "%s: %s", path, strerror(errno));
        return -1;
    }
    size_t len = 0;
    char *data = pb_read_limit(fp, 0, &len);
    if (fp != stdin) fclose(fp);
    if (!data) {
        snprintf(err, errcap, "%s: read error", path);
        return -1;
    }
    size_t ulen = len;
    size_t pos = 0;
    while (pos < ulen) {
        size_t start = pos;
        while (pos < ulen && data[pos] != '\n') pos++;
        size_t end = pos;
        if (grep_add_pattern_text(o, data + start, end - start, err, errcap) != 0) {
            free(data);
            return -1;
        }
        if (pos >= ulen) break;
        pos++;
    }
    free(data);
    return 0;
}

static int grep_ci_eq_char(char a, char b)
{
    return tolower((unsigned char)a) == tolower((unsigned char)b);
}

static int grep_substr_at(const char *line, size_t len, size_t at, const char *pat, size_t plen,
                          int icase)
{
    if (at + plen > len) return 0;
    for (size_t i = 0; i < plen; i++) {
        if (icase) {
            if (!grep_ci_eq_char(line[at + i], pat[i])) return 0;
        } else if (line[at + i] != pat[i]) return 0;
    }
    return 1;
}

static int grep_is_word(unsigned char c)
{
    return isalnum(c) || c == '_';
}

static int grep_word_ok(const char *line, size_t len, size_t start, size_t mlen)
{
    if (start > 0 && grep_is_word((unsigned char)line[start - 1])) return 0;
    if (start + mlen < len && grep_is_word((unsigned char)line[start + mlen])) return 0;
    return 1;
}

static int grep_find_fixed(const GrepPat *p, const char *line, size_t len, size_t from,
                           const GrepOpts *o, size_t *out_start, size_t *out_len)
{
    const char *pat = p->text;
    size_t plen = strlen(pat);
    if (plen == 0) {
        if (from > len) return 0;
        if (o->whole && len != 0) return 0;
        *out_start = from;
        *out_len = 0;
        return 1;
    }
    if (o->whole) {
        if (from != 0 || len != plen) return 0;
        if (grep_substr_at(line, len, 0, pat, plen, o->icase)) {
            *out_start = 0;
            *out_len = plen;
            return 1;
        }
        return 0;
    }
    for (size_t at = from; at + plen <= len; at++) {
        if (!grep_substr_at(line, len, at, pat, plen, o->icase)) continue;
        if (o->word && !grep_word_ok(line, len, at, plen)) continue;
        *out_start = at;
        *out_len = plen;
        return 1;
    }
    return 0;
}

static int grep_find_regex(const GrepPat *p, const char *line, size_t len, size_t from,
                           const GrepOpts *o, size_t *out_start, size_t *out_len)
{
    if (!p->re || from > len) return 0;
    size_t off = from;
    for (;;) {
        int ms = 0, ml = 0;
        if (!se_regex_search(p->re, line + off, (int)(len - off), &ms, &ml)) return 0;
        size_t start = off + (size_t)ms;
        size_t mlen = (size_t)(ml < 0 ? 0 : ml);
        if (start > len) return 0;
        if (start + mlen > len) mlen = len - start;
        if (o->word && !grep_word_ok(line, len, start, mlen)) {
            if (start >= len) return 0;
            off = start + 1;
            if (off > len) return 0;
            continue;
        }
        *out_start = start;
        *out_len = mlen;
        return 1;
    }
}

static int grep_find_any(const GrepOpts *o, const char *line, size_t len, size_t from,
                         size_t *out_start, size_t *out_len)
{
    int best = -1;
    size_t bs = 0, bl = 0;
    for (int i = 0; i < o->npats; i++) {
        size_t s = 0, l = 0;
        int ok = o->pats[i].fixed
                     ? grep_find_fixed(&o->pats[i], line, len, from, o, &s, &l)
                     : grep_find_regex(&o->pats[i], line, len, from, o, &s, &l);
        if (!ok) continue;
        if (best < 0 || s < bs) { best = i; bs = s; bl = l; }
    }
    if (best < 0) return 0;
    *out_start = bs;
    *out_len = bl;
    return 1;
}

static void grep_write_prefix(const GrepOpts *o, const char *label, int lineno, int have_line)
{
    if (o->quiet) return;
    if (o->with_name && label) {
        fputs(label, stdout);
        fputc(':', stdout);
    }
    if (have_line && o->line_num) printf("%d:", lineno);
}

static int grep_emit_line(const GrepOpts *o, const char *label, int lineno, const char *line,
                          size_t len, int is_selected, int any_match)
{
    (void)any_match;
    if (o->quiet) return 0;
    if (o->count) return 0;
    if (o->list_match || o->list_nomatch) return 0;
    if (o->only) {
        if (!is_selected || o->invert) return 0;
        size_t from = 0;
        for (;;) {
            size_t s = 0, l = 0;
            if (!grep_find_any(o, line, len, from, &s, &l)) break;
            grep_write_prefix(o, label, lineno, 1);
            if (l) fwrite(line + s, 1, l, stdout);
            fputc('\n', stdout);
            if (s + l <= from) from = s + 1;
            else from = s + l;
            if (from > len) break;
        }
        return 0;
    }
    grep_write_prefix(o, label, lineno, 1);
    if (len) fwrite(line, 1, len, stdout);
    fputc('\n', stdout);
    return 0;
}

static int grep_include_ok(const GrepOpts *o, const char *base)
{
    if (o->nincludes > 0) {
        int matched = 0;
        for (int i = 0; i < o->nincludes; i++)
            if (se_glob_match(o->includes[i], base, o->icase)) { matched = 1; break; }
        if (!matched) return 0;
    }
    for (int i = 0; i < o->nexcludes; i++)
        if (se_glob_match(o->excludes[i], base, o->icase)) return 0;
    return 1;
}

static int grep_file(const GrepOpts *o, const char *path, FILE *fp, const char *label, int is_stdin)
{
    (void)is_stdin;
    size_t ulen = 0;
    char *data = pb_read_limit(fp, 0, &ulen);
    if (!data) {
        if (!o->no_messages) pb_err("%s: read error", label ? label : path);
        return -1;
    }
    size_t len = ulen;
    size_t pos = 0;
    int lineno = 0;
    int selected_lines = 0;
    int selected_any = 0;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && data[pos] != '\n') pos++;
        size_t end = pos;
        if (end > start && data[end - 1] == '\r') end--;
        lineno++;
        size_t from = 0, s = 0, l = 0;
        int matched = grep_find_any(o, data + start, end - start, from, &s, &l);
        int selected = o->invert ? !matched : matched;
        if (selected) {
            selected_lines++;
            selected_any = 1;
            if (o->list_match) {
                if (!o->quiet && label) { fputs(label, stdout); fputc('\n', stdout); }
                break;
            }
            if (!o->count && !o->quiet) grep_emit_line(o, label, lineno, data + start, end - start, 1, matched);
            if (o->quiet) {
                free(data);
                return 1;
            }
            if (o->have_max && selected_lines >= o->max_count) break;
        } else if (o->list_nomatch) {
            /* keep scanning to confirm there are no selected lines */
        }
        if (pos >= len) break;
        pos++;
    }
    if (!o->quiet) {
        if (o->count) {
            if (o->with_name && label) { fputs(label, stdout); fputc(':', stdout); }
            printf("%d\n", selected_lines);
        } else if (o->list_nomatch) {
            if (!selected_any && label) { fputs(label, stdout); fputc('\n', stdout); }
        }
    }
    if (selected_any && !o->list_nomatch) {
        /* any_selected is accumulated by caller via return value */
    }
    free(data);
    return selected_any;
}

static int grep_walk(GrepOpts *o, const char *path, int depth, char ***list, int *n, int *cap)
{
    if (depth > 64) return 0;
    struct stat st;
    if (lstat(path, &st) != 0) {
        if (!o->no_messages) pb_err("%s: %s", path, strerror(errno));
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (!d) {
            if (!o->no_messages) pb_err("%s: %s", path, strerror(errno));
            return -1;
        }
        char **names = NULL;
        int nn = 0, nc = 0;
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            if (nn == nc) {
                int ncap = nc ? nc * 2 : 16;
                char **na = (char **)realloc(names, sizeof(char *) * (size_t)ncap);
                if (!na) { closedir(d); for (int k = 0; k < nn; k++) free(names[k]); free(names); return -1; }
                names = na; nc = ncap;
            }
            names[nn++] = pb_xstrdup(de->d_name);
        }
        closedir(d);
        for (int i = 0; i < nn; i++)
            for (int j = i + 1; j < nn; j++)
                if (strcmp(names[i], names[j]) > 0) { char *t = names[i]; names[i] = names[j]; names[j] = t; }
        int rc = 0;
        for (int i = 0; i < nn; i++) {
            size_t plen = strlen(path) + strlen(names[i]) + 2;
            char *child = (char *)malloc(plen);
            if (!child) { rc = -1; break; }
            if (!strcmp(path, "/")) snprintf(child, plen, "/%s", names[i]);
            else snprintf(child, plen, "%s/%s", path, names[i]);
            struct stat cst;
            if (lstat(child, &cst) == 0 && S_ISDIR(cst.st_mode)) {
                if (grep_walk(o, child, depth + 1, list, n, cap) != 0) rc = -1;
            } else if (lstat(child, &cst) == 0 && S_ISREG(cst.st_mode)) {
                const char *base = strrchr(child, '/');
                base = base ? base + 1 : child;
                if (grep_include_ok(o, base)) {
                    if (*n == *cap) {
                        int ncap = *cap ? *cap * 2 : 32;
                        char **nl = (char **)realloc(*list, sizeof(char *) * (size_t)ncap);
                        if (!nl) { rc = -1; free(child); break; }
                        *list = nl; *cap = ncap;
                    }
                    (*list)[(*n)++] = child;
                    child = NULL;
                }
            }
            free(child);
        }
        for (int i = 0; i < nn; i++) free(names[i]);
        free(names);
        return rc;
    }
    if (S_ISREG(st.st_mode)) {
        const char *base = strrchr(path, '/');
        base = base ? base + 1 : path;
        if (!grep_include_ok(o, base)) return 0;
        if (*n == *cap) {
            int ncap = *cap ? *cap * 2 : 32;
            char **nl = (char **)realloc(*list, sizeof(char *) * (size_t)ncap);
            if (!nl) return -1;
            *list = nl; *cap = ncap;
        }
        (*list)[(*n)++] = pb_xstrdup(path);
        return 0;
    }
    return 0;
}

static int grep_cmp_paths(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void grep_usage(void)
{
    printf("grep - print lines matching a pattern\n"
           "Usage: grep [OPTION...] PATTERNS [FILE...]\n"
           "  -e PATTERN, -f FILE     pattern / pattern file (may repeat)\n"
           "  -E, -F, -G              regex (default), fixed strings (others map to regex)\n"
           "  -i, -v, -n, -c, -l, -L  ignore case, invert, line numbers, count,\n"
           "                          files with matches / without matches\n"
           "  -o, -w, -x, -q, -s      only matching, word/line match, quiet, no messages\n"
           "  -r, -R                  recurse into directories\n"
           "  -h, -H, -m N            suppress/force filenames, stop after N matches/file\n"
           "  --include=GLOB, --exclude=GLOB   recursive filename filters\n"
           "Supported subset: no context lines (-A/-B/-C), binary-file special cases,\n"
           "color, PCRE, or -z/--null-data; multiple patterns use the leftmost match.\n");
}

int pb_grep(int argc, char **argv, const char *name)
{
    (void)name;
    GrepOpts o;
    memset(&o, 0, sizeof(o));
    int want_help = 0;
    char **files = NULL;
    int nfiles = 0, cfiles = 0;
    int have_pattern_opt = 0;
    int i = 1;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { want_help = 1; break; }
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] == '-' && a[1] == '-') {
            if (!strncmp(a, "--include=", 10)) { grep_add_filter(o.includes, &o.nincludes, a + 10); continue; }
            if (!strncmp(a, "--exclude=", 10)) { grep_add_filter(o.excludes, &o.nexcludes, a + 10); continue; }
            if (!strcmp(a, "--ignore-case")) { o.icase = 1; continue; }
            if (!strcmp(a, "--invert-match")) { o.invert = 1; continue; }
            if (!strcmp(a, "--line-number")) { o.line_num = 1; continue; }
            if (!strcmp(a, "--count")) { o.count = 1; continue; }
            if (!strcmp(a, "--files-with-matches")) { o.list_match = 1; continue; }
            if (!strcmp(a, "--files-without-match")) { o.list_nomatch = 1; continue; }
            if (!strcmp(a, "--quiet") || !strcmp(a, "--silent")) { o.quiet = 1; continue; }
            if (!strcmp(a, "--only-matching")) { o.only = 1; continue; }
            if (!strcmp(a, "--word-regexp")) { o.word = 1; continue; }
            if (!strcmp(a, "--line-regexp")) { o.whole = 1; continue; }
            if (!strcmp(a, "--recursive")) { o.recursive = 1; continue; }
            if (!strcmp(a, "--fixed-strings")) { o.fixed = 1; continue; }
            if (!strcmp(a, "--extended-regexp") || !strcmp(a, "--basic-regexp")) { o.fixed = 0; continue; }
            if (!strcmp(a, "--no-filename")) { o.no_name = 1; continue; }
            if (!strcmp(a, "--with-filename")) { o.with_name = 1; continue; }
            if (!strcmp(a, "--no-messages")) { o.no_messages = 1; continue; }
            if (!strncmp(a, "--regexp=", 9)) {
                char perr[256] = "";
                if (grep_add_pattern_text(&o, a + 9, strlen(a + 9), perr, sizeof(perr)) != 0) {
                    pb_err("%s", perr[0] ? perr : "invalid pattern");
                    goto done;
                }
                have_pattern_opt = 1;
                continue;
            }
            if (!strncmp(a, "--file=", 7)) {
                char err[256] = "";
                if (grep_pattern_file(&o, a + 7, err, sizeof(err)) != 0) { pb_err("%s", err); goto done; }
                have_pattern_opt = 1;
                continue;
            }
            if (!strncmp(a, "--max-count=", 12)) {
                long long v = 0;
                if (pb_parse_ll(a + 12, &v) != 0 || v < 0) { pb_err("invalid --max-count"); goto done; }
                o.have_max = 1; o.max_count = (int)v;
                continue;
            }
            pb_err("unknown option %s", a);
            goto done;
        }
        if (a[0] == '-' && a[1]) {
            for (size_t k = 1; a[k]; k++) {
                char c = a[k];
                const char *arg = NULL;
                if (c == 'e' || c == 'f' || c == 'm') {
                    if (a[k + 1]) arg = a + k + 1;
                    else if (i + 1 < argc) arg = argv[++i];
                    else { pb_err("option -%c needs an argument", c); goto done; }
                    if (c == 'e') {
                        char err[256] = "";
                        if (grep_add_pattern_text(&o, arg, strlen(arg), err, sizeof(err)) != 0) {
                            pb_err("%s", err); goto done;
                        }
                        have_pattern_opt = 1;
                    } else if (c == 'f') {
                        char err[256] = "";
                        if (grep_pattern_file(&o, arg, err, sizeof(err)) != 0) {
                            pb_err("%s", err); goto done;
                        }
                        have_pattern_opt = 1;
                    } else {
                        long long v = 0;
                        if (pb_parse_ll(arg, &v) != 0 || v < 0) { pb_err("invalid -m count"); goto done; }
                        o.have_max = 1; o.max_count = (int)v;
                    }
                    break;
                }
                switch (c) {
                case 'E': case 'G': o.fixed = 0; break;
                case 'F': o.fixed = 1; break;
                case 'i': o.icase = 1; break;
                case 'v': o.invert = 1; break;
                case 'n': o.line_num = 1; break;
                case 'c': o.count = 1; break;
                case 'l': o.list_match = 1; break;
                case 'L': o.list_nomatch = 1; break;
                case 'q': o.quiet = 1; break;
                case 'o': o.only = 1; break;
                case 'w': o.word = 1; break;
                case 'x': o.whole = 1; break;
                case 'r': case 'R': o.recursive = 1; break;
                case 'h': o.no_name = 1; break;
                case 'H': o.with_name = 1; break;
                case 's': o.no_messages = 1; break;
                case 'a': break;
                default:
                    pb_err("unsupported option -%c", c);
                    goto done;
                }
            }
            continue;
        }
        break;
    }
    if (want_help) { grep_usage(); memset(&o, 0, sizeof(o)); return 0; }
    if (!have_pattern_opt) {
        if (i >= argc) { pb_err("missing pattern"); goto done; }
        char err[256] = "";
        if (grep_add_pattern_text(&o, argv[i], strlen(argv[i]), err, sizeof(err)) != 0) {
            pb_err("%s", err); goto done;
        }
        i++;
    }
    for (; i < argc; i++) {
        if (nfiles == cfiles) {
            int ncap = cfiles ? cfiles * 2 : 8;
            char **nf = (char **)realloc(files, sizeof(char *) * (size_t)ncap);
            if (!nf) { pb_err("out of memory"); goto done; }
            files = nf; cfiles = ncap;
        }
        files[nfiles++] = argv[i];
    }
    {
        char err[256] = "";
        if (grep_compile(&o, err, sizeof(err)) != 0) { pb_err("%s", err); goto done; }
    }
    o.with_name = o.with_name || (!o.no_name && (o.recursive || nfiles > 1));
    if (nfiles == 0 && !o.recursive) {
        int r = grep_file(&o, "(standard input)", stdin, "(standard input)", 1);
        if (r > 0) o.any_selected = 1;
        if (r < 0) o.had_error = 1;
    } else {
        if (nfiles == 0) {
            const char *dot = ".";
            files = (char **)malloc(sizeof(char *));
            if (!files) { pb_err("out of memory"); goto done; }
            files[0] = (char *)dot;
            nfiles = 1;
        }
        for (int f = 0; f < nfiles; f++) {
            struct stat st;
            if (stat(files[f], &st) != 0) {
                if (!o.no_messages) pb_err("%s: %s", files[f], strerror(errno));
                o.had_error = 1;
                continue;
            }
            if (S_ISDIR(st.st_mode)) {
                if (!o.recursive) {
                    if (!o.no_messages) pb_err("%s: Is a directory", files[f]);
                    o.had_error = 1;
                    continue;
                }
                char **list = NULL;
                int nl = 0, cl = 0;
                if (grep_walk(&o, files[f], 0, &list, &nl, &cl) != 0) o.had_error = 1;
                qsort(list, (size_t)nl, sizeof(char *), grep_cmp_paths);
                for (int k = 0; k < nl; k++) {
                    FILE *fp = fopen(list[k], "rb");
                    if (!fp) {
                        if (!o.no_messages) pb_err("%s: %s", list[k], strerror(errno));
                        o.had_error = 1;
                        free(list[k]);
                        continue;
                    }
                    int r = grep_file(&o, list[k], fp, list[k], 0);
                    fclose(fp);
                    if (r > 0) o.any_selected = 1;
                    if (r < 0) o.had_error = 1;
                    free(list[k]);
                    if (o.quiet && o.any_selected) break;
                }
                free(list);
                if (o.quiet && o.any_selected) break;
            } else {
                FILE *fp = fopen(files[f], "rb");
                if (!fp) {
                    if (!o.no_messages) pb_err("%s: %s", files[f], strerror(errno));
                    o.had_error = 1;
                    continue;
                }
                int r = grep_file(&o, files[f], fp, files[f], 0);
                fclose(fp);
                if (r > 0) o.any_selected = 1;
                if (r < 0) o.had_error = 1;
                if (o.quiet && o.any_selected) break;
            }
        }
    }
    free(files);
    {
        int rc = o.had_error ? 2 : (o.any_selected ? 0 : 1);
        grep_opts_free(&o);
        return rc;
    }
done:
    free(files);
    grep_opts_free(&o);
    return 2;
}

/* ================================================================== */
/* find                                                               */
/* ================================================================== */

typedef enum {
    FN_AND, FN_OR, FN_NOT, FN_TRUE, FN_NAME, FN_INAME, FN_PATH, FN_TYPE,
    FN_SIZE, FN_MTIME, FN_PRINT, FN_PRINT0, FN_DELETE, FN_EXEC
} FindKind;

typedef struct {
    FindKind kind;
    int left, right;
    char *arg;
    char **exec_argv;
    int exec_argc;
    char type;
    long long value;
    int sign;
    int unit;
} FindNode;

typedef struct {
    FindNode *nodes;
    int n, cap;
    int has_action;
    int has_delete;
    int maxdepth; /* -1 unlimited */
    int mindepth;
    int parse_error;
    int had_error;
    char *paths[256];
    int npaths;
    const char *err;
} FindState;

static int find_new_node(FindState *st, FindKind kind)
{
    if (st->n == st->cap) {
        int ncap = st->cap ? st->cap * 2 : 32;
        FindNode *nn = (FindNode *)realloc(st->nodes, sizeof(FindNode) * (size_t)ncap);
        if (!nn) return -1;
        st->nodes = nn; st->cap = ncap;
    }
    FindNode *n = &st->nodes[st->n];
    memset(n, 0, sizeof(*n));
    n->kind = kind;
    n->left = n->right = -1;
    return st->n++;
}

typedef struct {
    const char **argv;
    int argc, pos;
    FindState *st;
} FindParser;

static int find_parse_or(FindParser *p);
static int find_parse_not(FindParser *p);

static int find_operand_start(const char *a)
{
    if (!strcmp(a, "-print") || !strcmp(a, "-print0") || !strcmp(a, "-name") ||
        !strcmp(a, "-iname") || !strcmp(a, "-path") || !strcmp(a, "-type") ||
        !strcmp(a, "-size") || !strcmp(a, "-mtime") || !strcmp(a, "-maxdepth") ||
        !strcmp(a, "-mindepth") || !strcmp(a, "-delete") || !strcmp(a, "-exec") ||
        !strcmp(a, "!") || !strcmp(a, "-not") || !strcmp(a, "(") || !strcmp(a, "\\("))
        return 1;
    return 0;
}

static void find_free_state(FindState *st)
{
    for (int k = 0; k < st->n; k++) {
        free(st->nodes[k].arg);
        if (st->nodes[k].exec_argv) {
            for (int j = 0; j < st->nodes[k].exec_argc; j++) free(st->nodes[k].exec_argv[j]);
            free(st->nodes[k].exec_argv);
        }
    }
    free(st->nodes);
    st->nodes = NULL;
    st->n = st->cap = 0;
}

static int find_parse_primary(FindParser *p)
{
    if (p->pos >= p->argc) {
        p->st->err = "missing expression after operator";
        p->st->parse_error = 1;
        return -1;
    }
    const char *a = p->argv[p->pos];
    if (!strcmp(a, "(") || !strcmp(a, "\\(")) {
        p->pos++;
        int child = find_parse_or(p);
        if (child < 0) return -1;
        if (p->pos >= p->argc ||
            (strcmp(p->argv[p->pos], ")") && strcmp(p->argv[p->pos], "\\)"))) {
            p->st->err = "missing ')'";
            p->st->parse_error = 1;
            return -1;
        }
        p->pos++;
        return child;
    }
    if (!strcmp(a, "-name") || !strcmp(a, "-iname") || !strcmp(a, "-path")) {
        p->pos++;
        if (p->pos >= p->argc) { p->st->err = "missing pattern"; p->st->parse_error = 1; return -1; }
        int idx = find_new_node(p->st, !strcmp(a, "-name") ? FN_NAME :
                                         (!strcmp(a, "-iname") ? FN_INAME : FN_PATH));
        if (idx < 0) return -1;
        p->st->nodes[idx].arg = pb_xstrdup(p->argv[p->pos++]);
        return idx;
    }
    if (!strcmp(a, "-type")) {
        p->pos++;
        if (p->pos >= p->argc || strlen(p->argv[p->pos]) != 1) {
            p->st->err = "-type needs f, d or l"; p->st->parse_error = 1; return -1;
        }
        char t = p->argv[p->pos++][0];
        if (t != 'f' && t != 'd' && t != 'l') {
            p->st->err = "-type needs f, d or l"; p->st->parse_error = 1; return -1;
        }
        int idx = find_new_node(p->st, FN_TYPE);
        if (idx < 0) return -1;
        p->st->nodes[idx].type = t;
        return idx;
    }
    if (!strcmp(a, "-size")) {
        p->pos++;
        if (p->pos >= p->argc) { p->st->err = "missing -size argument"; p->st->parse_error = 1; return -1; }
        const char *v = p->argv[p->pos++];
        int sign = 0;
        if (*v == '+') { sign = 1; v++; }
        else if (*v == '-') { sign = -1; v++; }
        char *end = NULL;
        double num = strtod(v, &end);
        if (!end || end == v || num < 0) { p->st->err = "invalid -size"; p->st->parse_error = 1; return -1; }
        long long unit = 512;
        if (*end) {
            if (end[1]) { p->st->err = "invalid -size suffix"; p->st->parse_error = 1; return -1; }
            switch (*end) {
            case 'c': unit = 1; break;
            case 'w': unit = 2; break;
            case 'b': unit = 512; break;
            case 'k': case 'K': unit = 1024; break;
            case 'M': unit = 1024LL * 1024; break;
            case 'G': unit = 1024LL * 1024 * 1024; break;
            default: p->st->err = "invalid -size suffix"; p->st->parse_error = 1; return -1;
            }
        }
        int idx = find_new_node(p->st, FN_SIZE);
        if (idx < 0) return -1;
        p->st->nodes[idx].sign = sign;
        p->st->nodes[idx].value = (long long)num;
        p->st->nodes[idx].unit = (int)unit;
        return idx;
    }
    if (!strcmp(a, "-mtime")) {
        p->pos++;
        if (p->pos >= p->argc) { p->st->err = "missing -mtime argument"; p->st->parse_error = 1; return -1; }
        const char *v = p->argv[p->pos++];
        int sign = 0;
        if (*v == '+') { sign = 1; v++; }
        else if (*v == '-') { sign = -1; v++; }
        char *end = NULL;
        long long days = strtoll(v, &end, 10);
        if (!end || end == v || *end || days < 0) { p->st->err = "invalid -mtime"; p->st->parse_error = 1; return -1; }
        int idx = find_new_node(p->st, FN_MTIME);
        if (idx < 0) return -1;
        p->st->nodes[idx].sign = sign;
        p->st->nodes[idx].value = days;
        return idx;
    }
    if (!strcmp(a, "-maxdepth") || !strcmp(a, "-mindepth")) {
        int max = !strcmp(a, "-maxdepth");
        p->pos++;
        if (p->pos >= p->argc) { p->st->err = "missing depth"; p->st->parse_error = 1; return -1; }
        long long d = 0;
        if (pb_parse_ll(p->argv[p->pos++], &d) != 0 || d < 0) {
            p->st->err = "invalid depth"; p->st->parse_error = 1; return -1;
        }
        if (max) p->st->maxdepth = (int)d; else p->st->mindepth = (int)d;
        int idx = find_new_node(p->st, FN_TRUE);
        if (idx < 0) return -1;
        return idx;
    }
    if (!strcmp(a, "-print") || !strcmp(a, "-print0")) {
        p->pos++;
        int idx = find_new_node(p->st, !strcmp(a, "-print") ? FN_PRINT : FN_PRINT0);
        if (idx < 0) return -1;
        p->st->has_action = 1;
        return idx;
    }
    if (!strcmp(a, "-delete")) {
        p->pos++;
        int idx = find_new_node(p->st, FN_DELETE);
        if (idx < 0) return -1;
        p->st->has_action = 1;
        p->st->has_delete = 1;
        return idx;
    }
    if (!strcmp(a, "-exec")) {
        p->pos++;
        int start = p->pos;
        while (p->pos < p->argc && strcmp(p->argv[p->pos], ";") && strcmp(p->argv[p->pos], "+")) p->pos++;
        if (p->pos >= p->argc) {
            p->st->err = "missing ';' after -exec command";
            p->st->parse_error = 1;
            return -1;
        }
        if (!strcmp(p->argv[p->pos], "+")) {
            p->st->err = "-exec ... + is not supported (use ';')";
            p->st->parse_error = 1;
            return -1;
        }
        if (p->pos == start) {
            p->st->err = "missing command after -exec";
            p->st->parse_error = 1;
            return -1;
        }
        int idx = find_new_node(p->st, FN_EXEC);
        if (idx < 0) return -1;
        FindNode *n = &p->st->nodes[idx];
        n->exec_argc = p->pos - start;
        n->exec_argv = (char **)calloc((size_t)n->exec_argc + 1, sizeof(char *));
        if (!n->exec_argv) { p->st->err = "out of memory"; p->st->parse_error = 1; return -1; }
        for (int j = 0; j < n->exec_argc; j++) n->exec_argv[j] = pb_xstrdup(p->argv[start + j]);
        p->pos++; /* consume ';' */
        p->st->has_action = 1;
        return idx;
    }
    p->st->err = "unsupported expression";
    p->st->parse_error = 1;
    return -1;
}

static int find_parse_not(FindParser *p)
{
    if (p->pos < p->argc &&
        (!strcmp(p->argv[p->pos], "!") || !strcmp(p->argv[p->pos], "-not"))) {
        p->pos++;
        int child = find_parse_not(p);
        if (child < 0) return -1;
        int idx = find_new_node(p->st, FN_NOT);
        if (idx < 0) return -1;
        p->st->nodes[idx].left = child;
        return idx;
    }
    return find_parse_primary(p);
}

static int find_parse_and(FindParser *p)
{
    int left = find_parse_not(p);
    if (left < 0) return -1;
    while (p->pos < p->argc) {
        const char *a = p->argv[p->pos];
        if (!strcmp(a, "-o") || !strcmp(a, "-or") || !strcmp(a, ")") || !strcmp(a, "\\)")) break;
        if (!strcmp(a, "-a") || !strcmp(a, "-and")) {
            p->pos++;
            if (p->pos >= p->argc) { p->st->err = "missing expression after -a"; p->st->parse_error = 1; return -1; }
        } else if (!find_operand_start(a)) {
            break;
        }
        int right = find_parse_not(p);
        if (right < 0) return -1;
        int idx = find_new_node(p->st, FN_AND);
        if (idx < 0) return -1;
        p->st->nodes[idx].left = left;
        p->st->nodes[idx].right = right;
        left = idx;
    }
    return left;
}

static int find_parse_or(FindParser *p)
{
    int left = find_parse_and(p);
    if (left < 0) return -1;
    while (p->pos < p->argc &&
           (!strcmp(p->argv[p->pos], "-o") || !strcmp(p->argv[p->pos], "-or"))) {
        p->pos++;
        int right = find_parse_and(p);
        if (right < 0) return -1;
        int idx = find_new_node(p->st, FN_OR);
        if (idx < 0) return -1;
        p->st->nodes[idx].left = left;
        p->st->nodes[idx].right = right;
        left = idx;
    }
    return left;
}

static char *find_replace_braces(const char *arg, const char *path)
{
    PcBuf b;
    pc_buf_init(&b);
    const char *p = arg;
    while (*p) {
        const char *hit = strstr(p, "{}");
        if (!hit) { pc_buf_append(&b, p, strlen(p)); break; }
        pc_buf_append(&b, p, (size_t)(hit - p));
        pc_buf_append(&b, path, strlen(path));
        p = hit + 2;
    }
    size_t n = 0;
    char *out = pc_buf_take(&b, &n);
    return out ? out : pb_xstrdup("");
}

static int find_eval(FindState *st, int ni, const char *path, const struct stat *sb, time_t now,
                     int depth)
{
    if (ni < 0) return 0;
    FindNode *n = &st->nodes[ni];
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    switch (n->kind) {
    case FN_AND:
        return find_eval(st, n->left, path, sb, now, depth) &&
               find_eval(st, n->right, path, sb, now, depth);
    case FN_OR:
        return find_eval(st, n->left, path, sb, now, depth) ||
               find_eval(st, n->right, path, sb, now, depth);
    case FN_NOT:
        return !find_eval(st, n->left, path, sb, now, depth);
    case FN_TRUE:
        return 1;
    case FN_NAME:
        return se_glob_match(n->arg, base, 0);
    case FN_INAME:
        return se_glob_match(n->arg, base, 1);
    case FN_PATH:
        return se_glob_match(n->arg, path, 0);
    case FN_TYPE:
        if (n->type == 'f') return S_ISREG(sb->st_mode);
        if (n->type == 'd') return S_ISDIR(sb->st_mode);
        if (n->type == 'l') return S_ISLNK(sb->st_mode);
        return 0;
    case FN_SIZE: {
        long long measured;
        if (n->unit <= 1) measured = (long long)sb->st_size;
        else measured = ((long long)sb->st_size + n->unit - 1) / n->unit;
        long long target = n->value;
        if (n->sign > 0) return measured > target;
        if (n->sign < 0) return measured < target;
        return measured == target;
    }
    case FN_MTIME: {
        long long age = ((long long)now - (long long)sb->st_mtime) / 86400;
        if (n->sign > 0) return age > n->value;
        if (n->sign < 0) return age < n->value;
        return age == n->value;
    }
    case FN_PRINT:
        fputs(path, stdout); fputc('\n', stdout);
        return 1;
    case FN_PRINT0:
        fputs(path, stdout); fputc('\0', stdout);
        return 1;
    case FN_DELETE: {
        int rc = S_ISDIR(sb->st_mode) ? rmdir(path) : unlink(path);
        if (rc != 0) {
            pb_err("%s: %s", path, strerror(errno));
            st->had_error = 1;
            return 0;
        }
        return 1;
    }
    case FN_EXEC: {
        char **av = (char **)calloc((size_t)n->exec_argc + 1, sizeof(char *));
        if (!av) { pb_err("out of memory"); st->had_error = 1; return 0; }
        for (int j = 0; j < n->exec_argc; j++) av[j] = find_replace_braces(n->exec_argv[j], path);
        pid_t pid = 0;
        int rc = posix_spawnp(&pid, av[0], NULL, NULL, av, environ);
        int status = 0;
        int wait_rc = 0;
        if (rc == 0) {
            while (waitpid(pid, &status, 0) < 0) {
                if (errno != EINTR) { wait_rc = errno; break; }
            }
        }
        for (int j = 0; j < n->exec_argc; j++) free(av[j]);
        free(av);
        if (rc != 0) {
            pb_err("%s: %s", n->exec_argv[0], strerror(rc));
            st->had_error = 1;
            return 0;
        }
        if (wait_rc != 0) {
            pb_err("%s: %s", n->exec_argv[0], strerror(wait_rc));
            st->had_error = 1;
            return 0;
        }
        if (WIFEXITED(status)) return WEXITSTATUS(status) == 0;
        return 0;
    }
    }
    return 0;
}

static int find_cmp_names(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void find_eval_node(FindState *st, int root, const char *path, const struct stat *sb, int depth)
{
    if (depth < st->mindepth) return;
    int matched = 0;
    if (root < 0 || find_eval(st, root, path, sb, time(NULL), depth)) matched = 1;
    if (matched && !st->has_action) {
        fputs(path, stdout);
        fputc('\n', stdout);
    }
}

static void find_walk(FindState *st, int root, const char *path, int depth)
{
    struct stat sb;
    if (lstat(path, &sb) != 0) {
        pb_err("%s: %s", path, strerror(errno));
        st->had_error = 1;
        return;
    }
    /* -delete implies depth-first traversal so directories can be removed
     * after their (possibly deleted) contents. */
    int defer = st->has_delete && S_ISDIR(sb.st_mode);
    if (!defer) find_eval_node(st, root, path, &sb, depth);
    if (S_ISDIR(sb.st_mode) && (st->maxdepth < 0 || depth < st->maxdepth)) {
        DIR *d = opendir(path);
        if (!d) {
            pb_err("%s: %s", path, strerror(errno));
            st->had_error = 1;
            return;
        }
        char **names = NULL;
        int nn = 0, nc = 0;
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            if (nn == nc) {
                int ncap = nc ? nc * 2 : 16;
                char **na = (char **)realloc(names, sizeof(char *) * (size_t)ncap);
                if (!na) { closedir(d); break; }
                names = na; nc = ncap;
            }
            names[nn++] = pb_xstrdup(de->d_name);
        }
        closedir(d);
        qsort(names, (size_t)nn, sizeof(char *), find_cmp_names);
        for (int i = 0; i < nn; i++) {
            size_t plen = strlen(path) + strlen(names[i]) + 2;
            char *child = (char *)malloc(plen);
            if (!child) { pb_err("out of memory"); st->had_error = 1; break; }
            if (!strcmp(path, "/")) snprintf(child, plen, "/%s", names[i]);
            else snprintf(child, plen, "%s/%s", path, names[i]);
            find_walk(st, root, child, depth + 1);
            free(child);
        }
        for (int i = 0; i < nn; i++) free(names[i]);
        free(names);
    }
    if (defer) find_eval_node(st, root, path, &sb, depth);
}

static void find_usage(void)
{
    printf("find - search for files in a directory hierarchy\n"
           "Usage: find [PATH...] [EXPRESSION]\n"
           "Predicates: -name GLOB, -iname GLOB, -path GLOB, -type f|d|l,\n"
           "  -size [+-]N[cwbkMG], -mtime [+-]N, -maxdepth N, -mindepth N\n"
           "Operators: ! / -not, -a / -and (implicit), -o / -or, parentheses.\n"
           "Actions: -print (default), -print0, -delete, -exec COMMAND ARGS... ';'.\n"
           "  In -exec arguments every {} is replaced by the matched path; a\n"
           "  nonzero/signal command status or spawn failure makes find exit 1.\n"
           "Symlinks are not followed. Subset: no -exec ... +, -execdir/-ok/-printf/\n"
           "  -newer/-user/-perm/-empty/-depth; paths are listed before the expression.\n");
}

int pb_find(int argc, char **argv, const char *name)
{
    (void)name;
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        find_usage();
        return 0;
    }
    FindState st;
    memset(&st, 0, sizeof(st));
    st.maxdepth = -1;
    int i = 1;
    while (i < argc) {
        const char *a = argv[i];
        if (a[0] == '-' || !strcmp(a, "!") || !strcmp(a, "(") || !strcmp(a, "\\(")) break;
        if (st.npaths >= 256) { pb_err("too many starting paths"); return 1; }
        st.paths[st.npaths++] = argv[i++];
    }
    if (st.npaths == 0) st.paths[st.npaths++] = ".";
    FindParser p;
    p.argv = (const char **)argv;
    p.argc = argc;
    p.pos = i;
    p.st = &st;
    int root = -1;
    if (p.pos < argc) {
        root = find_parse_or(&p);
        if (root < 0 || st.parse_error) {
            pb_err("%s", st.err ? st.err : "invalid expression");
            find_free_state(&st);
            return 1;
        }
        if (p.pos < argc) {
            pb_err("unexpected '%s' in expression", argv[p.pos]);
            find_free_state(&st);
            return 1;
        }
    }
    for (int k = 0; k < st.npaths; k++) find_walk(&st, root, st.paths[k], 0);
    int find_rc = st.had_error ? 1 : 0;
    find_free_state(&st);
    return find_rc;
}

/* ================================================================== */
/* xargs                                                              */
/* ================================================================== */

typedef struct {
    char **v;
    int n, cap;
} StrVec;

static void sv_push(StrVec *s, char *item)
{
    if (s->n == s->cap) {
        int ncap = s->cap ? s->cap * 2 : 16;
        char **nv = (char **)realloc(s->v, sizeof(char *) * (size_t)ncap);
        if (!nv) { pb_err("out of memory"); exit(1); }
        s->v = nv; s->cap = ncap;
    }
    s->v[s->n++] = item;
}

static void sv_free(StrVec *s)
{
    for (int i = 0; i < s->n; i++) free(s->v[i]);
    free(s->v);
    s->v = NULL; s->n = s->cap = 0;
}

static int xargs_split_ws(const char *data, size_t len, StrVec *items)
{
    size_t i = 0;
    while (i < len) {
        while (i < len && isspace((unsigned char)data[i])) i++;
        if (i >= len) break;
        PcBuf b;
        pc_buf_init(&b);
        int quote = 0, esc = 0, started = 0;
        while (i < len) {
            unsigned char c = (unsigned char)data[i];
            if (esc) {
                pc_buf_appendc(&b, (char)c);
                esc = 0; started = 1; i++;
                continue;
            }
            if (quote) {
                if (quote == '"' && c == '\\') { esc = 1; i++; continue; }
                if (c == (unsigned char)quote) { quote = 0; started = 1; i++; continue; }
                pc_buf_appendc(&b, (char)c);
                started = 1; i++;
                continue;
            }
            if (isspace(c)) break;
            if (c == '\'' || c == '"') { quote = (int)c; started = 1; i++; continue; }
            if (c == '\\') { esc = 1; started = 1; i++; continue; }
            pc_buf_appendc(&b, (char)c);
            started = 1; i++;
        }
        if (quote || esc) {
            pc_buf_free(&b);
            pb_err("unmatched quote or trailing backslash");
            return -1;
        }
        if (started) sv_push(items, pb_xstrdup(b.s ? b.s : ""));
        pc_buf_free(&b);
    }
    return 0;
}

static int xargs_split_null(const char *data, size_t len, StrVec *items)
{
    size_t pos = 0;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && data[pos] != '\0') pos++;
        size_t n = pos - start;
        char *item = (char *)malloc(n + 1);
        if (!item) { pb_err("out of memory"); return -1; }
        if (n) memcpy(item, data + start, n);
        item[n] = '\0';
        sv_push(items, item);
        if (pos < len) pos++;
    }
    return 0;
}

static int xargs_split_lines(const char *data, size_t len, StrVec *items)
{
    size_t pos = 0;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && data[pos] != '\n') pos++;
        size_t end = pos;
        while (start < end && (data[start] == ' ' || data[start] == '\t')) start++;
        while (end > start && (data[end - 1] == '\r' || data[end - 1] == ' ' || data[end - 1] == '\t')) end--;
        if (end > start) {
            char *item = (char *)malloc(end - start + 1);
            if (!item) { pb_err("out of memory"); return -1; }
            memcpy(item, data + start, end - start);
            item[end - start] = '\0';
            sv_push(items, item);
        }
        if (pos < len) pos++;
    }
    return 0;
}

static int xargs_split_line_groups(const char *data, size_t len, int max_lines, StrVec *items,
                                   int **group_ends_out, int *ngroups_out)
{
    int *ends = NULL;
    int nends = 0, cap = 0;
    size_t pos = 0;
    *group_ends_out = NULL;
    *ngroups_out = 0;
    while (pos < len) {
        size_t gstart = pos;
        int nonblank = 0;
        while (pos < len && nonblank < max_lines) {
            size_t ls = pos;
            while (pos < len && data[pos] != '\n') pos++;
            size_t le = pos;
            if (pos < len) pos++;
            if (le > ls && data[le - 1] == '\r') le--;
            int blank = 1;
            for (size_t k = ls; k < le; k++) {
                if (!isspace((unsigned char)data[k])) { blank = 0; break; }
            }
            if (blank) continue;
            nonblank++;
        }
        size_t glen = pos - gstart;
        StrVec tmp;
        memset(&tmp, 0, sizeof(tmp));
        if (xargs_split_ws(data + gstart, glen, &tmp) != 0) {
            free(ends);
            return -1;
        }
        if (tmp.n > 0) {
            for (int i = 0; i < tmp.n; i++) sv_push(items, tmp.v[i]);
            if (nends == cap) {
                int nc = cap ? cap * 2 : 8;
                int *ne = (int *)realloc(ends, sizeof(int) * (size_t)nc);
                if (!ne) { free(tmp.v); free(ends); pb_err("out of memory"); return -1; }
                ends = ne;
                cap = nc;
            }
            ends[nends++] = items->n;
        }
        free(tmp.v);
        if (pos <= gstart) break;
    }
    *group_ends_out = ends;
    *ngroups_out = nends;
    return 0;
}

static int xargs_split_delim(const char *data, size_t len, char delim, StrVec *items)
{
    size_t pos = 0;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && data[pos] != delim) pos++;
        size_t n = pos - start;
        char *item = (char *)malloc(n + 1);
        if (!item) { pb_err("out of memory"); return -1; }
        if (n) memcpy(item, data + start, n);
        item[n] = '\0';
        sv_push(items, item);
        if (pos < len) pos++;
    }
    return 0;
}

static int xargs_parse_delim(const char *v, char *out)
{
    if (!v || !v[0]) return -1;
    if (!strcmp(v, "\\n")) { *out = '\n'; return 0; }
    if (!strcmp(v, "\\t")) { *out = '\t'; return 0; }
    if (!strcmp(v, "\\r")) { *out = '\r'; return 0; }
    if (!strcmp(v, "\\0")) { *out = '\0'; return 0; }
    if (!strcmp(v, "\\\\")) { *out = '\\'; return 0; }
    if (v[1] == '\0') { *out = v[0]; return 0; }
    return -1;
}

static int xargs_launch(char *const argv[], int trace, pid_t *pid_out)
{
    if (trace) {
        for (int i = 0; argv[i]; i++) {
            if (i) fputc(' ', stderr);
            fputs(argv[i], stderr);
        }
        fputc('\n', stderr);
    }
    pid_t pid = 0;
    int rc = posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ);
    if (rc != 0) {
        pb_err("%s: %s", argv[0], strerror(rc));
        return rc == ENOENT ? 127 : 126;
    }
    *pid_out = pid;
    return 0;
}

static int xargs_wait_pid(pid_t pid)
{
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) { pb_err("waitpid: %s", strerror(errno)); return 126; }
    }
    if (WIFEXITED(status)) {
        int code = WEXITSTATUS(status);
        if (code == 0) return 0;
        if (code == 255) return 124;
        return 123;
    }
    if (WIFSIGNALED(status)) return 125;
    return 123;
}

static int xargs_merge_status(int final, int rc)
{
    if (rc == 0) return final;
    if (rc == 126 || rc == 127) return rc;
    if (rc == 125) return 125;
    if (final == 0) return rc;
    return final;
}

static int xargs_spawn(char *const argv[], int trace)
{
    pid_t pid = 0;
    int rc = xargs_launch(argv, trace, &pid);
    if (rc != 0) return rc;
    return xargs_wait_pid(pid);
}

static char *xargs_replace_all(const char *arg, const char *rep, const char *item)
{
    if (!rep || !rep[0]) return pb_xstrdup(arg);
    PcBuf b;
    pc_buf_init(&b);
    const char *p = arg;
    size_t rl = strlen(rep);
    while (*p) {
        const char *hit = strstr(p, rep);
        if (!hit) { pc_buf_append(&b, p, strlen(p)); break; }
        pc_buf_append(&b, p, (size_t)(hit - p));
        pc_buf_append(&b, item, strlen(item));
        p = hit + rl;
    }
    size_t n = 0;
    char *out = pc_buf_take(&b, &n);
    return out ? out : pb_xstrdup("");
}

static void xargs_usage(void)
{
    printf("xargs - build and execute command lines from standard input\n"
           "Usage: xargs [OPTION...] [COMMAND [ARG...]]\n"
           "  -0, --null              input items are NUL-separated\n"
           "  -n N                    pass at most N items per invocation\n"
           "  -L N                    use at most N nonblank input lines per invocation\n"
           "  -d DELIM                input items are separated by DELIM (single char or \\n/\\t/\\r/\\0/\\\\)\n"
           "  -I REPL                 replace REPL in arguments, one input line per run\n"
           "  -P N                    run up to N commands in parallel (1-256)\n"
           "  -r, --no-run-if-empty   do not run COMMAND without input\n"
           "  -t, --verbose           print commands before running them\n"
           "Default COMMAND is echo; items are split on whitespace with quotes and\n"
           "backslash escapes (or read as lines with -I/-L, raw delimiters with -d).\n"
           "Exit 123 if a command exits 1-125, 124 for 255, 125 for a signal, 126/127\n"
           "for spawn failure. Subset: no -a/-E/-s/-x or -p confirmation.\n");
}

int pb_xargs(int argc, char **argv, const char *name)
{
    (void)name;
    int null_input = 0, no_run_empty = 0, trace = 0;
    int batch_n = 0, line_mode = 0, delim_set = 0, max_procs = 1;
    char delim = '\0';
    char *replace = NULL;
    int i = 1;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { xargs_usage(); return 0; }
        if (!strcmp(a, "--")) { i++; break; }
        if (!strcmp(a, "-0") || !strcmp(a, "--null")) { null_input = 1; continue; }
        if (!strcmp(a, "-r") || !strcmp(a, "--no-run-if-empty")) { no_run_empty = 1; continue; }
        if (!strcmp(a, "-t") || !strcmp(a, "--verbose")) { trace = 1; continue; }
        if (!strcmp(a, "-n") || !strcmp(a, "-I") || !strcmp(a, "-L") || !strcmp(a, "-d") || !strcmp(a, "-P")) {
            const char *opt = a;
            if (i + 1 >= argc) { pb_err("%s needs an argument", opt); free(replace); return 2; }
            const char *v = argv[++i];
            if (!strcmp(opt, "-n")) {
                long long n = 0;
                if (pb_parse_ll(v, &n) != 0 || n < 1) { pb_err("invalid -n value"); free(replace); return 2; }
                batch_n = (int)n;
            } else if (!strcmp(opt, "-L")) {
                long long n = 0;
                if (pb_parse_ll(v, &n) != 0 || n < 1) { pb_err("invalid -L value"); free(replace); return 2; }
                line_mode = 1;
                batch_n = (int)n;
            } else if (!strcmp(opt, "-d")) {
                if (xargs_parse_delim(v, &delim) != 0) { pb_err("invalid -d delimiter (use one char or \\n/\\t/\\r/\\0/\\\\)"); free(replace); return 2; }
                delim_set = 1;
            } else if (!strcmp(opt, "-P")) {
                long long n = 0;
                if (pb_parse_ll(v, &n) != 0 || n < 1 || n > 256) { pb_err("invalid -P value (1-256)"); free(replace); return 2; }
                max_procs = (int)n;
            } else {
                free(replace); replace = pb_xstrdup(v);
            }
            continue;
        }
        if (!strncmp(a, "-n", 2) && a[2]) {
            long long n = 0;
            if (pb_parse_ll(a + 2, &n) != 0 || n < 1) { pb_err("invalid -n value"); return 2; }
            batch_n = (int)n;
            continue;
        }
        if (!strncmp(a, "-L", 2) && a[2]) {
            long long n = 0;
            if (pb_parse_ll(a + 2, &n) != 0 || n < 1) { pb_err("invalid -L value"); return 2; }
            line_mode = 1;
            batch_n = (int)n;
            continue;
        }
        if (!strncmp(a, "-d", 2) && a[2]) {
            if (xargs_parse_delim(a + 2, &delim) != 0) { pb_err("invalid -d delimiter"); free(replace); return 2; }
            delim_set = 1;
            continue;
        }
        if (!strncmp(a, "-P", 2) && a[2]) {
            long long n = 0;
            if (pb_parse_ll(a + 2, &n) != 0 || n < 1 || n > 256) { pb_err("invalid -P value (1-256)"); free(replace); return 2; }
            max_procs = (int)n;
            continue;
        }
        if (!strncmp(a, "-I", 2) && a[2]) {
            free(replace); replace = pb_xstrdup(a + 2);
            continue;
        }
        if (a[0] == '-' && a[1]) {
            pb_err("unsupported option %s", a);
            free(replace);
            return 2;
        }
        break;
    }
    if (replace && batch_n) {
        pb_err("-n/-L cannot be combined with -I in this version");
        free(replace);
        return 2;
    }
    if (null_input && delim_set) {
        pb_err("-0 and -d cannot be combined");
        free(replace);
        return 2;
    }
    int default_used = (i >= argc);
    char **cmd = i < argc ? argv + i : NULL;
    int ncmd = i < argc ? argc - i : 0;
    size_t inlen = 0;
    char *data = pb_read_limit(stdin, 0, &inlen);
    if (!data) { pb_err("read error on stdin"); free(replace); return 1; }
    StrVec items;
    memset(&items, 0, sizeof(items));
    int *group_ends = NULL, ngroups = 0, line_groups = 0;
    int split_rc;
    if (replace) split_rc = xargs_split_lines(data, inlen, &items);
    else if (null_input) split_rc = xargs_split_null(data, inlen, &items);
    else if (delim_set) split_rc = xargs_split_delim(data, inlen, delim, &items);
    else if (line_mode) {
        split_rc = xargs_split_line_groups(data, inlen, batch_n > 0 ? batch_n : 1, &items, &group_ends, &ngroups);
        line_groups = 1;
    } else split_rc = xargs_split_ws(data, inlen, &items);
    free(data);
    if (split_rc != 0) { free(group_ends); sv_free(&items); free(replace); return 1; }
    int final = 0;
    if (items.n == 0) {
        free(group_ends);
        if (no_run_empty) { sv_free(&items); free(replace); return 0; }
        if (default_used) {
            if (trace) fputs("echo\n", stderr);
            fputc('\n', stdout);
            sv_free(&items);
            free(replace);
            return 0;
        }
        StrVec av;
        memset(&av, 0, sizeof(av));
        for (int k = 0; k < ncmd; k++) sv_push(&av, pb_xstrdup(cmd[k]));
        sv_push(&av, NULL);
        final = xargs_spawn(av.v, trace);
        sv_free(&av);
        sv_free(&items);
        free(replace);
        return final;
    }
    if (replace) {
        pid_t *jobs = NULL;
        int njobs = 0, stop = 0;
        if (max_procs > 1 && !default_used) jobs = (pid_t *)calloc((size_t)max_procs, sizeof(pid_t));
        for (int idx = 0; idx < items.n && !stop; idx++) {
            if (default_used) {
                if (trace) {
                    fputs("echo ", stderr);
                    fputs(items.v[idx], stderr);
                    fputc('\n', stderr);
                }
                fputs(items.v[idx], stdout);
                fputc('\n', stdout);
                continue;
            }
            StrVec av;
            memset(&av, 0, sizeof(av));
            for (int k = 0; k < ncmd; k++) sv_push(&av, xargs_replace_all(cmd[k], replace, items.v[idx]));
            sv_push(&av, NULL);
            if (max_procs <= 1) {
                int rc = xargs_spawn(av.v, trace);
                sv_free(&av);
                final = xargs_merge_status(final, rc);
                if (rc == 126 || rc == 127 || rc == 125) stop = 1;
            } else {
                pid_t pid = 0;
                int lr = xargs_launch(av.v, trace, &pid);
                sv_free(&av);
                if (lr != 0) { final = xargs_merge_status(final, lr); stop = 1; break; }
                jobs[njobs++] = pid;
                if (njobs == max_procs) {
                    int wc = xargs_wait_pid(jobs[0]);
                    memmove(&jobs[0], &jobs[1], sizeof(pid_t) * (size_t)(njobs - 1));
                    njobs--;
                    final = xargs_merge_status(final, wc);
                    if (wc == 126 || wc == 127 || wc == 125) stop = 1;
                }
            }
        }
        if (jobs) {
            for (int j = 0; j < njobs; j++) final = xargs_merge_status(final, xargs_wait_pid(jobs[j]));
            free(jobs);
        }
    } else {
        int limit = batch_n > 0 ? batch_n : 1000;
        pid_t *jobs = NULL;
        int njobs = 0, stop = 0, gi = 0;
        if (max_procs > 1 && !default_used) jobs = (pid_t *)calloc((size_t)max_procs, sizeof(pid_t));
        for (int start = 0; start < items.n && !stop; ) {
            int take = 0;
            if (line_groups) {
                if (gi >= ngroups) break;
                int end = group_ends[gi++];
                take = end - start;
            } else {
                size_t bytes = 0;
                while (start + take < items.n && take < limit) {
                    size_t add = strlen(items.v[start + take]) + 1;
                    if (take > 0 && bytes + add > 8000) break;
                    bytes += add;
                    take++;
                }
            }
            if (take < 1) take = 1;
            if (default_used) {
                if (trace) {
                    fputs("echo", stderr);
                    for (int k = 0; k < take; k++) { fputc(' ', stderr); fputs(items.v[start + k], stderr); }
                    fputc('\n', stderr);
                }
                for (int k = 0; k < take; k++) {
                    if (k) fputc(' ', stdout);
                    fputs(items.v[start + k], stdout);
                }
                fputc('\n', stdout);
            } else {
                StrVec av;
                memset(&av, 0, sizeof(av));
                for (int k = 0; k < ncmd; k++) sv_push(&av, pb_xstrdup(cmd[k]));
                for (int k = 0; k < take; k++) sv_push(&av, pb_xstrdup(items.v[start + k]));
                sv_push(&av, NULL);
                if (max_procs <= 1) {
                    int rc = xargs_spawn(av.v, trace);
                    sv_free(&av);
                    final = xargs_merge_status(final, rc);
                    if (rc == 126 || rc == 127 || rc == 125) stop = 1;
                } else {
                    pid_t pid = 0;
                    int lr = xargs_launch(av.v, trace, &pid);
                    sv_free(&av);
                    if (lr != 0) { final = xargs_merge_status(final, lr); stop = 1; break; }
                    jobs[njobs++] = pid;
                    if (njobs == max_procs) {
                        int wc = xargs_wait_pid(jobs[0]);
                        memmove(&jobs[0], &jobs[1], sizeof(pid_t) * (size_t)(njobs - 1));
                        njobs--;
                        final = xargs_merge_status(final, wc);
                        if (wc == 126 || wc == 127 || wc == 125) stop = 1;
                    }
                }
            }
            start += take;
        }
        if (jobs) {
            for (int j = 0; j < njobs; j++) final = xargs_merge_status(final, xargs_wait_pid(jobs[j]));
            free(jobs);
        }
    }
    free(group_ends);
    sv_free(&items);
    free(replace);
    return final;
}
