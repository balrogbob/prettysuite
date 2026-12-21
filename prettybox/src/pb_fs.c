/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_fs.c - chmod, chown, mkdir, rm, cp, mv, ln and the shared mode parser. */
#define _GNU_SOURCE
#include "pb.h"
#include "pc.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <utime.h>

/* ------------------------------------------------------------------ */
/* mode parser                                                         */
/* ------------------------------------------------------------------ */

int pb_parse_mode(const char *spec, mode_t current, int is_dir, mode_t *out)
{
    if (!spec || !spec[0] || !out) return -1;
    int octal = 1;
    for (const char *p = spec; *p; p++)
        if (*p < '0' || *p > '7') { octal = 0; break; }
    if (octal) {
        errno = 0;
        char *end = NULL;
        unsigned long v = strtoul(spec, &end, 8);
        if (errno || end == spec || *end || v > 07777u) return -1;
        *out = (mode_t)v;
        return 0;
    }
    mode_t mode = current & 07777;
    mode_t um = umask(0);
    umask(um);
    const char *p = spec;
    while (*p) {
        int wu = 0, wg = 0, wo = 0, anywho = 0;
        while (*p == 'u' || *p == 'g' || *p == 'o' || *p == 'a') {
            anywho = 1;
            if (*p == 'u') wu = 1;
            else if (*p == 'g') wg = 1;
            else if (*p == 'o') wo = 1;
            else { wu = wg = wo = 1; }
            p++;
        }
        if (!anywho) { wu = wg = wo = 1; }
        if (*p != '+' && *p != '-' && *p != '=') return -1;
        while (*p == '+' || *p == '-' || *p == '=') {
            char op = *p++;
            unsigned rwx[3] = { 0, 0, 0 };
            int special_set = 0; /* bitmask: 04000 setuid, 02000 setgid, 01000 sticky */
            int special_clear = 0;
            int any = 0;
            int any_x = is_dir || ((mode & 0111) != 0);
            while (*p && *p != ',' && *p != '+' && *p != '-' && *p != '=') {
                char c = *p++;
                any = 1;
                switch (c) {
                case 'r':
                    if (wu) rwx[0] |= 4;
                    if (wg) rwx[1] |= 4;
                    if (wo) rwx[2] |= 4;
                    break;
                case 'w':
                    if (wu) rwx[0] |= 2;
                    if (wg) rwx[1] |= 2;
                    if (wo) rwx[2] |= 2;
                    break;
                case 'x':
                    if (wu) rwx[0] |= 1;
                    if (wg) rwx[1] |= 1;
                    if (wo) rwx[2] |= 1;
                    break;
                case 'X':
                    if (any_x) { if (wu) rwx[0] |= 1; if (wg) rwx[1] |= 1; if (wo) rwx[2] |= 1; }
                    break;
                case 's':
                    if (wu) { special_set |= 04000; special_clear |= 04000; }
                    if (wg) { special_set |= 02000; special_clear |= 02000; }
                    break;
                case 't':
                    special_set |= 01000; special_clear |= 01000;
                    break;
                case 'u': case 'g': case 'o': {
                    int src = c == 'u' ? 0 : (c == 'g' ? 1 : 2);
                    unsigned bits = (unsigned)((mode >> (6 - src * 3)) & 7);
                    if (wu) rwx[0] |= bits;
                    if (wg) rwx[1] |= bits;
                    if (wo) rwx[2] |= bits;
                    break;
                }
                default:
                    return -1;
                }
            }
            if (!any) {
                /* empty permission list is allowed for = and -/+ (e.g. u=) */
            }
            mode_t cmask = 0;
            if (wu) cmask |= (mode_t)rwx[0] << 6;
            if (wg) cmask |= (mode_t)rwx[1] << 3;
            if (wo) cmask |= (mode_t)rwx[2];
            if (op == '+') {
                mode |= cmask | (mode_t)special_set;
            } else if (op == '-') {
                mode &= ~(cmask | (mode_t)special_clear);
            } else {
                mode_t clear = 0;
                if (wu) clear |= 0700 | 04000;
                if (wg) clear |= 0070 | 02000;
                if (wo) clear |= 0007 | 01000;
                mode_t add = cmask | (mode_t)special_set;
                if (!anywho) add &= ~um;
                mode &= ~clear;
                mode |= add;
            }
            mode &= 07777;
            if (*p != '+' && *p != '-' && *p != '=') break;
        }
        if (*p == ',') {
            p++;
            if (!*p) return -1;
        } else if (*p) {
            return -1;
        }
    }
    *out = mode & 07777;
    return 0;
}

static char *fs_join(const char *a, const char *b)
{
    size_t al = strlen(a), bl = strlen(b);
    char *r = (char *)pb_xmalloc(al + bl + 2);
    memcpy(r, a, al);
    size_t at = al;
    if (al == 0 || a[al - 1] != '/') r[at++] = '/';
    memcpy(r + at, b, bl);
    r[at + bl] = '\0';
    return r;
}

