/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - dupretty: progressive disk-usage scan, treemap/sunburst/largest views, safe delete. */
#define _GNU_SOURCE
#include "app.h"
#include "du.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define DU_TWO_PI 6.28318530717958647692f
#define XK_BackSpace 0xFF08u
#define XK_Tab       0xFF09u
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
#define XK_KP_Enter  0xFF8Du
#define XK_Delete    0xFFFFu
#define XK_F5        0xFFC2u

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static void cb_tick(PuiApp *ui);
static int cb_close(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);
static void folder_pick_cb(PuiApp *ui, char **paths, int count);
static void delete_cb(PuiApp *ui, int yes);

static void du_start_scan(App *s, PuiApp *ui, const char *new_root,
                          const char *want_cur, const char *want_sel, const char *note);
static int scan_pump_one(App *s, PuiApp *ui, double budget_ms);
static void finalize_after_scan(App *s, PuiApp *ui);
static void du_request_delete(App *s, PuiApp *ui);
static void du_set_view(App *s, PuiApp *ui, int view);
static void du_enter_selected(App *s, PuiApp *ui);
static void du_go_up(App *s, PuiApp *ui);
static void du_open_folder_picker(App *s, PuiApp *ui);

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

void du_set_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[360];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void du_show_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title, msg ? msg : "Unknown error", "OK", 0, NULL);
}

static int is_scanning(const App *s)
{
    return !s->scan.done && !s->scan.failed;
}

static int node_valid(const App *s, int node)
{
    return s->tree_ready && node >= 0 && node < s->scan.tree.count;
}

static int resolve_path(const char *in, char *out, size_t cap, char *err, size_t errcap)
{
    if (!in) in = "";
    while (*in && isspace((unsigned char)*in)) in++;
    size_t inlen = strlen(in);
    while (inlen > 0 && isspace((unsigned char)in[inlen - 1])) inlen--;
    if (inlen == 0) { snprintf(err, errcap, "No folder path given"); return -1; }
    char tmp[DU_PATH_MAX * 2];
    if (inlen >= sizeof(tmp)) { snprintf(err, errcap, "Path is too long"); return -1; }
    memcpy(tmp, in, inlen);
    tmp[inlen] = '\0';
    char expanded[DU_PATH_MAX * 2];
    if (tmp[0] == '~' && (tmp[1] == '\0' || tmp[1] == '/' || tmp[1] == '\\')) {
        const char *rest = tmp + 1;
        while (*rest == '/' || *rest == '\\') rest++;
        if (*rest) {
            if (pc_path_join(expanded, sizeof(expanded), pc_home_dir(), rest) != 0) {
                snprintf(err, errcap, "Path is too long");
                return -1;
            }
        } else {
            snprintf(expanded, sizeof(expanded), "%s", pc_home_dir());
        }
    } else {
        snprintf(expanded, sizeof(expanded), "%s", tmp);
    }
    char abs[DU_PATH_MAX * 2];
    if (pc_path_abs(expanded, abs, sizeof(abs)) != 0) {
        snprintf(err, errcap, "Path is too long");
        return -1;
    }
    pc_path_slashes(abs);
    char real[DU_PATH_MAX * 2];
    if (realpath(abs, real)) {
        pc_path_slashes(real);
        size_t rl = strlen(real);
        if (rl >= cap) { snprintf(err, errcap, "Path is too long"); return -1; }
        memcpy(out, real, rl + 1u);
    } else {
        size_t al = strlen(abs);
        if (al >= cap) { snprintf(err, errcap, "Path is too long"); return -1; }
        memcpy(out, abs, al + 1u);
    }
    return 0;
}

void du_update_labels(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    const char *name = s->root[0] ? pc_basename(s->root) : "no folder";
    if (!name || !name[0] || (s->root[0] && pc_path_is_root(s->root))) name = "/";
    pui_set_chip(ui, "%s", name);
    pui_set_title(ui, "dupretty \xE2\x80\x94 %s", name);
}

void du_update_status_right(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    char buf[240];
    if (is_scanning(s)) {
        snprintf(buf, sizeof(buf), "scanning \xC2\xB7 %d files \xC2\xB7 %d folders",
                 s->scan.live_files, s->scan.live_dirs);
    } else if (!s->tree_ready) {
        snprintf(buf, sizeof(buf), "scan failed");
    } else {
        const DuTree *t = &s->scan.tree;
        char sz[32];
        pc_format_size(t->nodes[0].size, sz, sizeof(sz));
        snprintf(buf, sizeof(buf), "%d files \xC2\xB7 %d folders \xC2\xB7 %s%s",
                 t->total_files, t->total_dirs, sz, s->scan.truncated ? " \xC2\xB7 partial" : "");
    }
    pui_set_status_right(ui, "%s", buf);
}

