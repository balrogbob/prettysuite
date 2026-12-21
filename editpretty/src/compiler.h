/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* compiler.h - locate AndoC and compile the open C file with it. */
#ifndef EDITPRETTY_COMPILER_H
#define EDITPRETTY_COMPILER_H

#include <stddef.h>

typedef struct {
    int ok;                 /* 1 when compile + link succeeded */
    int attempted;          /* 1 when AndoC was actually invoked */
    int exit_code;
    int error_count;
    int warning_count;
    char source[1024];
    char output[1024];      /* resulting executable path (foo, or foo.exe on Windows) */
    char command[1024];     /* short summary of what was run */
    char *log;              /* owned; free with compiler_free_result() */
    size_t log_len;
    int error_lines[64];    /* source line numbers parsed from errors */
    int n_error_lines;
    double seconds;
} BuildResult;

/* Discover AndoC and the (optional) Linux sysroot. Safe to call repeatedly. */
void compiler_init(void);
int compiler_available(void);
int compiler_uses_windows_paths(void);
const char *compiler_andoc_path(void);
const char *compiler_sysroot(void);

void compiler_free_result(BuildResult *res);

/* Compile + link a single .c file into an executable next to it (foo.c -> foo
 * on Linux, foo.exe on the native Windows target). Always fills res (log may be
 * NULL on allocation failure). Returns 0 when the build succeeded, -1 otherwise. */
int compiler_compile_c(const char *source_linux_path, BuildResult *res);

#endif /* EDITPRETTY_COMPILER_H */
