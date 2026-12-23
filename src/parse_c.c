#include "segmenta.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_ident_start(char c) {
    return isalpha((unsigned char)c) || c == '_';
}

static bool is_ident_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static bool is_c_control_word(const char *w) {
    static const char *const KW[] = {
        "if", "for", "while", "switch", "return", "sizeof", "else",
        "do", "goto", "typedef", "struct", "enum", "union", "case",
        "__attribute__", "__attribute", "__declspec", "alignas", "_Alignas",
        "_Noreturn", "typeof", "__typeof__", "_Generic",
        "static_assert", "_Static_assert"
    };
    for (size_t i = 0; i < sizeof(KW) / sizeof(KW[0]); i++) {
        if (strcmp(w, KW[i]) == 0) return true;
    }
    return false;
}

static bool is_c_paren_attr_kw(const char *s, size_t len) {
    return (len == 13 && strncmp(s, "__attribute__", 13) == 0) ||
           (len == 11 && strncmp(s, "__attribute", 11) == 0) ||
           (len == 10 && strncmp(s, "__declspec", 10) == 0) ||
           (len == 7  && strncmp(s, "alignas", 7) == 0) ||
           (len == 8  && strncmp(s, "_Alignas", 8) == 0);
}

/* Return true if src[i] is a C23 numeric digit separator (e.g. 1'000, 0xFF'FF). */
static bool is_c_digit_sep(const char *src, size_t i, size_t n) {
    if (src[i] != '\'' || i == 0 || i + 1 >= n) return false;
    if (!isalnum((unsigned char)src[i - 1]) || !isalnum((unsigned char)src[i + 1]))
        return false;
    size_t k = i;
    while (k > 0 && (isalnum((unsigned char)src[k - 1]) ||
                     src[k - 1] == '_' || src[k - 1] == '\'')) {
        k--;
    }
    return isdigit((unsigned char)src[k]) != 0;
}

/* Strip C comments while keeping strings and preprocessor directives intact. */
static char *strip_c_comments_only(const char *src) {
    size_t n = strlen(src);
    char *out = sgm_xmalloc(n + 1);
    size_t i = 0;

    while (i < n) {
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '/') {
            while (i < n && src[i] != '\n') out[i++] = ' ';
            continue;
        }
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '*') {
            out[i++] = ' ';
            out[i++] = ' ';
            while (i < n) {
                if (src[i] == '*' && i + 1 < n && src[i + 1] == '/') {
                    out[i++] = ' ';
                    out[i++] = ' ';
                    break;
                }
                out[i] = (src[i] == '\n') ? '\n' : ' ';
                i++;
            }
            continue;
        }
        if (src[i] == '"' || src[i] == '\'') {
            if (is_c_digit_sep(src, i, n)) {
                out[i] = src[i];
                i++;
                continue;
            }
            char q = src[i];
            out[i] = src[i];
            i++;
            while (i < n) {
                if (src[i] == '\\' && i + 1 < n) {
                    out[i] = src[i];
                    i++;
                    out[i] = src[i];
                    i++;
                    continue;
                }
                char c = src[i];
                out[i++] = c;
                if (c == q || c == '\n') break;
            }
            continue;
        }
        out[i] = src[i];
        i++;
    }
    out[n] = '\0';
    return out;
}

