/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - shrinkpretty: a small archive manager in the prettysuite style. */
#define _GNU_SOURCE
#include "archive.h"
#include "font.h"
#include "gfx.h"
#include "highlight.h"
#include "theme.h"
#include "x11.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#define TOPBAR_H 62.0f
#define STATUS_H 28.0f
#define CARD_RADIUS 16.0f
#define PANEL_HEADER_H 36.0f
#define ROW_H 34.0f
#define LIST_HEADER_H 80.0f
#define TABLE_HEAD_H 30.0f
#define PREVIEW_MIN_W 1040.0f
#define PREVIEW_PANEL_W 360.0f
#define PREVIEW_META_Y 58.0f
#define PREVIEW_CONTENT_Y 198.0f
#define PREVIEW_IMAGE_LIMIT (32u * 1024u * 1024u)
#define PREVIEW_MAX_PIXELS (16u * 1024u * 1024u)

enum {
    BTN_NONE = 0, BTN_OPEN, BTN_NEW, BTN_EXTRACT, BTN_THEME, BTN_COUNT
};
enum { PICKER_NONE = 0, PICKER_OPEN, PICKER_CREATE };
enum { PROMPT_NONE = 0, PROMPT_EXTRACT, PROMPT_SAVE_NEW };
enum { LOG_NONE = 0, LOG_OK, LOG_FAIL, LOG_INFO };
enum { PV_NONE = 0, PV_INFO, PV_TEXT, PV_IMAGE };

typedef struct { float x, y, w, h; } RectF;

typedef struct {
    char name[512];
    int is_dir;
    long size;
} PickerEntry;

typedef struct {
    int open;
    int mode;
    char dir[1024];
    PickerEntry *entries;
    int nentries, centries;
    char **marks;       /* full paths marked for a new archive */
    int nmarks, cmark;
    int selected, scroll, hover;
    int rows;
    int msg;
} Picker;

typedef struct {
    int open;
    int kind;
    char text[1024];
    int len;
    int cursor;
    char error[320];
    char title[128];
    char subtitle[256];
    char action[24];
} Prompt;

typedef struct {
    size_t start;
    int len;
    int hstate;
} PvLine;

typedef struct {
    int kind;
    char info[320];
    char *text;
    size_t text_len;
    PvLine *lines;
    size_t nlines;
    size_t max_cols;
    int lang;
    uint8_t *img;
    int img_w, img_h;
    float scroll_x, scroll_y;
} Preview;

typedef struct {
    int win_w, win_h;
    Theme th;
    Canvas canvas;
    Canvas bg_cache;
    int bg_valid;
    int window_open, running, dirty;

    Archive arc;
    unsigned char *marks;
    int marked_count;
    int selected;
    int list_scroll;

    /* workspace geometry */
    RectF list_card, prev_card;
    int show_preview;
    float table_head_y, row_y0, row_h, rows_h;
    int rows_visible;
    float mark_x, icon_x, name_x, name_w;
    float size_x, size_w, packed_x, packed_w, method_x, method_w, date_x, date_w;
    int show_packed_col, show_date_col;

    /* preview geometry */
    float pv_content_x, pv_content_y, pv_content_w, pv_content_h;
    float pv_code_x, pv_code_y, pv_code_w, pv_code_h;
    float pv_text_x, pv_text_y, pv_text_w, pv_text_h;
    float pv_cell_w, pv_line_h, pv_gutter_w, pv_max_y, pv_max_x;
    int pv_gutter_digits;
    Preview preview;

    /* output panel */
    int panel_open;
    int panel_state;
    char panel_summary[512];
    char *panel_text;
    float panel_x, panel_y, panel_w, panel_h;
    float panel_body_y, panel_body_h, panel_scroll, panel_max_scroll;
    int panel_lines;

    /* top bar */
    RectF btn[BTN_COUNT];
    int btn_hover;
    float chip_x, chip_y, chip_w, chip_h;
    int hover_chip, hover_panel_close, hover_row;

    /* pointer */
    int mouse_x, mouse_y, mouse_inside, mouse_down;
    int cursor_hand;

    /* modals */
    Picker picker;
    Prompt prompt;
    int prompt_marked_only;
    char **pending_inputs;
    int pending_ninputs;

    /* status */
    char msg[256];
    double msg_until;
    char last_title[384];
} App;

/* Shared test hook: PRETTY_TEST_SYNTHETIC_ONLY=1; legacy per-app name kept. */
static int g_synthetic_only = 0;
static int g_picker_sort_open = 0;

static int picker_is_marked(const Picker *p, const char *fullpath);
static void picker_close(App *a);
static void picker_open_at(App *a, const char *dir, int mode);
static void picker_scan(App *a);
static void picker_key(App *a, unsigned int ks, unsigned int state);
static void picker_click(App *a, int mx, int my);
static void picker_motion(App *a, int mx, int my);
static void app_update_hover(App *a);
static void app_refresh_title(App *a);
static void app_update_geom(App *a);
static void app_ensure_list_visible(App *a);
static void app_move_selection(App *a, int delta);
static void app_toggle_mark(App *a, int idx);
static void app_clear_marks(App *a);
static void app_set_output(App *a, int state, const char *summary, const char *log_text);
static int app_try_open_archive(App *a, const char *path);
static void app_start_extract(App *a);
static void app_start_new_archive(App *a);
static void app_start_open_picker(App *a);
static void app_run_button(App *a, int id);
static void prompt_open_extract(App *a);
static void prompt_open_save_new(App *a);
static void prompt_close(App *a);
static void prompt_key(App *a, unsigned int ks, unsigned int state);
static void prompt_click(App *a, int mx, int my);
static void app_clear_pending_inputs(App *a);

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int point_in(float px, float py, float x, float y, float w, float h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}

static float centered_baseline(FontFace face, int px, float center_y) {
    return floorf(center_y - ((float)font_ascent(face, px) + (float)font_descent(face, px)) * 0.5f +
                  (float)font_ascent(face, px) + 0.5f);
}

static uint32_t mix_rgb(uint32_t a, uint32_t b, float t) {
    t = clampf(t, 0.0f, 1.0f);
    int ar = (int)((a >> 16) & 0xFF), ag = (int)((a >> 8) & 0xFF), ab = (int)(a & 0xFF);
    int br = (int)((b >> 16) & 0xFF), bg = (int)((b >> 8) & 0xFF), bb = (int)(b & 0xFF);
    int r = (int)((float)ar + ((float)br - (float)ar) * t + 0.5f);
    int g = (int)((float)ag + ((float)bg - (float)ag) * t + 0.5f);
    int bl = (int)((float)ab + ((float)bb - (float)ab) * t + 0.5f);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static int lower_cmp(const char *a, const char *b) {
    for (;;) {
        int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        if (ca == 0) return 0;
        a++;
        b++;
    }
}

static const uint32_t HL_DARK[HC_COLOR_COUNT] = {
    0xDCE3EE, 0x7E8DA5, 0xC792EA, 0xC3E88D, 0xF78C6C, 0x82AAFF, 0xFFCB6B, 0x9AA6B8, 0xF07178, 0xF78C6C
};

static uint32_t code_hl_color(uint8_t c) {
    if (c >= HC_COLOR_COUNT) c = HC_TEXT;
    return HL_DARK[c];
}

static uint32_t error_color(const Theme *th) { return th->dark ? 0xFF7A6B : 0xCB3A2E; }
static uint32_t warning_color(const Theme *th) { return th->dark ? 0xE7B85C : 0xA86A16; }

static void app_message(App *a, const char *fmt, ...) {
    if (!a) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->msg, sizeof(a->msg), fmt, ap);
    va_end(ap);
    a->msg_until = now_sec() + 3.2;
    a->dirty = 1;
}

static int keysym_to_utf8(unsigned int ks, char out[8]) {
    uint32_t cp = 0;
    if (ks >= 0x20u && ks <= 0x7Eu) cp = ks;
    else if (ks >= 0xA0u && ks <= 0xFFu) cp = ks;
    else if (ks >= 0xFFB0u && ks <= 0xFFB9u) cp = '0' + (ks - 0xFFB0u);
    else if (ks == 0xFFABu) cp = '+';
    else if (ks == 0xFFADu) cp = '-';
    else if (ks == 0xFFAAu) cp = '*';
    else if (ks == 0xFFAFu) cp = '/';
    else if (ks >= 0x01000000u && ks <= 0x0110FFFFu) cp = ks - 0x01000000u;
    else return 0;
    if (cp == 0) return 0;
    return utf8_encode(cp, out);
}

/* ------------------------------------------------------------------ */
/* Path and string helpers                                             */
/* ------------------------------------------------------------------ */

static char *xstrdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1u;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

#if defined(__ANDOC_WINDOWS__)
#define SHRINKPRETTY_APP_WINDOWS_PATHS 1
#else
#define SHRINKPRETTY_APP_WINDOWS_PATHS 0
#endif

static int sp_path_is_absolute(const char *path) {
    if (!path || !path[0]) return 0;
#if SHRINKPRETTY_APP_WINDOWS_PATHS
    if (path[0] == '/' || path[0] == '\\') return 1;
    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        path[1] == ':')
        return 1;
    return 0;
#else
    return path[0] == '/';
#endif
}

static const char *sp_last_path_sep(const char *path) {
    const char *s = strrchr(path, '/');
#if SHRINKPRETTY_APP_WINDOWS_PATHS
    {
        const char *b = strrchr(path, '\\');
        if (b && (!s || b > s)) s = b;
    }
#endif
    return s;
}

static int sp_path_is_root(const char *path) {
#if SHRINKPRETTY_APP_WINDOWS_PATHS
    if (strcmp(path, "/") == 0) return 1;
    if (path[0] && path[1] == ':' &&
        (path[2] == '\0' || (path[2] == '/' && path[3] == '\0')))
        return 1;
    return 0;
#else
    return strcmp(path, "/") == 0;
#endif
}

static void sp_path_slashes(char *path) {
#if SHRINKPRETTY_APP_WINDOWS_PATHS
    for (char *q = path; *q; q++) if (*q == '\\') *q = '/';
#else
    (void)path;
#endif
}

static const char *base_name(const char *path) {
    if (!path) return "";
    const char *slash = sp_last_path_sep(path);
    return slash ? slash + 1 : path;
}

static int has_suffix_ci(const char *s, const char *suffix) {
    size_t sl = strlen(s), xl = strlen(suffix);
    if (sl < xl) return 0;
    return strcasecmp(s + sl - xl, suffix) == 0;
}

static int is_archive_file_name(const char *name) {
    return has_suffix_ci(name, ".zip") || has_suffix_ci(name, ".tar") ||
           has_suffix_ci(name, ".tar.gz") || has_suffix_ci(name, ".tgz") ||
           has_suffix_ci(name, ".gz");
}

static int make_kind_valid_for_prompt(const char *path) {
    return has_suffix_ci(path, ".zip") || has_suffix_ci(path, ".tar") ||
           has_suffix_ci(path, ".tar.gz") || has_suffix_ci(path, ".tgz");
}

static int get_cwd(char *buf, size_t cap) {
    if (!getcwd(buf, cap)) {
        if (cap < 2) return -1;
        buf[0] = '.';
        buf[1] = '\0';
    }
    return 0;
}

static int resolve_path(const char *in, char *out, size_t cap) {
    if (!in || !in[0] || !out || cap == 0) return -1;
    if (sp_path_is_absolute(in)) {
        if (strlen(in) + 1u > cap) return -1;
        memcpy(out, in, strlen(in) + 1u);
        sp_path_slashes(out);
        return 0;
    }
    char cwd[1024];
    if (get_cwd(cwd, sizeof(cwd)) != 0) return -1;
    size_t cl = strlen(cwd), il = strlen(in);
    size_t need = cl + 1u + il + 1u;
    if (need > cap) return -1;
    memcpy(out, cwd, cl);
    if (cwd[cl - 1] != '/') out[cl++] = '/';
    memcpy(out + cl, in, il + 1u);
    sp_path_slashes(out);
    return 0;
}

/* Strip a recognized archive suffix from a path (for an extraction default). */
static void strip_archive_ext(const char *path, char *out, size_t cap) {
    if (!path || !out || cap == 0) return;
    snprintf(out, cap, "%s", path);
    size_t n = strlen(out);
    static const char *exts[] = { ".tar.gz", ".tar", ".tgz", ".zip", ".gz" };
    int stripped = 0;
    for (size_t e = 0; e < sizeof(exts) / sizeof(exts[0]); e++) {
        size_t el = strlen(exts[e]);
        if (n > el && strcasecmp(out + n - el, exts[e]) == 0) {
            out[n - el] = '\0';
            stripped = 1;
            break;
        }
    }
    if (!stripped) {
        size_t l = strlen(out);
        if (l + 11u < cap) snprintf(out + l, cap - l, "-extracted");
    } else if (out[0] == '\0') {
        snprintf(out, cap, "extracted");
    }
}

static int join_path_buf(char *out, size_t cap, const char *a, const char *b) {
    if (!out || cap == 0) return -1;
    size_t al = strlen(a), bl = strlen(b);
    size_t need = al + bl + 2u;
    if (need > cap) return -1;
    memcpy(out, a, al);
    if (al && out[al - 1] != '/') out[al++] = '/';
    memcpy(out + al, b, bl + 1u);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Preview loading                                                     */
/* ------------------------------------------------------------------ */

static void preview_clear(Preview *p) {
    if (!p) return;
    free(p->text);
    free(p->lines);
    free(p->img);
    memset(p, 0, sizeof(*p));
    p->kind = PV_NONE;
}

static void preview_set_info(Preview *p, const char *fmt, ...) {
    preview_clear(p);
    p->kind = PV_INFO;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->info, sizeof(p->info), fmt, ap);
    va_end(ap);
}

static int preview_is_image_name(const char *name) {
    static const char *exts[] = {
        ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".tga", ".psd", ".hdr",
        ".pic", ".pnm", ".ppm", ".pgm", ".pbm"
    };
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        if (has_suffix_ci(name, exts[i])) return 1;
    }
    return 0;
}

static int looks_like_text(const uint8_t *data, size_t len) {
    size_t sample = len < 8192u ? len : 8192u;
    size_t bad = 0;
    for (size_t i = 0; i < sample; i++) {
        uint8_t c = data[i];
        if (c == 0) return 0;
        if ((c < 0x20u && c != '\n' && c != '\r' && c != '\t' && c != '\f') || c == 0x7Fu)
            bad++;
    }
    return bad <= sample / 20u + 1u;
}

/* Normalise line endings, expand tabs and replace NUL/control characters. */
static int preview_build_text(Preview *p, const uint8_t *data, size_t len, const char *name) {
    size_t cap = len * 4u + 2u;
    if (len > SIZE_MAX / 4u) return -1;
    char *nb = (char *)malloc(cap);
    if (!nb) return -1;
    size_t n = 0, col = 0;
    for (size_t i = 0; i < len; i++) {
        uint8_t c = data[i];
        if (c == '\r') {
            if (i + 1u < len && data[i + 1u] == '\n') i++;
            c = '\n';
        }
        if (c == '\n') {
            nb[n++] = '\n';
            col = 0;
        } else if (c == '\t') {
            size_t spaces = 4u - (col % 4u);
            while (spaces--) { nb[n++] = ' '; col++; }
        } else if (c == 0 || c == 0x7F || (c < 0x20u && c != '\f')) {
            nb[n++] = '?';
            col++;
        } else {
            nb[n++] = (char)c;
            col++;
        }
    }
    nb[n] = '\0';
    size_t line_count = 0;
    if (n > 0) {
        line_count = 1;
        for (size_t i = 0; i + 1u < n; i++)
            if (nb[i] == '\n') line_count++;
    }
    PvLine *lines = NULL;
    if (line_count > 0) {
        lines = (PvLine *)calloc(line_count, sizeof(PvLine));
        if (!lines) { free(nb); return -1; }
        int lang = lang_from_path(name);
        int state = 0;
        size_t idx = 0, start = 0;
        for (size_t i = 0; i <= n; i++) {
            if (i == n || nb[i] == '\n') {
                if (idx < line_count) {
                    lines[idx].start = start;
                    lines[idx].len = (int)(i - start);
                    lines[idx].hstate = state;
                    if ((size_t)lines[idx].len > p->max_cols) p->max_cols = (size_t)lines[idx].len;
                    (void)hl_line(lang, nb + start, lines[idx].len, &state, NULL, 0);
                    idx++;
                }
                if (i == n) break;
                start = i + 1u;
            }
        }
        p->lang = lang;
        p->lines = lines;
        p->nlines = idx;
    }
    p->text = nb;
    p->text_len = n;
    p->kind = PV_TEXT;
    return 0;
}

static void app_preview_load(App *a) {
    Preview *p = &a->preview;
    preview_clear(p);
    if (a->arc.kind == ARCHIVE_NONE || a->selected < 0 ||
        (size_t)a->selected >= a->arc.nentries)
        return;
    const ArchiveEntry *e = &a->arc.entries[a->selected];
    switch (e->type) {
    case ARC_DIR: preview_set_info(p, "Folder\nNo preview"); return;
    case ARC_SYMLINK: preview_set_info(p, "Symbolic link\nExtraction skips links."); return;
    case ARC_LINK: preview_set_info(p, "Hard link\nExtraction skips links."); return;
    case ARC_OTHER: preview_set_info(p, "Special file\nNo preview."); return;
    default: break;
    }
    if (e->encrypted) {
        preview_set_info(p, "Encrypted file\nThis entry cannot be previewed.");
        return;
    }
    if (e->unsupported) {
        preview_set_info(p, "Unsupported compression\n%s cannot be previewed.", e->method_label);
        return;
    }
    int is_image = preview_is_image_name(e->name);
    if (is_image) {
        if (e->size > PREVIEW_IMAGE_LIMIT) {
            preview_set_info(p, "Image too large\nLarger than the 32 MB preview limit.");
            return;
        }
    } else if (e->size > ARCHIVE_PREVIEW_LIMIT) {
        preview_set_info(p, "No preview\nFile is larger than 256 KB.");
        return;
    }
    if (e->size > 0x7FFFFFFFu) {
        preview_set_info(p, "No preview\nFile is too large for the previewer.");
        return;
    }
    uint8_t *data = NULL;
    size_t dlen = 0;
    char err[256] = "";
    if (archive_read_entry(&a->arc, e, &data, &dlen, err, sizeof(err)) != 0) {
        char eb[160];
        snprintf(eb, sizeof(eb), "%s", err);
        preview_set_info(p, "Cannot read entry\n%s", eb);
        return;
    }
    if (is_image) {
        int iw = 0, ih = 0, comp = 0;
        if (!stbi_info_from_memory(data, (int)dlen, &iw, &ih, &comp)) {
            preview_set_info(p, "Image preview unavailable\nUnsupported or corrupted image.");
            free(data);
            return;
        }
        if (iw <= 0 || ih <= 0 || iw > 8192 || ih > 8192 ||
            (uint64_t)iw * (uint64_t)ih > PREVIEW_MAX_PIXELS) {
            preview_set_info(p, "Image too large\nMore than 16 million pixels.");
            free(data);
            return;
        }
        uint8_t *rgba = (uint8_t *)stbi_load_from_memory(data, (int)dlen, &iw, &ih, &comp, 4);
        free(data);
        if (!rgba) {
            preview_set_info(p, "Image preview unavailable\nUnsupported or corrupted image.");
            return;
        }
        p->img = rgba;
        p->img_w = iw;
        p->img_h = ih;
        p->kind = PV_IMAGE;
        return;
    }
    if (looks_like_text(data, dlen)) {
        if (preview_build_text(p, data, dlen, e->name) != 0)
            preview_set_info(p, "Out of memory\nCould not build the preview.");
    } else {
        preview_set_info(p, "Binary file\nNo text preview for this entry.");
    }
    free(data);
}

/* ------------------------------------------------------------------ */
/* Geometry                                                            */
/* ------------------------------------------------------------------ */

typedef struct {
    float mx, my, mw, mh;
    float list_x, list_y, list_w, list_h;
    int rows;
    float fn_x, fn_y, fn_w, fn_h;
    int has_fn;
} PickerGeom;

typedef struct {
    float mx, my, mw, mh;
    float in_x, in_y, in_w, in_h;
    float action_x, action_y, action_w, action_h;
    float cancel_x, cancel_y, cancel_w, cancel_h;
} PromptGeom;

