/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_sys.c - env, printenv, mktemp, uname, id, whoami, date. */
#define _GNU_SOURCE
#include "pb.h"
#include "pc.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

/* ------------------------------------------------------------------ */
/* env / printenv                                                      */
/* ------------------------------------------------------------------ */

int pb_env(int argc, char **argv, const char *name)
{
    (void)name;
    int ignore = 0, nullsep = 0;
    const char *unset_names[64];
    int nunset = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--ignore-environment")) { ignore = 1; continue; }
        if (!strcmp(a, "--null")) { nullsep = 1; continue; }
        if (!strcmp(a, "--unset") || !strcmp(a, "-u")) {
            if (i + 1 >= argc) { pb_err("option '%s' requires an argument", a); return 125; }
            if (nunset < 64) unset_names[nunset++] = argv[++i];
            else { pb_err("too many -u options"); return 125; }
            continue;
        }
        if (!strncmp(a, "--unset=", 8)) {
            if (nunset < 64) unset_names[nunset++] = a + 8;
            continue;
        }
        if (!strcmp(a, "-")) { ignore = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 125; }
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'i') ignore = 1;
            else if (*p == '0') nullsep = 1;
            else if (*p == 'u') {
                const char *val;
                if (p[1]) { val = p + 1; p += strlen(p + 1); }
                else {
                    if (i + 1 >= argc) { pb_err("option '-u' requires an argument"); return 125; }
                    val = argv[++i];
                }
                if (nunset < 64) unset_names[nunset++] = val;
                break;
            } else { pb_err("invalid option -- '%c'", *p); return 125; }
        }
    }
    if (ignore) clearenv();
    for (int k = 0; k < nunset; k++) unsetenv(unset_names[k]);
    for (; i < argc; i++) {
        const char *a = argv[i];
        const char *eq = strchr(a, '=');
        if (!eq || eq == a) break;
        char *nm = pb_xstrndup(a, (size_t)(eq - a));
        if (setenv(nm, eq + 1, 1) != 0) {
            pb_err("cannot set environment variable '%s': %s", nm, strerror(errno));
            free(nm);
            return 125;
        }
        free(nm);
    }
    if (i < argc) {
        /* Execute command with the modified environment. */
        execvp(argv[i], argv + i);
        int e = errno;
        pb_err("%s: %s", argv[i], strerror(e));
        return e == ENOENT ? 127 : 126;
    }
    char **ep = environ;
    if (ep) {
        for (; *ep; ep++) {
            fputs(*ep, stdout);
            fputc(nullsep ? '\0' : '\n', stdout);
        }
    }
    return pb_out_error();
}

int pb_printenv(int argc, char **argv, const char *name)
{
    (void)name;
    int nullsep = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (!strcmp(a, "-0") || !strcmp(a, "--null")) { nullsep = 1; continue; }
        if (a[0] == '-' && a[1]) { pb_err("invalid option -- '%s'", a); return 2; }
        break;
    }
    if (i >= argc) {
        char **ep = environ;
        if (ep) for (; *ep; ep++) {
            fputs(*ep, stdout);
            fputc(nullsep ? '\0' : '\n', stdout);
        }
        return pb_out_error();
    }
    int status = 0;
    for (; i < argc; i++) {
        const char *v = getenv(argv[i]);
        if (!v) { status = 1; continue; }
        fputs(v, stdout);
        fputc(nullsep ? '\0' : '\n', stdout);
    }
    return status || pb_out_error();
}

/* ------------------------------------------------------------------ */
/* mktemp                                                              */
/* ------------------------------------------------------------------ */

static unsigned long long mt_next(unsigned long long *s)
{
    *s = *s * 6364136223846793005ULL + 1442695040888963407ULL;
    return (*s >> 33);
}

