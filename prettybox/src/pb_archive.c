/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_archive.c - prettybox v2 gzip/gunzip/zcat, tar, zip and unzip applets.
 * Reuses shrinkpretty's original Apache-2.0 archive/deflate engine
 * (shrinkpretty/src/archive.c and deflate.c). */
#include "pb.h"
#include "archive.h"
#include "deflate.h"
#include "search.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

static int arc_ci_suffix(const char *s, const char *suf)
{
    size_t n = strlen(s), m = strlen(suf);
    if (n < m) return 0;
    s += n - m;
    for (size_t i = 0; i < m; i++)
        if (tolower((unsigned char)s[i]) != tolower((unsigned char)suf[i])) return 0;
    return 1;
}

static void arc_print_last_log(FILE *out, ArchiveResult *res)
{
    if (!res || !res->log || !res->log_len) return;
    size_t end = res->log_len;
    while (end > 0 && (res->log[end - 1] == '\n' || res->log[end - 1] == '\r')) end--;
    size_t start = end;
    while (start > 0 && res->log[start - 1] != '\n') start--;
    fwrite(res->log + start, 1, end - start, out);
    fputc('\n', out);
}

static int arc_read_path(const char *path, uint8_t **data, size_t *len)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    size_t n = 0;
    char *p = pb_read_limit(fp, 0, &n);
    int e = errno;
    fclose(fp);
    if (!p) { errno = e; return -1; }
    *data = (uint8_t *)p;
    *len = n;
    return 0;
}

static int arc_write_path(const char *path, const uint8_t *data, size_t len)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    int ok = pb_write_all(fp, data, len) == 0;
    if (fclose(fp) != 0) ok = 0;
    if (!ok) remove(path);
    return ok ? 0 : -1;
}

static int arc_path_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

/* ================================================================== */
/* gzip / gunzip / zcat                                               */
/* ================================================================== */

static void gzip_usage(const char *name)
{
    printf("%s - compress or expand files (gzip format; from-scratch deflate)\n"
           "Usage: %s [-cdfkftqv123456789] [-S SUF] [-rl] [FILE...]\n"
           "  -c, --stdout       write output to standard output and keep input files\n"
           "  -d, --decompress   decompress (gunzip defaults to this)\n"
           "  -k, --keep         keep original files when writing FILE.gz / FILE\n"
           "  -f, --force        overwrite existing output files\n"
           "  -t, --test         test compressed data integrity\n"
           "  -q, --quiet        suppress non-error messages\n"
           "  -l, --list         list compressed size, uncompressed size, ratio and name\n"
           "  -r, --recursive    recurse into directories (regular files only)\n"
           "  -S SUF, --suffix=SUF  compression suffix (default .gz)\n"
           "  -v, --verbose      accepted (no extra diagnostics in this subset)\n"
           "  -1 .. -9           accepted; the built-in fixed-Huffman LZ77 deflater is used\n"
           "No FILE (or FILE '-'): read stdin/write stdout. -d expects a .gz input\n"
           "file (or .tgz -> .tar); concatenated gzip members are supported.\n"
           "Subset: no original-name/mtime header fields and no external pack programs.\n", name, name);
}

typedef struct {
    int decompress, to_stdout, keep, force, test, quiet, verbose, list, recursive;
    const char *suffix;
} GzipOpts;

static int gzip_transform(const uint8_t *in, size_t inlen, int decompress,
                          uint8_t **out, size_t *outlen, char *err, size_t errcap)
{
    if (decompress) {
        return gzip_decompress(in, inlen, out, outlen, ARCHIVE_MAX_FILE,
                               NULL, 0, err, errcap);
    }
    if (gzip_compress(in, inlen, out, outlen) != 0) {
        snprintf(err, errcap, "out of memory compressing");
        return -1;
    }
    return 0;
}

