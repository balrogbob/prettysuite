/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_v2fs.c - prettybox v2 file/comparison applets: cmp, diff, stat, du.
 * diff reuses diffpretty's original line-diff engine (diffpretty/src/diff.c). */
#define _GNU_SOURCE
#include "pb.h"
#include "diff.h"
#include "pc.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

/* ================================================================== */
/* cmp                                                                */
/* ================================================================== */

static void cmp_usage(void)
{
    printf("cmp - compare two files byte by byte\n"
           "Usage: cmp [-l] [-s] [-i SKIP] FILE1 FILE2 [SKIP1 [SKIP2]]\n"
           "  -l             print every differing byte (1-based byte, octal values)\n"
           "  -s, --quiet    print nothing; exit status only\n"
           "  -i SKIP        skip SKIP bytes at the start of both files\n"
           "  SKIP1/SKIP2    separate leading-byte skips (decimal or 0x hex)\n"
           "Exit: 0 same, 1 different/EOF, 2 error. Subset: no SI suffixes, no -b/-n/-v.\n");
}

static int cmp_parse_skip(const char *s, unsigned long long *out)
{
    if (!s || !s[0]) return -1;
    char *end = NULL;
    errno = 0;
    unsigned long long v = strtoull(s, &end, 0);
    if (errno || !end || *end) return -1;
    *out = v;
    return 0;
}

static int cmp_read_file(const char *path, unsigned char **data, size_t *len)
{
    FILE *fp = NULL;
    int is_stdin = 0;
    if (pb_open_input(path, &fp, &is_stdin) != 0) return -1;
    *data = (unsigned char *)pb_read_limit(fp, 0, len);
    pb_close_input(fp, is_stdin);
    return *data ? 0 : -1;
}

int pb_cmp(int argc, char **argv, const char *name)
{
    (void)name;
    int list = 0, quiet = 0;
    unsigned long long opt_skip = 0;
    int have_opt_skip = 0;
    char *files[4];
    int nfiles = 0;
    int i = 1;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { cmp_usage(); return 0; }
        if (!strcmp(a, "--")) { i++; break; }
        if (!strcmp(a, "-")) break;
        if (a[0] == '-' && a[1]) {
            for (size_t k = 1; a[k]; k++) {
                if (a[k] == 'l') list = 1;
                else if (a[k] == 's') quiet = 1;
                else if (a[k] == 'i') {
                    const char *v;
                    if (a[k + 1]) v = a + k + 1;
                    else if (i + 1 < argc) v = argv[++i];
                    else { pb_err("-i needs a skip"); return 2; }
                    if (cmp_parse_skip(v, &opt_skip) != 0) { pb_err("invalid skip '%s'", v); return 2; }
                    have_opt_skip = 1;
                    break;
                } else { pb_err("unsupported option -%c", a[k]); return 2; }
            }
            continue;
        }
        break;
    }
    for (; i < argc; i++) {
        if (nfiles >= 4) { pb_err("too many operands"); return 2; }
        files[nfiles++] = argv[i];
    }
    if (nfiles < 2) { pb_err("two files are required"); return 2; }
    if (nfiles > 4) { pb_err("too many operands"); return 2; }
    unsigned long long skip1 = have_opt_skip ? opt_skip : 0;
    unsigned long long skip2 = have_opt_skip ? opt_skip : 0;
    if (nfiles >= 3 && cmp_parse_skip(files[2], &skip1) != 0) {
        pb_err("invalid skip '%s'", files[2]);
        return 2;
    }
    if (nfiles >= 4 && cmp_parse_skip(files[3], &skip2) != 0) {
        pb_err("invalid skip '%s'", files[3]);
        return 2;
    }
    if (!strcmp(files[0], "-") && !strcmp(files[1], "-")) {
        pb_err("both files cannot be standard input");
        return 2;
    }
    unsigned char *d1 = NULL, *d2 = NULL;
    size_t l1 = 0, l2 = 0;
    if (cmp_read_file(files[0], &d1, &l1) != 0) {
        pb_err("%s: %s", files[0], strerror(errno));
        return 2;
    }
    if (cmp_read_file(files[1], &d2, &l2) != 0) {
        pb_err("%s: %s", files[1], strerror(errno));
        free(d1);
        return 2;
    }
    size_t off1 = skip1 > l1 ? l1 : (size_t)skip1;
    size_t off2 = skip2 > l2 ? l2 : (size_t)skip2;
    size_t rem1 = l1 - off1, rem2 = l2 - off2;
    size_t common = rem1 < rem2 ? rem1 : rem2;
    size_t maxrem = rem1 > rem2 ? rem1 : rem2;
    int width = 1;
    for (size_t v = maxrem; v >= 10; v /= 10) width++;
    int first = -1;
    for (size_t k = 0; k < common; k++) {
        unsigned char b1 = d1[off1 + k], b2 = d2[off2 + k];
        if (b1 == b2) continue;
        if (first < 0) first = (int)k;
        if (list && !quiet) {
            printf("%*llu %3o %3o\n", width, (unsigned long long)(k + 1), (unsigned)b1, (unsigned)b2);
        }
    }
    int eof_diff = rem1 != rem2;
    if (first < 0 && !eof_diff) {
        free(d1); free(d2);
        return 0;
    }
    if (quiet) {
        free(d1); free(d2);
        return 1;
    }
    if (list) {
        if (eof_diff) {
            const char *shortname = rem1 < rem2 ? files[0] : files[1];
            size_t shortlen = rem1 < rem2 ? rem1 : rem2;
            fprintf(stderr, "cmp: EOF on %s after byte %llu\n", shortname,
                    (unsigned long long)shortlen);
        }
        free(d1); free(d2);
        return 1;
    }
    if (first >= 0) {
        unsigned long long bytepos = (unsigned long long)((size_t)first + 1);
        unsigned long long line = 1;
        for (size_t k = 0; k < (size_t)first; k++)
            if (d1[off1 + k] == '\n') line++;
        printf("%s %s differ: byte %llu, line %llu\n", files[0], files[1], bytepos, line);
    } else {
        const char *shortname = rem1 < rem2 ? files[0] : files[1];
        size_t shortlen = rem1 < rem2 ? rem1 : rem2;
        fprintf(stderr, "cmp: EOF on %s after byte %llu\n", shortname,
                (unsigned long long)shortlen);
    }
    free(d1); free(d2);
    return 1;
}

