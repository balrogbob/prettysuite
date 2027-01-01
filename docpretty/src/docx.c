/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* docx.c - docpretty .docx export (Office Open XML WordprocessingML) using
 * mdpretty's Markdown AST and shrinkpretty's reusable in-memory ZIP writer. */
#include "doc.h"
#include "md.h"
#include "pc.h"
#include "archive.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DX_APPEND(b, s) ((b)->err[0] ? -1 : (pc_buf_append((b)->buf, (s), strlen(s)) != 0 ? dx_oom(b) : 0))

typedef struct {
    PcBuf *buf;
    PcBuf body;
    char **links;
    int nlinks, clinks;
    int *nums;
    int *starts;
    int nnums, cnums;
    char err[256];
} Dxb;

static int dx_oom(Dxb *b)
{
    if (!b->err[0]) snprintf(b->err, sizeof(b->err), "out of memory");
    return -1;
}

static void dx_esc_buf(Dxb *b, PcBuf *out, const char *s, size_t n)
{
    if (b->err[0] || !s) return;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
        case '&': if (pc_buf_append(out, "&amp;", 5) != 0) dx_oom(b); break;
        case '<': if (pc_buf_append(out, "&lt;", 4) != 0) dx_oom(b); break;
        case '>': if (pc_buf_append(out, "&gt;", 4) != 0) dx_oom(b); break;
        case '"': if (pc_buf_append(out, "&quot;", 6) != 0) dx_oom(b); break;
        case '\'': if (pc_buf_append(out, "&apos;", 6) != 0) dx_oom(b); break;
        default:
            if (c < 0x20 && c != '\t' && c != '\n' && c != '\r') c = ' ';
            if (pc_buf_appendc(out, (char)c) != 0) dx_oom(b);
            break;
        }
    }
}

static void dx_esc(PcBuf *out, const char *s, size_t n)
{
    Dxb tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.buf = out;
    dx_esc_buf(&tmp, out, s, n);
}

static void dx_printf(Dxb *b, const char *fmt, ...)
{
    if (b->err[0]) return;
    char stack[1024];
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(stack, sizeof(stack), fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); dx_oom(b); return; }
    if ((size_t)n < sizeof(stack)) {
        if (pc_buf_append(b->buf, stack, (size_t)n) != 0) dx_oom(b);
    } else {
        char *heap = (char *)malloc((size_t)n + 1);
        if (!heap) { va_end(ap2); dx_oom(b); return; }
        vsnprintf(heap, (size_t)n + 1, fmt, ap2);
        if (pc_buf_append(b->buf, heap, (size_t)n) != 0) dx_oom(b);
        free(heap);
    }
    va_end(ap2);
}

#define S(b, lit) dx_printf((b), "%s", (lit))

typedef struct {
    int bold, italic, strike, code, link;
} InlStyle;

static int dx_add_link(Dxb *b, const char *url)
{
    if (b->nlinks == b->clinks) {
        int nc = b->clinks ? b->clinks * 2 : 8;
        char **nl = (char **)realloc(b->links, sizeof(char *) * (size_t)nc);
        if (!nl) { dx_oom(b); return 0; }
        b->links = nl; b->clinks = nc;
    }
    b->links[b->nlinks] = (char *)malloc(strlen(url) + 1);
    if (!b->links[b->nlinks]) { dx_oom(b); return 0; }
    strcpy(b->links[b->nlinks], url);
    b->nlinks++;
    return b->nlinks;
}

static int dx_add_ordered(Dxb *b, int start)
{
    if (b->nnums == b->cnums) {
        int nc = b->cnums ? b->cnums * 2 : 8;
        int *nn = (int *)realloc(b->nums, sizeof(int) * (size_t)nc);
        if (!nn) { dx_oom(b); return 2; }
        b->nums = nn;
        int *ns = (int *)realloc(b->starts, sizeof(int) * (size_t)nc);
        if (!ns) { dx_oom(b); return 2; }
        b->starts = ns;
        b->cnums = nc;
    }
    b->nums[b->nnums] = 3 + b->nnums;
    b->starts[b->nnums] = start > 0 ? start : 1;
    b->nnums++;
    return b->nums[b->nnums - 1];
}