int pb_mktemp(int argc, char **argv, const char *name)
{
    (void)name;
    int is_dir = 0, quiet = 0, use_tmpdir = 0;
    const char *dir = NULL;
    const char *suffix = "";
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--directory")) { is_dir = 1; continue; }
        if (!strcmp(a, "--quiet")) { quiet = 1; continue; }
        if (!strcmp(a, "--dry-run") || !strcmp(a, "-u")) { pb_err("--dry-run/-u is not implemented (mktemp always creates the item)"); return 1; }
        if (!strncmp(a, "--suffix=", 9)) { suffix = a + 9; continue; }
        if (!strcmp(a, "--suffix")) {
            if (i + 1 >= argc) { pb_err("option '--suffix' requires an argument"); return 1; }
            suffix = argv[++i]; continue;
        }
        if (!strncmp(a, "--tmpdir=", 9)) { use_tmpdir = 1; dir = a + 9; continue; }
        if (!strcmp(a, "--tmpdir")) { use_tmpdir = 1; continue; }
        if (!strcmp(a, "-p")) {
            if (i + 1 >= argc) { pb_err("option '-p' requires an argument"); return 1; }
            use_tmpdir = 1; dir = argv[++i]; continue;
        }
        if (!strncmp(a, "-p", 2) && a[2]) { use_tmpdir = 1; dir = a + 2; continue; }
        if (!strcmp(a, "-t")) { use_tmpdir = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'd') is_dir = 1;
            else if (*p == 'q') quiet = 1;
            else if (*p == 't') use_tmpdir = 1;
            else if (*p == 'p') {
                const char *val;
                if (p[1]) { val = p + 1; p += strlen(p + 1); }
                else {
                    if (i + 1 >= argc) { pb_err("option '-p' requires an argument"); return 1; }
                    val = argv[++i];
                }
                use_tmpdir = 1; dir = val;
                break;
            } else { pb_err("invalid option -- '%c'", *p); return 1; }
        }
    }
    int nargs = argc - i;
    if (nargs > 1) { pb_err("too many arguments"); return 1; }
    const char *tmpl = nargs == 1 ? argv[i] : "tmp.XXXXXXXXXX";
    const char *tmpbase = NULL;
    if (use_tmpdir || nargs == 0) {
        if (!dir) {
            dir = getenv("TMPDIR");
            if (!dir || !dir[0]) dir = "/tmp";
        }
        if (strchr(tmpl, '/')) {
            /* With -p/-t, a slash in the template is not allowed; keep simple. */
            pb_err("invalid template '%s': must not contain directory separators with -p/-t", tmpl);
            return 1;
        }
    }
    if (!use_tmpdir && nargs == 1) dir = NULL;
    /* Validate trailing X run (at least 3). */
    size_t tlen = strlen(tmpl);
    size_t nx = 0;
    while (nx < tlen && tmpl[tlen - 1 - nx] == 'X') nx++;
    if (nx < 3) {
        pb_err("too few X's in template '%s'", tmpl);
        return 1;
    }
    (void)tmpbase;
    char *out = (char *)pb_xmalloc(tlen + (dir ? strlen(dir) + 2 : 0) + strlen(suffix) + 1);
    size_t prefix = tlen - nx;
    static const char charset[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    unsigned long long seed = (unsigned long long)time(NULL) ^ ((unsigned long long)getpid() << 32)
                            ^ (unsigned long long)(pc_now_ms() * 1000.0);
    int status = -1;
    int saved_errno = 0;
    for (int attempt = 0; attempt < 1000; attempt++) {
        size_t at = 0;
        if (dir) {
            size_t dl = strlen(dir);
            memcpy(out, dir, dl);
            at = dl;
            if (at > 0 && out[at - 1] != '/') out[at++] = '/';
        }
        memcpy(out + at, tmpl, prefix);
        at += prefix;
        for (size_t k = 0; k < nx; k++) {
            out[at++] = charset[mt_next(&seed) % (sizeof(charset) - 1u)];
        }
        memcpy(out + at, suffix, strlen(suffix));
        at += strlen(suffix);
        out[at] = '\0';
        if (is_dir) {
            if (mkdir(out, 0700) == 0) { status = 0; break; }
        } else {
            int fd = open(out, O_RDWR | O_CREAT | O_EXCL, 0600);
            if (fd >= 0) { close(fd); status = 0; break; }
        }
        saved_errno = errno;
        if (saved_errno != EEXIST) break;
    }
    if (status != 0) {
        if (!quiet) pb_err("failed to create %s: %s", out, strerror(saved_errno));
        free(out);
        return 1;
    }
    puts(out);
    free(out);
    return pb_out_error();
}

/* ------------------------------------------------------------------ */
/* uname                                                               */
/* ------------------------------------------------------------------ */

