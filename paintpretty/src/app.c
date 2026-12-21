/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - paintpretty: RGBA paint program with transparency and animated GIFs. */
#define _GNU_SOURCE
#include "paintapp.h"
#include "paintops.h"
#include "gif.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* Forward declarations                                                */
/* ------------------------------------------------------------------ */

static void new_size_cb(PuiApp *ui, const char *text);
static void resize_cb(PuiApp *ui, const char *text);
static void color_cb(PuiApp *ui, const char *text);
static void save_path_cb(PuiApp *ui, const char *text);
static void choose_file_cb(PuiApp *ui, char **paths, int count);
static void discard_cb(PuiApp *ui, int yes);
static void text_cb(PuiApp *ui, const char *text);
static void delay_cb(PuiApp *ui, const char *text);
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

static void open_new_prompt(App *s, PuiApp *ui);
static void open_save_prompt(App *s, PuiApp *ui);
static void open_open_picker(App *s, PuiApp *ui);
static void open_resize_prompt(App *s, PuiApp *ui);
static void open_color_prompt(App *s, PuiApp *ui, int fg);
static void request_new(App *s, PuiApp *ui);
static void request_open(App *s, PuiApp *ui);
static int start_confirm_discard(App *s, PuiApp *ui, int act);
static void perform_undo(App *s, PuiApp *ui);
static void perform_redo(App *s, PuiApp *ui);

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static int ci(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float cf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static int rect_has(int x, int y, PuiRect r)
{
    return r.w > 0.0f && r.h > 0.0f && (float)x >= r.x && (float)y >= r.y &&
           (float)x < r.x + r.w && (float)y < r.y + r.h;
}

static void copy_trim(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) src = "";
    while (*src && isspace((unsigned char)*src)) src++;
    size_t n = strlen(src);
    while (n > 0 && isspace((unsigned char)src[n - 1])) n--;
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static int parse_hex_color(const char *in, uint32_t *out)
{
    char buf[16];
    copy_trim(buf, sizeof(buf), in);
    char exp[8];
    const char *p = buf;
    if (*p == '#') p++;
    size_t n = strlen(p);
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char)p[i])) return -1;
    if (n == 3) {
        for (int i = 0; i < 3; i++) { exp[i * 2] = p[i]; exp[i * 2 + 1] = p[i]; }
        exp[6] = '\0';
        p = exp;
        n = 6;
    }
    if (n != 6) return -1;
    unsigned v = (unsigned)strtoul(p, NULL, 16);
    *out = (uint32_t)v & 0xFFFFFFu;
    return 0;
}

static int parse_size_text(const char *in, int *ow, int *oh)
{
    char buf[128];
    copy_trim(buf, sizeof(buf), in);
    const char *p = buf;
    if (!isdigit((unsigned char)*p)) return -1;
    errno = 0;
    char *end = NULL;
    long w = strtol(p, &end, 10);
    if (errno || end == p || w < 0 || w > 1000000) return -1;
    p = end;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == '\0') { *ow = (int)w; *oh = 0; return 0; }
    int sep = 0;
    if (*p == 'x' || *p == 'X') { sep = 1; p++; }
    else if ((unsigned char)p[0] == 0xC3u && (unsigned char)p[1] == 0x97u) { sep = 2; p += 2; }
    if (!sep) return -1;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == '\0') { *ow = (int)w; *oh = 0; return 0; }
    if (!isdigit((unsigned char)*p)) return -1;
    errno = 0;
    long h = strtol(p, &end, 10);
    if (errno || end == p || h < 0 || h > 1000000) return -1;
    p = end;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p != '\0') return -1;
    *ow = (int)w;
    *oh = (int)h;
    return 0;
}

static int img_dims_valid(int w, int h)
{
    return w >= 1 && h >= 1 && w <= PDOC_MAX_DIM && h <= PDOC_MAX_DIM &&
           (uint64_t)(unsigned)w * (uint64_t)(unsigned)h <= PDOC_MAX_PIXELS;
}

static double app_now_ms(void) { return pc_now_ms(); }

void pp_set_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[360];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void pp_show_error(PuiApp *ui, const char *title, const char *msg)
{
    if (!ui) return;
    pui_confirm_open(ui, title, msg ? msg : "Unknown error", "OK", 0, NULL);
}

void pp_update_labels(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    const char *name = s->path[0] ? pc_basename(s->path) : "untitled";
    char chip[300];
    snprintf(chip, sizeof(chip), "%s%s", name, s->dirty ? " *" : "");
    pui_set_chip(ui, "%s", chip);
    pui_set_title(ui, "paintpretty \xE2\x80\x94 %s", chip);
}

void pp_mark_modified(App *s, PuiApp *ui)
{
    if (!s) return;
    s->dirty = 1;
    pp_update_labels(s, ui);
    pui_mark_dirty(ui);
}

void pp_update_status_right(App *s, PuiApp *ui)
{
    if (!s || !ui) return;
    char buf[240];
    int pct = (int)lroundf(s->zoom * 100.0f);
    int n = snprintf(buf, sizeof(buf), "%d%% \xC2\xB7 %dx%d", pct, s->doc.w, s->doc.h);
    if (s->mouse_img_x >= 0 && s->mouse_img_y >= 0 && n > 0 && n < (int)sizeof(buf))
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, " \xC2\xB7 %d,%d",
                      s->mouse_img_x, s->mouse_img_y);
    if (s->doc.nframes > 1 && n > 0 && n < (int)sizeof(buf))
        snprintf(buf + n, sizeof(buf) - (size_t)n, " \xC2\xB7 frame %d/%d",
                 s->doc.cur + 1, s->doc.nframes);
    pui_set_status_right(ui, "%s", buf);
}

/* ------------------------------------------------------------------ */
/* View helpers                                                        */
/* ------------------------------------------------------------------ */