static int chmod_apply(const char *path, const char *spec, int recursive, int quiet,
                       int verbose, int changed_only)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        if (!quiet) pb_err("cannot access '%s': %s", path, strerror(errno));
        return 1;
    }
    mode_t nm;
    if (pb_parse_mode(spec, st.st_mode, S_ISDIR(st.st_mode), &nm) != 0) return -1;
    int changed = ((st.st_mode & 07777) != nm);
    if (changed) {
        if (chmod(path, nm) != 0) {
            if (!quiet) pb_err("changing permissions of '%s': %s", path, strerror(errno));
            return 1;
        }
    }
    if ((verbose || (changed_only && changed))) {
        if (changed) printf("mode of '%s' changed to %04o\n", path, (unsigned)nm);
    }
    int rc = 0;
    if (recursive && S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (!d) {
            if (!quiet) pb_err("cannot read directory '%s': %s", path, strerror(errno));
            return 1;
        }
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char *child = fs_join(path, de->d_name);
            struct stat lst;
            if (lstat(child, &lst) == 0 && !S_ISLNK(lst.st_mode)) {
                int r = chmod_apply(child, spec, 1, quiet, verbose, changed_only);
                if (r != 0) rc = 1;
            }
            free(child);
        }
        closedir(d);
    }
    return rc;
}

int pb_chmod(int argc, char **argv, const char *name)
{
    (void)name;
    int recursive = 0, quiet = 0, verbose = 0, changed_only = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--recursive")) { recursive = 1; continue; }
        if (!strcmp(a, "--verbose")) { verbose = 1; continue; }
        if (!strcmp(a, "--silent") || !strcmp(a, "--quiet")) { quiet = 1; continue; }
        if (!strcmp(a, "--changes")) { changed_only = 1; continue; }
        int is_opt = 1;
        for (const char *p = a + 1; *p; p++)
            if (*p != 'R' && *p != 'v' && *p != 'f' && *p != 'c') { is_opt = 0; break; }
        if (!is_opt) break; /* symbolic mode like -w */
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'R') recursive = 1;
            else if (*p == 'v') verbose = 1;
            else if (*p == 'f') quiet = 1;
            else if (*p == 'c') changed_only = 1;
        }
    }
    if (i + 1 >= argc) { pb_err("missing operand"); return 1; }
    const char *spec = argv[i++];
    mode_t dummy;
    if (pb_parse_mode(spec, 0777, 1, &dummy) != 0) {
        pb_err("invalid mode: '%s'", spec);
        return 1;
    }
    int status = 0;
    for (; i < argc; i++) {
        int r = chmod_apply(argv[i], spec, recursive, quiet, verbose, changed_only);
        if (r != 0) status = 1;
    }
    return status || pb_out_error();
}

static int chown_apply(const char *path, uid_t uid, gid_t gid, int recursive, int quiet,
                       int verbose, int nofollow)
{
    struct stat st;
    int have = lstat(path, &st) == 0;
    if (!have) {
        if (!quiet) pb_err("cannot access '%s': %s", path, strerror(errno));
        return 1;
    }
    int rc = 0;
    if (S_ISDIR(st.st_mode)) {
        if (!nofollow) { if (stat(path, &st) != 0) { if (!quiet) pb_err("cannot access '%s': %s", path, strerror(errno)); return 1; } }
        if ((nofollow ? lchown(path, uid, gid) : chown(path, uid, gid)) != 0) {
            if (!quiet) pb_err("changing ownership of '%s': %s", path, strerror(errno));
            return 1;
        }
        if (verbose) printf("changed ownership of '%s'\n", path);
        if (recursive) {
            DIR *d = opendir(path);
            if (!d) { if (!quiet) pb_err("cannot read directory '%s': %s", path, strerror(errno)); return 1; }
            struct dirent *de;
            while ((de = readdir(d))) {
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                char *child = fs_join(path, de->d_name);
                if (chown_apply(child, uid, gid, 1, quiet, verbose, 1) != 0) rc = 1;
                free(child);
            }
            closedir(d);
        }
        return rc;
    }
    if ((nofollow ? lchown(path, uid, gid) : chown(path, uid, gid)) != 0) {
        if (!quiet) pb_err("changing ownership of '%s': %s", path, strerror(errno));
        return 1;
    }
    if (verbose) printf("changed ownership of '%s'\n", path);
    return 0;
}

static int parse_owner_id(const char *s, uid_t *uid)
{
    if (!s || !s[0]) return -1;
    char *end = NULL;
    errno = 0;
    unsigned long v = strtoul(s, &end, 10);
    if (!errno && end != s && *end == '\0') { *uid = (uid_t)v; return 0; }
    struct passwd *pw = getpwnam(s);
    if (!pw) return -1;
    *uid = pw->pw_uid;
    return 0;
}

