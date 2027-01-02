/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* highlight.c - syntax highlighting for editpretty's editor and preview. */
#include "highlight.h"

#include <ctype.h>
#include <stdint.h>
#include <string.h>

/* Multi-line states. Plain languages use 0/1/2/3/4/6; CSS packs flags. */
#define ST_BLOCK_COMMENT 1
#define ST_HTML_COMMENT 2
#define ST_PY_TRIPLE_DQ 3
#define ST_PY_TRIPLE_SQ 4
#define ST_JS_TEMPLATE 6
#define ST_HTML_TAG 7
#define ST_MD_FENCE 8

#define CSS_COMMENT 1
#define CSS_BLOCK 2
#define CSS_VALUE 4

static int lower_eq(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static int ci_equal_n(const char *a, const char *b, int n) {
    for (int i = 0; i < n; i++) {
        if (a[i] == '\0' || b[i] == '\0') return 0;
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    }
    return 1;
}

const char *lang_display_name(LangKind lang) {
    switch (lang) {
    case LANG_C: return "C";
    case LANG_CPP: return "C++";
    case LANG_PYTHON: return "Python";
    case LANG_JS: return "JavaScript";
    case LANG_TS: return "TypeScript";
    case LANG_RUST: return "Rust";
    case LANG_GO: return "Go";
    case LANG_JAVA: return "Java";
    case LANG_CSHARP: return "C#";
    case LANG_SHELL: return "Shell";
    case LANG_JSON: return "JSON";
    case LANG_HTML: return "HTML";
    case LANG_CSS: return "CSS";
    case LANG_MARKDOWN: return "Markdown";
    case LANG_YAML: return "YAML";
    case LANG_SQL: return "SQL";
    default: return "Plain Text";
    }
}

LangKind lang_from_name(const char *name) {
    if (!name || !name[0]) return LANG_TEXT;
    if (lower_eq(name, "c") || lower_eq(name, "h")) return LANG_C;
    if (lower_eq(name, "cpp") || lower_eq(name, "c++") || lower_eq(name, "cc") || lower_eq(name, "cp") ||
        lower_eq(name, "cxx") || lower_eq(name, "hpp") || lower_eq(name, "hh") ||
        lower_eq(name, "hxx") || lower_eq(name, "objc") || lower_eq(name, "mm"))
        return LANG_CPP;
    if (lower_eq(name, "py") || lower_eq(name, "python") || lower_eq(name, "python3") ||
        lower_eq(name, "pyw"))
        return LANG_PYTHON;
    if (lower_eq(name, "js") || lower_eq(name, "jsx") || lower_eq(name, "mjs") ||
        lower_eq(name, "cjs") || lower_eq(name, "javascript"))
        return LANG_JS;
    if (lower_eq(name, "ts") || lower_eq(name, "tsx") || lower_eq(name, "typescript"))
        return LANG_TS;
    if (lower_eq(name, "rs") || lower_eq(name, "rust")) return LANG_RUST;
    if (lower_eq(name, "go") || lower_eq(name, "golang")) return LANG_GO;
    if (lower_eq(name, "java")) return LANG_JAVA;
    if (lower_eq(name, "cs") || lower_eq(name, "csharp") || lower_eq(name, "c#"))
        return LANG_CSHARP;
    if (lower_eq(name, "sh") || lower_eq(name, "bash") || lower_eq(name, "zsh") ||
        lower_eq(name, "ksh") || lower_eq(name, "shell") || lower_eq(name, "console"))
        return LANG_SHELL;
    if (lower_eq(name, "json") || lower_eq(name, "jsonc")) return LANG_JSON;
    if (lower_eq(name, "html") || lower_eq(name, "htm") || lower_eq(name, "xml") ||
        lower_eq(name, "svg") || lower_eq(name, "xhtml") || lower_eq(name, "vue"))
        return LANG_HTML;
    if (lower_eq(name, "css") || lower_eq(name, "scss") || lower_eq(name, "less"))
        return LANG_CSS;
    if (lower_eq(name, "md") || lower_eq(name, "markdown") || lower_eq(name, "mdown") ||
        lower_eq(name, "mkd") || lower_eq(name, "mdx"))
        return LANG_MARKDOWN;
    if (lower_eq(name, "yaml") || lower_eq(name, "yml") || lower_eq(name, "toml") ||
        lower_eq(name, "ini"))
        return LANG_YAML;
    if (lower_eq(name, "sql") || lower_eq(name, "mysql") || lower_eq(name, "postgres") ||
        lower_eq(name, "postgresql") || lower_eq(name, "sqlite"))
        return LANG_SQL;
    return LANG_TEXT;
}

LangKind lang_from_path(const char *path) {
    if (!path) return LANG_TEXT;
    const char *slash = strrchr(path, '/');
    const char *base = slash ? slash + 1 : path;
    const char *dot = strrchr(base, '.');
    if (!dot || dot == base) return LANG_TEXT;
    return lang_from_name(dot + 1);
}

static void emit(HlSpan *out, int max, int *n, int start, int len, HlColor color) {
    if (len <= 0) return;
    if (out && *n < max) {
        out[*n].start = start;
        out[*n].len = len;
        out[*n].color = (uint8_t)color;
        (*n)++;
    }
}

static int word_in(const char *w, int len, const char *const *list, int ci) {
    for (int i = 0; list[i]; i++) {
        int l = (int)strlen(list[i]);
        if (l != len) continue;
        if (ci ? ci_equal_n(w, list[i], len) : memcmp(w, list[i], (size_t)len) == 0)
            return 1;
    }
    return 0;
}

static int is_word_start(int c) { return isalpha(c) || c == '_'; }
static int is_word_char(int c) { return isalnum(c) || c == '_'; }

/* Scan a regular quoted string starting at the opening quote. */
static int scan_plain_string(const char *s, int len, int i) {
    char q = s[i];
    int j = i + 1;
    while (j < len) {
        if (s[j] == '\\' && j + 1 < len) { j += 2; continue; }
        if (s[j] == q) return j + 1;
        j++;
    }
    return len;
}

static const char *const CONST_WORDS[] = {
    "true", "false", "NULL", "nullptr", "null", "nil", "None", "True", "False",
    "undefined", "NaN", "Infinity", "TRUE", "FALSE", "UNKNOWN", NULL
};

static const char *const KW_CLIKE[] = {
    "auto","break","case","catch","char","class","const","constexpr","consteval",
    "constinit","continue","co_await","co_return","co_yield","decltype","default",
    "delete","do","double","else","enum","explicit","export","extern","final",
    "float","for","friend","goto","if","inline","int","long","mutable","namespace",
    "new","noexcept","operator","override","private","protected","public","register",
    "return","short","signed","sizeof","static","static_assert","static_cast",
    "struct","switch","template","this","thread_local","throw","try","typedef",
    "typeid","typename","union","unsigned","using","virtual","void","volatile",
    "wchar_t","while","alignas","alignof","and","or","not","xor","bitand","bitor",
    "compl","class","concept","requires","import","module","co_await","dynamic_cast",
    "reinterpret_cast","const_cast","restrict","_Atomic","_Generic","_Static_assert",
    "boolean","byte","extends","implements","interface","package","super",
    "synchronized","throws","abstract","assert","instanceof","var","let","function",
    "async","await","yield","of","in","typeof","with","debugger","fn","impl","trait",
    "pub","use","mod","crate","where","match","loop","move","ref","mut","self","Self",
    "unsafe","dyn","type","as","box","macro","go","defer","chan","select","range",
    "map","fallthrough","iota","string","rune","error","any","comparable","readonly",
    "keyof","infer","satisfies","declare","is","from","get","set","out","sealed",
    "record","params","value","init","data","object","internal","companion",
    "lateinit","open","suspend","fun","val","when","enum","bool","decimal","event",
    "delegate","fixed","foreach","lock","namespace","operator","stackalloc","unchecked",
    "unsafe","virtual","volatile","nint","nuint","record","required","scoped","file",
    NULL
};

static const char *const KW_PYTHON[] = {
    "and","as","assert","async","await","break","class","continue","def","del",
    "elif","else","except","finally","for","from","global","if","import","in","is",
    "lambda","nonlocal","not","or","pass","raise","return","try","while","with",
    "yield","match","case","self","cls", NULL
};

static const char *const KW_SHELL[] = {
    "if","then","else","elif","fi","for","while","until","do","done","case","esac",
    "in","function","select","time","echo","export","local","readonly","return",
    "exit","cd","source","alias","unset","shift","test","printf","read","set","trap",
    "eval","exec","true","false","break","continue","declare","typeset","pwd","let",
    NULL
};

static const char *const KW_SQL[] = {
    "SELECT","FROM","WHERE","INSERT","INTO","VALUES","UPDATE","SET","DELETE","CREATE",
    "TABLE","DROP","ALTER","INDEX","VIEW","TRIGGER","JOIN","LEFT","RIGHT","INNER",
    "OUTER","FULL","CROSS","ON","GROUP","BY","ORDER","HAVING","LIMIT","OFFSET","AS",
    "AND","OR","NOT","NULL","IS","IN","LIKE","BETWEEN","DISTINCT","UNION","ALL","CASE",
    "WHEN","THEN","ELSE","END","PRIMARY","KEY","FOREIGN","REFERENCES","DEFAULT",
    "UNIQUE","CHECK","CONSTRAINT","AUTOINCREMENT","AUTO_INCREMENT","COUNT","SUM","AVG",
    "MIN","MAX","ASC","DESC","EXISTS","IF","WITH","RECURSIVE","RETURNING","BEGIN",
    "COMMIT","ROLLBACK","TRANSACTION","GRANT","REVOKE","INT","INTEGER","TEXT","VARCHAR",
    "CHAR","BOOLEAN","DATE","DATETIME","TIMESTAMP","FLOAT","DOUBLE","REAL","BLOB",
    "TRUE","FALSE","UNKNOWN", NULL
};

static const char *const KW_YAML[] = {
    "true","false","null","yes","no","on","off", NULL
};

/* ------------------------------------------------------------------ */
/* C-like languages                                                    */
/* ------------------------------------------------------------------ */

static void scan_clike(LangKind lang, const char *s, int len, int *st,
                       HlSpan *out, int max, int *n) {
    int is_c = (lang == LANG_C || lang == LANG_CPP);
    int is_rust = (lang == LANG_RUST);
    int is_js = (lang == LANG_JS || lang == LANG_TS);
    int i = 0;

    while (i < len) {
        if (*st == ST_BLOCK_COMMENT) {
            int a = i;
            while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++;
            if (i + 1 < len) { i += 2; *st = 0; }
            else i = len;
            emit(out, max, n, a, i - a, HC_COMMENT);
            continue;
        }
        if (*st == ST_JS_TEMPLATE && is_js) {
            int a = i;
            while (i < len) {
                if (s[i] == '\\' && i + 1 < len) { i += 2; continue; }
                if (s[i] == '`') { i++; *st = 0; break; }
                i++;
            }
            emit(out, max, n, a, i - a, HC_STRING);
            continue;
        }
        unsigned char ch = (unsigned char)s[i];
        if (ch == ' ' || ch == '\t') {
            int a = i;
            while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
            emit(out, max, n, a, i - a, HC_TEXT);
            continue;
        }
        if (ch == '/' && i + 1 < len && s[i + 1] == '/') {
            emit(out, max, n, i, len - i, HC_COMMENT);
            break;
        }
        if (ch == '/' && i + 1 < len && s[i + 1] == '*') {
            int a = i;
            i += 2;
            while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++;
            if (i + 1 < len) i += 2;
            else { *st = ST_BLOCK_COMMENT; i = len; }
            emit(out, max, n, a, i - a, HC_COMMENT);
            continue;
        }
        if (is_c && ch == '#') {
            int first = 1;
            for (int k = 0; k < i; k++) {
                if (s[k] != ' ' && s[k] != '\t') { first = 0; break; }
            }
            if (first) {
                int a = i;
                i++;
                while (i < len && is_word_char((unsigned char)s[i])) i++;
                emit(out, max, n, a, i - a, HC_KEYWORD);
                if (i - a == 8 && memcmp(s + a, "#include", 8) == 0) {
                    int sp = i;
                    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
                    emit(out, max, n, sp, i - sp, HC_TEXT);
                    if (i < len && s[i] == '<') {
                        int b = i;
                        while (i < len && s[i] != '>') i++;
                        if (i < len) i++;
                        emit(out, max, n, b, i - b, HC_STRING);
                    } else if (i < len && (s[i] == '"' || s[i] == '\'')) {
                        int b = i;
                        i = scan_plain_string(s, len, i);
                        emit(out, max, n, b, i - b, HC_STRING);
                    }
                }
                continue;
            }
        }
        if (ch == '"' || ch == '\'' || (ch == '`' && is_js)) {
            if (ch == '\'' && is_rust) {
                int close = -1;
                if (i + 2 < len && s[i + 1] != '\\' && s[i + 2] == '\'') close = i + 2;
                else if (i + 3 < len && s[i + 1] == '\\' && s[i + 3] == '\'') close = i + 3;
                if (close < 0) {
                    emit(out, max, n, i, 1, HC_PUNCT);
                    i++;
                    continue;
                }
                emit(out, max, n, i, close - i + 1, HC_STRING);
                i = close + 1;
                continue;
            }
            if (ch == '`') {
                int a = i;
                i++;
                int closed = 0;
                while (i < len) {
                    if (s[i] == '\\' && i + 1 < len) { i += 2; continue; }
                    if (s[i] == '`') { i++; closed = 1; break; }
                    i++;
                }
                if (!closed) *st = ST_JS_TEMPLATE;
                emit(out, max, n, a, i - a, HC_STRING);
                continue;
            }
            int a = i;
            i = scan_plain_string(s, len, i);
            emit(out, max, n, a, i - a, HC_STRING);
            continue;
        }
        if (isdigit(ch) && !(i > 0 && (is_word_char((unsigned char)s[i - 1])))) {
            int a = i;
            if (ch == '0' && i + 1 < len &&
                (s[i + 1] == 'x' || s[i + 1] == 'X' || s[i + 1] == 'b' || s[i + 1] == 'B' ||
                 s[i + 1] == 'o' || s[i + 1] == 'O')) {
                i += 2;
                while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '_')) i++;
            } else {
                while (i < len && (isdigit((unsigned char)s[i]) || s[i] == '_' || s[i] == '.')) i++;
                if (i < len && (s[i] == 'e' || s[i] == 'E')) {
                    i++;
                    if (i < len && (s[i] == '+' || s[i] == '-')) i++;
                    while (i < len && isdigit((unsigned char)s[i])) i++;
                }
                while (i < len && (s[i] == 'f' || s[i] == 'F' || s[i] == 'u' || s[i] == 'U' ||
                                   s[i] == 'l' || s[i] == 'L' || s[i] == 'i' || s[i] == 'z'))
                    i++;
            }
            emit(out, max, n, a, i - a, HC_NUMBER);
            continue;
        }
        if (isalpha(ch) || ch == '_' || (ch == '$' && is_js) || (ch == '@' && is_js)) {
            int a = i;
            i++;
            while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '_' ||
                               (s[i] == '$' && is_js)))
                i++;
            int wl = i - a;
            const char *w = s + a;
            HlColor col = HC_TEXT;
            if (word_in(w, wl, CONST_WORDS, 0)) col = HC_CONST;
            else if (word_in(w, wl, KW_CLIKE, 0)) col = HC_KEYWORD;
            else if (is_rust && i < len && s[i] == '!' && !(i + 1 < len && s[i + 1] == '='))
                col = HC_FUNC;
            else if (i < len && s[i] == '(') col = HC_FUNC;
            else if (isupper((unsigned char)w[0]) && !(wl == 1 && w[0] == 'I')) col = HC_TYPE;
            else if (is_c && wl > 2 && w[wl - 2] == '_' && w[wl - 1] == 't') col = HC_TYPE;
            else if (is_rust && wl > 2 && w[wl - 2] == '_' && w[wl - 1] == 't') col = HC_TYPE;
            emit(out, max, n, a, wl, col);
            continue;
        }
        if (strchr("(){}[];,.:?+-*/%=<>!&|^~", (int)ch)) {
            emit(out, max, n, i, 1, HC_PUNCT);
            i++;
            continue;
        }
        /* multi-byte UTF-8: keep the sequence together */
        int clen = 1;
        if (ch >= 0xF0) clen = 4;
        else if (ch >= 0xE0) clen = 3;
        else if (ch >= 0xC0) clen = 2;
        if (i + clen > len) clen = len - i;
        emit(out, max, n, i, clen, HC_TEXT);
        i += clen;
    }
}

