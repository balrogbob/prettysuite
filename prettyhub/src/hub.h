/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* hub.h - prettyhub: desktop-app catalog, suite-root/binary discovery,
 * launch-command preview and detached posix_spawn launching. */
#ifndef HUB_H
#define HUB_H

#include <stddef.h>

typedef struct {
    const char *id;
    const char *name;
    const char *glyph;
    const char *category;
    const char *purpose;
    int accepts_file;           /* takes one positional file path */
} HubApp;

int hub_app_count(void);
const HubApp *hub_app_at(int i);
int hub_find_app(const char *name);
int hub_app_matches(const HubApp *app, const char *filter);

int hub_binary_path(const char *suite_root, const HubApp *app, char *out, size_t cap);
int hub_count_binaries(const char *suite_root);
void hub_default_suite_root(const char *explicit_root, const char *argv0, char *out, size_t cap,
                            int *found_count);
void hub_expected_command(const char *binary, const char *file, int accepts_file, char *out,
                          size_t cap);
int hub_launch(const char *binary, const char *file, int accepts_file, char *err, size_t errcap);

#endif /* HUB_H */