/* ================================================================== */
/* stat                                                               */
/* ================================================================== */

static const char *stat_type_word(mode_t m, const struct stat *st)
{
    if (S_ISREG(m)) return st->st_size == 0 ? "regular empty file" : "regular file";
    if (S_ISDIR(m)) return "directory";
    if (S_ISLNK(m)) return "symbolic link";
#ifdef S_ISFIFO
    if (S_ISFIFO(m)) return "fifo";
#endif
#ifdef S_ISSOCK
    if (S_ISSOCK(m)) return "socket";
#endif
#ifdef S_ISCHR
    if (S_ISCHR(m)) return "character special file";
#endif
#ifdef S_ISBLK
    if (S_ISBLK(m)) return "block special file";
#endif
    return "unknown file type";
}

static void stat_mode_string(mode_t m, char out[11])
{
    out[0] = S_ISDIR(m) ? 'd' : S_ISLNK(m) ? 'l' :
#ifdef S_ISFIFO
             S_ISFIFO(m) ? 'p' :
#endif
#ifdef S_ISSOCK
             S_ISSOCK(m) ? 's' :
#endif
#ifdef S_ISCHR
             S_ISCHR(m) ? 'c' :
#endif
#ifdef S_ISBLK
             S_ISBLK(m) ? 'b' : '-';
#else
             '-';
#endif
    out[1] = (m & S_IRUSR) ? 'r' : '-';
    out[2] = (m & S_IWUSR) ? 'w' : '-';
    out[3] = (m & S_ISUID) ? ((m & S_IXUSR) ? 's' : 'S') : ((m & S_IXUSR) ? 'x' : '-');
    out[4] = (m & S_IRGRP) ? 'r' : '-';
    out[5] = (m & S_IWGRP) ? 'w' : '-';
    out[6] = (m & S_ISGID) ? ((m & S_IXGRP) ? 's' : 'S') : ((m & S_IXGRP) ? 'x' : '-');
    out[7] = (m & S_IROTH) ? 'r' : '-';
    out[8] = (m & S_IWOTH) ? 'w' : '-';
    out[9] = (m & S_ISVTX) ? ((m & S_IXOTH) ? 't' : 'T') : ((m & S_IXOTH) ? 'x' : '-');
    out[10] = '\0';
}

static void stat_time_string(time_t t, char *out, size_t cap)
{
    struct tm tmv;
    char base[64] = "";
#ifdef _WIN32
    struct tm *lt = localtime(&t);
    if (lt) tmv = *lt;
    else memset(&tmv, 0, sizeof(tmv));
#else
    if (!localtime_r(&t, &tmv)) memset(&tmv, 0, sizeof(tmv));
#endif
    strftime(base, sizeof(base), "%Y-%m-%d %H:%M:%S", &tmv);
    char zone[16] = "+0000";
    strftime(zone, sizeof(zone), "%z", &tmv);
    snprintf(out, cap, "%s.000000000 %s", base, zone);
}

static void stat_usage(void)
{
    printf("stat - display file or file system status\n"
           "Usage: stat [OPTION...] FILE...\n"
           "  -c FORMAT, --format=FORMAT   custom format (adds a newline per file)\n"
           "  --printf=FORMAT              custom format without an added newline\n"
           "  -L, --dereference            follow symbolic links\n"
           "  -f, --file-system            display filesystem status instead of file status\n"
           "Format directives: %%n %%N %%s %%b %%B %%f %%a %%A %%u %%U %%g %%G %%h%%F\n"
           "  %%y %%Y %%x %%X %%z %%Z %%d %%D %%i; backslash escapes \\n \\t \\\\ are processed.\n"
           "Filesystem directives with -f: %%n %%i %%l %%t %%T %%b %%f %%a %%s %%S %%c %%d\n"
           "Subset: default multi-line output is simplified; no -t. Filesystem type is reported\n"
           "as 'unknown' and type ID as 0 because statvfs is portable through BP.\n");
}

static void stat_fs_default(const char *path, const struct statvfs *sv, const struct stat *st)
{
    unsigned long long bsize = (unsigned long long)sv->f_bsize;
    unsigned long long frsize = sv->f_frsize ? (unsigned long long)sv->f_frsize : bsize;
    printf("  File: \"%s\"\n", path);
    printf("    ID: %llx Namelen: %lu     Type: unknown\n",
           (unsigned long long)st->st_dev, (unsigned long)sv->f_namemax);
    printf("Block size: %llu       Fundamental block size: %llu\n", bsize, frsize);
    printf("Blocks: Total: %llu Free: %llu Available: %llu\n",
           (unsigned long long)sv->f_blocks, (unsigned long long)sv->f_bfree,
           (unsigned long long)sv->f_bavail);
    printf("Inodes: Total: %llu Free: %llu\n",
           (unsigned long long)sv->f_files, (unsigned long long)sv->f_ffree);
}

