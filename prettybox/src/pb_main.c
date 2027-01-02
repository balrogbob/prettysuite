/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* pb_main.c - prettybox multi-call dispatch, --list and per-mode help. */
#define _GNU_SOURCE
#include "pb.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const PbApplet table[] = {
    { "[", pb_test, "[ EXPRESSION ]", "Evaluate a conditional expression (alias of test; closing ] required)" },
    { "awk", pb_awk, "awk [-F FS] [-v var=val] [-f PROGFILE] PROGRAM [FILE...]", "Pattern scanning and processing language (practical subset)" },
    { "base32", pb_base32, "base32 [-di] [-w COLS] [FILE]", "Encode or decode RFC 4648 base32 data" },
    { "base64", pb_base64, "base64 [-di] [-w COLS] [FILE]", "Encode or decode base64 data" },
    { "basename", pb_basename, "basename [-az] [-s SUFFIX] NAME...", "Strip directory (and optional suffix) from names" },
    { "cat", pb_cat, "cat [-nbs] [FILE...]", "Concatenate files to stdout (with optional line numbering)" },
    { "chmod", pb_chmod, "chmod [-Rfv] MODE FILE...", "Change file mode bits (octal or symbolic modes)" },
    { "chown", pb_chown, "chown [-Rfv] OWNER[:[GROUP]] FILE...", "Change file owner and group" },
    { "comm", pb_comm, "comm [-123] FILE1 FILE2", "Compare two sorted files line by line" },
    { "cmp", pb_cmp, "cmp [-l] [-s] [-i SKIP] FILE1 FILE2 [SKIP1 [SKIP2]]", "Compare two files byte by byte" },
    { "cp", pb_cp, "cp [-rRpfvn] SOURCE... DEST", "Copy files and directories" },
    { "cut", pb_cut, "cut -f LIST [-d DELIM] [-s] [-b|-c LIST] [--complement] [FILE...]", "Select fields or bytes/characters from each line" },
    { "date", pb_date, "date [-u] [-d DATE] [+FORMAT]", "Display the current date/time or format an epoch/date" },
    { "df", pb_df, "df [-h] [-k] [-P] [FILE...]", "Report filesystem disk space usage" },
    { "diff", pb_diff, "diff [-u|-U N] [-q] [-w|-b] FILE1 FILE2", "Compare two files line by line (normal/unified output)" },
    { "dirname", pb_dirname, "dirname [-z] NAME...", "Strip the last path component from names" },
    { "du", pb_du, "du [-ashbck] [-d N] [FILE...]", "Estimate file space usage" },
    { "echo", pb_echo, "echo [-neE] [ARG...]", "Write arguments followed by a newline" },
    { "env", pb_env, "env [-i] [-u NAME] [NAME=VALUE...] [COMMAND [ARG...]]", "Print or run a command with a modified environment" },
    { "expr", pb_expr, "expr EXPRESSION", "Evaluate integer/string arithmetic, comparisons and length/index/substr (no regex : operator)" },
    { "false", pb_false, "[IGNORED...]", "Return a non-zero exit status" },
    { "find", pb_find, "find [PATH...] [EXPRESSION]", "Search for files (name/path/type/size/mtime/newer, boolean expressions, print/print0, -printf FORMAT, -delete, -exec ... ;)" },
    { "grep", pb_grep, "grep [OPTION...] PATTERNS [FILE...]", "Print lines matching fixed-string or regex patterns (recursive, with context lines)" },
    { "gunzip", pb_gzip, "gunzip [-cfktqv] [FILE...]", "Decompress gzip files (alias for gzip -d)" },
    { "gzip", pb_gzip, "gzip [-cdfkftqv123456789] [FILE...]", "Compress or decompress files in gzip format" },
    { "head", pb_head, "head [-n N] [-c N] [-qv] [FILE...]", "Output the first lines or bytes of files" },
    { "hexdump", pb_hexdump, "hexdump [-Ccxbnv] [-s OFFSET] [-n LENGTH] [FILE]", "Display bytes as hex/octal/ASCII" },
    { "id", pb_id, "id [-aunGr] [USER]", "Print user and group IDs" },
    { "join", pb_join, "join [-t CHAR] [-1 F] [-2 F] [-j F] [-a N] [-v N] [-i] FILE1 FILE2", "Join lines of two sorted files on a key" },
    { "ln", pb_ln, "ln [-sfnv] [-T] TARGET... [LINKNAME|DIR]", "Create hard or symbolic links" },
    { "ls", pb_ls, "ls [-1aAdFhlprRSt] [FILE...]", "List directory contents, one name per line" },
    { "md5sum", pb_md5sum, "md5sum [-bc] [--status] [--quiet] [FILE...]", "Compute or check MD5 checksums" },
    { "mkdir", pb_mkdir, "mkdir [-pv] [-m MODE] DIR...", "Create directories" },
    { "mktemp", pb_mktemp, "mktemp [-d] [-q] [-p DIR] [-t] [TEMPLATE]", "Create a temporary file or directory" },
    { "mv", pb_mv, "mv [-fvn] SOURCE... DEST", "Move or rename files and directories" },
    { "neobalrog", pb_neobalrog, "neobalrog [--color|--no-color] [--no-logo] [--json]", "Display Pretty Suite system information with original artwork" },
    { "od", pb_od, "od [-A RADIX] [-t TYPE] [-j SKIP] [-N LEN] [-v] [FILE...]", "Dump files in octal/hex/decimal by default" },
    { "paste", pb_paste, "paste [-d DELIMS] [-s] [FILE...]", "Merge lines of files side by side or serially" },
    { "printenv", pb_printenv, "[NAME...]", "Print environment variables" },
    { "printf", pb_printf, "printf FORMAT [ARG...]", "Format and print arguments" },
    { "pwd", pb_pwd, "pwd [-LP]", "Print the current working directory" },
    { "readlink", pb_readlink, "readlink [-fnqv] FILE...", "Print the target of a symbolic link or canonical path" },
    { "realpath", pb_realpath, "realpath [-emq] FILE...", "Print resolved absolute paths" },
    { "rm", pb_rm, "rm [-frRdv] FILE...", "Remove files and (with -r) directories" },
    { "sed", pb_sed, "sed [-nEri s] [-e SCRIPT] [-f FILE] [SCRIPT] [FILE...]", "Stream editor: s/// (g i p N occurrence), y///, a/i/c/r/w, p, d, q, =, { } blocks with regex addresses/ranges" },
    { "seq", pb_seq, "seq [-w] [-s SEP] [-f FORMAT] [FIRST [INC]] LAST", "Print a sequence of numbers" },
    { "sha1sum", pb_sha1sum, "sha1sum [-bc] [--status] [--quiet] [FILE...]", "Compute or check SHA-1 checksums" },
    { "sha256sum", pb_sha256sum, "sha256sum [-bc] [--status] [--quiet] [FILE...]", "Compute or check SHA-256 checksums" },
    { "sha512sum", pb_sha512sum, "sha512sum [-bc] [--status] [--quiet] [FILE...]", "Compute or check SHA-512 checksums" },
    { "sleep", pb_sleep, "sleep NUMBER[smhd]...", "Pause for the specified duration(s)" },
    { "sort", pb_sort, "sort [-nrhufbd] [-k KEY] [-t SEP] [-u] [-s] [-o FILE] [-c] [FILE...]", "Sort lines of text files" },
    { "stat", pb_stat, "stat [-L] [-c FORMAT] [--printf=FORMAT] FILE...", "Display file status (mode, size, times, owner; custom formats)" },
    { "tail", pb_tail, "tail [-n N] [-c N] [-qv] [FILE...]", "Output the last lines or bytes of files" },
    { "tar", pb_tar, "tar -c|-x|-t [-z] [-v] -f ARCHIVE [-C DIR] [FILE...]", "Create, list or extract TAR and TAR.GZ archives" },
    { "tee", pb_tee, "tee [-a] [FILE...]", "Copy stdin to stdout and files" },
    { "test", pb_test, "test EXPRESSION", "Evaluate a conditional expression" },
    { "touch", pb_touch, "touch [-acm] [-r FILE] FILE...", "Create files or update their times" },
    { "tr", pb_tr, "tr [-cds] SET1 [SET2]", "Translate, squeeze or delete characters" },
    { "true", pb_true, "[IGNORED...]", "Return a zero exit status" },
    { "uname", pb_uname, "uname [-asnrvmo]", "Print system information" },
    { "uniq", pb_uniq, "uniq [-cdui] [-f N] [-s N] [-w N] [INPUT [OUTPUT]]", "Filter adjacent matching lines" },
    { "unzip", pb_unzip, "unzip [-lqo] [-d DIR] ARCHIVE.zip [MEMBER...]", "List or extract ZIP archives" },
    { "wc", pb_wc, "wc [-lwcmL] [FILE...]", "Count lines, words, characters/bytes and longest line" },
    { "whoami", pb_whoami, "", "Print the effective user name" },
    { "xargs", pb_xargs, "xargs [-0] [-a FILE] [-E EOF] [-s MAX] [-x] [-n N] [-L N] [-d DELIM] [-P N] [-I REPL] [-r] [-t] [COMMAND [ARG...]]", "Build and execute command lines from standard input" },
    { "xxd", pb_xxd, "xxd [-pl] [-u] [-c COLS] [-l LEN] [-s OFFSET] [-r] [FILE]", "Make a hex dump or reverse a hex dump" },
    { "yes", pb_yes, "[STRING]", "Repeatedly output a line with STRING (default y)" },
    { "zcat", pb_gzip, "zcat [FILE...]", "Decompress gzip data to standard output" },
    { "zip", pb_zip, "zip [-rq] ARCHIVE.zip FILE...", "Create a ZIP archive (store/deflate)" },
};