static void extract_c_includes(const char *src, SgmCard *card) {
    char *no_comments = strip_c_comments_only(src);
    const char *p = no_comments;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        const char *s = p;
        const char *end = p + len;
        while (s < end && (*s == ' ' || *s == '\t')) s++;
        if (s < end && *s == '#') {
            s++;
            while (s < end && (*s == ' ' || *s == '\t')) s++;
            if ((size_t)(end - s) > 7 && strncmp(s, "include", 7) == 0 &&
                !is_ident_char(s[7])) {
                s += 7;
                while (s < end && (*s == ' ' || *s == '\t')) s++;
                if (s < end && (*s == '"' || *s == '<')) {
                    char close = (*s == '"') ? '"' : '>';
                    const char *start = s + 1;
                    const char *q = start;
                    while (q < end && *q != close) q++;
                    if (q < end && q > start) {
                        char *inc = sgm_strndup(start, (size_t)(q - start));
                        StrBuf disp;
                        sb_init(&disp);
                        char open_ch[2] = { *s, '\0' };
                        char close_ch[2] = { close, '\0' };
                        sb_append(&disp, open_ch);
                        sb_append(&disp, inc);
                        sb_append(&disp, close_ch);
                        strlist_push_unique(&card->imports, disp.buf);
                        sb_free(&disp);
                        free(inc);
                    }
                }
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    free(no_comments);
}

/* Strip C comments, string/char literals, and preprocessor directives into spaces. */
static char *strip_c_noise(const char *src) {
    size_t n = strlen(src);
    char *out = sgm_xmalloc(n + 1);
    size_t i = 0;
    bool line_start = true;

    while (i < n) {
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '/') {
            while (i < n && src[i] != '\n') out[i++] = ' ';
            continue;
        }
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '*') {
            out[i++] = ' ';
            out[i++] = ' ';
            while (i < n) {
                if (src[i] == '*' && i + 1 < n && src[i + 1] == '/') {
                    out[i++] = ' ';
                    out[i++] = ' ';
                    break;
                }
                out[i] = (src[i] == '\n') ? '\n' : ' ';
                i++;
            }
            continue;
        }
        if (src[i] == '"' || src[i] == '\'') {
            if (is_c_digit_sep(src, i, n)) {
                out[i] = src[i];
                i++;
                line_start = false;
                continue;
            }
            char q = src[i];
            out[i++] = ' ';
            line_start = false;
            while (i < n) {
                if (src[i] == '\\' && i + 2 < n && src[i + 1] == '\r' && src[i + 2] == '\n') {
                    out[i++] = ' ';
                    out[i++] = ' ';
                    out[i++] = '\n';
                    continue;
                }
                if (src[i] == '\\' && i + 1 < n) {
                    out[i++] = ' ';
                    out[i] = (src[i] == '\n') ? '\n' : ' ';
                    i++;
                    continue;
                }
                char c = src[i];
                if (c == '\n') {
                    out[i++] = '\n';
                    line_start = true;
                    break;
                }
                out[i++] = ' ';
                if (c == q) break;
            }
            continue;
        }
        if (line_start && src[i] == '#') {
            while (i < n) {
                if (src[i] == '/' && i + 1 < n && src[i + 1] == '/') {
                    while (i < n && src[i] != '\n') out[i++] = ' ';
                    break;
                }
                if (src[i] == '/' && i + 1 < n && src[i + 1] == '*') {
                    out[i++] = ' ';
                    out[i++] = ' ';
                    while (i < n) {
                        if (src[i] == '*' && i + 1 < n && src[i + 1] == '/') {
                            out[i++] = ' ';
                            out[i++] = ' ';
                            break;
                        }
                        out[i] = (src[i] == '\n') ? '\n' : ' ';
                        i++;
                    }
                    continue;
                }
                if ((src[i] == '"' || src[i] == '\'') && !is_c_digit_sep(src, i, n)) {
                    char q = src[i];
                    out[i++] = ' ';
                    while (i < n) {
                        if (src[i] == '\\' && i + 2 < n && src[i + 1] == '\r' && src[i + 2] == '\n') {
                            out[i++] = ' ';
                            out[i++] = ' ';
                            out[i++] = '\n';
                            continue;
                        }
                        if (src[i] == '\\' && i + 1 < n) {
                            out[i++] = ' ';
                            out[i] = (src[i] == '\n') ? '\n' : ' ';
                            i++;
                            continue;
                        }
                        if (src[i] == '\n') break;
                        char c = src[i];
                        out[i++] = ' ';
                        if (c == q) break;
                    }
                    continue;
                }
                if (src[i] == '\\' && i + 1 < n && src[i + 1] == '\n') {
                    out[i++] = ' ';
                    out[i++] = '\n';
                    continue;
                }
                if (src[i] == '\\' && i + 2 < n && src[i + 1] == '\r' && src[i + 2] == '\n') {
                    out[i++] = ' ';
                    out[i++] = ' ';
                    out[i++] = '\n';
                    continue;
                }
                if (src[i] == '\n') break;
                out[i++] = ' ';
            }
            continue;
        }
        if (src[i] == '\n') {
            out[i++] = '\n';
            line_start = true;
        } else {
            if (src[i] != ' ' && src[i] != '\t') line_start = false;
            out[i] = src[i];
            i++;
        }
    }
    out[n] = '\0';
    return out;
}

static size_t find_matching_delim(const char *s, size_t open_pos, size_t end,
                                  char open_c, char close_c) {
    int depth = 0;
    for (size_t i = open_pos; i < end && s[i]; i++) {
        if (s[i] == open_c) depth++;
        else if (s[i] == close_c) {
            depth--;
            if (depth == 0) return i;
        }
    }
    return end;
}

