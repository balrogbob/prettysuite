/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* md.c - self-contained Markdown parser for mdpretty.
 *
 * C11, libc only.  All AST nodes and strings live in an arena owned by the
 * MdDoc; md_free() releases everything with one call.  The public MdDoc
 * struct is wrapped in a private Impl whose first member is the public
 * struct, so the pointer returned to callers is the pointer md_free sees.
 *
 * md_plain_text() contract (see md.h): output is always NUL terminated when
 * cap > 0.  The return value is the number of bytes actually written,
 * excluding the terminating NUL.  If the flattened text does not fit, it is
 * truncated to cap - 1 bytes.  With cap == 0 nothing is written and 0 is
 * returned.
 */

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* AndoC does not search the directory of the source file for a quoted
 * include, and the project's AndoC compile command passes no -I.  Keep a
 * verbatim copy of the fixed public interface for that compiler.  Every
 * other compiler includes md.h normally, so the two cannot drift silently
 * in the normal WSL/gcc build. */
#if defined(__andoc__)
typedef enum {
    MD_BLOCK_DOCUMENT = 0,
    MD_BLOCK_HEADING,
    MD_BLOCK_PARAGRAPH,
    MD_BLOCK_CODE,
    MD_BLOCK_QUOTE,
    MD_BLOCK_LIST,
    MD_BLOCK_LIST_ITEM,
    MD_BLOCK_HR,
    MD_BLOCK_TABLE
} MdBlockKind;

typedef enum {
    MD_IN_TEXT = 0,
    MD_IN_CODE,
    MD_IN_EM,
    MD_IN_STRONG,
    MD_IN_STRIKE,
    MD_IN_LINK,
    MD_IN_IMAGE,
    MD_IN_BREAK
} MdInlineKind;

typedef enum {
    MD_ALIGN_LEFT = 0,
    MD_ALIGN_CENTER,
    MD_ALIGN_RIGHT
} MdAlign;

typedef struct MdInline MdInline;
struct MdInline {
    MdInlineKind kind;
    MdInline *next;
    char *text;
    char *url;
    char *title;
    MdInline *children;
};

typedef struct {
    MdInline *inlines;
    MdAlign align;
} MdTableCell;

typedef struct {
    int ncols;
    int nrows;
    MdAlign *align;
    MdTableCell *cells;
} MdTable;

typedef struct MdBlock MdBlock;
struct MdBlock {
    MdBlockKind kind;
    MdBlock *next;
    MdBlock *children;

    MdInline *inlines;
    int level;
    char *anchor;

    char *text;
    char *info;

    int ordered;
    int start;
    int tight;

    int task;

    MdTable *table;
};

typedef struct {
    MdBlock *blocks;
    char *title;
    char *author;
    char *date;
} MdDoc;

MdDoc *md_parse(const char *src, size_t len);
void md_free(MdDoc *doc);
size_t md_plain_text(const MdInline *in, char *out, size_t cap);
size_t md_word_count(const MdDoc *doc);
#else
#include "md.h"
#endif

#define MD_MAX_BLOCK_DEPTH 32
#define MD_MAX_INLINE_DEPTH 32
#define MD_MAX_FLATTEN_DEPTH 64
#define MD_ARENA_CHUNK 65536u
#define MD_NONE ((size_t)-1)

/* ------------------------------------------------------------------ */
/* Basic types                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *p;
    size_t len;
} MdLine;

typedef struct {
    char *s;
    size_t len;
    size_t cap;
    int failed;
} Buf;

typedef struct {
    MdLine *v;
    size_t n;
    size_t cap;
    int failed;
} LineVec;

typedef struct ArenaChunk {
    struct ArenaChunk *next;
    size_t used;
    size_t cap;
    unsigned char data[];
} ArenaChunk;

typedef struct {
    ArenaChunk *head;
} Arena;

typedef struct {
    char *id;
    char *url;
    char *title;
} MdRef;

typedef struct {
    MdRef *v;
    size_t n;
    size_t cap;
} RefVec;

/* Deferred inline work.  Block parsing only records sources; inline parsing
 * happens after all reference definitions have been seen. */
typedef struct {
    MdInline **out;
    char *src;
    size_t len;
    MdBlock *heading;
} MdPending;

typedef struct {
    MdPending *v;
    size_t n;
    size_t cap;
} PendingVec;

/* A small open-addressed set used to de-duplicate heading anchors. */
typedef struct {
    char **slots;
    size_t cap;
    size_t n;
} SlugSet;

typedef struct {
    MdDoc pub;
    Arena arena;
    int error;
    RefVec refs;
    PendingVec pending;
    SlugSet slugs;
} Impl;

/* ------------------------------------------------------------------ */
/* Arena                                                              */
/* ------------------------------------------------------------------ */

static void arena_init(Arena *a)
{
    a->head = NULL;
}

static void arena_free(Arena *a)
{
    ArenaChunk *c = a->head;
    while (c != NULL) {
        ArenaChunk *next = c->next;
        free(c);
        c = next;
    }
    a->head = NULL;
}

static void *arena_alloc(Impl *im, size_t n)
{
    size_t need;
    ArenaChunk *c;
    void *p;

    if (n == 0) {
        n = 1;
    }
    if (n > ((size_t)-1) - 7u) {
        im->error = 1;
        return NULL;
    }
    need = (n + 7u) & ~(size_t)7u;
    c = im->arena.head;
    if (c == NULL || c->cap - c->used < need) {
        size_t cap = MD_ARENA_CHUNK;
        size_t total;
        if (need > cap) {
            cap = need;
        }
        if (cap > ((size_t)-1) - sizeof(ArenaChunk)) {
            im->error = 1;
            return NULL;
        }
        total = sizeof(ArenaChunk) + cap;
        c = (ArenaChunk *)malloc(total);
        if (c == NULL) {
            im->error = 1;
            return NULL;
        }
        c->next = im->arena.head;
        c->used = 0;
        c->cap = cap;
        im->arena.head = c;
    }
    p = c->data + c->used;
    c->used += need;
    memset(p, 0, n);
    return p;
}

static char *arena_strndup(Impl *im, const char *s, size_t n)
{
    char *p = (char *)arena_alloc(im, n + 1u);
    if (p == NULL) {
        return NULL;
    }
    if (n > 0) {
        memcpy(p, s, n);
    }
    p[n] = '\0';
    return p;
}

/* ------------------------------------------------------------------ */
/* Growable byte buffer (temporary, heap allocated)                   */
/* ------------------------------------------------------------------ */

static void buf_init(Buf *b)
{
    b->s = NULL;
    b->len = 0;
    b->cap = 0;
    b->failed = 0;
}

static void buf_free(Buf *b)
{
    free(b->s);
    b->s = NULL;
    b->len = 0;
    b->cap = 0;
    b->failed = 0;
}

static void buf_clear(Buf *b)
{
    b->len = 0;
    if (b->s != NULL) {
        b->s[0] = '\0';
    }
}

static int buf_reserve(Buf *b, size_t extra)
{
    size_t need;
    size_t cap;
    char *ns;

    if (b->failed) {
        return 0;
    }
    if (extra > ((size_t)-1) - b->len - 1u) {
        b->failed = 1;
        return 0;
    }
    need = b->len + extra + 1u;
    if (need <= b->cap) {
        return 1;
    }
    cap = b->cap ? b->cap : 64u;
    while (cap < need) {
        if (cap > ((size_t)-1) / 2u) {
            cap = need;
            break;
        }
        cap *= 2u;
    }
    ns = (char *)realloc(b->s, cap);
    if (ns == NULL) {
        b->failed = 1;
        return 0;
    }
    b->s = ns;
    b->cap = cap;
    return 1;
}

static void buf_append_n(Buf *b, const char *s, size_t n)
{
    if (n == 0 || b->failed) {
        return;
    }
    if (!buf_reserve(b, n)) {
        return;
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = '\0';
}

static void buf_append_c(Buf *b, char c)
{
    buf_append_n(b, &c, 1u);
}

/* ------------------------------------------------------------------ */
/* Growable arrays of temporary heap records                          */
/* ------------------------------------------------------------------ */

static void lv_free(LineVec *v)
{
    free(v->v);
    v->v = NULL;
    v->n = 0;
    v->cap = 0;
    v->failed = 0;
}

static int lv_push(LineVec *v, MdLine l)
{
    if (v->failed) {
        return 0;
    }
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2u : 16u;
        MdLine *nv;
        if (v->cap > ((size_t)-1) / 2u) {
            v->failed = 1;
            return 0;
        }
        nv = (MdLine *)realloc(v->v, nc * sizeof(MdLine));
        if (nv == NULL) {
            v->failed = 1;
            return 0;
        }
        v->v = nv;
        v->cap = nc;
    }
    v->v[v->n++] = l;
    return 1;
}

static void refvec_free(RefVec *v)
{
    free(v->v);
    v->v = NULL;
    v->n = 0;
    v->cap = 0;
}

static int refvec_push(RefVec *v, MdRef r)
{
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2u : 8u;
        MdRef *nv;
        if (v->cap > ((size_t)-1) / 2u) {
            return 0;
        }
        nv = (MdRef *)realloc(v->v, nc * sizeof(MdRef));
        if (nv == NULL) {
            return 0;
        }
        v->v = nv;
        v->cap = nc;
    }
    v->v[v->n++] = r;
    return 1;
}

static void pendingvec_free(PendingVec *v)
{
    free(v->v);
    v->v = NULL;
    v->n = 0;
    v->cap = 0;
}

static int pendingvec_push(PendingVec *v, MdPending p)
{
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2u : 16u;
        MdPending *nv;
        if (v->cap > ((size_t)-1) / 2u) {
            return 0;
        }
        nv = (MdPending *)realloc(v->v, nc * sizeof(MdPending));
        if (nv == NULL) {
            return 0;
        }
        v->v = nv;
        v->cap = nc;
    }
    v->v[v->n++] = p;
    return 1;
}

static void slugset_free(SlugSet *s)
{
    free(s->slots);
    s->slots = NULL;
    s->cap = 0;
    s->n = 0;
}