static void stat_fs_emit(FILE *out, char spec, const char *path, const struct statvfs *sv,
                         const struct stat *st, int *last_nl)
{
    unsigned long long frsize = sv->f_frsize ? (unsigned long long)sv->f_frsize : (unsigned long long)sv->f_bsize;
    *last_nl = 0;
    switch (spec) {
    case 'n': fputs(path, out); break;
    case 'i': fprintf(out, "%llx", (unsigned long long)st->st_dev); break;
    case 'l': fprintf(out, "%lu", (unsigned long)sv->f_namemax); break;
    case 't': fputs("0", out); break;
    case 'T': fputs("unknown", out); break;
    case 'b': fprintf(out, "%llu", (unsigned long long)sv->f_blocks); break;
    case 'f': fprintf(out, "%llu", (unsigned long long)sv->f_bfree); break;
    case 'a': fprintf(out, "%llu", (unsigned long long)sv->f_bavail); break;
    case 's': fprintf(out, "%llu", (unsigned long long)sv->f_bsize); break;
    case 'S': fprintf(out, "%llu", frsize); break;
    case 'c': fprintf(out, "%llu", (unsigned long long)sv->f_files); break;
    case 'd': fprintf(out, "%llu", (unsigned long long)sv->f_ffree); break;
    case '%': fputc('%', out); break;
    default: fputc('%', out); fputc(spec, out); break;
    }
}

static void stat_fs_print_format(FILE *out, const char *fmt, const char *path,
                                 const struct statvfs *sv, const struct stat *st,
                                 int escapes, int *last_nl)
{
    for (const char *p = fmt; *p; p++) {
        if (*p == '\\' && escapes) {
            p++;
            switch (*p) {
            case 'n': fputc('\n', out); *last_nl = 1; break;
            case 't': fputc('\t', out); *last_nl = 0; break;
            case 'r': fputc('\r', out); *last_nl = 0; break;
            case '\\': fputc('\\', out); *last_nl = 0; break;
            case '"': fputc('"', out); *last_nl = 0; break;
            case '\0': return;
            default: fputc('\\', out); fputc(*p, out); *last_nl = 0; break;
            }
        } else if (*p == '%') {
            p++;
            if (!*p) { fputc('%', out); *last_nl = 0; break; }
            stat_fs_emit(out, *p, path, sv, st, last_nl);
        } else {
            fputc(*p, out);
            *last_nl = (*p == '\n');
        }
    }
}

static void stat_emit_spec(FILE *out, char spec, const char *path, const struct stat *st,
                           int *last_nl)
{
    char tmp[256];
    switch (spec) {
    case 'n': fputs(path, out); *last_nl = 0; break;
    case 'N':
        if (S_ISLNK(st->st_mode)) {
            char target[1024];
            ssize_t n = readlink(path, target, sizeof(target) - 1);
            if (n > 0) {
                target[n] = '\0';
                fprintf(out, "'%s' -> '%s'", path, target);
            } else {
                fprintf(out, "'%s'", path);
            }
        } else {
            fprintf(out, "'%s'", path);
        }
        *last_nl = 0;
        break;
    case 's': fprintf(out, "%llu", (unsigned long long)st->st_size); *last_nl = 0; break;
    case 'b': fprintf(out, "%llu", (unsigned long long)st->st_blocks); *last_nl = 0; break;
    case 'B': fputs("512", out); *last_nl = 0; break;
    case 'f': fprintf(out, "%x", (unsigned)st->st_mode); *last_nl = 0; break;
    case 'a': fprintf(out, "%o", (unsigned)(st->st_mode & 07777)); *last_nl = 0; break;
    case 'A': {
        char m[11];
        stat_mode_string(st->st_mode, m);
        fputs(m, out);
        *last_nl = 0;
        break;
    }
    case 'u': fprintf(out, "%llu", (unsigned long long)st->st_uid); *last_nl = 0; break;
    case 'g': fprintf(out, "%llu", (unsigned long long)st->st_gid); *last_nl = 0; break;
    case 'U': {
        struct passwd *pw = getpwuid(st->st_uid);
        if (pw && pw->pw_name) fputs(pw->pw_name, out);
        else fprintf(out, "%llu", (unsigned long long)st->st_uid);
        *last_nl = 0;
        break;
    }
    case 'G': {
        struct group *gr = getgrgid(st->st_gid);
        if (gr && gr->gr_name) fputs(gr->gr_name, out);
        else fprintf(out, "%llu", (unsigned long long)st->st_gid);
        *last_nl = 0;
        break;
    }
    case 'h': fprintf(out, "%llu", (unsigned long long)st->st_nlink); *last_nl = 0; break;
    case 'F': fputs(stat_type_word(st->st_mode, st), out); *last_nl = 0; break;
    case 'y': stat_time_string(st->st_mtime, tmp, sizeof(tmp)); fputs(tmp, out); *last_nl = 0; break;
    case 'Y': fprintf(out, "%lld", (long long)st->st_mtime); *last_nl = 0; break;
    case 'x': stat_time_string(st->st_atime, tmp, sizeof(tmp)); fputs(tmp, out); *last_nl = 0; break;
    case 'X': fprintf(out, "%lld", (long long)st->st_atime); *last_nl = 0; break;
    case 'z': stat_time_string(st->st_ctime, tmp, sizeof(tmp)); fputs(tmp, out); *last_nl = 0; break;
    case 'Z': fprintf(out, "%lld", (long long)st->st_ctime); *last_nl = 0; break;
    case 'd': fprintf(out, "%llu", (unsigned long long)st->st_dev); *last_nl = 0; break;
    case 'D': fprintf(out, "%llx", (unsigned long long)st->st_dev); *last_nl = 0; break;
    case 'i': fprintf(out, "%llu", (unsigned long long)st->st_ino); *last_nl = 0; break;
    case '%': fputc('%', out); *last_nl = 0; break;
    default:
        fputc('%', out);
        fputc(spec, out);
        *last_nl = 0;
        break;
    }
}

