/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - searchpretty: live text/glob/regex content search with filters, preview and editpretty hand-off. */
#define _GNU_SOURCE
#include "app.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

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
static void files_cb(PuiApp *ui, const char *text);
static void size_cb(PuiApp *ui, const char *text);
static void date_cb(PuiApp *ui, const char *text);

static void run_search_now(App *s, PuiApp *ui);
static void request_live_search(App *s, PuiApp *ui);
static void refresh_after_option(App *s, PuiApp *ui);
static void preview_clear(App *s);
static void preview_load(App *s, int index);
static void ensure_sel_visible(App *s);
static void open_folder_picker(App *s, PuiApp *ui);
static void open_files_prompt(App *s, PuiApp *ui);
static void open_size_prompt(App *s, PuiApp *ui);
static void open_date_prompt(App *s, PuiApp *ui);
static void open_selected(App *s, PuiApp *ui);
static void clear_query(App *s, PuiApp *ui);
static size_t query_cursor_for_x(App *s, PuiApp *ui, int x);

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static int trim_into(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return -1;
    if (!src) src = "";
    while (*src && isspace((unsigned char)*src)) src++;
    size_t n = strlen(src);
    while (n > 0 && isspace((unsigned char)src[n - 1])) n--;
    if (n >= cap) { dst[0] = '\0'; return -1; }
    memcpy(dst, src, n);
    dst[n] = '\0';
    return 0;
}

void sp_set_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[360];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void sp_show_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title, msg ? msg : "Unknown error", "OK", 0, NULL);
}

static size_t u8_prev(const char *s, size_t pos)
{
    if (pos == 0) return 0;
    pos--;
    while (pos > 0 && ((unsigned char)s[pos] & 0xC0) == 0x80) pos--;
    return pos;
}

static size_t u8_next(const char *s, size_t len, size_t pos)
{
    if (pos >= len) return len;
    int adv = 1;
    pc_utf8_decode(s + pos, len - pos, &adv);
    if (adv < 1) adv = 1;
    if (pos + (size_t)adv > len) return len;
    return pos + (size_t)adv;
}

static int resolve_path(const char *in, char *out, size_t cap, char *err, size_t errcap)
{
    char tmp[SE_PATH_MAX * 2];
    if (trim_into(tmp, sizeof(tmp), in) != 0) {
        snprintf(err, errcap, "Path is empty or too long");
        return -1;
    }
    char expanded[SE_PATH_MAX * 2];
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
        if (snprintf(expanded, sizeof(expanded), "%s", tmp) >= (int)sizeof(expanded)) {
            snprintf(err, errcap, "Path is too long");
            return -1;
        }
    }
    char abs[SE_PATH_MAX * 2];
    if (pc_path_abs(expanded, abs, sizeof(abs)) != 0) {
        snprintf(err, errcap, "Path is too long");
        return -1;
    }
    pc_path_slashes(abs);
    char real[SE_PATH_MAX * 2];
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

void sp_update_labels(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    const char *name = s->root[0] ? pc_basename(s->root) : "no folder";
    if (!name || !name[0] || (s->root[0] && pc_path_is_root(s->root))) name = "/";
    pui_set_chip(ui, "%s", name);
    pui_set_title(ui, "searchpretty \xE2\x80\x94 %s", name);
}

void sp_update_status_right(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    char buf[240];
    if (!s->opt.query[0]) {
        snprintf(buf, sizeof(buf), "type to search");
    } else if (s->res.error[0]) {
        snprintf(buf, sizeof(buf), "search error");
    } else {
        snprintf(buf, sizeof(buf), "%d match%s in %d file%s%s",
                 s->res.count, s->res.count == 1 ? "" : "es",
                 s->res.files_matched, s->res.files_matched == 1 ? "" : "s",
                 s->res.truncated ? " \xC2\xB7 partial" : "");
    }
    pui_set_status_right(ui, "%s", buf);
}

/* ------------------------------------------------------------------ */
/* Preview                                                             */
/* ------------------------------------------------------------------ */

static void preview_clear(App *s)
{
    for (int i = 0; i < s->npv; i++) free(s->pv[i].text);
    s->npv = 0;
    s->preview_state = 0;
    s->preview_error[0] = '\0';
    s->preview_hit = -1;
}

static void preview_fail(App *s, const char *msg)
{
    preview_clear(s);
    s->preview_state = -1;
    snprintf(s->preview_error, sizeof(s->preview_error), "%s", msg);
}

