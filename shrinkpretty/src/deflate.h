/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* deflate.h - from-scratch CRC-32, DEFLATE and gzip for shrinkpretty.
 *
 * No zlib or other compression library is linked: the inflater, a small
 * fixed-Huffman LZ77 deflater and the gzip wrapper are implemented here.
 */
#ifndef SHRINKPRETTY_DEFLATE_H
#define SHRINKPRETTY_DEFLATE_H

#include <stddef.h>
#include <stdint.h>

/* Running CRC-32 (IEEE 802.3 / zlib polynomial) over data. Start with 0. */
uint32_t crc32_update(uint32_t crc, const void *data, size_t len);
uint32_t crc32_buf(const void *data, size_t len);

/* Inflate a raw DEFLATE stream (RFC 1951). On success returns 0, stores a
 * malloc'd output buffer and length, and stores in *consumed the number of
 * input bytes belonging to the stream (rounded up to the byte containing the
 * final bit; useful for locating a gzip trailer). max_out bounds the
 * decompressed size. On failure returns -1 and fills err (if non-NULL). */
int inflate_raw(const uint8_t *in, size_t in_len, size_t *consumed,
                uint8_t **out, size_t *out_len, size_t max_out,
                char *err, size_t errcap);

/* Compress bytes into a raw DEFLATE stream (fixed Huffman + LZ77, with a
 * stored-block fallback when that is smaller). Returns 0 on success. */
int deflate_raw(const uint8_t *in, size_t len, uint8_t **out, size_t *out_len);

/* gzip (RFC 1952) wrappers. gzip_decompress handles concatenated members and
 * copies the first stored file name into name_out when available. */
int gzip_compress(const uint8_t *in, size_t len, uint8_t **out, size_t *out_len);
int gzip_decompress(const uint8_t *in, size_t in_len, uint8_t **out, size_t *out_len,
                    size_t max_out, char *name_out, size_t name_cap,
                    char *err, size_t errcap);

#endif /* SHRINKPRETTY_DEFLATE_H */