int pb_uname(int argc, char **argv, const char *name)
{
    (void)name;
    int f_s = 0, f_n = 0, f_r = 0, f_v = 0, f_m = 0, f_o = 0, f_p = 0, f_i = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--all")) { f_s = f_n = f_r = f_v = f_m = f_o = 1; continue; }
        if (!strcmp(a, "--kernel-name")) { f_s = 1; continue; }
        if (!strcmp(a, "--nodename")) { f_n = 1; continue; }
        if (!strcmp(a, "--kernel-release")) { f_r = 1; continue; }
        if (!strcmp(a, "--kernel-version")) { f_v = 1; continue; }
        if (!strcmp(a, "--machine")) { f_m = 1; continue; }
        if (!strcmp(a, "--operating-system")) { f_o = 1; continue; }
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'a': f_s = f_n = f_r = f_v = f_m = f_o = 1; break;
            case 's': f_s = 1; break;
            case 'n': f_n = 1; break;
            case 'r': f_r = 1; break;
            case 'v': f_v = 1; break;
            case 'm': f_m = 1; break;
            case 'o': f_o = 1; break;
            case 'p': f_p = 1; break;
            case 'i': f_i = 1; break;
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    if (i < argc) { pb_err("extra operand '%s'", argv[i]); return 1; }
    if (!(f_s || f_n || f_r || f_v || f_m || f_o || f_p || f_i)) f_s = 1;
    struct utsname u;
    memset(&u, 0, sizeof(u));
    if (uname(&u) != 0) {
        strcpy(u.sysname, "unknown");
        strcpy(u.nodename, "localhost");
        strcpy(u.release, "unknown");
        strcpy(u.version, "unknown");
        strcpy(u.machine, "unknown");
    }
    const char *os = u.sysname;
    if (strstr(u.sysname, "Linux")) os = "GNU/Linux";
    const char *fields[16];
    int n = 0;
    if (f_s) fields[n++] = u.sysname;
    if (f_n) fields[n++] = u.nodename;
    if (f_r) fields[n++] = u.release;
    if (f_v) fields[n++] = u.version;
    if (f_m) fields[n++] = u.machine;
    if (f_p) fields[n++] = "unknown";
    if (f_i) fields[n++] = "unknown";
    if (f_o) fields[n++] = os;
    for (int k = 0; k < n; k++) {
        if (k) fputc(' ', stdout);
        fputs(fields[k], stdout);
    }
    fputc('\n', stdout);
    return pb_out_error();
}

/* ------------------------------------------------------------------ */
/* id / whoami                                                         */
/* ------------------------------------------------------------------ */

int pb_id(int argc, char **argv, const char *name)
{
    (void)name;
    int only_user = 0, only_grp = 0, only_groups = 0, names = 0, real = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "--user")) { only_user = 1; continue; }
        if (!strcmp(a, "--group")) { only_grp = 1; continue; }
        if (!strcmp(a, "--groups")) { only_groups = 1; continue; }
        if (!strcmp(a, "--name")) { names = 1; continue; }
        if (!strcmp(a, "--real")) { real = 1; continue; }
        if (!strcmp(a, "--all")) continue;
        if (a[1] == '-') { pb_err("unrecognized option '%s'", a); return 1; }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'u': only_user = 1; break;
            case 'g': only_grp = 1; break;
            case 'G': only_groups = 1; break;
            case 'n': names = 1; break;
            case 'r': real = 1; break;
            case 'a': break;
            default: pb_err("invalid option -- '%c'", *p); return 1;
            }
        }
    }
    if (i + 1 < argc) { pb_err("extra operand '%s'", argv[i + 1]); return 1; }
    uid_t uid;
    gid_t gid;
    const char *uname = NULL;
    if (i < argc) {
        struct passwd *pw = getpwnam(argv[i]);
        if (!pw) {
            char *end = NULL;
            errno = 0;
            unsigned long long v = strtoull(argv[i], &end, 10);
            if (errno || end == argv[i] || *end || argv[i][0] == '-') {
                pb_err("'%s': no such user", argv[i]);
                return 1;
            }
            pw = getpwuid((uid_t)v);
            if (!pw) {
                /* Unknown numeric user: report numeric uid/gid. */
                uid = (uid_t)v;
                gid = (gid_t)v;
                uname = NULL;
                goto have_ids;
            }
        }
        uid = pw->pw_uid;
        gid = pw->pw_gid;
        uname = pw->pw_name;
    } else {
        uid = real ? getuid() : geteuid();
        gid = real ? getgid() : getegid();
        (void)uname;
    }