static void zoom_view(App *s, PuiApp *ui, float new_zoom, float anchor_x, float anchor_y)
{
    new_zoom = cf(new_zoom, 0.02f, 32.0f);
    float ox, oy;
    pp_view_origin(s, ui, &ox, &oy);
    float fx = (anchor_x - ox) / s->zoom;
    float fy = (anchor_y - oy) / s->zoom;
    s->zoom = new_zoom;
    float nox = anchor_x - fx * s->zoom;
    float noy = anchor_y - fy * s->zoom;
    s->pan_x = nox - (s->vp.x + (s->vp.w - (float)s->doc.w * s->zoom) * 0.5f);
    s->pan_y = noy - (s->vp.y + (s->vp.h - (float)s->doc.h * s->zoom) * 0.5f);
    pp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void fit_view(App *s, PuiApp *ui, int allow_upscale)
{
    s->zoom = pp_fit_zoom(s, ui, allow_upscale);
    s->pan_x = s->pan_y = 0.0f;
    pp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void stop_playback(App *s, PuiApp *ui)
{
    if (!s) return;
    if (s->playing) {
        s->playing = 0;
        s->play_frame = s->doc.cur;
        pui_mark_dirty(ui);
    }
}

static void update_cursor_img(App *s, PuiApp *ui)
{
    int ix = -1, iy = -1;
    if (ui->mouse_inside && rect_has(ui->mouse_x, ui->mouse_y, s->vp) &&
        pp_screen_to_img(s, ui, ui->mouse_x, ui->mouse_y, &ix, &iy) &&
        !pui_modal_active(ui)) {
        s->mouse_img_x = ix;
        s->mouse_img_y = iy;
    } else {
        s->mouse_img_x = -1;
        s->mouse_img_y = -1;
    }
    pp_update_status_right(s, ui);
}

static void img_coord_clamped(App *s, PuiApp *ui, int sx, int sy, int *ix, int *iy)
{
    float ox, oy;
    pp_view_origin(s, ui, &ox, &oy);
    int x = (int)floorf(((float)sx - ox) / s->zoom);
    int y = (int)floorf(((float)sy - oy) / s->zoom);
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= s->doc.w) x = s->doc.w - 1;
    if (y >= s->doc.h) y = s->doc.h - 1;
    *ix = x;
    *iy = y;
}

static void free_drag_buffers(App *s)
{
    free(s->drag_backup);
    s->drag_backup = NULL;
    s->backup_w = s->backup_h = 0;
    free(s->move_buf);
    s->move_buf = NULL;
    s->move_w = s->move_h = 0;
}

static void cancel_drag(App *s, PuiApp *ui)
{
    if (!s || s->drag == PP_DRAG_NONE) return;
    if ((s->drag == PP_DRAG_SHAPE || s->drag == PP_DRAG_MOVE) && s->drag_backup &&
        s->backup_w == s->doc.w && s->backup_h == s->doc.h && s->doc.cur >= 0 &&
        s->doc.cur < s->doc.nframes) {
        memcpy(s->doc.frames[s->doc.cur].px, s->drag_backup,
               (size_t)s->doc.w * (size_t)s->doc.h * 4u);
    }
    if (s->drag == PP_DRAG_MOVE) {
        s->sel_x = s->move_orig_x;
        s->sel_y = s->move_orig_y;
        s->sel_w = s->move_w;
        s->sel_h = s->move_h;
        s->has_selection = 1;
    }
    if (s->drag == PP_DRAG_SELECT) {
        s->has_selection = 0;
    }
    s->drag = PP_DRAG_NONE;
    free_drag_buffers(s);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Document / file actions                                             */
/* ------------------------------------------------------------------ */

static void apply_loaded_state(App *s, PuiApp *ui, const char *path)
{
    pdoc_history_clear(&s->hist);
    if (path) snprintf(s->path, sizeof(s->path), "%s", path);
    else s->path[0] = '\0';
    s->dirty = 0;
    s->has_selection = 0;
    s->frame_scroll = 0;
    stop_playback(s, ui);
    if (s->doc.cur < 0 || s->doc.cur >= s->doc.nframes) s->doc.cur = 0;
    s->zoom = pp_fit_zoom(s, ui, 1);
    s->pan_x = s->pan_y = 0.0f;
    s->mouse_img_x = s->mouse_img_y = -1;
    pp_ensure_frame_visible(s, ui);
    pp_update_labels(s, ui);
    pp_update_status_right(s, ui);
    pp_set_status(ui, 4.0, "Opened %s \xC2\xB7 %dx%d \xC2\xB7 %d frame%s",
                  path ? pc_basename(path) : "image", s->doc.w, s->doc.h, s->doc.nframes,
                  s->doc.nframes == 1 ? "" : "s");
    pui_mark_dirty(ui);
}

static int load_path(App *s, PuiApp *ui, const char *path, int interactive)
{
    char err[512] = "";
    char clean[2048];
    copy_trim(clean, sizeof(clean), path);
    if (!clean[0]) return -1;
    if (pdoc_load(&s->doc, clean, err, sizeof(err)) != 0) {
        if (interactive) {
            pp_show_error(ui, "Could not open image", err);
            pp_set_status(ui, 4.0, "Open failed");
        }
        return -1;
    }
    apply_loaded_state(s, ui, clean);
    return 0;
}

static int has_path_extension(const char *path)
{
    const char *base = pc_basename(path);
    const char *dot = strrchr(base, '.');
    return dot && dot != base && dot[1];
}

static int save_path(App *s, PuiApp *ui, const char *path_in)
{
    char path[2200];
    copy_trim(path, sizeof(path), path_in);
    if (!path[0]) return -1;
    if (!has_path_extension(path)) {
        size_t n = strlen(path);
        if (n + 5u >= sizeof(path)) {
            pp_show_error(ui, "Could not save image", "The file path is too long.");
            return -1;
        }
        memcpy(path + n, ".png", 5u);
    }
    if (strlen(path) >= sizeof(s->path)) {
        pp_show_error(ui, "Could not save image", "The file path is too long.");
        return -1;
    }
    char err[512] = "";
    if (pdoc_save(&s->doc, path, s->doc.cur, s->flatten, err, sizeof(err)) != 0) {
        pp_show_error(ui, "Could not save image", err);
        pp_set_status(ui, 4.0, "Save failed");
        return -1;
    }
    size_t plen = strlen(path);
    memcpy(s->path, path, plen + 1u);
    s->dirty = 0;
    pp_update_labels(s, ui);
    pp_update_status_right(s, ui);
    if (pc_ci_ends_with(path, ".gif") && s->doc.nframes > 1)
        pp_set_status(ui, 4.0, "Saved %d frames to %s", s->doc.nframes, pc_basename(path));
    else
        pp_set_status(ui, 4.0, "Saved %s", pc_basename(path));
    pui_mark_dirty(ui);
    return 0;
}

static void do_save(App *s, PuiApp *ui)
{
    stop_playback(s, ui);
    if (s->path[0] && (pc_ci_ends_with(s->path, ".png") || pc_ci_ends_with(s->path, ".gif"))) {
        save_path(s, ui, s->path);
        return;
    }
    open_save_prompt(s, ui);
}

static void do_save_as(App *s, PuiApp *ui)
{
    stop_playback(s, ui);
    open_save_prompt(s, ui);
}

static void do_new_image(App *s, PuiApp *ui, int w, int h)
{
    if (!img_dims_valid(w, h)) {
        pp_show_error(ui, "Invalid image size", "Dimensions must be between 1 and 8192 pixels and at most 16 megapixels.");
        return;
    }
    stop_playback(s, ui);
    cancel_drag(s, ui);
    if (pdoc_new(&s->doc, w, h) != 0) {
        pp_show_error(ui, "Could not create image", "Not enough memory for that canvas.");
        return;
    }
    pdoc_history_clear(&s->hist);
    s->path[0] = '\0';
    s->dirty = 0;
    s->has_selection = 0;
    s->frame_scroll = 0;
    s->zoom = pp_fit_zoom(s, ui, 1);
    s->pan_x = s->pan_y = 0.0f;
    pp_ensure_frame_visible(s, ui);
    pp_update_labels(s, ui);
    pp_update_status_right(s, ui);
    pp_set_status(ui, 4.0, "New %dx%d transparent image", w, h);
    pui_mark_dirty(ui);
}

static void discard_cb(PuiApp *ui, int yes)
{
    App *s = (App *)ui->user;
    int act = s->pending_action;
    s->pending_action = PP_PEND_NONE;
    if (!yes) return;
    if (act == PP_PEND_NEW) open_new_prompt(s, ui);
    else if (act == PP_PEND_OPEN) open_open_picker(s, ui);
    else if (act == PP_PEND_QUIT) pui_close(ui);
}

static int start_confirm_discard(App *s, PuiApp *ui, int act)
{
    s->pending_action = act;
    pui_confirm_open(ui, "Discard unsaved changes?",
                     "The current image has unsaved changes. Continue and discard them?",
                     "Discard", 1, discard_cb);
    return 1;
}

static void request_new(App *s, PuiApp *ui)
{
    stop_playback(s, ui);
    if (s->dirty) start_confirm_discard(s, ui, PP_PEND_NEW);
    else open_new_prompt(s, ui);
}

static void request_open(App *s, PuiApp *ui)
{
    stop_playback(s, ui);
    if (s->dirty) start_confirm_discard(s, ui, PP_PEND_OPEN);
    else open_open_picker(s, ui);
}

/* ------------------------------------------------------------------ */
/* Prompt / picker openers and callbacks                               */
/* ------------------------------------------------------------------ */

static void open_new_prompt(App *s, PuiApp *ui)
{
    (void)s;
    pui_prompt_open(ui, "New image size", "800x600",
                    "WxH in pixels \xC2\xB7 transparent background \xC2\xB7 Esc cancel",
                    new_size_cb);
}

static void new_size_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    int w = 0, h = 0;
    if (parse_size_text(text, &w, &h) != 0 || h <= 0) {
        pp_show_error(ui, "Invalid image size", "Use WxH in pixels, for example 800x600.");
        return;
    }
    do_new_image(s, ui, w, h);
}

static void open_open_picker(App *s, PuiApp *ui)
{
    char dir[2048] = ".";
    if (s->path[0]) {
        pc_dirname(s->path, dir, sizeof(dir));
        if (!dir[0]) snprintf(dir, sizeof(dir), ".");
    }
    pui_picker_open(ui, "Open an image", dir, PUI_PICK_OPEN,
                    ".png,.gif,.jpg,.jpeg,.bmp,.tga,.psd,.hdr,.pnm", choose_file_cb);
}

static void choose_file_cb(PuiApp *ui, char **paths, int count)
{
    App *s = (App *)ui->user;
    if (count > 0 && paths && paths[0]) load_path(s, ui, paths[0], 1);
}

static void open_save_prompt(App *s, PuiApp *ui)
{
    char initial[2200];
    if (s->path[0] && (pc_ci_ends_with(s->path, ".png") || pc_ci_ends_with(s->path, ".gif"))) {
        snprintf(initial, sizeof(initial), "%s", s->path);
    } else if (s->path[0]) {
        snprintf(initial, sizeof(initial), "%s", s->path);
        char *slash = strrchr(initial, '/');
        char *bslash = strrchr(initial, '\\');
        if (bslash && (!slash || bslash > slash)) slash = bslash;
        char *dot = strrchr(slash ? slash + 1 : initial, '.');
        if (dot) {
            size_t room = sizeof(initial) - (size_t)(dot - initial) - 1u;
            if (room >= 4u) snprintf(dot, room, ".png");
        } else {
            size_t n = strlen(initial);
            if (n + 4u < sizeof(initial)) memcpy(initial + n, ".png", 5u);
        }
    } else {
        char cwd[1024];
        if (getcwd(cwd, sizeof(cwd))) pc_path_join(initial, sizeof(initial), cwd, "untitled.png");
        else snprintf(initial, sizeof(initial), "untitled.png");
    }
    pui_prompt_open(ui, "Save image as", initial,
                    "Enter a .png or .gif path \xC2\xB7 PNG saves current frame, GIF saves all frames \xC2\xB7 Esc cancel",
                    save_path_cb);
}

static void save_path_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    save_path(s, ui, text);
}

static void open_resize_prompt(App *s, PuiApp *ui)
{
    char initial[64];
    snprintf(initial, sizeof(initial), "%dx%d", s->doc.w, s->doc.h);
    stop_playback(s, ui);
    pui_prompt_open(ui, "Resize image", initial,
                    "WxH, or W / Wx to keep aspect ratio \xC2\xB7 Esc cancel", resize_cb);
}

