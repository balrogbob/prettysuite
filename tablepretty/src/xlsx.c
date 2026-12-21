/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* xlsx.c - OOXML .xlsx import/export for tablepretty. Reads through
 * shrinkpretty's archive reader/DEFLATE; writes via archive_zip_pack and
 * DEFLATE. Only the worksheet/workbook/sharedStrings/styles subset is handled. */
#include "xlsx.h"
#include "archive.h"
#include "pc.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define XAPP(b, lit) pc_buf_append((b), (lit), sizeof(lit) - 1)
#define XLSX_MAX_XML (4u * 1024u * 1024u)
#define XLSX_MAX_XF 256
#define XLSX_MAX_CUSTOM_FMT 64

static void xerr(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static char *xstrdup(const char *s)
{
    size_t n = s ? strlen(s) : 0;
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    if (n) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

/* ------------------------------------------------------------------ */
/* Small XML scanner                                                   */
/* ------------------------------------------------------------------ */

static const char *xfind_open(const char *p, const char *end, const char *name,
                              const char **tag_end)
{
    size_t nl = strlen(name);
    while (p < end) {
        const char *lt = (const char *)memchr(p, '<', (size_t)(end - p));
        if (!lt) return NULL;
        const char *q = lt + 1;
        if (q < end && (*q == '!' || *q == '?')) {
            const char *gt = (const char *)memchr(q, '>', (size_t)(end - q));
            if (!gt) return NULL;
            p = gt + 1;
            continue;
        }
        if ((size_t)(end - q) >= nl && !memcmp(q, name, nl)) {
            char c = (q + nl < end) ? q[nl] : '\0';
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '>' || c == '/') {
                const char *gt = (const char *)memchr(q, '>', (size_t)(end - q));
                if (!gt) return NULL;
                if (tag_end) *tag_end = gt;
                return q;
            }
        }
        p = q;
    }
    return NULL;
}

static const char *xfind_close(const char *p, const char *end, const char *name,
                               const char **after)
{
    size_t nl = strlen(name);
    while (p < end) {
        const char *lt = (const char *)memchr(p, '<', (size_t)(end - p));
        if (!lt) return NULL;
        const char *q = lt + 1;
        if (q < end && *q == '/') {
            q++;
            if ((size_t)(end - q) >= nl && !memcmp(q, name, nl)) {
                const char *gt = (const char *)memchr(q, '>', (size_t)(end - q));
                if (gt) {
                    if (after) *after = gt + 1;
                    return lt;
                }
            }
        }
        p = lt + 1;
    }
    return NULL;
}

/* Find an element's content between its open tag and close tag. Returns 1 if
 * found, 0 if absent. Self-closing elements yield an empty content span. */
static int xelement(const char *start, const char *end, const char *name,
                    const char **content, const char **content_end, const char **after)
{
    const char *tag_end = NULL;
    const char *open = xfind_open(start, end, name, &tag_end);
    if (!open) return 0;
    if (tag_end > open && tag_end[-1] == '/') {
        *content = tag_end + 1;
        *content_end = tag_end + 1;
        if (after) *after = tag_end + 1;
        return 1;
    }
    const char *close = NULL;
    const char *aft = NULL;
    close = xfind_close(tag_end + 1, end, name, &aft);
    if (!close) return 0;
    *content = tag_end + 1;
    *content_end = close;
    if (after) *after = aft;
    return 1;
}

static size_t xunescape(const char *s, size_t n, char *out, size_t cap)
{
    size_t j = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c != '&') {
            if (j + 1 < cap) out[j++] = c;
            continue;
        }
        size_t semi = i + 1;
        while (semi < n && semi - i < 16 && s[semi] != ';') semi++;
        if (semi >= n || s[semi] != ';') {
            if (j + 1 < cap) out[j++] = '&';
            continue;
        }
        const char *ent = s + i + 1;
        size_t elen = semi - (i + 1);
        uint32_t cp = 0;
        int known = 1;
        if (elen == 3 && !memcmp(ent, "amp", 3)) cp = '&';
        else if (elen == 2 && !memcmp(ent, "lt", 2)) cp = '<';
        else if (elen == 2 && !memcmp(ent, "gt", 2)) cp = '>';
        else if (elen == 4 && !memcmp(ent, "quot", 4)) cp = '"';
        else if (elen == 4 && !memcmp(ent, "apos", 4)) cp = '\'';
        else if (elen >= 2 && ent[0] == '#') {
            int hex = (ent[1] == 'x' || ent[1] == 'X');
            size_t k = hex ? 2 : 1;
            if (k >= elen) known = 0;
            for (; k < elen && known; k++) {
                char d = ent[k];
                int v;
                if (d >= '0' && d <= '9') v = d - '0';
                else if (hex && d >= 'a' && d <= 'f') v = d - 'a' + 10;
                else if (hex && d >= 'A' && d <= 'F') v = d - 'A' + 10;
                else { known = 0; break; }
                cp = cp * (hex ? 16u : 10u) + (uint32_t)v;
                if (cp > 0x10FFFFu) { known = 0; break; }
            }
        } else known = 0;
        if (!known || cp == 0) {
            for (size_t k = i; k <= semi && j + 1 < cap; k++) out[j++] = s[k];
            i = semi;
            continue;
        }
        if (cp < 128) {
            if (j + 1 < cap) out[j++] = (char)cp;
        } else {
            char enc[4];
            int en = pc_utf8_encode(cp, enc);
            for (int k = 0; k < en && j + 1 < cap; k++) out[j++] = enc[k];
        }
        i = semi;
    }
    if (cap) out[j < cap ? j : cap - 1] = '\0';
    return j;
}

/* Attribute lookup inside an open tag (tag points at the element name; tag_end
 * at '>'). Returns 1 if found. */
static int xattr(const char *tag, const char *tag_end, const char *name, char *out, size_t cap)
{
    size_t nl = strlen(name);
    const char *p = tag;
    if (cap) out[0] = '\0';
    while (p < tag_end) {
        while (p < tag_end && !isspace((unsigned char)*p) && *p != '/') p++;
        if (p >= tag_end) break;
        while (p < tag_end && isspace((unsigned char)*p)) p++;
        const char *an = p;
        while (p < tag_end && *p != '=' && *p != '/' && !isspace((unsigned char)*p)) p++;
        size_t alen = (size_t)(p - an);
        while (p < tag_end && isspace((unsigned char)*p)) p++;
        if (p >= tag_end || *p != '=') break;
        p++;
        while (p < tag_end && isspace((unsigned char)*p)) p++;
        if (p >= tag_end) break;
        char quote = *p++;
        const char *vs = p;
        while (p < tag_end && *p != quote) p++;
        const char *ve = p;
        if (p < tag_end) p++;
        if (alen == nl && !memcmp(an, name, nl)) {
            xunescape(vs, (size_t)(ve - vs), out, cap);
            return 1;
        }
    }
    return 0;
}

