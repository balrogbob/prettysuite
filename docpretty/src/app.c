/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - docpretty: split Markdown source editor + rendered preview, file
 * loading/saving/atomic writes, HTML export prompt, undo/redo, clipboard,
 * dirty guard, mouse selection and CLI. */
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
#include <sys/stat.h>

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

static int in_rect(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)x < r.x + r.w &&
           (float)y >= r.y && (float)y < r.y + r.h;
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

void doc_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", msg);
    pui_mark_dirty(ui);
}

static void app_error(DocApp *a, PuiApp *ui, const char *fmt, ...)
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
    char src[DOC_PATH_MAX];
    snprintf(src, sizeof(src), "%.*s", (int)(sizeof(src) - 1), in ? in : "");
    if (pc_path_abs(src, out, cap) != 0) snprintf(out, cap, "%s", src);
    pc_path_slashes(out);
    size_t n = strlen(out);
    while (n > 1 && out[n - 1] == '/') out[--n] = '\0';
    return 0;
}

void doc_app_update_labels(DocApp *a, PuiApp *ui)
{
    const char *base = a->path[0] ? pc_basename(a->path) : "Untitled";
    pui_set_title(ui, "docpretty \xE2\x80\x94 %s%s", base, doc_dirty(&a->doc) ? " *" : "");
    pui_set_chip(ui, "md");
}

void doc_app_update_status_right(DocApp *a, PuiApp *ui)
{
    int line = 1, col = 1;
    doc_cursor_line_col(&a->doc, &line, &col);
    pui_set_status_right(ui, "Ln %d, Col %d \xC2\xB7 %s", line, col,
                         doc_dirty(&a->doc) ? "unsaved" : "saved");
}

void doc_app_layout(DocApp *a, PuiApp *ui)
{
    DocLayout *L = &a->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    memset(L, 0, sizeof(*L));
    L->card = (PuiRect){ cx, cy, cw, ch };
    float pad = 10.0f;
    float ux = cx + pad, uy = cy + pad, uw = cw - 2.0f * pad, uh = ch - 2.0f * pad;
    float iw = cw >= 1100.0f ? 250.0f : 210.0f;
    float gap = 10.0f;
    float left_w = uw - iw - 2.0f * gap;
    if (left_w < 240.0f) left_w = 240.0f;
    float sw = left_w * 0.44f;
    if (sw < 260.0f) sw = 260.0f;
    if (sw > left_w - 240.0f) sw = left_w - 240.0f;
    if (sw < 140.0f) sw = left_w * 0.5f;
    float pw = left_w - sw;
    if (pw < 200.0f) { pw = 200.0f; sw = left_w - pw; if (sw < 120.0f) sw = 120.0f; }
    L->ed_panel = (PuiRect){ ux, uy, sw, uh };
    L->pv_panel = (PuiRect){ ux + sw + gap, uy, pw, uh };
    L->insp_panel = (PuiRect){ ux + sw + gap + pw + gap, uy, iw, uh };
    panel_rect(&L->ed_panel, &L->ed_header, &L->ed_body);
    panel_rect(&L->pv_panel, &L->pv_header, &L->pv_body);
    L->ed_scroll_track = (PuiRect){ L->ed_panel.x + L->ed_panel.w - 14.0f, L->ed_body.y, 6.0f,
                                    L->ed_body.h };
    L->pv_scroll_track = (PuiRect){ L->pv_panel.x + L->pv_panel.w - 14.0f, L->pv_body.y, 6.0f,
                                    L->pv_body.h };
    L->line_h = 18.0f;
    L->char_w = gfx_text_width(FONT_MONO, 10, "M", 1, 0.0f);
    if (L->char_w <= 0.0f) L->char_w = 7.0f;
    int vis = (int)(L->ed_body.h / L->line_h);
    if (vis < 1) vis = 1;
    L->ed_vis_lines = vis;
    int nlines = doc_line_count(&a->doc);
    int max_top = nlines - vis;
    if (max_top < 0) max_top = 0;
    if (a->ed_top_line < 0) a->ed_top_line = 0;
    if (a->ed_top_line > max_top) a->ed_top_line = max_top;
}

void doc_app_preview_rebuild(DocApp *a, PuiApp *ui, float width)
{
    if (width < 200.0f) width = 200.0f;
    if (!a->layout_dirty && a->layout_valid && fabsf(a->layout_width - width) < 0.5f) return;
    if (a->layout_valid) {
        layout_free(&a->layout);
        a->layout_valid = 0;
    }
    if (a->md) { md_free(a->md); a->md = NULL; }
    memset(&a->layout, 0, sizeof(a->layout));
    a->preview_error[0] = '\0';
    a->layout_width = width;
    a->layout_dirty = 0;
    if (a->doc.len > DOC_MAX_FILE) {
        snprintf(a->preview_error, sizeof(a->preview_error), "Document is too large to preview.");
        return;
    }
    a->md = md_parse(a->doc.text ? a->doc.text : "", a->doc.len);
    if (!a->md) {
        snprintf(a->preview_error, sizeof(a->preview_error), "Cannot parse the document.");
        return;
    }
    if (a->path[0]) {
        dirname_of(a->path, a->layout_base, sizeof(a->layout_base));
    } else {
        snprintf(a->layout_base, sizeof(a->layout_base), ".");
    }
    if (layout_build(&a->layout, a->md, ui->th, a->layout_base, width, 1.0f) != 0) {
        snprintf(a->preview_error, sizeof(a->preview_error), "Cannot lay out the preview.");
        layout_free(&a->layout);
        memset(&a->layout, 0, sizeof(a->layout));
        return;
    }
    a->layout_valid = 1;
    float maxs = a->layout.height - a->L.pv_body.h;
    if (maxs < 0.0f) maxs = 0.0f;
    if ((float)a->preview_scroll > maxs) a->preview_scroll = (int)maxs;
    if (a->preview_scroll < 0) a->preview_scroll = 0;
}

