/* SPDX-License-Identifier: Apache-2.0 */
/* shellpretty: lexer, whole-script parser and CLI. */
#define _GNU_SOURCE
#include "shell.h"
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

Shell sh;
static char gerr[512];
void sp_err(int line, const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "shellpretty: ");
    if (line > 0) fprintf(stderr, "line %d: ", line);
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
}
static void seterr(const char *m, int line) { if (!gerr[0]) snprintf(gerr, sizeof(gerr), "line %d: %s", line, m); }

enum { TW = 1, TOP = 2, TNL = 3, THD = 4, TEOF = 5, TARITH = 6 };
typedef struct { int type; char *s; char *here; char *rawdelim; int expand; int line; } Tok;
static Tok *tv; static int tn, tcap, tp;
static void tok(int type, const char *s, size_t n, int line)
{
    if (tn == tcap) { tcap = tcap ? tcap * 2 : 128; tv = realloc(tv, sizeof(Tok) * (size_t)tcap); }
    tv[tn].type = type; tv[tn].line = line; tv[tn].here = NULL; tv[tn].rawdelim = NULL; tv[tn].expand = 1;
    tv[tn].s = malloc(n + 1); if (n) memcpy(tv[tn].s, s, n); tv[tn].s[n] = 0; tn++;
}
static int opc(int c) { return c == ';' || c == '|' || c == '&' || c == '<' || c == '>' || c == '(' || c == ')'; }
static int iswordreserved(const char *s) { return !strcmp(s, "{") || !strcmp(s, "}"); }

/* Lex full source; here-doc bodies are collected when the newline ending the
 * command is reached and stored on the already-emitted here-doc token. */
/* ------- end of a quoted string or substitution, shared by lexer and expander -------
 * Both must agree where "...", $(...), ${...} and `...` end, so both call these.
 * Each gets the first byte after the opener and returns the closer, or NULL. */
static const char *skip_heredoc_word(const char *q, char *word, size_t cap, int *strip)
{
    size_t n = 0; char quote = 0;
    *strip = 0; if (*q == '-') { *strip = 1; q++; }
    while (*q == ' ' || *q == '\t') q++;
    for (; *q; q++) {
        if (quote) { if (*q == quote) { quote = 0; continue; } }
        else if (*q == '\'' || *q == '"') { quote = *q; continue; }
        else if (*q == '\\' && q[1]) q++;
        else if (isspace((unsigned char)*q) || strchr(";&|<>()", *q)) break;
        if (n + 1 < cap) word[n++] = *q;
    }
    word[n] = 0; return q;
}
static const char *skip_heredoc_body(const char *q, const char *word, int strip)
{
    size_t wl = strlen(word);
    while (*q) {
        const char *e = strchr(q, '\n'), *s = q; size_t l;
        if (strip) while (*s == '\t') s++;
        l = e ? (size_t)(e - s) : strlen(s);
        if (l && s[l - 1] == '\r') l--;
        if (l == wl && !memcmp(s, word, wl)) return e ? e + 1 : s + l;
        if (!e) return q + strlen(q);
        q = e + 1;
    }
    return q;
}
const char *sp_skip_dquote(const char *q)
{
    while (*q && *q != '"') {
        const char *e;
        if (*q == '\\' && q[1]) { q += 2; continue; }
        if (*q == '$' && (q[1] == '(' || q[1] == '{')) { e = sp_skip_subst(q + 2, q[1] == '(' ? ')' : '}'); if (!e) return NULL; q = e + 1; continue; }
        if (*q == '`') { for (q++; *q && *q != '`'; q++) if (*q == '\\' && q[1]) q++; if (!*q) return NULL; }
        q++;
    }
    return *q ? q : NULL;
}
/* close is ')' for $( <( >( and '}' for ${ */
const char *sp_skip_subst(const char *q, char close)
{
    int code = close == ')' && *q != '(';   /* not $((...)): comments, here-documents and case exist */
    int depth = 0, incase = 0, start = 1;   /* start: a command word may begin here */
    struct { char word[64]; int strip; } here[8]; int nh = 0;
    while (*q) {
        const char *e; char c = *q;
        if (c == '\\' && q[1]) { q += 2; start = 0; continue; }
        if (c == '\'' && close == ')') { q = strchr(q + 1, '\''); if (!q) return NULL; q++; start = 0; continue; }
        if (c == '"' && close == ')') { q = sp_skip_dquote(q + 1); if (!q) return NULL; q++; start = 0; continue; }
        if (c == '`') { for (q++; *q && *q != '`'; q++) if (*q == '\\' && q[1]) q++; if (!*q) return NULL; q++; start = 0; continue; }
        if (c == '$' && (q[1] == '(' || q[1] == '{')) { e = sp_skip_subst(q + 2, q[1] == '(' ? ')' : '}'); if (!e) return NULL; q = e + 1; start = 0; continue; }
        if (code) {
            if (c == '#' && (isspace((unsigned char)q[-1]) || strchr(";&|(", q[-1]))) { while (*q && *q != '\n') q++; continue; }
            if (c == '(' && q[1] == '(' && start) { e = sp_skip_subst(q + 1, ')'); if (!e) return NULL; q = e + 1; start = 0; continue; }
            if (c == '<' && q[1] == '<' && q[2] == '<') { q += 3; continue; }
            if (c == '<' && q[1] == '<') { if (nh == 8) return NULL; q = skip_heredoc_word(q + 2, here[nh].word, sizeof(here[nh].word), &here[nh].strip); nh++; continue; }
            if (c == '\n') { q++; for (int k = 0; k < nh; k++) q = skip_heredoc_body(q, here[k].word, here[k].strip); nh = 0; start = 1; continue; }
            if (start && isalpha((unsigned char)c)) {
                size_t l = 0; while (isalnum((unsigned char)q[l]) || q[l] == '_') l++;
                start = (l == 2 && (!memcmp(q, "do", 2) || !memcmp(q, "if", 2))) || (l == 4 && (!memcmp(q, "then", 4) || !memcmp(q, "else", 4) || !memcmp(q, "elif", 4))) || (l == 5 && (!memcmp(q, "while", 5) || !memcmp(q, "until", 5)));
                if (l == 4 && !memcmp(q, "case", 4)) incase++; else if (l == 4 && incase && !memcmp(q, "esac", 4)) incase--;
                q += l; continue;
            }
        }
        if (close == ')' && c == '(') { depth++; start = 1; q++; continue; }
        if (c == close) { if (depth) depth--; else if (!(code && incase)) return q; q++; start = 1; continue; }   /* in a case, ')' ends a pattern */
        if (strchr(";&|{!", c)) start = 1; else if (!isspace((unsigned char)c)) start = 0;
        q++;
    }
    return NULL;
}

