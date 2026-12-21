/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - netpretty drawing: toolbar, input row, socket table, HTTP response
 * viewer and the Connections/HTTP Inspector. */
#include "app.h"
#include "pc.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int in_rect(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)x < r.x + r.w &&
           (float)y >= r.y && (float)y < r.y + r.h;
}

static void panel_base(Canvas *c, const Theme *th, PuiRect r)
{
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 10.0f, th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 9.5f, 1.0f,
                          th->border, 0.9f);
}

static void clip_save(Canvas *c, int *x0, int *y0, int *x1, int *y1)
{
    *x0 = c->clip_x0; *y0 = c->clip_y0; *x1 = c->clip_x1; *y1 = c->clip_y1;
}

static void clip_restore(Canvas *c, int x0, int y0, int x1, int y1)
{
    canvas_set_clip(c, x0, y0, x1, y1);
}

static void draw_button(Canvas *c, PuiApp *ui, PuiRect r, const char *label, int active, int font_px)
{
    const Theme *th = ui->th;
    int hover = ui->mouse_inside && !pui_modal_active(ui) && in_rect(ui->mouse_x, ui->mouse_y, r);
    uint32_t fill, border, text;
    if (active) {
        fill = gfx_mix(th->button_bg, th->accent, th->dark ? 0.24f : 0.15f);
        border = th->accent;
        text = th->accent;
    } else {
        fill = hover ? th->button_hover : th->button_bg;
        border = th->button_border;
        text = th->ink;
    }
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 7.5f, fill, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 7.0f,
                          active ? 1.3f : 1.0f, border, active ? 0.9f : (hover ? 0.9f : 0.8f));
    float base = pui_centered_baseline(FONT_SANS_BOLD, font_px, r.y + r.h * 0.5f);
    float w = gfx_text_width(FONT_SANS_BOLD, font_px, label, strlen(label), 0.02f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, font_px, r.x + (r.w - w) * 0.5f, base, r.w - 6.0f,
                      text, 1.0f, 0.02f, label, strlen(label));
}

static float section_label(Canvas *c, const Theme *th, float x, float y, const char *label)
{
    gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, th->muted, 1.0f, label, strlen(label), 0.14f);
    return y + 15.0f;
}

static int draw_wrapped(Canvas *c, FontFace face, int px, float x, float y, float maxw,
                        float lineh, int max_lines, uint32_t color, const char *s, float alpha)
{
    if (!s || !s[0]) return 0;
    int lines = 0;
    const char *p = s;
    while (*p && lines < max_lines) {
        const char *line_start = p;
        const char *last_space = NULL;
        const char *q = p;
        while (*q) {
            if (*q == '\n') break;
            int adv = 1;
            pc_utf8_decode(q, strlen(q), &adv);
            if (adv < 1) adv = 1;
            const char *next = q + adv;
            if (gfx_text_width(face, px, line_start, (size_t)(next - line_start), 0.0f) > maxw) break;
            if (*q == ' ' || *q == '\t') last_space = q;
            q = next;
        }
        const char *line_end = q;
        const char *resume = q;
        if (*q == '\n') { line_end = q; resume = q + 1; }
        else if (*q) {
            if (last_space && last_space > line_start) { line_end = last_space; resume = last_space + 1; }
            else { line_end = q; resume = q; }
        }
        if (line_end == line_start && *q && *q != '\n') {
            int adv = 1;
            pc_utf8_decode(q, strlen(q), &adv);
            if (adv < 1) adv = 1;
            line_end = q + adv;
            resume = line_end;
        }
        if (line_end > line_start) {
            gfx_draw_text(c, face, px, x, y, color, alpha, line_start,
                          (size_t)(line_end - line_start), 0.0f);
            y += lineh;
            lines++;
        }
        p = resume;
        while (*p == ' ' || *p == '\t') p++;
    }
    if (*p && lines >= max_lines) {
        float endw = gfx_text_width(face, px, "\xE2\x80\xA6", 3, 0.0f);
        gfx_draw_text(c, face, px, x + maxw - endw, y - lineh, color, 0.85f, "\xE2\x80\xA6", 3, 0.0f);
    }
    return lines;
}

