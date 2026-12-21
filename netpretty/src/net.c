/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* net.c - netpretty engine: /proc/net socket reader (IPv4/IPv6, TCP/UDP,
 * process mapping) and a plain-HTTP client with URL parsing and timeouts. */
#define _GNU_SOURCE
#include "net.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static const int NET_HTTP_TIMEOUT_MS = 5000;

/* ------------------------------------------------------------------ */
/* Socket table                                                        */
/* ------------------------------------------------------------------ */

void net_socket_list_init(NetSocketList *l)
{
    if (!l) return;
    l->v = NULL;
    l->n = 0;
    l->cap = 0;
}

void net_socket_list_free(NetSocketList *l)
{
    if (!l) return;
    free(l->v);
    l->v = NULL;
    l->n = 0;
    l->cap = 0;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int parse_hex_token(const char *s, size_t n, unsigned long *out)
{
    unsigned long v = 0;
    if (n == 0) return -1;
    for (size_t i = 0; i < n; i++) {
        int h = hexval((unsigned char)s[i]);
        if (h < 0) return -1;
        v = (v << 4) | (unsigned long)h;
    }
    *out = v;
    return 0;
}

static void fmt_ipv4(const unsigned char b[4], char *out, size_t cap)
{
    snprintf(out, cap, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

static void fmt_ipv6(const unsigned char b[16], char *out, size_t cap)
{
    unsigned g[8];
    for (int i = 0; i < 8; i++) g[i] = ((unsigned)b[2 * i] << 8) | b[2 * i + 1];
    int best_start = -1, best_len = 0;
    for (int i = 0; i < 8;) {
        if (g[i] != 0) { i++; continue; }
        int j = i;
        while (j < 8 && g[j] == 0) j++;
        int len = j - i;
        if (len >= 2 && len > best_len) { best_start = i; best_len = len; }
        i = j;
    }
    size_t pos = 0;
    if (cap == 0) return;
    out[0] = '\0';
    for (int i = 0; i < 8;) {
        if (best_len > 0 && i == best_start) {
            if (pos + 2 < cap) { out[pos++] = ':'; out[pos++] = ':'; }
            i += best_len;
            continue;
        }
        if (i > 0 && pos > 0 && out[pos - 1] != ':') {
            if (pos + 1 < cap) out[pos++] = ':';
        }
        int n = snprintf(out + pos, pos < cap ? cap - pos : 0, "%x", g[i]);
        if (n > 0) pos += (size_t)n;
        i++;
    }
    out[pos < cap ? pos : cap - 1] = '\0';
}

/* Parse "HEXIP:HEXPORT" into formatted "ip:port" / "[ipv6]:port". */
static int parse_proc_addr(const char *tok, int v6, char *out, size_t cap)
{
    const char *colon = strchr(tok, ':');
    if (!colon) return -1;
    size_t hexlen = (size_t)(colon - tok);
    size_t want = v6 ? 32 : 8;
    if (hexlen != want) return -1;
    unsigned long port = 0;
    if (parse_hex_token(colon + 1, strlen(colon + 1), &port) != 0 || port > 65535) return -1;
    unsigned char bytes[16];
    memset(bytes, 0, sizeof(bytes));
    if (v6) {
        for (int i = 0; i < 4; i++) {
            unsigned long w = 0;
            if (parse_hex_token(tok + i * 8, 8, &w) != 0) return -1;
            bytes[i * 4 + 0] = (unsigned char)(w & 0xFFu);
            bytes[i * 4 + 1] = (unsigned char)((w >> 8) & 0xFFu);
            bytes[i * 4 + 2] = (unsigned char)((w >> 16) & 0xFFu);
            bytes[i * 4 + 3] = (unsigned char)((w >> 24) & 0xFFu);
        }
    } else {
        unsigned long w = 0;
        if (parse_hex_token(tok, 8, &w) != 0) return -1;
        bytes[0] = (unsigned char)(w & 0xFFu);
        bytes[1] = (unsigned char)((w >> 8) & 0xFFu);
        bytes[2] = (unsigned char)((w >> 16) & 0xFFu);
        bytes[3] = (unsigned char)((w >> 24) & 0xFFu);
    }
    char ip[80];
    if (v6) fmt_ipv6(bytes, ip, sizeof(ip));
    else fmt_ipv4(bytes, ip, sizeof(ip));
    char pbuf[32];
    if (port == 0) snprintf(pbuf, sizeof(pbuf), "*");
    else snprintf(pbuf, sizeof(pbuf), "%lu", port);
    if (v6) snprintf(out, cap, "[%.39s]:%.5s", ip, pbuf);
    else snprintf(out, cap, "%.15s:%.5s", ip, pbuf);
    return 0;
}

static const char *tcp_state_name(unsigned st)
{
    switch (st) {
    case 0x01: return "ESTABLISHED";
    case 0x02: return "SYN_SENT";
    case 0x03: return "SYN_RECV";
    case 0x04: return "FIN_WAIT1";
    case 0x05: return "FIN_WAIT2";
    case 0x06: return "TIME_WAIT";
    case 0x07: return "CLOSE";
    case 0x08: return "CLOSE_WAIT";
    case 0x09: return "LAST_ACK";
    case 0x0A: return "LISTEN";
    case 0x0B: return "CLOSING";
    case 0x0C: return "NEW_SYN_RECV";
    default: return "UNKNOWN";
    }
}

static const char *socket_state_name(const char *proto, unsigned st)
{
    if (!strncmp(proto, "udp", 3)) {
        if (st == 0x07) return "UNCONN";
        if (st == 0x01) return "ESTABLISHED";
        return "UNKNOWN";
    }
    return tcp_state_name(st);
}

typedef struct {
    unsigned long inode;
    int pid;
    char comm[NET_COMM_MAX];
} ProcMap;

typedef struct {
    ProcMap *v;
    int n, cap;
} ProcMapList;

static int proc_map_add(ProcMapList *m, unsigned long inode, int pid, const char *comm)
{
    if (inode == 0) return 0;
    for (int i = 0; i < m->n; i++)
        if (m->v[i].inode == inode) return 0;
    if (m->n >= 131072) return 0;
    if (m->n == m->cap) {
        int ncap = m->cap ? m->cap * 2 : 64;
        ProcMap *nv = (ProcMap *)realloc(m->v, sizeof(ProcMap) * (size_t)ncap);
        if (!nv) return -1;
        m->v = nv;
        m->cap = ncap;
    }
    ProcMap *e = &m->v[m->n++];
    e->inode = inode;
    e->pid = pid;
    snprintf(e->comm, sizeof(e->comm), "%s", comm ? comm : "");
    return 0;
}

static const ProcMap *proc_map_find(const ProcMapList *m, unsigned long inode)
{
    for (int i = 0; i < m->n; i++)
        if (m->v[i].inode == inode) return &m->v[i];
    return NULL;
}

static void trim_line(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
    size_t i = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (i > 0) memmove(s, s + i, n - i + 1);
}

static int load_pid_inodes(const char *proc_root, ProcMapList *map)
{
    char path[2048];
    snprintf(path, sizeof(path), "%s/pid-inodes", proc_root);
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    char line[1024];
    while (fgets(line, sizeof(line), fp)) {
        trim_line(line);
        if (!line[0] || line[0] == '#') continue;
        char *save = NULL;
        char *pidtok = strtok_r(line, " \t", &save);
        char *inotok = strtok_r(NULL, " \t", &save);
        if (!pidtok || !inotok) continue;
        char *comm = save;
        while (comm && (*comm == ' ' || *comm == '\t')) comm++;
        int ok = 1;
        for (const char *q = pidtok; *q; q++) if (!isdigit((unsigned char)*q)) ok = 0;
        for (const char *q = inotok; *q; q++) if (!isdigit((unsigned char)*q)) ok = 0;
        if (!ok) continue;
        int pid = atoi(pidtok);
        unsigned long inode = strtoul(inotok, NULL, 10);
        char cbuf[NET_COMM_MAX] = "";
        if (comm) snprintf(cbuf, sizeof(cbuf), "%s", comm);
        if (proc_map_add(map, inode, pid, cbuf) != 0) break;
    }
    fclose(fp);
    return 1;
}

static void scan_real_procs(const char *proc_root, ProcMapList *map)
{
    DIR *root = opendir(proc_root);
    if (!root) return;
    struct dirent *de;
    while ((de = readdir(root))) {
        const char *name = de->d_name;
        if (!isdigit((unsigned char)name[0])) continue;
        int numeric = 1;
        for (const char *q = name; *q; q++) if (!isdigit((unsigned char)*q)) { numeric = 0; break; }
        if (!numeric) continue;
        int pid = atoi(name);
        if (pid <= 0) continue;
        char comm[NET_COMM_MAX] = "";
        char path[2048];
        snprintf(path, sizeof(path), "%s/%s/comm", proc_root, name);
        FILE *cf = fopen(path, "r");
        if (cf) {
            if (fgets(comm, sizeof(comm), cf)) trim_line(comm);
            fclose(cf);
        }
        snprintf(path, sizeof(path), "%s/%s/fd", proc_root, name);
        DIR *fds = opendir(path);
        if (!fds) continue;
        struct dirent *fe;
        while ((fe = readdir(fds))) {
            if (fe->d_name[0] == '.') continue;
            char linkpath[2048], target[512];
            snprintf(linkpath, sizeof(linkpath), "%s/%s/fd/%s", proc_root, name, fe->d_name);
            ssize_t n = readlink(linkpath, target, sizeof(target) - 1);
            if (n <= 0) continue;
            target[n] = '\0';
            if (strncmp(target, "socket:[", 8) != 0) continue;
            char *end = strchr(target + 8, ']');
            if (!end) continue;
            *end = '\0';
            unsigned long inode = strtoul(target + 8, NULL, 10);
            if (proc_map_add(map, inode, pid, comm) != 0) break;
        }
        closedir(fds);
    }
    closedir(root);
}

static int scan_net_file(NetSocketList *out, const char *proc_root, const char *proto,
                         const char *file, int v6, const ProcMapList *map,
                         int *opened, char *err, size_t errcap)
{
    char path[2048];
    snprintf(path, sizeof(path), "%s/net/%s", proc_root, file);
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    (*opened)++;
    char line[2048];
    while (fgets(line, sizeof(line), fp)) {
        char *save = NULL;
        char *t0 = strtok_r(line, " \t\r\n", &save);
        char *t1 = t0 ? strtok_r(NULL, " \t\r\n", &save) : NULL;
        char *t2 = t1 ? strtok_r(NULL, " \t\r\n", &save) : NULL;
        char *t3 = t2 ? strtok_r(NULL, " \t\r\n", &save) : NULL;
        char *t4 = t3 ? strtok_r(NULL, " \t\r\n", &save) : NULL;
        char *t5 = t4 ? strtok_r(NULL, " \t\r\n", &save) : NULL;
        char *t6 = t5 ? strtok_r(NULL, " \t\r\n", &save) : NULL;
        char *t7 = t6 ? strtok_r(NULL, " \t\r\n", &save) : NULL;
        char *t8 = t7 ? strtok_r(NULL, " \t\r\n", &save) : NULL;
        char *t9 = t8 ? strtok_r(NULL, " \t\r\n", &save) : NULL;
        if (!t9 || !strchr(t0, ':')) continue;
        (void)t4; (void)t5; (void)t6; (void)t8;
        for (const char *q = t7; *q; q++) if (!isdigit((unsigned char)*q)) goto next_line;
        for (const char *q = t9; *q; q++) if (!isdigit((unsigned char)*q)) goto next_line;
        unsigned int st = 0;
        {
            unsigned long stl = 0;
            if (!t3 || parse_hex_token(t3, strlen(t3), &stl) != 0) goto next_line;
            st = (unsigned int)stl;
        }
        char local[NET_ADDR_MAX], remote[NET_ADDR_MAX];
        if (parse_proc_addr(t1, v6, local, sizeof(local)) != 0) goto next_line;
        if (parse_proc_addr(t2, v6, remote, sizeof(remote)) != 0) goto next_line;
        if (out->n >= NET_MAX_SOCKETS) break;
        if (out->n == out->cap) {
            int ncap = out->cap ? out->cap * 2 : 64;
            NetSocket *nv = (NetSocket *)realloc(out->v, sizeof(NetSocket) * (size_t)ncap);
            if (!nv) {
                snprintf(err, errcap, "out of memory");
                fclose(fp);
                return -1;
            }
            out->v = nv;
            out->cap = ncap;
        }
        NetSocket *s = &out->v[out->n++];
        memset(s, 0, sizeof(*s));
        snprintf(s->proto, sizeof(s->proto), "%s", proto);
        snprintf(s->local, sizeof(s->local), "%s", local);
        snprintf(s->remote, sizeof(s->remote), "%s", remote);
        snprintf(s->state, sizeof(s->state), "%s", socket_state_name(proto, st));
        s->uid = atoi(t7);
        s->inode = strtoul(t9, NULL, 10);
        const ProcMap *pm = proc_map_find(map, s->inode);
        if (pm) {
            s->pid = pm->pid;
            snprintf(s->comm, sizeof(s->comm), "%s", pm->comm);
        } else {
            s->pid = -1;
            s->comm[0] = '\0';
        }
    next_line:
        ;
    }
    fclose(fp);
    return 0;
}

static int socket_cmp(const void *a, const void *b)
{
    const NetSocket *x = (const NetSocket *)a;
    const NetSocket *y = (const NetSocket *)b;
    int c = strcmp(x->proto, y->proto);
    if (c) return c;
    c = strcmp(x->local, y->local);
    if (c) return c;
    c = strcmp(x->remote, y->remote);
    if (c) return c;
    if (x->pid != y->pid) return x->pid < y->pid ? -1 : 1;
    if (x->inode != y->inode) return x->inode < y->inode ? -1 : 1;
    return 0;
}

int net_scan_sockets(const char *proc_root, NetSocketList *out, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!out) return -1;
    net_socket_list_free(out);
    if (!proc_root || !proc_root[0]) proc_root = "/proc";
    ProcMapList map;
    memset(&map, 0, sizeof(map));
    if (!load_pid_inodes(proc_root, &map)) scan_real_procs(proc_root, &map);
    int opened = 0;
    int rc = 0;
    if (scan_net_file(out, proc_root, "tcp", "tcp", 0, &map, &opened, err, errcap) != 0) rc = -1;
    if (rc == 0 && scan_net_file(out, proc_root, "tcp6", "tcp6", 1, &map, &opened, err, errcap) != 0) rc = -1;
    if (rc == 0 && scan_net_file(out, proc_root, "udp", "udp", 0, &map, &opened, err, errcap) != 0) rc = -1;
    if (rc == 0 && scan_net_file(out, proc_root, "udp6", "udp6", 1, &map, &opened, err, errcap) != 0) rc = -1;
    if (rc == 0 && opened == 0) {
        if (err && errcap)
            snprintf(err, errcap, "cannot read %.150s/net/tcp (no procfs socket files)", proc_root);
        rc = -1;
    }
    free(map.v);
    if (rc == 0 && out->n > 1) qsort(out->v, (size_t)out->n, sizeof(NetSocket), socket_cmp);
    return rc;
}

void net_socket_format(const NetSocket *s, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!s) { out[0] = '\0'; return; }
    if (s->pid >= 0 && s->comm[0])
        snprintf(out, cap, "%s %s -> %s %s pid=%d comm=%s", s->proto, s->local, s->remote,
                 s->state, s->pid, s->comm);
    else if (s->pid >= 0)
        snprintf(out, cap, "%s %s -> %s %s pid=%d", s->proto, s->local, s->remote, s->state,
                 s->pid);
    else
        snprintf(out, cap, "%s %s -> %s %s pid=-", s->proto, s->local, s->remote, s->state);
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

int net_socket_matches(const NetSocket *s, const char *needle)
{
    char line[512];
    net_socket_format(s, line, sizeof(line));
    return ci_contains(line, needle ? needle : "");
}

/* ------------------------------------------------------------------ */
/* HTTP client                                                         */
/* ------------------------------------------------------------------ */

static void nerr(char *err, size_t errcap, const char *fmt, ...)
{
    if (!err || errcap == 0) return;
    char msg[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    snprintf(err, errcap, "%s", msg);
}

static double mono_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0.0;
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static void trim_copy(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    while (*src == ' ' || *src == '\t') src++;
    size_t n = strlen(src);
    while (n > 0 && (src[n - 1] == ' ' || src[n - 1] == '\t' || src[n - 1] == '\n' ||
                     src[n - 1] == '\r')) n--;
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

int net_http_parse_url(const char *input, char *method, size_t mcap, char *host, size_t hcap,
                       int *port, char *path, size_t pcap, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!input) { nerr(err, errcap, "missing URL"); return -1; }
    char buf[2048];
    const char *p = input;
    while (*p == ' ' || *p == '\t') p++;
    size_t n = strlen(p);
    while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t' || p[n - 1] == '\n' || p[n - 1] == '\r')) n--;
    if (n == 0) { nerr(err, errcap, "missing URL"); return -1; }
    if (n >= sizeof(buf)) { nerr(err, errcap, "URL is too long"); return -1; }
    memcpy(buf, p, n);
    buf[n] = '\0';
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (c < 0x20 || c == 0x7f) { nerr(err, errcap, "URL contains a control character"); return -1; }
    }
    char m[8] = "GET";
    const char *url = buf;
    if (strncasecmp(url, "GET", 3) == 0 && (url[3] == ' ' || url[3] == '\t')) {
        snprintf(m, sizeof(m), "GET");
        url += 3;
        while (*url == ' ' || *url == '\t') url++;
    } else if (strncasecmp(url, "HEAD", 4) == 0 && (url[4] == ' ' || url[4] == '\t')) {
        snprintf(m, sizeof(m), "HEAD");
        url += 4;
        while (*url == ' ' || *url == '\t') url++;
    }
    if (strncasecmp(url, "https://", 8) == 0) {
        nerr(err, errcap, "https is not supported; only plain http:// URLs");
        return -1;
    }
    if (strncasecmp(url, "http://", 7) != 0) {
        nerr(err, errcap, "URL must start with http:// (or GET/HEAD followed by http://)");
        return -1;
    }
    url += 7;
    const char *aend = url;
    while (*aend && *aend != '/' && *aend != '?' && *aend != '#') aend++;
    size_t alen = (size_t)(aend - url);
    if (alen == 0) { nerr(err, errcap, "URL has no host"); return -1; }
    if (alen >= 300) { nerr(err, errcap, "host name is too long"); return -1; }
    char auth[300];
    memcpy(auth, url, alen);
    auth[alen] = '\0';
    if (strchr(auth, '@')) { nerr(err, errcap, "user-info in URLs is not supported"); return -1; }
    for (size_t i = 0; i < alen; i++)
        if (isspace((unsigned char)auth[i])) { nerr(err, errcap, "URL contains whitespace"); return -1; }
    char h[260];
    int prt = 80;
    const char *colon = NULL;
    if (auth[0] == '[') {
        char *end = strchr(auth + 1, ']');
        if (!end) { nerr(err, errcap, "unterminated IPv6 literal"); return -1; }
        size_t hn = (size_t)(end - (auth + 1));
        if (hn == 0 || hn >= sizeof(h)) { nerr(err, errcap, "invalid host"); return -1; }
        memcpy(h, auth + 1, hn);
        h[hn] = '\0';
        if (end[1] == ':') colon = end + 1;
        else if (end[1] != '\0') { nerr(err, errcap, "unexpected text after IPv6 literal"); return -1; }
    } else {
        colon = strchr(auth, ':');
        if (colon && strchr(colon + 1, ':')) {
            nerr(err, errcap, "IPv6 hosts must be bracketed");
            return -1;
        }
        size_t hn = colon ? (size_t)(colon - auth) : strlen(auth);
        if (hn == 0 || hn >= sizeof(h)) { nerr(err, errcap, "invalid host"); return -1; }
        memcpy(h, auth, hn);
        h[hn] = '\0';
    }
    if (colon) {
        const char *ps = colon + 1;
        if (!*ps) { nerr(err, errcap, "empty port"); return -1; }
        long pv = 0;
        for (const char *q = ps; *q; q++) {
            if (!isdigit((unsigned char)*q)) { nerr(err, errcap, "invalid port"); return -1; }
            pv = pv * 10 + (*q - '0');
            if (pv > 65535) { nerr(err, errcap, "port out of range (1..65535)"); return -1; }
        }
        if (pv < 1) { nerr(err, errcap, "port out of range (1..65535)"); return -1; }
        prt = (int)pv;
    }
    char pth[1024];
    const char *rest = aend;
    if (*rest == '\0' || *rest == '#') snprintf(pth, sizeof(pth), "/");
    else if (*rest == '?') snprintf(pth, sizeof(pth), "/%s", rest);
    else snprintf(pth, sizeof(pth), "%s", rest);
    char *hash = strchr(pth, '#');
    if (hash) *hash = '\0';
    for (const char *q = pth; *q; q++) {
        if (isspace((unsigned char)*q)) { nerr(err, errcap, "URL path contains whitespace"); return -1; }
    }
    if (strlen(pth) >= pcap) { nerr(err, errcap, "URL path is too long"); return -1; }
    if (strlen(h) >= hcap) { nerr(err, errcap, "host name is too long"); return -1; }
    if (method && mcap) snprintf(method, mcap, "%s", m);
    if (host) snprintf(host, hcap, "%s", h);
    if (port) *port = prt;
    if (path) snprintf(path, pcap, "%s", pth);
    return 0;
}

void net_http_response_init(NetHttpResponse *r)
{
    if (!r) return;
    memset(r, 0, sizeof(*r));
}

void net_http_response_free(NetHttpResponse *r)
{
    if (!r) return;
    free(r->raw);
    r->raw = NULL;
    r->raw_len = 0;
    r->header_len = 0;
    r->body_len = 0;
}

static int remaining_ms(double deadline)
{
    double left = deadline - mono_ms();
    if (left <= 0.0) return 0;
    if (left > 60000.0) left = 60000.0;
    return (int)left;
}

static int wait_fd(int fd, int want_write, int timeout_ms)
{
    if (timeout_ms <= 0) return 0;
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    int n = select(fd + 1, want_write ? NULL : &set, want_write ? &set : NULL, NULL, &tv);
    if (n < 0 && errno == EINTR) return wait_fd(fd, want_write, timeout_ms);
    return n;
}

static void addr_numeric(const struct sockaddr *sa, char *out, size_t cap, int *family)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (family) *family = 0;
    if (!sa) return;
    if (sa->sa_family == AF_INET) {
        const struct sockaddr_in *in = (const struct sockaddr_in *)sa;
        const unsigned char *b = (const unsigned char *)&in->sin_addr;
        fmt_ipv4(b, out, cap);
        if (family) *family = 4;
    } else if (sa->sa_family == AF_INET6) {
        const struct sockaddr_in6 *in6 = (const struct sockaddr_in6 *)sa;
        fmt_ipv6((const unsigned char *)&in6->sin6_addr, out, cap);
        if (family) *family = 6;
    }
}

int net_http_fetch(const char *input, NetHttpResponse *out, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (out) net_http_response_init(out);
    if (!out) { nerr(err, errcap, "no result buffer"); return -1; }
    char method[8], host[256], path[1024];
    int port = 80;
    if (net_http_parse_url(input, method, sizeof(method), host, sizeof(host), &port, path,
                           sizeof(path), err, errcap) != 0)
        return -1;
    trim_copy(out->url, sizeof(out->url), input);
    snprintf(out->method, sizeof(out->method), "%s", method);
    snprintf(out->host, sizeof(out->host), "%s", host);
    snprintf(out->path, sizeof(out->path), "%s", path);
    out->port = port;

    char portstr[16];
    snprintf(portstr, sizeof(portstr), "%d", port);
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    struct addrinfo *res = NULL;
    int grc = getaddrinfo(host, portstr, &hints, &res);
    if (grc != 0 || !res) {
        nerr(err, errcap, "cannot resolve host '%s'", host);
        return -1;
    }
    double start = mono_ms();
    double deadline = start + (double)NET_HTTP_TIMEOUT_MS;
    int fd = -1;
    char resolved[96] = "";
    int resolved_family = 0;
    int timed_out = 0;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0) continue;
        int flags = fcntl(s, F_GETFL, 0);
        if (flags >= 0) fcntl(s, F_SETFL, flags | O_NONBLOCK);
        int rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc != 0 && errno != EINPROGRESS) {
            close(s);
            continue;
        }
        if (rc != 0) {
            int left = remaining_ms(deadline);
            if (left <= 0) { timed_out = 1; close(s); break; }
            int w = wait_fd(s, 1, left);
            if (w == 0) { timed_out = 1; close(s); break; }
            if (w < 0) { close(s); continue; }
            int soerr = 0;
            socklen_t sl = sizeof(soerr);
            if (getsockopt(s, SOL_SOCKET, SO_ERROR, &soerr, &sl) != 0 || soerr != 0) {
                close(s);
                continue;
            }
        }
        char hostport[340];
        if (strchr(host, ':')) {
            if (port == 80) snprintf(hostport, sizeof(hostport), "[%s]", host);
            else snprintf(hostport, sizeof(hostport), "[%s]:%d", host, port);
        } else {
            if (port == 80) snprintf(hostport, sizeof(hostport), "%s", host);
            else snprintf(hostport, sizeof(hostport), "%s:%d", host, port);
        }
        char req[4096];
        int rn = snprintf(req, sizeof(req),
                          "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: netpretty/1.0\r\n"
                          "Accept: */*\r\nConnection: close\r\n\r\n",
                          method, path, hostport);
        if (rn <= 0 || (size_t)rn >= sizeof(req)) {
            nerr(err, errcap, "request is too long");
            close(s);
            fd = -1;
            break;
        }
        size_t sent = 0;
        int failed = 0;
        while (sent < (size_t)rn) {
            int left = remaining_ms(deadline);
            if (left <= 0) { timed_out = 1; failed = 1; break; }
            int w = wait_fd(s, 1, left);
            if (w == 0) { timed_out = 1; failed = 1; break; }
            if (w < 0) { failed = 1; break; }
            ssize_t sn = send(s, req + sent, (size_t)rn - sent, MSG_NOSIGNAL);
            if (sn > 0) { sent += (size_t)sn; continue; }
            if (sn < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
            failed = 1;
            break;
        }
        if (failed) { close(s); if (timed_out) break; continue; }
        char *raw = (char *)malloc(NET_HTTP_MAX_RAW + 1u);
        if (!raw) {
            nerr(err, errcap, "out of memory");
            close(s);
            fd = -1;
            break;
        }
        size_t len = 0;
        int truncated = 0, read_failed = 0;
        for (;;) {
            if (len >= NET_HTTP_MAX_RAW) { truncated = 1; break; }
            int left = remaining_ms(deadline);
            if (left <= 0) { timed_out = 1; read_failed = 1; break; }
            int r = wait_fd(s, 0, left);
            if (r == 0) { timed_out = 1; read_failed = 1; break; }
            if (r < 0) { read_failed = 1; break; }
            ssize_t n = recv(s, raw + len, NET_HTTP_MAX_RAW - len, 0);
            if (n > 0) { len += (size_t)n; continue; }
            if (n == 0) break;
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
            read_failed = 1;
            break;
        }
        if (read_failed) {
            free(raw);
            close(s);
            if (timed_out) break;
            continue;
        }
        raw[len] = '\0';
        out->raw = raw;
        out->raw_len = len;
        out->truncated = truncated;
        addr_numeric(ai->ai_addr, resolved, sizeof(resolved), &resolved_family);
        out->resolved_family = resolved_family;
        snprintf(out->resolved, sizeof(out->resolved), "%s", resolved);
        close(s);
        fd = s;
        break;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        if (!out->raw) {
            if (timed_out) nerr(err, errcap, "connection to %s:%d timed out", host, port);
            else nerr(err, errcap, "cannot connect to %s:%d", host, port);
            return -1;
        }
    }
    if (!out->raw) {
        if (timed_out) nerr(err, errcap, "request to %s:%d timed out", host, port);
        else nerr(err, errcap, "no response from %s:%d", host, port);
        return -1;
    }
    double end = mono_ms();
    out->elapsed_ms = end - start;
    if (out->elapsed_ms < 0.0) out->elapsed_ms = 0.0;

    /* Parse status line */
    char *line_end = strchr(out->raw, '\n');
    size_t ll = line_end ? (size_t)(line_end - out->raw) : out->raw_len;
    if (ll > 0 && out->raw[ll - 1] == '\r') ll--;
    if (ll < 12 || strncmp(out->raw, "HTTP/", 5) != 0) {
        nerr(err, errcap, "not an HTTP response");
        net_http_response_free(out);
        return -1;
    }
    size_t sp = 5;
    while (sp < ll && out->raw[sp] != ' ') sp++;
    if (sp >= ll || sp - 5 >= sizeof(out->http_version)) {
        nerr(err, errcap, "malformed HTTP status line");
        net_http_response_free(out);
        return -1;
    }
    memcpy(out->http_version, out->raw + 5, sp - 5);
    out->http_version[sp - 5] = '\0';
    while (sp < ll && out->raw[sp] == ' ') sp++;
    if (sp + 3 > ll || !isdigit((unsigned char)out->raw[sp]) ||
        !isdigit((unsigned char)out->raw[sp + 1]) || !isdigit((unsigned char)out->raw[sp + 2])) {
        nerr(err, errcap, "malformed HTTP status code");
        net_http_response_free(out);
        return -1;
    }
    out->status_code = (out->raw[sp] - '0') * 100 + (out->raw[sp + 1] - '0') * 10 +
                       (out->raw[sp + 2] - '0');
    sp += 3;
    while (sp < ll && out->raw[sp] == ' ') sp++;
    size_t tl = ll - sp;
    if (tl >= sizeof(out->status_text)) tl = sizeof(out->status_text) - 1;
    memcpy(out->status_text, out->raw + sp, tl);
    out->status_text[tl] = '\0';

    /* Header/body separator */
    size_t header_len = out->raw_len;
    for (size_t i = 0; i + 1 < out->raw_len; i++) {
        if (out->raw[i] == '\n' && out->raw[i + 1] == '\n') { header_len = i + 2; break; }
        if (i + 3 < out->raw_len && out->raw[i] == '\r' && out->raw[i + 1] == '\n' &&
            out->raw[i + 2] == '\r' && out->raw[i + 3] == '\n') { header_len = i + 4; break; }
    }
    out->header_len = header_len;
    out->body_len = out->raw_len - header_len;
    out->content_type[0] = '\0';
    {
        size_t pos = 0;
        while (pos < header_len) {
            size_t nl = pos;
            while (nl < header_len && out->raw[nl] != '\n') nl++;
            size_t le = nl;
            if (le > pos && out->raw[le - 1] == '\r') le--;
            if (le > pos + 13 && strncasecmp(out->raw + pos, "Content-Type:", 13) == 0) {
                char *v = out->raw + pos + 13;
                size_t vn = le - (pos + 13);
                char tmp[200];
                if (vn >= sizeof(tmp)) vn = sizeof(tmp) - 1;
                memcpy(tmp, v, vn);
                tmp[vn] = '\0';
                trim_copy(out->content_type, sizeof(out->content_type), tmp);
                break;
            }
            if (nl >= header_len) break;
            pos = nl + 1;
        }
    }
    return 0;
}