/* ------------------------------------------------------------------ */
/* Python                                                              */
/* ------------------------------------------------------------------ */

static void scan_python(const char *s, int len, int *st, HlSpan *out, int max, int *n) {
    int i = 0;
    while (i < len) {
        if (*st == ST_PY_TRIPLE_DQ || *st == ST_PY_TRIPLE_SQ) {
            char q = (*st == ST_PY_TRIPLE_DQ) ? '"' : '\'';
            int a = i;
            int closed = 0;
            while (i < len) {
                if (s[i] == '\\' && i + 1 < len) { i += 2; continue; }
                if (i + 2 < len && s[i] == q && s[i + 1] == q && s[i + 2] == q) {
                    i += 3;
                    closed = 1;
                    break;
                }
                i++;
            }
            if (closed) *st = 0;
            emit(out, max, n, a, i - a, HC_STRING);
            continue;
        }
        unsigned char ch = (unsigned char)s[i];
        if (ch == ' ' || ch == '\t') {
            int a = i;
            while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
            emit(out, max, n, a, i - a, HC_TEXT);
            continue;
        }
        if (ch == '#') {
            emit(out, max, n, i, len - i, HC_COMMENT);
            break;
        }
        if (ch == '"' || ch == '\'') {
            int a = i;
            if (i + 2 < len && s[i + 1] == ch && s[i + 2] == ch) {
                char q = (char)ch;
                i += 3;
                int closed = 0;
                while (i < len) {
                    if (s[i] == '\\' && i + 1 < len) { i += 2; continue; }
                    if (i + 2 < len && s[i] == q && s[i + 1] == q && s[i + 2] == q) {
                        i += 3;
                        closed = 1;
                        break;
                    }
                    i++;
                }
                if (!closed) *st = (ch == '"') ? ST_PY_TRIPLE_DQ : ST_PY_TRIPLE_SQ;
            } else {
                i = scan_plain_string(s, len, i);
            }
            emit(out, max, n, a, i - a, HC_STRING);
            continue;
        }
        if (isdigit(ch)) {
            int a = i;
            if (ch == '0' && i + 1 < len && (s[i + 1] == 'x' || s[i + 1] == 'X' ||
                                             s[i + 1] == 'b' || s[i + 1] == 'B' ||
                                             s[i + 1] == 'o' || s[i + 1] == 'O')) {
                i += 2;
                while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '_')) i++;
            } else {
                while (i < len && (isdigit((unsigned char)s[i]) || s[i] == '_' || s[i] == '.')) i++;
                if (i < len && (s[i] == 'e' || s[i] == 'E')) {
                    i++;
                    if (i < len && (s[i] == '+' || s[i] == '-')) i++;
                    while (i < len && isdigit((unsigned char)s[i])) i++;
                }
                while (i < len && (s[i] == 'j' || s[i] == 'J')) i++;
            }
            emit(out, max, n, a, i - a, HC_NUMBER);
            continue;
        }
        if (ch == '@') {
            int a = i;
            i++;
            while (i < len && (is_word_char((unsigned char)s[i]) || s[i] == '.')) i++;
            emit(out, max, n, a, i - a, HC_FUNC);
            continue;
        }
        if (is_word_start(ch)) {
            int a = i;
            i++;
            while (i < len && is_word_char((unsigned char)s[i])) i++;
            int wl = i - a;
            const char *w = s + a;
            HlColor col = HC_TEXT;
            if (word_in(w, wl, CONST_WORDS, 0)) col = HC_CONST;
            else if (word_in(w, wl, KW_PYTHON, 0)) col = HC_KEYWORD;
            else if (i < len && s[i] == '(') col = HC_FUNC;
            else if (isupper((unsigned char)w[0])) col = HC_TYPE;
            emit(out, max, n, a, wl, col);
            continue;
        }
        if (ch == '.' && i + 1 < len && isdigit((unsigned char)s[i + 1])) {
            int a = i;
            i++;
            while (i < len && (isdigit((unsigned char)s[i]) || s[i] == '_')) i++;
            emit(out, max, n, a, i - a, HC_NUMBER);
            continue;
        }
        if (strchr("()[]{}:,.;+-*/%=<>!&|^~", (int)ch)) {
            emit(out, max, n, i, 1, HC_PUNCT);
            i++;
            continue;
        }
        int clen = 1;
        if (ch >= 0xF0) clen = 4; else if (ch >= 0xE0) clen = 3; else if (ch >= 0xC0) clen = 2;
        if (i + clen > len) clen = len - i;
        emit(out, max, n, i, clen, HC_TEXT);
        i += clen;
    }
}

