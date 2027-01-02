/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* compiler.c - run AndoC / AndoC++ on the open source file and capture diagnostics. */
#define _GNU_SOURCE
#include "compiler.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#if defined(__ANDOC_WINDOWS__) && defined(__ANDOC_POSIX__)
#define EDITPRETTY_WINDOWS_TARGET 1
#else
#define EDITPRETTY_WINDOWS_TARGET 0
#endif

static char g_andoc[1024];
static char g_andocxx[1024];
static char g_sysroot[1024];
static int g_ready = -1;
static int g_native = 0;

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static int ci_ends_with(const char *s, const char *suffix) {
    size_t ls = strlen(s), lf = strlen(suffix);
    if (ls < lf) return 0;
    for (size_t i = 0; i < lf; i++) {
        if (tolower((unsigned char)s[ls - lf + i]) != tolower((unsigned char)suffix[i]))
            return 0;
    }
    return 1;
}

static int ci_contains(const char *hay, const char *needle) {
    size_t nl = strlen(needle);
    if (nl == 0) return 1;
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
            i++;
        if (i == nl) return 1;
    }
    return 0;
}

static const char *base_name(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    const char *b = slash ? slash + 1 : path;
    if (bslash && bslash + 1 > b) b = bslash + 1;
    return b;
}

int compiler_source_is_cpp(const char *path) {
    static const char *exts[] = { ".cpp", ".cc", ".cxx", ".c++", ".cp" };
    if (!path) return 0;
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++)
        if (ci_ends_with(path, exts[i])) return 1;
    /* AndoC also treats an upper-case .CPP as C++; ci_ends_with already
       covers it, so no separate case is needed here. */
    return 0;
}

static void dir_name(const char *path, char *out, size_t cap) {
    const char *slash = base_name(path);
    slash = slash > path ? slash - 1 : path;
    if (slash <= path && *slash != '/' && *slash != '\\') {
        snprintf(out, cap, ".");
        return;
    }
    if (slash == path) {
        snprintf(out, cap, "%c", *slash);
        return;
    }
    size_t n = (size_t)(slash - path);
    if (n >= cap) n = cap - 1;
    memcpy(out, path, n);
    out[n] = '\0';
}

static int file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static int find_in_path(const char *name, int need_exec, char *out, size_t cap) {
    const char *path = getenv("PATH");
    if (!path) return -1;
    const char *p = path;
    while (*p) {
        const char *colon = strchr(p, ':');
        size_t dlen = colon ? (size_t)(colon - p) : strlen(p);
        if (dlen > 0 && dlen + strlen(name) + 2 < cap) {
            memcpy(out, p, dlen);
            out[dlen] = '/';
            strcpy(out + dlen + 1, name);
            if (need_exec ? (access(out, X_OK) == 0) : (access(out, F_OK) == 0)) return 0;
        }
        if (!colon) break;
        p = colon + 1;
    }
    return -1;
}

static void exe_dir(char *out, size_t cap) {
    char buf[2048];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        dir_name(buf, out, cap);
    } else {
        if (!getcwd(out, cap)) snprintf(out, cap, ".");
    }
}

static int valid_sysroot(const char *root) {
    char p[1600];
    snprintf(p, sizeof(p), "%s/usr/include/stdio.h", root);
    if (access(p, F_OK) != 0) return 0;
    snprintf(p, sizeof(p), "%s/usr/lib/x86_64-linux-gnu/crt1.o", root);
    if (access(p, F_OK) != 0) return 0;
    snprintf(p, sizeof(p), "%s/usr/lib/x86_64-linux-gnu/libc.so.6", root);
    if (access(p, F_OK) != 0) return 0;
    return 1;
}

static int candidate_sysroot(const char *cand) {
    if (!cand || !cand[0]) return 0;
    if (valid_sysroot(cand)) {
        snprintf(g_sysroot, sizeof(g_sysroot), "%s", cand);
        return 1;
    }
    return 0;
}

