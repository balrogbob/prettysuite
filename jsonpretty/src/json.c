/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* json.c - jsonpretty engine: strict JSON parser, formatter, path helpers,
 * structural equality and tree diff. */
#define _GNU_SOURCE
#include "json.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_err(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

void json_doc_init(JsonDoc *doc)
{
    if (!doc) return;
    memset(doc, 0, sizeof(*doc));
}

void json_doc_free(JsonDoc *doc)
{
    if (!doc) return;
    json_node_free(doc->root);
    memset(doc, 0, sizeof(*doc));
}

const char *json_type_name(int type)
{
    switch (type) {
    case JSON_NULL: return "null";
    case JSON_BOOL: return "boolean";
    case JSON_NUMBER: return "number";
    case JSON_STRING: return "string";
    case JSON_ARRAY: return "array";
    case JSON_OBJECT: return "object";
    default: return "unknown";
    }
}

void json_node_free(JNode *n)
{
    if (!n) return;
    for (int i = 0; i < n->nkids; i++) json_node_free(n->kids[i]);
    free(n->kids);
    free(n->raw);
    free(n->str);
    free(n->key);
    free(n);
}

static char *buf_take_or_empty(PcBuf *b, size_t *len)
{
    size_t n = 0;
    char *s = pc_buf_take(b, &n);
    if (!s) {
        s = (char *)malloc(1);
        if (s) s[0] = '\0';
        n = 0;
    }
    if (len) *len = n;
    return s;
}