static void preview_load(App *s, int index)
{
    preview_clear(s);
    if (index < 0 || index >= s->res.count) return;
    const SeHit *h = &s->res.hits[index];
    s->preview_hit = index;
    char err[256] = "";
    size_t len = 0;
    unsigned char *data = pc_read_file(h->path, SE_MAX_FILE_SIZE, &len, err, sizeof(err));
    if (!data) {
        preview_fail(s, err[0] ? err : "Cannot read the matched file");
        return;
    }
    int target = h->line > 0 ? h->line : 1;
    int first = target - SP_PREVIEW_CONTEXT;
    int last = target + SP_PREVIEW_CONTEXT;
    if (first < 1) first = 1;
    int lineno = 1;
    size_t pos = 0;
    int found = 0;
    int oom = 0;
    while (pos < len && lineno <= last) {
        const char *line = (const char *)data + pos;
        const unsigned char *nl = (const unsigned char *)memchr(line, '\n', len - pos);
        size_t lend = nl ? (size_t)(nl - (const unsigned char *)line) : (len - pos);
        size_t nextpos = nl ? pos + (size_t)(nl - (const unsigned char *)line) + 1u : len;
        if (lend > 0 && line[lend - 1] == '\r') lend--;
        if (lineno >= first) {
            int rawlen = (int)(lend > SE_MAX_LINE ? SE_MAX_LINE : lend);
            int foff = 0, flen = 0;
            if (lineno == target) {
                foff = h->match_off;
                flen = h->match_len;
                if (foff > rawlen) foff = rawlen;
                if (foff + flen > rawlen) flen = rawlen - foff;
            }
            char *txt = NULL;
            int tlen = 0, ms = 0, ml = 0, cp = 0, ce = 0;
            if (se_display_snippet(line, rawlen, foff, flen, 520, &txt, &tlen, &ms, &ml, &cp, &ce) != 0) {
                oom = 1;
                break;
            }
            if (s->npv >= SP_PREVIEW_LINES) { free(txt); break; }
            SpPvLine *pl = &s->pv[s->npv++];
            memset(pl, 0, sizeof(*pl));
            pl->lineno = lineno;
            pl->text = txt;
            pl->cut_pre = cp;
            pl->cut_post = ce;
            if (lineno == target) {
                pl->match_start = ms;
                pl->match_len = ml;
                found = 1;
            } else {
                pl->match_start = -1;
                pl->match_len = 0;
            }
        }
        if (!nl) break;
        pos = nextpos;
        lineno++;
    }
    free(data);
    if (oom) {
        preview_fail(s, "Out of memory preparing the preview");
    } else if (!found) {
        char msg[96];
        snprintf(msg, sizeof(msg), "Line %d is no longer in the file", target);
        preview_fail(s, msg);
    } else {
        s->preview_state = 1;
    }
}

/* ------------------------------------------------------------------ */
/* Search execution                                                    */
/* ------------------------------------------------------------------ */

static void ensure_sel_visible(App *s)
{
    if (s->res.count <= 0) return;
    int vis = s->L.rows_visible > 0 ? s->L.rows_visible : 1;
    if (s->sel < 0) s->sel = 0;
    if (s->sel >= s->res.count) s->sel = s->res.count - 1;
    if (s->sel < s->scroll) s->scroll = s->sel;
    if (s->sel >= s->scroll + vis) s->scroll = s->sel - vis + 1;
    int max = s->res.count > vis ? s->res.count - vis : 0;
    if (s->scroll < 0) s->scroll = 0;
    if (s->scroll > max) s->scroll = max;
}

static void clamp_result_scroll(App *s)
{
    int vis = s->L.rows_visible > 0 ? s->L.rows_visible : 1;
    int max = s->res.count > vis ? s->res.count - vis : 0;
    if (s->scroll < 0) s->scroll = 0;
    if (s->scroll > max) s->scroll = max;
    if (s->sel >= s->res.count) s->sel = s->res.count - 1;
}

