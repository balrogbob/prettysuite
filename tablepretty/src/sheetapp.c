/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* sheetapp.c - tablepretty spreadsheet face: state, undo, editing, file I/O,
 * input callbacks and CLI. Drawing lives in sheetdraw.c. */
#define _GNU_SOURCE
#include "sheetapp.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define XK_BackSpace 0xFF08u
#define XK_Tab       0xFF09u
#define XK_Return    0xFF0Du
#define XK_Escape    0xFF1Bu
#define XK_Home      0xFF50u
#define XK_Left      0xFF51u
#define XK_Up        0xFF52u
#define XK_Right     0xFF53u
#define XK_Down      0xFF54u
#define XK_PageUp    0xFF55u
#define XK_PageDown  0xFF56u
#define XK_End       0xFF57u
#define XK_KP_Enter  0xFF8Du
#define XK_Delete    0xFFFFu
#define XK_F2        0xFFBFu

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static int cb_close(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);
static void open_pick_cb(PuiApp *ui, char **paths, int count);
static void save_prompt_cb(PuiApp *ui, const char *text);
static void rename_prompt_cb(PuiApp *ui, const char *text);
static void delete_sheet_confirm_cb(PuiApp *ui, int yes);
static void discard_cb(PuiApp *ui, int yes);

static void do_open_picker(SheetApp *s, PuiApp *ui);
static void do_save(SheetApp *s, PuiApp *ui);
static void do_save_as(SheetApp *s, PuiApp *ui);
static void do_copy(SheetApp *s, PuiApp *ui);
static void do_paste(SheetApp *s, PuiApp *ui);
static void do_clear_selection(SheetApp *s, PuiApp *ui);
static void do_format(SheetApp *s, PuiApp *ui, int fmt);
static void do_insert_row(SheetApp *s, PuiApp *ui);
static void do_delete_row(SheetApp *s, PuiApp *ui);
static void do_insert_col(SheetApp *s, PuiApp *ui);
static void do_delete_col(SheetApp *s, PuiApp *ui);
static void do_add_sheet(SheetApp *s, PuiApp *ui);
static void do_rename_prompt(SheetApp *s, PuiApp *ui);
static void do_delete_sheet(SheetApp *s, PuiApp *ui);
static void do_delete_sheet_now(SheetApp *s, PuiApp *ui);
static void do_undo(SheetApp *s, PuiApp *ui);
static void do_redo(SheetApp *s, PuiApp *ui);
static void try_quit(SheetApp *s, PuiApp *ui);

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

void sheet_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[360];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void sheet_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title ? title : "Error", msg ? msg : "Unknown error", "OK", 0, NULL);
}

static ShSheet *active_sheet(SheetApp *s)
{
    if (!s || s->doc.active < 0 || s->doc.active >= s->doc.nsheets) return NULL;
    return &s->doc.sheets[s->doc.active];
}

static size_t u8_prev(const char *str, size_t pos)
{
    if (pos == 0) return 0;
    pos--;
    while (pos > 0 && ((unsigned char)str[pos] & 0xC0) == 0x80) pos--;
    return pos;
}

static size_t u8_next(const char *str, size_t len, size_t pos)
{
    if (pos >= len) return len;
    int adv = 1;
    pc_utf8_decode(str + pos, len - pos, &adv);
    if (adv < 1) adv = 1;
    if (pos + (size_t)adv > len) return len;
    return pos + (size_t)adv;
}

static char *trim_copy(const char *str)
{
    if (!str) str = "";
    while (*str && isspace((unsigned char)*str)) str++;
    size_t n = strlen(str);
    while (n > 0 && isspace((unsigned char)str[n - 1])) n--;
    char *out = (char *)malloc(n + 1u);
    if (!out) return NULL;
    memcpy(out, str, n);
    out[n] = '\0';
    return out;
}

static int resolve_path(const char *in, char *out, size_t cap, char *err, size_t errcap)
{
    char *tmp = trim_copy(in ? in : "");
    if (!tmp) { snprintf(err, errcap, "Out of memory"); return -1; }
    if (!tmp[0]) { free(tmp); snprintf(err, errcap, "Path is empty"); return -1; }
    char expanded[SH_APP_PATH_MAX * 2];
    if (tmp[0] == '~' && (tmp[1] == '\0' || tmp[1] == '/' || tmp[1] == '\\')) {
        const char *rest = tmp + 1;
        while (*rest == '/' || *rest == '\\') rest++;
        if (*rest) {
            if (pc_path_join(expanded, sizeof(expanded), pc_home_dir(), rest) != 0) {
                free(tmp); snprintf(err, errcap, "Path is too long"); return -1;
            }
        } else {
            snprintf(expanded, sizeof(expanded), "%s", pc_home_dir());
        }
    } else {
        if (snprintf(expanded, sizeof(expanded), "%s", tmp) >= (int)sizeof(expanded)) {
            free(tmp); snprintf(err, errcap, "Path is too long"); return -1;
        }
    }
    free(tmp);
    char abs[SH_APP_PATH_MAX * 2];
    if (pc_path_abs(expanded, abs, sizeof(abs)) != 0) {
        snprintf(err, errcap, "Path is too long"); return -1;
    }
    pc_path_slashes(abs);
    char real[SH_APP_PATH_MAX * 2];
    if (realpath(abs, real)) {
        pc_path_slashes(real);
        if (strlen(real) >= cap) { snprintf(err, errcap, "Path is too long"); return -1; }
        snprintf(out, cap, "%s", real);
    } else {
        if (strlen(abs) >= cap) { snprintf(err, errcap, "Path is too long"); return -1; }
        snprintf(out, cap, "%s", abs);
    }
    return 0;
}

static int ends_with_ci(const char *str, const char *suffix)
{
    size_t n = strlen(str), m = strlen(suffix);
    if (m > n) return 0;
    return strncasecmp(str + n - m, suffix, m) == 0;
}

/* ------------------------------------------------------------------ */
/* Undo snapshots                                                      */
/* ------------------------------------------------------------------ */

static void undo_clear(SheetApp *s)
{
    for (int i = 0; i < s->undo_count; i++) sh_doc_free(&s->undo[i].doc);
    s->undo_count = 0;
    s->undo_cur = 0;
    s->undo_saved = -1;
}

static int undo_reset(SheetApp *s, const char *action)
{
    undo_clear(s);
    if (sh_doc_clone(&s->doc, &s->undo[0].doc) != 0) {
        s->undo_count = 0;
        s->undo_cur = 0;
        s->undo_saved = -1;
        s->dirty = 1;
        return -1;
    }
    snprintf(s->undo[0].action, sizeof(s->undo[0].action), "%s", action ? action : "Edit");
    s->undo_count = 1;
    s->undo_cur = 0;
    s->undo_saved = 0;
    s->dirty = 0;
    return 0;
}

static int undo_push(SheetApp *s, PuiApp *ui, const char *action)
{
    ShDoc snap;
    if (sh_doc_clone(&s->doc, &snap) != 0) {
        sheet_error(ui, "Out of memory", "Could not create an undo snapshot.");
        return -1;
    }
    if (s->undo_cur + 1 < s->undo_count) {
        for (int i = s->undo_cur + 1; i < s->undo_count; i++) sh_doc_free(&s->undo[i].doc);
        if (s->undo_saved > s->undo_cur) s->undo_saved = -1;
        s->undo_count = s->undo_cur + 1;
    }
    if (s->undo_count >= SH_APP_UNDO_MAX) {
        sh_doc_free(&s->undo[0].doc);
        for (int i = 1; i < s->undo_count; i++) s->undo[i - 1] = s->undo[i];
        s->undo_count--;
        s->undo_cur--;
        if (s->undo_saved == 0) s->undo_saved = -1;
        else if (s->undo_saved > 0) s->undo_saved--;
    }
    s->undo[s->undo_count].doc = snap;
    snprintf(s->undo[s->undo_count].action, sizeof(s->undo[s->undo_count].action), "%s",
             action ? action : "Edit");
    s->undo_count++;
    s->undo_cur = s->undo_count - 1;
    s->dirty = !(s->undo_saved >= 0 && s->undo_saved == s->undo_cur);
    sheet_update_labels(s, ui);
    return 0;
}

static void clamp_sel(SheetApp *s)
{
    if (s->doc.active < 0) s->doc.active = 0;
    if (s->doc.active >= s->doc.nsheets) s->doc.active = s->doc.nsheets > 0 ? s->doc.nsheets - 1 : 0;
    ShSheet *sh = active_sheet(s);
    if (!sh) { s->cur_r = s->cur_c = s->end_r = s->end_c = 0; return; }
    if (s->cur_r < 0) s->cur_r = 0;
    if (s->cur_c < 0) s->cur_c = 0;
    if (s->end_r < 0) s->end_r = 0;
    if (s->end_c < 0) s->end_c = 0;
    if (s->cur_r >= sh->rows) s->cur_r = sh->rows - 1;
    if (s->cur_c >= sh->cols) s->cur_c = sh->cols - 1;
    if (s->end_r >= sh->rows) s->end_r = sh->rows - 1;
    if (s->end_c >= sh->cols) s->end_c = sh->cols - 1;
}

void sheet_sel_bounds(const SheetApp *s, int *r0, int *c0, int *r1, int *c1)
{
    int a0 = s->cur_r < s->end_r ? s->cur_r : s->end_r;
    int a1 = s->cur_r > s->end_r ? s->cur_r : s->end_r;
    int b0 = s->cur_c < s->end_c ? s->cur_c : s->end_c;
    int b1 = s->cur_c > s->end_c ? s->cur_c : s->end_c;
    if (r0) *r0 = a0;
    if (c0) *c0 = b0;
    if (r1) *r1 = a1;
    if (c1) *c1 = b1;
}

static int restore_undo_index(SheetApp *s, PuiApp *ui, int idx)
{
    if (idx < 0 || idx >= s->undo_count) return -1;
    ShDoc copy;
    if (sh_doc_clone(&s->undo[idx].doc, &copy) != 0) {
        sheet_error(ui, "Out of memory", "Could not restore the undo snapshot.");
        return -1;
    }
    sh_doc_free(&s->doc);
    s->doc = copy;
    s->undo_cur = idx;
    s->dirty = !(s->undo_saved >= 0 && s->undo_saved == s->undo_cur);
    s->editing = 0;
    s->edit_len = 0;
    s->edit_cursor = 0;
    s->edit[0] = '\0';
    s->drag_mode = SHUI_DRAG_NONE;
    sh_recalc(&s->doc);
    clamp_sel(s);
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_labels(s, ui);
    sheet_update_status_right(s, ui);
    pui_mark_dirty(ui);
    return 0;
}