static int xattr_int(const char *tag, const char *tag_end, const char *name, int *out)
{
    char buf[64];
    if (!xattr(tag, tag_end, name, buf, sizeof(buf))) return 0;
    char *end = NULL;
    long v = strtol(buf, &end, 10);
    if (!end || end == buf) return 0;
    *out = (int)v;
    return 1;
}

/* ------------------------------------------------------------------ */
/* ZIP part helpers                                                    */
/* ------------------------------------------------------------------ */

static int xread_part(const Archive *arc, const char *name, uint8_t **data, size_t *len,
                      char *err, size_t errcap)
{
    for (size_t i = 0; i < arc->nentries; i++) {
        const ArchiveEntry *e = &arc->entries[i];
        if (e->type != ARC_FILE || !e->name) continue;
        if (strcmp(e->name, name) != 0) continue;
        if (e->unsupported) {
            xerr(err, errcap, "%s uses an unsupported ZIP compression method", name);
            return -1;
        }
        if (e->size > XLSX_MAX_XML) {
            xerr(err, errcap, "%s is too large for this reader", name);
            return -1;
        }
        if (archive_read_entry(arc, e, data, len, err, errcap) != 0) return -1;
        return 0;
    }
    return 1;
}

static int xread_part_opt(const Archive *arc, const char *name, uint8_t **data, size_t *len,
                          char *err, size_t errcap)
{
    int rc = xread_part(arc, name, data, len, err, errcap);
    if (rc == 1) { *data = NULL; *len = 0; return 0; }
    return rc;
}

/* ------------------------------------------------------------------ */
/* Styles, shared strings, workbook metadata                           */
/* ------------------------------------------------------------------ */

typedef struct {
    int xf_fmt[XLSX_MAX_XF];
    int nxf;
    int custom_id[XLSX_MAX_CUSTOM_FMT];
    int custom_fmt[XLSX_MAX_CUSTOM_FMT];
    int ncustom;
} XlsxStyles;

static int xfmt_code_is_date(const char *code)
{
    int quote = 0, esc = 0, bracket = 0;
    for (const char *p = code ? code : ""; *p; p++) {
        if (esc) { esc = 0; continue; }
        if (*p == '\\') { esc = 1; continue; }
        if (*p == '"') { quote = !quote; continue; }
        if (quote) continue;
        if (*p == '[') { bracket = 1; continue; }
        if (*p == ']') { bracket = 0; continue; }
        if (bracket) continue;
        char c = (char)tolower((unsigned char)*p);
        if (c == 'y' || c == 'm' || c == 'd' || c == 'h' || c == 's') return 1;
    }
    return 0;
}

static int xfmt_code_is_text(const char *code)
{
    int quote = 0, esc = 0;
    for (const char *p = code ? code : ""; *p; p++) {
        if (esc) { esc = 0; continue; }
        if (*p == '\\') { esc = 1; continue; }
        if (*p == '"') { quote = !quote; continue; }
        if (quote) continue;
        if (*p == '@') return 1;
    }
    return 0;
}

static int xfmt_code_is_number(const char *code)
{
    if (!code) return 0;
    if (strstr(code, "0.00") != NULL) return 1;
    return 0;
}

static int xfmt_builtin(int id)
{
    if (id == 49) return SH_FMT_TEXT;
    if (id == 2) return SH_FMT_NUMBER;
    if ((id >= 14 && id <= 22) || (id >= 45 && id <= 47)) return SH_FMT_DATE;
    return SH_FMT_GENERAL;
}

static int xfmt_custom(const char *code)
{
    if (xfmt_code_is_date(code)) return SH_FMT_DATE;
    if (xfmt_code_is_text(code)) return SH_FMT_TEXT;
    if (xfmt_code_is_number(code)) return SH_FMT_NUMBER;
    return SH_FMT_GENERAL;
}

static int xfmt_resolve(const XlsxStyles *st, int numfmt)
{
    for (int i = 0; i < st->ncustom; i++) {
        if (st->custom_id[i] == numfmt) return st->custom_fmt[i];
    }
    return xfmt_builtin(numfmt);
}

static void xstyles_parse(const char *xml, size_t len, XlsxStyles *st)
{
    memset(st, 0, sizeof(*st));
    const char *end = xml + len;
    const char *cs = NULL, *ce = NULL, *after = NULL;
    if (xelement(xml, end, "numFmts", &cs, &ce, &after)) {
        const char *p = cs;
        while (p < ce && st->ncustom < XLSX_MAX_CUSTOM_FMT) {
            const char *tag_end = NULL;
            const char *tag = xfind_open(p, ce, "numFmt", &tag_end);
            if (!tag) break;
            int id = 0;
            char code[256] = "";
            if (xattr_int(tag, tag_end, "numFmtId", &id) &&
                xattr(tag, tag_end, "formatCode", code, sizeof(code))) {
                st->custom_id[st->ncustom] = id;
                st->custom_fmt[st->ncustom] = xfmt_custom(code);
                st->ncustom++;
            }
            p = tag_end + 1;
        }
    }
    if (xelement(xml, end, "cellXfs", &cs, &ce, &after)) {
        const char *p = cs;
        while (p < ce && st->nxf < XLSX_MAX_XF) {
            const char *tag_end = NULL;
            const char *tag = xfind_open(p, ce, "xf", &tag_end);
            if (!tag) break;
            int numfmt = 0;
            if (!xattr_int(tag, tag_end, "numFmtId", &numfmt)) numfmt = 0;
            st->xf_fmt[st->nxf++] = xfmt_resolve(st, numfmt);
            if (tag_end > tag && tag_end[-1] == '/') {
                p = tag_end + 1;
            } else {
                const char *close = xfind_close(tag_end + 1, ce, "xf", &after);
                p = close ? after : tag_end + 1;
            }
        }
    }
}

typedef struct {
    char **items;
    int count, cap;
} XlsxSst;