static void dx_run(Dxb *b, const char *text, size_t len, InlStyle st)
{
    if (!text) return;
    S(b, "<w:r>");
    int has_props = st.bold || st.italic || st.strike || st.code || st.link;
    if (has_props) {
        S(b, "<w:rPr>");
        if (st.link) S(b, "<w:rStyle w:val=\"Hyperlink\"/>");
        if (st.code) S(b, "<w:rFonts w:ascii=\"Consolas\" w:hAnsi=\"Consolas\"/><w:sz w:val=\"20\"/><w:szCs w:val=\"20\"/><w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"F2F2F2\"/>");
        if (st.bold) S(b, "<w:b/>");
        if (st.italic) S(b, "<w:i/>");
        if (st.strike) S(b, "<w:strike/>");
        if (st.link) S(b, "<w:color w:val=\"B34523\"/><w:u w:val=\"single\"/>");
        S(b, "</w:rPr>");
    }
    size_t start = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i == len || text[i] == '\n') {
            if (i > start) {
                S(b, "<w:t xml:space=\"preserve\">");
                dx_esc(&b->body, text + start, i - start);
                S(b, "</w:t>");
            }
            if (i < len) S(b, "<w:br/>");
            start = i + 1;
        }
    }
    if (len == 0) S(b, "<w:t xml:space=\"preserve\"></w:t>");
    S(b, "</w:r>");
}

static void dx_inlines(Dxb *b, MdInline *in, InlStyle st)
{
    for (; in && !b->err[0]; in = in->next) {
        switch (in->kind) {
        case MD_IN_TEXT:
            dx_run(b, in->text ? in->text : "", in->text ? strlen(in->text) : 0, st);
            break;
        case MD_IN_CODE: {
            InlStyle s2 = st; s2.code = 1;
            dx_run(b, in->text ? in->text : "", in->text ? strlen(in->text) : 0, s2);
            break;
        }
        case MD_IN_EM: {
            InlStyle s2 = st; s2.italic = 1;
            dx_inlines(b, in->children, s2);
            break;
        }
        case MD_IN_STRONG: {
            InlStyle s2 = st; s2.bold = 1;
            dx_inlines(b, in->children, s2);
            break;
        }
        case MD_IN_STRIKE: {
            InlStyle s2 = st; s2.strike = 1;
            dx_inlines(b, in->children, s2);
            break;
        }
        case MD_IN_LINK:
            if (in->url && in->url[0]) {
                int rid = dx_add_link(b, in->url);
                if (!b->err[0] && rid > 0) {
                    dx_printf(b, "<w:hyperlink r:id=\"rId%d\" w:history=\"1\">", 3 + rid - 1);
                    InlStyle s2 = st; s2.link = 1;
                    dx_inlines(b, in->children, s2);
                    S(b, "</w:hyperlink>");
                }
            } else {
                dx_inlines(b, in->children, st);
            }
            break;
        case MD_IN_IMAGE: {
            char alt[512] = "";
            if (in->children) md_plain_text(in->children, alt, sizeof(alt));
            if (!alt[0] && in->text) snprintf(alt, sizeof(alt), "%s", in->text);
            char label[640];
            snprintf(label, sizeof(label), "[image: %s]", alt[0] ? alt : "embedded image");
            InlStyle s2 = st; s2.italic = 1;
            dx_run(b, label, strlen(label), s2);
            break;
        }
        case MD_IN_BREAK:
            S(b, "<w:r><w:br/></w:r>");
            break;
        }
    }
}