static void stat_print_format(FILE *out, const char *fmt, const char *path, const struct stat *st,
                              int escapes, int *last_nl)
{
    for (const char *p = fmt; *p; p++) {
        if (*p == '\\' && escapes) {
            p++;
            switch (*p) {
            case 'n': fputc('\n', out); *last_nl = 1; break;
            case 't': fputc('\t', out); *last_nl = 0; break;
            case 'r': fputc('\r', out); *last_nl = 0; break;
            case '\\': fputc('\\', out); *last_nl = 0; break;
            case '"': fputc('"', out); *last_nl = 0; break;
            case 'a': fputc('\a', out); *last_nl = 0; break;
            case 'b': fputc('\b', out); *last_nl = 0; break;
            case 'f': fputc('\f', out); *last_nl = 0; break;
            case 'v': fputc('\v', out); *last_nl = 0; break;
            case '0': fputc('\0', out); *last_nl = 0; break;
            case '\0': return;
            default: fputc('\\', out); fputc(*p, out); *last_nl = 0; break;
            }
        } else if (*p == '%') {
            p++;
            if (!*p) { fputc('%', out); *last_nl = 0; break; }
            stat_emit_spec(out, *p, path, st, last_nl);
        } else {
            fputc(*p, out);
            *last_nl = (*p == '\n');
        }
    }
}

static void stat_default(const char *path, const struct stat *st)
{
    char mode[11];
    char at[80], mt[80], ct[80];
    stat_mode_string(st->st_mode, mode);
    stat_time_string(st->st_atime, at, sizeof(at));
    stat_time_string(st->st_mtime, mt, sizeof(mt));
    stat_time_string(st->st_ctime, ct, sizeof(ct));
    printf("  File: '%s'\n", path);
    printf("  Size: %-12llu Blocks: %-10llu IO Block: 4096   %s\n",
           (unsigned long long)st->st_size, (unsigned long long)st->st_blocks,
           stat_type_word(st->st_mode, st));
    printf("Device: %llu  Inode: %llu  Links: %llu\n",
           (unsigned long long)st->st_dev, (unsigned long long)st->st_ino,
           (unsigned long long)st->st_nlink);
    printf("Access: (%04o/%s)  Uid: ( %llu)   Gid: ( %llu)\n",
           (unsigned)(st->st_mode & 07777), mode, (unsigned long long)st->st_uid,
           (unsigned long long)st->st_gid);
    printf("Access: %s\nModify: %s\nChange: %s\n", at, mt, ct);
}

int pb_stat(int argc, char **argv, const char *name)
{
    (void)name;
    const char *fmt = NULL;
    int printf_mode = 0, deref = 0, nfiles = 0, fs_mode = 0;
    char **files = (char **)malloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1));
    if (!files) { pb_err("out of memory"); return 1; }
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { stat_usage(); free(files); return 0; }
        if (!strcmp(a, "--")) {
            for (i++; i < argc; i++) files[nfiles++] = argv[i];
            break;
        }
        if (!strcmp(a, "-c") || !strcmp(a, "--format") || !strncmp(a, "--format=", 9)) {
            if (!strcmp(a, "--format=")) fmt = a + 9;
            else if (a[2] == '=') fmt = a + 9;
            else if (!strcmp(a, "--format") || !strcmp(a, "-c")) {
                if (i + 1 >= argc) { pb_err("%s needs a format", a); free(files); return 1; }
                fmt = argv[++i];
            } else { pb_err("unsupported option %s", a); free(files); return 1; }
            printf_mode = 0;
            continue;
        }
        if (!strncmp(a, "--printf=", 9)) { fmt = a + 9; printf_mode = 1; continue; }
        if (!strcmp(a, "--printf")) {
            if (i + 1 >= argc) { pb_err("--printf needs a format"); free(files); return 1; }
            fmt = argv[++i];
            printf_mode = 1;
            continue;
        }
        if (!strcmp(a, "-L") || !strcmp(a, "--dereference")) { deref = 1; continue; }
        if (!strcmp(a, "-f") || !strcmp(a, "--file-system")) { fs_mode = 1; continue; }
        if (a[0] == '-' && a[1]) { pb_err("unsupported option %s", a); free(files); return 1; }
        files[nfiles++] = a;
    }
    if (nfiles == 0) {
        pb_err("missing file operand");
        free(files);
        return 1;
    }
    int rc = 0;
    for (int k = 0; k < nfiles; k++) {
        struct stat st;
        int ok = deref ? stat(files[k], &st) : lstat(files[k], &st);
        if (ok != 0) {
            pb_err("%s: %s", files[k], strerror(errno));
            rc = 1;
            continue;
        }
        if (fs_mode) {
            struct statvfs sv;
            if (statvfs(files[k], &sv) != 0) {
                pb_err("%s: %s", files[k], strerror(errno));
                rc = 1;
                continue;
            }
            if (fmt) {
                int last_nl = 1;
                stat_fs_print_format(stdout, fmt, files[k], &sv, &st, printf_mode, &last_nl);
                if (!printf_mode && !last_nl) fputc('\n', stdout);
            } else {
                if (k > 0) fputc('\n', stdout);
                stat_fs_default(files[k], &sv, &st);
            }
            continue;
        }
        if (fmt) {
            int last_nl = 1;
            stat_print_format(stdout, fmt, files[k], &st, printf_mode, &last_nl);
            if (!printf_mode && !last_nl) fputc('\n', stdout);
        } else {
            if (k > 0) fputc('\n', stdout);
            stat_default(files[k], &st);
        }
    }
    free(files);
    return rc;
}

