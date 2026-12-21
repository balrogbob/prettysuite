/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - logpretty: state, layout, tail/follow polling, filters, copy and
 * CLI. Drawing is in draw.c. */
#define _GNU_SOURCE
#include "app.h"
#include "pc.h"
#include "x11.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define XK_BackSpace 0xFF08u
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
#define XK_Delete    0xFFFFu
#define XK_Tab       0xFF09u
#define XK_KP_Enter  0xFF8Du

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static void cb_tick(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);
static void open_log_cb(PuiApp *ui, char **paths, int count);

static void do_open(LogApp *s, PuiApp *ui);
static void do_reload(LogApp *s, PuiApp *ui);
static void toggle_follow(LogApp *s, PuiApp *ui);
static void follow_tick(LogApp *s, PuiApp *ui);
static void do_copy(LogApp *s, PuiApp *ui);
static void jump_to_bottom(LogApp *s, PuiApp *ui);

void log_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void log_show_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title ? title : "Error", msg ? msg : "Unknown error", "OK", 0, NULL);
}

static void resolve_log_path(const char *in, char *out, size_t cap)
{
    char tmp[LOG_APP_PATH_MAX * 2];
    if (!in) in = "";
    if (in[0] == '~' && (in[1] == '/' || in[1] == '\\' || in[1] == '\0')) {
        const char *home = getenv("HOME");
        if (!home || !home[0]) home = getenv("USERPROFILE");
        if (home && home[0]) {
            const char *rest = in + 1;
            while (*rest == '/' || *rest == '\\') rest++;
            snprintf(tmp, sizeof(tmp), "%s/%s", home, rest);
        } else {
            snprintf(tmp, sizeof(tmp), "%s", in);
        }
    } else {
        snprintf(tmp, sizeof(tmp), "%s", in);
    }
    if (pc_path_abs(tmp, out, cap) != 0) snprintf(out, cap, "%.*s", (int)(cap - 1), tmp);
    pc_path_slashes(out);
}

static size_t u8_prev(const char *s, size_t pos)
{
    if (!s || pos == 0) return 0;
    pos--;
    while (pos > 0 && ((unsigned char)s[pos] & 0xC0u) == 0x80u) pos--;
    return pos;
}

static size_t u8_next(const char *s, size_t len, size_t pos)
{
    if (!s || pos >= len) return len;
    int adv = 1;
    pc_utf8_decode(s + pos, len - pos, &adv);
    if (adv < 1) adv = 1;
    if (pos + (size_t)adv > len) return len;
    return pos + (size_t)adv;
}

static void query_insert_cp(LogApp *s, uint32_t cp)
{
    char enc[4];
    int n = pc_utf8_encode(cp, enc);
    if (n <= 0) return;
    size_t len = strlen(s->query);
    if (len + (size_t)n >= LOG_APP_QUERY_MAX) return;
    if (s->qcursor > len) s->qcursor = len;
    memmove(s->query + s->qcursor + (size_t)n, s->query + s->qcursor, len - s->qcursor + 1u);
    memcpy(s->query + s->qcursor, enc, (size_t)n);
    s->qcursor += (size_t)n;
}

static void query_backspace(LogApp *s)
{
    if (s->qcursor == 0) return;
    size_t prev = u8_prev(s->query, s->qcursor);
    size_t n = s->qcursor - prev;
    memmove(s->query + prev, s->query + s->qcursor, strlen(s->query) - s->qcursor + 1u);
    s->qcursor = prev;
    (void)n;
}

static void query_delete(LogApp *s)
{
    size_t len = strlen(s->query);
    if (s->qcursor >= len) return;
    size_t next = u8_next(s->query, len, s->qcursor);
    memmove(s->query + s->qcursor, s->query + next, len - next + 1u);
}

