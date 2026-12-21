/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pui_modal.c - prompt, confirm and file/folder picker modals for prettyui. */
#define _GNU_SOURCE
#include "pui_internal.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define KS_BACKSPACE 0xFF08u
#define KS_ESCAPE    0xFF1Bu
#define KS_ENTER     0xFF0Du
#define KS_HOME      0xFF50u
#define KS_LEFT      0xFF51u
#define KS_UP        0xFF52u
#define KS_RIGHT     0xFF53u
#define KS_DOWN      0xFF54u
#define KS_PGUP      0xFF55u
#define KS_PGDN      0xFF56u
#define KS_END       0xFF57u
#define KS_DELETE    0xFF9Fu
#define KS_TAB       0xFF09u

static int m_point_in(float x, float y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

/* ------------------------------------------------------------------ */
/* Shared modal plumbing                                              */
/* ------------------------------------------------------------------ */

static void picker_free_state(PuiPriv *p)
{
    if (!p) return;
    free(p->entries);
    p->entries = NULL;
    p->nentries = p->centries = 0;
    if (p->marks) {
        for (int i = 0; i < p->nmarks; i++) free(p->marks[i]);
        free(p->marks);
        p->marks = NULL;
    }
    p->nmarks = p->cmark = 0;
    p->selected = p->scroll = 0;
    p->picker_msg[0] = '\0';
    p->picker_click_idx = -1;
    p->picker_click_ms = 0.0;
}

void pui_modal_clear(PuiApp *a)
{
    if (!a || !a->priv) return;
    PuiPriv *p = (PuiPriv *)a->priv;
    p->prompt_open = 0;
    p->confirm_open = 0;
    if (p->picker_open) {
        picker_free_state(p);
        p->picker_open = 0;
    }
}

int pui_modal_active_i(PuiApp *a)
{
    if (!a || !a->priv) return 0;
    PuiPriv *p = (PuiPriv *)a->priv;
    return p->prompt_open || p->confirm_open || p->picker_open;
}

int pui_modal_active(PuiApp *a)
{
    return pui_modal_active_i(a);
}

void pui_modal_cancel(PuiApp *a)
{
    if (!a || !a->priv) return;
    PuiPriv *p = (PuiPriv *)a->priv;
    if (p->prompt_open) {
        p->prompt_open = 0;
    } else if (p->confirm_open) {
        PuiConfirmFn fn = p->confirm_fn;
        p->confirm_open = 0;
        p->confirm_fn = NULL;
        if (fn) fn(a, 0);
    } else if (p->picker_open) {
        picker_free_state(p);
        p->picker_open = 0;
    }
    pui_mark_dirty(a);
}

/* ------------------------------------------------------------------ */
/* Prompt                                                              */
/* ------------------------------------------------------------------ */

static void prompt_submit(PuiApp *a);

void pui_prompt_open(PuiApp *a, const char *title, const char *initial,
                     const char *hint, PuiPromptFn fn)
{
    if (!a || !a->priv) return;
    pui_modal_clear(a);
    PuiPriv *p = (PuiPriv *)a->priv;
    p->prompt_open = 1;
    p->prompt_fn = fn;
    snprintf(p->prompt_title, sizeof(p->prompt_title), "%s", title ? title : "Enter a value");
    snprintf(p->prompt_hint, sizeof(p->prompt_hint), "%s",
             hint ? hint : "Enter confirm \xC2\xB7 Esc cancel");
    snprintf(p->prompt_text, sizeof(p->prompt_text), "%s", initial ? initial : "");
    p->prompt_len = strlen(p->prompt_text);
    p->prompt_cursor = p->prompt_len;
    pui_mark_dirty(a);
}

static size_t utf8_prev(const char *s, size_t pos)
{
    if (pos == 0) return 0;
    pos--;
    while (pos > 0 && (((unsigned char)s[pos]) & 0xC0u) == 0x80u) pos--;
    return pos;
}

static size_t utf8_next(const char *s, size_t len, size_t pos)
{
    if (pos >= len) return len;
    pos++;
    while (pos < len && (((unsigned char)s[pos]) & 0xC0u) == 0x80u) pos++;
    return pos;
}

static void prompt_insert_bytes(PuiPriv *p, const char *data, size_t n)
{
    if (!data || n == 0) return;
    if (p->prompt_len + n >= sizeof(p->prompt_text)) {
        size_t room = sizeof(p->prompt_text) - 1u - p->prompt_len;
        if (room == 0) return;
        n = pc_utf8_truncate(data, n, room);
        if (n == 0) return;
    }
    memmove(p->prompt_text + p->prompt_cursor + n, p->prompt_text + p->prompt_cursor,
            p->prompt_len - p->prompt_cursor + 1u);
    memcpy(p->prompt_text + p->prompt_cursor, data, n);
    p->prompt_cursor += n;
    p->prompt_len += n;
}

static void prompt_insert_cp(PuiPriv *p, uint32_t cp)
{
    char enc[4];
    int n = pc_utf8_encode(cp, enc);
    if (n > 0) prompt_insert_bytes(p, enc, (size_t)n);
}

static void prompt_paste(PuiApp *a)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    char *clip = NULL;
    size_t n = 0;
    if (x11_clipboard_get(&clip, &n) != 0 || !clip) return;
    PcBuf b;
    pc_buf_init(&b);
    for (size_t i = 0; i < n && clip[i];) {
        unsigned char c = (unsigned char)clip[i];
        if (c == '\r') { i++; continue; }
        if (c == '\n' || c == '\t') { pc_buf_appendc(&b, ' '); i++; continue; }
        if (c < 0x20u) { i++; continue; }
        int adv = 1;
        pc_utf8_decode(clip + i, n - i, &adv);
        if (adv < 1) adv = 1;
        pc_buf_append(&b, clip + i, (size_t)adv);
        i += (size_t)adv;
    }
    free(clip);
    if (b.len) prompt_insert_bytes(p, b.s ? b.s : "", b.len);
    pc_buf_free(&b);
}