static void do_undo(SheetApp *s, PuiApp *ui)
{
    if (s->undo_cur <= 0) { sheet_status(ui, 2.0, "Nothing to undo"); return; }
    char action[80];
    snprintf(action, sizeof(action), "%s", s->undo[s->undo_cur].action);
    if (restore_undo_index(s, ui, s->undo_cur - 1) == 0)
        sheet_status(ui, 2.5, "Undo: %s", action);
}

static void do_redo(SheetApp *s, PuiApp *ui)
{
    if (s->undo_cur + 1 >= s->undo_count) { sheet_status(ui, 2.0, "Nothing to redo"); return; }
    char action[80];
    snprintf(action, sizeof(action), "%s", s->undo[s->undo_cur + 1].action);
    if (restore_undo_index(s, ui, s->undo_cur + 1) == 0)
        sheet_status(ui, 2.5, "Redo: %s", action);
}

/* ------------------------------------------------------------------ */
/* Editing buffer                                                      */
/* ------------------------------------------------------------------ */

static void edit_reset(SheetApp *s)
{
    s->editing = 0;
    s->edit_len = 0;
    s->edit_cursor = 0;
    s->edit[0] = '\0';
}

static void start_edit_existing(SheetApp *s, PuiApp *ui)
{
    ShSheet *sh = active_sheet(s);
    if (!sh) return;
    const char *raw = sh_cell_raw(&s->doc, s->doc.active, s->cur_r, s->cur_c);
    size_t n = strlen(raw);
    if (n >= SH_APP_EDIT_MAX) n = SH_APP_EDIT_MAX - 1u;
    memcpy(s->edit, raw, n);
    s->edit[n] = '\0';
    s->edit_len = n;
    s->edit_cursor = n;
    s->editing = 1;
    s->drag_mode = SHUI_DRAG_NONE;
    pui_mark_dirty(ui);
}

static void edit_insert_bytes(SheetApp *s, const char *bytes, size_t n)
{
    if (!bytes || n == 0) return;
    if (s->edit_len + n >= SH_APP_EDIT_MAX) return;
    if (s->edit_cursor > s->edit_len) s->edit_cursor = s->edit_len;
    memmove(s->edit + s->edit_cursor + n, s->edit + s->edit_cursor,
            s->edit_len - s->edit_cursor + 1u);
    memcpy(s->edit + s->edit_cursor, bytes, n);
    s->edit_len += n;
    s->edit_cursor += n;
}

static void edit_insert_cp(SheetApp *s, uint32_t cp)
{
    char enc[4];
    int en = pc_utf8_encode(cp, enc);
    if (en > 0) edit_insert_bytes(s, enc, (size_t)en);
}

static void start_edit_replace_cp(SheetApp *s, PuiApp *ui, uint32_t cp)
{
    edit_reset(s);
    s->editing = 1;
    edit_insert_cp(s, cp);
    pui_mark_dirty(ui);
}

static void edit_backspace(SheetApp *s)
{
    if (s->edit_cursor == 0) return;
    size_t prev = u8_prev(s->edit, s->edit_cursor);
    memmove(s->edit + prev, s->edit + s->edit_cursor, s->edit_len - s->edit_cursor + 1u);
    s->edit_len -= s->edit_cursor - prev;
    s->edit_cursor = prev;
}

static void edit_delete(SheetApp *s)
{
    if (s->edit_cursor >= s->edit_len) return;
    size_t next = u8_next(s->edit, s->edit_len, s->edit_cursor);
    memmove(s->edit + s->edit_cursor, s->edit + next, s->edit_len - next + 1u);
    s->edit_len -= next - s->edit_cursor;
}