static void run_search_now(App *s, PuiApp *ui)
{
    s->pending_search = 0;
    se_results_clear(&s->res);
    s->sel = -1;
    s->scroll = 0;
    preview_clear(s);
    if (s->opt.query[0] && s->root[0]) {
        char err[256] = "";
        int rc = se_search(s->root, &s->opt, &s->res, err, sizeof(err));
        if (rc != 0) {
            char ebuf[256];
            snprintf(ebuf, sizeof(ebuf), "%s", s->res.error[0] ? s->res.error :
                     (err[0] ? err : "Search failed"));
            se_results_clear(&s->res);
            snprintf(s->res.error, sizeof(s->res.error), "%s", ebuf);
        } else if (s->res.count > 0) {
            s->sel = 0;
            s->scroll = 0;
            preview_load(s, 0);
        }
    }
    if (s->res.count == 0 && s->focus == SP_FOCUS_RESULTS) s->focus = SP_FOCUS_QUERY;
    sp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void request_live_search(App *s, PuiApp *ui)
{
    if (!s->opt.query[0]) {
        s->pending_search = 0;
        se_results_clear(&s->res);
        s->sel = -1;
        s->scroll = 0;
        preview_clear(s);
        if (s->focus == SP_FOCUS_RESULTS) s->focus = SP_FOCUS_QUERY;
        sp_update_status_right(s, ui);
        pui_mark_dirty(ui);
        return;
    }
    s->pending_search = 1;
    s->search_due = pc_now_ms() + 110.0;
    pui_mark_dirty(ui);
}

static void refresh_after_option(App *s, PuiApp *ui)
{
    if (s->opt.query[0]) {
        run_search_now(s, ui);
    } else {
        s->pending_search = 0;
        sp_update_status_right(s, ui);
        pui_mark_dirty(ui);
    }
}

/* ------------------------------------------------------------------ */
/* Query editing                                                       */
/* ------------------------------------------------------------------ */

static void clear_query(App *s, PuiApp *ui)
{
    s->opt.query[0] = '\0';
    s->qcursor = 0;
    s->pending_search = 0;
    se_results_clear(&s->res);
    s->sel = -1;
    s->scroll = 0;
    preview_clear(s);
    s->focus = SP_FOCUS_QUERY;
    sp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void query_backspace(App *s, PuiApp *ui)
{
    size_t len = strlen(s->opt.query);
    if (s->qcursor == 0) return;
    size_t prev = u8_prev(s->opt.query, s->qcursor);
    memmove(s->opt.query + prev, s->opt.query + s->qcursor, len - s->qcursor + 1u);
    s->qcursor = prev;
    request_live_search(s, ui);
}

static void query_delete(App *s, PuiApp *ui)
{
    size_t len = strlen(s->opt.query);
    if (s->qcursor >= len) return;
    size_t next = u8_next(s->opt.query, len, s->qcursor);
    memmove(s->opt.query + s->qcursor, s->opt.query + next, len - next + 1u);
    request_live_search(s, ui);
}

static void query_insert_cp(App *s, PuiApp *ui, uint32_t cp)
{
    char enc[4];
    int n = pc_utf8_encode(cp, enc);
    if (n <= 0) return;
    size_t len = strlen(s->opt.query);
    if (len + (size_t)n >= SE_MAX_QUERY) {
        sp_set_status(ui, 2.2, "Query is at the maximum length (%d bytes)", SE_MAX_QUERY - 1);
        return;
    }
    if (s->qcursor > len) s->qcursor = len;
    memmove(s->opt.query + s->qcursor + (size_t)n, s->opt.query + s->qcursor,
            len - s->qcursor + 1u);
    memcpy(s->opt.query + s->qcursor, enc, (size_t)n);
    s->qcursor += (size_t)n;
    request_live_search(s, ui);
}

static size_t query_cursor_for_x(App *s, PuiApp *ui, int x)
{
    (void)ui;
    PuiRect q = s->L.query_rect;
    const char *qs = s->opt.query;
    size_t len = strlen(qs);
    float tx = q.x + 38.0f;
    float avail = q.w - 38.0f - 16.0f;
    float total = gfx_text_width(FONT_SANS, 13, qs, len, 0.0f);
    if (total > avail) return (float)x >= tx + avail * 0.5f ? len : 0;
    size_t i = 0, best = 0;
    float w = 0.0f;
    while (i < len) {
        int adv = 1;
        pc_utf8_decode(qs + i, len - i, &adv);
        if (adv < 1) adv = 1;
        if (i + (size_t)adv > len) adv = (int)(len - i);
        float cw = gfx_text_width(FONT_SANS, 13, qs + i, (size_t)adv, 0.0f);
        if ((float)x < tx + w + cw * 0.5f) break;
        w += cw;
        i += (size_t)adv;
        best = i;
    }
    return best;
}

/* ------------------------------------------------------------------ */
/* Filters and prompts                                                 */
/* ------------------------------------------------------------------ */

static void open_folder_picker(App *s, PuiApp *ui)
{
    pui_picker_open(ui, "Choose search folder", s->root[0] ? s->root : ".", PUI_PICK_DIR, "",
                    folder_pick_cb);
}

static void folder_pick_cb(PuiApp *ui, char **paths, int count)
{
    App *s = (App *)ui->user;
    if (count <= 0 || !paths || !paths[0]) return;
    char path[SE_PATH_MAX], err[256] = "";
    if (resolve_path(paths[0], path, sizeof(path), err, sizeof(err)) != 0) {
        sp_show_error(ui, "Cannot use folder", err);
        return;
    }
    if (!pc_dir_exists(path)) {
        sp_show_error(ui, "Cannot use folder", "That path is not a folder.");
        return;
    }
    snprintf(s->root, sizeof(s->root), "%s", path);
    sp_update_labels(s, ui);
    if (s->opt.query[0]) {
        run_search_now(s, ui);
        if (s->res.error[0]) sp_set_status(ui, 3.0, "Search failed: %.160s", s->res.error);
        else sp_set_status(ui, 3.0, "Searching %s: %d match%s", s->root, s->res.count,
                           s->res.count == 1 ? "" : "es");
    } else {
        sp_update_status_right(s, ui);
        sp_set_status(ui, 2.5, "Search folder: %s", s->root);
        pui_mark_dirty(ui);
    }
}

static void open_files_prompt(App *s, PuiApp *ui)
{
    pui_prompt_open(ui, "File name filter", s->opt.file_glob,
                    "Globs like *.c;*.h (spaces/semicolons separate; empty = all files) \xC2\xB7 Esc cancels",
                    files_cb);
}

static void files_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    char buf[SE_MAX_FILTER];
    if (trim_into(buf, sizeof(buf), text) != 0) {
        sp_show_error(ui, "Invalid file filter", "The filter is too long.");
        return;
    }
    char err[256] = "";
    if (se_validate_file_filter(buf, !s->opt.case_sensitive, err, sizeof(err)) != 0) {
        sp_show_error(ui, "Invalid file filter", err);
        return;
    }
    snprintf(s->opt.file_glob, sizeof(s->opt.file_glob), "%s", buf);
    refresh_after_option(s, ui);
    sp_set_status(ui, 2.5, buf[0] ? "File filter: %s" : "File filter cleared", buf[0] ? buf : "");
}

static void open_size_prompt(App *s, PuiApp *ui)
{
    pui_prompt_open(ui, "Size filter", s->size_input,
                    "min:max with b/k/m/g/t suffixes (e.g. 1k:2m, :500k) \xC2\xB7 empty clears \xC2\xB7 Esc cancels",
                    size_cb);
}

static void size_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    char buf[80];
    if (trim_into(buf, sizeof(buf), text) != 0) {
        sp_show_error(ui, "Invalid size filter", "The size filter is too long.");
        return;
    }
    int hmin = 0, hmax = 0;
    unsigned long long mn = 0, mx = 0;
    char err[256] = "";
    if (se_parse_size_range(buf, &hmin, &mn, &hmax, &mx, err, sizeof(err)) != 0) {
        sp_show_error(ui, "Invalid size filter", err);
        return;
    }
    s->opt.has_min_size = hmin;
    s->opt.min_size = mn;
    s->opt.has_max_size = hmax;
    s->opt.max_size = mx;
    snprintf(s->size_input, sizeof(s->size_input), "%s", buf);
    refresh_after_option(s, ui);
    sp_set_status(ui, 2.5, buf[0] ? "Size filter: %s" : "Size filter cleared", buf[0] ? buf : "");
}