static void prompt_submit(PuiApp *a)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    PuiPromptFn fn = p->prompt_fn;
    char text[sizeof(p->prompt_text)];
    memcpy(text, p->prompt_text, sizeof(text));
    p->prompt_open = 0;
    p->prompt_fn = NULL;
    pui_mark_dirty(a);
    if (fn) fn(a, text);
}

static int prompt_key(PuiApp *a, unsigned int ks, unsigned int state)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    if (ks == KS_ESCAPE) {
        p->prompt_open = 0;
        p->prompt_fn = NULL;
        pui_mark_dirty(a);
        return 1;
    }
    if (ks == KS_ENTER) { prompt_submit(a); return 1; }
    if (state & 4u) {
        if (ks == 'v' || ks == 'V') { prompt_paste(a); pui_mark_dirty(a); return 1; }
        return 0;
    }
    if (ks == KS_BACKSPACE) {
        if (p->prompt_cursor > 0) {
            size_t prev = utf8_prev(p->prompt_text, p->prompt_cursor);
            memmove(p->prompt_text + prev, p->prompt_text + p->prompt_cursor,
                    p->prompt_len - p->prompt_cursor + 1u);
            p->prompt_len -= p->prompt_cursor - prev;
            p->prompt_cursor = prev;
            pui_mark_dirty(a);
        }
        return 1;
    }
    if (ks == KS_DELETE || ks == 0xFFFFu) {
        if (p->prompt_cursor < p->prompt_len) {
            size_t next = utf8_next(p->prompt_text, p->prompt_len, p->prompt_cursor);
            memmove(p->prompt_text + p->prompt_cursor, p->prompt_text + next,
                    p->prompt_len - next + 1u);
            p->prompt_len -= next - p->prompt_cursor;
            pui_mark_dirty(a);
        }
        return 1;
    }
    if (ks == KS_LEFT) {
        p->prompt_cursor = utf8_prev(p->prompt_text, p->prompt_cursor);
        pui_mark_dirty(a);
        return 1;
    }
    if (ks == KS_RIGHT) {
        p->prompt_cursor = utf8_next(p->prompt_text, p->prompt_len, p->prompt_cursor);
        pui_mark_dirty(a);
        return 1;
    }
    if (ks == KS_HOME) { p->prompt_cursor = 0; pui_mark_dirty(a); return 1; }
    if (ks == KS_END) { p->prompt_cursor = p->prompt_len; pui_mark_dirty(a); return 1; }
    if (ks == KS_TAB || (ks >= 0xFF00u && ks <= 0xFFFFu)) return 1;
    uint32_t cp = 0;
    if (ks >= 0x20u && ks <= 0x7Eu) cp = ks;
    else if (ks >= 0xA0u && ks <= 0xFFu) cp = ks;
    else if ((ks & 0xFF000000u) == 0x01000000u) cp = ks & 0x00FFFFFFu;
    else return 0;
    if (cp == 0 || cp > 0x10FFFFu) return 0;
    prompt_insert_cp(p, cp);
    pui_mark_dirty(a);
    return 1;
}

static void draw_prompt(PuiApp *a)
{
    Canvas *c = &a->canvas;
    const Theme *th = a->th;
    PuiPriv *p = (PuiPriv *)a->priv;
    float W = (float)a->w, H = (float)a->h;
    float pw = W * 0.42f;
    if (pw < 440.0f) pw = 440.0f;
    if (pw > 660.0f) pw = 660.0f;
    if (pw > W - 40.0f) pw = W - 40.0f;
    float ph = 172.0f;
    if (ph > H - 40.0f) ph = H - 40.0f;
    float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;

    pui_draw_card(c, th, px, py, pw, ph, 16.0f, 1);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 16, px + 24.0f,
                      py + 36.0f, pw - 48.0f, th->ink, 1.0f, 0.0f,
                      p->prompt_title, strlen(p->prompt_title));

    float fx = px + 24.0f, fy = py + 60.0f, fw = pw - 48.0f, fh = 42.0f;
    gfx_fill_round_rect(c, fx, fy, fw, fh, 10.0f, th->table_alt, 1.0f);
    gfx_stroke_round_rect(c, fx + 0.5f, fy + 0.5f, fw - 1.0f, fh - 1.0f, 9.5f, 1.4f,
                          th->accent, th->dark ? 0.75f : 0.85f);

    float tx = fx + 12.0f;
    float baseline = pui_centered_baseline(FONT_SANS, 14, fy + fh * 0.5f);
    float inner_w = fw - 24.0f;
    float cursor_px = gfx_text_width(FONT_SANS, 14, p->prompt_text, p->prompt_cursor, 0.0f);
    float shift = cursor_px > inner_w ? cursor_px - inner_w : 0.0f;
    canvas_set_clip(c, (int)(fx + 6.0f), (int)(fy + 2.0f), (int)(fx + fw - 6.0f), (int)(fy + fh - 2.0f));
    if (p->prompt_len) {
        gfx_draw_text(c, FONT_SANS, 14, tx - shift, baseline, th->ink, 1.0f,
                      p->prompt_text, p->prompt_len, 0.0f);
    }
    float cx = tx + cursor_px - shift;
    gfx_fill_round_rect(c, cx, fy + fh * 0.5f - 10.0f, 2.0f, 20.0f, 1.0f,
                        th->accent_bright, 1.0f);
    canvas_reset_clip(c);

    pui_draw_text_fit(c, FONT_SANS_BOLD, 11, px + 24.0f, py + ph - 18.0f, pw - 48.0f,
                      th->muted, 0.95f, 0.2f, p->prompt_hint, strlen(p->prompt_hint));
}

/* ------------------------------------------------------------------ */
/* Confirm                                                             */
/* ------------------------------------------------------------------ */

