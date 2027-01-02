/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - jsonpretty: state, document loading, tree flatten/expand, source
 * lines, diff selection, query execution, copy, input callbacks and CLI. */
#define _GNU_SOURCE
#include "app.h"
#include "pc.h"
#include "x11.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define XK_BackSpace 0xFF08u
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
#define XK_Delete    0xFFFFu
#define XK_Tab       0xFF09u
#define XK_space     0x20u
#define XK_KP_Enter  0xFF8Du

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);
static void open_a_cb(PuiApp *ui, char **paths, int count);
static void open_b_cb(PuiApp *ui, char **paths, int count);
static int g_validate_utf8 = 0;

static void clear_b(JsonApp *s);
static void build_source(JsonApp *s);
static void clear_source(JsonApp *s);
static void tree_rebuild(JsonApp *s, JNode *target);
static void tree_sync_query(JsonApp *s);
static void tree_select_node(JsonApp *s, JNode *node);
static void update_query_from_row(JsonApp *s);
static void ensure_visible(JsonApp *s);
static void execute_query(JsonApp *s, PuiApp *ui);
static void do_copy(JsonApp *s, PuiApp *ui);
static void cycle_indent(JsonApp *s, PuiApp *ui);

void json_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void json_show_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title ? title : "Error", msg ? msg : "Unknown error", "OK", 0, NULL);
}

static size_t u8_prev(const char *s, size_t pos)
{
    if (!s || pos == 0) return 0;
    pos--;
    while (pos > 0 && ((unsigned char)s[pos] & 0xC0u) == 0x80u) pos--;
    return pos;
}

static size_t u8_next(const char *s, size_t len, size_t pos)
{
    if (!s || pos >= len) return len;
    int adv = 1;
    pc_utf8_decode(s + pos, len - pos, &adv);
    if (adv < 1) adv = 1;
    if (pos + (size_t)adv > len) return len;
    return pos + (size_t)adv;
}

static void resolve_path(const char *in, char *out, size_t cap)
{
    char tmp[JP_APP_PATH_MAX * 2];
    if (!in) in = "";
    if (in[0] == '~' && (in[1] == '/' || in[1] == '\\' || in[1] == '\0')) {
        const char *home = getenv("HOME");
        if (!home || !home[0]) home = getenv("USERPROFILE");
        if (home && home[0]) {
            const char *rest = in + 1;
            while (*rest == '/' || *rest == '\\') rest++;
            snprintf(tmp, sizeof(tmp), "%s/%s", home, rest);
        } else {
            snprintf(tmp, sizeof(tmp), "%s", in);
        }
    } else {
        snprintf(tmp, sizeof(tmp), "%s", in);
    }
    if (pc_path_abs(tmp, out, cap) != 0) snprintf(out, cap, "%.*s", (int)(cap - 1), tmp);
    pc_path_slashes(out);
}

static int read_file_all(const char *path, char **out, size_t *out_len,
                         char *err, size_t errcap)
{
    *out = NULL;
    *out_len = 0;
    struct stat st;
    if (stat(path, &st) != 0) {
        snprintf(err, errcap, "cannot read %.160s: %s", path, strerror(errno));
        return -1;
    }
    if (!S_ISREG(st.st_mode)) {
        snprintf(err, errcap, "%.180s is not a regular file", path);
        return -1;
    }
    if ((unsigned long long)st.st_size > JSON_MAX_FILE) {
        snprintf(err, errcap, "file is larger than %u MiB",
                 (unsigned)(JSON_MAX_FILE / (1024u * 1024u)));
        return -1;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        snprintf(err, errcap, "cannot open %.160s: %s", path, strerror(errno));
        return -1;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        snprintf(err, errcap, "cannot seek %.160s", path);
        return -1;
    }
    long sz = ftell(fp);
    if (sz < 0 || (unsigned long long)sz > JSON_MAX_FILE) {
        fclose(fp);
        snprintf(err, errcap, "cannot size %.160s", path);
        return -1;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        snprintf(err, errcap, "cannot seek %.160s", path);
        return -1;
    }
    size_t len = (size_t)sz;
    char *buf = (char *)malloc(len + 1u);
    if (!buf) {
        fclose(fp);
        snprintf(err, errcap, "out of memory");
        return -1;
    }
    size_t got = len ? fread(buf, 1, len, fp) : 0;
    int ferr = ferror(fp);
    fclose(fp);
    if (got != len || ferr) {
        free(buf);
        snprintf(err, errcap, "read error on %.160s", path);
        return -1;
    }
    buf[len] = 0;
    *out = buf;
    *out_len = len;
    return 0;
}

static int load_text_file(const char *path, char **buf, size_t *len,
                          char *err, size_t errcap)
{
    char full[JP_APP_PATH_MAX];
    resolve_path(path, full, sizeof(full));
    return read_file_all(full, buf, len, err, errcap);
}

/* ------------------------------------------------------------------ */
/* Source lines                                                        */
/* ------------------------------------------------------------------ */

static void clear_source(JsonApp *s)
{
    free(s->source);
    s->source = NULL;
    s->source_len = 0;
    free(s->line_off);
    free(s->line_len);
    s->line_off = NULL;
    s->line_len = NULL;
    s->nlines = 0;
    s->src_match_line = -1;
}

static void build_source(JsonApp *s)
{
    clear_source(s);
    if (!s->doca.root) return;
    PcBuf b;
    pc_buf_init(&b);
    json_format(s->doca.root, &b, s->indent);
    size_t len = 0;
    char *txt = pc_buf_take(&b, &len);
    if (!txt) {
        txt = (char *)malloc(1);
        if (txt) txt[0] = '\0';
        len = 0;
    }
    s->source = txt;
    s->source_len = len;
    if (len == 0) return;
    int cap = 0;
    size_t pos = 0;
    while (pos <= len) {
        size_t start = pos;
        const char *nl = (const char *)memchr(txt + pos, '\n', len - pos);
        size_t end = nl ? (size_t)(nl - txt) : len;
        if (s->nlines == cap) {
            int ncap = cap ? cap * 2 : 64;
            int *no = (int *)malloc(sizeof(int) * (size_t)ncap);
            int *nl2 = (int *)malloc(sizeof(int) * (size_t)ncap);
            if (!no || !nl2) {
                free(no);
                free(nl2);
                break;
            }
            if (s->nlines > 0) {
                memcpy(no, s->line_off, sizeof(int) * (size_t)s->nlines);
                memcpy(nl2, s->line_len, sizeof(int) * (size_t)s->nlines);
            }
            free(s->line_off);
            free(s->line_len);
            s->line_off = no;
            s->line_len = nl2;
            cap = ncap;
        }
        s->line_off[s->nlines] = (int)start;
        s->line_len[s->nlines] = (int)(end - start);
        s->nlines++;
        if (!nl) break;
        pos = end + 1;
    }
}

/* ------------------------------------------------------------------ */
/* Document loading                                                    */
/* ------------------------------------------------------------------ */

static void clear_b(JsonApp *s)
{
    json_doc_free(&s->docb);
    s->have_b = 0;
    s->pathb[0] = '\0';
    s->errb[0] = '\0';
    json_diff_free(&s->diffs);
    s->dsel = -1;
}

static void flatten_node(JsonApp *s, JNode *n, int depth)
{
    if (!n) return;
    if (s->nrows == s->rowcap) {
        int ncap = s->rowcap ? s->rowcap * 2 : 64;
        JRow *nr = (JRow *)realloc(s->rows, sizeof(JRow) * (size_t)ncap);
        if (!nr) return;
        s->rows = nr;
        s->rowcap = ncap;
    }
    s->rows[s->nrows].node = n;
    s->rows[s->nrows].depth = depth;
    s->nrows++;
    if (n->nkids > 0 && n->expanded) {
        for (int i = 0; i < n->nkids; i++) flatten_node(s, n->kids[i], depth + 1);
    }
}