static PickerGeom picker_geom(const App *a) {
    PickerGeom g;
    float W = (float)a->win_w, H = (float)a->win_h;
    g.mw = W - 64.0f;
    if (g.mw > 640.0f) g.mw = 640.0f;
    if (g.mw < 280.0f) g.mw = W - 20.0f;
    if (g.mw < 160.0f) g.mw = 160.0f;
    g.mh = H - 108.0f;
    if (g.mh > 560.0f) g.mh = 560.0f;
    if (g.mh < 230.0f) g.mh = H - 32.0f;
    if (g.mh < 140.0f) g.mh = 140.0f;
    g.mx = floorf((W - g.mw) * 0.5f + 0.5f);
    g.my = floorf((H - g.mh) * 0.5f + 0.5f);
    g.list_x = g.mx + 12.0f;
    g.list_y = g.my + 68.0f;
    g.list_w = g.mw - 24.0f;
    g.list_h = g.mh - 68.0f - 48.0f;
    if (g.list_h < 36.0f) g.list_h = 36.0f;
    g.rows = (int)(g.list_h / 36.0f);
    if (g.rows < 1) g.rows = 1;
    g.has_fn = (a->picker.mode == PICKER_CREATE && a->picker.nmarks > 0);
    g.fn_w = 108.0f;
    g.fn_h = 30.0f;
    g.fn_x = g.mx + g.mw - 22.0f - g.fn_w;
    g.fn_y = g.my + g.mh - 42.0f;
    return g;
}

static PromptGeom prompt_geom(const App *a) {
    PromptGeom g;
    float W = (float)a->win_w, H = (float)a->win_h;
    g.mw = W - 48.0f;
    if (g.mw > 660.0f) g.mw = 660.0f;
    if (g.mw < 260.0f) g.mw = 260.0f;
    g.mh = 218.0f;
    g.mx = floorf((W - g.mw) * 0.5f + 0.5f);
    g.my = floorf((H - g.mh) * 0.5f + 0.5f);
    if (g.my < 8.0f) g.my = 8.0f;
    g.in_x = g.mx + 24.0f;
    g.in_y = g.my + 70.0f;
    g.in_w = g.mw - 48.0f;
    g.in_h = 42.0f;
    g.action_w = 96.0f;
    g.action_h = 34.0f;
    g.action_x = g.mx + g.mw - 24.0f - g.action_w;
    g.action_y = g.my + g.mh - 52.0f;
    g.cancel_w = 86.0f;
    g.cancel_h = 34.0f;
    g.cancel_x = g.action_x - 8.0f - g.cancel_w;
    g.cancel_y = g.action_y;
    return g;
}

static void app_update_geom(App *a) {
    float W = (float)a->win_w, H = (float)a->win_h;
    if (!a->panel_text) a->panel_open = 0;

    /* ---- top bar ---- */
    for (int i = 0; i < BTN_COUNT; i++) a->btn[i] = (RectF){ 0, 0, 0, 0 };
    int labels = W >= 1000.0f;
    float right = W - 20.0f;
    float gap = labels ? 8.0f : 7.0f;
    float by = 13.0f, bh = 36.0f;
    a->btn[BTN_THEME] = (RectF){ right - 36.0f, by, 36.0f, bh };
    right = a->btn[BTN_THEME].x - gap;
    {
        float w = labels ? (W >= 1140.0f ? 132.0f : 112.0f) : 40.0f;
        a->btn[BTN_EXTRACT] = (RectF){ right - w, by, w, bh };
        right -= w + gap;
    }
    {
        float w = labels ? 82.0f : 40.0f;
        a->btn[BTN_NEW] = (RectF){ right - w, by, w, bh };
        right -= w + gap;
    }
    {
        float w = labels ? 88.0f : 40.0f;
        a->btn[BTN_OPEN] = (RectF){ right - w, by, w, bh };
        right -= w;
    }
    float first_btn_x = right;

    float brand_x = 22.0f + 34.0f + 10.0f;
    float brand_w = gfx_text_width(FONT_SANS_BOLD, 17, "shrinkpretty", 12, -0.1f);
    float chip_x = brand_x + brand_w + 15.0f + 15.0f;
    const char *nm = a->arc.kind != ARCHIVE_NONE && a->arc.name[0] ? a->arc.name : "No archive";
    float tw = gfx_text_width(FONT_SANS_BOLD, 12, nm, strlen(nm), 0.0f);
    float desired = tw + 28.0f + 14.0f;
    if (desired > 280.0f) desired = 280.0f;
    float avail = first_btn_x - 12.0f - chip_x;
    if (avail > 280.0f) avail = 280.0f;
    a->chip_x = chip_x;
    a->chip_y = 16.0f;
    a->chip_h = 30.0f;
    a->chip_w = (avail < 60.0f) ? 0.0f : (desired < avail ? desired : avail);

    /* ---- workspace ---- */
    float margin = W >= 1000.0f ? 24.0f : (W >= 700.0f ? 18.0f : 12.0f);
    float top_pad = 16.0f, bottom_pad = 14.0f;
    float ws_top = TOPBAR_H + top_pad;
    float ws_bottom = H - STATUS_H - bottom_pad;
    float full_h = ws_bottom - ws_top;
    if (full_h < 160.0f) full_h = 160.0f;
    float content_w = W - 2.0f * margin;
    if (content_w < 240.0f) content_w = 240.0f;

    float ph = 0.0f;
    if (a->panel_open) {
        ph = full_h * 0.29f;
        if (ph < 132.0f) ph = 132.0f;
        if (ph > 210.0f) ph = 210.0f;
        if (full_h - ph - 10.0f < 200.0f) {
            ph = full_h - 210.0f;
            if (ph < 96.0f) ph = 96.0f;
        }
        if (ph > full_h - 20.0f) ph = full_h - 20.0f;
        if (ph < 0.0f) ph = 0.0f;
    }
    float body_h = full_h - (ph > 0.0f ? ph + 10.0f : 0.0f);
    if (body_h < 120.0f) body_h = 120.0f;
    a->panel_x = margin;
    a->panel_w = content_w;
    a->panel_y = ws_top + body_h + 10.0f;
    a->panel_h = ph;
    a->panel_body_y = a->panel_y + PANEL_HEADER_H;
    a->panel_body_h = a->panel_h - PANEL_HEADER_H;
    if (a->panel_body_h < 10.0f) a->panel_body_h = 10.0f;
    {
        int lines = 0;
        if (a->panel_text && a->panel_text[0]) {
            lines = 1;
            for (const char *p = a->panel_text; *p; p++)
                if (*p == '\n' && p[1] != '\0') lines++;
        }
        a->panel_lines = lines;
        a->panel_max_scroll = (float)lines * 18.0f + 10.0f - a->panel_body_h;
        if (a->panel_max_scroll < 0.0f) a->panel_max_scroll = 0.0f;
        a->panel_scroll = clampf(a->panel_scroll, 0.0f, a->panel_max_scroll);
    }

    a->show_preview = (a->arc.kind != ARCHIVE_NONE) && (W >= PREVIEW_MIN_W) && (body_h >= 260.0f);
    float prev_w = a->show_preview ? PREVIEW_PANEL_W : 0.0f;
    float gap_cards = 14.0f;
    float list_w = content_w - (a->show_preview ? prev_w + gap_cards : 0.0f);
    if (list_w < 200.0f) list_w = 200.0f;
    a->list_card = (RectF){ margin, ws_top, list_w, body_h };
    if (a->show_preview)
        a->prev_card = (RectF){ margin + list_w + gap_cards, ws_top, prev_w, body_h };
    else
        a->prev_card = (RectF){ 0, 0, 0, 0 };

    /* list rows and columns */
    float lx = a->list_card.x, lw = a->list_card.w, ly = a->list_card.y;
    a->table_head_y = ly + LIST_HEADER_H;
    a->row_y0 = a->table_head_y + TABLE_HEAD_H + 4.0f;
    a->row_h = ROW_H;
    a->rows_h = ly + a->list_card.h - 8.0f - a->row_y0;
    if (a->rows_h < 34.0f) a->rows_h = 34.0f;
    a->rows_visible = (int)(a->rows_h / ROW_H);
    if (a->rows_visible < 1) a->rows_visible = 1;
    a->mark_x = lx + 18.0f;
    a->icon_x = lx + 42.0f;
    a->name_x = lx + 62.0f;
    float col_right = lx + lw - 16.0f;
    a->show_date_col = lw >= 620.0f;
    a->show_packed_col = lw >= 540.0f;
    float date_w = 104.0f, packed_w = 64.0f, method_w = 62.0f, size_w = 64.0f;
    if (a->show_date_col) {
        a->date_w = date_w;
        a->date_x = col_right - date_w;
        col_right = a->date_x - 14.0f;
    } else {
        a->date_w = 0.0f;
        a->date_x = 0.0f;
    }
    a->method_w = method_w;
    a->method_x = col_right - method_w;
    col_right = a->method_x - 14.0f;
    if (a->show_packed_col) {
        a->packed_w = packed_w;
        a->packed_x = col_right - packed_w;
        col_right = a->packed_x - 14.0f;
    } else {
        a->packed_w = 0.0f;
        a->packed_x = 0.0f;
    }
    a->size_w = size_w;
    a->size_x = col_right - size_w;
    col_right = a->size_x - 14.0f;
    a->name_w = col_right - a->name_x;
    if (a->name_w < 80.0f) a->name_w = 80.0f;

    if (a->arc.nentries == 0) {
        a->selected = -1;
        a->list_scroll = 0;
    } else {
        if (a->selected >= (int)a->arc.nentries) a->selected = (int)a->arc.nentries - 1;
        if (a->selected < -1) a->selected = -1;
        int max_scroll = (int)a->arc.nentries - a->rows_visible;
        if (max_scroll < 0) max_scroll = 0;
        a->list_scroll = clampi(a->list_scroll, 0, max_scroll);
    }

    /* preview internals */
    Preview *p = &a->preview;
    a->pv_cell_w = font_glyph(FONT_MONO, 12, 'M')->advance;
    if (a->pv_cell_w <= 0.0f) a->pv_cell_w = 7.2f;
    a->pv_line_h = 18.0f;
    a->pv_max_y = 0.0f;
    a->pv_max_x = 0.0f;
    a->pv_gutter_digits = 2;
    a->pv_gutter_w = 44.0f;
    if (a->show_preview) {
        a->pv_content_x = a->prev_card.x + 14.0f;
        a->pv_content_y = a->prev_card.y + PREVIEW_CONTENT_Y;
        a->pv_content_w = a->prev_card.w - 28.0f;
        a->pv_content_h = a->prev_card.y + a->prev_card.h - 14.0f - a->pv_content_y;
        if (a->pv_content_h < 60.0f) a->pv_content_h = 60.0f;
        a->pv_code_x = a->pv_content_x;
        a->pv_code_y = a->pv_content_y;
        a->pv_code_w = a->pv_content_w;
        a->pv_code_h = a->pv_content_h;
        int digits = 1;
        size_t v = p->nlines;
        while (v >= 10) { digits++; v /= 10; }
        if (digits < 2) digits = 2;
        a->pv_gutter_digits = digits;
        a->pv_gutter_w = 12.0f + (float)digits * a->pv_cell_w + 14.0f;
        a->pv_text_x = a->pv_code_x + a->pv_gutter_w;
        a->pv_text_y = a->pv_code_y + 9.0f;
        a->pv_text_w = a->pv_code_x + a->pv_code_w - 12.0f - a->pv_text_x;
        if (a->pv_text_w < 40.0f) a->pv_text_w = 40.0f;
        a->pv_text_h = a->pv_code_h - 20.0f;
        if (a->pv_text_h < 20.0f) a->pv_text_h = 20.0f;
        if (p->kind == PV_TEXT) {
            a->pv_max_y = (float)p->nlines * a->pv_line_h - a->pv_text_h;
            if (a->pv_max_y < 0.0f) a->pv_max_y = 0.0f;
            a->pv_max_x = (float)p->max_cols * a->pv_cell_w - a->pv_text_w;
            if (a->pv_max_x < 0.0f) a->pv_max_x = 0.0f;
        }
        p->scroll_y = clampf(p->scroll_y, 0.0f, a->pv_max_y);
        p->scroll_x = clampf(p->scroll_x, 0.0f, a->pv_max_x);
    } else {
        p->scroll_x = 0.0f;
        p->scroll_y = 0.0f;
    }
}

/* ------------------------------------------------------------------ */
/* Drawing helpers                                                     */
/* ------------------------------------------------------------------ */

static float draw_text_fit(Canvas *c, FontFace face, int px, float x, float baseline,
                           float maxw, uint32_t color, float alpha, float tracking,
                           const char *s) {
    if (!s) return 0.0f;
    size_t n = strlen(s);
    if (maxw <= 0.0f) return 0.0f;
    float full = gfx_text_width(face, px, s, n, tracking);
    if (full <= maxw) {
        gfx_draw_text(c, face, px, x, baseline, color, alpha, s, n, tracking);
        return full;
    }
    static const char ell[] = "\xE2\x80\xA6";
    float ew = gfx_text_width(face, px, ell, 3, 0.0f);
    float limit = maxw - ew - tracking;
    float w = 0.0f;
    int count = 0;
    size_t i = 0, cut = 0;
    while (i < n) {
        int adv = 0;
        uint32_t cp = utf8_decode(s + i, n - i, &adv);
        const Glyph *g = font_glyph(face, px, cp);
        float add = g->advance + (count > 0 ? tracking : 0.0f);
        if (w + add > limit) break;
        w += add;
        i += (size_t)adv;
        cut = i;
        count++;
    }
    while (cut > 0 && s[cut - 1] == ' ') cut--;
    if (cut > 0) {
        gfx_draw_text(c, face, px, x, baseline, color, alpha, s, cut, tracking);
        w = gfx_text_width(face, px, s, cut, tracking);
    }
    if (cut > 0) w += tracking;
    gfx_draw_text(c, face, px, x + w, baseline, color, alpha, ell, 3, 0.0f);
    return w + ew;
}

static float draw_text_right(Canvas *c, FontFace face, int px, float x_right,
                             float baseline, uint32_t color, float alpha, float tracking,
                             const char *s) {
    float w = gfx_text_width(face, px, s, strlen(s), tracking);
    gfx_draw_text(c, face, px, x_right - w, baseline, color, alpha, s, strlen(s), tracking);
    return w;
}

static void draw_text_tail(Canvas *c, FontFace face, int px, float x, float baseline,
                           float maxw, uint32_t color, float alpha, const char *s) {
    if (!s || maxw <= 0.0f) return;
    float full = gfx_text_width(face, px, s, strlen(s), 0.0f);
    if (full <= maxw) {
        gfx_draw_text(c, face, px, x, baseline, color, alpha, s, strlen(s), 0.0f);
        return;
    }
    static const char ell[] = "\xE2\x80\xA6";
    float ew = gfx_text_width(face, px, ell, 3, 0.0f);
    float limit = maxw - ew - 2.0f;
    float w = 0.0f;
    size_t n = strlen(s);
    size_t start = n;
    while (start > 0) {
        size_t q = start - 1;
        while (q > 0 && ((unsigned char)s[q] & 0xC0) == 0x80) q--;
        int adv = 0;
        uint32_t cp = utf8_decode(s + q, n - q, &adv);
        const Glyph *g = font_glyph(face, px, cp);
        if (w + g->advance > limit) break;
        w += g->advance;
        start = q;
    }
    gfx_draw_text(c, face, px, x, baseline, color, alpha, ell, 3, 0.0f);
    gfx_draw_text(c, face, px, x + ew + 1.0f, baseline, color, alpha, s + start, n - start, 0.0f);
}

static void draw_centered_lines(Canvas *c, float x, float y, float w, float h,
                                const char *text, int px, uint32_t color, float alpha) {
    if (!text || !text[0]) return;
    int n = 1;
    for (const char *p = text; *p; p++) if (*p == '\n') n++;
    float lh = (float)px * 1.5f;
    float by = y + (h - (float)n * lh) * 0.5f + (float)px;
    const char *p = text;
    for (int i = 0; i < n && *p; i++) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        char line[512];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        float tw = gfx_text_width(FONT_SANS, px, line, len, 0.0f);
        if (tw <= w - 16.0f)
            gfx_draw_text(c, FONT_SANS, px, x + (w - tw) * 0.5f, by, color, alpha, line, len, 0.0f);
        else
            draw_text_fit(c, FONT_SANS, px, x + 8.0f, by, w - 16.0f, color, alpha, 0.0f, line);
        by += lh;
        if (!e) break;
        p = e + 1;
    }
}

static void draw_folder_icon(Canvas *c, float x, float y, float s, uint32_t color, float alpha) {
    gfx_fill_round_rect(c, x, y + 0.12f * s, s * 0.46f, s * 0.26f, s * 0.08f, color, alpha);
    gfx_fill_round_rect(c, x, y + 0.26f * s, s, s * 0.64f, s * 0.12f, color, alpha);
}

static void draw_file_icon(Canvas *c, float x, float y, uint32_t color, float alpha) {
    gfx_stroke_round_rect(c, x + 1.0f, y, 12.0f, 15.0f, 2.4f, 1.5f, color, alpha);
    gfx_fill_round_rect(c, x + 4.0f, y + 4.6f, 6.0f, 1.5f, 0.75f, color, alpha * 0.85f);
    gfx_fill_round_rect(c, x + 4.0f, y + 8.0f, 4.4f, 1.5f, 0.75f, color, alpha * 0.85f);
}

static void draw_link_icon(Canvas *c, float x, float y, uint32_t color, float alpha) {
    gfx_stroke_round_rect(c, x + 1.0f, y + 7.5f, 8.0f, 5.5f, 2.7f, 1.4f, color, alpha);
    gfx_stroke_round_rect(c, x + 5.0f, y + 2.0f, 8.0f, 5.5f, 2.7f, 1.4f, color, alpha);
}

static void draw_chevron_right(Canvas *c, float cx, float cy, float size, uint32_t color,
                               float alpha) {
    gfx_draw_line(c, cx - size * 0.3f, cy - size, cx + size * 0.35f, cy, 1.8f, color, alpha);
    gfx_draw_line(c, cx + size * 0.35f, cy, cx - size * 0.3f, cy + size, 1.8f, color, alpha);
}

static void draw_close_icon(Canvas *c, float cx, float cy, float size, uint32_t color, float alpha) {
    gfx_draw_line(c, cx - size, cy - size, cx + size, cy + size, 1.9f, color, alpha);
    gfx_draw_line(c, cx + size, cy - size, cx - size, cy + size, 1.9f, color, alpha);
}

static void draw_sun_icon(Canvas *c, float cx, float cy, uint32_t color) {
    gfx_fill_circle(c, cx, cy, 4.3f, color, 0.95f);
    for (int i = 0; i < 8; i++) {
        float ang = (float)i * 3.14159265f / 4.0f;
        float ca = cosf(ang), sa = sinf(ang);
        gfx_draw_line(c, cx + ca * 6.8f, cy + sa * 6.8f, cx + ca * 9.2f, cy + sa * 9.2f,
                      1.9f, color, 0.95f);
    }
}

static void draw_moon_icon(Canvas *c, float cx, float cy, uint32_t color, uint32_t bg) {
    gfx_fill_circle(c, cx - 0.8f, cy + 0.4f, 6.6f, color, 0.95f);
    gfx_fill_circle(c, cx + 2.6f, cy - 2.0f, 5.6f, bg, 1.0f);
}

static void draw_tray_icon(Canvas *c, float cx, float cy, uint32_t color, float alpha) {
    gfx_draw_line(c, cx, cy - 6.5f, cx, cy + 1.5f, 2.0f, color, alpha);
    gfx_draw_line(c, cx - 4.0f, cy - 2.2f, cx, cy + 1.8f, 2.0f, color, alpha);
    gfx_draw_line(c, cx + 4.0f, cy - 2.2f, cx, cy + 1.8f, 2.0f, color, alpha);
    gfx_draw_line(c, cx - 6.5f, cy + 3.0f, cx - 6.5f, cy + 6.2f, 2.0f, color, alpha);
    gfx_draw_line(c, cx - 6.5f, cy + 6.2f, cx + 6.5f, cy + 6.2f, 2.0f, color, alpha);
    gfx_draw_line(c, cx + 6.5f, cy + 3.0f, cx + 6.5f, cy + 6.2f, 2.0f, color, alpha);
}

static void draw_plus_icon(Canvas *c, float cx, float cy, uint32_t color, float alpha) {
    gfx_draw_line(c, cx - 6.0f, cy, cx + 6.0f, cy, 2.1f, color, alpha);
    gfx_draw_line(c, cx, cy - 6.0f, cx, cy + 6.0f, 2.1f, color, alpha);
}