void pui_confirm_open(PuiApp *a, const char *title, const char *message,
                      const char *confirm_label, int danger, PuiConfirmFn fn)
{
    if (!a || !a->priv) return;
    pui_modal_clear(a);
    PuiPriv *p = (PuiPriv *)a->priv;
    p->confirm_open = 1;
    p->confirm_fn = fn;
    p->confirm_danger = danger ? 1 : 0;
    p->confirm_hover = 0;
    snprintf(p->confirm_title, sizeof(p->confirm_title), "%s", title ? title : "Confirm");
    snprintf(p->confirm_msg, sizeof(p->confirm_msg), "%s", message ? message : "");
    snprintf(p->confirm_label, sizeof(p->confirm_label), "%s",
             confirm_label ? confirm_label : (danger ? "Delete" : "OK"));
    pui_mark_dirty(a);
}

static void confirm_geom(PuiApp *a, float *px, float *py, float *pw, float *ph,
                         PuiRect *ok, PuiRect *cancel)
{
    float W = (float)a->w, H = (float)a->h;
    float w = W * 0.42f;
    if (w < 440.0f) w = 440.0f;
    if (w > 560.0f) w = 560.0f;
    if (w > W - 40.0f) w = W - 40.0f;
    float h = 214.0f;
    if (h > H - 40.0f) h = H - 40.0f;
    float x = (W - w) * 0.5f, y = (H - h) * 0.5f;
    PuiPriv *p = (PuiPriv *)a->priv;
    float bh = 34.0f, by = y + h - 56.0f;
    float okw = gfx_text_width(FONT_SANS_BOLD, 13, p->confirm_label,
                               strlen(p->confirm_label), 0.0f) + 30.0f;
    if (okw < 84.0f) okw = 84.0f;
    if (okw > w - 170.0f) okw = w - 170.0f;
    ok->x = x + w - 24.0f - okw;
    ok->y = by;
    ok->w = okw;
    ok->h = bh;
    float cw = 84.0f;
    cancel->x = ok->x - 8.0f - cw;
    cancel->y = by;
    cancel->w = cw;
    cancel->h = bh;
    *px = x; *py = y; *pw = w; *ph = h;
}

static void draw_wrapped(Canvas *c, FontFace face, int px, float x, float first_baseline,
                         float max_w, float line_h, uint32_t color, float alpha,
                         const char *s, int max_lines)
{
    if (!s) return;
    const char *p = s;
    for (int line = 0; line < max_lines && *p; line++) {
        while (*p == ' ' || *p == '\n' || *p == '\r') p++;
        if (!*p) break;
        size_t len = strlen(p);
        size_t lo = 0, hi = len;
        while (lo < hi) {
            size_t mid = lo + (hi - lo + 1u) / 2u;
            if (gfx_text_width(face, px, p, mid, 0.0f) <= max_w) lo = mid;
            else hi = mid - 1u;
        }
        if (lo == 0) lo = 1;
        while (lo > 1 && (((unsigned char)p[lo]) & 0xC0u) == 0x80u) lo--;
        if (line == max_lines - 1 && p[lo]) {
            pui_draw_text_fit(c, face, px, x, first_baseline + (float)line * line_h, max_w,
                              color, alpha, 0.0f, p, len);
            break;
        }
        gfx_draw_text(c, face, px, x, first_baseline + (float)line * line_h, color, alpha,
                      p, lo, 0.0f);
        p += lo;
        while (*p == ' ') p++;
    }
}

static void draw_confirm(PuiApp *a)
{
    Canvas *c = &a->canvas;
    const Theme *th = a->th;
    PuiPriv *p = (PuiPriv *)a->priv;
    float x, y, w, h;
    PuiRect ok, cancel;
    confirm_geom(a, &x, &y, &w, &h, &ok, &cancel);
    pui_draw_card(c, th, x, y, w, h, 16.0f, 1);
    pui_draw_text_fit(c, FONT_SANS_BOLD, 17, x + 24.0f, y + 36.0f, w - 48.0f,
                      th->ink, 1.0f, 0.0f, p->confirm_title, strlen(p->confirm_title));
    draw_wrapped(c, FONT_SANS, 13, x + 24.0f, y + 66.0f, w - 48.0f, 19.0f,
                 th->ink_soft, 1.0f, p->confirm_msg, 3);

    /* Cancel button */
    int ch = p->confirm_hover == 1;
    gfx_fill_round_rect(c, cancel.x, cancel.y, cancel.w, cancel.h, 10.0f,
                        ch ? th->button_hover : th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, cancel.x + 0.5f, cancel.y + 0.5f, cancel.w - 1.0f,
                          cancel.h - 1.0f, 9.5f, 1.0f, th->button_border, 0.95f);
    gfx_draw_text(c, FONT_SANS_BOLD, 13, cancel.x + 16.0f,
                  pui_centered_baseline(FONT_SANS_BOLD, 13, cancel.y + cancel.h * 0.5f),
                  th->ink, 1.0f, "Cancel", 6, 0.0f);

    /* Confirm button */
    int oh = p->confirm_hover == 2;
    if (p->confirm_danger) {
        uint32_t base = th->dark ? 0xB9473Du : 0xA83026u;
        uint32_t top = oh ? gfx_mix(base, 0xFFFFFF, 0.12f) : base;
        uint32_t bot = gfx_mix(base, 0x000000, 0.14f);
        gfx_shadow_round_rect(c, ok.x, ok.y + 3.0f, ok.w, ok.h, 10.0f, 12.0f, 4.0f,
                              base, 0.24f);
        gfx_fill_round_rect_gradient(c, ok.x, ok.y, ok.w, ok.h, 10.0f, top, bot, 1.0f);
        gfx_draw_text(c, FONT_SANS_BOLD, 13, ok.x + 16.0f,
                      pui_centered_baseline(FONT_SANS_BOLD, 13, ok.y + ok.h * 0.5f),
                      0xFFFFFF, 0.98f, p->confirm_label, strlen(p->confirm_label), 0.0f);
    } else {
        uint32_t top = oh ? gfx_mix(th->accent_bright, 0xFFFFFF, 0.12f) : th->accent_bright;
        uint32_t bot = th->accent;
        gfx_shadow_round_rect(c, ok.x, ok.y + 3.0f, ok.w, ok.h, 10.0f, 12.0f, 4.0f,
                              th->accent, th->dark ? 0.30f : 0.25f);
        gfx_fill_round_rect_gradient(c, ok.x, ok.y, ok.w, ok.h, 10.0f, top, bot, 1.0f);
        gfx_draw_text(c, FONT_SANS_BOLD, 13, ok.x + 16.0f,
                      pui_centered_baseline(FONT_SANS_BOLD, 13, ok.y + ok.h * 0.5f),
                      0xFFFFFF, 0.98f, p->confirm_label, strlen(p->confirm_label), 0.0f);
    }
    {
        static const char hint[] = "Enter confirm \xC2\xB7 Esc cancel";
        pui_draw_text_fit(c, FONT_SANS_BOLD, 11, x + 24.0f, y + h - 16.0f, w - 48.0f,
                          th->muted, 0.95f, 0.2f, hint, sizeof(hint) - 1u);
    }
    p->confirm_ok_rect = ok;
    p->confirm_cancel_rect = cancel;
}