/* ================================================================== */
/* du                                                                 */
/* ================================================================== */

typedef struct {
    int all, summary, human, bytes, total_line, maxdepth;
    int had_error;
} DuOpts;

static void du_human(unsigned long long n, char *out, size_t cap)
{
    static const char units[] = "BKMGTPE";
    if (n < 1024) { snprintf(out, cap, "%llu", n); return; }
    double v = (double)n;
    int u = 0;
    while (v >= 1024.0 && u < (int)sizeof(units) - 1) { v /= 1024.0; u++; }
    if (v < 10.0) snprintf(out, cap, "%.1f%c", v, units[u]);
    else snprintf(out, cap, "%.0f%c", v, units[u]);
}

static void du_print(unsigned long long bytes, const char *path, const DuOpts *o)
{
    char buf[64];
    if (o->bytes) snprintf(buf, sizeof(buf), "%llu", bytes);
    else {
        unsigned long long kb = (bytes + 1023ULL) / 1024ULL;
        if (o->human) du_human(kb * 1024ULL, buf, sizeof(buf));
        else snprintf(buf, sizeof(buf), "%llu", kb);
    }
    printf("%s\t%s\n", buf, path);
}

static int du_cmp_names(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static unsigned long long du_walk(const char *path, int depth, DuOpts *o, int is_root)
{
    struct stat st;
    if (lstat(path, &st) != 0) {
        pb_err("%s: %s", path, strerror(errno));
        o->had_error = 1;
        return 0;
    }
    unsigned long long self = 0;
    if (o->bytes) self = (unsigned long long)st.st_size;
    else {
        unsigned long long blocks = (unsigned long long)st.st_blocks;
        self = blocks * 512ULL;
    }
    /* GNU du -b/--apparent-size reports directory entries as 0 bytes. */
    if (S_ISDIR(st.st_mode) && o->bytes) self = 0;
    if (!S_ISDIR(st.st_mode)) {
        if (is_root || (o->all && !o->summary)) {
            if (o->maxdepth < 0 || depth <= o->maxdepth) du_print(self, path, o);
        }
        return self;
    }
    unsigned long long total = self;
    DIR *d = opendir(path);
    if (!d) {
        pb_err("%s: %s", path, strerror(errno));
        o->had_error = 1;
    } else {
        char **names = NULL;
        int nn = 0, nc = 0;
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            if (nn == nc) {
                int ncap = nc ? nc * 2 : 16;
                char **na = (char **)realloc(names, sizeof(char *) * (size_t)ncap);
                if (!na) break;
                names = na; nc = ncap;
            }
            names[nn++] = pb_xstrdup(de->d_name);
        }
        closedir(d);
        qsort(names, (size_t)nn, sizeof(char *), du_cmp_names);
        for (int i = 0; i < nn; i++) {
            size_t plen = strlen(path) + strlen(names[i]) + 2;
            char *child = (char *)malloc(plen);
            if (!child) { pb_err("out of memory"); free(names[i]); continue; }
            if (!strcmp(path, "/")) snprintf(child, plen, "/%s", names[i]);
            else snprintf(child, plen, "%s/%s", path, names[i]);
            total += du_walk(child, depth + 1, o, 0);
            free(child);
            free(names[i]);
        }
        free(names);
    }
    if (is_root || !o->summary) {
        if (o->maxdepth < 0 || depth <= o->maxdepth) du_print(total, path, o);
    }
    return total;
}

static void du_usage(void)
{
    printf("du - estimate file space usage\n"
           "Usage: du [OPTION...] [FILE...]\n"
           "  -a, --all             include files as well as directories\n"
           "  -s, --summarize       display only a total for each argument\n"
           "  -h, --human-readable  print human-readable sizes\n"
           "  -b, --bytes           apparent size in bytes instead of 1K blocks\n"
           "  -k                    use 1K blocks (default)\n"
           "  -c, --total           produce a grand total\n"
           "  -d N, --max-depth=N   print entries at depth <= N\n"
           "  -L                    (not supported: symlinks are never followed)\n"
           "Symlinks are not followed; hard links are counted per path, not once.\n");
}

