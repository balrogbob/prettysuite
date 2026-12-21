/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_codec.c - base64 and base32 encoding/decoding. */
#define _GNU_SOURCE
#include "pb.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FILE *out;
    unsigned char buf[16384];
    size_t n;
} EncSink;

static void sink_put(EncSink *s, unsigned char c)
{
    if (s->n == sizeof(s->buf)) {
        fwrite(s->buf, 1u, s->n, s->out);
        s->n = 0;
    }
    s->buf[s->n++] = c;
}

static void sink_flush(EncSink *s)
{
    if (s->n) {
        fwrite(s->buf, 1u, s->n, s->out);
        s->n = 0;
    }
}

typedef struct {
    int decode, ignore_garbage, wrap;
    int pad_chars;
} CodecOpts;

static int codec_parse_args(int argc, char **argv, CodecOpts *o, int *first)
{
    o->decode = 0; o->ignore_garbage = 0; o->wrap = 76;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--decode")) { o->decode = 1; continue; }
        if (!strcmp(a, "--ignore-garbage")) { o->ignore_garbage = 1; continue; }
        if (!strcmp(a, "--wrap")) {
            if (i + 1 >= argc) { pb_err("option '--wrap' requires an argument"); return -1; }
            i++;
            char *end = NULL;
            errno = 0;
            long v = strtol(argv[i], &end, 10);
            if (errno || end == argv[i] || *end || v < 0 || v > 1000000) {
                pb_err("invalid wrap size: '%s'", argv[i]); return -1;
            }
            o->wrap = (int)v;
            continue;
        }
        if (!strncmp(a, "--wrap=", 7)) {
            char *end = NULL;
            errno = 0;
            long v = strtol(a + 7, &end, 10);
            if (errno || end == a + 7 || *end || v < 0 || v > 1000000) {
                pb_err("invalid wrap size: '%s'", a + 7); return -1;
            }
            o->wrap = (int)v;
            continue;
        }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return -1; }
        for (const char *p = a + 1; *p; p++) {
            char c = *p;
            if (c == 'd') o->decode = 1;
            else if (c == 'i') o->ignore_garbage = 1;
            else if (c == 'w') {
                const char *val;
                if (p[1]) { val = p + 1; p += strlen(p + 1); }
                else {
                    if (i + 1 >= argc) { pb_err("option '-w' requires an argument"); return -1; }
                    val = argv[++i];
                }
                char *end = NULL;
                errno = 0;
                long v = strtol(val, &end, 10);
                if (errno || end == val || *end || v < 0 || v > 1000000) {
                    pb_err("invalid wrap size: '%s'", val); return -1;
                }
                o->wrap = (int)v;
                break;
            } else {
                pb_err("invalid option -- '%c'", c);
                return -1;
            }
        }
    }
    *first = i;
    return 0;
}

/* ------------------------------------------------------------------ */
/* base64                                                              */
/* ------------------------------------------------------------------ */

