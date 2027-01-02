/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - checksumpretty: state, layout, progressive hashing/verification job,
 * input callbacks, file pickers/prompts and CLI. Drawing is in draw.c. */
#define _GNU_SOURCE
#include "app.h"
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

#define XK_BackSpace 0xFF08u
#define XK_Return    0xFF0Du
#define XK_Escape    0xFF1Bu
#define XK_Home      0xFF50u
#define XK_Up        0xFF52u
#define XK_Down      0xFF54u
#define XK_PageUp    0xFF55u
#define XK_PageDown  0xFF56u
#define XK_End       0xFF57u
#define XK_F5        0xFFC2u
#define XK_KP_Enter  0xFF8Du

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static void cb_tick(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);

static void open_manifest_cb(PuiApp *ui, char **paths, int count);
static void add_files_cb(PuiApp *ui, char **paths, int count);
static void add_folder_cb(PuiApp *ui, char **paths, int count);
static void save_prompt_cb(PuiApp *ui, const char *text);

static void do_open_picker(ChkApp *s, PuiApp *ui);
static void do_save_prompt(ChkApp *s, PuiApp *ui);
static void do_cancel_job(ChkApp *s, PuiApp *ui);
static void do_clear(ChkApp *s, PuiApp *ui);

void chk_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void chk_show_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title ? title : "Error", msg ? msg : "Unknown error", "OK", 0, NULL);
}

void chk_app_update_labels(ChkApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    char name[300];
    if (s->manifest_path[0]) {
        const char *b = pc_basename(s->manifest_path);
        snprintf(name, sizeof(name), "%.250s", (b && b[0]) ? b : s->manifest_path);
    } else {
        snprintf(name, sizeof(name), "checksums");
    }
    pui_set_chip(ui, "%s", name);
    pui_set_title(ui, "checksumpretty \xE2\x80\x94 %s", name);
}

void chk_app_update_status_right(ChkApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    int mc = 0, mm = 0, mi = 0, me = 0, mh = 0, mp = 0;
    chk_list_summary(&s->list, &mc, &mm, &mi, &me, &mh, &mp);
    if (s->job_mode == CHK_JOB_HASH) {
        pui_set_status_right(ui, "hashing \xC2\xB7 %d file%s", s->list.n, s->list.n == 1 ? "" : "s");
        return;
    }
    if (s->job_mode == CHK_JOB_VERIFY) {
        pui_set_status_right(ui, "verifying \xC2\xB7 %d file%s", s->list.n, s->list.n == 1 ? "" : "s");
        return;
    }
    int issues = mm + mi + me;
    if (mc == 0 && issues == 0 && mh == 0) {
        pui_set_status_right(ui, "%d file%s \xC2\xB7 %s", s->list.n, s->list.n == 1 ? "" : "s",
                             chk_algo_name(s->algo));
        return;
    }
    if (issues > 0) {
        pui_set_status_right(ui, "%d OK \xC2\xB7 %d failed \xC2\xB7 %d missing",
                             mc, mm + me, mi);
    } else if (mc > 0) {
        pui_set_status_right(ui, "%d OK \xC2\xB7 %d file%s", mc, s->list.n,
                             s->list.n == 1 ? "" : "s");
    } else {
        pui_set_status_right(ui, "%d hashed \xC2\xB7 %s", mh, chk_algo_name(s->algo));
    }
}

void chk_app_ensure_visible(ChkApp *s)
{
    if (!s || s->list.n == 0) {
        if (s) { s->sel = -1; s->scroll_row = 0; }
        return;
    }
    if (s->sel < 0) s->sel = 0;
    if (s->sel >= s->list.n) s->sel = s->list.n - 1;
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    if (s->sel < s->scroll_row) s->scroll_row = s->sel;
    if (s->sel >= s->scroll_row + vis) s->scroll_row = s->sel - vis + 1;
    int maxs = s->list.n > vis ? s->list.n - vis : 0;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
}