int pb_du(int argc, char **argv, const char *name)
{
    (void)name;
    DuOpts o;
    memset(&o, 0, sizeof(o));
    o.maxdepth = -1;
    int npaths = 0;
    char **paths = (char **)malloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1));
    if (!paths) { pb_err("out of memory"); return 1; }
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { du_usage(); free(paths); return 0; }
        if (!strcmp(a, "--")) {
            for (i++; i < argc; i++) paths[npaths++] = argv[i];
            break;
        }
        if (a[0] == '-' && a[1] == '-') {
            if (!strcmp(a, "--all")) o.all = 1;
            else if (!strcmp(a, "--summarize")) o.summary = 1;
            else if (!strcmp(a, "--human-readable")) o.human = 1;
            else if (!strcmp(a, "--bytes")) o.bytes = 1;
            else if (!strcmp(a, "--total")) o.total_line = 1;
            else if (!strncmp(a, "--max-depth=", 12)) {
                long long d = 0;
                if (pb_parse_ll(a + 12, &d) != 0 || d < 0) { pb_err("invalid --max-depth"); free(paths); return 1; }
                o.maxdepth = (int)d;
            } else { pb_err("unsupported option %s", a); free(paths); return 1; }
            continue;
        }
        if (a[0] == '-' && a[1]) {
            for (size_t k = 1; a[k]; k++) {
                if (a[k] == 'a') o.all = 1;
                else if (a[k] == 's') o.summary = 1;
                else if (a[k] == 'h') o.human = 1;
                else if (a[k] == 'b') o.bytes = 1;
                else if (a[k] == 'k') { /* default */ }
                else if (a[k] == 'c') o.total_line = 1;
                else if (a[k] == 'd') {
                    const char *v;
                    if (a[k + 1]) v = a + k + 1;
                    else if (i + 1 < argc) v = argv[++i];
                    else { pb_err("-d needs a depth"); free(paths); return 1; }
                    long long d = 0;
                    if (pb_parse_ll(v, &d) != 0 || d < 0) { pb_err("invalid depth"); free(paths); return 1; }
                    o.maxdepth = (int)d;
                    break;
                } else { pb_err("unsupported option -%c", a[k]); free(paths); return 1; }
            }
            continue;
        }
        paths[npaths++] = a;
    }
    if (o.summary && o.all) o.all = 0;
    if (npaths == 0) paths[npaths++] = ".";
    unsigned long long grand = 0;
    for (int i = 0; i < npaths; i++) grand += du_walk(paths[i], 0, &o, 1);
    if (o.total_line) du_print(grand, "total", &o);
    free(paths);
    return o.had_error ? 1 : 0;
}

/* ================================================================== */
/* diff                                                               */
/* ================================================================== */

static void diff_usage(void)
{
    printf("diff - compare two files line by line\n"
           "Usage: diff [OPTION...] FILE1 FILE2\n"
           "  -u, --unified[=N]   unified output (default context 3)\n"
           "  -U N                unified output with N context lines\n"
           "  -q, --brief         report only whether files differ\n"
           "  -r, --recursive    recursively compare directories, reporting only-in\n"
           "                     entries and per-file differences\n"
           "  -w, --ignore-all-space / -b, --ignore-space-change\n"
           "  --help              this help\n"
           "Normal (default) and unified output, binary detection and LF-normalized\n"
           "text comparison and recursive directory comparison are provided. Subset:\n"
           "no -c, -i, side-by-side, color or patch application.\n");
}

static void diff_print_file_line(FILE *out, const char *prefix, const DFile *f, int idx)
{
    if (idx < 0 || idx >= f->nlines) return;
    fputs(prefix, out);
    if (f->lines[idx].len > 0) fwrite(f->lines[idx].ptr, 1, (size_t)f->lines[idx].len, out);
    fputc('\n', out);
    if (idx == f->nlines - 1 && !f->ends_nl) fputs("\\ No newline at end of file\n", out);
}

static void diff_normal_range(char *buf, size_t cap, int pos, int count, int zero_ok)
{
    if (count == 0) {
        snprintf(buf, cap, "%d", zero_ok ? pos : pos + 1);
    } else if (count == 1) {
        snprintf(buf, cap, "%d", pos + 1);
    } else {
        snprintf(buf, cap, "%d,%d", pos + 1, pos + count);
    }
}

static void diff_unified_range(char *buf, size_t cap, int pos, int count)
{
    if (count == 0) snprintf(buf, cap, "%d,0", pos);
    else if (count == 1) snprintf(buf, cap, "%d", pos + 1);
    else snprintf(buf, cap, "%d,%d", pos + 1, count);
}

static void diff_normal(const DResult *res, FILE *out)
{
    int n = res->nrows;
    int left_pos = 0, right_pos = 0;
    for (int i = 0; i < n;) {
        if (res->rows[i].kind == DROW_EQUAL) {
            if (res->rows[i].left_line >= 0) left_pos++;
            if (res->rows[i].right_line >= 0) right_pos++;
            i++;
            continue;
        }
        int start = i;
        while (i < n && res->rows[i].kind != DROW_EQUAL) i++;
        int lc = 0, rc = 0;
        for (int k = start; k < i; k++) {
            if (res->rows[k].left_line >= 0) lc++;
            if (res->rows[k].right_line >= 0) rc++;
        }
        char lr[64] = "", rr[64] = "";
        if (lc == 0) {
            diff_normal_range(lr, sizeof(lr), left_pos, 0, 1);
            diff_normal_range(rr, sizeof(rr), right_pos, rc, 0);
            fprintf(out, "%sa%s\n", lr, rr);
        } else if (rc == 0) {
            diff_normal_range(lr, sizeof(lr), left_pos, lc, 0);
            diff_normal_range(rr, sizeof(rr), right_pos, 0, 1);
            fprintf(out, "%sd%s\n", lr, rr);
        } else {
            diff_normal_range(lr, sizeof(lr), left_pos, lc, 0);
            diff_normal_range(rr, sizeof(rr), right_pos, rc, 0);
            fprintf(out, "%sc%s\n", lr, rr);
        }
        for (int k = start; k < i; k++)
            if (res->rows[k].left_line >= 0)
                diff_print_file_line(out, "< ", &res->left, res->rows[k].left_line);
        if (lc > 0 && rc > 0) fputs("---\n", out);
        for (int k = start; k < i; k++)
            if (res->rows[k].right_line >= 0)
                diff_print_file_line(out, "> ", &res->right, res->rows[k].right_line);
        left_pos += lc;
        right_pos += rc;
    }
}

