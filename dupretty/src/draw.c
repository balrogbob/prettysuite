/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* draw.c - layout-independent drawing for dupretty: toolbar, path bar, treemap/sunburst/largest, inspector. */
#include "app.h"
#include "pc.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DU_TWO_PI 6.28318530717958647692f

/* ------------------------------------------------------------------ */
/* General helpers                                                     */
/* ------------------------------------------------------------------ */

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

static void centered_fit_text(Canvas *c, FontFace face, int px, PuiRect r, float cy,
                              uint32_t color, float alpha, float tracking, const char *s)
{
    float tw = gfx_text_width(face, px, s, strlen(s), tracking);
    float tx = r.x + (r.w - tw) * 0.5f;
    if (tx < r.x + 8.0f) tx = r.x + 8.0f;
    pui_draw_text_fit(c, face, px, tx, pui_centered_baseline(face, px, cy), r.w - 16.0f,
                      color, alpha, tracking, s, strlen(s));
}

static void center_message(Canvas *c, const Theme *th, PuiRect r, const char *title,
                           uint32_t title_col, const char *l1, const char *l2, const char *l3)
{
    int nlines = (l1 ? 1 : 0) + (l2 ? 1 : 0) + (l3 ? 1 : 0);
    float total = 28.0f + (float)nlines * 22.0f;
    float y = r.y + (r.h - total) * 0.5f;
    if (y < r.y + 10.0f) y = r.y + 10.0f;
    float cy = y + 12.0f;
    centered_fit_text(c, FONT_SANS_BOLD, 14, r, cy, title_col, 1.0f, 0.0f, title);
    cy += 28.0f;
    if (l1) { centered_fit_text(c, FONT_SANS, 11, r, cy, th->muted, 0.96f, 0.0f, l1); cy += 22.0f; }
    if (l2) { centered_fit_text(c, FONT_SANS, 11, r, cy, th->muted, 0.96f, 0.0f, l2); cy += 22.0f; }
    if (l3) centered_fit_text(c, FONT_SANS, 11, r, cy, th->muted, 0.96f, 0.0f, l3);
}

/* ------------------------------------------------------------------ */
/* Categories                                                          */
/* ------------------------------------------------------------------ */

enum { CAT_FOLDER, CAT_CODE, CAT_DOCS, CAT_DATA, CAT_MEDIA, CAT_ARCHIVE, CAT_LOGS, CAT_OTHER };

static int ext_in(const char *ext, const char *const *list)
{
    for (int i = 0; list[i]; i++) if (!strcmp(ext, list[i])) return 1;
    return 0;
}

static int category_of(const DuNode *n)
{
    if (!n || n->is_dir) return CAT_FOLDER;
    const char *name = n->name ? n->name : "";
    const char *dot = strrchr(name, '.');
    if (!dot || !dot[1]) return CAT_OTHER;
    char ext[12];
    size_t k = 0;
    for (const char *p = dot + 1; *p && k + 1 < sizeof(ext); p++) {
        if (*p == '.' || *p == ' ' || *p == '/') break;
        ext[k++] = (char)tolower((unsigned char)*p);
    }
    ext[k] = '\0';
    if (!ext[0]) return CAT_OTHER;
    static const char *const code[] = { "c", "h", "cc", "cpp", "cxx", "hpp", "hh", "py", "js",
        "jsx", "mjs", "cjs", "ts", "tsx", "rs", "go", "java", "cs", "sh", "bash", "zsh", "bat",
        "cmd", "ps1", "psm1", "rb", "php", "lua", "swift", "kt", "kts", "scala", "pl", "pm",
        "asm", "s", "dart", "html", "htm", "css", "scss", "sass", "less", "vue", "svelte", NULL };
    static const char *const docs[] = { "md", "markdown", "txt", "rst", "pdf", "doc", "docx",
        "odt", "rtf", "tex", "epub", "org", "adoc", NULL };
    static const char *const data[] = { "json", "jsonl", "csv", "tsv", "ini", "cfg", "conf",
        "xml", "yaml", "yml", "toml", "env", "properties", "sql", "db", "sqlite", "dat", NULL };
    static const char *const media[] = { "png", "jpg", "jpeg", "gif", "webp", "bmp", "svg",
        "ico", "tif", "tiff", "mp3", "wav", "ogg", "flac", "mp4", "mov", "avi", "mkv", "webm",
        "m4a", "m4v", "psd", NULL };
    static const char *const archive[] = { "zip", "tar", "gz", "tgz", "bz2", "xz", "7z", "rar",
        "zst", "lz4", "lzma", "iso", "deb", "rpm", "pak", "bin", NULL };
    static const char *const logs[] = { "log", NULL };
    if (ext_in(ext, code)) return CAT_CODE;
    if (ext_in(ext, docs)) return CAT_DOCS;
    if (ext_in(ext, data)) return CAT_DATA;
    if (ext_in(ext, media)) return CAT_MEDIA;
    if (ext_in(ext, archive)) return CAT_ARCHIVE;
    if (ext_in(ext, logs)) return CAT_LOGS;
    return CAT_OTHER;
}

static const char *category_name(int cat)
{
    switch (cat) {
    case CAT_FOLDER: return "Folder";
    case CAT_CODE: return "Code";
    case CAT_DOCS: return "Docs";
    case CAT_DATA: return "Data";
    case CAT_MEDIA: return "Media";
    case CAT_ARCHIVE: return "Archive";
    case CAT_LOGS: return "Logs";
    default: return "Other";
    }
}

static uint32_t category_color(const Theme *th, int cat)
{
    switch (cat) {
    case CAT_FOLDER: return th->accent;
    case CAT_CODE: return th->dark ? 0x6FA3D6 : 0x4F7FAD;
    case CAT_DOCS: return th->dark ? 0x7DBFA4 : 0x5E927A;
    case CAT_DATA: return th->dark ? 0xD4B066 : 0xB58A3E;
    case CAT_MEDIA: return th->dark ? 0xCB86B4 : 0xA65A86;
    case CAT_ARCHIVE: return th->dark ? 0xA590DA : 0x7763A8;
    case CAT_LOGS: return th->dark ? 0x7BB8C2 : 0x4F8C96;
    default: return th->dark ? 0x8D96A6 : 0x9A9286;
    }
}