static void xsst_free(XlsxSst *s)
{
    if (!s) return;
    for (int i = 0; i < s->count; i++) free(s->items[i]);
    free(s->items);
    s->items = NULL;
    s->count = s->cap = 0;
}

static int xsst_add(XlsxSst *s, const char *text, size_t len)
{
    if (s->count == s->cap) {
        int ncap = s->cap ? s->cap * 2 : 32;
        char **ni = (char **)realloc(s->items, sizeof(char *) * (size_t)ncap);
        if (!ni) return -1;
        s->items = ni;
        s->cap = ncap;
    }
    char *copy = (char *)malloc(len + 1);
    if (!copy) return -1;
    if (len) memcpy(copy, text, len);
    copy[len] = '\0';
    s->items[s->count++] = copy;
    return 0;
}

static int xsst_parse(const char *xml, size_t len, XlsxSst *sst, char *err, size_t errcap)
{
    const char *end = xml + len;
    const char *si = xml;
    while (si < end) {
        const char *tag_end = NULL;
        const char *tag = xfind_open(si, end, "si", &tag_end);
        if (!tag) break;
        if (tag_end > tag && tag_end[-1] == '/') {
            if (xsst_add(sst, "", 0) != 0) { xerr(err, errcap, "out of memory reading shared strings"); return -1; }
            si = tag_end + 1;
            continue;
        }
        const char *content = tag_end + 1;
        const char *content_end = NULL;
        const char *after = NULL;
        const char *close = xfind_close(content, end, "si", &after);
        if (!close) { xerr(err, errcap, "malformed shared strings"); return -1; }
        content_end = close;
        PcBuf b;
        pc_buf_init(&b);
        const char *p = content;
        while (p < content_end) {
            const char *te = NULL;
            const char *tt = xfind_open(p, content_end, "t", &te);
            if (!tt) break;
            if (te > tt && te[-1] == '/') { p = te + 1; continue; }
            const char *tclose = NULL;
            const char *tafter = NULL;
            tclose = xfind_close(te + 1, content_end, "t", &tafter);
            if (!tclose) { xerr(err, errcap, "malformed shared string text"); pc_buf_free(&b); return -1; }
            size_t rawlen = (size_t)(tclose - (te + 1));
            char *tmp = (char *)malloc(rawlen + 1);
            if (!tmp) { xerr(err, errcap, "out of memory reading shared strings"); pc_buf_free(&b); return -1; }
            size_t dn = xunescape(te + 1, rawlen, tmp, rawlen + 1);
            if (pc_buf_append(&b, tmp, dn) != 0) {
                free(tmp); xerr(err, errcap, "out of memory reading shared strings");
                pc_buf_free(&b); return -1;
            }
            free(tmp);
            p = tafter;
        }
        if (xsst_add(sst, b.s ? b.s : "", b.len) != 0) {
            xerr(err, errcap, "out of memory reading shared strings");
            pc_buf_free(&b); return -1;
        }
        pc_buf_free(&b);
        si = after;
    }
    return 0;
}

static int xname_unique(const ShDoc *d, const char *name)
{
    for (int i = 0; i < d->nsheets; i++) {
        const char *a = d->sheets[i].name;
        size_t al = strlen(a), bl = strlen(name);
        if (al == bl) {
            int same = 1;
            for (size_t k = 0; k < al; k++)
                if (tolower((unsigned char)a[k]) != tolower((unsigned char)name[k])) { same = 0; break; }
            if (same) return 0;
        }
    }
    return 1;
}

static void xunique_sheet_name(const ShDoc *d, const char *wanted, int ordinal, char *out, size_t cap)
{
    char base[64];
    snprintf(base, sizeof(base), "%.*s", 63, wanted && wanted[0] ? wanted : "Sheet");
    size_t bl = strlen(base);
    if (bl > 63) { bl = 63; base[bl] = '\0'; }
    if (xname_unique(d, base)) { snprintf(out, cap, "%s", base); return; }
    for (int n = 1; n < 1000; n++) {
        char cand[64];
        snprintf(cand, sizeof(cand), "%.50s%d", base, n);
        if (xname_unique(d, cand)) { snprintf(out, cap, "%s", cand); return; }
    }
    snprintf(out, cap, "Sheet%d", ordinal + 1);
}

/* ------------------------------------------------------------------ */
/* Worksheet cell helpers                                              */
/* ------------------------------------------------------------------ */

static char *xchild_text(const char *start, const char *end, const char *name)
{
    const char *content = NULL, *content_end = NULL;
    if (!xelement(start, end, name, &content, &content_end, NULL)) return NULL;
    size_t n = (size_t)(content_end - content);
    char *tmp = (char *)malloc(n + 1);
    if (!tmp) return NULL;
    xunescape(content, n, tmp, n + 1);
    return tmp;
}

static char *xinline_text(const char *start, const char *end)
{
    PcBuf b;
    pc_buf_init(&b);
    const char *p = start;
    while (p < end) {
        const char *te = NULL;
        const char *tt = xfind_open(p, end, "t", &te);
        if (!tt) break;
        if (te > tt && te[-1] == '/') { p = te + 1; continue; }
        const char *tc = NULL, *ta = NULL;
        tc = xfind_close(te + 1, end, "t", &ta);
        if (!tc) break;
        size_t rawlen = (size_t)(tc - (te + 1));
        char *tmp = (char *)malloc(rawlen + 1);
        if (!tmp) { pc_buf_free(&b); return NULL; }
        size_t dn = xunescape(te + 1, rawlen, tmp, rawlen + 1);
        if (pc_buf_append(&b, tmp, dn) != 0) { free(tmp); pc_buf_free(&b); return NULL; }
        free(tmp);
        p = ta;
    }
    size_t n = 0;
    char *res = pc_buf_take(&b, &n);
    if (!res) return xstrdup("");
    return res;
}

/* Parse a spreadsheet cell ref like "AB12" into 0-based row/col. Returns 0/-1. */
static int xparse_ref(const char *s, int *row, int *col)
{
    if (!s || !s[0]) return -1;
    int c = 0, letters = 0;
    const char *p = s;
    while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) {
        c = c * 26 + (tolower((unsigned char)*p) - 'a' + 1);
        if (c > SH_MAX_COLS) return -1;
        p++;
        letters++;
    }
    if (!letters || !(*p >= '0' && *p <= '9')) return -1;
    char *end = NULL;
    long r = strtol(p, &end, 10);
    if (!end || *end || r < 1 || r > SH_MAX_ROWS) return -1;
    *row = (int)r - 1;
    *col = c - 1;
    return 0;
}

