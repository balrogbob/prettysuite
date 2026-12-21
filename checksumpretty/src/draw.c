/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - checksumpretty drawing: toolbar, progress/info row, entry list
 * with status pills and digests, Inspector and empty states. */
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

static void draw_button(Canvas *c, PuiApp *ui, PuiRect r, const char *label,
                        int enabled, int active, int danger, int font_px)
{
    const Theme *th = ui->th;
    int hover = enabled && ui->mouse_inside && !pui_modal_active(ui) &&
                in_rect(ui->mouse_x, ui->mouse_y, r);
    uint32_t errc = pui_color_error(th);
    uint32_t fill, border, text;
    float alpha;
    if (danger) {
        fill = hover ? gfx_mix(th->button_bg, errc, 0.14f) : th->button_bg;
        border = enabled ? gfx_mix(th->button_border, errc, 0.65f) : th->button_border;
        text = enabled ? errc : th->muted;
        alpha = enabled ? 1.0f : 0.45f;
    } else if (active) {
        fill = th->accent_soft;
        border = th->accent;
        text = th->accent;
        alpha = 1.0f;
    } else {
        fill = hover ? th->button_hover : th->button_bg;
        border = th->button_border;
        text = enabled ? th->ink : th->muted;
        alpha = enabled ? 1.0f : 0.45f;
    }
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 7.5f, fill, enabled ? 1.0f : 0.55f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 7.0f, 1.0f,
                          border, active ? 0.85f : (enabled ? 0.95f : 0.45f));
    float base = pui_centered_baseline(FONT_SANS_BOLD, font_px, r.y + r.h * 0.5f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, font_px, r.x + 5.0f, base, r.w - 10.0f,
                      text, alpha, 0.01f, label, strlen(label));
}