static int dominant_category(const DuTree *t, int node)
{
    if (!t || node < 0 || node >= t->count) return CAT_OTHER;
    const DuNode *n = &t->nodes[node];
    if (!n->is_dir) return category_of(n);
    if (!t->child_start) return CAT_OTHER;
    double sums[8];
    for (int i = 0; i < 8; i++) sums[i] = 0.0;
    int a = t->child_start[node], b = t->child_start[node + 1];
    for (int k = a; k < b; k++) {
        int ci = t->children[k];
        if (t->nodes[ci].size == 0) continue;
        int cat = dominant_category(t, ci);
        sums[cat] += (double)t->nodes[ci].size;
    }
    int best = CAT_OTHER;
    double bv = 0.0;
    for (int c = 0; c < 8; c++) {
        if (sums[c] > bv) { bv = sums[c]; best = c; }
    }
    return best;
}

static void root_display_name(const App *s, char *out, size_t cap)
{
    const char *b = pc_basename(s->root);
    if (pc_path_is_root(s->root) || !b || !b[0]) snprintf(out, cap, "/");
    else snprintf(out, cap, "%s", b);
}

static void node_display_name(const App *s, int node, char *out, size_t cap)
{
    out[0] = '\0';
    if (node < 0 || !s->tree_ready || node >= s->scan.tree.count) { snprintf(out, cap, "other"); return; }
    if (node == 0) { root_display_name(s, out, cap); return; }
    snprintf(out, cap, "%s", s->scan.tree.nodes[node].name);
}

/* ------------------------------------------------------------------ */
/* Toolbar and path bar                                                */
/* ------------------------------------------------------------------ */

static void draw_tb_btn(Canvas *c, PuiApp *ui, PuiRect r, const char *label,
                        int active, int enabled, int danger, int font_px)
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
    } else {
        fill = active ? th->accent_soft : (hover ? th->button_hover : th->button_bg);
        border = active ? th->accent : th->button_border;
        text = active ? th->accent : (enabled ? th->ink : th->muted);
        alpha = enabled ? 1.0f : 0.45f;
    }
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 7.5f, fill, enabled ? 1.0f : 0.55f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 7.0f, 1.0f,
                          border, active ? 0.85f : (enabled ? 0.95f : 0.45f));
    float tw = gfx_text_width(FONT_SANS_BOLD, font_px, label, strlen(label), 0.05f);
    float baseline = pui_centered_baseline(FONT_SANS_BOLD, font_px, r.y + r.h * 0.5f);
    if (tw > r.w - 6.0f) {
        pui_draw_text_fit(c, FONT_SANS_BOLD, font_px, r.x + 3.0f, baseline, r.w - 6.0f,
                          text, alpha, 0.05f, label, strlen(label));
    } else {
        gfx_draw_text(c, FONT_SANS_BOLD, font_px, r.x + (r.w - tw) * 0.5f, baseline,
                      text, alpha, label, strlen(label), 0.05f);
    }
}

static void draw_toolbar(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    int scanning = !s->scan.done && !s->scan.failed;
    int up_enabled = !scanning && s->tree_ready && s->view != DU_VIEW_LARGEST && s->cur_node > 0;
    int del_enabled = !scanning && s->tree_ready && s->sel_node > 0;
    draw_tb_btn(c, ui, s->L.r_tm, "Treemap", s->view == DU_VIEW_TREEMAP, 1, 0, 11);
    draw_tb_btn(c, ui, s->L.r_sun, "Sunburst", s->view == DU_VIEW_SUNBURST, 1, 0, 11);
    draw_tb_btn(c, ui, s->L.r_largest, "Largest", s->view == DU_VIEW_LARGEST, 1, 0, 11);
    draw_tb_btn(c, ui, s->L.r_up, "Up", 0, up_enabled, 0, 11);
    draw_tb_btn(c, ui, s->L.r_delete, "Delete", 0, del_enabled, 1, 11);

    const char *hint = "1/2/3 views \xC2\xB7 Enter folder \xC2\xB7 Backspace up \xC2\xB7 Del delete \xC2\xB7 F5 rescan";
    float left = s->L.r_delete.x + s->L.r_delete.w + 12.0f;
    float right = s->L.card.x + s->L.card.w - 12.0f;
    if (right - left >= 100.0f) {
        float base = pui_centered_baseline(FONT_SANS, 10, s->L.r_delete.y + s->L.r_delete.h * 0.5f);
        pui_draw_text_fit(c, FONT_SANS, 10, left, base, right - left, th->muted, 0.95f, 0.01f,
                          hint, strlen(hint));
    }
}

static void draw_path_row(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect r = s->L.path_rect;
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, 10.0f, th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 9.5f, 1.0f,
                          th->border, 0.85f);
    char rootname[160];
    root_display_name(s, rootname, sizeof(rootname));
    char crumb[DU_PATH_MAX + 200];
    int scanning = !s->scan.done && !s->scan.failed;
    if (scanning || !s->tree_ready) {
        if (pc_path_is_root(s->root)) snprintf(crumb, sizeof(crumb), "/");
        else snprintf(crumb, sizeof(crumb), "%s", rootname);
    } else if (s->view == DU_VIEW_LARGEST) {
        if (pc_path_is_root(s->root)) snprintf(crumb, sizeof(crumb), "/ \xC2\xB7 all files");
        else snprintf(crumb, sizeof(crumb), "%s \xC2\xB7 all files", rootname);
    } else if (s->cur_node == 0 || !s->cur_rel[0]) {
        snprintf(crumb, sizeof(crumb), "%s", rootname);
    } else if (pc_path_is_root(s->root)) {
        snprintf(crumb, sizeof(crumb), "/%s", s->cur_rel);
    } else {
        snprintf(crumb, sizeof(crumb), "%s / %s", rootname, s->cur_rel);
    }

    char summary[160] = "";
    if (scanning) {
        snprintf(summary, sizeof(summary), "scanning\xE2\x80\xA6 %d files", s->scan.live_files);
    } else if (!s->tree_ready) {
        snprintf(summary, sizeof(summary), "scan failed");
    } else if (s->view == DU_VIEW_LARGEST) {
        char sz[32];
        pc_format_size(s->scan.tree.nodes[0].size, sz, sizeof(sz));
        snprintf(summary, sizeof(summary), "%d files \xC2\xB7 %s", s->scan.tree.total_files, sz);
    } else if (s->cur_node >= 0 && s->cur_node < s->scan.tree.count) {
        const DuNode *n = &s->scan.tree.nodes[s->cur_node];
        char sz[32];
        pc_format_size(n->size, sz, sizeof(sz));
        snprintf(summary, sizeof(summary), "%s \xC2\xB7 %d files \xC2\xB7 %d folders",
                 sz, (int)n->file_count, (int)(n->dir_count > 0 ? n->dir_count - 1 : 0));
    }
    float sw = summary[0] ? gfx_text_width(FONT_SANS_BOLD, 10, summary, strlen(summary), 0.01f) : 0.0f;
    if (summary[0]) {
        pui_draw_text_right(c, FONT_SANS_BOLD, 10, r.x + r.w - 14.0f,
                            pui_centered_baseline(FONT_SANS_BOLD, 10, r.y + r.h * 0.5f),
                            th->ink_soft, 0.95f, 0.01f, summary, strlen(summary));
    }
    float maxw = r.w - 28.0f - (summary[0] ? sw + 14.0f : 0.0f);
    if (maxw < 40.0f) maxw = 40.0f;
    pui_draw_text_tail(c, FONT_SANS_BOLD, 11, r.x + 14.0f,
                       pui_centered_baseline(FONT_SANS_BOLD, 11, r.y + r.h * 0.5f),
                       maxw, th->ink, 1.0f, crumb);
}