static int gzip_stdin(const GzipOpts *o)
{
    size_t inlen = 0;
    uint8_t *in = (uint8_t *)pb_read_limit(stdin, 0, &inlen);
    if (!in) { pb_err("read error on standard input"); return 1; }
    uint8_t *out = NULL;
    size_t outlen = 0;
    char err[256] = "";
    if (gzip_transform(in, inlen, o->decompress, &out, &outlen, err, sizeof(err)) != 0) {
        pb_err("%s", err[0] ? err : "invalid compressed data");
        free(in);
        return 1;
    }
    free(in);
    int rc = 0;
    if (!o->test) {
        if (outlen && pb_write_all(stdout, out, outlen) != 0) rc = 1;
        if (rc) pb_err("write error");
    }
    free(out);
    return rc;
}

static int gzip_one(const GzipOpts *o, const char *path)
{
    if (!strcmp(path, "-")) return gzip_stdin(o);
    uint8_t *in = NULL;
    size_t inlen = 0;
    if (arc_read_path(path, &in, &inlen) != 0) {
        pb_err("%s: %s", path, strerror(errno));
        return 1;
    }
    const char *suffix = o->suffix ? o->suffix : ".gz";
    size_t suffix_len = strlen(suffix);
    if (o->list) {
        uint8_t *plain = NULL;
        size_t plain_len = 0;
        char lerr[256] = "";
        if (gzip_decompress(in, inlen, &plain, &plain_len, ARCHIVE_MAX_FILE,
                            NULL, 0, lerr, sizeof(lerr)) != 0) {
            pb_err("%s: %s", path, lerr[0] ? lerr : "not in gzip format");
            free(in);
            return 1;
        }
        free(plain);
        char name[4096];
        size_t n = strlen(path);
        snprintf(name, sizeof(name), "%s", path);
        if (arc_ci_suffix(path, suffix) && n > suffix_len) {
            memcpy(name, path, n - suffix_len);
            name[n - suffix_len] = '\0';
        } else if (!strcmp(suffix, ".gz") && arc_ci_suffix(path, ".tgz") && n > 4) {
            memcpy(name, path, n - 4);
            memcpy(name + n - 4, ".tar", 5);
        }
        double ratio = plain_len ? (1.0 - (double)inlen / (double)plain_len) * 100.0 : 0.0;
        printf("%19llu %18llu %6.1f%% %s\n", (unsigned long long)inlen,
               (unsigned long long)plain_len, ratio, name);
        free(in);
        return 0;
    }
    char outpath[4096];
    outpath[0] = '\0';
    if (!o->to_stdout && !o->test) {
        if (!o->decompress) {
            if (arc_ci_suffix(path, suffix) ||
                (!strcmp(suffix, ".gz") && arc_ci_suffix(path, ".tgz"))) {
                pb_err("%s: already has compression suffix -- unchanged", path);
                free(in);
                return 1;
            }
            if (strlen(path) + suffix_len >= sizeof(outpath)) { pb_err("%s: path too long", path); free(in); return 1; }
            memcpy(outpath, path, strlen(path));
            memcpy(outpath + strlen(path), suffix, suffix_len + 1);
        } else {
            size_t n = strlen(path);
            if (arc_ci_suffix(path, suffix) && n > suffix_len) {
                if (n - suffix_len >= sizeof(outpath)) { pb_err("%s: path too long", path); free(in); return 1; }
                memcpy(outpath, path, n - suffix_len);
                outpath[n - suffix_len] = '\0';
            } else if (strcmp(suffix, ".gz") && arc_ci_suffix(path, ".gz") && n > 3) {
                if (n - 3 >= sizeof(outpath)) { pb_err("%s: path too long", path); free(in); return 1; }
                memcpy(outpath, path, n - 3);
                outpath[n - 3] = '\0';
            } else if (!strcmp(suffix, ".gz") && arc_ci_suffix(path, ".tgz") && n > 4) {
                if (n - 4 + 4 >= sizeof(outpath)) { pb_err("%s: path too long", path); free(in); return 1; }
                memcpy(outpath, path, n - 4);
                memcpy(outpath + n - 4, ".tar", 5);
            } else {
                pb_err("%s: unknown suffix -- ignored", path);
                free(in);
                return 1;
            }
        }
        if (arc_path_exists(outpath) && !o->force) {
            pb_err("%s already exists; not overwritten (use -f)", outpath);
            free(in);
            return 1;
        }
    }
    uint8_t *out = NULL;
    size_t outlen = 0;
    char err[256] = "";
    if (gzip_transform(in, inlen, o->decompress, &out, &outlen, err, sizeof(err)) != 0) {
        pb_err("%s: %s", path, err[0] ? err : "invalid compressed data");
        free(in);
        return 1;
    }
    free(in);
    int rc = 0;
    if (!o->test) {
        if (o->to_stdout) {
            if (outlen && pb_write_all(stdout, out, outlen) != 0) { pb_err("write error"); rc = 1; }
        } else {
            if (arc_write_path(outpath, out, outlen) != 0) {
                pb_err("%s: %s", outpath, strerror(errno));
                rc = 1;
            } else if (!o->keep) {
                if (remove(path) != 0) { pb_err("%s: %s", path, strerror(errno)); rc = 1; }
            }
        }
    }
    free(out);
    (void)o->verbose;
    return rc;
}