void chk_app_layout(ChkApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    ChkLayout *L = &s->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    L->card = (PuiRect){ cx, cy, cw, ch };

    struct { PuiRect *r; float w; } btns[] = {
        { &L->r_add_files, 86.0f }, { &L->r_add_folder, 92.0f }, { &L->r_hash, 62.0f },
        { &L->r_verify, 68.0f }, { &L->r_algo, 116.0f }, { &L->r_clear, 56.0f }
    };
    float x = cx + 12.0f;
    float ty = cy + 10.0f;
    for (size_t i = 0; i < sizeof(btns) / sizeof(btns[0]); i++) {
        *btns[i].r = (PuiRect){ x, ty, btns[i].w, 28.0f };
        x += btns[i].w + 5.0f;
    }

    L->info_bar = (PuiRect){ cx + 12.0f, cy + 46.0f, cw - 24.0f, 24.0f };
    L->progress_rect = (PuiRect){ cx + cw - 12.0f - 210.0f, cy + 54.0f, 150.0f, 8.0f };

    float top = cy + 82.0f;
    float bottom = cy + ch - 14.0f;
    float ph = bottom - top;
    if (ph < 120.0f) ph = 120.0f;
    float iw = cw >= 1120.0f ? 300.0f : 250.0f;
    float lw = cw - 24.0f - iw - 10.0f;
    if (lw < 320.0f) {
        lw = 320.0f;
        iw = cw - 24.0f - lw - 10.0f;
        if (iw < 180.0f) iw = 180.0f;
    }
    L->list_panel = (PuiRect){ cx + 12.0f, top, lw, ph };
    L->insp_panel = (PuiRect){ L->list_panel.x + lw + 10.0f, top, iw, ph };
    L->list_header = (PuiRect){ L->list_panel.x + 10.0f, L->list_panel.y + 10.0f,
                                L->list_panel.w - 20.0f, 28.0f };
    float avail = L->list_panel.w - 20.0f - 10.0f; /* scrollbar strip on the right */
    L->gap = 10.0f;
    L->status_w = 82.0f;
    L->size_w = 78.0f;
    L->digest_w = avail > 700.0f ? 250.0f : 180.0f;
    L->path_w = avail - L->status_w - L->size_w - L->digest_w - L->gap * 3.0f;
    if (L->path_w < 120.0f) {
        L->digest_w -= 120.0f - L->path_w;
        if (L->digest_w < 80.0f) L->digest_w = 80.0f;
        L->path_w = avail - L->status_w - L->size_w - L->digest_w - L->gap * 3.0f;
    }
    L->col_status_x = L->list_header.x;
    L->col_path_x = L->col_status_x + L->status_w + L->gap;
    L->col_size_x = L->col_path_x + L->path_w + L->gap;
    L->col_digest_x = L->col_size_x + L->size_w + L->gap;
    L->row_h = 28.0f;
    float body_y = L->list_header.y + L->list_header.h + 4.0f;
    float body_h = L->list_panel.y + L->list_panel.h - 10.0f - body_y;
    if (body_h < 28.0f) body_h = 28.0f;
    L->list_body = (PuiRect){ L->list_header.x, body_y, avail, body_h };
    int vis = (int)(body_h / L->row_h);
    if (vis < 1) vis = 1;
    L->visible_rows = vis;
    int maxs = s->list.n > vis ? s->list.n - vis : 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    if (s->scroll_row < 0) s->scroll_row = 0;
    L->vscroll_track = (PuiRect){ L->list_panel.x + L->list_panel.w - 16.0f, L->list_header.y,
                                  8.0f, L->list_header.h + 4.0f + body_h };
    float track_h = L->list_header.h + 4.0f + body_h;
    if (s->list.n > vis) {
        float th = track_h * (float)vis / (float)s->list.n;
        if (th < 26.0f) th = 26.0f;
        if (th > track_h) th = track_h;
        float frac = maxs > 0 ? (float)s->scroll_row / (float)maxs : 0.0f;
        L->vscroll_thumb = (PuiRect){ L->vscroll_track.x, L->vscroll_track.y + (track_h - th) * frac,
                                      6.0f, th };
    } else {
        L->vscroll_thumb = (PuiRect){ 0, 0, 0, 0 };
    }
}

static void apply_scroll_y(ChkApp *s, int y)
{
    ChkLayout *L = &s->L;
    int vis = L->visible_rows > 0 ? L->visible_rows : 1;
    int maxs = s->list.n > vis ? s->list.n - vis : 0;
    float travel = L->vscroll_track.h - L->vscroll_thumb.h;
    if (travel < 1.0f || maxs <= 0) { s->scroll_row = 0; return; }
    float pos = (float)y - L->vscroll_track.y - (float)s->vscroll_grab;
    if (pos < 0.0f) pos = 0.0f;
    if (pos > travel) pos = travel;
    s->scroll_row = (int)(pos / travel * (float)maxs + 0.5f);
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
}

/* ------------------------------------------------------------------ */
/* Progressive hashing / verification job                              */
/* ------------------------------------------------------------------ */

