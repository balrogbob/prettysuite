/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* archive.h - ZIP, TAR, gzip and TAR.GZ reader/writer for shrinkpretty. */
#ifndef SHRINKPRETTY_ARCHIVE_H
#define SHRINKPRETTY_ARCHIVE_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Limits keep the whole-archive-in-memory design predictable. */
#define ARCHIVE_MAX_FILE (512u * 1024u * 1024u)
#define ARCHIVE_MAX_ENTRY (512u * 1024u * 1024u)
#define ARCHIVE_MAX_TOTAL (512u * 1024u * 1024u)
#define ARCHIVE_PREVIEW_LIMIT (256u * 1024u)

typedef enum {
    ARCHIVE_NONE = 0,
    ARCHIVE_ZIP,
    ARCHIVE_TAR,
    ARCHIVE_TGZ,
    ARCHIVE_GZIP
} ArchiveKind;

typedef enum {
    ARC_FILE = 0,
    ARC_DIR,
    ARC_SYMLINK,
    ARC_LINK,
    ARC_OTHER
} ArchiveEntryType;

typedef struct {
    char *name;             /* clean path without a trailing slash (UTF-8) */
    ArchiveEntryType type;
    uint64_t size;          /* uncompressed size */
    uint64_t packed;        /* compressed size (ZIP) or gzip file size */
    int has_packed;
    uint32_t crc;
    int has_crc;
    uint16_t method;        /* ZIP method; 0 for TAR/GZIP */
    char method_label[24];  /* "Store", "Deflate", "Tar", "Tar+Gzip", ... */
    uint64_t mtime;         /* Unix seconds, 0 when unknown */
    uint32_t mode;          /* permission bits when known */
    int encrypted;
    int unsupported;        /* method not implemented */
    int unsafe;             /* path was absolute or contained ".." */
    uint64_t offset;        /* data offset within source buffer */
    uint64_t comp_size;     /* bytes needed from source buffer */
    int source;             /* 0 = raw archive, 1 = decoded gzip payload */
    int zip64;
} ArchiveEntry;

typedef struct {
    ArchiveKind kind;
    char path[1024];
    char name[256];
    uint8_t *raw;
    size_t raw_len;
    uint8_t *decoded;
    size_t decoded_len;
    ArchiveEntry *entries;
    size_t nentries;
    uint64_t total_size;
    uint64_t total_packed;
    size_t nfiles, ndirs, nlinks, nunsupported;
    char error[512];
} Archive;

typedef struct {
    int files, dirs, skipped, errors;
    uint64_t bytes;
    char *log;
    size_t log_len, log_cap;
    double seconds;
} ArchiveResult;

void archive_result_init(ArchiveResult *res);
void archive_result_reset(ArchiveResult *res);
void archive_result_free(ArchiveResult *res);

/* Open and index an archive. Returns 0 on success; on failure fills arc->error
 * (and leaves the archive safe to pass to archive_close). */
int archive_open(const char *path, Archive *arc);
void archive_close(Archive *arc);

/* Read one regular file entry (store/deflate for ZIP, raw data otherwise) into
 * a malloc'd buffer with an extra terminating NUL. Verifies size and CRC when
 * the format provides them. */
int archive_read_entry(const Archive *arc, const ArchiveEntry *e,
                       uint8_t **data, size_t *len, char *err, size_t errcap);

/* Extract all entries (marks == NULL) or only entries with a non-zero mark
 * byte. Writes files below dest_dir, creating directories as needed, skips
 * unsafe paths and links, and fills res with counts and a human-readable log.
 * Returns 0 when no errors occurred, -1 otherwise. */
int archive_extract(const Archive *arc, const char *dest_dir, const unsigned char *marks,
                    ArchiveResult *res);

/* Create a ZIP, TAR or TAR.GZ archive from files and/or directories. The
 * format is chosen from the output extension (.zip, .tar, .tar.gz/.tgz).
 * Directories are included recursively; symbolic links and special files are
 * skipped and counted. Returns 0 on success. */
int archive_create(const char *out_path, const char *const *inputs, int ninputs,
                   ArchiveResult *res);

/* Reusable in-memory ZIP writer (Store or Deflate per entry). Writes a
 * standard ZIP archive containing exactly the given files (no directory
 * entries) into a malloc'd buffer; caller frees *out. Entry names are used
 * verbatim (forward slashes recommended; UTF-8 flag set). Returns 0 on
 * success or -1 with err filled. */
typedef struct {
    const char *name;
    const uint8_t *data;
    size_t len;
} ZipPackEntry;

int archive_zip_pack(const ZipPackEntry *entries, int nentries, uint8_t **out,
                     size_t *out_len, char *err, size_t errcap);

const char *archive_kind_name(ArchiveKind kind);
const char *archive_entry_type_name(ArchiveEntryType type);
void archive_fmt_size(uint64_t bytes, char *buf, size_t cap);
void archive_fmt_time(uint64_t t, char *buf, size_t cap);

#endif /* SHRINKPRETTY_ARCHIVE_H */
