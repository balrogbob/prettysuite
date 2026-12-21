/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* deck.c - slidepretty deck engine. */
#define _GNU_SOURCE
#include "deck.h"
#include "doc.h"
#include "pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HAPP(b, lit) pc_buf_append((b), (lit), sizeof(lit) - 1)

static char *dup_bytes(const char *s, size_t n)
{
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    if (n) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

void deck_init(Deck *d)
{
    if (!d) return;
    memset(d, 0, sizeof(*d));
}

static void clear_slides(Deck *d)
{
    if (!d) return;
    for (int i = 0; i < d->nslides; i++) free(d->slides[i].src);
    free(d->slides);
    d->slides = NULL;
    d->nslides = 0;
    d->cslides = 0;
}

void deck_free(Deck *d)
{
    clear_slides(d);
}

static int push_slide(Deck *d, const char *src, size_t len)
{
    if (d->nslides >= SLIDE_MAX_SLIDES) return -1;
    if (d->nslides == d->cslides) {
        int ncap = d->cslides ? d->cslides * 2 : 8;
        Slide *ns = (Slide *)realloc(d->slides, sizeof(Slide) * (size_t)ncap);
        if (!ns) return -1;
        d->slides = ns;
        d->cslides = ncap;
    }
    char *copy = dup_bytes(src ? src : "", len);
    if (!copy) return -1;
    d->slides[d->nslides].src = copy;
    d->slides[d->nslides].len = len;
    d->nslides++;
    return 0;
}

static int line_is_sep(const char *s, size_t n)
{
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    while (n > 0 && (*s == ' ' || *s == '\t')) { s++; n--; }
    return n == 3 && s[0] == '-' && s[1] == '-' && s[2] == '-';
}

int deck_split(Deck *d, const char *text, size_t len)
{
    if (!d) return -1;
    clear_slides(d);
    if (!text) { len = 0; text = ""; }
    PcBuf cur;
    pc_buf_init(&cur);
    size_t pos = 0;
    int failed = 0;
    for (;;) {
        size_t ls = pos;
        while (pos < len && text[pos] != '\n') pos++;
        size_t le = pos;
        if (line_is_sep(text + ls, le - ls)) {
            if (push_slide(d, cur.s ? cur.s : "", cur.len) != 0) { failed = 1; break; }
            pc_buf_clear(&cur);
        } else {
            size_t use = le - ls;
            if (use > 0 && text[ls + use - 1] == '\r') use--;
            if (use > 0 && pc_buf_append(&cur, text + ls, use) != 0) { failed = 1; break; }
            if (pos < len && pc_buf_appendc(&cur, '\n') != 0) { failed = 1; break; }
        }
        if (pos >= len) {
            if (push_slide(d, cur.s ? cur.s : "", cur.len) != 0) failed = 1;
            break;
        }
        pos++;
    }
    pc_buf_free(&cur);
    if (failed) {
        clear_slides(d);
        return -1;
    }
    if (d->nslides == 0) {
        if (push_slide(d, "", 0) != 0) return -1;
    }
    return 0;
}

int deck_join(const Deck *d, char **out, size_t *out_len)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (!d || !out || !out_len) return -1;
    PcBuf b;
    pc_buf_init(&b);
    for (int i = 0; i < d->nslides; i++) {
        const Slide *s = &d->slides[i];
        if (s->len > 0 && pc_buf_append(&b, s->src, s->len) != 0) { pc_buf_free(&b); return -1; }
        if (s->len > 0 && s->src[s->len - 1] != '\n') {
            if (pc_buf_appendc(&b, '\n') != 0) { pc_buf_free(&b); return -1; }
        }
        if (i + 1 < d->nslides) {
            if (pc_buf_append(&b, "---\n", 4) != 0) { pc_buf_free(&b); return -1; }
        }
    }
    size_t n = 0;
    char *p = pc_buf_take(&b, &n);
    if (!p) return -1;
    *out = p;
    *out_len = n;
    return 0;
}

