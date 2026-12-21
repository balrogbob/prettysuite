/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - toppretty: state, layout, filtering/sorting/tree rows, refresh,
 * signal confirmation, clipboard copy and CLI. Drawing is in draw.c. */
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
#define XK_F5        0xFFC2u

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static void cb_tick(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);
static void signal_confirm_cb(PuiApp *ui, int yes);

void top_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void top_show_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title ? title : "Error", msg ? msg : "Unknown error", "OK", 0, NULL);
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

static void filter_insert_cp(TopApp *s, uint32_t cp)
{
    char enc[4];
    int n = pc_utf8_encode(cp, enc);
    if (n <= 0) return;
    size_t len = strlen(s->filter);
    if (len + (size_t)n >= TOP_APP_FILTER_MAX) return;
    if (s->fcursor > len) s->fcursor = len;
    memmove(s->filter + s->fcursor + (size_t)n, s->filter + s->fcursor, len - s->fcursor + 1u);
    memcpy(s->filter + s->fcursor, enc, (size_t)n);
    s->fcursor += (size_t)n;
}

static void filter_backspace(TopApp *s)
{
    if (s->fcursor == 0) return;
    size_t prev = u8_prev(s->filter, s->fcursor);
    memmove(s->filter + prev, s->filter + s->fcursor, strlen(s->filter) - s->fcursor + 1u);
    s->fcursor = prev;
}

static void filter_delete(TopApp *s)
{
    size_t len = strlen(s->filter);
    if (s->fcursor >= len) return;
    size_t next = u8_next(s->filter, len, s->fcursor);
    memmove(s->filter + s->fcursor, s->filter + next, len - next + 1u);
}

