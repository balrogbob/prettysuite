/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* md_export.c - "export any supported document as Markdown": converts .docx
 * (extracting embedded images to PNG beside the output), raster images, and
 * Markdown/plain text files, appending a brief original-layout and resources
 * report. Uses stb_image (decoder already linked by mdpretty layout.c) and
 * stb_image_write for PNG encoding. */
#include "doc.h"
#include "md.h"
#include "pc.h"

#include "stb_image_write.h"
#include "stb_image.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned char *buf;
    size_t len, cap;
    int failed;
} PngSink;

static void png_sink_write(void *ctx, void *data, int size)
{
    PngSink *s = (PngSink *)ctx;
    if (s->failed || size <= 0) return;
    if (s->len + (size_t)size > s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 4096;
        while (nc < s->len + (size_t)size) nc *= 2;
        unsigned char *nb = (unsigned char *)realloc(s->buf, nc);
        if (!nb) { s->failed = 1; return; }
        s->buf = nb; s->cap = nc;
    }
    memcpy(s->buf + s->len, data, (size_t)size);
    s->len += (size_t)size;
}

int doc_write_image_png(const unsigned char *data, size_t len, const char *out_path,
                        int *width, int *height, int *channels, char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!data || !len || !out_path) {
        if (err && errcap) snprintf(err, errcap, "missing image data or output path");
        return -1;
    }
    if (len > 0x7FFFFFFFu) {
        if (err && errcap) snprintf(err, errcap, "image is too large to decode");
        return -1;
    }
    int w = 0, h = 0, comp = 0;
    if (!stbi_info_from_memory(data, (int)len, &w, &h, &comp)) {
        if (err && errcap) snprintf(err, errcap, "unsupported or corrupt image data");
        return -1;
    }
    int orig_comp = comp;
    int lw = 0, lh = 0, lc = 0;
    unsigned char *pixels = stbi_load_from_memory(data, (int)len, &lw, &lh, &lc, 4);
    if (!pixels) {
        if (err && errcap) snprintf(err, errcap, "image decode failed: %s", stbi_failure_reason() ? stbi_failure_reason() : "unknown");
        return -1;
    }
    PngSink sink;
    memset(&sink, 0, sizeof(sink));
    if (!stbi_write_png_to_func(png_sink_write, &sink, lw, lh, 4, pixels, lw * 4) || sink.failed || !sink.len) {
        free(sink.buf);
        stbi_image_free(pixels);
        if (err && errcap) snprintf(err, errcap, "PNG encoding failed");
        return -1;
    }
    stbi_image_free(pixels);
    int rc = pc_write_file_atomic(out_path, sink.buf, sink.len, err, errcap);
    free(sink.buf);
    if (rc != 0) return -1;
    if (width) *width = w;
    if (height) *height = h;
    if (channels) *channels = orig_comp;
    return 0;
}

static int ci_ends(const char *s, const char *suffix)
{
    size_t a = strlen(s), b = strlen(suffix);
    if (a < b) return 0;
    for (size_t i = 0; i < b; i++) {
        if (tolower((unsigned char)s[a - b + i]) != tolower((unsigned char)suffix[i])) return 0;
    }
    return 1;
}

static int contains_ci(const char *s, const char *needle)
{
    if (!s || !needle || !needle[0]) return 0;
    size_t nl = strlen(needle);
    for (const char *p = s; *p; p++) {
        size_t k = 0;
        while (k < nl && p[k] && tolower((unsigned char)p[k]) == tolower((unsigned char)needle[k])) k++;
        if (k == nl) return 1;
    }
    return 0;
}