static void confirm_finish(PuiApp *a, int yes)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    PuiConfirmFn fn = p->confirm_fn;
    p->confirm_open = 0;
    p->confirm_fn = NULL;
    p->confirm_hover = 0;
    pui_mark_dirty(a);
    if (fn) fn(a, yes);
}

static int confirm_key(PuiApp *a, unsigned int ks, unsigned int state)
{
    (void)state;
    if (ks == KS_ESCAPE) { confirm_finish(a, 0); return 1; }
    if (ks == KS_ENTER || ks == 'y' || ks == 'Y') { confirm_finish(a, 1); return 1; }
    if (ks == 'n' || ks == 'N') { confirm_finish(a, 0); return 1; }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Picker                                                             */
/* ------------------------------------------------------------------ */

static int ci_cmp(const char *a, const char *b)
{
    for (;;) {
        int ca = (unsigned char)*a++, cb = (unsigned char)*b++;
        ca = (ca >= 'A' && ca <= 'Z') ? ca + 32 : ca;
        cb = (cb >= 'A' && cb <= 'Z') ? cb + 32 : cb;
        if (ca != cb) return ca - cb;
        if (!ca) return 0;
    }
}

static int pick_cmp(const void *pa, const void *pb)
{
    const PuiPickEntry *a = (const PuiPickEntry *)pa;
    const PuiPickEntry *b = (const PuiPickEntry *)pb;
    if (a->is_dir != b->is_dir) return a->is_dir ? -1 : 1;
    return ci_cmp(a->name, b->name);
}

static int picker_add(PuiPriv *p, const char *name, int is_dir, int special, long long size)
{
    if (p->nentries >= p->centries) {
        int nc = p->centries ? p->centries * 2 : 48;
        PuiPickEntry *ne = (PuiPickEntry *)realloc(p->entries, (size_t)nc * sizeof(*ne));
        if (!ne) return -1;
        p->entries = ne;
        p->centries = nc;
    }
    PuiPickEntry *e = &p->entries[p->nentries++];
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->is_dir = is_dir;
    e->special = special;
    e->size = size;
    return 0;
}

static int picker_filter_ok(const char *filter, const char *name)
{
    if (!filter || !filter[0] || strcmp(filter, "*") == 0) return 1;
    const char *p = filter;
    while (*p) {
        while (*p == ' ' || *p == ',') p++;
        const char *start = p;
        while (*p && *p != ',') p++;
        size_t n = (size_t)(p - start);
        while (n && (start[n - 1] == ' ' || start[n - 1] == ';')) n--;
        if (n == 0) continue;
        char ext[64];
        size_t e = 0;
        if (start[0] != '.') ext[e++] = '.';
        if (e + n >= sizeof(ext)) n = sizeof(ext) - 1u - e;
        memcpy(ext + e, start, n);
        e += n;
        ext[e] = '\0';
        if (strcmp(ext, ".*") == 0 || pc_ci_ends_with(name, ext)) return 1;
    }
    return 0;
}

static void picker_path_for(PuiPriv *p, const PuiPickEntry *e, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (e->special == 1) { snprintf(out, cap, "%s", p->picker_dir); return; }
    if (e->special == 2) {
        pc_dirname(p->picker_dir, out, cap);
        return;
    }
    if (pc_path_join(out, cap, p->picker_dir, e->name) != 0)
        snprintf(out, cap, "%s", p->picker_dir);
}

static int picker_load_dir(PuiApp *a, const char *dir)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    char tmp[2048], resolved[4096];
    if (!dir || !dir[0]) dir = ".";
    if (pc_path_abs(dir, tmp, sizeof(tmp)) != 0) {
        snprintf(p->picker_msg, sizeof(p->picker_msg), "Invalid folder path");
        return -1;
    }
    if (realpath(tmp, resolved)) {
        if (strlen(resolved) >= sizeof(p->picker_dir)) {
            snprintf(p->picker_msg, sizeof(p->picker_msg), "Folder path is too long");
            return -1;
        }
        memcpy(p->picker_dir, resolved, strlen(resolved) + 1u);
    } else {
        memcpy(p->picker_dir, tmp, strlen(tmp) + 1u);
    }
    pc_path_slashes(p->picker_dir);
    size_t tn = strlen(p->picker_dir);
    while (tn > 1 && p->picker_dir[tn - 1] == '/' && !pc_path_is_root(p->picker_dir))
        p->picker_dir[--tn] = '\0';
    if (!pc_dir_exists(p->picker_dir)) {
        snprintf(p->picker_msg, sizeof(p->picker_msg), "Cannot open folder: %.*s",
                 (int)sizeof(p->picker_msg) - 22, p->picker_dir);
        return -1;
    }
    p->picker_msg[0] = '\0';
    free(p->entries);
    p->entries = NULL;
    p->nentries = p->centries = 0;
    p->selected = 0;
    p->scroll = 0;
    p->picker_click_idx = -1;

    int nspecial = 0;
    if (p->picker_mode == PUI_PICK_DIR) {
        picker_add(p, "Use this folder", 1, 1, 0);
        nspecial++;
    }
    if (!pc_path_is_root(p->picker_dir)) {
        picker_add(p, "..", 1, 2, 0);
        nspecial++;
    }
    DIR *d = opendir(p->picker_dir);
    if (!d) {
        snprintf(p->picker_msg, sizeof(p->picker_msg), "Cannot open folder: %s", strerror(errno));
        return -1;
    }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (!name[0] || name[0] == '.') continue;
        char full[4096];
        if (pc_path_join(full, sizeof(full), p->picker_dir, name) != 0) continue;
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            picker_add(p, name, 1, 0, 0);
        } else if (S_ISREG(st.st_mode) && p->picker_mode != PUI_PICK_DIR &&
                   picker_filter_ok(p->picker_filter, name)) {
            picker_add(p, name, 0, 0, (long long)st.st_size);
        }
    }
    closedir(d);
    if (p->nentries > nspecial)
        qsort(p->entries + nspecial, (size_t)(p->nentries - nspecial),
              sizeof(PuiPickEntry), pick_cmp);
    return 0;
}

