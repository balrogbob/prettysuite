/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - diffpretty: side-by-side/unified diff with merge and recursive folder compare. */
#define _GNU_SOURCE
#include "app.h"
#include "dircmp.h"
#include "diff.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define XK_Return   0xFF0Du
#define XK_Escape   0xFF1Bu
#define XK_Home     0xFF50u
#define XK_Up       0xFF52u
#define XK_Down     0xFF54u
#define XK_PageUp   0xFF55u
#define XK_PageDown 0xFF56u
#define XK_End      0xFF57u
#define XK_F5       0xFFC2u
#define XK_F6       0xFFC3u

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static int cb_close(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);
static void pick_left_cb(PuiApp *ui, char **paths, int count);
static void pick_right_cb(PuiApp *ui, char **paths, int count);
static void pick_dir1_cb(PuiApp *ui, char **paths, int count);
static void pick_dir2_cb(PuiApp *ui, char **paths, int count);
static void discard_cb(PuiApp *ui, int yes);

static void run_pending(App *s, PuiApp *ui, int kind, int arg);
static void request_action(App *s, PuiApp *ui, int kind, int arg);
static void open_file_picker(App *s, PuiApp *ui, int side);
static void start_dir_picker(App *s, PuiApp *ui, int stage);
static void apply_open_file(App *s, PuiApp *ui, int side, const char *input);
static void apply_open_dir_row(App *s, PuiApp *ui, int idx);
static void apply_back_to_list(App *s, PuiApp *ui);
static void do_swap(App *s, PuiApp *ui);
static void do_save(App *s, PuiApp *ui);
static void do_toggle_view(App *s, PuiApp *ui);
static void do_toggle_ignore(App *s, PuiApp *ui);
static void do_change_step(App *s, PuiApp *ui, int dir);
static void do_copy_chunk(App *s, PuiApp *ui, int left_to_right);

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

void dp_set_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[360];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void dp_show_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title, msg ? msg : "Unknown error", "OK", 0, NULL);
}

void dp_summary_text(App *s, char *buf, size_t cap)
{
    if (!buf || cap == 0) return;
    buf[0] = '\0';
    if (!s) return;
    if (s->dir_mode && !s->in_dir_detail && s->ddir_valid) {
        if (s->ddir.count == 0)
            snprintf(buf, cap, "Folders are identical \xC2\xB7 %d identical file%s",
                     s->ddir.n_same, s->ddir.n_same == 1 ? "" : "s");
        else
            snprintf(buf, cap, "%d changed \xC2\xB7 %d only left \xC2\xB7 %d only right \xC2\xB7 %d type \xC2\xB7 %d identical",
                     s->ddir.n_changed, s->ddir.n_only_left, s->ddir.n_only_right,
                     s->ddir.n_type, s->ddir.n_same);
        return;
    }
    if (s->diff_ready) {
        if (s->diff.binary) {
            snprintf(buf, cap, s->diff.identical ? "Binary files identical" : "Binary files differ");
            return;
        }
        if (s->diff.nchunks == 0) {
            snprintf(buf, cap, "Identical \xC2\xB7 %d line%s", s->diff.left.nlines,
                     s->diff.left.nlines == 1 ? "" : "s");
            return;
        }
        snprintf(buf, cap, "%d change%s \xC2\xB7 +%d -%d", s->diff.nchunks,
                 s->diff.nchunks == 1 ? "" : "s", s->diff.added, s->diff.removed);
        return;
    }
    if (s->loaded_left || s->loaded_right) snprintf(buf, cap, "Open the other file to compare");
}

static void name_for(const char *path, char *out, size_t cap)
{
    if (!path || !path[0]) { snprintf(out, cap, "?"); return; }
    if (pc_path_is_root(path)) { snprintf(out, cap, "/"); return; }
    const char *b = pc_basename(path);
    if (!b || !b[0]) snprintf(out, cap, "%s", path);
    else snprintf(out, cap, "%s", b);
}

void dp_update_labels(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    char left[DP_PATH_MAX], right[DP_PATH_MAX], ln[256], rn[256], chip[600];
    if (s->dir_mode) {
        snprintf(left, sizeof(left), "%s", s->left_dir);
        snprintf(right, sizeof(right), "%s", s->right_dir);
    } else {
        snprintf(left, sizeof(left), "%s", s->left_path);
        snprintf(right, sizeof(right), "%s", s->right_path);
    }
    if (left[0] || right[0]) {
        name_for(left, ln, sizeof(ln));
        name_for(right, rn, sizeof(rn));
        if (left[0] && right[0]) snprintf(chip, sizeof(chip), "%s vs %s", ln, rn);
        else snprintf(chip, sizeof(chip), "%s", left[0] ? ln : rn);
    } else {
        snprintf(chip, sizeof(chip), "no files");
    }
    pui_set_chip(ui, "%s", chip);
    pui_set_title(ui, "diffpretty \xE2\x80\x94 %s", chip);
}

void dp_update_status_right(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    char buf[300];
    dp_summary_text(s, buf, sizeof(buf));
    if (s->left_dirty || s->right_dirty) {
        size_t n = strlen(buf);
        snprintf(buf + n, sizeof(buf) - n, " \xC2\xB7 unsaved");
    }
    pui_set_status_right(ui, "%s", buf);
}