static void open_date_prompt(App *s, PuiApp *ui)
{
    pui_prompt_open(ui, "Modified-date filter", s->date_input,
                    "7d, 24h, 30m, 1w or after:YYYY-MM-DD / before:YYYY-MM-DD \xC2\xB7 empty clears \xC2\xB7 Esc cancels",
                    date_cb);
}

static void date_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    char buf[80];
    if (trim_into(buf, sizeof(buf), text) != 0) {
        sp_show_error(ui, "Invalid date filter", "The date filter is too long.");
        return;
    }
    SeOptions tmp = s->opt;
    char err[256] = "";
    if (se_parse_date_filter(buf, &tmp, err, sizeof(err)) != 0) {
        sp_show_error(ui, "Invalid date filter", err);
        return;
    }
    s->opt.date_kind = tmp.date_kind;
    s->opt.age_seconds = tmp.age_seconds;
    s->opt.year = tmp.year;
    s->opt.month = tmp.month;
    s->opt.day = tmp.day;
    snprintf(s->date_input, sizeof(s->date_input), "%s", buf);
    refresh_after_option(s, ui);
    sp_set_status(ui, 2.5, buf[0] ? "Date filter: %s" : "Date filter cleared", buf[0] ? buf : "");
}

/* ------------------------------------------------------------------ */
/* Open in editpretty                                                  */
/* ------------------------------------------------------------------ */

static int path_exec(const char *path)
{
    return path && path[0] && access(path, X_OK) == 0;
}

static int find_editpretty(App *s, char *out, size_t cap)
{
    const char *env = getenv("PRETTY_EDITPRETTY");
    if (env && path_exec(env)) {
        if (strlen(env) >= cap) return -1;
        snprintf(out, cap, "%s", env);
        return 0;
    }
    const char *dir = s->exe_dir[0] ? s->exe_dir : ".";
    const char *names[] = { "editpretty.exe", "editpretty" };
    char cand[SE_PATH_MAX * 2];
    for (size_t i = 0; i < 2; i++) {
        snprintf(cand, sizeof(cand), "%s/%s", dir, names[i]);
        if (path_exec(cand)) {
            if (strlen(cand) >= cap) return -1;
            snprintf(out, cap, "%s", cand);
            return 0;
        }
    }
    for (size_t i = 0; i < 2; i++) {
        snprintf(cand, sizeof(cand), "%s/../editpretty/%s", dir, names[i]);
        if (path_exec(cand)) {
            if (strlen(cand) >= cap) return -1;
            snprintf(out, cap, "%s", cand);
            return 0;
        }
    }
    return -1;
}

