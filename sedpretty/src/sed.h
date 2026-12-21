/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* sed.h - sedpretty engine: regex/literal line replacement, line-ending
 * conversion and basename rename targets. */
#ifndef SED_SED_H
#define SED_SED_H

#include <stddef.h>

#define SED_MAX_FILE (16u * 1024u * 1024u)
#define SED_MAX_FILES 256
#define SED_MAX_PATTERN 512
#define SED_MAX_REPLACEMENT 512

enum { SED_MODE_REPLACE = 0, SED_MODE_RENAME = 1 };
enum { SED_EOL_KEEP = 0, SED_EOL_LF = 1, SED_EOL_CRLF = 2 };

typedef struct {
    int mode;
    int regex;          /* 1 = regex engine, 0 = literal substring */
    int ignore_case;
    int replace_all;    /* all occurrences on a line vs first only */
    int eol;            /* line-ending normalization on replace */
    char pattern[SED_MAX_PATTERN];
    char replacement[SED_MAX_REPLACEMENT];
} SedOptions;

typedef struct {
    char *out;
    size_t out_len;
    int matches;
    int lines_changed;
    int changed;        /* output bytes differ from input (incl. EOL only) */
} SedResult;

void sed_options_default(SedOptions *opt);
const char *sed_eol_name(int eol);
int sed_eol_from_name(const char *name);
int sed_validate_options(const SedOptions *opt, char *err, size_t errcap);
int sed_transform_text(const char *in, size_t in_len, const SedOptions *opt,
                       SedResult *res, char *err, size_t errcap);
void sed_result_free(SedResult *res);
int sed_rename_target(const char *path, const SedOptions *opt, char *newpath,
                      size_t cap, int *changed, char *err, size_t errcap);

#endif /* SED_SED_H */