static void resize_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    int w = 0, h = 0;
    if (parse_size_text(text, &w, &h) != 0 || w <= 0) {
        pp_show_error(ui, "Invalid size", "Use WxH, or W to keep the current aspect ratio.");
        return;
    }
    if (h == 0) {
        long long nh = ((long long)s->doc.h * (long long)w + s->doc.w / 2) / s->doc.w;
        if (nh < 1) nh = 1;
        if (nh > PDOC_MAX_DIM) nh = PDOC_MAX_DIM;
        h = (int)nh;
    }
    if (!img_dims_valid(w, h)) {
        pp_show_error(ui, "Invalid size", "Dimensions must be within the 8192 px / 16 megapixel limit.");
        return;
    }
    if (w == s->doc.w && h == s->doc.h) return;
    cancel_drag(s, ui);
    stop_playback(s, ui);
    pdoc_push_doc(&s->hist, &s->doc);
    if (pdoc_scale(&s->doc, w, h) != 0) {
        pp_show_error(ui, "Could not resize image", "Not enough memory for the resized frames.");
        return;
    }
    s->has_selection = 0;
    s->dirty = 1;
    s->zoom = pp_fit_zoom(s, ui, 1);
    s->pan_x = s->pan_y = 0.0f;
    pp_ensure_frame_visible(s, ui);
    pp_update_labels(s, ui);
    pp_update_status_right(s, ui);
    pp_set_status(ui, 4.0, "Resized to %dx%d", w, h);
    pui_mark_dirty(ui);
}

static void open_color_prompt(App *s, PuiApp *ui, int fg)
{
    stop_playback(s, ui);
    s->color_target_fg = fg ? 1 : 0;
    char initial[16];
    snprintf(initial, sizeof(initial), "#%06X", (unsigned)(fg ? s->fg : s->bg));
    pui_prompt_open(ui, fg ? "Foreground color" : "Background color", initial,
                    "Hex color like #E0683C or #f80 \xC2\xB7 Esc cancel", color_cb);
}

static void color_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    uint32_t c = 0;
    if (parse_hex_color(text, &c) != 0) {
        pp_show_error(ui, "Invalid color", "Enter a 3- or 6-digit hex color, for example #E0683C.");
        return;
    }
    if (s->color_target_fg) s->fg = c;
    else s->bg = c;
    pp_set_status(ui, 3.0, "%s color set to #%06X", s->color_target_fg ? "Foreground" : "Background",
                  (unsigned)c);
    pui_mark_dirty(ui);
}

static void open_text_prompt(App *s, PuiApp *ui)
{
    stop_playback(s, ui);
    pui_prompt_open(ui, "Add text", "",
                    "Text to draw at the clicked point \xC2\xB7 size follows Brush Size \xC2\xB7 Enter confirm \xC2\xB7 Esc cancel",
                    text_cb);
}

static void text_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", text ? text : "");
    if (!buf[0]) return;
    if (s->doc.nframes < 1) return;
    if (pdoc_push_pixel(&s->hist, &s->doc) != 0) {
        pp_show_error(ui, "Could not add text", "Not enough memory for undo history.");
        return;
    }
    PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
    int tpx = ci(12 + s->brush_size * 2, 12, 72);
    pop_draw_text(fr->px, s->doc.w, s->doc.h, s->text_x, s->text_y, buf, s->fg, tpx);
    pp_mark_modified(s, ui);
    pp_set_status(ui, 3.0, "Added text");
    pp_update_status_right(s, ui);
}

static void open_delay_prompt(App *s, PuiApp *ui)
{
    stop_playback(s, ui);
    s->delay_frame = s->doc.cur;
    int ms = s->doc.frames[s->delay_frame].delay_cs * 10;
    char initial[32];
    snprintf(initial, sizeof(initial), "%d", ms);
    pui_prompt_open(ui, "Frame delay", initial,
                    "Delay in milliseconds (10-655350) \xC2\xB7 Esc cancel", delay_cb);
}

static void delay_cb(PuiApp *ui, const char *text)
{
    App *s = (App *)ui->user;
    char buf[64];
    copy_trim(buf, sizeof(buf), text);
    long long ms = 0;
    if (pc_parse_i64(buf, &ms) != 0 || ms < 10 || ms > 655350) {
        pp_show_error(ui, "Invalid delay", "Enter a delay from 10 to 655350 milliseconds.");
        return;
    }
    if (s->delay_frame < 0 || s->delay_frame >= s->doc.nframes) return;
    int cs = ci((int)((ms + 5) / 10), 1, 65535);
    if (s->doc.frames[s->delay_frame].delay_cs == cs) return;
    pdoc_push_doc(&s->hist, &s->doc);
    s->doc.frames[s->delay_frame].delay_cs = cs;
    pp_mark_modified(s, ui);
    pp_set_status(ui, 3.0, "Frame %d delay: %d ms", s->delay_frame + 1, cs * 10);
}

/* ------------------------------------------------------------------ */
/* Tools / editing                                                     */
/* ------------------------------------------------------------------ */

static void select_tool(App *s, PuiApp *ui, int tool)
{
    if (tool < 0 || tool >= PP_TOOL_COUNT) return;
    stop_playback(s, ui);
    if (tool != s->tool) {
        cancel_drag(s, ui);
        if (!(tool == PP_TOOL_SELECT || tool == PP_TOOL_MOVE || tool == PP_TOOL_CROP))
            s->has_selection = 0;
        s->tool = tool;
        pp_update_status_right(s, ui);
        pui_mark_dirty(ui);
    }
}

static void clear_selection(App *s, PuiApp *ui)
{
    if (s->has_selection) {
        s->has_selection = 0;
        pui_mark_dirty(ui);
    }
}

static void selection_normalize(App *s, int x0, int y0, int x1, int y1)
{
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    x0 = ci(x0, 0, s->doc.w - 1); x1 = ci(x1, 0, s->doc.w - 1);
    y0 = ci(y0, 0, s->doc.h - 1); y1 = ci(y1, 0, s->doc.h - 1);
    s->sel_x = x0; s->sel_y = y0;
    s->sel_w = x1 - x0 + 1;
    s->sel_h = y1 - y0 + 1;
    s->has_selection = 1;
}

static int selection_valid(App *s)
{
    return s->has_selection && s->sel_w > 0 && s->sel_h > 0 &&
           s->sel_x >= 0 && s->sel_y >= 0 && s->sel_x + s->sel_w <= s->doc.w &&
           s->sel_y + s->sel_h <= s->doc.h;
}

static void select_all(App *s, PuiApp *ui)
{
    if (s->doc.w < 1 || s->doc.h < 1) return;
    stop_playback(s, ui);
    s->has_selection = 1;
    s->sel_x = s->sel_y = 0;
    s->sel_w = s->doc.w;
    s->sel_h = s->doc.h;
    pp_set_status(ui, 2.5, "Selected whole image");
    pui_mark_dirty(ui);
}

static void clear_rect_pixels(uint8_t *px, int w, int h, int x, int y, int rw, int rh)
{
    int x0 = ci(x, 0, w - 1), x1 = ci(x + rw - 1, 0, w - 1);
    int y0 = ci(y, 0, h - 1), y1 = ci(y + rh - 1, 0, h - 1);
    if (rw <= 0 || rh <= 0) return;
    for (int yy = y0; yy <= y1; yy++)
        memset(px + ((size_t)yy * (size_t)w + (size_t)x0) * 4u, 0,
               (size_t)(x1 - x0 + 1) * 4u);
}

static void copy_selection_to_clip(App *s, PuiApp *ui)
{
    int x = 0, y = 0, w = s->doc.w, h = s->doc.h;
    if (selection_valid(s)) { x = s->sel_x; y = s->sel_y; w = s->sel_w; h = s->sel_h; }
    if (w < 1 || h < 1) return;
    uint8_t *buf = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
    if (!buf) { pp_set_status(ui, 3.0, "Out of memory copying selection"); return; }
    PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
    for (int yy = 0; yy < h; yy++)
        memcpy(buf + (size_t)yy * (size_t)w * 4u,
               fr->px + ((size_t)(y + yy) * (size_t)s->doc.w + (size_t)x) * 4u,
               (size_t)w * 4u);
    free(s->clip_px);
    s->clip_px = buf;
    s->clip_w = w;
    s->clip_h = h;
    pp_set_status(ui, 2.5, "Copied %dx%d", w, h);
}

static void delete_selection(App *s, PuiApp *ui)
{
    if (!selection_valid(s)) {
        pp_set_status(ui, 2.5, "Select an area first");
        return;
    }
    if (pdoc_push_pixel(&s->hist, &s->doc) != 0) {
        pp_set_status(ui, 3.0, "Out of memory for undo");
        return;
    }
    PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
    clear_rect_pixels(fr->px, s->doc.w, s->doc.h, s->sel_x, s->sel_y, s->sel_w, s->sel_h);
    pp_mark_modified(s, ui);
    pp_set_status(ui, 3.0, "Deleted selection");
}

static void cut_selection(App *s, PuiApp *ui)
{
    if (!selection_valid(s)) { pp_set_status(ui, 2.5, "Select an area first"); return; }
    copy_selection_to_clip(s, ui);
    if (!s->clip_px) return;
    if (pdoc_push_pixel(&s->hist, &s->doc) != 0) {
        pp_set_status(ui, 3.0, "Out of memory for undo");
        return;
    }
    PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
    clear_rect_pixels(fr->px, s->doc.w, s->doc.h, s->sel_x, s->sel_y, s->sel_w, s->sel_h);
    pp_mark_modified(s, ui);
    pp_set_status(ui, 3.0, "Cut %dx%d", s->clip_w, s->clip_h);
}