static void open_selected(App *s, PuiApp *ui)
{
    if (s->sel < 0 || s->sel >= s->res.count) {
        sp_set_status(ui, 2.2, "Select a match first");
        return;
    }
    const SeHit *h = &s->res.hits[s->sel];
    char ed[SE_PATH_MAX * 2];
    if (find_editpretty(s, ed, sizeof(ed)) != 0) {
        sp_show_error(ui, "Cannot find editpretty",
                      "Keep editpretty next to searchpretty (or in ../editpretty), or set "
                      "PRETTY_EDITPRETTY to the editpretty executable path.");
        return;
    }
    if (access(h->path, R_OK) != 0) {
        sp_show_error(ui, "Cannot open in editpretty", "The matched file is no longer readable.");
        return;
    }
    char linebuf[32];
    snprintf(linebuf, sizeof(linebuf), "%d", h->line > 0 ? h->line : 1);
    char *args[10];
    int n = 0;
    args[n++] = ed;
    args[n++] = "--line";
    args[n++] = linebuf;
    args[n++] = "--theme";
    args[n++] = s->dark ? "dark" : "light";
    args[n++] = (char *)h->path;
    args[n] = NULL;
    if (s->child_pid > 0) {
        int st;
        waitpid(s->child_pid, &st, WNOHANG);
        s->child_pid = 0;
    }
    pid_t pid = fork();
    if (pid == 0) {
        execv(ed, args);
        _exit(127);
    }
    if (pid < 0) {
        sp_show_error(ui, "Cannot launch editpretty", strerror(errno));
        return;
    }
    s->child_pid = (int)pid;
    sp_set_status(ui, 3.5, "Opened %s:%d in editpretty", h->rel, h->line);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Input                                                               */
/* ------------------------------------------------------------------ */

static void move_selection(App *s, PuiApp *ui, int dir, int amount)
{
    if (s->res.count <= 0) return;
    int sel = s->sel < 0 ? 0 : s->sel;
    if (dir > 0) sel += amount;
    else sel -= amount;
    if (sel < 0) sel = 0;
    if (sel >= s->res.count) sel = s->res.count - 1;
    if (sel != s->sel) {
        s->sel = sel;
        ensure_sel_visible(s);
        preview_load(s, sel);
        pui_mark_dirty(ui);
    } else {
        ensure_sel_visible(s);
    }
}

static void key_results(App *s, PuiApp *ui, unsigned int keysym)
{
    int page = s->L.rows_visible > 1 ? s->L.rows_visible - 1 : 1;
    switch (keysym) {
    case XK_Up: move_selection(s, ui, -1, 1); return;
    case XK_Down: move_selection(s, ui, 1, 1); return;
    case XK_PageUp: move_selection(s, ui, -1, page); return;
    case XK_PageDown: move_selection(s, ui, 1, page); return;
    case XK_Home:
        if (s->res.count > 0 && s->sel != 0) {
            s->sel = 0; ensure_sel_visible(s); preview_load(s, 0); pui_mark_dirty(ui);
        }
        return;
    case XK_End:
        if (s->res.count > 0 && s->sel != s->res.count - 1) {
            s->sel = s->res.count - 1; ensure_sel_visible(s); preview_load(s, s->sel); pui_mark_dirty(ui);
        }
        return;
    default:
        break;
    }
    if (keysym == XK_Left) {
        s->focus = SP_FOCUS_QUERY;
        pui_mark_dirty(ui);
        return;
    }
    if (keysym == XK_BackSpace) {
        s->focus = SP_FOCUS_QUERY;
        s->qcursor = strlen(s->opt.query);
        query_backspace(s, ui);
        return;
    }
    if (keysym == XK_Tab) {
        s->focus = SP_FOCUS_QUERY;
        pui_mark_dirty(ui);
        return;
    }
    if (keysym == XK_Escape) {
        s->focus = SP_FOCUS_QUERY;
        pui_mark_dirty(ui);
        return;
    }
    if (keysym == XK_Return || keysym == XK_KP_Enter) {
        open_selected(s, ui);
        return;
    }
    if (keysym >= 0x20u && !(keysym >= 0x7Fu && keysym <= 0x9Fu) && keysym != 0xFFFFu) {
        uint32_t cp = 0;
        if (keysym >= 0x20u && keysym <= 0xFFu) cp = keysym;
        else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
        if (cp >= 0x20u && cp <= 0x10FFFFu) {
            s->focus = SP_FOCUS_QUERY;
            s->qcursor = strlen(s->opt.query);
            query_insert_cp(s, ui, cp);
        }
    }
}

static void key_query(App *s, PuiApp *ui, unsigned int keysym)
{
    size_t len = strlen(s->opt.query);
    if (keysym == XK_Left) {
        s->qcursor = u8_prev(s->opt.query, s->qcursor);
        pui_mark_dirty(ui);
        return;
    }
    if (keysym == XK_Right) {
        s->qcursor = u8_next(s->opt.query, len, s->qcursor);
        pui_mark_dirty(ui);
        return;
    }
    if (keysym == XK_Home) { s->qcursor = 0; pui_mark_dirty(ui); return; }
    if (keysym == XK_End) { s->qcursor = len; pui_mark_dirty(ui); return; }
    if (keysym == XK_BackSpace) { query_backspace(s, ui); return; }
    if (keysym == XK_Delete) { query_delete(s, ui); return; }
    if (keysym == XK_Down) {
        if (s->res.count > 0) { s->focus = SP_FOCUS_RESULTS; ensure_sel_visible(s); pui_mark_dirty(ui); }
        return;
    }
    uint32_t cp = 0;
    if (keysym >= 0x20u && keysym <= 0xFFu) cp = keysym;
    else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
    if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) query_insert_cp(s, ui, cp);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    App *s = (App *)ui->user;
    if (!s) return;
    sp_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (keysym == XK_Return || keysym == XK_KP_Enter) { open_selected(s, ui); return; }
        switch (k) {
        case 'o': open_folder_picker(s, ui); break;
        case 'r':
            if (!s->opt.query[0]) { sp_set_status(ui, 2.2, "Type a query to search"); break; }
            run_search_now(s, ui);
            if (s->res.error[0]) sp_set_status(ui, 3.0, "Search failed: %.160s", s->res.error);
            else sp_set_status(ui, 2.5, "Rescanned: %d match%s in %d file%s", s->res.count,
                               s->res.count == 1 ? "" : "es", s->res.files_matched,
                               s->res.files_matched == 1 ? "" : "s");
            break;
        case 'e': open_selected(s, ui); break;
        case 'l': s->focus = SP_FOCUS_QUERY; pui_mark_dirty(ui); break;
        case 'u': clear_query(s, ui); break;
        case 'q': pui_close(ui); break;
        default: break;
        }
        return;
    }

    if (keysym == XK_Tab) {
        if (s->focus == SP_FOCUS_QUERY) {
            if (s->res.count > 0) {
                s->focus = SP_FOCUS_RESULTS;
                ensure_sel_visible(s);
                pui_mark_dirty(ui);
            } else {
                sp_set_status(ui, 1.8, "No matches to browse");
            }
        } else {
            s->focus = SP_FOCUS_QUERY;
            pui_mark_dirty(ui);
        }
        return;
    }
    if (keysym == XK_Escape) {
        if (s->focus == SP_FOCUS_RESULTS) {
            s->focus = SP_FOCUS_QUERY;
            pui_mark_dirty(ui);
        } else if (s->opt.query[0]) {
            clear_query(s, ui);
            sp_set_status(ui, 1.8, "Query cleared");
        }
        return;
    }
    if (keysym == XK_Return || keysym == XK_KP_Enter) {
        if (s->focus == SP_FOCUS_QUERY) {
            run_search_now(s, ui);
            if (s->res.error[0]) {
                sp_set_status(ui, 3.0, "Search failed: %.160s", s->res.error);
            } else if (s->res.count > 0) {
                s->focus = SP_FOCUS_RESULTS;
                ensure_sel_visible(s);
                sp_set_status(ui, 2.2, "%d match%s in %d file%s", s->res.count,
                              s->res.count == 1 ? "" : "es", s->res.files_matched,
                              s->res.files_matched == 1 ? "" : "s");
            } else {
                sp_set_status(ui, 2.5, "No matches");
            }
            pui_mark_dirty(ui);
        } else {
            open_selected(s, ui);
        }
        return;
    }
    if (s->focus == SP_FOCUS_RESULTS) {
        if (keysym == XK_Up || keysym == XK_Down || keysym == XK_PageUp ||
            keysym == XK_PageDown || keysym == XK_Home || keysym == XK_End) {
            key_results(s, ui, keysym);
            return;
        }
        key_results(s, ui, keysym);
        return;
    }
    if (s->focus == SP_FOCUS_QUERY) {
        if (keysym == XK_Up) return;
        key_query(s, ui, keysym);
    }
}