/* ------------------------------------------------------------------ */
/* Shell                                                               */
/* ------------------------------------------------------------------ */

static void scan_shell(const char *s, int len, int *st, HlSpan *out, int max, int *n) {
    (void)st;
    int i = 0;
    int cmd_expected = 1;
    while (i < len) {
        unsigned char ch = (unsigned char)s[i];
        if (ch == ' ' || ch == '\t') {
            int a = i;
            while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
            emit(out, max, n, a, i - a, HC_TEXT);
            continue;
        }
        if (ch == '#' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t' ||
                          s[i - 1] == ';' || s[i - 1] == '|' || s[i - 1] == '&')) {
            emit(out, max, n, i, len - i, HC_COMMENT);
            break;
        }
        if (ch == '\'') {
            int a = i;
            i++;
            while (i < len && s[i] != '\'') i++;
            if (i < len) i++;
            emit(out, max, n, a, i - a, HC_STRING);
            cmd_expected = 0;
            continue;
        }
        if (ch == '"') {
            int a = i;
            i = scan_plain_string(s, len, i);
            emit(out, max, n, a, i - a, HC_STRING);
            cmd_expected = 0;
            continue;
        }
        if (ch == '\\' && i + 1 < len) {
            emit(out, max, n, i, 2, HC_STRING);
            i += 2;
            continue;
        }
        if (ch == '$') {
            int a = i;
            i++;
            if (i < len && s[i] == '{') {
                while (i < len && s[i] != '}') i++;
                if (i < len) i++;
            } else if (i < len && (s[i] == '?' || s[i] == '#' || s[i] == '@' || s[i] == '*' ||
                                   s[i] == '$' || s[i] == '!' || s[i] == '-' || isdigit((unsigned char)s[i]))) {
                i++;
            } else {
                while (i < len && (is_word_char((unsigned char)s[i]))) i++;
            }
            emit(out, max, n, a, i - a, HC_CONST);
            cmd_expected = 0;
            continue;
        }
        if (ch == '-' && i + 1 < len &&
            (isalpha((unsigned char)s[i + 1]) || s[i + 1] == '-') &&
            (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t')) {
            int a = i;
            i++;
            while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '-' || s[i] == '_' || s[i] == '='))
                i++;
            emit(out, max, n, a, i - a, HC_TYPE);
            cmd_expected = 0;
            continue;
        }
        if (isalpha(ch) || ch == '_') {
            int a = i;
            i++;
            while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '_' ||
                               s[i] == '-' || s[i] == '.' || s[i] == '/'))
                i++;
            int wl = i - a;
            HlColor col = HC_TEXT;
            if (word_in(s + a, wl, KW_SHELL, 0)) {
                col = HC_KEYWORD;
                if ((wl == 2 && memcmp(s + a, "do", 2) == 0) ||
                    (wl == 4 && memcmp(s + a, "then", 4) == 0) ||
                    (wl == 4 && memcmp(s + a, "else", 4) == 0) ||
                    (wl == 4 && memcmp(s + a, "elif", 4) == 0))
                    cmd_expected = 1;
                else
                    cmd_expected = 0;
            } else if (i < len && s[i] == '=') {
                col = HC_TYPE;
                cmd_expected = 1;
            } else if (cmd_expected) {
                col = HC_FUNC;
                cmd_expected = 0;
            }
            emit(out, max, n, a, wl, col);
            continue;
        }
        if (isdigit(ch)) {
            int a = i;
            while (i < len && (isdigit((unsigned char)s[i]) || s[i] == '.')) i++;
            emit(out, max, n, a, i - a, HC_NUMBER);
            continue;
        }
        if (ch == '|' || ch == '&' || ch == ';' || ch == '(') {
            emit(out, max, n, i, 1, HC_PUNCT);
            cmd_expected = 1;
            i++;
            continue;
        }
        if (strchr("){}[]<>", (int)ch)) {
            emit(out, max, n, i, 1, HC_PUNCT);
            i++;
            continue;
        }
        int clen = 1;
        if (ch >= 0xF0) clen = 4; else if (ch >= 0xE0) clen = 3; else if (ch >= 0xC0) clen = 2;
        if (i + clen > len) clen = len - i;
        emit(out, max, n, i, clen, HC_TEXT);
        i += clen;
    }
}

