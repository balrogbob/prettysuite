/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - netpretty state, layout, socket scanning/filtering, HTTP fetching,
 * clipboard, input callbacks and CLI. */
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

static void scan_sockets(NetApp *s, PuiApp *ui, int preserve);
static void fetch_http(NetApp *s, PuiApp *ui);
static void do_copy(NetApp *s, PuiApp *ui);
static void switch_view(NetApp *s, PuiApp *ui, int view);
static void conn_ensure(NetApp *s);

void np_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

static void http_clear_lines(NetApp *s)
{
    free(s->http_off);
    free(s->http_len);
    s->http_off = NULL;
    s->http_len = NULL;
    s->nhttp_lines = 0;
    s->http_header_lines = 0;
    s->http_lines_capped = 0;
}

static void http_build_lines(NetApp *s)
{
    http_clear_lines(s);
    if (!s->have_resp || !s->resp.raw || s->resp.raw_len == 0) return;
    int cap = 0;
    size_t pos = 0;
    while (pos < s->resp.raw_len) {
        if (s->nhttp_lines >= NETP_HTTP_MAX_LINES) { s->http_lines_capped = 1; break; }
        size_t start = pos;
        const char *nl = (const char *)memchr(s->resp.raw + pos, '\n', s->resp.raw_len - pos);
        size_t end = nl ? (size_t)(nl - s->resp.raw) : s->resp.raw_len;
        size_t len = end - start;
        if (len > 0 && s->resp.raw[start + len - 1] == '\r') len--;
        if (s->nhttp_lines == cap) {
            int ncap = cap ? cap * 2 : 128;
            int *no = (int *)malloc(sizeof(int) * (size_t)ncap);
            int *nlen = (int *)malloc(sizeof(int) * (size_t)ncap);
            if (!no || !nlen) { free(no); free(nlen); break; }
            if (s->nhttp_lines > 0) {
                memcpy(no, s->http_off, sizeof(int) * (size_t)s->nhttp_lines);
                memcpy(nlen, s->http_len, sizeof(int) * (size_t)s->nhttp_lines);
            }
            free(s->http_off);
            free(s->http_len);
            s->http_off = no;
            s->http_len = nlen;
            cap = ncap;
        }
        s->http_off[s->nhttp_lines] = (int)start;
        s->http_len[s->nhttp_lines] = (int)len;
        s->nhttp_lines++;
        if (!nl) break;
        pos = end + 1;
    }
    int hc = 0;
    for (int i = 0; i < s->nhttp_lines; i++) {
        if ((size_t)s->http_off[i] < s->resp.header_len) hc = i + 1;
        else break;
    }
    s->http_header_lines = hc;
}

void np_update_labels(NetApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    int http = s->view == NET_VIEW_HTTP;
    pui_set_title(ui, "netpretty \xE2\x80\x94 %s", http ? "HTTP" : "Connections");
    pui_set_chip(ui, "%s", http ? "http" : "proc");
}

void np_update_status_right(NetApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    if (s->view == NET_VIEW_CONN) {
        pui_set_status_right(ui, "%d socket%s \xC2\xB7 %d shown", s->socks.n,
                             s->socks.n == 1 ? "" : "s", s->nfilt);
    } else if (s->http_err) {
        pui_set_status_right(ui, "request failed");
    } else if (s->have_resp) {
        pui_set_status_right(ui, "HTTP %d \xC2\xB7 %.0f ms", s->resp.status_code, s->resp.elapsed_ms);
    } else {
        pui_set_status_right(ui, "no response");
    }
}

/* ------------------------------------------------------------------ */
/* Connections state                                                   */
/* ------------------------------------------------------------------ */

static void rebuild_filter(NetApp *s, unsigned long keep_inode, int fallback_sel)
{
    free(s->filt);
    s->filt = NULL;
    s->nfilt = 0;
    if (s->socks.n > 0) {
        int *arr = (int *)malloc(sizeof(int) * (size_t)s->socks.n);
        if (!arr) return;
        for (int i = 0; i < s->socks.n; i++) {
            if (net_socket_matches(&s->socks.v[i], s->filter)) arr[s->nfilt++] = i;
        }
        s->filt = arr;
    }
    int sel = -1;
    if (keep_inode) {
        for (int i = 0; i < s->nfilt; i++) {
            if (s->socks.v[s->filt[i]].inode == keep_inode) { sel = i; break; }
        }
    }
    if (sel < 0 && s->nfilt > 0) {
        if (fallback_sel < 0) fallback_sel = 0;
        if (fallback_sel >= s->nfilt) fallback_sel = s->nfilt - 1;
        sel = fallback_sel;
    }
    s->conn_sel = sel;
}

static unsigned long selected_inode(const NetApp *s)
{
    if (!s->filt || s->conn_sel < 0 || s->conn_sel >= s->nfilt) return 0;
    int idx = s->filt[s->conn_sel];
    if (idx < 0 || idx >= s->socks.n) return 0;
    return s->socks.v[idx].inode;
}

