/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb.h - common declarations for prettybox, the pure-C multi-call CLI. */
#ifndef PB_H
#define PB_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>
#include <time.h>

typedef int (*PbAppletFn)(int argc, char **argv, const char *name);

typedef struct {
    const char *name;
    PbAppletFn fn;
    const char *usage;
    const char *summary;
} PbApplet;

extern const char *pb_prog;
extern const char *pb_name;

void pb_err(const char *fmt, ...);
void pb_warn(const char *fmt, ...);
void *pb_xmalloc(size_t n);
void *pb_xrealloc(void *p, size_t n);
char *pb_xstrdup(const char *s);
char *pb_xstrndup(const char *s, size_t n);

/* Read up to limit bytes (limit==0: all) from fp into a malloc'd NUL-terminated
 * buffer. Returns NULL on read error/OOM (errno set); *out_len set on success. */
char *pb_read_limit(FILE *fp, size_t limit, size_t *out_len);
int pb_write_all(FILE *fp, const void *data, size_t len);
int pb_copy_stream(FILE *in, FILE *out);
int pb_open_input(const char *path, FILE **out, int *is_stdin);
void pb_close_input(FILE *fp, int is_stdin);

int pb_parse_ll(const char *s, long long *out);
int pb_parse_ull(const char *s, unsigned long long *out);
int pb_parse_dbl(const char *s, double *out);
int pb_parse_size(const char *s, long long *out); /* optional K/M/G/T suffix (1024 powers) */
int pb_ci_eq(const char *a, const char *b);
int pb_ci_prefix(const char *s, const char *prefix);
int pb_suffix(const char *s, const char *suffix);
char *pb_base_name(const char *path); /* malloc'd, strips dirs and trailing slashes */
const char *pb_skip_ws(const char *s);
int pb_swrite(FILE *fp, const char *s);
int pb_out_error(void);

/* Text/string applets */
int pb_echo(int argc, char **argv, const char *name);
int pb_printf(int argc, char **argv, const char *name);
int pb_true(int argc, char **argv, const char *name);
int pb_false(int argc, char **argv, const char *name);
int pb_yes(int argc, char **argv, const char *name);
int pb_seq(int argc, char **argv, const char *name);
int pb_sleep(int argc, char **argv, const char *name);
int pb_tee(int argc, char **argv, const char *name);
int pb_cat(int argc, char **argv, const char *name);
int pb_wc(int argc, char **argv, const char *name);
int pb_head(int argc, char **argv, const char *name);
int pb_tail(int argc, char **argv, const char *name);
int pb_cut(int argc, char **argv, const char *name);
int pb_tr(int argc, char **argv, const char *name);
int pb_sort(int argc, char **argv, const char *name);
int pb_uniq(int argc, char **argv, const char *name);
int pb_paste(int argc, char **argv, const char *name);

/* v2 search/scripting applets */
int pb_grep(int argc, char **argv, const char *name);
int pb_find(int argc, char **argv, const char *name);
int pb_xargs(int argc, char **argv, const char *name);
int pb_cmp(int argc, char **argv, const char *name);
int pb_diff(int argc, char **argv, const char *name);
int pb_stat(int argc, char **argv, const char *name);
int pb_du(int argc, char **argv, const char *name);
int pb_gzip(int argc, char **argv, const char *name);
int pb_tar(int argc, char **argv, const char *name);
int pb_zip(int argc, char **argv, const char *name);
int pb_unzip(int argc, char **argv, const char *name);
int pb_ls(int argc, char **argv, const char *name);
int pb_touch(int argc, char **argv, const char *name);
int pb_sed(int argc, char **argv, const char *name);
int pb_df(int argc, char **argv, const char *name);
int pb_awk(int argc, char **argv, const char *name);

/* System/applets */
int pb_env(int argc, char **argv, const char *name);
int pb_printenv(int argc, char **argv, const char *name);
int pb_mktemp(int argc, char **argv, const char *name);
int pb_uname(int argc, char **argv, const char *name);
int pb_id(int argc, char **argv, const char *name);
int pb_whoami(int argc, char **argv, const char *name);
int pb_date(int argc, char **argv, const char *name);
int pb_neobalrog(int argc, char **argv, const char *name);

/* Filesystem/expression applets */
int pb_test(int argc, char **argv, const char *name);
int pb_expr(int argc, char **argv, const char *name);
int pb_basename(int argc, char **argv, const char *name);
int pb_dirname(int argc, char **argv, const char *name);
int pb_realpath(int argc, char **argv, const char *name);
int pb_readlink(int argc, char **argv, const char *name);
int pb_pwd(int argc, char **argv, const char *name);
int pb_chmod(int argc, char **argv, const char *name);
int pb_chown(int argc, char **argv, const char *name);
int pb_mkdir(int argc, char **argv, const char *name);
int pb_rm(int argc, char **argv, const char *name);
int pb_cp(int argc, char **argv, const char *name);
int pb_mv(int argc, char **argv, const char *name);
int pb_ln(int argc, char **argv, const char *name);

/* Relational/encoding/dump applets */
int pb_join(int argc, char **argv, const char *name);
int pb_comm(int argc, char **argv, const char *name);
int pb_base64(int argc, char **argv, const char *name);
int pb_base32(int argc, char **argv, const char *name);
int pb_md5sum(int argc, char **argv, const char *name);
int pb_sha1sum(int argc, char **argv, const char *name);
int pb_sha256sum(int argc, char **argv, const char *name);
int pb_sha512sum(int argc, char **argv, const char *name);
int pb_od(int argc, char **argv, const char *name);
int pb_hexdump(int argc, char **argv, const char *name);
int pb_xxd(int argc, char **argv, const char *name);

/* shared hash helpers (hash.c) */
void pb_hash_md5(const unsigned char *data, size_t len, unsigned char out[16]);
void pb_hash_sha1(const unsigned char *data, size_t len, unsigned char out[20]);
void pb_hash_sha256(const unsigned char *data, size_t len, unsigned char out[32]);
void pb_hash_sha512(const unsigned char *data, size_t len, unsigned char out[64]);
void pb_hex_encode(const unsigned char *data, size_t len, char *out, int upper);

/* chmod mode parser shared by chmod/mkdir/install (fs.c) */
int pb_parse_mode(const char *spec, mode_t current, int is_dir, mode_t *out);
/* Canonical path resolution shared by realpath/readlink/cp/mv:
 * mode 0 = last component may be missing, 1 = all must exist, 2 = allow missing;
 * strip_links = lexical normalization without following symlinks. */
int pb_canonicalize_path(const char *in, int mode, int strip_links, char *out,
                         size_t cap, int *err_out);

#endif /* PB_H */