void log_app_layout(LogApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    LogLayout *L = &s->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    L->card = (PuiRect){ cx, cy, cw, ch };

    struct { PuiRect *r; float w; } chips[] = {
        { &L->r_all, 44.0f }, { &L->r_err, 46.0f }, { &L->r_warn, 54.0f },
        { &L->r_info, 48.0f }, { &L->r_debug, 56.0f }, { &L->r_bottom, 64.0f }
    };
    float x = cx + 12.0f;
    for (size_t i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) {
        *chips[i].r = (PuiRect){ x, cy + 10.0f, chips[i].w, 28.0f };
        x += chips[i].w + 5.0f;
    }
    L->gap = 5.0f;
    L->r_clear_filter = (PuiRect){ cx + cw - 12.0f - 54.0f, cy + 46.0f, 54.0f, 32.0f };
    float qw = L->r_clear_filter.x - 8.0f - (cx + 12.0f);
    if (qw < 120.0f) qw = 120.0f;
    L->query_rect = (PuiRect){ cx + 12.0f, cy + 46.0f, qw, 32.0f };

    float top = cy + 88.0f;
    float bottom = cy + ch - 14.0f;
    float ph = bottom - top;
    if (ph < 140.0f) ph = 140.0f;
    float iw = cw >= 1120.0f ? 300.0f : 250.0f;
    float lw = cw - 24.0f - iw - 10.0f;
    if (lw < 320.0f) {
        lw = 320.0f;
        iw = cw - 24.0f - lw - 10.0f;
        if (iw < 180.0f) iw = 180.0f;
    }
    L->list_panel = (PuiRect){ cx + 12.0f, top, lw, ph };
    L->insp_panel = (PuiRect){ L->list_panel.x + lw + 10.0f, top, iw, ph };
    L->header_rect = (PuiRect){ L->list_panel.x + 10.0f, L->list_panel.y + 10.0f,
                                L->list_panel.w - 20.0f, 26.0f };
    float body_y = L->list_panel.y + 42.0f;
    float body_h = L->list_panel.h - 42.0f - 8.0f;
    if (body_h < 22.0f) body_h = 22.0f;
    L->list_body = (PuiRect){ L->list_panel.x + 8.0f, body_y,
                              L->list_panel.w - 24.0f, body_h };
    L->vscroll_track = (PuiRect){ L->list_panel.x + L->list_panel.w - 14.0f, body_y,
                                  8.0f, body_h };
    L->row_h = 22.0f;
    L->gutter_w = 46.0f;
    L->bar_w = 3.0f;
    L->text_off = 58.0f;
    int vis = (int)(body_h / L->row_h);
    if (vis < 1) vis = 1;
    L->visible_rows = vis;
    int maxs = s->nview > vis ? s->nview - vis : 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->nview <= 0) s->sel = -1;
    else if (s->sel >= s->nview) s->sel = s->nview - 1;
    if (s->nview > vis) {
        float th = L->vscroll_track.h * (float)vis / (float)s->nview;
        if (th < 26.0f) th = 26.0f;
        if (th > L->vscroll_track.h) th = L->vscroll_track.h;
        float frac = maxs > 0 ? (float)s->scroll_row / (float)maxs : 0.0f;
        L->vscroll_thumb = (PuiRect){ L->vscroll_track.x,
                                      L->vscroll_track.y + (L->vscroll_track.h - th) * frac,
                                      6.0f, th };
    } else {
        L->vscroll_thumb = (PuiRect){ 0, 0, 0, 0 };
    }
}

void log_app_ensure_visible(LogApp *s)
{
    if (!s) return;
    if (s->nview <= 0) { s->sel = -1; s->scroll_row = 0; return; }
    if (s->sel < 0) s->sel = 0;
    if (s->sel >= s->nview) s->sel = s->nview - 1;
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    if (s->sel < s->scroll_row) s->scroll_row = s->sel;
    if (s->sel >= s->scroll_row + vis) s->scroll_row = s->sel - vis + 1;
    int maxs = s->nview > vis ? s->nview - vis : 0;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
}

void log_app_rebuild_view(LogApp *s, PuiApp *ui)
{
    if (!s) return;
    if (s->store.n > s->view_cap) {
        int ncap = s->view_cap ? s->view_cap : 512;
        while (ncap < s->store.n) ncap *= 2;
        int *nv = (int *)realloc(s->view, sizeof(int) * (size_t)ncap);
        if (!nv) { s->nview = 0; return; }
        s->view = nv;
        s->view_cap = ncap;
    }
    s->nview = 0;
    int ce = 0, cw = 0, ci = 0, cd = 0;
    for (int i = 0; i < s->store.n; i++) {
        const char *line = s->store.lines[i];
        switch (log_line_severity(line)) {
        case LOG_CLASS_ERROR: ce++; break;
        case LOG_CLASS_WARN: cw++; break;
        case LOG_CLASS_DEBUG: cd++; break;
        default: ci++; break;
        }
        if (log_line_matches(line, s->mask, s->query)) s->view[s->nview++] = i;
    }
    s->cnt_err = ce;
    s->cnt_warn = cw;
    s->cnt_info = ci;
    s->cnt_debug = cd;
    log_app_layout(s, ui);
    if (s->nview == 0) {
        s->sel = -1;
        s->scroll_row = 0;
        return;
    }
    if (s->auto_scroll) {
        s->sel = s->nview - 1;
        int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
        int maxs = s->nview > vis ? s->nview - vis : 0;
        s->scroll_row = maxs;
    } else {
        if (s->sel < 0 || s->sel >= s->nview) s->sel = 0;
        log_app_ensure_visible(s);
    }
}

void log_app_update_labels(LogApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    char name[300];
    if (s->loaded) {
        const char *b = pc_basename(s->path);
        snprintf(name, sizeof(name), "%.250s", (b && b[0]) ? b : s->path);
    } else {
        snprintf(name, sizeof(name), "no log");
    }
    pui_set_chip(ui, "%s", name);
    pui_set_title(ui, "logpretty \xE2\x80\x94 %s", name);
}