static void commit_edit(SheetApp *s, PuiApp *ui, int move_r, int move_c)
{
    if (!s->editing) return;
    ShSheet *sh = active_sheet(s);
    if (!sh) { edit_reset(s); return; }
    s->edit[s->edit_len] = '\0';
    const char *old = sh_cell_raw(&s->doc, s->doc.active, s->cur_r, s->cur_c);
    int changed = strcmp(old, s->edit) != 0;
    char saved[SH_APP_EDIT_MAX];
    size_t savedlen = s->edit_len;
    memcpy(saved, s->edit, s->edit_len + 1u);
    edit_reset(s);
    if (changed) {
        if (sh_set_raw(&s->doc, s->doc.active, s->cur_r, s->cur_c, saved) != 0) {
            sheet_error(ui, "Out of memory", "Could not store the cell value.");
            return;
        }
        sh_recalc(&s->doc);
        char action[96];
        char ref[24];
        sh_cell_ref_name(s->cur_r, s->cur_c, ref, sizeof(ref));
        snprintf(action, sizeof(action), "Edit %s", ref);
        undo_push(s, ui, action);
        sheet_status(ui, 1.6, "Edited %s", ref);
    }
    (void)savedlen;
    s->cur_r += move_r;
    s->cur_c += move_c;
    s->end_r = s->cur_r;
    s->end_c = s->cur_c;
    clamp_sel(s);
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void cancel_edit(SheetApp *s, PuiApp *ui)
{
    edit_reset(s);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Labels/status and layout                                            */
/* ------------------------------------------------------------------ */

void sheet_update_labels(SheetApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    char name[300];
    if (s->path[0]) {
        const char *b = pc_basename(s->path);
        snprintf(name, sizeof(name), "%.250s", (b && b[0]) ? b : s->path);
    } else {
        snprintf(name, sizeof(name), "untitled");
    }
    if (s->dirty) {
        pui_set_chip(ui, "%s*", name);
        pui_set_title(ui, "tablepretty \xE2\x80\x94 %s*", name);
    } else {
        pui_set_chip(ui, "%s", name);
        pui_set_title(ui, "tablepretty \xE2\x80\x94 %s", name);
    }
}

void sheet_update_status_right(SheetApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    ShSheet *sh = active_sheet(s);
    if (!sh) { pui_set_status_right(ui, "no sheet"); return; }
    pui_set_status_right(ui, "%s \xC2\xB7 %d rows \xC2\xB7 %d cols", sh->name, sh->rows, sh->cols);
}

static int ensure_prefixes(SheetApp *s)
{
    ShSheet *sh = active_sheet(s);
    if (!sh) return -1;
    int need_c = sh->cols + 1, need_r = sh->rows + 1;
    if (need_c > s->colpx_cap) {
        int ncap = s->colpx_cap ? s->colpx_cap : 32;
        while (ncap < need_c) ncap *= 2;
        int *np = (int *)realloc(s->colpx, sizeof(int) * (size_t)ncap);
        if (!np) return -1;
        s->colpx = np;
        s->colpx_cap = ncap;
    }
    if (need_r > s->rowpx_cap) {
        int ncap = s->rowpx_cap ? s->rowpx_cap : 128;
        while (ncap < need_r) ncap *= 2;
        int *np = (int *)realloc(s->rowpx, sizeof(int) * (size_t)ncap);
        if (!np) return -1;
        s->rowpx = np;
        s->rowpx_cap = ncap;
    }
    s->colpx[0] = 0;
    for (int c = 0; c < sh->cols; c++) s->colpx[c + 1] = s->colpx[c] + sh->colw[c];
    s->rowpx[0] = 0;
    for (int r = 0; r < sh->rows; r++) s->rowpx[r + 1] = s->rowpx[r] + sh->rowh[r];
    return 0;
}

void sheet_app_layout(SheetApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    SheetLayout *L = &s->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    L->card = (PuiRect){ cx, cy, cw, ch };

    struct { PuiRect *r; float w; } btns[] = {
        { &L->r_add_row, 56.0f }, { &L->r_del_row, 56.0f },
        { &L->r_add_col, 56.0f }, { &L->r_del_col, 56.0f },
        { &L->r_fmt_gen, 46.0f }, { &L->r_fmt_text, 48.0f },
        { &L->r_fmt_num, 48.0f }, { &L->r_fmt_date, 48.0f },
        { &L->r_add_sheet, 64.0f }, { &L->r_rename_sheet, 68.0f },
        { &L->r_del_sheet, 74.0f }
    };
    float x = cx + 12.0f;
    for (size_t i = 0; i < sizeof(btns) / sizeof(btns[0]); i++) {
        *btns[i].r = (PuiRect){ x, cy + 10.0f, btns[i].w, 28.0f };
        x += btns[i].w + 5.0f;
    }

    L->r_ref = (PuiRect){ cx + 12.0f, cy + 47.0f, 78.0f, 30.0f };
    L->r_formula = (PuiRect){ L->r_ref.x + L->r_ref.w + 8.0f, cy + 47.0f,
                              cx + cw - 12.0f - (L->r_ref.x + L->r_ref.w + 8.0f), 30.0f };

    float tab_y = cy + ch - 38.0f;
    float tab_h = 28.0f;
    float tx = cx + 12.0f;
    float tab_max = cx + cw - 12.0f;
    for (int i = 0; i < SH_MAX_SHEETS; i++) L->tab_rects[i] = (PuiRect){ 0, 0, 0, 0 };
    for (int i = 0; i < s->doc.nsheets; i++) {
        const char *nm = s->doc.sheets[i].name;
        float tw = gfx_text_width(FONT_SANS_BOLD, 10, nm, strlen(nm), 0.0f) + 26.0f;
        if (tw < 76.0f) tw = 76.0f;
        if (tw > 180.0f) tw = 180.0f;
        if (tx + tw > tab_max) tw = tab_max - tx;
        if (tw < 24.0f) { L->tab_rects[i] = (PuiRect){ 0, 0, 0, 0 }; continue; }
        L->tab_rects[i] = (PuiRect){ tx, tab_y, tw, tab_h };
        tx += tw + 4.0f;
    }

    float top = cy + 86.0f;
    float bottom = tab_y - 8.0f;
    float ph = bottom - top;
    if (ph < 80.0f) ph = 80.0f;
    L->grid_panel = (PuiRect){ cx + 12.0f, top, cw - 24.0f, ph };
    float gx = L->grid_panel.x + 10.0f;
    float gy = L->grid_panel.y + 10.0f;
    float inner_w = L->grid_panel.w - 20.0f;
    float inner_h = L->grid_panel.h - 20.0f;
    L->gx = gx;
    L->gy = gy;
    L->inner_w = inner_w;
    L->inner_h = inner_h;
    L->gutter_w = 48.0f;
    L->header_h = 28.0f;
    L->col_x0 = gx + L->gutter_w;
    L->body_x = gx;
    L->body_y = gy + L->header_h;
    L->usable_w = inner_w - L->gutter_w - 10.0f;
    if (L->usable_w < 40.0f) L->usable_w = 40.0f;
    L->usable_h = inner_h - L->header_h - 10.0f;
    if (L->usable_h < 30.0f) L->usable_h = 30.0f;

    ShSheet *sh = active_sheet(s);
    if (!sh || ensure_prefixes(s) != 0) {
        L->total_w = L->total_h = 0.0f;
        L->max_scroll_x = L->max_scroll_y = 0.0f;
        L->first_row = 0; L->last_row = -1; L->first_col = 0; L->last_col = -1;
        return;
    }
    L->total_w = (float)s->colpx[sh->cols];
    L->total_h = (float)s->rowpx[sh->rows];
    L->max_scroll_x = L->total_w > L->usable_w ? L->total_w - L->usable_w : 0.0f;
    L->max_scroll_y = L->total_h > L->usable_h ? L->total_h - L->usable_h : 0.0f;
    if (s->scroll_x < 0.0f) s->scroll_x = 0.0f;
    if (s->scroll_x > L->max_scroll_x) s->scroll_x = L->max_scroll_x;
    if (s->scroll_y < 0.0f) s->scroll_y = 0.0f;
    if (s->scroll_y > L->max_scroll_y) s->scroll_y = L->max_scroll_y;

    /* Visible row/column ranges. */
    int fr = sh->rows, lr = -1, fc = sh->cols, lc = -1;
    for (int r = 0; r < sh->rows; r++) {
        float y0 = (float)s->rowpx[r] - s->scroll_y;
        float y1 = (float)s->rowpx[r + 1] - s->scroll_y;
        if (y1 <= 0.0f) continue;
        if (y0 >= L->usable_h) break;
        if (r < fr) fr = r;
        lr = r;
    }
    for (int c = 0; c < sh->cols; c++) {
        float x0 = (float)s->colpx[c] - s->scroll_x;
        float x1 = (float)s->colpx[c + 1] - s->scroll_x;
        if (x1 <= 0.0f) continue;
        if (x0 >= L->usable_w) break;
        if (c < fc) fc = c;
        lc = c;
    }
    L->first_row = fr; L->last_row = lr;
    L->first_col = fc; L->last_col = lc;

    if (L->max_scroll_y > 0.5f && L->total_h > 0.0f) {
        float th = L->usable_h * (L->usable_h / L->total_h);
        if (th < 24.0f) th = 24.0f;
        if (th > L->usable_h) th = L->usable_h;
        float frac = L->max_scroll_y > 0.0f ? s->scroll_y / L->max_scroll_y : 0.0f;
        L->vscroll_track = (PuiRect){ L->col_x0 + L->usable_w + 2.0f, L->body_y, 6.0f, L->usable_h };
        L->vscroll_thumb = (PuiRect){ L->vscroll_track.x, L->body_y + (L->usable_h - th) * frac, 5.0f, th };
    } else {
        L->vscroll_track = (PuiRect){ 0, 0, 0, 0 };
        L->vscroll_thumb = (PuiRect){ 0, 0, 0, 0 };
    }
    if (L->max_scroll_x > 0.5f && L->total_w > 0.0f) {
        float tw = L->usable_w * (L->usable_w / L->total_w);
        if (tw < 24.0f) tw = 24.0f;
        if (tw > L->usable_w) tw = L->usable_w;
        float frac = L->max_scroll_x > 0.0f ? s->scroll_x / L->max_scroll_x : 0.0f;
        L->hscroll_track = (PuiRect){ L->col_x0, L->body_y + L->usable_h + 2.0f, L->usable_w, 6.0f };
        L->hscroll_thumb = (PuiRect){ L->col_x0 + (L->usable_w - tw) * frac, L->hscroll_track.y, tw, 5.0f };
    } else {
        L->hscroll_track = (PuiRect){ 0, 0, 0, 0 };
        L->hscroll_thumb = (PuiRect){ 0, 0, 0, 0 };
    }
}

void sheet_app_ensure_visible(SheetApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    sheet_app_layout(s, ui);
    ShSheet *sh = active_sheet(s);
    if (!sh) return;
    SheetLayout *L = &s->L;
    int rows[2] = { s->cur_r, s->end_r };
    int cols[2] = { s->cur_c, s->end_c };
    for (int k = 0; k < 2; k++) {
        int r = rows[k];
        if (r < 0) r = 0;
        if (r >= sh->rows) r = sh->rows - 1;
        float y0 = (float)s->rowpx[r];
        float y1 = (float)s->rowpx[r + 1];
        if (y0 < s->scroll_y) s->scroll_y = y0;
        else if (y1 > s->scroll_y + L->usable_h) s->scroll_y = y1 - L->usable_h;
        int c = cols[k];
        if (c < 0) c = 0;
        if (c >= sh->cols) c = sh->cols - 1;
        float x0 = (float)s->colpx[c];
        float x1 = (float)s->colpx[c + 1];
        if (x0 < s->scroll_x) s->scroll_x = x0;
        else if (x1 > s->scroll_x + L->usable_w) s->scroll_x = x1 - L->usable_w;
    }
    if (s->scroll_y < 0.0f) s->scroll_y = 0.0f;
    if (s->scroll_y > L->max_scroll_y) s->scroll_y = L->max_scroll_y;
    if (s->scroll_x < 0.0f) s->scroll_x = 0.0f;
    if (s->scroll_x > L->max_scroll_x) s->scroll_x = L->max_scroll_x;
}

/* ------------------------------------------------------------------ */
/* File I/O                                                            */
/* ------------------------------------------------------------------ */

static int load_file(SheetApp *s, PuiApp *ui, const char *raw_path)
{
    char full[SH_APP_PATH_MAX], err[256] = "";
    if (resolve_path(raw_path, full, sizeof(full), err, sizeof(err)) != 0) {
        sheet_error(ui, "Cannot open workbook", err);
        return -1;
    }
    ShDoc nd;
    sh_doc_init(&nd);
    if (sh_doc_load(&nd, full, err, sizeof(err)) != 0) {
        sheet_error(ui, "Cannot open workbook", err[0] ? err : "The file could not be loaded.");
        sh_doc_free(&nd);
        return -1;
    }
    sh_doc_free(&s->doc);
    s->doc = nd;
    snprintf(s->path, sizeof(s->path), "%s", full);
    edit_reset(s);
    s->cur_r = s->cur_c = s->end_r = s->end_c = 0;
    s->scroll_x = s->scroll_y = 0.0f;
    s->drag_mode = SHUI_DRAG_NONE;
    sh_recalc(&s->doc);
    clamp_sel(s);
    undo_reset(s, "Open");
    s->dirty = 0;
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_labels(s, ui);
    sheet_update_status_right(s, ui);
    sheet_status(ui, 3.0, "Opened %s \xC2\xB7 %d sheet%s", pc_basename(full),
                 s->doc.nsheets, s->doc.nsheets == 1 ? "" : "s");
    pui_mark_dirty(ui);
    return 0;
}

static void open_pick_cb(PuiApp *ui, char **paths, int count)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (!s || count <= 0 || !paths || !paths[0]) return;
    load_file(s, ui, paths[0]);
}

static void do_open_picker(SheetApp *s, PuiApp *ui)
{
    char dir[SH_APP_PATH_MAX];
    if (s->path[0]) pc_dirname(s->path, dir, sizeof(dir));
    else snprintf(dir, sizeof(dir), ".");
    if (!dir[0]) snprintf(dir, sizeof(dir), ".");
    pui_picker_open(ui, "Open workbook, .xlsx or CSV/TSV", dir, PUI_PICK_OPEN,
                    "ptable,xlsx,csv,tsv,dsv,txt,psv,scsv,tab", open_pick_cb);
}

static int save_file(SheetApp *s, PuiApp *ui, const char *raw_path)
{
    char full[SH_APP_PATH_MAX], err[256] = "";
    if (resolve_path(raw_path, full, sizeof(full), err, sizeof(err)) != 0) {
        sheet_error(ui, "Cannot save workbook", err);
        return -1;
    }
    if (sh_doc_save(&s->doc, full, err, sizeof(err)) != 0) {
        sheet_error(ui, "Cannot save workbook", err[0] ? err : "The file could not be written.");
        return -1;
    }
    snprintf(s->path, sizeof(s->path), "%s", full);
    s->undo_saved = s->undo_cur;
    s->dirty = 0;
    sheet_update_labels(s, ui);
    sheet_update_status_right(s, ui);
    sheet_status(ui, 3.0, "Saved %s", full);
    pui_mark_dirty(ui);
    return 0;
}

static void save_prompt_cb(PuiApp *ui, const char *text)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (s) save_file(s, ui, text);
}

static void do_save_as(SheetApp *s, PuiApp *ui)
{
    char initial[SH_APP_PATH_MAX];
    snprintf(initial, sizeof(initial), "%s", s->path[0] ? s->path : "table.ptable");
    pui_prompt_open(ui, "Save workbook as", initial,
                    "Path: .ptable saves the workbook; .xlsx exports OOXML; .csv/.tsv/.psv exports the active sheet", save_prompt_cb);
}

static void do_save(SheetApp *s, PuiApp *ui)
{
    if (s->editing) commit_edit(s, ui, 0, 0);
    if (s->path[0]) save_file(s, ui, s->path);
    else do_save_as(s, ui);
}

/* ------------------------------------------------------------------ */
/* Actions: clipboard, formatting, structure, sheets                   */
/* ------------------------------------------------------------------ */

static void do_copy(SheetApp *s, PuiApp *ui)
{
    int r0, c0, r1, c1;
    sheet_sel_bounds(s, &r0, &c0, &r1, &c1);
    size_t len = 0;
    char *tsv = sh_range_to_tsv(&s->doc, s->doc.active, r0, c0, r1, c1, &len);
    if (!tsv) { sheet_status(ui, 2.5, "Out of memory copying"); return; }
    if (x11_clipboard_set(tsv, len) == 0) {
        char ref[48];
        sh_range_ref_name(r0, c0, r1, c1, ref, sizeof(ref));
        sheet_status(ui, 2.5, "Copied %s", ref);
    } else {
        sheet_status(ui, 3.0, "Clipboard unavailable");
    }
    free(tsv);
}