static int lex_all(const char *src, char *err, size_t ec)
{
    int i = 0, line = 1; int pend[32], np = 0;
    int n = (int)strlen(src);
    int in_test = 0;
    while (i < n) {
        unsigned char c = (unsigned char)src[i];
        if (c == '\\' && src[i + 1] == '\n') { i += 2; line++; continue; }
        if (c == '\\' && src[i + 1] == '\r' && src[i + 2] == '\n') { i += 3; line++; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }
        if (c == '\n') {
            i++; int nl = line++;
            for (int k = 0; k < np; k++) {
                Tok *h = &tv[pend[k]]; PcBuf b; memset(&b, 0, sizeof(b)); pc_buf_init(&b);
                for (;;) {
                    if (i > n) break;
                    const char *ls = src + i; const char *le = strchr(ls, '\n'); size_t ll = le ? (size_t)(le - ls) : strlen(ls);
                    size_t ts = 0; if (h->type == 11) while (ts < ll && ls[ts] == '\t') ts++;
                    size_t ee = ll; if (ee > ts && ls[ee - 1] == '\r') ee--;
                    if (ee - ts == strlen(h->s) && !memcmp(ls + ts, h->s, ee - ts)) { i += (int)ll + (le ? 1 : 0); if (le) line++; break; }
                    { size_t al = ll - ts; if (al && ls[ts + al - 1] == '\r') al--; pc_buf_append(&b, ls + ts, al); } if (le) { pc_buf_appendc(&b, '\n'); i += (int)ll + 1; line++; } else i += (int)ll;
                    if (!le) break;
                }
                h->here = b.s ? b.s : pc_strdup("");
            }
            np = 0;
            tok(TNL, "\n", 1, nl); continue;
        }
        if (c == '#') { while (i < n && src[i] != '\n') i++; continue; }
        int sl = line;
        if ((c == '<' || c == '>') && src[i + 1] == '(') {
            const char *e = sp_skip_subst(src + i + 2, ')');
            if (!e) { snprintf(err, ec, "line %d: unterminated process substitution", sl); return -1; }
            size_t j = (size_t)(e - src); for (const char *z = src + i; z < e; z++) if (*z == '\n') line++;
            tok(TW, src + i, j + 1 - (size_t)i, sl); i = (int)j + 1; continue;
        }
        if (c == '(' && src[i + 1] == '(') {
            tok(TOP, "((", 2, sl); i += 2; size_t astart = (size_t)i; int adepth = 0; int closed = 0;
            while (src[i]) {
                char ac = src[i];
                if (ac == '(') { adepth++; i++; continue; }
                if (ac == ')') {
                    if (adepth > 0) { adepth--; i++; continue; }
                    if (src[i + 1] == ')') { closed = 1; break; }
                    break;
                }
                if (ac == '\n') line++;
                i++;
            }
            tok(TARITH, src + astart, (size_t)i - astart, sl);
            if (closed) { tok(TOP, "))", 2, line); i += 2; }
            continue;
        }
        /* here-doc introducers consume their delimiter */
        if (!strncmp(src + i, "<<<", 3)) { tok(TOP, "<<<", 3, sl); i += 3; continue; }
        if (!strncmp(src + i, "<<", 2)) {
            i += 2; int strip = 0; if (src[i] == '-') { strip = 1; i++; }
            while (src[i] == ' ' || src[i] == '\t') i++;
            size_t ds = (size_t)i; int quoted = 0;
            while (i < n) {
                unsigned char dc = (unsigned char)src[i];
                if (dc == '\'') { quoted = 1; i++; while (i < n && src[i] != '\'') i++; if (i < n) i++; continue; }
                if (dc == '"') { quoted = 1; i++; while (i < n && src[i] != '"') { if (src[i] == '\\' && i + 1 < n) i += 2; else i++; } if (i < n) i++; continue; }
                if (dc == '\\' && i + 1 < n) { quoted = 1; i += 2; continue; }
                if (isspace(dc) || opc(dc)) break;
                i++;
            }
            PcBuf d; memset(&d, 0, sizeof(d)); pc_buf_init(&d);
            for (size_t z = ds; z < (size_t)i; z++) if (src[z] != '\'' && src[z] != '"' && src[z] != '\\') pc_buf_appendc(&d, src[z]);
            if (!d.len) { snprintf(err, ec, "line %d: missing here-document delimiter", sl); return -1; }
            tok(strip ? 11 : 10, d.s, d.len, sl); tv[tn - 1].expand = !quoted;
            { size_t rl = (size_t)i - ds; tv[tn - 1].rawdelim = malloc(rl + 1); if (rl) memcpy(tv[tn - 1].rawdelim, src + ds, rl); tv[tn - 1].rawdelim[rl] = 0; }
            pc_buf_free(&d);
            if (np < 32) pend[np++] = tn - 1;
            continue;
        }
        /* generic numbered/dup redirection operators: [N]>, [N]>>, [N]<, [N]>&M, [N]<&M, >&M, <&M */
        if (isdigit((unsigned char)c) || (c == '>' && src[i + 1] == '&') || (c == '<' && src[i + 1] == '&')) {
            size_t j = (size_t)i;
            if (isdigit((unsigned char)c)) { while (isdigit((unsigned char)src[j])) j++; }
            int has_prefix = j > (size_t)i;
            if ((src[j] == '>' && src[j + 1] == '&' && (isdigit((unsigned char)src[j + 2]) || src[j + 2] == '-')) || (src[j] == '<' && src[j + 1] == '&' && (isdigit((unsigned char)src[j + 2]) || src[j + 2] == '-'))) {
                j += 2; if (src[j] == '-') j++; else while (isdigit((unsigned char)src[j])) j++;
                if ((has_prefix || j > (size_t)i) && !(has_prefix && src[j] == '&')) { tok(TOP, src + i, j - (size_t)i, sl); i = (int)j; continue; }
            } else if ((src[j] == '>' || src[j] == '<') && src[j + 1] == '&') {
                j += 2; if (has_prefix || j > (size_t)i) { tok(TOP, src + i, j - (size_t)i, sl); i = (int)j; continue; }
            } else if (has_prefix && src[j] == '<' && src[j + 1] == '<' && src[j + 2] == '<') {
                j += 3; tok(TOP, src + i, j - (size_t)i, sl); i = (int)j; continue;
            } else if (has_prefix && (src[j] == '>' || src[j] == '<')) {
                j++;
                if (src[j - 1] == '>' && src[j] == '>') j++; else if (src[j - 1] == '>' && src[j] == '|') j++;
                if (j > (size_t)i + 1) { tok(TOP, src + i, j - (size_t)i, sl); i = (int)j; continue; }
            }
        }
        /* automatic fd allocation redirection: {varname}[> >> < >&N <&N >&-] */
        if (c == '{') {
            size_t j = (size_t)i + 1;
            if (isalpha((unsigned char)src[j]) || src[j] == '_') {
                j++; while (isalnum((unsigned char)src[j]) || src[j] == '_') j++;
                if (src[j] == '}' && (src[j + 1] == '>' || src[j + 1] == '<')) {
                    size_t k = j + 1;
                    if (src[k] == '>') { k++; if (src[k] == '>') k++; else if (src[k] == '|') k++; }
                    else k++;
                    if (src[k] == '&') { k++; if (src[k] == '-') k++; else while (isdigit((unsigned char)src[k])) k++; }
                    tok(TOP, src + i, k - (size_t)i, sl); i = (int)k; continue;
                }
            }
        }
        /* operators */
        static const char *ops[] = { "2>&1", "2>>", "&&", "||", "&>", ">&2", ">>", "2>", "<<", "<<<", ";;&", ";&", ";;", ";", "|", "&", "<", ">|", ">", "(", ")", NULL };
        if ((opc(c) && !(in_test && (c == '(' || c == ')' || (c == '|' && src[i + 1] != '|')))) || (c == '2' && src[i + 1] == '>')) {
            int matched = 0;
            for (int k = 0; ops[k]; k++) {
                size_t l = strlen(ops[k]);
                if (!strncmp(src + i, ops[k], l)) {
                    if (!strcmp(ops[k], "&")) { snprintf(err, ec, "line %d: background jobs (&) are not supported", sl); return -1; }
                    tok(TOP, ops[k], l, sl); i += (int)l; matched = 1; break;
                }
            }
            if (matched) continue;
        }
        if ((c == '{' || c == '}') && (i + 1 >= n || isspace((unsigned char)src[i + 1]) || src[i + 1] == ';')) { tok(TOP, (char *)&src[i], 1, sl); i++; continue; }
        /* word */
        PcBuf w; memset(&w, 0, sizeof(w)); pc_buf_init(&w);
        while (i < n) {
            c = (unsigned char)src[i];
            if (c == '\\') { if (src[i + 1] == '\n') { i += 2; line++; continue; } pc_buf_appendc(&w, src[i++]); if (i < n) pc_buf_appendc(&w, src[i++]); continue; }
            if (c == '\'' || c == '"') {
                if (c == '"') {
                    const char *e = sp_skip_dquote(src + i + 1);
                    if (!e) { snprintf(err, ec, "line %d: unterminated quote", sl); pc_buf_free(&w); return -1; }
                    for (; src + i < e; i++) { if (src[i] == '\n') line++; pc_buf_appendc(&w, src[i]); }
                    pc_buf_appendc(&w, src[i++]); continue;
                }
                char q = (char)c; pc_buf_appendc(&w, q); i++;
                while (i < n && src[i] != q) {
                    if (q == '"' && src[i] == '\\' && i + 1 < n) { pc_buf_appendc(&w, src[i++]); pc_buf_appendc(&w, src[i++]); continue; }
                    if (src[i] == '\n') line++;
                    pc_buf_appendc(&w, src[i++]);
                }
                if (i >= n) { snprintf(err, ec, "line %d: unterminated quote", sl); pc_buf_free(&w); return -1; }
                pc_buf_appendc(&w, q); i++; continue;
            }
            if (c == '`') {
                pc_buf_appendc(&w, src[i++]);
                while (i < n && src[i] != '`') { if (src[i] == '\\' && i + 1 < n) { pc_buf_appendc(&w, src[i++]); } if (src[i] == '\n') line++; pc_buf_appendc(&w, src[i++]); }
                if (i >= n) { snprintf(err, ec, "line %d: unterminated backquote", sl); pc_buf_free(&w); return -1; }
                pc_buf_appendc(&w, src[i++]); continue;
            }
            if ((c == '<' || c == '>') && i + 1 < n && src[i + 1] == '(') {
                const char *e = sp_skip_subst(src + i + 2, ')');
                if (!e) { snprintf(err, ec, "line %d: unterminated process substitution", sl); pc_buf_free(&w); return -1; }
                for (; src + i <= e; i++) { if (src[i] == '\n') line++; pc_buf_appendc(&w, src[i]); }
                continue;
            }
            if (c == '$' && i + 1 < n && (src[i + 1] == '(' || src[i + 1] == '{')) {
                const char *e = sp_skip_subst(src + i + 2, src[i + 1] == '(' ? ')' : '}');
                if (!e) { snprintf(err, ec, "line %d: unterminated $%c", sl, src[i + 1]); pc_buf_free(&w); return -1; }
                for (; src + i <= e; i++) { if (src[i] == '\n') line++; pc_buf_appendc(&w, src[i]); }
                continue;
            }
            if (c == '$' && i + 1 < n && src[i + 1] == '\'') {
                pc_buf_appendc(&w, src[i++]); pc_buf_appendc(&w, src[i++]);
                while (i < n && src[i] != '\'') { if (src[i] == '\\' && i + 1 < n) pc_buf_appendc(&w, src[i++]); pc_buf_appendc(&w, src[i++]); }
                if (i < n) pc_buf_appendc(&w, src[i++]); continue;
            }
            if ((c == '@' || c == '?' || c == '*' || c == '+' || c == '!') && src[i + 1] == '(') {
                pc_buf_appendc(&w, (char)c); pc_buf_appendc(&w, '('); i += 2; int ed = 1;
                while (i < n && ed > 0) {
                    unsigned char ec = (unsigned char)src[i];
                    if (ec == '\\' && i + 1 < n) { pc_buf_appendc(&w, src[i++]); pc_buf_appendc(&w, src[i++]); continue; }
                    if (ec == '(') ed++; else if (ec == ')') ed--;
                    if (ec == '\n') line++;
                    pc_buf_appendc(&w, src[i++]);
                }
                if (ed) { snprintf(err, ec, "line %d: unterminated extglob pattern", sl); pc_buf_free(&w); return -1; }
                continue;
            }
            if (isspace(c) || (opc(c) && !(in_test && (c == '(' || c == ')' || (c == '|' && src[i + 1] != '|'))))) break;
            pc_buf_appendc(&w, (char)c); i++;
        }
        if (!w.len) { pc_buf_free(&w); if (i < n) i++; continue; }
        if (w.len == 2 && !memcmp(w.s, "[[", 2)) in_test = 1; else if (w.len == 2 && !memcmp(w.s, "]]", 2)) in_test = 0;
        tok(TW, w.s, w.len, sl); pc_buf_free(&w);
    }
    for (int k = 0; k < np; k++) if (!tv[pend[k]].here) tv[pend[k]].here = pc_strdup("");
    tok(TEOF, "", 0, line); return 0;
}