static void diff_unified(const DResult *res, FILE *out, int context, const char *left_name,
                         const char *right_name)
{
    int n = res->nrows;
    int *changed = NULL;
    int nchanged = 0, cchanged = 0;
    for (int i = 0; i < n; i++) {
        if (res->rows[i].kind == DROW_EQUAL) continue;
        if (nchanged == cchanged) {
            int ncap = cchanged ? cchanged * 2 : 16;
            int *nc = (int *)realloc(changed, sizeof(int) * (size_t)ncap);
            if (!nc) break;
            changed = nc; cchanged = ncap;
        }
        changed[nchanged++] = i;
    }
    if (nchanged == 0) { free(changed); return; }
    fprintf(out, "--- %s\n+++ %s\n", left_name ? left_name : "", right_name ? right_name : "");
    int k = 0;
    while (k < nchanged) {
        int first = changed[k];
        int last = changed[k];
        while (k + 1 < nchanged && changed[k + 1] - last - 1 <= 2 * context) {
            last = changed[++k];
        }
        k++;
        int hs = first - context;
        if (hs < 0) hs = 0;
        int he = last + context;
        if (he >= n) he = n - 1;
        int lpos = 0, rpos = 0, lc = 0, rc = 0;
        for (int i = 0; i < n; i++) {
            if (res->rows[i].left_line >= 0 && i < hs) lpos++;
            if (res->rows[i].right_line >= 0 && i < hs) rpos++;
        }
        for (int i = hs; i <= he; i++) {
            if (res->rows[i].left_line >= 0) lc++;
            if (res->rows[i].right_line >= 0) rc++;
        }
        char lr[64], rr[64];
        diff_unified_range(lr, sizeof(lr), lpos, lc);
        diff_unified_range(rr, sizeof(rr), rpos, rc);
        fprintf(out, "@@ -%s +%s @@\n", lr, rr);
        for (int i = hs; i <= he; i++) {
            const DRow *row = &res->rows[i];
            switch (row->kind) {
            case DROW_EQUAL:
                diff_print_file_line(out, " ", &res->left, row->left_line);
                break;
            case DROW_DELETE:
                diff_print_file_line(out, "-", &res->left, row->left_line);
                break;
            case DROW_INSERT:
                diff_print_file_line(out, "+", &res->right, row->right_line);
                break;
            case DROW_CHANGE:
                diff_print_file_line(out, "-", &res->left, row->left_line);
                diff_print_file_line(out, "+", &res->right, row->right_line);
                break;
            }
        }
    }
    free(changed);
}

static int diff_files(const char *left, const char *right, int unified, int context,
                      int brief, int ignore_ws, int recursive_header)
{
    DResult res;
    memset(&res, 0, sizeof(res));
    dfile_init(&res.left);
    dfile_init(&res.right);
    char err[512] = "";
    if (dfile_load(left, &res.left, err, sizeof(err)) != 0) {
        pb_err("%s: %s", left, err[0] ? err : "cannot read file");
        diff_result_free(&res);
        return 2;
    }
    if (dfile_load(right, &res.right, err, sizeof(err)) != 0) {
        pb_err("%s: %s", right, err[0] ? err : "cannot read file");
        diff_result_free(&res);
        return 2;
    }
    if (diff_compute(&res, ignore_ws, err, sizeof(err)) != 0) {
        pb_err("%s", err[0] ? err : "diff failed");
        diff_result_free(&res);
        return 2;
    }
    int differs = !res.identical;
    if (differs && recursive_header && !brief) {
        printf("diff -r%s %s %s\n", unified ? " -u" : "", left, right);
    }
    if (!differs) {
        diff_result_free(&res);
        return 0;
    }
    if (brief) printf("Files %s and %s differ\n", left, right);
    else if (res.binary) printf("Binary files %s and %s differ\n", left, right);
    else if (unified) diff_unified(&res, stdout, context, left, right);
    else diff_normal(&res, stdout);
    diff_result_free(&res);
    return 1;
}

static int diff_name_cmp(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int diff_list_dir(const char *dir, char ***out, int *count)
{
    *out = NULL;
    *count = 0;
    DIR *d = opendir(dir);
    if (!d) { pb_err("%s: %s", dir, strerror(errno)); return -1; }
    char **v = NULL;
    int n = 0, cap = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (n == cap) {
            int nc = cap ? cap * 2 : 16;
            char **nv = (char **)realloc(v, sizeof(char *) * (size_t)nc);
            if (!nv) { closedir(d); for (int i = 0; i < n; i++) free(v[i]); free(v); pb_err("out of memory"); return -1; }
            v = nv; cap = nc;
        }
        v[n] = pb_xstrdup(de->d_name);
        if (!v[n]) { closedir(d); for (int i = 0; i < n; i++) free(v[i]); free(v); pb_err("out of memory"); return -1; }
        n++;
    }
    closedir(d);
    if (n > 1) qsort(v, (size_t)n, sizeof(char *), diff_name_cmp);
    *out = v;
    *count = n;
    return 0;
}