static void do_paste(SheetApp *s, PuiApp *ui)
{
    char *clip = NULL;
    size_t clen = 0;
    if (x11_clipboard_get(&clip, &clen) != 0 || !clip) {
        sheet_status(ui, 2.5, "Clipboard is empty or unavailable");
        free(clip);
        return;
    }
    (void)clen;
    int pr = 0, pc = 0;
    char err[256] = "";
    if (sh_paste_tsv(&s->doc, s->doc.active, s->cur_r, s->cur_c, clip, &pr, &pc, err, sizeof(err)) != 0) {
        free(clip);
        sheet_error(ui, "Paste failed", err[0] ? err : "The clipboard could not be pasted.");
        return;
    }
    free(clip);
    sh_recalc(&s->doc);
    s->end_r = s->cur_r + pr - 1;
    s->end_c = s->cur_c + pc - 1;
    clamp_sel(s);
    undo_push(s, ui, "Paste range");
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_labels(s, ui);
    sheet_update_status_right(s, ui);
    char ref[48];
    sh_range_ref_name(s->cur_r, s->cur_c, s->end_r, s->end_c, ref, sizeof(ref));
    sheet_status(ui, 2.5, "Pasted %s", ref);
    pui_mark_dirty(ui);
}

static void do_clear_selection(SheetApp *s, PuiApp *ui)
{
    int r0, c0, r1, c1;
    sheet_sel_bounds(s, &r0, &c0, &r1, &c1);
    int any = 0;
    for (int r = r0; r <= r1 && !any; r++)
        for (int c = c0; c <= c1; c++)
            if (sh_cell_at(&s->doc, s->doc.active, r, c)) { any = 1; break; }
    if (!any) { sheet_status(ui, 2.0, "Nothing to clear"); return; }
    if (sh_clear_range(&s->doc, s->doc.active, r0, c0, r1, c1) != 0) return;
    sh_recalc(&s->doc);
    undo_push(s, ui, "Clear cells");
    s->end_r = s->cur_r;
    s->end_c = s->cur_c;
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_status_right(s, ui);
    sheet_status(ui, 2.2, "Cleared selection");
    pui_mark_dirty(ui);
}

static int range_fmt_changed(SheetApp *s, int r0, int c0, int r1, int c1, int fmt)
{
    for (int r = r0; r <= r1; r++) {
        for (int c = c0; c <= c1; c++) {
            const ShCell *cell = sh_cell_at(&s->doc, s->doc.active, r, c);
            int cur = cell ? (int)cell->fmt : SH_FMT_GENERAL;
            if (cur != fmt) return 1;
        }
    }
    return 0;
}

static void do_format(SheetApp *s, PuiApp *ui, int fmt)
{
    int r0, c0, r1, c1;
    sheet_sel_bounds(s, &r0, &c0, &r1, &c1);
    if (!range_fmt_changed(s, r0, c0, r1, c1, fmt)) {
        sheet_status(ui, 1.8, "Format unchanged");
        return;
    }
    if (sh_format_range(&s->doc, s->doc.active, r0, c0, r1, c1, fmt) != 0) {
        sheet_error(ui, "Out of memory", "Could not change the cell format.");
        return;
    }
    sh_recalc(&s->doc);
    static const char *names[] = { "Format General", "Format Text", "Format Number", "Format Date" };
    undo_push(s, ui, names[fmt >= 0 && fmt <= 3 ? fmt : 0]);
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_status_right(s, ui);
    sheet_status(ui, 2.0, "%s applied", names[fmt >= 0 && fmt <= 3 ? fmt : 0]);
    pui_mark_dirty(ui);
}

static void do_insert_row(SheetApp *s, PuiApp *ui)
{
    char err[256] = "";
    if (sh_insert_row(&s->doc, s->doc.active, s->cur_r, err, sizeof(err)) != 0) {
        sheet_status(ui, 3.0, "%s", err);
        return;
    }
    sh_recalc(&s->doc);
    s->end_r = s->cur_r;
    s->end_c = s->cur_c;
    clamp_sel(s);
    undo_push(s, ui, "Insert row");
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_status_right(s, ui);
    sheet_status(ui, 2.2, "Inserted row at %d", s->cur_r + 1);
    pui_mark_dirty(ui);
}

static void do_delete_row(SheetApp *s, PuiApp *ui)
{
    ShSheet *sh = active_sheet(s);
    if (!sh) return;
    if (sh->rows <= 1) { sheet_status(ui, 2.5, "Cannot delete the last row"); return; }
    char err[256] = "";
    int at = s->cur_r;
    if (sh_delete_row(&s->doc, s->doc.active, at, err, sizeof(err)) != 0) {
        sheet_status(ui, 3.0, "%s", err);
        return;
    }
    sh_recalc(&s->doc);
    clamp_sel(s);
    s->end_r = s->cur_r;
    s->end_c = s->cur_c;
    undo_push(s, ui, "Delete row");
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_status_right(s, ui);
    sheet_status(ui, 2.2, "Deleted row %d", at + 1);
    pui_mark_dirty(ui);
}

static void do_insert_col(SheetApp *s, PuiApp *ui)
{
    char err[256] = "";
    if (sh_insert_col(&s->doc, s->doc.active, s->cur_c, err, sizeof(err)) != 0) {
        sheet_status(ui, 3.0, "%s", err);
        return;
    }
    sh_recalc(&s->doc);
    s->end_r = s->cur_r;
    s->end_c = s->cur_c;
    clamp_sel(s);
    undo_push(s, ui, "Insert column");
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_status_right(s, ui);
    sheet_status(ui, 2.2, "Inserted column at %d", s->cur_c + 1);
    pui_mark_dirty(ui);
}

static void do_delete_col(SheetApp *s, PuiApp *ui)
{
    ShSheet *sh = active_sheet(s);
    if (!sh) return;
    if (sh->cols <= 1) { sheet_status(ui, 2.5, "Cannot delete the last column"); return; }
    char err[256] = "";
    int at = s->cur_c;
    if (sh_delete_col(&s->doc, s->doc.active, at, err, sizeof(err)) != 0) {
        sheet_status(ui, 3.0, "%s", err);
        return;
    }
    sh_recalc(&s->doc);
    clamp_sel(s);
    s->end_r = s->cur_r;
    s->end_c = s->cur_c;
    undo_push(s, ui, "Delete column");
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_status_right(s, ui);
    sheet_status(ui, 2.2, "Deleted column %d", at + 1);
    pui_mark_dirty(ui);
}

static void do_add_sheet(SheetApp *s, PuiApp *ui)
{
    int idx = -1;
    char err[256] = "";
    if (sh_doc_add_sheet(&s->doc, NULL, &idx, err, sizeof(err)) != 0) {
        sheet_status(ui, 3.0, "%s", err);
        return;
    }
    s->doc.active = idx;
    s->cur_r = s->cur_c = s->end_r = s->end_c = 0;
    s->scroll_x = s->scroll_y = 0.0f;
    undo_push(s, ui, "Add sheet");
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_labels(s, ui);
    sheet_update_status_right(s, ui);
    sheet_status(ui, 2.5, "Added sheet %s", s->doc.sheets[idx].name);
    pui_mark_dirty(ui);
}

static void do_rename_prompt(SheetApp *s, PuiApp *ui)
{
    ShSheet *sh = active_sheet(s);
    if (!sh) return;
    pui_prompt_open(ui, "Rename sheet", sh->name, "New sheet name", rename_prompt_cb);
}

static void rename_prompt_cb(PuiApp *ui, const char *text)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (!s) return;
    char *name = trim_copy(text ? text : "");
    if (!name) { sheet_error(ui, "Rename sheet", "Out of memory"); return; }
    char err[256] = "";
    if (sh_sheet_rename(&s->doc, s->doc.active, name, err, sizeof(err)) != 0) {
        sheet_error(ui, "Rename sheet", err);
        free(name);
        return;
    }
    free(name);
    undo_push(s, ui, "Rename sheet");
    sheet_update_labels(s, ui);
    sheet_update_status_right(s, ui);
    sheet_app_layout(s, ui);
    sheet_status(ui, 2.2, "Renamed sheet");
    pui_mark_dirty(ui);
}

static void delete_sheet_confirm_cb(PuiApp *ui, int yes)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (s && yes) do_delete_sheet_now(s, ui);
}

static void do_delete_sheet(SheetApp *s, PuiApp *ui)
{
    if (s->doc.nsheets <= 1) { sheet_status(ui, 2.5, "Cannot delete the last sheet"); return; }
    ShSheet *sh = active_sheet(s);
    if (!sh) return;
    if (sh_sheet_has_data(&s->doc, s->doc.active)) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Delete sheet \"%.60s\" and all of its cells?", sh->name);
        pui_confirm_open(ui, "Delete sheet?", msg, "Delete", 1, delete_sheet_confirm_cb);
        return;
    }
    do_delete_sheet_now(s, ui);
}

static void do_delete_sheet_now(SheetApp *s, PuiApp *ui)
{
    int idx = s->doc.active;
    char name[64];
    if (idx >= 0 && idx < s->doc.nsheets) snprintf(name, sizeof(name), "%s", s->doc.sheets[idx].name);
    else name[0] = '\0';
    char err[256] = "";
    if (sh_doc_delete_sheet(&s->doc, idx, err, sizeof(err)) != 0) {
        sheet_status(ui, 3.0, "%s", err);
        return;
    }
    s->cur_r = s->cur_c = s->end_r = s->end_c = 0;
    s->scroll_x = s->scroll_y = 0.0f;
    clamp_sel(s);
    sh_recalc(&s->doc);
    undo_push(s, ui, "Delete sheet");
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_labels(s, ui);
    sheet_update_status_right(s, ui);
    sheet_status(ui, 2.5, "Deleted sheet %s", name);
    pui_mark_dirty(ui);
}

