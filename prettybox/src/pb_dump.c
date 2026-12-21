/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_dump.c - od, hexdump and xxd-style binary dumps. */
#define _GNU_SOURCE
#include "pb.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* ------------------------------------------------------------------ */
/* Multi-file input stream                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    char **files;
    int nfiles;
    int idx;
    FILE *fp;
    int is_stdin;
    int err;
} DStream;

static void ds_init(DStream *ds, char **files, int nfiles)
{
    memset(ds, 0, sizeof(*ds));
    ds->files = files;
    ds->nfiles = nfiles;
}

static int ds_open_next(DStream *ds)
{
    while (ds->idx < ds->nfiles) {
        const char *path = ds->files[ds->idx++];
        if (!strcmp(path, "-")) {
            ds->fp = stdin;
            ds->is_stdin = 1;
            return 0;
        }
        ds->fp = fopen(path, "rb");
        ds->is_stdin = 0;
        if (!ds->fp) {
            pb_err("%s: %s", path, strerror(errno));
            ds->err = 1;
            return -1;
        }
        return 0;
    }
    return 1;
}

/* Read up to want bytes across files; returns bytes read, or -1 on error. */
static ssize_t ds_read(DStream *ds, unsigned char *buf, size_t want)
{
    size_t got = 0;
    while (got < want) {
        if (!ds->fp) {
            int r = ds_open_next(ds);
            if (r < 0) return -1;
            if (r > 0) break;
        }
        size_t ask = want - got;
        size_t n = fread(buf + got, 1u, ask, ds->fp);
        got += n;
        if (n < ask) {
            if (ferror(ds->fp)) { pb_err("read error: %s", strerror(errno)); ds->err = 1; return -1; }
            if (!ds->is_stdin) fclose(ds->fp);
            ds->fp = NULL;
            /* If this was stdin, don't reopen it if listed again? continue */
        }
    }
    return (ssize_t)got;
}

static void ds_close(DStream *ds)
{
    if (ds->fp && !ds->is_stdin) fclose(ds->fp);
    ds->fp = NULL;
}

static int ds_skip(DStream *ds, unsigned long long count)
{
    unsigned char buf[8192];
    unsigned long long left = count;
    while (left > 0) {
        size_t want = left > sizeof(buf) ? sizeof(buf) : (size_t)left;
        ssize_t n = ds_read(ds, buf, want);
        if (n <= 0) return n < 0 ? -1 : 0;
        left -= (unsigned long long)n;
    }
    return 1;
}

static int parse_size_opt(const char *s, unsigned long long *out)
{
    if (!s || !*s) return -1;
    errno = 0;
    char *end = NULL;
    unsigned long long v = strtoull(s, &end, 0);
    if (errno || end == s) return -1;
    if (*end) {
        unsigned long long mult = 1;
        if (*end == 'b' || *end == 'B') { mult = 512; end++; }
        else if (*end == 'k' || *end == 'K') { mult = 1024; end++; }
        else if (*end == 'm' || *end == 'M') { mult = 1024ULL * 1024; end++; }
        else if (*end == 'g' || *end == 'G') { mult = 1024ULL * 1024 * 1024; end++; }
        else return -1;
        if (*end == 'b' || *end == 'B') end++;
        if (*end == 'i' || *end == 'I') end++;
        if (*end == 'b' || *end == 'B') end++;
        if (*end) return -1;
        if (v > ULLONG_MAX / mult) return -1;
        v *= mult;
    }
    *out = v;
    return 0;
}

/* ------------------------------------------------------------------ */
/* od                                                                  */
/* ------------------------------------------------------------------ */

typedef struct {
    char kind; /* c, d, o, u, x */
    int size;
} OdType;

static int od_parse_types(const char *s, OdType *types, int max_types, int n)
{
    const char *p = s;
    while (*p && n < max_types) {
        char kind = *p++;
        if (kind != 'c' && kind != 'd' && kind != 'o' && kind != 'u' && kind != 'x')
            return -1;
        int size = 0;
        if (isdigit((unsigned char)*p)) {
            size = 0;
            while (isdigit((unsigned char)*p)) { size = size * 10 + (*p - '0'); p++; }
        }
        if (kind == 'c') size = 1;
        if (size == 0) size = 4;
        if (kind == 'c' && size != 1) return -1;
        if (size != 1 && size != 2 && size != 4 && size != 8) return -1;
        while (*p == 'z') p++;
        types[n].kind = kind;
        types[n].size = size;
        n++;
        if (*p == ',') p++;
        else if (*p) return -1;
    }
    return n;
}