static void xcol_name(int col, char *out, size_t cap)
{
    char tmp[16];
    int n = 0;
    int c = col + 1;
    while (c > 0 && n < (int)sizeof(tmp) - 1) {
        int rem = (c - 1) % 26;
        tmp[n++] = (char)('A' + rem);
        c = (c - 1) / 26;
    }
    int j = 0;
    while (n > 0 && j + 1 < (int)cap) out[j++] = tmp[--n];
    out[j] = '\0';
}

static int xgrow_sheet(ShSheet *s, int need_rows, int need_cols)
{
    if (!s) return -1;
    if (need_rows < 1) need_rows = 1;
    if (need_cols < 1) need_cols = 1;
    if (need_rows > SH_MAX_ROWS || need_cols > SH_MAX_COLS) return -1;
    if (need_rows <= s->rows && need_cols <= s->cols) return 0;
    int nr = s->rows, nc = s->cols;
    if (need_rows > nr) {
        nr = s->rows * 2;
        if (nr < need_rows) nr = need_rows;
        if (nr > SH_MAX_ROWS) nr = SH_MAX_ROWS;
    }
    if (need_cols > nc) {
        nc = s->cols * 2;
        if (nc < need_cols) nc = need_cols;
        if (nc > SH_MAX_COLS) nc = SH_MAX_COLS;
    }
    if (need_rows > nr || need_cols > nc) return -1;
    ShCell **nm = (ShCell **)calloc((size_t)nr * (size_t)nc, sizeof(ShCell *));
    int *ncw = (int *)malloc(sizeof(int) * (size_t)nc);
    int *nrh = (int *)malloc(sizeof(int) * (size_t)nr);
    if (!nm || !ncw || !nrh) {
        free(nm); free(ncw); free(nrh);
        return -1;
    }
    for (int r = 0; r < s->rows; r++)
        for (int c = 0; c < s->cols; c++)
            nm[r * nc + c] = s->cells[r * s->cols + c];
    for (int c = 0; c < nc; c++) ncw[c] = c < s->cols ? s->colw[c] : SH_DEFAULT_COLW;
    for (int r = 0; r < nr; r++) nrh[r] = r < s->rows ? s->rowh[r] : SH_DEFAULT_ROWH;
    free(s->cells);
    free(s->colw);
    free(s->rowh);
    s->cells = nm;
    s->colw = ncw;
    s->rowh = nrh;
    s->rows = nr;
    s->cols = nc;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Import                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    char name[64];
    char rid[64];
    char target[256];
} XlsxSheetRef;

static int xparse_workbook(const char *xml, size_t len, XlsxSheetRef *refs, int *nrefs, int *active,
                           char *err, size_t errcap)
{
    memset(refs, 0, sizeof(*refs) * SH_MAX_SHEETS);
    *nrefs = 0;
    *active = 0;
    const char *end = xml + len;
    const char *wc = NULL, *we = NULL;
    if (!xelement(xml, end, "sheets", &wc, &we, NULL)) {
        xerr(err, errcap, "workbook.xml has no <sheets>");
        return -1;
    }
    const char *wv = NULL, *wve = NULL;
    wv = xfind_open(xml, end, "workbookView", &wve);
    if (wv && wve) {
        int at = 0;
        if (xattr_int(wv, wve, "activeTab", &at)) *active = at;
    }
    const char *p = wc;
    while (p < we) {
        const char *tag_end = NULL;
        const char *tag = xfind_open(p, we, "sheet", &tag_end);
        if (!tag) break;
        if (*nrefs >= SH_MAX_SHEETS) {
            xerr(err, errcap, "workbook has more than %d sheets", SH_MAX_SHEETS);
            return -1;
        }
        if (!xattr(tag, tag_end, "name", refs[*nrefs].name, sizeof(refs[*nrefs].name)) ||
            !refs[*nrefs].name[0])
            snprintf(refs[*nrefs].name, sizeof(refs[*nrefs].name), "Sheet%d", *nrefs + 1);
        if (!xattr(tag, tag_end, "r:id", refs[*nrefs].rid, sizeof(refs[*nrefs].rid)))
            refs[*nrefs].rid[0] = '\0';
        (*nrefs)++;
        if (tag_end > tag && tag_end[-1] == '/') p = tag_end + 1;
        else {
            const char *aft = NULL;
            p = xfind_close(tag_end + 1, we, "sheet", &aft) ? aft : tag_end + 1;
        }
    }
    if (*nrefs <= 0) {
        xerr(err, errcap, "workbook has no sheets");
        return -1;
    }
    if (*active < 0 || *active >= *nrefs) *active = 0;
    return 0;
}

static void xresolve_rels(const char *xml, size_t len, XlsxSheetRef *refs, int nrefs)
{
    if (!xml || len == 0) return;
    const char *end = xml + len;
    const char *p = xml;
    while (p < end) {
        const char *tag_end = NULL;
        const char *tag = xfind_open(p, end, "Relationship", &tag_end);
        if (!tag) break;
        char id[64], target[256];
        if (xattr(tag, tag_end, "Id", id, sizeof(id)) &&
            xattr(tag, tag_end, "Target", target, sizeof(target)) && target[0]) {
            for (int i = 0; i < nrefs; i++) {
                if (refs[i].rid[0] && strcmp(refs[i].rid, id) == 0) {
                    if (target[0] == '/') snprintf(refs[i].target, sizeof(refs[i].target), "%s", target + 1);
                    else if (!strncmp(target, "xl/", 3)) snprintf(refs[i].target, sizeof(refs[i].target), "%s", target);
                    else snprintf(refs[i].target, sizeof(refs[i].target), "xl/%.*s",
                                  (int)(sizeof(refs[i].target) - 4), target);
                }
            }
        }
        if (tag_end > tag && tag_end[-1] == '/') p = tag_end + 1;
        else {
            const char *aft = NULL;
            p = xfind_close(tag_end + 1, end, "Relationship", &aft) ? aft : tag_end + 1;
        }
    }
}

