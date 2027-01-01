/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* hub.c - prettyhub catalog, roots/binary lookup, command formatting and
 * detached application launch. */
#define _GNU_SOURCE
#include "hub.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern char **environ;

static const HubApp APPS[] = {
    { "mdpretty", "mdpretty", "md", "Documents",
      "Markdown viewer with themes, TOC, images and syntax-highlighted code.", 1 },
    { "editpretty", "editpretty", "ed", "Code",
      "Small code editor with syntax highlighting, undo, AndoC compile and Markdown preview.", 1 },
    { "shrinkpretty", "shrinkpretty", "sh", "Archives",
      "Browse, extract and create ZIP/TAR/GZ archives with preview.", 1 },
    { "paintpretty", "paintpretty", "pa", "Graphics",
      "Paint program with tools, undo, PNG/GIF export and animated GIF support.", 1 },
    { "filepretty", "filepretty", "fi", "Files",
      "Two-pane file manager: browse, preview, copy, move, rename and delete.", 0 },
    { "diffpretty", "diffpretty", "di", "Diffs",
      "Side-by-side or unified file diff and folder comparison with merge.", 0 },
    { "hexpretty", "hexpretty", "hx", "Hex",
      "Hex editor/viewer with editing, search, annotations and patching.", 1 },
    { "searchpretty", "searchpretty", "se", "Search",
      "Text, glob and regex search with size/date filters and preview.", 0 },
    { "dupretty", "dupretty", "du", "Disk",
      "Disk-usage treemap, sunburst, largest files and safe delete.", 0 },
    { "tablepretty", "tablepretty", "tb", "Tables",
      "CSV/TSV tables plus editable spreadsheet workbook with formulas and .xlsx import/export.", 1 },
    { "checksumpretty", "checksumpretty", "ck", "Checksums",
      "MD5/SHA hashing for files and folders with manifest verify/write.", 1 },
    { "logpretty", "logpretty", "lg", "Logs",
      "Live log tail/filter with severity colors, follow and Inspector.", 1 },
    { "toppretty", "toppretty", "tp", "Processes",
      "Process/system overview with CPU/memory sorting, tree and signals.", 0 },
    { "sedpretty", "sedpretty", "sd", "Find/Replace",
      "Dry-run find/replace and bulk rename with preview, apply and undo.", 1 },
    { "jsonpretty", "jsonpretty", "jp", "JSON",
      "JSON viewer, formatter, path query and structural diff.", 1 },
    { "datepretty", "datepretty", "dt", "Dates",
      "Calendar, date expression calculator and stopwatch.", 0 },
    { "bcpretty", "bcpretty", "bc", "Calculators",
      "Expression calculator with units conversion, variables and history.", 0 },
    { "netpretty", "netpretty", "np", "Network",
      "Socket table viewer and plain-HTTP header/response inspector.", 0 },
    { "docpretty", "docpretty", "dp", "Documents",
      "Split Markdown document editor, rendered preview and HTML export.", 1 },
    { "slidepretty", "slidepretty", "sp", "Presentations",
      "Markdown-slide editor, 16:9 presenter and HTML deck export.", 1 }
};

int hub_app_count(void)
{
    return (int)(sizeof(APPS) / sizeof(APPS[0]));
}

const HubApp *hub_app_at(int i)
{
    if (i < 0 || i >= hub_app_count()) return NULL;
    return &APPS[i];
}

