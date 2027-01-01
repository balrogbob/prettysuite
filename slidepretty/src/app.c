/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - slidepretty: slide list, current-slide Markdown editor, 16:9
 * rendered slide, presentation mode, deck file I/O and HTML export. */
#include "app.h"
#include "font.h"
#include "pc.h"
#include "x11.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef XK_BackSpace
#define XK_BackSpace 0xFF08u
#define XK_Tab 0xFF09u
#define XK_Return 0xFF0Du
#define XK_Escape 0xFF1Bu
#define XK_Home 0xFF50u
#define XK_Left 0xFF51u
#define XK_Up 0xFF52u
#define XK_Right 0xFF53u
#define XK_Down 0xFF54u
#define XK_Page_Up 0xFF55u
#define XK_Page_Down 0xFF56u
#define XK_End 0xFF57u
#define XK_Delete 0xFFFFu
#define XK_KP_Enter 0xFF8Du
#endif
#ifndef XK_F5
#define XK_F5 0xFFC2u
#endif

static int in_rect(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)x < r.x + r.w &&
           (float)y >= r.y && (float)y < r.y + r.h;
}

void slide_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", msg);
    pui_mark_dirty(ui);
}

static void app_error(SlideApp *a, PuiApp *ui, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->last_error, sizeof(a->last_error), fmt, ap);
    va_end(ap);
    pui_set_status(ui, 6.0, "%s", a->last_error);
    pui_mark_dirty(ui);
}

static void dirname_of(const char *path, char *out, size_t cap)
{
    snprintf(out, cap, "%s", path && path[0] ? path : ".");
    char *slash = NULL;
    for (char *p = out; *p; p++) if (*p == '/' || *p == '\\') slash = p;
    if (!slash) { snprintf(out, cap, "."); return; }
    if (slash == out) slash[1] = '\0';
    else *slash = '\0';
}

static int resolve_path(const char *in, char *out, size_t cap)
{
    char src[SLIDE_PATH_MAX];
    snprintf(src, sizeof(src), "%.*s", (int)(sizeof(src) - 1), in ? in : "");
    if (pc_path_abs(src, out, cap) != 0) snprintf(out, cap, "%s", src);
    pc_path_slashes(out);
    size_t n = strlen(out);
    while (n > 1 && out[n - 1] == '/') out[--n] = '\0';
    return 0;
}

