/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* deflate.c - CRC-32, raw DEFLATE inflate/deflate and gzip, from scratch. */
#include "deflate.h"

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void seterr(char *err, size_t cap, const char *fmt, ...) {
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------------ */
/* CRC-32                                                              */
/* ------------------------------------------------------------------ */

static uint32_t g_crc_table[256];
static int g_crc_ready;

static void crc_init(void) {
    if (g_crc_ready) return;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        g_crc_table[i] = c;
    }
    g_crc_ready = 1;
}

uint32_t crc32_update(uint32_t crc, const void *data, size_t len) {
    crc_init();
    const uint8_t *p = (const uint8_t *)data;
    crc = ~crc;
    while (len--)
        crc = g_crc_table[(crc ^ *p++) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

uint32_t crc32_buf(const void *data, size_t len) {
    return crc32_update(0, data, len);
}

/* ------------------------------------------------------------------ */
/* Inflater                                                            */
/* ------------------------------------------------------------------ */

#define INF_MAXBITS 15
#define INF_MAXLCODES 288
#define INF_MAXDCODES 32
#define INF_MAXSYMS (INF_MAXLCODES + INF_MAXDCODES)

typedef struct {
    const uint8_t *in;
    size_t in_len, in_pos;
    uint32_t bitbuf;
    int bitcnt;
    uint8_t *out;
    size_t out_len, out_cap, max_out;
    int failed;
    char *err;
    size_t errcap;
} Inflater;

typedef struct {
    int counts[INF_MAXBITS + 1];
    int symbols[INF_MAXSYMS];
    int nsym;
} Huff;

static int inf_grow(Inflater *z, size_t need) {
    if (need <= z->out_cap) return 0;
    if (need > z->max_out) {
        z->failed = 1;
        seterr(z->err, z->errcap, "decompressed data exceeds the allowed size");
        return -1;
    }
    size_t cap = z->out_cap ? z->out_cap : 32768;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) { cap = need; break; }
        cap *= 2;
    }
    if (cap > z->max_out) cap = z->max_out;
    if (cap < need) cap = need;
    uint8_t *p = (uint8_t *)realloc(z->out, cap);
    if (!p) {
        z->failed = 1;
        seterr(z->err, z->errcap, "out of memory while decompressing");
        return -1;
    }
    z->out = p;
    z->out_cap = cap;
    return 0;
}

static int inf_bits(Inflater *z, int n) {
    if (n == 0) return 0;
    while (z->bitcnt < n) {
        if (z->in_pos >= z->in_len) {
            z->failed = 1;
            seterr(z->err, z->errcap, "truncated DEFLATE stream");
            return -1;
        }
        z->bitbuf |= (uint32_t)z->in[z->in_pos++] << z->bitcnt;
        z->bitcnt += 8;
    }
    uint32_t mask = (n == 32) ? 0xFFFFFFFFu : ((1u << n) - 1u);
    uint32_t v = z->bitbuf & mask;
    z->bitbuf >>= n;
    z->bitcnt -= n;
    return (int)v;
}

static void inf_align(Inflater *z) {
    int drop = z->bitcnt & 7;
    z->bitbuf >>= drop;
    z->bitcnt -= drop;
}

static int inf_byte(Inflater *z, uint8_t b) {
    if (z->out_len >= z->out_cap && inf_grow(z, z->out_len + 1) != 0)
        return -1;
    z->out[z->out_len++] = b;
    return 0;
}