static void scan_sockets(NetApp *s, PuiApp *ui, int preserve)
{
    unsigned long keep_inode = preserve ? selected_inode(s) : 0;
    int fallback = preserve ? s->conn_sel : 0;
    NetSocketList nl;
    net_socket_list_init(&nl);
    char err[240] = "";
    int rc = net_scan_sockets(s->proc_root, &nl, err, sizeof(err));
    net_socket_list_free(&s->socks);
    s->socks = nl;
    s->has_scan_err = rc != 0;
    if (rc != 0) snprintf(s->scan_err, sizeof(s->scan_err), "%.190s", err[0] ? err : "cannot read socket table");
    else s->scan_err[0] = '\0';
    rebuild_filter(s, keep_inode, fallback);
    np_layout(s, ui);
    conn_ensure(s);
    np_update_labels(s, ui);
    np_update_status_right(s, ui);
    if (rc != 0)
        np_status(ui, 4.0, "Scan failed: %.140s", s->scan_err);
    else
        np_status(ui, 3.0, "Scanned %.100s \xC2\xB7 %d socket%s", s->proc_root, s->socks.n,
                  s->socks.n == 1 ? "" : "s");
    pui_mark_dirty(ui);
}

static void conn_ensure(NetApp *s)
{
    int vis = s->L.vis_rows > 0 ? s->L.vis_rows : 1;
    if (s->nfilt <= 0) {
        s->conn_sel = -1;
        s->conn_scroll = 0;
        return;
    }
    if (s->conn_sel < 0) s->conn_sel = 0;
    if (s->conn_sel >= s->nfilt) s->conn_sel = s->nfilt - 1;
    if (s->conn_sel < s->conn_scroll) s->conn_scroll = s->conn_sel;
    if (s->conn_sel >= s->conn_scroll + vis) s->conn_scroll = s->conn_sel - vis + 1;
    int maxs = s->nfilt > vis ? s->nfilt - vis : 0;
    if (s->conn_scroll > maxs) s->conn_scroll = maxs;
    if (s->conn_scroll < 0) s->conn_scroll = 0;
}