static void dx_p_start(Dxb *b, const char *style, int ilvl, int numid, const char *jc)
{
    S(b, "<w:p>");
    if (style || numid || jc) {
        S(b, "<w:pPr>");
        if (style) dx_printf(b, "<w:pStyle w:val=\"%s\"/>", style);
        if (numid) dx_printf(b, "<w:numPr><w:ilvl w:val=\"%d\"/><w:numId w:val=\"%d\"/></w:numPr>", ilvl, numid);
        if (jc) dx_printf(b, "<w:jc w:val=\"%s\"/>", jc);
        S(b, "</w:pPr>");
    }
}

static void dx_paragraph(Dxb *b, MdInline *in, const char *style, int ilvl, int numid,
                         const char *jc, int task)
{
    dx_p_start(b, style, ilvl, numid, jc);
    if (task >= 0) dx_run(b, task ? "[x] " : "[ ] ", 4, (InlStyle){0});
    InlStyle st;
    memset(&st, 0, sizeof(st));
    dx_inlines(b, in, st);
    S(b, "</w:p>");
}

static void dx_blocks(Dxb *b, MdBlock *blk, int quote, int listlevel);

static void dx_list(Dxb *b, MdBlock *list, int level, int quote)
{
    if (!list) return;
    int numid = 1;
    if (list->ordered) numid = dx_add_ordered(b, list->start);
    for (MdBlock *item = list->children; item && !b->err[0]; item = item->next) {
        if (item->kind != MD_BLOCK_LIST_ITEM) {
            dx_blocks(b, item, quote, level);
            continue;
        }
        int emitted = 0;
        for (MdBlock *c = item->children; c && !b->err[0]; c = c->next) {
            if (c->kind == MD_BLOCK_LIST) {
                dx_list(b, c, level + 1, quote);
            } else if (c->kind == MD_BLOCK_PARAGRAPH) {
                dx_paragraph(b, c->inlines, "ListParagraph", level, numid, NULL, emitted ? -1 : item->task);
                emitted = 1;
            } else {
                dx_blocks(b, c, quote, level);
            }
        }
        if (!emitted && !item->children) {
            dx_p_start(b, "ListParagraph", level, numid, NULL);
            if (item->task >= 0) dx_run(b, item->task ? "[x] " : "[ ] ", 4, (InlStyle){0});
            S(b, "</w:p>");
        }
    }
}

static void dx_table(Dxb *b, MdTable *t)
{
    if (!t || t->ncols <= 0) return;
    int cols = t->ncols;
    int rows = t->nrows + 1;
    int total = 9000;
    int colw = total / cols;
    if (colw < 300) colw = 300;
    dx_printf(b, "<w:tbl><w:tblPr><w:tblW w:w=\"%d\" w:type=\"dxa\"/><w:tblBorders>"
                 "<w:top w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"B0B0B0\"/>"
                 "<w:left w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"B0B0B0\"/>"
                 "<w:bottom w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"B0B0B0\"/>"
                 "<w:right w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"B0B0B0\"/>"
                 "<w:insideH w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"B0B0B0\"/>"
                 "<w:insideV w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"B0B0B0\"/>"
                 "</w:tblBorders><w:tblCellMar><w:top w:w=\"60\" w:type=\"dxa\"/>"
                 "<w:left w:w=\"100\" w:type=\"dxa\"/><w:bottom w:w=\"60\" w:type=\"dxa\"/>"
                 "<w:right w:w=\"100\" w:type=\"dxa\"/></w:tblCellMar></w:tblPr><w:tblGrid>", total);
    for (int j = 0; j < cols; j++) dx_printf(b, "<w:gridCol w:w=\"%d\"/>", colw);
    S(b, "</w:tblGrid>");
    for (int i = 0; i < rows && !b->err[0]; i++) {
        S(b, "<w:tr>");
        if (i == 0) S(b, "<w:trPr><w:tblHeader/></w:trPr>");
        for (int j = 0; j < cols; j++) {
            MdTableCell *cell = &t->cells[i * cols + j];
            const char *jc = cell->align == MD_ALIGN_CENTER ? "center" : (cell->align == MD_ALIGN_RIGHT ? "right" : "left");
            dx_printf(b, "<w:tc><w:tcPr><w:tcW w:w=\"%d\" w:type=\"dxa\"/><w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"%s\"/></w:tcPr>"
                         "<w:p><w:pPr><w:pStyle w:val=\"TableText\"/><w:jc w:val=\"%s\"/></w:pPr>",
                      colw, i == 0 ? "F2ECE4" : "FFFFFF", jc);
            InlStyle st;
            memset(&st, 0, sizeof(st));
            st.bold = (i == 0);
            dx_inlines(b, cell->inlines, st);
            S(b, "</w:p></w:tc>");
        }
        S(b, "</w:tr>");
    }
    S(b, "</w:tbl><w:p/>");
}