/* ------------------------------------------------------------------ */
/* JSON                                                                */
/* ------------------------------------------------------------------ */

static void scan_json(const char *s, int len, int *st, HlSpan *out, int max, int *n) {
    int i = 0;
    while (i < len) {
        if (*st == ST_BLOCK_COMMENT) {
            int a = i;
            while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++;
            if (i + 1 < len) { i += 2; *st = 0; } else i = len;
            emit(out, max, n, a, i - a, HC_COMMENT);
            continue;
        }
        unsigned char ch = (unsigned char)s[i];
        if (ch == ' ' || ch == '\t') {
            int a = i;
            while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
            emit(out, max, n, a, i - a, HC_TEXT);
            continue;
        }
        if (ch == '/' && i + 1 < len && s[i + 1] == '/') {
            emit(out, max, n, i, len - i, HC_COMMENT);
            break;
        }
        if (ch == '/' && i + 1 < len && s[i + 1] == '*') {
            int a = i;
            i += 2;
            while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++;
            if (i + 1 < len) i += 2; else { *st = ST_BLOCK_COMMENT; i = len; }
            emit(out, max, n, a, i - a, HC_COMMENT);
            continue;
        }
        if (ch == '"') {
            int a = i;
            i = scan_plain_string(s, len, i);
            HlColor col = HC_STRING;
            int j = i;
            while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
            if (j < len && s[j] == ':') col = HC_FUNC;
            emit(out, max, n, a, i - a, col);
            continue;
        }
        if (isdigit(ch) || (ch == '-' && i + 1 < len && isdigit((unsigned char)s[i + 1]))) {
            int a = i;
            if (s[i] == '-') i++;
            while (i < len && (isdigit((unsigned char)s[i]) || s[i] == '.' || s[i] == 'e' ||
                               s[i] == 'E' || s[i] == '+' || s[i] == '-'))
                i++;
            emit(out, max, n, a, i - a, HC_NUMBER);
            continue;
        }
        if (isalpha(ch)) {
            int a = i;
            while (i < len && isalpha((unsigned char)s[i])) i++;
            int wl = i - a;
            HlColor col = word_in(s + a, wl, CONST_WORDS, 0) ? HC_CONST : HC_TEXT;
            emit(out, max, n, a, wl, col);
            continue;
        }
        if (strchr("{}[],:", (int)ch)) {
            emit(out, max, n, i, 1, HC_PUNCT);
            i++;
            continue;
        }
        emit(out, max, n, i, 1, HC_TEXT);
        i++;
    }
}

