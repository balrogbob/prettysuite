/* SPDX-License-Identifier: Apache-2.0 */
/* exec.c - shellpretty execution engine: expansion, builtins, pipelines. */
#define _GNU_SOURCE
#include "shell.h"
#include "search.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <pwd.h>
#include <stdarg.h>
#ifdef __ANDOC_WINDOWS__
#include <spawn.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/select.h>
#ifndef __ANDOC_WINDOWS__
#include <sys/times.h>
#endif
#ifndef __ANDOC_WINDOWS__
#include <sys/resource.h>
#endif
#include <sys/wait.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

extern char **environ;
static int sp_in_err_trap = 0;
static int sp_in_ret_trap = 0;
static int sp_eval_depth = 0;
static int sp_err_trap_ran = 0;
int sp_line;
static int sp_last_subst_status = -1;
static int sp_no_split = 0;
static int g_null_wr = -2;
static char *g_self_path = NULL;
static int sp_in_ps4_expand = 0;
static int sp_default_path_depth = 0;
#ifdef __ANDOC_WINDOWS__
#define SP_DEFAULT_PATH "C:/Windows/System32;C:/Windows"
#else
#define SP_DEFAULT_PATH "/bin:/usr/bin"
#endif
static unsigned long long sp_shopt_opts = (1ULL << 8) | (1ULL << 9) | (1ULL << 11) | (1ULL << 14) | (1ULL << 16) | (1ULL << 17) | (1ULL << 18) | (1ULL << 19) | (1ULL << 20) | (1ULL << 21) | (1ULL << 22) | (1ULL << 23) | (1ULL << 24);
static const char *sp_shopt_names[] = { "extglob", "nullglob", "dotglob", "globstar", "failglob", "nocaseglob", "expand_aliases", "lastpipe", "checkwinsize", "cmdhist", "histappend", "sourcepath", "xpg_echo", "alias_expand", "progcomp", "nocasematch", "complete_fullquote", "extquote", "force_fignore", "globasciiranges", "globskipdots", "hostcomplete", "interactive_comments", "patsub_replacement", "promptvars", "array_expand_once", "assoc_expand_once", "autocd", "bash_source_fullpath", "cdable_vars", "cdspell", "checkhash", "checkjobs", "compat31", "compat32", "compat40", "compat41", "compat42", "compat43", "compat44", "direxpand", "dirspell", "execfail", "extdebug", "gnu_errfmt", "histreedit", "histverify", "huponexit", "inherit_errexit", "lithist", "localvar_inherit", "localvar_unset", "login_shell", "mailwarn", "no_empty_cmd_completion", "noexpand_translation", "progcomp_alias", "restricted_shell", "shift_verbose", "varredir_close", NULL };
static int sp_pipe_status[64] = { 0 }; static int sp_pipe_status_n = 1;
static void sp_set_pipestatus(const int *v, int n) { if (n < 1) n = 1; if (n > 64) n = 64; for (int i = 0; i < n; i++) sp_pipe_status[i] = v[i]; sp_pipe_status_n = n; }
static int sp_pipe_collect(Cmd *c, Cmd **st, int *n)
{
    if (!c) return 0;
    if (c->kind == C_PIPE && c->neg == 0 && !c->redirs) { if (!sp_pipe_collect(c->left, st, n)) return 0; if (!sp_pipe_collect(c->right, st, n)) return 0; return 1; }
    if (c->kind == C_PIPE) return 0;
    if (*n >= 32) return 0; st[(*n)++] = c; return 1;
}
static void child_exit(int c) { fflush(stdout); fflush(stderr); _exit(c); }
#define SP_MAX_KIDS 64
static pid_t sp_kids[SP_MAX_KIDS];
static volatile sig_atomic_t sp_nkids = 0;
static char *sp_sig_traps[65];
static volatile sig_atomic_t sp_pending_sig[65];
static int sp_in_sig_trap = 0;
static char *sp_exec_argv0_override = NULL;
static int sp_exec_login_flag = 0;
static int sp_exec_clear_env_flag = 0;
static char *sp_trap_debug = NULL;
static int sp_in_debug_trap = 0;
static int sp_pipe_child_skip_debug = 0;
static int sp_in_pipe_child = 0;
static unsigned char sp_ret_frame_armed[128];
static unsigned char sp_frame_traced[128];
static void sp_run_debug_entry(const char *name);
static int sp_debug_allowed_now(void);
static void sp_arith_dbg_text(const char *expr, char *out, size_t n);
static void sp_pipe_debug_prepare_stage(Cmd *st, unsigned char *emitted);
static int sp_return_prev_status = 0;
static char *sp_verbose_src = NULL;
static size_t sp_verbose_len = 0, sp_verbose_off = 0;
static int sp_verbose_next = 1, sp_verbose_total = 0, sp_exec_max_line = 1, sp_current_top_line = 1;
static void sp_verbose_set_source(const char *src)
{
    free(sp_verbose_src); size_t vsl = src ? strlen(src) : 0; sp_verbose_src = (char *)malloc(vsl + 1); if (vsl) memcpy(sp_verbose_src, src, vsl); sp_verbose_src[vsl] = 0;
    sp_verbose_len = vsl; sp_verbose_off = 0; sp_verbose_next = 1; sp_exec_max_line = 1;
    int lines = 0; for (size_t i = 0; i < sp_verbose_len; i++) if (sp_verbose_src[i] == '\n') lines++;
    if (sp_verbose_len && sp_verbose_src[sp_verbose_len - 1] != '\n') lines++;
    sp_verbose_total = lines;
}
static void sp_verbose_seek_line(int line)
{
    if (line < 1) line = 1;
    size_t off = 0; int cur = 1;
    while (cur < line && off < sp_verbose_len) { if (sp_verbose_src[off] == '\n') cur++; off++; }
    sp_verbose_off = off; sp_verbose_next = cur;
}
static void sp_verbose_print_upto(int line)
{
    if (!sp_verbose_src) return;
    if (line > sp_verbose_total) line = sp_verbose_total;
    while (sp_verbose_next <= line && sp_verbose_off < sp_verbose_len) {
        const char *st = sp_verbose_src + sp_verbose_off;
        const char *nl = memchr(st, '\n', sp_verbose_len - sp_verbose_off);
        size_t ll = nl ? (size_t)(nl - st) : (sp_verbose_len - sp_verbose_off);
        if (ll) fwrite(st, 1, ll, stderr);
        fputc('\n', stderr);
        if (nl) sp_verbose_off += ll + 1; else sp_verbose_off = sp_verbose_len;
        sp_verbose_next++;
    }
}
#ifndef __ANDOC_WINDOWS__
static int sp_child_proc = 0;
static void sp_enter_child(void) { if (!sp_child_proc) { setpgid(0, 0); } sp_child_proc = 1; }
#else
static void sp_enter_child(void) { }
#endif
static void sp_add_kid(pid_t p) { if (p <= 0) return; int n = (int)sp_nkids; if (n < SP_MAX_KIDS) {
#ifndef __ANDOC_WINDOWS__
    if (!sp_child_proc) setpgid(p, p);
#endif
    sp_kids[n] = p; sp_nkids = n + 1; } }
static void sp_del_kid(pid_t p) { int n = (int)sp_nkids; for (int i = 0; i < n; i++) if (sp_kids[i] == p) { sp_kids[i] = sp_kids[n - 1]; sp_kids[n - 1] = 0; sp_nkids = n - 1; return; } }
typedef struct SpBgJob { pid_t pid; int status; int done; } SpBgJob;
static SpBgJob sp_jobs[128]; static int sp_job_n = 0; static pid_t sp_last_bg_pid = 0;
static void sp_job_add(pid_t p) { if (sp_job_n >= 128) { int w = 0; for (int i = 0; i < sp_job_n; i++) if (!sp_jobs[i].done) sp_jobs[w++] = sp_jobs[i]; sp_job_n = w; } if (sp_job_n < 128) { sp_jobs[sp_job_n].pid = p; sp_jobs[sp_job_n].status = 0; sp_jobs[sp_job_n].done = 0; sp_job_n++; } sp_last_bg_pid = p; }
static int sp_ws_status(int st) { return WIFEXITED(st) ? WEXITSTATUS(st) : (WIFSIGNALED(st) ? 128 + WTERMSIG(st) : 1); }
static void sp_signal_cleanup(int sig)
{
    int n = (int)sp_nkids;
    for (int i = 0; i < n; i++) if (sp_kids[i] > 0) {
#ifndef __ANDOC_WINDOWS__
        kill(-sp_kids[i], SIGKILL);
#endif
        kill(sp_kids[i], SIGKILL);
    }
    _exit(128 + sig);
}
static void sp_sig_dispatch(int sig)
{
    if (sig > 0 && sig < 65) sp_pending_sig[sig] = 1;
}
static void sp_install_handlers(void)
{
    signal(SIGINT, sp_signal_cleanup);
    signal(SIGTERM, sp_signal_cleanup);
#ifdef SIGHUP
    signal(SIGHUP, sp_signal_cleanup);
#endif
}
static void sp_sig_install(int sn, const char *action)
{
#ifndef __ANDOC_WINDOWS__
    if (sn <= 0 || sn > 64) return;
    if (sn == SIGKILL || sn == SIGSTOP) return;
    if (!action) {
        sp_pending_sig[sn] = 0;
        if (sn == SIGINT || sn == SIGTERM) signal(sn, sp_signal_cleanup);
#ifdef SIGHUP
        else if (sn == SIGHUP) signal(sn, sp_signal_cleanup);
#endif
        else if (sn < 32) signal(sn, SIG_DFL);
        return;
    }
    if (action[0] == 0) { signal(sn, SIG_IGN); sp_pending_sig[sn] = 0; return; }
    if (sn < 32) { sp_pending_sig[sn] = 0; signal(sn, sp_sig_dispatch); }
#else
    (void)sn; (void)action;
#endif
}

static char *dupstr(const char *s) { return pc_strdup(s ? s : ""); }
#define SP_REMATCH_MAX 16
static char *sp_rematch[SP_REMATCH_MAX]; static int sp_rematch_n = 0;
#define SP_CALL_MAX 128
typedef struct { char name[128]; const char *call_file; const char *body_file; int call_line; } SpCallFrame;
static SpCallFrame sp_calls[SP_CALL_MAX]; static int sp_call_n = 0; static int sp_call_bias = 0;
static void sp_call_init_main(const char *file) { memset(sp_calls, 0, sizeof(sp_calls)); sp_call_n = 1; sp_call_bias = 0; sp_calls[0].call_file = file; sp_calls[0].body_file = file; }
static int sp_dirstack_count(void); static const char *sp_dirstack_at(int idx);
static int sp_alias_count_var(void); static const char *sp_alias_value_var(const char *name); static char *sp_alias_join_values(void);
static int sp_hash_count_var(void); static const char *sp_hash_value_var(const char *name); static char *sp_hash_join_values(void);
static int sp_fs_scriptmode(void) { return sp_call_n > 0 && sp_calls[0].call_file != NULL; }
static int sp_nfunc_frames(void) { return sp_call_n > 1 ? sp_call_n - 1 : 0; }
static int sp_funcname_count(void) { int nf = sp_nfunc_frames(); return nf + ((nf > 0 && sp_fs_scriptmode()) ? 1 : 0); }
static const char *sp_funcname_at(int idx)
{
    int nf = sp_nfunc_frames(), cnt = sp_funcname_count();
    if (idx < 0) idx = cnt + idx;
    if (idx < 0 || idx >= cnt) return "";
    if (idx < nf) return sp_calls[sp_call_n - 1 - idx].name;
    return "main";
}
static int sp_bashsource_count(void) { int nf = sp_nfunc_frames(); return nf + (sp_fs_scriptmode() ? 1 : 0); }
static int sp_bashlineno_count(void) { int nf = sp_nfunc_frames(); return nf + (sp_fs_scriptmode() ? 1 : 0); }
static int sp_bashlineno_val(int idx)
{
    int nf = sp_nfunc_frames(), cnt = sp_bashlineno_count();
    if (idx < 0) idx = cnt + idx;
    if (idx < 0 || idx >= cnt) return -1;
    if (idx == nf) return 0;
    return sp_calls[sp_call_n - 1 - idx].call_line + sp_call_bias;
}
static const char *sp_bashsource_at(int idx)
{
    int nf = sp_nfunc_frames(), cnt = sp_bashsource_count();
    if (idx < 0) idx = cnt + idx;
    if (idx < 0 || idx >= cnt) return "";
    if (idx < nf) { const char *bf = sp_calls[sp_call_n - 1 - idx].body_file; return bf ? bf : ""; }
    return sp_calls[0].body_file ? sp_calls[0].body_file : "";
}
static void sp_rematch_clear(void) { for (int i = 0; i < SP_REMATCH_MAX; i++) { free(sp_rematch[i]); sp_rematch[i] = NULL; } sp_rematch_n = 0; }
static void sp_rematch_set(const char *text, const int *caps, int ngroups)
{
    sp_rematch_clear();
    if (!text || !caps) return;
    int n = ngroups + 1; if (n > SP_REMATCH_MAX) n = SP_REMATCH_MAX;
    for (int i = 0; i < n; i++) {
        int st = caps[2 * i], en = caps[2 * i + 1];
        if (st >= 0 && en >= st) { size_t len = (size_t)(en - st); char *t = (char *)malloc(len + 1); if (t) { memcpy(t, text + st, len); t[len] = 0; sp_rematch[i] = t; } else sp_rematch[i] = dupstr(""); }
        else sp_rematch[i] = dupstr("");
    }
    sp_rematch_n = n;
}
char *trim_crlf(char *s) { size_t n = strlen(s); while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r')) s[--n] = 0; return s; }
static char sp_dyn_bufs[20][1024]; static int sp_dyn_slot = 0; static int sp_subshell_depth = 0;
static char *sp_dyn_store(const char *v) { sp_dyn_slot = (sp_dyn_slot + 1) % 20; strncpy(sp_dyn_bufs[sp_dyn_slot], v, 1023); sp_dyn_bufs[sp_dyn_slot][1023] = 0; return sp_dyn_bufs[sp_dyn_slot]; }
static unsigned long long sp_rand_state = 0;
static unsigned long long sp_rand_next(void)
{
    if (!sp_rand_state) sp_rand_state = ((unsigned long long)time(NULL) ^ ((unsigned long long)getpid() << 17) ^ 0x9e3779b97f4a7c15ULL);
    unsigned long long x = sp_rand_state; x ^= x << 13; x ^= x >> 7; x ^= x << 17; sp_rand_state = x; return x;
}
static time_t sp_seconds_start = 0; static long long sp_seconds_base = 0;
static const char *sp_set_names[] = { "allexport", "braceexpand", "emacs", "errexit", "errtrace", "functrace", "hashall", "histexpand", "history", "ignoreeof", "interactive-comments", "keyword", "monitor", "noclobber", "noexec", "noglob", "nolog", "notify", "nounset", "onecmd", "physical", "pipefail", "posix", "privileged", "verbose", "vi", "xtrace", NULL };
/* extra state bits: braceexpand=1, hashall=6, interactive-comments=10 default on; other non-modeled names keep state only */
static int sp_set_is_enabled(int i)
{
    switch (i) { case 0: return sh.opt_a; case 3: return sh.opt_e; case 13: return sh.opt_C; case 15: return sh.opt_f; case 18: return sh.opt_u; case 21: return sh.pipefail; case 26: return sh.opt_x; default: return (int)((sh.opt_extra >> i) & 1u); }
}
static void sp_set_enable(int i, int on)
{
    if (i == 24) {
        int was = (int)((sh.opt_extra >> 24) & 1u);
        if (on) sh.opt_extra |= (1u << i); else sh.opt_extra &= ~(1u << i);
        if (on && !was) { int up = sp_current_top_line > 0 ? sp_current_top_line : sp_line; sp_verbose_seek_line(up + 1); }
        return;
    }
    switch (i) { case 0: sh.opt_a = on; break; case 3: sh.opt_e = on; break; case 13: sh.opt_C = on; break; case 15: sh.opt_f = on; break; case 18: sh.opt_u = on; break; case 21: sh.pipefail = on; break; case 26: sh.opt_x = on; break; default: if (on) sh.opt_extra |= (1u << i); else sh.opt_extra &= ~(1u << i); break; }
}
static int sp_noexec(void) { return (sh.opt_extra & (1u << 14)) != 0; }
static int sp_set_flag_index(char c)
{
    switch (c) { case 'a': return 0; case 'B': return 1; case 'e': return 3; case 'E': return 4; case 'T': return 5; case 'h': return 6; case 'H': return 7; case 'k': return 11; case 'm': return 12; case 'C': return 13; case 'n': return 14; case 'f': return 15; case 'b': return 17; case 'u': return 18; case 't': return 19; case 'P': return 20; case 'p': return 23; case 'v': return 24; case 'x': return 26; default: return -1; }
}
static char *sp_dyn_shellopts(void)
{
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); int first = 1;
    for (int i = 0; sp_set_names[i]; i++) if (sp_set_is_enabled(i)) { if (!first) pc_buf_appendc(&b, ':'); first = 0; pc_buf_append(&b, sp_set_names[i], strlen(sp_set_names[i])); }
    size_t n = b.len; char *r = pc_buf_take(&b, &n); char *res = sp_dyn_store(r ? r : ""); free(r); return res;
}
static char *sp_dyn_bashopts(void)
{
    const char *sel[64]; int cnt = 0;
    for (int i = 0; sp_shopt_names[i] && cnt < 64; i++) if ((sp_shopt_opts >> i) & 1) sel[cnt++] = sp_shopt_names[i];
    for (int i = 1; i < cnt; i++) { const char *t = sel[i]; int j = i - 1; while (j >= 0 && strcmp(sel[j], t) > 0) { sel[j + 1] = sel[j]; j--; } sel[j + 1] = t; }
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    for (int i = 0; i < cnt; i++) { if (i) pc_buf_appendc(&b, ':'); pc_buf_append(&b, sel[i], strlen(sel[i])); }
    size_t n = b.len; char *r = pc_buf_take(&b, &n); char *res = sp_dyn_store(r ? r : ""); free(r); return res;
}

static const char *sp_ro_names[256]; static int sp_ro_count = 0;
static const char *sp_int_names[256]; static int sp_int_count = 0; static int sp_in_int_assign = 0;
static char sp_ar_detail[640]; static int sp_ar_depth = 0; static int sp_no_tilde_expand = 0;
static void sp_ar_lit_error(const char *kind, const char *src, const char *start, const char *end)
{
    if (!src) src = "";
    if (!start) start = end ? end : src;
    int tl = (end && end >= start) ? (int)(end - start) : 0;
    if (tl > 200) tl = 200;
    snprintf(sp_ar_detail, sizeof(sp_ar_detail), "%.*s: %s (error token is \"%.*s\")", tl, start, kind, tl, start);
}
static long long arith(const char *s, int *bad);
static int sp_is_readonly(const char *n) { for (int i = 0; i < sp_ro_count; i++) if (!strcmp(sp_ro_names[i], n)) return 1; return 0; }
static void sp_mark_readonly(const char *n) { if (!sp_is_readonly(n) && sp_ro_count < 256) sp_ro_names[sp_ro_count++] = dupstr(n); }
static void sp_unmark_readonly(const char *n) { for (int i = 0; i < sp_ro_count; i++) if (!strcmp(sp_ro_names[i], n)) { for (int j = i; j + 1 < sp_ro_count; j++) sp_ro_names[j] = sp_ro_names[j + 1]; sp_ro_count--; return; } }
static int sp_is_integer(const char *n) { for (int i = 0; i < sp_int_count; i++) if (!strcmp(sp_int_names[i], n)) return 1; return 0; }
static void sp_mark_integer(const char *n) { if (!sp_is_integer(n) && sp_int_count < 256) sp_int_names[sp_int_count++] = dupstr(n); }
static void sp_unmark_integer(const char *n) { for (int i = 0; i < sp_int_count; i++) if (!strcmp(sp_int_names[i], n)) { for (int j = i; j + 1 < sp_int_count; j++) sp_int_names[j] = sp_int_names[j + 1]; sp_int_count--; return; } }
static const char *sp_upper_names[256]; static int sp_upper_count = 0;
static const char *sp_lower_names[256]; static int sp_lower_count = 0;
static int sp_is_upper(const char *n) { for (int i = 0; i < sp_upper_count; i++) if (!strcmp(sp_upper_names[i], n)) return 1; return 0; }
static int sp_is_lower(const char *n) { for (int i = 0; i < sp_lower_count; i++) if (!strcmp(sp_lower_names[i], n)) return 1; return 0; }
static void sp_mark_upper(const char *n) { if (!sp_is_upper(n) && sp_upper_count < 256) sp_upper_names[sp_upper_count++] = dupstr(n); }
static void sp_mark_lower(const char *n) { if (!sp_is_lower(n) && sp_lower_count < 256) sp_lower_names[sp_lower_count++] = dupstr(n); }
static void sp_unmark_upper(const char *n) { for (int i = 0; i < sp_upper_count; i++) if (!strcmp(sp_upper_names[i], n)) { for (int j = i; j + 1 < sp_upper_count; j++) sp_upper_names[j] = sp_upper_names[j + 1]; sp_upper_count--; return; } }
static void sp_unmark_lower(const char *n) { for (int i = 0; i < sp_lower_count; i++) if (!strcmp(sp_lower_names[i], n)) { for (int j = i; j + 1 < sp_lower_count; j++) sp_lower_names[j] = sp_lower_names[j + 1]; sp_lower_count--; return; } }
static const char *sp_ref_names[256]; static int sp_ref_count = 0; static int sp_ref_get_depth = 0;
static int sp_is_ref(const char *n) { for (int i = 0; i < sp_ref_count; i++) if (!strcmp(sp_ref_names[i], n)) return 1; return 0; }
static void sp_mark_ref(const char *n) { if (!sp_is_ref(n) && sp_ref_count < 256) sp_ref_names[sp_ref_count++] = dupstr(n); }
static void sp_unmark_ref(const char *n) { for (int i = 0; i < sp_ref_count; i++) if (!strcmp(sp_ref_names[i], n)) { for (int j = i; j + 1 < sp_ref_count; j++) sp_ref_names[j] = sp_ref_names[j + 1]; sp_ref_count--; return; } }
static void sp_arr_free(ArrEnt *e) { while (e) { ArrEnt *n = e->next; free(e->val); free(e); e = n; } }
static ArrEnt *sp_arr_clone(const ArrEnt *e) { ArrEnt head; memset(&head, 0, sizeof(head)); ArrEnt *tail = &head; for (; e; e = e->next) { ArrEnt *n = calloc(1, sizeof(ArrEnt)); n->idx = e->idx; n->val = dupstr(e->val ? e->val : ""); tail->next = n; tail = n; } return head.next; }
static ArrEnt *sp_arr_find(const ArrEnt *e, long long idx) { for (; e; e = e->next) if (e->idx == idx) return (ArrEnt *)e; return NULL; }
static int sp_arr_count(const ArrEnt *e) { int n = 0; for (; e; e = e->next) n++; return n; }
static Var *sp_arr_var_for_write(const char *name);
static int sp_assign_array_word(Cmd *c, Word *w, const char *name, int append);
static long long sp_arr_max(const ArrEnt *e) { long long m = -1; for (; e; e = e->next) if (e->idx > m) m = e->idx; return m; }
static const char *sp_arr_get(Var *v, long long idx);
static void sp_arr_sync(Var *v) { ArrEnt *z = sp_arr_find(v->arr, 0); free(v->val); v->val = dupstr((v->is_array && z) ? z->val : ""); }
static void sp_arr_setval(Var *v, long long idx, const char *val) { if (!v->is_array) { v->is_array = 1; v->arr = NULL; } if (idx < 0) idx = 0; ArrEnt **pp = &v->arr; while (*pp && (*pp)->idx < idx) pp = &(*pp)->next; if (*pp && (*pp)->idx == idx) { free((*pp)->val); (*pp)->val = dupstr(val ? val : ""); } else { ArrEnt *n = calloc(1, sizeof(ArrEnt)); n->idx = idx; n->val = dupstr(val ? val : ""); n->next = *pp; *pp = n; } sp_arr_sync(v); }
static void sp_arr_remove(Var *v, long long idx) { ArrEnt **pp = &v->arr; while (*pp) { ArrEnt *e = *pp; if (e->idx == idx) { *pp = e->next; free(e->val); free(e); break; } pp = &e->next; } sp_arr_sync(v); }
static void sp_arr_clear(Var *v) { sp_arr_free(v->arr); v->arr = NULL; v->is_array = 1; sp_arr_sync(v); }
Var *vfind(const char *n);
static const char *sp_ref_resolve(const char *n) { const char *cur = n; for (int d = 0; d < 16 && sp_is_ref(cur); d++) { Var *v = vfind(cur); if (!v || !v->val || !*v->val) return cur; cur = v->val; } return cur; }
Var *vfind(const char *n) { for (Var *v = sh.vars; v; v = v->next) if (!strcmp(v->name, n)) return v; return NULL; }
char *var_get(const char *n)
{
    if (sp_is_ref(n)) { if (sp_ref_get_depth >= 16) return NULL; const char *rt = sp_ref_resolve(n); sp_ref_get_depth++; char *rr = var_get(rt); sp_ref_get_depth--; return rr; }
    if (!strcmp(n, "RANDOM")) { char b[32]; snprintf(b, sizeof(b), "%u", (unsigned)(sp_rand_next() & 0x7fff)); return (char *)sp_dyn_store(b); }
    if (!strcmp(n, "SRANDOM")) { char b[32]; snprintf(b, sizeof(b), "%u", (unsigned)(sp_rand_next() & 0xffffffffULL)); return (char *)sp_dyn_store(b); }
    if (!strcmp(n, "SECONDS")) { time_t now = time(NULL); if (!sp_seconds_start) sp_seconds_start = now; char b[32]; snprintf(b, sizeof(b), "%lld", sp_seconds_base + (long long)(now - sp_seconds_start)); return (char *)sp_dyn_store(b); }
    if (!strcmp(n, "LINENO")) { char b[32]; snprintf(b, sizeof(b), "%d", sp_line > 0 ? sp_line : 1); return (char *)sp_dyn_store(b); }
    if (!strcmp(n, "UID")) { char b[32]; snprintf(b, sizeof(b), "%ld", (long)getuid()); return (char *)sp_dyn_store(b); }
    if (!strcmp(n, "EUID")) { char b[32]; snprintf(b, sizeof(b), "%ld", (long)geteuid()); return (char *)sp_dyn_store(b); }
    if (!strcmp(n, "PPID")) { char b[32]; snprintf(b, sizeof(b), "%ld", (long)getppid()); return (char *)sp_dyn_store(b); }
    if (!strcmp(n, "BASHPID")) { char b[32]; snprintf(b, sizeof(b), "%ld", (long)getpid()); return (char *)sp_dyn_store(b); }
    if (!strcmp(n, "BASH_SUBSHELL")) { char sb[24]; snprintf(sb, sizeof(sb), "%d", sp_subshell_depth); return sp_dyn_store(sb); }
    if (!strcmp(n, "PIPESTATUS")) { char b[32]; snprintf(b, sizeof(b), "%d", sp_pipe_status[0]); return sp_dyn_store(b); }
    if (!strcmp(n, "BASH_REMATCH")) return sp_rematch_n > 0 && sp_rematch[0] ? sp_rematch[0] : "";
    if (!strcmp(n, "BASH_SOURCE")) return (char *)sp_bashsource_at(0);
    if (!strcmp(n, "DIRSTACK")) return (char *)sp_dirstack_at(0);
    if (!strcmp(n, "BASH_LINENO")) { int lv = sp_bashlineno_val(0); if (lv < 0) return ""; char lb[24]; snprintf(lb, sizeof(lb), "%d", lv); return sp_dyn_store(lb); }
    if (!strcmp(n, "BASHOPTS")) return sp_dyn_bashopts();
    if (!strcmp(n, "EPOCHSECONDS")) { char b[32]; snprintf(b, sizeof(b), "%lld", (long long)time(NULL)); return (char *)sp_dyn_store(b); }
    if (!strcmp(n, "EPOCHREALTIME")) { struct timespec ts; memset(&ts, 0, sizeof(ts)); if (timespec_get(&ts, TIME_UTC) != TIME_UTC) { ts.tv_sec = time(NULL); ts.tv_nsec = 0; } char b[64]; snprintf(b, sizeof(b), "%lld.%06ld", (long long)ts.tv_sec, (long)(ts.tv_nsec / 1000)); return (char *)sp_dyn_store(b); }
    Var *v = vfind(n); if (v) return v->val;
    if (!strcmp(n, "SHELLOPTS")) return sp_dyn_shellopts();
    if (!strcmp(n, "OSTYPE")) return "linux-gnu";
    if (!strcmp(n, "MACHTYPE")) return "x86_64-pc-linux-gnu";
    if (!strcmp(n, "HOSTTYPE")) return "x86_64";
    if (!strcmp(n, "HOSTNAME")) { char hn[256]; if (gethostname(hn, sizeof(hn)) != 0) hn[0] = 0; hn[sizeof(hn) - 1] = 0; return sp_dyn_store(hn); }
    return NULL;
}
void var_set(const char *n, const char *val, int exported)
{
    if (!strcmp(n, "RANDOM")) { unsigned long long seed = strtoull(val ? val : "0", NULL, 10); sp_rand_state = seed ? seed : 0x9e3779b97f4a7c15ULL; return; }
    if (!strcmp(n, "SECONDS")) { sp_seconds_base = strtoll(val ? val : "0", NULL, 10); sp_seconds_start = time(NULL); return; }
    if (!strcmp(n, "UID") || !strcmp(n, "EUID") || !strcmp(n, "GID") || !strcmp(n, "EGID") || !strcmp(n, "PPID") || !strcmp(n, "BASHPID")) { sp_err(0, "%s: readonly variable", n); sh.exit_req = 1; sh.exit_code = 1; return; }
    if (sp_is_ref(n)) { n = sp_ref_resolve(n); }
    if (sp_is_readonly(n)) { sp_err(0, "%s: readonly variable", n); sh.exit_req = 1; sh.exit_code = 1; return; }
    if (sh.opt_a) exported = 1;
    char numbuf[32];
    if (sp_is_integer(n) && !sp_in_int_assign) {
        sp_in_int_assign++;
        int ibad = 0; long long iv = 0; const char *vt = val ? val : ""; while (*vt == ' ' || *vt == '\t' || *vt == '\n' || *vt == '\r') vt++;
        if (*vt) iv = arith(vt, &ibad);
        sp_in_int_assign--;
        if (ibad) { if (!(sh.exit_req && sh.exit_code == 127)) { if (sp_ar_detail[0]) sp_err(sp_line, "%s", sp_ar_detail); else sp_err(sp_line, "arithmetic syntax error: %s", val ? val : ""); sh.exit_req = 1; sh.exit_code = 1; } return; }
        snprintf(numbuf, sizeof(numbuf), "%lld", iv); val = numbuf;
    }
    char *foldbuf = NULL;
    if (sp_is_upper(n) || sp_is_lower(n)) {
        size_t flen = strlen(val); foldbuf = (char *)malloc(flen + 1); int up = sp_is_upper(n);
        for (size_t fi = 0; fi < flen; fi++) { unsigned char fc = (unsigned char)val[fi]; foldbuf[fi] = (char)(up ? toupper(fc) : tolower(fc)); }
        foldbuf[flen] = 0; val = foldbuf;
    }
    Var *v = vfind(n);
    if (v && v->is_array) { sp_arr_setval(v, 0, val); if (exported) v->exported = 1; free(foldbuf); return; }
    if (!v) { v = calloc(1, sizeof(Var)); v->name = dupstr(n); v->next = sh.vars; sh.vars = v; }
    free(v->val); v->val = dupstr(val); if (exported) v->exported = 1; free(foldbuf);
}
void var_unset(const char *n) { Var **p = &sh.vars; while (*p) { Var *v = *p; if (!strcmp(v->name, n)) { *p = v->next; free(v->name); free(v->val); sp_arr_free(v->arr); free(v); } else p = &v->next; } }
static void var_export_all(void)
{
    for (Var *v = sh.vars; v; v = v->next) if (v->exported) { setenv(v->name, v->val, 1); continue; }
    /* exported variables not in our table are removed from environ only when known unexported */
}

/* what a new process would not get: unexported variables and functions, set options, traps, loop and function state */
static void sp_ns_as_new_process(void)
{
    for (Var **v = &sh.vars; *v; ) { Var *d = *v; if (d->exported) { v = &d->next; continue; } *v = d->next; free(d->name); free(d->val); sp_arr_free(d->arr); free(d); }
    { Func *keep = NULL, **t = &keep; for (Func *f = sh.funcs; f; f = f->next) if (f->exported) { Func *n = (Func *)calloc(1, sizeof(Func)); *n = *f; n->name = dupstr(f->name); n->next = NULL; *t = n; t = &n->next; } sh.funcs = keep; }
    sh.opt_a = sh.opt_e = sh.opt_u = sh.opt_x = sh.opt_f = sh.opt_C = sh.pipefail = 0; sh.no_errexit = 0;
    free(sh.trap_exit); sh.trap_exit = NULL; sh.trap_err = sh.trap_ret = NULL;
    sh.locals = NULL; sh.func_depth = sh.loop_depth = 0;
    var_set("IFS", " \t\n", 0); var_set("OPTIND", "1", 0); var_set("PS4", "+ ", 0);
}

#ifdef __ANDOC_WINDOWS__
static Var *sp_clone_vars(Var *src) { Var head; memset(&head, 0, sizeof(head)); Var *tail = &head; for (; src; src = src->next) { Var *v = (Var *)calloc(1, sizeof(Var)); v->name = dupstr(src->name); v->val = dupstr(src->val); v->exported = src->exported; v->is_array = src->is_array; v->arr = sp_arr_clone(src->arr); tail->next = v; tail = v; } return head.next; }
static void sp_free_vars(Var *v) { while (v) { Var *n = v->next; free(v->name); free(v->val); sp_arr_free(v->arr); free(v); v = n; } }
typedef struct NativeSnap { Shell saved; char cwd[1400]; int havecwd; } NativeSnap;
static NativeSnap sp_ns_begin(void)
{
    NativeSnap ns; memset(&ns, 0, sizeof(ns)); ns.saved = sh;
    ns.saved.vars = sp_clone_vars(sh.vars);
    if (sh.nargs > 0) {
        ns.saved.args = (char **)malloc(sizeof(char *) * (size_t)sh.nargs);
        char **runargs = (char **)malloc(sizeof(char *) * (size_t)sh.nargs);
        for (int i = 0; i < sh.nargs; i++) { ns.saved.args[i] = dupstr(sh.args[i]); runargs[i] = dupstr(sh.args[i]); }
        sh.args = runargs;
    } else { ns.saved.args = NULL; sh.args = NULL; }
    ns.saved.arg0 = sh.arg0 ? dupstr(sh.arg0) : NULL; sh.arg0 = ns.saved.arg0 ? dupstr(ns.saved.arg0) : NULL;
    ns.saved.trap_exit = sh.trap_exit ? dupstr(sh.trap_exit) : NULL;
    ns.havecwd = getcwd(ns.cwd, sizeof(ns.cwd)) != NULL;
    sh.exit_req = 0; sh.exit_code = 0; sh.ret_flag = 0; sh.brk = 0; sh.cont = 0;
    return ns;
}
static int sp_ns_end(NativeSnap *ns, int r)
{
    int code = sh.exit_req ? sh.exit_code : r;
    if (ns->havecwd) { if (chdir(ns->cwd) != 0) { } }
    sp_free_vars(sh.vars); sh.vars = ns->saved.vars;
    { Func *cur = sh.funcs; while (cur && cur != ns->saved.funcs) { Func *n = cur->next; free(cur->name); free(cur); cur = n; } sh.funcs = ns->saved.funcs; }
    if (sh.args) { for (int i = 0; i < sh.nargs; i++) free(sh.args[i]); free(sh.args); }
    sh.args = ns->saved.args; sh.nargs = ns->saved.nargs;
    free(sh.arg0); sh.arg0 = ns->saved.arg0;
    free(sh.trap_exit); sh.trap_exit = ns->saved.trap_exit;
    sh = ns->saved;
    sh.brk = 0; sh.cont = 0;
    return code;
}
#endif

/* ---------------------------- extglob matching ---------------------------- */
static int sp_eg_match(const char *p, const char *s);
static const char *sp_eg_close(const char *open)
{
    int depth = 1; const char *q = open + 1;
    while (*q) {
        if (*q == '\\' && q[1]) { q += 2; continue; }
        if (*q == '(') depth++;
        else if (*q == ')') { depth--; if (!depth) return q; }
        q++;
    }
    return NULL;
}
static int sp_eg_any_full(const char *inside, const char *s)
{
    const char *a = inside; int depth = 0;
    for (const char *q = inside;; q++) {
        if (*q == '\\' && q[1]) { q++; continue; }
        if (*q == '(') depth++;
        else if (*q == ')' && depth > 0) depth--;
        if ((*q == '|' && depth == 0) || *q == '\0') {
            size_t l = (size_t)(q - a); char *seg = (char *)malloc(l + 1); memcpy(seg, a, l); seg[l] = 0;
            int hit = sp_eg_match(seg, s); free(seg);
            if (hit) return 1;
            if (*q == '\0') break;
            a = q + 1;
        }
    }
    return 0;
}
static int sp_eg_any_tail(const char *inside, const char *tail, const char *s)
{
    const char *a = inside; int depth = 0;
    for (const char *q = inside;; q++) {
        if (*q == '\\' && q[1]) { q++; continue; }
        if (*q == '(') depth++;
        else if (*q == ')' && depth > 0) depth--;
        if ((*q == '|' && depth == 0) || *q == '\0') {
            size_t l = (size_t)(q - a), tl = strlen(tail); char *comb = (char *)malloc(l + tl + 1);
            memcpy(comb, a, l); memcpy(comb + l, tail, tl + 1);
            int hit = sp_eg_match(comb, s); free(comb);
            if (hit) return 1;
            if (*q == '\0') break;
            a = q + 1;
        }
    }
    return 0;
}
static int sp_eg_plus(const char *inside, const char *tail, const char *s)
{
    const char *a = inside; int depth = 0;
    for (const char *q = inside;; q++) {
        if (*q == '\\' && q[1]) { q++; continue; }
        if (*q == '(') depth++;
        else if (*q == ')' && depth > 0) depth--;
        if ((*q == '|' && depth == 0) || *q == '\0') {
            size_t l = (size_t)(q - a); char *seg = (char *)malloc(l + 1); memcpy(seg, a, l); seg[l] = 0;
            size_t sl = strlen(s);
            for (size_t k = 1; k <= sl; k++) {
                char *pre = (char *)malloc(k + 1); memcpy(pre, s, k); pre[k] = 0;
                int hit = sp_eg_match(seg, pre); free(pre);
                if (hit && (sp_eg_match(tail, s + k) || sp_eg_plus(inside, tail, s + k))) { free(seg); return 1; }
            }
            free(seg);
            if (*q == '\0') break;
            a = q + 1;
        }
    }
    return 0;
}
static int sp_eg_not(const char *inside, const char *tail, const char *s)
{
    if (!*tail) return !sp_eg_any_full(inside, s);
    size_t sl = strlen(s);
    for (size_t k = 0; k <= sl; k++) {
        if (!sp_eg_match(tail, s + k)) continue;
        char *pre = (char *)malloc(k + 1); memcpy(pre, s, k); pre[k] = 0;
        int excluded = sp_eg_any_full(inside, pre); free(pre);
        if (!excluded) return 1;
    }
    return 0;
}
static int sp_eg_match(const char *p, const char *s)
{
    while (*p) {
        char c = *p;
        if ((c == '@' || c == '?' || c == '*' || c == '+' || c == '!') && p[1] == '(') {
            const char *close = sp_eg_close(p + 1); if (!close) { if (c != *s) return 0; p++; if (*s) s++; continue; }
            size_t il = (size_t)(close - (p + 2)); char *inside = (char *)malloc(il + 1); memcpy(inside, p + 2, il); inside[il] = 0;
            const char *tail = close + 1; int res = 0;
            if (c == '@') res = sp_eg_any_tail(inside, tail, s);
            else if (c == '?') res = sp_eg_match(tail, s) || sp_eg_any_tail(inside, tail, s);
            else if (c == '+') res = sp_eg_plus(inside, tail, s);
            else if (c == '*') res = sp_eg_match(tail, s) || sp_eg_plus(inside, tail, s);
            else res = sp_eg_not(inside, tail, s);
            free(inside); return res;
        }
        if (c == '*') { while (*p == '*') p++; if (!*p) return 1; for (; *s; s++) if (sp_eg_match(p, s)) return 1; return sp_eg_match(p, ""); }
        if (c == '?') { if (!*s) return 0; p++; s++; continue; }
        if (c == '[') {
            const char *q = p + 1; int neg = 0; if (*q == '!' || *q == '^') { neg = 1; q++; }
            int hit = 0;
            while (*q && *q != ']') {
                if (q[1] == '-' && q[2] && q[2] != ']') { if ((unsigned char)*s >= (unsigned char)q[0] && (unsigned char)*s <= (unsigned char)q[2]) hit = 1; q += 3; }
                else { if (*s == *q) hit = 1; q++; }
            }
            if (*q != ']' || !*s || hit == neg) return 0; p = q + 1; s++; continue;
        }
        if (*p == '\\' && p[1]) p++;
        if (*p != *s) return 0; p++; if (*s) s++;
    }
    return !*s;
}

/* ---------------------------- glob matching ---------------------------- */
int glob_match(const char *p, const char *s)
{
    if (sp_shopt_opts & 1) return sp_eg_match(p, s);
    while (*p) {
        if (*p == '*') { while (*p == '*') p++; if (!*p) return 1; for (; *s; s++) if (glob_match(p, s)) return 1; return glob_match(p, ""); }
        if (*p == '?') { if (!*s) return 0; p++; s++; continue; }
        if (*p == '[') {
            const char *q = p + 1; int neg = 0; if (*q == '!' || *q == '^') { neg = 1; q++; }
            int hit = 0;
            while (*q && *q != ']') {
                if (q[1] == '-' && q[2] && q[2] != ']') { if ((unsigned char)*s >= (unsigned char)q[0] && (unsigned char)*s <= (unsigned char)q[2]) hit = 1; q += 3; }
                else { if (*s == *q) hit = 1; q++; }
            }
            if (*q != ']' || !*s || hit == neg) return 0; p = q + 1; s++; continue;
        }
        if (*p == '\\' && p[1]) p++;
        if (*p != *s) return 0; p++; if (*s) s++;
    }
    return !*s;
}

/* --------------------------- arithmetic evaluator --------------------------- */
typedef struct { const char *p; int bad; int noeval; const char *src; } Ar;
static long long ar_expr(Ar *a);
static long long ar_assign(Ar *a);
static void ar_ws(Ar *a) { while (isspace((unsigned char)*a->p)) a->p++; }
static void ar_store(Ar *a, const char *nm, long long v) { if (a->noeval || a->bad) return; char b[32]; snprintf(b, sizeof(b), "%lld", v); var_set(nm, b, 0); }
static int sp_ar_num_depth = 0;
static long long sp_ar_numvalue(const char *s, int *badout)
{
    if (!s) return 0;
    const char *q = s; while (isspace((unsigned char)*q)) q++;
    if (!*q) return 0;
    if (sp_ar_num_depth >= 64) { if (badout) *badout = 1; return 0; }
    sp_ar_num_depth++;
    int b = 0; long long v = arith(q, &b);
    sp_ar_num_depth--;
    if (b && badout) *badout = 1;
    return v;
}
static void sp_ar_syn_error(const char *kind, const char *src, const char *tok, const char *end)
{
    if (!src) src = "";
    const char *disp = src; while (*disp && isspace((unsigned char)*disp)) disp++;
    if (!tok) tok = end ? end : disp;
    int tl = (end && end >= tok) ? (int)(end - tok) : 0;
    if (tl < 0) tl = 0; if (tl > 200) tl = 200;
    snprintf(sp_ar_detail, sizeof(sp_ar_detail), "%s: %s (error token is \"%.*s\")", disp, kind, tl, tok);
}
static const char *sp_ar_op_suffix(const char *start, const char *e)
{
    static const char *ops[] = { "<<=", ">>=", "&&", "||", "==", "!=", "<=", ">=", "<<", ">>", "**", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "=", "+", "-", "*", "/", "%", "!", "~", "<", ">", "&", "|", "^", "?", ":", ",", NULL };
    for (int i = 0; ops[i]; i++) { size_t l = strlen(ops[i]); if ((size_t)(e - start) >= l && !memcmp(e - l, ops[i], l)) return e - l; }
    return NULL;
}
static void sp_ar_missing_operand(Ar *a)
{
    if (sp_ar_detail[0]) return;
    const char *p = a->p;
    if (*p == '\0') {
        const char *eorig = p; while (eorig > a->src && (eorig[-1] == '\n' || eorig[-1] == '\r')) eorig--;
        const char *e = eorig; while (e > a->src && isspace((unsigned char)e[-1])) e--;
        const char *op = sp_ar_op_suffix(a->src, e);
        if (op) sp_ar_syn_error("arithmetic syntax error: operand expected", a->src, op, eorig);
        else {
            const char *end = a->src + strlen(a->src); while (end > a->src && (end[-1] == '\n' || end[-1] == '\r')) end--;
            sp_ar_syn_error("arithmetic syntax error: operand expected", a->src, end, end);
        }
    } else if (*p == ')') {
        sp_ar_syn_error("arithmetic syntax error: operand expected", a->src, p, p + 1);
    } else {
        const char *end = a->src + strlen(a->src); while (end > p && (end[-1] == '\n' || end[-1] == '\r')) end--;
        sp_ar_syn_error("arithmetic syntax error: operand expected", a->src, p, end);
    }
}
static long long ar_prim(Ar *a)
{
    ar_ws(a);
    if (*a->p == '(') { a->p++; long long v = ar_expr(a); ar_ws(a); if (*a->p == ')') a->p++; return v; }
    if ((a->p[0] == '+' || a->p[0] == '-') && a->p[1] == a->p[0]) {
        char op = a->p[0]; const char *q = a->p + 2; while (isspace((unsigned char)*q)) q++;
        if (isalpha((unsigned char)*q) || *q == '_') {
            const char *ns = q; while (isalnum((unsigned char)*q) || *q == '_') q++;
            char nm[128]; size_t l = (size_t)(q - ns); if (l > 127) l = 127; memcpy(nm, ns, l); nm[l] = 0;
            char *ov = var_get(nm); if (!ov && sh.opt_u && !a->noeval) { sp_err(sp_line, "%s: unbound variable", nm); sh.exit_req = 1; sh.exit_code = 127; a->bad = 1; a->p = q; return 0; } int ob = 0; long long nv = (ov ? sp_ar_numvalue(ov, &ob) : 0) + (op == '+' ? 1 : -1); if (ob) a->bad = 1;
            ar_store(a, nm, nv); a->p = q; return nv;
        }
    }
    if (*a->p == '+') { a->p++; return ar_prim(a); }
    if (*a->p == '-') { a->p++; return -ar_prim(a); }
    if (*a->p == '!') { a->p++; return !ar_prim(a); }
    if (*a->p == '~') { a->p++; return ~ar_prim(a); }
    if (*a->p == '$') { a->p++; const char *s = a->p; while (isalnum((unsigned char)*a->p) || *a->p == '_') a->p++; char nm[128]; size_t n = (size_t)(a->p - s); if (n >= sizeof(nm)) n = sizeof(nm) - 1; memcpy(nm, s, n); nm[n] = 0; char *v = var_get(nm); if (!v && sh.opt_u && !a->noeval) { sp_err(sp_line, "%s: unbound variable", nm); sh.exit_req = 1; sh.exit_code = 127; a->bad = 1; return 0; } int vb = 0; long long vv = v ? sp_ar_numvalue(v, &vb) : 0; if (vb) a->bad = 1; return vv; }
    if (isdigit((unsigned char)*a->p)) {
        const char *q = a->p; unsigned long long base = 0; int nd = 0;
        while (isdigit((unsigned char)*q)) { base = base * 10 + (unsigned long long)(*q - '0'); q++; nd++; }
        if (*q == '#' && nd >= 1) {
            const char *bstart = a->p; q++;
            const char *tend = q; while (isalnum((unsigned char)*tend) || *tend == '_' || *tend == '@') tend++;
            if (base < 2 || base > 64) { a->bad = 1; sp_ar_lit_error("invalid arithmetic base", a->src, bstart, tend); a->p = tend; return 0; }
            unsigned long long v = 0; int n = 0;
            while (q < tend) {
                int d = -1; unsigned char ch = (unsigned char)*q;
                if (ch >= '0' && ch <= '9') d = ch - '0';
                else if (ch >= 'a' && ch <= 'z') d = 10 + ch - 'a';
                else if (ch >= 'A' && ch <= 'Z') d = base <= 36 ? 10 + ch - 'A' : 36 + ch - 'A';
                else if (ch == '@' && base > 36) d = 62; else if (ch == '_' && base > 36) d = 63;
                if (d < 0 || (unsigned long long)d >= base) break;
                v = v * base + (unsigned long long)d; q++; n++;
            }
            if (q < tend) { a->bad = 1; sp_ar_lit_error("value too great for base", a->src, bstart, tend); a->p = tend; return 0; }
            if (n == 0) {
                const char *after = a->p; after++; if (*after == '#') after++;
                a->bad = 1;
                if (tend > after) sp_ar_lit_error("value too great for base", a->src, bstart, tend);
                else sp_ar_lit_error("invalid integer constant", a->src, bstart, after);
                a->p = tend; return 0;
            }
            a->p = (char *)tend; return (long long)v;
        }
        const char *lit = a->p;
        if (lit[0] == '0' && (lit[1] == 'x' || lit[1] == 'X')) {
            const char *h = lit + 2; unsigned long long hv = 0; int hn = 0;
            while (isxdigit((unsigned char)*h)) { int d = *h <= '9' ? *h - '0' : ((*h | 32) - 'a' + 10); hv = hv * 16 + (unsigned long long)d; h++; hn++; }
            const char *full = h; while (isalnum((unsigned char)*full) || *full == '_' || *full == '@') full++;
            if (full > h) { a->bad = 1; sp_ar_lit_error("value too great for base", a->src, lit, full); a->p = full; return 0; }
            a->p = h; (void)hn; return (long long)hv;
        }
        if (lit[0] == '0' && (lit[1] == 'b' || lit[1] == 'B')) {
            const char *bq = lit + 2; while (isalnum((unsigned char)*bq) || *bq == '_' || *bq == '@') bq++;
            a->bad = 1; sp_ar_lit_error("value too great for base", a->src, lit, bq); a->p = (char *)bq; return 0;
        }
        if (lit[0] == '0' && isdigit((unsigned char)lit[1])) {
            const char *oq = lit; unsigned long long ov = 0;
            while (isdigit((unsigned char)*oq)) {
                int d = *oq - '0';
                if (d >= 8) { const char *odend = oq; while (isdigit((unsigned char)*odend)) odend++; a->bad = 1; sp_ar_lit_error("value too great for base", a->src, lit, odend); a->p = (char *)odend; return 0; }
                ov = ov * 8 + (unsigned long long)d; oq++;
            }
            a->p = (char *)oq; return (long long)ov;
        }
        char *e = NULL; unsigned long long uv = strtoull(lit, &e, 10); a->p = e; return (long long)uv;
    }
    if (isalpha((unsigned char)*a->p) || *a->p == '_') {
        const char *s = a->p; while (isalnum((unsigned char)*a->p) || *a->p == '_') a->p++;
        char nm[128]; size_t n = (size_t)(a->p - s); if (n >= sizeof(nm)) n = sizeof(nm) - 1; memcpy(nm, s, n); nm[n] = 0;
        const char *q = a->p; while (*q && isspace((unsigned char)*q)) q++;
        if (*q == '[') {
            const char *rb = strchr(q + 1, ']'); if (!rb) { a->bad = 1; return 0; }
            char *sub = (char *)malloc((size_t)(rb - q)); memcpy(sub, q + 1, (size_t)(rb - q - 1)); sub[rb - q - 1] = 0;
            int ib = 0; const char *qq = sub; while (*qq && isspace((unsigned char)*qq)) qq++; long long idx = *qq ? arith(qq, &ib) : 0; free(sub);
            if (ib) { a->bad = 1; a->p = rb + 1; return 0; }
            Var *av = vfind(nm); if (!av && sh.opt_u && !a->noeval) { sp_err(sp_line, "%s: unbound variable", nm); sh.exit_req = 1; sh.exit_code = 127; a->bad = 1; a->p = rb + 1; return 0; }
            if (idx < 0) idx = sp_arr_max(av ? av->arr : NULL) + 1 + idx;
            const char *el = ""; if (av && av->is_array) { if (idx >= 0) el = sp_arr_get(av, idx); } else if (idx == 0 && av && av->val) el = av->val;
            int vb = 0; long long val = *el ? sp_ar_numvalue(el, &vb) : 0; if (vb) a->bad = 1; a->p = rb + 1; return val;
        }
        char *v = var_get(nm); if (!v && sh.opt_u && !a->noeval) { sp_err(sp_line, "%s: unbound variable", nm); sh.exit_req = 1; sh.exit_code = 127; a->bad = 1; return 0; }
        int vb = 0; long long val = v ? sp_ar_numvalue(v, &vb) : 0; if (vb) a->bad = 1;
        if ((a->p[0] == '+' || a->p[0] == '-') && a->p[1] == a->p[0]) { char op = a->p[0]; ar_store(a, nm, val + (op == '+' ? 1 : -1)); a->p += 2; return val; }
        return val;
    }
    a->bad = 1; sp_ar_missing_operand(a); return 0;
}
static long long ar_pow(Ar *a)
{
    long long v = ar_prim(a); ar_ws(a);
    if (a->p[0] == '*' && a->p[1] == '*') {
        a->p += 2; long long e = ar_pow(a); long long r = 1;
        if (e < 0) return 0;
        while (e-- > 0) r *= v;
        return r;
    }
    return v;
}
static void sp_ar_div_error(const char *src, const char *tok, const char *end)
{
    if (!src) src = "";
    const char *disp = src; while (*disp && isspace((unsigned char)*disp)) disp++;
    if (!tok) tok = end;
    size_t slen = strlen(src);
    if (tok >= src && tok <= src + slen) end = src + slen;
    else while (end && *end == ')') end++;
    int tl = (int)(end - tok); if (tl < 0) tl = 0;
    while (tl > 0 && (tok[tl - 1] == '\n' || tok[tl - 1] == '\r')) tl--;
    if (tl > 200) tl = 200;
    snprintf(sp_ar_detail, sizeof(sp_ar_detail), "%s: division by 0 (error token is \"%.*s\")", disp, tl, tok ? tok : "");
}
static long long ar_mul(Ar *a) { long long v = ar_pow(a); for (;;) { ar_ws(a); if (*a->p == '*' && a->p[1] != '*') { a->p++; v *= ar_pow(a); } else if (*a->p == '/' || *a->p == '%') { int isdiv = *a->p == '/'; a->p++; const char *ds = a->p; long long d = ar_pow(a); if (!d) { if (!a->noeval) { a->bad = 1; if (!sp_ar_detail[0]) sp_ar_div_error(a->src, ds, a->p); } v = 0; } else if (isdiv) v /= d; else v %= d; } else return v; } }
static long long ar_add(Ar *a) { long long v = ar_mul(a); for (;;) { ar_ws(a); if (*a->p == '+') { a->p++; v += ar_mul(a); } else if (*a->p == '-') { a->p++; v -= ar_mul(a); } else return v; } }
static long long ar_shift(Ar *a) { long long v = ar_add(a); for (;;) { ar_ws(a); if (a->p[0] == '<' && a->p[1] == '<') { a->p += 2; v <<= ar_add(a); } else if (a->p[0] == '>' && a->p[1] == '>') { a->p += 2; v >>= ar_add(a); } else return v; } }
static long long ar_rel(Ar *a) { long long v = ar_shift(a); for (;;) { ar_ws(a); if (!strncmp(a->p, "<=", 2)) { a->p += 2; v = v <= ar_shift(a); } else if (!strncmp(a->p, ">=", 2)) { a->p += 2; v = v >= ar_shift(a); } else if (!strncmp(a->p, "==", 2)) { a->p += 2; v = v == ar_shift(a); } else if (!strncmp(a->p, "!=", 2)) { a->p += 2; v = v != ar_shift(a); } else if (*a->p == '<') { a->p++; v = v < ar_shift(a); } else if (*a->p == '>') { a->p++; v = v > ar_shift(a); } else return v; } }
static long long ar_bitand(Ar *a) { long long v = ar_rel(a); for (;;) { ar_ws(a); if (*a->p == '&' && a->p[1] != '&') { a->p++; v &= ar_rel(a); } else return v; } }
static long long ar_bitxor(Ar *a) { long long v = ar_bitand(a); for (;;) { ar_ws(a); if (*a->p == '^') { a->p++; v ^= ar_bitand(a); } else return v; } }
static long long ar_bitor(Ar *a) { long long v = ar_bitxor(a); for (;;) { ar_ws(a); if (*a->p == '|' && a->p[1] != '|') { a->p++; v |= ar_bitxor(a); } else return v; } }
static long long ar_land(Ar *a) { long long v = ar_bitor(a); for (;;) { ar_ws(a); if (a->p[0] == '&' && a->p[1] == '&') { a->p += 2; int save = a->noeval; if (!v) a->noeval = 1; long long r = ar_bitor(a); a->noeval = save; v = (v != 0 && r != 0); } else return v; } }
static long long ar_lor(Ar *a) { long long v = ar_land(a); for (;;) { ar_ws(a); if (a->p[0] == '|' && a->p[1] == '|') { a->p += 2; int save = a->noeval; if (v) a->noeval = 1; long long r = ar_land(a); a->noeval = save; v = (v != 0 || r != 0); } else return v; } }
static long long ar_cond(Ar *a)
{
    long long c = ar_lor(a); ar_ws(a);
    if (*a->p == '?') {
        const char *qmark = a->p; a->p++; ar_ws(a); int save = a->noeval;
        if (*a->p == '\0') { a->bad = 1; if (!sp_ar_detail[0]) sp_ar_syn_error("expression expected", a->src, qmark, qmark + 1); }
        if (!c) a->noeval = 1;
        const char *tstart = a->p;
        if (*a->p == ':') {
            a->bad = 1; const char *ee = a->src + strlen(a->src); while (ee > a->p && (ee[-1] == '\n' || ee[-1] == '\r')) ee--;
            if (!sp_ar_detail[0]) sp_ar_syn_error("expression expected", a->src, a->p, ee);
        }
        long long t = ar_expr(a); ar_ws(a);
        a->noeval = save;
        if (*a->p == ':') {
            const char *colon = a->p; a->p++; ar_ws(a);
            if (*a->p == '\0' || *a->p == ')' || *a->p == '?' || *a->p == ':' || *a->p == ',' || *a->p == '=') {
                a->bad = 1; if (!sp_ar_detail[0]) { const char *ee = a->src + strlen(a->src); while (ee > colon && (ee[-1] == '\n' || ee[-1] == '\r')) ee--; sp_ar_syn_error("expression expected", a->src, colon, ee); }
            }
        } else {
            a->bad = 1;
            if (!sp_ar_detail[0]) { const char *end = a->src + strlen(a->src); while (end > tstart && isspace((unsigned char)end[-1])) end--; const char *ts = tstart, *te = end; if (te > ts) { if (te[-1] == ')') ts = te - 1; else { const char *q = te; while (q > ts && (isalnum((unsigned char)q[-1]) || q[-1] == '_' || q[-1] == '@')) q--; if (q < te) ts = q; } } sp_ar_syn_error("`:' expected for conditional expression", a->src, ts, te); }
        }
        if (c) a->noeval = 1;
        long long f = ar_assign(a);
        a->noeval = save;
        return c ? t : f;
    }
    return c;
}
static long long ar_assign(Ar *a)
{
    ar_ws(a); const char *save = a->p;
    if (isalpha((unsigned char)*a->p) || *a->p == '_') {
        const char *ns = a->p; while (isalnum((unsigned char)*a->p) || *a->p == '_') a->p++;
        char nm[128]; size_t l = (size_t)(a->p - ns); if (l > 127) l = 127; memcpy(nm, ns, l); nm[l] = 0;
        const char *q = a->p; while (isspace((unsigned char)*q)) q++;
        if ((q[0] == '<' || q[0] == '>') && q[1] == q[0] && q[2] == '=') {
            char op = q[0]; a->p = q + 3; long long rhs = ar_assign(a);
            char *oldraw = var_get(nm); if (!oldraw && sh.opt_u && !a->noeval) { sp_err(sp_line, "%s: unbound variable", nm); sh.exit_req = 1; sh.exit_code = 127; a->bad = 1; return 0; } long long old = sp_ar_numvalue(oldraw ? oldraw : "0", NULL), nv = op == '<' ? (old << rhs) : (old >> rhs);
            ar_store(a, nm, nv); return nv;
        }
        if ((q[0] == '&' || q[0] == '|' || q[0] == '^') && q[1] == '=') {
            char op = q[0]; a->p = q + 2; long long rhs = ar_assign(a);
            char *oldraw = var_get(nm); if (!oldraw && sh.opt_u && !a->noeval) { sp_err(sp_line, "%s: unbound variable", nm); sh.exit_req = 1; sh.exit_code = 127; a->bad = 1; return 0; } long long old = sp_ar_numvalue(oldraw ? oldraw : "0", NULL), nv = op == '&' ? (old & rhs) : op == '|' ? (old | rhs) : (old ^ rhs);
            ar_store(a, nm, nv); return nv;
        }
        if ((q[0] == '+' || q[0] == '-' || q[0] == '*' || q[0] == '/' || q[0] == '%') && q[1] == '=') {
            char op = q[0]; const char *rhsstart = q + 2; a->p = rhsstart; long long rhs = ar_assign(a);
            char *oldraw = var_get(nm); if (!oldraw && sh.opt_u && !a->noeval) { sp_err(sp_line, "%s: unbound variable", nm); sh.exit_req = 1; sh.exit_code = 127; a->bad = 1; return 0; } long long old = sp_ar_numvalue(oldraw ? oldraw : "0", NULL), nv = old;
            if (op == '+') nv = old + rhs; else if (op == '-') nv = old - rhs; else if (op == '*') nv = old * rhs; else if (op == '/') { if (!rhs) { if (!a->noeval) { a->bad = 1; if (!sp_ar_detail[0]) sp_ar_div_error(a->src, rhsstart, a->p); } nv = 0; } else nv = old / rhs; } else { if (!rhs) { if (!a->noeval) { a->bad = 1; if (!sp_ar_detail[0]) sp_ar_div_error(a->src, rhsstart, a->p); } nv = 0; } else nv = old % rhs; }
            ar_store(a, nm, nv); return nv;
        }
        if (*q == '=' && q[1] != '=') { a->p = q + 1; long long rhs = ar_assign(a); ar_store(a, nm, rhs); return rhs; }
    }
    a->p = save; return ar_cond(a);
}
static long long ar_comma(Ar *a) { long long v = ar_assign(a); for (;;) { ar_ws(a); if (*a->p == ',') { a->p++; v = ar_assign(a); } else return v; } }
static long long ar_expr(Ar *a) { return ar_comma(a); }
static long long arith(const char *s, int *bad)
{
    int top = sp_ar_depth == 0; if (top) sp_ar_detail[0] = 0;
    sp_ar_depth++;
    Ar a = { s, 0, 0, s };
    long long v = ar_expr(&a);
    ar_ws(&a);
    if (*a.p) {
        a.bad = 1;
        if (!sp_ar_detail[0]) {
            const char *end = s + strlen(s); while (end > a.p && (end[-1] == '\n' || end[-1] == '\r')) end--;
            if (*a.p == '=' && a.p[1] != '=') sp_ar_syn_error("attempted assignment to non-variable", s, a.p, end);
            else sp_ar_syn_error("arithmetic syntax error in expression", s, a.p, end);
        }
    }
    const char *detok = strstr(sp_ar_detail, "error token is ");
    if (detok) { detok += strlen("error token is "); if (*detok == '"') detok++; }
    if (a.bad && strstr(sp_ar_detail, "operand expected") && detok && *detok == '=') {
        static const char *copops[] = { "<<=", ">>=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", NULL };
        const char *hit = NULL;
        for (const char *q = s; *q && !hit; q++) for (int ci = 0; copops[ci]; ci++) { size_t ol = strlen(copops[ci]); if (!strncmp(q, copops[ci], ol)) { hit = q; break; } }
        if (hit) {
            int var_lhs = 0;
            if (hit > s) { const char *b = hit; while (b > s && (isalnum((unsigned char)b[-1]) || b[-1] == '_')) b--; if (b < hit && (isalpha((unsigned char)*b) || *b == '_')) var_lhs = 1; }
            if (!var_lhs) { const char *end = s + strlen(s); while (end > hit && (end[-1] == '\n' || end[-1] == '\r')) end--; sp_ar_syn_error("attempted assignment to non-variable", s, hit, end); }
        }
    }
    sp_ar_depth--;
    if (bad) *bad = a.bad;
    return v;
}

/* ----------------------------- expansion ----------------------------- */
typedef struct { char **v; int n, cap; } SV;
static void svadd(SV *s, const char *x) { if (s->n == s->cap) { s->cap = s->cap ? s->cap * 2 : 8; s->v = realloc(s->v, sizeof(char *) * (size_t)s->cap); } s->v[s->n++] = dupstr(x); }
static void svfree(SV *s) { for (int i = 0; i < s->n; i++) free(s->v[i]); free(s->v); s->v = NULL; s->n = s->cap = 0; }
static char *command_subst(const char *code);
static char *process_subst(const char *code);
static char *process_out_prepare(const char *code);
static int finish_exit_trap(int rc);
static int sp_decode_arr_arg(const char *arg, char *name, size_t ncap, int *append, Word *out)
{
    if (!arg || strncmp(arg, "\x01SPARR\x01", 7)) return 0;
    const char *p = arg + 7; const char *eq = strchr(p, '='); if (!eq || eq == p) return 0;
    const char *ne = eq; int app = 0; if (ne > p && ne[-1] == '+') { app = 1; ne--; }
    size_t nl = (size_t)(ne - p); if (nl == 0 || nl >= ncap) return 0;
    if (!(isalpha((unsigned char)p[0]) || p[0] == '_')) return 0;
    for (size_t j = 0; j < nl; j++) if (!isalnum((unsigned char)p[j]) && p[j] != '_') return 0;
    memcpy(name, p, nl); name[nl] = 0; *append = app;
    Word *ae = NULL; int an = 0; const char *q = eq + 1;
    while (*q == '\x1f') {
        q++; const char *e = strchr(q, '\x1f'); if (!e) e = q + strlen(q);
        ae = realloc(ae, sizeof(Word) * (size_t)(an + 1)); ae[an].raw = (char *)malloc((size_t)(e - q) + 1); memcpy(ae[an].raw, q, (size_t)(e - q)); ae[an].raw[e - q] = 0; ae[an].line = 0; ae[an].is_arr = 0; ae[an].arr = NULL; ae[an].narr = 0; an++; q = e;
    }
    memset(out, 0, sizeof(*out)); out->is_arr = 1; out->arr = ae; out->narr = an; return 1;
}
static void sp_free_arr_word(Word *w) { for (int j = 0; j < w->narr; j++) free(w->arr[j].raw); free(w->arr); w->arr = NULL; w->narr = 0; }
static char *expand_one_mode(const char *raw, int keep_pattern);
static int sp_pos_slice(const char *spec, int *start, int *count)
{
    char *endp = NULL; long off = strtol(spec, &endp, 10); if (endp == spec) return 0;
    while (*endp == ' ' || *endp == '\t') endp++;
    int haslen = 0; long len = 0;
    if (*endp == ':') { haslen = 1; char *e2 = NULL; len = strtol(endp + 1, &e2, 10); if (e2 == endp + 1) len = 0; }
    int n = sh.nargs, st;
    if (off == 0) { long cnt = haslen ? (len < 0 ? 0 : len) : (n + 1); if (cnt > n + 1) cnt = n + 1; *start = -1; *count = (int)cnt; return 1; }
    if (off < 0) st = n + (int)off; else st = (int)off - 1;
    if (st < 0) st = 0; if (st > n) st = n;
    long cnt = haslen ? (len < 0 ? 0 : len) : n - st;
    if (cnt < 0) cnt = 0; if (st + cnt > n) cnt = n - st;
    *start = st; *count = (int)cnt; return 1;
}

static void sp_append_repl(PcBuf *o, const char *erepl, const char *match, size_t mlen)
{
    for (const char *q = erepl; *q; q++) {
        if (*q == '\x01') pc_buf_appendc(o, '&');
        else if (*q == '\x02') pc_buf_append(o, match, mlen);
        else pc_buf_appendc(o, *q);
    }
}
static char *sp_quote_Q(const char *s);
static char *sp_trans_P(const char *s)
{
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    char cwd[1200]; if (!getcwd(cwd, sizeof(cwd))) { const char *pw = var_get("PWD"); snprintf(cwd, sizeof(cwd), "%s", pw ? pw : "."); }
    const char *home = var_get("HOME");
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        if (*p != '\\') { pc_buf_appendc(&b, (char)*p++); continue; }
        p++; if (!*p) { pc_buf_appendc(&b, '\\'); break; }
        unsigned char c = *p++;
        char tmp[256];
        switch (c) {
            case 'a': pc_buf_appendc(&b, '\a'); break;
            case 'e': pc_buf_appendc(&b, 27); break;
            case 'n': pc_buf_appendc(&b, '\n'); break;
            case 'r': pc_buf_appendc(&b, '\r'); break;
            case '\\': pc_buf_appendc(&b, '\\'); break;
            case '[': case ']': break;
            case '$': if (geteuid() == 0) pc_buf_appendc(&b, '#'); else pc_buf_append(&b, "\\$", 2); break;
            case 'u': {
                struct passwd *pw = getpwuid(geteuid()); const char *un = pw && pw->pw_name ? pw->pw_name : var_get("USER");
                if (un) pc_buf_append(&b, un, strlen(un)); break;
            }
            case 'h': case 'H': {
                char hn[256]; if (gethostname(hn, sizeof(hn)) != 0) hn[0] = 0; hn[sizeof(hn) - 1] = 0;
                if (c == 'h') { char *dot = strchr(hn, '.'); if (dot) *dot = 0; }
                pc_buf_append(&b, hn, strlen(hn)); break;
            }
            case 'w': case 'W': {
                const char *disp = cwd;
                if (home && *home) {
                    size_t hl = strlen(home);
                    if (!strcmp(cwd, home)) disp = "~";
                    else if (!strncmp(cwd, home, hl) && (cwd[hl] == '/' || cwd[hl] == '\\')) { snprintf(tmp, sizeof(tmp), "~%s", cwd + hl); disp = tmp; }
                }
                if (c == 'W') { const char *sl = strrchr(disp, '/'); if (!sl) sl = strrchr(disp, '\\'); disp = sl ? sl + 1 : disp; if (!*disp) disp = "/"; }
                pc_buf_append(&b, disp, strlen(disp)); break;
            }
            case 's': pc_buf_append(&b, "bash", 4); break;
            case 'v': pc_buf_append(&b, "5.3", 3); break;
            case 'V': pc_buf_append(&b, "5.3.9", 5); break;
            case '#': case '!': pc_buf_appendc(&b, '1'); break;
            case 'j': pc_buf_appendc(&b, '0'); break;
            case 't': case 'T': case '@': case 'A': case 'd': {
                time_t now = time(NULL); struct tm tmv; memset(&tmv, 0, sizeof(tmv));
                if (localtime_r(&now, &tmv)) {
                    const char *fmt = c == 't' ? "%H:%M:%S" : c == 'T' ? "%I:%M:%S" : c == '@' ? "%I:%M %p" : c == 'A' ? "%H:%M" : "%a %b %d";
                    size_t dn = strftime(tmp, sizeof(tmp), fmt, &tmv); if (dn) pc_buf_append(&b, tmp, dn);
                }
                break;
            }
            case 'D': {
                if (*p == '{') {
                    const unsigned char *close = (const unsigned char *)strchr((const char *)p + 1, '}');
                    if (close) {
                        size_t fl = (size_t)(close - (p + 1));
                        if (fl < 255) {
                            char dfmt[256]; if (fl == 0) { strcpy(dfmt, "%H:%M:%S"); } else { memcpy(dfmt, p + 1, fl); dfmt[fl] = 0; }
                            time_t now = time(NULL); struct tm tmv; memset(&tmv, 0, sizeof(tmv));
                            if (localtime_r(&now, &tmv)) { size_t dn = strftime(tmp, sizeof(tmp), dfmt, &tmv); if (dn) pc_buf_append(&b, tmp, dn); }
                            p = close + 1; break;
                        }
                    }
                }
                pc_buf_appendc(&b, '\\'); pc_buf_appendc(&b, 'D'); break;
            }
            default:
                if (c >= '0' && c <= '7') { int v = c - '0', k = 1; while (k < 3 && *p >= '0' && *p <= '7') { v = v * 8 + (*p++ - '0'); k++; } pc_buf_appendc(&b, (char)(v & 0xff)); }
                else { pc_buf_appendc(&b, '\\'); pc_buf_appendc(&b, (char)c); }
                break;
        }
    }
    size_t n = b.len; char *dec = pc_buf_take(&b, &n); if (!dec) dec = dupstr("");
    for (char *dq = dec; *dq; dq++) if (*dq == '\\' && dq[1] != '$') *dq = '\x01';
    char *ex = expand_one(dec); free(dec); if (ex) { for (char *dq = ex; *dq; dq++) if (*dq == '\x01') *dq = '\\'; }
    return ex ? ex : dupstr("");
}
static char *sp_trans_E(const char *s)
{
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        if (*p != '\\') { pc_buf_appendc(&b, (char)*p); p++; continue; }
        p++; if (!*p) { pc_buf_appendc(&b, '\\'); break; }
        unsigned char c = *p++;
        switch (c) {
            case 'a': pc_buf_appendc(&b, '\a'); break;
            case 'b': pc_buf_appendc(&b, '\b'); break;
            case 'e': case 'E': pc_buf_appendc(&b, 27); break;
            case 'f': pc_buf_appendc(&b, '\f'); break;
            case 'n': pc_buf_appendc(&b, '\n'); break;
            case 'r': pc_buf_appendc(&b, '\r'); break;
            case 't': pc_buf_appendc(&b, '\t'); break;
            case 'v': pc_buf_appendc(&b, '\v'); break;
            case '\\': case '\'': case '"': case '?': pc_buf_appendc(&b, (char)c); break;
            case 'x': {
                int v = 0, k = 0;
                while (k < 2 && isxdigit((unsigned char)*p)) { unsigned char d = *p++; v = v * 16 + (d <= '9' ? d - '0' : (tolower(d) - 'a' + 10)); k++; }
                if (k > 0) pc_buf_appendc(&b, (char)v); else { pc_buf_appendc(&b, '\\'); pc_buf_appendc(&b, 'x'); }
                break;
            }
            case 'u': case 'U': {
                int v = 0, k = 0, md = c == 'u' ? 4 : 8;
                while (k < md && isxdigit((unsigned char)*p)) { unsigned char d = (unsigned char)*p++; v = v * 16 + (d <= '9' ? d - '0' : (tolower(d) - 'a' + 10)); k++; }
                if (k > 0) { char u8[5]; int un = pc_utf8_encode((unsigned)v, u8); if (un > 0) pc_buf_append(&b, u8, (size_t)un); }
                else { pc_buf_appendc(&b, '\\'); pc_buf_appendc(&b, (char)c); }
                break;
            }
            case 'c': {
                if (*p) {
                    unsigned char cc = (unsigned char)*p++;
                    if (cc == '?') pc_buf_appendc(&b, 0x7f);
                    else { int cv = (cc >= 'a' && cc <= 'z') ? cc - 'a' + 1 : (cc & 0x1f); if (cv) pc_buf_appendc(&b, (char)cv); }
                } else { pc_buf_appendc(&b, '\\'); pc_buf_appendc(&b, 'c'); }
                break;
            }
            default:
                if (c >= '0' && c <= '7') { int v = c - '0', k = 1; while (k < 3 && *p >= '0' && *p <= '7') { v = v * 8 + (*p++ - '0'); k++; } pc_buf_appendc(&b, (char)(v & 0xff)); }
                else { pc_buf_appendc(&b, '\\'); pc_buf_appendc(&b, (char)c); }
                break;
        }
    }
    size_t n = b.len; char *r = pc_buf_take(&b, &n); return r ? r : dupstr("");
}
static int sp_utf8_decode_one(const unsigned char *q, unsigned *cp)
{
    unsigned c = q[0];
    if (c < 0x80) { *cp = c; return 1; }
    if (c >= 0xC2 && c <= 0xDF && (q[1] & 0xC0) == 0x80) { *cp = ((c & 0x1F) << 6) | (q[1] & 0x3F); return 2; }
    if (c >= 0xE0 && c <= 0xEF && (q[1] & 0xC0) == 0x80 && (q[2] & 0xC0) == 0x80) {
        unsigned v = ((c & 0x0F) << 12) | ((q[1] & 0x3F) << 6) | (q[2] & 0x3F);
        if (v >= 0x800) { *cp = v; return 3; }
    }
    if (c >= 0xF0 && c <= 0xF4 && (q[1] & 0xC0) == 0x80 && (q[2] & 0xC0) == 0x80 && (q[3] & 0xC0) == 0x80) {
        unsigned v = ((c & 0x07) << 18) | ((q[1] & 0x3F) << 12) | ((q[2] & 0x3F) << 6) | (q[3] & 0x3F);
        if (v >= 0x10000 && v <= 0x10FFFF) { *cp = v; return 4; }
    }
    return 0;
}
static unsigned sp_case_map_cp(unsigned cp, int upper)
{
    if (cp >= 'a' && cp <= 'z') return upper ? cp - 32 : cp;
    if (cp >= 'A' && cp <= 'Z') return upper ? cp : cp + 32;
    if (upper) {
        if ((cp >= 0xE0 && cp <= 0xF6) || (cp >= 0xF8 && cp <= 0xFE)) return cp - 0x20;
        if (cp == 0xFF) return 0x178;
        if (cp == 0x3C2) return 0x3A3;
        if (cp >= 0x3B1 && cp <= 0x3CB) return cp - 0x20;
        if (cp >= 0x430 && cp <= 0x44F) return cp - 0x20;
        if (cp == 0x451) return 0x401;
    } else {
        if ((cp >= 0xC0 && cp <= 0xD6) || (cp >= 0xD8 && cp <= 0xDE)) return cp + 0x20;
        if (cp >= 0x391 && cp <= 0x3AB) return cp + 0x20;
        if (cp >= 0x410 && cp <= 0x42F) return cp + 0x20;
        if (cp == 0x401) return 0x451;
    }
    return cp;
}
static void sp_case_append(PcBuf *b, unsigned cp, const unsigned char *orig, int olen)
{
    char ub[5]; int un = pc_utf8_encode(cp, ub);
    if (un > 0) pc_buf_append(b, ub, (size_t)un); else pc_buf_append(b, (const char *)orig, (size_t)olen);
}
static char *sp_trans_case(const char *s, int mode)
{
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    const unsigned char *p = (const unsigned char *)s; int first = 1;
    while (*p) {
        unsigned cp = 0; int n = sp_utf8_decode_one(p, &cp);
        if (n <= 0) { pc_buf_appendc(&b, (char)*p++); first = 0; continue; }
        unsigned out = cp;
        if (mode == 0) out = sp_case_map_cp(cp, 1);
        else if (mode == 1) out = sp_case_map_cp(cp, 0);
        else if (first) out = sp_case_map_cp(cp, 1);
        sp_case_append(&b, out, p, n); p += n; first = 0;
    }
    size_t bl = b.len; char *r = pc_buf_take(&b, &bl); return r ? r : dupstr("");
}
static char *sp_trans_A(const char *name, const char *val)
{
    name = sp_ref_resolve(name);
    Var *va = vfind(name); PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    int ro = sp_is_readonly(name), in = sp_is_integer(name), up = sp_is_upper(name), lo = sp_is_lower(name);
    if ((va && va->exported) || ro || in || up || lo) { pc_buf_append(&b, "declare -", 9); if (in) pc_buf_appendc(&b, 'i'); if (ro) pc_buf_appendc(&b, 'r'); if (va && va->exported) pc_buf_appendc(&b, 'x'); if (up) pc_buf_appendc(&b, 'u'); if (lo) pc_buf_appendc(&b, 'l'); pc_buf_appendc(&b, ' '); }
    pc_buf_append(&b, name, strlen(name)); pc_buf_appendc(&b, '=');
    char *q = sp_quote_Q(val); pc_buf_append(&b, q, strlen(q)); free(q);
    size_t n = b.len; char *r = pc_buf_take(&b, &n); return r ? r : dupstr("");
}
static char *sp_trans_a(const char *name)
{
    name = sp_ref_resolve(name);
    Var *va = vfind(name); char buf[8]; int k = 0;
    if (sp_is_integer(name)) buf[k++] = 'i'; if (sp_is_readonly(name)) buf[k++] = 'r'; if (va && va->exported) buf[k++] = 'x'; if (sp_is_upper(name)) buf[k++] = 'u'; if (sp_is_lower(name)) buf[k++] = 'l'; buf[k] = 0; return dupstr(buf);
}
static char *sp_quote_Q(const char *s)
{
    if (!s) s = "";
    int ctrl = 0; for (const unsigned char *q = (const unsigned char *)s; *q; q++) if (*q < 0x20 || *q == 0x7f) { ctrl = 1; break; }
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    if (ctrl) {
        pc_buf_append(&b, "$'", 2);
        for (const unsigned char *q = (const unsigned char *)s; *q; q++) {
            unsigned char c = *q;
            if (c == '\n') pc_buf_append(&b, "\\n", 2);
            else if (c == '\t') pc_buf_append(&b, "\\t", 2);
            else if (c == '\r') pc_buf_append(&b, "\\r", 2);
            else if (c == '\a') pc_buf_append(&b, "\\a", 2);
            else if (c == '\b') pc_buf_append(&b, "\\b", 2);
            else if (c == '\v') pc_buf_append(&b, "\\v", 2);
            else if (c == '\f') pc_buf_append(&b, "\\f", 2);
            else if (c == 0x1b) pc_buf_append(&b, "\\E", 2);
            else if (c == '\\') pc_buf_append(&b, "\\\\", 2);
            else if (c == '\'') pc_buf_append(&b, "\\'", 2);
            else if (c < 0x20 || c == 0x7f) { char esc[8]; snprintf(esc, sizeof(esc), "\\%03o", (unsigned)c); pc_buf_append(&b, esc, strlen(esc)); }
            else pc_buf_appendc(&b, (char)c);
        }
        pc_buf_appendc(&b, '\'');
    } else {
        pc_buf_appendc(&b, '\'');
        for (const unsigned char *q = (const unsigned char *)s; *q; q++) {
            if (*q == '\'') pc_buf_append(&b, "'\\''", 4); else pc_buf_appendc(&b, (char)*q);
        }
        pc_buf_appendc(&b, '\'');
    }
    size_t n = b.len; char *r = pc_buf_take(&b, &n); return r ? r : dupstr("''");
}
static int sp_dirstack_count(void); static const char *sp_dirstack_at(int idx);
static char *sp_nounset_value(const char *name)
{
    char *v = var_get(name);
    if (!v && sh.opt_u) { sp_err(sp_line, "%s: unbound variable", name); sh.exit_req = 1; sh.exit_code = 127; }
    return v;
}
typedef struct { char name[128]; char sub[256]; int is_at, is_star; } SpArrRef;
static int sp_arr_is_pseudo(const char *n)
{
    return !strcmp(n, "DIRSTACK") || !strcmp(n, "FUNCNAME") || !strcmp(n, "PIPESTATUS") || !strcmp(n, "BASH_REMATCH") || !strcmp(n, "BASH_SOURCE") || !strcmp(n, "BASH_LINENO") || !strcmp(n, "BASH_VERSINFO") || !strcmp(n, "BASH_ALIASES") || !strcmp(n, "BASH_CMDS");
}
static int sp_arr_parse_expr(const char *expr, SpArrRef *r)
{
    if (!expr || !(isalpha((unsigned char)expr[0]) || expr[0] == '_')) return 0;
    size_t i = 0; while (expr[i] && (isalnum((unsigned char)expr[i]) || expr[i] == '_')) { if (i >= sizeof(r->name) - 1) return 0; r->name[i] = expr[i]; i++; }
    r->name[i] = 0; if (expr[i] != '[') return 0;
    const char *rb = strrchr(expr, ']'); if (!rb || rb[1] != '\0' || rb <= expr + i) return 0;
    size_t sl = (size_t)(rb - (expr + i + 1)); if (sl >= sizeof(r->sub)) return 0;
    memcpy(r->sub, expr + i + 1, sl); r->sub[sl] = 0; r->is_at = !strcmp(r->sub, "@"); r->is_star = !strcmp(r->sub, "*"); return 1;
}
static long long sp_arr_index(Var *v, const char *sub, int *bad)
{
    char *ex = expand_one(sub ? sub : ""); int b = 0; const char *q = ex ? ex : ""; while (*q && isspace((unsigned char)*q)) q++;
    long long idx = 0; if (*q) idx = arith(q, &b); free(ex);
    if (b) { if (bad) *bad = 1; return 0; }
    if (idx < 0) idx = sp_arr_max(v ? v->arr : NULL) + 1 + idx;
    return idx;
}
static const char *sp_arr_get(Var *v, long long idx) { if (!v || !v->is_array) return ""; ArrEnt *e = sp_arr_find(v->arr, idx); return e ? e->val : ""; }
static char *sp_arr_join(Var *v, char sep)
{
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); int first = 1;
    if (v && v->is_array) for (ArrEnt *e = v->arr; e; e = e->next) { if (!first && sep) pc_buf_appendc(&b, sep); pc_buf_append(&b, e->val ? e->val : "", strlen(e->val ? e->val : "")); first = 0; }
    size_t n = b.len; char *r = pc_buf_take(&b, &n); return r ? r : dupstr("");
}
static char *sp_arr_keys(Var *v)
{
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); int first = 1;
    if (v && v->is_array) for (ArrEnt *e = v->arr; e; e = e->next) { if (!first) pc_buf_appendc(&b, ' '); char nb[32]; snprintf(nb, sizeof(nb), "%lld", e->idx); pc_buf_append(&b, nb, strlen(nb)); first = 0; }
    size_t n = b.len; char *r = pc_buf_take(&b, &n); return r ? r : dupstr("");
}
static int sp_arr_parse_full(const char *xe, SpArrRef *ar, const char **suffix)
{
    *suffix = NULL; if (!xe || !*xe) return 0;
    const char *rb = strrchr(xe, ']'); if (!rb) return 0;
    if (rb[1] == '\0') return sp_arr_parse_expr(xe, ar);
    if (rb[1] != ':' && rb[1] != '/') return 0;
    size_t pl = (size_t)(rb - xe + 1); if (pl >= 1024) return 0; char pre[1024]; memcpy(pre, xe, pl); pre[pl] = 0;
    if (!sp_arr_parse_expr(pre, ar)) return 0; *suffix = rb + 1; return 1;
}
static void sp_arr_slice_bounds(Var *av, const char *spec, int *start, int *count)
{
    int total = av ? sp_arr_count(av->arr) : 0; int st = 0, cnt = total;
    const char *colon = spec ? strchr(spec, ':') : NULL; size_t ol = colon ? (size_t)(colon - spec) : (spec ? strlen(spec) : 0);
    char *ob = (char *)malloc(ol + 1); if (ol) memcpy(ob, spec, ol); ob[ol] = 0;
    char *ox = expand_one(ob); free(ob); int bad = 0; const char *oq = ox ? ox : ""; while (*oq && isspace((unsigned char)*oq)) oq++;
    long long off = *oq ? arith(oq, &bad) : 0; free(ox);
    if (bad) off = 0;
    if (off < 0) { off = total + off; if (off < 0) off = 0; }
    if (off > total) off = total; st = (int)off; cnt = total - st;
    if (colon) {
        char *lx = expand_one(colon + 1); int lb = 0; const char *lq = lx ? lx : ""; while (*lq && isspace((unsigned char)*lq)) lq++;
        long long len = *lq ? arith(lq, &lb) : cnt; free(lx); if (lb) len = cnt;
        if (len < 0) len = 0; if (len > cnt) len = cnt; cnt = (int)len;
    }
    *start = st; *count = cnt;
}
static char *param_expand(const char *raw, size_t *used, int *quoted)
{
    /* raw points just after '$' */
    const char *p = raw;
    char scratch[32];
    if (*p == '{') {
        p++; const char *e = sp_skip_subst(p, '}');
        if (!e) return dupstr("");
        size_t n = (size_t)(e - p); char expr[n + 1]; memcpy(expr, p, n); expr[n] = 0; *used = (size_t)(e - p + 2);
        { SpArrRef ar; memset(&ar, 0, sizeof(ar)); int lenmode = 0, keymode = 0, parsed = 0;
          if (expr[0] == '#' && sp_arr_parse_expr(expr + 1, &ar)) { lenmode = 1; parsed = 1; }
          else if (expr[0] == '!' && sp_arr_parse_expr(expr + 1, &ar) && (ar.is_at || ar.is_star)) { keymode = 1; parsed = 1; }
          else if (sp_arr_parse_expr(expr, &ar)) parsed = 1;
          if (!parsed || sp_arr_is_pseudo(ar.name)) goto not_array;
          if (keymode) return sp_arr_keys(vfind(ar.name));
          if (ar.is_at || ar.is_star) {
              if (lenmode) { Var *avc = vfind(ar.name); int c = sp_arr_count(avc ? avc->arr : NULL); snprintf(scratch, sizeof(scratch), "%d", c); return dupstr(scratch); }
              const char *ifs = var_get("IFS"); char sep = ar.is_star ? ((ifs && *ifs) ? *ifs : ' ') : ' '; return sp_arr_join(vfind(ar.name), sep);
          }
          int ib = 0; Var *av = vfind(ar.name); long long ix = sp_arr_index(av, ar.sub, &ib); const char *el = ib ? "" : sp_arr_get(av, ix);
          if (lenmode) { size_t chars = 0; for (const unsigned char *q = (const unsigned char *)el; *q; q++) if ((*q & 0xC0) != 0x80) chars++; snprintf(scratch, sizeof(scratch), "%zu", chars); return dupstr(scratch); }
          return dupstr(el);
        }
        not_array:;
        if (!strcmp(expr, "!")) { snprintf(scratch, sizeof(scratch), "%ld", (long)sp_last_bg_pid); return dupstr(scratch); }
        if (!strcmp(expr, "?")) { snprintf(scratch, sizeof(scratch), "%d", sh.status); return dupstr(scratch); }
        if (!strcmp(expr, "#")) { snprintf(scratch, sizeof(scratch), "%d", sh.nargs); return dupstr(scratch); }
        if (!strcmp(expr, "$")) { snprintf(scratch, sizeof(scratch), "%ld", (long)getpid()); return dupstr(scratch); }
        if (!strcmp(expr, "#BASH_ALIASES[@]") || !strcmp(expr, "#BASH_ALIASES[*]")) { snprintf(scratch, sizeof(scratch), "%d", sp_alias_count_var()); return dupstr(scratch); }
        if (!strncmp(expr, "BASH_ALIASES[", 13)) {
            const char *ae = strrchr(expr, ']');
            if (ae && ae[1] == 0 && ae > expr + 13) { const char *key = expr + 13; size_t kl = (size_t)(ae - key); if (kl == 1 && (key[0] == '@' || key[0] == '*')) return sp_alias_join_values(); char kb[512]; if (kl >= sizeof(kb)) kl = sizeof(kb) - 1; memcpy(kb, key, kl); kb[kl] = 0; return dupstr(sp_alias_value_var(kb)); }
        }
        if (!strcmp(expr, "#BASH_CMDS[@]") || !strcmp(expr, "#BASH_CMDS[*]")) { snprintf(scratch, sizeof(scratch), "%d", sp_hash_count_var()); return dupstr(scratch); }
        if (!strncmp(expr, "BASH_CMDS[", 10)) {
            const char *ce = strrchr(expr, ']');
            if (ce && ce[1] == 0 && ce > expr + 10) { const char *key = expr + 10; size_t kl = (size_t)(ce - key); if (kl == 1 && (key[0] == '@' || key[0] == '*')) return sp_hash_join_values(); char kb[512]; if (kl >= sizeof(kb)) kl = sizeof(kb) - 1; memcpy(kb, key, kl); kb[kl] = 0; return dupstr(sp_hash_value_var(kb)); }
        }
        if (!strcmp(expr, "#DIRSTACK[@]") || !strcmp(expr, "#DIRSTACK[*]")) { snprintf(scratch, sizeof(scratch), "%d", sp_dirstack_count()); return dupstr(scratch); }
        if (!strncmp(expr, "DIRSTACK[", 9)) {
            const char *di = expr + 9;
            if (!strcmp(di, "@]") || !strcmp(di, "*]")) { PcBuf db; memset(&db, 0, sizeof(db)); pc_buf_init(&db); int dc = sp_dirstack_count(); for (int k = 0; k < dc; k++) { if (k) pc_buf_appendc(&db, ' '); const char *dv = sp_dirstack_at(k); pc_buf_append(&db, dv, strlen(dv)); } size_t dn = db.len; char *dr = pc_buf_take(&db, &dn); return dr ? dr : dupstr(""); }
            int dneg = 0; if (*di == '-') { dneg = 1; di++; }
            int didx = 0; int dok = di[0] >= '0' && di[0] <= '9';
            while (*di >= '0' && *di <= '9') { didx = didx * 10 + (*di - '0'); di++; }
            if (dok && di[0] == ']' && di[1] == 0) return dupstr(sp_dirstack_at(dneg ? -didx : didx));
        }
        if (!strcmp(expr, "#BASH_LINENO[@]") || !strcmp(expr, "#BASH_LINENO[*]")) { snprintf(scratch, sizeof(scratch), "%d", sp_bashlineno_count()); return dupstr(scratch); }
        if (!strncmp(expr, "BASH_LINENO[", 12)) {
            const char *li = expr + 12;
            if (!strcmp(li, "@]") || !strcmp(li, "*]")) { PcBuf lb; memset(&lb, 0, sizeof(lb)); pc_buf_init(&lb); int lc = sp_bashlineno_count(); for (int k = 0; k < lc; k++) { int lv = sp_bashlineno_val(k); char nb[24]; snprintf(nb, sizeof(nb), "%d", lv < 0 ? 0 : lv); if (k) pc_buf_appendc(&lb, ' '); pc_buf_append(&lb, nb, strlen(nb)); } size_t ln = lb.len; char *lr = pc_buf_take(&lb, &ln); return lr ? lr : dupstr(""); }
            int lneg = 0; if (*li == '-') { lneg = 1; li++; }
            int lidx = 0; int lok = li[0] >= '0' && li[0] <= '9';
            while (*li >= '0' && *li <= '9') { lidx = lidx * 10 + (*li - '0'); li++; }
            if (lok && li[0] == ']' && li[1] == 0) { int lv = sp_bashlineno_val(lneg ? -lidx : lidx); if (lv < 0) return dupstr(""); char nb[24]; snprintf(nb, sizeof(nb), "%d", lv); return dupstr(nb); }
        }
        if (!strcmp(expr, "#FUNCNAME[@]") || !strcmp(expr, "#FUNCNAME[*]")) { snprintf(scratch, sizeof(scratch), "%d", sp_funcname_count()); return dupstr(scratch); }
        if (!strncmp(expr, "FUNCNAME[", 9)) {
            const char *fi = expr + 9;
            if (!strcmp(fi, "@]") || !strcmp(fi, "*]")) { PcBuf fb; memset(&fb, 0, sizeof(fb)); pc_buf_init(&fb); int fc = sp_funcname_count(); for (int k = 0; k < fc; k++) { if (k) pc_buf_appendc(&fb, ' '); const char *fv = sp_funcname_at(k); pc_buf_append(&fb, fv, strlen(fv)); } size_t fn = fb.len; char *fr = pc_buf_take(&fb, &fn); return fr ? fr : dupstr(""); }
            int fneg = 0; if (*fi == '-') { fneg = 1; fi++; }
            int fidx = 0; int fok = fi[0] >= '0' && fi[0] <= '9';
            while (*fi >= '0' && *fi <= '9') { fidx = fidx * 10 + (*fi - '0'); fi++; }
            if (fok && fi[0] == ']' && fi[1] == 0) { if (fneg) fidx = sp_funcname_count() - fidx; return dupstr(sp_funcname_at(fidx)); }
        }
        if (!strcmp(expr, "#BASH_SOURCE[@]") || !strcmp(expr, "#BASH_SOURCE[*]")) { snprintf(scratch, sizeof(scratch), "%d", sp_bashsource_count()); return dupstr(scratch); }
        if (!strncmp(expr, "BASH_SOURCE[", 12)) {
            const char *bi = expr + 12;
            if (!strcmp(bi, "@]") || !strcmp(bi, "*]")) { PcBuf bb; memset(&bb, 0, sizeof(bb)); pc_buf_init(&bb); int bc = sp_bashsource_count(); for (int k = 0; k < bc; k++) { if (k) pc_buf_appendc(&bb, ' '); const char *bv = sp_bashsource_at(k); pc_buf_append(&bb, bv, strlen(bv)); } size_t bn = bb.len; char *br = pc_buf_take(&bb, &bn); return br ? br : dupstr(""); }
            int bneg = 0; if (*bi == '-') { bneg = 1; bi++; }
            int bidx = 0; int bok = bi[0] >= '0' && bi[0] <= '9';
            while (*bi >= '0' && *bi <= '9') { bidx = bidx * 10 + (*bi - '0'); bi++; }
            if (bok && bi[0] == ']' && bi[1] == 0) { if (bneg) bidx = sp_bashsource_count() - bidx; return dupstr(sp_bashsource_at(bidx)); }
        }
        if (!strcmp(expr, "#BASH_REMATCH[@]") || !strcmp(expr, "#BASH_REMATCH[*]")) { snprintf(scratch, sizeof(scratch), "%d", sp_rematch_n); return dupstr(scratch); }
        if (!strncmp(expr, "BASH_REMATCH[", 13)) {
            const char *ri = expr + 13;
            if (!strcmp(ri, "@]") || !strcmp(ri, "*]")) { PcBuf rb; memset(&rb, 0, sizeof(rb)); pc_buf_init(&rb); for (int k = 0; k < sp_rematch_n; k++) { if (k) pc_buf_appendc(&rb, ' '); const char *rv = sp_rematch[k] ? sp_rematch[k] : ""; pc_buf_append(&rb, rv, strlen(rv)); } size_t rn = rb.len; char *rr = pc_buf_take(&rb, &rn); return rr ? rr : dupstr(""); }
            int rneg = 0; if (*ri == '-') { rneg = 1; ri++; }
            int ridx = 0; int rok = ri[0] >= '0' && ri[0] <= '9';
            while (*ri >= '0' && *ri <= '9') { ridx = ridx * 10 + (*ri - '0'); ri++; }
            if (rok && ri[0] == ']' && ri[1] == 0) { if (rneg) ridx = sp_rematch_n - ridx; if (ridx >= 0 && ridx < sp_rematch_n && sp_rematch[ridx]) return dupstr(sp_rematch[ridx]); return dupstr(""); }
        }
        if (!strcmp(expr, "#PIPESTATUS[@]") || !strcmp(expr, "#PIPESTATUS[*]")) { snprintf(scratch, sizeof(scratch), "%d", sp_pipe_status_n); return dupstr(scratch); }
        if (!strncmp(expr, "PIPESTATUS[", 11)) {
            const char *pi = expr + 11;
            if (!strcmp(pi, "@]") || !strcmp(pi, "*]")) { PcBuf pb; memset(&pb, 0, sizeof(pb)); pc_buf_init(&pb); for (int k = 0; k < sp_pipe_status_n; k++) { char nb[24]; snprintf(nb, sizeof(nb), "%d", sp_pipe_status[k]); if (k) pc_buf_appendc(&pb, ' '); pc_buf_append(&pb, nb, strlen(nb)); } size_t pn = pb.len; char *pr = pc_buf_take(&pb, &pn); return pr ? pr : dupstr(""); }
            int pneg = 0; if (*pi == '-') { pneg = 1; pi++; }
            int pidx = 0; int pok = pi[0] >= '0' && pi[0] <= '9';
            while (*pi >= '0' && *pi <= '9') { pidx = pidx * 10 + (*pi - '0'); pi++; }
            if (pok && pi[0] == ']' && pi[1] == 0) { if (pneg) pidx = sp_pipe_status_n - pidx; char nb[24]; if (pidx >= 0 && pidx < sp_pipe_status_n) { snprintf(nb, sizeof(nb), "%d", sp_pipe_status[pidx]); return dupstr(nb); } return dupstr(""); }
        }
        if (!strncmp(expr, "BASH_VERSINFO[", 14)) {
            const char *vi = expr + 14; int idx = 0; int okref = vi[0] >= '0' && vi[0] <= '9';
            while (*vi >= '0' && *vi <= '9') { idx = idx * 10 + (*vi - '0'); vi++; }
            if (okref && vi[0] == ']' && vi[1] == 0) {
                static const char *vv[] = { "5", "3", "9", "1", "release", "x86_64-pc-linux-gnu" };
                if (idx >= 0 && idx <= 5) return dupstr(vv[idx]);
                return dupstr("");
            }
        }
        if (!strcmp(expr, "0")) return dupstr(sh.arg0 ? sh.arg0 : "shellpretty");
        if (!strcmp(expr, "@") || !strcmp(expr, "*")) { PcBuf ab; memset(&ab, 0, sizeof(ab)); pc_buf_init(&ab); for (int i = 0; i < sh.nargs; i++) { if (i) pc_buf_appendc(&ab, ' '); pc_buf_append(&ab, sh.args[i], strlen(sh.args[i])); } size_t an = ab.len; char *ar = pc_buf_take(&ab, &an); return ar ? ar : dupstr(""); }
        { int alld = expr[0] != 0; for (const char *dq = expr; *dq; dq++) if (!isdigit((unsigned char)*dq)) { alld = 0; break; } if (alld) { int idx = atoi(expr); if (idx >= 1 && idx <= sh.nargs) return dupstr(sh.args[idx - 1]); if (sh.opt_u) { sp_err(sp_line, "%s: unbound variable", expr); sh.exit_req = 1; sh.exit_code = 127; } return dupstr(""); } }
        char *colon = strchr(expr, ':');
        if (colon && (colon[1] == '-' || colon[1] == '=' || colon[1] == '+' || colon[1] == '?')) {
            char kind = colon[1]; *colon = 0; char *name = expr; char *arg = colon + 2; char *val;
            int allnum = name[0] != 0; for (char *dq = name; *dq; dq++) if (!isdigit((unsigned char)*dq)) { allnum = 0; break; }
            if (allnum) { int idx = atoi(name); val = (idx >= 1 && idx <= sh.nargs) ? sh.args[idx - 1] : NULL; } else val = var_get(name);
            int unset = !val || !*val;
            if (kind == '-' || kind == '=' || kind == '+' || kind == '?') {
                if (unset) {
                    if (kind == '-') return expand_one(arg);
                    if (kind == '=') { char *r = expand_one(arg); if (!allnum) var_set(name, r, 0); return r; }
                    if (kind == '?') { sp_err(sp_line, "%s: %s", name, *arg ? arg : "parameter null or not set"); sh.exit_req = 1; sh.exit_code = 127; return dupstr(""); }
                    return dupstr("");
                }
                if (kind == '+') return expand_one(arg);
                return dupstr(val ? val : "");
            }
        }
        char *caret = strchr(expr, '^'); char *comma = strchr(expr, ','); char *caseop = NULL;
        if (caret && comma) caseop = caret < comma ? caret : comma; else caseop = caret ? caret : comma;
        if (caseop) {
            char cop = *caseop; *caseop = 0; char *v = sp_nounset_value(expr); if (!v) return dupstr("");
            int all = caseop[1] == cop; const char *pstr = caseop + (all ? 2 : 1);
            char *pat = *pstr ? expand_one_mode(pstr, 1) : NULL; PcBuf cb; memset(&cb, 0, sizeof(cb)); pc_buf_init(&cb); int done = 0;
            if (!pat) {
                const unsigned char *q = (const unsigned char *)v;
                while (*q) {
                    unsigned cp = 0; int qn = sp_utf8_decode_one(q, &cp);
                    if (qn <= 0) { pc_buf_appendc(&cb, (char)*q); q++; done = 1; continue; }
                    unsigned out = cp;
                    if (all || !done) out = sp_case_map_cp(cp, cop == '^');
                    sp_case_append(&cb, out, q, qn); q += qn; done = 1;
                }
                size_t cl = cb.len; char *cr = pc_buf_take(&cb, &cl); return cr ? cr : dupstr("");
            }
            for (const unsigned char *q = (const unsigned char *)v; *q; q++) {
                int match = 1; if (pat) { char oc[2] = { (char)*q, 0 }; match = glob_match(pat, oc); }
                unsigned char oc = *q;
                if (match && (all || !done)) { oc = cop == '^' ? (unsigned char)toupper(oc) : (unsigned char)tolower(oc); done = 1; }
                pc_buf_appendc(&cb, (char)oc);
            }
            free(pat); size_t cl = cb.len; char *cr = pc_buf_take(&cb, &cl); return cr ? cr : dupstr("");
        }
        char *op = NULL; for (char *oq = expr; *oq; oq++) { if (*oq == '?' || *oq == '=' || *oq == '+' || *oq == '-') { op = oq; break; } if (!isalnum((unsigned char)*oq) && *oq != '_' && *oq != '@' && *oq != '*') break; }
        if (!colon && op && op > expr) {
            char opc = *op; *op = 0; char *val = var_get(expr); int opnum = expr[0] != 0;
            for (char *dq = expr; *dq; dq++) if (!isdigit((unsigned char)*dq)) { opnum = 0; break; }
            if (opnum) { int oi = atoi(expr); val = (oi >= 1 && oi <= sh.nargs) ? sh.args[oi - 1] : NULL; }
            if (opc == '-') { if (!val) return expand_one(op + 1); return dupstr(val); }
            if (opc == '+') { if (val) return expand_one(op + 1); return dupstr(""); }
            if (opc == '?') { if (!val) { char *msg = expand_one(op + 1); sp_err(sp_line, "%s: %s", expr, *msg ? msg : "parameter not set"); sh.exit_req = 1; sh.exit_code = 127; return dupstr(""); } return dupstr(val); }
            if (opc == '=') { if (!val) { char *def = expand_one(op + 1); var_set(expr, def, 0); return def; } return dupstr(val); }
        }
        if (expr[0] == '#' && expr[1]) { if (!strcmp(expr, "#@") || !strcmp(expr, "#*")) { snprintf(scratch, sizeof(scratch), "%d", sh.nargs); return dupstr(scratch); } char *v = NULL; const char *nm = expr + 1; int allnum = nm[0] != 0; for (const char *dq = nm; *dq; dq++) if (!isdigit((unsigned char)*dq)) { allnum = 0; break; } if (allnum) { int idx = atoi(nm); v = (idx >= 1 && idx <= sh.nargs) ? sh.args[idx - 1] : NULL; } else { v = var_get(nm); if (!v && sh.opt_u) { sp_err(sp_line, "%s: unbound variable", nm); sh.exit_req = 1; sh.exit_code = 127; } } snprintf(scratch, sizeof(scratch), "%zu", v ? strlen(v) : 0); return dupstr(scratch); }
        if (expr[0] == '!' && expr[1]) {
            const char *nm = expr + 1; size_t nl = strlen(nm);
            if (nl > 0 && (nm[nl - 1] == '*' || nm[nl - 1] == '@')) {
                char pref[256]; size_t pl = nl - 1; if (pl >= sizeof(pref)) pl = sizeof(pref) - 1; memcpy(pref, nm, pl); pref[pl] = 0;
                const char *names[512]; int cnt = 0;
                for (Var *v = sh.vars; v && cnt < 512; v = v->next) if (!strncmp(v->name, pref, pl)) names[cnt++] = v->name;
                for (int i = 0; i < cnt; i++) for (int j = i + 1; j < cnt; j++) if (strcmp(names[i], names[j]) > 0) { const char *t = names[i]; names[i] = names[j]; names[j] = t; }
                PcBuf nb; memset(&nb, 0, sizeof(nb)); pc_buf_init(&nb); for (int i = 0; i < cnt; i++) { if (i) pc_buf_appendc(&nb, ' '); pc_buf_append(&nb, names[i], strlen(names[i])); }
                size_t nlen = nb.len; char *nr = pc_buf_take(&nb, &nlen); return nr ? nr : dupstr("");
            }
            if (sp_is_ref(nm)) { Var *rv = vfind(nm); return dupstr(rv && rv->val ? rv->val : ""); }
            char *target = var_get(nm);
            if (!target) { sp_err(sp_line, "%s: invalid indirect expansion", nm); sh.exit_req = 1; sh.exit_code = 1; return dupstr(""); }
            char *val = var_get(target); return dupstr(val ? val : "");
        }
        {
            char *at = expr;
            while (isalnum((unsigned char)*at) || *at == '_') at++;
            if (at > expr && *at == '@') {
                *at = 0;
                if (at[2] == 0) {
                    char *qv = sp_nounset_value(expr);
                    if (!qv && sh.opt_u) return dupstr("");
                    if (at[1] == 'a') return sp_trans_a(expr);
                    if (!qv) return dupstr("");
                    if (at[1] == 'Q') return sp_quote_Q(qv);
                    if (at[1] == 'K' || at[1] == 'k') return sp_quote_Q(qv);
                    if (at[1] == 'A') return sp_trans_A(expr, qv);
                    if (at[1] == 'P') return sp_trans_P(qv);
                    if (at[1] == 'E') return sp_trans_E(qv);
                    if (at[1] == 'U') return sp_trans_case(qv, 0);
                    if (at[1] == 'L') return sp_trans_case(qv, 1);
                    if (at[1] == 'u') return sp_trans_case(qv, 2);
                }
                sp_err(sp_line, "unsupported parameter expansion: ${%s@%s}", expr, at + 1); sh.exit_req = 1; sh.exit_code = 2; return dupstr("");
            }
        }
        char *name = expr; char *m = strstr(expr, "##"); size_t skip = 2; if (!m) { m = strstr(expr, "#"); skip = 1; }
        { char *fs = strchr(expr, '/'); if (fs && m && fs < m) m = NULL; }
        if (m) {
            *m = 0; char *v = sp_nounset_value(name); if (!v) return dupstr(""); char *pat = expand_one_mode(m + skip, 1); size_t vl = strlen(v); char *res = NULL;
            if (skip == 2) { for (size_t i = vl + 1; i-- > 0;) { if (i >= 2048) continue; char tmpb[2048]; memcpy(tmpb, v, i); tmpb[i] = 0; if (glob_match(pat, tmpb)) { res = dupstr(v + i); break; } } }
            else { for (size_t i = 0; i <= vl; i++) { if (i >= 2048) break; char tmpb[2048]; memcpy(tmpb, v, i); tmpb[i] = 0; if (glob_match(pat, tmpb)) { res = dupstr(v + i); break; } } }
            free(pat); return res ? res : dupstr(v);
        }
        m = strstr(expr, "%%"); skip = 2; if (!m) { m = strstr(expr, "%"); skip = 1; }
        { char *fs = strchr(expr, '/'); if (fs && m && fs < m) m = NULL; }
        if (m) {
            *m = 0; char *v = sp_nounset_value(name); if (!v) return dupstr(""); char *pat = expand_one_mode(m + skip, 1); size_t l = strlen(v); char *res = NULL;
            if (skip == 2) { for (size_t i = 0; i <= l; i++) { if (glob_match(pat, v + i)) { res = malloc(i + 1); memcpy(res, v, i); res[i] = 0; break; } } }
            else { for (size_t i = l + 1; i-- > 0;) { if (glob_match(pat, v + i)) { res = malloc(i + 1); memcpy(res, v, i); res[i] = 0; break; } if (i == 0) break; } }
            free(pat); return res ? res : dupstr(v);
        }
        /* :offset[:len] */
        colon = strchr(expr, ':'); if (colon) {
            *colon = 0;
            if (!strcmp(expr, "@") || !strcmp(expr, "*")) {
                int st = 0, cnt = 0; sp_pos_slice(colon + 1, &st, &cnt); PcBuf pb; memset(&pb, 0, sizeof(pb)); pc_buf_init(&pb);
                for (int j = 0; j < cnt; j++) { if (j) pc_buf_appendc(&pb, ' '); const char *aj = (st + j < 0) ? (sh.arg0 ? sh.arg0 : "shellpretty") : sh.args[st + j]; pc_buf_append(&pb, aj, strlen(aj)); }
                size_t pl = pb.len; char *pr = pc_buf_take(&pb, &pl); return pr ? pr : dupstr("");
            }
            char *v = var_get(expr); int snum = expr[0] != 0; for (char *dq = expr; *dq; dq++) if (!isdigit((unsigned char)*dq)) { snum = 0; break; } if (snum) { int si = atoi(expr); v = (si >= 1 && si <= sh.nargs) ? sh.args[si - 1] : NULL; } else { v = sp_nounset_value(expr); } if (!v) return dupstr(""); char *oe = colon + 1; char *c2 = NULL; int odep = 0; for (char *oq = oe; *oq; oq++) { if (*oq == '(') odep++; else if (*oq == ')' && odep > 0) odep--; else if (*oq == ':' && odep == 0) { c2 = oq; break; } } int abad = 0; if (c2) *c2 = 0; long long offll = arith(oe, &abad); long off = (long)offll; long len = -1; int haslen = c2 != NULL; if (c2) { len = (long)arith(c2 + 1, &abad); } long lbytes = (long)strlen(v); long ccount = 0; for (const unsigned char *cpq = (const unsigned char *)v; *cpq;) { unsigned dcp = 0; int dn = sp_utf8_decode_one(cpq, &dcp); cpq += dn > 0 ? dn : 1; ccount++; } int offneg = 0; if (off < 0) { off = ccount + off; if (off < 0) { off = 0; offneg = 1; } } if (off > ccount) off = ccount; long take; if (offneg) take = 0; else if (!haslen) take = ccount - off; else if (len < 0) { long end = ccount + len; if (end < 0) end = 0; take = end - off; if (take < 0) take = 0; } else { take = len; if (take > ccount - off) take = ccount - off; } const unsigned char *bp = (const unsigned char *)v; for (long k = 0; k < off && *bp; k++) { unsigned dcp = 0; int dn = sp_utf8_decode_one(bp, &dcp); bp += dn > 0 ? dn : 1; } const unsigned char *ep = bp; for (long k = 0; k < take && *ep; k++) { unsigned dcp = 0; int dn = sp_utf8_decode_one(ep, &dcp); ep += dn > 0 ? dn : 1; } size_t blen = (size_t)(ep - bp); char *r = malloc(blen + 1); memcpy(r, bp, blen); r[blen] = 0; (void)lbytes; return r; }
        /* ${a/pat/repl}, ${a//pat/repl}, ${a/#pat/repl}, ${a/%pat/repl} */
        char *slash = strchr(expr, '/');
        if (slash) {
            int all = slash[1] == '/'; char *pat = slash + (all ? 2 : 1); int anchor = 0;
            if (*pat == '#' || *pat == '%') { anchor = *pat; pat++; all = 0; }
            *slash = 0; char *namee = expr; char *rs = strchr(pat, '/'); char *repl = ""; if (rs) { *rs = 0; repl = rs + 1; }
            char *v = sp_nounset_value(namee); if (!v) return dupstr("");
            char *epat = expand_one_mode(pat, 1);
            PcBuf rpre; memset(&rpre, 0, sizeof(rpre)); pc_buf_init(&rpre);
            for (const char *q = repl; *q; q++) {
                if (*q == '\\' && q[1] == '&') { pc_buf_appendc(&rpre, '\x01'); q++; }
                else if (*q == '\\' && q[1] == '\\') { pc_buf_append(&rpre, "\\\\", 2); q++; }
                else if (*q == '&') { if (sp_shopt_opts & (1ULL << 23)) pc_buf_appendc(&rpre, '\x02'); else pc_buf_appendc(&rpre, '&'); }
                else pc_buf_appendc(&rpre, *q);
            }
            char *erepl = expand_one(rpre.s ? rpre.s : ""); pc_buf_free(&rpre);
            PcBuf o; memset(&o, 0, sizeof(o)); pc_buf_init(&o);
            size_t vl = strlen(v);
            if (!*epat) { pc_buf_append(&o, v, vl); }
            else if (anchor == '#') {
                int found = 0;
                for (size_t m = vl + 1; m-- > 0;) {
                    char *pre = (char *)malloc(m + 1); memcpy(pre, v, m); pre[m] = 0;
                    int hit = glob_match(epat, pre); free(pre);
                    if (hit) { sp_append_repl(&o, erepl, v, m); pc_buf_append(&o, v + m, vl - m); found = 1; break; }
                }
                if (!found) pc_buf_append(&o, v, vl);
            }
            else if (anchor == '%') {
                int found = 0;
                for (size_t i = 0; i <= vl; i++) {
                    if (glob_match(epat, v + i)) { pc_buf_append(&o, v, i); sp_append_repl(&o, erepl, v + i, vl - i); found = 1; break; }
                }
                if (!found) pc_buf_append(&o, v, vl);
            }
            else {
                int haswild = 0; for (const char *pp = epat; *pp; pp++) { if (*pp == '\\' && pp[1]) { pp++; continue; } if (*pp == '*' || *pp == '?' || *pp == '[') haswild = 1; if ((sp_shopt_opts & 1) && (*pp == '@' || *pp == '+' || *pp == '?' || *pp == '*' || *pp == '!') && pp[1] == '(') haswild = 1; }
                if (!haswild) {
                    PcBuf lit; memset(&lit, 0, sizeof(lit)); pc_buf_init(&lit);
                    for (const char *pp = epat; *pp; pp++) { if (*pp == '\\' && pp[1]) pp++; pc_buf_appendc(&lit, *pp); }
                    size_t ll = lit.len; const char *lp = lit.s ? lit.s : "";
                    if (ll == 0) pc_buf_append(&o, v, vl);
                    else {
                        const char *q = v; int done = 0;
                        while (*q) {
                            const char *hit = ((all || !done)) ? strstr(q, lp) : NULL;
                            if (hit) {
                                pc_buf_append(&o, q, (size_t)(hit - q)); sp_append_repl(&o, erepl, hit, ll);
                                q = hit + ll; done = 1; if (!all) { pc_buf_append(&o, q, strlen(q)); break; }
                            } else { pc_buf_append(&o, q, strlen(q)); break; }
                        }
                    }
                    pc_buf_free(&lit);
                } else {
                    size_t i = 0; int done = 0;
                    while (i < vl) {
                        size_t best = 0; int hit = 0;
                        if (all || !done) {
                            for (size_t m = vl - i + 1; m-- > 0;) {
                                char *pre = (char *)malloc(m + 1); memcpy(pre, v + i, m); pre[m] = 0;
                                int hm = glob_match(epat, pre); free(pre);
                                if (hm) { best = m; hit = 1; break; }
                            }
                        }
                        if (hit) {
                            if (best == 0) { pc_buf_appendc(&o, v[i++]); continue; }
                            sp_append_repl(&o, erepl, v + i, best); i += best; done = 1;
                            if (!all) { pc_buf_append(&o, v + i, vl - i); break; }
                        } else pc_buf_appendc(&o, v[i++]);
                    }
                }
            }
            free(epat); free(erepl);
            size_t ol = o.len; char *r = pc_buf_take(&o, &ol); return r ? r : dupstr("");
        }
        for (const char *q = expr; *q; q++) if (!isalnum((unsigned char)*q) && *q != '_') { sp_err(sp_line, "unsupported parameter expansion: ${%s}", expr); sh.exit_req = 1; sh.exit_code = 2; return dupstr(""); }
        char *v = sp_nounset_value(expr); return dupstr(v ? v : "");
    }
    if (*p == '-') { char fb[16]; size_t fn = 0; if (sh.opt_e) fb[fn++] = 'e'; if (sh.opt_f) fb[fn++] = 'f'; fb[fn++] = 'h'; if (sh.opt_u) fb[fn++] = 'u'; if (sh.opt_x) fb[fn++] = 'x'; fb[fn++] = 'B'; fb[fn++] = 'c'; fb[fn] = 0; *used = 1; return dupstr(fb); }
    if (*p == '?') { snprintf(scratch, sizeof(scratch), "%d", sh.status); *used = 1; return dupstr(scratch); }
    if (*p == '#') { snprintf(scratch, sizeof(scratch), "%d", sh.nargs); *used = 1; return dupstr(scratch); }
    if (*p == '$') { snprintf(scratch, sizeof(scratch), "%ld", (long)getpid()); *used = 1; return dupstr(scratch); }
    if (*p == '!') { snprintf(scratch, sizeof(scratch), "%ld", (long)sp_last_bg_pid); *used = 1; return dupstr(scratch); }
    if (*p == '0') { *used = 1; return dupstr(sh.arg0 ? sh.arg0 : "shellpretty"); }
    if (*p == '@' || *p == '*') { *used = 1; PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); for (int i = 0; i < sh.nargs; i++) { if (i) pc_buf_appendc(&b, *p == '*' ? ' ' : '\x1f'); pc_buf_append(&b, sh.args[i], strlen(sh.args[i])); } size_t n = b.len; char *r = pc_buf_take(&b, &n); return r ? r : dupstr(""); }
    if (*p == '(' ) {
        const char *q = p + 1;
        if (*q == '(') {
            const char *s = p + 2; int depth2 = 0;
            while (*s) { if (*s == '(') depth2++; else if (*s == ')') { if (depth2 == 0) break; depth2--; } s++; }
            size_t n = (size_t)(s - (p + 2)); char a[n + 1]; memcpy(a, p + 2, n); a[n] = 0;
            int nt_save = sp_no_tilde_expand; sp_no_tilde_expand = 1; char *ea = expand_one(a); sp_no_tilde_expand = nt_save; int bad = 0; long long v = arith(ea, &bad); free(ea);
            if (bad) { if (!(sh.exit_req && sh.exit_code == 127)) { if (sp_ar_detail[0]) sp_err(sp_line, "%s", sp_ar_detail); else sp_err(sp_line, "arithmetic syntax error: %s", a); sh.exit_req = 1; sh.exit_code = 1; } return dupstr(""); }
            snprintf(scratch, sizeof(scratch), "%lld", v); *used = (size_t)((s - p) + 2); return dupstr(scratch);
        }
        q = sp_skip_subst(p + 1, ')'); if (!q) q = p + strlen(p);
        size_t n = (size_t)(q - (p + 1)); char *code = malloc(n + 1); memcpy(code, p + 1, n); code[n] = 0; char *r = command_subst(code); free(code); *used = (size_t)(q - p + 1); return r;
    }
    if (isdigit((unsigned char)*p)) { int idx = 0; while (isdigit((unsigned char)*p)) { idx = idx * 10 + (*p - '0'); p++; *used += 1; } *used = (size_t)(p - raw); if (idx >= 1 && idx <= sh.nargs) return dupstr(sh.args[idx - 1]); if (sh.opt_u) { char nb[32]; snprintf(nb, sizeof(nb), "$%d", idx); sp_err(sp_line, "%s: unbound variable", nb); sh.exit_req = 1; sh.exit_code = 127; } return dupstr(""); }
    if (isalpha((unsigned char)*p) || *p == '_') { const char *s = p; while (isalnum((unsigned char)*p) || *p == '_') p++; size_t n = (size_t)(p - s); char nm[128]; if (n >= sizeof(nm)) n = sizeof(nm) - 1; memcpy(nm, s, n); nm[n] = 0; *used = (size_t)(p - raw); char *v = sp_nounset_value(nm); return dupstr(v ? v : ""); }
    *used = 0; return dupstr("$");
}

static int field_wild(const char *s) { int q = 0; for (; *s; s++) { if (*s == '\\') { if (s[1]) s++; continue; } if (*s == '*' || *s == '?' || *s == '[') q = 1; if ((sp_shopt_opts & 1) && (*s == '@' || *s == '+' || *s == '?' || *s == '*' || *s == '!') && s[1] == '(') q = 1; } return q; }
static void append_qchar(PcBuf *b, char c) { if (c == '\\' || c == '*' || c == '?' || c == '[') pc_buf_appendc(b, '\\'); pc_buf_appendc(b, c); }
static void append_qstr(PcBuf *b, const char *s) { while (*s) append_qchar(b, *s++); }
static void unesc_copy(const char *s, char *d, size_t cap)
{
    size_t o = 0;
    while (*s && o + 1 < cap) {
        if (*s == '\\' && s[1] && (s[1] == '\\' || s[1] == '*' || s[1] == '?' || s[1] == '[')) s++;
        d[o++] = *s++;
    }
    d[o] = 0;
}

static void sp_flush_field(PcBuf *cur, int *has, SV *out, int force)
{
    if (*has || cur->len > 0 || force) {
        size_t n = cur->len; char *tmp = pc_buf_take(cur, &n);
        svadd(out, tmp ? tmp : ""); free(tmp); *has = 0;
    }
}
static void append_piece(PcBuf *cur, int *has, const char *piece, int split, SV *out)
{
    if (!split) { pc_buf_append(cur, piece, strlen(piece)); *has = 1; return; }
    if (!*piece) return;
    const char *ifs = var_get("IFS"); if (!ifs) ifs = " \t\n";
    if (!*ifs) { pc_buf_append(cur, piece, strlen(piece)); *has = 1; return; }
    const char *p = piece; int suppress = 0, last_nonws = 0;
    while (*p) {
        int skipped_ws = 0;
        while (*p && strchr(" \t\n", *p) && strchr(ifs, *p)) { p++; skipped_ws = 1; }
        if (skipped_ws) {
            if (*has || cur->len > 0) { sp_flush_field(cur, has, out, 0); suppress = 1; last_nonws = 0; }
        }
        if (!*p) break;
        if (strchr(ifs, *p) && !strchr(" \t\n", *p)) {
            if (*has || cur->len > 0) sp_flush_field(cur, has, out, 0);
            else if (!suppress) svadd(out, "");
            suppress = 0; last_nonws = 1; p++;
            continue;
        }
        const char *st = p;
        while (*p && !strchr(ifs, *p)) p++;
        pc_buf_append(cur, st, (size_t)(p - st));
        *has = 1; suppress = 0; last_nonws = 0;
    }
}
static void expand_add(const char *raw, SV *out, int heredoc_mode)
{
    PcBuf cur; memset(&cur, 0, sizeof(cur)); pc_buf_init(&cur); int has = 0;
    for (const char *p = raw; *p;) {
        unsigned char c = (unsigned char)*p;
        if ((c == '<' || c == '>') && p[1] == '(' && !heredoc_mode) {
            const char *ps = p + 2; const char *pe = sp_skip_subst(ps, ')');
            if (pe) { size_t cl = (size_t)(pe - ps); char *pcode = (char *)malloc(cl + 1); memcpy(pcode, ps, cl); pcode[cl] = 0; char *path = (c == '<') ? process_subst(pcode) : process_out_prepare(pcode); free(pcode); append_qstr(&cur, path); free(path); has = 1; p = pe + 1; continue; }
        }
        if (heredoc_mode) {
            if (c == '\\' && (p[1] == '$' || p[1] == '`' || p[1] == '\\' || p[1] == '\n')) { if (p[1] == '\n') { p += 2; continue; } pc_buf_appendc(&cur, p[1]); p += 2; continue; }
            if (c == '$') { size_t used = 0; char *v = param_expand(p + 1, &used, NULL); pc_buf_append(&cur, v, strlen(v)); free(v); p += 1 + used; has = 1; continue; }
            if (c == '`') { const char *e = strchr(p + 1, '`'); if (e) { size_t n = (size_t)(e - p - 1); char *code = malloc(n + 1); memcpy(code, p + 1, n); code[n] = 0; char *v = command_subst(code); free(code); pc_buf_append(&cur, v, strlen(v)); free(v); p = e + 1; has = 1; continue; } }
            pc_buf_appendc(&cur, (char)c); p++; has = 1; continue;
        }
        if (c == '\\') { if (!p[1]) { p++; continue; } if (p[1] == '\n') { p += 2; continue; } append_qchar(&cur, p[1]); p += 2; has = 1; continue; }
        if (c == '\'') { p++; has = 1; while (*p && *p != '\'') append_qchar(&cur, *p++); if (*p) p++; continue; }
        if (c == '"') {
            p++; has = 1;
            while (*p && *p != '"') {
                if (*p == '\\' && p[1] && (p[1] == '$' || p[1] == '`' || p[1] == '"' || p[1] == '\\' || p[1] == '\n')) { if (p[1] != '\n') append_qchar(&cur, p[1]); p += 2; continue; }
                if (*p == '$' && p[1] == '{' && (p[2] == '@' || p[2] == '*') && p[3] == ':') {
                    const char *pe = strchr(p + 4, '}');
                    if (pe) {
                        char spec[256]; size_t sl = (size_t)(pe - (p + 4)); if (sl >= sizeof(spec)) sl = sizeof(spec) - 1; memcpy(spec, p + 4, sl); spec[sl] = 0;
                        int st = 0, cnt = 0; sp_pos_slice(spec, &st, &cnt);
                        if (p[2] == '@') {
                            for (int j = 0; j < cnt; j++) {
                                const char *aj = (st + j < 0) ? (sh.arg0 ? sh.arg0 : "shellpretty") : sh.args[st + j];
                                append_qstr(&cur, aj);
                                if (j + 1 < cnt) { size_t nn = cur.len; char *fl = pc_buf_take(&cur, &nn); svadd(out, fl ? fl : ""); free(fl); }
                            }
                            if (cnt > 0) has = 1;
                        } else {
                            for (int j = 0; j < cnt; j++) { if (j) append_qchar(&cur, ' '); const char *aj = (st + j < 0) ? (sh.arg0 ? sh.arg0 : "shellpretty") : sh.args[st + j]; append_qstr(&cur, aj); }
                            if (cnt > 0) has = 1;
                        }
                        p = pe + 1; continue;
                    }
                }
                if (*p == '$' && p[1] == '{') {
                    const char *ce = sp_skip_subst(p + 2, '}');
                    if (ce) {
                        size_t xl = (size_t)(ce - (p + 2)); char *xe = (char *)malloc(xl + 1); memcpy(xe, p + 2, xl); xe[xl] = 0; SpArrRef ar;
                        const char *asuf = NULL;
                        int arrlike = sp_arr_parse_full(xe, &ar, &asuf) && (ar.is_at || ar.is_star) && (!asuf || *asuf == ':') && !sp_arr_is_pseudo(ar.name); int keylike = 0;
                        if (!arrlike && !asuf && xe[0] == '!') keylike = sp_arr_parse_expr(xe + 1, &ar) && (ar.is_at || ar.is_star);
                        if (arrlike || keylike) {
                            Var *av = vfind(ar.name);
                            int sstart = 0, scount = av && av->is_array ? sp_arr_count(av->arr) : 0;
                            if (arrlike && asuf && *asuf == ':') sp_arr_slice_bounds(av, asuf + 1, &sstart, &scount);
                            free(xe);
                            if (sp_no_split || ar.is_star) {
                                const char *ifs = var_get("IFS"); char sep = (ifs && *ifs) ? *ifs : (ar.is_star ? 0 : ' '); int firstel = 1, pos = 0;
                                if (av && av->is_array) for (ArrEnt *e = av->arr; e; e = e->next) {
                                    int inc = keylike || (pos >= sstart && pos < sstart + scount); pos++; if (!inc) continue;
                                    if (!firstel && sep) append_qchar(&cur, sep);
                                    if (keylike) { char kb[32]; snprintf(kb, sizeof(kb), "%lld", e->idx); append_qstr(&cur, kb); } else append_qstr(&cur, e->val ? e->val : ""); firstel = 0; has = 1;
                                }
                                if (ar.is_star && firstel) has = 1;
                            } else {
                                int cnt = scount;
                                if (cnt == 0) { if (!cur.len && has == 1) has = 0; }
                                else {
                                    int idx = 0, pos = 0;
                                    for (ArrEnt *e = av->arr; e; e = e->next) {
                                        int inc = pos >= sstart && pos < sstart + scount; pos++; if (!inc) continue;
                                        if (keylike) { char kb[32]; snprintf(kb, sizeof(kb), "%lld", e->idx); append_qstr(&cur, kb); } else append_qstr(&cur, e->val ? e->val : ""); has = 1;
                                        if (idx + 1 < cnt) { size_t nn = cur.len; char *fl = pc_buf_take(&cur, &nn); svadd(out, fl ? fl : ""); free(fl); } idx++;
                                    }
                                }
                            }
                            p = ce + 1; continue;
                        } else free(xe);
                    }
                }
                if (*p == '$' && (p[1] == '@' || (p[1] == '{' && p[2] == '@' && p[3] == '}'))) {
                    p += (p[1] == '{') ? 4 : 2; if (sh.nargs == 0) { has = 0; continue; }
                    for (int ai = 0; ai < sh.nargs; ai++) {
                        append_qstr(&cur, sh.args[ai]);
                        if (ai + 1 < sh.nargs) { size_t nn = cur.len; char *fl = pc_buf_take(&cur, &nn); svadd(out, fl ? fl : ""); free(fl); }
                    }
                    size_t nn = cur.len; char *fl = pc_buf_take(&cur, &nn); svadd(out, fl ? fl : ""); free(fl); has = 0; continue;
                }
                if (*p == '$') { size_t used = 0; char *v = param_expand(p + 1, &used, NULL); append_qstr(&cur, v); free(v); p += 1 + used; continue; }
                if (*p == '`') { const char *e = strchr(p + 1, '`'); if (e) { size_t n = (size_t)(e - p - 1); char *code = malloc(n + 1); memcpy(code, p + 1, n); code[n] = 0; char *v = command_subst(code); free(code); append_qstr(&cur, v); free(v); p = e + 1; continue; } }
                append_qchar(&cur, *p++);
            }
            if (*p == '"') p++; continue;
        }
        if (c == '$' && p[1] == '\'') {
            p += 2; has = 1;
            while (*p && *p != '\'') {
                if (*p == '\\' && p[1]) {
                    p++; char e = *p++;
                    if (e == 'n') append_qchar(&cur, '\n'); else if (e == 't') append_qchar(&cur, '\t'); else if (e == 'r') append_qchar(&cur, '\r');
                    else if (e == 'a') append_qchar(&cur, '\a'); else if (e == 'b') append_qchar(&cur, '\b'); else if (e == 'f') append_qchar(&cur, '\f'); else if (e == 'v') append_qchar(&cur, '\v'); else if (e == 'e') append_qchar(&cur, 27);
                    else if (e == '\\') append_qchar(&cur, '\\'); else if (e == '\'') append_qchar(&cur, '\''); else if (e == '"') append_qchar(&cur, '"');
                    else if (e == 'x') { int v = 0, n = 0; while (n < 2 && isxdigit((unsigned char)*p)) { char h = *p++; v = v * 16 + (isdigit((unsigned char)h) ? h - '0' : tolower((unsigned char)h) - 'a' + 10); n++; } append_qchar(&cur, (char)v); }
                    else if (e >= '0' && e <= '7') { int v = e - '0', n = 1; while (n < 3 && *p >= '0' && *p <= '7') { v = v * 8 + (*p++ - '0'); n++; } append_qchar(&cur, (char)v); }
                    else if (e == 'u' || e == 'U') {
                        int maxd = (e == 'u') ? 4 : 8; unsigned long cp = 0; int n = 0;
                        while (n < maxd && isxdigit((unsigned char)*p)) { char h = *p++; cp = cp * 16 + (unsigned long)(isdigit((unsigned char)h) ? h - '0' : tolower((unsigned char)h) - 'a' + 10); n++; }
                        if (n == 0) { append_qchar(&cur, e); }
                        else if (cp <= 0x7F) append_qchar(&cur, (char)cp);
                        else if (cp <= 0x7FF) { append_qchar(&cur, (char)(0xC0 | (cp >> 6))); append_qchar(&cur, (char)(0x80 | (cp & 0x3F))); }
                        else if (cp <= 0xFFFF) { append_qchar(&cur, (char)(0xE0 | (cp >> 12))); append_qchar(&cur, (char)(0x80 | ((cp >> 6) & 0x3F))); append_qchar(&cur, (char)(0x80 | (cp & 0x3F))); }
                        else if (cp <= 0x10FFFF) { append_qchar(&cur, (char)(0xF0 | (cp >> 18))); append_qchar(&cur, (char)(0x80 | ((cp >> 12) & 0x3F))); append_qchar(&cur, (char)(0x80 | ((cp >> 6) & 0x3F))); append_qchar(&cur, (char)(0x80 | (cp & 0x3F))); }
                        else append_qchar(&cur, '?');
                    }
                    else if (e == 'c' && *p) { unsigned char cc = (unsigned char)*p++; append_qchar(&cur, (char)(toupper(cc) & 0x1F)); }
                    else append_qchar(&cur, e);
                } else append_qchar(&cur, *p++);
            }
            if (*p == '\'') p++; continue;
        }
        if (c == '$') {
            if (p[1] == '\'') { p++; continue; }
            size_t used = 0;
            if (p[1] == '{' && (p[2] == '@' || p[2] == '*') && p[3] == ':') {
                const char *pe = strchr(p + 4, '}');
                if (pe) {
                    char spec[256]; size_t sl = (size_t)(pe - (p + 4)); if (sl >= sizeof(spec)) sl = sizeof(spec) - 1; memcpy(spec, p + 4, sl); spec[sl] = 0;
                    int st = 0, cnt = 0; sp_pos_slice(spec, &st, &cnt);
                    if (sp_no_split) {
                        for (int j = 0; j < cnt; j++) { if (j) pc_buf_appendc(&cur, ' '); const char *aj = (st + j < 0) ? (sh.arg0 ? sh.arg0 : "shellpretty") : sh.args[st + j]; pc_buf_append(&cur, aj, strlen(aj)); }
                        if (cnt > 0) has = 1;
                    } else {
                        for (int j = 0; j < cnt; j++) {
                            const char *aj = (st + j < 0) ? (sh.arg0 ? sh.arg0 : "shellpretty") : sh.args[st + j];
                            if (!aj[0]) continue;
                            append_piece(&cur, &has, aj, 1, out);
                            if (has) { size_t n = cur.len; char *f = pc_buf_take(&cur, &n); svadd(out, f ? f : ""); free(f); has = 0; }
                        }
                    }
                    p = pe + 1; continue;
                }
            }
            if (p[1] == '{' && !heredoc_mode) {
                const char *ce = sp_skip_subst(p + 2, '}');
                if (ce) {
                    size_t xl = (size_t)(ce - (p + 2)); char *xe = (char *)malloc(xl + 1); memcpy(xe, p + 2, xl); xe[xl] = 0; SpArrRef ar;
                    const char *asuf = NULL;
                    int arrlike = sp_arr_parse_full(xe, &ar, &asuf) && (ar.is_at || ar.is_star) && (!asuf || *asuf == ':') && !sp_arr_is_pseudo(ar.name); int keylike = 0;
                    if (!arrlike && !asuf && xe[0] == '!') keylike = sp_arr_parse_expr(xe + 1, &ar) && (ar.is_at || ar.is_star);
                    if (arrlike || keylike) {
                        Var *av = vfind(ar.name); const char *ifs = var_get("IFS"); char isep = (ifs && *ifs) ? *ifs : ' ';
                        int sstart = 0, scount = av && av->is_array ? sp_arr_count(av->arr) : 0;
                        if (arrlike && asuf && *asuf == ':') sp_arr_slice_bounds(av, asuf + 1, &sstart, &scount);
                        free(xe);
                        if (sp_no_split) {
                            PcBuf jb; memset(&jb, 0, sizeof(jb)); pc_buf_init(&jb); int first = 1, pos = 0;
                            if (av && av->is_array) for (ArrEnt *e = av->arr; e; e = e->next) { int inc = keylike || (pos >= sstart && pos < sstart + scount); pos++; if (!inc) continue; if (!first && isep) pc_buf_appendc(&jb, isep); if (keylike) { char kb[32]; snprintf(kb, sizeof(kb), "%lld", e->idx); pc_buf_append(&jb, kb, strlen(kb)); } else pc_buf_append(&jb, e->val ? e->val : "", strlen(e->val ? e->val : "")); first = 0; }
                            pc_buf_append(&cur, jb.s ? jb.s : "", jb.len); pc_buf_free(&jb); has = 1;
                        } else if (ar.is_at) {
                            int pos = 0;
                            if (av && av->is_array) for (ArrEnt *e = av->arr; e; e = e->next) { int inc = keylike || (pos >= sstart && pos < sstart + scount); pos++; if (!inc) continue; char kb[32]; const char *vv = e->val ? e->val : ""; if (keylike) { snprintf(kb, sizeof(kb), "%lld", e->idx); vv = kb; } int eh = has; append_piece(&cur, &has, vv, 1, out); if (has) { size_t nn = cur.len; char *fl = pc_buf_take(&cur, &nn); svadd(out, fl ? fl : ""); free(fl); has = 0; } else has = eh; }
                        } else {
                            PcBuf jb; memset(&jb, 0, sizeof(jb)); pc_buf_init(&jb); int first = 1, pos = 0;
                            if (av && av->is_array) for (ArrEnt *e = av->arr; e; e = e->next) { int inc = keylike || (pos >= sstart && pos < sstart + scount); pos++; if (!inc) continue; if (!first && isep) pc_buf_appendc(&jb, isep); if (keylike) { char kb[32]; snprintf(kb, sizeof(kb), "%lld", e->idx); pc_buf_append(&jb, kb, strlen(kb)); } else pc_buf_append(&jb, e->val ? e->val : "", strlen(e->val ? e->val : "")); first = 0; }
                            int eh = has; append_piece(&cur, &has, jb.s ? jb.s : "", 1, out); pc_buf_free(&jb); has = has || eh;
                        }
                        p = ce + 1; continue;
                    } else free(xe);
                }
            }
            if ((p[1] == '@' || (p[1] == '{' && p[2] == '@' && p[3] == '}')) && !heredoc_mode) { p += (p[1] == '{') ? 4 : 2; if (sp_no_split) { for (int i = 0; i < sh.nargs; i++) { if (i) pc_buf_appendc(&cur, ' '); pc_buf_append(&cur, sh.args[i], strlen(sh.args[i])); } has = 1; continue; } has = 0; for (int i = 0; i < sh.nargs; i++) { if (!sh.args[i][0]) continue; append_piece(&cur, &has, sh.args[i], 1, out); if (has) { size_t n = cur.len; char *f = pc_buf_take(&cur, &n); svadd(out, f ? f : ""); free(f); has = 0; } } continue; }
            char *v = param_expand(p + 1, &used, NULL); int had = has;
            append_piece(&cur, &has, v, !sp_no_split, out); free(v); has = had || has; p += 1 + used; continue;
        }
        if (c == '`') {
            const char *e = strchr(p + 1, '`'); if (e) { size_t n = (size_t)(e - p - 1); char *code = malloc(n + 1); memcpy(code, p + 1, n); code[n] = 0; char *v = command_subst(code); free(code); append_piece(&cur, &has, v, !sp_no_split, out); free(v); p = e + 1; continue; }
        }
        if (c == '~' && p == raw && !sp_no_tilde_expand) {
            if (p[1] == '\0' || p[1] == '/') { char *home = var_get("HOME"); if (home) { pc_buf_append(&cur, home, strlen(home)); p++; has = 1; continue; } }
            else if (p[1] == '+' && (p[2] == '\0' || p[2] == '/')) { char *pw = var_get("PWD"); if (pw) { pc_buf_append(&cur, pw, strlen(pw)); p += 2; has = 1; continue; } }
            else if (p[1] == '-' && (p[2] == '\0' || p[2] == '/')) { char *ow = var_get("OLDPWD"); if (ow) { pc_buf_append(&cur, ow, strlen(ow)); p += 2; has = 1; continue; } }
            else if (isalpha((unsigned char)p[1]) || p[1] == '_') {
                const char *un = p + 1; const char *ue = un; while (isalnum((unsigned char)*ue) || *ue == '_' || *ue == '-') ue++;
                if (*ue == '\0' || *ue == '/') { char nb[128]; size_t ul = (size_t)(ue - un); if (ul >= sizeof(nb)) ul = sizeof(nb) - 1; memcpy(nb, un, ul); nb[ul] = 0; struct passwd *pw = getpwnam(nb); if (pw && pw->pw_dir) { pc_buf_append(&cur, pw->pw_dir, strlen(pw->pw_dir)); p = ue; has = 1; continue; } }
            }
        }
        pc_buf_appendc(&cur, (char)c); p++; has = 1;
    }
    if (has || cur.len > 0) { size_t n = cur.len; char *f = pc_buf_take(&cur, &n); svadd(out, f ? f : ""); free(f); }
    pc_buf_free(&cur);
}

static void add_unescaped(SV *out, const char *word)
{
    /* Command words may be arbitrarily long (large literals, declare state
       restored by a background job, etc.); size the unescape buffer exactly. */
    size_t n = strlen(word); char *tmp = (char *)malloc(n + 1);
    if (!tmp) return;
    unesc_copy(word, tmp, n + 1); svadd(out, tmp); free(tmp);
}
static int sp_glob_match_ci(const char *pat, const char *name)
{
    char *p = dupstr(pat), *n = dupstr(name);
    for (char *q = p; *q; q++) *q = (char)tolower((unsigned char)*q);
    for (char *q = n; *q; q++) *q = (char)tolower((unsigned char)*q);
    int r = glob_match(p, n); free(p); free(n); return r;
}
static int sp_has_wild(const char *s)
{
    for (const char *q = s; *q; q++) { if (*q == '\\' && q[1]) { q++; continue; } if (*q == '*' || *q == '?' || *q == '[') return 1; }
    return 0;
}
static char *sp_join_path(const char *disp, const char *name)
{
    size_t a = strlen(disp), b = strlen(name); char *r = (char *)malloc(a + b + 2);
    if (a == 0) memcpy(r, name, b + 1);
    else if (a == 1 && disp[0] == '/') { r[0] = '/'; memcpy(r + 1, name, b + 1); }
    else { memcpy(r, disp, a); r[a] = '/'; memcpy(r + a + 1, name, b + 1); }
    return r;
}
static void sp_glob_walk(const char *disp, const char *rest, int dotglob, int nocase, int globstar, SV *out)
{
    while (*rest == '/') rest++;
    if (!*rest) return;
    const char *sl = strchr(rest, '/'); size_t clen = sl ? (size_t)(sl - rest) : strlen(rest);
    if (clen >= 512) return; char comp[512]; memcpy(comp, rest, clen); comp[clen] = 0;
    const char *next = sl ? sl + 1 : NULL; int is_last = next == NULL;
    if (!strcmp(comp, "**") && globstar) {
        if (!is_last) sp_glob_walk(disp, next, dotglob, nocase, globstar, out);
        const char *dir = *disp ? disp : "."; DIR *d = opendir(dir); if (!d) return; struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            if (de->d_name[0] == '.' && !dotglob) continue;
            char *nd = sp_join_path(disp, de->d_name); struct stat st; int isdir = stat(nd, &st) == 0 && S_ISDIR(st.st_mode);
            if (isdir) { if (is_last) { svadd(out, nd); if (globstar) sp_glob_walk(nd, "**", dotglob, nocase, globstar, out); } else sp_glob_walk(nd, rest, dotglob, nocase, globstar, out); }
            else if (is_last) svadd(out, nd);
            free(nd);
        }
        closedir(d); return;
    }
    if (sp_has_wild(comp)) {
        const char *dir = *disp ? disp : "."; DIR *d = opendir(dir); if (!d) return; struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            if (de->d_name[0] == '.' && comp[0] != '.' && !dotglob) continue;
            int hit = nocase ? sp_glob_match_ci(comp, de->d_name) : glob_match(comp, de->d_name);
            if (!hit) continue;
            char *nd = sp_join_path(disp, de->d_name);
            if (is_last) svadd(out, nd);
            else { struct stat st; if (stat(nd, &st) == 0 && S_ISDIR(st.st_mode)) sp_glob_walk(nd, next, dotglob, nocase, globstar, out); }
            free(nd);
        }
        closedir(d); return;
    }
    char lit[512]; unesc_copy(comp, lit, sizeof(lit)); char *nd = sp_join_path(disp, lit);
    if (is_last) { struct stat st; if (stat(nd, &st) == 0) svadd(out, nd); }
    else { struct stat st; if (stat(nd, &st) == 0 && S_ISDIR(st.st_mode)) sp_glob_walk(nd, next, dotglob, nocase, globstar, out); }
    free(nd);
}
static char *sp_failglob_pat = NULL;
static int sp_failglob_pending = 0;
static void glob_nomatch(SV *out, const char *word, int nullglob)
{
    if ((sp_shopt_opts >> 4) & 1) { if (!sp_failglob_pending) { sp_failglob_pending = 1; free(sp_failglob_pat); sp_failglob_pat = dupstr(word); } return; }
    if (!nullglob) add_unescaped(out, word);
}
static void glob_add_path(SV *out, const char *word)
{
    int nullglob = (sp_shopt_opts >> 1) & 1, dotglob = (sp_shopt_opts >> 2) & 1, globstar = (sp_shopt_opts >> 3) & 1, nocaseglob = (sp_shopt_opts >> 5) & 1;
    size_t wl = strlen(word); int trailing = wl > 1 && word[wl - 1] == '/';
    char *wc = dupstr(word); if (trailing) { while (strlen(wc) > 1 && wc[strlen(wc) - 1] == '/') wc[strlen(wc) - 1] = 0; }
    SV found; memset(&found, 0, sizeof(found));
    if (wc[0] == '/') { char *rest = dupstr(wc + 1); sp_glob_walk("/", rest, dotglob, nocaseglob, globstar, &found); free(rest); }
    else sp_glob_walk("", wc, dotglob, nocaseglob, globstar, &found);
    if (globstar && wl >= 4) {
        size_t wcl = strlen(wc);
        if (wcl > 3 && !strcmp(wc + wcl - 3, "/**")) {
            size_t plen = wcl - 3; char pre[1400];
            if (plen == 1 && wc[0] == '/') { svadd(&found, "/"); }
            else if (plen < sizeof(pre)) {
                memcpy(pre, wc, plen); pre[plen] = 0;
                int pw = 0; for (const char *q = pre; *q; q++) { if (*q == '\\' && q[1]) { q++; continue; } if (*q == '*' || *q == '?' || *q == '[') { pw = 1; break; } }
                if (!pw) { struct stat pst; if (stat(pre, &pst) == 0 && S_ISDIR(pst.st_mode)) { if (trailing) svadd(&found, pre); else { char pbuf[1410]; snprintf(pbuf, sizeof(pbuf), "%s/", pre); svadd(&found, pbuf); } } }
                else if (!strstr(pre, "**")) {
                    SV pfx; memset(&pfx, 0, sizeof(pfx)); glob_add_path(&pfx, pre);
                    for (int pi = 0; pi < pfx.n; pi++) { struct stat pst; if (stat(pfx.v[pi], &pst) == 0 && S_ISDIR(pst.st_mode)) svadd(&found, pfx.v[pi]); }
                    svfree(&pfx);
                }
            }
        }
    }
    if (trailing) {
        SV dirs; memset(&dirs, 0, sizeof(dirs));
        for (int i = 0; i < found.n; i++) { struct stat st; if (stat(found.v[i], &st) == 0 && S_ISDIR(st.st_mode)) { size_t l = strlen(found.v[i]); char *d = (char *)malloc(l + 2); memcpy(d, found.v[i], l); d[l] = '/'; d[l + 1] = 0; svadd(&dirs, d); free(d); } }
        svfree(&found); found = dirs;
    }
    free(wc);
    if (!found.n) { svfree(&found); glob_nomatch(out, word, nullglob); return; }
    for (int i = 0; i < found.n; i++) for (int j = i + 1; j < found.n; j++) if (strcmp(found.v[i], found.v[j]) > 0) { char *t = found.v[i]; found.v[i] = found.v[j]; found.v[j] = t; }
    for (int i = 0; i < found.n; i++) { if (i == 0 || strcmp(found.v[i], found.v[i - 1]) != 0) svadd(out, found.v[i]); } svfree(&found);
}
static void glob_add(SV *out, const char *word)
{
    if (sh.opt_f || !field_wild(word)) { add_unescaped(out, word); return; }
    int nullglob = (sp_shopt_opts >> 1) & 1, dotglob = (sp_shopt_opts >> 2) & 1, nocaseglob = (sp_shopt_opts >> 5) & 1;
    if (((sp_shopt_opts >> 3) & 1) && !strcmp(word, "**")) { glob_add_path(out, word); return; }
    const char *lastslash = strrchr(word, '/');
    if (lastslash) {
        int dirwild = 0; for (const char *q = word; q < lastslash; q++) { if (*q == '\\' && q + 1 < lastslash) { q++; continue; } if (*q == '*' || *q == '?' || *q == '[') { dirwild = 1; break; } }
        if (dirwild || strstr(word, "**")) { glob_add_path(out, word); return; }
    }
    char dir[1024] = "."; const char *pat = word; const char *slash = strrchr(word, '/');
    if (slash) { size_t n = (size_t)(slash - word); if (n == 0) { dir[0] = '/'; dir[1] = 0; } else { char rawdir[1024]; if (n >= sizeof(rawdir)) n = sizeof(rawdir) - 1; memcpy(rawdir, word, n); rawdir[n] = 0; unesc_copy(rawdir, dir, sizeof(dir)); } pat = slash + 1; }
    DIR *d = opendir(dir); if (!d) { glob_nomatch(out, word, nullglob); return; }
    SV names; memset(&names, 0, sizeof(names)); struct dirent *de;
    while ((de = readdir(d))) {
        const char *nm = de->d_name;
        if (!strcmp(nm, ".") || !strcmp(nm, "..")) continue;
        if (nm[0] == '.' && pat[0] != '.' && !dotglob) continue;
        int hit = nocaseglob ? sp_glob_match_ci(pat, nm) : glob_match(pat, nm);
        if (hit) { char full[1400]; if (slash) snprintf(full, sizeof(full), "%s/%s", dir[0] == '/' && strlen(dir) == 1 ? "" : dir, nm); else snprintf(full, sizeof(full), "%s", nm); svadd(&names, full); }
    }
    closedir(d);
    if (!names.n) { svfree(&names); glob_nomatch(out, word, nullglob); return; }
    for (int i = 0; i < names.n; i++) for (int j = i + 1; j < names.n; j++) if (strcmp(names.v[i], names.v[j]) > 0) { char *t = names.v[i]; names.v[i] = names.v[j]; names.v[j] = t; }
    for (int i = 0; i < names.n; i++) svadd(out, names.v[i]); svfree(&names);
}

static void brace_expand_raw(const char *raw, SV *out, int depth)
{
    if (depth > 8) { svadd(out, raw); return; }
    int n = (int)strlen(raw); int oq = 0; char qc = 0;
    for (int i = 0; i < n; i++) {
        char c = raw[i];
        if (c == '\\' && qc != '\'' && i + 1 < n) { i++; continue; }
        if (qc) { if (c == qc) qc = 0; continue; }
        if (c == '"' || (c == '$' && (raw[i + 1] == '(' || raw[i + 1] == '{'))) { const char *e = c == '"' ? sp_skip_dquote(raw + i + 1) : sp_skip_subst(raw + i + 2, raw[i + 1] == '(' ? ')' : '}'); if (!e) break; i = (int)(e - raw); continue; }
        if (c == '\'') { qc = c; continue; }
        if (c == '{' && !(i > 0 && raw[i - 1] == '$')) {
            int depth2 = 0, close = -1; char q2 = 0;
            for (int j = i; j < n; j++) {
                char d = raw[j];
                if (d == '\\' && q2 != '\'' && j + 1 < n) { j++; continue; }
                if (q2) { if (d == q2) q2 = 0; continue; }
                if (d == '\'' || d == '"') { q2 = d; continue; }
                if (d == '{' && !(j > 0 && raw[j - 1] == '$')) depth2++;
                else if (d == '}') { depth2--; if (depth2 == 0) { close = j; break; } }
            }
            if (close < 0) break;
            PcBuf mid; memset(&mid, 0, sizeof(mid)); pc_buf_init(&mid); pc_buf_append(&mid, raw + i + 1, (size_t)(close - i - 1));
            char *content = mid.s ? mid.s : pc_strdup("");
            int hascomma = 0, hasrange = 0;
            int bdepth = 0; char bq = 0;
            for (char *q = content; *q; q++) {
                if (*q == '\\' && bq != '\'' && q[1]) { q++; continue; }
                if (bq) { if (*q == bq) bq = 0; continue; }
                if (*q == '\'' || *q == '"') { bq = *q; continue; }
                if (*q == '{') { bdepth++; continue; }
                if (*q == '}') { if (bdepth > 0) bdepth--; continue; }
                if (bdepth == 0) { if (*q == ',') hascomma = 1; if (q[0] == '.' && q[1] == '.') hasrange = 1; }
            }
            if (!hascomma && !hasrange) { pc_buf_free(&mid); continue; }
            char *parts[256]; int np = 0;
            if (hascomma) {
                char *q = content; parts[np++] = q; int cdepth = 0; char cq = 0;
                for (; *q; q++) {
                    if (*q == '\\' && cq != '\'' && q[1]) { q++; continue; }
                    if (cq) { if (*q == cq) cq = 0; continue; }
                    if (*q == '\'' || *q == '"') { cq = *q; continue; }
                    if (*q == '{') cdepth++; else if (*q == '}') { if (cdepth > 0) cdepth--; }
                    else if (*q == ',' && cdepth == 0) { *q = 0; if (np < 256) parts[np++] = q + 1; }
                }
            } else {
                char *dots = strstr(content, ".."); if (dots) {
                    *dots = 0; char *stepstr = strstr(dots + 2, ".."); long step = 1; if (stepstr) { *stepstr = 0; step = atol(stepstr + 2); if (!step) step = 1; if (step < 0) step = -step; }
                    if (strlen(content) == 1 && strlen(dots + 2) == 1 && isalpha((unsigned char)content[0]) && isalpha((unsigned char)(dots + 2)[0])) {
                        int sc = (unsigned char)content[0], ec = (unsigned char)(dots + 2)[0];
                        if (sc <= ec) { for (int cc = sc; cc <= ec && np < 200; cc += (int)step) { char b[2] = { (char)cc, 0 }; parts[np++] = pc_strdup(b); } }
                        else { for (int cc = sc; cc >= ec && np < 200; cc -= (int)step) { char b[2] = { (char)cc, 0 }; parts[np++] = pc_strdup(b); } }
                        goto brace_parts_done;
                    }
                    long start = atol(content), end = atol(dots + 2);
                    int pad = (content[0] == '0' && content[1]) || ((dots + 2)[0] == '0' && (dots + 2)[1]);
                    int width = 0; if (pad) { size_t l1 = strlen(content), l2 = strlen(dots + 2); width = (int)(l1 > l2 ? l1 : l2); }
                    if (start <= end) { for (long v = start; v <= end && np < 200; v += step) { char b[32]; if (pad) snprintf(b, sizeof(b), "%0*ld", width, v); else snprintf(b, sizeof(b), "%ld", v); parts[np++] = pc_strdup(b); } }
                    else { for (long v = start; v >= end && np < 200; v -= step) { char b[32]; if (pad) snprintf(b, sizeof(b), "%0*ld", width, v); else snprintf(b, sizeof(b), "%ld", v); parts[np++] = pc_strdup(b); } }
                }
            }
            brace_parts_done:;
            for (int k = 0; k < np; k++) {
                PcBuf cand; memset(&cand, 0, sizeof(cand)); pc_buf_init(&cand);
                pc_buf_append(&cand, raw, (size_t)i); pc_buf_append(&cand, parts[k], strlen(parts[k])); pc_buf_append(&cand, raw + close + 1, (size_t)(n - close - 1));
                brace_expand_raw(cand.s ? cand.s : "", out, depth + 1); pc_buf_free(&cand);
            }
            if (hasrange && !hascomma) for (int k = 0; k < np; k++) free(parts[k]);
            pc_buf_free(&mid); return;
        }
    }
    svadd(out, raw);
}
int expand_words(Word *w, int nw, char ***outv)
{
    SV raw; memset(&raw, 0, sizeof(raw));
    free(sp_failglob_pat); sp_failglob_pat = NULL; sp_failglob_pending = 0;
    int brace_on = (sh.opt_extra & (1u << 1)) != 0;
    for (int i = 0; i < nw; i++) {
        if (w[i].is_arr) {
            PcBuf eb; memset(&eb, 0, sizeof(eb)); pc_buf_init(&eb); pc_buf_append(&eb, "\x01SPARR\x01", 7);
            const char *op = strchr(w[i].raw, '('); if (op) pc_buf_append(&eb, w[i].raw, (size_t)(op - w[i].raw));
            for (int j = 0; j < w[i].narr; j++) { pc_buf_appendc(&eb, '\x1f'); pc_buf_append(&eb, w[i].arr[j].raw, strlen(w[i].arr[j].raw)); }
            svadd(&raw, eb.s ? eb.s : ""); pc_buf_free(&eb); continue;
        }
        SV bre; memset(&bre, 0, sizeof(bre)); if (brace_on) brace_expand_raw(w[i].raw, &bre, 0); else svadd(&bre, w[i].raw); for (int k = 0; k < bre.n; k++) expand_add(bre.v[k], &raw, 0); svfree(&bre);
    }
    SV fin; memset(&fin, 0, sizeof(fin));
    for (int i = 0; i < raw.n; i++) { if (raw.v[i][0] == '\x01' && !strncmp(raw.v[i], "\x01SPARR\x01", 7)) svadd(&fin, raw.v[i]); else glob_add(&fin, raw.v[i]); }
    svfree(&raw);
    if (sp_failglob_pending) { sp_err(0, "no match: %s", sp_failglob_pat ? sp_failglob_pat : ""); sp_failglob_pending = 0; sh.exit_req = 1; sh.exit_code = 1; svfree(&fin); *outv = NULL; return -1; }
    if (fin.n == fin.cap) { fin.cap = fin.cap ? fin.cap + 1 : 1; fin.v = realloc(fin.v, sizeof(char *) * (size_t)fin.cap); }
    fin.v[fin.n] = NULL;
    *outv = fin.v; return fin.n;
}
static char *expand_one_mode(const char *raw, int keep_pattern)
{
    SV s; memset(&s, 0, sizeof(s)); int saved_ns = sp_no_split; sp_no_split = 1; expand_add(raw, &s, 0); sp_no_split = saved_ns;
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    for (int i = 0; i < s.n; i++) {
        if (keep_pattern) { pc_buf_append(&b, s.v[i], strlen(s.v[i])); continue; }
        const char *q = s.v[i];
        while (*q) { if (*q == '\\' && q[1] && (q[1] == '\\' || q[1] == '*' || q[1] == '?' || q[1] == '[')) q++; pc_buf_appendc(&b, *q++); }
    }
    size_t n = b.len; char *r = pc_buf_take(&b, &n); svfree(&s); return r ? r : dupstr("");
}
char *expand_one(const char *raw) { return expand_one_mode(raw, 0); }
static char *expand_heredoc(const char *raw) { SV s; memset(&s, 0, sizeof(s)); expand_add(raw, &s, 1); PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); for (int i = 0; i < s.n; i++) pc_buf_append(&b, s.v[i], strlen(s.v[i])); size_t n = b.len; char *r = pc_buf_take(&b, &n); svfree(&s); return r ? r : dupstr(""); }

static void sp_prepare_redirs(Redir *r)
{
    for (; r; r = r->next) {
        free(r->ready); r->ready = NULL; free(r->here_ready); r->here_ready = NULL;
        if (r->kind == 10 || r->kind == 11) r->here_ready = r->here_expand ? expand_heredoc(r->here ? r->here : "") : dupstr(r->here ? r->here : "");
        else if (r->target) r->ready = expand_one(r->target->raw);
    }
}
static void sp_clear_redirs(Redir *r)
{
    for (; r; r = r->next) { free(r->ready); r->ready = NULL; free(r->here_ready); r->here_ready = NULL; }
}
static int sp_temp_path(const char *tag, unsigned long seq, char *out, size_t cap)
{
    const char *explicit_tmp = getenv("TMPDIR"); int strict = explicit_tmp && *explicit_tmp;
    const char *td = strict ? explicit_tmp : getenv("TEMP"); if (!td || !*td) td = getenv("TMP");
    if (td && *td) {
        snprintf(out, cap, "%s/shellpretty-%s-%ld-%lu.tmp", td, tag, (long)getpid(), seq);
        for (char *q = out; *q; q++) if (*q == '\\') *q = '/';
        int fd = open(out, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd >= 0) { close(fd); unlink(out); return 0; }
    }
    if (strict) { out[0] = 0; return -1; }
    snprintf(out, cap, "shellpretty-%s-%ld-%lu.tmp", tag, (long)getpid(), seq);
    return 0;
}
static char *command_subst(const char *code)
{
#ifdef __ANDOC_WINDOWS__
    static unsigned long cseq = 0;
    char cpath[1400]; if (sp_temp_path("subst", ++cseq, cpath, sizeof(cpath)) != 0) return dupstr("");
    fflush(stdout); int saved = dup(1); int fd = open(cpath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) { if (saved >= 0) close(saved); return dupstr(""); }
    dup2(fd, 1); if (fd > 1) close(fd);
    int saved_ns = sp_no_split; sp_no_split = 0;
    int saved_subdepth = sp_subshell_depth; sp_subshell_depth++;
    int saved_err_ran = sp_err_trap_ran;
    int saved_opt_e = sh.opt_e; if (!(sp_shopt_opts & (1ULL << 48))) sh.opt_e = 0;
    NativeSnap ns = sp_ns_begin();
    Cmd *root = NULL; char err[400]; int rc = 0;
    if (parse_script(code, &root, err, sizeof(err)) != 0) { fprintf(stderr, "shellpretty: %s\n", err); rc = 2; }
    else { rc = eval_cmd(root); if (sh.exit_req) rc = sh.exit_code; rc = finish_exit_trap(rc); }
    fflush(stdout); if (saved >= 0) { dup2(saved, 1); close(saved); }
    int subst_rc = sp_ns_end(&ns, rc); sp_subshell_depth = saved_subdepth; sp_err_trap_ran = saved_err_ran; sh.opt_e = saved_opt_e;
    sp_last_subst_status = subst_rc & 255;
    sp_no_split = saved_ns;
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); fd = open(cpath, O_RDONLY);
    if (fd >= 0) { char rb[4096]; ssize_t n; while ((n = read(fd, rb, sizeof(rb))) > 0) pc_buf_append(&b, rb, (size_t)n); close(fd); }
    unlink(cpath);
    if (b.len) { while (b.len && (b.s[b.len - 1] == '\n' || b.s[b.len - 1] == '\r')) b.len--; b.s[b.len] = 0; }
    size_t l = b.len; char *r = pc_buf_take(&b, &l); return r ? r : dupstr("");
#else
    int pp[2]; if (pipe(pp) != 0) return dupstr("");
    fflush(stdout); pid_t pid = fork();
    if (pid == 0) { sp_enter_child(); sp_subshell_depth++; close(pp[0]); dup2(pp[1], 1); close(pp[1]); sp_no_split = 0; if (!(sp_shopt_opts & (1ULL << 48))) sh.opt_e = 0; Shell saved = sh; saved.exit_req = 0; saved.exit_code = 0; saved.ret_flag = 0; Cmd *root = NULL; char err[400]; if (parse_script(code, &root, err, sizeof(err)) != 0) { fprintf(stderr, "shellpretty: %s\n", err); _exit(2); } int rc = eval_cmd(root); if (saved.exit_req) rc = saved.exit_code; rc = finish_exit_trap(rc); child_exit(rc); }
    sp_add_kid(pid); close(pp[1]); PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); char buf[4096]; ssize_t n;
    while ((n = read(pp[0], buf, sizeof(buf))) > 0) pc_buf_append(&b, buf, (size_t)n);
    close(pp[0]); int st = 0; waitpid(pid, &st, 0); sp_del_kid(pid);
    sp_last_subst_status = WIFEXITED(st) ? WEXITSTATUS(st) : (WIFSIGNALED(st) ? 128 + WTERMSIG(st) : 1);
    if (b.len) { while (b.len && (b.s[b.len - 1] == '\n' || b.s[b.len - 1] == '\r')) b.len--; b.s[b.len] = 0; }
    size_t l = b.len; char *r = pc_buf_take(&b, &l); return r ? r : dupstr("");
#endif
}

static char *sp_psub_files[128]; static int sp_psub_count = 0, sp_psub_atexit = 0; static pid_t sp_psub_owner = 0;
static void sp_psub_cleanup(void) { if (sp_psub_owner && getpid() != sp_psub_owner) return; for (int i = 0; i < sp_psub_count; i++) { if (sp_psub_files[i]) { unlink(sp_psub_files[i]); free(sp_psub_files[i]); sp_psub_files[i] = NULL; } } sp_psub_count = 0; }
static char *process_subst(const char *code)
{
    static unsigned long pseq = 0;
    char ppath[1400]; if (sp_temp_path("psub", ++pseq, ppath, sizeof(ppath)) != 0) return dupstr("");
#ifndef __ANDOC_WINDOWS__
    if (ppath[0] != '/') { char absps[1500]; snprintf(absps, sizeof(absps), "/tmp/%s", ppath); strncpy(ppath, absps, sizeof(ppath) - 1); ppath[sizeof(ppath) - 1] = 0; }
#endif
    fflush(stdout);
#ifdef __ANDOC_WINDOWS__
    int saved = dup(1); int fd = open(ppath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) { if (saved >= 0) close(saved); return dupstr(""); }
    dup2(fd, 1); if (fd > 1) close(fd);
    int saved_ns = sp_no_split; sp_no_split = 0;
    int saved_subdepth = sp_subshell_depth; sp_subshell_depth++;
    int saved_err_ran = sp_err_trap_ran;
    NativeSnap ns = sp_ns_begin();
    Cmd *root = NULL; char err[400]; int rc = 0;
    if (parse_script(code, &root, err, sizeof(err)) != 0) { fprintf(stderr, "shellpretty: %s\n", err); rc = 2; }
    else { rc = eval_cmd(root); if (sh.exit_req) rc = sh.exit_code; rc = finish_exit_trap(rc); }
    fflush(stdout); if (saved >= 0) { dup2(saved, 1); close(saved); }
    int prc = sp_ns_end(&ns, rc); (void)prc; sp_subshell_depth = saved_subdepth; sp_err_trap_ran = saved_err_ran;
    sp_no_split = saved_ns;
#else
    fflush(stdout); pid_t pid = fork();
    if (pid == 0) {
        sp_enter_child(); sp_subshell_depth++; int fd = open(ppath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd < 0) _exit(1); dup2(fd, 1); if (fd > 1) close(fd);
        sp_no_split = 0; Shell saved = sh; saved.exit_req = 0; saved.exit_code = 0; saved.ret_flag = 0;
        Cmd *root = NULL; char err[400];
        if (parse_script(code, &root, err, sizeof(err)) != 0) { fprintf(stderr, "shellpretty: %s\n", err); _exit(2); }
        int rc = eval_cmd(root); if (saved.exit_req) rc = saved.exit_code; rc = finish_exit_trap(rc); child_exit(rc);
    }
    if (pid < 0) return dupstr("");
    sp_add_kid(pid); int st = 0; waitpid(pid, &st, 0); sp_del_kid(pid);
#endif
    if (sp_psub_count < 128) { sp_psub_files[sp_psub_count++] = dupstr(ppath); if (!sp_psub_atexit) { sp_psub_owner = getpid(); atexit(sp_psub_cleanup); sp_psub_atexit = 1; } }
    return dupstr(ppath);
}
typedef struct PSubOut { char *code, *path; int depth, state; struct PSubOut *next; } PSubOut;
static PSubOut *sp_psub_outs = NULL;
static int sp_psubout_atexit = 0; static pid_t sp_psubout_owner = 0;
static void sp_psub_out_cleanup(void) { if (sp_psubout_owner && getpid() != sp_psubout_owner) return; for (PSubOut *n = sp_psub_outs; n; n = n->next) if (n->path) unlink(n->path); }
static char *process_out_prepare(const char *code)
{
    static unsigned long oseq = 0;
    char ppath[1400]; if (sp_temp_path("psubout", ++oseq, ppath, sizeof(ppath)) != 0) return dupstr("");
#ifndef __ANDOC_WINDOWS__
    if (ppath[0] != '/') { char absps[1500]; snprintf(absps, sizeof(absps), "/tmp/%s", ppath); strncpy(ppath, absps, sizeof(ppath) - 1); ppath[sizeof(ppath) - 1] = 0; }
#endif
    int fd = open(ppath, O_WRONLY | O_CREAT | O_TRUNC, 0666); if (fd >= 0) close(fd);
    PSubOut *n = (PSubOut *)calloc(1, sizeof(PSubOut)); n->code = dupstr(code); n->path = dupstr(ppath); n->depth = sp_eval_depth; n->state = 0;
    if (!sp_psub_outs) sp_psub_outs = n; else { PSubOut *t = sp_psub_outs; while (t->next) t = t->next; t->next = n; }
    if (!sp_psubout_atexit) { sp_psubout_owner = getpid(); atexit(sp_psub_out_cleanup); sp_psubout_atexit = 1; }
    return dupstr(ppath);
}
static void sp_run_psub_consumer(const char *path, const char *code)
{
    fflush(stdout); fflush(stderr);
#ifdef __ANDOC_WINDOWS__
    int save0 = dup(0); int fd = open(path, O_RDONLY);
    if (save0 < 0 || fd < 0) { if (fd >= 0) close(fd); if (save0 >= 0) close(save0); return; }
    dup2(fd, 0); if (fd > 0) close(fd);
    int saved_ns = sp_no_split; sp_no_split = 0;
    int saved_subdepth = sp_subshell_depth; sp_subshell_depth++;
    int saved_err_ran = sp_err_trap_ran;
    NativeSnap ns = sp_ns_begin();
    Cmd *root = NULL; char err[400]; int rc = 0;
    if (parse_script(code, &root, err, sizeof(err)) != 0) { rc = 2; }
    else { rc = eval_cmd(root); if (sh.exit_req) rc = sh.exit_code; }
    fflush(stdout); dup2(save0, 0); close(save0); sp_no_split = saved_ns;
    sp_ns_end(&ns, rc); sp_subshell_depth = saved_subdepth; sp_err_trap_ran = saved_err_ran;
#else
    pid_t pid = fork();
    if (pid == 0) {
        sp_enter_child(); sp_subshell_depth++; int fd = open(path, O_RDONLY); if (fd < 0) _exit(1); dup2(fd, 0); if (fd > 0) close(fd);
        sp_no_split = 0; Shell saved = sh; saved.exit_req = 0; saved.exit_code = 0; saved.ret_flag = 0;
        Cmd *root = NULL; char err[400];
        if (parse_script(code, &root, err, sizeof(err)) != 0) _exit(2);
        int rc = eval_cmd(root); if (saved.exit_req) rc = saved.exit_code; rc = finish_exit_trap(rc); child_exit(rc);
    }
    if (pid > 0) { sp_add_kid(pid); int st = 0; waitpid(pid, &st, 0); sp_del_kid(pid); }
#endif
}
static void sp_flush_output_psubs(int depth)
{
    for (;;) {
        PSubOut *h = sp_psub_outs; while (h && !(h->state == 0 && h->depth == depth)) h = h->next;
        if (!h) break;
        h->state = 1; sp_run_psub_consumer(h->path, h->code); unlink(h->path); h->state = 2;
    }
}
/* ---------------------------- redirections ---------------------------- */
static int which_file(const char *name, char *out, size_t cap);
static int run_script_child(const char *path, char **args, int nargs);
static int is_applet(const char *n);
static char *prettybox_path(void);
static int null_write_fd(void)
{
#ifdef __ANDOC_WINDOWS__
    /* The cage cannot open /dev/null (or other files outside its folder).  Use
     * an unlinked temporary file in TMPDIR as an unlimited discard sink; a
     * fixed pipe would block programs that write more than the pipe buffer. */
    if (g_null_wr < 0) {
        static unsigned long sinkseq = 0;
        char spath[1400];
        if (sp_temp_path("sink", ++sinkseq, spath, sizeof(spath)) == 0) {
            int fd = open(spath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (fd >= 0) { unlink(spath); g_null_wr = fd; }
        }
        if (g_null_wr < 0) { int p[2]; if (pipe(p) != 0) return -1; g_null_wr = p[1]; }
    }
    return dup(g_null_wr);
#else
    return open("/dev/null", O_WRONLY);
#endif
}
static int make_mem_input(const char *data, size_t len)
{
    static unsigned long hseq = 0;
    char path[1400];
    if (sp_temp_path("here", ++hseq, path, sizeof(path)) != 0) return -1;
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return -1;
    size_t off = 0;
    while (off < len) { ssize_t w = write(fd, data + off, len - off); if (w <= 0) break; off += (size_t)w; }
    if (off != len || lseek(fd, 0, SEEK_SET) < 0) { close(fd); unlink(path); return -1; }
    unlink(path);
    return fd;
}
static int sp_open_out(const char *path, int append, int force)
{
    if (append) {
#ifdef __ANDOC_WINDOWS__
        int afd = open(path, O_WRONLY | O_CREAT, 0666); if (afd >= 0) lseek(afd, 0, SEEK_END); return afd;
#else
        return open(path, O_WRONLY | O_CREAT | O_APPEND, 0666);
#endif
    }
    if (sh.opt_C && !force) {
        struct stat st; if (stat(path, &st) == 0) { if (S_ISREG(st.st_mode)) { errno = EEXIST; return -1; } return open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666); }
        return open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    }
    return open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
}
static int apply_redirs(Redir *r)
{
    for (; r; r = r->next) {
        int fd = -1;
        if (r->kind == 17 && r->fdvar) { const char *vs = var_get(r->fdvar); if (!vs || !*vs) return -1; int vfd = atoi(vs); if (vfd < 0 || close(vfd) != 0) return -1; continue; }
        int autofd = -1;
        if (r->fdvar) { for (int cand = 10; cand < 1024; cand++) { if (fcntl(cand, F_GETFD) == -1) { autofd = cand; break; } } if (autofd < 0) return -1; }
        if (r->kind == 6) { if (dup2(1, 2) < 0) return -1; continue; }
        if (r->kind == 7) { if (dup2(2, 1) < 0) return -1; continue; }
        if (r->kind == 8) {
            char *t = r->target ? expand_one(r->target->raw) : NULL;
            if (r->ready) { free(t); t = dupstr(r->ready); }
            int both = !t || !strcmp(t, "/dev/null");
            if (both) fd = null_write_fd(); else fd = sp_open_out(t, 0, 0); free(t);
            if (fd < 0) return -1; dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); continue;
        }
        if (r->kind == 10 || r->kind == 11) {
            char *body;
            if (r->here_ready) body = dupstr(r->here_ready); else body = r->here_expand ? expand_heredoc(r->here ? r->here : "") : dupstr(r->here ? r->here : "");
            int hfd = make_mem_input(body, strlen(body));
            free(body); if (hfd < 0) return -1;
            dup2(hfd, 0); if (hfd > 0) close(hfd); continue;
        }
        char *t = r->target ? expand_one(r->target->raw) : NULL;
        if (r->ready) { free(t); t = dupstr(r->ready); }
        if (!t) return -1;
        if (r->kind == 15 || r->kind == 16) {
            if (!strcmp(t, "-")) { free(t); close(r->fd); continue; }
            int dfd = atoi(t); int valid = *t != 0; for (const char *dq = t; *dq; dq++) if (!isdigit((unsigned char)*dq)) { valid = 0; break; }
            free(t); int destfd = r->fdvar ? autofd : r->fd; if (!valid || dup2(dfd, destfd) < 0) return -1; if (r->fdvar) { char nb[32]; snprintf(nb, sizeof(nb), "%d", autofd); var_set(r->fdvar, nb, 0); } continue;
        }
        int isnull = !strcmp(t, "/dev/null");
        if (r->kind == 1 || r->kind == 14) { if (isnull) { int p[2]; if (pipe(p) != 0) { free(t); return -1; } close(p[1]); fd = p[0]; } else fd = open(t, O_RDONLY); }
        else if (r->kind == 2 || r->kind == 4 || r->kind == 12 || r->kind == 18) { if (isnull) fd = null_write_fd(); else fd = sp_open_out(t, 0, r->kind == 18); }
        else if (r->kind == 3 || r->kind == 5 || r->kind == 13) {
            if (isnull) fd = null_write_fd();
            else {
#ifdef __ANDOC_WINDOWS__
                fd = open(t, O_WRONLY | O_CREAT, 0666);
                if (fd >= 0) lseek(fd, 0, SEEK_END);
#else
                fd = open(t, O_WRONLY | O_CREAT | O_APPEND, 0666);
#endif
            }
        }
        else if (r->kind == 9) {
            PcBuf hb; memset(&hb, 0, sizeof(hb)); pc_buf_init(&hb); pc_buf_append(&hb, t, strlen(t)); pc_buf_appendc(&hb, '\n');
            int hfd = make_mem_input(hb.s ? hb.s : "", hb.len); pc_buf_free(&hb); free(t); if (hfd < 0) return -1;
            int hdest = r->fd >= 0 ? r->fd : 0; if (dup2(hfd, hdest) < 0) { close(hfd); return -1; } if (hfd != hdest) close(hfd); continue;
        }
        free(t);
        if (fd < 0) return -1;
        int destfd = r->fdvar ? autofd : r->fd;
        if (dup2(fd, destfd) < 0) { if (fd > 2 && fd != destfd) close(fd); return -1; }
        if (fd > 2 && fd != destfd) close(fd);
        if (r->fdvar) { char nb[32]; snprintf(nb, sizeof(nb), "%d", autofd); var_set(r->fdvar, nb, 0); }
    }
    return 0;
}

static const char *sp_disabled_builtins[128]; static int sp_disabled_builtin_count = 0;
static int sp_builtin_known(const char *n)
{
    static const char *b[] = { ":", "true", "false", "echo", "printf", "cd", "pwd", "test", "[", "read", "export", "unset", "set", "shift", "exit", "eval", "source", ".", "command", "type", "trap", "break", "continue", "return", "local", "shopt", "umask", "wait", "let", "getopts", "alias", "unalias", "declare", "typeset", "readonly", "pushd", "popd", "dirs", "hash", "jobs", "builtin", "help", "enable", "caller", "ulimit", "times", "exec", "kill", NULL };
    for (int i = 0; b[i]; i++) if (!strcmp(b[i], n)) return 1;
    return 0;
}
static int sp_builtin_is_disabled(const char *n) { for (int i = 0; i < sp_disabled_builtin_count; i++) if (!strcmp(sp_disabled_builtins[i], n)) return 1; return 0; }
static void sp_builtin_disable_name(const char *n) { if (!sp_builtin_is_disabled(n) && sp_disabled_builtin_count < 128) sp_disabled_builtins[sp_disabled_builtin_count++] = dupstr(n); }
static void sp_builtin_enable_name(const char *n) { for (int i = 0; i < sp_disabled_builtin_count; i++) if (!strcmp(sp_disabled_builtins[i], n)) { for (int j = i; j + 1 < sp_disabled_builtin_count; j++) sp_disabled_builtins[j] = sp_disabled_builtins[j + 1]; sp_disabled_builtin_count--; return; } }
static int is_builtin(const char *n) { return sp_builtin_known(n) && !sp_builtin_is_disabled(n); }
static Func *sp_find_func(const char *name) { for (Func *f = sh.funcs; f; f = f->next) if (!strcmp(f->name, name)) return f; return NULL; }
static int sp_isdigit_num(const char *s) { if (!s || !*s) return 0; if (*s == '-' || *s == '+') s++; if (!*s) return 0; while (*s) if (!isdigit((unsigned char)*s++)) return 0; return 1; }
static int test_expr(char **a, int n);
static char *sp_dirs_stack[64]; static int sp_dirs_count = 0;
static char *sp_logical_abs_path(const char *base, const char *arg)
{
    PcBuf raw; memset(&raw, 0, sizeof(raw)); pc_buf_init(&raw);
    if (arg && arg[0] == '/') pc_buf_append(&raw, arg, strlen(arg));
    else {
        char cw[1200]; const char *b = base;
        if (!b || b[0] != '/') { b = getcwd(cw, sizeof(cw)) ? cw : "/"; }
        pc_buf_append(&raw, b, strlen(b)); pc_buf_appendc(&raw, '/'); if (arg) pc_buf_append(&raw, arg, strlen(arg));
    }
    pc_buf_appendc(&raw, '\0'); const char *rp = raw.s ? raw.s : "/";
    PcBuf out; memset(&out, 0, sizeof(out)); pc_buf_init(&out);
    const char *q = rp;
    while (*q) {
        while (*q == '/') q++;
        if (!*q) break;
        const char *cs = q; while (*q && *q != '/') q++; size_t cl = (size_t)(q - cs);
        if (cl == 1 && cs[0] == '.') continue;
        if (cl == 2 && cs[0] == '.' && cs[1] == '.') {
            while (out.len > 0 && out.s[out.len - 1] != '/') out.len--;
            if (out.len > 0 && out.s[out.len - 1] == '/') out.len--;
            continue;
        }
        pc_buf_appendc(&out, '/'); pc_buf_append(&out, cs, cl);
    }
    char *res;
    if (out.len == 0) res = dupstr("/");
    else { pc_buf_appendc(&out, '\0'); res = dupstr(out.s ? out.s : "/"); }
    pc_buf_free(&out); pc_buf_free(&raw); return res;
}
static int sp_pwd_logical_valid(void)
{
    const char *pv = var_get("PWD"); if (!pv || pv[0] != '/') return 0;
    struct stat a, b; if (stat(pv, &a) != 0 || stat(".", &b) != 0) return 0;
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}
static int do_cd(char **v, int n)
{
    int i = 1, lforce = -1;
    while (i < n && v[i][0] == '-' && v[i][1]) {
        if (!strcmp(v[i], "--")) { i++; break; }
        if (!strcmp(v[i], "-")) break;
        int okopt = 1;
        for (const char *oq = v[i] + 1; *oq; oq++) {
            if (*oq == 'P') lforce = 0; else if (*oq == 'L') lforce = 1; else if (*oq == 'e') { } else { okopt = 0; break; }
        }
        if (!okopt) { sp_err(0, "cd: invalid option: %s", v[i]); return 2; }
        i++;
    }
    int print_new = 0;
    const char *d = NULL;
    if (i >= n) {
        d = var_get("HOME");
        if (!d || !*d) { sp_err(0, "cd: HOME not set"); return 1; }
    } else if (!strcmp(v[i], "-")) {
        if (i + 1 < n) { sp_err(0, "cd: too many arguments"); return 2; }
        d = var_get("OLDPWD");
        if (!d || !*d) { sp_err(0, "cd: OLDPWD not set"); return 1; }
        print_new = 1;
    } else {
        if (i + 1 < n) { sp_err(0, "cd: too many arguments"); return 2; }
        d = v[i];
    }
    const char *orig_d_saved = d; char *cd_eff = NULL;
    const char *cdp = var_get("CDPATH");
    if (cdp && *cdp && d && *d && d[0] != '/' && strcmp(d, ".") && strcmp(d, "..") && strncmp(d, "./", 2) && strncmp(d, "../", 3)) {
        const char *cp = cdp;
        while (cp) {
            const char *ce = cp;
            while (*ce) {
                if (*ce == ';') break;
                if (*ce == ':' && !(ce == cp + 1 && isalpha((unsigned char)cp[0]))) break;
                ce++;
            }
            size_t cl = *ce ? (size_t)(ce - cp) : strlen(cp);
            char cand[2400];
            if (cl) snprintf(cand, sizeof(cand), "%.*s/%s", (int)cl, cp, d); else snprintf(cand, sizeof(cand), "%s", d);
            struct stat cst;
            if (stat(cand, &cst) == 0 && S_ISDIR(cst.st_mode)) { cd_eff = dupstr(cand); if (cl) print_new = 1; break; }
            if (!*ce) break; cp = ce + 1;
        }
        if (cd_eff) d = cd_eff;
    }
    char *old = var_get("PWD") ? dupstr(var_get("PWD")) : NULL;
    int logical = lforce < 0 ? ((sh.opt_extra & (1u << 20)) == 0) : lforce;
    const char *orig_d = orig_d_saved; int chrc = 1; int viavar = 0; int used_logical = 0; char *ltarget = NULL;
    struct stat dst; int dexists = d && *d && stat(d, &dst) == 0;
    if (logical && d && *d && dexists) {
        ltarget = sp_logical_abs_path((old && old[0] == '/') ? old : NULL, d);
        chrc = chdir(ltarget); if (chrc == 0) used_logical = 1;
    }
    if (chrc != 0) chrc = chdir(d);
    if (chrc != 0 && (sp_shopt_opts & (1ULL << 29)) && d && *d) {
        const char *cv = var_get(d);
        if (cv && *cv && chdir(cv) == 0) { chrc = 0; d = cv; viavar = 1; used_logical = 0; if (logical) { free(ltarget); ltarget = sp_logical_abs_path((old && old[0] == '/') ? old : NULL, cv); used_logical = 1; } }
    }
    if (chrc != 0) { sp_err(0, "cd: %s: %s", orig_d, strerror(errno)); free(old); free(ltarget); free(cd_eff); return 1; }
    char nb[1200]; int got = getcwd(nb, sizeof(nb)) != NULL;
    const char *newname = (got && used_logical && ltarget && ltarget[0] == '/') ? ltarget : (got ? nb : (ltarget ? ltarget : ""));
    if (got || (used_logical && ltarget)) { if (old) var_set("OLDPWD", old, 0); var_set("PWD", newname, 0); if (viavar) printf("%s\n", d); else if (print_new) printf("%s\n", newname); if (sp_dirs_count > 0) { free(sp_dirs_stack[0]); sp_dirs_stack[0] = dupstr(newname); } }
    free(old); free(ltarget); free(cd_eff); return 0;
}
static int test_is_unary2(const char *op)
{
    return !strcmp(op, "-n") || !strcmp(op, "-z") || !strcmp(op, "-f") || !strcmp(op, "-d") || !strcmp(op, "-e") || !strcmp(op, "-s") || !strcmp(op, "-L") || !strcmp(op, "-h") || !strcmp(op, "-r") || !strcmp(op, "-w") || !strcmp(op, "-x") || !strcmp(op, "-a") || !strcmp(op, "-v") || !strcmp(op, "-R") || !strcmp(op, "-o") || !strcmp(op, "-t") || !strcmp(op, "-p") || !strcmp(op, "-S") || !strcmp(op, "-b") || !strcmp(op, "-c") || !strcmp(op, "-g") || !strcmp(op, "-u") || !strcmp(op, "-k") || !strcmp(op, "-O") || !strcmp(op, "-G");
}
static int test_is_binary(const char *op)
{
    return !strcmp(op, "=") || !strcmp(op, "==") || !strcmp(op, "!=") || !strcmp(op, "<") || !strcmp(op, ">") || !strcmp(op, "-eq") || !strcmp(op, "-ne") || !strcmp(op, "-lt") || !strcmp(op, "-le") || !strcmp(op, "-gt") || !strcmp(op, "-ge") || !strcmp(op, "-nt") || !strcmp(op, "-ot") || !strcmp(op, "-ef");
}
static int test_or_expr(char **t, int *ip, int n, int *err);
static int test_unary_op(const char *op, const char *x, int *err)
{
    struct stat st;
    if (!strcmp(op, "-n")) return *x != 0;
    if (!strcmp(op, "-z")) return *x == 0;
    if (!strcmp(op, "-v")) return var_get(x) != NULL;
    if (!strcmp(op, "-R")) return sp_is_ref(x);
    if (!strcmp(op, "-o")) { for (int si = 0; sp_set_names[si]; si++) if (!strcmp(x, sp_set_names[si])) return sp_set_is_enabled(si); return 0; }
    if (!strcmp(op, "-f")) return stat(x, &st) == 0 && S_ISREG(st.st_mode);
    if (!strcmp(op, "-d")) return stat(x, &st) == 0 && S_ISDIR(st.st_mode);
    if (!strcmp(op, "-e") || !strcmp(op, "-a")) return stat(x, &st) == 0;
    if (!strcmp(op, "-s")) return stat(x, &st) == 0 && st.st_size > 0;
    if (!strcmp(op, "-L") || !strcmp(op, "-h")) return lstat(x, &st) == 0 && S_ISLNK(st.st_mode);
    if (!strcmp(op, "-r")) return access(x, R_OK) == 0;
    if (!strcmp(op, "-w")) return access(x, W_OK) == 0;
    if (!strcmp(op, "-x")) return access(x, X_OK) == 0;
    if (!strcmp(op, "-t")) return isatty(atoi(x)) == 1;
    if (!strcmp(op, "-p")) return stat(x, &st) == 0 && S_ISFIFO(st.st_mode);
    if (!strcmp(op, "-S")) return stat(x, &st) == 0 && S_ISSOCK(st.st_mode);
    if (!strcmp(op, "-b")) return stat(x, &st) == 0 && S_ISBLK(st.st_mode);
    if (!strcmp(op, "-c")) return stat(x, &st) == 0 && S_ISCHR(st.st_mode);
    if (!strcmp(op, "-g")) return stat(x, &st) == 0 && (st.st_mode & S_ISGID);
    if (!strcmp(op, "-u")) return stat(x, &st) == 0 && (st.st_mode & S_ISUID);
    if (!strcmp(op, "-k")) return stat(x, &st) == 0 && (st.st_mode & S_ISVTX);
    if (!strcmp(op, "-O")) return stat(x, &st) == 0 && st.st_uid == geteuid();
    if (!strcmp(op, "-G")) return stat(x, &st) == 0 && st.st_gid == getegid();
    *err = 1; return 0;
}
#ifdef __ANDOC_WINDOWS__
typedef struct { unsigned int lo, hi; } SpWinFileTime;
typedef struct { unsigned int attrs; SpWinFileTime ctime, atime, wtime; unsigned int vol, sizehi, sizelo, nlinks, idxhi, idxlo; } SpWinFileAttr;
extern __declspec(dllimport) int __stdcall GetFileAttributesExA(const char *, int, void *);
#endif
static long long sp_test_mtime_ticks(const char *path, int *ok)
{
#ifdef __ANDOC_WINDOWS__
    SpWinFileAttr fa; memset(&fa, 0, sizeof(fa));
    if (!GetFileAttributesExA(path, 0, &fa)) { *ok = 0; return 0; }
    *ok = 1; return (long long)(((unsigned long long)fa.wtime.hi << 32) | (unsigned long long)fa.wtime.lo);
#elif defined(__APPLE__)
    struct stat st; if (stat(path, &st) != 0) { *ok = 0; return 0; }
    *ok = 1; return (long long)st.st_mtimespec.tv_sec * 1000000000LL + st.st_mtimespec.tv_nsec;
#else
    struct stat st; if (stat(path, &st) != 0) { *ok = 0; return 0; }
    *ok = 1; return (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
#endif
}
static int test_binary_op(const char *a, const char *op, const char *b, int *err)
{
    if (!strcmp(op, "=") || !strcmp(op, "==")) return !strcmp(a, b);
    if (!strcmp(op, "!=")) return strcmp(a, b) != 0;
    if (!strcmp(op, "<")) return strcmp(a, b) < 0;
    if (!strcmp(op, ">")) return strcmp(a, b) > 0;
    if (!strcmp(op, "-nt") || !strcmp(op, "-ot") || !strcmp(op, "-ef")) {
        if (!strcmp(op, "-ef")) {
            struct stat sa, sb; int ha = stat(a, &sa) == 0, hb = stat(b, &sb) == 0;
            return ha && hb && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
        }
        int ha = 0, hb = 0; long long ta = sp_test_mtime_ticks(a, &ha), tb = sp_test_mtime_ticks(b, &hb);
        if (!strcmp(op, "-nt")) return ha && (!hb || ta > tb);
        return hb && (!ha || ta < tb);
    }
    if (!strcmp(op, "-eq") || !strcmp(op, "-ne") || !strcmp(op, "-lt") || !strcmp(op, "-le") || !strcmp(op, "-gt") || !strcmp(op, "-ge")) {
        if (!sp_isdigit_num(a) || !sp_isdigit_num(b)) { sp_err(sp_line, "%s: integer expression expected", op); *err = 1; return 0; }
        long long x = atoll(a), y = atoll(b);
        if (!strcmp(op, "-eq")) return x == y;
        if (!strcmp(op, "-ne")) return x != y;
        if (!strcmp(op, "-lt")) return x < y;
        if (!strcmp(op, "-le")) return x <= y;
        if (!strcmp(op, "-gt")) return x > y;
        return x >= y;
    }
    *err = 1; return 0;
}
static int test_atom(char **t, int *ip, int n, int *err)
{
    int i = *ip;
    if (i >= n) { *err = 1; return 0; }
    if (!strcmp(t[i], "(")) {
        (*ip)++; int v = test_or_expr(t, ip, n, err);
        if (*err) return 0;
        if (*ip >= n || strcmp(t[*ip], ")")) { sp_err(sp_line, "test: missing ')'"); *err = 1; return 0; }
        (*ip)++; return v;
    }
    if (i + 2 < n && test_is_binary(t[i + 1])) {
        int v = test_binary_op(t[i], t[i + 1], t[i + 2], err);
        *ip += 3; return v;
    }
    if (i + 1 < n && test_is_unary2(t[i])) {
        int v = test_unary_op(t[i], t[i + 1], err);
        *ip += 2; return v;
    }
    *ip += 1;
    return t[i][0] != '\0';
}
static int test_not_expr(char **t, int *ip, int n, int *err)
{
    if (*ip < n && !strcmp(t[*ip], "!")) { (*ip)++; return !test_not_expr(t, ip, n, err); }
    return test_atom(t, ip, n, err);
}
static int test_and_expr(char **t, int *ip, int n, int *err)
{
    int v = test_not_expr(t, ip, n, err);
    while (!*err && *ip < n && !strcmp(t[*ip], "-a")) { (*ip)++; int r = test_not_expr(t, ip, n, err); v = v && r; }
    return v;
}
static int test_or_expr(char **t, int *ip, int n, int *err)
{
    int v = test_and_expr(t, ip, n, err);
    while (!*err && *ip < n && !strcmp(t[*ip], "-o")) { (*ip)++; int r = test_and_expr(t, ip, n, err); v = v || r; }
    return v;
}
static int do_test(char **v, int n)
{
    if (n > 0 && !strcmp(v[0], "[")) {
        if (n < 2 || strcmp(v[n - 1], "]")) { sp_err(sp_line, "[: missing ']'"); return 2; }
        n -= 2; v++;
    }
    if (n <= 0) return 1;
    int ip = 0, err = 0;
    int truth = test_or_expr(v, &ip, n, &err);
    if (!err && ip != n) { sp_err(sp_line, "test: too many arguments"); err = 1; }
    if (err) return 2;
    return truth ? 0 : 1;
}

static int test2_slice(char **v, int n)
{
    if (n == 0) return 1;
    if (n >= 3) {
        const char *op = v[1];
        int nmatch = (sp_shopt_opts >> 15) & 1;
        if (!strcmp(op, "==") || !strcmp(op, "=")) return !(nmatch ? sp_glob_match_ci(v[2], v[0]) : glob_match(v[2], v[0]));
        if (!strcmp(op, "!=")) return (nmatch ? sp_glob_match_ci(v[2], v[0]) : glob_match(v[2], v[0])) ? 1 : 0;
        if (!strcmp(op, "<")) return strcmp(v[0], v[2]) < 0 ? 0 : 1;
        if (!strcmp(op, ">")) return strcmp(v[0], v[2]) > 0 ? 0 : 1;
        if (!strcmp(op, "=~")) {
            SeRegex *re = se_regex_compile(v[2], (sp_shopt_opts >> 15) & 1, NULL, 0);
            int ms = 0, ml = 0, ok = 0;
            if (re) {
                int caps[2 * SE_REGEX_MAX_GROUPS]; for (int ci = 0; ci < 2 * SE_REGEX_MAX_GROUPS; ci++) caps[ci] = -1;
                ok = se_regex_search_groups(re, v[0], (int)strlen(v[0]), &ms, &ml, caps, 2 * SE_REGEX_MAX_GROUPS);
                if (ok) sp_rematch_set(v[0], caps, se_regex_group_count(re)); else sp_rematch_clear();
                se_regex_free(re);
            } else sp_rematch_clear();
            return !ok;
        }
        if (!strcmp(op, "-eq") || !strcmp(op, "-ne") || !strcmp(op, "-lt") || !strcmp(op, "-le") || !strcmp(op, "-gt") || !strcmp(op, "-ge")) {
            int abad = 0, bbad = 0; long long av = arith(v[0], &abad), bv = arith(v[2], &bbad);
            if (abad || bbad) return 1;
            int res = 0;
            if (!strcmp(op, "-eq")) res = av == bv; else if (!strcmp(op, "-ne")) res = av != bv; else if (!strcmp(op, "-lt")) res = av < bv; else if (!strcmp(op, "-le")) res = av <= bv; else if (!strcmp(op, "-gt")) res = av > bv; else res = av >= bv;
            return res ? 0 : 1;
        }
        if (!strcmp(v[0], "-f") || !strcmp(v[0], "-d") || !strcmp(v[0], "-e") || !strcmp(v[0], "-s") || !strcmp(v[0], "-r") || !strcmp(v[0], "-w") || !strcmp(v[0], "-x") || !strcmp(v[0], "-z") || !strcmp(v[0], "-n")) return do_test(v, 2);
    }
    if (n == 2) return do_test(v, 2);
    return do_test(v, n);
}


static int test2_or(char **v, int *ip, int n);
static int test2_atom(char **v, int *ip, int n)
{
    int start = *ip;
    while (*ip < n && strcmp(v[*ip], "&&") && strcmp(v[*ip], "||") && strcmp(v[*ip], ")")) (*ip)++;
    return test2_slice(v + start, *ip - start) == 0;
}
static int test2_not(char **v, int *ip, int n)
{
    if (*ip < n && !strcmp(v[*ip], "!")) { (*ip)++; return !test2_not(v, ip, n); }
    if (*ip < n && !strcmp(v[*ip], "(")) { (*ip)++; int r = test2_or(v, ip, n); if (*ip < n && !strcmp(v[*ip], ")")) (*ip)++; return r; }
    return test2_atom(v, ip, n);
}
static int test2_and(char **v, int *ip, int n)
{
    int l = test2_not(v, ip, n);
    while (*ip < n && !strcmp(v[*ip], "&&")) { (*ip)++; int r = test2_not(v, ip, n); l = l && r; }
    return l;
}
static int test2_or(char **v, int *ip, int n)
{
    int l = test2_and(v, ip, n);
    while (*ip < n && !strcmp(v[*ip], "||")) { (*ip)++; int r = test2_and(v, ip, n); l = l || r; }
    return l;
}
static int test2_expr(char **v, int n) { int ip = 0; return test2_or(v, &ip, n) ? 0 : 1; }

static int sp_source_depth = 0;
static void sp_umask_symbolic(int allowed, char *out, size_t cap)
{
    static const char classes[3] = { 'u', 'g', 'o' }; static const int shifts[3] = { 6, 3, 0 }; size_t o = 0;
    for (int i = 0; i < 3 && o + 6 < cap; i++) {
        if (i) out[o++] = ',';
        out[o++] = classes[i]; out[o++] = '=';
        int b = (allowed >> shifts[i]) & 7;
        if (b & 4) out[o++] = 'r'; if (b & 2) out[o++] = 'w'; if (b & 1) out[o++] = 'x';
    }
    out[o] = 0;
}
static int sp_do_umask(Cmd *node, char **v, int n)
{
    int pf = 0, sf = 0, i = 1;
    while (i < n && v[i][0] == '-' && v[i][1]) {
        if (!strcmp(v[i], "--")) { i++; break; }
        for (const char *q = v[i] + 1; *q; q++) {
            if (*q == 'p') pf = 1; else if (*q == 'S') sf = 1;
            else { sp_err(node->line, "umask: -%c: invalid option", *q); return 2; }
        }
        i++;
    }
    if (i >= n) {
        mode_t m = umask(0); umask(m); int allowed = (int)((~m) & 0777);
        if (sf) { char buf[64]; sp_umask_symbolic(allowed, buf, sizeof(buf)); if (pf) printf("umask -S %s\n", buf); else printf("%s\n", buf); }
        else if (pf) printf("umask %04o\n", (unsigned)(m & 0777));
        else printf("%04o\n", (unsigned)(m & 0777));
        return 0;
    }
    const char *arg = v[i]; int octal = *arg != 0; for (const char *q = arg; *q; q++) if (*q < '0' || *q > '7') { octal = 0; break; }
    if (octal) {
        unsigned long val = strtoul(arg, NULL, 8); if (val > 0777) { sp_err(node->line, "umask: %s: octal number out of range", arg); return 1; }
        umask((mode_t)val); int allowed = (int)((~val) & 0777);
        if (sf) { char buf[64]; sp_umask_symbolic(allowed, buf, sizeof(buf)); printf("%s\n", buf); }
        return 0;
    }
    mode_t cur = umask(0); umask(cur); int orig_allowed = (int)((~cur) & 0777); int allowed = orig_allowed;
    char *dup = dupstr(arg); char *save = NULL; char *tok = strtok_r(dup, ",", &save); int bad = 0, anytok = 0;
    while (tok && !bad) {
        anytok = 1; char *q = tok; int who = 0;
        while (*q && strchr("ugoa", *q)) { if (*q == 'u') who |= 0700; else if (*q == 'g') who |= 0070; else if (*q == 'o') who |= 0007; else who |= 0777; q++; }
        if (!who) who = 0777;
        char op = *q++; if (op != '+' && op != '-' && op != '=') { bad = 1; break; }
        int perms = 0, copies = 0;
        for (; *q; q++) { if (*q == 'r') perms |= 0444; else if (*q == 'w') perms |= 0222; else if (*q == 'x' || *q == 'X') perms |= 0111; else if (*q == 'u' || *q == 'g' || *q == 'o') { copies |= (*q == 'u' ? 1 : *q == 'g' ? 2 : 4); } else if (*q == 's' || *q == 't') { /* special bits not represented in umask rwx mask */ } else { bad = 1; break; } }
        if (bad) break;
        int add = perms & who;
        if (copies) {
            for (int sc = 0; sc < 3; sc++) if (copies & (1 << sc)) {
                int srcbits = orig_allowed & (sc == 0 ? 0700 : sc == 1 ? 0070 : 0007);
                int p3 = sc == 0 ? ((srcbits >> 6) & 7) : sc == 1 ? ((srcbits >> 3) & 7) : (srcbits & 7);
                if (who & 0700) add |= p3 << 6;
                if (who & 0070) add |= p3 << 3;
                if (who & 0007) add |= p3;
            }
        }
        int wm = who & 0777;
        if (op == '+') allowed |= add; else if (op == '-') allowed &= ~add; else allowed = (allowed & ~wm) | add;
        tok = strtok_r(NULL, ",", &save);
    }
    free(dup);
    if (bad || !anytok) { sp_err(node->line, "umask: %s: invalid symbolic mode", arg); return 1; }
    umask((mode_t)((~allowed) & 0777));
    if (sf) { char buf[64]; sp_umask_symbolic(allowed, buf, sizeof(buf)); printf("%s\n", buf); }
    return 0;
}

static int sp_is_ifs_ws(char c, const char *ifs) { return (c == ' ' || c == '\t' || c == '\n') && strchr(ifs, c) != NULL; }
static int sp_is_ifs_nonws(char c, const char *ifs) { return !sp_is_ifs_ws(c, ifs) && strchr(ifs, c) != NULL; }
static int sp_utf8_seq_len(const unsigned char *q)
{
    unsigned char c = q[0];
    if (c >= 0xC2 && c <= 0xDF) return (q[1] >= 0x80 && q[1] <= 0xBF) ? 2 : 0;
    if (c >= 0xE0 && c <= 0xEF) {
        unsigned char b = q[1], d = q[2];
        if (d < 0x80 || d > 0xBF) return 0;
        if (c == 0xE0) return (b >= 0xA0 && b <= 0xBF) ? 3 : 0;
        if (c == 0xED) return (b >= 0x80 && b <= 0x9F) ? 3 : 0;
        return (b >= 0x80 && b <= 0xBF) ? 3 : 0;
    }
    if (c >= 0xF0 && c <= 0xF4) {
        unsigned char b = q[1], d = q[2], e = q[3];
        if (d < 0x80 || d > 0xBF || e < 0x80 || e > 0xBF) return 0;
        if (c == 0xF0) return (b >= 0x90 && b <= 0xBF) ? 4 : 0;
        if (c == 0xF4) return (b >= 0x80 && b <= 0x8F) ? 4 : 0;
        return (b >= 0x80 && b <= 0xBF) ? 4 : 0;
    }
    return 0;
}
static int sp_locale_is_utf8(void)
{
    const char *loc = var_get("LC_ALL"); if (!loc || !*loc) loc = var_get("LC_CTYPE"); if (!loc || !*loc) loc = var_get("LANG");
    if (!loc) loc = getenv("LC_ALL"); if (!loc || !*loc) loc = getenv("LC_CTYPE"); if (!loc || !*loc) loc = getenv("LANG");
    if (!loc) return 0;
    for (const char *q = loc; *q; q++) {
        if ((q[0] == 'u' || q[0] == 'U') && (q[1] == 't' || q[1] == 'T') && (q[2] == 'f' || q[2] == 'F')) {
            if (q[3] == '8' || q[3] == '-' || q[3] == '_') return 1;
            if (q[3] == '-' || q[3] == '_') continue;
        }
    }
    return 0;
}
static char *sp_printf_q(const char *s)
{
    if (!*s) return dupstr("''");
    int utf8 = sp_locale_is_utf8();
    int safe = 1, ansi = 0;
    for (const unsigned char *q = (const unsigned char *)s; *q;) {
        unsigned char c = *q;
        if (c < 0x20 || c == 0x7f) { ansi = 1; q++; continue; }
        if (c >= 0x80) {
            int ul = utf8 ? sp_utf8_seq_len(q) : 0;
            if (ul > 0) { unsigned ucp = 0; if (sp_utf8_decode_one(q, &ucp) > 0 && ucp >= 0x80 && ucp <= 0x9f) ansi = 1; q += ul; continue; }
            ansi = 1; q++; continue;
        }
        if (!(isalnum(c) || strchr("_@%+=:./-", c))) safe = 0;
        q++;
    }
    if (safe && !ansi) return dupstr(s);
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    if (ansi) {
        pc_buf_append(&b, "$'", 2);
        for (const unsigned char *q = (const unsigned char *)s; *q;) {
            unsigned char c = *q;
            if (c >= 0x80) {
                int ul = utf8 ? sp_utf8_seq_len(q) : 0;
                if (ul > 0) { unsigned ucp = 0; if (sp_utf8_decode_one(q, &ucp) > 0 && ucp >= 0x80 && ucp <= 0x9f) { for (int uk = 0; uk < ul; uk++) { char esc[8]; snprintf(esc, sizeof(esc), "\\%03o", (unsigned)q[uk]); pc_buf_append(&b, esc, strlen(esc)); } } else pc_buf_append(&b, q, (size_t)ul); q += ul; continue; }
                char esc[8]; snprintf(esc, sizeof(esc), "\\%03o", (unsigned)c); pc_buf_append(&b, esc, strlen(esc)); q++; continue;
            }
            q++;
            if (c == '\n') pc_buf_append(&b, "\\n", 2);
            else if (c == '\t') pc_buf_append(&b, "\\t", 2);
            else if (c == '\r') pc_buf_append(&b, "\\r", 2);
            else if (c == '\a') pc_buf_append(&b, "\\a", 2);
            else if (c == '\b') pc_buf_append(&b, "\\b", 2);
            else if (c == '\v') pc_buf_append(&b, "\\v", 2);
            else if (c == '\f') pc_buf_append(&b, "\\f", 2);
            else if (c == 0x1b) pc_buf_append(&b, "\\E", 2);
            else if (c == '\\') pc_buf_append(&b, "\\\\", 2);
            else if (c == '\'') pc_buf_append(&b, "\\'", 2);
            else if (c < 0x20 || c == 0x7f) { char esc[8]; snprintf(esc, sizeof(esc), "\\%03o", (unsigned)c); pc_buf_append(&b, esc, strlen(esc)); }
            else pc_buf_appendc(&b, (char)c);
        }
        pc_buf_appendc(&b, '\'');
    } else {
        for (const unsigned char *q = (const unsigned char *)s; *q;) {
            unsigned char c = *q;
            if (c >= 0x80) {
                int ul = utf8 ? sp_utf8_seq_len(q) : 0;
                if (ul > 0) { pc_buf_append(&b, q, (size_t)ul); q += ul; continue; }
            }
            if (c >= 0x80 || isalnum(c) || strchr("_@%+=:./-", c)) pc_buf_appendc(&b, (char)c);
            else if ((c == '#' || c == '~') && q != (const unsigned char *)s) pc_buf_appendc(&b, (char)c);
            else { pc_buf_appendc(&b, '\\'); pc_buf_appendc(&b, (char)c); }
            q++;
        }
    }
    size_t n = b.len; char *r = pc_buf_take(&b, &n); return r ? r : dupstr("''");
}
static void sp_read_last_field(PcBuf *f, const char *p, const char *ifs, int raw)
{
    const char *end = p + strlen(p);
    while (end > p && sp_is_ifs_ws(end[-1], ifs)) {
        if (!raw) { size_t bs = 0; const char *bq = end - 1; while (bq > p && bq[-1] == '\\') { bs++; bq--; } if (bs & 1u) break; }
        end--;
    }
    int nnonws = 0; for (const char *q = p; q < end; q++) if (sp_is_ifs_nonws(*q, ifs)) nnonws++;
    if (nnonws == 1 && end > p && sp_is_ifs_nonws(end[-1], ifs)) { end--; while (end > p && sp_is_ifs_ws(end[-1], ifs)) end--; }
    for (const char *q = p; q < end; q++) { if (!raw && *q == '\\' && q + 1 < end) q++; pc_buf_appendc(f, *q); }
}
static int sp_do_read(Cmd *node, char **v, int n)
{
    int raw = 0, i = 1, delim = '\n', nchars = -1, exact_n = 0, rfd = 0;
    const char *prompt = NULL, *arrname = NULL; int timeout_given = 0; double timeout_val = 0;
    while (i < n && v[i][0] == '-' && v[i][1]) {
        if (!strcmp(v[i], "--")) { i++; break; }
        if (!strcmp(v[i], "-")) break;
        const char *tok = v[i]; const char *q = tok + 1; int tbad = 0;
        while (*q) {
            char oc = *q;
            if (oc == 'r') { raw = 1; q++; continue; }
            if (oc == 's' || oc == 'e') { q++; continue; }
            if (oc == 'p' || oc == 't' || oc == 'u' || oc == 'd' || oc == 'n' || oc == 'N' || oc == 'i' || oc == 'a') {
                const char *argval = NULL;
                if (q[1]) { argval = q + 1; q += strlen(q); }
                else {
                    if (i + 1 >= n) { sp_err(node->line, "read: -%c: option requires an argument", oc); return 2; }
                    argval = v[++i]; q++;
                }
                if (oc == 'p') { prompt = argval; }
                else if (oc == 't') {
                    char *tend = NULL; timeout_val = strtod(argval, &tend);
                    if (tend == argval || (tend && *tend) || timeout_val < 0) { sp_err(node->line, "read: %s: invalid timeout specification", argval); return 1; }
                    timeout_given = 1;
                }
                else if (oc == 'u') { rfd = atoi(argval); }
                else if (oc == 'd') { delim = argval[0] ? (unsigned char)argval[0] : '\0'; }
                else if (oc == 'n' || oc == 'N') {
                    char *nend = NULL; errno = 0; long nv = strtol(argval, &nend, 10);
                    if (nend == argval || (nend && *nend) || nv < 0) { sp_err(node->line, "read: %s: invalid number", argval); return 1; }
                    nchars = nv > 2147483647L ? 2147483647 : (int)nv; exact_n = (oc == 'N');
                }
                else if (oc == 'i') { /* noninteractive: initial readline text ignored */ }
                else if (oc == 'a') { arrname = argval; }
                continue;
            }
            sp_err(node->line, "read: unsupported option %s", tok); tbad = 1; break;
        }
        if (tbad) return 2;
        i++;
    }
    if (arrname) { const char *vn = arrname; int okn = vn && (isalpha((unsigned char)vn[0]) || vn[0] == '_'); if (okn) for (const char *vq = vn + 1; *vq; vq++) if (!isalnum((unsigned char)*vq) && *vq != '_') { okn = 0; break; } if (!okn) { sp_err(node->line, "read: `%s': not a valid identifier", vn ? vn : ""); return 1; } }
    for (int vk = i; vk < n; vk++) { const char *vn = v[vk]; int okn = vn && (isalpha((unsigned char)vn[0]) || vn[0] == '_'); if (okn) for (const char *vq = vn + 1; *vq; vq++) if (!isalnum((unsigned char)*vq) && *vq != '_') { okn = 0; break; } if (!okn) { sp_err(node->line, "read: `%s': not a valid identifier", vn ? vn : ""); return 1; } }
    int rfd_bad = (rfd < 0 || fcntl(rfd, F_GETFD) < 0); int rfd_errno = errno;
    if (nchars == 0) {
        int znv = n - i;
        if (arrname) sp_arr_clear(sp_arr_var_for_write(arrname));
        else if (znv <= 0) var_set("REPLY", "", 0);
        else for (int zk = 0; zk < znv; zk++) var_set(v[i + zk], "", 0);
        if (rfd_bad) { sp_err(node->line, "read: %d: invalid file descriptor: %s", rfd, strerror(rfd_errno)); return 1; }
        return 0;
    }
    if (rfd_bad) { sp_err(node->line, "read: %d: invalid file descriptor: %s", rfd, strerror(rfd_errno)); return 1; }
    double deadline = 0;
    if (timeout_given) {
        struct timespec ts0; memset(&ts0, 0, sizeof(ts0)); timespec_get(&ts0, TIME_UTC); double now0 = (double)ts0.tv_sec + (double)ts0.tv_nsec / 1e9;
        if (timeout_val <= 0) {
            fd_set rz; FD_ZERO(&rz); FD_SET(rfd, &rz); struct timeval tvz; tvz.tv_sec = 0; tvz.tv_usec = 0;
            int sz = select(rfd + 1, &rz, NULL, NULL, &tvz); return sz > 0 ? 0 : 1;
        }
        deadline = now0 + timeout_val;
    }
    if (prompt && isatty(rfd)) { fputs(prompt, stderr); fflush(stderr); }
    PcBuf line; memset(&line, 0, sizeof(line)); pc_buf_init(&line); char ch = 0; int gotany = 0; int more = 0; int nread = 0; int complete = 0; int timed_out = 0; int saw_delim = 0;
    do {
        more = 0; int saw_nl = 0; saw_delim = 0;
        for (;;) {
            if (nchars >= 0 && nread >= nchars) break;
            if (timeout_given) {
                struct timespec tsn; memset(&tsn, 0, sizeof(tsn)); timespec_get(&tsn, TIME_UTC); double now = (double)tsn.tv_sec + (double)tsn.tv_nsec / 1e9;
                double remain = deadline - now; if (remain <= 0) { timed_out = 1; break; }
                fd_set rf; FD_ZERO(&rf); FD_SET(rfd, &rf); struct timeval tv; tv.tv_sec = (long)remain; tv.tv_usec = (long)((remain - (double)tv.tv_sec) * 1e6);
                int sr = select(rfd + 1, &rf, NULL, NULL, &tv);
                if (sr == 0) { timed_out = 1; break; }
                if (sr < 0) { if (errno == EINTR) continue; break; }
            }
            ssize_t rr = read(rfd, &ch, 1); if (rr != 1) break; gotany = 1;
            if (!raw && exact_n && ch == '\\') {
                char ch2 = 0; ssize_t r2 = read(rfd, &ch2, 1);
                if (r2 == 1) { pc_buf_appendc(&line, ch2); nread++; continue; }
                /* trailing unescaped backslash at EOF is discarded and not counted */
                break;
            }
            if (!raw && !exact_n && nchars >= 0 && ch == '\\') {
                char ch2 = 0; ssize_t r2 = read(rfd, &ch2, 1);
                if (r2 != 1) break;
                if (ch2 == '\n') continue;
                pc_buf_appendc(&line, '\\'); pc_buf_appendc(&line, ch2); nread++; continue;
            }
            if (ch == delim && !exact_n) { if (delim == '\n') saw_nl = 1; saw_delim = 1; break; }
            pc_buf_appendc(&line, ch); nread++;
        }
        complete = saw_delim || (nchars >= 0 && nread >= nchars);
        if (!exact_n && delim == '\n' && line.len && line.s[line.len - 1] == '\r') line.len--;
        if (!raw && !exact_n && nchars < 0 && saw_nl && line.len && line.s[line.len - 1] == '\\') { line.len--; more = 1; }
    } while (more);
    if (!raw && !exact_n && !saw_delim && nchars < 0 && line.len) {
        size_t tb = 0; while (tb < line.len && line.s[line.len - 1 - tb] == '\\') tb++;
        if ((tb & 1u) != 0) line.len--;
    }
    if (!gotany) {
        if (!timed_out) {
            int nvars0 = n - i;
            if (arrname) sp_arr_clear(sp_arr_var_for_write(arrname));
            else if (nvars0 <= 0) var_set("REPLY", "", 0);
            else for (int zk = 0; zk < nvars0; zk++) var_set(v[i + zk], "", 0);
        }
        pc_buf_free(&line); return timed_out ? 142 : 1;
    }
    int read_rc = complete ? 0 : (timed_out ? 142 : 1);
    if (line.s) line.s[line.len] = 0;
    const char *lp = line.s ? line.s : "";
    int nvars = n - i;
    if (arrname) {
        Var *av = sp_arr_var_for_write(arrname); sp_arr_clear(av);
        const char *ifs = var_get("IFS"); if (!ifs) ifs = " \t\n";
        long long ai = 0; const char *rp = lp;
        if (!*ifs) { PcBuf f; memset(&f, 0, sizeof(f)); pc_buf_init(&f); for (const char *q = rp; *q; q++) { if (!raw && *q == '\\' && q[1]) q++; pc_buf_appendc(&f, *q); } char *fv = f.s ? f.s : ""; sp_arr_setval(av, ai++, fv); pc_buf_free(&f); }
        else {
            int any_nonws = 0; for (const char *qi = ifs; *qi; qi++) if (sp_is_ifs_nonws(*qi, ifs)) any_nonws = 1;
            if (any_nonws && strlen(ifs) > 1) {
                const char *p = rp;
                while (*p) {
                    while (*p && sp_is_ifs_ws(*p, ifs)) p++;
                    PcBuf f; memset(&f, 0, sizeof(f)); pc_buf_init(&f);
                    while (*p && !sp_is_ifs_ws(*p, ifs) && !sp_is_ifs_nonws(*p, ifs)) { if (!raw && *p == '\\' && p[1]) { p++; pc_buf_appendc(&f, *p++); continue; } pc_buf_appendc(&f, *p++); }
                    char *fv = f.s ? f.s : ""; sp_arr_setval(av, ai++, fv); pc_buf_free(&f);
                    if (*p && sp_is_ifs_nonws(*p, ifs)) { p++; while (*p && sp_is_ifs_ws(*p, ifs)) p++; }
                }
            } else {
                const char *p = rp;
                while (*p) {
                    while (*p && sp_is_ifs_ws(*p, ifs)) p++;
                    if (!*p) break;
                    PcBuf f; memset(&f, 0, sizeof(f)); pc_buf_init(&f);
                    while (*p && !(strchr(ifs, *p) && sp_is_ifs_ws(*p, ifs)) && !(any_nonws && sp_is_ifs_nonws(*p, ifs))) { if (!raw && *p == '\\' && p[1]) { p++; pc_buf_appendc(&f, *p++); continue; } pc_buf_appendc(&f, *p++); }
                    char *fv = f.s ? f.s : ""; sp_arr_setval(av, ai++, fv); pc_buf_free(&f);
                    if (*p && sp_is_ifs_nonws(*p, ifs)) p++;
                }
            }
        }
        pc_buf_free(&line); return read_rc;
    }
    if (exact_n) {
        PcBuf f; memset(&f, 0, sizeof(f)); pc_buf_init(&f);
        for (const char *q = lp; *q; q++) { if (!raw && *q == '\\' && q[1]) q++; pc_buf_appendc(&f, *q); }
        const char *val = f.s ? f.s : "";
        if (nvars <= 0) var_set("REPLY", val, 0);
        else { var_set(v[i], val, 0); for (int k = 1; k < nvars; k++) var_set(v[i + k], "", 0); }
        pc_buf_free(&f); pc_buf_free(&line); return read_rc;
    }
    if (nvars <= 0) {
        PcBuf f; memset(&f, 0, sizeof(f)); pc_buf_init(&f);
        for (const char *q = lp; *q; q++) { if (!raw && *q == '\\' && q[1]) q++; pc_buf_appendc(&f, *q); }
        var_set("REPLY", f.s ? f.s : "", 0); pc_buf_free(&f); pc_buf_free(&line); return read_rc;
    }
    const char *ifs = var_get("IFS"); if (!ifs) ifs = " \t\n";
    int ifs_empty = ifs[0] == '\0';
    int ifs_custom = ifs[0] && ifs[1] == '\0' && ifs[0] != ' ' && ifs[0] != '\t' && ifs[0] != '\n';
    if (ifs_empty) {
        for (int k = 0; k < nvars; k++) {
            PcBuf f; memset(&f, 0, sizeof(f)); pc_buf_init(&f);
            if (k == 0) for (const char *q = lp; *q; q++) { if (!raw && *q == '\\' && q[1]) q++; pc_buf_appendc(&f, *q); }
            var_set(v[i + k], f.s ? f.s : "", 0); pc_buf_free(&f);
        }
        pc_buf_free(&line); return read_rc;
    }
    int has_nonws = 0; for (const char *q = ifs; *q; q++) if (sp_is_ifs_nonws(*q, ifs)) has_nonws = 1;
    if (has_nonws && strlen(ifs) > 1) {
        const char *p = lp;
        for (int k = 0; k < nvars; k++) {
            PcBuf f; memset(&f, 0, sizeof(f)); pc_buf_init(&f);
            if (k < nvars - 1) {
                while (*p && sp_is_ifs_ws(*p, ifs)) p++;
                if (*p && sp_is_ifs_nonws(*p, ifs)) { var_set(v[i + k], "", 0); p++; while (*p && sp_is_ifs_ws(*p, ifs)) p++; pc_buf_free(&f); continue; }
                while (*p && !sp_is_ifs_ws(*p, ifs) && !sp_is_ifs_nonws(*p, ifs)) { if (!raw && *p == '\\' && p[1]) { p++; pc_buf_appendc(&f, *p++); continue; } pc_buf_appendc(&f, *p++); }
                var_set(v[i + k], f.s ? f.s : "", 0);
                if (*p && sp_is_ifs_ws(*p, ifs)) { while (*p && sp_is_ifs_ws(*p, ifs)) p++; if (*p && sp_is_ifs_nonws(*p, ifs)) { p++; while (*p && sp_is_ifs_ws(*p, ifs)) p++; } }
                else if (*p && sp_is_ifs_nonws(*p, ifs)) { p++; while (*p && sp_is_ifs_ws(*p, ifs)) p++; }
            } else {
                while (*p && sp_is_ifs_ws(*p, ifs)) p++;
                sp_read_last_field(&f, p, ifs, raw);
                var_set(v[i + k], f.s ? f.s : "", 0); p += strlen(p);
            }
            pc_buf_free(&f);
        }
        pc_buf_free(&line); return read_rc;
    }
    const char *p = lp;
    for (int k = 0; k < nvars; k++) {
        while (!ifs_custom && (*p == ' ' || *p == '\t')) p++;
        PcBuf f; memset(&f, 0, sizeof(f)); pc_buf_init(&f);
        if (ifs_custom) {
            char delim = ifs[0];
            if (k < nvars - 1) {
                while (*p) { if (!raw && *p == '\\') { p++; if (*p) { pc_buf_appendc(&f, *p); p++; } continue; } if (*p == delim) break; pc_buf_appendc(&f, *p); p++; }
                var_set(v[i + k], f.s ? f.s : "", 0); if (*p == delim) p++;
            } else {
                sp_read_last_field(&f, p, ifs, raw);
                var_set(v[i + k], f.s ? f.s : "", 0); p += strlen(p);
            }
            pc_buf_free(&f); continue;
        }
        if (k < nvars - 1) {
            while (*p) { if (!raw && *p == '\\') { p++; if (*p) { pc_buf_appendc(&f, *p); p++; } continue; } if (*p == ' ' || *p == '\t') break; pc_buf_appendc(&f, *p); p++; }
            var_set(v[i + k], f.s ? f.s : "", 0);
        } else {
            sp_read_last_field(&f, p, ifs, raw);
            var_set(v[i + k], f.s ? f.s : "", 0); p += strlen(p);
        }
        pc_buf_free(&f);
    }
    pc_buf_free(&line); return read_rc;
}

static int sp_getopts_pos = 1;
static int sp_getopts_last = -1;
static void sp_getopts_set(int optind) { char b[32]; snprintf(b, sizeof(b), "%d", optind); var_set("OPTIND", b, 0); sp_getopts_last = optind; }

typedef struct SpAlias { char *name, *val; struct SpAlias *next; } SpAlias;
static SpAlias *sp_aliases = NULL;
static int sp_alias_depth = 0;
static SpAlias *sp_alias_find(const char *name) { for (SpAlias *a = sp_aliases; a; a = a->next) if (!strcmp(a->name, name)) return a; return NULL; }
static void sp_alias_set(const char *name, const char *val) { SpAlias *a = sp_alias_find(name); if (a) { free(a->val); a->val = dupstr(val); return; } a = (SpAlias *)calloc(1, sizeof(SpAlias)); a->name = dupstr(name); a->val = dupstr(val); a->next = sp_aliases; sp_aliases = a; }
static int sp_alias_unset(const char *name) { SpAlias **pp = &sp_aliases; for (; *pp; pp = &(*pp)->next) if (!strcmp((*pp)->name, name)) { SpAlias *a = *pp; *pp = a->next; free(a->name); free(a->val); free(a); return 1; } return 0; }
static void sp_alias_print(const SpAlias *a) { printf("alias %s%s='", a->name[0] == '-' ? "-- " : "", a->name); for (const char *q = a->val; *q; q++) { if (*q == '\'') printf("'\\''"); else putchar((unsigned char)*q); } printf("'\n"); }
static int sp_alias_cmp(const void *x, const void *y) { return strcmp(*(const char *const *)x, *(const char *const *)y); }
static void sp_alias_list(void) {
    const char *names[512]; int n = 0; for (SpAlias *a = sp_aliases; a && n < 512; a = a->next) names[n++] = a->name;
    qsort(names, (size_t)n, sizeof(names[0]), sp_alias_cmp);
    for (int i = 0; i < n; i++) sp_alias_print(sp_alias_find(names[i]));
}
static void sp_print_decl_flags(const char *name, char *out, size_t cap)
{
    Var *va = vfind(name); int fl = 0; out[fl++] = '-';
    if (va && va->is_array) out[fl++] = 'a';
    if (sp_is_integer(name)) out[fl++] = 'i';
    if (sp_is_readonly(name)) out[fl++] = 'r';
    if (va && va->exported) out[fl++] = 'x';
    if (sp_is_upper(name)) out[fl++] = 'u';
    if (sp_is_lower(name)) out[fl++] = 'l';
    if (sp_is_ref(name)) out[fl++] = 'n';
    if (fl == 1) out[fl++] = '-';
    out[fl] = 0;
}
static void sp_print_var_decl(const char *name, const char *kw)
{
    Var *va = vfind(name); if (!va) return; char flags[8]; sp_print_decl_flags(name, flags, sizeof(flags));
    if (va->is_array) {
        printf("%s %s %s=(", kw, flags, name); int afirst = 1;
        for (ArrEnt *e = va->arr; e; e = e->next) {
            if (!afirst) putchar(' '); afirst = 0;
            printf("[%lld]=\"", e->idx);
            for (const unsigned char *q = (const unsigned char *)(e->val ? e->val : ""); *q; q++) { if (*q == '\\' || *q == '"' || *q == '$' || *q == '`') { putchar('\\'); putchar(*q); } else putchar(*q); }
            printf("\"");
        }
        printf(")\n"); return;
    }
    const unsigned char *val = (const unsigned char *)(va->val ? va->val : "");
    int ansi = 0; for (const unsigned char *q = val; *q; q++) if (*q < 0x20 || *q == 0x7f) { ansi = 1; break; }
    if (ansi) {
        printf("%s %s %s=$'", kw, flags, name);
        for (const unsigned char *q = val; *q; q++) {
            unsigned char c = *q;
            if (c == '\\') fputs("\\\\", stdout);
            else if (c == '\'') fputs("\\'", stdout);
            else if (c == '\a') fputs("\\a", stdout); else if (c == '\b') fputs("\\b", stdout);
            else if (c == '\t') fputs("\\t", stdout); else if (c == '\n') fputs("\\n", stdout);
            else if (c == '\v') fputs("\\v", stdout); else if (c == '\f') fputs("\\f", stdout);
            else if (c == '\r') fputs("\\r", stdout); else if (c == 0x1b) fputs("\\E", stdout);
            else if (c < 0x20 || c == 0x7f) printf("\\%03o", (unsigned)c);
            else putchar(c);
        }
        printf("'\n");
        return;
    }
    printf("%s %s %s=\"", kw, flags, name);
    for (const unsigned char *q = val; *q; q++) {
        if (*q == '\\' || *q == '"' || *q == '$' || *q == '`') { putchar('\\'); putchar(*q); }
        else putchar(*q);
    }
    printf("\"\n");
}
static unsigned long sp_local_scope_seq = 0, sp_local_cur_scope = 0;
static Local *sp_local_find(const char *name)
{
    for (Local *l = sh.locals; l; l = l->next) if (l->scope == sp_local_cur_scope && !strcmp(l->name, name)) return l;
    return NULL;
}
static void sp_local_print_entry(const char *name)
{
    if (vfind(name)) { sp_print_var_decl(name, "declare"); return; }
    char flags[8]; sp_print_decl_flags(name, flags, sizeof(flags));
    printf("declare %s %s\n", flags, name);
}
static int sp_print_decl(const char *name, const char *kw)
{
    if (!vfind(name)) { if (sp_local_find(name)) { sp_local_print_entry(name); return 0; } sp_err(sp_line, "%s: %s: not found", kw, name); return 1; }
    sp_print_var_decl(name, kw); return 0;
}
static void sp_list_decl(const char *kw, int only_ro, int only_exp)
{
    const char *names[512]; int n = 0;
    for (Var *v = sh.vars; v && n < 512; v = v->next) if ((!only_ro || sp_is_readonly(v->name)) && (!only_exp || v->exported)) names[n++] = v->name;
    qsort(names, (size_t)n, sizeof(names[0]), sp_alias_cmp);
    for (int i = 0; i < n; i++) sp_print_var_decl(names[i], kw);
}
static void sp_list_exported(void) { sp_list_decl("declare", 0, 1); }
typedef struct SpHash { char *name, *path; int explicit_p; unsigned long hits; struct SpHash *next; } SpHash;
static SpHash *sp_hashes = NULL;
static SpHash *sp_hash_find(const char *name) { for (SpHash *h = sp_hashes; h; h = h->next) if (!strcmp(h->name, name)) return h; return NULL; }
static void sp_hash_set(const char *name, const char *path, int explicit_p) { SpHash *h = sp_hash_find(name); if (h) { free(h->path); h->path = dupstr(path); h->explicit_p = explicit_p; h->hits = 0; return; } h = (SpHash *)calloc(1, sizeof(SpHash)); h->name = dupstr(name); h->path = dupstr(path); h->explicit_p = explicit_p; h->hits = 0; h->next = sp_hashes; sp_hashes = h; }
static int sp_hashall_enabled(void) { return (sh.opt_extra & (1u << 6)) != 0; }
static void sp_hash_record_exec(const char *name)
{
    if (!sp_hashall_enabled() || !name || !*name || strchr(name, '/')) return;
    if (sp_hash_find(name)) return;
    char found[1400];
    if (which_file(name, found, sizeof(found))) sp_hash_set(name, found, 0);
}
static int sp_hash_resolve(const char *name, char *out, size_t cap)
{
    if (!sp_hashall_enabled()) return 0;
    SpHash *h = sp_hash_find(name); if (!h || !h->path || !h->path[0]) return 0;
    if (!h->explicit_p && is_applet(name)) return 0;
    if (strlen(h->path) + 1 > cap) return 0;
    strcpy(out, h->path); return 1;
}
static int sp_hash_lookup(const char *name, char *out, size_t cap)
{
    if (!sp_hash_resolve(name, out, cap)) return 0;
    SpHash *h = sp_hash_find(name); if (h) h->hits++;
    return 1;
}
static int sp_alias_count_var(void) { int n = 0; for (SpAlias *a = sp_aliases; a; a = a->next) n++; return n; }
static const char *sp_alias_value_var(const char *name) { SpAlias *a = sp_alias_find(name); return (a && a->val) ? a->val : ""; }
static char *sp_alias_join_values(void)
{
    const char *names[512]; int n = 0; for (SpAlias *a = sp_aliases; a && n < 512; a = a->next) names[n++] = a->name;
    qsort(names, (size_t)n, sizeof(names[0]), sp_alias_cmp);
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    for (int i = 0; i < n; i++) { SpAlias *a = sp_alias_find(names[i]); const char *v = (a && a->val) ? a->val : ""; if (i) pc_buf_appendc(&b, ' '); pc_buf_append(&b, v, strlen(v)); }
    size_t bl = b.len; char *r = pc_buf_take(&b, &bl); return r ? r : dupstr("");
}
static int sp_hash_count_var(void) { int n = 0; for (SpHash *h = sp_hashes; h; h = h->next) n++; return n; }
static const char *sp_hash_value_var(const char *name) { SpHash *h = sp_hash_find(name); return (h && h->path) ? h->path : ""; }
static char *sp_hash_join_values(void)
{
    const char *names[256]; int n = 0; for (SpHash *h = sp_hashes; h && n < 256; h = h->next) names[n++] = h->name;
    qsort(names, (size_t)n, sizeof(names[0]), sp_alias_cmp);
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    for (int i = 0; i < n; i++) { SpHash *h = sp_hash_find(names[i]); const char *v = (h && h->path) ? h->path : ""; if (i) pc_buf_appendc(&b, ' '); pc_buf_append(&b, v, strlen(v)); }
    size_t bl = b.len; char *r = pc_buf_take(&b, &bl); return r ? r : dupstr("");
}
static int sp_hash_remove(const char *name) { SpHash **pp = &sp_hashes; for (; *pp; pp = &(*pp)->next) if (!strcmp((*pp)->name, name)) { SpHash *h = *pp; *pp = h->next; free(h->name); free(h->path); free(h); return 1; } return 0; }
static void sp_hash_clear(void) { while (sp_hashes) sp_hash_remove(sp_hashes->name); }
static void sp_hash_list(void)
{
    const char *names[256]; int n = 0; for (SpHash *h = sp_hashes; h && n < 256; h = h->next) names[n++] = h->name;
    qsort(names, (size_t)n, sizeof(names[0]), sp_alias_cmp);
    for (int i = 0; i < n; i++) { SpHash *h = sp_hash_find(names[i]); printf("builtin hash -p %s %s\n", h->path, h->name); }
}
static void sp_hash_table_print(void)
{
    if (!sp_hashes) { printf("hash: hash table empty\n"); return; }
    const char *names[256]; int n = 0; for (SpHash *h = sp_hashes; h && n < 256; h = h->next) names[n++] = h->name;
    qsort(names, (size_t)n, sizeof(names[0]), sp_alias_cmp);
    printf("hits\tcommand\n");
    for (int i = 0; i < n; i++) { SpHash *h = sp_hash_find(names[i]); printf("%4lu\t%s\n", h->hits, h->path); }
}
static int sp_do_hash(Cmd *node, char **v, int n)
{
    if (!sp_hashall_enabled()) { sp_err(node->line, "hash: hashing disabled"); return 1; }
    int reset = 0, listf = 0, tflag = 0, pflag = 0, dflag = 0, i = 1;
    while (i < n && v[i][0] == '-' && v[i][1]) {
        if (!strcmp(v[i], "--")) { i++; break; }
        for (const char *q = v[i] + 1; *q; q++) {
            if (*q == 'r') reset = 1; else if (*q == 'l') listf = 1; else if (*q == 't') tflag = 1; else if (*q == 'p') pflag = 1; else if (*q == 'd') dflag = 1;
            else { sp_err(node->line, "hash: -%c: invalid option", *q); return 2; }
        }
        i++;
    }
    if (reset) { sp_hash_clear(); if (i >= n) return 0; }
    if (pflag) { if (i + 1 >= n) { sp_err(node->line, "hash: -p: option requires a pathname and name"); return 2; } sp_hash_set(v[i + 1], v[i], 1); return 0; }
    if (dflag) {
        if (i >= n) { sp_err(node->line, "hash: -d: option requires an argument"); return 1; }
        int rc = 0; for (; i < n; i++) if (!sp_hash_remove(v[i])) { sp_err(node->line, "hash: %s: not found", v[i]); rc = 1; } return rc;
    }
    if (tflag) {
        if (i >= n) { sp_err(node->line, "hash: -t: option requires an argument"); return 1; }
        int rc = 0; for (; i < n; i++) { SpHash *h = sp_hash_find(v[i]); if (h) { h->hits++; printf("%s\n", h->path); } else { sp_err(node->line, "hash: %s: not found", v[i]); rc = 1; } } return rc;
    }
    if (listf) { sp_hash_list(); return 0; }
    if (i >= n) { sp_hash_table_print(); return 0; }
    int rc = 0;
    for (; i < n; i++) {
        SpHash *h = sp_hash_find(v[i]); if (h) continue;
        char res[1400];
        if (which_file(v[i], res, sizeof(res))) sp_hash_set(v[i], res, 0);
        else if (is_applet(v[i]) && prettybox_path()) sp_hash_set(v[i], prettybox_path(), 0);
        else { sp_err(node->line, "hash: %s: not found", v[i]); rc = 1; }
    }
    return rc;
}
static char *sp_ro_funcs[256]; static int sp_ro_func_count = 0;
static int sp_is_ro_func(const char *name) { for (int i = 0; i < sp_ro_func_count; i++) if (!strcmp(sp_ro_funcs[i], name)) return 1; return 0; }
static void sp_mark_ro_func(const char *name) { if (!sp_is_ro_func(name) && sp_ro_func_count < 256) sp_ro_funcs[sp_ro_func_count++] = dupstr(name); }
static int sp_pretty_suppress_depth = -1; static int sp_pretty_skip_lead = 0; static int sp_pretty_list_nonfinal = 0;
static Redir *sp_pretty_heredocs[32]; static int sp_pretty_heredoc_n = 0;
static void sp_pretty_flush_heredocs_ex(int blank) {  for (int i = 0; i < sp_pretty_heredoc_n; i++) { Redir *r = sp_pretty_heredocs[i]; if (!r) continue; if (r->here) fputs(r->here, stdout); if (r->target && r->target->raw) { for (const char *dq = r->target->raw; *dq; dq++) if (*dq != '\'' && *dq != '"' && *dq != '\\') putchar(*dq); } putchar('\n'); } if (blank && sp_pretty_heredoc_n) putchar('\n'); sp_pretty_heredoc_n = 0; }
static void sp_pretty_flush_heredocs(void) { sp_pretty_flush_heredocs_ex(1); }
static int sp_pretty_redirs_ok(Cmd *c)
{
    for (Redir *r = c->redirs; r; r = r->next) {
        if (r->fdvar) return 0;
        if (r->kind == 10 || r->kind == 11) { if (!r->target || !r->target->raw) return 0; continue; }
        if (r->kind == 6 || r->kind == 7 || r->kind == 17) continue;
        if (!r->target || r->kind < 1 || r->kind > 18) return 0;
    }
    return 1;
}
static int sp_pretty_inline_ok(Cmd *c)
{
    if (!c) return 0;
    switch (c->kind) {
        case C_SIMPLE: return c->nw > 0 && sp_pretty_redirs_ok(c);
        case C_PIPE: return sp_pretty_inline_ok(c->left) && sp_pretty_inline_ok(c->right);
        case C_AND: case C_OR: return sp_pretty_inline_ok(c->left) && sp_pretty_inline_ok(c->right);
        case C_SUBSHELL: return !c->redirs && sp_pretty_inline_ok(c->left);
        case C_TEST2: case C_ARITH_CMD: return 1;
        default: return 0;
    }
}
static void sp_pretty_redirs(Cmd *c)
{
    for (Redir *r = c->redirs; r; r = r->next) {
        const char *raw = r->target ? r->target->raw : "";
        switch (r->kind) {
            case 1: printf(" < %s", raw); break;
            case 2: printf(" > %s", raw); break;
            case 3: printf(" >> %s", raw); break;
            case 4: printf(" 2> %s", raw); break;
            case 5: printf(" 2>> %s", raw); break;
            case 6: printf(" 2>&1"); break;
            case 7: printf(" 1>&2"); break;
            case 8: printf(" &> %s", raw); break;
            case 9: if (r->fd) printf(" %d<<< %s", r->fd, raw); else printf(" <<< %s", raw); break;
            case 10: case 11: { const char *hop = r->kind == 11 ? "<<-" : "<<"; if (!r->here_expand) { printf(" %s'", hop); for (const char *dq = raw; *dq; dq++) if (*dq != '\'' && *dq != '"' && *dq != '\\') putchar(*dq); putchar('\''); } else printf(" %s%s", hop, raw); if (sp_pretty_heredoc_n < 32) sp_pretty_heredocs[sp_pretty_heredoc_n++] = r; break; }
            case 12: if (r->fd == 1) printf(" > %s", raw); else printf(" %d> %s", r->fd, raw); break;
            case 13: if (r->fd == 1) printf(" >> %s", raw); else printf(" %d>> %s", r->fd, raw); break;
            case 14: if (r->fd == 0) printf(" < %s", raw); else printf(" %d< %s", r->fd, raw); break;
            case 15: printf(" %d>&%s", r->fd, raw); break;
            case 16: printf(" %d<&%s", r->fd, raw); break;
            case 17: printf(" %d>&-", r->fd); break;
            case 18: if (r->fd == 1) printf(" >| %s", raw); else printf(" %d>| %s", r->fd, raw); break;
            default: break;
        }
    }
}
static void sp_pretty_inline(Cmd *c)
{
    if (c->neg) printf("! ");
    if (c->kind == C_SIMPLE) {
        for (int j = 0; j < c->nw; j++) { if (j) putchar(' '); fputs(c->words[j].raw, stdout); }
        sp_pretty_redirs(c);
    } else if (c->kind == C_PIPE) {
        sp_pretty_inline(c->left); printf(" | "); sp_pretty_inline(c->right);
    } else if (c->kind == C_AND) {
        sp_pretty_inline(c->left); printf(" && "); sp_pretty_inline(c->right);
    } else if (c->kind == C_OR) {
        sp_pretty_inline(c->left); printf(" || "); sp_pretty_inline(c->right);
    } else if (c->kind == C_SUBSHELL) {
        printf("( "); sp_pretty_inline(c->left); printf(" )");
    } else if (c->kind == C_TEST2) {
        printf("[[ "); for (int j = 0; j < c->nw; j++) { if (j) putchar(' '); fputs(c->words[j].raw, stdout); } printf(" ]]");
    } else if (c->kind == C_ARITH_CMD) {
        printf("((%s))", c->a1 ? c->a1 : "");
    }
}
static int sp_pretty_supported(Cmd *c);
static void sp_pretty_indent(int depth);
static void sp_pretty_stmt(Cmd *c, int depth, int semi);
static void sp_pretty_list_collect(Cmd *c, Cmd **parts, int *n)
{
    if (c && c->kind == C_LIST) { sp_pretty_list_collect(c->left, parts, n); sp_pretty_list_collect(c->right, parts, n); }
    else if (c && *n < 64) parts[(*n)++] = c;
}
static int sp_pretty_subshell_multi_ok(Cmd *c)
{
    if (!c || c->kind != C_SUBSHELL || c->neg || !sp_pretty_redirs_ok(c) || sp_pretty_inline_ok(c)) return 0;
    Cmd *parts[64]; int n = 0; sp_pretty_list_collect(c->left, parts, &n);
    if (n < 2) return 0;
    for (int i = 0; i < n; i++) if (!sp_pretty_inline_ok(parts[i])) return 0;
    return 1;
}
static void sp_pretty_subshell_multi(Cmd *c, int depth)
{
    Cmd *parts[64]; int n = 0; sp_pretty_list_collect(c->left, parts, &n);
    printf("( ");
    for (int i = 0; i < n; i++) {
        if (i) sp_pretty_indent(depth);
        sp_pretty_inline(parts[i]);
        if (i + 1 < n) printf(";\n"); else { printf(" )"); sp_pretty_redirs(c); }
    }
}
static int sp_pretty_pipe_group_ok(Cmd *c, int *hasgroup)
{
    if (!c) return 0;
    if (c->kind == C_PIPE) {
        if (c->neg) return 0;
        return sp_pretty_pipe_group_ok(c->left, hasgroup) && sp_pretty_pipe_group_ok(c->right, hasgroup);
    }
    if (c->kind == C_GROUP) {
        if (c->neg || !sp_pretty_redirs_ok(c) || !sp_pretty_supported(c->left)) return 0;
        *hasgroup = 1;
        return 1;
    }
    if (sp_pretty_subshell_multi_ok(c)) { *hasgroup = 1; return 1; }
    if (c->kind == C_IF || c->kind == C_FOR || c->kind == C_FOR_ARITH || c->kind == C_WHILE || c->kind == C_CASE) {
        if (c->neg || !sp_pretty_supported(c)) return 0;
        *hasgroup = 1;
        return 1;
    }
    return sp_pretty_inline_ok(c);
}
static int sp_pretty_is_managed_compound(Cmd *c)
{
    return c->kind == C_IF || c->kind == C_FOR || c->kind == C_FOR_ARITH || c->kind == C_WHILE || c->kind == C_CASE;
}
static void sp_pretty_pipe_collect(Cmd *c, Cmd **parts, int *n)
{
    if (c->kind == C_PIPE) { sp_pretty_pipe_collect(c->left, parts, n); sp_pretty_pipe_collect(c->right, parts, n); }
    else parts[(*n)++] = c;
}
static void sp_pretty_pipe_groups(Cmd *c, int depth, int semi)
{
    Cmd *parts[64]; int n = 0;
    sp_pretty_pipe_collect(c, parts, &n);
    if (n > 0 && !sp_pretty_is_managed_compound(parts[0])) sp_pretty_indent(depth);
    if (c->neg) printf("! ");
    for (int i = 0; i < n; i++) {
        Cmd *seg = parts[i];
        if (i) printf(" | ");
        if (seg->kind == C_GROUP) {
            printf("{ \n");
            sp_pretty_stmt(seg->left, depth + 1, 0);
            sp_pretty_indent(depth); printf("}"); sp_pretty_redirs(seg);
        } else if (seg->kind == C_SUBSHELL && sp_pretty_subshell_multi_ok(seg)) {
            sp_pretty_subshell_multi(seg, depth);
        } else if (sp_pretty_is_managed_compound(seg)) {
            if (i > 0) sp_pretty_skip_lead = 1;
            int sd = sp_pretty_suppress_depth; sp_pretty_suppress_depth = depth;
            sp_pretty_stmt(seg, depth, 0);
            sp_pretty_suppress_depth = sd; sp_pretty_skip_lead = 0;
        } else {
            sp_pretty_inline(seg);
        }
    }
    if (semi && !sp_pretty_heredoc_n) putchar(';'); putchar('\n'); sp_pretty_flush_heredocs();
}
static int sp_pretty_part_has_heredoc(Cmd *c)
{
    if (!c) return 0;
    if (c->kind == C_PIPE) return sp_pretty_part_has_heredoc(c->left) || sp_pretty_part_has_heredoc(c->right);
    for (Redir *r = c->redirs; r; r = r->next) if (r->kind == 10 || r->kind == 11) return 1;
    return 0;
}
static int sp_pretty_pipe_heredoc_ok(Cmd *c)
{
    if (!c || c->kind != C_PIPE || c->neg || !sp_pretty_redirs_ok(c)) return 0;
    Cmd *parts[64]; int n = 0; sp_pretty_pipe_collect(c, parts, &n);
    if (n < 2) return 0;
    int hh = 0;
    for (int i = 0; i < n; i++) { if (!parts[i] || parts[i]->kind != C_SIMPLE || parts[i]->neg) return 0; if (sp_pretty_part_has_heredoc(parts[i])) hh = 1; }
    return hh;
}
static void sp_pretty_pipe_heredoc(Cmd *c, int depth, int semi)
{
    Cmd *parts[64]; int n = 0; sp_pretty_pipe_collect(c, parts, &n);
    sp_pretty_indent(depth);
    int need_cont_indent = 0, finished = 0;
    for (int i = 0; i < n; i++) {
        if (i > 0) { if (need_cont_indent) { printf("  "); need_cont_indent = 0; } else printf(" | "); }
        sp_pretty_inline(parts[i]);
        if (sp_pretty_part_has_heredoc(parts[i])) {
            if (i + 1 < n) { printf(" |\n"); sp_pretty_flush_heredocs_ex(0); need_cont_indent = 1; }
            else { putchar('\n'); sp_pretty_flush_heredocs_ex(1); finished = 1; }
        }
    }
    if (!finished) { if (semi && !sp_pretty_list_nonfinal) putchar(';'); putchar('\n'); }
    sp_pretty_flush_heredocs();
}
static int sp_pretty_supported(Cmd *c)
{
    if (!c) return 0;
    switch (c->kind) {
        case C_SIMPLE: return c->nw > 0 && sp_pretty_redirs_ok(c);
        case C_LIST: return sp_pretty_supported(c->left) && sp_pretty_supported(c->right);
        case C_PIPE: { int hg = 0; return sp_pretty_inline_ok(c) || (sp_pretty_pipe_group_ok(c, &hg) && hg); }
        case C_AND: case C_OR: return sp_pretty_inline_ok(c);
        case C_GROUP: return sp_pretty_redirs_ok(c) && sp_pretty_supported(c->left);
        case C_SUBSHELL: return sp_pretty_inline_ok(c) || sp_pretty_subshell_multi_ok(c);
        case C_TEST2: case C_ARITH_CMD: return 1;
        case C_IF: return sp_pretty_redirs_ok(c) && sp_pretty_inline_ok(c->left) && sp_pretty_supported(c->right) && (!c->third || sp_pretty_supported(c->third));
        case C_FOR: return c->neg != 3 && sp_pretty_redirs_ok(c) && sp_pretty_supported(c->right);
        case C_FOR_ARITH: return sp_pretty_redirs_ok(c) && sp_pretty_supported(c->right);
        case C_WHILE: return sp_pretty_redirs_ok(c) && sp_pretty_inline_ok(c->left) && sp_pretty_supported(c->right);
        case C_CASE: {
            if (c->redirs || c->nw < 1) return 0;
            for (CaseItem *ci = c->cases; ci; ci = ci->next) { if (ci->fallthrough) return 0; if (ci->body && !sp_pretty_supported(ci->body)) return 0; }
            return 1;
        }
        default: return 0;
    }
}
static void sp_pretty_indent(int depth) { if (sp_pretty_skip_lead) { sp_pretty_skip_lead = 0; return; } for (int k = 0; k < depth; k++) printf("    "); }
static void sp_pretty_stmt(Cmd *c, int depth, int semi)
{
    if (c->kind == C_LIST) { int old_nf = sp_pretty_list_nonfinal; sp_pretty_list_nonfinal = 1; sp_pretty_stmt(c->left, depth, 1); sp_pretty_list_nonfinal = old_nf; sp_pretty_stmt(c->right, depth, semi); return; }
    if (c->kind == C_IF) {
        sp_pretty_indent(depth); printf("if "); sp_pretty_inline(c->left); printf("; then\n");
        sp_pretty_stmt(c->right, depth + 1, 1);
        if (c->third) { sp_pretty_indent(depth); printf("else\n"); sp_pretty_stmt(c->third, depth + 1, 1); }
        sp_pretty_indent(depth); printf("fi"); sp_pretty_redirs(c); if (semi) putchar(';'); if (!(sp_pretty_suppress_depth == depth && !semi)) putchar('\n'); return;
    }
    if (c->kind == C_FOR) {
        sp_pretty_indent(depth); printf("for %s", c->name ? c->name : "");
        if (!c->has_in) printf(" in \"$@\"");
        else { printf(" in"); for (int wi = 0; wi < c->nw; wi++) { putchar(' '); fputs(c->words[wi].raw, stdout); } }
        printf(";\n");
        sp_pretty_indent(depth); printf("do\n"); sp_pretty_stmt(c->right, depth + 1, 1);
        sp_pretty_indent(depth); printf("done"); sp_pretty_redirs(c); if (semi) putchar(';'); if (!(sp_pretty_suppress_depth == depth && !semi)) putchar('\n'); return;
    }
    if (c->kind == C_FOR_ARITH) {
        sp_pretty_indent(depth); printf("for ((");
        static const char *empty = "";
        const char *a[3] = { c->a1 ? c->a1 : empty, c->a2 ? c->a2 : empty, c->a3 ? c->a3 : empty };
        for (int ai = 0; ai < 3; ai++) { if (ai) printf("; "); const char *q = a[ai]; while (*q && isspace((unsigned char)*q)) q++; const char *e = q + strlen(q); while (e > q && isspace((unsigned char)e[-1])) e--; if (e == q) putchar('1'); else fwrite(q, 1, (size_t)(e - q), stdout); }
        printf("))\n");
        sp_pretty_indent(depth); printf("do\n"); sp_pretty_stmt(c->right, depth + 1, 1);
        sp_pretty_indent(depth); printf("done"); sp_pretty_redirs(c); if (semi) putchar(';'); if (!(sp_pretty_suppress_depth == depth && !semi)) putchar('\n'); return;
    }
    if (c->kind == C_WHILE) {
        sp_pretty_indent(depth); printf("%s ", c->neg == 2 ? "until" : "while"); sp_pretty_inline(c->left); printf("; do\n");
        sp_pretty_stmt(c->right, depth + 1, 1);
        sp_pretty_indent(depth); printf("done"); sp_pretty_redirs(c); if (semi) putchar(';'); if (!(sp_pretty_suppress_depth == depth && !semi)) putchar('\n'); return;
    }
    if (c->kind == C_CASE) {
        sp_pretty_indent(depth); printf("case %s in \n", c->words[0].raw);
        for (CaseItem *ci = c->cases; ci; ci = ci->next) {
            sp_pretty_indent(depth + 1);
            for (int pi = 0; pi < ci->np; pi++) { if (pi) printf(" | "); fputs(ci->pats[pi], stdout); }
            printf(")\n");
            if (ci->body) sp_pretty_stmt(ci->body, depth + 2, 0); else putchar('\n');
            sp_pretty_indent(depth + 1); printf(";;\n");
        }
        sp_pretty_indent(depth); printf("esac"); sp_pretty_redirs(c); if (semi) putchar(';'); if (!(sp_pretty_suppress_depth == depth && !semi)) putchar('\n'); return;
    }
    if (c->kind == C_PIPE) {
        if (sp_pretty_pipe_heredoc_ok(c)) { sp_pretty_pipe_heredoc(c, depth, semi); return; }
        int hg = 0;
        if (!sp_pretty_inline_ok(c) && sp_pretty_pipe_group_ok(c, &hg) && hg) { sp_pretty_pipe_groups(c, depth, semi); return; }
    }
    if (c->kind == C_SUBSHELL && sp_pretty_subshell_multi_ok(c)) {
        sp_pretty_indent(depth); sp_pretty_subshell_multi(c, depth); if (semi) putchar(';'); putchar('\n'); return;
    }
    if (c->kind == C_GROUP) {
        sp_pretty_indent(depth); printf("{ \n");
        sp_pretty_stmt(c->left, depth + 1, 0);
        sp_pretty_indent(depth); printf("}"); sp_pretty_redirs(c); if (semi) putchar(';'); putchar('\n'); return;
    }
    sp_pretty_indent(depth); sp_pretty_inline(c); if (semi && !sp_pretty_heredoc_n) putchar(';'); putchar('\n'); sp_pretty_flush_heredocs();
}
static void sp_print_func_def(Func *f)
{
    Cmd *b = f->body;
    if (b && b->kind == C_GROUP && !b->redirs) b = b->left;
    printf("%s () \n{ \n", f->name);
    if (b && sp_pretty_supported(b)) sp_pretty_stmt(b, 1, 0);
    printf("}\n");
}
static void sp_print_func_attr(Func *f)
{
    int ro = sp_is_ro_func(f->name), tr = f->trace, ex = f->exported;
    if (!ro && !tr && !ex) return;
    printf("declare -f");
    if (ro) putchar('r');
    if (tr) putchar('t');
    if (ex) putchar('x');
    printf(" %s\n", f->name);
}
static int sp_list_exported_funcs(void)
{
    const char *names[256]; int n = 0;
    for (Func *f = sh.funcs; f && n < 256; f = f->next) if (f->exported) names[n++] = f->name;
    qsort(names, (size_t)n, sizeof(names[0]), sp_alias_cmp);
    for (int k = 0; k < n; k++) { Func *ff = sp_find_func(names[k]); if (ff) { sp_print_func_def(ff); sp_print_func_attr(ff); } }
    return 0;
}
static int sp_list_ro_funcs(void)
{
    const char *names[256]; int n = 0;
    for (int k = 0; k < sp_ro_func_count; k++) if (sp_find_func(sp_ro_funcs[k]) && n < 256) names[n++] = sp_ro_funcs[k];
    qsort(names, (size_t)n, sizeof(names[0]), sp_alias_cmp);
    for (int k = 0; k < n; k++) { Func *ff = sp_find_func(names[k]); if (ff) { sp_print_func_def(ff); sp_print_func_attr(ff); } }
    return 0;
}
static int sp_do_decl(Cmd *node, char **v, int n, int readonly_mode)
{
    const char *kw = readonly_mode ? "readonly" : ((!strcmp(v[0], "typeset")) ? "typeset" : "declare");
    const char *outkw = "declare";
    int pf = 0, xf = 0, rf = readonly_mode, iflag = 0, i = 1;
    int unmark_int = 0, unexp = 0, uf = 0, lf = 0, unmark_upper = 0, unmark_lower = 0, nf = 0, unmark_ref = 0, Fflag = 0, tf = 0, unmark_trace = 0, lfflag = 0, aflag = 0;
    if (!readonly_mode) {
        while (i < n && (v[i][0] == '-' || v[i][0] == '+') && v[i][1]) {
            if (!strcmp(v[i], "--")) { i++; break; }
            char sign = v[i][0];
            for (const char *q = v[i] + 1; *q; q++) {
                if (*q == 'p' && sign == '-') pf = 1; else if (*q == 'a' && sign == '-') { aflag = 1; } else if (*q == 'x') { if (sign == '-') { xf = 1; unexp = 0; } else { unexp = 1; xf = 0; } }
                else if (*q == 'r') { if (sign == '-') rf = 1; else { sp_err(node->line, "%s: cannot unset readonly attribute", kw); return 1; } }
                else if (*q == 'i') { if (sign == '-') { iflag = 1; unmark_int = 0; } else { unmark_int = 1; iflag = 0; } }
                else if (*q == 'u') { if (sign == '-') { uf = 1; unmark_upper = 0; } else { unmark_upper = 1; uf = 0; } }
                else if (*q == 'l') { if (sign == '-') { lf = 1; unmark_lower = 0; } else { unmark_lower = 1; lf = 0; } }
                else if (*q == 'n') { if (sign == '-') { nf = 1; unmark_ref = 0; } else { unmark_ref = 1; nf = 0; } }
                else if (*q == 'g') { }
                else if (*q == 'f' && sign == '-') { lfflag = 1; }
                else if (*q == 't') { if (sign == '-') { tf = 1; unmark_trace = 0; } else { unmark_trace = 1; tf = 0; } }
                else if (*q == 'F' && sign == '-') { Fflag = 1; }
                else { sp_err(node->line, "%s: %c%c: invalid option", kw, sign, *q); return 2; }
            }
            i++;
        }
    } else {
        int rfunc = 0;
        while (i < n && v[i][0] == '-' && v[i][1]) {
            if (!strcmp(v[i], "--")) { i++; break; }
            for (const char *q = v[i] + 1; *q; q++) {
                if (*q == 'p') pf = 1; else if (*q == 'f') rfunc = 1;
                else { sp_err(node->line, "readonly: -%c: invalid option", *q); return 2; }
            }
            i++;
        }
        if (rfunc) {
            if (i >= n) return sp_list_ro_funcs();
            if (pf) return 0;
            int frc = 0; for (; i < n; i++) { if (!sp_find_func(v[i])) { sp_err(node->line, "readonly: %s: not a function", v[i]); frc = 1; } else sp_mark_ro_func(v[i]); }
            return frc;
        }
    }
    if (uf && lf) { uf = 0; lf = 0; }
    if (lfflag) {
        int attrmode = xf || unexp || rf || tf || unmark_trace;
        if (attrmode) {
            if (i >= n) return 0;
            int frc = 0;
            for (; i < n; i++) {
                Func *ff = sp_find_func(v[i]);
                if (!ff) { sp_err(node->line, "%s: %s: not a function", kw, v[i]); frc = 1; continue; }
                if (xf) ff->exported = 1; else if (unexp) ff->exported = 0;
                if (rf) sp_mark_ro_func(v[i]);
                if (tf) ff->trace = 1; else if (unmark_trace) ff->trace = 0;
            }
            return frc;
        }
        if (i >= n) {
            const char *fnames[256]; int fn = 0; for (Func *f = sh.funcs; f && fn < 256; f = f->next) fnames[fn++] = f->name;
            qsort(fnames, (size_t)fn, sizeof(fnames[0]), sp_alias_cmp);
            for (int k = 0; k < fn; k++) { Func *ff = sp_find_func(fnames[k]); if (ff) { sp_print_func_def(ff); sp_print_func_attr(ff); } }
            return 0;
        }
        int frc = 0;
        for (; i < n; i++) { Func *ff = sp_find_func(v[i]); if (!ff) { sp_err(node->line, "%s: %s: not found", kw, v[i]); frc = 1; } else { sp_print_func_def(ff); if (pf) sp_print_func_attr(ff); } }
        return frc;
    }
    if (Fflag) {
        if (i >= n) {
            const char *fnames[256]; int fn = 0; for (Func *f = sh.funcs; f && fn < 256; f = f->next) fnames[fn++] = f->name;
            qsort(fnames, (size_t)fn, sizeof(fnames[0]), sp_alias_cmp);
            for (int k = 0; k < fn; k++) printf("declare -f %s\n", fnames[k]);
            return 0;
        }
        int frc = 0; for (; i < n; i++) { if (sp_find_func(v[i])) printf("%s\n", v[i]); else frc = 1; } return frc;
    }
    if (tf || unmark_trace) {
        if (i >= n) return 0;
        int frc = 0;
        for (; i < n; i++) {
            Func *fn = sp_find_func(v[i]);
            if (!fn) { sp_err(node->line, "%s: %s: not a function", kw, v[i]); frc = 1; }
            else fn->trace = tf ? 1 : 0;
        }
        return frc;
    }
    if (i >= n) {
        if (pf || readonly_mode) { sp_list_decl(outkw, readonly_mode, (pf && xf) ? 1 : 0); return 0; }
        sp_list_decl(outkw, 0, xf ? 1 : 0); return 0;
    }
    int rc = 0;
    for (; i < n; i++) {
        char *arg = v[i];
        if (arg[0] == '\x01') { char da[128]; int dap = 0; Word daw; if (sp_decode_arr_arg(arg, da, sizeof(da), &dap, &daw)) { (void)sp_arr_var_for_write(da); sp_assign_array_word(node, &daw, da, dap); sp_free_arr_word(&daw); if (sh.exit_req) return sh.exit_code; if (rf) sp_mark_readonly(da); continue; } }
        char *eq = strchr(arg, '=');
        if (pf && !readonly_mode && !eq) { if (sp_print_decl(arg, outkw)) rc = 1; continue; }
        size_t nl = eq ? (size_t)(eq - arg) : strlen(arg); if (nl == 0) { sp_err(node->line, "%s: %s: invalid variable name", kw, arg); rc = 1; continue; }
        char name[128]; if (nl >= sizeof(name)) nl = sizeof(name) - 1; memcpy(name, arg, nl); name[nl] = 0;
        if (aflag) { (void)sp_arr_var_for_write(name); }
        if (nf || unmark_ref) sp_unmark_ref(name);
        if (iflag) sp_mark_integer(name);
        if (unmark_int) sp_unmark_integer(name);
        if (uf) { sp_mark_upper(name); sp_unmark_lower(name); }
        if (lf) { sp_mark_lower(name); sp_unmark_upper(name); }
        if (unmark_upper) sp_unmark_upper(name);
        if (unmark_lower) sp_unmark_lower(name);
        if (!readonly_mode && (xf || rf || iflag || uf || lf || unmark_int || unmark_upper || unmark_lower || nf || unmark_ref) && !eq) { if (!vfind(name) && !iflag && !uf && !lf && !unmark_int && !unmark_upper && !unmark_lower && !nf) var_set(name, "", xf ? 1 : 0); if (rf) sp_mark_readonly(sp_ref_resolve(name)); if (nf) { if (!vfind(name)) var_set(name, "", xf ? 1 : 0); sp_mark_ref(name); } continue; }
        if (eq) {
            const char *val = eq + 1; char numbuf[32];
            if (iflag) { int bad = 0; long long nv = arith(val, &bad); if (bad) { if (sh.exit_req && sh.exit_code == 127) return 127; if (sp_ar_detail[0]) sp_err(node->line, "%s: %s", kw, sp_ar_detail); else sp_err(node->line, "%s: %s: invalid arithmetic value", kw, val); sh.exit_req = 1; sh.exit_code = 1; return 1; } snprintf(numbuf, sizeof(numbuf), "%lld", nv); val = numbuf; }
            var_set(name, val, xf ? 1 : 0);
            if (sh.exit_req) return sh.exit_code;
            if (unexp) { Var *uv = vfind(name); if (uv) uv->exported = 0; unsetenv(name); }
            if (nf) sp_mark_ref(name);
            if (rf) sp_mark_readonly(sp_ref_resolve(name));
        } else {
            if (pf && !readonly_mode) { if (sp_print_decl(arg, outkw)) rc = 1; continue; }
            if (!vfind(name) && !rf && !readonly_mode && !iflag && !unmark_int && !uf && !lf && !unmark_upper && !unmark_lower) var_set(name, "", xf ? 1 : 0);
            if (unexp) { Var *uv = vfind(name); if (uv) uv->exported = 0; unsetenv(name); }
            if (rf) sp_mark_readonly(sp_ref_resolve(name));
        }
    }
    return rc;
}
static void sp_trap_print(const char *action, const char *target)
{
    if (!action) return;
    printf("trap -- '"); for (const char *q = action; *q; q++) { if (*q == '\'') printf("'\\''"); else putchar((unsigned char)*q); } printf("' %s\n", target);
}
static void sp_dirs_init(void)
{
    if (sp_dirs_count > 0) return;
    char b[1200]; if (!getcwd(b, sizeof(b))) strcpy(b, ".");
    sp_dirs_stack[0] = dupstr(b); sp_dirs_count = 1;
}
static int sp_dirstack_count(void) { sp_dirs_init(); return sp_dirs_count; }
static const char *sp_dirstack_at(int idx)
{
    sp_dirs_init();
    if (idx < 0) idx = sp_dirs_count + idx;
    if (idx < 0 || idx >= sp_dirs_count) return "";
    return sp_dirs_stack[idx] ? sp_dirs_stack[idx] : "";
}
static int sp_dirs_insert(const char *d)
{
    sp_dirs_init(); if (sp_dirs_count >= 64) { sp_err(0, "directory stack full"); return -1; }
    for (int i = sp_dirs_count; i > 0; i--) sp_dirs_stack[i] = sp_dirs_stack[i - 1];
    sp_dirs_stack[0] = dupstr(d); sp_dirs_count++; return 0;
}
static void sp_dirs_remove_top(void)
{
    if (sp_dirs_count <= 0) return; free(sp_dirs_stack[0]);
    for (int i = 1; i < sp_dirs_count; i++) sp_dirs_stack[i - 1] = sp_dirs_stack[i];
    sp_dirs_count--;
}
static int sp_dirs_chdir(const char *d, const char *who)
{
    char old[1200]; if (!getcwd(old, sizeof(old))) old[0] = 0;
    if (chdir(d) != 0) { sp_err(0, "%s: %s: %s", who, d, strerror(errno)); return 1; }
    char nb[1200]; if (!getcwd(nb, sizeof(nb))) { strncpy(nb, d, sizeof(nb) - 1); nb[sizeof(nb) - 1] = 0; }
    if (old[0]) var_set("OLDPWD", old, 0); var_set("PWD", nb, 0); return 0;
}
static void sp_dirs_emit_raw(const char *p, int longf)
{
    const char *home = var_get("HOME");
    if (!longf && home && *home) {
        size_t hl = strlen(home);
        if (!strncmp(p, home, hl) && (p[hl] == 0 || p[hl] == '/')) {
            if (p[hl] == 0) { fputs("~", stdout); return; }
            printf("~%s", p + hl); return;
        }
    }
    fputs(p, stdout);
}
static void sp_dirs_print(int mode, int longf)
{
    if (mode == 1) { for (int i = 0; i < sp_dirs_count; i++) { sp_dirs_emit_raw(sp_dirs_stack[i], longf); putchar('\n'); } }
    else if (mode == 2) { for (int i = 0; i < sp_dirs_count; i++) { printf("%2d  ", i); sp_dirs_emit_raw(sp_dirs_stack[i], longf); putchar('\n'); } }
    else { for (int i = 0; i < sp_dirs_count; i++) { if (i) putchar(' '); sp_dirs_emit_raw(sp_dirs_stack[i], longf); } putchar('\n'); }
}
static void sp_dirs_rotate_left(int k)
{
    if (k <= 0 || k >= sp_dirs_count) return;
    char *tmp[64];
    for (int i = 0; i < sp_dirs_count; i++) tmp[i] = sp_dirs_stack[i];
    for (int i = 0; i < sp_dirs_count; i++) sp_dirs_stack[i] = tmp[(i + k) % sp_dirs_count];
}
static int sp_do_dir_builtin(Cmd *node, char **v, int n, const char *c)
{
    if (!strcmp(c, "dirs")) {
        int mode = 0, clear = 0, longf = 0, i = 1;
        for (; i < n; i++) {
            if (!strcmp(v[i], "-c")) { clear = 1; continue; }
            if (!strcmp(v[i], "-p")) { mode = 1; continue; }
            if (!strcmp(v[i], "-v")) { mode = 2; continue; }
            if (!strcmp(v[i], "-l")) { longf = 1; continue; }
            if ((v[i][0] == '+' || v[i][0] == '-') && v[i][1] && isdigit((unsigned char)v[i][1])) {
                int badnum = 0; for (const char *dq = v[i] + 1; *dq; dq++) if (!isdigit((unsigned char)*dq)) { badnum = 1; break; }
                if (badnum) { sp_err(node->line, "dirs: %s: invalid number", v[i]); return 2; }
                int k = atoi(v[i] + 1); sp_dirs_init(); if (v[i][0] == '+') { if (k >= 0 && k < sp_dirs_count) { sp_dirs_emit_raw(sp_dirs_stack[k], longf); putchar('\n'); return 0; } } else { int idx = sp_dirs_count - 1 - k; if (k >= 0 && idx >= 0) { sp_dirs_emit_raw(sp_dirs_stack[idx], longf); putchar('\n'); return 0; } } sp_err(node->line, "dirs: %s: directory stack index out of range", v[i]); return 1;
            }
            if (v[i][0] == '+' || v[i][0] == '-') { sp_err(node->line, "dirs: %s: invalid number", v[i]); return 2; }
            sp_err(node->line, "dirs: %s: invalid option", v[i]); return 2;
        }
        if (clear) { while (sp_dirs_count > 0) sp_dirs_remove_top(); sp_dirs_init(); return 0; }
        sp_dirs_init(); sp_dirs_print(mode, longf); return 0;
    }
    int no_cd = 0, endopt = 0, op_endopt = 0, nops = 0, allrot = 1; const char *ops[4]; memset(ops, 0, sizeof(ops));
    for (int ai = 1; ai < n; ai++) {
        const char *a = v[ai];
        if (!endopt && !strcmp(a, "--")) { endopt = 1; continue; }
        if (!endopt && !strcmp(a, "-n")) { no_cd = 1; continue; }
        if (!endopt && a[0] == '-' && a[1] && !isdigit((unsigned char)a[1])) { sp_err(node->line, "%s: %s: invalid option", c, a); return 2; }
        if (!(a[0] == '+' || (a[0] == '-' && a[1]))) allrot = 0;
        ops[0] = a; op_endopt = endopt; nops++;
    }
    if (nops > 1 && !allrot) { sp_err(node->line, "%s: too many arguments", c); return 1; }
    if (!strcmp(c, "pushd")) {
        sp_dirs_init();
        if (nops == 0) {
            if (no_cd) { return 0; }
            if (sp_dirs_count < 2) { sp_err(node->line, "pushd: no other directory"); return 1; }
            char *t = sp_dirs_stack[0]; sp_dirs_stack[0] = sp_dirs_stack[1]; sp_dirs_stack[1] = t;
            if (sp_dirs_chdir(sp_dirs_stack[0], "pushd") != 0) return 1;
            sp_dirs_print(0, 0); return 0;
        }
        const char *arg = ops[0];
        int isrot = (arg[0] == '+') || (arg[0] == '-' && arg[1] && (!op_endopt || isdigit((unsigned char)arg[1])));
        if (isrot) {
            for (const char *q = arg + 1; *q; q++) if (!isdigit((unsigned char)*q)) { sp_err(node->line, "pushd: %s: invalid number", arg); return 2; }
            int num = atoi(arg + 1); int idx = arg[0] == '+' ? num : sp_dirs_count - 1 - num;
            if (num < 0 || idx < 0 || idx >= sp_dirs_count) { sp_err(node->line, "pushd: %s: directory stack index out of range", arg); return 1; }
            if (no_cd) { char *oldtop = dupstr(sp_dirs_stack[0]); sp_dirs_rotate_left(idx); free(sp_dirs_stack[0]); sp_dirs_stack[0] = oldtop; return 0; }
            while (idx < sp_dirs_count) {
                if (sp_dirs_chdir(sp_dirs_stack[idx], "pushd") == 0) break;
                free(sp_dirs_stack[idx]);
                for (int sj = idx; sj + 1 < sp_dirs_count; sj++) sp_dirs_stack[sj] = sp_dirs_stack[sj + 1];
                sp_dirs_count--;
                if (idx >= sp_dirs_count && idx > 0) idx = sp_dirs_count - 1;
            }
            if (sp_dirs_count <= 0 || idx < 0 || idx >= sp_dirs_count) return 1;
            sp_dirs_rotate_left(idx);
            sp_dirs_print(0, 0); return 0;
        }
        if (!no_cd) {
            if (sp_dirs_chdir(arg, "pushd") != 0) return 1;
            char nb[1200]; if (!getcwd(nb, sizeof(nb))) { strncpy(nb, arg, sizeof(nb) - 1); nb[sizeof(nb) - 1] = 0; }
            if (sp_dirs_insert(nb) != 0) return 1;
        } else {
            if (sp_dirs_count >= 64) { sp_err(node->line, "directory stack full"); return 1; }
            for (int si = sp_dirs_count; si > 1; si--) sp_dirs_stack[si] = sp_dirs_stack[si - 1];
            sp_dirs_stack[1] = dupstr(arg); sp_dirs_count++;
        }
        sp_dirs_print(0, 0); return 0;
    }
    /* popd */
    sp_dirs_init();
    if (op_endopt && nops && !strcmp(ops[0], "-n")) nops = 0;
    if (nops == 0) {
        if (no_cd) {
            if (sp_dirs_count <= 1) { sp_err(node->line, "popd: directory stack empty"); return 1; }
            free(sp_dirs_stack[1]); for (int sj = 1; sj + 1 < sp_dirs_count; sj++) sp_dirs_stack[sj] = sp_dirs_stack[sj + 1]; sp_dirs_count--;
            sp_dirs_print(0, 0); return 0;
        }
        if (sp_dirs_count <= 1) { sp_err(node->line, "popd: directory stack empty"); return 1; }
        sp_dirs_remove_top();
        if (sp_dirs_chdir(sp_dirs_stack[0], "popd") != 0) return 1;
        sp_dirs_print(0, 0); return 0;
    }
    const char *arg = ops[0];
    if (arg[0] == '+' || arg[0] == '-') {
        if (!arg[1]) { sp_err(node->line, "popd: %s: invalid number", arg); return 2; }
        for (const char *q = arg + 1; *q; q++) if (!isdigit((unsigned char)*q)) { sp_err(node->line, "popd: %s: invalid number", arg); return 2; }
        int num = atoi(arg + 1); int idx = arg[0] == '+' ? num : sp_dirs_count - 1 - num;
        if (num < 0 || idx < 0 || idx >= sp_dirs_count) { sp_err(node->line, "popd: %s: directory stack index out of range", arg); return 1; }
        if (no_cd && idx == 0) idx = 1;
        if (idx == 0) { if (sp_dirs_count <= 1) { sp_err(node->line, "popd: directory stack empty"); return 1; } sp_dirs_remove_top(); if (sp_dirs_chdir(sp_dirs_stack[0], "popd") != 0) return 1; }
        else { free(sp_dirs_stack[idx]); for (int j = idx; j + 1 < sp_dirs_count; j++) sp_dirs_stack[j] = sp_dirs_stack[j + 1]; sp_dirs_count--; }
        sp_dirs_print(0, 0); return 0;
    }
    sp_err(node->line, "popd: %s: invalid argument", arg); return 1;
}
typedef struct { const char *name, *usage, *desc; } SpHelp;
static const SpHelp sp_helps[] = {
    { ":", ":", "Null command." },
    { "true", "true", "Return a successful result." },
    { "false", "false", "Return an unsuccessful result." },
    { "echo", "echo [-neE] [arg ...]", "Write arguments to the standard output." },
    { "printf", "printf [-v var] format [arguments]", "Formats and prints ARGUMENTS under control of the FORMAT." },
    { "cd", "cd [-L|[-P [-e]]] [-@] [dir]", "Change the shell working directory." },
    { "pwd", "pwd [-LP]", "Print the name of the current working directory." },
    { "test", "test [expr]", "Evaluate conditional expression." },
    { "[", "[ arg... ]", "Evaluate conditional expression." },
    { "read", "read [-Eers] [-a array] [-d delim] [-i text] [-n nchars] [-N nchars] [-p prompt] [-t timeout] [-u fd] [name ...]", "Read a line from the standard input and split it into fields." },
    { "export", "export [-fn] [name[=value] ...] or export -p [-f]", "Set export attribute for shell variables." },
    { "unset", "unset [-f] [-v] [-n] [name ...]", "Unset values and attributes of shell variables and functions." },
    { "set", "set [-abefhkmnptuvxBCEHPT] [-o option-name] [--] [-] [arg ...]", "Set or unset values of shell options and positional parameters." },
    { "shift", "shift [n]", "Shift positional parameters." },
    { "exit", "exit [n]", "Exit the shell." },
    { "eval", "eval [arg ...]", "Execute arguments as a shell command." },
    { "source", "source [-p path] filename [arguments]", "Execute commands from a file in the current shell." },
    { ".", ". [-p path] filename [arguments]", "Execute commands from a file in the current shell." },
    { "command", "command [-pVv] command [arg ...]", "Execute a simple command or display information about commands." },
    { "type", "type [-afptP] name [name ...]", "Display information about command type." },
    { "trap", "trap [-Plp] [[action] signal_spec ...]", "Trap signals and other events." },
    { "kill", "kill [-s sigspec | -n signum | -sigspec] pid | jobspec ... or kill -l [sigspec]", "Send a signal to a job." },
    { "break", "break [n]", "Exit for, while, or until loops." },
    { "continue", "continue [n]", "Resume for, while, or until loops." },
    { "return", "return [n]", "Return from a shell function." },
    { "local", "local [option] name[=value] ...", "Define local variables." },
    { "shopt", "shopt [-pqsu] [-o] [optname ...]", "Set and unset shell options." },
    { "umask", "umask [-p] [-S] [mode]", "Display or set file mode mask." },
    { "wait", "wait [-fn] [-p var] [id ...]", "Wait for job completion and return exit status." },
    { "let", "let arg [arg ...]", "Evaluate arithmetic expressions." },
    { "getopts", "getopts optstring name [arg ...]", "Parse option arguments." },
    { "alias", "alias [-p] [name[=value] ... ]", "Define or display aliases." },
    { "unalias", "unalias [-a] name [name ...]", "Remove each NAME from the list of defined aliases." },
    { "declare", "declare [-aAfFgiIlnrtux] [name[=value] ...] or declare -p [-aAfFilnrtux] [name ...]", "Set variable values and attributes." },
    { "typeset", "typeset [-aAfFgiIlnrtux] name[=value] ... or typeset -p [-aAfFilnrtux] [name ...]", "Set variable values and attributes." },
    { "readonly", "readonly [-aAf] [name[=value] ...] or readonly -p", "Mark shell variables as unchangeable." },
    { "pushd", "pushd [-n] [+N | -N | dir]", "Add directories to stack." },
    { "popd", "popd [-n] [+N | -N]", "Remove directories from stack." },
    { "dirs", "dirs [-clpv] [+N] [-N]", "Display directory stack." },
    { "hash", "hash [-lr] [-p pathname] [-dt] [name ...]", "Remember or display program locations." },
    { "jobs", "jobs [-lnprs] [jobspec ...] or jobs -x command [args]", "Display status of jobs." },
    { "builtin", "builtin [shell-builtin [arg ...]]", "Execute shell builtins." },
    { "help", "help [-dms] [pattern ...]", "Display information about builtin commands." },
    { "enable", "enable [-a] [-dnps] [-f filename] [name ...]", "Enable and disable shell builtins." },
    { "caller", "caller [expr]", "Return the context of the current subroutine call." },
    { "ulimit", "ulimit [-SHabcdefiklmnpqrstuvxPRT] [limit]", "Modify shell resource limits." },
    { "times", "times", "Display process times." },
    { "exec", "exec [-cl] [-a name] [command [argument ...]] [redirection ...]", "Replace the shell with the given command." },
    { NULL, NULL, NULL }
};
static const SpHelp *sp_help_lookup(const char *name) { for (int i = 0; sp_helps[i].name; i++) if (!strcmp(sp_helps[i].name, name)) return &sp_helps[i]; return NULL; }
static int sp_do_help(Cmd *node, char **v, int n)
{
    int dflag = 0, sflag = 0, mflag = 0, i = 1;
    while (i < n && v[i][0] == '-' && v[i][1]) { if (!strcmp(v[i], "--")) { i++; break; } for (const char *q = v[i] + 1; *q; q++) { if (*q == 'd') dflag = 1; else if (*q == 's') sflag = 1; else if (*q == 'm') mflag = 1; else { sp_err(node->line, "help: -%c: invalid option", *q); return 2; } } i++; }
    if (i >= n) { printf("GNU bash, version 5.3.9(1)-release (x86_64-pc-linux-gnu)\nThese shell commands are defined internally.  Type `help' to see this list.\nType `help name' to find out more about the function `name'.\n\n"); for (int k = 0; sp_helps[k].name; k++) printf("%s: %s\n    %s\n", sp_helps[k].name, sp_helps[k].usage, sp_helps[k].desc); return 0; }
    int rc = 0;
    for (; i < n; i++) { const SpHelp *h = sp_help_lookup(v[i]); if (!h) { sp_err(node->line, "help: no help topics match `%s'.  Try `help help' or `man -k %s' or `info %s'.", v[i], v[i], v[i]); rc = 1; continue; }
        if (mflag) printf("NAME\n    %s - %s\n\nSYNOPSIS\n    %s\n\nDESCRIPTION\n    %s\n\nSEE ALSO\n    bash(1)\n\nIMPLEMENTATION\n    GNU bash, version 5.3.9(1)-release (x86_64-pc-linux-gnu)\n    Copyright (C) 2025 Free Software Foundation, Inc.\n    License GPLv3+: GNU GPL version 3 or later <http://gnu.org/licenses/gpl.html>\n\n", h->name, h->desc, h->usage, h->desc);
        else if (sflag) printf("%s: %s\n", h->name, h->usage); else if (dflag) printf("%s - %s\n", h->name, h->desc); else printf("%s: %s\n    %s\n", h->name, h->usage, h->desc); }
    return rc;
}
static int sp_do_ulimit(Cmd *node, char **v, int n)
{
    int soft = 0, hard = 0, aflag = 0, i = 1, opt = 0;
    while (i < n && v[i][0] == '-' && v[i][1]) {
        if (v[i][1] >= '0' && v[i][1] <= '9') break;
        if (!strcmp(v[i], "--")) { i++; break; }
        for (const char *q = v[i] + 1; *q; q++) {
            if (*q == 'S') soft = 1;
            else if (*q == 'H') hard = 1;
            else if (*q == 'a') aflag = 1;
            else if (strchr("cdefilmnqprRstuvx", *q)) opt = (int)(unsigned char)*q;
            else { sp_err(node->line, "ulimit: -%c: invalid option", *q); return 2; }
        }
        i++;
    }
    if (opt == 'p') {
        if (i >= n) { printf("8\n"); return 0; }
        sp_err(node->line, "ulimit: pipe size: cannot modify limit: Invalid argument"); return 1;
    }
#ifdef __ANDOC_WINDOWS__
    static unsigned long long wsoft[128], whard[128]; static int winit[128];
    unsigned long long inf = ~(unsigned long long)0;
    int oi = opt ? opt : 'f'; unsigned char idx = (unsigned char)oi;
    if (!winit[idx]) { wsoft[idx] = whard[idx] = inf; winit[idx] = 1; }
    int usehard = hard && !soft;
    if (aflag) {
        static const struct { char opt; const char *label; const char *unit; } wl[] = {
            { 'R', "real-time non-blocking time", "microseconds" }, { 'c', "core file size", "blocks" }, { 'd', "data seg size", "kbytes" },
            { 'e', "scheduling priority", "" }, { 'f', "file size", "blocks" }, { 'i', "pending signals", "" }, { 'l', "max locked memory", "kbytes" },
            { 'm', "max memory size", "kbytes" }, { 'n', "open files", "" }, { 'p', "pipe size", "512 bytes" }, { 'q', "POSIX message queues", "bytes" },
            { 'r', "real-time priority", "" }, { 's', "stack size", "kbytes" }, { 't', "cpu time", "seconds" }, { 'u', "max user processes", "" },
            { 'v', "virtual memory", "kbytes" }, { 'x', "file locks", "" }, { 0, NULL, NULL }
        };
        for (int k = 0; wl[k].opt; k++) {
            char oc = wl[k].opt; unsigned char idx = (unsigned char)oc;
            if (!winit[idx]) { wsoft[idx] = whard[idx] = inf; winit[idx] = 1; }
            char vb[64]; unsigned long long v = usehard ? whard[idx] : wsoft[idx];
            if (oc == 'p') snprintf(vb, sizeof(vb), "8");
            else if (v == inf) snprintf(vb, sizeof(vb), "unlimited"); else snprintf(vb, sizeof(vb), "%llu", v);
            if (oc == 'e' || oc == 'i' || oc == 'n' || oc == 'r' || oc == 'u' || oc == 'x') printf("%-36s(-%c) %s\n", wl[k].label, oc, vb);
            else if (oc == 't') printf("%-27s(%s, -%c) %s\n", wl[k].label, wl[k].unit, oc, vb);
            else if (oc == 'q' || oc == 'R') printf("%-28s (%s, -%c) %s\n", wl[k].label, wl[k].unit, oc, vb);
            else if (oc == 'p') printf("%-24s (%s, -%c) %s\n", wl[k].label, wl[k].unit, oc, vb);
            else printf("%-27s (%s, -%c) %s\n", wl[k].label, wl[k].unit, oc, vb);
        }
        return 0;
    }
    if (i >= n) { unsigned long long v = usehard ? whard[idx] : wsoft[idx]; if (v == inf) printf("unlimited\n"); else printf("%llu\n", v); return 0; }
    const char *arg = v[i]; unsigned long long nv;
    if (!strcmp(arg, "unlimited")) nv = inf;
    else {
        if (*arg == '-' || !*arg) { sp_err(node->line, "ulimit: %s: invalid number", arg); return 1; }
        char *end = NULL; errno = 0; unsigned long long uv = strtoull(arg, &end, 10);
        if (errno || !end || *end != '\0' || end == arg) { sp_err(node->line, "ulimit: %s: invalid number", arg); return 1; }
        nv = uv;
    }
    if (!hard || soft) wsoft[idx] = nv;
    if (!soft || hard) whard[idx] = nv;
    return 0;
#else
    static const struct { char opt; int res; unsigned long long scale; const char *label; const char *unit; } lim[] = {
        { 'R', RLIMIT_RTTIME, 1, "real-time non-blocking time", "microseconds" },
        { 'c', RLIMIT_CORE, 1024, "core file size", "blocks" },
        { 'd', RLIMIT_DATA, 1024, "data seg size", "kbytes" },
        { 'e', RLIMIT_NICE, 1, "scheduling priority", "" },
        { 'f', RLIMIT_FSIZE, 1024, "file size", "blocks" },
        { 'i', RLIMIT_SIGPENDING, 1, "pending signals", "" },
        { 'l', RLIMIT_MEMLOCK, 1024, "max locked memory", "kbytes" },
        { 'm', RLIMIT_RSS, 1024, "max memory size", "kbytes" },
        { 'n', RLIMIT_NOFILE, 1, "open files", "" },
        { 'p', -1, 1, "pipe size", "512 bytes" },
        { 'q', RLIMIT_MSGQUEUE, 1, "POSIX message queues", "bytes" },
        { 'r', RLIMIT_RTPRIO, 1, "real-time priority", "" },
        { 's', RLIMIT_STACK, 1024, "stack size", "kbytes" },
        { 't', RLIMIT_CPU, 1, "cpu time", "seconds" },
        { 'u', RLIMIT_NPROC, 1, "max user processes", "" },
        { 'v', RLIMIT_AS, 1024, "virtual memory", "kbytes" },
        { 'x', RLIMIT_LOCKS, 1, "file locks", "" },
        { 0, 0, 0, NULL, NULL }
    };
    if (aflag) {
        int usehard = hard && !soft;
        for (int k = 0; lim[k].opt; k++) {
            char vb[64];
            if (lim[k].res < 0) snprintf(vb, sizeof(vb), "8");
            else {
                struct rlimit rl; if (getrlimit(lim[k].res, &rl) != 0) continue;
                rlim_t val = usehard ? rl.rlim_max : rl.rlim_cur;
                if (val == RLIM_INFINITY) snprintf(vb, sizeof(vb), "unlimited"); else snprintf(vb, sizeof(vb), "%llu", (unsigned long long)(val / lim[k].scale));
            }
            char oc = lim[k].opt;
            if (oc == 'e' || oc == 'i' || oc == 'n' || oc == 'r' || oc == 'u' || oc == 'x') printf("%-36s(-%c) %s\n", lim[k].label, oc, vb);
            else if (oc == 't') printf("%-27s(%s, -%c) %s\n", lim[k].label, lim[k].unit, oc, vb);
            else if (oc == 'q' || oc == 'R') printf("%-28s (%s, -%c) %s\n", lim[k].label, lim[k].unit, oc, vb);
            else if (oc == 'p') printf("%-24s (%s, -%c) %s\n", lim[k].label, lim[k].unit, oc, vb);
            else printf("%-27s (%s, -%c) %s\n", lim[k].label, lim[k].unit, oc, vb);
        }
        return 0;
    }
    if (!opt) opt = 'f';
    int li = -1; for (int k = 0; lim[k].opt; k++) if (lim[k].opt == opt) { li = k; break; }
    if (li < 0) { sp_err(node->line, "ulimit: -%c: invalid option", opt); return 2; }
    struct rlimit rl; if (getrlimit(lim[li].res, &rl) != 0) { sp_err(node->line, "ulimit: %s: cannot get limit: %s", lim[li].label, strerror(errno)); return 1; }
    int usehard = hard && !soft;
    if (i >= n) {
        rlim_t val = usehard ? rl.rlim_max : rl.rlim_cur;
        if (val == RLIM_INFINITY) printf("unlimited\n"); else printf("%llu\n", (unsigned long long)(val / lim[li].scale));
        return 0;
    }
    const char *arg = v[i]; rlim_t nv;
    if (!strcmp(arg, "unlimited")) nv = RLIM_INFINITY;
    else {
        if (*arg == '-' || *arg == '\0') { sp_err(node->line, "ulimit: %s: invalid number", arg); return 1; }
        char *end = NULL; errno = 0; unsigned long long uv = strtoull(arg, &end, 10);
        if (errno || !end || *end != '\0' || end == arg) { sp_err(node->line, "ulimit: %s: invalid number", arg); return 1; }
        if (lim[li].scale > 1 && uv > (~(unsigned long long)0) / lim[li].scale) { sp_err(node->line, "ulimit: %s: invalid number", arg); return 1; }
        nv = (rlim_t)(uv * lim[li].scale);
    }
    struct rlimit nr = rl;
    if (soft || !hard) nr.rlim_cur = nv;
    if (hard || !soft) nr.rlim_max = nv;
    if (setrlimit(lim[li].res, &nr) != 0) { sp_err(node->line, "ulimit: %s: cannot modify limit: %s", lim[li].label, strerror(errno)); return 1; }
    return 0;
#endif
}
static int sp_do_times(Cmd *node, char **v, int n)
{
    for (int i = 1; i < n; i++) if (v[i][0] == '-' && v[i][1]) { sp_err(node->line, "times: %s: invalid option", v[i]); return 2; }
#ifdef __ANDOC_WINDOWS__
    printf("0m0.000s 0m0.000s\n0m0.000s 0m0.000s\n");
    return 0;
#else
    struct rusage ru_self, ru_child; memset(&ru_self, 0, sizeof(ru_self)); memset(&ru_child, 0, sizeof(ru_child));
    getrusage(RUSAGE_SELF, &ru_self); getrusage(RUSAGE_CHILDREN, &ru_child);
    struct rusage *rus[2] = { &ru_self, &ru_child };
    for (int line = 0; line < 2; line++) {
        for (int col = 0; col < 2; col++) {
            struct timeval tv = col ? rus[line]->ru_stime : rus[line]->ru_utime;
            long sec = (long)tv.tv_sec; long ms = (long)(tv.tv_usec / 1000);
            if (col) putchar(' ');
            printf("%ldm%ld.%03lds", sec / 60, sec % 60, ms);
        }
        putchar('\n');
    }
    return 0;
#endif
}
static const char *sp_sig_primary[32] = { "", "HUP","INT","QUIT","ILL","TRAP","ABRT","BUS","FPE","KILL","USR1","SEGV","USR2","PIPE","ALRM","TERM","STKFLT","CHLD","CONT","STOP","TSTP","TTIN","TTOU","URG","XCPU","XFSZ","VTALRM","PROF","WINCH","IO","PWR","SYS" };
static int sp_sig_num_from_spec(const char *s)
{
    if (!s || !*s) return -1;
    int alldig = 1; for (const char *q = s; *q; q++) if (*q < '0' || *q > '9') { alldig = 0; break; }
    if (alldig) { long n = strtol(s, NULL, 10); return (n >= 0 && n <= 64) ? (int)n : -1; }
    if (!strncasecmp(s, "SIG", 3)) s += 3;
    static const struct { const char *nm; int num; } aliases[] = {
        {"HUP",1},{"INT",2},{"QUIT",3},{"ILL",4},{"TRAP",5},{"ABRT",6},{"IOT",6},{"BUS",7},{"FPE",8},{"KILL",9},{"USR1",10},{"SEGV",11},{"USR2",12},{"PIPE",13},{"ALRM",14},{"TERM",15},{"STKFLT",16},{"CHLD",17},{"CLD",17},{"CONT",18},{"STOP",19},{"TSTP",20},{"TTIN",21},{"TTOU",22},{"URG",23},{"XCPU",24},{"XFSZ",25},{"VTALRM",26},{"PROF",27},{"WINCH",28},{"IO",29},{"POLL",29},{"PWR",30},{"SYS",31},{"UNUSED",31},{NULL,0}
    };
    for (int i = 0; aliases[i].nm; i++) if (!strcasecmp(s, aliases[i].nm)) return aliases[i].num;
    if (!strncasecmp(s, "RTMIN", 5) || !strncasecmp(s, "RTMAX", 5)) {
        int base = !strncasecmp(s, "RTMIN", 5) ? 34 : 64; const char *q = s + 5; int delta = 0;
        if (*q) { if ((*q != '+' && *q != '-') || !q[1] || strspn(q + 1, "0123456789") != strlen(q + 1)) return -1; delta = atoi(q + 1); if (*q == '-') delta = -delta; }
        int r = base + delta; if (r < 1 || r > 64) return -1;
        if ((base == 34 && r < 34 && r > 31) || (base == 64 && r > 63)) { } return r;
    }
    return -1;
}
static int sp_trap_sigspec_valid(const char *s) { return sp_sig_num_from_spec(s) >= 0; }
static void sp_sig_canonical(int n, char *buf, size_t cap)
{
    if (n >= 1 && n <= 31) snprintf(buf, cap, "SIG%s", sp_sig_primary[n]);
    else if (n == 34) snprintf(buf, cap, "SIGRTMIN");
    else if (n > 34 && n < 50) snprintf(buf, cap, "SIGRTMIN+%d", n - 34);
    else if (n == 64) snprintf(buf, cap, "SIGRTMAX");
    else if (n >= 50 && n < 64) snprintf(buf, cap, "SIGRTMAX-%d", 64 - n);
    else snprintf(buf, cap, "%d", n);
}
static void sp_kill_print_table(void)
{
    static const char *sigs[] = { "", "SIGHUP", "SIGINT", "SIGQUIT", "SIGILL", "SIGTRAP", "SIGABRT", "SIGBUS", "SIGFPE", "SIGKILL", "SIGUSR1", "SIGSEGV", "SIGUSR2", "SIGPIPE", "SIGALRM", "SIGTERM", "SIGSTKFLT", "SIGCHLD", "SIGCONT", "SIGSTOP", "SIGTSTP", "SIGTTIN", "SIGTTOU", "SIGURG", "SIGXCPU", "SIGXFSZ", "SIGVTALRM", "SIGPROF", "SIGWINCH", "SIGIO", "SIGPWR", "SIGSYS" };
    int col = 0;
    for (int si = 1; si <= 64; si++) {
        if (si == 32 || si == 33) continue;
        char rt[32]; const char *nm = rt;
        if (si <= 31) nm = sigs[si];
        else if (si == 34) nm = "SIGRTMIN";
        else if (si < 34) nm = "";
        else if (si <= 49) snprintf(rt, sizeof(rt), "SIGRTMIN+%d", si - 34);
        else if (si == 64) nm = "SIGRTMAX";
        else snprintf(rt, sizeof(rt), "SIGRTMAX-%d", 64 - si);
        printf("%2d) %s", si, nm); col++;
        if (si == 64) { putchar('\t'); putchar('\n'); } else if (col % 5 == 0) putchar('\n'); else putchar('\t');
    }
}
static int sp_kill_short_name(int sig, char *buf, size_t cap)
{
    if (sig == 0) { snprintf(buf, cap, "EXIT"); return 1; }
    if (sig < 1 || sig > 64 || sig == 32 || sig == 33) return 0;
    if (sig <= 31) snprintf(buf, cap, "%s", sp_sig_primary[sig]);
    else if (sig == 34) snprintf(buf, cap, "RTMIN");
    else if (sig <= 49) snprintf(buf, cap, "RTMIN+%d", sig - 34);
    else if (sig == 64) snprintf(buf, cap, "RTMAX");
    else snprintf(buf, cap, "RTMAX-%d", 64 - sig);
    return 1;
}
static int sp_kill_list_one(const char *s)
{
    char *end = NULL; errno = 0; long num = strtol(s, &end, 10);
    if (*s && end && *end == 0) {
        if (num > 128) num -= 128;
        char nb[32];
        if (sp_kill_short_name((int)num, nb, sizeof(nb))) { printf("%s\n", nb); return 0; }
        sp_err(0, "kill: %s: invalid signal specification", s); return 1;
    }
    int sn = sp_sig_num_from_spec(s);
    if (sn >= 0) { printf("%d\n", sn); return 0; }
    sp_err(0, "kill: %s: invalid signal specification", s); return 1;
}
static int sp_do_kill(Cmd *node, char **v, int n)
{
    int i = 1, sig = SIGTERM, list = 0;
    while (i < n && v[i][0] == '-' && v[i][1]) {
        if (!strcmp(v[i], "--")) { i++; break; }
        if (!strcmp(v[i], "-l") || !strcmp(v[i], "-L")) { list = 1; i++; break; }
        if (!strcmp(v[i], "-s") || !strcmp(v[i], "-n")) {
            if (i + 1 >= n) { sp_err(node->line, "kill: -%c: option requires an argument", v[i][1]); return 2; }
            int sn = sp_sig_num_from_spec(v[i + 1]);
            if (sn < 0) { sp_err(node->line, "kill: %s: invalid signal specification", v[i + 1]); return 1; }
            sig = sn; i += 2; continue;
        }
        int sn = sp_sig_num_from_spec(v[i] + 1);
        if (sn >= 0) { sig = sn; i++; continue; }
        sp_err(node->line, "kill: %s: invalid signal specification", v[i] + 1); return 1;
    }
    if (list) {
        if (i >= n) { sp_kill_print_table(); return 0; }
        int rc = 0; for (; i < n; i++) if (sp_kill_list_one(v[i]) != 0) rc = 1; return rc;
    }
    if (i >= n) { sp_err(node->line, "kill: usage: kill [-s sigspec | -n signum | -sigspec] pid | jobspec ... or kill -l [sigspec]"); return 2; }
    int rc = 0;
    for (; i < n; i++) {
        char *ep = NULL; long pid = strtol(v[i], &ep, 10);
        if (!*v[i] || !ep || *ep) { sp_err(node->line, "kill: %s: arguments must be process or job IDs", v[i]); rc = 1; continue; }
#ifdef __ANDOC_WINDOWS__
        if (pid == (long)getpid()) {
            if (sig == 0) continue;
            if (sig > 0 && sig < 65) {
                int tsn = sig;
                if (sp_sig_traps[tsn] != NULL) {
                    if (sp_sig_traps[tsn][0] == 0) continue;
                    sp_pending_sig[tsn] = 1; continue;
                }
            }
        }
        sp_err(node->line, "kill: (%ld) - %s", pid, "operation not supported");
        rc = 1;
#else
        if (kill((pid_t)pid, sig) != 0) { sp_err(node->line, "kill: (%ld) - %s", pid, strerror(errno)); rc = 1; }
#endif
    }
    return rc;
}
static int sp_is_shell_keyword(const char *n)
{
    static const char *kw[] = { "if","then","else","elif","fi","case","esac","for","select","while","until","do","done","in","function","time","coproc","{","}","!","[[","]]",NULL };
    for (int i = 0; kw[i]; i++) if (!strcmp(n, kw[i])) return 1;
    return 0;
}
static int builtin(char **v, int n, Cmd *node)
{
    const char *c = v[0]; int rc = 0;
    if (!strcmp(c, "exec")) {
        if (n <= 1) return 0;
        PcBuf xb; memset(&xb, 0, sizeof(xb)); pc_buf_init(&xb);
        for (int i = 1; i < n; i++) {
            if (i > 1) pc_buf_appendc(&xb, ' ');
            pc_buf_appendc(&xb, '\'');
            for (const char *q = v[i]; *q; q++) { if (*q == '\'') { pc_buf_append(&xb, "'\\''", 4); } else pc_buf_appendc(&xb, *q); }
            pc_buf_appendc(&xb, '\'');
        }
        if (xb.s) xb.s[xb.len] = 0;
        Cmd *eroot = NULL; char eerr[256]; int erc = 1;
        if (parse_script(xb.s ? xb.s : "", &eroot, eerr, sizeof(eerr)) == 0) { erc = eval_cmd(eroot); if (sh.exit_req) erc = sh.exit_code; }
        else sp_err(node->line, "exec: %s", eerr);
        if (sh.trap_exit) { free(sh.trap_exit); sh.trap_exit = NULL; }
        sh.exit_req = 1; sh.exit_code = erc; pc_buf_free(&xb); return erc;
    }
    if (!strcmp(c, "builtin")) {
        if (n < 2) return 0; int bi = 1; if (!strcmp(v[1], "--")) bi++;
        if (bi >= n) return 0;
        if (!is_builtin(v[bi])) { sp_err(node->line, "builtin: %s: not a shell builtin", v[bi]); return 1; }
        return builtin(v + bi, n - bi, node);
    }
    if (!strcmp(c, "help")) return sp_do_help(node, v, n);
    if (!strcmp(c, "ulimit")) return sp_do_ulimit(node, v, n);
    if (!strcmp(c, "times")) return sp_do_times(node, v, n);
    if (!strcmp(c, "kill")) return sp_do_kill(node, v, n);
    if (!strcmp(c, "enable")) {
        int allflag = 0, nflag = 0, pflag = 0, sflag = 0, i = 1;
        while (i < n && v[i][0] == '-' && v[i][1]) { if (!strcmp(v[i], "--")) { i++; break; } for (const char *q = v[i] + 1; *q; q++) { if (*q == 'a') allflag = 1; else if (*q == 'n') nflag = 1; else if (*q == 'p') pflag = 1; else if (*q == 's') sflag = 1; else { sp_err(node->line, "enable: -%c: invalid option", *q); return 2; } } i++; }
        if (pflag || sflag) {
            static const char *special[] = { ":", ".", "break", "continue", "eval", "exec", "exit", "export", "readonly", "return", "set", "shift", "source", "times", "trap", "unset", NULL };
            const char *ens[128]; int en = 0;
            for (int k = 0; sp_helps[k].name && en < 128; k++) {
                const char *bn = sp_helps[k].name; if (sp_builtin_is_disabled(bn)) continue;
                if (sflag) { int iss = 0; for (int sj = 0; special[sj]; sj++) if (!strcmp(bn, special[sj])) { iss = 1; break; } if (!iss) continue; }
                ens[en++] = bn;
            }
            qsort(ens, (size_t)en, sizeof(ens[0]), sp_alias_cmp);
            for (int ei = 0; ei < en; ei++) printf("enable %s\n", ens[ei]);
            return 0;
        }
        if (allflag || i >= n) {
            for (int k = 0; sp_helps[k].name; k++) {
                const char *bn = sp_helps[k].name; int dis = sp_builtin_is_disabled(bn);
                if (dis) { if (allflag || nflag) printf("enable -n %s\n", bn); }
                else if (allflag || !nflag) printf("enable %s\n", bn);
            }
            return 0;
        }
        int erc = 0;
        for (; i < n; i++) {
            if (!sp_builtin_known(v[i])) { sp_err(node->line, "enable: %s: not a shell builtin", v[i]); erc = 1; continue; }
            if (nflag) sp_builtin_disable_name(v[i]); else sp_builtin_enable_name(v[i]);
        }
        return erc;
    }
    if (!strcmp(c, ":") || !strcmp(c, "true")) return 0;
    if (!strcmp(c, "false")) return 1;
    if (!strcmp(c, "echo")) {
        int nl = 1, esc = (sp_shopt_opts & (1ULL << 12)) != 0, i = 1;
        while (i < n && v[i][0] == '-' && v[i][1]) {
            int ok = 1; for (char *q = v[i] + 1; *q; q++) if (*q != 'n' && *q != 'e' && *q != 'E') ok = 0;
            if (!ok) break;
            for (char *q = v[i] + 1; *q; q++) { if (*q == 'n') nl = 0; else if (*q == 'e') esc = 1; else esc = 0; }
            i++;
        }
        int first = 1;
        for (; i < n; i++) {
            if (!first) fputc(' ', stdout);
            first = 0;
            if (!esc) { fputs(v[i], stdout); continue; }
            const char *q = v[i];
            while (*q) {
                if (*q != '\\') { fputc(*q++, stdout); continue; }
                q++; if (!*q) break; char e = *q++;
                if (e == 'n') fputc('\n', stdout); else if (e == 't') fputc('\t', stdout); else if (e == 'r') fputc('\r', stdout);
                else if (e == 'a') fputc('\a', stdout); else if (e == 'b') fputc('\b', stdout); else if (e == 'f') fputc('\f', stdout); else if (e == 'v') fputc('\v', stdout); else if (e == 'e' || e == 'E') fputc(27, stdout);
                else if (e == '\\') fputc('\\', stdout); else if (e == 'c') return 0;
                else if (e == 'x') { int val = 0, nn = 0; while (nn < 2 && isxdigit((unsigned char)*q)) { char h = *q++; val = val * 16 + (isdigit((unsigned char)h) ? h - '0' : tolower((unsigned char)h) - 'a' + 10); nn++; } if (nn) fputc(val, stdout); else fputs("\\x", stdout); }
                else if (e == 'u' || e == 'U') { int maxd = e == 'u' ? 4 : 8, val = 0, nn = 0; while (nn < maxd && isxdigit((unsigned char)*q)) { char h = *q++; val = val * 16 + (isdigit((unsigned char)h) ? h - '0' : tolower((unsigned char)h) - 'a' + 10); nn++; } if (nn) { char u8[5]; int un = pc_utf8_encode((unsigned)val, u8); if (un > 0) fwrite(u8, 1, (size_t)un, stdout); } else { fputc('\\', stdout); fputc(e, stdout); } }
                else if (e == '0') { int val = 0, nn = 0; while (nn < 3 && *q >= '0' && *q <= '7') { val = val * 8 + (*q++ - '0'); nn++; } if (nn) fputc(val, stdout); else fputc(0, stdout); }
                else if (e >= '1' && e <= '7') { fputc('\\', stdout); fputc(e, stdout); }
                else { fputc('\\', stdout); fputc(e, stdout); }
            }
        }
        if (nl) fputc('\n', stdout);
        return 0;
    }
    if (!strcmp(c, "printf")) {
        int pi = 1; const char *vname = NULL;
        while (pi < n && v[pi][0] == '-' && v[pi][1]) {
            if (!strcmp(v[pi], "--")) { pi++; break; }
            if (!strcmp(v[pi], "-v")) { if (pi + 1 >= n) { sp_err(node->line, "printf: -v: option requires an argument"); return 2; } vname = v[pi + 1]; pi += 2; continue; }
            if (!strncmp(v[pi], "-v", 2)) { vname = v[pi] + 2; pi++; continue; }
            if (strchr(v[pi], '%') || strchr(v[pi], '\\')) break;
            sp_err(node->line, "printf: %s: invalid option", v[pi]); return 2;
        }
        if (vname) { const char *vn = vname; if (!*vn || !(isalpha((unsigned char)*vn) || *vn == '_')) { sp_err(node->line, "printf: %s: not a valid identifier", vname); return 2; } for (const char *q = vn + 1; *q; q++) if (!isalnum((unsigned char)*q) && *q != '_') { sp_err(node->line, "printf: %s: not a valid identifier", vname); return 2; } }
        if (pi >= n) { sp_err(node->line, "printf: missing format"); return 2; }
        char *capbuf = NULL; size_t caplen = 0; FILE *out = stdout;
        if (vname) { out = open_memstream(&capbuf, &caplen); if (!out) { sp_err(node->line, "printf: cannot capture output"); return 1; } }
        const char *fmt = v[pi]; int ai = pi + 1; int any = 0; int perr = 0; int used_pos = 0;
        do {
            for (const char *q = fmt; *q; q++) {
                if (*q == '\\' && q[1]) {
                    const char *r = q + 1; char pe = *r++;
                    if (pe == 'n') fputc('\n', out); else if (pe == 't') fputc('\t', out); else if (pe == 'r') fputc('\r', out);
                    else if (pe == '\\') fputc('\\', out); else if (pe == 'a') fputc('\a', out); else if (pe == 'b') fputc('\b', out); else if (pe == 'f') fputc('\f', out); else if (pe == 'v') fputc('\v', out); else if (pe == 'e' || pe == 'E') fputc(27, out);
                    else if (pe == 'c') { fputc('\\', out); fputc('c', out); }
                    else if (pe == 'x') { int v = 0, nn = 0; while (nn < 2 && isxdigit((unsigned char)*r)) { char h = *r++; v = v * 16 + (isdigit((unsigned char)h) ? h - '0' : tolower((unsigned char)h) - 'a' + 10); nn++; } if (nn) fputc(v, out); else fputs("\\x", out); }
                    else if (pe == 'u' || pe == 'U') { int md = pe == 'u' ? 4 : 8, v = 0, nn = 0; while (nn < md && isxdigit((unsigned char)*r)) { char h = *r++; v = v * 16 + (isdigit((unsigned char)h) ? h - '0' : tolower((unsigned char)h) - 'a' + 10); nn++; } if (nn) { char u8[5]; int un = pc_utf8_encode((unsigned)v, u8); if (un > 0) fwrite(u8, 1, (size_t)un, out); } else { fputc('\\', out); fputc(pe, out); } }
                    else if (pe >= '0' && pe <= '7') { int v = pe - '0', nn = 1; while (nn < 3 && *r >= '0' && *r <= '7') { v = v * 8 + (*r++ - '0'); nn++; } fputc(v, out); }
                    else { fputc('\\', out); fputc(pe, out); }
                    q = r - 1; continue;
                }
                if (*q != '%') { fputc(*q, out); continue; }
                q++; if (!*q) break;
                if (*q == '%') { fputc('%', out); continue; }
                int posidx = 0;
                if (isdigit((unsigned char)*q)) { const char *dq = q; int dv = 0; while (isdigit((unsigned char)*dq)) { dv = dv * 10 + (*dq - '0'); dq++; } if (*dq == '$' && dv > 0) { perr = 1; sp_err(node->line, "printf: `$': invalid format character"); q = dq + 1; break; } }
                if (*q == '(') {
                    const char *close = strchr(q, ')');
                    if (close && close[1] == 'T') {
                        q++; char dfmt[128]; size_t dl = (size_t)(close - q); if (dl >= sizeof(dfmt)) dl = sizeof(dfmt) - 1; memcpy(dfmt, q, dl); dfmt[dl] = 0;
                        time_t tt = time(NULL); any = 1;
                        if (ai < n) { const char *ta = v[ai++]; char *te = NULL; tt = (time_t)strtoll(ta, &te, 10); if (te == ta || (te && *te)) { perr = 1; sp_err(node->line, "printf: %s: invalid number", ta); } if (tt < 0) tt = time(NULL); }
                        const char *envtz = getenv("TZ"); int had_tz = envtz != NULL; char *old_tz = envtz ? dupstr(envtz) : NULL;
                        Var *tvz = vfind("TZ"); const char *stz = (tvz && tvz->exported && tvz->val) ? tvz->val : NULL;
                        if (stz) setenv("TZ", stz, 1);
#ifdef _WIN32
                        _tzset();
#else
                        tzset();
#endif
                        struct tm tmv; memset(&tmv, 0, sizeof(tmv)); if (localtime_r(&tt, &tmv)) { char dbuf[512]; size_t dn = strftime(dbuf, sizeof(dbuf), dfmt, &tmv); if (dn) fwrite(dbuf, 1, dn, out); }
                        if (stz) {
                            if (had_tz) setenv("TZ", old_tz, 1); else unsetenv("TZ");
#ifdef _WIN32
                            _tzset();
#else
                            tzset();
#endif
                        }
                        free(old_tz);
                        q = close + 1; continue;
                    }
                }
                char flags[32]; int fl = 0; flags[fl++] = '%'; while (*q && strchr("-+ #0", *q) && fl < 24) flags[fl++] = *q++;
                char width[48]; int wl = 0;
                while (*q) {
                    if (*q == '*') {
                        int wv = ai < n ? atoi(v[ai++]) : 0; q++;
                        if (wv < 0) { if (!strchr(flags, '-') && fl < 28) flags[fl++] = '-'; wv = -wv; }
                        int wn = snprintf(width + wl, sizeof(width) - (size_t)wl, "%d", wv); if (wn > 0) wl += wn;
                        break;
                    }
                    if (isdigit((unsigned char)*q) && wl < 40) { width[wl++] = *q++; continue; }
                    break;
                }
                width[wl] = 0;
                if (*q == '.') {
                    q++;
                    if (*q == '*') {
                        int pv = ai < n ? atoi(v[ai++]) : 0; q++;
                        if (pv >= 0 && wl < 32) { int wn = snprintf(width + wl, sizeof(width) - (size_t)wl, ".%d", pv); if (wn > 0) wl += wn; }
                    } else {
                        if (wl < 40) width[wl++] = '.';
                        while (isdigit((unsigned char)*q) && wl < 40) width[wl++] = *q++;
                    }
                }
                width[wl] = 0; flags[fl] = 0;
                while (*q == 'h' || *q == 'l' || *q == 'L' || *q == 'j' || *q == 'z' || *q == 't') { if ((*q == 'h' || *q == 'l') && q[1] == *q) q += 2; else q++; }
                char spec = *q; if (!spec) break;
                const char *arg; int arg_missing = 0; if (posidx > 0) { int avi = pi + posidx; arg = (avi >= 0 && avi < n) ? v[avi] : ""; used_pos = 1; } else if (ai < n) arg = v[ai++]; else { arg = ""; arg_missing = 1; } any = 1; char fmt2[96];
                if (spec == 's') { size_t need = strlen(flags) + strlen(width) + 2; if (need >= sizeof(fmt2)) need = sizeof(fmt2) - 1; snprintf(fmt2, sizeof(fmt2), "%s%ss", flags, width); fprintf(out, fmt2, arg); }
                else if (spec == 'b') {
                    const char *r = arg; PcBuf bb; memset(&bb, 0, sizeof(bb)); pc_buf_init(&bb); int stopall = 0;
                    while (*r) {
                        if (*r != '\\') { pc_buf_appendc(&bb, *r++); continue; }
                        r++; if (!*r) break; char pe = *r++;
                        if (pe == 'n') pc_buf_appendc(&bb, '\n'); else if (pe == 't') pc_buf_appendc(&bb, '\t'); else if (pe == 'r') pc_buf_appendc(&bb, '\r'); else if (pe == 'a') pc_buf_appendc(&bb, '\a'); else if (pe == 'b') pc_buf_appendc(&bb, '\b'); else if (pe == 'f') pc_buf_appendc(&bb, '\f'); else if (pe == 'v') pc_buf_appendc(&bb, '\v'); else if (pe == 'e' || pe == 'E') pc_buf_appendc(&bb, 27);
                        else if (pe == '\\') pc_buf_appendc(&bb, '\\');
                        else if (pe == 'c') { stopall = 1; break; }
                        else if (pe == 'x') { int v = 0, nn = 0; while (nn < 2 && isxdigit((unsigned char)*r)) { char h = *r++; v = v * 16 + (isdigit((unsigned char)h) ? h - '0' : tolower((unsigned char)h) - 'a' + 10); nn++; } if (nn) pc_buf_appendc(&bb, (char)v); else { pc_buf_appendc(&bb, '\\'); pc_buf_appendc(&bb, 'x'); } }
                        else if (pe == 'u' || pe == 'U') { int md = pe == 'u' ? 4 : 8, v = 0, nn = 0; while (nn < md && isxdigit((unsigned char)*r)) { char h = *r++; v = v * 16 + (isdigit((unsigned char)h) ? h - '0' : tolower((unsigned char)h) - 'a' + 10); nn++; } if (nn) { char u8[5]; int un = pc_utf8_encode((unsigned)v, u8); if (un > 0) pc_buf_append(&bb, u8, (size_t)un); } else { pc_buf_appendc(&bb, '\\'); pc_buf_appendc(&bb, pe); } }
                        else if (pe >= '0' && pe <= '7') { int v = pe - '0', nn = 1, md = pe == '0' ? 4 : 3; while (nn < md && *r >= '0' && *r <= '7') { v = v * 8 + (*r++ - '0'); nn++; } pc_buf_appendc(&bb, (char)v); }
                        else { pc_buf_appendc(&bb, '\\'); pc_buf_appendc(&bb, pe); }
                    }
                    long bprec = -1; const char *bdot = strchr(width, '.'); if (bdot) bprec = atol(bdot + 1);
                    if (bprec >= 0 && (size_t)bprec < bb.len) bb.len = (size_t)bprec;
                    long bwid = atol(width); int bleft = strchr(flags, '-') != NULL;
                    long bpad = bwid > (long)bb.len ? bwid - (long)bb.len : 0;
                    if (!bleft) for (long bp = 0; bp < bpad; bp++) fputc(' ', out);
                    if (bb.s && bb.len) fwrite(bb.s, 1, bb.len, out);
                    if (bleft) for (long bp = 0; bp < bpad; bp++) fputc(' ', out);
                    pc_buf_free(&bb);
                    if (stopall) goto printf_done;
                }
                else if (spec == 'd' || spec == 'i') { long long nv = 0; if ((arg[0] == '\'' || arg[0] == '"') && arg[1]) nv = (unsigned char)arg[1]; else { char *ep = NULL; errno = 0; nv = strtoll(arg, &ep, 0); int er = errno; if (!arg_missing && (ep == arg || (ep && *ep))) { perr = 1; sp_err(node->line, "printf: %s: invalid number", arg); } else if (!arg_missing && er == ERANGE) { perr = 1; sp_err(node->line, "printf: %s: Numerical result out of range", arg); } } snprintf(fmt2, sizeof(fmt2), "%s%sll%c", flags, width, spec); fprintf(out, fmt2, nv); }
                else if (spec == 'u' || spec == 'o' || spec == 'x' || spec == 'X') { unsigned long long nv = 0; if ((arg[0] == '\'' || arg[0] == '"') && arg[1]) nv = (unsigned char)arg[1]; else { char *ep = NULL; errno = 0; nv = strtoull(arg, &ep, 0); int er = errno; if (!arg_missing && (ep == arg || (ep && *ep))) { perr = 1; sp_err(node->line, "printf: %s: invalid number", arg); } else if (!arg_missing && er == ERANGE) { perr = 1; sp_err(node->line, "printf: %s: Numerical result out of range", arg); } } snprintf(fmt2, sizeof(fmt2), "%s%sll%c", flags, width, spec); fprintf(out, fmt2, nv); }
                else if (spec == 'c') { snprintf(fmt2, sizeof(fmt2), "%s%sc", flags, width); fprintf(out, fmt2, (arg && *arg) ? *arg : 0); }
                else if (spec == 'f' || spec == 'F' || spec == 'e' || spec == 'E' || spec == 'g' || spec == 'G') { char *ep = NULL; long double nv = strtold(arg, &ep); if (!arg_missing && (ep == arg || (ep && *ep))) { perr = 1; sp_err(node->line, "printf: %s: invalid number", arg); } snprintf(fmt2, sizeof(fmt2), "%s%sL%c", flags, width, spec); fprintf(out, fmt2, nv); }
                else if (spec == 'a' || spec == 'A') { char *ep = NULL; long double nv = strtold(arg, &ep); if (!arg_missing && (ep == arg || (ep && *ep))) { perr = 1; sp_err(node->line, "printf: %s: invalid number", arg); } snprintf(fmt2, sizeof(fmt2), "%s%sL%c", flags, width, spec); fprintf(out, fmt2, nv); }
                else if (spec == 'q') { char *qv = sp_printf_q(arg); snprintf(fmt2, sizeof(fmt2), "%s%ss", flags, width); fprintf(out, fmt2, qv); free(qv); }
                else if (spec == 'Q') {
                    const char *qarg = arg; char *qtrunc = NULL;
                    const char *qdot = strchr(width, '.');
                    if (qdot) {
                        long qprec = atol(qdot + 1);
                        if (qprec >= 0 && (size_t)qprec < strlen(arg)) { qtrunc = (char *)malloc((size_t)qprec + 1); memcpy(qtrunc, arg, (size_t)qprec); qtrunc[qprec] = 0; qarg = qtrunc; }
                    }
                    char *qv = sp_printf_q(qarg); free(qtrunc);
                    char qw[48]; int qi = 0; while (width[qi] && width[qi] != '.' && qi < 47) { qw[qi] = width[qi]; qi++; } qw[qi] = 0; snprintf(fmt2, sizeof(fmt2), "%s%ss", flags, qw); fprintf(out, fmt2, qv); free(qv);
                }
                else { perr = 1; sp_err(node->line, "printf: `%c': invalid format character", spec); goto printf_done; }
            }
        } while (any && ai < n && !used_pos);
        goto printf_done;
            printf_done:
        if (vname) { fclose(out); var_set(vname, capbuf ? capbuf : "", 0); free(capbuf); }
        return perr ? 1 : 0;
    }
    if (!strcmp(c, "pwd")) { int pfi = 1, physical = 0; while (pfi < n && v[pfi][0] == '-' && v[pfi][1]) { if (!strcmp(v[pfi], "--")) { pfi++; break; } for (const char *q = v[pfi] + 1; *q; q++) { if (*q == 'P') physical = 1; else if (*q == 'L') physical = 0; else { sp_err(node->line, "pwd: -%c: invalid option", *q); return 2; } } pfi++; } if (!physical && sp_pwd_logical_valid()) { printf("%s\n", var_get("PWD")); return 0; } char b[1200]; if (getcwd(b, sizeof(b))) printf("%s\n", b); else return 1; return 0; }
    if (!strcmp(c, "cd")) return do_cd(v, n);
    if (!strcmp(c, "test")) return do_test(v + 1, n - 1);
    if (!strcmp(c, "[")) return do_test(v, n);
    if (!strcmp(c, "export")) {
        int noexp = 0, funcs = 0, pf = 0, i = 1;
        while (i < n && v[i][0] == '-' && v[i][1]) {
            if (!strcmp(v[i], "--")) { i++; break; }
            for (const char *q = v[i] + 1; *q; q++) {
                if (*q == 'n') noexp = 1;
                else if (*q == 'f') funcs = 1;
                else if (*q == 'p') pf = 1;
                else { sp_err(node->line, "export: -%c: invalid option", *q); return 2; }
            }
            i++;
        }
        if (i >= n && funcs) { if (!noexp) return sp_list_exported_funcs(); return 0; }
        if (i >= n && pf && !funcs && !noexp) { sp_list_exported(); return 0; }
        if (i >= n && !funcs && !noexp) { sp_list_exported(); return 0; }
        int rc = 0;
        for (; i < n; i++) {
            if (funcs) { Func *ff = sp_find_func(v[i]); if (!ff) { sp_err(node->line, "export: %s: not a function", v[i]); rc = 1; } else ff->exported = noexp ? 0 : 1; continue; }
            char *eq = strchr(v[i], '=');
            size_t xnl = eq ? (size_t)(eq - v[i]) : strlen(v[i]); int xok = xnl > 0 && (isalpha((unsigned char)v[i][0]) || v[i][0] == '_');
            for (size_t xk = 1; xok && xk < xnl; xk++) if (!isalnum((unsigned char)v[i][xk]) && v[i][xk] != '_') xok = 0;
            if (!xok) { sp_err(node->line, "export: `%s': not a valid identifier", v[i]); rc = 1; continue; }
            const char *etn = sp_is_ref(v[i]) ? sp_ref_resolve(v[i]) : v[i];
            if (noexp) { Var *va = vfind(etn); if (va) va->exported = 0; unsetenv(etn); continue; }
            if (eq) { char *nm = strndup(v[i], (size_t)(eq - v[i])); var_set(nm, eq + 1, 1); free(nm); }
            else { Var *va = vfind(etn); if (va) va->exported = 1; else { char *cv = dupstr(""); var_set(etn, cv, 1); free(cv); } }
        }
        return rc;
    }
    if (!strcmp(c, "unset")) {
        int funcs = 0, ref_only = 0, varsflag = 0, i = 1;
        while (i < n && v[i][0] == '-' && v[i][1]) {
            if (!strcmp(v[i], "--")) { i++; break; }
            for (const char *q = v[i] + 1; *q; q++) {
                if (*q == 'f') funcs = 1;
                else if (*q == 'n') ref_only = 1;
                else if (*q == 'v') varsflag = 1;
                else { sp_err(node->line, "unset: unsupported option %s", v[i]); return 2; }
            }
            i++;
        }
        if (funcs && varsflag) { sp_err(node->line, "unset: cannot simultaneously unset a function and a variable"); return 1; }
        int rc = 0;
        for (; i < n; i++) {
            if (funcs) { if (sp_is_ro_func(v[i])) { sp_err(node->line, "unset: %s: cannot unset: readonly function", v[i]); rc = 1; continue; } Func **fp = &sh.funcs; while (*fp) { Func *ff = *fp; if (!strcmp(ff->name, v[i])) { *fp = ff->next; free(ff->name); free(ff); } else fp = &ff->next; } continue; }
            if (ref_only) { if (sp_is_ref(v[i])) { var_unset(v[i]); sp_unmark_ref(v[i]); sp_unmark_integer(v[i]); sp_unmark_upper(v[i]); sp_unmark_lower(v[i]); } continue; }
            { const char *lb = strchr(v[i], '['); size_t vl0 = strlen(v[i]); if (lb && lb > v[i] && v[i][vl0 - 1] == ']') { char an[128]; size_t al = (size_t)(lb - v[i]); if (al < sizeof(an)) { memcpy(an, lb - al, al); an[al] = 0; char *sub = (char *)malloc(vl0 - al - 2 + 1); memcpy(sub, lb + 1, vl0 - al - 2); sub[vl0 - al - 2] = 0; Var *av = vfind(an); if (av && av->is_array) { int ib = 0; long long ix = sp_arr_index(av, sub, &ib); if (!ib) sp_arr_remove(av, ix); } free(sub); continue; } } }
            const char *tgt = sp_is_ref(v[i]) ? sp_ref_resolve(v[i]) : v[i];
            if (sp_is_readonly(tgt)) { sp_err(node->line, "unset: %s: cannot unset: readonly variable", tgt); rc = 1; continue; }
            if (!(sp_shopt_opts & (1ULL << 51))) {
                Local *lo = NULL;
                for (Local *lc = sh.locals; lc; lc = lc->next) if (!lc->canceled && lc->scope != sp_local_cur_scope && !strcmp(lc->name, tgt)) { lo = lc; break; }
                if (lo) {
                    lo->canceled = 1;
                    sp_unmark_readonly(tgt); sp_unmark_upper(tgt); sp_unmark_lower(tgt); sp_unmark_ref(tgt); sp_unmark_integer(tgt);
                    if (lo->had) { var_set(tgt, lo->val ? lo->val : "", 0); Var *lv = vfind(tgt); if (lv) { lv->exported = lo->had_exp; if (lo->had_exp) setenv(tgt, lo->val ? lo->val : "", 1); else unsetenv(tgt); } }
                    else { var_unset(tgt); unsetenv(tgt); }
                    if (lo->had_int) sp_mark_integer(tgt);
                    if (lo->had_u) sp_mark_upper(tgt);
                    if (lo->had_l) sp_mark_lower(tgt);
                    if (lo->had_ref) sp_mark_ref(tgt);
                    if (lo->had_ro) sp_mark_readonly(tgt);
                    continue;
                }
            }
            var_unset(tgt); sp_unmark_integer(tgt); sp_unmark_upper(tgt); sp_unmark_lower(tgt);
            if (tgt != v[i] || sp_is_ref(v[i])) { var_unset(v[i]); sp_unmark_ref(v[i]); sp_unmark_integer(v[i]); sp_unmark_upper(v[i]); sp_unmark_lower(v[i]); }
        }
        return rc;
    }
    if (!strcmp(c, "shift")) { int si = 1; if (si < n && !strcmp(v[si], "--")) si++; long long k = 1; if (si < n) { char *se = NULL; errno = 0; k = strtoll(v[si], &se, 10); if (se == v[si] || (se && *se) || errno == ERANGE) { sp_err(node->line, "shift: %s: numeric argument required", v[si]); return 2; } } if (k < 0) { sp_err(node->line, "shift: %s: shift count out of range", si < n ? v[si] : "1"); return 1; } if (k > sh.nargs) return 1; sh.args += (int)k; sh.nargs -= (int)k; return 0; }
    if (!strcmp(c, "exit")) { int xi = 1; if (xi < n && !strcmp(v[xi], "--")) xi++; int xc; if (xi < n) { char *xe = NULL; errno = 0; long long xv = strtoll(v[xi], &xe, 10); if (xe == v[xi] || (xe && *xe) || errno == ERANGE) { sp_err(node->line, "exit: %s: numeric argument required", v[xi]); return 2; } xc = (int)(((xv % 256) + 256) % 256); } else xc = sh.status & 255; sh.exit_code = xc; sh.exit_req = 1; return xc; }
    if (!strcmp(c, "set")) {
        int sawdd = 0, i = 1;
        while (i < n) {
            const char *o = v[i]; if (o[0] != '-' && o[0] != '+') break; int on = o[0] == '-';
            if (!strcmp(o, "--")) { i++; sawdd = 1; break; }
            for (const char *q = o + 1; *q; q++) {
                if (*q == 'o') {
                    const char *name = NULL;
                    if (q[1]) name = q + 1; else if (i + 1 < n) name = v[++i];
                    if (!name) {
                        for (int oi = 0; sp_set_names[oi]; oi++) { int oval = sp_set_is_enabled(oi); if (on) printf("%-15s\t%s\n", sp_set_names[oi], oval ? "on" : "off"); else printf("set %co %s\n", oval ? '-' : '+', sp_set_names[oi]); }
                        q += strlen(q) - 1; continue;
                    }
                    int oi = -1; for (int k = 0; sp_set_names[k]; k++) if (!strcmp(sp_set_names[k], name)) { oi = k; break; }
                    if (oi < 0) { sp_err(node->line, "set: %s: invalid option name", name); return 2; }
                    sp_set_enable(oi, on); q += strlen(q) - 1; continue;
                }
                int si = sp_set_flag_index(*q);
                if (si < 0) { sp_err(node->line, "set: unsupported option -%c", *q); return 2; }
                sp_set_enable(si, on);
            }
            i++;
        }
        if (i < n) { int m = n - i; char **na = malloc(sizeof(char *) * (size_t)(m > 0 ? m : 1)); for (int k = 0; k < m; k++) na[k] = dupstr(v[i + k]); sh.args = na; sh.nargs = m; }
        else if (sawdd) { sh.args = NULL; sh.nargs = 0; }
        return 0;
    }
    if (!strcmp(c, "read")) return sp_do_read(node, v, n);
    if (!strcmp(c, "eval")) { PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); for (int i = 1; i < n; i++) { if (i > 1) pc_buf_appendc(&b, ' '); pc_buf_append(&b, v[i], strlen(v[i])); } Cmd *root = NULL; char err[400]; if (parse_script(b.s ? b.s : "", &root, err, sizeof(err)) != 0) { sp_err(node->line, "%s", err); pc_buf_free(&b); return 2; } pc_buf_free(&b); return eval_cmd(root); }
    if (!strcmp(c, "source") || !strcmp(c, ".")) {
        if (n < 2) { sp_err(node->line, "%s: filename argument required", c); return 2; }
        FILE *sf = NULL;
        if (!strchr(v[1], '/') && !strchr(v[1], '\\') && (sp_shopt_opts & (1ULL << 11))) {
            const char *spath = var_get("PATH"); if (!spath) spath = getenv("PATH"); if (!spath) spath = "";
            const char *sseps = strchr(spath, ';') ? ";" : ":"; const char *sp = spath;
            while (*sp) {
                const char *se = sp; while (*se && !strchr(sseps, *se)) se++;
                size_t sdl = (size_t)(se - sp); char scand[1400];
                if (sdl == 0) snprintf(scand, sizeof(scand), "./%s", v[1]); else snprintf(scand, sizeof(scand), "%.*s/%s", (int)sdl, sp, v[1]);
                for (char *sq = scand; *sq; sq++) if (*sq == '\\') *sq = '/';
                FILE *tf = fopen(scand, "rb"); if (tf) { sf = tf; break; }
                sp = *se ? se + 1 : se;
            }
        }
        if (!sf) sf = fopen(v[1], "rb");
        if (!sf) { sp_err(node->line, "%s: %s", v[1], strerror(errno)); return 1; }
        PcBuf sb; memset(&sb, 0, sizeof(sb)); pc_buf_init(&sb); char rb[4096]; size_t rn;
        while ((rn = fread(rb, 1, sizeof(rb), sf)) > 0) pc_buf_append(&sb, rb, rn); fclose(sf);
        char *sa0 = sh.arg0; char **sargs = sh.args; int snargs = sh.nargs; char **newargs = NULL;
        if (n > 2) { newargs = malloc(sizeof(char *) * (size_t)(n - 2)); for (int k = 0; k < n - 2; k++) newargs[k] = dupstr(v[2 + k]); sh.args = newargs; sh.nargs = n - 2; }
        Cmd *sr = NULL; char serr[400]; int src_rc = 0;
        if (parse_script(sb.s ? sb.s : "", &sr, serr, sizeof(serr)) != 0) { sp_err(node->line, "%s", serr); src_rc = 2; }
        else { int saved_ret = sh.ret_flag, saved_retc = sh.ret_code; sh.ret_flag = 0; sp_source_depth++; src_rc = eval_cmd(sr); sp_source_depth--; if (sh.ret_flag) { src_rc = sh.ret_code; sh.ret_flag = 0; } if (sh.exit_req) src_rc = sh.exit_code; sh.ret_flag = saved_ret; sh.ret_code = saved_retc; }
        if (newargs) { for (int k = 0; k < n - 2; k++) free(newargs[k]); free(newargs); }
        sh.arg0 = sa0; sh.args = sargs; sh.nargs = snargs; pc_buf_free(&sb); return src_rc;
    }
    if (!strcmp(c, "command")) {
        int verbose = 0, lookup = 0, i = 1, pflag = 0;
        while (i < n && v[i][0] == '-' && v[i][1]) {
            if (!strcmp(v[i], "--")) { i++; break; }
            int okc = 1;
            for (const char *q = v[i] + 1; *q; q++) {
                if (*q == 'p') pflag = 1;
                else if (*q == 'v') { lookup = 1; verbose = 0; }
                else if (*q == 'V') { lookup = 1; verbose = 1; }
                else { okc = 0; break; }
            }
            if (!okc) { sp_err(node->line, "command: %s: invalid option", v[i]); return 2; }
            i++;
        }
        if (!lookup) return 0;
        if (pflag) sp_default_path_depth++;
        int anyfound = 0, nchecked = 0;
        for (; i < n; i++) {
            char b[1200]; nchecked++;
            if (sp_find_func(v[i])) { anyfound = 1; if (verbose) { printf("%s is a function\n", v[i]); sp_print_func_def(sp_find_func(v[i])); } else printf("%s\n", v[i]); }
            else if (is_builtin(v[i])) { anyfound = 1; if (verbose) printf("%s is a shell builtin\n", v[i]); else printf("%s\n", v[i]); }
            else if (sp_hash_lookup(v[i], b, sizeof(b))) { anyfound = 1; if (verbose) printf("%s is hashed (%s)\n", v[i], b); else printf("%s\n", b); }
            else if (which_file(v[i], b, sizeof(b))) { anyfound = 1; if (verbose) printf("%s is %s\n", v[i], b); else printf("%s\n", b); }
            else if (is_applet(v[i]) && prettybox_path()) { anyfound = 1; if (verbose) printf("%s is a prettybox applet\n", v[i]); else printf("%s\n", v[i]); }
            else { if (verbose) sp_err(node->line, "command: %s: not found", v[i]); }
        }
        if (pflag) sp_default_path_depth--;
        return nchecked == 0 ? 0 : (anyfound ? 0 : 1);
    }
    if (!strcmp(c, "type")) {
        int tflag = 0, pflag = 0, aflag = 0, pforce = 0, fflag = 0, i = 1;
        while (i < n && v[i][0] == '-' && v[i][1]) {
            if (!strcmp(v[i], "--")) { i++; break; }
            for (const char *q = v[i] + 1; *q; q++) {
                if (*q == 't') tflag = 1;
                else if (*q == 'p') pflag = 1;
                else if (*q == 'a') aflag = 1;
                else if (*q == 'P') { pflag = 1; pforce = 1; }
                else if (*q == 'f') fflag = 1;
                else { sp_err(node->line, "type: -%c: invalid option", *q); return 2; }
            }
            i++;
        }
        for (; i < n; i++) {
            char b[1200]; int found = 0;
            if (!pforce && sp_is_shell_keyword(v[i])) {
                found = 1;
                if (tflag) printf("keyword\n");
                else if (!pflag) printf("%s is a shell keyword\n", v[i]);
                continue;
            }
            if (!pforce && !fflag && sp_find_func(v[i])) {
                found = 1;
                if (tflag) printf("function\n");
                else if (!pflag) { printf("%s is a function\n", v[i]); if (!aflag) sp_print_func_def(sp_find_func(v[i])); }
                if (!aflag) continue;
            }
            if (!pforce && is_builtin(v[i])) {
                found = 1;
                if (tflag) printf("builtin\n");
                else if (!pflag) printf("%s is a shell builtin\n", v[i]);
                if (!aflag) continue;
            }
            int tyhashed = aflag ? 0 : sp_hash_lookup(v[i], b, sizeof(b));
            if (tyhashed) {
                found = 1;
                if (tflag) printf("file\n"); else if (pflag) printf("%s\n", b); else printf("%s is hashed (%s)\n", v[i], b);
                if (!aflag) continue;
            }
            if (aflag) {
                int pathcount = 0;
                if (!strchr(v[i], '/')) {
                    struct stat st; char cand[1400]; const char *path = var_get("PATH"); if (!path) path = getenv("PATH"); if (!path) path = "";
                    const char *seps = strchr(path, ';') ? ";" : ":"; const char *pp = path;
                    while (*pp) {
                        const char *pe = pp; while (*pe && !strchr(seps, *pe)) pe++;
                        size_t dl = (size_t)(pe - pp);
                        int hit = 0;
                        if (!strchr(v[i], '.')) { snprintf(cand, sizeof(cand), "%.*s/%s.exe", dl ? (int)dl : 1, dl ? pp : ".", v[i]); for (char *cq = cand; *cq; cq++) if (*cq == '\\') *cq = '/'; if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) hit = 1; }
                        if (!hit) { if (dl == 0) snprintf(cand, sizeof(cand), "./%s", v[i]); else snprintf(cand, sizeof(cand), "%.*s/%s", (int)dl, pp, v[i]); for (char *cq = cand; *cq; cq++) if (*cq == '\\') *cq = '/'; if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) hit = 1; }
                        if (hit) { pathcount++; found = 1; if (tflag) printf("file\n"); else if (pflag) printf("%s\n", cand); else printf("%s is %s\n", v[i], cand); }
                        pp = *pe ? pe + 1 : pe;
                    }
                } else if (which_file(v[i], b, sizeof(b))) { pathcount++; found = 1; if (tflag) printf("file\n"); else if (pflag) printf("%s\n", b); else printf("%s is %s\n", v[i], b); }
                if (pathcount > 0) continue;
            } else if (!tyhashed && which_file(v[i], b, sizeof(b))) {
                found = 1;
                if (tflag) printf("file\n"); else if (pflag) printf("%s\n", b); else printf("%s is %s\n", v[i], b);
                if (!aflag) continue;
            }
            if (is_applet(v[i]) && prettybox_path()) {
                found = 1;
                if (tflag) printf("file\n");
                else if (pflag) printf("%s\n", prettybox_path());
                else printf("%s is a prettybox applet\n", v[i]);
                if (!aflag) continue;
            }
            if (!found) { if (!tflag && !pflag) sp_err(node->line, "type: %s: not found", v[i]); rc = 1; }
        }
        return rc;
    }
    if (!strcmp(c, "pushd") || !strcmp(c, "popd") || !strcmp(c, "dirs")) return sp_do_dir_builtin(node, v, n, c);
    if (!strcmp(c, "hash")) return sp_do_hash(node, v, n);
    if (!strcmp(c, "jobs")) return 0;
    if (!strcmp(c, "declare") || !strcmp(c, "typeset") || !strcmp(c, "readonly")) return sp_do_decl(node, v, n, !strcmp(c, "readonly"));
    if (!strcmp(c, "alias")) {
        int rc = 0, ai = 1;
        while (ai < n && v[ai][0] == '-' && v[ai][1]) {
            if (!strcmp(v[ai], "--")) { ai++; break; }
            for (const char *q = v[ai] + 1; *q; q++) if (*q != 'p') { sp_err(node->line, "alias: -%c: invalid option", *q); sp_err(node->line, "alias: usage: alias [-p] [name[=value] ... ]"); return 2; }
            ai++;
        }
        if (ai >= n) { sp_alias_list(); return 0; }
        for (int i = ai; i < n; i++) {
            const char *arg = v[i]; const char *eq = strchr(arg, '=');
            if (eq) {
                int ok = eq > arg;
                for (const char *q = arg; ok && q < eq; q++) {
                    unsigned char uc = (unsigned char)*q;
                    if (uc <= 0x20 || uc == 0x7f || strchr("/$`'\"\\;&|()<>", *q)) ok = 0;
                }
                if (!ok) { sp_err(node->line, "alias: %s: invalid alias name", arg); rc = 1; continue; }
                size_t nl = (size_t)(eq - arg); char *nm = (char *)malloc(nl + 1); memcpy(nm, arg, nl); nm[nl] = 0;
                sp_alias_set(nm, eq + 1); free(nm);
            } else {
                SpAlias *a = sp_alias_find(arg);
                if (!a) { sp_err(node->line, "alias: %s: not found", arg); rc = 1; }
                else sp_alias_print(a);
            }
        }
        return rc;
    }
    if (!strcmp(c, "unalias")) {
        if (n < 2) { sp_err(node->line, "unalias: usage: unalias [-a] name [name ...]"); return 2; }
        int all = 0, ui = 1;
        while (ui < n && v[ui][0] == '-' && v[ui][1]) {
            if (!strcmp(v[ui], "--")) { ui++; break; }
            for (const char *q = v[ui] + 1; *q; q++) {
                if (*q == 'a') all = 1;
                else { sp_err(node->line, "unalias: -%c: invalid option", *q); sp_err(node->line, "unalias: usage: unalias [-a] name [name ...]"); return 2; }
            }
            ui++;
        }
        if (all) { while (sp_aliases) sp_alias_unset(sp_aliases->name); return 0; }
        if (ui >= n) { sp_err(node->line, "unalias: usage: unalias [-a] name [name ...]"); return 2; }
        int rc = 0;
        for (int i = ui; i < n; i++) if (!sp_alias_unset(v[i])) { sp_err(node->line, "unalias: %s: not found", v[i]); rc = 1; }
        return rc;
    }
    if (!strcmp(c, "getopts")) {
        int gi = 1;
        while (gi < n && v[gi][0] == '-' && v[gi][1]) {
            if (!strcmp(v[gi], "--")) { gi++; break; }
            sp_err(node->line, "getopts: %s: invalid option", v[gi]);
            sp_err(node->line, "getopts: usage: getopts optstring name [arg ...]");
            return 2;
        }
        if (n - gi < 2) { sp_err(node->line, "getopts: usage: getopts optstring name [arg ...]"); return 2; }
        const char *optstr = v[gi], *name = v[gi + 1];
        int silent = optstr[0] == ':';
        const char *ois = var_get("OPTIND"); int optind = ois ? atoi(ois) : 1; if (optind < 1) optind = 1;
        if (optind != sp_getopts_last) sp_getopts_pos = 1;
        int argc = 0; char **argv = NULL;
        if (n > gi + 2) { argc = n - gi - 2; argv = v + gi + 2; } else { argc = sh.nargs; argv = sh.args; }
        if (optind > argc) optind = argc + 1;
        for (;;) {
            if (optind > argc) {
                var_set(name, "?", 0); var_unset("OPTARG"); sp_getopts_set(optind); sp_getopts_pos = 1; return 1;
            }
            const char *word = argv[optind - 1];
            if (!word || sp_getopts_pos == 1) {
                if (!word || word[0] != '-' || word[1] == '\0') { var_set(name, "?", 0); var_unset("OPTARG"); sp_getopts_set(optind); sp_getopts_pos = 1; return 1; }
                if (!strcmp(word, "--")) { optind++; var_set(name, "?", 0); var_unset("OPTARG"); sp_getopts_set(optind); sp_getopts_pos = 1; return 1; }
            }
            int cidx = sp_getopts_pos;
            char optc = word[cidx];
            if (!optc) { optind++; sp_getopts_pos = 1; continue; }
            const char *search = optstr + (silent ? 1 : 0);
            const char *found = (optc == ':') ? NULL : strchr(search, optc);
            int req = found && found[1] == ':';
            int after = cidx + 1;
            char ob[2] = { optc, 0 };
            if (req) {
                const char *argval = NULL;
                if (word[after] != '\0') { argval = word + after; optind++; sp_getopts_pos = 1; }
                else if (optind < argc) { argval = argv[optind]; optind += 2; sp_getopts_pos = 1; }
                else {
                    if (silent) { var_set(name, ":", 0); var_set("OPTARG", ob, 0); }
                    else { sp_err(node->line, "getopts: option requires an argument -- %c", optc); var_set(name, "?", 0); var_unset("OPTARG"); }
                    optind++; sp_getopts_set(optind); sp_getopts_pos = 1; return 0;
                }
                var_set(name, ob, 0); var_set("OPTARG", argval, 0); sp_getopts_set(optind); return 0;
            }
            if (word[after] == '\0') { optind++; sp_getopts_pos = 1; } else sp_getopts_pos = after;
            if (found) { var_set(name, ob, 0); var_unset("OPTARG"); sp_getopts_set(optind); return 0; }
            var_unset("OPTARG");
            if (silent) { var_set(name, "?", 0); var_set("OPTARG", ob, 0); }
            else { sp_err(node->line, "getopts: illegal option -- %c", optc); var_set(name, "?", 0); }
            sp_getopts_set(optind); return 0;
        }
    }
    if (!strcmp(c, "let")) {
        if (n < 2) return 1; long long last = 0;
        for (int i = 1; i < n; i++) { int bad = 0; last = arith(v[i], &bad); if (bad) { if (sh.exit_req && sh.exit_code == 127) return 127; if (sp_ar_detail[0]) sp_err(node->line, "let: %s", sp_ar_detail); else sp_err(node->line, "let: %s: arithmetic syntax or division error", v[i]); return 1; } }
        return last ? 0 : 1;
    }
    if (!strcmp(c, "trap")) {
        if (n == 1) {
            sp_trap_print(sh.trap_exit, "EXIT");
            for (int sn = 1; sn <= 64; sn++) if (sp_sig_traps[sn]) { char cb[32]; sp_sig_canonical(sn, cb, sizeof(cb)); sp_trap_print(sp_sig_traps[sn], cb); }
            if (sp_trap_debug) sp_trap_print(sp_trap_debug, "DEBUG");
            sp_trap_print(sh.trap_err, "ERR"); sp_trap_print(sh.trap_ret, "RETURN");
            return 0;
        }
        int t_lp = 0, t_pp = 0, ti = 1;
        while (ti < n && v[ti][0] == '-' && v[ti][1]) {
            if (!strcmp(v[ti], "--")) { ti++; break; }
            for (const char *tq = v[ti] + 1; *tq; tq++) {
                if (*tq == 'l') t_lp = 1;
                else if (*tq == 'p') t_pp = 1;
                else { sp_err(node->line, "trap: -%c: invalid option", *tq); sp_err(node->line, "trap: usage: trap [-lp] [[arg] signal_spec ...]"); return 2; }
            }
            ti++;
        }
        if (t_lp) {
            static const char *sigs[] = { "", "SIGHUP", "SIGINT", "SIGQUIT", "SIGILL", "SIGTRAP", "SIGABRT", "SIGBUS", "SIGFPE", "SIGKILL", "SIGUSR1", "SIGSEGV", "SIGUSR2", "SIGPIPE", "SIGALRM", "SIGTERM", "SIGSTKFLT", "SIGCHLD", "SIGCONT", "SIGSTOP", "SIGTSTP", "SIGTTIN", "SIGTTOU", "SIGURG", "SIGXCPU", "SIGXFSZ", "SIGVTALRM", "SIGPROF", "SIGWINCH", "SIGIO", "SIGPWR", "SIGSYS" };
            int col = 0;
            for (int si = 1; si <= 64; si++) {
                if (si == 32 || si == 33) continue;
                char rt[32]; const char *nm = rt;
                if (si <= 31) nm = sigs[si];
                else if (si == 34) nm = "SIGRTMIN";
                else if (si < 34) nm = "";
                else if (si <= 49) { snprintf(rt, sizeof(rt), "SIGRTMIN+%d", si - 34); }
                else if (si == 64) nm = "SIGRTMAX";
                else snprintf(rt, sizeof(rt), "SIGRTMAX-%d", 64 - si);
                printf("%2d) %s", si, nm); col++;
                if (si == 64) { putchar('\t'); putchar('\n'); } else if (col % 5 == 0) putchar('\n'); else putchar('\t');
            }
            return 0;
        }
        if (t_pp) {
            int rc = 0;
            if (ti >= n) {
                sp_trap_print(sh.trap_exit, "EXIT");
                for (int sn = 1; sn <= 64; sn++) if (sp_sig_traps[sn]) { char cb[32]; sp_sig_canonical(sn, cb, sizeof(cb)); sp_trap_print(sp_sig_traps[sn], cb); }
                if (sp_trap_debug) sp_trap_print(sp_trap_debug, "DEBUG");
                sp_trap_print(sh.trap_err, "ERR"); sp_trap_print(sh.trap_ret, "RETURN");
                return 0;
            }
            for (int i = ti; i < n; i++) {
                if (!strcmp(v[i], "EXIT") || !strcmp(v[i], "0")) sp_trap_print(sh.trap_exit, "EXIT");
                else if (!strcmp(v[i], "ERR")) sp_trap_print(sh.trap_err, "ERR");
                else if (!strcmp(v[i], "RETURN")) sp_trap_print(sh.trap_ret, "RETURN");
                else if (!strcmp(v[i], "DEBUG")) sp_trap_print(sp_trap_debug, "DEBUG");
                else { int sn = sp_sig_num_from_spec(v[i]); if (sn > 0) { if (sp_sig_traps[sn]) { char cb[32]; sp_sig_canonical(sn, cb, sizeof(cb)); sp_trap_print(sp_sig_traps[sn], cb); } } else { sp_err(node->line, "trap: %s: invalid signal specification", v[i]); rc = 1; } }
            }
            return rc;
        }
        int ai = ti;
        if (ai + 1 >= n) { sp_err(node->line, "trap: usage: trap [-lp] [[arg] signal_spec ...]"); return 2; }
        const char *action = v[ai];
        int isreset = !strcmp(action, "-");
        int trc = 0;
        for (int tj = ai + 1; tj < n; tj++) {
            const char *tgt = v[tj]; if (!strcmp(tgt, "0")) tgt = "EXIT";
            char **slot = NULL;
            if (!strcmp(tgt, "EXIT")) slot = &sh.trap_exit; else if (!strcmp(tgt, "ERR")) slot = &sh.trap_err; else if (!strcmp(tgt, "RETURN")) slot = &sh.trap_ret;
            if (!strcmp(tgt, "DEBUG")) {
                free(sp_trap_debug); sp_trap_debug = NULL;
                if (!isreset && action) sp_trap_debug = dupstr(action);
            } else if (slot) {
                free(*slot); *slot = NULL;
                if (!isreset && action) *slot = dupstr(action);
                if (slot == &sh.trap_ret && !isreset && action && action[0] && sh.func_depth > 0) {
                    for (int rd = 1; rd <= sh.func_depth && rd < 128; rd++) sp_ret_frame_armed[rd] = 1;
                }
            } else { int sn = sp_sig_num_from_spec(tgt); if (sn > 0) { free(sp_sig_traps[sn]); sp_sig_traps[sn] = NULL; if (!isreset && action) sp_sig_traps[sn] = dupstr(action); sp_sig_install(sn, sp_sig_traps[sn]); } else { sp_err(node->line, "trap: %s: invalid signal specification", tgt); trc = 1; } }
        }
        return trc;
    }
    if (!strcmp(c, "break") || !strcmp(c, "continue")) {
        int bi = 1; if (bi < n && !strcmp(v[bi], "--")) bi++;
        if (sh.loop_depth <= 0) { sp_err(node->line, "%s: only meaningful in a `for', `while', or `until' loop", c); return 0; }
        int lvl = 1;
        if (bi < n) {
            char *endp = NULL; errno = 0; long long lv = strtoll(v[bi], &endp, 10);
            if (endp == v[bi] || (endp && *endp) || errno == ERANGE) { sp_err(node->line, "%s: %s: numeric argument required", c, v[bi]); sh.exit_req = 1; sh.exit_code = 2; return 2; }
            if (lv < 1) { sp_err(node->line, "%s: %s: loop count out of range", c, v[bi]); sh.brk = 1; return 1; }
            lvl = lv > sh.loop_depth ? sh.loop_depth : (int)lv;
        }
        if (!strcmp(c, "break")) sh.brk = lvl; else sh.cont = lvl;
        return 0;
    }
    if (!strcmp(c, "return")) { if (sh.func_depth <= 0 && sp_source_depth <= 0) { sp_err(node->line, "return: can only `return' from a function or sourced script"); return 2; } int rv; int ri = 1; if (ri < n && !strcmp(v[ri], "--")) ri++; if (ri < n) { char *re = NULL; errno = 0; long long rlong = strtoll(v[ri], &re, 10); if (re == v[ri] || (re && *re) || errno == ERANGE) { sp_err(node->line, "return: %s: numeric argument required", v[ri]); rv = 2; } else rv = (int)(((rlong % 256) + 256) % 256); } else rv = sh.status & 255; sp_return_prev_status = sh.status & 255; sh.ret_code = rv; sh.ret_flag = 1; return rv; }
    if (!strcmp(c, "local")) {
        if (sh.func_depth <= 0) { sp_err(node->line, "local: can only be used in a function"); return 1; }
        int l_int = 0, l_ro = 0, l_x = 0, l_u = 0, l_l = 0, l_n = 0, l_p = 0, l_g = 0, l_arr = 0, li = 1;
        while (li < n && v[li][0] == '-' && v[li][1]) {
            if (!strcmp(v[li], "--")) { li++; break; }
            for (const char *fq = v[li] + 1; *fq; fq++) {
                if (*fq == 'i') l_int = 1; else if (*fq == 'r') l_ro = 1; else if (*fq == 'x') l_x = 1; else if (*fq == 'u') l_u = 1; else if (*fq == 'l') l_l = 1; else if (*fq == 'n') l_n = 1; else if (*fq == 'p') l_p = 1;
                else if (*fq == 'g') { l_g = 1; }
                else if (*fq == 'a' || *fq == 'A') { l_arr = 1; }
                else { sp_err(node->line, "local: -%c: invalid option", *fq); return 2; }
            }
            li++;
        }
        if (l_u && l_l) { sp_err(node->line, "local: cannot have both -l and -u"); return 1; }
        if (l_p) {
            if (li >= n) {
                Local *la[256]; int ln = 0; for (Local *l = sh.locals; l && ln < 256; l = l->next) if (l->scope == sp_local_cur_scope) la[ln++] = l;
                const char *seen[256]; int sn = 0;
                for (int lk = ln - 1; lk >= 0; lk--) { int dup = 0; for (int sj = 0; sj < sn; sj++) if (!strcmp(seen[sj], la[lk]->name)) { dup = 1; break; } if (dup) continue; seen[sn++] = la[lk]->name; sp_local_print_entry(la[lk]->name); }
                return 0;
            }
            int prc = 0; for (int pi = li; pi < n; pi++) { if (!sp_local_find(v[pi])) { sp_err(node->line, "local: %s: not found", v[pi]); prc = 1; continue; } sp_local_print_entry(v[pi]); }
            return prc;
        }
        for (int i = li; i < n; i++) {
            if (v[i][0] == '\x01') { char da[128]; int dap = 0; Word daw; if (sp_decode_arr_arg(v[i], da, sizeof(da), &dap, &daw)) {
                if (sp_is_readonly(da)) { sp_free_arr_word(&daw); sp_err(node->line, "local: %s: readonly variable", da); return 1; }
                Var *ovv = vfind(da); char *ov = ovv ? ovv->val : NULL;
                Local *lo = calloc(1, sizeof(Local)); lo->name = dupstr(da); lo->had = ov != NULL; lo->val = ov ? dupstr(ov) : NULL; lo->had_arr = ovv ? ovv->is_array : 0; lo->arr = (ovv && ovv->is_array) ? sp_arr_clone(ovv->arr) : NULL;
                lo->had_int = sp_is_integer(da); lo->had_ro = sp_is_readonly(da); lo->had_exp = ovv ? ovv->exported : 0; lo->had_u = sp_is_upper(da); lo->had_l = sp_is_lower(da); lo->had_ref = sp_is_ref(da); lo->scope = sp_local_cur_scope; lo->next = sh.locals; sh.locals = lo;
                sp_unmark_ref(da); sp_unmark_upper(da); sp_unmark_lower(da); if (l_int) sp_mark_integer(da); else sp_unmark_integer(da); if (l_u) sp_mark_upper(da); if (l_l) sp_mark_lower(da);
                Var *av = sp_arr_var_for_write(da); sp_arr_clear(av); sp_assign_array_word(node, &daw, da, dap); sp_free_arr_word(&daw);
                if (l_n) sp_mark_ref(da); if (l_ro) sp_mark_readonly(da); Var *nv = vfind(da); if (nv) { if (l_x) nv->exported = 1; else { nv->exported = 0; unsetenv(da); } }
                if (sh.exit_req) return sh.exit_code; continue;
            } }
            char *eq = strchr(v[i], '='); char nm[128]; size_t l = eq ? (size_t)(eq - v[i]) : strlen(v[i]); if (l >= sizeof(nm)) l = sizeof(nm) - 1; memcpy(nm, v[i], l); nm[l] = 0;
            if (sp_is_readonly(nm)) { sp_err(node->line, "local: %s: readonly variable", nm); return 1; }
            if (l_g) {
                if (l_n) sp_mark_ref(nm);
                if (l_int) sp_mark_integer(nm);
                if (l_u) { sp_mark_upper(nm); sp_unmark_lower(nm); }
                if (l_l) { sp_mark_lower(nm); sp_unmark_upper(nm); }
                if (eq) var_set(nm, eq + 1, l_x ? 1 : 0);
                else if (l_x) { Var *gv = vfind(nm); if (gv) gv->exported = 1; }
                if (l_ro) sp_mark_readonly(sp_ref_resolve(nm));
                continue;
            }
            Local *lo = calloc(1, sizeof(Local)); lo->name = dupstr(nm); Var *ovv = vfind(nm); char *ov = ovv ? ovv->val : NULL; lo->had = ov != NULL; lo->val = ov ? dupstr(ov) : NULL;
            lo->had_arr = ovv ? ovv->is_array : 0; lo->arr = (ovv && ovv->is_array) ? sp_arr_clone(ovv->arr) : NULL;
            int inherit_local = (((sp_shopt_opts >> 50) & 1ULL) != 0) && !eq && ovv != NULL;
            lo->had_int = sp_is_integer(nm); lo->had_ro = sp_is_readonly(nm); Var *ove = vfind(nm); lo->had_exp = ove ? ove->exported : 0;
            lo->had_u = sp_is_upper(nm); lo->had_l = sp_is_lower(nm); lo->had_ref = sp_is_ref(nm); lo->scope = sp_local_cur_scope;
            lo->next = sh.locals; sh.locals = lo;
            if (!inherit_local) sp_unmark_ref(nm);
            if (l_int) sp_mark_integer(nm); else if (!inherit_local) sp_unmark_integer(nm);
            if (!inherit_local) { sp_unmark_upper(nm); sp_unmark_lower(nm); }
            if (l_u) sp_mark_upper(nm); if (l_l) sp_mark_lower(nm);
            if (eq) { var_set(nm, eq + 1, 0); if (l_arr) { Var *av = vfind(nm); if (av && !av->is_array) { char *ovs = av->val ? dupstr(av->val) : NULL; av->is_array = 1; av->arr = NULL; if (ovs) { sp_arr_setval(av, 0, ovs); free(ovs); } } } }
            else if (l_arr) { Var *av = sp_arr_var_for_write(nm); sp_arr_clear(av); }
            else if (!inherit_local) var_unset(nm);
            if (l_n) sp_mark_ref(nm);
            if (l_ro) sp_mark_readonly(sp_ref_resolve(nm));
            Var *nv = vfind(nm); if (nv) { if (l_x) nv->exported = 1; else if (!inherit_local) { nv->exported = 0; unsetenv(nm); } }
        }
        return 0;
    }
    if (!strcmp(c, "shopt")) {
        int quiet = 0, setf = 0, unsetf = 0, pf = 0, optmode = 0, i = 1;
        while (i < n && v[i][0] == '-' && v[i][1]) {
            if (!strcmp(v[i], "--")) { i++; break; }
            for (const char *q = v[i] + 1; *q; q++) {
                if (*q == 'q') quiet = 1; else if (*q == 's') setf = 1; else if (*q == 'u') unsetf = 1; else if (*q == 'p') pf = 1; else if (*q == 'o') optmode = 1;
                else { sp_err(node->line, "shopt: invalid option -%c", *q); return 2; }
            }
            i++;
        }
        if (optmode) {
            int rc = 0;
            if (i >= n) {
                for (int k = 0; sp_set_names[k]; k++) { int on = sp_set_is_enabled(k); if (!on) rc = 1; if (!quiet) { if (pf) printf("set %co %s\n", on ? '-' : '+', sp_set_names[k]); else printf("%-15s\t%s\n", sp_set_names[k], on ? "on" : "off"); } }
                return quiet ? rc : 0;
            }
            for (; i < n; i++) {
                int idx = -1; for (int k = 0; sp_set_names[k]; k++) if (!strcmp(sp_set_names[k], v[i])) { idx = k; break; }
                if (idx < 0) { sp_err(node->line, "shopt: %s: invalid shell option name", v[i]); return 1; }
                if (setf) sp_set_enable(idx, 1); else if (unsetf) sp_set_enable(idx, 0);
                else { int on = sp_set_is_enabled(idx); if (quiet) { if (!on) rc = 1; } else if (pf) { printf("set %co %s\n", on ? '-' : '+', v[i]); if (!on) rc = 1; } else { printf("%-15s\t%s\n", v[i], on ? "on" : "off"); if (!on) rc = 1; } }
            }
            return rc;
        }
        if (i >= n) {
            int rc = 0;
            for (int k = 0; sp_shopt_names[k]; k++) { int on = (sp_shopt_opts >> k) & 1; if (!on) rc = 1; if (!quiet) { if (pf) printf("shopt -%c %s\n", on ? 's' : 'u', sp_shopt_names[k]); else printf("%s\t%s\n", sp_shopt_names[k], on ? "on" : "off"); } }
            return quiet ? rc : 0;
        }
        int rc = 0;
        for (; i < n; i++) {
            int idx = -1; for (int k = 0; sp_shopt_names[k]; k++) if (!strcmp(sp_shopt_names[k], v[i])) { idx = k; break; }
            if (idx < 0) { sp_err(node->line, "shopt: %s: invalid shell option name", v[i]); return 1; }
            if (setf) sp_shopt_opts |= (1ULL << idx); else if (unsetf) sp_shopt_opts &= ~(1ULL << idx);
            else { int on = (sp_shopt_opts >> idx) & 1; if (quiet) { if (!on) rc = 1; } else if (pf) { printf("shopt -%c %s\n", on ? 's' : 'u', v[i]); if (!on) rc = 1; } else printf("%s\t%s\n", v[i], on ? "on" : "off"); }
        }
        return rc;
    }
    if (!strcmp(c, "caller")) {
        if (sp_call_n <= 0) sp_call_init_main(NULL);
        if (n > 2) return 1;
        if (n < 2) { SpCallFrame *f = &sp_calls[sp_call_n - 1]; if (!f->name[0]) { if (!f->call_file) return 1; printf("0 NULL\n"); return 0; } printf("%d %s\n", f->call_line + sp_call_bias, f->call_file ? f->call_file : "NULL"); return 0; }
        const char *a = v[1];
        if (a[0] == '-' && a[1]) { sp_err(node->line, "caller: %s: invalid option", a); return 2; }
        if (!a[0]) { sp_err(node->line, "caller: %s: invalid number", a); return 2; }
        long idx = 0;
        for (const char *q = a; *q; q++) { if (*q < '0' || *q > '9') { sp_err(node->line, "caller: %s: invalid number", a); return 2; } idx = idx * 10 + (*q - '0'); if (idx > 100000) idx = 100000; }
        long target = (long)(sp_call_n - 1) - idx;
        if (target <= 0) return 1;
        SpCallFrame *tf = &sp_calls[target];
        if (!tf->name[0] || !tf->call_file) return 1;
        SpCallFrame *pf = &sp_calls[target - 1];
        printf("%d %s %s\n", tf->call_line + sp_call_bias, pf->name[0] ? pf->name : "main", tf->call_file);
        return 0;
    }
    if (!strcmp(c, "umask")) return sp_do_umask(node, v, n);
    if (!strcmp(c, "wait")) {
        if (n == 1) { for (int jj = 0; jj < sp_job_n; jj++) { if (!sp_jobs[jj].done) { int jst = 0; waitpid(sp_jobs[jj].pid, &jst, 0); sp_del_kid(sp_jobs[jj].pid); } } sp_job_n = 0; return 0; }
        int wrc = 0;
        for (int wi = 1; wi < n; wi++) {
            if (v[wi][0] == '-' && v[wi][1]) { sp_err(node->line, "wait: unsupported option %s", v[wi]); return 2; }
            char *we = NULL; errno = 0; long long wp = strtoll(v[wi], &we, 10);
            if (!we || we == v[wi] || *we || wp <= 0) { sp_err(node->line, "wait: `%s': not a pid or valid job spec", v[wi]); wrc = 2; continue; }
            int ji = -1; for (int jj = 0; jj < sp_job_n; jj++) if ((long long)sp_jobs[jj].pid == wp) { ji = jj; break; }
            if (ji < 0) { sp_err(node->line, "wait: pid %s is not a child of this shell", v[wi]); wrc = 127; continue; }
            if (sp_jobs[ji].done) { wrc = sp_jobs[ji].status; continue; }
            int jst = 0; waitpid(sp_jobs[ji].pid, &jst, 0); sp_del_kid(sp_jobs[ji].pid); sp_jobs[ji].status = sp_ws_status(jst); sp_jobs[ji].done = 1;
            wrc = sp_jobs[ji].status;
        }
        return wrc;
    }
    return 127;
}

static const char *applets[] = { "awk","base32","base64","basename","cat","chmod","chown","comm","cmp","cp","cut","date","df","diff","dirname","du","echo","env","expr","false","find","grep","gunzip","gzip","head","hexdump","id","join","ln","ls","md5sum","mkdir","mktemp","mv","od","paste","printenv","printf","pwd","readlink","realpath","rm","sed","seq","sha1sum","sha256sum","sha512sum","sleep","sort","stat","tail","tar","tee","test","touch","tr","true","uname","uniq","unzip","wc","whoami","xargs","xxd","yes","zcat","zip","[", NULL };
static int is_applet(const char *n) { for (int i = 0; applets[i]; i++) if (!strcmp(applets[i], n)) return 1; return 0; }

static char *prettybox_path(void)
{
    const char *e = getenv("SHELLPRETTY_PRETTYBOX");
    if (e && *e) { struct stat st; if (stat(e, &st) == 0) return dupstr(e); }
    if (which_file("prettybox", NULL, 0)) {}
    static char found[1200];
    if (which_file("prettybox", found, sizeof(found))) return dupstr(found);
    const char *exe_env = getenv("SHELLPRETTY_EXE");
    if (exe_env && *exe_env) {
        char eb[1200]; snprintf(eb, sizeof(eb), "%s", exe_env);
        for (char *q = eb; *q; q++) if (*q == '\\') *q = '/';
        char *sl = strrchr(eb, '/'); if (sl) { *sl = 0; char cand[1400];
            const char *rels[] = { "/../prettybox/prettybox.exe", "/../prettybox/prettybox", "/prettybox", "/prettybox.exe", NULL };
            for (int i = 0; rels[i]; i++) { snprintf(cand, sizeof(cand), "%s%s", eb, rels[i]); struct stat st; if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) return dupstr(cand); } }
    }
    char exe[1200]; ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) {
        exe[n] = 0; char *sl = strrchr(exe, '/'); if (sl) { *sl = 0; char cand[1400];
            const char *rels[] = { "/../prettybox/prettybox.exe", "/../prettybox/prettybox", "/prettybox", "/prettybox.exe", NULL };
            for (int i = 0; rels[i]; i++) { snprintf(cand, sizeof(cand), "%s%s", exe, rels[i]); struct stat st; if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) return dupstr(cand); } }
    }
    return NULL;
}

static int which_file(const char *name, char *out, size_t cap)
{
    struct stat st;
    char cand[1400];
    if (strchr(name, '/')) {
        if (!strchr(name, '.')) { snprintf(cand, sizeof(cand), "%s.exe", name); for (char *cq = cand; *cq; cq++) if (*cq == '\\') *cq = '/'; if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) { if (out) snprintf(out, cap, "%s", cand); return 1; } }
        if (stat(name, &st) == 0 && S_ISREG(st.st_mode)) { if (out) snprintf(out, cap, "%s", name); return 1; }
        return 0;
    }
    const char *spathv = var_get("PATH"); const char *path = sp_default_path_depth > 0 ? SP_DEFAULT_PATH : (spathv ? spathv : getenv("PATH")); if (!path) path = "";
    const char *seps = strchr(path, ';') ? ";" : ":";
    const char *p = path;
    while (*p) {
        const char *e = p; while (*e && !strchr(seps, *e)) e++;
        size_t dl = (size_t)(e - p);
        if (!strchr(name, '.')) { snprintf(cand, sizeof(cand), "%.*s/%s.exe", dl ? (int)dl : 1, dl ? p : ".", name); for (char *cq = cand; *cq; cq++) if (*cq == '\\') *cq = '/'; if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) { if (out) snprintf(out, cap, "%s", cand); return 1; } }
        if (dl == 0) snprintf(cand, sizeof(cand), "./%s", name); else snprintf(cand, sizeof(cand), "%.*s/%s", (int)dl, p, name);
        for (char *cq = cand; *cq; cq++) if (*cq == '\\') *cq = '/'; if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) { if (out) snprintf(out, cap, "%s", cand); return 1; }
        p = *e ? e + 1 : e;
    }
    return 0;
}

static int is_shell_script(const char *path)
{
    size_t l = strlen(path); if (l > 3 && !strcmp(path + l - 3, ".sh")) return 1;
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    char b[128]; size_t n = fread(b, 1, sizeof(b) - 1, f); fclose(f); b[n] = 0;
    if (!strncmp(b, "#!/bin/sh", 9) || !strncmp(b, "#!/bin/bash", 11) || !strncmp(b, "#!/usr/bin/env bash", 19)) return 1;
    return 0;
}
static int run_script_child(const char *path, char **args, int nargs)
{
    FILE *f = fopen(path, "rb"); if (!f) return 127; PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); char buf[4096]; size_t n; while ((n = fread(buf, 1, sizeof(buf), f)) > 0) pc_buf_append(&b, buf, n); fclose(f);
    sp_verbose_set_source(b.s ? b.s : "");
    char err[512]; Cmd *root = NULL; if (parse_script(b.s ? b.s : "", &root, err, sizeof(err)) != 0) { sp_err(0, "%s", err); return 2; }
    sh.arg0 = dupstr(path); sh.args = args; sh.nargs = nargs; sh.status = 0;
    int rc = eval_cmd(root); if (sh.exit_req) rc = sh.exit_code; return rc;
}

int run_file(const char *path, int argc, char **argv)
{
    FILE *f = fopen(path, "rb"); if (!f) { sp_err(0, "%s: %s", path, strerror(errno)); return 127; }
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); char buf[4096]; size_t n; while ((n = fread(buf, 1, sizeof(buf), f)) > 0) pc_buf_append(&b, buf, n); fclose(f);
    sp_verbose_set_source(b.s ? b.s : "");
    char err[512]; Cmd *root = NULL; if (parse_script(b.s ? b.s : "", &root, err, sizeof(err)) != 0) { sp_err(0, "%s", err); return 2; }
    sh.arg0 = dupstr(path); sh.args = malloc(sizeof(char *) * (size_t)(argc > 0 ? argc : 1)); for (int i = 0; i < argc; i++) sh.args[i] = dupstr(argv[i]); sh.nargs = argc;
    sp_call_init_main(path); if (b.s && b.s[0] == '#') sp_call_bias = 1;
    int rc = eval_cmd(root); if (sh.exit_req) rc = sh.exit_code; return rc;
}
void eval_script(const char *src, const char *name, char *err, size_t ec)
{
    Cmd *root = NULL; if (parse_script(src, &root, err, ec) != 0) return;
    if (name) sh.arg0 = dupstr(name);
    sh.root = root; sh.status = eval_cmd(root); if (sh.exit_req) sh.status = sh.exit_code;
}

static char *sp_trace_prefix_str(void)
{
    const char *ps4 = var_get("PS4"); if (!ps4) ps4 = "+ ";
    sp_in_ps4_expand = 1; char *px = sp_trans_P(ps4); sp_in_ps4_expand = 0;
    return px ? px : dupstr("");
}
static void sp_trace_emit_line(const char *body)
{
    char *px = sp_trace_prefix_str();
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    if (px) pc_buf_append(&b, px, strlen(px));
    if (body) pc_buf_append(&b, body, strlen(body));
    pc_buf_appendc(&b, '\n');
    int fd = 2; const char *xfd = var_get("BASH_XTRACEFD");
    if (xfd && *xfd) { char *xe = NULL; long xv = strtol(xfd, &xe, 10); if (xe != xfd && xe && *xe == 0 && xv >= 0 && xv < 10000) fd = (int)xv; }
    if (fd == 2) { if (b.s && b.len) fwrite(b.s, 1, b.len, stderr); }
    else if (b.s && b.len) { const char *bp = b.s; size_t left = b.len; while (left) { ssize_t wr = write(fd, bp, left); if (wr <= 0) break; bp += wr; left -= (size_t)wr; } }
    pc_buf_free(&b); free(px);
}
static int sp_exec_target_resolvable(Cmd *sub)
{
    if (!sub || sub->kind != C_SIMPLE) return 1;
    int wi = 0;
    for (; wi < sub->nw; wi++) {
        const char *r = sub->words[wi].raw; const char *eq = strchr(r, '=');
        if (eq && eq > r) { continue; }
        break;
    }
    if (wi >= sub->nw) return 1;
    char *nm = expand_one(sub->words[wi].raw);
    if (!nm || !*nm) { free(nm); return 1; }
    int ok = 0; char bp[1400];
    if (strchr(nm, '/')) { if (access(nm, X_OK) == 0) ok = 1; }
    else if (is_builtin(nm) || sp_find_func(nm)) ok = 1;
    else if (sp_hash_resolve(nm, bp, sizeof(bp)) || which_file(nm, bp, sizeof(bp))) ok = 1;
    else if (is_applet(nm) && prettybox_path()) ok = 1;
    free(nm); return ok;
}
static int sp_parse_lhs(const char *raw, const char **nameend, const char **lb, const char **rb, const char **eqout, int *append)
{
    const char *eq = strchr(raw, '='); if (!eq || eq == raw) return 0;
    const char *ne = eq; int app = 0;
    if (ne > raw + 1 && ne[-1] == '+') { app = 1; ne--; }
    const char *lbr = NULL, *rbr = NULL;
    if (ne > raw && ne[-1] == ']') {
        rbr = ne - 1; lbr = memchr(raw, '[', (size_t)(rbr - raw)); if (!lbr || lbr == raw) return 0;
        ne = lbr;
    }
    if (ne <= raw || !(isalpha((unsigned char)raw[0]) || raw[0] == '_')) return 0;
    for (const char *q = raw + 1; q < ne; q++) if (!isalnum((unsigned char)*q) && *q != '_') return 0;
    *nameend = ne; *lb = lbr; *rb = rbr; *eqout = eq; *append = app; return 1;
}
static Var *sp_arr_var_for_write(const char *name)
{
    Var *v = vfind(name); if (v) { if (!v->is_array) { char *old = v->val ? dupstr(v->val) : NULL; v->is_array = 1; v->arr = NULL; if (old) { sp_arr_setval(v, 0, old); free(old); } } return v; }
    v = calloc(1, sizeof(Var)); v->name = dupstr(name); v->val = dupstr(""); v->is_array = 1; v->next = sh.vars; sh.vars = v; return v;
}
static int sp_arith_index(const char *sub, long long *out)
{
    char *x = dupstr(sub ? sub : ""); char *q = x; while (*q && isspace((unsigned char)*q)) q++;
    if (!*q) { *out = 0; free(x); return 0; }
    int bad = 0; long long idx = arith(q, &bad);
    if (!bad) { char *e = q + strlen(q); while (e > q && isspace((unsigned char)e[-1])) e--; if (e != q + strlen(q)) { *e = 0; /* trailing spaces accepted by arith ws already */ } }
    free(x); *out = idx; return bad;
}
static int sp_assign_array_word(Cmd *c, Word *w, const char *name, int append)
{
    Var *v = sp_arr_var_for_write(name); if (!v) return 1;
    if (!append) sp_arr_clear(v);
    long long next = sp_arr_max(v->arr) + 1;
    for (int j = 0; j < w->narr; j++) {
        const char *eraw = w->arr[j].raw; long long idx = -1; int eapp = 0; Word rhs; rhs.raw = NULL; rhs.line = w->arr[j].line; rhs.is_arr = 0; rhs.arr = NULL; rhs.narr = 0;
        if (eraw[0] == '[') {
            const char *rb = strchr(eraw + 1, ']'); if (rb && rb[1] == '=') { char *ix = (char *)malloc((size_t)(rb - eraw - 1) + 1); memcpy(ix, eraw + 1, (size_t)(rb - eraw - 1)); ix[rb - eraw - 1] = 0; char *ixc = expand_one(ix); free(ix); int b = sp_arith_index(ixc ? ixc : "", &idx); free(ixc); if (b) idx = -1; if (idx < 0) { sp_err(c->line, "bad array subscript"); continue; } if (rb[1] == '+' && rb[2] == '=') { eapp = 1; rhs.raw = dupstr(rb + 3); } else rhs.raw = dupstr(rb + 2); }
        }
        if (!rhs.raw) rhs.raw = dupstr(eraw);
        char **ev = NULL; int en = expand_words(&rhs, 1, &ev);
        if (en < 0) { free(rhs.raw); return 1; }
        if (idx >= 0) {
            const char *nv = en > 0 ? ev[0] : "";
            if (eapp || append) { ArrEnt *old = sp_arr_find(v->arr, idx); char *cat = NULL; if (old) { size_t a = strlen(old->val), b = strlen(nv); cat = (char *)malloc(a + b + 1); memcpy(cat, old->val, a); memcpy(cat + a, nv, b); cat[a + b] = 0; } sp_arr_setval(v, idx, cat ? cat : nv); free(cat); } else sp_arr_setval(v, idx, nv);
        } else {
            for (int k = 0; k < en; k++) sp_arr_setval(v, next++, ev[k]);
        }
        for (int k = 0; k < en; k++) free(ev[k]); free(ev); free(rhs.raw);
    }
    return 0;
}
static int sp_assign_array_element(Cmd *c, const char *name, const char *sub, int append, const char *val)
{
    long long idx = 0; char *subx = expand_one(sub ? sub : ""); int bad = sp_arith_index(subx ? subx : "", &idx); free(subx);
    Var *v = sp_arr_var_for_write(name);
    if (bad) { sp_err(c->line, "%s: bad array subscript", sub ? sub : ""); return 1; }
    if (idx < 0) { long long mx = sp_arr_max(v->arr); idx = mx + 1 + idx; if (idx < 0) { sp_err(c->line, "bad array subscript"); return 1; } }
    if (append) { ArrEnt *old = sp_arr_find(v->arr, idx); if (old) { size_t a = strlen(old->val), b = strlen(val ? val : ""); char *cat = (char *)malloc(a + b + 1); memcpy(cat, old->val, a); memcpy(cat + a, val ? val : "", b); cat[a + b] = 0; sp_arr_setval(v, idx, cat); free(cat); } else sp_arr_setval(v, idx, val); }
    else sp_arr_setval(v, idx, val);
    return 0;
}
static void help(void);
static int eval_simple(Cmd *c)
{
    sp_line = c->line;
    if (sh.func_depth == 0 && sp_source_depth == 0) sp_current_top_line = c->line;
    /* assignments before command */
    int first_cmd = -1;
    for (int i = 0; i < c->nw; i++) {
        const char *ne, *lb, *rb, *eqo; int ap;
        if (!sp_parse_lhs(c->words[i].raw, &ne, &lb, &rb, &eqo, &ap)) break;
        first_cmd = i + 1;
    }
    char *argv0 = NULL;
    if (first_cmd < 0) first_cmd = 0;
    if (first_cmd + 1 < c->nw && !strcmp(c->words[first_cmd].raw, "command")) {
        const char *copt = c->words[first_cmd + 1].raw; int hasp = 0, okopt = copt[0] == '-' && copt[1];
        for (const char *q = copt + 1; *q && okopt; q++) { if (*q == 'p') hasp = 1; else if (*q != 'v' && *q != 'V') okopt = 0; }
        if (hasp && okopt) {
            Cmd sub = *c; Word *tw = (Word *)calloc((size_t)c->nw, sizeof(Word)); char *newraw = NULL;
            if (!strcmp(copt, "-p")) {
                int k = 0; for (int wi = 0; wi < c->nw; wi++) if (wi != first_cmd + 1) tw[k++] = c->words[wi];
                sub.words = tw; sub.nw = k;
            } else {
                for (int wi = 0; wi < c->nw; wi++) tw[wi] = c->words[wi];
                newraw = (char *)malloc(strlen(copt) + 1); int k = 0; newraw[k++] = '-';
                for (const char *q = copt + 1; *q; q++) if (*q != 'p') newraw[k++] = *q;
                newraw[k] = 0; tw[first_cmd + 1].raw = newraw; sub.words = tw; sub.nw = c->nw;
            }
            sp_default_path_depth++; int erc2 = eval_simple(&sub); sp_default_path_depth--;
            free(newraw); free(tw); return erc2;
        }
    }
    if (first_cmd < c->nw && !strcmp(c->words[first_cmd].raw, "exec")) {
        if (first_cmd == c->nw - 1) {
            if (c->redirs) { fflush(stdout); fflush(stderr); if (apply_redirs(c->redirs) != 0) { sp_err(c->line, "redirection failed: %s", strerror(errno)); return 1; } }
            return 0;
        }
        int p = first_cmd + 1; char *aname = NULL; int clr = 0, loginl = 0, bad = 0;
        while (p < c->nw) {
            const char *raw = c->words[p].raw;
            if (!strcmp(raw, "--")) { p++; break; }
            if (raw[0] != '-' || !raw[1] || !strcmp(raw, "-")) break;
            for (const char *q = raw + 1; *q; q++) {
                if (*q == 'c') clr = 1;
                else if (*q == 'l') loginl = 1;
                else if (*q == 'a') {
                    if (q[1]) { free(aname); aname = dupstr(q + 1); q += strlen(q + 1); }
                    else {
                        if (p + 1 >= c->nw) { sp_err(c->line, "exec: -a: option requires an argument"); free(aname); return 2; }
                        char *av = expand_one(c->words[p + 1].raw); if (sh.exit_req) { free(av); free(aname); return sh.exit_code; }
                        free(aname); aname = av ? av : dupstr(""); p++;
                    }
                } else { sp_err(c->line, "exec: -%c: invalid option", *q); bad = 1; break; }
            }
            if (bad) break;
            p++;
        }
        if (bad) { free(aname); return 2; }
        if (p >= c->nw) { free(aname); return 0; }
        Cmd sub = *c; int subn = first_cmd + (c->nw - p); Word *tw = (Word *)calloc((size_t)(subn > 0 ? subn : 1), sizeof(Word)); int k = 0;
        for (int i = 0; i < first_cmd; i++) tw[k++] = c->words[i];
        for (int i = p; i < c->nw; i++) tw[k++] = c->words[i];
        sub.words = tw; sub.nw = subn;
        char *old_on = sp_exec_argv0_override; int old_lg = sp_exec_login_flag, old_cl = sp_exec_clear_env_flag;
        int execfail_on = (sp_shopt_opts & (1ULL << 42)) != 0;
        int target_ok = execfail_on ? sp_exec_target_resolvable(&sub) : 1;
        sp_exec_argv0_override = aname; sp_exec_login_flag = loginl; sp_exec_clear_env_flag = clr;
        int erc = eval_simple(&sub);
        sp_exec_argv0_override = old_on; sp_exec_login_flag = old_lg; sp_exec_clear_env_flag = old_cl; free(aname); free(tw);
        if (execfail_on && sp_subshell_depth == 0 && !target_ok && (erc == 127 || erc == 126)) return erc;
        if (sh.trap_exit) { free(sh.trap_exit); sh.trap_exit = NULL; }
        sh.exit_req = 1; sh.exit_code = erc; return erc;
    }
    int nw = c->nw - first_cmd;
    char **words = NULL; int nw_exp = 0;
    Word *bare = malloc(sizeof(Word) * (size_t)(nw > 0 ? nw : 1));
    for (int i = 0; i < nw; i++) bare[i] = c->words[first_cmd + i];
    sp_last_subst_status = -1;
    if (nw > 0) nw_exp = expand_words(bare, nw, &words);
    free(bare);
    if (nw_exp < 0) return 1;
    if (sh.exit_req) { for (int i = 0; i < nw_exp; i++) free(words[i]); free(words); return sh.exit_code; }
    /* variable assignments (and prefix env assignments) */
    char *prefix_names[32]; char *prefix_vals[32]; int np = 0;
    for (int i = 0; i < first_cmd; i++) {
        const char *raw = c->words[i].raw; const char *ne, *lb, *rb, *eqp; int app;
        if (!sp_parse_lhs(raw, &ne, &lb, &rb, &eqp, &app)) continue;
        char nm[128]; size_t l = (size_t)(ne - raw); if (l > 127) l = 127; memcpy(nm, raw, l); nm[l] = 0;
        if (c->words[i].is_arr) { if (sp_assign_array_word(c, &c->words[i], nm, app)) return 1; continue; }
        if (lb) {
            char *sub = (char *)malloc((size_t)(rb - lb)); memcpy(sub, lb + 1, (size_t)(rb - lb - 1)); sub[rb - lb - 1] = 0;
            char *val = expand_one(eqp + 1); if (sh.exit_req) { free(val); free(sub); return sh.exit_code; }
            int er = sp_assign_array_element(c, nm, sub, app, val ? val : ""); free(sub); free(val); if (er) return er; continue;
        }
        char *val = expand_one(eqp + 1);
        if (sh.exit_req) { free(val); return sh.exit_code; }
        if (app) {
            char *oldv = var_get(nm);
            if (sp_is_integer(nm)) {
                int abad = 0; long long ov = arith(oldv ? oldv : "0", &abad); long long rv = arith(val ? val : "", &abad);
                if (abad) { if (!(sh.exit_req && sh.exit_code == 127)) { if (sp_ar_detail[0]) sp_err(c->line, "%s", sp_ar_detail); else sp_err(c->line, "arithmetic syntax error: %s", val ? val : ""); sh.exit_req = 1; sh.exit_code = 1; } free(val); return sh.exit_code; }
                char nb[32]; snprintf(nb, sizeof(nb), "%lld", ov + rv); free(val); val = dupstr(nb);
            } else {
                const char *ovs = oldv ? oldv : ""; size_t ol = strlen(ovs), vl = strlen(val); char *cat = (char *)malloc(ol + vl + 1);
                memcpy(cat, ovs, ol); memcpy(cat + ol, val, vl); cat[ol + vl] = 0; free(val); val = cat;
            }
        }
        if (nw_exp == 0) var_set(nm, val, 0); else if (np < 32) { prefix_names[np] = dupstr(nm); prefix_vals[np] = dupstr(val); np++; }
        free(val);
    }
    if ((sh.opt_extra & (1u << 11)) && nw_exp > 1) {
        int dst = 1;
        for (int wi = 1; wi < nw_exp; wi++) {
            char *weq = strchr(words[wi], '='); int wvalid = weq && weq > words[wi];
            if (wvalid) { for (const char *wq = words[wi]; wq < weq; wq++) if (!isalnum((unsigned char)*wq) && *wq != '_') { wvalid = 0; break; } if (!(isalpha((unsigned char)words[wi][0]) || words[wi][0] == '_')) wvalid = 0; }
            if (wvalid) {
                if (np < 32) { size_t nl = (size_t)(weq - words[wi]); char *kn = (char *)malloc(nl + 1); memcpy(kn, words[wi], nl); kn[nl] = 0; prefix_names[np] = kn; prefix_vals[np] = dupstr(weq + 1); np++; }
                free(words[wi]);
            } else words[dst++] = words[wi];
        }
        nw_exp = dst; words[nw_exp] = NULL;
    }
    if (nw_exp == 1 && words[0] && words[0][0] == '\0' && c->nw > first_cmd && !strncmp(c->words[first_cmd].raw, "$(", 2)) {
        free(words[0]); free(words); words = NULL; nw_exp = 0;
    }
    if (nw_exp == 0) {
        if (sh.opt_x && !sp_in_ps4_expand) {
            for (int ai = 0; ai < first_cmd; ai++) { char *aw = expand_one(c->words[ai].raw); sp_trace_emit_line(aw ? aw : ""); free(aw); }
        }
        int sr = sp_last_subst_status; free(words); words = NULL;
        if (c->redirs) {
            fflush(stdout); fflush(stderr); int rsave[3];
            for (int k = 0; k < 3; k++) rsave[k] = dup(k);
            if (apply_redirs(c->redirs) != 0) {
                sp_err(c->line, "redirection failed: %s", strerror(errno));
                for (int k = 0; k < 3; k++) if (rsave[k] >= 0) { dup2(rsave[k], k); close(rsave[k]); }
                return 1;
            }
            fflush(stdout); fflush(stderr);
            for (int k = 0; k < 3; k++) if (rsave[k] >= 0) { dup2(rsave[k], k); close(rsave[k]); }
        }
        if (sr >= 0) { sh.status = sr; return sr; } return 0;
    }
    argv0 = words[0];
    char *exec_over_eff = NULL;
    if (sp_exec_argv0_override || sp_exec_login_flag) {
        const char *ob = sp_exec_argv0_override ? sp_exec_argv0_override : argv0; size_t obl = strlen(ob);
        exec_over_eff = (char *)malloc(obl + 2);
        if (sp_exec_login_flag) { exec_over_eff[0] = '-'; memcpy(exec_over_eff + 1, ob, obl + 1); }
        else memcpy(exec_over_eff, ob, obl + 1);
    }
    int skip_func = 0;
    if (!strcmp(argv0, "command") && nw_exp >= 2) {
        int ci = 1, clookup = 0, cinvalid = 0;
        while (ci < nw_exp && words[ci][0] == '-' && words[ci][1]) {
            if (!strcmp(words[ci], "--")) { ci++; break; }
            if (!strcmp(words[ci], "-p")) { ci++; continue; }
            if (!strcmp(words[ci], "-v") || !strcmp(words[ci], "-V")) { clookup = 1; break; }
            cinvalid = 1; break;
        }
        if (!clookup && !cinvalid && ci < nw_exp && ci >= 1) {
            for (int k = 0; k < ci; k++) free(words[k]);
            for (int k = ci; k < nw_exp; k++) words[k - ci] = words[k];
            nw_exp -= ci; words[nw_exp] = NULL; argv0 = words[0]; skip_func = 1;
        }
    }
    /* aliases (runtime expansion of the command word; arguments quoted) */
    if (!skip_func) {
        SpAlias *al = sp_alias_find(argv0);
        if (al && sp_alias_depth < 16) {
            int save[3] = { -1, -1, -1 };
            if (c->redirs) { fflush(stdout); fflush(stderr); for (int k = 0; k < 3; k++) save[k] = dup(k); if (apply_redirs(c->redirs) != 0) { sp_err(c->line, "redirection failed: %s", strerror(errno)); for (int k = 0; k < 3; k++) if (save[k] >= 0) { dup2(save[k], k); close(save[k]); } for (int i = 0; i < nw_exp; i++) free(words[i]); free(words); return 1; } }
            PcBuf ac; memset(&ac, 0, sizeof(ac)); pc_buf_init(&ac);
            for (int k = 0; k < np; k++) {
                pc_buf_append(&ac, prefix_names[k], strlen(prefix_names[k])); pc_buf_appendc(&ac, '='); pc_buf_appendc(&ac, '\'');
                for (const char *q = prefix_vals[k]; *q; q++) { if (*q == '\'') pc_buf_append(&ac, "'\\''", 4); else pc_buf_appendc(&ac, *q); }
                pc_buf_appendc(&ac, '\''); pc_buf_appendc(&ac, ' ');
            }
            pc_buf_append(&ac, al->val, strlen(al->val));
            for (int i = 1; i < nw_exp; i++) {
                pc_buf_appendc(&ac, ' '); pc_buf_appendc(&ac, '\'');
                for (const char *q = words[i]; *q; q++) { if (*q == '\'') pc_buf_append(&ac, "'\\''", 4); else pc_buf_appendc(&ac, *q); }
                pc_buf_appendc(&ac, '\'');
            }
            char *acmd = ac.s ? ac.s : dupstr(""); Cmd *aroot = NULL; char aerr[400];
            int rc = 0;
            if (parse_script(acmd, &aroot, aerr, sizeof(aerr)) != 0) { sp_err(c->line, "%s", aerr); rc = 2; }
            else { sp_alias_depth++; rc = eval_cmd(aroot); sp_alias_depth--; }
            pc_buf_free(&ac);
            if (c->redirs) { fflush(stdout); for (int k = 0; k < 3; k++) if (save[k] >= 0) { dup2(save[k], k); close(save[k]); } }
            for (int i = 0; i < nw_exp; i++) free(words[i]); free(words);
            return rc;
        }
    }
    if (sh.opt_x && !sp_in_ps4_expand) {
        for (int ai = 0; ai < first_cmd; ai++) { char *aw = expand_one(c->words[ai].raw); sp_trace_emit_line(aw ? aw : ""); free(aw); }
        PcBuf tb; memset(&tb, 0, sizeof(tb)); pc_buf_init(&tb);
        for (int ti = 0; ti < nw_exp; ti++) { if (ti) pc_buf_appendc(&tb, ' '); pc_buf_append(&tb, words[ti], strlen(words[ti])); }
        if (!tb.s) pc_buf_init(&tb); if (tb.s) tb.s[tb.len] = 0;
        sp_trace_emit_line(tb.s ? tb.s : ""); pc_buf_free(&tb);
    }
    /* functions */
    if (!skip_func) for (Func *fn = sh.funcs; fn; fn = fn->next) if (!strcmp(fn->name, argv0)) {
        char **oldargs = sh.args; int oldn = sh.nargs; char *old0 = sh.arg0;
        char *oldfn = var_get("FUNCNAME"); char *oldfnv = oldfn ? dupstr(oldfn) : NULL; var_set("FUNCNAME", fn->name, 0);
        sh.args = words + 1; sh.nargs = nw_exp - 1; sh.arg0 = argv0; sh.func_depth++;
        int frame_trace = (((sh.opt_extra & (1u << 5)) != 0) || fn->trace) ? 1 : 0;
        if (sh.func_depth < 128) { sp_ret_frame_armed[sh.func_depth] = (unsigned char)frame_trace; sp_frame_traced[sh.func_depth] = (unsigned char)frame_trace; }
        if (frame_trace) { int chain_tr = 1; for (int td = 1; td <= sh.func_depth && td < 128; td++) if (!sp_frame_traced[td]) { chain_tr = 0; break; } if (chain_tr) sp_run_debug_entry(argv0); }
        char *fp_old[32]; int fp_had[32], fp_exp[32];
        for (int fk = 0; fk < np && fk < 32; fk++) { char *ov = var_get(prefix_names[fk]); fp_had[fk] = ov != NULL; fp_old[fk] = ov ? dupstr(ov) : NULL; Var *fv = vfind(prefix_names[fk]); fp_exp[fk] = fv ? fv->exported : 0; var_set(prefix_names[fk], prefix_vals[fk], 1); }
        int call_pushed = 0;
        if (sp_call_n > 0 && sp_call_n < SP_CALL_MAX) {
            SpCallFrame *cf = &sp_calls[sp_call_n - 1]; SpCallFrame *nf = &sp_calls[sp_call_n];
            memset(nf, 0, sizeof(*nf)); snprintf(nf->name, sizeof(nf->name), "%s", fn->name);
            nf->call_line = c->line;
            nf->call_file = cf->name[0] ? cf->body_file : cf->call_file;
            nf->body_file = cf->name[0] ? cf->body_file : (cf->call_file ? cf->call_file : "bash");
            sp_call_n++; call_pushed = 1;
        }
        Local *marker = sh.locals;
        unsigned long save_scope = sp_local_cur_scope; sp_local_cur_scope = ++sp_local_scope_seq;
        int fsave[3] = { -1, -1, -1 }; int fredfail = 0;
        if (c->redirs) {
            fflush(stdout); fflush(stderr);
            for (int k = 0; k < 3; k++) fsave[k] = dup(k);
            if (apply_redirs(c->redirs) != 0) { sp_err(c->line, "redirection failed: %s", strerror(errno)); fredfail = 1; for (int k = 0; k < 3; k++) if (fsave[k] >= 0) { dup2(fsave[k], k); close(fsave[k]); fsave[k] = -1; } }
        }
        int rc = fredfail ? 1 : eval_cmd(fn->body);
        if (c->redirs && !fredfail) { fflush(stdout); for (int k = 0; k < 3; k++) if (fsave[k] >= 0) { dup2(fsave[k], k); close(fsave[k]); } }
        int ret_arm_here = (sh.func_depth > 0 && sh.func_depth < 128) ? sp_ret_frame_armed[sh.func_depth] : 0;
        if (sh.func_depth > 0 && sh.func_depth < 128) { sp_ret_frame_armed[sh.func_depth] = 0; sp_frame_traced[sh.func_depth] = 0; }
        int had_explicit_ret = sh.ret_flag;
        sh.func_depth--; if (!fredfail && had_explicit_ret) { rc = sh.ret_code; sh.ret_flag = 0; }
        if (!fredfail && ret_arm_here && sh.trap_ret && sh.trap_ret[0] && !sp_in_ret_trap) {
            char *tc = dupstr(sh.trap_ret); sp_in_ret_trap = 1; char te[256]; Cmd *tr = NULL;
            if (parse_script(tc, &tr, te, sizeof(te)) == 0) { int sv = sh.status; sh.status = had_explicit_ret ? sp_return_prev_status : rc; eval_cmd(tr); sh.status = sv; }
            sp_in_ret_trap = 0; free(tc);
        }
        while (sh.locals != marker) {
            Local *lo = sh.locals; sh.locals = lo->next;
            if (lo->canceled) { free(lo->name); free(lo->val); free(lo); continue; }
            sp_unmark_readonly(lo->name);
            sp_unmark_upper(lo->name); sp_unmark_lower(lo->name); sp_unmark_ref(lo->name);
            if (lo->had_int) sp_mark_integer(lo->name); else sp_unmark_integer(lo->name);
            if (lo->had) {
                if (lo->had_arr) { Var *lv = sp_arr_var_for_write(lo->name); sp_arr_free(lv->arr); lv->is_array = 1; lv->arr = lo->arr; lo->arr = NULL; sp_arr_sync(lv); lv->exported = lo->had_exp; if (!lo->had_exp) unsetenv(lo->name); }
                else { Var *ev = vfind(lo->name); if (ev && ev->is_array) { sp_arr_free(ev->arr); ev->arr = NULL; ev->is_array = 0; free(ev->val); ev->val = NULL; } var_set(lo->name, lo->val ? lo->val : "", 0); Var *lv = vfind(lo->name); if (lv) { lv->exported = lo->had_exp; if (!lo->had_exp) unsetenv(lo->name); } }
            }
            else { var_unset(lo->name); if (!lo->had_exp) unsetenv(lo->name); sp_unmark_integer(lo->name); }
            if (lo->had_ro) sp_mark_readonly(lo->name); else sp_unmark_readonly(lo->name);
            if (lo->had_u) sp_mark_upper(lo->name);
            if (lo->had_l) sp_mark_lower(lo->name);
            if (lo->had_ref) sp_mark_ref(lo->name);
            sp_arr_free(lo->arr); free(lo->name); free(lo->val); free(lo);
        }
        if (oldfnv) { var_set("FUNCNAME", oldfnv, 0); free(oldfnv); } else var_unset("FUNCNAME");
        if (call_pushed) sp_call_n--;
        for (int fk = 0; fk < np && fk < 32; fk++) {
            if (fp_had[fk]) { var_set(prefix_names[fk], fp_old[fk] ? fp_old[fk] : "", fp_exp[fk]); Var *fv = vfind(prefix_names[fk]); if (fv) fv->exported = fp_exp[fk]; }
            else { var_unset(prefix_names[fk]); unsetenv(prefix_names[fk]); }
            free(fp_old[fk]);
        }
        sp_local_cur_scope = save_scope;
        sp_err_trap_ran = 0;
        sh.args = oldargs; sh.nargs = oldn; sh.arg0 = old0; free(words); return rc;
    }
    if (is_builtin(argv0)) {
        int save[3] = { -1, -1, -1 };
        if (c->redirs) { fflush(stdout); fflush(stderr); for (int k = 0; k < 3; k++) save[k] = dup(k); if (apply_redirs(c->redirs) != 0) { sp_err(c->line, "redirection failed: %s", strerror(errno)); for (int k = 0; k < 3; k++) if (save[k] >= 0) { dup2(save[k], k); close(save[k]); } for (int i = 0; i < nw_exp; i++) free(words[i]); free(words); return 1; } }
        /* temporary prefix env for builtins: visible during the builtin, then restored */
        char *old_pref_vals[32]; int old_pref_had[32], old_pref_exp[32];
        for (int k = 0; k < np; k++) { char *ov = var_get(prefix_names[k]); old_pref_had[k] = ov != NULL; old_pref_vals[k] = ov ? dupstr(ov) : NULL; Var *opv = vfind(prefix_names[k]); old_pref_exp[k] = opv ? opv->exported : 0; var_set(prefix_names[k], prefix_vals[k], 0); Var *npv = vfind(prefix_names[k]); if (npv) { npv->exported = 1; setenv(prefix_names[k], prefix_vals[k], 1); } }
        fflush(stdout); int rc = builtin(words, nw_exp, c);
        for (int k = 0; k < np; k++) { if (old_pref_had[k]) { var_set(prefix_names[k], old_pref_vals[k], 0); Var *rpv = vfind(prefix_names[k]); if (rpv) rpv->exported = old_pref_exp[k]; if (old_pref_exp[k]) setenv(prefix_names[k], old_pref_vals[k], 1); else unsetenv(prefix_names[k]); } else { var_unset(prefix_names[k]); unsetenv(prefix_names[k]); } free(old_pref_vals[k]); }
        if (c->redirs) { fflush(stdout); for (int k = 0; k < 3; k++) if (save[k] >= 0) { dup2(save[k], k); close(save[k]); } }
        for (int i = 0; i < nw_exp; i++) free(words[i]); free(words); return rc;
    }
    if (exec_over_eff) words[0] = exec_over_eff;
#ifdef __ANDOC_WINDOWS__
    if (!strcmp(argv0, "sh") || !strcmp(argv0, "bash") || !strcmp(argv0, "shellpretty")) {
        NativeSnap ish_ns = sp_ns_begin();
        char **ish_rt_args = sh.args; char *ish_rt_arg0 = sh.arg0; int ish_rt_nargs = sh.nargs;
        sp_ns_as_new_process();
        for (int k = 0; k < np; k++) var_set(prefix_names[k], prefix_vals[k], 1);
        sp_prepare_redirs(c->redirs);
        int sfd[3]; for (int k = 0; k < 3; k++) sfd[k] = dup(k);
        int ish_r = 0, ish_redfail = 0;
        if (c->redirs) { fflush(stdout); fflush(stderr); if (apply_redirs(c->redirs) != 0) { sp_err(c->line, "redirection failed: %s", strerror(errno)); ish_r = 1; ish_redfail = 1; } }
        if (!ish_redfail) {
            if (!strcmp(argv0, "shellpretty") && nw_exp >= 2 && (!strcmp(words[1], "--help") || !strcmp(words[1], "-h"))) { help(); ish_r = 0; }
            else if (!strcmp(argv0, "shellpretty") && nw_exp >= 2 && !strcmp(words[1], "--version")) { printf("shellpretty 1.0\n"); ish_r = 0; }
            else if (!strcmp(argv0, "shellpretty") && nw_exp < 2) { help(); ish_r = 2; }
            else if (nw_exp >= 3 && !strcmp(words[1], "-c")) {
                sh.arg0 = nw_exp >= 4 ? words[3] : (exec_over_eff ? dupstr(exec_over_eff) : dupstr("shellpretty")); sh.args = nw_exp > 4 ? words + 4 : NULL; sh.nargs = nw_exp > 4 ? nw_exp - 4 : 0;
                var_set("BASH_EXECUTION_STRING", words[2], 0);
                char ish_err[400]; Cmd *ish_root = NULL;
                if (parse_script(words[2], &ish_root, ish_err, sizeof(ish_err)) != 0) { fprintf(stderr, "shellpretty: %s\n", ish_err); ish_r = 2; }
                else { ish_r = eval_cmd(ish_root); if (sh.exit_req) ish_r = sh.exit_code; }
            } else if (nw_exp >= 2) ish_r = run_script_child(words[1], words + 2, nw_exp - 2);
            else ish_r = 0;
        }
        fflush(stdout); fflush(stderr);
        for (int k = 0; k < 3; k++) { if (sfd[k] >= 0) { dup2(sfd[k], k); close(sfd[k]); } }
        sh.args = ish_rt_args; sh.arg0 = ish_rt_arg0; sh.nargs = ish_rt_nargs;
        int ish_code = sp_ns_end(&ish_ns, ish_r);
        sp_clear_redirs(c->redirs);
        for (int i = 0; i < nw_exp; i++) free(words[i]); free(words);
        return ish_code;
    }
#endif
#ifdef __ANDOC_WINDOWS__
    if (strcmp(argv0, "sh") && strcmp(argv0, "bash") && strcmp(argv0, "shellpretty")) {
        char nres[1400];
        int hres_ok = sp_hash_resolve(argv0, nres, sizeof(nres));
        if ((hres_ok || which_file(argv0, nres, sizeof(nres))) && is_shell_script(nres)) {
            if (!hres_ok) sp_hash_record_exec(argv0);
            if (sp_hashall_enabled()) { SpHash *hh = sp_hash_find(argv0); if (hh) hh->hits++; }
            NativeSnap sns = sp_ns_begin();
            char **srt_args = sh.args; char *srt_arg0 = sh.arg0; int srt_nargs = sh.nargs;
            sp_ns_as_new_process();
            for (int k = 0; k < np; k++) var_set(prefix_names[k], prefix_vals[k], 1);
            sp_prepare_redirs(c->redirs);
            int ssfd[3]; for (int k = 0; k < 3; k++) ssfd[k] = dup(k);
            int sr = 0, srfail = 0;
            if (c->redirs) { fflush(stdout); fflush(stderr); if (apply_redirs(c->redirs) != 0) { sp_err(c->line, "redirection failed: %s", strerror(errno)); sr = 1; srfail = 1; } }
            if (!srfail) sr = run_script_child(nres, words + 1, nw_exp - 1);
            fflush(stdout); fflush(stderr);
            for (int k = 0; k < 3; k++) { if (ssfd[k] >= 0) { dup2(ssfd[k], k); close(ssfd[k]); } }
            sh.args = srt_args; sh.arg0 = srt_arg0; sh.nargs = srt_nargs;
            int scode = sp_ns_end(&sns, sr);
            sp_clear_redirs(c->redirs);
            for (int i = 0; i < nw_exp; i++) free(words[i]); free(words);
            return scode;
        }
    }
#endif
    int line = c->line; fflush(stdout); fflush(stderr);
    sp_prepare_redirs(c->redirs);
#ifdef __ANDOC_WINDOWS__
    NativeSnap exns = sp_ns_begin();
    char **ex_pre_args = sh.args; char *ex_pre_arg0 = sh.arg0; int ex_pre_nargs = sh.nargs;
#endif
    if (sp_hashall_enabled()) { sp_hash_record_exec(argv0); { SpHash *hh = sp_hash_find(argv0); if (hh) hh->hits++; } }
    pid_t pid = fork();
    if (pid == 0) {
        sp_enter_child();
        if (apply_redirs(c->redirs) != 0) { sp_err(line, "redirection failed: %s", strerror(errno)); _exit(1); }
        if (sp_exec_clear_env_flag) { for (Var *cv = sh.vars; cv; cv = cv->next) cv->exported = 0; clearenv(); }
        for (int k = 0; k < np; k++) { var_set(prefix_names[k], prefix_vals[k], 1); setenv(prefix_names[k], prefix_vals[k], 1); }
        for (Var *v = sh.vars; v; v = v->next) if (v->exported) setenv(v->name, v->val, 1);
        sp_ns_as_new_process();
        if (!strcmp(argv0, "sh") || !strcmp(argv0, "bash") || !strcmp(argv0, "shellpretty")) {
            if (!strcmp(argv0, "shellpretty") && nw_exp >= 2 && (!strcmp(words[1], "--help") || !strcmp(words[1], "-h"))) { help(); fflush(stdout); child_exit(0); }
            if (!strcmp(argv0, "shellpretty") && nw_exp >= 2 && !strcmp(words[1], "--version")) { printf("shellpretty 1.0\n"); fflush(stdout); child_exit(0); }
            if (!strcmp(argv0, "shellpretty") && nw_exp < 2) { help(); fflush(stdout); child_exit(2); }
            if (nw_exp >= 3 && !strcmp(words[1], "-c")) { sh.arg0 = nw_exp >= 4 ? words[3] : (exec_over_eff ? dupstr(exec_over_eff) : pc_strdup("shellpretty")); sh.args = nw_exp > 4 ? words + 4 : NULL; sh.nargs = nw_exp > 4 ? nw_exp - 4 : 0; var_set("BASH_EXECUTION_STRING", words[2], 0); char e[400]; Cmd *r = NULL; if (parse_script(words[2], &r, e, sizeof(e)) != 0) { fprintf(stderr, "shellpretty: %s\n", e); child_exit(2); } int rc = eval_cmd(r); child_exit(sh.exit_req ? sh.exit_code : rc); }
            if (nw_exp >= 2) child_exit(run_script_child(words[1], words + 2, nw_exp - 2));
            _exit(0);
        }
        char resolved[1400]; int is_script = 0;
        if (sp_hash_resolve(argv0, resolved, sizeof(resolved)) || which_file(argv0, resolved, sizeof(resolved))) {
            size_t rl = strlen(resolved); const char *ext = strrchr(resolved, '.');
            if ((ext && (!strcmp(ext, ".cmd") || !strcmp(ext, ".bat") || !strcmp(ext, ".ps1"))) ) { sp_err(line, "%s: cannot execute a %s script directly", resolved, ext); _exit(126); }
            is_script = is_shell_script(resolved);
            if (!is_script) {
                if (access(resolved, X_OK) != 0) { int ae = errno; sp_err(line, "%s: cannot execute: %s", resolved, strerror(ae)); _exit(ae == ENOENT ? 127 : 126); }
                execv(resolved, words); sp_err(line, "%s: %s", resolved, strerror(errno)); _exit(errno == ENOENT ? 127 : 126);
            }
        }
        if (is_script) child_exit(run_script_child(resolved, words + 1, nw_exp - 1));
        if (is_applet(argv0)) {
            char *pb = prettybox_path(); if (!pb) { sp_err(line, "%s: command not found", argv0); _exit(127); }
            char **av = calloc((size_t)nw_exp + 2, sizeof(char *)); av[0] = pb; for (int i = 0; i < nw_exp; i++) av[i + 1] = words[i];
            execv(pb, av); sp_err(line, "%s: %s", pb, strerror(errno)); _exit(errno == ENOENT ? 127 : 126);
        }
        sp_err(line, "%s: command not found", argv0); _exit(127);
    }
    sp_add_kid(pid); int st = 0; waitpid(pid, &st, 0); sp_del_kid(pid);
#ifdef __ANDOC_WINDOWS__
    sh.args = ex_pre_args; sh.arg0 = ex_pre_arg0; sh.nargs = ex_pre_nargs;
#endif
    for (int i = 0; i < nw_exp; i++) free(words[i]); free(words);
    int erc = 1; if (WIFEXITED(st)) erc = WEXITSTATUS(st); else if (WIFSIGNALED(st)) erc = 128 + WTERMSIG(st);
#ifdef __ANDOC_WINDOWS__
    int nrc = sp_ns_end(&exns, erc);
    sp_clear_redirs(c->redirs);
    return nrc;
#else
    sp_clear_redirs(c->redirs);
    return erc;
#endif
}

static int with_redirs(Cmd *c, int (*fn)(Cmd *), Cmd *arg)
{
    if (!c->redirs) return fn(arg);
    int save[3]; for (int k = 0; k < 3; k++) save[k] = dup(k);
    if (apply_redirs(c->redirs) != 0) { sp_err(c->line, "redirection failed: %s", strerror(errno)); for (int k = 0; k < 3; k++) { dup2(save[k], k); close(save[k]); } return 1; }
    fflush(stdout); int rc = fn(arg); fflush(stdout);
    for (int k = 0; k < 3; k++) { dup2(save[k], k); close(save[k]); }
    return rc;
}
#ifdef __ANDOC_WINDOWS__
#define SP_PIPE_MAX 16
#define SP_PIPE_MAX_REDIRS 16
typedef struct { int kind; char *path; } SpawnRedir;
typedef struct { char **argv; int nstrings; char *path; SpawnRedir redirs[SP_PIPE_MAX_REDIRS]; int nredirs; char *pnames[16]; char *pvals[16]; int npref; } SpawnStage;

static void sp_pipe_free(SpawnStage *ss, int ns)
{
    for (int i = 0; i < ns; i++) {
        if (ss[i].argv) { for (int k = 0; k < ss[i].nstrings; k++) free(ss[i].argv[k]); free(ss[i].argv); ss[i].argv = NULL; }
        free(ss[i].path); ss[i].path = NULL;
        for (int k = 0; k < ss[i].nredirs; k++) { free(ss[i].redirs[k].path); ss[i].redirs[k].path = NULL; }
        ss[i].nredirs = 0;
        for (int k = 0; k < ss[i].npref; k++) { free(ss[i].pnames[k]); free(ss[i].pvals[k]); ss[i].pnames[k] = NULL; ss[i].pvals[k] = NULL; }
        ss[i].npref = 0;
    }
}

static int sp_pipe_stage_ok(Cmd *st)
{
    if (!st || st->kind != C_SIMPLE || st->nw <= 0) return 0;
    int nr = 0;
    for (Redir *r = st->redirs; r; r = r->next) {
        if (nr >= SP_PIPE_MAX_REDIRS) return 0;
        if (r->kind == 6 || r->kind == 7) { nr++; continue; }
        if (r->kind == 9) { if (!r->target || r->fd != 0) return 0; nr++; continue; }
        if (r->kind == 10 || r->kind == 11) { nr++; continue; }
        if (r->kind == 1 || r->kind == 2 || r->kind == 3 || r->kind == 4 || r->kind == 5 || r->kind == 8) { if (!r->target) return 0; nr++; continue; }
        return 0;
    }
    return 1;
}

static char *sp_self_exe(void)
{
    char buf[1400]; ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) { buf[n] = 0; return dupstr(buf); }
    if (g_self_path && *g_self_path) return dupstr(g_self_path);
    const char *e = getenv("SHELLPRETTY_EXE"); if (e && *e) return dupstr(e);
    return NULL;
}

static char *sp_quote_argv(char **argv, int n)
{
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    for (int i = 0; i < n; i++) {
        if (i) pc_buf_appendc(&b, ' ');
        pc_buf_appendc(&b, '\'');
        for (const char *q = argv[i]; *q; q++) { if (*q == '\'') pc_buf_append(&b, "'\\''", 4); else pc_buf_appendc(&b, *q); }
        pc_buf_appendc(&b, '\'');
    }
    size_t l = b.len; char *r = pc_buf_take(&b, &l);
    return r ? r : dupstr("''");
}

static int sp_pipe_stage_classify(SpawnStage *ss, const char *pb)
{
    char *name = ss->argv[0];
    if (!strcmp(name, "sh") || !strcmp(name, "bash") || !strcmp(name, "shellpretty")) return 0;
    for (Func *fn = sh.funcs; fn; fn = fn->next) if (!strcmp(fn->name, name)) return 0;
    int map_builtin = 0;
    if (!strcmp(name, "true") || !strcmp(name, "false")) map_builtin = 1;
    else if (!strcmp(name, "printf") || !strcmp(name, "echo")) {
        /* Use shellpretty's own builtin via a fresh self-child so escapes (%b, octal, \u/\U)
           and modifiers match direct builtin semantics; prettybox's applets differ. */
        map_builtin = 0;
    }
    if (map_builtin) {
        if (!pb) return 0;
        int n = 0; while (ss->argv[n]) n++;
        char **av = (char **)calloc((size_t)n + 2, sizeof(char *));
        av[0] = dupstr(pb); for (int i = 0; i < n; i++) av[i + 1] = ss->argv[i];
        free(ss->argv); ss->argv = av; ss->nstrings = n + 1;
        ss->path = dupstr(pb);
        return 1;
    }
    if (is_builtin(name)) {
        if (!strcmp(name, "eval") || !strcmp(name, "source") || !strcmp(name, ".") || !strcmp(name, "type") || !strcmp(name, "command") || !strcmp(name, "break") || !strcmp(name, "continue")) return 0;
        char *exe = sp_self_exe(); if (!exe) return 0;
        char *cmd = sp_quote_argv(ss->argv, ss->nstrings);
        for (int k = 0; k < ss->nstrings; k++) free(ss->argv[k]); free(ss->argv);
        ss->argv = (char **)calloc(4, sizeof(char *)); ss->argv[0] = exe; ss->argv[1] = dupstr("-c"); ss->argv[2] = cmd; ss->argv[3] = NULL;
        ss->nstrings = 3; ss->path = dupstr(exe);
        return 1;
    }
    char resolved[1400];
    int hashed = sp_hash_lookup(name, resolved, sizeof(resolved));
    if (!hashed && is_applet(name)) {
        if (!pb) return 0;
        int n = 0; while (ss->argv[n]) n++;
        char **av = (char **)calloc((size_t)n + 2, sizeof(char *));
        av[0] = dupstr(pb); for (int i = 0; i < n; i++) av[i + 1] = ss->argv[i];
        free(ss->argv); ss->argv = av; ss->nstrings = n + 1;
        ss->path = dupstr(pb);
        return 1;
    }
    if (!hashed && !which_file(name, resolved, sizeof(resolved))) return 0;
    if (is_shell_script(resolved)) {
        char *exe = sp_self_exe(); if (!exe) return 0;
        int n = ss->nstrings;
        char **av = (char **)calloc((size_t)n + 2, sizeof(char *));
        av[0] = exe; av[1] = dupstr(resolved);
        for (int i = 1; i < n; i++) av[i + 1] = ss->argv[i];
        free(ss->argv[0]); free(ss->argv);
        ss->argv = av; ss->nstrings = n + 1; ss->path = dupstr(exe);
        return 1;
    }
    ss->path = dupstr(resolved);
    return 1;
}

static int native_spawn_pipeline(Cmd *c, int *handled)
{
    *handled = 0;
    fflush(stdout); fflush(stderr);
    Cmd *todo[64]; int nt = 0; Cmd *stages[SP_PIPE_MAX]; int ns = 0;
    todo[nt++] = c;
    while (nt > 0) {
        Cmd *x = todo[--nt];
        if (x->kind == C_PIPE) {
            if (nt + 2 > 64) return -1;
            if (x->right) todo[nt++] = x->right;
            if (x->left) todo[nt++] = x->left;
        } else {
            if (ns >= SP_PIPE_MAX) return -1;
            stages[ns++] = x;
        }
    }
    if (ns < 2) return -1;
    SpawnStage ss[SP_PIPE_MAX]; memset(ss, 0, sizeof(ss));
    for (int i = 0; i < ns; i++) if (!sp_pipe_stage_ok(stages[i])) return -1;
    for (int i = 0; i < ns; i++) {
        int first_cmd = 0;
        for (int j = 0; j < stages[i]->nw; j++) {
            const char *r = stages[i]->words[j].raw; const char *eq = strchr(r, '=');
            if (!eq || eq == r) break;
            int valid = 1; for (const char *q = r; q < eq; q++) if (!isalnum((unsigned char)*q) && *q != '_') { valid = 0; break; }
            if (!valid) break;
            if (ss[i].npref >= 16) { sp_pipe_free(ss, i + 1); return -1; }
            char *val = expand_one(eq + 1);
            if (sh.exit_req) { free(val); sp_pipe_free(ss, i + 1); *handled = 1; return sh.exit_code; }
            size_t nl = (size_t)(eq - r); char *nm = (char *)malloc(nl + 1); memcpy(nm, r, nl); nm[nl] = 0;
            ss[i].pnames[ss[i].npref] = nm; ss[i].pvals[ss[i].npref] = val; ss[i].npref++;
            first_cmd++;
        }
        if (first_cmd >= stages[i]->nw) {
            char *aexe = sp_self_exe();
            if (!aexe) { sp_pipe_free(ss, i + 1); return -1; }
            ss[i].argv = (char **)calloc(4, sizeof(char *));
            ss[i].argv[0] = aexe; ss[i].argv[1] = dupstr("-c"); ss[i].argv[2] = dupstr(":"); ss[i].argv[3] = NULL;
            ss[i].nstrings = 3; ss[i].path = dupstr(aexe);
        } else {
            int n = 0; char **av = NULL;
            n = expand_words(stages[i]->words + first_cmd, stages[i]->nw - first_cmd, &av);
            if (n < 0) { sh.exit_req = 0; sh.exit_code = 0; char *aexe = sp_self_exe(); if (!aexe) { sp_pipe_free(ss, i + 1); return -1; } ss[i].argv = (char **)calloc(4, sizeof(char *)); ss[i].argv[0] = aexe; ss[i].argv[1] = dupstr("-c"); ss[i].argv[2] = dupstr("exit 1"); ss[i].argv[3] = NULL; ss[i].nstrings = 3; ss[i].path = dupstr(aexe); continue; }
            if (sh.exit_req) {
                if (av) { for (int k = 0; k < n; k++) free(av[k]); free(av); }
                sp_pipe_free(ss, i + 1); *handled = 1; return sh.exit_code;
            }
            if (n <= 0 || !av || !av[0]) {
                if (av) { for (int k = 0; k < n; k++) free(av[k]); free(av); }
                sp_pipe_free(ss, i + 1); return -1;
            }
            ss[i].argv = (char **)calloc((size_t)n + 1, sizeof(char *));
            for (int k = 0; k < n; k++) ss[i].argv[k] = av[k];
            free(av); ss[i].nstrings = n;
        }
        int ri = 0;
        for (Redir *r = stages[i]->redirs; r; r = r->next) {
            SpawnRedir *rd = &ss[i].redirs[ri++];
            rd->kind = r->kind; rd->path = NULL; ss[i].nredirs = ri;
            if (r->kind == 1 || r->kind == 2 || r->kind == 3 || r->kind == 4 || r->kind == 5 || r->kind == 8) {
                char *t = expand_one(r->target->raw);
                if (sh.exit_req) { free(t); sp_pipe_free(ss, i + 1); *handled = 1; return sh.exit_code; }
                if (!t || !*t) { free(t); sp_pipe_free(ss, i + 1); return -1; }
                rd->path = t;
            }
            else if (r->kind == 9) {
                char *t = expand_one(r->target->raw);
                if (sh.exit_req) { free(t); sp_pipe_free(ss, i + 1); *handled = 1; return sh.exit_code; }
                if (!t) { sp_pipe_free(ss, i + 1); return -1; }
                size_t tl = strlen(t); char *body = (char *)malloc(tl + 2); memcpy(body, t, tl); body[tl] = '\n'; body[tl + 1] = 0; free(t);
                rd->path = body;
            }
            else if (r->kind == 10 || r->kind == 11) {
                char *body = r->here_expand ? expand_heredoc(r->here ? r->here : "") : dupstr(r->here ? r->here : "");
                if (sh.exit_req) { free(body); sp_pipe_free(ss, i + 1); *handled = 1; return sh.exit_code; }
                rd->path = body ? body : dupstr("");
            }
        }
    }
    if (sh.opt_x && !sp_in_ps4_expand) {
        for (int ti = 0; ti < ns; ti++) {
            for (int pk = 0; pk < ss[ti].npref; pk++) { PcBuf ab; memset(&ab, 0, sizeof(ab)); pc_buf_init(&ab); pc_buf_append(&ab, ss[ti].pnames[pk], strlen(ss[ti].pnames[pk])); pc_buf_appendc(&ab, '='); pc_buf_append(&ab, ss[ti].pvals[pk], strlen(ss[ti].pvals[pk])); if (ab.s) ab.s[ab.len] = 0; sp_trace_emit_line(ab.s ? ab.s : ""); pc_buf_free(&ab); }
            PcBuf cb; memset(&cb, 0, sizeof(cb)); pc_buf_init(&cb);
            for (int ak = 0; ak < ss[ti].nstrings; ak++) { if (ak) pc_buf_appendc(&cb, ' '); pc_buf_append(&cb, ss[ti].argv[ak], strlen(ss[ti].argv[ak])); }
            if (!cb.s) pc_buf_init(&cb); if (cb.s) cb.s[cb.len] = 0;
            sp_trace_emit_line(cb.s ? cb.s : ""); pc_buf_free(&cb);
        }
    }
    char *pb = prettybox_path();
    int ok = 1;
    for (int i = 0; i < ns && ok; i++) if (!sp_pipe_stage_classify(&ss[i], pb)) ok = 0;
    if (!ok) { sp_pipe_free(ss, ns); return -1; }
    unsigned char npdbg[SP_PIPE_MAX]; memset(npdbg, 0, sizeof(npdbg));
    for (int di = 0; di < ns; di++) sp_pipe_debug_prepare_stage(stages[di], &npdbg[di]);
    fflush(stdout); fflush(stderr);
    var_export_all();
    int pipes[SP_PIPE_MAX - 1][2]; int made = 0; int fail = 0;
    for (int i = 0; i < ns - 1; i++) { if (pipe(pipes[i]) != 0) { fail = 1; break; } made++; }
    if (fail) {
        for (int i = 0; i < made; i++) { close(pipes[i][0]); close(pipes[i][1]); }
        sp_pipe_free(ss, ns); return -1;
    }
    pid_t pids[SP_PIPE_MAX]; int spawned = 0; int spawn_fail = 0;
    for (int i = 0; i < ns; i++) {
        posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
        if (i > 0) posix_spawn_file_actions_adddup2(&fa, pipes[i - 1][0], 0);
        if (i < ns - 1) posix_spawn_file_actions_adddup2(&fa, pipes[i][1], 1);
        for (int j = 0; j < ns - 1; j++) { posix_spawn_file_actions_addclose(&fa, pipes[j][0]); posix_spawn_file_actions_addclose(&fa, pipes[j][1]); }
        int sp_appfd[SP_PIPE_MAX_REDIRS]; int sp_napp = 0; int sp_redfail = 0;
        for (int k = 0; k < ss[i].nredirs; k++) {
            SpawnRedir *rd = &ss[i].redirs[k];
            if (rd->kind == 9 || rd->kind == 10 || rd->kind == 11) {
                int afd = make_mem_input(rd->path ? rd->path : "", strlen(rd->path ? rd->path : ""));
                if (afd < 0) { sp_redfail = 1; break; }
                posix_spawn_file_actions_adddup2(&fa, afd, 0);
                posix_spawn_file_actions_addclose(&fa, afd);
                sp_appfd[sp_napp++] = afd;
                continue;
            }
            int rd_null = rd->path && !strcmp(rd->path, "/dev/null");
            if (rd->kind == 1 && rd_null) {
                int afd = make_mem_input("", 0);
                if (afd < 0) { sp_redfail = 1; break; }
                posix_spawn_file_actions_adddup2(&fa, afd, 0);
                posix_spawn_file_actions_addclose(&fa, afd);
                sp_appfd[sp_napp++] = afd;
            }
            else if (rd_null && (rd->kind == 2 || rd->kind == 3 || rd->kind == 4 || rd->kind == 5 || rd->kind == 8)) {
                int afd = null_write_fd();
                if (afd < 0) { sp_redfail = 1; break; }
                int wtgt = (rd->kind == 2 || rd->kind == 3 || rd->kind == 8) ? 1 : 2;
                posix_spawn_file_actions_adddup2(&fa, afd, wtgt);
                if (rd->kind == 8) posix_spawn_file_actions_adddup2(&fa, afd, 2);
                posix_spawn_file_actions_addclose(&fa, afd);
                sp_appfd[sp_napp++] = afd;
            }
            else if (rd->kind == 3 || rd->kind == 5) {
                int afd = open(rd->path, O_WRONLY | O_CREAT, 0666);
                if (afd < 0) { sp_redfail = 1; break; }
                lseek(afd, 0, SEEK_END);
                int tgt = rd->kind == 3 ? 1 : 2;
                posix_spawn_file_actions_adddup2(&fa, afd, tgt);
                posix_spawn_file_actions_addclose(&fa, afd);
                sp_appfd[sp_napp++] = afd;
            }
            else if (rd->kind == 1) posix_spawn_file_actions_addopen(&fa, 0, rd->path, O_RDONLY, 0666);
            else if (rd->kind == 2) posix_spawn_file_actions_addopen(&fa, 1, rd->path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            else if (rd->kind == 4) posix_spawn_file_actions_addopen(&fa, 2, rd->path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            else if (rd->kind == 6) posix_spawn_file_actions_adddup2(&fa, 1, 2);
            else if (rd->kind == 7) posix_spawn_file_actions_adddup2(&fa, 2, 1);
            else if (rd->kind == 8) { posix_spawn_file_actions_addopen(&fa, 1, rd->path, O_WRONLY | O_CREAT | O_TRUNC, 0666); posix_spawn_file_actions_adddup2(&fa, 1, 2); }
        }
        if (sp_redfail) { posix_spawn_file_actions_destroy(&fa); for (int k = 0; k < sp_napp; k++) close(sp_appfd[k]); spawn_fail = 1; break; }
        char *envold[16]; int envhad[16];
        for (int k = 0; k < ss[i].npref; k++) {
            const char *ov = getenv(ss[i].pnames[k]); envhad[k] = ov != NULL; envold[k] = ov ? dupstr(ov) : NULL;
            setenv(ss[i].pnames[k], ss[i].pvals[k], 1);
        }
        char *selfx = sp_self_exe(); int selfstage = selfx && ss[i].path && !strcmp(selfx, ss[i].path); free(selfx);
        const char *markold = selfstage ? getenv("SHELLPRETTY_INTERNAL_STAGE") : NULL; char *marksave = markold ? dupstr(markold) : NULL;
        if (selfstage) setenv("SHELLPRETTY_INTERNAL_STAGE", "1", 1);
        pid_t pid = 0; int sr = posix_spawn(&pid, ss[i].path, &fa, NULL, ss[i].argv, environ);
        if (selfstage) { if (marksave) setenv("SHELLPRETTY_INTERNAL_STAGE", marksave, 1); else unsetenv("SHELLPRETTY_INTERNAL_STAGE"); }
        free(marksave);
        for (int k = 0; k < ss[i].npref; k++) {
            if (envhad[k]) setenv(ss[i].pnames[k], envold[k], 1); else unsetenv(ss[i].pnames[k]);
            free(envold[k]);
        }
        posix_spawn_file_actions_destroy(&fa);
        for (int k = 0; k < sp_napp; k++) close(sp_appfd[k]);
        if (sr != 0) { spawn_fail = 1; break; }
        pids[spawned++] = pid; sp_add_kid(pid);
    }
    for (int i = 0; i < ns - 1; i++) { close(pipes[i][0]); close(pipes[i][1]); }
    if (spawn_fail) {
        for (int i = 0; i < spawned; i++) { kill(pids[i], SIGKILL); }
    }
    int r[SP_PIPE_MAX]; for (int i = 0; i < SP_PIPE_MAX; i++) r[i] = 1;
    for (int i = 0; i < spawned; i++) {
        int st = 0; waitpid(pids[i], &st, 0); sp_del_kid(pids[i]);
        r[i] = WIFEXITED(st) ? WEXITSTATUS(st) : (WIFSIGNALED(st) ? 128 + WTERMSIG(st) : 1);
    }
    sp_pipe_free(ss, ns);
    *handled = 1;
    if (spawn_fail) { sp_err(c->line, "pipeline: cannot start process"); return 126; }
    sp_set_pipestatus(r, ns);
    if (sh.pipefail) { for (int i = ns - 1; i >= 0; i--) if (r[i] != 0) return r[i]; return 0; }
    return r[ns - 1];
}
static int sp_bg_ser_redirs(PcBuf *b, Cmd *c)
{
    for (Redir *r = c->redirs; r; r = r->next) {
        switch (r->kind) {
        case 1: case 2: case 3: case 4: case 5: case 8: case 9:
            if (!r->target || !r->target->raw) return 0;
            if (r->kind == 1) pc_buf_append(b, " < ", 3); else if (r->kind == 2) pc_buf_append(b, " > ", 3);
            else if (r->kind == 3) pc_buf_append(b, " >> ", 4); else if (r->kind == 4) pc_buf_append(b, " 2> ", 4);
            else if (r->kind == 5) pc_buf_append(b, " 2>> ", 5); else if (r->kind == 8) pc_buf_append(b, " &> ", 4);
            else pc_buf_append(b, " <<< ", 5);
            pc_buf_append(b, r->target->raw, strlen(r->target->raw)); break;
        case 6: pc_buf_append(b, " 2>&1", 5); break;
        case 7: pc_buf_append(b, " >&2", 4); break;
        default: return 0;
        }
    }
    return 1;
}
static int sp_bg_ser_cmd(PcBuf *b, Cmd *c)
{
    if (!c) return 0;
    if (c->kind == C_SIMPLE) {
        for (int i = 0; i < c->nw; i++) { if (i) pc_buf_appendc(b, ' '); pc_buf_append(b, c->words[i].raw, strlen(c->words[i].raw)); }
        if (c->neg) { } return sp_bg_ser_redirs(b, c);
    }
    if (c->kind == C_LIST || c->kind == C_PIPE || c->kind == C_AND || c->kind == C_OR) {
        if (!sp_bg_ser_cmd(b, c->left)) return 0;
        pc_buf_append(b, c->kind == C_LIST ? " ; " : c->kind == C_PIPE ? " | " : c->kind == C_AND ? " && " : " || ", c->kind == C_LIST ? 3 : c->kind == C_PIPE ? 3 : 4);
        return sp_bg_ser_cmd(b, c->right);
    }
    if (c->kind == C_GROUP || c->kind == C_SUBSHELL) {
        pc_buf_append(b, c->kind == C_GROUP ? "{ " : "( ", 2);
        if (!sp_bg_ser_cmd(b, c->left)) return 0;
        pc_buf_append(b, c->kind == C_GROUP ? " ; }" : " )", c->kind == C_GROUP ? 4 : 2); return sp_bg_ser_redirs(b, c);
    }
    return 0;
}
static void sp_put_quoted(const char *v) { putchar('\''); for (; *v; v++) if (*v == '\'') fputs("'\\''", stdout); else putchar(*v); putchar('\''); }
/* The job runs in a new process, which a forked child would not need to be told about:
 * unexported variables, functions, arguments and options. They are written in front of the job. */
static void sp_bg_write_state(void)
{
    static const char *own[] = { "BASH", "BASH_VERSION", "BASH_VERSINFO", "BASH_EXECUTION_STRING", "SHLVL", "PWD", "_" };
    for (Var *v = sh.vars; v; v = v->next) {
        int skip = v->exported; for (size_t k = 0; k < sizeof(own) / sizeof(own[0]); k++) if (!strcmp(v->name, own[k])) skip = 1;
        if (!skip) sp_print_var_decl(v->name, "declare");
    }
    for (Func *f = sh.funcs; f; f = f->next) { int dup = 0; for (Func *g = sh.funcs; g != f; g = g->next) if (!strcmp(g->name, f->name)) dup = 1; if (!dup) { sp_print_func_def(f); sp_print_func_attr(f); } }
    printf("set --"); for (int i = 0; i < sh.nargs; i++) { putchar(' '); sp_put_quoted(sh.args[i]); } putchar('\n');
    if (sh.opt_u) puts("set -u"); if (sh.opt_f) puts("set -f"); if (sh.opt_C) puts("set -C"); if (sh.pipefail) puts("set -o pipefail"); if (sh.opt_e) puts("set -e"); if (sh.opt_x) puts("set -x");
}
static int native_bg_spawn(Cmd *c, pid_t *out)
{
    static unsigned long seq = 0; char path[1400]; PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    while (c->kind == C_SUBSHELL && !c->redirs && !c->neg) c = c->left;   /* the new process is the subshell */
    int pretty = sp_pretty_supported(c); if (!pretty && !sp_bg_ser_cmd(&b, c)) { pc_buf_free(&b); return 0; }
    char *exe = sp_self_exe(); if (!exe || sp_temp_path("job", ++seq, path, sizeof(path)) != 0) { free(exe); pc_buf_free(&b); return 0; }
    fflush(stdout); fflush(stderr); var_export_all();
    int saved = dup(1), fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (saved < 0 || fd < 0) { if (saved >= 0) close(saved); if (fd >= 0) close(fd); free(exe); pc_buf_free(&b); return 0; }
    dup2(fd, 1); close(fd);
    sp_bg_write_state(); if (pretty) sp_pretty_stmt(c, 0, 0); else { fwrite(b.s, 1, b.len, stdout); putchar('\n'); }
    fflush(stdout); dup2(saved, 1); close(saved);
    char *av[4]; av[0] = exe; av[1] = (char *)"-c"; av[2] = (char *)":"; av[3] = NULL;
    setenv("SHELLPRETTY_INTERNAL_JOB", path, 1); pid_t pid = 0; int sr = posix_spawn(&pid, exe, NULL, NULL, av, environ); unsetenv("SHELLPRETTY_INTERNAL_JOB");
    free(exe); pc_buf_free(&b); if (sr != 0) { unlink(path); return 0; }
    *out = pid; return 1;
}
#endif

static int sp_loop_step(void)
{
    if (sh.cont > 0) { sh.cont--; return sh.cont == 0 ? 1 : 2; }
    if (sh.brk > 0) { sh.brk--; return 2; }
    return 0;
}

static void sp_debug_append_redirs(Cmd *c, PcBuf *b)
{
    if (!c) return;
    for (Redir *r = c->redirs; r; r = r->next) {
        char op[80]; op[0] = 0; const char *after = NULL; int spaced = 1;
        const char *tg = (r->target && r->target->raw) ? r->target->raw : "";
        switch (r->kind) {
        case 1: if (r->fd > 0) snprintf(op, sizeof(op), "%d< ", r->fd); else snprintf(op, sizeof(op), "< "); after = tg; break;
        case 2: if (r->fd == 1) snprintf(op, sizeof(op), "> "); else snprintf(op, sizeof(op), "%d> ", r->fd); after = tg; break;
        case 18: if (r->fdvar) snprintf(op, sizeof(op), "{%s}>| ", r->fdvar); else if (r->fd == 1) snprintf(op, sizeof(op), ">| "); else snprintf(op, sizeof(op), "%d>| ", r->fd); after = tg; break;
        case 3: if (r->fd == 1) snprintf(op, sizeof(op), ">> "); else snprintf(op, sizeof(op), "%d>> ", r->fd); after = tg; break;
        case 4: snprintf(op, sizeof(op), "%d> ", r->fd); after = tg; break;
        case 5: snprintf(op, sizeof(op), "%d>> ", r->fd); after = tg; break;
        case 6: snprintf(op, sizeof(op), "%d>&1", r->fd); spaced = 0; break;
        case 7: snprintf(op, sizeof(op), "%d>&2", r->fd); spaced = 0; break;
        case 8: snprintf(op, sizeof(op), "&> "); after = tg; break;
        case 9: if (r->fd > 0) snprintf(op, sizeof(op), "%d<<< ", r->fd); else snprintf(op, sizeof(op), "<<< "); after = tg; break;
        case 10: case 11: if (r->fd > 0) snprintf(op, sizeof(op), "%d<<", r->fd); else snprintf(op, sizeof(op), "<<"); spaced = 0; after = tg; break;
        case 12: if (r->fdvar) snprintf(op, sizeof(op), "{%s}> ", r->fdvar); else if (r->fd == 1) snprintf(op, sizeof(op), "> "); else snprintf(op, sizeof(op), "%d> ", r->fd); after = tg; break;
        case 13: if (r->fdvar) snprintf(op, sizeof(op), "{%s}>> ", r->fdvar); else if (r->fd == 1) snprintf(op, sizeof(op), ">> "); else snprintf(op, sizeof(op), "%d>> ", r->fd); after = tg; break;
        case 14: if (r->fdvar) snprintf(op, sizeof(op), "{%s}< ", r->fdvar); else if (r->fd == 0) snprintf(op, sizeof(op), "< "); else snprintf(op, sizeof(op), "%d< ", r->fd); after = tg; break;
        case 15: if (r->fdvar) snprintf(op, sizeof(op), "{%s}>&", r->fdvar); else snprintf(op, sizeof(op), "%d>&", r->fd); spaced = 0; after = tg; break;
        case 16: if (r->fdvar) snprintf(op, sizeof(op), "{%s}<&", r->fdvar); else snprintf(op, sizeof(op), "%d<&", r->fd); spaced = 0; after = tg; break;
        case 17: if (r->fdvar) snprintf(op, sizeof(op), "{%s}>&-", r->fdvar); else snprintf(op, sizeof(op), "%d>&-", r->fd); spaced = 0; break;
        default: break;
        }
        if (!op[0]) continue;
        pc_buf_appendc(b, ' '); pc_buf_append(b, op, strlen(op)); if (after && *after) pc_buf_append(b, after, strlen(after));
        (void)spaced;
    }
}
static char *sp_cmd_debug_text(Cmd *c)
{
    PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
    if (!c) { pc_buf_appendc(&b, '\0'); return b.s; }
    if (c->kind == C_SIMPLE || c->kind == C_TEST2) {
        if (c->kind == C_TEST2) pc_buf_append(&b, "[[", 2);
        for (int i = 0; i < c->nw; i++) { if (c->kind == C_TEST2 || i) pc_buf_appendc(&b, ' '); pc_buf_append(&b, c->words[i].raw, strlen(c->words[i].raw)); }
        if (c->kind == C_TEST2) pc_buf_append(&b, " ]]", 3);
        sp_debug_append_redirs(c, &b);
    } else if (c->kind == C_ARITH_CMD) {
        const char *araw = c->a1 ? c->a1 : "";
        if (*araw) { pc_buf_append(&b, "((", 2); pc_buf_append(&b, araw, strlen(araw)); pc_buf_append(&b, "))", 2); }
        else pc_buf_append(&b, "((1))", 5);
    } else if (c->kind == C_SUBSHELL && c->left) {
        char *inner = sp_cmd_debug_text(c->left); pc_buf_append(&b, "( ", 2); if (inner) pc_buf_append(&b, inner, strlen(inner)); pc_buf_append(&b, " )", 2); free(inner);
    } else if (c->kind == C_GROUP && c->left) {
        char *inner = sp_cmd_debug_text(c->left); pc_buf_append(&b, "{ ", 2); if (inner) pc_buf_append(&b, inner, strlen(inner)); pc_buf_append(&b, "; }", 3); free(inner);
    } else if (c->kind == C_PIPE) {
        char *a = c->left ? sp_cmd_debug_text(c->left) : NULL; char *d = c->right ? sp_cmd_debug_text(c->right) : NULL;
        if (a) pc_buf_append(&b, a, strlen(a)); pc_buf_append(&b, " | ", 3); if (d) pc_buf_append(&b, d, strlen(d)); free(a); free(d);
    }
    pc_buf_appendc(&b, '\0'); return b.s;
}
static void sp_pipe_debug_prepare_stage(Cmd *st, unsigned char *emitted)
{
    if (!st || st->kind != C_SIMPLE || st->nw <= 0) return;
    char *txt = sp_cmd_debug_text(st); if (!txt) return;
    var_set("BASH_COMMAND", txt, 0);
    if (sp_debug_allowed_now()) { sp_run_debug_entry(txt); *emitted = 1; }
    free(txt);
}
static int sp_time_check_fmt(const char *fmt, char *bad)
{
    for (const char *p = fmt; *p;) {
        if (*p != '%') { p++; continue; }
        p++;
        if (*p == '%') { p++; continue; }
        if (isdigit((unsigned char)*p)) p++;
        if (*p == 'l') p++;
        if (*p != 'R' && *p != 'U' && *p != 'S' && *p != 'P') { *bad = *p ? *p : '?'; return 0; }
        p++;
    }
    return 1;
}
static void sp_time_render(FILE *out, const char *fmt, double realv, double userv, double sysv)
{
    for (const char *p = fmt; *p;) {
        if (*p != '%') { fputc(*p++, out); continue; }
        p++;
        if (*p == '%') { fputc('%', out); p++; continue; }
        int prec = -1; if (isdigit((unsigned char)*p)) prec = *p++ - '0';
        int lng = 0; if (*p == 'l') { lng = 1; p++; }
        char c = *p++;
        double val = c == 'R' ? realv : c == 'U' ? userv : c == 'S' ? sysv : (realv > 0.0 ? (userv + sysv) * 100.0 / realv : 0.0);
        if (prec < 0) prec = c == 'P' ? 2 : 3;
        if (c == 'P') fprintf(out, "%.*f", prec, val);
        else if (lng) { long minutes = (long)(val / 60.0); double secs = val - (double)minutes * 60.0; if (secs < 0.0) secs = 0.0; fprintf(out, "%ldm%.*fs", minutes, prec, secs); }
        else fprintf(out, "%.*f", prec, val);
    }
}
static int eval_inner(Cmd *c)
{
    if (!c) return 0;
    switch (c->kind) {
    case C_SIMPLE: return eval_simple(c);
    case C_LIST: {   /* C_LIST: a long script is one deep left-leaning tree, so walk it instead of recursing */
        int n = 0, r = 0; for (Cmd *x = c; x->kind == C_LIST; x = x->left) n++;
        Cmd **v = (Cmd **)malloc(sizeof(Cmd *) * (size_t)(n + 1)); Cmd *x = c; for (int k = n; k > 0; k--) { v[k] = x->right; x = x->left; } v[0] = x;
        for (int k = 0; k <= n; k++) { r = eval_cmd(v[k]); if (k == n || sh.exit_req || sh.brk || sh.cont || sh.ret_flag) break; sh.status = r; sp_err_trap_ran = 0; }
        free(v); return r;
    }
    case C_AND: { sh.no_errexit++; int r = eval_cmd(c->left); sh.no_errexit--; if (sh.exit_req || sh.brk || sh.cont || sh.ret_flag) return r; if (r == 0) return eval_cmd(c->right); return r; }
    case C_OR: { sh.no_errexit++; int r = eval_cmd(c->left); sh.no_errexit--; if (sh.exit_req || sh.brk || sh.cont || sh.ret_flag) return r; if (r != 0) return eval_cmd(c->right); return r; }
    case C_PIPE: {
#ifdef __ANDOC_WINDOWS__
        int np_lastpipe = ((sp_shopt_opts >> 7) & 1) && !((sh.opt_extra >> 12) & 1);
        if (!np_lastpipe) { int p_handled = 0; int p_rc = native_spawn_pipeline(c, &p_handled); if (p_handled) return p_rc; }
        /* Native BP fallback for stages that are not plain external/applet commands: sequential temp file.
         * Connect stages sequentially through a private temp file in the
         * current directory, redirecting this process's fds around each stage. */
        static unsigned long pseq = 0;
        char tpath[1400]; if (sp_temp_path("pipe", ++pseq, tpath, sizeof(tpath)) != 0) { sp_err(c->line, "cannot create temporary file in TMPDIR"); return 1; }
        fflush(stdout); fflush(stderr);
        int save1 = dup(1); int fd = open(tpath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd < 0) { if (save1 >= 0) close(save1); return 1; }
        dup2(fd, 1); if (fd > 1) close(fd);
        Cmd *lc = c->left; if (lc && !lc->redirs && (lc->kind == C_SUBSHELL || lc->kind == C_GROUP)) lc = lc->left;
        NativeSnap ns1 = sp_ns_begin();
        int raw1 = eval_cmd(lc);
        int r1 = sp_ns_end(&ns1, raw1);
        fflush(stdout); if (save1 >= 0) { dup2(save1, 1); close(save1); }
        int save0 = dup(0); fd = open(tpath, O_RDONLY); int r2 = 1;
        if (fd >= 0) { dup2(fd, 0); if (fd > 0) close(fd); Cmd *rcnode = c->right; if (np_lastpipe) { r2 = eval_cmd(rcnode); } else { if (rcnode && !rcnode->redirs && (rcnode->kind == C_SUBSHELL || rcnode->kind == C_GROUP)) rcnode = rcnode->left; NativeSnap ns2 = sp_ns_begin(); int raw2 = eval_cmd(rcnode); r2 = sp_ns_end(&ns2, raw2); } fflush(stdout); if (save0 >= 0) { dup2(save0, 0); close(save0); } }
        else if (save0 >= 0) close(save0);
        unlink(tpath);
        { int pv[2] = { r1, r2 }; sp_set_pipestatus(pv, 2); }
        if (sh.pipefail) return r2 ? r2 : r1; return r2;
#else
        Cmd *pstages[32]; int pns = 0; unsigned char pdbg[32]; memset(pdbg, 0, sizeof(pdbg));
        { int pd_n = 0; if (sp_pipe_collect(c, pstages, &pd_n) && pd_n >= 2) { for (int pdi = 0; pdi < pd_n && pdi < 32; pdi++) sp_pipe_debug_prepare_stage(pstages[pdi], &pdbg[pdi]); } }
        int lastpipe_on = ((sp_shopt_opts >> 7) & 1) && !((sh.opt_extra >> 12) & 1);
        if (lastpipe_on && sp_pipe_collect(c, pstages, &pns) && pns >= 2) {
            int lpp[31][2]; int lpkn = pns - 1; int lpmade = 0, lpbad = 0;
            for (int li = 0; li < lpkn; li++) { if (pipe(lpp[li]) != 0) { lpbad = 1; break; } lpmade++; }
            if (!lpbad) {
                fflush(stdout); fflush(stderr);
                pid_t lpid[32]; int lpnk = 0, lpfail = 0;
                for (int li = 0; li < lpkn; li++) {
                    pid_t cp = fork();
                    if (cp == 0) {
                        sp_enter_child();
                        if (li > 0) dup2(lpp[li - 1][0], 0);
                        dup2(lpp[li][1], 1);
                        for (int lj = 0; lj < lpmade; lj++) { close(lpp[lj][0]); close(lpp[lj][1]); }
                        if (pdbg[li]) sp_pipe_child_skip_debug = 1;
                        sp_in_pipe_child = 1;
                        int rr = eval_cmd(pstages[li]); child_exit(sh.exit_req ? sh.exit_code : rr);
                    }
                    if (cp < 0) { lpfail = 1; break; }
                    lpid[li] = cp; lpnk++; sp_add_kid(cp);
                }
                int save0 = dup(0);
                if (!lpfail) dup2(lpp[lpkn - 1][0], 0);
                for (int lj = 0; lj < lpmade; lj++) { close(lpp[lj][0]); close(lpp[lj][1]); }
                int lrc = 1;
                if (!lpfail) { if (pdbg[pns - 1]) sp_pipe_child_skip_debug = 1; lrc = eval_cmd(pstages[pns - 1]); sp_pipe_child_skip_debug = 0; }
                fflush(stdout); fflush(stderr);
                if (save0 >= 0) { dup2(save0, 0); close(save0); }
                int pv[32]; for (int li = 0; li < pns; li++) pv[li] = 1;
                for (int li = 0; li < lpnk; li++) { int st = 0; waitpid(lpid[li], &st, 0); sp_del_kid(lpid[li]); pv[li] = WIFEXITED(st) ? WEXITSTATUS(st) : (WIFSIGNALED(st) ? 128 + WTERMSIG(st) : 1); }
                pv[pns - 1] = sh.exit_req ? sh.exit_code : lrc;
                sp_set_pipestatus(pv, pns);
                if (sh.pipefail) { for (int pi = pns - 1; pi >= 0; pi--) if (pv[pi] != 0) return pv[pi]; return 0; }
                return pv[pns - 1];
            }
            for (int lj = 0; lj < lpmade; lj++) { close(lpp[lj][0]); close(lpp[lj][1]); }
        }
        if (sp_pipe_collect(c, pstages, &pns) && pns >= 2) {
            int pfd[31][2]; int pmade = 0, pfail = 0;
            for (int pi = 0; pi < pns - 1; pi++) { if (pipe(pfd[pi]) != 0) { pfail = 1; break; } pmade++; }
            if (!pfail) {
                fflush(stdout); fflush(stderr);
                pid_t cpids[32]; int cfail = 0;
                for (int pi = 0; pi < pns; pi++) {
                    pid_t cp = fork();
                    if (cp == 0) {
                        sp_enter_child();
                        if (pi > 0) dup2(pfd[pi - 1][0], 0);
                        if (pi < pns - 1) dup2(pfd[pi][1], 1);
                        for (int pj = 0; pj < pmade; pj++) { close(pfd[pj][0]); close(pfd[pj][1]); }
                        if (pdbg[pi]) sp_pipe_child_skip_debug = 1;
                        sp_in_pipe_child = 1;
                        int rr = eval_cmd(pstages[pi]); child_exit(sh.exit_req ? sh.exit_code : rr);
                    }
                    if (cp < 0) { cfail = 1; break; }
                    cpids[pi] = cp; sp_add_kid(cp);
                }
                for (int pj = 0; pj < pmade; pj++) { close(pfd[pj][0]); close(pfd[pj][1]); }
                int pv[32]; for (int pi = 0; pi < pns; pi++) pv[pi] = 1;
                for (int pi = 0; pi < pns; pi++) if (cfail && pi >= 1) break; else { int st = 0; waitpid(cpids[pi], &st, 0); sp_del_kid(cpids[pi]); pv[pi] = WIFEXITED(st) ? WEXITSTATUS(st) : (WIFSIGNALED(st) ? 128 + WTERMSIG(st) : 1); }
                sp_set_pipestatus(pv, pns);
                if (sh.pipefail) { for (int pi = pns - 1; pi >= 0; pi--) if (pv[pi] != 0) return pv[pi]; return 0; }
                return pv[pns - 1];
            }
            for (int pj = 0; pj < pmade; pj++) { close(pfd[pj][0]); close(pfd[pj][1]); }
        }
        int p[2]; if (pipe(p) != 0) return 1; fflush(stdout); fflush(stderr);
        pid_t l = fork();
        if (l == 0) { sp_enter_child(); sp_in_pipe_child = 1; close(p[0]); dup2(p[1], 1); close(p[1]); int r = eval_cmd(c->left); child_exit(sh.exit_req ? sh.exit_code : r); }
        pid_t rpid = fork();
        if (rpid == 0) { sp_enter_child(); sp_in_pipe_child = 1; close(p[1]); dup2(p[0], 0); close(p[0]); int r = eval_cmd(c->right); child_exit(sh.exit_req ? sh.exit_code : r); }
        sp_add_kid(l); sp_add_kid(rpid); close(p[0]); close(p[1]); int s1 = 0, s2 = 0; waitpid(l, &s1, 0); waitpid(rpid, &s2, 0); sp_del_kid(l); sp_del_kid(rpid);
        int r1 = WIFEXITED(s1) ? WEXITSTATUS(s1) : 128 + WTERMSIG(s1); int r2 = WIFEXITED(s2) ? WEXITSTATUS(s2) : 128 + WTERMSIG(s2);
        { int pv[2] = { r1, r2 }; sp_set_pipestatus(pv, 2); }
        if (sh.pipefail) return r2 ? r2 : r1; return r2;
#endif
    }
    case C_SUBSHELL: {
#ifdef __ANDOC_WINDOWS__
        int saved_subdepth = sp_subshell_depth; sp_subshell_depth++;
        int saved_err_ran = sp_err_trap_ran;
        NativeSnap ns = sp_ns_begin();
        int r = eval_cmd(c->left);
        sp_subshell_depth = saved_subdepth; sp_err_trap_ran = saved_err_ran;
        return sp_ns_end(&ns, r);
#else
        int se = sh.exit_req, sc = sh.exit_code, sbt = sh.ret_flag;
        fflush(stdout); fflush(stderr); pid_t pid = fork();
        if (pid == 0) { sp_enter_child(); sp_subshell_depth++; int r = eval_cmd(c->left); child_exit(sh.exit_req ? sh.exit_code : r); }
        sp_add_kid(pid); int st = 0; waitpid(pid, &st, 0); sp_del_kid(pid); sh.exit_req = se; sh.exit_code = sc; sh.ret_flag = sbt; sh.brk = sh.cont = 0; return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
#endif
    }
    case C_GROUP: return eval_cmd(c->left);
    case C_IF: {
        sh.no_errexit++; int r = eval_cmd(c->left); sh.no_errexit--; if (r == 0) return eval_cmd(c->right); if (c->third) return eval_cmd(c->third); return 0;
    }
    case C_FOR: {
        char **vals = NULL; int nv = 0;
        if (c->nw > 0) { nv = expand_words(c->words, c->nw, &vals); if (nv < 0) return 1; }
        else if (!c->has_in && sh.nargs > 0) { vals = malloc(sizeof(char *) * (size_t)sh.nargs); for (int i = 0; i < sh.nargs; i++) vals[i] = dupstr(sh.args[i]); nv = sh.nargs; }
        PcBuf dbgf; memset(&dbgf, 0, sizeof(dbgf)); pc_buf_init(&dbgf);
        pc_buf_append(&dbgf, c->neg == 3 ? "select " : "for ", c->neg == 3 ? 7 : 4);
        if (c->name) pc_buf_append(&dbgf, c->name, strlen(c->name));
        if (!c->has_in && c->nw == 0) pc_buf_append(&dbgf, " in \"$@\"", 9);
        else {
            pc_buf_append(&dbgf, " in", 3);
            for (int wi = 0; wi < c->nw; wi++) { pc_buf_appendc(&dbgf, ' '); pc_buf_append(&dbgf, c->words[wi].raw, strlen(c->words[wi].raw)); }
        }
        pc_buf_appendc(&dbgf, '\0');
        if (c->neg == 3) {
            if (nv <= 0) { pc_buf_free(&dbgf); return 0; }
            if (sp_debug_allowed_now()) sp_run_debug_entry(dbgf.s ? dbgf.s : "");
            int src = 1, last_rc = 0, eof = 0; sh.loop_depth++;
            for (;;) {
                if (src) { for (int i = 0; i < nv; i++) fprintf(stderr, "%d) %s\n", i + 1, vals[i]); src = 0; fflush(stderr); }
                const char *ps3 = var_get("PS3"); if (!ps3) ps3 = "#? ";
                fputs(ps3, stderr); fflush(stderr);
                PcBuf lb; memset(&lb, 0, sizeof(lb)); pc_buf_init(&lb);
                int any = 0, ch = 0;
                while ((ch = fgetc(stdin)) != EOF) { any = 1; if (ch == '\n') break; pc_buf_appendc(&lb, (char)ch); }
                if (!any) { pc_buf_free(&lb); putchar('\n'); fflush(stdout); eof = 1; break; }
                size_t ln = lb.len; char *ls = pc_buf_take(&lb, &ln); if (!ls) ls = dupstr("");
                while (ln > 0 && ls[ln - 1] == '\r') ls[--ln] = 0;
                if (!ln) { free(ls); src = 1; continue; }
                var_set("REPLY", ls, 0);
                const char *p = ls; while (*p == ' ' || *p == '\t') p++;
                char *endp = NULL; long idx = strtol(p, &endp, 10); while (endp && (*endp == ' ' || *endp == '\t')) endp++;
                int valid = (endp && endp != p && *endp == 0 && idx >= 1 && idx <= nv);
                const char *sel = valid ? vals[idx - 1] : "";
                var_set(c->name, sel, 0); free(ls);
                src = 0;
                int rc = eval_cmd(c->right); last_rc = rc;
                if (sh.exit_req || sh.ret_flag || sp_noexec()) break;
                int stp = sp_loop_step(); if (stp == 1) continue; if (stp == 2) break;
                if (rc) { /* keep rc from body */ }
            }
            int frc = eof ? 1 : last_rc;
            sh.loop_depth--; pc_buf_free(&dbgf); for (int i = 0; i < nv; i++) free(vals[i]); free(vals); return frc;
        }
        int rc = 0; sh.loop_depth++;
        for (int i = 0; i < nv; i++) {
            if (sp_debug_allowed_now()) sp_run_debug_entry(dbgf.s ? dbgf.s : "");
            var_set(c->name, vals[i], 0); rc = eval_cmd(c->right); if (sh.exit_req || sh.ret_flag || sp_noexec()) break; int ls = sp_loop_step(); if (ls == 1) continue; if (ls == 2) break;
        }
        sh.loop_depth--; pc_buf_free(&dbgf); for (int i = 0; i < nv; i++) free(vals[i]); free(vals); return rc;
    }
    case C_FOR_ARITH: {
        int rc = 0;
        if (sp_debug_allowed_now()) { char fdb[256]; sp_arith_dbg_text(c->a1, fdb, sizeof(fdb)); sp_run_debug_entry(fdb); }
        arith(c->a1 ? c->a1 : "", NULL); sh.loop_depth++;
        for (;;) {
            if (sp_noexec()) break;
            if (sp_debug_allowed_now()) { char fdb[256]; sp_arith_dbg_text(c->a2, fdb, sizeof(fdb)); sp_run_debug_entry(fdb); }
            if (c->a2 && c->a2[0] && arith(c->a2, NULL) == 0) break;
            rc = eval_cmd(c->right);
            if (sh.exit_req || sh.ret_flag || sp_noexec()) break;
            if (sh.cont) { sh.cont--; if (sh.cont > 0) break; }
            else if (sh.brk) { sh.brk--; break; }
            if (sp_debug_allowed_now()) { char fdb[256]; sp_arith_dbg_text(c->a3, fdb, sizeof(fdb)); sp_run_debug_entry(fdb); }
            if (c->a3 && c->a3[0]) arith(c->a3, NULL);
        }
        sh.loop_depth--; return rc;
    }
    case C_WHILE: {
        int rc = 0; sh.loop_depth++;
        for (;;) { if (sp_noexec()) break; sh.no_errexit++; int cr = eval_cmd(c->left); sh.no_errexit--; if (c->neg == 2) cr = !cr; if (cr != 0) break; rc = eval_cmd(c->right); if (sh.exit_req || sh.ret_flag || sp_noexec()) break; int ls = sp_loop_step(); if (ls == 1) continue; if (ls == 2) break; }
        sh.loop_depth--; return rc;
    }
    case C_CASE: {
        char *w = expand_one(c->words[0].raw); int rc = 0; int force = 0;
        if (sp_debug_allowed_now()) { PcBuf cdb; memset(&cdb, 0, sizeof(cdb)); pc_buf_init(&cdb); pc_buf_append(&cdb, "case ", 5); if (c->nw > 0) pc_buf_append(&cdb, c->words[0].raw, strlen(c->words[0].raw)); pc_buf_append(&cdb, " in ", 4); pc_buf_appendc(&cdb, '\0'); sp_run_debug_entry(cdb.s ? cdb.s : ""); pc_buf_free(&cdb); }
        for (CaseItem *ci = c->cases; ci; ci = ci->next) {
            int hit = force;
            if (!hit) for (int i = 0; i < ci->np; i++) { char *pat = expand_one_mode(ci->pats[i], 1); int h = ((sp_shopt_opts >> 15) & 1) ? sp_glob_match_ci(pat, w) : glob_match(pat, w); free(pat); if (h) { hit = 1; break; } }
            if (!hit) continue;
            rc = eval_cmd(ci->body);
            if (sh.exit_req || sh.ret_flag || sp_noexec()) { free(w); return rc; }
            if (ci->fallthrough == 1) { force = 1; continue; }
            if (ci->fallthrough == 2) { force = 0; continue; }
            break;
        }
        free(w); return rc;
    }
    case C_FUNC: { if (sp_is_ro_func(c->name)) { sp_err(c->line, "%s: readonly function", c->name); return 1; } Func *oldf = sp_find_func(c->name); if (oldf) { oldf->body = c->left; return 0; } Func *f = calloc(1, sizeof(Func)); f->name = dupstr(c->name); f->body = c->left; f->next = sh.funcs; f->trace = 0; f->exported = 0; sh.funcs = f; return 0; }
    case C_TEST2: {
        int n = c->nw; char **v = (char **)calloc((size_t)(n > 0 ? n : 1), sizeof(char *));
        int want_pat = 0;
        for (int i = 0; i < n; i++) {
            const char *rw = c->words[i].raw;
            if (want_pat) { v[i] = expand_one_mode(rw, 1); want_pat = 0; continue; }
            v[i] = expand_one(rw);
            if (!strcmp(rw, "=") || !strcmp(rw, "==") || !strcmp(rw, "!=")) want_pat = 1;
        }
        int r = test2_expr(v, n); for (int i = 0; i < n; i++) free(v[i]); free(v); return r;
    }
    case C_ARITH_CMD: {
        int bad = 0; long long v = arith(c->a1 ? c->a1 : "", &bad);
        if (bad) { if (sh.exit_req && sh.exit_code == 127) return 127; if (sp_ar_detail[0]) sp_err(c->line, "((: %s", sp_ar_detail); else sp_err(c->line, "((: arithmetic syntax error: %s", c->a1 ? c->a1 : ""); return 1; }
        return v ? 0 : 1;
    }
    case C_BG: {
        fflush(stdout); fflush(stderr);
#ifdef __ANDOC_WINDOWS__
        pid_t bgpid = 0;
        if (native_bg_spawn(c->left, &bgpid)) { sp_add_kid(bgpid); sp_job_add(bgpid); sh.status = 0; return 0; }
        return eval_cmd(c->left);
#else
        pid_t bpid = fork();
        if (bpid == 0) { sp_enter_child(); sp_subshell_depth++; int bfd = open("/dev/null", O_RDONLY); if (bfd >= 0) { dup2(bfd, 0); if (bfd > 0) close(bfd); } int brc = eval_cmd(c->left); if (sh.exit_req) brc = sh.exit_code; child_exit(brc & 255); }
        if (bpid < 0) { sp_err(c->line, "fork: %s", strerror(errno)); return 1; }
        sp_add_kid(bpid); sp_job_add(bpid); sh.status = 0; return 0;
#endif
    }
    case C_TIME: {
        struct timespec t0, t1; memset(&t0, 0, sizeof(t0)); memset(&t1, 0, sizeof(t1));
        timespec_get(&t0, TIME_UTC);
#ifndef __ANDOC_WINDOWS__
        struct rusage s0, s1, c0, c1; memset(&s0, 0, sizeof(s0)); memset(&s1, 0, sizeof(s1)); memset(&c0, 0, sizeof(c0)); memset(&c1, 0, sizeof(c1));
        getrusage(RUSAGE_SELF, &s0); getrusage(RUSAGE_CHILDREN, &c0);
#endif
        int rc = c->left ? eval_cmd(c->left) : 0;
        timespec_get(&t1, TIME_UTC);
        double realv = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9; if (realv < 0.0) realv = 0.0;
        double userv = 0.0, sysv = 0.0;
#ifndef __ANDOC_WINDOWS__
        getrusage(RUSAGE_SELF, &s1); getrusage(RUSAGE_CHILDREN, &c1);
        userv = ((double)s1.ru_utime.tv_sec - (double)s0.ru_utime.tv_sec) + ((double)s1.ru_utime.tv_usec - (double)s0.ru_utime.tv_usec) / 1e6;
        userv += ((double)c1.ru_utime.tv_sec - (double)c0.ru_utime.tv_sec) + ((double)c1.ru_utime.tv_usec - (double)c0.ru_utime.tv_usec) / 1e6;
        sysv = ((double)s1.ru_stime.tv_sec - (double)s0.ru_stime.tv_sec) + ((double)s1.ru_stime.tv_usec - (double)s0.ru_stime.tv_usec) / 1e6;
        sysv += ((double)c1.ru_stime.tv_sec - (double)c0.ru_stime.tv_sec) + ((double)c1.ru_stime.tv_usec - (double)c0.ru_stime.tv_usec) / 1e6;
        if (userv < 0.0) userv = 0.0; if (sysv < 0.0) sysv = 0.0;
#endif
        fflush(stdout);
        if (c->has_in) {
            fprintf(stderr, "real %.2f\nuser %.2f\nsys %.2f\n", realv, userv, sysv);
        } else {
            const char *tf = var_get("TIMEFORMAT");
            if (!tf) tf = "\nreal\t%3lR\nuser\t%3lU\nsys\t%3lS\n";
            if (tf[0]) {
                char bad = 0;
                if (!sp_time_check_fmt(tf, &bad)) sp_err(c->line, "TIMEFORMAT: `%c': invalid format character", bad);
                else {
                    sp_time_render(stderr, tf, realv, userv, sysv);
                    size_t tl = strlen(tf);
                    if (tl == 0 || tf[tl - 1] != '\n') fputc('\n', stderr);
                    fflush(stderr);
                }
            }
        }
        return rc;
    }
    }
    return 0;
}
static int sp_debug_allowed_now(void)
{
    if (!sp_trap_debug || !sp_trap_debug[0] || sp_in_debug_trap) return 0;
    int ftrace = (sh.opt_extra & (1u << 5)) != 0;
    if (sp_subshell_depth > 0 && !ftrace) return 0;
    if (sh.func_depth == 0) return 1;
    if (sh.func_depth >= 128) return 0;
    for (int td = 1; td <= sh.func_depth; td++) if (!sp_frame_traced[td]) return 0;
    return 1;
}
static void sp_arith_dbg_text(const char *expr, char *out, size_t n)
{
    const char *a = expr ? expr : ""; while (*a && isspace((unsigned char)*a)) a++;
    const char *e = a + strlen(a); while (e > a && isspace((unsigned char)e[-1])) e--;
    if (e == a) snprintf(out, n, "((1))"); else snprintf(out, n, "((%.*s))", (int)(e - a), a);
}
static void sp_run_debug_entry(const char *name)
{
    if (!sp_debug_allowed_now()) return;
    sp_in_debug_trap = 1;
    var_set("BASH_COMMAND", name ? name : "", 0);
    char *act = dupstr(sp_trap_debug); int sv = sh.status; char e[256]; Cmd *tr = NULL;
    if (parse_script(act, &tr, e, sizeof(e)) == 0) eval_cmd(tr);
    sh.status = sv;
    free(act); sp_in_debug_trap = 0;
}
static void sp_run_debug_trap(Cmd *c)
{
    if (sp_pipe_child_skip_debug) { sp_pipe_child_skip_debug = 0; return; }
    if (!sp_debug_allowed_now()) return;
    if (!c || c->kind != C_SIMPLE) return;
    char *ct = sp_cmd_debug_text(c);
    sp_in_debug_trap = 1;
    var_set("BASH_COMMAND", ct ? ct : "", 0);
    char *act = dupstr(sp_trap_debug); int sv = sh.status; char e[256]; Cmd *tr = NULL;
    if (parse_script(act, &tr, e, sizeof(e)) == 0) eval_cmd(tr);
    sh.status = sv;
    free(act); free(ct); sp_in_debug_trap = 0;
}
static void sp_check_pending_traps(void)
{
    if (sp_in_sig_trap) return;
    for (int sn = 1; sn <= 64; sn++) {
        if (!sp_pending_sig[sn]) continue;
        sp_pending_sig[sn] = 0;
        char *act = sp_sig_traps[sn] ? dupstr(sp_sig_traps[sn]) : NULL;
        if (act && act[0]) {
            sp_in_sig_trap = 1;
            int sv = sh.status; char e[256]; Cmd *tr = NULL;
            if (parse_script(act, &tr, e, sizeof(e)) == 0) eval_cmd(tr);
            sh.status = sv;
            sp_in_sig_trap = 0;
        }
        free(act);
        if (sh.exit_req) break;
    }
}
int eval_cmd(Cmd *c)
{
    if (!c) return 0;
    if (!sp_in_sig_trap) sp_check_pending_traps();
    if (sp_noexec()) { sh.status = 0; return 0; }
    if (sh.exit_req) return sh.exit_code;
    if (c->line > sp_exec_max_line) sp_exec_max_line = c->line;
    if (sh.opt_extra & (1u << 24)) sp_verbose_print_upto(c->line);
    if (!(sp_in_debug_trap || sp_in_err_trap || sp_in_sig_trap || sp_in_ret_trap) && (c->kind == C_SIMPLE || c->kind == C_TEST2 || c->kind == C_ARITH_CMD || c->kind == C_SUBSHELL || c->kind == C_GROUP)) {
        char *bct = sp_cmd_debug_text(c); if (bct) { var_set("BASH_COMMAND", bct, 0); free(bct); }
    }
    if (c->kind == C_SIMPLE && !sp_in_debug_trap) sp_run_debug_trap(c);
    else if (c->kind == C_ARITH_CMD && !sp_in_debug_trap && sp_debug_allowed_now()) { char adb[256]; sp_arith_dbg_text(c->a1, adb, sizeof(adb)); sp_run_debug_entry(adb); }
    if (sh.exit_req) return sh.exit_code;
    if (sp_eval_depth == 0) sp_err_trap_ran = 0;
    sp_eval_depth++;
    int rc;
    if (c->kind == C_SIMPLE || !c->redirs) rc = eval_inner(c);
    else {
        int save[3]; fflush(stdout); fflush(stderr); for (int k = 0; k < 3; k++) save[k] = dup(k);
        if (apply_redirs(c->redirs) != 0) { sp_err(c->line, "redirection failed: %s", strerror(errno)); rc = 1; }
        else { fflush(stdout); rc = eval_inner(c); fflush(stdout); }
        for (int k = 0; k < 3; k++) { dup2(save[k], k); close(save[k]); }
    }
    sp_flush_output_psubs(sp_eval_depth);
    if (c->neg == 1) rc = rc == 0 ? 1 : 0;
    if (sh.exit_req) { sp_eval_depth--; if (sp_eval_depth == 0) sp_err_trap_ran = 0; return sh.exit_code; }
    sh.status = rc;
    int sp_err_inherit = (sh.opt_extra & (1u << 4)) != 0 || (sp_subshell_depth == 0 && sp_nfunc_frames() == 0);
    if (rc != 0 && sp_err_inherit && !sp_in_pipe_child && sh.trap_err && sh.trap_err[0] && !sp_in_err_trap && !sp_err_trap_ran && !sh.no_errexit && c->neg != 1 && c->kind != C_LIST && c->kind != C_AND && c->kind != C_OR && c->kind != C_IF && c->kind != C_WHILE) {
        sp_err_trap_ran = 1;
        char *tc = dupstr(sh.trap_err); sp_in_err_trap = 1; char e2[256]; Cmd *tr = NULL;
        if (parse_script(tc, &tr, e2, sizeof(e2)) == 0) { int sv = sh.status; sh.status = rc; eval_cmd(tr); sh.status = sv; }
        sp_in_err_trap = 0; free(tc);
    }
    if (sh.opt_e && !sh.no_errexit && rc != 0 && c->kind != C_LIST && c->kind != C_AND && c->kind != C_OR && c->kind != C_IF && c->kind != C_WHILE) sh.exit_req = 1, sh.exit_code = rc;
    if (c->kind != C_PIPE) { int pv[1] = { rc }; sp_set_pipestatus(pv, 1); }
    sp_eval_depth--; if (sp_eval_depth == 0) sp_err_trap_ran = 0;
    if (sp_eval_depth == 0 && (sh.opt_extra & (1u << 24))) sp_verbose_print_upto(sp_verbose_total);
    if (!sp_in_sig_trap) { sp_check_pending_traps(); if (sh.exit_req) return sh.exit_code; }
    return rc;
}

static int finish_exit_trap(int rc)
{
    if (sh.trap_exit && sh.trap_exit[0]) {
        char *code = sh.trap_exit; sh.trap_exit = NULL; char e2[256]; Cmd *tr = NULL;
        if (parse_script(code, &tr, e2, sizeof(e2)) == 0) { sh.exit_req = 0; sh.status = rc; eval_cmd(tr); if (sh.exit_req) rc = sh.exit_code; }
    }
    return rc & 255;
}
static void help(void)
{
    printf("shellpretty 1.0 - windowless Unix-style shell for prettybox and native .exe tools\n\n"
           "Usage: shellpretty -c 'COMMANDS' [NAME [ARGS...]]\n"
           "       shellpretty FILE [ARGS...]\n"
           "       shellpretty -s [ARGS...]\n"
           "       shellpretty --version\n\n"
           "Runs scripts itself (never cmd.exe/PowerShell/file associations). Executables are\n"
           "resolved on PATH (.exe added); unknown names fall back to prettybox applets.\n"
           "Supported subset: pipelines, &&/||/;/newlines, !, (), {}, if/for-in/while/until/case,\n"
           "functions, > >> < 2> 2>> 2>&1 >&2 &> << <<<, quotes, variables/parameter forms,\n"
           "$()/backticks/$((64-bit arithmetic)), globs, echo/printf/cd/pwd/test/[/read/export/\n"
           "unset/set -e -u -x -o pipefail/shift/exit/eval/source/command/type/trap EXIT/etc.\n"
           "Unsupported syntax is a line-numbered error (exit 2) before any command runs.\n"
           "Process substitution <(cmd) and >(cmd) is supported via synchronous temporary files.\n"
           "Not yet: arrays, background &, job control, coprocesses; these are reported rather than silently accepted.\n");
}
int main(int argc, char **argv)
{
    g_self_path = argc > 0 && argv[0] ? dupstr(argv[0]) : NULL;
    sp_install_handlers();
    memset(&sh, 0, sizeof(sh)); sh.args = NULL; sh.arg0 = dupstr("shellpretty");
    sh.opt_extra = (1u << 1) | (1u << 6) | (1u << 10);
    int internal_stage = getenv("SHELLPRETTY_INTERNAL_STAGE") != NULL;
    if (internal_stage) unsetenv("SHELLPRETTY_INTERNAL_STAGE");
    char *job_file = getenv("SHELLPRETTY_INTERNAL_JOB"); if (job_file) { job_file = dupstr(job_file); unsetenv("SHELLPRETTY_INTERNAL_JOB"); }
    for (char **e = environ; e && *e; e++) {
        const char *eq = strchr(*e, '='); if (!eq) continue;
        size_t l = (size_t)(eq - *e); if (l >= 256) continue; char nm[256]; memcpy(nm, *e, l); nm[l] = 0;
        var_set(nm, eq + 1, 1);
    }
    { char pcwd[1200]; if (getcwd(pcwd, sizeof(pcwd))) var_set("PWD", pcwd, 1); }
    if (!internal_stage) {
        const char *sv = var_get("SHLVL"); long sl = 1; int valid = 0;
        if (sv && *sv) { char *send = NULL; long v = strtol(sv, &send, 10); if (send != sv && send && *send == 0) { sl = v + 1; valid = 1; } }
        if (!valid) sl = 1;
        if (sl < 0) sl = 0;
        char sb[32]; snprintf(sb, sizeof(sb), "%ld", sl); var_set("SHLVL", sb, 1);
    }
    var_set("BASH_VERSION", "5.3.9(1)-release", 0);
    var_set("BASH_VERSINFO", "5", 0);
    var_set("BASH", (g_self_path && *g_self_path) ? g_self_path : "shellpretty", 0);
    var_set("OPTIND", "1", 0);
    var_set("PS4", "+ ", 0);
    var_set("IFS", " \t\n", 0);
    var_set("COMP_WORDBREAKS", " \t\n\"'@><=;|&(:", 0);
    if (!internal_stage) {
        const char *benv = getenv("BASH_ENV");
        if (benv && *benv) {
            FILE *bf = fopen(benv, "rb");
            if (bf) {
                PcBuf bb; memset(&bb, 0, sizeof(bb)); pc_buf_init(&bb); char bchunk[4096]; size_t bn;
                while ((bn = fread(bchunk, 1, sizeof(bchunk), bf)) > 0) pc_buf_append(&bb, bchunk, bn);
                fclose(bf);
                if (bb.s) { bb.s[bb.len] = 0; char berr[400]; Cmd *broot = NULL;
                    if (parse_script(bb.s, &broot, berr, sizeof(berr)) != 0) sp_err(0, "%s: %s", benv, berr);
                    else { eval_cmd(broot); if (sh.exit_req) { int brc = sh.exit_code; pc_buf_free(&bb); return brc & 255; } }
                }
                pc_buf_free(&bb);
            }
        }
    }
    if (argc < 2) { help(); return 2; }
    if (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h")) { help(); return 0; }
    if (!strcmp(argv[1], "--version")) { printf("shellpretty 1.0\n"); return 0; }
    if (!strcmp(argv[1], "-c")) {
        if (argc < 3) { sp_err(0, "-c requires a command string"); return 2; }
        if (job_file) {   /* a background job of another shellpretty: see native_bg_spawn */
            PcBuf jb; memset(&jb, 0, sizeof(jb)); pc_buf_init(&jb); char jc[4096]; size_t jn; FILE *jf = fopen(job_file, "rb");
            if (!jf) { sp_err(0, "background job: %s", strerror(errno)); return 126; }
            while ((jn = fread(jc, 1, sizeof(jc), jf)) > 0) pc_buf_append(&jb, jc, jn);
            fclose(jf); unlink(job_file); pc_buf_appendc(&jb, 0); argv[2] = jb.s;
        }
        sh.arg0 = argc > 3 ? dupstr(argv[3]) : dupstr("shellpretty");
        sh.nargs = argc > 4 ? argc - 4 : 0; sh.args = argc > 4 ? argv + 4 : NULL;
        char err[512]; Cmd *root = NULL;
        sp_verbose_set_source(argv[2]);
        if (parse_script(argv[2], &root, err, sizeof(err)) != 0) { sp_err(0, "%s", err); return 2; }
        var_set("BASH_EXECUTION_STRING", argv[2], 0);
        sh.root = root; sp_call_init_main(NULL); int rc = eval_cmd(root);
        if (sh.exit_req) rc = sh.exit_code;
        fflush(stdout); return finish_exit_trap(rc);
    }
    if (!strcmp(argv[1], "-s")) {
        PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b); char buf[4096]; size_t n;
        while ((n = fread(buf, 1, sizeof(buf), stdin)) > 0) pc_buf_append(&b, buf, n);
        sp_verbose_set_source(b.s ? b.s : "");
        char err[512]; Cmd *root = NULL; if (parse_script(b.s ? b.s : "", &root, err, sizeof(err)) != 0) { sp_err(0, "%s", err); pc_buf_free(&b); return 2; }
        sh.arg0 = argc > 2 ? dupstr(argv[2]) : dupstr("shellpretty"); sh.nargs = argc > 3 ? argc - 3 : 0; sh.args = argc > 3 ? argv + 3 : NULL;
        sp_call_init_main(NULL); int rc = eval_cmd(root); if (sh.exit_req) rc = sh.exit_code; return finish_exit_trap(rc);
    }
    if (argv[1][0] == '-' && argv[1][1]) { fprintf(stderr, "shellpretty: unsupported option %s (try --help)\n", argv[1]); return 2; }
    int frc = run_file(argv[1], argc - 2, argv + 2);
    return finish_exit_trap(frc);
}
