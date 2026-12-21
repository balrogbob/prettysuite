/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* editor.c - text buffer, cursor, selection, undo/redo and file I/O. */
#define _GNU_SOURCE
#include "editor.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define ED_UNDO_MAX 200
#define ED_FILE_LIMIT (32u * 1024u * 1024u)

static char *g_clip;
static size_t g_clip_len;

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static int is_cont(unsigned char c) { return (c & 0xC0) == 0x80; }
static int brace_lang(LangKind lang);

static size_t clamp_size(size_t v, size_t lo, size_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void set_err(char *err, size_t cap, const char *msg) {
    if (err && cap) snprintf(err, cap, "%s", msg ? msg : "Unknown error");
}

/* ------------------------------------------------------------------ */
/* Buffer and line bookkeeping                                         */
/* ------------------------------------------------------------------ */

static void ensure_cap(Editor *ed, size_t need) {
    if (need + 1 <= ed->cap) return;
    size_t nc = ed->cap ? ed->cap : 256;
    while (nc < need + 1) nc *= 2;
    char *nd = (char *)realloc(ed->data, nc);
    if (!nd) return;
    ed->data = nd;
    ed->cap = nc;
}

static void raw_insert(Editor *ed, size_t pos, const char *s, size_t n) {
    if (n == 0) return;
    if (pos > ed->len) pos = ed->len;
    ensure_cap(ed, ed->len + n);
    memmove(ed->data + pos + n, ed->data + pos, ed->len - pos);
    memcpy(ed->data + pos, s, n);
    ed->len += n;
    ed->data[ed->len] = '\0';
}

static void raw_delete(Editor *ed, size_t pos, size_t n) {
    if (n == 0 || pos >= ed->len) return;
    if (pos + n > ed->len) n = ed->len - pos;
    memmove(ed->data + pos, ed->data + pos + n, ed->len - pos - n);
    ed->len -= n;
    ed->data[ed->len] = '\0';
}

static void push_line(Editor *ed, size_t start, size_t len, int state) {
    if (ed->nlines >= ed->lcap) {
        int nc = ed->lcap ? ed->lcap * 2 : 64;
        EdLine *nl = (EdLine *)realloc(ed->lines, (size_t)nc * sizeof(EdLine));
        if (!nl) return;
        ed->lines = nl;
        ed->lcap = nc;
    }
    EdLine *l = &ed->lines[ed->nlines++];
    l->start = start;
    l->len = len;
    l->hl_state = state;
}

void editor_rebuild(Editor *ed) {
    if (!ed || !ed->data) return;
    ed->nlines = 0;
    size_t i = 0;
    int state = 0;
    for (;;) {
        size_t e = i;
        while (e < ed->len && ed->data[e] != '\n') e++;
        push_line(ed, i, e - i, state);
        int ns = state;
        hl_line(ed->lang, ed->data + i, (int)(e - i), &ns, NULL, 0);
        state = ns;
        if (e >= ed->len) break;
        i = e + 1;
    }
    ed->max_cols = 0;
    for (int li = 0; li < ed->nlines; li++) {
        size_t s = ed->lines[li].start;
        size_t e = s + ed->lines[li].len;
        int col = 0;
        for (size_t p = s; p < e; p++) {
            unsigned char c = (unsigned char)ed->data[p];
            if (c == '\t') col += 4 - (col % 4);
            else if (!is_cont(c)) col++;
        }
        if (col > ed->max_cols) ed->max_cols = col;
    }
    ed->cursor = clamp_size(ed->cursor, 0, ed->len);
    ed->anchor = clamp_size(ed->anchor, 0, ed->len);
}

/* ------------------------------------------------------------------ */
/* Undo / redo                                                         */
/* ------------------------------------------------------------------ */

static void snap_list_clear(EdSnap *arr, int *n) {
    if (!arr) { *n = 0; return; }
    for (int i = 0; i < *n; i++) free(arr[i].data);
    *n = 0;
}

static void snap_list_free(EdSnap **arr, int *n, int *cap) {
    snap_list_clear(*arr, n);
    free(*arr);
    *arr = NULL;
    *cap = 0;
}

static EdSnap make_snapshot(const Editor *ed) {
    EdSnap s;
    s.data = (char *)malloc(ed->len + 1);
    if (s.data) {
        memcpy(s.data, ed->data, ed->len);
        s.data[ed->len] = '\0';
    }
    s.len = s.data ? ed->len : 0;
    s.cursor = ed->cursor;
    s.anchor = ed->anchor;
    return s;
}

static void snap_list_push(EdSnap **arr, int *n, int *cap, EdSnap s) {
    if (!s.data) return;
    if (*n >= ED_UNDO_MAX) {
        free((*arr)[0].data);
        memmove(*arr, *arr + 1, (size_t)(ED_UNDO_MAX - 1) * sizeof(EdSnap));
        (*n)--;
    }
    if (*n >= *cap) {
        int nc = *cap ? *cap * 2 : 32;
        if (nc > ED_UNDO_MAX) nc = ED_UNDO_MAX;
        EdSnap *na = (EdSnap *)realloc(*arr, (size_t)nc * sizeof(EdSnap));
        if (!na) { free(s.data); return; }
        *arr = na;
        *cap = nc;
    }
    (*arr)[(*n)++] = s;
}

static void undo_push(Editor *ed, int typing) {
    double now = now_sec();
    if (typing && ed->coalesce && now - ed->coalesce_time < 0.8) {
        ed->coalesce_time = now;
        return;
    }
    EdSnap s = make_snapshot(ed);
    snap_list_clear(ed->redo, &ed->nredo);
    snap_list_push(&ed->undo, &ed->nundo, &ed->cundo, s);
    ed->coalesce = typing ? 1 : 0;
    ed->coalesce_time = now;
}

static void finish_edit(Editor *ed) {
    ed->dirty = 1;
    ed->preferred_col = -1;
    editor_rebuild(ed);
}

static void restore_snapshot(Editor *ed, const EdSnap *s) {
    if (!s->data) return;
    ensure_cap(ed, s->len);
    memcpy(ed->data, s->data, s->len);
    ed->len = s->len;
    ed->data[ed->len] = '\0';
    ed->cursor = clamp_size(s->cursor, 0, ed->len);
    ed->anchor = clamp_size(s->anchor, 0, ed->len);
    ed->preferred_col = -1;
    ed->coalesce = 0;
    ed->dirty = 1;
    editor_rebuild(ed);
}

void editor_undo(Editor *ed) {
    if (!ed || ed->nundo <= 0) return;
    EdSnap cur = make_snapshot(ed);
    snap_list_push(&ed->redo, &ed->nredo, &ed->credo, cur);
    EdSnap s = ed->undo[--ed->nundo];
    restore_snapshot(ed, &s);
    free(s.data);
}

void editor_redo(Editor *ed) {
    if (!ed || ed->nredo <= 0) return;
    EdSnap cur = make_snapshot(ed);
    snap_list_push(&ed->undo, &ed->nundo, &ed->cundo, cur);
    EdSnap s = ed->redo[--ed->nredo];
    restore_snapshot(ed, &s);
    free(s.data);
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                           */
/* ------------------------------------------------------------------ */

static void get_cwd(char *out, size_t cap) {
    if (!getcwd(out, cap)) {
        if (cap) { out[0] = '.'; out[1] = '\0'; }
    }
}

static void clear_history(Editor *ed) {
    snap_list_clear(ed->undo, &ed->nundo);
    snap_list_clear(ed->redo, &ed->nredo);
    ed->coalesce = 0;
}

#if defined(__ANDOC_WINDOWS__)
#define EDITPRETTY_WINDOWS_PATHS 1
#else
#define EDITPRETTY_WINDOWS_PATHS 0
#endif

static int ep_path_is_absolute(const char *path) {
    if (!path || !path[0]) return 0;
#if EDITPRETTY_WINDOWS_PATHS
    if (path[0] == '/' || path[0] == '\\') return 1;
    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        path[1] == ':')
        return 1;
    return 0;
#else
    return path[0] == '/';
#endif
}

static const char *ep_last_path_sep(const char *path) {
    const char *s = strrchr(path, '/');
#if EDITPRETTY_WINDOWS_PATHS
    {
        const char *b = strrchr(path, '\\');
        if (b && (!s || b > s)) s = b;
    }
#endif
    return s;
}

static void ep_path_slashes(char *path) {
#if EDITPRETTY_WINDOWS_PATHS
    for (char *q = path; *q; q++) if (*q == '\\') *q = '/';
#else
    (void)path;
#endif
}

static void set_path_fields(Editor *ed, const char *abs) {
    snprintf(ed->path, sizeof(ed->path), "%s", abs);
    ep_path_slashes(ed->path);
    const char *slash = ep_last_path_sep(ed->path);
    if (slash) {
        size_t dlen = (size_t)(slash - ed->path);
        if (dlen == 0) { ed->dir[0] = '/'; ed->dir[1] = '\0'; }
#if EDITPRETTY_WINDOWS_PATHS
        else if (dlen == 2 && ed->path[1] == ':') {
            ed->dir[0] = ed->path[0];
            ed->dir[1] = ':';
            ed->dir[2] = '/';
            ed->dir[3] = '\0';
        }
#endif
        else {
            if (dlen >= sizeof(ed->dir)) dlen = sizeof(ed->dir) - 1;
            memcpy(ed->dir, ed->path, dlen);
            ed->dir[dlen] = '\0';
        }
        snprintf(ed->name, sizeof(ed->name), "%s", slash + 1);
    } else {
        get_cwd(ed->dir, sizeof(ed->dir));
        snprintf(ed->name, sizeof(ed->name), "%s", ed->path);
    }
    ed->has_path = 1;
}

static int make_abs(const char *path, char *out, size_t cap) {
    char tmp[2048];
    if (!path || !path[0]) return -1;
    if (ep_path_is_absolute(path)) {
        snprintf(tmp, sizeof(tmp), "%s", path);
    } else {
        char cwd[1024];
        get_cwd(cwd, sizeof(cwd));
        snprintf(tmp, sizeof(tmp), "%s/%s", cwd, path);
    }
    /* Collapse duplicate slashes and "/./" segments. */
    size_t o = 0;
    for (size_t i = 0; tmp[i] && o + 1 < cap; i++) {
        if (tmp[i] == '/' && o > 0 && out[o - 1] == '/') continue;
        out[o++] = tmp[i];
    }
    out[o] = '\0';
    while (o > 1 && out[o - 1] == '/') out[--o] = '\0';
    ep_path_slashes(out);
    return 0;
}

void editor_init(Editor *ed) {
    memset(ed, 0, sizeof(*ed));
    ed->cap = 256;
    ed->data = (char *)malloc(ed->cap);
    if (ed->data) ed->data[0] = '\0';
    ed->lang = LANG_C;
    ed->preferred_col = -1;
    get_cwd(ed->dir, sizeof(ed->dir));
    snprintf(ed->name, sizeof(ed->name), "untitled.c");
    editor_rebuild(ed);
}

void editor_free(Editor *ed) {
    if (!ed) return;
    snap_list_free(&ed->undo, &ed->nundo, &ed->cundo);
    snap_list_free(&ed->redo, &ed->nredo, &ed->credo);
    free(ed->data);
    free(ed->lines);
    free(ed->err_lines);
    memset(ed, 0, sizeof(*ed));
}

void editor_select_all(Editor *ed) {
    ed->anchor = 0;
    ed->cursor = ed->len;
    ed->preferred_col = -1;
    ed->coalesce = 0;
}

void editor_clear_errors(Editor *ed) {
    ed->nerr = 0;
}

void editor_add_error_line(Editor *ed, int line1based) {
    if (line1based <= 0) return;
    for (int i = 0; i < ed->nerr; i++) {
        if (ed->err_lines[i] == line1based) return;
    }
    if (ed->nerr >= ed->cerr) {
        int nc = ed->cerr ? ed->cerr * 2 : 16;
        int *nl = (int *)realloc(ed->err_lines, (size_t)nc * sizeof(int));
        if (!nl) return;
        ed->err_lines = nl;
        ed->cerr = nc;
    }
    ed->err_lines[ed->nerr++] = line1based;
}

int editor_is_error_line(const Editor *ed, int line1based) {
    for (int i = 0; i < ed->nerr; i++) {
        if (ed->err_lines[i] == line1based) return 1;
    }
    return 0;
}

void editor_set_lang(Editor *ed, LangKind lang) {
    if (ed->lang == lang) return;
    ed->lang = lang;
    editor_rebuild(ed);
}

void editor_set_text(Editor *ed, const char *text, size_t len) {
    clear_history(ed);
    ensure_cap(ed, len);
    if (len) memcpy(ed->data, text, len);
    ed->len = len;
    ed->data[ed->len] = '\0';
    ed->cursor = 0;
    ed->anchor = 0;
    ed->preferred_col = -1;
    ed->coalesce = 0;
    editor_rebuild(ed);
}

void editor_new(Editor *ed, const char *untitled_name) {
    clear_history(ed);
    ed->len = 0;
    if (ed->data) ed->data[0] = '\0';
    ed->has_path = 0;
    ed->path[0] = '\0';
    ed->dirty = 0;
    ed->cursor = 0;
    ed->anchor = 0;
    ed->preferred_col = -1;
    ed->coalesce = 0;
    ed->lang = LANG_C;
    ed->nerr = 0;
    get_cwd(ed->dir, sizeof(ed->dir));
    snprintf(ed->name, sizeof(ed->name), "%s", untitled_name ? untitled_name : "untitled.c");
    editor_rebuild(ed);
}

/* ------------------------------------------------------------------ */
/* File I/O                                                            */
/* ------------------------------------------------------------------ */

int editor_load(Editor *ed, const char *path, char *err, size_t errcap) {
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Cannot open %s: %s", path, strerror(errno));
        set_err(err, errcap, msg);
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        set_err(err, errcap, "That path is a folder, not a file.");
        return -1;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Cannot open %s: %s", path, strerror(errno));
        set_err(err, errcap, msg);
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_err(err, errcap, "Cannot read this file."); return -1; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); set_err(err, errcap, "Cannot read this file."); return -1; }
    if ((unsigned long)sz > ED_FILE_LIMIT) {
        fclose(f);
        set_err(err, errcap, "That file is larger than 32 MB; editpretty is for source files.");
        return -1;
    }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); set_err(err, errcap, "Cannot read this file."); return -1; }
    size_t raw_len = (size_t)sz;
    char *raw = (char *)malloc(raw_len + 1);
    if (!raw) { fclose(f); set_err(err, errcap, "Out of memory."); return -1; }
    size_t got = fread(raw, 1, raw_len, f);
    fclose(f);
    if (got != raw_len) { free(raw); set_err(err, errcap, "The file could not be read completely."); return -1; }
    raw[raw_len] = '\0';
    if (memchr(raw, '\0', raw_len) != NULL) {
        free(raw);
        set_err(err, errcap, "This looks like a binary file, not text.");
        return -1;
    }
    /* Normalise CRLF/CR to LF and strip a UTF-8 BOM. */
    size_t start = 0;
    if (raw_len >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB &&
        (unsigned char)raw[2] == 0xBF)
        start = 3;
    char *norm = (char *)malloc(raw_len - start + 1);
    if (!norm) { free(raw); set_err(err, errcap, "Out of memory."); return -1; }
    size_t n = 0;
    for (size_t i = start; i < raw_len; i++) {
        if (raw[i] == '\r') {
            if (i + 1 < raw_len && raw[i + 1] == '\n') i++;
            norm[n++] = '\n';
        } else {
            norm[n++] = raw[i];
        }
    }
    norm[n] = '\0';
    free(raw);

    clear_history(ed);
    free(ed->data);
    ed->data = norm;
    ed->len = n;
    ed->cap = raw_len - start + 1;
    if (ed->cap < 1) ed->cap = 1;
    char abs[1024];
    make_abs(path, abs, sizeof(abs));
    set_path_fields(ed, abs);
    ed->has_path = 1;
    ed->lang = lang_from_path(ed->name);
    ed->cursor = 0;
    ed->anchor = 0;
    ed->preferred_col = -1;
    ed->coalesce = 0;
    ed->dirty = 0;
    ed->nerr = 0;
    editor_rebuild(ed);
    return 0;
}