/* ------------------------------------------------------------------ */
/* Parser                                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    const unsigned char *s;
    size_t len, pos;
    int line, col;
    int depth, max_depth;
    int nodes;
    int failed;
    char *err;
    size_t errcap;
} JP;

static void jerr(JP *p, const char *fmt, ...)
{
    if (p->failed) return;
    p->failed = 1;
    if (!p->err || p->errcap == 0) return;
    char msg[220];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    snprintf(p->err, p->errcap, "line %d, column %d: %s", p->line, p->col, msg);
}

static void jadv(JP *p)
{
    if (p->pos >= p->len) return;
    unsigned char c = p->s[p->pos++];
    if (c == '\n') { p->line++; p->col = 1; }
    else p->col++;
}

static void jskip_ws(JP *p)
{
    while (p->pos < p->len) {
        unsigned char c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') jadv(p);
        else break;
    }
}

static int hexval(unsigned char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int parse_hex4(JP *p, unsigned *out)
{
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        if (p->pos >= p->len) { jerr(p, "incomplete \\u escape"); return -1; }
        int h = hexval(p->s[p->pos]);
        if (h < 0) { jerr(p, "invalid \\u escape"); return -1; }
        v = (v << 4) | (unsigned)h;
        jadv(p);
    }
    *out = v;
    return 0;
}

static int parse_string(JP *p, char **out, size_t *out_len)
{
    *out = NULL;
    *out_len = 0;
    if (p->pos >= p->len || p->s[p->pos] != '"') { jerr(p, "expected string"); return -1; }
    jadv(p);
    PcBuf b;
    pc_buf_init(&b);
    for (;;) {
        if (p->pos >= p->len) { jerr(p, "unterminated string"); pc_buf_free(&b); return -1; }
        unsigned char c = p->s[p->pos];
        if (c == '"') { jadv(p); break; }
        if (c < 0x20) {
            jerr(p, "unescaped control character in string");
            pc_buf_free(&b);
            return -1;
        }
        if (c == '\\') {
            jadv(p);
            if (p->pos >= p->len) { jerr(p, "unterminated string escape"); pc_buf_free(&b); return -1; }
            unsigned char e = p->s[p->pos];
            jadv(p);
            char tmp = 0;
            switch (e) {
            case '"': tmp = '"'; break;
            case '\\': tmp = '\\'; break;
            case '/': tmp = '/'; break;
            case 'b': tmp = '\b'; break;
            case 'f': tmp = '\f'; break;
            case 'n': tmp = '\n'; break;
            case 'r': tmp = '\r'; break;
            case 't': tmp = '\t'; break;
            case 'u': {
                unsigned cp = 0;
                if (parse_hex4(p, &cp) != 0) { pc_buf_free(&b); return -1; }
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (p->pos + 1 < p->len && p->s[p->pos] == '\\' && p->s[p->pos + 1] == 'u') {
                        jadv(p); jadv(p);
                        unsigned lo = 0;
                        if (parse_hex4(p, &lo) != 0) { pc_buf_free(&b); return -1; }
                        if (lo < 0xDC00u || lo > 0xDFFFu) {
                            jerr(p, "invalid low surrogate");
                            pc_buf_free(&b);
                            return -1;
                        }
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                    } else {
                        jerr(p, "unpaired high surrogate");
                        pc_buf_free(&b);
                        return -1;
                    }
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    jerr(p, "unpaired low surrogate");
                    pc_buf_free(&b);
                    return -1;
                }
                char enc[4];
                int n = pc_utf8_encode(cp, enc);
                if (n <= 0) { jerr(p, "invalid unicode escape"); pc_buf_free(&b); return -1; }
                if (pc_buf_append(&b, enc, (size_t)n) != 0) {
                    jerr(p, "out of memory");
                    pc_buf_free(&b);
                    return -1;
                }
                continue;
            }
            default:
                jerr(p, "invalid escape sequence '\\%c'", isprint(e) ? e : '?');
                pc_buf_free(&b);
                return -1;
            }
            if (pc_buf_appendc(&b, tmp) != 0) {
                jerr(p, "out of memory");
                pc_buf_free(&b);
                return -1;
            }
        } else {
            if (pc_buf_appendc(&b, (char)c) != 0) {
                jerr(p, "out of memory");
                pc_buf_free(&b);
                return -1;
            }
            jadv(p);
        }
    }
    *out = buf_take_or_empty(&b, out_len);
    if (!*out) { jerr(p, "out of memory"); return -1; }
    return 0;
}

static JNode *jnew(int type)
{
    JNode *n = (JNode *)calloc(1, sizeof(JNode));
    if (n) n->type = type;
    return n;
}

static int jadd_kid(JNode *parent, JNode *kid)
{
    if (parent->nkids == parent->kcap) {
        int ncap = parent->kcap ? parent->kcap * 2 : 4;
        JNode **nk = (JNode **)realloc(parent->kids, sizeof(JNode *) * (size_t)ncap);
        if (!nk) return -1;
        parent->kids = nk;
        parent->kcap = ncap;
    }
    kid->parent = parent;
    kid->kid_index = parent->nkids;
    parent->kids[parent->nkids++] = kid;
    return 0;
}

static JNode *parse_value(JP *p);

static JNode *parse_object(JP *p)
{
    if (p->depth >= JSON_MAX_DEPTH) {
        jerr(p, "nesting too deep (limit %d)", JSON_MAX_DEPTH);
        return NULL;
    }
    p->depth++;
    if (p->depth > p->max_depth) p->max_depth = p->depth;
    if (p->nodes >= JSON_MAX_NODES) { jerr(p, "too many values (limit %d)", JSON_MAX_NODES); return NULL; }
    JNode *n = jnew(JSON_OBJECT);
    if (!n) { jerr(p, "out of memory"); return NULL; }
    p->nodes++;
    jadv(p); /* { */
    jskip_ws(p);
    if (p->pos < p->len && p->s[p->pos] == '}') { jadv(p); p->depth--; return n; }
    for (;;) {
        jskip_ws(p);
        if (p->pos >= p->len) { jerr(p, "unterminated object"); json_node_free(n); return NULL; }
        if (p->s[p->pos] != '"') {
            jerr(p, "expected string key in object");
            json_node_free(n);
            return NULL;
        }
        char *key = NULL;
        size_t keylen = 0;
        if (parse_string(p, &key, &keylen) != 0) { json_node_free(n); return NULL; }
        jskip_ws(p);
        if (p->pos >= p->len || p->s[p->pos] != ':') {
            jerr(p, "expected ':' after object key");
            free(key);
            json_node_free(n);
            return NULL;
        }
        jadv(p);
        JNode *val = parse_value(p);
        if (!val) { free(key); json_node_free(n); return NULL; }
        val->key = key;
        val->keylen = keylen;
        if (jadd_kid(n, val) != 0) {
            jerr(p, "out of memory");
            json_node_free(val);
            json_node_free(n);
            return NULL;
        }
        jskip_ws(p);
        if (p->pos >= p->len) { jerr(p, "unterminated object"); json_node_free(n); return NULL; }
        if (p->s[p->pos] == ',') {
            jadv(p);
            jskip_ws(p);
            if (p->pos < p->len && p->s[p->pos] == '}') {
                jerr(p, "trailing comma in object");
                json_node_free(n);
                return NULL;
            }
            continue;
        }
        if (p->s[p->pos] == '}') { jadv(p); break; }
        jerr(p, "expected ',' or '}' in object");
        json_node_free(n);
        return NULL;
    }
    p->depth--;
    return n;
}

