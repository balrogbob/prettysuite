/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - prettyhub state, layout, search/filter, binary discovery, file
 * picker, launch/copy, input callbacks and CLI. */
#define _GNU_SOURCE
#include "app.h"
#include "pc.h"
#include "x11.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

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
#define XK_slash     0x2Fu

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);
static void open_file_cb(PuiApp *ui, char **paths, int count);

static void rescan_binaries(HubState *s, PuiApp *ui, int report);
static void rebuild_filter(HubState *s, int keep_app);
static void ensure_sel(HubState *s);
static void launch_selected(HubState *s, PuiApp *ui);
static void copy_command(HubState *s, PuiApp *ui);
static void do_open_file(HubState *s, PuiApp *ui);
static void filter_changed(HubState *s, PuiApp *ui);

void hub_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[420];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

static int ready_count(const HubState *s)
{
    int n = 0;
    for (int i = 0; i < hub_app_count(); i++) if (s->ready[i]) n++;
    return n;
}

static int selected_app(const HubState *s)
{
    if (!s->filt || s->sel < 0 || s->sel >= s->nfilt) return -1;
    int idx = s->filt[s->sel];
    if (idx < 0 || idx >= hub_app_count()) return -1;
    return idx;
}

static int is_regular(const char *path)
{
    struct stat st;
    return path && path[0] && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int is_dir(const char *path)
{
    struct stat st;
    return path && path[0] && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void dirname_path(const char *path, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!path || !path[0]) return;
    char tmp[2048];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t n = strlen(tmp);
    while (n > 1 && (tmp[n - 1] == '/' || tmp[n - 1] == '\\')) tmp[--n] = '\0';
    char *slash = NULL;
    for (size_t i = 0; i < n; i++) if (tmp[i] == '/' || tmp[i] == '\\') slash = tmp + i;
    if (!slash) { snprintf(out, cap, "."); return; }
    if (slash == tmp) tmp[1] = '\0';
    else *slash = '\0';
    snprintf(out, cap, "%.*s", (int)(cap > 0 ? cap - 1 : 0), tmp);
}

void hub_update_labels(HubState *s, PuiApp *ui)
{
    if (!s || !ui) return;
    pui_set_title(ui, "prettyhub \xE2\x80\x94 App Hub");
    pui_set_chip(ui, "hub");
}

void hub_update_status_right(HubState *s, PuiApp *ui)
{
    if (!s || !ui) return;
    pui_set_status_right(ui, "%d of %d ready", ready_count(s), hub_app_count());
}

void hub_layout(HubState *s, PuiApp *ui)
{
    if (!s || !ui) return;
    HubLayout *L = &s->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    L->card = (PuiRect){ cx, cy, cw, ch };
    L->r_clear = (PuiRect){ cx + cw - 12.0f - 64.0f, cy + 10.0f, 64.0f, 36.0f };
    float input_w = L->r_clear.x - 8.0f - (cx + 12.0f);
    if (input_w < 140.0f) input_w = 140.0f;
    L->input_rect = (PuiRect){ cx + 12.0f, cy + 10.0f, input_w, 36.0f };
    float top = cy + 56.0f;
    float bottom = cy + ch - 14.0f;
    float ph = bottom - top;
    if (ph < 140.0f) ph = 140.0f;
    float iw = cw >= 900.0f ? 280.0f : 240.0f;
    float lw = cw - 24.0f - iw - 10.0f;
    if (lw < 360.0f) {
        lw = 360.0f;
        iw = cw - 24.0f - lw - 10.0f;
        if (iw < 180.0f) iw = 180.0f;
    }
    L->main_panel = (PuiRect){ cx + 12.0f, top, lw, ph };
    L->insp_panel = (PuiRect){ L->main_panel.x + lw + 10.0f, top, iw, ph };
    L->list_header = (PuiRect){ L->main_panel.x + 8.0f, L->main_panel.y + 10.0f,
                                L->main_panel.w - 24.0f, 26.0f };
    float by = L->list_header.y + L->list_header.h + 4.0f;
    float bh = L->main_panel.y + L->main_panel.h - 10.0f - by;
    if (bh < 24.0f) bh = 24.0f;
    L->list_body = (PuiRect){ L->main_panel.x + 8.0f, by, L->main_panel.w - 24.0f, bh };
    L->row_h = 44.0f;
    L->vis_rows = (int)(L->list_body.h / L->row_h);
    if (L->vis_rows < 1) L->vis_rows = 1;
    L->vscroll_track = (PuiRect){ L->main_panel.x + L->main_panel.w - 12.0f, L->list_body.y,
                                  8.0f, L->list_body.h };
    if (s->nfilt <= 0) s->sel = -1;
    else {
        if (s->sel < 0) s->sel = 0;
        if (s->sel >= s->nfilt) s->sel = s->nfilt - 1;
    }
    int maxs = s->nfilt > L->vis_rows ? s->nfilt - L->vis_rows : 0;
    if (s->scroll > maxs) s->scroll = maxs;
    if (s->scroll < 0) s->scroll = 0;
    if (s->nfilt > L->vis_rows) {
        float th = L->list_body.h * (float)L->vis_rows / (float)s->nfilt;
        if (th < 26.0f) th = 26.0f;
        float frac = maxs > 0 ? (float)s->scroll / (float)maxs : 0.0f;
        L->vscroll_thumb = (PuiRect){ L->vscroll_track.x,
                                      L->vscroll_track.y + (L->list_body.h - th) * frac,
                                      6.0f, th };
    } else {
        L->vscroll_thumb = (PuiRect){ 0, 0, 0, 0 };
    }
}

static void ensure_sel(HubState *s)
{
    int vis = s->L.vis_rows > 0 ? s->L.vis_rows : 1;
    if (s->nfilt <= 0) {
        s->sel = -1;
        s->scroll = 0;
        return;
    }
    if (s->sel < 0) s->sel = 0;
    if (s->sel >= s->nfilt) s->sel = s->nfilt - 1;
    if (s->sel < s->scroll) s->scroll = s->sel;
    if (s->sel >= s->scroll + vis) s->scroll = s->sel - vis + 1;
    int maxs = s->nfilt > vis ? s->nfilt - vis : 0;
    if (s->scroll > maxs) s->scroll = maxs;
    if (s->scroll < 0) s->scroll = 0;
}

static void rebuild_filter(HubState *s, int keep_app)
{
    free(s->filt);
    s->filt = NULL;
    s->nfilt = 0;
    int n = hub_app_count();
    int *arr = (int *)malloc(sizeof(int) * (size_t)(n > 0 ? n : 1));
    if (!arr) return;
    for (int i = 0; i < n; i++) {
        const HubApp *app = hub_app_at(i);
        if (app && hub_app_matches(app, s->filter)) arr[s->nfilt++] = i;
    }
    s->filt = arr;
    int row = -1;
    if (keep_app >= 0) {
        for (int i = 0; i < s->nfilt; i++) if (s->filt[i] == keep_app) { row = i; break; }
    }
    if (row < 0 && s->nfilt > 0) row = (s->sel >= 0 && s->sel < s->nfilt) ? s->sel : 0;
    s->sel = row;
    if (s->nfilt <= 0) s->scroll = 0;
}

static void rescan_binaries(HubState *s, PuiApp *ui, int report)
{
    int keep = selected_app(s);
    for (int i = 0; i < hub_app_count() && i < HUB_MAX_APPS; i++) {
        const HubApp *app = hub_app_at(i);
        s->binaries[i][0] = '\0';
        s->ready[i] = app ? hub_binary_path(s->suite_root, app, s->binaries[i],
                                            sizeof(s->binaries[i])) : 0;
    }
    if (s->nfilt > 0 && s->filt) rebuild_filter(s, keep);
    if (ui) {
        hub_layout(s, ui);
        ensure_sel(s);
        hub_update_labels(s, ui);
        hub_update_status_right(s, ui);
        if (report)
            hub_status(ui, 3.0, "%d of %d apps ready under %.100s", ready_count(s), hub_app_count(),
                      s->suite_root);
        pui_mark_dirty(ui);
    }
}

static void filter_changed(HubState *s, PuiApp *ui)
{
    int keep = selected_app(s);
    rebuild_filter(s, keep);
    hub_layout(s, ui);
    ensure_sel(s);
    hub_update_status_right(s, ui);
    if (s->nfilt == 0)
        hub_status(ui, 2.5, "No apps match \"%.60s\"", s->filter);
    else
        hub_status(ui, 2.0, "%d of %d apps shown \xC2\xB7 %d ready", s->nfilt, hub_app_count(),
                   ready_count(s));
    pui_mark_dirty(ui);
}

static void add_recent(HubState *s, const char *path)
{
    if (!path || !path[0]) return;
    char item[HUB_PATH_MAX];
    snprintf(item, sizeof(item), "%.*s", (int)(sizeof(item) - 1), path);
    int found = -1;
    for (int i = 0; i < s->nrecents; i++) if (!strcmp(s->recents[i], item)) { found = i; break; }
    if (found == 0) return;
    if (found > 0) {
        memmove(&s->recents[1], &s->recents[0], sizeof(s->recents[0]) * (size_t)found);
        memcpy(s->recents[0], item, sizeof(s->recents[0]));
        return;
    }
    int n = s->nrecents < HUB_RECENT_MAX ? s->nrecents + 1 : HUB_RECENT_MAX;
    if (n > 1)
        memmove(&s->recents[1], &s->recents[0], sizeof(s->recents[0]) * (size_t)(n - 1));
    memcpy(s->recents[0], item, sizeof(s->recents[0]));
    s->nrecents = n;
}

static void set_file(HubState *s, const char *path, PuiApp *ui, int quiet)
{
    char full[HUB_PATH_MAX], src[HUB_PATH_MAX];
    snprintf(src, sizeof(src), "%.*s", (int)(sizeof(src) - 1), path ? path : "");
    if (pc_path_abs(src, full, sizeof(full)) != 0)
        snprintf(full, sizeof(full), "%s", src);
    pc_path_slashes(full);
    size_t n = strlen(full);
    while (n > 1 && full[n - 1] == '/') full[--n] = '\0';
    snprintf(s->file, sizeof(s->file), "%s", full);
    char stored[HUB_PATH_MAX];
    snprintf(stored, sizeof(stored), "%s", s->file);
    add_recent(s, stored);
    if (!quiet && ui) {
        int idx = selected_app(s);
        if (idx >= 0 && hub_app_at(idx) && !hub_app_at(idx)->accepts_file)
            hub_status(ui, 3.0, "File chosen \xC2\xB7 selected app takes no file argument");
        else
            hub_status(ui, 3.0, "File chosen: %.100s", pc_basename(s->file));
    }
    if (ui) pui_mark_dirty(ui);
}

static void launch_selected(HubState *s, PuiApp *ui)
{
    int idx = selected_app(s);
    if (idx < 0) {
        hub_status(ui, 2.2, "No app selected");
        return;
    }
    const HubApp *app = hub_app_at(idx);
    if (!app) return;
    if (!s->ready[idx]) {
        hub_status(ui, 4.0, "%s is not built under %.90s", app->name, s->suite_root);
        pui_mark_dirty(ui);
        return;
    }
    int pass_file = s->file[0] && app->accepts_file;
    char err[240] = "";
    if (hub_launch(s->binaries[idx], pass_file ? s->file : NULL, app->accepts_file, err, sizeof(err)) != 0) {
        hub_status(ui, 4.0, "Launch failed: %.140s", err[0] ? err : "could not start process");
        pui_mark_dirty(ui);
        return;
    }
    if (s->file[0] && !app->accepts_file)
        hub_status(ui, 3.2, "Launched %s \xC2\xB7 file not passed (app takes no file argument)", app->name);
    else if (pass_file)
        hub_status(ui, 3.2, "Launched %s with %.90s", app->name, pc_basename(s->file));
    else
        hub_status(ui, 3.2, "Launched %s", app->name);
    pui_mark_dirty(ui);
}

static void copy_command(HubState *s, PuiApp *ui)
{
    int idx = selected_app(s);
    if (idx < 0) { hub_status(ui, 2.2, "No app selected"); return; }
    const HubApp *app = hub_app_at(idx);
    char cmd[2400];
    hub_expected_command(s->binaries[idx], s->file, app ? app->accepts_file : 0, cmd, sizeof(cmd));
    if (x11_clipboard_set(cmd, strlen(cmd)) == 0) {
        if (s->ready[idx]) hub_status(ui, 2.4, "Copied launch command");
        else hub_status(ui, 2.8, "Copied launch command (app is not built)");
    } else {
        hub_status(ui, 2.4, "Clipboard unavailable");
    }
}

static void do_open_file(HubState *s, PuiApp *ui)
{
    char dir[HUB_PATH_MAX];
    if (s->file[0]) dirname_path(s->file, dir, sizeof(dir));
    else snprintf(dir, sizeof(dir), "%s", s->suite_root);
    if (!is_dir(dir)) snprintf(dir, sizeof(dir), "%s", s->suite_root);
    pui_picker_open(ui, "Choose a file to pass to the selected app", dir, PUI_PICK_OPEN, "",
                    open_file_cb);
}

static void open_file_cb(PuiApp *ui, char **paths, int count)
{
    HubState *s = (HubState *)ui->user;
    if (!s || count <= 0 || !paths || !paths[0]) return;
    set_file(s, paths[0], ui, 0);
}

static void cb_draw(PuiApp *ui)
{
    HubState *s = (HubState *)ui->user;
    if (s) hub_draw(s, ui);
}

static int in_rect(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)x < r.x + r.w &&
           (float)y >= r.y && (float)y < r.y + r.h;
}