static void ensure_cursor_visible(DocApp *a)
{
    DocLayout *L = &a->L;
    int line = 1, col = 1;
    doc_cursor_line_col(&a->doc, &line, &col);
    int li = line - 1;
    if (li < a->ed_top_line) a->ed_top_line = li;
    if (li >= a->ed_top_line + L->ed_vis_lines) a->ed_top_line = li - L->ed_vis_lines + 1;
    int nlines = doc_line_count(&a->doc);
    int max_top = nlines - L->ed_vis_lines;
    if (max_top < 0) max_top = 0;
    if (a->ed_top_line > max_top) a->ed_top_line = max_top;
    if (a->ed_top_line < 0) a->ed_top_line = 0;
    size_t ls = 0, le = 0;
    doc_line_bounds(&a->doc, li, &ls, &le);
    size_t cursor = a->doc.cursor;
    if (cursor < ls) cursor = ls;
    if (cursor > le) cursor = le;
    float x = gfx_text_width(FONT_MONO, 10, a->doc.text + ls, cursor - ls, 0.0f);
    float textw = L->ed_body.w - 42.0f - 6.0f;
    if (textw < 40.0f) textw = 40.0f;
    if (x < a->ed_hscroll) a->ed_hscroll = x;
    if (x > a->ed_hscroll + textw - 14.0f) a->ed_hscroll = x - textw + 14.0f;
    if (a->ed_hscroll < 0.0f) a->ed_hscroll = 0.0f;
}