static void tree_rebuild(JsonApp *s, JNode *target)
{
    JNode *want = target;
    if (!want && s->sel >= 0 && s->sel < s->nrows) want = s->rows[s->sel].node;
    s->nrows = 0;
    if (s->doca.root) flatten_node(s, s->doca.root, 0);
    int idx = -1;
    if (want) {
        for (int i = 0; i < s->nrows; i++)
            if (s->rows[i].node == want) { idx = i; break; }
        JNode *p = want->parent;
        while (idx < 0 && p) {
            for (int i = 0; i < s->nrows; i++)
                if (s->rows[i].node == p) { idx = i; break; }
            p = p->parent;
        }
    }
    if (idx < 0 && s->nrows > 0) idx = 0;
    s->sel = idx;
    if (s->scroll_row > s->nrows) s->scroll_row = 0;
}

static void update_query_from_row(JsonApp *s)
{
    if (s->query_focus) return;
    if (s->view != JP_VIEW_TREE) return;
    if (s->sel < 0 || s->sel >= s->nrows) return;
    PcBuf b;
    pc_buf_init(&b);
    json_path_of(s->rows[s->sel].node, &b);
    if (b.s) {
        size_t n = b.len < JP_QUERY_MAX ? b.len : JP_QUERY_MAX - 1;
        memcpy(s->query, b.s, n);
        s->query[n] = '\0';
        s->qcursor = n;
    }
    pc_buf_free(&b);
}

static void tree_sync_query(JsonApp *s)
{
    update_query_from_row(s);
}

static void tree_select_node(JsonApp *s, JNode *node)
{
    if (!node) return;
    for (JNode *p = node->parent; p; p = p->parent) p->expanded = 1;
    tree_rebuild(s, node);
}

static int load_a_path(JsonApp *s, const char *path, char *err, size_t errcap)
{
    char full[JP_APP_PATH_MAX];
    resolve_path(path, full, sizeof(full));
    char *buf = NULL;
    size_t len = 0;
    if (read_file_all(full, &buf, &len, err, errcap) != 0) return -1;
    JsonDoc nd;
    json_doc_init(&nd);
    if (json_parse(buf, len, &nd, err, errcap) != 0) {
        free(buf);
        return -1;
    }
    if (g_validate_utf8 && !json_validate_utf8(nd.root)) {
        json_doc_free(&nd);
        free(buf);
        snprintf(err, errcap, "invalid UTF-8 in JSON string or object key");
        return -1;
    }
    free(buf);
    json_doc_free(&s->doca);
    s->doca = nd;
    snprintf(s->patha, sizeof(s->patha), "%s", full);
    s->erra[0] = '\0';
    s->have_a = 1;
    clear_b(s);
    s->view = JP_VIEW_TREE;
    s->sel = 0;
    s->scroll_row = 0;
    s->query[0] = '\0';
    s->qcursor = 0;
    s->query_focus = 0;
    if (s->doca.root) s->doca.root->expanded = 1;
    build_source(s);
    tree_rebuild(s, s->doca.root);
    tree_sync_query(s);
    return 0;
}

static void set_a_error(JsonApp *s, const char *path, const char *err)
{
    char full[JP_APP_PATH_MAX];
    resolve_path(path, full, sizeof(full));
    json_doc_free(&s->doca);
    s->have_a = 0;
    snprintf(s->patha, sizeof(s->patha), "%s", full);
    snprintf(s->erra, sizeof(s->erra), "%.290s", err && err[0] ? err : "cannot read file");
    clear_b(s);
    s->view = JP_VIEW_TREE;
    s->sel = -1;
    s->scroll_row = 0;
    s->query[0] = '\0';
    s->qcursor = 0;
    s->query_focus = 0;
    build_source(s);
    tree_rebuild(s, NULL);
}

static int load_b_path(JsonApp *s, const char *path, char *err, size_t errcap)
{
    if (!s->doca.root) {
        snprintf(err, errcap, "open a JSON document first");
        return -1;
    }
    char full[JP_APP_PATH_MAX];
    resolve_path(path, full, sizeof(full));
    char *buf = NULL;
    size_t len = 0;
    if (read_file_all(full, &buf, &len, err, errcap) != 0) return -1;
    JsonDoc nd;
    json_doc_init(&nd);
    if (json_parse(buf, len, &nd, err, errcap) != 0) {
        free(buf);
        return -1;
    }
    if (g_validate_utf8 && !json_validate_utf8(nd.root)) {
        json_doc_free(&nd);
        free(buf);
        snprintf(err, errcap, "invalid UTF-8 in JSON string or object key");
        return -1;
    }
    free(buf);
    json_doc_free(&s->docb);
    s->docb = nd;
    snprintf(s->pathb, sizeof(s->pathb), "%s", full);
    s->errb[0] = '\0';
    s->have_b = 1;
    json_diff_free(&s->diffs);
    json_diff_build(s->doca.root, s->docb.root, JSON_DIFF_CAP, &s->diffs);
    s->view = JP_VIEW_DIFF;
    s->dsel = s->diffs.n > 0 ? 0 : -1;
    s->scroll_row = 0;
    s->query[0] = '\0';
    s->qcursor = 0;
    s->query_focus = 0;
    return 0;
}

static void set_b_error(JsonApp *s, const char *path, const char *err)
{
    char full[JP_APP_PATH_MAX];
    resolve_path(path, full, sizeof(full));
    clear_b(s);
    snprintf(s->pathb, sizeof(s->pathb), "%s", full);
    snprintf(s->errb, sizeof(s->errb), "%.290s", err && err[0] ? err : "cannot read file");
    s->view = JP_VIEW_DIFF;
    s->dsel = -1;
    s->scroll_row = 0;
    s->query[0] = '\0';
    s->qcursor = 0;
    s->query_focus = 0;
}

/* ------------------------------------------------------------------ */
/* Layout / selection / scrolling                                      */
/* ------------------------------------------------------------------ */

static int count_rows(const JsonApp *s)
{
    if (s->view == JP_VIEW_TREE) return s->nrows;
    if (s->view == JP_VIEW_SOURCE) return s->nlines;
    return s->have_b ? s->diffs.n : 0;
}

static float current_row_h(const JsonApp *s)
{
    if (s->view == JP_VIEW_SOURCE) return 18.0f;
    if (s->view == JP_VIEW_DIFF) return 26.0f;
    return 24.0f;
}