/* ------------------------------------------------------------------ */
/* HTML / XML                                                          */
/* ------------------------------------------------------------------ */

static void scan_html(const char *s, int len, int *st, HlSpan *out, int max, int *n) {
    int i = 0;
    int in_tag = (*st == ST_HTML_TAG);
    while (i < len) {
        if (*st == ST_HTML_COMMENT) {
            int a = i;
            while (i + 2 < len && !(s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>')) i++;
            if (i + 2 < len) { i += 3; *st = 0; } else i = len;
            emit(out, max, n, a, i - a, HC_COMMENT);
            continue;
        }
        if (!in_tag) {
            if (i + 3 < len && s[i] == '<' && s[i + 1] == '!' && s[i + 2] == '-' && s[i + 3] == '-') {
                emit(out, max, n, i, 4, HC_COMMENT);
                i += 4;
                *st = ST_HTML_COMMENT;
                continue;
            }
            if (s[i] == '<') {
                emit(out, max, n, i, 1, HC_PUNCT);
                i++;
                if (i < len && (s[i] == '/' || s[i] == '!' || s[i] == '?')) {
                    emit(out, max, n, i, 1, HC_PUNCT);
                    i++;
                }
                if (i < len && (isalpha((unsigned char)s[i]) || s[i] == '_' || s[i] == ':')) {
                    int a = i;
                    i++;
                    while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '_' ||
                                       s[i] == '-' || s[i] == ':' || s[i] == '.'))
                        i++;
                    emit(out, max, n, a, i - a, HC_TAG);
                }
                in_tag = 1;
                continue;
            }
            if (s[i] == '&') {
                int a = i;
                int j = i + 1;
                if (j < len && s[j] == '#') j++;
                while (j < len && j - i < 12 && (isalnum((unsigned char)s[j]) || s[j] == '#')) j++;
                if (j < len && s[j] == ';') {
                    emit(out, max, n, a, j + 1 - a, HC_CONST);
                    i = j + 1;
                    continue;
                }
            }
            int a = i;
            while (i < len && s[i] != '<' && s[i] != '&') i++;
            if (i > a) emit(out, max, n, a, i - a, HC_TEXT);
            else if (s[i] == '&') { emit(out, max, n, i, 1, HC_TEXT); i++; }
            continue;
        }
        /* inside a tag */
        unsigned char ch = (unsigned char)s[i];
        if (ch == '>') {
            emit(out, max, n, i, 1, HC_PUNCT);
            i++;
            in_tag = 0;
            *st = 0;
            continue;
        }
        if (ch == '/' && i + 1 < len && s[i + 1] == '>') {
            emit(out, max, n, i, 2, HC_PUNCT);
            i += 2;
            in_tag = 0;
            *st = 0;
            continue;
        }
        if (ch == ' ' || ch == '\t') {
            int a = i;
            while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
            emit(out, max, n, a, i - a, HC_TEXT);
            continue;
        }
        if (ch == '"' || ch == '\'') {
            int a = i;
            i = scan_plain_string(s, len, i);
            emit(out, max, n, a, i - a, HC_STRING);
            continue;
        }
        if (ch == '=') {
            emit(out, max, n, i, 1, HC_PUNCT);
            i++;
            continue;
        }
        if (isalpha(ch) || ch == '_' || ch == '-' || ch == ':' || ch == '@' || ch == '.') {
            int a = i;
            i++;
            while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '-' ||
                               s[i] == ':' || s[i] == '@' || s[i] == '.'))
                i++;
            emit(out, max, n, a, i - a, HC_TYPE);
            continue;
        }
        emit(out, max, n, i, 1, HC_PUNCT);
        i++;
    }
    if (in_tag) *st = ST_HTML_TAG;
    else if (*st == ST_HTML_TAG) *st = 0;
}

/* ------------------------------------------------------------------ */
/* CSS (state bits: CSS_COMMENT | CSS_BLOCK | CSS_VALUE)               */
/* ------------------------------------------------------------------ */

static int is_hex_digits(const char *s, int len) {
    if (len <= 0) return 0;
    for (int i = 0; i < len; i++) if (!isxdigit((unsigned char)s[i])) return 0;
    return 1;
}

