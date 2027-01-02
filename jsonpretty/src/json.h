/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* json.h - jsonpretty engine: JSON parser, formatter, tree model, path
 * resolution, structural equality and diff. */
#ifndef JSON_JSON_H
#define JSON_JSON_H

#include "pc.h"

#include <stddef.h>

#define JSON_MAX_FILE (16u * 1024u * 1024u)
#define JSON_MAX_DEPTH 512
#define JSON_MAX_NODES 500000
#define JSON_DIFF_CAP 5000

enum { JSON_NULL = 0, JSON_BOOL, JSON_NUMBER, JSON_STRING, JSON_ARRAY, JSON_OBJECT };

typedef struct JNode {
    int type;
    int bval;
    double num;
    char *raw;          /* number lexeme (NUMBER) */
    char *str;          /* decoded UTF-8 bytes (STRING; may contain NUL) */
    size_t len;
    char *key;          /* member key when this node is an object child */
    size_t keylen;
    struct JNode *parent;
    struct JNode **kids;
    int nkids, kcap;
    int kid_index;
    unsigned char expanded;
} JNode;

typedef struct {
    JNode *root;
    int node_count;
    int max_depth;
} JsonDoc;

typedef struct {
    char *path;
    int status;         /* JSON_DIFF_REMOVED / ADDED / CHANGED */
    char *old_json;     /* compact JSON for old value (may be NULL) */
    char *new_json;     /* compact JSON for new value (may be NULL) */
} JsonDiff;

typedef struct {
    JsonDiff *v;
    int n, cap;
    int truncated;
} JsonDiffList;

enum { JSON_DIFF_REMOVED = 0, JSON_DIFF_ADDED = 1, JSON_DIFF_CHANGED = 2 };

void json_doc_init(JsonDoc *doc);
void json_doc_free(JsonDoc *doc);
int json_parse(const char *text, size_t len, JsonDoc *doc, char *err, size_t errcap);
void json_node_free(JNode *n);
const char *json_type_name(int type);

/* indent: 0 = compact, positive = spaces per level, -1 = tab. */
void json_format(const JNode *node, PcBuf *out, int indent);
/* Recursively sort object members by key (UTF-8 byte order); arrays keep
 * their element order. Duplicate keys are stable. descending<0 reverses. */
void json_sort_keys(JNode *node, int descending);
/* Strict UTF-8 well-formedness (no overlongs, surrogates or >U+10FFFF). */
int json_utf8_valid(const char *s, size_t len);
/* Validate every decoded string value and object key in a document. */
int json_validate_utf8(const JNode *node);
void json_write_quoted(PcBuf *out, const char *s, size_t len);
void json_write_key_path(PcBuf *out, const char *key, size_t keylen);
void json_path_of(const JNode *node, PcBuf *out);
JNode *json_resolve_path(JNode *root, const char *path, char *err, size_t errcap);

int json_node_equal(const JNode *a, const JNode *b);
void json_diff_build(const JNode *a, const JNode *b, int max_diffs, JsonDiffList *out);
void json_diff_free(JsonDiffList *list);

#endif /* JSON_JSON_H */