static int huff_build(Huff *h, const uint8_t *lengths, int n) {
    memset(h, 0, sizeof(*h));
    if (n <= 0 || n > INF_MAXSYMS) return -1;
    h->nsym = n;
    for (int i = 0; i < n; i++) {
        if (lengths[i] > INF_MAXBITS) return -1;
        h->counts[lengths[i]]++;
    }
    if (h->counts[0] == n) return 0; /* empty tree (allowed for distances) */
    int left = 1;
    for (int len = 1; len <= INF_MAXBITS; len++) {
        left <<= 1;
        left -= h->counts[len];
        if (left < 0) return -1;
    }
    int offs[INF_MAXBITS + 1];
    offs[1] = 0;
    for (int len = 1; len < INF_MAXBITS; len++)
        offs[len + 1] = offs[len] + h->counts[len];
    for (int sym = 0; sym < n; sym++) {
        int len = lengths[sym];
        if (len) h->symbols[offs[len]++] = sym;
    }
    return 0;
}

static int huff_decode(Inflater *z, const Huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= INF_MAXBITS; len++) {
        int b = inf_bits(z, 1);
        if (b < 0) return -1;
        code |= b;
        int count = h->counts[len];
        if (code - first < count)
            return h->symbols[index + (code - first)];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    z->failed = 1;
    seterr(z->err, z->errcap, "invalid Huffman code in DEFLATE stream");
    return -1;
}

static const int g_len_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
    67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const int g_len_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4,
    5, 5, 5, 5, 0
};
static const int g_dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513,
    769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static const int g_dist_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10,
    11, 11, 12, 12, 13, 13
};

static int inflate_codes(Inflater *z, const Huff *lit, const Huff *dist) {
    for (;;) {
        int sym = huff_decode(z, lit);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (inf_byte(z, (uint8_t)sym) != 0) return -1;
            continue;
        }
        if (sym == 256) return 0;
        if (sym < 257 || sym > 285) {
            z->failed = 1;
            seterr(z->err, z->errcap, "invalid literal/length symbol in DEFLATE stream");
            return -1;
        }
        int li = sym - 257;
        int len = g_len_base[li];
        if (g_len_extra[li]) {
            int e = inf_bits(z, g_len_extra[li]);
            if (e < 0) return -1;
            len += e;
        }
        int dsym = huff_decode(z, dist);
        if (dsym < 0) return -1;
        if (dsym < 0 || dsym >= 30) {
            z->failed = 1;
            seterr(z->err, z->errcap, "invalid distance symbol in DEFLATE stream");
            return -1;
        }
        int d = g_dist_base[dsym];
        if (g_dist_extra[dsym]) {
            int e = inf_bits(z, g_dist_extra[dsym]);
            if (e < 0) return -1;
            d += e;
        }
        if ((size_t)d > z->out_len) {
            z->failed = 1;
            seterr(z->err, z->errcap, "DEFLATE distance is past the start of the output");
            return -1;
        }
        if (z->out_len + (size_t)len > z->max_out && inf_grow(z, z->out_len + (size_t)len) != 0)
            return -1;
        if (z->out_len + (size_t)len > z->out_cap && inf_grow(z, z->out_len + (size_t)len) != 0)
            return -1;
        for (int k = 0; k < len; k++) {
            uint8_t b = z->out[z->out_len - (size_t)d];
            z->out[z->out_len++] = b;
        }
    }
}