static int gzip_entry_is_gz(const GzipOpts *o, const char *path)
{
    const char *suffix = o->suffix ? o->suffix : ".gz";
    return arc_ci_suffix(path, suffix) ||
           (!strcmp(suffix, ".gz") && arc_ci_suffix(path, ".tgz"));
}

static int gzip_walk(const GzipOpts *o, const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) { pb_err("%s: %s", dir, strerror(errno)); return 1; }
    char **names = NULL;
    int n = 0, cap = 0, rc = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (n == cap) {
            int nc = cap ? cap * 2 : 16;
            char **nv = (char **)realloc(names, sizeof(char *) * (size_t)nc);
            if (!nv) { rc = 1; break; }
            names = nv; cap = nc;
        }
        names[n] = pb_xstrdup(de->d_name);
        n++;
    }
    closedir(d);
    for (int i = 0; i < n; i++) {
        size_t dl = strlen(dir), nl = strlen(names[i]);
        char *p = (char *)malloc(dl + nl + 2);
        if (!p) { rc = 1; free(names[i]); continue; }
        memcpy(p, dir, dl);
        if (dl == 0 || p[dl - 1] != '/') p[dl++] = '/';
        memcpy(p + dl, names[i], nl + 1);
        struct stat st;
        if (stat(p, &st) != 0) {
            pb_err("%s: %s", p, strerror(errno));
            rc = 1;
        } else if (S_ISDIR(st.st_mode)) {
            if (gzip_walk(o, p) != 0) rc = 1;
        } else if (S_ISREG(st.st_mode)) {
            int is_gz = gzip_entry_is_gz(o, p);
            /* Recursive compression skips archives, decompression/list skip
               names that are not in the selected archive format. */
            if (o->list) {
                if (is_gz && gzip_one(o, p) != 0) rc = 1;
            } else if (o->decompress) {
                if (is_gz && gzip_one(o, p) != 0) rc = 1;
            } else if (!is_gz) {
                if (gzip_one(o, p) != 0) rc = 1;
            }
        }
        free(p);
        free(names[i]);
    }
    free(names);
    return rc;
}