static int xparse_sheet(const char *xml, size_t len, ShDoc *d, int sheet_idx, const XlsxStyles *styles,
                        const XlsxSst *sst, char *err, size_t errcap)
{
    const char *end = xml + len;
    ShSheet *sheet = &d->sheets[sheet_idx];
    /* Column widths. */
    const char *cc = NULL, *ce = NULL, *ca = NULL;
    if (xelement(xml, end, "cols", &cc, &ce, &ca)) {
        const char *p = cc;
        while (p < ce) {
            const char *te = NULL;
            const char *tag = xfind_open(p, ce, "col", &te);
            if (!tag) break;
            int minc = 0, maxc = 0;
            char wbuf[64] = "";
            if (xattr_int(tag, te, "min", &minc) && xattr_int(tag, te, "max", &maxc) &&
                xattr(tag, te, "width", wbuf, sizeof(wbuf))) {
                double wd = atof(wbuf);
                if (wd > 0 && minc >= 1) {
                    int first = minc - 1;
                    int last = maxc > minc ? maxc - 1 : first;
                    if (last >= SH_MAX_COLS) last = SH_MAX_COLS - 1;
                    if (first < SH_MAX_COLS) {
                        if (xgrow_sheet(sheet, 1, last + 1) == 0) {
                            int px = (int)(wd * 7.0 + 5.0 + 0.5);
                            for (int c = first; c <= last; c++) sh_set_col_width(d, sheet_idx, c, px);
                        }
                    }
                }
            }
            p = te + 1;
        }
    }
    const char *sc = NULL, *se = NULL;
    if (!xelement(xml, end, "sheetData", &sc, &se, NULL)) return 0;
    const char *p = sc;
    int fallback_row = 0;
    while (p < se) {
        const char *rte = NULL;
        const char *rtag = xfind_open(p, se, "row", &rte);
        if (!rtag) break;
        int row1 = 0;
        if (!xattr_int(rtag, rte, "r", &row1) || row1 < 1) row1 = fallback_row + 1;
        fallback_row = row1;
        const char *rcontent = rte + 1;
        const char *rcontent_end = NULL;
        const char *rafter = NULL;
        int selfclose = rte > rtag && rte[-1] == '/';
        if (selfclose) {
            rcontent = rcontent_end = rte + 1;
            rafter = rte + 1;
        } else {
            const char *rclose = xfind_close(rte + 1, se, "row", &rafter);
            if (!rclose) { xerr(err, errcap, "malformed worksheet row"); return -1; }
            rcontent_end = rclose;
        }
        int row = row1 - 1;
        if (row >= SH_MAX_ROWS || xgrow_sheet(sheet, row + 1, sheet->cols) != 0) {
            xerr(err, errcap, "worksheet exceeds %d rows", SH_MAX_ROWS);
            return -1;
        }
        char htbuf[64] = "";
        if (xattr(rtag, rte, "ht", htbuf, sizeof(htbuf))) {
            double ht = atof(htbuf);
            if (ht > 0) sh_set_row_height(d, sheet_idx, row, (int)(ht * 4.0 / 3.0 + 0.5));
        }
        const char *cp = rcontent;
        int fallback_col = 0;
        while (cp < rcontent_end) {
            const char *cte = NULL;
            const char *ctag = xfind_open(cp, rcontent_end, "c", &cte);
            if (!ctag) break;
            int crow = row, ccol = fallback_col;
            char refbuf[32] = "";
            if (xattr(ctag, cte, "r", refbuf, sizeof(refbuf))) {
                if (xparse_ref(refbuf, &crow, &ccol) != 0) {
                    xerr(err, errcap, "invalid worksheet cell reference '%s'", refbuf);
                    return -1;
                }
            } else if (fallback_col >= SH_MAX_COLS) {
                xerr(err, errcap, "worksheet exceeds %d columns", SH_MAX_COLS);
                return -1;
            }
            fallback_col = ccol + 1;
            if (crow < 0 || crow >= SH_MAX_ROWS || ccol < 0 || ccol >= SH_MAX_COLS) {
                xerr(err, errcap, "worksheet exceeds grid limits");
                return -1;
            }
            if (xgrow_sheet(sheet, crow + 1, ccol + 1) != 0) {
                xerr(err, errcap, "worksheet exceeds grid limits");
                return -1;
            }
            char tbuf[16] = "";
            xattr(ctag, cte, "t", tbuf, sizeof(tbuf));
            int style = 0;
            xattr_int(ctag, cte, "s", &style);
            int fmt = (style >= 0 && style < styles->nxf) ? styles->xf_fmt[style] : SH_FMT_GENERAL;
            const char *cc2 = cte + 1;
            const char *cc2end = cte + 1;
            const char *cafter = cte + 1;
            if (!(cte > ctag && cte[-1] == '/')) {
                const char *cclose = xfind_close(cte + 1, rcontent_end, "c", &cafter);
                if (!cclose) { xerr(err, errcap, "malformed worksheet cell"); return -1; }
                cc2end = cclose;
            }
            char *formula = xchild_text(cc2, cc2end, "f");
            char *vtxt = xchild_text(cc2, cc2end, "v");
            int has_formula = formula && formula[0];
            char *raw = NULL;
            if (formula && formula[0]) {
                size_t flen = strlen(formula);
                raw = (char *)malloc(flen + 2);
                if (raw) {
                    if (formula[0] == '=') memcpy(raw, formula, flen + 1);
                    else { raw[0] = '='; memcpy(raw + 1, formula, flen + 1); }
                }
            } else if (!strcmp(tbuf, "s")) {
                long idx = vtxt ? strtol(vtxt, NULL, 10) : -1;
                if (idx >= 0 && idx < sst->count && sst->items[idx]) raw = xstrdup(sst->items[idx]);
            } else if (!strcmp(tbuf, "inlineStr")) {
                const char *isc = NULL, *ise = NULL;
                if (xelement(cc2, cc2end, "is", &isc, &ise, NULL)) raw = xinline_text(isc, ise);
            } else if (!strcmp(tbuf, "b")) {
                int bv = vtxt && (!strcmp(vtxt, "1") || !strcmp(vtxt, "true")) ? 1 : 0;
                raw = xstrdup(bv ? "=TRUE" : "=FALSE");
            } else if (!strcmp(tbuf, "e")) {
                raw = xstrdup(vtxt ? vtxt : "#VALUE!");
            } else {
                raw = xstrdup(vtxt ? vtxt : "");
            }
            if (vtxt) free(vtxt);
            if (formula) free(formula);
            if (!raw) {
                xerr(err, errcap, "out of memory reading worksheet cells");
                return -1;
            }
            if (fmt == SH_FMT_DATE && raw[0] && !has_formula) {
                double xlserial = 0;
                if (tp_parse_number(raw, &xlserial) == 0) {
                    char dbuf[32];
                    if (sh_serial_to_date(xlserial - 25569.0, dbuf, sizeof(dbuf)) == 0) {
                        char *date = xstrdup(dbuf);
                        if (date) { free(raw); raw = date; }
                    }
                }
            }
            if (raw[0]) {
                if (sh_set_raw(d, sheet_idx, crow, ccol, raw) != 0) {
                    free(raw);
                    xerr(err, errcap, "out of memory importing workbook cells");
                    return -1;
                }
            }
            if (fmt != SH_FMT_GENERAL) {
                if (sh_set_format(d, sheet_idx, crow, ccol, fmt) != 0) {
                    free(raw);
                    xerr(err, errcap, "out of memory importing cell formats");
                    return -1;
                }
            }
            free(raw);
            cp = cafter;
        }
        p = rafter;
    }
    return 0;
}