static int parse_group_id(const char *s, gid_t *gid)
{
    if (!s || !s[0]) return -1;
    char *end = NULL;
    errno = 0;
    unsigned long v = strtoul(s, &end, 10);
    if (!errno && end != s && *end == '\0') { *gid = (gid_t)v; return 0; }
    struct group *gr = getgrnam(s);
    if (!gr) return -1;
    *gid = gr->gr_gid;
    return 0;
}

int pb_chown(int argc, char **argv, const char *name)
{
    (void)name;
    int recursive = 0, quiet = 0, verbose = 0, nofollow = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--recursive")) { recursive = 1; continue; }
        if (!strcmp(a, "--verbose")) { verbose = 1; continue; }
        if (!strcmp(a, "--silent") || !strcmp(a, "--quiet")) { quiet = 1; continue; }
        if (!strcmp(a, "--no-dereference") || !strcmp(a, "-h")) { nofollow = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'R': recursive = 1; break;
            case 'v': verbose = 1; break;
            case 'f': quiet = 1; break;
            case 'h': nofollow = 1; break;
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    if (i + 1 >= argc) { pb_err("missing operand"); return 1; }
    const char *spec = argv[i++];
    const char *colon = strchr(spec, ':');
    char *owner_s = NULL, *group_s = NULL;
    if (colon) {
        owner_s = pb_xstrndup(spec, (size_t)(colon - spec));
        group_s = pb_xstrdup(colon + 1);
    } else {
        owner_s = pb_xstrdup(spec);
    }
    uid_t uid = (uid_t)-1;
    gid_t gid = (gid_t)-1;
    int bad = 0;
    if (owner_s[0]) {
        if (parse_owner_id(owner_s, &uid) != 0) {
            pb_err("invalid user: '%s'", owner_s);
            bad = 1;
        }
    }
    if (group_s) {
        if (group_s[0]) {
            if (parse_group_id(group_s, &gid) != 0) {
                pb_err("invalid group: '%s'", group_s);
                bad = 1;
            }
        } else if (uid != (uid_t)-1) {
            struct passwd *pw = getpwuid(uid);
            if (pw) gid = pw->pw_gid;
        }
    }
    if (!owner_s[0] && !group_s) bad = 1;
    if (bad) {
        if (!colon && owner_s[0]) pb_err("invalid user: '%s'", owner_s);
        free(owner_s); free(group_s);
        return 1;
    }
    int status = 0;
    for (; i < argc; i++) {
        if (chown_apply(argv[i], uid, gid, recursive, quiet, verbose, nofollow) != 0) status = 1;
    }
    free(owner_s); free(group_s);
    return status || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* mkdir                                                               */
/* ------------------------------------------------------------------ */

static int mkdir_apply_mode(const char *path, const char *spec)
{
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    mode_t nm;
    if (pb_parse_mode(spec, st.st_mode, S_ISDIR(st.st_mode), &nm) != 0) {
        pb_err("invalid mode '%s'", spec);
        return -1;
    }
    if (chmod(path, nm) != 0) {
        pb_err("cannot set mode of '%s': %s", path, strerror(errno));
        return 1;
    }
    return 0;
}

static int mkdir_create_one(const char *path, int verbose, int parents, const char *mode_spec)
{
    struct stat st;
    if (stat(path, &st) == 0) {
        if (!S_ISDIR(st.st_mode)) {
            pb_err("cannot create directory '%s': File exists", path);
            return 1;
        }
        if (!parents) {
            pb_err("cannot create directory '%s': File exists", path);
            return 1;
        }
        return 0;
    }
    if (mkdir(path, 0777) != 0) {
        pb_err("cannot create directory '%s': %s", path, strerror(errno));
        return 1;
    }
    if (verbose) printf("created directory '%s'\n", path);
    if (mode_spec) {
        int r = mkdir_apply_mode(path, mode_spec);
        if (r != 0) return 1;
    }
    return 0;
}

static int mkdir_parents(const char *path, int verbose, int final_verbose, const char *mode_spec)
{
    size_t n = strlen(path);
    char *tmp = pb_xstrdup(path);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = '\0';
    int rc = 0;
    /* create each ancestor */
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (tmp[0]) {
            struct stat st;
            if (stat(tmp, &st) == 0) {
                if (!S_ISDIR(st.st_mode)) {
                    pb_err("cannot create directory '%s': Not a directory", tmp);
                    rc = 1;
                    break;
                }
            } else {
                if (mkdir(tmp, 0777) != 0 && errno != EEXIST) {
                    pb_err("cannot create directory '%s': %s", tmp, strerror(errno));
                    rc = 1;
                    break;
                }
                if (verbose) printf("created directory '%s'\n", tmp);
            }
        }
        *p = '/';
    }
    if (rc == 0) {
        if (final_verbose) rc = mkdir_create_one(path, verbose, 1, mode_spec);
        else rc = mkdir_create_one(path, verbose, 1, NULL);
    }
    free(tmp);
    return rc;
}

int pb_mkdir(int argc, char **argv, const char *name)
{
    (void)name;
    int parents = 0, verbose = 0;
    const char *mode_spec = NULL;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--parents")) { parents = 1; continue; }
        if (!strcmp(a, "--verbose")) { verbose = 1; continue; }
        if (!strncmp(a, "--mode=", 7)) { mode_spec = a + 7; continue; }
        if (!strcmp(a, "--mode")) {
            if (i + 1 >= argc) { pb_err("option '--mode' requires an argument"); return 1; }
            mode_spec = argv[++i]; continue;
        }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'p': parents = 1; break;
            case 'v': verbose = 1; break;
            case 'm': {
                const char *val;
                if (p[1]) { val = p + 1; p += strlen(p + 1); }
                else {
                    if (i + 1 >= argc) { pb_err("option '-m' requires an argument"); return 1; }
                    val = argv[++i];
                }
                mode_spec = val;
                break;
            }
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    if (i >= argc) { pb_err("missing operand"); return 1; }
    if (mode_spec) {
        mode_t dummy;
        if (pb_parse_mode(mode_spec, 0777, 1, &dummy) != 0) {
            pb_err("invalid mode '%s'", mode_spec);
            return 1;
        }
    }
    int status = 0;
    for (; i < argc; i++) {
        int r;
        if (parents) r = mkdir_parents(argv[i], verbose, 1, mode_spec);
        else r = mkdir_create_one(argv[i], verbose, 0, mode_spec);
        if (r != 0) status = 1;
    }
    return status || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* rm                                                                  */
/* ------------------------------------------------------------------ */

static int is_root_like(const char *path)
{
    if (!path || !path[0]) return 0;
    size_t n = strlen(path);
    while (n > 1 && path[n - 1] == '/') n--;
    if (n == 1 && path[0] == '/') return 1;
    if (n == 1 && path[0] == '.') return 1;
    if (n == 2 && path[0] == '.' && path[1] == '.') return 1;
    /* Windows-style drive root X:/ or X:\ */
    if (n >= 2 && isalpha((unsigned char)path[0]) && path[1] == ':') {
        size_t k = 2;
        while (k < n && (path[k] == '/' || path[k] == '\\')) k++;
        if (k == n) return 1;
    }
    return 0;
}

static int rm_remove(const char *path, int recursive, int dirs_ok, int force, int verbose,
                     int depth)
{
    if (depth > 128) {
        pb_err("cannot remove '%s': path too deep", path);
        return 1;
    }
    struct stat st;
    if (lstat(path, &st) != 0) {
        if (force && errno == ENOENT) return 0;
        pb_err("cannot remove '%s': %s", path, strerror(errno));
        return 1;
    }
    if (S_ISDIR(st.st_mode)) {
        if (!recursive) {
            if (!dirs_ok) {
                pb_err("cannot remove '%s': Is a directory", path);
                return 1;
            }
            if (rmdir(path) != 0) {
                pb_err("cannot remove '%s': %s", path, strerror(errno));
                return 1;
            }
            if (verbose) printf("removed directory '%s'\n", path);
            return 0;
        }
        DIR *d = opendir(path);
        if (!d) {
            pb_err("cannot remove '%s': %s", path, strerror(errno));
            return 1;
        }
        int rc = 0;
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char *child = fs_join(path, de->d_name);
            if (rm_remove(child, 1, dirs_ok, force, verbose, depth + 1) != 0) rc = 1;
            free(child);
        }
        closedir(d);
        if (rc != 0) return rc;
        if (rmdir(path) != 0) {
            if (!(force && errno == ENOENT)) {
                pb_err("cannot remove '%s': %s", path, strerror(errno));
                return 1;
            }
            return 0;
        }
        if (verbose) printf("removed directory '%s'\n", path);
        return 0;
    }
    if (unlink(path) != 0) {
        if (!(force && errno == ENOENT)) {
            pb_err("cannot remove '%s': %s", path, strerror(errno));
            return 1;
        }
        return 0;
    }
    if (verbose) printf("removed '%s'\n", path);
    return 0;
}

int pb_rm(int argc, char **argv, const char *name)
{
    (void)name;
    int force = 0, recursive = 0, dirs_ok = 0, verbose = 0, interactive = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--force")) { force = 1; continue; }
        if (!strcmp(a, "--recursive")) { recursive = 1; continue; }
        if (!strcmp(a, "--dir")) { dirs_ok = 1; continue; }
        if (!strcmp(a, "--verbose")) { verbose = 1; continue; }
        if (!strcmp(a, "--interactive")) { interactive = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'f': force = 1; break;
            case 'r': case 'R': recursive = 1; break;
            case 'd': dirs_ok = 1; break;
            case 'v': verbose = 1; break;
            case 'i': interactive = 1; break;
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    int nargs = argc - i;
    if (nargs == 0) {
        if (force) return 0;
        pb_err("missing operand");
        return 1;
    }
    int status = 0;
    for (; i < argc; i++) {
        const char *path = argv[i];
        if (is_root_like(path)) {
            pb_err("refusing to remove '%s' (use a more specific path)", path);
            status = 1;
            continue;
        }
        if (interactive && !force) {
            char *base = pb_base_name(path);
            fprintf(stderr, "%s: remove '%s'? ", pb_name, base);
            free(base);
            fflush(stderr);
            char ans[64];
            if (!fgets(ans, sizeof(ans), stdin) || (ans[0] != 'y' && ans[0] != 'Y')) continue;
        }
        if (rm_remove(path, recursive, dirs_ok, force, verbose, 0) != 0) status = 1;
    }
    return status || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* cp / mv helpers                                                     */
/* ------------------------------------------------------------------ */

typedef struct {
    int recursive, preserve, no_clobber, force, verbose, no_deref, follow_all, follow_cmd;
    int archive;
} CopyOpts;

static int copy_symlink(const char *src, const char *dst, int preserve, int verbose,
                        int force, int *err_errno)
{
    char target[4096];
    ssize_t n = readlink(src, target, sizeof(target) - 1);
    if (n < 0) { *err_errno = errno; return -1; }
    target[n] = '\0';
    (void)preserve;
    (void)force;
    struct stat lst;
    int exists = lstat(dst, &lst) == 0;
    if (exists) {
        if (S_ISDIR(lst.st_mode)) { *err_errno = EISDIR; return -1; }
        if (unlink(dst) != 0) { *err_errno = errno; return -1; }
    }
    if (symlink(target, dst) != 0) { *err_errno = errno; return -1; }
    if (verbose) printf("'%s' -> '%s'\n", src, dst);
    return 0;
}

static int copy_regular_file(const char *src, const char *dst, const struct stat *sst,
                             const CopyOpts *o, int *err_errno, const char **err_msg)
{
    struct stat dst_st;
    int dst_exists = lstat(dst, &dst_st) == 0;
    if (o->no_clobber && dst_exists) return 0;
    if (dst_exists && S_ISDIR(dst_st.st_mode)) {
        *err_errno = EISDIR; *err_msg = "cannot overwrite directory with non-directory";
        return -1;
    }
    int in = open(src, O_RDONLY);
    if (in < 0) { *err_errno = errno; *err_msg = NULL; return -1; }
    mode_t create_mode = (mode_t)(sst->st_mode & 0777);
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, create_mode);
    if (out < 0) {
        *err_errno = errno;
        close(in);
        return -1;
    }
    char buf[65536];
    int rc = 0;
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n < 0) { if (errno == EINTR) continue; *err_errno = errno; rc = -1; break; }
        if (n == 0) break;
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = write(out, buf + off, (size_t)(n - off));
            if (w < 0) { if (errno == EINTR) continue; *err_errno = errno; rc = -1; break; }
            off += w;
        }
        if (rc != 0) break;
    }
    if (rc == 0 && o->preserve) {
        if (fchmod(out, sst->st_mode & 07777) != 0) { /* best effort */ }
    }
    if (close(out) != 0 && rc == 0) { *err_errno = errno; rc = -1; }
    close(in);
    if (rc == 0 && o->preserve) {
        struct utimbuf ut;
        ut.actime = sst->st_atime;
        ut.modtime = sst->st_mtime;
        utime(dst, &ut);
    }
    if (rc == 0 && o->verbose) printf("'%s' -> '%s'\n", src, dst);
    return rc;
}

