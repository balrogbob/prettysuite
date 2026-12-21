/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - filepretty: dual-pane file manager with preview, history and chunked file jobs. */
#define _GNU_SOURCE
#include "fileapp.h"
#include "fileops.h"
#include "preview.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* X11 keysyms we use directly (no X11 headers linked). */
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
#define XK_F4        0xFFC1u
#define XK_F5        0xFFC2u
#define XK_F6        0xFFC3u
#define XK_F7        0xFFC4u
#define XK_F8        0xFFC5u
#define XK_Delete    0xFFFFu

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static void cb_tick(PuiApp *ui);
static int cb_close(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);

static void new_folder_cb(PuiApp *ui, const char *text);
static void new_file_cb(PuiApp *ui, const char *text);
static void rename_cb(PuiApp *ui, const char *text);
static void filter_cb(PuiApp *ui, const char *text);
static void path_cb(PuiApp *ui, const char *text);
static void chmod_prompt_cb(PuiApp *ui, const char *text);
static void confirm_cb(PuiApp *ui, int yes);

static int pane_refresh(App *s, PuiApp *ui, int pi, const char *select_name);
static int pane_navigate(App *s, PuiApp *ui, int pi, const char *dir, int add_history);
static void do_copy_move(App *s, PuiApp *ui, int move);
static void do_delete(App *s, PuiApp *ui);
static void start_delete_job(App *s, PuiApp *ui);
static void start_copy_move_job(App *s, PuiApp *ui, int move, int overwrite);
static void open_path_prompt(App *s, PuiApp *ui, const char *initial);
static void open_recent_popup(App *s, PuiApp *ui);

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

static int ci(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static int valid_new_name(const char *name)
{
    if (!name || !name[0]) return 0;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 0;
    if (strlen(name) >= FO_NAME_MAX) return 0;
    for (const char *p = name; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '/' || c == '\\' || c == ':' || c < 0x20) return 0;
    }
    return 1;
}

void fp_set_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[360];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void fp_show_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title, msg ? msg : "Unknown error", "OK", 0, NULL);
}

int fp_pane_selected_index(App *s, int pi)
{
    if (!s || pi < 0 || pi >= FP_PANE_COUNT) return -1;
    FpPane *p = &s->panes[pi];
    if (p->sel < 0 || p->sel >= p->nview || !p->view) return -1;
    int vi = p->view[p->sel];
    if (vi < 0 || vi >= p->list.count) return -1;
    return vi;
}

FEntry *fp_active_entry(App *s)
{
    int vi = fp_pane_selected_index(s, s ? s->active : 0);
    if (vi < 0) return NULL;
    return &s->panes[s->active].list.items[vi];
}

void fp_update_labels(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    FpPane *p = &s->panes[s->active];
    const char *path = p->path[0] ? p->path : ".";
    char chip[FP_PATH_MAX + 8];
    if (pc_path_is_root(path)) snprintf(chip, sizeof(chip), "/");
    else snprintf(chip, sizeof(chip), "%s", pc_basename(path));
    if (!chip[0]) snprintf(chip, sizeof(chip), "/");
    pui_set_chip(ui, "%s", chip);
    pui_set_title(ui, "filepretty \xE2\x80\x94 %s", path);
}

void fp_update_status_right(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    FpPane *p = &s->panes[s->active];
    char buf[420];
    int n = snprintf(buf, sizeof(buf), "%d item%s", p->nview, p->nview == 1 ? "" : "s");
    if (n < 0) n = 0;
    if (p->filter[0] && n < (int)sizeof(buf))
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, " \xC2\xB7 filter: %s", p->filter);
    if (p->mark_count > 0 && n > 0 && n < (int)sizeof(buf))
        snprintf(buf + n, sizeof(buf) - (size_t)n, " \xC2\xB7 %d marked", p->mark_count);
    pui_set_status_right(ui, "%s", buf);
}

static void pl_free(FpPathList *pl)
{
    if (!pl) return;
    for (int i = 0; i < pl->n; i++) free(pl->v[i]);
    free(pl->v);
    pl->v = NULL;
    pl->n = pl->cap = 0;
}

static int pl_push(FpPathList *pl, const char *path)
{
    if (pl->n >= pl->cap) {
        int nc = pl->cap ? pl->cap * 2 : 8;
        char **nv = (char **)realloc(pl->v, (size_t)nc * sizeof(char *));
        if (!nv) return -1;
        pl->v = nv;
        pl->cap = nc;
    }
    char *copy = pc_strdup(path);
    if (!copy) return -1;
    pl->v[pl->n++] = copy;
    return 0;
}