int tp_xlsx_import(ShDoc *d, const char *path, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!d || !path) { xerr(err, errcap, "no workbook path"); return -1; }
    Archive arc;
    memset(&arc, 0, sizeof(arc));
    if (archive_open(path, &arc) != 0) {
        xerr(err, errcap, "%s", arc.error[0] ? arc.error : "cannot open .xlsx archive");
        archive_close(&arc);
        return -1;
    }
    uint8_t *wbxml = NULL, *rels = NULL, *stylesxml = NULL, *sstxml = NULL;
    size_t wblen = 0, relslen = 0, styleslen = 0, sstlen = 0;
    int rc = -1;
    ShDoc tmp;
    sh_doc_init(&tmp);
    XlsxStyles styles;
    memset(&styles, 0, sizeof(styles));
    XlsxSst sst;
    memset(&sst, 0, sizeof(sst));
    if (xread_part(&arc, "xl/workbook.xml", &wbxml, &wblen, err, errcap) != 0) {
        if (err && !err[0]) xerr(err, errcap, "not a valid .xlsx (missing xl/workbook.xml)");
        goto done;
    }
    if (xread_part_opt(&arc, "xl/styles.xml", &stylesxml, &styleslen, err, errcap) != 0) goto done;
    if (stylesxml) xstyles_parse((const char *)stylesxml, styleslen, &styles);
    if (xread_part_opt(&arc, "xl/sharedStrings.xml", &sstxml, &sstlen, err, errcap) != 0) goto done;
    if (sstxml && xsst_parse((const char *)sstxml, sstlen, &sst, err, errcap) != 0) goto done;
    XlsxSheetRef refs[SH_MAX_SHEETS];
    int nrefs = 0, active = 0;
    if (xparse_workbook((const char *)wbxml, wblen, refs, &nrefs, &active, err, errcap) != 0) goto done;
    if (xread_part_opt(&arc, "xl/_rels/workbook.xml.rels", &rels, &relslen, err, errcap) != 0) goto done;
    if (rels && relslen) xresolve_rels((const char *)rels, relslen, refs, nrefs);
    for (int i = 0; i < nrefs; i++) {
        char target[256];
        if (refs[i].target[0]) snprintf(target, sizeof(target), "%s", refs[i].target);
        else snprintf(target, sizeof(target), "xl/worksheets/sheet%d.xml", i + 1);
        uint8_t *wsxml = NULL;
        size_t wslen = 0;
        int rd = xread_part_opt(&arc, target, &wsxml, &wslen, err, errcap);
        if (rd != 0) {
            if (err && !err[0]) xerr(err, errcap, "missing worksheet part %s", target);
            free(wsxml);
            goto done;
        }
        char uniq[64];
        xunique_sheet_name(&tmp, refs[i].name, i, uniq, sizeof(uniq));
        int idx = -1;
        if (sh_doc_add_sheet(&tmp, uniq, &idx, err, errcap) != 0) { free(wsxml); goto done; }
        if (wsxml && wslen) {
            if (xparse_sheet((const char *)wsxml, wslen, &tmp, idx, &styles, &sst, err, errcap) != 0) {
                free(wsxml);
                goto done;
            }
        }
        free(wsxml);
    }
    if (tmp.nsheets <= 0) {
        xerr(err, errcap, "workbook contains no usable sheets");
        goto done;
    }
    if (active < 0 || active >= tmp.nsheets) active = 0;
    tmp.active = active;
    sh_recalc(&tmp);
    sh_doc_free(d);
    *d = tmp;
    memset(&tmp, 0, sizeof(tmp));
    rc = 0;
done:
    sh_doc_free(&tmp);
    free(wbxml);
    free(rels);
    free(stylesxml);
    free(sstxml);
    xsst_free(&sst);
    archive_close(&arc);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Export                                                             */
/* ------------------------------------------------------------------ */

static void xappend_escaped(PcBuf *b, const char *s, size_t n, int attr)
{
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
        case '&': XAPP(b, "&amp;"); break;
        case '<': XAPP(b, "&lt;"); break;
        case '>': XAPP(b, "&gt;"); break;
        case '"': XAPP(b, "&quot;"); break;
        case '\'': pc_buf_append(b, attr ? "&#39;" : "&apos;", attr ? 5 : 6); break;
        case '\n': if (attr) XAPP(b, "&#10;"); else pc_buf_appendc(b, '\n'); break;
        case '\r': if (attr) XAPP(b, "&#13;"); else XAPP(b, "&#13;"); break;
        case '\t': if (attr) XAPP(b, "&#9;"); else pc_buf_appendc(b, '\t'); break;
        default: pc_buf_appendc(b, (char)c); break;
        }
    }
}

static int xfmt_style(int fmt)
{
    switch (fmt) {
    case SH_FMT_TEXT: return 1;
    case SH_FMT_NUMBER: return 2;
    case SH_FMT_DATE: return 3;
    default: return 0;
    }
}

static int xcell_has_content(const ShCell *c)
{
    if (!c) return 0;
    if (c->raw && c->raw[0]) return 1;
    return c->fmt != SH_FMT_GENERAL;
}

static void xnum_text(double v, char *out, size_t cap)
{
    if (!isfinite(v)) { snprintf(out, cap, "0"); return; }
    snprintf(out, cap, "%.15g", v);
}