int inflate_raw(const uint8_t *in, size_t in_len, size_t *consumed,
                uint8_t **out, size_t *out_len, size_t max_out,
                char *err, size_t errcap) {
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (consumed) *consumed = 0;
    if (!in || !out || !out_len) {
        seterr(err, errcap, "invalid inflate arguments");
        return -1;
    }
    Inflater z;
    memset(&z, 0, sizeof(z));
    z.in = in;
    z.in_len = in_len;
    z.max_out = max_out;
    z.err = err;
    z.errcap = errcap;
    Huff lit, dist;
    uint8_t lengths[INF_MAXSYMS];
    int bfinal = 0;

    while (!bfinal) {
        bfinal = inf_bits(&z, 1);
        int btype = inf_bits(&z, 2);
        if (bfinal < 0 || btype < 0) goto fail;
        if (btype == 0) {
            inf_align(&z);
            int len = inf_bits(&z, 16);
            int nlen = inf_bits(&z, 16);
            if (len < 0 || nlen < 0) goto fail;
            if ((len ^ 0xFFFF) != nlen) {
                z.failed = 1;
                seterr(err, errcap, "stored DEFLATE block has a bad length");
                goto fail;
            }
            for (int i = 0; i < len; i++) {
                int b = inf_bits(&z, 8);
                if (b < 0) goto fail;
                if (inf_byte(&z, (uint8_t)b) != 0) goto fail;
            }
        } else if (btype == 1 || btype == 2) {
            if (btype == 1) {
                for (int i = 0; i < 288; i++)
                    lengths[i] = (uint8_t)(i <= 143 ? 8 : i <= 255 ? 9 : i <= 279 ? 7 : 8);
                if (huff_build(&lit, lengths, 288) != 0) {
                    seterr(err, errcap, "could not build fixed Huffman table");
                    goto fail;
                }
                memset(lengths, 5, 32);
                if (huff_build(&dist, lengths, 32) != 0) {
                    seterr(err, errcap, "could not build fixed distance table");
                    goto fail;
                }
            } else {
                int hlit = inf_bits(&z, 5);
                int hdist = inf_bits(&z, 5);
                int hclen = inf_bits(&z, 4);
                if (hlit < 0 || hdist < 0 || hclen < 0) goto fail;
                hlit += 257;
                hdist += 1;
                hclen += 4;
                if (hlit > 286 || hdist > 32) {
                    z.failed = 1;
                    seterr(err, errcap, "invalid dynamic Huffman header");
                    goto fail;
                }
                static const int order[19] = {
                    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
                };
                uint8_t clens[19];
                memset(clens, 0, sizeof(clens));
                for (int i = 0; i < hclen; i++) {
                    int v = inf_bits(&z, 3);
                    if (v < 0) goto fail;
                    clens[order[i]] = (uint8_t)v;
                }
                Huff clh;
                if (huff_build(&clh, clens, 19) != 0) {
                    z.failed = 1;
                    seterr(err, errcap, "invalid code-length Huffman table");
                    goto fail;
                }
                int total = hlit + hdist;
                int at = 0;
                memset(lengths, 0, (size_t)total);
                while (at < total) {
                    int s = huff_decode(&z, &clh);
                    if (s < 0) goto fail;
                    if (s < 16) {
                        lengths[at++] = (uint8_t)s;
                    } else if (s == 16) {
                        int rep = inf_bits(&z, 2);
                        if (rep < 0) goto fail;
                        rep += 3;
                        if (at == 0 || at + rep > total) {
                            z.failed = 1;
                            seterr(err, errcap, "bad repeat in dynamic code lengths");
                            goto fail;
                        }
                        uint8_t prev = lengths[at - 1];
                        while (rep-- && at < total) lengths[at++] = prev;
                    } else if (s == 17) {
                        int rep = inf_bits(&z, 3);
                        if (rep < 0) goto fail;
                        rep += 3;
                        if (at + rep > total) {
                            z.failed = 1;
                            seterr(err, errcap, "bad zero run in dynamic code lengths");
                            goto fail;
                        }
                        while (rep-- && at < total) lengths[at++] = 0;
                    } else {
                        int rep = inf_bits(&z, 7);
                        if (rep < 0) goto fail;
                        rep += 11;
                        if (at + rep > total) {
                            z.failed = 1;
                            seterr(err, errcap, "bad long zero run in dynamic code lengths");
                            goto fail;
                        }
                        while (rep-- && at < total) lengths[at++] = 0;
                    }
                }
                if (huff_build(&lit, lengths, hlit) != 0) {
                    z.failed = 1;
                    seterr(err, errcap, "invalid literal/length Huffman table");
                    goto fail;
                }
                if (huff_build(&dist, lengths + hlit, hdist) != 0) {
                    z.failed = 1;
                    seterr(err, errcap, "invalid distance Huffman table");
                    goto fail;
                }
            }
            if (inflate_codes(&z, &lit, &dist) != 0) goto fail;
        } else {
            z.failed = 1;
            seterr(err, errcap, "invalid DEFLATE block type");
            goto fail;
        }
    }

    if (consumed) {
        uint64_t bits = (uint64_t)z.in_pos * 8u - (uint64_t)z.bitcnt;
        uint64_t used = (bits + 7u) / 8u;
        if (used > in_len) used = in_len;
        *consumed = (size_t)used;
    }
    if (z.out_cap == 0) {
        z.out = (uint8_t *)malloc(1);
        if (!z.out) {
            seterr(err, errcap, "out of memory");
            return -1;
        }
    }
    *out = z.out;
    *out_len = z.out_len;
    return 0;

fail:
    free(z.out);
    if (!z.failed)
        seterr(err, errcap, "invalid DEFLATE stream");
    return -1;
}