static Cmd *ncmd(CmdKind k, int line) { Cmd *c = calloc(1, sizeof(Cmd)); if (c) { c->kind = k; c->line = line; } return c; }
static int eofp(void) { return tv[tp].type == TEOF; }
static int wd(const char *s) { return tv[tp].type == TW && !strcmp(tv[tp].s, s); }
static int opp(const char *s) { return tv[tp].type == TOP && !strcmp(tv[tp].s, s); }
static void skipnl(void) { while (tv[tp].type == TNL) tp++; }
static void addw(Cmd *c, const char *s, int line) { c->words = realloc(c->words, sizeof(Word) * (size_t)(c->nw + 1)); c->words[c->nw].raw = pc_strdup(s); c->words[c->nw].line = line; c->nw++; }
static void addr(Cmd *c, Redir *r) { if (!c->redirs) c->redirs = r; else { Redir *q = c->redirs; while (q->next) q = q->next; q->next = r; } }
static int fdvarredirop(const char *s) {
    if (s[0] != '{') return 0;
    const char *rb = strchr(s, '}'); if (!rb || rb == s + 1) return 0;
    for (const char *q = s + 1; q < rb; q++) if (!isalnum((unsigned char)*q) && *q != '_') return 0;
    if (!(isalpha((unsigned char)s[1]) || s[1] == '_')) return 0;
    const char *suf = rb + 1;
    if (!strcmp(suf, ">") || !strcmp(suf, ">|") || !strcmp(suf, ">>") || !strcmp(suf, "<") || !strcmp(suf, "<<<")) return 1;
    if (!strcmp(suf, ">&") || !strcmp(suf, "<&")) return 1;
    if (!strncmp(suf, ">&", 2) && (isdigit((unsigned char)suf[2]) || suf[2] == '-')) return 1;
    if (!strncmp(suf, "<&", 2) && (isdigit((unsigned char)suf[2]) || suf[2] == '-')) return 1;
    return 0;
}
static int genericredirop(const char *s) {
    size_t gi = 0; while (isdigit((unsigned char)s[gi])) gi++;
    const char *suf = s + gi;
    if (!gi) { if (!strcmp(suf, ">&") || !strcmp(suf, "<&")) return 1; if (!strncmp(suf, ">&", 2) && (isdigit((unsigned char)suf[2]) || suf[2] == '-')) return 1; if (!strncmp(suf, "<&", 2) && (isdigit((unsigned char)suf[2]) || suf[2] == '-')) return 1; return 0; }
    if (!strcmp(suf, ">") || !strcmp(suf, ">|") || !strcmp(suf, ">>") || !strcmp(suf, "<") || !strcmp(suf, "<<<")) return 1;
    if (!strcmp(suf, ">&") || !strcmp(suf, "<&")) return 1;
    if (!strncmp(suf, ">&", 2) && (isdigit((unsigned char)suf[2]) || suf[2] == '-')) return 1;
    if (!strncmp(suf, "<&", 2) && (isdigit((unsigned char)suf[2]) || suf[2] == '-')) return 1;
    return 0;
}
static int redirop(void) {
    if (tv[tp].type == THD || tv[tp].type == 10 || tv[tp].type == 11) return 1;
    if (tv[tp].type != TOP) return 0;
    return !strcmp(tv[tp].s, "<") || !strcmp(tv[tp].s, ">") || !strcmp(tv[tp].s, ">|") || !strcmp(tv[tp].s, ">>") || !strcmp(tv[tp].s, "2>") || !strcmp(tv[tp].s, "2>>") || !strcmp(tv[tp].s, "2>&1") || !strcmp(tv[tp].s, ">&2") || !strcmp(tv[tp].s, "&>") || !strcmp(tv[tp].s, "<<<") || tv[tp].type == THD || genericredirop(tv[tp].s) || fdvarredirop(tv[tp].s);
}
static Redir *parseredir(void)
{
    Tok *t = &tv[tp]; int kind = 0, fd = 0; int line = t->line;
    if (t->type == THD || t->type == 10 || t->type == 11) { kind = t->type == 11 ? 11 : 10; fd = 0; }
    else if (!strcmp(t->s, "<")) { kind = 1; fd = 0; } else if (!strcmp(t->s, ">")) { kind = 2; fd = 1; } else if (!strcmp(t->s, ">|")) { kind = 18; fd = 1; } else if (!strcmp(t->s, ">>")) { kind = 3; fd = 1; }
    else if (!strcmp(t->s, "2>")) { kind = 4; fd = 2; } else if (!strcmp(t->s, "2>>")) { kind = 5; fd = 2; } else if (!strcmp(t->s, "2>&1")) { kind = 6; fd = 2; }
    else if (!strcmp(t->s, ">&2")) { kind = 7; fd = 1; } else if (!strcmp(t->s, "&>")) { kind = 8; fd = 1; } else if (!strcmp(t->s, "<<<")) { kind = 9; fd = 0; }
    const char *dup_tgt = NULL; const char *gs = t->s;
    if (!kind) {
        int gd = 0; size_t gi = 0; const char *suf = gs;
        if (gs[0] == '{') {
            const char *rb = strchr(gs, '}'); if (!rb) return NULL; gi = (size_t)(rb - gs) + 1; suf = gs + gi;
            if (!strcmp(suf, ">")) { kind = 12; }
            else if (!strcmp(suf, ">|")) { kind = 18; }
            else if (!strcmp(suf, ">>")) { kind = 13; }
            else if (!strcmp(suf, "<")) { kind = 14; }
            else if (!strcmp(suf, ">&-")) { kind = 17; }
            else if (!strcmp(suf, ">&") || !strcmp(suf, "<&")) { kind = suf[0] == '>' ? 15 : 16; }
            else if (!strncmp(suf, ">&", 2) && suf[2]) { kind = 15; dup_tgt = suf + 2; }
            else if (!strncmp(suf, "<&", 2) && suf[2]) { kind = 16; dup_tgt = suf + 2; }
        } else {
            while (isdigit((unsigned char)gs[gi])) { gd = gd * 10 + (gs[gi] - '0'); gi++; }
            suf = gs + gi;
            if (!gi) { if (!strncmp(suf, ">&", 2)) gd = 1; else if (!strncmp(suf, "<&", 2)) gd = 0; }
            if (!strcmp(suf, ">")) { kind = 12; fd = gd; }
            else if (!strcmp(suf, ">|")) { kind = 18; fd = gd; }
            else if (!strcmp(suf, ">>")) { kind = 13; fd = gd; }
            else if (!strcmp(suf, "<")) { kind = 14; fd = gd; }
            else if (!strcmp(suf, "<<<")) { kind = 9; fd = gd; }
            else if (!strcmp(suf, ">&") || !strcmp(suf, "<&")) { kind = suf[0] == '>' ? 15 : 16; fd = gd; }
            else if (!strncmp(suf, ">&", 2) && suf[2]) { kind = 15; fd = gd; dup_tgt = suf + 2; }
            else if (!strncmp(suf, "<&", 2) && suf[2]) { kind = 16; fd = gd; dup_tgt = suf + 2; }
        }
    }
    if (!kind) return NULL;
    tp++; Redir *r = calloc(1, sizeof(Redir)); r->kind = kind; r->fd = fd; r->line = line;
    if (gs[0] == '{') { const char *rb = strchr(gs, '}'); size_t vl = (size_t)(rb - gs - 1); r->fdvar = malloc(vl + 1); memcpy(r->fdvar, gs + 1, vl); r->fdvar[vl] = 0; }
    if (kind == 10 || kind == 11) { r->here = pc_strdup(t->here ? t->here : ""); r->here_expand = t->expand; r->target = malloc(sizeof(Word)); r->target->raw = pc_strdup(t->rawdelim ? t->rawdelim : t->s); r->target->line = line; return r; }
    if (kind == 6 || kind == 7) return r;
    if (kind == 17) return r;
    if ((kind == 15 || kind == 16) && dup_tgt) { r->target = malloc(sizeof(Word)); r->target->raw = pc_strdup(dup_tgt); r->target->line = line; return r; }
    if (tv[tp].type != TW) { seterr("redirection missing target", line); free(r); return NULL; }
    r->target = malloc(sizeof(Word)); r->target->raw = pc_strdup(tv[tp].s); r->target->line = tv[tp].line; tp++;
    return r;
}
static Cmd *parse_list(int stop), *parse_cmd(void);
static Cmd *parse_pipe(void)
{
    int neg = 0, line = tv[tp].line;
    while (wd("!")) { neg ^= 1; tp++; }
    if (wd("time")) {
        int tline = tv[tp].line; tp++;
        int posixflag = 0;
        if (wd("-p") || wd("--")) { posixflag = 1; tp++; }
        Cmd *inner = NULL;
        int at_end = tv[tp].type == TEOF || tv[tp].type == TNL || opp(";") || opp(")") || opp("}") || opp("&&") || opp("||") || opp("&") || opp("|");
        if (!at_end) { inner = parse_pipe(); if (!inner) return NULL; }
        Cmd *tn = ncmd(C_TIME, tline); tn->left = inner; tn->has_in = posixflag; tn->neg = neg;
        return tn;
    }
    Cmd *l = parse_cmd(); if (!l) return NULL;
    while (opp("|")) { tp++; skipnl(); Cmd *r = parse_cmd(); if (!r) return NULL; Cmd *p = ncmd(C_PIPE, line); p->left = l; p->right = r; l = p; }
    l->neg ^= neg;
    return l;
}
static Cmd *parse_andor(void)
{
    Cmd *l = parse_pipe(); if (!l) return NULL;
    for (;;) {
        CmdKind k = opp("&&") ? C_AND : opp("||") ? C_OR : (CmdKind)0; if (!k) break;
        int line = tv[tp].line; tp++; skipnl(); Cmd *r = parse_pipe(); if (!r) return NULL; Cmd *n = ncmd(k, line); n->left = l; n->right = r; l = n;
    }
    return l;
}
static void trailing_redirs(Cmd *c) { while (redirop()) { Redir *r = parseredir(); if (!r) break; addr(c, r); } }
static int isstop(int stop, const char *s)
{
    if (stop == 1) return !strcmp(s, "then") || !strcmp(s, "elif") || !strcmp(s, "else") || !strcmp(s, "fi");
    if (stop == 2) return !strcmp(s, "do");
    if (stop == 3) return !strcmp(s, "done");
    if (stop == 4) return !strcmp(s, "esac");
    return 0;
}
static Cmd *parse_list(int stop)
{
    skipnl(); Cmd *head = NULL;
    while (!eofp()) {
        if (opp(")") || opp("}") || opp(";;") || opp(";&") || opp(";;&")) break;
        if (tv[tp].type == TW && isstop(stop, tv[tp].s)) break;
        int line = tv[tp].line; Cmd *p = parse_andor(); if (!p) return NULL;
        if (head) { Cmd *l = ncmd(C_LIST, line); l->left = head; l->right = p; head = l; } else head = p;
        if (tv[tp].type == TNL || opp(";")) { while (tv[tp].type == TNL || opp(";")) tp++; skipnl(); continue; }
        break;
    }
    return head;
}
static Cmd *parse_cmd(void)
{
    if (eofp()) { seterr("unexpected end of script", tv[tp].line); return NULL; }
    int line = tv[tp].line;
    if (wd("if")) {
        tp++; Cmd *n = ncmd(C_IF, line);
        n->left = parse_list(1); if (!n->left) { seterr("if: missing condition", line); return NULL; }
        if (!wd("then")) { seterr("if: expected 'then'", tv[tp].line); return NULL; } tp++;
        n->right = parse_list(1); if (!n->right) { seterr("if: missing body", line); return NULL; }
        if (wd("elif")) { Cmd *cur = n; while (wd("elif")) { tp++; Cmd *sub = ncmd(C_IF, tv[tp].line); sub->left = parse_list(1); if (!sub->left) { seterr("elif: missing condition", tv[tp].line); return NULL; } if (!wd("then")) { seterr("elif: expected then", tv[tp].line); return NULL; } tp++; sub->right = parse_list(1); if (!sub->right) { seterr("elif: missing body", tv[tp].line); return NULL; } cur->third = sub; cur = sub; } if (wd("else")) { tp++; cur->third = parse_list(1); if (!cur->third) { seterr("else: missing body", line); return NULL; } } }
        else if (wd("else")) { tp++; n->third = parse_list(1); if (!n->third) { seterr("else: missing body", line); return NULL; } }
        if (!wd("fi")) { seterr("if: missing 'fi'", line); return NULL; } tp++; trailing_redirs(n); return n;
    }
    if (wd("for")) {
        tp++;
        if (opp("((")) {
            tp++; if (tv[tp].type != TARITH) { seterr("for ((...)): missing arithmetic expression", line); return NULL; }
            const char *body = tv[tp].s; tp++;
            if (!opp("))")) { seterr("for ((...)): missing '))'", line); return NULL; } tp++;
            PcBuf parts[3]; for (int q = 0; q < 3; q++) { memset(&parts[q], 0, sizeof(PcBuf)); pc_buf_init(&parts[q]); }
            const char *seg = body; int adepth = 0, pi = 0, bad = 0;
            for (const char *q = body;; q++) {
                char ch = *q;
                if (ch == '(') adepth++;
                else if (ch == ')' && adepth > 0) adepth--;
                if (ch == ';' && adepth == 0) {
                    if (pi < 3) pc_buf_append(&parts[pi], seg, (size_t)(q - seg));
                    pi++; if (pi > 3) { bad = 1; }
                    seg = q + 1;
                }
                if (ch == '\0') break;
            }
            if (bad || pi > 3) { seterr("for ((...)): too many semicolons", line); for (int q = 0; q < 3; q++) pc_buf_free(&parts[q]); return NULL; }
            if (pi < 3) pc_buf_append(&parts[pi], seg, strlen(seg));
            Cmd *n = ncmd(C_FOR_ARITH, line);
            size_t pl[3] = { parts[0].len, parts[1].len, parts[2].len };
            n->a1 = pc_buf_take(&parts[0], &pl[0]); n->a2 = pc_buf_take(&parts[1], &pl[1]); n->a3 = pc_buf_take(&parts[2], &pl[2]);
            if (!n->a1) n->a1 = pc_strdup(""); if (!n->a2) n->a2 = pc_strdup(""); if (!n->a3) n->a3 = pc_strdup("");
            while (tv[tp].type == TNL || opp(";")) tp++;
            if (!wd("do")) { seterr("for ((...)): expected 'do'", tv[tp].line); return NULL; } tp++;
            n->right = parse_list(3); if (!n->right) { seterr("for ((...)): missing body", line); return NULL; }
            if (!wd("done")) { seterr("for ((...)): missing 'done'", tv[tp].line); return NULL; } tp++; trailing_redirs(n); return n;
        }
        if (tv[tp].type != TW) { seterr("for: missing variable", line); return NULL; }
        Cmd *n = ncmd(C_FOR, line); n->name = pc_strdup(tv[tp].s); tp++;
        if (wd("in")) { n->has_in = 1; tp++; while (tv[tp].type == TW) { addw(n, tv[tp].s, tv[tp].line); tp++; } }
        while (tv[tp].type == TNL || opp(";")) tp++;
        if (!wd("do")) { seterr("for: expected 'do'", tv[tp].line); return NULL; } tp++;
        n->right = parse_list(3); if (!n->right) { seterr("for: missing body", line); return NULL; }
        if (!wd("done")) { seterr("for: missing 'done'", tv[tp].line); return NULL; } tp++; trailing_redirs(n); return n;
    }
    if (wd("select")) {
        tp++;
        if (tv[tp].type != TW) { seterr("select: missing variable", line); return NULL; }
        Cmd *n = ncmd(C_FOR, line); n->neg = 3; n->name = pc_strdup(tv[tp].s); tp++;
        if (wd("in")) { n->has_in = 1; tp++; while (tv[tp].type == TW) { addw(n, tv[tp].s, tv[tp].line); tp++; } }
        while (tv[tp].type == TNL || opp(";")) tp++;
        if (!wd("do")) { seterr("select: expected 'do'", tv[tp].line); return NULL; } tp++;
        n->right = parse_list(3); if (!n->right) { seterr("select: missing body", line); return NULL; }
        if (!wd("done")) { seterr("select: missing 'done'", tv[tp].line); return NULL; } tp++;
        trailing_redirs(n); return n;
    }
    if (wd("while") || wd("until")) {
        int until = wd("until"); tp++; Cmd *n = ncmd(C_WHILE, line); n->neg = until ? 2 : 0;
        n->left = parse_list(2); if (!n->left) { seterr("while: missing condition", line); return NULL; }
        if (!wd("do")) { seterr("while/until: expected 'do'", tv[tp].line); return NULL; } tp++;
        n->right = parse_list(3); if (!n->right) { seterr("while: missing body", line); return NULL; }
        if (!wd("done")) { seterr("while: missing 'done'", tv[tp].line); return NULL; } tp++; trailing_redirs(n); return n;
    }
    if (wd("case")) {
        tp++; if (tv[tp].type != TW) { seterr("case: missing word", line); return NULL; }
        Cmd *n = ncmd(C_CASE, line); addw(n, tv[tp].s, tv[tp].line); tp++; skipnl();
        if (!wd("in")) { seterr("case: expected 'in'", tv[tp].line); return NULL; } tp++; skipnl();
        CaseItem **tail = &n->cases;
        while (!eofp() && !wd("esac")) {
            if (opp("(")) tp++;
            CaseItem *ci = calloc(1, sizeof(CaseItem));
            while (!eofp() && !opp(")")) {
                if (tv[tp].type == TW) { ci->pats = realloc(ci->pats, sizeof(char *) * (size_t)(ci->np + 1)); ci->pats[ci->np++] = pc_strdup(tv[tp].s); tp++; }
                else if (opp("|")) tp++; else break;
            }
            if (!opp(")")) { seterr("case: expected ')'", tv[tp].line); return NULL; } tp++;
            ci->body = parse_list(4);
            if (opp(";;&")) { ci->fallthrough = 2; tp++; }
            else if (opp(";&")) { ci->fallthrough = 1; tp++; }
            else if (opp(";;")) { tp++; }
            while (tv[tp].type == TNL) tp++;
            *tail = ci; tail = &ci->next;
        }
        if (!wd("esac")) { seterr("case: missing 'esac'", tv[tp].line); return NULL; } tp++; trailing_redirs(n); return n;
    }
    if (opp("{")) { tp++; Cmd *n = ncmd(C_GROUP, line); n->left = parse_list(0); if (!opp("}")) { seterr("expected '}'", tv[tp].line); return NULL; } tp++; trailing_redirs(n); return n; }
    if (opp("((")) {
        tp++; if (tv[tp].type != TARITH) { seterr("((...)): missing arithmetic expression", line); return NULL; }
        Cmd *n = ncmd(C_ARITH_CMD, line); n->a1 = pc_strdup(tv[tp].s); tp++;
        if (!opp("))")) { seterr("((...)): missing '))'", line); return NULL; } tp++;
        trailing_redirs(n); return n;
    }
    if (opp("(")) { tp++; Cmd *n = ncmd(C_SUBSHELL, line); n->left = parse_list(0); if (!opp(")")) { seterr("expected ')'", tv[tp].line); return NULL; } tp++; trailing_redirs(n); return n; }
    if (wd("[[")) {
        tp++; Cmd *n = ncmd(C_TEST2, line);
        while (!eofp() && !wd("]]")) {
            if (tv[tp].type == TW) { addw(n, tv[tp].s, tv[tp].line); tp++; continue; }
            if (tv[tp].type == TOP && (!strcmp(tv[tp].s, "<") || !strcmp(tv[tp].s, ">") || !strcmp(tv[tp].s, "&&") || !strcmp(tv[tp].s, "||") || !strcmp(tv[tp].s, "(") || !strcmp(tv[tp].s, ")"))) { addw(n, tv[tp].s, tv[tp].line); tp++; continue; }
            seterr("unsupported operator in [[ ]]", tv[tp].line); return NULL;
        }
        if (!wd("]]")) { seterr("missing ']]'", line); return NULL; } tp++; trailing_redirs(n); return n;
    }
    if (wd("function")) {
        tp++;
        if (tp >= tn || tv[tp].type != TW) { seterr("function: expected function name", line); return NULL; }
        Cmd *n = ncmd(C_FUNC, line); n->name = pc_strdup(tv[tp].s); tp++;
        skipnl();
        if (opp("(")) { tp++; skipnl(); if (!opp(")")) { seterr("function: expected ')'", line); return NULL; } tp++; skipnl(); }
        if (!opp("{")) { seterr("function: expected '{'", line); return NULL; }
        n->left = parse_cmd(); if (!n->left) return NULL; return n;
    }
    if (tv[tp].type == TW && tp + 2 < tn && tv[tp + 1].type == TOP && !strcmp(tv[tp + 1].s, "(") && tv[tp + 2].type == TOP && !strcmp(tv[tp + 2].s, ")")) {
        {
            Cmd *n = ncmd(C_FUNC, line); n->name = pc_strdup(tv[tp].s); tp += 3; skipnl(); n->left = parse_cmd(); if (!n->left) return NULL; return n;
        }
    }
    Cmd *c = ncmd(C_SIMPLE, line); int saw = 0;
    while (!eofp()) {
        if (tv[tp].type == TW) {
            const char *s = tv[tp].s;
            if (saw && (opp("}") || opp(")") || opp(";;"))) break;
            if (tp + 2 < tn && tv[tp + 1].type == TOP && !strcmp(tv[tp + 1].s, "(") && tv[tp + 2].type == TOP && !strcmp(tv[tp + 2].s, ")")) { seterr("function definition not allowed here", tv[tp].line); return NULL; }
            {
                int arr = 0; const char *eq = strchr(s, '=');
                if (eq && eq > s && !saw) { for (const char *q = s; q < eq; q++) if (*q == '[' || *q == ']') arr = 1; }
                for (const char *q = s; (q = strstr(q, "${")) != NULL; q += 2) {
                    const char *e = strchr(q, '}'); if (!e) continue;
                    const char *nm = q + 2; size_t elen = (size_t)(e - nm);
                    if (memchr(q, '[', (size_t)(e - q))) {
                        const char *nb = nm; if (nb < e && (*nb == '#' || *nb == '!')) nb++;
                        while (nb < e && (isalnum((unsigned char)*nb) || *nb == '_')) nb++;
                        int pattern_bracket = nb < e && strchr("^,/#%:-+=?", *nb) != NULL;
                        int versinfo_ref = (strncmp(nm, "BASH_VERSINFO[", 14) == 0 && nb == nm + 13 && nb < e && *nb == '[');
                        if (versinfo_ref) {
                            const char *vi = nb + 1; int okref = vi < e && *vi >= '0' && *vi <= '9';
                            while (vi < e && *vi >= '0' && *vi <= '9') vi++;
                            if (!(vi + 1 == e && *vi == ']')) okref = 0;
                            versinfo_ref = okref;
                        }
                        int pipestatus_ref = 0;
                        { const char *psnm = nm; int plen = 0; if (*psnm == '#') { plen = 1; psnm++; }
                          if (!strncmp(psnm, "PIPESTATUS[", 11)) { const char *pi = psnm + 11; if (plen) { if (pi + 2 == e && (pi[0] == '@' || pi[0] == '*') && pi[1] == ']') pipestatus_ref = 1; } else if (pi + 2 == e && (pi[0] == '@' || pi[0] == '*') && pi[1] == ']') pipestatus_ref = 1; else { const char *pd = pi; if (*pd == '-') pd++; int dig = 0; while (*pd >= '0' && *pd <= '9') { pd++; dig++; } if (dig > 0 && pd + 1 == e && *pd == ']') pipestatus_ref = 1; } }
                          if (!strncmp(psnm, "BASH_REMATCH[", 13)) { const char *ri = psnm + 13; if (plen) { if (ri + 2 == e && (ri[0] == '@' || ri[0] == '*') && ri[1] == ']') pipestatus_ref = 1; } else if (ri + 2 == e && (ri[0] == '@' || ri[0] == '*') && ri[1] == ']') pipestatus_ref = 1; else { const char *rd = ri; if (*rd == '-') rd++; int dig = 0; while (*rd >= '0' && *rd <= '9') { rd++; dig++; } if (dig > 0 && rd + 1 == e && *rd == ']') pipestatus_ref = 1; } }
                          if (!strncmp(psnm, "FUNCNAME[", 9)) { const char *fnp = psnm + 9; if (plen) { if (fnp + 2 == e && (fnp[0] == '@' || fnp[0] == '*') && fnp[1] == ']') pipestatus_ref = 1; } else if (fnp + 2 == e && (fnp[0] == '@' || fnp[0] == '*') && fnp[1] == ']') pipestatus_ref = 1; else { const char *fd = fnp; if (*fd == '-') fd++; int dig = 0; while (*fd >= '0' && *fd <= '9') { fd++; dig++; } if (dig > 0 && fd + 1 == e && *fd == ']') pipestatus_ref = 1; } }
                          if (!strncmp(psnm, "BASH_ALIASES[", 13)) { const char *aip = psnm + 13; if (plen) { if (aip + 2 == e && (aip[0] == '@' || aip[0] == '*') && aip[1] == ']') pipestatus_ref = 1; } else { const char *ac = strchr(aip, ']'); if (ac && ac + 1 == e && ac > aip) pipestatus_ref = 1; } }
                          if (!strncmp(psnm, "BASH_CMDS[", 10)) { const char *cmp = psnm + 10; if (plen) { if (cmp + 2 == e && (cmp[0] == '@' || cmp[0] == '*') && cmp[1] == ']') pipestatus_ref = 1; } else { const char *cmc = strchr(cmp, ']'); if (cmc && cmc + 1 == e && cmc > cmp) pipestatus_ref = 1; } }
                          if (!strncmp(psnm, "DIRSTACK[", 9)) { const char *dsp = psnm + 9; if (plen) { if (dsp + 2 == e && (dsp[0] == '@' || dsp[0] == '*') && dsp[1] == ']') pipestatus_ref = 1; } else if (dsp + 2 == e && (dsp[0] == '@' || dsp[0] == '*') && dsp[1] == ']') pipestatus_ref = 1; else { const char *dd = dsp; if (*dd == '-') dd++; int dig = 0; while (*dd >= '0' && *dd <= '9') { dd++; dig++; } if (dig > 0 && dd + 1 == e && *dd == ']') pipestatus_ref = 1; } }
                          if (!strncmp(psnm, "BASH_LINENO[", 12)) { const char *lnp = psnm + 12; if (plen) { if (lnp + 2 == e && (lnp[0] == '@' || lnp[0] == '*') && lnp[1] == ']') pipestatus_ref = 1; } else if (lnp + 2 == e && (lnp[0] == '@' || lnp[0] == '*') && lnp[1] == ']') pipestatus_ref = 1; else { const char *ld = lnp; if (*ld == '-') ld++; int dig = 0; while (*ld >= '0' && *ld <= '9') { ld++; dig++; } if (dig > 0 && ld + 1 == e && *ld == ']') pipestatus_ref = 1; } }
                          if (!strncmp(psnm, "BASH_SOURCE[", 12)) { const char *bsp = psnm + 12; if (plen) { if (bsp + 2 == e && (bsp[0] == '@' || bsp[0] == '*') && bsp[1] == ']') pipestatus_ref = 1; } else if (bsp + 2 == e && (bsp[0] == '@' || bsp[0] == '*') && bsp[1] == ']') pipestatus_ref = 1; else { const char *bd = bsp; if (*bd == '-') bd++; int dig = 0; while (*bd >= '0' && *bd <= '9') { bd++; dig++; } if (dig > 0 && bd + 1 == e && *bd == ']') pipestatus_ref = 1; } } }
                        if (!pattern_bracket && !versinfo_ref && !pipestatus_ref) arr = 1;
                    }
                    int special = (elen == 1 && (nm[0] == '@' || nm[0] == '*')) || (elen == 2 && nm[0] == '#' && (nm[1] == '@' || nm[1] == '*'));
                    if (!special) {
                        int pos_slice = (nm + 1 < e && (nm[0] == '@' || nm[0] == '*') && nm[1] == ':');
                        if (!pos_slice) {
                            int indirect_ok = 0;
                            if (nm < e && *nm == '!') {
                                const char *nb = nm + 1;
                                if (nb < e && (isalpha((unsigned char)*nb) || *nb == '_')) {
                                    nb++; while (nb < e && (isalnum((unsigned char)*nb) || *nb == '_')) nb++;
                                    if (nb == e || (nb + 1 == e && (*nb == '*' || *nb == '@'))) indirect_ok = 1;
                                }
                                if (!indirect_ok) { seterr("indirect parameter expansion is not supported", tv[tp].line); return NULL; }
                            }
                            if (!indirect_ok) {
                                if (nm < e && (*nm == '@' || *nm == '*')) { seterr("positional/array parameter expansion is not supported", tv[tp].line); return NULL; }
                                if (nm < e && (*nm == '#' || *nm == '!')) nm++;
                                while (nm < e && (isalnum((unsigned char)*nm) || *nm == '_')) nm++;
                                if (nm < e && (*nm == '@' || *nm == '*')) {
                                    if (nm[0] == '@' && nm + 2 == e && strchr("QUuLEAaKPk", nm[1]) != NULL) { }
                                    else { seterr("positional/array parameter expansion is not supported", tv[tp].line); return NULL; }
                                }
                            }
                        }
                    }
                }
                for (const char *q = s; (q = strstr(q, "$((")) != NULL; q += 3) { const char *e = strstr(q, "))"); if (e && memchr(q, '[', (size_t)(e - q))) arr = 1; }
                if (arr) { seterr("arrays are not supported", tv[tp].line); return NULL; }
            }
            addw(c, s, tv[tp].line); saw = 1; tp++;
            if (opp("(")) { seterr("arrays are not supported", tv[tp].line); return NULL; }
            continue;
        }
        if (redirop()) { Redir *r = parseredir(); if (!r) return NULL; addr(c, r); continue; }
        break;
    }
    if (!saw && !c->redirs) { seterr("syntax error", line); return NULL; }
    return c;
}

int parse_script(const char *src, Cmd **out, char *err, size_t ec)
{
    err[0] = 0; gerr[0] = 0; tn = tp = tcap = 0; tv = NULL;
    if (!strncmp(src, "\xEF\xBB\xBF", 3)) src += 3;
    if (!strncmp(src, "#!", 2)) { while (*src && *src != '\n') src++; if (*src) src++; }
    if (lex_all(src, err, ec) != 0) return -1;
    Cmd *root = parse_list(0);
    if (!root && !gerr[0] && !err[0]) err[0] ? 0 : snprintf(err, ec, "syntax error");
    if (!gerr[0] && !eofp()) snprintf(gerr, sizeof(gerr), "line %d: syntax error near '%s'", tv[tp].line, tv[tp].s);
    if (gerr[0]) snprintf(err, ec, "%s", gerr);
    if (err[0] || !root) return -1;
    *out = root; return 0;
}
