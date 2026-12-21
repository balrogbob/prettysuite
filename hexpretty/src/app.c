/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - hexpretty: read-only-by-default hex viewer/editor with patch undo, search, goto, annotations. */
#define _GNU_SOURCE
#include "app.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define XK_BackSpace 0xFF08u
#define XK_Escape    0xFF1Bu
#define XK_Home      0xFF50u
#define XK_Left      0xFF51u
#define XK_Up        0xFF52u
#define XK_Right     0xFF53u
#define XK_Down      0xFF54u
#define XK_PageUp    0xFF55u
#define XK_PageDown  0xFF56u
#define XK_End       0xFF57u
#define XK_F3        0xFFC0u

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static int cb_close(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);
static void pick_cb(PuiApp *ui, char **paths, int count);
static void discard_cb(PuiApp *ui, int yes);
static void goto_cb(PuiApp *ui, const char *text);
static void find_cb(PuiApp *ui, const char *text);
static void annot_cb(PuiApp *ui, const char *text);

static void request_action(App *s, PuiApp *ui, int kind);
static void run_action(App *s, PuiApp *ui, int kind);
static void open_file_picker(App *s, PuiApp *ui);
static void do_revert(App *s, PuiApp *ui);
static void do_save(App *s, PuiApp *ui);
static void toggle_edit_mode(App *s, PuiApp *ui);
static void open_goto_prompt(App *s, PuiApp *ui);
static void open_find_prompt(App *s, PuiApp *ui);
static void open_annot_prompt(App *s, PuiApp *ui);
static void do_find_next(App *s, PuiApp *ui);
static void do_undo(App *s, PuiApp *ui);
static void do_redo(App *s, PuiApp *ui);

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static void copy_trim(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) src = "";
    while (*src && isspace((unsigned char)*src)) src++;
    size_t n = strlen(src);
    while (n > 0 && isspace((unsigned char)src[n - 1])) n--;
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

void hp_set_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[360];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void hp_show_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title, msg ? msg : "Unknown error", "OK", 0, NULL);
}

void hp_update_labels(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    const char *name = s->have_file ? pc_basename(s->path) : "no file";
    char chip[300];
    snprintf(chip, sizeof(chip), "%s%s", name, s->dirty ? " *" : "");
    pui_set_chip(ui, "%s", chip);
    pui_set_title(ui, "hexpretty \xE2\x80\x94 %s", chip);
}

void hp_update_status_right(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    char buf[240];
    if (!s->have_file) {
        snprintf(buf, sizeof(buf), "no file");
    } else {
        const char *mode = s->edit_mode ? "EDIT" : "read-only";
        if (s->dirty) {
            char tmp[24];
            snprintf(tmp, sizeof(tmp), "%s *", mode);
            if (s->len == 0) snprintf(buf, sizeof(buf), "%s \xC2\xB7 empty file", tmp);
            else snprintf(buf, sizeof(buf), "%s \xC2\xB7 %zu bytes \xC2\xB7 offset 0x%08zX",
                          tmp, s->len, s->cursor);
        } else {
            if (s->len == 0) snprintf(buf, sizeof(buf), "%s \xC2\xB7 empty file", mode);
            else snprintf(buf, sizeof(buf), "%s \xC2\xB7 %zu bytes \xC2\xB7 offset 0x%08zX",
                          mode, s->len, s->cursor);
        }
    }
    pui_set_status_right(ui, "%s", buf);
}

static int parse_offset(const char *text, size_t *out)
{
    char buf[128];
    copy_trim(buf, sizeof(buf), text);
    if (!buf[0]) return -1;
    const char *p = buf;
    int base = 10;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { base = 16; p += 2; }
    if (!p[0]) return -1;
    for (const char *q = p; *q; q++) {
        if (base == 10) { if (!isdigit((unsigned char)*q)) return -1; }
        else if (!isxdigit((unsigned char)*q)) return -1;
    }
    errno = 0;
    char *end = NULL;
    unsigned long long v = strtoull(p, &end, base);
    if (errno || !end || *end || v > (unsigned long long)SIZE_MAX) return -1;
    *out = (size_t)v;
    return 0;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Parse hex bytes with optional separators / 0x prefixes, or quoted text. */
static int parse_pattern(const char *in, uint8_t *out, int cap, int *out_len)
{
    *out_len = 0;
    if (!in) return -1;
    const char *p = in;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == '"') {
        const char *q = p + 1;
        const char *close = NULL;
        for (const char *s = q; *s; s++) if (*s == '"') { close = s; break; }
        if (!close) return -1;
        for (const char *s = close + 1; *s; s++) if (!isspace((unsigned char)*s)) return -1;
        int n = (int)(close - q);
        if (n < 1 || n > cap) return -1;
        memcpy(out, q, (size_t)n);
        *out_len = n;
        return 0;
    }
    int n = 0, hi = -1, need_digit = 0;
    while (*p) {
        unsigned char c = (unsigned char)*p;
        if (isspace(c) || c == ',' || c == ':' || c == '_') {
            if (need_digit) return -1;
            p++;
            continue;
        }
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
            if (need_digit) return -1;
            need_digit = 1;
            p += 2;
            continue;
        }
        int d = hexval(c);
        if (d < 0) return -1;
        need_digit = 0;
        p++;
        if (hi < 0) hi = d;
        else {
            if (n >= cap) return -1;
            out[n++] = (uint8_t)((hi << 4) | d);
            hi = -1;
        }
    }
    if (hi >= 0 || n == 0 || need_digit) return -1;
    *out_len = n;
    return 0;
}