static JNode *parse_array(JP *p)
{
    if (p->depth >= JSON_MAX_DEPTH) {
        jerr(p, "nesting too deep (limit %d)", JSON_MAX_DEPTH);
        return NULL;
    }
    p->depth++;
    if (p->depth > p->max_depth) p->max_depth = p->depth;
    if (p->nodes >= JSON_MAX_NODES) { jerr(p, "too many values (limit %d)", JSON_MAX_NODES); return NULL; }
    JNode *n = jnew(JSON_ARRAY);
    if (!n) { jerr(p, "out of memory"); return NULL; }
    p->nodes++;
    jadv(p); /* [ */
    jskip_ws(p);
    if (p->pos < p->len && p->s[p->pos] == ']') { jadv(p); p->depth--; return n; }
    for (;;) {
        JNode *val = parse_value(p);
        if (!val) { json_node_free(n); return NULL; }
        if (jadd_kid(n, val) != 0) {
            jerr(p, "out of memory");
            json_node_free(val);
            json_node_free(n);
            return NULL;
        }
        jskip_ws(p);
        if (p->pos >= p->len) { jerr(p, "unterminated array"); json_node_free(n); return NULL; }
        if (p->s[p->pos] == ',') {
            jadv(p);
            jskip_ws(p);
            if (p->pos < p->len && p->s[p->pos] == ']') {
                jerr(p, "trailing comma in array");
                json_node_free(n);
                return NULL;
            }
            continue;
        }
        if (p->s[p->pos] == ']') { jadv(p); break; }
        jerr(p, "expected ',' or ']' in array");
        json_node_free(n);
        return NULL;
    }
    p->depth--;
    return n;
}

static JNode *parse_number(JP *p)
{
    size_t st = p->pos;
    if (p->s[p->pos] == '-') jadv(p);
    if (p->pos >= p->len) { jerr(p, "invalid number"); return NULL; }
    if (p->s[p->pos] == '0') {
        jadv(p);
        if (p->pos < p->len && isdigit(p->s[p->pos])) {
            jerr(p, "leading zeros are not allowed in numbers");
            return NULL;
        }
    } else if (p->s[p->pos] >= '1' && p->s[p->pos] <= '9') {
        while (p->pos < p->len && isdigit(p->s[p->pos])) jadv(p);
    } else {
        jerr(p, "invalid number");
        return NULL;
    }
    if (p->pos < p->len && p->s[p->pos] == '.') {
        jadv(p);
        if (p->pos >= p->len || !isdigit(p->s[p->pos])) {
            jerr(p, "expected digit after decimal point");
            return NULL;
        }
        while (p->pos < p->len && isdigit(p->s[p->pos])) jadv(p);
    }
    if (p->pos < p->len && (p->s[p->pos] == 'e' || p->s[p->pos] == 'E')) {
        jadv(p);
        if (p->pos < p->len && (p->s[p->pos] == '+' || p->s[p->pos] == '-')) jadv(p);
        if (p->pos >= p->len || !isdigit(p->s[p->pos])) {
            jerr(p, "expected digit in number exponent");
            return NULL;
        }
        while (p->pos < p->len && isdigit(p->s[p->pos])) jadv(p);
    }
    size_t n = p->pos - st;
    if (p->nodes >= JSON_MAX_NODES) { jerr(p, "too many values (limit %d)", JSON_MAX_NODES); return NULL; }
    JNode *node = jnew(JSON_NUMBER);
    if (!node) { jerr(p, "out of memory"); return NULL; }
    node->raw = (char *)malloc(n + 1u);
    if (!node->raw) { jerr(p, "out of memory"); json_node_free(node); return NULL; }
    memcpy(node->raw, p->s + st, n);
    node->raw[n] = '\0';
    char *end = NULL;
    errno = 0;
    node->num = strtod(node->raw, &end);
    if (!end || *end != '\0') {
        jerr(p, "invalid number");
        json_node_free(node);
        return NULL;
    }
    p->nodes++;
    return node;
}

static int match_word(JP *p, const char *w)
{
    size_t n = strlen(w);
    if (p->pos + n > p->len) return 0;
    if (memcmp(p->s + p->pos, w, n) != 0) return 0;
    for (size_t i = 0; i < n; i++) jadv(p);
    return 1;
}