static void scan_css(const char *s, int len, int *st, HlSpan *out, int max, int *n) {
    int i = 0;
    int in_comment = (*st & CSS_COMMENT) != 0;
    while (i < len) {
        if (in_comment) {
            int a = i;
            while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++;
            if (i + 1 < len) { i += 2; in_comment = 0; *st &= ~CSS_COMMENT; }
            else i = len;
            emit(out, max, n, a, i - a, HC_COMMENT);
            continue;
        }
        unsigned char ch = (unsigned char)s[i];
        if (ch == ' ' || ch == '\t') {
            int a = i;
            while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
            emit(out, max, n, a, i - a, HC_TEXT);
            continue;
        }
        if (ch == '/' && i + 1 < len && s[i + 1] == '*') {
            int a = i;
            i += 2;
            in_comment = 1;
            *st |= CSS_COMMENT;
            while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++;
            if (i + 1 < len) { i += 2; in_comment = 0; *st &= ~CSS_COMMENT; } else i = len;
            emit(out, max, n, a, i - a, HC_COMMENT);
            continue;
        }
        if (ch == '"' || ch == '\'') {
            int a = i;
            i = scan_plain_string(s, len, i);
            emit(out, max, n, a, i - a, HC_STRING);
            continue;
        }
        if (ch == '{') {
            emit(out, max, n, i, 1, HC_PUNCT);
            *st |= CSS_BLOCK;
            *st &= ~CSS_VALUE;
            i++;
            continue;
        }
        if (ch == '}') {
            emit(out, max, n, i, 1, HC_PUNCT);
            *st &= ~(CSS_BLOCK | CSS_VALUE);
            i++;
            continue;
        }
        if (ch == ';') {
            emit(out, max, n, i, 1, HC_PUNCT);
            *st &= ~CSS_VALUE;
            i++;
            continue;
        }
        if (ch == ':') {
            emit(out, max, n, i, 1, HC_PUNCT);
            if (*st & CSS_BLOCK) *st |= CSS_VALUE;
            i++;
            continue;
        }
        if (ch == '@') {
            int a = i;
            i++;
            while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '-' || s[i] == '_')) i++;
            emit(out, max, n, a, i - a, HC_KEYWORD);
            continue;
        }
        if (ch == '#') {
            int a = i;
            i++;
            while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '-' || s[i] == '_')) i++;
            int hl = i - a - 1;
            if (is_hex_digits(s + a + 1, hl) && (hl == 3 || hl == 4 || hl == 6 || hl == 8))
                emit(out, max, n, a, i - a, HC_NUMBER);
            else
                emit(out, max, n, a, i - a, HC_TAG);
            continue;
        }
        if (isdigit(ch) || (ch == '.' && i + 1 < len && isdigit((unsigned char)s[i + 1]))) {
            int a = i;
            if (ch == '.') i++;
            while (i < len && (isdigit((unsigned char)s[i]) || s[i] == '.')) i++;
            while (i < len && (isalpha((unsigned char)s[i]) || s[i] == '%')) i++;
            emit(out, max, n, a, i - a, HC_NUMBER);
            continue;
        }
        if (isalpha(ch) || ch == '_' || ch == '-' || ch == '.' || ch == '>' || ch == '&' ||
            ch == '*' || ch == '+' || ch == '~') {
            int a = i;
            i++;
            while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '-' || s[i] == '_')) i++;
            int wl = i - a;
            HlColor col = HC_TAG;
            if (ch == '.' || ch == '>' || ch == '*' || ch == '&' || ch == '+' || ch == '~') {
                col = HC_PUNCT;
            } else if (*st & CSS_VALUE) {
                col = (i < len && s[i] == '(') ? HC_FUNC : HC_CONST;
            } else {
                int j = i;
                while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
                if (j < len && s[j] == '(') col = HC_FUNC;
                else if (j < len && s[j] == ':') col = HC_FUNC;
                else col = HC_TAG;
            }
            emit(out, max, n, a, wl, col);
            continue;
        }
        if (strchr("()[],=<>!+*/%", (int)ch)) {
            emit(out, max, n, i, 1, HC_PUNCT);
            i++;
            continue;
        }
        emit(out, max, n, i, 1, HC_TEXT);
        i++;
    }
}

/* ------------------------------------------------------------------ */
/* Markdown                                                            */
/* ------------------------------------------------------------------ */

static int md_is_fence(const char *s, int len, int *marker_len) {
    int i = 0;
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    if (i + 2 < len && (s[i] == '`' || s[i] == '~') && s[i + 1] == s[i] && s[i + 2] == s[i]) {
        char c = s[i];
        int j = i;
        while (j < len && s[j] == c) j++;
        *marker_len = j - i;
        return 1;
    }
    return 0;
}

static void scan_md_inline(const char *s, int len, int i, HlSpan *out, int max, int *n) {
    while (i < len) {
        unsigned char ch = (unsigned char)s[i];
        if (ch == '`') {
            int run = 0;
            while (i + run < len && s[i + run] == '`') run++;
            int j = i + run;
            int found = -1;
            while (j < len) {
                if (s[j] == '`') {
                    int r2 = 0;
                    while (j + r2 < len && s[j + r2] == '`') r2++;
                    if (r2 == run) { found = j; break; }
                    j += r2;
                } else j++;
            }
            if (found >= 0) {
                emit(out, max, n, i, found + run - i, HC_STRING);
                i = found + run;
            } else {
                emit(out, max, n, i, run, HC_TEXT);
                i += run;
            }
            continue;
        }
        if ((ch == '*' || ch == '_')) {
            int run = 0;
            while (i + run < len && s[i + run] == ch) run++;
            if (run >= 1 && i + run < len && s[i + run] != ' ') {
                int j = i + run;
                int found = -1;
                while (j < len) {
                    if (s[j] == ch) {
                        int r2 = 0;
                        while (j + r2 < len && s[j + r2] == ch) r2++;
                        if (r2 == run) { found = j; break; }
                        j += r2;
                    } else j++;
                }
                if (found > i + run) {
                    emit(out, max, n, i, run, HC_KEYWORD);
                    emit(out, max, n, i + run, found - (i + run), HC_TYPE);
                    emit(out, max, n, found, run, HC_KEYWORD);
                    i = found + run;
                    continue;
                }
            }
            emit(out, max, n, i, run, HC_TEXT);
            i += run;
            continue;
        }
        if (ch == '[' || (ch == '!' && i + 1 < len && s[i + 1] == '[')) {
            int open = (ch == '!') ? i + 1 : i;
            int close = -1;
            for (int j = open + 1; j < len; j++) {
                if (s[j] == ']' && j + 1 < len && s[j + 1] == '(') { close = j; break; }
            }
            if (close > 0) {
                int end = close + 2;
                while (end < len && s[end] != ')') end++;
                if (end < len) end++;
                if (ch == '!') emit(out, max, n, i, 1, HC_PUNCT);
                emit(out, max, n, open, 1, HC_PUNCT);
                emit(out, max, n, open + 1, close - open - 1, HC_FUNC);
                emit(out, max, n, close, 1, HC_PUNCT);
                emit(out, max, n, close + 1, end - close - 1, HC_STRING);
                i = end;
                continue;
            }
            emit(out, max, n, i, 1, HC_TEXT);
            i++;
            continue;
        }
        if (ch == '<') {
            int j = i + 1;
            while (j < len && s[j] != '>' && s[j] != ' ') j++;
            if (j < len && s[j] == '>') {
                emit(out, max, n, i, j + 1 - i, HC_TAG);
                i = j + 1;
                continue;
            }
        }
        int a = i;
        i++;
        while (i < len) {
            unsigned char c2 = (unsigned char)s[i];
            if (c2 == '`' || c2 == '*' || c2 == '_' || c2 == '[' || c2 == '<' ||
                (c2 == '!' && i + 1 < len && s[i + 1] == '['))
                break;
            i++;
        }
        emit(out, max, n, a, i - a, HC_TEXT);
    }
}