static char *summarize_c_body(const char *body, size_t len, bool is_enum) {
    char *raw = sgm_strndup(body, len);
    StrBuf out;
    sb_init(&out);
    size_t count = 0;

    char delim = is_enum ? ',' : ';';
    size_t i = 0;
    int nested = 0;
    size_t seg_start = 0;

    while (i <= len) {
        char c = (i < len) ? raw[i] : delim;
        if (c == '{' || c == '(') nested++;
        else if (c == '}' || c == ')') { if (nested > 0) nested--; }
        else if (c == delim && nested == 0) {
            char *piece = sgm_strndup(raw + seg_start, i - seg_start);
            char *clean = sgm_collapse_ws(piece);
            free(piece);
            if (clean[0]) {
                if (is_enum) {
                    char *eq = strchr(clean, '=');
                    if (eq) {
                        *eq = '\0';
                        sgm_trim_inplace(clean);
                    }
                }
                if (clean[0]) {
                    if (count > 0) sb_append(&out, ", ");
                    sb_append(&out, clean);
                    count++;
                }
            }
            free(clean);
            seg_start = i + 1;
        }
        i++;
    }
    free(raw);
    return out.buf;
}

static bool match_c_kw(const char *s, size_t i, size_t end, const char *kw) {
    size_t l = strlen(kw);
    return i + l <= end && strncmp(s + i, kw, l) == 0 &&
           (i + l == end || !is_ident_char(s[i + l]));
}

static void skip_c_ws_and_attrs(const char *s, size_t *pos, size_t end) {
    size_t i = *pos;
    for (;;) {
        while (i < end && isspace((unsigned char)s[i])) i++;
        if (i + 1 < end && s[i] == '[' && s[i + 1] == '[') {
            size_t close = find_matching_delim(s, i, end, '[', ']');
            if (close >= end) break;
            i = close + 1;
            continue;
        }
        if (i < end && is_ident_start(s[i])) {
            size_t id0 = i;
            size_t k = i;
            while (k < end && is_ident_char(s[k])) k++;
            if (is_c_paren_attr_kw(s + id0, k - id0)) {
                while (k < end && isspace((unsigned char)s[k])) k++;
                if (k < end && s[k] == '(') {
                    size_t close = find_matching_delim(s, k, end, '(', ')');
                    if (close < end) {
                        i = close + 1;
                        continue;
                    }
                }
            }
        }
        break;
    }
    *pos = i;
}

static char *strip_c_attrs(const char *s, size_t len) {
    char *out = sgm_xmalloc(len + 1);
    size_t i = 0;
    size_t w = 0;
    while (i < len) {
        if (i + 1 < len && s[i] == '[' && s[i + 1] == '[') {
            size_t close = find_matching_delim(s, i, len, '[', ']');
            if (close < len) {
                out[w++] = ' ';
                i = close + 1;
                continue;
            }
        }
        if (is_ident_start(s[i]) && (i == 0 || !is_ident_char(s[i - 1]))) {
            size_t k = i;
            while (k < len && is_ident_char(s[k])) k++;
            if (is_c_paren_attr_kw(s + i, k - i)) {
                size_t p = k;
                while (p < len && isspace((unsigned char)s[p])) p++;
                if (p < len && s[p] == '(') {
                    size_t close = find_matching_delim(s, p, len, '(', ')');
                    if (close < len) {
                        out[w++] = ' ';
                        i = close + 1;
                        continue;
                    }
                }
            }
        }
        out[w++] = s[i++];
    }
    out[w] = '\0';
    return out;
}