/* ------------------------------------------------------------------ */
/* Deflater (fixed Huffman + LZ77, stored fallback)                    */
/* ------------------------------------------------------------------ */

typedef struct {
    uint8_t *out;
    size_t len, cap;
    uint32_t bitbuf;
    int bitcnt;
    int failed;
} BitWriter;

static int bw_reserve(BitWriter *b, size_t extra) {
    if (b->failed) return -1;
    if (extra > SIZE_MAX - b->len) { b->failed = 1; return -1; }
    size_t need = b->len + extra;
    if (need <= b->cap) return 0;
    size_t cap = b->cap ? b->cap : 4096;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) { cap = need; break; }
        cap *= 2;
    }
    uint8_t *p = (uint8_t *)realloc(b->out, cap);
    if (!p) { b->failed = 1; return -1; }
    b->out = p;
    b->cap = cap;
    return 0;
}

static void bw_byte(BitWriter *b, uint8_t v) {
    if (bw_reserve(b, 1) == 0) b->out[b->len++] = v;
}

static void bw_bits(BitWriter *b, uint32_t value, int n) {
    if (n <= 0) return;
    b->bitbuf |= (value & ((n == 32) ? 0xFFFFFFFFu : ((1u << n) - 1u))) << b->bitcnt;
    b->bitcnt += n;
    while (b->bitcnt >= 8) {
        bw_byte(b, (uint8_t)(b->bitbuf & 0xFFu));
        b->bitbuf >>= 8;
        b->bitcnt -= 8;
    }
}

static void bw_align(BitWriter *b) {
    if (b->bitcnt > 0) {
        bw_byte(b, (uint8_t)(b->bitbuf & 0xFFu));
        b->bitbuf = 0;
        b->bitcnt = 0;
    }
}

static uint32_t reverse_bits(uint32_t v, int n) {
    uint32_t r = 0;
    for (int i = 0; i < n; i++) {
        r = (r << 1) | (v & 1u);
        v >>= 1;
    }
    return r;
}

static int fixed_code(int sym, int *len, uint32_t *code) {
    if (sym <= 143) { *len = 8; *code = 0x30u + (uint32_t)sym; }
    else if (sym <= 255) { *len = 9; *code = 0x190u + (uint32_t)(sym - 144); }
    else if (sym <= 279) { *len = 7; *code = (uint32_t)(sym - 256); }
    else if (sym <= 287) { *len = 8; *code = 0xC0u + (uint32_t)(sym - 280); }
    else return -1;
    return 0;
}

static void bw_fixed_symbol(BitWriter *b, int sym) {
    int len;
    uint32_t code;
    if (fixed_code(sym, &len, &code) == 0)
        bw_bits(b, reverse_bits(code, len), len);
}

static void bw_distance(BitWriter *b, int dist) {
    int code = 0;
    for (int i = 29; i >= 0; i--) {
        if (dist >= g_dist_base[i]) { code = i; break; }
    }
    bw_bits(b, reverse_bits((uint32_t)code, 5), 5);
    if (g_dist_extra[code])
        bw_bits(b, (uint32_t)(dist - g_dist_base[code]), g_dist_extra[code]);
}