void compiler_init(void) {
    g_ready = 0;
    g_native = 0;
    g_andoc[0] = '\0';
    g_andocxx[0] = '\0';
    g_sysroot[0] = '\0';

    char ed[1024], cwd[1024];
    exe_dir(ed, sizeof(ed));
    if (!getcwd(cwd, sizeof(cwd))) snprintf(cwd, sizeof(cwd), ".");

    char cand[2400];
    char pathbuf[1024];
    const char *env = getenv("EDITPRETTY_ANDOC");
    int found = 0;
    if (env && env[0] && access(env, F_OK) == 0) {
        snprintf(g_andoc, sizeof(g_andoc), "%s", env);
        found = 1;
    }
    if (!found && find_in_path("andoc", 1, pathbuf, sizeof(pathbuf)) == 0) {
        snprintf(g_andoc, sizeof(g_andoc), "%s", pathbuf);
        g_native = 1;
        found = 1;
    }
    if (!found) {
        const char *rel[] = {
            "/../vendor/andoc/andoc.exe",
            "/../../vendor/andoc/andoc.exe",
            "/andoc-windows-x86_64/andoc.exe",
            "/andoc.exe",
            "/../andoc-windows-x86_64/andoc.exe",
            "/../andoc.exe"
        };
        for (int i = 0; i < 6 && !found; i++) {
            snprintf(cand, sizeof(cand), "%s%s", ed, rel[i]);
            if (access(cand, F_OK) == 0) {
                snprintf(g_andoc, sizeof(g_andoc), "%s", cand);
                found = 1;
            }
        }
    }
    if (!found) {
        const char *crel[] = {
            "/vendor/andoc/andoc.exe",
            "/../vendor/andoc/andoc.exe",
            "/andoc-windows-x86_64/andoc.exe",
            "/andoc.exe",
            "/../andoc-windows-x86_64/andoc.exe"
        };
        for (int i = 0; i < 5 && !found; i++) {
            snprintf(cand, sizeof(cand), "%s%s", cwd, crel[i]);
            if (access(cand, F_OK) == 0) {
                snprintf(g_andoc, sizeof(g_andoc), "%s", cand);
                found = 1;
            }
        }
    }
    if (!found && find_in_path("andoc.exe", 0, pathbuf, sizeof(pathbuf)) == 0) {
        snprintf(g_andoc, sizeof(g_andoc), "%s", pathbuf);
        found = 1;
    }
    if (!found) {
        g_ready = 0;
        return;
    }
    /* Locate the C++ driver separately. It is the same compiler binary named
     * andoc++ so that it selects C++ mode from argv[0]; keep C compilation
     * working even when only the C driver is installed. */
    {
        const char *cenv = getenv("EDITPRETTY_ANDOCXX");
        if (cenv && cenv[0] && access(cenv, F_OK) == 0)
            snprintf(g_andocxx, sizeof(g_andocxx), "%s", cenv);
        if (!g_andocxx[0]) {
            char adir[1024];
            dir_name(g_andoc, adir, sizeof(adir));
            const char *sibs[] = { "andoc++.exe", "andoc++" };
            for (int i = 0; i < 2 && !g_andocxx[0]; i++) {
                snprintf(cand, sizeof(cand), "%s/%s", adir, sibs[i]);
                if (access(cand, F_OK) == 0)
                    snprintf(g_andocxx, sizeof(g_andocxx), "%s", cand);
            }
        }
        if (!g_andocxx[0] && find_in_path("andoc++", 1, pathbuf, sizeof(pathbuf)) == 0)
            snprintf(g_andocxx, sizeof(g_andocxx), "%s", pathbuf);
        if (!g_andocxx[0] && find_in_path("andoc++.exe", 0, pathbuf, sizeof(pathbuf)) == 0)
            snprintf(g_andocxx, sizeof(g_andocxx), "%s", pathbuf);
        if (!g_andocxx[0]) {
            const char *rel[] = {
                "/../vendor/andoc/andoc++.exe",
                "/../../vendor/andoc/andoc++.exe",
                "/vendor/andoc/andoc++.exe"
            };
            for (int i = 0; i < 3 && !g_andocxx[0]; i++) {
                snprintf(cand, sizeof(cand), "%s%s", ed, rel[i]);
                if (access(cand, F_OK) == 0)
                    snprintf(g_andocxx, sizeof(g_andocxx), "%s", cand);
            }
        }
    }
#if EDITPRETTY_WINDOWS_TARGET
    /* On the native Windows target the started AndoC compiles the open file
     * to a Windows .exe with the x86_64-windows-posix target.  No Linux
     * sysroot or crt object list is involved. */
    g_native = 1;
    g_ready = 1;
    return;
#else
    if (!ci_ends_with(g_andoc, ".exe")) {
        g_native = 1;
        g_ready = 1;
        return;
    }
    g_native = 0;

    /* Find the Linux sysroot used to link Windows AndoC output. */
    char adir[1024];
    dir_name(g_andoc, adir, sizeof(adir));
    const char *senv = getenv("EDITPRETTY_SYSROOT");
    int ok = 0;
    if (senv && senv[0]) ok = candidate_sysroot(senv);
    if (!ok) {
        const char *suffixes[] = {
            "/.sysroot", "/../.sysroot", "/../../.sysroot"
        };
        const char *bases[3] = { adir, ed, cwd };
        for (int b = 0; b < 3 && !ok; b++) {
            for (int s = 0; s < 3 && !ok; s++) {
                snprintf(cand, sizeof(cand), "%s%s", bases[b], suffixes[s]);
                if (candidate_sysroot(cand)) ok = 1;
            }
        }
    }
    g_ready = ok ? 1 : 0;
#endif
}