int pb_gzip(int argc, char **argv, const char *name)
{
    GzipOpts o;
    memset(&o, 0, sizeof(o));
    if (!strcmp(name, "gunzip")) o.decompress = 1;
    else if (!strcmp(name, "zcat")) { o.decompress = 1; o.to_stdout = 1; }
    char **files = (char **)malloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1));
    if (!files) { pb_err("out of memory"); return 1; }
    int nfiles = 0, endopts = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!endopts && !strcmp(a, "--")) { endopts = 1; continue; }
        if (!endopts && a[0] == '-' && a[1] == '-') {
            if (!strcmp(a, "--decompress") || !strcmp(a, "--uncompress")) o.decompress = 1;
            else if (!strcmp(a, "--compress")) o.decompress = 0;
            else if (!strcmp(a, "--stdout") || !strcmp(a, "--to-stdout")) o.to_stdout = 1;
            else if (!strcmp(a, "--keep")) o.keep = 1;
            else if (!strcmp(a, "--force")) o.force = 1;
            else if (!strcmp(a, "--test")) { o.test = 1; o.decompress = 1; }
            else if (!strcmp(a, "--quiet")) o.quiet = 1;
            else if (!strcmp(a, "--verbose")) o.verbose = 1;
            else if (!strcmp(a, "--list")) { o.list = 1; o.decompress = 1; }
            else if (!strcmp(a, "--recursive")) o.recursive = 1;
            else if (!strncmp(a, "--suffix=", 9)) {
                if (!a[9]) { pb_err("--suffix requires a non-empty suffix"); free(files); return 1; }
                o.suffix = a + 9;
            } else if (!strcmp(a, "--suffix")) {
                if (i + 1 >= argc || !argv[i + 1][0]) { pb_err("--suffix requires a non-empty suffix"); free(files); return 1; }
                o.suffix = argv[++i];
            }
            else if (!strcmp(a, "--help")) { gzip_usage(name); free(files); return 0; }
            else { pb_err("unsupported option %s", a); free(files); return 1; }
            continue;
        }
        if (!endopts && a[0] == '-' && a[1]) {
            for (size_t k = 1; a[k]; k++) {
                char c = a[k];
                if (c == 'd') o.decompress = 1;
                else if (c == 'c') o.to_stdout = 1;
                else if (c == 'k') o.keep = 1;
                else if (c == 'f') o.force = 1;
                else if (c == 't') { o.test = 1; o.decompress = 1; }
                else if (c == 'q') o.quiet = 1;
                else if (c == 'v') o.verbose = 1;
                else if (c >= '1' && c <= '9') { /* fixed built-in deflater */ }
                else if (c == 'n') { /* no name/time header fields */ }
                else if (c == 'l') { o.list = 1; o.decompress = 1; }
                else if (c == 'r') o.recursive = 1;
                else if (c == 'S') {
                    const char *v = NULL;
                    if (a[k + 1]) v = a + k + 1;
                    else if (i + 1 < argc) v = argv[++i];
                    if (!v || !v[0]) { pb_err("-S requires a non-empty suffix"); free(files); return 1; }
                    o.suffix = v;
                    break;
                }
                else if (c == 'h') { gzip_usage(name); free(files); return 0; }
                else { pb_err("unsupported option -%c", c); free(files); return 1; }
            }
            continue;
        }
        files[nfiles++] = a;
    }
    (void)o.quiet;
    if (nfiles == 0) {
        int rc = gzip_stdin(&o);
        free(files);
        return rc;
    }
    int rc = 0;
    if (o.list)
        printf("%19s %18s %6s %s\n", "compressed", "uncompressed", "ratio", "uncompressed_name");
    for (int i = 0; i < nfiles; i++) {
        struct stat st;
        if (!strcmp(files[i], "-") || stat(files[i], &st) != 0 || !S_ISDIR(st.st_mode)) {
            if (gzip_one(&o, files[i]) != 0) rc = 1;
        } else if (!o.recursive) {
            pb_err("%s is a directory -- ignored (use -r)", files[i]);
            rc = 1;
        } else if (gzip_walk(&o, files[i]) != 0) {
            rc = 1;
        }
    }
    free(files);
    return rc;
}

/* ================================================================== */
/* tar                                                                */
/* ================================================================== */