have_ids: ;
    int nmodes = only_user + only_grp + only_groups;
    if (nmodes > 1) { pb_err("cannot print more than one of -u, -g, -G"); return 1; }
    if ((names || real) && !nmodes) {
        pb_err("printing only names or real IDs requires -u, -g, or -G");
        return 1;
    }
    if (only_user) {
        if (names) {
            struct passwd *pw = getpwuid(uid);
            if (pw && pw->pw_name) puts(pw->pw_name);
            else printf("%u\n", (unsigned)uid);
        } else printf("%u\n", (unsigned)uid);
        return pb_out_error();
    }
    if (only_grp) {
        if (names) {
            struct group *gr = getgrgid(gid);
            if (gr && gr->gr_name) puts(gr->gr_name);
            else printf("%u\n", (unsigned)gid);
        } else printf("%u\n", (unsigned)gid);
        return pb_out_error();
    }
    if (only_groups) {
        gid_t groups[256];
        int ng = 0;
        if (i < argc || real) {
            /* use primary + supplementary groups via getgrouplist */
            int cap = 256;
            if (uname && uname[0]) {
                gid_t tmp[256];
                if (getgrouplist(uname, gid, tmp, &cap) < 0 && cap > 256) {
                    /* leave as primary only if too many */
                    ng = 1; groups[0] = gid;
                } else {
                    for (int k = 0; k < cap && k < 256; k++) {
                        int dup = 0;
                        for (int j = 0; j < ng; j++) if (groups[j] == tmp[k]) { dup = 1; break; }
                        if (!dup) groups[ng++] = tmp[k];
                    }
                }
            } else {
                groups[ng++] = gid;
                int got = getgroups(255, groups + 1);
                if (got > 0) ng += got;
                /* remove duplicates preserving order */
                int out = 0;
                for (int k = 0; k < ng; k++) {
                    int dup = 0;
                    for (int j = 0; j < out; j++) if (groups[j] == groups[k]) { dup = 1; break; }
                    if (!dup) groups[out++] = groups[k];
                }
                ng = out;
            }
        } else {
            groups[0] = gid;
            int got = getgroups(255, groups + 1);
            if (got > 0) ng = 1 + got;
            else ng = 1;
            int out = 0;
            for (int k = 0; k < ng; k++) {
                int dup = 0;
                for (int j = 0; j < out; j++) if (groups[j] == groups[k]) { dup = 1; break; }
                if (!dup) groups[out++] = groups[k];
            }
            ng = out;
        }
        for (int k = 0; k < ng; k++) {
            if (k) fputc(' ', stdout);
            if (names) {
                struct group *gr = getgrgid(groups[k]);
                if (gr && gr->gr_name) fputs(gr->gr_name, stdout);
                else printf("%u", (unsigned)groups[k]);
            } else printf("%u", (unsigned)groups[k]);
        }
        fputc('\n', stdout);
        return pb_out_error();
    }
    struct passwd *pw = getpwuid(uid);
    struct group *gr = getgrgid(gid);
    printf("uid=%u", (unsigned)uid);
    if (pw && pw->pw_name) printf("(%s)", pw->pw_name);
    printf(" gid=%u", (unsigned)gid);
    if (gr && gr->gr_name) printf("(%s)", gr->gr_name);
    printf(" groups=");
    gid_t groups[256];
    int ng = 0;
    if (uname && uname[0]) {
        int cap = 256;
        gid_t tmp[256];
        if (getgrouplist(uname, gid, tmp, &cap) >= 0) {
            for (int k = 0; k < cap && k < 256; k++) {
                int dup = 0;
                for (int j = 0; j < ng; j++) if (groups[j] == tmp[k]) { dup = 1; break; }
                if (!dup) groups[ng++] = tmp[k];
            }
        } else { groups[ng++] = gid; }
    } else {
        groups[ng++] = gid;
        int got = getgroups(255, groups + 1);
        if (got > 0) ng += got;
        int out = 0;
        for (int k = 0; k < ng; k++) {
            int dup = 0;
            for (int j = 0; j < out; j++) if (groups[j] == groups[k]) { dup = 1; break; }
            if (!dup) groups[out++] = groups[k];
        }
        ng = out;
    }
    for (int k = 0; k < ng; k++) {
        if (k) fputc(',', stdout);
        struct group *g2 = getgrgid(groups[k]);
        printf("%u", (unsigned)groups[k]);
        if (g2 && g2->gr_name) printf("(%s)", g2->gr_name);
    }
    fputc('\n', stdout);
    return pb_out_error();
}