int compiler_available(void) { return g_ready == 1; }
int compiler_cpp_available(void) { return g_ready == 1 && g_andocxx[0] != '\0'; }
int compiler_uses_windows_paths(void) { return g_ready == 1 && !g_native; }
const char *compiler_andoc_path(void) { return g_andoc; }
const char *compiler_andocxx_path(void) { return g_andocxx; }
const char *compiler_sysroot(void) { return g_sysroot; }

/* ------------------------------------------------------------------ */
/* String buffer                                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    char *s;
    size_t len, cap;
} StrBuf;

static void sb_append(StrBuf *sb, const char *data, size_t n) {
    if (n == 0) return;
    if (sb->len + n + 1 > sb->cap) {
        size_t nc = sb->cap ? sb->cap : 1024;
        while (nc < sb->len + n + 1) nc *= 2;
        if (nc > 512 * 1024) nc = 512 * 1024; /* keep logs bounded */
        if (sb->len + n + 1 > nc) n = nc - sb->len - 1;
        char *ns = (char *)realloc(sb->s, nc);
        if (!ns) return;
        sb->s = ns;
        sb->cap = nc;
    }
    memcpy(sb->s + sb->len, data, n);
    sb->len += n;
    sb->s[sb->len] = '\0';
}

static void sb_addf(StrBuf *sb, const char *fmt, ...) {
    char tmp[4096];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n > sizeof(tmp) - 1) n = (int)(sizeof(tmp) - 1);
    sb_append(sb, tmp, (size_t)n);
}

static char *sb_take(StrBuf *sb, size_t *out_len) {
    if (!sb->s) {
        sb->s = (char *)malloc(1);
        if (sb->s) sb->s[0] = '\0';
    }
    if (out_len) *out_len = sb->len;
    char *r = sb->s;
    sb->s = NULL;
    sb->len = sb->cap = 0;
    return r;
}

static void sb_nl(StrBuf *sb) {
    if (sb->len > 0 && sb->s[sb->len - 1] != '\n') sb_append(sb, "\n", 1);
}

void compiler_free_result(BuildResult *res) {
    if (!res) return;
    free(res->log);
    res->log = NULL;
    res->log_len = 0;
}

/* ------------------------------------------------------------------ */
/* Process execution                                                   */
/* ------------------------------------------------------------------ */