static const int napplets = (int)(sizeof(table) / sizeof(table[0]));

static const PbApplet *find_applet(const char *name)
{
    if (!name) return NULL;
    for (int i = 0; i < napplets; i++)
        if (!strcmp(table[i].name, name)) return &table[i];
    return NULL;
}

static void print_global_help(void)
{
    printf("prettybox 1.0 - pure-C multi-call command-line utility toolbox\n"
           "\n"
           "Usage:\n"
           "  prettybox APPLET [ARG...]\n"
           "  prettybox --mode APPLET [ARG...]\n"
           "  APPLET [ARG...]            (when invoked through a prettybox alias/name)\n"
           "  prettybox --list           list applet names\n"
           "  prettybox APPLET --help    show help for one applet\n"
           "\n"
           "Applets:\n");
    for (int i = 0; i < napplets; i++)
        printf("  %-10s %s\n", table[i].name, table[i].summary);
    printf("\nprettybox is not a shell; it is a single multi-call binary. "
           "Aliases may be named like \"wc\" or \"prettywc\".\n");
}

static void print_applet_help(const PbApplet *ap)
{
    if (ap->usage[0])
        printf("Usage: prettybox %s\n", ap->usage);
    else
        printf("Usage: prettybox %s\n", ap->name);
    printf("\n%s\n", ap->summary);
    if (!strcmp(ap->name, "["))
        printf("Invoked as \"[\" the final argument must be \"]\".\n");
}