static float draw_help_lines(Canvas *c, float x, float y, float maxw, float bottom,
                             const char *const *lines, size_t n, uint32_t color)
{
    for (size_t i = 0; i < n; i++) {
        if (y + 13.0f > bottom) break;
        int nlines = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, color, lines[i], 0.95f);
        y += (float)nlines * 13.0f + 2.0f;
    }
    return y;
}

static void center_msg(Canvas *c, const Theme *th, PuiRect r, const char *title,
                       const char *l1, const char *l2)
{
    float total = 28.0f + 44.0f;
    float cy = r.y + (r.h - total) * 0.5f + 14.0f;
    if (cy < r.y + 20.0f) cy = r.y + 20.0f;
    float tw = gfx_text_width(FONT_SANS_BOLD, 14, title, strlen(title), 0.0f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 14, r.x + (r.w - tw) * 0.5f, cy, r.w - 20.0f,
                      th->ink, 1.0f, 0.0f, title, strlen(title));
    cy += 26.0f;
    if (l1) {
        float w = gfx_text_width(FONT_SANS, 11, l1, strlen(l1), 0.0f);
        pui_draw_text_fit(c, FONT_SANS, 11, r.x + (r.w - w) * 0.5f, cy, r.w - 24.0f,
                          th->muted, 0.96f, 0.0f, l1, strlen(l1));
        cy += 22.0f;
    }
    if (l2) {
        float w = gfx_text_width(FONT_SANS, 11, l2, strlen(l2), 0.0f);
        pui_draw_text_fit(c, FONT_SANS, 11, r.x + (r.w - w) * 0.5f, cy, r.w - 24.0f,
                          th->muted, 0.96f, 0.0f, l2, strlen(l2));
    }
}

