/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* log.h - logpretty tailing log store, severity/timestamp classification and
 * incremental follow. */
#ifndef LOG_LOG_H
#define LOG_LOG_H

#include "pc.h"

#include <stddef.h>

#define LOG_DEFAULT_TAIL 500
#define LOG_MAX_LINES 50000
#define LOG_MAX_BYTES (16u * 1024u * 1024u)
#define LOG_READ_CAP (32u * 1024u * 1024u)
#define LOG_TAIL_WINDOW (4u * 1024u * 1024u)
#define LOG_MAX_LINE 4096

enum { LOG_CLASS_DEBUG = 0, LOG_CLASS_INFO = 1, LOG_CLASS_WARN = 2, LOG_CLASS_ERROR = 3 };
enum {
    LOG_MASK_DEBUG = 1u << LOG_CLASS_DEBUG,
    LOG_MASK_INFO = 1u << LOG_CLASS_INFO,
    LOG_MASK_WARN = 1u << LOG_CLASS_WARN,
    LOG_MASK_ERROR = 1u << LOG_CLASS_ERROR,
    LOG_MASK_ALL = LOG_MASK_DEBUG | LOG_MASK_INFO | LOG_MASK_WARN | LOG_MASK_ERROR
};

typedef struct LogStore {
    char **lines;
    int n, cap;
    size_t total_bytes;
    PcBuf partial;       /* bytes after the last newline (pending line) */
    int partial_trunc;   /* pending line exceeded LOG_MAX_LINE */
    long long offset;    /* bytes of the file consumed so far */
    int tail_lines;      /* initial tail limit unless load_all */
    int load_all;
} LogStore;

void log_store_init(LogStore *st, int tail_lines, int load_all);
void log_store_free(LogStore *st);
void log_store_clear(LogStore *st);
/* Load the file initially: --all reads everything up to LOG_READ_CAP;
 * otherwise read the tail window and keep the last tail_lines lines. */
int log_store_load(LogStore *st, const char *path, char *err, size_t errcap);
/* Read newly appended bytes from the last offset. changed=1 when new lines
 * were added; rotated=1 when the file shrank and was reloaded. */
int log_store_follow(LogStore *st, const char *path, int *changed, int *rotated,
                     char *err, size_t errcap);

int log_line_severity(const char *line);
const char *log_class_name(int cls);
size_t log_line_timestamp_len(const char *line);
int log_line_matches(const char *line, unsigned mask, const char *query);

#endif /* LOG_LOG_H */