static void refresh_after_change(DocApp *a, PuiApp *ui, int ensure)
{
    doc_app_layout(a, ui);
    if (ensure) ensure_cursor_visible(a);
    a->layout_dirty = 1;
    doc_app_update_labels(a, ui);
    doc_app_update_status_right(a, ui);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* File operations                                                     */
/* ------------------------------------------------------------------ */

static int load_file(DocApp *a, PuiApp *ui, const char *path)
{
    char full[DOC_PATH_MAX], err[200] = "";
    resolve_path(path, full, sizeof(full));
    int is_docx = pc_ci_ends_with(full, ".docx");
    size_t len = 0;
    char *text = NULL;
    if (is_docx) {
        if (doc_import_docx(full, &text, &len, err, sizeof(err)) != 0) {
            app_error(a, ui, "Cannot import %s: %s", pc_basename(full), err[0] ? err : "DOCX import failed");
            return -1;
        }
    } else {
        text = pc_read_text(full, DOC_MAX_FILE, &len, err, sizeof(err));
        if (!text) {
            app_error(a, ui, "Cannot open %s: %s", pc_basename(full), err[0] ? err : "read failed");
            return -1;
        }
    }
    for (size_t i = 0; i < len; i++) if (text[i] == '\0') text[i] = ' ';
    if (doc_set_text(&a->doc, text, len, 1) != 0) {
        free(text);
        app_error(a, ui, "Out of memory loading %s", pc_basename(full));
        return -1;
    }
    free(text);
    if (is_docx) {
        /* Imported Word content is converted into an unsaved Markdown buffer. */
        free(a->doc.saved);
        a->doc.saved = NULL;
        a->doc.saved_len = len + 1;
        a->path[0] = '\0';
    } else {
        snprintf(a->path, sizeof(a->path), "%s", full);
    }
    a->ed_top_line = 0;
    a->ed_hscroll = 0.0f;
    a->preview_scroll = 0;
    a->layout_dirty = 1;
    a->last_error[0] = '\0';
    a->preview_error[0] = '\0';
    a->ed_drag = 0;
    doc_app_layout(a, ui);
    ensure_cursor_visible(a);
    doc_app_update_labels(a, ui);
    doc_app_update_status_right(a, ui);
    int lines = doc_line_count(&a->doc);
    if (is_docx) doc_status(ui, 3.0, "Imported %s as Markdown \xC2\xB7 %d lines (unsaved)", pc_basename(full), lines);
    else doc_status(ui, 3.0, "Opened %s \xC2\xB7 %d lines", pc_basename(a->path), lines);
    pui_mark_dirty(ui);
    return 0;
}

static int save_to(DocApp *a, PuiApp *ui, const char *path)
{
    if (!path || !path[0]) {
        doc_status(ui, 2.5, "No file name entered");
        return -1;
    }
    char full[DOC_PATH_MAX], err[200] = "";
    resolve_path(path, full, sizeof(full));
    if (pc_write_file_atomic(full, a->doc.text ? a->doc.text : "", a->doc.len, err, sizeof(err)) != 0) {
        app_error(a, ui, "Save failed: %s", err[0] ? err : "write failed");
        return -1;
    }
    snprintf(a->path, sizeof(a->path), "%s", full);
    doc_mark_saved(&a->doc);
    a->layout_dirty = 1;
    doc_app_update_labels(a, ui);
    doc_app_update_status_right(a, ui);
    doc_status(ui, 3.0, "Saved %s \xC2\xB7 %zu bytes", pc_basename(a->path), a->doc.len);
    pui_mark_dirty(ui);
    return 0;
}

#ifndef XK_F3
#define XK_F3 0xFFC0u
#endif

static void prompt_cb(PuiApp *ui, const char *text);

static void do_find(DocApp *a, PuiApp *ui, int backward)
{
    if (!a->find_text[0]) {
        doc_status(ui, 2.5, "No search text (Ctrl+F opens Find)");
        return;
    }
    size_t start = 0, mlen = 0;
    int r = doc_find(&a->doc, a->find_text, strlen(a->find_text), DOC_FIND_WRAP, backward, &start, &mlen);
    if (r < 0) {
        doc_status(ui, 2.5, "Invalid search text");
        return;
    }
    if (r == 0) {
        doc_status(ui, 3.0, "No matches for \"%s\"", a->find_text);
        return;
    }
    refresh_after_change(a, ui, 1);
    int line = 1, col = 1;
    doc_cursor_line_col(&a->doc, &line, &col);
    doc_status(ui, 3.5, "%s \"%s\" \xC2\xB7 line %d \xC2\xB7 F3 next / Shift+F3 previous",
               backward ? "Previous match" : "Found", a->find_text, line);
}

static void do_replace_all(DocApp *a, PuiApp *ui)
{
    if (!a->find_text[0]) {
        doc_status(ui, 2.5, "No search text (Ctrl+H opens Replace all)");
        return;
    }
    size_t count = 0;
    int rc = doc_replace_all(&a->doc, a->find_text, strlen(a->find_text),
                             a->replace_text, strlen(a->replace_text), 0, &count);
    if (rc != 0) {
        doc_status(ui, 3.5, "Replace all failed: document would exceed the 2 MiB limit");
        return;
    }
    if (count == 0) {
        doc_status(ui, 3.0, "No replaceable matches for \"%s\"", a->find_text);
        return;
    }
    refresh_after_change(a, ui, 1);
    doc_status(ui, 3.5, "Replaced %zu occurrence%s of \"%s\" (Ctrl+Z undoes all)", count,
               count == 1 ? "" : "s", a->find_text);
}

static void find_prompt(DocApp *a, PuiApp *ui)
{
    a->prompt_mode = DOC_PROMPT_FIND;
    pui_prompt_open(ui, "Find in document", a->find_text,
                    "Literal text (case-insensitive; wraps); Enter finds next, F3/Shift+F3 repeat", prompt_cb);
}

static void replace_prompt(DocApp *a, PuiApp *ui)
{
    a->prompt_mode = DOC_PROMPT_REPLACE_FIND;
    pui_prompt_open(ui, "Replace all: find text", a->find_text,
                    "Literal text to replace everywhere (case-insensitive); next prompt asks for the replacement", prompt_cb);
}

static void prompt_cb(PuiApp *ui, const char *text)
{
    DocApp *a = (DocApp *)ui->user;
    int mode = a->prompt_mode;
    a->prompt_mode = DOC_PROMPT_NONE;
    if (mode == DOC_PROMPT_FIND) {
        if (!text || !text[0]) { doc_status(ui, 2.5, "No search text entered"); return; }
        snprintf(a->find_text, sizeof(a->find_text), "%s", text);
        do_find(a, ui, 0);
        return;
    }
    if (mode == DOC_PROMPT_REPLACE_FIND) {
        if (!text || !text[0]) { doc_status(ui, 2.5, "No search text entered"); return; }
        snprintf(a->find_text, sizeof(a->find_text), "%s", text);
        a->prompt_mode = DOC_PROMPT_REPLACE_WITH;
        pui_prompt_open(ui, "Replace all: replacement", a->replace_text,
                        "Replacement text (may be empty to delete matches); Enter replaces every occurrence", prompt_cb);
        return;
    }
    if (mode == DOC_PROMPT_REPLACE_WITH) {
        snprintf(a->replace_text, sizeof(a->replace_text), "%s", text ? text : "");
        do_replace_all(a, ui);
        return;
    }
    if (!text || !text[0]) {
        doc_status(ui, 2.5, "No path entered");
        return;
    }
    if (mode == DOC_PROMPT_SAVE_AS) {
        save_to(a, ui, text);
    } else if (mode == DOC_PROMPT_EXPORT) {
        char full[DOC_PATH_MAX], err[200] = "";
        resolve_path(text, full, sizeof(full));
        int as_docx = pc_ci_ends_with(full, ".docx");
        unsigned char *outbytes = NULL;
        size_t olen = 0;
        const char *hint = a->path[0] ? pc_basename(a->path) : "Untitled";
        if (as_docx) {
            if (doc_export_docx(a->doc.text ? a->doc.text : "", a->doc.len, hint, &outbytes, &olen, err,
                                sizeof(err)) != 0) {
                app_error(a, ui, "Export failed: %s", err[0] ? err : "cannot build DOCX");
                return;
            }
        } else {
            char *html = NULL;
            if (doc_export_html(a->doc.text ? a->doc.text : "", a->doc.len, hint, &html, &olen, err,
                                sizeof(err)) != 0) {
                app_error(a, ui, "Export failed: %s", err[0] ? err : "cannot build HTML");
                return;
            }
            outbytes = (unsigned char *)html;
        }
        int rc = pc_write_file_atomic(full, outbytes, olen, err, sizeof(err));
        free(outbytes);
        if (rc != 0) {
            app_error(a, ui, "Export failed: %s", err[0] ? err : "write failed");
            return;
        }
        doc_status(ui, 3.0, "Exported %s to %s \xC2\xB7 %zu bytes", as_docx ? "DOCX" : "HTML",
                   pc_basename(full), olen);
    }
}

static void save_current(DocApp *a, PuiApp *ui)
{
    if (!a->path[0]) {
        a->prompt_mode = DOC_PROMPT_SAVE_AS;
        pui_prompt_open(ui, "Save Markdown document", "untitled.md",
                        "File path (absolute or relative to the current directory)", prompt_cb);
        return;
    }
    save_to(a, ui, a->path);
}

static void save_as_prompt(DocApp *a, PuiApp *ui)
{
    a->prompt_mode = DOC_PROMPT_SAVE_AS;
    pui_prompt_open(ui, "Save Markdown document as", a->path[0] ? a->path : "untitled.md",
                    "File path (absolute or relative to the current directory)", prompt_cb);
}

static void export_prompt(DocApp *a, PuiApp *ui)
{
    char hint[DOC_PATH_MAX];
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
        snprintf(hint, sizeof(hint), "untitled.html");
    }
    a->prompt_mode = DOC_PROMPT_EXPORT;
    pui_prompt_open(ui, "Export HTML or DOCX", hint,
                    "Output path: .html for a web page or .docx for Word (absolute or relative)", prompt_cb);
}