static int od_int_width(char kind, int size)
{
    switch (kind) {
    case 'x': return size * 2;
    case 'o': return (size * 8 + 2) / 3;
    case 'u': return size == 1 ? 3 : size == 2 ? 5 : size == 4 ? 10 : 20;
    case 'd': return size == 1 ? 4 : size == 2 ? 6 : size == 4 ? 11 : 20;
    case 'c': return 3;
    default: return 0;
    }
}

static void od_char_repr(unsigned char c, char buf[8])
{
    switch (c) {
    case '\\': strcpy(buf, "\\\\"); break;
    case '\0': strcpy(buf, "\\0"); break;
    case '\a': strcpy(buf, "\\a"); break;
    case '\b': strcpy(buf, "\\b"); break;
    case '\f': strcpy(buf, "\\f"); break;
    case '\n': strcpy(buf, "\\n"); break;
    case '\r': strcpy(buf, "\\r"); break;
    case '\t': strcpy(buf, "\\t"); break;
    case '\v': strcpy(buf, "\\v"); break;
    default:
        if (c >= 0x20 && c < 0x7f) { buf[0] = (char)c; buf[1] = '\0'; }
        else snprintf(buf, 8, "%03o", (unsigned)c);
        break;
    }
}

int pb_od(int argc, char **argv, const char *name)
{
    (void)name;
    char radix = 'o';
    OdType types[8];
    int ntypes = 0;
    unsigned long long skip = 0, limit = 0;
    int have_limit = 0, verbose = 0;
    unsigned long long width = 16;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "-v") || !strcmp(a, "--output-duplicates")) { verbose = 1; continue; }
        if (!strcmp(a, "--traditional")) continue;
        if (a[1] == '-') {
            if (!strncmp(a, "--address-radix=", 16)) {
                const char *v = a + 16;
                if (!v[0] || v[1] || !strchr("doxn", v[0])) { pb_err("invalid address radix '%s'", v); return 1; }
                radix = v[0];
                continue;
            }
            if (!strncmp(a, "--format=", 9)) {
                int nn = od_parse_types(a + 9, types, 8, ntypes);
                if (nn < 0) { pb_err("invalid type string '%s'", a + 9); return 1; }
                ntypes = nn; continue;
            }
            if (!strcmp(a, "--skip") || !strncmp(a, "--skip=", 7)) {
                const char *v = a[6] == '=' ? a + 7 : (i + 1 < argc ? argv[++i] : NULL);
                if (!v || parse_size_opt(v, &skip) != 0) { pb_err("invalid skip value"); return 1; }
                continue;
            }
            if (!strcmp(a, "--read-bytes") || !strncmp(a, "--read-bytes=", 13)) {
                const char *v = a[12] == '=' ? a + 13 : (i + 1 < argc ? argv[++i] : NULL);
                if (!v || parse_size_opt(v, &limit) != 0) { pb_err("invalid byte count"); return 1; }
                have_limit = 1; continue;
            }
            if (!strcmp(a, "--width") || !strncmp(a, "--width=", 8)) {
                const char *v = a[7] == '=' ? a + 8 : (i + 1 < argc ? argv[++i] : NULL);
                unsigned long long w = 32;
                if (v && parse_size_opt(v, &w) != 0) { pb_err("invalid width"); return 1; }
                if (w < 1 || w > 4096) { pb_err("invalid width"); return 1; }
                width = w; continue;
            }
            pb_err("unrecognized option '%s'", a);
            return 1;
        }
        for (const char *p = a + 1; *p; p++) {
            char c = *p;
            if (c == 'v') { verbose = 1; continue; }
            if (c == 'A' || c == 't' || c == 'j' || c == 'N') {
                const char *val;
                if (p[1]) { val = p + 1; p += strlen(p + 1); }
                else {
                    if (i + 1 >= argc) { pb_err("option requires an argument -- '%c'", c); return 1; }
                    val = argv[++i];
                }
                if (c == 'A') {
                    if (!val[0] || val[1] || !strchr("doxn", val[0])) { pb_err("invalid address radix '%s'", val); return 1; }
                    radix = val[0];
                } else if (c == 't') {
                    int nn = od_parse_types(val, types, 8, ntypes);
                    if (nn < 0) { pb_err("invalid type string '%s'", val); return 1; }
                    ntypes = nn;
                } else if (c == 'j') {
                    if (parse_size_opt(val, &skip) != 0) { pb_err("invalid skip value"); return 1; }
                } else {
                    if (parse_size_opt(val, &limit) != 0) { pb_err("invalid byte count"); return 1; }
                    have_limit = 1;
                }
                break;
            }
            if (c == 'w') {
                if (p[1]) {
                    unsigned long long w = 0;
                    if (parse_size_opt(p + 1, &w) != 0 || w < 1 || w > 4096) { pb_err("invalid width"); return 1; }
                    width = w;
                    p += strlen(p + 1);
                } else {
                    width = 32;
                }
                break;
            }
            pb_err("invalid option -- '%c'", c);
            return 1;
        }
    }
    if (ntypes == 0) {
        types[0].kind = 'o';
        types[0].size = 2;
        ntypes = 1;
    }
    int nfiles = argc - i;
    char *default_files[1];
    char **files;
    if (nfiles == 0) {
        default_files[0] = (char *)"-";
        files = default_files;
        nfiles = 1;
    } else files = argv + i;
    DStream ds;
    ds_init(&ds, files, nfiles);
    if (skip > 0) {
        int r = ds_skip(&ds, skip);
        if (r < 0) { ds_close(&ds); return 1; }
    }
    unsigned long long addr_base = skip;
    unsigned long long processed = 0;
    unsigned char *block = (unsigned char *)pb_xmalloc((size_t)width);
    unsigned char *prev = (unsigned char *)pb_xmalloc((size_t)width);
    size_t prev_len = 0;
    int starred = 0;
    int status = 0;
    int addr_width = radix == 'x' ? 6 : 7;
    for (;;) {
        unsigned long long want = width;
        if (have_limit) {
            if (limit == 0 || processed >= limit) break;
            if (limit - processed < want) want = limit - processed;
        }
        ssize_t got = ds_read(&ds, block, (size_t)want);
        if (got < 0) { status = 1; break; }
        if (got == 0) break;
        size_t blen = (size_t)got;
        if (!verbose && blen == prev_len && blen > 0 && memcmp(block, prev, blen) == 0) {
            if (!starred) { fputs("*\n", stdout); starred = 1; }
            processed += blen;
            continue;
        }
        starred = 0;
        memcpy(prev, block, blen);
        prev_len = blen;
        for (int ti = 0; ti < ntypes; ti++) {
            OdType ty = types[ti];
            if (radix != 'n') {
                if (ti == 0) {
                    unsigned long long a = addr_base + processed;
                    if (radix == 'x') printf("%0*llx", addr_width, a);
                    else if (radix == 'd') printf("%0*lld", addr_width, (long long)a);
                    else printf("%0*llo", addr_width, a);
                } else {
                    for (int k = 0; k < addr_width; k++) fputc(' ', stdout);
                }
            }
            if (ty.kind == 'c') {
                for (size_t k = 0; k < blen; k++) {
                    char rep[16];
                    od_char_repr(block[k], rep);
                    printf(" %3s", rep);
                }
                fputc('\n', stdout);
                continue;
            }
            int ts = ty.size;
            int w = od_int_width(ty.kind, ts);
            for (size_t k = 0; k < blen; k += (size_t)ts) {
                uint64_t v = 0;
                for (int b = 0; b < ts && k + (size_t)b < blen; b++)
                    v |= (uint64_t)block[k + (size_t)b] << (8 * b);
                if (ty.kind == 'x') printf(" %0*llx", w, (unsigned long long)v);
                else if (ty.kind == 'o') printf(" %0*llo", w, (unsigned long long)v);
                else if (ty.kind == 'u') printf(" %*llu", w, (unsigned long long)v);
                else {
                    long long sv;
                    if (ts == 1) sv = (int8_t)v;
                    else if (ts == 2) sv = (int16_t)v;
                    else if (ts == 4) sv = (int32_t)v;
                    else sv = (long long)v;
                    printf(" %*lld", w, sv);
                }
            }
            fputc('\n', stdout);
        }
        processed += blen;
    }
    if (radix != 'n') {
        unsigned long long a = addr_base + processed;
        if (radix == 'x') printf("%0*llx\n", addr_width, a);
        else if (radix == 'd') printf("%0*lld\n", addr_width, (long long)a);
        else printf("%0*llo\n", addr_width, a);
    }
    free(block);
    free(prev);
    ds_close(&ds);
    return status || ds.err || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* hexdump                                                             */