static void switch_sheet(SheetApp *s, PuiApp *ui, int idx)
{
    if (idx < 0 || idx >= s->doc.nsheets || idx == s->doc.active) return;
    s->doc.active = idx;
    s->cur_r = s->cur_c = s->end_r = s->end_c = 0;
    s->scroll_x = s->scroll_y = 0.0f;
    edit_reset(s);
    clamp_sel(s);
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    sheet_update_labels(s, ui);
    sheet_update_status_right(s, ui);
    sheet_status(ui, 1.8, "Sheet: %s", s->doc.sheets[idx].name);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Drag / scroll helpers                                               */
/* ------------------------------------------------------------------ */

static void apply_vscroll_y(SheetApp *s, PuiApp *ui, int y)
{
    SheetLayout *L = &s->L;
    float travel = L->usable_h - L->vscroll_thumb.h;
    if (travel < 1.0f || L->max_scroll_y <= 0.0f) { s->scroll_y = 0.0f; return; }
    float pos = (float)y - L->vscroll_track.y - L->vscroll_grab;
    if (pos < 0.0f) pos = 0.0f;
    if (pos > travel) pos = travel;
    s->scroll_y = pos / travel * L->max_scroll_y;
    sheet_app_layout(s, ui);
    pui_mark_dirty(ui);
}

static void apply_hscroll_x(SheetApp *s, PuiApp *ui, int x)
{
    SheetLayout *L = &s->L;
    float travel = L->usable_w - L->hscroll_thumb.w;
    if (travel < 1.0f || L->max_scroll_x <= 0.0f) { s->scroll_x = 0.0f; return; }
    float pos = (float)x - L->hscroll_track.x - L->hscroll_grab;
    if (pos < 0.0f) pos = 0.0f;
    if (pos > travel) pos = travel;
    s->scroll_x = pos / travel * L->max_scroll_x;
    sheet_app_layout(s, ui);
    pui_mark_dirty(ui);
}

static int col_at_x(const SheetApp *s, int x, int *out_c)
{
    const ShSheet *sh = active_sheet((SheetApp *)s);
    if (!sh) return 0;
    const SheetLayout *L = &s->L;
    float tx = (float)x - L->col_x0 + s->scroll_x;
    if (tx < 0.0f || tx >= (float)s->colpx[sh->cols]) return 0;
    for (int c = 0; c < sh->cols; c++) {
        if (tx >= (float)s->colpx[c] && tx < (float)s->colpx[c + 1]) { if (out_c) *out_c = c; return 1; }
    }
    return 0;
}

static int row_at_y(const SheetApp *s, int y, int *out_r)
{
    const ShSheet *sh = active_sheet((SheetApp *)s);
    if (!sh) return 0;
    const SheetLayout *L = &s->L;
    float ty = (float)y - L->body_y + s->scroll_y;
    if (ty < 0.0f || ty >= (float)s->rowpx[sh->rows]) return 0;
    for (int r = 0; r < sh->rows; r++) {
        if (ty >= (float)s->rowpx[r] && ty < (float)s->rowpx[r + 1]) { if (out_r) *out_r = r; return 1; }
    }
    return 0;
}

static void set_end_from_point(SheetApp *s, int x, int y)
{
    ShSheet *sh = active_sheet(s);
    if (!sh) return;
    SheetLayout *L = &s->L;
    float tx = (float)x - L->col_x0 + s->scroll_x;
    float ty = (float)y - L->body_y + s->scroll_y;
    int c = 0, r = 0;
    if (tx < 0.0f) tx = 0.0f;
    if (ty < 0.0f) ty = 0.0f;
    if (tx >= (float)s->colpx[sh->cols]) tx = (float)s->colpx[sh->cols] - 0.5f;
    if (ty >= (float)s->rowpx[sh->rows]) ty = (float)s->rowpx[sh->rows] - 0.5f;
    for (c = 0; c < sh->cols - 1; c++) if (tx < (float)s->colpx[c + 1]) break;
    for (r = 0; r < sh->rows - 1; r++) if (ty < (float)s->rowpx[r + 1]) break;
    s->end_r = r;
    s->end_c = c;
}

static int hit_rect(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)x < r.x + r.w &&
           (float)y >= r.y && (float)y < r.y + r.h;
}

/* ------------------------------------------------------------------ */
/* Key handling                                                        */
/* ------------------------------------------------------------------ */