/* ------------------------------------------------------------------ */
/* Tooltips                                                            */
/* ------------------------------------------------------------------ */

static void draw_tooltip(Canvas *c, const Theme *th, PuiRect bounds,
                         float ax, float ay, float mx, float my,
                         const char *title, uint32_t title_col,
                         const char *l1, const char *l2)
{
    float tw = gfx_text_width(FONT_SANS_BOLD, 10, title, strlen(title), 0.0f);
    float w1 = l1 ? gfx_text_width(FONT_SANS, 9, l1, strlen(l1), 0.0f) : 0.0f;
    float w2 = l2 ? gfx_text_width(FONT_SANS, 9, l2, strlen(l2), 0.0f) : 0.0f;
    float tw_max = tw > w1 ? tw : w1;
    if (w2 > tw_max) tw_max = w2;
    float w = tw_max + 22.0f;
    if (w < 120.0f) w = 120.0f;
    if (w > 300.0f) w = 300.0f;
    float h = 22.0f + (l1 ? 14.0f : 0.0f) + (l2 ? 14.0f : 0.0f);
    float x = ax + 14.0f, y = ay + 16.0f;
    if (x + w > bounds.x + bounds.w - 4.0f) x = ax - w - 10.0f;
    if (x < bounds.x + 4.0f) x = bounds.x + 4.0f;
    if (y + h > bounds.y + bounds.h - 4.0f) y = ay - h - 10.0f;
    if (y < bounds.y + 4.0f) y = bounds.y + 4.0f;
    gfx_shadow_round_rect(c, x, y + 2.0f, w, h, 7.0f, 10.0f, 3.0f, th->shadow, th->dark ? 0.5f : 0.22f);
    gfx_fill_round_rect(c, x, y, w, h, 7.0f, th->card, 0.98f);
    gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 6.5f, 1.0f, th->border, 0.95f);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 10, x + 10.0f, y + 16.0f, w - 20.0f,
                      title_col, 1.0f, 0.0f, title, strlen(title));
    float ly = y + 30.0f;
    if (l1) {
        pui_draw_text_fit(c, FONT_SANS, 9, x + 10.0f, ly, w - 20.0f, th->ink_soft, 0.96f,
                          0.0f, l1, strlen(l1));
        ly += 14.0f;
    }
    if (l2) {
        pui_draw_text_fit(c, FONT_SANS, 9, x + 10.0f, ly, w - 20.0f, th->muted, 0.96f,
                          0.0f, l2, strlen(l2));
    }
    (void)mx; (void)my;
}

static void block_info(const App *s, int node, int count, uint64_t size, uint64_t ref_total,
                       char *name, size_t namecap, char *l1, size_t l1cap, char *l2, size_t l2cap)
{
    if (node >= 0 && s->tree_ready && node < s->scan.tree.count) {
        const DuNode *n = &s->scan.tree.nodes[node];
        snprintf(name, namecap, "%s", n->name && n->name[0] ? n->name : "/");
        char sz[32];
        pc_format_size(size, sz, sizeof(sz));
        double pct = ref_total > 0 ? 100.0 * (double)size / (double)ref_total : 0.0;
        snprintf(l1, l1cap, "%s \xC2\xB7 %.1f%%", sz, pct);
        if (n->is_dir) snprintf(l2, l2cap, "Folder \xC2\xB7 %d files \xC2\xB7 double-click to open",
                                (int)n->file_count);
        else snprintf(l2, l2cap, "%s file \xC2\xB7 click to select", category_name(category_of(n)));
    } else {
        snprintf(name, namecap, "other (%d items)", count);
        char sz[32];
        pc_format_size(size, sz, sizeof(sz));
        double pct = ref_total > 0 ? 100.0 * (double)size / (double)ref_total : 0.0;
        snprintf(l1, l1cap, "%s \xC2\xB7 %.1f%%", sz, pct);
        snprintf(l2, l2cap, "Grouped smaller children");
    }
}

/* ------------------------------------------------------------------ */
/* Treemap                                                             */
/* ------------------------------------------------------------------ */

