/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* top.c - toppretty process/system engine reading procfs-like trees. */
#define _GNU_SOURCE
#include "top.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#if defined(_WIN32)
#define TOP_PLATFORM_SIGNALS 0
#else
#define TOP_PLATFORM_SIGNALS 1
#endif

static void set_err(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static int is_digits(const char *s)
{
    if (!s || !s[0]) return 0;
    for (; *s; s++) if (!isdigit((unsigned char)*s)) return 0;
    return 1;
}

static int ci_contains(const char *hay, const char *needle)
{
    if (!hay || !needle || !needle[0]) return 0;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) ==
                                 tolower((unsigned char)needle[i])) i++;
        if (i == nl) return 1;
    }
    return 0;
}

static void load_users(TopModel *m)
{
    FILE *f = fopen("/etc/passwd", "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char *c1 = strchr(line, ':');
        if (!c1) continue;
        *c1 = '\0';
        char *p = c1 + 1;
        char *c2 = strchr(p, ':');
        if (!c2) continue;
        p = c2 + 1;
        char *end = NULL;
        long uid = strtol(p, &end, 10);
        if (end == p || uid < 0 || uid > 2000000000) continue;
        if (m->nusers >= TOP_MAX_USERS) break;
        int dup = 0;
        for (int i = 0; i < m->nusers; i++)
            if (m->users[i].uid == (int)uid) { dup = 1; break; }
        if (dup) continue;
        snprintf(m->users[m->nusers].name, sizeof(m->users[0].name), "%.39s", line);
        m->users[m->nusers].uid = (int)uid;
        m->nusers++;
    }
    fclose(f);
}

static void lookup_user(const TopModel *m, int uid, char *out, size_t cap)
{
    for (int i = 0; i < m->nusers; i++) {
        if (m->users[i].uid == uid) {
            snprintf(out, cap, "%s", m->users[i].name);
            return;
        }
    }
    snprintf(out, cap, "%d", uid);
}

static int read_text_file(const char *path, char *buf, size_t cap, size_t *out_len)
{
    if (!path || !buf || cap == 0) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap - 1, f);
    int err = ferror(f);
    fclose(f);
    if (err) return -1;
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return 0;
}

static unsigned long long read_kb_line(const char *path, const char *key,
                                       int *found, int *have_avail,
                                       unsigned long long avail_kb)
{
    (void)have_avail; (void)avail_kb;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[256];
    unsigned long long val = 0;
    size_t kl = strlen(key);
    while (fgets(line, sizeof(line), f)) {
        if (!strncmp(line, key, kl)) {
            unsigned long long v = 0;
            if (sscanf(line + kl, " %llu", &v) == 1) {
                val = v;
                if (found) *found = 1;
            }
            break;
        }
    }
    fclose(f);
    return val;
}

static void read_meminfo(TopModel *m)
{
    char path[TOP_PATH_MAX + 32];
    snprintf(path, sizeof(path), "%s/meminfo", m->root);
    int have_total = 0, have_avail = 0, have_free = 0, have_buffers = 0, have_cached = 0;
    int have_swap_total = 0, have_swap_free = 0;
    unsigned long long total = read_kb_line(path, "MemTotal:", &have_total, NULL, 0);
    unsigned long long avail = read_kb_line(path, "MemAvailable:", &have_avail, NULL, 0);
    unsigned long long free_kb = read_kb_line(path, "MemFree:", &have_free, NULL, 0);
    unsigned long long buffers = read_kb_line(path, "Buffers:", &have_buffers, NULL, 0);
    unsigned long long cached = read_kb_line(path, "Cached:", &have_cached, NULL, 0);
    unsigned long long swap_total = read_kb_line(path, "SwapTotal:", &have_swap_total, NULL, 0);
    unsigned long long swap_free = read_kb_line(path, "SwapFree:", &have_swap_free, NULL, 0);
    m->mem_total_kb = total;
    if (have_avail) {
        m->mem_avail_kb = avail;
        m->mem_used_kb = total > avail ? total - avail : 0;
    } else if (have_free) {
        unsigned long long reclaim = (have_buffers ? buffers : 0) + (have_cached ? cached : 0);
        m->mem_avail_kb = free_kb + reclaim;
        m->mem_used_kb = total > m->mem_avail_kb ? total - m->mem_avail_kb : 0;
    } else {
        m->mem_avail_kb = 0;
        m->mem_used_kb = 0;
    }
    m->mem_pct = total > 0 ? (double)m->mem_used_kb * 100.0 / (double)total : 0.0;
    if (m->mem_pct < 0.0) m->mem_pct = 0.0;
    if (m->mem_pct > 100.0) m->mem_pct = 100.0;
    m->swap_total_kb = swap_total;
    m->swap_used_kb = have_swap_free && swap_total > swap_free ? swap_total - swap_free : 0;
}