static JNode *parse_value(JP *p)
{
    if (p->failed) return NULL;
    jskip_ws(p);
    if (p->pos >= p->len) {
        jerr(p, "unexpected end of input; expected a JSON value");
        return NULL;
    }
    unsigned char c = p->s[p->pos];
    if (c == '{') return parse_object(p);
    if (c == '[') return parse_array(p);
    if (c == '"') {
        if (p->nodes >= JSON_MAX_NODES) { jerr(p, "too many values (limit %d)", JSON_MAX_NODES); return NULL; }
        char *str = NULL;
        size_t len = 0;
        if (parse_string(p, &str, &len) != 0) return NULL;
        JNode *n = jnew(JSON_STRING);
        if (!n) { jerr(p, "out of memory"); free(str); return NULL; }
        n->str = str;
        n->len = len;
        p->nodes++;
        return n;
    }
    if (c == '-' || (c >= '0' && c <= '9')) return parse_number(p);
    if (c == 't') {
        if (!match_word(p, "true")) { jerr(p, "invalid literal (expected true)"); return NULL; }
        if (p->nodes >= JSON_MAX_NODES) { jerr(p, "too many values (limit %d)", JSON_MAX_NODES); return NULL; }
        JNode *n = jnew(JSON_BOOL);
        if (!n) { jerr(p, "out of memory"); return NULL; }
        n->bval = 1;
        p->nodes++;
        return n;
    }
    if (c == 'f') {
        if (!match_word(p, "false")) { jerr(p, "invalid literal (expected false)"); return NULL; }
        if (p->nodes >= JSON_MAX_NODES) { jerr(p, "too many values (limit %d)", JSON_MAX_NODES); return NULL; }
        JNode *n = jnew(JSON_BOOL);
        if (!n) { jerr(p, "out of memory"); return NULL; }
        n->bval = 0;
        p->nodes++;
        return n;
    }
    if (c == 'n') {
        if (!match_word(p, "null")) { jerr(p, "invalid literal (expected null)"); return NULL; }
        if (p->nodes >= JSON_MAX_NODES) { jerr(p, "too many values (limit %d)", JSON_MAX_NODES); return NULL; }
        JNode *n = jnew(JSON_NULL);
        if (!n) { jerr(p, "out of memory"); return NULL; }
        p->nodes++;
        return n;
    }
    jerr(p, "unexpected character '%c'", isprint(c) ? c : '?');
    return NULL;
}

int json_parse(const char *text, size_t len, JsonDoc *doc, char *err, size_t errcap)
{
    if (doc) json_doc_init(doc);
    if (!doc) { set_err(err, errcap, "no document"); return -1; }
    if (!text) { set_err(err, errcap, "no input text"); return -1; }
    if (len > JSON_MAX_FILE) {
        set_err(err, errcap, "file is larger than %u MiB",
                (unsigned)(JSON_MAX_FILE / (1024u * 1024u)));
        return -1;
    }
    JP p;
    memset(&p, 0, sizeof(p));
    p.s = (const unsigned char *)text;
    p.len = len;
    p.line = 1;
    p.col = 1;
    p.err = err;
    p.errcap = errcap;
    if (err && errcap) err[0] = '\0';
    if (len >= 3 && p.s[0] == 0xEF && p.s[1] == 0xBB && p.s[2] == 0xBF) {
        p.pos = 3;
        p.col = 1;
    }
    JNode *root = parse_value(&p);
    if (!root || p.failed) {
        json_node_free(root);
        if (!p.failed) set_err(err, errcap, "invalid JSON");
        return -1;
    }
    jskip_ws(&p);
    if (p.pos < p.len) {
        jerr(&p, "unexpected trailing data");
        json_node_free(root);
        return -1;
    }
    doc->root = root;
    doc->node_count = p.nodes;
    doc->max_depth = p.max_depth;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Formatter and path helpers                                          */
/* ------------------------------------------------------------------ */

void json_write_quoted(PcBuf *out, const char *s, size_t len)
{
    pc_buf_appendc(out, '"');
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
        case '"': pc_buf_append(out, "\\\"", 2); break;
        case '\\': pc_buf_append(out, "\\\\", 2); break;
        case '\b': pc_buf_append(out, "\\b", 2); break;
        case '\f': pc_buf_append(out, "\\f", 2); break;
        case '\n': pc_buf_append(out, "\\n", 2); break;
        case '\r': pc_buf_append(out, "\\r", 2); break;
        case '\t': pc_buf_append(out, "\\t", 2); break;
        default:
            if (c < 0x20) {
                char tmp[8];
                snprintf(tmp, sizeof(tmp), "\\u%04x", c);
                pc_buf_append(out, tmp, 6);
            } else {
                pc_buf_appendc(out, (char)c);
            }
            break;
        }
    }
    pc_buf_appendc(out, '"');
}

static void append_indent(PcBuf *out, int indent, int level)
{
    if (indent < 0) {
        for (int i = 0; i < level; i++) pc_buf_appendc(out, '\t');
    } else {
        for (int i = 0; i < level * indent; i++) pc_buf_appendc(out, ' ');
    }
}

