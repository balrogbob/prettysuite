/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* doc.c - docpretty engine: editable UTF-8 text buffer, selection, snapshot
 * undo/redo, saved-state tracking, stats and Markdown-to-HTML export. */
#define _GNU_SOURCE
#include "doc.h"
#include "md.h"
#include "pc.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HAPP(b, lit) pc_buf_append((b), (lit), sizeof(lit) - 1)

static int is_cont(unsigned char c)
{
    return (c & 0xC0u) == 0x80u;
}

static size_t u8_prev(const char *s, size_t pos)
{
    if (!s || pos == 0) return 0;
    pos--;
    int guard = 0;
    while (pos > 0 && is_cont((unsigned char)s[pos]) && guard < 3) { pos--; guard++; }
    return pos;
}

static size_t u8_next(const char *s, size_t len, size_t pos)
{
    if (!s || pos >= len) return len;
    unsigned char c = (unsigned char)s[pos];
    size_t step = 1;
    if ((c & 0xE0u) == 0xC0u) step = 2;
    else if ((c & 0xF0u) == 0xE0u) step = 3;
    else if ((c & 0xF8u) == 0xF0u) step = 4;
    if (pos + step > len) step = 1;
    return pos + step;
}

static size_t clamp_boundary(const char *s, size_t len, size_t pos)
{
    if (!s) return 0;
    if (pos > len) pos = len;
    while (pos > 0 && pos < len && is_cont((unsigned char)s[pos])) pos--;
    return pos;
}

static size_t line_start_at(const char *s, size_t pos)
{
    while (pos > 0 && s[pos - 1] != '\n') pos--;
    return pos;
}

static size_t line_end_at(const char *s, size_t len, size_t pos)
{
    while (pos < len && s[pos] != '\n') pos++;
    return pos;
}

