/* SPDX-License-Identifier: Apache-2.0 */
/* Shared prettycore recents/settings persistence harness. */
#include "pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0;
static int g_fails = 0;

#define CK(cond) do { \
    g_checks++; \
    if (!(cond)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); g_fails++; } \
} while (0)

int main(void)
{
    char err[256] = "";
    PcRecentList r;
    pc_recent_init(&r);
    CK(r.count == 0);
    CK(pc_recent_load(&r, "demo", err, sizeof(err)) == 0);
    CK(r.count == 0);
    CK(pc_recent_add(&r, "demo", "alpha.txt", err, sizeof(err)) == 0);
    CK(r.count == 1 && !strcmp(r.paths[0], "alpha.txt"));
    CK(pc_recent_add(&r, "demo", "beta.txt", err, sizeof(err)) == 0);
    CK(r.count == 2 && !strcmp(r.paths[0], "beta.txt") && !strcmp(r.paths[1], "alpha.txt"));
    CK(pc_recent_add(&r, "demo", "gamma.txt", err, sizeof(err)) == 0);
    CK(r.count == 3 && !strcmp(r.paths[0], "gamma.txt") && !strcmp(r.paths[2], "alpha.txt"));
    CK(pc_recent_add(&r, "demo", "beta.txt", err, sizeof(err)) == 0);
    CK(r.count == 3 && !strcmp(r.paths[0], "beta.txt") && !strcmp(r.paths[1], "gamma.txt") &&
       !strcmp(r.paths[2], "alpha.txt"));
    PcRecentList r2;
    pc_recent_init(&r2);
    CK(pc_recent_load(&r2, "demo", err, sizeof(err)) == 0);
    CK(r2.count == 3 && !strcmp(r2.paths[0], "beta.txt") && !strcmp(r2.paths[1], "gamma.txt") &&
       !strcmp(r2.paths[2], "alpha.txt"));
    const char *weird = "weird\nname%2F.txt\r";
    CK(pc_recent_add(&r2, "demo", weird, err, sizeof(err)) == 0);
    CK(r2.count == 4 && !strcmp(r2.paths[0], weird));
    PcRecentList r3;
    pc_recent_init(&r3);
    CK(pc_recent_load(&r3, "demo", err, sizeof(err)) == 0);
    CK(r3.count == 4 && !strcmp(r3.paths[0], weird));
    CK(pc_recent_remove(&r3, "demo", weird, err, sizeof(err)) == 0);
    CK(r3.count == 3 && !strcmp(r3.paths[0], "beta.txt"));
    CK(pc_recent_remove(&r3, "demo", "not-present", err, sizeof(err)) == 0);
    CK(r3.count == 3);

    /* Capacity caps at 32 newest unique entries. */
    pc_recent_init(&r);
    for (int i = 0; i < 40; i++) {
        char name[32];
        snprintf(name, sizeof(name), "item-%02d.tmp", i);
        CK(pc_recent_add(&r, "demo", name, err, sizeof(err)) == 0);
    }
    CK(r.count == PC_RECENT_MAX);
    CK(!strcmp(r.paths[0], "item-39.tmp") && !strcmp(r.paths[31], "item-08.tmp"));
    pc_recent_free(&r3);
    CK(r3.count == 0 && r3.paths[0] == NULL);
    pc_recent_init(&r3);
    CK(pc_recent_load(&r3, "demo", err, sizeof(err)) == 0);
    CK(r3.count == 32 && !strcmp(r3.paths[0], "item-39.tmp") &&
       !strcmp(r3.paths[31], "item-08.tmp"));
    CK(pc_recent_clear(&r3, "demo", err, sizeof(err)) == 0);
    CK(r3.count == 0);
    pc_recent_free(&r3);
    CK(pc_recent_load(&r3, "demo", err, sizeof(err)) == 0 && r3.count == 0);

    CK(pc_recent_load(&r, "../evil", err, sizeof(err)) == -1);
    CK(pc_recent_add(&r, "bad/app", "x", err, sizeof(err)) == -1);
    CK(pc_recent_add(&r, "demo", "", err, sizeof(err)) == -1);
    CK(pc_recent_add(&r, "demo", NULL, err, sizeof(err)) == -1);
    CK(pc_recent_save(NULL, "demo", err, sizeof(err)) == -1);
    CK(pc_recent_load(NULL, "demo", err, sizeof(err)) == -1);
    char badpath[4096], ddir[2048];
    pc_path_join(ddir, sizeof(ddir), pc_data_dir(), "demo");
    pc_path_join(badpath, sizeof(badpath), ddir, "recent.txt");
    CK(pc_write_file(badpath, "%ZZ\n", strlen("%ZZ\n"), err, sizeof(err)) == 0);
    pc_recent_free(&r3);
    err[0] = '\0';
    CK(pc_recent_load(&r3, "demo", err, sizeof(err)) == -1);
    CK(r3.count == 0 && strstr(err, "malformed") != NULL);
    CK(pc_write_file(badpath, "good%00bad\n", strlen("good%00bad\n"), err, sizeof(err)) == 0);
    CK(pc_recent_load(&r3, "demo", err, sizeof(err)) == -1);
    pc_recent_free(&r);
    pc_recent_free(&r2);
    pc_recent_free(&r3);

    PcSettings s;
    pc_settings_init(&s);
    CK(s.count == 0 && pc_settings_get(&s, "theme") == NULL);
    CK(pc_settings_load(&s, "demo", err, sizeof(err)) == 0);
    CK(s.count == 0);
    CK(pc_settings_set(&s, "theme", "dark") == 0);
    CK(pc_settings_set(&s, "font_size", "14") == 0);
    CK(pc_settings_set(&s, "empty_value", "") == 0);
    const char *special = "line1\nline2\r100%=ok";
    CK(pc_settings_set(&s, "special", special) == 0);
    CK(s.count == 4 && !strcmp(pc_settings_get(&s, "theme"), "dark"));
    CK(pc_settings_set(&s, "bad key", "x") == -1);
    CK(pc_settings_set(&s, "ok", NULL) == -1);
    CK(pc_settings_save(&s, "demo", err, sizeof(err)) == 0);
    PcSettings s2;
    pc_settings_init(&s2);
    CK(pc_settings_load(&s2, "demo", err, sizeof(err)) == 0);
    CK(s2.count == 4);
    CK(!strcmp(pc_settings_get(&s2, "theme"), "dark"));
    CK(!strcmp(pc_settings_get(&s2, "font_size"), "14"));
    CK(!strcmp(pc_settings_get(&s2, "empty_value"), ""));
    CK(!strcmp(pc_settings_get(&s2, "special"), special));
    CK(pc_settings_get(&s2, "absent") == NULL);
    CK(pc_settings_set(&s2, "theme", "light") == 0 && s2.count == 4);
    CK(pc_settings_save(&s2, "demo", err, sizeof(err)) == 0);
    PcSettings s3;
    pc_settings_init(&s3);
    CK(pc_settings_load(&s3, "demo", err, sizeof(err)) == 0);
    CK(s3.count == 4 && !strcmp(pc_settings_get(&s3, "theme"), "light") &&
       !strcmp(pc_settings_get(&s3, "special"), special));
    CK(pc_settings_set(&s2, "theme", "dark") == 0);
    CK(s3.count == 4 && !strcmp(pc_settings_get(&s3, "theme"), "light")); /* independent snapshots */
    CK(pc_settings_save(NULL, "demo", err, sizeof(err)) == -1);
    CK(pc_settings_load(NULL, "demo", err, sizeof(err)) == -1);
    CK(pc_settings_save(&s, "../evil", err, sizeof(err)) == -1);
    char cfgpath[4096], cdir[2048];
    pc_path_join(cdir, sizeof(cdir), pc_config_dir(), "demo");
    pc_path_join(cfgpath, sizeof(cfgpath), cdir, "settings.conf");
    CK(pc_write_file(cfgpath, "no_equals_sign\n", strlen("no_equals_sign\n"), err, sizeof(err)) == 0);
    pc_settings_free(&s3);
    CK(pc_settings_load(&s3, "demo", err, sizeof(err)) == -1);
    CK(s3.count == 0 && strstr(err, "missing '='") != NULL);
    CK(pc_write_file(cfgpath, "bad=percent%Q1\n", strlen("bad=percent%Q1\n"), err, sizeof(err)) == 0);
    CK(pc_settings_load(&s3, "demo", err, sizeof(err)) == -1);
    CK(pc_write_file(cfgpath, "bad key=value\n", strlen("bad key=value\n"), err, sizeof(err)) == 0);
    CK(pc_settings_load(&s3, "demo", err, sizeof(err)) == -1);
    pc_settings_free(&s);
    pc_settings_free(&s2);
    pc_settings_free(&s3);
    if (g_fails) { fprintf(stderr, "pc-prefs-engine: %d failures / %d checks\n", g_fails, g_checks); return 1; }
    printf("OK pc-prefs-engine: %d checks\n", g_checks);
    return 0;
}