static int pane_target_paths(App *s, int pi, FpPathList *out, char *err, size_t errcap)
{
    memset(out, 0, sizeof(*out));
    FpPane *p = &s->panes[pi];
    char full[FP_PATH_MAX];
    if (p->mark_count > 0 && p->marks) {
        for (int i = 0; i < p->list.count; i++) {
            if (!p->marks[i]) continue;
            if (pc_path_join(full, sizeof(full), p->path, p->list.items[i].name) != 0 ||
                pl_push(out, full) != 0) {
                snprintf(err, errcap, "out of memory or path too long");
                pl_free(out);
                return -1;
            }
        }
    } else {
        int vi = fp_pane_selected_index(s, pi);
        if (vi >= 0) {
            if (pc_path_join(full, sizeof(full), p->path, p->list.items[vi].name) != 0 ||
                pl_push(out, full) != 0) {
                snprintf(err, errcap, "out of memory or path too long");
                pl_free(out);
                return -1;
            }
        }
    }
    if (out->n == 0) { snprintf(err, errcap, "nothing selected"); return -1; }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Pane loading and navigation                                         */
/* ------------------------------------------------------------------ */

static void recent_add(App *s, const char *dir)
{
    if (!s || !dir || !dir[0]) return;
    int found = -1;
    for (int i = 0; i < s->nrecent; i++)
        if (!strcmp(s->recent[i], dir)) { found = i; break; }
    if (found == 0) return;
    if (found > 0) {
        for (int i = found; i > 0; i--)
            memcpy(s->recent[i], s->recent[i - 1], FP_PATH_MAX);
    } else {
        int limit = s->nrecent < FP_RECENT_MAX ? s->nrecent : FP_RECENT_MAX - 1;
        for (int i = limit; i > 0; i--)
            memcpy(s->recent[i], s->recent[i - 1], FP_PATH_MAX);
        s->nrecent = s->nrecent < FP_RECENT_MAX ? s->nrecent + 1 : FP_RECENT_MAX;
    }
    snprintf(s->recent[0], FP_PATH_MAX, "%s", dir);
}

static int resolve_dir(const char *input, char *out, size_t cap, char *err, size_t errcap)
{
    char trimmed[FP_PATH_MAX];
    copy_trim(trimmed, sizeof(trimmed), input);
    if (!trimmed[0]) { snprintf(err, errcap, "No folder path given"); return -1; }
    char expanded[FP_PATH_MAX * 2];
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
    char abs[FP_PATH_MAX * 2];
    if (pc_path_abs(expanded, abs, sizeof(abs)) != 0) {
        snprintf(err, errcap, "Path is too long");
        return -1;
    }
    pc_path_slashes(abs);
    char resolved[FP_PATH_MAX * 2];
    if (realpath(abs, resolved)) {
        pc_path_slashes(resolved);
        if (strlen(resolved) >= cap) { snprintf(err, errcap, "Path is too long"); return -1; }
        snprintf(out, cap, "%s", resolved);
    } else {
        if (strlen(abs) >= cap) { snprintf(err, errcap, "Path is too long"); return -1; }
        snprintf(out, cap, "%s", abs);
    }
    if (!fo_is_dir(out)) {
        snprintf(err, errcap, "Not a folder: %s", out);
        return -1;
    }
    return 0;
}

static void pane_ensure_scroll(FpPane *p)
{
    if (!p) return;
    int rows = p->rows_visible > 0 ? p->rows_visible : 1;
    int maxscroll = p->nview > rows ? p->nview - rows : 0;
    if (p->nview < 1) { p->sel = -1; p->scroll = 0; return; }
    if (p->sel < 0) p->sel = 0;
    if (p->sel >= p->nview) p->sel = p->nview - 1;
    if (p->sel < p->scroll) p->scroll = p->sel;
    if (p->sel >= p->scroll + rows) p->scroll = p->sel - rows + 1;
    if (p->scroll < 0) p->scroll = 0;
    if (p->scroll > maxscroll) p->scroll = maxscroll;
}

static int pane_load_core(App *s, int pi, const char *resolved, int keep_filter,
                          const char *select_name, char *err, size_t errcap)
{
    FpPane *p = &s->panes[pi];
    char newpath[FP_PATH_MAX];
    if (snprintf(newpath, sizeof(newpath), "%s", resolved) >= (int)sizeof(newpath)) {
        snprintf(err, errcap, "Path is too long");
        return -1;
    }
    FListing nl;
    if (fl_load(newpath, &nl, err, errcap) != 0) return -1;
    int cap = nl.count > 0 ? nl.count : 1;
    unsigned char *marks = (unsigned char *)calloc((size_t)cap, 1u);
    int *view = (int *)malloc((size_t)cap * sizeof(int));
    if (!marks || !view) {
        free(marks); free(view);
        fl_free(&nl);
        snprintf(err, errcap, "Out of memory reading folder");
        return -1;
    }
    fl_free(&p->list);
    free(p->marks);
    free(p->view);
    p->marks = marks;
    p->marks_cap = cap;
    p->view = view;
    p->view_cap = cap;
    p->list = nl;
    p->mark_count = 0;
    if (!keep_filter) p->filter[0] = '\0';
    memcpy(p->path, newpath, strlen(newpath) + 1u);
    p->nview = 0;
    for (int i = 0; i < nl.count; i++) {
        if (!p->filter[0] || pc_ci_contains(nl.items[i].name, p->filter))
            p->view[p->nview++] = i;
    }
    p->sel = -1;
    if (select_name && select_name[0]) {
        for (int j = 0; j < p->nview; j++)
            if (!strcmp(nl.items[p->view[j]].name, select_name)) { p->sel = j; break; }
    }
    if (p->sel < 0 && p->nview > 0) p->sel = 0;
    p->scroll = 0;
    return 0;
}

static void pane_rebuild_view(FpPane *p)
{
    if (!p || !p->view) return;
    if (p->marks && p->marks_cap > 0) memset(p->marks, 0, (size_t)p->marks_cap);
    p->mark_count = 0;
    p->nview = 0;
    for (int i = 0; i < p->list.count; i++) {
        if (!p->filter[0] || pc_ci_contains(p->list.items[i].name, p->filter))
            p->view[p->nview++] = i;
    }
    p->sel = p->nview > 0 ? 0 : -1;
    p->scroll = 0;
    pane_ensure_scroll(p);
}

static void update_preview(App *s, PuiApp *ui)
{
    (void)ui;
    preview_free(&s->preview);
    FEntry *e = fp_active_entry(s);
    if (!e) return;
    char full[FP_PATH_MAX];
    FpPane *p = &s->panes[s->active];
    if (pc_path_join(full, sizeof(full), p->path, e->name) != 0) return;
    preview_load(&s->preview, full, e->is_dir);
}

static int pane_refresh(App *s, PuiApp *ui, int pi, const char *select_name)
{
    FpPane *p = &s->panes[pi];
    if (!p->path[0]) return -1;
    char saved_sel[FO_NAME_MAX] = "";
    if (!select_name) {
        int vi = fp_pane_selected_index(s, pi);
        if (vi >= 0) snprintf(saved_sel, sizeof(saved_sel), "%s", p->list.items[vi].name);
        select_name = saved_sel[0] ? saved_sel : NULL;
    }
    char err[512] = "";
    if (pane_load_core(s, pi, p->path, 1, select_name, err, sizeof(err)) != 0) {
        if (s->job == NULL) fp_set_status(ui, 4.0, "Cannot refresh folder: %s", err);
        return -1;
    }
    pane_ensure_scroll(p);
    if (pi == s->active) update_preview(s, ui);
    fp_update_labels(s, ui);
    fp_update_status_right(s, ui);
    pui_mark_dirty(ui);
    return 0;
}

static int pane_navigate(App *s, PuiApp *ui, int pi, const char *dir, int add_history)
{
    FpPane *p = &s->panes[pi];
    char resolved[FP_PATH_MAX], err[512] = "";
    if (resolve_dir(dir, resolved, sizeof(resolved), err, sizeof(err)) != 0) return -1;
    char old[FP_PATH_MAX];
    snprintf(old, sizeof(old), "%s", p->path);
    if (pane_load_core(s, pi, resolved, 0, NULL, err, sizeof(err)) != 0) return -1;
    if (add_history && old[0] && strcmp(old, resolved) != 0) {
        if (p->nback >= FP_HIST_MAX) {
            memmove(p->back[0], p->back[1], (FP_HIST_MAX - 1) * FP_PATH_MAX);
            p->nback = FP_HIST_MAX - 1;
        }
        snprintf(p->back[p->nback], FP_PATH_MAX, "%s", old);
        p->nback++;
        p->nfwd = 0;
    }
    recent_add(s, resolved);
    pane_ensure_scroll(p);
    if (pi == s->active) update_preview(s, ui);
    fp_update_labels(s, ui);
    fp_update_status_right(s, ui);
    pui_mark_dirty(ui);
    return 0;
}

static void pane_history_go(App *s, PuiApp *ui, int pi, int dir)
{
    FpPane *p = &s->panes[pi];
    char current[FP_PATH_MAX];
    snprintf(current, sizeof(current), "%s", p->path);
    char target[FP_PATH_MAX];
    if (dir < 0) {
        if (p->nback <= 0) { fp_set_status(ui, 2.0, "No earlier location"); return; }
        snprintf(target, sizeof(target), "%s", p->back[p->nback - 1]);
    } else {
        if (p->nfwd <= 0) { fp_set_status(ui, 2.0, "No later location"); return; }
        snprintf(target, sizeof(target), "%s", p->fwd[p->nfwd - 1]);
    }
    if (pane_navigate(s, ui, pi, target, 0) != 0) return;
    if (dir < 0) {
        p->nback--;
        if (p->nfwd >= FP_HIST_MAX) {
            memmove(p->fwd[0], p->fwd[1], (FP_HIST_MAX - 1) * FP_PATH_MAX);
            p->nfwd = FP_HIST_MAX - 1;
        }
        snprintf(p->fwd[p->nfwd], FP_PATH_MAX, "%s", current);
        p->nfwd++;
    } else {
        p->nfwd--;
        if (p->nback >= FP_HIST_MAX) {
            memmove(p->back[0], p->back[1], (FP_HIST_MAX - 1) * FP_PATH_MAX);
            p->nback = FP_HIST_MAX - 1;
        }
        snprintf(p->back[p->nback], FP_PATH_MAX, "%s", current);
        p->nback++;
    }
    pui_mark_dirty(ui);
}

static void set_active_pane(App *s, PuiApp *ui, int pi)
{
    if (pi < 0 || pi >= FP_PANE_COUNT) return;
    if (s->active != pi) {
        s->active = pi;
        update_preview(s, ui);
        fp_update_labels(s, ui);
        fp_update_status_right(s, ui);
        pui_mark_dirty(ui);
    }
}

static void select_event(App *s, PuiApp *ui, int pi, int sel)
{
    FpPane *p = &s->panes[pi];
    if (p->nview < 1) return;
    sel = ci(sel, 0, p->nview - 1);
    if (p->sel == sel) return;
    p->sel = sel;
    pane_ensure_scroll(p);
    if (pi == s->active) update_preview(s, ui);
    fp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void toggle_mark(App *s, PuiApp *ui, int pi)
{
    FpPane *p = &s->panes[pi];
    int vi = fp_pane_selected_index(s, pi);
    if (vi < 0 || !p->marks || vi >= p->marks_cap) return;
    if (p->marks[vi]) { p->marks[vi] = 0; if (p->mark_count > 0) p->mark_count--; }
    else { p->marks[vi] = 1; p->mark_count++; }
    fp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void mark_all_visible(App *s, PuiApp *ui, int pi)
{
    FpPane *p = &s->panes[pi];
    if (!p->marks) return;
    for (int j = 0; j < p->nview; j++) {
        int vi = p->view[j];
        if (vi >= 0 && vi < p->marks_cap) p->marks[vi] = 1;
    }
    p->mark_count = p->nview;
    fp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void clear_marks(App *s, PuiApp *ui, int pi)
{
    FpPane *p = &s->panes[pi];
    if (p->marks && p->marks_cap > 0) memset(p->marks, 0, (size_t)p->marks_cap);
    p->mark_count = 0;
    fp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void enter_selected(App *s, PuiApp *ui)
{
    FEntry *e = fp_active_entry(s);
    if (!e) return;
    if (!e->is_dir) {
        fp_set_status(ui, 2.5, "Preview shows this file; select a folder to open it");
        return;
    }
    FpPane *p = &s->panes[s->active];
    char full[FP_PATH_MAX];
    if (pc_path_join(full, sizeof(full), p->path, e->name) != 0) return;
    char err[512] = "";
    char resolved[FP_PATH_MAX];
    if (resolve_dir(full, resolved, sizeof(resolved), err, sizeof(err)) != 0) {
        fp_show_error(ui, "Cannot open folder", err);
        return;
    }
    if (pane_navigate(s, ui, s->active, resolved, 1) != 0) {
        fp_show_error(ui, "Cannot open folder", err[0] ? err : "The folder could not be read.");
    }
}

/* ------------------------------------------------------------------ */
/* Prompt / confirm actions                                            */
/* ------------------------------------------------------------------ */

static void do_new_folder(App *s, PuiApp *ui)
{
    if (s->job) return;
    s->prompt_pane = s->active;
    pui_prompt_open(ui, "New folder", "", "Name for the new folder \xC2\xB7 Esc cancel",
                    new_folder_cb);
}

static void do_new_file(App *s, PuiApp *ui)
{
    if (s->job) return;
    s->prompt_pane = s->active;
    pui_prompt_open(ui, "New file", "", "Name for the new empty file \xC2\xB7 Esc cancel",
                    new_file_cb);
}

static void new_folder_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    int pi = s->prompt_pane;
    if (pi < 0 || pi >= FP_PANE_COUNT) return;
    char name[FO_NAME_MAX], err[512] = "";
    copy_trim(name, sizeof(name), text);
    if (!valid_new_name(name)) {
        fp_show_error(ui, "Invalid name", "Use a single name without slashes, colons or control characters.");
        return;
    }
    FpPane *p = &s->panes[pi];
    char full[FP_PATH_MAX];
    if (pc_path_join(full, sizeof(full), p->path, name) != 0) return;
    if (fo_path_exists(full)) {
        fp_show_error(ui, "Cannot create folder", "An item with that name already exists in this folder.");
        return;
    }
    if (fo_mkdir(full, err, sizeof(err)) != 0) {
        fp_show_error(ui, "Cannot create folder", err);
        return;
    }
    pane_refresh(s, ui, pi, name);
    fp_set_status(ui, 3.5, "Created folder %s", name);
}

static void new_file_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    int pi = s->prompt_pane;
    if (pi < 0 || pi >= FP_PANE_COUNT) return;
    char name[FO_NAME_MAX], err[512] = "";
    copy_trim(name, sizeof(name), text);
    if (!valid_new_name(name)) {
        fp_show_error(ui, "Invalid name", "Use a single name without slashes, colons or control characters.");
        return;
    }
    FpPane *p = &s->panes[pi];
    char full[FP_PATH_MAX];
    if (pc_path_join(full, sizeof(full), p->path, name) != 0) return;
    if (fo_path_exists(full)) {
        fp_show_error(ui, "Cannot create file", "An item with that name already exists in this folder.");
        return;
    }
    if (fo_touch(full, err, sizeof(err)) != 0) {
        fp_show_error(ui, "Cannot create file", err);
        return;
    }
    pane_refresh(s, ui, pi, name);
    fp_set_status(ui, 3.5, "Created file %s", name);
}

static void do_rename(App *s, PuiApp *ui)
{
    if (s->job) return;
    int pi = s->active;
    FpPane *p = &s->panes[pi];
    int vi = fp_pane_selected_index(s, pi);
    if (vi < 0) { fp_set_status(ui, 2.5, "Select an item to rename"); return; }
    const char *name = p->list.items[vi].name;
    if (pc_path_join(s->rename_src, sizeof(s->rename_src), p->path, name) != 0) return;
    snprintf(s->rename_old, sizeof(s->rename_old), "%s", name);
    s->rename_pane = pi;
    pui_prompt_open(ui, "Rename", name, "New name \xC2\xB7 Esc cancel", rename_cb);
}

static void rename_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    int pi = s->rename_pane;
    if (pi < 0 || pi >= FP_PANE_COUNT) return;
    char name[FO_NAME_MAX], err[512] = "";
    copy_trim(name, sizeof(name), text);
    if (!valid_new_name(name)) {
        fp_show_error(ui, "Invalid name", "Use a single name without slashes, colons or control characters.");
        return;
    }
    if (!strcmp(name, s->rename_old)) return;
    char dir[FP_PATH_MAX];
    pc_dirname(s->rename_src, dir, sizeof(dir));
    if (!dir[0]) snprintf(dir, sizeof(dir), ".");
    char dst[FP_PATH_MAX];
    if (pc_path_join(dst, sizeof(dst), dir, name) != 0) return;
    if (fo_path_exists(dst)) {
        fp_show_error(ui, "Cannot rename", "An item with the new name already exists in this folder.");
        return;
    }
    if (fo_rename(s->rename_src, dst, err, sizeof(err)) != 0) {
        fp_show_error(ui, "Cannot rename", err);
        return;
    }
    pane_refresh(s, ui, pi, name);
    fp_set_status(ui, 3.5, "Renamed %s to %s", s->rename_old, name);
}

static void open_recent_popup(App *s, PuiApp *ui)
{
    if (s->job) return;
    if (s->nrecent <= 0) { fp_set_status(ui, 2.5, "No recent locations yet"); return; }
    s->popup = FP_POPUP_RECENT;
    s->popup_sel = 0;
    fp_layout(s, ui);
    pui_mark_dirty(ui);
}

static void recent_choose(App *s, PuiApp *ui, int idx)
{
    if (idx < 0 || idx >= s->nrecent) return;
    char target[FP_PATH_MAX];
    snprintf(target, sizeof(target), "%s", s->recent[idx]);
    s->popup = FP_POPUP_NONE;
    char err[512] = "";
    char resolved[FP_PATH_MAX];
    if (resolve_dir(target, resolved, sizeof(resolved), err, sizeof(err)) != 0) {
        fp_show_error(ui, "Cannot open folder", err);
        pui_mark_dirty(ui);
        return;
    }
    if (pane_navigate(s, ui, s->active, resolved, 1) != 0)
        fp_show_error(ui, "Cannot open folder", "The recent folder could not be read.");
    pui_mark_dirty(ui);
}

static void do_filter(App *s, PuiApp *ui)
{
    if (s->job) return;
    s->prompt_pane = s->active;
    FpPane *p = &s->panes[s->prompt_pane];
    pui_prompt_open(ui, "Filter folder", p->filter,
                    "Show entries containing this text; empty clears the filter \xC2\xB7 Esc cancel",
                    filter_cb);
}

static void filter_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    int pi = s->prompt_pane;
    if (pi < 0 || pi >= FP_PANE_COUNT) return;
    char buf[FP_FILTER_MAX];
    copy_trim(buf, sizeof(buf), text);
    FpPane *p = &s->panes[pi];
    snprintf(p->filter, sizeof(p->filter), "%s", buf);
    pane_rebuild_view(p);
    if (pi == s->active) update_preview(s, ui);
    fp_update_status_right(s, ui);
    if (p->filter[0]) fp_set_status(ui, 3.0, "Filter: %s", p->filter);
    else fp_set_status(ui, 2.5, "Filter cleared");
    pui_mark_dirty(ui);
}

static void open_path_prompt(App *s, PuiApp *ui, const char *initial)
{
    if (s->job) return;
    s->prompt_pane = s->active;
    pui_prompt_open(ui, "Go to folder", initial ? initial : "",
                    "Folder path; relative paths start at this pane \xC2\xB7 Esc cancel", path_cb);
}

static void path_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    int pi = s->prompt_pane;
    if (pi < 0 || pi >= FP_PANE_COUNT) return;
    char trimmed[FP_PATH_MAX], err[512] = "";
    copy_trim(trimmed, sizeof(trimmed), text);
    if (!trimmed[0]) return;
    char full[FP_PATH_MAX * 2];
    if (trimmed[0] == '~' || pc_path_is_abs(trimmed)) {
        snprintf(full, sizeof(full), "%s", trimmed);
    } else {
        FpPane *p = &s->panes[pi];
        if (pc_path_join(full, sizeof(full), p->path, trimmed) != 0) {
            fp_show_error(ui, "Cannot open folder", "Path is too long");
            return;
        }
    }
    char resolved[FP_PATH_MAX];
    if (resolve_dir(full, resolved, sizeof(resolved), err, sizeof(err)) != 0) {
        fp_show_error(ui, "Cannot open folder", err);
        return;
    }
    if (pane_navigate(s, ui, pi, resolved, 1) != 0) {
        fp_show_error(ui, "Cannot open folder", "The folder could not be read.");
        return;
    }
    fp_set_status(ui, 3.0, "%s", resolved);
}