void pui_picker_open(PuiApp *a, const char *title, const char *start_dir,
                     int mode, const char *filter_exts, PuiPickFn fn)
{
    if (!a || !a->priv) return;
    pui_modal_clear(a);
    PuiPriv *p = (PuiPriv *)a->priv;
    p->picker_open = 1;
    p->picker_mode = mode;
    p->picker_fn = fn;
    p->picker_filter[0] = '\0';
    if (filter_exts && filter_exts[0]) snprintf(p->picker_filter, sizeof(p->picker_filter), "%s", filter_exts);
    snprintf(p->picker_title, sizeof(p->picker_title), "%s",
             title ? title : (mode == PUI_PICK_DIR ? "Choose a folder" : "Open a file"));
    p->picker_dir[0] = '\0';
    p->marks = NULL;
    p->nmarks = p->cmark = 0;
    p->entries = NULL;
    p->nentries = p->centries = 0;
    p->selected = p->scroll = 0;
    p->picker_click_idx = -1;
    if (picker_load_dir(a, start_dir) != 0) {
        /* leave the modal visible with the error message */
        if (!p->picker_dir[0] && start_dir) snprintf(p->picker_dir, sizeof(p->picker_dir), "%s", start_dir);
    }
    pui_mark_dirty(a);
}

static void picker_close_state(PuiApp *a)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    picker_free_state(p);
    p->picker_open = 0;
    p->picker_fn = NULL;
}

static int picker_has_mark(PuiPriv *p, const char *path)
{
    for (int i = 0; i < p->nmarks; i++)
        if (strcmp(p->marks[i], path) == 0) return 1;
    return 0;
}

static void picker_toggle_mark(PuiPriv *p, const char *path)
{
    for (int i = 0; i < p->nmarks; i++) {
        if (strcmp(p->marks[i], path) == 0) {
            free(p->marks[i]);
            memmove(&p->marks[i], &p->marks[i + 1], (size_t)(p->nmarks - i - 1) * sizeof(char *));
            p->nmarks--;
            return;
        }
    }
    if (p->nmarks >= p->cmark) {
        int nc = p->cmark ? p->cmark * 2 : 16;
        char **nm = (char **)realloc(p->marks, (size_t)nc * sizeof(char *));
        if (!nm) return;
        p->marks = nm;
        p->cmark = nc;
    }
    char *copy = pc_strdup(path);
    if (copy) p->marks[p->nmarks++] = copy;
}

static void picker_finish(PuiApp *a, const char *single_path)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    PuiPickFn fn = p->picker_fn;
    char **out = NULL;
    int count = 0;
    if (single_path) {
        out = (char **)malloc(sizeof(char *));
        if (out) out[0] = pc_strdup(single_path);
        if (!out || !out[0]) { free(out); out = NULL; count = 0; }
        else count = 1;
    } else if (p->nmarks > 0) {
        out = (char **)malloc((size_t)p->nmarks * sizeof(char *));
        if (out) {
            for (int i = 0; i < p->nmarks; i++) {
                out[i] = pc_strdup(p->marks[i]);
                if (!out[i]) break;
                count++;
            }
        }
    }
    picker_close_state(a);
    pui_mark_dirty(a);
    if (fn) fn(a, out, count);
    if (out) {
        for (int i = 0; i < count; i++) free(out[i]);
        free(out);
    }
}

static void picker_ensure_visible(PuiPriv *p, int rows)
{
    if (rows < 1) rows = 1;
    if (p->selected < p->scroll) p->scroll = p->selected;
    if (p->selected >= p->scroll + rows) p->scroll = p->selected - rows + 1;
    if (p->scroll < 0) p->scroll = 0;
    if (p->nentries > rows && p->scroll > p->nentries - rows) p->scroll = p->nentries - rows;
    if (p->nentries <= rows) p->scroll = 0;
}

static int picker_up(PuiApp *a)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    if (pc_path_is_root(p->picker_dir)) return 0;
    char parent[2048];
    pc_dirname(p->picker_dir, parent, sizeof(parent));
    if (strcmp(parent, p->picker_dir) == 0) return 0;
    return picker_load_dir(a, parent);
}

static void picker_activate(PuiApp *a)
{
    PuiPriv *p = (PuiPriv *)a->priv;
    if (p->selected < 0 || p->selected >= p->nentries) return;
    PuiPickEntry *e = &p->entries[p->selected];
    if (e->special == 2) { picker_up(a); pui_mark_dirty(a); return; }
    if (e->special == 1) { picker_finish(a, p->picker_dir); return; }
    char full[4096];
    picker_path_for(p, e, full, sizeof(full));
    if (e->is_dir) {
        picker_load_dir(a, full);
        pui_mark_dirty(a);
        return;
    }
    if (p->picker_mode == PUI_PICK_MULTI && p->nmarks > 0) {
        picker_finish(a, NULL);
        return;
    }
    picker_finish(a, full);
}

typedef struct {
    float cx, cy, cw, ch;
    float lx, ly, lw, lh;
    float row_h;
    int rows;
    float footer_y;
    PuiRect close_rect;
} PickGeom;