static int resolve_path(const char *in, char *out, size_t cap, char *err, size_t errcap)
{
    char trimmed[HP_PATH_MAX * 2];
    copy_trim(trimmed, sizeof(trimmed), in);
    if (!trimmed[0]) { snprintf(err, errcap, "No file path given"); return -1; }
    char expanded[HP_PATH_MAX * 2];
    if (trimmed[0] == '~' && (trimmed[1] == '\0' || trimmed[1] == '/' || trimmed[1] == '\\')) {
        const char *rest = trimmed + 1;
        while (*rest == '/' || *rest == '\\') rest++;
        if (*rest) {
            if (pc_path_join(expanded, sizeof(expanded), pc_home_dir(), rest) != 0) {
                snprintf(err, errcap, "Path is too long");
                return -1;
            }
        } else {
            snprintf(expanded, sizeof(expanded), "%s", pc_home_dir());
        }
    } else {
        if (snprintf(expanded, sizeof(expanded), "%s", trimmed) >= (int)sizeof(expanded)) {
            snprintf(err, errcap, "Path is too long");
            return -1;
        }
    }
    char abs[HP_PATH_MAX * 2];
    if (pc_path_abs(expanded, abs, sizeof(abs)) != 0) {
        snprintf(err, errcap, "Path is too long");
        return -1;
    }
    pc_path_slashes(abs);
    char real[HP_PATH_MAX * 2];
    if (realpath(abs, real)) {
        pc_path_slashes(real);
        size_t rl = strlen(real);
        if (rl >= cap) { snprintf(err, errcap, "Path is too long"); return -1; }
        memcpy(out, real, rl + 1u);
    } else {
        size_t al = strlen(abs);
        if (al >= cap) { snprintf(err, errcap, "Path is too long"); return -1; }
        memcpy(out, abs, al + 1u);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */

static void clear_edits(App *s)
{
    s->edit_count = 0;
    s->edit_pos = 0;
}

static void clear_annotations(App *s)
{
    for (int i = 0; i < s->annot_count; i++) free(s->annots[i].note);
    s->annot_count = 0;
}

static void clear_pattern(App *s)
{
    free(s->pattern);
    s->pattern = NULL;
    s->pat_len = 0;
    s->have_pat = 0;
    s->pat_input[0] = '\0';
    s->find_active = 0;
    s->find_off = 0;
    s->find_len = 0;
    s->last_find_pos = 0;
}

static int annot_set(App *s, size_t off, const char *note)
{
    int idx = -1;
    for (int i = 0; i < s->annot_count; i++)
        if (s->annots[i].offset == off) { idx = i; break; }
    if (!note) note = "";
    while (*note && isspace((unsigned char)*note)) note++;
    size_t n = strlen(note);
    while (n > 0 && isspace((unsigned char)note[n - 1])) n--;
    if (n == 0) {
        if (idx >= 0) {
            free(s->annots[idx].note);
            memmove(&s->annots[idx], &s->annots[idx + 1],
                    (size_t)(s->annot_count - idx - 1) * sizeof(HpAnnot));
            s->annot_count--;
        }
        return 0;
    }
    char *copy = pc_strndup(note, n);
    if (!copy) return -1;
    if (idx >= 0) {
        free(s->annots[idx].note);
        s->annots[idx].note = copy;
        return 0;
    }
    if (s->annot_count >= s->annot_cap) {
        int nc = s->annot_cap ? s->annot_cap * 2 : 8;
        HpAnnot *na = (HpAnnot *)realloc(s->annots, (size_t)nc * sizeof(HpAnnot));
        if (!na) { free(copy); return -1; }
        s->annots = na;
        s->annot_cap = nc;
    }
    int pos = 0;
    while (pos < s->annot_count && s->annots[pos].offset < off) pos++;
    memmove(&s->annots[pos + 1], &s->annots[pos],
            (size_t)(s->annot_count - pos) * sizeof(HpAnnot));
    s->annots[pos].offset = off;
    s->annots[pos].note = copy;
    s->annot_count++;
    return 0;
}

static int load_file_into(App *s, const char *input, char *err, size_t errcap)
{
    char path[HP_PATH_MAX];
    if (resolve_path(input, path, sizeof(path), err, errcap) != 0) return -1;
    if (!pc_is_file(path)) {
        FILE *probe = fopen(path, "rb");
        if (!probe) snprintf(err, errcap, "Cannot open %.350s: %.120s", path, strerror(errno));
        else {
            fclose(probe);
            snprintf(err, errcap, "Not a regular file: %.400s", path);
        }
        return -1;
    }
    size_t len = 0;
    unsigned char *data = pc_read_file(path, HP_MAX_FILE, &len, err, errcap);
    if (!data) {
        if (!err[0]) snprintf(err, errcap, "Cannot read %.400s", path);
        return -1;
    }
    if (len == 0) data[0] = '\0';
    long long mt = pc_file_mtime(path);
    clear_edits(s);
    clear_annotations(s);
    clear_pattern(s);
    free(s->data);
    s->data = data;
    s->len = len;
    s->have_file = 1;
    snprintf(s->path, sizeof(s->path), "%s", path);
    s->mtime = mt;
    s->dirty = 0;
    s->edit_mode = 0;
    s->pending_nibble = -1;
    s->annot_off = 0;
    s->cursor = 0;
    s->scroll = 0;
    return 0;
}

static void ensure_cursor_visible(App *s)
{
    if (!s->have_file || s->len == 0) return;
    int row = (int)(s->cursor / HP_ROW_BYTES);
    int nrows = (int)((s->len + HP_ROW_BYTES - 1u) / HP_ROW_BYTES);
    int vis = s->rows_visible > 0 ? s->rows_visible : 1;
    if (row < s->scroll) s->scroll = row;
    if (row >= s->scroll + vis) s->scroll = row - vis + 1;
    int max = nrows > vis ? nrows - vis : 0;
    if (s->scroll < 0) s->scroll = 0;
    if (s->scroll > max) s->scroll = max;
}

static int apply_edit(App *s, size_t off, uint8_t newv)
{
    if (!s->have_file || off >= s->len) return 0;
    uint8_t oldv = s->data[off];
    if (oldv == newv) return 0;
    if (s->edit_pos < s->edit_count) s->edit_count = s->edit_pos;
    if (s->edit_count >= HP_MAX_EDITS) {
        memmove(&s->edits[0], &s->edits[1], (size_t)(HP_MAX_EDITS - 1) * sizeof(HpEdit));
        s->edit_count = HP_MAX_EDITS - 1;
        if (s->edit_pos > s->edit_count) s->edit_pos = s->edit_count;
    }
    if (s->edit_count >= s->edit_cap) {
        int nc = s->edit_cap ? s->edit_cap * 2 : 64;
        if (nc > HP_MAX_EDITS) nc = HP_MAX_EDITS;
        HpEdit *ne = (HpEdit *)realloc(s->edits, (size_t)nc * sizeof(HpEdit));
        if (!ne) return -1;
        s->edits = ne;
        s->edit_cap = nc;
    }
    s->edits[s->edit_count].offset = off;
    s->edits[s->edit_count].oldv = oldv;
    s->edits[s->edit_count].newv = newv;
    s->edit_count++;
    s->edit_pos = s->edit_count;
    s->data[off] = newv;
    s->dirty = 1;
    s->find_active = 0;
    return 1;
}

static void do_undo(App *s, PuiApp *ui)
{
    if (s->edit_pos <= 0) { hp_set_status(ui, 2.2, "Nothing to undo"); return; }
    HpEdit e = s->edits[--s->edit_pos];
    if (e.offset < s->len) s->data[e.offset] = e.oldv;
    s->dirty = 1;
    s->cursor = e.offset < s->len ? e.offset : 0;
    s->pending_nibble = -1;
    s->find_active = 0;
    ensure_cursor_visible(s);
    hp_update_labels(s, ui);
    hp_update_status_right(s, ui);
    hp_set_status(ui, 2.5, "Undo: 0x%02X restored at 0x%08zX", e.oldv, e.offset);
    pui_mark_dirty(ui);
}

static void do_redo(App *s, PuiApp *ui)
{
    if (s->edit_pos >= s->edit_count) { hp_set_status(ui, 2.2, "Nothing to redo"); return; }
    HpEdit e = s->edits[s->edit_pos++];
    if (e.offset < s->len) s->data[e.offset] = e.newv;
    s->dirty = 1;
    s->cursor = e.offset < s->len ? e.offset : 0;
    s->pending_nibble = -1;
    s->find_active = 0;
    ensure_cursor_visible(s);
    hp_update_labels(s, ui);
    hp_update_status_right(s, ui);
    hp_set_status(ui, 2.5, "Redo: 0x%02X written at 0x%08zX", e.newv, e.offset);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Actions and prompts                                                 */
/* ------------------------------------------------------------------ */

static void request_action(App *s, PuiApp *ui, int kind)
{
    if (s->dirty) {
        s->pending_kind = kind;
        pui_confirm_open(ui, "Discard unsaved changes?",
                         "The file has unsaved byte edits. Continue and discard them?",
                         "Discard", 1, discard_cb);
    } else {
        run_action(s, ui, kind);
    }
}

static void run_action(App *s, PuiApp *ui, int kind)
{
    switch (kind) {
    case HP_PEND_CLOSE: pui_close(ui); break;
    case HP_PEND_OPEN_PICK: open_file_picker(s, ui); break;
    case HP_PEND_REVERT: do_revert(s, ui); break;
    default: break;
    }
}

static void discard_cb(PuiApp *ui, int yes)
{
    App *s = (App *)ui->user;
    int kind = s->pending_kind;
    s->pending_kind = HP_PEND_NONE;
    if (!yes) return;
    run_action(s, ui, kind);
}

static void open_file_picker(App *s, PuiApp *ui)
{
    char start[HP_PATH_MAX] = ".";
    if (s->have_file && s->path[0]) {
        char d[HP_PATH_MAX];
        pc_dirname(s->path, d, sizeof(d));
        if (d[0] && pc_dir_exists(d)) snprintf(start, sizeof(start), "%s", d);
    }
    pui_picker_open(ui, "Open file", start, PUI_PICK_OPEN, "", pick_cb);
}

static void pick_cb(PuiApp *ui, char **paths, int count)
{
    App *s = (App *)ui->user;
    if (count <= 0 || !paths || !paths[0]) return;
    char err[512] = "";
    if (load_file_into(s, paths[0], err, sizeof(err)) != 0) {
        hp_show_error(ui, "Cannot open file", err);
        return;
    }
    hp_update_labels(s, ui);
    hp_update_status_right(s, ui);
    hp_set_status(ui, 4.0, "Opened %s (%zu bytes)", s->path, s->len);
    pui_mark_dirty(ui);
}

static void do_revert(App *s, PuiApp *ui)
{
    if (!s->have_file) { hp_set_status(ui, 2.2, "No file open"); return; }
    char err[512] = "";
    if (load_file_into(s, s->path, err, sizeof(err)) != 0) {
        hp_show_error(ui, "Cannot revert file", err);
        return;
    }
    hp_update_labels(s, ui);
    hp_update_status_right(s, ui);
    hp_set_status(ui, 3.0, "Reverted to disk version (%zu bytes)", s->len);
    pui_mark_dirty(ui);
}

static void do_save(App *s, PuiApp *ui)
{
    if (!s->have_file) { hp_set_status(ui, 2.2, "No file open"); return; }
    if (!s->dirty) { hp_set_status(ui, 2.2, "No changes to save"); return; }
    char err[512] = "";
    if (pc_write_file_atomic(s->path, s->data, s->len, err, sizeof(err)) != 0) {
        hp_show_error(ui, "Cannot save file", err);
        return;
    }
    s->dirty = 0;
    s->pending_nibble = -1;
    hp_update_labels(s, ui);
    hp_update_status_right(s, ui);
    hp_set_status(ui, 4.0, "Saved %s (%zu bytes)", s->path, s->len);
    pui_mark_dirty(ui);
}

static void toggle_edit_mode(App *s, PuiApp *ui)
{
    if (!s->have_file) { hp_set_status(ui, 2.2, "Open a file first"); return; }
    if (s->len == 0) { hp_set_status(ui, 2.5, "Empty file has no bytes to edit"); return; }
    s->edit_mode = !s->edit_mode;
    s->pending_nibble = -1;
    hp_update_status_right(s, ui);
    if (s->edit_mode)
        hp_set_status(ui, 3.5, "Edit mode: type two hex digits to patch the byte at the cursor");
    else
        hp_set_status(ui, 3.0, "Read-only mode");
    pui_mark_dirty(ui);
}

static void open_goto_prompt(App *s, PuiApp *ui)
{
    if (!s->have_file) { hp_set_status(ui, 2.2, "Open a file first"); return; }
    if (s->len == 0) { hp_set_status(ui, 2.5, "Empty file has no offsets"); return; }
    char initial[32];
    snprintf(initial, sizeof(initial), "0x%08zX", s->cursor);
    pui_prompt_open(ui, "Go to offset", initial,
                    "Decimal or 0x-prefixed hex (e.g. 64 or 0x40) \xC2\xB7 Esc cancel", goto_cb);
}

static void goto_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    if (!s->have_file || s->len == 0) return;
    size_t off = 0;
    if (parse_offset(text, &off) != 0) {
        hp_show_error(ui, "Invalid offset", "Enter a decimal offset or 0x-prefixed hexadecimal offset.");
        return;
    }
    if (off >= s->len) off = s->len - 1;
    s->cursor = off;
    s->pending_nibble = -1;
    s->find_active = 0;
    ensure_cursor_visible(s);
    hp_update_status_right(s, ui);
    hp_set_status(ui, 2.5, "Offset 0x%08zX", s->cursor);
    pui_mark_dirty(ui);
}

static void open_find_prompt(App *s, PuiApp *ui)
{
    if (!s->have_file) { hp_set_status(ui, 2.2, "Open a file first"); return; }
    if (s->len == 0) { hp_set_status(ui, 2.5, "Empty file has no bytes to search"); return; }
    pui_prompt_open(ui, "Find bytes", s->pat_input,
                    "Hex bytes (89 50 4E 47) or quoted text (\"hello\") \xC2\xB7 Esc cancel", find_cb);
}

static void find_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    uint8_t pat[HP_MAX_PATTERN];
    int plen = 0;
    if (parse_pattern(text, pat, HP_MAX_PATTERN, &plen) != 0) {
        hp_show_error(ui, "Invalid pattern",
                      "Use hex bytes such as 89 50 4E 47, or quoted text such as \"hello\".");
        return;
    }
    uint8_t *copy = (uint8_t *)malloc((size_t)plen);
    if (!copy) { hp_show_error(ui, "Out of memory", "Could not store the search pattern."); return; }
    memcpy(copy, pat, (size_t)plen);
    free(s->pattern);
    s->pattern = copy;
    s->pat_len = plen;
    s->have_pat = 1;
    char trimmed[600];
    copy_trim(trimmed, sizeof(trimmed), text);
    snprintf(s->pat_input, sizeof(s->pat_input), "%s", trimmed);

    size_t found = SIZE_MAX;
    /* Search the whole file from the cursor, wrapping once. */
    if (!s->have_file || s->len < (size_t)plen) {
        s->find_active = 0;
        hp_set_status(ui, 3.0, "Pattern not found");
        pui_mark_dirty(ui);
        return;
    }
    size_t maxoff = s->len - (size_t)plen;
    size_t start = s->cursor < s->len ? s->cursor : 0;
    uint8_t first = s->pattern[0];
    for (int pass = 0; pass < 2 && found == SIZE_MAX; pass++) {
        size_t a = pass == 0 ? start : 0;
        size_t b = pass == 0 ? maxoff : (start > 0 ? (start - 1 < maxoff ? start - 1 : maxoff) : 0);
        if (pass == 1 && start == 0) break;
        if (a > b) continue;
        for (size_t i = a; i <= b; i++) {
            const uint8_t *p = (const uint8_t *)memchr(s->data + i, first, (b - i) + 1u);
            if (!p) break;
            i = (size_t)(p - s->data);
            if (memcmp(p, s->pattern, (size_t)plen) == 0) { found = i; break; }
        }
    }
    if (found != SIZE_MAX) {
        s->cursor = found;
        s->find_active = 1;
        s->find_off = found;
        s->find_len = plen;
        s->last_find_pos = found;
        s->pending_nibble = -1;
        ensure_cursor_visible(s);
        hp_update_status_right(s, ui);
        hp_set_status(ui, 3.5, "Found at 0x%08zX (%d bytes)", found, plen);
    } else {
        s->find_active = 0;
        hp_set_status(ui, 3.0, "Pattern not found");
    }
    pui_mark_dirty(ui);
}

static void do_find_next(App *s, PuiApp *ui)
{
    if (!s->have_file || !s->have_pat || s->pat_len <= 0) {
        hp_set_status(ui, 2.2, "No search pattern (Ctrl+F finds)");
        return;
    }
    if (s->len < (size_t)s->pat_len) {
        s->find_active = 0;
        hp_set_status(ui, 2.5, "Pattern not found");
        pui_mark_dirty(ui);
        return;
    }
    size_t start = s->last_find_pos + 1u;
    if (start >= s->len) start = 0;
    size_t maxoff = s->len - (size_t)s->pat_len;
    size_t found = SIZE_MAX;
    uint8_t first = s->pattern[0];
    for (int pass = 0; pass < 2 && found == SIZE_MAX; pass++) {
        size_t a = pass == 0 ? start : 0;
        size_t b = pass == 0 ? maxoff : (start > 0 ? (start - 1 < maxoff ? start - 1 : maxoff) : 0);
        if (pass == 1 && start == 0) break;
        if (a > b) continue;
        for (size_t i = a; i <= b; i++) {
            const uint8_t *p = (const uint8_t *)memchr(s->data + i, first, (b - i) + 1u);
            if (!p) break;
            i = (size_t)(p - s->data);
            if (memcmp(p, s->pattern, (size_t)s->pat_len) == 0) { found = i; break; }
        }
    }
    if (found != SIZE_MAX) {
        s->cursor = found;
        s->find_active = 1;
        s->find_off = found;
        s->find_len = s->pat_len;
        s->last_find_pos = found;
        s->pending_nibble = -1;
        ensure_cursor_visible(s);
        hp_update_status_right(s, ui);
        hp_set_status(ui, 3.0, "Found at 0x%08zX (%d bytes)", found, s->pat_len);
    } else {
        s->find_active = 0;
        hp_set_status(ui, 3.0, "Pattern not found");
    }
    pui_mark_dirty(ui);
}

static void open_annot_prompt(App *s, PuiApp *ui)
{
    if (!s->have_file) { hp_set_status(ui, 2.2, "Open a file first"); return; }
    if (s->len == 0) { hp_set_status(ui, 2.5, "Empty file has no byte to annotate"); return; }
    s->annot_off = s->cursor;
    const char *initial = "";
    for (int i = 0; i < s->annot_count; i++)
        if (s->annots[i].offset == s->annot_off) { initial = s->annots[i].note; break; }
    char title[64];
    snprintf(title, sizeof(title), "Annotate 0x%08zX", s->annot_off);
    pui_prompt_open(ui, title, initial,
                    "Label for this offset; leave empty to remove \xC2\xB7 Esc cancel", annot_cb);
}

static void annot_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    size_t off = s->annot_off;
    if (annot_set(s, off, text) != 0) {
        hp_show_error(ui, "Out of memory", "Could not store the annotation.");
        return;
    }
    int exists = 0;
    for (int i = 0; i < s->annot_count; i++)
        if (s->annots[i].offset == off) { exists = 1; break; }
    if (exists) hp_set_status(ui, 3.0, "Annotation set at 0x%08zX", off);
    else hp_set_status(ui, 2.5, "Annotation removed at 0x%08zX", off);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Input                                                               */
/* ------------------------------------------------------------------ */

static void cb_draw(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (s) hp_draw(s, ui);
}

static void feed_nibble(App *s, PuiApp *ui, int nib)
{
    if (!s->edit_mode || !s->have_file || s->len == 0 || s->cursor >= s->len) return;
    if (s->pending_nibble < 0) {
        s->pending_nibble = nib;
        hp_set_status(ui, 2.0, "High nibble %X \xE2\x80\x94 type low nibble", nib);
        pui_mark_dirty(ui);
        return;
    }
    uint8_t val = (uint8_t)(((s->pending_nibble & 0xF) << 4) | (nib & 0xF));
    size_t off = s->cursor;
    int rc = apply_edit(s, off, val);
    s->pending_nibble = -1;
    if (off + 1u < s->len) s->cursor = off + 1u;
    ensure_cursor_visible(s);
    hp_update_labels(s, ui);
    hp_update_status_right(s, ui);
    if (rc > 0) hp_set_status(ui, 2.5, "Wrote 0x%02X at 0x%08zX", val, off);
    else if (rc == 0) hp_set_status(ui, 2.0, "Byte unchanged at 0x%08zX", off);
    else hp_set_status(ui, 3.0, "Out of memory for undo");
    pui_mark_dirty(ui);
}

static void key_move(App *s, PuiApp *ui, unsigned int keysym)
{
    if (!s->have_file || s->len == 0) return;
    size_t c = s->cursor;
    size_t page = (size_t)(s->rows_visible > 1 ? s->rows_visible - 1 : 1) * HP_ROW_BYTES;
    switch (keysym) {
    case XK_Left: if (c > 0) c--; break;
    case XK_Right: if (c + 1u < s->len) c++; break;
    case XK_Up: if (c >= HP_ROW_BYTES) c -= HP_ROW_BYTES; break;
    case XK_Down:
        if (c + HP_ROW_BYTES < s->len) c += HP_ROW_BYTES;
        else c = s->len - 1u;
        break;
    case XK_PageUp:
        c = c > page ? c - page : 0;
        break;
    case XK_PageDown:
        c = c + page < s->len ? c + page : s->len - 1u;
        break;
    case XK_Home:
        c -= c % HP_ROW_BYTES;
        break;
    case XK_End: {
        size_t base = c - (c % HP_ROW_BYTES);
        c = base + HP_ROW_BYTES - 1u;
        if (c >= s->len) c = s->len - 1u;
        break;
    }
    default:
        return;
    }
    if (c >= s->len) c = s->len - 1u;
    s->cursor = c;
    s->pending_nibble = -1;
    s->find_active = 0;
    ensure_cursor_visible(s);
    hp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    App *s = (App *)ui->user;
    if (!s) return;
    hp_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl && (keysym == XK_Home || keysym == XK_End)) {
        if (s->have_file && s->len > 0) {
            s->cursor = keysym == XK_Home ? 0 : s->len - 1u;
            s->pending_nibble = -1;
            s->find_active = 0;
            ensure_cursor_visible(s);
            hp_update_status_right(s, ui);
            pui_mark_dirty(ui);
        }
        return;
    }
    if (ctrl) {
        switch (k) {
        case 'o': request_action(s, ui, HP_PEND_OPEN_PICK); break;
        case 'r':
            if (s->have_file) request_action(s, ui, HP_PEND_REVERT);
            else hp_set_status(ui, 2.2, "No file open");
            break;
        case 's': do_save(s, ui); break;
        case 'e': toggle_edit_mode(s, ui); break;
        case 'g': open_goto_prompt(s, ui); break;
        case 'f': open_find_prompt(s, ui); break;
        case 'b': open_annot_prompt(s, ui); break;
        case 'z': if (shift) do_redo(s, ui); else do_undo(s, ui); break;
        case 'y': do_redo(s, ui); break;
        case 'q':
            if (s->dirty) request_action(s, ui, HP_PEND_CLOSE);
            else pui_close(ui);
            break;
        default: break;
        }
        return;
    }

    if (keysym == XK_Escape) {
        if (s->pending_nibble >= 0) {
            s->pending_nibble = -1;
            hp_set_status(ui, 2.0, "Nibble cancelled");
            pui_mark_dirty(ui);
        } else if (s->edit_mode) {
            toggle_edit_mode(s, ui);
        } else if (s->find_active) {
            s->find_active = 0;
            pui_mark_dirty(ui);
        }
        return;
    }
    if (keysym == XK_F3) { do_find_next(s, ui); return; }
    if (keysym == XK_BackSpace) {
        if (s->edit_mode) {
            if (s->pending_nibble >= 0) s->pending_nibble = -1;
            else if (s->cursor > 0) s->cursor--;
            if (s->have_file && s->len > 0) {
                s->find_active = 0;
                ensure_cursor_visible(s);
                hp_update_status_right(s, ui);
            }
            pui_mark_dirty(ui);
        }
        return;
    }
    if (keysym == XK_Left || keysym == XK_Right || keysym == XK_Up || keysym == XK_Down ||
        keysym == XK_PageUp || keysym == XK_PageDown || keysym == XK_Home || keysym == XK_End) {
        key_move(s, ui, keysym);
        return;
    }
    if (s->edit_mode) {
        int d = hexval((int)keysym);
        if (d >= 0) feed_nibble(s, ui, d);
    }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    App *s = (App *)ui->user;
    if (!s || button != 1) return;
    hp_layout(s, ui);
    PuiRect card = s->card;
    if ((float)x < card.x || (float)x >= card.x + card.w ||
        (float)y < card.y || (float)y >= card.y + card.h) return;

    struct { PuiRect r; int act; } tb[] = {
        { s->r_edit, 1 }, { s->r_undo, 2 }, { s->r_redo, 3 }, { s->r_goto, 4 },
        { s->r_find, 5 }, { s->r_next, 6 }, { s->r_annot, 7 }
    };
    for (size_t i = 0; i < sizeof(tb) / sizeof(tb[0]); i++) {
        if ((float)x < tb[i].r.x || (float)x >= tb[i].r.x + tb[i].r.w ||
            (float)y < tb[i].r.y || (float)y >= tb[i].r.y + tb[i].r.h) continue;
        switch (tb[i].act) {
        case 1: toggle_edit_mode(s, ui); break;
        case 2: do_undo(s, ui); break;
        case 3: do_redo(s, ui); break;
        case 4: open_goto_prompt(s, ui); break;
        case 5: open_find_prompt(s, ui); break;
        case 6: do_find_next(s, ui); break;
        case 7: open_annot_prompt(s, ui); break;
        default: break;
        }
        return;
    }
    if ((float)y >= card.y + 10.0f && (float)y < card.y + 40.0f) return;

    if (!s->have_file || s->len == 0) return;
    PuiRect hp = s->hex_panel;
    if ((float)x < hp.x || (float)x >= hp.x + hp.w ||
        (float)y < s->rows_y || (float)y >= hp.y + hp.h) return;
    int j = (int)floorf(((float)y - s->rows_y) / HP_ROW_H);
    int row = s->scroll + j;
    size_t nrows = (s->len + HP_ROW_BYTES - 1u) / HP_ROW_BYTES;
    if (j < 0 || j >= s->rows_visible || row < 0 || (size_t)row >= nrows) return;
    int col = -1;
    if ((float)x >= s->col_ascii_x - 3.0f &&
        (float)x < s->col_ascii_x + (float)HP_ROW_BYTES * s->col_ascii_step + 3.0f) {
        col = (int)floorf(((float)x - s->col_ascii_x) / s->col_ascii_step);
    } else if ((float)x >= s->col_hex_x - 3.0f &&
               (float)x < s->col_hex_x + (float)HP_ROW_BYTES * s->col_hex_step) {
        col = (int)floorf(((float)x - s->col_hex_x) / s->col_hex_step);
    } else if ((float)x >= hp.x && (float)x < s->col_hex_x - 3.0f) {
        col = 0;
    }
    if (col < 0) return;
    if (col >= HP_ROW_BYTES) col = HP_ROW_BYTES - 1;
    size_t target = (size_t)row * HP_ROW_BYTES + (size_t)col;
    if (target >= s->len) target = s->len - 1u;
    s->cursor = target;
    s->pending_nibble = -1;
    s->find_active = 0;
    ensure_cursor_visible(s);
    hp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)ui; (void)x; (void)y; (void)button;
}

