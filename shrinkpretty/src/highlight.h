/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* highlight.h - line-oriented syntax highlighting for editpretty. */
#ifndef EDITPRETTY_HIGHLIGHT_H
#define EDITPRETTY_HIGHLIGHT_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    LANG_TEXT = 0,
    LANG_C,
    LANG_CPP,
    LANG_PYTHON,
    LANG_JS,
    LANG_TS,
    LANG_RUST,
    LANG_GO,
    LANG_JAVA,
    LANG_CSHARP,
    LANG_SHELL,
    LANG_JSON,
    LANG_HTML,
    LANG_CSS,
    LANG_MARKDOWN,
    LANG_YAML,
    LANG_SQL,
    LANG_COUNT
} LangKind;

typedef enum {
    HC_TEXT = 0,
    HC_COMMENT,
    HC_KEYWORD,
    HC_STRING,
    HC_NUMBER,
    HC_FUNC,
    HC_TYPE,
    HC_PUNCT,
    HC_TAG,
    HC_CONST,
    HC_COLOR_COUNT
} HlColor;

typedef struct {
    int start;       /* byte offset in the line */
    int len;         /* byte length */
    uint8_t color;   /* HlColor */
} HlSpan;

/* Highlight one line (without its newline). out may be NULL when only the
 * multi-line state needs to be advanced. Returns the number of spans written.
 * *state must be 0 at the start of a file and carried from line to line. */
int hl_line(LangKind lang, const char *line, int len, int *state,
            HlSpan *out, int max_out);

/* Choose a language from a file path / file name extension. */
LangKind lang_from_path(const char *path);
/* Choose a language from a fenced-code info string such as "c" or "python". */
LangKind lang_from_name(const char *name);
/* Human readable language label ("C", "Python", "Plain Text", ...). */
const char *lang_display_name(LangKind lang);

#endif /* EDITPRETTY_HIGHLIGHT_H */