static void image_format(const unsigned char *d, size_t n, char *out, size_t cap)
{
    if (n >= 8 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G') snprintf(out, cap, "PNG");
    else if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) snprintf(out, cap, "JPEG");
    else if (n >= 6 && (!memcmp(d, "GIF87a", 6) || !memcmp(d, "GIF89a", 6))) snprintf(out, cap, "GIF");
    else if (n >= 2 && d[0] == 'B' && d[1] == 'M') snprintf(out, cap, "BMP");
    else if (n >= 4 && ((d[0] == 'I' && d[1] == 'I' && d[2] == 42 && d[3] == 0) || (d[0] == 'M' && d[1] == 'M' && d[2] == 0 && d[3] == 42))) snprintf(out, cap, "TIFF");
    else if (n >= 12 && !memcmp(d, "RIFF", 4) && !memcmp(d + 8, "WEBP", 4)) snprintf(out, cap, "WebP");
    else if (n >= 4 && (d[0] == 'P' && d[1] >= '1' && d[1] <= '7' && (isspace(d[2]) || isspace(d[3])))) snprintf(out, cap, "Netpbm");
    else snprintf(out, cap, "image");
}

static void make_prefix(const char *output_path, char *prefix, size_t cap)
{
    const char *base = pc_basename(output_path);
    char stem[256];
    snprintf(stem, sizeof(stem), "%s", base ? base : "doc");
    char *dot = strrchr(stem, '.');
    if (dot && dot != stem) *dot = '\0';
    size_t j = 0;
    for (size_t i = 0; stem[i] && j + 2 < cap; i++) {
        unsigned char c = (unsigned char)stem[i];
        prefix[j++] = (isalnum(c) || c == '_' || c == '-') ? (char)c : '_';
    }
    if (!j) { snprintf(prefix, cap, "doc"); j = 3; }
    if (j + 8 < cap) snprintf(prefix + j, cap - j, "-image");
    else prefix[j] = '\0';
}

static int is_text_like(const unsigned char *d, size_t n)
{
    if (n == 0) return 1;
    size_t bad = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = d[i];
        if (c == 0) return 0;
        if (c < 0x20 && c != '\n' && c != '\r' && c != '\t' && c != '\f' && c != '\v') bad++;
    }
    return bad * 100 <= n;
}

static int append_report(PcBuf *out, const char *report)
{
    if (out->len > 0) {
        if (out->len < 2 || out->s[out->len - 1] != '\n') pc_buf_appendc(out, '\n');
        if (out->len < 2 || out->s[out->len - 2] != '\n') pc_buf_appendc(out, '\n');
        pc_buf_append(out, "---\n\n", 5);
    }
    if (pc_buf_append(out, report, strlen(report)) != 0) return -1;
    if (out->len == 0 || out->s[out->len - 1] != '\n') pc_buf_appendc(out, '\n');
    return 0;
}

static int export_docx(const char *input, const char *output, char *err, size_t errcap)
{
    char outdir[2048];
    pc_dirname(output, outdir, sizeof(outdir));
    if (!outdir[0]) snprintf(outdir, sizeof(outdir), ".");
    if (!pc_file_exists(input)) {
        if (err && errcap) snprintf(err, errcap, "cannot open input file `%s`: file not found", pc_basename(input) ? pc_basename(input) : input);
        return DOC_EXPORT_ERR_IO;
    }
    if (pc_mkdir_p(outdir) != 0) {
        if (err && errcap) snprintf(err, errcap, "cannot create output directory %s", outdir);
        return DOC_EXPORT_ERR_IO;
    }
    char prefix[256];
    make_prefix(output, prefix, sizeof(prefix));
    DocxImportOptions opts;
    memset(&opts, 0, sizeof(opts));
    opts.asset_dir = outdir;
    opts.asset_prefix = prefix;
    opts.extract_images = 1;
    char *md = NULL, *report = NULL;
    size_t mdlen = 0;
    if (doc_import_docx_opts(input, &opts, &md, &mdlen, &report, err, errcap) != 0) {
        char detail[256];
        snprintf(detail, sizeof(detail), "%s", (err && err[0]) ? err : "unknown DOCX error");
        if (contains_ci(detail, "encrypted") || contains_ci(detail, "password") || contains_ci(detail, "decrypt")) {
            if (err && errcap) snprintf(err, errcap, "password-protected or encrypted .docx is not supported for Markdown export; remove the password/decrypt the file first (%s)", detail);
            return DOC_EXPORT_ERR_ENCRYPTED;
        }
        if (contains_ci(detail, "permission denied") || contains_ci(detail, "no such file")) {
            if (err && errcap) snprintf(err, errcap, "cannot read input .docx `%s`: %s", pc_basename(input) ? pc_basename(input) : input, detail);
            return DOC_EXPORT_ERR_IO;
        }
        if (err && errcap) snprintf(err, errcap, "damaged or unreadable .docx: %s", detail);
        return DOC_EXPORT_ERR_DAMAGED;
    }
    PcBuf out;
    memset(&out, 0, sizeof(out)); pc_buf_init(&out);
    if (mdlen) pc_buf_append(&out, md, mdlen);
    append_report(&out, report ? report : "");
    pc_buf_cstr(&out);
    int rc = pc_write_file_atomic(output, out.s ? out.s : "", out.len, err, errcap);
    pc_buf_free(&out);
    free(md);
    free(report);
    return rc == 0 ? DOC_EXPORT_OK : DOC_EXPORT_ERR_IO;
}

