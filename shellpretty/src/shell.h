/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SHELLPRETTY_H
#define SHELLPRETTY_H
#include <stddef.h>
#include <stdio.h>
#include "pc.h"

typedef struct Word { char *raw; int line; int is_arr; struct Word *arr; int narr; } Word;
typedef struct Redir {
    int kind; /* 1 <, 2 >, 3 >>, 4 2>, 5 2>>, 6 2>&1, 7 >&2, 8 &>, 9 <<<, 10 <<, 11 <<- */
    int fd; Word *target; char *here; int here_expand; int line; struct Redir *next; char *ready; char *here_ready; char *fdvar;
} Redir;
typedef enum { C_SIMPLE, C_LIST, C_AND, C_OR, C_PIPE, C_IF, C_FOR, C_FOR_ARITH, C_WHILE, C_CASE, C_SUBSHELL, C_GROUP, C_FUNC, C_TEST2, C_ARITH_CMD, C_TIME, C_BG } CmdKind;
typedef struct CaseItem { char **pats; int np; int fallthrough; struct Cmd *body; struct CaseItem *next; } CaseItem;
typedef struct Cmd {
    CmdKind kind; int line; int neg;
    Word *words; int nw;
    Redir *redirs;
    struct Cmd *left, *right, *third;
    char *name;
    char *a1, *a2, *a3;
    int has_in;
    CaseItem *cases;
} Cmd;

typedef struct ArrEnt { long long idx; char *val; struct ArrEnt *next; } ArrEnt;
typedef struct Var { char *name, *val; int exported; int is_array; ArrEnt *arr; struct Var *next; } Var;
typedef struct Func { char *name; Cmd *body; struct Func *next; int trace; int exported; } Func;
typedef struct Local { char *name, *val; int had; int had_int, had_ro, had_exp, had_u, had_l, had_ref; int canceled; int had_arr; ArrEnt *arr; unsigned long scope; struct Local *next; } Local;
typedef struct Shell {
    Var *vars; Func *funcs;
    char *arg0; char **args; int nargs;
    int status, exit_req, exit_code;
    int opt_a, opt_e, opt_u, opt_x, opt_f, opt_C, pipefail; unsigned int opt_extra;
    int no_errexit;
    char *trap_exit;
    char *trap_err;
    char *trap_ret;
    int loop_depth, brk, cont, ret_flag, ret_code;
    Local *locals; int func_depth;
    Cmd *root;
} Shell;
extern Shell sh;
extern int sp_line;
const char *sp_skip_dquote(const char *q);
const char *sp_skip_subst(const char *q, char close);
int parse_script(const char *src, Cmd **out, char *err, size_t errcap);
int eval_cmd(Cmd *c);
void eval_script(const char *src, const char *name, char *err, size_t errcap);
void sp_err(int line, const char *fmt, ...);
int expand_words(Word *w, int nw, char ***outv);
char *expand_one(const char *raw);
char *var_get(const char *name);
void var_set(const char *name, const char *val, int exported);
void var_unset(const char *name);
int run_file(const char *path, int argc, char **argv);
int glob_match(const char *pat, const char *str);
char *trim_crlf(char *s);
#endif