static void read_uptime_load(TopModel *m)
{
    char path[TOP_PATH_MAX + 32];
    snprintf(path, sizeof(path), "%s/uptime", m->root);
    FILE *f = fopen(path, "r");
    m->uptime_sec = 0.0;
    if (f) {
        double up = 0.0;
        if (fscanf(f, "%lf", &up) == 1 && up >= 0.0) m->uptime_sec = up;
        fclose(f);
    }
    snprintf(path, sizeof(path), "%s/loadavg", m->root);
    m->load1 = m->load5 = m->load15 = 0.0;
    f = fopen(path, "r");
    if (f) {
        double a = 0.0, b = 0.0, c = 0.0;
        if (fscanf(f, "%lf %lf %lf", &a, &b, &c) >= 1) {
            m->load1 = a;
            m->load5 = b;
            m->load15 = c;
        }
        fclose(f);
    }
}

static void read_cpu_stat(TopModel *m, unsigned long long *total_out,
                          unsigned long long *idle_out, int *ok_out)
{
    char path[TOP_PATH_MAX + 32];
    snprintf(path, sizeof(path), "%s/stat", m->root);
    unsigned long long total = 0, idle = 0;
    int ok = 0, ncpu = 0;
    FILE *f = fopen(path, "r");
    if (f) {
        char line[1024];
        while (fgets(line, sizeof(line), f)) {
            if (!strncmp(line, "cpu", 3)) {
                if (line[3] == ' ' || line[3] == '\t') {
                    unsigned long long v[8] = {0};
                    int n = sscanf(line + 3, "%llu %llu %llu %llu %llu %llu %llu %llu",
                                   &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
                    if (n >= 4) {
                        int lim = n < 8 ? n : 8;
                        for (int i = 0; i < lim; i++) {
                            if (i == 3 || i == 4) idle += v[i];
                            else total += v[i];
                        }
                        total += idle;
                        ok = 1;
                    }
                } else if (isdigit((unsigned char)line[3])) {
                    ncpu++;
                }
            }
        }
        fclose(f);
    }
    if (ncpu <= 0) ncpu = 1;
    m->ncpu = ncpu;
    *total_out = total;
    *idle_out = idle;
    *ok_out = ok;
}

static int read_stat_line(const char *path, TopProc *p)
{
    char buf[2048];
    size_t n = 0;
    if (read_text_file(path, buf, sizeof(buf), &n) != 0 || n == 0) return -1;
    const char *lp = strchr(buf, '(');
    const char *rp = strrchr(buf, ')');
    if (!lp || !rp || rp < lp) return -1;
    size_t cl = (size_t)(rp - lp - 1);
    if (cl >= sizeof(p->comm)) cl = sizeof(p->comm) - 1;
    memcpy(p->comm, lp + 1, cl);
    p->comm[cl] = '\0';
    char tok[32][64];
    int nt = 0;
    const char *q = rp + 1;
    while (*q && nt < 32) {
        while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r') q++;
        if (!*q) break;
        const char *s = q;
        while (*q && *q != ' ' && *q != '\t' && *q != '\n' && *q != '\r') q++;
        size_t l = (size_t)(q - s);
        if (l >= sizeof(tok[0])) l = sizeof(tok[0]) - 1;
        memcpy(tok[nt], s, l);
        tok[nt][l] = '\0';
        nt++;
    }
    if (nt < 22) return -1;
    p->state = tok[0][0];
    p->ppid = (int)strtol(tok[1], NULL, 10);
    p->utime = strtoull(tok[11], NULL, 10);
    p->stime = strtoull(tok[12], NULL, 10);
    p->threads = (int)strtol(tok[17], NULL, 10);
    unsigned long long vsize = strtoull(tok[20], NULL, 10);
    unsigned long long rss_pages = strtoull(tok[21], NULL, 10);
    p->vsz_kb = vsize / 1024ULL;
    p->rss_kb = rss_pages * 4ULL;
    return 0;
}

static void read_uid(const char *path, int *uid_out)
{
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (!strncmp(line, "Uid:", 4)) {
            int uid = 0;
            if (sscanf(line + 4, "%d", &uid) == 1) *uid_out = uid;
            break;
        }
    }
    fclose(f);
}