static char *diff_join(const char *dir, const char *name)
{
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    if (dl == 0 || p[dl - 1] != '/') p[dl++] = '/';
    memcpy(p + dl, name, nl + 1);
    return p;
}

static int diff_directories(const char *left, const char *right, int unified, int context,
                            int brief, int ignore_ws)
{
    char **la = NULL, **lb = NULL;
    int na = 0, nb = 0;
    if (diff_list_dir(left, &la, &na) != 0) return 2;
    if (diff_list_dir(right, &lb, &nb) != 0) {
        for (int i = 0; i < na; i++) free(la[i]);
        free(la);
        return 2;
    }
    int status = 0, i = 0, j = 0;
    while (i < na || j < nb) {
        int cmp;
        if (i >= na) cmp = 1;
        else if (j >= nb) cmp = -1;
        else cmp = strcmp(la[i], lb[j]);
        const char *name = cmp <= 0 ? la[i] : lb[j];
        if (cmp != 0) {
            printf("Only in %s: %s\n", cmp < 0 ? left : right, name);
            if (status == 0) status = 1;
            if (cmp < 0) i++; else j++;
            continue;
        }
        char *pa = diff_join(left, name);
        char *pbpath = diff_join(right, name);
        if (!pa || !pbpath) {
            free(pa); free(pbpath); pb_err("out of memory"); status = 2; break;
        }
        struct stat sa, sb;
        int ea = stat(pa, &sa) == 0, eb = stat(pbpath, &sb) == 0;
        int da = ea && S_ISDIR(sa.st_mode), db = eb && S_ISDIR(sb.st_mode);
        int rc;
        if (da && db) {
            rc = diff_directories(pa, pbpath, unified, context, brief, ignore_ws);
        } else if (da != db) {
            if (da) printf("File %s is a directory while file %s is not a directory\n", pa, pbpath);
            else printf("File %s is not a directory while file %s is a directory\n", pa, pbpath);
            rc = 1;
        } else {
            rc = diff_files(pa, pbpath, unified, context, brief, ignore_ws, 1);
        }
        free(pa); free(pbpath);
        if (rc == 2) status = 2;
        else if (rc == 1 && status == 0) status = 1;
        i++; j++;
        if (status == 2) break;
    }
    for (int k = 0; k < na; k++) free(la[k]);
    for (int k = 0; k < nb; k++) free(lb[k]);
    free(la); free(lb);
    return status;
}

int pb_diff(int argc, char **argv, const char *name)
{
    (void)name;
    int unified = 0, context = 3, brief = 0, ignore_ws = 0, recursive = 0;
    char *files[2] = { NULL, NULL };
    int nfiles = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { diff_usage(); return 0; }
        if (!strcmp(a, "--")) {
            for (i++; i < argc; i++) {
                if (nfiles >= 2) { pb_err("only two files are supported"); return 2; }
                files[nfiles++] = argv[i];
            }
            break;
        }
        /* Clustered short flags such as -ru, -rq, -rw, -rbu. */
        if (a[0] == '-' && a[1] && a[1] != '-' && a[2]) {
            int ok = 1;
            for (const char *q = a + 1; *q; q++) {
                if (*q == 'r') recursive = 1;
                else if (*q == 'u') { unified = 1; context = 3; }
                else if (*q == 'q') brief = 1;
                else if (*q == 'w' || *q == 'b') ignore_ws = 1;
                else { ok = 0; break; }
            }
            if (ok) continue;
            /* Let -U3 and other dedicated options below handle/report. */
        }
        if (!strcmp(a, "-u") || !strcmp(a, "--unified")) { unified = 1; context = 3; continue; }
        if (!strncmp(a, "-U", 2) || !strncmp(a, "--unified=", 10)) {
            const char *v = NULL;
            if (a[1] == 'U') {
                if (a[2]) v = a + 2;
                else if (i + 1 < argc) v = argv[++i];
            } else v = a + 10;
            long long n = -1;
            if (!v || pb_parse_ll(v, &n) != 0 || n < 0)
                { pb_err("invalid context count"); return 2; }
            unified = 1;
            context = (int)n;
            continue;
        }
        if (!strcmp(a, "-q") || !strcmp(a, "--brief")) { brief = 1; continue; }
        if (!strcmp(a, "-r") || !strcmp(a, "--recursive")) { recursive = 1; continue; }
        if (!strcmp(a, "-w") || !strcmp(a, "--ignore-all-space") ||
            !strcmp(a, "-b") || !strcmp(a, "--ignore-space-change")) {
            ignore_ws = 1;
            continue;
        }
        if (a[0] == '-' && a[1]) { pb_err("unsupported or unknown option %s", a); return 2; }
        if (nfiles >= 2) { pb_err("only two files are supported"); return 2; }
        files[nfiles++] = a;
    }
    if (nfiles != 2) { pb_err("exactly two files are required"); return 2; }
    struct stat st1, st2;
    int da = stat(files[0], &st1) == 0 && S_ISDIR(st1.st_mode);
    int db = stat(files[1], &st2) == 0 && S_ISDIR(st2.st_mode);
    if (da || db) {
        if (da != db) {
            pb_err("cannot compare a directory with a non-directory%s", recursive ? "" : " (use -r for directories)");
            return 2;
        }
        if (!recursive) {
            pb_err("directory comparison needs -r; use diff -r DIR1 DIR2 or the diffpretty GUI");
            return 2;
        }
        return diff_directories(files[0], files[1], unified, context, brief, ignore_ws);
    }
    return diff_files(files[0], files[1], unified, context, brief, ignore_ws, 0);
}