/* ------------------------------------------------------------------ */

static int hexdump_read_block(DStream *ds, unsigned char *buf, size_t want, size_t *got)
{
    ssize_t n = ds_read(ds, buf, want);
    if (n < 0) return -1;
    *got = (size_t)n;
    return 0;
}

int pb_hexdump(int argc, char **argv, const char *name)
{
    (void)name;
    char mode = 'x';
    unsigned long long skip = 0;
    int have_limit = 0;
    unsigned long long limit = 0;
    int verbose = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--canonical")) { mode = 'C'; continue; }
        if (!strcmp(a, "--no-squeezing")) { verbose = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            char c = *p;
            if (c == 'C') mode = 'C';
            else if (c == 'x') mode = 'x';
            else if (c == 'b') mode = 'b';
            else if (c == 'c') mode = 'c';
            else if (c == 'v') verbose = 1;
            else if (c == 'n' || c == 's') {
                const char *val;
                if (p[1]) { val = p + 1; p += strlen(p + 1); }
                else {
                    if (i + 1 >= argc) { pb_err("option requires an argument -- '%c'", c); return 1; }
                    val = argv[++i];
                }
                unsigned long long v = 0;
                if (parse_size_opt(val, &v) != 0) { pb_err("invalid number '%s'", val); return 1; }
                if (c == 'n') { limit = v; have_limit = 1; }
                else skip = v;
                break;
            } else if (c == 'e' || c == 'f') {
                if (p[1]) { p += strlen(p + 1); }
                else if (i + 1 < argc) i++;
                pb_err("custom formats (-e/-f) are not implemented");
                return 1;
            } else {
                pb_err("invalid option -- '%c'", c);
                return 1;
            }
        }
    }
    int nfiles = argc - i;
    char *default_files[1];
    char **files = nfiles ? argv + i : default_files;
    if (!nfiles) { default_files[0] = (char *)"-"; nfiles = 1; }
    DStream ds;
    ds_init(&ds, files, nfiles);
    if (skip > 0) {
        if (ds_skip(&ds, skip) < 0) { ds_close(&ds); return 1; }
    }
    unsigned long long addr_base = skip;
    unsigned long long processed = 0;
    unsigned char block[16], prev[16];
    size_t prev_len = 0;
    int starred = 0, status = 0;
    int any = 0;
    for (;;) {
        size_t want = 16;
        if (have_limit) {
            if (limit == 0 || processed >= limit) break;
            if (limit - processed < want) want = (size_t)(limit - processed);
        }
        size_t blen = 0;
        if (hexdump_read_block(&ds, block, want, &blen) != 0) { status = 1; break; }
        if (blen == 0) break;
        any = 1;
        if (!verbose && blen == prev_len && memcmp(block, prev, blen) == 0) {
            if (!starred) { puts("*"); starred = 1; }
            processed += blen;
            continue;
        }
        starred = 0;
        memcpy(prev, block, blen);
        prev_len = blen;
        if (mode == 'C') {
            printf("%08llx  ", addr_base + processed);
            for (size_t k = 0; k < 16; k++) {
                if (k < blen) printf("%02x ", block[k]);
                else fputs("   ", stdout);
                if (k == 7) fputc(' ', stdout);
            }
            fputc(' ', stdout);
            fputc('|', stdout);
            for (size_t k = 0; k < blen; k++) {
                unsigned char c = block[k];
                fputc((c >= 0x20 && c < 0x7f) ? c : '.', stdout);
            }
            fputs("|\n", stdout);
        } else if (mode == 'x') {
            printf("%07llx", addr_base + processed);
            for (size_t k = 0; k < 16 && k < (size_t)((blen + 1) & ~1u); k += 2) {
                unsigned v = block[k];
                if (k + 1 < blen) v |= (unsigned)block[k + 1] << 8;
                printf(" %04x", v);
            }
            for (size_t k = ((blen + 1) & ~1u); k < 16; k += 2) fputs("     ", stdout);
            fputc('\n', stdout);
        } else if (mode == 'b') {
            printf("%07llx", addr_base + processed);
            for (size_t k = 0; k < 16; k++) {
                if (k < blen) printf(" %03o", block[k]);
                else fputs("    ", stdout);
            }
            fputc('\n', stdout);
        } else {
            printf("%07llx", addr_base + processed);
            for (size_t k = 0; k < 16; k++) {
                if (k < blen) {
                    char rep[16];
                    od_char_repr(block[k], rep);
                    printf(" %3s", rep);
                } else fputs("    ", stdout);
            }
            fputc('\n', stdout);
        }
        processed += blen;
    }
    if (mode == 'C') {
        if (any) printf("%08llx\n", addr_base + processed);
    } else {
        if (any) printf("%07llx\n", addr_base + processed);
    }
    ds_close(&ds);
    return status || ds.err || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* xxd                                                                 */