static void do_chmod(App *s, PuiApp *ui)
{
    if (s->job) return;
    int pi = s->active;
    FpPane *p = &s->panes[pi];
    int vi = fp_pane_selected_index(s, pi);
    if (vi < 0) { fp_set_status(ui, 2.5, "Select an item to change permissions"); return; }
    const FEntry *e = &p->list.items[vi];
    if (pc_path_join(s->pend_src, sizeof(s->pend_src), p->path, e->name) != 0) return;
    snprintf(s->pend_name, sizeof(s->pend_name), "%s", e->name);
    s->pend_pane = pi;
    s->pend_mode = e->mode;
    char initial[16];
    snprintf(initial, sizeof(initial), "%04o", (unsigned)(e->mode & 07777u));
    s->prompt_pane = pi;
    pui_prompt_open(ui, "Permissions", initial,
                    "Octal mode, e.g. 755 or 0644 \xC2\xB7 Esc cancel", chmod_prompt_cb);
}

static void chmod_prompt_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    char buf[32];
    copy_trim(buf, sizeof(buf), text);
    size_t n = strlen(buf);
    if (n < 1 || n > 4) {
        fp_show_error(ui, "Invalid permissions", "Enter an octal mode such as 755 or 0644.");
        return;
    }
    unsigned mode = 0;
    for (size_t i = 0; i < n; i++) {
        if (buf[i] < '0' || buf[i] > '7') {
            fp_show_error(ui, "Invalid permissions", "Enter an octal mode such as 755 or 0644.");
            return;
        }
        mode = mode * 8u + (unsigned)(buf[i] - '0');
    }
    if (mode > 07777u) {
        fp_show_error(ui, "Invalid permissions", "Enter an octal mode such as 755 or 0644.");
        return;
    }
    s->pend_mode = mode;
    s->pend_kind = FP_PEND_CHMOD;
    char msg[700];
    snprintf(msg, sizeof(msg), "Set permissions of %s to %04o?", s->pend_name, mode);
    pui_confirm_open(ui, "Change permissions?", msg, "Apply", 0, confirm_cb);
}

