/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pc.h - small non-UI helpers shared by prettysuite apps: growable buffers,
 * path and file helpers, formatting and UTF-8 utilities. Pure C11, libc only.
 */
#ifndef PRETTYS_CORE_H
#define PRETTYS_CORE_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* ------------------------------------------------------------------ */
/* Growable byte buffer / owned strings                                */
/* ------------------------------------------------------------------ */

typedef struct {
    char *s;
    size_t len, cap;
} PcBuf;

void pc_buf_init(PcBuf *b);
void pc_buf_free(PcBuf *b);
void pc_buf_clear(PcBuf *b);
int pc_buf_reserve(PcBuf *b, size_t extra);
int pc_buf_append(PcBuf *b, const char *data, size_t len);
int pc_buf_appendc(PcBuf *b, char ch);
int pc_buf_appendf(PcBuf *b, const char *fmt, ...);
const char *pc_buf_cstr(PcBuf *b);
char *pc_buf_take(PcBuf *b, size_t *out_len);

char *pc_strdup(const char *s);
char *pc_strndup(const char *s, size_t n);
int pc_ci_eq(const char *a, const char *b);
int pc_ci_ends_with(const char *s, const char *suffix);
int pc_starts_with(const char *s, const char *prefix);
int pc_ci_contains(const char *hay, const char *needle);
void pc_str_lower(char *s);
void pc_str_upper(char *s);

/* ------------------------------------------------------------------ */
/* Paths                                                               */
/* ------------------------------------------------------------------ */

const char *pc_basename(const char *path);
void pc_dirname(const char *path, char *out, size_t cap);
int pc_path_is_abs(const char *path);
int pc_path_join(char *out, size_t cap, const char *dir, const char *name);
void pc_path_slashes(char *path);
int pc_path_abs(const char *path, char *out, size_t cap);
int pc_path_is_root(const char *path);
const char *pc_home_dir(void);
const char *pc_config_dir(void);
const char *pc_data_dir(void);

/* ------------------------------------------------------------------ */
/* Files and directories                                               */
/* ------------------------------------------------------------------ */

int pc_file_exists(const char *path);
int pc_dir_exists(const char *path);
int pc_is_file(const char *path);
int pc_is_dir(const char *path);
long pc_file_size(const char *path);
long long pc_file_mtime(const char *path);
int pc_mkdir_p(const char *path);
int pc_remove_file(const char *path);
int pc_rename_file(const char *from, const char *to);

/* ------------------------------------------------------------------ */
/* Shared per-app recents and settings                                 */
/* ------------------------------------------------------------------ */

#define PC_RECENT_MAX 32
#define PC_SETTINGS_MAX 128

/* Recents live in <pc_data_dir()>/<app>/recent.txt, newest first, one
 * percent-escaped path per line. Load never modifies the list on failure. */
typedef struct {
    char *paths[PC_RECENT_MAX];
    int count;
} PcRecentList;

void pc_recent_init(PcRecentList *list);
void pc_recent_free(PcRecentList *list);
int pc_recent_load(PcRecentList *list, const char *app, char *err, size_t errcap);
int pc_recent_save(const PcRecentList *list, const char *app, char *err, size_t errcap);
int pc_recent_add(PcRecentList *list, const char *app, const char *path, char *err, size_t errcap);
int pc_recent_remove(PcRecentList *list, const char *app, const char *path, char *err, size_t errcap);
int pc_recent_clear(PcRecentList *list, const char *app, char *err, size_t errcap);

/* Settings live in <pc_config_dir()>/<app>/settings.conf as percent-encoded
 * key=value lines. Keys match [A-Za-z0-9_.-]+; values may be arbitrary text
 * without embedded NUL. set updates memory only; call save to persist. */
typedef struct {
    char *keys[PC_SETTINGS_MAX];
    char *values[PC_SETTINGS_MAX];
    int count;
} PcSettings;

void pc_settings_init(PcSettings *settings);
void pc_settings_free(PcSettings *settings);
int pc_settings_load(PcSettings *settings, const char *app, char *err, size_t errcap);
int pc_settings_save(const PcSettings *settings, const char *app, char *err, size_t errcap);
int pc_settings_set(PcSettings *settings, const char *key, const char *value);
const char *pc_settings_get(const PcSettings *settings, const char *key);

/* Read a whole file (cap in bytes; 0 means a sensible 256 MB limit).  Returns
 * a NUL-terminated malloc'd buffer and sets *out_len to the byte length, or
 * NULL and fills err. */
unsigned char *pc_read_file(const char *path, size_t max_bytes, size_t *out_len,
                            char *err, size_t errcap);
char *pc_read_text(const char *path, size_t max_bytes, size_t *out_len,
                   char *err, size_t errcap);
/* Write files.  Atomic uses a sibling temporary and rename. */
int pc_write_file(const char *path, const void *data, size_t len, char *err, size_t errcap);
int pc_write_file_atomic(const char *path, const void *data, size_t len, char *err, size_t errcap);

/* ------------------------------------------------------------------ */
/* Formatting and small parsing                                        */
/* ------------------------------------------------------------------ */

void pc_format_size(uint64_t bytes, char *out, size_t cap);       /* 1.4 MB, 12 B */
void pc_format_count(uint64_t n, char *out, size_t cap);          /* 1,234,567 */
void pc_format_time(time_t t, char *out, size_t cap);             /* 2026-12-20 06:48 */
void pc_format_duration(double seconds, char *out, size_t cap);   /* 12 ms, 1.4 s */
double pc_now_ms(void);
int pc_parse_i64(const char *s, long long *out);
int pc_parse_double(const char *s, double *out);

/* ------------------------------------------------------------------ */
/* UTF-8                                                               */
/* ------------------------------------------------------------------ */

uint32_t pc_utf8_decode(const char *s, size_t len, int *consumed);
int pc_utf8_encode(uint32_t cp, char out[4]);
int pc_utf8_chars(const char *s, size_t len);
size_t pc_utf8_truncate(const char *s, size_t len, size_t max_bytes);

#endif /* PRETTYS_CORE_H */