static void draw_treemap(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect vp = s->L.view_panel;
    if (s->ntm <= 0) {
        if (s->scan.tree.total_files == 0) {
            center_message(c, th, vp, "No files here", th->ink,
                           "This folder tree contains no regular files.",
                           "Choose another folder or rescan (F5).", NULL);
        } else if (s->cur_node == 0) {
            center_message(c, th, vp, "Nothing to chart", th->ink,
                           "All files here are zero bytes.",
                           "Use the Largest view to see the file list.", NULL);
        } else {
            center_message(c, th, vp, "Nothing to chart", th->ink,
                           "This folder has no file bytes (it may contain only empty folders).",
                           "Backspace returns to the parent folder.", NULL);
        }
        return;
    }
    const DuTree *t = &s->scan.tree;
    uint64_t ref_total = (s->cur_node >= 0 && s->cur_node < t->count) ? t->nodes[s->cur_node].size : 0;
    int hover = -1;
    if (ui->mouse_inside && !pui_modal_active(ui)) hover = du_treemap_hit(s, ui->mouse_x, ui->mouse_y);
    for (int i = 0; i < s->ntm; i++) {
        const DuTmBlock *b = &s->tm[i];
        float bx = b->x + 1.5f, by = b->y + 1.5f, bw = b->w - 3.0f, bh = b->h - 3.0f;
        if (bw <= 1.0f || bh <= 1.0f) continue;
        int node = b->node;
        int cat = CAT_OTHER;
        if (node >= 0 && node < t->count) {
            const DuNode *nd = &t->nodes[node];
            cat = nd->is_dir ? dominant_category(t, node) : category_of(nd);
        }
        uint32_t col = category_color(th, cat);
        int selected = (node >= 0 && node == s->sel_node);
        int hovered = (i == hover);
        float fill_a = selected ? 0.50f : (hovered ? 0.36f : 0.22f);
        if (th->dark) fill_a = fill_a * 0.9f + 0.08f;
        gfx_fill_round_rect(c, bx, by, bw, bh, 4.5f, col, fill_a);
        gfx_stroke_round_rect(c, bx + 0.5f, by + 0.5f, bw - 1.0f, bh - 1.0f, 4.0f,
                              selected ? 2.2f : 1.0f,
                              selected ? th->accent_bright : col,
                              selected ? 0.98f : (hovered ? 0.9f : 0.58f));
        if (bw < 38.0f || bh < 20.0f) continue;
        char name[160];
        if (node >= 0 && node < t->count) {
            const char *nm = t->nodes[node].name;
            snprintf(name, sizeof(name), "%s", nm && nm[0] ? nm : "/");
        } else {
            snprintf(name, sizeof(name), "other (%d)", b->count);
        }
        float maxw = bw - 12.0f;
        if (maxw < 8.0f) maxw = 8.0f;
        if (bh >= 42.0f) {
            int npx = bw >= 90.0f ? 10 : 9;
            pui_draw_text_fit(c, FONT_SANS_BOLD, npx, bx + 6.0f, by + 17.0f, maxw,
                              th->ink, 0.97f, 0.0f, name, strlen(name));
            char sz[32], line[80];
            pc_format_size(b->size, sz, sizeof(sz));
            double pct = ref_total > 0 ? 100.0 * (double)b->size / (double)ref_total : 0.0;
            snprintf(line, sizeof(line), "%s \xC2\xB7 %.1f%%", sz, pct);
            pui_draw_text_fit(c, FONT_SANS, 9, bx + 6.0f, by + 31.0f, maxw,
                              th->ink_soft, 0.9f, 0.0f, line, strlen(line));
        } else {
            int npx = bw >= 64.0f ? 9 : 8;
            float mid = by + bh * 0.5f;
            pui_draw_text_fit(c, FONT_SANS_BOLD, npx, bx + 5.0f,
                              pui_centered_baseline(FONT_SANS_BOLD, npx, mid), maxw,
                              th->ink, 0.95f, 0.0f, name, strlen(name));
        }
    }
    if (hover >= 0 && hover < s->ntm) {
        const DuTmBlock *b = &s->tm[hover];
        char name[160], l1[80], l2[120];
        block_info(s, b->node, b->count, b->size, ref_total, name, sizeof(name),
                   l1, sizeof(l1), l2, sizeof(l2));
        int cat = CAT_OTHER;
        if (b->node >= 0 && b->node < t->count) {
            const DuNode *nd = &t->nodes[b->node];
            cat = nd->is_dir ? dominant_category(t, b->node) : category_of(nd);
        }
        draw_tooltip(c, th, s->L.card, (float)ui->mouse_x, (float)ui->mouse_y,
                     (float)ui->mouse_x, (float)ui->mouse_y, name, category_color(th, cat), l1, l2);
    }
}

/* ------------------------------------------------------------------ */
/* Sunburst                                                            */
/* ------------------------------------------------------------------ */

static void blend_px(Canvas *c, int x, int y, uint32_t color, float cov)
{
    if (cov <= 0.0f) return;
    if (cov > 1.0f) cov = 1.0f;
    if (x < c->clip_x0 || x >= c->clip_x1 || y < c->clip_y0 || y >= c->clip_y1) return;
    uint8_t *p = c->px + ((size_t)y * (size_t)c->w + (size_t)x) * 4u;
    float inv = 1.0f - cov;
    float sr = (float)((color >> 16) & 255);
    float sg = (float)((color >> 8) & 255);
    float sb = (float)(color & 255);
    p[0] = (uint8_t)(sr * cov + (float)p[0] * inv + 0.5f);
    p[1] = (uint8_t)(sg * cov + (float)p[1] * inv + 0.5f);
    p[2] = (uint8_t)(sb * cov + (float)p[2] * inv + 0.5f);
    p[3] = 255;
}

static float norm_ang(float a)
{
    if (a < 0.0f) a += DU_TWO_PI;
    if (a >= DU_TWO_PI) a -= DU_TWO_PI;
    return a;
}