static void do_copy_move(App *s, PuiApp *ui, int move)
{
    if (s->job) return;
    if (s->active < 0 || s->active >= FP_PANE_COUNT) return;
    FpPathList pl;
    char err[512] = "";
    if (pane_target_paths(s, s->active, &pl, err, sizeof(err)) != 0) {
        fp_set_status(ui, 2.5, "Select a file or folder first");
        return;
    }
    int other = 1 - s->active;
    const char *dst_dir = s->panes[other].path;
    int same = 0, filec = 0, dirc = 0;
    char first[FP_PATH_MAX] = "";
    if (fo_copy_check((const char *const *)pl.v, pl.n, dst_dir, &same, &filec, &dirc,
                      first, sizeof(first), err, sizeof(err)) != 0) {
        pl_free(&pl);
        fp_show_error(ui, move ? "Cannot move" : "Cannot copy", err);
        return;
    }
    if (dirc > 0) {
        pl_free(&pl);
        char msg[700];
        snprintf(msg, sizeof(msg),
                 "A file or folder named %.200s already exists in the destination, or a file/folder type conflicts. Rename the destination first.",
                 first[0] ? first : "item");
        fp_show_error(ui, "Destination already exists", msg);
        return;
    }
    if (same >= pl.n) {
        pl_free(&pl);
        fp_set_status(ui, 3.0, "Source and destination are the same folder");
        return;
    }
    pl_free(&s->pend_paths);
    s->pend_paths = pl;
    s->pend_kind = FP_PEND_NONE;
    snprintf(s->pend_dst, sizeof(s->pend_dst), "%s", dst_dir);
    s->pend_pane = s->active;
    s->pend_dest_pane = other;
    if (filec > 0) {
        s->pend_kind = move ? FP_PEND_MOVE_OVERWRITE : FP_PEND_COPY_OVERWRITE;
        char msg[700];
        snprintf(msg, sizeof(msg), "%d existing file%s already exist%s in the destination. Overwrite?",
                 filec, filec == 1 ? "" : "s", filec == 1 ? "s" : "");
        pui_confirm_open(ui, "Overwrite existing files?", msg, "Overwrite", 1, confirm_cb);
        return;
    }
    start_copy_move_job(s, ui, move, 0);
}