int deck_set_slide(Deck *d, int idx, const char *src, size_t len)
{
    if (!d || idx < 0 || idx >= d->nslides) return -1;
    char *copy = dup_bytes(src ? src : "", len);
    if (!copy) return -1;
    free(d->slides[idx].src);
    d->slides[idx].src = copy;
    d->slides[idx].len = len;
    return 0;
}

int deck_add_slide(Deck *d, int after, const char *src, size_t len)
{
    if (!d) return -1;
    if (d->nslides >= SLIDE_MAX_SLIDES) return -1;
    if (after < -1) after = -1;
    if (after >= d->nslides) after = d->nslides - 1;
    int at = after + 1;
    if (d->nslides == d->cslides) {
        int ncap = d->cslides ? d->cslides * 2 : 8;
        Slide *ns = (Slide *)realloc(d->slides, sizeof(Slide) * (size_t)ncap);
        if (!ns) return -1;
        d->slides = ns;
        d->cslides = ncap;
    }
    char *copy = dup_bytes(src ? src : "", len);
    if (!copy) return -1;
    if (at < d->nslides)
        memmove(&d->slides[at + 1], &d->slides[at],
                sizeof(Slide) * (size_t)(d->nslides - at));
    d->slides[at].src = copy;
    d->slides[at].len = len;
    d->nslides++;
    return at;
}

int deck_delete_slide(Deck *d, int idx)
{
    if (!d || d->nslides <= 1) return -1;
    if (idx < 0 || idx >= d->nslides) return -1;
    free(d->slides[idx].src);
    if (idx + 1 < d->nslides)
        memmove(&d->slides[idx], &d->slides[idx + 1],
                sizeof(Slide) * (size_t)(d->nslides - idx - 1));
    d->nslides--;
    return 0;
}

int deck_move_slide(Deck *d, int idx, int dir)
{
    if (!d || idx < 0 || idx >= d->nslides) return idx;
    int target = idx + (dir < 0 ? -1 : 1);
    if (target < 0 || target >= d->nslides) return idx;
    Slide tmp = d->slides[idx];
    d->slides[idx] = d->slides[target];
    d->slides[target] = tmp;
    return target;
}

void deck_slide_title(const Deck *d, int idx, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (d && idx >= 0 && idx < d->nslides) {
        const char *s = d->slides[idx].src;
        size_t len = d->slides[idx].len;
        size_t pos = 0;
        while (pos < len) {
            size_t ls = pos;
            while (pos < len && s[pos] != '\n') pos++;
            size_t le = pos;
            while (ls < le && (s[ls] == ' ' || s[ls] == '\t')) ls++;
            while (le > ls && (s[le - 1] == ' ' || s[le - 1] == '\t' || s[le - 1] == '\r')) le--;
            if (le <= ls) { if (pos >= len) break; pos++; continue; }
            const char *line = s + ls;
            size_t n = le - ls;
            if (n >= 3 && line[0] == '`' && line[1] == '`' && line[2] == '`') {
                snprintf(out, cap, "Code block");
                return;
            }
            if (line[0] == '#') {
                size_t k = 0;
                while (k < n && line[k] == '#') k++;
                while (k < n && (line[k] == ' ' || line[k] == '\t')) k++;
                line += k; n -= k;
            } else if (line[0] == '>') {
                line++; n--;
                while (n > 0 && (*line == ' ' || *line == '\t')) { line++; n--; }
            } else if (n >= 2 && (line[0] == '-' || line[0] == '*' || line[0] == '+') &&
                       (line[1] == ' ' || line[1] == '\t')) {
                line += 2; n -= 2;
                while (n > 0 && (*line == ' ' || *line == '\t')) { line++; n--; }
            }
            while (n > 0 && (line[n - 1] == '#' || line[n - 1] == ' ' || line[n - 1] == '\t')) n--;
            /* Strip simple inline emphasis markers for the list label. */
            char tmp[256];
            size_t j = 0;
            for (size_t i = 0; i < n && j + 1 < sizeof(tmp); i++) {
                if (line[i] == '*' || line[i] == '_' || line[i] == '`') continue;
                tmp[j++] = line[i];
            }
            tmp[j] = '\0';
            size_t tn = strlen(tmp);
            size_t keep = pc_utf8_truncate(tmp, tn, cap > 1 ? cap - 1 : 0);
            memcpy(out, tmp, keep);
            out[keep] = '\0';
            if (out[0]) return;
            if (pos >= len) break;
            pos++;
        }
    }
    snprintf(out, cap, "Slide %d", idx + 1);
}