void top_app_layout(TopApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    TopLayout *L = &s->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    L->card = (PuiRect){ cx, cy, cw, ch };

    struct { PuiRect *r; float w; } btns[] = {
        { &L->r_tree, 62.0f }, { &L->r_term, 66.0f }, { &L->r_kill, 66.0f },
        { &L->r_hup, 54.0f }, { &L->r_int, 54.0f }
    };
    float x = cx + 12.0f;
    for (size_t i = 0; i < sizeof(btns) / sizeof(btns[0]); i++) {
        *btns[i].r = (PuiRect){ x, cy + 10.0f, btns[i].w, 28.0f };
        x += btns[i].w + 5.0f;
    }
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
    L->header_rect = (PuiRect){ L->list_panel.x + 8.0f, L->list_panel.y + 10.0f,
                                L->list_panel.w - 24.0f, 28.0f };
    float body_y = L->header_rect.y + L->header_rect.h + 4.0f;
    float body_h = L->list_panel.y + L->list_panel.h - 10.0f - body_y;
    if (body_h < 24.0f) body_h = 24.0f;
    L->list_body = (PuiRect){ L->list_panel.x + 8.0f, body_y,
                              L->list_panel.w - 24.0f, body_h };
    L->vscroll_track = (PuiRect){ L->list_panel.x + L->list_panel.w - 14.0f, body_y,
                                  8.0f, body_h };
    float bx = L->list_body.x, bw = L->list_body.w;
    float pid_x = bx + 2.0f, pid_w = 56.0f;
    float user_x = pid_x + pid_w + 8.0f, user_w = 88.0f;
    float cpu_x = user_x + user_w + 4.0f, cpu_w = 62.0f;
    float mem_x = cpu_x + cpu_w + 4.0f, mem_w = 58.0f;
    float rss_x = mem_x + mem_w + 4.0f, rss_w = 76.0f;
    float cmd_x = rss_x + rss_w + 8.0f;
    float cmd_w = bx + bw - cmd_x - 4.0f;
    if (cmd_w < 100.0f) {
        /* Reclaim width from the flexible user column on narrow windows. */
        float deficit = 100.0f - cmd_w;
        if (deficit > user_w - 40.0f) deficit = user_w - 40.0f;
        user_w -= deficit;
        cpu_x = user_x + user_w + 4.0f;
        mem_x = cpu_x + cpu_w + 4.0f;
        rss_x = mem_x + mem_w + 4.0f;
        cmd_x = rss_x + rss_w + 8.0f;
        cmd_w = bx + bw - cmd_x - 4.0f;
    }
    float hy = L->header_rect.y, hh = L->header_rect.h;
    L->h_pid = (PuiRect){ pid_x, hy, pid_w, hh };
    L->h_user = (PuiRect){ user_x, hy, user_w, hh };
    L->h_cpu = (PuiRect){ cpu_x, hy, cpu_w, hh };
    L->h_mem = (PuiRect){ mem_x, hy, mem_w, hh };
    L->h_rss = (PuiRect){ rss_x, hy, rss_w, hh };
    L->h_cmd = (PuiRect){ cmd_x, hy, cmd_w, hh };
    L->row_h = 24.0f;
    int vis = (int)(L->list_body.h / L->row_h);
    if (vis < 1) vis = 1;
    L->visible_rows = vis;
    int maxs = s->nrows > vis ? s->nrows - vis : 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->nrows <= 0) s->sel = -1;
    else if (s->sel >= s->nrows) s->sel = s->nrows - 1;
    if (s->nrows > vis) {
        float th = L->vscroll_track.h * (float)vis / (float)s->nrows;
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

void top_app_ensure_visible(TopApp *s)
{
    if (!s) return;
    if (s->nrows <= 0) { s->sel = -1; s->scroll_row = 0; return; }
    if (s->sel < 0) s->sel = 0;
    if (s->sel >= s->nrows) s->sel = s->nrows - 1;
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    if (s->sel < s->scroll_row) s->scroll_row = s->sel;
    if (s->sel >= s->scroll_row + vis) s->scroll_row = s->sel - vis + 1;
    int maxs = s->nrows > vis ? s->nrows - vis : 0;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
}

static void append_row(TopApp *s, int pid, int depth)
{
    if (s->nrows == s->rowcap) {
        int ncap = s->rowcap ? s->rowcap * 2 : 256;
        TopRow *nr = (TopRow *)realloc(s->rows, sizeof(TopRow) * (size_t)ncap);
        if (!nr) return;
        s->rows = nr;
        s->rowcap = ncap;
    }
    s->rows[s->nrows].pid = pid;
    s->rows[s->nrows].depth = depth;
    s->nrows++;
}

static int hash_find(const int *hk, const int *hv, int hcap, int pid)
{
    unsigned h = ((unsigned)pid * 2654435761u) & (unsigned)(hcap - 1);
    while (hk[h] != -1) {
        if (hk[h] == pid) return hv[h];
        h = (h + 1u) & (unsigned)(hcap - 1);
    }
    return -1;
}

static void hash_insert(int *hk, int *hv, int hcap, int pid, int idx)
{
    unsigned h = ((unsigned)pid * 2654435761u) & (unsigned)(hcap - 1);
    while (hk[h] != -1) h = (h + 1u) & (unsigned)(hcap - 1);
    hk[h] = pid;
    hv[h] = idx;
}

void top_app_rebuild_rows(TopApp *s, PuiApp *ui, int reset_view)
{
    if (!s) return;
    int old_pid = -1;
    if (s->sel >= 0 && s->sel < s->nrows) old_pid = s->rows[s->sel].pid;
    top_model_sort(&s->model, s->sort_key, s->sort_desc);
    TopModel *m = &s->model;
    int n = m->n;
    s->nrows = 0;
    if (n > 0 && !s->tree) {
        for (int i = 0; i < n; i++)
            if (top_proc_matches(&m->v[i], s->filter)) append_row(s, m->v[i].pid, 0);
    } else if (n > 0 && s->tree) {
        int *parent = (int *)malloc(sizeof(int) * (size_t)n);
        int *first = (int *)malloc(sizeof(int) * (size_t)(n + 1));
        int *next = (int *)malloc(sizeof(int) * (size_t)(n + 1));
        unsigned char *inc = (unsigned char *)calloc((size_t)n, 1);
        unsigned char *vis = (unsigned char *)calloc((size_t)n, 1);
        int hcap = 16;
        while (hcap < n * 2) hcap <<= 1;
        int *hk = (int *)malloc(sizeof(int) * (size_t)hcap);
        int *hv = (int *)malloc(sizeof(int) * (size_t)hcap);
        if (!parent || !first || !next || !inc || !vis || !hk || !hv) {
            free(parent); free(first); free(next); free(inc); free(vis); free(hk); free(hv);
        } else {
            for (int i = 0; i < hcap; i++) hk[i] = -1;
            for (int i = 0; i < n; i++) hash_insert(hk, hv, hcap, m->v[i].pid, i);
            for (int i = 0; i < n; i++) {
                int ppid = m->v[i].ppid;
                int p = ppid > 0 ? hash_find(hk, hv, hcap, ppid) : -1;
                if (p == i) p = -1;
                parent[i] = p;
            }
            if (!s->filter[0]) {
                for (int i = 0; i < n; i++) inc[i] = 1;
            } else {
                for (int i = 0; i < n; i++) {
                    if (!top_proc_matches(&m->v[i], s->filter)) continue;
                    int j = i, steps = 0;
                    while (j >= 0 && !inc[j] && steps++ <= n) {
                        inc[j] = 1;
                        j = parent[j];
                    }
                }
            }
            for (int i = 0; i <= n; i++) { first[i] = -1; next[i] = -1; }
            for (int i = n - 1; i >= 0; i--) {
                if (!inc[i]) continue;
                int p = parent[i];
                if (p < 0) p = n;
                next[i] = first[p];
                first[p] = i;
            }
            int cur = first[n];
            int depth = 0;
            while (cur >= 0 && cur != n) {
                if (!vis[cur]) {
                    vis[cur] = 1;
                    append_row(s, m->v[cur].pid, depth);
                }
                if (first[cur] != -1) {
                    cur = first[cur];
                    depth++;
                } else {
                    while (cur != n && next[cur] == -1) {
                        int p = parent[cur];
                        cur = p < 0 ? n : p;
                        depth--;
                        if (cur == n) break;
                    }
                    if (cur == n) break;
                    cur = next[cur];
                }
            }
            /* Any included nodes unreachable from roots (cycles) appear flat. */
            for (int i = 0; i < n; i++) {
                if (inc[i] && !vis[i]) {
                    vis[i] = 1;
                    append_row(s, m->v[i].pid, 0);
                }
            }
            free(parent); free(first); free(next); free(inc); free(vis); free(hk); free(hv);
        }
    }
    int newsel = -1;
    if (old_pid >= 0) {
        for (int i = 0; i < s->nrows; i++)
            if (s->rows[i].pid == old_pid) { newsel = i; break; }
    }
    if (newsel < 0 && s->nrows > 0) {
        if (reset_view) newsel = 0;
        else {
            newsel = s->sel;
            if (newsel < 0) newsel = 0;
            if (newsel >= s->nrows) newsel = s->nrows - 1;
        }
    }
    s->sel = newsel;
    if (reset_view) s->scroll_row = 0;
    top_app_layout(s, ui);
    if (s->sel >= 0) top_app_ensure_visible(s);
    if (ui) pui_mark_dirty(ui);
}

void top_app_update_labels(TopApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    const char *b = pc_basename(s->model.root);
    if (!b || !b[0]) b = "proc";
    pui_set_chip(ui, "%s", b);
    pui_set_title(ui, "toppretty \xE2\x80\x94 %s", b);
}

void top_app_update_status_right(TopApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    if (!s->model.proc_ok) {
        pui_set_status_right(ui, "procfs unavailable");
        return;
    }
    pui_set_status_right(ui, "%d procs \xC2\xB7 %d shown \xC2\xB7 %.1f%% cpu \xC2\xB7 %.0f%% mem",
                         s->model.n, s->nrows, s->model.cpu_pct, s->model.mem_pct);
}

void top_app_refresh(TopApp *s, PuiApp *ui)
{
    if (!s) return;
    int was_ok = s->model.proc_ok;
    int rc = top_model_refresh(&s->model);
    s->last_refresh_ms = pc_now_ms();
    if (!ui) return;
    if (rc != 0) {
        if (was_ok) top_status(ui, 3.5, "Refresh failed: %.130s", s->model.err);
    } else if (!was_ok) {
        top_status(ui, 2.5, "Procfs readable again");
    }
    top_app_rebuild_rows(s, ui, 0);
    top_app_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void apply_scroll_y(TopApp *s, PuiApp *ui, int y)
{
    TopLayout *L = &s->L;
    int vis = L->visible_rows > 0 ? L->visible_rows : 1;
    int maxs = s->nrows > vis ? s->nrows - vis : 0;
    float travel = L->vscroll_track.h - L->vscroll_thumb.h;
    if (travel < 1.0f || maxs <= 0) {
        s->scroll_row = 0;
        pui_mark_dirty(ui);
        return;
    }
    float pos = (float)y - L->vscroll_track.y - (float)s->vscroll_grab;
    if (pos < 0.0f) pos = 0.0f;
    if (pos > travel) pos = travel;
    s->scroll_row = (int)(pos / travel * (float)maxs + 0.5f);
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    if (s->nrows > 0) {
        if (s->sel < s->scroll_row) s->sel = s->scroll_row;
        if (s->sel >= s->scroll_row + vis) s->sel = s->scroll_row + vis - 1;
        if (s->sel >= s->nrows) s->sel = s->nrows - 1;
    }
    pui_mark_dirty(ui);
}

static void toggle_pause(TopApp *s, PuiApp *ui)
{
    s->paused = !s->paused;
    pui_set_button_label(ui, TOP_BTN_PAUSE, s->paused ? "Resume" : "Pause");
    if (!s->paused) {
        top_app_refresh(s, ui);
        top_status(ui, 2.0, "Resumed");
    } else {
        top_status(ui, 2.0, "Paused");
    }
    pui_mark_dirty(ui);
}

static void do_copy(TopApp *s, PuiApp *ui)
{
    if (s->sel < 0 || s->sel >= s->nrows) {
        top_status(ui, 2.0, "No process selected");
        return;
    }
    int pid = s->rows[s->sel].pid;
    int idx = top_model_find_pid(&s->model, pid);
    if (idx < 0) {
        top_status(ui, 2.0, "Selected process exited");
        return;
    }
    char buf[TOP_CMD_MAX + 32];
    snprintf(buf, sizeof(buf), "%d %s", pid, s->model.v[idx].cmd);
    if (x11_clipboard_set(buf, strlen(buf)) == 0)
        top_status(ui, 2.2, "Copied PID %d", pid);
    else
        top_status(ui, 2.5, "Clipboard unavailable");
}

static void find_selected_proc(TopApp *s, int *pid_out, int *idx_out)
{
    *pid_out = -1;
    *idx_out = -1;
    if (s->sel < 0 || s->sel >= s->nrows) return;
    int pid = s->rows[s->sel].pid;
    int idx = top_model_find_pid(&s->model, pid);
    if (idx >= 0) {
        *pid_out = pid;
        *idx_out = idx;
    }
}

static void open_signal(TopApp *s, PuiApp *ui, int sig)
{
    if (!s->model.proc_ok) {
        top_status(ui, 2.5, "Process list unavailable");
        return;
    }
    if (!s->model.can_signal) {
        top_status(ui, 3.0, "Signals unavailable for this proc root or host");
        return;
    }
    int pid = -1, idx = -1;
    find_selected_proc(s, &pid, &idx);
    if (pid <= 0 || idx < 0) {
        top_status(ui, 2.2, "Select a process first");
        return;
    }
    if (pid == 1) {
        top_status(ui, 3.0, "Refusing to signal PID 1");
        return;
    }
    const TopProc *p = &s->model.v[idx];
    s->pending_pid = pid;
    s->pending_sig = sig;
    char title[96], msg[400];
    snprintf(title, sizeof(title), "Send %s?", top_signal_name(sig));
    snprintf(msg, sizeof(msg), "Send %s (%d) to PID %d (%s)?", top_signal_name(sig), sig,
             pid, p->comm);
    pui_confirm_open(ui, title, msg, "Send", 1, signal_confirm_cb);
}

static void signal_confirm_cb(PuiApp *ui, int yes)
{
    TopApp *s = (TopApp *)ui->user;
    if (!s) return;
    int pid = s->pending_pid, sig = s->pending_sig;
    s->pending_pid = 0;
    s->pending_sig = 0;
    if (!yes || pid <= 0 || sig <= 0) return;
    char err[220] = "";
    if (top_send_signal(pid, sig, err, sizeof(err)) != 0) {
        top_show_error(ui, "Signal failed", err[0] ? err : "The signal could not be sent.");
        return;
    }
    top_app_refresh(s, ui);
    top_status(ui, 3.0, "Sent %s to PID %d", top_signal_name(sig), pid);
    top_app_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void cb_draw(PuiApp *ui)
{
    TopApp *s = (TopApp *)ui->user;
    if (s) top_app_draw(s, ui);
}

static void cb_button(PuiApp *ui, int id)
{
    TopApp *s = (TopApp *)ui->user;
    if (!s) return;
    if (id == TOP_BTN_REFRESH) {
        top_app_refresh(s, ui);
        top_status(ui, 2.0, "Refreshed");
    } else if (id == TOP_BTN_PAUSE) {
        toggle_pause(s, ui);
    }
}

static void cb_tick(PuiApp *ui)
{
    TopApp *s = (TopApp *)ui->user;
    if (!s || s->paused) return;
    double now = pc_now_ms();
    if (now - s->last_refresh_ms >= (double)s->interval_ms * 0.7)
        top_app_refresh(s, ui);
}

static void cb_resize(PuiApp *ui)
{
    TopApp *s = (TopApp *)ui->user;
    if (!s) return;
    top_app_layout(s, ui);
    if (s->sel >= 0) top_app_ensure_visible(s);
    pui_mark_dirty(ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    TopApp *s = (TopApp *)ui->user;
    if (!s) return;
    top_app_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (k == 'r') { s->filter_focus = 0; top_app_refresh(s, ui); top_status(ui, 2.0, "Refreshed"); return; }
        if (k == 'p') { toggle_pause(s, ui); return; }
        if (k == 'f') { s->filter_focus = 1; s->fcursor = strlen(s->filter); pui_mark_dirty(ui); return; }
        if (k == 'c') { do_copy(s, ui); return; }
        if (k == 'q') { pui_close(ui); return; }
    }
    if (keysym == XK_F5) {
        s->filter_focus = 0;
        top_app_refresh(s, ui);
        top_status(ui, 2.0, "Refreshed");
        return;
    }
    if (keysym == XK_Escape) {
        if (s->filter_focus) {
            int had = s->filter[0] != '\0';
            s->filter_focus = 0;
            if (had) {
                s->filter[0] = '\0';
                s->fcursor = 0;
                top_app_rebuild_rows(s, ui, 1);
                top_app_update_status_right(s, ui);
            }
            pui_mark_dirty(ui);
            return;
        }
        if (s->filter[0]) {
            s->filter[0] = '\0';
            s->fcursor = 0;
            top_app_rebuild_rows(s, ui, 1);
            top_app_update_status_right(s, ui);
            pui_mark_dirty(ui);
        }
        return;
    }

    if (s->filter_focus) {
        if (keysym == XK_Return || keysym == XK_Tab) {
            s->filter_focus = 0;
            pui_mark_dirty(ui);
            return;
        }
        size_t qlen = strlen(s->filter);
        if (s->fcursor > qlen) s->fcursor = qlen;
        if (keysym == XK_Left) { s->fcursor = u8_prev(s->filter, s->fcursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Right) { s->fcursor = u8_next(s->filter, qlen, s->fcursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Home) { s->fcursor = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_End) { s->fcursor = qlen; pui_mark_dirty(ui); return; }
        if (keysym == XK_BackSpace) {
            if (s->fcursor > 0) {
                filter_backspace(s);
                top_app_rebuild_rows(s, ui, 1);
                top_app_update_status_right(s, ui);
                pui_mark_dirty(ui);
            }
            return;
        }
        if (keysym == XK_Delete) {
            if (s->fcursor < qlen) {
                filter_delete(s);
                top_app_rebuild_rows(s, ui, 1);
                top_app_update_status_right(s, ui);
                pui_mark_dirty(ui);
            }
            return;
        }
        if (keysym == XK_Up || keysym == XK_Down || keysym == XK_PageUp ||
            keysym == XK_PageDown) {
            s->filter_focus = 0;
        } else {
            if (ctrl) return;
            uint32_t cp = 0;
            if (keysym >= 0x20u && keysym <= 0x7Eu) cp = keysym;
            else if (keysym >= 0xA0u && keysym <= 0xFFu) cp = keysym;
            else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
            if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) {
                filter_insert_cp(s, cp);
                top_app_rebuild_rows(s, ui, 1);
                top_app_update_status_right(s, ui);
                pui_mark_dirty(ui);
            }
            return;
        }
    }

    if (keysym == '/' && !ctrl) {
        s->filter_focus = 1;
        s->fcursor = strlen(s->filter);
        pui_mark_dirty(ui);
        return;
    }
    if (s->nrows <= 0) return;
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    if (keysym == XK_Up) {
        if (s->sel < 0) s->sel = 0;
        else if (s->sel > 0) s->sel--;
    } else if (keysym == XK_Down) {
        if (s->sel < 0) s->sel = 0;
        else if (s->sel < s->nrows - 1) s->sel++;
    } else if (keysym == XK_PageUp) {
        int page = vis > 1 ? vis - 1 : 1;
        s->sel -= page;
        if (s->sel < 0) {
            if (s->scroll_row > 0) {
                s->scroll_row -= page;
                if (s->scroll_row < 0) s->scroll_row = 0;
            }
            s->sel = 0;
        }
    } else if (keysym == XK_PageDown) {
        int page = vis > 1 ? vis - 1 : 1;
        s->sel += page;
        if (s->sel >= s->nrows) {
            int maxs = s->nrows > vis ? s->nrows - vis : 0;
            s->scroll_row += page;
            if (s->scroll_row > maxs) s->scroll_row = maxs;
            s->sel = s->nrows - 1;
        }
    } else if (keysym == XK_Home) {
        s->sel = 0;
    } else if (keysym == XK_End) {
        s->sel = s->nrows - 1;
    } else {
        return;
    }
    top_app_ensure_visible(s);
    pui_mark_dirty(ui);
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    TopApp *s = (TopApp *)ui->user;
    if (!s || button != 1) return;
    if (pui_modal_active(ui)) return;
    top_app_layout(s, ui);
    TopLayout *L = &s->L;
    if ((float)x < L->card.x || (float)x >= L->card.x + L->card.w ||
        (float)y < L->card.y || (float)y >= L->card.y + L->card.h) return;

    PuiRect tb[] = { L->r_tree, L->r_term, L->r_kill, L->r_hup, L->r_int };
    for (int i = 0; i < 5; i++) {
        PuiRect r = tb[i];
        if ((float)x >= r.x && (float)x < r.x + r.w && (float)y >= r.y && (float)y < r.y + r.h) {
            s->filter_focus = 0;
            if (i == 0) {
                s->tree = !s->tree;
                top_app_rebuild_rows(s, ui, 1);
                top_app_update_status_right(s, ui);
                top_status(ui, 2.0, s->tree ? "Tree view" : "Flat list");
                pui_mark_dirty(ui);
            } else {
                static const int sigs[] = { TOP_SIG_TERM, TOP_SIG_KILL, TOP_SIG_HUP, TOP_SIG_INT };
                open_signal(s, ui, sigs[i - 1]);
            }
            return;
        }
    }
    if ((float)x >= L->query_rect.x && (float)x < L->query_rect.x + L->query_rect.w &&
        (float)y >= L->query_rect.y && (float)y < L->query_rect.y + L->query_rect.h) {
        s->filter_focus = 1;
        s->fcursor = strlen(s->filter);
        s->drag_mode = TOP_DRAG_NONE;
        pui_mark_dirty(ui);
        return;
    }
    if ((float)x >= L->r_clear_filter.x && (float)x < L->r_clear_filter.x + L->r_clear_filter.w &&
        (float)y >= L->r_clear_filter.y && (float)y < L->r_clear_filter.y + L->r_clear_filter.h) {
        s->filter_focus = 0;
        if (s->filter[0]) {
            s->filter[0] = '\0';
            s->fcursor = 0;
            top_app_rebuild_rows(s, ui, 1);
            top_app_update_status_right(s, ui);
            pui_mark_dirty(ui);
        }
        return;
    }
    s->filter_focus = 0;

    if ((float)x < L->list_panel.x || (float)x >= L->list_panel.x + L->list_panel.w ||
        (float)y < L->list_panel.y || (float)y >= L->list_panel.y + L->list_panel.h) return;

    /* Sortable column headers. */
    struct { PuiRect r; int key; } cols[] = {
        { L->h_pid, TOP_SORT_PID }, { L->h_user, TOP_SORT_USER }, { L->h_cpu, TOP_SORT_CPU },
        { L->h_mem, TOP_SORT_MEM }, { L->h_rss, TOP_SORT_RSS }, { L->h_cmd, TOP_SORT_CMD }
    };
    for (size_t i = 0; i < sizeof(cols) / sizeof(cols[0]); i++) {
        PuiRect r = cols[i].r;
        if ((float)x >= r.x && (float)x < r.x + r.w && (float)y >= r.y && (float)y < r.y + r.h) {
            if (s->sort_key == cols[i].key) s->sort_desc = !s->sort_desc;
            else {
                s->sort_key = cols[i].key;
                s->sort_desc = top_sort_default_desc(cols[i].key);
            }
            top_app_rebuild_rows(s, ui, 1);
            top_app_update_status_right(s, ui);
            top_status(ui, 2.0, "Sorted by %s %s", top_sort_name(s->sort_key),
                       s->sort_desc ? "descending" : "ascending");
            pui_mark_dirty(ui);
            return;
        }
    }

    if ((float)x >= L->vscroll_track.x - 2.0f && (float)x <= L->vscroll_track.x + 10.0f &&
        (float)y >= L->vscroll_track.y && (float)y < L->vscroll_track.y + L->vscroll_track.h) {
        if (L->vscroll_thumb.h > 0.0f) {
            s->drag_mode = TOP_DRAG_VSCROLL;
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
        if (row >= 0 && row < L->visible_rows && vi >= 0 && vi < s->nrows) {
            s->sel = vi;
            pui_mark_dirty(ui);
        }
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    TopApp *s = (TopApp *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    if (s->drag_mode == TOP_DRAG_VSCROLL) {
        top_app_layout(s, ui);
        apply_scroll_y(s, ui, y);
    }
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    TopApp *s = (TopApp *)ui->user;
    if (!s) return;
    if (s->drag_mode != TOP_DRAG_NONE) {
        s->drag_mode = TOP_DRAG_NONE;
        pui_mark_dirty(ui);
    }
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    TopApp *s = (TopApp *)ui->user;
    if (!s || pui_modal_active(ui)) return;
    top_app_layout(s, ui);
    TopLayout *L = &s->L;
    if ((float)x < L->list_panel.x || (float)x >= L->list_panel.x + L->list_panel.w ||
        (float)y < L->list_panel.y || (float)y >= L->list_panel.y + L->list_panel.h) return;
    if (s->nrows <= 0) return;
    int vis = L->visible_rows > 0 ? L->visible_rows : 1;
    int maxs = s->nrows > vis ? s->nrows - vis : 0;
    s->scroll_row += delta > 0 ? -3 : 3;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    if (s->sel < s->scroll_row) s->sel = s->scroll_row;
    if (s->sel >= s->scroll_row + vis) s->sel = s->scroll_row + vis - 1;
    if (s->sel >= s->nrows) s->sel = s->nrows - 1;
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* CLI / main                                                          */
/* ------------------------------------------------------------------ */

static void app_free(TopApp *s)
{
    if (!s) return;
    top_model_free(&s->model);
    free(s->rows);
    s->rows = NULL;
}

static void print_help(void)
{
    printf(
"toppretty - process and system overview (WSL/Linux procfs; fixture roots)\n"
"\n"
"Usage:\n"
"  toppretty [options]\n"
"\n"
"Options:\n"
"  --proc-root DIR         Procfs-like root (default /proc). On native Windows\n"
"                          /proc is unavailable; use a fixture such as examples/proc-sample.\n"
"  --filter TEXT           Initial case-insensitive filter on PID, user, name/command\n"
"  --sort NAME             Sort key: pid, user, cpu, mem, rss or cmd (default cpu)\n"
"  --order asc|desc        Sort direction (default: descending for cpu/mem/rss,\n"
"                          ascending for pid/user/cmd)\n"
"  --tree                  Start in parent/child tree view (siblings use the sort order;\n"
"                          filters keep matching processes and their ancestors)\n"
"  --pause                 Start paused (do not refresh until Ctrl+P/Resume)\n"
"  --interval MS           Refresh interval in milliseconds (100..60000, default 1000)\n"
"  --theme light|dark      Start theme (default light)\n"
"  --width N, --height N   Window/render size (default 1280x840, minimum 940x620)\n"
"  --render OUT.png        Render the current state offscreen and exit\n"
"  --version, --help       Version / this help\n"
"\n"
"Data source (procfs subset):\n"
"  <root>/stat (aggregate CPU jiffies and cpuN count), <root>/meminfo,\n"
"  <root>/uptime, <root>/loadavg, and <root>/<pid>/{stat,status,cmdline}.\n"
"  Numeric process directories with a readable stat file are listed; comm is\n"
"  taken between '(' and the last ')' and fields are read from the following\n"
"  state/ppid/utime/stime/threads/vsize/rss tokens. cmdline NUL/control bytes\n"
"  become spaces; an empty cmdline shows [comm]. RSS assumes 4 KiB pages.\n"
"  Usernames come from /etc/passwd when readable, otherwise the numeric uid.\n"
"  CPU percentages are deltas between refreshes (0 on the first refresh;\n"
"  per-process CPU%% can exceed 100 across cores; aggregate is 0..100).\n"
"  The fixture root examples/proc-sample is a deterministic snapshot for docs\n"
"  and tests; without <root>, the app shows an unavailable state (and an\n"
"  explicit --proc-root that cannot be read exits 1).\n"
"\n"
"Signals:\n"
"  Enabled only when the root is exactly /proc and the host supports POSIX\n"
"  signals (Linux/WSL). Custom/fixture roots disable signals so fixture PIDs\n"
"  can never touch real processes. PID 1 is always refused. Sending TERM, KILL,\n"
"  HUP or INT asks for confirmation first; failures are reported.\n"
"\n"
"GUI keys and mouse:\n"
"  Ctrl+R or F5 or Refresh    Refresh now\n"
"  Ctrl+P or Pause/Resume     Pause or resume automatic refresh\n"
"  Ctrl+C                     Copy the selected \"<pid> <command>\" to the clipboard\n"
"  / or Ctrl+F or click field Focus the filter field; type to filter live\n"
"  Esc                        Clear the filter / leave the field\n"
"  Left/Right/Home/End        Move the filter cursor while the field is focused\n"
"  Up/Down, PageUp/PageDown   Select processes; Home/End first/last\n"
"  Click column headers       Sort by PID/USER/CPU%%/MEM%%/RSS/COMMAND; click again reverses\n"
"  Tree toolbar button        Toggle flat/tree view\n"
"  TERM/KILL/HUP/INT          Send signal to the selected process after confirmation\n"
"  Wheel, scrollbar drag      Scroll the process list\n"
"  Ctrl+Q or window close     Quit\n"
"\n"
"Selection is preserved by PID across refreshes and sorting when possible.\n"
"CPU and memory aggregates come from the selected root; process memory percent\n"
"is RSS / MemTotal. The Inspector shows system summary and selected process\n"
"details. Limits: single procfs snapshot per refresh, no threads/children\n"
"mode, no user-wide display (numeric uid if no /etc/passwd), no kill dialog\n"
"except confirmation, no per-process IO/disk stats.\n");
}

static int parse_size_arg(const char *v, long long lo, long long hi, int *out)
{
    long long n = 0;
    if (pc_parse_i64(v, &n) != 0 || n < lo || n > hi) return -1;
    *out = (int)n;
    return 0;
}

int main(int argc, char **argv)
{
    const char *root = "/proc";
    int root_explicit = 0;
    const char *filter = "";
    int sort_key = TOP_SORT_CPU;
    int order_set = -1;
    int tree = 0, pause = 0;
    int interval = 1000;
    const char *theme_arg = "light";
    const char *render_out = NULL;
    int width = 1280, height = 840;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("toppretty 1.0\n"); return 0; }
        if (!strcmp(a, "--tree")) { tree = 1; continue; }
        if (!strcmp(a, "--pause")) { pause = 1; continue; }
        if (!strcmp(a, "--proc-root") || !strcmp(a, "--filter") || !strcmp(a, "--sort") ||
            !strcmp(a, "--order") || !strcmp(a, "--interval") || !strcmp(a, "--theme") ||
            !strcmp(a, "--render") || !strcmp(a, "--width") || !strcmp(a, "--height")) {
            if (i + 1 >= argc) { fprintf(stderr, "toppretty: %s needs a value\n", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--proc-root")) {
                if (!v[0]) { fprintf(stderr, "toppretty: --proc-root must not be empty\n"); return 2; }
                root = v; root_explicit = 1;
            } else if (!strcmp(a, "--filter")) {
                if (strlen(v) >= TOP_APP_FILTER_MAX) { fprintf(stderr, "toppretty: filter is too long\n"); return 2; }
                filter = v;
            } else if (!strcmp(a, "--sort")) {
                sort_key = top_sort_from_name(v);
                if (sort_key < 0) { fprintf(stderr, "toppretty: unknown sort key '%s'\n", v); return 2; }
            } else if (!strcmp(a, "--order")) {
                if (!strcmp(v, "asc")) order_set = 0;
                else if (!strcmp(v, "desc")) order_set = 1;
                else { fprintf(stderr, "toppretty: --order must be asc or desc\n"); return 2; }
            } else if (!strcmp(a, "--interval")) {
                if (parse_size_arg(v, 100, 60000, &interval) != 0) {
                    fprintf(stderr, "toppretty: --interval must be 100..60000\n");
                    return 2;
                }
            } else if (!strcmp(a, "--theme")) theme_arg = v;
            else if (!strcmp(a, "--render")) render_out = v;
            else if (!strcmp(a, "--width")) {
                if (parse_size_arg(v, 940, 8192, &width) != 0) {
                    fprintf(stderr, "toppretty: --width must be 940..8192\n");
                    return 2;
                }
            } else if (!strcmp(a, "--height")) {
                if (parse_size_arg(v, 620, 8192, &height) != 0) {
                    fprintf(stderr, "toppretty: --height must be 620..8192\n");
                    return 2;
                }
            }
            continue;
        }
        if (!strncmp(a, "--proc-root=", 12)) { root = a + 12; root_explicit = 1; if (!root[0]) { fprintf(stderr, "toppretty: --proc-root must not be empty\n"); return 2; } continue; }
        if (!strncmp(a, "--filter=", 9)) {
            if (strlen(a + 9) >= TOP_APP_FILTER_MAX) { fprintf(stderr, "toppretty: filter is too long\n"); return 2; }
            filter = a + 9; continue;
        }
        if (!strncmp(a, "--sort=", 7)) {
            sort_key = top_sort_from_name(a + 7);
            if (sort_key < 0) { fprintf(stderr, "toppretty: unknown sort key '%s'\n", a + 7); return 2; }
            continue;
        }
        if (!strncmp(a, "--order=", 8)) {
            if (!strcmp(a + 8, "asc")) order_set = 0;
            else if (!strcmp(a + 8, "desc")) order_set = 1;
            else { fprintf(stderr, "toppretty: --order must be asc or desc\n"); return 2; }
            continue;
        }
        if (!strncmp(a, "--interval=", 11)) {
            if (parse_size_arg(a + 11, 100, 60000, &interval) != 0) {
                fprintf(stderr, "toppretty: --interval must be 100..60000\n");
                return 2;
            }
            continue;
        }
        if (!strncmp(a, "--theme=", 8)) { theme_arg = a + 8; continue; }
        if (!strncmp(a, "--render=", 9)) { render_out = a + 9; continue; }
        if (!strncmp(a, "--width=", 8)) {
            if (parse_size_arg(a + 8, 940, 8192, &width) != 0) {
                fprintf(stderr, "toppretty: --width must be 940..8192\n");
                return 2;
            }
            continue;
        }
        if (!strncmp(a, "--height=", 9)) {
            if (parse_size_arg(a + 9, 620, 8192, &height) != 0) {
                fprintf(stderr, "toppretty: --height must be 620..8192\n");
                return 2;
            }
            continue;
        }
        if (a[0] == '-' && a[1]) {
            fprintf(stderr, "toppretty: unknown option %s (try --help)\n", a);
            return 2;
        }
        fprintf(stderr, "toppretty: unexpected argument '%s'\n", a);
        return 2;
    }
    if (strcmp(theme_arg, "light") != 0 && strcmp(theme_arg, "dark") != 0) {
        fprintf(stderr, "toppretty: --theme must be light or dark\n");
        return 2;
    }

    TopApp *s = (TopApp *)calloc(1, sizeof(TopApp));
    if (!s) { fprintf(stderr, "toppretty: out of memory\n"); return 1; }
    top_model_init(&s->model, root);
    s->root_explicit = root_explicit;
    s->sort_key = sort_key;
    s->sort_desc = order_set >= 0 ? order_set : top_sort_default_desc(sort_key);
    s->tree = tree;
    snprintf(s->filter, sizeof(s->filter), "%s", filter);
    s->fcursor = strlen(s->filter);
    s->sel = -1;
    s->paused = pause;
    s->interval_ms = interval;
    s->dark = !strcmp(theme_arg, "dark");
    s->drag_mode = TOP_DRAG_NONE;

    int rr = top_model_refresh(&s->model);
    s->last_refresh_ms = pc_now_ms();
    if (rr != 0 && root_explicit) {
        fprintf(stderr, "toppretty: %s\n", s->model.err[0] ? s->model.err : "cannot read proc root");
        app_free(s); free(s);
        return 1;
    }

    if (font_init(NULL) != 0) {
        fprintf(stderr, "toppretty: could not load fonts\n");
        app_free(s); free(s);
        return 1;
    }
    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "toppretty";
    spec.brand_glyph = "tp";
    spec.width = width;
    spec.height = height;
    spec.min_width = 940;
    spec.min_height = 620;
    spec.dark = s->dark;
    spec.tick_ms = interval;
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
        fprintf(stderr, "toppretty: could not initialize UI\n");
        app_free(s); free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, TOP_BTN_REFRESH, "Refresh", "Ctrl+R", PUI_BTN_NORMAL);
    pui_add_button(&ui, TOP_BTN_PAUSE, s->paused ? "Resume" : "Pause", "Ctrl+P", PUI_BTN_PRIMARY);
    top_app_update_labels(s, &ui);
    top_app_rebuild_rows(s, &ui, 1);
    top_app_update_status_right(s, &ui);
    if (s->model.proc_ok)
        top_status(&ui, 3.0, "%d processes \xC2\xB7 %s", s->model.n, s->model.root);
    else
        top_status(&ui, 4.0, "Procfs unavailable at %.140s", s->model.root);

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