static void paste_clipboard(App *s, PuiApp *ui)
{
    if (!s->clip_px || s->clip_w < 1 || s->clip_h < 1) {
        pp_set_status(ui, 2.5, "Clipboard is empty");
        return;
    }
    int px = selection_valid(s) ? s->sel_x : 0;
    int py = selection_valid(s) ? s->sel_y : 0;
    if (px >= s->doc.w) px = 0;
    if (py >= s->doc.h) py = 0;
    int w = s->clip_w, h = s->clip_h;
    if (px + w > s->doc.w) w = s->doc.w - px;
    if (py + h > s->doc.h) h = s->doc.h - py;
    if (w < 1 || h < 1) { pp_set_status(ui, 2.5, "The image is too small to paste here"); return; }
    if (pdoc_push_pixel(&s->hist, &s->doc) != 0) {
        pp_set_status(ui, 3.0, "Out of memory for undo");
        return;
    }
    PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
    for (int yy = 0; yy < h; yy++) {
        for (int xx = 0; xx < w; xx++) {
            const uint8_t *sp = s->clip_px + ((size_t)yy * (size_t)s->clip_w + (size_t)xx) * 4u;
            uint8_t *dp = fr->px + ((size_t)(py + yy) * (size_t)s->doc.w + (size_t)(px + xx)) * 4u;
            if (sp[3]) pop_blend_px(dp, sp[0], sp[1], sp[2], sp[3]);
        }
    }
    s->has_selection = 1;
    s->sel_x = px; s->sel_y = py; s->sel_w = w; s->sel_h = h;
    pp_mark_modified(s, ui);
    pp_set_status(ui, 3.0, "Pasted %dx%d", w, h);
    pp_update_status_right(s, ui);
}

static void perform_undo(App *s, PuiApp *ui)
{
    cancel_drag(s, ui);
    stop_playback(s, ui);
    int ow = s->doc.w, oh = s->doc.h;
    if (pdoc_undo(&s->hist, &s->doc)) {
        if (s->doc.w != ow || s->doc.h != oh) {
            s->zoom = pp_fit_zoom(s, ui, 1);
            s->pan_x = s->pan_y = 0.0f;
        }
        s->has_selection = 0;
        if (s->doc.cur < 0 || s->doc.cur >= s->doc.nframes) s->doc.cur = 0;
        s->dirty = 1;
        pp_ensure_frame_visible(s, ui);
        pp_update_labels(s, ui);
        pp_update_status_right(s, ui);
        pp_set_status(ui, 2.5, "Undo");
        pui_mark_dirty(ui);
    } else {
        pp_set_status(ui, 2.0, "Nothing to undo");
    }
}

static void perform_redo(App *s, PuiApp *ui)
{
    cancel_drag(s, ui);
    stop_playback(s, ui);
    int ow = s->doc.w, oh = s->doc.h;
    if (pdoc_redo(&s->hist, &s->doc)) {
        if (s->doc.w != ow || s->doc.h != oh) {
            s->zoom = pp_fit_zoom(s, ui, 1);
            s->pan_x = s->pan_y = 0.0f;
        }
        s->has_selection = 0;
        if (s->doc.cur < 0 || s->doc.cur >= s->doc.nframes) s->doc.cur = 0;
        s->dirty = 1;
        pp_ensure_frame_visible(s, ui);
        pp_update_labels(s, ui);
        pp_update_status_right(s, ui);
        pp_set_status(ui, 2.5, "Redo");
        pui_mark_dirty(ui);
    } else {
        pp_set_status(ui, 2.0, "Nothing to redo");
    }
}

static void shape_preview(App *s)
{
    if (!s->drag_backup || s->backup_w != s->doc.w || s->backup_h != s->doc.h) return;
    if (s->doc.cur < 0 || s->doc.cur >= s->doc.nframes) return;
    PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
    memcpy(fr->px, s->drag_backup, (size_t)s->doc.w * (size_t)s->doc.h * 4u);
    int thickness = ci((s->brush_size + 1) / 2, 1, 64);
    if (s->tool == PP_TOOL_LINE)
        pop_line(fr->px, s->doc.w, s->doc.h, s->drag_start_x, s->drag_start_y,
                 s->drag_cur_x, s->drag_cur_y, thickness, s->fg, 0);
    else if (s->tool == PP_TOOL_RECT)
        pop_rect(fr->px, s->doc.w, s->doc.h, s->drag_start_x, s->drag_start_y,
                 s->drag_cur_x, s->drag_cur_y, s->shape_fill, thickness, s->fg, 0);
    else if (s->tool == PP_TOOL_ELLIPSE)
        pop_ellipse(fr->px, s->doc.w, s->doc.h, s->drag_start_x, s->drag_start_y,
                    s->drag_cur_x, s->drag_cur_y, s->shape_fill, thickness, s->fg, 0);
}

static void move_preview(App *s)
{
    if (!s->drag_backup || !s->move_buf) return;
    if (s->doc.cur < 0 || s->doc.cur >= s->doc.nframes) return;
    PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
    int w = s->doc.w, h = s->doc.h;
    memcpy(fr->px, s->drag_backup, (size_t)w * (size_t)h * 4u);
    clear_rect_pixels(fr->px, w, h, s->move_orig_x, s->move_orig_y, s->move_w, s->move_h);
    int nx = s->move_orig_x + s->drag_cur_x;
    int ny = s->move_orig_y + s->drag_cur_y;
    for (int yy = 0; yy < s->move_h; yy++) {
        int dy = ny + yy;
        if (dy < 0 || dy >= h) continue;
        for (int xx = 0; xx < s->move_w; xx++) {
            int dx = nx + xx;
            if (dx < 0 || dx >= w) continue;
            const uint8_t *sp = s->move_buf + ((size_t)yy * (size_t)s->move_w + (size_t)xx) * 4u;
            uint8_t *dp = fr->px + ((size_t)dy * (size_t)w + (size_t)dx) * 4u;
            if (sp[3]) pop_blend_px(dp, sp[0], sp[1], sp[2], sp[3]);
        }
    }
    s->sel_x = nx; s->sel_y = ny;
    s->has_selection = 1;
}

static void flip_h(App *s, PuiApp *ui)
{
    cancel_drag(s, ui);
    stop_playback(s, ui);
    pdoc_push_doc(&s->hist, &s->doc);
    for (int i = 0; i < s->doc.nframes; i++) {
        uint8_t *px = s->doc.frames[i].px;
        for (int y = 0; y < s->doc.h; y++) {
            for (int x = 0; x < s->doc.w / 2; x++) {
                uint8_t *a = px + ((size_t)y * s->doc.w + x) * 4u;
                uint8_t *b = px + ((size_t)y * s->doc.w + (s->doc.w - 1 - x)) * 4u;
                for (int c = 0; c < 4; c++) { uint8_t t = a[c]; a[c] = b[c]; b[c] = t; }
            }
        }
    }
    s->has_selection = 0;
    pp_mark_modified(s, ui);
    pp_set_status(ui, 3.0, "Flipped horizontally");
}

static void flip_v(App *s, PuiApp *ui)
{
    cancel_drag(s, ui);
    stop_playback(s, ui);
    pdoc_push_doc(&s->hist, &s->doc);
    size_t row = (size_t)s->doc.w * 4u;
    uint8_t *tmp = (uint8_t *)malloc(row);
    if (!tmp) { pp_show_error(ui, "Could not flip image", "Not enough memory."); return; }
    for (int i = 0; i < s->doc.nframes; i++) {
        uint8_t *px = s->doc.frames[i].px;
        for (int y = 0; y < s->doc.h / 2; y++) {
            uint8_t *a = px + (size_t)y * row;
            uint8_t *b = px + (size_t)(s->doc.h - 1 - y) * row;
            memcpy(tmp, a, row);
            memcpy(a, b, row);
            memcpy(b, tmp, row);
        }
    }
    free(tmp);
    s->has_selection = 0;
    pp_mark_modified(s, ui);
    pp_set_status(ui, 3.0, "Flipped vertically");
}

static void rotate_cw(App *s, PuiApp *ui)
{
    cancel_drag(s, ui);
    stop_playback(s, ui);
    int ow = s->doc.w, oh = s->doc.h;
    int nw = oh, nh = ow;
    if (!img_dims_valid(nw, nh)) { pp_show_error(ui, "Could not rotate image", "The rotated image is too large."); return; }
    size_t np = (size_t)nw * (size_t)nh * 4u;
    PaintFrame *nf = (PaintFrame *)calloc((size_t)s->doc.nframes, sizeof(PaintFrame));
    if (!nf) { pp_show_error(ui, "Could not rotate image", "Not enough memory."); return; }
    int ok = 1;
    for (int i = 0; i < s->doc.nframes; i++) {
        nf[i].px = (uint8_t *)malloc(np);
        if (!nf[i].px) { ok = 0; break; }
        nf[i].delay_cs = s->doc.frames[i].delay_cs;
        const uint8_t *src = s->doc.frames[i].px;
        uint8_t *dst = nf[i].px;
        for (int y = 0; y < oh; y++) for (int x = 0; x < ow; x++) {
            int nx = oh - 1 - y, ny = x;
            memcpy(dst + ((size_t)ny * (size_t)nw + (size_t)nx) * 4u,
                   src + ((size_t)y * (size_t)ow + (size_t)x) * 4u, 4u);
        }
    }
    if (!ok) {
        for (int i = 0; i < s->doc.nframes; i++) free(nf[i].px);
        free(nf);
        pp_show_error(ui, "Could not rotate image", "Not enough memory.");
        return;
    }
    pdoc_push_doc(&s->hist, &s->doc);
    for (int i = 0; i < s->doc.nframes; i++) free(s->doc.frames[i].px);
    free(s->doc.frames);
    s->doc.frames = nf;
    s->doc.w = nw;
    s->doc.h = nh;
    s->doc.cap = s->doc.nframes;
    s->has_selection = 0;
    s->zoom = pp_fit_zoom(s, ui, 1);
    s->pan_x = s->pan_y = 0.0f;
    pp_mark_modified(s, ui);
    pp_set_status(ui, 3.0, "Rotated 90\xC2\xB0 clockwise");
    pp_update_status_right(s, ui);
}

