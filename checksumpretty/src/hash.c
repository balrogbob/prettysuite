/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* hash.c - from-scratch streaming MD5, SHA-1, SHA-256 and SHA-512.
 * Algorithm cores adapted from the suite's original prettybox hash code. */
#define _GNU_SOURCE
#include "hash.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

typedef struct {
    uint32_t h[4];
    uint64_t bytes;
    unsigned char buf[64];
    size_t n;
} Md5Ctx;

static uint32_t rotl32(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
static uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static uint64_t rotr64(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

static uint32_t load_le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t load_be32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static uint64_t load_be64(const unsigned char *p)
{
    return ((uint64_t)load_be32(p) << 32) | (uint64_t)load_be32(p + 4);
}
static void store_le32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}
static void store_be32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v;
}
static void store_be64(unsigned char *p, uint64_t v)
{
    store_be32(p, (uint32_t)(v >> 32));
    store_be32(p + 4, (uint32_t)v);
}

static const uint32_t md5_k[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu,
    0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
    0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu,
    0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
    0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau,
    0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu,
    0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
    0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu,
    0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
    0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u,
    0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u,
    0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
    0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
    0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u
};
static const int md5_s[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
};

static void md5_transform(Md5Ctx *c, const unsigned char block[64])
{
    uint32_t m[16];
    for (int i = 0; i < 16; i++) m[i] = load_le32(block + i * 4);
    uint32_t a = c->h[0], b = c->h[1], d = c->h[2], e = c->h[3];
    for (int i = 0; i < 64; i++) {
        uint32_t f;
        int g;
        if (i < 16) { f = (b & d) | (~b & e); g = i; }
        else if (i < 32) { f = (e & b) | (~e & d); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ d ^ e; g = (3 * i + 5) & 15; }
        else { f = d ^ (b | ~e); g = (7 * i) & 15; }
        uint32_t tmp = e;
        e = d;
        d = b;
        b = b + rotl32(a + f + md5_k[i] + m[g], md5_s[i]);
        a = tmp;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += d; c->h[3] += e;
}

static void md5_init(Md5Ctx *c)
{
    c->h[0] = 0x67452301u; c->h[1] = 0xefcdab89u;
    c->h[2] = 0x98badcfeu; c->h[3] = 0x10325476u;
    c->bytes = 0; c->n = 0;
}

static void md5_update(Md5Ctx *c, const unsigned char *data, size_t len)
{
    c->bytes += len;
    while (len > 0) {
        size_t take = 64 - c->n;
        if (take > len) take = len;
        memcpy(c->buf + c->n, data, take);
        c->n += take; data += take; len -= take;
        if (c->n == 64) { md5_transform(c, c->buf); c->n = 0; }
    }
}

static void md5_final(Md5Ctx *c, unsigned char out[16])
{
    uint64_t bits = c->bytes * 8u;
    unsigned char pad[64];
    size_t padlen = (c->n < 56) ? (56 - c->n) : (120 - c->n);
    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    md5_update(c, pad, padlen);
    unsigned char lenbuf[8];
    for (int i = 0; i < 8; i++) lenbuf[i] = (unsigned char)(bits >> (8 * i));
    md5_update(c, lenbuf, 8);
    for (int i = 0; i < 4; i++) store_le32(out + i * 4, c->h[i]);
}

/* ------------------------------------------------------------------ */
/* SHA-1                                                               */
/* ------------------------------------------------------------------ */

typedef struct {
    uint32_t h[5];
    uint64_t bytes;
    unsigned char buf[64];
    size_t n;
} Sha1Ctx;

static void sha1_transform(Sha1Ctx *c, const unsigned char block[64])
{
    uint32_t w[80];
    for (int i = 0; i < 16; i++) w[i] = load_be32(block + i * 4);
    for (int i = 16; i < 80; i++) w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = c->h[0], b = c->h[1], d = c->h[2], e = c->h[3], f = c->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t fn, k;
        if (i < 20) { fn = (b & d) | (~b & e); k = 0x5a827999u; }
        else if (i < 40) { fn = b ^ d ^ e; k = 0x6ed9eba1u; }
        else if (i < 60) { fn = (b & d) | (b & e) | (d & e); k = 0x8f1bbcdcu; }
        else { fn = b ^ d ^ e; k = 0xca62c1d6u; }
        uint32_t temp = rotl32(a, 5) + fn + f + k + w[i];
        f = e; e = d; d = rotl32(b, 30); b = a; a = temp;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += d; c->h[3] += e; c->h[4] += f;
}

static void sha1_init(Sha1Ctx *c)
{
    c->h[0] = 0x67452301u; c->h[1] = 0xefcdab89u; c->h[2] = 0x98badcfeu;
    c->h[3] = 0x10325476u; c->h[4] = 0xc3d2e1f0u;
    c->bytes = 0; c->n = 0;
}

static void sha1_update(Sha1Ctx *c, const unsigned char *data, size_t len)
{
    c->bytes += len;
    while (len > 0) {
        size_t take = 64 - c->n;
        if (take > len) take = len;
        memcpy(c->buf + c->n, data, take);
        c->n += take; data += take; len -= take;
        if (c->n == 64) { sha1_transform(c, c->buf); c->n = 0; }
    }
}

static void sha1_final(Sha1Ctx *c, unsigned char out[20])
{
    uint64_t bits = c->bytes * 8u;
    unsigned char pad[64];
    size_t padlen = (c->n < 56) ? (56 - c->n) : (120 - c->n);
    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    sha1_update(c, pad, padlen);
    unsigned char lenbuf[8];
    store_be64(lenbuf, bits);
    sha1_update(c, lenbuf, 8);
    for (int i = 0; i < 5; i++) store_be32(out + i * 4, c->h[i]);
}

/* ------------------------------------------------------------------ */
/* SHA-256                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    uint32_t h[8];
    uint64_t bytes;
    unsigned char buf[64];
    size_t n;
} Sha256Ctx;

static const uint32_t sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static const uint32_t sha256_h0[8] = {
    0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
};

static void sha256_transform(Sha256Ctx *c, const unsigned char block[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = load_be32(block + i * 4);
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3];
    uint32_t e = c->h[4], f = c->h[5], g = c->h[6], h = c->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + sha256_k[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
    c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

static void sha256_init(Sha256Ctx *c)
{
    memcpy(c->h, sha256_h0, sizeof(c->h));
    c->bytes = 0; c->n = 0;
}

static void sha256_update(Sha256Ctx *c, const unsigned char *data, size_t len)
{
    c->bytes += len;
    while (len > 0) {
        size_t take = 64 - c->n;
        if (take > len) take = len;
        memcpy(c->buf + c->n, data, take);
        c->n += take; data += take; len -= take;
        if (c->n == 64) { sha256_transform(c, c->buf); c->n = 0; }
    }
}

static void sha256_final(Sha256Ctx *c, unsigned char out[32])
{
    uint64_t bits = c->bytes * 8u;
    unsigned char pad[64];
    size_t padlen = (c->n < 56) ? (56 - c->n) : (120 - c->n);
    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    sha256_update(c, pad, padlen);
    unsigned char lenbuf[8];
    store_be64(lenbuf, bits);
    sha256_update(c, lenbuf, 8);
    for (int i = 0; i < 8; i++) store_be32(out + i * 4, c->h[i]);
}

/* ------------------------------------------------------------------ */
/* SHA-512                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    uint64_t h[8];
    uint64_t bytes;
    unsigned char buf[128];
    size_t n;
} Sha512Ctx;

static const uint64_t sha512_k[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL,
    0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL,
    0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL,
    0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL,
    0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL,
    0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL,
    0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL,
    0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL,
    0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL,
    0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL,
    0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL,
    0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL,
    0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL,
    0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL,
    0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL,
    0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL,
    0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL,
    0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL,
    0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL,
    0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL,
    0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL
};

static const uint64_t sha512_h0[8] = {
    0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL,
    0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
    0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL,
    0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL
};

static void sha512_transform(Sha512Ctx *c, const unsigned char block[128])
{
    uint64_t w[80];
    for (int i = 0; i < 16; i++) w[i] = load_be64(block + i * 8);
    for (int i = 16; i < 80; i++) {
        uint64_t s0 = rotr64(w[i - 15], 1) ^ rotr64(w[i - 15], 8) ^ (w[i - 15] >> 7);
        uint64_t s1 = rotr64(w[i - 2], 19) ^ rotr64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint64_t a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3];
    uint64_t e = c->h[4], f = c->h[5], g = c->h[6], h = c->h[7];
    for (int i = 0; i < 80; i++) {
        uint64_t S1 = rotr64(e, 14) ^ rotr64(e, 18) ^ rotr64(e, 41);
        uint64_t ch = (e & f) ^ (~e & g);
        uint64_t t1 = h + S1 + ch + sha512_k[i] + w[i];
        uint64_t S0 = rotr64(a, 28) ^ rotr64(a, 34) ^ rotr64(a, 39);
        uint64_t maj = (a & b) ^ (a & cc) ^ (b & cc);
        uint64_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
    c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

static void sha512_init(Sha512Ctx *c)
{
    memcpy(c->h, sha512_h0, sizeof(c->h));
    c->bytes = 0; c->n = 0;
}

static void sha512_update(Sha512Ctx *c, const unsigned char *data, size_t len)
{
    c->bytes += len;
    while (len > 0) {
        size_t take = 128 - c->n;
        if (take > len) take = len;
        memcpy(c->buf + c->n, data, take);
        c->n += take; data += take; len -= take;
        if (c->n == 128) { sha512_transform(c, c->buf); c->n = 0; }
    }
}

static void sha512_final(Sha512Ctx *c, unsigned char out[64])
{
    uint64_t high = c->bytes >> 61;
    uint64_t low = c->bytes << 3;
    unsigned char pad[128];
    size_t padlen = (c->n < 112) ? (112 - c->n) : (240 - c->n);
    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    sha512_update(c, pad, padlen);
    unsigned char lenbuf[16];
    store_be64(lenbuf, high);
    store_be64(lenbuf + 8, low);
    sha512_update(c, lenbuf, 16);
    for (int i = 0; i < 8; i++) store_be64(out + i * 8, c->h[i]);
}
/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

static void hex_from_bytes(const unsigned char *digest, size_t n, char hex[129])
{
    static const char hx[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        hex[i * 2] = hx[digest[i] >> 4];
        hex[i * 2 + 1] = hx[digest[i] & 15];
    }
    hex[n * 2] = '\0';
}

int chk_digest_hex_len(int algo)
{
    switch (algo) {
    case CHK_MD5: return 32;
    case CHK_SHA1: return 40;
    case CHK_SHA256: return 64;
    case CHK_SHA512: return 128;
    default: return 0;
    }
}

const char *chk_algo_name(int algo)
{
    switch (algo) {
    case CHK_MD5: return "MD5";
    case CHK_SHA1: return "SHA-1";
    case CHK_SHA256: return "SHA-256";
    case CHK_SHA512: return "SHA-512";
    default: return "?";
    }
}

const char *chk_algo_id(int algo)
{
    switch (algo) {
    case CHK_MD5: return "md5";
    case CHK_SHA1: return "sha1";
    case CHK_SHA256: return "sha256";
    case CHK_SHA512: return "sha512";
    default: return "?";
    }
}

int chk_algo_from_name(const char *s)
{
    if (!s) return -1;
    if (!strcasecmp(s, "md5")) return CHK_MD5;
    if (!strcasecmp(s, "sha1") || !strcasecmp(s, "sha-1")) return CHK_SHA1;
    if (!strcasecmp(s, "sha256") || !strcasecmp(s, "sha-256")) return CHK_SHA256;
    if (!strcasecmp(s, "sha512") || !strcasecmp(s, "sha-512")) return CHK_SHA512;
    return -1;
}

int chk_algo_from_hex_len(size_t hex_len)
{
    switch (hex_len) {
    case 32: return CHK_MD5;
    case 40: return CHK_SHA1;
    case 64: return CHK_SHA256;
    case 128: return CHK_SHA512;
    default: return -1;
    }
}

int chk_is_hex(const char *s)
{
    if (!s) return 0;
    for (; *s; s++) if (!isxdigit((unsigned char)*s)) return 0;
    return 1;
}

void chk_hex_lower(char *s)
{
    if (!s) return;
    for (; *s; s++) *s = (char)tolower((unsigned char)*s);
}

void chk_hash_init(ChkHash *h, int algo)
{
    if (!h) return;
    h->algo = algo;
    switch (algo) {
    case CHK_MD5: md5_init((Md5Ctx *)h->state); break;
    case CHK_SHA1: sha1_init((Sha1Ctx *)h->state); break;
    case CHK_SHA256: sha256_init((Sha256Ctx *)h->state); break;
    case CHK_SHA512: sha512_init((Sha512Ctx *)h->state); break;
    default: break;
    }
}

void chk_hash_update(ChkHash *h, const void *data, size_t len)
{
    if (!h || !data || len == 0) return;
    switch (h->algo) {
    case CHK_MD5: md5_update((Md5Ctx *)h->state, (const unsigned char *)data, len); break;
    case CHK_SHA1: sha1_update((Sha1Ctx *)h->state, (const unsigned char *)data, len); break;
    case CHK_SHA256: sha256_update((Sha256Ctx *)h->state, (const unsigned char *)data, len); break;
    case CHK_SHA512: sha512_update((Sha512Ctx *)h->state, (const unsigned char *)data, len); break;
    default: break;
    }
}

int chk_hash_final(ChkHash *h, char hex[129])
{
    if (!h || !hex) return -1;
    unsigned char out[64];
    size_t n = 0;
    switch (h->algo) {
    case CHK_MD5: md5_final((Md5Ctx *)h->state, out); n = 16; break;
    case CHK_SHA1: sha1_final((Sha1Ctx *)h->state, out); n = 20; break;
    case CHK_SHA256: sha256_final((Sha256Ctx *)h->state, out); n = 32; break;
    case CHK_SHA512: sha512_final((Sha512Ctx *)h->state, out); n = 64; break;
    default: return -1;
    }
    hex_from_bytes(out, n, hex);
    return 0;
}

int chk_hash_file(const char *path, int algo, char hex[129], uint64_t *out_size,
                  int64_t *out_mtime, char *err, size_t errcap)
{
    if (!path || !hex || algo < CHK_MD5 || algo > CHK_SHA512) return -1;
    struct stat st;
    if (stat(path, &st) != 0) {
        if (err && errcap) snprintf(err, errcap, "%s", strerror(errno));
        return -1;
    }
    if (!S_ISREG(st.st_mode)) {
        if (err && errcap) snprintf(err, errcap, "not a regular file");
        return -1;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        if (err && errcap) snprintf(err, errcap, "%s", strerror(errno));
        return -1;
    }
    ChkHash h;
    chk_hash_init(&h, algo);
    unsigned char buf[65536];
    uint64_t total = 0;
    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), fp);
        if (n > 0) {
            chk_hash_update(&h, buf, n);
            total += (uint64_t)n;
        }
        if (n < sizeof(buf)) {
            if (ferror(fp)) {
                if (err && errcap) snprintf(err, errcap, "read error");
                fclose(fp);
                return -1;
            }
            break;
        }
    }
    fclose(fp);
    if (chk_hash_final(&h, hex) != 0) {
        if (err && errcap) snprintf(err, errcap, "unknown algorithm");
        return -1;
    }
    if (out_size) *out_size = total;
    if (out_mtime) *out_mtime = (int64_t)st.st_mtime;
    return 0;
}