static int resolve_path(const char *in, char *out, size_t cap, char *err, size_t errcap)
{
    char trimmed[DP_PATH_MAX * 2];
    copy_trim(trimmed, sizeof(trimmed), in);
    if (!trimmed[0]) { snprintf(err, errcap, "No path given"); return -1; }
    char expanded[DP_PATH_MAX * 2];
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
    char abs[DP_PATH_MAX * 2];
    if (pc_path_abs(expanded, abs, sizeof(abs)) != 0) {
        snprintf(err, errcap, "Path is too long");
        return -1;
    }
    pc_path_slashes(abs);
    char real[DP_PATH_MAX * 2];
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

/* ------------------------------------------------------------------ */
/* State transitions                                                   */
/* ------------------------------------------------------------------ */

static void clear_unified(App *s)
{
    free(s->ulines);
    s->ulines = NULL;
    s->nulines = 0;
    free(s->uchunk_start);
    s->uchunk_start = NULL;
    s->nuchunk = 0;
    s->rows_total = 0;
}

static void clear_file_state(App *s)
{
    diff_result_free(&s->diff);
    s->loaded_left = s->loaded_right = 0;
    s->left_exists = s->right_exists = 0;
    s->left_dirty = s->right_dirty = 0;
    s->left_path[0] = s->right_path[0] = '\0';
    s->diff_ready = 0;
    s->cur_chunk = -1;
    s->scroll = 0;
    s->diff_msg[0] = '\0';
    clear_unified(s);
}

static void clear_dir_state(App *s)
{
    ddir_free(&s->ddir);
    s->ddir_valid = 0;
    s->dir_mode = 0;
    s->in_dir_detail = 0;
    s->dir_sel = -1;
    s->dir_scroll = 0;
    s->left_dir[0] = s->right_dir[0] = '\0';
}

static void clamp_scroll(App *s)
{
    int total = s->view_unified ? s->nulines : s->diff.nrows;
    s->rows_total = total;
    int visible = s->rows_visible > 0 ? s->rows_visible : 1;
    int max = total > visible ? total - visible : 0;
    if (s->scroll > max) s->scroll = max;
    if (s->scroll < 0) s->scroll = 0;
}

static void ensure_dir_row_visible(App *s)
{
    if (s->dir_sel < 0) return;
    int visible = s->dir_rows_visible > 0 ? s->dir_rows_visible : 1;
    int max = s->ddir.count > visible ? s->ddir.count - visible : 0;
    if (s->dir_sel < s->dir_scroll) s->dir_scroll = s->dir_sel;
    if (s->dir_sel >= s->dir_scroll + visible) s->dir_scroll = s->dir_sel - visible + 1;
    if (s->dir_scroll < 0) s->dir_scroll = 0;
    if (s->dir_scroll > max) s->dir_scroll = max;
}

static void rebuild_unified(App *s)
{
    clear_unified(s);
    if (!s->diff_ready || s->diff.binary) return;
    int nrows = s->diff.nrows;
    int nchunks = s->diff.nchunks;
    int maxu = nrows * 2;
    if (maxu <= 0) return;
    DULine *ul = (DULine *)calloc((size_t)maxu, sizeof(DULine));
    int *cs = nchunks > 0 ? (int *)malloc((size_t)nchunks * sizeof(int)) : NULL;
    if (!ul || (nchunks > 0 && !cs)) { free(ul); free(cs); return; }
    for (int i = 0; i < nchunks; i++) cs[i] = -1;
    int un = 0, ci = 0;
    for (int r = 0; r < nrows; r++) {
        while (ci < nchunks && r >= s->diff.chunks[ci].row_start + s->diff.chunks[ci].row_count) ci++;
        int cidx = -1;
        if (ci < nchunks && r >= s->diff.chunks[ci].row_start &&
            r < s->diff.chunks[ci].row_start + s->diff.chunks[ci].row_count) cidx = ci;
        const DRow *row = &s->diff.rows[r];
        switch (row->kind) {
        case DROW_EQUAL: {
            DULine *u = &ul[un++];
            u->kind = 0; u->left_line = row->left_line; u->right_line = row->right_line;
            u->row_index = r; u->chunk_index = -1;
            break;
        }
        case DROW_CHANGE: {
            DULine *u = &ul[un];
            u->kind = 1; u->left_line = row->left_line; u->right_line = -1;
            u->row_index = r; u->chunk_index = cidx;
            if (cidx >= 0 && cs[cidx] < 0) cs[cidx] = un;
            un++;
            u = &ul[un];
            u->kind = 2; u->left_line = -1; u->right_line = row->right_line;
            u->row_index = r; u->chunk_index = cidx;
            un++;
            break;
        }
        case DROW_DELETE: {
            DULine *u = &ul[un];
            u->kind = 1; u->left_line = row->left_line; u->right_line = -1;
            u->row_index = r; u->chunk_index = cidx;
            if (cidx >= 0 && cs[cidx] < 0) cs[cidx] = un;
            un++;
            break;
        }
        case DROW_INSERT: {
            DULine *u = &ul[un];
            u->kind = 2; u->left_line = -1; u->right_line = row->right_line;
            u->row_index = r; u->chunk_index = cidx;
            if (cidx >= 0 && cs[cidx] < 0) cs[cidx] = un;
            un++;
            break;
        }
        }
    }
    s->ulines = ul;
    s->nulines = un;
    s->uchunk_start = cs;
    s->nuchunk = nchunks;
}

static int recompute_diff(App *s, int reset_scroll, char *err, size_t errcap)
{
    s->diff_msg[0] = '\0';
    if (!s->loaded_left || !s->loaded_right) {
        s->diff_ready = 0;
        clear_unified(s);
        return 0;
    }
    if (diff_compute(&s->diff, s->ignore_ws, err, errcap) != 0) {
        snprintf(s->diff_msg, sizeof(s->diff_msg), "%s", err ? err : "Cannot compute diff");
        s->diff_ready = 0;
        clear_unified(s);
        return -1;
    }
    s->diff_ready = 1;
    rebuild_unified(s);
    if (s->diff.nchunks > 0) {
        if (s->cur_chunk < 0 || s->cur_chunk >= s->diff.nchunks) s->cur_chunk = 0;
    } else {
        s->cur_chunk = -1;
    }
    if (reset_scroll) s->scroll = 0;
    clamp_scroll(s);
    return 0;
}

static int chunk_view_start(App *s, int idx)
{
    if (idx < 0 || idx >= s->diff.nchunks) return 0;
    if (s->view_unified) {
        if (idx < s->nuchunk && s->uchunk_start && s->uchunk_start[idx] >= 0)
            return s->uchunk_start[idx];
        return 0;
    }
    return s->diff.chunks[idx].row_start;
}

static void ensure_chunk_visible(App *s)
{
    if (s->cur_chunk < 0 || s->cur_chunk >= s->diff.nchunks) return;
    int start = chunk_view_start(s, s->cur_chunk);
    int visible = s->rows_visible > 0 ? s->rows_visible : 1;
    if (start < s->scroll) s->scroll = start;
    else if (start >= s->scroll + visible) s->scroll = start - 2;
    clamp_scroll(s);
}

static int load_pair_into(App *s, const char *lp, const char *rp, int lex, int rex,
                          int keep_dir, int reset_scroll, char *err, size_t errcap)
{
    DFile nl, nr;
    dfile_init(&nl);
    dfile_init(&nr);
    if (lex) {
        if (dfile_load(lp, &nl, err, errcap) != 0) { dfile_free(&nl); return -1; }
    } else {
        dfile_set_empty(&nl);
    }
    if (rex) {
        if (dfile_load(rp, &nr, err, errcap) != 0) { dfile_free(&nl); dfile_free(&nr); return -1; }
    } else {
        dfile_set_empty(&nr);
    }
    if (!keep_dir) clear_dir_state(s);
    diff_result_free(&s->diff);
    s->diff.left = nl;
    s->diff.right = nr;
    snprintf(s->left_path, sizeof(s->left_path), "%s", lp);
    snprintf(s->right_path, sizeof(s->right_path), "%s", rp);
    s->loaded_left = s->loaded_right = 1;
    s->left_exists = lex ? 1 : 0;
    s->right_exists = rex ? 1 : 0;
    s->left_dirty = s->right_dirty = 0;
    s->diff_ready = 0;
    s->cur_chunk = -1;
    s->scroll = 0;
    clear_unified(s);
    if (recompute_diff(s, reset_scroll, err, errcap) != 0) return -1;
    s->cur_chunk = s->diff.nchunks > 0 ? 0 : -1;
    return 0;
}

static int dir_compare_apply(App *s, const char *lin, const char *rin, char *err, size_t errcap)
{
    char lp[DP_PATH_MAX], rp[DP_PATH_MAX];
    if (resolve_path(lin, lp, sizeof(lp), err, errcap) != 0 ||
        resolve_path(rin, rp, sizeof(rp), err, errcap) != 0)
        return -1;
    if (!pc_dir_exists(lp) || !pc_dir_exists(rp)) {
        snprintf(err, errcap, "Both paths must be folders");
        return -1;
    }
    DDList nl;
    if (ddir_compare(lp, rp, &nl, err, errcap) != 0) return -1;
    clear_file_state(s);
    clear_dir_state(s);
    snprintf(s->left_dir, sizeof(s->left_dir), "%s", lp);
    snprintf(s->right_dir, sizeof(s->right_dir), "%s", rp);
    s->ddir = nl;
    s->ddir_valid = 1;
    s->dir_mode = 1;
    s->in_dir_detail = 0;
    s->dir_sel = nl.count > 0 ? 0 : -1;
    s->dir_scroll = 0;
    s->pick_side = -1;
    return 0;
}

static void ui_refresh(App *s, PuiApp *ui)
{
    dp_update_labels(s, ui);
    dp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Actions                                                             */
/* ------------------------------------------------------------------ */

static void apply_open_file(App *s, PuiApp *ui, int side, const char *input)
{
    char path[DP_PATH_MAX], err[512] = "";
    if (resolve_path(input, path, sizeof(path), err, sizeof(err)) != 0) {
        dp_show_error(ui, "Cannot open file", err);
        return;
    }
    if (!pc_is_file(path)) {
        char msg[DP_PATH_MAX + 40];
        snprintf(msg, sizeof(msg), "Not a regular file: %.600s", path);
        dp_show_error(ui, "Cannot open file", msg);
        return;
    }
    DFile tmp;
    dfile_init(&tmp);
    if (dfile_load(path, &tmp, err, sizeof(err)) != 0) {
        dp_show_error(ui, "Cannot open file", err);
        dfile_free(&tmp);
        return;
    }
    if (s->dir_mode) {
        clear_dir_state(s);
        clear_file_state(s);
    } else {
        diff_result_clear(&s->diff);
        clear_unified(s);
    }
    if (side == 0) {
        dfile_free(&s->diff.left);
        s->diff.left = tmp;
        snprintf(s->left_path, sizeof(s->left_path), "%s", path);
        s->loaded_left = 1;
        s->left_exists = 1;
        s->left_dirty = 0;
    } else {
        dfile_free(&s->diff.right);
        s->diff.right = tmp;
        snprintf(s->right_path, sizeof(s->right_path), "%s", path);
        s->loaded_right = 1;
        s->right_exists = 1;
        s->right_dirty = 0;
    }
    s->dir_mode = 0;
    s->in_dir_detail = 0;
    s->diff_ready = s->loaded_left && s->loaded_right;
    if (s->diff_ready) {
        if (recompute_diff(s, 1, err, sizeof(err)) != 0) {
            dp_show_error(ui, "Cannot compare files", err);
            s->diff_ready = 0;
            s->cur_chunk = -1;
        } else {
            s->cur_chunk = s->diff.nchunks > 0 ? 0 : -1;
        }
    } else {
        s->cur_chunk = -1;
        clear_unified(s);
        dp_set_status(ui, 3.0, "Open the other file to compare");
    }
    ui_refresh(s, ui);
}

static void apply_dir_compare(App *s, PuiApp *ui, const char *lin, const char *rin)
{
    char err[512] = "";
    if (dir_compare_apply(s, lin, rin, err, sizeof(err)) != 0) {
        dp_show_error(ui, "Cannot compare folders", err);
        return;
    }
    ui_refresh(s, ui);
    if (s->ddir.count == 0)
        dp_set_status(ui, 4.0, "Folders are identical (%d identical files)", s->ddir.n_same);
    else
        dp_set_status(ui, 4.0, "Compared folders: %d differing entries", s->ddir.count);
}

static void apply_open_dir_row(App *s, PuiApp *ui, int idx)
{
    if (!s->dir_mode || !s->ddir_valid || idx < 0 || idx >= s->ddir.count) return;
    DDEntry *e = &s->ddir.items[idx];
    if (e->status == DD_TYPE) {
        dp_set_status(ui, 3.0, "Type mismatch: %.160s — cannot show a text diff", e->rel);
        return;
    }
    char lp[DP_PATH_MAX], rp[DP_PATH_MAX], err[512] = "";
    if (pc_path_join(lp, sizeof(lp), s->left_dir, e->rel) != 0 ||
        pc_path_join(rp, sizeof(rp), s->right_dir, e->rel) != 0) {
        dp_show_error(ui, "Cannot open file pair", "Path is too long");
        return;
    }
    int lex = e->status != DD_ONLY_RIGHT;
    int rex = e->status != DD_ONLY_LEFT;
    if (load_pair_into(s, lp, rp, lex, rex, 1, 1, err, sizeof(err)) != 0) {
        dp_show_error(ui, "Cannot compare file pair", err);
        return;
    }
    s->in_dir_detail = 1;
    s->dir_sel = idx;
    ensure_dir_row_visible(s);
    ui_refresh(s, ui);
    dp_set_status(ui, 3.0, "Comparing %.300s", e->rel);
}

static int refresh_dir_list(App *s, char *err, size_t errcap)
{
    if (!s->dir_mode || !s->left_dir[0] || !s->right_dir[0]) return 0;
    DDList nl;
    if (ddir_compare(s->left_dir, s->right_dir, &nl, err, errcap) != 0) return -1;
    int oldsel = s->dir_sel;
    ddir_free(&s->ddir);
    s->ddir = nl;
    s->ddir_valid = 1;
    if (s->ddir.count <= 0) s->dir_sel = -1;
    else if (oldsel < 0) s->dir_sel = 0;
    else if (oldsel >= s->ddir.count) s->dir_sel = s->ddir.count - 1;
    ensure_dir_row_visible(s);
    return 0;
}

static void apply_back_to_list(App *s, PuiApp *ui)
{
    if (!s->dir_mode) return;
    char err[512] = "";
    if (s->ddir_valid && refresh_dir_list(s, err, sizeof(err)) != 0)
        dp_show_error(ui, "Cannot refresh folder comparison", err);
    s->in_dir_detail = 0;
    clear_file_state(s);
    ui_refresh(s, ui);
    dp_set_status(ui, 2.5, "Directory comparison");
}

static void open_file_picker(App *s, PuiApp *ui, int side)
{
    char start[DP_PATH_MAX] = ".";
    const char *p = side ? s->right_path : s->left_path;
    if (s->dir_mode) p = side ? s->right_dir : s->left_dir;
    if (p && p[0]) {
        char d[DP_PATH_MAX];
        pc_dirname(p, d, sizeof(d));
        if (d[0] && pc_dir_exists(d)) snprintf(start, sizeof(start), "%s", d);
    }
    s->pick_side = side;
    pui_picker_open(ui, side ? "Open right file" : "Open left file", start,
                    PUI_PICK_OPEN, "", side ? pick_right_cb : pick_left_cb);
}

static void start_dir_picker(App *s, PuiApp *ui, int stage)
{
    char start[DP_PATH_MAX] = ".";
    if (stage == 1) {
        const char *p = s->dir_mode ? s->left_dir : (s->left_path[0] ? s->left_path : s->right_path);
        if (p && p[0]) {
            char d[DP_PATH_MAX];
            pc_dirname(p, d, sizeof(d));
            if (s->dir_mode) snprintf(start, sizeof(start), "%s", p);
            else if (d[0] && pc_dir_exists(d)) snprintf(start, sizeof(start), "%s", d);
        }
    } else {
        if (s->pending_dir_left[0] && pc_dir_exists(s->pending_dir_left))
            snprintf(start, sizeof(start), "%s", s->pending_dir_left);
        else if (s->dir_mode && s->right_dir[0])
            snprintf(start, sizeof(start), "%s", s->right_dir);
    }
    pui_picker_open(ui, stage == 1 ? "Choose left folder" : "Choose right folder", start,
                    PUI_PICK_DIR, "", stage == 1 ? pick_dir1_cb : pick_dir2_cb);
}

static void do_save(App *s, PuiApp *ui)
{
    if (s->dir_mode && !s->in_dir_detail) {
        dp_set_status(ui, 2.5, "Open a file pair from the folder list before saving");
        return;
    }
    if (!s->left_dirty && !s->right_dirty) {
        dp_set_status(ui, 2.5, "No changes to save");
        return;
    }
    if (!s->diff_ready) {
        dp_set_status(ui, 2.5, "No comparison to save");
        return;
    }
    char err[512] = "";
    int saved_left = 0, saved_right = 0;
    if (s->left_dirty) {
        if (!s->left_path[0]) { dp_show_error(ui, "Cannot save", "No path for the left file"); return; }
        if (pc_write_file_atomic(s->left_path, s->diff.left.data, s->diff.left.len,
                                 err, sizeof(err)) != 0) {
            dp_show_error(ui, "Cannot save left file", err);
            return;
        }
        s->left_dirty = 0;
        saved_left = 1;
    }
    if (s->right_dirty) {
        if (!s->right_path[0]) {
            ui_refresh(s, ui);
            dp_show_error(ui, "Cannot save", "No path for the right file");
            return;
        }
        if (pc_write_file_atomic(s->right_path, s->diff.right.data, s->diff.right.len,
                                 err, sizeof(err)) != 0) {
            ui_refresh(s, ui);
            dp_show_error(ui, "Cannot save right file", err);
            return;
        }
        s->right_dirty = 0;
        saved_right = 1;
    }
    ui_refresh(s, ui);
    if (saved_left && saved_right) dp_set_status(ui, 4.0, "Saved both files");
    else if (saved_left) dp_set_status(ui, 4.0, "Saved left file");
    else if (saved_right) dp_set_status(ui, 4.0, "Saved right file");
    if (s->dir_mode && s->in_dir_detail) {
        char rerr[512] = "";
        if (refresh_dir_list(s, rerr, sizeof(rerr)) != 0)
            dp_show_error(ui, "Cannot refresh folder comparison", rerr);
        else {
            dp_update_status_right(s, ui);
            pui_mark_dirty(ui);
        }
    }
}

static void do_swap(App *s, PuiApp *ui)
{
    if (s->dir_mode && !s->in_dir_detail && s->ddir_valid) {
        char tl[DP_PATH_MAX];
        snprintf(tl, sizeof(tl), "%s", s->left_dir);
        snprintf(s->left_dir, sizeof(s->left_dir), "%s", s->right_dir);
        snprintf(s->right_dir, sizeof(s->right_dir), "%s", tl);
        DDList nl;
        char err[512] = "";
        if (ddir_compare(s->left_dir, s->right_dir, &nl, err, sizeof(err)) != 0) {
            snprintf(tl, sizeof(tl), "%s", s->left_dir);
            snprintf(s->left_dir, sizeof(s->left_dir), "%s", s->right_dir);
            snprintf(s->right_dir, sizeof(s->right_dir), "%s", tl);
            dp_show_error(ui, "Cannot compare folders", err);
            return;
        }
        ddir_free(&s->ddir);
        s->ddir = nl;
        s->dir_sel = nl.count > 0 ? 0 : -1;
        s->dir_scroll = 0;
        ui_refresh(s, ui);
        dp_set_status(ui, 2.5, "Swapped folders");
        return;
    }
    if (!s->loaded_left && !s->loaded_right) {
        dp_set_status(ui, 2.5, "Nothing to swap");
        return;
    }
    DFile td = s->diff.left;
    s->diff.left = s->diff.right;
    s->diff.right = td;
    char tp[DP_PATH_MAX];
    snprintf(tp, sizeof(tp), "%s", s->left_path);
    snprintf(s->left_path, sizeof(s->left_path), "%s", s->right_path);
    snprintf(s->right_path, sizeof(s->right_path), "%s", tp);
    int ti = s->loaded_left; s->loaded_left = s->loaded_right; s->loaded_right = ti;
    ti = s->left_exists; s->left_exists = s->right_exists; s->right_exists = ti;
    ti = s->left_dirty; s->left_dirty = s->right_dirty; s->right_dirty = ti;
    s->diff_ready = s->loaded_left && s->loaded_right;
    s->cur_chunk = -1;
    s->scroll = 0;
    diff_result_clear(&s->diff);
    clear_unified(s);
    if (s->diff_ready) {
        char err[512] = "";
        if (recompute_diff(s, 1, err, sizeof(err)) != 0) {
            dp_show_error(ui, "Cannot compare files", err);
            s->diff_ready = 0;
        } else {
            s->cur_chunk = s->diff.nchunks > 0 ? 0 : -1;
        }
    }
    ui_refresh(s, ui);
    dp_set_status(ui, 2.5, "Swapped sides");
}

static void do_toggle_view(App *s, PuiApp *ui)
{
    if (!s->diff_ready || s->diff.binary || (s->dir_mode && !s->in_dir_detail)) {
        dp_set_status(ui, 2.5, "No text diff to change view");
        return;
    }
    s->view_unified = !s->view_unified;
    if (s->cur_chunk >= 0 && s->cur_chunk < s->diff.nchunks)
        s->scroll = chunk_view_start(s, s->cur_chunk) > 2 ? chunk_view_start(s, s->cur_chunk) - 2 : 0;
    else
        s->scroll = 0;
    clamp_scroll(s);
    pui_mark_dirty(ui);
    dp_set_status(ui, 2.0, "%s view", s->view_unified ? "Unified" : "Side-by-side");
}

static void do_toggle_ignore(App *s, PuiApp *ui)
{
    if (!s->diff_ready || s->diff.binary || (s->dir_mode && !s->in_dir_detail)) {
        dp_set_status(ui, 2.5, "No text diff to adjust");
        return;
    }
    s->ignore_ws = !s->ignore_ws;
    char err[512] = "";
    if (recompute_diff(s, 1, err, sizeof(err)) != 0) {
        dp_show_error(ui, "Cannot recompute diff", err);
        return;
    }
    s->cur_chunk = s->diff.nchunks > 0 ? 0 : -1;
    s->scroll = 0;
    clamp_scroll(s);
    ui_refresh(s, ui);
    dp_set_status(ui, 2.5, s->ignore_ws ? "Ignoring whitespace changes" : "Whitespace is significant");
}

static void do_change_step(App *s, PuiApp *ui, int dir)
{
    if (!s->diff_ready || s->diff.binary || s->diff.nchunks <= 0 ||
        (s->dir_mode && !s->in_dir_detail)) {
        dp_set_status(ui, 2.2, "No changes");
        return;
    }
    int n = s->diff.nchunks;
    int c = s->cur_chunk;
    if (c < 0) c = dir > 0 ? 0 : n - 1;
    else c = (c + dir + n) % n;
    s->cur_chunk = c;
    ensure_chunk_visible(s);
    pui_mark_dirty(ui);
    dp_set_status(ui, 2.2, "Change %d of %d", c + 1, n);
}

static void do_copy_chunk(App *s, PuiApp *ui, int left_to_right)
{
    if (!s->diff_ready || s->diff.binary || s->diff.nchunks <= 0 ||
        (s->dir_mode && !s->in_dir_detail)) {
        dp_set_status(ui, 2.2, "No changes to copy");
        return;
    }
    if (s->cur_chunk < 0 || s->cur_chunk >= s->diff.nchunks) s->cur_chunk = 0;
    const char *target_path = left_to_right ? s->right_path : s->left_path;
    if (!target_path[0]) {
        dp_show_error(ui, "Cannot copy change", "The target side has no file path");
        return;
    }
    char err[512] = "";
    int rc = diff_apply_chunk(&s->diff, s->cur_chunk, left_to_right ? 0 : 1, err, sizeof(err));
    if (rc < 0) {
        dp_show_error(ui, "Cannot copy change", err);
        return;
    }
    if (rc == 0) {
        dp_set_status(ui, 2.2, "Nothing to copy");
        return;
    }
    if (left_to_right) s->right_dirty = 1;
    else s->left_dirty = 1;
    rebuild_unified(s);
    if (s->diff.nchunks > 0) {
        if (s->cur_chunk >= s->diff.nchunks) s->cur_chunk = s->diff.nchunks - 1;
    } else {
        s->cur_chunk = -1;
    }
    int start = s->cur_chunk >= 0 ? chunk_view_start(s, s->cur_chunk) : 0;
    s->scroll = start > 2 ? start - 2 : 0;
    clamp_scroll(s);
    ui_refresh(s, ui);
    if (s->diff.nchunks == 0)
        dp_set_status(ui, 4.0, "Copied change %s \xC2\xB7 files are now identical (unsaved)",
                      left_to_right ? "left \xE2\x86\x92 right" : "right \xE2\x86\x92 left");
    else
        dp_set_status(ui, 3.0, "Copied change %s (unsaved)",
                      left_to_right ? "left \xE2\x86\x92 right" : "right \xE2\x86\x92 left");
}

static void run_pending(App *s, PuiApp *ui, int kind, int arg)
{
    switch (kind) {
    case DP_PEND_CLOSE: pui_close(ui); break;
    case DP_PEND_OPEN_LEFT_PICK: open_file_picker(s, ui, 0); break;
    case DP_PEND_OPEN_RIGHT_PICK: open_file_picker(s, ui, 1); break;
    case DP_PEND_DIR_PICK: start_dir_picker(s, ui, 1); break;
    case DP_PEND_BACK_LIST: apply_back_to_list(s, ui); break;
    case DP_PEND_OPEN_ROW: apply_open_dir_row(s, ui, arg); break;
    default: break;
    }
}

static void request_action(App *s, PuiApp *ui, int kind, int arg)
{
    if (s->left_dirty || s->right_dirty) {
        s->pending_kind = kind;
        s->pending_row = arg;
        pui_confirm_open(ui, "Discard unsaved changes?",
                         "The current comparison has unsaved changes. Continue and discard them?",
                         "Discard", 1, discard_cb);
    } else {
        run_pending(s, ui, kind, arg);
    }
}

static void discard_cb(PuiApp *ui, int yes)
{
    App *s = (App *)ui->user;
    int kind = s->pending_kind, arg = s->pending_row;
    s->pending_kind = DP_PEND_NONE;
    s->pending_row = -1;
    if (!yes) return;
    run_pending(s, ui, kind, arg);
}

static void pick_left_cb(PuiApp *ui, char **paths, int count)
{
    App *s = (App *)ui->user;
    if (count > 0 && paths && paths[0]) apply_open_file(s, ui, 0, paths[0]);
}

static void pick_right_cb(PuiApp *ui, char **paths, int count)
{
    App *s = (App *)ui->user;
    if (count > 0 && paths && paths[0]) apply_open_file(s, ui, 1, paths[0]);
}

static void pick_dir1_cb(PuiApp *ui, char **paths, int count)
{
    App *s = (App *)ui->user;
    if (count <= 0 || !paths || !paths[0]) return;
    if (strlen(paths[0]) >= sizeof(s->pending_dir_left)) {
        dp_show_error(ui, "Cannot compare folders", "Path is too long");
        return;
    }
    snprintf(s->pending_dir_left, sizeof(s->pending_dir_left), "%s", paths[0]);
    start_dir_picker(s, ui, 2);
}

static void pick_dir2_cb(PuiApp *ui, char **paths, int count)
{
    App *s = (App *)ui->user;
    if (count <= 0 || !paths || !paths[0]) return;
    apply_dir_compare(s, ui, s->pending_dir_left, paths[0]);
}

/* ------------------------------------------------------------------ */
/* Input                                                               */
/* ------------------------------------------------------------------ */

static void cb_draw(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (s) dp_draw(s, ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    App *s = (App *)ui->user;
    if (!s) return;
    dp_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;
    int dir_list = s->dir_mode && !s->in_dir_detail && s->ddir_valid;

    if (ctrl) {
        if (k == 'o') { request_action(s, ui, shift ? DP_PEND_OPEN_RIGHT_PICK : DP_PEND_OPEN_LEFT_PICK, -1); return; }
        if (k == 's') { do_save(s, ui); return; }
        if (k == 'q') {
            if (s->left_dirty || s->right_dirty) request_action(s, ui, DP_PEND_CLOSE, -1);
            else pui_close(ui);
        }
        return;
    }

    if (keysym == XK_Escape) {
        if (s->dir_mode && s->in_dir_detail) request_action(s, ui, DP_PEND_BACK_LIST, -1);
        return;
    }
    if (keysym == XK_Return) {
        if (dir_list) request_action(s, ui, DP_PEND_OPEN_ROW, s->dir_sel);
        return;
    }
    if (keysym == XK_F5) { do_copy_chunk(s, ui, 1); return; }
    if (keysym == XK_F6) { do_copy_chunk(s, ui, 0); return; }

    if (keysym == XK_Up || keysym == XK_Down || keysym == XK_PageUp ||
        keysym == XK_PageDown || keysym == XK_Home || keysym == XK_End) {
        if (dir_list) {
            int count = s->ddir.count;
            if (count <= 0) return;
            int sel = s->dir_sel < 0 ? 0 : s->dir_sel;
            int page = s->dir_rows_visible > 1 ? s->dir_rows_visible - 1 : 1;
            if (keysym == XK_Up) sel -= 1;
            else if (keysym == XK_Down) sel += 1;
            else if (keysym == XK_PageUp) sel -= page;
            else if (keysym == XK_PageDown) sel += page;
            else if (keysym == XK_Home) sel = 0;
            else if (keysym == XK_End) sel = count - 1;
            if (sel < 0) sel = 0;
            if (sel >= count) sel = count - 1;
            if (sel != s->dir_sel) {
                s->dir_sel = sel;
                ensure_dir_row_visible(s);
                pui_mark_dirty(ui);
            }
        } else if (s->diff_ready && !s->diff.binary) {
            int total = s->view_unified ? s->nulines : s->diff.nrows;
            int page = s->rows_visible > 1 ? s->rows_visible - 1 : 1;
            if (keysym == XK_Up) s->scroll -= 1;
            else if (keysym == XK_Down) s->scroll += 1;
            else if (keysym == XK_PageUp) s->scroll -= page;
            else if (keysym == XK_PageDown) s->scroll += page;
            else if (keysym == XK_Home) s->scroll = 0;
            else if (keysym == XK_End) s->scroll = total > s->rows_visible ? total - s->rows_visible : 0;
            clamp_scroll(s);
            pui_mark_dirty(ui);
        }
        return;
    }

    if (k == 'x') { do_swap(s, ui); return; }
    if (k == 'v') { do_toggle_view(s, ui); return; }
    if (k == 'w') { do_toggle_ignore(s, ui); return; }
    if (k == 'n') { do_change_step(s, ui, 1); return; }
    if (k == 'p') { do_change_step(s, ui, -1); return; }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    App *s = (App *)ui->user;
    if (!s || button != 1) return;
    dp_layout(s, ui);
    PuiRect card = s->card;
    if ((float)x < card.x || (float)x >= card.x + card.w ||
        (float)y < card.y || (float)y >= card.y + card.h) return;

    struct { PuiRect r; int action; } tb[] = {
        { s->r_swap, 1 }, { s->r_view, 2 }, { s->r_iws, 3 }, { s->r_prev, 4 },
        { s->r_next, 5 }, { s->r_copy_lr, 6 }, { s->r_copy_rl, 7 },
        { s->r_dir, 8 }, { s->r_list, 9 }
    };
    int dir_list = s->dir_mode && !s->in_dir_detail && s->ddir_valid;
    int can_edit = s->diff_ready && !s->diff.binary && !dir_list;
    int has_changes = can_edit && s->diff.nchunks > 0;
    for (size_t i = 0; i < sizeof(tb) / sizeof(tb[0]); i++) {
        if ((float)x < tb[i].r.x || (float)x >= tb[i].r.x + tb[i].r.w ||
            (float)y < tb[i].r.y || (float)y >= tb[i].r.y + tb[i].r.h) continue;
        switch (tb[i].action) {
        case 1: do_swap(s, ui); break;
        case 2: do_toggle_view(s, ui); break;
        case 3: do_toggle_ignore(s, ui); break;
        case 4: if (has_changes) do_change_step(s, ui, -1); break;
        case 5: if (has_changes) do_change_step(s, ui, 1); break;
        case 6: if (has_changes) do_copy_chunk(s, ui, 1); break;
        case 7: if (has_changes) do_copy_chunk(s, ui, 0); break;
        case 8: request_action(s, ui, DP_PEND_DIR_PICK, -1); break;
        case 9: if (s->dir_mode && s->in_dir_detail) request_action(s, ui, DP_PEND_BACK_LIST, -1); break;
        default: break;
        }
        return;
    }
    if ((float)y >= s->card.y + 10.0f && (float)y < s->card.y + 40.0f) return;

    if (dir_list) {
        float list_y = s->panel.y + 58.0f;
        if ((float)x >= s->panel.x + 2.0f && (float)x < s->panel.x + s->panel.w - 2.0f &&
            (float)y >= list_y) {
            int row = (int)floorf(((float)y - list_y) / DP_DIR_ROW_H);
            int idx = s->dir_scroll + row;
            if (row >= 0 && row < s->dir_rows_visible && idx >= 0 && idx < s->ddir.count) {
                double now = pc_now_ms();
                int dbl = (s->last_click_row == idx && now - s->last_click_ms < 450.0);
                s->last_click_ms = now;
                s->last_click_row = idx;
                if (idx != s->dir_sel) {
                    s->dir_sel = idx;
                    ensure_dir_row_visible(s);
                    pui_mark_dirty(ui);
                }
                if (dbl) request_action(s, ui, DP_PEND_OPEN_ROW, idx);
            }
        }
    }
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
    (void)state;
    (void)x;
    (void)y;
    App *s = (App *)ui->user;
    if (!s) return;
    dp_layout(s, ui);
    int dir_list = s->dir_mode && !s->in_dir_detail && s->ddir_valid;
    if (dir_list) {
        int visible = s->dir_rows_visible > 0 ? s->dir_rows_visible : 1;
        int max = s->ddir.count > visible ? s->ddir.count - visible : 0;
        s->dir_scroll += delta > 0 ? -3 : 3;
        if (s->dir_scroll < 0) s->dir_scroll = 0;
        if (s->dir_scroll > max) s->dir_scroll = max;
        pui_mark_dirty(ui);
        return;
    }
    if (s->diff_ready && !s->diff.binary) {
        s->scroll += delta > 0 ? -3 : 3;
        clamp_scroll(s);
        pui_mark_dirty(ui);
    }
}

static void cb_resize(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return;
    dp_layout(s, ui);
    clamp_scroll(s);
    ensure_dir_row_visible(s);
    dp_update_status_right(s, ui);
}

static int cb_close(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return 0;
    if (s->left_dirty || s->right_dirty) {
        s->pending_kind = DP_PEND_CLOSE;
        s->pending_row = -1;
        pui_confirm_open(ui, "Discard unsaved changes?",
                         "The current comparison has unsaved changes. Close and discard them?",
                         "Discard", 1, discard_cb);
        return 1;
    }
    return 0;
}

static void cb_button(PuiApp *ui, int id)
{
    App *s = (App *)ui->user;
    if (!s) return;
    if (id == DP_BTN_OPEN_LEFT) request_action(s, ui, DP_PEND_OPEN_LEFT_PICK, -1);
    else if (id == DP_BTN_OPEN_RIGHT) request_action(s, ui, DP_PEND_OPEN_RIGHT_PICK, -1);
    else if (id == DP_BTN_SAVE) do_save(s, ui);
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

static void print_help(void)
{
    printf(
"diffpretty - a small side-by-side/unified text diff and folder comparison tool\n"
"\n"
"Usage:\n"
"  diffpretty [options] <left> <right>\n"
"  diffpretty [options] --left <path> --right <path>\n"
"\n"
"Options:\n"
"  --left PATH           Left file or folder\n"
"  --right PATH          Right file or folder\n"
"  --unified             Start in unified view\n"
"  --ignore-ws           Ignore whitespace when matching lines\n"
"  --theme light|dark    Start in the given theme (default: light)\n"
"  --width N             Window width (default: 1280)\n"
"  --height N            Window height (default: 840)\n"
"  --render OUT.png      Render offscreen to a PNG and exit\n"
"  --version             Print the version\n"
"  --help                Show this help\n"
"\n"
"Keys (file diff):\n"
"  Arrows / PgUp / PgDn / Home / End   Scroll the diff\n"
"  V                     Toggle side-by-side / unified view\n"
"  W                     Toggle ignoring whitespace\n"
"  N / P                 Next / previous change\n"
"  F5 / F6               Copy current change left->right / right->left\n"
"  Ctrl+S                Save modified file(s) (writes LF-normalised text)\n"
"  Ctrl+O / Ctrl+Shift+O Open left / right file\n"
"  X                     Swap sides\n"
"  Ctrl+Q                Quit (asks before discarding unsaved changes)\n"
"  F2 / Ctrl+T           Toggle light/dark theme\n"
"\n"
"Folder comparison (pass two folders):\n"
"  Up / Down / PgUp / PgDn / Home / End   Select a differing file\n"
"  Enter or double-click                  Open the selected file pair\n"
"  Escape                                 Return to the folder list\n"
"  Dir                                    Choose a new folder pair\n"
"  Save / Copy / View / Prev / Next apply to the opened file pair.\n"
"\n"
"Notes: text files up to 8 MB are compared (CRLF/CR normalised to LF); binary\n"
"files are reported with their first differing byte. Copying a change replaces\n"
"that change block on the other side and marks it unsaved until Ctrl+S.\n"
"Directory comparison walks files recursively and lists changed / one-sided /\n"
"type-mismatch files; identical files are counted but not listed.\n"
);
}

int main(int argc, char **argv)
{
    int dark = 0;
    int width = 1280, height = 840;
    const char *render = NULL;
    const char *opt_left = NULL, *opt_right = NULL;
    const char *pos[2] = { NULL, NULL };
    int npos = 0;
    int start_unified = 0, start_ignore_ws = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("diffpretty 1.0\n"); return 0; }
        if (!strcmp(a, "--unified")) { start_unified = 1; }
        else if (!strcmp(a, "--ignore-ws")) { start_ignore_ws = 1; }
        else if (!strcmp(a, "--theme") && i + 1 < argc) {
            const char *v = argv[++i];
            if (!strcmp(v, "dark")) dark = 1;
            else if (!strcmp(v, "light")) dark = 0;
            else { fprintf(stderr, "diffpretty: --theme expects light or dark\n"); return 2; }
        } else if (!strcmp(a, "--left") && i + 1 < argc) {
            opt_left = argv[++i];
        } else if (!strcmp(a, "--right") && i + 1 < argc) {
            opt_right = argv[++i];
        } else if (!strcmp(a, "--width") && i + 1 < argc) {
            long long v = 0;
            if (pc_parse_i64(argv[++i], &v) != 0 || v < 940 || v > 8192) {
                fprintf(stderr, "diffpretty: invalid --width\n"); return 2;
            }
            width = (int)v;
        } else if (!strcmp(a, "--height") && i + 1 < argc) {
            long long v = 0;
            if (pc_parse_i64(argv[++i], &v) != 0 || v < 620 || v > 8192) {
                fprintf(stderr, "diffpretty: invalid --height\n"); return 2;
            }
            height = (int)v;
        } else if (!strcmp(a, "--render") && i + 1 < argc) {
            render = argv[++i];
        } else if (!strcmp(a, "--")) {
            while (i + 1 < argc && npos < 2) pos[npos++] = argv[++i];
            if (i + 1 < argc) { fprintf(stderr, "diffpretty: too many paths\n"); return 2; }
        } else if (a[0] == '-' && a[1]) {
            fprintf(stderr, "diffpretty: unknown option %s\n", a);
            return 2;
        } else {
            if (npos >= 2) { fprintf(stderr, "diffpretty: too many paths\n"); return 2; }
            pos[npos++] = a;
        }
    }
    const char *left_in = opt_left ? opt_left : (npos > 0 ? pos[0] : NULL);
    const char *right_in = opt_right ? opt_right : (npos > 1 ? pos[1] : NULL);
    if ((left_in == NULL) != (right_in == NULL)) {
        fprintf(stderr, "diffpretty: provide both a left and a right path\n");
        return 2;
    }

    char left_path[DP_PATH_MAX] = "", right_path[DP_PATH_MAX] = "", cli_err[512] = "";
    int cli_mode = 0; /* 0 none, 1 file, 2 dir */
    if (left_in && right_in) {
        if (resolve_path(left_in, left_path, sizeof(left_path), cli_err, sizeof(cli_err)) != 0 ||
            resolve_path(right_in, right_path, sizeof(right_path), cli_err, sizeof(cli_err)) != 0) {
            fprintf(stderr, "diffpretty: %s\n", cli_err);
            return 2;
        }
        int ld = pc_dir_exists(left_path), rd = pc_dir_exists(right_path);
        int lf = pc_is_file(left_path), rf = pc_is_file(right_path);
        if (ld && rd) cli_mode = 2;
        else if (lf && rf) cli_mode = 1;
        else {
            fprintf(stderr, "diffpretty: both paths must be readable files or both must be folders\n");
            return 2;
        }
    }

    if (font_init(NULL) != 0) {
        fprintf(stderr, "diffpretty: could not load fonts (looked in Ubuntu/DejaVu and Windows system font folders)\n");
        return 1;
    }
    App *s = (App *)calloc(1, sizeof(App));
    if (!s) { font_shutdown(); return 1; }
    s->ignore_ws = start_ignore_ws ? 1 : 0;
    s->view_unified = start_unified ? 1 : 0;
    s->pending_kind = DP_PEND_NONE;
    s->pending_row = -1;
    s->pick_side = -1;
    s->dir_sel = -1;
    s->cur_chunk = -1;
    s->last_click_row = -1;

    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "diffpretty";
    spec.brand_glyph = "di";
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
        fprintf(stderr, "diffpretty: could not initialize UI\n");
        free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, DP_BTN_OPEN_LEFT, "Open left", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, DP_BTN_OPEN_RIGHT, "Open right", "Ctrl+Shift+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, DP_BTN_SAVE, "Save", "Ctrl+S", PUI_BTN_PRIMARY);

    int rc = 0;
    if (cli_mode == 1) {
        if (load_pair_into(s, left_path, right_path, 1, 1, 0, 1, cli_err, sizeof(cli_err)) != 0) {
            fprintf(stderr, "diffpretty: %s\n", cli_err);
            rc = 1;
            goto cleanup;
        }
        s->cur_chunk = s->diff.nchunks > 0 ? 0 : -1;
    } else if (cli_mode == 2) {
        if (dir_compare_apply(s, left_path, right_path, cli_err, sizeof(cli_err)) != 0) {
            fprintf(stderr, "diffpretty: %s\n", cli_err);
            rc = 1;
            goto cleanup;
        }
    }
    dp_update_labels(s, &ui);
    dp_update_status_right(s, &ui);
    if (cli_mode == 1) {
        char sum[260];
        dp_summary_text(s, sum, sizeof(sum));
        if (s->diff.binary)
            dp_set_status(&ui, 4.0, "%s", sum);
        else
            dp_set_status(&ui, 4.0, "%s \xC2\xB7 V view \xC2\xB7 N/P change \xC2\xB7 F5/F6 copy", sum);
    } else if (cli_mode == 2) {
        char sum[260];
        dp_summary_text(s, sum, sizeof(sum));
        dp_set_status(&ui, 4.0, "%s", sum);
    } else {
        dp_set_status(&ui, 4.0, "Open two files to compare (Ctrl+O / Ctrl+Shift+O) \xC2\xB7 Dir compares folders");
    }
    pui_mark_dirty(&ui);

    if (render) rc = pui_render_png(&ui, render) == 0 ? 0 : 1;
    else rc = pui_run(&ui);

cleanup:
    pui_app_shutdown(&ui);
    diff_result_free(&s->diff);
    ddir_free(&s->ddir);
    free(s->ulines);
    free(s->uchunk_start);
    free(s);
    font_shutdown();
    return rc;
}