static void job_finish(ChkApp *s, PuiApp *ui)
{
    int mode = s->job_mode;
    s->job_mode = CHK_JOB_NONE;
    s->job_index = 0;
    if (s->job_fp) { fclose(s->job_fp); s->job_fp = NULL; }
    int mc = 0, mm = 0, mi = 0, me = 0, mh = 0, mp = 0;
    chk_list_summary(&s->list, &mc, &mm, &mi, &me, &mh, &mp);
    int n = s->list.n;
    if (mode == CHK_JOB_HASH) {
        if (mm + mi + me > 0)
            chk_status(ui, 4.5, "Hashed %d: %d OK, %d mismatch, %d missing, %d errors",
                       n, mc, mm, mi, me);
        else
            chk_status(ui, 2.8, "Hashed %d file%s", n, n == 1 ? "" : "s");
    } else if (mode == CHK_JOB_VERIFY) {
        if (mm + mi + me == 0 && s->job_reused > 0)
            chk_status(ui, 4.0, "Verified %d file%s: all match (%d unchanged reused)",
                       n, n == 1 ? "" : "s", s->job_reused);
        else if (mm + mi + me == 0)
            chk_status(ui, 3.0, "Verified %d file%s: all match", n, n == 1 ? "" : "s");
        else if (s->job_reused > 0)
            chk_status(ui, 4.5, "Verify: %d OK, %d mismatch, %d missing, %d errors (%d unchanged reused)",
                       mc, mm, mi, me, s->job_reused);
        else
            chk_status(ui, 4.5, "Verify: %d OK, %d mismatch, %d missing, %d errors",
                       mc, mm, mi, me);
    }
    chk_app_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

void chk_app_start_job(ChkApp *s, PuiApp *ui, int mode)
{
    if (!s || s->job_mode != CHK_JOB_NONE) return;
    if (s->list.n <= 0) {
        chk_status(ui, 2.2, mode == CHK_JOB_VERIFY ? "Nothing to verify" : "No files to hash");
        return;
    }
    s->job_mode = mode;
    s->job_index = 0;
    s->job_reused = 0;
    s->job_fp = NULL;
    s->job_total = 0;
    s->job_done = 0;
    for (int i = 0; i < s->list.n; i++) {
        ChkEntry *e = &s->list.v[i];
        e->reused = 0;
        if (mode == CHK_JOB_VERIFY) {
            int want = s->algo;
            if (e->expected[0] && e->expected_algo >= CHK_MD5 && e->expected_algo <= CHK_SHA512)
                want = e->expected_algo;
            /* Incremental verify: unchanged files keep their previous digest
               and judgment; changed/new/missing files take the normal path. */
            if (chk_entry_reuse_if_unchanged(e, want)) {
                s->job_reused++;
                continue;
            }
        }
        e->actual[0] = '\0';
        e->actual_algo = -1;
        e->error[0] = '\0';
        e->status = CHK_PENDING;
        if (e->exists) s->job_total += e->size;
    }
    chk_app_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

void chk_app_job_step(ChkApp *s, PuiApp *ui)
{
    if (!s || s->job_mode == CHK_JOB_NONE) return;
    double t0 = pc_now_ms();
    int guard = 0;
    while (s->job_mode != CHK_JOB_NONE && pc_now_ms() - t0 < 12.0 && guard++ < 500) {
        if (!s->job_fp) {
            if (s->job_index >= s->list.n) { job_finish(s, ui); break; }
            ChkEntry *e = &s->list.v[s->job_index];
            if (e->reused) { s->job_index++; continue; }
            FILE *fp = fopen(e->path, "rb");
            if (!fp) {
                int er = errno;
                char msg[160];
                snprintf(msg, sizeof(msg), "%s", strerror(er));
                struct stat st;
                int ex = (stat(e->path, &st) == 0);
                if (!ex) chk_entry_apply_missing(e, msg);
                else chk_entry_apply_error(e, msg, ex);
                s->job_index++;
                continue;
            }
            struct stat st;
            if (fstat(fileno(fp), &st) != 0 || !S_ISREG(st.st_mode)) {
                fclose(fp);
                chk_entry_apply_error(e, "not a regular file", 1);
                s->job_index++;
                continue;
            }
            e->size = (uint64_t)st.st_size;
            e->mtime = (int64_t)st.st_mtime;
            e->exists = 1;
            e->error[0] = '\0';
            e->actual[0] = '\0';
            e->actual_algo = -1;
            e->status = CHK_HASHING;
            int algo = s->algo;
            if (s->job_mode == CHK_JOB_VERIFY && e->expected[0] &&
                e->expected_algo >= CHK_MD5 && e->expected_algo <= CHK_SHA512)
                algo = e->expected_algo;
            s->job_cur_algo = algo;
            chk_hash_init(&s->job_hash, algo);
            s->job_fp = fp;
        }
        ChkEntry *e = &s->list.v[s->job_index];
        size_t n = fread(s->job_buf, 1, sizeof(s->job_buf), s->job_fp);
        if (n > 0) {
            chk_hash_update(&s->job_hash, s->job_buf, n);
            s->job_done += n;
        }
        if (n < sizeof(s->job_buf)) {
            int ferr = ferror(s->job_fp);
            fclose(s->job_fp);
            s->job_fp = NULL;
            if (ferr) {
                chk_entry_apply_error(e, "read error", 1);
            } else {
                char hex[129];
                if (chk_hash_final(&s->job_hash, hex) == 0)
                    chk_entry_apply_actual(e, s->job_cur_algo, hex);
                else
                    chk_entry_apply_error(e, "hash failed", 1);
            }
            s->job_index++;
        }
    }
    if (s->job_mode != CHK_JOB_NONE && s->job_index >= s->list.n && !s->job_fp)
        job_finish(s, ui);
    chk_app_layout(s, ui);
    chk_app_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void do_cancel_job(ChkApp *s, PuiApp *ui)
{
    if (s->job_mode == CHK_JOB_NONE) return;
    if (s->job_fp) { fclose(s->job_fp); s->job_fp = NULL; }
    for (int i = 0; i < s->list.n; i++) {
        if (s->list.v[i].status == CHK_HASHING) {
            s->list.v[i].actual[0] = '\0';
            s->list.v[i].actual_algo = -1;
            s->list.v[i].status = CHK_PENDING;
        }
    }
    s->job_mode = CHK_JOB_NONE;
    chk_status(ui, 2.2, "Cancelled");
    chk_app_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Pickers, prompts and actions                                        */
/* ------------------------------------------------------------------ */

static void start_dir_for(const ChkApp *s, char *out, size_t cap)
{
    if (s->manifest_path[0]) pc_dirname(s->manifest_path, out, cap);
    else snprintf(out, cap, ".");
    if (!out[0]) snprintf(out, cap, ".");
}

static void do_open_picker(ChkApp *s, PuiApp *ui)
{
    if (s->job_mode != CHK_JOB_NONE) { chk_status(ui, 2.0, "Wait for the current job to finish"); return; }
    char dir[CHK_APP_PATH_MAX];
    start_dir_for(s, dir, sizeof(dir));
    pui_picker_open(ui, "Open checksum manifest", dir, PUI_PICK_OPEN, "", open_manifest_cb);
}

static void do_save_prompt(ChkApp *s, PuiApp *ui)
{
    if (s->job_mode != CHK_JOB_NONE) { chk_status(ui, 2.0, "Wait for the current job to finish"); return; }
    if (s->list.n <= 0) { chk_status(ui, 2.2, "No entries to save"); return; }
    char initial[CHK_APP_PATH_MAX];
    snprintf(initial, sizeof(initial), "%s", s->manifest_path[0] ? s->manifest_path : "checksums.sha256");
    pui_prompt_open(ui, "Save checksum manifest", initial,
                    "Manifest path (GNU-style <hex>  <path> lines)", save_prompt_cb);
}

static void save_prompt_cb(PuiApp *ui, const char *text)
{
    ChkApp *s = (ChkApp *)ui->user;
    if (!s) return;
    char err[300] = "";
    if (chk_manifest_write(&s->list, text, err, sizeof(err)) != 0) {
        chk_show_error(ui, "Cannot save manifest", err[0] ? err : "The manifest could not be written.");
        return;
    }
    char full[CHK_APP_PATH_MAX], e2[160] = "";
    if (chk_resolve_path(text, full, sizeof(full), e2, sizeof(e2)) == 0)
        snprintf(s->manifest_path, sizeof(s->manifest_path), "%s", full);
    chk_app_update_labels(s, ui);
    chk_status(ui, 3.0, "Saved manifest %s", text);
    pui_mark_dirty(ui);
}

static void open_manifest_cb(PuiApp *ui, char **paths, int count)
{
    ChkApp *s = (ChkApp *)ui->user;
    if (!s || count <= 0 || !paths || !paths[0] || s->job_mode != CHK_JOB_NONE) return;
    ChkList nl;
    chk_list_init(&nl);
    char err[300] = "";
    if (chk_manifest_load(&nl, paths[0], err, sizeof(err)) != 0) {
        chk_list_free(&nl);
        chk_show_error(ui, "Cannot open manifest", err[0] ? err : "The manifest could not be read.");
        return;
    }
    chk_list_free(&s->list);
    s->list = nl;
    char full[CHK_APP_PATH_MAX];
    char e2[160] = "";
    if (chk_resolve_path(paths[0], full, sizeof(full), e2, sizeof(e2)) == 0)
        snprintf(s->manifest_path, sizeof(s->manifest_path), "%s", full);
    else
        snprintf(s->manifest_path, sizeof(s->manifest_path), "%s", paths[0]);
    if (s->list.n > 0 && s->list.v[0].expected_algo >= CHK_MD5 && s->list.v[0].expected_algo <= CHK_SHA512)
        s->algo = s->list.v[0].expected_algo;
    s->sel = s->list.n > 0 ? 0 : -1;
    s->scroll_row = 0;
    chk_app_layout(s, ui);
    if (s->list.n > 0) chk_app_start_job(s, ui, CHK_JOB_VERIFY);
    chk_app_update_labels(s, ui);
    chk_app_update_status_right(s, ui);
    chk_status(ui, 3.0, "Opened manifest \xC2\xB7 %d entr%s", s->list.n, s->list.n == 1 ? "y" : "ies");
    pui_mark_dirty(ui);
}

static void add_files_cb(PuiApp *ui, char **paths, int count)
{
    ChkApp *s = (ChkApp *)ui->user;
    if (!s || count <= 0 || !paths || s->job_mode != CHK_JOB_NONE) return;
    int before = s->list.n;
    char err[300] = "";
    for (int i = 0; i < count; i++) {
        if (chk_list_add_file(&s->list, paths[i], err, sizeof(err)) != 0) {
            chk_show_error(ui, "Cannot add file", err[0] ? err : "The file could not be added.");
            break;
        }
    }
    int added = s->list.n - before;
    if (added > 0) {
        if (s->sel < 0) s->sel = before;
        chk_app_layout(s, ui);
        chk_app_ensure_visible(s);
        chk_app_start_job(s, ui, CHK_JOB_HASH);
        chk_status(ui, 2.5, "Added %d file%s", added, added == 1 ? "" : "s");
    } else {
        chk_status(ui, 2.2, "No new files added");
    }
    chk_app_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void add_folder_cb(PuiApp *ui, char **paths, int count)
{
    ChkApp *s = (ChkApp *)ui->user;
    if (!s || count <= 0 || !paths || !paths[0] || s->job_mode != CHK_JOB_NONE) return;
    int before = s->list.n;
    int added = 0;
    char err[300] = "";
    if (chk_list_add_target(&s->list, paths[0], &added, err, sizeof(err)) != 0) {
        chk_show_error(ui, "Cannot add folder", err[0] ? err : "The folder could not be scanned.");
        chk_app_update_status_right(s, ui);
        pui_mark_dirty(ui);
        return;
    }
    if (s->list.n > before && s->sel < 0) s->sel = before;
    if (added > 0) {
        chk_app_layout(s, ui);
        chk_app_ensure_visible(s);
        chk_app_start_job(s, ui, CHK_JOB_HASH);
        chk_status(ui, 2.8, "Added %d file%s from folder", added, added == 1 ? "" : "s");
    } else {
        chk_status(ui, 2.2, "No new files found in folder");
    }
    chk_app_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void do_clear(ChkApp *s, PuiApp *ui)
{
    if (s->job_mode != CHK_JOB_NONE) { chk_status(ui, 2.0, "Wait for the current job to finish"); return; }
    chk_list_clear(&s->list);
    s->manifest_path[0] = '\0';
    s->sel = -1;
    s->scroll_row = 0;
    chk_app_layout(s, ui);
    chk_app_update_labels(s, ui);
    chk_app_update_status_right(s, ui);
    chk_status(ui, 2.2, "Cleared list");
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Input callbacks                                                     */
/* ------------------------------------------------------------------ */

static void cb_draw(PuiApp *ui)
{
    ChkApp *s = (ChkApp *)ui->user;
    if (s) chk_app_draw(s, ui);
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    ChkApp *s = (ChkApp *)ui->user;
    if (!s) return;
    chk_app_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (k == 'o') do_open_picker(s, ui);
        else if (k == 's') do_save_prompt(s, ui);
        else if (k == 'r') {
            if (s->job_mode == CHK_JOB_NONE) chk_app_start_job(s, ui, CHK_JOB_VERIFY);
        } else if (k == 'h') {
            if (s->job_mode == CHK_JOB_NONE) chk_app_start_job(s, ui, CHK_JOB_HASH);
        } else if (k == 'q') pui_close(ui);
        return;
    }
    if (keysym == XK_Escape) {
        if (s->job_mode != CHK_JOB_NONE) do_cancel_job(s, ui);
        return;
    }
    if (keysym == XK_F5) {
        if (s->job_mode == CHK_JOB_NONE) chk_app_start_job(s, ui, CHK_JOB_VERIFY);
        return;
    }
    if (s->list.n <= 0) return;
    int old = s->sel;
    if (keysym == XK_Up) { if (s->sel > 0) s->sel--; }
    else if (keysym == XK_Down) { if (s->sel < s->list.n - 1) s->sel++; }
    else if (keysym == XK_PageUp) {
        int page = s->L.visible_rows > 1 ? s->L.visible_rows - 1 : 1;
        s->sel -= page;
        if (s->sel < 0) s->sel = 0;
    } else if (keysym == XK_PageDown) {
        int page = s->L.visible_rows > 1 ? s->L.visible_rows - 1 : 1;
        s->sel += page;
        if (s->sel >= s->list.n) s->sel = s->list.n - 1;
    } else if (keysym == XK_Home) {
        s->sel = 0;
    } else if (keysym == XK_End) {
        s->sel = s->list.n - 1;
    }
    if (s->sel != old) {
        chk_app_ensure_visible(s);
        pui_mark_dirty(ui);
    }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    ChkApp *s = (ChkApp *)ui->user;
    if (!s || button != 1) return;
    if (pui_modal_active(ui)) return;
    chk_app_layout(s, ui);
    ChkLayout *L = &s->L;
    if ((float)x < L->card.x || (float)x >= L->card.x + L->card.w ||
        (float)y < L->card.y || (float)y >= L->card.y + L->card.h) return;

    struct { PuiRect r; int act; } btns[] = {
        { L->r_add_files, 1 }, { L->r_add_folder, 2 }, { L->r_hash, 3 },
        { L->r_verify, 4 }, { L->r_algo, 5 }, { L->r_clear, 6 }
    };
    for (size_t i = 0; i < sizeof(btns) / sizeof(btns[0]); i++) {
        PuiRect r = btns[i].r;
        if ((float)x >= r.x && (float)x < r.x + r.w && (float)y >= r.y && (float)y < r.y + r.h) {
            switch (btns[i].act) {
            case 1: {
                if (s->job_mode != CHK_JOB_NONE) { chk_status(ui, 2.0, "Wait for the current job to finish"); break; }
                char dir[CHK_APP_PATH_MAX];
                start_dir_for(s, dir, sizeof(dir));
                pui_picker_open(ui, "Add files", dir, PUI_PICK_MULTI, "", add_files_cb);
                break;
            }
            case 2: {
                if (s->job_mode != CHK_JOB_NONE) { chk_status(ui, 2.0, "Wait for the current job to finish"); break; }
                char dir[CHK_APP_PATH_MAX];
                start_dir_for(s, dir, sizeof(dir));
                pui_picker_open(ui, "Add folder (recursive)", dir, PUI_PICK_DIR, "", add_folder_cb);
                break;
            }
            case 3:
                if (s->job_mode == CHK_JOB_NONE) {
                    if (s->list.n <= 0) chk_status(ui, 2.2, "No files to hash");
                    else chk_app_start_job(s, ui, CHK_JOB_HASH);
                } else chk_status(ui, 2.0, "Busy");
                break;
            case 4:
                if (s->job_mode == CHK_JOB_NONE) {
                    if (s->list.n <= 0) chk_status(ui, 2.2, "Nothing to verify");
                    else chk_app_start_job(s, ui, CHK_JOB_VERIFY);
                } else chk_status(ui, 2.0, "Busy");
                break;
            case 5:
                s->algo = (s->algo + 1) % 4;
                chk_status(ui, 2.2, "Algorithm: %s", chk_algo_name(s->algo));
                chk_app_update_status_right(s, ui);
                pui_mark_dirty(ui);
                break;
            case 6: do_clear(s, ui); break;
            default: break;
            }
            return;
        }
    }

    if ((float)x < L->list_panel.x || (float)x >= L->list_panel.x + L->list_panel.w ||
        (float)y < L->list_panel.y || (float)y >= L->list_panel.y + L->list_panel.h) return;

    /* Scrollbar. */
    if ((float)x >= L->vscroll_track.x - 2.0f && (float)x <= L->vscroll_track.x + 10.0f &&
        (float)y >= L->vscroll_track.y && (float)y < L->vscroll_track.y + L->vscroll_track.h) {
        if (L->vscroll_thumb.h > 0.0f) {
            s->drag_mode = CHK_DRAG_VSCROLL;
            if ((float)y >= L->vscroll_thumb.y && (float)y < L->vscroll_thumb.y + L->vscroll_thumb.h)
                s->vscroll_grab = (double)((float)y - L->vscroll_thumb.y);
            else
                s->vscroll_grab = (double)(L->vscroll_thumb.h * 0.5f);
            apply_scroll_y(s, y);
            pui_mark_dirty(ui);
        }
        return;
    }

    if ((float)x >= L->list_body.x && (float)x < L->list_body.x + L->list_body.w &&
        (float)y >= L->list_body.y && (float)y < L->list_body.y + L->list_body.h) {
        int row = (int)(((float)y - L->list_body.y) / L->row_h);
        int idx = s->scroll_row + row;
        if (row >= 0 && row < L->visible_rows && idx >= 0 && idx < s->list.n) {
            s->sel = idx;
            s->last_click_ms = pc_now_ms();
            s->last_click_row = idx;
            pui_mark_dirty(ui);
        }
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    ChkApp *s = (ChkApp *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    if (s->drag_mode == CHK_DRAG_VSCROLL) {
        chk_app_layout(s, ui);
        apply_scroll_y(s, y);
    }
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    ChkApp *s = (ChkApp *)ui->user;
    if (!s) return;
    if (s->drag_mode != CHK_DRAG_NONE) {
        s->drag_mode = CHK_DRAG_NONE;
        pui_mark_dirty(ui);
    }
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    ChkApp *s = (ChkApp *)ui->user;
    if (!s || pui_modal_active(ui)) return;
    chk_app_layout(s, ui);
    ChkLayout *L = &s->L;
    if ((float)x < L->list_panel.x || (float)x >= L->list_panel.x + L->list_panel.w ||
        (float)y < L->list_panel.y || (float)y >= L->list_panel.y + L->list_panel.h) return;
    int vis = L->visible_rows > 0 ? L->visible_rows : 1;
    int maxs = s->list.n > vis ? s->list.n - vis : 0;
    s->scroll_row += delta > 0 ? -3 : 3;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    pui_mark_dirty(ui);
}

static void cb_resize(PuiApp *ui)
{
    ChkApp *s = (ChkApp *)ui->user;
    if (!s) return;
    chk_app_layout(s, ui);
    chk_app_ensure_visible(s);
    pui_mark_dirty(ui);
}

static void cb_tick(PuiApp *ui)
{
    ChkApp *s = (ChkApp *)ui->user;
    if (!s) return;
    if (s->job_mode != CHK_JOB_NONE) chk_app_job_step(s, ui);
}

static void cb_button(PuiApp *ui, int id)
{
    ChkApp *s = (ChkApp *)ui->user;
    if (!s) return;
    if (id == CHK_BTN_OPEN) do_open_picker(s, ui);
    else if (id == CHK_BTN_SAVE) do_save_prompt(s, ui);
    else if (id == CHK_BTN_VERIFY) {
        if (s->job_mode == CHK_JOB_NONE) {
            if (s->list.n <= 0) chk_status(ui, 2.2, "Nothing to verify");
            else chk_app_start_job(s, ui, CHK_JOB_VERIFY);
        } else chk_status(ui, 2.0, "Busy");
    }
}

/* ------------------------------------------------------------------ */
/* CLI / main                                                          */
/* ------------------------------------------------------------------ */

static void app_free(ChkApp *s)
{
    if (!s) return;
    if (s->job_fp) { fclose(s->job_fp); s->job_fp = NULL; }
    chk_list_free(&s->list);
}

static void print_help(void)
{
    printf(
"checksumpretty - hash files/folders, save/load checksum manifests, verify copies\n"
"\n"
"Usage:\n"
"  checksumpretty [options] [file|folder ...]          GUI: add and hash entries\n"
"  checksumpretty --check MANIFEST [options]           GUI: load manifest and verify entries\n"
"  checksumpretty --write-manifest OUT [--algo NAME] file|folder ...\n"
"  checksumpretty --verify-manifest MANIFEST           headless verify (stdout lines)\n"
"\n"
"Options:\n"
"  --algo md5|sha1|sha256|sha512   Algorithm for new hashing (default sha256)\n"
"  --check MANIFEST                Open GUI with manifest entries and auto-verify\n"
"  --write-manifest OUT            Hash inputs, write manifest, print it, exit 0\n"
"  --verify-manifest MANIFEST      Verify manifest headlessly; exit 0 iff all match\n"
"                                  GUI Verify reuses cached digests for unchanged\n"
"                                  files (same regular-file size and mtime) and only\n"
"                                  rehashes new, changed, deleted or other-algo entries.\n"
"  --theme light|dark              Start theme (default light)\n"
"  --width N, --height N           Window/render size (default 1280x840, minimum 940x620)\n"
"  --render OUT.png                Render current state offscreen and exit\n"
"  --version, --help               Version / this help\n"
"\n"
"Manifest format: GNU-style one line per file: <hex digest>  <path>. MD5/SHA-1/\n"
"SHA-256/SHA-512 are detected per line by digest length (32/40/64/128 hex). A\n"
"space-star (\" *path\") binary marker, CRLF, blank lines and # comments are\n"
"accepted on load. Relative paths are stored/loaded relative to the manifest's\n"
"folder when possible. GNU escaped filenames are supported: a leading backslash\n"
"marks paths whose backslash/newline/CR bytes are written as \\\\, \\n and \\r.\n"
"\n"
"GUI keys and mouse:\n"
"  Click row / Up/Down / PageUp/PageDown / Home/End   Select entry\n"
"  Wheel / scrollbar drag                             Scroll list\n"
"  Toolbar: Add files (multi-pick), Add folder (recursive regular files,\n"
"  symlinks skipped), Hash, Verify, Algorithm cycle, Clear\n"
"  Topbar: Open manifest (Ctrl+O), Save manifest (Ctrl+S), Verify (Ctrl+R/F5)\n"
"  Escape while busy          Cancel the hashing/verification job\n"
"  Ctrl+Q or window close     Quit\n"
"\n"
"Adding files/folders starts hashing automatically. Verify hashes with each\n"
"manifest entry's algorithm when an expected digest exists, otherwise with the\n"
"selected algorithm. Hash uses the selected algorithm. Save writes each entry's\n"
"computed digest (or its loaded expected digest when not rehashed) relative to\n"
"the manifest's folder. Limits: 20,000 entries, manifests up to 16 MiB.\n");
}

static int parse_size_arg(const char *v, long long lo, long long hi, int *out)
{
    long long n = 0;
    if (pc_parse_i64(v, &n) != 0 || n < lo || n > hi) return -1;
    *out = (int)n;
    return 0;
}

int main(int argc, char **argv)
{
    const char *theme_arg = "light";
    const char *render_out = NULL;
    const char *check_path = NULL;
    const char *write_path = NULL;
    const char *verify_path = NULL;
    int mode_flags = 0;
    int width = 1280, height = 840;
    int algo = CHK_SHA256;
    char **paths = NULL;
    int npaths = 0, cappaths = 0;
    int rc = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); rc = 0; goto done_args; }
        if (!strcmp(a, "--version")) { printf("checksumpretty 1.0\n"); rc = 0; goto done_args; }
        if (!strcmp(a, "--algo") || !strcmp(a, "--check") || !strcmp(a, "--write-manifest") ||
            !strcmp(a, "--verify-manifest") || !strcmp(a, "--theme") || !strcmp(a, "--render") ||
            !strcmp(a, "--width") || !strcmp(a, "--height")) {
            if (i + 1 >= argc) { fprintf(stderr, "checksumpretty: %s needs a value\n", a); rc = 2; goto done_args; }
            const char *v = argv[++i];
            if (!strcmp(a, "--algo")) {
                algo = chk_algo_from_name(v);
                if (algo < 0) { fprintf(stderr, "checksumpretty: unknown algorithm '%s'\n", v); rc = 2; goto done_args; }
            } else if (!strcmp(a, "--check")) {
                if (check_path || write_path || verify_path) { fprintf(stderr, "checksumpretty: choose one mode\n"); rc = 2; goto done_args; }
                check_path = v; mode_flags++;
            } else if (!strcmp(a, "--write-manifest")) {
                if (check_path || write_path || verify_path) { fprintf(stderr, "checksumpretty: choose one mode\n"); rc = 2; goto done_args; }
                write_path = v; mode_flags++;
            } else if (!strcmp(a, "--verify-manifest")) {
                if (check_path || write_path || verify_path) { fprintf(stderr, "checksumpretty: choose one mode\n"); rc = 2; goto done_args; }
                verify_path = v; mode_flags++;
            } else if (!strcmp(a, "--theme")) theme_arg = v;
            else if (!strcmp(a, "--render")) render_out = v;
            else if (!strcmp(a, "--width")) {
                if (parse_size_arg(v, 940, 8192, &width) != 0) { fprintf(stderr, "checksumpretty: --width must be 940..8192\n"); rc = 2; goto done_args; }
            } else if (!strcmp(a, "--height")) {
                if (parse_size_arg(v, 620, 8192, &height) != 0) { fprintf(stderr, "checksumpretty: --height must be 620..8192\n"); rc = 2; goto done_args; }
            }
            continue;
        }
        if (!strncmp(a, "--algo=", 7)) {
            algo = chk_algo_from_name(a + 7);
            if (algo < 0) { fprintf(stderr, "checksumpretty: unknown algorithm '%s'\n", a + 7); rc = 2; goto done_args; }
            continue;
        }
        if (!strncmp(a, "--check=", 8)) {
            if (check_path || write_path || verify_path) { fprintf(stderr, "checksumpretty: choose one mode\n"); rc = 2; goto done_args; }
            check_path = a + 8; mode_flags++; continue;
        }
        if (!strncmp(a, "--write-manifest=", 17)) {
            if (check_path || write_path || verify_path) { fprintf(stderr, "checksumpretty: choose one mode\n"); rc = 2; goto done_args; }
            write_path = a + 17; mode_flags++; continue;
        }
        if (!strncmp(a, "--verify-manifest=", 18)) {
            if (check_path || write_path || verify_path) { fprintf(stderr, "checksumpretty: choose one mode\n"); rc = 2; goto done_args; }
            verify_path = a + 18; mode_flags++; continue;
        }
        if (!strncmp(a, "--theme=", 8)) { theme_arg = a + 8; continue; }
        if (!strncmp(a, "--render=", 9)) { render_out = a + 9; continue; }
        if (!strncmp(a, "--width=", 8)) {
            if (parse_size_arg(a + 8, 940, 8192, &width) != 0) { fprintf(stderr, "checksumpretty: --width must be 940..8192\n"); rc = 2; goto done_args; }
            continue;
        }
        if (!strncmp(a, "--height=", 9)) {
            if (parse_size_arg(a + 9, 620, 8192, &height) != 0) { fprintf(stderr, "checksumpretty: --height must be 620..8192\n"); rc = 2; goto done_args; }
            continue;
        }
        if (!strcmp(a, "--")) {
            for (i++; i < argc; i++) {
                if (npaths >= 4096) { fprintf(stderr, "checksumpretty: too many input paths\n"); rc = 2; goto done_args; }
                if (npaths == cappaths) {
                    int ncap = cappaths ? cappaths * 2 : 16;
                    char **np = (char **)realloc(paths, sizeof(char *) * (size_t)ncap);
                    if (!np) { fprintf(stderr, "checksumpretty: out of memory\n"); rc = 1; goto done_args; }
                    paths = np; cappaths = ncap;
                }
                paths[npaths++] = argv[i];
            }
            break;
        }
        if (a[0] == '-' && a[1]) { fprintf(stderr, "checksumpretty: unknown option %s (try --help)\n", a); rc = 2; goto done_args; }
        if (npaths >= 4096) { fprintf(stderr, "checksumpretty: too many input paths\n"); rc = 2; goto done_args; }
        if (npaths == cappaths) {
            int ncap = cappaths ? cappaths * 2 : 16;
            char **np = (char **)realloc(paths, sizeof(char *) * (size_t)ncap);
            if (!np) { fprintf(stderr, "checksumpretty: out of memory\n"); rc = 1; goto done_args; }
            paths = np; cappaths = ncap;
        }
        paths[npaths++] = argv[i];
    }
    if (strcmp(theme_arg, "light") != 0 && strcmp(theme_arg, "dark") != 0) {
        fprintf(stderr, "checksumpretty: --theme must be light or dark\n");
        rc = 2;
        goto done_args;
    }
    if (verify_path && npaths > 0) {
        fprintf(stderr, "checksumpretty: --verify-manifest does not take input paths\n");
        rc = 2;
        goto done_args;
    }

    if (write_path) {
        char err[400] = "";
        if (chk_write_manifest_cli(write_path, paths, npaths, algo, stdout, err, sizeof(err)) != 0) {
            fprintf(stderr, "checksumpretty: %s\n", err[0] ? err : "cannot write manifest");
            rc = 1;
            goto done_args;
        }
        rc = 0;
        goto done_args;
    }
    if (verify_path) {
        char err[400] = "";
        int ok = 0, failed = 0, missing = 0, errors = 0;
        if (chk_verify_manifest(verify_path, stdout, &ok, &failed, &missing, &errors, err, sizeof(err)) != 0) {
            fprintf(stderr, "checksumpretty: %s\n", err[0] ? err : "cannot read manifest");
            rc = 1;
            goto done_args;
        }
        rc = (failed + missing + errors == 0 && ok > 0) ? 0 : (ok == 0 && failed == 0 && missing == 0 && errors == 0 ? 0 : 1);
        goto done_args;
    }

    {
        ChkApp *s = (ChkApp *)calloc(1, sizeof(ChkApp));
        if (!s) { fprintf(stderr, "checksumpretty: out of memory\n"); rc = 1; goto done_args; }
        chk_list_init(&s->list);
        s->algo = algo;
        s->sel = -1;
        s->drag_mode = CHK_DRAG_NONE;
        s->job_mode = CHK_JOB_NONE;
        s->dark = !strcmp(theme_arg, "dark");
        int start_job = CHK_JOB_NONE;
        char err[400] = "";
        if (check_path) {
            if (chk_manifest_load(&s->list, check_path, err, sizeof(err)) != 0) {
                fprintf(stderr, "checksumpretty: %s\n", err[0] ? err : "cannot load manifest");
                app_free(s); free(s); rc = 1; goto done_args;
            }
            char full[CHK_APP_PATH_MAX], e2[160] = "";
            if (chk_resolve_path(check_path, full, sizeof(full), e2, sizeof(e2)) == 0)
                snprintf(s->manifest_path, sizeof(s->manifest_path), "%s", full);
            else
                snprintf(s->manifest_path, sizeof(s->manifest_path), "%s", check_path);
            if (s->list.n > 0 && s->list.v[0].expected_algo >= CHK_MD5 && s->list.v[0].expected_algo <= CHK_SHA512)
                s->algo = s->list.v[0].expected_algo;
            if (s->list.n > 0) { s->sel = 0; start_job = CHK_JOB_VERIFY; }
        } else {
            for (int i = 0; i < npaths; i++) {
                int added = 0;
                if (chk_list_add_target(&s->list, paths[i], &added, err, sizeof(err)) != 0) {
                    fprintf(stderr, "checksumpretty: %s\n", err[0] ? err : "cannot add input");
                    app_free(s); free(s); rc = 1; goto done_args;
                }
            }
            if (s->list.n > 0) { s->sel = 0; start_job = CHK_JOB_HASH; }
        }

        if (font_init(NULL) != 0) {
            fprintf(stderr, "checksumpretty: could not load fonts\n");
            app_free(s); free(s); rc = 1; goto done_args;
        }
        PuiSpec spec;
        memset(&spec, 0, sizeof(spec));
        spec.name = "checksumpretty";
        spec.brand_glyph = "ck";
        spec.width = width;
        spec.height = height;
        spec.min_width = 940;
        spec.min_height = 620;
        spec.dark = s->dark;
        spec.tick_ms = 40;
        spec.user = s;
        spec.on_draw = cb_draw;
        spec.on_key = cb_key;
        spec.on_click = cb_click;
        spec.on_release = cb_release;
        spec.on_move = cb_move;
        spec.on_wheel = cb_wheel;
        spec.on_resize = cb_resize;
        spec.on_tick = cb_tick;
        spec.on_button = cb_button;

        PuiApp ui;
        if (pui_app_init(&ui, &spec) != 0) {
            fprintf(stderr, "checksumpretty: could not initialize UI\n");
            app_free(s); free(s); font_shutdown(); rc = 1; goto done_args;
        }
        pui_add_button(&ui, CHK_BTN_OPEN, "Open", "Ctrl+O", PUI_BTN_NORMAL);
        pui_add_button(&ui, CHK_BTN_SAVE, "Save", "Ctrl+S", PUI_BTN_NORMAL);
        pui_add_button(&ui, CHK_BTN_VERIFY, "Verify", "Ctrl+R", PUI_BTN_PRIMARY);
        chk_app_update_labels(s, &ui);
        chk_app_layout(s, &ui);
        if (start_job != CHK_JOB_NONE) chk_app_start_job(s, &ui, start_job);
        chk_app_update_status_right(s, &ui);
        if (check_path) chk_status(&ui, 3.0, "Opened manifest \xC2\xB7 %d entr%s", s->list.n, s->list.n == 1 ? "y" : "ies");
        else if (s->list.n > 0) chk_status(&ui, 3.0, "Added %d file%s \xC2\xB7 %s", s->list.n, s->list.n == 1 ? "" : "s", chk_algo_name(s->algo));
        else chk_status(&ui, 3.0, "No files \xE2\x80\x94 Add files or a folder, or open a manifest (Ctrl+O)");

        if (render_out) {
            int guard = 0;
            while (s->job_mode != CHK_JOB_NONE && guard++ < 1000000) chk_app_job_step(s, &ui);
            pui_mark_dirty(&ui);
            rc = pui_render_png(&ui, render_out) == 0 ? 0 : 1;
        } else {
            rc = pui_run(&ui);
        }
        pui_app_shutdown(&ui);
        app_free(s);
        free(s);
        font_shutdown();
    }

done_args:
    free(paths);
    return rc;
}
