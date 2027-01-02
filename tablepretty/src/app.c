/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - tablepretty table mode: model state, layout, sort/filter/transforms, undo, file I/O. */
#define _GNU_SOURCE
#include "app.h"
#include "sheetapp.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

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
#define XK_Insert    0xFF63u
#define XK_space     0x20u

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
static void join_prompt_cb(PuiApp *ui, const char *text);
static void discard_cb(PuiApp *ui, int yes);

static void do_open_picker(App *s, PuiApp *ui);
static void do_save(App *s, PuiApp *ui);
static void do_save_as(App *s, PuiApp *ui);
static void do_copy(App *s, PuiApp *ui);
static void do_paste(App *s, PuiApp *ui);
static void do_sort(App *s, PuiApp *ui, int dir);
static void do_unique(App *s, PuiApp *ui);
static void do_keep_col(App *s, PuiApp *ui);
static void do_delete_col(App *s, PuiApp *ui);
static void do_join_prompt(App *s, PuiApp *ui);
static void do_undo(App *s, PuiApp *ui);
static void do_redo(App *s, PuiApp *ui);
static void try_quit(App *s, PuiApp *ui);
static void query_changed(App *s, PuiApp *ui);
static void clear_query(App *s, PuiApp *ui);

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

void tp_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[360];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void tp_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title ? title : "Error", msg ? msg : "Unknown error", "OK", 0, NULL);
}

static int ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static int ci_contains(const char *hay, const char *needle)
{
    if (!needle || !needle[0]) return 1;
    for (const char *p = hay; *p; p++) {
        const char *h = p, *q = needle;
        while (*h && *q && tolower((unsigned char)*h) == tolower((unsigned char)*q)) { h++; q++; }
        if (!*q) return 1;
    }
    return 0;
}

static size_t u8_prev(const char *s, size_t pos)
{
    if (pos == 0) return 0;
    pos--;
    while (pos > 0 && ((unsigned char)s[pos] & 0xC0) == 0x80) pos--;
    return pos;
}

static size_t u8_next(const char *s, size_t len, size_t pos)
{
    if (pos >= len) return len;
    int adv = 1;
    pc_utf8_decode(s + pos, len - pos, &adv);
    if (adv < 1) adv = 1;
    if (pos + (size_t)adv > len) return len;
    return pos + (size_t)adv;
}

static char *trim_copy(const char *s)
{
    if (!s) s = "";
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) n--;
    char *out = (char *)malloc(n + 1u);
    if (!out) return NULL;
    memcpy(out, s, n);
    out[n] = '\0';
    return out;
}

static int resolve_path(const char *in, char *out, size_t cap, char *err, size_t errcap)
{
    char *tmp = trim_copy(in ? in : "");
    if (!tmp) { snprintf(err, errcap, "Out of memory"); return -1; }
    if (!tmp[0]) { free(tmp); snprintf(err, errcap, "Path is empty"); return -1; }
    char expanded[TP_PATH_MAX * 2];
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
    char abs[TP_PATH_MAX * 2];
    if (pc_path_abs(expanded, abs, sizeof(abs)) != 0) {
        snprintf(err, errcap, "Path is too long"); return -1;
    }
    pc_path_slashes(abs);
    char real[TP_PATH_MAX * 2];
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

static void column_letter(int idx, char *out, size_t cap)
{
    if (cap == 0) return;
    char tmp[16];
    int n = 0;
    idx++;
    while (idx > 0 && n < 12) {
        idx--;
        tmp[n++] = (char)('A' + (idx % 26));
        idx /= 26;
    }
    size_t at = 0;
    while (n > 0 && at + 1 < cap) out[at++] = tmp[--n];
    out[at] = '\0';
}

void tp_column_label(const App *s, int col, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (s && col >= 0 && col < s->table.ncols) {
        if (s->table.has_header && s->table.nrows > 0) {
            const char *h = tp_cell(&s->table, 0, col);
            if (h && h[0]) {
                if (strlen(h) >= cap) {
                    memcpy(out, h, cap - 1u);
                    out[cap - 1u] = '\0';
                } else {
                    snprintf(out, cap, "%s", h);
                }
                return;
            }
        }
        column_letter(col, out, cap);
    }
}

int tp_cell_matches(const App *s, int abs_row, int col)
{
    if (!s || !s->query[0]) return 0;
    if (s->scope_column && col != s->filter_col) return 0;
    return ci_contains(tp_cell(&s->table, abs_row, col), s->query);
}

void tp_update_labels(App *s, PuiApp *ui)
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
        char tmp[310];
        snprintf(tmp, sizeof(tmp), "%s*", name);
        pui_set_chip(ui, "%s", tmp);
        pui_set_title(ui, "tablepretty \xE2\x80\x94 %s*", name);
    } else {
        pui_set_chip(ui, "%s", name);
        pui_set_title(ui, "tablepretty \xE2\x80\x94 %s", name);
    }
}

void tp_update_status_right(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    int ndata = tp_data_rows(&s->table);
    if (s->table.nrows == 0 || s->table.ncols == 0) {
        pui_set_status_right(ui, "empty table");
        return;
    }
    if (s->query[0]) {
        pui_set_status_right(ui, "%d of %d rows \xC2\xB7 %d cols", s->nview, ndata, s->table.ncols);
    } else {
        pui_set_status_right(ui, "%d rows \xC2\xB7 %d cols", ndata, s->table.ncols);
    }
}

/* ------------------------------------------------------------------ */
/* View, widths and selection                                          */
/* ------------------------------------------------------------------ */

void tp_app_rebuild_view(App *s)
{
    if (!s) return;
    const Table *t = &s->table;
    int ndata = tp_data_rows(t);
    if (ndata <= 0) {
        s->nview = 0;
        s->sel_row = 0;
        if (s->table.ncols <= 0) s->sel_col = 0;
        return;
    }
    if (ndata > s->view_cap) {
        int ncap = s->view_cap ? s->view_cap : 256;
        while (ncap < ndata) ncap *= 2;
        int *nv = (int *)realloc(s->view, sizeof(int) * (size_t)ncap);
        if (!nv) { s->nview = 0; return; }
        s->view = nv;
        s->view_cap = ncap;
    }
    if (s->sel_col < 0) s->sel_col = 0;
    if (s->table.ncols > 0 && s->sel_col >= s->table.ncols) s->sel_col = s->table.ncols - 1;
    if (s->table.ncols == 0) s->sel_col = 0;
    int ds = tp_data_start(t);
    int n = 0;
    int scope = s->scope_column ? s->filter_col : -1;
    if (!s->query[0]) {
        for (int i = 0; i < ndata; i++) s->view[n++] = ds + i;
    } else {
        for (int i = 0; i < ndata; i++) {
            int absr = ds + i;
            if (tp_row_matches(t, absr, s->query, scope)) s->view[n++] = absr;
        }
    }
    s->nview = n;
    if (s->nview <= 0) {
        s->sel_row = 0;
    } else {
        if (s->sel_row < 0) s->sel_row = 0;
        if (s->sel_row >= s->nview) s->sel_row = s->nview - 1;
    }
}

void tp_ensure_widths(App *s)
{
    if (!s) return;
    if (!s->widths_dirty && s->ncols_w == s->table.ncols && (s->table.ncols == 0 || s->colw)) return;
    int ncols = s->table.ncols;
    if (ncols <= 0) {
        free(s->colw);
        s->colw = NULL;
        s->ncols_w = 0;
        s->widths_dirty = 0;
        return;
    }
    int *nw = (int *)realloc(s->colw, sizeof(int) * (size_t)ncols);
    if (!nw) { s->widths_dirty = 0; return; }
    s->colw = nw;
    s->ncols_w = ncols;
    int sample = s->table.nrows < 300 ? s->table.nrows : 300;
    for (int c = 0; c < ncols; c++) {
        char lab[300];
        tp_column_label(s, c, lab, sizeof(lab));
        float w = gfx_text_width(FONT_SANS_BOLD, 10, lab, strlen(lab), 0.0f) + 26.0f;
        for (int r = 0; r < sample; r++) {
            const char *cell = tp_cell(&s->table, r, c);
            float cw = gfx_text_width(FONT_SANS, 11, cell, strlen(cell), 0.0f) + 24.0f;
            if (cw > w) w = cw;
        }
        if (w < 72.0f) w = 72.0f;
        if (w > 320.0f) w = 320.0f;
        s->colw[c] = (int)(w + 0.5f);
    }
    s->widths_dirty = 0;
}

static float col_screen_x(const App *s, int col)
{
    float x = s->L.col_x0 - s->scroll_x;
    for (int c = 0; c < col && c < s->table.ncols; c++) x += (float)s->colw[c];
    return x;
}

static int col_at_x(const App *s, int x)
{
    if (x < (int)s->L.col_x0 || x >= (int)(s->L.col_x0 + s->L.usable_w)) return -1;
    for (int c = 0; c < s->table.ncols; c++) {
        float cx = col_screen_x(s, c);
        float w = (float)s->colw[c];
        if ((float)x >= cx && (float)x < cx + w) return c;
    }
    return -1;
}

static void clamp_scroll(App *s)
{
    int ndata = s->nview;
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    int maxrow = ndata > vis ? ndata - vis : 0;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxrow) s->scroll_row = maxrow;
    if (s->scroll_x < 0.0f) s->scroll_x = 0.0f;
    if (s->scroll_x > s->L.max_scroll_x) s->scroll_x = s->L.max_scroll_x;
}