/* ------------------------------------------------------------------ */

static int xxd_hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int xxd_reverse(const unsigned char *in, size_t len, int plain)
{
    PcBuf out;
    pc_buf_init(&out);
    if (plain) {
        int hi = -1;
        for (size_t i = 0; i < len; i++) {
            unsigned char c = in[i];
            if (isspace(c)) continue;
            int v = xxd_hexval(c);
            if (v < 0) { pb_err("invalid hex character"); pc_buf_free(&out); return -1; }
            if (hi < 0) hi = v;
            else { pc_buf_appendc(&out, (char)((hi << 4) | v)); hi = -1; }
        }
        if (hi >= 0) { pb_err("odd number of hex digits"); pc_buf_free(&out); return -1; }
        if (out.len) fwrite(out.s, 1u, out.len, stdout);
        pc_buf_free(&out);
        return 0;
    }
    /* Normal xxd dump reverse: handle lines with optional "address:" prefix. */
    size_t pos = 0;
    while (pos < len) {
        size_t eol = pos;
        while (eol < len && in[eol] != '\n') eol++;
        size_t end = eol;
        if (end > pos && in[end - 1] == '\r') end--;
        /* Skip leading whitespace */
        size_t p = pos;
        while (p < end && (in[p] == ' ' || in[p] == '\t')) p++;
        /* Optional address prefix: hex digits followed by ':' */
        size_t q = p;
        while (q < end && isxdigit(in[q])) q++;
        if (q > p && q < end && in[q] == ':') p = q + 1;
        int started = 0;
        while (p < end) {
            if (in[p] == ' ' || in[p] == '\t') {
                /* Two spaces end the hex field in normal xxd output. */
                if (in[p] == ' ' && p + 1 < end && in[p + 1] == ' ') break;
                p++;
                continue;
            }
            if (in[p] == '|') break;
            int hi = xxd_hexval(in[p]);
            if (hi < 0) {
                if (started) break;
                p++;
                continue;
            }
            if (p + 1 >= end) break;
            int lo = xxd_hexval(in[p + 1]);
            if (lo < 0) { p++; continue; }
            pc_buf_appendc(&out, (char)((hi << 4) | lo));
            started = 1;
            p += 2;
        }
        pos = eol < len ? eol + 1 : len;
    }
    if (out.len) fwrite(out.s, 1u, out.len, stdout);
    pc_buf_free(&out);
    return 0;
}