int pb_whoami(int argc, char **argv, const char *name)
{
    (void)name;
    if (argc > 1) { pb_err("extra operand '%s'", argv[1]); return 1; }
    uid_t u = geteuid();
    struct passwd *pw = getpwuid(u);
    if (pw && pw->pw_name && pw->pw_name[0]) {
        puts(pw->pw_name);
        return pb_out_error();
    }
    const char *v = getenv("USER");
    if (!v || !v[0]) v = getenv("USERNAME");
    if (v && v[0]) { puts(v); return pb_out_error(); }
    printf("%u\n", (unsigned)u);
    return pb_out_error();
}

/* ------------------------------------------------------------------ */
/* date                                                                */
/* ------------------------------------------------------------------ */

static int date_parse_iso(const char *s, struct tm *tm, int *tz_offset, int *has_tz)
{
    memset(tm, 0, sizeof(*tm));
    *has_tz = 0;
    *tz_offset = 0;
    const char *p = s;
    while (isspace((unsigned char)*p)) p++;
    int y, mo, d;
    int n = 0;
    if (sscanf(p, "%d-%d-%d%n", &y, &mo, &d, &n) != 3) return -1;
    if (y < 1 || y > 9999 || mo < 1 || mo > 12 || d < 1 || d > 31) return -1;
    p += n;
    int hh = 0, mi = 0, ss = 0;
    if (*p == 'T' || *p == ' ' || *p == 't') {
        p++;
        if (sscanf(p, "%d:%d%n", &hh, &mi, &n) != 2) return -1;
        p += n;
        if (*p == ':') {
            p++;
            if (sscanf(p, "%d%n", &ss, &n) != 1) return -1;
            p += n;
            if (*p == '.') {
                p++;
                while (isdigit((unsigned char)*p)) p++;
            }
        }
    }
    if (hh < 0 || hh > 23 || mi < 0 || mi > 59 || ss < 0 || ss > 60) return -1;
    while (isspace((unsigned char)*p)) p++;
    if (*p == 'Z' || *p == 'z') { *has_tz = 1; *tz_offset = 0; p++; }
    else if (*p == '+' || *p == '-') {
        int sign = (*p == '+') ? 1 : -1;
        p++;
        int th = 0, tm_ = 0;
        if (sscanf(p, "%2d%n", &th, &n) != 1) return -1;
        p += n;
        if (*p == ':') { p++; }
        if (isdigit((unsigned char)*p)) { sscanf(p, "%2d%n", &tm_, &n); p += n; }
        if (th < 0 || th > 23 || tm_ < 0 || tm_ > 59) return -1;
        *has_tz = 1;
        *tz_offset = sign * (th * 3600 + tm_ * 60);
    }
    while (isspace((unsigned char)*p)) p++;
    if (*p) {
        if (!strcasecmp(p, "UTC") || !strcasecmp(p, "GMT")) { *has_tz = 1; *tz_offset = 0; }
        else return -1;
    }
    tm->tm_year = y - 1900;
    tm->tm_mon = mo - 1;
    tm->tm_mday = d;
    tm->tm_hour = hh;
    tm->tm_min = mi;
    tm->tm_sec = ss;
    tm->tm_isdst = -1;
    return 0;
}

