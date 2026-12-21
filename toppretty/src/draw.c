/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - toppretty drawing: toolbar/chips, filter field, sortable process
 * list with tree indentation, system/process Inspector and states. */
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

static void draw_button(Canvas *c, PuiApp *ui, PuiRect r, const char *label, int enabled,
                        int active, int danger, int font_px)
{
    const Theme *th = ui->th;
    int hover = enabled && ui->mouse_inside && !pui_modal_active(ui) &&
                in_rect(ui->mouse_x, ui->mouse_y, r);
    uint32_t errc = pui_color_error(th);
    uint32_t fill, border, text;
    float alpha = enabled ? 1.0f : 0.45f;
    if (danger) {
        fill = hover ? gfx_mix(th->button_bg, errc, 0.14f) : th->button_bg;
        border = enabled ? gfx_mix(th->button_border, errc, 0.65f) : th->button_border;
        text = enabled ? errc : th->muted;
    } else if (active) {
        fill = th->accent_soft;
        border = th->accent;
        text = th->accent;
    } else {
        fill = hover ? th->button_hover : th->button_bg;
        border = th->button_border;
        text = enabled ? th->ink : th->muted;
    }
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 7.5f, fill, enabled ? 1.0f : 0.55f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 7.0f, 1.0f,
                          border, active ? 0.9f : (enabled ? 0.95f : 0.45f));
    float base = pui_centered_baseline(FONT_SANS_BOLD, font_px, r.y + r.h * 0.5f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, font_px, r.x + 5.0f, base, r.w - 10.0f, text,
                      alpha, 0.02f, label, strlen(label));
}