static void format_node(const JNode *n, PcBuf *out, int indent, int level)
{
    if (!n) return;
    switch (n->type) {
    case JSON_NULL: pc_buf_append(out, "null", 4); break;
    case JSON_BOOL: pc_buf_append(out, n->bval ? "true" : "false", n->bval ? 4 : 5); break;
    case JSON_NUMBER: pc_buf_append(out, n->raw ? n->raw : "0", strlen(n->raw ? n->raw : "0")); break;
    case JSON_STRING: json_write_quoted(out, n->str ? n->str : "", n->len); break;
    case JSON_ARRAY:
        if (n->nkids == 0) { pc_buf_append(out, "[]", 2); break; }
        pc_buf_appendc(out, '[');
        if (indent != 0) pc_buf_appendc(out, '\n');
        for (int i = 0; i < n->nkids; i++) {
            if (indent != 0) append_indent(out, indent, level + 1);
            format_node(n->kids[i], out, indent, level + 1);
            if (i + 1 < n->nkids) pc_buf_appendc(out, ',');
            if (indent != 0) pc_buf_appendc(out, '\n');
        }
        if (indent != 0) append_indent(out, indent, level);
        pc_buf_appendc(out, ']');
        break;
    case JSON_OBJECT:
        if (n->nkids == 0) { pc_buf_append(out, "{}", 2); break; }
        pc_buf_appendc(out, '{');
        if (indent != 0) pc_buf_appendc(out, '\n');
        for (int i = 0; i < n->nkids; i++) {
            const JNode *k = n->kids[i];
            if (indent != 0) append_indent(out, indent, level + 1);
            json_write_quoted(out, k->key ? k->key : "", k->keylen);
            pc_buf_appendc(out, ':');
            if (indent != 0) pc_buf_appendc(out, ' ');
            format_node(k, out, indent, level + 1);
            if (i + 1 < n->nkids) pc_buf_appendc(out, ',');
            if (indent != 0) pc_buf_appendc(out, '\n');
        }
        if (indent != 0) append_indent(out, indent, level);
        pc_buf_appendc(out, '}');
        break;
    default:
        break;
    }
}

void json_sort_keys(JNode *node, int descending)
{
    if (!node) return;
    if (node->type == JSON_OBJECT && node->nkids > 1) {
        /* Stable insertion sort: duplicate keys retain their original order. */
        for (int i = 1; i < node->nkids; i++) {
            JNode *cur = node->kids[i];
            int j = i - 1;
            while (j >= 0) {
                JNode *a = node->kids[j];
                size_t na = a->keylen, nb = cur->keylen;
                size_t n = na < nb ? na : nb;
                int cmp = n ? memcmp(a->key ? a->key : "", cur->key ? cur->key : "", n) : 0;
                if (!cmp) cmp = na < nb ? -1 : (na > nb ? 1 : 0);
                if (descending < 0) cmp = -cmp;
                if (cmp <= 0) break;
                node->kids[j + 1] = a;
                j--;
            }
            node->kids[j + 1] = cur;
        }
    }
    /* Objects and arrays both contain descendants whose members need sorting. */
    for (int i = 0; i < node->nkids; i++) {
        if (node->kids[i]) {
            node->kids[i]->kid_index = i;
            json_sort_keys(node->kids[i], descending);
        }
    }
}

int json_utf8_valid(const char *s, size_t len)
{
    const unsigned char *p = (const unsigned char *)(s ? s : "");
    size_t i = 0;
    while (i < len) {
        unsigned c = p[i];
        if (c < 0x80) { i++; continue; }
        size_t n = 0;
        unsigned lo = 0x80, hi = 0xBF;
        if (c >= 0xC2 && c <= 0xDF) { n = 1; }
        else if (c == 0xE0) { n = 2; lo = 0xA0; }
        else if ((c >= 0xE1 && c <= 0xEC) || c == 0xEE || c == 0xEF) { n = 2; }
        else if (c == 0xED) { n = 2; hi = 0x9F; }
        else if (c == 0xF0) { n = 3; lo = 0x90; }
        else if (c >= 0xF1 && c <= 0xF3) { n = 3; }
        else if (c == 0xF4) { n = 3; hi = 0x8F; }
        else return 0;
        if (i + n >= len) return 0;
        if (p[i + 1] < lo || p[i + 1] > hi) return 0;
        for (size_t k = 2; k <= n; k++)
            if (p[i + k] < 0x80 || p[i + k] > 0xBF) return 0;
        i += n + 1;
    }
    return 1;
}

int json_validate_utf8(const JNode *node)
{
    if (!node) return 1;
    if (node->type == JSON_STRING)
        return json_utf8_valid(node->str, node->len);
    for (int i = 0; i < node->nkids; i++) {
        const JNode *k = node->kids[i];
        if (!k) continue;
        if (k->key && k->keylen && !json_utf8_valid(k->key, k->keylen)) return 0;
        if (!json_validate_utf8(k)) return 0;
    }
    return 1;
}

void json_format(const JNode *node, PcBuf *out, int indent)
{
    format_node(node, out, indent, 0);
}

static int key_ident_char(unsigned char c, int first)
{
    if (isalpha(c) || c == '_' || c == '$') return 1;
    if (!first && isdigit(c)) return 1;
    return 0;
}

static int key_is_ident(const char *k, size_t len)
{
    if (!k || len == 0) return 0;
    if (!key_ident_char((unsigned char)k[0], 1)) return 0;
    for (size_t i = 1; i < len; i++)
        if (!key_ident_char((unsigned char)k[i], 0)) return 0;
    return 1;
}