static void picker_geom(PuiApp *a, PickGeom *g)
{
    float W = (float)a->w, H = (float)a->h;
    float pw = W * 0.52f;
    if (pw < 540.0f) pw = 540.0f;
    if (pw > 780.0f) pw = 780.0f;
    if (pw > W - 40.0f) pw = W - 40.0f;
    float ph = H * 0.68f;
    if (ph < 400.0f) ph = 400.0f;
    if (ph > 620.0f) ph = 620.0f;
    if (ph > H - 60.0f) ph = H - 60.0f;
    float cx = (W - pw) * 0.5f, cy = (H - ph) * 0.5f;
    g->cx = cx; g->cy = cy; g->cw = pw; g->ch = ph;
    g->lx = cx + 18.0f;
    g->ly = cy + 76.0f;
    g->lw = pw - 36.0f;
    g->lh = ph - 76.0f - 46.0f;
    if (g->lh < 30.0f) g->lh = 30.0f;
    g->row_h = 32.0f;
    g->rows = (int)(g->lh / g->row_h);
    if (g->rows < 1) g->rows = 1;
    g->footer_y = cy + ph - 22.0f;
    g->close_rect = (PuiRect){ cx + pw - 44.0f, cy + 14.0f, 30.0f, 30.0f };
}

static int picker_key(PuiApp *a, unsigned int ks, unsigned int state)
{
    (void)state;
    PuiPriv *p = (PuiPriv *)a->priv;
    PickGeom g;
    picker_geom(a, &g);
    if (ks == KS_ESCAPE) { picker_close_state(a); pui_mark_dirty(a); return 1; }
    if (ks == KS_UP) p->selected--;
    else if (ks == KS_DOWN) p->selected++;
    else if (ks == KS_PGUP) p->selected -= g.rows;
    else if (ks == KS_PGDN) p->selected += g.rows;
    else if (ks == KS_HOME) p->selected = 0;
    else if (ks == KS_END) p->selected = p->nentries - 1;
    else if (ks == KS_ENTER) { picker_activate(a); return 1; }
    else if (ks == KS_BACKSPACE || ks == KS_LEFT) {
        picker_up(a);
        pui_mark_dirty(a);
        return 1;
    } else if (ks == KS_RIGHT) {
        if (p->selected >= 0 && p->selected < p->nentries) {
            PuiPickEntry *e = &p->entries[p->selected];
            if (e->special == 0 && e->is_dir) {
                char full[4096];
                picker_path_for(p, e, full, sizeof(full));
                picker_load_dir(a, full);
                pui_mark_dirty(a);
            }
        }
        return 1;
    } else if (ks == ' ' && p->picker_mode == PUI_PICK_MULTI) {
        if (p->selected >= 0 && p->selected < p->nentries) {
            PuiPickEntry *e = &p->entries[p->selected];
            if (e->special == 0 && !e->is_dir) {
                char full[4096];
                picker_path_for(p, e, full, sizeof(full));
                picker_toggle_mark(p, full);
            }
        }
        pui_mark_dirty(a);
        return 1;
    } else if (ks == KS_TAB) return 1;
    else return 0;
    if (p->nentries < 1) p->selected = 0;
    else if (p->selected < 0) p->selected = 0;
    else if (p->selected >= p->nentries) p->selected = p->nentries - 1;
    picker_ensure_visible(p, g.rows);
    pui_mark_dirty(a);
    return 1;
}

static void draw_picker_icons(Canvas *c, int is_dir, int special, float x, float cy,
                              uint32_t color, float alpha)
{
    if (special == 2) {
        /* up chevron */
        gfx_draw_line(c, x + 11.5f, cy - 3.2f, x + 4.0f, cy + 4.0f, 1.7f, color, alpha);
        gfx_draw_line(c, x + 4.0f, cy + 4.0f, x + 11.5f, cy + 4.0f, 1.7f, color, alpha);
        gfx_draw_line(c, x + 11.5f, cy - 3.2f, x + 19.0f, cy + 4.0f, 1.7f, color, alpha);
    } else if (is_dir || special == 1) {
        float w = 17.0f, h = 12.0f;
        gfx_fill_round_rect(c, x + 1.0f, cy - h * 0.5f + 1.0f, w, h, 2.5f, color, alpha);
        gfx_fill_round_rect(c, x + 2.0f, cy - h * 0.5f - 2.0f, w * 0.46f, h * 0.5f, 2.0f,
                            color, alpha);
    } else {
        float w = 12.0f, h = 17.0f;
        gfx_stroke_round_rect(c, x + 3.0f, cy - h * 0.5f, w, h, 2.5f, 1.3f, color, alpha);
        gfx_fill_rect(c, x + 6.0f, cy - 2.5f, 6.0f, 1.3f, color, alpha);
        gfx_fill_rect(c, x + 6.0f, cy + 1.5f, 4.5f, 1.3f, color, alpha);
    }
}

static void draw_checkbox(Canvas *c, const Theme *th, float x, float cy, int marked, float alpha)
{
    float w = 14.0f, y = cy - 7.0f;
    if (marked) {
        gfx_fill_round_rect(c, x, y, w, w, 3.5f, th->accent, 1.0f);
        gfx_draw_line(c, x + 3.2f, cy + 0.2f, x + 6.0f, cy + 3.0f, 1.7f, 0xFFFFFF, 0.96f);
        gfx_draw_line(c, x + 6.0f, cy + 3.0f, x + 10.6f, cy - 2.4f, 1.7f, 0xFFFFFF, 0.96f);
    } else {
        gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, w - 1.0f, w - 1.0f, 3.0f, 1.2f,
                              th->button_border, alpha);
    }
}

