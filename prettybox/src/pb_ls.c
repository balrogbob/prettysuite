/* SPDX-License-Identifier: Apache-2.0 */
/* pb_ls.c - ls and touch. Names come one per line, as GNU ls writes them to a pipe. */
#define _GNU_SOURCE
#include "pb.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

typedef struct { char *name; struct stat st; } LsItem;
static struct { int all, almost, dir, classify, slash, human, lng, rev, recurse, by; } ls;

static int ls_cmp(const void *pa, const void *pb)
{
    const LsItem *a = (const LsItem *)pa, *b = (const LsItem *)pb; int c = 0;
    if (ls.by == 't') c = (b->st.st_mtime > a->st.st_mtime) - (b->st.st_mtime < a->st.st_mtime);
    else if (ls.by == 'S') c = (b->st.st_size > a->st.st_size) - (b->st.st_size < a->st.st_size);
    if (!c) c = strcmp(a->name, b->name);
    return ls.rev ? -c : c;
}
static void ls_size(long long n, char *out, size_t cap)
{
    const char *u = "BKMGTP"; double v = (double)n; int k = 0;
    if (!ls.human || n < 1024) { snprintf(out, cap, "%lld", n); return; }
    while (v >= 1024 && k < 5) { v /= 1024; k++; }
    if (v < 10) { long t = (long)(v * 10); if ((double)t < v * 10) t++; snprintf(out, cap, "%ld.%ld%c", t / 10, t % 10, u[k]); }
    else { long t = (long)v; if ((double)t < v) t++; snprintf(out, cap, "%ld%c", t, u[k]); }
}
static void ls_print(LsItem *v, int n)
{
    int w = 1; char sz[32];
    for (int i = 0; i < n; i++) { ls_size((long long)v[i].st.st_size, sz, sizeof(sz)); if ((int)strlen(sz) > w) w = (int)strlen(sz); }
    for (int i = 0; i < n; i++) {
        mode_t m = v[i].st.st_mode;
        if (ls.lng) {
            char md[11] = "----------", tm[32]; time_t t = v[i].st.st_mtime, now = time(NULL); struct tm *l = localtime(&t);
            md[0] = S_ISDIR(m) ? 'd' : S_ISLNK(m) ? 'l' : S_ISCHR(m) ? 'c' : '-';
            for (int k = 0; k < 9; k++) if (m & (1u << (8 - k))) md[k + 1] = "rwx"[k % 3];
            strftime(tm, sizeof(tm), t > now || now - t > 15778476 ? "%b %e  %Y" : "%b %e %H:%M", l);
            ls_size((long long)v[i].st.st_size, sz, sizeof(sz));
            printf("%s %d %u %u %*s %s ", md, (int)v[i].st.st_nlink, (unsigned)v[i].st.st_uid, (unsigned)v[i].st.st_gid, w, sz, tm);
        }
        printf("%s%s\n", v[i].name, S_ISDIR(m) && (ls.classify || ls.slash) ? "/" : ls.classify && S_ISLNK(m) ? "@" : ls.classify && (m & 0111) ? "*" : "");
    }
}
static int ls_add(LsItem **v, int *n, int *cap, const char *dir, const char *name)
{
    char *path = (char *)pb_xmalloc((dir ? strlen(dir) : 0) + strlen(name) + 2); int rc;
    if (*n == *cap) { *cap = *cap ? *cap * 2 : 32; *v = (LsItem *)pb_xrealloc(*v, sizeof(LsItem) * (size_t)*cap); }
    if (dir) sprintf(path, "%s%s%s", dir, dir[0] && dir[strlen(dir) - 1] == '/' ? "" : "/", name); else strcpy(path, name);
    memset(&(*v)[*n], 0, sizeof(LsItem));
    rc = dir || ls.lng ? lstat(path, &(*v)[*n].st) : stat(path, &(*v)[*n].st);
    if (rc != 0) rc = lstat(path, &(*v)[*n].st);
    if (rc != 0 && !dir) pb_err("cannot access '%s': %s", name, strerror(errno));
    if (rc == 0 || dir) (*v)[(*n)++].name = pb_xstrdup(name);
    free(path); return rc == 0 || dir ? 0 : 2;
}
static int ls_dir(const char *path, int title)
{
    static int shown = 0; LsItem *v = NULL; int n = 0, cap = 0, rc = 0; struct dirent *de; DIR *d = opendir(path);
    if (!d) { pb_err("cannot open directory '%s': %s", path, strerror(errno)); return 2; }
    while ((de = readdir(d))) {
        const char *s = de->d_name; int dots = !strcmp(s, ".") || !strcmp(s, "..");
        if (s[0] == '.' && !ls.all && (!ls.almost || dots)) continue;
        ls_add(&v, &n, &cap, path, s);
    }
    closedir(d);
    if (n) qsort(v, (size_t)n, sizeof(*v), ls_cmp);
    if (title) printf("%s%s:\n", shown ? "\n" : "", path);
    shown = 1; ls_print(v, n);
    if (ls.recurse) for (int i = 0; i < n; i++) if (S_ISDIR(v[i].st.st_mode) && strcmp(v[i].name, ".") && strcmp(v[i].name, "..")) {
        char *sub = (char *)pb_xmalloc(strlen(path) + strlen(v[i].name) + 2); int r;
        sprintf(sub, "%s%s%s", path, path[strlen(path) - 1] == '/' ? "" : "/", v[i].name); r = ls_dir(sub, 1); if (r) rc = r; free(sub);
    }
    for (int i = 0; i < n; i++) free(v[i].name);
    free(v); return rc;
}
int pb_ls(int argc, char **argv, const char *name)
{
    LsItem *f = NULL, *d = NULL; int nf = 0, cf = 0, nd = 0, cd = 0, rc = 0, i, ends = 0, named = 0; (void)name;
    memset(&ls, 0, sizeof(ls));
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (ends || a[0] != '-' || !a[1]) { named++; continue; }
        if (!strcmp(a, "--")) { ends = 1; continue; }
        if (!strcmp(a, "--all")) { ls.all = 1; continue; }
        if (!strncmp(a, "--color", 7)) continue;
        for (a++; *a; a++) switch (*a) {
            case '1': case 'C': case 'n': break;
            case 'a': ls.all = 1; break;
            case 'A': ls.almost = 1; break;
            case 'd': ls.dir = 1; break;
            case 'F': ls.classify = 1; break;
            case 'p': ls.slash = 1; break;
            case 'h': ls.human = 1; break;
            case 'l': ls.lng = 1; break;
            case 'r': ls.rev = 1; break;
            case 'R': ls.recurse = 1; break;
            case 't': case 'S': ls.by = *a; break;
            default: pb_err("invalid option -- '%c'", *a); return 2;
        }
    }
    if (!named) { if (ls.dir) { ls_add(&f, &nf, &cf, NULL, "."); ls_print(f, nf); return pb_out_error(); } return ls_dir(".", ls.recurse) || pb_out_error(); }
    for (i = 1, ends = 0; i < argc; i++) {
        struct stat st; int r;
        if (!ends && argv[i][0] == '-' && argv[i][1]) { if (!strcmp(argv[i], "--")) ends = 1; continue; }
        if (!ls.dir && stat(argv[i], &st) == 0 && S_ISDIR(st.st_mode)) r = ls_add(&d, &nd, &cd, NULL, argv[i]); else r = ls_add(&f, &nf, &cf, NULL, argv[i]);
        if (r) rc = r;
    }
    if (nf) { qsort(f, (size_t)nf, sizeof(*f), ls_cmp); ls_print(f, nf); }
    if (nd) qsort(d, (size_t)nd, sizeof(*d), ls_cmp);
    for (i = 0; i < nd; i++) { int r; if (i == 0 && nf) putchar('\n'); r = ls_dir(d[i].name, named > 1 || ls.recurse); if (r) rc = r; }
    return rc ? rc : pb_out_error();
}