static void read_cmdline(const char *path, const char *comm, char *out, size_t cap)
{
    out[0] = '\0';
    FILE *f = fopen(path, "rb");
    size_t used = 0;
    if (f) {
        unsigned char raw[TOP_CMD_MAX];
        size_t n = fread(raw, 1, sizeof(raw), f);
        fclose(f);
        for (size_t i = 0; i < n && used + 1 < cap; i++) {
            unsigned char ch = raw[i];
            if (ch == '\0' || ch == '\n' || ch == '\r' || ch == '\t' || ch < 0x20 || ch == 0x7f)
                ch = ' ';
            out[used++] = (char)ch;
        }
        out[used] = '\0';
        while (used > 0 && out[used - 1] == ' ') out[--used] = '\0';
        size_t i = 0;
        while (out[i] == ' ') i++;
        if (i > 0) memmove(out, out + i, used - i + 1u);
    }
    if (!out[0]) snprintf(out, cap, "[%s]", comm);
}

static int push_proc(TopModel *m, const TopProc *p)
{
    if (m->n >= TOP_MAX_PROCS) return 0;
    if (m->n == m->cap) {
        int ncap = m->cap ? m->cap * 2 : 128;
        if (ncap > TOP_MAX_PROCS) ncap = TOP_MAX_PROCS;
        TopProc *nv = (TopProc *)realloc(m->v, sizeof(TopProc) * (size_t)ncap);
        if (!nv) return -1;
        m->v = nv;
        m->cap = ncap;
    }
    m->v[m->n++] = *p;
    return 0;
}

static unsigned long long prev_ticks(const TopModel *m, int pid, int *found)
{
    *found = 0;
    for (int i = 0; i < m->prev_n; i++) {
        if (m->prev[i].pid == pid) {
            *found = 1;
            return m->prev[i].ticks;
        }
    }
    return 0;
}

