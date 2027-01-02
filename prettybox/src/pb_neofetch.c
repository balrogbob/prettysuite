/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_neofetch.c - neobalrog: original system-information fetch applet. */
#define _GNU_SOURCE
#include "pb.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#define NF_FIELDS 9

typedef struct {
    char user[128], host[256];
    char os[256], arch[128], kernel[384], uptime[128];
    char shell[256], terminal[256], cpu[384], memory[128], runtime[128];
} NfInfo;

static const char *const nf_logo[] = {
    "       /\\",
    "      /  \\",
    "     /    \\",
    "    /  /\\  \\",
    "   /  /  \\  \\",
    "  /  /    \\  \\",
    " /  /______\\  \\",
    " \\  \\      /  /",
    "  \\  \\    /  /",
    "   \\  \\  /  /",
    "    \\  \\/  /",
    "     \\    /",
    "      \\  /",
    "       \\/"
};

static const char *const nf_logo_color[] = {
    "96", "96", "95", "95", "94", "94", "97", "97", "93", "93", "91", "91", "95", "95"
};

static void nf_trim(char *s)
{
    if (!s) return;
    char *w = s;
    for (const char *r = s; *r; r++) {
        unsigned char c = (unsigned char)*r;
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        if (c >= 0x20 && c != 0x7f) *w++ = (char)c;
    }
    *w = '\0';
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ') s[--n] = '\0';
    char *p = s;
    while (*p == ' ') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
}

static void nf_set(char *dst, size_t cap, const char *src)
{
    if (!cap) return;
    snprintf(dst, cap, "%s", src ? src : "");
    nf_trim(dst);
    if (!dst[0]) snprintf(dst, cap, "unknown");
}

static void nf_human_bytes(unsigned long long bytes, char *out, size_t cap)
{
    static const char *const units[] = { "B", "KiB", "MiB", "GiB", "TiB", "PiB" };
    double v = (double)bytes;
    int u = 0;
    while (v >= 1024.0 && u < 5) { v /= 1024.0; u++; }
    if (u == 0) snprintf(out, cap, "%llu B", bytes);
    else if (v >= 100.0) snprintf(out, cap, "%.0f %s", v, units[u]);
    else if (v >= 10.0) snprintf(out, cap, "%.1f %s", v, units[u]);
    else snprintf(out, cap, "%.2f %s", v, units[u]);
}

static void nf_read_os(NfInfo *in, const struct utsname *u)
{
#ifdef __ANDOC_WINDOWS__
    int major = 0, minor = 0, build = 0;
    sscanf(u->release, "%d.%d.%d", &major, &minor, &build);
    if (major == 10 && build >= 22000) snprintf(in->os, sizeof(in->os), "Windows 11 (build %d)", build);
    else if (major == 10) snprintf(in->os, sizeof(in->os), "Windows 10 (build %d)", build);
    else if (major > 0) snprintf(in->os, sizeof(in->os), "Windows %d.%d.%d", major, minor, build);
    else nf_set(in->os, sizeof(in->os), u->sysname);
    (void)minor;
#else
    FILE *fp = fopen("/etc/os-release", "r");
    if (fp) {
        char line[512];
        while (fgets(line, sizeof(line), fp)) {
            if (strncmp(line, "PRETTY_NAME=", 12) != 0) continue;
            char *v = line + 12;
            nf_trim(v);
            size_t n = strlen(v);
            if (n >= 2 && ((v[0] == '"' && v[n - 1] == '"') || (v[0] == '\'' && v[n - 1] == '\''))) {
                v[n - 1] = '\0';
                v++;
            }
            nf_set(in->os, sizeof(in->os), v);
            break;
        }
        fclose(fp);
    }
    if (!in->os[0] || !strcmp(in->os, "unknown")) {
        if (!strcmp(u->sysname, "Linux")) nf_set(in->os, sizeof(in->os), "GNU/Linux");
        else if (!strcmp(u->sysname, "Darwin")) nf_set(in->os, sizeof(in->os), "macOS (Darwin)");
        else nf_set(in->os, sizeof(in->os), u->sysname);
    }
#endif
}