static uint32_t status_color(const Theme *th, int status)
{
    switch (status) {
    case CHK_MATCH: return pui_color_ok(th);
    case CHK_MISMATCH:
    case CHK_ERROR: return pui_color_error(th);
    case CHK_MISSING: return pui_color_warn(th);
    case CHK_HASHED:
    case CHK_HASHING: return th->accent;
    default: return th->muted;
    }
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

static void draw_toolbar(ChkApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    ChkLayout *L = &s->L;
    int busy = s->job_mode != CHK_JOB_NONE;
    int has = s->list.n > 0;
    draw_button(c, ui, L->r_add_files, "Add files", !busy, 0, 0, 10);
    draw_button(c, ui, L->r_add_folder, "Add folder", !busy, 0, 0, 10);
    draw_button(c, ui, L->r_hash, "Hash", !busy && has, 0, 0, 10);
    draw_button(c, ui, L->r_verify, "Verify", !busy && has, 0, 0, 10);
    char alab[40];
    snprintf(alab, sizeof(alab), "Algo: %s", chk_algo_name(s->algo));
    draw_button(c, ui, L->r_algo, alab, !busy, 0, 0, 10);
    draw_button(c, ui, L->r_clear, "Clear", !busy && has, 0, 0, 10);
    const char *hint = "Auto-hash on add \xC2\xB7 Ctrl+O manifest \xC2\xB7 Ctrl+R verify";
    float left = L->r_clear.x + L->r_clear.w + 12.0f;
    float right = L->card.x + L->card.w - 12.0f;
    if (right - left >= 80.0f) {
        float base = pui_centered_baseline(FONT_SANS, 10, L->r_add_files.y + 14.0f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static void draw_info(ChkApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    ChkLayout *L = &s->L;
    float base = pui_centered_baseline(FONT_SANS, 10, L->info_bar.y + L->info_bar.h * 0.5f);
    if (s->job_mode != CHK_JOB_NONE) {
        int n = s->list.n > 0 ? s->list.n : 1;
        int idx = s->job_index < n ? s->job_index : n;
        float frac = s->job_total > 0
                         ? (float)s->job_done / (float)s->job_total
                         : ((float)idx + (s->job_fp ? 0.5f : 0.0f)) / (float)n;
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        char left[360];
        const char *fname = "";
        if (s->job_index < s->list.n) {
            const ChkEntry *e = &s->list.v[s->job_index];
            fname = e->rel ? e->rel : e->path;
        }
        snprintf(left, sizeof(left), "%s \xC2\xB7 %d/%d \xC2\xB7 %.56s",
                 s->job_mode == CHK_JOB_HASH ? "Hashing" : "Verifying",
                 idx + (s->job_fp ? 1 : 0), n, fname ? fname : "");
        float maxleft = L->progress_rect.x - 12.0f - (L->card.x + 12.0f);
        pui_draw_text_fit(c, FONT_SANS, 10, L->card.x + 12.0f, base, maxleft,
                          th->accent, 1.0f, 0.0f, left, strlen(left));
        PuiRect pr = L->progress_rect;
        gfx_fill_round_rect(c, pr.x, pr.y, pr.w, pr.h, 4.0f, th->border, 0.28f);
        float fw = pr.w * frac;
        if (fw > 0.5f) gfx_fill_round_rect(c, pr.x, pr.y, fw, pr.h, 4.0f, th->accent, 0.95f);
        char pct[16];
        snprintf(pct, sizeof(pct), "%d%%", (int)(frac * 100.0f + 0.5f));
        float pbase = pui_centered_baseline(FONT_MONO, 10, pr.y + pr.h * 0.5f);
        pui_draw_text_right(c, FONT_MONO, 10, L->card.x + L->card.w - 12.0f, pbase, th->ink_soft,
                            1.0f, 0.0f, pct, strlen(pct));
        return;
    }
    uint64_t total = 0;
    for (int i = 0; i < s->list.n; i++) if (s->list.v[i].exists) total += s->list.v[i].size;
    char sz[32];
    pc_format_size(total, sz, sizeof(sz));
    char left[300];
    snprintf(left, sizeof(left), "Algorithm: %s \xC2\xB7 %d entr%s \xC2\xB7 %s",
             chk_algo_name(s->algo), s->list.n, s->list.n == 1 ? "y" : "ies", sz);
    float maxleft = L->card.w - 24.0f;
    pui_draw_text_fit(c, FONT_SANS, 10, L->card.x + 12.0f, base, maxleft, th->ink_soft, 1.0f, 0.0f,
                      left, strlen(left));
    int mc = 0, mm = 0, mi = 0, me = 0, mh = 0, mp = 0;
    chk_list_summary(&s->list, &mc, &mm, &mi, &me, &mh, &mp);
    if (mc + mm + mi + me > 0) {
        char right[220];
        snprintf(right, sizeof(right), "%d OK \xC2\xB7 %d mismatch \xC2\xB7 %d missing \xC2\xB7 %d errors",
                 mc, mm, mi, me);
        float rw = gfx_text_width(FONT_SANS, 10, right, strlen(right), 0.0f);
        if (L->card.w - 24.0f - rw > 260.0f)
            pui_draw_text_right(c, FONT_SANS, 10, L->card.x + L->card.w - 12.0f, base,
                                (mm + mi + me) ? pui_color_error(th) : pui_color_ok(th),
                                0.98f, 0.0f, right, strlen(right));
    }
}

static void draw_list(ChkApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    ChkLayout *L = &s->L;
    panel_base(c, th, L->list_panel);
    if (s->list.n == 0) {
        center_msg(c, th, L->list_panel, "No entries",
                   "Add files or a folder with the toolbar, or open a manifest (Ctrl+O).",
                   "Added files start hashing automatically; Verify checks manifest entries.");
        return;
    }
    /* Column headers. */
    gfx_fill_round_rect(c, L->list_header.x, L->list_header.y, L->list_header.w,
                        L->list_header.h, 6.0f, th->button_bg, 0.8f);
    float hb = pui_centered_baseline(FONT_SANS_BOLD, 9, L->list_header.y + L->list_header.h * 0.5f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, L->col_status_x + 4.0f, hb, L->status_w - 8.0f,
                      th->muted, 0.95f, 0.06f, "STATUS", 6);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, L->col_path_x + 4.0f, hb, L->path_w - 8.0f,
                      th->muted, 0.95f, 0.06f, "FILE", 4);
    pui_draw_text_right(c, FONT_SANS_BOLD, 9, L->col_size_x + L->size_w, hb, th->muted, 0.95f,
                        0.06f, "SIZE", 4);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, L->col_digest_x + 4.0f, hb, L->digest_w - 8.0f,
                      th->muted, 0.95f, 0.06f, "DIGEST", 6);

    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(L->list_body.x), (int)floorf(L->list_body.y),
                    (int)ceilf(L->list_body.x + L->list_body.w),
                    (int)ceilf(L->list_body.y + L->list_body.h));
    int hover_row = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && s->drag_mode == CHK_DRAG_NONE &&
        (float)ui->mouse_x >= L->list_body.x && (float)ui->mouse_x < L->list_body.x + L->list_body.w &&
        (float)ui->mouse_y >= L->list_body.y && (float)ui->mouse_y < L->list_body.y + L->list_body.h) {
        hover_row = s->scroll_row + (int)(((float)ui->mouse_y - L->list_body.y) / L->row_h);
        if (hover_row >= s->list.n) hover_row = -1;
    }
    for (int j = 0; j < L->visible_rows; j++) {
        int idx = s->scroll_row + j;
        if (idx >= s->list.n) break;
        const ChkEntry *e = &s->list.v[idx];
        float y = L->list_body.y + (float)j * L->row_h;
        int sel = idx == s->sel;
        if (sel) gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->accent_soft, 0.9f);
        else if (idx == hover_row) gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h,
                                                 th->button_hover, 0.35f);
        else if (j & 1) gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->card, 0.25f);
        gfx_fill_rect(c, L->list_body.x, y + L->row_h - 1.0f, L->list_body.w, 1.0f, th->border, 0.22f);

        uint32_t sc = status_color(th, e->status);
        PuiRect pill = { L->col_status_x, y + 5.0f, L->status_w - 6.0f, L->row_h - 10.0f };
        uint32_t pfill = gfx_mix(th->table_alt, sc, th->dark ? 0.22f : 0.12f);
        gfx_fill_round_rect(c, pill.x, pill.y, pill.w, pill.h, 5.0f, pfill, 1.0f);
        gfx_stroke_round_rect(c, pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f, 4.5f,
                              1.0f, sc, 0.55f);
        const char *st = chk_status_text(e->status);
        float pb = pui_centered_baseline(FONT_SANS_BOLD, 9, y + L->row_h * 0.5f);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 9, pill.x + 4.0f, pb, pill.w - 8.0f, sc, 1.0f, 0.02f,
                          st, strlen(st));

        const char *path = (e->rel && e->rel[0]) ? e->rel : (e->path ? e->path : "");
        float base = pui_centered_baseline(FONT_SANS, 10, y + L->row_h * 0.5f);
        pui_draw_text_tail(c, FONT_SANS, 10, L->col_path_x + 4.0f, base, L->path_w - 8.0f,
                           sel ? th->ink : th->ink_soft, 1.0f, path);
        char sz[32] = "\xE2\x80\x94";
        if (e->exists) pc_format_size(e->size, sz, sizeof(sz));
        pui_draw_text_right(c, FONT_SANS, 10, L->col_size_x + L->size_w, base,
                            e->exists ? th->ink_soft : th->muted, 1.0f, 0.0f, sz, strlen(sz));
        const char *dig = e->actual[0] ? e->actual : (e->expected[0] ? e->expected : "");
        uint32_t dcol = th->muted;
        if (e->status == CHK_MISMATCH || e->status == CHK_ERROR) dcol = pui_color_error(th);
        else if (e->status == CHK_MATCH) dcol = pui_color_ok(th);
        else if (dig[0]) dcol = th->ink_soft;
        if (dig[0])
            pui_draw_text_fit(c, FONT_MONO, 9, L->col_digest_x + 4.0f, base, L->digest_w - 8.0f,
                              dcol, 1.0f, 0.0f, dig, strlen(dig));
        else
            pui_draw_text_fit(c, FONT_MONO, 9, L->col_digest_x + 4.0f, base, L->digest_w - 8.0f,
                              th->muted, 0.9f, 0.0f, "\xE2\x80\x94", 3);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);

    if (L->vscroll_thumb.h > 0.0f) {
        PuiRect t = L->vscroll_track, h = L->vscroll_thumb;
        gfx_fill_round_rect(c, t.x + 2.0f, t.y, 4.0f, t.h, 2.0f, th->border, 0.25f);
        int hov = in_rect(ui->mouse_x, ui->mouse_y, L->vscroll_track);
        gfx_fill_round_rect(c, h.x, h.y, h.w, h.h, 2.5f, th->accent,
                            (s->drag_mode == CHK_DRAG_VSCROLL || hov) ? 0.9f : 0.65f);
    }
}

