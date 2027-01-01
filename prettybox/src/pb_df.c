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
           "Usage: df [-h] [-k] [-P] [FILE...]\n"
           "  -h, --human-readable  print sizes in powers of 1024 (K, M, G, ...)\n"
           "  -k                    use 1K blocks (default)\n"
           "  -P                    POSIX output format (accepted; same columns)\n"
           "With no FILE, reports the filesystem containing the current directory.\n"
           "Each FILE reports the filesystem containing that path (mount point found\n"
           "by walking parents with matching st_dev). Subset: no -a/-T/-i/-l/--output,\n"
           "no mount-table enumeration by default, and no NFS/network pseudo entries.\n");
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
    int human = 0;
    char **paths = (char **)malloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1));
    if (!paths) { pb_err("out of memory"); return 1; }
    int npaths = 0, endopts = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!endopts && !strcmp(a, "--")) { endopts = 1; continue; }
        if (!endopts && a[0] == '-' && a[1] == '-') {
            if (!strcmp(a, "--human-readable")) human = 1;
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
                else { pb_err("unsupported option -%c", c); free(paths); return 1; }
            }
            continue;
        }
        paths[npaths++] = a;
    }
    if (npaths == 0) paths[npaths++] = ".";
    if (human)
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
        (void)type;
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
        printf("%-14s %10s %10s %10s %3u%% %s\n", fs, stot, sused, sav, pct, mount);
    }
    free(paths);
    return rc;
}