static void draw_check_icon(Canvas *c, float cx, float cy, float size, uint32_t color, float alpha) {
    gfx_draw_line(c, cx - size * 0.55f, cy + size * 0.05f, cx - size * 0.1f, cy + size * 0.5f,
                  1.8f, color, alpha);
    gfx_draw_line(c, cx - size * 0.1f, cy + size * 0.5f, cx + size * 0.65f, cy - size * 0.5f,
                  1.8f, color, alpha);
}

static void draw_archive_icon(Canvas *c, float x, float y, float s, uint32_t color, float alpha) {
    float bx = x + 0.14f * s, by = y + 0.10f * s;
    float bw = 0.72f * s, bhgt = 0.80f * s;
    float thick = fmaxf(1.2f, s * 0.065f);
    gfx_stroke_round_rect(c, bx, by, bw, bhgt, s * 0.14f, thick, color, alpha);
    gfx_fill_round_rect(c, bx + 0.04f * s, by + 0.22f * s, bw - 0.08f * s, thick * 0.8f,
                        thick * 0.4f, color, alpha * 0.9f);
    float zx = x + 0.5f * s;
    gfx_draw_line(c, zx, by + 0.30f * s, zx, by + 0.82f * s, thick * 0.8f, color, alpha * 0.95f);
    float ty[3] = { 0.40f, 0.52f, 0.64f };
    for (int i = 0; i < 3; i++) {
        float yy = y + ty[i] * s;
        gfx_draw_line(c, zx - 0.10f * s, yy, zx + 0.10f * s, yy, thick * 0.55f, color, alpha * 0.85f);
    }
}

static void draw_terminal_icon(Canvas *c, float x, float cy, uint32_t color, float alpha) {
    gfx_draw_line(c, x, cy - 3.2f, x + 3.2f, cy, 1.8f, color, alpha);
    gfx_draw_line(c, x + 3.2f, cy, x, cy + 3.2f, 1.8f, color, alpha);
    gfx_draw_line(c, x + 5.4f, cy + 3.2f, x + 9.2f, cy + 3.2f, 1.8f, color, alpha);
}

static void draw_round_button_bg(App *a, float x, float y, float w, float h, int hovered, int accent) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    if (accent) {
        uint32_t top = mix_rgb(th->accent_bright, 0xFFFFFF, hovered ? 0.14f : 0.03f);
        uint32_t bot = hovered ? mix_rgb(th->accent, 0x000000, 0.05f) : th->accent;
        gfx_shadow_round_rect(c, x, y + 3.0f, w, h, 10.0f, 10.0f, 4.0f, th->accent, 0.28f);
        gfx_fill_round_rect_gradient(c, x, y, w, h, 10.0f, top, bot, 1.0f);
        gfx_fill_round_rect(c, x + 0.75f, y + 0.75f, w - 1.5f, 1.1f, 0.55f, 0xFFFFFF, 0.22f);
    } else {
        gfx_fill_round_rect(c, x, y, w, h, 10.0f, hovered ? th->button_hover : th->button_bg, 1.0f);
        gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 9.5f, 1.0f,
                              th->button_border, 0.95f);
    }
}

static void draw_modal_button(App *a, float x, float y, float w, float h, int accent, int hovered,
                              const char *label) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    if (accent) {
        uint32_t top = mix_rgb(th->accent_bright, 0xFFFFFF, hovered ? 0.14f : 0.03f);
        uint32_t bot = hovered ? mix_rgb(th->accent, 0x000000, 0.05f) : th->accent;
        gfx_fill_round_rect_gradient(c, x, y, w, h, 10.0f, top, bot, 1.0f);
        gfx_draw_text(c, FONT_SANS_BOLD, 13,
                      x + (w - gfx_text_width(FONT_SANS_BOLD, 13, label, strlen(label), 0.0f)) * 0.5f,
                      centered_baseline(FONT_SANS_BOLD, 13, y + h * 0.5f), 0xFFFFFF, 0.98f,
                      label, strlen(label), 0.0f);
    } else {
        gfx_fill_round_rect(c, x, y, w, h, 10.0f, hovered ? th->button_hover : th->button_bg, 1.0f);
        gfx_stroke_round_rect(c, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 9.5f, 1.0f,
                              th->button_border, 0.95f);
        gfx_draw_text(c, FONT_SANS_BOLD, 13,
                      x + (w - gfx_text_width(FONT_SANS_BOLD, 13, label, strlen(label), 0.0f)) * 0.5f,
                      centered_baseline(FONT_SANS_BOLD, 13, y + h * 0.5f), th->ink, 0.95f,
                      label, strlen(label), 0.0f);
    }
}

static void render_background(App *a, Canvas *c) {
    const Theme *th = &a->th;
    float W = (float)a->win_w, H = (float)a->win_h;
    gfx_fill_vertical_gradient(c, 0.0f, 0.0f, W, H, th->bg_top, th->bg_bottom);
    gfx_radial_glow(c, W * 0.86f, -H * 0.06f, fmaxf(420.0f, W * 0.44f), th->glow1,
                    th->dark ? 0.26f : 0.40f);
    gfx_radial_glow(c, W * 0.06f, H * 1.04f, fmaxf(420.0f, W * 0.46f), th->glow2,
                    th->dark ? 0.30f : 0.36f);
    for (int i = 0; i < 3; i++) {
        float rr = 150.0f + (float)i * 58.0f;
        float cx = W - 70.0f, cy = 10.0f;
        const int segs = 64;
        float px = cx + cosf(0.35f) * rr, py = cy + sinf(0.35f) * rr;
        for (int k = 1; k <= segs; k++) {
            float ang = 0.35f + (3.14159265f * 0.5f) * (float)k / (float)segs;
            float nx = cx + cosf(ang) * rr, ny = cy + sinf(ang) * rr;
            gfx_draw_line(c, px, py, nx, ny, 1.0f, th->ink, th->dark ? 0.035f : 0.040f);
            px = nx;
            py = ny;
        }
    }
}

static void ensure_bg_cache(App *a) {
    if (a->bg_valid && a->bg_cache.w == a->win_w && a->bg_cache.h == a->win_h) return;
    if (a->bg_cache.w != a->win_w || a->bg_cache.h != a->win_h) {
        if (canvas_resize(&a->bg_cache, a->win_w, a->win_h) != 0) {
            a->bg_valid = 0;
            return;
        }
    }
    render_background(a, &a->bg_cache);
    a->bg_valid = 1;
}

/* ------------------------------------------------------------------ */
/* Top bar and status bar                                              */
/* ------------------------------------------------------------------ */

static int app_has_archive(const App *a) { return a->arc.kind != ARCHIVE_NONE; }

static void draw_topbar(App *a) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    float W = (float)a->win_w;
    float ch = TOPBAR_H;
    int has_arc = app_has_archive(a);
    int extract_enabled = has_arc && a->arc.nentries > 0;

    gfx_fill_rect(c, 0.0f, 0.0f, W, ch, th->card, 0.86f);

    /* brand tile: S + zipper */
    float ix = 22.0f, iy = 14.0f, is = 34.0f;
    gfx_shadow_round_rect(c, ix, iy + 2.0f, is, is, 10.0f, 8.0f, 3.0f, th->shadow,
                          th->dark ? 0.45f : 0.22f);
    uint32_t gtop = th->dark ? 0xFF9C70u : 0xE06A3E;
    uint32_t gbot = th->dark ? 0xF06E40u : 0xC34A26;
    gfx_fill_round_rect_gradient(c, ix, iy, is, is, 10.0f, gtop, gbot, 1.0f);
    gfx_fill_round_rect(c, ix + 0.75f, iy + 0.75f, is - 1.5f, 1.2f, 0.6f, 0xFFFFFF, 0.22f);
    gfx_draw_text(c, FONT_SANS_BOLD, 16, ix + 6.0f, iy + 22.0f, 0xFFFFFF, 1.0f, "S", 1, 0.0f);
    /* small download arrow in a tray: shrinking */
    gfx_draw_line(c, ix + 24.5f, iy + 8.5f, ix + 24.5f, iy + 18.0f, 2.0f, 0xFFFFFF, 0.95f);
    gfx_draw_line(c, ix + 20.5f, iy + 14.0f, ix + 24.5f, iy + 18.5f, 2.0f, 0xFFFFFF, 0.95f);
    gfx_draw_line(c, ix + 28.5f, iy + 14.0f, ix + 24.5f, iy + 18.5f, 2.0f, 0xFFFFFF, 0.95f);
    gfx_draw_line(c, ix + 19.5f, iy + 23.5f, ix + 29.5f, iy + 23.5f, 2.0f, 0xFFFFFF, 0.92f);
    gfx_draw_line(c, ix + 19.5f, iy + 21.0f, ix + 19.5f, iy + 23.5f, 2.0f, 0xFFFFFF, 0.92f);
    gfx_draw_line(c, ix + 29.5f, iy + 21.0f, ix + 29.5f, iy + 23.5f, 2.0f, 0xFFFFFF, 0.92f);

    float brand_x = ix + is + 10.0f;
    float brand_w = gfx_text_width(FONT_SANS_BOLD, 17, "shrinkpretty", 12, -0.1f);
    gfx_draw_text(c, FONT_SANS_BOLD, 17, brand_x, centered_baseline(FONT_SANS_BOLD, 17, ch * 0.5f),
                  th->ink, 1.0f, "shrinkpretty", 12, -0.1f);
    float div_x = brand_x + brand_w + 15.0f;
    gfx_fill_round_rect(c, div_x, 21.0f, 1.0f, 20.0f, 0.5f, th->border, 1.0f);

    if (a->chip_w > 20.0f) {
        int chip_hot = a->mouse_inside &&
                       point_in((float)a->mouse_x, (float)a->mouse_y, a->chip_x, a->chip_y,
                                a->chip_w, a->chip_h);
        gfx_fill_round_rect(c, a->chip_x, a->chip_y, a->chip_w, a->chip_h, 9.0f,
                            chip_hot ? th->button_hover : th->chip_bg, 1.0f);
        gfx_stroke_round_rect(c, a->chip_x + 0.5f, a->chip_y + 0.5f, a->chip_w - 1.0f,
                              a->chip_h - 1.0f, 8.5f, 1.0f, th->chip_border, 0.95f);
        draw_archive_icon(c, a->chip_x + 8.0f, a->chip_y + 7.0f, 16.0f,
                          has_arc ? th->accent : th->muted, 1.0f);
        const char *nm = has_arc && a->arc.name[0] ? a->arc.name : "No archive";
        draw_text_fit(c, FONT_SANS_BOLD, 12, a->chip_x + 28.0f,
                      centered_baseline(FONT_SANS_BOLD, 12, a->chip_y + a->chip_h * 0.5f),
                      a->chip_w - 40.0f, has_arc ? th->ink_soft : th->muted, 1.0f, 0.0f, nm);
    }

    int labels = W >= 1000.0f;
    for (int id = BTN_OPEN; id <= BTN_THEME; id++) {
        RectF r = a->btn[id];
        if (r.w <= 0.0f) continue;
        int enabled = (id != BTN_EXTRACT) || extract_enabled;
        int hot = (a->btn_hover == id) && enabled;
        float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        if (id == BTN_THEME) {
            draw_round_button_bg(a, r.x, r.y, r.w, r.h, hot, 0);
            if (th->dark) draw_sun_icon(c, cx, cy, th->ink_soft);
            else draw_moon_icon(c, cx, cy, th->ink_soft, hot ? th->button_hover : th->button_bg);
            continue;
        }
        int accent = (id == BTN_EXTRACT) && enabled;
        draw_round_button_bg(a, r.x, r.y, r.w, r.h, hot, accent);
        uint32_t fg = accent ? 0xFFFFFF : (!enabled ? th->faint : (hot ? th->ink : th->ink_soft));
        float fg_alpha = accent ? 0.98f : (enabled ? 0.95f : 0.55f);
        float ix0 = r.x + 13.0f;
        if (!labels) {
            switch (id) {
            case BTN_OPEN: draw_folder_icon(c, cx - 9.0f, cy - 7.0f, 18.0f, th->accent, 1.0f); break;
            case BTN_NEW: draw_plus_icon(c, cx, cy, th->ink_soft, 1.0f); break;
            case BTN_EXTRACT: draw_tray_icon(c, cx, cy, accent ? 0xFFFFFF : fg, accent ? 0.98f : 0.9f); break;
            default: break;
            }
            continue;
        }
        switch (id) {
        case BTN_OPEN:
            draw_folder_icon(c, ix0 + 1.0f, cy - 8.0f, 18.0f, th->accent, 1.0f);
            gfx_draw_text(c, FONT_SANS_BOLD, 13, ix0 + 25.0f,
                          centered_baseline(FONT_SANS_BOLD, 13, cy), fg, fg_alpha, "Open", 4, 0.0f);
            break;
        case BTN_NEW:
            draw_plus_icon(c, ix0 + 8.0f, cy, fg, enabled ? 0.92f : 0.55f);
            gfx_draw_text(c, FONT_SANS_BOLD, 13, ix0 + 25.0f,
                          centered_baseline(FONT_SANS_BOLD, 13, cy), fg, fg_alpha, "New", 3, 0.0f);
            break;
        case BTN_EXTRACT:
            draw_tray_icon(c, ix0 + 8.0f, cy - 0.2f, accent ? 0xFFFFFF : fg, accent ? 0.98f : 0.9f);
            gfx_draw_text(c, FONT_SANS_BOLD, 13, ix0 + 25.0f,
                          centered_baseline(FONT_SANS_BOLD, 13, cy), fg, fg_alpha, "Extract", 7,
                          0.0f);
            if (r.w >= 125.0f) {
                const char *kc = "F9";
                float kw = gfx_text_width(FONT_SANS_BOLD, 10, kc, 2, 0.2f) + 16.0f;
                float kx = r.x + r.w - 10.0f - kw, ky = cy - 10.5f;
                gfx_fill_round_rect(c, kx, ky, kw, 21.0f, 6.0f, 0x000000, 0.16f);
                gfx_stroke_round_rect(c, kx + 0.5f, ky + 0.5f, kw - 1.0f, 20.0f, 5.5f, 1.0f, 0xFFFFFF,
                                      0.28f);
                gfx_draw_text(c, FONT_SANS_BOLD, 10, kx + 8.0f,
                              centered_baseline(FONT_SANS_BOLD, 10, cy), 0xFFFFFF, 0.90f, kc, 2,
                              0.2f);
            }
            break;
        default:
            break;
        }
    }
    gfx_fill_rect(c, 0.0f, ch - 1.0f, W, 1.0f, th->border, 0.95f);
}

static void draw_statusbar(App *a, double now) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    float H = (float)a->win_h, W = (float)a->win_w;
    float y0 = H - STATUS_H;
    int mpx = 11;
    gfx_fill_rect(c, 0.0f, y0, W, STATUS_H, th->card, 0.72f);
    gfx_fill_rect(c, 0.0f, y0, W, 1.0f, th->border, 0.9f);
    float cy = y0 + STATUS_H * 0.5f;
    int has_arc = app_has_archive(a);

    /* Right side first, so the left hint can be clipped to the available room. */
    float rx = W - 22.0f;
    int show_f8 = a->panel_text && !a->panel_open;
    if (show_f8) {
        const char *hint = "F8 Output";
        float hw = gfx_text_width(FONT_SANS_BOLD, mpx, hint, strlen(hint), 0.25f);
        draw_text_right(c, FONT_SANS_BOLD, mpx, rx, centered_baseline(FONT_SANS_BOLD, mpx, cy),
                        th->muted, 0.9f, 0.25f, hint);
        gfx_fill_circle(c, rx - hw - 8.0f, cy, 1.6f, th->faint, 0.8f);
        rx -= hw + 22.0f;
    }
    if (has_arc) {
        char badge[96];
        snprintf(badge, sizeof(badge), "%s \xC2\xB7 %zu entr%s", archive_kind_name(a->arc.kind),
                 a->arc.nentries, a->arc.nentries == 1 ? "y" : "ies");
        float bw = gfx_text_width(FONT_SANS_BOLD, mpx, badge, strlen(badge), 0.25f);
        draw_text_right(c, FONT_SANS_BOLD, mpx, rx, centered_baseline(FONT_SANS_BOLD, mpx, cy),
                        th->muted, 1.0f, 0.25f, badge);
        gfx_fill_circle(c, rx - bw - 9.0f, cy, 3.3f, th->accent, 0.95f);
        rx -= bw + 22.0f;
    }
    float hint_max = rx - 22.0f - 14.0f;

    if (a->msg[0] && now < a->msg_until) {
        draw_text_fit(c, FONT_SANS_BOLD, mpx, 22.0f, centered_baseline(FONT_SANS_BOLD, mpx, cy),
                      hint_max, th->accent, 1.0f, 0.25f, a->msg);
    } else {
        const char *hint;
        if (!has_arc)
            hint = "Ctrl+O open an archive  \xC2\xB7  Ctrl+N create one";
        else if (a->arc.nentries == 0)
            hint = "This archive is empty  \xC2\xB7  Ctrl+N create one";
        else
            hint = "Space mark  \xC2\xB7  Enter mark  \xC2\xB7  F9 extract  \xC2\xB7  Ctrl+O open  \xC2\xB7  F2 theme";
        draw_text_fit(c, FONT_SANS, mpx, 22.0f, centered_baseline(FONT_SANS, mpx, cy), hint_max,
                      th->muted, 0.95f, 0.15f, hint);
    }
}

/* ------------------------------------------------------------------ */
/* Archive list card                                                   */
/* ------------------------------------------------------------------ */

static void count_phrase(size_t files, size_t dirs, char *out, size_t cap) {
    if (files && dirs)
        snprintf(out, cap, "%zu file%s, %zu folder%s", files, files == 1 ? "" : "s", dirs,
                 dirs == 1 ? "" : "s");
    else if (files)
        snprintf(out, cap, "%zu file%s", files, files == 1 ? "" : "s");
    else if (dirs)
        snprintf(out, cap, "%zu folder%s", dirs, dirs == 1 ? "" : "s");
    else
        snprintf(out, cap, "no entries");
}

static void archive_stats_line(const App *a, char *out, size_t cap) {
    const Archive *ar = &a->arc;
    char cnt[96], s1[32], s2[32];
    count_phrase(ar->nfiles, ar->ndirs, cnt, sizeof(cnt));
    archive_fmt_size(ar->total_size, s1, sizeof(s1));
    archive_fmt_size((uint64_t)ar->raw_len, s2, sizeof(s2));
    if (ar->kind == ARCHIVE_TAR)
        snprintf(out, cap, "%s \xC2\xB7 %s \xC2\xB7 %s", archive_kind_name(ar->kind), cnt, s1);
    else
        snprintf(out, cap, "%s \xC2\xB7 %s \xC2\xB7 %s \xE2\x86\x92 %s", archive_kind_name(ar->kind),
                 cnt, s1, s2);
}