void json_app_layout(JsonApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    JsonLayout *L = &s->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    L->card = (PuiRect){ cx, cy, cw, ch };
    struct { PuiRect *r; float w; } tb[] = {
        { &L->r_tree, 64.0f }, { &L->r_source, 72.0f }, { &L->r_diff, 58.0f },
        { &L->r_indent, 96.0f }
    };
    float x = cx + 12.0f;
    for (size_t i = 0; i < sizeof(tb) / sizeof(tb[0]); i++) {
        *tb[i].r = (PuiRect){ x, cy + 10.0f, tb[i].w, 28.0f };
        x += tb[i].w + 5.0f;
    }
    L->r_clear_query = (PuiRect){ cx + cw - 12.0f - 54.0f, cy + 46.0f, 54.0f, 32.0f };
    float qw = L->r_clear_query.x - 8.0f - (cx + 12.0f);
    if (qw < 120.0f) qw = 120.0f;
    L->query_rect = (PuiRect){ cx + 12.0f, cy + 46.0f, qw, 32.0f };

    float top = cy + 88.0f;
    float bottom = cy + ch - 14.0f;
    float ph = bottom - top;
    if (ph < 140.0f) ph = 140.0f;
    float iw = cw >= 1120.0f ? 340.0f : 280.0f;
    float lw = cw - 24.0f - iw - 10.0f;
    if (lw < 360.0f) {
        lw = 360.0f;
        iw = cw - 24.0f - lw - 10.0f;
        if (iw < 200.0f) iw = 200.0f;
    }
    L->list_panel = (PuiRect){ cx + 12.0f, top, lw, ph };
    L->insp_panel = (PuiRect){ L->list_panel.x + lw + 10.0f, top, iw, ph };
    L->has_header = (s->view == JP_VIEW_DIFF && s->have_b && s->diffs.n > 0) ? 1 : 0;
    float body_x = L->list_panel.x + 8.0f;
    float body_w = L->list_panel.w - 24.0f;
    float body_y = L->list_panel.y + 10.0f;
    if (L->has_header) {
        L->header_rect = (PuiRect){ body_x, L->list_panel.y + 10.0f, body_w, 28.0f };
        body_y = L->header_rect.y + 28.0f + 4.0f;
    } else {
        L->header_rect = (PuiRect){ 0, 0, 0, 0 };
    }
    float body_h = L->list_panel.y + L->list_panel.h - 10.0f - body_y;
    if (body_h < 24.0f) body_h = 24.0f;
    L->list_body = (PuiRect){ body_x, body_y, body_w, body_h };
    L->vscroll_track = (PuiRect){ L->list_panel.x + L->list_panel.w - 14.0f, body_y, 8.0f, body_h };
    L->row_h = current_row_h(s);
    int vis = (int)(body_h / L->row_h);
    if (vis < 1) vis = 1;
    L->visible_rows = vis;
    int count = count_rows(s);
    int maxs = count > vis ? count - vis : 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (count > vis) {
        float th = L->vscroll_track.h * (float)vis / (float)count;
        if (th < 26.0f) th = 26.0f;
        if (th > L->vscroll_track.h) th = L->vscroll_track.h;
        float frac = maxs > 0 ? (float)s->scroll_row / (float)maxs : 0.0f;
        L->vscroll_thumb = (PuiRect){ L->vscroll_track.x,
                                      L->vscroll_track.y + (L->vscroll_track.h - th) * frac,
                                      6.0f, th };
    } else {
        L->vscroll_thumb = (PuiRect){ 0, 0, 0, 0 };
    }
    L->status_w = 86.0f;
    float path_x = body_x + L->status_w + 8.0f;
    float rest = body_x + body_w - path_x;
    L->path_w = rest > 220.0f ? (rest - 12.0f) * 0.48f : rest * 0.45f;
    if (L->path_w < 60.0f) L->path_w = 60.0f;
    L->change_off = (L->status_w + 16.0f) + L->path_w;
    L->change_w = body_w - L->change_off - 2.0f;
    if (L->change_w < 60.0f) L->change_w = 60.0f;
    L->h_status = (PuiRect){ body_x, L->header_rect.y, L->status_w, L->header_rect.h };
    L->h_path = (PuiRect){ path_x, L->header_rect.y, L->path_w, L->header_rect.h };
    L->h_change = (PuiRect){ body_x + L->change_off, L->header_rect.y, L->change_w, L->header_rect.h };
    if (s->view == JP_VIEW_TREE) {
        if (s->nrows <= 0) s->sel = -1;
        else if (s->sel < 0) s->sel = 0;
        else if (s->sel >= s->nrows) s->sel = s->nrows - 1;
    } else if (s->view == JP_VIEW_DIFF) {
        if (!s->have_b || s->diffs.n <= 0) s->dsel = -1;
        else if (s->dsel < 0) s->dsel = 0;
        else if (s->dsel >= s->diffs.n) s->dsel = s->diffs.n - 1;
    }
}

static void ensure_visible(JsonApp *s)
{
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    int count = count_rows(s);
    int *sel = NULL;
    if (s->view == JP_VIEW_TREE) sel = &s->sel;
    else if (s->view == JP_VIEW_DIFF) sel = &s->dsel;
    if (sel) {
        if (count <= 0) { *sel = -1; s->scroll_row = 0; return; }
        if (*sel < 0) *sel = 0;
        if (*sel >= count) *sel = count - 1;
        if (*sel < s->scroll_row) s->scroll_row = *sel;
        if (*sel >= s->scroll_row + vis) s->scroll_row = *sel - vis + 1;
    }
    int maxs = count > vis ? count - vis : 0;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
}

void json_app_update_labels(JsonApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    const char *ba = s->patha[0] ? pc_basename(s->patha) : "no file";
    if (!ba || !ba[0]) ba = s->patha[0] ? s->patha : "no file";
    pui_set_chip(ui, "%.120s", ba);
    if (s->view == JP_VIEW_DIFF && s->pathb[0]) {
        const char *bb = pc_basename(s->pathb);
        if (!bb || !bb[0]) bb = s->pathb;
        pui_set_title(ui, "jsonpretty \xE2\x80\x94 %.80s vs %.80s", ba, bb);
    } else {
        pui_set_title(ui, "jsonpretty \xE2\x80\x94 %.120s", ba);
    }
}

void json_app_update_status_right(JsonApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    if (!s->doca.root) {
        pui_set_status_right(ui, s->patha[0] ? "invalid JSON" : "no file");
        return;
    }
    char buf[200];
    int n = snprintf(buf, sizeof(buf), "%d nodes \xC2\xB7 depth %d", s->doca.node_count,
                     s->doca.max_depth);
    if (s->have_b && n > 0 && (size_t)n < sizeof(buf))
        snprintf(buf + n, sizeof(buf) - (size_t)n, " \xC2\xB7 %d diffs", s->diffs.n);
    pui_set_status_right(ui, "%s", buf);
}

/* ------------------------------------------------------------------ */
/* Actions                                                             */
/* ------------------------------------------------------------------ */

static int contains_ci(const char *hay, size_t hlen, const char *needle)
{
    size_t nl = strlen(needle);
    if (nl == 0) return 1;
    if (nl > hlen) return 0;
    for (size_t i = 0; i + nl <= hlen; i++) {
        size_t j = 0;
        while (j < nl && tolower((unsigned char)hay[i + j]) ==
                         tolower((unsigned char)needle[j])) j++;
        if (j == nl) return 1;
    }
    return 0;
}

static void cycle_indent(JsonApp *s, PuiApp *ui)
{
    if (s->indent == 2) s->indent = 4;
    else if (s->indent == 4) s->indent = -1;
    else s->indent = 2;
    json_app_layout(s, ui);
    build_source(s);
    ensure_visible(s);
    json_status(ui, 2.0, "Indent: %s", s->indent < 0 ? "Tab" : (s->indent == 4 ? "4 spaces" : "2 spaces"));
    pui_mark_dirty(ui);
}

static void do_copy(JsonApp *s, PuiApp *ui)
{
    if (s->view == JP_VIEW_TREE) {
        if (s->sel < 0 || s->sel >= s->nrows) {
            json_status(ui, 2.0, "No node selected");
            return;
        }
        PcBuf b;
        pc_buf_init(&b);
        json_format(s->rows[s->sel].node, &b, 0);
        if (x11_clipboard_set(b.s ? b.s : "", b.len) == 0)
            json_status(ui, 2.2, "Copied node as compact JSON");
        else
            json_status(ui, 2.4, "Clipboard unavailable");
        pc_buf_free(&b);
    } else if (s->view == JP_VIEW_SOURCE) {
        if (!s->source || s->source_len == 0) {
            json_status(ui, 2.0, "Nothing to copy");
            return;
        }
        if (x11_clipboard_set(s->source, s->source_len) == 0)
            json_status(ui, 2.2, "Copied formatted source");
        else
            json_status(ui, 2.4, "Clipboard unavailable");
    } else {
        if (!s->have_b || s->dsel < 0 || s->dsel >= s->diffs.n) {
            json_status(ui, 2.0, "No diff selected");
            return;
        }
        const char *p = s->diffs.v[s->dsel].path ? s->diffs.v[s->dsel].path : "";
        if (x11_clipboard_set(p, strlen(p)) == 0)
            json_status(ui, 2.2, "Copied diff path");
        else
            json_status(ui, 2.4, "Clipboard unavailable");
    }
}

static void do_copy_whole_document(JsonApp *s, PuiApp *ui)
{
    if (!s->doca.root) { json_status(ui, 2.0, "No document to copy"); return; }
    if (s->source && s->source_len > 0) {
        if (x11_clipboard_set(s->source, s->source_len) == 0)
            json_status(ui, 2.2, "Copied whole formatted document (%zu bytes)", s->source_len);
        else
            json_status(ui, 2.4, "Clipboard unavailable");
        return;
    }
    PcBuf b;
    pc_buf_init(&b);
    json_format(s->doca.root, &b, s->indent);
    if (b.len && x11_clipboard_set(b.s ? b.s : "", b.len) == 0)
        json_status(ui, 2.2, "Copied whole formatted document (%zu bytes)", b.len);
    else
        json_status(ui, 2.4, "Clipboard unavailable");
    pc_buf_free(&b);
}