static int export_image(const char *input, const char *output, const unsigned char *data,
                        size_t len, char *err, size_t errcap)
{
    char outdir[2048];
    pc_dirname(output, outdir, sizeof(outdir));
    if (!outdir[0]) snprintf(outdir, sizeof(outdir), ".");
    if (pc_mkdir_p(outdir) != 0) {
        if (err && errcap) snprintf(err, errcap, "cannot create output directory %s", outdir);
        return DOC_EXPORT_ERR_IO;
    }
    char prefix[256], fname[300], pngpath[2048];
    make_prefix(output, prefix, sizeof(prefix));
    snprintf(fname, sizeof(fname), "%s1.png", prefix);
    if (pc_path_join(pngpath, sizeof(pngpath), outdir, fname) != 0) {
        if (err && errcap) snprintf(err, errcap, "output path too long");
        return DOC_EXPORT_ERR_IO;
    }
    int w = 0, h = 0, ch = 0;
    if (doc_write_image_png(data, len, pngpath, &w, &h, &ch, err, errcap) != 0) {
        char detail[256];
        snprintf(detail, sizeof(detail), "%s", (err && err[0]) ? err : "image decode failed");
        if (contains_ci(detail, "cannot write") || contains_ci(detail, "cannot open") || contains_ci(detail, "permission") || contains_ci(detail, "cannot create")) {
            if (err && errcap) snprintf(err, errcap, "cannot write PNG asset: %s", detail);
            return DOC_EXPORT_ERR_IO;
        }
        if (err && errcap) snprintf(err, errcap, "damaged or unreadable image `%s`: %s", pc_basename(input) ? pc_basename(input) : "image", detail);
        return DOC_EXPORT_ERR_DAMAGED;
    }
    char fmt[32];
    image_format(data, len, fmt, sizeof(fmt));
    const char *base = pc_basename(input);
    char alt[256];
    snprintf(alt, sizeof(alt), "%s", base ? base : "image");
    for (char *p = alt; *p; p++) if (*p == '[' || *p == ']' || *p == '\n' || *p == '\r') *p = ' ';
    PcBuf out;
    memset(&out, 0, sizeof(out)); pc_buf_init(&out);
    pc_buf_appendf(&out, "# %s\n\n![%s](%s)\n\n", base ? base : "Image", alt, fname);
    pc_buf_appendf(&out,
        "---\n\n## Original document layout and resources\n\n"
        "- **Source format:** %s raster image (`%s`), %zu bytes.\n"
        "- **Original layout:** single raster canvas, %d×%d pixels, %d channel(s) per pixel; exported as an RGBA PNG preserving transparency.\n"
        "- **Styles used:** none (raster image source).\n"
        "- **Fonts referenced:** none (raster image source; no text layer was present to extract).\n"
        "- **Embedded images:** `%s` — %d×%d px RGBA PNG saved beside this Markdown file and linked above.\n\n"
        "*Layout and resource summary generated by docpretty Markdown export.*\n",
        fmt, base ? base : "image", len, w, h, ch, fname, w, h);
    pc_buf_cstr(&out);
    int rc = pc_write_file_atomic(output, out.s ? out.s : "", out.len, err, errcap);
    pc_buf_free(&out);
    return rc == 0 ? DOC_EXPORT_OK : DOC_EXPORT_ERR_IO;
}