static int arc_lookup(const DuArc *arcs, int n, float ang)
{
    int lo = 0, hi = n - 1, ans = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (arcs[mid].a0 <= ang) { ans = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    if (ans < 0) return -1;
    if (ang >= arcs[ans].a0 && ang <= arcs[ans].a1) return ans;
    return -1;
}

static void draw_radial_line(Canvas *c, float cx, float cy, float ang, float r0, float r1,
                             uint32_t color, float thick, float alpha)
{
    float x0 = cx + sinf(ang) * r0, y0 = cy - cosf(ang) * r0;
    float x1 = cx + sinf(ang) * r1, y1 = cy - cosf(ang) * r1;
    gfx_draw_line(c, x0, y0, x1, y1, thick, color, alpha);
}

static void draw_sunburst(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect vp = s->L.view_panel;
    if (s->nsun_inner <= 0) {
        if (s->scan.tree.total_files == 0) {
            center_message(c, th, vp, "No files here", th->ink,
                           "This folder tree contains no regular files.",
                           "Choose another folder or rescan (F5).", NULL);
        } else if (s->cur_node == 0) {
            center_message(c, th, vp, "Nothing to chart", th->ink,
                           "All files here are zero bytes.",
                           "Use the Largest view to see the file list.", NULL);
        } else {
            center_message(c, th, vp, "Nothing to chart", th->ink,
                           "This folder has no file bytes (it may contain only empty folders).",
                           "Backspace returns to the parent folder.", NULL);
        }
        return;
    }
    const DuTree *t = &s->scan.tree;
    uint64_t ref_total = (s->cur_node >= 0 && s->cur_node < t->count) ? t->nodes[s->cur_node].size : 0;
    int hover = -1;
    if (ui->mouse_inside && !pui_modal_active(ui)) hover = du_sunburst_hit(s, ui->mouse_x, ui->mouse_y);
    float cx = s->sun_cx, cy = s->sun_cy, r0 = s->sun_r0, r1 = s->sun_r1, r2 = s->sun_r2;
    float r_out_start = r1 + DU_SUN_RING_GAP;

    int x0 = (int)floorf(cx - r2 - 2.0f), x1 = (int)ceilf(cx + r2 + 2.0f);
    int y0 = (int)floorf(cy - r2 - 2.0f), y1 = (int)ceilf(cy + r2 + 2.0f);
    for (int py = y0; py < y1; py++) {
        float dy = (float)py + 0.5f - cy;
        for (int px = x0; px < x1; px++) {
            float dx = (float)px + 0.5f - cx;
            float r = sqrtf(dx * dx + dy * dy);
            if (r < r0 - 1.0f || r > r2 + 1.0f) continue;
            int outer = 0;
            float radcov = 0.0f;
            if (r >= r0 - 1.0f && r <= r1 + 1.0f) {
                float a = r - (r0 - 1.0f);
                float b = (r1 + 1.0f) - r;
                radcov = a < b ? a : b;
            } else if (r >= r_out_start - 1.0f && r <= r2 + 1.0f) {
                outer = 1;
                float a = r - (r_out_start - 1.0f);
                float b = (r2 + 1.0f) - r;
                radcov = a < b ? a : b;
            } else {
                continue;
            }
            if (radcov <= 0.0f) continue;
            if (radcov > 1.0f) radcov = 1.0f;
            float ang = norm_ang(atan2f(dx, -dy));
            int idx;
            const DuArc *arc;
            if (!outer) {
                idx = arc_lookup(s->sun_inner, s->nsun_inner, ang);
                if (idx < 0) continue;
                arc = &s->sun_inner[idx];
            } else {
                idx = arc_lookup(s->sun_outer, s->nsun_outer, ang);
                if (idx < 0) continue;
                arc = &s->sun_outer[idx];
            }
            float e1 = ang - arc->a0, e2 = arc->a1 - ang;
            float edge = (e1 < e2 ? e1 : e2) * r;
            if (edge <= 0.0f) continue;
            float angcov = edge > 1.0f ? 1.0f : edge;
            float cov = angcov * radcov;
            if (cov <= 0.0f) continue;
            int node = arc->node;
            int cat = (node >= 0 && node < t->count) ? category_of(&t->nodes[node]) : CAT_OTHER;
            uint32_t col = category_color(th, cat);
            int selected, hovered;
            if (!outer) {
                selected = (node >= 0 && node == s->sel_node);
                hovered = (idx == hover);
            } else {
                int ps = arc->parent_slot;
                int pnode = (ps >= 0 && ps < s->nsun_inner) ? s->sun_inner[ps].node : -1;
                selected = (pnode >= 0 && pnode == s->sel_node);
                hovered = (ps == hover);
            }
            float a = outer ? (selected ? 0.50f : (hovered ? 0.42f : 0.30f))
                            : (selected ? 0.80f : (hovered ? 0.64f : 0.48f));
            if (th->dark) a = a * 0.92f + 0.05f;
            blend_px(c, px, py, col, a * cov);
        }
    }

    /* center medallion */
    gfx_fill_circle(c, cx, cy, r0 - 2.5f, th->card, 0.90f);
    char cname[160];
    if (s->cur_node == 0) root_display_name(s, cname, sizeof(cname));
    else node_display_name(s, s->cur_node, cname, sizeof(cname));
    char csz[32];
    pc_format_size(ref_total, csz, sizeof(csz));
    float cw = r0 * 1.65f;
    PuiRect core = { cx - cw * 0.5f, cy - r0 * 0.55f, cw, r0 * 1.10f };
    centered_fit_text(c, FONT_SANS_BOLD, 12, core, cy - 9.0f, th->ink, 1.0f, 0.0f, cname);
    centered_fit_text(c, FONT_MONO, 10, core, cy + 10.0f, th->accent_bright, 0.95f, 0.0f, csz);

    /* selected/hover arc boundary strokes */
    int sel_slot = -1;
    for (int i = 0; i < s->nsun_inner; i++)
        if (s->sun_inner[i].node >= 0 && s->sun_inner[i].node == s->sel_node) { sel_slot = i; break; }
    if (hover >= 0 && hover < s->nsun_inner) {
        const DuArc *a = &s->sun_inner[hover];
        if (hover != sel_slot) {
            draw_radial_line(c, cx, cy, a->a0, r0, r1, th->card, 2.0f, 0.65f);
            draw_radial_line(c, cx, cy, a->a1, r0, r1, th->card, 2.0f, 0.65f);
        }
    }
    if (sel_slot >= 0) {
        const DuArc *a = &s->sun_inner[sel_slot];
        draw_radial_line(c, cx, cy, a->a0, r0, r2, th->accent_bright, 2.0f, 0.95f);
        draw_radial_line(c, cx, cy, a->a1, r0, r2, th->accent_bright, 2.0f, 0.95f);
    }

    /* labels on larger inner arcs */
    float rmid = (r0 + r1) * 0.5f;
    int labels = 0;
    for (int i = 0; i < s->nsun_inner && labels < 24; i++) {
        const DuArc *a = &s->sun_inner[i];
        float span = a->a1 - a->a0;
        if (span < 0.18f) continue;
        char name[80];
        if (a->node >= 0 && a->node < t->count) snprintf(name, sizeof(name), "%s", t->nodes[a->node].name);
        else snprintf(name, sizeof(name), "other");
        float tw = gfx_text_width(FONT_SANS_BOLD, 9, name, strlen(name), 0.0f);
        if (tw + 10.0f > span * rmid * 0.88f) continue;
        float mid = (a->a0 + a->a1) * 0.5f;
        float lx = cx + sinf(mid) * rmid - tw * 0.5f;
        float ly = cy - cosf(mid) * rmid;
        float base = pui_centered_baseline(FONT_SANS_BOLD, 9, ly);
        gfx_draw_text(c, FONT_SANS_BOLD, 9, lx, base, th->ink, 0.95f, name, strlen(name), 0.0f);
        labels++;
    }

    if (hover >= 0 && hover < s->nsun_inner) {
        const DuArc *a = &s->sun_inner[hover];
        char name[160], l1[80], l2[120];
        block_info(s, a->node, a->count, a->size, ref_total, name, sizeof(name),
                   l1, sizeof(l1), l2, sizeof(l2));
        int cat = (a->node >= 0 && a->node < t->count) ? category_of(&t->nodes[a->node]) : CAT_OTHER;
        draw_tooltip(c, th, s->L.card, (float)ui->mouse_x, (float)ui->mouse_y,
                     (float)ui->mouse_x, (float)ui->mouse_y, name, category_color(th, cat), l1, l2);
    }
}

/* ------------------------------------------------------------------ */
/* Largest files list                                                  */
/* ------------------------------------------------------------------ */

static void draw_largest(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect vp = s->L.view_panel;
    const DuTree *t = &s->scan.tree;
    if (t->nfiles <= 0) {
        center_message(c, th, vp, "No files here", th->ink,
                       "This folder tree contains no regular files.",
                       "Choose another folder or rescan (F5).", NULL);
        return;
    }
    char hdr[160], sz[32];
    pc_format_size(t->nodes[0].size, sz, sizeof(sz));
    snprintf(hdr, sizeof(hdr), "%d files \xC2\xB7 %s", t->total_files, sz);
    gfx_draw_text(c, FONT_SANS_BOLD, 11, vp.x + 16.0f, vp.y + 24.0f, th->ink, 1.0f,
                  "Largest files", 13, 0.01f);
    pui_draw_text_right(c, FONT_SANS_BOLD, 10, vp.x + vp.w - 16.0f, vp.y + 24.0f,
                        th->muted, 0.96f, 0.01f, hdr, strlen(hdr));
    gfx_fill_rect(c, vp.x + 10.0f, vp.y + 32.0f, vp.w - 20.0f, 1.0f, th->border, 0.55f);

    int rows = s->L.list_rows;
    int maxscroll = t->nfiles > rows ? t->nfiles - rows : 0;
    if (s->scroll > maxscroll) s->scroll = maxscroll;
    if (s->scroll < 0) s->scroll = 0;
    int show_sb = t->nfiles > rows;
    int hover_row = -1;
    if (ui->mouse_inside && !pui_modal_active(ui) &&
        (float)ui->mouse_x >= s->L.list_x && (float)ui->mouse_x < s->L.list_x + s->L.list_w &&
        (float)ui->mouse_y >= s->L.list_y && (float)ui->mouse_y < s->L.list_y + s->L.list_h) {
        hover_row = (int)(((float)ui->mouse_y - s->L.list_y) / DU_LIST_ROW_H);
        if (hover_row < 0 || hover_row >= rows) hover_row = -1;
    }
    for (int j = 0; j < rows; j++) {
        int fi = s->scroll + j;
        if (fi >= t->nfiles) break;
        int node = t->files[fi];
        const DuNode *n = &t->nodes[node];
        int selected = (node == s->sel_node);
        int hovered = (j == hover_row);
        float x = s->L.list_x, y = s->L.list_y + (float)j * DU_LIST_ROW_H;
        float w = s->L.list_w - (show_sb ? 6.0f : 0.0f);
        float h = DU_LIST_ROW_H - 3.0f;
        if (selected) gfx_fill_round_rect(c, x, y, w, h, 7.0f, th->accent_soft, 1.0f);
        else if (hovered) gfx_fill_round_rect(c, x, y, w, h, 7.0f, th->button_hover, 0.55f);
        if (selected) gfx_fill_round_rect(c, x + 4.0f, y + 7.0f, 3.0f, h - 14.0f, 1.5f, th->accent, 0.95f);
        int cat = category_of(n);
        uint32_t col = category_color(th, cat);
        gfx_fill_round_rect(c, x + 13.0f, y + 11.0f, 10.0f, 10.0f, 2.5f, col, selected ? 1.0f : 0.9f);
        char szbuf[32];
        pc_format_size(n->size, szbuf, sizeof(szbuf));
        float mid = y + h * 0.5f;
        float base = pui_centered_baseline(FONT_MONO, 10, mid);
        pui_draw_text_right(c, FONT_MONO, 10, x + 122.0f, base,
                            selected ? th->ink : th->ink_soft, 0.97f, 0.0f, szbuf, strlen(szbuf));
        char pct[32];
        double p = t->nodes[0].size > 0 ? 100.0 * (double)n->size / (double)t->nodes[0].size : 0.0;
        snprintf(pct, sizeof(pct), "%.1f%%", p);
        float ptw = gfx_text_width(FONT_MONO, 9, pct, strlen(pct), 0.0f);
        pui_draw_text_right(c, FONT_MONO, 9, x + w - 14.0f, pui_centered_baseline(FONT_MONO, 9, mid),
                            th->muted, 0.95f, 0.0f, pct, strlen(pct));
        float pathx = x + 136.0f;
        float pathw = (x + w - 14.0f - ptw - 10.0f) - pathx;
        if (pathw < 20.0f) pathw = 20.0f;
        pui_draw_text_tail(c, FONT_SANS, 11, pathx, pui_centered_baseline(FONT_SANS, 11, mid),
                           pathw, selected ? th->ink : th->ink_soft, 1.0f, n->rel);
    }
    if (show_sb) {
        float track_x = vp.x + vp.w - 10.0f;
        float track_y = s->L.list_y + 2.0f;
        float track_h = s->L.list_h - 4.0f;
        float thumb_h = track_h * (float)rows / (float)t->nfiles;
        if (thumb_h < 20.0f) thumb_h = 20.0f;
        float frac = maxscroll > 0 ? (float)s->scroll / (float)maxscroll : 0.0f;
        float thumb_y = track_y + (track_h - thumb_h) * frac;
        gfx_fill_round_rect(c, track_x, track_y, 3.0f, track_h, 1.5f, th->border, 0.35f);
        gfx_fill_round_rect(c, track_x, thumb_y, 3.0f, thumb_h, 1.5f, th->accent, 0.75f);
    }
}

/* ------------------------------------------------------------------ */
/* Inspector                                                           */
/* ------------------------------------------------------------------ */

static float section(App *s, Canvas *c, const Theme *th, float x, float y, float maxw, const char *label)
{
    (void)s; (void)maxw;
    gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, th->muted, 1.0f, label, strlen(label), 0.14f);
    return y + 16.0f;
}