static void filter_changed(NetApp *s, PuiApp *ui)
{
    unsigned long keep = selected_inode(s);
    rebuild_filter(s, keep, s->conn_sel);
    np_layout(s, ui);
    conn_ensure(s);
    np_update_status_right(s, ui);
    s->conn_scroll = 0;
    if (s->conn_sel >= 0) conn_ensure(s);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* HTTP state                                                          */
/* ------------------------------------------------------------------ */

static void fetch_http(NetApp *s, PuiApp *ui)
{
    s->http_focus = 0;
    NetHttpResponse nr;
    net_http_response_init(&nr);
    char err[300] = "";
    int rc = net_http_fetch(s->http_input, &nr, err, sizeof(err));
    if (rc != 0) {
        net_http_response_free(&s->resp);
        net_http_response_free(&nr);
        s->have_resp = 0;
        s->http_err = 1;
        snprintf(s->http_error, sizeof(s->http_error), "%.240s", err[0] ? err : "request failed");
        http_clear_lines(s);
        s->http_scroll = 0;
        np_layout(s, ui);
        np_update_status_right(s, ui);
        np_status(ui, 4.0, "Request failed: %.140s", s->http_error);
        pui_mark_dirty(ui);
        return;
    }
    net_http_response_free(&s->resp);
    s->resp = nr;
    s->have_resp = 1;
    s->http_err = 0;
    s->http_error[0] = '\0';
    http_build_lines(s);
    s->http_scroll = 0;
    np_layout(s, ui);
    np_update_status_right(s, ui);
    np_status(ui, 3.0, "HTTP %d %s \xC2\xB7 %.0f ms", s->resp.status_code, s->resp.status_text,
              s->resp.elapsed_ms);
    pui_mark_dirty(ui);
}

static void clip_copy(PuiApp *ui, const char *text, size_t len, const char *what)
{
    if (x11_clipboard_set(text ? text : "", text ? len : 0) == 0)
        np_status(ui, 2.2, "Copied %s", what);
    else
        np_status(ui, 2.4, "Clipboard unavailable");
}

static void do_copy(NetApp *s, PuiApp *ui)
{
    if (s->view == NET_VIEW_CONN) {
        if (!s->filt || s->conn_sel < 0 || s->conn_sel >= s->nfilt) {
            np_status(ui, 2.2, "No socket selected");
            return;
        }
        int idx = s->filt[s->conn_sel];
        if (idx < 0 || idx >= s->socks.n) return;
        char line[512];
        net_socket_format(&s->socks.v[idx], line, sizeof(line));
        clip_copy(ui, line, strlen(line), "socket line");
    } else {
        if (s->http_err) { np_status(ui, 2.2, "No response to copy"); return; }
        if (!s->have_resp || !s->resp.raw) { np_status(ui, 2.2, "No response to copy"); return; }
        clip_copy(ui, s->resp.raw, s->resp.raw_len, "response (headers + body)");
    }
}

static void switch_view(NetApp *s, PuiApp *ui, int view)
{
    s->view = view;
    s->http_focus = 0;
    s->filter_focus = 0;
    if (view == NET_VIEW_HTTP) {
        s->http_focus = 1;
        s->http_cursor = strlen(s->http_input);
    }
    np_layout(s, ui);
    if (view == NET_VIEW_CONN) conn_ensure(s);
    np_update_labels(s, ui);
    np_update_status_right(s, ui);
    if (view == NET_VIEW_CONN)
        np_status(ui, 2.8, "Connections \xC2\xB7 / or click to filter \xC2\xB7 Ctrl+R rescans");
    else
        np_status(ui, 2.8, "HTTP \xC2\xB7 Enter fetches \xC2\xB7 plain http:// only \xC2\xB7 HEAD prefix supported");
    pui_mark_dirty(ui);
}

static void refresh_current(NetApp *s, PuiApp *ui)
{
    if (s->view == NET_VIEW_CONN) scan_sockets(s, ui, 1);
    else fetch_http(s, ui);
}

/* ------------------------------------------------------------------ */
/* Layout                                                              */
/* ------------------------------------------------------------------ */

void np_layout(NetApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    NetLayout *L = &s->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    L->card = (PuiRect){ cx, cy, cw, ch };
    L->r_conn = (PuiRect){ cx + 12.0f, cy + 10.0f, 100.0f, 28.0f };
    L->r_http = (PuiRect){ L->r_conn.x + L->r_conn.w + 5.0f, cy + 10.0f, 64.0f, 28.0f };
    L->r_action = (PuiRect){ cx + cw - 12.0f - 84.0f, cy + 46.0f, 84.0f, 36.0f };
    L->r_clear = (PuiRect){ L->r_action.x - 6.0f - 64.0f, cy + 46.0f, 64.0f, 36.0f };
    float input_w = L->r_clear.x - 8.0f - (cx + 12.0f);
    if (input_w < 140.0f) input_w = 140.0f;
    L->input_rect = (PuiRect){ cx + 12.0f, cy + 46.0f, input_w, 36.0f };

    float top = cy + 92.0f;
    float bottom = cy + ch - 14.0f;
    float ph = bottom - top;
    if (ph < 140.0f) ph = 140.0f;
    float iw = cw >= 1100.0f ? 320.0f : 270.0f;
    float lw = cw - 24.0f - iw - 10.0f;
    if (lw < 360.0f) {
        lw = 360.0f;
        iw = cw - 24.0f - lw - 10.0f;
        if (iw < 200.0f) iw = 200.0f;
    }
    L->main_panel = (PuiRect){ cx + 12.0f, top, lw, ph };
    L->insp_panel = (PuiRect){ L->main_panel.x + lw + 10.0f, top, iw, ph };

    L->conn_header = (PuiRect){ L->main_panel.x + 8.0f, L->main_panel.y + 10.0f,
                                L->main_panel.w - 24.0f, 28.0f };
    float cb_y = L->conn_header.y + L->conn_header.h + 4.0f;
    float cb_h = L->main_panel.y + L->main_panel.h - 10.0f - cb_y;
    if (cb_h < 24.0f) cb_h = 24.0f;
    L->conn_body = (PuiRect){ L->main_panel.x + 8.0f, cb_y, L->main_panel.w - 24.0f, cb_h };
    L->col_proto_x = L->conn_body.x + 4.0f;
    L->col_proto_w = 48.0f;
    L->col_state_w = 92.0f;
    L->col_proc_w = 160.0f;
    L->col_proc_x = L->conn_body.x + L->conn_body.w - L->col_proc_w - 2.0f;
    L->col_state_x = L->col_proc_x - 8.0f - L->col_state_w;
    float mid_x = L->col_proto_x + L->col_proto_w + 8.0f;
    float mid_w = L->col_state_x - 8.0f - mid_x;
    if (mid_w < 80.0f) mid_w = 80.0f;
    L->col_local_x = mid_x;
    L->col_local_w = (mid_w - 8.0f) * 0.5f;
    L->col_remote_x = L->col_local_x + L->col_local_w + 8.0f;
    L->col_remote_w = mid_w - L->col_local_w - 8.0f;

    L->http_summary = (PuiRect){ L->main_panel.x + 10.0f, L->main_panel.y + 10.0f,
                                 L->main_panel.w - 24.0f, 54.0f };
    float hb_y = L->http_summary.y + L->http_summary.h + 10.0f;
    float hb_h = L->main_panel.y + L->main_panel.h - 10.0f - hb_y;
    if (hb_h < 24.0f) hb_h = 24.0f;
    L->http_body = (PuiRect){ L->main_panel.x + 10.0f, hb_y, L->main_panel.w - 28.0f, hb_h };

    if (s->view == NET_VIEW_CONN) {
        L->row_h = 24.0f;
        L->vis_rows = (int)(L->conn_body.h / L->row_h);
        if (L->vis_rows < 1) L->vis_rows = 1;
        L->vscroll_track = (PuiRect){ L->main_panel.x + L->main_panel.w - 12.0f,
                                      L->conn_body.y, 8.0f, L->conn_body.h };
        if (s->nfilt <= 0) s->conn_sel = -1;
        else {
            if (s->conn_sel < 0) s->conn_sel = 0;
            if (s->conn_sel >= s->nfilt) s->conn_sel = s->nfilt - 1;
        }
        int maxs = s->nfilt > L->vis_rows ? s->nfilt - L->vis_rows : 0;
        if (s->conn_scroll > maxs) s->conn_scroll = maxs;
        if (s->conn_scroll < 0) s->conn_scroll = 0;
        if (s->nfilt > L->vis_rows) {
            float th = L->conn_body.h * (float)L->vis_rows / (float)s->nfilt;
            if (th < 26.0f) th = 26.0f;
            float frac = maxs > 0 ? (float)s->conn_scroll / (float)maxs : 0.0f;
            L->vscroll_thumb = (PuiRect){ L->vscroll_track.x,
                                          L->vscroll_track.y + (L->conn_body.h - th) * frac,
                                          6.0f, th };
        } else {
            L->vscroll_thumb = (PuiRect){ 0, 0, 0, 0 };
        }
    } else {
        L->row_h = 16.0f;
        L->vis_rows = (int)(L->http_body.h / L->row_h);
        if (L->vis_rows < 1) L->vis_rows = 1;
        L->vscroll_track = (PuiRect){ L->main_panel.x + L->main_panel.w - 12.0f,
                                      L->http_body.y, 8.0f, L->http_body.h };
        int maxs = s->nhttp_lines > L->vis_rows ? s->nhttp_lines - L->vis_rows : 0;
        if (s->http_scroll > maxs) s->http_scroll = maxs;
        if (s->http_scroll < 0) s->http_scroll = 0;
        if (s->nhttp_lines > L->vis_rows) {
            float th = L->http_body.h * (float)L->vis_rows / (float)s->nhttp_lines;
            if (th < 26.0f) th = 26.0f;
            float frac = maxs > 0 ? (float)s->http_scroll / (float)maxs : 0.0f;
            L->vscroll_thumb = (PuiRect){ L->vscroll_track.x,
                                          L->vscroll_track.y + (L->http_body.h - th) * frac,
                                          6.0f, th };
        } else {
            L->vscroll_thumb = (PuiRect){ 0, 0, 0, 0 };
        }
    }
}

/* ------------------------------------------------------------------ */
/* Input callbacks                                                     */
/* ------------------------------------------------------------------ */

static void cb_draw(PuiApp *ui)
{
    NetApp *s = (NetApp *)ui->user;
    if (s) np_draw(s, ui);
}

static int in_rect(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)x < r.x + r.w &&
           (float)y >= r.y && (float)y < r.y + r.h;
}