void tp_app_layout(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    s->L.card = (PuiRect){ cx, cy, cw, ch };

    float ty = cy + 10.0f, th = 28.0f, x = cx + 12.0f, gap = 6.0f;
    struct { PuiRect *r; float w; } btns[] = {
        { &s->L.r_sort_asc, 72.0f }, { &s->L.r_sort_desc, 72.0f }, { &s->L.r_unique, 64.0f },
        { &s->L.r_keep, 70.0f }, { &s->L.r_delete, 78.0f }, { &s->L.r_join, 60.0f },
        { &s->L.r_copy, 52.0f }, { &s->L.r_paste, 72.0f }
    };
    for (size_t i = 0; i < sizeof(btns) / sizeof(btns[0]); i++) {
        *btns[i].r = (PuiRect){ x, ty, btns[i].w, th };
        x += btns[i].w + gap;
    }

    float qy = cy + 46.0f;
    s->L.r_clear = (PuiRect){ cx + cw - 12.0f - 56.0f, qy + 2.0f, 56.0f, 28.0f };
    s->L.r_scope = (PuiRect){ s->L.r_clear.x - 8.0f - 122.0f, qy + 2.0f, 122.0f, 28.0f };
    s->L.query_field = (PuiRect){ cx + 12.0f, qy + 1.0f, s->L.r_scope.x - 8.0f - (cx + 12.0f), 30.0f };

    float top = cy + 88.0f;
    float bottom = cy + ch - 14.0f;
    float ph = bottom - top;
    if (ph < 100.0f) ph = 100.0f;
    float iw = cw >= 1100.0f ? 280.0f : 240.0f;
    float gw = cw - 24.0f - iw - 10.0f;
    if (gw < 300.0f) {
        gw = 300.0f;
        iw = cw - 24.0f - gw - 10.0f;
        if (iw < 160.0f) iw = 160.0f;
    }
    s->L.grid_panel = (PuiRect){ cx + 12.0f, top, gw, ph };
    s->L.insp_panel = (PuiRect){ s->L.grid_panel.x + gw + 10.0f, top, iw, ph };

    tp_ensure_widths(s);
    float gx = s->L.grid_panel.x + 10.0f;
    float gy = s->L.grid_panel.y + 10.0f;
    float inner_w = s->L.grid_panel.w - 20.0f;
    float inner_h = s->L.grid_panel.h - 20.0f;
    s->L.header_x = gx;
    s->L.header_y = gy;
    s->L.header_h = 30.0f;
    s->L.header_row = (PuiRect){ gx, gy, inner_w, 30.0f };
    s->L.body_rect = (PuiRect){ gx, gy + 36.0f, inner_w, inner_h - 36.0f };
    if (s->L.body_rect.h < 40.0f) s->L.body_rect.h = 40.0f;
    s->L.body_x = s->L.body_rect.x;
    s->L.body_y = s->L.body_rect.y;
    s->L.row_h = 28.0f;
    s->L.gutter_w = 48.0f;
    s->L.col_x0 = s->L.body_rect.x + s->L.gutter_w;
    s->L.usable_w = s->L.body_rect.w - s->L.gutter_w - 10.0f;
    if (s->L.usable_w < 40.0f) s->L.usable_w = 40.0f;
    s->L.usable_h = s->L.body_rect.h - 10.0f;
    if (s->L.usable_h < 28.0f) s->L.usable_h = 28.0f;
    int vis = (int)(s->L.usable_h / s->L.row_h);
    if (vis < 1) vis = 1;
    s->L.visible_rows = vis;
    float total = 0.0f;
    for (int c = 0; c < s->table.ncols && s->colw; c++) total += (float)s->colw[c];
    s->L.total_col_w = total;
    s->L.max_scroll_x = total > s->L.usable_w ? total - s->L.usable_w : 0.0f;
    clamp_scroll(s);

    int maxrow = s->nview > vis ? s->nview - vis : 0;
    s->L.show_vscroll = s->nview > vis;
    s->L.show_hscroll = s->L.max_scroll_x > 0.5f;
    if (s->L.show_vscroll) {
        float th_h = s->L.usable_h * (float)vis / (float)s->nview;
        if (th_h < 24.0f) th_h = 24.0f;
        if (th_h > s->L.usable_h) th_h = s->L.usable_h;
        float frac = maxrow > 0 ? (float)s->scroll_row / (float)maxrow : 0.0f;
        float tx = s->L.body_rect.x + s->L.body_rect.w - 9.0f;
        float ty2 = s->L.body_y;
        s->L.vscroll_track = (PuiRect){ tx - 2.0f, ty2, 9.0f, s->L.usable_h };
        s->L.vscroll_thumb = (PuiRect){ tx, ty2 + (s->L.usable_h - th_h) * frac, 5.0f, th_h };
    } else {
        memset(&s->L.vscroll_track, 0, sizeof(PuiRect));
        memset(&s->L.vscroll_thumb, 0, sizeof(PuiRect));
    }
    if (s->L.show_hscroll) {
        float th_w = s->L.usable_w * (s->L.usable_w / s->L.total_col_w);
        if (th_w < 24.0f) th_w = 24.0f;
        if (th_w > s->L.usable_w) th_w = s->L.usable_w;
        float frac = s->L.max_scroll_x > 0.0f ? s->scroll_x / s->L.max_scroll_x : 0.0f;
        float tx = s->L.col_x0;
        float ty2 = s->L.body_rect.y + s->L.body_rect.h - 9.0f;
        s->L.hscroll_track = (PuiRect){ tx, ty2 - 2.0f, s->L.usable_w, 9.0f };
        s->L.hscroll_thumb = (PuiRect){ tx + (s->L.usable_w - th_w) * frac, ty2, th_w, 5.0f };
    } else {
        memset(&s->L.hscroll_track, 0, sizeof(PuiRect));
        memset(&s->L.hscroll_thumb, 0, sizeof(PuiRect));
    }
}

void tp_ensure_visible(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    tp_app_layout(s, ui);
    if (s->nview <= 0) return;
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    if (s->sel_row < s->scroll_row) s->scroll_row = s->sel_row;
    if (s->sel_row >= s->scroll_row + vis) s->scroll_row = s->sel_row - vis + 1;
    int maxrow = s->nview > vis ? s->nview - vis : 0;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxrow) s->scroll_row = maxrow;
    if (s->table.ncols > 0 && s->colw) {
        float x = 0.0f, w = 0.0f;
        for (int c = 0; c < s->sel_col && c < s->table.ncols; c++) x += (float)s->colw[c];
        w = (float)s->colw[s->sel_col < s->table.ncols ? s->sel_col : s->table.ncols - 1];
        if (x < s->scroll_x) s->scroll_x = x;
        if (x + w > s->scroll_x + s->L.usable_w) s->scroll_x = x + w - s->L.usable_w;
        if (s->scroll_x < 0.0f) s->scroll_x = 0.0f;
        if (s->scroll_x > s->L.max_scroll_x) s->scroll_x = s->L.max_scroll_x;
    }
}

/* ------------------------------------------------------------------ */
/* Undo / redo                                                         */
/* ------------------------------------------------------------------ */

static void undo_clear(App *s)
{
    for (int i = 0; i < s->undo_count; i++) tp_table_free(&s->undo[i].table);
    s->undo_count = 0;
    s->undo_cur = 0;
    s->undo_saved = -1;
}

static int undo_reset(App *s, const char *action)
{
    undo_clear(s);
    Table snap;
    if (tp_table_clone(&s->table, &snap) != 0) {
        s->undo_count = 0;
        s->undo_cur = 0;
        s->undo_saved = -1;
        s->dirty = 1;
        return -1;
    }
    s->undo[0].table = snap;
    snprintf(s->undo[0].action, sizeof(s->undo[0].action), "%s", action ? action : "Edit");
    s->undo_count = 1;
    s->undo_cur = 0;
    s->undo_saved = 0;
    s->dirty = 0;
    return 0;
}

static void app_reset_view_state(App *s)
{
    s->query[0] = '\0';
    s->qcursor = 0;
    s->focus = TP_FOCUS_GRID;
    s->scope_column = 0;
    s->filter_col = 0;
    s->sort_col = -1;
    s->sort_dir = 0;
    s->col_selected = 0;
    s->sel_row = 0;
    s->sel_col = 0;
    s->scroll_x = 0.0f;
    s->scroll_row = 0;
    s->widths_dirty = 1;
    s->drag_mode = 0;
    tp_app_rebuild_view(s);
}