static void draw_inspector(App *s, PuiApp *ui)
{
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    PuiRect p = s->L.insp_panel;
    panel_base(c, th, p);
    float x = p.x + 14.0f;
    float maxw = p.w - 28.0f;
    float right = p.x + p.w - 14.0f;
    float y = p.y + 22.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 12, x, y, th->ink, 1.0f, "Inspector", 9, 0.01f);
    y += 10.0f;
    gfx_fill_rect(c, p.x + 10.0f, y, p.w - 20.0f, 1.0f, th->border, 0.65f);
    y += 16.0f;

    char sz[32];
    int scanning = !s->scan.done && !s->scan.failed;
    if (scanning) {
        y = section(s, c, th, x, y, maxw, "SCANNING");
        pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.95f, s->root);
        y += 16.0f;
        char line[200];
        snprintf(line, sizeof(line), "%d files \xC2\xB7 %d folders so far",
                 s->scan.live_files, s->scan.live_dirs);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
        snprintf(line, sizeof(line), "%d entries examined", s->scan.entries_seen);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
        if (s->scan.symlinks_skipped || s->scan.other_skipped || s->scan.errors) {
            snprintf(line, sizeof(line), "Skipped: %d links \xC2\xB7 %d other \xC2\xB7 %d errors",
                     s->scan.symlinks_skipped, s->scan.other_skipped, s->scan.errors);
            pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
            y += 15.0f;
        }
        y += 4.0f;
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                          "The window stays responsive; details appear when the scan finishes.",
                          strlen("The window stays responsive; details appear when the scan finishes."));
        return;
    }
    if (!s->tree_ready) {
        y = section(s, c, th, x, y, maxw, "SCAN");
        pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, pui_color_error(th), 1.0f, 0.0f,
                          s->scan.error[0] ? s->scan.error : "The scan could not be completed.",
                          strlen(s->scan.error[0] ? s->scan.error : "The scan could not be completed."));
        y += 16.0f;
        const char *retry = "Press F5 or Ctrl+R to try again, or choose another folder.";
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, retry, strlen(retry));
        return;
    }
    const DuTree *t = &s->scan.tree;
    int ref_node = (s->view == DU_VIEW_LARGEST) ? 0 : s->cur_node;
    uint64_t ref_total = (ref_node >= 0 && ref_node < t->count) ? t->nodes[ref_node].size : 0;

    y = section(s, c, th, x, y, maxw, "SELECTED");
    if (s->sel_node > 0 && s->sel_node < t->count) {
        const DuNode *n = &t->nodes[s->sel_node];
        int cat = category_of(n);
        pui_draw_text_tail(c, FONT_SANS_BOLD, 11, x, y, maxw, th->ink, 1.0f,
                           n->name && n->name[0] ? n->name : "/");
        y += 16.0f;
        char full[DU_PATH_MAX * 2];
        if (du_path_for_node(t, s->sel_node, full, sizeof(full)) != 0) snprintf(full, sizeof(full), "%s", n->rel);
        pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.95f, full);
        y += 15.0f;
        char line[260];
        snprintf(line, sizeof(line), "%s \xC2\xB7 %s", category_name(cat), n->is_dir ? "folder" : "file");
        pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->ink_soft, 0.96f, 0.0f, line, strlen(line));
        y += 16.0f;
        pc_format_size(n->size, sz, sizeof(sz));
        snprintf(line, sizeof(line), "Size: %s (%llu bytes)", sz, (unsigned long long)n->size);
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
        double pct = ref_total > 0 ? 100.0 * (double)n->size / (double)ref_total : 0.0;
        snprintf(line, sizeof(line), "Share: %.2f%% of %s", pct,
                 s->view == DU_VIEW_LARGEST ? "root" : "this folder");
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
        if (n->is_dir) {
            snprintf(line, sizeof(line), "Contains: %d files \xC2\xB7 %d folders",
                     (int)n->file_count, (int)(n->dir_count > 0 ? n->dir_count - 1 : 0));
            pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink, 0.95f, 0.0f, line, strlen(line));
            y += 15.0f;
        }
        if (n->mtime > 0) {
            char tb[48];
            pc_format_time(n->mtime, tb, sizeof(tb));
            snprintf(line, sizeof(line), "Modified: %s", tb);
        } else {
            snprintf(line, sizeof(line), "Modified: --");
        }
        pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
        float frac = ref_total > 0 ? (float)((double)n->size / (double)ref_total) : 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        gfx_fill_round_rect(c, x, y, maxw, 6.0f, 3.0f, th->border, 0.6f);
        if (frac > 0.0f) {
            float fw = maxw * frac;
            if (fw < 2.0f) fw = 2.0f;
            gfx_fill_round_rect(c, x, y, fw, 6.0f, 3.0f, category_color(th, cat), 0.95f);
        }
        y += 16.0f;
        const char *hint;
        if (s->view == DU_VIEW_LARGEST) hint = "Enter or double-click reveals its folder in Treemap";
        else if (n->is_dir) hint = "Enter or double-click opens this folder";
        else hint = "Del removes it \xC2\xB7 use 3 (Largest) to locate it";
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.96f, 0.0f, hint, strlen(hint));
        y += 18.0f;
    } else {
        pui_draw_text_fit(c, FONT_SANS, 10, x, y, maxw, th->ink_soft, 0.96f, 0.0f,
                          "Nothing selected", 16);
        y += 15.0f;
        const char *noselect = "Click a block, arc or list row; Up/Down moves selection.";
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.96f, 0.0f, noselect, strlen(noselect));
        y += 19.0f;
    }

    y += 4.0f;
    y = section(s, c, th, x, y, maxw, s->view == DU_VIEW_LARGEST ? "ROOT" : "FOLDER");
    char fname[160];
    int fnode = s->cur_node;
    if (fnode < 0 || fnode >= t->count) fnode = 0;
    if (fnode == 0) root_display_name(s, fname, sizeof(fname));
    else node_display_name(s, fnode, fname, sizeof(fname));
    pui_draw_text_tail(c, FONT_SANS_BOLD, 11, x, y, maxw, th->ink, 1.0f, fname);
    y += 16.0f;
    char fpath[DU_PATH_MAX * 2];
    if (du_path_for_node(t, fnode, fpath, sizeof(fpath)) != 0) snprintf(fpath, sizeof(fpath), "%s", s->root);
    pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.95f, fpath);
    y += 15.0f;
    pc_format_size(t->nodes[fnode].size, sz, sizeof(sz));
    char line[260];
    snprintf(line, sizeof(line), "%s \xC2\xB7 %d files \xC2\xB7 %d folders", sz,
             (int)t->nodes[fnode].file_count,
             (int)(t->nodes[fnode].dir_count > 0 ? t->nodes[fnode].dir_count - 1 : 0));
    pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.95f, 0.0f, line, strlen(line));
    y += 19.0f;

    y = section(s, c, th, x, y, maxw, "SCAN");
    pui_draw_text_tail(c, FONT_MONO, 9, x, y, maxw, th->muted, 0.95f, s->root);
    y += 15.0f;
    pc_format_size(t->nodes[0].size, sz, sizeof(sz));
    snprintf(line, sizeof(line), "%d files \xC2\xB7 %d folders \xC2\xB7 %s",
             t->total_files, t->total_dirs, sz);
    pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.95f, 0.0f, line, strlen(line));
    y += 15.0f;
    snprintf(line, sizeof(line), "Time: %.2f s", s->scan.elapsed_ms / 1000.0);
    pui_draw_text_fit(c, FONT_MONO, 9, x, y, maxw, th->ink_soft, 0.95f, 0.0f, line, strlen(line));
    y += 15.0f;
    if (s->scan.truncated) {
        const char *wmsg = "Partial: node/depth limit reached";
        gfx_draw_text(c, FONT_SANS_BOLD, 9, x, y, pui_color_warn(th), 0.98f, wmsg, strlen(wmsg), 0.0f);
        y += 15.0f;
    }
    if (s->scan.symlinks_skipped || s->scan.other_skipped || s->scan.errors) {
        snprintf(line, sizeof(line), "Skipped: %d links \xC2\xB7 %d other \xC2\xB7 %d errors",
                 s->scan.symlinks_skipped, s->scan.other_skipped, s->scan.errors);
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f, line, strlen(line));
        y += 15.0f;
    } else {
        pui_draw_text_fit(c, FONT_SANS, 9, x, y, maxw, th->muted, 0.95f, 0.0f,
                          "No skipped entries", 18);
        y += 15.0f;
    }
    y += 6.0f;
    /* legend if enough room */
    float need = 16.0f + 4.0f * 16.0f + 8.0f;
    if (y + need < p.y + p.h - 8.0f) {
        y = section(s, c, th, x, y, maxw, "COLORS");
        static const int order[8] = { CAT_FOLDER, CAT_CODE, CAT_DOCS, CAT_DATA,
                                      CAT_MEDIA, CAT_ARCHIVE, CAT_LOGS, CAT_OTHER };
        float colw = maxw * 0.5f;
        for (int i = 0; i < 8; i++) {
            int col = i % 2, row = i / 2;
            float lx = x + (float)col * colw;
            float ly = y + (float)row * 15.0f;
            uint32_t colr = category_color(th, order[i]);
            gfx_fill_round_rect(c, lx, ly - 8.0f, 8.0f, 8.0f, 2.0f, colr, 0.9f);
            gfx_draw_text(c, FONT_SANS, 9, lx + 13.0f, ly, th->ink_soft, 0.96f,
                          category_name(order[i]), strlen(category_name(order[i])), 0.0f);
        }
        (void)right;
    }
}