static int run_proc(char *const argv[], StrBuf *log, int *exit_code) {
    int pfd[2];
    if (pipe(pfd) != 0) {
        sb_addf(log, "Could not create a pipe: %s\n", strerror(errno));
        *exit_code = -1;
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        sb_addf(log, "Could not start AndoC: %s\n", strerror(errno));
        close(pfd[0]);
        close(pfd[1]);
        *exit_code = -1;
        return -1;
    }
    if (pid == 0) {
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        execv(argv[0], argv);
        char msg[512];
        int n = snprintf(msg, sizeof(msg), "Could not execute %s: %s\n", argv[0], strerror(errno));
        if (n > 0) {
            ssize_t wr = write(STDERR_FILENO, msg, (size_t)n);
            (void)wr;
        }
        _exit(127);
    }
    close(pfd[1]);
    char buf[4096];
    for (;;) {
        ssize_t r = read(pfd[0], buf, sizeof(buf));
        if (r > 0) {
            sb_append(log, buf, (size_t)r);
        } else if (r < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    close(pfd[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(status)) *exit_code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) *exit_code = 128 + WTERMSIG(status);
    else *exit_code = -1;
    return 0;
}

/* Convert /mnt/<drive>/... to <DRIVE>:\... for the Windows AndoC build. */
static int to_win_path(const char *linux, char *out, size_t cap) {
    if (!linux || strncmp(linux, "/mnt/", 5) != 0) return -1;
    if (!isalpha((unsigned char)linux[5])) return -1;
    if (linux[6] != '/' && linux[6] != '\0') return -1;
    char drive = (char)toupper((unsigned char)linux[5]);
    const char *rest = (linux[6] == '/') ? linux + 7 : linux + 6;
    int n = snprintf(out, cap, "%c:\\%s", drive, rest);
    if (n < 0 || (size_t)n >= cap) return -1;
    for (char *p = out + 3; *p; p++) {
        if (*p == '/') *p = '\\';
    }
    return 0;
}

static void parse_diagnostics(BuildResult *r, const char *src_basename) {
    const char *p = r->log ? r->log : "";
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        char line[2048];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        if (p[0] != '[') {
            int is_err = ci_contains(line, "error:");
            int is_warn = ci_contains(line, "warning:");
            if (is_err) r->error_count++;
            else if (is_warn) r->warning_count++;
            if (is_err) {
                const char *b = strstr(line, src_basename);
                if (b) {
                    const char *q = b + strlen(src_basename);
                    if (*q == ':') {
                        q++;
                        int num = 0, any = 0;
                        while (isdigit((unsigned char)*q)) { num = num * 10 + (*q - '0'); q++; any = 1; }
                        if (any && *q == ':' && num > 0) {
                            int seen = 0;
                            for (int i = 0; i < r->n_error_lines; i++)
                                if (r->error_lines[i] == num) seen = 1;
                            if (!seen && r->n_error_lines < 64)
                                r->error_lines[r->n_error_lines++] = num;
                        }
                    }
                }
            }
        }
        if (!e) break;
        p = e + 1;
    }
}

static void fail_message(BuildResult *r, const char *fmt, ...) {
    StrBuf sb;
    memset(&sb, 0, sizeof(sb));
    char tmp[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    sb_addf(&sb, "%s\n", tmp);
    r->log = sb_take(&sb, &r->log_len);
}

int compiler_compile_c(const char *source, BuildResult *res) {
    memset(res, 0, sizeof(*res));
    res->exit_code = -1;
    snprintf(res->source, sizeof(res->source), "%s", source ? source : "");

    if (g_ready < 0) compiler_init();

    size_t slen = source ? strlen(source) : 0;
    int is_cpp = compiler_source_is_cpp(source);
    if (slen < 3 || (!ci_ends_with(source, ".c") && !is_cpp)) {
        fail_message(res, "Nothing to compile: AndoC builds C and C++ source files (.c, .cpp, .cc, .cxx, .c++, .cp). This file is %s.",
                     (source && strrchr(source, '/')) ? strrchr(source, '/') + 1 : "not a C or C++ source file");
        return -1;
    }
    if (access(source, R_OK) != 0) {
        fail_message(res, "Cannot read %s: %s", source, strerror(errno));
        return -1;
    }
    if (!g_ready || !g_andoc[0]) {
        fail_message(res,
                     "AndoC was not found.\n"
                     "Put the AndoC build in vendor/andoc/andoc.exe next to the repository,\n"
                     "or install `andoc` on PATH, or set EDITPRETTY_ANDOC to the executable.");
        return -1;
    }
    if (is_cpp && !g_andocxx[0]) {
        fail_message(res,
                     "AndoC++ was not found; C++ source (%s) needs the C++ driver.\n"
                     "Put andoc++.exe next to vendor/andoc/andoc.exe,\n"
                     "or install `andoc++` on PATH, or set EDITPRETTY_ANDOCXX to the executable.",
                     base_name(source));
        return -1;
    }
    if (!is_cpp && !g_native && !g_sysroot[0]) {
        fail_message(res,
                     "AndoC was found at %s, but no Linux sysroot was found for linking.\n"
                     "Run scripts/make-sysroot.sh (or set EDITPRETTY_SYSROOT) and try again.", g_andoc);
        return -1;
    }

#if EDITPRETTY_WINDOWS_TARGET
    size_t ext_len = 2;
    if (is_cpp) {
        const char *dot = strrchr(base_name(source), '.');
        ext_len = dot ? strlen(dot) : 0;
    }
    snprintf(res->output, sizeof(res->output), "%.*s.exe", (int)(slen - ext_len), source);
#else
    size_t ext_len = 2;
    if (is_cpp) {
        const char *dot = strrchr(base_name(source), '.');
        ext_len = dot ? strlen(dot) : 0;
    }
    snprintf(res->output, sizeof(res->output), "%.*s", (int)(slen - ext_len), source);
#endif
    if (!res->output[0] || res->output[strlen(res->output) - 1] == '/' ||
        res->output[strlen(res->output) - 1] == '\\') {
        fail_message(res, "Cannot work out an output file name for %s.", source);
        return -1;
    }
    char src_dir[1024], obj_path[1200];
    dir_name(source, src_dir, sizeof(src_dir));

#if EDITPRETTY_WINDOWS_TARGET
    {
        const char *tool = is_cpp ? g_andocxx : g_andoc;
        const char *toolname = is_cpp ? "andoc++" : "andoc";
        const char *std = is_cpp ? "-std=c++17" : "-std=c11";
        res->attempted = 1;
        double t0 = now_sec();
        unlink(res->output);
        StrBuf log;
        memset(&log, 0, sizeof(log));
        sb_addf(&log, "[1/1] %s --target=x86_64-windows-posix -O2 %s -I %s %s -o %s%s\n",
                toolname, std, src_dir, base_name(source), base_name(res->output),
                is_cpp ? "" : " -lm");
        {
            char *argv[16];
            int ac = 0;
            argv[ac++] = (char *)tool;
            argv[ac++] = (char *)"--target=x86_64-windows-posix";
            argv[ac++] = (char *)"-O2";
            argv[ac++] = (char *)std;
            argv[ac++] = (char *)"-I";
            argv[ac++] = src_dir;
            argv[ac++] = (char *)source;
            argv[ac++] = (char *)"-o";
            argv[ac++] = res->output;
            if (!is_cpp) argv[ac++] = (char *)"-lm";
            argv[ac] = NULL;
            run_proc(argv, &log, &res->exit_code);
        }
        sb_nl(&log);
        res->ok = (res->exit_code == 0);
        res->seconds = now_sec() - t0;
        res->log = sb_take(&log, &res->log_len);
        parse_diagnostics(res, base_name(source));
        if (res->attempted && !res->ok && res->error_count == 0) res->error_count = 1;
        snprintf(res->command, sizeof(res->command),
                 "%s --target=x86_64-windows-posix -O2 %s %s -o %s%s",
                 toolname, std, base_name(source), base_name(res->output),
                 is_cpp ? "" : " -lm");
        return res->ok ? 0 : -1;
    }
#endif
#if !EDITPRETTY_WINDOWS_TARGET
    if (is_cpp && g_native) {
        /* A native andoc++ on this host knows how to link its own C++ runtime. */
        res->attempted = 1;
        double t0 = now_sec();
        unlink(res->output);
        StrBuf log;
        memset(&log, 0, sizeof(log));
        sb_addf(&log, "[1/1] andoc++ -O2 -std=c++17 -I %s %s -o %s\n",
                src_dir, base_name(source), base_name(res->output));
        char *argv[12];
        int ac = 0;
        argv[ac++] = g_andocxx;
        argv[ac++] = (char *)"-O2";
        argv[ac++] = (char *)"-std=c++17";
        argv[ac++] = (char *)"-I";
        argv[ac++] = src_dir;
        argv[ac++] = (char *)source;
        argv[ac++] = (char *)"-o";
        argv[ac++] = res->output;
        argv[ac] = NULL;
        run_proc(argv, &log, &res->exit_code);
        sb_nl(&log);
        res->ok = (res->exit_code == 0);
        res->seconds = now_sec() - t0;
        res->log = sb_take(&log, &res->log_len);
        parse_diagnostics(res, base_name(source));
        if (res->attempted && !res->ok && res->error_count == 0) res->error_count = 1;
        snprintf(res->command, sizeof(res->command), "andoc++ -O2 -std=c++17 %s -o %s",
                 base_name(source), base_name(res->output));
        return res->ok ? 0 : -1;
    }
    if (is_cpp) {
        fail_message(res,
                     "This editpretty uses a Windows AndoC++ (%s) and cannot link Linux C++ programs.\n"
                     "Run the native Windows editpretty.exe, or install a native Linux andoc++ on PATH.",
                     g_andocxx);
        return -1;
    }
#endif
    dir_name(source, src_dir, sizeof(src_dir));
    snprintf(obj_path, sizeof(obj_path), "%s.editpretty.o", res->output);

    char andoc_win[1024], src_win[1024], src_dir_win[1024], out_win[1024], obj_win[1200];
    char sysroot_win[1024], libdir_linux[1200];
    char crt1[1400], crti[1400], crtn[1400], libc[1400], libm[1400];
    if (g_native) {
        snprintf(libdir_linux, sizeof(libdir_linux), "%s", "/usr/lib/x86_64-linux-gnu");
    } else {
        if (to_win_path(g_andoc, andoc_win, sizeof(andoc_win)) != 0 ||
            to_win_path(source, src_win, sizeof(src_win)) != 0 ||
            to_win_path(src_dir, src_dir_win, sizeof(src_dir_win)) != 0 ||
            to_win_path(res->output, out_win, sizeof(out_win)) != 0 ||
            to_win_path(obj_path, obj_win, sizeof(obj_win)) != 0 ||
            to_win_path(g_sysroot, sysroot_win, sizeof(sysroot_win)) != 0) {
            fail_message(res,
                         "The Windows AndoC build can only reach files under /mnt/<drive>/ (for example /mnt/f/...).\n"
                         "This file is at %s. Install a native Linux `andoc` or move the project under /mnt/<drive>/.",
                         source);
            return -1;
        }
        snprintf(libdir_linux, sizeof(libdir_linux), "%s/usr/lib/x86_64-linux-gnu", g_sysroot);
    }
    snprintf(crt1, sizeof(crt1), "%s/crt1.o", libdir_linux);
    snprintf(crti, sizeof(crti), "%s/crti.o", libdir_linux);
    snprintf(crtn, sizeof(crtn), "%s/crtn.o", libdir_linux);
    snprintf(libc, sizeof(libc), "%s/libc.so.6", libdir_linux);
    snprintf(libm, sizeof(libm), "%s/libm.so.6", libdir_linux);
    if (!file_exists(crt1) || !file_exists(crti) || !file_exists(crtn) ||
        !file_exists(libc) || !file_exists(libm)) {
        fail_message(res, "The Linux sysroot at %s is missing CRT objects or libc/libm.",
                     g_native ? libdir_linux : g_sysroot);
        return -1;
    }
    char crt1_win[1500], crti_win[1500], crtn_win[1500], libc_win[1500], libm_win[1500];
    if (!g_native) {
        char sysroot_lib_win[1200];
        snprintf(sysroot_lib_win, sizeof(sysroot_lib_win), "%s\\usr\\lib\\x86_64-linux-gnu", sysroot_win);
        snprintf(crt1_win, sizeof(crt1_win), "%s\\crt1.o", sysroot_lib_win);
        snprintf(crti_win, sizeof(crti_win), "%s\\crti.o", sysroot_lib_win);
        snprintf(crtn_win, sizeof(crtn_win), "%s\\crtn.o", sysroot_lib_win);
        snprintf(libc_win, sizeof(libc_win), "%s\\libc.so.6", sysroot_lib_win);
        snprintf(libm_win, sizeof(libm_win), "%s\\libm.so.6", sysroot_lib_win);
    }

    res->attempted = 1;
    double t0 = now_sec();
    unlink(res->output);
    unlink(obj_path);

    StrBuf log;
    memset(&log, 0, sizeof(log));
    int compile_rc = -1, link_rc = -1;

    /* Step 1: compile to a temporary object file. */
    sb_addf(&log, "[1/2] andoc -O2 -std=c11 -I %s -c %s -o %s\n", src_dir,
            base_name(source), base_name(obj_path));
    {
        char sysopt[1300];
        char *argv[16];
        int ac = 0;
        argv[ac++] = g_andoc;
        argv[ac++] = (char *)"-O2";
        argv[ac++] = (char *)"-std=c11";
        argv[ac++] = (char *)"-I";
        argv[ac++] = g_native ? src_dir : src_dir_win;
        if (!g_native) {
            snprintf(sysopt, sizeof(sysopt), "--sysroot=%s", sysroot_win);
            argv[ac++] = sysopt;
        }
        argv[ac++] = (char *)"-c";
        argv[ac++] = g_native ? (char *)source : src_win;
        argv[ac++] = (char *)"-o";
        argv[ac++] = g_native ? obj_path : obj_win;
        argv[ac] = NULL;
        run_proc(argv, &log, &compile_rc);
    }
    sb_nl(&log);

    if (compile_rc == 0) {
        sb_addf(&log, "[2/2] andoc -nostdlib -o %s %s crt1.o crti.o libc.so.6 libm.so.6 crtn.o\n",
                base_name(res->output), base_name(obj_path));
        char *argv[16];
        int ac = 0;
        argv[ac++] = g_andoc;
        argv[ac++] = (char *)"-nostdlib";
        argv[ac++] = (char *)"-o";
        argv[ac++] = g_native ? res->output : out_win;
        argv[ac++] = g_native ? crt1 : crt1_win;
        argv[ac++] = g_native ? crti : crti_win;
        argv[ac++] = g_native ? obj_path : obj_win;
        argv[ac++] = g_native ? libc : libc_win;
        argv[ac++] = g_native ? libm : libm_win;
        argv[ac++] = g_native ? crtn : crtn_win;
        argv[ac] = NULL;
        run_proc(argv, &log, &link_rc);
        sb_nl(&log);
    }
    unlink(obj_path);

    res->ok = (compile_rc == 0 && link_rc == 0);
    res->exit_code = (compile_rc != 0) ? compile_rc : (link_rc != 0 ? link_rc : 0);
    res->seconds = now_sec() - t0;
    res->log = sb_take(&log, &res->log_len);

    parse_diagnostics(res, base_name(source));
    if (res->attempted && !res->ok && res->error_count == 0) res->error_count = 1;
    snprintf(res->command, sizeof(res->command), "andoc -O2 -std=c11 %s -o %s",
             base_name(source), base_name(res->output));
    if (!res->ok && res->exit_code != 0) {
        /* leave exit code as the failing process status */
    }
    return res->ok ? 0 : -1;
}