/* Apply a new table produced by a transformation, pushing an undo snapshot. */
static int apply_new_table(App *s, PuiApp *ui, Table *newt, const char *action,
                           const char *status)
{
    Table snap;
    if (tp_table_clone(newt, &snap) != 0) {
        tp_error(ui, "Out of memory", "Could not create an undo snapshot.");
        tp_table_free(newt);
        return -1;
    }
    if (s->undo_cur + 1 < s->undo_count) {
        for (int i = s->undo_cur + 1; i < s->undo_count; i++) tp_table_free(&s->undo[i].table);
        if (s->undo_saved > s->undo_cur) s->undo_saved = -1;
        s->undo_count = s->undo_cur + 1;
    }
    if (s->undo_count >= TP_UNDO_MAX) {
        tp_table_free(&s->undo[0].table);
        for (int i = 1; i < s->undo_count; i++) s->undo[i - 1] = s->undo[i];
        s->undo_count--;
        s->undo_cur--;
        if (s->undo_saved == 0) s->undo_saved = -1;
        else if (s->undo_saved > 0) s->undo_saved--;
    }
    tp_table_free(&s->table);
    s->table = *newt;
    memset(newt, 0, sizeof(*newt));
    s->undo[s->undo_count].table = snap;
    snprintf(s->undo[s->undo_count].action, sizeof(s->undo[s->undo_count].action), "%s",
             action ? action : "Edit");
    s->undo_count++;
    s->undo_cur = s->undo_count - 1;
    s->dirty = !(s->undo_saved >= 0 && s->undo_saved == s->undo_cur);
    if (s->sel_col < 0) s->sel_col = 0;
    if (s->table.ncols > 0 && s->sel_col >= s->table.ncols) s->sel_col = s->table.ncols - 1;
    if (s->table.ncols == 0) s->sel_col = 0;
    s->col_selected = 0;
    s->sort_col = -1;
    s->sort_dir = 0;
    if (s->scope_column) {
        if (s->table.ncols == 0) s->scope_column = 0;
        else if (s->filter_col >= s->table.ncols) s->filter_col = s->table.ncols - 1;
    }
    s->scroll_row = 0;
    s->scroll_x = 0.0f;
    s->sel_row = 0;
    s->widths_dirty = 1;
    tp_app_rebuild_view(s);
    tp_app_layout(s, ui);
    tp_ensure_visible(s, ui);
    tp_update_labels(s, ui);
    tp_update_status_right(s, ui);
    if (status) tp_status(ui, 3.0, "%s", status);
    pui_mark_dirty(ui);
    return 0;
}

static int restore_undo_index(App *s, PuiApp *ui, int idx)
{
    if (idx < 0 || idx >= s->undo_count) return -1;
    Table copy;
    if (tp_table_clone(&s->undo[idx].table, &copy) != 0) {
        tp_error(ui, "Out of memory", "Could not restore the undo snapshot.");
        return -1;
    }
    tp_table_free(&s->table);
    s->table = copy;
    s->undo_cur = idx;
    s->dirty = !(s->undo_saved >= 0 && s->undo_saved == s->undo_cur);
    s->query[0] = '\0';
    s->qcursor = 0;
    s->focus = TP_FOCUS_GRID;
    s->scope_column = 0;
    s->filter_col = 0;
    s->sort_col = -1;
    s->sort_dir = 0;
    s->col_selected = 0;
    s->sel_row = 0;
    s->scroll_row = 0;
    s->scroll_x = 0.0f;
    if (s->table.ncols > 0 && s->sel_col >= s->table.ncols) s->sel_col = s->table.ncols - 1;
    if (s->table.ncols == 0) s->sel_col = 0;
    s->widths_dirty = 1;
    tp_app_rebuild_view(s);
    tp_app_layout(s, ui);
    tp_update_labels(s, ui);
    tp_update_status_right(s, ui);
    pui_mark_dirty(ui);
    return 0;
}

static void do_undo(App *s, PuiApp *ui)
{
    if (s->undo_cur <= 0) { tp_status(ui, 2.0, "Nothing to undo"); return; }
    char action[80];
    snprintf(action, sizeof(action), "%s", s->undo[s->undo_cur].action);
    if (restore_undo_index(s, ui, s->undo_cur - 1) == 0)
        tp_status(ui, 2.5, "Undo: %s", action);
}

static void do_redo(App *s, PuiApp *ui)
{
    if (s->undo_cur + 1 >= s->undo_count) { tp_status(ui, 2.0, "Nothing to redo"); return; }
    char action[80];
    snprintf(action, sizeof(action), "%s", s->undo[s->undo_cur + 1].action);
    if (restore_undo_index(s, ui, s->undo_cur + 1) == 0)
        tp_status(ui, 2.5, "Redo: %s", action);
}

/* ------------------------------------------------------------------ */
/* File open / save                                                    */
/* ------------------------------------------------------------------ */

static void install_loaded_table(App *s, PuiApp *ui, Table *nt, const char *path,
                                 char delim, const char *status)
{
    tp_table_free(&s->table);
    s->table = *nt;
    memset(nt, 0, sizeof(*nt));
    snprintf(s->path, sizeof(s->path), "%s", path ? path : "");
    s->delimiter = delim ? delim : ',';
    app_reset_view_state(s);
    undo_reset(s, "Open");
    s->dirty = 0;
    tp_app_layout(s, ui);
    tp_ensure_visible(s, ui);
    tp_update_labels(s, ui);
    tp_update_status_right(s, ui);
    if (status) tp_status(ui, 3.0, "%s", status);
    pui_mark_dirty(ui);
}

static int load_file(App *s, PuiApp *ui, const char *raw_path)
{
    char full[TP_PATH_MAX], err[256] = "";
    if (resolve_path(raw_path, full, sizeof(full), err, sizeof(err)) != 0) {
        tp_error(ui, "Cannot open table", err);
        return -1;
    }
    Table nt;
    char used = 0;
    if (tp_parse_file(full, 0, s->default_header, &nt, err, sizeof(err), &used) != 0) {
        tp_error(ui, "Cannot open table", err[0] ? err : "The file could not be parsed.");
        return -1;
    }
    char st[512];
    snprintf(st, sizeof(st), "Opened %s \xC2\xB7 %d rows \xC2\xB7 %d cols",
             pc_basename(full), tp_data_rows(&nt), nt.ncols);
    install_loaded_table(s, ui, &nt, full, used, st);
    return 0;
}

static void open_pick_cb(PuiApp *ui, char **paths, int count)
{
    App *s = (App *)ui->user;
    if (!s || count <= 0 || !paths || !paths[0]) return;
    load_file(s, ui, paths[0]);
}

static void do_open_picker(App *s, PuiApp *ui)
{
    char dir[TP_PATH_MAX];
    if (s->path[0]) pc_dirname(s->path, dir, sizeof(dir));
    else snprintf(dir, sizeof(dir), ".");
    if (!dir[0]) snprintf(dir, sizeof(dir), ".");
    pui_picker_open(ui, "Open table", dir, PUI_PICK_OPEN,
                    "csv,tsv,dsv,tab,txt,psv,scsv", open_pick_cb);
}

static int save_file(App *s, PuiApp *ui, const char *raw_path)
{
    char full[TP_PATH_MAX], err[256] = "";
    if (resolve_path(raw_path, full, sizeof(full), err, sizeof(err)) != 0) {
        tp_error(ui, "Cannot save table", err);
        return -1;
    }
    if (tp_write_table(full, &s->table, s->delimiter, err, sizeof(err)) != 0) {
        tp_error(ui, "Cannot save table", err[0] ? err : "The file could not be written.");
        return -1;
    }
    snprintf(s->path, sizeof(s->path), "%s", full);
    s->delimiter = tp_delim_for_path(full, s->delimiter);
    s->undo_saved = s->undo_cur;
    s->dirty = 0;
    tp_update_labels(s, ui);
    tp_update_status_right(s, ui);
    tp_status(ui, 3.0, "Saved %s", full);
    pui_mark_dirty(ui);
    return 0;
}

static void save_prompt_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    if (s) save_file(s, ui, text);
}

static void do_save_as(App *s, PuiApp *ui)
{
    char initial[TP_PATH_MAX];
    snprintf(initial, sizeof(initial), "%s", s->path[0] ? s->path : "table.csv");
    pui_prompt_open(ui, "Save table as", initial,
                    "CSV/TSV/DSV path (.tsv/.tab = tab, .csv = comma)", save_prompt_cb);
}

static void do_save(App *s, PuiApp *ui)
{
    if (s->path[0]) save_file(s, ui, s->path);
    else do_save_as(s, ui);
}

/* ------------------------------------------------------------------ */
/* Transformations and clipboard                                       */
/* ------------------------------------------------------------------ */

static void do_sort(App *s, PuiApp *ui, int dir)
{
    if (s->table.ncols == 0 || s->nview <= 0) { tp_status(ui, 2.0, "No rows to sort"); return; }
    int ndata = tp_data_rows(&s->table);
    if (ndata <= 1) { tp_status(ui, 2.0, "Need at least two data rows to sort"); return; }
    int col = s->sel_col;
    if (col < 0 || col >= s->table.ncols) col = 0;
    int *order = (int *)malloc(sizeof(int) * (size_t)ndata);
    if (!order) { tp_error(ui, "Out of memory", "Could not allocate sort order."); return; }
    int ds = tp_data_start(&s->table);
    for (int i = 0; i < ndata; i++) order[i] = ds + i;
    tp_sort_order(&s->table, order, ndata, col, dir);
    Table nt;
    char err[256] = "";
    if (tp_reorder_table(&s->table, order, ndata, &nt, err, sizeof(err)) != 0) {
        free(order);
        tp_error(ui, "Sort failed", err);
        return;
    }
    free(order);
    char lab[300], action[80], st[512];
    tp_column_label(s, col, lab, sizeof(lab));
    snprintf(action, sizeof(action), "Sort %s", dir > 0 ? "ascending" : "descending");
    snprintf(st, sizeof(st), "Sorted by %s %s", lab, dir > 0 ? "ascending" : "descending");
    int keep_col_sel = s->col_selected;
    if (apply_new_table(s, ui, &nt, action, st) == 0) {
        s->sort_col = col;
        s->sort_dir = dir > 0 ? 1 : -1;
        s->sel_col = col;
        s->col_selected = keep_col_sel;
        pui_mark_dirty(ui);
    }
}