/* ------------------------------------------------------------------ */
/* Top-level drawing                                                   */
/* ------------------------------------------------------------------ */

void du_app_draw(App *s, PuiApp *ui)
{
    if (!s || !ui || !ui->canvas.px) return;
    du_app_layout(s, ui);
    Canvas *c = &ui->canvas;
    const Theme *th = ui->th;
    pui_draw_card(c, th, s->L.card.x, s->L.card.y, s->L.card.w, s->L.card.h, 16.0f, 1);
    draw_toolbar(s, ui);
    draw_path_row(s, ui);

    PuiRect vp = s->L.view_panel;
    panel_base(c, th, vp);
    int scanning = !s->scan.done && !s->scan.failed;
    if (scanning) {
        int nf = s->scan.live_files, nd = s->scan.live_dirs;
        char l1[200], l2[200], l3[200];
        if (pc_path_is_root(s->root)) snprintf(l1, sizeof(l1), "Scanning /");
        else snprintf(l1, sizeof(l1), "Scanning %.150s", s->root);
        snprintf(l2, sizeof(l2), "%d files \xC2\xB7 %d folders \xC2\xB7 %d entries so far",
                 nf, nd, s->scan.entries_seen);
        if (s->scan.symlinks_skipped || s->scan.other_skipped || s->scan.errors)
            snprintf(l3, sizeof(l3), "Skipped %d links \xC2\xB7 %d other \xC2\xB7 %d errors",
                     s->scan.symlinks_skipped, s->scan.other_skipped, s->scan.errors);
        else
            snprintf(l3, sizeof(l3), "The window stays responsive; chart and list appear when done.");
        center_message(c, th, vp, "Scanning folder\xE2\x80\xA6", th->ink, l1, l2, l3);
        /* animated indeterminate bar */
        float bw = 220.0f, bh = 4.0f;
        float bx = vp.x + (vp.w - bw) * 0.5f;
        float by = vp.y + vp.h * 0.5f + 96.0f;
        if (by + bh < vp.y + vp.h - 12.0f) {
            gfx_fill_round_rect(c, bx, by, bw, bh, 2.0f, th->border, 0.7f);
            float phase = (float)fmod(pc_now_ms() / 1600.0, 1.0);
            float thumb_w = 64.0f;
            float pos = phase * (bw - thumb_w);
            gfx_fill_round_rect(c, bx + pos, by, thumb_w, bh, 2.0f, th->accent, 0.9f);
        }
    } else if (!s->tree_ready) {
        center_message(c, th, vp, "Scan failed", pui_color_error(th),
                       s->scan.error[0] ? s->scan.error : "The folder could not be scanned.",
                       "Press F5 / Ctrl+R to try again, or Ctrl+O to choose another folder.", NULL);
    } else if (s->view == DU_VIEW_TREEMAP) {
        draw_treemap(s, ui);
    } else if (s->view == DU_VIEW_SUNBURST) {
        draw_sunburst(s, ui);
    } else {
        draw_largest(s, ui);
    }
    draw_inspector(s, ui);
}