static void draw_list_card(App *a) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    RectF r = a->list_card;
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    int has_arc = app_has_archive(a);

    gfx_shadow_round_rect(c, r.x, r.y + 8.0f, r.w, r.h, CARD_RADIUS, 36.0f, 12.0f, th->shadow,
                          th->dark ? 0.50f : 0.18f);
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, CARD_RADIUS, th->card, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, CARD_RADIUS - 0.5f,
                          1.0f, th->card_border, 1.0f);

    /* header */
    gfx_draw_text(c, FONT_SANS_BOLD, 10, r.x + 20.0f, r.y + 24.0f,
                  has_arc ? th->accent : th->muted, 0.98f, "ARCHIVE", 7, 1.7f);

    float pill_w = 0.0f;
    if (has_arc && a->marked_count > 0 && r.w > 300.0f) {
        char ptxt[48];
        snprintf(ptxt, sizeof(ptxt), "%d marked", a->marked_count);
        float tw = gfx_text_width(FONT_SANS_BOLD, 10, ptxt, strlen(ptxt), 0.2f);
        pill_w = tw + 18.0f;
        float px = r.x + r.w - 18.0f - pill_w, py = r.y + 17.0f, ph = 24.0f;
        gfx_fill_round_rect(c, px, py, pill_w, ph, 12.0f, th->accent_soft, 0.95f);
        gfx_draw_text(c, FONT_SANS_BOLD, 10, px + 9.0f, centered_baseline(FONT_SANS_BOLD, 10, py + ph * 0.5f),
                      th->accent, 1.0f, ptxt, strlen(ptxt), 0.2f);
    }

    const char *title = has_arc ? a->arc.name : "No archive open";
    float title_max = r.w - 40.0f - (pill_w > 0.0f ? pill_w + 10.0f : 0.0f);
    draw_text_fit(c, FONT_SANS_BOLD, 18, r.x + 20.0f, r.y + 49.0f, title_max, th->ink, 1.0f, 0.0f,
                  title);
    char stats[320];
    if (has_arc) {
        archive_stats_line(a, stats, sizeof(stats));
    } else {
        snprintf(stats, sizeof(stats),
                 "Ctrl+O opens a ZIP, TAR or gzip archive  \xC2\xB7  Ctrl+N creates one");
    }
    draw_text_fit(c, FONT_SANS, 11, r.x + 20.0f, r.y + 69.0f, r.w - 40.0f, th->muted, 1.0f, 0.15f,
                  stats);

    if (!has_arc) {
        /* welcome state */
        float area_y = r.y + LIST_HEADER_H + 8.0f;
        float area_h = r.y + r.h - area_y - 8.0f;
        float cx = r.x + r.w * 0.5f;
        float ty = area_y + area_h * 0.5f - 66.0f;
        if (ty < area_y + 10.0f) ty = area_y + 10.0f;
        float ts = 62.0f;
        gfx_shadow_round_rect(c, cx - ts * 0.5f, ty + 4.0f, ts, ts, 18.0f, 18.0f, 8.0f, th->shadow,
                              th->dark ? 0.50f : 0.22f);
        uint32_t gtop = th->dark ? 0xFF9C70u : 0xE06A3E;
        uint32_t gbot = th->dark ? 0xF06E40u : 0xC34A26;
        gfx_fill_round_rect_gradient(c, cx - ts * 0.5f, ty, ts, ts, 18.0f, gtop, gbot, 1.0f);
        draw_archive_icon(c, cx - 15.0f, ty + 14.0f, 30.0f, 0xFFFFFF, 0.96f);
        gfx_draw_text(c, FONT_SANS_BOLD, 19, cx - gfx_text_width(FONT_SANS_BOLD, 19,
                      "Open an archive to begin", 24, 0.0f) * 0.5f, ty + 98.0f, th->ink, 1.0f,
                      "Open an archive to begin", 24, 0.0f);
        const char *formats = "ZIP  \xC2\xB7  TAR  \xC2\xB7  TAR.GZ  \xC2\xB7  GZIP";
        float fw = gfx_text_width(FONT_MONO_BOLD, 11, formats, strlen(formats), 1.2f);
        gfx_draw_text(c, FONT_MONO_BOLD, 11, cx - fw * 0.5f, ty + 122.0f, th->muted, 0.95f,
                      formats, strlen(formats), 1.2f);
        const char *hint = "Press Ctrl+O to browse, or Ctrl+N to create one";
        float hw = gfx_text_width(FONT_SANS, 12, hint, strlen(hint), 0.1f);
        gfx_draw_text(c, FONT_SANS, 12, cx - hw * 0.5f, ty + 144.0f, th->muted, 0.9f, hint,
                      strlen(hint), 0.1f);
        return;
    }

    /* table header */
    float hy = a->table_head_y + TABLE_HEAD_H * 0.5f;
    gfx_fill_rect(c, r.x + 1.0f, a->table_head_y, r.w - 2.0f, TABLE_HEAD_H, th->table_head, 0.9f);
    gfx_fill_rect(c, r.x + 1.0f, a->table_head_y, r.w - 2.0f, 1.0f, th->hairline, 0.9f);
    gfx_fill_rect(c, r.x + 1.0f, a->table_head_y + TABLE_HEAD_H - 1.0f, r.w - 2.0f, 1.0f,
                  th->hairline, 0.8f);
    float lbl_base = centered_baseline(FONT_SANS_BOLD, 9, hy);
    gfx_draw_text(c, FONT_SANS_BOLD, 9, a->name_x, lbl_base, th->muted, 0.95f, "NAME", 4, 1.0f);
    draw_text_right(c, FONT_SANS_BOLD, 9, a->size_x + a->size_w, lbl_base, th->muted, 0.95f, 1.0f,
                    "SIZE");
    if (a->show_packed_col)
        draw_text_right(c, FONT_SANS_BOLD, 9, a->packed_x + a->packed_w, lbl_base, th->muted, 0.95f,
                        1.0f, "PACKED");
    gfx_draw_text(c, FONT_SANS_BOLD, 9, a->method_x, lbl_base, th->muted, 0.95f, "METHOD", 6, 1.0f);
    if (a->show_date_col)
        draw_text_right(c, FONT_SANS_BOLD, 9, a->date_x + a->date_w, lbl_base, th->muted, 0.95f, 1.0f,
                        "MODIFIED");

    if (a->arc.nentries == 0) {
        float area_y = a->row_y0;
        float area_h = r.y + r.h - area_y - 8.0f;
        draw_archive_icon(c, r.x + r.w * 0.5f - 15.0f, area_y + area_h * 0.5f - 44.0f, 30.0f,
                          th->muted, 0.7f);
        draw_centered_lines(c, r.x + 16.0f, area_y + 6.0f, r.w - 32.0f, area_h,
                            "This archive is empty.\nCtrl+N creates a new archive.", 12, th->muted,
                            0.95f);
        return;
    }

    /* rows */
    canvas_set_clip(c, (int)r.x, (int)a->row_y0, (int)(r.x + r.w), (int)(r.y + r.h - 4.0f));
    int nentries = (int)a->arc.nentries;
    for (int vis = 0; vis < a->rows_visible; vis++) {
        int idx = a->list_scroll + vis;
        if (idx >= nentries) break;
        ArchiveEntry *e = &a->arc.entries[idx];
        float ry = a->row_y0 + (float)vis * ROW_H;
        float rx = r.x + 10.0f, rw = r.w - 20.0f;
        int sel = idx == a->selected;
        int marked = a->marks && a->marks[idx];
        if (idx == a->hover_row && !sel) {
            gfx_fill_round_rect(c, rx, ry + 2.0f, rw, ROW_H - 4.0f, 9.0f, th->button_hover, 0.55f);
        }
        if (sel) {
            uint32_t sbg = mix_rgb(th->card, th->accent, th->dark ? 0.20f : 0.10f);
            gfx_fill_round_rect(c, rx, ry + 2.0f, rw, ROW_H - 4.0f, 9.0f, sbg, 1.0f);
            gfx_fill_round_rect(c, rx, ry + 8.0f, 3.0f, ROW_H - 16.0f, 1.5f, th->accent, 1.0f);
        }
        float cy = ry + ROW_H * 0.5f;

        /* mark checkbox */
        float cbx = a->mark_x, cby = cy - 7.5f, cbs = 15.0f;
        if (marked) {
            gfx_fill_round_rect(c, cbx, cby, cbs, cbs, 4.5f, th->accent, 1.0f);
            draw_check_icon(c, cbx + cbs * 0.5f, cby + cbs * 0.5f, 4.4f, 0xFFFFFF, 0.98f);
        } else {
            gfx_fill_round_rect(c, cbx, cby, cbs, cbs, 4.5f, mix_rgb(th->card, th->ink, 0.04f), 1.0f);
            gfx_stroke_round_rect(c, cbx + 0.5f, cby + 0.5f, cbs - 1.0f, cbs - 1.0f, 4.0f, 1.0f,
                                  th->chip_border, 0.95f);
        }

        /* entry type icon */
        uint32_t icon_col;
        if (e->type == ARC_DIR) {
            icon_col = th->accent;
            draw_folder_icon(c, a->icon_x, cy - 8.5f, 17.0f, icon_col, 1.0f);
        } else if (e->type == ARC_SYMLINK || e->type == ARC_LINK) {
            icon_col = warning_color(th);
            draw_link_icon(c, a->icon_x, cy - 8.5f, icon_col, 0.95f);
        } else if (e->type == ARC_OTHER) {
            icon_col = warning_color(th);
            draw_file_icon(c, a->icon_x, cy - 9.0f, icon_col, 0.9f);
        } else {
            icon_col = sel ? th->accent : th->muted;
            draw_file_icon(c, a->icon_x, cy - 9.0f, icon_col, 0.95f);
        }

        uint32_t name_col = e->unsafe ? warning_color(th) : (sel ? th->ink : th->ink_soft);
        draw_text_fit(c, e->type == ARC_DIR ? FONT_SANS_BOLD : FONT_SANS, 13, a->name_x,
                      centered_baseline(FONT_SANS, 13, cy), a->name_w, name_col, 1.0f, 0.0f,
                      e->name);

        char b1[32], b2[32];
        if (e->type == ARC_FILE) archive_fmt_size(e->size, b1, sizeof(b1));
        else snprintf(b1, sizeof(b1), "\xE2\x80\x94");
        draw_text_right(c, FONT_MONO, 10, a->size_x + a->size_w, centered_baseline(FONT_MONO, 10, cy),
                        th->muted, 0.95f, 0.0f, b1);
        if (a->show_packed_col) {
            if (e->type == ARC_FILE && e->has_packed) archive_fmt_size(e->packed, b2, sizeof(b2));
            else snprintf(b2, sizeof(b2), "\xE2\x80\x94");
            draw_text_right(c, FONT_MONO, 10, a->packed_x + a->packed_w,
                            centered_baseline(FONT_MONO, 10, cy), th->muted, 0.95f, 0.0f, b2);
        }
        const char *mlabel;
        uint32_t mcol = th->muted;
        if (e->type == ARC_DIR) mlabel = "\xE2\x80\x94";
        else if (e->type == ARC_SYMLINK) { mlabel = "Symlink"; mcol = warning_color(th); }
        else if (e->type == ARC_LINK) { mlabel = "Link"; mcol = warning_color(th); }
        else if (e->type == ARC_OTHER) { mlabel = "Other"; mcol = warning_color(th); }
        else if (e->encrypted) { mlabel = "Encrypted"; mcol = error_color(th); }
        else if (e->unsupported) { mlabel = e->method_label; mcol = warning_color(th); }
        else mlabel = e->method_label;
        draw_text_fit(c, FONT_SANS, 11, a->method_x, centered_baseline(FONT_SANS, 11, cy),
                      a->method_w, mcol, 0.95f, 0.0f, mlabel);
        if (a->show_date_col) {
            char ts[40];
            archive_fmt_time(e->mtime, ts, sizeof(ts));
            draw_text_right(c, FONT_MONO, 10, a->date_x + a->date_w,
                            centered_baseline(FONT_MONO, 10, cy), th->muted, 0.95f, 0.0f, ts);
        }
    }
    canvas_reset_clip(c);

    /* scrollbar */
    if (nentries > a->rows_visible) {
        float track_y = a->row_y0 + 4.0f;
        float track_h = a->rows_h - 8.0f;
        if (track_h > 20.0f) {
            float thumb_h = track_h * (float)a->rows_visible / (float)nentries;
            if (thumb_h < 30.0f) thumb_h = 30.0f;
            if (thumb_h > track_h) thumb_h = track_h;
            int max_scroll = nentries - a->rows_visible;
            float ty = track_y + (track_h - thumb_h) *
                       ((float)a->list_scroll / (float)(max_scroll > 0 ? max_scroll : 1));
            gfx_fill_round_rect(c, r.x + r.w - 9.0f, ty, 4.5f, thumb_h, 2.25f, th->scroll_thumb, 0.55f);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Preview card                                                        */
/* ------------------------------------------------------------------ */

static void split_selected_name(const char *name, char *dirbuf, size_t dcap, const char **base) {
    const char *slash = strrchr(name, '/');
    if (slash) {
        size_t n = (size_t)(slash - name);
        if (n >= dcap) n = dcap - 1;
        memcpy(dirbuf, name, n);
        dirbuf[n] = '\0';
        *base = slash + 1;
    } else {
        dirbuf[0] = '\0';
        *base = name;
    }
}

static void draw_preview_text(App *a) {
    Preview *p = &a->preview;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    float x = a->pv_code_x, y = a->pv_code_y, w = a->pv_code_w, h = a->pv_code_h;
    if (p->kind != PV_TEXT) return;
    if (p->nlines == 0) {
        draw_centered_lines(c, x, y, w, h, "Empty file", 12, th->code_muted, 0.95f);
        return;
    }
    float text_x0 = a->pv_text_x - 2.0f;
    float text_x1 = x + w - 10.0f;
    float y_clip0 = y + 1.0f;
    float y_clip1 = y + h - (a->pv_max_x > 0.5f ? 16.0f : 6.0f);
    int first = (int)floorf(p->scroll_y / a->pv_line_h);
    if (first < 0) first = 0;
    int rows = (int)ceilf(a->pv_text_h / a->pv_line_h) + 2;
    float yoff = -fmodf(p->scroll_y, a->pv_line_h);

    canvas_set_clip(c, (int)(x + 1.0f), (int)(y + 1.0f), (int)(x + w - 1.0f), (int)(y + h - 1.0f));
    for (int r = 0; r < rows; r++) {
        int idx = first + r;
        if (idx >= (int)p->nlines) break;
        PvLine *ln = &p->lines[idx];
        float ly = a->pv_text_y + (float)r * a->pv_line_h + yoff;
        float base = floorf(ly + ((a->pv_line_h - ((float)font_ascent(FONT_MONO, 12) +
                                                   (float)font_descent(FONT_MONO, 12))) * 0.5f) +
                            (float)font_ascent(FONT_MONO, 12) + 0.5f);
        char num[32];
        snprintf(num, sizeof(num), "%d", idx + 1);
        draw_text_right(c, FONT_MONO, 11,
                        a->pv_code_x + 12.0f + (float)a->pv_gutter_digits * a->pv_cell_w, base,
                        th->code_muted, 0.85f, 0.0f, num);

        canvas_set_clip(c, (int)text_x0, (int)y_clip0, (int)text_x1, (int)y_clip1);
        int state = ln->hstate;
        HlSpan spans[96];
        int nsp = hl_line(p->lang, p->text + ln->start, ln->len, &state, spans, 96);
        size_t at = 0;
        float tx = a->pv_text_x - p->scroll_x;
        for (int s = 0; s < nsp; s++) {
            if (spans[s].start < 0) continue;
            size_t ss = (size_t)spans[s].start;
            size_t se = ss + (size_t)(spans[s].len > 0 ? spans[s].len : 0);
            if (se > (size_t)ln->len) se = (size_t)ln->len;
            if (ss < at) ss = at;
            if (ss > at) {
                tx = gfx_draw_text(c, FONT_MONO, 12, tx, base, th->code_text, 0.95f,
                                   p->text + ln->start + at, ss - at, 0.0f);
                at = ss;
            }
            if (ss < se) {
                uint8_t col = spans[s].color;
                if (col >= HC_COLOR_COUNT) col = HC_TEXT;
                tx = gfx_draw_text(c, FONT_MONO, 12, tx, base, code_hl_color(col), 0.97f,
                                   p->text + ln->start + ss, se - ss, 0.0f);
                at = se;
            }
        }
        if (at < (size_t)ln->len) {
            tx = gfx_draw_text(c, FONT_MONO, 12, tx, base, th->code_text, 0.95f,
                               p->text + ln->start + at, (size_t)ln->len - at, 0.0f);
        }
        (void)tx;
        canvas_set_clip(c, (int)(x + 1.0f), (int)(y + 1.0f), (int)(x + w - 1.0f), (int)(y + h - 1.0f));
    }
    canvas_reset_clip(c);

    if (a->pv_max_y > 0.5f) {
        float track_y = y + 8.0f, track_h = h - 16.0f;
        float total_h = (float)p->nlines * a->pv_line_h;
        if (total_h < 1.0f) total_h = 1.0f;
        float thumb_h = track_h * a->pv_text_h / total_h;
        if (thumb_h < 24.0f) thumb_h = 24.0f;
        if (thumb_h > track_h) thumb_h = track_h;
        float ty = track_y + (track_h - thumb_h) * (p->scroll_y / a->pv_max_y);
        gfx_fill_round_rect(c, x + w - 9.0f, ty, 4.0f, thumb_h, 2.0f, th->code_muted, 0.55f);
    }
    if (a->pv_max_x > 0.5f) {
        float track_x = x + 10.0f, track_w = w - 24.0f;
        float content_w = (float)p->max_cols * a->pv_cell_w;
        if (content_w < 1.0f) content_w = 1.0f;
        float thumb_w = track_w * a->pv_text_w / content_w;
        if (thumb_w < 30.0f) thumb_w = 30.0f;
        if (thumb_w > track_w) thumb_w = track_w;
        float tx = track_x + (track_w - thumb_w) * (p->scroll_x / a->pv_max_x);
        gfx_fill_round_rect(c, tx, y + h - 9.0f, thumb_w, 4.0f, 2.0f, th->code_muted, 0.55f);
    }
}

static void draw_preview_card(App *a) {
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    RectF r = a->prev_card;
    if (!a->show_preview) return;
    if (r.w <= 0.0f || r.h <= 0.0f) return;

    gfx_shadow_round_rect(c, r.x, r.y + 8.0f, r.w, r.h, CARD_RADIUS, 36.0f, 12.0f, th->shadow,
                          th->dark ? 0.50f : 0.18f);
    gfx_fill_round_rect(c, r.x, r.y, r.w, r.h, CARD_RADIUS, th->card, 1.0f);
    gfx_stroke_round_rect(c, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, CARD_RADIUS - 0.5f,
                          1.0f, th->card_border, 1.0f);

    if (a->selected < 0 || (size_t)a->selected >= a->arc.nentries) {
        float area_y = r.y + 20.0f;
        draw_archive_icon(c, r.x + r.w * 0.5f - 17.0f, area_y + 20.0f, 34.0f, th->muted, 0.55f);
        const char *msg = a->arc.nentries == 0 ? "This archive has no entries." :
                          "Select an entry to see its details and a preview.";
        draw_centered_lines(c, r.x + 18.0f, area_y + 64.0f, r.w - 36.0f, r.h - (area_y - r.y) - 78.0f,
                            msg, 12, th->muted, 0.95f);
        return;
    }

    const ArchiveEntry *e = &a->arc.entries[a->selected];
    char dirbuf[512];
    const char *bn = NULL;
    split_selected_name(e->name, dirbuf, sizeof(dirbuf), &bn);

    /* type icon + title + location */
    if (e->type == ARC_DIR) draw_folder_icon(c, r.x + 18.0f, r.y + 16.0f, 17.0f, th->accent, 1.0f);
    else if (e->type == ARC_SYMLINK || e->type == ARC_LINK)
        draw_link_icon(c, r.x + 17.0f, r.y + 14.0f, warning_color(th), 0.95f);
    else if (e->unsafe) draw_file_icon(c, r.x + 17.0f, r.y + 13.0f, warning_color(th), 0.95f);
    else draw_file_icon(c, r.x + 17.0f, r.y + 13.0f, th->muted, 0.95f);
    draw_text_fit(c, FONT_SANS_BOLD, 14, r.x + 40.0f, r.y + 31.0f, r.w - 58.0f, th->ink, 1.0f,
                  0.0f, bn ? bn : e->name);
    const char *loc = dirbuf[0] ? dirbuf : (e->type == ARC_DIR ? "folder" : "archive root");
    draw_text_fit(c, FONT_MONO, 10, r.x + 40.0f, r.y + 48.0f, r.w - 58.0f, th->muted, 0.95f, 0.0f,
                  loc);
    gfx_fill_rect(c, r.x + 16.0f, r.y + PREVIEW_META_Y, r.w - 32.0f, 1.0f, th->hairline, 0.9f);

    /* metadata grid */
    char s1[40] = "\xE2\x80\x94", s2[40] = "\xE2\x80\x94", s3[40], s4[40], s5[40], s6[40];
    if (e->type == ARC_FILE) archive_fmt_size(e->size, s1, sizeof(s1));
    if (e->type == ARC_FILE && e->has_packed) archive_fmt_size(e->packed, s2, sizeof(s2));
    const char *method;
    if (e->type == ARC_DIR) method = "Folder";
    else if (e->type == ARC_SYMLINK) method = "Symbolic link";
    else if (e->type == ARC_LINK) method = "Hard link";
    else if (e->type == ARC_OTHER) method = "Special file";
    else if (e->encrypted) method = "Encrypted";
    else method = e->method_label;
    snprintf(s3, sizeof(s3), "%s", method);
    if (e->type == ARC_FILE && e->has_packed && e->size > 0) {
        int pct = 0;
        if (e->packed < e->size)
            pct = (int)((1.0 - (double)e->packed / (double)e->size) * 100.0 + 0.5);
        if (e->packed > e->size) snprintf(s4, sizeof(s4), "no saving");
        else snprintf(s4, sizeof(s4), "%d%% saved", pct);
    } else {
        snprintf(s4, sizeof(s4), "\xE2\x80\x94");
    }
    archive_fmt_time(e->mtime, s5, sizeof(s5));
    if (e->type == ARC_FILE && e->has_crc) snprintf(s6, sizeof(s6), "0x%08X", (unsigned)e->crc);
    else snprintf(s6, sizeof(s6), "\xE2\x80\x94");

    float col1 = r.x + 18.0f;
    float col_w = (r.w - 36.0f - 14.0f) * 0.5f;
    float col2 = r.x + 18.0f + col_w + 14.0f;
    static const char *labels[6] = { "SIZE", "PACKED", "METHOD", "RATIO", "MODIFIED", "CRC-32" };
    const char *values[6] = { s1, s2, s3, s4, s5, s6 };
    for (int i = 0; i < 6; i++) {
        int row = i / 2, col = i % 2;
        float lx = col == 0 ? col1 : col2;
        float lb = r.y + 76.0f + (float)row * 34.0f;
        float vb = lb + 17.0f;
        gfx_draw_text(c, FONT_SANS_BOLD, 9, lx, lb, th->muted, 0.95f, labels[i], strlen(labels[i]),
                      1.0f);
        uint32_t vc = th->ink_soft;
        if (i == 2) {
            if (e->encrypted) vc = error_color(th);
            else if (e->unsupported || e->type == ARC_SYMLINK || e->type == ARC_LINK ||
                     e->type == ARC_OTHER) vc = warning_color(th);
        }
        if (i == 5) draw_text_fit(c, FONT_MONO, 11, lx, vb, col_w, vc, 1.0f, 0.0f, values[i]);
        else draw_text_fit(c, i == 4 ? FONT_MONO : FONT_SANS, i == 4 ? 11 : 12, lx, vb, col_w, vc,
                           1.0f, 0.0f, values[i]);
    }
    gfx_fill_rect(c, r.x + 16.0f, r.y + 172.0f, r.w - 32.0f, 1.0f, th->hairline, 0.9f);

    gfx_draw_text(c, FONT_SANS_BOLD, 9, r.x + 18.0f, r.y + 190.0f, th->muted, 0.95f, "PREVIEW", 7,
                  1.4f);
    char tag[64] = "";
    uint32_t tag_col = warning_color(th);
    if (e->unsafe) snprintf(tag, sizeof(tag), "UNSAFE PATH");
    else if (e->encrypted) { snprintf(tag, sizeof(tag), "ENCRYPTED"); tag_col = error_color(th); }
    else if (e->unsupported) snprintf(tag, sizeof(tag), "UNSUPPORTED");
    else if (a->preview.kind == PV_IMAGE) snprintf(tag, sizeof(tag), "%d \xC3\x97 %d", a->preview.img_w,
                                                  a->preview.img_h);
    if (tag[0]) {
        draw_text_right(c, FONT_SANS_BOLD, 9, r.x + r.w - 18.0f, r.y + 190.0f, tag_col, 0.95f, 1.0f,
                        tag);
    }

    /* preview panel */
    gfx_fill_round_rect(c, a->pv_code_x, a->pv_code_y, a->pv_code_w, a->pv_code_h, 10.0f,
                        th->code_panel, 1.0f);
    gfx_stroke_round_rect(c, a->pv_code_x + 0.5f, a->pv_code_y + 0.5f, a->pv_code_w - 1.0f,
                          a->pv_code_h - 1.0f, 9.5f, 1.0f, th->code_border, 0.95f);

    if (a->preview.kind == PV_TEXT) {
        draw_preview_text(a);
    } else if (a->preview.kind == PV_IMAGE && a->preview.img) {
        float avail_w = a->pv_code_w - 24.0f, avail_h = a->pv_code_h - 24.0f;
        float sc = 1.0f;
        if (a->preview.img_w > 0 && a->preview.img_h > 0) {
            float sw = avail_w / (float)a->preview.img_w;
            float sh = avail_h / (float)a->preview.img_h;
            sc = sw < sh ? sw : sh;
            if (sc > 2.0f) sc = 2.0f;
        }
        float dw = (float)a->preview.img_w * sc, dh = (float)a->preview.img_h * sc;
        float ix = a->pv_code_x + (a->pv_code_w - dw) * 0.5f;
        float iy = a->pv_code_y + (a->pv_code_h - dh) * 0.5f;
        canvas_set_clip(c, (int)(a->pv_code_x + 4.0f), (int)(a->pv_code_y + 4.0f),
                        (int)(a->pv_code_x + a->pv_code_w - 4.0f),
                        (int)(a->pv_code_y + a->pv_code_h - 4.0f));
        gfx_draw_image_rounded(c, a->preview.img, a->preview.img_w, a->preview.img_h, ix, iy, dw, dh,
                               8.0f, 1.0f);
        canvas_reset_clip(c);
    } else if (a->preview.kind == PV_INFO) {
        draw_centered_lines(c, a->pv_code_x, a->pv_code_y, a->pv_code_w, a->pv_code_h,
                            a->preview.info, 12, th->code_muted, 0.95f);
    } else {
        draw_centered_lines(c, a->pv_code_x, a->pv_code_y, a->pv_code_w, a->pv_code_h,
                            "No preview", 12, th->code_muted, 0.95f);
    }
}

/* ------------------------------------------------------------------ */
/* Output panel                                                        */
/* ------------------------------------------------------------------ */

static const char *panel_state_label(const App *a) {
    switch (a->panel_state) {
    case LOG_OK: return "SUCCESS";
    case LOG_FAIL: return "FAILED";
    case LOG_INFO: return "INFO";
    default: return "OUTPUT";
    }
}

static uint32_t panel_state_color(const App *a) {
    switch (a->panel_state) {
    case LOG_OK: return 0x8FD3A3;
    case LOG_FAIL: return 0xFF7B72;
    case LOG_INFO: return 0xE3B341;
    default: return 0xDCE3EE;
    }
}

static void draw_output_panel(App *a) {
    if (!a->panel_open || a->panel_h <= 0.0f) return;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    float px = a->panel_x, py = a->panel_y, pw = a->panel_w, ph = a->panel_h;
    uint32_t stc = panel_state_color(a);

    gfx_shadow_round_rect(c, px, py + 6.0f, pw, ph, 14.0f, 26.0f, 10.0f, th->shadow,
                          th->dark ? 0.45f : 0.18f);
    gfx_fill_round_rect(c, px, py, pw, ph, 14.0f, th->code_panel, 1.0f);
    gfx_stroke_round_rect(c, px + 0.5f, py + 0.5f, pw - 1.0f, ph - 1.0f, 13.5f, 1.0f, th->code_border,
                          0.95f);
    gfx_fill_round_rect(c, px + 1.0f, py + 1.0f, pw - 2.0f, PANEL_HEADER_H + 12.0f, 12.0f,
                        th->code_header, 1.0f);
    gfx_fill_rect(c, px + 1.0f, py + PANEL_HEADER_H - 11.0f, pw - 2.0f, 11.0f, th->code_header, 1.0f);
    gfx_fill_rect(c, px + 1.0f, py + PANEL_HEADER_H, pw - 2.0f, 1.0f, th->code_border, 0.9f);

    float cy = py + PANEL_HEADER_H * 0.5f;
    draw_terminal_icon(c, px + 18.0f, cy, th->code_muted, 1.0f);
    float tx = px + 36.0f;
    gfx_draw_text(c, FONT_SANS_BOLD, 10, tx, centered_baseline(FONT_SANS_BOLD, 10, cy), th->code_muted,
                  0.98f, "OUTPUT", 6, 1.5f);
    tx += gfx_text_width(FONT_SANS_BOLD, 10, "OUTPUT", 6, 1.5f) + 14.0f;

    const char *sl = panel_state_label(a);
    float sw = gfx_text_width(FONT_SANS_BOLD, 10, sl, strlen(sl), 0.9f) + 18.0f;
    float sh = 21.0f;
    float sy = cy - sh * 0.5f;
    uint32_t pill_bg = mix_rgb(th->code_header, stc, 0.22f);
    gfx_fill_round_rect(c, tx, sy, sw, sh, 10.5f, pill_bg, 1.0f);
    gfx_stroke_round_rect(c, tx + 0.5f, sy + 0.5f, sw - 1.0f, sh - 1.0f, 10.0f, 1.0f, stc, 0.55f);
    gfx_draw_text(c, FONT_SANS_BOLD, 10, tx + 9.0f, centered_baseline(FONT_SANS_BOLD, 10, cy), stc,
                  1.0f, sl, strlen(sl), 0.9f);
    tx += sw + 14.0f;

    float clx = px + pw - 14.0f - 28.0f, cly = py + 4.0f;
    if (a->hover_panel_close) gfx_fill_round_rect(c, clx, cly, 28.0f, 28.0f, 8.0f, th->code_border, 0.55f);
    draw_close_icon(c, clx + 14.0f, cly + 14.0f, 4.6f, a->hover_panel_close ? 0xFFFFFF : th->code_muted,
                    0.95f);

    if (a->panel_summary[0]) {
        float room = clx - 10.0f - tx;
        if (room > 40.0f) {
            float tw = gfx_text_width(FONT_MONO, 10, a->panel_summary, strlen(a->panel_summary), 0.0f);
            if (tw <= room)
                gfx_draw_text(c, FONT_MONO, 10, clx - 10.0f - tw, centered_baseline(FONT_MONO, 10, cy),
                              th->code_muted, 0.95f, a->panel_summary, strlen(a->panel_summary), 0.0f);
        }
    }

    if (!a->panel_text) return;
    float bx = px + 16.0f;
    float by = a->panel_body_y;
    float bh = a->panel_body_h;
    canvas_set_clip(c, (int)bx, (int)by, (int)(px + pw - 12.0f), (int)(py + ph - 8.0f));
    int cpx = 11;
    float clh = 18.0f;
    int first = (int)floorf(a->panel_scroll / clh);
    if (first < 0) first = 0;
    int rows = (int)ceilf(bh / clh) + 2;
    const char *p = a->panel_text;
    int idx = 0;
    while (*p && idx < first + rows) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (idx >= first) {
            float ly = by + 7.0f + (float)(idx - first) * clh - fmodf(a->panel_scroll, clh);
            float base = floorf(ly + ((clh - ((float)font_ascent(FONT_MONO, cpx) +
                                             (float)font_descent(FONT_MONO, cpx))) * 0.5f) +
                                (float)font_ascent(FONT_MONO, cpx) + 0.5f);
            char line[1200];
            size_t cp = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
            memcpy(line, p, cp);
            line[cp] = '\0';
            uint32_t col = th->code_text;
            float alpha = 0.94f;
            if (strstr(line, "failed") || strstr(line, "Failed") || strstr(line, "error"))
                { col = 0xFF7B72; alpha = 1.0f; }
            else if (strstr(line, "skipped"))
                { col = 0xE3B341; alpha = 1.0f; }
            else if (strncmp(line, "Extracted ", 10) == 0 || strncmp(line, "Created ", 8) == 0 ||
                     strncmp(line, "Opened ", 7) == 0)
                { col = 0x8FD3A3; alpha = 1.0f; }
            else if (strncmp(line, "Destination:", 12) == 0 || strncmp(line, "Creating ", 9) == 0)
                { col = 0x8FA3BF; alpha = 0.95f; }
            gfx_draw_text(c, FONT_MONO, cpx, bx, base, col, alpha, line, cp, 0.0f);
        }
        if (!e) break;
        p = e + 1;
        idx++;
    }
    if (a->panel_max_scroll > 0.5f) {
        float track_y = by + 4.0f, track_h = bh - 12.0f;
        if (track_h > 10.0f) {
            float thh = track_h * (bh / ((float)a->panel_lines * clh + 10.0f));
            if (thh < 24.0f) thh = 24.0f;
            if (thh > track_h) thh = track_h;
            float thy = track_y + (track_h - thh) * (a->panel_scroll / a->panel_max_scroll);
            gfx_fill_round_rect(c, px + pw - 9.0f, thy, 4.0f, thh, 2.0f, th->scroll_thumb, 0.6f);
        }
    }
    canvas_reset_clip(c);
}

/* ------------------------------------------------------------------ */
/* Picker modal                                                        */
/* ------------------------------------------------------------------ */

static void draw_picker(App *a) {
    Picker *p = &a->picker;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    PickerGeom g = picker_geom(a);
    p->rows = g.rows;

    canvas_reset_clip(c);
    gfx_fill_rect(c, 0.0f, 0.0f, (float)a->win_w, (float)a->win_h, th->scrim,
                  th->dark ? 0.64f : 0.40f);
    gfx_shadow_round_rect(c, g.mx, g.my + 8.0f, g.mw, g.mh, 18.0f, 46.0f, 16.0f, th->shadow,
                          th->dark ? 0.55f : 0.30f);
    gfx_fill_round_rect(c, g.mx, g.my, g.mw, g.mh, 18.0f, th->card, 1.0f);
    gfx_stroke_round_rect(c, g.mx + 0.5f, g.my + 0.5f, g.mw - 1.0f, g.mh - 1.0f, 17.5f, 1.0f,
                          th->border, 1.0f);

    const char *title = p->mode == PICKER_CREATE ? "Add files to a new archive" : "Open an archive";
    gfx_draw_text(c, FONT_SANS_BOLD, 17, g.mx + 24.0f, g.my + 30.0f, th->ink, 1.0f, title,
                  strlen(title), 0.0f);
    draw_text_tail(c, FONT_MONO, 11, g.mx + 24.0f, g.my + 50.0f, g.mw - 84.0f, th->muted, 1.0f, p->dir);

    float cbx = g.mx + g.mw - 44.0f, cby = g.my + 15.0f;
    int close_hover = point_in((float)a->mouse_x, (float)a->mouse_y, cbx, cby, 30.0f, 30.0f);
    if (close_hover) gfx_fill_round_rect(c, cbx, cby, 30.0f, 30.0f, 8.0f, th->button_hover, 1.0f);
    draw_close_icon(c, cbx + 15.0f, cby + 15.0f, 5.0f, close_hover ? th->ink : th->muted, 1.0f);
    gfx_fill_rect(c, g.mx + 16.0f, g.list_y - 8.0f, g.mw - 32.0f, 1.0f, th->border, 0.9f);

    int create = p->mode == PICKER_CREATE;
    float icon_dx = create ? 44.0f : 16.0f;
    float name_dx = create ? 74.0f : 44.0f;

    canvas_set_clip(c, (int)g.list_x, (int)g.list_y, (int)(g.list_x + g.list_w),
                    (int)(g.list_y + g.list_h));
    if (p->nentries == 0) {
        const char *msg = p->msg == 1 ? "Cannot open this folder" : "This folder is empty";
        float tw = gfx_text_width(FONT_SANS, 14, msg, strlen(msg), 0.0f);
        gfx_draw_text(c, FONT_SANS, 14, g.list_x + (g.list_w - tw) * 0.5f,
                      g.list_y + g.list_h * 0.5f, th->muted, 1.0f, msg, strlen(msg), 0.0f);
    } else {
        for (int r = 0; r < g.rows; r++) {
            int idx = p->scroll + r;
            if (idx >= p->nentries) break;
            PickerEntry *e = &p->entries[idx];
            float ry = g.list_y + (float)r * 36.0f;
            float rx = g.list_x + 2.0f, rw = g.list_w - 8.0f;
            int sel = idx == p->selected;
            int is_up = strcmp(e->name, "..") == 0;
            char full[2048] = "";
            int marked = 0;
            if (create && !is_up && join_path_buf(full, sizeof(full), p->dir, e->name) == 0)
                marked = picker_is_marked(p, full);
            if (sel) {
                uint32_t sbg = mix_rgb(th->card, th->accent, th->dark ? 0.20f : 0.10f);
                gfx_fill_round_rect(c, rx, ry + 2.0f, rw, 32.0f, 9.0f, sbg, 1.0f);
                gfx_fill_round_rect(c, rx, ry + 8.0f, 3.0f, 20.0f, 1.5f, th->accent, 1.0f);
            }
            float cy = ry + 18.0f;
            if (create && !is_up) {
                float cb = rx + 14.0f, cbb = cy - 8.0f, cbs = 16.0f;
                if (marked) {
                    gfx_fill_round_rect(c, cb, cbb, cbs, cbs, 4.5f, th->accent, 1.0f);
                    draw_check_icon(c, cb + cbs * 0.5f, cbb + cbs * 0.5f, 4.6f, 0xFFFFFF, 0.98f);
                } else {
                    gfx_fill_round_rect(c, cb, cbb, cbs, cbs, 4.5f,
                                        mix_rgb(th->card, th->ink, 0.04f), 1.0f);
                    gfx_stroke_round_rect(c, cb + 0.5f, cbb + 0.5f, cbs - 1.0f, cbs - 1.0f, 4.0f,
                                          1.0f, th->chip_border, 0.95f);
                }
            }
            float icon_x = rx + icon_dx;
            if (e->is_dir) {
                draw_folder_icon(c, icon_x, cy - 8.5f, 18.0f, th->accent, sel ? 1.0f : 0.80f);
            } else {
                uint32_t fcol = (p->mode == PICKER_OPEN && is_archive_file_name(e->name))
                                    ? th->accent
                                    : (sel ? th->accent : th->muted);
                draw_file_icon(c, icon_x - 1.0f, cy - 8.5f, fcol, 1.0f);
            }
            float name_x = rx + name_dx;
            float right_reserve = 78.0f;
            draw_text_fit(c, e->is_dir ? FONT_SANS_BOLD : FONT_SANS, 14, name_x,
                          floorf(cy + 5.0f + 0.5f), rw - name_dx - right_reserve,
                          sel ? th->ink : th->ink_soft, 1.0f, 0.0f, e->name);
            if (e->is_dir) {
                draw_chevron_right(c, rx + rw - 20.0f, cy, 4.6f, sel ? th->accent : th->faint, 1.0f);
            } else {
                char szbuf[32];
                archive_fmt_size((uint64_t)(e->size < 0 ? 0 : e->size), szbuf, sizeof(szbuf));
                draw_text_right(c, FONT_SANS, 11, rx + rw - 14.0f, cy + 4.0f, th->muted, 1.0f, 0.0f,
                                szbuf);
            }
        }
    }
    canvas_reset_clip(c);

    if (p->nentries > g.rows) {
        float track_y = g.list_y + 6.0f, track_h = g.list_h - 12.0f;
        float thh = track_h * (float)g.rows / (float)p->nentries;
        if (thh < 28.0f) thh = 28.0f;
        if (thh > track_h) thh = track_h;
        float thy = track_y + (track_h - thh) * (float)p->scroll /
                    (float)(p->nentries - g.rows > 0 ? p->nentries - g.rows : 1);
        gfx_fill_round_rect(c, g.list_x + g.list_w - 6.0f, thy, 4.0f, thh, 2.0f, th->scroll_thumb, 0.55f);
    }

    const char *hint = create
        ? "Space mark  \xC2\xB7  Enter open / next  \xC2\xB7  Backspace up  \xC2\xB7  Esc close"
        : "\xE2\x86\x91\xE2\x86\x93 navigate  \xC2\xB7  Enter open  \xC2\xB7  Backspace up  \xC2\xB7  Esc close";
    float hint_w = g.mw - 48.0f;
    if (g.has_fn) hint_w = g.fn_x - 16.0f - (g.mx + 24.0f);
    else hint_w = g.mw - 150.0f;
    draw_text_fit(c, FONT_SANS, 11, g.mx + 24.0f, g.my + g.mh - 16.0f, hint_w, th->muted, 1.0f, 0.2f,
                  hint);
    if (g.has_fn) {
        char btn[48];
        snprintf(btn, sizeof(btn), "Next (%d)", p->nmarks);
        int hot = point_in((float)a->mouse_x, (float)a->mouse_y, g.fn_x, g.fn_y, g.fn_w, g.fn_h);
        draw_modal_button(a, g.fn_x, g.fn_y, g.fn_w, g.fn_h, 1, hot, btn);
    } else {
        char cnt[48];
        if (create) snprintf(cnt, sizeof(cnt), "%d marked", p->nmarks);
        else {
            int count = p->nentries - (p->nentries > 0 && strcmp(p->entries[0].name, "..") == 0 ? 1 : 0);
            snprintf(cnt, sizeof(cnt), "%d item%s", count, count == 1 ? "" : "s");
        }
        draw_text_right(c, FONT_SANS_BOLD, 11, g.mx + g.mw - 22.0f, g.my + g.mh - 16.0f, th->muted,
                        1.0f, 0.3f, cnt);
    }
}

/* ------------------------------------------------------------------ */
/* Path prompt modal                                                   */
/* ------------------------------------------------------------------ */

static void draw_prompt(App *a) {
    Prompt *s = &a->prompt;
    Canvas *c = &a->canvas;
    const Theme *th = &a->th;
    PromptGeom g = prompt_geom(a);
    canvas_reset_clip(c);
    gfx_fill_rect(c, 0.0f, 0.0f, (float)a->win_w, (float)a->win_h, th->scrim,
                  th->dark ? 0.64f : 0.40f);
    gfx_shadow_round_rect(c, g.mx, g.my + 8.0f, g.mw, g.mh, 18.0f, 44.0f, 16.0f, th->shadow,
                          th->dark ? 0.55f : 0.30f);
    gfx_fill_round_rect(c, g.mx, g.my, g.mw, g.mh, 18.0f, th->card, 1.0f);
    gfx_stroke_round_rect(c, g.mx + 0.5f, g.my + 0.5f, g.mw - 1.0f, g.mh - 1.0f, 17.5f, 1.0f,
                          th->border, 1.0f);

    gfx_draw_text(c, FONT_SANS_BOLD, 18, g.mx + 24.0f, g.my + 32.0f, th->ink, 1.0f, s->title,
                  strlen(s->title), 0.0f);
    draw_text_fit(c, FONT_SANS, 12, g.mx + 24.0f, g.my + 54.0f, g.mw - 48.0f, th->muted, 1.0f, 0.0f,
                  s->subtitle);

    /* input */
    gfx_fill_round_rect(c, g.in_x, g.in_y, g.in_w, g.in_h, 10.0f, th->button_bg, 1.0f);
    gfx_stroke_round_rect(c, g.in_x + 0.75f, g.in_y + 0.75f, g.in_w - 1.5f, g.in_h - 1.5f, 9.5f,
                          1.5f, th->accent, 0.9f);
    int mpx = 13;
    float cell = font_glyph(FONT_MONO, mpx, 'M')->advance;
    if (cell <= 0.0f) cell = 8.0f;
    float prefix_w = 0.0f;
    if (s->len > 0) prefix_w = gfx_text_width(FONT_MONO, mpx, s->text, (size_t)s->cursor, 0.0f);
    float inner_w = g.in_w - 26.0f;
    float hscroll = prefix_w > inner_w - 12.0f ? prefix_w - (inner_w - 12.0f) : 0.0f;
    float tb = centered_baseline(FONT_MONO, mpx, g.in_y + g.in_h * 0.5f);
    canvas_set_clip(c, (int)(g.in_x + 12.0f), (int)g.in_y, (int)(g.in_x + g.in_w - 12.0f),
                    (int)(g.in_y + g.in_h));
    if (s->len > 0)
        gfx_draw_text(c, FONT_MONO, mpx, g.in_x + 13.0f - hscroll, tb, th->ink, 1.0f, s->text,
                      (size_t)s->len, 0.0f);
    if (s->cursor == 0) prefix_w = 0.0f;
    float caret_x = g.in_x + 13.0f - hscroll + prefix_w;
    gfx_fill_round_rect(c, caret_x, tb - (float)font_ascent(FONT_MONO, mpx) - 1.0f, 2.0f,
                        (float)(font_ascent(FONT_MONO, mpx) + font_descent(FONT_MONO, mpx)) + 2.0f,
                        1.0f, th->accent_bright, 0.95f);
    canvas_reset_clip(c);

    if (s->error[0]) {
        draw_text_fit(c, FONT_SANS_BOLD, 12, g.mx + 24.0f, g.my + 140.0f, g.mw - 48.0f,
                      error_color(th), 1.0f, 0.0f, s->error);
    } else {
        const char *hint = s->kind == PROMPT_SAVE_NEW
            ? "Enter creates the archive  \xC2\xB7  Ctrl+U clears  \xC2\xB7  Esc cancels"
            : "Enter extracts  \xC2\xB7  Ctrl+U clears  \xC2\xB7  Esc cancels";
        draw_text_fit(c, FONT_SANS, 12, g.mx + 24.0f, g.my + 140.0f, g.mw - 48.0f, th->muted, 0.95f,
                      0.0f, hint);
    }

    int hot_action = point_in((float)a->mouse_x, (float)a->mouse_y, g.action_x, g.action_y,
                              g.action_w, g.action_h);
    int hot_cancel = point_in((float)a->mouse_x, (float)a->mouse_y, g.cancel_x, g.cancel_y,
                              g.cancel_w, g.cancel_h);
    draw_modal_button(a, g.cancel_x, g.cancel_y, g.cancel_w, g.cancel_h, 0, hot_cancel, "Cancel");
    draw_modal_button(a, g.action_x, g.action_y, g.action_w, g.action_h, 1, hot_action,
                      s->action[0] ? s->action : "OK");
}

/* ------------------------------------------------------------------ */
/* Main rendering                                                      */
/* ------------------------------------------------------------------ */

static void render_app(App *a) {
    if (!a->canvas.px || a->canvas.w != a->win_w || a->canvas.h != a->win_h) {
        if (canvas_resize(&a->canvas, a->win_w, a->win_h) != 0) return;
    }
    app_update_geom(a);
    ensure_bg_cache(a);
    if (a->bg_valid) memcpy(a->canvas.px, a->bg_cache.px,
                            (size_t)a->win_w * (size_t)a->win_h * 4u);
    else render_background(a, &a->canvas);
    canvas_reset_clip(&a->canvas);

    draw_list_card(a);
    if (a->show_preview) draw_preview_card(a);
    if (a->panel_open) draw_output_panel(a);
    draw_topbar(a);
    draw_statusbar(a, now_sec());
    if (a->picker.open) draw_picker(a);
    else if (a->prompt.open) draw_prompt(a);
    a->dirty = 0;
}

/* ------------------------------------------------------------------ */
/* Picker state                                                        */
/* ------------------------------------------------------------------ */

static int picker_is_marked(const Picker *p, const char *fullpath) {
    for (int i = 0; i < p->nmarks; i++)
        if (strcmp(p->marks[i], fullpath) == 0) return 1;
    return 0;
}

static void picker_clear_marks(Picker *p) {
    if (!p) return;
    for (int i = 0; i < p->nmarks; i++) free(p->marks[i]);
    free(p->marks);
    p->marks = NULL;
    p->nmarks = p->cmark = 0;
}

static void picker_free_entries(Picker *p) {
    free(p->entries);
    p->entries = NULL;
    p->nentries = p->centries = 0;
}

static int picker_add(Picker *p, const char *name, int is_dir, long size) {
    if (p->nentries >= p->centries) {
        int nc = p->centries ? p->centries * 2 : 32;
        PickerEntry *ne = (PickerEntry *)realloc(p->entries, (size_t)nc * sizeof(PickerEntry));
        if (!ne) return -1;
        p->entries = ne;
        p->centries = nc;
    }
    PickerEntry *e = &p->entries[p->nentries++];
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->is_dir = is_dir;
    e->size = size;
    return 0;
}

static int picker_entry_cmp(const void *pa, const void *pb) {
    const PickerEntry *a = (const PickerEntry *)pa;
    const PickerEntry *b = (const PickerEntry *)pb;
    int a_up = strcmp(a->name, "..") == 0;
    int b_up = strcmp(b->name, "..") == 0;
    if (a_up != b_up) return a_up ? -1 : 1;
    if (a->is_dir != b->is_dir) return a->is_dir ? -1 : 1;
    if (g_picker_sort_open && !a->is_dir && !b->is_dir) {
        int aa = is_archive_file_name(a->name);
        int bb = is_archive_file_name(b->name);
        if (aa != bb) return aa ? -1 : 1;
    }
    return lower_cmp(a->name, b->name);
}

static void picker_toggle_path(App *a, const char *fullpath) {
    Picker *p = &a->picker;
    for (int i = 0; i < p->nmarks; i++) {
        if (strcmp(p->marks[i], fullpath) == 0) {
            free(p->marks[i]);
            memmove(&p->marks[i], &p->marks[i + 1],
                    (size_t)(p->nmarks - i - 1) * sizeof(char *));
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
    char *copy = xstrdup(fullpath);
    if (copy) p->marks[p->nmarks++] = copy;
}

static void picker_scan(App *a) {
    Picker *p = &a->picker;
    picker_free_entries(p);
    p->msg = 0;
    p->selected = 0;
    p->scroll = 0;
    p->hover = -1;
    DIR *d = opendir(p->dir);
    if (!d) {
        p->msg = 1;
        return;
    }
    if (!sp_path_is_root(p->dir)) picker_add(p, "..", 1, 0);
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (name[0] == '.') continue;
        char full[2048];
        if (join_path_buf(full, sizeof(full), p->dir, name) != 0) continue;
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            picker_add(p, name, 1, 0);
        } else if (S_ISREG(st.st_mode)) {
            picker_add(p, name, 0, (long)st.st_size);
        }
    }
    closedir(d);
    g_picker_sort_open = (p->mode == PICKER_OPEN);
    if (p->nentries > 1)
        qsort(p->entries, (size_t)p->nentries, sizeof(PickerEntry), picker_entry_cmp);
    if (p->nentries > 0 && strcmp(p->entries[0].name, "..") == 0 && p->nentries > 1)
        p->selected = 1;
    if (p->nentries == 0) p->msg = 2;
}

static void picker_ensure_visible(Picker *p, int rows) {
    if (rows < 1) rows = 1;
    if (p->nentries <= 0) { p->selected = 0; p->scroll = 0; return; }
    p->selected = clampi(p->selected, 0, p->nentries - 1);
    if (p->selected < p->scroll) p->scroll = p->selected;
    if (p->selected >= p->scroll + rows) p->scroll = p->selected - rows + 1;
    if (p->scroll > p->nentries - rows) p->scroll = p->nentries - rows;
    if (p->scroll < 0) p->scroll = 0;
}

static void picker_dir_up(Picker *p) {
    if (sp_path_is_root(p->dir)) return;
    size_t n = strlen(p->dir);
    while (n > 1 && (p->dir[n - 1] == '/' || p->dir[n - 1] == '\\')) p->dir[--n] = '\0';
    char *slash = (char *)sp_last_path_sep(p->dir);
    if (!slash) { snprintf(p->dir, sizeof(p->dir), "/"); return; }
#if SHRINKPRETTY_APP_WINDOWS_PATHS
    if (slash == p->dir + 2 && p->dir[1] == ':') {
        slash[1] = '\0';
        return;
    }
#endif
    if (slash == p->dir) p->dir[1] = '\0';
    else *slash = '\0';
}

static void picker_close(App *a) {
    Picker *p = &a->picker;
    p->open = 0;
    picker_clear_marks(p);
    picker_free_entries(p);
}

static void picker_open_at(App *a, const char *dir, int mode) {
    Picker *p = &a->picker;
    char tmp[1024], resolved[4096], cwd[1024];
    if (get_cwd(cwd, sizeof(cwd)) != 0) cwd[0] = '\0';
    if (!dir || !dir[0] || strcmp(dir, ".") == 0)
        snprintf(tmp, sizeof(tmp), "%s", cwd[0] ? cwd : ".");
    else if (sp_path_is_absolute(dir))
        snprintf(tmp, sizeof(tmp), "%s", dir);
    else
        snprintf(tmp, sizeof(tmp), "%s/%s", cwd[0] ? cwd : ".", dir);
    sp_path_slashes(tmp);
    picker_free_entries(p);
    picker_clear_marks(p);
    p->open = 1;
    p->mode = mode;
    if (realpath(tmp, resolved)) snprintf(p->dir, sizeof(p->dir), "%s", resolved);
    else snprintf(p->dir, sizeof(p->dir), "%s", tmp);
    size_t l = strlen(p->dir);
    while (l > 1 && p->dir[l - 1] == '/' && !sp_path_is_root(p->dir)) p->dir[--l] = '\0';
    picker_scan(a);
    a->dirty = 1;
}

static void picker_enter_dir(App *a, const char *full) {
    Picker *p = &a->picker;
    snprintf(p->dir, sizeof(p->dir), "%s", full);
    picker_scan(a);
    a->dirty = 1;
}

/* ------------------------------------------------------------------ */
/* Prompt state                                                        */
/* ------------------------------------------------------------------ */

static void prompt_set_text(App *a, const char *text) {
    Prompt *s = &a->prompt;
    size_t n = strlen(text);
    if (n >= sizeof(s->text)) n = sizeof(s->text) - 1;
    memcpy(s->text, text, n);
    s->text[n] = '\0';
    s->len = (int)n;
    s->cursor = (int)n;
    s->error[0] = '\0';
}

static void prompt_close(App *a) {
    a->prompt.open = 0;
    a->prompt.error[0] = '\0';
    a->prompt_marked_only = 0;
}

static void app_clear_pending_inputs(App *a) {
    if (!a) return;
    for (int i = 0; i < a->pending_ninputs; i++) free(a->pending_inputs[i]);
    free(a->pending_inputs);
    a->pending_inputs = NULL;
    a->pending_ninputs = 0;
}

static void prompt_cancel(App *a) {
    if (a->prompt.kind == PROMPT_SAVE_NEW) app_clear_pending_inputs(a);
    prompt_close(a);
}

static void prompt_open_save_new(App *a) {
    Prompt *s = &a->prompt;
    memset(s, 0, sizeof(*s));
    s->open = 1;
    s->kind = PROMPT_SAVE_NEW;
    snprintf(s->title, sizeof(s->title), "Save archive as");
    snprintf(s->subtitle, sizeof(s->subtitle),
             "Use .zip, .tar, .tar.gz or .tgz. Existing archive files will be replaced.");
    snprintf(s->action, sizeof(s->action), "Create");
    char cwd[1024], def[1200];
    if (get_cwd(cwd, sizeof(cwd)) != 0) cwd[0] = '\0';
    if (cwd[0]) snprintf(def, sizeof(def), "%s/untitled.zip", cwd);
    else snprintf(def, sizeof(def), "untitled.zip");
    prompt_set_text(a, def);
}

static void prompt_open_extract(App *a) {
    Prompt *s = &a->prompt;
    memset(s, 0, sizeof(*s));
    s->open = 1;
    s->kind = PROMPT_EXTRACT;
    if (a->prompt_marked_only && a->marked_count > 0)
        snprintf(s->title, sizeof(s->title), "Extract %d marked entries", a->marked_count);
    else
        snprintf(s->title, sizeof(s->title), "Extract all entries");
    snprintf(s->subtitle, sizeof(s->subtitle),
             "Destination folder. Existing files with the same names will be overwritten.");
    snprintf(s->action, sizeof(s->action), "Extract");
    char def[1024];
    strip_archive_ext(a->arc.path[0] ? a->arc.path : "archive", def, sizeof(def));
    prompt_set_text(a, def);
}

static void log_last_line(const char *log, char *out, size_t cap) {
    if (!log || !log[0]) { snprintf(out, cap, "Could not create the archive."); return; }
    const char *last = NULL;
    size_t lastlen = 0;
    const char *p = log;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n > 0) { last = p; lastlen = n; }
        if (!e) break;
        p = e + 1;
    }
    if (!last) { snprintf(out, cap, "Could not create the archive."); return; }
    const char *src = last;
    size_t n = lastlen;
    if (n > 8 && strncmp(src, "Failed: ", 8) == 0) { src += 8; n -= 8; }
    if (n >= cap) n = cap - 1;
    memcpy(out, src, n);
    out[n] = '\0';
}