static void draw_toolbar(NetApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    NetLayout *L = &s->L;
    int conn = s->view == NET_VIEW_CONN;
    draw_button(c, ui, L->r_conn, "Connections", conn, 10);
    draw_button(c, ui, L->r_http, "HTTP", !conn, 10);
    const char *hint = conn
        ? "Ctrl+R rescan \xC2\xB7 / filters \xC2\xB7 Enter row \xC2\xB7 Ctrl+C copy line"
        : "Enter fetches \xC2\xB7 GET default, HEAD prefix \xC2\xB7 plain http:// only";
    float left = L->r_http.x + L->r_http.w + 12.0f;
    float right = L->card.x + L->card.w - 12.0f;
    if (right - left >= 100.0f) {
        float base = pui_centered_baseline(FONT_SANS, 10, L->r_conn.y + 14.0f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static void draw_input(NetApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    NetLayout *L = &s->L;
    int conn = s->view == NET_VIEW_CONN;
    PuiRect q = L->input_rect;
    int focus = conn ? s->filter_focus : s->http_focus;
    const char *text = conn ? s->filter : s->http_input;
    size_t cur = conn ? s->filter_cursor : s->http_cursor;
    size_t len = strlen(text);
    if (cur > len) cur = len;
    gfx_fill_round_rect(c, q.x, q.y, q.w, q.h, 9.0f, th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, q.x + 0.5f, q.y + 0.5f, q.w - 1.0f, q.h - 1.0f, 8.5f,
                          focus ? 1.5f : 1.0f, focus ? th->accent : th->button_border,
                          focus ? 0.95f : 0.9f);
    float base = pui_centered_baseline(FONT_MONO, 11, q.y + q.h * 0.5f);
    float inner_x = q.x + 12.0f;
    float inner_w = q.w - 24.0f;
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(q.x + 3.0f), (int)floorf(q.y + 2.0f),
                    (int)ceilf(q.x + q.w - 3.0f), (int)ceilf(q.y + q.h - 2.0f));
    if (len == 0) {
        const char *ph = conn
            ? "Filter sockets \xE2\x80\xA6  process, port, address, state  (click or /)"
            : "URL \xE2\x80\xA6  http://host[:port]/path   or   HEAD http://host/path  (Enter)";
        gfx_draw_text(c, FONT_SANS, 10, inner_x, base, th->muted, 0.85f, ph, strlen(ph), 0.0f);
    } else {
        float pref = gfx_text_width(FONT_MONO, 11, text, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 8.0f) off = pref - (inner_w - 8.0f);
        gfx_draw_text(c, FONT_MONO, 11, inner_x - off, base, th->ink, 1.0f, text, len, 0.0f);
    }
    if (focus) {
        float pref = gfx_text_width(FONT_MONO, 11, text, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 8.0f) off = pref - (inner_w - 8.0f);
        float cx = inner_x + pref - off;
        if (cx < inner_x) cx = inner_x;
        if (cx > q.x + q.w - 8.0f) cx = q.x + q.w - 8.0f;
        gfx_fill_rect(c, cx, q.y + 8.0f, 1.5f, q.h - 16.0f, th->accent, 1.0f);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    draw_button(c, ui, L->r_clear, "Clear", 0, 10);
    draw_button(c, ui, L->r_action, conn ? "Refresh" : "Fetch", 1, 10);
}

static uint32_t state_color(const Theme *th, const char *state)
{
    if (!state) return th->muted;
    if (!strcmp(state, "LISTEN")) return th->accent;
    if (!strcmp(state, "ESTABLISHED")) return pui_color_ok(th);
    if (!strcmp(state, "UNCONN")) return th->muted;
    if (!strcmp(state, "TIME_WAIT") || !strcmp(state, "FIN_WAIT1") || !strcmp(state, "FIN_WAIT2") ||
        !strcmp(state, "CLOSE_WAIT") || !strcmp(state, "LAST_ACK") || !strcmp(state, "CLOSING"))
        return pui_color_warn(th);
    return th->ink_soft;
}

static void draw_connections_panel(NetApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    NetLayout *L = &s->L;
    PuiRect p = L->main_panel;
    panel_base(c, th, p);
    if (s->has_scan_err && s->socks.n == 0) {
        center_msg(c, th, p, "Cannot read socket table", s->scan_err,
                   "Use --proc-root DIR or check /proc/net/{tcp,tcp6,udp,udp6}.");
        return;
    }
    PuiRect h = L->conn_header;
    gfx_fill_round_rect(c, h.x, h.y, h.w, h.h, 6.0f, th->button_bg, 0.82f);
    float hb = pui_centered_baseline(FONT_SANS_BOLD, 9, h.y + h.h * 0.5f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, L->col_proto_x, hb, L->col_proto_w - 4.0f, th->muted,
                      0.98f, 0.05f, "PROTO", 5);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, L->col_local_x, hb, L->col_local_w - 4.0f, th->muted,
                      0.98f, 0.05f, "LOCAL", 5);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, L->col_remote_x, hb, L->col_remote_w - 4.0f, th->muted,
                      0.98f, 0.05f, "REMOTE", 6);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, L->col_state_x, hb, L->col_state_w - 4.0f, th->muted,
                      0.98f, 0.05f, "STATE", 5);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, L->col_proc_x, hb, L->col_proc_w - 4.0f, th->muted,
                      0.98f, 0.05f, "PID / PROCESS", 13);

    PuiRect body = L->conn_body;
    if (s->nfilt == 0) {
        if (s->socks.n == 0) {
            center_msg(c, th, p, "No sockets", "The socket table has no entries.",
                       "Use Ctrl+R or Refresh to rescan.");
        } else {
            char line[260];
            snprintf(line, sizeof(line), "No sockets match \"%.120s\".", s->filter);
            center_msg(c, th, p, "No matching sockets", line, "Esc or Clear removes the filter.");
        }
        return;
    }
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(body.x), (int)floorf(body.y), (int)ceilf(body.x + body.w),
                    (int)ceilf(body.y + body.h));
    int hover_row = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && in_rect(ui->mouse_x, ui->mouse_y, body)) {
        int row = (int)(((float)ui->mouse_y - body.y) / L->row_h);
        if (row >= 0 && row < L->vis_rows && s->conn_scroll + row < s->nfilt) hover_row = row;
    }
    for (int j = 0; j < L->vis_rows; j++) {
        int idx = s->conn_scroll + j;
        if (idx >= s->nfilt) break;
        int si = s->filt[idx];
        if (si < 0 || si >= s->socks.n) continue;
        const NetSocket *sk = &s->socks.v[si];
        float y = body.y + (float)j * L->row_h;
        int selected = idx == s->conn_sel;
        if (selected)
            gfx_fill_rect(c, body.x, y, body.w, L->row_h, th->accent_soft, 0.9f);
        else if (j == hover_row)
            gfx_fill_rect(c, body.x, y, body.w, L->row_h, th->button_hover, 0.4f);
        else if (j & 1)
            gfx_fill_rect(c, body.x, y, body.w, L->row_h, th->card, 0.25f);
        float base = pui_centered_baseline(FONT_MONO, 9, y + L->row_h * 0.5f);
        pui_draw_text_fit(c, FONT_MONO, 9, L->col_proto_x, base, L->col_proto_w - 4.0f,
                          selected ? th->ink : th->ink_soft, 1.0f, 0.0f, sk->proto, strlen(sk->proto));
        pui_draw_text_fit(c, FONT_MONO, 9, L->col_local_x, base, L->col_local_w - 4.0f,
                          selected ? th->ink : th->ink_soft, 1.0f, 0.0f, sk->local, strlen(sk->local));
        pui_draw_text_fit(c, FONT_MONO, 9, L->col_remote_x, base, L->col_remote_w - 4.0f,
                          selected ? th->ink : th->ink_soft, 1.0f, 0.0f, sk->remote, strlen(sk->remote));
        pui_draw_text_fit(c, FONT_MONO, 9, L->col_state_x, base, L->col_state_w - 4.0f,
                          state_color(th, sk->state), 1.0f, 0.0f, sk->state, strlen(sk->state));
        char proc[180];
        if (sk->pid >= 0 && sk->comm[0])
            snprintf(proc, sizeof(proc), "%d %s", sk->pid, sk->comm);
        else if (sk->pid >= 0)
            snprintf(proc, sizeof(proc), "%d", sk->pid);
        else
            snprintf(proc, sizeof(proc), "-");
        pui_draw_text_fit(c, FONT_MONO, 9, L->col_proc_x, base, L->col_proc_w - 4.0f,
                          selected ? th->ink : th->ink_soft, 1.0f, 0.0f, proc, strlen(proc));
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    if (L->vscroll_thumb.h > 0.0f) {
        gfx_fill_round_rect(c, L->vscroll_track.x + 2.0f, L->vscroll_track.y, 4.0f,
                            L->vscroll_track.h, 2.0f, th->border, 0.25f);
        gfx_fill_round_rect(c, L->vscroll_thumb.x, L->vscroll_thumb.y, L->vscroll_thumb.w,
                            L->vscroll_thumb.h, 2.5f, th->accent, 0.7f);
    }
}