static void parse_c_type_decl(const char *s, size_t *pos, size_t end, SgmCard *card) {
    size_t i = *pos;
    bool is_typedef = false;

    for (;;) {
        skip_c_ws_and_attrs(s, &i, end);
        if (match_c_kw(s, i, end, "typedef")) {
            is_typedef = true;
            i += 7;
        } else if (match_c_kw(s, i, end, "static")) {
            i += 6;
        } else if (match_c_kw(s, i, end, "extern")) {
            i += 6;
        } else if (match_c_kw(s, i, end, "const")) {
            i += 5;
        } else if (match_c_kw(s, i, end, "volatile")) {
            i += 8;
        } else {
            break;
        }
    }

    const char *kind = NULL;
    if (match_c_kw(s, i, end, "struct")) { kind = "struct"; i += 6; }
    else if (match_c_kw(s, i, end, "enum")) { kind = "enum"; i += 4; }
    else if (match_c_kw(s, i, end, "union")) { kind = "union"; i += 5; }
    if (!kind) return;

    skip_c_ws_and_attrs(s, &i, end);
    char tag[128] = "";
    if (i < end && is_ident_start(s[i])) {
        size_t t0 = i;
        while (i < end && is_ident_char(s[i])) i++;
        size_t tl = i - t0;
        if (tl >= sizeof(tag)) tl = sizeof(tag) - 1;
        memcpy(tag, s + t0, tl);
        tag[tl] = '\0';
        skip_c_ws_and_attrs(s, &i, end);
    }

    if (i >= end || s[i] != '{') return;
    size_t close = find_matching_delim(s, i, end, '{', '}');
    if (close >= end) return;

    char *values = summarize_c_body(s + i + 1, close - (i + 1), strcmp(kind, "enum") == 0);
    size_t after = close + 1;
    skip_c_ws_and_attrs(s, &after, end);

    char alias[128] = "";
    if (is_typedef && after < end && is_ident_start(s[after])) {
        size_t a0 = after;
        while (after < end && is_ident_char(s[after])) after++;
        size_t al = after - a0;
        if (al >= sizeof(alias)) al = sizeof(alias) - 1;
        memcpy(alias, s + a0, al);
        alias[al] = '\0';
    }

    const char *final_name = alias[0] ? alias : tag;
    if (final_name[0]) {
        card_add_type(card, kind, final_name, values, "");
    }
    free(values);

    while (after < end && s[after] != ';') after++;
    *pos = (after < end && s[after] == ';') ? after + 1 : after;
}

static bool c_trailing_is_func_suffix(const char *s, size_t start, size_t end) {
    size_t k = start;
    while (k < end) {
        while (k < end && isspace((unsigned char)s[k])) k++;
        if (k >= end) return true;

        /* C23 [[...]] attribute */
        if (s[k] == '[' && k + 1 < end && s[k + 1] == '[') {
            size_t close = find_matching_delim(s, k, end, '[', ']');
            if (close >= end) return false;
            k = close + 1;
            continue;
        }
        /* GCC/Clang/MSVC attribute or trailing qualifier identifier */
        if (is_ident_start(s[k])) {
            size_t id0 = k;
            while (k < end && is_ident_char(s[k])) k++;
            size_t idlen = k - id0;
            bool is_attr = is_c_paren_attr_kw(s + id0, idlen);
            while (k < end && isspace((unsigned char)s[k])) k++;
            if (is_attr && k < end && s[k] == '(') {
                size_t close = find_matching_delim(s, k, end, '(', ')');
                if (close >= end) return false;
                k = close + 1;
            }
            continue;
        }
        return false;
    }
    return true;
}

static void try_parse_c_func(const char *s, size_t stmt_start, size_t open_paren,
                             size_t close_paren, bool is_def, SgmCard *card) {
    /* Locate function name immediately before '(' */
    size_t p = open_paren;
    while (p > stmt_start && isspace((unsigned char)s[p - 1])) p--;
    size_t name_end = p;
    while (p > stmt_start && is_ident_char(s[p - 1])) p--;
    size_t name_start = p;
    if (name_end <= name_start || !is_ident_start(s[name_start])) return;

    char *name = sgm_strndup(s + name_start, name_end - name_start);
    if (is_c_control_word(name)) {
        free(name);
        return;
    }

    char *ret_raw = strip_c_attrs(s + stmt_start, name_start - stmt_start);
    char *ret = sgm_collapse_ws(ret_raw);
    free(ret_raw);
    if (!ret[0] || strstr(ret, "typedef") || strchr(ret, '=')) {
        free(name);
        free(ret);
        return;
    }

    char *params_raw = sgm_strndup(s + open_paren + 1, close_paren - (open_paren + 1));
    char *params = sgm_collapse_ws(params_raw);
    free(params_raw);

    size_t sig_sz = strlen(ret) + strlen(name) + strlen(params) + 8;
    char *sig = sgm_xmalloc(sig_sz);
    snprintf(sig, sig_sz, "%s %s(%s)", ret, name, params);

    /* Deduplicate forward declaration + definition in the same file */
    bool updated_existing = false;
    for (size_t k = 0; k < card->func_count; k++) {
        if (card->funcs[k].owner[0] == '\0' && strcmp(card->funcs[k].name, name) == 0) {
            if (is_def) {
                free(card->funcs[k].signature);
                free(card->funcs[k].params);
                free(card->funcs[k].returns);
                card->funcs[k].signature = sgm_strdup(sig);
                card->funcs[k].params = sgm_strdup(params);
                card->funcs[k].returns = sgm_strdup(ret);
            }
            updated_existing = true;
            break;
        }
    }
    if (!updated_existing) {
        card_add_func(card, "", name, sig, params, ret, "");
    }

    free(name);
    free(ret);
    free(params);
    free(sig);
}