static char *dup_str(const char *s)
{
    size_t n = s ? strlen(s) : 0;
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    if (n) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

int slide_app_dirty(SlideApp *a)
{
    char *out = NULL;
    size_t n = 0;
    if (deck_join(&a->deck, &out, &n) != 0) return 1;
    int d = n != a->saved_len ||
            (n > 0 && (!a->saved_deck || memcmp(out, a->saved_deck, n) != 0));
    free(out);
    return d;
}

void slide_app_update_labels(SlideApp *a, PuiApp *ui)
{
    const char *base = a->path[0] ? pc_basename(a->path) : "Untitled";
    pui_set_title(ui, "slidepretty \xE2\x80\x94 %s%s", base, slide_app_dirty(a) ? " *" : "");
    pui_set_chip(ui, "sl");
}

void slide_app_update_status_right(SlideApp *a, PuiApp *ui)
{
    int line = 1, col = 1;
    doc_cursor_line_col(&a->ed, &line, &col);
    int total = a->deck.nslides > 0 ? a->deck.nslides : 1;
    if (a->presenting)
        pui_set_status_right(ui, "Presentation \xC2\xB7 slide %d / %d", a->cur + 1, total);
    else
        pui_set_status_right(ui, "Slide %d / %d \xC2\xB7 Ln %d, Col %d \xC2\xB7 %s", a->cur + 1, total,
                             line, col, slide_app_dirty(a) ? "unsaved" : "saved");
}

static void panel_rect(PuiRect *panel, PuiRect *header, PuiRect *body)
{
    header->x = panel->x + 10.0f;
    header->y = panel->y + 8.0f;
    header->w = panel->w - 20.0f;
    header->h = 24.0f;
    body->x = panel->x + 8.0f;
    body->y = panel->y + 36.0f;
    body->w = panel->w - 28.0f;
    body->h = panel->h - 44.0f;
    if (body->h < 40.0f) body->h = 40.0f;
    if (body->w < 40.0f) body->w = 40.0f;
}

void slide_app_layout(SlideApp *a, PuiApp *ui)
{
    SlideLayout *L = &a->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    memset(L, 0, sizeof(*L));
    L->card = (PuiRect){ cx, cy, cw, ch };
    if (a->presenting) {
        float pad = 16.0f;
        float aw = cw - 2.0f * pad, ah = ch - 2.0f * pad;
        if (aw < 40.0f) aw = 40.0f;
        if (ah < 40.0f) ah = 40.0f;
        float w = aw, h = w * 9.0f / 16.0f;
        if (h > ah) { h = ah; w = h * 16.0f / 9.0f; }
        L->present_rect = (PuiRect){ cx + (cw - w) * 0.5f, cy + (ch - h) * 0.5f, w, h };
        L->slide_rect = L->present_rect;
        L->line_h = 18.0f;
        L->char_w = gfx_text_width(FONT_MONO, 10, "M", 1, 0.0f);
        if (L->char_w <= 0.0f) L->char_w = 7.0f;
        L->ed_vis_lines = 1;
        L->slide_vis_rows = 1;
        return;
    }
    float pad = 10.0f;
    float ux = cx + pad, uy = cy + pad, uw = cw - 2.0f * pad, uh = ch - 2.0f * pad;
    float sw = cw >= 1150.0f ? 220.0f : 180.0f;
    float iw = cw >= 1150.0f ? 230.0f : 190.0f;
    float gap = 10.0f;
    float center_w = uw - sw - iw - 2.0f * gap;
    if (center_w < 260.0f) {
        iw = 160.0f;
        sw = 160.0f;
        center_w = uw - sw - iw - 2.0f * gap;
        if (center_w < 240.0f) center_w = 240.0f;
    }
    L->side_panel = (PuiRect){ ux, uy, sw, uh };
    L->side_header = (PuiRect){ ux + 10.0f, uy + 8.0f, sw - 20.0f, 24.0f };
    float footer_h = 88.0f;
    L->side_body = (PuiRect){ ux + 8.0f, uy + 36.0f, sw - 24.0f, uh - 36.0f - footer_h - 6.0f };
    if (L->side_body.h < 40.0f) L->side_body.h = 40.0f;
    float bw = (sw - 28.0f) * 0.5f;
    if (bw < 40.0f) bw = 40.0f;
    float fx1 = ux + 10.0f, fx2 = fx1 + bw + 8.0f, fy1 = uy + uh - footer_h + 10.0f;
    L->side_btn_add = (PuiRect){ fx1, fy1, bw, 30.0f };
    L->side_btn_del = (PuiRect){ fx2, fy1, bw, 30.0f };
    L->side_btn_up = (PuiRect){ fx1, fy1 + 38.0f, bw, 30.0f };
    L->side_btn_down = (PuiRect){ fx2, fy1 + 38.0f, bw, 30.0f };
    L->side_scroll_track = (PuiRect){ ux + sw - 14.0f, L->side_body.y, 6.0f, L->side_body.h };

    float cxx = ux + sw + gap;
    float canvas_h = center_w * 9.0f / 16.0f + 58.0f;
    if (canvas_h > uh * 0.58f) canvas_h = uh * 0.58f;
    if (canvas_h < 150.0f) canvas_h = 150.0f;
    float source_h = uh - canvas_h - gap;
    if (source_h < 120.0f) { source_h = 120.0f; canvas_h = uh - source_h - gap; }
    L->canvas_panel = (PuiRect){ cxx, uy, center_w, canvas_h };
    L->canvas_header = (PuiRect){ cxx + 10.0f, uy + 8.0f, center_w - 20.0f, 24.0f };
    float avw = center_w - 20.0f, avh = canvas_h - 44.0f;
    if (avw < 40.0f) avw = 40.0f;
    if (avh < 40.0f) avh = 40.0f;
    float sw2 = avw, sh2 = sw2 * 9.0f / 16.0f;
    if (sh2 > avh) { sh2 = avh; sw2 = sh2 * 16.0f / 9.0f; }
    L->slide_rect = (PuiRect){ cxx + (center_w - sw2) * 0.5f,
                               uy + 34.0f + (avh - sh2) * 0.5f, sw2, sh2 };
    L->source_panel = (PuiRect){ cxx, uy + canvas_h + gap, center_w, source_h };
    panel_rect(&L->source_panel, &L->source_header, &L->source_body);
    L->source_scroll_track = (PuiRect){ L->source_panel.x + L->source_panel.w - 14.0f,
                                        L->source_body.y, 6.0f, L->source_body.h };
    L->insp_panel = (PuiRect){ cxx + center_w + gap, uy, iw, uh };
    L->line_h = 18.0f;
    L->char_w = gfx_text_width(FONT_MONO, 10, "M", 1, 0.0f);
    if (L->char_w <= 0.0f) L->char_w = 7.0f;
    int vis = (int)(L->source_body.h / L->line_h);
    if (vis < 1) vis = 1;
    L->ed_vis_lines = vis;
    int rows = (int)(L->side_body.h / 34.0f);
    if (rows < 1) rows = 1;
    L->slide_vis_rows = rows;
    int n = doc_line_count(&a->ed);
    int max_top = n - vis;
    if (max_top < 0) max_top = 0;
    if (a->ed_top_line < 0) a->ed_top_line = 0;
    if (a->ed_top_line > max_top) a->ed_top_line = max_top;
    int max_scroll = a->deck.nslides - rows;
    if (max_scroll < 0) max_scroll = 0;
    if (a->slide_scroll > max_scroll) a->slide_scroll = max_scroll;
    if (a->slide_scroll < 0) a->slide_scroll = 0;
    if (a->cur < a->slide_scroll) a->slide_scroll = a->cur;
    if (a->cur >= a->slide_scroll + rows) a->slide_scroll = a->cur - rows + 1;
    if (a->slide_scroll < 0) a->slide_scroll = 0;
    if (a->slide_scroll > max_scroll) a->slide_scroll = max_scroll;
}

void slide_app_preview_rebuild(SlideApp *a, PuiApp *ui, float width)
{
    if (width < 200.0f) width = 200.0f;
    if (!a->layout_dirty && a->layout_valid && fabsf(a->layout_width - width) < 0.5f &&
        a->layout_dark == ui->dark)
        return;
    if (a->layout_valid) {
        layout_free(&a->layout);
        a->layout_valid = 0;
    }
    if (a->md) { md_free(a->md); a->md = NULL; }
    memset(&a->layout, 0, sizeof(a->layout));
    a->preview_error[0] = '\0';
    a->layout_width = width;
    a->layout_dirty = 0;
    a->layout_dark = ui->dark;
    if (a->cur < 0 || a->cur >= a->deck.nslides) return;
    const Slide *s = &a->deck.slides[a->cur];
    a->md = md_parse(s->src ? s->src : "", s->len);
    if (!a->md) {
        snprintf(a->preview_error, sizeof(a->preview_error), "Cannot parse this slide.");
        return;
    }
    if (a->path[0]) dirname_of(a->path, a->layout_base, sizeof(a->layout_base));
    else if (a->asset_base[0]) snprintf(a->layout_base, sizeof(a->layout_base), "%s", a->asset_base);
    else snprintf(a->layout_base, sizeof(a->layout_base), ".");
    if (layout_build(&a->layout, a->md, ui->th, a->layout_base, width, 1.0f) != 0) {
        snprintf(a->preview_error, sizeof(a->preview_error), "Cannot lay out this slide.");
        layout_free(&a->layout);
        memset(&a->layout, 0, sizeof(a->layout));
        return;
    }
    a->layout_valid = 1;
}

static void ensure_cursor_visible(SlideApp *a)
{
    SlideLayout *L = &a->L;
    int line = 1, col = 1;
    doc_cursor_line_col(&a->ed, &line, &col);
    int li = line - 1;
    if (li < a->ed_top_line) a->ed_top_line = li;
    if (li >= a->ed_top_line + L->ed_vis_lines) a->ed_top_line = li - L->ed_vis_lines + 1;
    int n = doc_line_count(&a->ed);
    int max_top = n - L->ed_vis_lines;
    if (max_top < 0) max_top = 0;
    if (a->ed_top_line > max_top) a->ed_top_line = max_top;
    if (a->ed_top_line < 0) a->ed_top_line = 0;
    size_t ls = 0, le = 0;
    doc_line_bounds(&a->ed, li, &ls, &le);
    size_t cursor = a->ed.cursor;
    if (cursor < ls) cursor = ls;
    if (cursor > le) cursor = le;
    float x = gfx_text_width(FONT_MONO, 10, a->ed.text + ls, cursor - ls, 0.0f);
    float textw = L->source_body.w - 38.0f - 6.0f;
    if (textw < 40.0f) textw = 40.0f;
    if (x < a->ed_hscroll) a->ed_hscroll = x;
    if (x > a->ed_hscroll + textw - 14.0f) a->ed_hscroll = x - textw + 14.0f;
    if (a->ed_hscroll < 0.0f) a->ed_hscroll = 0.0f;
}

static int sync_editor(SlideApp *a)
{
    if (a->cur < 0 || a->cur >= a->deck.nslides) return -1;
    return deck_set_slide(&a->deck, a->cur, a->ed.text ? a->ed.text : "", a->ed.len);
}

static void refresh_after_edit(SlideApp *a, PuiApp *ui, int ensure)
{
    if (sync_editor(a) != 0) app_error(a, ui, "Out of memory updating the slide");
    slide_app_layout(a, ui);
    if (ensure) ensure_cursor_visible(a);
    a->layout_dirty = 1;
    slide_app_update_labels(a, ui);
    slide_app_update_status_right(a, ui);
    pui_mark_dirty(ui);
}

static void load_current_slide(SlideApp *a)
{
    if (a->deck.nslides <= 0) return;
    if (a->cur < 0) a->cur = 0;
    if (a->cur >= a->deck.nslides) a->cur = a->deck.nslides - 1;
    const Slide *s = &a->deck.slides[a->cur];
    doc_set_text(&a->ed, s->src ? s->src : "", s->len, 1);
    a->ed_top_line = 0;
    a->ed_hscroll = 0.0f;
    a->layout_dirty = 1;
    a->ed_drag = 0;
}

static void ensure_slide_visible(SlideApp *a, PuiApp *ui)
{
    slide_app_layout(a, ui);
    int rows = a->L.slide_vis_rows;
    if (rows < 1) rows = 1;
    int max_scroll = a->deck.nslides - rows;
    if (max_scroll < 0) max_scroll = 0;
    if (a->cur < a->slide_scroll) a->slide_scroll = a->cur;
    if (a->cur >= a->slide_scroll + rows) a->slide_scroll = a->cur - rows + 1;
    if (a->slide_scroll < 0) a->slide_scroll = 0;
    if (a->slide_scroll > max_scroll) a->slide_scroll = max_scroll;
}

/* ------------------------------------------------------------------ */
/* File operations                                                     */
/* ------------------------------------------------------------------ */

static int load_file(SlideApp *a, PuiApp *ui, const char *path)
{
    char full[SLIDE_PATH_MAX], err[200] = "";
    resolve_path(path, full, sizeof(full));
    int is_pptx = pc_ci_ends_with(full, ".pptx");
    Deck nd;
    deck_init(&nd);
    if (is_pptx) {
        char perr[256] = "";
        if (deck_import_pptx(full, &nd, perr, sizeof(perr)) != 0) {
            deck_free(&nd);
            app_error(a, ui, "Cannot import %s: %s", pc_basename(full), perr[0] ? perr : "invalid PowerPoint package");
            return -1;
        }
        char *canon = NULL;
        size_t cn = 0;
        if (deck_join(&nd, &canon, &cn) != 0) {
            deck_free(&nd);
            app_error(a, ui, "Out of memory importing %s", pc_basename(full));
            return -1;
        }
        deck_free(&a->deck);
        a->deck = nd;
        /* Imported Markdown is unsaved: save-as prompts for a .md path. */
        free(a->saved_deck);
        a->saved_deck = NULL;
        a->saved_len = 0;
        free(canon);
        a->path[0] = '\0';
        pc_dirname(full, a->asset_base, sizeof(a->asset_base));
        a->cur = 0;
        a->slide_scroll = 0;
        a->presenting = 0;
        load_current_slide(a);
        a->layout_dirty = 1;
        a->last_error[0] = '\0';
        a->preview_error[0] = '\0';
        slide_app_layout(a, ui);
        ensure_cursor_visible(a);
        slide_app_update_labels(a, ui);
        slide_app_update_status_right(a, ui);
        slide_status(ui, 3.0, "Imported %s as unsaved Markdown \xC2\xB7 %d slides", pc_basename(full), a->deck.nslides);
        pui_mark_dirty(ui);
        return 0;
    }
    size_t len = 0;
    char *text = pc_read_text(full, DOC_MAX_FILE, &len, err, sizeof(err));
    if (!text) {
        app_error(a, ui, "Cannot open %s: %s", pc_basename(full), err[0] ? err : "read failed");
        deck_free(&nd);
        return -1;
    }
    for (size_t i = 0; i < len; i++) if (text[i] == '\0') text[i] = ' ';
    if (deck_split(&nd, text, len) != 0) {
        free(text);
        deck_free(&nd);
        app_error(a, ui, "Cannot split %s into slides (too many or out of memory)", pc_basename(full));
        return -1;
    }
    free(text);
    char *canon = NULL;
    size_t cn = 0;
    if (deck_join(&nd, &canon, &cn) != 0) {
        deck_free(&nd);
        app_error(a, ui, "Out of memory loading %s", pc_basename(full));
        return -1;
    }
    deck_free(&a->deck);
    a->deck = nd;
    free(a->saved_deck);
    a->saved_deck = canon;
    a->saved_len = cn;
    snprintf(a->path, sizeof(a->path), "%s", full);
    a->asset_base[0] = '\0';
    a->cur = 0;
    a->slide_scroll = 0;
    a->presenting = 0;
    load_current_slide(a);
    a->layout_dirty = 1;
    a->last_error[0] = '\0';
    a->preview_error[0] = '\0';
    slide_app_layout(a, ui);
    ensure_cursor_visible(a);
    slide_app_update_labels(a, ui);
    slide_app_update_status_right(a, ui);
    slide_status(ui, 3.0, "Opened %s \xC2\xB7 %d slides", pc_basename(a->path), a->deck.nslides);
    pui_mark_dirty(ui);
    return 0;
}

static int save_to(SlideApp *a, PuiApp *ui, const char *path)
{
    if (!path || !path[0]) {
        slide_status(ui, 2.5, "No file name entered");
        return -1;
    }
    if (sync_editor(a) != 0) {
        app_error(a, ui, "Out of memory preparing the deck");
        return -1;
    }
    char *joined = NULL;
    size_t jn = 0;
    if (deck_join(&a->deck, &joined, &jn) != 0) {
        app_error(a, ui, "Out of memory saving the deck");
        return -1;
    }
    char full[SLIDE_PATH_MAX], err[200] = "";
    resolve_path(path, full, sizeof(full));
    if (pc_write_file_atomic(full, joined, jn, err, sizeof(err)) != 0) {
        free(joined);
        app_error(a, ui, "Save failed: %s", err[0] ? err : "write failed");
        return -1;
    }
    free(a->saved_deck);
    a->saved_deck = joined;
    a->saved_len = jn;
    snprintf(a->path, sizeof(a->path), "%s", full);
    a->asset_base[0] = '\0';
    doc_mark_saved(&a->ed);
    a->layout_dirty = 1;
    slide_app_update_labels(a, ui);
    slide_app_update_status_right(a, ui);
    slide_status(ui, 3.0, "Saved %s \xC2\xB7 %d slides \xC2\xB7 %zu bytes", pc_basename(a->path),
                 a->deck.nslides, jn);
    pui_mark_dirty(ui);
    return 0;
}

static void prompt_cb(PuiApp *ui, const char *text)
{
    SlideApp *a = (SlideApp *)ui->user;
    int mode = a->prompt_mode;
    a->prompt_mode = SLIDE_PROMPT_NONE;
    if (!text || !text[0]) {
        slide_status(ui, 2.5, "No path entered");
        return;
    }
    if (mode == SLIDE_PROMPT_SAVE_AS) {
        save_to(a, ui, text);
    } else if (mode == SLIDE_PROMPT_EXPORT) {
        if (sync_editor(a) != 0) {
            app_error(a, ui, "Out of memory preparing the export");
            return;
        }
        char full[SLIDE_PATH_MAX], err[256] = "";
        resolve_path(text, full, sizeof(full));
        int as_pptx = pc_ci_ends_with(full, ".pptx");
        unsigned char *bytes = NULL;
        size_t olen = 0;
        const char *hint = a->path[0] ? pc_basename(a->path) : "Slides";
        if (as_pptx) {
            char pbase[SLIDE_PATH_MAX];
            if (a->path[0]) { pc_dirname(a->path, pbase, sizeof(pbase)); if (!pbase[0]) snprintf(pbase, sizeof(pbase), "."); }
            else snprintf(pbase, sizeof(pbase), ".");
            if (deck_export_pptx_ex(&a->deck, hint, pbase, &bytes, &olen, err, sizeof(err)) != 0) {
                app_error(a, ui, "Export failed: %s", err[0] ? err : "cannot build PPTX");
                return;
            }
        } else {
            char *html = NULL;
            if (deck_export_html(&a->deck, hint, &html, &olen, err, sizeof(err)) != 0) {
                app_error(a, ui, "Export failed: %s", err[0] ? err : "cannot build HTML");
                return;
            }
            bytes = (unsigned char *)html;
        }
        int rc = pc_write_file_atomic(full, bytes, olen, err, sizeof(err));
        free(bytes);
        if (rc != 0) {
            app_error(a, ui, "Export failed: %s", err[0] ? err : "write failed");
            return;
        }
        slide_status(ui, 3.0, "Exported presentation %s to %s \xC2\xB7 %zu bytes", as_pptx ? "PPTX" : "HTML",
                     pc_basename(full), olen);
    }
}

static void save_current(SlideApp *a, PuiApp *ui)
{
    if (!a->path[0]) {
        a->prompt_mode = SLIDE_PROMPT_SAVE_AS;
        pui_prompt_open(ui, "Save slide deck", "slides.md",
                        "File path (absolute or relative to the current directory)", prompt_cb);
        return;
    }
    save_to(a, ui, a->path);
}

static void save_as_prompt(SlideApp *a, PuiApp *ui)
{
    a->prompt_mode = SLIDE_PROMPT_SAVE_AS;
    pui_prompt_open(ui, "Save slide deck as", a->path[0] ? a->path : "slides.md",
                    "File path (absolute or relative to the current directory)", prompt_cb);
}

static void export_prompt(SlideApp *a, PuiApp *ui)
{
    char hint[SLIDE_PATH_MAX];
    if (a->path[0]) {
        snprintf(hint, sizeof(hint), "%s", a->path);
        char *slash = NULL;
        for (char *p = hint; *p; p++) if (*p == '/' || *p == '\\') slash = p;
        char *dot = strrchr(hint, '.');
        size_t keep = (dot && (!slash || dot > slash)) ? (size_t)(dot - hint) : strlen(hint);
        if (keep > sizeof(hint) - 7) keep = sizeof(hint) - 7;
        memmove(hint + keep, ".html", 6);
        hint[keep + 5] = '\0';
    } else {
        snprintf(hint, sizeof(hint), "slides.html");
    }
    a->prompt_mode = SLIDE_PROMPT_EXPORT;
    pui_prompt_open(ui, "Export presentation HTML or PPTX", hint,
                    "Output path: .html for a web deck or .pptx for PowerPoint (absolute or relative)", prompt_cb);
}

static void reset_to_new(SlideApp *a, PuiApp *ui)
{
    deck_free(&a->deck);
    deck_init(&a->deck);
    deck_split(&a->deck, "", 0);
    free(a->saved_deck);
    a->saved_deck = NULL;
    a->saved_len = 0;
    a->path[0] = '\0';
    a->cur = 0;
    a->slide_scroll = 0;
    a->presenting = 0;
    load_current_slide(a);
    a->layout_dirty = 1;
    a->last_error[0] = '\0';
    a->preview_error[0] = '\0';
    slide_app_layout(a, ui);
    slide_app_update_labels(a, ui);
    slide_app_update_status_right(a, ui);
}

static void do_new(SlideApp *a, PuiApp *ui)
{
    reset_to_new(a, ui);
    slide_status(ui, 3.0, "New deck \xC2\xB7 Ctrl+Enter adds a slide");
    pui_mark_dirty(ui);
}

static void pending_confirm_cb(PuiApp *ui, int yes)
{
    SlideApp *a = (SlideApp *)ui->user;
    int action = a->pending;
    char path[SLIDE_PATH_MAX];
    snprintf(path, sizeof(path), "%s", a->pending_path);
    a->pending = SLIDE_PENDING_NONE;
    a->pending_path[0] = '\0';
    if (!yes) {
        slide_status(ui, 2.0, "Cancelled");
        return;
    }
    if (action == SLIDE_PENDING_NEW) do_new(a, ui);
    else if (action == SLIDE_PENDING_OPEN) load_file(a, ui, path);
    else if (action == SLIDE_PENDING_QUIT) {
        doc_mark_saved(&a->ed);
        pui_close(ui);
    }
}

static void open_file_cb(PuiApp *ui, char **paths, int count)
{
    SlideApp *a = (SlideApp *)ui->user;
    if (!paths || count <= 0 || !paths[0] || !paths[0][0]) return;
    if (slide_app_dirty(a)) {
        a->pending = SLIDE_PENDING_OPEN;
        snprintf(a->pending_path, sizeof(a->pending_path), "%s", paths[0]);
        pui_confirm_open(ui, "Unsaved changes",
                         "This deck has unsaved changes. Open another file and discard them?",
                         "Discard", 1, pending_confirm_cb);
        return;
    }
    load_file(a, ui, paths[0]);
}

static void open_dialog(SlideApp *a, PuiApp *ui)
{
    char dir[SLIDE_PATH_MAX];
    if (a->path[0]) dirname_of(a->path, dir, sizeof(dir));
    else snprintf(dir, sizeof(dir), ".");
    pui_picker_open(ui, "Open slide deck (Markdown or import PowerPoint .pptx)", dir, PUI_PICK_OPEN, "md;markdown;txt;slides;pptx",
                    open_file_cb);
}

static void request_new(SlideApp *a, PuiApp *ui)
{
    if (slide_app_dirty(a)) {
        a->pending = SLIDE_PENDING_NEW;
        a->pending_path[0] = '\0';
        pui_confirm_open(ui, "Unsaved changes",
                         "This deck has unsaved changes. Start a new deck and discard them?",
                         "Discard", 1, pending_confirm_cb);
        return;
    }
    do_new(a, ui);
}

static void request_quit(SlideApp *a, PuiApp *ui)
{
    if (slide_app_dirty(a)) {
        a->pending = SLIDE_PENDING_QUIT;
        a->pending_path[0] = '\0';
        pui_confirm_open(ui, "Unsaved changes", "This deck has unsaved changes. Quit without saving?",
                         "Discard", 1, pending_confirm_cb);
        return;
    }
    pui_close(ui);
}

/* ------------------------------------------------------------------ */
/* Slide operations                                                    */
/* ------------------------------------------------------------------ */

static void select_slide(SlideApp *a, PuiApp *ui, int idx)
{
    if (idx < 0 || idx >= a->deck.nslides) return;
    if (idx != a->cur) {
        if (sync_editor(a) != 0) app_error(a, ui, "Out of memory switching slides");
        a->cur = idx;
        load_current_slide(a);
        ensure_slide_visible(a, ui);
        slide_app_layout(a, ui);
        ensure_cursor_visible(a);
    }
    slide_app_update_labels(a, ui);
    slide_app_update_status_right(a, ui);
    char title[80];
    deck_slide_title(&a->deck, a->cur, title, sizeof(title));
    slide_status(ui, 2.0, "Slide %d of %d: %s", a->cur + 1, a->deck.nslides, title);
    pui_mark_dirty(ui);
}

static void slide_add(SlideApp *a, PuiApp *ui)
{
    if (sync_editor(a) != 0) app_error(a, ui, "Out of memory adding a slide");
    int ni = deck_add_slide(&a->deck, a->cur, "", 0);
    if (ni < 0) {
        slide_status(ui, 2.5, "Slide limit reached (%d)", SLIDE_MAX_SLIDES);
        return;
    }
    a->cur = ni;
    load_current_slide(a);
    ensure_slide_visible(a, ui);
    slide_app_layout(a, ui);
    ensure_cursor_visible(a);
    slide_app_update_labels(a, ui);
    slide_app_update_status_right(a, ui);
    slide_status(ui, 2.5, "Added slide %d of %d", a->cur + 1, a->deck.nslides);
    pui_mark_dirty(ui);
}

static void slide_delete(SlideApp *a, PuiApp *ui)
{
    if (sync_editor(a) != 0) app_error(a, ui, "Out of memory deleting a slide");
    if (deck_delete_slide(&a->deck, a->cur) != 0) {
        slide_status(ui, 2.5, "Cannot delete the only slide");
        return;
    }
    if (a->cur >= a->deck.nslides) a->cur = a->deck.nslides - 1;
    load_current_slide(a);
    ensure_slide_visible(a, ui);
    slide_app_layout(a, ui);
    ensure_cursor_visible(a);
    slide_app_update_labels(a, ui);
    slide_app_update_status_right(a, ui);
    slide_status(ui, 2.5, "Deleted slide \xC2\xB7 %d remaining", a->deck.nslides);
    pui_mark_dirty(ui);
}

static void slide_move(SlideApp *a, PuiApp *ui, int dir)
{
    if (sync_editor(a) != 0) app_error(a, ui, "Out of memory moving a slide");
    int ni = deck_move_slide(&a->deck, a->cur, dir);
    if (ni == a->cur) {
        slide_status(ui, 2.0, dir < 0 ? "Slide is already first" : "Slide is already last");
        return;
    }
    a->cur = ni;
    ensure_slide_visible(a, ui);
    slide_app_layout(a, ui);
    ensure_cursor_visible(a);
    slide_app_update_labels(a, ui);
    slide_app_update_status_right(a, ui);
    slide_status(ui, 2.2, "Moved slide to position %d of %d", a->cur + 1, a->deck.nslides);
    pui_mark_dirty(ui);
}

static void slide_navigate(SlideApp *a, PuiApp *ui, int idx)
{
    if (idx < 0) {
        if (a->presenting) slide_status(ui, 1.2, "First slide");
        return;
    }
    if (idx >= a->deck.nslides) {
        if (a->presenting) slide_status(ui, 1.2, "Last slide");
        return;
    }
    if (idx == a->cur) return;
    select_slide(a, ui, idx);
}

static void toggle_present(SlideApp *a, PuiApp *ui)
{
    a->presenting = !a->presenting;
    a->ed_drag = 0;
    slide_app_layout(a, ui);
    slide_app_update_status_right(a, ui);
    if (a->presenting)
        slide_status(ui, 3.0, "Presentation \xC2\xB7 arrows/space navigate \xC2\xB7 Esc exits");
    else
        slide_status(ui, 2.5, "Editing view");
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Clipboard / editing                                                 */
/* ------------------------------------------------------------------ */

static void do_copy(SlideApp *a, PuiApp *ui)
{
    char *out = NULL;
    size_t n = 0;
    if (doc_copy_selection(&a->ed, &out, &n) != 0) {
        slide_status(ui, 2.5, "Copy failed (out of memory)");
        return;
    }
    if (!out || n == 0) {
        free(out);
        slide_status(ui, 2.5, "No selection to copy");
        return;
    }
    if (x11_clipboard_set(out, n) != 0)
        slide_status(ui, 3.0, "Copied %zu bytes locally; clipboard unavailable", n);
    else
        slide_status(ui, 2.5, "Copied %zu bytes", n);
    free(out);
    pui_mark_dirty(ui);
}

static void do_cut(SlideApp *a, PuiApp *ui)
{
    char *out = NULL;
    size_t n = 0;
    if (doc_cut_selection(&a->ed, &out, &n) != 0) {
        slide_status(ui, 2.5, "Cut failed (out of memory)");
        return;
    }
    if (!out || n == 0) {
        free(out);
        slide_status(ui, 2.5, "No selection to cut");
        return;
    }
    if (x11_clipboard_set(out, n) != 0)
        slide_status(ui, 3.0, "Cut %zu bytes; clipboard unavailable", n);
    else
        slide_status(ui, 2.5, "Cut %zu bytes", n);
    free(out);
    refresh_after_edit(a, ui, 1);
}

static void do_paste(SlideApp *a, PuiApp *ui)
{
    char *clip = NULL;
    size_t clen = 0;
    if (x11_clipboard_get(&clip, &clen) != 0 || !clip) {
        free(clip);
        slide_status(ui, 2.5, "Clipboard is empty or unavailable");
        return;
    }
    char *norm = (char *)malloc(clen + 1);
    if (!norm) {
        free(clip);
        slide_status(ui, 2.5, "Paste failed (out of memory)");
        return;
    }
    size_t j = 0;
    for (size_t i = 0; i < clen; i++) {
        char c = clip[i];
        if (c == '\r') {
            if (i + 1 < clen && clip[i + 1] == '\n') continue;
            norm[j++] = '\n';
        } else if (c == '\0') {
            continue;
        } else {
            norm[j++] = c;
        }
    }
    norm[j] = '\0';
    free(clip);
    if (j == 0) {
        free(norm);
        slide_status(ui, 2.5, "Clipboard has no text");
        return;
    }
    if (doc_replace_selection(&a->ed, norm, j) != 0) {
        free(norm);
        slide_status(ui, 2.5, "Paste failed (out of memory)");
        return;
    }
    free(norm);
    refresh_after_edit(a, ui, 1);
    slide_status(ui, 2.5, "Pasted %zu bytes", j);
}

static void do_undo(SlideApp *a, PuiApp *ui)
{
    if (!doc_undo(&a->ed)) {
        slide_status(ui, 2.0, "Nothing to undo in this slide");
        return;
    }
    refresh_after_edit(a, ui, 1);
    slide_status(ui, 2.0, "Undo");
}

static void do_redo(SlideApp *a, PuiApp *ui)
{
    if (!doc_redo(&a->ed)) {
        slide_status(ui, 2.0, "Nothing to redo in this slide");
        return;
    }
    refresh_after_edit(a, ui, 1);
    slide_status(ui, 2.0, "Redo");
}

/* ------------------------------------------------------------------ */
/* Mouse position                                                      */
/* ------------------------------------------------------------------ */

static size_t editor_pos_from_xy(SlideApp *a, int x, int y)
{
    SlideLayout *L = &a->L;
    if (y < (int)L->source_body.y) y = (int)L->source_body.y;
    if (y >= (int)(L->source_body.y + L->source_body.h))
        y = (int)(L->source_body.y + L->source_body.h - 1.0f);
    int row = (int)(((float)y - L->source_body.y) / L->line_h);
    int line = a->ed_top_line + row;
    int nlines = doc_line_count(&a->ed);
    if (line < 0) line = 0;
    if (line >= nlines) line = nlines - 1;
    if (line < 0) line = 0;
    size_t ls = 0, le = 0;
    doc_line_bounds(&a->ed, line, &ls, &le);
    float rel = (float)x - (L->source_body.x + 38.0f) + a->ed_hscroll;
    if (rel < 0.0f) rel = 0.0f;
    size_t pos = ls, p = ls;
    float prev = 0.0f;
    while (p < le) {
        int adv = 1;
        pc_utf8_decode(a->ed.text + p, le - p, &adv);
        if (adv < 1) adv = 1;
        size_t nx = p + (size_t)adv;
        float w = gfx_text_width(FONT_MONO, 10, a->ed.text + ls, nx - ls, 0.0f);
        if (rel < (prev + w) * 0.5f) { pos = p; break; }
        prev = w;
        p = nx;
        pos = p;
    }
    return pos;
}

static char keysym_utf8(unsigned int ks, char out[4])
{
    uint32_t cp = 0;
    if (ks >= 0x20u && ks <= 0x7Eu) cp = ks;
    else if (ks >= 0xA0u && ks <= 0xFFu) cp = ks;
    else if ((ks & 0xFF000000u) == 0x01000000u) cp = ks & 0x00FFFFFFu;
    if (cp == 0 || cp == 0x7Fu) return 0;
    int n = pc_utf8_encode(cp, out);
    return (char)(n > 0 ? n : 0);
}

/* ------------------------------------------------------------------ */
/* PUI callbacks                                                       */
/* ------------------------------------------------------------------ */

static void cb_button(PuiApp *ui, int id)
{
    SlideApp *a = (SlideApp *)ui->user;
    if (id == SLIDE_BTN_OPEN) open_dialog(a, ui);
    else if (id == SLIDE_BTN_SAVE) save_current(a, ui);
    else if (id == SLIDE_BTN_EXPORT) export_prompt(a, ui);
}

static void cb_key(PuiApp *ui, unsigned int ks, unsigned int state)
{
    SlideApp *a = (SlideApp *)ui->user;
    if (pui_modal_active(ui)) return;
    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    if (ctrl) {
        if (ks == 's' || ks == 'S') {
            if (shift) save_as_prompt(a, ui);
            else save_current(a, ui);
            return;
        }
        if (ks == 'o' || ks == 'O') { open_dialog(a, ui); return; }
        if (ks == 'e' || ks == 'E') { export_prompt(a, ui); return; }
        if (ks == 'n' || ks == 'N') { request_new(a, ui); return; }
        if (ks == 'q' || ks == 'Q') { request_quit(a, ui); return; }
        if (ks == XK_Return || ks == XK_KP_Enter) { slide_add(a, ui); return; }
        if ((ks == 'd' || ks == 'D') && shift) { slide_delete(a, ui); return; }
        if (ks == XK_Page_Up) { slide_navigate(a, ui, a->cur - 1); return; }
        if (ks == XK_Page_Down) { slide_navigate(a, ui, a->cur + 1); return; }
        if (ks == XK_Up) { slide_move(a, ui, -1); return; }
        if (ks == XK_Down) { slide_move(a, ui, 1); return; }
        if (a->presenting) return;
        if (ks == 'a' || ks == 'A') {
            doc_select_all(&a->ed);
            slide_app_layout(a, ui);
            a->ed_drag = 0;
            ensure_cursor_visible(a);
            slide_app_update_status_right(a, ui);
            slide_status(ui, 2.0, "Selected all");
            pui_mark_dirty(ui);
            return;
        }
        if (ks == 'c' || ks == 'C') { do_copy(a, ui); return; }
        if (ks == 'x' || ks == 'X') { do_cut(a, ui); return; }
        if (ks == 'v' || ks == 'V') { do_paste(a, ui); return; }
        if (ks == 'z' || ks == 'Z') { if (shift) do_redo(a, ui); else do_undo(a, ui); return; }
        if (ks == 'y' || ks == 'Y') { do_redo(a, ui); return; }
        if (ks == XK_Home) { doc_move_doc_start(&a->ed, shift); refresh_after_edit(a, ui, 1); return; }
        if (ks == XK_End) { doc_move_doc_end(&a->ed, shift); refresh_after_edit(a, ui, 1); return; }
        if (ks == XK_Left) { doc_move_word(&a->ed, -1, shift); refresh_after_edit(a, ui, 1); return; }
        if (ks == XK_Right) { doc_move_word(&a->ed, 1, shift); refresh_after_edit(a, ui, 1); return; }
        return;
    }
    if (ks == XK_F5) { toggle_present(a, ui); return; }
    if (a->presenting) {
        if (ks == XK_Escape) { toggle_present(a, ui); return; }
        if (ks == XK_Right || ks == ' ' || ks == XK_Page_Down || ks == XK_Down) {
            slide_navigate(a, ui, a->cur + 1);
            return;
        }
        if (ks == XK_Left || ks == XK_Page_Up || ks == XK_Up) {
            slide_navigate(a, ui, a->cur - 1);
            return;
        }
        if (ks == XK_Home) { slide_navigate(a, ui, 0); return; }
        if (ks == XK_End) { slide_navigate(a, ui, a->deck.nslides - 1); return; }
        return;
    }
    if (ks == XK_Escape) {
        if (doc_has_selection(&a->ed)) {
            doc_clear_selection(&a->ed);
            slide_app_update_status_right(a, ui);
            slide_status(ui, 2.0, "Selection cleared");
            pui_mark_dirty(ui);
        }
        return;
    }
    int edited = 0;
    if (ks == XK_Return || ks == XK_KP_Enter) {
        if (doc_insert_newline(&a->ed) == 0) { refresh_after_edit(a, ui, 1); edited = 1; }
    } else if (ks == XK_Tab) {
        if (doc_insert_char(&a->ed, "  ", 2) == 0) { refresh_after_edit(a, ui, 1); edited = 1; }
    } else if (ks == XK_BackSpace) {
        if (doc_backspace(&a->ed) == 0) { refresh_after_edit(a, ui, 1); edited = 1; }
    } else if (ks == XK_Delete) {
        if (doc_delete(&a->ed) == 0) { refresh_after_edit(a, ui, 1); edited = 1; }
    } else if (ks == XK_Left) { doc_move_left(&a->ed, shift); edited = 1; }
    else if (ks == XK_Right) { doc_move_right(&a->ed, shift); edited = 1; }
    else if (ks == XK_Up) { doc_move_vertical(&a->ed, -1, shift); edited = 1; }
    else if (ks == XK_Down) { doc_move_vertical(&a->ed, 1, shift); edited = 1; }
    else if (ks == XK_Page_Up) {
        int n = a->L.ed_vis_lines - 1; if (n < 1) n = 1;
        doc_move_vertical(&a->ed, -n, shift); edited = 1;
    } else if (ks == XK_Page_Down) {
        int n = a->L.ed_vis_lines - 1; if (n < 1) n = 1;
        doc_move_vertical(&a->ed, n, shift); edited = 1;
    } else if (ks == XK_Home) { doc_move_home(&a->ed, shift); edited = 1; }
    else if (ks == XK_End) { doc_move_end(&a->ed, shift); edited = 1; }
    else {
        char buf[4];
        char n = keysym_utf8(ks, buf);
        if (n > 0) {
            a->ed_drag = 0;
            if (doc_insert_char(&a->ed, buf, (size_t)n) == 0) {
                refresh_after_edit(a, ui, 1);
                edited = 1;
            }
        }
    }
    if (edited) {
        if (ks == XK_Left || ks == XK_Right || ks == XK_Up || ks == XK_Down ||
            ks == XK_Page_Up || ks == XK_Page_Down || ks == XK_Home || ks == XK_End) {
            slide_app_layout(a, ui);
            ensure_cursor_visible(a);
            slide_app_update_status_right(a, ui);
        }
        pui_mark_dirty(ui);
    }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    SlideApp *a = (SlideApp *)ui->user;
    if (button != 1 || pui_modal_active(ui)) return;
    slide_app_layout(a, ui);
    if (a->presenting) {
        if (in_rect(x, y, a->L.present_rect)) {
            float mid = a->L.present_rect.x + a->L.present_rect.w * 0.5f;
            slide_navigate(a, ui, (float)x < mid ? a->cur - 1 : a->cur + 1);
            pui_mark_dirty(ui);
        }
        return;
    }
    SlideLayout *L = &a->L;
    if (in_rect(x, y, L->side_btn_add) && a->deck.nslides < SLIDE_MAX_SLIDES) { slide_add(a, ui); return; }
    if (in_rect(x, y, L->side_btn_del) && a->deck.nslides > 1) { slide_delete(a, ui); return; }
    if (in_rect(x, y, L->side_btn_up) && a->cur > 0) { slide_move(a, ui, -1); return; }
    if (in_rect(x, y, L->side_btn_down) && a->cur + 1 < a->deck.nslides) { slide_move(a, ui, 1); return; }
    if (in_rect(x, y, L->side_body)) {
        int row = (int)(((float)y - L->side_body.y) / 34.0f);
        int idx = a->slide_scroll + row;
        if (idx >= 0 && idx < a->deck.nslides) select_slide(a, ui, idx);
        return;
    }
    if (in_rect(x, y, L->source_body)) {
        size_t pos = editor_pos_from_xy(a, x, y);
        doc_set_cursor(&a->ed, pos, 0);
        a->ed_drag = 1;
        ensure_cursor_visible(a);
        slide_app_update_status_right(a, ui);
        pui_mark_dirty(ui);
        return;
    }
    a->ed_drag = 0;
}

static void cb_move(PuiApp *ui, int x, int y)
{
    SlideApp *a = (SlideApp *)ui->user;
    if (!a->ed_drag || a->presenting || pui_modal_active(ui)) return;
    slide_app_layout(a, ui);
    size_t pos = editor_pos_from_xy(a, x, y);
    doc_set_cursor(&a->ed, pos, 1);
    slide_app_update_status_right(a, ui);
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    SlideApp *a = (SlideApp *)ui->user;
    a->ed_drag = 0;
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    SlideApp *a = (SlideApp *)ui->user;
    if (pui_modal_active(ui)) return;
    slide_app_layout(a, ui);
    if (a->presenting) {
        slide_navigate(a, ui, a->cur + (delta > 0 ? -1 : 1));
        return;
    }
    SlideLayout *L = &a->L;
    if (in_rect(x, y, L->side_panel)) {
        a->slide_scroll += delta > 0 ? -3 : 3;
        int max_scroll = a->deck.nslides - L->slide_vis_rows;
        if (max_scroll < 0) max_scroll = 0;
        if (a->slide_scroll < 0) a->slide_scroll = 0;
        if (a->slide_scroll > max_scroll) a->slide_scroll = max_scroll;
        pui_mark_dirty(ui);
    } else if (in_rect(x, y, L->source_panel)) {
        int step = delta > 0 ? -3 : 3;
        a->ed_top_line += step;
        int n = doc_line_count(&a->ed);
        int max_top = n - L->ed_vis_lines;
        if (max_top < 0) max_top = 0;
        if (a->ed_top_line < 0) a->ed_top_line = 0;
        if (a->ed_top_line > max_top) a->ed_top_line = max_top;
        pui_mark_dirty(ui);
    }
}

static void cb_resize(PuiApp *ui)
{
    SlideApp *a = (SlideApp *)ui->user;
    slide_app_layout(a, ui);
    ensure_cursor_visible(a);
    ensure_slide_visible(a, ui);
    a->layout_dirty = 1;
    pui_mark_dirty(ui);
}

static int cb_close(PuiApp *ui)
{
    SlideApp *a = (SlideApp *)ui->user;
    if (pui_modal_active(ui)) return 1;
    if (!slide_app_dirty(a)) return 0;
    a->pending = SLIDE_PENDING_QUIT;
    a->pending_path[0] = '\0';
    pui_confirm_open(ui, "Unsaved changes", "This deck has unsaved changes. Close without saving?",
                     "Discard", 1, pending_confirm_cb);
    return 1;
}

static void cb_cleanup(PuiApp *ui)
{
    SlideApp *a = (SlideApp *)ui->user;
    if (!a) return;
    if (a->layout_valid) { layout_free(&a->layout); a->layout_valid = 0; }
    if (a->md) { md_free(a->md); a->md = NULL; }
    doc_free(&a->ed);
    deck_free(&a->deck);
    free(a->saved_deck);
    free(a);
}

static void cb_draw(PuiApp *ui)
{
    SlideApp *a = (SlideApp *)ui->user;
    if (a) slide_app_draw(a, ui);
}

/* ------------------------------------------------------------------ */
/* CLI                                                                 */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Headless input loading with clear failure classes                   */
/* ------------------------------------------------------------------ */

#define SLIDE_EXIT_OK 0
#define SLIDE_EXIT_IO 1
#define SLIDE_EXIT_USAGE 2
#define SLIDE_EXIT_UNSUPPORTED 3
#define SLIDE_EXIT_DAMAGED 4
#define SLIDE_EXIT_ENCRYPTED 5

static int cli_contains_ci(const char *s, const char *needle)
{
    if (!s || !needle || !needle[0]) return 0;
    size_t nl = strlen(needle);
    for (const char *p = s; *p; p++) {
        size_t k = 0;
        while (k < nl && p[k] && tolower((unsigned char)p[k]) == tolower((unsigned char)needle[k])) k++;
        if (k == nl) return 1;
    }
    return 0;
}

static int cli_is_text_like(const unsigned char *d, size_t n)
{
    if (n == 0) return 1;
    size_t bad = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = d[i];
        if (c == 0) return 0;
        if (c < 0x20 && c != '\n' && c != '\r' && c != '\t' && c != '\f' && c != '\v') bad++;
    }
    return bad * 100 <= n;
}

/* Load a deck for headless export/import. Returns a process exit code:
 * 0 success, 1 I/O or deck-size error, 3 unsupported format, 4 damaged/corrupt
 * input, 5 password-protected/encrypted input. err gets a clear explanation. */
static int cli_load_deck(const char *path, Deck *deck, int only_pptx, int allow_pptx,
                         char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!path || !path[0]) {
        if (err && errcap) snprintf(err, errcap, "input path is required");
        return SLIDE_EXIT_IO;
    }
    if (!pc_file_exists(path)) {
        if (err && errcap) snprintf(err, errcap, "cannot open input file `%s`: file not found", pc_basename(path) ? pc_basename(path) : path);
        return SLIDE_EXIT_IO;
    }
    int is_pptx = pc_ci_ends_with(path, ".pptx");
    if (only_pptx && !is_pptx) {
        if (err && errcap) snprintf(err, errcap, "unsupported input format `%s`: --import-pptx expects a PowerPoint .pptx package", pc_basename(path));
        return SLIDE_EXIT_UNSUPPORTED;
    }
    if (is_pptx && allow_pptx) {
        /* OLE compound containers are password-protected/legacy Office files. */
        FILE *pf = fopen(path, "rb");
        unsigned char magic[8] = {0};
        size_t got = pf ? fread(magic, 1, sizeof(magic), pf) : 0;
        if (pf) fclose(pf);
        int ole = got >= 8 && magic[0] == 0xD0 && magic[1] == 0xCF && magic[2] == 0x11 && magic[3] == 0xE0 &&
                  magic[4] == 0xA1 && magic[5] == 0xB1 && magic[6] == 0x1A && magic[7] == 0xE1;
        if (ole) {
            if (err && errcap) snprintf(err, errcap, "password-protected/encrypted or legacy OLE Office document `%s` is not supported for PPTX import", pc_basename(path));
            return SLIDE_EXIT_ENCRYPTED;
        }
        char perr[256] = "";
        if (deck_import_pptx(path, deck, perr, sizeof(perr)) != 0) {
            if (cli_contains_ci(perr, "encrypted") || cli_contains_ci(perr, "password") || cli_contains_ci(perr, "decrypt")) {
                if (err && errcap) snprintf(err, errcap, "password-protected or encrypted .pptx is not supported for import: %s", perr);
                return SLIDE_EXIT_ENCRYPTED;
            }
            if (cli_contains_ci(perr, "cannot open") || cli_contains_ci(perr, "permission denied") || cli_contains_ci(perr, "no such file")) {
                if (err && errcap) snprintf(err, errcap, "cannot read input file `%s`: %s", pc_basename(path), perr);
                return SLIDE_EXIT_IO;
            }
            if (err && errcap) snprintf(err, errcap, "damaged or unreadable .pptx: %s", perr[0] ? perr : "invalid PowerPoint package");
            return SLIDE_EXIT_DAMAGED;
        }
        return SLIDE_EXIT_OK;
    }
    if (is_pptx) {
        if (err && errcap) snprintf(err, errcap, "unsupported input format for slide images: `%s` is a .pptx package; use --import-pptx to import it first", pc_basename(path));
        return SLIDE_EXIT_UNSUPPORTED;
    }
    size_t len = 0;
    unsigned char *data = pc_read_file(path, 2u * 1024u * 1024u, &len, err, errcap);
    if (!data) {
        if (err && errcap) {
            char tmp[256]; snprintf(tmp, sizeof(tmp), "%s", err[0] ? err : "read failed");
            snprintf(err, errcap, "cannot read input file `%s`: %s", pc_basename(path), tmp);
        }
        return SLIDE_EXIT_IO;
    }
    const char *base = pc_basename(path);
    if (!base || !base[0]) base = "input";
    int ole = len >= 8 && data[0] == 0xD0 && data[1] == 0xCF && data[2] == 0x11 && data[3] == 0xE0 &&
              data[4] == 0xA1 && data[5] == 0xB1 && data[6] == 0x1A && data[7] == 0xE1;
    int pdf = len >= 5 && !memcmp(data, "%PDF-", 5);
    int rtf = len >= 5 && !memcmp(data, "{\\rtf", 5);
    int html = 0;
    if (len >= 5) {
        char head[64]; size_t hn = len < sizeof(head) - 1 ? len : sizeof(head) - 1;
        memcpy(head, data, hn); head[hn] = '\0';
        for (size_t i = 0; i < hn; i++) head[i] = (char)tolower((unsigned char)head[i]);
        html = cli_contains_ci(head, "<!doctype html") || cli_contains_ci(head, "<html");
    }
    static const char *doc_ext[] = { ".pdf", ".html", ".htm", ".xhtml", ".rtf", ".odt", ".ods", ".odp", ".doc", ".docx", ".dot", ".xls", ".xlsx", ".ppt", ".pptx", ".pages", ".numbers", ".key", ".epub", ".xps", ".msg", ".eml", ".zip", ".tar", ".gz", ".tgz", ".bz2", ".xz", ".7z", ".rar", ".webp", ".tif", ".tiff", ".svg", ".ico", ".cur", ".emf", ".wmf", ".avif", ".heic", ".heif", ".jxl", ".png", ".jpg", ".jpeg", ".jpe", ".jfif", ".gif", ".bmp", ".dib", ".tga", ".psd", ".hdr", ".pic", ".pnm", ".pgm", ".ppm", ".pbm" };
    int doc_ext_hit = 0;
    for (size_t i = 0; i < sizeof(doc_ext) / sizeof(doc_ext[0]); i++) if (pc_ci_ends_with(path, doc_ext[i])) { doc_ext_hit = 1; break; }
    int text_ext = pc_ci_ends_with(path, ".md") || pc_ci_ends_with(path, ".markdown") || pc_ci_ends_with(path, ".txt") ||
                   pc_ci_ends_with(path, ".text") || pc_ci_ends_with(path, ".log") || pc_ci_ends_with(path, ".slides");
    int rc = SLIDE_EXIT_OK;
    if (ole) {
        if (err && errcap) snprintf(err, errcap, "password-protected/encrypted or legacy OLE compound document `%s` is not supported (use a .pptx or Markdown deck)", base);
        rc = SLIDE_EXIT_ENCRYPTED;
    } else if (pdf || pc_ci_ends_with(path, ".pdf")) {
        int enc = 0;
        if (pdf) for (size_t i = 0; i + 8 <= len; i++) if (!memcmp(data + i, "/Encrypt", 8)) { enc = 1; break; }
        if (enc) {
            if (err && errcap) snprintf(err, errcap, "password-protected/encrypted PDF `%s` is not supported", base);
            rc = SLIDE_EXIT_ENCRYPTED;
        } else {
            if (err && errcap) snprintf(err, errcap, "PDF input `%s` is not supported for slide images (supported inputs: .pptx, Markdown/plain-text slide decks)", base);
            rc = SLIDE_EXIT_UNSUPPORTED;
        }
    } else if (html || rtf || doc_ext_hit) {
        if (err && errcap) snprintf(err, errcap, "unsupported input format for slide images: `%s` (supported inputs: .pptx, Markdown/plain-text slide decks)", base);
        rc = SLIDE_EXIT_UNSUPPORTED;
    } else if (text_ext) {
        if (!cli_is_text_like(data, len)) {
            if (err && errcap) snprintf(err, errcap, "damaged or unreadable text deck `%s`: contains binary/NUL bytes", base);
            rc = SLIDE_EXIT_DAMAGED;
        }
    } else if (!cli_is_text_like(data, len)) {
        if (err && errcap) snprintf(err, errcap, "unsupported input format for slide images: `%s` is neither a .pptx nor a text/Markdown deck", base);
        rc = SLIDE_EXIT_UNSUPPORTED;
    }
    if (rc == SLIDE_EXIT_OK) {
        /* Replace NUL-free text is ensured; deck_split enforces slide limits. */
        for (size_t i = 0; i < len; i++) if (data[i] == '\0') data[i] = ' ';
        if (deck_split(deck, (const char *)data, len) != 0) {
            if (err && errcap) snprintf(err, errcap, "cannot load `%s` as a deck (more than 500 slides or out of memory)", base);
            rc = SLIDE_EXIT_IO;
        }
    }
    free(data);
    return rc;
}