int pb_xxd(int argc, char **argv, const char *name)
{
    (void)name;
    int plain = 0, reverse = 0, upper = 0;
    int cols = -1;
    int group = 2;
    int have_limit = 0;
    unsigned long long limit = 0;
    long long skip = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--plain")) { plain = 1; continue; }
        if (!strcmp(a, "--revert")) { reverse = 1; continue; }
        if (!strcmp(a, "--upper-case")) { upper = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            char c = *p;
            if (c == 'p') plain = 1;
            else if (c == 'r') reverse = 1;
            else if (c == 'u') upper = 1;
            else if (c == 'c' || c == 'g' || c == 'l' || c == 's') {
                const char *val;
                if (p[1]) { val = p + 1; p += strlen(p + 1); }
                else {
                    if (i + 1 >= argc) { pb_err("option requires an argument -- '%c'", c); return 1; }
                    val = argv[++i];
                }
                errno = 0;
                char *end = NULL;
                long long v = strtoll(val, &end, 0);
                if (errno || end == val || *end) { pb_err("invalid number '%s'", val); return 1; }
                if (c == 'c') {
                    if (v < 1 || v > 1024) { pb_err("invalid number of columns '%s'", val); return 1; }
                    cols = (int)v;
                } else if (c == 'g') {
                    if (v < 1 || v > 1024) { pb_err("invalid group size '%s'", val); return 1; }
                    group = (int)v;
                } else if (c == 'l') {
                    if (v < 0) { pb_err("invalid length '%s'", val); return 1; }
                    limit = (unsigned long long)v; have_limit = 1;
                } else {
                    skip = v;
                }
                break;
            } else {
                pb_err("invalid option -- '%c'", c);
                return 1;
            }
        }
    }
    if (argc - i > 1) { pb_err("extra operand '%s'", argv[i + 1]); return 1; }
    if (cols < 0) cols = plain ? 30 : 16;
    if (group > cols) group = cols;
    const char *path = argc - i == 1 ? argv[i] : "-";
    int is_stdin = 0;
    FILE *fp = NULL;
    if (pb_open_input(path, &fp, &is_stdin) != 0) {
        pb_err("%s: %s", path, strerror(errno));
        return 1;
    }
    if (reverse) {
        size_t len = 0;
        char *data = pb_read_limit(fp, 0, &len);
        pb_close_input(fp, is_stdin);
        if (!data) { pb_err("read error: %s", strerror(errno)); return 1; }
        int rc = xxd_reverse((const unsigned char *)data, len, plain);
        free(data);
        if (rc != 0) return 1;
        return fflush(stdout) != 0 ? 1 : 0;
    }
    /* Skip handling. */
    unsigned long long addr = 0;
    if (skip > 0) {
        unsigned char tmp[8192];
        unsigned long long left = (unsigned long long)skip;
        while (left > 0) {
            size_t want = left > sizeof(tmp) ? sizeof(tmp) : (size_t)left;
            size_t n = fread(tmp, 1u, want, fp);
            if (n == 0) break;
            left -= n;
        }
        addr = (unsigned long long)skip - left;
    } else if (skip < 0) {
        if (is_stdin) { pb_err("cannot use negative offset with standard input"); pb_close_input(fp, is_stdin); return 1; }
        if (fseeko(fp, 0, SEEK_END) != 0) { pb_err("cannot seek: %s", strerror(errno)); pb_close_input(fp, is_stdin); return 1; }
        off_t sz = ftello(fp);
        off_t start = sz + skip;
        if (start < 0) start = 0;
        if (fseeko(fp, start, SEEK_SET) != 0) { pb_err("cannot seek: %s", strerror(errno)); pb_close_input(fp, is_stdin); return 1; }
        addr = (unsigned long long)start;
    }
    unsigned char *line = (unsigned char *)pb_xmalloc((size_t)cols);
    unsigned long long processed = 0;
    int status = 0;
    for (;;) {
        size_t want = (size_t)cols;
        if (have_limit) {
            if (processed >= limit) break;
            if (limit - processed < want) want = (size_t)(limit - processed);
        }
        size_t n = fread(line, 1u, want, fp);
        if (n == 0) break;
        if (plain) {
            for (size_t k = 0; k < n; k++) printf(upper ? "%02X" : "%02x", line[k]);
            fputc('\n', stdout);
        } else {
            if (upper) printf("%08llX: ", addr + processed);
            else printf("%08llx: ", addr + processed);
            int groups = (cols + group - 1) / group;
            for (int g = 0; g < groups; g++) {
                size_t start = (size_t)g * (size_t)group;
                for (int b = 0; b < group; b++) {
                    size_t idx = start + (size_t)b;
                    if (idx < n) printf(upper ? "%02X" : "%02x", line[idx]);
                    else fputs("  ", stdout);
                }
                fputc(' ', stdout);
            }
            fputc(' ', stdout);
            for (size_t k = 0; k < n; k++) {
                unsigned char c = line[k];
                fputc((c >= 0x20 && c < 0x7f) ? c : '.', stdout);
            }
            fputc('\n', stdout);
        }
        processed += n;
        if (n < want) break;
    }
    free(line);
    pb_close_input(fp, is_stdin);
    return status || pb_out_error();
}
