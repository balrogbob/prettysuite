/* SPDX-License-Identifier: Apache-2.0 */
/* Unit test for checksumpretty's incremental-verify cache helper. */
#define _POSIX_C_SOURCE 200809L
#include "chk.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int checks = 0, failed = 0;
#define CHECK(cond, what) do { \
    checks++; \
    if (!(cond)) { failed++; fprintf(stderr, "FAIL: %s (line %d)\n", what, __LINE__); } \
} while (0)

static int write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int ok = fputs(text, f) >= 0 && fclose(f) == 0;
    return ok ? 0 : -1;
}

static void age_file(const char *path, time_t secs)
{
    struct timespec ts[2];
    ts[0].tv_sec = secs;
    ts[0].tv_nsec = 0;
    ts[1] = ts[0];
    (void)utimensat(AT_FDCWD, path, ts, 0);
}

int main(void)
{
    char dir[] = "/tmp/pretty-chk-reuse-XXXXXX";
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    if (chdir(dir) != 0) { perror("chdir"); return 2; }
    CHECK(write_file("a.txt", "AAAA") == 0, "write a");
    CHECK(write_file("b.txt", "BBBB") == 0, "write b");
    ChkList l;
    chk_list_init(&l);
    char err[200] = "";
    CHECK(chk_list_add_file(&l, "a.txt", err, sizeof(err)) == 0, "add a");
    CHECK(chk_list_add_file(&l, "b.txt", err, sizeof(err)) == 0, "add b");
    CHECK(l.n == 2, "two entries");
    for (int i = 0; i < l.n; i++) {
        ChkEntry *e = &l.v[i];
        CHECK(chk_hash_entry(e, CHK_SHA256, err, sizeof(err)) == 0, "initial hash");
        snprintf(e->expected, sizeof(e->expected), "%s", e->actual);
        e->expected_algo = e->actual_algo;
        chk_entry_refresh(e);
        CHECK(e->status == CHK_MATCH, "initial match");
    }
    char old_a[129];
    snprintf(old_a, sizeof(old_a), "%s", l.v[0].actual);
    for (int i = 0; i < l.n; i++) {
        ChkEntry *e = &l.v[i];
        e->reused = 0;
        CHECK(chk_entry_reuse_if_unchanged(e, CHK_SHA256) == 1, "unchanged reused");
        CHECK(e->reused == 1 && e->status == CHK_MATCH, "reused match");
        CHECK(strlen(e->actual) == 64 && e->actual_algo == CHK_SHA256, "digest preserved");
    }
    /* Different requested algorithm cannot reuse a SHA-256 digest. */
    l.v[0].reused = 0;
    CHECK(chk_entry_reuse_if_unchanged(&l.v[0], CHK_SHA512) == 0, "wrong algo not reused");
    CHECK(l.v[0].reused == 0, "wrong algo leaves flag clear");
    /* Same-size content change with an explicit new mtime must invalidate. */
    CHECK(write_file("a.txt", "CCCC") == 0, "modify a same size");
    struct stat st;
    CHECK(stat("a.txt", &st) == 0, "stat changed a");
    age_file("a.txt", st.st_mtime + 10);
    l.v[0].reused = 0;
    CHECK(chk_entry_reuse_if_unchanged(&l.v[0], CHK_SHA256) == 0, "changed mtime not reused");
    CHECK(chk_hash_entry(&l.v[0], CHK_SHA256, err, sizeof(err)) == 0, "rehash changed a");
    CHECK(strcmp(l.v[0].actual, old_a) != 0, "changed digest differs");
    CHECK(l.v[0].status == CHK_MISMATCH, "changed file reports mismatch vs old expected");
    /* Its new cached mismatch result can itself be reused while unchanged. */
    l.v[0].reused = 0;
    CHECK(chk_entry_reuse_if_unchanged(&l.v[0], CHK_SHA256) == 1, "changed result cached");
    CHECK(l.v[0].status == CHK_MISMATCH && l.v[0].reused == 1, "reused mismatch status");
    /* b is still unchanged and reusable independently. */
    l.v[1].reused = 0;
    CHECK(chk_entry_reuse_if_unchanged(&l.v[1], CHK_SHA256) == 1, "other unchanged reused");
    CHECK(l.v[1].status == CHK_MATCH, "other still match");
    /* A deleted file cannot be reused and the normal hash path marks missing. */
    CHECK(unlink("b.txt") == 0, "delete b");
    l.v[1].reused = 0;
    CHECK(chk_entry_reuse_if_unchanged(&l.v[1], CHK_SHA256) == 0, "deleted not reused");
    CHECK(chk_hash_entry(&l.v[1], CHK_SHA256, err, sizeof(err)) != 0, "hash deleted fails");
    CHECK(l.v[1].status == CHK_MISSING, "deleted marked missing");
    /* Size-only change is also invalidated even when mtime stayed equal. */
    CHECK(write_file("b.txt", "BBBbb") == 0, "recreate b larger");
    struct stat sb;
    CHECK(stat("b.txt", &sb) == 0, "stat b");
    struct stat sa;
    CHECK(stat("a.txt", &sa) == 0, "stat a");
    age_file("b.txt", sa.st_mtime);
    CHECK(chk_hash_entry(&l.v[1], CHK_SHA256, err, sizeof(err)) == 0, "hash new b");
    l.v[1].reused = 0;
    CHECK(chk_entry_reuse_if_unchanged(&l.v[1], CHK_SHA256) == 1, "new b first caches");
    CHECK(write_file("b.txt", "BBBbbb") == 0, "same mtime larger b");
    age_file("b.txt", sa.st_mtime);
    l.v[1].reused = 0;
    CHECK(chk_entry_reuse_if_unchanged(&l.v[1], CHK_SHA256) == 0, "size change invalidates");
    chk_list_free(&l);
    chdir("/");
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0) { fprintf(stderr, "cleanup failed\n"); return 2; }
    if (failed) { fprintf(stderr, "FAILED checksum-reuse-engine: %d/%d failed\n", failed, checks); return 1; }
    printf("OK checksum-reuse-engine: %d checks\n", checks);
    return 0;
}