static void tar_usage(void)
{
    printf("tar - create, list or extract TAR and TAR.GZ archives\n"
           "Usage: tar -c|-x|-t [-z] [-v] -f ARCHIVE [-C DIR] [FILE...]\n"
           "  -c, --create         create ARCHIVE(.tar, .tar.gz or .tgz) from FILE...\n"
           "  -x, --extract        extract ARCHIVE below DIR (default current directory)\n"
           "  -t, --list           list archive members\n"
           "  -z, --gzip           gzip compression (create name must end .tar.gz/.tgz)\n"
           "  -f ARCHIVE           archive file name (required)\n"
           "  -C DIR               extraction destination directory\n"
           "  -v, --verbose        verbose/member detail where applicable\n"
           "Old-style clusters (tar czf out.tgz dir) and combined -czf are accepted.\n"
           "Subset: no bzip2/xz, no append/update/delete, no --exclude/--files-from,\n"
           "no stdin/stdout archives (-f -), and symlinks/special files are skipped.\n");
}

typedef struct {
    int create, extract, list, verbose, gzip_hint;
    const char *archive;
    const char *destdir;
    char **inputs;
    int ninputs;
} TarOpts;

static int tar_option_cluster(const char *s, TarOpts *o, int *ip, int argc, char **argv)
{
    if (*s == '-') s++;
    for (size_t k = 0; s[k]; k++) {
        char c = s[k];
        if (c == 'c') o->create = 1;
        else if (c == 'x') o->extract = 1;
        else if (c == 't') o->list = 1;
        else if (c == 'z') o->gzip_hint = 1;
        else if (c == 'v') o->verbose = 1;
        else if (c == 'f') {
            if (s[k + 1]) { o->archive = s + k + 1; return 0; }
            if (*ip + 1 >= argc) { pb_err("-f requires an archive name"); return -1; }
            o->archive = argv[++(*ip)];
            return 0;
        } else if (c == 'C') {
            if (s[k + 1]) { o->destdir = s + k + 1; return 0; }
            if (*ip + 1 >= argc) { pb_err("-C requires a directory"); return -1; }
            o->destdir = argv[++(*ip)];
            return 0;
        } else if (c == 'p' || c == 'h' || c == 'k' || c == 'm' || c == 'o' || c == 's' || c == 'w') {
            /* accepted compatibility flags with no effect in this subset */
        } else if (c == 'j' || c == 'J') {
            pb_err("-%c compression is not supported (TAR/TAR.GZ only)", c);
            return -1;
        } else if (c == 'O') {
            pb_err("-O (archive to stdout) is not supported");
            return -1;
        } else {
            pb_err("unsupported tar option -%c", c);
            return -1;
        }
    }
    return 0;
}