static void move_cell(SheetApp *s, PuiApp *ui, int dr, int dc, int extend)
{
    if (s->editing) return;
    if (extend) {
        s->end_r += dr;
        s->end_c += dc;
    } else {
        s->cur_r += dr;
        s->cur_c += dc;
        s->end_r = s->cur_r;
        s->end_c = s->cur_c;
    }
    clamp_sel(s);
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    pui_mark_dirty(ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (!s) return;
    sheet_app_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (s->editing) {
        if (keysym == XK_Escape) { cancel_edit(s, ui); return; }
        if (keysym == XK_Return || keysym == XK_KP_Enter) {
            commit_edit(s, ui, shift ? -1 : 1, 0);
            return;
        }
        if (keysym == XK_Tab) { commit_edit(s, ui, 0, shift ? -1 : 1); return; }
        if (keysym == XK_Up) { commit_edit(s, ui, -1, 0); return; }
        if (keysym == XK_Down) { commit_edit(s, ui, 1, 0); return; }
        if (keysym == XK_Left) { s->edit_cursor = u8_prev(s->edit, s->edit_cursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Right) { s->edit_cursor = u8_next(s->edit, s->edit_len, s->edit_cursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Home) { s->edit_cursor = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_End) { s->edit_cursor = s->edit_len; pui_mark_dirty(ui); return; }
        if (keysym == XK_BackSpace) { edit_backspace(s); pui_mark_dirty(ui); return; }
        if (keysym == XK_Delete) { edit_delete(s); pui_mark_dirty(ui); return; }
        if (ctrl) {
            if (k == 's') {
                commit_edit(s, ui, 0, 0);
                if (shift) do_save_as(s, ui); else do_save(s, ui);
            }
            return;
        }
        uint32_t cp = 0;
        if (keysym >= 0x20u && keysym <= 0x7Eu) cp = keysym;
        else if (keysym >= 0xA0u && keysym <= 0xFFu) cp = keysym;
        else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
        if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) {
            edit_insert_cp(s, cp);
            pui_mark_dirty(ui);
        }
        return;
    }

    if (keysym == XK_PageUp && ctrl) {
        int n = s->doc.nsheets;
        if (n > 1) switch_sheet(s, ui, (s->doc.active + n - 1) % n);
        return;
    }
    if (keysym == XK_PageDown && ctrl) {
        int n = s->doc.nsheets;
        if (n > 1) switch_sheet(s, ui, (s->doc.active + 1) % n);
        return;
    }
    if (ctrl) {
        switch (k) {
        case 'o': do_open_picker(s, ui); return;
        case 's':
            if (shift) do_save_as(s, ui); else do_save(s, ui);
            return;
        case 'z': if (shift) do_redo(s, ui); else do_undo(s, ui); return;
        case 'y': do_redo(s, ui); return;
        case 'q': try_quit(s, ui); return;
        case 'c': do_copy(s, ui); return;
        case 'v': do_paste(s, ui); return;
        default: break;
        }
        if (keysym == XK_Home) {
            s->cur_r = s->cur_c = s->end_r = s->end_c = 0;
            sheet_app_layout(s, ui);
            sheet_app_ensure_visible(s, ui);
            pui_mark_dirty(ui);
            return;
        }
        if (keysym == XK_End) {
            int mr = -1, mc = -1;
            sh_used_bounds(&s->doc, s->doc.active, &mr, &mc);
            if (mr >= 0 && mc >= 0) {
                s->cur_r = s->end_r = mr;
                s->cur_c = s->end_c = mc;
                clamp_sel(s);
                sheet_app_layout(s, ui);
                sheet_app_ensure_visible(s, ui);
                pui_mark_dirty(ui);
            }
            return;
        }
        return;
    }

    if (keysym == XK_F2) { start_edit_existing(s, ui); return; }
    if (keysym == XK_Escape) {
        if (s->cur_r != s->end_r || s->cur_c != s->end_c) {
            s->end_r = s->cur_r;
            s->end_c = s->cur_c;
            pui_mark_dirty(ui);
        }
        return;
    }
    if (keysym == XK_Left) { move_cell(s, ui, 0, -1, shift); return; }
    if (keysym == XK_Right) { move_cell(s, ui, 0, 1, shift); return; }
    if (keysym == XK_Up) { move_cell(s, ui, -1, 0, shift); return; }
    if (keysym == XK_Down) { move_cell(s, ui, 1, 0, shift); return; }
    if (keysym == XK_Tab) { move_cell(s, ui, 0, shift ? -1 : 1, 0); return; }
    if (keysym == XK_Return || keysym == XK_KP_Enter) { move_cell(s, ui, shift ? -1 : 1, 0, 0); return; }
    if (keysym == XK_PageUp) {
        int page = s->L.last_row >= s->L.first_row ? s->L.last_row - s->L.first_row : 1;
        if (page < 1) page = 1;
        move_cell(s, ui, -page, 0, shift);
        return;
    }
    if (keysym == XK_PageDown) {
        int page = s->L.last_row >= s->L.first_row ? s->L.last_row - s->L.first_row : 1;
        if (page < 1) page = 1;
        move_cell(s, ui, page, 0, shift);
        return;
    }
    if (keysym == XK_Home) {
        if (shift) { s->end_c = 0; } else { s->cur_c = 0; s->end_c = 0; }
        clamp_sel(s);
        sheet_app_layout(s, ui);
        sheet_app_ensure_visible(s, ui);
        pui_mark_dirty(ui);
        return;
    }
    if (keysym == XK_End) {
        int mr = -1, mc = -1;
        sh_used_bounds(&s->doc, s->doc.active, &mr, &mc);
        int target = mc >= 0 ? mc : 0;
        if (shift) { s->end_c = target; } else { s->cur_c = target; s->end_c = target; }
        clamp_sel(s);
        sheet_app_layout(s, ui);
        sheet_app_ensure_visible(s, ui);
        pui_mark_dirty(ui);
        return;
    }
    if (keysym == XK_Delete || keysym == XK_BackSpace) {
        do_clear_selection(s, ui);
        return;
    }
    uint32_t cp = 0;
    if (keysym >= 0x20u && keysym <= 0x7Eu) cp = keysym;
    else if (keysym >= 0xA0u && keysym <= 0xFFu) cp = keysym;
    else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
    if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) {
        start_edit_replace_cp(s, ui, cp);
        return;
    }
}

/* ------------------------------------------------------------------ */
/* Mouse and wheel                                                     */
/* ------------------------------------------------------------------ */

static void click_toolbar(SheetApp *s, PuiApp *ui, PuiRect r, int action)
{
    (void)r;
    if (s->editing) commit_edit(s, ui, 0, 0);
    sheet_app_layout(s, ui);
    switch (action) {
    case 1: do_insert_row(s, ui); break;
    case 2: do_delete_row(s, ui); break;
    case 3: do_insert_col(s, ui); break;
    case 4: do_delete_col(s, ui); break;
    case 5: do_format(s, ui, SH_FMT_GENERAL); break;
    case 6: do_format(s, ui, SH_FMT_TEXT); break;
    case 7: do_format(s, ui, SH_FMT_NUMBER); break;
    case 8: do_format(s, ui, SH_FMT_DATE); break;
    case 9: do_add_sheet(s, ui); break;
    case 10: do_rename_prompt(s, ui); break;
    case 11: do_delete_sheet(s, ui); break;
    default: break;
    }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (!s || button != 1) return;
    if (pui_modal_active(ui)) return;
    sheet_app_layout(s, ui);
    SheetLayout *L = &s->L;
    if (!hit_rect(x, y, L->card)) return;

    struct { PuiRect r; int act; } tb[] = {
        { L->r_add_row, 1 }, { L->r_del_row, 2 }, { L->r_add_col, 3 }, { L->r_del_col, 4 },
        { L->r_fmt_gen, 5 }, { L->r_fmt_text, 6 }, { L->r_fmt_num, 7 }, { L->r_fmt_date, 8 },
        { L->r_add_sheet, 9 }, { L->r_rename_sheet, 10 }, { L->r_del_sheet, 11 }
    };
    for (size_t i = 0; i < sizeof(tb) / sizeof(tb[0]); i++) {
        if (hit_rect(x, y, tb[i].r)) { click_toolbar(s, ui, tb[i].r, tb[i].act); return; }
    }

    if (hit_rect(x, y, L->r_formula)) {
        if (!s->editing) start_edit_existing(s, ui);
        else { s->edit_cursor = s->edit_len; pui_mark_dirty(ui); }
        return;
    }
    if (hit_rect(x, y, L->r_ref)) return;

    for (int i = 0; i < s->doc.nsheets && i < SH_MAX_SHEETS; i++) {
        if (hit_rect(x, y, L->tab_rects[i])) {
            if (s->editing) commit_edit(s, ui, 0, 0);
            switch_sheet(s, ui, i);
            return;
        }
    }

    if (!hit_rect(x, y, L->grid_panel)) return;

    /* Scrollbar tracks and thumbs. */
    if (L->vscroll_track.w > 0.0f && x >= (int)L->vscroll_track.x - 2 && x <= (int)L->vscroll_track.x + 8 &&
        y >= (int)L->body_y && y < (int)(L->body_y + L->usable_h)) {
        if (s->editing) commit_edit(s, ui, 0, 0);
        s->drag_mode = SHUI_DRAG_VSCROLL;
        if (hit_rect(x, y, L->vscroll_thumb))
            L->vscroll_grab = (float)y - L->vscroll_thumb.y;
        else
            L->vscroll_grab = L->vscroll_thumb.h * 0.5f;
        apply_vscroll_y(s, ui, y);
        return;
    }
    if (L->hscroll_track.w > 0.0f && y >= (int)L->hscroll_track.y - 2 && y <= (int)L->hscroll_track.y + 8 &&
        x >= (int)L->col_x0 && x < (int)(L->col_x0 + L->usable_w)) {
        if (s->editing) commit_edit(s, ui, 0, 0);
        s->drag_mode = SHUI_DRAG_HSCROLL;
        if (hit_rect(x, y, L->hscroll_thumb))
            L->hscroll_grab = (float)x - L->hscroll_thumb.x;
        else
            L->hscroll_grab = L->hscroll_thumb.w * 0.5f;
        apply_hscroll_x(s, ui, x);
        return;
    }

    ShSheet *sh = active_sheet(s);
    if (!sh) return;

    /* Column header: resize separator or select column. */
    if ((float)y >= L->gy && (float)y < L->gy + L->header_h &&
        (float)x >= L->col_x0 && (float)x < L->col_x0 + L->usable_w) {
        if (s->editing) { commit_edit(s, ui, 0, 0); sheet_app_layout(s, ui); }
        for (int c = L->first_col; c <= L->last_col && c >= 0 && c < sh->cols; c++) {
            float bx = L->col_x0 + (float)s->colpx[c + 1] - s->scroll_x;
            if (fabsf((float)x - bx) <= 4.0f) {
                s->drag_mode = SHUI_DRAG_COLW;
                L->resize_index = c;
                L->resize_start_px = x;
                L->resize_orig_px = sh->colw[c];
                L->resize_changed = 0;
                pui_mark_dirty(ui);
                return;
            }
        }
        int c = 0;
        if (col_at_x(s, x, &c)) {
            s->cur_r = 0; s->end_r = sh->rows - 1;
            s->cur_c = c; s->end_c = c;
            sheet_app_layout(s, ui);
            sheet_app_ensure_visible(s, ui);
            pui_mark_dirty(ui);
        }
        return;
    }

    /* Row header: resize separator or select row. */
    if ((float)x >= L->body_x && (float)x < L->body_x + L->gutter_w &&
        (float)y >= L->body_y && (float)y < L->body_y + L->usable_h) {
        if (s->editing) { commit_edit(s, ui, 0, 0); sheet_app_layout(s, ui); }
        for (int r = L->first_row; r <= L->last_row && r >= 0 && r < sh->rows; r++) {
            float by = L->body_y + (float)s->rowpx[r + 1] - s->scroll_y;
            if (fabsf((float)y - by) <= 4.0f) {
                s->drag_mode = SHUI_DRAG_ROWH;
                L->resize_index = r;
                L->resize_start_px = y;
                L->resize_orig_px = sh->rowh[r];
                L->resize_changed = 0;
                pui_mark_dirty(ui);
                return;
            }
        }
        int r = 0;
        if (row_at_y(s, y, &r)) {
            s->cur_r = r; s->end_r = r;
            s->cur_c = 0; s->end_c = sh->cols - 1;
            sheet_app_layout(s, ui);
            sheet_app_ensure_visible(s, ui);
            pui_mark_dirty(ui);
        }
        return;
    }

    /* Body cell. */
    if ((float)x >= L->col_x0 && (float)x < L->col_x0 + L->usable_w &&
        (float)y >= L->body_y && (float)y < L->body_y + L->usable_h) {
        if (s->editing) { commit_edit(s, ui, 0, 0); sheet_app_layout(s, ui); }
        int r = 0, c = 0;
        if (!col_at_x(s, x, &c) || !row_at_y(s, y, &r)) return;
        double now = pc_now_ms();
        int dbl = (s->last_click_r == r && s->last_click_c == c &&
                   now - s->last_click_ms < 450.0);
        s->last_click_ms = now;
        s->last_click_r = r;
        s->last_click_c = c;
        s->cur_r = r; s->cur_c = c;
        s->end_r = r; s->end_c = c;
        s->drag_mode = dbl ? SHUI_DRAG_NONE : SHUI_DRAG_CELLS;
        if (dbl) {
            start_edit_existing(s, ui);
        } else {
            sheet_app_layout(s, ui);
            sheet_app_ensure_visible(s, ui);
            pui_mark_dirty(ui);
        }
        return;
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    if (s->drag_mode == SHUI_DRAG_NONE) { pui_mark_dirty(ui); return; }
    sheet_app_layout(s, ui);
    switch (s->drag_mode) {
    case SHUI_DRAG_CELLS:
        set_end_from_point(s, x, y);
        pui_mark_dirty(ui);
        break;
    case SHUI_DRAG_COLW: {
        int neww = s->L.resize_orig_px + (x - s->L.resize_start_px);
        int oldw = active_sheet(s) ? active_sheet(s)->colw[s->L.resize_index] : 0;
        if (sh_set_col_width(&s->doc, s->doc.active, s->L.resize_index, neww) == 0) {
            int after = active_sheet(s)->colw[s->L.resize_index];
            if (after != oldw) s->L.resize_changed = 1;
        }
        sheet_app_layout(s, ui);
        pui_mark_dirty(ui);
        break;
    }
    case SHUI_DRAG_ROWH: {
        int newh = s->L.resize_orig_px + (y - s->L.resize_start_px);
        int oldh = active_sheet(s) ? active_sheet(s)->rowh[s->L.resize_index] : 0;
        if (sh_set_row_height(&s->doc, s->doc.active, s->L.resize_index, newh) == 0) {
            int after = active_sheet(s)->rowh[s->L.resize_index];
            if (after != oldh) s->L.resize_changed = 1;
        }
        sheet_app_layout(s, ui);
        pui_mark_dirty(ui);
        break;
    }
    case SHUI_DRAG_VSCROLL:
        apply_vscroll_y(s, ui, y);
        break;
    case SHUI_DRAG_HSCROLL:
        apply_hscroll_x(s, ui, x);
        break;
    default: break;
    }
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    SheetApp *s = (SheetApp *)ui->user;
    if (!s) return;
    int mode = s->drag_mode;
    s->drag_mode = SHUI_DRAG_NONE;
    if (mode == SHUI_DRAG_COLW && s->L.resize_changed) {
        undo_push(s, ui, "Resize column");
        sheet_status(ui, 1.8, "Resized column");
    } else if (mode == SHUI_DRAG_ROWH && s->L.resize_changed) {
        undo_push(s, ui, "Resize row");
        sheet_status(ui, 1.8, "Resized row");
    }
    s->L.resize_changed = 0;
    pui_mark_dirty(ui);
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (!s || pui_modal_active(ui)) return;
    sheet_app_layout(s, ui);
    if (!hit_rect(x, y, s->L.grid_panel)) return;
    int step = delta > 0 ? -1 : 1;
    if (state & 1u) {
        s->scroll_x += (float)step * 60.0f;
    } else {
        s->scroll_y += (float)step * 60.0f;
    }
    sheet_app_layout(s, ui);
    pui_mark_dirty(ui);
}

static void cb_resize(PuiApp *ui)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (!s) return;
    sheet_app_layout(s, ui);
    sheet_app_ensure_visible(s, ui);
    pui_mark_dirty(ui);
}

static void cb_draw(PuiApp *ui)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (s) sheet_app_draw(s, ui);
}

/* ------------------------------------------------------------------ */
/* Quit guard and topbar                                               */
/* ------------------------------------------------------------------ */

static void discard_cb(PuiApp *ui, int yes)
{
    if (yes) pui_close(ui);
}

static void try_quit(SheetApp *s, PuiApp *ui)
{
    if (!s->dirty) { pui_close(ui); return; }
    if (pui_modal_active(ui)) return;
    pui_confirm_open(ui, "Discard unsaved changes?",
                     "The workbook has unsaved changes. Close without saving?", "Discard", 1, discard_cb);
}