static size_t str_hash(const char *s)
{
    size_t h = 2166136261u;
    while (*s != '\0') {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static int slugset_rehash(SlugSet *s, size_t ncap)
{
    char **slots = (char **)calloc(ncap, sizeof(char *));
    size_t i;
    if (slots == NULL) {
        return 0;
    }
    for (i = 0; i < s->cap; i++) {
        char *it = s->slots[i];
        if (it != NULL) {
            size_t h = str_hash(it) & (ncap - 1u);
            while (slots[h] != NULL) {
                h = (h + 1u) & (ncap - 1u);
            }
            slots[h] = it;
        }
    }
    free(s->slots);
    s->slots = slots;
    s->cap = ncap;
    return 1;
}

static int slugset_contains(const SlugSet *s, const char *key)
{
    size_t h;
    if (s->cap == 0) {
        return 0;
    }
    h = str_hash(key) & (s->cap - 1u);
    while (s->slots[h] != NULL) {
        if (strcmp(s->slots[h], key) == 0) {
            return 1;
        }
        h = (h + 1u) & (s->cap - 1u);
    }
    return 0;
}

static int slugset_insert(SlugSet *s, char *item)
{
    size_t h;
    if (s->cap == 0) {
        if (!slugset_rehash(s, 16u)) {
            return 0;
        }
    } else if ((s->n + 1u) * 10u >= s->cap * 7u) {
        if (s->cap > ((size_t)-1) / 2u) {
            return 0;
        }
        if (!slugset_rehash(s, s->cap * 2u)) {
            return 0;
        }
    }
    h = str_hash(item) & (s->cap - 1u);
    while (s->slots[h] != NULL) {
        if (strcmp(s->slots[h], item) == 0) {
            return 1;
        }
        h = (h + 1u) & (s->cap - 1u);
    }
    s->slots[h] = item;
    s->n++;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Character / line helpers                                           */
/* ------------------------------------------------------------------ */

static int is_ascii_ws(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

static int is_ascii_alpha(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static int is_ascii_digit(unsigned char c)
{
    return c >= '0' && c <= '9';
}

static int is_ascii_alnum(unsigned char c)
{
    return is_ascii_alpha(c) || is_ascii_digit(c);
}

static int is_ascii_punct(unsigned char c)
{
    return (c >= 33u && c <= 47u) || (c >= 58u && c <= 64u) ||
           (c >= 91u && c <= 96u) || (c >= 123u && c <= 126u);
}

static char ascii_lower(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c - 'A' + 'a');
    }
    return (char)c;
}

static int line_is_blank(MdLine l)
{
    size_t i;
    for (i = 0; i < l.len; i++) {
        unsigned char c = (unsigned char)l.p[i];
        if (c != ' ' && c != '\t') {
            return 0;
        }
    }
    return 1;
}

/* Number of leading spaces.  Tabs are already expanded to spaces, but
 * treating a tab as one indent unit keeps this safe for any synthetic
 * lines. */
static size_t line_indent(MdLine l)
{
    size_t i = 0;
    while (i < l.len && (l.p[i] == ' ' || l.p[i] == '\t')) {
        i++;
    }
    return i;
}

static MdLine line_ltrim(MdLine l)
{
    size_t i = 0;
    while (i < l.len && (l.p[i] == ' ' || l.p[i] == '\t')) {
        i++;
    }
    l.p += i;
    l.len -= i;
    return l;
}

static MdLine line_slice(MdLine l, size_t off, size_t end)
{
    MdLine r;
    if (off > l.len) {
        off = l.len;
    }
    if (end > l.len) {
        end = l.len;
    }
    if (end < off) {
        end = off;
    }
    r.p = l.p + off;
    r.len = end - off;
    return r;
}

/* Remove up to n leading spaces (not tabs, though tabs never survive
 * normalization). */
static MdLine line_drop_spaces(MdLine l, size_t n)
{
    size_t i = 0;
    while (i < l.len && i < n && l.p[i] == ' ') {
        i++;
    }
    l.p += i;
    l.len -= i;
    return l;
}

static MdLine line_trim(MdLine l)
{
    size_t a = 0;
    size_t b = l.len;
    while (a < b && (l.p[a] == ' ' || l.p[a] == '\t')) {
        a++;
    }
    while (b > a && (l.p[b - 1] == ' ' || l.p[b - 1] == '\t')) {
        b--;
    }
    l.p += a;
    l.len = b - a;
    return l;
}

static int backslashes_odd_before(const char *p, size_t start, size_t pos)
{
    int odd = 0;
    size_t k = pos;
    while (k > start && p[k - 1] == '\\') {
        odd = !odd;
        k--;
    }
    return odd;
}

/* ------------------------------------------------------------------ */
/* Link reference definitions                                         */
/* ------------------------------------------------------------------ */

/* Lowercase ASCII and collapse/trim whitespace in a link label. */
static int norm_label_buf(Buf *out, const char *s, size_t n)
{
    size_t i;
    buf_clear(out);
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (is_ascii_ws(c)) {
            if (out->len > 0 && out->s[out->len - 1] != ' ') {
                buf_append_c(out, ' ');
            }
        } else {
            buf_append_c(out, ascii_lower(c));
        }
    }
    while (out->len > 0 && out->s[out->len - 1] == ' ') {
        out->len--;
    }
    if (out->s != NULL) {
        out->s[out->len] = '\0';
    }
    return !out->failed;
}

/* Parse a link destination at *pos.  The destination is kept exactly as
 * written (angle brackets are removed); no percent-encoding is applied.
 * Returns 0 for a malformed angle destination. */
static int parse_dest_buf(const char *s, size_t len, size_t *pos, Buf *out)
{
    size_t p = *pos;
    size_t start;

    if (p < len && s[p] == '<') {
        size_t q = p + 1u;
        int found = 0;
        while (q < len) {
            if (s[q] == '\n') {
                return 0;
            }
            if (s[q] == '\\' && q + 1u < len && is_ascii_punct((unsigned char)s[q + 1u])) {
                q += 2u;
                continue;
            }
            if (s[q] == '>') {
                found = 1;
                break;
            }
            if (s[q] == '<') {
                return 0;
            }
            q++;
        }
        if (!found) {
            return 0;
        }
        buf_append_n(out, s + p + 1u, q - (p + 1u));
        *pos = q + 1u;
        return 1;
    }

    start = p;
    while (p < len) {
        unsigned char c = (unsigned char)s[p];
        if (is_ascii_ws(c)) {
            break;
        }
        if (c == '\\' && p + 1u < len && is_ascii_punct((unsigned char)s[p + 1u])) {
            p += 2u;
            continue;
        }
        if (c == '(') {
            size_t depth = 1;
            p++;
            while (p < len && depth > 0) {
                unsigned char d = (unsigned char)s[p];
                if (is_ascii_ws(d)) {
                    break;
                }
                if (d == '\\' && p + 1u < len && is_ascii_punct((unsigned char)s[p + 1u])) {
                    p += 2u;
                    continue;
                }
                if (d == '(') {
                    depth++;
                } else if (d == ')') {
                    depth--;
                }
                p++;
            }
            if (depth != 0) {
                /* Unbalanced: let the caller fail cleanly. */
                return 0;
            }
            continue;
        }
        if (c == ')') {
            break;
        }
        p++;
    }
    buf_append_n(out, s + start, p - start);
    *pos = p;
    return 1;
}

/* Parse a link title at *pos (which must point at the opening delimiter). */
static int parse_title_buf(const char *s, size_t len, size_t *pos, Buf *out)
{
    size_t p = *pos;
    char open;
    char close;
    size_t start;

    if (p >= len) {
        return 0;
    }
    open = s[p];
    if (open == '"' || open == '\'') {
        close = open;
    } else if (open == '(') {
        close = ')';
    } else {
        return 0;
    }
    p++;
    start = p;
    while (p < len) {
        if (s[p] == '\\' && p + 1u < len && is_ascii_punct((unsigned char)s[p + 1u])) {
            p += 2u;
            continue;
        }
        if (s[p] == close) {
            buf_append_n(out, s + start, p - start);
            *pos = p + 1u;
            return 1;
        }
        p++;
    }
    return 0;
}

static int ref_exists_norm(const Impl *im, const char *id, size_t n)
{
    size_t i;
    for (i = 0; i < im->refs.n; i++) {
        const char *rid = im->refs.v[i].id;
        if (strlen(rid) == n && memcmp(rid, id, n) == 0) {
            return 1;
        }
    }
    return 0;
}

static MdRef *ref_lookup(Impl *im, const char *s, size_t n)
{
    Buf key;
    size_t i;
    MdRef *found = NULL;

    buf_init(&key);
    if (!norm_label_buf(&key, s, n)) {
        im->error = 1;
        buf_free(&key);
        return NULL;
    }
    for (i = 0; i < im->refs.n; i++) {
        const char *rid = im->refs.v[i].id;
        if (strlen(rid) == key.len && (key.len == 0 || memcmp(rid, key.s, key.len) == 0)) {
            found = &im->refs.v[i];
            break;
        }
    }
    buf_free(&key);
    return found;
}

/* Try to read a link reference definition starting at lines[i].
 * Returns the number of lines consumed (1 or 2), or 0 if this is not a
 * definition. */
static int try_refdef(Impl *im, const MdLine *lines, size_t n, size_t i)
{
    MdLine l = lines[i];
    size_t ind = line_indent(l);
    size_t pos;
    size_t j;
    size_t rb = 0;
    int found = 0;
    int consumed = 1;
    int has_title = 0;
    int dup;
    Buf id;
    Buf url;
    Buf title;

    if (ind > 3u) {
        return 0;
    }
    pos = ind;
    if (pos >= l.len || l.p[pos] != '[') {
        return 0;
    }
    j = pos + 1u;
    while (j < l.len) {
        unsigned char c = (unsigned char)l.p[j];
        if (c == '\\' && j + 1u < l.len) {
            j += 2u;
            continue;
        }
        if (c == '[') {
            return 0;
        }
        if (c == ']') {
            rb = j;
            found = 1;
            break;
        }
        j++;
    }
    if (!found) {
        return 0;
    }
    if (rb + 1u >= l.len || l.p[rb + 1u] != ':') {
        return 0;
    }

    buf_init(&id);
    buf_init(&url);
    buf_init(&title);
    if (!norm_label_buf(&id, l.p + pos + 1u, rb - (pos + 1u))) {
        im->error = 1;
        goto done_fail;
    }
    if (id.len == 0) {
        goto done_fail;
    }

    j = rb + 2u;
    while (j < l.len && (l.p[j] == ' ' || l.p[j] == '\t')) {
        j++;
    }
    if (j >= l.len) {
        goto done_fail;
    }
    if (!parse_dest_buf(l.p, l.len, &j, &url)) {
        goto done_fail;
    }
    while (j < l.len && (l.p[j] == ' ' || l.p[j] == '\t')) {
        j++;
    }
    if (j < l.len) {
        if (!parse_title_buf(l.p, l.len, &j, &title)) {
            goto done_fail;
        }
        while (j < l.len && (l.p[j] == ' ' || l.p[j] == '\t')) {
            j++;
        }
        if (j != l.len) {
            buf_clear(&title);
            goto done_fail;
        }
        has_title = 1;
    } else if (i + 1u < n) {
        MdLine nl = lines[i + 1u];
        size_t nind = line_indent(nl);
        if (nind <= 3u) {
            size_t t = nind;
            Buf tmp;
            buf_init(&tmp);
            if (parse_title_buf(nl.p, nl.len, &t, &tmp)) {
                while (t < nl.len && (nl.p[t] == ' ' || nl.p[t] == '\t')) {
                    t++;
                }
                if (t == nl.len) {
                    buf_free(&title);
                    title = tmp;
                    has_title = 1;
                    consumed = 2;
                } else {
                    buf_free(&tmp);
                }
            } else {
                buf_free(&tmp);
            }
        }
    }
    if (url.failed || (has_title && title.failed)) {
        im->error = 1;
        goto done_fail;
    }

    dup = ref_exists_norm(im, id.s != NULL ? id.s : "", id.len);
    if (!dup) {
        MdRef r;
        r.id = arena_strndup(im, id.s != NULL ? id.s : "", id.len);
        r.url = arena_strndup(im, url.s != NULL ? url.s : "", url.len);
        r.title = NULL;
        if (has_title) {
            r.title = arena_strndup(im, title.s != NULL ? title.s : "", title.len);
        }
        if (r.id == NULL || r.url == NULL || (has_title && r.title == NULL)) {
            goto done_fail;
        }
        if (!refvec_push(&im->refs, r)) {
            im->error = 1;
            goto done_fail;
        }
    }
    buf_free(&id);
    buf_free(&url);
    buf_free(&title);
    return consumed;

done_fail:
    buf_free(&id);
    buf_free(&url);
    buf_free(&title);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Deferred inline sources                                            */
/* ------------------------------------------------------------------ */

static int add_pending_source(Impl *im, MdInline **out, const char *src,
                              size_t len, MdBlock *heading)
{
    MdPending p;

    *out = NULL;
    if (len == 0 && heading == NULL) {
        return 1;
    }
    p.out = out;
    p.src = NULL;
    p.len = len;
    p.heading = heading;
    if (len > 0) {
        p.src = arena_strndup(im, src, len);
        if (p.src == NULL) {
            return 0;
        }
    }
    if (!pendingvec_push(&im->pending, p)) {
        im->error = 1;
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Block helpers                                                      */
/* ------------------------------------------------------------------ */

static MdBlock *new_block(Impl *im, MdBlockKind kind)
{
    MdBlock *b = (MdBlock *)arena_alloc(im, sizeof(MdBlock));
    if (b == NULL) {
        return NULL;
    }
    b->kind = kind;
    b->task = -1;
    b->start = 1;
    return b;
}

static MdBlock **block_append(MdBlock **tail, MdBlock *b)
{
    *tail = b;
    return &b->next;
}

/* ATX heading: up to 3 spaces, 1-6 hashes, whitespace or EOL, optional
 * closing hashes. */
static int atx_heading(MdLine l, int *level, MdLine *content)
{
    size_t i = 0;
    size_t hstart;
    size_t hcount;
    size_t end;
    size_t hs;

    while (i < l.len && l.p[i] == ' ') {
        i++;
        if (i > 3u) {
            return 0;
        }
    }
    hstart = i;
    while (i < l.len && l.p[i] == '#') {
        i++;
    }
    hcount = i - hstart;
    if (hcount < 1u || hcount > 6u) {
        return 0;
    }
    if (i < l.len && l.p[i] != ' ' && l.p[i] != '\t') {
        return 0;
    }
    while (i < l.len && (l.p[i] == ' ' || l.p[i] == '\t')) {
        i++;
    }
    end = l.len;
    while (end > i && (l.p[end - 1u] == ' ' || l.p[end - 1u] == '\t')) {
        end--;
    }
    hs = end;
    while (hs > i && l.p[hs - 1u] == '#') {
        hs--;
    }
    if (hs < end) {
        if (hs == i || l.p[hs - 1u] == ' ' || l.p[hs - 1u] == '\t') {
            end = hs;
            while (end > i && (l.p[end - 1u] == ' ' || l.p[end - 1u] == '\t')) {
                end--;
            }
        }
    }
    *level = (int)hcount;
    content->p = l.p + i;
    content->len = end > i ? end - i : 0;
    return 1;
}

static int setext_underline(MdLine l, int *level)
{
    size_t i = 0;
    size_t start;
    char c;

    while (i < l.len && l.p[i] == ' ') {
        i++;
        if (i > 3u) {
            return 0;
        }
    }
    if (i >= l.len) {
        return 0;
    }
    c = l.p[i];
    if (c != '=' && c != '-') {
        return 0;
    }
    start = i;
    while (i < l.len && l.p[i] == c) {
        i++;
    }
    if (i == start) {
        return 0;
    }
    while (i < l.len && (l.p[i] == ' ' || l.p[i] == '\t')) {
        i++;
    }
    if (i != l.len) {
        return 0;
    }
    *level = (c == '=') ? 1 : 2;
    return 1;
}

static int is_thematic_break(MdLine l)
{
    size_t i = 0;
    size_t count = 0;
    char c;

    while (i < l.len && l.p[i] == ' ') {
        i++;
        if (i > 3u) {
            return 0;
        }
    }
    if (i >= l.len) {
        return 0;
    }
    c = l.p[i];
    if (c != '-' && c != '*' && c != '_') {
        return 0;
    }
    while (i < l.len) {
        char d = l.p[i];
        if (d == c) {
            count++;
        } else if (d != ' ' && d != '\t') {
            return 0;
        }
        i++;
    }
    return count >= 3u;
}

typedef struct {
    char ch;
    int len;
    int indent;
    MdLine info;
} FenceInfo;

static int fence_open(MdLine l, FenceInfo *f)
{
    size_t i = 0;
    size_t st;
    size_t n;
    char c;
    size_t a;

    while (i < l.len && l.p[i] == ' ') {
        i++;
        if (i > 3u) {
            return 0;
        }
    }
    if (i >= l.len) {
        return 0;
    }
    c = l.p[i];
    if (c != '`' && c != '~') {
        return 0;
    }
    st = i;
    while (i < l.len && l.p[i] == c) {
        i++;
    }
    n = i - st;
    if (n < 3u) {
        return 0;
    }
    if (c == '`') {
        size_t k;
        for (k = i; k < l.len; k++) {
            if (l.p[k] == '`') {
                return 0;
            }
        }
    }
    a = i;
    while (a < l.len && (l.p[a] == ' ' || l.p[a] == '\t')) {
        a++;
    }
    f->ch = c;
    f->len = (int)n;
    f->indent = (int)st;
    f->info.p = l.p + a;
    f->info.len = l.len - a;
    return 1;
}

static int fence_close(MdLine l, char ch, int len)
{
    size_t i = 0;
    size_t st;
    size_t n;

    while (i < l.len && l.p[i] == ' ') {
        i++;
        if (i > 3u) {
            return 0;
        }
    }
    st = i;
    while (i < l.len && l.p[i] == ch) {
        i++;
    }
    n = i - st;
    if (n < (size_t)len) {
        return 0;
    }
    while (i < l.len && (l.p[i] == ' ' || l.p[i] == '\t')) {
        i++;
    }
    return i == l.len;
}

static int blockquote_prefix(MdLine l, MdLine *out)
{
    size_t i = 0;

    while (i < l.len && l.p[i] == ' ') {
        i++;
        if (i > 3u) {
            return 0;
        }
    }
    if (i >= l.len || l.p[i] != '>') {
        return 0;
    }
    i++;
    if (i < l.len && (l.p[i] == ' ' || l.p[i] == '\t')) {
        i++;
    }
    out->p = l.p + i;
    out->len = l.len - i;
    return 1;
}

typedef struct {
    int ordered;
    int start;
    int indent;
    int marker_width;
    int content_indent;
    size_t content_start;
    char delim;
} ListMarker;

static int parse_list_marker(MdLine l, ListMarker *m)
{
    size_t i = 0;
    size_t ind;
    char c;

    while (i < l.len && l.p[i] == ' ') {
        i++;
        if (i > 3u) {
            return 0;
        }
    }
    ind = i;
    if (i >= l.len) {
        return 0;
    }
    c = l.p[i];
    if (c == '-' || c == '*' || c == '+') {
        size_t p;
        size_t s = 0;
        if (i + 1u < l.len && l.p[i + 1u] != ' ' && l.p[i + 1u] != '\t') {
            return 0;
        }
        m->ordered = 0;
        m->start = 1;
        m->delim = c;
        m->indent = (int)ind;
        m->marker_width = 1;
        p = i + 1u;
        while (p + s < l.len && (l.p[p + s] == ' ' || l.p[p + s] == '\t')) {
            s++;
        }
        if (p + s >= l.len) {
            m->content_indent = (int)(ind + 2u);
            m->content_start = l.len;
        } else if (s <= 4u) {
            m->content_indent = (int)(ind + 1u + s);
            m->content_start = p + s;
        } else {
            m->content_indent = (int)(ind + 2u);
            m->content_start = p + 1u;
        }
        return 1;
    }
    if (c >= '0' && c <= '9') {
        size_t ds = i;
        size_t digits;
        size_t p;
        size_t s = 0;
        int val = 0;
        size_t k;
        while (ds < l.len && l.p[ds] >= '0' && l.p[ds] <= '9') {
            ds++;
        }
        digits = ds - i;
        if (digits == 0 || digits > 9u) {
            return 0;
        }
        if (ds >= l.len || (l.p[ds] != '.' && l.p[ds] != ')')) {
            return 0;
        }
        if (ds + 1u < l.len && l.p[ds + 1u] != ' ' && l.p[ds + 1u] != '\t') {
            return 0;
        }
        for (k = i; k < ds; k++) {
            int d = (int)(l.p[k] - '0');
            if (val > (INT_MAX - d) / 10) {
                val = INT_MAX;
            } else {
                val = val * 10 + d;
            }
        }
        m->ordered = 1;
        m->start = val;
        m->delim = l.p[ds];
        m->indent = (int)ind;
        m->marker_width = (int)(digits + 1u);
        p = ds + 1u;
        while (p + s < l.len && (l.p[p + s] == ' ' || l.p[p + s] == '\t')) {
            s++;
        }
        if (p + s >= l.len) {
            m->content_indent = (int)(ind + digits + 1u + 1u);
            m->content_start = l.len;
        } else if (s <= 4u) {
            m->content_indent = (int)(ind + digits + 1u + s);
            m->content_start = p + s;
        } else {
            m->content_indent = (int)(ind + digits + 1u + 1u);
            m->content_start = p + 1u;
        }
        return 1;
    }
    return 0;
}

static int same_list_type(const ListMarker *a, const ListMarker *b)
{
    return a->ordered == b->ordered && a->delim == b->delim;
}

/* Detect a GFM task list marker at the start of an item's content.
 * Returns the number of bytes to skip (0 if none). */
static size_t task_marker_skip(const char *p, size_t len, int *task)
{
    if (len >= 3u && p[0] == '[' && p[2] == ']' &&
        (p[1] == ' ' || p[1] == 'x' || p[1] == 'X') &&
        (len == 3u || p[3] == ' ' || p[3] == '\t')) {
        size_t a = 3u;
        *task = (p[1] == ' ') ? 0 : 1;
        if (a < len && (p[a] == ' ' || p[a] == '\t')) {
            a++;
        }
        return a;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Tables                                                             */
/* ------------------------------------------------------------------ */

static int has_unescaped_pipe(MdLine l)
{
    size_t i;
    for (i = 0; i < l.len; i++) {
        if (l.p[i] == '|' && !backslashes_odd_before(l.p, 0, i)) {
            return 1;
        }
    }
    return 0;
}

/* Split a table row on unescaped pipes, trimming cells.  Escaped pipes are
 * left in the cell text; the inline parser turns "\\|" into "|". */
static int split_table_cells(MdLine line, LineVec *cells)
{
    const char *p = line.p;
    size_t a = 0;
    size_t b = line.len;
    size_t s;
    size_t e;
    size_t cur;
    size_t j;

    while (a < b && (p[a] == ' ' || p[a] == '\t')) {
        a++;
    }
    while (b > a && (p[b - 1u] == ' ' || p[b - 1u] == '\t')) {
        b--;
    }
    s = a;
    e = b;
    if (s < e && p[s] == '|') {
        s++;
    }
    if (e > s && p[e - 1u] == '|' && !backslashes_odd_before(p, s, e - 1u)) {
        e--;
    }
    cur = s;
    for (j = s; j <= e; j++) {
        if (j == e || (p[j] == '|' && !backslashes_odd_before(p, s, j))) {
            size_t cs = cur;
            size_t ce = j;
            while (cs < ce && (p[cs] == ' ' || p[cs] == '\t')) {
                cs++;
            }
            while (ce > cs && (p[ce - 1u] == ' ' || p[ce - 1u] == '\t')) {
                ce--;
            }
            if (!lv_push(cells, (MdLine){p + cs, ce - cs})) {
                return 0;
            }
            cur = j + 1u;
        }
    }
    return 1;
}

static int delimiter_align(MdLine cell, MdAlign *align)
{
    size_t i = 0;
    size_t dashes = 0;
    int left = 0;
    int right = 0;

    if (cell.len == 0) {
        return 0;
    }
    if (cell.p[0] == ':') {
        left = 1;
        i++;
    }
    while (i < cell.len && cell.p[i] == '-') {
        dashes++;
        i++;
    }
    if (dashes == 0) {
        return 0;
    }
    if (i < cell.len && cell.p[i] == ':') {
        right = 1;
        i++;
    }
    if (i != cell.len) {
        return 0;
    }
    if (left && right) {
        *align = MD_ALIGN_CENTER;
    } else if (right) {
        *align = MD_ALIGN_RIGHT;
    } else {
        *align = MD_ALIGN_LEFT;
    }
    return 1;
}

/* Check whether lines[i] is a table header followed by a delimiter row.
 * Returns 1 for a table, 0 otherwise, -1 on allocation failure. */
static int table_probe(Impl *im, const MdLine *lines, size_t n, size_t i)
{
    LineVec hcells;
    LineVec dcells;
    size_t k;
    int ok = 0;

    if (i + 1u >= n) {
        return 0;
    }
    if (line_indent(lines[i]) > 3u || line_indent(lines[i + 1u]) > 3u) {
        return 0;
    }
    if (!has_unescaped_pipe(lines[i]) || !has_unescaped_pipe(lines[i + 1u])) {
        return 0;
    }
    memset(&hcells, 0, sizeof(hcells));
    memset(&dcells, 0, sizeof(dcells));
    if (!split_table_cells(lines[i], &hcells) ||
        !split_table_cells(lines[i + 1u], &dcells)) {
        im->error = 1;
        lv_free(&hcells);
        lv_free(&dcells);
        return -1;
    }
    if (hcells.n > 0 && hcells.n == dcells.n) {
        ok = 1;
        for (k = 0; k < dcells.n; k++) {
            MdAlign al;
            if (!delimiter_align(dcells.v[k], &al)) {
                ok = 0;
                break;
            }
        }
    }
    lv_free(&hcells);
    lv_free(&dcells);
    return ok;
}

/* Does a new block start at lines[i]?  Used to let paragraphs be
 * interrupted.  Indented code and reference definitions do not interrupt
 * a paragraph. */
static int line_starts_block(const MdLine *lines, size_t n, size_t i)
{
    MdLine l = lines[i];
    int level;
    MdLine content;
    FenceInfo f;
    ListMarker m;
    MdLine q;

    if (atx_heading(l, &level, &content)) {
        return 1;
    }
    if (fence_open(l, &f)) {
        return 1;
    }
    if (is_thematic_break(l)) {
        return 1;
    }
    if (blockquote_prefix(l, &q)) {
        return 1;
    }
    if (parse_list_marker(l, &m)) {
        return 1;
    }
    (void)n;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Parsing scopes                                                     */
/* ------------------------------------------------------------------ */

static int parse_scope(Impl *im, const MdLine *lines, size_t n,
                       MdBlock *parent, int depth);
static int parse_list(Impl *im, const MdLine *lines, size_t n, size_t *ip,
                      MdBlock **out, int depth);

/* Collect a paragraph beginning at *ip.  In normal mode the run ends at a
 * blank line, a setext underline (returned via *heading_level), a table
 * header, or a block that may interrupt a paragraph. */
static int collect_paragraph(Impl *im, const MdLine *lines, size_t n,
                             size_t *ip, int *heading_level, Buf *out,
                             int flat)
{
    size_t i = *ip;
    int first = 1;

    *heading_level = 0;
    while (i < n) {
        MdLine l;
        int lvl;

        if (line_is_blank(lines[i])) {
            break;
        }
        if (!first) {
            if (!flat) {
                if (setext_underline(lines[i], &lvl)) {
                    *heading_level = lvl;
                    i++;
                    break;
                }
                if (table_probe(im, lines, n, i) != 0) {
                    if (im->error) {
                        return 0;
                    }
                    break;
                }
                if (line_starts_block(lines, n, i)) {
                    break;
                }
            }
        }
        l = line_ltrim(lines[i]);
        if (!first) {
            buf_append_c(out, '\n');
        }
        buf_append_n(out, l.p, l.len);
        first = 0;
        i++;
    }
    if (out->failed) {
        im->error = 1;
        return 0;
    }
    *ip = i;
    return 1;
}

static int parse_list(Impl *im, const MdLine *lines, size_t n, size_t *ip,
                      MdBlock **out, int depth)
{
    size_t i = *ip;
    ListMarker first;
    MdBlock *list;
    MdBlock **item_tail;
    int loose = 0;
    int end_list = 0;

    if (!parse_list_marker(lines[i], &first)) {
        return 0;
    }
    list = new_block(im, MD_BLOCK_LIST);
    if (list == NULL) {
        return 0;
    }
    list->ordered = first.ordered;
    list->start = first.ordered ? first.start : 1;
    list->tight = 1;
    item_tail = &list->children;

    while (i < n && !end_list) {
        ListMarker m;
        LineVec item_lines;
        MdBlock *item;
        const char *cp;
        size_t clen;
        int task = -1;
        size_t skip;
        int content_seen;
        size_t j;
        int blank_run = 0;

        if (!parse_list_marker(lines[i], &m) || !same_list_type(&m, &first)) {
            break;
        }
        memset(&item_lines, 0, sizeof(item_lines));
        cp = lines[i].p + m.content_start;
        clen = lines[i].len - m.content_start;
        skip = task_marker_skip(cp, clen, &task);
        if (skip > 0) {
            cp += skip;
            clen -= skip;
        } else {
            task = -1;
        }
        content_seen = !line_is_blank((MdLine){cp, clen});
        if (!lv_push(&item_lines, (MdLine){cp, clen})) {
            im->error = 1;
            lv_free(&item_lines);
            return 0;
        }
        j = i + 1u;
        while (j < n) {
            MdLine l = lines[j];
            size_t ind;

            if (line_is_blank(l)) {
                blank_run++;
                j++;
                continue;
            }
            ind = line_indent(l);
            if (ind >= (size_t)m.content_indent) {
                int k;
                if (blank_run > 0 && content_seen) {
                    loose = 1;
                }
                for (k = 0; k < blank_run; k++) {
                    if (!lv_push(&item_lines, (MdLine){"", 0})) {
                        im->error = 1;
                        lv_free(&item_lines);
                        return 0;
                    }
                }
                blank_run = 0;
                {
                    MdLine cl = line_slice(l, (size_t)m.content_indent, l.len);
                    if (!lv_push(&item_lines, cl)) {
                        im->error = 1;
                        lv_free(&item_lines);
                        return 0;
                    }
                    if (!line_is_blank(cl)) {
                        content_seen = 1;
                    }
                }
                j++;
                continue;
            }
            {
                ListMarker nm;
                if (parse_list_marker(l, &nm) && same_list_type(&nm, &first)) {
                    if (blank_run > 0) {
                        loose = 1;
                    }
                    break;
                }
            }
            end_list = 1;
            break;
        }
        item = new_block(im, MD_BLOCK_LIST_ITEM);
        if (item == NULL) {
            lv_free(&item_lines);
            return 0;
        }
        item->task = task;
        if (parse_scope(im, item_lines.v, item_lines.n, item, depth + 1) != 0) {
            lv_free(&item_lines);
            return -1;
        }
        lv_free(&item_lines);
        item_tail = block_append(item_tail, item);
        i = j;
    }
    list->tight = !loose;
    *out = list;
    *ip = i;
    return 1;
}

static int parse_table(Impl *im, const MdLine *lines, size_t n, size_t *ip,
                       MdBlock **out)
{
    size_t i = *ip;
    LineVec hcells;
    LineVec dcells;
    MdBlock *b;
    MdTable *t;
    size_t ncols;
    size_t nrows = 0;
    size_t j;
    size_t r;
    size_t c;
    size_t total;
    int rc = 0;

    memset(&hcells, 0, sizeof(hcells));
    memset(&dcells, 0, sizeof(dcells));
    if (!split_table_cells(lines[i], &hcells) ||
        !split_table_cells(lines[i + 1u], &dcells)) {
        im->error = 1;
        goto done;
    }
    ncols = hcells.n;
    if (ncols == 0 || ncols != dcells.n || ncols > (size_t)INT_MAX) {
        goto done;
    }
    j = i + 2u;
    while (j < n && !line_is_blank(lines[j]) && has_unescaped_pipe(lines[j])) {
        nrows++;
        j++;
    }
    if (nrows > (size_t)INT_MAX) {
        goto done;
    }
    b = new_block(im, MD_BLOCK_TABLE);
    if (b == NULL) {
        goto done;
    }
    t = (MdTable *)arena_alloc(im, sizeof(MdTable));
    if (t == NULL) {
        goto done;
    }
    t->ncols = (int)ncols;
    t->nrows = (int)nrows;
    t->align = (MdAlign *)arena_alloc(im, ncols * sizeof(MdAlign));
    total = (nrows + 1u) * ncols;
    if ((nrows + 1u) > ((size_t)-1) / ncols) {
        im->error = 1;
        goto done;
    }
    t->cells = (MdTableCell *)arena_alloc(im, total * sizeof(MdTableCell));
    if (t->align == NULL || t->cells == NULL) {
        goto done;
    }
    for (c = 0; c < ncols; c++) {
        MdAlign al = MD_ALIGN_LEFT;
        (void)delimiter_align(dcells.v[c], &al);
        t->align[c] = al;
    }
    for (r = 0; r <= nrows; r++) {
        for (c = 0; c < ncols; c++) {
            t->cells[r * ncols + c].align = t->align[c];
        }
    }
    for (c = 0; c < ncols; c++) {
        MdLine cell = hcells.v[c];
        if (cell.len > 0) {
            if (!add_pending_source(im, &t->cells[c].inlines, cell.p, cell.len, NULL)) {
                goto done;
            }
        }
    }
    for (r = 1; r <= nrows; r++) {
        LineVec rcells;
        memset(&rcells, 0, sizeof(rcells));
        if (!split_table_cells(lines[i + 1u + r], &rcells)) {
            im->error = 1;
            lv_free(&rcells);
            goto done;
        }
        for (c = 0; c < ncols && c < rcells.n; c++) {
            MdLine cell = rcells.v[c];
            if (cell.len > 0) {
                if (!add_pending_source(im, &t->cells[r * ncols + c].inlines,
                                        cell.p, cell.len, NULL)) {
                    lv_free(&rcells);
                    goto done;
                }
            }
        }
        lv_free(&rcells);
    }
    b->table = t;
    *out = b;
    *ip = j;
    rc = 1;

done:
    lv_free(&hcells);
    lv_free(&dcells);
    return rc;
}

static int parse_scope(Impl *im, const MdLine *lines, size_t n,
                       MdBlock *parent, int depth)
{
    MdBlock **tail = &parent->children;
    size_t i = 0;

    while (i < n) {
        MdLine l;
        int level;
        MdLine content;
        FenceInfo f;
        MdLine q;
        ListMarker lm;
        MdBlock *b;
        int used;

        if (line_is_blank(lines[i])) {
            i++;
            continue;
        }

        /* Depth limit: stop descending and treat the remainder as plain
         * paragraph text (markers stay literal). */
        if (depth >= MD_MAX_BLOCK_DEPTH) {
            int hlvl;
            Buf pb;
            buf_init(&pb);
            if (!collect_paragraph(im, lines, n, &i, &hlvl, &pb, 1)) {
                buf_free(&pb);
                return -1;
            }
            b = new_block(im, MD_BLOCK_PARAGRAPH);
            if (b == NULL) {
                buf_free(&pb);
                return -1;
            }
            if (!add_pending_source(im, &b->inlines,
                                    pb.len > 0 ? pb.s : NULL, pb.len, NULL)) {
                buf_free(&pb);
                return -1;
            }
            buf_free(&pb);
            tail = block_append(tail, b);
            continue;
        }

        used = try_refdef(im, lines, n, i);
        if (im->error) {
            return -1;
        }
        if (used > 0) {
            i += (size_t)used;
            continue;
        }

        l = lines[i];

        if (atx_heading(l, &level, &content)) {
            b = new_block(im, MD_BLOCK_HEADING);
            if (b == NULL) {
                return -1;
            }
            b->level = level;
            if (!add_pending_source(im, &b->inlines,
                                    content.len > 0 ? content.p : NULL,
                                    content.len, b)) {
                return -1;
            }
            tail = block_append(tail, b);
            i++;
            continue;
        }

        if (fence_open(l, &f)) {
            Buf cb;
            int first = 1;
            int closed = 0;
            MdLine info_line;
            MdLine info_word;

            buf_init(&cb);
            i++;
            while (i < n) {
                MdLine cl;
                if (fence_close(lines[i], f.ch, f.len)) {
                    closed = 1;
                    i++;
                    break;
                }
                cl = line_drop_spaces(lines[i], (size_t)f.indent);
                if (!first) {
                    buf_append_c(&cb, '\n');
                }
                buf_append_n(&cb, cl.p, cl.len);
                first = 0;
                i++;
            }
            (void)closed;
            if (cb.failed) {
                im->error = 1;
                buf_free(&cb);
                return -1;
            }
            b = new_block(im, MD_BLOCK_CODE);
            if (b == NULL) {
                buf_free(&cb);
                return -1;
            }
            b->text = arena_strndup(im, cb.len > 0 ? cb.s : "", cb.len);
            buf_free(&cb);
            if (b->text == NULL) {
                return -1;
            }
            info_line = line_trim(f.info);
            info_word = info_line;
            {
                size_t k = 0;
                while (k < info_line.len && info_line.p[k] != ' ' && info_line.p[k] != '\t') {
                    k++;
                }
                info_word.len = k;
            }
            b->info = NULL;
            if (info_word.len > 0) {
                b->info = arena_strndup(im, info_word.p, info_word.len);
                if (b->info == NULL) {
                    return -1;
                }
            }
            tail = block_append(tail, b);
            continue;
        }

        if (is_thematic_break(l)) {
            b = new_block(im, MD_BLOCK_HR);
            if (b == NULL) {
                return -1;
            }
            tail = block_append(tail, b);
            i++;
            continue;
        }

        if (blockquote_prefix(l, &q)) {
            LineVec qlines;
            memset(&qlines, 0, sizeof(qlines));
            while (i < n) {
                MdLine out;
                if (!blockquote_prefix(lines[i], &out)) {
                    break;
                }
                if (!lv_push(&qlines, out)) {
                    im->error = 1;
                    lv_free(&qlines);
                    return -1;
                }
                i++;
            }
            b = new_block(im, MD_BLOCK_QUOTE);
            if (b == NULL) {
                lv_free(&qlines);
                return -1;
            }
            if (parse_scope(im, qlines.v, qlines.n, b, depth + 1) != 0) {
                lv_free(&qlines);
                return -1;
            }
            lv_free(&qlines);
            tail = block_append(tail, b);
            continue;
        }

        if (parse_list_marker(l, &lm)) {
            b = NULL;
            if (parse_list(im, lines, n, &i, &b, depth) != 1) {
                return -1;
            }
            tail = block_append(tail, b);
            continue;
        }

        if (line_indent(l) >= 4u) {
            Buf cb;
            int first = 1;

            buf_init(&cb);
            while (i < n) {
                if (line_is_blank(lines[i])) {
                    if (!first) {
                        buf_append_c(&cb, '\n');
                    }
                    i++;
                    continue;
                }
                if (line_indent(lines[i]) < 4u) {
                    break;
                }
                if (!first) {
                    buf_append_c(&cb, '\n');
                }
                {
                    MdLine cl = line_slice(lines[i], 4u, lines[i].len);
                    buf_append_n(&cb, cl.p, cl.len);
                }
                first = 0;
                i++;
            }
            while (cb.len > 0 && cb.s[cb.len - 1u] == '\n') {
                cb.len--;
            }
            if (cb.s != NULL) {
                cb.s[cb.len] = '\0';
            }
            if (cb.failed) {
                im->error = 1;
                buf_free(&cb);
                return -1;
            }
            b = new_block(im, MD_BLOCK_CODE);
            if (b == NULL) {
                buf_free(&cb);
                return -1;
            }
            b->text = arena_strndup(im, cb.len > 0 ? cb.s : "", cb.len);
            buf_free(&cb);
            if (b->text == NULL) {
                return -1;
            }
            b->info = NULL;
            tail = block_append(tail, b);
            continue;
        }

        if (i + 1u < n) {
            int probe = table_probe(im, lines, n, i);
            if (probe < 0) {
                return -1;
            }
            if (probe == 1) {
                b = NULL;
                if (parse_table(im, lines, n, &i, &b) != 1) {
                    return -1;
                }
                tail = block_append(tail, b);
                continue;
            }
        }

        {
            Buf pb;
            int hlvl;
            buf_init(&pb);
            if (!collect_paragraph(im, lines, n, &i, &hlvl, &pb, 0)) {
                buf_free(&pb);
                return -1;
            }
            if (hlvl != 0) {
                b = new_block(im, MD_BLOCK_HEADING);
                if (b == NULL) {
                    buf_free(&pb);
                    return -1;
                }
                b->level = hlvl;
                if (!add_pending_source(im, &b->inlines,
                                        pb.len > 0 ? pb.s : NULL, pb.len, b)) {
                    buf_free(&pb);
                    return -1;
                }
            } else {
                b = new_block(im, MD_BLOCK_PARAGRAPH);
                if (b == NULL) {
                    buf_free(&pb);
                    return -1;
                }
                if (!add_pending_source(im, &b->inlines,
                                        pb.len > 0 ? pb.s : NULL, pb.len, NULL)) {
                    buf_free(&pb);
                    return -1;
                }
            }
            buf_free(&pb);
            tail = block_append(tail, b);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Front matter and normalization                                     */
/* ------------------------------------------------------------------ */

static int yaml_delim(MdLine l, const char *s)
{
    size_t k;
    if (l.len < 3u || memcmp(l.p, s, 3u) != 0) {
        return 0;
    }
    for (k = 3u; k < l.len; k++) {
        if (l.p[k] != ' ' && l.p[k] != '\t') {
            return 0;
        }
    }
    return 1;
}

static void key_lower(Buf *out, MdLine l)
{
    size_t i;
    buf_clear(out);
    for (i = 0; i < l.len; i++) {
        buf_append_c(out, ascii_lower((unsigned char)l.p[i]));
    }
}

static void set_front_value(Impl *im, const char *key, Buf *keybuf, MdLine value)
{
    char *copy;
    MdLine v = line_trim(value);

    if (v.len >= 2u &&
        ((v.p[0] == '"' && v.p[v.len - 1u] == '"') ||
         (v.p[0] == '\'' && v.p[v.len - 1u] == '\''))) {
        v.p++;
        v.len -= 2u;
    }
    copy = arena_strndup(im, v.p, v.len);
    if (copy == NULL) {
        return;
    }
    if (keybuf->len == 5u && memcmp(keybuf->s, "title", 5u) == 0) {
        im->pub.title = copy;
    } else if (keybuf->len == 6u && memcmp(keybuf->s, "author", 6u) == 0) {
        im->pub.author = copy;
    } else if (keybuf->len == 4u && memcmp(keybuf->s, "date", 4u) == 0) {
        im->pub.date = copy;
    }
    (void)key;
}

/* Returns 1 and sets *skip when a complete YAML front matter block was
 * found.  An absent or unterminated block is left to normal Markdown
 * parsing. */
static int parse_front_matter(Impl *im, const LineVec *lv, size_t *skip)
{
    size_t close = MD_NONE;
    size_t k;
    Buf keybuf;

    if (lv->n == 0 || !yaml_delim(lv->v[0], "---")) {
        return 0;
    }
    for (k = 1u; k < lv->n; k++) {
        if (yaml_delim(lv->v[k], "---") || yaml_delim(lv->v[k], "...")) {
            close = k;
            break;
        }
    }
    if (close == MD_NONE) {
        return 0;
    }
    buf_init(&keybuf);
    for (k = 1u; k < close; k++) {
        MdLine l = lv->v[k];
        size_t c = 0;
        MdLine key;
        MdLine val;
        while (c < l.len && l.p[c] != ':') {
            c++;
        }
        if (c >= l.len) {
            continue;
        }
        key = line_trim((MdLine){l.p, c});
        val.p = l.p + c + 1u;
        val.len = l.len - (c + 1u);
        if (key.len == 0) {
            continue;
        }
        key_lower(&keybuf, key);
        if (keybuf.failed) {
            im->error = 1;
            break;
        }
        set_front_value(im, NULL, &keybuf, val);
        if (im->error) {
            break;
        }
    }
    buf_free(&keybuf);
    if (im->error) {
        return 0;
    }
    *skip = close + 1u;
    return 1;
}

static char *normalize_input(Impl *im, const char *src, size_t len, size_t *outlen)
{
    char *out;
    size_t i = 0;
    size_t o = 0;
    size_t col = 0;

    if (len > (((size_t)-1) - 1u) / 4u) {
        im->error = 1;
        return NULL;
    }
    out = (char *)arena_alloc(im, len * 4u + 1u);
    if (out == NULL) {
        return NULL;
    }
    if (len >= 3u && (unsigned char)src[0] == 0xEFu &&
        (unsigned char)src[1] == 0xBBu && (unsigned char)src[2] == 0xBFu) {
        i = 3u;
    }
    for (; i < len; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '\r') {
            if (i + 1u < len && src[i + 1u] == '\n') {
                i++;
            }
            out[o++] = '\n';
            col = 0;
        } else if (c == '\n') {
            out[o++] = '\n';
            col = 0;
        } else if (c == '\t') {
            size_t n = 4u - (col % 4u);
            size_t k;
            for (k = 0; k < n; k++) {
                out[o++] = ' ';
            }
            col += n;
        } else if (c == 0) {
            /* Skip NUL bytes so C-string functions remain valid. */
        } else {
            out[o++] = (char)c;
            if ((c & 0xC0u) != 0x80u) {
                col++;  /* per character, not UTF-8 byte */
            }
        }
    }
    out[o] = '\0';
    *outlen = o;
    return out;
}

static int build_lines(const char *text, size_t len, LineVec *lv)
{
    size_t pos = 0;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && text[pos] != '\n') {
            pos++;
        }
        if (!lv_push(lv, (MdLine){text + start, pos - start})) {
            return 0;
        }
        if (pos < len && text[pos] == '\n') {
            pos++;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Public API: lifetime                                               */
/* ------------------------------------------------------------------ */

static void impl_free_temps(Impl *im)
{
    refvec_free(&im->refs);
    pendingvec_free(&im->pending);
    slugset_free(&im->slugs);
}

void md_free(MdDoc *doc)
{
    Impl *im;
    if (doc == NULL) {
        return;
    }
    im = (Impl *)doc;
    impl_free_temps(im);
    arena_free(&im->arena);
    free(im);
}

/* ------------------------------------------------------------------ */
/* Inline parser (implemented below)                                  */
/* ------------------------------------------------------------------ */

static MdInline *parse_inlines(Impl *im, const char *s, size_t len,
                               int depth, int allow_links, int *height_out);
static char *make_anchor(Impl *im, const MdInline *in);

/* ------------------------------------------------------------------ */
/* md_parse                                                           */
/* ------------------------------------------------------------------ */

MdDoc *md_parse(const char *src, size_t len)
{
    Impl *im;
    char *norm;
    size_t normlen = 0;
    LineVec lines;
    MdBlock *root;
    size_t skip = 0;
    size_t k;

    im = (Impl *)calloc(1u, sizeof(Impl));
    if (im == NULL) {
        return NULL;
    }
    arena_init(&im->arena);
    if (src == NULL) {
        len = 0;
    }
    norm = normalize_input(im, src != NULL ? src : "", len, &normlen);
    if (norm == NULL) {
        md_free(&im->pub);
        return NULL;
    }
    memset(&lines, 0, sizeof(lines));
    if (!build_lines(norm, normlen, &lines)) {
        im->error = 1;
        lv_free(&lines);
        md_free(&im->pub);
        return NULL;
    }
    (void)parse_front_matter(im, &lines, &skip);
    if (im->error) {
        lv_free(&lines);
        md_free(&im->pub);
        return NULL;
    }
    root = new_block(im, MD_BLOCK_DOCUMENT);
    if (root == NULL) {
        lv_free(&lines);
        md_free(&im->pub);
        return NULL;
    }
    im->pub.blocks = root;

    if (skip <= lines.n) {
        if (parse_scope(im, lines.v + skip, lines.n - skip, root, 0) != 0) {
            lv_free(&lines);
            md_free(&im->pub);
            return NULL;
        }
    }
    lv_free(&lines);

    for (k = 0; k < im->pending.n; k++) {
        MdPending *p = &im->pending.v[k];
        if (p->len > 0 && p->src != NULL) {
            *p->out = parse_inlines(im, p->src, p->len, 0, 1, NULL);
        } else {
            *p->out = NULL;
        }
        if (im->error) {
            md_free(&im->pub);
            return NULL;
        }
        if (p->heading != NULL) {
            p->heading->anchor = make_anchor(im, p->heading->inlines);
            if (im->error) {
                md_free(&im->pub);
                return NULL;
            }
        }
    }
    impl_free_temps(im);
    return &im->pub;
}

/* ================================================================== */
/* Inline parser                                                      */
/* ================================================================== */

typedef struct INode {
    MdInline *inl;
    struct INode *prev;
    struct INode *next;
    int height;
} INode;

typedef struct Delim {
    struct Delim *prev;
    struct Delim *next;
    INode *node;
    char c;
    size_t len;
    int can_open;
    int can_close;
} Delim;

typedef struct {
    INode *head;
    INode *tail;
    Delim *first;
    Delim *last;
} InlineBuilder;

static MdInline *new_inline_node(Impl *im, MdInlineKind kind)
{
    MdInline *inl = (MdInline *)arena_alloc(im, sizeof(MdInline));
    if (inl == NULL) {
        return NULL;
    }
    inl->kind = kind;
    return inl;
}

static INode *new_inode_wrap(Impl *im, MdInline *inl, int height)
{
    INode *n = (INode *)arena_alloc(im, sizeof(INode));
    if (n == NULL) {
        return NULL;
    }
    n->inl = inl;
    n->height = height;
    return n;
}

static void ib_append(InlineBuilder *b, INode *n)
{
    n->prev = b->tail;
    n->next = NULL;
    if (b->tail != NULL) {
        b->tail->next = n;
    } else {
        b->head = n;
    }
    b->tail = n;
}

static void ib_unlink(InlineBuilder *b, INode *n)
{
    if (n->prev != NULL) {
        n->prev->next = n->next;
    } else {
        b->head = n->next;
    }
    if (n->next != NULL) {
        n->next->prev = n->prev;
    } else {
        b->tail = n->prev;
    }
    n->prev = NULL;
    n->next = NULL;
}

static void delim_remove(InlineBuilder *b, Delim *d)
{
    if (d->prev != NULL) {
        d->prev->next = d->next;
    } else {
        b->first = d->next;
    }
    if (d->next != NULL) {
        d->next->prev = d->prev;
    } else {
        b->last = d->prev;
    }
    d->prev = NULL;
    d->next = NULL;
}

static int flush_text_buf(Impl *im, InlineBuilder *b, Buf *buf)
{
    char *copy;
    MdInline *inl;
    INode *n;

    if (buf->failed) {
        im->error = 1;
        return 0;
    }
    if (buf->len == 0) {
        return 1;
    }
    copy = arena_strndup(im, buf->s != NULL ? buf->s : "", buf->len);
    if (copy == NULL) {
        return 0;
    }
    inl = new_inline_node(im, MD_IN_TEXT);
    if (inl == NULL) {
        return 0;
    }
    inl->text = copy;
    n = new_inode_wrap(im, inl, 0);
    if (n == NULL) {
        return 0;
    }
    ib_append(b, n);
    buf->len = 0;
    if (buf->s != NULL) {
        buf->s[0] = '\0';
    }
    return 1;
}

static int add_break_node(Impl *im, InlineBuilder *b)
{
    MdInline *inl = new_inline_node(im, MD_IN_BREAK);
    INode *n;
    if (inl == NULL) {
        return 0;
    }
    n = new_inode_wrap(im, inl, 0);
    if (n == NULL) {
        return 0;
    }
    ib_append(b, n);
    return 1;
}

static int add_code_node(Impl *im, InlineBuilder *b, const char *s, size_t len)
{
    char *copy = arena_strndup(im, s != NULL ? s : "", len);
    MdInline *inl;
    INode *n;
    if (copy == NULL) {
        return 0;
    }
    inl = new_inline_node(im, MD_IN_CODE);
    if (inl == NULL) {
        return 0;
    }
    inl->text = copy;
    n = new_inode_wrap(im, inl, 0);
    if (n == NULL) {
        return 0;
    }
    ib_append(b, n);
    return 1;
}

static int add_delim_node(Impl *im, InlineBuilder *b, char c, size_t len,
                          int can_open, int can_close)
{
    char *copy = (char *)arena_alloc(im, len + 1u);
    MdInline *inl;
    INode *n;
    Delim *d;
    size_t i;

    if (copy == NULL) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        copy[i] = c;
    }
    copy[len] = '\0';
    inl = new_inline_node(im, MD_IN_TEXT);
    if (inl == NULL) {
        return 0;
    }
    inl->text = copy;
    n = new_inode_wrap(im, inl, 0);
    if (n == NULL) {
        return 0;
    }
    ib_append(b, n);
    d = (Delim *)arena_alloc(im, sizeof(Delim));
    if (d == NULL) {
        return 0;
    }
    d->node = n;
    d->c = c;
    d->len = len;
    d->can_open = can_open;
    d->can_close = can_close;
    d->prev = b->last;
    d->next = NULL;
    if (b->last != NULL) {
        b->last->next = d;
    } else {
        b->first = d;
    }
    b->last = d;
    return 1;
}

/* ================================================================== */
/* Inline primitives                                                  */
/* ================================================================== */

static void utf8_put(Buf *b, uint32_t cp)
{
    if (cp == 0 || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
        cp = 0xFFFDu;
    }
    if (cp <= 0x7Fu) {
        buf_append_c(b, (char)cp);
    } else if (cp <= 0x7FFu) {
        buf_append_c(b, (char)(0xC0u | (cp >> 6)));
        buf_append_c(b, (char)(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        buf_append_c(b, (char)(0xE0u | (cp >> 12)));
        buf_append_c(b, (char)(0x80u | ((cp >> 6) & 0x3Fu)));
        buf_append_c(b, (char)(0x80u | (cp & 0x3Fu)));
    } else {
        buf_append_c(b, (char)(0xF0u | (cp >> 18)));
        buf_append_c(b, (char)(0x80u | ((cp >> 12) & 0x3Fu)));
        buf_append_c(b, (char)(0x80u | ((cp >> 6) & 0x3Fu)));
        buf_append_c(b, (char)(0x80u | (cp & 0x3Fu)));
    }
}

typedef struct {
    const char *name;
    uint32_t cp;
} Entity;

static const Entity md_entities[] = {
    {"AElig", 0xC6u}, {"Aacute", 0xC1u}, {"Acirc", 0xC2u}, {"Agrave", 0xC0u},
    {"Alpha", 0x391u}, {"Aring", 0xC5u}, {"Atilde", 0xC3u}, {"Auml", 0xC4u},
    {"Beta", 0x392u}, {"Ccedil", 0xC7u}, {"Chi", 0x3A7u}, {"Dagger", 0x2021u},
    {"Delta", 0x394u}, {"ETH", 0xD0u}, {"Eacute", 0xC9u}, {"Ecirc", 0xCAu},
    {"Egrave", 0xC8u}, {"Epsilon", 0x395u}, {"Eta", 0x397u}, {"Euml", 0xCBu},
    {"Gamma", 0x393u}, {"Iacute", 0xCDu}, {"Icirc", 0xCEu}, {"Igrave", 0xCCu},
    {"Iota", 0x399u}, {"Iuml", 0xCFu}, {"Kappa", 0x39Au}, {"Lambda", 0x39Bu},
    {"Mu", 0x39Cu}, {"Ntilde", 0xD1u}, {"Nu", 0x39Du}, {"OElig", 0x152u},
    {"Oacute", 0xD3u}, {"Ocirc", 0xD4u}, {"Ograve", 0xD2u}, {"Omega", 0x3A9u},
    {"Omicron", 0x39Fu}, {"Oslash", 0xD8u}, {"Otilde", 0xD5u}, {"Ouml", 0xD6u},
    {"Phi", 0x3A6u}, {"Pi", 0x3A0u}, {"Prime", 0x2033u}, {"Psi", 0x3A8u},
    {"Rho", 0x3A1u}, {"Scaron", 0x160u}, {"Sigma", 0x3A3u}, {"THORN", 0xDEu},
    {"Tau", 0x3A4u}, {"Theta", 0x398u}, {"Uacute", 0xDAu}, {"Ucirc", 0xDBu},
    {"Ugrave", 0xD9u}, {"Upsilon", 0x3A5u}, {"Uuml", 0xDCu}, {"Xi", 0x39Eu},
    {"Yacute", 0xDDu}, {"Yuml", 0x178u}, {"Zeta", 0x396u}, {"aacute", 0xE1u},
    {"acirc", 0xE2u}, {"acute", 0xB4u}, {"aelig", 0xE6u}, {"agrave", 0xE0u},
    {"alefsym", 0x2135u}, {"alpha", 0x3B1u}, {"amp", 0x26u}, {"and", 0x2227u},
    {"ang", 0x2220u}, {"apos", 0x27u}, {"aring", 0xE5u}, {"asymp", 0x2248u},
    {"atilde", 0xE3u}, {"auml", 0xE4u}, {"bdquo", 0x201Eu}, {"beta", 0x3B2u},
    {"brvbar", 0xA6u}, {"bull", 0x2022u}, {"cap", 0x2229u}, {"ccedil", 0xE7u},
    {"cedil", 0xB8u}, {"cent", 0xA2u}, {"chi", 0x3C7u}, {"circ", 0x2C6u},
    {"clubs", 0x2663u}, {"cong", 0x2245u}, {"copy", 0xA9u}, {"crarr", 0x21B5u},
    {"cup", 0x222Au}, {"curren", 0xA4u}, {"dArr", 0x21D3u}, {"dagger", 0x2020u},
    {"darr", 0x2193u}, {"deg", 0xB0u}, {"delta", 0x3B4u}, {"diams", 0x2666u},
    {"divide", 0xF7u}, {"eacute", 0xE9u}, {"ecirc", 0xEAu}, {"egrave", 0xE8u},
    {"empty", 0x2205u}, {"emsp", 0x2003u}, {"ensp", 0x2002u}, {"epsilon", 0x3B5u},
    {"equiv", 0x2261u}, {"eta", 0x3B7u}, {"eth", 0xF0u}, {"euml", 0xEBu},
    {"euro", 0x20ACu}, {"exist", 0x2203u}, {"fnof", 0x192u}, {"forall", 0x2200u},
    {"frac12", 0xBDu}, {"frac14", 0xBCu}, {"frac34", 0xBEu}, {"frasl", 0x2044u},
    {"gamma", 0x3B3u}, {"ge", 0x2265u}, {"gt", 0x3Eu}, {"hArr", 0x21D4u},
    {"harr", 0x2194u}, {"hearts", 0x2665u}, {"hellip", 0x2026u}, {"iacute", 0xEDu},
    {"icirc", 0xEEu}, {"iexcl", 0xA1u}, {"igrave", 0xECu}, {"image", 0x2111u},
    {"infin", 0x221Eu}, {"int", 0x222Bu}, {"iota", 0x3B9u}, {"iquest", 0xBFu},
    {"isin", 0x2208u}, {"iuml", 0xEFu}, {"kappa", 0x3BAu}, {"lArr", 0x21D0u},
    {"lambda", 0x3BBu}, {"lang", 0x2329u}, {"laquo", 0xABu}, {"larr", 0x2190u},
    {"lceil", 0x2308u}, {"ldquo", 0x201Cu}, {"le", 0x2264u}, {"lfloor", 0x230Au},
    {"lowast", 0x2217u}, {"loz", 0x25CAu}, {"lrm", 0x200Eu}, {"lsaquo", 0x2039u},
    {"lsquo", 0x2018u}, {"lt", 0x3Cu}, {"macr", 0xAFu}, {"mdash", 0x2014u},
    {"micro", 0xB5u}, {"middot", 0xB7u}, {"minus", 0x2212u}, {"mu", 0x3BCu},
    {"nabla", 0x2207u}, {"nbsp", 0xA0u}, {"ndash", 0x2013u}, {"ne", 0x2260u},
    {"ni", 0x220Bu}, {"not", 0xACu}, {"notin", 0x2209u}, {"nsub", 0x2284u},
    {"ntilde", 0xF1u}, {"nu", 0x3BDu}, {"oacute", 0xF3u}, {"ocirc", 0xF4u},
    {"oelig", 0x153u}, {"ograve", 0xF2u}, {"oline", 0x203Eu}, {"omega", 0x3C9u},
    {"omicron", 0x3BFu}, {"oplus", 0x2295u}, {"or", 0x2228u}, {"ordf", 0xAAu},
    {"ordm", 0xBAu}, {"oslash", 0xF8u}, {"otilde", 0xF5u}, {"otimes", 0x2297u},
    {"ouml", 0xF6u}, {"para", 0xB6u}, {"part", 0x2202u}, {"permil", 0x2030u},
    {"perp", 0x22A5u}, {"phi", 0x3C6u}, {"pi", 0x3C0u}, {"piv", 0x3D6u},
    {"plusmn", 0xB1u}, {"pound", 0xA3u}, {"prime", 0x2032u}, {"prod", 0x220Fu},
    {"prop", 0x221Du}, {"psi", 0x3C8u}, {"quot", 0x22u}, {"rArr", 0x21D2u},
    {"radic", 0x221Au}, {"rang", 0x232Au}, {"raquo", 0xBBu}, {"rarr", 0x2192u},
    {"rceil", 0x2309u}, {"rdquo", 0x201Du}, {"real", 0x211Cu}, {"reg", 0xAEu},
    {"rfloor", 0x230Bu}, {"rho", 0x3C1u}, {"rlm", 0x200Fu}, {"rsaquo", 0x203Au},
    {"rsquo", 0x2019u}, {"sbquo", 0x201Au}, {"scaron", 0x161u}, {"sdot", 0x22C5u},
    {"sect", 0xA7u}, {"shy", 0xADu}, {"sigma", 0x3C3u}, {"sigmaf", 0x3C2u},
    {"sim", 0x223Cu}, {"spades", 0x2660u}, {"sub", 0x2282u}, {"sube", 0x2286u},
    {"sum", 0x2211u}, {"sup", 0x2283u}, {"sup1", 0xB9u}, {"sup2", 0xB2u},
    {"sup3", 0xB3u}, {"supe", 0x2287u}, {"szlig", 0xDFu}, {"tau", 0x3C4u},
    {"there4", 0x2234u}, {"theta", 0x3B8u}, {"thetasym", 0x3D1u}, {"thinsp", 0x2009u},
    {"thorn", 0xFEu}, {"tilde", 0x2DCu}, {"times", 0xD7u}, {"trade", 0x2122u},
    {"uArr", 0x21D1u}, {"uacute", 0xFAu}, {"uarr", 0x2191u}, {"ucirc", 0xFBu},
    {"ugrave", 0xF9u}, {"uml", 0xA8u}, {"upsih", 0x3D2u}, {"upsilon", 0x3C5u},
    {"uuml", 0xFCu}, {"weierp", 0x2118u}, {"xi", 0x3BEu}, {"yacute", 0xFDu},
    {"yen", 0xA5u}, {"yuml", 0xFFu}, {"zeta", 0x3B6u}, {"zwj", 0x200Du},
    {"zwnj", 0x200Cu},
};

/* Decode an entity starting at s[pos] == '&'.  Appends the UTF-8 bytes to
 * out and returns 1 on success, with *consumed set to the source length. */
static int decode_entity(Buf *out, const char *s, size_t len, size_t pos,
                         size_t *consumed)
{
    size_t j = pos + 1u;

    if (j < len && s[j] == '#') {
        uint32_t base = 10u;
        uint64_t val = 0;
        int any = 0;
        j++;
        if (j < len && (s[j] == 'x' || s[j] == 'X')) {
            base = 16u;
            j++;
        }
        while (j < len) {
            unsigned char c = (unsigned char)s[j];
            unsigned d;
            if (c >= '0' && c <= '9') {
                d = (unsigned)(c - '0');
            } else if (base == 16u && c >= 'a' && c <= 'f') {
                d = (unsigned)(c - 'a' + 10);
            } else if (base == 16u && c >= 'A' && c <= 'F') {
                d = (unsigned)(c - 'A' + 10);
            } else {
                break;
            }
            any = 1;
            if (val <= 0x110000u) {
                val = val * base + d;
            }
            j++;
        }
        if (!any || j >= len || s[j] != ';') {
            return 0;
        }
        if (val > 0x10FFFFu) {
            val = 0xFFFDu;
        }
        utf8_put(out, (uint32_t)val);
        *consumed = j + 1u - pos;
        return 1;
    }

    {
        size_t start = j;
        size_t k;
        while (j < len && j - start < 32u) {
            unsigned char c = (unsigned char)s[j];
            if (!is_ascii_alnum(c)) {
                break;
            }
            j++;
        }
        if (j >= len || s[j] != ';' || j == start) {
            return 0;
        }
        for (k = 0; k < sizeof(md_entities) / sizeof(md_entities[0]); k++) {
            const char *name = md_entities[k].name;
            if (strlen(name) == j - start && memcmp(name, s + start, j - start) == 0) {
                utf8_put(out, md_entities[k].cp);
                *consumed = j + 1u - pos;
                return 1;
            }
        }
    }
    return 0;
}

static int is_email_local_char(unsigned char c)
{
    if (is_ascii_alnum(c)) {
        return 1;
    }
    switch (c) {
    case '.': case '!': case '#': case '$': case '%': case '&':
    case '\'': case '*': case '+': case '/': case '=': case '?':
    case '^': case '_': case '`': case '{': case '|': case '}':
    case '~': case '-':
        return 1;
    default:
        return 0;
    }
}

static int valid_email_autolink(const char *s, size_t n)
{
    size_t at = MD_NONE;
    size_t i;
    size_t lab_start;
    int dots = 0;

    for (i = 0; i < n; i++) {
        if (s[i] == '@') {
            if (at != MD_NONE) {
                return 0;
            }
            at = i;
        }
    }
    if (at == MD_NONE || at == 0 || at + 1u >= n) {
        return 0;
    }
    for (i = 0; i < at; i++) {
        if (!is_email_local_char((unsigned char)s[i])) {
            return 0;
        }
    }
    lab_start = at + 1u;
    for (i = at + 1u; i <= n; i++) {
        if (i == n || s[i] == '.') {
            size_t lab_len = i - lab_start;
            size_t k;
            if (lab_len == 0 || lab_len > 63u) {
                return 0;
            }
            if (s[lab_start] == '-' || s[i - 1u] == '-') {
                return 0;
            }
            for (k = lab_start; k < i; k++) {
                unsigned char c = (unsigned char)s[k];
                if (!(is_ascii_alnum(c) || c == '-')) {
                    return 0;
                }
            }
            if (i < n) {
                dots++;
                lab_start = i + 1u;
            }
        }
    }
    return dots >= 1;
}

static int valid_uri_autolink(const char *s, size_t n)
{
    size_t i;
    if (n < 3u || !is_ascii_alpha((unsigned char)s[0])) {
        return 0;
    }
    i = 1u;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (!(is_ascii_alnum(c) || c == '+' || c == '.' || c == '-')) {
            break;
        }
        i++;
    }
    if (i < 2u || i > 32u) {
        return 0;
    }
    if (i >= n || s[i] != ':') {
        return 0;
    }
    return i + 1u < n;
}

/* Recognise <...> autolinks.  Returns the index just past '>'. */
static int autolink_at(const char *s, size_t len, size_t i, size_t *end,
                       int *is_email)
{
    size_t j = i + 1u;
    while (j < len) {
        unsigned char c = (unsigned char)s[j];
        if (c == '>') {
            break;
        }
        if (c == '<' || c == '\n' || c == '\r' || c == ' ' || c == '\t' ||
            c < 0x20u || c == 0x7Fu) {
            return 0;
        }
        j++;
    }
    if (j >= len) {
        return 0;
    }
    {
        size_t n = j - (i + 1u);
        const char *c = s + i + 1u;
        if (n == 0) {
            return 0;
        }
        if (valid_uri_autolink(c, n)) {
            *end = j + 1u;
            *is_email = 0;
            return 1;
        }
        if (valid_email_autolink(c, n)) {
            *end = j + 1u;
            *is_email = 1;
            return 1;
        }
    }
    return 0;
}

/* Length of an inline HTML tag at s[0] == '<' (including '<' and '>'), or
 * 0 when this is not a tag.  Comments are handled separately. */
static size_t html_tag_len(const char *s, size_t len)
{
    size_t i = 1u;
    char quote = 0;

    if (len < 3u || s[0] != '<') {
        return 0;
    }
    if (s[i] == '!' || s[i] == '?') {
        if (s[i] == '!' && i + 7u < len && memcmp(s + i, "![CDATA[", 8u) == 0) {
            size_t j = i + 8u;
            while (j + 2u < len) {
                if (s[j] == ']' && s[j + 1u] == ']' && s[j + 2u] == '>') {
                    return j + 3u;
                }
                j++;
            }
            return 0;
        }
        {
            size_t j;
            for (j = i + 1u; j < len; j++) {
                if (s[j] == '>') {
                    return j + 1u;
                }
            }
            return 0;
        }
    }
    if (s[i] == '/') {
        i++;
    }
    if (i >= len || !is_ascii_alpha((unsigned char)s[i])) {
        return 0;
    }
    i++;
    while (i < len) {
        unsigned char c = (unsigned char)s[i];
        if (!(is_ascii_alnum(c) || c == '-')) {
            break;
        }
        i++;
    }
    if (i >= len) {
        return 0;
    }
    if (!(s[i] == '>' || s[i] == '/' || s[i] == ' ' || s[i] == '\t' || s[i] == '\n')) {
        return 0;
    }
    for (; i < len; i++) {
        char c = s[i];
        if (quote != 0) {
            if (c == quote) {
                quote = 0;
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
            continue;
        }
        if (c == '>') {
            return i + 1u;
        }
        if (c == '<') {
            return 0;
        }
    }
    return 0;
}

static int is_br_tag(const char *s, size_t len, size_t i, size_t *outlen)
{
    size_t j = i + 1u;
    if (j + 1u >= len) {
        return 0;
    }
    if (ascii_lower((unsigned char)s[j]) != 'b' ||
        ascii_lower((unsigned char)s[j + 1u]) != 'r') {
        return 0;
    }
    j += 2u;
    while (j < len && (s[j] == ' ' || s[j] == '\t' || s[j] == '\n')) {
        j++;
    }
    if (j < len && s[j] == '/') {
        j++;
    }
    while (j < len && (s[j] == ' ' || s[j] == '\t' || s[j] == '\n')) {
        j++;
    }
    if (j < len && s[j] == '>') {
        *outlen = j + 1u - i;
        return 1;
    }
    return 0;
}

/* Find a closing backtick run of exactly n backticks starting at from.
 * Returns 1 and the start index of that run. */
static int find_tick_close(const char *s, size_t len, size_t from, size_t n,
                           size_t *out)
{
    size_t j = from;
    while (j < len) {
        if (s[j] == '`') {
            size_t st = j;
            while (j < len && s[j] == '`') {
                j++;
            }
            if (j - st == n) {
                *out = st;
                return 1;
            }
        } else {
            j++;
        }
    }
    return 0;
}

/* Find the bracket matching s[lb] == '['; skips escapes and code spans. */
static int find_closing_bracket(const char *s, size_t len, size_t lb,
                                size_t *out)
{
    size_t j = lb;
    size_t depth = 0;
    while (j < len) {
        char c = s[j];
        if (c == '\\' && j + 1u < len && is_ascii_punct((unsigned char)s[j + 1u])) {
            j += 2u;
            continue;
        }
        if (c == '`') {
            size_t n = 0;
            size_t close = 0;
            while (j + n < len && s[j + n] == '`') {
                n++;
            }
            if (find_tick_close(s, len, j + n, n, &close)) {
                j = close + n;
            } else {
                j += n;
            }
            continue;
        }
        if (c == '[') {
            depth++;
        } else if (c == ']') {
            if (depth == 0) {
                return 0;
            }
            depth--;
            if (depth == 0) {
                *out = j;
                return 1;
            }
        }
        j++;
    }
    return 0;
}

/* ================================================================== */
/* Links and images                                                   */
/* ================================================================== */

/* Parse "(dest "title")" beginning at lp ('(').  Returns URL/title as
 * arena strings and the index just past ')'. */
static int parse_inline_destination(Impl *im, const char *s, size_t len,
                                    size_t lp, size_t *after, char **url_out,
                                    char **title_out)
{
    size_t k = lp + 1u;
    Buf dest;
    Buf title;
    int have_title = 0;
    int had_space = 0;
    char *u;
    char *t = NULL;

    buf_init(&dest);
    buf_init(&title);
    *url_out = NULL;
    *title_out = NULL;
    while (k < len && is_ascii_ws((unsigned char)s[k])) {
        k++;
    }
    if (k < len && s[k] == ')') {
        k++;
    } else {
        if (k >= len || !parse_dest_buf(s, len, &k, &dest)) {
            buf_free(&dest);
            buf_free(&title);
            return 0;
        }
        while (k < len && is_ascii_ws((unsigned char)s[k])) {
            k++;
            had_space = 1;
        }
        if (k < len && s[k] == ')') {
            k++;
        } else if (had_space && k < len &&
                   (s[k] == '"' || s[k] == '\'' || s[k] == '(')) {
            if (!parse_title_buf(s, len, &k, &title)) {
                buf_free(&dest);
                buf_free(&title);
                return 0;
            }
            have_title = 1;
            while (k < len && is_ascii_ws((unsigned char)s[k])) {
                k++;
            }
            if (k >= len || s[k] != ')') {
                buf_free(&dest);
                buf_free(&title);
                return 0;
            }
            k++;
        } else {
            buf_free(&dest);
            buf_free(&title);
            return 0;
        }
    }
    if (dest.failed || (have_title && title.failed)) {
        im->error = 1;
        buf_free(&dest);
        buf_free(&title);
        return 0;
    }
    u = arena_strndup(im, dest.s != NULL ? dest.s : "", dest.len);
    if (u == NULL) {
        buf_free(&dest);
        buf_free(&title);
        return 0;
    }
    if (have_title) {
        t = arena_strndup(im, title.s != NULL ? title.s : "", title.len);
        if (t == NULL) {
            buf_free(&dest);
            buf_free(&title);
            return 0;
        }
    }
    *url_out = u;
    *title_out = t;
    *after = k;
    buf_free(&dest);
    buf_free(&title);
    return 1;
}

/* Try to parse a link/image starting at s[lb] == '['.  Returns 1 on
 * success and sets *after_out to the absolute index after the construct. */
static int try_link_image(Impl *im, const char *s, size_t len, size_t lb,
                          int is_image, int depth, size_t *after_out,
                          MdInline **out, int *out_height)
{
    size_t rb;
    size_t next;
    size_t after = 0;
    char *url = NULL;
    char *title = NULL;
    MdInlineKind kind = is_image ? MD_IN_IMAGE : MD_IN_LINK;

    if (lb >= len || s[lb] != '[') {
        return 0;
    }
    if (!find_closing_bracket(s, len, lb, &rb)) {
        return 0;
    }
    next = rb + 1u;
    if (next < len && s[next] == '(') {
        if (!parse_inline_destination(im, s, len, next, &after, &url, &title)) {
            return 0;
        }
    } else if (next < len && s[next] == '[') {
        size_t r2;
        MdRef *ref;
        const char *ids;
        size_t idn;
        if (!find_closing_bracket(s, len, next, &r2)) {
            return 0;
        }
        if (r2 == next + 1u) {
            ids = s + lb + 1u;
            idn = rb - lb - 1u;
        } else {
            ids = s + next + 1u;
            idn = r2 - next - 1u;
        }
        ref = ref_lookup(im, ids, idn);
        if (im->error) {
            return 0;
        }
        if (ref == NULL) {
            return 0;
        }
        url = ref->url;
        title = ref->title;
        after = r2 + 1u;
    } else {
        MdRef *ref = ref_lookup(im, s + lb + 1u, rb - lb - 1u);
        if (im->error) {
            return 0;
        }
        if (ref == NULL) {
            return 0;
        }
        url = ref->url;
        title = ref->title;
        after = rb + 1u;
    }
    {
        MdInline *children;
        MdInline *inl;
        int ch = 0;
        children = parse_inlines(im, s + lb + 1u, rb - lb - 1u, depth + 1, 0, &ch);
        if (im->error) {
            return 0;
        }
        inl = new_inline_node(im, kind);
        if (inl == NULL) {
            return 0;
        }
        inl->children = children;
        inl->url = url;
        inl->title = title;
        inl->text = NULL;
        *out = inl;
        *out_height = 1 + ch;
        *after_out = after;
        return 1;
    }
}

/* ================================================================== */
/* Emphasis / strong / strikethrough processing                       */
/* ================================================================== */

static void process_emphasis(Impl *im, InlineBuilder *b)
{
    Delim *closer = b->first;

    while (closer != NULL && !im->error) {
        Delim *opener;
        int opener_found = 0;
        size_t use_delims = 1u;
        int hmax = 0;

        if (!closer->can_close) {
            Delim *nx = closer->next;
            if (!closer->can_open) {
                delim_remove(b, closer);
            }
            closer = nx;
            continue;
        }
        opener = closer->prev;
        while (opener != NULL) {
            if (opener->can_open && opener->c == closer->c) {
                int lengths_ok = 1;
                if (closer->c == '~') {
                    if (opener->len < 2u || closer->len < 2u) {
                        lengths_ok = 0;
                    }
                } else {
                    int odd = (closer->can_open || opener->can_close) &&
                              ((opener->len + closer->len) % 3u == 0u) &&
                              ((opener->len % 3u != 0u) || (closer->len % 3u != 0u));
                    if (odd) {
                        lengths_ok = 0;
                    }
                }
                if (lengths_ok) {
                    size_t use;
                    int h = 0;
                    INode *n;
                    if (closer->c == '~') {
                        use = 2u;
                    } else if (opener->len >= 2u && closer->len >= 2u) {
                        use = 2u;
                    } else {
                        use = 1u;
                    }
                    for (n = opener->node->next; n != NULL && n != closer->node; n = n->next) {
                        if (n->height > h) {
                            h = n->height;
                        }
                    }
                    if (h + 1 <= MD_MAX_INLINE_DEPTH) {
                        opener_found = 1;
                        use_delims = use;
                        hmax = h;
                        break;
                    }
                }
            }
            opener = opener->prev;
        }
        if (!opener_found) {
            Delim *nx = closer->next;
            if (!closer->can_open) {
                delim_remove(b, closer);
            }
            closer = nx;
            continue;
        }
        {
            Delim *old_closer = closer;
            Delim *next_closer = old_closer->next;
            INode *before = opener->node;
            INode *after = old_closer->node;
            INode *first = before->next;
            INode *n;
            MdInline *child_head = NULL;
            MdInline *child_tail = NULL;
            MdInline *em_inl;
            INode *em_node;
            MdInlineKind kind;
            Delim *d;

            if (first != after) {
                n = first;
                while (n != after) {
                    INode *nx = n->next;
                    if (child_head == NULL) {
                        child_head = n->inl;
                    } else {
                        child_tail->next = n->inl;
                    }
                    child_tail = n->inl;
                    n = nx;
                }
                if (child_tail != NULL) {
                    child_tail->next = NULL;
                }
            }
            if (old_closer->c == '~') {
                kind = MD_IN_STRIKE;
            } else if (use_delims == 2u) {
                kind = MD_IN_STRONG;
            } else {
                kind = MD_IN_EM;
            }
            em_inl = new_inline_node(im, kind);
            if (em_inl == NULL) {
                break;
            }
            em_inl->children = child_head;
            em_node = new_inode_wrap(im, em_inl, hmax + 1);
            if (em_node == NULL) {
                break;
            }
            before->next = em_node;
            em_node->prev = before;
            em_node->next = after;
            after->prev = em_node;

            d = opener->next;
            while (d != NULL && d != old_closer) {
                Delim *dn = d->next;
                delim_remove(b, d);
                d = dn;
            }
            opener->len -= use_delims;
            if (opener->len == 0) {
                ib_unlink(b, opener->node);
                delim_remove(b, opener);
            } else {
                size_t sl = strlen(opener->node->inl->text);
                if (sl >= use_delims) {
                    opener->node->inl->text[sl - use_delims] = '\0';
                }
            }
            old_closer->len -= use_delims;
            if (old_closer->len == 0) {
                ib_unlink(b, old_closer->node);
                delim_remove(b, old_closer);
                closer = next_closer;
            } else {
                old_closer->node->inl->text += use_delims;
                closer = old_closer;
            }
        }
    }
}

static MdInline *finish_inlines(InlineBuilder *b, int *height_out)
{
    INode *n;
    int hmax = 0;

    for (n = b->head; n != NULL; n = n->next) {
        if (n->height > hmax) {
            hmax = n->height;
        }
        n->inl->next = (n->next != NULL) ? n->next->inl : NULL;
    }
    if (height_out != NULL) {
        *height_out = hmax;
    }
    return b->head != NULL ? b->head->inl : NULL;
}

/* ================================================================== */
/* Inline parser                                                      */
/* ================================================================== */

static MdInline *parse_inlines(Impl *im, const char *s, size_t len,
                               int depth, int allow_links, int *height_out)
{
    Buf buf;
    InlineBuilder b;
    MdInline *result = NULL;
    int height = 0;
    size_t i = 0;

    buf_init(&buf);
    memset(&b, 0, sizeof(b));
    if (height_out != NULL) {
        *height_out = 0;
    }
    if (s == NULL || len == 0 || im->error) {
        buf_free(&buf);
        return NULL;
    }
    if (depth > MD_MAX_INLINE_DEPTH) {
        char *copy = arena_strndup(im, s, len);
        MdInline *inl;
        size_t k;
        if (copy == NULL) {
            buf_free(&buf);
            return NULL;
        }
        for (k = 0; k < len; k++) {
            if (copy[k] == '\n') {
                copy[k] = ' ';
            }
        }
        inl = new_inline_node(im, MD_IN_TEXT);
        buf_free(&buf);
        if (inl == NULL) {
            return NULL;
        }
        inl->text = copy;
        return inl;
    }

    while (i < len && !im->error) {
        unsigned char c = (unsigned char)s[i];

        if (c == '\\') {
            if (i + 1u < len && s[i + 1u] == '\n') {
                if (!flush_text_buf(im, &b, &buf) || !add_break_node(im, &b)) {
                    break;
                }
                i += 2u;
                while (i < len && s[i] == ' ') {
                    i++;
                }
            } else if (i + 1u < len && is_ascii_punct((unsigned char)s[i + 1u])) {
                buf_append_c(&buf, s[i + 1u]);
                i += 2u;
            } else {
                buf_append_c(&buf, '\\');
                i++;
            }
        } else if (c == '\n') {
            size_t spaces = 0;
            while (spaces < buf.len && buf.s[buf.len - 1u - spaces] == ' ') {
                spaces++;
            }
            buf.len -= spaces;
            if (buf.s != NULL) {
                buf.s[buf.len] = '\0';
            }
            if (spaces >= 2u) {
                if (!flush_text_buf(im, &b, &buf) || !add_break_node(im, &b)) {
                    break;
                }
            } else {
                buf_append_c(&buf, ' ');
            }
            i++;
            while (i < len && s[i] == ' ') {
                i++;
            }
        } else if (c == '`') {
            size_t n = 0;
            size_t close = 0;
            while (i + n < len && s[i + n] == '`') {
                n++;
            }
            if (find_tick_close(s, len, i + n, n, &close)) {
                Buf codeb;
                size_t k;
                if (!flush_text_buf(im, &b, &buf)) {
                    break;
                }
                buf_init(&codeb);
                for (k = i + n; k < close; k++) {
                    char ch = s[k];
                    if (ch == '\n') {
                        ch = ' ';
                    }
                    buf_append_c(&codeb, ch);
                }
                if (codeb.failed) {
                    im->error = 1;
                    buf_free(&codeb);
                    break;
                }
                if (codeb.len >= 2u && codeb.s[0] == ' ' &&
                    codeb.s[codeb.len - 1u] == ' ') {
                    int all_spaces = 1;
                    for (k = 0; k < codeb.len; k++) {
                        if (codeb.s[k] != ' ') {
                            all_spaces = 0;
                            break;
                        }
                    }
                    if (!all_spaces) {
                        memmove(codeb.s, codeb.s + 1u, codeb.len - 2u);
                        codeb.len -= 2u;
                        codeb.s[codeb.len] = '\0';
                    }
                }
                if (!add_code_node(im, &b, codeb.s != NULL ? codeb.s : "", codeb.len)) {
                    buf_free(&codeb);
                    break;
                }
                buf_free(&codeb);
                i = close + n;
            } else {
                buf_append_n(&buf, s + i, n);
                i += n;
            }
        } else if (c == '!' && i + 1u < len && s[i + 1u] == '[') {
            MdInline *node = NULL;
            int h = 0;
            size_t after = 0;
            if (try_link_image(im, s, len, i + 1u, 1, depth, &after, &node, &h)) {
                INode *w;
                if (!flush_text_buf(im, &b, &buf)) {
                    break;
                }
                w = new_inode_wrap(im, node, h);
                if (w == NULL) {
                    break;
                }
                ib_append(&b, w);
                i = after;
            } else {
                if (im->error) {
                    break;
                }
                buf_append_c(&buf, '!');
                i++;
            }
        } else if (c == '[') {
            if (allow_links) {
                MdInline *node = NULL;
                int h = 0;
                size_t after = 0;
                if (try_link_image(im, s, len, i, 0, depth, &after, &node, &h)) {
                    INode *w;
                    if (!flush_text_buf(im, &b, &buf)) {
                        break;
                    }
                    w = new_inode_wrap(im, node, h);
                    if (w == NULL) {
                        break;
                    }
                    ib_append(&b, w);
                    i = after;
                } else {
                    if (im->error) {
                        break;
                    }
                    buf_append_c(&buf, '[');
                    i++;
                }
            } else {
                buf_append_c(&buf, '[');
                i++;
            }
        } else if (c == '*' || c == '_' || c == '~') {
            size_t n = 0;
            int before_ws, after_ws, before_punct, after_punct, left, right;
            int can_open = 0;
            int can_close = 0;
            unsigned char bc = 0;
            unsigned char ac = 0;

            while (i + n < len && s[i + n] == (char)c) {
                n++;
            }
            if (c == '~' && n < 2u) {
                buf_append_n(&buf, s + i, n);
                i += n;
                continue;
            }
            if (i > 0) {
                bc = (unsigned char)s[i - 1u];
            }
            if (i + n < len) {
                ac = (unsigned char)s[i + n];
            }
            before_ws = (i == 0) || is_ascii_ws(bc);
            after_ws = (i + n >= len) || is_ascii_ws(ac);
            before_punct = (i > 0) && is_ascii_punct(bc);
            after_punct = (i + n < len) && is_ascii_punct(ac);
            left = !after_ws && (!after_punct || before_ws || before_punct);
            right = !before_ws && (!before_punct || after_ws || after_punct);
            if (c == '*') {
                can_open = left;
                can_close = right;
            } else if (c == '_') {
                can_open = left && (!right || before_punct);
                can_close = right && (!left || after_punct);
            } else {
                can_open = left;
                can_close = right;
            }
            if (can_open || can_close) {
                if (!flush_text_buf(im, &b, &buf)) {
                    break;
                }
                if (!add_delim_node(im, &b, (char)c, n, can_open, can_close)) {
                    break;
                }
            } else {
                buf_append_n(&buf, s + i, n);
            }
            i += n;
        } else if (c == '<') {
            size_t after = 0;
            int is_email = 0;
            if (autolink_at(s, len, i, &after, &is_email)) {
                size_t content_len = after - i - 2u;
                char *content = arena_strndup(im, s + i + 1u, content_len);
                MdInline *label;
                MdInline *link;
                INode *w;
                char *url;
                if (content == NULL) {
                    break;
                }
                label = new_inline_node(im, MD_IN_TEXT);
                if (label == NULL) {
                    break;
                }
                label->text = content;
                if (is_email) {
                    url = (char *)arena_alloc(im, content_len + 8u);
                    if (url == NULL) {
                        break;
                    }
                    memcpy(url, "mailto:", 7u);
                    memcpy(url + 7u, content, content_len);
                    url[7u + content_len] = '\0';
                } else {
                    url = content;
                }
                link = new_inline_node(im, MD_IN_LINK);
                if (link == NULL) {
                    break;
                }
                link->children = label;
                link->url = url;
                link->title = NULL;
                link->text = NULL;
                if (!flush_text_buf(im, &b, &buf)) {
                    break;
                }
                w = new_inode_wrap(im, link, 1);
                if (w == NULL) {
                    break;
                }
                ib_append(&b, w);
                i = after;
                continue;
            }
            if (i + 3u < len && s[i + 1u] == '!' && s[i + 2u] == '-' &&
                s[i + 3u] == '-') {
                size_t j = i + 4u;
                int found = 0;
                while (j + 2u < len) {
                    if (s[j] == '-' && s[j + 1u] == '-' && s[j + 2u] == '>') {
                        found = 1;
                        break;
                    }
                    j++;
                }
                i = found ? j + 3u : len;
                continue;
            }
            {
                size_t brlen = 0;
                if (is_br_tag(s, len, i, &brlen)) {
                    if (!flush_text_buf(im, &b, &buf) || !add_break_node(im, &b)) {
                        break;
                    }
                    i += brlen;
                    continue;
                }
            }
            {
                size_t taglen = html_tag_len(s + i, len - i);
                if (taglen > 0) {
                    i += taglen;
                    continue;
                }
            }
            buf_append_c(&buf, '<');
            i++;
        } else if (c == '&') {
            size_t consumed = 0;
            if (decode_entity(&buf, s, len, i, &consumed)) {
                i += consumed;
            } else {
                buf_append_c(&buf, '&');
                i++;
            }
        } else if (c == '!') {
            buf_append_c(&buf, '!');
            i++;
        } else {
            size_t j = i + 1u;
            while (j < len) {
                unsigned char d = (unsigned char)s[j];
                if (d == '\\' || d == '\n' || d == '`' || d == '!' ||
                    d == '[' || d == '*' || d == '_' || d == '~' ||
                    d == '<' || d == '&') {
                    break;
                }
                j++;
            }
            buf_append_n(&buf, s + i, j - i);
            i = j;
        }
    }

    if (!im->error) {
        while (buf.len > 0 && buf.s[buf.len - 1u] == ' ') {
            buf.len--;
        }
        if (buf.s != NULL) {
            buf.s[buf.len] = '\0';
        }
        if (!flush_text_buf(im, &b, &buf)) {
            im->error = 1;
        }
    }
    if (!im->error) {
        process_emphasis(im, &b);
    }
    if (!im->error) {
        result = finish_inlines(&b, &height);
    }
    buf_free(&buf);
    if (height_out != NULL) {
        *height_out = height;
    }
    return result;
}

/* ================================================================== */
/* Flattening, anchors, word count                                    */
/* ================================================================== */

typedef struct {
    char *out;
    size_t cap;
    size_t written;
    Buf *buf;
    int breaks_as_space;
} FlattenCtx;

static void flatten_put(FlattenCtx *c, const char *s, size_t n)
{
    if (n == 0) {
        return;
    }
    if (c->buf != NULL) {
        buf_append_n(c->buf, s, n);
        return;
    }
    if (c->out != NULL && c->cap > 0 && c->written + 1u < c->cap) {
        size_t avail = c->cap - 1u - c->written;
        size_t take = n < avail ? n : avail;
        memcpy(c->out + c->written, s, take);
        c->written += take;
    }
}

static void flatten_inlines(const MdInline *in, FlattenCtx *c, int depth)
{
    if (depth > MD_MAX_FLATTEN_DEPTH) {
        return;
    }
    for (; in != NULL; in = in->next) {
        switch (in->kind) {
        case MD_IN_TEXT:
        case MD_IN_CODE:
            if (in->text != NULL) {
                flatten_put(c, in->text, strlen(in->text));
            }
            break;
        case MD_IN_EM:
        case MD_IN_STRONG:
        case MD_IN_STRIKE:
        case MD_IN_LINK:
        case MD_IN_IMAGE:
            flatten_inlines(in->children, c, depth + 1);
            break;
        case MD_IN_BREAK:
            flatten_put(c, c->breaks_as_space ? " " : "\n", 1u);
            break;
        default:
            break;
        }
    }
}

size_t md_plain_text(const MdInline *in, char *out, size_t cap)
{
    FlattenCtx c;

    memset(&c, 0, sizeof(c));
    c.out = out;
    c.cap = cap;
    c.written = 0;
    c.buf = NULL;
    c.breaks_as_space = 0;
    if (out != NULL && cap > 0) {
        out[0] = '\0';
    }
    if (out == NULL || cap == 0 || in == NULL) {
        return 0;
    }
    flatten_inlines(in, &c, 0);
    out[c.written] = '\0';
    return c.written;
}

static char *make_anchor(Impl *im, const MdInline *in)
{
    Buf plain;
    Buf slug;
    FlattenCtx fc;
    char *cand = NULL;
    int prev_dash = 1;
    size_t i;
    size_t k;

    buf_init(&plain);
    buf_init(&slug);
    memset(&fc, 0, sizeof(fc));
    fc.buf = &plain;
    fc.breaks_as_space = 1;
    flatten_inlines(in, &fc, 0);
    if (plain.failed) {
        im->error = 1;
        goto done;
    }
    for (i = 0; i < plain.len; i++) {
        unsigned char ch = (unsigned char)plain.s[i];
        if (ch >= 'A' && ch <= 'Z') {
            ch = (unsigned char)(ch - 'A' + 'a');
        }
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch >= 0x80u) {
            buf_append_c(&slug, (char)ch);
            prev_dash = 0;
        } else if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' ||
                   ch == '\f' || ch == '\v' || ch == '-') {
            if (!prev_dash) {
                buf_append_c(&slug, '-');
                prev_dash = 1;
            }
        }
    }
    while (slug.len > 0 && slug.s[slug.len - 1u] == '-') {
        slug.len--;
    }
    if (slug.s != NULL) {
        slug.s[slug.len] = '\0';
    }
    if (slug.failed) {
        im->error = 1;
        goto done;
    }
    {
        const char *base = slug.s != NULL ? slug.s : "";
        if (!slugset_contains(&im->slugs, base)) {
            cand = arena_strndup(im, base, slug.len);
            if (cand == NULL || !slugset_insert(&im->slugs, cand)) {
                im->error = 1;
                cand = NULL;
                goto done;
            }
        } else {
            unsigned long n = 1u;
            for (;;) {
                Buf tmp;
                char digits[32];
                size_t nd = 0;
                unsigned long v = n;
                int rc;
                buf_init(&tmp);
                buf_append_n(&tmp, base, slug.len);
                buf_append_c(&tmp, '-');
                do {
                    digits[nd++] = (char)('0' + (v % 10u));
                    v /= 10u;
                } while (v > 0);
                for (k = 0; k < nd; k++) {
                    buf_append_c(&tmp, digits[nd - 1u - k]);
                }
                if (tmp.failed) {
                    buf_free(&tmp);
                    im->error = 1;
                    goto done;
                }
                rc = slugset_contains(&im->slugs, tmp.s);
                if (!rc) {
                    cand = arena_strndup(im, tmp.s, tmp.len);
                    if (cand == NULL || !slugset_insert(&im->slugs, cand)) {
                        im->error = 1;
                        cand = NULL;
                        buf_free(&tmp);
                        goto done;
                    }
                    buf_free(&tmp);
                    break;
                }
                buf_free(&tmp);
                n++;
                if (n == 0) {
                    im->error = 1;
                    goto done;
                }
            }
        }
    }

done:
    buf_free(&plain);
    buf_free(&slug);
    return cand;
}

static void wc_inlines(const MdInline *in, int *in_word, size_t *count, int depth)
{
    if (depth > MD_MAX_FLATTEN_DEPTH) {
        return;
    }
    for (; in != NULL; in = in->next) {
        switch (in->kind) {
        case MD_IN_TEXT:
        case MD_IN_CODE:
            if (in->text != NULL) {
                const unsigned char *p = (const unsigned char *)in->text;
                while (*p != '\0') {
                    if (is_ascii_ws(*p)) {
                        *in_word = 0;
                    } else if (!*in_word) {
                        (*count)++;
                        *in_word = 1;
                    }
                    p++;
                }
            }
            break;
        case MD_IN_EM:
        case MD_IN_STRONG:
        case MD_IN_STRIKE:
        case MD_IN_LINK:
        case MD_IN_IMAGE:
            wc_inlines(in->children, in_word, count, depth + 1);
            break;
        case MD_IN_BREAK:
            *in_word = 0;
            break;
        default:
            break;
        }
    }
}

static size_t wc_blocks(const MdBlock *b)
{
    size_t count = 0;
    for (; b != NULL; b = b->next) {
        switch (b->kind) {
        case MD_BLOCK_HEADING:
        case MD_BLOCK_PARAGRAPH:
            {
                int in_word = 0;
                wc_inlines(b->inlines, &in_word, &count, 0);
            }
            break;
        case MD_BLOCK_TABLE:
            if (b->table != NULL && b->table->cells != NULL) {
                size_t r;
                size_t c;
                size_t rows = (size_t)b->table->nrows + 1u;
                for (r = 0; r < rows; r++) {
                    for (c = 0; c < (size_t)b->table->ncols; c++) {
                        int in_word = 0;
                        wc_inlines(b->table->cells[r * (size_t)b->table->ncols + c].inlines,
                                   &in_word, &count, 0);
                    }
                }
            }
            break;
        case MD_BLOCK_DOCUMENT:
        case MD_BLOCK_QUOTE:
        case MD_BLOCK_LIST:
        case MD_BLOCK_LIST_ITEM:
            count += wc_blocks(b->children);
            break;
        case MD_BLOCK_CODE:
        case MD_BLOCK_HR:
        default:
            break;
        }
    }
    return count;
}

size_t md_word_count(const MdDoc *doc)
{
    if (doc == NULL || doc->blocks == NULL) {
        return 0;
    }
    return wc_blocks(doc->blocks);
}