int pb_tar(int argc, char **argv, const char *name)
{
    (void)name;
    TarOpts o;
    memset(&o, 0, sizeof(o));
    o.inputs = (char **)malloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1));
    if (!o.inputs) { pb_err("out of memory"); return 1; }
    int endopts = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!endopts && !strcmp(a, "--")) { endopts = 1; continue; }
        if (!endopts && a[0] == '-' && a[1] == '-') {
            if (!strcmp(a, "--create")) o.create = 1;
            else if (!strcmp(a, "--extract") || !strcmp(a, "--get")) o.extract = 1;
            else if (!strcmp(a, "--list")) o.list = 1;
            else if (!strcmp(a, "--gzip") || !strcmp(a, "--gunzip") || !strcmp(a, "--ungzip")) o.gzip_hint = 1;
            else if (!strcmp(a, "--verbose")) o.verbose = 1;
            else if (!strcmp(a, "--file")) {
                if (i + 1 >= argc) { pb_err("--file requires an archive name"); free(o.inputs); return 1; }
                o.archive = argv[++i];
            } else if (!strncmp(a, "--file=", 7)) o.archive = a + 7;
            else if (!strcmp(a, "--directory")) {
                if (i + 1 >= argc) { pb_err("--directory requires a directory"); free(o.inputs); return 1; }
                o.destdir = argv[++i];
            } else if (!strncmp(a, "--directory=", 12)) o.destdir = a + 12;
            else if (!strcmp(a, "--help")) { tar_usage(); free(o.inputs); return 0; }
            else { pb_err("unsupported option %s", a); free(o.inputs); return 1; }
            continue;
        }
        if (!endopts && a[0] == '-' && a[1]) {
            if (tar_option_cluster(a, &o, &i, argc, argv) != 0) { free(o.inputs); return 1; }
            continue;
        }
        /* Old-style option cluster as the first argument: tar czf out.tgz dir */
        if (!endopts && i == 1 && !o.create && !o.extract && !o.list && !o.archive &&
            a[0] && (strchr(a, 'c') || strchr(a, 'x') || strchr(a, 't'))) {
            if (tar_option_cluster(a, &o, &i, argc, argv) != 0) { free(o.inputs); return 1; }
            continue;
        }
        o.inputs[o.ninputs++] = a;
    }
    int modes = o.create + o.extract + o.list;
    if (modes != 1) {
        pb_err("exactly one of -c, -x or -t is required");
        free(o.inputs);
        return 1;
    }
    if (!o.archive || !o.archive[0]) {
        pb_err("-f ARCHIVE is required");
        free(o.inputs);
        return 1;
    }
    int rc = 0;
    if (o.create) {
        if (o.ninputs <= 0) { pb_err("no files or directories specified"); free(o.inputs); return 1; }
        int gz = arc_ci_suffix(o.archive, ".tar.gz") || arc_ci_suffix(o.archive, ".tgz");
        int plain = arc_ci_suffix(o.archive, ".tar");
        if (!gz && !plain) { pb_err("tar archive name must end in .tar, .tar.gz or .tgz"); free(o.inputs); return 1; }
        if (o.gzip_hint && !gz) { pb_err("-z requires a .tar.gz or .tgz archive name"); free(o.inputs); return 1; }
        ArchiveResult res;
        archive_result_init(&res);
        const char *const *ins = (const char *const *)o.inputs;
        if (archive_create(o.archive, ins, o.ninputs, &res) != 0) {
            arc_print_last_log(stderr, &res);
            rc = 1;
        }
        archive_result_free(&res);
    } else if (o.list) {
        Archive arc;
        memset(&arc, 0, sizeof(arc));
        if (archive_open(o.archive, &arc) != 0) {
            pb_err("%s", arc.error[0] ? arc.error : "cannot open archive");
            archive_close(&arc);
            free(o.inputs);
            return 1;
        }
        if (arc.kind != ARCHIVE_TAR && arc.kind != ARCHIVE_TGZ) {
            pb_err("%s is not a TAR or TAR.GZ archive", o.archive);
            archive_close(&arc);
            free(o.inputs);
            return 1;
        }
        for (size_t k = 0; k < arc.nentries; k++) {
            const ArchiveEntry *e = &arc.entries[k];
            if (o.verbose) {
                char tm[64];
                archive_fmt_time(e->mtime, tm, sizeof(tm));
                printf("%04o %8llu %s %s%s\n", (unsigned)(e->mode & 07777),
                       (unsigned long long)e->size, tm, e->name,
                       e->type == ARC_DIR ? "/" : "");
            } else {
                printf("%s%s\n", e->name, e->type == ARC_DIR ? "/" : "");
            }
        }
        archive_close(&arc);
    } else {
        Archive arc;
        memset(&arc, 0, sizeof(arc));
        if (archive_open(o.archive, &arc) != 0) {
            pb_err("%s", arc.error[0] ? arc.error : "cannot open archive");
            archive_close(&arc);
            free(o.inputs);
            return 1;
        }
        if (arc.kind != ARCHIVE_TAR && arc.kind != ARCHIVE_TGZ) {
            pb_err("%s is not a TAR or TAR.GZ archive", o.archive);
            archive_close(&arc);
            free(o.inputs);
            return 1;
        }
        if (o.verbose) {
            for (size_t k = 0; k < arc.nentries; k++)
                printf("%s%s\n", arc.entries[k].name, arc.entries[k].type == ARC_DIR ? "/" : "");
        }
        ArchiveResult res;
        archive_result_init(&res);
        if (archive_extract(&arc, o.destdir ? o.destdir : ".", NULL, &res) != 0 || res.errors > 0) {
            arc_print_last_log(stderr, &res);
            rc = 1;
        }
        archive_result_free(&res);
        archive_close(&arc);
    }
    free(o.inputs);
    return rc;
}