int pb_touch(int argc, char **argv, const char *name)
{
    int noc = 0, am = 0, ends = 0, rc = 0, files = 0; struct stat ref; const char *reff = NULL; (void)name;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i]; struct stat st; struct utimbuf ut;
        if (!ends && a[0] == '-' && a[1]) {
            if (!strcmp(a, "--")) { ends = 1; continue; }
            for (a++; *a; a++) {
                if (*a == 'c') noc = 1; else if (*a == 'a') am |= 1; else if (*a == 'm') am |= 2;
                else if (*a == 'r') { reff = a[1] ? a + 1 : i + 1 < argc ? argv[++i] : NULL; if (!reff || stat(reff, &ref) != 0) { pb_err("failed to get attributes of '%s'", reff ? reff : ""); return 1; } break; }
                else { pb_err("invalid option -- '%c'", *a); return 1; }
            }
            continue;
        }
        files++;
        if (stat(a, &st) != 0) {
            int fd; if (noc && errno == ENOENT) continue;
            fd = open(a, O_WRONLY | O_CREAT, 0666);
            if (fd < 0) { pb_err("cannot touch '%s': %s", a, strerror(errno)); rc = 1; continue; }
            close(fd); if (!reff || stat(a, &st) != 0) continue;
        }
        ut.actime = reff ? ref.st_atime : time(NULL); ut.modtime = reff ? ref.st_mtime : ut.actime;
        if (am == 1) ut.modtime = st.st_mtime;
        if (am == 2) ut.actime = st.st_atime;
        if (utime(a, &ut) != 0) { pb_err("cannot touch '%s': %s", a, strerror(errno)); rc = 1; }
    }
    if (!files) { pb_err("missing file operand"); return 1; }
    return rc;
}