static void prompt_submit(App *a) {
    Prompt *s = &a->prompt;
    char dest[4096];
    if (s->len == 0) {
        snprintf(s->error, sizeof(s->error), "Enter a destination path.");
        return;
    }
    if (resolve_path(s->text, dest, sizeof(dest)) != 0) {
        snprintf(s->error, sizeof(s->error), "That path is too long.");
        return;
    }
    if (s->kind == PROMPT_EXTRACT) {
        ArchiveResult res;
        archive_result_init(&res);
        int marked = a->prompt_marked_only && a->marked_count > 0;
        int rc = archive_extract(&a->arc, dest, marked ? a->marks : NULL, &res);
        int files = res.files, errs = res.errors;
        char summary[512];
        const char *bn = base_name(dest);
        if (!bn || !bn[0]) bn = dest;
        if (rc == 0)
            snprintf(summary, sizeof(summary), "Extracted %d file%s to %s", files,
                     files == 1 ? "" : "s", bn);
        else
            snprintf(summary, sizeof(summary), "Extraction finished with %d error%s", errs,
                     errs == 1 ? "" : "s");
        app_set_output(a, rc == 0 ? LOG_OK : LOG_FAIL, summary,
                       (res.log && res.log[0]) ? res.log : summary);
        prompt_close(a);
        if (rc == 0) app_message(a, "Extracted %d file%s", files, files == 1 ? "" : "s");
        else app_message(a, "Extraction finished with %d error%s", errs, errs == 1 ? "" : "s");
        archive_result_free(&res);
        return;
    }
    if (s->kind == PROMPT_SAVE_NEW) {
        if (!make_kind_valid_for_prompt(dest)) {
            snprintf(s->error, sizeof(s->error), "Use a .zip, .tar, .tar.gz or .tgz file name.");
            return;
        }
        if (!a->pending_inputs || a->pending_ninputs < 1) {
            snprintf(s->error, sizeof(s->error), "No files were selected.");
            return;
        }
        ArchiveResult res;
        archive_result_init(&res);
        int rc = archive_create(dest, (const char *const *)a->pending_inputs, a->pending_ninputs, &res);
        if (rc != 0) {
            log_last_line(res.log, s->error, sizeof(s->error));
            archive_result_free(&res);
            return;
        }
        char basebuf[256];
        snprintf(basebuf, sizeof(basebuf), "%s", base_name(dest));
        char summary[512];
        snprintf(summary, sizeof(summary), "%s \xC2\xB7 %d files, %d folders", basebuf, res.files,
                 res.dirs);
        char *creation_log = res.log ? xstrdup(res.log) : NULL;
        app_clear_pending_inputs(a);
        prompt_close(a);
        if (app_try_open_archive(a, dest) == 0) {
            app_set_output(a, LOG_OK, summary, creation_log ? creation_log : res.log);
            app_message(a, "Created %s", basebuf);
        }
        free(creation_log);
        archive_result_free(&res);
    }
}