static int path_is_inside(const char *parent, const char *child)
{
    size_t pl = strlen(parent);
    if (!pl) return 0;
    if (!strncmp(parent, child, pl)) {
        if (strcmp(parent, child) == 0) return 1;
        if (parent[pl - 1] == '/' || child[pl] == '/') return 1;
    }
    return 0;
}

static int copy_any(const char *src, const char *dst, const CopyOpts *o, int depth,
                    int cmdline, int *err_errno, const char **err_msg)
{
    *err_errno = 0;
    *err_msg = NULL;
    if (depth > 128) { *err_errno = ELOOP; *err_msg = "too many levels of directories"; return -1; }
    struct stat st;
    if (lstat(src, &st) != 0) { *err_errno = errno; return -1; }
    int follow = 0;
    if (S_ISLNK(st.st_mode)) {
        if (o->follow_all) follow = 1;
        else if (cmdline && o->follow_cmd) follow = 1;
        else if (cmdline && !o->recursive && !o->no_deref) follow = 1;
        else if (cmdline && !o->no_deref && !o->recursive) follow = 1;
        if (follow) {
            if (stat(src, &st) != 0) { *err_errno = errno; return -1; }
        } else {
            struct stat dst_st;
            if (o->no_clobber && lstat(dst, &dst_st) == 0) return 0;
            return copy_symlink(src, dst, o->preserve, o->verbose, o->force, err_errno);
        }
    }
    if (S_ISDIR(st.st_mode)) {
        if (!o->recursive) { *err_errno = EISDIR; *err_msg = "omitting directory"; return -1; }
        /* Check destination is not inside source. */
        char csrc[8192], cdst[8192];
        int e1 = 0, e2 = 0;
        if (pb_canonicalize_path(src, 1, 0, csrc, sizeof(csrc), &e1) == 0 &&
            pb_canonicalize_path(dst, 2, 0, cdst, sizeof(cdst), &e2) == 0) {
            if (path_is_inside(csrc, cdst)) {
                *err_errno = EINVAL;
                *err_msg = "cannot copy a directory into itself";
                return -1;
            }
        }
        struct stat dst_st;
        int dst_exists = lstat(dst, &dst_st) == 0;
        int created = 0;
        if (dst_exists) {
            if (S_ISLNK(dst_st.st_mode)) {
                if (stat(dst, &dst_st) != 0 || !S_ISDIR(dst_st.st_mode)) {
                    *err_errno = ENOTDIR; *err_msg = "not a directory"; return -1;
                }
            } else if (!S_ISDIR(dst_st.st_mode)) {
                *err_errno = ENOTDIR; *err_msg = "cannot overwrite non-directory with directory"; return -1;
            } else if (dst_st.st_dev == st.st_dev && dst_st.st_ino == st.st_ino) {
                *err_errno = EINVAL; *err_msg = "cannot copy a directory into itself"; return -1;
            }
        } else {
            mode_t init_mode = (mode_t)((st.st_mode & 0777) | 0700);
            if (mkdir(dst, init_mode) != 0) {
                if (errno == EEXIST) dst_exists = 1;
                else { *err_errno = errno; return -1; }
            } else created = 1;
        }
        DIR *d = opendir(src);
        if (!d) { *err_errno = errno; return -1; }
        struct dirent *de;
        int rc = 0;
        int saved = 0;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char *csrc_p = fs_join(src, de->d_name);
            char *cdst_p = fs_join(dst, de->d_name);
            int ce = 0;
            const char *cm = NULL;
            if (copy_any(csrc_p, cdst_p, o, depth + 1, 0, &ce, &cm) != 0) {
                if (ce == EISDIR && cm && !strcmp(cm, "omitting directory")) {
                    pb_err("cannot copy directory '%s' without -r", csrc_p);
                } else {
                    pb_err("cannot copy '%s' to '%s': %s", csrc_p, cdst_p,
                           cm ? cm : strerror(ce));
                }
                rc = -1;
                if (!saved) saved = ce ? ce : EIO;
            }
            free(csrc_p);
            free(cdst_p);
        }
        closedir(d);
        if (rc == 0 && created) {
            mode_t um = umask(0);
            umask(um);
            mode_t final_mode = o->preserve ? (mode_t)(st.st_mode & 07777)
                                            : (mode_t)(st.st_mode & 0777 & ~um);
            chmod(dst, final_mode);
            if (o->preserve) {
                struct utimbuf ut;
                ut.actime = st.st_atime;
                ut.modtime = st.st_mtime;
                utime(dst, &ut);
            }
            if (o->verbose) printf("'%s' -> '%s'\n", src, dst);
        }
        if (rc != 0) { *err_errno = saved; return -1; }
        return 0;
    }
    if (S_ISREG(st.st_mode)) {
        return copy_regular_file(src, dst, &st, o, err_errno, err_msg);
    }
    /* Special file: best effort copy via open/read? Report unsupported. */
    *err_errno = EINVAL;
    *err_msg = "unsupported file type";
    return -1;
}