static int ci_equal(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

int hub_find_app(const char *name)
{
    if (!name) return -1;
    for (int i = 0; i < hub_app_count(); i++)
        if (ci_equal(APPS[i].id, name) || ci_equal(APPS[i].name, name)) return i;
    return -1;
}

static int ci_contains(const char *hay, const char *needle)
{
    if (!hay || !needle) return 0;
    size_t nl = strlen(needle);
    if (nl == 0) return 1;
    size_t hl = strlen(hay);
    if (nl > hl) return 0;
    for (size_t i = 0; i + nl <= hl; i++) {
        size_t j = 0;
        while (j < nl && tolower((unsigned char)hay[i + j]) == tolower((unsigned char)needle[j])) j++;
        if (j == nl) return 1;
    }
    return 0;
}

int hub_app_matches(const HubApp *app, const char *filter)
{
    if (!app) return 0;
    if (!filter || !filter[0]) return 1;
    return ci_contains(app->id, filter) || ci_contains(app->name, filter) ||
           ci_contains(app->category, filter) || ci_contains(app->purpose, filter);
}

static int is_regular(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int exists_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void try_binary(const char *suite_root, const char *id, const char *rel, char *found,
                       size_t cap, int *ok)
{
    char path[1400];
    snprintf(path, sizeof(path), "%s/%s", suite_root, rel);
    (void)id;
    if (is_regular(path)) {
        snprintf(found, cap, "%s", path);
        *ok = 1;
    }
}

int hub_binary_path(const char *suite_root, const HubApp *app, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!suite_root || !app) return 0;
    char root[1024];
    snprintf(root, sizeof(root), "%s", suite_root);
    size_t rl = strlen(root);
    while (rl > 1 && (root[rl - 1] == '/' || root[rl - 1] == '\\')) root[--rl] = '\0';
    char found[1400] = "";
    int ok = 0;
    char rel[256];
#if defined(__ANDOC_WINDOWS__)
    snprintf(rel, sizeof(rel), "%s/%s.exe", app->id, app->id);
    try_binary(root, app->id, rel, found, sizeof(found), &ok);
    if (!ok) {
        snprintf(rel, sizeof(rel), "%s.exe", app->id);
        try_binary(root, app->id, rel, found, sizeof(found), &ok);
    }
    if (!ok) {
        snprintf(rel, sizeof(rel), "%s/%s", app->id, app->id);
        try_binary(root, app->id, rel, found, sizeof(found), &ok);
    }
    if (!ok) {
        snprintf(rel, sizeof(rel), "%s", app->id);
        try_binary(root, app->id, rel, found, sizeof(found), &ok);
    }
    if (!ok) snprintf(found, sizeof(found), "%s/%s/%s.exe", suite_root, app->id, app->id);
#else
    snprintf(rel, sizeof(rel), "%s/%s", app->id, app->id);
    try_binary(root, app->id, rel, found, sizeof(found), &ok);
    if (!ok) {
        snprintf(rel, sizeof(rel), "%s", app->id);
        try_binary(root, app->id, rel, found, sizeof(found), &ok);
    }
    if (!ok) snprintf(found, sizeof(found), "%s/%s/%s", suite_root, app->id, app->id);
#endif
    snprintf(out, cap, "%s", found);
    return ok;
}

int hub_count_binaries(const char *suite_root)
{
    if (!suite_root) return 0;
    int n = 0;
    char buf[1400];
    for (int i = 0; i < hub_app_count(); i++)
        if (hub_binary_path(suite_root, &APPS[i], buf, sizeof(buf))) n++;
    return n;
}

static void dirname_copy(const char *path, char *out, size_t cap)
{
    char tmp[2048];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t n = strlen(tmp);
    while (n > 1 && (tmp[n - 1] == '/' || tmp[n - 1] == '\\')) tmp[--n] = '\0';
    char *slash = NULL;
    for (size_t i = 0; i < n; i++) if (tmp[i] == '/' || tmp[i] == '\\') slash = tmp + i;
    if (!slash) { snprintf(out, cap, "."); return; }
    if (slash == tmp) { char keep = tmp[0]; tmp[1] = '\0'; (void)keep; }
    else *slash = '\0';
    pc_path_slashes(tmp);
    pc_path_abs(tmp, out, cap);
}

static void parent_dir(const char *dir, char *out, size_t cap)
{
    char tmp[2048];
    snprintf(tmp, sizeof(tmp), "%s", dir);
    size_t n = strlen(tmp);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = '\0';
    if (!strcmp(tmp, "/")) { snprintf(out, cap, "/"); return; }
    char *slash = NULL;
    for (size_t i = 0; i < n; i++) if (tmp[i] == '/') slash = tmp + i;
    if (!slash) { snprintf(out, cap, "%s", tmp); return; }
    if (slash == tmp) tmp[1] = '\0';
    else *slash = '\0';
    snprintf(out, cap, "%s", tmp);
}

void hub_default_suite_root(const char *explicit_root, const char *argv0, char *out, size_t cap,
                            int *found_count)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (found_count) *found_count = 0;
    if (explicit_root && explicit_root[0]) {
        char tmp[2048];
        if (pc_path_abs(explicit_root, tmp, sizeof(tmp)) != 0) snprintf(tmp, sizeof(tmp), "%s", explicit_root);
        pc_path_slashes(tmp);
        size_t n = strlen(tmp);
        while (n > 1 && tmp[n - 1] == '/') tmp[--n] = '\0';
        snprintf(out, cap, "%s", tmp);
        if (found_count) *found_count = hub_count_binaries(out);
        return;
    }
    char cwd[2048] = "", exe[2048] = "", exedir[2048] = "", exparent[2048] = "", cwdparent[2048] = "";
    if (!getcwd(cwd, sizeof(cwd))) snprintf(cwd, sizeof(cwd), ".");
    pc_path_slashes(cwd);
    if (argv0 && argv0[0]) {
        if (strchr(argv0, '/') || strchr(argv0, '\\')) {
            if (pc_path_abs(argv0, exe, sizeof(exe)) != 0) snprintf(exe, sizeof(exe), "%s", argv0);
        } else {
            pc_path_join(exe, sizeof(exe), cwd, argv0);
        }
        pc_path_slashes(exe);
        dirname_copy(exe, exedir, sizeof(exedir));
    }
    if (exedir[0]) parent_dir(exedir, exparent, sizeof(exparent));
    parent_dir(cwd, cwdparent, sizeof(cwdparent));
    const char *cand[5] = { cwd, exedir, exparent, cwdparent, NULL };
    char best[2048] = "";
    int best_score = -1;
    for (int i = 0; cand[i]; i++) {
        if (!cand[i][0] || !exists_dir(cand[i])) continue;
        int dup = 0;
        for (int j = 0; j < i; j++) if (cand[j] && !strcmp(cand[j], cand[i])) dup = 1;
        if (dup) continue;
        int score = hub_count_binaries(cand[i]);
        if (score > best_score) {
            best_score = score;
            snprintf(best, sizeof(best), "%s", cand[i]);
        }
    }
    if (!best[0]) snprintf(best, sizeof(best), "%s", cwd[0] ? cwd : ".");
    snprintf(out, cap, "%s", best);
    if (found_count) *found_count = best_score > 0 ? best_score : 0;
}

