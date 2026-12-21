/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - docpretty drawing: Markdown source editor with line numbers,
 * selection and cursor; rendered preview from mdpretty's layout display list;
 * Inspector with document stats, outline, Markdown cheatsheet and shortcuts. */
#include "app.h"
#include "pc.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static void header_text(Canvas *c, const Theme *th, PuiRect h, const char *title, const char *right)
{
    gfx_draw_text(c, FONT_SANS_BOLD, 9, h.x + 2.0f, h.y + 16.0f, th->muted, 1.0f, title,
                  strlen(title), 0.14f);
    if (right && right[0])
        pui_draw_text_right(c, FONT_SANS, 9, h.x + h.w - 2.0f, h.y + 16.0f, th->muted, 0.95f, 0.0f,
                            right, strlen(right));
}

static void draw_scrollbar(Canvas *c, const Theme *th, PuiRect track, float content, float view,
                           float scroll)
{
    if (track.h <= 0.0f || content <= view || content <= 1.0f) return;
    gfx_fill_round_rect(c, track.x + 2.0f, track.y, 4.0f, track.h, 2.0f, th->border, 0.25f);
    float thh = track.h * view / content;
    if (thh < 28.0f) thh = 28.0f;
    if (thh > track.h) thh = track.h;
    float maxs = content - view;
    float frac = maxs > 0.0f ? scroll / maxs : 0.0f;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    float y = track.y + (track.h - thh) * frac;
    gfx_fill_round_rect(c, track.x, y, track.w, thh, 2.5f, th->accent, 0.72f);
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

static void draw_source(DocApp *a, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    DocLayout *L = &a->L;
    panel_base(c, th, L->ed_panel);
    char right[80];
    snprintf(right, sizeof(right), "%d lines", doc_line_count(&a->doc));
    header_text(c, th, L->ed_header, "SOURCE", right);
    PuiRect b = L->ed_body;
    gfx_fill_round_rect(c, b.x, b.y, b.w, b.h, 8.0f, th->code_panel, 1.0f);
    gfx_stroke_round_rect(c, b.x + 0.5f, b.y + 0.5f, b.w - 1.0f, b.h - 1.0f, 7.5f, 1.0f,
                          th->code_border, 0.9f);
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(b.x), (int)floorf(b.y), (int)ceilf(b.x + b.w),
                    (int)ceilf(b.y + b.h));
    int nlines = doc_line_count(&a->doc);
    int vis = L->ed_vis_lines;
    float text_x = b.x + 42.0f;
    float hscroll = a->ed_hscroll;
    int cur_line = 1, cur_col = 1;
    doc_cursor_line_col(&a->doc, &cur_line, &cur_col);
    (void)cur_col;
    /* Gutter line numbers. */
    for (int j = 0; j < vis; j++) {
        int idx = a->ed_top_line + j;
        if (idx >= nlines) break;
        float cy = b.y + (float)j * L->line_h + L->line_h * 0.5f;
        float base = pui_centered_baseline(FONT_MONO, 9, cy);
        char num[32];
        snprintf(num, sizeof(num), "%d", idx + 1);
        uint32_t col = (idx == cur_line - 1) ? th->accent : th->code_muted;
        pui_draw_text_right(c, FONT_MONO, 9, b.x + 34.0f, base, col, 0.95f, 0.0f, num, strlen(num));
    }
    /* Text area clip so horizontally scrolled text never paints over the gutter. */
    canvas_set_clip(c, (int)floorf(text_x - 1.0f), (int)floorf(b.y),
                    (int)ceilf(b.x + b.w), (int)ceilf(b.y + b.h));
    size_t sel_a = doc_sel_start(&a->doc), sel_b = doc_sel_end(&a->doc);
    for (int j = 0; j < vis; j++) {
        int idx = a->ed_top_line + j;
        if (idx >= nlines) break;
        size_t ls = 0, le = 0;
        doc_line_bounds(&a->doc, idx, &ls, &le);
        float y = b.y + (float)j * L->line_h;
        float cy = y + L->line_h * 0.5f;
        float base = pui_centered_baseline(FONT_MONO, 10, cy);
        if (sel_b > sel_a) {
            size_t s1 = sel_a > ls ? sel_a : ls;
            size_t s2 = sel_b < le ? sel_b : le;
            if (s2 > s1) {
                float x1 = text_x + gfx_text_width(FONT_MONO, 10, a->doc.text + ls, s1 - ls, 0.0f) -
                           hscroll;
                float x2 = text_x + gfx_text_width(FONT_MONO, 10, a->doc.text + ls, s2 - ls, 0.0f) -
                           hscroll;
                if (x2 > x1) gfx_fill_rect(c, x1, y + 2.0f, x2 - x1, L->line_h - 4.0f, th->selection,
                                           0.75f);
            } else if (ls == le && sel_a <= ls && sel_b > le) {
                gfx_fill_rect(c, text_x - hscroll, y + 2.0f, 4.0f, L->line_h - 4.0f, th->selection,
                              0.75f);
            }
        }
        if (le > ls)
            gfx_draw_text(c, FONT_MONO, 10, text_x - hscroll, base, th->code_text, 1.0f,
                          a->doc.text + ls, le - ls, 0.0f);
        else if (a->doc.len == 0) {
            const char *ph = "Start writing Markdown \xE2\x80\xA6";
            gfx_draw_text(c, FONT_MONO, 10, text_x, base, th->code_muted, 0.72f, ph, strlen(ph), 0.0f);
        }
        if (idx == cur_line - 1) {
            size_t cp = a->doc.cursor;
            if (cp < ls) cp = ls;
            if (cp > le) cp = le;
            float cx = text_x + gfx_text_width(FONT_MONO, 10, a->doc.text + ls, cp - ls, 0.0f) -
                       hscroll;
            if (cx >= text_x - 1.0f && cx <= b.x + b.w)
                gfx_fill_rect(c, cx, y + 2.0f, 1.5f, L->line_h - 4.0f, th->accent, 1.0f);
        }
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    draw_scrollbar(c, th, L->ed_scroll_track, (float)nlines, (float)vis, (float)a->ed_top_line);
}

static void draw_op(Canvas *c, const Theme *th, LayoutOp *op, float x0, float y0, float vx0, float vx1,
                    float vy0, float vy1)
{
    (void)vx0;
    (void)vx1;
    if (op->kind == OP_RECT) {
        float y = y0 + op->y;
        if (y + op->h < vy0 - 2.0f || y > vy1 + 2.0f) return;
        float x = x0 + op->x;
        if (op->stroke)
            gfx_stroke_round_rect(c, x, y, op->w, op->h, op->r, op->thickness, op->color, op->alpha);
        else
            gfx_fill_round_rect(c, x, y, op->w, op->h, op->r, op->color, op->alpha);
    } else if (op->kind == OP_TEXT) {
        float y = y0 + op->y;
        if (y < vy0 - 8.0f || y - (float)op->px * 1.5f > vy1 + 8.0f) return;
        float x = x0 + op->x;
        if (op->text && op->len > 0) {
            float xend = gfx_draw_text(c, op->face, op->px, x, y, op->color, op->alpha, op->text,
                                       (size_t)op->len, op->r);
            if (xend < -8.0f) return;
            float tw = xend - x - (op->r != 0.0f ? op->r : 0.0f);
            if (op->underline)
                gfx_fill_round_rect(c, x, y + (float)op->px * 0.25f, tw, fmaxf(1.0f, 1.2f), 0.5f,
                                    th->accent, 0.55f);
            if (op->strike)
                gfx_fill_round_rect(c, x, y - (float)op->px * 0.29f, tw, fmaxf(1.0f, 1.3f), 0.5f,
                                    op->color, 0.85f);
        }
    } else if (op->kind == OP_IMAGE) {
        float y = y0 + op->y;
        if (y + op->h < vy0 - 2.0f || y > vy1 + 2.0f) return;
        float x = x0 + op->x;
        gfx_draw_image_rounded(c, op->pixels, op->iw, op->ih, x, y, op->w, op->h, op->r, op->alpha);
    }
}

static void draw_preview(DocApp *a, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    DocLayout *L = &a->L;
    panel_base(c, th, L->pv_panel);
    char right[80];
    int words = a->md ? (int)md_word_count(a->md) : 0;
    snprintf(right, sizeof(right), "%d words", words);
    header_text(c, th, L->pv_header, "PREVIEW", right);
    PuiRect b = L->pv_body;
    gfx_fill_round_rect(c, b.x, b.y, b.w, b.h, 8.0f, th->card, 1.0f);
    gfx_stroke_round_rect(c, b.x + 0.5f, b.y + 0.5f, b.w - 1.0f, b.h - 1.0f, 7.5f, 1.0f,
                          th->card_border, 0.9f);
    int ox0, oy0, ox1, oy1;
    clip_save(c, &ox0, &oy0, &ox1, &oy1);
    canvas_set_clip(c, (int)floorf(b.x), (int)floorf(b.y), (int)ceilf(b.x + b.w),
                    (int)ceilf(b.y + b.h));
    if (a->doc.len == 0) {
        const char *msg = "Nothing to preview yet.";
        const char *sub = "Type Markdown in the source pane on the left.";
        float mw = gfx_text_width(FONT_SANS_BOLD, 12, msg, strlen(msg), 0.0f);
        float sw = gfx_text_width(FONT_SANS, 10, sub, strlen(sub), 0.0f);
        float by = b.y + b.h * 0.5f - 10.0f;
        gfx_draw_text(c, FONT_SANS_BOLD, 12, b.x + (b.w - mw) * 0.5f, by, th->muted, 0.95f, msg,
                      strlen(msg), 0.0f);
        gfx_draw_text(c, FONT_SANS, 10, b.x + (b.w - sw) * 0.5f, by + 22.0f, th->muted, 0.85f, sub,
                      strlen(sub), 0.0f);
    } else if (!a->layout_valid) {
        const char *msg = a->preview_error[0] ? a->preview_error : "Preview unavailable.";
        float mw = gfx_text_width(FONT_SANS_BOLD, 11, msg, strlen(msg), 0.0f);
        float by = b.y + b.h * 0.5f;
        gfx_draw_text(c, FONT_SANS_BOLD, 11, b.x + (b.w - mw) * 0.5f, by, th->muted, 0.95f, msg,
                      strlen(msg), 0.0f);
    } else {
        float x0 = b.x, y0 = b.y - (float)a->preview_scroll;
        for (int i = 0; i < a->layout.nops; i++)
            draw_op(c, th, &a->layout.ops[i], x0, y0, b.x, b.x + b.w, b.y, b.y + b.h);
    }
    clip_restore(c, ox0, oy0, ox1, oy1);
    if (a->layout_valid)
        draw_scrollbar(c, th, L->pv_scroll_track, a->layout.height, b.h,
                       (float)a->preview_scroll);
}

static void draw_inspector(DocApp *a, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = a->L.insp_panel;
    panel_base(c, th, p);
    float x = p.x + 12.0f;
    float maxw = p.w - 24.0f;
    float y = p.y + 22.0f;
    float bottom = p.y + p.h - 10.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;

    y = section_label(c, th, x, y, "DOCUMENT");
    if (a->path[0])
        pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 1.0f, a->path);
    else
        pui_draw_text_fit(c, FONT_SANS_BOLD, 10, x, y, maxw, th->ink, 1.0f, 0.0f, "Untitled", 8);
    y += 16.0f;
    if (doc_dirty(&a->doc)) {
        const char *st = "Unsaved changes";
        pui_draw_text_fit(c, FONT_SANS_BOLD, 9, x, y, maxw, pui_color_warn(th), 1.0f, 0.01f, st,
                          strlen(st));
    } else {
        const char *st = "Saved";
        pui_draw_text_fit(c, FONT_SANS_BOLD, 9, x, y, maxw, pui_color_ok(th), 1.0f, 0.01f, st,
                          strlen(st));
    }
    y += 15.0f;
    char line[160];
    int words = a->md ? (int)md_word_count(a->md) : 0;
    int line_no = 1, col = 1;
    doc_cursor_line_col(&a->doc, &line_no, &col);
    snprintf(line, sizeof(line), "%d lines \xC2\xB7 %d words \xC2\xB7 %zu bytes", doc_line_count(&a->doc),
             words, a->doc.len);
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
    y += 14.0f;
    snprintf(line, sizeof(line), "Cursor: line %d, column %d", line_no, col);
    pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
    y += 20.0f;

    if (y + 22.0f < bottom) {
        y = section_label(c, th, x, y, "OUTLINE");
        if (a->layout_valid && a->layout.ntoc > 0) {
            int shown = 0;
            for (int i = 0; i < a->layout.ntoc; i++) {
                if (y + 13.0f > bottom) break;
                const TocEntry *t = &a->layout.toc[i];
                int lvl = t->level < 1 ? 1 : (t->level > 3 ? 3 : t->level);
                float indent = (float)(lvl - 1) * 9.0f;
                char label[260];
                snprintf(label, sizeof(label), "%.*s", (int)(sizeof(label) - 1), t->text ? t->text : "");
                char bullet[280];
                snprintf(bullet, sizeof(bullet), "%s%s", lvl == 1 ? "\xE2\x80\xA2 " : "\xE2\x80\x93 ",
                         label);
                pui_draw_text_fit(c, lvl == 1 ? FONT_SANS_BOLD : FONT_SANS, 9, x + indent, y,
                                  maxw - indent, th->ink_soft, 0.96f, 0.0f, bullet, strlen(bullet));
                y += 14.0f;
                shown++;
                if (shown >= 10) break;
            }
        } else {
            const char *msg = "No headings yet (use #, ##, ###).";
            pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, msg, strlen(msg));
            y += 14.0f;
        }
        y += 8.0f;
    }

    if (y + 20.0f < bottom) {
        y = section_label(c, th, x, y, "MARKDOWN");
        static const char *md_help[] = {
            "# Title, ## Section, ### Subsection",
            "**bold**, *italic*, `code`, ~~strike~~",
            "[link](url) and ![alt](image.png)",
            "- bullet, 1. ordered, > quote, --- rule",
            "```c fenced code``` and | pipe | tables |"
        };
        y = draw_help_lines(c, x, y, maxw, bottom, md_help, sizeof(md_help) / sizeof(md_help[0]),
                            th->muted);
        y += 8.0f;
    }
    if (y + 20.0f < bottom) {
        y = section_label(c, th, x, y, "EDITOR & SHORTCUTS");
        static const char *keys[] = {
            "Ctrl+O open  Ctrl+S save  Ctrl+Shift+S save as",
            "Ctrl+E export HTML  Ctrl+N new  Ctrl+Q quit",
            "Ctrl+Z undo  Ctrl+Y / Ctrl+Shift+Z redo",
            "Ctrl+A select all  Ctrl+C/X/V copy/cut/paste",
            "Shift+arrows or mouse drag select  Tab = 2 spaces",
            "Wheel scrolls the source or preview pane"
        };
        draw_help_lines(c, x, y, maxw, bottom, keys, sizeof(keys) / sizeof(keys[0]), th->muted);
    }
}

void doc_app_draw(DocApp *a, PuiApp *ui)
{
    if (!a || !ui || !ui->canvas.px) return;
    doc_app_layout(a, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    doc_app_preview_rebuild(a, ui, a->L.pv_body.w);    pui_draw_card(c, th, a->L.card.x, a->L.card.y, a->L.card.w, a->L.card.h, 16.0f, 1);
    draw_source(a, ui);
    draw_preview(a, ui);
    draw_inspector(a, ui);
}