void json_write_key_path(PcBuf *out, const char *key, size_t keylen)
{
    if (key_is_ident(key, keylen)) {
        pc_buf_appendc(out, '.');
        pc_buf_append(out, key, keylen);
    } else {
        pc_buf_appendc(out, '[');
        json_write_quoted(out, key ? key : "", keylen);
        pc_buf_appendc(out, ']');
    }
}

void json_path_of(const JNode *node, PcBuf *out)
{
    if (!out) return;
    pc_buf_clear(out);
    if (!node) { pc_buf_appendc(out, '$'); return; }
    const JNode *chain[1024];
    int n = 0;
    const JNode *cur = node;
    while (cur && n < 1024) {
        chain[n++] = cur;
        cur = cur->parent;
    }
    pc_buf_appendc(out, '$');
    for (int i = n - 1; i >= 0; i--) {
        const JNode *nd = chain[i];
        if (!nd->parent) continue;
        if (nd->parent->type == JSON_ARRAY) {
            char idx[32];
            snprintf(idx, sizeof(idx), "[%d]", nd->kid_index);
            pc_buf_append(out, idx, strlen(idx));
        } else if (nd->parent->type == JSON_OBJECT) {
            json_write_key_path(out, nd->key ? nd->key : "", nd->keylen);
        }
    }
}

static JNode *lookup_key(JNode *obj, const char *key, size_t keylen)
{
    if (!obj || obj->type != JSON_OBJECT) return NULL;
    for (int i = 0; i < obj->nkids; i++) {
        JNode *k = obj->kids[i];
        if (k->keylen == keylen && (keylen == 0 || memcmp(k->key, key, keylen) == 0))
            return k;
    }
    return NULL;
}

static JNode *resolve_walk(JNode *root, const char *path, char *err, size_t errcap)
{
    JNode *cur = root;
    const char *p = path;
    int first = 1;
    if (!cur) { set_err(err, errcap, "no document"); return NULL; }
    if (!p) p = "";
    if (*p == '$') { p++; first = 0; }
    if (!*p) return cur;
    while (*p) {
        if (*p == '.') {
            p++;
            if (!*p) { set_err(err, errcap, "empty key in path"); return NULL; }
            const char *st = p;
            while (*p && *p != '.' && *p != '[') p++;
            size_t klen = (size_t)(p - st);
            if (klen == 0) { set_err(err, errcap, "empty key in path"); return NULL; }
            if (cur->type != JSON_OBJECT) {
                set_err(err, errcap, "cannot look up key '%.*s' in %s", (int)klen, st,
                        json_type_name(cur->type));
                return NULL;
            }
            JNode *next = lookup_key(cur, st, klen);
            if (!next) { set_err(err, errcap, "key not found: %.*s", (int)klen, st); return NULL; }
            cur = next;
            first = 0;
        } else if (*p == '[') {
            p++;
            if (*p == '"' || *p == '\'') {
                char q = *p++;
                PcBuf kb;
                pc_buf_init(&kb);
                int closed = 0;
                while (*p) {
                    if (*p == q) { p++; closed = 1; break; }
                    if (*p == '\\') {
                        p++;
                        if (!*p) break;
                        char c = *p++;
                        if (c == 'u') {
                            unsigned cp = 0;
                            int ok = 1;
                            for (int k = 0; k < 4; k++) {
                                if (!*p) { ok = 0; break; }
                                int h = hexval((unsigned char)*p);
                                if (h < 0) { ok = 0; break; }
                                cp = (cp << 4) | (unsigned)h;
                                p++;
                            }
                            if (!ok) {
                                set_err(err, errcap, "invalid \\u escape in path key");
                                pc_buf_free(&kb);
                                return NULL;
                            }
                            char enc[4];
                            int en = pc_utf8_encode(cp, enc);
                            if (en <= 0 || pc_buf_append(&kb, enc, (size_t)en) != 0) {
                                set_err(err, errcap, "out of memory");
                                pc_buf_free(&kb);
                                return NULL;
                            }
                            continue;
                        }
                        if (c == 'n') c = '\n';
                        else if (c == 't') c = '\t';
                        else if (c == 'r') c = '\r';
                        else if (c == 'b') c = '\b';
                        else if (c == 'f') c = '\f';
                        if (pc_buf_appendc(&kb, c) != 0) {
                            set_err(err, errcap, "out of memory");
                            pc_buf_free(&kb);
                            return NULL;
                        }
                    } else {
                        if (pc_buf_appendc(&kb, *p++) != 0) {
                            set_err(err, errcap, "out of memory");
                            pc_buf_free(&kb);
                            return NULL;
                        }
                    }
                }
                if (!closed) {
                    set_err(err, errcap, "unterminated quoted key in path");
                    pc_buf_free(&kb);
                    return NULL;
                }
                if (*p != ']') {
                    set_err(err, errcap, "expected ']' after quoted key");
                    pc_buf_free(&kb);
                    return NULL;
                }
                p++;
                if (cur->type != JSON_OBJECT) {
                    set_err(err, errcap, "cannot look up key in %s", json_type_name(cur->type));
                    pc_buf_free(&kb);
                    return NULL;
                }
                JNode *next = lookup_key(cur, kb.s ? kb.s : "", kb.len);
                pc_buf_free(&kb);
                if (!next) { set_err(err, errcap, "key not found"); return NULL; }
                cur = next;
                first = 0;
            } else {
                if (!isdigit((unsigned char)*p)) {
                    set_err(err, errcap, "expected array index or quoted key after '['");
                    return NULL;
                }
                long idx = 0;
                while (isdigit((unsigned char)*p)) {
                    idx = idx * 10 + (*p - '0');
                    if (idx > 100000000L) { set_err(err, errcap, "array index too large"); return NULL; }
                    p++;
                }
                if (*p != ']') { set_err(err, errcap, "expected ']' after array index"); return NULL; }
                p++;
                if (cur->type != JSON_ARRAY) {
                    set_err(err, errcap, "cannot index %s with [%ld]", json_type_name(cur->type), idx);
                    return NULL;
                }
                if (idx < 0 || idx >= cur->nkids) {
                    set_err(err, errcap, "array index %ld out of range (0..%d)", idx, cur->nkids - 1);
                    return NULL;
                }
                cur = cur->kids[idx];
                first = 0;
            }
        } else if (first) {
            const char *st = p;
            while (*p && *p != '.' && *p != '[') p++;
            size_t klen = (size_t)(p - st);
            if (cur->type != JSON_OBJECT) {
                set_err(err, errcap, "cannot look up key '%.*s' in %s", (int)klen, st,
                        json_type_name(cur->type));
                return NULL;
            }
            JNode *next = lookup_key(cur, st, klen);
            if (!next) { set_err(err, errcap, "key not found: %.*s", (int)klen, st); return NULL; }
            cur = next;
            first = 0;
        } else {
            set_err(err, errcap, "unexpected character '%c' in path", *p);
            return NULL;
        }
    }
    return cur;
}