/* ------------------------------------------------------------------ */
/* View geometry                                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    int node;
    int count;
    uint64_t size;
} VisItem;

static void sort_items_desc(VisItem *a, int n)
{
    for (int i = 1; i < n; i++) {
        VisItem key = a[i];
        int j = i - 1;
        while (j >= 0 && a[j].size < key.size) {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = key;
    }
}

static void collect_items(App *s, int dir_node, int max_slots, VisItem *items,
                          int *out_n, uint64_t *out_total)
{
    *out_n = 0;
    *out_total = 0;
    const DuTree *t = &s->scan.tree;
    if (!s->tree_ready || dir_node < 0 || dir_node >= t->count) return;
    if (max_slots < 1) return;
    int a = t->child_start[dir_node];
    int b = t->child_start[dir_node + 1];
    int posc = 0;
    for (int k = a; k < b; k++) {
        int ci = t->children[k];
        if (t->nodes[ci].size > 0) posc++;
    }
    int max_real = posc <= max_slots ? posc : (max_slots > 1 ? max_slots - 1 : 1);
    int n = 0, taken = 0, rest_count = 0;
    uint64_t total = 0, rest_size = 0;
    for (int k = a; k < b; k++) {
        int ci = t->children[k];
        uint64_t sz = t->nodes[ci].size;
        if (sz == 0) continue;
        if (taken < max_real) {
            items[n].node = ci;
            items[n].count = 1;
            items[n].size = sz;
            n++;
            taken++;
            total += sz;
        } else {
            rest_count++;
            rest_size += sz;
        }
    }
    if (rest_count > 0) {
        if (n < max_slots) {
            items[n].node = DU_OTHER_NODE;
            items[n].count = rest_count;
            items[n].size = rest_size;
            n++;
        } else {
            items[n - 1].size += rest_size;
            items[n - 1].count += rest_count;
        }
        total += rest_size;
    }
    sort_items_desc(items, n);
    *out_n = n;
    *out_total = total;
}

static float worst_ratio(float sum, float mx, float mn, float side)
{
    if (sum <= 0.0f || mn <= 0.0f || side <= 0.0f) return 1e30f;
    float s2 = side * side;
    float r1 = s2 * mx / (sum * sum);
    float r2 = (sum * sum) / (s2 * mn);
    return r1 > r2 ? r1 : r2;
}

static void build_treemap(App *s)
{
    s->ntm = 0;
    if (s->view != DU_VIEW_TREEMAP || !s->tree_ready) return;
    float x = s->L.view_inner.x, y = s->L.view_inner.y;
    float w = s->L.view_inner.w, h = s->L.view_inner.h;
    if (w < 20.0f || h < 20.0f) return;
    VisItem items[DU_TM_MAX + 1];
    int n = 0;
    uint64_t total = 0;
    collect_items(s, s->cur_node, DU_TM_MAX, items, &n, &total);
    if (n <= 0 || total == 0) return;
    for (int i = 0; i < n; i++) {
        s->tm[i].node = items[i].node;
        s->tm[i].count = items[i].count;
        s->tm[i].size = items[i].size;
        s->tm[i].x = s->tm[i].y = s->tm[i].w = s->tm[i].h = 0.0f;
    }
    float areas[DU_TM_MAX + 1];
    double scale = ((double)w * (double)h) / (double)total;
    for (int i = 0; i < n; i++) {
        double a = (double)items[i].size * scale;
        if (a < 0.01) a = 0.01;
        areas[i] = (float)a;
    }
    float rx = x, ry = y, rw = w, rh = h;
    int i = 0;
    while (i < n && rw > 0.05f && rh > 0.05f) {
        float side = rw < rh ? rw : rh;
        int end = i;
        float row_sum = 0.0f, row_max = 0.0f, row_min = 1e30f, best = 1e30f;
        for (int j = i; j < n; j++) {
            float a = areas[j];
            float ns = row_sum + a;
            float nmax = row_max > a ? row_max : a;
            float nmin = row_min < a ? row_min : a;
            float wr = worst_ratio(ns, nmax, nmin, side);
            if (j > i && wr > best) break;
            row_sum = ns;
            row_max = nmax;
            row_min = nmin;
            best = wr;
            end = j;
        }
        if (end < i) end = i;
        if (row_sum <= 0.0f) break;
        if (rw >= rh) {
            float thickness = row_sum / rh;
            if (thickness > rw) thickness = rw;
            if (thickness < 0.0f) thickness = 0.0f;
            float cy = ry;
            for (int k = i; k <= end; k++) {
                float kh;
                if (k == end) kh = (ry + rh) - cy;
                else kh = rh * (areas[k] / row_sum);
                s->tm[k].x = rx;
                s->tm[k].y = cy;
                s->tm[k].w = thickness;
                s->tm[k].h = kh;
                cy += kh;
            }
            rx += thickness;
            rw -= thickness;
        } else {
            float thickness = row_sum / rw;
            if (thickness > rh) thickness = rh;
            if (thickness < 0.0f) thickness = 0.0f;
            float cx = rx;
            for (int k = i; k <= end; k++) {
                float kw;
                if (k == end) kw = (rx + rw) - cx;
                else kw = rw * (areas[k] / row_sum);
                s->tm[k].x = cx;
                s->tm[k].y = ry;
                s->tm[k].w = kw;
                s->tm[k].h = thickness;
                cx += kw;
            }
            ry += thickness;
            rh -= thickness;
        }
        i = end + 1;
    }
    s->ntm = n;
}

static void build_sunburst(App *s)
{
    s->nsun_inner = 0;
    s->nsun_outer = 0;
    if (s->view != DU_VIEW_SUNBURST || !s->tree_ready) return;
    VisItem items[DU_SUN_MAX + 1];
    int n = 0;
    uint64_t total = 0;
    collect_items(s, s->cur_node, DU_SUN_MAX, items, &n, &total);
    if (n <= 0 || total == 0) return;
    float cursor = 0.0f;
    for (int i = 0; i < n; i++) {
        float span = DU_TWO_PI * (float)((double)items[i].size / (double)total);
        float gap = span > 0.06f ? 0.008f : span * 0.10f;
        DuArc *a = &s->sun_inner[s->nsun_inner];
        a->node = items[i].node;
        a->count = items[i].count;
        a->parent_slot = -1;
        a->size = items[i].size;
        a->a0 = cursor + gap * 0.5f;
        a->a1 = cursor + span - gap * 0.5f;
        if (a->a1 < a->a0) a->a1 = a->a0;
        s->nsun_inner++;
        cursor += span;
    }
    for (int slot = 0; slot < s->nsun_inner && s->nsun_outer < DU_SUN_OUTER_MAX; slot++) {
        DuArc *pa = &s->sun_inner[slot];
        if (pa->node < 0) continue;
        const DuNode *nd = &s->scan.tree.nodes[pa->node];
        if (!nd->is_dir) continue;
        VisItem sub[17];
        int sn = 0;
        uint64_t stotal = 0;
        collect_items(s, pa->node, 16, sub, &sn, &stotal);
        if (sn <= 0 || stotal == 0) continue;
        float span = pa->a1 - pa->a0;
        if (span <= 0.0f) continue;
        float oc = pa->a0;
        for (int j = 0; j < sn && s->nsun_outer < DU_SUN_OUTER_MAX; j++) {
            float sspan = span * (float)((double)sub[j].size / (double)stotal);
            float ogap = sspan > 0.03f ? 0.003f : sspan * 0.10f;
            DuArc *oa = &s->sun_outer[s->nsun_outer];
            oa->node = sub[j].node;
            oa->count = sub[j].count;
            oa->parent_slot = slot;
            oa->size = sub[j].size;
            oa->a0 = oc + ogap * 0.5f;
            oa->a1 = oc + sspan - ogap * 0.5f;
            if (oa->a1 < oa->a0) oa->a1 = oa->a0;
            s->nsun_outer++;
            oc += sspan;
        }
    }
}

static float measure_btn(const char *label, int px, float pad, float minw)
{
    float w = gfx_text_width(FONT_SANS_BOLD, px, label, strlen(label), 0.05f) + pad * 2.0f;
    return w < minw ? minw : w;
}

static float place_btn(PuiRect *r, float x, float y, float h, const char *label, int px,
                       float pad, float minw, float gap)
{
    float w = measure_btn(label, px, pad, minw);
    r->x = x; r->y = y; r->w = w; r->h = h;
    return x + w + gap;
}

void du_app_layout(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    s->L.card = (PuiRect){ cx, cy, cw, ch };

    float ty = cy + 10.0f, th = 28.0f;
    float x = cx + 12.0f;
    x = place_btn(&s->L.r_tm, x, ty, th, "Treemap", 11, 8.0f, 58.0f, 5.0f);
    x = place_btn(&s->L.r_sun, x, ty, th, "Sunburst", 11, 8.0f, 62.0f, 5.0f);
    x = place_btn(&s->L.r_largest, x, ty, th, "Largest", 11, 8.0f, 56.0f, 8.0f);
    x = place_btn(&s->L.r_up, x, ty, th, "Up", 11, 8.0f, 36.0f, 5.0f);
    x = place_btn(&s->L.r_delete, x, ty, th, "Delete", 11, 8.0f, 52.0f, 5.0f);
    (void)x;

    s->L.path_rect = (PuiRect){ cx + 12.0f, cy + 46.0f, cw - 24.0f, 32.0f };

    float top = cy + 88.0f;
    float bottom = cy + ch - 12.0f;
    float ph = bottom - top;
    if (ph < 90.0f) ph = 90.0f;
    float iw = cw >= 1100.0f ? 300.0f : 260.0f;
    float avail = cw - 34.0f;
    if (iw > avail * 0.40f) iw = avail * 0.40f;
    if (iw < 220.0f) iw = 220.0f;
    float vw = avail - iw;
    if (vw < 260.0f) {
        vw = 260.0f;
        iw = avail - vw;
        if (iw < 170.0f) iw = 170.0f;
    }
    s->L.view_panel = (PuiRect){ cx + 12.0f, top, vw, ph };
    s->L.insp_panel = (PuiRect){ cx + 12.0f + vw + 10.0f, top, iw, ph };
    s->L.view_inner = (PuiRect){ s->L.view_panel.x + 10.0f, s->L.view_panel.y + 10.0f,
                                 s->L.view_panel.w - 20.0f, s->L.view_panel.h - 20.0f };
    s->L.list_x = s->L.view_panel.x + 8.0f;
    s->L.list_y = s->L.view_panel.y + 42.0f;
    s->L.list_w = s->L.view_panel.w - 16.0f;
    s->L.list_h = s->L.view_panel.h - 42.0f - 8.0f;
    if (s->L.list_h < 30.0f) s->L.list_h = 30.0f;
    s->L.list_rows = (int)(s->L.list_h / DU_LIST_ROW_H);
    if (s->L.list_rows < 1) s->L.list_rows = 1;

    if (s->view == DU_VIEW_SUNBURST) {
        float rr = (s->L.view_inner.w < s->L.view_inner.h ? s->L.view_inner.w : s->L.view_inner.h) * 0.5f - 14.0f;
        if (rr < 50.0f) rr = 50.0f;
        s->sun_cx = s->L.view_inner.x + s->L.view_inner.w * 0.5f;
        s->sun_cy = s->L.view_inner.y + s->L.view_inner.h * 0.5f;
        s->sun_r0 = rr * 0.34f;
        s->sun_r1 = rr * 0.68f;
        s->sun_r2 = rr * 0.94f;
    }
    build_treemap(s);
    build_sunburst(s);
}

static float norm_angle(float a)
{
    if (a < 0.0f) a += DU_TWO_PI;
    if (a >= DU_TWO_PI) a -= DU_TWO_PI;
    return a;
}

static int find_arc_slot(const DuArc *arcs, int n, float angle)
{
    int lo = 0, hi = n - 1, ans = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (arcs[mid].a0 <= angle) { ans = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    if (ans < 0) return -1;
    if (angle >= arcs[ans].a0 && angle <= arcs[ans].a1) return ans;
    return -1;
}

int du_treemap_hit(App *s, int x, int y)
{
    if (!s || s->view != DU_VIEW_TREEMAP) return -1;
    for (int i = 0; i < s->ntm; i++) {
        const DuTmBlock *b = &s->tm[i];
        if ((float)x >= b->x && (float)x < b->x + b->w &&
            (float)y >= b->y && (float)y < b->y + b->h) return i;
    }
    return -1;
}

int du_sunburst_hit(App *s, int x, int y)
{
    if (!s || s->view != DU_VIEW_SUNBURST || s->nsun_inner <= 0) return -1;
    float dx = (float)x - s->sun_cx, dy = (float)y - s->sun_cy;
    float r = sqrtf(dx * dx + dy * dy);
    if (r < s->sun_r0 - 1.0f || r > s->sun_r2 + 1.0f) return -1;
    float ang = norm_angle(atan2f(dx, -dy));
    if (r <= s->sun_r1) {
        return find_arc_slot(s->sun_inner, s->nsun_inner, ang);
    }
    if (r >= s->sun_r1 + DU_SUN_RING_GAP - 1.0f) {
        int oi = find_arc_slot(s->sun_outer, s->nsun_outer, ang);
        if (oi >= 0) return s->sun_outer[oi].parent_slot;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Scan lifecycle                                                      */