static char *strip_trailing(const char *s)
{
    size_t n = strlen(s);
    while (n > 1 && s[n - 1] == '/') n--;
    return pb_xstrndup(s, n);
}

int pb_cp(int argc, char **argv, const char *name)
{
    (void)name;
    CopyOpts o;
    memset(&o, 0, sizeof(o));
    int no_target_dir = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--recursive")) { o.recursive = 1; continue; }
        if (!strcmp(a, "--preserve")) { o.preserve = 1; continue; }
        if (!strcmp(a, "--no-clobber")) { o.no_clobber = 1; continue; }
        if (!strcmp(a, "--force")) { o.force = 1; continue; }
        if (!strcmp(a, "--verbose")) { o.verbose = 1; continue; }
        if (!strcmp(a, "--archive")) { o.archive = 1; o.recursive = 1; o.preserve = 1; o.no_deref = 1; continue; }
        if (!strcmp(a, "--no-dereference")) { o.no_deref = 1; continue; }
        if (!strcmp(a, "--dereference")) { o.follow_all = 1; continue; }
        if (!strcmp(a, "--no-target-directory")) { no_target_dir = 1; continue; }
        if (!strncmp(a, "--preserve=", 11)) { o.preserve = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'r': case 'R': o.recursive = 1; break;
            case 'p': o.preserve = 1; break;
            case 'n': o.no_clobber = 1; break;
            case 'f': o.force = 1; break;
            case 'v': o.verbose = 1; break;
            case 'a': o.archive = 1; o.recursive = 1; o.preserve = 1; o.no_deref = 1; break;
            case 'd': case 'P': o.no_deref = 1; break;
            case 'L': o.follow_all = 1; break;
            case 'H': o.follow_cmd = 1; break;
            case 'T': no_target_dir = 1; break;
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    int nargs = argc - i;
    if (nargs < 2) { pb_err("missing destination file operand"); return 1; }
    int nsrc = nargs - 1;
    const char *dest_arg = argv[argc - 1];
    struct stat dst_st;
    int dest_is_dir = (!no_target_dir && stat(dest_arg, &dst_st) == 0 && S_ISDIR(dst_st.st_mode));
    if (nsrc > 1 && !dest_is_dir) {
        pb_err("target '%s' is not a directory", dest_arg);
        return 1;
    }
    int dest_exists = lstat(dest_arg, &dst_st) == 0;
    int status = 0;
    for (int k = 0; k < nsrc; k++) {
        const char *src = argv[i + k];
        char *src_trim = strip_trailing(src);
        char *base = pb_base_name(src_trim);
        char *target;
        if (dest_is_dir) target = fs_join(dest_arg, base);
        else target = pb_xstrdup(dest_arg);
        /* same file check for non-directory copies */
        struct stat ss, ts;
        int src_follow = (o.follow_all || (!o.no_deref && (!o.recursive || o.follow_cmd)));
        int got_s = src_follow ? stat(src, &ss) : lstat(src, &ss);
        if (got_s != 0) {
            pb_err("cannot stat '%s': %s", src, strerror(errno));
            free(src_trim); free(base); free(target);
            status = 1;
            continue;
        }
        if (!S_ISDIR(ss.st_mode) && !(S_ISLNK(ss.st_mode) && !src_follow) &&
            lstat(target, &ts) == 0 && ts.st_dev == ss.st_dev && ts.st_ino == ss.st_ino) {
            pb_err("'%s' and '%s' are the same file", src, target);
            free(src_trim); free(base); free(target);
            status = 1;
            continue;
        }
        if (dest_exists && !dest_is_dir && S_ISDIR(ss.st_mode)) {
            /* target path may exist directory? file overwrite checks handled in copy. */
        }
        int ce = 0;
        const char *cm = NULL;
        if (copy_any(src, target, &o, 0, 1, &ce, &cm) != 0) {
            if (cm && !strcmp(cm, "omitting directory")) {
                pb_err("-r not specified; omitting directory '%s'", src);
            } else {
                pb_err("cannot copy '%s' to '%s': %s", src, target, cm ? cm : strerror(ce));
            }
            status = 1;
        }
        free(src_trim); free(base); free(target);
    }
    return status || pb_out_error();
}

/* remove helper used by recursive mv fallback */
static int remove_recursive_quiet(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return errno == ENOENT ? 0 : -1;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (!d) return -1;
        struct dirent *de;
        int rc = 0;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char *child = fs_join(path, de->d_name);
            if (remove_recursive_quiet(child) != 0) rc = -1;
            free(child);
        }
        closedir(d);
        if (rmdir(path) != 0) rc = -1;
        return rc;
    }
    return unlink(path);
}