static void do_new(DocApp *a, PuiApp *ui)
{
    doc_set_text(&a->doc, "", 0, 1);
    a->path[0] = '\0';
    a->ed_top_line = 0;
    a->ed_hscroll = 0.0f;
    a->preview_scroll = 0;
    a->layout_dirty = 1;
    a->ed_drag = 0;
    a->last_error[0] = '\0';
    a->preview_error[0] = '\0';
    doc_app_layout(a, ui);
    doc_app_update_labels(a, ui);
    doc_app_update_status_right(a, ui);
    doc_status(ui, 3.0, "New document");
    pui_mark_dirty(ui);
}

static void pending_confirm_cb(PuiApp *ui, int yes)
{
    DocApp *a = (DocApp *)ui->user;
    int action = a->pending;
    char path[DOC_PATH_MAX];
    snprintf(path, sizeof(path), "%s", a->pending_path);
    a->pending = DOC_PENDING_NONE;
    a->pending_path[0] = '\0';
    if (!yes) {
        doc_status(ui, 2.0, "Cancelled");
        return;
    }
    if (action == DOC_PENDING_NEW) {
        do_new(a, ui);
    } else if (action == DOC_PENDING_OPEN) {
        load_file(a, ui, path);
    } else if (action == DOC_PENDING_QUIT) {
        doc_mark_saved(&a->doc);
        pui_close(ui);
    }
}

static void open_file_cb(PuiApp *ui, char **paths, int count)
{
    DocApp *a = (DocApp *)ui->user;
    if (!paths || count <= 0 || !paths[0] || !paths[0][0]) return;
    if (doc_dirty(&a->doc)) {
        a->pending = DOC_PENDING_OPEN;
        snprintf(a->pending_path, sizeof(a->pending_path), "%s", paths[0]);
        pui_confirm_open(ui, "Unsaved changes",
                         "This document has unsaved changes. Open another file and discard them?",
                         "Discard", 1, pending_confirm_cb);
        return;
    }
    load_file(a, ui, paths[0]);
}

static void open_dialog(DocApp *a, PuiApp *ui)
{
    char dir[DOC_PATH_MAX];
    if (a->path[0]) dirname_of(a->path, dir, sizeof(dir));
    else snprintf(dir, sizeof(dir), ".");
    pui_picker_open(ui, "Open Markdown or DOCX document", dir, PUI_PICK_OPEN, "md;markdown;txt;docx", open_file_cb);
}

static void request_new(DocApp *a, PuiApp *ui)
{
    if (doc_dirty(&a->doc)) {
        a->pending = DOC_PENDING_NEW;
        a->pending_path[0] = '\0';
        pui_confirm_open(ui, "Unsaved changes",
                         "This document has unsaved changes. Start a new document and discard them?",
                         "Discard", 1, pending_confirm_cb);
        return;
    }
    do_new(a, ui);
}

static void request_quit(DocApp *a, PuiApp *ui)
{
    if (doc_dirty(&a->doc)) {
        a->pending = DOC_PENDING_QUIT;
        a->pending_path[0] = '\0';
        pui_confirm_open(ui, "Unsaved changes",
                         "This document has unsaved changes. Quit without saving?",
                         "Discard", 1, pending_confirm_cb);
        return;
    }
    pui_close(ui);
}

/* ------------------------------------------------------------------ */
/* Clipboard / editing helpers                                         */
/* ------------------------------------------------------------------ */

static void do_copy(DocApp *a, PuiApp *ui)
{
    char *out = NULL;
    size_t n = 0;
    if (doc_copy_selection(&a->doc, &out, &n) != 0) {
        doc_status(ui, 2.5, "Copy failed (out of memory)");
        return;
    }
    if (!out || n == 0) {
        free(out);
        doc_status(ui, 2.5, "No selection to copy");
        return;
    }
    if (x11_clipboard_set(out, n) != 0) {
        doc_status(ui, 3.0, "Copied %zu bytes locally; clipboard unavailable", n);
    } else {
        doc_status(ui, 2.5, "Copied %zu bytes", n);
    }
    free(out);
    pui_mark_dirty(ui);
}

static void do_cut(DocApp *a, PuiApp *ui)
{
    char *out = NULL;
    size_t n = 0;
    if (doc_cut_selection(&a->doc, &out, &n) != 0) {
        doc_status(ui, 2.5, "Cut failed (out of memory)");
        return;
    }
    if (!out || n == 0) {
        free(out);
        doc_status(ui, 2.5, "No selection to cut");
        return;
    }
    if (x11_clipboard_set(out, n) != 0) {
        doc_status(ui, 3.0, "Cut %zu bytes; clipboard unavailable", n);
    } else {
        doc_status(ui, 2.5, "Cut %zu bytes", n);
    }
    free(out);
    refresh_after_change(a, ui, 1);
}

static void do_paste(DocApp *a, PuiApp *ui)
{
    char *clip = NULL;
    size_t clen = 0;
    if (x11_clipboard_get(&clip, &clen) != 0 || !clip) {
        free(clip);
        doc_status(ui, 2.5, "Clipboard is empty or unavailable");
        return;
    }
    char *norm = (char *)malloc(clen + 1);
    if (!norm) {
        free(clip);
        doc_status(ui, 2.5, "Paste failed (out of memory)");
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
        doc_status(ui, 2.5, "Clipboard has no text");
        return;
    }
    if (doc_replace_selection(&a->doc, norm, j) != 0) {
        free(norm);
        doc_status(ui, 2.5, "Paste failed (out of memory)");
        return;
    }
    free(norm);
    refresh_after_change(a, ui, 1);
    doc_status(ui, 2.5, "Pasted %zu bytes", j);
}

static void do_undo(DocApp *a, PuiApp *ui)
{
    if (!doc_undo(&a->doc)) {
        doc_status(ui, 2.0, "Nothing to undo");
        return;
    }
    refresh_after_change(a, ui, 1);
    doc_status(ui, 2.0, "Undo");
}