static void html_escape(PcBuf *b, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        switch (s[i]) {
        case '&': HAPP(b, "&amp;"); break;
        case '<': HAPP(b, "&lt;"); break;
        case '>': HAPP(b, "&gt;"); break;
        case '"': HAPP(b, "&quot;"); break;
        case '\'': HAPP(b, "&#39;"); break;
        default: pc_buf_appendc(b, s[i]); break;
        }
    }
}

int deck_export_html(const Deck *d, const char *title_hint, char **out,
                     size_t *out_len, char *err, size_t errcap)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (err && errcap) err[0] = '\0';
    if (!out || !out_len) return -1;
    if (!d || d->nslides <= 0) {
        if (err && errcap) snprintf(err, errcap, "deck has no slides");
        return -1;
    }
    PcBuf b;
    pc_buf_init(&b);
    HAPP(&b, "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
             "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<title>");
    if (title_hint && title_hint[0]) html_escape(&b, title_hint, strlen(title_hint));
    else HAPP(&b, "Slides");
    HAPP(&b, "</title>\n<style>\n"
             "*{box-sizing:border-box}\n"
             "html,body{height:100%;margin:0}\n"
             "body{background:#0f1115;color:#f5efe6;font-family:Georgia,serif;overflow:hidden}\n"
             ".stage{position:fixed;inset:0;display:flex;align-items:center;justify-content:center}\n"
             ".slide{display:none;width:1280px;height:720px;background:#fffdf9;color:#241f1a;"
             "border-radius:18px;box-shadow:0 24px 70px rgba(0,0,0,.45);overflow:hidden;"
             "transform-origin:center center;flex:0 0 auto}\n"
             ".slide.active{display:block}\n"
             ".slide-inner{width:100%;height:100%;padding:64px 80px;overflow:hidden;"
             "font-size:26px;line-height:1.45}\n"
             ".slide h1{font-family:system-ui,sans-serif;font-size:52px;line-height:1.15;"
             "margin:0 0 28px;color:#24201c}\n"
             ".slide h2{font-family:system-ui,sans-serif;font-size:38px;margin:0 0 22px}\n"
             ".slide h3{font-family:system-ui,sans-serif;font-size:30px;margin:0 0 16px}\n"
             ".slide h4,.slide h5,.slide h6{font-family:system-ui,sans-serif;margin:0 0 14px}\n"
             ".slide p{margin:.5em 0}\n"
             ".slide ul,.slide ol{margin:.5em 0;padding-left:1.4em}\n"
             ".slide li{margin:.28em 0}\n"
             ".slide code{font-family:Consolas,monospace;background:#f1e8dd;border-radius:5px;"
             "padding:.08em .28em;font-size:.88em}\n"
             ".slide pre{background:#1b1f28;color:#dce3ee;padding:20px 24px;border-radius:12px;"
             "overflow:hidden;font-size:.75em}\n"
             ".slide pre code{background:none;padding:0}\n"
             ".slide blockquote{margin:.7em 0;padding:.3em 1em;border-left:6px solid #c7522b;"
             "background:#faf3eb}\n"
             ".slide table{border-collapse:collapse;margin:.7em 0}\n"
             ".slide th,.slide td{border:1px solid #dcd3c5;padding:.3em .6em}\n"
             ".slide img{max-width:100%;max-height:360px;border-radius:10px}\n"
             ".slide a{color:#b34523}\n"
             ".hud{position:fixed;left:50%;bottom:18px;transform:translateX(-50%);display:flex;"
             "align-items:center;gap:10px;background:rgba(15,17,21,.82);color:#f5efe6;"
             "padding:8px 10px;border-radius:999px;font-family:system-ui,sans-serif;font-size:13px}\n"
             ".hud button{border:1px solid rgba(255,255,255,.25);background:transparent;color:inherit;"
             "border-radius:999px;padding:5px 12px;cursor:pointer;font:inherit}\n"
             ".hud button:hover{background:rgba(255,255,255,.12)}\n"
             "@media print{.hud{display:none}.slide{display:block!important;transform:none!important;"
             "page-break-after:always;box-shadow:none;margin:0 auto}body{background:#fff;overflow:visible}"
             ".stage{position:static;display:block}}\n"
             "</style>\n</head>\n<body>\n<main class=\"stage\" id=\"stage\">\n");
    int failed = 0;
    for (int i = 0; i < d->nslides && !failed; i++) {
        char *frag = NULL;
        size_t flen = 0;
        if (doc_markdown_to_html_fragment(d->slides[i].src, d->slides[i].len, &frag, &flen,
                                          err, errcap) != 0) {
            failed = 1;
            break;
        }
        if (i == 0) HAPP(&b, "<section class=\"slide active\" id=\"slide-");
        else HAPP(&b, "<section class=\"slide\" id=\"slide-");
        pc_buf_appendf(&b, "%d\">\n<div class=\"slide-inner\">\n", i + 1);
        pc_buf_append(&b, frag, flen);
        HAPP(&b, "\n</div>\n</section>\n");
        free(frag);
    }
    if (failed) { pc_buf_free(&b); return -1; }
    HAPP(&b, "</main>\n<div class=\"hud\">\n"
             "<button id=\"prev\" type=\"button\" aria-label=\"Previous slide\">&#8592;</button>\n"
             "  <span id=\"count\">1 / ");
    pc_buf_appendf(&b, "%d", d->nslides);
    HAPP(&b, "</span>\n"
             "  <button id=\"next\" type=\"button\" aria-label=\"Next slide\">&#8594;</button>\n"
             "  <button id=\"fullscreen\" type=\"button\">Fullscreen</button>\n"
             "</div>\n<script>\n"
             "(function(){\n"
             "  var slides = Array.prototype.slice.call(document.querySelectorAll('.slide'));\n"
             "  var i = 0; var count = document.getElementById('count');\n"
             "  function show(n){ i = Math.max(0, Math.min(slides.length - 1, n));\n"
             "    slides.forEach(function(s, k){ s.classList.toggle('active', k === i); });\n"
             "    count.textContent = (i + 1) + ' / ' + slides.length; }\n"
             "  function fit(){ var s = Math.min(window.innerWidth / 1280, window.innerHeight / 720) * 0.94;\n"
             "    slides.forEach(function(el){ el.style.transform = 'scale(' + s + ')'; }); }\n"
             "  document.addEventListener('keydown', function(e){\n"
             "    if (e.key === 'ArrowRight' || e.key === ' ' || e.key === 'PageDown' || e.key === 'ArrowDown') { show(i + 1); e.preventDefault(); }\n"
             "    else if (e.key === 'ArrowLeft' || e.key === 'PageUp' || e.key === 'ArrowUp') { show(i - 1); e.preventDefault(); }\n"
             "    else if (e.key === 'Home') { show(0); e.preventDefault(); }\n"
             "    else if (e.key === 'End') { show(slides.length - 1); e.preventDefault(); }\n"
             "    else if (e.key === 'f' || e.key === 'F') { if (document.fullscreenElement) document.exitFullscreen(); else if (document.documentElement.requestFullscreen) document.documentElement.requestFullscreen(); }\n"
             "  });\n"
             "  document.getElementById('prev').onclick = function(){ show(i - 1); };\n"
             "  document.getElementById('next').onclick = function(){ show(i + 1); };\n"
             "  document.getElementById('fullscreen').onclick = function(){ if (document.fullscreenElement) document.exitFullscreen(); else if (document.documentElement.requestFullscreen) document.documentElement.requestFullscreen(); };\n"
             "  window.addEventListener('resize', fit);\n"
             "  show(0); fit();\n"
             "})();\n"
             "</script>\n</body>\n</html>\n");
    size_t n = 0;
    char *p = pc_buf_take(&b, &n);
    if (!p) {
        if (err && errcap) snprintf(err, errcap, "out of memory");
        return -1;
    }
    *out = p;
    *out_len = n;
    return 0;
}
