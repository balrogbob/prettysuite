/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.c - sedpretty: state, file set, dry-run previews, apply/undo, input
 * callbacks and CLI. Drawing is in draw.c. */
#define _GNU_SOURCE
#include "app.h"
#include "pc.h"

#include <ctype.h>
#include <dirent.h>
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
#define XK_KP_Enter  0xFF8Du

static void cb_draw(PuiApp *ui);
static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state);
static void cb_click(PuiApp *ui, int x, int y, int button);
static void cb_release(PuiApp *ui, int x, int y, int button);
static void cb_move(PuiApp *ui, int x, int y);
static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state);
static void cb_resize(PuiApp *ui);
static void cb_button(PuiApp *ui, int id);
static void apply_confirm_cb(PuiApp *ui, int yes);
static void add_files_cb(PuiApp *ui, char **paths, int count);
static void add_folder_cb(PuiApp *ui, char **paths, int count);

static void refresh_all(SedApp *s, PuiApp *ui);
static void compute_selected(SedApp *s);
static void do_undo(SedApp *s, PuiApp *ui);
static void do_apply(SedApp *s, PuiApp *ui);
static void apply_request(SedApp *s, PuiApp *ui);

void sed_status(PuiApp *ui, double seconds, const char *fmt, ...)
{
    if (!ui || !fmt) return;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pui_set_status(ui, seconds, "%s", buf);
}

void sed_show_error(PuiApp *ui, const char *title, const char *msg)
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
    char tmp[SED_APP_PATH_MAX * 2];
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

/* ------------------------------------------------------------------ */
/* File set and reading                                                */
/* ------------------------------------------------------------------ */

static void sed_file_clear(SedFile *f)
{
    if (!f) return;
    free(f->path);
    memset(f, 0, sizeof(*f));
}

static int read_whole_limited(const char *path, char **out, size_t *out_len,
                              char *err, size_t errcap)
{
    *out = NULL;
    *out_len = 0;
    struct stat st;
    if (stat(path, &st) != 0) {
        snprintf(err, errcap, "cannot read file: %s", strerror(errno));
        return -1;
    }
    if (!S_ISREG(st.st_mode)) {
        snprintf(err, errcap, "not a regular file");
        return -1;
    }
    if ((unsigned long long)st.st_size > SED_MAX_FILE) {
        snprintf(err, errcap, "file is larger than %u MiB",
                 (unsigned)(SED_MAX_FILE / (1024u * 1024u)));
        return -1;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        snprintf(err, errcap, "cannot open file: %s", strerror(errno));
        return -1;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        snprintf(err, errcap, "cannot seek file");
        return -1;
    }
    long sz = ftell(fp);
    if (sz < 0 || (unsigned long long)sz > SED_MAX_FILE) {
        fclose(fp);
        snprintf(err, errcap, "cannot size file");
        return -1;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        snprintf(err, errcap, "cannot seek file");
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
        snprintf(err, errcap, "read error");
        return -1;
    }
    buf[len] = '\0';
    *out = buf;
    *out_len = len;
    return 0;
}

static int add_file_resolved(SedApp *s, const char *resolved, char *err, size_t errcap)
{
    for (int i = 0; i < s->nfiles; i++) {
        if (!strcmp(s->files[i].path, resolved)) return 0;
    }
    if (s->nfiles >= SED_MAX_FILES) {
        snprintf(err, errcap, "Too many files (limit %d).", SED_MAX_FILES);
        return -1;
    }
    if (s->nfiles == s->filecap) {
        int ncap = s->filecap ? s->filecap * 2 : 16;
        if (ncap > SED_MAX_FILES) ncap = SED_MAX_FILES;
        SedFile *nf = (SedFile *)realloc(s->files, sizeof(SedFile) * (size_t)ncap);
        if (!nf) {
            snprintf(err, errcap, "Out of memory.");
            return -1;
        }
        s->files = nf;
        s->filecap = ncap;
    }
    SedFile *f = &s->files[s->nfiles];
    memset(f, 0, sizeof(*f));
    f->path = strdup(resolved);
    if (!f->path) {
        snprintf(err, errcap, "Out of memory.");
        return -1;
    }
    f->status = SED_ST_UNCHANGED;
    s->nfiles++;
    return 0;
}

static int cmp_strp(const void *a, const void *b)
{
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

static int walk_add_dir(SedApp *s, const char *dir, int depth, int *added,
                        char *err, size_t errcap)
{
    if (depth > 16) return 0;
    DIR *d = opendir(dir);
    if (!d) {
        if (depth == 0) {
            snprintf(err, errcap, "cannot open folder: %s", strerror(errno));
            return -1;
        }
        return 0;
    }
    char **names = NULL;
    int nn = 0, ncap = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (nn == ncap) {
            int nc = ncap ? ncap * 2 : 32;
            char **nw = (char **)realloc(names, sizeof(char *) * (size_t)nc);
            if (!nw) break;
            names = nw;
            ncap = nc;
        }
        names[nn] = strdup(de->d_name);
        if (names[nn]) nn++;
    }
    closedir(d);
    if (nn > 1) qsort(names, (size_t)nn, sizeof(char *), cmp_strp);
    int rc = 0;
    for (int i = 0; i < nn; i++) {
        char full[SED_APP_PATH_MAX];
        int n = snprintf(full, sizeof(full), "%s/%s", dir, names[i]);
        int failed = 0;
        if (n < 0 || (size_t)n >= sizeof(full)) {
            free(names[i]);
            continue;
        }
        struct stat st;
        if (lstat(full, &st) == 0) {
            if (S_ISLNK(st.st_mode)) {
                /* symlinks are skipped (no cycles, no outside targets) */
            } else if (S_ISDIR(st.st_mode)) {
                if (walk_add_dir(s, full, depth + 1, added, err, errcap) != 0) {
                    rc = -1;
                    failed = 1;
                }
            } else if (S_ISREG(st.st_mode)) {
                int before = s->nfiles;
                if (add_file_resolved(s, full, err, errcap) != 0) {
                    rc = -1;
                    failed = 1;
                } else if (s->nfiles > before) {
                    (*added)++;
                }
            }
        }
        free(names[i]);
        if (failed) {
            for (int j = i + 1; j < nn; j++) free(names[j]);
            break;
        }
    }
    free(names);
    return rc;
}