static int export_text(const char *input, const char *output, const char *text, size_t len,
                       int is_markdown, char *err, size_t errcap)
{
    char fmt[64];
    snprintf(fmt, sizeof(fmt), "%s", is_markdown ? "Markdown" : "plain text");
    size_t lines = 0;
    for (size_t i = 0; i < len; i++) if (text[i] == '\n') lines++;
    if (len && text[len - 1] != '\n') lines++;
    PcBuf report;
    memset(&report, 0, sizeof(report)); pc_buf_init(&report);
    pc_buf_appendf(&report,
        "---\n\n## Original document layout and resources\n\n"
        "- **Source format:** %s source (`%s`), %zu bytes, %zu line(s).\n",
        fmt, pc_basename(input) ? pc_basename(input) : "input", len, lines);
    if (is_markdown) {
        MdDoc *doc = md_parse(text, len);
        int h[7] = {0}, htotal = 0, lists = 0, tables = 0, code = 0, quotes = 0, hrs = 0, links = 0, images = 0;
        if (doc && doc->blocks) {
            /* Recursive block walk for structure statistics. */
            MdBlock *stack[4096];
            int sp = 0;
            for (MdBlock *b = doc->blocks->children; b; b = b->next) {
                if (sp < 4096) stack[sp++] = b;
                while (sp > 0) {
                    MdBlock *x = stack[--sp];
                    switch (x->kind) {
                    case MD_BLOCK_HEADING: if (x->level >= 1 && x->level <= 6) h[x->level]++; htotal++; break;
                    case MD_BLOCK_LIST: lists++; break;
                    case MD_BLOCK_TABLE: tables++; break;
                    case MD_BLOCK_CODE: code++; break;
                    case MD_BLOCK_QUOTE: quotes++; break;
                    case MD_BLOCK_HR: hrs++; break;
                    default: break;
                    }
                    if (x->next && sp < 4096) stack[sp++] = x->next;
                    if (x->children && sp < 4096) stack[sp++] = x->children;
                }
                break;
            }
        }
        /* Count links/images in all inline trees (including table cells). */
        if (doc && doc->blocks) {
            MdBlock *stack[4096]; int sp = 0;
            for (MdBlock *b = doc->blocks->children; b; b = b->next) {
                if (sp < 4096) stack[sp++] = b;
                while (sp > 0) {
                    MdBlock *x = stack[--sp];
                    if (x->next && sp < 4096) stack[sp++] = x->next;
                    if (x->children && sp < 4096) stack[sp++] = x->children;
                    if (x->kind == MD_BLOCK_TABLE && x->table) {
                        int cells = (x->table->nrows + 1) * x->table->ncols;
                        for (int ci = 0; ci < cells; ci++) {
                            MdInline *ins[4096]; int isp = 0;
                            if (x->table->cells[ci].inlines) ins[isp++] = x->table->cells[ci].inlines;
                            while (isp > 0) {
                                MdInline *in = ins[--isp];
                                if (in->next && isp < 4096) ins[isp++] = in->next;
                                if (in->kind == MD_IN_LINK) links++;
                                if (in->kind == MD_IN_IMAGE) images++;
                                if (in->children && isp < 4096) ins[isp++] = in->children;
                            }
                        }
                    } else {
                        MdInline *ins[4096]; int isp = 0;
                        if (x->inlines) ins[isp++] = x->inlines;
                        while (isp > 0) {
                            MdInline *in = ins[--isp];
                            if (in->next && isp < 4096) ins[isp++] = in->next;
                            if (in->kind == MD_IN_LINK) links++;
                            if (in->kind == MD_IN_IMAGE) images++;
                            if (in->children && isp < 4096) ins[isp++] = in->children;
                        }
                    }
                }
                break;
            }
        }
        size_t words = doc ? md_word_count(doc) : 0;
        pc_buf_appendf(&report, "- **Original layout:** linear Markdown document, %zu word(s); %d heading(s)", words, htotal);
        for (int k = 1; k <= 6; k++) if (h[k]) pc_buf_appendf(&report, ", H%d×%d", k, h[k]);
        pc_buf_appendf(&report, "; %d list block(s); %d table(s); %d fenced code block(s); %d blockquote block(s); %d horizontal rule(s).\n", lists, tables, code, quotes, hrs);
        pc_buf_appendf(&report, "- **Styles used:** Markdown headings/emphasis/code/list/quote/table syntax only; no embedded word-processor styles.\n");
        pc_buf_append(&report, "- **Fonts referenced:** none embedded; rendered with the Markdown application's theme fonts.\n", strlen("- **Fonts referenced:** none embedded; rendered with the Markdown application's theme fonts.\n"));
        pc_buf_appendf(&report, "- **Linked resources:** %d hyperlink(s); %d image reference(s)%s\n", links, images,
                       images ? " (original link targets are preserved unchanged; raster image targets are not embedded in Markdown)." : ".");
        if (doc) md_free(doc);
    } else {
        pc_buf_appendf(&report,
            "- **Original layout:** linear plain-text document with %zu line(s); converted as Markdown text without inserting extra headings or formatting.\n"
            "- **Styles used:** none (plain text; no formatting metadata in the source).\n"
            "- **Fonts referenced:** none embedded (plain text).\n"
            "- **Embedded images:** none (plain-text source contains no embedded binary resources).\n",
            lines);
    }
    pc_buf_appendf(&report, "\n*Layout and resource summary generated by docpretty Markdown export.*\n");
    PcBuf out;
    memset(&out, 0, sizeof(out)); pc_buf_init(&out);
    if (len) pc_buf_append(&out, text, len);
    if (out.len && out.s[out.len - 1] != '\n') pc_buf_appendc(&out, '\n');
    if (out.len) pc_buf_appendc(&out, '\n');
    pc_buf_append(&out, report.s ? report.s : "", report.len);
    pc_buf_cstr(&out);
    int rc = pc_write_file_atomic(output, out.s ? out.s : "", out.len, err, errcap);
    pc_buf_free(&out);
    pc_buf_free(&report);
    return rc == 0 ? DOC_EXPORT_OK : DOC_EXPORT_ERR_IO;
}

