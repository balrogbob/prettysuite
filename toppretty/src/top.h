/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* top.h - toppretty process/system model: procfs reader, CPU deltas, sorting,
 * filtering, user mapping and signals. */
#ifndef TOP_TOP_H
#define TOP_TOP_H

#include <stddef.h>

#define TOP_PATH_MAX 2048
#define TOP_MAX_PROCS 8192
#define TOP_MAX_USERS 256
#define TOP_CMD_MAX 512

enum {
    TOP_SORT_PID = 0, TOP_SORT_USER = 1, TOP_SORT_CPU = 2,
    TOP_SORT_MEM = 3, TOP_SORT_RSS = 4, TOP_SORT_CMD = 5, TOP_SORT_COUNT = 6
};
enum { TOP_SIG_HUP = 1, TOP_SIG_INT = 2, TOP_SIG_KILL = 9, TOP_SIG_TERM = 15 };

typedef struct {
    int pid, ppid;
    int uid;
    char user[40];
    char state;
    unsigned long long utime, stime;
    double cpu;
    double mem;
    unsigned long long rss_kb, vsz_kb;
    int threads;
    char comm[64];
    char cmd[TOP_CMD_MAX];
} TopProc;

typedef struct {
    int pid;
    unsigned long long ticks;
} TopPrev;

typedef struct {
    char name[40];
    int uid;
} TopUser;

typedef struct {
    TopProc *v;
    int n, cap;
    TopPrev *prev;
    int prev_n;
    unsigned long long prev_total, prev_idle;
    int have_prev;
    TopUser users[TOP_MAX_USERS];
    int nusers;
    char root[TOP_PATH_MAX];
    int root_is_proc;
    int can_signal;
    int cpu_ok;
    double cpu_pct;
    double mem_pct;
    unsigned long long mem_total_kb, mem_used_kb, mem_avail_kb;
    unsigned long long swap_total_kb, swap_used_kb;
    double uptime_sec, load1, load5, load15;
    int nrunning, nsleeping, nzombie;
    int ncpu;
    int proc_ok;
    char err[200];
} TopModel;

void top_model_init(TopModel *m, const char *root);
void top_model_free(TopModel *m);
int top_model_refresh(TopModel *m);
void top_model_sort(TopModel *m, int key, int desc);
int top_proc_matches(const TopProc *p, const char *filter);
int top_model_find_pid(const TopModel *m, int pid);
int top_send_signal(int pid, int sig, char *err, size_t errcap);
const char *top_signal_name(int sig);
const char *top_sort_name(int key);
int top_sort_from_name(const char *s);
int top_sort_default_desc(int key);
void top_format_uptime(double sec, char *out, size_t cap);

#endif /* TOP_TOP_H */