static void scan_markdown(const char *s, int len, int *st, HlSpan *out, int max, int *n) {
    int marker = 0;
    if (*st == ST_MD_FENCE) {
        if (md_is_fence(s, len, &marker)) {
            emit(out, max, n, 0, len, HC_KEYWORD);
            *st = 0;
        } else {
            emit(out, max, n, 0, len, HC_TEXT);
        }
        return;
    }
    if (md_is_fence(s, len, &marker)) {
        emit(out, max, n, 0, len, HC_KEYWORD);
        *st = ST_MD_FENCE;
        return;
    }
    int i = 0;
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    if (i > 0) emit(out, max, n, 0, i, HC_TEXT);
    if (i >= len) return;
    /* horizontal rule */
    {
        char c = s[i];
        if (c == '-' || c == '*' || c == '_') {
            int count = 0, only = 1;
            for (int j = i; j < len; j++) {
                if (s[j] == c) count++;
                else if (s[j] != ' ' && s[j] != '\t') { only = 0; break; }
            }
            if (only && count >= 3) {
                emit(out, max, n, i, len - i, HC_COMMENT);
                return;
            }
        }
    }
    if (s[i] == '#') {
        int j = i;
        while (j < len && s[j] == '#') j++;
        if (j - i <= 6 && (j == len || s[j] == ' ' || s[j] == '\t')) {
            emit(out, max, n, i, j - i, HC_KEYWORD);
            if (j < len) emit(out, max, n, j, len - j, HC_TYPE);
            return;
        }
    }
    while (i < len) {
        if (s[i] == '>') {
            emit(out, max, n, i, 1, HC_COMMENT);
            i++;
            continue;
        }
        if (s[i] == ' ' || s[i] == '\t') {
            int a = i;
            while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
            emit(out, max, n, a, i - a, HC_TEXT);
            continue;
        }
        break;
    }
    if (i < len && (s[i] == '-' || s[i] == '+' || s[i] == '*') && i + 1 < len &&
        (s[i + 1] == ' ' || s[i + 1] == '\t')) {
        emit(out, max, n, i, 1, HC_KEYWORD);
        i++;
    } else if (i < len && isdigit((unsigned char)s[i])) {
        int j = i;
        while (j < len && isdigit((unsigned char)s[j])) j++;
        if (j < len && (s[j] == '.' || s[j] == ')') && j + 1 < len && s[j + 1] == ' ') {
            emit(out, max, n, i, j + 1 - i, HC_KEYWORD);
            i = j + 1;
        }
    } else if (i + 2 < len && s[i] == '[' && (s[i + 1] == ' ' || s[i + 1] == 'x' || s[i + 1] == 'X') &&
               s[i + 2] == ']') {
        emit(out, max, n, i, 3, HC_KEYWORD);
        i += 3;
    }
    scan_md_inline(s, len, i, out, max, n);
}

/* ------------------------------------------------------------------ */
/* YAML                                                                */
/* ------------------------------------------------------------------ */