int top_model_refresh(TopModel *m)
{
    if (!m) return -1;
    m->nrunning = m->nsleeping = m->nzombie = 0;
    read_meminfo(m);
    read_uptime_load(m);
    unsigned long long new_total = 0, new_idle = 0;
    int cpu_ok = 0;
    read_cpu_stat(m, &new_total, &new_idle, &cpu_ok);
    unsigned long long delta_total = 0;
    if (m->have_prev && cpu_ok && new_total > m->prev_total) {
        delta_total = new_total - m->prev_total;
        unsigned long long delta_idle = new_idle > m->prev_idle ? new_idle - m->prev_idle : 0;
        if (delta_idle > delta_total) delta_idle = delta_total;
        m->cpu_pct = delta_total > 0
                         ? (double)(delta_total - delta_idle) * 100.0 / (double)delta_total
                         : 0.0;
    } else {
        m->cpu_pct = 0.0;
    }
    if (m->cpu_pct < 0.0) m->cpu_pct = 0.0;
    if (m->cpu_pct > 100.0) m->cpu_pct = 100.0;
    m->cpu_ok = cpu_ok;

    char dirpath[TOP_PATH_MAX + 8];
    snprintf(dirpath, sizeof(dirpath), "%s", m->root);
    DIR *d = opendir(dirpath);
    if (!d) {
        snprintf(m->err, sizeof(m->err), "procfs unavailable at %.100s: %.50s", m->root,
                 strerror(errno));
        m->proc_ok = 0;
        m->n = 0;
        m->prev_n = 0;
        m->have_prev = 0;
        m->can_signal = 0;
        return -1;
    }
    m->n = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (!is_digits(name)) continue;
        long pidl = strtol(name, NULL, 10);
        if (pidl <= 0 || pidl > 200000000) continue;
        TopProc p;
        memset(&p, 0, sizeof(p));
        p.pid = (int)pidl;
        char path[TOP_PATH_MAX * 2 + 64];
        snprintf(path, sizeof(path), "%s/%s/stat", m->root, name);
        if (read_stat_line(path, &p) != 0) continue;
        p.uid = 0;
        snprintf(path, sizeof(path), "%s/%s/status", m->root, name);
        read_uid(path, &p.uid);
        lookup_user(m, p.uid, p.user, sizeof(p.user));
        snprintf(path, sizeof(path), "%s/%s/cmdline", m->root, name);
        read_cmdline(path, p.comm, p.cmd, sizeof(p.cmd));
        p.mem = m->mem_total_kb > 0
                    ? (double)p.rss_kb * 100.0 / (double)m->mem_total_kb : 0.0;
        int found = 0;
        unsigned long long old_ticks = prev_ticks(m, p.pid, &found);
        if (found && m->have_prev && delta_total > 0) {
            unsigned long long cur = p.utime + p.stime;
            if (cur > old_ticks) {
                double pct = (double)(cur - old_ticks) * 100.0 * (double)m->ncpu /
                             (double)delta_total;
                if (pct < 0.0) pct = 0.0;
                if (pct > 999.9) pct = 999.9;
                p.cpu = pct;
            }
        }
        if (p.state == 'R') m->nrunning++;
        else if (p.state == 'Z') m->nzombie++;
        else m->nsleeping++;
        if (push_proc(m, &p) != 0) break;
    }
    closedir(d);

    if (m->prev_n < m->n) {
        TopPrev *np = (TopPrev *)realloc(m->prev, sizeof(TopPrev) * (size_t)m->n);
        if (np) m->prev = np;
    }
    int pn = 0;
    for (int i = 0; i < m->n; i++) {
        if (m->prev && i < m->n && pn < m->n) {
            m->prev[pn].pid = m->v[i].pid;
            m->prev[pn].ticks = m->v[i].utime + m->v[i].stime;
            pn++;
        }
    }
    m->prev_n = pn;
    if (cpu_ok) {
        m->have_prev = 1;
        m->prev_total = new_total;
        m->prev_idle = new_idle;
    } else {
        m->have_prev = 0;
    }
    m->proc_ok = 1;
    m->err[0] = '\0';
    m->can_signal = m->root_is_proc && TOP_PLATFORM_SIGNALS;
    return 0;
}

void top_model_init(TopModel *m, const char *root)
{
    if (!m) return;
    memset(m, 0, sizeof(*m));
    const char *r = (root && root[0]) ? root : "/proc";
    snprintf(m->root, sizeof(m->root), "%s", r);
    size_t len = strlen(m->root);
    while (len > 1 && m->root[len - 1] == '/') m->root[--len] = '\0';
    m->root_is_proc = !strcmp(m->root, "/proc");
    m->ncpu = 1;
    load_users(m);
}

void top_model_free(TopModel *m)
{
    if (!m) return;
    free(m->v);
    free(m->prev);
    memset(m, 0, sizeof(*m));
}

static int g_sort_key;
static int g_sort_desc;

static int cmp_proc(const void *pa, const void *pb)
{
    const TopProc *a = (const TopProc *)pa;
    const TopProc *b = (const TopProc *)pb;
    int c = 0;
    switch (g_sort_key) {
    case TOP_SORT_PID: c = (a->pid > b->pid) - (a->pid < b->pid); break;
    case TOP_SORT_USER:
        c = strcasecmp(a->user, b->user);
        if (c == 0) c = strcasecmp(a->comm, b->comm);
        break;
    case TOP_SORT_CPU:
        c = (a->cpu > b->cpu) - (a->cpu < b->cpu);
        break;
    case TOP_SORT_MEM:
        c = (a->mem > b->mem) - (a->mem < b->mem);
        break;
    case TOP_SORT_RSS:
        c = (a->rss_kb > b->rss_kb) - (a->rss_kb < b->rss_kb);
        break;
    case TOP_SORT_CMD:
        c = strcasecmp(a->cmd, b->cmd);
        break;
    default: c = 0; break;
    }
    if (c == 0) return (a->pid > b->pid) - (a->pid < b->pid);
    return g_sort_desc ? -c : c;
}