static void nf_read_cpu(NfInfo *in)
{
    FILE *fp = fopen("/proc/cpuinfo", "r");
    if (fp) {
        char line[512];
        while (fgets(line, sizeof(line), fp)) {
            char *colon = strchr(line, ':');
            if (!colon) continue;
            int is_model = !strncmp(line, "model name", 10) || !strncmp(line, "Hardware", 8) ||
                           !strncmp(line, "Processor", 9);
            if (!is_model) continue;
            nf_set(in->cpu, sizeof(in->cpu), colon + 1);
            if (strcmp(in->cpu, "unknown")) break;
        }
        fclose(fp);
    }
    if (!in->cpu[0] || !strcmp(in->cpu, "unknown")) {
        const char *p = getenv("PROCESSOR_IDENTIFIER");
        nf_set(in->cpu, sizeof(in->cpu), p && p[0] ? p : in->arch);
    }
}

static void nf_read_memory(NfInfo *in)
{
    FILE *fp = fopen("/proc/meminfo", "r");
    unsigned long long total = 0, avail = 0, memfree = 0;
    if (fp) {
        char line[256];
        while (fgets(line, sizeof(line), fp)) {
            unsigned long long kb = 0;
            if (sscanf(line, "MemTotal: %llu kB", &kb) == 1) total = kb;
            else if (sscanf(line, "MemAvailable: %llu kB", &kb) == 1) avail = kb;
            else if (sscanf(line, "MemFree: %llu kB", &kb) == 1) memfree = kb;
        }
        fclose(fp);
    }
    if (!total) { nf_set(in->memory, sizeof(in->memory), "n/a"); return; }
    if (!avail && memfree) avail = memfree;
    if (avail > total) avail = total;
    unsigned long long used = total - avail;
    unsigned pct = (unsigned)((used * 100ULL + total - 1) / total);
    char a[40], b[40];
    nf_human_bytes(used * 1024ULL, a, sizeof(a));
    nf_human_bytes(total * 1024ULL, b, sizeof(b));
    snprintf(in->memory, sizeof(in->memory), "%s / %s (%u%%)", a, b, pct);
}

static void nf_read_uptime(NfInfo *in)
{
    double seconds = -1.0;
    FILE *fp = fopen("/proc/uptime", "r");
    if (fp) {
        if (fscanf(fp, "%lf", &seconds) != 1) seconds = -1.0;
        fclose(fp);
    }
    if (seconds < 0.0) { nf_set(in->uptime, sizeof(in->uptime), "n/a"); return; }
    long long t = (long long)seconds;
    long long days = t / 86400, hours = (t % 86400) / 3600, mins = (t % 3600) / 60;
    char *out = in->uptime;
    size_t cap = sizeof(in->uptime), used = 0;
    out[0] = '\0';
    if (days > 0) used += (size_t)snprintf(out + used, cap - used, "%lld day%s", days, days == 1 ? "" : "s");
    if (hours > 0 && used < cap)
        used += (size_t)snprintf(out + used, cap - used, "%s%lld hour%s", used ? ", " : "", hours, hours == 1 ? "" : "s");
    if (mins > 0 && used < cap)
        used += (size_t)snprintf(out + used, cap - used, "%s%lld min%s", used ? ", " : "", mins, mins == 1 ? "" : "s");
    if (used == 0) snprintf(out, cap, "%lld sec%s", t, t == 1 ? "" : "s");
}