/* ------------------------------------------------------------------ */
/* Frame strip actions                                                 */
/* ------------------------------------------------------------------ */

static void frame_select(App *s, PuiApp *ui, int idx)
{
    if (idx < 0 || idx >= s->doc.nframes) return;
    stop_playback(s, ui);
    s->doc.cur = idx;
    pp_ensure_frame_visible(s, ui);
    pp_update_status_right(s, ui);
    pui_mark_dirty(ui);
}

static void frame_add(App *s, PuiApp *ui, int duplicate)
{
    if (s->doc.nframes >= PDOC_MAX_FRAMES) {
        pp_set_status(ui, 3.0, "Frame limit reached (%d)", PDOC_MAX_FRAMES);
        return;
    }
    stop_playback(s, ui);
    cancel_drag(s, ui);
    pdoc_push_doc(&s->hist, &s->doc);
    int idx = pdoc_add_frame(&s->doc, s->doc.cur, duplicate);
    if (idx < 0) { pp_show_error(ui, "Could not add frame", "Not enough memory."); return; }
    s->doc.cur = idx;
    s->has_selection = 0;
    pp_ensure_frame_visible(s, ui);
    pp_mark_modified(s, ui);
    pp_update_status_right(s, ui);
    pp_set_status(ui, 3.0, duplicate ? "Duplicated frame %d" : "Added frame %d", idx + 1);
}

static void frame_delete(App *s, PuiApp *ui)
{
    if (s->doc.nframes <= 1) {
        pp_set_status(ui, 2.5, "Cannot delete the only frame");
        return;
    }
    stop_playback(s, ui);
    cancel_drag(s, ui);
    pdoc_push_doc(&s->hist, &s->doc);
    int old = s->doc.cur;
    if (pdoc_delete_frame(&s->doc, old) != 0) return;
    s->has_selection = 0;
    if (s->doc.cur < 0) s->doc.cur = 0;
    pp_ensure_frame_visible(s, ui);
    pp_mark_modified(s, ui);
    pp_update_status_right(s, ui);
    pp_set_status(ui, 3.0, "Deleted frame %d", old + 1);
}

static void frame_step(App *s, PuiApp *ui, int delta)
{
    if (s->doc.nframes < 2) return;
    stop_playback(s, ui);
    int idx = s->doc.cur + delta;
    if (idx < 0) idx = s->doc.nframes - 1;
    if (idx >= s->doc.nframes) idx = 0;
    frame_select(s, ui, idx);
}

static void frame_move_cur(App *s, PuiApp *ui, int dir)
{
    if (s->doc.nframes < 2) { pp_set_status(ui, 2.5, "Only one frame"); return; }
    int from = s->doc.cur, to = from + dir;
    if (to < 0 || to >= s->doc.nframes) return;
    stop_playback(s, ui);
    cancel_drag(s, ui);
    pdoc_push_doc(&s->hist, &s->doc);
    if (pdoc_move_frame(&s->doc, from, to) != 0) return;
    s->doc.cur = to;
    pp_ensure_frame_visible(s, ui);
    pp_mark_modified(s, ui);
    pp_update_status_right(s, ui);
    pp_set_status(ui, 3.0, "Moved frame to position %d", to + 1);
}

static void toggle_playback(App *s, PuiApp *ui)
{
    if (s->doc.nframes < 2) {
        pp_set_status(ui, 2.5, "Add another frame to animate");
        return;
    }
    if (s->playing) {
        s->playing = 0;
        s->play_frame = s->doc.cur;
        pp_set_status(ui, 2.5, "Playback paused");
        pui_mark_dirty(ui);
    } else {
        s->playing = 1;
        s->play_frame = s->doc.cur;
        s->play_last_ms = app_now_ms();
        s->play_accum_ms = 0.0;
        pp_set_status(ui, 2.5, "Playing animation");
        pui_mark_dirty(ui);
    }
}

/* ------------------------------------------------------------------ */
/* Click handling                                                      */
/* ------------------------------------------------------------------ */

static int toolbar_click(App *s, PuiApp *ui, int x, int y, int button)
{
    if (rect_has(x, y, s->r_fg)) { open_color_prompt(s, ui, 1); return 1; }
    if (rect_has(x, y, s->r_bg)) { open_color_prompt(s, ui, 0); return 1; }
    if (rect_has(x, y, s->r_swap)) {
        uint32_t t = s->fg; s->fg = s->bg; s->bg = t;
        pui_mark_dirty(ui);
        return 1;
    }
    for (int i = 0; i < PP_PALETTE_COUNT; i++) {
        if (rect_has(x, y, s->r_pal[i])) {
            if (button == 3) s->bg = pp_palette[i];
            else s->fg = pp_palette[i];
            pui_mark_dirty(ui);
            return 1;
        }
    }
    if (rect_has(x, y, s->r_size_minus)) {
        s->brush_size = ci(s->brush_size - 1, 1, 64);
        pp_update_status_right(s, ui);
        pui_mark_dirty(ui);
        return 1;
    }
    if (rect_has(x, y, s->r_size_plus)) {
        s->brush_size = ci(s->brush_size + 1, 1, 64);
        pp_update_status_right(s, ui);
        pui_mark_dirty(ui);
        return 1;
    }
    if (rect_has(x, y, s->r_fill)) { s->shape_fill = !s->shape_fill; pui_mark_dirty(ui); return 1; }
    if (rect_has(x, y, s->r_flatten)) { s->flatten = !s->flatten; pui_mark_dirty(ui); return 1; }
    if (rect_has(x, y, s->r_undo)) { perform_undo(s, ui); return 1; }
    if (rect_has(x, y, s->r_redo)) { perform_redo(s, ui); return 1; }
    if (rect_has(x, y, s->r_fit)) { stop_playback(s, ui); fit_view(s, ui, 1); return 1; }
    if (rect_has(x, y, s->r_100)) { stop_playback(s, ui); zoom_view(s, ui, 1.0f, s->vp.x + s->vp.w * 0.5f, s->vp.y + s->vp.h * 0.5f); return 1; }
    if (rect_has(x, y, s->r_zoom_out)) { stop_playback(s, ui); zoom_view(s, ui, s->zoom / 1.25f, s->vp.x + s->vp.w * 0.5f, s->vp.y + s->vp.h * 0.5f); return 1; }
    if (rect_has(x, y, s->r_zoom_in)) { stop_playback(s, ui); zoom_view(s, ui, s->zoom * 1.25f, s->vp.x + s->vp.w * 0.5f, s->vp.y + s->vp.h * 0.5f); return 1; }
    if (rect_has(x, y, s->r_fliph)) { flip_h(s, ui); return 1; }
    if (rect_has(x, y, s->r_flipv)) { flip_v(s, ui); return 1; }
    if (rect_has(x, y, s->r_rot90)) { rotate_cw(s, ui); return 1; }
    if (rect_has(x, y, s->r_resize)) { open_resize_prompt(s, ui); return 1; }
    return 0;
}

static int frame_strip_click(App *s, PuiApp *ui, int x, int y, int button)
{
    if (button != 1) return 1;
    if (rect_has(x, y, s->r_fr_add)) { frame_add(s, ui, 0); return 1; }
    if (rect_has(x, y, s->r_fr_dup)) { frame_add(s, ui, 1); return 1; }
    if (rect_has(x, y, s->r_fr_del)) { frame_delete(s, ui); return 1; }
    if (rect_has(x, y, s->r_fr_delay)) { open_delay_prompt(s, ui); return 1; }
    if (rect_has(x, y, s->r_fr_left)) { frame_move_cur(s, ui, -1); return 1; }
    if (rect_has(x, y, s->r_fr_right)) { frame_move_cur(s, ui, 1); return 1; }
    if (rect_has(x, y, s->r_fr_prev)) { frame_step(s, ui, -1); return 1; }
    if (rect_has(x, y, s->r_fr_next)) { frame_step(s, ui, 1); return 1; }
    if (rect_has(x, y, s->r_fr_play)) { toggle_playback(s, ui); return 1; }
    if (rect_has(x, y, s->r_fr_onion)) { s->onion = !s->onion; pui_mark_dirty(ui); return 1; }
    if ((float)y >= s->frame_area_y && (float)y < s->frame_area_y + s->frame_thumb_h &&
        (float)x >= s->frame_area_x) {
        int j = (int)(((float)x - s->frame_area_x) / (s->frame_cell_w + 6.0f));
        if (j >= 0 && j < s->frame_max_vis) {
            int idx = s->frame_scroll + j;
            if (idx < s->doc.nframes) frame_select(s, ui, idx);
        }
    }
    return 1;
}

