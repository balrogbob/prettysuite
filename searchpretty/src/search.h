/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* search.h - from-scratch content search engine: text/glob/regex, filters, results. */
#ifndef SEARCH_H
#define SEARCH_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define SE_PATH_MAX 2048
#ifndef SE_MAX_FILE_SIZE
#define SE_MAX_FILE_SIZE (2u * 1024u * 1024u)
#endif
#ifndef SE_MAX_FILES
#define SE_MAX_FILES 5000
#endif
#ifndef SE_MAX_RESULTS
#define SE_MAX_RESULTS 500
#endif
#define SE_MAX_DEPTH 32
#define SE_MAX_QUERY 256
#define SE_MAX_FILTER 256
#define SE_MAX_LINE 8192
#define SE_MAX_PATTERNS 16
#ifndef SE_SEARCH_TIME_MS
#define SE_SEARCH_TIME_MS 1500.0
#endif

enum { SE_MODE_TEXT = 0, SE_MODE_GLOB = 1, SE_MODE_REGEX = 2 };
enum { SE_DATE_NONE = 0, SE_DATE_AGE = 1, SE_DATE_AFTER = 2, SE_DATE_BEFORE = 3 };

typedef struct {
    char query[SE_MAX_QUERY];
    int mode;
    int case_sensitive;
    char file_glob[SE_MAX_FILTER];
    int has_min_size, has_max_size;
    unsigned long long min_size, max_size;
    int date_kind;
    long long age_seconds;
    int year, month, day;
} SeOptions;

typedef struct {
    char *rel;
    char *path;
    int line;                 /* 1-based line number */
    int match_off;            /* byte offset of match in the raw line */
    int match_len;
    char *snippet;            /* display excerpt around the match */
    int snippet_len;
    int snip_cut_pre;
    int snip_cut_post;
    int snip_match_start;     /* match offset within snippet */
    int snip_match_len;
} SeHit;

typedef struct {
    SeHit *hits;
    int count, cap;
    int files_matched;
    int files_checked;        /* files passing name/size/date filters that were examined */
    int files_scanned;        /* text files read and scanned */
    int files_binary;
    int files_too_large;
    int files_error;
    int files_visited;
    int symlinks_skipped;
    int truncated;            /* files/results/time/depth limits reached */
    char error[256];
} SeResults;

/* Glob compilation/match. */
enum { SG_STAR = 1, SG_ANY, SG_CHAR, SG_CLASS };
typedef struct {
    uint8_t kind;
    uint8_t ch;
    uint8_t cls[32];
} SeGlobTok;
typedef struct {
    SeGlobTok *toks;
    int n, cap;
    int icase;
} SeGlob;

int se_glob_compile(SeGlob *g, const char *pattern, int icase, char *err, size_t errcap);
int se_glob_match_compiled(const SeGlob *g, const char *text, int len);
void se_glob_free(SeGlob *g);
int se_glob_match(const char *pattern, const char *text, int icase);
int se_validate_file_filter(const char *text, int icase, char *err, size_t errcap);

/* Regex (byte-oriented, backtracking VM with step budget). */
typedef struct SeRegex SeRegex;
SeRegex *se_regex_compile(const char *pattern, int icase, char *err, size_t errcap);
void se_regex_free(SeRegex *re);
int se_regex_search(const SeRegex *re, const char *text, int len,
                    int *match_start, int *match_len);
#define SE_REGEX_MAX_GROUPS 16
int se_regex_search_groups(const SeRegex *re, const char *text, int len,
                           int *match_start, int *match_len,
                           int *caps, int capslots);
int se_regex_group_count(const SeRegex *re);

/* Helpers. */
int se_parse_size_range(const char *text, int *has_min, unsigned long long *min,
                        int *has_max, unsigned long long *max, char *err, size_t errcap);
int se_parse_date_filter(const char *text, SeOptions *opt, char *err, size_t errcap);
void se_clear_filters(SeOptions *opt);
int se_display_snippet(const char *raw, int raw_len, int focus_off, int focus_len,
                       int max_disp, char **out, int *out_len, int *out_match_start,
                       int *out_match_len, int *cut_pre, int *cut_post);

/* Search a folder tree. Returns 0 (even when truncated or no matches), -1 on error. */
int se_search(const char *root, const SeOptions *opt, SeResults *res,
              char *err, size_t errcap);
void se_results_clear(SeResults *res);

#endif /* SEARCH_H */