static int add_input_path(SedApp *s, const char *input, int *added, char *err, size_t errcap)
{
    char resolved[SED_APP_PATH_MAX];
    resolve_path(input, resolved, sizeof(resolved));
    struct stat st;
    if (stat(resolved, &st) != 0) {
        snprintf(err, errcap, "cannot access %.180s: %s", resolved, strerror(errno));
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        return walk_add_dir(s, resolved, 0, added, err, errcap);
    }
    if (!S_ISREG(st.st_mode)) {
        snprintf(err, errcap, "%.200s is not a regular file or folder", resolved);
        return -1;
    }
    if (add_file_resolved(s, resolved, err, errcap) != 0) return -1;
    (*added)++;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Previews                                                            */
/* ------------------------------------------------------------------ */

static void clear_plines(SedApp *s)
{
    for (int i = 0; i < s->nplines; i++) {
        free(s->plines[i].before);
        free(s->plines[i].after);
    }
    s->nplines = 0;
    s->ptotal_changed = 0;
    s->peol_only = 0;
}

static char *dup_trunc(const char *data, size_t len)
{
    size_t use = len;
    int trunc = 0;
    if (use > SED_PREVIEW_LINE_MAX - 3u) { use = SED_PREVIEW_LINE_MAX - 3u; trunc = 1; }
    char *out = (char *)malloc(use + (trunc ? 4u : 1u));
    if (!out) return NULL;
    if (use) memcpy(out, data, use);
    if (trunc) { out[use++] = '.'; out[use++] = '.'; out[use++] = '.'; }
    out[use] = '\0';
    return out;
}

static void add_prev_line(SedApp *s, int line_no, const char *b, size_t bl,
                          const char *a, size_t al)
{
    if (s->nplines >= SED_PREVIEW_LINES) return;
    if (s->nplines == s->plinecap) {
        int ncap = s->plinecap ? s->plinecap * 2 : 16;
        SedPrevLine *np = (SedPrevLine *)realloc(s->plines, sizeof(SedPrevLine) * (size_t)ncap);
        if (!np) return;
        s->plines = np;
        s->plinecap = ncap;
    }
    SedPrevLine *pl = &s->plines[s->nplines];
    pl->before = dup_trunc(b ? b : "", bl);
    pl->after = dup_trunc(a ? a : "", al);
    if (!pl->before || !pl->after) {
        free(pl->before);
        free(pl->after);
        return;
    }
    pl->line_no = line_no;
    s->nplines++;
}

static void extract_line(const char *text, size_t len, size_t *pos,
                         const char **out_ptr, size_t *out_len, size_t *next_pos)
{
    size_t p = *pos;
    if (p >= len) {
        *out_ptr = text + len;
        *out_len = 0;
        *next_pos = p;
        return;
    }
    const char *nl = (const char *)memchr(text + p, '\n', len - p);
    size_t ce = nl ? (size_t)(nl - text) : len;
    size_t l = ce - p;
    if (l > 0 && text[ce - 1] == '\r') l--;
    *out_ptr = text + p;
    *out_len = l;
    *next_pos = nl ? ce + 1 : len;
}

static void compute_selected(SedApp *s)
{
    clear_plines(s);
    if (s->sel < 0 || s->sel >= s->nfiles) return;
    if (s->opt.mode != SED_MODE_REPLACE) return;
    SedFile *f = &s->files[s->sel];
    if (f->status != SED_ST_CHANGE) return;
    char *orig = NULL, *out = NULL;
    size_t orig_len = 0;
    char err[220] = "";
    if (read_whole_limited(f->path, &orig, &orig_len, err, sizeof(err)) != 0) return;
    SedResult res;
    if (sed_transform_text(orig, orig_len, &s->opt, &res, err, sizeof(err)) != 0) {
        free(orig);
        return;
    }
    out = res.out;
    size_t out_len = res.out_len;
    size_t ip = 0, op = 0;
    int line_no = 1, total = 0;
    while (ip < orig_len || op < out_len) {
        const char *ib = NULL, *ob = NULL;
        size_t ibl = 0, obl = 0, inext = ip, onext = op;
        int have_i = ip < orig_len, have_o = op < out_len;
        if (have_i) extract_line(orig, orig_len, &ip, &ib, &ibl, &inext);
        if (have_o) extract_line(out, out_len, &op, &ob, &obl, &onext);
        if (have_i != have_o) break;
        if (!have_i && !have_o) break;
        if (ibl != obl || (ibl && memcmp(ib, ob, ibl) != 0)) {
            total++;
            add_prev_line(s, line_no, ib, ibl, ob, obl);
        }
        ip = inext;
        op = onext;
        line_no++;
    }
    s->ptotal_changed = total;
    s->peol_only = total == 0 && f->changed;
    free(out);
    free(orig);
}

static void refresh_all(SedApp *s, PuiApp *ui)
{
    int empty = s->opt.pattern[0] == '\0';
    s->pattern_err[0] = '\0';
    if (!empty) {
        char err[220] = "";
        if (sed_validate_options(&s->opt, err, sizeof(err)) != 0)
            snprintf(s->pattern_err, sizeof(s->pattern_err), "%s", err);
    }
    int badpat = s->pattern_err[0] != '\0';
    for (int i = 0; i < s->nfiles; i++) {
        SedFile *f = &s->files[i];
        f->status = SED_ST_UNCHANGED;
        f->matches = 0;
        f->lines_changed = 0;
        f->changed = 0;
        f->newpath[0] = '\0';
        f->err[0] = '\0';
        if (empty) continue;
        if (badpat) {
            f->status = SED_ST_ERROR;
            snprintf(f->err, sizeof(f->err), "%.190s", s->pattern_err);
            continue;
        }
        if (s->opt.mode == SED_MODE_REPLACE) {
            char *buf = NULL;
            size_t len = 0;
            char err[220] = "";
            if (read_whole_limited(f->path, &buf, &len, err, sizeof(err)) != 0) {
                f->status = SED_ST_ERROR;
                snprintf(f->err, sizeof(f->err), "%.190s", err);
                continue;
            }
            SedResult res;
            int rc = sed_transform_text(buf, len, &s->opt, &res, err, sizeof(err));
            free(buf);
            if (rc != 0) {
                f->status = SED_ST_ERROR;
                snprintf(f->err, sizeof(f->err), "%.190s", err[0] ? err : "transform failed");
                continue;
            }
            f->matches = res.matches;
            f->lines_changed = res.lines_changed;
            f->changed = res.changed;
            if (res.changed) f->status = SED_ST_CHANGE;
            sed_result_free(&res);
        } else {
            char np[SED_APP_PATH_MAX];
            int changed = 0;
            char err[220] = "";
            if (sed_rename_target(f->path, &s->opt, np, sizeof(np), &changed, err, sizeof(err)) != 0) {
                f->status = SED_ST_ERROR;
                snprintf(f->err, sizeof(f->err), "%.190s", err);
                continue;
            }
            if (!changed) continue;
            f->status = SED_ST_RENAME;
            snprintf(f->newpath, sizeof(f->newpath), "%s", np);
        }
    }
    if (s->opt.mode == SED_MODE_RENAME && !empty && !badpat) {
        for (int i = 0; i < s->nfiles; i++) {
            SedFile *fi = &s->files[i];
            if (fi->status != SED_ST_RENAME) continue;
            if (pc_file_exists(fi->newpath)) {
                fi->status = SED_ST_CONFLICT;
                snprintf(fi->err, sizeof(fi->err), "%s", "target exists");
                continue;
            }
            for (int j = 0; j < s->nfiles; j++) {
                if (j == i) continue;
                if (!strcmp(s->files[j].newpath, fi->newpath) &&
                    s->files[j].status == SED_ST_RENAME) {
                    fi->status = SED_ST_CONFLICT;
                    snprintf(fi->err, sizeof(fi->err), "%s", "duplicate target");
                    break;
                }
                if (!strcmp(s->files[j].path, fi->newpath)) {
                    fi->status = SED_ST_CONFLICT;
                    snprintf(fi->err, sizeof(fi->err), "%s", "target is another selected file");
                    break;
                }
            }
        }
        for (int i = 0; i < s->nfiles; i++) {
            SedFile *fi = &s->files[i];
            if (fi->status != SED_ST_RENAME) continue;
            for (int j = i + 1; j < s->nfiles; j++) {
                SedFile *fj = &s->files[j];
                if (fj->status == SED_ST_RENAME && !strcmp(fi->newpath, fj->newpath)) {
                    fi->status = SED_ST_CONFLICT;
                    snprintf(fi->err, sizeof(fi->err), "%s", "duplicate target");
                    fj->status = SED_ST_CONFLICT;
                    snprintf(fj->err, sizeof(fj->err), "%s", "duplicate target");
                    break;
                }
            }
        }
    }
    if (s->sel >= s->nfiles) s->sel = s->nfiles - 1;
    if (s->sel < 0 && s->nfiles > 0) s->sel = 0;
    if (s->nfiles <= 0) s->sel = -1;
    sed_app_layout(s, ui);
    if (s->sel >= 0) sed_app_ensure_visible(s);
    compute_selected(s);
    if (ui) {
        sed_app_update_labels(s, ui);
        sed_app_update_status_right(s, ui);
        pui_mark_dirty(ui);
    }
}

/* ------------------------------------------------------------------ */
/* Undo                                                                */
/* ------------------------------------------------------------------ */

static void undo_clear(SedApp *s)
{
    for (int i = 0; i < s->nundo; i++) {
        free(s->undo[i].old_path);
        free(s->undo[i].new_path);
        free(s->undo[i].old_data);
    }
    s->nundo = 0;
    s->undo_valid = 0;
}

static int undo_add_content(SedApp *s, const char *old_path, char *old_data, size_t old_len)
{
    SedUndoItem *ni = (SedUndoItem *)realloc(s->undo, sizeof(SedUndoItem) * (size_t)(s->nundo + 1));
    if (!ni) return -1;
    s->undo = ni;
    SedUndoItem *it = &s->undo[s->nundo];
    memset(it, 0, sizeof(*it));
    it->is_rename = 0;
    it->old_path = strdup(old_path);
    if (!it->old_path) return -1;
    it->old_data = old_data;
    it->old_len = old_len;
    s->nundo++;
    return 0;
}

static int undo_add_rename(SedApp *s, const char *old_path, const char *new_path)
{
    SedUndoItem *ni = (SedUndoItem *)realloc(s->undo, sizeof(SedUndoItem) * (size_t)(s->nundo + 1));
    if (!ni) return -1;
    s->undo = ni;
    SedUndoItem *it = &s->undo[s->nundo];
    memset(it, 0, sizeof(*it));
    it->is_rename = 1;
    it->old_path = strdup(old_path);
    it->new_path = strdup(new_path);
    if (!it->old_path || !it->new_path) {
        free(it->old_path);
        free(it->new_path);
        return -1;
    }
    s->nundo++;
    return 0;
}

static void do_undo(SedApp *s, PuiApp *ui)
{
    if (!s->undo_valid || s->nundo == 0) {
        sed_status(ui, 2.2, "Nothing to undo");
        return;
    }
    int restored = 0;
    char first_err[220] = "";
    for (int i = s->nundo - 1; i >= 0; i--) {
        SedUndoItem *it = &s->undo[i];
        if (it->is_rename) {
            if (rename(it->new_path, it->old_path) != 0) {
                if (!first_err[0]) snprintf(first_err, sizeof(first_err), "%s: %s", it->old_path, strerror(errno));
            } else {
                for (int j = 0; j < s->nfiles; j++) {
                    if (!strcmp(s->files[j].path, it->new_path)) {
                        char newold[SED_APP_PATH_MAX];
                        snprintf(newold, sizeof(newold), "%s", it->old_path);
                        free(s->files[j].path);
                        s->files[j].path = strdup(newold);
                        break;
                    }
                }
                restored++;
            }
        } else {
            char err[220] = "";
            if (pc_write_file_atomic(it->old_path, it->old_data ? it->old_data : "",
                                     it->old_len, err, sizeof(err)) != 0) {
                if (!first_err[0]) snprintf(first_err, sizeof(first_err), "%s", err[0] ? err : "write failed");
            } else {
                restored++;
            }
        }
    }
    undo_clear(s);
    refresh_all(s, ui);
    if (first_err[0]) sed_show_error(ui, "Undo incomplete", first_err);
    else sed_status(ui, 3.0, "Undid %d change%s", restored, restored == 1 ? "" : "s");
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* Apply                                                               */
/* ------------------------------------------------------------------ */

static void do_apply(SedApp *s, PuiApp *ui)
{
    if (!s->opt.pattern[0]) {
        sed_status(ui, 2.0, "Enter a find pattern first");
        return;
    }
    int applied = 0;
    char first_err[240] = "";
    undo_clear(s);
    if (s->opt.mode == SED_MODE_REPLACE) {
        unsigned long long backup_bytes = 0;
        for (int i = 0; i < s->nfiles; i++) {
            if (s->files[i].status != SED_ST_CHANGE) continue;
            struct stat st;
            if (stat(s->files[i].path, &st) == 0 && st.st_size > 0)
                backup_bytes += (unsigned long long)st.st_size;
        }
        if (backup_bytes > SED_UNDO_CAP) {
            sed_show_error(ui, "Cannot apply",
                           "The undo backup limit (64 MiB) would be exceeded. Apply fewer files at a time.");
            return;
        }
        for (int i = 0; i < s->nfiles; i++) {
            SedFile *f = &s->files[i];
            if (f->status != SED_ST_CHANGE) continue;
            char *orig = NULL;
            size_t orig_len = 0;
            char err[220] = "";
            if (read_whole_limited(f->path, &orig, &orig_len, err, sizeof(err)) != 0) {
                if (!first_err[0]) snprintf(first_err, sizeof(first_err), "%s: %s", f->path, err);
                break;
            }
            SedResult res;
            if (sed_transform_text(orig, orig_len, &s->opt, &res, err, sizeof(err)) != 0) {
                if (!first_err[0]) snprintf(first_err, sizeof(first_err), "%s: %s", f->path, err);
                free(orig);
                break;
            }
            if (pc_write_file_atomic(f->path, res.out ? res.out : "", res.out_len, err, sizeof(err)) != 0) {
                if (!first_err[0]) snprintf(first_err, sizeof(first_err), "%s: %s", f->path, err);
                sed_result_free(&res);
                free(orig);
                break;
            }
            sed_result_free(&res);
            if (undo_add_content(s, f->path, orig, orig_len) != 0) {
                free(orig);
                if (!first_err[0]) snprintf(first_err, sizeof(first_err), "out of memory saving undo data");
                break;
            }
            applied++;        }
    } else {
        for (int i = 0; i < s->nfiles; i++) {
            SedFile *f = &s->files[i];
            if (f->status != SED_ST_RENAME) continue;
            if (pc_file_exists(f->newpath)) {
                if (!first_err[0]) snprintf(first_err, sizeof(first_err), "%.180s: target exists", f->newpath);
                f->status = SED_ST_CONFLICT;
                snprintf(f->err, sizeof(f->err), "target exists");
                continue;
            }
            char *oldp = strdup(f->path);
            char *newp = strdup(f->newpath);
            if (!oldp || !newp) {
                free(oldp); free(newp);
                if (!first_err[0]) snprintf(first_err, sizeof(first_err), "out of memory");
                break;
            }
            if (rename(oldp, newp) != 0) {
                if (!first_err[0]) snprintf(first_err, sizeof(first_err), "%s: %s", oldp, strerror(errno));
                free(oldp); free(newp);
                continue;
            }
            if (undo_add_rename(s, oldp, newp) != 0) {
                /* roll back this rename if undo bookkeeping fails */
                rename(newp, oldp);
                free(oldp); free(newp);
                if (!first_err[0]) snprintf(first_err, sizeof(first_err), "out of memory saving undo data");
                break;
            }
            free(f->path);
            f->path = oldp;
            applied++;
            free(newp);
        }
    }
    s->undo_valid = s->nundo > 0;
    refresh_all(s, ui);
    if (first_err[0]) sed_show_error(ui, "Apply incomplete", first_err);
    if (applied > 0)
        sed_status(ui, 3.5, s->opt.mode == SED_MODE_RENAME ? "Renamed %d file%s" : "Applied replacements to %d file%s",
                   applied, applied == 1 ? "" : "s");
    else if (!first_err[0])
        sed_status(ui, 2.5, "Nothing applied");
    pui_mark_dirty(ui);
}

static void apply_confirm_cb(PuiApp *ui, int yes)
{
    SedApp *s = (SedApp *)ui->user;
    if (!s || !yes) return;
    do_apply(s, ui);
}

static void apply_request(SedApp *s, PuiApp *ui)
{
    if (s->nfiles == 0) {
        sed_status(ui, 2.2, "Add files first");
        return;
    }
    refresh_all(s, ui);
    if (s->pattern_err[0]) {
        sed_show_error(ui, "Invalid pattern", s->pattern_err);
        return;
    }
    if (!s->opt.pattern[0]) {
        sed_status(ui, 2.4, "Enter a find pattern first");
        return;
    }
    int pending = 0;
    for (int i = 0; i < s->nfiles; i++) {
        if (s->opt.mode == SED_MODE_REPLACE && s->files[i].status == SED_ST_CHANGE) pending++;
        if (s->opt.mode == SED_MODE_RENAME && s->files[i].status == SED_ST_RENAME) pending++;
    }
    if (pending == 0) {
        sed_status(ui, 2.5, "Nothing to apply");
        return;
    }
    char title[80], msg[260];
    if (s->opt.mode == SED_MODE_REPLACE) {
        snprintf(title, sizeof(title), "Apply replacements?");
        snprintf(msg, sizeof(msg),
                 "Replace text in %d file%s? Original content is kept for one undo step.",
                 pending, pending == 1 ? "" : "s");
    } else {
        snprintf(title, sizeof(title), "Rename files?");
        snprintf(msg, sizeof(msg), "Rename %d file%s? Conflicts and errors are skipped.",
                 pending, pending == 1 ? "" : "s");
    }
    pui_confirm_open(ui, title, msg, "Apply", 1, apply_confirm_cb);
}

/* ------------------------------------------------------------------ */
/* Layout / labels / scrolling                                         */
/* ------------------------------------------------------------------ */

void sed_app_layout(SedApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    SedLayout *L = &s->L;
    float cx = (float)ui->content_x, cy = (float)ui->content_y;
    float cw = (float)ui->content_w, ch = (float)ui->content_h;
    L->card = (PuiRect){ cx, cy, cw, ch };

    struct { PuiRect *r; float w; } tb[] = {
        { &L->r_add_folder, 96.0f }, { &L->r_clear, 56.0f }, { &L->r_replace, 74.0f },
        { &L->r_rename, 68.0f }, { &L->r_regex, 62.0f }, { &L->r_icase, 100.0f },
        { &L->r_all, 58.0f }, { &L->r_eol, 104.0f }
    };
    float x = cx + 12.0f;
    for (size_t i = 0; i < sizeof(tb) / sizeof(tb[0]); i++) {
        *tb[i].r = (PuiRect){ x, cy + 10.0f, tb[i].w, 28.0f };
        x += tb[i].w + 5.0f;
    }
    float inner = cw - 24.0f;
    float find_w = (inner - 10.0f) * 0.38f;
    if (find_w < 140.0f) find_w = 140.0f;
    float repl_w = inner - 10.0f - find_w;
    if (repl_w < 120.0f) repl_w = 120.0f;
    L->find_rect = (PuiRect){ cx + 12.0f, cy + 46.0f, find_w, 32.0f };
    L->repl_rect = (PuiRect){ cx + 12.0f + find_w + 10.0f, cy + 46.0f, repl_w, 32.0f };

    float top = cy + 88.0f;
    float bottom = cy + ch - 14.0f;
    float ph = bottom - top;
    if (ph < 140.0f) ph = 140.0f;
    float iw = cw >= 1120.0f ? 420.0f : 320.0f;
    float lw = cw - 24.0f - iw - 10.0f;
    if (lw < 320.0f) {
        lw = 320.0f;
        iw = cw - 24.0f - lw - 10.0f;
        if (iw < 180.0f) iw = 180.0f;
    }
    L->list_panel = (PuiRect){ cx + 12.0f, top, lw, ph };
    L->insp_panel = (PuiRect){ L->list_panel.x + lw + 10.0f, top, iw, ph };
    L->header_rect = (PuiRect){ L->list_panel.x + 8.0f, L->list_panel.y + 10.0f,
                                L->list_panel.w - 24.0f, 28.0f };
    float body_y = L->header_rect.y + L->header_rect.h + 4.0f;
    float body_h = L->list_panel.y + L->list_panel.h - 10.0f - body_y;
    if (body_h < 28.0f) body_h = 28.0f;
    L->list_body = (PuiRect){ L->list_panel.x + 8.0f, body_y,
                              L->list_panel.w - 24.0f, body_h };
    L->vscroll_track = (PuiRect){ L->list_panel.x + L->list_panel.w - 14.0f, body_y,
                                  8.0f, body_h };
    L->status_w = 90.0f;
    L->detail_w = 150.0f;
    L->file_off = L->status_w + 8.0f + L->detail_w + 8.0f;
    L->file_w = L->list_body.w - L->file_off - 2.0f;
    if (L->file_w < 80.0f) L->file_w = 80.0f;
    L->row_h = 28.0f;
    int vis = (int)(L->list_body.h / L->row_h);
    if (vis < 1) vis = 1;
    L->visible_rows = vis;
    int maxs = s->nfiles > vis ? s->nfiles - vis : 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->nfiles <= 0) s->sel = -1;
    else if (s->sel >= s->nfiles) s->sel = s->nfiles - 1;
    if (s->nfiles > vis) {
        float th = L->vscroll_track.h * (float)vis / (float)s->nfiles;
        if (th < 26.0f) th = 26.0f;
        if (th > L->vscroll_track.h) th = L->vscroll_track.h;
        float frac = maxs > 0 ? (float)s->scroll_row / (float)maxs : 0.0f;
        L->vscroll_thumb = (PuiRect){ L->vscroll_track.x,
                                      L->vscroll_track.y + (L->vscroll_track.h - th) * frac,
                                      6.0f, th };
    } else {
        L->vscroll_thumb = (PuiRect){ 0, 0, 0, 0 };
    }
}

void sed_app_ensure_visible(SedApp *s)
{
    if (!s) return;
    if (s->nfiles <= 0) { s->sel = -1; s->scroll_row = 0; return; }
    if (s->sel < 0) s->sel = 0;
    if (s->sel >= s->nfiles) s->sel = s->nfiles - 1;
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    if (s->sel < s->scroll_row) s->scroll_row = s->sel;
    if (s->sel >= s->scroll_row + vis) s->scroll_row = s->sel - vis + 1;
    int maxs = s->nfiles > vis ? s->nfiles - vis : 0;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
}

void sed_app_update_labels(SedApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    pui_set_chip(ui, "%d file%s", s->nfiles, s->nfiles == 1 ? "" : "s");
    pui_set_title(ui, "sedpretty \xE2\x80\x94 %s",
                  s->opt.mode == SED_MODE_RENAME ? "rename" : "replace");
}

void sed_app_update_status_right(SedApp *s, PuiApp *ui)
{
    if (!s || !ui) return;
    if (s->pattern_err[0]) {
        pui_set_status_right(ui, "pattern error");
        return;
    }
    if (!s->opt.pattern[0]) {
        pui_set_status_right(ui, "%d file%s \xC2\xB7 enter Find", s->nfiles, s->nfiles == 1 ? "" : "s");
        return;
    }
    int pending = 0, unchanged = 0, conflict = 0, errors = 0;
    for (int i = 0; i < s->nfiles; i++) {
        switch (s->files[i].status) {
        case SED_ST_CHANGE:
        case SED_ST_RENAME: pending++; break;
        case SED_ST_UNCHANGED: unchanged++; break;
        case SED_ST_CONFLICT: conflict++; break;
        default: errors++; break;
        }
    }
    if (s->opt.mode == SED_MODE_RENAME)
        pui_set_status_right(ui, "%d to rename \xC2\xB7 %d unchanged \xC2\xB7 %d conflict \xC2\xB7 %d err",
                             pending, unchanged, conflict, errors);
    else
        pui_set_status_right(ui, "%d will change \xC2\xB7 %d unchanged \xC2\xB7 %d errs",
                             pending, unchanged, errors);
}

/* ------------------------------------------------------------------ */
/* Input: pickers, callbacks, actions                                  */
/* ------------------------------------------------------------------ */

static void start_dir_for(SedApp *s, char *out, size_t cap)
{
    if (s->sel >= 0 && s->sel < s->nfiles) pc_dirname(s->files[s->sel].path, out, cap);
    else snprintf(out, cap, ".");
    if (!out[0]) snprintf(out, cap, ".");
}

static void do_open_files(SedApp *s, PuiApp *ui)
{
    char dir[SED_APP_PATH_MAX];
    start_dir_for(s, dir, sizeof(dir));
    pui_picker_open(ui, "Add files", dir, PUI_PICK_MULTI, "", add_files_cb);
}

static void add_files_cb(PuiApp *ui, char **paths, int count)
{
    SedApp *s = (SedApp *)ui->user;
    if (!s || count <= 0 || !paths) return;
    int before = s->nfiles;
    char err[240] = "";
    for (int i = 0; i < count; i++) {
        int added = 0;
        if (add_input_path(s, paths[i], &added, err, sizeof(err)) != 0) break;
    }
    if (s->nfiles > before) {
        if (s->sel < 0) s->sel = before;
        refresh_all(s, ui);
        sed_status(ui, 2.8, "Added %d file%s", s->nfiles - before,
                   s->nfiles - before == 1 ? "" : "s");
    } else {
        sed_status(ui, 2.2, "No new files added");
        sed_app_update_labels(s, ui);
        sed_app_update_status_right(s, ui);
        pui_mark_dirty(ui);
    }
    if (err[0]) sed_show_error(ui, "Cannot add files", err);
}

static void add_folder_cb(PuiApp *ui, char **paths, int count)
{
    SedApp *s = (SedApp *)ui->user;
    if (!s || count <= 0 || !paths || !paths[0]) return;
    int before = s->nfiles;
    int added = 0;
    char err[240] = "";
    int rc = add_input_path(s, paths[0], &added, err, sizeof(err));
    if (s->nfiles > before) {
        if (s->sel < 0) s->sel = before;
        refresh_all(s, ui);
        if (rc == 0)
            sed_status(ui, 2.8, "Added %d file%s from folder", s->nfiles - before,
                       s->nfiles - before == 1 ? "" : "s");
    }
    if (rc != 0) sed_show_error(ui, "Cannot add folder", err[0] ? err : "The folder could not be scanned.");
    else if (s->nfiles == before) {
        sed_status(ui, 2.2, "No new files found in folder");
        sed_app_update_labels(s, ui);
        sed_app_update_status_right(s, ui);
        pui_mark_dirty(ui);
    }
}

static void do_clear_files(SedApp *s, PuiApp *ui)
{
    for (int i = 0; i < s->nfiles; i++) sed_file_clear(&s->files[i]);
    s->nfiles = 0;
    s->sel = -1;
    s->scroll_row = 0;
    refresh_all(s, ui);
    sed_status(ui, 2.2, "Cleared file list");
}

static void apply_scroll_y(SedApp *s, PuiApp *ui, int y)
{
    SedLayout *L = &s->L;
    int vis = L->visible_rows > 0 ? L->visible_rows : 1;
    int maxs = s->nfiles > vis ? s->nfiles - vis : 0;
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

static void select_row(SedApp *s, PuiApp *ui, int row)
{
    if (row < 0 || row >= s->nfiles) return;
    if (s->sel != row) {
        s->sel = row;
        compute_selected(s);
    }
    sed_app_layout(s, ui);
    sed_app_ensure_visible(s);
    pui_mark_dirty(ui);
}

static char *field_buf(SedApp *s, size_t **cursor, size_t *cap)
{
    if (s->focus_field == 1) {
        *cursor = &s->find_cursor;
        *cap = SED_MAX_PATTERN;
        return s->opt.pattern;
    }
    if (s->focus_field == 2) {
        *cursor = &s->repl_cursor;
        *cap = SED_MAX_REPLACEMENT;
        return s->opt.replacement;
    }
    return NULL;
}

static void field_changed(SedApp *s, PuiApp *ui)
{
    refresh_all(s, ui);
}

static void field_insert_cp(SedApp *s, PuiApp *ui, uint32_t cp)
{
    size_t *cur = NULL, cap = 0;
    char *buf = field_buf(s, &cur, &cap);
    if (!buf || !cur) return;
    char enc[4];
    int n = pc_utf8_encode(cp, enc);
    if (n <= 0) return;
    size_t len = strlen(buf);
    if (len + (size_t)n >= cap) return;
    if (*cur > len) *cur = len;
    memmove(buf + *cur + (size_t)n, buf + *cur, len - *cur + 1u);
    memcpy(buf + *cur, enc, (size_t)n);
    *cur += (size_t)n;
    field_changed(s, ui);
}

static void field_backspace(SedApp *s, PuiApp *ui)
{
    size_t *cur = NULL, cap = 0;
    char *buf = field_buf(s, &cur, &cap);
    if (!buf || !cur || *cur == 0) return;
    size_t prev = u8_prev(buf, *cur);
    memmove(buf + prev, buf + *cur, strlen(buf) - *cur + 1u);
    *cur = prev;
    field_changed(s, ui);
}

static void field_delete(SedApp *s, PuiApp *ui)
{
    size_t *cur = NULL, cap = 0;
    char *buf = field_buf(s, &cur, &cap);
    if (!buf || !cur) return;
    size_t len = strlen(buf);
    if (*cur >= len) return;
    size_t next = u8_next(buf, len, *cur);
    memmove(buf + *cur, buf + next, len - next + 1u);
    field_changed(s, ui);
}

static void cb_draw(PuiApp *ui)
{
    SedApp *s = (SedApp *)ui->user;
    if (s) sed_app_draw(s, ui);
}

static void cb_button(PuiApp *ui, int id)
{
    SedApp *s = (SedApp *)ui->user;
    if (!s) return;
    if (id == SED_BTN_OPEN) do_open_files(s, ui);
    else if (id == SED_BTN_UNDO) do_undo(s, ui);
    else if (id == SED_BTN_APPLY) apply_request(s, ui);
}

static void cycle_eol(SedApp *s, PuiApp *ui)
{
    s->opt.eol = (s->opt.eol + 1) % 3;
    refresh_all(s, ui);
    sed_status(ui, 2.0, "Line endings: %s", sed_eol_name(s->opt.eol));
}

static void cb_key(PuiApp *ui, unsigned int keysym, unsigned int state)
{
    SedApp *s = (SedApp *)ui->user;
    if (!s) return;
    sed_app_layout(s, ui);
    int ctrl = (state & 4u) != 0;
    unsigned int k = keysym;
    if (k >= 'A' && k <= 'Z') k += 32;

    if (ctrl) {
        if (k == 'o') { s->focus_field = 0; do_open_files(s, ui); return; }
        if (k == 'z') { s->focus_field = 0; do_undo(s, ui); return; }
        if (k == 'f') { s->focus_field = 1; s->find_cursor = strlen(s->opt.pattern); pui_mark_dirty(ui); return; }
        if (k == 'h') { s->focus_field = 2; s->repl_cursor = strlen(s->opt.replacement); pui_mark_dirty(ui); return; }
        if (k == 'q') { pui_close(ui); return; }
        if (keysym == XK_Return || keysym == XK_KP_Enter) {
            s->focus_field = 0;
            apply_request(s, ui);
            return;
        }
    }
    if (keysym == XK_Escape) {
        if (s->focus_field) {
            s->focus_field = 0;
            pui_mark_dirty(ui);
        }
        return;
    }
    if (s->focus_field) {
        size_t *cur = NULL, cap = 0;
        char *buf = field_buf(s, &cur, &cap);
        if (!buf || !cur) return;
        size_t len = strlen(buf);
        if (*cur > len) *cur = len;
        if (keysym == XK_Return || keysym == XK_KP_Enter) {
            s->focus_field = 0;
            pui_mark_dirty(ui);
            return;
        }
        if (keysym == XK_Tab) {
            s->focus_field = s->focus_field == 1 ? 2 : 1;
            if (s->focus_field == 1) s->find_cursor = strlen(s->opt.pattern);
            else s->repl_cursor = strlen(s->opt.replacement);
            pui_mark_dirty(ui);
            return;
        }
        if (keysym == XK_Left) { *cur = u8_prev(buf, *cur); pui_mark_dirty(ui); return; }
        if (keysym == XK_Right) { *cur = u8_next(buf, len, *cur); pui_mark_dirty(ui); return; }
        if (keysym == XK_Home) { *cur = 0; pui_mark_dirty(ui); return; }
        if (keysym == XK_End) { *cur = len; pui_mark_dirty(ui); return; }
        if (keysym == XK_BackSpace) { field_backspace(s, ui); return; }
        if (keysym == XK_Delete) { field_delete(s, ui); return; }
        if (keysym == XK_Up || keysym == XK_Down || keysym == XK_PageUp || keysym == XK_PageDown) {
            s->focus_field = 0;
        } else {
            if (ctrl) return;
            uint32_t cp = 0;
            if (keysym >= 0x20u && keysym <= 0x7Eu) cp = keysym;
            else if (keysym >= 0xA0u && keysym <= 0xFFu) cp = keysym;
            else if ((keysym & 0xFF000000u) == 0x01000000u) cp = keysym & 0x00FFFFFFu;
            if (cp >= 0x20u && cp <= 0x10FFFFu && cp != 0x7Fu) field_insert_cp(s, ui, cp);
            return;
        }
    }
    if (keysym == '/') {
        s->focus_field = 1;
        s->find_cursor = strlen(s->opt.pattern);
        pui_mark_dirty(ui);
        return;
    }
    if (s->nfiles <= 0) return;
    int vis = s->L.visible_rows > 0 ? s->L.visible_rows : 1;
    int old = s->sel;
    if (keysym == XK_Up) {
        if (s->sel < 0) s->sel = 0;
        else if (s->sel > 0) s->sel--;
    } else if (keysym == XK_Down) {
        if (s->sel < 0) s->sel = 0;
        else if (s->sel < s->nfiles - 1) s->sel++;
    } else if (keysym == XK_PageUp) {
        int page = vis > 1 ? vis - 1 : 1;
        s->sel -= page;
        if (s->sel < 0) s->sel = 0;
    } else if (keysym == XK_PageDown) {
        int page = vis > 1 ? vis - 1 : 1;
        s->sel += page;
        if (s->sel >= s->nfiles) s->sel = s->nfiles - 1;
    } else if (keysym == XK_Home) {
        s->sel = 0;
    } else if (keysym == XK_End) {
        s->sel = s->nfiles - 1;
    } else {
        return;
    }
    if (s->sel != old) compute_selected(s);
    sed_app_ensure_visible(s);
    pui_mark_dirty(ui);
}

static void cb_click(PuiApp *ui, int x, int y, int button)
{
    SedApp *s = (SedApp *)ui->user;
    if (!s || button != 1) return;
    if (pui_modal_active(ui)) return;
    sed_app_layout(s, ui);
    SedLayout *L = &s->L;
    if ((float)x < L->card.x || (float)x >= L->card.x + L->card.w ||
        (float)y < L->card.y || (float)y >= L->card.y + L->card.h) return;

    PuiRect tb[] = { L->r_add_folder, L->r_clear, L->r_replace, L->r_rename,
                     L->r_regex, L->r_icase, L->r_all, L->r_eol };
    for (int i = 0; i < 8; i++) {
        PuiRect r = tb[i];
        if ((float)x >= r.x && (float)x < r.x + r.w && (float)y >= r.y && (float)y < r.y + r.h) {
            s->focus_field = 0;
            switch (i) {
            case 0: {
                char dir[SED_APP_PATH_MAX];
                start_dir_for(s, dir, sizeof(dir));
                pui_picker_open(ui, "Add folder (recursive)", dir, PUI_PICK_DIR, "", add_folder_cb);
                break;
            }
            case 1:
                do_clear_files(s, ui);
                break;
            case 2:
                if (s->opt.mode != SED_MODE_REPLACE) {
                    s->opt.mode = SED_MODE_REPLACE;
                    refresh_all(s, ui);
                    sed_status(ui, 2.0, "Replace mode");
                }
                break;
            case 3:
                if (s->opt.mode != SED_MODE_RENAME) {
                    s->opt.mode = SED_MODE_RENAME;
                    refresh_all(s, ui);
                    sed_status(ui, 2.0, "Rename mode (basenames only)");
                }
                break;
            case 4:
                s->opt.regex = !s->opt.regex;
                refresh_all(s, ui);
                sed_status(ui, 2.0, s->opt.regex ? "Regex mode" : "Literal mode");
                break;
            case 5:
                s->opt.ignore_case = !s->opt.ignore_case;
                refresh_all(s, ui);
                sed_status(ui, 2.0, s->opt.ignore_case ? "Ignore case on" : "Ignore case off");
                break;
            case 6:
                s->opt.replace_all = !s->opt.replace_all;
                refresh_all(s, ui);
                sed_status(ui, 2.0, s->opt.replace_all ? "Replace all matches per line" : "Replace first match per line");
                break;
            case 7:
                cycle_eol(s, ui);
                break;
            default: break;
            }
            return;
        }
    }
    if ((float)x >= L->find_rect.x && (float)x < L->find_rect.x + L->find_rect.w &&
        (float)y >= L->find_rect.y && (float)y < L->find_rect.y + L->find_rect.h) {
        s->focus_field = 1;
        s->find_cursor = strlen(s->opt.pattern);
        s->drag_mode = SED_DRAG_NONE;
        pui_mark_dirty(ui);
        return;
    }
    if ((float)x >= L->repl_rect.x && (float)x < L->repl_rect.x + L->repl_rect.w &&
        (float)y >= L->repl_rect.y && (float)y < L->repl_rect.y + L->repl_rect.h) {
        s->focus_field = 2;
        s->repl_cursor = strlen(s->opt.replacement);
        s->drag_mode = SED_DRAG_NONE;
        pui_mark_dirty(ui);
        return;
    }
    s->focus_field = 0;

    if ((float)x < L->list_panel.x || (float)x >= L->list_panel.x + L->list_panel.w ||
        (float)y < L->list_panel.y || (float)y >= L->list_panel.y + L->list_panel.h) return;
    if ((float)x >= L->vscroll_track.x - 2.0f && (float)x <= L->vscroll_track.x + 10.0f &&
        (float)y >= L->vscroll_track.y && (float)y < L->vscroll_track.y + L->vscroll_track.h) {
        if (L->vscroll_thumb.h > 0.0f) {
            s->drag_mode = SED_DRAG_VSCROLL;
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
        if (row >= 0 && row < L->visible_rows && idx >= 0 && idx < s->nfiles)
            select_row(s, ui, idx);
    }
}

static void cb_move(PuiApp *ui, int x, int y)
{
    SedApp *s = (SedApp *)ui->user;
    if (!s) return;
    ui->mouse_x = x;
    ui->mouse_y = y;
    ui->mouse_inside = (x >= 0 && y >= 0);
    if (s->drag_mode == SED_DRAG_VSCROLL) {
        sed_app_layout(s, ui);
        apply_scroll_y(s, ui, y);
    }
    pui_mark_dirty(ui);
}

static void cb_release(PuiApp *ui, int x, int y, int button)
{
    (void)x; (void)y; (void)button;
    SedApp *s = (SedApp *)ui->user;
    if (!s) return;
    if (s->drag_mode != SED_DRAG_NONE) {
        s->drag_mode = SED_DRAG_NONE;
        pui_mark_dirty(ui);
    }
}

static void cb_wheel(PuiApp *ui, int x, int y, int delta, unsigned int state)
{
    (void)state;
    SedApp *s = (SedApp *)ui->user;
    if (!s || pui_modal_active(ui)) return;
    sed_app_layout(s, ui);
    SedLayout *L = &s->L;
    if ((float)x < L->list_panel.x || (float)x >= L->list_panel.x + L->list_panel.w ||
        (float)y < L->list_panel.y || (float)y >= L->list_panel.y + L->list_panel.h) return;
    if (s->nfiles <= 0) return;
    int vis = L->visible_rows > 0 ? L->visible_rows : 1;
    int maxs = s->nfiles > vis ? s->nfiles - vis : 0;
    s->scroll_row += delta > 0 ? -3 : 3;
    if (s->scroll_row < 0) s->scroll_row = 0;
    if (s->scroll_row > maxs) s->scroll_row = maxs;
    pui_mark_dirty(ui);
}

static void cb_resize(PuiApp *ui)
{
    SedApp *s = (SedApp *)ui->user;
    if (!s) return;
    sed_app_layout(s, ui);
    if (s->sel >= 0) sed_app_ensure_visible(s);
    pui_mark_dirty(ui);
}

/* ------------------------------------------------------------------ */
/* CLI / main                                                          */
/* ------------------------------------------------------------------ */

static void app_free(SedApp *s)
{
    if (!s) return;
    for (int i = 0; i < s->nfiles; i++) sed_file_clear(&s->files[i]);
    free(s->files);
    clear_plines(s);
    free(s->plines);
    undo_clear(s);
    free(s->undo);
}

static void print_help(void)
{
    printf(
"sedpretty - find/replace across files and bulk-rename basenames (dry-run first)\n"
"\n"
"Usage:\n"
"  sedpretty [options] [file|folder ...]\n"
"\n"
"Options:\n"
"  --mode replace|rename    Replace file contents (default) or rename basenames\n"
"  --find PATTERN           Find pattern (regex by default; max 511 bytes)\n"
"  --replace TEXT           Replacement text (max 511 bytes)\n"
"  --literal / --regex      Literal substring matching / regex matching (default)\n"
"  --ignore-case / --case-sensitive   Case handling (default case-sensitive)\n"
"  --first / --all          Replace first match per line/name or all (default all)\n"
"  --eol keep|lf|crlf       Line-ending handling for content mode (default keep)\n"
"  --theme light|dark       Start theme (default light)\n"
"  --width N, --height N    Window/render size (default 1280x840, minimum 940x620)\n"
"  --render OUT.png         Render the current preview state offscreen and exit\n"
"  --version, --help        Version / this help\n"
"\n"
"Regex subset (byte-oriented, GNU/PCRE-like but small):\n"
"  literals, '.', '^' and '$' per line, character classes [abc] [^a-z] with\n"
"  ranges, escapes \\d \\D \\w \\W \\s \\S \\n \\r \\t \\\\, quantifiers\n"
"  * + ? (greedy), alternation |, capturing groups (...) and (?:...).\n"
"  Not supported: {m,n} braces (treated literally), lazy quantifiers, lookaround,\n"
"  backreferences inside the pattern, Unicode classes/case folding, named groups.\n"
"  Matching is line-by-line; '.' and escapes do not consume newlines. The engine\n"
"  is greedy with a 1,000,000-step limit per operation (very complex patterns\n"
"  report an error). At most 16 capture groups; replacement may reference\n"
"  $1..$9 or \\1..\\9, whole match via $& or \\0; $$ \\$ \\\\ \\& are escapes.\n"
"\n"
"Preview and apply:\n"
"  Files are scanned immediately on every pattern/option/file change; the list\n"
"  shows Unchanged / Will change / Rename / Conflict / Error with per-file hit\n"
"  and line counts. The Preview panel shows changed lines (before in red, after\n"
"  in green; long lines clipped to 512 bytes for preview) or old/new rename\n"
"  basenames. Apply asks for confirmation, writes atomically in replace mode,\n"
"  and skips conflicts/errors in rename mode. Only non-conflicting renames whose\n"
"  target does not already exist are applied (no chain/swap resolution);\n"
"  duplicate targets and existing targets are marked Conflict. Rename mode\n"
"  transforms basenames only and rejects empty names, '.'/'..', path separators\n"
"  and control characters. EOL conversion applies to lines that had endings; a\n"
"  final line without a newline keeps no ending. The last applied operation\n"
"(content or rename) can be undone once with Ctrl+Z; content backups are kept\n"
"in memory and the batch is refused if original bytes would exceed 64 MiB.\n"
"Limits: 256 files, 16 MiB per file; previews scan synchronously.\n"
"\n"
"GUI keys and mouse:\n"
"  Ctrl+O or Open           Add files (multi-select picker)\n"
"  Add folder toolbar       Recursively add regular files (symlinks skipped, sorted)\n"
"  Clear toolbar            Clear the file list (options and undo are kept)\n"
"  Ctrl+F or / or click     Focus Find field; Ctrl+H or click focuses Replace\n"
"  Tab in a field           Switch between Find and Replace\n"
"  Left/Right/Home/End, Backspace/Delete   Edit the focused field\n"
"  Esc                      Leave the focused field\n"
"  Replace / Rename chips   Switch mode\n"
"  Regex / Ignore case      Toggle regex vs literal and case handling\n"
"  All / First chip         Toggle replacing all matches vs first per line\n"
"  EOL: Keep/LF/CRLF chip   Cycle line-ending conversion (content mode)\n"
"  Up/Down, PageUp/PageDown, Home/End   Select files; wheel/drag scrolls\n"
"  Click a row              Select file and show its before/after preview\n"
"  Ctrl+Enter or Apply      Confirm and apply the previewed changes\n"
"  Ctrl+Z or Undo           Undo the last applied operation\n"
"  Ctrl+Q or window close   Quit\n"
"\n"
"Files: relative paths and ~ resolve from the process working directory/home.\n"
"Renaming keeps the containing directory. Selecting files, editing fields and\n"
"changing options only update previews; nothing is written until Apply is\n"
"confirmed. Errors/conflicts are shown in the list and Preview panel.\n");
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
    SedOptions opt;
    sed_options_default(&opt);
    const char *theme_arg = "light";
    const char *render_out = NULL;
    int width = 1280, height = 840;
    const char **inputs = NULL;
    int ninputs = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_help(); free(inputs); return 0; }
        if (!strcmp(a, "--version")) { printf("sedpretty 1.0\n"); free(inputs); return 0; }
        if (!strcmp(a, "--literal")) { opt.regex = 0; continue; }
        if (!strcmp(a, "--regex")) { opt.regex = 1; continue; }
        if (!strcmp(a, "--ignore-case")) { opt.ignore_case = 1; continue; }
        if (!strcmp(a, "--case-sensitive")) { opt.ignore_case = 0; continue; }
        if (!strcmp(a, "--first")) { opt.replace_all = 0; continue; }
        if (!strcmp(a, "--all")) { opt.replace_all = 1; continue; }
        if (!strcmp(a, "--mode") || !strcmp(a, "--find") || !strcmp(a, "--replace") ||
            !strcmp(a, "--eol") || !strcmp(a, "--theme") || !strcmp(a, "--render") ||
            !strcmp(a, "--width") || !strcmp(a, "--height")) {
            if (i + 1 >= argc) { fprintf(stderr, "sedpretty: %s needs a value\n", a); free(inputs); return 2; }
            const char *v = argv[++i];
            if (!strcmp(a, "--mode")) {
                if (!strcmp(v, "replace")) opt.mode = SED_MODE_REPLACE;
                else if (!strcmp(v, "rename")) opt.mode = SED_MODE_RENAME;
                else { fprintf(stderr, "sedpretty: --mode must be replace or rename\n"); free(inputs); return 2; }
            } else if (!strcmp(a, "--find")) {
                if (strlen(v) >= SED_MAX_PATTERN) { fprintf(stderr, "sedpretty: --find is too long\n"); free(inputs); return 2; }
                snprintf(opt.pattern, sizeof(opt.pattern), "%s", v);
            } else if (!strcmp(a, "--replace")) {
                if (strlen(v) >= SED_MAX_REPLACEMENT) { fprintf(stderr, "sedpretty: --replace is too long\n"); free(inputs); return 2; }
                snprintf(opt.replacement, sizeof(opt.replacement), "%s", v);
            } else if (!strcmp(a, "--eol")) {
                int e = sed_eol_from_name(v);
                if (e < 0) { fprintf(stderr, "sedpretty: --eol must be keep, lf or crlf\n"); free(inputs); return 2; }
                opt.eol = e;
            } else if (!strcmp(a, "--theme")) theme_arg = v;
            else if (!strcmp(a, "--render")) render_out = v;
            else if (!strcmp(a, "--width")) {
                if (parse_size_arg(v, 940, 8192, &width) != 0) {
                    fprintf(stderr, "sedpretty: --width must be 940..8192\n"); free(inputs); return 2;
                }
            } else if (!strcmp(a, "--height")) {
                if (parse_size_arg(v, 620, 8192, &height) != 0) {
                    fprintf(stderr, "sedpretty: --height must be 620..8192\n"); free(inputs); return 2;
                }
            }
            continue;
        }
        if (!strncmp(a, "--mode=", 7)) {
            if (!strcmp(a + 7, "replace")) opt.mode = SED_MODE_REPLACE;
            else if (!strcmp(a + 7, "rename")) opt.mode = SED_MODE_RENAME;
            else { fprintf(stderr, "sedpretty: --mode must be replace or rename\n"); free(inputs); return 2; }
            continue;
        }
        if (!strncmp(a, "--find=", 7)) {
            if (strlen(a + 7) >= SED_MAX_PATTERN) { fprintf(stderr, "sedpretty: --find is too long\n"); free(inputs); return 2; }
            snprintf(opt.pattern, sizeof(opt.pattern), "%s", a + 7);
            continue;
        }
        if (!strncmp(a, "--replace=", 10)) {
            if (strlen(a + 10) >= SED_MAX_REPLACEMENT) { fprintf(stderr, "sedpretty: --replace is too long\n"); free(inputs); return 2; }
            snprintf(opt.replacement, sizeof(opt.replacement), "%s", a + 10);
            continue;
        }
        if (!strncmp(a, "--eol=", 6)) {
            int e = sed_eol_from_name(a + 6);
            if (e < 0) { fprintf(stderr, "sedpretty: --eol must be keep, lf or crlf\n"); free(inputs); return 2; }
            opt.eol = e;
            continue;
        }
        if (!strncmp(a, "--theme=", 8)) { theme_arg = a + 8; continue; }
        if (!strncmp(a, "--render=", 9)) { render_out = a + 9; continue; }
        if (!strncmp(a, "--width=", 8)) {
            if (parse_size_arg(a + 8, 940, 8192, &width) != 0) {
                fprintf(stderr, "sedpretty: --width must be 940..8192\n"); free(inputs); return 2;
            }
            continue;
        }
        if (!strncmp(a, "--height=", 9)) {
            if (parse_size_arg(a + 9, 620, 8192, &height) != 0) {
                fprintf(stderr, "sedpretty: --height must be 620..8192\n"); free(inputs); return 2;
            }
            continue;
        }
        if (!strcmp(a, "--")) {
            for (i++; i < argc; i++) {
                const char **ni = (const char **)realloc(inputs, sizeof(char *) * (size_t)(ninputs + 1));
                if (!ni) { fprintf(stderr, "sedpretty: out of memory\n"); free(inputs); return 1; }
                inputs = ni;
                inputs[ninputs++] = argv[i];
            }
            break;
        }
        if (a[0] == '-' && a[1]) {
            fprintf(stderr, "sedpretty: unknown option %s (try --help)\n", a);
            free(inputs);
            return 2;
        }
        const char **ni = (const char **)realloc(inputs, sizeof(char *) * (size_t)(ninputs + 1));
        if (!ni) { fprintf(stderr, "sedpretty: out of memory\n"); free(inputs); return 1; }
        inputs = ni;
        inputs[ninputs++] = a;
    }
    if (strcmp(theme_arg, "light") != 0 && strcmp(theme_arg, "dark") != 0) {
        fprintf(stderr, "sedpretty: --theme must be light or dark\n");
        free(inputs);
        return 2;
    }

    SedApp *s = (SedApp *)calloc(1, sizeof(SedApp));
    if (!s) { fprintf(stderr, "sedpretty: out of memory\n"); free(inputs); return 1; }
    s->opt = opt;
    s->find_cursor = strlen(s->opt.pattern);
    s->repl_cursor = strlen(s->opt.replacement);
    s->sel = -1;
    s->dark = !strcmp(theme_arg, "dark");
    s->drag_mode = SED_DRAG_NONE;
    for (int i = 0; i < ninputs; i++) {
        int added = 0;
        char err[300] = "";
        if (add_input_path(s, inputs[i], &added, err, sizeof(err)) != 0) {
            fprintf(stderr, "sedpretty: %s\n", err[0] ? err : "cannot add input");
            app_free(s); free(s); free(inputs);
            return 1;
        }
    }
    free(inputs);
    inputs = NULL;
    if (s->nfiles > 0) s->sel = 0;

    if (font_init(NULL) != 0) {
        fprintf(stderr, "sedpretty: could not load fonts\n");
        app_free(s); free(s);
        return 1;
    }
    PuiSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.name = "sedpretty";
    spec.brand_glyph = "sd";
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
        fprintf(stderr, "sedpretty: could not initialize UI\n");
        app_free(s); free(s);
        font_shutdown();
        return 1;
    }
    pui_add_button(&ui, SED_BTN_OPEN, "Open", "Ctrl+O", PUI_BTN_NORMAL);
    pui_add_button(&ui, SED_BTN_UNDO, "Undo", "Ctrl+Z", PUI_BTN_NORMAL);
    pui_add_button(&ui, SED_BTN_APPLY, "Apply", "Ctrl+Enter", PUI_BTN_PRIMARY);
    refresh_all(s, &ui);
    if (s->pattern_err[0]) sed_status(&ui, 4.0, "Pattern error: %.120s", s->pattern_err);
    else if (s->nfiles > 0)
        sed_status(&ui, 3.0, "%d input file%s \xC2\xB7 %s mode", s->nfiles, s->nfiles == 1 ? "" : "s",
                   s->opt.mode == SED_MODE_RENAME ? "rename" : "replace");
    else
        sed_status(&ui, 3.0, "No files \xE2\x80\x94 Open files (Ctrl+O) or add a folder");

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