static void cb_tick(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return;
    if (s->child_pid > 0) {
        int st;
        pid_t r = waitpid(s->child_pid, &st, WNOHANG);
        if (r == s->child_pid || r < 0) s->child_pid = 0;
    }
    if (s->pending_search && pc_now_ms() >= s->search_due) {
        s->pending_search = 0;
        run_search_now(s, ui);
    }
}

static void cb_draw(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (s) sp_draw(s, ui);
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    App *s = (App *)ui->user;
    if (!s || button != 1) return;
    sp_layout(s, ui);
    PuiRect card = s->L.card;
    if ((float)x < card.x || (float)x >= card.x + card.w ||
        (float)y < card.y || (float)y >= card.y + card.h) return;

    struct { PuiRect r; int act; } tb[] = {
        { s->L.r_text, 1 }, { s->L.r_glob, 2 }, { s->L.r_regex, 3 }, { s->L.r_case, 4 },
        { s->L.r_files, 5 }, { s->L.r_size, 6 }, { s->L.r_date, 7 }, { s->L.r_reset, 8 }
    };
    for (size_t i = 0; i < sizeof(tb) / sizeof(tb[0]); i++) {
        if ((float)x < tb[i].r.x || (float)x >= tb[i].r.x + tb[i].r.w ||
            (float)y < tb[i].r.y || (float)y >= tb[i].r.y + tb[i].r.h) continue;
        switch (tb[i].act) {
        case 1: s->opt.mode = SE_MODE_TEXT; refresh_after_option(s, ui); break;
        case 2: s->opt.mode = SE_MODE_GLOB; refresh_after_option(s, ui); break;
        case 3: s->opt.mode = SE_MODE_REGEX; refresh_after_option(s, ui); break;
        case 4: s->opt.case_sensitive = !s->opt.case_sensitive; refresh_after_option(s, ui); break;
        case 5: open_files_prompt(s, ui); break;
        case 6: open_size_prompt(s, ui); break;
        case 7: open_date_prompt(s, ui); break;
        case 8:
            se_clear_filters(&s->opt);
            s->size_input[0] = '\0';
            s->date_input[0] = '\0';
            refresh_after_option(s, ui);
            sp_set_status(ui, 2.5, "Filters cleared");
            break;
        default: break;
        }
        return;
    }
    if ((float)y >= card.y + 10.0f && (float)y < card.y + 40.0f) return;

    if ((float)x >= s->L.query_rect.x && (float)x < s->L.query_rect.x + s->L.query_rect.w &&
        (float)y >= s->L.query_rect.y && (float)y < s->L.query_rect.y + s->L.query_rect.h) {
        s->focus = SP_FOCUS_QUERY;
        s->qcursor = query_cursor_for_x(s, ui, x);
        pui_mark_dirty(ui);
        return;
    }

    PuiRect rp = s->L.results_panel;
    if ((float)x >= rp.x && (float)x < rp.x + rp.w && (float)y >= rp.y && (float)y < rp.y + rp.h) {
        if ((float)y >= s->L.list_y && s->res.count > 0) {
            int j = (int)(((float)y - s->L.list_y) / SP_ROW_H);
            int idx = s->scroll + j;
            if (j >= 0 && j < s->L.rows_visible && idx >= 0 && idx < s->res.count) {
                double now = pc_now_ms();
                int dbl = (s->last_click_idx == idx && now - s->last_click_ms < 450.0);
                s->last_click_ms = now;
                s->last_click_idx = idx;
                s->focus = SP_FOCUS_RESULTS;
                if (idx != s->sel) {
                    s->sel = idx;
                    preview_load(s, idx);
                }
                ensure_sel_visible(s);
                if (dbl) open_selected(s, ui);
                pui_mark_dirty(ui);
            }
        }
        return;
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
    if (!s) return;
    sp_layout(s, ui);
    PuiRect rp = s->L.results_panel;
    if ((float)x < rp.x || (float)x >= rp.x + rp.w || (float)y < rp.y || (float)y >= rp.y + rp.h)
        return;
    if (s->res.count <= s->L.rows_visible) return;
    s->scroll += delta > 0 ? -3 : 3;
    clamp_result_scroll(s);
    pui_mark_dirty(ui);
}

static void cb_resize(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return;
    sp_layout(s, ui);
    clamp_result_scroll(s);
    if (s->sel >= 0) ensure_sel_visible(s);
    pui_mark_dirty(ui);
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
    if (id == SP_BTN_FOLDER) open_folder_picker(s, ui);
    else if (id == SP_BTN_RESCAN) {
        if (!s->opt.query[0]) sp_set_status(ui, 2.2, "Type a query to search");
        else {
            run_search_now(s, ui);
            if (s->res.error[0]) sp_set_status(ui, 3.0, "Search failed: %.160s", s->res.error);
            else sp_set_status(ui, 2.5, "Rescanned: %d match%s in %d file%s", s->res.count,
                               s->res.count == 1 ? "" : "es", s->res.files_matched,
                               s->res.files_matched == 1 ? "" : "s");
        }
    } else if (id == SP_BTN_OPEN) {
        open_selected(s, ui);
    }
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

static void compute_exe_dir(const char *argv0, char *out, size_t cap)
{
    if (!argv0 || !argv0[0]) { snprintf(out, cap, "."); return; }
    char tmp[SE_PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", argv0);
    for (char *p = tmp; *p; p++) if (*p == '\\') *p = '/';
    char *slash = strrchr(tmp, '/');
    if (!slash) { snprintf(out, cap, "."); return; }
    if (slash == tmp) slash[1] = '\0';
    else *slash = '\0';
    snprintf(out, cap, "%s", tmp);
}

static void print_help(void)
{
    printf(
"searchpretty - live text/glob/regex search with file filters and context preview\n"
"\n"
"Usage:\n"
"  searchpretty [options] [folder]\n"
"\n"
"Options:\n"
"  --query TEXT          Initial query (default: empty, type to search)\n"
"  --mode text|glob|regex  Search mode (default: text)\n"
"  --case                Start with case-sensitive matching\n"
"  --files GLOB          File-name globs separated by spaces/semicolons (e.g. *.c;*.h)\n"
"  --size MIN:MAX        File size filter with b/k/m/g/t suffixes (e.g. 1k:2m)\n"
"  --date FILTER         7d/24h/30m/1w, after:YYYY-MM-DD or before:YYYY-MM-DD\n"
"  --theme light|dark    Start theme (default: light)\n"
"  --width N             Window width (default: 1320, minimum 940)\n"
"  --height N            Window height (default: 860, minimum 620)\n"
"  --render OUT.png      Render offscreen to a PNG and exit\n"
"  --version             Print the version\n"
"  --help                Show this help\n"
"\n"
"Keys:\n"
"  Type                  Edit the query; live results refresh shortly after each change\n"
"  Enter                 Search now (query focus) / open selected match in editpretty (results)\n"
"  Tab, Down, Left       Move focus between the query and the results\n"
"  Up/Down/PgUp/PgDn/Home/End  Select results (and update the context preview)\n"
"  Esc                   Clear the query (query focus) / return to the query (results)\n"
"  Ctrl+O or Folder      Choose the folder to search\n"
"  Ctrl+R or Rescan      Search the folder again\n"
"  Ctrl+E or Ctrl+Enter  Open the selected match in editpretty at that line\n"
"  Ctrl+L / Ctrl+U       Focus query / clear the query\n"
"  Ctrl+Q                Quit           F2 / Ctrl+T toggles the theme\n"
"\n"
"Toolbar: Text/Glob/Regex choose content matching; Case toggles case sensitivity\n"
"(also for file globs); Files/Size/Date prompt for filters; Reset clears filters.\n"
"\n"
"Text matches substrings; Glob matches whole lines (*, ?, [...], \\ escapes); Regex\n"
"supports literals, ., ^, $, [...] classes, \\d \\w \\s (and negated/uppercase),\n"
"groups, (?:...), alternation | and quantifiers * + ? {m,n}. Unbounded repeats of\n"
"empty-matching expressions are rejected. Matching is byte-oriented with ASCII\n"
"case folding; regexes have a 300,000-step budget per line.\n"
"\n"
"Limits: searches at most %d files, 2 MB per file, 8192 bytes of each line, %d\n"
"results, and stops after roughly 1.5 seconds; hits beyond these caps show as\n"
"\"partial\". Skips .git/.hg/.svn/.bzr folders, symlinks, binary files (NUL bytes)\n"
"and files above 2 MB. Opens results in editpretty at the line using --line;\n"
"set PRETTY_EDITPRETTY (or keep editpretty in ../editpretty) to locate it.\n",
           SE_MAX_FILES, SE_MAX_RESULTS);
}

int main(int argc, char **argv)
{
    const char *folder_arg = NULL;
    const char *query_arg = "";
    const char *mode_arg = "text";
    const char *files_arg = "";
    const char *size_arg = "";
    const char *date_arg = "";
    const char *render_out = NULL;
    const char *theme_arg = "light";
    int case_arg = 0;
    int width = 1320, height = 860;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("searchpretty 1.0\n"); return 0; }
        if (!strcmp(a, "--case")) { case_arg = 1; continue; }
        const char **slot = NULL;
        if (!strcmp(a, "--query") || !strcmp(a, "-q")) slot = &query_arg;
        else if (!strcmp(a, "--mode")) slot = &mode_arg;
        else if (!strcmp(a, "--files")) slot = &files_arg;
        else if (!strcmp(a, "--size")) slot = &size_arg;
        else if (!strcmp(a, "--date")) slot = &date_arg;
        else if (!strcmp(a, "--theme")) slot = &theme_arg;
        else if (!strcmp(a, "--render")) slot = &render_out;
        if (slot) {
            if (i + 1 >= argc) { fprintf(stderr, "searchpretty: %s needs a value\n", a); return 2; }
            *slot = argv[++i];
            continue;
        }
        if (!strcmp(a, "--width") || !strcmp(a, "--height")) {
            if (i + 1 >= argc) { fprintf(stderr, "searchpretty: %s needs a value\n", a); return 2; }
            long long v = 0;
            if (pc_parse_i64(argv[++i], &v) != 0) {
                fprintf(stderr, "searchpretty: %s needs an integer\n", a);
                return 2;
            }
            if (!strcmp(a, "--width")) {
                if (v < 940 || v > 8192) { fprintf(stderr, "searchpretty: --width must be 940..8192\n"); return 2; }
                width = (int)v;
            } else {
                if (v < 620 || v > 8192) { fprintf(stderr, "searchpretty: --height must be 620..8192\n"); return 2; }
                height = (int)v;
            }
            continue;
        }
        if (a[0] == '-' && a[1]) {
            fprintf(stderr, "searchpretty: unknown option %s (try --help)\n", a);
            return 2;
        }
        if (folder_arg) {
            fprintf(stderr, "searchpretty: only one search folder is supported\n");
            return 2;
        }
        folder_arg = a;
    }
    if (strcmp(theme_arg, "light") != 0 && strcmp(theme_arg, "dark") != 0) {
        fprintf(stderr, "searchpretty: --theme must be light or dark\n");
        return 2;
    }
    int mode = SE_MODE_TEXT;
    if (!strcmp(mode_arg, "text")) mode = SE_MODE_TEXT;
    else if (!strcmp(mode_arg, "glob")) mode = SE_MODE_GLOB;
    else if (!strcmp(mode_arg, "regex")) mode = SE_MODE_REGEX;
    else { fprintf(stderr, "searchpretty: --mode must be text, glob or regex\n"); return 2; }
    if (strlen(query_arg) >= SE_MAX_QUERY) {
        fprintf(stderr, "searchpretty: --query is too long (max %d bytes)\n", SE_MAX_QUERY - 1);
        return 2;
    }
    if (!folder_arg) folder_arg = ".";
    char root[SE_PATH_MAX], err[256] = "";
    if (resolve_path(folder_arg, root, sizeof(root), err, sizeof(err)) != 0) {
        fprintf(stderr, "searchpretty: %s\n", err);
        return 2;
    }
    if (!pc_dir_exists(root)) {
        fprintf(stderr, "searchpretty: search folder was not found: %s\n", folder_arg);
        return 1;
    }

    SeOptions opt;
    memset(&opt, 0, sizeof(opt));
    snprintf(opt.query, sizeof(opt.query), "%s", query_arg);
    opt.mode = mode;
    opt.case_sensitive = case_arg;
    char size_input[80] = "", date_input[80] = "";
    char files_tmp[SE_MAX_FILTER];
    if (trim_into(files_tmp, sizeof(files_tmp), files_arg) != 0) {
        fprintf(stderr, "searchpretty: --files is too long\n");
        return 2;
    }
    if (se_validate_file_filter(files_tmp, !opt.case_sensitive, err, sizeof(err)) != 0) {
        fprintf(stderr, "searchpretty: invalid --files: %s\n", err);
        return 2;
    }
    snprintf(opt.file_glob, sizeof(opt.file_glob), "%s", files_tmp);
    if (trim_into(size_input, sizeof(size_input), size_arg) != 0) {
        fprintf(stderr, "searchpretty: --size is too long\n");
        return 2;
    }
    if (se_parse_size_range(size_input, &opt.has_min_size, &opt.min_size,
                           &opt.has_max_size, &opt.max_size, err, sizeof(err)) != 0) {
        fprintf(stderr, "searchpretty: invalid --size: %s\n", err);
        return 2;
    }
    if (trim_into(date_input, sizeof(date_input), date_arg) != 0) {
        fprintf(stderr, "searchpretty: --date is too long\n");
        return 2;
    }
    if (se_parse_date_filter(date_input, &opt, err, sizeof(err)) != 0) {
        fprintf(stderr, "searchpretty: invalid --date: %s\n", err);
        return 2;
    }

    if (font_init(NULL) != 0) {
        fprintf(stderr, "searchpretty: could not load fonts (looked in Ubuntu/DejaVu and Windows system font folders)\n");
        return 1;
    }
    App *s = (App *)calloc(1, sizeof(App));
    if (!s) { font_shutdown(); return 1; }
    snprintf(s->root, sizeof(s->root), "%s", root);
    s->opt = opt;
    snprintf(s->size_input, sizeof(s->size_input), "%s", size_input);
    snprintf(s->date_input, sizeof(s->date_input), "%s", date_input);
    s->sel = -1;
    s->qcursor = strlen(s->opt.query);
    s->focus = SP_FOCUS_QUERY;
    s->dark = !strcmp(theme_arg, "dark");
    s->preview_hit = -1;
    s->last_click_idx = -1;
    compute_exe_dir(argv[0], s->exe_dir, sizeof(s->exe_dir));

    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "searchpretty";
    spec.brand_glyph = "sr";
    spec.width = width;
    spec.height = height;
    spec.min_width = 940;
    spec.min_height = 620;
    spec.dark = s->dark;
    spec.tick_ms = 60;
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
        fprintf(stderr, "searchpretty: could not initialize UI\n");
        free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, SP_BTN_FOLDER, "Folder", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, SP_BTN_RESCAN, "Rescan", "Ctrl+R", PUI_BTN_NORMAL);
    pui_add_button(&ui, SP_BTN_OPEN, "Open", "Ctrl+E", PUI_BTN_PRIMARY);

    sp_update_labels(s, &ui);
    sp_update_status_right(s, &ui);
    if (s->opt.query[0]) {
        run_search_now(s, &ui);
        if (s->res.error[0]) sp_set_status(&ui, 4.0, "Search error: %.160s", s->res.error);
        else if (s->res.count == 0) sp_set_status(&ui, 3.0, "No matches in %s", s->root);
        else sp_set_status(&ui, 4.0, "%d match%s in %d file%s \xC2\xB7 Enter opens in editpretty",
                           s->res.count, s->res.count == 1 ? "" : "es",
                           s->res.files_matched, s->res.files_matched == 1 ? "" : "s");
    } else {
        sp_set_status(&ui, 4.0, "Type to search %s \xC2\xB7 Ctrl+O changes folder \xC2\xB7 Tab browses results", s->root);
    }
    pui_mark_dirty(&ui);

    int rc = 0;
    if (render_out) rc = pui_render_png(&ui, render_out) == 0 ? 0 : 1;
    else rc = pui_run(&ui);

    pui_app_shutdown(&ui);
    se_results_clear(&s->res);
    preview_clear(s);
    free(s);
    font_shutdown();
    return rc;
}