/* ================================================================== */
/* zip / unzip                                                        */
/* ================================================================== */

static void zip_usage(void)
{
    printf("zip - package files into a ZIP archive (store/deflate)\n"
           "Usage: zip [-rq0-9] ARCHIVE.zip FILE...\n"
           "  -r             include directories recursively (also automatic for dir operands)\n"
           "  -q             quiet summary\n"
           "  -0 .. -9       accepted; built-in deflate/store selection is used\n"
           "FILE operands may be files or directories (directories recurse, sorted).\n"
           "Symlinks and special files are skipped. Archive is limited to 512 MB in memory.\n"
           "Subset: no -u update, -d delete, -j junk paths, passwords, encryption or pipes.\n");
}

int pb_zip(int argc, char **argv, const char *name)
{
    (void)name;
    int quiet = 0, endopts = 0, nops = 0;
    char **ops = (char **)malloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1));
    if (!ops) { pb_err("out of memory"); return 1; }
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!endopts && !strcmp(a, "--")) { endopts = 1; continue; }
        if (!endopts && a[0] == '-' && a[1] == '-') {
            if (!strcmp(a, "--recurse-paths")) { /* automatic */ }
            else if (!strcmp(a, "--quiet")) quiet = 1;
            else if (!strcmp(a, "--help")) { zip_usage(); free(ops); return 0; }
            else { pb_err("unsupported option %s", a); free(ops); return 1; }
            continue;
        }
        if (!endopts && a[0] == '-' && a[1]) {
            for (size_t k = 1; a[k]; k++) {
                char c = a[k];
                if (c == 'r') { /* automatic */ }
                else if (c == 'q') quiet = 1;
                else if (c >= '0' && c <= '9') { /* engine chooses deflate/store */ }
                else if (c == 'h') { zip_usage(); free(ops); return 0; }
                else { pb_err("unsupported option -%c", c); free(ops); return 1; }
            }
            continue;
        }
        ops[nops++] = a;
    }
    if (nops < 2) { pb_err("usage: zip [-rq] ARCHIVE.zip FILE..."); free(ops); return 1; }
    const char *archive = ops[0];
    if (!arc_ci_suffix(archive, ".zip")) {
        pb_err("archive name must end in .zip");
        free(ops);
        return 1;
    }
    ArchiveResult res;
    archive_result_init(&res);
    const char *const *ins = (const char *const *)(ops + 1);
    int rc = 0;
    if (archive_create(archive, ins, nops - 1, &res) != 0) {
        arc_print_last_log(stderr, &res);
        rc = 1;
    } else if (!quiet) {
        arc_print_last_log(stdout, &res);
    }
    archive_result_free(&res);
    free(ops);
    return rc;
}

static void unzip_usage(void)
{
    printf("unzip - list or extract a ZIP archive\n"
           "Usage: unzip [-l] [-q] [-o] [-d DIR] ARCHIVE.zip [MEMBER...]\n"
           "  -l             list entries (compact Length / Name columns)\n"
           "  -q             quiet extraction (suppress per-file progress)\n"
           "  -o             overwrite existing files (default; accepted for compatibility)\n"
           "  -d DIR         extract into DIR (created if needed)\n"
           "MEMBER patterns are shell globs matched against full entry names; with\n"
           "no MEMBER all entries are extracted. Unsafe paths (absolute or ..) and\n"
           "non-regular entries are skipped by the shared archive engine.\n"
           "Subset: no encryption/password, -p stdout extraction, -j junk paths or -f freshen.\n");
}