void top_model_sort(TopModel *m, int key, int desc)
{
    if (!m || m->n <= 1) return;
    if (key < 0 || key >= TOP_SORT_COUNT) key = TOP_SORT_PID;
    g_sort_key = key;
    g_sort_desc = desc ? 1 : 0;
    qsort(m->v, (size_t)m->n, sizeof(TopProc), cmp_proc);
}

int top_proc_matches(const TopProc *p, const char *filter)
{
    if (!p) return 0;
    if (!filter || !filter[0]) return 1;
    if (ci_contains(p->cmd, filter)) return 1;
    if (ci_contains(p->comm, filter)) return 1;
    if (ci_contains(p->user, filter)) return 1;
    char pidbuf[32];
    snprintf(pidbuf, sizeof(pidbuf), "%d", p->pid);
    if (ci_contains(pidbuf, filter)) return 1;
    return 0;
}

int top_model_find_pid(const TopModel *m, int pid)
{
    if (!m) return -1;
    for (int i = 0; i < m->n; i++) if (m->v[i].pid == pid) return i;
    return -1;
}

const char *top_signal_name(int sig)
{
    switch (sig) {
    case TOP_SIG_HUP: return "SIGHUP";
    case TOP_SIG_INT: return "SIGINT";
    case TOP_SIG_KILL: return "SIGKILL";
    case TOP_SIG_TERM: return "SIGTERM";
    default: return "SIG";
    }
}

int top_send_signal(int pid, int sig, char *err, size_t errcap)
{
    if (pid <= 1) {
        set_err(err, errcap, "refusing to signal PID %d", pid);
        return -1;
    }
#if !TOP_PLATFORM_SIGNALS
    (void)sig;
    set_err(err, errcap, "signals are not available on this host");
    return -1;
#else
    if (kill(pid, sig) != 0) {
        set_err(err, errcap, "cannot signal PID %d: %s", pid, strerror(errno));
        return -1;
    }
    return 0;
#endif
}

const char *top_sort_name(int key)
{
    switch (key) {
    case TOP_SORT_USER: return "user";
    case TOP_SORT_CPU: return "cpu";
    case TOP_SORT_MEM: return "mem";
    case TOP_SORT_RSS: return "rss";
    case TOP_SORT_CMD: return "cmd";
    default: return "pid";
    }
}

int top_sort_from_name(const char *s)
{
    if (!s) return -1;
    if (!strcmp(s, "pid")) return TOP_SORT_PID;
    if (!strcmp(s, "user")) return TOP_SORT_USER;
    if (!strcmp(s, "cpu")) return TOP_SORT_CPU;
    if (!strcmp(s, "mem")) return TOP_SORT_MEM;
    if (!strcmp(s, "rss")) return TOP_SORT_RSS;
    if (!strcmp(s, "cmd") || !strcmp(s, "command")) return TOP_SORT_CMD;
    return -1;
}

int top_sort_default_desc(int key)
{
    return key == TOP_SORT_CPU || key == TOP_SORT_MEM || key == TOP_SORT_RSS;
}

void top_format_uptime(double sec, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (sec < 0.0) sec = 0.0;
    long long s = (long long)sec;
    long long d = s / 86400;
    int h = (int)((s % 86400) / 3600);
    int mi = (int)((s % 3600) / 60);
    int ss = (int)(s % 60);
    if (d > 0) snprintf(out, cap, "%lldd %02d:%02d:%02d", d, h, mi, ss);
    else snprintf(out, cap, "%02d:%02d:%02d", h, mi, ss);
}