static void draw_picker(PuiApp *a)
{
    Canvas *c = &a->canvas;
    const Theme *th = a->th;
    PuiPriv *p = (PuiPriv *)a->priv;
    PickGeom g;
    picker_geom(a, &g);
    pui_draw_card(c, th, g.cx, g.cy, g.cw, g.ch, 16.0f, 1);

    pui_draw_text_fit(c, FONT_SANS_BOLD, 16, g.cx + 24.0f, g.cy + 36.0f, g.cw - 84.0f,
                      th->ink, 1.0f, 0.0f, p->picker_title, strlen(p->picker_title));
    pui_draw_text_tail(c, FONT_MONO, 11, g.cx + 24.0f, g.cy + 59.0f, g.cw - 48.0f,
                       th->muted, 1.0f, p->picker_dir);
    /* close X */
    {
        PuiRect cr = g.close_rect;
        float cx = cr.x + cr.w * 0.5f, cy = cr.y + cr.h * 0.5f;
        int hot = m_point_in((float)a->mouse_x, (float)a->mouse_y, cr);
        gfx_fill_round_rect(c, cr.x, cr.y, cr.w, cr.h, 8.0f,
                            hot ? th->button_hover : th->button_bg, hot ? 0.9f : 0.35f);
        gfx_draw_line(c, cx - 4.8f, cy - 4.8f, cx + 4.8f, cy + 4.8f, 1.6f, th->muted, 0.95f);
        gfx_draw_line(c, cx - 4.8f, cy + 4.8f, cx + 4.8f, cy - 4.8f, 1.6f, th->muted, 0.95f);
        p->picker_close_rect = cr;
    }

    /* list */
    canvas_set_clip(c, (int)g.lx, (int)g.ly, (int)(g.lx + g.lw), (int)(g.ly + g.lh));
    for (int i = p->scroll; i < p->nentries; i++) {
        int row = i - p->scroll;
        if (row >= g.rows) break;
        float y = g.ly + (float)row * g.row_h;
        PuiPickEntry *e = &p->entries[i];
        float cy = y + g.row_h * 0.5f;
        int selected = (i == p->selected);
        int hover = m_point_in((float)a->mouse_x, (float)a->mouse_y,
                               (PuiRect){ g.lx, y, g.lw, g.row_h }) && !selected;
        if (selected || hover) {
            gfx_fill_round_rect(c, g.lx, y + 1.0f, g.lw, g.row_h - 2.0f, 8.0f,
                                selected ? th->accent_soft : th->button_hover,
                                selected ? 1.0f : 0.55f);
            if (selected) gfx_fill_round_rect(c, g.lx + 3.0f, cy - 8.0f, 3.0f, 16.0f, 1.5f,
                                             th->accent, 1.0f);
        }
        float left = g.lx + 12.0f;
        char full[4096];
        full[0] = '\0';
        int can_mark = 0;
        if (p->picker_mode == PUI_PICK_MULTI && e->special == 0 && !e->is_dir) {
            picker_path_for(p, e, full, sizeof(full));
            can_mark = 1;
            draw_checkbox(c, th, left, cy, picker_has_mark(p, full), 0.95f);
            left += 24.0f;
        }
        uint32_t icon_col = (e->is_dir || e->special) ? th->accent : th->muted;
        if (selected) icon_col = th->accent;
        draw_picker_icons(c, e->is_dir, e->special, left, cy, icon_col, 0.95f);
        float name_x = left + 25.0f;
        float right_reserve = (e->is_dir || e->special) ? 24.0f : 78.0f;
        float name_w = g.lx + g.lw - name_x - right_reserve - 10.0f;
        if (name_w < 20.0f) name_w = 20.0f;
        const char *label = e->special == 1 ? "Use this folder" : e->name;
        uint32_t text_col = selected ? th->ink : (e->is_dir ? th->ink : th->ink_soft);
        if (e->special == 1) text_col = th->accent;
        FontFace face = (e->is_dir || e->special) ? FONT_SANS_BOLD : FONT_SANS;
        pui_draw_text_fit(c, face, 13, name_x, pui_centered_baseline(face, 13, cy), name_w,
                          text_col, 1.0f, 0.0f, label, strlen(label));
        if (!e->is_dir && e->special == 0) {
            char sz[32];
            pc_format_size((uint64_t)e->size, sz, sizeof(sz));
            pui_draw_text_right(c, FONT_SANS, 11, g.lx + g.lw - 12.0f,
                                pui_centered_baseline(FONT_SANS, 11, cy),
                                th->muted, 0.95f, 0.0f, sz, strlen(sz));
        } else if (e->special != 2) {
            float cx = g.lx + g.lw - 18.0f;
            gfx_draw_line(c, cx - 3.0f, cy - 5.0f, cx + 2.0f, cy, 1.6f, th->muted, 0.8f);
            gfx_draw_line(c, cx - 3.0f, cy + 5.0f, cx + 2.0f, cy, 1.6f, th->muted, 0.8f);
        }
        (void)can_mark;
    }
    canvas_reset_clip(c);

    /* scrollbar */
    if (p->nentries > g.rows) {
        float sx = g.lx + g.lw - 4.0f;
        float track_h = g.lh;
        gfx_fill_round_rect(c, sx, g.ly, 4.0f, track_h, 2.0f, th->scroll_track, th->dark ? 0.30f : 0.06f);
        float thumb_h = (float)g.rows / (float)p->nentries * track_h;
        if (thumb_h < 26.0f) thumb_h = 26.0f;
        float max_scroll = (float)(p->nentries - g.rows);
        float pos = max_scroll > 0.0f ? (float)p->scroll / max_scroll : 0.0f;
        gfx_fill_round_rect(c, sx, g.ly + pos * (track_h - thumb_h), 4.0f, thumb_h, 2.0f,
                            th->scroll_thumb, 0.9f);
    }

    /* footer */
    char hint[256];
    if (p->picker_mode == PUI_PICK_MULTI)
        snprintf(hint, sizeof(hint), "Up/Down navigate \xC2\xB7 Space mark \xC2\xB7 Enter choose \xC2\xB7 Backspace up \xC2\xB7 Esc cancel");
    else if (p->picker_mode == PUI_PICK_DIR)
        snprintf(hint, sizeof(hint), "Up/Down navigate \xC2\xB7 Enter open \xC2\xB7 choose \"Use this folder\" \xC2\xB7 Esc cancel");
    else
        snprintf(hint, sizeof(hint), "Up/Down navigate \xC2\xB7 Enter open \xC2\xB7 Backspace up \xC2\xB7 Esc cancel");
    if (p->picker_msg[0]) {
        pui_draw_text_fit(c, FONT_SANS_BOLD, 11, g.cx + 24.0f, g.footer_y, g.cw - 160.0f,
                          pui_color_error(th), 1.0f, 0.1f, p->picker_msg, strlen(p->picker_msg));
    } else {
        pui_draw_text_fit(c, FONT_SANS, 11, g.cx + 24.0f, g.footer_y, g.cw - 160.0f,
                          th->muted, 0.95f, 0.1f, hint, strlen(hint));
    }
    char cnt[96];
    if (p->picker_mode == PUI_PICK_MULTI && p->nmarks > 0)
        snprintf(cnt, sizeof(cnt), "%d marked \xC2\xB7 %d items", p->nmarks, p->nentries);
    else
        snprintf(cnt, sizeof(cnt), "%d item%s", p->nentries, p->nentries == 1 ? "" : "s");
    pui_draw_text_right(c, FONT_SANS_BOLD, 11, g.cx + g.cw - 24.0f, g.footer_y,
                        th->muted, 0.95f, 0.1f, cnt, strlen(cnt));
}