JNode *json_resolve_path(JNode *root, const char *path, char *err, size_t errcap)
{
    if (!root) { set_err(err, errcap, "no document"); return NULL; }
    if (!path) path = "";
    return resolve_walk(root, path, err, errcap);
}

/* ------------------------------------------------------------------ */
/* Equality and diff                                                   */
/* ------------------------------------------------------------------ */

static int scalar_equal(const JNode *a, const JNode *b)
{
    if (a->type != b->type) return 0;
    switch (a->type) {
    case JSON_NULL: return 1;
    case JSON_BOOL: return (a->bval != 0) == (b->bval != 0);
    case JSON_NUMBER:
        if (a->raw && b->raw && !strcmp(a->raw, b->raw)) return 1;
        if (isfinite(a->num) && isfinite(b->num)) return a->num == b->num;
        return 0;
    case JSON_STRING: return a->len == b->len && (a->len == 0 || memcmp(a->str, b->str, a->len) == 0);
    default: return 0;
    }
}

int json_node_equal(const JNode *a, const JNode *b)
{
    if (!a || !b) return a == b;
    if (a->type != b->type) return 0;
    switch (a->type) {
    case JSON_ARRAY:
        if (a->nkids != b->nkids) return 0;
        for (int i = 0; i < a->nkids; i++)
            if (!json_node_equal(a->kids[i], b->kids[i])) return 0;
        return 1;
    case JSON_OBJECT: {
        if (a->nkids != b->nkids) return 0;
        for (int i = 0; i < a->nkids; i++) {
            const JNode *ak = a->kids[i];
            const JNode *bk = NULL;
            for (int j = 0; j < b->nkids; j++) {
                if (b->kids[j]->keylen == ak->keylen &&
                    (ak->keylen == 0 || memcmp(b->kids[j]->key, ak->key, ak->keylen) == 0)) {
                    bk = b->kids[j];
                    break;
                }
            }
            if (!bk || !json_node_equal(ak, bk)) return 0;
        }
        return 1;
    }
    default:
        return scalar_equal(a, b);
    }
}

static char *compact_json_cap(const JNode *n, size_t cap)
{
    PcBuf b;
    pc_buf_init(&b);
    json_format(n, &b, 0);
    if (b.len > cap) {
        b.len = cap;
        if (b.s) b.s[b.len] = '\0';
    }
    size_t out_len = 0;
    char *s = pc_buf_take(&b, &out_len);
    if (!s) {
        s = (char *)malloc(1);
        if (s) s[0] = '\0';
    }
    return s;
}