static void cb_button(PuiApp *ui, int id)
{
    HubState *s = (HubState *)ui->user;
    if (!s) return;
    if (id == HUB_BTN_OPEN_FILE) do_open_file(s, ui);
    else if (id == HUB_BTN_LAUNCH) launch_selected(s, ui);
    else if (id == HUB_BTN_COPY) copy_command(s, ui);
}

static size_t u8_prev(const char *str, size_t pos)
{
    if (!str || pos == 0) return 0;
    pos--;
    while (pos > 0 && ((unsigned char)str[pos] & 0xC0u) == 0x80u) pos--;
    return pos;
}

static size_t u8_next(const char *str, size_t len, size_t pos)
{
    if (!str || pos >= len) return len;
    int adv = 1;
    pc_utf8_decode(str + pos, len - pos, &adv);
    if (adv < 1) adv = 1;
    if (pos + (size_t)adv > len) return len;
    return pos + (size_t)adv;
}

static void clear_filter(HubState *s, PuiApp *ui)
{
    s->filter[0] = '\0';
    s->filter_cursor = 0;
    s->filter_focus = 1;
    filter_changed(s, ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    HubState *s = (HubState *)ui->user;
    if (!s) return;
    hub_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (keysym == XK_Return || keysym == XK_KP_Enter) { launch_selected(s, ui); return; }
        if (k == 'o') { do_open_file(s, ui); return; }
        if (k == 'c') { copy_command(s, ui); return; }
        if (k == 'q') { pui_close(ui); return; }
        if (k == 'r') { rescan_binaries(s, ui, 1); return; }
        if (k == 'f') {
            s->filter_focus = 1;
            s->filter_cursor = strlen(s->filter);
            pui_mark_dirty(ui);
            return;
        }
    }
    if (keysym == XK_Escape) {
        if (s->filter_focus) {
            s->filter_focus = 0;
            pui_mark_dirty(ui);
            return;
        }
        if (s->filter[0]) {
            clear_filter(s, ui);
            s->filter_focus = 0;
            return;
        }
        if (s->file[0]) {
            s->file[0] = '\0';
            hub_status(ui, 2.2, "File cleared");
            pui_mark_dirty(ui);
        }
        return;
    }
    if (s->filter_focus) {
        size_t len = strlen(s->filter);
        if (s->filter_cursor > len) s->filter_cursor = len;
        if (keysym == XK_Return || keysym == XK_KP_Enter) {
            s->filter_focus = 0;
            launch_selected(s, ui);
            return;
        }
        if (keysym == XK_Tab) { s->filter_focus = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_Left) { s->filter_cursor = u8_prev(s->filter, s->filter_cursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Right) { s->filter_cursor = u8_next(s->filter, len, s->filter_cursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Home) { s->filter_cursor = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_End) { s->filter_cursor = len; pui_mark_dirty(ui); return; }
        if (keysym == XK_BackSpace) {
            if (s->filter_cursor > 0) {
                size_t prev = u8_prev(s->filter, s->filter_cursor);
                memmove(s->filter + prev, s->filter + s->filter_cursor, len - s->filter_cursor + 1u);
                s->filter_cursor = prev;
                filter_changed(s, ui);
            }
            return;
        }
        if (keysym == XK_Delete) {
            if (s->filter_cursor < len) {
                size_t next = u8_next(s->filter, len, s->filter_cursor);
                memmove(s->filter + s->filter_cursor, s->filter + next, len - next + 1u);
                filter_changed(s, ui);
            }
            return;
        }
        if (keysym == XK_Up || keysym == XK_Down || keysym == XK_PageUp || keysym == XK_PageDown) {
            s->filter_focus = 0;
        } else {
            if (ctrl) return;
            uint32_t cp = 0;
            if (keysym >= 0x20u && keysym <= 0x7Eu) cp = keysym;
            else if (keysym >= 0xA0u && keysym <= 0xFFu) cp = keysym;
            else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
            if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) {
                char enc[4];
                int n = pc_utf8_encode(cp, enc);
                if (n > 0 && len + (size_t)n < HUB_FILTER_MAX) {
                    memmove(s->filter + s->filter_cursor + (size_t)n,
                            s->filter + s->filter_cursor, len - s->filter_cursor + 1u);
                    memcpy(s->filter + s->filter_cursor, enc, (size_t)n);
                    s->filter_cursor += (size_t)n;
                    filter_changed(s, ui);
                }
            }
            return;
        }
    }
    if (keysym == XK_slash) {
        s->filter_focus = 1;
        s->filter_cursor = strlen(s->filter);
        pui_mark_dirty(ui);
        return;
    }
    int vis = s->L.vis_rows > 0 ? s->L.vis_rows : 1;
    if (s->nfilt <= 0) {
        if (keysym == XK_Return || keysym == XK_KP_Enter) {
            s->filter_focus = 1;
            s->filter_cursor = strlen(s->filter);
            pui_mark_dirty(ui);
        }
        return;
    }
    int old = s->sel;
    if (keysym == XK_Up) { if (s->sel > 0) s->sel--; }
    else if (keysym == XK_Down) { if (s->sel < s->nfilt - 1) s->sel++; }
    else if (keysym == XK_PageUp) { s->sel -= vis > 1 ? vis - 1 : 1; if (s->sel < 0) s->sel = 0; }
    else if (keysym == XK_PageDown) { s->sel += vis > 1 ? vis - 1 : 1; if (s->sel >= s->nfilt) s->sel = s->nfilt - 1; }
    else if (keysym == XK_Home) s->sel = 0;
    else if (keysym == XK_End) s->sel = s->nfilt - 1;
    else if (keysym == XK_Return || keysym == XK_KP_Enter) { launch_selected(s, ui); return; }
    else return;
    if (s->sel != old) {
        ensure_sel(s);
        pui_mark_dirty(ui);
    }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    HubState *s = (HubState *)ui->user;
    if (!s || button != 1) return;
    if (pui_modal_active(ui)) return;
    hub_layout(s, ui);
    HubLayout *L = &s->L;
    if (!in_rect(x, y, L->card)) return;
    if (in_rect(x, y, L->input_rect)) {
        s->filter_focus = 1;
        s->filter_cursor = strlen(s->filter);
        pui_mark_dirty(ui);
        return;
    }
    if (in_rect(x, y, L->r_clear)) {
        clear_filter(s, ui);
        return;
    }
    s->filter_focus = 0;
    if (in_rect(x, y, L->list_body)) {
        int row = (int)(((float)y - L->list_body.y) / L->row_h);
        if (row >= 0 && row < L->vis_rows) {
            int idx = s->scroll + row;
            if (idx >= 0 && idx < s->nfilt) {
                s->sel = idx;
                pui_mark_dirty(ui);
            }
        }
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    HubState *s = (HubState *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    if (ui && ui->user) pui_mark_dirty(ui);
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    HubState *s = (HubState *)ui->user;
    if (!s || pui_modal_active(ui)) return;
    hub_layout(s, ui);
    if (!in_rect(x, y, s->L.main_panel)) return;
    int vis = s->L.vis_rows > 0 ? s->L.vis_rows : 1;
    int maxs = s->nfilt > vis ? s->nfilt - vis : 0;
    s->scroll += delta > 0 ? -3 : 3;
    if (s->scroll < 0) s->scroll = 0;
    if (s->scroll > maxs) s->scroll = maxs;
    if (s->nfilt > 0) {
        if (s->sel < s->scroll) s->sel = s->scroll;
        if (s->sel >= s->scroll + vis) s->sel = s->scroll + vis - 1;
        if (s->sel >= s->nfilt) s->sel = s->nfilt - 1;
    }
    pui_mark_dirty(ui);
}

static void cb_resize(PuiApp *ui)
{
    HubState *s = (HubState *)ui->user;
    if (!s) return;
    hub_layout(s, ui);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* CLI / main                                                          */
/* ------------------------------------------------------------------ */

static void print_help(void)
{
    printf(
"prettyhub - launcher and dashboard for the prettysuite desktop apps\n"
"\n"
"Usage:\n"
"  prettyhub [options]                   GUI app hub\n"
"  prettyhub --list-apps [options]       list catalog entries and binary status\n"
"  prettyhub --launch APP [--file PATH]  launch one app and exit\n"
"\n"
"Options:\n"
"  --suite-root DIR          Suite root containing app directories/binaries\n"
"                            (default: discover from cwd/exe dir and parent)\n"
"  --filter TEXT             Initial app search (matches name, category, purpose)\n"
"  --select APP              Initial selected app id (e.g. mdpretty)\n"
"  --file PATH               Chosen file; passed to apps that accept one\n"
"  --list-apps               Headless: print one tab-separated line per matching\n"
"                            app: id, ready|missing, binary path, category, purpose\n"
"  --launch APP              Headless: start APP (with --file when accepted),\n"
"                            print the command and exit 0; errors exit 1\n"
"  --theme light|dark        GUI theme (default light, or saved preference)\n"
"  --config FILE             Settings file path (default: PRETTYHUB_CONFIG_DIR/settings.conf,\n"
"                            XDG_CONFIG_HOME/prettyhub/settings.conf, or HOME/.config/prettyhub/settings.conf)\n"
"  --no-config               Do not load or save persistent settings\n"
"  --show-settings           Headless: print config path, saved theme/select and recents\n"
"  --list-recents            Headless: print saved recent file paths, newest first\n"
"  --forget-recents          Headless: clear saved recent files and exit\n"
"  --width N, --height N     GUI/render size (default 1040x720, minimum 800x560)\n"
"  --render OUT.png          Render the current GUI state offscreen and exit\n"
"  --version, --help         Version / this help\n"
"\n"
"Catalog and discovery:\n"
"  The 20 desktop apps (mdpretty, editpretty, shrinkpretty, paintpretty,\n"
"  filepretty, diffpretty, hexpretty, searchpretty, dupretty, tablepretty,\n"
"  checksumpretty, logpretty, toppretty, sedpretty, jsonpretty, datepretty,\n"
"  bcpretty, netpretty, docpretty, slidepretty) are built into the catalog with a glyph, category and\n"
"  one-line purpose. Each app's binary is looked for under the suite root as\n"
"  <app>/<app>.exe, <app>.exe, <app>/<app> or <app> (Windows prefers .exe\n"
"  forms; Linux prefers extensionless forms). Missing binaries show 'missing'\n"
"  and cannot be launched; Ctrl+R rescans after building. prettybox (CLI) is\n"
"  not in the launch catalog in this version; run it from a terminal.\n"
"  Suite root defaults to the candidate (cwd, exe dir, parent of exe dir,\n"
"  parent of cwd) with the most known app binaries; --suite-root overrides.\n"
"  File passing: 12 apps accept one positional file (mdpretty, editpretty,\n"
"  shrinkpretty, paintpretty, hexpretty, tablepretty, checksumpretty,\n"
"  logpretty, sedpretty, jsonpretty, docpretty, slidepretty). Folder/two-path apps (filepretty,\n"
"  diffpretty, searchpretty, dupretty), toppretty, datepretty, bcpretty and\n"
"  netpretty launch without a file; a chosen file is ignored for them in the\n"
"  GUI (headless --launch with --file rejects that combination with exit 2).\n"
"\n"
"GUI:\n"
"  Topbar: Open File (Ctrl+O, picker), Launch (Enter, primary), Copy (Ctrl+C,\n"
"  copies the launch command). The filter field (/ or click) searches live;\n"
"  Enter in the field launches the selected app; Esc leaves the field, then\n"
"  clears the filter, then clears the chosen file. Up/Down/PageUp/PageDown/\n"
"  Home/End select; click a row; wheel scrolls; Ctrl+R rescans binaries.\n"
"  The Inspector shows the selected app's glyph/category/purpose, ready or\n"
"  missing status, binary path, launch command preview (quoted for shell\n"
"  display), file argument details (accepted or ignored), docs path\n"
"  (<suite-root>/<app>/README.md), session recent files and hints.\n"
"  Ctrl+Q or window close quits. Launching apps runs them detached. A real GUI\n"
"  session saves the current theme, selected app and up to 8 recent files to\n"
"  the settings file on exit and restores them next launch (--theme/--select\n"
"  override saved values for that run; --render is side-effect free). Recent\n"
"  files persist across sessions; --forget-recents clears them. --no-config\n"
"  disables all reading/writing. Prettybox mode launcher, clickable docs links,\n"
"  install/update status and OS Open-with association changes remain backlog.\n"
"\n"
"CLI exit codes: 0 success, 1 launch/runtime error, 2 bad usage.\n"
"Headless --launch rejects --filter/--select/--render and unknown apps (2),\n"
"missing binaries or files (1), and file args for apps that take none (2).\n");
}

static int parse_size_arg(const char *v, long long lo, long long hi, int *out)
{
    long long n = 0;
    if (pc_parse_i64(v, &n) != 0 || n < lo || n > hi) return -1;
    *out = (int)n;
    return 0;
}

static void app_free(HubState *s)
{
    if (!s) return;
    free(s->filt);
    s->filt = NULL;
}

int main(int argc, char **argv)
{
    const char *suite_arg = NULL;
    const char *filter_arg = NULL;
    const char *select_arg = NULL;
    const char *file_arg = NULL;
    const char *launch_arg = NULL;
    const char *config_arg = NULL;
    int list_apps = 0, no_config = 0, theme_set = 0;
    int show_settings = 0, list_recents = 0, forget_recents = 0;
    int dark = 0;
    const char *render_out = NULL;
    int width = 1040, height = 720;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("prettyhub 1.0\n"); return 0; }
        if (!strcmp(a, "--list-apps")) { list_apps = 1; continue; }
        if (!strcmp(a, "--no-config")) { no_config = 1; continue; }
        if (!strcmp(a, "--show-settings")) { show_settings = 1; continue; }
        if (!strcmp(a, "--list-recents")) { list_recents = 1; continue; }
        if (!strcmp(a, "--forget-recents")) { forget_recents = 1; continue; }
        if (!strcmp(a, "--suite-root") || !strcmp(a, "--filter") || !strcmp(a, "--select") ||
            !strcmp(a, "--file") || !strcmp(a, "--launch") || !strcmp(a, "--theme") ||
            !strcmp(a, "--render") || !strcmp(a, "--width") || !strcmp(a, "--height") ||
            !strcmp(a, "--config")) {
            if (i + 1 >= argc) { fprintf(stderr, "prettyhub: %s needs a value\n", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--suite-root")) suite_arg = v;
            else if (!strcmp(a, "--filter")) filter_arg = v;
            else if (!strcmp(a, "--select")) select_arg = v;
            else if (!strcmp(a, "--file")) file_arg = v;
            else if (!strcmp(a, "--launch")) launch_arg = v;
            else if (!strcmp(a, "--config")) config_arg = v;
            else if (!strcmp(a, "--theme")) {
                theme_set = 1;
                if (!strcmp(v, "dark")) dark = 1;
                else if (!strcmp(v, "light")) dark = 0;
                else { fprintf(stderr, "prettyhub: --theme must be light or dark\n"); return 2; }
            } else if (!strcmp(a, "--render")) render_out = v;
            else if (!strcmp(a, "--width")) {
                if (parse_size_arg(v, 800, 8192, &width) != 0) {
                    fprintf(stderr, "prettyhub: --width must be 800..8192\n"); return 2;
                }
            } else if (!strcmp(a, "--height")) {
                if (parse_size_arg(v, 560, 8192, &height) != 0) {
                    fprintf(stderr, "prettyhub: --height must be 560..8192\n"); return 2;
                }
            }
            continue;
        }
        if (!strncmp(a, "--suite-root=", 13)) { suite_arg = a + 13; continue; }
        if (!strncmp(a, "--filter=", 9)) { filter_arg = a + 9; continue; }
        if (!strncmp(a, "--select=", 9)) { select_arg = a + 9; continue; }
        if (!strncmp(a, "--file=", 7)) { file_arg = a + 7; continue; }
        if (!strncmp(a, "--launch=", 9)) { launch_arg = a + 9; continue; }
        if (!strncmp(a, "--theme=", 8)) {
            theme_set = 1;
            if (!strcmp(a + 8, "dark")) dark = 1;
            else if (!strcmp(a + 8, "light")) dark = 0;
            else { fprintf(stderr, "prettyhub: --theme must be light or dark\n"); return 2; }
            continue;
        }
        if (!strncmp(a, "--config=", 9)) { config_arg = a + 9; continue; }
        if (!strncmp(a, "--render=", 9)) { render_out = a + 9; continue; }
        if (!strncmp(a, "--width=", 8)) {
            if (parse_size_arg(a + 8, 800, 8192, &width) != 0) {
                fprintf(stderr, "prettyhub: --width must be 800..8192\n"); return 2;
            }
            continue;
        }
        if (!strncmp(a, "--height=", 9)) {
            if (parse_size_arg(a + 9, 560, 8192, &height) != 0) {
                fprintf(stderr, "prettyhub: --height must be 560..8192\n"); return 2;
            }
            continue;
        }
        fprintf(stderr, "prettyhub: unexpected argument %s (try --help)\n", a);
        return 2;
    }
    if (filter_arg && strlen(filter_arg) >= HUB_FILTER_MAX) {
        fprintf(stderr, "prettyhub: filter is too long\n");
        return 2;
    }
    if (list_apps && launch_arg) {
        fprintf(stderr, "prettyhub: choose either --list-apps or --launch\n");
        return 2;
    }
    if (list_apps && (render_out || select_arg || file_arg)) {
        fprintf(stderr, "prettyhub: --list-apps cannot be combined with --render/--select/--file\n");
        return 2;
    }
    if (launch_arg && (render_out || select_arg || filter_arg)) {
        fprintf(stderr, "prettyhub: --launch cannot be combined with --filter/--select/--render\n");
        return 2;
    }
    if (suite_arg && !is_dir(suite_arg)) {
        fprintf(stderr, "prettyhub: suite root not found: %s\n", suite_arg);
        return 2;
    }
    if (no_config && config_arg) {
        fprintf(stderr, "prettyhub: --no-config cannot be combined with --config\n");
        return 2;
    }
    int mgmt = show_settings + list_recents + forget_recents;
    if (mgmt > 1) {
        fprintf(stderr, "prettyhub: choose only one of --show-settings/--list-recents/--forget-recents\n");
        return 2;
    }
    if (mgmt && (list_apps || launch_arg || render_out || file_arg || select_arg || filter_arg || suite_arg || theme_set || width != 1040 || height != 720)) {
        fprintf(stderr, "prettyhub: settings commands cannot be combined with app/launch/render options\n");
        return 2;
    }
    HubSettings cfg;
    hub_settings_init(&cfg);
    char cfg_path[HUB_SETTINGS_PATH_MAX] = "";
    int cfg_on = 0;
    if (!no_config) {
        if (config_arg) {
            if (!config_arg[0] || strlen(config_arg) >= sizeof(cfg_path)) {
                fprintf(stderr, "prettyhub: invalid --config path\n");
                return 2;
            }
            snprintf(cfg_path, sizeof(cfg_path), "%s", config_arg);
            cfg_on = 1;
        } else if (hub_config_default_path(cfg_path, sizeof(cfg_path)) == 0) cfg_on = 1;
        if (cfg_on) hub_settings_load(cfg_path, &cfg);
    }
    if (show_settings) {
        printf("config=%s\n", cfg_on ? cfg_path : "(disabled)");
        printf("theme=%s\n", cfg.theme[0] ? cfg.theme : "light");
        printf("select=%s\n", cfg.select_id);
        for (int i = 0; i < cfg.nrecents; i++) printf("recent=%s\n", cfg.recents[i]);
        return 0;
    }
    if (list_recents) {
        for (int i = 0; i < cfg.nrecents; i++) printf("%s\n", cfg.recents[i]);
        return 0;
    }
    if (forget_recents) {
        if (!cfg_on) { fprintf(stderr, "prettyhub: no config location available\n"); return 1; }
        cfg.nrecents = 0;
        char ferr[200] = "";
        if (hub_settings_save(cfg_path, &cfg, ferr, sizeof(ferr)) != 0) {
            fprintf(stderr, "prettyhub: cannot clear recents: %s\n", ferr[0] ? ferr : "write failed");
            return 1;
        }
        printf("recents cleared\n");
        return 0;
    }
    if (!theme_set && !strcmp(cfg.theme, "dark")) dark = 1;
    char root[HUB_PATH_MAX];
    int found = 0;
    hub_default_suite_root(suite_arg, argv[0], root, sizeof(root), &found);

    if (list_apps) {
        for (int i = 0; i < hub_app_count(); i++) {
            const HubApp *app = hub_app_at(i);
            if (!hub_app_matches(app, filter_arg)) continue;
            char bin[HUB_PATH_MAX];
            int ok = hub_binary_path(root, app, bin, sizeof(bin));
            printf("%s\t%s\t%s\t%s\t%s\n", app->id, ok ? "ready" : "missing", bin,
                   app->category, app->purpose);
        }
        return 0;
    }
    if (launch_arg) {
        int idx = hub_find_app(launch_arg);
        if (idx < 0) {
            fprintf(stderr, "prettyhub: unknown app '%s'\n", launch_arg);
            return 2;
        }
        const HubApp *app = hub_app_at(idx);
        char file_full[HUB_PATH_MAX] = "";
        if (file_arg) {
            if (!app->accepts_file) {
                fprintf(stderr, "prettyhub: %s does not accept a file argument\n", app->id);
                return 2;
            }
            if (!is_regular(file_arg)) {
                fprintf(stderr, "prettyhub: file not found: %s\n", file_arg);
                return 1;
            }
            if (pc_path_abs(file_arg, file_full, sizeof(file_full)) != 0)
                snprintf(file_full, sizeof(file_full), "%s", file_arg);
            pc_path_slashes(file_full);
        }
        char bin[HUB_PATH_MAX];
        if (!hub_binary_path(root, app, bin, sizeof(bin))) {
            fprintf(stderr, "prettyhub: %s binary not found under %s\n", app->id, root);
            return 1;
        }
        char err[240] = "";
        if (hub_launch(bin, file_full[0] ? file_full : NULL, app->accepts_file, err, sizeof(err)) != 0) {
            fprintf(stderr, "prettyhub: launch failed: %s\n", err[0] ? err : "could not start process");
            return 1;
        }
        char cmd[2400];
        hub_expected_command(bin, file_full, app->accepts_file, cmd, sizeof(cmd));
        printf("launched %s\n", cmd);
        return 0;
    }

    int select_idx = -1, select_strict = 0;
    if (select_arg) {
        select_idx = hub_find_app(select_arg);
        if (select_idx < 0) {
            fprintf(stderr, "prettyhub: unknown app '%s'\n", select_arg);
            return 2;
        }
        select_strict = 1;
    } else if (cfg.select_id[0]) {
        select_idx = hub_find_app(cfg.select_id);
    }
    char file_full[HUB_PATH_MAX] = "";
    if (file_arg) {
        if (!file_arg[0] || !is_regular(file_arg)) {
            fprintf(stderr, "prettyhub: file not found: %s\n", file_arg);
            return 2;
        }
        if (pc_path_abs(file_arg, file_full, sizeof(file_full)) != 0)
            snprintf(file_full, sizeof(file_full), "%s", file_arg);
        pc_path_slashes(file_full);
    }

    HubState *s = (HubState *)calloc(1, sizeof(HubState));
    if (!s) { fprintf(stderr, "prettyhub: out of memory\n"); return 1; }
    snprintf(s->suite_root, sizeof(s->suite_root), "%s", root);
    s->dark = dark;
    for (int i = 0; i < cfg.nrecents && i < HUB_RECENT_MAX; i++)
        snprintf(s->recents[i], sizeof(s->recents[i]), "%s", cfg.recents[i]);
    s->nrecents = cfg.nrecents < HUB_RECENT_MAX ? cfg.nrecents : HUB_RECENT_MAX;
    s->sel = -1;
    s->filter_focus = 0;
    if (filter_arg) {
        snprintf(s->filter, sizeof(s->filter), "%s", filter_arg);
        s->filter_cursor = strlen(s->filter);
    }
    rescan_binaries(s, NULL, 0);
    rebuild_filter(s, -1);
    if (select_idx >= 0) {
        int row = -1;
        for (int i = 0; i < s->nfilt; i++) if (s->filt[i] == select_idx) { row = i; break; }
        if (row < 0 && select_strict) {
            fprintf(stderr, "prettyhub: selected app '%s' is hidden by the filter\n", select_arg);
            app_free(s); free(s);
            return 2;
        }
        if (row >= 0) s->sel = row;
    }
    if (file_full[0]) set_file(s, file_full, NULL, 1);

    if (font_init(NULL) != 0) {
        fprintf(stderr, "prettyhub: could not load fonts\n");
        app_free(s); free(s);
        return 1;
    }
    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "prettyhub";
    spec.brand_glyph = "ph";
    spec.width = width;
    spec.height = height;
    spec.min_width = 800;
    spec.min_height = 560;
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
    spec.on_button = cb_button;

    PuiApp ui;
    if (pui_app_init(&ui, &spec) != 0) {
        fprintf(stderr, "prettyhub: could not initialize UI\n");
        app_free(s); free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, HUB_BTN_OPEN_FILE, "Open File", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, HUB_BTN_LAUNCH, "Launch", "Enter", PUI_BTN_PRIMARY);
    pui_add_button(&ui, HUB_BTN_COPY, "Copy", "Ctrl+C", PUI_BTN_NORMAL);
    hub_layout(s, &ui);
    ensure_sel(s);
    hub_update_labels(s, &ui);
    hub_update_status_right(s, &ui);
    if (ready_count(s) == 0)
        hub_status(&ui, 4.0, "No app binaries found under %.110s \xC2\xB7 build apps or pass --suite-root",
                   s->suite_root);
    else
        hub_status(&ui, 4.0, "%d of %d apps ready under %.100s \xC2\xB7 Enter launches selected",
                   ready_count(s), hub_app_count(), s->suite_root);

    int rc = 0;
    if (render_out) {
        pui_mark_dirty(&ui);
        rc = pui_render_png(&ui, render_out) == 0 ? 0 : 1;
    } else {
        rc = pui_run(&ui);
    }
    /* Persist settings and recents after a real GUI session (not --render). */
    if (!render_out && cfg_on) {
        HubSettings out;
        hub_settings_init(&out);
        snprintf(out.theme, sizeof(out.theme), "%s", ui.dark ? "dark" : "light");
        int si = selected_app(s);
        const HubApp *sa = (si >= 0) ? hub_app_at(si) : NULL;
        if (sa) snprintf(out.select_id, sizeof(out.select_id), "%s", sa->id);
        out.nrecents = s->nrecents < HUB_SETTINGS_RECENT_MAX ? s->nrecents : HUB_SETTINGS_RECENT_MAX;
        for (int i = 0; i < out.nrecents; i++) snprintf(out.recents[i], sizeof(out.recents[i]), "%s", s->recents[i]);
        char serr[200] = "";
        if (hub_settings_save(cfg_path, &out, serr, sizeof(serr)) != 0)
            fprintf(stderr, "prettyhub: warning: could not save settings to %s: %s\n", cfg_path, serr[0] ? serr : "write failed");
    }
    pui_app_shutdown(&ui);
    app_free(s);
    free(s);
    font_shutdown();
    return rc;
}