static float section_label(Canvas *c, const Theme *th, float x, float y, const char *label)
{
    gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, th->muted, 1.0f, label, strlen(label), 0.14f);
    return y + 15.0f;
}

/* Wrap bytes at width; returns number of lines drawn. */
static int draw_wrapped(Canvas *c, FontFace face, int px, float x, float y, float maxw,
                        float lineh, int max_lines, uint32_t color, const char *s)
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
            gfx_draw_text(c, face, px, x, y, color, 1.0f, line_start, (size_t)(line_end - line_start), 0.0f);
            y += lineh;
            lines++;
        }
        p = resume;
        while (*p == ' ' || *p == '\t') p++;
    }
    return lines;
}

static void draw_inspector(ChkApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.insp_panel;
    panel_base(c, th, p);
    float x = p.x + 14.0f;
    float maxw = p.w - 28.0f;
    float y = p.y + 22.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;

    char line[360];
    y = section_label(c, th, x, y, "SELECTED FILE");
    if (s->sel >= 0 && s->sel < s->list.n) {
        const ChkEntry *e = &s->list.v[s->sel];
        uint32_t sc = status_color(th, e->status);
        int stamp_algo = (e->actual[0] && e->actual_algo >= 0) ? e->actual_algo
                         : (e->expected[0] && e->expected_algo >= 0) ? e->expected_algo : s->algo;
        snprintf(line, sizeof(line), "%s \xC2\xB7 %s", chk_status_text(e->status),
                 chk_algo_name(stamp_algo));
        pui_draw_text_fit(c, FONT_SANS_BOLD, 11, x, y, maxw, sc, 1.0f, 0.0f, line, strlen(line));
        y += 16.0f;
        const char *base = e->rel && e->rel[0] ? e->rel : (e->path ? e->path : "");
        const char *slash = strrchr(base, '/');
        const char *name = slash ? slash + 1 : base;
        pui_draw_text_fit(c, FONT_SANS_BOLD, 11, x, y, maxw, th->ink, 1.0f, 0.0f, name, strlen(name));
        y += 15.0f;
        int used = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 5, th->muted,
                                e->path ? e->path : "");
        y += (float)used * 13.0f + 4.0f;

        char sz[32] = "\xE2\x80\x94";
        if (e->exists) pc_format_size(e->size, sz, sizeof(sz));
        char tm[40] = "\xE2\x80\x94";
        if (e->mtime > 0) pc_format_time((time_t)e->mtime, tm, sizeof(tm));
        snprintf(line, sizeof(line), "Size %s \xC2\xB7 Modified %s", sz, tm);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
        y += 18.0f;

        if (e->expected[0]) {
            snprintf(line, sizeof(line), "EXPECTED \xC2\xB7 %s", chk_algo_name(e->expected_algo));
            y = section_label(c, th, x, y, line);
            int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 8, th->ink_soft, e->expected);
            y += (float)n * 13.0f + 8.0f;
        }
        y = section_label(c, th, x, y, "ACTUAL");
        if (e->actual[0]) {
            int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 8, th->ink_soft, e->actual);
            y += (float)n * 13.0f + 8.0f;
        } else {
            pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->muted, 0.96f, 0.0f,
                              "(not computed)", 14);
            y += 17.0f;
        }
        if (e->error[0]) {
            y = section_label(c, th, x, y, "ERROR");
            int n = draw_wrapped(c, FONT_SANS, 10, x, y, maxw, 14.0f, 4, pui_color_error(th), e->error);
            y += (float)n * 14.0f + 8.0f;
        }
        y += 4.0f;
    } else {
        pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->ink_soft, 0.96f, 0.0f,
                          "No entry selected", 17);
        y += 17.0f;
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                          "Add files or open a manifest to begin.", 37);
        y += 22.0f;
    }

    int mc = 0, mm = 0, mi = 0, me = 0, mh = 0, mp = 0;
    chk_list_summary(&s->list, &mc, &mm, &mi, &me, &mh, &mp);
    uint64_t total = 0;
    for (int i = 0; i < s->list.n; i++) if (s->list.v[i].exists) total += s->list.v[i].size;
    char tsz[32];
    pc_format_size(total, tsz, sizeof(tsz));
    y = section_label(c, th, x, y, "SUMMARY");
    snprintf(line, sizeof(line), "%d entr%s \xC2\xB7 %s", s->list.n,
             s->list.n == 1 ? "y" : "ies", tsz);
    pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
    y += 15.0f;
    if (mc || mm || mi || me || mh || mp) {
        snprintf(line, sizeof(line), "%d OK \xC2\xB7 %d mismatch \xC2\xB7 %d missing", mc, mm, mi);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw,
                          (mm + mi + me) ? pui_color_error(th) : th->ink_soft, 0.96f, 0.0f,
                          line, strlen(line));
        y += 14.0f;
        snprintf(line, sizeof(line), "%d errors \xC2\xB7 %d hashed \xC2\xB7 %d pending", me, mh, mp);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
        y += 14.0f;
    }
    snprintf(line, sizeof(line), "New-hash algorithm: %s", chk_algo_name(s->algo));
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
    y += 14.0f;
    pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->muted, 1.0f,
                       s->manifest_path[0] ? s->manifest_path : "manifest: not set");
    y += 20.0f;

    float need = 16.0f + 4.0f * 15.0f;
    if (y + need < p.y + p.h - 8.0f) {
        y = section_label(c, th, x, y, "HINTS");
        static const char *hints[] = {
            "Add files or folders with the toolbar; added files start hashing.",
            "Open a manifest (Ctrl+O): Verify checks every entry with its own algorithm.",
            "Mismatches and missing files are highlighted; use Save for a new manifest.",
            "Esc cancels a running job; wheel or drag the scrollbar to browse entries."
        };
        for (int i = 0; i < 4; i++) {
            int used = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, hints[i]);
            y += (float)used * 13.0f + 2.0f;
            if (y > p.y + p.h - 10.0f) break;
        }
    }
}

void chk_app_draw(ChkApp *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    chk_app_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_info(s, ui);
    draw_list(s, ui);
    draw_inspector(s, ui);
}