static void execute_query(JsonApp *s, PuiApp *ui)
{
    s->query_focus = 0;
    if (s->view == JP_VIEW_TREE) {
        if (!s->doca.root) {
            json_status(ui, 2.2, "No JSON document");
            return;
        }
        char err[240] = "";
        JNode *n = json_resolve_path(s->doca.root, s->query, err, sizeof(err));
        if (!n) {
            json_status(ui, 4.0, "Path error: %.150s", err[0] ? err : "not found");
            return;
        }
        tree_select_node(s, n);
        tree_sync_query(s);
        json_app_layout(s, ui);
        ensure_visible(s);
        json_status(ui, 2.8, "Path found: %.150s", s->query[0] ? s->query : "$");
        pui_mark_dirty(ui);
    } else if (s->view == JP_VIEW_SOURCE) {
        s->src_match_line = -1;
        if (!s->source || s->nlines <= 0) {
            json_status(ui, 2.2, "No formatted source");
            return;
        }
        if (!s->query[0]) {
            json_status(ui, 2.2, "Enter text to search in the formatted source");
            return;
        }
        int found = -1;
        for (int i = 0; i < s->nlines; i++) {
            if (contains_ci(s->source + s->line_off[i], (size_t)s->line_len[i], s->query)) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            json_status(ui, 2.5, "No match in formatted source");
            pui_mark_dirty(ui);
            return;
        }
        s->src_match_line = found;
        int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
        s->scroll_row = found - vis / 2;
        if (s->scroll_row < 0) s->scroll_row = 0;
        int maxs = s->nlines > vis ? s->nlines - vis : 0;
        if (s->scroll_row > maxs) s->scroll_row = maxs;
        json_status(ui, 2.8, "Match at line %d", found + 1);
        pui_mark_dirty(ui);
    } else {
        if (!s->have_b || s->diffs.n <= 0) {
            json_status(ui, 2.4, s->have_b ? "No differences" : "Load a second file to compare");
            return;
        }
        if (!s->query[0]) {
            s->dsel = 0;
        } else {
            int found = -1;
            for (int i = 0; i < s->diffs.n; i++) {
                const char *p = s->diffs.v[i].path ? s->diffs.v[i].path : "";
                if (contains_ci(p, strlen(p), s->query)) { found = i; break; }
            }
            if (found < 0) {
                json_status(ui, 2.5, "No diff path matches %.100s", s->query);
                return;
            }
            s->dsel = found;
        }
        json_app_layout(s, ui);
        ensure_visible(s);
        json_status(ui, 2.8, "Diff: %.150s", s->diffs.v[s->dsel].path ? s->diffs.v[s->dsel].path : "");
        pui_mark_dirty(ui);
    }
}

/* ------------------------------------------------------------------ */
/* Input callbacks                                                     */
/* ------------------------------------------------------------------ */

static void cb_draw(PuiApp *ui)
{
    JsonApp *s = (JsonApp *)ui->user;
    if (s) json_app_draw(s, ui);
}

static void do_open_a(JsonApp *s, PuiApp *ui)
{
    char dir[JP_APP_PATH_MAX];
    if (s->patha[0]) pc_dirname(s->patha, dir, sizeof(dir));
    else snprintf(dir, sizeof(dir), ".");
    if (!dir[0]) snprintf(dir, sizeof(dir), ".");
    pui_picker_open(ui, "Open JSON file", dir, PUI_PICK_OPEN, "", open_a_cb);
}

static void do_compare(JsonApp *s, PuiApp *ui)
{
    if (!s->doca.root) {
        json_status(ui, 2.5, "Open a JSON document first");
        return;
    }
    char dir[JP_APP_PATH_MAX];
    if (s->patha[0]) pc_dirname(s->patha, dir, sizeof(dir));
    else snprintf(dir, sizeof(dir), ".");
    if (!dir[0]) snprintf(dir, sizeof(dir), ".");
    pui_picker_open(ui, "Compare with second JSON file", dir, PUI_PICK_OPEN, "", open_b_cb);
}

static void open_a_cb(PuiApp *ui, char **paths, int count)
{
    JsonApp *s = (JsonApp *)ui->user;
    if (!s || count <= 0 || !paths || !paths[0]) return;
    char err[300] = "";
    if (load_a_path(s, paths[0], err, sizeof(err)) != 0) {
        json_show_error(ui, "Cannot open JSON", err[0] ? err : "The file could not be parsed.");
        return;
    }
    json_app_layout(s, ui);
    ensure_visible(s);
    json_app_update_labels(s, ui);
    json_app_update_status_right(s, ui);
    json_status(ui, 3.0, "Opened %.90s \xC2\xB7 %d nodes", pc_basename(s->patha), s->doca.node_count);
    pui_mark_dirty(ui);
}

static void open_b_cb(PuiApp *ui, char **paths, int count)
{
    JsonApp *s = (JsonApp *)ui->user;
    if (!s || count <= 0 || !paths || !paths[0]) return;
    char err[300] = "";
    if (load_b_path(s, paths[0], err, sizeof(err)) != 0) {
        json_show_error(ui, "Cannot compare", err[0] ? err : "The second file could not be parsed.");
        return;
    }
    json_app_layout(s, ui);
    ensure_visible(s);
    json_app_update_labels(s, ui);
    json_app_update_status_right(s, ui);
    char msg[260];
    snprintf(msg, sizeof(msg), "Compared \xC2\xB7 %d difference%s%s", s->diffs.n,
             s->diffs.n == 1 ? "" : "s", s->diffs.truncated ? " (truncated at 5000)" : "");
    json_status(ui, 4.0, "%s", msg);
    pui_mark_dirty(ui);
}

static void cb_button(PuiApp *ui, int id)
{
    JsonApp *s = (JsonApp *)ui->user;
    if (!s) return;
    if (id == JP_BTN_OPEN) do_open_a(s, ui);
    else if (id == JP_BTN_COMPARE) do_compare(s, ui);
    else if (id == JP_BTN_COPY) do_copy(s, ui);
}

static void apply_scroll_y(JsonApp *s, PuiApp *ui, int y)
{
    JsonLayout *L = &s->L;
    int count = count_rows(s);
    int vis = L->visible_rows > 0 ? L->visible_rows : 1;
    int maxs = count > vis ? count - vis : 0;
    float travel = L->vscroll_track.h - L->vscroll_thumb.h;
    if (travel < 1.0f || maxs <= 0) {
        s->scroll_row = 0;
        pui_mark_dirty(ui);
        return;
    }
    float pos = (float)y - L->vscroll_track.y - (float)s->vscroll_grab;
    if (pos < 0.0f) pos = 0.0f;
    if (pos > travel) pos = travel;
    s->scroll_row = (int)(pos / travel * (float)maxs + 0.5f);
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    pui_mark_dirty(ui);
}

static void toggle_expand(JsonApp *s, PuiApp *ui, int row)
{
    if (row < 0 || row >= s->nrows) return;
    JNode *n = s->rows[row].node;
    s->sel = row;
    if (n->nkids > 0) {
        n->expanded = !n->expanded;
        tree_rebuild(s, n);
    }
    tree_sync_query(s);
    json_app_layout(s, ui);
    ensure_visible(s);
    pui_mark_dirty(ui);
}

static void sort_keys_action(JsonApp *s, PuiApp *ui, int descending)
{
    if (!s->doca.root) { json_status(ui, 2.0, "No JSON document to sort"); return; }
    json_sort_keys(s->doca.root, descending);
    if (s->docb.root) json_sort_keys(s->docb.root, descending);
    s->keys_sorted = descending < 0 ? -1 : 1;
    s->sel = -1;
    s->scroll_row = 0;
    build_source(s);
    tree_rebuild(s, s->doca.root);
    tree_sync_query(s);
    json_app_layout(s, ui);
    ensure_visible(s);
    json_status(ui, 3.0, "Object keys sorted %s (recursive, stable)",
                descending < 0 ? "descending" : "ascending");
    pui_mark_dirty(ui);
}