static void scan_yaml(const char *s, int len, int *st, HlSpan *out, int max, int *n) {
    (void)st;
    int i = 0;
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    if (i > 0) emit(out, max, n, 0, i, HC_TEXT);
    while (i < len && s[i] == '-' && i + 1 < len && (s[i + 1] == ' ' || s[i + 1] == '\t')) {
        emit(out, max, n, i, 1, HC_KEYWORD);
        i++;
        while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    }
    if (i >= len) return;
    if (s[i] == '#') {
        emit(out, max, n, i, len - i, HC_COMMENT);
        return;
    }
    /* Find a mapping key: text up to ':' outside quotes. */
    int key_end = -1;
    {
        int j = i;
        char q = 0;
        while (j < len) {
            char c = s[j];
            if (q) {
                if (c == '\\' && q == '"' && j + 1 < len) { j += 2; continue; }
                if (c == q) q = 0;
                j++;
            } else if (c == '"' || c == '\'') {
                q = c;
                j++;
            } else if (c == ':' && (j + 1 == len || s[j + 1] == ' ' || s[j + 1] == '\t')) {
                key_end = j;
                break;
            } else if (c == '#' && j > i && (s[j - 1] == ' ' || s[j - 1] == '\t')) {
                break;
            } else {
                j++;
            }
        }
    }
    int value_mode = 0;
    if (key_end > i) {
        int ks = i, ke = key_end;
        while (ke > ks && (s[ke - 1] == ' ' || s[ke - 1] == '\t')) ke--;
        emit(out, max, n, ks, ke - ks, HC_FUNC);
        if (ke < key_end) emit(out, max, n, ke, key_end - ke, HC_TEXT);
        emit(out, max, n, key_end, 1, HC_PUNCT);
        i = key_end + 1;
        value_mode = 1;
    }
    (void)value_mode;
    while (i < len) {
        unsigned char ch = (unsigned char)s[i];
        if (ch == ' ' || ch == '\t') {
            int a = i;
            while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
            emit(out, max, n, a, i - a, HC_TEXT);
            continue;
        }
        if (ch == '#' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t')) {
            emit(out, max, n, i, len - i, HC_COMMENT);
            break;
        }
        if (ch == '"' || ch == '\'') {
            int a = i;
            i = scan_plain_string(s, len, i);
            emit(out, max, n, a, i - a, HC_STRING);
            continue;
        }
        if ((ch == '&' || ch == '*') && i + 1 < len && is_word_char((unsigned char)s[i + 1])) {
            int a = i;
            i++;
            while (i < len && (is_word_char((unsigned char)s[i]) || s[i] == '-')) i++;
            emit(out, max, n, a, i - a, HC_FUNC);
            continue;
        }
        if ((ch == '|' || ch == '>') && (i + 1 == len || s[i + 1] == ' ' || s[i + 1] == '\t' ||
                                         s[i + 1] == '-' || s[i + 1] == '+')) {
            int a = i;
            i++;
            while (i < len && (s[i] == '-' || s[i] == '+' || isdigit((unsigned char)s[i]))) i++;
            emit(out, max, n, a, i - a, HC_KEYWORD);
            continue;
        }
        if (isdigit(ch) || (ch == '-' && i + 1 < len && isdigit((unsigned char)s[i + 1]))) {
            int a = i;
            if (ch == '-') i++;
            while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '.' || s[i] == ':' ||
                               s[i] == '+' || s[i] == '-'))
                i++;
            emit(out, max, n, a, i - a, HC_NUMBER);
            continue;
        }
        if (is_word_start(ch)) {
            int a = i;
            i++;
            while (i < len && (is_word_char((unsigned char)s[i]) || s[i] == '-' || s[i] == '.' ||
                               s[i] == '/'))
                i++;
            int wl = i - a;
            HlColor col = HC_TEXT;
            if (word_in(s + a, wl, KW_YAML, 1)) col = HC_CONST;
            else if (i < len && s[i] == ':') col = HC_FUNC;
            emit(out, max, n, a, wl, col);
            continue;
        }
        if (strchr("[]{}:,", (int)ch)) {
            emit(out, max, n, i, 1, HC_PUNCT);
            i++;
            continue;
        }
        emit(out, max, n, i, 1, HC_TEXT);
        i++;
    }
}

/* ------------------------------------------------------------------ */
/* SQL                                                                 */
/* ------------------------------------------------------------------ */

static void scan_sql(const char *s, int len, int *st, HlSpan *out, int max, int *n) {
    int i = 0;
    while (i < len) {
        if (*st == ST_BLOCK_COMMENT) {
            int a = i;
            while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++;
            if (i + 1 < len) { i += 2; *st = 0; } else i = len;
            emit(out, max, n, a, i - a, HC_COMMENT);
            continue;
        }
        unsigned char ch = (unsigned char)s[i];
        if (ch == ' ' || ch == '\t') {
            int a = i;
            while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
            emit(out, max, n, a, i - a, HC_TEXT);
            continue;
        }
        if (ch == '-' && i + 1 < len && s[i + 1] == '-') {
            emit(out, max, n, i, len - i, HC_COMMENT);
            break;
        }
        if (ch == '/' && i + 1 < len && s[i + 1] == '*') {
            int a = i;
            i += 2;
            while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++;
            if (i + 1 < len) i += 2; else { *st = ST_BLOCK_COMMENT; i = len; }
            emit(out, max, n, a, i - a, HC_COMMENT);
            continue;
        }
        if (ch == '\'') {
            int a = i;
            i++;
            while (i < len) {
                if (s[i] == '\'') {
                    if (i + 1 < len && s[i + 1] == '\'') { i += 2; continue; }
                    i++;
                    break;
                }
                i++;
            }
            emit(out, max, n, a, i - a, HC_STRING);
            continue;
        }
        if (ch == '"' || ch == '`') {
            int a = i;
            i = scan_plain_string(s, len, i);
            emit(out, max, n, a, i - a, HC_TYPE);
            continue;
        }
        if (isdigit(ch)) {
            int a = i;
            while (i < len && (isdigit((unsigned char)s[i]) || s[i] == '.')) i++;
            emit(out, max, n, a, i - a, HC_NUMBER);
            continue;
        }
        if (isalpha(ch) || ch == '_') {
            int a = i;
            i++;
            while (i < len && (is_word_char((unsigned char)s[i]))) i++;
            int wl = i - a;
            HlColor col = HC_TEXT;
            if (word_in(s + a, wl, KW_SQL, 1)) col = HC_KEYWORD;
            else if (i < len && s[i] == '(') col = HC_FUNC;
            emit(out, max, n, a, wl, col);
            continue;
        }
        if (strchr("()[]{};,.:+-*/%=<>!|", (int)ch)) {
            emit(out, max, n, i, 1, HC_PUNCT);
            i++;
            continue;
        }
        emit(out, max, n, i, 1, HC_TEXT);
        i++;
    }
}

/* ------------------------------------------------------------------ */

int hl_line(LangKind lang, const char *line, int len, int *state,
            HlSpan *out, int max_out) {
    int n = 0;
    if (!line || len <= 0) return 0;
    if (!out) max_out = 0;
    switch (lang) {
    case LANG_C:
    case LANG_CPP:
    case LANG_JS:
    case LANG_TS:
    case LANG_RUST:
    case LANG_GO:
    case LANG_JAVA:
    case LANG_CSHARP:
        scan_clike(lang, line, len, state, out, max_out, &n);
        break;
    case LANG_PYTHON:
        scan_python(line, len, state, out, max_out, &n);
        break;
    case LANG_SHELL:
        scan_shell(line, len, state, out, max_out, &n);
        break;
    case LANG_JSON:
        scan_json(line, len, state, out, max_out, &n);
        break;
    case LANG_HTML:
        scan_html(line, len, state, out, max_out, &n);
        break;
    case LANG_CSS:
        scan_css(line, len, state, out, max_out, &n);
        break;
    case LANG_MARKDOWN:
        scan_markdown(line, len, state, out, max_out, &n);
        break;
    case LANG_YAML:
        scan_yaml(line, len, state, out, max_out, &n);
        break;
    case LANG_SQL:
        scan_sql(line, len, state, out, max_out, &n);
        break;
    default:
        emit(out, max_out, &n, 0, len, HC_TEXT);
        break;
    }
    return n;
}