static void append_quoted(char *out, size_t cap, size_t *pos, const char *s)
{
    if (!out || cap == 0 || !pos || !s) return;
    int need = 0;
    for (const char *p = s; *p; p++) {
        if (isspace((unsigned char)*p) || strchr("\"'\\$`&|;<>()*?[]{}!", *p)) { need = 1; break; }
    }
    if (!need) {
        size_t n = strlen(s);
        if (*pos + n + 1 < cap) {
            memcpy(out + *pos, s, n);
            *pos += n;
            out[*pos] = '\0';
        }
        return;
    }
    if (*pos + 2 < cap) out[(*pos)++] = '"';
    for (const char *p = s; *p && *pos + 3 < cap; p++) {
        if (*p == '"' || *p == '\\') out[(*pos)++] = '\\';
        out[(*pos)++] = *p;
    }
    if (*pos + 2 < cap) out[(*pos)++] = '"';
    out[*pos] = '\0';
}

void hub_expected_command(const char *binary, const char *file, int accepts_file, char *out,
                          size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    size_t pos = 0;
    append_quoted(out, cap, &pos, binary ? binary : "");
    if (accepts_file && file && file[0]) {
        if (pos + 2 < cap) { out[pos++] = ' '; out[pos] = '\0'; }
        append_quoted(out, cap, &pos, file);
    }
}

int hub_launch(const char *binary, const char *file, int accepts_file, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!binary || !binary[0]) {
        if (err && errcap) snprintf(err, errcap, "no binary path");
        return -1;
    }
    char *argv[4];
    int argc = 0;
    argv[argc++] = (char *)binary;
    if (accepts_file && file && file[0]) argv[argc++] = (char *)file;
    argv[argc] = NULL;
#if !defined(__ANDOC_WINDOWS__)
    static int chld_set = 0;
    if (!chld_set) { signal(SIGCHLD, SIG_IGN); chld_set = 1; }
#endif
    /* Detach the child's stdio so it never holds the hub's console/pipe
     * handles open (on Windows a GUI app launched from a script would
     * otherwise keep a redirected stdout pipe alive). */
    posix_spawn_file_actions_t fa;
    int use_fa = 0;
    int fa_init = posix_spawn_file_actions_init(&fa);
    if (fa_init == 0) {
        if (posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0) == 0 &&
            posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0) == 0 &&
            posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0) == 0) {
            use_fa = 1;
        } else {
            posix_spawn_file_actions_destroy(&fa);
            fa_init = -1;
        }
    }
    pid_t pid = 0;
    int rc = posix_spawn(&pid, binary, use_fa ? &fa : NULL, NULL, argv, environ);
    if (fa_init == 0) posix_spawn_file_actions_destroy(&fa);
    if (rc != 0) {
        if (err && errcap) snprintf(err, errcap, "could not start process (error %d)", rc);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Persistent GUI settings and recent files                           */
/* ------------------------------------------------------------------ */

void hub_settings_init(HubSettings *s)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    snprintf(s->theme, sizeof(s->theme), "light");
}