static void draw_toolbar(TopApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    TopLayout *L = &s->L;
    int can_sig = s->model.proc_ok && s->model.can_signal && s->sel >= 0 && s->sel < s->nrows;
    draw_button(c, ui, L->r_tree, "Tree", 1, s->tree, 0, 10);
    draw_button(c, ui, L->r_term, "TERM", can_sig, 0, 1, 10);
    draw_button(c, ui, L->r_kill, "KILL", can_sig, 0, 1, 10);
    draw_button(c, ui, L->r_hup, "HUP", can_sig, 0, 0, 10);
    draw_button(c, ui, L->r_int, "INT", can_sig, 0, 0, 10);
    float left = L->r_int.x + L->r_int.w + 12.0f;
    float right = L->card.x + L->card.w - 12.0f;
    if (right - left >= 100.0f) {
        const char *hint = "Click headers to sort \xC2\xB7 signals confirm first \xC2\xB7 / filters";
        float base = pui_centered_baseline(FONT_SANS, 10, L->r_tree.y + 14.0f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static void draw_query(TopApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    TopLayout *L = &s->L;
    PuiRect q = L->query_rect;
    gfx_fill_round_rect(c, q.x, q.y, q.w, q.h, 8.0f, th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, q.x + 0.5f, q.y + 0.5f, q.w - 1.0f, q.h - 1.0f, 7.5f,
                          s->filter_focus ? 1.5f : 1.0f,
                          s->filter_focus ? th->accent : th->button_border,
                          s->filter_focus ? 0.95f : 0.9f);
    float base = pui_centered_baseline(FONT_MONO, 10, q.y + q.h * 0.5f);
    float inner_x = q.x + 10.0f;
    float inner_w = q.w - 20.0f;
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(q.x + 3.0f), (int)floorf(q.y + 2.0f),
                    (int)ceilf(q.x + q.w - 3.0f), (int)ceilf(q.y + q.h - 2.0f));
    const char *qtext = s->filter;
    size_t qlen = strlen(qtext);
    size_t cur = s->fcursor > qlen ? qlen : s->fcursor;
    if (qlen == 0) {
        const char *ph = "Filter processes\xE2\x80\xA6  PID, user, name or command  (/ or Ctrl+F)";
        gfx_draw_text(c, FONT_SANS, 10, inner_x, base, th->muted, 0.85f, ph, strlen(ph), 0.0f);
    } else {
        float pref = gfx_text_width(FONT_MONO, 10, qtext, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 6.0f) off = pref - (inner_w - 6.0f);
        gfx_draw_text(c, FONT_MONO, 10, inner_x - off, base, th->ink, 1.0f, qtext, qlen, 0.0f);
    }
    if (s->filter_focus) {
        float pref = gfx_text_width(FONT_MONO, 10, qtext, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 6.0f) off = pref - (inner_w - 6.0f);
        float cx = inner_x + pref - off;
        if (cx < inner_x) cx = inner_x;
        if (cx > q.x + q.w - 8.0f) cx = q.x + q.w - 8.0f;
        gfx_fill_rect(c, cx, q.y + 7.0f, 1.5f, q.h - 14.0f, th->accent, 1.0f);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    draw_button(c, ui, L->r_clear_filter, "Clear",
                s->filter[0] != '\0' || s->filter_focus, 0, 0, 9);
}

static const char *state_name(char st)
{
    switch (st) {
    case 'R': return "Running";
    case 'S': return "Sleeping";
    case 'D': return "Disk sleep";
    case 'Z': return "Zombie";
    case 'T': return "Stopped";
    case 't': return "Tracing";
    case 'I': return "Idle";
    case 'X': return "Dead";
    default: return "Unknown";
    }
}

static uint32_t pct_color(const Theme *th, double v)
{
    if (v >= 50.0) return pui_color_error(th);
    if (v >= 10.0) return pui_color_warn(th);
    return th->ink_soft;
}

static void draw_bar(Canvas *c, const Theme *th, float x, float y, float w, float frac,
                     uint32_t color)
{
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    gfx_fill_round_rect(c, x, y, w, 6.0f, 3.0f, th->border, 0.28f);
    if (frac > 0.002f) {
        float fw = w * frac;
        if (fw < 4.0f) fw = 4.0f;
        if (fw > w) fw = w;
        gfx_fill_round_rect(c, x, y, fw, 6.0f, 3.0f, color, 0.9f);
    }
}

static void draw_header_label(Canvas *c, const Theme *th, PuiRect r, const char *label,
                              int active, int desc, int align_right)
{
    char buf[64];
    if (r.w < 20.0f) return;
    if (active) snprintf(buf, sizeof(buf), "%s %s", label, desc ? "v" : "^");
    else snprintf(buf, sizeof(buf), "%s", label);
    float base = pui_centered_baseline(FONT_SANS_BOLD, 9, r.y + r.h * 0.5f);
    uint32_t col = active ? th->accent : th->muted;
    if (align_right)
        pui_draw_text_right(c, FONT_SANS_BOLD, 9, r.x + r.w - 3.0f, base, col, 0.98f, 0.05f,
                            buf, strlen(buf));
    else
        pui_draw_text_fit(c, FONT_SANS_BOLD, 9, r.x + 4.0f, base, r.w - 6.0f, col, 0.98f, 0.05f,
                          buf, strlen(buf));
}

static void draw_list_panel(TopApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    TopLayout *L = &s->L;
    panel_base(c, th, L->list_panel);
    TopModel *m = &s->model;
    if (!m->proc_ok) {
        char l1[220], l2[220];
        snprintf(l1, sizeof(l1), "%.180s", m->err[0] ? m->err : "This host does not expose procfs.");
        snprintf(l2, sizeof(l2), "Use --proc-root DIR with a procfs snapshot, or run on Linux/WSL.");
        center_msg(c, th, L->list_panel, "Process list unavailable", l1, l2);
        return;
    }

    PuiRect hdr = L->header_rect;
    gfx_fill_round_rect(c, hdr.x, hdr.y, hdr.w, hdr.h, 6.0f, th->button_bg, 0.82f);
    draw_header_label(c, th, L->h_pid, "PID", s->sort_key == TOP_SORT_PID, s->sort_desc, 0);
    draw_header_label(c, th, L->h_user, "USER", s->sort_key == TOP_SORT_USER, s->sort_desc, 0);
    draw_header_label(c, th, L->h_cpu, "CPU%", s->sort_key == TOP_SORT_CPU, s->sort_desc, 1);
    draw_header_label(c, th, L->h_mem, "MEM%", s->sort_key == TOP_SORT_MEM, s->sort_desc, 1);
    draw_header_label(c, th, L->h_rss, "RSS", s->sort_key == TOP_SORT_RSS, s->sort_desc, 1);
    draw_header_label(c, th, L->h_cmd, "COMMAND", s->sort_key == TOP_SORT_CMD, s->sort_desc, 0);

    if (s->nrows == 0) {
        if (m->n == 0)
            center_msg(c, th, L->list_panel, "No processes",
                       "The proc root contains no readable numeric process directories.",
                       "Refresh (Ctrl+R) after processes appear.");
        else
            center_msg(c, th, L->list_panel, "No processes match",
                       "The filter hides every process.",
                       "Clear the filter (Esc) or click Clear.");
        return;
    }

    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(L->list_body.x), (int)floorf(L->list_body.y),
                    (int)ceilf(L->list_body.x + L->list_body.w),
                    (int)ceilf(L->list_body.y + L->list_body.h));
    int hover_vi = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && s->drag_mode == TOP_DRAG_NONE &&
        (float)ui->mouse_x >= L->list_body.x && (float)ui->mouse_x < L->list_body.x + L->list_body.w &&
        (float)ui->mouse_y >= L->list_body.y && (float)ui->mouse_y < L->list_body.y + L->list_body.h) {
        int row = (int)(((float)ui->mouse_y - L->list_body.y) / L->row_h);
        if (row >= 0 && row < L->visible_rows) {
            hover_vi = s->scroll_row + row;
            if (hover_vi >= s->nrows) hover_vi = -1;
        }
    }
    for (int j = 0; j < L->visible_rows; j++) {
        int vi = s->scroll_row + j;
        if (vi >= s->nrows) break;
        float y = L->list_body.y + (float)j * L->row_h;
        int selected = vi == s->sel;
        if (selected)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->accent_soft, 0.9f);
        else if (vi == hover_vi)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->button_hover, 0.35f);
        else if (j & 1)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->card, 0.25f);
        gfx_fill_rect(c, L->list_body.x, y + L->row_h - 1.0f, L->list_body.w, 1.0f, th->border, 0.2f);

        int pid = s->rows[vi].pid;
        int idx = top_model_find_pid(m, pid);
        if (idx < 0) continue;
        const TopProc *p = &m->v[idx];
        float base = pui_centered_baseline(FONT_MONO, 10, y + L->row_h * 0.5f);

        char num[32];
        snprintf(num, sizeof(num), "%d", p->pid);
        pui_draw_text_fit(c, FONT_MONO, 10, L->h_pid.x + 4.0f, base, L->h_pid.w - 6.0f,
                          selected ? th->ink : th->ink_soft, 1.0f, 0.0f, num, strlen(num));
        pui_draw_text_fit(c, FONT_SANS, 10, L->h_user.x + 4.0f, base, L->h_user.w - 6.0f,
                          selected ? th->ink : th->ink_soft, 1.0f, 0.0f, p->user, strlen(p->user));
        char v[32];
        snprintf(v, sizeof(v), "%.1f", p->cpu);
        pui_draw_text_right(c, FONT_MONO, 10, L->h_cpu.x + L->h_cpu.w - 3.0f, base,
                            pct_color(th, p->cpu), 1.0f, 0.0f, v, strlen(v));
        snprintf(v, sizeof(v), "%.1f", p->mem);
        pui_draw_text_right(c, FONT_MONO, 10, L->h_mem.x + L->h_mem.w - 3.0f, base,
                            pct_color(th, p->mem), 1.0f, 0.0f, v, strlen(v));
        char rss[32];
        pc_format_size(p->rss_kb * 1024ULL, rss, sizeof(rss));
        pui_draw_text_right(c, FONT_MONO, 10, L->h_rss.x + L->h_rss.w - 3.0f, base,
                            th->ink_soft, 1.0f, 0.0f, rss, strlen(rss));

        float cx = L->h_cmd.x + 4.0f;
        float cw = L->h_cmd.w - 6.0f;
        if (s->tree && s->rows[vi].depth > 0) {
            int depth = s->rows[vi].depth;
            if (depth > 8) depth = 8;
            if (cw < 240.0f && depth > 4) depth = 4;
            char pref[64];
            size_t pu = 0;
            for (int d = 0; d < depth; d++) {
                if (d == depth - 1) {
                    pref[pu++] = '|'; pref[pu++] = '-'; pref[pu++] = ' ';
                } else {
                    pref[pu++] = ' '; pref[pu++] = ' ';
                }
            }
            pref[pu] = '\0';
            gfx_draw_text(c, FONT_MONO, 9, cx, base, th->muted, 0.9f, pref, pu, 0.0f);
            float pw = gfx_text_width(FONT_MONO, 9, pref, pu, 0.0f);
            if (pw < cw - 20.0f) {
                cx += pw;
                cw -= pw;
            }
        }
        uint32_t ccol = selected ? th->ink : (p->state == 'Z' ? pui_color_warn(th) : th->ink_soft);
        pui_draw_text_fit(c, FONT_MONO, 9, cx, base, cw, ccol, 1.0f, 0.0f, p->cmd, strlen(p->cmd));
    }
    clip_restore(c, ox0, oy0, ox1, oy1);

    if (L->vscroll_thumb.h > 0.0f) {
        PuiRect t = L->vscroll_track, h = L->vscroll_thumb;
        gfx_fill_round_rect(c, t.x + 2.0f, t.y, 4.0f, t.h, 2.0f, th->border, 0.25f);
        int hov = in_rect(ui->mouse_x, ui->mouse_y, L->vscroll_track);
        gfx_fill_round_rect(c, h.x, h.y, h.w, h.h, 2.5f, th->accent,
                            (s->drag_mode == TOP_DRAG_VSCROLL || hov) ? 0.9f : 0.65f);
    }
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

