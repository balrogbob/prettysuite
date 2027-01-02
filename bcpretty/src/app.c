/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - bcpretty state, layout, Calculator/Units history, evaluation,
 * clipboard, reset, input callbacks and CLI. */
#define _GNU_SOURCE
#include "app.h"
#include "pc.h"
#include "x11.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
#define XK_KP_Enter  0xFF8Du

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);

static void eval_current(BcApp *s, PuiApp *ui);
static void do_copy(BcApp *s, PuiApp *ui);
static void reset_view(BcApp *s, PuiApp *ui);
static void switch_view(BcApp *s, PuiApp *ui, int view);
static void hist_ensure(BcApp *s);
static void history_select(BcApp *s, PuiApp *ui, int idx);

void bc_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

static char *bc_strdup(const char *s)
{
    if (!s) s = "";
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

int hist_count(const BcApp *s)
{
    return s->view == BCP_VIEW_CALC ? s->nchist : s->nuhist;
}

int *hist_sel_ptr(BcApp *s)
{
    return s->view == BCP_VIEW_CALC ? &s->csel : &s->usel;
}

int *hist_scroll_ptr(BcApp *s)
{
    return s->view == BCP_VIEW_CALC ? &s->cscroll : &s->uscroll;
}

void bc_update_labels(BcApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    int units = s->view == BCP_VIEW_UNITS;
    pui_set_title(ui, "bcpretty \xE2\x80\x94 %s", units ? "Units" : "Calculator");
    pui_set_chip(ui, "%s", units ? "units" : "calc");
}

void bc_update_status_right(BcApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    if (s->view == BCP_VIEW_UNITS) {
        pui_set_status_right(ui, "%d conversion%s", s->nuhist, s->nuhist == 1 ? "" : "s");
    } else {
        char num[80];
    calc_format_number_precision(s->ans, s->precision, num, sizeof(num));
        pui_set_status_right(ui, "ans = %s \xC2\xB7 %d var%s", num, s->nvars, s->nvars == 1 ? "" : "s");
    }
}

static void hist_ensure(BcApp *s)
{
    int *selp = hist_sel_ptr(s);
    int *scrollp = hist_scroll_ptr(s);
    int count = hist_count(s);
    int vis = s->L.hist_vis_rows > 0 ? s->L.hist_vis_rows : 1;
    if (count <= 0) {
        *selp = -1;
        *scrollp = 0;
        return;
    }
    if (*selp < 0) *selp = 0;
    if (*selp >= count) *selp = count - 1;
    if (*selp < *scrollp) *scrollp = *selp;
    if (*selp >= *scrollp + vis) *scrollp = *selp - vis + 1;
    int maxs = count > vis ? count - vis : 0;
    if (*scrollp > maxs) *scrollp = maxs;
    if (*scrollp < 0) *scrollp = 0;
}

void bc_layout(BcApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    BcLayout *L = &s->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    L->card = (PuiRect){ cx, cy, cw, ch };
    L->r_calc = (PuiRect){ cx + 12.0f, cy + 10.0f, 86.0f, 28.0f };
    L->r_units = (PuiRect){ L->r_calc.x + L->r_calc.w + 5.0f, cy + 10.0f, 70.0f, 28.0f };

    L->r_eval = (PuiRect){ cx + cw - 12.0f - 84.0f, cy + 46.0f, 84.0f, 36.0f };
    L->r_clear_input = (PuiRect){ L->r_eval.x - 6.0f - 64.0f, cy + 46.0f, 64.0f, 36.0f };
    float input_w = L->r_clear_input.x - 8.0f - (cx + 12.0f);
    if (input_w < 140.0f) input_w = 140.0f;
    L->input_rect = (PuiRect){ cx + 12.0f, cy + 46.0f, input_w, 36.0f };

    float top = cy + 92.0f;
    float bottom = cy + ch - 14.0f;
    float ph = bottom - top;
    if (ph < 140.0f) ph = 140.0f;
    float iw = cw >= 1000.0f ? 320.0f : 270.0f;
    float lw = cw - 24.0f - iw - 10.0f;
    if (lw < 360.0f) {
        lw = 360.0f;
        iw = cw - 24.0f - lw - 10.0f;
        if (iw < 200.0f) iw = 200.0f;
    }
    L->main_panel = (PuiRect){ cx + 12.0f, top, lw, ph };
    L->insp_panel = (PuiRect){ L->main_panel.x + lw + 10.0f, top, iw, ph };
    L->result_rect = (PuiRect){ L->main_panel.x + 12.0f, L->main_panel.y + 12.0f,
                                L->main_panel.w - 24.0f, 118.0f };
    L->hist_header = (PuiRect){ L->main_panel.x + 12.0f,
                                L->result_rect.y + L->result_rect.h + 8.0f,
                                L->main_panel.w - 24.0f, 20.0f };
    float hist_y = L->hist_header.y + 22.0f;
    float hist_h = L->main_panel.y + L->main_panel.h - 12.0f - hist_y;
    if (hist_h < 22.0f) hist_h = 22.0f;
    L->hist_body = (PuiRect){ L->main_panel.x + 12.0f, hist_y,
                              L->main_panel.w - 26.0f, hist_h };
    L->hist_row_h = 26.0f;
    L->hist_vis_rows = (int)(hist_h / L->hist_row_h);
    if (L->hist_vis_rows < 1) L->hist_vis_rows = 1;
    L->vscroll_track = (PuiRect){ L->main_panel.x + L->main_panel.w - 12.0f, hist_y, 8.0f, hist_h };
    int count = hist_count(s);
    int scroll = *hist_scroll_ptr(s);
    if (count > L->hist_vis_rows) {
        float th = hist_h * (float)L->hist_vis_rows / (float)count;
        if (th < 26.0f) th = 26.0f;
        int maxs = count - L->hist_vis_rows;
        if (scroll > maxs) scroll = maxs;
        if (scroll < 0) scroll = 0;
        float frac = maxs > 0 ? (float)scroll / (float)maxs : 0.0f;
        L->scroll_thumb = (PuiRect){ L->vscroll_track.x,
                                     L->vscroll_track.y + (hist_h - th) * frac, 6.0f, th };
    } else {
        L->scroll_thumb = (PuiRect){ 0, 0, 0, 0 };
    }
    hist_ensure(s);
}

/* ------------------------------------------------------------------ */
/* Input editing helpers                                               */
/* ------------------------------------------------------------------ */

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

/* ------------------------------------------------------------------ */
/* Evaluation / reset / copy                                           */
/* ------------------------------------------------------------------ */

static void set_error(BcApp *s, const char *msg)
{
    s->has_err = 1;
    snprintf(s->err, sizeof(s->err), "%.200s", msg && msg[0] ? msg : "invalid expression");
}

static void eval_current(BcApp *s, PuiApp *ui)
{
    s->input_focus = 0;
    s->has_err = 0;
    s->err[0] = '\0';
    if (s->view == BCP_VIEW_CALC) {
        CalcResult r;
        char er[240] = "";
        if (calc_eval(s->input, s->vars, s->nvars, s->ans, &r, er, sizeof(er)) != 0) {
            set_error(s, er);
            bc_layout(s, ui);
            bc_status(ui, 4.0, "Expression error: %.150s", s->err);
            pui_mark_dirty(ui);
            return;
        }
        int idx = r.assigned ? calc_find_var(s->vars, s->nvars, r.assign_name) : -1;
        if (r.assigned && idx < 0 && s->nvars >= CALC_MAX_VARS) {
            set_error(s, "too many variables (max 64)");
            bc_layout(s, ui);
            bc_status(ui, 4.0, "Expression error: %.150s", s->err);
            pui_mark_dirty(ui);
            return;
        }
        char *copy = bc_strdup(s->input);
        if (!copy) {
            set_error(s, "out of memory");
            bc_layout(s, ui);
            pui_mark_dirty(ui);
            return;
        }
        if (s->nchist == BCP_HIST_MAX) {
            free(s->chist[BCP_HIST_MAX - 1].expr);
            s->chist[BCP_HIST_MAX - 1].expr = NULL;
            s->nchist = BCP_HIST_MAX - 1;
        }
        memmove(&s->chist[1], &s->chist[0], (size_t)s->nchist * sizeof(CalcHist));
        s->chist[0].expr = copy;
        s->chist[0].value = r.value;
        s->chist[0].assigned[0] = '\0';
        if (r.assigned) snprintf(s->chist[0].assigned, sizeof(s->chist[0].assigned), "%s", r.assign_name);
        s->nchist++;
        s->csel = 0;
        s->cscroll = 0;
        s->ans = r.value;
        if (r.assigned) {
            if (idx >= 0) {
                s->vars[idx].value = r.value;
            } else if (s->nvars < CALC_MAX_VARS) {
                snprintf(s->vars[s->nvars].name, sizeof(s->vars[s->nvars].name), "%s", r.assign_name);
                s->vars[s->nvars].value = r.value;
                s->nvars++;
            }
        }
        bc_layout(s, ui);
        char num[80];
    calc_format_number_precision(r.value, s->precision, num, sizeof(num));
        if (r.assigned)
            bc_status(ui, 2.8, "Result: %s = %s", r.assign_name, num);
        else
            bc_status(ui, 2.8, "Result: %s", num);
        bc_update_status_right(s, ui);
        pui_mark_dirty(ui);
    } else {
        UResult ur;
        char er[240] = "";
        if (units_eval(s->input, &ur, er, sizeof(er)) != 0) {
            set_error(s, er);
            bc_layout(s, ui);
            bc_status(ui, 4.0, "Conversion error: %.150s", s->err);
            pui_mark_dirty(ui);
            return;
        }
        char out[120];
        units_format_result(&ur, out, sizeof(out));
        char *copy = bc_strdup(s->input);
        if (!copy) {
            set_error(s, "out of memory");
            bc_layout(s, ui);
            pui_mark_dirty(ui);
            return;
        }
        if (s->nuhist == BCP_HIST_MAX) {
            free(s->uhist[BCP_HIST_MAX - 1].expr);
            s->uhist[BCP_HIST_MAX - 1].expr = NULL;
            s->nuhist = BCP_HIST_MAX - 1;
        }
        memmove(&s->uhist[1], &s->uhist[0], (size_t)s->nuhist * sizeof(UnitHist));
        memset(&s->uhist[0], 0, sizeof(UnitHist));
        s->uhist[0].expr = copy;
        snprintf(s->uhist[0].out, sizeof(s->uhist[0].out), "%s", out);
        s->uhist[0].dim = ur.dim;
        s->uhist[0].has_unit = ur.has_unit;
        snprintf(s->uhist[0].unit, sizeof(s->uhist[0].unit), "%s", ur.unit);
        s->uhist[0].value = ur.value;
        s->uhist[0].base = ur.base;
        s->nuhist++;
        s->usel = 0;
        s->uscroll = 0;
        bc_layout(s, ui);
        bc_status(ui, 2.8, "Result: %s", out);
        bc_update_status_right(s, ui);
        pui_mark_dirty(ui);
    }
}

static void input_clear_field(BcApp *s)
{
    s->input[0] = '\0';
    s->cursor = 0;
    s->has_err = 0;
    s->err[0] = '\0';
    s->input_focus = 1;
}

static void input_set(BcApp *s, const char *text)
{
    snprintf(s->input, sizeof(s->input), "%.*s", (int)(sizeof(s->input) - 1), text ? text : "");
    s->cursor = strlen(s->input);
    s->has_err = 0;
    s->err[0] = '\0';
}

static void history_select(BcApp *s, PuiApp *ui, int idx)
{
    int count = hist_count(s);
    if (count <= 0) return;
    if (idx < 0) idx = 0;
    if (idx >= count) idx = count - 1;
    *hist_sel_ptr(s) = idx;
    s->has_err = 0;
    s->err[0] = '\0';
    hist_ensure(s);
    pui_mark_dirty(ui);
}

static void hist_load(BcApp *s, int idx)
{
    int count = hist_count(s);
    if (idx < 0 || idx >= count) return;
    const char *text = NULL;
    if (s->view == BCP_VIEW_CALC) {
        if (idx < s->nchist && s->chist[idx].expr) text = s->chist[idx].expr;
    } else {
        if (idx < s->nuhist && s->uhist[idx].expr) text = s->uhist[idx].expr;
    }
    if (!text) return;
    input_set(s, text);
    s->input_focus = 1;
}

static void reset_view(BcApp *s, PuiApp *ui)
{
    if (s->view == BCP_VIEW_CALC) {
        for (int i = 0; i < BCP_HIST_MAX; i++) {
            free(s->chist[i].expr);
            s->chist[i].expr = NULL;
            s->chist[i].assigned[0] = '\0';
        }
        s->nchist = 0;
        s->csel = -1;
        s->cscroll = 0;
        s->nvars = 0;
        s->ans = 0.0;
        input_clear_field(s);
        bc_layout(s, ui);
        bc_update_labels(s, ui);
        bc_status(ui, 2.6, "Calculator reset \xC2\xB7 variables and history cleared");
    } else {
        for (int i = 0; i < BCP_HIST_MAX; i++) {
            free(s->uhist[i].expr);
            s->uhist[i].expr = NULL;
        }
        s->nuhist = 0;
        s->usel = -1;
        s->uscroll = 0;
        input_clear_field(s);
        bc_layout(s, ui);
        bc_update_labels(s, ui);
        bc_status(ui, 2.6, "Units history cleared");
    }
    bc_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void switch_view(BcApp *s, PuiApp *ui, int view)
{
    s->view = view;
    input_clear_field(s);
    input_set(s, "");
    s->cursor = 0;
    s->has_err = 0;
    s->input_focus = 1;
    bc_layout(s, ui);
    hist_ensure(s);
    bc_update_labels(s, ui);
    bc_update_status_right(s, ui);
    if (view == BCP_VIEW_CALC)
        bc_status(ui, 2.8, "Calculator \xC2\xB7 Enter evaluates \xC2\xB7 e.g. 2^10 + sqrt(9)");
    else
        bc_status(ui, 2.8, "Units \xC2\xB7 Enter converts \xC2\xB7 e.g. 10 km to mi");
    pui_mark_dirty(ui);
}

static void clip_copy(PuiApp *ui, const char *text, const char *what)
{
    if (x11_clipboard_set(text ? text : "", text ? strlen(text) : 0) == 0)
        bc_status(ui, 2.2, "Copied %s", what);
    else
        bc_status(ui, 2.4, "Clipboard unavailable");
}

static void do_copy(BcApp *s, PuiApp *ui)
{
    if (s->view == BCP_VIEW_CALC) {
        if (s->has_err) { bc_status(ui, 2.2, "Fix the expression before copying"); return; }
        if (s->nchist <= 0 || s->csel < 0 || s->csel >= s->nchist) {
            bc_status(ui, 2.2, "No result to copy");
            return;
        }
        char num[80];
    calc_format_number_precision(s->chist[s->csel].value, s->precision, num, sizeof(num));
        clip_copy(ui, num, "result");
    } else {
        if (s->has_err) { bc_status(ui, 2.2, "Fix the conversion before copying"); return; }
        if (s->nuhist <= 0 || s->usel < 0 || s->usel >= s->nuhist) {
            bc_status(ui, 2.2, "No result to copy");
            return;
        }
        clip_copy(ui, s->uhist[s->usel].out, "conversion");
    }
}

/* ------------------------------------------------------------------ */
/* Input callbacks                                                     */
/* ------------------------------------------------------------------ */

static void cb_draw(PuiApp *ui)
{
    BcApp *s = (BcApp *)ui->user;
    if (s) bc_draw(s, ui);
}

static int pui_in_rect(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)x < r.x + r.w &&
           (float)y >= r.y && (float)y < r.y + r.h;
}

static void cb_button(PuiApp *ui, int id)
{
    BcApp *s = (BcApp *)ui->user;
    if (!s) return;
    if (id == BC_BTN_RESET) reset_view(s, ui);
    else if (id == BC_BTN_COPY) do_copy(s, ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    BcApp *s = (BcApp *)ui->user;
    if (!s) return;
    bc_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (k == 'l') { reset_view(s, ui); return; }
        if (k == 'c') { do_copy(s, ui); return; }
        if (k == 'q') { pui_close(ui); return; }
        if (k == '1') { switch_view(s, ui, BCP_VIEW_CALC); return; }
        if (k == '2') { switch_view(s, ui, BCP_VIEW_UNITS); return; }
    }
    if (keysym == XK_Escape) {
        if (s->input_focus) {
            s->input_focus = 0;
            pui_mark_dirty(ui);
            return;
        }
        input_clear_field(s);
        s->input_focus = 0;
        pui_mark_dirty(ui);
        return;
    }
    if (s->input_focus) {
        size_t qlen = strlen(s->input);
        if (s->cursor > qlen) s->cursor = qlen;
        if (keysym == XK_Return || keysym == XK_KP_Enter) { eval_current(s, ui); return; }
        if (keysym == XK_Tab) { s->input_focus = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_Left) { s->cursor = u8_prev(s->input, s->cursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Right) { s->cursor = u8_next(s->input, qlen, s->cursor); pui_mark_dirty(ui); return; }
        if (keysym == XK_Home) { s->cursor = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_End) { s->cursor = qlen; pui_mark_dirty(ui); return; }
        if (keysym == XK_Up) {
            int *sel = hist_sel_ptr(s);
            int count = hist_count(s);
            if (count > 0 && *sel < count - 1) hist_load(s, *sel + 1);
            pui_mark_dirty(ui);
            return;
        }
        if (keysym == XK_Down) {
            int *sel = hist_sel_ptr(s);
            if (*sel > 0) hist_load(s, *sel - 1);
            pui_mark_dirty(ui);
            return;
        }
        if (keysym == XK_BackSpace) {
            if (s->cursor > 0) {
                size_t prev = u8_prev(s->input, s->cursor);
                memmove(s->input + prev, s->input + s->cursor, qlen - s->cursor + 1u);
                s->cursor = prev;
                s->has_err = 0;
                pui_mark_dirty(ui);
            }
            return;
        }
        if (keysym == XK_Delete) {
            if (s->cursor < qlen) {
                size_t next = u8_next(s->input, qlen, s->cursor);
                memmove(s->input + s->cursor, s->input + next, qlen - next + 1u);
                s->has_err = 0;
                pui_mark_dirty(ui);
            }
            return;
        }
        if (ctrl) return;
        uint32_t cp = 0;
        if (keysym >= 0x20u && keysym <= 0x7Eu) cp = keysym;
        else if (keysym >= 0xA0u && keysym <= 0xFFu) cp = keysym;
        else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
        if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) {
            char enc[4];
            int n = pc_utf8_encode(cp, enc);
            if (n > 0 && qlen + (size_t)n < BCP_INPUT_MAX) {
                memmove(s->input + s->cursor + (size_t)n, s->input + s->cursor,
                        qlen - s->cursor + 1u);
                memcpy(s->input + s->cursor, enc, (size_t)n);
                s->cursor += (size_t)n;
                s->has_err = 0;
                pui_mark_dirty(ui);
            }
        }
        return;
    }

    if (keysym == '1') { switch_view(s, ui, BCP_VIEW_CALC); return; }
    if (keysym == '2') { switch_view(s, ui, BCP_VIEW_UNITS); return; }
    int count = hist_count(s);
    int *sel = hist_sel_ptr(s);
    int vis = s->L.hist_vis_rows > 0 ? s->L.hist_vis_rows : 1;
    if (count <= 0) {
        if (keysym == XK_Return || keysym == XK_KP_Enter) {
            s->input_focus = 1;
            s->cursor = strlen(s->input);
            pui_mark_dirty(ui);
        }
        return;
    }
    if (keysym == XK_Up) { history_select(s, ui, *sel - 1); return; }
    if (keysym == XK_Down) { history_select(s, ui, *sel + 1); return; }
    if (keysym == XK_PageUp) { history_select(s, ui, *sel - (vis > 1 ? vis - 1 : 1)); return; }
    if (keysym == XK_PageDown) { history_select(s, ui, *sel + (vis > 1 ? vis - 1 : 1)); return; }
    if (keysym == XK_Home) { history_select(s, ui, 0); return; }
    if (keysym == XK_End) { history_select(s, ui, count - 1); return; }
    if (keysym == XK_Return || keysym == XK_KP_Enter) {
        if (*sel >= 0 && *sel < count) {
            hist_load(s, *sel);
            pui_mark_dirty(ui);
        } else {
            s->input_focus = 1;
            s->cursor = strlen(s->input);
            pui_mark_dirty(ui);
        }
        return;
    }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    BcApp *s = (BcApp *)ui->user;
    if (!s || button != 1) return;
    if (pui_modal_active(ui)) return;
    bc_layout(s, ui);
    BcLayout *L = &s->L;
    if (!pui_in_rect(x, y, L->card)) return;

    if (pui_in_rect(x, y, L->r_calc)) { switch_view(s, ui, BCP_VIEW_CALC); return; }
    if (pui_in_rect(x, y, L->r_units)) { switch_view(s, ui, BCP_VIEW_UNITS); return; }
    if (pui_in_rect(x, y, L->input_rect)) {
        s->input_focus = 1;
        s->cursor = strlen(s->input);
        pui_mark_dirty(ui);
        return;
    }
    if (pui_in_rect(x, y, L->r_clear_input)) {
        input_clear_field(s);
        pui_mark_dirty(ui);
        return;
    }
    if (pui_in_rect(x, y, L->r_eval)) {
        eval_current(s, ui);
        return;
    }
    s->input_focus = 0;
    if (pui_in_rect(x, y, L->hist_body)) {
        int row = (int)(((float)y - L->hist_body.y) / L->hist_row_h);
        if (row >= 0 && row < L->hist_vis_rows) {
            int idx = *hist_scroll_ptr(s) + row;
            if (idx >= 0 && idx < hist_count(s)) history_select(s, ui, idx);
        }
        return;
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    BcApp *s = (BcApp *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    if (ui && ui->user) pui_mark_dirty(ui);
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    BcApp *s = (BcApp *)ui->user;
    if (!s || pui_modal_active(ui)) return;
    bc_layout(s, ui);
    BcLayout *L = &s->L;
    if (!pui_in_rect(x, y, L->main_panel)) return;
    int count = hist_count(s);
    int vis = L->hist_vis_rows > 0 ? L->hist_vis_rows : 1;
    int maxs = count > vis ? count - vis : 0;
    int *scroll = hist_scroll_ptr(s);
    *scroll += delta > 0 ? -2 : 2;
    if (*scroll < 0) *scroll = 0;
    if (*scroll > maxs) *scroll = maxs;
    if (count > 0) {
        int *sel = hist_sel_ptr(s);
        if (*sel < *scroll) *sel = *scroll;
        if (*sel >= *scroll + vis) *sel = *scroll + vis - 1;
        if (*sel >= count) *sel = count - 1;
        s->has_err = 0;
    }
    pui_mark_dirty(ui);
}

static void cb_resize(PuiApp *ui)
{
    BcApp *s = (BcApp *)ui->user;
    if (!s) return;
    bc_layout(s, ui);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* CLI / main                                                          */
/* ------------------------------------------------------------------ */

static void print_help(void)
{
    printf(
"bcpretty - expression calculator and unit converter (covers unitspretty)\n"
"\n"
"Usage:\n"
"  bcpretty [options]              GUI (starts in Calculator)\n"
"  bcpretty --eval EXPR            evaluate a Calculator expression; print one line\n"
"  bcpretty --convert EXPR         evaluate a Units conversion; print one line\n"
"\n"
"Options:\n"
"  --eval EXPR               Headless Calculator: variables start empty, ans = 0\n"
"  --rpn EXPR                Headless reverse-polish Calculator (tokens separated by spaces)\n"
"  --base N                  With --eval/--rpn: print exact-range integers in base 2..36\n"
"                            (2/8/16 use 0b/0o/0x prefixes; default 10)\n"
"  --precision N             Significant digits for decimal --eval/--rpn and\n"
"                            GUI Calculator output (1..17, default 12)\n"
"  --convert EXPR            Headless Units conversion/arithmetic\n"
"  --view calc|units         Initial GUI view (default calc)\n"
"  --expr EXPR               Initial GUI expression for the active view (evaluated)\n"
"  --theme light|dark        GUI theme (default light)\n"
"  --width N, --height N     GUI/render size (default 1100x760, minimum 900x600)\n"
"  --render OUT.png          Render the current GUI state offscreen and exit\n"
"  --version, --help         Version / this help\n"
"\n"
"Calculator:\n"
"  Numbers: decimal or scientific (1.5, .5, 5., 1e3). No hex/binary literals.\n"
"  Operators: + - * / %% (modulo) ^ (power), unary + -, parentheses.\n"
"  ^ is right-associative and binds tighter than unary minus: -2^2 = -4,\n"
"  2^3^2 = 512. Results are formatted with 12 significant digits.\n"
"  Constants: pi, e, tau, phi. ans is the previous result.\n"
"  Functions (1 argument): sqrt cbrt abs fabs ln log log2 exp sin cos tan\n"
"  asin acos atan sinh cosh tanh asinh acosh atanh floor ceil round trunc\n"
"  sign deg rad. Two arguments: atan2(y,x) pow(x,y) min(a,b) max(a,b)\n"
"  hypot(a,b). Degrees/radians are explicit: sin() takes radians; deg(x)\n"
"  converts radians to degrees, rad(x) degrees to radians.\n"
"  Assignment: name = expression, where name starts with a letter or _ and\n"
"  continues with letters, digits or _ (max 31 chars, case-sensitive).\n"
"  Reserved names (pi e tau phi ans and all functions) cannot be assigned.\n"
"  Variables live in the Variables Inspector and persist until Reset (Ctrl+L)\n"
"  or the app closes. Division/modulo by zero, domain errors, unknown names\n"
"  and non-finite results are errors.\n"
"\n"
"Units:\n"
"  Grammar: quantity ((+|-) quantity)*, optional ' to UNIT'; terms support\n"
"  scalar * / quantity and quantity * / scalar. Examples:\n"
"      10 km to mi        32 F to C        5 ft + 3 in        36 km/h to m/s\n"
"      1 GiB to MiB       1 kWh to J       2 h + 30 min        1 L to mL\n"
"  Units are single-dimension and case-sensitive; aliases are listed in the\n"
"  Inspector. Same-dimension addition/subtraction keeps the left unit and\n"
"  'to' converts. Month = 30.4375 days, year = 365.25 days; temperatures are\n"
"  affine and support conversion only (no temperature arithmetic). Compound\n"
"  units are limited to the built-in speed units (m/s, km/h, mi/h, ft/s, kn).\n"
"  Use a space between a number and its unit and before 'to'.\n"
"\n"
"GUI:\n"
"  1/2 or toolbar chips switch Calculator/Units. The expression field is\n"
"  focused at start; Enter evaluates (also the Evaluate button). Esc leaves\n"
"  the field, then clears it. Left/Right/Home/End/Backspace/Delete edit;\n"
"  Up/Down in the field load older/newer history expressions; Clear empties\n"
"  the field. Clicking history rows or Up/Down/PageUp/PageDown/Home/End selects\n"
"  them; Enter loads the selected expression and focuses the field; wheel\n"
"  scrolls (selection stays visible). Up to 20 entries are kept per view.\n"
"  Ctrl+L or Reset clears the active view's history and input; in Calculator\n"
"  it also clears variables and ans. Ctrl+C/Copy copies the selected numeric\n"
"  result or converted result line. Ctrl+Q quits. Nothing is persisted.\n"
"  Results/errors are shown in the card; errors keep history usable.\n"
"\n"
"CLI exit codes: 0 success, 1 evaluation error (stderr), 2 bad usage.\n"
"No file is read; only --render writes a PNG.\n");
}

static int parse_size_arg(const char *v, long long lo, long long hi, int *out)
{
    long long n = 0;
    if (pc_parse_i64(v, &n) != 0 || n < lo || n > hi) return -1;
    *out = (int)n;
    return 0;
}

static int parse_view_arg(const char *v)
{
    if (!strcmp(v, "calc")) return BCP_VIEW_CALC;
    if (!strcmp(v, "units")) return BCP_VIEW_UNITS;
    return -1;
}

static void app_free(BcApp *s)
{
    if (!s) return;
    for (int i = 0; i < BCP_HIST_MAX; i++) {
        free(s->chist[i].expr);
        s->chist[i].expr = NULL;
        free(s->uhist[i].expr);
        s->uhist[i].expr = NULL;
    }
}

int main(int argc, char **argv)
{
    const char *eval_expr = NULL;
    const char *rpn_expr = NULL;
    int out_base = 10;
    int precision = 12, precision_set = 0;
    const char *convert_expr = NULL;
    const char *gui_expr = NULL;
    int view = BCP_VIEW_CALC;
    int view_set = 0;
    int dark = 0;
    const char *render_out = NULL;
    int width = 1100, height = 760;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("bcpretty 1.0\n"); return 0; }
        if (!strcmp(a, "--eval") || !strcmp(a, "--rpn") || !strcmp(a, "--base") || !strcmp(a, "--precision") ||
            !strcmp(a, "--convert") || !strcmp(a, "--view") ||
            !strcmp(a, "--expr") || !strcmp(a, "--theme") || !strcmp(a, "--render") ||
            !strcmp(a, "--width") || !strcmp(a, "--height")) {
            if (i + 1 >= argc) { fprintf(stderr, "bcpretty: %s needs a value\n", a); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--eval")) eval_expr = v;
            else if (!strcmp(a, "--rpn")) rpn_expr = v;
            else if (!strcmp(a, "--base")) {
                long long bn = 0;
                if (pc_parse_i64(v, &bn) != 0 || bn < 2 || bn > 36) {
                    fprintf(stderr, "bcpretty: --base must be an integer 2..36\n"); return 2;
                }
                out_base = (int)bn;
            }
            else if (!strcmp(a, "--precision")) {
                long long pn = 0;
                if (pc_parse_i64(v, &pn) != 0 || pn < 1 || pn > 17) {
                    fprintf(stderr, "bcpretty: --precision must be an integer 1..17\n"); return 2;
                }
                precision = (int)pn;
                precision_set = 1;
            }
            else if (!strcmp(a, "--convert")) convert_expr = v;
            else if (!strcmp(a, "--expr")) {
                if (strlen(v) >= BCP_INPUT_MAX) { fprintf(stderr, "bcpretty: expression is too long\n"); return 2; }
                gui_expr = v;
            } else if (!strcmp(a, "--view")) {
                view = parse_view_arg(v);
                if (view < 0) { fprintf(stderr, "bcpretty: --view must be calc or units\n"); return 2; }
                view_set = 1;
            } else if (!strcmp(a, "--theme")) {
                if (!strcmp(v, "dark")) dark = 1;
                else if (!strcmp(v, "light")) dark = 0;
                else { fprintf(stderr, "bcpretty: --theme must be light or dark\n"); return 2; }
            } else if (!strcmp(a, "--render")) render_out = v;
            else if (!strcmp(a, "--width")) {
                if (parse_size_arg(v, 900, 8192, &width) != 0) {
                    fprintf(stderr, "bcpretty: --width must be 900..8192\n"); return 2;
                }
            } else if (!strcmp(a, "--height")) {
                if (parse_size_arg(v, 600, 8192, &height) != 0) {
                    fprintf(stderr, "bcpretty: --height must be 600..8192\n"); return 2;
                }
            }
            continue;
        }
        if (!strncmp(a, "--eval=", 7)) { eval_expr = a + 7; continue; }
        if (!strncmp(a, "--rpn=", 6)) { rpn_expr = a + 6; continue; }
        if (!strncmp(a, "--base=", 7)) {
            long long bn = 0;
            if (pc_parse_i64(a + 7, &bn) != 0 || bn < 2 || bn > 36) {
                fprintf(stderr, "bcpretty: --base must be an integer 2..36\n"); return 2;
            }
            out_base = (int)bn;
            continue;
        }
        if (!strncmp(a, "--precision=", 12)) {
            long long pn = 0;
            if (pc_parse_i64(a + 12, &pn) != 0 || pn < 1 || pn > 17) {
                fprintf(stderr, "bcpretty: --precision must be an integer 1..17\n"); return 2;
            }
            precision = (int)pn;
            precision_set = 1;
            continue;
        }
        if (!strncmp(a, "--convert=", 10)) { convert_expr = a + 10; continue; }
        if (!strncmp(a, "--expr=", 7)) {
            if (strlen(a + 7) >= BCP_INPUT_MAX) { fprintf(stderr, "bcpretty: expression is too long\n"); return 2; }
            gui_expr = a + 7;
            continue;
        }
        if (!strncmp(a, "--view=", 7)) {
            view = parse_view_arg(a + 7);
            if (view < 0) { fprintf(stderr, "bcpretty: --view must be calc or units\n"); return 2; }
            view_set = 1;
            continue;
        }
        if (!strncmp(a, "--theme=", 8)) {
            if (!strcmp(a + 8, "dark")) dark = 1;
            else if (!strcmp(a + 8, "light")) dark = 0;
            else { fprintf(stderr, "bcpretty: --theme must be light or dark\n"); return 2; }
            continue;
        }
        if (!strncmp(a, "--render=", 9)) { render_out = a + 9; continue; }
        if (!strncmp(a, "--width=", 8)) {
            if (parse_size_arg(a + 8, 900, 8192, &width) != 0) {
                fprintf(stderr, "bcpretty: --width must be 900..8192\n"); return 2;
            }
            continue;
        }
        if (!strncmp(a, "--height=", 9)) {
            if (parse_size_arg(a + 9, 600, 8192, &height) != 0) {
                fprintf(stderr, "bcpretty: --height must be 600..8192\n"); return 2;
            }
            continue;
        }
        fprintf(stderr, "bcpretty: unexpected argument %s (try --help)\n", a);
        return 2;
    }

    if ((eval_expr != NULL) + (rpn_expr != NULL) + (convert_expr != NULL) > 1) {
        fprintf(stderr, "bcpretty: choose only one of --eval, --rpn or --convert\n");
        return 2;
    }
    int headless = eval_expr != NULL || rpn_expr != NULL || convert_expr != NULL;
    if (out_base != 10 && !eval_expr && !rpn_expr) {
        fprintf(stderr, "bcpretty: --base applies only to --eval/--rpn\n");
        return 2;
    }
    if (precision_set && convert_expr) {
        fprintf(stderr, "bcpretty: --precision applies only to Calculator (--eval/--rpn/GUI)\n");
        return 2;
    }
    if (precision_set && out_base != 10) {
        fprintf(stderr, "bcpretty: --precision applies only to base-10 output\n");
        return 2;
    }
    if (headless) {
        if (gui_expr || view_set || render_out) {
            fprintf(stderr, "bcpretty: --eval/--rpn/--convert cannot be combined with --expr/--view/--render\n");
            return 2;
        }
        if (eval_expr || rpn_expr) {
            CalcResult r;
            char err[240] = "";
            int erc = rpn_expr ? calc_eval_rpn(rpn_expr, &r, err, sizeof(err)) :
                      calc_eval(eval_expr, NULL, 0, 0.0, &r, err, sizeof(err));
            if (erc != 0) {
                fprintf(stderr, "bcpretty: %s\n", err[0] ? err : "invalid expression");
                return 1;
            }
            char num[80];
            if (out_base == 10) calc_format_number_precision(r.value, precision, num, sizeof(num));
            else if (calc_format_radix(r.value, out_base, num, sizeof(num)) != 0) {
                fprintf(stderr, "bcpretty: base-%d output needs an integer in the exact double range\n", out_base);
                return 1;
            }
            printf("%s\n", num);
            return 0;
        } else {
            UResult r;
            char err[240] = "";
            if (units_eval(convert_expr, &r, err, sizeof(err)) != 0) {
                fprintf(stderr, "bcpretty: %s\n", err[0] ? err : "invalid conversion");
                return 1;
            }
            char out[120];
            units_format_result(&r, out, sizeof(out));
            printf("%s\n", out);
            return 0;
        }
    }

    BcApp *s = (BcApp *)calloc(1, sizeof(BcApp));
    if (!s) { fprintf(stderr, "bcpretty: out of memory\n"); return 1; }
    s->view = view;
    s->dark = dark;
    s->ans = 0.0;
    s->precision = precision;
    s->csel = -1;
    s->usel = -1;
    s->input_focus = 1;
    if (gui_expr) input_set(s, gui_expr);

    if (font_init(NULL) != 0) {
        fprintf(stderr, "bcpretty: could not load fonts\n");
        app_free(s); free(s);
        return 1;
    }
    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "bcpretty";
    spec.brand_glyph = "bc";
    spec.width = width;
    spec.height = height;
    spec.min_width = 900;
    spec.min_height = 600;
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
        fprintf(stderr, "bcpretty: could not initialize UI\n");
        app_free(s); free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, BC_BTN_RESET, "Reset", "Ctrl+L", PUI_BTN_NORMAL);
    pui_add_button(&ui, BC_BTN_COPY, "Copy", "Ctrl+C", PUI_BTN_PRIMARY);
    bc_layout(s, &ui);
    bc_update_labels(s, &ui);
    bc_update_status_right(s, &ui);
    if (gui_expr) {
        eval_current(s, &ui);
    } else if (s->view == BCP_VIEW_CALC) {
        bc_status(&ui, 3.0, "Enter an expression \xE2\x80\x94 e.g. 2^10 + sqrt(9) or x = 3 * 7");
    } else {
        bc_status(&ui, 3.0, "Enter a conversion \xE2\x80\x94 e.g. 10 km to mi or 32 F to C");
    }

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