int pb_mv(int argc, char **argv, const char *name)
{
    (void)name;
    int force = 0, no_clobber = 0, verbose = 0, interactive = 0, no_target_dir = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--force")) { force = 1; continue; }
        if (!strcmp(a, "--no-clobber")) { no_clobber = 1; continue; }
        if (!strcmp(a, "--verbose")) { verbose = 1; continue; }
        if (!strcmp(a, "--interactive")) { interactive = 1; continue; }
        if (!strcmp(a, "--no-target-directory")) { no_target_dir = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'f': force = 1; break;
            case 'n': no_clobber = 1; break;
            case 'v': verbose = 1; break;
            case 'i': interactive = 1; break;
            case 'T': no_target_dir = 1; break;
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    int nargs = argc - i;
    if (nargs < 2) { pb_err("missing destination file operand"); return 1; }
    int nsrc = nargs - 1;
    const char *dest_arg = argv[argc - 1];
    struct stat dst_st;
    int dest_is_dir = (!no_target_dir && stat(dest_arg, &dst_st) == 0 && S_ISDIR(dst_st.st_mode));
    if (nsrc > 1 && !dest_is_dir) {
        pb_err("target '%s' is not a directory", dest_arg);
        return 1;
    }
    int status = 0;
    for (int k = 0; k < nsrc; k++) {
        const char *src = argv[i + k];
        char *src_trim = strip_trailing(src);
        char *base = pb_base_name(src_trim);
        char *target;
        if (dest_is_dir) target = fs_join(dest_arg, base);
        else target = pb_xstrdup(dest_arg);
        struct stat ss, ts;
        if (lstat(src, &ss) != 0) {
            pb_err("cannot stat '%s': %s", src, strerror(errno));
            free(src_trim); free(base); free(target);
            status = 1;
            continue;
        }
        int exists = lstat(target, &ts) == 0;
        if (exists && ts.st_dev == ss.st_dev && ts.st_ino == ss.st_ino) {
            pb_err("'%s' and '%s' are the same file", src, target);
            free(src_trim); free(base); free(target);
            status = 1;
            continue;
        }
        if (no_clobber && exists) {
            free(src_trim); free(base); free(target);
            continue;
        }
        if (interactive && exists && !force) {
            fprintf(stderr, "%s: overwrite '%s'? ", pb_name, target);
            fflush(stderr);
            char ans[64];
            if (!fgets(ans, sizeof(ans), stdin) || (ans[0] != 'y' && ans[0] != 'Y')) {
                free(src_trim); free(base); free(target);
                continue;
            }
        }
        if (rename(src, target) == 0) {
            if (verbose) printf("renamed '%s' -> '%s'\n", src, target);
        } else if (errno == EXDEV) {
            CopyOpts co;
            memset(&co, 0, sizeof(co));
            co.recursive = 1;
            co.preserve = 1;
            co.no_deref = 1;
            co.archive = 1;
            int ce = 0;
            const char *cm = NULL;
            if (copy_any(src_trim, target, &co, 0, 1, &ce, &cm) != 0) {
                pb_err("cannot move '%s' to '%s': %s", src, target, cm ? cm : strerror(ce));
                status = 1;
            } else if (remove_recursive_quiet(src_trim) != 0) {
                pb_err("cannot remove '%s': %s", src, strerror(errno));
                status = 1;
            } else if (verbose) {
                printf("renamed '%s' -> '%s'\n", src, target);
            }
        } else {
            pb_err("cannot move '%s' to '%s': %s", src, target, strerror(errno));
            status = 1;
        }
        free(src_trim); free(base); free(target);
    }
    return status || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* ln                                                                  */
/* ------------------------------------------------------------------ */

static int ln_make(const char *target, const char *linkpath, int symbolic, int force,
                   int verbose, int quiet)
{
    struct stat st;
    if (lstat(linkpath, &st) == 0) {
        if (force) {
            if (S_ISDIR(st.st_mode)) {
                if (!quiet) pb_err("cannot remove '%s': Is a directory", linkpath);
                return 1;
            }
            if (unlink(linkpath) != 0) {
                if (!quiet) pb_err("cannot remove '%s': %s", linkpath, strerror(errno));
                return 1;
            }
        } else {
            if (!quiet) pb_err("failed to create %s link '%s': File exists", symbolic ? "symbolic" : "hard", linkpath);
            return 1;
        }
    }
    int r = symbolic ? symlink(target, linkpath) : link(target, linkpath);
    if (r != 0) {
        if (!quiet) pb_err("failed to create %s link '%s' -> '%s': %s",
                           symbolic ? "symbolic" : "hard", linkpath, target, strerror(errno));
        return 1;
    }
    if (verbose) printf("'%s' -> '%s'\n", linkpath, target);
    return 0;
}

int pb_ln(int argc, char **argv, const char *name)
{
    (void)name;
    int symbolic = 0, force = 0, no_deref = 0, verbose = 0, quiet = 0, no_target_dir = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--symbolic")) { symbolic = 1; continue; }
        if (!strcmp(a, "--force")) { force = 1; continue; }
        if (!strcmp(a, "--no-dereference")) { no_deref = 1; continue; }
        if (!strcmp(a, "--verbose")) { verbose = 1; continue; }
        if (!strcmp(a, "--silent") || !strcmp(a, "--quiet")) { quiet = 1; continue; }
        if (!strcmp(a, "--no-target-directory")) { no_target_dir = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 's': symbolic = 1; break;
            case 'f': force = 1; break;
            case 'n': no_deref = 1; break;
            case 'v': verbose = 1; break;
            case 'T': no_target_dir = 1; break;
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    int nargs = argc - i;
    if (nargs < 1) { pb_err("missing file operand"); return 1; }
    int status = 0;
    if (nargs == 1) {
        char *base = pb_base_name(argv[i]);
        if (ln_make(argv[i], base, symbolic, force, verbose, quiet) != 0) status = 1;
        free(base);
        return status;
    }
    const char *dest_arg = argv[argc - 1];
    struct stat dst_st;
    int dest_is_dir = 0;
    if (!no_target_dir) {
        if (lstat(dest_arg, &dst_st) == 0 && S_ISDIR(dst_st.st_mode)) dest_is_dir = 1;
        else if (stat(dest_arg, &dst_st) == 0 && S_ISDIR(dst_st.st_mode) && !no_deref) dest_is_dir = 1;
    }
    int nsrc = nargs - 1;
    if (nsrc > 1 && !dest_is_dir) {
        pb_err("target '%s' is not a directory", dest_arg);
        return 1;
    }
    for (int k = 0; k < nsrc; k++) {
        const char *target = argv[i + k];
        char *linkpath;
        if (dest_is_dir) {
            char *base = pb_base_name(target);
            linkpath = fs_join(dest_arg, base);
            free(base);
        } else {
            linkpath = pb_xstrdup(dest_arg);
        }
        if (ln_make(target, linkpath, symbolic, force, verbose, quiet) != 0) status = 1;
        free(linkpath);
    }
    return status || pb_out_error();
}