static uint32_t status_color(const Theme *th, int code)
{
    if (code >= 200 && code < 300) return pui_color_ok(th);
    if (code >= 300 && code < 400) return pui_color_warn(th);
    if (code >= 400) return pui_color_error(th);
    return th->muted;
}

static void draw_http_panel(NetApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    NetLayout *L = &s->L;
    PuiRect p = L->main_panel;
    panel_base(c, th, p);
    if (s->http_err) {
        char sub[260];
        snprintf(sub, sizeof(sub), "Input: %.200s", s->http_input[0] ? s->http_input : "(empty)");
        center_msg(c, th, p, "Request failed", s->http_error, sub);
        return;
    }
    if (!s->have_resp) {
        center_msg(c, th, p, "No response yet",
                   "Enter an http:// URL above and press Fetch (Enter).",
                   "Example: GET http://127.0.0.1:8080/  \xC2\xB7  HEAD http://host/  \xC2\xB7  plain HTTP only");
        return;
    }
    PuiRect sm = L->http_summary;
    gfx_fill_round_rect(c, sm.x, sm.y, sm.w, sm.h, 8.0f, th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, sm.x + 0.5f, sm.y + 0.5f, sm.w - 1.0f, sm.h - 1.0f, 7.5f, 1.0f,
                          th->border, 0.9f);
    uint32_t sc = status_color(th, s->resp.status_code);
    char status[200];
    snprintf(status, sizeof(status), "HTTP/%s %d %s", s->resp.http_version,
             s->resp.status_code, s->resp.status_text);
    float sw = gfx_text_width(FONT_MONO, 10, status, strlen(status), 0.0f);
    PuiRect pill = { sm.x + 10.0f, sm.y + 7.0f, sw + 18.0f, 21.0f };
    if (pill.w > sm.w - 20.0f) pill.w = sm.w - 20.0f;
    gfx_fill_round_rect(c, pill.x, pill.y, pill.w, pill.h, 6.0f,
                        gfx_mix(th->table_alt, sc, th->dark ? 0.22f : 0.12f), 1.0f);
    gfx_stroke_round_rect(c, pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f, 5.5f,
                          1.0f, sc, 0.55f);
    float pb = pui_centered_baseline(FONT_MONO_BOLD, 10, pill.y + pill.h * 0.5f);
    pui_draw_text_fit(c, FONT_MONO_BOLD, 10, pill.x + 8.0f, pb, pill.w - 16.0f, sc, 1.0f, 0.0f,
                      status, strlen(status));
    char meta[700];
    snprintf(meta, sizeof(meta), "%.70s \xC2\xB7 %.0f ms \xC2\xB7 %s%s \xC2\xB7 headers %zu B \xC2\xB7 body %zu B%s",
             s->resp.method, s->resp.elapsed_ms,
             s->resp.resolved[0] ? s->resp.resolved : s->resp.host,
             s->resp.resolved_family ? (s->resp.resolved_family == 6 ? " (IPv6)" : " (IPv4)") : "",
             s->resp.header_len, s->resp.body_len, s->resp.truncated ? " \xC2\xB7 truncated" : "");
    pui_draw_text_fit(c, FONT_SANS, 9, sm.x + 12.0f, sm.y + 43.0f, sm.w - 24.0f, th->muted, 0.95f,
                      0.0f, meta, strlen(meta));
    PuiRect body = L->http_body;
    if (s->nhttp_lines == 0) {
        pui_draw_text_fit(c, FONT_SANS, 10, body.x, body.y + 18.0f, body.w, th->muted, 0.95f, 0.0f,
                          "(empty response)", 16);
        return;
    }
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(body.x), (int)floorf(body.y), (int)ceilf(body.x + body.w),
                    (int)ceilf(body.y + body.h));
    for (int j = 0; j < L->vis_rows; j++) {
        int idx = s->http_scroll + j;
        if (idx >= s->nhttp_lines) break;
        float y = body.y + (float)j * L->row_h;
        float base = pui_centered_baseline(FONT_MONO, 9, y + L->row_h * 0.5f);
        const char *line = s->resp.raw + s->http_off[idx];
        int len = s->http_len[idx];
        if (len == 0) continue;
        if (idx == 0) {
            pui_draw_text_fit(c, FONT_MONO_BOLD, 9, body.x, base, body.w, th->accent, 1.0f, 0.0f,
                              line, (size_t)len);
        } else if (idx < s->http_header_lines) {
            const char *colon = (const char *)memchr(line, ':', (size_t)len);
            if (colon) {
                int nl = (int)(colon - line);
                float nw = gfx_text_width(FONT_MONO, 9, line, (size_t)nl, 0.0f);
                if (nw > body.w * 0.45f) nw = body.w * 0.45f;
                pui_draw_text_fit(c, FONT_MONO_BOLD, 9, body.x, base, nw, th->ink, 1.0f, 0.0f,
                                  line, (size_t)nl);
                float vx = body.x + nw + 4.0f;
                if (vx < body.x + body.w - 10.0f)
                    pui_draw_text_fit(c, FONT_MONO, 9, vx, base, body.x + body.w - vx, th->ink_soft,
                                      1.0f, 0.0f, colon + 1, (size_t)(len - nl - 1));
            } else {
                pui_draw_text_fit(c, FONT_MONO, 9, body.x, base, body.w, th->ink_soft, 1.0f, 0.0f,
                                  line, (size_t)len);
            }
        } else {
            pui_draw_text_fit(c, FONT_MONO, 9, body.x, base, body.w, th->ink_soft, 1.0f, 0.0f,
                              line, (size_t)len);
        }
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    if (L->vscroll_thumb.h > 0.0f) {
        gfx_fill_round_rect(c, L->vscroll_track.x + 2.0f, L->vscroll_track.y, 4.0f,
                            L->vscroll_track.h, 2.0f, th->border, 0.25f);
        gfx_fill_round_rect(c, L->vscroll_thumb.x, L->vscroll_thumb.y, L->vscroll_thumb.w,
                            L->vscroll_thumb.h, 2.5f, th->accent, 0.7f);
    }
}