static void picker_click(PuiApp *a, int x, int y, int button)
{
    if (button != 1) return;
    PuiPriv *p = (PuiPriv *)a->priv;
    PickGeom g;
    picker_geom(a, &g);
    if (m_point_in((float)x, (float)y, g.close_rect)) {
        picker_close_state(a);
        pui_mark_dirty(a);
        return;
    }
    if (x < (int)g.lx || x >= (int)(g.lx + g.lw) || y < (int)g.ly || y >= (int)(g.ly + g.lh))
        return;
    int row = (int)(((float)y - g.ly) / g.row_h);
    int idx = p->scroll + row;
    if (row < 0 || row >= g.rows || idx < 0 || idx >= p->nentries) return;
    double now = pui_now_ms();
    int was_selected = (p->selected == idx);
    p->selected = idx;
    picker_ensure_visible(p, g.rows);
    PuiPickEntry *e = &p->entries[idx];
    int activate = 0;
    if (p->picker_mode == PUI_PICK_MULTI && e->special == 0 && !e->is_dir && was_selected)
        activate = 1;
    else if (was_selected && p->picker_click_idx == idx && now - p->picker_click_ms < 500.0)
        activate = 1;
    else if (e->special == 1)
        activate = 1;
    p->picker_click_idx = idx;
    p->picker_click_ms = now;
    if (activate) picker_activate(a);
    pui_mark_dirty(a);
}

static void picker_move(PuiApp *a, int x, int y)
{
    (void)x; (void)y;
    PuiPriv *p = (PuiPriv *)a->priv;
    if (p->picker_open) pui_mark_dirty(a);
}

static void picker_wheel(PuiApp *a, int x, int y, int delta)
{
    (void)x; (void)y;
    PuiPriv *p = (PuiPriv *)a->priv;
    PickGeom g;
    picker_geom(a, &g);
    p->selected += delta > 0 ? -3 : 3;
    if (p->nentries < 1) p->selected = 0;
    else if (p->selected < 0) p->selected = 0;
    else if (p->selected >= p->nentries) p->selected = p->nentries - 1;
    picker_ensure_visible(p, g.rows);
    pui_mark_dirty(a);
}

/* ------------------------------------------------------------------ */
/* Modal routing                                                      */
/* ------------------------------------------------------------------ */

int pui_modal_key(PuiApp *a, unsigned int keysym, unsigned int state)
{
    if (!a || !a->priv) return 0;
    PuiPriv *p = (PuiPriv *)a->priv;
    if (p->prompt_open) return prompt_key(a, keysym, state);
    if (p->confirm_open) return confirm_key(a, keysym, state);
    if (p->picker_open) return picker_key(a, keysym, state);
    return 0;
}

void pui_modal_click(PuiApp *a, int x, int y, int button)
{
    if (!a || !a->priv) return;
    PuiPriv *p = (PuiPriv *)a->priv;
    if (p->prompt_open) return;
    if (p->confirm_open) {
        if (button != 1) return;
        float cx, cy, cw, ch;
        PuiRect ok, cancel;
        confirm_geom(a, &cx, &cy, &cw, &ch, &ok, &cancel);
        if (m_point_in((float)x, (float)y, ok)) confirm_finish(a, 1);
        else if (m_point_in((float)x, (float)y, cancel)) confirm_finish(a, 0);
        return;
    }
    if (p->picker_open) picker_click(a, x, y, button);
}

void pui_modal_move(PuiApp *a, int x, int y)
{
    if (!a || !a->priv) return;
    PuiPriv *p = (PuiPriv *)a->priv;
    if (p->confirm_open) {
        int hover = 0;
        if (m_point_in((float)x, (float)y, p->confirm_ok_rect)) hover = 2;
        else if (m_point_in((float)x, (float)y, p->confirm_cancel_rect)) hover = 1;
        if (hover != p->confirm_hover) {
            p->confirm_hover = hover;
            pui_mark_dirty(a);
        }
    } else if (p->picker_open) {
        picker_move(a, x, y);
    }
}

void pui_modal_wheel(PuiApp *a, int x, int y, int delta, unsigned int state)
{
    (void)state;
    if (!a || !a->priv) return;
    PuiPriv *p = (PuiPriv *)a->priv;
    if (p->picker_open) picker_wheel(a, x, y, delta);
}

void pui_modal_draw(PuiApp *a)
{
    if (!a || !a->priv) return;
    PuiPriv *p = (PuiPriv *)a->priv;
    pui_draw_scrim(&a->canvas, a->th, (float)a->w, (float)a->h);
    if (p->prompt_open) draw_prompt(a);
    else if (p->confirm_open) draw_confirm(a);
    else if (p->picker_open) draw_picker(a);
}
