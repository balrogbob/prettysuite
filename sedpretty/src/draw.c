/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - sedpretty drawing: toolbar/chips, Find/Replace fields, file list
 * with status pills, Preview panel with before/after lines and summary. */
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

static void draw_button(Canvas *c, PuiApp *ui, PuiRect r, const char *label, int active,
                        uint32_t accent, int danger, int font_px)
{
    const Theme *th = ui->th;
    int hover = ui->mouse_inside && !pui_modal_active(ui) && in_rect(ui->mouse_x, ui->mouse_y, r);
    uint32_t errc = pui_color_error(th);
    uint32_t fill, border, text;
    if (danger) {
        fill = hover ? gfx_mix(th->button_bg, errc, 0.14f) : th->button_bg;
        border = gfx_mix(th->button_border, errc, 0.65f);
        text = errc;
    } else if (active) {
        fill = gfx_mix(th->button_bg, accent, th->dark ? 0.24f : 0.15f);
        border = accent;
        text = accent;
        if (accent == th->muted) text = th->ink_soft;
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

static void draw_toolbar(SedApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    SedLayout *L = &s->L;
    draw_button(c, ui, L->r_add_folder, "Add folder", 0, th->accent, 0, 9);
    draw_button(c, ui, L->r_clear, "Clear", 0, th->accent, 0, 9);
    draw_button(c, ui, L->r_replace, "Replace", s->opt.mode == SED_MODE_REPLACE, th->accent, 0, 9);
    draw_button(c, ui, L->r_rename, "Rename", s->opt.mode == SED_MODE_RENAME, th->accent, 0, 9);
    draw_button(c, ui, L->r_regex, "Regex", s->opt.regex, th->accent, 0, 9);
    draw_button(c, ui, L->r_icase, "Ignore case", s->opt.ignore_case, th->accent, 0, 9);
    draw_button(c, ui, L->r_all, s->opt.replace_all ? "All" : "First", s->opt.replace_all,
                th->accent, 0, 9);
    char eol[40];
    snprintf(eol, sizeof(eol), "EOL: %s", sed_eol_name(s->opt.eol));
    draw_button(c, ui, L->r_eol, eol, s->opt.eol != SED_EOL_KEEP, th->accent, 0, 9);
    float left = L->r_eol.x + L->r_eol.w + 12.0f;
    float right = L->card.x + L->card.w - 12.0f;
    if (right - left >= 80.0f) {
        const char *hint = "Dry-run preview \xC2\xB7 Ctrl+Enter apply \xC2\xB7 Ctrl+Z undo";
        float base = pui_centered_baseline(FONT_SANS, 10, L->r_eol.y + 14.0f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static void draw_field(Canvas *c, PuiApp *ui, PuiRect q, const char *text, size_t cursor,
                       int focused, const char *placeholder)
{
    const Theme *th = ui->th;
    gfx_fill_round_rect(c, q.x, q.y, q.w, q.h, 8.0f, th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, q.x + 0.5f, q.y + 0.5f, q.w - 1.0f, q.h - 1.0f, 7.5f,
                          focused ? 1.5f : 1.0f,
                          focused ? th->accent : th->button_border,
                          focused ? 0.95f : 0.9f);
    float base = pui_centered_baseline(FONT_MONO, 10, q.y + q.h * 0.5f);
    float inner_x = q.x + 10.0f;
    float inner_w = q.w - 20.0f;
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(q.x + 3.0f), (int)floorf(q.y + 2.0f),
                    (int)ceilf(q.x + q.w - 3.0f), (int)ceilf(q.y + q.h - 2.0f));
    size_t qlen = strlen(text);
    size_t cur = cursor > qlen ? qlen : cursor;
    if (qlen == 0) {
        gfx_draw_text(c, FONT_SANS, 10, inner_x, base, th->muted, 0.85f, placeholder,
                      strlen(placeholder), 0.0f);
    } else {
        float pref = gfx_text_width(FONT_MONO, 10, text, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 6.0f) off = pref - (inner_w - 6.0f);
        gfx_draw_text(c, FONT_MONO, 10, inner_x - off, base, th->ink, 1.0f, text, qlen, 0.0f);
    }
    if (focused) {
        float pref = gfx_text_width(FONT_MONO, 10, text, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 6.0f) off = pref - (inner_w - 6.0f);
        float cx = inner_x + pref - off;
        if (cx < inner_x) cx = inner_x;
        if (cx > q.x + q.w - 8.0f) cx = q.x + q.w - 8.0f;
        gfx_fill_rect(c, cx, q.y + 7.0f, 1.5f, q.h - 14.0f, th->accent, 1.0f);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
}

static const char *status_text(int st)
{
    switch (st) {
    case SED_ST_CHANGE: return "Will change";
    case SED_ST_RENAME: return "Rename";
    case SED_ST_CONFLICT: return "Conflict";
    case SED_ST_ERROR: return "Error";
    default: return "Unchanged";
    }
}

static uint32_t status_color(const Theme *th, int st)
{
    switch (st) {
    case SED_ST_CHANGE:
    case SED_ST_RENAME: return th->accent;
    case SED_ST_CONFLICT: return pui_color_warn(th);
    case SED_ST_ERROR: return pui_color_error(th);
    default: return th->muted;
    }
}

static const char *base_of(const char *path)
{
    const char *s1 = strrchr(path, '/');
    const char *s2 = strrchr(path, '\\');
    const char *s = s1;
    if (s2 && (!s || s2 > s)) s = s2;
    return s ? s + 1 : path;
}

static void draw_list_panel(SedApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    SedLayout *L = &s->L;
    panel_base(c, th, L->list_panel);
    if (s->nfiles == 0) {
        center_msg(c, th, L->list_panel, "No files",
                   "Open files with Ctrl+O or add a folder from the toolbar.",
                   "Edit Find and Replace to preview changes before applying.");
        return;
    }
    float hx = L->list_body.x;
    float hy = L->header_rect.y + L->header_rect.h * 0.5f;
    float hb = pui_centered_baseline(FONT_SANS_BOLD, 9, hy);
    gfx_fill_round_rect(c, L->header_rect.x, L->header_rect.y, L->header_rect.w,
                        L->header_rect.h, 6.0f, th->button_bg, 0.82f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, hx + 4.0f, hb, L->status_w - 8.0f, th->muted, 0.98f,
                      0.05f, "STATUS", 6);
    float dx = hx + L->status_w + 8.0f;
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, dx, hb, L->detail_w - 8.0f, th->muted, 0.98f, 0.05f,
                      "DETAIL", 6);
    float fx = hx + L->file_off;
    const char *file_hdr = s->opt.mode == SED_MODE_RENAME ? "FILE (old path)" : "FILE";
    pui_draw_text_fit(c, FONT_SANS_BOLD, 9, fx, hb, L->file_w, th->muted, 0.98f, 0.05f,
                      file_hdr, strlen(file_hdr));

    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(L->list_body.x), (int)floorf(L->list_body.y),
                    (int)ceilf(L->list_body.x + L->list_body.w),
                    (int)ceilf(L->list_body.y + L->list_body.h));
    int hover_vi = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) && s->drag_mode == SED_DRAG_NONE &&
        (float)ui->mouse_x >= L->list_body.x && (float)ui->mouse_x < L->list_body.x + L->list_body.w &&
        (float)ui->mouse_y >= L->list_body.y && (float)ui->mouse_y < L->list_body.y + L->list_body.h) {
        int row = (int)(((float)ui->mouse_y - L->list_body.y) / L->row_h);
        if (row >= 0 && row < L->visible_rows) {
            hover_vi = s->scroll_row + row;
            if (hover_vi >= s->nfiles) hover_vi = -1;
        }
    }
    for (int j = 0; j < L->visible_rows; j++) {
        int idx = s->scroll_row + j;
        if (idx >= s->nfiles) break;
        const SedFile *f = &s->files[idx];
        float y = L->list_body.y + (float)j * L->row_h;
        int selected = idx == s->sel;
        if (selected)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->accent_soft, 0.9f);
        else if (idx == hover_vi)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->button_hover, 0.35f);
        else if (j & 1)
            gfx_fill_rect(c, L->list_body.x, y, L->list_body.w, L->row_h, th->card, 0.25f);
        gfx_fill_rect(c, L->list_body.x, y + L->row_h - 1.0f, L->list_body.w, 1.0f, th->border, 0.2f);

        uint32_t sc = status_color(th, f->status);
        PuiRect pill = { L->list_body.x + 2.0f, y + 5.0f, L->status_w - 8.0f, L->row_h - 10.0f };
        gfx_fill_round_rect(c, pill.x, pill.y, pill.w, pill.h, 5.0f,
                            gfx_mix(th->table_alt, sc, th->dark ? 0.22f : 0.12f), 1.0f);
        gfx_stroke_round_rect(c, pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f, 4.5f,
                              1.0f, sc, 0.55f);
        const char *st = status_text(f->status);
        float base = pui_centered_baseline(FONT_SANS, 10, y + L->row_h * 0.5f);
        float pb = pui_centered_baseline(FONT_SANS_BOLD, 9, y + L->row_h * 0.5f);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 9, pill.x + 4.0f, pb, pill.w - 8.0f, sc, 1.0f,
                          0.02f, st, strlen(st));

        char detail[240];
        uint32_t dcol = th->ink_soft;
        detail[0] = '\0';
        if (f->status == SED_ST_ERROR || f->status == SED_ST_CONFLICT) {
            snprintf(detail, sizeof(detail), "%s", f->err[0] ? f->err : status_text(f->status));
            dcol = f->status == SED_ST_CONFLICT ? pui_color_warn(th) : pui_color_error(th);
        } else if (s->opt.mode == SED_MODE_RENAME) {
            if (f->status == SED_ST_RENAME) {
                snprintf(detail, sizeof(detail), "\xE2\x86\x92 %.180s", base_of(f->newpath));
                dcol = th->accent;
            } else {
                snprintf(detail, sizeof(detail), "\xE2\x80\x94");
                dcol = th->muted;
            }
        } else if (f->status == SED_ST_CHANGE) {
            if (f->lines_changed == 0) snprintf(detail, sizeof(detail), "EOL only");
            else if (f->lines_changed == 1 && f->matches == 1) snprintf(detail, sizeof(detail), "1 line \xC2\xB7 1 hit");
            else if (f->matches == 1) snprintf(detail, sizeof(detail), "%d lines \xC2\xB7 1 hit", f->lines_changed);
            else snprintf(detail, sizeof(detail), "%d lines \xC2\xB7 %d hits", f->lines_changed, f->matches);
            dcol = th->ink_soft;
        } else {
            snprintf(detail, sizeof(detail), "\xE2\x80\x94");
            dcol = th->muted;
        }
        pui_draw_text_fit(c, FONT_SANS, 9, dx, base, L->detail_w - 8.0f, dcol, 0.98f, 0.0f,
                          detail, strlen(detail));
        pui_draw_text_tail(c, FONT_MONO, 9, fx, base, L->file_w, selected ? th->ink : th->ink_soft,
                           1.0f, f->path);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);

    if (L->vscroll_thumb.h > 0.0f) {
        PuiRect t = L->vscroll_track, h = L->vscroll_thumb;
        gfx_fill_round_rect(c, t.x + 2.0f, t.y, 4.0f, t.h, 2.0f, th->border, 0.25f);
        int hov = in_rect(ui->mouse_x, ui->mouse_y, L->vscroll_track);
        gfx_fill_round_rect(c, h.x, h.y, h.w, h.h, 2.5f, th->accent,
                            (s->drag_mode == SED_DRAG_VSCROLL || hov) ? 0.9f : 0.65f);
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

static void draw_inspector(SedApp *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.insp_panel;
    panel_base(c, th, p);
    float x = p.x + 14.0f;
    float maxw = p.w - 28.0f;
    float y = p.y + 22.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Preview", 7, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;

    float content_bottom = p.y + p.h - 62.0f;
    char line[420];
    if (s->pattern_err[0]) {
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, pui_color_error(th),
                             s->pattern_err, 1.0f);
        y += (float)n * 13.0f + 6.0f;
    }
    if (s->sel < 0 || s->sel >= s->nfiles) {
        static const char *hints[] = {
            "Open files (Ctrl+O) or add a folder; previews update as you type.",
            "Regex is line-by-line (see --help); literal mode matches exact text.",
            "Apply asks first; Ctrl+Z undoes the last applied operation.",
            "Rename changes basenames only and skips conflicts/errors.",
            "Everything is a dry run until Apply is confirmed."
        };
        for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted, hints[i], 0.95f);
            y += (float)n * 13.0f + 3.0f;
            if (y > content_bottom) break;
        }
    } else {
        const SedFile *f = &s->files[s->sel];
        uint32_t sc = status_color(th, f->status);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 11, x, y, maxw, sc, 1.0f, 0.0f,
                          status_text(f->status), strlen(status_text(f->status)));
        y += 16.0f;
        int used = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 3, th->ink_soft, f->path, 1.0f);
        y += (float)used * 13.0f + 6.0f;

        if (f->status == SED_ST_ERROR) {
            int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 4, pui_color_error(th),
                                 f->err[0] ? f->err : "Error", 1.0f);
            y += (float)n * 13.0f + 6.0f;
        } else if (s->opt.mode == SED_MODE_RENAME) {
            if (f->status == SED_ST_CONFLICT) {
                snprintf(line, sizeof(line), "Conflict: %s", f->err[0] ? f->err : "cannot rename");
                int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 3, pui_color_warn(th), line, 1.0f);
                y += (float)n * 13.0f + 4.0f;
            }
            if (f->status == SED_ST_RENAME || f->status == SED_ST_CONFLICT) {
                y = section_label(c, th, x, y, "BEFORE");
                int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 3, th->ink_soft, f->path, 1.0f);
                y += (float)n * 13.0f + 6.0f;
                if (y < content_bottom) {
                    y = section_label(c, th, x, y, "AFTER");
                    n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 3, pui_color_ok(th), f->newpath, 1.0f);
                    y += (float)n * 13.0f + 6.0f;
                }
            } else {
                draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted,
                             "Basename is unchanged by the current pattern/replacement.", 0.95f);
                y += 30.0f;
            }
        } else if (f->status == SED_ST_UNCHANGED) {
            if (s->pattern_err[0]) {
                /* error text already shown above */
            } else if (!s->opt.pattern[0]) {
                draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted,
                             "Enter a Find pattern to preview changes.", 0.95f);
                y += 30.0f;
            } else {
                draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted,
                             "No changes for this file.", 0.95f);
                y += 30.0f;
            }
        } else if (f->status == SED_ST_CHANGE) {
            if (f->lines_changed == 0) {
                draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->ink_soft,
                             "Line endings will change; no line text changes.", 0.98f);
                y += 30.0f;
            } else {
                y = section_label(c, th, x, y, "CHANGED LINES (before / after)");
                int shown = 0;
                for (int i = 0; i < s->nplines; i++) {
                    if (y + 26.0f + 6.0f > content_bottom) break;
                    const SedPrevLine *pl = &s->plines[i];
                    char pre[32];
                    snprintf(pre, sizeof(pre), "- L%d ", pl->line_no);
                    float base = pui_centered_baseline(FONT_MONO, 9, y + 6.0f);
                    gfx_draw_text(c, FONT_MONO, 9, x, base, th->muted, 0.9f, pre, strlen(pre), 0.0f);
                    float pfx = gfx_text_width(FONT_MONO, 9, pre, strlen(pre), 0.0f);
                    pui_draw_text_fit(c, FONT_MONO, 9, x + pfx, base, maxw - pfx,
                                      pui_color_error(th), 1.0f, 0.0f,
                                      pl->before ? pl->before : "", strlen(pl->before ? pl->before : ""));
                    y += 13.0f;
                    snprintf(pre, sizeof(pre), "+ L%d ", pl->line_no);
                    base = pui_centered_baseline(FONT_MONO, 9, y + 6.0f);
                    gfx_draw_text(c, FONT_MONO, 9, x, base, th->muted, 0.9f, pre, strlen(pre), 0.0f);
                    pfx = gfx_text_width(FONT_MONO, 9, pre, strlen(pre), 0.0f);
                    pui_draw_text_fit(c, FONT_MONO, 9, x + pfx, base, maxw - pfx,
                                      pui_color_ok(th), 1.0f, 0.0f,
                                      pl->after ? pl->after : "", strlen(pl->after ? pl->after : ""));
                    y += 15.0f;
                    shown++;
                }
                if (s->ptotal_changed > shown) {
                    snprintf(line, sizeof(line), "\xE2\x80\xA6 %d more changed line%s",
                             s->ptotal_changed - shown, s->ptotal_changed - shown == 1 ? "" : "s");
                    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                                      line, strlen(line));
                }
            }
        }
    }

    /* Summary footer anchored at the bottom. */
    float fy = p.y + p.h - 52.0f;
    gfx_fill_rect(c, p.x + 10.0f, fy - 8.0f, p.w - 20.0f, 1.0f, th->border, 0.5f);
    char lv[220];
    snprintf(lv, sizeof(lv), "%s \xC2\xB7 %s \xC2\xB7 %s \xC2\xB7 %s \xC2\xB7 EOL %s",
             s->opt.mode == SED_MODE_RENAME ? "Rename basenames" : "Replace contents",
             s->opt.regex ? "Regex" : "Literal",
             s->opt.ignore_case ? "Ignore case" : "Case-sensitive",
             s->opt.replace_all ? "All" : "First",
             sed_eol_name(s->opt.eol));
    pui_draw_text_fit(c, FONT_SANS, 9, x, fy, maxw, th->ink_soft, 0.96f, 0.0f, lv, strlen(lv));
    fy += 14.0f;
    if (s->undo_valid && s->nundo > 0) {
        snprintf(lv, sizeof(lv), "Undo available: %d change%s (Ctrl+Z)", s->nundo,
                 s->nundo == 1 ? "" : "s");
        pui_draw_text_fit(c, FONT_SANS, 9, x, fy, maxw, th->accent, 0.96f, 0.0f, lv, strlen(lv));
    } else {
        pui_draw_text_fit(c, FONT_SANS, 9, x, fy, maxw, th->muted, 0.95f, 0.0f,
                          "Undo: none", 10);
    }
    fy += 14.0f;
    pui_draw_text_fit(c, FONT_SANS, 9, x, fy, maxw, th->muted, 0.95f, 0.0f,
                      "Previews are dry-run; Apply confirms first.", 42);
}

void sed_app_draw(SedApp *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    sed_app_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_field(c, ui, s->L.find_rect, s->opt.pattern, s->find_cursor, s->focus_field == 1,
               "Find pattern\xE2\x80\xA6  (/ or Ctrl+F)");
    draw_field(c, ui, s->L.repl_rect, s->opt.replacement, s->repl_cursor, s->focus_field == 2,
               "Replace with\xE2\x80\xA6  (Ctrl+H)");
    draw_list_panel(s, ui);
    draw_inspector(s, ui);
}