static void set_all_expanded(JNode *node, int expanded)
{
    if (!node) return;
    node->expanded = (unsigned char)(expanded ? 1 : 0);
    for (int i = 0; i < node->nkids; i++) set_all_expanded(node->kids[i], expanded);
}

static void expand_all_action(JsonApp *s, PuiApp *ui, int expand)
{
    if (!s->doca.root) { json_status(ui, 2.0, "No JSON document"); return; }
    set_all_expanded(s->doca.root, expand);
    s->sel = 0;
    s->scroll_row = 0;
    tree_rebuild(s, s->doca.root);
    tree_sync_query(s);
    json_app_layout(s, ui);
    ensure_visible(s);
    json_status(ui, 2.2, expand ? "Expanded all tree nodes" : "Collapsed tree nodes");
    pui_mark_dirty(ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    JsonApp *s = (JsonApp *)ui->user;
    if (!s) return;
    json_app_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (k == 'o') { s->query_focus = 0; do_open_a(s, ui); return; }
        if (k == 'd') { s->query_focus = 0; do_compare(s, ui); return; }
        if (k == 'c') { if (shift) do_copy_whole_document(s, ui); else do_copy(s, ui); return; }
        if (k == 'e') { expand_all_action(s, ui, !shift); return; }
        if (k == 'k') { sort_keys_action(s, ui, 0); return; }
        if (k == 'f') { s->query_focus = 1; s->qcursor = strlen(s->query); pui_mark_dirty(ui); return; }
        if (k == 'q') { pui_close(ui); return; }
    }
    if (keysym == XK_Escape) {
        if (s->query_focus) {
            s->query_focus = 0;
            pui_mark_dirty(ui);
            return;
        }
        if (s->query[0]) {
            s->query[0] = '\0';
            s->qcursor = 0;
            s->src_match_line = -1;
            pui_mark_dirty(ui);
        }
        return;
    }
    if (s->query_focus) {
        size_t qlen = strlen(s->query);
        if (s->qcursor > qlen) s->qcursor = qlen;
        if (keysym == XK_Return || keysym == XK_KP_Enter) { execute_query(s, ui); return; }
        if (keysym == XK_Tab) { s->query_focus = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_Left) { s->qcursor = u8_prev(s->query, s->qcursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Right) { s->qcursor = u8_next(s->query, qlen, s->qcursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Home) { s->qcursor = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_End) { s->qcursor = qlen; pui_mark_dirty(ui); return; }
        if (keysym == XK_BackSpace) {
            if (s->qcursor > 0) {
                size_t prev = u8_prev(s->query, s->qcursor);
                memmove(s->query + prev, s->query + s->qcursor, qlen - s->qcursor + 1u);
                s->qcursor = prev;
                s->src_match_line = -1;
                pui_mark_dirty(ui);
            }
            return;
        }
        if (keysym == XK_Delete) {
            if (s->qcursor < qlen) {
                size_t next = u8_next(s->query, qlen, s->qcursor);
                memmove(s->query + s->qcursor, s->query + next, qlen - next + 1u);
                s->src_match_line = -1;
                pui_mark_dirty(ui);
            }
            return;
        }
        if (keysym == XK_Up || keysym == XK_Down || keysym == XK_PageUp || keysym == XK_PageDown) {
            s->query_focus = 0;
        } else {
            if (ctrl) return;
            uint32_t cp = 0;
            if (keysym >= 0x20u && keysym <= 0x7Eu) cp = keysym;
            else if (keysym >= 0xA0u && keysym <= 0xFFu) cp = keysym;
            else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
            if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) {
                char enc[4];
                int n = pc_utf8_encode(cp, enc);
                if (n > 0 && qlen + (size_t)n < JP_QUERY_MAX) {
                    memmove(s->query + s->qcursor + (size_t)n, s->query + s->qcursor,
                            qlen - s->qcursor + 1u);
                    memcpy(s->query + s->qcursor, enc, (size_t)n);
                    s->qcursor += (size_t)n;
                    s->src_match_line = -1;
                    pui_mark_dirty(ui);
                }
            }
            return;
        }
    }
    if (keysym == '/' && !ctrl) {
        s->query_focus = 1;
        s->qcursor = strlen(s->query);
        pui_mark_dirty(ui);
        return;
    }
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    if (s->view == JP_VIEW_TREE) {
        if (s->nrows <= 0) return;
        int old = s->sel;
        if (keysym == XK_Up) { if (s->sel > 0) s->sel--; }
        else if (keysym == XK_Down) { if (s->sel < s->nrows - 1) s->sel++; }
        else if (keysym == XK_PageUp) { s->sel -= vis > 1 ? vis - 1 : 1; if (s->sel < 0) s->sel = 0; }
        else if (keysym == XK_PageDown) { s->sel += vis > 1 ? vis - 1 : 1; if (s->sel >= s->nrows) s->sel = s->nrows - 1; }
        else if (keysym == XK_Home) s->sel = 0;
        else if (keysym == XK_End) s->sel = s->nrows - 1;
        else if (keysym == XK_Right) {
            JNode *n = s->rows[s->sel].node;
            if (n->nkids > 0) {
                if (!n->expanded) { n->expanded = 1; tree_rebuild(s, n); }
                else { tree_select_node(s, n->kids[0]); }
            }
        } else if (keysym == XK_Left) {
            JNode *n = s->rows[s->sel].node;
            if (n->nkids > 0 && n->expanded) { n->expanded = 0; tree_rebuild(s, n); }
            else if (n->parent) tree_select_node(s, n->parent);
        } else if (keysym == XK_Return || keysym == XK_KP_Enter || keysym == XK_space) {
            toggle_expand(s, ui, s->sel);
            return;
        } else {
            return;
        }
        if (s->sel != old) tree_sync_query(s);
        json_app_layout(s, ui);
        ensure_visible(s);
        pui_mark_dirty(ui);
    } else if (s->view == JP_VIEW_SOURCE) {
        int count = s->nlines;
        if (count <= 0) return;
        int old = s->scroll_row;
        if (keysym == XK_Up) s->scroll_row -= 1;
        else if (keysym == XK_Down) s->scroll_row += 1;
        else if (keysym == XK_PageUp) s->scroll_row -= vis > 1 ? vis - 1 : 1;
        else if (keysym == XK_PageDown) s->scroll_row += vis > 1 ? vis - 1 : 1;
        else if (keysym == XK_Home) s->scroll_row = 0;
        else if (keysym == XK_End) s->scroll_row = count - vis;
        else return;
        int maxs = count > vis ? count - vis : 0;
        if (s->scroll_row < 0) s->scroll_row = 0;
        if (s->scroll_row > maxs) s->scroll_row = maxs;
        if (s->scroll_row != old) pui_mark_dirty(ui);
    } else {
        if (!s->have_b || s->diffs.n <= 0) return;
        int count = s->diffs.n;
        if (keysym == XK_Up) { if (s->dsel > 0) s->dsel--; }
        else if (keysym == XK_Down) { if (s->dsel < count - 1) s->dsel++; }
        else if (keysym == XK_PageUp) { s->dsel -= vis > 1 ? vis - 1 : 1; if (s->dsel < 0) s->dsel = 0; }
        else if (keysym == XK_PageDown) { s->dsel += vis > 1 ? vis - 1 : 1; if (s->dsel >= count) s->dsel = count - 1; }
        else if (keysym == XK_Home) s->dsel = 0;
        else if (keysym == XK_End) s->dsel = count - 1;
        else return;
        ensure_visible(s);
        pui_mark_dirty(ui);
    }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    JsonApp *s = (JsonApp *)ui->user;
    if (!s || button != 1) return;
    if (pui_modal_active(ui)) return;
    json_app_layout(s, ui);
    JsonLayout *L = &s->L;
    if ((float)x < L->card.x || (float)x >= L->card.x + L->card.w ||
        (float)y < L->card.y || (float)y >= L->card.y + L->card.h) return;

    PuiRect tb[] = { L->r_tree, L->r_source, L->r_diff, L->r_indent };
    for (int i = 0; i < 4; i++) {
        PuiRect r = tb[i];
        if ((float)x >= r.x && (float)x < r.x + r.w && (float)y >= r.y && (float)y < r.y + r.h) {
            s->query_focus = 0;
            if (i == 0) {
                s->view = JP_VIEW_TREE;
                tree_sync_query(s);
                json_status(ui, 2.0, "Tree view");
            } else if (i == 1) {
                s->view = JP_VIEW_SOURCE;
                s->src_match_line = -1;
                s->query[0] = '\0';
                s->qcursor = 0;
                json_status(ui, 2.0, "Source view");
            } else if (i == 2) {
                s->view = JP_VIEW_DIFF;
                s->src_match_line = -1;
                s->query[0] = '\0';
                s->qcursor = 0;
                json_status(ui, 2.0, "Diff view");
            } else {
                cycle_indent(s, ui);
                return;
            }
            if (s->view != JP_VIEW_SOURCE) s->src_match_line = -1;
            json_app_layout(s, ui);
            ensure_visible(s);
            json_app_update_labels(s, ui);
            json_app_update_status_right(s, ui);
            pui_mark_dirty(ui);
            return;
        }
    }
    if ((float)x >= L->query_rect.x && (float)x < L->query_rect.x + L->query_rect.w &&
        (float)y >= L->query_rect.y && (float)y < L->query_rect.y + L->query_rect.h) {
        s->query_focus = 1;
        s->qcursor = strlen(s->query);
        s->drag_mode = JP_DRAG_NONE;
        pui_mark_dirty(ui);
        return;
    }
    if ((float)x >= L->r_clear_query.x && (float)x < L->r_clear_query.x + L->r_clear_query.w &&
        (float)y >= L->r_clear_query.y && (float)y < L->r_clear_query.y + L->r_clear_query.h) {
        s->query_focus = 0;
        s->query[0] = '\0';
        s->qcursor = 0;
        s->src_match_line = -1;
        pui_mark_dirty(ui);
        return;
    }
    s->query_focus = 0;

    if ((float)x < L->list_panel.x || (float)x >= L->list_panel.x + L->list_panel.w ||
        (float)y < L->list_panel.y || (float)y >= L->list_panel.y + L->list_panel.h) return;
    if ((float)x >= L->vscroll_track.x - 2.0f && (float)x <= L->vscroll_track.x + 10.0f &&
        (float)y >= L->vscroll_track.y && (float)y < L->vscroll_track.y + L->vscroll_track.h) {
        if (L->vscroll_thumb.h > 0.0f) {
            s->drag_mode = JP_DRAG_VSCROLL;
            if ((float)y >= L->vscroll_thumb.y &&
                (float)y < L->vscroll_thumb.y + L->vscroll_thumb.h)
                s->vscroll_grab = (double)((float)y - L->vscroll_thumb.y);
            else
                s->vscroll_grab = (double)(L->vscroll_thumb.h * 0.5f);
            apply_scroll_y(s, ui, y);
        }
        return;
    }
    if ((float)x >= L->list_body.x && (float)x < L->list_body.x + L->list_body.w &&
        (float)y >= L->list_body.y && (float)y < L->list_body.y + L->list_body.h) {
        int row = (int)(((float)y - L->list_body.y) / L->row_h);
        int idx = s->scroll_row + row;
        if (row < 0 || row >= L->visible_rows) return;
        if (s->view == JP_VIEW_TREE) {
            if (idx < 0 || idx >= s->nrows) return;
            JNode *n = s->rows[idx].node;
            int depth = s->rows[idx].depth;
            int maxd = (int)((L->list_body.w - 100.0f) / 12.0f);
            if (maxd < 0) maxd = 0;
            if (depth > maxd) depth = maxd;
            float marker_x = L->list_body.x + 4.0f + (float)depth * 12.0f;
            int was_sel = s->sel;
            s->sel = idx;
            int on_marker = ((float)x >= marker_x - 3.0f && (float)x < marker_x + 15.0f);
            if (on_marker && n->nkids > 0) {
                n->expanded = !n->expanded;
                tree_rebuild(s, n);
            }
            (void)was_sel;
            tree_sync_query(s);
            json_app_layout(s, ui);
            ensure_visible(s);
            pui_mark_dirty(ui);
        } else if (s->view == JP_VIEW_DIFF) {
            if (!s->have_b || idx < 0 || idx >= s->diffs.n) return;
            s->dsel = idx;
            pui_mark_dirty(ui);
        }
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    JsonApp *s = (JsonApp *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    if (s->drag_mode == JP_DRAG_VSCROLL) {
        json_app_layout(s, ui);
        apply_scroll_y(s, ui, y);
    }
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    JsonApp *s = (JsonApp *)ui->user;
    if (!s) return;
    if (s->drag_mode != JP_DRAG_NONE) {
        s->drag_mode = JP_DRAG_NONE;
        pui_mark_dirty(ui);
    }
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    JsonApp *s = (JsonApp *)ui->user;
    if (!s || pui_modal_active(ui)) return;
    json_app_layout(s, ui);
    JsonLayout *L = &s->L;
    if ((float)x < L->list_panel.x || (float)x >= L->list_panel.x + L->list_panel.w ||
        (float)y < L->list_panel.y || (float)y >= L->list_panel.y + L->list_panel.h) return;
    int count = count_rows(s);
    if (count <= 0) return;
    int vis = L->visible_rows > 0 ? L->visible_rows : 1;
    int maxs = count > vis ? count - vis : 0;
    s->scroll_row += delta > 0 ? -3 : 3;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    pui_mark_dirty(ui);
}

static void cb_resize(PuiApp *ui)
{
    JsonApp *s = (JsonApp *)ui->user;
    if (!s) return;
    json_app_layout(s, ui);
    ensure_visible(s);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* CLI / main                                                          */
/* ------------------------------------------------------------------ */

static void app_free(JsonApp *s)
{
    if (!s) return;
    json_doc_free(&s->doca);
    json_doc_free(&s->docb);
    json_diff_free(&s->diffs);
    clear_source(s);
    free(s->rows);
}

static void print_help(void)
{
    printf(
"jsonpretty - JSON viewer, formatter, path query and structural diff\n"
"\n"
"Usage:\n"
"  jsonpretty [options] [file.json [compare.json]]     GUI (one or two files)\n"
"  jsonpretty --format [--indent N|tab] [--compact] FILE   print formatted JSON\n"
"  jsonpretty --check FILE                             validate silently; exit 0/1\n"
"  jsonpretty --query PATH [--compact] FILE            print selected value; exit 0/1\n"
"\n"
"Options:\n"
"  --format              Print the formatted document to stdout and exit\n"
"  --compact             Headless compact output (no whitespace); implies headless action\n"
"  --check               Validate only (silent); conflicts with --format/--query\n"
"  --query PATH          Resolve PATH and print that value to stdout (headless)\n"
"  --sort-keys[=asc|desc] Recursively sort object members by key (UTF-8 byte order);\n"
"                        arrays keep order, duplicate keys stay stable. Applies to\n"
"                        formatted/query output and GUI/Source/Tree views.\n"
"  --validate-utf8       Reject malformed UTF-8 bytes in decoded strings or keys\n"
"                        (overlongs, surrogates, values above U+10FFFF, truncation)\n"
"  --indent 2|4|tab      Indentation for formatted/query output and GUI Source view (default 2)\n"
"  --view tree|source|diff  Initial GUI view (default tree; two files default to diff)\n"
"  --theme light|dark    GUI start theme (default light)\n"
"  --width N, --height N GUI/render size (default 1280x840, minimum 940x620)\n"
"  --render OUT.png      Render the current GUI state offscreen and exit\n"
"  --version, --help     Version / this help\n"
"\n"
"JSON parsing (strict):\n"
"  Objects, arrays, strings with \\\" \\\\ \\/ \\b \\f \\n \\r \\t and \\uXXXX\n"
"  (surrogate pairs combined), booleans, null, and numbers following the JSON\n"
"  grammar (-, integer with no leading zeros, optional fraction, optional\n"
"  exponent). A UTF-8 BOM and whitespace are accepted; duplicate object keys\n"
"  are preserved in order (path lookup and diff match the first unused key).\n"
"  Unescaped control bytes in strings, trailing commas, bad numbers, bad\n"
"  escapes, unpaired surrogates and trailing data are errors with line/column.\n"
"  Limits: %u MiB per file, %d nesting depth, %d values. UTF-8 bytes inside\n"
"  strings are passed through by default; --validate-utf8 rejects malformed UTF-8.\n"
"  Case folding is ASCII.\n"
"\n"
"Paths (path bar / --query):\n"
"  $ or empty = root; .key, bare first key, [index], [\"quoted key\"] or\n"
"  ['quoted key'] with \\\" \\\\ \\n \\t \\r \\b \\f \\uXXXX escapes. Dot segments\n"
"  run to the next '.' or '['. No wildcards, slices, recursive descent or\n"
"  expressions; object lookup is exact/case-sensitive and picks the first key.\n"
"  Arrays use zero-based indices. Numbers in output keep their original lexeme.\n"
"  Canonical paths printed by the app use .ident for [A-Za-z_$][A-Za-z0-9_$]*\n"
"  keys and [\"...\"] with JSON escapes for everything else.\n"
"\n"
"Views and diff:\n"
"  Tree shows the JSON hierarchy with expand/collapse; Source shows the\n"
"  pretty-printed document with simple syntax coloring; Diff (when two files\n"
"  are loaded) lists structural changes. Objects compare by key regardless of\n"
"  order; arrays by index; numbers compare numerically (1 equals 1.0) but are\n"
"  printed with their original lexemes; added/removed subtrees produce one row.\n"
"  Diff output is capped at %d differences (truncation is reported).\n"
"\n"
"GUI keys and mouse:\n"
"  Ctrl+O or Open           Open the primary JSON file (picker)\n"
"  Ctrl+D or Compare        Choose the second JSON file and enter Diff view\n"
"  Ctrl+C or Copy           Tree: copy selected node as compact JSON;\n"
"                           Source: copy the whole formatted source; Diff: copy path\n"
"  Ctrl+Shift+C             Copy the whole formatted document from Tree or Diff too\n"
"  Ctrl+E / Ctrl+Shift+E    Expand all tree nodes / collapse tree to its root\n"
"  Ctrl+F, / or click field Focus the query bar\n"
"  Ctrl+K                   Recursively sort object keys ascending (read-only view;\n"
"                           the file on disk is never modified)\n"
"  Enter in query bar       Tree: resolve path and select node (expanding ancestors);\n"
"                           Source: search formatted lines (case-insensitive) and\n"
"                           scroll/highlight the first match; Diff: select first row\n"
"                           whose path contains the query (case-insensitive)\n"
"  Esc                      Leave query field; then clear the query/search highlight\n"
"  Left/Right/Home/End, Backspace/Delete   Edit the query field\n"
"  Tree: Up/Down/PageUp/PageDown/Home/End move selection; Enter/Space toggles\n"
"  expand/collapse; Right expands or moves to first child; Left collapses or\n"
"  moves to parent; click marker toggles; click row selects\n"
"  Source: Up/Down/PageUp/PageDown/Home/End scroll; click scrollbar/wheel scrolls\n"
"  Diff: Up/Down/PageUp/PageDown/Home/End move selection; click row selects\n"
"  Toolbar: Tree / Source / Diff chips; Indent: 2 / 4 / tab cycles\n"
"  Ctrl+Q or window close   Quit (read-only viewer)\n"
"\n"
"GUI files are read-only; nothing is written except --render. Invalid files\n"
"opened from the picker keep the current state and show an error dialog;\n"
"invalid initial files show an error state. --check/--format/--query always\n"
"exit 0 on success and 1 on read/parse/path errors (messages on stderr).\n",
         (unsigned)(JSON_MAX_FILE / (1024u * 1024u)), JSON_MAX_DEPTH, JSON_MAX_NODES,
         JSON_DIFF_CAP);
}

static int parse_size_arg(const char *v, long long lo, long long hi, int *out)
{
    long long n = 0;
    if (pc_parse_i64(v, &n) != 0 || n < lo || n > hi) return -1;
    *out = (int)n;
    return 0;
}

static int parse_indent_arg(const char *v, int *out)
{
    if (!strcmp(v, "2")) { *out = 2; return 0; }
    if (!strcmp(v, "4")) { *out = 4; return 0; }
    if (!strcmp(v, "tab")) { *out = -1; return 0; }
    return -1;
}

int main(int argc, char **argv)
{
    const char *query = NULL;
    int check = 0, do_format = 0, compact = 0;
    int indent = 2;
    int sort_keys = 0, sort_keys_desc = 0, validate_utf8 = 0;
    int view_arg = JP_VIEW_TREE;
    int view_set = 0;
    const char *theme_arg = "light";
    const char *render_out = NULL;
    int width = 1280, height = 840;
    const char *inputs[3];
    int ninputs = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("jsonpretty 1.0\n"); return 0; }
        if (!strcmp(a, "--format")) { do_format = 1; continue; }
        if (!strcmp(a, "--compact")) { compact = 1; continue; }
        if (!strcmp(a, "--check")) { check = 1; continue; }
        if (!strcmp(a, "--sort-keys")) { sort_keys = 1; continue; }
        if (!strcmp(a, "--validate-utf8")) { validate_utf8 = 1; continue; }
        if (!strncmp(a, "--sort-keys=", 12)) {
            const char *v = a + 12;
            if (!strcmp(v, "asc") || !strcmp(v, "ascending")) { sort_keys = 1; sort_keys_desc = 0; }
            else if (!strcmp(v, "desc") || !strcmp(v, "descending")) { sort_keys = 1; sort_keys_desc = 1; }
            else { fprintf(stderr, "jsonpretty: --sort-keys must be asc or desc (got '%s')\n", v); return 2; }
            continue;
        }
        if (!strcmp(a, "--query") || !strcmp(a, "--indent") || !strcmp(a, "--view") ||
            !strcmp(a, "--theme") || !strcmp(a, "--render") || !strcmp(a, "--width") ||
            !strcmp(a, "--height")) {
            if (i + 1 >= argc) { fprintf(stderr, "jsonpretty: %s needs a value\n", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--query")) {
                if (strlen(v) >= JP_QUERY_MAX) { fprintf(stderr, "jsonpretty: query is too long\n"); return 2; }
                query = v;
            } else if (!strcmp(a, "--indent")) {
                if (parse_indent_arg(v, &indent) != 0) {
                    fprintf(stderr, "jsonpretty: --indent must be 2, 4 or tab\n"); return 2;
                }
            } else if (!strcmp(a, "--view")) {
                if (!strcmp(v, "tree")) view_arg = JP_VIEW_TREE;
                else if (!strcmp(v, "source")) view_arg = JP_VIEW_SOURCE;
                else if (!strcmp(v, "diff")) view_arg = JP_VIEW_DIFF;
                else { fprintf(stderr, "jsonpretty: --view must be tree, source or diff\n"); return 2; }
                view_set = 1;
            } else if (!strcmp(a, "--theme")) theme_arg = v;
            else if (!strcmp(a, "--render")) render_out = v;
            else if (!strcmp(a, "--width")) {
                if (parse_size_arg(v, 940, 8192, &width) != 0) {
                    fprintf(stderr, "jsonpretty: --width must be 940..8192\n"); return 2;
                }
            } else if (!strcmp(a, "--height")) {
                if (parse_size_arg(v, 620, 8192, &height) != 0) {
                    fprintf(stderr, "jsonpretty: --height must be 620..8192\n"); return 2;
                }
            }
            continue;
        }
        if (!strncmp(a, "--query=", 8)) {
            if (strlen(a + 8) >= JP_QUERY_MAX) { fprintf(stderr, "jsonpretty: query is too long\n"); return 2; }
            query = a + 8;
            continue;
        }
        if (!strncmp(a, "--indent=", 9)) {
            if (parse_indent_arg(a + 9, &indent) != 0) {
                fprintf(stderr, "jsonpretty: --indent must be 2, 4 or tab\n"); return 2;
            }
            continue;
        }
        if (!strncmp(a, "--view=", 7)) {
            if (!strcmp(a + 7, "tree")) view_arg = JP_VIEW_TREE;
            else if (!strcmp(a + 7, "source")) view_arg = JP_VIEW_SOURCE;
            else if (!strcmp(a + 7, "diff")) view_arg = JP_VIEW_DIFF;
            else { fprintf(stderr, "jsonpretty: --view must be tree, source or diff\n"); return 2; }
            view_set = 1;
            continue;
        }
        if (!strncmp(a, "--theme=", 8)) { theme_arg = a + 8; continue; }
        if (!strncmp(a, "--render=", 9)) { render_out = a + 9; continue; }
        if (!strncmp(a, "--width=", 8)) {
            if (parse_size_arg(a + 8, 940, 8192, &width) != 0) {
                fprintf(stderr, "jsonpretty: --width must be 940..8192\n"); return 2;
            }
            continue;
        }
        if (!strncmp(a, "--height=", 9)) {
            if (parse_size_arg(a + 9, 620, 8192, &height) != 0) {
                fprintf(stderr, "jsonpretty: --height must be 620..8192\n"); return 2;
            }
            continue;
        }
        if (!strcmp(a, "--")) {
            for (i++; i < argc; i++) {
                if (ninputs >= 2) { fprintf(stderr, "jsonpretty: too many input files\n"); return 2; }
                inputs[ninputs++] = argv[i];
            }
            break;
        }
        if (a[0] == '-' && a[1]) {
            fprintf(stderr, "jsonpretty: unknown option %s (try --help)\n", a);
            return 2;
        }
        if (ninputs >= 2) { fprintf(stderr, "jsonpretty: too many input files\n"); return 2; }
        inputs[ninputs++] = a;
    }
    if (strcmp(theme_arg, "light") != 0 && strcmp(theme_arg, "dark") != 0) {
        fprintf(stderr, "jsonpretty: --theme must be light or dark\n");
        return 2;
    }
    if (check && (do_format || compact || query)) {
        fprintf(stderr, "jsonpretty: --check cannot be combined with --format/--compact/--query\n");
        return 2;
    }
    if (do_format && query) {
        fprintf(stderr, "jsonpretty: choose either --format or --query\n");
        return 2;
    }
    int headless = check || do_format || compact || query != NULL;
    if (headless) {
        if (ninputs != 1) {
            fprintf(stderr, "jsonpretty: this action needs exactly one JSON file\n");
            return 2;
        }
        char *buf = NULL;
        size_t len = 0;
        char err[400] = "";
        if (load_text_file(inputs[0], &buf, &len, err, sizeof(err)) != 0) {
            fprintf(stderr, "jsonpretty: %s\n", err[0] ? err : "cannot read input");
            return 1;
        }
        JsonDoc doc;
        json_doc_init(&doc);
        if (json_parse(buf, len, &doc, err, sizeof(err)) != 0) {
            fprintf(stderr, "jsonpretty: %s\n", err[0] ? err : "invalid JSON");
            free(buf);
            return 1;
        }
        free(buf);
        if (validate_utf8 && !json_validate_utf8(doc.root)) {
            fprintf(stderr, "jsonpretty: invalid UTF-8 in JSON string or object key\n");
            json_doc_free(&doc);
            return 1;
        }
        if (sort_keys) json_sort_keys(doc.root, sort_keys_desc ? -1 : 1);
        if (check) {
            json_doc_free(&doc);
            return 0;
        }
        JNode *node = doc.root;
        if (query) {
            char perr[300] = "";
            node = json_resolve_path(doc.root, query, perr, sizeof(perr));
            if (!node) {
                fprintf(stderr, "jsonpretty: %s\n", perr[0] ? perr : "path not found");
                json_doc_free(&doc);
                return 1;
            }
        }
        PcBuf out;
        pc_buf_init(&out);
        json_format(node, &out, compact ? 0 : indent);
        if (out.len) fwrite(out.s, 1, out.len, stdout);
        fputc('\n', stdout);
        pc_buf_free(&out);
        json_doc_free(&doc);
        return 0;
    }

    g_validate_utf8 = validate_utf8;
    JsonApp *s = (JsonApp *)calloc(1, sizeof(JsonApp));
    if (!s) { fprintf(stderr, "jsonpretty: out of memory\n"); return 1; }
    s->indent = indent;
    s->dark = !strcmp(theme_arg, "dark");
    s->view = JP_VIEW_TREE;
    s->sel = -1;
    s->dsel = -1;
    s->src_match_line = -1;
    s->drag_mode = JP_DRAG_NONE;
    if (ninputs >= 1) {
        char err[400] = "";
        if (load_a_path(s, inputs[0], err, sizeof(err)) != 0) {
            set_a_error(s, inputs[0], err);
        } else if (ninputs >= 2) {
            if (load_b_path(s, inputs[1], err, sizeof(err)) != 0)
                set_b_error(s, inputs[1], err);
        }
    } else {
        json_doc_init(&s->doca);
        json_doc_init(&s->docb);
    }
    if (sort_keys && s->doca.root) {
        json_sort_keys(s->doca.root, sort_keys_desc ? -1 : 1);
        if (s->docb.root) json_sort_keys(s->docb.root, sort_keys_desc ? -1 : 1);
        s->keys_sorted = sort_keys_desc ? -1 : 1;
        build_source(s);
        tree_rebuild(s, s->doca.root);
    }
    if (view_set && s->doca.root) {
        s->view = view_arg;
        s->src_match_line = -1;
        if (s->view == JP_VIEW_TREE) {
            if (s->doca.root) s->doca.root->expanded = 1;
            tree_rebuild(s, s->doca.root);
            tree_sync_query(s);
        } else {
            s->query[0] = '\0';
            s->qcursor = 0;
            if (s->view == JP_VIEW_DIFF) s->dsel = s->have_b && s->diffs.n > 0 ? 0 : -1;
        }
        s->scroll_row = 0;
    }

    if (font_init(NULL) != 0) {
        fprintf(stderr, "jsonpretty: could not load fonts\n");
        app_free(s); free(s);
        return 1;
    }
    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "jsonpretty";
    spec.brand_glyph = "jp";
    spec.width = width;
    spec.height = height;
    spec.min_width = 940;
    spec.min_height = 620;
    spec.dark = s->dark;
    spec.tick_ms = 0;
    spec.user = s;
    spec.on_draw = cb_draw;
    spec.on_key = cb_key;
    spec.on_click = cb_click;
    spec.on_release = cb_release;
    spec.on_move = cb_move;
    spec.on_wheel = cb_wheel;
    spec.on_resize = cb_resize;
    spec.on_button = cb_button;

    PuiApp ui;
    if (pui_app_init(&ui, &spec) != 0) {
        fprintf(stderr, "jsonpretty: could not initialize UI\n");
        app_free(s); free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, JP_BTN_OPEN, "Open", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, JP_BTN_COMPARE, "Compare", "Ctrl+D", PUI_BTN_NORMAL);
    pui_add_button(&ui, JP_BTN_COPY, "Copy", "Ctrl+C", PUI_BTN_PRIMARY);
    json_app_layout(s, &ui);
    ensure_visible(s);
    json_app_update_labels(s, &ui);
    json_app_update_status_right(s, &ui);
    if (s->doca.root && s->docb.root)
        json_status(&ui, 4.0, "Compared %d difference%s%s", s->diffs.n,
                    s->diffs.n == 1 ? "" : "s",
                    s->diffs.truncated ? " (truncated at 5000)" : "");
    else if (s->doca.root && s->pathb[0] && !s->docb.root)
        json_status(&ui, 4.0, "Cannot compare \xC2\xB7 %.140s", s->errb);
    else if (s->doca.root)
        json_status(&ui, 3.0, "Opened %.90s \xC2\xB7 %d nodes", pc_basename(s->patha), s->doca.node_count);
    else if (s->patha[0])
        json_status(&ui, 4.0, "Invalid JSON \xC2\xB7 %.140s", s->erra);
    else
        json_status(&ui, 3.0, "No file \xE2\x80\x94 open JSON (Ctrl+O) or pass one on the command line");

    int rc = 0;
    if (render_out) {
        pui_mark_dirty(&ui);
        rc = pui_render_png(&ui, render_out) == 0 ? 0 : 1;
    } else {
        rc = pui_run(&ui);
    }
    pui_app_shutdown(&ui);
    app_free(s);
    free(s);
    font_shutdown();
    return rc;
}
