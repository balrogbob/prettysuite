/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - prettyhub drawing: filter row, app list with glyph tiles/status,
 * app Inspector with binary/command/file/docs/recent details. */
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

static void draw_filter_row(HubState *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    HubLayout *L = &s->L;
    PuiRect q = L->input_rect;
    gfx_fill_round_rect(c, q.x, q.y, q.w, q.h, 9.0f, th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, q.x + 0.5f, q.y + 0.5f, q.w - 1.0f, q.h - 1.0f, 8.5f,
                          s->filter_focus ? 1.5f : 1.0f,
                          s->filter_focus ? th->accent : th->button_border,
                          s->filter_focus ? 0.95f : 0.9f);
    float base = pui_centered_baseline(FONT_MONO, 11, q.y + q.h * 0.5f);
    float inner_x = q.x + 12.0f;
    float inner_w = q.w - 24.0f;
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(q.x + 3.0f), (int)floorf(q.y + 2.0f),
                    (int)ceilf(q.x + q.w - 3.0f), (int)ceilf(q.y + q.h - 2.0f));
    size_t len = strlen(s->filter);
    size_t cur = s->filter_cursor > len ? len : s->filter_cursor;
    if (len == 0) {
        const char *ph = "Search apps, categories, purposes \xE2\x80\xA6  (/ or click; Enter launches selected)";
        gfx_draw_text(c, FONT_SANS, 10, inner_x, base, th->muted, 0.85f, ph, strlen(ph), 0.0f);
    } else {
        float pref = gfx_text_width(FONT_MONO, 11, s->filter, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 8.0f) off = pref - (inner_w - 8.0f);
        gfx_draw_text(c, FONT_MONO, 11, inner_x - off, base, th->ink, 1.0f, s->filter, len, 0.0f);
    }
    if (s->filter_focus) {
        float pref = gfx_text_width(FONT_MONO, 11, s->filter, cur, 0.0f);
        float off = 0.0f;
        if (pref > inner_w - 8.0f) off = pref - (inner_w - 8.0f);
        float cx = inner_x + pref - off;
        if (cx < inner_x) cx = inner_x;
        if (cx > q.x + q.w - 8.0f) cx = q.x + q.w - 8.0f;
        gfx_fill_rect(c, cx, q.y + 8.0f, 1.5f, q.h - 16.0f, th->accent, 1.0f);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    draw_button(c, ui, L->r_clear, "Clear", 0, 10);
}

static void draw_tile(Canvas *c, const Theme *th, float x, float y, float size, const char *glyph,
                      int selected)
{
    uint32_t fill = gfx_mix(th->button_bg, th->accent, th->dark ? 0.30f : 0.16f);
    gfx_fill_round_rect(c, x, y, size, size, 7.0f, fill, 1.0f);
    gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, size - 1.0f, size - 1.0f, 6.5f, 1.0f,
                          selected ? th->accent : th->chip_border, selected ? 0.9f : 0.7f);
    int fpx = size >= 34.0f ? 12 : 9;
    float gw = gfx_text_width(FONT_SANS_BOLD, fpx, glyph, strlen(glyph), 0.03f);
    float base = pui_centered_baseline(FONT_SANS_BOLD, fpx, y + size * 0.5f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, fpx, x + (size - gw) * 0.5f, base, size - 4.0f, th->accent,
                      1.0f, 0.03f, glyph, strlen(glyph));
}

static int ready_count_draw(const HubState *s)
{
    int n = 0;
    for (int i = 0; i < hub_app_count(); i++) if (s->ready[i]) n++;
    return n;
}