static void do_redo(DocApp *a, PuiApp *ui)
{
    if (!doc_redo(&a->doc)) {
        doc_status(ui, 2.0, "Nothing to redo");
        return;
    }
    refresh_after_change(a, ui, 1);
    doc_status(ui, 2.0, "Redo");
}

/* ------------------------------------------------------------------ */
/* Mouse position helpers                                              */
/* ------------------------------------------------------------------ */

static size_t editor_pos_from_xy(DocApp *a, PuiApp *ui, int x, int y)
{
    (void)ui;
    DocLayout *L = &a->L;
    if (y < (int)L->ed_body.y) y = (int)L->ed_body.y;
    if (y >= (int)(L->ed_body.y + L->ed_body.h)) y = (int)(L->ed_body.y + L->ed_body.h - 1.0f);
    int row = (int)(((float)y - L->ed_body.y) / L->line_h);
    int line = a->ed_top_line + row;
    int nlines = doc_line_count(&a->doc);
    if (line < 0) line = 0;
    if (line >= nlines) line = nlines - 1;
    if (line < 0) line = 0;
    size_t ls = 0, le = 0;
    doc_line_bounds(&a->doc, line, &ls, &le);
    float rel = (float)x - (L->ed_body.x + 42.0f) + a->ed_hscroll;
    if (rel < 0.0f) rel = 0.0f;
    size_t pos = ls;
    size_t p = ls;
    float prev = 0.0f;
    while (p < le) {
        int adv = 1;
        pc_utf8_decode(a->doc.text + p, le - p, &adv);
        if (adv < 1) adv = 1;
        size_t nx = p + (size_t)adv;
        float w = gfx_text_width(FONT_MONO, 10, a->doc.text + ls, nx - ls, 0.0f);
        float mid = (prev + w) * 0.5f;
        if (rel < mid) { pos = p; break; }
        prev = w;
        p = nx;
        pos = p;
    }
    return pos;
}

/* ------------------------------------------------------------------ */
/* PUI callbacks                                                       */
/* ------------------------------------------------------------------ */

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

static void cb_button(PuiApp *ui, int id)
{
    DocApp *a = (DocApp *)ui->user;
    if (id == DOC_BTN_OPEN) open_dialog(a, ui);
    else if (id == DOC_BTN_SAVE) save_current(a, ui);
    else if (id == DOC_BTN_EXPORT) export_prompt(a, ui);
}