static void draw_conn_inspector(NetApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.insp_panel;
    panel_base(c, th, p);
    float x = p.x + 14.0f;
    float maxw = p.w - 28.0f;
    float y = p.y + 22.0f;
    float bottom = p.y + p.h - 10.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;
    char line[1200];
    if (s->has_scan_err && s->socks.n == 0) {
        y = section_label(c, th, x, y, "SCAN ERROR");
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 4, pui_color_error(th),
                             s->scan_err, 1.0f);
        y += (float)n * 13.0f + 8.0f;
    }
    int si = -1;
    if (s->filt && s->conn_sel >= 0 && s->conn_sel < s->nfilt) {
        si = s->filt[s->conn_sel];
        if (si < 0 || si >= s->socks.n) si = -1;
    }
    if (si >= 0) {
        const NetSocket *sk = &s->socks.v[si];
        y = section_label(c, th, x, y, "SELECTED SOCKET");
        snprintf(line, sizeof(line), "%s \xC2\xB7 %s", sk->proto, sk->state);
        pui_draw_text_fit(c, FONT_MONO_BOLD, 10, x, y, maxw, state_color(th, sk->state), 1.0f, 0.0f,
                          line, strlen(line));
        y += 17.0f;
        y = section_label(c, th, x, y, "LOCAL");
        int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->ink_soft, sk->local, 1.0f);
        y += (float)n * 13.0f + 3.0f;
        y = section_label(c, th, x, y, "REMOTE");
        n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->ink_soft, sk->remote, 1.0f);
        y += (float)n * 13.0f + 5.0f;
        y = section_label(c, th, x, y, "PROCESS");
        if (sk->pid >= 0) {
            snprintf(line, sizeof(line), "PID %d \xC2\xB7 %s", sk->pid, sk->comm[0] ? sk->comm : "(no name)");
            pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 1.0f, 0.0f, line, strlen(line));
        } else {
            const char *unk = "PID unknown (no matching fd/pid-inodes entry)";
            pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, unk, strlen(unk));
        }
        y += 15.0f;
        snprintf(line, sizeof(line), "UID %d \xC2\xB7 inode %lu", sk->uid, sk->inode);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
        y += 18.0f;
    }
    if (y + 30.0f < bottom) {
        y = section_label(c, th, x, y, "SCAN");
        snprintf(line, sizeof(line), "Proc root: %s", s->proc_root);
        int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->ink_soft, line, 1.0f);
        y += (float)n * 13.0f + 3.0f;
        int tcp = 0, udp = 0, listen = 0;
        for (int i = 0; i < s->socks.n; i++) {
            if (!strncmp(s->socks.v[i].proto, "tcp", 3)) tcp++;
            else udp++;
            if (!strcmp(s->socks.v[i].state, "LISTEN")) listen++;
        }
        snprintf(line, sizeof(line), "%d socket%s \xC2\xB7 %d TCP \xC2\xB7 %d UDP \xC2\xB7 %d listening \xC2\xB7 %d shown",
                 s->socks.n, s->socks.n == 1 ? "" : "s", tcp, udp, listen, s->nfilt);
        n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, th->muted, line, 0.95f);
        y += (float)n * 13.0f + 6.0f;
    }
    static const char *hints[] = {
        "Ctrl+R or Refresh rescans the socket table; selection stays on the same inode when possible.",
        "/ or click focuses the filter; typing filters live; Esc leaves, then clears.",
        "Up/Down/PageUp/PageDown/Home/End select; click a row; the wheel scrolls.",
        "Ctrl+C or Copy copies the selected line (proto local -> remote state pid comm).",
        "Raw /proc-derived data only: no packets are sent, captured or modified."
    };
    if (y + 30.0f < bottom) {
        y = section_label(c, th, x, y, "HINTS");
        draw_help_lines(c, x, y, maxw, bottom, hints, sizeof(hints) / sizeof(hints[0]), th->muted);
    }
}