void log_app_update_status_right(LogApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    if (!s->loaded) {
        pui_set_status_right(ui, "no file");
        return;
    }
    if (s->follow && s->follow_err[0]) {
        pui_set_status_right(ui, "read error \xC2\xB7 %d lines", s->store.n);
        return;
    }
    pui_set_status_right(ui, "%d lines \xC2\xB7 %d shown \xC2\xB7 %d err",
                         s->store.n, s->nview, s->cnt_err);
}

static void jump_to_bottom(LogApp *s, PuiApp *ui)
{
    s->auto_scroll = 1;
    if (s->nview > 0) {
        log_app_layout(s, ui);
        s->sel = s->nview - 1;
        log_app_ensure_visible(s);
    }
    pui_mark_dirty(ui);
}

void log_app_load_path(LogApp *s, PuiApp *ui, const char *path, int show_modal)
{
    if (!s || !path || !path[0]) return;
    char full[LOG_APP_PATH_MAX], err[400] = "";
    resolve_log_path(path, full, sizeof(full));
    LogStore tmp;
    log_store_init(&tmp, s->tail_lines, s->load_all);
    if (log_store_load(&tmp, full, err, sizeof(err)) != 0) {
        log_store_free(&tmp);
        if (show_modal && ui)
            log_show_error(ui, "Cannot open log", err[0] ? err : "The log file could not be read.");
        else if (ui)
            log_status(ui, 3.0, "Cannot open log: %.140s", err);
        return;
    }
    int was_paused = s->loaded && !s->follow;
    log_store_free(&s->store);
    s->store = tmp;
    memset(&tmp, 0, sizeof(tmp));
    snprintf(s->path, sizeof(s->path), "%s", full);
    s->loaded = 1;
    s->follow = 1;
    s->auto_scroll = 1;
    s->follow_err[0] = '\0';
    if (was_paused) s->follow = 0;
    if (ui) {
        pui_set_button_label(ui, LOG_BTN_FOLLOW, s->follow ? "Pause" : "Resume");
        log_app_rebuild_view(s, ui);
        log_app_update_labels(s, ui);
        log_app_update_status_right(s, ui);
        log_status(ui, 3.0, "Opened %.60s \xC2\xB7 %d lines%s", pc_basename(full), s->store.n,
                   s->follow ? "" : " \xC2\xB7 paused");
        pui_mark_dirty(ui);
    }
}

static void follow_tick(LogApp *s, PuiApp *ui)
{
    if (!s || !s->loaded || !s->follow) return;
    int changed = 0, rotated = 0;
    char err[300] = "";
    int rc = log_store_follow(&s->store, s->path, &changed, &rotated, err, sizeof(err));
    if (rc != 0) {
        if (strcmp(s->follow_err, err) != 0) {
            snprintf(s->follow_err, sizeof(s->follow_err), "%.180s", err);
            log_status(ui, 3.0, "Follow error: %.130s", err);
            log_app_update_status_right(s, ui);
            pui_mark_dirty(ui);
        }
        return;
    }
    if (s->follow_err[0]) {
        s->follow_err[0] = '\0';
        log_status(ui, 2.5, "Log file readable again");
        pui_mark_dirty(ui);
    }
    if (!changed && !rotated) return;
    log_app_rebuild_view(s, ui);
    log_app_update_status_right(s, ui);
    if (rotated) log_status(ui, 2.5, "Log rotated \xC2\xB7 %d lines loaded", s->store.n);
    pui_mark_dirty(ui);
}