static void parse_c_scope(const char *clean, size_t start, size_t end, SgmCard *card) {
    size_t i = start;
    size_t stmt_start = start;

    while (i < end) {
        while (i < end && isspace((unsigned char)clean[i])) i++;
        if (i >= end) break;
        if (clean[i] == ';') { i++; continue; }
        stmt_start = i;

        /* Recurse into `extern "C" { ... }` blocks (string was stripped to spaces) */
        if (match_c_kw(clean, i, end, "extern")) {
            size_t probe = i + 6;
            while (probe < end && isspace((unsigned char)clean[probe])) probe++;
            if (probe < end && clean[probe] == '{') {
                size_t close = find_matching_delim(clean, probe, end, '{', '}');
                parse_c_scope(clean, probe + 1, close, card);
                i = (close < end) ? close + 1 : end;
                continue;
            }
        }

        /* Check for [attrs|typedef|static|extern|const|volatile] struct|enum|union */
        if ((i + 1 < end && clean[i] == '[' && clean[i + 1] == '[') ||
            match_c_kw(clean, i, end, "typedef") ||
            match_c_kw(clean, i, end, "static") ||
            match_c_kw(clean, i, end, "extern") ||
            match_c_kw(clean, i, end, "const") ||
            match_c_kw(clean, i, end, "volatile") ||
            match_c_kw(clean, i, end, "struct") ||
            match_c_kw(clean, i, end, "enum") ||
            match_c_kw(clean, i, end, "union") ||
            match_c_kw(clean, i, end, "__attribute__") ||
            match_c_kw(clean, i, end, "__attribute") ||
            match_c_kw(clean, i, end, "__declspec") ||
            match_c_kw(clean, i, end, "alignas") ||
            match_c_kw(clean, i, end, "_Alignas")) {
            size_t before = i;
            parse_c_type_decl(clean, &i, end, card);
            if (i != before) continue;
        }

        /* Scan top-level statement until ';' or '{' */
        size_t paren_open = 0, paren_close = 0;
        bool has_paren = false;
        while (i < end) {
            if (i + 1 < end && clean[i] == '[' && clean[i + 1] == '[') {
                size_t close = find_matching_delim(clean, i, end, '[', ']');
                i = (close < end) ? close + 1 : end;
                continue;
            }
            if (clean[i] == '(') {
                size_t close = find_matching_delim(clean, i, end, '(', ')');
                size_t p = i;
                while (p > stmt_start && isspace((unsigned char)clean[p - 1])) p--;
                size_t id_end = p;
                while (p > stmt_start && is_ident_char(clean[p - 1])) p--;
                bool is_attr_paren = (id_end > p && is_ident_start(clean[p]) &&
                                      is_c_paren_attr_kw(clean + p, id_end - p));
                if (!has_paren && !is_attr_paren) {
                    paren_open = i;
                    paren_close = close;
                    has_paren = true;
                }
                i = (close < end) ? close + 1 : end;
                continue;
            }
            if (clean[i] == '{') {
                if (has_paren && c_trailing_is_func_suffix(clean, paren_close + 1, i)) {
                    try_parse_c_func(clean, stmt_start, paren_open, paren_close, true, card);
                }
                size_t close = find_matching_delim(clean, i, end, '{', '}');
                i = (close < end) ? close + 1 : end;
                break;
            }
            if (clean[i] == ';') {
                if (has_paren && c_trailing_is_func_suffix(clean, paren_close + 1, i)) {
                    try_parse_c_func(clean, stmt_start, paren_open, paren_close, false, card);
                }
                i++;
                break;
            }
            i++;
        }
    }
}

void parse_c_source(const char *src, SgmCard *card) {
    extract_c_includes(src, card);
    char *clean = strip_c_noise(src);
    parse_c_scope(clean, 0, strlen(clean), card);
    free(clean);
}