static void prompt_key(App *a, unsigned int ks, unsigned int state) {
    Prompt *s = &a->prompt;
    int ctrl = (state & 4u) != 0;
    if (ks == 0xFF1Bu) { prompt_cancel(a); a->dirty = 1; return; }
    if (ks == 0xFF0Du || ks == 0xFF8Du) { prompt_submit(a); a->dirty = 1; return; }
    if (ctrl) {
        if (ks == 'u' || ks == 'U') {
            s->len = 0; s->cursor = 0; s->text[0] = '\0'; s->error[0] = '\0'; a->dirty = 1;
        } else if (ks == 'a' || ks == 'A') {
            s->cursor = 0; a->dirty = 1;
        }
        return;
    }
    if (ks == 0xFF50u) { s->cursor = 0; a->dirty = 1; return; }
    if (ks == 0xFF57u) { s->cursor = s->len; a->dirty = 1; return; }
    if (ks == 0xFF51u) {
        if (s->cursor > 0) {
            s->cursor--;
            while (s->cursor > 0 && ((unsigned char)s->text[s->cursor] & 0xC0) == 0x80) s->cursor--;
        }
        a->dirty = 1; return;
    }
    if (ks == 0xFF53u) {
        if (s->cursor < s->len) {
            s->cursor++;
            while (s->cursor < s->len && ((unsigned char)s->text[s->cursor] & 0xC0) == 0x80) s->cursor++;
        }
        a->dirty = 1; return;
    }
    if (ks == 0xFF08u) {
        if (s->cursor > 0) {
            int prev = s->cursor - 1;
            while (prev > 0 && ((unsigned char)s->text[prev] & 0xC0) == 0x80) prev--;
            memmove(s->text + prev, s->text + s->cursor, (size_t)(s->len - s->cursor));
            s->len -= s->cursor - prev;
            s->cursor = prev;
            s->text[s->len] = '\0';
            s->error[0] = '\0';
        }
        a->dirty = 1; return;
    }
    if (ks == 0xFFFFu) {
        if (s->cursor < s->len) {
            int nx = s->cursor + 1;
            while (nx < s->len && ((unsigned char)s->text[nx] & 0xC0) == 0x80) nx++;
            memmove(s->text + s->cursor, s->text + nx, (size_t)(s->len - nx));
            s->len -= nx - s->cursor;
            s->text[s->len] = '\0';
            s->error[0] = '\0';
        }
        a->dirty = 1; return;
    }
    char u[8];
    int n = keysym_to_utf8(ks, u);
    if (n > 0) {
        if (s->len + n < (int)sizeof(s->text)) {
            memmove(s->text + s->cursor + n, s->text + s->cursor,
                    (size_t)(s->len - s->cursor));
            memcpy(s->text + s->cursor, u, (size_t)n);
            s->len += n;
            s->cursor += n;
            s->text[s->len] = '\0';
            s->error[0] = '\0';
        }
        a->dirty = 1;
    }
}