int pb_date(int argc, char **argv, const char *name)
{
    (void)name;
    int utc = 0;
    const char *datespec = NULL;
    const char *ref_file = NULL;
    const char *format = NULL;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] == '+' && a[1] != '\0') { format = a + 1; continue; }
        if (!strcmp(a, "+")) { format = a + 1; continue; }
        if (a[0] != '-' || !a[1]) {
            if (a[0] == '+') { format = a + 1; continue; }
            pb_err("extra operand '%s'", a);
            return 1;
        }
        if (!strcmp(a, "-u") || !strcmp(a, "--utc") || !strcmp(a, "--universal")) { utc = 1; continue; }
        if (!strcmp(a, "-d") || !strcmp(a, "--date")) {
            if (i + 1 >= argc) { pb_err("option '%s' requires an argument", a); return 1; }
            datespec = argv[++i]; continue;
        }
        if (!strncmp(a, "--date=", 7)) { datespec = a + 7; continue; }
        if (!strcmp(a, "-r") || !strcmp(a, "--reference")) {
            if (i + 1 >= argc) { pb_err("option '%s' requires an argument", a); return 1; }
            ref_file = argv[++i]; continue;
        }
        if (!strncmp(a, "--reference=", 12)) { ref_file = a + 12; continue; }
        if (!strncmp(a, "-d", 2) && a[2]) { datespec = a + 2; continue; }
        if (!strcmp(a, "-R") || !strcmp(a, "--rfc-email")) { format = "%a, %d %b %Y %H:%M:%S %z"; continue; }
        pb_err("invalid option -- '%s'", a);
        return 1;
    }
    time_t now = time(NULL);
    if (ref_file) {
        struct stat st;
        if (stat(ref_file, &st) != 0) { pb_err("'%s': %s", ref_file, strerror(errno)); return 1; }
        now = st.st_mtime;
    }
    if (datespec) {
        const char *ds = datespec;
        while (isspace((unsigned char)*ds)) ds++;
        if (!*ds || !strcasecmp(ds, "now")) {
            /* keep now */
        } else if (ds[0] == '@') {
            char *end = NULL;
            errno = 0;
            long double v = strtold(ds + 1, &end);
            if (errno || end == ds + 1) { pb_err("invalid date '%s'", datespec); return 1; }
            while (isspace((unsigned char)*end)) end++;
            if (*end) { pb_err("invalid date '%s'", datespec); return 1; }
            now = (time_t)v;
        } else if (!strcasecmp(ds, "yesterday")) {
            now -= 24 * 3600;
        } else if (!strcasecmp(ds, "tomorrow")) {
            now += 24 * 3600;
        } else if (!strcasecmp(ds, "midnight") || !strcasecmp(ds, "today")) {
            struct tm tmv;
            if (utc) gmtime_r(&now, &tmv); else localtime_r(&now, &tmv);
            tmv.tm_hour = tmv.tm_min = tmv.tm_sec = 0;
            tmv.tm_isdst = -1;
            now = utc ? timegm(&tmv) : mktime(&tmv);
        } else {
            struct tm tmv;
            int tzoff = 0, has_tz = 0;
            if (date_parse_iso(ds, &tmv, &tzoff, &has_tz) != 0) {
                pb_err("invalid date '%s'", datespec);
                return 1;
            }
            time_t t;
            if (has_tz) t = timegm(&tmv) - tzoff;
            else if (utc) t = timegm(&tmv);
            else t = mktime(&tmv);
            if (t == (time_t)-1) { pb_err("invalid date '%s'", datespec); return 1; }
            now = t;
        }
    }
    struct tm tmv;
    if (utc) gmtime_r(&now, &tmv);
    else localtime_r(&now, &tmv);
    const char *fmt = format ? format : "%a %b %e %H:%M:%S %Z %Y";
    /* Expand %s (epoch seconds) and, under -u, %Z ourselves: strftime's %s
     * uses local time (wrong after gmtime) and gmtime's %Z renders "GMT". */
    PcBuf fb;
    pc_buf_init(&fb);
    for (const char *p = fmt; *p; ) {
        if (*p != '%') { pc_buf_appendc(&fb, *p++); continue; }
        if (p[1] == '%') { pc_buf_append(&fb, "%%", 2); p += 2; continue; }
        const char *q = p + 1;
        while (*q && strchr("-_0^#:EeOo", *q)) q++;
        while (*q && isdigit((unsigned char)*q)) q++;
        if (*q == '.') { q++; while (*q && isdigit((unsigned char)*q)) q++; }
        if (!*q) { pc_buf_appendc(&fb, '%'); p++; continue; }
        size_t dlen = (size_t)(q - p + 1);
        if (dlen == 2 && p[1] == 's') {
            char nb[32];
            snprintf(nb, sizeof(nb), "%lld", (long long)now);
            pc_buf_append(&fb, nb, strlen(nb));
        } else if (dlen == 2 && p[1] == 'Z' && utc) {
            pc_buf_append(&fb, "UTC", 3);
        } else {
            pc_buf_append(&fb, p, dlen);
        }
        p = q + 1;
    }
    const char *fmt2 = pc_buf_cstr(&fb);
    size_t cap = 256;
    char *buf = (char *)pb_xmalloc(cap);
    size_t n = 0;
    for (int tries = 0; tries < 8; tries++) {
        n = strftime(buf, cap, fmt2, &tmv);
        if (n > 0 || fmt2[0] == '\0') break;
        cap *= 2;
        buf = (char *)pb_xrealloc(buf, cap);
    }
    if (n > 0) fwrite(buf, 1u, n, stdout);
    fputc('\n', stdout);
    free(buf);
    pc_buf_free(&fb);
    return pb_out_error();
}
