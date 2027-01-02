/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_df.c - prettybox v2 df: report filesystem usage via statvfs. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "pb.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#ifdef __ANDOC_WINDOWS__
#include <sys/statvfs.h>
#endif

static void df_usage(void)
{
    printf("df - report file system disk space usage\n"
           "Usage: df [-h] [-k] [-P] [-i] [-T] [-a] [-l] [--output=FIELDS] [FILE...]\n"
           "  -h, --human-readable  print sizes in powers of 1024 (K, M, G, ...)\n"
           "  -k                    use 1K blocks (default)\n"
           "  -P                    POSIX output format (accepted; same columns)\n"
           "  -i, --inodes          report inode usage instead of blocks\n"
           "  -T, --print-type      include filesystem type column\n"
           "  -a, --all             with no FILE, list every mounted filesystem (including pseudo);\n"
           "                        on Windows there is no mount table, so uses the current filesystem\n"
           "  -l, --local           with no FILE, list mounted local filesystems (skip network types)\n"
           "  --output=FIELDS       comma-separated: source,fstype,itotal,iused,iavail,ipcent,\n"
           "                        size,used,avail,pcent,file,target\n"
           "With no FILE, reports the filesystem containing the current directory.\n"
           "Each FILE reports the filesystem containing that path (mount point found\n"
           "by walking parents with matching st_dev). -a/-l with no FILE enumerate\n"
           "/proc/self/mounts on Linux; on Windows all types are '-' and -a/-l fall\n"
           "back to the current filesystem. Explicit FILE operands are never filtered.\n");
}

static void df_human(unsigned long long n, char *out, size_t cap);

enum {
    DFF_SOURCE, DFF_FSTYPE, DFF_ITOTAL, DFF_IUSED, DFF_IAVAIL, DFF_IPCENT,
    DFF_SIZE, DFF_USED, DFF_AVAIL, DFF_PCENT, DFF_FILE, DFF_TARGET
};