static void dx_blocks(Dxb *b, MdBlock *blk, int quote, int listlevel)
{
    for (; blk && !b->err[0]; blk = blk->next) {
        switch (blk->kind) {
        case MD_BLOCK_DOCUMENT:
            dx_blocks(b, blk->children, quote, listlevel);
            break;
        case MD_BLOCK_HEADING: {
            int lvl = blk->level < 1 ? 1 : (blk->level > 6 ? 6 : blk->level);
            char style[16];
            snprintf(style, sizeof(style), "Heading%d", lvl);
            dx_paragraph(b, blk->inlines, style, 0, 0, NULL, -1);
            break;
        }
        case MD_BLOCK_PARAGRAPH:
            dx_paragraph(b, blk->inlines, quote ? "Quote" : NULL, 0, 0, NULL, -1);
            break;
        case MD_BLOCK_CODE: {
            const char *text = blk->text ? blk->text : "";
            const char *p = text;
            if (!*p) {
                dx_paragraph(b, NULL, "CodeBlock", 0, 0, NULL, -1);
                break;
            }
            for (;;) {
                const char *nl = strchr(p, '\n');
                size_t n = nl ? (size_t)(nl - p) : strlen(p);
                dx_p_start(b, "CodeBlock", 0, 0, NULL);
                InlStyle st; memset(&st, 0, sizeof(st));
                dx_run(b, p, n, st);
                S(b, "</w:p>");
                if (!nl) break;
                p = nl + 1;
                if (!*p) break;
            }
            break;
        }
        case MD_BLOCK_QUOTE:
            if (blk->children) dx_blocks(b, blk->children, 1, listlevel);
            else dx_paragraph(b, NULL, "Quote", 0, 0, NULL, -1);
            break;
        case MD_BLOCK_LIST:
            dx_list(b, blk, listlevel, quote);
            break;
        case MD_BLOCK_LIST_ITEM:
            /* stray list item (normally handled inside dx_list) */
            dx_paragraph(b, blk->inlines, "ListParagraph", listlevel, 1, NULL, blk->task);
            break;
        case MD_BLOCK_HR:
            S(b, "<w:p><w:pPr><w:pStyle w:val=\"HorizontalRule\"/></w:pPr></w:p>");
            break;
        case MD_BLOCK_TABLE:
            dx_table(b, blk->table);
            break;
        }
    }
}

static const char *DX_CONTENT_TYPES =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
    "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
    "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
    "<Default Extension=\"txt\" ContentType=\"text/plain\"/>"
    "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>"
    "<Override PartName=\"/word/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml\"/>"
    "<Override PartName=\"/word/numbering.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.numbering+xml\"/>"
    "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
    "<Override PartName=\"/docProps/app.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.extended-properties+xml\"/>"
    "</Types>";

static const char *DX_ROOT_RELS =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
    "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
    "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
    "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/extended-properties\" Target=\"docProps/app.xml\"/>"
    "</Relationships>";