static int cb_close(PuiApp *ui)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (!s || !s->dirty) return 0;
    if (pui_modal_active(ui)) return 1;
    pui_confirm_open(ui, "Discard unsaved changes?",
                     "The workbook has unsaved changes. Close without saving?", "Discard", 1, discard_cb);
    return 1;
}

static void cb_button(PuiApp *ui, int id)
{
    SheetApp *s = (SheetApp *)ui->user;
    if (!s) return;
    if (id == SHUI_BTN_OPEN) do_open_picker(s, ui);
    else if (id == SHUI_BTN_SAVE) do_save(s, ui);
    else if (id == SHUI_BTN_SAVEAS) do_save_as(s, ui);
}

/* ------------------------------------------------------------------ */
/* CLI                                                                 */
/* ------------------------------------------------------------------ */

int sheet_args_requested(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--sheet")) return 1;
        if (!strcmp(a, "--xlsx-to-csv") || !strncmp(a, "--xlsx-to-csv=", 14) ||
            !strcmp(a, "--list-sheets")) return 1;
        if (!strcmp(a, "--mode")) {
            if (i + 1 < argc && !strcmp(argv[i + 1], "sheet")) return 1;
            i++;
            continue;
        }
        if (!strncmp(a, "--mode=", 7)) {
            if (!strcmp(a + 7, "sheet")) return 1;
            continue;
        }
        if (!strcmp(a, "--")) {
            if (i + 1 < argc && (ends_with_ci(argv[i + 1], ".ptable") ||
                                ends_with_ci(argv[i + 1], ".xlsx"))) return 1;
            break;
        }
        if (!strcmp(a, "--theme") || !strcmp(a, "--width") || !strcmp(a, "--height") ||
            !strcmp(a, "--render") || !strcmp(a, "--delimiter")) {
            i++;
            continue;
        }
        if (a[0] == '-') continue;
        if (ends_with_ci(a, ".ptable") || ends_with_ci(a, ".xlsx")) return 1;
    }
    return 0;
}

static void print_sheet_help(void)
{
    printf(
"tablepretty (spreadsheet face) - editable workbook with formulas, .ptable and .xlsx format\n"
"\n"
"Usage:\n"
"  tablepretty --sheet [options] [workbook.ptable|workbook.xlsx|data.csv|data.tsv]\n"
"  tablepretty [options] workbook.ptable|workbook.xlsx   (the extension selects this face)\n"
"  tablepretty --mode sheet [options] [file]\n"
"\n"
"Options:\n"
"  --sheet, --mode sheet     Launch the spreadsheet face\n"
"  --theme light|dark        Start theme (default: light)\n"
"  --width N, --height N     Window/render size (default 1280x840, minimum 940x620)\n"
"  --render OUT.png          Render the current workbook offscreen to PNG and exit\n"
"  --xlsx-to-csv IN.xlsx [OUT.csv]  Convert an .xlsx sheet to CSV without opening a window\n"
"                            (OUT omitted or '-' writes CSV to stdout; default sheet is\n"
"                            the workbook's active sheet). Options below select details.\n"
"  --sheet-name NAME         With --xlsx-to-csv: export the named worksheet\n"
"  --sheet-index N           With --xlsx-to-csv: export worksheet N (1-based)\n"
"  --list-sheets             With --xlsx-to-csv: print worksheet names, one per line, and exit\n"
"  --delimiter CHAR|NAME     With --xlsx-to-csv: output separator (default comma;\n"
"                            supports tab/comma/pipe/semicolon/space or a single character)\n"
"  -o, --output FILE         With --xlsx-to-csv: output file (alternative to positional OUT)\n"
"  --version                 Print the version\n"
"  --help                    Show this help\n"
"\n"
"Workbook: up to 12 sheets, 4096 rows x 64 columns, 100x26 default. CSV/TSV/PSV\n"
"files open as values in Sheet1 (all rows are data). .ptable stores all sheets,\n"
"formulas, formats, widths and heights. .xlsx opens/imports OOXML workbooks\n"
"(sheet names, values, formulas, formats, widths/heights; shared strings,\n"
"inline strings, styles) and exports a minimal .xlsx package. Saving to\n"
".csv/.tsv/.tab/.psv/.scsv exports the active sheet's displayed values.\n"
"\n"
"Formats: General, Text, Number (two decimals), Date (YYYY-MM-DD; dates are days\n"
"since 1970-01-01). Formulas start with '=' and support + - * / ^, unary signs,\n"
"parentheses, comparisons (= <> < > <= >=), \"strings\", cell refs A1/AB12, ranges\n"
"A1:B3, and SUM, AVERAGE/AVG, MIN, MAX, COUNT, IF. Errors: #DIV/0!, #VALUE!,\n"
"#REF!, #NAME?, #CYCLE!.\n"
"\n"
"Mouse and keyboard:\n"
"  Click cell / drag        Select cell / rectangular range\n"
"  Click column/row header  Select whole column/row; drag a header separator to\n"
"                           resize a column (30-400 px) or row (18-160 px)\n"
"  Type                     Start editing the selected cell (replaces contents)\n"
"  F2 / double-click / click formula bar   Edit existing contents\n"
"  While editing            Enter/Down commits and moves down (Shift+Enter up),\n"
"                           Tab commits and moves right (Shift+Tab left), Esc\n"
"                           cancels, Left/Right/Home/End move the text cursor\n"
"  Arrows, Shift+Arrows     Move selected cell / extend range\n"
"  Tab / Shift+Tab          Move right / left; Enter moves down\n"
"  Home / End               First column / last used column; Ctrl+Home A1,\n"
"                           Ctrl+End last used cell\n"
"  PageUp / PageDown        Move up/down one screen\n"
"  Delete / Backspace       Clear all cells (contents and formats) in selection\n"
"  Ctrl+C / Ctrl+V          Copy range as TSV / paste TSV values at selected cell\n"
"  Ctrl+Z / Ctrl+Y          Undo / redo (24 workbook snapshots; Ctrl+Shift+Z redo)\n"
"  Ctrl+O / Ctrl+S / Ctrl+Shift+S  Open / Save / Save As\n"
"  Ctrl+PageUp/PageDown     Previous/next sheet\n"
"  Ctrl+Q or window close   Quit; asks before discarding unsaved changes\n"
"  Ctrl+T (or titlebar button)  Toggle light/dark theme (F2 edits cells here)\n"
"\n"
"Toolbar: +Row -Row +Col -Col | Gen Text Num Date | +Sheet Rename Del Sheet.\n"
"Sheet tabs sit below the grid and switch sheets. Changes are undoable except\n"
"sheet switching and scrolling.\n");
}

/* ------------------------------------------------------------------ */
/* Headless xlsx -> CSV conversion                                     */
/* ------------------------------------------------------------------ */

static char xlsx_delim_arg(const char *arg)
{
    if (!arg) return '\0';
    if (!strcmp(arg, "\\t")) return '\t';
    if (!arg[1]) return arg[0];
    if (!strcasecmp(arg, "tab") || !strcasecmp(arg, "tsv")) return '\t';
    if (!strcasecmp(arg, "comma") || !strcasecmp(arg, "csv")) return ',';
    if (!strcasecmp(arg, "semicolon")) return ';';
    if (!strcasecmp(arg, "pipe") || !strcasecmp(arg, "psv")) return '|';
    if (!strcasecmp(arg, "space")) return ' ';
    return '\0';
}

static int xlsx_to_csv_main(const char *input, const char *output, const char *sheet_name,
                            long long sheet_index, char delim, int list_only)
{
    char path[SH_APP_PATH_MAX], outpath[SH_APP_PATH_MAX], err[512] = "";
    if (!input || !input[0]) {
        fprintf(stderr, "tablepretty: --xlsx-to-csv needs an input .xlsx file\n");
        return 2;
    }
    if (!ends_with_ci(input, ".xlsx")) {
        fprintf(stderr, "tablepretty: --xlsx-to-csv expects an .xlsx input (got '%s')\n", input);
        return 2;
    }
    if (sheet_name && sheet_index > 0) {
        fprintf(stderr, "tablepretty: use either --sheet-name or --sheet-index, not both\n");
        return 2;
    }
    if (resolve_path(input, path, sizeof(path), err, sizeof(err)) != 0) {
        fprintf(stderr, "tablepretty: %s\n", err);
        return 1;
    }
    ShDoc d;
    sh_doc_init(&d);
    if (sh_doc_load(&d, path, err, sizeof(err)) != 0) {
        fprintf(stderr, "tablepretty: %s\n", err[0] ? err : "could not read workbook");
        sh_doc_free(&d);
        return 1;
    }
    if (d.nsheets <= 0) {
        fprintf(stderr, "tablepretty: workbook has no worksheets\n");
        sh_doc_free(&d);
        return 1;
    }
    if (list_only) {
        for (int i = 0; i < d.nsheets; i++) printf("%s\n", d.sheets[i].name);
        sh_doc_free(&d);
        return 0;
    }
    int selected = d.active;
    if (selected < 0 || selected >= d.nsheets) selected = 0;
    if (sheet_name) {
        int found = -1;
        for (int i = 0; i < d.nsheets; i++)
            if (!strcmp(d.sheets[i].name, sheet_name)) { found = i; break; }
        if (found < 0)
            for (int i = 0; i < d.nsheets; i++)
                if (!strcasecmp(d.sheets[i].name, sheet_name)) { found = i; break; }
        if (found < 0) {
            fprintf(stderr, "tablepretty: no worksheet named '%s' (available:", sheet_name);
            for (int i = 0; i < d.nsheets; i++) fprintf(stderr, "%s%s", i ? ", " : " ", d.sheets[i].name);
            fprintf(stderr, ")\n");
            sh_doc_free(&d);
            return 1;
        }
        selected = found;
    } else if (sheet_index > 0) {
        if (sheet_index < 1 || sheet_index > d.nsheets) {
            fprintf(stderr, "tablepretty: --sheet-index must be between 1 and %d\n", d.nsheets);
            sh_doc_free(&d);
            return 2;
        }
        selected = (int)(sheet_index - 1);
    } else if (sheet_index < 0) {
        fprintf(stderr, "tablepretty: --sheet-index must be between 1 and %d\n", d.nsheets);
        sh_doc_free(&d);
        return 2;
    }
    d.active = selected;
    char *csv = NULL;
    size_t len = 0;
    if (sh_export_active_csv(&d, delim ? delim : ',', &csv, &len, err, sizeof(err)) != 0) {
        fprintf(stderr, "tablepretty: %s\n", err[0] ? err : "could not export worksheet as CSV");
        sh_doc_free(&d);
        return 1;
    }
    int rc = 0;
    if (!output || !output[0] || !strcmp(output, "-")) {
        if (len && fwrite(csv, 1, len, stdout) != len) {
            fprintf(stderr, "tablepretty: could not write CSV to standard output\n");
            rc = 1;
        }
        if (fflush(stdout) != 0) {
            fprintf(stderr, "tablepretty: could not flush CSV output\n");
            rc = 1;
        }
    } else {
        if (resolve_path(output, outpath, sizeof(outpath), err, sizeof(err)) != 0) {
            fprintf(stderr, "tablepretty: %s\n", err);
            rc = 1;
        } else if (pc_write_file_atomic(outpath, csv, len, err, sizeof(err)) != 0) {
            fprintf(stderr, "tablepretty: %s\n", err[0] ? err : "could not write CSV output");
            rc = 1;
        }
    }
    free(csv);
    sh_doc_free(&d);
    return rc;
}