static void print_list(void)
{
    for (int i = 0; i < napplets; i++) printf("%s\n", table[i].name);
}

static void strip_base(char *s)
{
    size_t n = strlen(s);
    if (n >= 4 && (s[n - 4] == '.') &&
        tolower((unsigned char)s[n - 3]) == 'e' &&
        tolower((unsigned char)s[n - 2]) == 'x' &&
        tolower((unsigned char)s[n - 1]) == 'e') {
        s[n - 4] = '\0';
        n -= 4;
        (void)n;
    }
}

int main(int argc, char **argv)
{
    const char *argv0 = (argc > 0 && argv[0]) ? argv[0] : "prettybox";
    char *base = pb_base_name(argv0);
    strip_base(base);

    const PbApplet *ap = NULL;
    int shift = 0;
    int global_mode = 0;

    if (!strcmp(base, "prettybox")) {
        global_mode = 1;
        if (argc < 2) {
            print_global_help();
            free(base);
            return 1;
        }
        const char *a = argv[1];
        if (!strcmp(a, "--list") || !strcmp(a, "-l")) {
            print_list();
            free(base);
            return 0;
        }
        if (!strcmp(a, "--help") || !strcmp(a, "-h") || !strcmp(a, "help")) {
            if (argc >= 3) {
                const PbApplet *hp = find_applet(argv[2]);
                if (!hp) {
                    fprintf(stderr, "prettybox: applet not found: %s\n", argv[2]);
                    free(base);
                    return 127;
                }
                print_applet_help(hp);
            } else {
                print_global_help();
            }
            free(base);
            return 0;
        }
        if (!strcmp(a, "--version") || !strcmp(a, "-V") || !strcmp(a, "version")) {
            printf("prettybox 1.0\n");
            free(base);
            return 0;
        }
        if (!strcmp(a, "--mode") || !strcmp(a, "-m")) {
            if (argc < 3) {
                fprintf(stderr, "prettybox: --mode requires an applet name\n");
                free(base);
                return 2;
            }
            ap = find_applet(argv[2]);
            if (!ap) {
                fprintf(stderr, "prettybox: applet not found: %s\n", argv[2]);
                free(base);
                return 127;
            }
            shift = 2;
        } else if (!strncmp(a, "--mode=", 7)) {
            ap = find_applet(a + 7);
            if (!ap) {
                fprintf(stderr, "prettybox: applet not found: %s\n", a + 7);
                free(base);
                return 127;
            }
            shift = 1;
        } else if (a[0] == '-' && a[1] == '-') {
            fprintf(stderr, "prettybox: unrecognized option '%s' (try --help or --list)\n", a);
            free(base);
            return 2;
        } else {
            ap = find_applet(a);
            if (!ap) {
                fprintf(stderr, "prettybox: applet not found: %s\n", a);
                free(base);
                return 127;
            }
            shift = 1;
        }
    } else {
        ap = find_applet(base);
        if (!ap && !strncmp(base, "pretty", 6) && base[6]) ap = find_applet(base + 6);
        if (!ap) {
            fprintf(stderr, "prettybox: applet not found: %s\n", base);
            free(base);
            return 127;
        }
        shift = 0;
    }

    int fargc = argc - shift;
    char **fargv = argv + shift;
    pb_name = ap->name;
    (void)global_mode;

    /* Per-mode help is recognized as the first operand for every applet. */
    if (fargc >= 2 && !strcmp(fargv[1], "--help")) {
        print_applet_help(ap);
        fflush(stdout);
        free(base);
        return 0;
    }
    if (fargc >= 2 && !strcmp(fargv[1], "--version")) {
        printf("%s (prettybox) 1.0\n", ap->name);
        free(base);
        return 0;
    }

    int rc = ap->fn(fargc, fargv, ap->name);
    if (fflush(stdout) != 0 && rc == 0) {
        pb_err("write error: %s", strerror(errno ? errno : EIO));
        rc = 1;
    }
    free(base);
    return rc;
}