int doc_export_markdown_file(const char *input_path, const char *output_path,
                             char *err, size_t errcap)
{
    if (err && errcap) err[0] = '\0';
    if (!input_path || !output_path || !input_path[0] || !output_path[0]) {
        if (err && errcap) snprintf(err, errcap, "input and output paths are required");
        return DOC_EXPORT_ERR_IO;
    }
    /* Password-protected/legacy Office files are OLE compound documents even
     * when named .docx: classify by signature before the extension dispatch. */
    FILE *probe = fopen(input_path, "rb");
    if (probe) {
        unsigned char magic[8] = {0};
        size_t got = fread(magic, 1, sizeof(magic), probe);
        fclose(probe);
        if (got >= 8 && magic[0] == 0xD0 && magic[1] == 0xCF && magic[2] == 0x11 && magic[3] == 0xE0 &&
            magic[4] == 0xA1 && magic[5] == 0xB1 && magic[6] == 0x1A && magic[7] == 0xE1) {
            if (err && errcap) snprintf(err, errcap, "password-protected/encrypted or legacy OLE compound document `%s` is not supported for Markdown export", pc_basename(input_path) ? pc_basename(input_path) : input_path);
            return DOC_EXPORT_ERR_ENCRYPTED;
        }
    }
    /* DOCX is detected by extension; corrupt/encrypted packages are classified
     * by export_docx (DAMAGED/ENCRYPTED). */
    if (ci_ends(input_path, ".docx")) return export_docx(input_path, output_path, err, errcap);
    size_t len = 0;
    unsigned char *data = pc_read_file(input_path, 128u * 1024u * 1024u, &len, err, errcap);
    if (!data) return DOC_EXPORT_ERR_IO;
    const char *base = pc_basename(input_path);
    if (!base || !base[0]) base = "input";
    int is_md = ci_ends(input_path, ".md") || ci_ends(input_path, ".markdown");
    int ext_text = ci_ends(input_path, ".txt") || ci_ends(input_path, ".text") || ci_ends(input_path, ".log");
    int w = 0, h = 0, ch = 0;
    int is_img = stbi_info_from_memory(data, len > 0x7FFFFFFFu ? 0x7FFFFFFF : (int)len, &w, &h, &ch) != 0;
    int rc = DOC_EXPORT_OK;
    if (is_img) {
        rc = export_image(input_path, output_path, data, len, err, errcap);
    } else if (is_md || ext_text) {
        if (!is_text_like(data, len)) {
            if (err && errcap) snprintf(err, errcap, "damaged or unreadable text input `%s`: contains binary/NUL bytes", base);
            rc = DOC_EXPORT_ERR_DAMAGED;
        } else {
            char *text = (char *)malloc(len + 1);
            if (!text) { if (err && errcap) snprintf(err, errcap, "out of memory"); rc = DOC_EXPORT_ERR_IO; }
            else {
                memcpy(text, data, len);
                text[len] = '\0';
                rc = export_text(input_path, output_path, text, len, is_md ? 1 : 0, err, errcap);
                free(text);
            }
        }
    } else {
        /* Classify non-raster inputs before the generic text-like fallback:
         * ASCII-complete formats such as PDF/HTML/RTF are still unsupported
         * document containers, not plain text. */
        static const char *img_ext[] = { ".png", ".jpg", ".jpeg", ".jpe", ".jfif", ".gif", ".bmp", ".dib", ".tga", ".psd", ".hdr", ".pic", ".pnm", ".pgm", ".ppm", ".pbm" };
        static const char *other_img_ext[] = { ".webp", ".tif", ".tiff", ".svg", ".ico", ".cur", ".emf", ".wmf", ".avif", ".heic", ".heif", ".jxl", ".raw", ".cr2", ".nef", ".dng" };
        static const char *unsupported_ext[] = { ".pdf", ".html", ".htm", ".xhtml", ".rtf", ".odt", ".ods", ".odp", ".doc", ".dot", ".xls", ".xlsx", ".ppt", ".pptx", ".pages", ".numbers", ".key", ".epub", ".xps", ".msg", ".eml", ".zip", ".tar", ".gz", ".tgz", ".bz2", ".xz", ".7z", ".rar" };
        int supported_img_ext = 0, other_img_ext_hit = 0, unsupported_ext_hit = 0;
        for (size_t i = 0; i < sizeof(img_ext) / sizeof(img_ext[0]); i++) if (ci_ends(input_path, img_ext[i])) supported_img_ext = 1;
        for (size_t i = 0; i < sizeof(other_img_ext) / sizeof(other_img_ext[0]); i++) if (ci_ends(input_path, other_img_ext[i])) other_img_ext_hit = 1;
        for (size_t i = 0; i < sizeof(unsupported_ext) / sizeof(unsupported_ext[0]); i++) if (ci_ends(input_path, unsupported_ext[i])) unsupported_ext_hit = 1;
        int png_magic = len >= 8 && data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G';
        int jpg_magic = len >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF;
        int gif_magic = len >= 6 && (!memcmp(data, "GIF87a", 6) || !memcmp(data, "GIF89a", 6));
        int bmp_magic = len >= 2 && data[0] == 'B' && data[1] == 'M';
        int ole_magic = len >= 8 && data[0] == 0xD0 && data[1] == 0xCF && data[2] == 0x11 && data[3] == 0xE0 && data[4] == 0xA1 && data[5] == 0xB1 && data[6] == 0x1A && data[7] == 0xE1;
        int pdf_magic = len >= 5 && !memcmp(data, "%PDF-", 5);
        int rtf_magic = len >= 5 && !memcmp(data, "{\\rtf", 5);
        int html_magic = 0;
        if (len >= 5) {
            char head[64];
            size_t hn = len < sizeof(head) - 1 ? len : sizeof(head) - 1;
            memcpy(head, data, hn); head[hn] = '\0';
            for (size_t i = 0; i < hn; i++) head[i] = (char)tolower((unsigned char)head[i]);
            html_magic = contains_ci(head, "<!doctype html") || contains_ci(head, "<html");
        }
        if (ole_magic) {
            if (err && errcap) snprintf(err, errcap, "password-protected/encrypted or legacy OLE compound document `%s` is not supported for Markdown export", base);
            rc = DOC_EXPORT_ERR_ENCRYPTED;
        } else if (pdf_magic || ci_ends(input_path, ".pdf")) {
            int encrypted = 0;
            if (pdf_magic) {
                for (size_t i = 0; i + 8 <= len; i++) if (!memcmp(data + i, "/Encrypt", 8)) { encrypted = 1; break; }
            }
            if (encrypted) {
                if (err && errcap) snprintf(err, errcap, "password-protected/encrypted PDF `%s` is not supported for Markdown export", base);
                rc = DOC_EXPORT_ERR_ENCRYPTED;
            } else {
                if (err && errcap) snprintf(err, errcap, "PDF input `%s` is not supported for Markdown export (no PDF/OCR parser is included; supported: .docx, .md/.markdown, plain text, raster images)", base);
                rc = DOC_EXPORT_ERR_UNSUPPORTED;
            }
        } else if (html_magic || rtf_magic || unsupported_ext_hit) {
            if (err && errcap) snprintf(err, errcap, "document format of `%s` is not supported for Markdown export (no semantic converter for this format; supported: .docx, .md/.markdown, plain text, raster images)", base);
            rc = DOC_EXPORT_ERR_UNSUPPORTED;
        } else if (supported_img_ext || png_magic || jpg_magic || gif_magic || bmp_magic) {
            if (err && errcap) snprintf(err, errcap, "damaged or unreadable raster image `%s`: the data could not be decoded (supported: PNG, JPEG, GIF, BMP, TGA, PSD, HDR, PIC, PNM)", base);
            rc = DOC_EXPORT_ERR_DAMAGED;
        } else if (other_img_ext_hit) {
            if (err && errcap) snprintf(err, errcap, "image format of `%s` is not supported for Markdown export (supported raster formats: PNG, JPEG, GIF, BMP, TGA, PSD, HDR, PIC, PNM)", base);
            rc = DOC_EXPORT_ERR_UNSUPPORTED;
        } else if (is_text_like(data, len)) {
            char *text = (char *)malloc(len + 1);
            if (!text) { if (err && errcap) snprintf(err, errcap, "out of memory"); rc = DOC_EXPORT_ERR_IO; }
            else {
                memcpy(text, data, len);
                text[len] = '\0';
                rc = export_text(input_path, output_path, text, len, 0, err, errcap);
                free(text);
            }
        } else {
            if (err && errcap) snprintf(err, errcap, "unsupported input format for Markdown export: `%s` is neither a supported .docx, Markdown/plain text, nor a decodable raster image", base);
            rc = DOC_EXPORT_ERR_UNSUPPORTED;
        }
    }
    free(data);
    return rc;
}