static void print_help(void)
{
    puts("slidepretty 1.0 - Markdown-slide presentation editor, presenter and HTML/PowerPoint/PNG exporter");
    puts("");
    puts("Usage:");
    puts("  slidepretty [options] [FILE]     open the GUI (FILE optional Markdown-slide deck)");
    puts("  slidepretty --html FILE          write a standalone presentation HTML deck to stdout");
    puts("  slidepretty --pptx FILE          write a PowerPoint .pptx package to stdout (binary)");
    puts("  slidepretty --import-pptx FILE   import a .pptx package and print Markdown slides");
    puts("  slidepretty --export-images DIR FILE  export every slide as PNG images in DIR");
    puts("  slidepretty --version | --help");
    puts("");
    puts("Options:");
    puts("  --present              start in presentation mode");
    puts("  --theme light|dark     GUI theme (default light)");
    puts("  --width N --height N   window/render size (default 1280x860, minimum 1024x700)");
    puts("  --render OUT.png       render the current state offscreen and exit");
    puts("  --html FILE            headless: read FILE (max 2 MiB) and print presentation HTML");
    puts("  --pptx FILE            headless: read FILE (max 2 MiB) and print a .pptx PowerPoint package");
    puts("  --import-pptx FILE     headless: read a .pptx and print an imported Markdown-slide deck");
    puts("  --export-images DIR FILE  headless: export FILE (.pptx or Markdown/text deck)");
    puts("                         as 1280x720 16:9 PNGs DIR/slide-01.png, slide-02.png, ...");
    puts("  --version              print version");
    puts("  --help                 print this help");
    puts("");
    puts("Deck format: Markdown slides separated by a line containing only '---'.");
    puts("  First heading (or line) of each slide is its list title. Slide content");
    puts("  supports headings, paragraphs, **bold**, *italic*, `code`, links, images,");
    puts("  lists, quotes, fenced code, tables and rules via mdpretty's parser/layout.");
    puts("");
    puts("Editing: F5 toggles presentation mode (arrows/space/PageUp/PageDown/Home/End");
    puts("  navigate, Esc exits; PUI chrome remains visible); clicks on the slide half");
    puts("  navigate. Ctrl+Enter adds a slide after the current one; Ctrl+Shift+D");
    puts("  deletes the current slide; Ctrl+PageUp/PageDown selects the previous/next");
    puts("  slide; Ctrl+Up/Down moves the current slide earlier/later. The source editor");
    puts("  supports selection/mouse drag, Ctrl+C/X/V, Ctrl+Z/Y undo/redo (current slide),");
    puts("  Ctrl+A, Home/End, word movement and Tab=2 spaces.");
    puts("  Ctrl+O open Markdown deck or import a .pptx (imported slides are unsaved Markdown);");
    puts("  Ctrl+S save; Ctrl+Shift+S save as; Ctrl+E export HTML or PPTX; Ctrl+N new; Ctrl+Q quit.");
    puts("");
    puts("Limits (v2): 2 MiB deck, 500 slides; PPTX import/export handles 16:9 or 4:3");
    puts("  packages as text slides (title/body placeholders and text boxes: emphasis runs,");
    puts("  bullet/ordered/task lists, blockquotes, code blocks, table text, image alt");
    puts("  placeholders); pictures, charts, SmartArt, shapes and animations are not");
    puts("  imported, and imported tables become pipe-text lines. No shapes beyond the");
    puts("  built-in accent decorations, per-slide edit undo across slide switches,");
    puts("  transition/animation editor, speaker notes or object dragging. Exported");
    puts("  HTML has arrow-key navigation and fullscreen support.");
    puts("");
    puts("Exit codes: 0 success; 1 I/O/read/export error or missing input; 2 usage error.");
    puts("  Input classification for --import-pptx/--export-images: 3 unsupported format,");
    puts("  4 damaged/corrupt input (bad PPTX/XML/ZIP, binary data in a text deck),");
    puts("  5 password-protected/encrypted input (encrypted PPTX/PDF or OLE Office file).");
}