static int df_field_id(const char *s, size_t n)
{
    static const struct { const char *name; int id; } names[] = {
        {"source", DFF_SOURCE}, {"fstype", DFF_FSTYPE}, {"itotal", DFF_ITOTAL},
        {"iused", DFF_IUSED}, {"iavail", DFF_IAVAIL}, {"ipcent", DFF_IPCENT},
        {"size", DFF_SIZE}, {"used", DFF_USED}, {"avail", DFF_AVAIL},
        {"pcent", DFF_PCENT}, {"file", DFF_FILE}, {"target", DFF_TARGET}
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (strlen(names[i].name) == n && !strncmp(s, names[i].name, n)) return names[i].id;
    return -1;
}

static const char *df_field_header(int f, int human)
{
    switch (f) {
    case DFF_SOURCE: return "Filesystem";
    case DFF_FSTYPE: return "Type";
    case DFF_ITOTAL: return "Inodes";
    case DFF_IUSED: return "IUsed";
    case DFF_IAVAIL: return "IFree";
    case DFF_IPCENT: return "IUse%";
    case DFF_SIZE: return human ? "Size" : "1K-blocks";
    case DFF_USED: return "Used";
    case DFF_AVAIL: return "Avail";
    case DFF_PCENT: return "Use%";
    case DFF_FILE: return "File";
    default: return "Mounted on";
    }
}

static void df_field_value(int f, char *out, size_t cap, const char *path,
                           const char *fs, const char *type, const char *mount,
                           const struct statvfs *sv, int human)
{
    unsigned long long frsize = sv->f_frsize ? (unsigned long long)sv->f_frsize : (unsigned long long)sv->f_bsize;
    unsigned long long total = (unsigned long long)sv->f_blocks * frsize;
    unsigned long long freeb = (unsigned long long)sv->f_bfree * frsize;
    unsigned long long avail = (unsigned long long)sv->f_bavail * frsize;
    unsigned long long used = total > freeb ? total - freeb : 0;
    unsigned long long itotal = (unsigned long long)sv->f_files;
    unsigned long long ifree = (unsigned long long)sv->f_ffree;
    long long iused = (long long)itotal - (long long)ifree;
    unsigned pct = 0, ipct = 0;
    if (used + avail > 0) pct = (unsigned)((used * 100ULL + (used + avail) - 1) / (used + avail));
    if (iused >= 0 && itotal > 0)
        ipct = (unsigned)(((unsigned long long)iused * 100ULL + itotal - 1) / itotal);
    switch (f) {
    case DFF_SOURCE: snprintf(out, cap, "%s", fs); break;
    case DFF_FSTYPE: snprintf(out, cap, "%s", type); break;
    case DFF_ITOTAL:
        if (human) df_human(itotal, out, cap); else snprintf(out, cap, "%llu", itotal);
        break;
    case DFF_IUSED:
        if (human) {
            if (iused < 0) snprintf(out, cap, "-");
            else df_human((unsigned long long)iused, out, cap);
        }
        else snprintf(out, cap, "%lld", iused);
        break;
    case DFF_IAVAIL:
        if (human) df_human(ifree, out, cap); else snprintf(out, cap, "%llu", ifree);
        break;
    case DFF_IPCENT:
        if (itotal == 0 || iused < 0) snprintf(out, cap, "-"); else snprintf(out, cap, "%u%%", ipct);
        break;
    case DFF_SIZE:
        if (human) df_human(total, out, cap); else snprintf(out, cap, "%llu", (total + 1023ULL) / 1024ULL);
        break;
    case DFF_USED:
        if (human) df_human(used, out, cap); else snprintf(out, cap, "%llu", (used + 1023ULL) / 1024ULL);
        break;
    case DFF_AVAIL:
        if (human) df_human(avail, out, cap); else snprintf(out, cap, "%llu", (avail + 1023ULL) / 1024ULL);
        break;
    case DFF_PCENT: snprintf(out, cap, "%u%%", pct); break;
    case DFF_FILE: snprintf(out, cap, "%s", path); break;
    default: snprintf(out, cap, "%s", mount); break;
    }
}

static int df_field_width(int f)
{
    switch (f) {
    case DFF_SOURCE: case DFF_FILE: return 16;
    case DFF_FSTYPE: return 10;
    case DFF_TARGET: return 16;
    case DFF_ITOTAL: case DFF_IUSED: case DFF_IAVAIL: case DFF_SIZE:
    case DFF_USED: case DFF_AVAIL: return 12;
    default: return 6;
    }
}

static int df_field_right(int f)
{
    return f != DFF_SOURCE && f != DFF_FSTYPE && f != DFF_FILE && f != DFF_TARGET;
}

static void df_emit_padded(const char *s, int width, int right)
{
    int len = (int)strlen(s);
    int pad = width > len ? width - len : 0;
    if (right) while (pad-- > 0) putchar(' ');
    fputs(s, stdout);
    if (!right) while (pad-- > 0) putchar(' ');
}

static int df_fs_is_remote(const char *type)
{
    static const char *const remote[] = {
        "nfs", "nfs4", "cifs", "smb3", "smbfs", "sshfs", "fuse.sshfs", "9p",
        "ceph", "glusterfs", "glusterfsd", "davfs", "dav", "afs", "coda",
        "ncpfs", "fuse.rclone", "fuse.s3fs", "fuse.glusterfs", NULL
    };
    for (int i = 0; remote[i]; i++) if (!strcmp(type, remote[i])) return 1;
    if (!strncmp(type, "nfs", 3)) return 1;
    return 0;
}

static void df_human(unsigned long long n, char *out, size_t cap)
{
    static const char units[] = "BKMGTPE";
    if (n < 1024) { snprintf(out, cap, "%llu", n); return; }
    double v = (double)n;
    int u = 0;
    while (v >= 1024.0 && u < (int)sizeof(units) - 1) { v /= 1024.0; u++; }
    if (v < 10.0) snprintf(out, cap, "%.1f%c", v, units[u]);
    else snprintf(out, cap, "%.0f%c", v, units[u]);
}

static int df_is_root(const char *p)
{
    size_t n = strlen(p);
    if (n == 0) return 1;
    if (n == 1 && p[0] == '/') return 1;
    if (n == 3 && p[1] == ':' && p[2] == '/') return 1;
    return 0;
}

/* Parent of a normalized absolute path with forward slashes. */
static void df_parent(const char *path, char *out, size_t cap)
{
    size_t n = strlen(path);
    while (n > 1 && path[n - 1] == '/') n--;
    if (n == 3 && path[1] == ':' && path[2] == '/') { snprintf(out, cap, "%s", path); return; }
    size_t cut = n;
    while (cut > 0 && path[cut - 1] != '/') cut--;
    if (cut == 0) { snprintf(out, cap, "%s", path); return; }
    size_t plen = cut;
    if (plen > 1 && path[plen - 1] == '/') plen--;
    if (plen == 0) { snprintf(out, cap, "/"); return; }
    if (plen == 2 && path[1] == ':') { snprintf(out, cap, "%.2s/", path); return; }
    if (plen >= cap) plen = cap - 1;
    memcpy(out, path, plen);
    out[plen] = '\0';
}

static int df_normalize(const char *path, char *out, size_t cap)
{
    char buf[4096];
    if (!realpath(path, buf)) {
        /* BP/realpath may fail for unusual paths; fall back to the literal. */
        snprintf(out, cap, "%s", path);
        return -1;
    }
    size_t n = strlen(buf);
    if (n >= cap) n = cap - 1;
    for (size_t i = 0; i < n; i++) if (buf[i] == '\\') buf[i] = '/';
    memcpy(out, buf, n);
    out[n] = '\0';
    return 0;
}

static int df_is_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* Find mount point by walking parents while st_dev matches. */
static void df_mountpoint(const char *resolved, char *out, size_t cap)
{
    char cur[4096];
    snprintf(cur, sizeof(cur), "%s", resolved);
    if (cur[0] && !df_is_dir(cur)) {
        /* strip final component for a file path */
        char tmp[4096];
        df_parent(cur, tmp, sizeof(tmp));
        if (strcmp(tmp, cur)) snprintf(cur, sizeof(cur), "%s", tmp);
    }
    for (;;) {
        if (df_is_root(cur)) break;
        char par[4096];
        df_parent(cur, par, sizeof(par));
        if (!strcmp(par, cur)) break;
        struct stat sc, sp;
        if (stat(cur, &sc) != 0 || stat(par, &sp) != 0) break;
        if (sc.st_dev != sp.st_dev) break;
        snprintf(cur, sizeof(cur), "%s", par);
    }
    snprintf(out, cap, "%s", cur);
}

/* Decode /proc/mounts octal escapes such as \040 and \134 in place. */
static void df_unescape(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (r[0] == '\\' && r[1] >= '0' && r[1] <= '7' && r[2] >= '0' && r[2] <= '7' &&
            r[3] >= '0' && r[3] <= '7') {
            *w++ = (char)(((r[1] - '0') << 6) | ((r[2] - '0') << 3) | (r[3] - '0'));
            r += 4;
        } else {
            *w++ = *r++;
        }
    }
    *w = '\0';
}