static void do_delete(App *s, PuiApp *ui)
{
    if (s->job) return;
    FpPathList pl;
    char err[512] = "";
    if (pane_target_paths(s, s->active, &pl, err, sizeof(err)) != 0) {
        fp_set_status(ui, 2.5, "Select an item to delete");
        return;
    }
    pl_free(&s->pend_paths);
    s->pend_paths = pl;
    s->pend_pane = s->active;
    s->pend_kind = FP_PEND_DELETE;
    char title[256], msg[700];
    if (pl.n == 1) {
        FpPane *p = &s->panes[s->active];
        int vi = fp_pane_selected_index(s, s->active);
        const char *name = (vi >= 0) ? p->list.items[vi].name : "item";
        snprintf(title, sizeof(title), "Delete \"%.180s\"?", name);
        snprintf(msg, sizeof(msg), "Delete %.280s permanently? This cannot be undone.", name);
    } else {
        snprintf(title, sizeof(title), "Delete %d items?", pl.n);
        snprintf(msg, sizeof(msg), "These %d items will be permanently deleted. This cannot be undone.", pl.n);
    }
    pui_confirm_open(ui, title, msg, "Delete", 1, confirm_cb);
}

static void start_job(App *s, PuiApp *ui, FJob *job, const char *label, int dest_pane)
{
    if (!job) return;
    if (fo_job_is_empty(job)) {
        fo_job_free(job);
        fp_set_status(ui, 2.5, "Nothing to do");
        return;
    }
    s->job = job;
    snprintf(s->job_label, sizeof(s->job_label), "%s", label);
    s->job_dest_pane = dest_pane;
    s->popup = FP_POPUP_NONE;
    fp_set_status(ui, 3600.0, "%s\xE2\x80\xA6", label);
    pui_mark_dirty(ui);
}

static void start_delete_job(App *s, PuiApp *ui)
{
    FJob *job = fo_job_new();
    if (!job) { fp_show_error(ui, "Cannot delete", "Out of memory."); return; }
    char err[512] = "";
    if (fo_job_plan_delete(job, (const char *const *)s->pend_paths.v, s->pend_paths.n,
                           err, sizeof(err)) != 0) {
        fo_job_free(job);
        pl_free(&s->pend_paths);
        fp_show_error(ui, "Cannot delete", err);
        return;
    }
    start_job(s, ui, job, "Deleting", -1);
    pl_free(&s->pend_paths);
}

static void start_copy_move_job(App *s, PuiApp *ui, int move, int overwrite)
{
    FJob *job = fo_job_new();
    if (!job) {
        pl_free(&s->pend_paths);
        fp_show_error(ui, "Cannot copy", "Out of memory.");
        return;
    }
    char err[512] = "";
    int rc = move
        ? fo_job_plan_move(job, (const char *const *)s->pend_paths.v, s->pend_paths.n,
                           s->pend_dst, overwrite, err, sizeof(err))
        : fo_job_plan_copy(job, (const char *const *)s->pend_paths.v, s->pend_paths.n,
                           s->pend_dst, overwrite, err, sizeof(err));
    if (rc != 0) {
        fo_job_free(job);
        pl_free(&s->pend_paths);
        fp_show_error(ui, move ? "Cannot move" : "Cannot copy", err);
        return;
    }
    if (fo_job_is_empty(job)) {
        fo_job_free(job);
        pl_free(&s->pend_paths);
        fp_set_status(ui, 3.0, "Nothing to do: source and destination are the same");
        return;
    }
    start_job(s, ui, job, move ? "Moving" : "Copying", s->pend_dest_pane);
    pl_free(&s->pend_paths);
}

static void confirm_cb(PuiApp *ui, int yes)
{
    App *s = (App *)ui->user;
    int kind = s->pend_kind;
    s->pend_kind = FP_PEND_NONE;
    if (kind == FP_PEND_DELETE) {
        if (yes) start_delete_job(s, ui);
        else pl_free(&s->pend_paths);
        return;
    }
    if (kind == FP_PEND_COPY_OVERWRITE || kind == FP_PEND_MOVE_OVERWRITE) {
        if (yes) start_copy_move_job(s, ui, kind == FP_PEND_MOVE_OVERWRITE, 1);
        else pl_free(&s->pend_paths);
        return;
    }
    if (kind == FP_PEND_CHMOD) {
        if (!yes) return;
        char err[512] = "";
        int pi = s->pend_pane;
        if (fo_chmod(s->pend_src, s->pend_mode, err, sizeof(err)) != 0) {
            fp_show_error(ui, "Cannot change permissions", err);
            return;
        }
        if (pi >= 0 && pi < FP_PANE_COUNT) pane_refresh(s, ui, pi, NULL);
        fp_set_status(ui, 3.5, "Permissions of %s set to %04o", s->pend_name, s->pend_mode);
    }
}

/* ------------------------------------------------------------------ */
/* Input callbacks                                                     */
/* ------------------------------------------------------------------ */

static void cb_draw(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (s) fp_draw(s, ui);
}