static const char *DX_STYLES =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:docDefaults><w:rPrDefault><w:rPr><w:rFonts w:ascii=\"Georgia\" w:hAnsi=\"Georgia\" w:cs=\"Georgia\"/><w:sz w:val=\"22\"/><w:szCs w:val=\"22\"/><w:lang w:val=\"en-US\"/></w:rPr></w:rPrDefault>"
    "<w:pPrDefault><w:pPr><w:spacing w:after=\"140\" w:line=\"276\" w:lineRule=\"auto\"/></w:pPr></w:pPrDefault></w:docDefaults>"
    "<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name w:val=\"Normal\"/><w:qFormat/></w:style>"
    "<w:style w:type=\"paragraph\" w:styleId=\"Heading1\"><w:name w:val=\"heading 1\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/><w:pPr><w:keepNext/><w:spacing w:before=\"320\" w:after=\"140\"/><w:outlineLvl w:val=\"0\"/></w:pPr><w:rPr><w:b/><w:sz w:val=\"40\"/><w:szCs w:val=\"40\"/></w:rPr></w:style>"
    "<w:style w:type=\"paragraph\" w:styleId=\"Heading2\"><w:name w:val=\"heading 2\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/><w:pPr><w:keepNext/><w:spacing w:before=\"280\" w:after=\"120\"/><w:outlineLvl w:val=\"1\"/></w:pPr><w:rPr><w:b/><w:sz w:val=\"32\"/><w:szCs w:val=\"32\"/></w:rPr></w:style>"
    "<w:style w:type=\"paragraph\" w:styleId=\"Heading3\"><w:name w:val=\"heading 3\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/><w:pPr><w:keepNext/><w:spacing w:before=\"240\" w:after=\"100\"/><w:outlineLvl w:val=\"2\"/></w:pPr><w:rPr><w:b/><w:sz w:val=\"28\"/><w:szCs w:val=\"28\"/></w:rPr></w:style>"
    "<w:style w:type=\"paragraph\" w:styleId=\"Heading4\"><w:name w:val=\"heading 4\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/><w:pPr><w:keepNext/><w:spacing w:before=\"200\" w:after=\"80\"/><w:outlineLvl w:val=\"3\"/></w:pPr><w:rPr><w:b/><w:sz w:val=\"24\"/><w:szCs w:val=\"24\"/></w:rPr></w:style>"
    "<w:style w:type=\"paragraph\" w:styleId=\"Heading5\"><w:name w:val=\"heading 5\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/><w:pPr><w:keepNext/><w:spacing w:before=\"160\" w:after=\"60\"/><w:outlineLvl w:val=\"4\"/></w:pPr><w:rPr><w:b/><w:sz w:val=\"22\"/><w:szCs w:val=\"22\"/></w:rPr></w:style>"
    "<w:style w:type=\"paragraph\" w:styleId=\"Heading6\"><w:name w:val=\"heading 6\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/><w:pPr><w:keepNext/><w:spacing w:before=\"160\" w:after=\"60\"/><w:outlineLvl w:val=\"5\"/></w:pPr><w:rPr><w:b/><w:i/><w:color w:val=\"555555\"/><w:sz w:val=\"22\"/><w:szCs w:val=\"22\"/></w:rPr></w:style>"
    "<w:style w:type=\"paragraph\" w:styleId=\"CodeBlock\"><w:name w:val=\"Code Block\"/><w:basedOn w:val=\"Normal\"/><w:qFormat/><w:pPr><w:spacing w:before=\"0\" w:after=\"0\" w:line=\"240\" w:lineRule=\"auto\"/><w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"F2F2F2\"/><w:ind w:left=\"180\" w:right=\"180\"/></w:pPr><w:rPr><w:rFonts w:ascii=\"Consolas\" w:hAnsi=\"Consolas\"/><w:sz w:val=\"19\"/><w:szCs w:val=\"19\"/></w:rPr></w:style>"
    "<w:style w:type=\"paragraph\" w:styleId=\"Quote\"><w:name w:val=\"Quote\"/><w:basedOn w:val=\"Normal\"/><w:qFormat/><w:pPr><w:ind w:left=\"420\"/><w:pBdr><w:left w:val=\"single\" w:sz=\"18\" w:space=\"10\" w:color=\"C7522B\"/></w:pBdr><w:spacing w:before=\"80\" w:after=\"160\"/></w:pPr><w:rPr><w:i/></w:rPr></w:style>"
    "<w:style w:type=\"paragraph\" w:styleId=\"ListParagraph\"><w:name w:val=\"List Paragraph\"/><w:basedOn w:val=\"Normal\"/><w:qFormat/><w:pPr><w:spacing w:after=\"60\"/></w:pPr></w:style>"
    "<w:style w:type=\"paragraph\" w:styleId=\"TableText\"><w:name w:val=\"Table Text\"/><w:basedOn w:val=\"Normal\"/><w:pPr><w:spacing w:before=\"0\" w:after=\"0\" w:line=\"240\" w:lineRule=\"auto\"/></w:pPr><w:rPr><w:sz w:val=\"20\"/><w:szCs w:val=\"20\"/></w:rPr></w:style>"
    "<w:style w:type=\"paragraph\" w:styleId=\"HorizontalRule\"><w:name w:val=\"Horizontal Rule\"/><w:basedOn w:val=\"Normal\"/><w:pPr><w:pBdr><w:bottom w:val=\"single\" w:sz=\"6\" w:space=\"1\" w:color=\"B0B0B0\"/></w:pBdr><w:spacing w:after=\"160\"/></w:pPr></w:style>"
    "<w:style w:type=\"character\" w:styleId=\"Hyperlink\"><w:name w:val=\"Hyperlink\"/><w:basedOn w:val=\"DefaultParagraphFont\"/><w:uiPriority w:val=\"99\"/><w:unhideWhenUsed/><w:rPr><w:color w:val=\"B34523\"/><w:u w:val=\"single\"/></w:rPr></w:style>"
    "<w:style w:type=\"character\" w:default=\"1\" w:styleId=\"DefaultParagraphFont\"><w:name w:val=\"Default Paragraph Font\"/><w:uiPriority w:val=\"1\"/><w:semiHidden/><w:unhideWhenUsed/></w:style>"
    "</w:styles>";