/* Try /proc/self/mounts to find the device and fstype for a mount point. */
static void df_mount_info(const char *mount, char *fs, size_t fscap, char *type, size_t typecap)
{
    snprintf(fs, fscap, "-");
    snprintf(type, typecap, "-");
    FILE *fp = fopen("/proc/self/mounts", "r");
    if (!fp) return;
    char line[4096];
    size_t best = 0;
    while (fgets(line, sizeof(line), fp)) {
        char dev[1024] = "", mp[2048] = "", ty[128] = "";
        if (sscanf(line, "%1023s %2047s %127s", dev, mp, ty) != 3) continue;
        df_unescape(dev);
        df_unescape(mp);
        df_unescape(ty);
        size_t ml = strlen(mp);
        if (ml == 0 || strncmp(mount, mp, ml) != 0) continue;
        if (mount[ml] != '\0' && mount[ml] != '/' && mp[ml - 1] != '/') continue;
        if (ml >= best) {
            best = ml;
            snprintf(fs, fscap, "%s", dev);
            snprintf(type, typecap, "%s", ty);
        }
    }
    fclose(fp);
}

int pb_df(int argc, char **argv, const char *name)
{
    (void)name;
    int human = 0, inodes = 0, show_type = 0, all = 0, local = 0, custom = 0;
    const char *fields = NULL;
    char **paths = (char **)malloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1));
    if (!paths) { pb_err("out of memory"); return 1; }
    int npaths = 0, endopts = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!endopts && !strcmp(a, "--")) { endopts = 1; continue; }
        if (!endopts && a[0] == '-' && a[1] == '-') {
            if (!strcmp(a, "--human-readable")) human = 1;
            else if (!strcmp(a, "--inodes")) inodes = 1;
            else if (!strcmp(a, "--print-type")) show_type = 1;
            else if (!strcmp(a, "--all")) all = 1;
            else if (!strcmp(a, "--local")) local = 1;
            else if (!strncmp(a, "--output=", 9)) { custom = 1; fields = a + 9; }
            else if (!strcmp(a, "--output")) custom = 1;
            else if (!strcmp(a, "--help")) { df_usage(); free(paths); return 0; }
            else { pb_err("unsupported option %s", a); free(paths); return 1; }
            continue;
        }
        if (!endopts && a[0] == '-' && a[1]) {
            for (size_t k = 1; a[k]; k++) {
                char c = a[k];
                if (c == 'h') human = 1;
                else if (c == 'k') { /* default blocks */ }
                else if (c == 'P') { /* POSIX format */ }
                else if (c == 'i') inodes = 1;
                else if (c == 'T') show_type = 1;
                else if (c == 'a') all = 1;
                else if (c == 'l') local = 1;
                else { pb_err("unsupported option -%c", c); free(paths); return 1; }
            }
            continue;
        }
        paths[npaths++] = a;
    }
    int ids[24], nfields = 0;
    if (custom) {
        const char *src = (fields && fields[0]) ? fields : "source,size,used,avail,pcent,target";
        char *copy = pb_xstrdup(src), *save = NULL;
        for (char *tok = strtok_r(copy, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
            while (*tok == ' ' || *tok == '\t') tok++;
            size_t tl = strlen(tok);
            while (tl && (tok[tl - 1] == ' ' || tok[tl - 1] == '\t')) tok[--tl] = '\0';
            int id = df_field_id(tok, tl);
            if (id < 0) {
                pb_err("unknown output field '%s'", tok);
                free(copy); free(paths); return 1;
            }
            if (nfields >= (int)(sizeof(ids) / sizeof(ids[0]))) {
                pb_err("too many output fields");
                free(copy); free(paths); return 1;
            }
            ids[nfields++] = id;
        }
        free(copy);
        if (nfields == 0) { pb_err("--output needs at least one field"); free(paths); return 1; }
    }
    int paths_owned = 0;
    if (npaths == 0 && (all || local)) {
        FILE *mf = fopen("/proc/self/mounts", "r");
        if (mf) {
            char line[4096];
            while (fgets(line, sizeof(line), mf)) {
                char dev[1024] = "", mp[2048] = "", ty[128] = "";
                if (sscanf(line, "%1023s %2047s %127s", dev, mp, ty) != 3) continue;
                df_unescape(mp);
                df_unescape(ty);
                if (local && df_fs_is_remote(ty)) continue;
                char **grown = (char **)realloc(paths, sizeof(char *) * (size_t)(npaths + 1));
                if (!grown) { pb_err("out of memory"); break; }
                paths = grown;
                paths[npaths] = pb_xstrdup(mp);
                npaths++;
                paths_owned = 1;
            }
            fclose(mf);
        }
    }
    if (npaths == 0) paths[npaths++] = ".";
    if (custom) {
        for (int k = 0; k < nfields; k++) {
            const char *h = df_field_header(ids[k], human);
            int w = df_field_width(ids[k]);
            if (k) putchar(' ');
            df_emit_padded(h, w, df_field_right(ids[k]));
        }
        putchar('\n');
    } else if (inodes) {
        if (show_type)
            printf("%-14s %-12s %10s %10s %10s %5s %s\n", "Filesystem", "Type", "Inodes", "IUsed", "IFree", "IUse%", "Mounted on");
        else
            printf("%-14s %10s %10s %10s %5s %s\n", "Filesystem", "Inodes", "IUsed", "IFree", "IUse%", "Mounted on");
    } else if (show_type) {
        if (human)
            printf("%-14s %-12s %10s %10s %10s %4s %s\n", "Filesystem", "Type", "Size", "Used", "Avail", "Use%", "Mounted on");
        else
            printf("%-14s %-12s %10s %10s %10s %4s %s\n", "Filesystem", "Type", "1K-blocks", "Used", "Available", "Use%", "Mounted on");
    } else if (human)
        printf("%-14s %10s %10s %10s %4s %s\n", "Filesystem", "Size", "Used", "Avail", "Use%", "Mounted on");
    else
        printf("%-14s %10s %10s %10s %4s %s\n", "Filesystem", "1K-blocks", "Used", "Available", "Use%", "Mounted on");
    int rc = 0;
    for (int i = 0; i < npaths; i++) {
        struct statvfs sv;
        if (statvfs(paths[i], &sv) != 0) {
            pb_err("%s: %s", paths[i], strerror(errno));
            rc = 1;
            continue;
        }
        unsigned long long frsize = sv.f_frsize ? (unsigned long long)sv.f_frsize : (unsigned long long)sv.f_bsize;
        unsigned long long total = (unsigned long long)sv.f_blocks * frsize;
        unsigned long long freeb = (unsigned long long)sv.f_bfree * frsize;
        unsigned long long avail = (unsigned long long)sv.f_bavail * frsize;
        unsigned long long used = total > freeb ? total - freeb : 0;
        unsigned pct = 0;
        if (used + avail > 0) pct = (unsigned)((used * 100ULL + (used + avail) - 1) / (used + avail));
        char resolved[4096] = "", mount[4096] = "";
        df_normalize(paths[i], resolved, sizeof(resolved));
        df_mountpoint(resolved, mount, sizeof(mount));
        char fs[1024], type[128];
        df_mount_info(mount, fs, sizeof(fs), type, sizeof(type));
        if (custom) {
            for (int k = 0; k < nfields; k++) {
                char val[4096];
                df_field_value(ids[k], val, sizeof(val), paths[i], fs, type, mount, &sv, human);
                int w = df_field_width(ids[k]);
                if (k) putchar(' ');
                df_emit_padded(val, w, df_field_right(ids[k]));
            }
            putchar('\n');
            continue;
        }
        if (inodes) {
            unsigned long long itotal = (unsigned long long)sv.f_files;
            unsigned long long ifree = (unsigned long long)sv.f_ffree;
            long long iused = (long long)itotal - (long long)ifree;
            char ipct[16] = "-";
            if (iused >= 0 && itotal > 0)
                snprintf(ipct, sizeof(ipct), "%u%%", (unsigned)(((unsigned long long)iused * 100ULL + itotal - 1) / itotal));
            char st[32], su[32], sf[32];
            if (human) {
                df_human(itotal, st, sizeof(st));
                if (iused < 0) snprintf(su, sizeof(su), "-");
                else df_human((unsigned long long)iused, su, sizeof(su));
                df_human(ifree, sf, sizeof(sf));
            } else {
                snprintf(st, sizeof(st), "%llu", itotal);
                snprintf(su, sizeof(su), "%lld", iused);
                snprintf(sf, sizeof(sf), "%llu", ifree);
            }
            if (show_type)
                printf("%-14s %-12s %10s %10s %10s %4s %s\n", fs, type, st, su, sf, ipct, mount);
            else
                printf("%-14s %10s %10s %10s %4s %s\n", fs, st, su, sf, ipct, mount);
            continue;
        }
        char stot[32], sused[32], sav[32];
        if (human) {
            df_human(total, stot, sizeof(stot));
            df_human(used, sused, sizeof(sused));
            df_human(avail, sav, sizeof(sav));
        } else {
            snprintf(stot, sizeof(stot), "%llu", (total + 1023ULL) / 1024ULL);
            snprintf(sused, sizeof(sused), "%llu", (used + 1023ULL) / 1024ULL);
            snprintf(sav, sizeof(sav), "%llu", (avail + 1023ULL) / 1024ULL);
        }
        if (show_type)
            printf("%-14s %-12s %10s %10s %10s %3u%% %s\n", fs, type, stot, sused, sav, pct, mount);
        else
            printf("%-14s %10s %10s %10s %3u%% %s\n", fs, stot, sused, sav, pct, mount);
    }
    if (paths_owned)
        for (int i = 0; i < npaths; i++) free(paths[i]);
    free(paths);
    return rc;
}