static int parse_dim(const char *s, int lo, int hi, int *out)
{
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (!end || *end || v < lo || v > hi) return -1;
    *out = (int)v;
    return 0;
}

int main(int argc, char **argv)
{
    const char *html_in = NULL;
    const char *pptx_in = NULL;
    const char *import_pptx_in = NULL;
    const char *images_dir = NULL;
    const char *input = NULL;
    const char *render_out = NULL;
    const char *theme = "light";
    int width = 1280, height = 860;
    int start_present = 0;
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        const char *val = NULL;
        char name[64];
        if (!strcmp(arg, "--version")) { puts("slidepretty 1.0"); return 0; }
        if (!strcmp(arg, "--help") || !strcmp(arg, "-h")) { print_help(); return 0; }
        if (!strcmp(arg, "--present")) { start_present = 1; continue; }
        if (!strncmp(arg, "--", 2) && strchr(arg, '=')) {
            size_t n = (size_t)(strchr(arg, '=') - arg);
            if (n >= sizeof(name)) { fprintf(stderr, "slidepretty: option too long\n"); return 2; }
            memcpy(name, arg, n); name[n] = '\0';
            arg = name; val = strchr(argv[i], '=') + 1;
        }
        if (!strcmp(arg, "--html")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "slidepretty: --html needs a file\n"); return 2; } val = argv[i]; }
            html_in = val;
        } else if (!strcmp(arg, "--pptx")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "slidepretty: --pptx needs a file\n"); return 2; } val = argv[i]; }
            pptx_in = val;
        } else if (!strcmp(arg, "--import-pptx")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "slidepretty: --import-pptx needs a file\n"); return 2; } val = argv[i]; }
            import_pptx_in = val;
        } else if (!strcmp(arg, "--export-images") || !strcmp(arg, "--images")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "slidepretty: --export-images needs an output directory\n"); return 2; } val = argv[i]; }
            if (!val[0]) { fprintf(stderr, "slidepretty: --export-images needs a non-empty output directory\n"); return 2; }
            images_dir = val;
        } else if (!strcmp(arg, "--theme")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "slidepretty: --theme needs a value\n"); return 2; } val = argv[i]; }
            theme = val;
        } else if (!strcmp(arg, "--width")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "slidepretty: --width needs a value\n"); return 2; } val = argv[i]; }
            if (parse_dim(val, 1024, 8192, &width) != 0) { fprintf(stderr, "slidepretty: width must be 1024..8192\n"); return 2; }
        } else if (!strcmp(arg, "--height")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "slidepretty: --height needs a value\n"); return 2; } val = argv[i]; }
            if (parse_dim(val, 700, 8192, &height) != 0) { fprintf(stderr, "slidepretty: height must be 700..8192\n"); return 2; }
        } else if (!strcmp(arg, "--render")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "slidepretty: --render needs a path\n"); return 2; } val = argv[i]; }
            render_out = val;
        } else if (arg[0] == '-') {
            fprintf(stderr, "slidepretty: unknown option '%s'\n", arg);
            return 2;
        } else {
            if (input) { fprintf(stderr, "slidepretty: multiple input files\n"); return 2; }
            input = arg;
        }
    }
    if (strcmp(theme, "light") && strcmp(theme, "dark")) {
        fprintf(stderr, "slidepretty: theme must be light or dark\n");
        return 2;
    }
    if ((html_in || pptx_in || import_pptx_in) && (input || render_out || start_present || images_dir || (html_in && pptx_in) || (import_pptx_in && (html_in || pptx_in)))) {
        fprintf(stderr, "slidepretty: --html/--pptx/--import-pptx cannot be combined with each other, an input file, --render, --present or --export-images\n");
        return 2;
    }
    if (images_dir) {
        if (!input) { fprintf(stderr, "slidepretty: --export-images DIR requires an input FILE\n"); return 2; }
        if (render_out || start_present) { fprintf(stderr, "slidepretty: --export-images cannot be combined with --render or --present\n"); return 2; }
    }
    if (import_pptx_in) {
        char err[256] = "";
        Deck deck;
        deck_init(&deck);
        int lrc = cli_load_deck(import_pptx_in, &deck, 1, 1, err, sizeof(err));
        if (lrc != 0) {
            fprintf(stderr, "slidepretty: PPTX import failed (exit %d): %s\n", lrc, err[0] ? err : "invalid PowerPoint package");
            deck_free(&deck);
            return lrc;
        }
        char *md = NULL;
        size_t mlen = 0;
        if (deck_join(&deck, &md, &mlen) != 0) {
            fprintf(stderr, "slidepretty: out of memory joining imported slides\n");
            deck_free(&deck);
            return 1;
        }
        size_t wrote = mlen ? fwrite(md, 1, mlen, stdout) : 0;
        free(md);
        int nslides = deck.nslides;
        deck_free(&deck);
        if (wrote != mlen) {
            fprintf(stderr, "slidepretty: write error on standard output\n");
            return 1;
        }
        (void)nslides;
        return 0;
    }
    if (images_dir) {
        char err[256] = "";
        Deck deck;
        deck_init(&deck);
        int lrc = cli_load_deck(input, &deck, 0, 1, err, sizeof(err));
        if (lrc != 0) {
            fprintf(stderr, "slidepretty: slide image export failed (exit %d): %s\n", lrc, err[0] ? err : "invalid input deck");
            deck_free(&deck);
            return lrc;
        }
        if (font_init(NULL) != 0) {
            fprintf(stderr, "slidepretty: slide image export failed (exit 1): cannot load fonts\n");
            deck_free(&deck);
            return SLIDE_EXIT_IO;
        }
        char basedir[SLIDE_PATH_MAX];
        pc_dirname(input, basedir, sizeof(basedir));
        if (!basedir[0]) snprintf(basedir, sizeof(basedir), ".");
        int count = 0;
        char xerr[256] = "";
        if (slide_export_deck_pngs(&deck, basedir, !strcmp(theme, "dark"), images_dir, 1280, 720, &count, xerr, sizeof(xerr)) != 0) {
            fprintf(stderr, "slidepretty: slide image export failed (exit 1): %s\n", xerr[0] ? xerr : "cannot write slide images");
            deck_free(&deck);
            return SLIDE_EXIT_IO;
        }
        printf("exported %d slide image%s (%dx%d PNG) to %s\n", count, count == 1 ? "" : "s", 1280, 720, images_dir);
        deck_free(&deck);
        return SLIDE_EXIT_OK;
    }
    if (pptx_in) {
        char err[256] = "";
        size_t len = 0;
        char *text = pc_read_text(pptx_in, DOC_MAX_FILE, &len, err, sizeof(err));
        if (!text) {
            fprintf(stderr, "slidepretty: cannot read %s: %s\n", pptx_in, err[0] ? err : "read failed");
            return 1;
        }
        for (size_t i = 0; i < len; i++) if (text[i] == '\0') text[i] = ' ';
        Deck deck;
        deck_init(&deck);
        if (deck_split(&deck, text, len) != 0) {
            fprintf(stderr, "slidepretty: cannot split %s into slides\n", pptx_in);
            free(text); deck_free(&deck); return 1;
        }
        free(text);
        unsigned char *bytes = NULL;
        size_t blen = 0;
        char pbase[SLIDE_PATH_MAX];
        pc_dirname(pptx_in, pbase, sizeof(pbase));
        if (!pbase[0]) snprintf(pbase, sizeof(pbase), ".");
        if (deck_export_pptx_ex(&deck, pc_basename(pptx_in), pbase, &bytes, &blen, err, sizeof(err)) != 0) {
            fprintf(stderr, "slidepretty: export failed: %s\n", err[0] ? err : "unknown error");
            deck_free(&deck); return 1;
        }
        size_t wrote = fwrite(bytes, 1, blen, stdout);
        free(bytes); deck_free(&deck);
        if (wrote != blen) {
            fprintf(stderr, "slidepretty: write error on standard output\n");
            return 1;
        }
        return 0;
    }
    if (html_in) {
        char err[256] = "";
        size_t len = 0;
        char *text = pc_read_text(html_in, DOC_MAX_FILE, &len, err, sizeof(err));
        if (!text) {
            fprintf(stderr, "slidepretty: cannot read %s: %s\n", html_in, err[0] ? err : "read failed");
            return 1;
        }
        for (size_t i = 0; i < len; i++) if (text[i] == '\0') text[i] = ' ';
        Deck deck;
        deck_init(&deck);
        if (deck_split(&deck, text, len) != 0) {
            fprintf(stderr, "slidepretty: cannot split %s into slides\n", html_in);
            free(text);
            deck_free(&deck);
            return 1;
        }
        free(text);
        char *html = NULL;
        size_t hlen = 0;
        if (deck_export_html(&deck, pc_basename(html_in), &html, &hlen, err, sizeof(err)) != 0) {
            fprintf(stderr, "slidepretty: export failed: %s\n", err[0] ? err : "unknown error");
            deck_free(&deck);
            return 1;
        }
        fwrite(html, 1, hlen, stdout);
        free(html);
        deck_free(&deck);
        return 0;
    }

    SlideApp *app = (SlideApp *)calloc(1, sizeof(SlideApp));
    if (!app) { fprintf(stderr, "slidepretty: out of memory\n"); return 1; }
    deck_init(&app->deck);
    doc_init(&app->ed);
    app->dark = !strcmp(theme, "dark");
    app->presenting = start_present;
    PuiApp ui;
    memset(&ui, 0, sizeof(ui));
    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "slidepretty";
    spec.brand_glyph = "sp";
    spec.width = width;
    spec.height = height;
    spec.min_width = 1024;
    spec.min_height = 700;
    spec.dark = app->dark;
    spec.tick_ms = 0;
    spec.user = app;
    spec.on_draw = cb_draw;
    spec.on_key = cb_key;
    spec.on_click = cb_click;
    spec.on_release = cb_release;
    spec.on_move = cb_move;
    spec.on_wheel = cb_wheel;
    spec.on_resize = cb_resize;
    spec.on_button = cb_button;
    spec.on_close = cb_close;
    spec.on_cleanup = cb_cleanup;
    if (font_init(NULL) != 0) {
        fprintf(stderr, "slidepretty: cannot load fonts\n");
        doc_free(&app->ed);
        deck_free(&app->deck);
        free(app);
        return 1;
    }
    if (pui_app_init(&ui, &spec) != 0) {
        fprintf(stderr, "slidepretty: cannot initialize the window\n");
        doc_free(&app->ed);
        deck_free(&app->deck);
        free(app);
        return 1;
    }
    pui_add_button(&ui, SLIDE_BTN_OPEN, "Open", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, SLIDE_BTN_SAVE, "Save", "Ctrl+S", PUI_BTN_PRIMARY);
    pui_add_button(&ui, SLIDE_BTN_EXPORT, "Export", "Ctrl+E", PUI_BTN_NORMAL);
    deck_split(&app->deck, "", 0);
    app->cur = 0;
    load_current_slide(app);
    slide_app_layout(app, &ui);
    slide_app_update_labels(app, &ui);
    slide_app_update_status_right(app, &ui);
    if (input) {
        if (load_file(app, &ui, input) != 0) {
            slide_app_layout(app, &ui);
            slide_app_update_labels(app, &ui);
            slide_app_update_status_right(app, &ui);
        }
    } else {
        slide_status(&ui, 0.0, "New deck \xC2\xB7 Ctrl+Enter adds a slide \xC2\xB7 F5 presents");
    }
    if (start_present) {
        app->presenting = 1;
        slide_app_layout(app, &ui);
        slide_app_update_status_right(app, &ui);
        slide_status(&ui, 0.0, "Presentation \xC2\xB7 arrows/space navigate \xC2\xB7 Esc exits");
    }
    if (render_out) {
        int rc = pui_render_png(&ui, render_out);
        if (rc != 0) {
            fprintf(stderr, "slidepretty: cannot render %s\n", render_out);
            pui_app_shutdown(&ui);
            return 1;
        }
        printf("rendered %dx%d -> %s\n", ui.w, ui.h, render_out);
        pui_app_shutdown(&ui);
        return 0;
    }
    int rc = pui_run(&ui);
    return rc == 0 ? 0 : 1;
}
