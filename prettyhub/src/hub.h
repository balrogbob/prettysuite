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

/* Persistent GUI settings/recents (XDG-style config file). theme is "light"
 * or "dark"; select_id is a catalog id or empty; recents are newest-first
 * absolute slash-separated paths (max 8). */
#define HUB_SETTINGS_RECENT_MAX 8
#define HUB_SETTINGS_PATH_MAX 1024
typedef struct {
    char theme[8];
    char select_id[40];
    char recents[HUB_SETTINGS_RECENT_MAX][HUB_SETTINGS_PATH_MAX];
    int nrecents;
} HubSettings;

void hub_settings_init(HubSettings *s);
/* Resolve default config path: PRETTYHUB_CONFIG_DIR/settings.conf, else
 * XDG_CONFIG_HOME/prettyhub/settings.conf, else HOME/.config/prettyhub/settings.conf
 * (or USERPROFILE on Windows). Returns 0 and a slash-separated path, -1 if no home. */
int hub_config_default_path(char *out, size_t cap);
/* Load settings from path. Returns 1 when a file was read, 0 when absent/unreadable,
 * -1 on allocation/other error. Unknown/malformed lines are ignored; invalid
 * theme/app ids are discarded; recents dedup and cap at 8. */
int hub_settings_load(const char *path, HubSettings *s);
/* Write settings atomically (creating the parent directory). Returns 0/-1. */
int hub_settings_save(const char *path, const HubSettings *s, char *err, size_t errcap);

#endif /* HUB_H */