static void prompt_click(App *a, int mx, int my) {
    Prompt *s = &a->prompt;
    PromptGeom g = prompt_geom(a);
    if (point_in((float)mx, (float)my, g.action_x, g.action_y, g.action_w, g.action_h)) {
        prompt_submit(a);
        return;
    }
    if (point_in((float)mx, (float)my, g.cancel_x, g.cancel_y, g.cancel_w, g.cancel_h)) {
        prompt_cancel(a);
        return;
    }
    if (point_in((float)mx, (float)my, g.in_x, g.in_y, g.in_w, g.in_h)) {
        int mpx = 13;
        float cell = font_glyph(FONT_MONO, mpx, 'M')->advance;
        if (cell <= 0.0f) cell = 8.0f;
        float prefix_w = 0.0f;
        if (s->len > 0) prefix_w = gfx_text_width(FONT_MONO, mpx, s->text, (size_t)s->cursor, 0.0f);
        float inner_w = g.in_w - 26.0f;
        float hscroll = prefix_w > inner_w - 12.0f ? prefix_w - (inner_w - 12.0f) : 0.0f;
        float target = ((float)mx - (g.in_x + 13.0f - hscroll)) / cell;
        if (target < 0.0f) target = 0.0f;
        int best = 0;
        float bestd = 1e9f;
        int col = 0, p = 0;
        for (;;) {
            float d = fabsf((float)col - target);
            if (d < bestd) { bestd = d; best = p; }
            if (p >= s->len) break;
            col++;
            p++;
            while (p < s->len && ((unsigned char)s->text[p] & 0xC0) == 0x80) p++;
        }
        s->cursor = best;
        a->dirty = 1;
        return;
    }
    if (!point_in((float)mx, (float)my, g.mx, g.my, g.mw, g.mh)) prompt_cancel(a);
}

static void picker_accept_marks(App *a) {
    Picker *p = &a->picker;
    if (p->nmarks <= 0) return;
    app_clear_pending_inputs(a);
    a->pending_inputs = p->marks;
    a->pending_ninputs = p->nmarks;
    p->marks = NULL;
    p->nmarks = p->cmark = 0;
    picker_close(a);
    prompt_open_save_new(a);
}

static void picker_activate(App *a) {
    Picker *p = &a->picker;
    if (p->nentries <= 0) return;
    int idx = clampi(p->selected, 0, p->nentries - 1);
    PickerEntry *e = &p->entries[idx];
    char full[2048];
    if (join_path_buf(full, sizeof(full), p->dir, e->name) != 0) {
        app_message(a, "Path is too long");
        return;
    }
    if (strcmp(e->name, "..") == 0) {
        picker_dir_up(p);
        picker_scan(a);
        return;
    }
    if (e->is_dir) {
        picker_enter_dir(a, full);
        return;
    }
    if (p->mode == PICKER_OPEN) {
        char openpath[2048];
        snprintf(openpath, sizeof(openpath), "%s", full);
        picker_close(a);
        app_try_open_archive(a, openpath);
        return;
    }
    /* create mode: a single file becomes the whole source list */
    app_clear_pending_inputs(a);
    a->pending_inputs = (char **)malloc(sizeof(char *));
    if (!a->pending_inputs) { app_message(a, "Out of memory"); return; }
    a->pending_inputs[0] = xstrdup(full);
    if (!a->pending_inputs[0]) {
        free(a->pending_inputs);
        a->pending_inputs = NULL;
        app_message(a, "Out of memory");
        return;
    }
    a->pending_ninputs = 1;
    picker_close(a);
    prompt_open_save_new(a);
}

static void picker_key(App *a, unsigned int ks, unsigned int state) {
    Picker *p = &a->picker;
    PickerGeom g = picker_geom(a);
    p->rows = g.rows;
    (void)state;
    if (ks == 0xFF1Bu) { picker_close(a); return; }
    if (ks == 0xFF0Du || ks == 0xFF8Du) {
        if (p->mode == PICKER_CREATE && p->nmarks > 0) {
            picker_accept_marks(a);
            return;
        }
        picker_activate(a);
        return;
    }
    if (ks == 0xFF08u) {
        if (!sp_path_is_root(p->dir)) {
            picker_dir_up(p);
            picker_scan(a);
        }
        return;
    }
    if (ks == ' ' && p->mode == PICKER_CREATE && p->nentries > 0) {
        int idx = clampi(p->selected, 0, p->nentries - 1);
        PickerEntry *e = &p->entries[idx];
        if (strcmp(e->name, "..") != 0) {
            char full[2048];
            if (join_path_buf(full, sizeof(full), p->dir, e->name) == 0)
                picker_toggle_path(a, full);
        }
        return;
    }
    if (ks == 0xFF53u) { /* Right: enter the selected folder */
        if (p->nentries > 0) {
            PickerEntry *e = &p->entries[clampi(p->selected, 0, p->nentries - 1)];
            if (e->is_dir && strcmp(e->name, "..") != 0) {
                char full[2048];
                if (join_path_buf(full, sizeof(full), p->dir, e->name) == 0)
                    picker_enter_dir(a, full);
            }
        }
        return;
    }
    if (ks == 0xFF51u) { /* Left: parent folder */
        if (!sp_path_is_root(p->dir)) {
            picker_dir_up(p);
            picker_scan(a);
        }
        return;
    }
    if (p->nentries <= 0) return;
    if (ks == 0xFF52u) p->selected--;
    else if (ks == 0xFF54u) p->selected++;
    else if (ks == 0xFF55u) p->selected -= g.rows;
    else if (ks == 0xFF56u) p->selected += g.rows;
    else if (ks == 0xFF50u) p->selected = 0;
    else if (ks == 0xFF57u) p->selected = p->nentries - 1;
    else return;
    p->selected = clampi(p->selected, 0, p->nentries - 1);
    picker_ensure_visible(p, g.rows);
    p->hover = p->selected;
}

static void picker_click(App *a, int mx, int my) {
    Picker *p = &a->picker;
    PickerGeom g = picker_geom(a);
    p->rows = g.rows;
    float cbx = g.mx + g.mw - 44.0f, cby = g.my + 15.0f;
    if (point_in((float)mx, (float)my, cbx, cby, 30.0f, 30.0f)) {
        picker_close(a);
        return;
    }
    if (!point_in((float)mx, (float)my, g.mx, g.my, g.mw, g.mh)) {
        picker_close(a);
        return;
    }
    if (g.has_fn && point_in((float)mx, (float)my, g.fn_x, g.fn_y, g.fn_w, g.fn_h)) {
        picker_accept_marks(a);
        return;
    }
    if (!point_in((float)mx, (float)my, g.list_x, g.list_y, g.list_w, g.list_h)) return;
    int r = (int)(((float)my - g.list_y) / 36.0f);
    int idx = p->scroll + r;
    if (idx < 0 || idx >= p->nentries) return;
    p->selected = idx;
    p->hover = idx;
    PickerEntry *e = &p->entries[idx];
    int is_up = strcmp(e->name, "..") == 0;
    if (p->mode == PICKER_CREATE && !is_up &&
        (float)mx >= g.list_x + 8.0f && (float)mx <= g.list_x + 40.0f) {
        char full[2048];
        if (join_path_buf(full, sizeof(full), p->dir, e->name) == 0)
            picker_toggle_path(a, full);
        return;
    }
    if (e->is_dir || is_up) { picker_activate(a); return; }
    if (p->mode == PICKER_OPEN) picker_activate(a);
}

static void picker_motion(App *a, int mx, int my) {
    Picker *p = &a->picker;
    PickerGeom g = picker_geom(a);
    if (point_in((float)mx, (float)my, g.list_x, g.list_y, g.list_w, g.list_h)) {
        int r = (int)(((float)my - g.list_y) / 36.0f);
        int idx = p->scroll + r;
        if (idx >= 0 && idx < p->nentries) {
            p->selected = idx;
            p->hover = idx;
            a->dirty = 1;
        }
    }
}

/* ------------------------------------------------------------------ */
/* App state helpers                                                   */
/* ------------------------------------------------------------------ */

static void app_refresh_title(App *a) {
    char title[384];
    if (app_has_archive(a)) snprintf(title, sizeof(title), "shrinkpretty \xE2\x80\x94 %s", a->arc.name);
    else snprintf(title, sizeof(title), "shrinkpretty");
    if (!a->window_open) return;
    if (strcmp(title, a->last_title) == 0) return;
    snprintf(a->last_title, sizeof(a->last_title), "%s", title);
    x11_set_title(title);
}

static void app_set_output(App *a, int state, const char *summary, const char *log_text) {
    free(a->panel_text);
    a->panel_text = NULL;
    if (log_text && log_text[0]) {
        a->panel_text = xstrdup(log_text);
    } else if (summary && summary[0]) {
        char tmp[700];
        snprintf(tmp, sizeof(tmp), "%s\n", summary);
        a->panel_text = xstrdup(tmp);
    }
    if (!a->panel_text) {
        a->panel_text = xstrdup("");
        a->panel_open = 0;
    } else {
        a->panel_open = 1;
    }
    a->panel_state = state;
    snprintf(a->panel_summary, sizeof(a->panel_summary), "%s", summary ? summary : "");
    a->panel_scroll = 0.0f;
    app_update_geom(a);
    a->dirty = 1;
}

static void app_ensure_list_visible(App *a) {
    if (a->arc.nentries == 0) {
        a->selected = -1;
        a->list_scroll = 0;
        return;
    }
    if (a->selected < 0) a->selected = 0;
    if (a->selected >= (int)a->arc.nentries) a->selected = (int)a->arc.nentries - 1;
    int max_scroll = (int)a->arc.nentries - a->rows_visible;
    if (max_scroll < 0) max_scroll = 0;
    if (a->selected < a->list_scroll) a->list_scroll = a->selected;
    if (a->selected >= a->list_scroll + a->rows_visible)
        a->list_scroll = a->selected - a->rows_visible + 1;
    a->list_scroll = clampi(a->list_scroll, 0, max_scroll);
}

static void app_list_scroll_by(App *a, int delta) {
    if (a->arc.nentries == 0) return;
    int max_scroll = (int)a->arc.nentries - a->rows_visible;
    if (max_scroll < 0) max_scroll = 0;
    int ns = clampi(a->list_scroll + delta, 0, max_scroll);
    if (ns != a->list_scroll) {
        a->list_scroll = ns;
        a->dirty = 1;
    }
    a->hover_row = -1;
}

static void preview_scroll_by(App *a, float dx, float dy) {
    if (a->preview.kind != PV_TEXT) return;
    a->preview.scroll_x = clampf(a->preview.scroll_x + dx, 0.0f, a->pv_max_x);
    a->preview.scroll_y = clampf(a->preview.scroll_y + dy, 0.0f, a->pv_max_y);
    a->dirty = 1;
}

static void panel_scroll_by(App *a, float dy) {
    a->panel_scroll = clampf(a->panel_scroll + dy, 0.0f, a->panel_max_scroll);
    a->dirty = 1;
}

static void app_toggle_mark(App *a, int idx) {
    if (!a->marks || idx < 0 || idx >= (int)a->arc.nentries) return;
    if (a->marks[idx]) {
        a->marks[idx] = 0;
        a->marked_count--;
    } else {
        a->marks[idx] = 1;
        a->marked_count++;
    }
    a->dirty = 1;
}

static void app_clear_marks(App *a) {
    if (!a->marks || a->arc.nentries == 0 || a->marked_count == 0) return;
    memset(a->marks, 0, a->arc.nentries);
    a->marked_count = 0;
    a->dirty = 1;
}

static void app_select_entry(App *a, int idx) {
    if (a->arc.kind == ARCHIVE_NONE || a->arc.nentries == 0) {
        a->selected = -1;
        preview_clear(&a->preview);
        a->dirty = 1;
        return;
    }
    idx = clampi(idx, 0, (int)a->arc.nentries - 1);
    a->selected = idx;
    preview_clear(&a->preview);
    app_preview_load(a);
    app_update_geom(a);
    app_ensure_list_visible(a);
    a->dirty = 1;
}

static void app_move_selection(App *a, int delta) {
    if (a->arc.kind == ARCHIVE_NONE || a->arc.nentries == 0) return;
    int old = a->selected;
    int idx = clampi((old < 0 ? 0 : old) + delta, 0, (int)a->arc.nentries - 1);
    if (idx == old) {
        app_ensure_list_visible(a);
        a->dirty = 1;
    } else {
        a->selected = idx;
        app_select_entry(a, idx);
    }
}

static int app_try_open_archive(App *a, const char *path) {
    Archive na;
    if (archive_open(path, &na) != 0) {
        char emsg[512];
        snprintf(emsg, sizeof(emsg), "%s", na.error);
        archive_close(&na);
        char log[800];
        snprintf(log, sizeof(log), "Could not open %s\n%s\n", path, emsg);
        app_set_output(a, LOG_FAIL, "Could not open archive", log);
        app_message(a, "Could not open %s", base_name(path));
        return -1;
    }
    archive_close(&a->arc);
    free(a->marks);
    a->marks = NULL;
    a->marked_count = 0;
    a->selected = -1;
    a->list_scroll = 0;
    a->arc = na;
    if (a->arc.nentries > 0) {
        a->marks = (unsigned char *)calloc(a->arc.nentries, 1);
        a->selected = 0;
    }
    preview_clear(&a->preview);
    app_preview_load(a);
    a->panel_open = 0;
    app_update_geom(a);
    app_ensure_list_visible(a);
    app_refresh_title(a);
    app_message(a, "Opened %s", a->arc.name);
    a->dirty = 1;
    return 0;
}

static int hit_topbar_btn(App *a, int mx, int my) {
    if ((float)my < 0.0f || (float)my >= TOPBAR_H) return BTN_NONE;
    int extract_enabled = app_has_archive(a) && a->arc.nentries > 0;
    for (int id = BTN_OPEN; id <= BTN_THEME; id++) {
        RectF r = a->btn[id];
        if (r.w <= 0.0f) continue;
        if (!point_in((float)mx, (float)my, r.x, r.y, r.w, r.h)) continue;
        if (id == BTN_EXTRACT && !extract_enabled) return BTN_NONE;
        return id;
    }
    return BTN_NONE;
}

static void app_start_open_picker(App *a) {
    char dir[1024], cwd[1024];
    if (get_cwd(cwd, sizeof(cwd)) != 0) cwd[0] = '\0';
    if (app_has_archive(a) && a->arc.path[0]) {
        const char *slash = sp_last_path_sep(a->arc.path);
        if (slash) {
            size_t n = (size_t)(slash - a->arc.path);
            if (n == 0) snprintf(dir, sizeof(dir), "/");
            else if (n == 2 && a->arc.path[1] == ':')
                snprintf(dir, sizeof(dir), "%c:/", a->arc.path[0]);
            else snprintf(dir, sizeof(dir), "%.*s", (int)n, a->arc.path);
        } else {
            snprintf(dir, sizeof(dir), "%s", cwd[0] ? cwd : ".");
        }
    } else {
        snprintf(dir, sizeof(dir), "%s", cwd[0] ? cwd : ".");
    }
    picker_open_at(a, dir, PICKER_OPEN);
}

static void app_start_new_archive(App *a) {
    app_clear_pending_inputs(a);
    picker_open_at(a, ".", PICKER_CREATE);
}

static void app_start_extract(App *a) {
    if (!app_has_archive(a)) {
        app_message(a, "Open an archive first");
        return;
    }
    if (a->arc.nentries == 0) {
        app_message(a, "This archive is empty");
        return;
    }
    a->prompt_marked_only = a->marked_count > 0;
    prompt_open_extract(a);
}

static void app_toggle_theme(App *a) {
    a->th = a->th.dark ? THEME_LIGHT : THEME_DARK;
    a->bg_valid = 0;
    app_update_geom(a);
    app_message(a, a->th.dark ? "Dark theme" : "Light theme");
}

static void app_run_button(App *a, int id) {
    switch (id) {
    case BTN_OPEN: app_start_open_picker(a); break;
    case BTN_NEW: app_start_new_archive(a); break;
    case BTN_EXTRACT: app_start_extract(a); break;
    case BTN_THEME: app_toggle_theme(a); break;
    default: break;
    }
}

static void app_update_hover(App *a) {
    a->btn_hover = BTN_NONE;
    a->hover_chip = 0;
    a->hover_panel_close = 0;
    a->hover_row = -1;
    a->cursor_hand = 0;
    if (!a->mouse_inside) {
        if (a->window_open) x11_set_cursor(0);
        return;
    }
    float mx = (float)a->mouse_x, my = (float)a->mouse_y;
    if (a->picker.open) {
        PickerGeom g = picker_geom(a);
        if (point_in(mx, my, g.mx + g.mw - 44.0f, g.my + 15.0f, 30.0f, 30.0f) ||
            point_in(mx, my, g.list_x, g.list_y, g.list_w, g.list_h) ||
            (g.has_fn && point_in(mx, my, g.fn_x, g.fn_y, g.fn_w, g.fn_h)))
            a->cursor_hand = 1;
        if (a->window_open) x11_set_cursor(a->cursor_hand ? 1 : 0);
        return;
    }
    if (a->prompt.open) {
        PromptGeom g = prompt_geom(a);
        if (point_in(mx, my, g.action_x, g.action_y, g.action_w, g.action_h) ||
            point_in(mx, my, g.cancel_x, g.cancel_y, g.cancel_w, g.cancel_h) ||
            point_in(mx, my, g.in_x, g.in_y, g.in_w, g.in_h))
            a->cursor_hand = 1;
        if (a->window_open) x11_set_cursor(a->cursor_hand ? 1 : 0);
        return;
    }
    if (my < TOPBAR_H) {
        int id = hit_topbar_btn(a, a->mouse_x, a->mouse_y);
        if (id) {
            a->btn_hover = id;
            a->cursor_hand = 1;
        } else if (a->chip_w > 20.0f &&
                   point_in(mx, my, a->chip_x, a->chip_y, a->chip_w, a->chip_h)) {
            a->hover_chip = 1;
            a->cursor_hand = 1;
        }
    }
    if (a->panel_open &&
        point_in(mx, my, a->panel_x + a->panel_w - 14.0f - 28.0f, a->panel_y + 4.0f, 28.0f, 28.0f)) {
        a->hover_panel_close = 1;
        a->cursor_hand = 1;
    }
    if (a->arc.nentries > 0 && point_in(mx, my, a->list_card.x, a->row_y0, a->list_card.w, a->rows_h)) {
        int idx = a->list_scroll + (int)((my - a->row_y0) / ROW_H);
        if (idx >= 0 && idx < (int)a->arc.nentries) {
            a->hover_row = idx;
            a->cursor_hand = 1;
        }
    }
    if (a->window_open) x11_set_cursor(a->cursor_hand ? 1 : 0);
}

/* ------------------------------------------------------------------ */
/* Event handlers                                                      */
/* ------------------------------------------------------------------ */