static char *hub_trim(char *s)
{
    if (!s) return s;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = '\0';
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

int hub_config_default_path(char *out, size_t cap)
{
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    const char *d = getenv("PRETTYHUB_CONFIG_DIR");
    if (d && d[0]) {
        snprintf(out, cap, "%s/settings.conf", d);
        pc_path_slashes(out);
        return 0;
    }
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) {
        snprintf(out, cap, "%s/prettyhub/settings.conf", xdg);
        pc_path_slashes(out);
        return 0;
    }
    const char *home = getenv("HOME");
    if (!home || !home[0]) home = getenv("USERPROFILE");
    if (home && home[0]) {
        snprintf(out, cap, "%s/.config/prettyhub/settings.conf", home);
        pc_path_slashes(out);
        return 0;
    }
    return -1;
}

int hub_settings_load(const char *path, HubSettings *s)
{
    if (!path || !path[0] || !s) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    HubSettings tmp;
    hub_settings_init(&tmp);
    char line[4096];
    while (fgets(line, sizeof(line), f)) {
        char *t = hub_trim(line);
        if (!t[0] || t[0] == '#') continue;
        char *eq = strchr(t, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = hub_trim(t);
        char *val = hub_trim(eq + 1);
        if (!strcmp(key, "theme")) {
            if (!strcmp(val, "dark") || !strcmp(val, "light")) snprintf(tmp.theme, sizeof(tmp.theme), "%s", val);
        } else if (!strcmp(key, "select")) {
            if (val[0] && hub_find_app(val) >= 0) snprintf(tmp.select_id, sizeof(tmp.select_id), "%s", val);
        } else if (!strcmp(key, "recent")) {
            if (!val[0] || strlen(val) >= HUB_SETTINGS_PATH_MAX) continue;
            int dup = 0;
            for (int i = 0; i < tmp.nrecents; i++) if (!strcmp(tmp.recents[i], val)) { dup = 1; break; }
            if (dup || tmp.nrecents >= HUB_SETTINGS_RECENT_MAX) continue;
            snprintf(tmp.recents[tmp.nrecents], HUB_SETTINGS_PATH_MAX, "%s", val);
            tmp.nrecents++;
        }
    }
    fclose(f);
    *s = tmp;
    return 1;
}

int hub_settings_save(const char *path, const HubSettings *s, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!path || !path[0] || !s) {
        if (err && errcap) snprintf(err, errcap, "settings path is empty");
        return -1;
    }
    char dir[HUB_SETTINGS_PATH_MAX];
    snprintf(dir, sizeof(dir), "%s", path);
    pc_path_slashes(dir);
    char *slash = strrchr(dir, '/');
    if (slash) {
        if (slash == dir) dir[1] = '\0';
        else *slash = '\0';
        if (dir[0] && strcmp(dir, ".") && pc_mkdir_p(dir) != 0) {
            if (err && errcap) snprintf(err, errcap, "cannot create config directory %s", dir);
            return -1;
        }
    }
    PcBuf b;
    memset(&b, 0, sizeof(b));
    pc_buf_init(&b);
    pc_buf_append(&b, "prettyhub-config 1\n", strlen("prettyhub-config 1\n"));
    pc_buf_appendf(&b, "theme=%s\n", (s->theme[0] == 'd') ? "dark" : "light");
    if (s->select_id[0] && hub_find_app(s->select_id) >= 0) pc_buf_appendf(&b, "select=%s\n", s->select_id);
    for (int i = 0; i < s->nrecents && i < HUB_SETTINGS_RECENT_MAX; i++) {
        if (s->recents[i][0]) pc_buf_appendf(&b, "recent=%s\n", s->recents[i]);
    }
    int rc = pc_write_file_atomic(path, b.s ? b.s : "", b.len, err, errcap);
    pc_buf_free(&b);
    return rc == 0 ? 0 : -1;
}