static const char b64_alpha[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_val(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static int base64_encode_fp(FILE *fp, FILE *out, int wrap)
{
    EncSink sink;
    sink.out = out; sink.n = 0;
    unsigned char buf[12288];
    int col = 0;
    int any = 0;
    for (;;) {
        size_t n = fread(buf, 1u, sizeof(buf), fp);
        if (n == 0) break;
        any = 1;
        for (size_t i = 0; i < n; i += 3) {
            unsigned b0 = buf[i];
            unsigned b1 = (i + 1 < n) ? buf[i + 1] : 0;
            unsigned b2 = (i + 2 < n) ? buf[i + 2] : 0;
            char q[4];
            q[0] = b64_alpha[b0 >> 2];
            q[1] = b64_alpha[((b0 & 3) << 4) | (b1 >> 4)];
            q[2] = (i + 1 < n) ? b64_alpha[((b1 & 15) << 2) | (b2 >> 6)] : '=';
            q[3] = (i + 2 < n) ? b64_alpha[b2 & 63] : '=';
            for (int k = 0; k < 4; k++) {
                sink_put(&sink, (unsigned char)q[k]);
                col++;
                if (wrap > 0 && col == wrap) {
                    sink_put(&sink, '\n');
                    col = 0;
                }
            }
        }
        if (n < sizeof(buf)) {
            if (ferror(fp)) { sink_flush(&sink); return -1; }
            break;
        }
    }
    if (any && wrap > 0 && col > 0) sink_put(&sink, '\n');
    sink_flush(&sink);
    return 0;
}

static int base64_decode_fp(FILE *fp, FILE *out, int ignore)
{
    EncSink sink;
    sink.out = out; sink.n = 0;
    unsigned char buf[16384];
    unsigned int acc = 0;
    int nbits = 0;
    int qpos = 0;
    int ended = 0;
    int padding = 0;
    int bad = 0;
    for (;;) {
        size_t n = fread(buf, 1u, sizeof(buf), fp);
        if (n == 0) break;
        for (size_t i = 0; i < n && !bad; i++) {
            unsigned char c = buf[i];
            if (isspace((unsigned char)c)) continue;
            if (c == '=') {
                if (ended || qpos < 2 || qpos == 0) { bad = 1; break; }
                padding = 1;
                nbits = 0;
                qpos = (qpos + 1) & 3;
                if (qpos == 0) ended = 1;
                continue;
            }
            int v = b64_val(c);
            if (v < 0) {
                if (ignore) continue;
                bad = 1;
                break;
            }
            if (ended || padding) { bad = 1; break; }
            acc = (acc << 6) | (unsigned int)v;
            nbits += 6;
            while (nbits >= 8) {
                sink_put(&sink, (unsigned char)((acc >> (nbits - 8)) & 0xFF));
                nbits -= 8;
            }
            qpos = (qpos + 1) & 3;
        }
        if (n < sizeof(buf)) {
            if (ferror(fp)) { sink_flush(&sink); return -1; }
            break;
        }
    }
    if (!ignore && (bad || (padding && !ended) || (!padding && qpos == 1))) {
        sink_flush(&sink);
        pb_err("invalid input");
        return -1;
    }
    sink_flush(&sink);
    return 0;
}

/* base32 separate implementation to avoid sharing state layout. */
static int b32_decode_char(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a';
    if (c >= '2' && c <= '7') return c - '2' + 26;
    return -1;
}

static int base32_encode_fp(FILE *fp, FILE *out, int wrap)
{
    static const char alpha[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    EncSink sink;
    sink.out = out; sink.n = 0;
    unsigned char buf[20480]; /* multiple of 5 */
    int col = 0;
    int any = 0;
    for (;;) {
        size_t n = fread(buf, 1u, sizeof(buf), fp);
        if (n == 0) break;
        any = 1;
        for (size_t i = 0; i < n; i += 5) {
            size_t rem = n - i;
            if (rem > 5) rem = 5;
            unsigned long long v = 0;
            for (size_t k = 0; k < 5; k++) v = (v << 8) | (k < rem ? buf[i + k] : 0u);
            int chars = (int)((rem * 8u + 4u) / 5u);
            for (int k = 0; k < 8; k++) {
                unsigned char ch;
                if (k < chars) {
                    int shift = 35 - k * 5;
                    ch = (unsigned char)alpha[(v >> shift) & 31];
                } else ch = '=';
                sink_put(&sink, ch);
                col++;
                if (wrap > 0 && col == wrap) { sink_put(&sink, '\n'); col = 0; }
            }
        }
        if (n < sizeof(buf)) {
            if (ferror(fp)) { sink_flush(&sink); return -1; }
            break;
        }
    }
    if (any && wrap > 0 && col > 0) sink_put(&sink, '\n');
    sink_flush(&sink);
    return 0;
}

static int base32_decode_fp(FILE *fp, FILE *out, int ignore)
{
    EncSink sink;
    sink.out = out; sink.n = 0;
    unsigned char buf[16384];
    unsigned int acc = 0;
    int nbits = 0;
    int qpos = 0;
    int ended = 0;
    int padding = 0;
    int bad = 0;
    for (;;) {
        size_t n = fread(buf, 1u, sizeof(buf), fp);
        if (n == 0) break;
        for (size_t i = 0; i < n && !bad; i++) {
            unsigned char c = buf[i];
            if (isspace((unsigned char)c)) continue;
            if (c == '=') {
                if (ended) { bad = 1; break; }
                if (!padding) {
                    if (!(qpos == 2 || qpos == 4 || qpos == 5 || qpos == 7)) { bad = 1; break; }
                    padding = 1;
                }
                nbits = 0;
                qpos = (qpos + 1) & 7;
                if (qpos == 0) ended = 1;
                continue;
            }
            int v = b32_decode_char(c);
            if (v < 0) {
                if (ignore) continue;
                bad = 1; break;
            }
            if (ended || padding) { bad = 1; break; }
            acc = (acc << 5) | (unsigned int)v;
            nbits += 5;
            while (nbits >= 8) {
                sink_put(&sink, (unsigned char)((acc >> (nbits - 8)) & 0xFF));
                nbits -= 8;
            }
            qpos = (qpos + 1) & 7;
        }
        if (n < sizeof(buf)) {
            if (ferror(fp)) { sink_flush(&sink); return -1; }
            break;
        }
    }
    if (!ignore) {
        int valid_tail = (qpos == 0 || qpos == 2 || qpos == 4 || qpos == 5 || qpos == 7);
        if (bad || (padding && !ended) || (!padding && !valid_tail)) {
            sink_flush(&sink);
            pb_err("invalid input");
            return -1;
        }
    }
    sink_flush(&sink);
    return 0;
}

int pb_base64(int argc, char **argv, const char *name)
{
    (void)name;
    CodecOpts o;
    int first = 1;
    if (codec_parse_args(argc, argv, &o, &first) != 0) return 1;
    if (argc - first > 1) { pb_err("extra operand '%s'", argv[first + 1]); return 1; }
    const char *path = argc - first == 1 ? argv[first] : "-";
    int is_stdin = 0;
    FILE *fp = NULL;
    if (pb_open_input(path, &fp, &is_stdin) != 0) {
        pb_err("%s: %s", path, strerror(errno));
        return 1;
    }
    int rc = o.decode ? base64_decode_fp(fp, stdout, o.ignore_garbage)
                      : base64_encode_fp(fp, stdout, o.wrap);
    pb_close_input(fp, is_stdin);
    if (rc != 0) return 1;
    if (fflush(stdout) != 0) { pb_err("write error: %s", strerror(errno)); return 1; }
    return 0;
}

int pb_base32(int argc, char **argv, const char *name)
{
    (void)name;
    CodecOpts o;
    int first = 1;
    if (codec_parse_args(argc, argv, &o, &first) != 0) return 1;
    if (argc - first > 1) { pb_err("extra operand '%s'", argv[first + 1]); return 1; }
    const char *path = argc - first == 1 ? argv[first] : "-";
    int is_stdin = 0;
    FILE *fp = NULL;
    if (pb_open_input(path, &fp, &is_stdin) != 0) {
        pb_err("%s: %s", path, strerror(errno));
        return 1;
    }
    int rc = o.decode ? base32_decode_fp(fp, stdout, o.ignore_garbage)
                      : base32_encode_fp(fp, stdout, o.wrap);
    pb_close_input(fp, is_stdin);
    if (rc != 0) return 1;
    if (fflush(stdout) != 0) { pb_err("write error: %s", strerror(errno)); return 1; }
    return 0;
}