static void app_handle_key(App *a, unsigned int ks, unsigned int state) {
    if (a->picker.open) { picker_key(a, ks, state); return; }
    if (a->prompt.open) { prompt_key(a, ks, state); return; }
    int ctrl = (state & 4u) != 0;
    if (ks == 0xFFC5u) { /* F8: output */
        if (a->panel_text) {
            a->panel_open = !a->panel_open;
            app_update_geom(a);
            app_ensure_list_visible(a);
            a->dirty = 1;
        }
        return;
    }
    if (ks == 0xFFC6u) { app_start_extract(a); return; } /* F9 */
    if (ks == 0xFFBFu) { app_toggle_theme(a); return; }  /* F2 */

    if (ctrl) {
        unsigned int ck = ks;
        if (ck >= 'A' && ck <= 'Z') ck = ck - 'A' + 'a';
        if (ck == 'o') { app_start_open_picker(a); return; }
        if (ck == 'n') { app_start_new_archive(a); return; }
        if (ck == 'e') { app_start_extract(a); return; }
        if (ck == 't') { app_toggle_theme(a); return; }
        if (ck == 'q') { a->running = 0; return; }
        if (ck == 'a') {
            if (app_has_archive(a) && a->arc.nentries > 0 && a->marks) {
                memset(a->marks, 1, a->arc.nentries);
                a->marked_count = (int)a->arc.nentries;
                a->dirty = 1;
            }
            return;
        }
    }

    if (ks == 0xFF1Bu) { /* Escape */
        if (a->panel_open) {
            a->panel_open = 0;
            app_update_geom(a);
            app_ensure_list_visible(a);
            a->dirty = 1;
        } else if (a->marked_count > 0) {
            app_clear_marks(a);
            app_message(a, "Marks cleared");
        }
        return;
    }

    if (a->arc.nentries > 0) {
        if (ks == 0xFF52u) { app_move_selection(a, -1); return; }
        if (ks == 0xFF54u) { app_move_selection(a, 1); return; }
        if (ks == 0xFF55u) { app_move_selection(a, -a->rows_visible); return; }
        if (ks == 0xFF56u) { app_move_selection(a, a->rows_visible); return; }
        if (ks == 0xFF50u) { app_move_selection(a, -(int)a->arc.nentries); return; }
        if (ks == 0xFF57u) { app_move_selection(a, (int)a->arc.nentries); return; }
        if (ks == ' ' || ks == 0xFF0Du || ks == 0xFF8Du) {
            app_toggle_mark(a, a->selected);
            return;
        }
    }
}

static void app_handle_click(App *a, unsigned int button, int x, int y, unsigned int state) {
    a->mouse_x = x;
    a->mouse_y = y;
    a->mouse_inside = 1;
    if (a->picker.open) {
        if (button == 4 || button == 5) {
            PickerGeom g = picker_geom(a);
            a->picker.selected += (button == 4) ? -3 : 3;
            picker_ensure_visible(&a->picker, g.rows);
            a->dirty = 1;
        } else if (button == 1) {
            picker_click(a, x, y);
        }
        return;
    }
    if (a->prompt.open) {
        if (button == 1) prompt_click(a, x, y);
        return;
    }
    int shift = (state & 1u) != 0;
    if (button == 4 || button == 5 || button == 6 || button == 7) {
        if (a->panel_open &&
            point_in((float)x, (float)y, a->panel_x, a->panel_y, a->panel_w, a->panel_h)) {
            if (button == 4) panel_scroll_by(a, -54.0f);
            else if (button == 5) panel_scroll_by(a, 54.0f);
            return;
        }
        if (a->show_preview &&
            point_in((float)x, (float)y, a->prev_card.x, a->prev_card.y, a->prev_card.w,
                     a->prev_card.h)) {
            if (shift || button == 6 || button == 7) {
                float dx = (button == 4 || button == 6) ? -42.0f : 42.0f;
                preview_scroll_by(a, dx, 0.0f);
            } else {
                preview_scroll_by(a, 0.0f, button == 4 ? -54.0f : 54.0f);
            }
            return;
        }
        if (point_in((float)x, (float)y, a->list_card.x, a->list_card.y, a->list_card.w,
                     a->list_card.h)) {
            if (button == 4) app_list_scroll_by(a, -3);
            else if (button == 5) app_list_scroll_by(a, 3);
        }
        return;
    }
    if (button != 1) return;
    a->mouse_down = 1;
    if ((float)y < TOPBAR_H) {
        int id = hit_topbar_btn(a, x, y);
        if (id) { app_run_button(a, id); return; }
        if (a->chip_w > 20.0f &&
            point_in((float)x, (float)y, a->chip_x, a->chip_y, a->chip_w, a->chip_h)) {
            app_start_open_picker(a);
            return;
        }
        return;
    }
    if (a->panel_open && point_in((float)x, (float)y, a->panel_x + a->panel_w - 14.0f - 28.0f,
                                  a->panel_y + 4.0f, 28.0f, 28.0f)) {
        a->panel_open = 0;
        app_update_geom(a);
        app_ensure_list_visible(a);
        a->dirty = 1;
        return;
    }
    if (a->arc.nentries > 0 &&
        point_in((float)x, (float)y, a->list_card.x, a->row_y0, a->list_card.w, a->rows_h)) {
        int idx = a->list_scroll + (int)(((float)y - a->row_y0) / ROW_H);
        if (idx >= 0 && idx < (int)a->arc.nentries) {
            app_select_entry(a, idx);
            if ((float)x >= a->list_card.x + 8.0f && (float)x <= a->list_card.x + 40.0f)
                app_toggle_mark(a, idx);
        }
    }
}

static void app_handle_motion(App *a, int x, int y) {
    a->mouse_x = x;
    a->mouse_y = y;
    a->mouse_inside = 1;
    if (a->picker.open) picker_motion(a, x, y);
}

static void app_handle_event(App *a, const X11Event *ev) {
    if (g_synthetic_only && !ev->synthetic &&
        (ev->type == 2 || ev->type == 3 || ev->type == 4 || ev->type == 5 ||
         ev->type == 6 || ev->type == 8))
        return;
    switch (ev->type) {
    case 2: /* KeyPress */
        app_handle_key(a, ev->keysym, ev->state);
        app_update_hover(a);
        a->dirty = 1;
        break;
    case 4: /* ButtonPress */
        app_handle_click(a, ev->detail, ev->x, ev->y, ev->state);
        app_update_hover(a);
        a->dirty = 1;
        break;
    case 5: /* ButtonRelease */
        if (ev->detail == 1) {
            a->mouse_down = 0;
            a->dirty = 1;
        }
        break;
    case 6: /* MotionNotify */
        app_handle_motion(a, ev->x, ev->y);
        app_update_hover(a);
        a->dirty = 1;
        break;
    case 8: /* LeaveNotify */
        if (!a->mouse_down) {
            a->mouse_inside = 0;
            a->mouse_x = -1000;
            a->mouse_y = -1000;
            app_update_hover(a);
            a->dirty = 1;
        }
        break;
    case 22: /* ConfigureNotify */
        if (ev->width > 0 && ev->height > 0 &&
            (ev->width != a->win_w || ev->height != a->win_h)) {
            a->win_w = ev->width;
            a->win_h = ev->height;
            canvas_resize(&a->canvas, a->win_w, a->win_h);
            a->bg_valid = 0;
            app_update_geom(a);
            app_ensure_list_visible(a);
            app_update_hover(a);
            a->dirty = 1;
        }
        break;
    case 33: /* ClientMessage (WM_DELETE_WINDOW) */
        if (ev->detail == 1) a->running = 0;
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* CLI helpers                                                         */
/* ------------------------------------------------------------------ */

static int parse_int_arg(const char *s, int *out) {
    char *end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || errno == ERANGE || v < -2147483647L || v > 2147483647L)
        return -1;
    *out = (int)v;
    return 0;
}

static int opt_value(int argc, char **argv, int *i, const char *name, const char **out) {
    if (*i + 1 >= argc) {
        fprintf(stderr, "shrinkpretty: option %s requires a value\n", name);
        return -1;
    }
    const char *v = argv[(*i) + 1];
    if (v[0] == '-' && v[1] == '-' && v[2] != '\0') {
        fprintf(stderr, "shrinkpretty: option %s requires a value (got %s)\n", name, v);
        return -1;
    }
    (*i)++;
    *out = v;
    return 0;
}

static int find_entry_for_select(const App *a, const char *sel) {
    if (!a || a->arc.nentries == 0) return -1;
    char *end = NULL;
    long v = strtol(sel, &end, 10);
    if (end != sel && *end == '\0') {
        if (v >= 0 && v < (long)a->arc.nentries) return (int)v;
        return -1;
    }
    for (size_t i = 0; i < a->arc.nentries; i++)
        if (strcmp(a->arc.entries[i].name, sel) == 0) return (int)i;
    for (size_t i = 0; i < a->arc.nentries; i++)
        if (strcmp(base_name(a->arc.entries[i].name), sel) == 0) return (int)i;
    return -1;
}

static int cli_list(const char *path) {
    Archive arc;
    if (archive_open(path, &arc) != 0) {
        fprintf(stderr, "shrinkpretty: %s\n", arc.error);
        return 1;
    }
    char s1[32], s2[32], cnt[96];
    count_phrase(arc.nfiles, arc.ndirs, cnt, sizeof(cnt));
    archive_fmt_size(arc.total_size, s1, sizeof(s1));
    archive_fmt_size((uint64_t)arc.raw_len, s2, sizeof(s2));
    printf("Archive: %s\nFormat: %s\nEntries: %zu (%s)\n", arc.path,
           archive_kind_name(arc.kind), arc.nentries, cnt);
    if (arc.kind == ARCHIVE_TAR) printf("Uncompressed: %s\n", s1);
    else printf("Uncompressed: %s\nArchive file: %s\n", s1, s2);
    printf("\n%-7s %-9s %-9s %-10s %-16s %s\n", "TYPE", "SIZE", "PACKED", "METHOD", "MODIFIED",
           "NAME");
    if (arc.nentries == 0) {
        printf("(empty archive)\n");
    } else {
        for (size_t i = 0; i < arc.nentries; i++) {
            ArchiveEntry *e = &arc.entries[i];
            char ts[40], a[32], b[32];
            archive_fmt_time(e->mtime, ts, sizeof(ts));
            if (e->type == ARC_FILE) archive_fmt_size(e->size, a, sizeof(a));
            else snprintf(a, sizeof(a), "\xE2\x80\x94");
            if (e->type == ARC_FILE && e->has_packed) archive_fmt_size(e->packed, b, sizeof(b));
            else snprintf(b, sizeof(b), "\xE2\x80\x94");
            const char *tname = e->type == ARC_FILE ? "file" :
                                e->type == ARC_DIR ? "folder" :
                                e->type == ARC_SYMLINK ? "symlink" :
                                e->type == ARC_LINK ? "link" : "other";
            const char *method;
            if (e->type == ARC_DIR) method = "\xE2\x80\x94";
            else if (e->type == ARC_SYMLINK) method = "Symlink";
            else if (e->type == ARC_LINK) method = "Link";
            else if (e->type == ARC_OTHER) method = "Other";
            else if (e->encrypted) method = "Encrypted";
            else method = e->method_label;
            printf("%-7s %-9s %-9s %-10s %-16s %s%s%s%s%s%s\n", tname, a, b, method, ts, e->name,
                   e->encrypted ? " [encrypted]" : "",
                   e->unsupported ? " [unsupported]" : "",
                   e->unsafe ? " [unsafe]" : "",
                   e->type == ARC_DIR ? "/" : "",
                   e->zip64 ? " [zip64]" : "");
        }
    }
    archive_close(&arc);
    return 0;
}

static int cli_extract(const char *archive_path, const char *dest) {
    Archive arc;
    if (archive_open(archive_path, &arc) != 0) {
        fprintf(stderr, "shrinkpretty: %s\n", arc.error);
        return 1;
    }
    ArchiveResult res;
    archive_result_init(&res);
    int rc = archive_extract(&arc, dest, NULL, &res);
    if (res.log) fputs(res.log, stdout);
    archive_result_free(&res);
    archive_close(&arc);
    return rc == 0 ? 0 : 1;
}

static int cli_create(const char *out_path, char *const *inputs, int ninputs) {
    ArchiveResult res;
    archive_result_init(&res);
    int rc = archive_create(out_path, (const char *const *)inputs, ninputs, &res);
    if (res.log) fputs(res.log, stdout);
    archive_result_free(&res);
    return rc == 0 ? 0 : 1;
}

static void print_help(void) {
    printf("shrinkpretty - a small archive manager for ZIP, TAR, TAR.GZ and GZIP\n"
           "\n"
           "Usage:\n"
           "  shrinkpretty [options] [archive]\n"
           "  shrinkpretty --list ARCHIVE\n"
           "  shrinkpretty --extract ARCHIVE DEST\n"
           "  shrinkpretty --create OUT.zip|OUT.tar|OUT.tar.gz INPUT...\n"
           "\n"
           "GUI options:\n"
           "  --theme light|dark    Start with the given theme (default: light)\n"
           "  --width N             Window width (default: 1180)\n"
           "  --height N            Window height (default: 820)\n"
           "  --select PATH|INDEX   Select an entry at startup\n"
           "  --picker DIR          Open the file picker on DIR at startup\n"
           "  --render OUT.png      Render offscreen to a PNG and exit (no X server needed)\n"
           "  --version             Print the version\n"
           "  --help                Show this help\n"
           "\n"
           "In the window:\n"
           "  Ctrl+O open archive    Ctrl+N create archive    Ctrl+E / F9 extract\n"
           "  Space or Enter marks the selected entry        Ctrl+A marks all\n"
           "  Escape clears marks, or closes the output panel when there are none\n"
           "  F8 toggles the output panel    F2 / Ctrl+T toggles the theme\n"
           "  Up/Down/PageUp/PageDown/Home/End move    mouse wheel scrolls lists and previews\n"
           "  Ctrl+Q or the window close button quits\n"
           "\n"
           "Headless examples:\n"
           "  shrinkpretty --list examples/sample.zip\n"
           "  shrinkpretty --extract examples/sample.zip /tmp/sample\n"
           "  shrinkpretty --create out.zip folder file.txt\n");
}

int main(int argc, char **argv) {
    if (argc >= 2) {
        if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
            print_help();
            return 0;
        }
        if (strcmp(argv[1], "--version") == 0) {
            printf("shrinkpretty 1.0\n");
            return 0;
        }
        if (strcmp(argv[1], "--list") == 0) {
            if (argc != 3) {
                fprintf(stderr, "shrinkpretty: --list needs exactly one archive\n");
                return 2;
            }
            return cli_list(argv[2]);
        }
        if (strcmp(argv[1], "--extract") == 0) {
            if (argc != 4) {
                fprintf(stderr, "shrinkpretty: --extract needs ARCHIVE and DEST\n");
                return 2;
            }
            return cli_extract(argv[2], argv[3]);
        }
        if (strcmp(argv[1], "--create") == 0) {
            if (argc < 4) {
                fprintf(stderr, "shrinkpretty: --create needs OUT and at least one INPUT\n");
                return 2;
            }
            return cli_create(argv[2], &argv[3], argc - 3);
        }
    }

    const char *file = NULL;
    const char *render_out = NULL;
    const char *theme_opt = "light";
    const char *select_name = NULL;
    const char *picker_dir = NULL;
    int width = 1180, height = 820;
    int arg_error = 0;
    const char *val = NULL;

    for (int i = 1; i < argc && !arg_error; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) { print_help(); return 0; }
        else if (strcmp(arg, "--version") == 0) { printf("shrinkpretty 1.0\n"); return 0; }
        else if (strcmp(arg, "--render") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) { arg_error = 1; break; }
            render_out = val;
        } else if (strcmp(arg, "--theme") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) { arg_error = 1; break; }
            theme_opt = val;
        } else if (strcmp(arg, "--select") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) { arg_error = 1; break; }
            select_name = val;
        } else if (strcmp(arg, "--picker") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) { arg_error = 1; break; }
            picker_dir = val;
        } else if (strcmp(arg, "--width") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) { arg_error = 1; break; }
            if (parse_int_arg(val, &width) != 0) {
                fprintf(stderr, "shrinkpretty: --width needs an integer (got %s)\n", val);
                arg_error = 1;
            }
        } else if (strcmp(arg, "--height") == 0) {
            if (opt_value(argc, argv, &i, arg, &val)) { arg_error = 1; break; }
            if (parse_int_arg(val, &height) != 0) {
                fprintf(stderr, "shrinkpretty: --height needs an integer (got %s)\n", val);
                arg_error = 1;
            }
        } else if (arg[0] == '-' && arg[1] != '\0') {
            fprintf(stderr, "shrinkpretty: unknown option %s (try --help)\n", arg);
            arg_error = 1;
        } else if (!file) {
            file = arg;
        } else {
            fprintf(stderr, "shrinkpretty: only one archive can be opened at a time (got %s and %s)\n",
                    file, arg);
            arg_error = 1;
        }
    }
    if (arg_error) return 2;
    if (strcmp(theme_opt, "light") != 0 && strcmp(theme_opt, "dark") != 0) {
        fprintf(stderr, "shrinkpretty: --theme must be 'light' or 'dark'\n");
        return 2;
    }
    width = clampi(width, 860, 10000);
    height = clampi(height, 560, 10000);

    if (font_init(NULL) != 0) {
        fprintf(stderr, "shrinkpretty: could not load fonts (looked in Ubuntu/DejaVu and Windows system font folders)\n");
        return 1;
    }
    if (getenv("PRETTY_TEST_SYNTHETIC_ONLY") || getenv("SHRINKPRETTY_TEST_SYNTHETIC_ONLY")) g_synthetic_only = 1;

    App *app = (App *)calloc(1, sizeof(App));
    if (!app) { font_shutdown(); return 1; }
    app->win_w = width;
    app->win_h = height;
    app->th = (strcmp(theme_opt, "dark") == 0) ? THEME_DARK : THEME_LIGHT;
    app->running = 1;
    app->selected = -1;
    app->btn_hover = BTN_NONE;
    app->last_title[0] = '\0';
    app_update_geom(app);

    if (file) app_try_open_archive(app, file);
    if (select_name) {
        int idx = find_entry_for_select(app, select_name);
        if (idx >= 0) app_select_entry(app, idx);
    }
    if (picker_dir) picker_open_at(app, picker_dir, PICKER_OPEN);
    app_update_geom(app);

    int exit_code = 0;
    if (render_out) {
        if (canvas_init(&app->canvas, app->win_w, app->win_h) != 0) {
            fprintf(stderr, "shrinkpretty: out of memory\n");
            exit_code = 1;
            goto cleanup;
        }
        app->bg_valid = 0;
        render_app(app);
        if (!stbi_write_png(render_out, app->win_w, app->win_h, 4, app->canvas.px, app->win_w * 4)) {
            fprintf(stderr, "shrinkpretty: could not write %s\n", render_out);
            exit_code = 1;
            goto cleanup;
        }
        printf("rendered %dx%d -> %s\n", app->win_w, app->win_h, render_out);
    } else {
        x11_set_wm_class("shrinkpretty");
        if (x11_open(app->win_w, app->win_h, 860, 560, "shrinkpretty") != 0) {
            fprintf(stderr, "shrinkpretty: could not open the X11 display (is DISPLAY set?)\n");
            exit_code = 1;
            goto cleanup;
        }
        app->window_open = 1;
        app->last_title[0] = '\0';
        app->win_w = x11_width();
        app->win_h = x11_height();
        canvas_init(&app->canvas, app->win_w, app->win_h);
        app->bg_valid = 0;
        app_update_geom(app);
        app_ensure_list_visible(app);
        app_refresh_title(app);
        app_update_hover(app);
        app->dirty = 1;

        for (;;) {
            if (!app->running) break;
            double now = now_sec();
            if (app->msg[0] && now >= app->msg_until) {
                app->msg[0] = '\0';
                app->dirty = 1;
            }
            if (app->dirty) {
                render_app(app);
                x11_present((const uint32_t *)app->canvas.px, app->win_w, app->win_h);
            }
            now = now_sec();
            int timeout = 500;
            if (app->msg[0] && now < app->msg_until) {
                int rem = (int)((app->msg_until - now) * 1000.0) + 1;
                if (rem < 1) rem = 1;
                if (rem < timeout) timeout = rem;
            }
            X11Event ev;
            int rc = x11_poll(&ev, timeout);
            if (rc < 0) break;
            if (rc == 0) continue;
            app_handle_event(app, &ev);
            while ((rc = x11_poll(&ev, 0)) == 1) app_handle_event(app, &ev);
            if (rc < 0) break;
            if (x11_take_expose()) app->dirty = 1;
        }
        x11_close();
    }

cleanup:
    preview_clear(&app->preview);
    archive_close(&app->arc);
    free(app->marks);
    app_clear_pending_inputs(app);
    picker_close(app);
    free(app->panel_text);
    canvas_free(&app->canvas);
    canvas_free(&app->bg_cache);
    free(app);
    font_shutdown();
    return exit_code;
}