static void draw_http_inspector(NetApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.insp_panel;
    panel_base(c, th, p);
    float x = p.x + 14.0f;
    float maxw = p.w - 28.0f;
    float y = p.y + 22.0f;
    float bottom = p.y + p.h - 10.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;
    char line[1200];
    if (s->http_err) {
        y = section_label(c, th, x, y, "ERROR");
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 4, pui_color_error(th),
                             s->http_error, 1.0f);
        y += (float)n * 13.0f + 6.0f;
        y = section_label(c, th, x, y, "INPUT");
        n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 3, th->ink_soft,
                         s->http_input[0] ? s->http_input : "(empty)", 1.0f);
        y += (float)n * 13.0f + 8.0f;
    } else if (s->have_resp) {
        y = section_label(c, th, x, y, "REQUEST");
        snprintf(line, sizeof(line), "%s %s", s->resp.method, s->resp.url);
        int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 4, th->ink_soft, line, 1.0f);
        y += (float)n * 13.0f + 3.0f;
        snprintf(line, sizeof(line), "Host %s:%d \xC2\xB7 path %.120s", s->resp.host, s->resp.port,
                 s->resp.path);
        n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, line, 0.95f);
        y += (float)n * 13.0f + 6.0f;
        y = section_label(c, th, x, y, "RESPONSE");
        snprintf(line, sizeof(line), "HTTP/%s %d %s", s->resp.http_version, s->resp.status_code,
                 s->resp.status_text);
        pui_draw_text_fit(c, FONT_MONO_BOLD, 10, x, y, maxw, status_color(th, s->resp.status_code),
                          1.0f, 0.0f, line, strlen(line));
        y += 16.0f;
        snprintf(line, sizeof(line), "Resolved: %s%s", s->resp.resolved[0] ? s->resp.resolved : s->resp.host,
                 s->resp.resolved_family == 6 ? " (IPv6)" : (s->resp.resolved_family == 4 ? " (IPv4)" : ""));
        n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->ink_soft, line, 1.0f);
        y += (float)n * 13.0f + 3.0f;
        snprintf(line, sizeof(line), "Elapsed %.1f ms \xC2\xB7 headers %zu B \xC2\xB7 body %zu B \xC2\xB7 raw %zu B",
                 s->resp.elapsed_ms, s->resp.header_len, s->resp.body_len, s->resp.raw_len);
        n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, line, 0.95f);
        y += (float)n * 13.0f + 3.0f;
        if (s->resp.content_type[0]) {
            snprintf(line, sizeof(line), "Content-Type: %.150s", s->resp.content_type);
            n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->muted, line, 1.0f);
            y += (float)n * 13.0f + 4.0f;
        }
        if (s->resp.truncated) {
            n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, pui_color_warn(th),
                             "Response exceeded 4 MiB and was truncated.", 1.0f);
            y += (float)n * 13.0f + 4.0f;
        }
        if (s->http_lines_capped) {
            n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, pui_color_warn(th),
                             "Display is limited to 20,000 lines; Copy still copies the full raw response.", 1.0f);
            y += (float)n * 13.0f + 4.0f;
        }
        n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, th->muted,
                         "The body is shown raw (chunked transfer framing is not decoded); redirects are not followed; Copy copies status line + headers + body.", 0.95f);
        y += (float)n * 13.0f + 8.0f;
    } else {
        y = section_label(c, th, x, y, "HTTP");
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 4, th->muted,
                             "Enter an http:// URL above and press Fetch (Enter). GET is the default; prefix HEAD for headers only. Only plain HTTP is supported (no HTTPS/TLS, proxies or redirect following).", 0.95f);
        y += (float)n * 13.0f + 8.0f;
    }
    static const char *hints[] = {
        "Enter or Fetch requests the URL; Ctrl+R or Refresh refetches it.",
        "Click the field, press Enter or / to focus it; Esc leaves, then clears input/error.",
        "Up/Down/PageUp/PageDown/Home/End scroll the response when the field is unfocused; the wheel also scrolls.",
        "Ctrl+C or Copy copies the full raw response (status line, headers and body).",
        "A 5-second connect/send/read timeout applies; any HTTP status (including 4xx/5xx) is a successful fetch.",
        "The request sends Host, User-Agent: netpretty/1.0, Accept: */* and Connection: close."
    };
    if (y + 30.0f < bottom) {
        y = section_label(c, th, x, y, "HINTS");
        draw_help_lines(c, x, y, maxw, bottom, hints, sizeof(hints) / sizeof(hints[0]), th->muted);
    }
}

void np_draw(NetApp *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    np_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_input(s, ui);
    if (s->view == NET_VIEW_CONN) {
        draw_connections_panel(s, ui);
        draw_conn_inspector(s, ui);
    } else {
        draw_http_panel(s, ui);
        draw_http_inspector(s, ui);
    }
}