static void draw_inspector(TopApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.insp_panel;
    TopModel *m = &s->model;
    panel_base(c, th, p);
    float x = p.x + 14.0f;
    float maxw = p.w - 28.0f;
    float y = p.y + 22.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;

    char line[420];
    char buf[80];
    y = section_label(c, th, x, y, "SYSTEM");
    if (!m->proc_ok) {
        pui_draw_text_fit(c, FONT_SANS_BOLD, 10, x, y, maxw, pui_color_error(th), 1.0f, 0.0f,
                          "Procfs unavailable", 18);
        y += 16.0f;
        int used = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 4, th->ink_soft,
                                m->err[0] ? m->err : "No procfs data source.", 1.0f);
        y += (float)used * 13.0f + 6.0f;
        pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->muted, 1.0f, m->root);
        y += 18.0f;
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                          "Native Windows has no /proc; render a fixture root with --proc-root.", 64);
        y += 20.0f;
    } else {
        char up[48];
        top_format_uptime(m->uptime_sec, up, sizeof(up));
        pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->ink_soft, 0.96f, 0.0f,
                          "Uptime", 6);
        pui_draw_text_right(c, FONT_MONO, 10, x + maxw, y, th->ink, 1.0f, 0.0f, up, strlen(up));
        y += 15.0f;
        snprintf(line, sizeof(line), "%.2f %.2f %.2f", m->load1, m->load5, m->load15);
        pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->ink_soft, 0.96f, 0.0f,
                          "Load average", 12);
        pui_draw_text_right(c, FONT_MONO, 10, x + maxw, y, th->ink, 1.0f, 0.0f, line, strlen(line));
        y += 17.0f;

        snprintf(buf, sizeof(buf), "%.1f%%", m->cpu_pct);
        pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw - 110.0f, th->ink_soft, 0.96f, 0.0f,
                          "CPU", 3);
        pui_draw_text_right(c, FONT_MONO, 10, x + maxw, y, pct_color(th, m->cpu_pct), 1.0f, 0.0f,
                            buf, strlen(buf));
        char cores[32];
        snprintf(cores, sizeof(cores), "%d cores", m->ncpu);
        pui_draw_text_fit(c, FONT_SANS, 9, x + 44.0f, y, maxw - 120.0f, th->muted, 0.95f, 0.0f,
                          cores, strlen(cores));
        y += 13.0f;
        draw_bar(c, th, x, y, maxw, (float)(m->cpu_pct / 100.0), pct_color(th, m->cpu_pct));
        y += 15.0f;

        char useds[32], tots[32];
        pc_format_size(m->mem_used_kb * 1024ULL, useds, sizeof(useds));
        pc_format_size(m->mem_total_kb * 1024ULL, tots, sizeof(tots));
        snprintf(buf, sizeof(buf), "%.1f%%", m->mem_pct);
        pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw - 110.0f, th->ink_soft, 0.96f, 0.0f,
                          "Memory", 6);
        pui_draw_text_right(c, FONT_MONO, 10, x + maxw, y, pct_color(th, m->mem_pct), 1.0f, 0.0f,
                            buf, strlen(buf));
        snprintf(line, sizeof(line), "%s / %s", useds, tots);
        pui_draw_text_fit(c, FONT_SANS, 9, x + 54.0f, y, maxw - 140.0f, th->muted, 0.95f, 0.0f,
                          line, strlen(line));
        y += 13.0f;
        draw_bar(c, th, x, y, maxw, (float)(m->mem_pct / 100.0), pct_color(th, m->mem_pct));
        y += 15.0f;

        if (m->swap_total_kb > 0) {
            double sp = (double)m->swap_used_kb * 100.0 / (double)m->swap_total_kb;
            if (sp > 100.0) sp = 100.0;
            pc_format_size(m->swap_used_kb * 1024ULL, useds, sizeof(useds));
            pc_format_size(m->swap_total_kb * 1024ULL, tots, sizeof(tots));
            snprintf(buf, sizeof(buf), "%.1f%%", sp);
            pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw - 110.0f, th->ink_soft, 0.96f, 0.0f,
                              "Swap", 4);
            pui_draw_text_right(c, FONT_MONO, 10, x + maxw, y, pct_color(th, sp), 1.0f, 0.0f,
                                buf, strlen(buf));
            snprintf(line, sizeof(line), "%s / %s", useds, tots);
            pui_draw_text_fit(c, FONT_SANS, 9, x + 44.0f, y, maxw - 130.0f, th->muted, 0.95f, 0.0f,
                              line, strlen(line));
            y += 15.0f;
        }
        snprintf(line, sizeof(line), "%d total \xC2\xB7 %d running \xC2\xB7 %d sleeping \xC2\xB7 %d zombie",
                 m->n, m->nrunning, m->nsleeping, m->nzombie);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
        y += 14.0f;
        snprintf(line, sizeof(line), "Refresh every %d ms%s", s->interval_ms, s->paused ? " \xC2\xB7 paused" : "");
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
        y += 14.0f;
        pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.96f, m->root);
        y += 20.0f;
    }

    y = section_label(c, th, x, y, "SELECTED PROCESS");
    int pid = -1, idx = -1;
    if (s->sel >= 0 && s->sel < s->nrows) {
        pid = s->rows[s->sel].pid;
        idx = m->proc_ok ? top_model_find_pid(m, pid) : -1;
    }
    if (idx >= 0) {
        const TopProc *pr = &m->v[idx];
        snprintf(line, sizeof(line), "PID %d \xC2\xB7 %s", pr->pid, state_name(pr->state));
        pui_draw_text_fit(c, FONT_SANS_BOLD, 11, x, y, maxw,
                          pr->state == 'Z' ? pui_color_warn(th) : th->ink, 1.0f, 0.0f,
                          line, strlen(line));
        y += 17.0f;
        snprintf(line, sizeof(line), "User %s (uid %d) \xC2\xB7 %d thread%s", pr->user, pr->uid,
                 pr->threads, pr->threads == 1 ? "" : "s");
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
        y += 14.0f;
        int pidx = pr->ppid > 0 ? top_model_find_pid(m, pr->ppid) : -1;
        snprintf(line, sizeof(line), "PPID %d%s%s", pr->ppid,
                 pidx >= 0 ? " \xC2\xB7 " : "", pidx >= 0 ? m->v[pidx].comm : "");
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
        y += 16.0f;
        char rss[32], vsz[32];
        pc_format_size(pr->rss_kb * 1024ULL, rss, sizeof(rss));
        pc_format_size(pr->vsz_kb * 1024ULL, vsz, sizeof(vsz));
        snprintf(line, sizeof(line), "CPU %.1f%% \xC2\xB7 MEM %.1f%%", pr->cpu, pr->mem);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
        y += 14.0f;
        snprintf(line, sizeof(line), "RSS %s \xC2\xB7 VSZ %s", rss, vsz);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
        y += 18.0f;
        y = section_label(c, th, x, y, "COMMAND");
        int maxl = 5;
        int used = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, maxl, th->ink_soft,
                                pr->cmd, 1.0f);
        y += (float)used * 13.0f + 8.0f;
    } else {
        pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->ink_soft, 0.96f, 0.0f,
                          m->proc_ok ? "No process selected" : "No process data", 20);
        y += 17.0f;
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                          "Select a visible row to inspect its command and stats.", 50);
        y += 22.0f;
    }

    static const char *hints[] = {
        "Click PID/USER/CPU%/MEM%/RSS/COMMAND headers to sort; click again to reverse.",
        "Type / or Ctrl+F to filter by PID, user, name or command; Esc clears.",
        "Tree indents children under parents; filters keep ancestors of matches.",
        "TERM/KILL/HUP/INT confirm first; PID 1 is refused; custom roots disable signals.",
        "Ctrl+C copies '<pid> <command>'; Ctrl+P pauses refresh; F5 refreshes now."
    };
    if (y + 16.0f + 3.0f * 15.0f < p.y + p.h - 8.0f) {
        y = section_label(c, th, x, y, "HINTS");
        for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, hints[i], 0.95f);
            y += (float)n * 13.0f + 2.0f;
            if (y > p.y + p.h - 10.0f) break;
        }
    }
}

void top_app_draw(TopApp *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    top_app_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_query(s, ui);
    draw_list_panel(s, ui);
    draw_inspector(s, ui);
}