/* ------------------------------------------------------------------ */

static void ensure_sel_visible(App *s)
{
    if (!s->tree_ready || s->view != DU_VIEW_LARGEST) return;
    const DuTree *t = &s->scan.tree;
    int pos = -1;
    for (int i = 0; i < t->nfiles; i++) if (t->files[i] == s->sel_node) { pos = i; break; }
    int rows = s->L.list_rows > 0 ? s->L.list_rows : 1;
    if (pos < 0) { s->scroll = 0; return; }
    if (pos < s->scroll) s->scroll = pos;
    if (pos >= s->scroll + rows) s->scroll = pos - rows + 1;
    int max = t->nfiles > rows ? t->nfiles - rows : 0;
    if (s->scroll < 0) s->scroll = 0;
    if (s->scroll > max) s->scroll = max;
}

static int find_file_pos(const DuTree *t, int node)
{
    if (!t || node < 0) return -1;
    for (int i = 0; i < t->nfiles; i++) if (t->files[i] == node) return i;
    return -1;
}

static void finalize_after_scan(App *s, PuiApp *ui)
{
    DuTree *t = &s->scan.tree;
    s->cur_node = 0;
    s->sel_node = -1;
    if (t->count > 0) {
        if (s->cur_rel[0]) {
            int n = du_find_rel(t, s->cur_rel);
            if (n > 0 && t->nodes[n].is_dir) s->cur_node = n;
            else s->cur_rel[0] = '\0';
        }
        if (s->cur_node == 0) s->cur_rel[0] = '\0';
        else snprintf(s->cur_rel, sizeof(s->cur_rel), "%s", t->nodes[s->cur_node].rel);

        if (s->view == DU_VIEW_LARGEST) {
            if (s->sel_rel[0]) {
                int n = du_find_rel(t, s->sel_rel);
                if (n > 0 && !t->nodes[n].is_dir) s->sel_node = n;
            }
            if (s->sel_node < 0 && t->nfiles > 0) s->sel_node = t->files[0];
            if (s->sel_node >= 0) snprintf(s->sel_rel, sizeof(s->sel_rel), "%s", t->nodes[s->sel_node].rel);
            else s->sel_rel[0] = '\0';
            s->scroll = 0;
            du_app_layout(s, ui);
            ensure_sel_visible(s);
        } else {
            if (s->sel_rel[0]) {
                int n = du_find_rel(t, s->sel_rel);
                if (n > 0 && t->nodes[n].parent == s->cur_node) s->sel_node = n;
            }
            if (s->sel_node >= 0) snprintf(s->sel_rel, sizeof(s->sel_rel), "%s", t->nodes[s->sel_node].rel);
            else s->sel_rel[0] = '\0';
        }
    }
    du_app_layout(s, ui);
    du_update_labels(s, ui);
    du_update_status_right(s, ui);
    if (s->note[0]) {
        du_set_status(ui, 5.0, "%s", s->note);
        s->note[0] = '\0';
    } else if (s->scan.truncated) {
        du_set_status(ui, 4.0, "Scan stopped at a limit: showing partial results");
    } else if (ui && s->view != DU_VIEW_TREEMAP) {
        du_set_status(ui, 2.0, "Scanned %d files and %d folders", t->total_files, t->total_dirs);
    } else if (ui) {
        du_set_status(ui, 3.0, "Scanned %d files and %d folders", t->total_files, t->total_dirs);
    }
    pui_mark_dirty(ui);
}