static int tool_rail_click(App *s, PuiApp *ui, int x, int y)
{
    for (int i = 0; i < PP_TOOL_COUNT; i++) {
        if (rect_has(x, y, s->r_tools[i])) {
            select_tool(s, ui, i);
            return 1;
        }
    }
    return 0;
}

static int canvas_press(App *s, PuiApp *ui, int x, int y, int button)
{
    if (s->drag != PP_DRAG_NONE) return 1;
    if (button == 2) {
        s->drag = PP_DRAG_PAN;
        s->pan_start_sx = (float)x;
        s->pan_start_sy = (float)y;
        s->pan_orig_x = s->pan_x;
        s->pan_orig_y = s->pan_y;
        return 1;
    }
    if (button != 1) return 1;
    int ix = 0, iy = 0;
    int hit = pp_screen_to_img(s, ui, x, y, &ix, &iy);
    if (!hit) {
        if (s->tool == PP_TOOL_SELECT) {
            stop_playback(s, ui);
            clear_selection(s, ui);
        }
        return 1;
    }
    stop_playback(s, ui);
    switch (s->tool) {
    case PP_TOOL_PENCIL:
    case PP_TOOL_BRUSH:
    case PP_TOOL_ERASER: {
        if (pdoc_push_pixel(&s->hist, &s->doc) != 0) {
            pp_set_status(ui, 3.0, "Out of memory for undo");
            return 1;
        }
        s->drag = PP_DRAG_BRUSH;
        s->drag_start_x = s->drag_cur_x = ix;
        s->drag_start_y = s->drag_cur_y = iy;
        PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
        int size = s->tool == PP_TOOL_PENCIL ? 1 : s->brush_size;
        int erase = s->tool == PP_TOOL_ERASER;
        pop_line(fr->px, s->doc.w, s->doc.h, ix, iy, ix, iy, size, s->fg, erase);
        pp_mark_modified(s, ui);
        pp_update_status_right(s, ui);
        return 1;
    }
    case PP_TOOL_FILL: {
        if (pdoc_push_pixel(&s->hist, &s->doc) != 0) {
            pp_set_status(ui, 3.0, "Out of memory for undo");
            return 1;
        }
        PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
        int r = pop_fill(fr->px, s->doc.w, s->doc.h, ix, iy, s->fg);
        if (r < 0) pp_set_status(ui, 3.0, "Out of memory filling area");
        else if (r > 0) { pp_mark_modified(s, ui); pp_set_status(ui, 2.5, "Filled area"); }
        else pp_set_status(ui, 2.5, "Nothing to fill there");
        pp_update_status_right(s, ui);
        return 1;
    }
    case PP_TOOL_PICK: {
        PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
        const uint8_t *p = fr->px + ((size_t)iy * (size_t)s->doc.w + (size_t)ix) * 4u;
        if (p[3] > 0) {
            s->fg = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2];
            pp_set_status(ui, 2.5, "Picked #%06X", (unsigned)s->fg);
        } else {
            pp_set_status(ui, 2.5, "That pixel is transparent");
        }
        pui_mark_dirty(ui);
        return 1;
    }
    case PP_TOOL_LINE:
    case PP_TOOL_RECT:
    case PP_TOOL_ELLIPSE: {
        if (pdoc_push_pixel(&s->hist, &s->doc) != 0) {
            pp_set_status(ui, 3.0, "Out of memory for undo");
            return 1;
        }
        free(s->drag_backup);
        size_t nb = (size_t)s->doc.w * (size_t)s->doc.h * 4u;
        s->drag_backup = (uint8_t *)malloc(nb);
        if (!s->drag_backup) {
            s->backup_w = s->backup_h = 0;
            pp_set_status(ui, 3.0, "Out of memory for shape preview");
            return 1;
        }
        PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
        memcpy(s->drag_backup, fr->px, nb);
        s->backup_w = s->doc.w;
        s->backup_h = s->doc.h;
        s->drag = PP_DRAG_SHAPE;
        s->drag_start_x = s->drag_cur_x = ix;
        s->drag_start_y = s->drag_cur_y = iy;
        shape_preview(s);
        pp_mark_modified(s, ui);
        pp_update_status_right(s, ui);
        return 1;
    }
    case PP_TOOL_TEXT:
        s->drag = PP_DRAG_NONE;
        s->text_x = ix;
        s->text_y = iy;
        open_text_prompt(s, ui);
        return 1;
    case PP_TOOL_SELECT:
        s->drag = PP_DRAG_SELECT;
        s->drag_start_x = s->drag_cur_x = ix;
        s->drag_start_y = s->drag_cur_y = iy;
        s->sel_x = ix; s->sel_y = iy; s->sel_w = 0; s->sel_h = 0;
        s->has_selection = 0;
        pui_mark_dirty(ui);
        return 1;
    case PP_TOOL_MOVE:
        if (!selection_valid(s)) {
            pp_set_status(ui, 2.5, "Select an area first with the Select tool");
            return 1;
        }
        if (ix < s->sel_x || iy < s->sel_y || ix >= s->sel_x + s->sel_w ||
            iy >= s->sel_y + s->sel_h) {
            pp_set_status(ui, 2.5, "Click inside the selection to move it");
            return 1;
        }
        if (pdoc_push_pixel(&s->hist, &s->doc) != 0) {
            pp_set_status(ui, 3.0, "Out of memory for undo");
            return 1;
        }
        {
            PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
            size_t nb = (size_t)s->doc.w * (size_t)s->doc.h * 4u;
            s->drag_backup = (uint8_t *)malloc(nb);
            s->move_buf = (uint8_t *)malloc((size_t)s->sel_w * (size_t)s->sel_h * 4u);
            if (!s->drag_backup || !s->move_buf) {
                free(s->drag_backup); s->drag_backup = NULL;
                free(s->move_buf); s->move_buf = NULL;
                s->drag = PP_DRAG_NONE;
                pp_set_status(ui, 3.0, "Out of memory for moving selection");
                return 1;
            }
            memcpy(s->drag_backup, fr->px, nb);
            s->backup_w = s->doc.w;
            s->backup_h = s->doc.h;
            s->move_w = s->sel_w;
            s->move_h = s->sel_h;
            s->move_orig_x = s->sel_x;
            s->move_orig_y = s->sel_y;
            for (int yy = 0; yy < s->sel_h; yy++)
                memcpy(s->move_buf + (size_t)yy * (size_t)s->sel_w * 4u,
                       fr->px + ((size_t)(s->sel_y + yy) * (size_t)s->doc.w + (size_t)s->sel_x) * 4u,
                       (size_t)s->sel_w * 4u);
            s->drag = PP_DRAG_MOVE;
            s->drag_start_x = ix;
            s->drag_start_y = iy;
            s->drag_cur_x = 0;
            s->drag_cur_y = 0;
        }
        return 1;
    case PP_TOOL_CROP:
        s->drag = PP_DRAG_CROP;
        s->drag_start_x = s->drag_cur_x = ix;
        s->drag_start_y = s->drag_cur_y = iy;
        s->crop_x0 = s->crop_x1 = ix;
        s->crop_y0 = s->crop_y1 = iy;
        pui_mark_dirty(ui);
        return 1;
    default:
        return 1;
    }
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    App *s = (App *)ui->user;
    if (!s) return;
    pp_layout(s, ui);
    if (!rect_has(x, y, s->card)) return;
    if ((float)y < s->card.y + s->toolbar_h) {
        if (toolbar_click(s, ui, x, y, button)) return;
        return;
    }
    if ((float)x >= s->rail_x && (float)x < s->rail_x + s->rail_w &&
        (float)y >= s->body_top && (float)y < s->body_bottom) {
        tool_rail_click(s, ui, x, y);
        return;
    }
    if ((float)y >= s->strip_y - 4.0f) {
        frame_strip_click(s, ui, x, y, button);
        return;
    }
    if (rect_has(x, y, s->vp)) {
        canvas_press(s, ui, x, y, button);
        return;
    }
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    App *s = (App *)ui->user;
    if (!s || s->drag == PP_DRAG_NONE) return;
    if (button == 4 || button == 5) return;
    if (s->drag == PP_DRAG_PAN) {
        s->drag = PP_DRAG_NONE;
        ui->mouse_x = x; ui->mouse_y = y;
        update_cursor_img(s, ui);
        pui_mark_dirty(ui);
        return;
    }
    if (button != 1) return;
    int ix = 0, iy = 0;
    img_coord_clamped(s, ui, x, y, &ix, &iy);
    switch (s->drag) {
    case PP_DRAG_BRUSH:
        s->drag = PP_DRAG_NONE;
        update_cursor_img(s, ui);
        pp_update_status_right(s, ui);
        pui_mark_dirty(ui);
        break;
    case PP_DRAG_SHAPE:
        s->drag_cur_x = ix;
        s->drag_cur_y = iy;
        shape_preview(s);
        free(s->drag_backup);
        s->drag_backup = NULL;
        s->backup_w = s->backup_h = 0;
        s->drag = PP_DRAG_NONE;
        update_cursor_img(s, ui);
        pp_update_status_right(s, ui);
        pui_mark_dirty(ui);
        break;
    case PP_DRAG_SELECT:
        s->drag_cur_x = ix;
        s->drag_cur_y = iy;
        selection_normalize(s, s->drag_start_x, s->drag_start_y, ix, iy);
        if (s->sel_w < 1 || s->sel_h < 1) s->has_selection = 0;
        s->drag = PP_DRAG_NONE;
        if (s->has_selection)
            pp_set_status(ui, 2.5, "Selected %dx%d at %d,%d", s->sel_w, s->sel_h, s->sel_x, s->sel_y);
        update_cursor_img(s, ui);
        pui_mark_dirty(ui);
        break;
    case PP_DRAG_MOVE:
        free(s->drag_backup);
        s->drag_backup = NULL;
        free(s->move_buf);
        s->move_buf = NULL;
        s->drag = PP_DRAG_NONE;
        update_cursor_img(s, ui);
        pp_update_status_right(s, ui);
        pp_set_status(ui, 2.5, "Moved selection");
        pui_mark_dirty(ui);
        break;
    case PP_DRAG_CROP: {
        int x0 = s->drag_start_x < ix ? s->drag_start_x : ix;
        int x1 = s->drag_start_x < ix ? ix : s->drag_start_x;
        int y0 = s->drag_start_y < iy ? s->drag_start_y : iy;
        int y1 = s->drag_start_y < iy ? iy : s->drag_start_y;
        s->drag = PP_DRAG_NONE;
        int cw = x1 - x0 + 1, ch = y1 - y0 + 1;
        if (cw < 1 || ch < 1) {
            pp_set_status(ui, 2.5, "Crop cancelled");
            pui_mark_dirty(ui);
            break;
        }
        pdoc_push_doc(&s->hist, &s->doc);
        if (pdoc_crop(&s->doc, x0, y0, cw, ch) != 0) {
            pp_show_error(ui, "Could not crop image", "Not enough memory.");
            pui_mark_dirty(ui);
            break;
        }
        stop_playback(s, ui);
        s->has_selection = 0;
        s->frame_scroll = 0;
        s->zoom = pp_fit_zoom(s, ui, 1);
        s->pan_x = s->pan_y = 0.0f;
        pp_ensure_frame_visible(s, ui);
        pp_mark_modified(s, ui);
        pp_update_status_right(s, ui);
        pp_set_status(ui, 3.0, "Cropped to %dx%d", s->doc.w, s->doc.h);
        pui_mark_dirty(ui);
        break;
    }
    default:
        s->drag = PP_DRAG_NONE;
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Keyboard                                                           */
/* ------------------------------------------------------------------ */

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    App *s = (App *)ui->user;
    if (!s) return;
    int ctrl = (state & 4u) != 0;
    int shift = (state & 1u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;
    pp_layout(s, ui);

    if (ctrl) {
        switch (k) {
        case 'z': if (shift) perform_redo(s, ui); else perform_undo(s, ui); break;
        case 'y': perform_redo(s, ui); break;
        case 's': if (shift) do_save_as(s, ui); else do_save(s, ui); break;
        case 'o': request_open(s, ui); break;
        case 'n': request_new(s, ui); break;
        case 'q':
            stop_playback(s, ui);
            if (s->dirty) start_confirm_discard(s, ui, PP_PEND_QUIT);
            else pui_close(ui);
            break;
        case 'a': select_all(s, ui); break;
        case 'c': copy_selection_to_clip(s, ui); break;
        case 'x': cut_selection(s, ui); break;
        case 'v': paste_clipboard(s, ui); break;
        case 'r': open_resize_prompt(s, ui); break;
        default: break;
        }
        return;
    }

    for (int i = 0; i < PP_TOOL_COUNT; i++) {
        if (k == (unsigned int)(unsigned char)pp_tool_keys[i]) {
            select_tool(s, ui, i);
            return;
        }
    }

    if (keysym == '[' || keysym == '{') {
        s->brush_size = ci(s->brush_size - 1, 1, 64);
        pp_update_status_right(s, ui);
        pui_mark_dirty(ui);
    } else if (keysym == ']' || keysym == '}') {
        s->brush_size = ci(s->brush_size + 1, 1, 64);
        pp_update_status_right(s, ui);
        pui_mark_dirty(ui);
    } else if (keysym == '-' || keysym == '_') {
        zoom_view(s, ui, s->zoom / 1.25f, s->vp.x + s->vp.w * 0.5f, s->vp.y + s->vp.h * 0.5f);
    } else if (keysym == '=' || keysym == '+') {
        zoom_view(s, ui, s->zoom * 1.25f, s->vp.x + s->vp.w * 0.5f, s->vp.y + s->vp.h * 0.5f);
    } else if (k == 'f') {
        fit_view(s, ui, 1);
    } else if (keysym == '1') {
        zoom_view(s, ui, 1.0f, s->vp.x + s->vp.w * 0.5f, s->vp.y + s->vp.h * 0.5f);
    } else if (k == 'x') {
        uint32_t t = s->fg; s->fg = s->bg; s->bg = t;
        pui_mark_dirty(ui);
    } else if (keysym == ' ') {
        toggle_playback(s, ui);
    } else if (keysym == ',' ) {
        frame_step(s, ui, -1);
    } else if (keysym == '.') {
        frame_step(s, ui, 1);
    } else if (keysym == 0xFF9Fu || keysym == 0xFF08u) { /* Delete / Backspace */
        delete_selection(s, ui);
    } else if (keysym == 0xFF1Bu) { /* Escape */
        if (s->drag != PP_DRAG_NONE) {
            cancel_drag(s, ui);
        } else if (s->has_selection) {
            s->has_selection = 0;
            pp_set_status(ui, 2.0, "Selection cleared");
            pui_mark_dirty(ui);
        } else if (s->playing) {
            stop_playback(s, ui);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Motion / wheel / tick / resize                                      */
/* ------------------------------------------------------------------ */

static void cb_move(PuiApp *ui, int x, int y)
{
    App *s = (App *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    if (s->drag == PP_DRAG_PAN) {
        if (x >= 0 && y >= 0) {
            s->pan_x = s->pan_orig_x + ((float)x - s->pan_start_sx);
            s->pan_y = s->pan_orig_y + ((float)y - s->pan_start_sy);
        }
        update_cursor_img(s, ui);
        pui_mark_dirty(ui);
        return;
    }
    update_cursor_img(s, ui);
    if (s->drag == PP_DRAG_NONE || x < 0 || y < 0) {
        pui_mark_dirty(ui);
        return;
    }
    int ix = 0, iy = 0;
    img_coord_clamped(s, ui, x, y, &ix, &iy);
    switch (s->drag) {
    case PP_DRAG_BRUSH:
        if (ix != s->drag_cur_x || iy != s->drag_cur_y) {
            PaintFrame *fr = pdoc_frame(&s->doc, s->doc.cur);
            int size = s->tool == PP_TOOL_PENCIL ? 1 : s->brush_size;
            int erase = s->tool == PP_TOOL_ERASER;
            pop_line(fr->px, s->doc.w, s->doc.h, s->drag_cur_x, s->drag_cur_y, ix, iy,
                     size, s->fg, erase);
            s->drag_cur_x = ix;
            s->drag_cur_y = iy;
            pp_mark_modified(s, ui);
        }
        pp_update_status_right(s, ui);
        pui_mark_dirty(ui);
        break;
    case PP_DRAG_SHAPE:
        if (ix != s->drag_cur_x || iy != s->drag_cur_y) {
            s->drag_cur_x = ix;
            s->drag_cur_y = iy;
            shape_preview(s);
            pui_mark_dirty(ui);
        }
        pp_update_status_right(s, ui);
        break;
    case PP_DRAG_SELECT:
        if (ix != s->drag_cur_x || iy != s->drag_cur_y) {
            s->drag_cur_x = ix;
            s->drag_cur_y = iy;
            selection_normalize(s, s->drag_start_x, s->drag_start_y, ix, iy);
            if (s->sel_w < 1 || s->sel_h < 1) s->has_selection = 0;
            pui_mark_dirty(ui);
        }
        pp_update_status_right(s, ui);
        break;
    case PP_DRAG_MOVE: {
        int dx = ix - s->drag_start_x, dy = iy - s->drag_start_y;
        int minx = -s->move_orig_x, maxx = s->doc.w - s->move_w - s->move_orig_x;
        int miny = -s->move_orig_y, maxy = s->doc.h - s->move_h - s->move_orig_y;
        dx = ci(dx, minx, maxx < minx ? minx : maxx);
        dy = ci(dy, miny, maxy < miny ? miny : maxy);
        if (dx != s->drag_cur_x || dy != s->drag_cur_y) {
            s->drag_cur_x = dx;
            s->drag_cur_y = dy;
            move_preview(s);
            pp_mark_modified(s, ui);
        }
        pp_update_status_right(s, ui);
        break;
    }
    case PP_DRAG_CROP:
        s->drag_cur_x = ix;
        s->drag_cur_y = iy;
        s->crop_x0 = s->drag_start_x;
        s->crop_y0 = s->drag_start_y;
        s->crop_x1 = ix;
        s->crop_y1 = iy;
        pui_mark_dirty(ui);
        pp_update_status_right(s, ui);
        break;
    default:
        break;
    }
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    App *s = (App *)ui->user;
    if (!s) return;
    pp_layout(s, ui);
    if (rect_has(x, y, s->vp)) {
        float factor = delta > 0 ? 1.25f : 0.8f;
        zoom_view(s, ui, s->zoom * factor, (float)x, (float)y);
        update_cursor_img(s, ui);
        return;
    }
    if ((float)y >= s->frame_area_y - 2.0f && (float)y < s->frame_area_y + s->frame_thumb_h &&
        (float)x >= s->frame_area_x && (float)x < s->card.x + s->card.w - 14.0f) {
        if (s->doc.nframes > s->frame_max_vis) {
            s->frame_scroll += delta > 0 ? -1 : 1;
            int maxscroll = s->doc.nframes - s->frame_max_vis;
            if (s->frame_scroll < 0) s->frame_scroll = 0;
            if (s->frame_scroll > maxscroll) s->frame_scroll = maxscroll;
            pui_mark_dirty(ui);
        }
    }
}

static void cb_resize(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return;
    pp_layout(s, ui);
    if (s->zoom <= 0.0f) s->zoom = pp_fit_zoom(s, ui, 1);
    pp_ensure_frame_visible(s, ui);
    pp_update_status_right(s, ui);
}

static void cb_tick(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s || !s->playing) return;
    if (s->doc.nframes < 2) {
        s->playing = 0;
        s->play_frame = s->doc.cur;
        pui_mark_dirty(ui);
        return;
    }
    double now = app_now_ms();
    double dt = now - s->play_last_ms;
    s->play_last_ms = now;
    if (dt < 0.0) dt = 0.0;
    if (dt > 250.0) dt = 250.0;
    s->play_accum_ms += dt;
    int changed = 0;
    for (int guard = 0; guard < 64; guard++) {
        int dcs = s->doc.frames[s->play_frame].delay_cs;
        double dms = (dcs > 0 ? dcs : 10) * 10.0;
        if (dms < 20.0) dms = 20.0;
        if (s->play_accum_ms < dms) break;
        s->play_accum_ms -= dms;
        s->play_frame = (s->play_frame + 1) % s->doc.nframes;
        changed = 1;
    }
    if (changed) pui_mark_dirty(ui);
    (void)ui;
}

static int cb_close(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (!s) return 0;
    stop_playback(s, ui);
    if (s->dirty) {
        return start_confirm_discard(s, ui, PP_PEND_QUIT);
    }
    return 0;
}

static void cb_button(PuiApp *ui, int id)
{
    App *s = (App *)ui->user;
    if (!s) return;
    if (id == PP_BTN_NEW) request_new(s, ui);
    else if (id == PP_BTN_OPEN) request_open(s, ui);
    else if (id == PP_BTN_SAVE) do_save(s, ui);
}

static void cb_draw(PuiApp *ui)
{
    App *s = (App *)ui->user;
    if (s) pp_draw(s, ui);
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

static void print_help(void)
{
    printf(
"paintpretty - a small paint program with transparency and animated GIF support\n"
"\n"
"Usage:\n"
"  paintpretty [options] [image]\n"
"\n"
"Options:\n"
"  --theme light|dark    Start in the given theme (default: light)\n"
"  --width N             Window width (default: 1280)\n"
"  --height N            Window height (default: 860)\n"
"  --render OUT.png      Render the editor offscreen to a PNG and exit\n"
"  --version             Print the version\n"
"  --help                Show this help\n"
"\n"
"Files: PNG (RGBA), GIF (static or animated), BMP, TGA, JPEG and other stb-supported\n"
"images can be opened.  Saving uses the chosen extension: .png writes the current\n"
"frame with alpha; .gif writes all frames (loop, delays) and quantizes to 256 colors.\n"
"\n"
"Tools (keys): Pencil P, Brush B, Eraser E, Fill G, Pick I, Line L, Rect R,\n"
"Ellipse O, Text T, Select S, Move M, Crop C\n"
"  Brush/eraser size: [ and ]   Swap colours: X   Fill shapes: toolbar Fill toggle\n"
"  Undo Ctrl+Z / Redo Ctrl+Y or Ctrl+Shift+Z   Select all Ctrl+A\n"
"  Copy/Cut/Paste/Delete: Ctrl+C, Ctrl+X, Ctrl+V, Delete/Backspace\n"
"  New/Open/Save/Save As/Quit: Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S, Ctrl+Q\n"
"  Resize image: Ctrl+R   Fit canvas: F   Actual size: 1   Zoom: - and +\n"
"  Frame previous/next: , and .   Play/pause: Space\n"
"  F2 / Ctrl+T toggles the theme.  Middle-drag pans; wheel zooms over the canvas.\n"
"\n"
"Modifiers: shapes use the Fill toggle; right-click palette swatches sets the\n"
"background colour.  The toolbar Flatten toggle composites transparency over\n"
"white when saving an opaque PNG or GIF.\n"
);
}

int main(int argc, char **argv)
{
    int dark = 0;
    int width = 1280, height = 860;
    const char *render = NULL;
    const char *file = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); return 0; }
        if (!strcmp(a, "--version")) { printf("paintpretty 1.0\n"); return 0; }
        if (!strcmp(a, "--theme") && i + 1 < argc) {
            const char *v = argv[++i];
            if (!strcmp(v, "dark")) dark = 1;
            else if (!strcmp(v, "light")) dark = 0;
            else { fprintf(stderr, "paintpretty: --theme expects light or dark\n"); return 2; }
        } else if (!strcmp(a, "--width") && i + 1 < argc) {
            long long v = 0;
            if (pc_parse_i64(argv[++i], &v) != 0 || v < 800 || v > 8192) {
                fprintf(stderr, "paintpretty: invalid --width\n"); return 2;
            }
            width = (int)v;
        } else if (!strcmp(a, "--height") && i + 1 < argc) {
            long long v = 0;
            if (pc_parse_i64(argv[++i], &v) != 0 || v < 640 || v > 8192) {
                fprintf(stderr, "paintpretty: invalid --height\n"); return 2;
            }
            height = (int)v;
        } else if (!strcmp(a, "--render") && i + 1 < argc) {
            render = argv[++i];
        } else if (!strcmp(a, "--")) {
            if (i + 1 < argc) { if (!file) file = argv[++i]; else { fprintf(stderr, "paintpretty: too many input files\n"); return 2; } }
        } else if (a[0] == '-' && a[1]) {
            fprintf(stderr, "paintpretty: unknown option %s\n", a);
            return 2;
        } else {
            if (file) { fprintf(stderr, "paintpretty: too many input files\n"); return 2; }
            file = a;
        }
    }

    if (font_init(NULL) != 0) {
        fprintf(stderr, "paintpretty: could not load fonts (looked in Ubuntu/DejaVu and Windows system font folders)\n");
        return 1;
    }
    App *s = (App *)calloc(1, sizeof(App));
    if (!s) { font_shutdown(); return 1; }
    pdoc_init(&s->doc);
    pdoc_history_init(&s->hist);
    s->fg = 0x000000u;
    s->bg = 0xFFFFFFu;
    s->brush_size = 8;
    s->tool = PP_TOOL_BRUSH;
    s->zoom = 1.0f;
    s->mouse_img_x = s->mouse_img_y = -1;
    s->pending_action = PP_PEND_NONE;
    if (pdoc_new(&s->doc, 800, 600) != 0) {
        fprintf(stderr, "paintpretty: could not create initial canvas\n");
        free(s); font_shutdown(); return 1;
    }

    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "paintpretty";
    spec.brand_glyph = "pp";
    spec.width = width;
    spec.height = height;
    spec.min_width = 1000;
    spec.min_height = 720;
    spec.dark = dark;
    spec.tick_ms = 33;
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
        fprintf(stderr, "paintpretty: could not initialize UI\n");
        pdoc_history_free(&s->hist);
        pdoc_free(&s->doc);
        free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, PP_BTN_NEW, "New", "Ctrl+N", PUI_BTN_NORMAL);
    pui_add_button(&ui, PP_BTN_OPEN, "Open", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, PP_BTN_SAVE, "Save", "Ctrl+S", PUI_BTN_PRIMARY);

    s->zoom = pp_fit_zoom(s, &ui, 1);
    s->pan_x = s->pan_y = 0.0f;
    pp_update_labels(s, &ui);
    pp_update_status_right(s, &ui);
    pp_set_status(&ui, 4.0, "New 800x600 transparent image \xC2\xB7 pick a tool and paint");

    int rc = 0;
    if (file) {
        if (render) {
            char err[512] = "";
            if (pdoc_load(&s->doc, file, err, sizeof(err)) != 0) {
                fprintf(stderr, "paintpretty: %s\n", err[0] ? err : "could not open image");
                rc = 1;
                goto cleanup;
            }
            apply_loaded_state(s, &ui, file);
        } else {
            if (load_path(s, &ui, file, 1) != 0) {
                /* keep the blank canvas; the error dialog is already open */
            }
        }
    }

    if (render) rc = pui_render_png(&ui, render) == 0 ? 0 : 1;
    else rc = pui_run(&ui);

cleanup:
    pui_app_shutdown(&ui);
    free(s->clip_px);
    free(s->drag_backup);
    free(s->move_buf);
    pdoc_history_free(&s->hist);
    pdoc_free(&s->doc);
    free(s);
    font_shutdown();
    return rc;
}