static int save_to_path(Editor *ed, const char *abs, char *err, size_t errcap) {
    struct stat st;
    if (stat(abs, &st) == 0 && S_ISDIR(st.st_mode)) {
        set_err(err, errcap, "That path is a folder. Choose a file name.");
        return -1;
    }
    FILE *f = fopen(abs, "wb");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof(msg), "Cannot write %s: %s", abs, strerror(errno));
        set_err(err, errcap, msg);
        return -1;
    }
    size_t wrote = ed->len ? fwrite(ed->data, 1, ed->len, f) : 0;
    int bad = (wrote != ed->len) || ferror(f);
    if (fclose(f) != 0) bad = 1;
    if (bad) {
        char msg[512];
        snprintf(msg, sizeof(msg), "Could not finish writing %s.", abs);
        set_err(err, errcap, msg);
        return -1;
    }
    ed->dirty = 0;
    ed->coalesce = 0;
    return 0;
}

int editor_save(Editor *ed, char *err, size_t errcap) {
    if (!ed->has_path) {
        set_err(err, errcap, "This buffer has no file name yet.");
        return -2;
    }
    return save_to_path(ed, ed->path, err, errcap);
}

int editor_save_as(Editor *ed, const char *path, char *err, size_t errcap) {
    if (!path || !path[0]) {
        set_err(err, errcap, "Enter a file name.");
        return -1;
    }
    char abs[1024];
    if (make_abs(path, abs, sizeof(abs)) != 0) {
        set_err(err, errcap, "Enter a valid file name.");
        return -1;
    }
    if (save_to_path(ed, abs, err, errcap) != 0) return -1;
    LangKind old_lang = ed->lang;
    set_path_fields(ed, abs);
    LangKind nl = lang_from_path(ed->name);
    if (nl != LANG_TEXT) ed->lang = nl;
    if (ed->lang != old_lang) editor_rebuild(ed);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Geometry helpers                                                    */
/* ------------------------------------------------------------------ */

int editor_line_of(const Editor *ed, size_t off) {
    if (ed->nlines <= 0) return 0;
    if (off > ed->len) off = ed->len;
    int lo = 0, hi = ed->nlines - 1, ans = 0;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (ed->lines[mid].start <= off) { ans = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    return ans;
}

size_t editor_line_start(const Editor *ed, int line) {
    if (line < 0) line = 0;
    if (line >= ed->nlines) line = ed->nlines - 1;
    if (line < 0) return 0;
    return ed->lines[line].start;
}

size_t editor_line_end(const Editor *ed, int line) {
    if (line < 0) line = 0;
    if (line >= ed->nlines) line = ed->nlines - 1;
    if (line < 0) return 0;
    return ed->lines[line].start + ed->lines[line].len;
}

size_t editor_sel_start(const Editor *ed) {
    return ed->cursor < ed->anchor ? ed->cursor : ed->anchor;
}

size_t editor_sel_end(const Editor *ed) {
    return ed->cursor < ed->anchor ? ed->anchor : ed->cursor;
}

int editor_has_selection(const Editor *ed) {
    return ed->cursor != ed->anchor;
}

static size_t utf8_next(const Editor *ed, size_t pos) {
    if (pos >= ed->len) return ed->len;
    pos++;
    while (pos < ed->len && is_cont((unsigned char)ed->data[pos])) pos++;
    return pos;
}

static size_t utf8_prev(const Editor *ed, size_t pos) {
    if (pos == 0) return 0;
    pos--;
    int guard = 0;
    while (pos > 0 && is_cont((unsigned char)ed->data[pos]) && guard++ < 3) pos--;
    return pos;
}

int editor_visual_col(const Editor *ed, size_t off) {
    if (!ed || !ed->data) return 0;
    int line = editor_line_of(ed, off);
    size_t s = ed->lines[line].start;
    size_t e = s + ed->lines[line].len;
    if (off > e) off = e;
    int col = 0;
    for (size_t p = s; p < off; p++) {
        unsigned char c = (unsigned char)ed->data[p];
        if (c == '\t') col += 4 - (col % 4);
        else if (!is_cont(c)) col++;
    }
    return col;
}

int editor_line_cols(const Editor *ed, int line, size_t from, size_t to) {
    if (line < 0 || line >= ed->nlines) return 0;
    size_t s = ed->lines[line].start;
    size_t e = s + ed->lines[line].len;
    if (from < s) from = s;
    if (from > e) from = e;
    if (to < from) to = from;
    if (to > e) to = e;
    int c0 = 0, c1 = 0;
    for (size_t p = s; p < e; p++) {
        unsigned char c = (unsigned char)ed->data[p];
        int w = (c == '\t') ? 4 - (c0 % 4) : (is_cont(c) ? 0 : 1);
        if (p < from) c0 += w;
        if (p < to) c1 += w;
    }
    return c1 - c0;
}

size_t editor_offset_for_col(const Editor *ed, int line, int target_col) {
    if (line < 0) line = 0;
    if (line >= ed->nlines) line = ed->nlines - 1;
    if (line < 0) return 0;
    size_t s = ed->lines[line].start;
    size_t e = s + ed->lines[line].len;
    int col = 0;
    size_t p = s;
    if (target_col <= 0) return s;
    while (p < e) {
        if (col >= target_col) return p;
        unsigned char c = (unsigned char)ed->data[p];
        int w;
        size_t adv = 1;
        if (c == '\t') {
            w = 4 - (col % 4);
        } else if (is_cont(c)) {
            w = 0;
        } else {
            w = 1;
            adv = 1;
            while (p + adv < e && is_cont((unsigned char)ed->data[p + adv])) adv++;
        }
        if (col + w > target_col) return p;
        col += w;
        p += adv;
    }
    return e;
}

/* ------------------------------------------------------------------ */
/* Selection edits                                                     */
/* ------------------------------------------------------------------ */

static void delete_selection_raw(Editor *ed) {
    if (ed->cursor == ed->anchor) return;
    size_t a = editor_sel_start(ed);
    size_t b = editor_sel_end(ed);
    raw_delete(ed, a, b - a);
    ed->cursor = ed->anchor = a;
}

void editor_insert(Editor *ed, const char *s, size_t n) {
    if (!ed || !s || n == 0) return;
    undo_push(ed, 0);
    delete_selection_raw(ed);
    raw_insert(ed, ed->cursor, s, n);
    ed->cursor += n;
    ed->anchor = ed->cursor;
    finish_edit(ed);
}

void editor_type(Editor *ed, const char *bytes, size_t n) {
    if (!ed || !bytes || n == 0) return;
    int had_sel = ed->cursor != ed->anchor;
    undo_push(ed, had_sel ? 0 : 1);
    delete_selection_raw(ed);
    /* Typing a closing brace on a whitespace-only line dedents one level. */
    if (n == 1 && bytes[0] == '}' && brace_lang(ed->lang) && ed->cursor > 0) {
        int line = editor_line_of(ed, ed->cursor);
        size_t ls = ed->lines[line].start;
        size_t p = ed->cursor;
        while (p > ls && ed->data[p - 1] == ' ') p--;
        if (p == ls && ed->cursor > ls) {
            int rem = (int)(ed->cursor - ls);
            if (rem > 4) rem = 4;
            raw_delete(ed, ed->cursor - (size_t)rem, (size_t)rem);
            ed->cursor -= (size_t)rem;
        }
    }
    raw_insert(ed, ed->cursor, bytes, n);
    ed->cursor += n;
    ed->anchor = ed->cursor;
    finish_edit(ed);
}

static int brace_lang(LangKind lang) {
    switch (lang) {
    case LANG_C: case LANG_CPP: case LANG_JS: case LANG_TS: case LANG_RUST:
    case LANG_GO: case LANG_JAVA: case LANG_CSHARP: case LANG_JSON: case LANG_CSS:
        return 1;
    default:
        return 0;
    }
}

void editor_newline(Editor *ed) {
    if (!ed) return;
    undo_push(ed, 0);
    delete_selection_raw(ed);
    size_t pos = ed->cursor;
    int line = editor_line_of(ed, pos);
    size_t ls = ed->lines[line].start;
    char indent[128];
    size_t ilen = 0;
    while (ls + ilen < pos && ilen + 1 < sizeof(indent) &&
           (ed->data[ls + ilen] == ' ' || ed->data[ls + ilen] == '\t')) {
        indent[ilen] = ed->data[ls + ilen];
        ilen++;
    }
    char prev = 0;
    for (size_t p = pos; p > 0; p--) {
        char c = ed->data[p - 1];
        if (c == ' ' || c == '\t') continue;
        prev = c;
        break;
    }
    char next = pos < ed->len ? ed->data[pos] : '\0';
    int open_brace = (prev == '{');
    int extra = (open_brace && brace_lang(ed->lang)) ? 4 : 0;
    int close_after = (open_brace && next == '}' && brace_lang(ed->lang));
    char ins[512];
    size_t n = 0;
    ins[n++] = '\n';
    memcpy(ins + n, indent, ilen);
    n += ilen;
    for (int k = 0; k < extra; k++) ins[n++] = ' ';
    size_t cursor_back = 0;
    if (close_after) {
        ins[n++] = '\n';
        memcpy(ins + n, indent, ilen);
        n += ilen;
        cursor_back = ilen + 1;
    }
    raw_insert(ed, pos, ins, n);
    ed->cursor = pos + n - cursor_back;
    ed->anchor = ed->cursor;
    finish_edit(ed);
}

/* Indent / dedent line ranges. */
static size_t map_offset_dedent(size_t o, int count, const size_t *starts, const int *removed) {
    size_t prefix = 0;
    for (int i = 0; i < count; i++) {
        if (o >= starts[i]) {
            if (o <= starts[i] + (size_t)removed[i]) return starts[i] - prefix;
        } else {
            break;
        }
        prefix += (size_t)removed[i];
    }
    return o - prefix;
}

static size_t map_offset_indent(size_t o, int count, const size_t *starts) {
    size_t extra = 0;
    for (int i = 0; i < count; i++) {
        if (starts[i] <= o) extra += 4;
        else break;
    }
    return o + extra;
}

static void indent_lines(Editor *ed, int first, int last) {
    if (first < 0) first = 0;
    if (last >= ed->nlines) last = ed->nlines - 1;
    int count = last - first + 1;
    if (count <= 0) return;
    undo_push(ed, 0);
    size_t *starts = (size_t *)malloc((size_t)count * sizeof(size_t));
    if (!starts) return;
    for (int i = 0; i < count; i++) starts[i] = ed->lines[first + i].start;
    size_t old_cursor = ed->cursor, old_anchor = ed->anchor;
    for (int i = count - 1; i >= 0; i--) raw_insert(ed, starts[i], "    ", 4);
    ed->cursor = map_offset_indent(old_cursor, count, starts);
    ed->anchor = map_offset_indent(old_anchor, count, starts);
    free(starts);
    if (ed->cursor > ed->len) ed->cursor = ed->len;
    if (ed->anchor > ed->len) ed->anchor = ed->len;
    finish_edit(ed);
}

static void dedent_lines(Editor *ed, int first, int last) {
    if (first < 0) first = 0;
    if (last >= ed->nlines) last = ed->nlines - 1;
    int count = last - first + 1;
    if (count <= 0) return;
    size_t *starts = (size_t *)malloc((size_t)count * sizeof(size_t));
    int *removed = (int *)calloc((size_t)count, sizeof(int));
    if (!starts || !removed) { free(starts); free(removed); return; }
    for (int i = 0; i < count; i++) {
        size_t s = ed->lines[first + i].start;
        size_t e = s + ed->lines[first + i].len;
        starts[i] = s;
        int r = 0;
        if (s < e && ed->data[s] == '\t') r = 1;
        else while (s + (size_t)r < e && r < 4 && ed->data[s + (size_t)r] == ' ') r++;
        removed[i] = r;
    }
    int any = 0;
    for (int i = 0; i < count; i++) if (removed[i] > 0) any = 1;
    if (!any) { free(starts); free(removed); return; }
    undo_push(ed, 0);
    size_t old_cursor = ed->cursor, old_anchor = ed->anchor;
    for (int i = count - 1; i >= 0; i--) {
        if (removed[i] > 0) raw_delete(ed, starts[i], (size_t)removed[i]);
    }
    ed->cursor = map_offset_dedent(old_cursor, count, starts, removed);
    ed->anchor = map_offset_dedent(old_anchor, count, starts, removed);
    free(starts);
    free(removed);
    if (ed->cursor > ed->len) ed->cursor = ed->len;
    if (ed->anchor > ed->len) ed->anchor = ed->len;
    finish_edit(ed);
}

void editor_tab(Editor *ed, int shift) {
    if (!ed) return;
    if (ed->cursor == ed->anchor && !shift) {
        int col = editor_visual_col(ed, ed->cursor);
        int n = 4 - (col % 4);
        undo_push(ed, 0);
        delete_selection_raw(ed);
        for (int k = 0; k < n; k++) raw_insert(ed, ed->cursor, " ", 1);
        ed->cursor += (size_t)n;
        ed->anchor = ed->cursor;
        finish_edit(ed);
        return;
    }
    size_t s = editor_sel_start(ed);
    size_t e = editor_sel_end(ed);
    int first = editor_line_of(ed, s);
    int last;
    if (s == e) {
        first = last = editor_line_of(ed, ed->cursor);
    } else {
        last = editor_line_of(ed, e);
        if (e > s && e == ed->lines[last].start) last--;
        if (last < first) last = first;
    }
    if (shift) dedent_lines(ed, first, last);
    else indent_lines(ed, first, last);
}

void editor_backspace(Editor *ed) {
    if (!ed) return;
    if (ed->cursor != ed->anchor) {
        undo_push(ed, 0);
        delete_selection_raw(ed);
        finish_edit(ed);
        return;
    }
    if (ed->cursor == 0) return;
    undo_push(ed, 0);
    size_t pos = ed->cursor;
    int line = editor_line_of(ed, pos);
    size_t ls = ed->lines[line].start;
    /* Delete indentation in blocks of up to four spaces. */
    if (pos > ls) {
        int all_spaces = 1;
        for (size_t p = ls; p < pos; p++) {
            if (ed->data[p] != ' ') { all_spaces = 0; break; }
        }
        if (all_spaces) {
            int count = (int)(pos - ls);
            int n = count % 4;
            if (n == 0) n = 4;
            if (n > count) n = count;
            raw_delete(ed, pos - (size_t)n, (size_t)n);
            ed->cursor -= (size_t)n;
            ed->anchor = ed->cursor;
            finish_edit(ed);
            return;
        }
    }
    if (pos == ls) {
        /* Join with the previous line by deleting the newline. */
        raw_delete(ed, pos - 1, 1);
        ed->cursor = pos - 1;
    } else {
        size_t prev = utf8_prev(ed, pos);
        raw_delete(ed, prev, pos - prev);
        ed->cursor = prev;
    }
    ed->anchor = ed->cursor;
    finish_edit(ed);
}

void editor_delete(Editor *ed) {
    if (!ed) return;
    if (ed->cursor != ed->anchor) {
        undo_push(ed, 0);
        delete_selection_raw(ed);
        finish_edit(ed);
        return;
    }
    if (ed->cursor >= ed->len) return;
    undo_push(ed, 0);
    size_t next = utf8_next(ed, ed->cursor);
    raw_delete(ed, ed->cursor, next - ed->cursor);
    ed->anchor = ed->cursor;
    finish_edit(ed);
}

/* ------------------------------------------------------------------ */
/* Clipboard (internal to the running editor)                          */
/* ------------------------------------------------------------------ */

void editor_copy(Editor *ed) {
    if (!ed || ed->cursor == ed->anchor) return;
    size_t a = editor_sel_start(ed);
    size_t b = editor_sel_end(ed);
    size_t n = b - a;
    char *nc = (char *)realloc(g_clip, n + 1);
    if (!nc) return;
    g_clip = nc;
    memcpy(g_clip, ed->data + a, n);
    g_clip[n] = '\0';
    g_clip_len = n;
}

void editor_cut(Editor *ed) {
    if (!ed || ed->cursor == ed->anchor) return;
    editor_copy(ed);
    undo_push(ed, 0);
    delete_selection_raw(ed);
    finish_edit(ed);
}

void editor_paste(Editor *ed) {
    if (!ed || !g_clip || g_clip_len == 0) return;
    editor_insert(ed, g_clip, g_clip_len);
}

const char *editor_clipboard_data(size_t *len) {
    if (len) *len = g_clip_len;
    return g_clip;
}

int editor_has_clipboard(void) {
    return g_clip != NULL && g_clip_len > 0;
}

/* ------------------------------------------------------------------ */
/* Movement                                                            */
/* ------------------------------------------------------------------ */

static int word_char(unsigned char c) {
    return isalnum(c) || c == '_' || c >= 0x80;
}

static size_t word_left(const Editor *ed, size_t pos) {
    size_t p = pos;
    while (p > 0) {
        size_t q = utf8_prev(ed, p);
        unsigned char c = (unsigned char)ed->data[q];
        if (word_char(c)) break;
        if (c == '\n') return q + 1;
        p = q;
    }
    while (p > 0) {
        size_t q = utf8_prev(ed, p);
        unsigned char c = (unsigned char)ed->data[q];
        if (!word_char(c)) break;
        p = q;
    }
    return p;
}

static size_t word_right(const Editor *ed, size_t pos) {
    size_t p = pos;
    while (p < ed->len && !word_char((unsigned char)ed->data[p]) && ed->data[p] != '\n')
        p = utf8_next(ed, p);
    if (p < ed->len && ed->data[p] == '\n') return p + 1;
    while (p < ed->len && word_char((unsigned char)ed->data[p])) p = utf8_next(ed, p);
    return p;
}

static size_t smart_home(const Editor *ed, int line) {
    size_t s = ed->lines[line].start;
    size_t e = s + ed->lines[line].len;
    size_t p = s;
    while (p < e && (ed->data[p] == ' ' || ed->data[p] == '\t')) p++;
    if (ed->cursor != p) return p;
    return s;
}

static void set_cursor_move(Editor *ed, size_t old, size_t nc, int shift) {
    if (shift) {
        if (ed->anchor == old && nc != old) ed->anchor = old;
        ed->cursor = nc;
    } else {
        ed->cursor = nc;
        ed->anchor = nc;
    }
    if (ed->cursor > ed->len) ed->cursor = ed->len;
    if (ed->anchor > ed->len) ed->anchor = ed->len;
    ed->coalesce = 0;
}

void editor_move(Editor *ed, int move, int shift, int ctrl, int page_rows) {
    if (!ed) return;
    size_t old = ed->cursor;
    size_t nc = old;
    int keep_pref = 0;
    switch (move) {
    case ED_MOVE_LEFT:
        nc = ctrl ? word_left(ed, old) : utf8_prev(ed, old);
        break;
    case ED_MOVE_RIGHT:
        nc = ctrl ? word_right(ed, old) : utf8_next(ed, old);
        break;
    case ED_MOVE_UP:
    case ED_MOVE_DOWN:
    case ED_MOVE_PAGEUP:
    case ED_MOVE_PAGEDOWN: {
        int line = editor_line_of(ed, old);
        int col = ed->preferred_col >= 0 ? ed->preferred_col : editor_visual_col(ed, old);
        int delta = 0;
        if (move == ED_MOVE_UP) delta = -1;
        else if (move == ED_MOVE_DOWN) delta = 1;
        else {
            int rows = page_rows > 2 ? page_rows - 1 : 1;
            delta = (move == ED_MOVE_PAGEUP) ? -rows : rows;
        }
        int tl = line + delta;
        if (tl < 0) tl = 0;
        if (tl >= ed->nlines) tl = ed->nlines - 1;
        nc = editor_offset_for_col(ed, tl, col);
        ed->preferred_col = col;
        keep_pref = 1;
        break;
    }
    case ED_MOVE_HOME:
        if (ctrl) nc = 0;
        else nc = smart_home(ed, editor_line_of(ed, old));
        break;
    case ED_MOVE_END:
        if (ctrl) nc = ed->len;
        else nc = editor_line_end(ed, editor_line_of(ed, old));
        break;
    case ED_MOVE_DOC_HOME:
        nc = 0;
        break;
    case ED_MOVE_DOC_END:
        nc = ed->len;
        break;
    default:
        return;
    }
    set_cursor_move(ed, old, nc, shift);
    if (!keep_pref) ed->preferred_col = -1;
}

void editor_set_cursor(Editor *ed, size_t off, int shift) {
    if (!ed) return;
    if (off > ed->len) off = ed->len;
    size_t old = ed->cursor;
    set_cursor_move(ed, old, off, shift);
    ed->preferred_col = -1;
}