static char *dup_bytes(const char *s, size_t n)
{
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    if (n) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

void doc_init(Doc *d)
{
    if (!d) return;
    memset(d, 0, sizeof(*d));
    d->goal_x = -1;
    d->text = dup_bytes("", 0);
    d->saved = dup_bytes("", 0);
    if (d->text) d->cap = 1;
}

static void snap_free(DocSnap *s)
{
    if (!s) return;
    free(s->text);
    s->text = NULL;
}

static void clear_snaps(DocSnap *arr, int *n)
{
    if (!arr || !n) return;
    for (int i = 0; i < *n; i++) snap_free(&arr[i]);
    *n = 0;
}

void doc_free(Doc *d)
{
    if (!d) return;
    free(d->text);
    free(d->saved);
    clear_snaps(d->undo, &d->nundo);
    free(d->undo);
    clear_snaps(d->redo, &d->nredo);
    free(d->redo);
    memset(d, 0, sizeof(*d));
}

int doc_set_text(Doc *d, const char *text, size_t len, int mark_saved)
{
    if (!d) return -1;
    char *copy = dup_bytes(text ? text : "", len);
    if (!copy) return -1;
    free(d->text);
    d->text = copy;
    d->len = len;
    d->cap = len + 1;
    d->cursor = 0;
    d->anchor = 0;
    d->goal_x = -1;
    d->undo_coalesce = 0;
    clear_snaps(d->undo, &d->nundo);
    d->undo_bytes = 0;
    clear_snaps(d->redo, &d->nredo);
    if (mark_saved) {
        char *sv = dup_bytes(text ? text : "", len);
        if (!sv) return -1;
        free(d->saved);
        d->saved = sv;
        d->saved_len = len;
    }
    return 0;
}

void doc_mark_saved(Doc *d)
{
    if (!d) return;
    char *sv = dup_bytes(d->text ? d->text : "", d->len);
    if (!sv) return;
    free(d->saved);
    d->saved = sv;
    d->saved_len = d->len;
}

int doc_dirty(const Doc *d)
{
    if (!d) return 0;
    if (d->saved_len != d->len) return 1;
    if (d->len == 0) return 0;
    const char *a = d->text ? d->text : "";
    const char *b = d->saved ? d->saved : "";
    return memcmp(a, b, d->len) != 0;
}

size_t doc_sel_start(const Doc *d)
{
    if (!d) return 0;
    return d->anchor < d->cursor ? d->anchor : d->cursor;
}

size_t doc_sel_end(const Doc *d)
{
    if (!d) return 0;
    return d->anchor > d->cursor ? d->anchor : d->cursor;
}

int doc_has_selection(const Doc *d)
{
    return d && d->anchor != d->cursor;
}

void doc_select_all(Doc *d)
{
    if (!d) return;
    d->anchor = 0;
    d->cursor = d->len;
    d->goal_x = -1;
    d->undo_coalesce = 0;
}

void doc_clear_selection(Doc *d)
{
    if (!d) return;
    d->anchor = d->cursor;
    d->undo_coalesce = 0;
}

void doc_set_cursor(Doc *d, size_t pos, int extend)
{
    if (!d) return;
    pos = clamp_boundary(d->text, d->len, pos);
    d->cursor = pos;
    if (!extend) d->anchor = pos;
    d->goal_x = -1;
    d->undo_coalesce = 0;
}

/* ------------------------------------------------------------------ */
/* Undo / redo                                                         */
/* ------------------------------------------------------------------ */

static int snap_make(DocSnap *s, const Doc *d)
{
    s->text = dup_bytes(d->text ? d->text : "", d->len);
    if (!s->text) return -1;
    s->len = d->len;
    s->cursor = d->cursor;
    s->anchor = d->anchor;
    s->goal_x = d->goal_x;
    return 0;
}

static int push_undo_raw(Doc *d)
{
    if (d->nundo >= DOC_UNDO_MAX) {
        snap_free(&d->undo[0]);
        memmove(&d->undo[0], &d->undo[1], sizeof(DocSnap) * (size_t)(d->nundo - 1));
        d->nundo--;
        d->undo_bytes -= d->undo[0].len;
    }
    while (d->nundo > 0 && d->undo_bytes + d->len > DOC_UNDO_BYTES) {
        d->undo_bytes -= d->undo[0].len;
        snap_free(&d->undo[0]);
        memmove(&d->undo[0], &d->undo[1], sizeof(DocSnap) * (size_t)(d->nundo - 1));
        d->nundo--;
    }
    if (d->nundo == d->cundo) {
        int ncap = d->cundo ? d->cundo * 2 : 16;
        DocSnap *na = (DocSnap *)realloc(d->undo, sizeof(DocSnap) * (size_t)ncap);
        if (!na) return -1;
        d->undo = na;
        d->cundo = ncap;
    }
    DocSnap *s = &d->undo[d->nundo];
    if (snap_make(s, d) != 0) return -1;
    d->nundo++;
    d->undo_bytes += s->len;
    if (d->undo_bytes > DOC_UNDO_BYTES && d->nundo > 1) {
        d->undo_bytes -= d->undo[0].len;
        snap_free(&d->undo[0]);
        memmove(&d->undo[0], &d->undo[1], sizeof(DocSnap) * (size_t)(d->nundo - 1));
        d->nundo--;
    }
    return 0;
}

static int push_redo_raw(Doc *d)
{
    if (d->nredo >= DOC_UNDO_MAX) {
        snap_free(&d->redo[0]);
        memmove(&d->redo[0], &d->redo[1], sizeof(DocSnap) * (size_t)(d->nredo - 1));
        d->nredo--;
    }
    if (d->nredo == d->credo) {
        int ncap = d->credo ? d->credo * 2 : 16;
        DocSnap *na = (DocSnap *)realloc(d->redo, sizeof(DocSnap) * (size_t)ncap);
        if (!na) return -1;
        d->redo = na;
        d->credo = ncap;
    }
    DocSnap *s = &d->redo[d->nredo];
    if (snap_make(s, d) != 0) return -1;
    d->nredo++;
    return 0;
}

static int push_undo(Doc *d, int coalesce)
{
    if (coalesce && d->undo_coalesce) return 0;
    if (push_undo_raw(d) != 0) return -1;
    clear_snaps(d->redo, &d->nredo);
    return 0;
}

int doc_can_undo(const Doc *d)
{
    return d && d->nundo > 0;
}

int doc_can_redo(const Doc *d)
{
    return d && d->nredo > 0;
}

int doc_undo(Doc *d)
{
    if (!d || d->nundo <= 0) return 0;
    if (push_redo_raw(d) != 0) return 0;
    DocSnap s = d->undo[--d->nundo];
    d->undo_bytes -= s.len;
    free(d->text);
    d->text = s.text;
    d->len = s.len;
    d->cap = s.len + 1;
    d->cursor = s.cursor;
    d->anchor = s.anchor;
    d->goal_x = s.goal_x;
    d->undo_coalesce = 0;
    return 1;
}

int doc_redo(Doc *d)
{
    if (!d || d->nredo <= 0) return 0;
    if (push_undo_raw(d) != 0) return 0;
    DocSnap s = d->redo[--d->nredo];
    free(d->text);
    d->text = s.text;
    d->len = s.len;
    d->cap = s.len + 1;
    d->cursor = s.cursor;
    d->anchor = s.anchor;
    d->goal_x = s.goal_x;
    d->undo_coalesce = 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Editing                                                             */
/* ------------------------------------------------------------------ */

static int ensure_cap(Doc *d, size_t need)
{
    if (need > DOC_MAX_FILE) return -1;
    if (need <= d->cap) return 0;
    size_t ncap = d->cap ? d->cap : 64;
    while (ncap < need) {
        if (ncap > DOC_MAX_FILE / 2) { ncap = DOC_MAX_FILE; break; }
        ncap *= 2;
    }
    if (ncap < need) ncap = need;
    char *nt = (char *)realloc(d->text, ncap);
    if (!nt) return -1;
    d->text = nt;
    d->cap = ncap;
    return 0;
}

static void delete_range_raw(Doc *d, size_t start, size_t end)
{
    if (start > end) return;
    if (end > d->len) end = d->len;
    if (start > d->len) start = d->len;
    size_t n = end - start;
    if (n == 0) return;
    memmove(d->text + start, d->text + end, d->len - end + 1u);
    d->len -= n;
    if (d->cursor >= end) d->cursor -= n;
    else if (d->cursor > start) d->cursor = start;
    if (d->anchor >= end) d->anchor -= n;
    else if (d->anchor > start) d->anchor = start;
}

static int insert_raw(Doc *d, size_t pos, const char *bytes, size_t n)
{
    if (n == 0) return 0;
    if (ensure_cap(d, d->len + n + 1u) != 0) return -1;
    memmove(d->text + pos + n, d->text + pos, d->len - pos + 1u);
    memcpy(d->text + pos, bytes, n);
    d->len += n;
    return 0;
}

int doc_insert_char(Doc *d, const char *bytes, size_t n)
{
    if (!d || !bytes || n == 0) return 0;
    int had_sel = doc_has_selection(d);
    if (push_undo(d, had_sel ? 0 : 1) != 0) return -1;
    if (had_sel) {
        delete_range_raw(d, doc_sel_start(d), doc_sel_end(d));
        d->cursor = doc_sel_start(d);
        d->anchor = d->cursor;
    }
    if (insert_raw(d, d->cursor, bytes, n) != 0) return -1;
    d->cursor += n;
    d->anchor = d->cursor;
    d->goal_x = -1;
    d->undo_coalesce = 1;
    return 0;
}

int doc_insert_newline(Doc *d)
{
    if (!d) return 0;
    if (push_undo(d, 0) != 0) return -1;
    if (doc_has_selection(d)) {
        delete_range_raw(d, doc_sel_start(d), doc_sel_end(d));
        d->cursor = doc_sel_start(d);
        d->anchor = d->cursor;
    }
    if (insert_raw(d, d->cursor, "\n", 1) != 0) return -1;
    d->cursor++;
    d->anchor = d->cursor;
    d->goal_x = -1;
    d->undo_coalesce = 0;
    return 0;
}

int doc_backspace(Doc *d)
{
    if (!d) return 0;
    if (doc_has_selection(d)) {
        if (push_undo(d, 0) != 0) return -1;
        delete_range_raw(d, doc_sel_start(d), doc_sel_end(d));
        d->cursor = d->anchor = doc_sel_start(d);
        d->goal_x = -1;
        d->undo_coalesce = 0;
        return 0;
    }
    if (d->cursor == 0) return 0;
    if (push_undo(d, 0) != 0) return -1;
    size_t prev = u8_prev(d->text, d->cursor);
    delete_range_raw(d, prev, d->cursor);
    d->cursor = prev;
    d->anchor = prev;
    d->goal_x = -1;
    d->undo_coalesce = 0;
    return 0;
}

int doc_delete(Doc *d)
{
    if (!d) return 0;
    if (doc_has_selection(d)) {
        if (push_undo(d, 0) != 0) return -1;
        delete_range_raw(d, doc_sel_start(d), doc_sel_end(d));
        d->cursor = d->anchor = doc_sel_start(d);
        d->goal_x = -1;
        d->undo_coalesce = 0;
        return 0;
    }
    if (d->cursor >= d->len) return 0;
    if (push_undo(d, 0) != 0) return -1;
    size_t next = u8_next(d->text, d->len, d->cursor);
    delete_range_raw(d, d->cursor, next);
    d->anchor = d->cursor;
    d->goal_x = -1;
    d->undo_coalesce = 0;
    return 0;
}

int doc_replace_selection(Doc *d, const char *text, size_t len)
{
    if (!d) return 0;
    if (len == 0) {
        if (!doc_has_selection(d)) return 0;
        if (push_undo(d, 0) != 0) return -1;
        delete_range_raw(d, doc_sel_start(d), doc_sel_end(d));
        d->cursor = d->anchor = doc_sel_start(d);
        d->goal_x = -1;
        d->undo_coalesce = 0;
        return 0;
    }
    if (push_undo(d, 0) != 0) return -1;
    if (doc_has_selection(d)) {
        delete_range_raw(d, doc_sel_start(d), doc_sel_end(d));
        d->cursor = doc_sel_start(d);
        d->anchor = d->cursor;
    }
    size_t pos = d->cursor;
    if (insert_raw(d, pos, text, len) != 0) return -1;
    d->cursor = pos + len;
    d->anchor = d->cursor;
    d->goal_x = -1;
    d->undo_coalesce = 0;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Find / replace (literal, optional ASCII case folding)              */
/* ------------------------------------------------------------------ */

static int find_byte_fold(unsigned char c, int match_case)
{
    if (match_case) return c;
    return (c >= 'A' && c <= 'Z') ? (int)(c + ('a' - 'A')) : (int)c;
}

static int find_match_at(const char *text, size_t len, size_t pos,
                         const char *needle, size_t nlen, int match_case)
{
    if (!text || !needle || pos > len || nlen > len - pos) return 0;
    if (match_case) return memcmp(text + pos, needle, nlen) == 0;
    for (size_t k = 0; k < nlen; k++) {
        if (find_byte_fold((unsigned char)text[pos + k], 0) !=
            find_byte_fold((unsigned char)needle[k], 0)) return 0;
    }
    return 1;
}

int doc_find(Doc *d, const char *needle, size_t needle_len, int flags,
             int backward, size_t *out_start, size_t *out_len)
{
    if (out_start) *out_start = 0;
    if (out_len) *out_len = 0;
    if (!d || !d->text || !needle || needle_len == 0) return -1;
    int match_case = (flags & DOC_FIND_MATCH_CASE) != 0;
    int wrap = (flags & DOC_FIND_WRAP) != 0;
    size_t len = d->len, nlen = needle_len;
    if (nlen > len) return 0;
    int has_sel = doc_has_selection(d);
    size_t sel_s = has_sel ? doc_sel_start(d) : d->cursor;
    size_t sel_e = has_sel ? doc_sel_end(d) : d->cursor;
    size_t found = SIZE_MAX;
    if (!backward) {
        /* Forward: begin after a selection, or at the cursor without one. */
        size_t from = has_sel ? sel_e : d->cursor;
        if (from > len) from = len;
        for (size_t p = from; p + nlen <= len; p++) {
            if (find_match_at(d->text, len, p, needle, nlen, match_case)) { found = p; break; }
        }
        if (found == SIZE_MAX && wrap && from > 0) {
            for (size_t p = 0; p < from && p + nlen <= len; p++) {
                if (find_match_at(d->text, len, p, needle, nlen, match_case)) { found = p; break; }
            }
        }
    } else {
        /* Backward: begin before a selection, or before the cursor without one. */
        size_t to = has_sel ? sel_s : d->cursor;
        if (to > len) to = len;
        if (to >= nlen) {
            size_t p = to - nlen;
            for (;;) {
                if (find_match_at(d->text, len, p, needle, nlen, match_case)) { found = p; break; }
                if (p == 0) break;
                p--;
            }
        }
        if (found == SIZE_MAX && wrap) {
            /* Wrap to the end; allow the same occurrence again when it is the only one. */
            size_t low = to;
            if (len >= nlen) {
                size_t p = len - nlen;
                for (;;) {
                    if (p < low) break;
                    if (find_match_at(d->text, len, p, needle, nlen, match_case)) { found = p; break; }
                    if (p == 0) break;
                    p--;
                }
            }
        }
    }
    if (found == SIZE_MAX) return 0;
    d->anchor = found;
    d->cursor = found + nlen;
    d->goal_x = -1;
    d->undo_coalesce = 0;
    if (out_start) *out_start = found;
    if (out_len) *out_len = nlen;
    return 1;
}

int doc_replace_all(Doc *d, const char *needle, size_t needle_len,
                    const char *repl, size_t repl_len, int flags,
                    size_t *out_count)
{
    if (out_count) *out_count = 0;
    if (!d || !d->text || !needle || needle_len == 0) return -1;
    if (repl_len > 0 && !repl) return -1;
    int match_case = (flags & DOC_FIND_MATCH_CASE) != 0;
    size_t len = d->len, nlen = needle_len, count = 0;
    for (size_t i = 0; i + nlen <= len; ) {
        if (find_match_at(d->text, len, i, needle, nlen, match_case)) { count++; i += nlen; }
        else i++;
    }
    if (count == 0) return 0;
    if (repl_len > nlen && count > (DOC_MAX_FILE - len) / (repl_len - nlen)) return -1;
    size_t new_len = len;
    if (repl_len >= nlen) new_len += count * (repl_len - nlen);
    else new_len -= count * (nlen - repl_len);
    if (new_len > DOC_MAX_FILE) return -1;
    char *nt = (char *)malloc(new_len + 1);
    if (!nt) return -1;
    size_t w = 0;
    for (size_t i = 0; i < len; ) {
        if (i + nlen <= len && find_match_at(d->text, len, i, needle, nlen, match_case)) {
            if (repl_len) memcpy(nt + w, repl, repl_len);
            w += repl_len;
            i += nlen;
        } else {
            nt[w++] = d->text[i++];
        }
    }
    nt[w] = '\0';
    if (w == len && memcmp(nt, d->text, len) == 0) {
        free(nt);
        return 0;
    }
    if (push_undo(d, 0) != 0) { free(nt); return -1; }
    free(d->text);
    d->text = nt;
    d->len = w;
    d->cap = w + 1;
    d->cursor = 0;
    d->anchor = 0;
    d->goal_x = -1;
    d->undo_coalesce = 0;
    if (out_count) *out_count = count;
    return 0;
}
int doc_copy_selection(const Doc *d, char **out, size_t *out_len)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (!d || !out || !out_len) return -1;
    if (!doc_has_selection(d)) return 0;
    size_t a = doc_sel_start(d), b = doc_sel_end(d);
    char *copy = dup_bytes(d->text + a, b - a);
    if (!copy) return -1;
    *out = copy;
    *out_len = b - a;
    return 0;
}

int doc_cut_selection(Doc *d, char **out, size_t *out_len)
{
    if (doc_copy_selection(d, out, out_len) != 0) return -1;
    if (!d || !doc_has_selection(d)) return 0;
    if (push_undo(d, 0) != 0) {
        free(*out);
        *out = NULL;
        *out_len = 0;
        return -1;
    }
    delete_range_raw(d, doc_sel_start(d), doc_sel_end(d));
    d->cursor = d->anchor = doc_sel_start(d);
    d->goal_x = -1;
    d->undo_coalesce = 0;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Movement                                                            */
/* ------------------------------------------------------------------ */

void doc_move_left(Doc *d, int extend)
{
    if (!d) return;
    if (!extend && doc_has_selection(d)) d->cursor = doc_sel_start(d);
    else d->cursor = u8_prev(d->text, d->cursor);
    if (!extend) d->anchor = d->cursor;
    d->goal_x = -1;
    d->undo_coalesce = 0;
}

void doc_move_right(Doc *d, int extend)
{
    if (!d) return;
    if (!extend && doc_has_selection(d)) d->cursor = doc_sel_end(d);
    else d->cursor = u8_next(d->text, d->len, d->cursor);
    if (!extend) d->anchor = d->cursor;
    d->goal_x = -1;
    d->undo_coalesce = 0;
}

void doc_move_home(Doc *d, int extend)
{
    if (!d) return;
    d->cursor = line_start_at(d->text, d->cursor);
    if (!extend) d->anchor = d->cursor;
    d->goal_x = -1;
    d->undo_coalesce = 0;
}

void doc_move_end(Doc *d, int extend)
{
    if (!d) return;
    d->cursor = line_end_at(d->text, d->len, d->cursor);
    if (!extend) d->anchor = d->cursor;
    d->goal_x = -1;
    d->undo_coalesce = 0;
}

void doc_move_doc_start(Doc *d, int extend)
{
    if (!d) return;
    d->cursor = 0;
    if (!extend) d->anchor = 0;
    d->goal_x = -1;
    d->undo_coalesce = 0;
}

void doc_move_doc_end(Doc *d, int extend)
{
    if (!d) return;
    d->cursor = d->len;
    if (!extend) d->anchor = d->len;
    d->goal_x = -1;
    d->undo_coalesce = 0;
}

static size_t line_index_at(const Doc *d, size_t pos)
{
    size_t line = 0;
    if (!d) return 0;
    for (size_t i = 0; i < pos && i < d->len; i++) if (d->text[i] == '\n') line++;
    return line;
}

static size_t line_start_for_index(const Doc *d, size_t line)
{
    if (!d) return 0;
    size_t cur = 0, p = 0;
    while (p < d->len) {
        if (cur == line) return p;
        if (d->text[p] == '\n') cur++;
        p++;
    }
    if (cur == line) return p;
    return d->len;
}

static int char_col_in_line(const Doc *d, size_t pos)
{
    size_t ls = line_start_at(d->text, pos);
    int col = 0;
    size_t p = ls;
    while (p < pos && p < d->len) { p = u8_next(d->text, d->len, p); col++; }
    return col;
}

static size_t pos_from_col(const Doc *d, size_t line, int col)
{
    size_t p = line_start_for_index(d, line);
    size_t e = line_end_at(d->text, d->len, p);
    int c = 0;
    while (p < e && c < col) { p = u8_next(d->text, d->len, p); c++; }
    if (p > e) p = e;
    return p;
}

void doc_move_vertical(Doc *d, int lines, int extend)
{
    if (!d || lines == 0) return;
    size_t cur = d->cursor;
    int col = d->goal_x >= 0 ? d->goal_x : char_col_in_line(d, cur);
    d->goal_x = col;
    size_t li = line_index_at(d, cur);
    long long target = (long long)li + lines;
    int total = doc_line_count(d);
    if (target < 0) target = 0;
    if (target >= total) target = total - 1;
    d->cursor = pos_from_col(d, (size_t)target, col);
    if (!extend) d->anchor = d->cursor;
    d->undo_coalesce = 0;
}

void doc_move_word(Doc *d, int direction, int extend)
{
    if (!d) return;
    size_t p = d->cursor;
    if (!extend && doc_has_selection(d)) {
        p = direction < 0 ? doc_sel_start(d) : doc_sel_end(d);
        d->cursor = p;
        d->anchor = p;
        d->goal_x = -1;
        d->undo_coalesce = 0;
        return;
    }
    if (direction < 0) {
        while (p > 0) {
            size_t prev = u8_prev(d->text, p);
            if (!isspace((unsigned char)d->text[prev])) break;
            p = prev;
        }
        while (p > 0) {
            size_t prev = u8_prev(d->text, p);
            if (isspace((unsigned char)d->text[prev])) break;
            p = prev;
        }
    } else {
        while (p < d->len && isspace((unsigned char)d->text[p])) p++;
        while (p < d->len && !isspace((unsigned char)d->text[p])) p++;
    }
    d->cursor = p;
    if (!extend) d->anchor = p;
    d->goal_x = -1;
    d->undo_coalesce = 0;
}

/* ------------------------------------------------------------------ */
/* Stats                                                               */
/* ------------------------------------------------------------------ */

int doc_line_count(const Doc *d)
{
    if (!d) return 1;
    int n = 1;
    for (size_t i = 0; i < d->len; i++) if (d->text[i] == '\n') n++;
    return n;
}

void doc_cursor_line_col(const Doc *d, int *line, int *col)
{
    if (!d) { if (line) *line = 1; if (col) *col = 1; return; }
    size_t li = line_index_at(d, d->cursor);
    if (line) *line = (int)li + 1;
    if (col) *col = char_col_in_line(d, d->cursor) + 1;
}

void doc_line_bounds(const Doc *d, int line, size_t *start, size_t *end)
{
    if (start) *start = 0;
    if (end) *end = 0;
    if (!d || line < 0) return;
    size_t s = line_start_for_index(d, (size_t)line);
    size_t e = line_end_at(d->text, d->len, s);
    if (start) *start = s;
    if (end) *end = e;
}

/* ------------------------------------------------------------------ */
/* HTML export                                                         */
/* ------------------------------------------------------------------ */

static void html_escape(PcBuf *b, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        switch (s[i]) {
        case '&': HAPP(b, "&amp;"); break;
        case '<': HAPP(b, "&lt;"); break;
        case '>': HAPP(b, "&gt;"); break;
        case '"': HAPP(b, "&quot;"); break;
        case '\'': HAPP(b, "&#39;"); break;
        default: pc_buf_appendc(b, s[i]); break;
        }
    }
}

static void html_escape_cstr(PcBuf *b, const char *s)
{
    if (!s) return;
    html_escape(b, s, strlen(s));
}

static void html_align_attr(PcBuf *b, MdAlign a)
{
    if (a == MD_ALIGN_CENTER) HAPP(b, " align=\"center\"");
    else if (a == MD_ALIGN_RIGHT) HAPP(b, " align=\"right\"");
    else HAPP(b, " align=\"left\"");
}

static void html_inlines(PcBuf *b, const MdInline *in);

static void html_inline_children(PcBuf *b, const MdInline *in)
{
    html_inlines(b, in ? in->children : NULL);
}

static void html_inlines(PcBuf *b, const MdInline *in)
{
    for (; in; in = in->next) {
        switch (in->kind) {
        case MD_IN_TEXT:
            if (in->text) html_escape_cstr(b, in->text);
            break;
        case MD_IN_CODE:
            HAPP(b, "<code>");
            if (in->text) html_escape_cstr(b, in->text);
            HAPP(b, "</code>");
            break;
        case MD_IN_EM:
            HAPP(b, "<em>");
            html_inline_children(b, in);
            HAPP(b, "</em>");
            break;
        case MD_IN_STRONG:
            HAPP(b, "<strong>");
            html_inline_children(b, in);
            HAPP(b, "</strong>");
            break;
        case MD_IN_STRIKE:
            HAPP(b, "<del>");
            html_inline_children(b, in);
            HAPP(b, "</del>");
            break;
        case MD_IN_LINK:
            HAPP(b, "<a href=\"");
            html_escape_cstr(b, in->url ? in->url : "");
            HAPP(b, "\"");
            if (in->title) {
                HAPP(b, " title=\"");
                html_escape_cstr(b, in->title);
                HAPP(b, "\"");
            }
            HAPP(b, ">");
            if (in->children) html_inline_children(b, in);
            else if (in->url) html_escape_cstr(b, in->url);
            HAPP(b, "</a>");
            break;
        case MD_IN_IMAGE: {
            char alt[1024];
            size_t alen = md_plain_text(in->children, alt, sizeof(alt));
            if (alen >= sizeof(alt)) alen = sizeof(alt) - 1;
            HAPP(b, "<img src=\"");
            html_escape_cstr(b, in->url ? in->url : "");
            HAPP(b, "\" alt=\"");
            html_escape(b, alt, alen);
            HAPP(b, "\"");
            if (in->title) {
                HAPP(b, " title=\"");
                html_escape_cstr(b, in->title);
                HAPP(b, "\"");
            }
            HAPP(b, ">");
            break;
        }
        case MD_IN_BREAK:
            HAPP(b, "<br>\n");
            break;
        default:
            break;
        }
    }
}

static void html_blocks(PcBuf *b, const MdBlock *blk);

static void html_table_cells(PcBuf *b, const MdTable *t, int row, int header, int in_head)
{
    (void)in_head;
    for (int col = 0; col < t->ncols; col++) {
        const MdTableCell *c = &t->cells[row * t->ncols + col];
        pc_buf_append(b, header ? "<th" : "<td", header ? 3 : 3);
        html_align_attr(b, c->align);
        HAPP(b, ">");
        html_inlines(b, c->inlines);
        pc_buf_append(b, header ? "</th>" : "</td>", header ? 5 : 5);
    }
    HAPP(b, "</tr>\n");
}

static void html_blocks(PcBuf *b, const MdBlock *blk)
{
    for (; blk; blk = blk->next) {
        switch (blk->kind) {
        case MD_BLOCK_DOCUMENT:
            html_blocks(b, blk->children);
            break;
        case MD_BLOCK_HEADING: {
            int lvl = blk->level;
            if (lvl < 1) lvl = 1;
            if (lvl > 6) lvl = 6;
            char open[8], close[10];
            snprintf(open, sizeof(open), "<h%d>", lvl);
            snprintf(close, sizeof(close), "</h%d>\n", lvl);
            pc_buf_append(b, open, strlen(open));
            html_inlines(b, blk->inlines);
            pc_buf_append(b, close, strlen(close));
            break;
        }
        case MD_BLOCK_PARAGRAPH:
            HAPP(b, "<p>");
            html_inlines(b, blk->inlines);
            HAPP(b, "</p>\n");
            break;
        case MD_BLOCK_CODE: {
            HAPP(b, "<pre><code");
            if (blk->info && blk->info[0]) {
                HAPP(b, " class=\"language-");
                html_escape_cstr(b, blk->info);
                HAPP(b, "\"");
            }
            HAPP(b, ">");
            if (blk->text) html_escape_cstr(b, blk->text);
            HAPP(b, "</code></pre>\n");
            break;
        }
        case MD_BLOCK_QUOTE:
            HAPP(b, "<blockquote>\n");
            html_blocks(b, blk->children);
            HAPP(b, "</blockquote>\n");
            break;
        case MD_BLOCK_LIST: {
            int ordered = blk->ordered;
            if (ordered && blk->start != 1) {
                char open[48];
                snprintf(open, sizeof(open), "<ol start=\"%d\">\n", blk->start);
                pc_buf_append(b, open, strlen(open));
            } else {
                pc_buf_append(b, ordered ? "<ol>\n" : "<ul>\n", ordered ? 5 : 5);
            }
            for (const MdBlock *it = blk->children; it; it = it->next) {
                if (it->kind != MD_BLOCK_LIST_ITEM) {
                    html_blocks(b, it);
                    continue;
                }
                HAPP(b, "<li>");
                if (it->task == 0) HAPP(b, "&#9744; ");
                else if (it->task == 1) HAPP(b, "&#9745; ");
                for (const MdBlock *ch = it->children; ch; ch = ch->next) {
                    if (ch->kind == MD_BLOCK_PARAGRAPH) {
                        html_inlines(b, ch->inlines);
                    } else if (ch->kind == MD_BLOCK_LIST) {
                        HAPP(b, "\n");
                        html_blocks(b, ch);
                    } else {
                        HAPP(b, "\n");
                        html_blocks(b, ch);
                    }
                }
                HAPP(b, "</li>\n");
            }
            pc_buf_append(b, ordered ? "</ol>\n" : "</ul>\n", ordered ? 6 : 6);
            break;
        }
        case MD_BLOCK_LIST_ITEM:
            HAPP(b, "<li>");
            for (const MdBlock *ch = blk->children; ch; ch = ch->next) {
                if (ch->kind == MD_BLOCK_PARAGRAPH) html_inlines(b, ch->inlines);
                else html_blocks(b, ch);
            }
            HAPP(b, "</li>\n");
            break;
        case MD_BLOCK_HR:
            HAPP(b, "<hr>\n");
            break;
        case MD_BLOCK_TABLE:
            if (!blk->table) break;
            HAPP(b, "<table>\n");
            if (blk->table->ncols > 0) {
                HAPP(b, "<thead><tr>");
                html_table_cells(b, blk->table, 0, 1, 1);
                HAPP(b, "</tr></thead>\n<tbody>\n");
                for (int r = 0; r < blk->table->nrows; r++) {
                    HAPP(b, "<tr>");
                    html_table_cells(b, blk->table, r + 1, 0, 0);
                }
                HAPP(b, "</tbody>\n");
            }
            HAPP(b, "</table>\n");
            break;
        default:
            break;
        }
    }
}

int doc_markdown_to_html_fragment(const char *markdown, size_t len, char **out,
                                  size_t *out_len, char *err, size_t errcap)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (err && errcap) err[0] = '\0';
    if (!out || !out_len) return -1;
    MdDoc *doc = md_parse(markdown ? markdown : "", len);
    if (!doc) {
        if (err && errcap) snprintf(err, errcap, "cannot parse Markdown");
        return -1;
    }
    PcBuf b;
    pc_buf_init(&b);
    if (doc->blocks) html_blocks(&b, doc->blocks->children);
    md_free(doc);
    size_t n = 0;
    char *p = pc_buf_take(&b, &n);
    if (!p) {
        if (err && errcap) snprintf(err, errcap, "out of memory");
        return -1;
    }
    *out = p;
    *out_len = n;
    return 0;
}

int doc_export_html(const char *markdown, size_t len, const char *title_hint,
                    char **out, size_t *out_len, char *err, size_t errcap)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (err && errcap) err[0] = '\0';
    if (!out || !out_len) return -1;
    MdDoc *doc = md_parse(markdown ? markdown : "", len);
    if (!doc) {
        if (err && errcap) snprintf(err, errcap, "cannot parse Markdown");
        return -1;
    }
    PcBuf b;
    pc_buf_init(&b);
    HAPP(&b, "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
             "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<title>");
    if (doc->title && doc->title[0]) html_escape_cstr(&b, doc->title);
    else if (title_hint && title_hint[0]) html_escape_cstr(&b, title_hint);
    else HAPP(&b, "Untitled");
    HAPP(&b, "</title>\n<style>\n"
             "body{font-family:Georgia,serif;line-height:1.55;color:#24201c;background:#f7f3ec;"
             "margin:0;padding:2rem 1rem}\n"
             "main{max-width:46rem;margin:0 auto;background:#fffdf9;padding:2.5rem 3rem;"
             "border:1px solid #e7dfd2;border-radius:10px}\n"
             "h1,h2,h3,h4,h5,h6{font-family:system-ui,sans-serif;line-height:1.25;margin:1.4em 0 .5em}\n"
             "h1{margin-top:0}p{margin:.8em 0}code{font-family:Consolas,monospace;background:#f1e8dd;"
             "padding:.1em .3em;border-radius:4px;font-size:.92em}\n"
             "pre{background:#1b1f28;color:#dce3ee;padding:1rem;border-radius:8px;overflow:auto}\n"
             "pre code{background:none;color:inherit;padding:0}\n"
             "blockquote{margin:1em 0;padding:.4em 1em;border-left:4px solid #c7522b;background:#faf3eb}\n"
             "table{border-collapse:collapse;margin:1em 0;width:100%}\n"
             "th,td{border:1px solid #dcd3c5;padding:.4em .65em}th{background:#f6f0e7}\n"
             "img{max-width:100%;height:auto}hr{border:0;border-top:1px solid #dcd3c5;margin:1.6em 0}\n"
             "a{color:#b34523}\n</style>\n</head>\n<body>\n<main>\n");
    if (doc->blocks) html_blocks(&b, doc->blocks->children);
    HAPP(&b, "</main>\n</body>\n</html>\n");
    md_free(doc);
    size_t n = 0;
    char *p = pc_buf_take(&b, &n);
    if (!p) {
        if (err && errcap) snprintf(err, errcap, "out of memory");
        return -1;
    }
    *out = p;
    *out_len = n;
    return 0;
}