static void diff_add(JsonDiffList *out, const char *path, int status,
                     const JNode *oldn, const JNode *newn)
{
    if (!out || out->truncated) return;
    if (out->n >= 5000) { out->truncated = 1; return; }
    if (out->n == out->cap) {
        int ncap = out->cap ? out->cap * 2 : 16;
        if (ncap > 5000) ncap = 5000;
        JsonDiff *nv = (JsonDiff *)realloc(out->v, sizeof(JsonDiff) * (size_t)ncap);
        if (!nv) { out->truncated = 1; return; }
        out->v = nv;
        out->cap = ncap;
    }
    JsonDiff *d = &out->v[out->n];
    memset(d, 0, sizeof(*d));
    d->path = strdup(path ? path : "$");
    d->status = status;
    if (oldn) d->old_json = compact_json_cap(oldn, 2048);
    if (newn) d->new_json = compact_json_cap(newn, 2048);
    if (!d->path || (oldn && !d->old_json) || (newn && !d->new_json)) {
        free(d->path); free(d->old_json); free(d->new_json);
        out->truncated = 1;
        return;
    }
    out->n++;
}

static void diff_walk(const JNode *a, const JNode *b, PcBuf *path, int max_diffs,
                      JsonDiffList *out)
{
    if (out->truncated) return;
    if (max_diffs > 0 && out->n >= max_diffs) { out->truncated = 1; return; }
    if (!a && b) { diff_add(out, path->s ? path->s : "$", JSON_DIFF_ADDED, NULL, b); return; }
    if (a && !b) { diff_add(out, path->s ? path->s : "$", JSON_DIFF_REMOVED, a, NULL); return; }
    if (!a && !b) return;
    if (a->type != b->type) { diff_add(out, path->s ? path->s : "$", JSON_DIFF_CHANGED, a, b); return; }
    if (a->type == JSON_OBJECT) {
        unsigned char used[4096];
        int nb = b->nkids;
        int use_stack = nb <= (int)sizeof(used);
        unsigned char *bused = use_stack ? used : (unsigned char *)calloc((size_t)(nb > 0 ? nb : 1), 1);
        if (!bused) { out->truncated = 1; return; }
        if (use_stack) memset(used, 0, sizeof(used));
        for (int i = 0; i < a->nkids; i++) {
            const JNode *ak = a->kids[i];
            int found = -1;
            for (int j = 0; j < b->nkids; j++) {
                if (bused[j]) continue;
                if (b->kids[j]->keylen == ak->keylen &&
                    (ak->keylen == 0 || memcmp(b->kids[j]->key, ak->key, ak->keylen) == 0)) {
                    found = j;
                    break;
                }
            }
            size_t plen = path->len;
            json_write_key_path(path, ak->key ? ak->key : "", ak->keylen);
            if (found >= 0) {
                bused[found] = 1;
                diff_walk(ak, b->kids[found], path, max_diffs, out);
            } else {
                diff_walk(ak, NULL, path, max_diffs, out);
            }
            path->len = plen;
            if (path->s) path->s[plen] = '\0';
            if (out->truncated) break;
        }
        if (!out->truncated) {
            for (int j = 0; j < b->nkids; j++) {
                if (bused[j]) continue;
                const JNode *bk = b->kids[j];
                size_t plen = path->len;
                json_write_key_path(path, bk->key ? bk->key : "", bk->keylen);
                diff_walk(NULL, bk, path, max_diffs, out);
                path->len = plen;
                if (path->s) path->s[plen] = '\0';
                if (out->truncated) break;
            }
        }
        if (!use_stack) free(bused);
    } else if (a->type == JSON_ARRAY) {
        int na = a->nkids, nb = b->nkids;
        int nmax = na > nb ? na : nb;
        for (int i = 0; i < nmax; i++) {
            char idx[32];
            snprintf(idx, sizeof(idx), "[%d]", i);
            size_t plen = path->len;
            pc_buf_append(path, idx, strlen(idx));
            const JNode *an = i < na ? a->kids[i] : NULL;
            const JNode *bn = i < nb ? b->kids[i] : NULL;
            diff_walk(an, bn, path, max_diffs, out);
            path->len = plen;
            if (path->s) path->s[plen] = '\0';
            if (out->truncated) break;
        }
    } else {
        if (!scalar_equal(a, b))
            diff_add(out, path->s ? path->s : "$", JSON_DIFF_CHANGED, a, b);
    }
}

void json_diff_build(const JNode *a, const JNode *b, int max_diffs, JsonDiffList *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!a || !b || max_diffs <= 0) return;
    PcBuf path;
    pc_buf_init(&path);
    pc_buf_appendc(&path, '$');
    diff_walk(a, b, &path, max_diffs, out);
    pc_buf_free(&path);
}

void json_diff_free(JsonDiffList *list)
{
    if (!list) return;
    for (int i = 0; i < list->n; i++) {
        free(list->v[i].path);
        free(list->v[i].old_json);
        free(list->v[i].new_json);
    }
    free(list->v);
    memset(list, 0, sizeof(*list));
}