static const char *DX_LVL_BULLET[3] = { "\xE2\x80\xA2", "o", "\xE2\x96\xAA" };

static void dx_build_numbering(Dxb *b, PcBuf *out)
{
    S(b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
         "<w:numbering xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">");
    for (int aid = 0; aid < 2; aid++) {
        dx_printf(b, "<w:abstractNum w:abstractNumId=\"%d\"><w:multiLevelType w:val=\"hybridMultilevel\"/>", aid);
        for (int lvl = 0; lvl < 4; lvl++) {
            int left = 720 + lvl * 360;
            int hang = 360;
            dx_printf(b, "<w:lvl w:ilvl=\"%d\"><w:start w:val=\"1\"/>", lvl);
            if (aid == 0) {
                dx_printf(b, "<w:numFmt w:val=\"bullet\"/><w:lvlText w:val=\"%s\"/><w:lvlJc w:val=\"left\"/>"
                             "<w:pPr><w:ind w:left=\"%d\" w:hanging=\"%d\"/></w:pPr>"
                             "<w:rPr><w:rFonts w:ascii=\"Arial\" w:hAnsi=\"Arial\" w:hint=\"default\"/></w:rPr></w:lvl>",
                          DX_LVL_BULLET[lvl < 3 ? lvl : 2], left, hang);
            } else {
                char text[32];
                snprintf(text, sizeof(text), "%%%d.", lvl + 1);
                dx_printf(b, "<w:numFmt w:val=\"decimal\"/><w:lvlText w:val=\"%s\"/><w:lvlJc w:val=\"left\"/>"
                             "<w:pPr><w:ind w:left=\"%d\" w:hanging=\"%d\"/></w:pPr></w:lvl>",
                          text, left, hang);
            }
        }
        S(b, "</w:abstractNum>");
    }
    S(b, "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num>"
         "<w:num w:numId=\"2\"><w:abstractNumId w:val=\"1\"/></w:num>");
    for (int i = 0; i < b->nnums; i++) {
        dx_printf(b, "<w:num w:numId=\"%d\"><w:abstractNumId w:val=\"1\"/><w:lvlOverride w:ilvl=\"0\">"
                     "<w:startOverride w:val=\"%d\"/></w:lvlOverride></w:num>",
                  b->nums[i], b->starts[i]);
    }
    S(b, "</w:numbering>");
    (void)out;
}

static void dx_core_title(PcBuf *out, const char *title)
{
    out->s = NULL; out->len = out->cap = 0;
    pc_buf_append(out,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\" "
        "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:dcterms=\"http://purl.org/dc/terms/\" "
        "xmlns:dcmitype=\"http://purl.org/dc/dcmitype/\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\">"
        "<dc:title>", strlen("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\" "
        "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:dcterms=\"http://purl.org/dc/terms/\" "
        "xmlns:dcmitype=\"http://purl.org/dc/dcmitype/\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\">"
        "<dc:title>"));
    dx_esc(out, title ? title : "Document", strlen(title ? title : "Document"));
    pc_buf_append(out,
        "</dc:title><dc:creator>Pretty Suite docpretty</dc:creator><cp:lastModifiedBy>Pretty Suite docpretty</cp:lastModifiedBy>"
        "<dcterms:created xsi:type=\"dcterms:W3CDTF\">2026-01-01T00:00:00Z</dcterms:created>"
        "<dcterms:modified xsi:type=\"dcterms:W3CDTF\">2026-01-01T00:00:00Z</dcterms:modified></cp:coreProperties>",
        strlen("</dc:title><dc:creator>Pretty Suite docpretty</dc:creator><cp:lastModifiedBy>Pretty Suite docpretty</cp:lastModifiedBy>"
        "<dcterms:created xsi:type=\"dcterms:W3CDTF\">2026-01-01T00:00:00Z</dcterms:created>"
        "<dcterms:modified xsi:type=\"dcterms:W3CDTF\">2026-01-01T00:00:00Z</dcterms:modified></cp:coreProperties>"));
}

int doc_export_docx(const char *markdown, size_t len, const char *title_hint,
                    unsigned char **out, size_t *out_len, char *err, size_t errcap)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (err && errcap) err[0] = '\0';
    if (!out || !out_len) return -1;
    MdDoc *doc = md_parse(markdown ? markdown : "", len);
    if (!doc) {
        if (err && errcap) snprintf(err, errcap, "cannot parse Markdown");
        return -1;
    }
    Dxb b;
    memset(&b, 0, sizeof(b));
    pc_buf_init(&b.body);
    b.buf = &b.body;
    if (doc->blocks) dx_blocks(&b, doc->blocks->children, 0, 0);
    if (!b.err[0] && b.body.len == 0) S(&b, "<w:p/>");

    PcBuf document, doc_rels, numbering, core, app, manifest;
    pc_buf_init(&document); pc_buf_init(&doc_rels); pc_buf_init(&numbering);
    pc_buf_init(&core); pc_buf_init(&app); pc_buf_init(&manifest);
    b.buf = &document;
    S(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
          "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
          "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><w:body>");
    if (b.body.len) dx_printf(&b, "%.*s", (int)b.body.len, b.body.s ? b.body.s : "");
    S(&b, "<w:sectPr><w:pgSz w:w=\"12240\" w:h=\"15840\"/>"
          "<w:pgMar w:top=\"1440\" w:right=\"1440\" w:bottom=\"1440\" w:left=\"1440\" "
          "w:header=\"720\" w:footer=\"720\" w:gutter=\"0\"/></w:sectPr></w:body></w:document>");
    if (!b.err[0]) {
        b.buf = &doc_rels;
        S(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
              "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
              "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
              "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/numbering\" Target=\"numbering.xml\"/>");
        for (int i = 0; i < b.nlinks; i++) {
            dx_printf(&b, "<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/hyperlink\" Target=\"", 3 + i);
            dx_esc(&doc_rels, b.links[i] ? b.links[i] : "", b.links[i] ? strlen(b.links[i]) : 0);
            S(&b, "\" TargetMode=\"External\"/>");
        }
        S(&b, "</Relationships>");
    }
    if (!b.err[0]) {
        b.buf = &numbering;
        dx_build_numbering(&b, &numbering);
    }
    if (!b.err[0]) {
        const char *title = (doc->title && doc->title[0]) ? doc->title : (title_hint && title_hint[0] ? title_hint : "Document");
        dx_core_title(&core, title);
        b.buf = &app;
        S(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
              "<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\" "
              "xmlns:vt=\"http://schemas.openxmlformats.org/officeDocument/2006/docPropsVTypes\">"
              "<Application>Pretty Suite docpretty</Application><AppVersion>1.0</AppVersion></Properties>");
        b.buf = &manifest;
        dx_printf(&b, "Pretty Suite docx export\napp=docpretty\ntitle=");
        dx_esc(&manifest, title, strlen(title));
        dx_printf(&b, "\ncreated=2026-01-01T00:00:00Z\n");
    }
    int rc = -1;
    if (!b.err[0]) {
        ZipPackEntry entries[12];
        int n = 0;
        manifest.s = manifest.s ? manifest.s : (char *)"";
        document.s = document.s ? document.s : (char *)"";
        doc_rels.s = doc_rels.s ? doc_rels.s : (char *)"";
        numbering.s = numbering.s ? numbering.s : (char *)"";
        core.s = core.s ? core.s : (char *)"";
        app.s = app.s ? app.s : (char *)"";
        entries[n++] = (ZipPackEntry){ "[Content_Types].xml", (const uint8_t *)DX_CONTENT_TYPES, strlen(DX_CONTENT_TYPES) };
        entries[n++] = (ZipPackEntry){ "_rels/.rels", (const uint8_t *)DX_ROOT_RELS, strlen(DX_ROOT_RELS) };
        entries[n++] = (ZipPackEntry){ "word/document.xml", (const uint8_t *)document.s, document.len };
        entries[n++] = (ZipPackEntry){ "word/styles.xml", (const uint8_t *)DX_STYLES, strlen(DX_STYLES) };
        entries[n++] = (ZipPackEntry){ "word/numbering.xml", (const uint8_t *)numbering.s, numbering.len };
        entries[n++] = (ZipPackEntry){ "word/_rels/document.xml.rels", (const uint8_t *)doc_rels.s, doc_rels.len };
        entries[n++] = (ZipPackEntry){ "docProps/core.xml", (const uint8_t *)core.s, core.len };
        entries[n++] = (ZipPackEntry){ "docProps/app.xml", (const uint8_t *)app.s, app.len };
        entries[n++] = (ZipPackEntry){ "docProps/pretty-manifest.txt", (const uint8_t *)manifest.s, manifest.len };
        uint8_t *packed = NULL;
        size_t packed_len = 0;
        char zerr[256] = "";
        if (archive_zip_pack(entries, n, &packed, &packed_len, zerr, sizeof(zerr)) == 0) {
            *out = packed;
            *out_len = packed_len;
            rc = 0;
        } else if (err && errcap) {
            snprintf(err, errcap, "%s", zerr[0] ? zerr : "ZIP packaging failed");
        }
    } else if (err && errcap) {
        snprintf(err, errcap, "%s", b.err);
    }
    for (int i = 0; i < b.nlinks; i++) free(b.links[i]);
    free(b.links);
    free(b.nums);
    free(b.starts);
    pc_buf_free(&manifest); pc_buf_free(&app); pc_buf_free(&core);
    pc_buf_free(&numbering); pc_buf_free(&doc_rels); pc_buf_free(&document);
    pc_buf_free(&b.body);
    md_free(doc);
    return rc;
}
