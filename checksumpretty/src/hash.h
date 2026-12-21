/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* hash.h - from-scratch streaming MD5, SHA-1, SHA-256 and SHA-512 for checksumpretty. */
#ifndef CHK_HASH_H
#define CHK_HASH_H

#include <stddef.h>
#include <stdint.h>

enum { CHK_MD5 = 0, CHK_SHA1 = 1, CHK_SHA256 = 2, CHK_SHA512 = 3 };

typedef struct ChkHash {
    int algo;
    uint64_t state[64]; /* large enough and aligned for all four contexts */
} ChkHash;

int chk_digest_hex_len(int algo);
const char *chk_algo_name(int algo);   /* "MD5", "SHA-1", "SHA-256", "SHA-512" */
const char *chk_algo_id(int algo);     /* "md5", "sha1", "sha256", "sha512" */
int chk_algo_from_name(const char *s);
int chk_algo_from_hex_len(size_t hex_len);

void chk_hash_init(ChkHash *h, int algo);
void chk_hash_update(ChkHash *h, const void *data, size_t len);
int chk_hash_final(ChkHash *h, char hex[129]); /* lowercase hex, NUL-terminated */

int chk_hash_file(const char *path, int algo, char hex[129], uint64_t *out_size,
                  int64_t *out_mtime, char *err, size_t errcap);
int chk_is_hex(const char *s);
void chk_hex_lower(char *s);

#endif /* CHK_HASH_H */