static void nf_collect(NfInfo *in)
{
    memset(in, 0, sizeof(*in));
    struct utsname u;
    memset(&u, 0, sizeof(u));
    if (uname(&u) != 0) {
        snprintf(u.sysname, sizeof(u.sysname), "unknown");
        snprintf(u.nodename, sizeof(u.nodename), "localhost");
        snprintf(u.release, sizeof(u.release), "unknown");
        snprintf(u.machine, sizeof(u.machine), "unknown");
    }
    const char *user = getenv("USER");
    if (!user || !user[0]) user = getenv("USERNAME");
    if (!user || !user[0]) user = getenv("LOGNAME");
    nf_set(in->user, sizeof(in->user), user && user[0] ? user : "unknown");
    nf_set(in->host, sizeof(in->host), u.nodename);
    nf_set(in->arch, sizeof(in->arch), u.machine);
    nf_read_os(in, &u);
    char k[384];
    snprintf(k, sizeof(k), "%s %s", u.sysname, u.release);
    nf_set(in->kernel, sizeof(in->kernel), k);
    nf_read_uptime(in);
    const char *shell = getenv("SHELL");
#ifdef __ANDOC_WINDOWS__
    if (!shell || !shell[0]) shell = getenv("COMSPEC");
#endif
    if (shell && shell[0]) {
        const char *base = strrchr(shell, '/');
        const char *bs = strrchr(shell, '\\');
        if (bs && (!base || bs > base)) base = bs;
        nf_set(in->shell, sizeof(in->shell), base ? base + 1 : shell);
    } else {
#ifdef __ANDOC_WINDOWS__
        nf_set(in->shell, sizeof(in->shell), "cmd.exe (BP)");
#else
        nf_set(in->shell, sizeof(in->shell), "unknown");
#endif
    }
    const char *term = getenv("TERM_PROGRAM");
    if (!term || !term[0]) term = getenv("TERM");
    if (!term || !term[0]) {
#ifdef __ANDOC_WINDOWS__
        term = "BP console";
#else
        term = "console";
#endif
    }
    nf_set(in->terminal, sizeof(in->terminal), term);
    nf_read_cpu(in);
    nf_read_memory(in);
#ifdef __ANDOC_WINDOWS__
    nf_set(in->runtime, sizeof(in->runtime), "AndoC BP (Windows)");
#elif defined(__linux__)
    nf_set(in->runtime, sizeof(in->runtime), "Linux libc");
#elif defined(__APPLE__)
    nf_set(in->runtime, sizeof(in->runtime), "macOS libc");
#else
    nf_set(in->runtime, sizeof(in->runtime), "POSIX libc");
#endif
}

static void nf_json_string(FILE *out, const char *s)
{
    fputc('"', out);
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '"') fputs("\\\"", out);
        else if (*p == '\\') fputs("\\\\", out);
        else if (*p < 0x20) fprintf(out, "\\u%04x", *p);
        else fputc(*p, out);
    }
    fputc('"', out);
}

static void nf_usage(void)
{
    printf("neobalrog - Pretty Suite system information fetch\n"
           "Usage: prettybox neobalrog [--color | --no-color] [--no-logo] [--json]\n"
           "  --color       force ANSI colors (default when stdout is a terminal)\n"
           "  --no-color    plain text without ANSI escape sequences\n"
           "  --no-logo     omit the Pretty Suite gem artwork\n"
           "  --json        stable machine-readable information (implies --no-color --no-logo)\n"
           "  --help        this help\n"
           "Fields: OS, Host (architecture), Kernel, Uptime, Shell, Terminal, CPU,\n"
           "Memory, Runtime. Linux statistics come from /proc and /etc/os-release;\n"
           "Windows uses AndoC BP uname plus native environment values where available.\n");
}

