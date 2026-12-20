/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* md.h - Markdown parser for mdpretty.
 * Produces a small arena-allocated AST that the layout engine consumes.
 * The parser is self-contained C11 and has no dependencies beyond libc.
 */
#ifndef MDPRETTY_MD_H
#define MDPRETTY_MD_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    MD_BLOCK_DOCUMENT = 0,
    MD_BLOCK_HEADING,
    MD_BLOCK_PARAGRAPH,
    MD_BLOCK_CODE,
    MD_BLOCK_QUOTE,
    MD_BLOCK_LIST,
    MD_BLOCK_LIST_ITEM,
    MD_BLOCK_HR,
    MD_BLOCK_TABLE
} MdBlockKind;

typedef enum {
    MD_IN_TEXT = 0,
    MD_IN_CODE,
    MD_IN_EM,
    MD_IN_STRONG,
    MD_IN_STRIKE,
    MD_IN_LINK,
    MD_IN_IMAGE,
    MD_IN_BREAK
} MdInlineKind;

typedef enum {
    MD_ALIGN_LEFT = 0,
    MD_ALIGN_CENTER,
    MD_ALIGN_RIGHT
} MdAlign;

typedef struct MdInline MdInline;
struct MdInline {
    MdInlineKind kind;
    MdInline *next;
    char *text;          /* TEXT / CODE content; link destination for LINK; unused for others */
    char *url;           /* LINK / IMAGE destination (may be NULL) */
    char *title;         /* LINK / IMAGE optional title (may be NULL) */
    MdInline *children;  /* EM, STRONG, STRIKE, LINK, IMAGE (alt label) */
};

typedef struct {
    MdInline *inlines;
    MdAlign align;
} MdTableCell;

typedef struct {
    int ncols;
    int nrows;           /* number of BODY rows (does not include header) */
    MdAlign *align;      /* ncols entries */
    MdTableCell *cells;  /* (nrows + 1) * ncols, row-major; row 0 is the header */
} MdTable;

typedef struct MdBlock MdBlock;
struct MdBlock {
    MdBlockKind kind;
    MdBlock *next;       /* next sibling */
    MdBlock *children;   /* first child (document, quote, list item, list -> items) */

    /* heading / paragraph */
    MdInline *inlines;
    int level;           /* heading level 1..6 */
    char *anchor;        /* unique slug for headings, NULL otherwise */

    /* code block */
    char *text;          /* raw code, lines joined with '\n', no trailing newline */
    char *info;          /* language token (first word of the info string), may be NULL/"" */

    /* list */
    int ordered;         /* 0 bullet, 1 ordered */
    int start;           /* first number of an ordered list (default 1) */
    int tight;           /* 1 when no blank lines between items/blocks */

    /* list item */
    int task;            /* -1 none, 0 unchecked, 1 checked */

    /* table */
    MdTable *table;
};

typedef struct {
    MdBlock *blocks;     /* MD_BLOCK_DOCUMENT root, never NULL on success */
    char *title;         /* front matter "title", or NULL */
    char *author;        /* front matter "author", or NULL */
    char *date;          /* front matter "date", or NULL */
} MdDoc;

/* Parse a UTF-8 Markdown document. Returns NULL only on allocation failure.
 * The input buffer is copied as needed; it does not need to outlive the doc. */
MdDoc *md_parse(const char *src, size_t len);
void md_free(MdDoc *doc);

/* Flatten an inline tree to plain UTF-8 text (formatting removed, code kept
 * literally, images replaced by their alt text, breaks as '\n'). Output is
 * always NUL-terminated when cap > 0. Returns number of bytes written. */
size_t md_plain_text(const MdInline *in, char *out, size_t cap);

/* Count words in body text (not code) for reading time display. */
size_t md_word_count(const MdDoc *doc);

#endif /* MDPRETTY_MD_H */