static void do_unique(App *s, PuiApp *ui)
{
    int ndata = tp_data_rows(&s->table);
    if (ndata <= 0 || s->table.ncols == 0) { tp_status(ui, 2.0, "No rows to deduplicate"); return; }
    int key_col = s->col_selected ? s->sel_col : -1;
    int *order = (int *)malloc(sizeof(int) * (size_t)ndata);
    if (!order) { tp_error(ui, "Out of memory", "Could not allocate row order."); return; }
    int ds = tp_data_start(&s->table);
    for (int i = 0; i < ndata; i++) order[i] = ds + i;
    Table nt;
    char err[256] = "";
    if (tp_unique_table(&s->table, order, ndata, key_col, &nt, err, sizeof(err)) != 0) {
        free(order);
        tp_error(ui, "Unique failed", err);
        return;
    }
    free(order);
    int newrows = tp_data_rows(&nt);
    int removed = ndata - newrows;
    if (removed <= 0) {
        tp_table_free(&nt);
        tp_status(ui, 2.2, key_col >= 0 ? "No duplicate values in selected column" : "No duplicate rows");
        return;
    }
    char st[512];
    if (key_col >= 0) {
        char lab[300];
        tp_column_label(s, key_col, lab, sizeof(lab));
        snprintf(st, sizeof(st), "Removed %d duplicate row%s by column %.250s", removed,
                 removed == 1 ? "" : "s", lab);
    } else {
        snprintf(st, sizeof(st), "Removed %d duplicate row%s", removed, removed == 1 ? "" : "s");
    }
    apply_new_table(s, ui, &nt, key_col >= 0 ? "Unique column" : "Unique rows", st);
}

static void do_keep_col(App *s, PuiApp *ui)
{
    if (s->table.ncols <= 0) { tp_status(ui, 2.0, "No column selected"); return; }
    if (s->table.ncols == 1) { tp_status(ui, 2.0, "Already a single column"); return; }
    int col = s->sel_col;
    char lab[300];
    tp_column_label(s, col, lab, sizeof(lab));
    Table nt;
    char err[256] = "";
    if (tp_keep_column(&s->table, col, &nt, err, sizeof(err)) != 0) {
        tp_error(ui, "Keep column failed", err);
        return;
    }
    char st[400];
    snprintf(st, sizeof(st), "Kept only column %s", lab);
    if (apply_new_table(s, ui, &nt, "Keep column", st) == 0) {
        s->sel_col = 0;
        pui_mark_dirty(ui);
    }
}

static void do_delete_col(App *s, PuiApp *ui)
{
    if (s->table.ncols <= 0) { tp_status(ui, 2.0, "No column selected"); return; }
    if (s->table.ncols == 1) { tp_status(ui, 2.2, "Cannot delete the only column \xE2\x80\x94 use Keep/Open another file"); return; }
    int col = s->sel_col;
    char lab[300];
    tp_column_label(s, col, lab, sizeof(lab));
    Table nt;
    char err[256] = "";
    if (tp_delete_column(&s->table, col, &nt, err, sizeof(err)) != 0) {
        tp_error(ui, "Delete column failed", err);
        return;
    }
    char st[400];
    snprintf(st, sizeof(st), "Deleted column %s", lab);
    apply_new_table(s, ui, &nt, "Delete column", st);
}

static void join_prompt_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    if (!s) return;
    if (s->table.ncols == 0 || s->sel_col < 0 || s->sel_col >= s->table.ncols) {
        tp_error(ui, "Cannot join", "Select a key column in the current table first.");
        return;
    }
    char full[TP_PATH_MAX], err[256] = "";
    if (resolve_path(text, full, sizeof(full), err, sizeof(err)) != 0) {
        tp_error(ui, "Cannot join", err);
        return;
    }
    Table right;
    char used = 0;
    if (tp_parse_file(full, 0, s->table.has_header, &right, err, sizeof(err), &used) != 0) {
        tp_error(ui, "Cannot open second table", err[0] ? err : "Could not parse the file.");
        return;
    }
    if (right.ncols == 0) {
        tp_table_free(&right);
        tp_error(ui, "Cannot join", "The second table has no columns.");
        return;
    }
    int left_key = s->sel_col;
    int right_key = -1;
    char lab[300];
    tp_column_label(s, left_key, lab, sizeof(lab));
    if (s->table.has_header && s->table.nrows > 0 && right.has_header && right.nrows > 0) {
        const char *want = tp_cell(&s->table, 0, left_key);
        if (want && want[0]) {
            for (int c = 0; c < right.ncols; c++) {
                if (ci_eq(tp_cell(&right, 0, c), want)) { right_key = c; break; }
            }
            if (right_key < 0) {
                tp_table_free(&right);
                char msg[500];
                snprintf(msg, sizeof(msg), "No column named \"%s\" exists in the second table.", want);
                tp_error(ui, "Cannot join", msg);
                return;
            }
        }
    }
    if (right_key < 0) right_key = left_key < right.ncols ? left_key : 0;
    Table nt;
    if (tp_join_tables(&s->table, &right, left_key, right_key, &nt, err, sizeof(err)) != 0) {
        tp_table_free(&right);
        tp_error(ui, "Join failed", err[0] ? err : "The tables could not be joined.");
        return;
    }
    tp_table_free(&right);
    int rows = tp_data_rows(&nt);
    char st[512];
    snprintf(st, sizeof(st), "Joined with %s on %s \xC2\xB7 %d rows",
             pc_basename(full), lab, rows);
    if (apply_new_table(s, ui, &nt, "Join", st) == 0) {
        s->sel_col = left_key < s->table.ncols ? left_key : 0;
        pui_mark_dirty(ui);
    }
}

static void do_join_prompt(App *s, PuiApp *ui)
{
    if (s->table.ncols == 0) { tp_status(ui, 2.2, "Open a table first"); return; }
    pui_prompt_open(ui, "Join with another table", "",
                    "Path to a second CSV/TSV file (same header names)", join_prompt_cb);
}

static void do_copy(App *s, PuiApp *ui)
{
    if (s->nview <= 0 || s->table.ncols == 0) { tp_status(ui, 2.0, "Nothing to copy"); return; }
    if (s->col_selected) {
        PcBuf b;
        pc_buf_init(&b);
        for (int vi = 0; vi < s->nview; vi++) {
            if (vi > 0) pc_buf_appendc(&b, '\n');
            pc_buf_append(&b, tp_cell(&s->table, s->view[vi], s->sel_col), strlen(tp_cell(&s->table, s->view[vi], s->sel_col)));
        }
        int rc = x11_clipboard_set(b.s ? b.s : "", b.len);
        pc_buf_free(&b);
        if (rc == 0) tp_status(ui, 2.5, "Copied %d column value%s", s->nview, s->nview == 1 ? "" : "s");
        else tp_status(ui, 3.0, "Clipboard unavailable");
        return;
    }
    int abs = s->view[s->sel_row < s->nview ? s->sel_row : 0];
    const char *cell = tp_cell(&s->table, abs, s->sel_col);
    if (x11_clipboard_set(cell, strlen(cell)) == 0) tp_status(ui, 2.2, "Copied cell");
    else tp_status(ui, 3.0, "Clipboard unavailable");
}

static void do_paste(App *s, PuiApp *ui)
{
    if (s->table.ncols == 0) { tp_status(ui, 2.2, "No columns to paste into"); return; }
    char *clip = NULL;
    size_t clen = 0;
    if (x11_clipboard_get(&clip, &clen) != 0 || !clip) {
        tp_status(ui, 2.5, "Clipboard is empty or unavailable");
        free(clip);
        return;
    }
    (void)clen;
    int col = s->sel_col;
    if (col < 0 || col >= s->table.ncols) col = 0;
    Table nt;
    if (tp_table_clone(&s->table, &nt) != 0) {
        free(clip);
        tp_error(ui, "Out of memory", "Could not copy table for paste.");
        return;
    }
    int start_abs = s->nview > 0 ? s->view[s->sel_row < s->nview ? s->sel_row : 0] : s->table.nrows;
    char err[256] = "";
    if (tp_paste_column(&nt, col, start_abs, clip, err, sizeof(err)) != 0) {
        tp_table_free(&nt);
        free(clip);
        tp_status(ui, 3.0, "%s", err[0] ? err : "Paste failed");
        return;
    }
    free(clip);
    char lab[300], st[400];
    tp_column_label(s, col, lab, sizeof(lab));
    snprintf(st, sizeof(st), "Pasted clipboard values into column %s", lab);
    if (apply_new_table(s, ui, &nt, "Paste column", st) == 0) {
        s->sel_col = col;
        pui_mark_dirty(ui);
    }
}

/* ------------------------------------------------------------------ */
/* Query/filter editing                                                */
/* ------------------------------------------------------------------ */