static void du_start_scan(App *s, PuiApp *ui, const char *new_root,
                          const char *want_cur, const char *want_sel, const char *note)
{
    char rootbuf[DU_PATH_MAX], curbuf[DU_PATH_MAX], selbuf[DU_PATH_MAX], notebuf[256];
    snprintf(rootbuf, sizeof(rootbuf), "%s", new_root ? new_root : "");
    snprintf(curbuf, sizeof(curbuf), "%s", want_cur ? want_cur : "");
    snprintf(selbuf, sizeof(selbuf), "%s", want_sel ? want_sel : "");
    snprintf(notebuf, sizeof(notebuf), "%s", note ? note : "");
    if (!rootbuf[0] || !pc_dir_exists(rootbuf)) {
        du_show_error(ui, "Cannot scan folder", "The folder no longer exists.");
        return;
    }
    du_scan_free(&s->scan);
    du_scan_init(&s->scan);
    s->tree_ready = 0;
    s->ntm = 0;
    s->nsun_inner = 0;
    s->nsun_outer = 0;
    snprintf(s->root, sizeof(s->root), "%s", rootbuf);
    snprintf(s->cur_rel, sizeof(s->cur_rel), "%s", curbuf);
    snprintf(s->sel_rel, sizeof(s->sel_rel), "%s", selbuf);
    snprintf(s->note, sizeof(s->note), "%s", notebuf);
    s->cur_node = 0;
    s->sel_node = -1;
    s->scroll = 0;
    s->del_node = -1;
    char err[256] = "";
    if (du_scan_start(&s->scan, s->root, err, sizeof(err)) != 0) {
        s->scan.done = 1;
        s->scan.failed = 1;
        snprintf(s->scan.error, sizeof(s->scan.error), "%s", err[0] ? err : "Cannot read folder");
        du_update_labels(s, ui);
        du_update_status_right(s, ui);
        du_show_error(ui, "Cannot scan folder", s->scan.error);
        pui_mark_dirty(ui);
        return;
    }
    du_app_layout(s, ui);
    du_update_labels(s, ui);
    du_update_status_right(s, ui);
    du_set_status(ui, 3.0, "Scanning %s\xE2\x80\xA6", s->root);
    pui_mark_dirty(ui);
}