static void toggle_active_pane(App *s, PuiApp *ui)
{
    set_active_pane(s, ui, 1 - s->active);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    App *s = (App *)ui->user;
    if (!s) return;
    fp_layout(s, ui);
    if (s->job) return;

    if (s->popup == FP_POPUP_RECENT) {
        if (keysym == XK_Escape) {
            s->popup = FP_POPUP_NONE;
            pui_mark_dirty(ui);
        } else if (keysym == XK_Up) {
            if (s->popup_sel > 0) s->popup_sel--;
            pui_mark_dirty(ui);
        } else if (keysym == XK_Down) {
            if (s->popup_sel + 1 < s->nrecent) s->popup_sel++;
            pui_mark_dirty(ui);
        } else if (keysym == XK_Home) {
            s->popup_sel = 0;
            pui_mark_dirty(ui);
        } else if (keysym == XK_End) {
            s->popup_sel = s->nrecent > 0 ? s->nrecent - 1 : 0;
            pui_mark_dirty(ui);
        } else if (keysym == XK_Return) {
            recent_choose(s, ui, s->popup_sel);
        }
        return;
    }

    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    int alt = (state & 8u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;
    FpPane *p = &s->panes[s->active];

    if (alt && (keysym == XK_Left || keysym == XK_Right)) {
        pane_history_go(s, ui, s->active, keysym == XK_Left ? -1 : 1);
        return;
    }
    if (ctrl) {
        switch (k) {
        case 'q':
            if (!s->job) pui_close(ui);
            break;
        case 'f': do_filter(s, ui); break;
        case 'l': open_path_prompt(s, ui, p->path); break;
        case 'h': open_recent_popup(s, ui); break;
        case 'r':
            if (pane_refresh(s, ui, s->active, NULL) != 0) fp_set_status(ui, 3, "Refresh failed");
            break;
        case 'a': mark_all_visible(s, ui, s->active); break;
        default: break;
        }
        return;
    }

    switch (keysym) {
    case XK_Tab: toggle_active_pane(s, ui); return;
    case XK_F4: do_rename(s, ui); return;
    case XK_F5: do_copy_move(s, ui, 0); return;
    case XK_F6: do_copy_move(s, ui, 1); return;
    case XK_F7:
        if (shift) do_new_file(s, ui); else do_new_folder(s, ui);
        return;
    case XK_F8: do_chmod(s, ui); return;
    case XK_Delete: do_delete(s, ui); return;
    case XK_BackSpace: {
        if (pc_path_is_root(p->path)) return;
        char parent[FP_PATH_MAX];
        pc_dirname(p->path, parent, sizeof(parent));
        if (!parent[0]) snprintf(parent, sizeof(parent), "/");
        char err[512] = "";
        char resolved[FP_PATH_MAX];
        if (resolve_dir(parent, resolved, sizeof(resolved), err, sizeof(err)) != 0) {
            fp_show_error(ui, "Cannot open folder", err);
            return;
        }
        if (pane_navigate(s, ui, s->active, resolved, 1) != 0)
            fp_show_error(ui, "Cannot open folder", "The parent folder could not be read.");
        return;
    }
    case XK_Return:
        enter_selected(s, ui);
        return;
    case XK_Escape:
        if (p->filter[0]) {
            p->filter[0] = '\0';
            pane_rebuild_view(p);
            update_preview(s, ui);
            fp_update_status_right(s, ui);
            fp_set_status(ui, 2.5, "Filter cleared");
            pui_mark_dirty(ui);
        } else if (p->mark_count > 0) {
            clear_marks(s, ui, s->active);
        }
        return;
    case ' ':
        toggle_mark(s, ui, s->active);
        if (p->sel + 1 < p->nview) select_event(s, ui, s->active, p->sel + 1);
        return;
    default:
        break;
    }

    if (keysym == '/') {
        open_path_prompt(s, ui, "/");
        return;
    }
    if (keysym == XK_Up) {
        select_event(s, ui, s->active, p->sel - 1);
    } else if (keysym == XK_Down) {
        select_event(s, ui, s->active, p->sel + 1);
    } else if (keysym == XK_PageUp) {
        int rows = p->rows_visible > 1 ? p->rows_visible - 1 : 1;
        select_event(s, ui, s->active, p->sel - rows);
    } else if (keysym == XK_PageDown) {
        int rows = p->rows_visible > 1 ? p->rows_visible - 1 : 1;
        select_event(s, ui, s->active, p->sel + rows);
    } else if (keysym == XK_Home) {
        select_event(s, ui, s->active, 0);
    } else if (keysym == XK_End) {
        select_event(s, ui, s->active, p->nview - 1);
    }
    (void)shift;
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    App *s = (App *)ui->user;
    if (!s || s->job) return;
    fp_layout(s, ui);
    if (s->popup == FP_POPUP_RECENT) {
        if (button == 1) {
            int row = -1;
            float ly = (float)y - s->popup_list_y;
            if (ly >= 0.0f) row = (int)floorf(ly / 30.0f);
            if (row >= 0 && row < s->nrecent) {
                recent_choose(s, ui, row);
            } else {
                s->popup = FP_POPUP_NONE;
                pui_mark_dirty(ui);
            }
        }
        return;
    }
    if (button != 1) return;
    if (!((float)x >= s->card.x && (float)x < s->card.x + s->card.w &&
          (float)y >= s->card.y && (float)y < s->card.y + s->card.h)) return;

    /* toolbar buttons */
    PuiRect btns[8] = { s->r_copy, s->r_move, s->r_rename, s->r_delete,
                        s->r_chmod, s->r_path, s->r_recent, s->r_filter };
    for (int i = 0; i < 8; i++) {
        if ((float)x >= btns[i].x && (float)x < btns[i].x + btns[i].w &&
            (float)y >= btns[i].y && (float)y < btns[i].y + btns[i].h) {
            switch (i) {
            case 0: do_copy_move(s, ui, 0); break;
            case 1: do_copy_move(s, ui, 1); break;
            case 2: do_rename(s, ui); break;
            case 3: do_delete(s, ui); break;
            case 4: do_chmod(s, ui); break;
            case 5: open_path_prompt(s, ui, s->panes[s->active].path); break;
            case 6: open_recent_popup(s, ui); break;
            case 7: do_filter(s, ui); break;
            default: break;
            }
            return;
        }
    }
    if ((float)y >= s->card.y + 10.0f && (float)y < s->card.y + 40.0f) return;

    for (int pi = 0; pi < FP_PANE_COUNT; pi++) {
        FpPane *p = &s->panes[pi];
        if (!((float)x >= p->rect.x && (float)x < p->rect.x + p->rect.w &&
              (float)y >= p->rect.y && (float)y < p->rect.y + p->rect.h)) continue;
        set_active_pane(s, ui, pi);
        if ((float)x >= p->r_up.x && (float)x < p->r_up.x + p->r_up.w &&
            (float)y >= p->r_up.y && (float)y < p->r_up.y + p->r_up.h) {
            if (pc_path_is_root(p->path)) return;
            char parent[FP_PATH_MAX], err[512] = "", resolved[FP_PATH_MAX];
            pc_dirname(p->path, parent, sizeof(parent));
            if (!parent[0]) snprintf(parent, sizeof(parent), "/");
            if (resolve_dir(parent, resolved, sizeof(resolved), err, sizeof(err)) != 0) {
                fp_show_error(ui, "Cannot open folder", err);
                return;
            }
            if (pane_navigate(s, ui, pi, resolved, 1) != 0)
                fp_show_error(ui, "Cannot open folder", "The parent folder could not be read.");
            return;
        }
        if ((float)x >= p->r_home.x && (float)x < p->r_home.x + p->r_home.w &&
            (float)y >= p->r_home.y && (float)y < p->r_home.y + p->r_home.h) {
            if (pane_navigate(s, ui, pi, pc_home_dir(), 1) != 0)
                fp_show_error(ui, "Cannot open folder", "The home folder could not be read.");
            return;
        }
        if ((float)x >= p->list_area.x && (float)x < p->list_area.x + p->list_area.w &&
            (float)y >= p->list_area.y && (float)y < p->list_area.y + p->list_area.h) {
            int j = (int)floorf(((float)y - p->list_area.y) / FP_ROW_H);
            if (j >= 0 && j < p->rows_visible) {
                int idx = p->scroll + j;
                if (idx >= 0 && idx < p->nview) {
                    double now = pc_now_ms();
                    int dbl = (s->last_click_pane == pi && s->last_click_row == idx &&
                               now - s->last_click_ms < 450.0);
                    s->last_click_ms = now;
                    s->last_click_pane = pi;
                    s->last_click_row = idx;
                    select_event(s, ui, pi, idx);
                    if (dbl) {
                        FEntry *e = fp_active_entry(s);
                        if (e && e->is_dir) enter_selected(s, ui);
                    }
                }
            }
        }
        return;
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    App *s = (App *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    if (s->popup == FP_POPUP_RECENT && x >= 0 && y >= 0) {
        fp_layout(s, ui);
        int row = -1;
        float ly = (float)y - s->popup_list_y;
        if (ly >= 0.0f) row = (int)floorf(ly / 30.0f);
        if (row >= 0 && row < s->nrecent && row != s->popup_sel) s->popup_sel = row;
    }
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)ui; (void)x; (void)y; (void)button;
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    App *s = (App *)ui->user;
    if (!s || s->job) return;
    fp_layout(s, ui);
    if (s->popup != FP_POPUP_NONE) return;
    for (int pi = 0; pi < FP_PANE_COUNT; pi++) {
        FpPane *p = &s->panes[pi];
        if (!((float)x >= p->rect.x && (float)x < p->rect.x + p->rect.w &&
              (float)y >= p->rect.y && (float)y < p->rect.y + p->rect.h)) continue;
        int rows = p->rows_visible > 0 ? p->rows_visible : 1;
        int maxscroll = p->nview > rows ? p->nview - rows : 0;
        p->scroll += delta > 0 ? -3 : 3;
        if (p->scroll < 0) p->scroll = 0;
        if (p->scroll > maxscroll) p->scroll = maxscroll;
        pui_mark_dirty(ui);
        return;
    }
}

static void cb_resize(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return;
    fp_layout(s, ui);
    for (int pi = 0; pi < FP_PANE_COUNT; pi++) pane_ensure_scroll(&s->panes[pi]);
    fp_update_status_right(s, ui);
}

static void cb_tick(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s || !s->job) return;
    char err[512] = "";
    int steps = 0, rc = 1;
    while ((rc = fo_job_step(s->job, 256u * 1024u, err, sizeof(err))) == 1 && ++steps < 16) { }
    if (rc < 0) {
        char label[32];
        snprintf(label, sizeof(label), "%s", s->job_label);
        fo_job_free(s->job);
        s->job = NULL;
        fp_show_error(ui, "File operation failed", err);
        pane_refresh(s, ui, 0, NULL);
        pane_refresh(s, ui, 1, NULL);
        pui_mark_dirty(ui);
        (void)label;
        return;
    }
    if (rc == 0) {
        char label[32];
        int op_i = 0, op_n = 0, fdone = 0, ftotal = 0;
        uint64_t bd = 0, bt = 0;
        snprintf(label, sizeof(label), "%s", s->job_label);
        fo_job_progress(s->job, &op_i, &op_n, &fdone, &ftotal, &bd, &bt, NULL);
        fo_job_free(s->job);
        s->job = NULL;
        int dest = s->job_dest_pane;
        pane_refresh(s, ui, 0, NULL);
        pane_refresh(s, ui, 1, NULL);
        if (!strcmp(label, "Deleting"))
            fp_set_status(ui, 4.0, "Deleted %d item%s", op_n, op_n == 1 ? "" : "s");
        else
            fp_set_status(ui, 4.0, "%s complete: %d file%s", label, ftotal, ftotal == 1 ? "" : "s");
        (void)dest;
        pui_mark_dirty(ui);
        return;
    }
    fp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static int cb_close(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (s && s->job) {
        fp_set_status(ui, 2.5, "Wait for the file operation to finish before closing");
        return 1;
    }
    return 0;
}

static void cb_button(PuiApp *ui, int id)
{
    App *s = (App *)ui->user;
    if (!s || s->job) return;
    if (id == FP_BTN_NEW_FOLDER) do_new_folder(s, ui);
    else if (id == FP_BTN_NEW_FILE) do_new_file(s, ui);
    else if (id == FP_BTN_DELETE) do_delete(s, ui);
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

static void print_help(void)
{
    printf(
"filepretty - a small dual-pane file manager with preview and queued file jobs\n"
"\n"
"Usage:\n"
"  filepretty [options] [left-folder [right-folder]]\n"
"\n"
"Options:\n"
"  --left DIR            Start the left pane in DIR (default: current directory)\n"
"  --right DIR           Start the right pane in DIR (default: home directory)\n"
"  --select NAME         Select NAME in the left pane at startup (for demos/tests)\n"
"  --theme light|dark    Start in the given theme (default: light)\n"
"  --width N             Window width (default: 1280)\n"
"  --height N            Window height (default: 840)\n"
"  --render OUT.png      Render the file manager offscreen to a PNG and exit\n"
"  --version             Print the version\n"
"  --help                Show this help\n"
"\n"
"Keys:\n"
"  Tab                   Switch active pane\n"
"  Arrows/PgUp/PgDn/Home/End   Move through the folder\n"
"  Enter                 Open the selected folder (or double-click it)\n"
"  Backspace             Go to the parent folder\n"
"  Space                 Mark/unmark the current item and move down\n"
"  Ctrl+A                Mark all visible items\n"
"  Ctrl+F                Filter the active folder by name substring\n"
"  Ctrl+L or /           Go to a folder (type a path; ~ is home)\n"
"  Ctrl+H or Recent      Recent locations popup\n"
"  Alt+Left / Alt+Right  Back / forward in the active pane's location history\n"
"  Ctrl+R                Refresh the active folder\n"
"  F5 / F6               Copy / move selected (or marked) items to the other pane\n"
"  F4                    Rename the selected item\n"
"  F7 / Shift+F7         New folder / new empty file\n"
"  F8                    Change permissions (octal prompt with confirmation)\n"
"  Delete                Delete selected (or marked) items after confirmation\n"
"  Ctrl+Q or window close  Quit (blocked while a file job is running)\n"
"  F2 / Ctrl+T           Toggle the light/dark theme\n"
"\n"
"Copy, move and delete run as chunked background jobs with a progress panel;\n"
"the panes refresh when the job completes. Image previews use stb_image;\n"
"text previews show the first 128 KB of text files. Symlinks are listed but\n"
"copy/move of symlinks is refused to avoid cycles.\n"
);
}

static int resolve_initial_dir(const char *input, char *out, size_t cap, int *ok)
{
    char err[512] = "";
    if (resolve_dir(input, out, cap, err, sizeof(err)) != 0) {
        fprintf(stderr, "filepretty: %s\n", err);
        *ok = 0;
        return -1;
    }
    *ok = 1;
    return 0;
}

int main(int argc, char **argv)
{
    int dark = 0;
    int width = 1280, height = 840;
    const char *render = NULL;
    const char *opt_left = NULL, *opt_right = NULL;
    const char *select_left = NULL;
    const char *pos[2] = { NULL, NULL };
    int npos = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("filepretty 1.0\n"); return 0; }
        if (!strcmp(a, "--theme") && i + 1 < argc) {
            const char *v = argv[++i];
            if (!strcmp(v, "dark")) dark = 1;
            else if (!strcmp(v, "light")) dark = 0;
            else { fprintf(stderr, "filepretty: --theme expects light or dark\n"); return 2; }
        } else if (!strcmp(a, "--left") && i + 1 < argc) {
            opt_left = argv[++i];
        } else if (!strcmp(a, "--right") && i + 1 < argc) {
            opt_right = argv[++i];
        } else if (!strcmp(a, "--select") && i + 1 < argc) {
            select_left = argv[++i];
        } else if (!strcmp(a, "--width") && i + 1 < argc) {
            long long v = 0;
            if (pc_parse_i64(argv[++i], &v) != 0 || v < 940 || v > 8192) {
                fprintf(stderr, "filepretty: invalid --width\n"); return 2;
            }
            width = (int)v;
        } else if (!strcmp(a, "--height") && i + 1 < argc) {
            long long v = 0;
            if (pc_parse_i64(argv[++i], &v) != 0 || v < 620 || v > 8192) {
                fprintf(stderr, "filepretty: invalid --height\n"); return 2;
            }
            height = (int)v;
        } else if (!strcmp(a, "--render") && i + 1 < argc) {
            render = argv[++i];
        } else if (!strcmp(a, "--")) {
            while (i + 1 < argc && npos < 2) pos[npos++] = argv[++i];
            if (i + 1 < argc) { fprintf(stderr, "filepretty: too many folders\n"); return 2; }
        } else if (a[0] == '-' && a[1]) {
            fprintf(stderr, "filepretty: unknown option %s\n", a);
            return 2;
        } else {
            if (npos >= 2) { fprintf(stderr, "filepretty: too many folders\n"); return 2; }
            pos[npos++] = a;
        }
    }
    const char *left_in = opt_left ? opt_left : (npos > 0 ? pos[0] : NULL);
    const char *right_in = opt_right ? opt_right : (npos > 1 ? pos[1] : NULL);
    char left_path[FP_PATH_MAX], right_path[FP_PATH_MAX];
    char cwd[FP_PATH_MAX];
    if (!left_in) {
        if (!getcwd(cwd, sizeof(cwd))) snprintf(cwd, sizeof(cwd), ".");
        left_in = cwd;
    }
    if (!right_in) right_in = pc_home_dir();
    int ok = 0;
    if (resolve_initial_dir(left_in, left_path, sizeof(left_path), &ok) != 0) return 2;
    if (resolve_initial_dir(right_in, right_path, sizeof(right_path), &ok) != 0) return 2;

    if (font_init(NULL) != 0) {
        fprintf(stderr, "filepretty: could not load fonts (looked in Ubuntu/DejaVu and Windows system font folders)\n");
        return 1;
    }
    App *s = (App *)calloc(1, sizeof(App));
    if (!s) { font_shutdown(); return 1; }
    s->active = 0;
    s->pend_kind = FP_PEND_NONE;
    s->popup = FP_POPUP_NONE;

    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "filepretty";
    spec.brand_glyph = "fi";
    spec.width = width;
    spec.height = height;
    spec.min_width = 940;
    spec.min_height = 620;
    spec.dark = dark;
    spec.tick_ms = 33;
    spec.user = s;
    spec.on_draw = cb_draw;
    spec.on_key = cb_key;
    spec.on_click = cb_click;
    spec.on_release = cb_release;
    spec.on_move = cb_move;
    spec.on_wheel = cb_wheel;
    spec.on_resize = cb_resize;
    spec.on_tick = cb_tick;
    spec.on_close = cb_close;
    spec.on_button = cb_button;

    PuiApp ui;
    if (pui_app_init(&ui, &spec) != 0) {
        fprintf(stderr, "filepretty: could not initialize UI\n");
        free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, FP_BTN_NEW_FOLDER, "New folder", "F7", PUI_BTN_NORMAL);
    pui_add_button(&ui, FP_BTN_NEW_FILE, "New file", "Shift+F7", PUI_BTN_NORMAL);
    pui_add_button(&ui, FP_BTN_DELETE, "Delete", "Del", PUI_BTN_NORMAL);

    char err[512] = "";
    if (pane_navigate(s, &ui, 0, left_path, 0) != 0) {
        fprintf(stderr, "filepretty: cannot read folder %s\n", left_path);
        pui_app_shutdown(&ui);
        free(s);
        font_shutdown();
        return 1;
    }
    (void)err;
    if (pane_navigate(s, &ui, 1, right_path, 0) != 0) {
        fp_show_error(&ui, "Cannot open folder", right_path);
    }
    /* Make the left pane most recent, then show it as active. */
    recent_add(s, s->panes[0].path);
    recent_add(s, s->panes[1].path);
    s->active = 0;
    if (select_left) {
        FpPane *p = &s->panes[0];
        for (int j = 0; j < p->nview; j++) {
            if (!strcmp(p->list.items[p->view[j]].name, select_left)) {
                p->sel = j;
                pane_ensure_scroll(p);
                break;
            }
        }
    }
    update_preview(s, &ui);
    fp_update_labels(s, &ui);
    fp_update_status_right(s, &ui);
    fp_set_status(&ui, 5.0, "Tab switches panes \xC2\xB7 F5 copies \xC2\xB7 F6 moves \xC2\xB7 Ctrl+H recent locations");
    pui_mark_dirty(&ui);

    int rc;
    if (render) {
        rc = pui_render_png(&ui, render) == 0 ? 0 : 1;
    } else {
        rc = pui_run(&ui);
    }

    pui_app_shutdown(&ui);
    preview_free(&s->preview);
    for (int i = 0; i < FP_PANE_COUNT; i++) {
        fl_free(&s->panes[i].list);
        free(s->panes[i].view);
        free(s->panes[i].marks);
    }
    pl_free(&s->pend_paths);
    fo_job_free(s->job);
    free(s);
    font_shutdown();
    return rc;
}
