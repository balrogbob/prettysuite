/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* deck.h - slidepretty deck engine: Markdown slides separated by --- lines,
 * slide insert/delete/move, title extraction and standalone presentation
 * HTML export (Markdown fragments come from docpretty's reusable converter). */
#ifndef SLIDE_DECK_H
#define SLIDE_DECK_H

#include <stddef.h>

#define SLIDE_MAX_SLIDES 500

typedef struct {
    char *src;
    size_t len;
} Slide;

typedef struct {
    Slide *slides;
    int nslides, cslides;
} Deck;

void deck_init(Deck *d);
void deck_free(Deck *d);
/* Replace the whole deck from Markdown-slide source. Lines containing only
 * "---" (ignoring spaces/tabs and a trailing CR) separate slides; an empty
 * input (or separator-only input) yields empty slides. Returns 0/-1 (OOM or
 * more than SLIDE_MAX_SLIDES). */
int deck_split(Deck *d, const char *text, size_t len);
/* Serialize to Markdown-slide source: slides joined by a line "---", with a
 * newline before each separator and after a non-empty slide lacking one.
 * Returned buffer is malloc'd; caller frees. */
int deck_join(const Deck *d, char **out, size_t *out_len);
int deck_set_slide(Deck *d, int idx, const char *src, size_t len);
/* Insert after index (clamped); returns the new slide index or -1. */
int deck_add_slide(Deck *d, int after, const char *src, size_t len);
/* Refuse to delete the only slide (returns -1). */
int deck_delete_slide(Deck *d, int idx);
/* Swap with the neighbour in direction dir (-1/1); returns the new index
 * (unchanged when already at the boundary). */
int deck_move_slide(Deck *d, int idx, int dir);
/* First non-empty line, stripped of heading/list/quote markers; falls back to
 * "Slide N". Always NUL-terminates when cap > 0. */
void deck_slide_title(const Deck *d, int idx, char *out, size_t cap);
/* Build a complete HTML presentation: one 16:9 section per slide with
 * docpretty Markdown fragments, keyboard/button navigation and fullscreen. */
int deck_export_html(const Deck *d, const char *title_hint, char **out,
                     size_t *out_len, char *err, size_t errcap);

/* Export the deck as a PowerPoint .pptx (PresentationML) package: 16:9 slides
 * with a title/content text box, formatted text, native picture shapes for
 * decodable local images (embedded PNG media, alt text) and pipe-text rows
 * for tables. Caller frees *out. */
int deck_export_pptx(const Deck *d, const char *title_hint, unsigned char **out,
                     size_t *out_len, char *err, size_t errcap);
/* Extended export: resolves local image references relative to base_dir and
 * embeds decodable raster images as PNG media parts with picture shapes and
 * per-slide image relationships. Unresolvable images remain alt placeholders. */
int deck_export_pptx_ex(const Deck *d, const char *title_hint, const char *base_dir,
                        unsigned char **out, size_t *out_len, char *err, size_t errcap);

/* Import a PowerPoint .pptx package (ZIP + PresentationML XML) back into a
 * Markdown-slide deck: each slide becomes "# Title" plus recovered text
 * blocks (paragraphs, emphasis runs, bullet/task/ordered lists, quotes, code
 * blocks, pipe tables restored from consecutive pipe-separated rows, embedded
 * pictures extracted as normalized PNG assets beside the input and linked as
 * Markdown images; unsupported/unreadable pictures remain alt placeholders).
 * Replaces *d only on success; returns 0 / -1. */
int deck_import_pptx(const char *path, Deck *d, char *err, size_t errcap);

#endif /* SLIDE_DECK_H */