static void bw_match(BitWriter *b, int len, int dist) {
    int code = 0;
    for (int i = 0; i < 29; i++) {
        int base = g_len_base[i];
        int extra = g_len_extra[i];
        int next = (i == 28) ? 259 : g_len_base[i + 1];
        if (len >= base && len < next) { code = i; break; }
        (void)extra;
    }
    bw_fixed_symbol(b, 257 + code);
    if (g_len_extra[code])
        bw_bits(b, (uint32_t)(len - g_len_base[code]), g_len_extra[code]);
    bw_distance(b, dist);
}

#define LZ_HASH_BITS 15
#define LZ_HASH_SIZE (1u << LZ_HASH_BITS)
#define LZ_MAX_CHAIN 64

static uint32_t lz_hash3(const uint8_t *p) {
    return (((uint32_t)p[0] << 10) ^ ((uint32_t)p[1] << 5) ^ (uint32_t)p[2]) &
           (LZ_HASH_SIZE - 1u);
}

static int deflate_fixed(const uint8_t *in, size_t len, BitWriter *b) {
    int32_t *head = (int32_t *)malloc((size_t)LZ_HASH_SIZE * sizeof(int32_t));
    int32_t *prev = (int32_t *)malloc(32768u * sizeof(int32_t));
    if (!head || !prev) {
        free(head);
        free(prev);
        b->failed = 1;
        return -1;
    }
    for (size_t i = 0; i < LZ_HASH_SIZE; i++) head[i] = -1;
    for (size_t i = 0; i < 32768u; i++) prev[i] = -1;

    bw_bits(b, 1, 1); /* BFINAL */
    bw_bits(b, 1, 2); /* BTYPE = fixed Huffman */

    size_t i = 0;
    while (i < len) {
        int best_len = 0, best_dist = 0;
        if (i + 3 <= len) {
            uint32_t h = lz_hash3(in + i);
            int32_t cand = head[h];
            int maxlen = (int)(len - i);
            if (maxlen > 258) maxlen = 258;
            int chain = 0;
            while (cand >= 0 && (size_t)cand < i && i - (size_t)cand <= 32768u &&
                   chain++ < LZ_MAX_CHAIN) {
                const uint8_t *a = in + (size_t)cand;
                const uint8_t *c = in + i;
                if (a[best_len] == c[best_len]) {
                    int l = 0;
                    while (l < maxlen && a[l] == c[l]) l++;
                    if (l > best_len) {
                        best_len = l;
                        best_dist = (int)(i - (size_t)cand);
                        if (l >= maxlen) break;
                    }
                }
                int32_t nxt = prev[(uint32_t)cand & 32767u];
                if (nxt >= cand) break;
                cand = nxt;
            }
            prev[i & 32767u] = head[h];
            head[h] = (int32_t)i;
        }
        if (best_len >= 3) {
            bw_match(b, best_len, best_dist);
            for (int k = 1; k < best_len; k++) {
                size_t p = i + (size_t)k;
                if (p + 3 <= len) {
                    uint32_t h2 = lz_hash3(in + p);
                    prev[p & 32767u] = head[h2];
                    head[h2] = (int32_t)p;
                }
            }
            i += (size_t)best_len;
        } else {
            bw_fixed_symbol(b, in[i]);
            i++;
        }
    }
    bw_fixed_symbol(b, 256); /* end of block */
    bw_align(b);
    free(head);
    free(prev);
    return b->failed ? -1 : 0;
}

static int deflate_stored(const uint8_t *in, size_t len, BitWriter *b) {
    size_t at = 0;
    do {
        size_t chunk = len - at;
        if (chunk > 65535u) chunk = 65535u;
        int final = (at + chunk == len);
        bw_bits(b, (uint32_t)final, 1);
        bw_bits(b, 0, 2); /* stored */
        bw_align(b);
        bw_bits(b, (uint32_t)chunk, 16);
        bw_bits(b, (uint32_t)(chunk ^ 0xFFFFu), 16);
        for (size_t i = 0; i < chunk; i++) bw_byte(b, in[at + i]);
        at += chunk;
    } while (at < len);
    bw_align(b);
    return b->failed ? -1 : 0;
}