static int scan_pump_one(App *s, PuiApp *ui, double budget_ms)
{
    if (s->scan.done) {
        if (s->scan.failed) return -1;
        if (!s->tree_ready) {
            if (du_scan_finish(&s->scan) != 0) {
                s->scan.failed = 1;
                snprintf(s->scan.error, sizeof(s->scan.error), "Out of memory organizing the scan");
                if (ui) du_show_error(ui, "Scan failed", s->scan.error);
                du_update_status_right(s, ui);
                if (ui) pui_mark_dirty(ui);
                return -1;
            }
            s->tree_ready = 1;
            finalize_after_scan(s, ui);
        }
        return 1;
    }
    int r = du_scan_step(&s->scan, budget_ms);
    if (r < 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "%s", s->scan.error[0] ? s->scan.error : "Scan failed");
        s->scan.done = 1;
        s->scan.failed = 1;
        s->tree_ready = 0;
        s->ntm = 0;
        s->nsun_inner = 0;
        s->nsun_outer = 0;
        if (ui) du_show_error(ui, "Scan failed", msg);
        du_update_status_right(s, ui);
        if (ui) pui_mark_dirty(ui);
        return -1;
    }
    if (r == 1) {
        if (du_scan_finish(&s->scan) != 0) {
            s->scan.failed = 1;
            snprintf(s->scan.error, sizeof(s->scan.error), "Out of memory organizing the scan");
            if (ui) du_show_error(ui, "Scan failed", s->scan.error);
            du_update_status_right(s, ui);
            if (ui) pui_mark_dirty(ui);
            return -1;
        }
        s->tree_ready = 1;
        finalize_after_scan(s, ui);
        return 1;
    }
    if (ui) {
        du_update_status_right(s, ui);
        pui_mark_dirty(ui);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Actions                                                             */
/* ------------------------------------------------------------------ */

static void du_open_folder_picker(App *s, PuiApp *ui)
{
    pui_picker_open(ui, "Choose folder to scan", s->root[0] ? s->root : ".", PUI_PICK_DIR, "",
                    folder_pick_cb);
}

static void folder_pick_cb(PuiApp *ui, char **paths, int count)
{
    App *s = (App *)ui->user;
    if (count <= 0 || !paths || !paths[0]) return;
    char path[DU_PATH_MAX], err[256] = "";
    if (resolve_path(paths[0], path, sizeof(path), err, sizeof(err)) != 0) {
        du_show_error(ui, "Cannot use folder", err);
        return;
    }
    if (!pc_dir_exists(path)) {
        du_show_error(ui, "Cannot use folder", "That path is not a folder.");
        return;
    }
    du_start_scan(s, ui, path, "", "", NULL);
}

static void du_set_view(App *s, PuiApp *ui, int view)
{
    if (view < DU_VIEW_TREEMAP || view > DU_VIEW_LARGEST) return;
    if (s->view == view) return;
    s->view = view;
    if (s->tree_ready) {
        const DuTree *t = &s->scan.tree;
        if (view == DU_VIEW_LARGEST) {
            if (s->sel_node < 0 || s->sel_node >= t->count || t->nodes[s->sel_node].is_dir) {
                s->sel_node = t->nfiles > 0 ? t->files[0] : -1;
            }
            if (s->sel_node >= 0) snprintf(s->sel_rel, sizeof(s->sel_rel), "%s", t->nodes[s->sel_node].rel);
            else s->sel_rel[0] = '\0';
            s->scroll = 0;
            du_app_layout(s, ui);
            ensure_sel_visible(s);
        } else {
            if (!(s->sel_node > 0 && s->sel_node < t->count &&
                  t->nodes[s->sel_node].parent == s->cur_node)) {
                s->sel_node = -1;
                s->sel_rel[0] = '\0';
            }
            du_app_layout(s, ui);
        }
    }
    du_update_status_right(s, ui);
    static const char *names[] = { "Treemap", "Sunburst", "Largest files" };
    du_set_status(ui, 2.0, "%s view", names[view]);
    pui_mark_dirty(ui);
}

static void select_node(App *s, PuiApp *ui, int node)
{
    if (!node_valid(s, node)) return;
    s->sel_node = node;
    snprintf(s->sel_rel, sizeof(s->sel_rel), "%s", s->scan.tree.nodes[node].rel);
    ensure_sel_visible(s);
    pui_mark_dirty(ui);
}

static void du_enter_selected(App *s, PuiApp *ui)
{
    if (!s->tree_ready) return;
    const DuTree *t = &s->scan.tree;
    if (s->view == DU_VIEW_LARGEST) {
        if (!node_valid(s, s->sel_node) || t->nodes[s->sel_node].is_dir) {
            du_set_status(ui, 2.2, "Select a file first");
            return;
        }
        int parent = t->nodes[s->sel_node].parent;
        if (parent < 0) parent = 0;
        int keep = s->sel_node;
        s->cur_node = parent;
        snprintf(s->cur_rel, sizeof(s->cur_rel), "%s", t->nodes[parent].rel);
        s->view = DU_VIEW_TREEMAP;
        s->sel_node = keep;
        snprintf(s->sel_rel, sizeof(s->sel_rel), "%s", t->nodes[keep].rel);
        du_app_layout(s, ui);
        du_set_status(ui, 2.5, "Revealed %s in Treemap", t->nodes[keep].name);
        pui_mark_dirty(ui);
        return;
    }
    if (!node_valid(s, s->sel_node)) {
        du_set_status(ui, 2.0, "Select a folder first");
        return;
    }
    const DuNode *nd = &t->nodes[s->sel_node];
    if (!nd->is_dir) {
        du_set_status(ui, 2.0, "Selected file \xE2\x80\x94 Delete removes it; Enter in Largest reveals it");
        return;
    }
    s->cur_node = s->sel_node;
    snprintf(s->cur_rel, sizeof(s->cur_rel), "%s", nd->rel);
    s->sel_node = -1;
    s->sel_rel[0] = '\0';
    du_app_layout(s, ui);
    du_set_status(ui, 2.2, "Opened folder %s", nd->rel);
    pui_mark_dirty(ui);
}

static void du_go_up(App *s, PuiApp *ui)
{
    if (!s->tree_ready || s->view == DU_VIEW_LARGEST) return;
    const DuTree *t = &s->scan.tree;
    if (s->cur_node <= 0 || s->cur_node >= t->count) {
        du_set_status(ui, 1.8, "Already at the scan root");
        return;
    }
    int old = s->cur_node;
    int parent = t->nodes[old].parent;
    if (parent < 0) parent = 0;
    s->cur_node = parent;
    snprintf(s->cur_rel, sizeof(s->cur_rel), "%s", t->nodes[parent].rel);
    s->sel_node = old;
    snprintf(s->sel_rel, sizeof(s->sel_rel), "%s", t->nodes[old].rel);
    du_app_layout(s, ui);
    if (parent == 0) du_set_status(ui, 2.0, "Opened scan root");
    else du_set_status(ui, 2.0, "Opened folder %s", t->nodes[parent].rel);
    pui_mark_dirty(ui);
}

static void du_request_delete(App *s, PuiApp *ui)
{
    if (is_scanning(s)) { du_set_status(ui, 2.0, "Wait for the scan to finish"); return; }
    if (!s->tree_ready || !node_valid(s, s->sel_node) || s->sel_node <= 0) {
        du_set_status(ui, 2.2, "Select a file or folder to delete");
        return;
    }
    const DuTree *t = &s->scan.tree;
    const DuNode *nd = &t->nodes[s->sel_node];
    char szbuf[32];
    pc_format_size(nd->size, szbuf, sizeof(szbuf));
    char title[160];
    snprintf(title, sizeof(title), "Delete %s \"%.60s\"?", nd->is_dir ? "folder" : "file", nd->name);
    char msg[640];
    if (nd->is_dir)
        snprintf(msg, sizeof(msg),
                 "%.70s is %s. Everything inside is removed recursively; symlinks are not followed. This cannot be undone.",
                 nd->rel, szbuf);
    else
        snprintf(msg, sizeof(msg), "%.120s is %s. This cannot be undone.", nd->rel, szbuf);
    s->del_node = s->sel_node;
    pui_confirm_open(ui, title, msg, "Delete", 1, delete_cb);
}

static void delete_cb(PuiApp *ui, int yes)
{
    App *s = (App *)ui->user;
    if (!yes) return;
    int node = s->del_node;
    s->del_node = -1;
    if (!s->tree_ready || !node_valid(s, node) || node <= 0) return;
    const DuTree *t = &s->scan.tree;
    char rel[DU_PATH_MAX];
    snprintf(rel, sizeof(rel), "%s", t->nodes[node].rel);
    char err[256] = "";
    DuDeleteStats st;
    if (du_delete_rel(s->root, rel, &st, err, sizeof(err)) != 0) {
        du_show_error(ui, "Cannot delete", err);
        return;
    }
    char note[256];
    snprintf(note, sizeof(note), "Deleted %.160s (%d file%s, %d folder%s)",
             rel, st.files, st.files == 1 ? "" : "s", st.dirs, st.dirs == 1 ? "" : "s");
    char cur[DU_PATH_MAX];
    snprintf(cur, sizeof(cur), "%s", s->cur_rel);
    du_start_scan(s, ui, s->root, cur, "", note);
}

static void navigate_delta(App *s, PuiApp *ui, int delta)
{
    if (!s->tree_ready || is_scanning(s)) return;
    const DuTree *t = &s->scan.tree;
    if (s->view == DU_VIEW_LARGEST) {
        if (t->nfiles <= 0) return;
        int pos = find_file_pos(t, s->sel_node);
        if (pos < 0) pos = 0;
        pos += delta;
        if (pos < 0) pos = 0;
        if (pos >= t->nfiles) pos = t->nfiles - 1;
        select_node(s, ui, t->files[pos]);
        return;
    }
    int nodes[DU_TM_MAX + 1];
    int n = 0;
    if (s->view == DU_VIEW_TREEMAP) {
        for (int i = 0; i < s->ntm; i++)
            if (s->tm[i].node >= 0) nodes[n++] = s->tm[i].node;
    } else {
        for (int i = 0; i < s->nsun_inner; i++)
            if (s->sun_inner[i].node >= 0) nodes[n++] = s->sun_inner[i].node;
    }
    if (n <= 0) return;
    int pos = -1;
    for (int i = 0; i < n; i++) if (nodes[i] == s->sel_node) { pos = i; break; }
    if (pos < 0) pos = delta > 0 ? -1 : n;
    pos += delta;
    if (pos < 0) pos = 0;
    if (pos >= n) pos = n - 1;
    select_node(s, ui, nodes[pos]);
}

static void navigate_edge(App *s, PuiApp *ui, int last)
{
    if (!s->tree_ready || is_scanning(s)) return;
    const DuTree *t = &s->scan.tree;
    if (s->view == DU_VIEW_LARGEST) {
        if (t->nfiles <= 0) return;
        select_node(s, ui, last ? t->files[t->nfiles - 1] : t->files[0]);
        return;
    }
    int nodes[DU_TM_MAX + 1];
    int n = 0;
    if (s->view == DU_VIEW_TREEMAP) {
        for (int i = 0; i < s->ntm; i++)
            if (s->tm[i].node >= 0) nodes[n++] = s->tm[i].node;
    } else {
        for (int i = 0; i < s->nsun_inner; i++)
            if (s->sun_inner[i].node >= 0) nodes[n++] = s->sun_inner[i].node;
    }
    if (n <= 0) return;
    select_node(s, ui, nodes[last ? n - 1 : 0]);
}

/* ------------------------------------------------------------------ */
/* Input                                                               */
/* ------------------------------------------------------------------ */

static void cb_draw(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (s) du_app_draw(s, ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    App *s = (App *)ui->user;
    if (!s) return;
    du_app_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    int alt = (state & 8u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (keysym == XK_Return || keysym == XK_KP_Enter) return;
        switch (k) {
        case 'o': du_open_folder_picker(s, ui); break;
        case 'r': {
            char cur[DU_PATH_MAX], sel[DU_PATH_MAX];
            snprintf(cur, sizeof(cur), "%s", s->cur_rel);
            snprintf(sel, sizeof(sel), "%s", s->sel_rel);
            du_start_scan(s, ui, s->root, cur, sel, "Rescanned");
            break;
        }
        case 'q': pui_close(ui); break;
        default: break;
        }
        return;
    }
    if (keysym == XK_F5) {
        char cur[DU_PATH_MAX], sel[DU_PATH_MAX];
        snprintf(cur, sizeof(cur), "%s", s->cur_rel);
        snprintf(sel, sizeof(sel), "%s", s->sel_rel);
        du_start_scan(s, ui, s->root, cur, sel, "Rescanned");
        return;
    }
    if (keysym == XK_Escape) return;
    if (keysym == '1') { du_set_view(s, ui, DU_VIEW_TREEMAP); return; }
    if (keysym == '2') { du_set_view(s, ui, DU_VIEW_SUNBURST); return; }
    if (keysym == '3') { du_set_view(s, ui, DU_VIEW_LARGEST); return; }
    if (keysym == XK_Tab) {
        int v = s->view + 1;
        if (v > DU_VIEW_LARGEST) v = DU_VIEW_TREEMAP;
        du_set_view(s, ui, v);
        return;
    }
    if (is_scanning(s)) return;
    if (!s->tree_ready) return;

    if (keysym == XK_Left || keysym == XK_BackSpace || (alt && keysym == XK_Left)) {
        du_go_up(s, ui);
        return;
    }
    if (keysym == XK_Return || keysym == XK_KP_Enter) {
        du_enter_selected(s, ui);
        return;
    }
    if (keysym == XK_Delete) {
        du_request_delete(s, ui);
        return;
    }
    if (keysym == XK_Up) { navigate_delta(s, ui, -1); return; }
    if (keysym == XK_Down) { navigate_delta(s, ui, 1); return; }
    if (keysym == XK_Home) { navigate_edge(s, ui, 0); return; }
    if (keysym == XK_End) { navigate_edge(s, ui, 1); return; }
    if (keysym == XK_PageUp || keysym == XK_PageDown) {
        int step = s->view == DU_VIEW_LARGEST ? (s->L.list_rows > 1 ? s->L.list_rows - 1 : 1) : 5;
        navigate_delta(s, ui, keysym == XK_PageUp ? -step : step);
        return;
    }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    App *s = (App *)ui->user;
    if (!s || button != 1) return;
    du_app_layout(s, ui);
    PuiRect card = s->L.card;
    if ((float)x < card.x || (float)x >= card.x + card.w ||
        (float)y < card.y || (float)y >= card.y + card.h) return;

    struct { PuiRect r; int act; } tb[] = {
        { s->L.r_tm, 1 }, { s->L.r_sun, 2 }, { s->L.r_largest, 3 },
        { s->L.r_up, 4 }, { s->L.r_delete, 5 }
    };
    for (size_t i = 0; i < sizeof(tb) / sizeof(tb[0]); i++) {
        if ((float)x < tb[i].r.x || (float)x >= tb[i].r.x + tb[i].r.w ||
            (float)y < tb[i].r.y || (float)y >= tb[i].r.y + tb[i].r.h) continue;
        switch (tb[i].act) {
        case 1: du_set_view(s, ui, DU_VIEW_TREEMAP); break;
        case 2: du_set_view(s, ui, DU_VIEW_SUNBURST); break;
        case 3: du_set_view(s, ui, DU_VIEW_LARGEST); break;
        case 4: du_go_up(s, ui); break;
        case 5: du_request_delete(s, ui); break;
        default: break;
        }
        return;
    }
    if ((float)y >= card.y + 10.0f && (float)y < card.y + 40.0f) return;
    if (is_scanning(s) || !s->tree_ready) return;

    PuiRect vp = s->L.view_panel;
    if ((float)x < vp.x || (float)x >= vp.x + vp.w || (float)y < vp.y || (float)y >= vp.y + vp.h)
        return;

    if (s->view == DU_VIEW_LARGEST) {
        const DuTree *t = &s->scan.tree;
        if ((float)y >= s->L.list_y && (float)y < s->L.list_y + s->L.list_h) {
            int row = (int)(((float)y - s->L.list_y) / DU_LIST_ROW_H);
            int idx = s->scroll + row;
            if (row >= 0 && row < s->L.list_rows && idx >= 0 && idx < t->nfiles) {
                int node = t->files[idx];
                double now = pc_now_ms();
                int dbl = (s->last_click_node == node && now - s->last_click_ms < 450.0);
                s->last_click_ms = now;
                s->last_click_node = node;
                select_node(s, ui, node);
                if (dbl) du_enter_selected(s, ui);
            }
        }
        return;
    }
    if (s->view == DU_VIEW_TREEMAP) {
        int bi = du_treemap_hit(s, x, y);
        if (bi < 0) return;
        int node = s->tm[bi].node;
        if (node < 0) {
            du_set_status(ui, 2.2, "Grouped smaller items (%d)", s->tm[bi].count);
            return;
        }
        double now = pc_now_ms();
        int dbl = (s->last_click_node == node && now - s->last_click_ms < 450.0);
        s->last_click_ms = now;
        s->last_click_node = node;
        select_node(s, ui, node);
        if (dbl) du_enter_selected(s, ui);
        return;
    }
    if (s->view == DU_VIEW_SUNBURST) {
        int slot = du_sunburst_hit(s, x, y);
        if (slot < 0) return;
        int node = s->sun_inner[slot].node;
        if (node < 0) {
            du_set_status(ui, 2.2, "Grouped smaller items (%d)", s->sun_inner[slot].count);
            return;
        }
        double now = pc_now_ms();
        int dbl = (s->last_click_node == node && now - s->last_click_ms < 450.0);
        s->last_click_ms = now;
        s->last_click_node = node;
        select_node(s, ui, node);
        if (dbl) du_enter_selected(s, ui);
    }
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)ui; (void)x; (void)y; (void)button;
}

static void cb_move(PuiApp *ui, int x, int y)
{
    App *s = (App *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    pui_mark_dirty(ui);
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    App *s = (App *)ui->user;
    if (!s || s->view != DU_VIEW_LARGEST || !s->tree_ready) return;
    du_app_layout(s, ui);
    PuiRect vp = s->L.view_panel;
    if ((float)x < vp.x || (float)x >= vp.x + vp.w || (float)y < vp.y || (float)y >= vp.y + vp.h)
        return;
    const DuTree *t = &s->scan.tree;
    if (t->nfiles <= s->L.list_rows) return;
    s->scroll += delta > 0 ? -3 : 3;
    int max = t->nfiles - s->L.list_rows;
    if (s->scroll < 0) s->scroll = 0;
    if (s->scroll > max) s->scroll = max;
    pui_mark_dirty(ui);
}

static void cb_resize(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return;
    du_app_layout(s, ui);
    if (s->tree_ready) ensure_sel_visible(s);
    pui_mark_dirty(ui);
}

static void cb_tick(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return;
    if (!s->scan.done || (s->scan.done && !s->scan.failed && !s->tree_ready)) {
        scan_pump_one(s, ui, 12.0);
    }
}

static int cb_close(PuiApp *ui)
{
    (void)ui;
    return 0;
}

static void cb_button(PuiApp *ui, int id)
{
    App *s = (App *)ui->user;
    if (!s) return;
    if (id == DU_BTN_FOLDER) {
        du_open_folder_picker(s, ui);
    } else if (id == DU_BTN_RESCAN) {
        char cur[DU_PATH_MAX], sel[DU_PATH_MAX];
        snprintf(cur, sizeof(cur), "%s", s->cur_rel);
        snprintf(sel, sizeof(sel), "%s", s->sel_rel);
        du_start_scan(s, ui, s->root, cur, sel, "Rescanned");
    }
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

static void print_help(void)
{
    printf(
"dupretty - a small disk-usage explorer with treemap, sunburst, largest files and safe delete\n"
"\n"
"Usage:\n"
"  dupretty [options] [folder]\n"
"\n"
"Options:\n"
"  --view treemap|sunburst|largest  Starting view (default: treemap)\n"
"  --theme light|dark    Start theme (default: light)\n"
"  --width N             Window width (default: 1280, minimum 940)\n"
"  --height N            Window height (default: 840, minimum 620)\n"
"  --render OUT.png      Render offscreen to a PNG and exit\n"
"  --version             Print the version\n"
"  --help                Show this help\n"
"\n"
"Keys and mouse:\n"
"  1 / 2 / 3 or Tab      Treemap / Sunburst / Largest files view\n"
"  Up/Down, PgUp/PgDn, Home/End  Select blocks/arcs or move through the largest-file list\n"
"  Enter                 Open the selected folder (Treemap/Sunburst); reveal a file's folder in Treemap (Largest)\n"
"  Backspace or Up button  Go to the parent folder (Treemap/Sunburst)\n"
"  Double-click          Open a folder block/arc, or reveal a file from Largest files\n"
"  Delete or Delete button  Delete the selected file/folder after confirmation\n"
"  F5 / Ctrl+R or Rescan    Rescan the folder\n"
"  Ctrl+O or Folder      Choose another folder\n"
"  Ctrl+Q                Quit        F2 / Ctrl+T toggles the theme\n"
"\n"
"Notes: sizes are logical file sizes (st_size), not allocated blocks; hard links count\n"
"per path. Symlinks and non-regular entries are skipped; VCS-like folders are scanned.\n"
"Scanning is progressive and keeps the window responsive. Limits: %d nodes, depth %d,\n"
"visualizations group smaller children into \"other\". Deleting is recursive, refuses\n"
"the root and \"..\" paths, and never follows symlinks; it cannot be undone.\n",
           DU_MAX_NODES, DU_MAX_DEPTH);
}

int main(int argc, char **argv)
{
    const char *folder_arg = NULL;
    const char *view_arg = "treemap";
    const char *theme_arg = "light";
    const char *render_out = NULL;
    int width = 1280, height = 840;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("dupretty 1.0\n"); return 0; }
        const char **slot = NULL;
        if (!strcmp(a, "--view")) slot = &view_arg;
        else if (!strcmp(a, "--theme")) slot = &theme_arg;
        else if (!strcmp(a, "--render")) slot = &render_out;
        if (slot) {
            if (i + 1 >= argc) { fprintf(stderr, "dupretty: %s needs a value\n", a); return 2; }
            *slot = argv[++i];
            continue;
        }
        if (!strcmp(a, "--width") || !strcmp(a, "--height")) {
            if (i + 1 >= argc) { fprintf(stderr, "dupretty: %s needs a value\n", a); return 2; }
            long long v = 0;
            if (pc_parse_i64(argv[++i], &v) != 0) {
                fprintf(stderr, "dupretty: %s needs an integer\n", a);
                return 2;
            }
            if (!strcmp(a, "--width")) {
                if (v < 940 || v > 8192) { fprintf(stderr, "dupretty: --width must be 940..8192\n"); return 2; }
                width = (int)v;
            } else {
                if (v < 620 || v > 8192) { fprintf(stderr, "dupretty: --height must be 620..8192\n"); return 2; }
                height = (int)v;
            }
            continue;
        }
        if (a[0] == '-' && a[1]) {
            fprintf(stderr, "dupretty: unknown option %s (try --help)\n", a);
            return 2;
        }
        if (folder_arg) {
            fprintf(stderr, "dupretty: only one folder is supported\n");
            return 2;
        }
        folder_arg = a;
    }
    if (!folder_arg) folder_arg = ".";
    int view = DU_VIEW_TREEMAP;

    if (!strcmp(view_arg, "treemap")) view = DU_VIEW_TREEMAP;
    else if (!strcmp(view_arg, "sunburst")) view = DU_VIEW_SUNBURST;
    else if (!strcmp(view_arg, "largest")) view = DU_VIEW_LARGEST;
    else { fprintf(stderr, "dupretty: --view must be treemap, sunburst or largest\n"); return 2; }
    if (strcmp(theme_arg, "light") != 0 && strcmp(theme_arg, "dark") != 0) {
        fprintf(stderr, "dupretty: --theme must be light or dark\n");
        return 2;
    }
    char root[DU_PATH_MAX], err[256] = "";
    if (resolve_path(folder_arg, root, sizeof(root), err, sizeof(err)) != 0) {
        fprintf(stderr, "dupretty: %s\n", err);
        return 2;
    }
    if (!pc_dir_exists(root)) {
        fprintf(stderr, "dupretty: folder was not found: %s\n", folder_arg);
        return 1;
    }

    if (font_init(NULL) != 0) {
        fprintf(stderr, "dupretty: could not load fonts (looked in Ubuntu/DejaVu and Windows system font folders)\n");
        return 1;
    }
    App *s = (App *)calloc(1, sizeof(App));
    if (!s) { font_shutdown(); return 1; }
    s->view = view;
    s->dark = !strcmp(theme_arg, "dark");
    s->sel_node = -1;
    s->del_node = -1;
    s->last_click_node = -1;
    du_scan_init(&s->scan);
    snprintf(s->root, sizeof(s->root), "%s", root);

    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "dupretty";
    spec.brand_glyph = "du";
    spec.width = width;
    spec.height = height;
    spec.min_width = 940;
    spec.min_height = 620;
    spec.dark = s->dark;
    spec.tick_ms = 50;
    spec.user = s;
    spec.on_draw = cb_draw;
    spec.on_key = cb_key;
    spec.on_click = cb_click;
    spec.on_release = cb_release;
    spec.on_move = cb_move;
    spec.on_wheel = cb_wheel;
    spec.on_resize = cb_resize;
    spec.on_tick = cb_tick;
    spec.on_close = cb_close;
    spec.on_button = cb_button;

    PuiApp ui;
    if (pui_app_init(&ui, &spec) != 0) {
        fprintf(stderr, "dupretty: could not initialize UI\n");
        du_scan_free(&s->scan);
        free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, DU_BTN_FOLDER, "Folder", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, DU_BTN_RESCAN, "Rescan", "Ctrl+R", PUI_BTN_PRIMARY);

    du_update_labels(s, &ui);
    du_update_status_right(s, &ui);
    du_app_layout(s, &ui);
    du_start_scan(s, &ui, root, "", "", NULL);

    int rc = 0;
    if (render_out) {
        int r;
        int guard = 0;
        do {
            r = scan_pump_one(s, &ui, 30.0);
            if (guard++ > 1000000) break;
        } while (r == 0);
        if (r < 0) {
            fprintf(stderr, "dupretty: scan failed: %s\n", s->scan.error[0] ? s->scan.error : "unknown error");
            pui_app_shutdown(&ui);
            du_scan_free(&s->scan);
            free(s);
            font_shutdown();
            return 1;
        }
        du_update_labels(s, &ui);
        du_update_status_right(s, &ui);
        du_app_layout(s, &ui);
        pui_mark_dirty(&ui);
        rc = pui_render_png(&ui, render_out) == 0 ? 0 : 1;
    } else {
        rc = pui_run(&ui);
    }

    pui_app_shutdown(&ui);
    du_scan_free(&s->scan);
    free(s);
    font_shutdown();
    return rc;
}