static void query_changed(App *s, PuiApp *ui)
{
    if (s->scope_column) s->filter_col = s->sel_col;
    s->sel_row = 0;
    s->scroll_row = 0;
    tp_app_rebuild_view(s);
    tp_app_layout(s, ui);
    tp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void clear_query(App *s, PuiApp *ui)
{
    if (!s->query[0]) {
        if (s->focus == TP_FOCUS_QUERY) s->focus = TP_FOCUS_GRID;
        pui_mark_dirty(ui);
        return;
    }
    s->query[0] = '\0';
    s->qcursor = 0;
    s->sel_row = 0;
    s->scroll_row = 0;
    tp_app_rebuild_view(s);
    tp_app_layout(s, ui);
    tp_update_status_right(s, ui);
    tp_status(ui, 1.8, "Filter cleared");
    pui_mark_dirty(ui);
}

static size_t query_cursor_for_x(App *s, PuiApp *ui, int x)
{
    (void)ui;
    float tx = s->L.query_field.x + 12.0f;
    size_t len = strlen(s->query);
    if ((float)x <= tx) return 0;
    size_t best = 0;
    float bestd = 1e9f;
    size_t pos = 0;
    while (pos <= len) {
        float px = tx + gfx_text_width(FONT_SANS, 11, s->query, pos, 0.0f);
        float d = (float)x - px;
        if (d < 0.0f) d = -d;
        if (d < bestd) { bestd = d; best = pos; }
        if (pos == len) break;
        pos = u8_next(s->query, len, pos);
    }
    return best;
}

static void query_insert_cp(App *s, PuiApp *ui, uint32_t cp)
{
    size_t len = strlen(s->query);
    char enc[4];
    int en = pc_utf8_encode(cp, enc);
    if (en <= 0) return;
    if (len + (size_t)en >= TP_QUERY_MAX) return;
    if (s->qcursor > len) s->qcursor = len;
    memmove(s->query + s->qcursor + (size_t)en, s->query + s->qcursor, len - s->qcursor + 1u);
    memcpy(s->query + s->qcursor, enc, (size_t)en);
    s->qcursor += (size_t)en;
    query_changed(s, ui);
}

static void query_key(App *s, PuiApp *ui, unsigned int keysym)
{
    size_t len = strlen(s->query);
    if (keysym == XK_Left) { s->qcursor = u8_prev(s->query, s->qcursor); pui_mark_dirty(ui); return; }
    if (keysym == XK_Right) { s->qcursor = u8_next(s->query, len, s->qcursor); pui_mark_dirty(ui); return; }
    if (keysym == XK_Home) { s->qcursor = 0; pui_mark_dirty(ui); return; }
    if (keysym == XK_End) { s->qcursor = len; pui_mark_dirty(ui); return; }
    if (keysym == XK_Down) { s->focus = TP_FOCUS_GRID; pui_mark_dirty(ui); return; }
    if (keysym == XK_BackSpace) {
        if (s->qcursor > 0) {
            size_t prev = u8_prev(s->query, s->qcursor);
            memmove(s->query + prev, s->query + s->qcursor, len - s->qcursor + 1u);
            s->qcursor = prev;
            query_changed(s, ui);
        }
        return;
    }
    if (keysym == XK_Delete) {
        if (s->qcursor < len) {
            size_t next = u8_next(s->query, len, s->qcursor);
            memmove(s->query + s->qcursor, s->query + next, len - next + 1u);
            query_changed(s, ui);
        }
        return;
    }
    uint32_t cp = 0;
    if (keysym >= 0x20u && keysym <= 0x7Eu) cp = keysym;
    else if (keysym >= 0xA0u && keysym <= 0xFFu) cp = keysym;
    else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
    if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) query_insert_cp(s, ui, cp);
}

/* ------------------------------------------------------------------ */
/* Scrolling helpers / drag                                            */
/* ------------------------------------------------------------------ */

static void apply_vscroll_y(App *s, PuiApp *ui, int y)
{
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    int maxrow = s->nview > vis ? s->nview - vis : 0;
    float travel = s->L.usable_h - s->L.vscroll_thumb.h;
    if (travel < 1.0f || maxrow <= 0) { s->scroll_row = 0; return; }
    float pos = (float)y - s->L.vscroll_track.y - (float)s->L.vscroll_grab;
    if (pos < 0.0f) pos = 0.0f;
    if (pos > travel) pos = travel;
    s->scroll_row = (int)(pos / travel * (float)maxrow + 0.5f);
    clamp_scroll(s);
    tp_app_layout(s, ui);
    pui_mark_dirty(ui);
}