int deflate_raw(const uint8_t *in, size_t len, uint8_t **out, size_t *out_len) {
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (!out || !out_len || (!in && len > 0)) return -1;
    BitWriter fixed;
    memset(&fixed, 0, sizeof(fixed));
    if (deflate_fixed(in ? in : (const uint8_t *)"", len, &fixed) != 0) {
        free(fixed.out);
        return -1;
    }
    BitWriter stored;
    memset(&stored, 0, sizeof(stored));
    if (deflate_stored(in ? in : (const uint8_t *)"", len, &stored) != 0) {
        free(fixed.out);
        free(stored.out);
        return -1;
    }
    if (stored.len < fixed.len) {
        free(fixed.out);
        *out = stored.out;
        *out_len = stored.len;
    } else {
        free(stored.out);
        *out = fixed.out;
        *out_len = fixed.len;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* gzip                                                                */
/* ------------------------------------------------------------------ */

int gzip_compress(const uint8_t *in, size_t len, uint8_t **out, size_t *out_len) {
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (!out || !out_len || (!in && len > 0)) return -1;
    uint8_t *def = NULL;
    size_t def_len = 0;
    if (deflate_raw(in, len, &def, &def_len) != 0) return -1;
    size_t total = 10u + def_len + 8u;
    uint8_t *res = (uint8_t *)malloc(total);
    if (!res) { free(def); return -1; }
    static const uint8_t hdr[10] = { 0x1f, 0x8b, 0x08, 0x00, 0, 0, 0, 0, 0x00, 0x03 };
    memcpy(res, hdr, 10);
    memcpy(res + 10, def, def_len);
    uint32_t crc = crc32_buf(in ? in : (const uint8_t *)"", len);
    uint32_t isize = (uint32_t)(len & 0xFFFFFFFFu);
    uint8_t *tail = res + 10 + def_len;
    tail[0] = (uint8_t)(crc);
    tail[1] = (uint8_t)(crc >> 8);
    tail[2] = (uint8_t)(crc >> 16);
    tail[3] = (uint8_t)(crc >> 24);
    tail[4] = (uint8_t)(isize);
    tail[5] = (uint8_t)(isize >> 8);
    tail[6] = (uint8_t)(isize >> 16);
    tail[7] = (uint8_t)(isize >> 24);
    free(def);
    *out = res;
    *out_len = total;
    return 0;
}

int gzip_decompress(const uint8_t *in, size_t in_len, uint8_t **out, size_t *out_len,
                    size_t max_out, char *name_out, size_t name_cap,
                    char *err, size_t errcap) {
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (name_out && name_cap) name_out[0] = '\0';
    if (!in || !out || !out_len) {
        seterr(err, errcap, "invalid gzip arguments");
        return -1;
    }
    uint8_t *acc = NULL;
    size_t acc_len = 0, acc_cap = 0;
    size_t pos = 0;
    int members = 0;

    while (pos + 10 <= in_len && in[pos] == 0x1f && in[pos + 1] == 0x8b) {
        if (in[pos + 2] != 8) {
            seterr(err, errcap, "unsupported gzip compression method");
            goto fail;
        }
        uint8_t flg = in[pos + 3];
        if (flg & 0xE0) {
            seterr(err, errcap, "gzip header has reserved flags set");
            goto fail;
        }
        size_t hp = pos + 10;
        if (flg & 0x04) { /* FEXTRA */
            if (hp + 2 > in_len) { seterr(err, errcap, "truncated gzip extra field"); goto fail; }
            size_t xlen = (size_t)in[hp] | ((size_t)in[hp + 1] << 8);
            hp += 2;
            if (hp + xlen > in_len) { seterr(err, errcap, "truncated gzip extra field"); goto fail; }
            hp += xlen;
        }
        if (flg & 0x08) { /* FNAME */
            size_t start = hp;
            while (hp < in_len && in[hp] != 0) hp++;
            if (hp >= in_len) { seterr(err, errcap, "unterminated gzip file name"); goto fail; }
            if (members == 0 && name_out && name_cap > 1) {
                size_t n = hp - start;
                size_t cut = 0;
                for (size_t k = 0; k < n; k++)
                    if (in[start + k] == '/' || in[start + k] == '\\') cut = k + 1;
                n -= cut;
                if (n >= name_cap) n = name_cap - 1;
                memcpy(name_out, in + start + cut, n);
                name_out[n] = '\0';
            }
            hp++; /* NUL */
        }
        if (flg & 0x10) { /* FCOMMENT */
            while (hp < in_len && in[hp] != 0) hp++;
            if (hp >= in_len) { seterr(err, errcap, "unterminated gzip comment"); goto fail; }
            hp++;
        }
        if (flg & 0x02) { /* FHCRC */
            if (hp + 2 > in_len) { seterr(err, errcap, "truncated gzip header CRC"); goto fail; }
            hp += 2;
        }
        if (hp > in_len) { seterr(err, errcap, "truncated gzip header"); goto fail; }

        uint8_t *member = NULL;
        size_t member_len = 0, used = 0;
        if (inflate_raw(in + hp, in_len - hp, &used, &member, &member_len, max_out, err, errcap) != 0)
            goto fail;
        size_t trailer = hp + used;
        if (trailer + 8 > in_len) {
            free(member);
            seterr(err, errcap, "truncated gzip trailer");
            goto fail;
        }
        uint32_t want_crc = (uint32_t)in[trailer] | ((uint32_t)in[trailer + 1] << 8) |
                            ((uint32_t)in[trailer + 2] << 16) | ((uint32_t)in[trailer + 3] << 24);
        uint32_t want_size = (uint32_t)in[trailer + 4] | ((uint32_t)in[trailer + 5] << 8) |
                             ((uint32_t)in[trailer + 6] << 16) | ((uint32_t)in[trailer + 7] << 24);
        uint32_t got_crc = crc32_buf(member, member_len);
        if (got_crc != want_crc || (uint32_t)(member_len & 0xFFFFFFFFu) != want_size) {
            free(member);
            seterr(err, errcap, "gzip CRC or size check failed");
            goto fail;
        }
        if (member_len > max_out || acc_len + member_len > max_out) {
            free(member);
            seterr(err, errcap, "decompressed gzip data exceeds the allowed size");
            goto fail;
        }
        if (acc_len + member_len > acc_cap) {
            size_t cap = acc_cap ? acc_cap : 65536;
            while (cap < acc_len + member_len) {
                if (cap > SIZE_MAX / 2) { cap = acc_len + member_len; break; }
                cap *= 2;
            }
            uint8_t *p = (uint8_t *)realloc(acc, cap);
            if (!p) {
                free(member);
                seterr(err, errcap, "out of memory while decompressing");
                goto fail;
            }
            acc = p;
            acc_cap = cap;
        }
        if (member_len) memcpy(acc + acc_len, member, member_len);
        acc_len += member_len;
        free(member);
        members++;
        pos = trailer + 8;
        if (pos < in_len && !(in[pos] == 0x1f && pos + 1 < in_len && in[pos + 1] == 0x8b))
            break; /* ignore trailing non-gzip data */
    }
    if (members == 0) {
        seterr(err, errcap, "not a gzip stream");
        goto fail;
    }
    if (!acc) {
        acc = (uint8_t *)malloc(1);
        if (!acc) {
            seterr(err, errcap, "out of memory");
            return -1;
        }
    }
    *out = acc;
    *out_len = acc_len;
    return 0;

fail:
    free(acc);
    return -1;
}