static void xappend_cell(PcBuf *b, const ShCell *c, int row, int col)
{
    char cref[32], colname[16], numbuf[64];
    xcol_name(col, colname, sizeof(colname));
    snprintf(cref, sizeof(cref), "%s%d", colname, row + 1);
    int style = c ? xfmt_style(c->fmt) : 0;
    const char *raw = (c && c->raw) ? c->raw : "";
    if (raw[0] == '=') {
        int kind = c ? c->kind : SH_VAL_EMPTY;
        const char *tattr = NULL;
        const char *cached = NULL;
        if (kind == SH_VAL_STR) { tattr = "str"; cached = c->disp ? c->disp : ""; }
        else if (kind == SH_VAL_BOOL) { tattr = "b"; cached = (c->num != 0.0) ? "1" : "0"; }
        else if (kind == SH_VAL_ERR) { tattr = "e"; cached = sh_err_text(c->err); }
        else if (kind == SH_VAL_NUM) {
            xnum_text((style == 3) ? c->num + 25569.0 : c->num, numbuf, sizeof(numbuf));
            cached = numbuf;
        }
        pc_buf_appendf(b, "<c r=\"%s\"", cref);
        if (style) pc_buf_appendf(b, " s=\"%d\"", style);
        if (tattr) pc_buf_appendf(b, " t=\"%s\"", tattr);
        XAPP(b, "><f>");
        xappend_escaped(b, raw + 1, strlen(raw + 1), 0);
        XAPP(b, "</f>");
        if (cached) {
            XAPP(b, "<v>");
            xappend_escaped(b, cached, strlen(cached), 0);
            XAPP(b, "</v>");
        }
        XAPP(b, "</c>");
        return;
    }
    if (!raw[0]) {
        if (style) pc_buf_appendf(b, "<c r=\"%s\" s=\"%d\"/>", cref, style);
        return;
    }
    if (c->fmt == SH_FMT_TEXT) {
        pc_buf_appendf(b, "<c r=\"%s\"", cref);
        if (style) pc_buf_appendf(b, " s=\"%d\"", style);
        XAPP(b, " t=\"inlineStr\"><is><t xml:space=\"preserve\">");
        xappend_escaped(b, raw, strlen(raw), 0);
        XAPP(b, "</t></is></c>");
        return;
    }
    if (c->fmt == SH_FMT_DATE) {
        double serial = 0;
        int known = 0;
        if (sh_date_to_serial(raw, &serial) == 0) known = 1;
        else if (tp_parse_number(raw, &serial) == 0) known = 1;
        if (known) {
            xnum_text(serial + 25569.0, numbuf, sizeof(numbuf));
            pc_buf_appendf(b, "<c r=\"%s\" s=\"%d\"><v>%s</v></c>", cref, style ? style : 3, numbuf);
            return;
        }
    }
    double num = 0;
    if (tp_parse_number(raw, &num) == 0) {
        pc_buf_appendf(b, "<c r=\"%s\"", cref);
        if (style) pc_buf_appendf(b, " s=\"%d\"", style);
        XAPP(b, "><v>");
        xappend_escaped(b, raw, strlen(raw), 0);
        XAPP(b, "</v></c>");
        return;
    }
    pc_buf_appendf(b, "<c r=\"%s\"", cref);
    if (style) pc_buf_appendf(b, " s=\"%d\"", style);
    XAPP(b, " t=\"inlineStr\"><is><t xml:space=\"preserve\">");
    xappend_escaped(b, raw, strlen(raw), 0);
    XAPP(b, "</t></is></c>");
}

static void xbuild_worksheet(const ShSheet *s, PcBuf *b)
{
    int maxr = -1, maxc = -1;
    for (int r = 0; r < s->rows; r++) {
        for (int c = 0; c < s->cols; c++) {
            const ShCell *cell = s->cells[r * s->cols + c];
            if (!xcell_has_content(cell)) continue;
            if (r > maxr) maxr = r;
            if (c > maxc) maxc = c;
        }
    }
    char ref1[32], ref2[32], col1[16], col2[16];
    if (maxr < 0) {
        snprintf(ref1, sizeof(ref1), "A1");
        snprintf(ref2, sizeof(ref2), "A1");
    } else {
        xcol_name(0, col1, sizeof(col1));
        xcol_name(maxc, col2, sizeof(col2));
        snprintf(ref1, sizeof(ref1), "%s1", col1);
        snprintf(ref2, sizeof(ref2), "%s%d", col2, maxr + 1);
    }
    XAPP(b,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
        "<dimension ref=\"");
    pc_buf_append(b, ref1, strlen(ref1));
    pc_buf_appendc(b, ':');
    pc_buf_append(b, ref2, strlen(ref2));
    XAPP(b,
        "\"/><sheetViews><sheetView workbookViewId=\"0\"/></sheetViews>"
        "<sheetFormatPr defaultRowHeight=\"15\"/>");
    int anycol = 0;
    for (int c = 0; c < s->cols; c++) if (s->colw[c] != SH_DEFAULT_COLW) { anycol = 1; break; }
    if (!anycol) {
        XAPP(b, "<cols/>");
    } else {
        XAPP(b, "<cols>");
        for (int c = 0; c < s->cols; c++) {
            if (s->colw[c] == SH_DEFAULT_COLW) continue;
            double wd = ((double)s->colw[c] - 5.0) / 7.0;
            if (wd < 1.0) wd = 1.0;
            pc_buf_appendf(b, "<col min=\"%d\" max=\"%d\" width=\"%.2f\" customWidth=\"1\"/>", c + 1,
                           c + 1, wd);
        }
        XAPP(b, "</cols>");
    }
    XAPP(b, "<sheetData>");
    for (int r = 0; r <= maxr; r++) {
        int hascell = 0;
        for (int c = 0; c <= maxc; c++) {
            if (xcell_has_content(s->cells[r * s->cols + c])) { hascell = 1; break; }
        }
        int customh = (r < s->rows && s->rowh[r] != SH_DEFAULT_ROWH);
        if (!hascell && !customh) continue;
        pc_buf_appendf(b, "<row r=\"%d\"", r + 1);
        if (customh) {
            double ht = (double)s->rowh[r] * 0.75;
            pc_buf_appendf(b, " ht=\"%.2f\" customHeight=\"1\"", ht);
        }
        if (!hascell) {
            XAPP(b, "/>");
            continue;
        }
        XAPP(b, ">");
        for (int c = 0; c <= maxc; c++) {
            const ShCell *cell = s->cells[r * s->cols + c];
            if (!xcell_has_content(cell)) continue;
            xappend_cell(b, cell, r, c);
        }
        XAPP(b, "</row>");
    }
    XAPP(b, "</sheetData></worksheet>\n");
}