static void cb_move(PuiApp *ui, int x, int y)
{
    App *s = (App *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    pui_mark_dirty(ui);
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)x; (void)y; (void)state;
    App *s = (App *)ui->user;
    if (!s || !s->have_file || s->len == 0) return;
    hp_layout(s, ui);
    size_t nrows = (s->len + HP_ROW_BYTES - 1u) / HP_ROW_BYTES;
    int maxscroll = nrows > (size_t)s->rows_visible ? (int)(nrows - (size_t)s->rows_visible) : 0;
    s->scroll += delta > 0 ? -3 : 3;
    if (s->scroll < 0) s->scroll = 0;
    if (s->scroll > maxscroll) s->scroll = maxscroll;
    pui_mark_dirty(ui);
}

static void cb_resize(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return;
    hp_layout(s, ui);
    ensure_cursor_visible(s);
    hp_update_status_right(s, ui);
}

static int cb_close(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return 0;
    if (s->dirty) {
        s->pending_kind = HP_PEND_CLOSE;
        pui_confirm_open(ui, "Discard unsaved changes?",
                         "The file has unsaved byte edits. Close and discard them?",
                         "Discard", 1, discard_cb);
        return 1;
    }
    return 0;
}

static void cb_button(PuiApp *ui, int id)
{
    App *s = (App *)ui->user;
    if (!s) return;
    if (id == HP_BTN_OPEN) request_action(s, ui, HP_PEND_OPEN_PICK);
    else if (id == HP_BTN_REVERT) {
        if (!s->have_file) hp_set_status(ui, 2.2, "No file open");
        else request_action(s, ui, HP_PEND_REVERT);
    } else if (id == HP_BTN_SAVE) {
        do_save(s, ui);
    }
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

static void print_help(void)
{
    printf(
"hexpretty - a small hex viewer/editor with byte-patch undo, search, goto and annotations\n"
"\n"
"Usage:\n"
"  hexpretty [options] [file]\n"
"\n"
"Options:\n"
"  --goto OFFSET         Move the cursor to OFFSET (decimal or 0x hex)\n"
"  --annotate OFF:TEXT   Add an annotation at OFF (repeatable; for docs/tests)\n"
"  --theme light|dark    Start in the given theme (default: light)\n"
"  --width N             Window width (default: 1280)\n"
"  --height N            Window height (default: 840)\n"
"  --render OUT.png      Render offscreen to a PNG and exit\n"
"  --version             Print the version\n"
"  --help                Show this help\n"
"\n"
"Keys:\n"
"  Arrows/PgUp/PgDn/Home/End   Move the byte cursor (Home/End = row edges)\n"
"  Ctrl+Home / Ctrl+End        File start / last byte\n"
"  Ctrl+E or Edit              Toggle read-only / edit mode (read-only by default)\n"
"  hex digits (0-9 A-F)        In edit mode: type two digits to patch the byte at the cursor\n"
"  Ctrl+Z / Ctrl+Y             Undo / redo byte patches\n"
"  Ctrl+G or Goto              Go to offset prompt (decimal or 0x hex)\n"
"  Ctrl+F or Find              Find hex bytes or quoted text\n"
"  F3 or Next                  Find the next occurrence, wrapping once\n"
"  Ctrl+B or Annotate          Add/replace/remove an annotation at the cursor\n"
"  Ctrl+S or Save              Atomically write patched bytes to disk\n"
"  Ctrl+R or Revert            Reload the file from disk (confirming if dirty)\n"
"  Ctrl+O or Open              Open another file with the shared picker\n"
"  Ctrl+Q                      Quit (confirming unsaved changes)\n"
"  Esc                         Cancel half-typed nibble / leave edit mode / clear match\n"
"  F2 / Ctrl+T                 Toggle light/dark theme\n"
"\n"
"Notes: files up to 32 MB are loaded in full. Editing only changes existing\n"
"bytes (no insert/delete). Annotations are in-memory helpers, not saved to the\n"
"file; they are cleared when another file is loaded or reverted. F3 repeats the\n"
"last Ctrl+F pattern. The inspector shows file metadata, cursor byte values and\n"
"little/big-endian 16/32/64-bit and f32 interpretations at the cursor.\n"
);
}

static void free_app(App *s)
{
    if (!s) return;
    free(s->data);
    free(s->edits);
    for (int i = 0; i < s->annot_count; i++) free(s->annots[i].note);
    free(s->annots);
    free(s->pattern);
    free(s);
}

int main(int argc, char **argv)
{
    int dark = 0;
    int width = 1280, height = 840;
    const char *render = NULL;
    const char *goto_arg = NULL;
    const char *file = NULL;
    const char *annot_args[32];
    int nannot = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("hexpretty 1.0\n"); return 0; }
        if (!strcmp(a, "--theme") && i + 1 < argc) {
            const char *v = argv[++i];
            if (!strcmp(v, "dark")) dark = 1;
            else if (!strcmp(v, "light")) dark = 0;
            else { fprintf(stderr, "hexpretty: --theme expects light or dark\n"); return 2; }
        } else if (!strcmp(a, "--width") && i + 1 < argc) {
            long long v = 0;
            if (pc_parse_i64(argv[++i], &v) != 0 || v < 940 || v > 8192) {
                fprintf(stderr, "hexpretty: invalid --width\n"); return 2;
            }
            width = (int)v;
        } else if (!strcmp(a, "--height") && i + 1 < argc) {
            long long v = 0;
            if (pc_parse_i64(argv[++i], &v) != 0 || v < 620 || v > 8192) {
                fprintf(stderr, "hexpretty: invalid --height\n"); return 2;
            }
            height = (int)v;
        } else if (!strcmp(a, "--render") && i + 1 < argc) {
            render = argv[++i];
        } else if (!strcmp(a, "--goto") && i + 1 < argc) {
            goto_arg = argv[++i];
        } else if (!strcmp(a, "--annotate") && i + 1 < argc) {
            if (nannot >= 32) { fprintf(stderr, "hexpretty: too many --annotate options\n"); return 2; }
            annot_args[nannot++] = argv[++i];
        } else if (!strcmp(a, "--")) {
            if (i + 1 < argc) {
                if (file) { fprintf(stderr, "hexpretty: too many files\n"); return 2; }
                file = argv[++i];
            }
            if (i + 1 < argc) { fprintf(stderr, "hexpretty: too many files\n"); return 2; }
        } else if (a[0] == '-' && a[1]) {
            fprintf(stderr, "hexpretty: unknown option %s\n", a);
            return 2;
        } else {
            if (file) { fprintf(stderr, "hexpretty: too many files\n"); return 2; }
            file = a;
        }
    }
    if (!file && (goto_arg || nannot > 0)) {
        fprintf(stderr, "hexpretty: --goto/--annotate need a file\n");
        return 2;
    }

    if (font_init(NULL) != 0) {
        fprintf(stderr, "hexpretty: could not load fonts (looked in Ubuntu/DejaVu and Windows system font folders)\n");
        return 1;
    }
    App *s = (App *)calloc(1, sizeof(App));
    if (!s) { font_shutdown(); return 1; }
    s->pending_nibble = -1;
    s->pending_kind = HP_PEND_NONE;

    char cli_err[512] = "";
    if (file && load_file_into(s, file, cli_err, sizeof(cli_err)) != 0) {
        fprintf(stderr, "hexpretty: %s\n", cli_err[0] ? cli_err : "cannot open file");
        free_app(s);
        font_shutdown();
        return 1;
    }

    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "hexpretty";
    spec.brand_glyph = "0x";
    spec.width = width;
    spec.height = height;
    spec.min_width = 940;
    spec.min_height = 620;
    spec.dark = dark;
    spec.tick_ms = 0;
    spec.user = s;
    spec.on_draw = cb_draw;
    spec.on_key = cb_key;
    spec.on_click = cb_click;
    spec.on_release = cb_release;
    spec.on_move = cb_move;
    spec.on_wheel = cb_wheel;
    spec.on_resize = cb_resize;
    spec.on_close = cb_close;
    spec.on_button = cb_button;

    PuiApp ui;
    if (pui_app_init(&ui, &spec) != 0) {
        fprintf(stderr, "hexpretty: could not initialize UI\n");
        free_app(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, HP_BTN_OPEN, "Open", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, HP_BTN_REVERT, "Revert", "Ctrl+R", PUI_BTN_NORMAL);
    pui_add_button(&ui, HP_BTN_SAVE, "Save", "Ctrl+S", PUI_BTN_PRIMARY);

    int rc = 0;
    if (goto_arg) {
        size_t off = 0;
        if (parse_offset(goto_arg, &off) != 0) {
            fprintf(stderr, "hexpretty: invalid --goto offset\n");
            rc = 2;
            goto cleanup;
        }
        if (s->len > 0) {
            if (off >= s->len) off = s->len - 1u;
            s->cursor = off;
            ensure_cursor_visible(s);
        }
    }
    for (int i = 0; i < nannot; i++) {
        const char *arg = annot_args[i];
        const char *colon = strchr(arg, ':');
        if (!colon) {
            fprintf(stderr, "hexpretty: --annotate expects OFFSET:TEXT\n");
            rc = 2;
            goto cleanup;
        }
        char offbuf[128];
        size_t ol = (size_t)(colon - arg);
        if (ol >= sizeof(offbuf)) ol = sizeof(offbuf) - 1u;
        memcpy(offbuf, arg, ol);
        offbuf[ol] = '\0';
        size_t off = 0;
        if (parse_offset(offbuf, &off) != 0 || !s->have_file || off >= s->len) {
            fprintf(stderr, "hexpretty: invalid --annotate offset (must be within the file)\n");
            rc = 2;
            goto cleanup;
        }
        if (annot_set(s, off, colon + 1) != 0) {
            fprintf(stderr, "hexpretty: out of memory storing annotation\n");
            rc = 2;
            goto cleanup;
        }
    }

    hp_update_labels(s, &ui);
    hp_update_status_right(s, &ui);
    if (s->have_file) {
        if (s->len == 0) hp_set_status(&ui, 4.0, "Opened empty file %s", s->path);
        else hp_set_status(&ui, 4.0, "Opened %s (%zu bytes) \xC2\xB7 read-only \xC2\xB7 Ctrl+E to edit",
                           s->path, s->len);
    } else {
        hp_set_status(&ui, 4.0, "Open a file to inspect (Ctrl+O)");
    }
    pui_mark_dirty(&ui);

    if (render) rc = pui_render_png(&ui, render) == 0 ? 0 : 1;
    else rc = pui_run(&ui);

cleanup:
    pui_app_shutdown(&ui);
    free_app(s);
    font_shutdown();
    return rc;
}