static void draw_list_panel(HubState *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    HubLayout *L = &s->L;
    panel_base(c, th, L->main_panel);
    PuiRect h = L->list_header;
    gfx_draw_text(c, FONT_SANS_BOLD, 9, h.x + 6.0f, h.y + 17.0f, th->muted, 1.0f, "APPS", 4, 0.14f);
    char cnt[80];
    snprintf(cnt, sizeof(cnt), "%d shown \xC2\xB7 %d ready", s->nfilt, ready_count_draw(s));
    pui_draw_text_right(c, FONT_SANS, 9, h.x + h.w - 4.0f, h.y + 17.0f, th->muted, 0.95f, 0.0f, cnt,
                        strlen(cnt));
    gfx_fill_rect(c, L->main_panel.x + 10.0f, L->list_body.y - 2.0f, L->main_panel.w - 20.0f, 1.0f,
                  th->border, 0.55f);
    PuiRect body = L->list_body;
    if (s->nfilt == 0) {
        if (s->filter[0]) {
            char line[220];
            snprintf(line, sizeof(line), "No apps match \"%.100s\".", s->filter);
            float tw = gfx_text_width(FONT_SANS_BOLD, 13, "No matching apps", 17, 0.0f);
            float base = body.y + (body.h - 40.0f) * 0.5f + 10.0f;
            pui_draw_text_fit(c, FONT_SANS_BOLD, 13, body.x + (body.w - tw) * 0.5f, base, body.w - 20.0f,
                              th->ink, 1.0f, 0.0f, "No matching apps", 17);
            pui_draw_text_fit(c, FONT_SANS, 10, body.x + 16.0f, base + 24.0f, body.w - 32.0f, th->muted,
                              0.95f, 0.0f, line, strlen(line));
            const char *hint = "Esc clears the search; Ctrl+R rescans binaries.";
            pui_draw_text_fit(c, FONT_SANS, 10, body.x + 16.0f, base + 44.0f, body.w - 32.0f, th->muted,
                              0.95f, 0.0f, hint, strlen(hint));
        } else {
            pui_draw_text_fit(c, FONT_SANS, 11, body.x + 12.0f, body.y + 30.0f, body.w - 24.0f,
                              th->muted, 0.95f, 0.0f, "No apps in the catalog.", 23);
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
        if (row >= 0 && row < L->vis_rows && s->scroll + row < s->nfilt) hover_row = row;
    }
    for (int j = 0; j < L->vis_rows; j++) {
        int idx = s->scroll + j;
        if (idx >= s->nfilt) break;
        int appi = s->filt[idx];
        const HubApp *app = hub_app_at(appi);
        if (!app) continue;
        float y = body.y + (float)j * L->row_h;
        int selected = idx == s->sel;
        if (selected)
            gfx_fill_round_rect(c, body.x + 2.0f, y + 2.0f, body.w - 4.0f, L->row_h - 4.0f, 7.0f,
                                th->accent_soft, 0.9f);
        else if (j == hover_row)
            gfx_fill_round_rect(c, body.x + 2.0f, y + 2.0f, body.w - 4.0f, L->row_h - 4.0f, 7.0f,
                                th->button_hover, 0.42f);
        else if (j & 1)
            gfx_fill_rect(c, body.x, y, body.w, L->row_h, th->card, 0.22f);
        draw_tile(c, th, body.x + 10.0f, y + 8.0f, 28.0f, app->glyph, selected);
        float text_x = body.x + 48.0f;
        float status_w = 70.0f;
        float text_w = body.w - 48.0f - status_w - 16.0f;
        float name_base = y + 19.0f;
        float purpose_base = y + 34.0f;
        pui_draw_text_fit(c, FONT_SANS_BOLD, 11, text_x, name_base, text_w, selected ? th->ink : th->ink,
                          1.0f, 0.01f, app->name, strlen(app->name));
        pui_draw_text_fit(c, FONT_SANS, 9, text_x, purpose_base, text_w, selected ? th->ink_soft : th->muted,
                          0.95f, 0.0f, app->purpose, strlen(app->purpose));
        int ok = s->ready[appi] != 0;
        uint32_t sc = ok ? pui_color_ok(th) : pui_color_warn(th);
        const char *st = ok ? "ready" : "missing";
        float sw = gfx_text_width(FONT_SANS_BOLD, 9, st, strlen(st), 0.02f);
        float right = body.x + body.w - 10.0f;
        float sb = pui_centered_baseline(FONT_SANS_BOLD, 9, y + L->row_h * 0.5f);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 9, right - sw, sb, sw + 4.0f, sc, 1.0f, 0.02f, st,
                          strlen(st));
        gfx_fill_round_rect(c, right - sw - 10.0f, y + L->row_h * 0.5f - 3.0f, 6.0f, 6.0f, 3.0f, sc,
                            ok ? 0.95f : 0.8f);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    if (L->vscroll_thumb.h > 0.0f) {
        gfx_fill_round_rect(c, L->vscroll_track.x + 2.0f, L->vscroll_track.y, 4.0f,
                            L->vscroll_track.h, 2.0f, th->border, 0.25f);
        gfx_fill_round_rect(c, L->vscroll_thumb.x, L->vscroll_thumb.y, L->vscroll_thumb.w,
                            L->vscroll_thumb.h, 2.5f, th->accent, 0.7f);
    }
}

static void draw_inspector(HubState *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.insp_panel;
    panel_base(c, th, p);
    float x = p.x + 12.0f;
    float maxw = p.w - 24.0f;
    float y = p.y + 22.0f;
    float bottom = p.y + p.h - 10.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;

    char line[1200];
    int appi = -1;
    if (s->filt && s->sel >= 0 && s->sel < s->nfilt) appi = s->filt[s->sel];
    if (appi < 0 || appi >= hub_app_count()) {
        y = section_label(c, th, x, y, "APPS");
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 4, th->muted,
                             "No app selected. Clear or change the search, then pick an app from the list.",
                             0.95f);
        y += (float)n * 13.0f + 8.0f;
    } else {
        const HubApp *app = hub_app_at(appi);
        y = section_label(c, th, x, y, "SELECTED APP");
        draw_tile(c, th, x, y - 2.0f, 36.0f, app->glyph, 1);
        pui_draw_text_fit(c, FONT_SANS_BOLD, 14, x + 46.0f, y + 16.0f, maxw - 46.0f, th->ink, 1.0f,
                          0.01f, app->name, strlen(app->name));
        pui_draw_text_fit(c, FONT_SANS_BOLD, 8, x + 46.0f, y + 31.0f, maxw - 46.0f, th->muted, 0.95f,
                          0.10f, app->category, strlen(app->category));
        y += 40.0f;
        int n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->ink_soft, app->purpose, 0.96f);
        y += (float)n * 13.0f + 7.0f;

        y = section_label(c, th, x, y, "BINARY");
        int ok = s->ready[appi] != 0;
        const char *status_text = ok ? "Ready" : "Missing (not built)";
        pui_draw_text_fit(c, FONT_SANS_BOLD, 9, x, y, maxw, ok ? pui_color_ok(th) : pui_color_warn(th),
                          1.0f, 0.01f, status_text, strlen(status_text));
        y += 14.0f;
        n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 3, th->ink_soft, s->binaries[appi], 1.0f);
        y += (float)n * 13.0f + 3.0f;
        if (!ok) {
            n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted,
                             "Build the app or pass the right --suite-root, then press Ctrl+R.", 0.95f);
            y += (float)n * 13.0f + 3.0f;
        }
        y += 4.0f;

        y = section_label(c, th, x, y, "LAUNCH COMMAND");
        char cmd[2400];
        hub_expected_command(s->binaries[appi], s->file, app->accepts_file, cmd, sizeof(cmd));
        n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 3, th->ink_soft, cmd, 1.0f);
        y += (float)n * 13.0f + 6.0f;

        y = section_label(c, th, x, y, "FILE ARGUMENT");
        if (s->file[0]) {
            n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->ink_soft, s->file, 1.0f);
            y += (float)n * 13.0f + 2.0f;
            if (app->accepts_file) {
                const char *msg = "Passed as the first positional argument.";
                pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, pui_color_ok(th), 0.98f, 0.0f, msg,
                                  strlen(msg));
            } else {
                const char *msg = "Not passed: this app takes no file argument.";
                pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, pui_color_warn(th), 0.98f, 0.0f, msg,
                                  strlen(msg));
            }
            y += 16.0f;
        } else {
            n = draw_wrapped(c, FONT_SANS, 9, x, y, maxw, 13.0f, 2, th->muted,
                             app->accepts_file
                                 ? "No file chosen (optional). Open File (Ctrl+O) picks one."
                                 : "No file chosen. This app takes no file argument.",
                             0.95f);
            y += (float)n * 13.0f + 3.0f;
        }
        y += 3.0f;

        y = section_label(c, th, x, y, "DOCS");
        snprintf(line, sizeof(line), "%s/%s/README.md", s->suite_root, app->id);
        n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->ink_soft, line, 1.0f);
        y += (float)n * 13.0f + 5.0f;
    }

    if (y + 42.0f < bottom) {
        y = section_label(c, th, x, y, "SUITE");
        int n = draw_wrapped(c, FONT_MONO, 9, x, y, maxw, 13.0f, 2, th->ink_soft, s->suite_root, 1.0f);
        y += (float)n * 13.0f + 2.0f;
        snprintf(line, sizeof(line), "%d of %d apps ready \xC2\xB7 %d shown", ready_count_draw(s),
                 hub_app_count(), s->nfilt);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
        y += 16.0f;
    }
    if (s->nrecents > 0 && y + 30.0f < bottom) {
        y = section_label(c, th, x, y, "RECENT FILES (SESSION)");
        int shown = 0;
        for (int i = 0; i < s->nrecents && shown < 4; i++) {
            if (y + 13.0f > bottom) break;
            pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.96f, 0.0f, s->recents[i],
                              strlen(s->recents[i]));
            y += 14.0f;
            shown++;
        }
        y += 5.0f;
    }
    static const char *hints[] = {
        "Enter or Launch starts the selected app; Open File (Ctrl+O) picks an optional file.",
        "Enter in the search field launches the selected app; Up/Down select; wheel scrolls.",
        "Ctrl+R rescans binaries after building; Copy (Ctrl+C) copies the launch command.",
        "Esc leaves the field, then clears the filter, then clears the chosen file.",
        "Recent files are kept for this session only; prettybox CLI is run from a terminal."
    };
    if (y + 28.0f < bottom) {
        y = section_label(c, th, x, y, "HINTS");
        draw_help_lines(c, x, y, maxw, bottom, hints, sizeof(hints) / sizeof(hints[0]), th->muted);
    }
}

void hub_draw(HubState *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    hub_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_filter_row(s, ui);
    draw_list_panel(s, ui);
    draw_inspector(s, ui);
}