int tp_xlsx_write_blob(const ShDoc *d, uint8_t **out, size_t *out_len, char *err, size_t errcap)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (err && errcap) err[0] = '\0';
    if (!out || !out_len) return -1;
    if (!d || d->nsheets <= 0) { xerr(err, errcap, "workbook has no sheets"); return -1; }
    if (d->nsheets > SH_MAX_SHEETS) { xerr(err, errcap, "too many sheets"); return -1; }
    PcBuf ctypes, roots, workbook, wbrels, styles;
    pc_buf_init(&ctypes); pc_buf_init(&roots); pc_buf_init(&workbook);
    pc_buf_init(&wbrels); pc_buf_init(&styles);
    PcBuf sheets[SH_MAX_SHEETS];
    for (int i = 0; i < d->nsheets; i++) pc_buf_init(&sheets[i]);
    int failed = 0;
    XAPP(&ctypes,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
        "<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>");
    for (int i = 0; i < d->nsheets; i++)
        pc_buf_appendf(&ctypes,
            "<Override PartName=\"/xl/worksheets/sheet%d.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>",
            i + 1);
    XAPP(&ctypes, "</Types>\n");
    XAPP(&roots,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
        "</Relationships>\n");
    int active = d->active;
    if (active < 0 || active >= d->nsheets) active = 0;
    XAPP(&workbook,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
        "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
        "<workbookPr/>");
    pc_buf_appendf(&workbook, "<bookViews><workbookView activeTab=\"%d\"/></bookViews><sheets>", active);
    for (int i = 0; i < d->nsheets; i++) {
        const char *name = d->sheets[i].name[0] ? d->sheets[i].name : "Sheet";
        XAPP(&workbook, "<sheet name=\"");
        xappend_escaped(&workbook, name, strlen(name), 1);
        pc_buf_appendf(&workbook, "\" sheetId=\"%d\" r:id=\"rId%d\"/>", i + 1, i + 1);
    }
    XAPP(&workbook, "</sheets></workbook>\n");
    XAPP(&wbrels,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
    for (int i = 0; i < d->nsheets; i++)
        pc_buf_appendf(&wbrels,
            "<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet%d.xml\"/>",
            i + 1, i + 1);
    pc_buf_appendf(&wbrels,
        "<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>",
        d->nsheets + 1);
    XAPP(&wbrels, "</Relationships>\n");
    XAPP(&styles,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
        "<numFmts count=\"1\"><numFmt numFmtId=\"164\" formatCode=\"yyyy-mm-dd\"/></numFmts>"
        "<fonts count=\"1\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font></fonts>"
        "<fills count=\"2\"><fill><patternFill patternType=\"none\"/></fill>"
        "<fill><patternFill patternType=\"gray125\"/></fill></fills>"
        "<borders count=\"1\"><border><left/><right/><top/><bottom/><diagonal/></border></borders>"
        "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>"
        "<cellXfs count=\"4\">"
        "<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/>"
        "<xf numFmtId=\"49\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\" applyNumberFormat=\"1\"/>"
        "<xf numFmtId=\"2\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\" applyNumberFormat=\"1\"/>"
        "<xf numFmtId=\"164\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\" applyNumberFormat=\"1\"/>"
        "</cellXfs>"
        "<cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles>"
        "</styleSheet>\n");
    for (int i = 0; i < d->nsheets && !failed; i++) xbuild_worksheet(&d->sheets[i], &sheets[i]);
    char sheet_names[SH_MAX_SHEETS][48];
    for (int i = 0; i < d->nsheets; i++) snprintf(sheet_names[i], sizeof(sheet_names[i]),
                                                   "xl/worksheets/sheet%d.xml", i + 1);
    ZipPackEntry entries[24];
    uint8_t *owned[24];
    int nent = 0;
    memset(owned, 0, sizeof(owned));
    if (ctypes.s == NULL || roots.s == NULL || workbook.s == NULL || wbrels.s == NULL || styles.s == NULL)
        failed = 1;
    for (int i = 0; i < d->nsheets && !failed; i++) if (sheets[i].s == NULL) failed = 1;
    if (!failed) {
#define XADD(name_, buf_) do { \
            size_t n_ = 0; uint8_t *p_ = (uint8_t *)pc_buf_take(&(buf_), &n_); \
            if (!p_) { failed = 1; break; } \
            entries[nent].name = (name_); entries[nent].data = p_; entries[nent].len = n_; \
            owned[nent] = p_; nent++; \
        } while (0)
        XADD("[Content_Types].xml", ctypes);
        XADD("_rels/.rels", roots);
        XADD("xl/workbook.xml", workbook);
        XADD("xl/_rels/workbook.xml.rels", wbrels);
        XADD("xl/styles.xml", styles);
        for (int i = 0; i < d->nsheets && !failed; i++) XADD(sheet_names[i], sheets[i]);
#undef XADD
    }
    for (int i = 0; i < d->nsheets; i++) pc_buf_free(&sheets[i]);
    pc_buf_free(&ctypes); pc_buf_free(&roots); pc_buf_free(&workbook);
    pc_buf_free(&wbrels); pc_buf_free(&styles);
    if (failed || nent < 6) {
        for (int i = 0; i < nent; i++) free(owned[i]);
        if (err && !err[0]) xerr(err, errcap, "out of memory building the .xlsx package");
        return -1;
    }
    uint8_t *blob = NULL;
    size_t blen = 0;
    int rc = archive_zip_pack(entries, nent, &blob, &blen, err, errcap);
    for (int i = 0; i < nent; i++) free(owned[i]);
    if (rc != 0) return -1;
    *out = blob;
    *out_len = blen;
    return 0;
}

int tp_xlsx_export(const ShDoc *d, const char *path, char *err, size_t errcap)
{
    uint8_t *blob = NULL;
    size_t len = 0;
    if (tp_xlsx_write_blob(d, &blob, &len, err, errcap) != 0) return -1;
    int rc = pc_write_file_atomic(path, blob, len, err, errcap);
    free(blob);
    return rc;
}