int pb_neobalrog(int argc, char **argv, const char *name)
{
    (void)name;
    int color = -1, no_logo = 0, json = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { nf_usage(); return 0; }
        if (!strcmp(a, "--color")) { color = 1; continue; }
        if (!strcmp(a, "--no-color")) { color = 0; continue; }
        if (!strcmp(a, "--no-logo")) { no_logo = 1; continue; }
        if (!strcmp(a, "--json")) { json = 1; continue; }
        if (!strcmp(a, "--")) {
            if (i + 1 < argc) { pb_err("unexpected operand '%s'", argv[i + 1]); return 2; }
            break;
        }
        if (a[0] == '-') { pb_err("unknown option '%s'", a); return 2; }
        pb_err("unexpected operand '%s'", a);
        return 2;
    }
    NfInfo in;
    nf_collect(&in);
    if (json) {
        printf("{\n  \"schema\": \"neobalrog/1\",\n");
        printf("  \"user\": "); nf_json_string(stdout, in.user); printf(",\n");
        printf("  \"host\": "); nf_json_string(stdout, in.host); printf(",\n");
        printf("  \"os\": "); nf_json_string(stdout, in.os); printf(",\n");
        printf("  \"arch\": "); nf_json_string(stdout, in.arch); printf(",\n");
        printf("  \"kernel\": "); nf_json_string(stdout, in.kernel); printf(",\n");
        printf("  \"uptime\": "); nf_json_string(stdout, in.uptime); printf(",\n");
        printf("  \"shell\": "); nf_json_string(stdout, in.shell); printf(",\n");
        printf("  \"terminal\": "); nf_json_string(stdout, in.terminal); printf(",\n");
        printf("  \"cpu\": "); nf_json_string(stdout, in.cpu); printf(",\n");
        printf("  \"memory\": "); nf_json_string(stdout, in.memory); printf(",\n");
        printf("  \"runtime\": "); nf_json_string(stdout, in.runtime); printf("\n}\n");
        return pb_out_error();
    }
    if (color < 0) color = isatty(1) ? 1 : 0;
    static const char *const labels[NF_FIELDS] = {
        "OS", "Host", "Kernel", "Uptime", "Shell", "Terminal", "CPU", "Memory", "Runtime"
    };
    const char *values[NF_FIELDS] = {
        in.os, in.arch, in.kernel, in.uptime, in.shell, in.terminal, in.cpu, in.memory, in.runtime
    };
    static const char *const field_colors[NF_FIELDS] = {
        "95", "94", "96", "93", "92", "96", "91", "95", "97"
    };
    int nlogo = (int)(sizeof(nf_logo) / sizeof(nf_logo[0]));
    size_t art_width = 0;
    for (int i = 0; i < nlogo; i++) {
        size_t w = strlen(nf_logo[i]);
        if (w > art_width) art_width = w;
    }
    int offset = 1;
    int info_count = NF_FIELDS + 2;
    int rows = no_logo ? info_count : (nlogo > info_count + offset ? nlogo : info_count + offset);
    for (int row = 0; row < rows; row++) {
        if (!no_logo) {
            if (row < nlogo) {
                size_t w = strlen(nf_logo[row]);
                if (color) printf("\x1b[1;%sm%s\x1b[0m", nf_logo_color[row], nf_logo[row]);
                else fputs(nf_logo[row], stdout);
                for (size_t k = w; k < art_width + 3; k++) fputc(' ', stdout);
            } else {
                for (size_t k = 0; k < art_width + 3; k++) fputc(' ', stdout);
            }
        }
        int line = row - (no_logo ? 0 : offset);
        if (line == 0) {
            if (color) {
                printf("\x1b[1;96m%s\x1b[0m", in.user);
                fputs("\x1b[90m@\x1b[0m", stdout);
                printf("\x1b[1;95m%s\x1b[0m", in.host);
            } else printf("%s@%s", in.user, in.host);
        } else if (line == 1) {
            size_t n = strlen(in.user) + strlen(in.host) + 1;
            if (color) printf("\x1b[90m");
            for (size_t k = 0; k < n; k++) fputc('-', stdout);
            if (color) printf("\x1b[0m");
        } else if (line >= 2 && line - 2 < NF_FIELDS) {
            int k = line - 2;
            char lab[32];
            snprintf(lab, sizeof(lab), "%s:", labels[k]);
            if (color) {
                printf("\x1b[1;%sm%s\x1b[0m", field_colors[k], lab);
                for (size_t s = strlen(lab); s < 9; s++) fputc(' ', stdout);
                printf(" \x1b[37m%s\x1b[0m", values[k]);
            } else {
                printf("%s", lab);
                for (size_t s = strlen(lab); s < 9; s++) fputc(' ', stdout);
                printf(" %s", values[k]);
            }
        }
        fputc('\n', stdout);
    }
    return pb_out_error();
}