static void apply_hscroll_x(App *s, PuiApp *ui, int x)
{
    float travel = s->L.usable_w - s->L.hscroll_thumb.w;
    if (travel < 1.0f || s->L.max_scroll_x <= 0.0f) { s->scroll_x = 0.0f; return; }
    float pos = (float)x - s->L.hscroll_track.x - (float)s->L.hscroll_grab;
    if (pos < 0.0f) pos = 0.0f;
    if (pos > travel) pos = travel;
    s->scroll_x = pos / travel * s->L.max_scroll_x;
    clamp_scroll(s);
    tp_app_layout(s, ui);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Input callbacks                                                     */
/* ------------------------------------------------------------------ */

static void cb_draw(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (s) tp_app_draw(s, ui);
}

static void grid_move_sel(App *s, PuiApp *ui, int dr, int dc)
{
    if (s->nview <= 0 || s->table.ncols <= 0) return;
    int r = s->sel_row + dr;
    int c = s->sel_col + dc;
    if (r < 0) r = 0;
    if (r >= s->nview) r = s->nview - 1;
    if (c < 0) c = 0;
    if (c >= s->table.ncols) c = s->table.ncols - 1;
    s->sel_row = r;
    s->sel_col = c;
    s->col_selected = 0;
    tp_ensure_visible(s, ui);
    pui_mark_dirty(ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    App *s = (App *)ui->user;
    if (!s) return;
    tp_app_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (keysym == XK_Return || keysym == XK_KP_Enter) return;
        switch (k) {
        case 'o': do_open_picker(s, ui); return;
        case 's':
            if (shift) do_save_as(s, ui);
            else do_save(s, ui);
            return;
        case 'z':
            if (shift) do_redo(s, ui);
            else do_undo(s, ui);
            return;
        case 'y': do_redo(s, ui); return;
        case 'f': s->focus = TP_FOCUS_QUERY; pui_mark_dirty(ui); return;
        case 'c': do_copy(s, ui); return;
        case 'v': do_paste(s, ui); return;
        case 'j': do_join_prompt(s, ui); return;
        case 'k': do_keep_col(s, ui); return;
        case 'u': do_unique(s, ui); return;
        case 'q': try_quit(s, ui); return;
        case 'a': return;
        default: break;
        }
        if (keysym == XK_Up) { do_sort(s, ui, 1); return; }
        if (keysym == XK_Down) { do_sort(s, ui, -1); return; }
        if (keysym == XK_Delete) { do_delete_col(s, ui); return; }
        if (keysym == XK_space) {
            if (s->table.ncols > 0) { s->col_selected = !s->col_selected; s->focus = TP_FOCUS_GRID; }
            pui_mark_dirty(ui);
            return;
        }
        if (keysym == XK_Home) {
            if (s->nview > 0) { s->sel_row = 0; s->sel_col = 0; s->col_selected = 0; s->scroll_row = 0; s->scroll_x = 0; }
            pui_mark_dirty(ui);
            return;
        }
        if (keysym == XK_End) {
            if (s->nview > 0 && s->table.ncols > 0) {
                s->sel_row = s->nview - 1;
                s->sel_col = s->table.ncols - 1;
                s->col_selected = 0;
                tp_ensure_visible(s, ui);
            }
            pui_mark_dirty(ui);
            return;
        }
        return;
    }

    if (keysym == XK_Tab) {
        if (s->focus == TP_FOCUS_QUERY) s->focus = TP_FOCUS_GRID;
        else if (s->table.ncols > 0) s->focus = TP_FOCUS_QUERY;
        pui_mark_dirty(ui);
        return;
    }
    if (keysym == XK_Escape) {
        if (s->focus == TP_FOCUS_QUERY) {
            if (s->query[0]) clear_query(s, ui);
            else { s->focus = TP_FOCUS_GRID; pui_mark_dirty(ui); }
        } else if (s->col_selected) {
            s->col_selected = 0;
            pui_mark_dirty(ui);
        } else if (s->query[0]) {
            clear_query(s, ui);
        }
        return;
    }
    if (s->focus == TP_FOCUS_QUERY) {
        if (keysym == XK_Return || keysym == XK_KP_Enter) {
            s->focus = TP_FOCUS_GRID;
            pui_mark_dirty(ui);
            return;
        }
        query_key(s, ui, keysym);
        return;
    }

    /* Grid focus. */
    if (!s->table.ncols || s->table.nrows == 0) {
        if (keysym == '/' || keysym == XK_Return) { s->focus = TP_FOCUS_QUERY; pui_mark_dirty(ui); }
        return;
    }
    if (keysym == XK_Left) { grid_move_sel(s, ui, 0, -1); return; }
    if (keysym == XK_Right) { grid_move_sel(s, ui, 0, 1); return; }
    if (keysym == XK_Up) { grid_move_sel(s, ui, -1, 0); return; }
    if (keysym == XK_Down) { grid_move_sel(s, ui, 1, 0); return; }
    if (keysym == XK_PageUp) { grid_move_sel(s, ui, -(s->L.visible_rows > 1 ? s->L.visible_rows - 1 : 1), 0); return; }
    if (keysym == XK_PageDown) { grid_move_sel(s, ui, (s->L.visible_rows > 1 ? s->L.visible_rows - 1 : 1), 0); return; }
    if (keysym == XK_Home) { grid_move_sel(s, ui, 0, -s->table.ncols); return; }
    if (keysym == XK_End) { grid_move_sel(s, ui, 0, s->table.ncols); return; }
    if (keysym == '/' ) { s->focus = TP_FOCUS_QUERY; pui_mark_dirty(ui); return; }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    App *s = (App *)ui->user;
    if (!s || button != 1) return;
    if (pui_modal_active(ui)) return;
    tp_app_layout(s, ui);
    PuiRect card = s->L.card;
    if ((float)x < card.x || (float)x >= card.x + card.w ||
        (float)y < card.y || (float)y >= card.y + card.h) return;

    struct { PuiRect r; int act; } tb[] = {
        { s->L.r_sort_asc, 1 }, { s->L.r_sort_desc, 2 }, { s->L.r_unique, 3 },
        { s->L.r_keep, 4 }, { s->L.r_delete, 5 }, { s->L.r_join, 6 },
        { s->L.r_copy, 7 }, { s->L.r_paste, 8 }
    };
    for (size_t i = 0; i < sizeof(tb) / sizeof(tb[0]); i++) {
        if ((float)x >= tb[i].r.x && (float)x < tb[i].r.x + tb[i].r.w &&
            (float)y >= tb[i].r.y && (float)y < tb[i].r.y + tb[i].r.h) {
            switch (tb[i].act) {
            case 1: do_sort(s, ui, 1); break;
            case 2: do_sort(s, ui, -1); break;
            case 3: do_unique(s, ui); break;
            case 4: do_keep_col(s, ui); break;
            case 5: do_delete_col(s, ui); break;
            case 6: do_join_prompt(s, ui); break;
            case 7: do_copy(s, ui); break;
            case 8: do_paste(s, ui); break;
            default: break;
            }
            return;
        }
    }
    if ((float)y >= s->L.query_field.y && (float)y < s->L.query_field.y + s->L.query_field.h) {
        if ((float)x >= s->L.query_field.x && (float)x < s->L.query_field.x + s->L.query_field.w) {
            s->focus = TP_FOCUS_QUERY;
            s->qcursor = query_cursor_for_x(s, ui, x);
            pui_mark_dirty(ui);
            return;
        }
    }
    if ((float)x >= s->L.r_scope.x && (float)x < s->L.r_scope.x + s->L.r_scope.w &&
        (float)y >= s->L.r_scope.y && (float)y < s->L.r_scope.y + s->L.r_scope.h) {
        if (s->table.ncols > 0) {
            s->scope_column = !s->scope_column;
            if (s->scope_column) s->filter_col = s->sel_col;
            s->sel_row = 0;
            s->scroll_row = 0;
            tp_app_rebuild_view(s);
            tp_app_layout(s, ui);
            tp_update_status_right(s, ui);
            tp_status(ui, 2.0, s->scope_column ? "Filtering selected column" : "Filtering all columns");
            pui_mark_dirty(ui);
        }
        return;
    }
    if ((float)x >= s->L.r_clear.x && (float)x < s->L.r_clear.x + s->L.r_clear.w &&
        (float)y >= s->L.r_clear.y && (float)y < s->L.r_clear.y + s->L.r_clear.h) {
        clear_query(s, ui);
        return;
    }
    if ((float)y >= card.y + 10.0f && (float)y < card.y + 42.0f) return;

    PuiRect gp = s->L.grid_panel;
    if ((float)x < gp.x || (float)x >= gp.x + gp.w || (float)y < gp.y || (float)y >= gp.y + gp.h) return;

    /* Scrollbar dragging/click. */
    if (s->L.show_vscroll &&
        (float)x >= s->L.vscroll_track.x && (float)x < s->L.vscroll_track.x + s->L.vscroll_track.w &&
        (float)y >= s->L.body_y && (float)y < s->L.body_y + s->L.usable_h) {
        s->drag_mode = 1;
        if ((float)y >= s->L.vscroll_thumb.y && (float)y < s->L.vscroll_thumb.y + s->L.vscroll_thumb.h)
            s->L.vscroll_grab = (double)((float)y - s->L.vscroll_thumb.y);
        else
            s->L.vscroll_grab = (double)(s->L.vscroll_thumb.h * 0.5f);
        apply_vscroll_y(s, ui, y);
        return;
    }
    if (s->L.show_hscroll &&
        (float)y >= s->L.hscroll_track.y && (float)y < s->L.body_rect.y + s->L.body_rect.h &&
        (float)x >= s->L.col_x0 && (float)x < s->L.col_x0 + s->L.usable_w) {
        s->drag_mode = 2;
        if ((float)x >= s->L.hscroll_thumb.x && (float)x < s->L.hscroll_thumb.x + s->L.hscroll_thumb.w)
            s->L.hscroll_grab = (double)((float)x - s->L.hscroll_thumb.x);
        else
            s->L.hscroll_grab = (double)(s->L.hscroll_thumb.w * 0.5f);
        apply_hscroll_x(s, ui, x);
        return;
    }

    if (s->table.nrows == 0 || s->table.ncols == 0) return;

    /* Column header: click selects column; double-click sorts it. */
    if ((float)y >= s->L.header_y && (float)y < s->L.header_y + s->L.header_h &&
        (float)x >= s->L.col_x0 && (float)x < s->L.col_x0 + s->L.usable_w) {
        int col = col_at_x(s, x);
        if (col >= 0) {
            double now = pc_now_ms();
            int dbl = (s->last_click_col == col && now - s->last_click_ms < 450.0);
            s->last_click_ms = now;
            s->last_click_col = col;
            s->sel_col = col;
            s->col_selected = 1;
            s->focus = TP_FOCUS_GRID;
            if (dbl) {
                int dir = (s->sort_col == col && s->sort_dir == 1) ? -1 : 1;
                do_sort(s, ui, dir);
                s->col_selected = 1;
                s->sel_col = col;
            }
            tp_ensure_visible(s, ui);
            pui_mark_dirty(ui);
        }
        return;
    }

    if ((float)y >= s->L.body_y && (float)y < s->L.body_y + s->L.usable_h) {
        int j = (int)(((float)y - s->L.body_y) / s->L.row_h);
        int vi = s->scroll_row + j;
        if (j < 0 || j >= s->L.visible_rows || vi >= s->nview) return;
        if ((float)x >= s->L.body_x && (float)x < s->L.body_x + s->L.gutter_w) {
            s->sel_row = vi;
            if (s->sel_col < 0 || s->sel_col >= s->table.ncols) s->sel_col = 0;
            s->col_selected = 0;
            s->focus = TP_FOCUS_GRID;
            pui_mark_dirty(ui);
            return;
        }
        int col = col_at_x(s, x);
        if (col >= 0) {
            s->sel_row = vi;
            s->sel_col = col;
            s->col_selected = 0;
            s->focus = TP_FOCUS_GRID;
            pui_mark_dirty(ui);
        }
    }
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    App *s = (App *)ui->user;
    if (!s) return;
    if (s->drag_mode) {
        s->drag_mode = 0;
        pui_mark_dirty(ui);
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    App *s = (App *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    if (s->drag_mode) {
        tp_app_layout(s, ui);
        if (s->drag_mode == 1) apply_vscroll_y(s, ui, y);
        else if (s->drag_mode == 2) apply_hscroll_x(s, ui, x);
        return;
    }
    pui_mark_dirty(ui);
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    App *s = (App *)ui->user;
    if (!s || pui_modal_active(ui)) return;
    tp_app_layout(s, ui);
    PuiRect gp = s->L.grid_panel;
    if ((float)x < gp.x || (float)x >= gp.x + gp.w || (float)y < gp.y || (float)y >= gp.y + gp.h) return;
    if (state & 1u) {
        s->scroll_x += delta > 0 ? -48.0f : 48.0f;
    } else {
        int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
        int maxrow = s->nview > vis ? s->nview - vis : 0;
        s->scroll_row += delta > 0 ? -3 : 3;
        if (s->scroll_row < 0) s->scroll_row = 0;
        if (s->scroll_row > maxrow) s->scroll_row = maxrow;
    }
    clamp_scroll(s);
    tp_app_layout(s, ui);
    pui_mark_dirty(ui);
}

static void cb_resize(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return;
    tp_app_layout(s, ui);
    tp_ensure_visible(s, ui);
    pui_mark_dirty(ui);
}

static void discard_cb(PuiApp *ui, int yes)
{
    if (yes) pui_close(ui);
}

static void try_quit(App *s, PuiApp *ui)
{
    if (!s->dirty) { pui_close(ui); return; }
    if (pui_modal_active(ui)) return;
    pui_confirm_open(ui, "Discard unsaved changes?",
                     "The table has unsaved changes. Close without saving?", "Discard", 1, discard_cb);
}

static int cb_close(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s || !s->dirty) return 0;
    if (pui_modal_active(ui)) return 1;
    pui_confirm_open(ui, "Discard unsaved changes?",
                     "The table has unsaved changes. Close without saving?", "Discard", 1, discard_cb);
    return 1;
}

static void cb_button(PuiApp *ui, int id)
{
    App *s = (App *)ui->user;
    if (!s) return;
    if (id == TP_BTN_OPEN) do_open_picker(s, ui);
    else if (id == TP_BTN_SAVE) do_save(s, ui);
    else if (id == TP_BTN_SAVE_AS) do_save_as(s, ui);
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

static void app_free(App *s)
{
    if (!s) return;
    tp_table_free(&s->table);
    undo_clear(s);
    free(s->view);
    free(s->colw);
}

static char parse_delim_arg(const char *arg)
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

/* Resolve a CLI column selector: 1-based index, #index, or header name. */
static int table_cli_column(const Table *t, const char *arg, int *out,
                            char *err, size_t errcap)
{
    if (!arg || !arg[0]) { snprintf(err, errcap, "a column selector is empty"); return -1; }
    const char *p = arg[0] == '#' ? arg + 1 : arg;
    int all_digits = *p != '\0';
    for (const char *q = p; *q; q++) if (!isdigit((unsigned char)*q)) { all_digits = 0; break; }
    if (all_digits || arg[0] == '#') {
        char *end = NULL;
        long v = strtol(p, &end, 10);
        if (!all_digits || !end || *end || v < 1 || v > t->ncols) {
            snprintf(err, errcap, "column '%s' is not a valid 1-based index (table has %d columns)",
                     arg, t->ncols);
            return -1;
        }
        *out = (int)(v - 1);
        return 0;
    }
    if (t->has_header && t->nrows > 0) {
        for (int c = 0; c < t->ncols; c++)
            if (!strcasecmp(tp_cell(t, 0, c), arg)) { *out = c; return 0; }
    }
    snprintf(err, errcap, "no column matches '%s' (use a 1-based index or a header name)", arg);
    return -1;
}

static int table_cli_export_visible(App *s, const char *out, const char *query,
                                    const char *filter_col_arg, const char *sort_arg,
                                    const char *sort_dir_arg, char *err, size_t errcap)
{
    int filter_col = -1;
    if (filter_col_arg) {
        if (table_cli_column(&s->table, filter_col_arg, &filter_col, err, errcap) != 0) return -1;
        if (!query || !query[0]) {
            snprintf(err, errcap, "--filter-col requires a non-empty --filter QUERY");
            return -1;
        }
    }
    int sort_col = -1, sort_dir = 1;
    char colspec[256];
    colspec[0] = '\0';
    if (sort_arg) {
        const char *colon = strrchr(sort_arg, ':');
        if (colon && colon[1] &&
            (!strcasecmp(colon + 1, "asc") || !strcasecmp(colon + 1, "desc") ||
             !strcasecmp(colon + 1, "ascending") || !strcasecmp(colon + 1, "descending"))) {
            size_t n = (size_t)(colon - sort_arg);
            if (n == 0 || n >= sizeof(colspec)) {
                snprintf(err, errcap, "invalid --sort column selector");
                return -1;
            }
            memcpy(colspec, sort_arg, n);
            colspec[n] = '\0';
            sort_dir = (!strcasecmp(colon + 1, "desc") || !strcasecmp(colon + 1, "descending")) ? -1 : 1;
        } else {
            if (strlen(sort_arg) >= sizeof(colspec)) {
                snprintf(err, errcap, "--sort column name is too long");
                return -1;
            }
            strcpy(colspec, sort_arg);
        }
        if (colspec[0] && table_cli_column(&s->table, colspec, &sort_col, err, errcap) != 0) return -1;
        if (colspec[0] && sort_dir_arg) {
            if (!strcasecmp(sort_dir_arg, "asc") || !strcasecmp(sort_dir_arg, "ascending")) sort_dir = 1;
            else if (!strcasecmp(sort_dir_arg, "desc") || !strcasecmp(sort_dir_arg, "descending")) sort_dir = -1;
            else { snprintf(err, errcap, "--sort-dir must be asc or desc (got '%s')", sort_dir_arg); return -1; }
        }
    } else if (sort_dir_arg) {
        snprintf(err, errcap, "--sort-dir requires --sort COLUMN");
        return -1;
    }
    if (query && query[0]) {
        if (strlen(query) >= sizeof(s->query)) {
            snprintf(err, errcap, "--filter query is too long (maximum %d bytes)", (int)sizeof(s->query) - 1);
            return -1;
        }
        strcpy(s->query, query);
        s->scope_column = filter_col >= 0;
        s->filter_col = filter_col >= 0 ? filter_col : 0;
    }
    tp_app_rebuild_view(s);
    int *order = NULL;
    int norder = s->nview;
    if (norder > 0) {
        order = (int *)malloc(sizeof(int) * (size_t)norder);
        if (!order) { snprintf(err, errcap, "out of memory exporting visible rows"); return -1; }
        memcpy(order, s->view, sizeof(int) * (size_t)norder);
        if (sort_col >= 0) tp_sort_order(&s->table, order, norder, sort_col, sort_dir);
    }
    Table vis;
    tp_table_init(&vis);
    int rc = tp_reorder_table(&s->table, order, norder, &vis, err, errcap);
    free(order);
    if (rc != 0) return -1;
    char *data = NULL;
    size_t len = 0;
    char delim = strcmp(out, "-") ? tp_delim_for_path(out, s->delimiter) : s->delimiter;
    if (!delim) delim = ',';
    rc = tp_serialize_dsv(&vis, delim, &data, &len);
    tp_table_free(&vis);
    if (rc != 0) { snprintf(err, errcap, "out of memory serializing visible rows"); return -1; }
    rc = 0;
    if (!strcmp(out, "-")) {
        if ((len && fwrite(data, 1, len, stdout) != len) || fflush(stdout) != 0) {
            snprintf(err, errcap, "could not write visible rows to standard output");
            rc = -1;
        }
    } else {
        char full[TP_PATH_MAX];
        if (resolve_path(out, full, sizeof(full), err, errcap) != 0) rc = -1;
        else if (pc_write_file_atomic(full, data, len, err, errcap) != 0) {
            if (!err[0]) snprintf(err, errcap, "could not write %s", out);
            rc = -1;
        }
    }
    free(data);
    return rc;
}

static void print_help(void)
{
    printf(
"tablepretty - a small table viewer/transformer with CSV/TSV import and export\n"
"\n"
"Usage:\n"
"  tablepretty [options] [table.csv|table.tsv|...]\n"
"  tablepretty --sheet [options] [workbook.ptable|workbook.xlsx|data.csv|...]\n"
"  tablepretty [options] workbook.ptable|workbook.xlsx  (the extension selects the sheet face)\n"
"\n"
"With no file an empty table opens; Ctrl+O opens a CSV, TSV or delimited text file.\n"
"The spreadsheet face is selected with --sheet, --mode sheet, or a .ptable/.xlsx file;\n"
"run 'tablepretty --sheet --help' for its options and keys.\n"
"\n"
"Options:\n"
"  --delimiter CHAR|NAME   Import delimiter: single char, tab, comma, pipe, semicolon, space\n"
"  --no-header             Treat the first row as data (default: first row is a header)\n"
"  --theme light|dark      Start theme (default: light)\n"
"  --width N               Window width (default: 1280, minimum 940)\n"
"  --height N              Window height (default: 840, minimum 620)\n"
"  --render OUT.png        Render the current table offscreen to PNG and exit\n"
"  --export-visible FILE   Headless: export header + currently visible data rows to\n"
"                          FILE (atomic; '-' writes stdout). Delimiter follows the\n"
"                          output extension, or the input delimiter for stdout.\n"
"  --filter QUERY          With --export-visible: case-insensitive substring filter\n"
"  --filter-col COLUMN     Restrict --filter to a 1-based column or header name\n"
"  --sort COLUMN[:asc|desc]  With --export-visible: sort visible data rows by the\n"
"                          1-based column or header name (numeric-aware, stable)\n"
"  --sort-dir asc|desc     Direction for --sort when no :asc/:desc suffix is given\n"
"  --version               Print the version\n"
"  --help                  Show this help\n"
"\n"
"Table mode features:\n"
"  - virtualized grid, sticky header/row numbers, horizontal and vertical scrolling\n"
"  - live filter/search across all columns or the selected column, matched-cell highlights\n"
"  - sort a selected column ascending/descending (numeric-aware, blanks last, stable)\n"
"  - select a column by clicking its header (double-click cycles sort asc/desc)\n"
"  - transformations: Unique (rows, or by column when a column is selected), Keep column,\n"
"    Delete column, Join with another table on the selected column, Copy cell/column,\n"
"    Paste column values from the clipboard (Ctrl+V), undo/redo (24 snapshots)\n"
"  - Save/Save As exports CSV/TSV/pipe/semicolon by file extension (.csv/.tsv/.psv/.scsv)\n"
"    or the current delimiter; UTF-8, embedded newlines and quotes are preserved\n"
"\n"
"Keys and mouse:\n"
"  Click cell / header      Select cell / entire column; double-click header sorts\n"
"  Arrows, PgUp/PgDn, Home/End  Move cell selection (Ctrl+Home/End first/last cell)\n"
"  Tab or '/' or Ctrl+F     Move focus to filter; Ctrl+Space selects/toggles column\n"
"  Type in filter           Live filter; Esc clears filter / returns to grid\n"
"  Ctrl+Up / Ctrl+Down      Sort selected column ascending / descending\n"
"  Ctrl+U                   Unique (by selected column if a column is selected, else rows)\n"
"  Ctrl+K                   Keep only the selected column\n"
"  Ctrl+Delete              Delete the selected column\n"
"  Ctrl+J                   Join with another CSV/TSV table (prompt for path)\n"
"  Ctrl+C / Ctrl+V          Copy cell or column / paste values into a column\n"
"  Ctrl+Z / Ctrl+Y          Undo / redo (Ctrl+Shift+Z also redoes)\n"
"  Ctrl+O / Ctrl+S / Ctrl+Shift+S  Open / Save / Save As\n"
"  Ctrl+Q                   Quit (prompts if unsaved changes)\n"
"  F2 / Ctrl+T              Toggle theme (shared shell)\n"
"  Wheel / Shift+Wheel      Scroll rows / columns; drag scrollbars\n"
"\n"
"Limits: file read limit 64 MiB, 200,000 rows, 512 columns, 24 undo snapshots in memory.\n"
"Filtering is a view operation (Save exports the full table); sorting reorders the data\n"
"itself and is undoable. Spreadsheet editing/formulas are planned for the next phase.\n");
}

int main(int argc, char **argv)
{
    /* The spreadsheet face shares this executable: --sheet (or --mode sheet),
     * or a positional .ptable file, selects sheetapp/sheetdraw. */
    if (sheet_args_requested(argc, argv)) return sheet_cli_main(argc, argv);
    const char *file_arg = NULL;
    const char *theme_arg = "light";
    const char *render_out = NULL;
    const char *export_out = NULL;
    const char *filter_query = NULL;
    const char *filter_col_arg = NULL;
    const char *sort_col_arg = NULL;
    const char *sort_dir_arg = NULL;
    int have_view_opt = 0;
    char delim_opt = 0;
    int has_header = 1;
    int width = 1280, height = 840;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("tablepretty 1.0\n"); return 0; }
        if (!strcmp(a, "--")) {
            if (i + 1 < argc) {
                if (file_arg) { fprintf(stderr, "tablepretty: only one file is supported\n"); return 2; }
                file_arg = argv[++i];
            }
            continue;
        }
        if (!strcmp(a, "--no-header")) { has_header = 0; continue; }
        if (!strcmp(a, "--export-visible") || !strcmp(a, "--filter") ||
            !strcmp(a, "--filter-col") || !strcmp(a, "--sort") ||
            !strcmp(a, "--sort-col") || !strcmp(a, "--sort-dir")) {
            if (i + 1 >= argc) { fprintf(stderr, "tablepretty: %s needs a value\n", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--export-visible")) export_out = v;
            else if (!strcmp(a, "--filter")) { filter_query = v; have_view_opt = 1; }
            else if (!strcmp(a, "--filter-col")) { filter_col_arg = v; have_view_opt = 1; }
            else if (!strcmp(a, "--sort")) { sort_col_arg = v; have_view_opt = 1; }
            else if (!strcmp(a, "--sort-col")) { sort_col_arg = v; have_view_opt = 1; }
            else { sort_dir_arg = v; have_view_opt = 1; }
            continue;
        }
        if (!strcmp(a, "--delimiter") || !strcmp(a, "--theme") || !strcmp(a, "--render") ||
            !strcmp(a, "--width") || !strcmp(a, "--height")) {
            if (i + 1 >= argc) { fprintf(stderr, "tablepretty: %s needs a value\n", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--delimiter")) {
                delim_opt = parse_delim_arg(v);
                if (!delim_opt) { fprintf(stderr, "tablepretty: invalid delimiter '%s'\n", v); return 2; }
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
        if (!strncmp(a, "--delimiter=", 12)) {
            delim_opt = parse_delim_arg(a + 12);
            if (!delim_opt) { fprintf(stderr, "tablepretty: invalid delimiter '%s'\n", a + 12); return 2; }
            continue;
        }
        if (!strncmp(a, "--theme=", 8)) { theme_arg = a + 8; continue; }
        if (!strncmp(a, "--render=", 9)) { render_out = a + 9; continue; }
        if (!strncmp(a, "--export-visible=", 17)) { export_out = a + 17; continue; }
        if (!strncmp(a, "--filter=", 9)) { filter_query = a + 9; have_view_opt = 1; continue; }
        if (!strncmp(a, "--filter-col=", 13)) { filter_col_arg = a + 13; have_view_opt = 1; continue; }
        if (!strncmp(a, "--sort=", 7)) { sort_col_arg = a + 7; have_view_opt = 1; continue; }
        if (!strncmp(a, "--sort-col=", 11)) { sort_col_arg = a + 11; have_view_opt = 1; continue; }
        if (!strncmp(a, "--sort-dir=", 11)) { sort_dir_arg = a + 11; have_view_opt = 1; continue; }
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
        if (a[0] == '-' && a[1]) {
            fprintf(stderr, "tablepretty: unknown option %s (try --help)\n", a);
            return 2;
        }
        if (file_arg) { fprintf(stderr, "tablepretty: only one file is supported\n"); return 2; }
        file_arg = a;
    }
    if (strcmp(theme_arg, "light") != 0 && strcmp(theme_arg, "dark") != 0) {
        fprintf(stderr, "tablepretty: --theme must be light or dark\n");
        return 2;
    }
    if (have_view_opt && !export_out) {
        fprintf(stderr, "tablepretty: --filter and --sort options require --export-visible\n");
        return 2;
    }
    if (export_out && !file_arg) {
        fprintf(stderr, "tablepretty: --export-visible needs an input table\n");
        return 2;
    }

    App *s = (App *)calloc(1, sizeof(App));
    if (!s) { fprintf(stderr, "tablepretty: out of memory\n"); return 1; }
    tp_table_init(&s->table);
    s->default_header = has_header;
    s->delimiter = delim_opt ? delim_opt : ',';
    s->dark = !strcmp(theme_arg, "dark");
    s->sel_col = 0;
    s->sel_row = 0;
    s->view = NULL;
    s->view_cap = 0;
    s->colw = NULL;
    s->widths_dirty = 1;
    s->undo_saved = -1;

    if (file_arg) {
        char full[TP_PATH_MAX], err[512] = "";
        if (resolve_path(file_arg, full, sizeof(full), err, sizeof(err)) != 0) {
            fprintf(stderr, "tablepretty: %s\n", err);
            free(s);
            return 1;
        }
        Table nt;
        char used = 0;
        int dopt = delim_opt;
        if (tp_parse_file(full, (char)dopt, has_header, &nt, err, sizeof(err), &used) != 0) {
            fprintf(stderr, "tablepretty: %s\n", err[0] ? err : "could not read table");
            free(s);
            return 1;
        }
        s->table = nt;
        snprintf(s->path, sizeof(s->path), "%s", full);
        s->delimiter = used ? used : ',';
        tp_app_rebuild_view(s);
        if (undo_reset(s, "Open") != 0) {
            fprintf(stderr, "tablepretty: out of memory\n");
            app_free(s);
            free(s);
            return 1;
        }
    }

    if (export_out) {
        char ex_err[512] = "";
        if (table_cli_export_visible(s, export_out, filter_query, filter_col_arg,
                                     sort_col_arg, sort_dir_arg, ex_err, sizeof(ex_err)) != 0) {
            fprintf(stderr, "tablepretty: %s\n", ex_err[0] ? ex_err : "visible export failed");
            app_free(s);
            free(s);
            return 1;
        }
        app_free(s);
        free(s);
        return 0;
    }

    if (font_init(NULL) != 0) {
        fprintf(stderr, "tablepretty: could not load fonts\n");
        app_free(s);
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

    PuiApp ui;
    if (pui_app_init(&ui, &spec) != 0) {
        fprintf(stderr, "tablepretty: could not initialize UI\n");
        app_free(s);
        free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, TP_BTN_OPEN, "Open", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, TP_BTN_SAVE, "Save", "Ctrl+S", PUI_BTN_PRIMARY);
    pui_add_button(&ui, TP_BTN_SAVE_AS, "Save As", "Ctrl+Shift+S", PUI_BTN_NORMAL);

    tp_update_labels(s, &ui);
    tp_update_status_right(s, &ui);
    tp_app_layout(s, &ui);
    tp_ensure_visible(s, &ui);
    if (s->table.nrows > 0 && s->table.ncols > 0)
        tp_status(&ui, 3.0, "Opened %s \xC2\xB7 %d rows \xC2\xB7 %d cols",
                  pc_basename(s->path), tp_data_rows(&s->table), s->table.ncols);
    else
        tp_status(&ui, 3.0, "No table loaded \xE2\x80\x94 Ctrl+O opens a CSV or TSV file");

    int rc;
    if (render_out) {
        pui_mark_dirty(&ui);
        rc = pui_render_png(&ui, render_out) == 0 ? 0 : 1;
    } else {
        rc = pui_run(&ui);
    }
    pui_app_shutdown(&ui);
    app_free(s);
    free(s);
    font_shutdown();
    return rc;
}