static void toggle_follow(LogApp *s, PuiApp *ui)
{
    if (!s->loaded) {
        log_status(ui, 2.2, "No log file open");
        return;
    }
    s->follow = !s->follow;
    if (s->follow) {
        s->follow_err[0] = '\0';
        s->auto_scroll = 1;
        pui_set_button_label(ui, LOG_BTN_FOLLOW, "Pause");
        follow_tick(s, ui);
        jump_to_bottom(s, ui);
        if (!s->follow_err[0]) log_status(ui, 2.2, "Following");
    } else {
        pui_set_button_label(ui, LOG_BTN_FOLLOW, "Resume");
        log_status(ui, 2.2, "Paused");
    }
    log_app_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void do_open(LogApp *s, PuiApp *ui)
{
    char dir[LOG_APP_PATH_MAX];
    if (s->loaded) pc_dirname(s->path, dir, sizeof(dir));
    else snprintf(dir, sizeof(dir), ".");
    if (!dir[0]) snprintf(dir, sizeof(dir), ".");
    pui_picker_open(ui, "Open log file", dir, PUI_PICK_OPEN, "", open_log_cb);
}

static void do_reload(LogApp *s, PuiApp *ui)
{
    if (!s->loaded) {
        log_status(ui, 2.2, "No log file open");
        return;
    }
    char p[LOG_APP_PATH_MAX];
    snprintf(p, sizeof(p), "%s", s->path);
    log_app_load_path(s, ui, p, 1);
}

static void do_copy(LogApp *s, PuiApp *ui)
{
    if (s->nview <= 0 || s->sel < 0 || s->sel >= s->nview) {
        log_status(ui, 2.0, "No line selected");
        return;
    }
    int ri = s->view[s->sel];
    if (ri < 0 || ri >= s->store.n) return;
    const char *line = s->store.lines[ri];
    if (x11_clipboard_set(line, strlen(line)) == 0)
        log_status(ui, 2.2, "Copied line %d", ri + 1);
    else
        log_status(ui, 2.5, "Clipboard unavailable");
}

static void open_log_cb(PuiApp *ui, char **paths, int count)
{
    LogApp *s = (LogApp *)ui->user;
    if (!s || count <= 0 || !paths || !paths[0]) return;
    log_app_load_path(s, ui, paths[0], 1);
}

static void apply_scroll_y(LogApp *s, PuiApp *ui, int y)
{
    LogLayout *L = &s->L;
    int vis = L->visible_rows > 0 ? L->visible_rows : 1;
    int maxs = s->nview > vis ? s->nview - vis : 0;
    float travel = L->vscroll_track.h - L->vscroll_thumb.h;
    if (travel < 1.0f || maxs <= 0) {
        s->scroll_row = 0;
        s->auto_scroll = 1;
        pui_mark_dirty(ui);
        return;
    }
    float pos = (float)y - L->vscroll_track.y - (float)s->vscroll_grab;
    if (pos < 0.0f) pos = 0.0f;
    if (pos > travel) pos = travel;
    s->scroll_row = (int)(pos / travel * (float)maxs + 0.5f);
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    if (s->scroll_row >= maxs && s->nview > 0) {
        s->auto_scroll = 1;
        s->sel = s->nview - 1;
    } else {
        s->auto_scroll = 0;
        if (s->nview > 0) {
            int vis = L->visible_rows > 0 ? L->visible_rows : 1;
            if (s->sel < s->scroll_row) s->sel = s->scroll_row;
            if (s->sel >= s->scroll_row + vis) s->sel = s->scroll_row + vis - 1;
            if (s->sel >= s->nview) s->sel = s->nview - 1;
        }
    }
    pui_mark_dirty(ui);
}

static void cb_draw(PuiApp *ui)
{
    LogApp *s = (LogApp *)ui->user;
    if (s) log_app_draw(s, ui);
}

static void cb_button(PuiApp *ui, int id)
{
    LogApp *s = (LogApp *)ui->user;
    if (!s) return;
    if (id == LOG_BTN_OPEN) do_open(s, ui);
    else if (id == LOG_BTN_RELOAD) do_reload(s, ui);
    else if (id == LOG_BTN_FOLLOW) toggle_follow(s, ui);
}

static void cb_tick(PuiApp *ui)
{
    LogApp *s = (LogApp *)ui->user;
    if (s) follow_tick(s, ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    LogApp *s = (LogApp *)ui->user;
    if (!s) return;
    log_app_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (k == 'o') { s->query_focus = 0; do_open(s, ui); return; }
        if (k == 'r') { do_reload(s, ui); return; }
        if (k == 'p') { toggle_follow(s, ui); return; }
        if (k == 'f') { s->query_focus = 1; s->qcursor = strlen(s->query); pui_mark_dirty(ui); return; }
        if (k == 'c') { do_copy(s, ui); return; }
        if (k == 'q') { pui_close(ui); return; }
    }
    if (keysym == XK_Escape) {
        if (s->query_focus) {
            int had = s->query[0] != '\0';
            s->query_focus = 0;
            if (had) {
                s->query[0] = '\0';
                s->qcursor = 0;
                log_app_rebuild_view(s, ui);
                log_app_update_status_right(s, ui);
            }
            pui_mark_dirty(ui);
            return;
        }
        if (s->query[0]) {
            s->query[0] = '\0';
            s->qcursor = 0;
            log_app_rebuild_view(s, ui);
            log_app_update_status_right(s, ui);
            pui_mark_dirty(ui);
        }
        return;
    }

    if (s->query_focus) {
        if (keysym == XK_Return || keysym == XK_KP_Enter) {
            s->query_focus = 0;
            pui_mark_dirty(ui);
            return;
        }
        size_t qlen = strlen(s->query);
        if (s->qcursor > qlen) s->qcursor = qlen;
        if (keysym == XK_Left) { s->qcursor = u8_prev(s->query, s->qcursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Right) { s->qcursor = u8_next(s->query, qlen, s->qcursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Home) { s->qcursor = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_End) { s->qcursor = qlen; pui_mark_dirty(ui); return; }
        if (keysym == XK_BackSpace) {
            if (s->qcursor > 0) {
                query_backspace(s);
                log_app_rebuild_view(s, ui);
                log_app_update_status_right(s, ui);
                pui_mark_dirty(ui);
            }
            return;
        }
        if (keysym == XK_Delete) {
            if (s->qcursor < qlen) {
                query_delete(s);
                log_app_rebuild_view(s, ui);
                log_app_update_status_right(s, ui);
                pui_mark_dirty(ui);
            }
            return;
        }
        if (keysym == XK_Up || keysym == XK_Down || keysym == XK_PageUp ||
            keysym == XK_PageDown) {
            s->query_focus = 0;
        } else if (keysym == XK_Tab) {
            return;
        } else {
            if (ctrl) return;
            uint32_t cp = 0;
            if (keysym >= 0x20u && keysym <= 0x7Eu) cp = keysym;
            else if (keysym >= 0xA0u && keysym <= 0xFFu) cp = keysym;
            else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
            if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) {
                query_insert_cp(s, cp);
                log_app_rebuild_view(s, ui);
                log_app_update_status_right(s, ui);
                pui_mark_dirty(ui);
            }
            return;
        }
    }

    if (keysym == '/' && !ctrl) {
        s->query_focus = 1;
        s->qcursor = strlen(s->query);
        pui_mark_dirty(ui);
        return;
    }
    if (s->nview <= 0) return;
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    int old = s->sel;
    if (keysym == XK_Up) {
        if (s->sel < 0) s->sel = 0;
        else if (s->sel > 0) s->sel--;
        s->auto_scroll = 0;
    } else if (keysym == XK_Down) {
        if (s->sel < 0) s->sel = 0;
        else if (s->sel < s->nview - 1) s->sel++;
        s->auto_scroll = 0;
    } else if (keysym == XK_PageUp) {
        int page = vis > 1 ? vis - 1 : 1;
        s->sel -= page;
        if (s->sel < 0) s->sel = 0;
        s->auto_scroll = 0;
    } else if (keysym == XK_PageDown) {
        int page = vis > 1 ? vis - 1 : 1;
        s->sel += page;
        if (s->sel >= s->nview) s->sel = s->nview - 1;
        s->auto_scroll = 0;
    } else if (keysym == XK_Home) {
        s->sel = 0;
        s->auto_scroll = 0;
    } else if (keysym == XK_End) {
        s->sel = s->nview - 1;
        s->auto_scroll = 1;
    } else {
        return;
    }
    (void)old;
    log_app_ensure_visible(s);
    pui_mark_dirty(ui);
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    LogApp *s = (LogApp *)ui->user;
    if (!s || button != 1) return;
    if (pui_modal_active(ui)) return;
    log_app_layout(s, ui);
    LogLayout *L = &s->L;
    if ((float)x < L->card.x || (float)x >= L->card.x + L->card.w ||
        (float)y < L->card.y || (float)y >= L->card.y + L->card.h) return;

    struct { PuiRect r; int kind; int bit; } hits[] = {
        { L->r_all, 1, 0 }, { L->r_err, 2, LOG_MASK_ERROR }, { L->r_warn, 2, LOG_MASK_WARN },
        { L->r_info, 2, LOG_MASK_INFO }, { L->r_debug, 2, LOG_MASK_DEBUG }, { L->r_bottom, 3, 0 }
    };
    for (size_t i = 0; i < sizeof(hits) / sizeof(hits[0]); i++) {
        PuiRect r = hits[i].r;
        if ((float)x >= r.x && (float)x < r.x + r.w && (float)y >= r.y && (float)y < r.y + r.h) {
            s->query_focus = 0;
            if (hits[i].kind == 1) {
                s->mask = LOG_MASK_ALL;
            } else if (hits[i].kind == 2) {
                s->mask ^= (unsigned)hits[i].bit;
            } else {
                jump_to_bottom(s, ui);
                log_status(ui, 2.0, "Jumped to tail");
                return;
            }
            log_app_rebuild_view(s, ui);
            log_app_update_status_right(s, ui);
            pui_mark_dirty(ui);
            return;
        }
    }
    if ((float)x >= L->query_rect.x && (float)x < L->query_rect.x + L->query_rect.w &&
        (float)y >= L->query_rect.y && (float)y < L->query_rect.y + L->query_rect.h) {
        s->query_focus = 1;
        s->qcursor = strlen(s->query);
        s->drag_mode = LOG_DRAG_NONE;
        pui_mark_dirty(ui);
        return;
    }
    if ((float)x >= L->r_clear_filter.x && (float)x < L->r_clear_filter.x + L->r_clear_filter.w &&
        (float)y >= L->r_clear_filter.y && (float)y < L->r_clear_filter.y + L->r_clear_filter.h) {
        s->query_focus = 0;
        if (s->query[0]) {
            s->query[0] = '\0';
            s->qcursor = 0;
            log_app_rebuild_view(s, ui);
            log_app_update_status_right(s, ui);
            pui_mark_dirty(ui);
        }
        return;
    }
    s->query_focus = 0;

    if ((float)x < L->list_panel.x || (float)x >= L->list_panel.x + L->list_panel.w ||
        (float)y < L->list_panel.y || (float)y >= L->list_panel.y + L->list_panel.h) return;

    if ((float)x >= L->vscroll_track.x - 2.0f && (float)x <= L->vscroll_track.x + 10.0f &&
        (float)y >= L->vscroll_track.y && (float)y < L->vscroll_track.y + L->vscroll_track.h) {
        if (L->vscroll_thumb.h > 0.0f) {
            s->drag_mode = LOG_DRAG_VSCROLL;
            if ((float)y >= L->vscroll_thumb.y &&
                (float)y < L->vscroll_thumb.y + L->vscroll_thumb.h)
                s->vscroll_grab = (double)((float)y - L->vscroll_thumb.y);
            else
                s->vscroll_grab = (double)(L->vscroll_thumb.h * 0.5f);
            apply_scroll_y(s, ui, y);
        }
        return;
    }
    if ((float)x >= L->list_body.x && (float)x < L->list_body.x + L->list_body.w &&
        (float)y >= L->list_body.y && (float)y < L->list_body.y + L->list_body.h) {
        int row = (int)(((float)y - L->list_body.y) / L->row_h);
        int vi = s->scroll_row + row;
        if (row >= 0 && row < L->visible_rows && vi >= 0 && vi < s->nview) {
            s->sel = vi;
            s->auto_scroll = 0;
            pui_mark_dirty(ui);
        }
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    LogApp *s = (LogApp *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    if (s->drag_mode == LOG_DRAG_VSCROLL) {
        log_app_layout(s, ui);
        apply_scroll_y(s, ui, y);
    }
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    LogApp *s = (LogApp *)ui->user;
    if (!s) return;
    if (s->drag_mode != LOG_DRAG_NONE) {
        s->drag_mode = LOG_DRAG_NONE;
        pui_mark_dirty(ui);
    }
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    LogApp *s = (LogApp *)ui->user;
    if (!s || pui_modal_active(ui)) return;
    log_app_layout(s, ui);
    LogLayout *L = &s->L;
    if ((float)x < L->list_panel.x || (float)x >= L->list_panel.x + L->list_panel.w ||
        (float)y < L->list_panel.y || (float)y >= L->list_panel.y + L->list_panel.h) return;
    if (s->nview <= 0) return;
    int vis = L->visible_rows > 0 ? L->visible_rows : 1;
    int maxs = s->nview > vis ? s->nview - vis : 0;
    if (delta > 0) {
        s->auto_scroll = 0;
        s->scroll_row -= 3;
        if (s->scroll_row < 0) s->scroll_row = 0;
        if (s->nview > 0) {
            if (s->sel < s->scroll_row) s->sel = s->scroll_row;
            if (s->sel >= s->scroll_row + vis) s->sel = s->scroll_row + vis - 1;
            if (s->sel >= s->nview) s->sel = s->nview - 1;
        }
    } else {
        s->scroll_row += 3;
        if (s->scroll_row > maxs) s->scroll_row = maxs;
        if (s->scroll_row >= maxs) {
            s->auto_scroll = 1;
            s->sel = s->nview - 1;
        } else {
            s->auto_scroll = 0;
            if (s->nview > 0) {
                if (s->sel < s->scroll_row) s->sel = s->scroll_row;
                if (s->sel >= s->scroll_row + vis) s->sel = s->scroll_row + vis - 1;
                if (s->sel >= s->nview) s->sel = s->nview - 1;
            }
        }
    }
    pui_mark_dirty(ui);
}

static void cb_resize(PuiApp *ui)
{
    LogApp *s = (LogApp *)ui->user;
    if (!s) return;
    log_app_layout(s, ui);
    if (s->auto_scroll && s->nview > 0) {
        s->sel = s->nview - 1;
        log_app_ensure_visible(s);
    }
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* CLI / main                                                          */
/* ------------------------------------------------------------------ */

static void app_free(LogApp *s)
{
    if (!s) return;
    log_store_free(&s->store);
    free(s->view);
    s->view = NULL;
}

static void print_help(void)
{
    printf(
"logpretty - tail, follow and filter log files\n"
"\n"
"Usage:\n"
"  logpretty [options] [logfile]\n"
"\n"
"Options:\n"
"  --tail N               Load the last N lines initially (1..50000, default %d)\n"
"  --all                  Load the whole regular file (limit 32 MiB); otherwise\n"
"                         the tail window (4 MiB) and the last N lines are kept\n"
"  --level NAME           Initial minimum severity filter:\n"
"                         error, warn, info or debug/all (default debug/all)\n"
"  --filter TEXT          Initial case-insensitive substring filter (also / or Ctrl+F)\n"
"  --pause                Start paused (do not tail new lines until Ctrl+P/Resume)\n"
"  --theme light|dark     Start theme (default light)\n"
"  --width N, --height N  Window/render size (default 1280x840, minimum 940x620)\n"
"  --render OUT.png       Render the current view offscreen and exit\n"
"  --version, --help      Version / this help\n"
"\n"
"Filtering:\n"
"Every loaded line is heuristically classified as ERROR (fatal/panic/error/\n"
"exception/critical/fail), WARN (warn), DEBUG (debug/trace/verbose) or INFO\n"
"(everything else, including plain lines). Level chips toggle each class; All\n"
"turns all four on; query text matches case-insensitively anywhere in a line.\n"
"Lines are kept up to 50000 lines / 16 MiB and each stored line to 4096 bytes\n"
"(source lines longer than 4093 bytes are truncated with \"...\"); text after an\n"
"embedded NUL is invisible. Relative paths and ~ resolve from the process\n"
"directory/home.\n"
"\n"
"Tailing:\n"
"While following, the file is polled every 100 ms and newly appended complete\n"
"lines are added (the final partial line appears after its newline). If the\n"
"file shrinks, it is reloaded as rotated. Pause stops polling; Resume catches\n"
"up. Wheel/PgUp scroll back and stop sticky tail; Bottom/End, wheel back to the\n"
"bottom or Resume jump to the newest line. A missing/unreadable file is shown\n"
"in the header and retried without losing the loaded lines.\n"
"\n"
"GUI keys and mouse:\n"
"  Ctrl+O or Open             Open a log file picker\n"
"  Ctrl+R or Reload           Reload the current file (same tail/all settings)\n"
"  Ctrl+P or Pause/Resume     Pause or resume tailing\n"
"  Ctrl+C                     Copy the selected raw line to the clipboard\n"
"  / or Ctrl+F or click field Focus the filter field; type to filter live\n"
"  Esc                        Clear the filter / leave the field\n"
"  Left/Right/Home/End        Move the filter cursor while the field is focused\n"
"  Up/Down, PageUp/PageDown   Select lines; Home/End first/last\n"
"  Wheel, scrollbar drag      Scroll the log view\n"
"  Click level chips / All    Toggle ERROR, WARN, INFO, DEBUG classes / reset all\n"
"  Click Bottom               Jump to the newest line and resume sticky tail\n"
"  Ctrl+Q or window close     Quit\n"
"\n"
"Severity colors: ERROR red, WARN amber, INFO neutral, DEBUG muted; detected\n"
"leading timestamps (ISO date/time, [timestamp], HH:MM:SS, syslog) are muted\n"
"and separated from the message. The Inspector shows the selected raw line,\n"
"timestamp, line length, loaded/visible counts, filter/level state and file\n"
"path. Limits: single pane only; no regex, split view or persistence.\n", LOG_DEFAULT_TAIL);
}

static int parse_size_arg(const char *v, long long lo, long long hi, int *out)
{
    long long n = 0;
    if (pc_parse_i64(v, &n) != 0 || n < lo || n > hi) return -1;
    *out = (int)n;
    return 0;
}

static int parse_mask(const char *v)
{
    if (!strcmp(v, "error") || !strcmp(v, "err")) return LOG_MASK_ERROR;
    if (!strcmp(v, "warn") || !strcmp(v, "warning")) return LOG_MASK_ERROR | LOG_MASK_WARN;
    if (!strcmp(v, "info")) return LOG_MASK_ERROR | LOG_MASK_WARN | LOG_MASK_INFO;
    if (!strcmp(v, "debug") || !strcmp(v, "all")) return LOG_MASK_ALL;
    return -1;
}

int main(int argc, char **argv)
{
    int tail_lines = LOG_DEFAULT_TAIL;
    int load_all = 0, pause = 0;
    int mask = LOG_MASK_ALL;
    const char *filter = "";
    const char *theme_arg = "light";
    const char *render_out = NULL;
    int width = 1280, height = 840;
    const char *file_path = NULL;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("logpretty 1.0\n"); return 0; }
        if (!strcmp(a, "--all")) { load_all = 1; continue; }
        if (!strcmp(a, "--pause")) { pause = 1; continue; }
        if (!strcmp(a, "--tail") || !strcmp(a, "--level") || !strcmp(a, "--filter") ||
            !strcmp(a, "--theme") || !strcmp(a, "--render") || !strcmp(a, "--width") ||
            !strcmp(a, "--height")) {
            if (i + 1 >= argc) { fprintf(stderr, "logpretty: %s needs a value\n", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--tail")) {
                int n = 0;
                if (parse_size_arg(v, 1, LOG_MAX_LINES, &n) != 0) {
                    fprintf(stderr, "logpretty: --tail must be 1..%d\n", LOG_MAX_LINES);
                    return 2;
                }
                tail_lines = n;
            } else if (!strcmp(a, "--level")) {
                int m = parse_mask(v);
                if (m < 0) { fprintf(stderr, "logpretty: unknown level '%s'\n", v); return 2; }
                mask = m;
            } else if (!strcmp(a, "--filter")) {
                if (strlen(v) >= LOG_APP_QUERY_MAX) { fprintf(stderr, "logpretty: filter is too long\n"); return 2; }
                filter = v;
            } else if (!strcmp(a, "--theme")) theme_arg = v;
            else if (!strcmp(a, "--render")) render_out = v;
            else if (!strcmp(a, "--width")) {
                if (parse_size_arg(v, 940, 8192, &width) != 0) {
                    fprintf(stderr, "logpretty: --width must be 940..8192\n");
                    return 2;
                }
            } else if (!strcmp(a, "--height")) {
                if (parse_size_arg(v, 620, 8192, &height) != 0) {
                    fprintf(stderr, "logpretty: --height must be 620..8192\n");
                    return 2;
                }
            }
            continue;
        }
        if (!strncmp(a, "--tail=", 7)) {
            int n = 0;
            if (parse_size_arg(a + 7, 1, LOG_MAX_LINES, &n) != 0) {
                fprintf(stderr, "logpretty: --tail must be 1..%d\n", LOG_MAX_LINES);
                return 2;
            }
            tail_lines = n;
            continue;
        }
        if (!strncmp(a, "--level=", 8)) {
            int m = parse_mask(a + 8);
            if (m < 0) { fprintf(stderr, "logpretty: unknown level '%s'\n", a + 8); return 2; }
            mask = m;
            continue;
        }
        if (!strncmp(a, "--filter=", 9)) {
            if (strlen(a + 9) >= LOG_APP_QUERY_MAX) { fprintf(stderr, "logpretty: filter is too long\n"); return 2; }
            filter = a + 9;
            continue;
        }
        if (!strncmp(a, "--theme=", 8)) { theme_arg = a + 8; continue; }
        if (!strncmp(a, "--render=", 9)) { render_out = a + 9; continue; }
        if (!strncmp(a, "--width=", 8)) {
            if (parse_size_arg(a + 8, 940, 8192, &width) != 0) {
                fprintf(stderr, "logpretty: --width must be 940..8192\n");
                return 2;
            }
            continue;
        }
        if (!strncmp(a, "--height=", 9)) {
            if (parse_size_arg(a + 9, 620, 8192, &height) != 0) {
                fprintf(stderr, "logpretty: --height must be 620..8192\n");
                return 2;
            }
            continue;
        }
        if (a[0] == '-' && a[1]) {
            fprintf(stderr, "logpretty: unknown option %s (try --help)\n", a);
            return 2;
        }
        if (file_path) {
            fprintf(stderr, "logpretty: only one log file can be passed\n");
            return 2;
        }
        file_path = a;
    }
    if (strcmp(theme_arg, "light") != 0 && strcmp(theme_arg, "dark") != 0) {
        fprintf(stderr, "logpretty: --theme must be light or dark\n");
        return 2;
    }

    LogApp *s = (LogApp *)calloc(1, sizeof(LogApp));
    if (!s) { fprintf(stderr, "logpretty: out of memory\n"); return 1; }
    log_store_init(&s->store, tail_lines, load_all);
    s->tail_lines = tail_lines;
    s->load_all = load_all;
    s->mask = (unsigned)mask;
    snprintf(s->query, sizeof(s->query), "%s", filter);
    s->qcursor = strlen(s->query);
    s->sel = -1;
    s->auto_scroll = 1;
    s->follow = pause ? 0 : 1;
    s->dark = !strcmp(theme_arg, "dark");
    s->drag_mode = LOG_DRAG_NONE;

    if (file_path) {
        char full[LOG_APP_PATH_MAX], err[400] = "";
        resolve_log_path(file_path, full, sizeof(full));
        if (log_store_load(&s->store, full, err, sizeof(err)) != 0) {
            fprintf(stderr, "logpretty: %s\n", err[0] ? err : "cannot open log file");
            app_free(s); free(s);
            return 1;
        }
        snprintf(s->path, sizeof(s->path), "%s", full);
        s->loaded = 1;
    }

    if (font_init(NULL) != 0) {
        fprintf(stderr, "logpretty: could not load fonts\n");
        app_free(s); free(s);
        return 1;
    }
    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "logpretty";
    spec.brand_glyph = "lg";
    spec.width = width;
    spec.height = height;
    spec.min_width = 940;
    spec.min_height = 620;
    spec.dark = s->dark;
    spec.tick_ms = 100;
    spec.user = s;
    spec.on_draw = cb_draw;
    spec.on_key = cb_key;
    spec.on_click = cb_click;
    spec.on_release = cb_release;
    spec.on_move = cb_move;
    spec.on_wheel = cb_wheel;
    spec.on_resize = cb_resize;
    spec.on_tick = cb_tick;
    spec.on_button = cb_button;

    PuiApp ui;
    if (pui_app_init(&ui, &spec) != 0) {
        fprintf(stderr, "logpretty: could not initialize UI\n");
        app_free(s); free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, LOG_BTN_OPEN, "Open", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, LOG_BTN_RELOAD, "Reload", "Ctrl+R", PUI_BTN_NORMAL);
    pui_add_button(&ui, LOG_BTN_FOLLOW, s->follow ? "Pause" : "Resume", "Ctrl+P", PUI_BTN_PRIMARY);
    log_app_update_labels(s, &ui);
    log_app_rebuild_view(s, &ui);
    log_app_update_status_right(s, &ui);
    if (s->loaded)
        log_status(&ui, 3.0, "Opened %.60s \xC2\xB7 %d lines%s", pc_basename(s->path), s->store.n,
                   s->follow ? "" : " \xC2\xB7 paused");
    else
        log_status(&ui, 3.0, "No log file \xE2\x80\x94 open one (Ctrl+O) or pass it on the command line");

    int rc = 0;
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