int pb_unzip(int argc, char **argv, const char *name)
{
    (void)name;
    int list = 0, quiet = 0, overwrite = 0, endopts = 0;
    const char *dest = ".";
    const char *archive = NULL;
    char **members = (char **)malloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1));
    if (!members) { pb_err("out of memory"); return 1; }
    int nmembers = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!endopts && !strcmp(a, "--")) { endopts = 1; continue; }
        if (!endopts && a[0] == '-' && a[1] == '-') {
            if (!strcmp(a, "--list")) list = 1;
            else if (!strcmp(a, "--quiet")) quiet = 1;
            else if (!strcmp(a, "--help")) { unzip_usage(); free(members); return 0; }
            else { pb_err("unsupported option %s", a); free(members); return 1; }
            continue;
        }
        if (!endopts && a[0] == '-' && a[1]) {
            for (size_t k = 1; a[k]; k++) {
                char c = a[k];
                if (c == 'l') list = 1;
                else if (c == 'q') quiet = 1;
                else if (c == 'o') overwrite = 1;
                else if (c == 'd') {
                    if (a[k + 1]) { dest = a + k + 1; }
                    else if (i + 1 < argc) dest = argv[++i];
                    else { pb_err("-d requires a directory"); free(members); return 1; }
                    break;
                } else if (c == 'h') { unzip_usage(); free(members); return 0; }
                else { pb_err("unsupported option -%c", c); free(members); return 1; }
            }
            continue;
        }
        if (!archive) archive = a;
        else members[nmembers++] = a;
    }
    (void)overwrite;
    if (!archive) { pb_err("missing ZIP archive operand"); free(members); return 1; }
    Archive arc;
    memset(&arc, 0, sizeof(arc));
    if (archive_open(archive, &arc) != 0) {
        pb_err("%s", arc.error[0] ? arc.error : "cannot open archive");
        archive_close(&arc);
        free(members);
        return 1;
    }
    if (arc.kind != ARCHIVE_ZIP) {
        pb_err("%s is not a ZIP archive", archive);
        archive_close(&arc);
        free(members);
        return 1;
    }
    int rc = 0;
    if (list) {
        if (!quiet) printf("Archive:  %s\n", archive);
        printf("  Length      Name\n");
        printf("---------  ----\n");
        unsigned long long total = 0;
        size_t count = 0;
        for (size_t k = 0; k < arc.nentries; k++) {
            const ArchiveEntry *e = &arc.entries[k];
            printf("%9llu  %s%s\n", (unsigned long long)e->size, e->name,
                   e->type == ARC_DIR ? "/" : "");
            total += e->size;
            count++;
        }
        printf("---------  ----\n");
        printf("%9llu  %llu file%s\n", total, (unsigned long long)count, count == 1 ? "" : "s");
    } else {
        unsigned char *marks = NULL;
        if (nmembers > 0) {
            marks = (unsigned char *)calloc(arc.nentries ? arc.nentries : 1, 1);
            if (!marks) { pb_err("out of memory"); archive_close(&arc); free(members); return 1; }
            for (size_t k = 0; k < arc.nentries; k++) {
                const char *en = arc.entries[k].name;
                for (int m = 0; m < nmembers; m++) {
                    if (se_glob_match(members[m], en, 0)) { marks[k] = 1; break; }
                }
            }
        }
        if (!quiet) {
            printf("Archive:  %s\n", archive);
            for (size_t k = 0; k < arc.nentries; k++) {
                if (marks && !marks[k]) continue;
                printf("  extracting: %s%s\n", arc.entries[k].name,
                       arc.entries[k].type == ARC_DIR ? "/" : "");
            }
        }
        ArchiveResult res;
        archive_result_init(&res);
        if (archive_extract(&arc, dest, marks, &res) != 0 || res.errors > 0) {
            arc_print_last_log(stderr, &res);
            rc = 1;
        }
        archive_result_free(&res);
        free(marks);
    }
    archive_close(&arc);
    free(members);
    return rc;
}