static void sheet_app_free(SheetApp *s)
{
    if (!s) return;
    sh_doc_free(&s->doc);
    undo_clear(s);
    free(s->colpx);
    free(s->rowpx);
}

int sheet_cli_main(int argc, char **argv)
{
    const char *file_arg = NULL;
    const char *theme_arg = "light";
    const char *render_out = NULL;
    const char *csv_out = NULL;
    const char *csv_sheet_name = NULL;
    long long csv_sheet_index = 0;
    int csv_mode = 0, csv_list = 0;
    char csv_delim = ',';
    int width = 1280, height = 840;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--sheet")) continue;
        if (!strcmp(a, "--xlsx-to-csv")) { csv_mode = 1; continue; }
        if (!strncmp(a, "--xlsx-to-csv=", 14)) { csv_mode = 1; csv_out = a + 14; continue; }
        if (!strcmp(a, "--list-sheets")) { csv_mode = 1; csv_list = 1; continue; }
        if (!strcmp(a, "--sheet-name") || !strcmp(a, "--sheet-index") || !strcmp(a, "--delimiter") ||
            !strcmp(a, "-o") || !strcmp(a, "--output")) {
            if (i + 1 >= argc) { fprintf(stderr, "tablepretty: %s needs a value\n", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--sheet-name")) csv_sheet_name = v;
            else if (!strcmp(a, "--sheet-index")) {
                if (pc_parse_i64(v, &csv_sheet_index) != 0 || csv_sheet_index <= 0) {
                    fprintf(stderr, "tablepretty: --sheet-index needs a positive integer\n");
                    return 2;
                }
            } else if (!strcmp(a, "--delimiter")) {
                csv_delim = xlsx_delim_arg(v);
                if (!csv_delim) { fprintf(stderr, "tablepretty: invalid delimiter '%s'\n", v); return 2; }
            } else csv_out = v;
            continue;
        }
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_sheet_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("tablepretty 1.0\n"); return 0; }
        if (!strcmp(a, "--mode") || !strcmp(a, "--theme") || !strcmp(a, "--render") ||
            !strcmp(a, "--width") || !strcmp(a, "--height")) {
            if (i + 1 >= argc) { fprintf(stderr, "tablepretty: %s needs a value\n", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--mode")) {
                if (strcmp(v, "sheet") != 0) { fprintf(stderr, "tablepretty: --mode must be sheet here\n"); return 2; }
            } else if (!strcmp(a, "--theme")) theme_arg = v;
            else if (!strcmp(a, "--render")) render_out = v;
            else {
                long long n = 0;
                if (pc_parse_i64(v, &n) != 0) { fprintf(stderr, "tablepretty: %s needs an integer\n", a); return 2; }
                if (!strcmp(a, "--width")) {
                    if (n < 940 || n > 8192) { fprintf(stderr, "tablepretty: --width must be 940..8192\n"); return 2; }
                    width = (int)n;
                } else {
                    if (n < 620 || n > 8192) { fprintf(stderr, "tablepretty: --height must be 620..8192\n"); return 2; }
                    height = (int)n;
                }
            }
            continue;
        }
        if (!strncmp(a, "--mode=", 7)) {
            if (strcmp(a + 7, "sheet") != 0) { fprintf(stderr, "tablepretty: --mode must be sheet here\n"); return 2; }
            continue;
        }
        if (!strncmp(a, "--theme=", 8)) { theme_arg = a + 8; continue; }
        if (!strncmp(a, "--render=", 9)) { render_out = a + 9; continue; }
        if (!strncmp(a, "--sheet-name=", 13)) { csv_sheet_name = a + 13; continue; }
        if (!strncmp(a, "--sheet-index=", 14)) {
            if (pc_parse_i64(a + 14, &csv_sheet_index) != 0 || csv_sheet_index <= 0) {
                fprintf(stderr, "tablepretty: --sheet-index needs a positive integer\n");
                return 2;
            }
            continue;
        }
        if (!strncmp(a, "--delimiter=", 12)) {
            csv_delim = xlsx_delim_arg(a + 12);
            if (!csv_delim) { fprintf(stderr, "tablepretty: invalid delimiter '%s'\n", a + 12); return 2; }
            continue;
        }
        if (!strncmp(a, "--output=", 9)) { csv_out = a + 9; continue; }
        if (!strncmp(a, "--width=", 8) || !strncmp(a, "--height=", 9)) {
            const char *v = strchr(a, '=') + 1;
            long long n = 0;
            if (pc_parse_i64(v, &n) != 0) { fprintf(stderr, "tablepretty: invalid number '%s'\n", v); return 2; }
            if (!strncmp(a, "--width=", 8)) {
                if (n < 940 || n > 8192) { fprintf(stderr, "tablepretty: --width must be 940..8192\n"); return 2; }
                width = (int)n;
            } else {
                if (n < 620 || n > 8192) { fprintf(stderr, "tablepretty: --height must be 620..8192\n"); return 2; }
                height = (int)n;
            }
            continue;
        }
        if (!strcmp(a, "--")) {
            if (i + 1 < argc) {
                if (file_arg) { fprintf(stderr, "tablepretty: only one file is supported\n"); return 2; }
                file_arg = argv[++i];
            }
            continue;
        }
        if (a[0] == '-' && a[1]) {
            fprintf(stderr, "tablepretty: unknown option %s (try --help)\n", a);
            return 2;
        }
        if (!file_arg) file_arg = a;
        else if (csv_mode && !csv_out) csv_out = a;
        else { fprintf(stderr, "tablepretty: only one input file is supported\n"); return 2; }
    }
    if (strcmp(theme_arg, "light") != 0 && strcmp(theme_arg, "dark") != 0) {
        fprintf(stderr, "tablepretty: --theme must be light or dark\n");
        return 2;
    }
    if (csv_mode)
        return xlsx_to_csv_main(file_arg, csv_out, csv_sheet_name, csv_sheet_index, csv_delim, csv_list);
    if (csv_sheet_name || csv_sheet_index || csv_list) {
        fprintf(stderr, "tablepretty: --list-sheets/--sheet-name/--sheet-index require --xlsx-to-csv\n");
        return 2;
    }

    SheetApp *s = (SheetApp *)calloc(1, sizeof(SheetApp));
    if (!s) { fprintf(stderr, "tablepretty: out of memory\n"); return 1; }
    sh_doc_init(&s->doc);
    s->dark = !strcmp(theme_arg, "dark");
    s->undo_saved = -1;
    s->drag_mode = SHUI_DRAG_NONE;
    if (file_arg) {
        char full[SH_APP_PATH_MAX], err[512] = "";
        if (resolve_path(file_arg, full, sizeof(full), err, sizeof(err)) != 0) {
            fprintf(stderr, "tablepretty: %s\n", err);
            sheet_app_free(s);
            free(s);
            return 1;
        }
        if (sh_doc_load(&s->doc, full, err, sizeof(err)) != 0) {
            fprintf(stderr, "tablepretty: %s\n", err[0] ? err : "could not open workbook");
            sheet_app_free(s);
            free(s);
            return 1;
        }
        snprintf(s->path, sizeof(s->path), "%s", full);
    } else {
        int idx = -1;
        char err[256] = "";
        if (sh_doc_add_sheet(&s->doc, NULL, &idx, err, sizeof(err)) != 0) {
            fprintf(stderr, "tablepretty: %s\n", err);
            sheet_app_free(s);
            free(s);
            return 1;
        }
    }
    sh_recalc(&s->doc);
    clamp_sel(s);
    if (undo_reset(s, file_arg ? "Open" : "New") != 0) {
        fprintf(stderr, "tablepretty: out of memory\n");
        sheet_app_free(s);
        free(s);
        return 1;
    }

    if (font_init(NULL) != 0) {
        fprintf(stderr, "tablepretty: could not load fonts\n");
        sheet_app_free(s);
        free(s);
        return 1;
    }

    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "tablepretty";
    spec.brand_glyph = "tb";
    spec.width = width;
    spec.height = height;
    spec.min_width = 940;
    spec.min_height = 620;
    spec.dark = s->dark;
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
    spec.f2_edit = 1;

    PuiApp ui;
    if (pui_app_init(&ui, &spec) != 0) {
        fprintf(stderr, "tablepretty: could not initialize UI\n");
        sheet_app_free(s);
        free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, SHUI_BTN_OPEN, "Open", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, SHUI_BTN_SAVE, "Save", "Ctrl+S", PUI_BTN_PRIMARY);
    pui_add_button(&ui, SHUI_BTN_SAVEAS, "Save As", "Ctrl+Shift+S", PUI_BTN_NORMAL);

    sheet_update_labels(s, &ui);
    sheet_update_status_right(s, &ui);
    sheet_app_layout(s, &ui);
    sheet_app_ensure_visible(s, &ui);
    if (file_arg) sheet_status(&ui, 3.0, "Opened %s \xC2\xB7 %d sheet%s", pc_basename(s->path),
                               s->doc.nsheets, s->doc.nsheets == 1 ? "" : "s");
    else sheet_status(&ui, 3.0, "New workbook \xE2\x80\x94 type to edit, F2 edits a cell");

    int rc;
    if (render_out) {
        pui_mark_dirty(&ui);
        rc = pui_render_png(&ui, render_out) == 0 ? 0 : 1;
    } else {
        rc = pui_run(&ui);
    }
    pui_app_shutdown(&ui);
    sheet_app_free(s);
    free(s);
    font_shutdown();
    return rc;
}