static void cb_key(PuiApp *ui, unsigned int ks, unsigned int state)
{
    DocApp *a = (DocApp *)ui->user;
    if (pui_modal_active(ui)) return;
    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    int edited = 0;
    if (ctrl) {
        if (ks == 's' || ks == 'S') {
            if (shift) save_as_prompt(a, ui);
            else save_current(a, ui);
            return;
        }
        if (ks == 'o' || ks == 'O') { open_dialog(a, ui); return; }
        if (ks == 'e' || ks == 'E') { export_prompt(a, ui); return; }
        if (ks == 'f' || ks == 'F') { find_prompt(a, ui); return; }
        if (ks == 'h' || ks == 'H') { replace_prompt(a, ui); return; }
        if (ks == 'n' || ks == 'N') { request_new(a, ui); return; }
        if (ks == 'q' || ks == 'Q') { request_quit(a, ui); return; }
        if (ks == 'a' || ks == 'A') {
            doc_select_all(&a->doc);
            doc_app_layout(a, ui);
            a->ed_drag = 0;
            ensure_cursor_visible(a);
            doc_app_update_status_right(a, ui);
            doc_status(ui, 2.0, "Selected all");
            pui_mark_dirty(ui);
            return;
        }
        if (ks == 'c' || ks == 'C') { do_copy(a, ui); return; }
        if (ks == 'x' || ks == 'X') { do_cut(a, ui); return; }
        if (ks == 'v' || ks == 'V') { do_paste(a, ui); return; }
        if (ks == 'z' || ks == 'Z') { if (shift) do_redo(a, ui); else do_undo(a, ui); return; }
        if (ks == 'y' || ks == 'Y') { do_redo(a, ui); return; }
        if (ks == XK_Home) { doc_move_doc_start(&a->doc, shift); edited = 1; }
        else if (ks == XK_End) { doc_move_doc_end(&a->doc, shift); edited = 1; }
        else if (ks == XK_Left) { doc_move_word(&a->doc, -1, shift); edited = 1; }
        else if (ks == XK_Right) { doc_move_word(&a->doc, 1, shift); edited = 1; }
        if (edited) {
            refresh_after_change(a, ui, 1);
            pui_mark_dirty(ui);
        }
        return;
    }
    if (ks == XK_F3) {
        do_find(a, ui, shift);
        return;
    }
    if (ks == XK_Escape) {
        if (doc_has_selection(&a->doc)) {
            doc_clear_selection(&a->doc);
            doc_app_update_status_right(a, ui);
            doc_status(ui, 2.0, "Selection cleared");
            pui_mark_dirty(ui);
        }
        return;
    }
    if (ks == XK_Return || ks == XK_KP_Enter) {
        if (doc_insert_newline(&a->doc) == 0) { refresh_after_change(a, ui, 1); edited = 1; }
    } else if (ks == XK_Tab) {
        if (doc_insert_char(&a->doc, "  ", 2) == 0) { refresh_after_change(a, ui, 1); edited = 1; }
    } else if (ks == XK_BackSpace) {
        if (doc_backspace(&a->doc) == 0) { refresh_after_change(a, ui, 1); edited = 1; }
    } else if (ks == XK_Delete) {
        if (doc_delete(&a->doc) == 0) { refresh_after_change(a, ui, 1); edited = 1; }
    } else if (ks == XK_Left) {
        doc_move_left(&a->doc, shift); edited = 1;
    } else if (ks == XK_Right) {
        doc_move_right(&a->doc, shift); edited = 1;
    } else if (ks == XK_Up) {
        doc_move_vertical(&a->doc, -1, shift); edited = 1;
    } else if (ks == XK_Down) {
        doc_move_vertical(&a->doc, 1, shift); edited = 1;
    } else if (ks == XK_Page_Up) {
        int n = a->L.ed_vis_lines - 1; if (n < 1) n = 1;
        doc_move_vertical(&a->doc, -n, shift); edited = 1;
    } else if (ks == XK_Page_Down) {
        int n = a->L.ed_vis_lines - 1; if (n < 1) n = 1;
        doc_move_vertical(&a->doc, n, shift); edited = 1;
    } else if (ks == XK_Home) {
        doc_move_home(&a->doc, shift); edited = 1;
    } else if (ks == XK_End) {
        doc_move_end(&a->doc, shift); edited = 1;
    } else {
        char buf[4];
        char n = keysym_utf8(ks, buf);
        if (n > 0) {
            a->ed_drag = 0;
            if (doc_insert_char(&a->doc, buf, (size_t)n) == 0) {
                refresh_after_change(a, ui, 1);
                edited = 1;
            }
        }
    }
    if (edited) {
        doc_app_update_status_right(a, ui);
        pui_mark_dirty(ui);
    }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    DocApp *a = (DocApp *)ui->user;
    if (button != 1 || pui_modal_active(ui)) return;
    doc_app_layout(a, ui);
    if (in_rect(x, y, a->L.ed_body)) {
        size_t pos = editor_pos_from_xy(a, ui, x, y);
        doc_set_cursor(&a->doc, pos, 0);
        a->ed_drag = 1;
        ensure_cursor_visible(a);
        doc_app_update_status_right(a, ui);
        pui_mark_dirty(ui);
    } else {
        a->ed_drag = 0;
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    DocApp *a = (DocApp *)ui->user;
    if (!a->ed_drag || pui_modal_active(ui)) return;
    doc_app_layout(a, ui);
    size_t pos = editor_pos_from_xy(a, ui, x, y);
    doc_set_cursor(&a->doc, pos, 1);
    doc_app_update_status_right(a, ui);
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    DocApp *a = (DocApp *)ui->user;
    a->ed_drag = 0;
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    DocApp *a = (DocApp *)ui->user;
    if (pui_modal_active(ui)) return;
    doc_app_layout(a, ui);
    if (in_rect(x, y, a->L.ed_body) || in_rect(x, y, a->L.ed_panel)) {
        int step = delta > 0 ? -3 : 3;
        a->ed_top_line += step;
        int nlines = doc_line_count(&a->doc);
        int max_top = nlines - a->L.ed_vis_lines;
        if (max_top < 0) max_top = 0;
        if (a->ed_top_line < 0) a->ed_top_line = 0;
        if (a->ed_top_line > max_top) a->ed_top_line = max_top;
        pui_mark_dirty(ui);
    } else if (in_rect(x, y, a->L.pv_body) || in_rect(x, y, a->L.pv_panel)) {
        int step = delta > 0 ? -64 : 64;
        a->preview_scroll += step;
        if (a->layout_valid) {
            float maxs = a->layout.height - a->L.pv_body.h;
            if (maxs < 0.0f) maxs = 0.0f;
            if ((float)a->preview_scroll > maxs) a->preview_scroll = (int)maxs;
        }
        if (a->preview_scroll < 0) a->preview_scroll = 0;
        pui_mark_dirty(ui);
    }
}

static void cb_resize(PuiApp *ui)
{
    DocApp *a = (DocApp *)ui->user;
    doc_app_layout(a, ui);
    ensure_cursor_visible(a);
    a->layout_dirty = 1;
    pui_mark_dirty(ui);
}

static int cb_close(PuiApp *ui)
{
    DocApp *a = (DocApp *)ui->user;
    if (pui_modal_active(ui)) return 1;
    if (!doc_dirty(&a->doc)) return 0;
    a->pending = DOC_PENDING_QUIT;
    a->pending_path[0] = '\0';
    pui_confirm_open(ui, "Unsaved changes",
                     "This document has unsaved changes. Close without saving?", "Discard", 1,
                     pending_confirm_cb);
    return 1;
}

static void cb_cleanup(PuiApp *ui)
{
    DocApp *a = (DocApp *)ui->user;
    if (!a) return;
    if (a->layout_valid) { layout_free(&a->layout); a->layout_valid = 0; }
    if (a->md) { md_free(a->md); a->md = NULL; }
    doc_free(&a->doc);
    free(a);
}

static void cb_draw(PuiApp *ui)
{
    DocApp *a = (DocApp *)ui->user;
    if (a) doc_app_draw(a, ui);
}

/* ------------------------------------------------------------------ */
/* CLI                                                                 */
/* ------------------------------------------------------------------ */

static void print_help(void)
{
    puts("docpretty 1.0 - split Markdown document editor/preview with HTML/DOCX export and DOCX import");
    puts("");
    puts("Usage:");
    puts("  docpretty [options] [FILE]        open the GUI (FILE optional Markdown document)");
    puts("  docpretty --html FILE             write a complete HTML document to stdout");
    puts("  docpretty --docx FILE             write a .docx WordprocessingML package to stdout (binary)");
    puts("  docpretty --import-docx FILE      convert a .docx package to Markdown on stdout");
    puts("  docpretty --export-md FILE [OUT]  export supported file to Markdown + layout report");
    puts("  docpretty --version | --help");
    puts("");
    puts("Options:");
    puts("  --theme light|dark     GUI theme (default light)");
    puts("  --width N --height N   window/render size (default 1240x800, minimum 980x640)");
    puts("  --render OUT.png       render the current state offscreen to a PNG and exit");
    puts("  --html FILE            headless: read FILE (max 2 MiB) and print exported HTML");
    puts("  --docx FILE            headless: read FILE (max 2 MiB) and print a .docx ZIP package");
    puts("  --import-docx FILE     headless: convert FILE (.docx) to Markdown and print it");
    puts("  --export-md FILE [OUT] export .docx/raster-image/Markdown/text to a Markdown file at");
    puts("                         OUT (default: FILE with .md suffix); embedded images are");
    puts("                         saved as PNG beside OUT and linked; appends a layout/resources report");
    puts("  --version              print version");
    puts("  --help                 print this help");
    puts("");
    puts("Editor:");
    puts("  Type Markdown directly; preview renders headings, bold/italic/code, links,");
    puts("  lists, quotes, fenced code, tables, images and horizontal rules via the");
    puts("  mdpretty engine. Arrow/Home/End/Page keys move; Shift+movement and mouse");
    puts("  drag select; Ctrl+A selects all; Ctrl+C/X/V copy/cut/paste; Tab inserts");
    puts("  two spaces; Ctrl+Z undo, Ctrl+Y or Ctrl+Shift+Z redo.");
    puts("  Ctrl+F find (literal, case-insensitive, wraps; Enter selects next match);");
    puts("  F3 next match, Shift+F3 previous match; Ctrl+H replace all occurrences");
    puts("  (asks for find text then replacement; empty replacement deletes matches;");
    puts("  a single Ctrl+Z undoes the whole replacement).");
    puts("  Ctrl+O open (.md or .docx import); Ctrl+S save; Ctrl+Shift+S save as;");
    puts("  Ctrl+E export HTML or DOCX; Ctrl+N new; Ctrl+Q quit. Unsaved documents");
    puts("  prompt before close/open/new. Mouse wheel scrolls the source or preview.");
    puts("  Mouse wheel scrolls the source or preview. Files are saved atomically.");
    puts("");
    puts("Markdown subset: # headings, paragraphs, **bold**, *italic*, `code`,");
    puts("  [links](url), ![alt](image), -/1. lists, > quotes, ``` code fences,");
    puts("  pipe tables, --- rules. Preview reveals relative images from the file's");
    puts("  directory; HTML export keeps image URLs relative to the export location.");
    puts("");
    puts("Exit codes: 0 success; 1 headless read/export error or missing FILE; 2 usage error.");
    puts("  --export-md additionally: 3 unsupported format, 4 damaged/corrupt input,");
    puts("  5 password-protected/encrypted input.");
    puts("Limits: 2 MiB document, 200 undo snapshots / 16 MiB undo history. DOCX");
    puts("export/import cover headings, emphasis, code, links, lists, quotes, rules,");
    puts("tables and text (images become alt-text placeholders); no WYSIWYG editing.");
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
    const char *docx_in = NULL;
    const char *import_docx = NULL;
    const char *export_md_in = NULL;
    const char *export_md_out = NULL;
    const char *input = NULL;
    const char *render_out = NULL;
    const char *theme = "light";
    int width = 1240, height = 800;
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        const char *val = NULL;
        char name[64];
        if (!strcmp(arg, "--version")) { puts("docpretty 1.0"); return 0; }
        if (!strcmp(arg, "--help") || !strcmp(arg, "-h")) { print_help(); return 0; }
        if (!strncmp(arg, "--", 2) && strchr(arg, '=')) {
            size_t n = (size_t)(strchr(arg, '=') - arg);
            if (n >= sizeof(name)) { fprintf(stderr, "prettydoc: option too long\n"); return 2; }
            memcpy(name, arg, n); name[n] = '\0';
            arg = name; val = strchr(argv[i], '=') + 1;
        }
        if (!strcmp(arg, "--html")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "prettydoc: --html needs a file\n"); return 2; } val = argv[i]; }
            html_in = val;
        } else if (!strcmp(arg, "--docx")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "prettydoc: --docx needs a file\n"); return 2; } val = argv[i]; }
            docx_in = val;
        } else if (!strcmp(arg, "--import-docx")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "prettydoc: --import-docx needs a file\n"); return 2; } val = argv[i]; }
            import_docx = val;
        } else if (!strcmp(arg, "--export-md") || !strcmp(arg, "--to-md")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "prettydoc: --export-md needs an input file\n"); return 2; } val = argv[i]; }
            export_md_in = val;
            if (i + 1 < argc && argv[i + 1][0] != '-') export_md_out = argv[++i];
        } else if (!strcmp(arg, "--theme")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "prettydoc: --theme needs a value\n"); return 2; } val = argv[i]; }
            theme = val;
        } else if (!strcmp(arg, "--width")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "prettydoc: --width needs a value\n"); return 2; } val = argv[i]; }
            if (parse_dim(val, 980, 8192, &width) != 0) { fprintf(stderr, "prettydoc: width must be 980..8192\n"); return 2; }
        } else if (!strcmp(arg, "--height")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "prettydoc: --height needs a value\n"); return 2; } val = argv[i]; }
            if (parse_dim(val, 640, 8192, &height) != 0) { fprintf(stderr, "prettydoc: height must be 640..8192\n"); return 2; }
        } else if (!strcmp(arg, "--render")) {
            if (!val) { if (++i >= argc) { fprintf(stderr, "prettydoc: --render needs a path\n"); return 2; } val = argv[i]; }
            render_out = val;
        } else if (arg[0] == '-') {
            fprintf(stderr, "prettydoc: unknown option '%s'\n", arg);
            return 2;
        } else {
            if (input) { fprintf(stderr, "prettydoc: multiple input files\n"); return 2; }
            input = arg;
        }
    }
    if (strcmp(theme, "light") && strcmp(theme, "dark")) {
        fprintf(stderr, "prettydoc: theme must be light or dark\n");
        return 2;
    }
    int headless_count = (html_in != NULL) + (docx_in != NULL) + (import_docx != NULL);
    if (export_md_in) {
        if (headless_count || input || render_out) {
            fprintf(stderr, "prettydoc: --export-md cannot be combined with an input file, --render, --html, --docx or --import-docx\n");
            return 2;
        }
        char derived[DOC_PATH_MAX];
        const char *outp = export_md_out;
        if (!outp) {
            snprintf(derived, sizeof(derived), "%s", export_md_in);
            size_t dl = strlen(derived);
            const char *base = pc_basename(derived);
            char *slash = NULL;
            for (char *p = derived; *p; p++) if (*p == '/' || *p == '\\') slash = p;
            char *dot = strrchr(derived, '.');
            if (pc_ci_ends_with(derived, ".md") || pc_ci_ends_with(derived, ".markdown")) {
                char *ext = strrchr(derived, '.');
                if (ext && (!slash || ext > slash)) { *ext = '\0'; dl = strlen(derived); }
                if (dl + 12 < sizeof(derived)) {
                    snprintf(derived + dl, sizeof(derived) - dl, ".export.md");
                }
            } else if (dot && (!slash || dot > slash)) {
                size_t keep = (size_t)(dot - derived);
                if (keep + 4 < sizeof(derived)) {
                    memcpy(derived + keep, ".md", 4);
                }
            } else if (dl + 4 < sizeof(derived)) {
                snprintf(derived + dl, sizeof(derived) - dl, ".md");
            }
            (void)base;
            outp = derived;
        }
        char eerr[256] = "";
        int erc = doc_export_markdown_file(export_md_in, outp, eerr, sizeof(eerr));
        if (erc != 0) {
            fprintf(stderr, "prettydoc: Markdown export failed (exit %d): %s\n", erc, eerr[0] ? eerr : "unknown error");
            return erc;
        }
        printf("wrote %s\n", outp);
        return 0;
    }
    if (headless_count && (input || render_out || headless_count > 1)) {
        fprintf(stderr, "prettydoc: --html/--docx/--import-docx cannot be combined with each other, an input file or --render\n");
        return 2;
    }
    if (import_docx) {
        char err[256] = "";
        char *md = NULL;
        size_t mdlen = 0;
        if (doc_import_docx(import_docx, &md, &mdlen, err, sizeof(err)) != 0) {
            fprintf(stderr, "prettydoc: import failed: %s\n", err[0] ? err : "cannot read DOCX");
            return 1;
        }
        size_t wrote = mdlen ? fwrite(md, 1, mdlen, stdout) : 0;
        free(md);
        if (wrote != mdlen) {
            fprintf(stderr, "prettydoc: write error on standard output\n");
            return 1;
        }
        return 0;
    }
    if (html_in || docx_in) {
        const char *export_in = html_in ? html_in : docx_in;
        int as_docx = docx_in != NULL;
        char err[256] = "";
        size_t len = 0;
        char *text = pc_read_text(export_in, DOC_MAX_FILE, &len, err, sizeof(err));
        if (!text) {
            fprintf(stderr, "prettydoc: cannot read %s: %s\n", export_in, err[0] ? err : "read failed");
            return 1;
        }
        for (size_t i = 0; i < len; i++) if (text[i] == '\0') text[i] = ' ';
        if (as_docx) {
            unsigned char *docx = NULL;
            size_t dlen = 0;
            if (doc_export_docx(text, len, pc_basename(export_in), &docx, &dlen, err, sizeof(err)) != 0) {
                fprintf(stderr, "prettydoc: export failed: %s\n", err[0] ? err : "unknown error");
                free(text);
                return 1;
            }
            size_t wrote = fwrite(docx, 1, dlen, stdout);
            free(docx);
            free(text);
            if (wrote != dlen) {
                fprintf(stderr, "prettydoc: write error on standard output\n");
                return 1;
            }
            return 0;
        } else {
            char *html = NULL;
            size_t hlen = 0;
            if (doc_export_html(text, len, pc_basename(export_in), &html, &hlen, err, sizeof(err)) != 0) {
                fprintf(stderr, "prettydoc: export failed: %s\n", err[0] ? err : "unknown error");
                free(text);
                return 1;
            }
            fwrite(html, 1, hlen, stdout);
            free(html);
            free(text);
            return 0;
        }
    }

    DocApp *app = (DocApp *)calloc(1, sizeof(DocApp));
    if (!app) { fprintf(stderr, "prettydoc: out of memory\n"); return 1; }
    doc_init(&app->doc);
    app->dark = !strcmp(theme, "dark");
    PuiApp ui;
    memset(&ui, 0, sizeof(ui));
    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "docpretty";
    spec.brand_glyph = "dp";
    spec.width = width;
    spec.height = height;
    spec.min_width = 980;
    spec.min_height = 640;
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
        fprintf(stderr, "prettydoc: cannot load fonts\n");
        doc_free(&app->doc);
        free(app);
        return 1;
    }
    if (pui_app_init(&ui, &spec) != 0) {
        fprintf(stderr, "prettydoc: cannot initialize the window\n");
        doc_free(&app->doc);
        free(app);
        return 1;
    }
    pui_add_button(&ui, DOC_BTN_OPEN, "Open", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, DOC_BTN_SAVE, "Save", "Ctrl+S", PUI_BTN_PRIMARY);
    pui_add_button(&ui, DOC_BTN_EXPORT, "Export", "Ctrl+E", PUI_BTN_NORMAL);
    doc_app_layout(app, &ui);
    doc_app_update_labels(app, &ui);
    doc_app_update_status_right(app, &ui);
    if (input) {
        if (load_file(app, &ui, input) != 0) {
            doc_app_layout(app, &ui);
            doc_app_update_labels(app, &ui);
            doc_app_update_status_right(app, &ui);
        }
    } else {
        doc_status(&ui, 0.0, "New document \xC2\xB7 Ctrl+S saves, Ctrl+O opens, Ctrl+E exports HTML");
    }
    if (render_out) {
        int rc = pui_render_png(&ui, render_out);
        if (rc != 0) {
            fprintf(stderr, "prettydoc: cannot render %s\n", render_out);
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