static void cb_button(PuiApp *ui, int id)
{
    NetApp *s = (NetApp *)ui->user;
    if (!s) return;
    if (id == NET_BTN_REFRESH) refresh_current(s, ui);
    else if (id == NET_BTN_COPY) do_copy(s, ui);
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

static void clear_input_field(NetApp *s, PuiApp *ui)
{
    if (s->view == NET_VIEW_CONN) {
        s->filter[0] = '\0';
        s->filter_cursor = 0;
        s->filter_focus = 1;
        filter_changed(s, ui);
    } else {
        s->http_input[0] = '\0';
        s->http_cursor = 0;
        s->http_err = 0;
        s->http_error[0] = '\0';
        s->http_focus = 1;
        np_update_status_right(s, ui);
        pui_mark_dirty(ui);
    }
}

static void conn_scroll_to(NetApp *s, PuiApp *ui, int scroll)
{
    int vis = s->L.vis_rows > 0 ? s->L.vis_rows : 1;
    int maxs = s->nfilt > vis ? s->nfilt - vis : 0;
    if (scroll < 0) scroll = 0;
    if (scroll > maxs) scroll = maxs;
    s->conn_scroll = scroll;
    if (s->nfilt > 0) {
        if (s->conn_sel < s->conn_scroll) s->conn_sel = s->conn_scroll;
        if (s->conn_sel >= s->conn_scroll + vis) s->conn_sel = s->conn_scroll + vis - 1;
        if (s->conn_sel >= s->nfilt) s->conn_sel = s->nfilt - 1;
    }
    pui_mark_dirty(ui);
}

static void http_scroll_to(NetApp *s, PuiApp *ui, int scroll)
{
    int vis = s->L.vis_rows > 0 ? s->L.vis_rows : 1;
    int maxs = s->nhttp_lines > vis ? s->nhttp_lines - vis : 0;
    if (scroll < 0) scroll = 0;
    if (scroll > maxs) scroll = maxs;
    s->http_scroll = scroll;
    pui_mark_dirty(ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    NetApp *s = (NetApp *)ui->user;
    if (!s) return;
    np_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (k == 'r') { refresh_current(s, ui); return; }
        if (k == 'c') { do_copy(s, ui); return; }
        if (k == 'q') { pui_close(ui); return; }
        if (k == '1') { switch_view(s, ui, NET_VIEW_CONN); return; }
        if (k == '2') { switch_view(s, ui, NET_VIEW_HTTP); return; }
    }
    if (keysym == XK_Escape) {
        if (s->view == NET_VIEW_CONN) {
            if (s->filter_focus) { s->filter_focus = 0; pui_mark_dirty(ui); return; }
            if (s->filter[0]) {
                s->filter[0] = '\0';
                s->filter_cursor = 0;
                filter_changed(s, ui);
            }
            return;
        }
        if (s->http_focus) { s->http_focus = 0; pui_mark_dirty(ui); return; }
        if (s->http_input[0] || s->http_err) {
            s->http_input[0] = '\0';
            s->http_cursor = 0;
            s->http_err = 0;
            s->http_error[0] = '\0';
            np_update_status_right(s, ui);
            pui_mark_dirty(ui);
        }
        return;
    }

    if (s->view == NET_VIEW_CONN) {
        if (s->filter_focus) {
            size_t len = strlen(s->filter);
            if (s->filter_cursor > len) s->filter_cursor = len;
            if (keysym == XK_Return || keysym == XK_KP_Enter || keysym == XK_Tab) {
                s->filter_focus = 0;
                pui_mark_dirty(ui);
                return;
            }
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
                    if (n > 0 && len + (size_t)n < NETP_FILTER_MAX) {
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
        int old = s->conn_sel;
        if (keysym == XK_Up) { if (s->conn_sel > 0) s->conn_sel--; }
        else if (keysym == XK_Down) { if (s->conn_sel < s->nfilt - 1) s->conn_sel++; }
        else if (keysym == XK_PageUp) { s->conn_sel -= vis > 1 ? vis - 1 : 1; if (s->conn_sel < 0) s->conn_sel = 0; }
        else if (keysym == XK_PageDown) { s->conn_sel += vis > 1 ? vis - 1 : 1; if (s->conn_sel >= s->nfilt) s->conn_sel = s->nfilt - 1; }
        else if (keysym == XK_Home) s->conn_sel = 0;
        else if (keysym == XK_End) s->conn_sel = s->nfilt - 1;
        else if (keysym == XK_Return || keysym == XK_KP_Enter) {
            s->filter_focus = 1;
            s->filter_cursor = strlen(s->filter);
            pui_mark_dirty(ui);
            return;
        } else return;
        if (s->conn_sel != old) {
            conn_ensure(s);
            pui_mark_dirty(ui);
        }
        return;
    }

    /* HTTP view */
    if (s->http_focus) {
        size_t len = strlen(s->http_input);
        if (s->http_cursor > len) s->http_cursor = len;
        if (keysym == XK_Return || keysym == XK_KP_Enter) { fetch_http(s, ui); return; }
        if (keysym == XK_Tab) { s->http_focus = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_Left) { s->http_cursor = u8_prev(s->http_input, s->http_cursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Right) { s->http_cursor = u8_next(s->http_input, len, s->http_cursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Home) { s->http_cursor = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_End) { s->http_cursor = len; pui_mark_dirty(ui); return; }
        if (keysym == XK_BackSpace) {
            if (s->http_cursor > 0) {
                size_t prev = u8_prev(s->http_input, s->http_cursor);
                memmove(s->http_input + prev, s->http_input + s->http_cursor,
                        len - s->http_cursor + 1u);
                s->http_cursor = prev;
                pui_mark_dirty(ui);
            }
            return;
        }
        if (keysym == XK_Delete) {
            if (s->http_cursor < len) {
                size_t next = u8_next(s->http_input, len, s->http_cursor);
                memmove(s->http_input + s->http_cursor, s->http_input + next, len - next + 1u);
                pui_mark_dirty(ui);
            }
            return;
        }
        if (keysym == XK_Up || keysym == XK_Down || keysym == XK_PageUp || keysym == XK_PageDown) {
            s->http_focus = 0;
        } else {
            if (ctrl) return;
            uint32_t cp = 0;
            if (keysym >= 0x20u && keysym <= 0x7Eu) cp = keysym;
            else if (keysym >= 0xA0u && keysym <= 0xFFu) cp = keysym;
            else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
            if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) {
                char enc[4];
                int n = pc_utf8_encode(cp, enc);
                if (n > 0 && len + (size_t)n < NETP_URL_MAX) {
                    memmove(s->http_input + s->http_cursor + (size_t)n,
                            s->http_input + s->http_cursor, len - s->http_cursor + 1u);
                    memcpy(s->http_input + s->http_cursor, enc, (size_t)n);
                    s->http_cursor += (size_t)n;
                    pui_mark_dirty(ui);
                }
            }
            return;
        }
    }
    int vis = s->L.vis_rows > 0 ? s->L.vis_rows : 1;
    if (keysym == XK_Return || keysym == XK_KP_Enter || keysym == XK_slash) {
        s->http_focus = 1;
        s->http_cursor = strlen(s->http_input);
        pui_mark_dirty(ui);
        return;
    }
    if (keysym == XK_Up) http_scroll_to(s, ui, s->http_scroll - 1);
    else if (keysym == XK_Down) http_scroll_to(s, ui, s->http_scroll + 1);
    else if (keysym == XK_PageUp) http_scroll_to(s, ui, s->http_scroll - (vis > 1 ? vis - 1 : 1));
    else if (keysym == XK_PageDown) http_scroll_to(s, ui, s->http_scroll + (vis > 1 ? vis - 1 : 1));
    else if (keysym == XK_Home) http_scroll_to(s, ui, 0);
    else if (keysym == XK_End) http_scroll_to(s, ui, s->nhttp_lines);
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    NetApp *s = (NetApp *)ui->user;
    if (!s || button != 1) return;
    if (pui_modal_active(ui)) return;
    np_layout(s, ui);
    NetLayout *L = &s->L;
    if (!in_rect(x, y, L->card)) return;
    if (in_rect(x, y, L->r_conn)) { switch_view(s, ui, NET_VIEW_CONN); return; }
    if (in_rect(x, y, L->r_http)) { switch_view(s, ui, NET_VIEW_HTTP); return; }
    if (in_rect(x, y, L->input_rect)) {
        if (s->view == NET_VIEW_CONN) {
            s->filter_focus = 1;
            s->filter_cursor = strlen(s->filter);
        } else {
            s->http_focus = 1;
            s->http_cursor = strlen(s->http_input);
        }
        pui_mark_dirty(ui);
        return;
    }
    if (in_rect(x, y, L->r_clear)) { clear_input_field(s, ui); return; }
    if (in_rect(x, y, L->r_action)) { refresh_current(s, ui); return; }
    if (s->view == NET_VIEW_CONN) {
        s->filter_focus = 0;
        if (in_rect(x, y, L->conn_body)) {
            int row = (int)(((float)y - L->conn_body.y) / L->row_h);
            if (row >= 0 && row < L->vis_rows) {
                int idx = s->conn_scroll + row;
                if (idx >= 0 && idx < s->nfilt) {
                    s->conn_sel = idx;
                    pui_mark_dirty(ui);
                }
            }
        }
    } else {
        s->http_focus = 0;
        pui_mark_dirty(ui);
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    NetApp *s = (NetApp *)ui->user;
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
    NetApp *s = (NetApp *)ui->user;
    if (!s || pui_modal_active(ui)) return;
    np_layout(s, ui);
    if (!in_rect(x, y, s->L.main_panel)) return;
    if (s->view == NET_VIEW_CONN) conn_scroll_to(s, ui, s->conn_scroll + (delta > 0 ? -3 : 3));
    else http_scroll_to(s, ui, s->http_scroll + (delta > 0 ? -3 : 3));
}

static void cb_resize(PuiApp *ui)
{
    NetApp *s = (NetApp *)ui->user;
    if (!s) return;
    np_layout(s, ui);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* CLI / main                                                          */
/* ------------------------------------------------------------------ */

static void print_help(void)
{
    printf(
"netpretty - socket table viewer and plain-HTTP header/response inspector\n"
"\n"
"Usage:\n"
"  netpretty [options]                 GUI (starts in Connections)\n"
"  netpretty --list-sockets [options]  print filtered sockets and exit\n"
"  netpretty --headers URL             fetch URL and print status line + headers\n"
"  netpretty --fetch URL               fetch URL and print the body bytes\n"
"\n"
"Options:\n"
"  --list-sockets            Read <proc-root>/net/{tcp,tcp6,udp,udp6} and print\n"
"                            one line per socket: proto local -> remote state pid= comm=\n"
"  --headers URL             Print the raw header section (including blank line)\n"
"  --fetch URL               Print only the response body bytes (raw)\n"
"  --proc-root DIR           Procfs root for socket tables (default /proc)\n"
"  --filter TEXT             Initial Connections filter; also filters --list-sockets\n"
"  --view conn|http          Initial GUI view (default Connections; --url selects HTTP)\n"
"  --url URL                 Initial HTTP input, fetched at GUI startup\n"
"  --theme light|dark        GUI theme (default light)\n"
"  --width N, --height N     GUI/render size (default 1180x780, minimum 900x600)\n"
"  --render OUT.png          Render the current GUI state offscreen and exit\n"
"  --version, --help         Version / this help\n"
"\n"
"Connections:\n"
"  Parses Linux /proc/net/tcp, tcp6, udp and udp6. Local/remote addresses are\n"
"  decoded from the kernel hex format (IPv4, IPv6 with RFC 5952 compression);\n"
"  states are mapped (TCP LISTEN/ESTABLISHED/TIME_WAIT/..., UDP UNCONN/ESTABLISHED).\n"
"  Socket inodes are matched to PIDs/command names by scanning <proc-root>/<pid>/fd\n"
"  and comm; a fixture can provide <proc-root>/pid-inodes with lines\n"
"  'pid inode command'. Sockets are sorted by protocol (tcp, tcp6, udp, udp6),\n"
"  local address, remote address, PID and inode. Missing procfs files are errors\n"
"  when none of the four tables can be opened. The filter is a case-insensitive\n"
"  substring over the formatted line (proto/addresses/state/pid/comm).\n"
"  Raw socket data comes from the filesystem; no packets are sent or captured.\n"
"\n"
"HTTP (plain HTTP only; no TLS/HTTPS, proxies, cookies, or redirect following):\n"
"  Input: [GET|HEAD] http://host[:port]/path   (default GET, port 80, path /)\n"
"  The request sends Host, User-Agent: netpretty/1.0, Accept: */* and\n"
"  Connection: close. A nonblocking connect/send/read loop uses a 5-second\n"
"  overall timeout; responses are captured raw up to 4 MiB (truncation is\n"
"  reported). Headers and body are split at the first blank line; the body is\n"
"  not dechunked (Transfer-Encoding framing is shown as received), redirects\n"
"  are not followed, and any HTTP status is a successful fetch; only DNS,\n"
"  connect, timeout, I/O and protocol errors fail. --headers prints the raw\n"
"  header bytes; --fetch prints raw body bytes. GUI Copy copies headers+body.\n"
"  No DNS/ping diagnostic view is included in this version.\n"
"\n"
"GUI:\n"
"  Connections: / or click focuses the filter; typing filters live; Esc leaves\n"
"  then clears the filter. Up/Down/PageUp/PageDown/Home/End select sockets;\n"
"  click a row; wheel scrolls; Ctrl+R or Refresh rescans (selection is kept by\n"
"  inode when possible); Ctrl+C or Copy copies the selected formatted line.\n"
"  HTTP: clicking the field or switching to HTTP focuses the URL; Enter or\n"
"  Fetch requests it; Esc leaves then clears input/error; Up/Down/page/Home/End\n"
"  scroll the response when the field is unfocused, Enter or / refocuses it.\n"
"  Ctrl+R or Refresh refetches; Ctrl+C or Copy copies headers+body.\n"
"  Ctrl+1/Ctrl+2 or toolbar chips switch views (input focus differs by view).\n"
"  Ctrl+Q or window close quits. Nothing is written except --render PNGs.\n"
"  --list-sockets conflicts with GUI options and --headers/--fetch; --headers\n"
"  and --fetch conflict with each other and GUI options. Bad usage exits 2;\n"
"  network/scan errors in headless modes exit 1 with stderr messages.\n"
"CLI exit codes: 0 success, 1 error, 2 bad usage.\n");
}

static int parse_size_arg(const char *v, long long lo, long long hi, int *out)
{
    long long n = 0;
    if (pc_parse_i64(v, &n) != 0 || n < lo || n > hi) return -1;
    *out = (int)n;
    return 0;
}

static int parse_view_arg(const char *v)
{
    if (!strcmp(v, "conn")) return NET_VIEW_CONN;
    if (!strcmp(v, "http")) return NET_VIEW_HTTP;
    return -1;
}

static void app_free(NetApp *s)
{
    if (!s) return;
    net_socket_list_free(&s->socks);
    free(s->filt);
    s->filt = NULL;
    net_http_response_free(&s->resp);
    http_clear_lines(s);
}

int main(int argc, char **argv)
{
    int list_sockets = 0;
    const char *headers_url = NULL;
    const char *fetch_url = NULL;
    const char *url_arg = NULL;
    const char *filter_arg = NULL;
    const char *proc_arg = NULL;
    int view = NET_VIEW_CONN;
    int view_set = 0;
    int dark = 0;
    const char *render_out = NULL;
    int width = 1180, height = 780;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("netpretty 1.0\n"); return 0; }
        if (!strcmp(a, "--list-sockets")) { list_sockets = 1; continue; }
        if (!strcmp(a, "--proc-root") || !strcmp(a, "--filter") || !strcmp(a, "--view") ||
            !strcmp(a, "--url") || !strcmp(a, "--theme") || !strcmp(a, "--render") ||
            !strcmp(a, "--width") || !strcmp(a, "--height") || !strcmp(a, "--headers") ||
            !strcmp(a, "--fetch")) {
            if (i + 1 >= argc) { fprintf(stderr, "netpretty: %s needs a value\n", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--proc-root")) proc_arg = v;
            else if (!strcmp(a, "--filter")) filter_arg = v;
            else if (!strcmp(a, "--url")) url_arg = v;
            else if (!strcmp(a, "--headers")) headers_url = v;
            else if (!strcmp(a, "--fetch")) fetch_url = v;
            else if (!strcmp(a, "--view")) {
                view = parse_view_arg(v);
                if (view < 0) { fprintf(stderr, "netpretty: --view must be conn or http\n"); return 2; }
                view_set = 1;
            } else if (!strcmp(a, "--theme")) {
                if (!strcmp(v, "dark")) dark = 1;
                else if (!strcmp(v, "light")) dark = 0;
                else { fprintf(stderr, "netpretty: --theme must be light or dark\n"); return 2; }
            } else if (!strcmp(a, "--render")) render_out = v;
            else if (!strcmp(a, "--width")) {
                if (parse_size_arg(v, 900, 8192, &width) != 0) {
                    fprintf(stderr, "netpretty: --width must be 900..8192\n"); return 2;
                }
            } else if (!strcmp(a, "--height")) {
                if (parse_size_arg(v, 600, 8192, &height) != 0) {
                    fprintf(stderr, "netpretty: --height must be 600..8192\n"); return 2;
                }
            }
            continue;
        }
        if (!strncmp(a, "--proc-root=", 12)) { proc_arg = a + 12; continue; }
        if (!strncmp(a, "--filter=", 9)) { filter_arg = a + 9; continue; }
        if (!strncmp(a, "--url=", 6)) { url_arg = a + 6; continue; }
        if (!strncmp(a, "--headers=", 10)) { headers_url = a + 10; continue; }
        if (!strncmp(a, "--fetch=", 8)) { fetch_url = a + 8; continue; }
        if (!strncmp(a, "--view=", 7)) {
            view = parse_view_arg(a + 7);
            if (view < 0) { fprintf(stderr, "netpretty: --view must be conn or http\n"); return 2; }
            view_set = 1;
            continue;
        }
        if (!strncmp(a, "--theme=", 8)) {
            if (!strcmp(a + 8, "dark")) dark = 1;
            else if (!strcmp(a + 8, "light")) dark = 0;
            else { fprintf(stderr, "netpretty: --theme must be light or dark\n"); return 2; }
            continue;
        }
        if (!strncmp(a, "--render=", 9)) { render_out = a + 9; continue; }
        if (!strncmp(a, "--width=", 8)) {
            if (parse_size_arg(a + 8, 900, 8192, &width) != 0) {
                fprintf(stderr, "netpretty: --width must be 900..8192\n"); return 2;
            }
            continue;
        }
        if (!strncmp(a, "--height=", 9)) {
            if (parse_size_arg(a + 9, 600, 8192, &height) != 0) {
                fprintf(stderr, "netpretty: --height must be 600..8192\n"); return 2;
            }
            continue;
        }
        fprintf(stderr, "netpretty: unexpected argument %s (try --help)\n", a);
        return 2;
    }
    const char *proc_root = proc_arg ? proc_arg : "/proc";
    if (filter_arg && strlen(filter_arg) >= NETP_FILTER_MAX) {
        fprintf(stderr, "netpretty: filter is too long\n");
        return 2;
    }
    if (url_arg && strlen(url_arg) >= NETP_URL_MAX) {
        fprintf(stderr, "netpretty: URL is too long\n");
        return 2;
    }
    int headless_http = headers_url != NULL || fetch_url != NULL;
    if (headers_url && fetch_url) {
        fprintf(stderr, "netpretty: choose either --headers or --fetch\n");
        return 2;
    }
    if (list_sockets && headless_http) {
        fprintf(stderr, "netpretty: choose one of --list-sockets, --headers or --fetch\n");
        return 2;
    }
    if (list_sockets) {
        if (url_arg || view_set || render_out) {
            fprintf(stderr, "netpretty: --list-sockets cannot be combined with --url/--view/--render\n");
            return 2;
        }
    }
    if (headless_http) {
        if (url_arg || view_set || render_out || filter_arg) {
            fprintf(stderr, "netpretty: --headers/--fetch cannot be combined with --url/--view/--render/--filter\n");
            return 2;
        }
    }

    if (list_sockets) {
        NetSocketList sl;
        net_socket_list_init(&sl);
        char err[240] = "";
        int rc = net_scan_sockets(proc_root, &sl, err, sizeof(err));
        if (rc != 0) {
            fprintf(stderr, "netpretty: %s\n", err[0] ? err : "cannot scan sockets");
            net_socket_list_free(&sl);
            return 1;
        }
        for (int i = 0; i < sl.n; i++) {
            if (filter_arg && !net_socket_matches(&sl.v[i], filter_arg)) continue;
            char line[512];
            net_socket_format(&sl.v[i], line, sizeof(line));
            printf("%s\n", line);
        }
        net_socket_list_free(&sl);
        return 0;
    }
    if (headless_http) {
        const char *target = headers_url ? headers_url : fetch_url;
        NetHttpResponse r;
        net_http_response_init(&r);
        char err[300] = "";
        if (net_http_fetch(target, &r, err, sizeof(err)) != 0) {
            fprintf(stderr, "netpretty: %s\n", err[0] ? err : "request failed");
            net_http_response_free(&r);
            return 1;
        }
        if (headers_url) {
            if (r.header_len) fwrite(r.raw, 1, r.header_len, stdout);
        } else {
            if (r.body_len) fwrite(r.raw + r.header_len, 1, r.body_len, stdout);
        }
        net_http_response_free(&r);
        return 0;
    }

    NetApp *s = (NetApp *)calloc(1, sizeof(NetApp));
    if (!s) { fprintf(stderr, "netpretty: out of memory\n"); return 1; }
    snprintf(s->proc_root, sizeof(s->proc_root), "%s", proc_root);
    s->dark = dark;
    s->view = url_arg && !view_set ? NET_VIEW_HTTP : view;
    s->conn_sel = -1;
    if (filter_arg) {
        snprintf(s->filter, sizeof(s->filter), "%s", filter_arg);
        s->filter_cursor = strlen(s->filter);
    }
    if (url_arg) {
        snprintf(s->http_input, sizeof(s->http_input), "%s", url_arg);
        s->http_cursor = strlen(s->http_input);
    }
    s->http_focus = s->view == NET_VIEW_HTTP ? 1 : 0;
    s->filter_focus = 0;
    net_socket_list_init(&s->socks);
    net_http_response_init(&s->resp);
    {
        NetSocketList nl;
        net_socket_list_init(&nl);
        char err[240] = "";
        int rc = net_scan_sockets(s->proc_root, &nl, err, sizeof(err));
        net_socket_list_free(&s->socks);
        s->socks = nl;
        s->has_scan_err = rc != 0;
        if (rc != 0) snprintf(s->scan_err, sizeof(s->scan_err), "%.190s", err[0] ? err : "cannot read socket table");
        rebuild_filter(s, 0, 0);
    }

    if (font_init(NULL) != 0) {
        fprintf(stderr, "netpretty: could not load fonts\n");
        app_free(s); free(s);
        return 1;
    }
    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "netpretty";
    spec.brand_glyph = "np";
    spec.width = width;
    spec.height = height;
    spec.min_width = 900;
    spec.min_height = 600;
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
        fprintf(stderr, "netpretty: could not initialize UI\n");
        app_free(s); free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, NET_BTN_REFRESH, "Refresh", "Ctrl+R", PUI_BTN_NORMAL);
    pui_add_button(&ui, NET_BTN_COPY, "Copy", "Ctrl+C", PUI_BTN_PRIMARY);
    np_layout(s, &ui);
    conn_ensure(s);
    np_update_labels(s, &ui);
    np_update_status_right(s, &ui);
    if (url_arg) {
        fetch_http(s, &ui);
    } else if (s->view == NET_VIEW_CONN) {
        if (s->has_scan_err) np_status(&ui, 4.0, "Scan failed: %.140s", s->scan_err);
        else np_status(&ui, 3.0, "Scanned %.100s \xC2\xB7 %d socket%s", s->proc_root, s->socks.n,
                       s->socks.n == 1 ? "" : "s");
    } else {
        np_status(&ui, 3.0, "Enter an http:// URL \xE2\x80\x94 GET is default; prefix HEAD for headers only");
    }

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
