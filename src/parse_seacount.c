#include "segmenta.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_sc_ident_start(char c) {
    return isalpha((unsigned char)c) || c == '_';
}

static bool is_sc_dir_char(char c) {
    return isalnum((unsigned char)c) || c == '_' || c == ':' || c == '.';
}

static bool is_sc_word_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

/* Strip Seacount nestable `#< ... >#` comments while keeping strings intact. */
static char *strip_sc_comments(const char *src) {
    size_t n = strlen(src);
    char *out = sgm_xmalloc(n + 1);
    size_t i = 0;

    while (i < n) {
        if (src[i] == '#' && i + 1 < n && src[i + 1] == '<') {
            int depth = 1;
            out[i++] = ' ';
            out[i++] = ' ';
            while (i < n && depth > 0) {
                if (src[i] == '#' && i + 1 < n && src[i + 1] == '<') {
                    depth++;
                    out[i++] = ' ';
                    out[i++] = ' ';
                } else if (src[i] == '>' && i + 1 < n && src[i + 1] == '#') {
                    depth--;
                    out[i++] = ' ';
                    out[i++] = ' ';
                } else {
                    out[i] = (src[i] == '\n') ? '\n' : ' ';
                    i++;
                }
            }
            continue;
        }
        if (src[i] == '"') {
            out[i++] = '"';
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
                if (c == '"') break;
            }
            continue;
        }
        out[i] = src[i];
        i++;
    }
    out[n] = '\0';
    return out;
}

static size_t sc_skip_string(const char *s, size_t i, size_t end) {
    if (i >= end || s[i] != '"') return i;
    i++;
    while (i < end) {
        if (s[i] == '\\' && i + 1 < end) {
            i += 2;
            continue;
        }
        if (s[i] == '"') return i + 1;
        i++;
    }
    return end;
}

static size_t sc_match_delim_n(const char *s, size_t open_pos, size_t end,
                               char open_c, char close_c) {
    int depth = 0;
    bool in_str = false;
    for (size_t i = open_pos; i < end && s[i]; i++) {
        if (in_str) {
            if (s[i] == '\\' && i + 1 < end) {
                i++;
                continue;
            }
            if (s[i] == '"') in_str = false;
            continue;
        }
        if (s[i] == '"') {
            in_str = true;
            continue;
        }
        if (s[i] == open_c) depth++;
        else if (s[i] == close_c) {
            depth--;
            if (depth == 0) return i;
        }
    }
    return end;
}

static void sc_skip_ws(const char *s, size_t *i) {
    while (s[*i] && isspace((unsigned char)s[*i])) (*i)++;
}

static char *sc_read_word(const char *s, size_t *i) {
    if (!is_sc_ident_start(s[*i])) return NULL;
    size_t start = *i;
    while (is_sc_word_char(s[*i])) (*i)++;
    return sgm_strndup(s + start, *i - start);
}

static char *sc_summarize_block(const char *body, size_t len) {
    char *raw = sgm_strndup(body, len);
    StrBuf out;
    sb_init(&out);
    size_t count = 0;

    char *p = raw;
    while (*p) {
        char *sep = strpbrk(p, ";,\n");
        char saved = sep ? *sep : '\0';
        if (sep) *sep = '\0';
        char *clean = sgm_collapse_ws(p);
        if (clean[0] && clean[0] != '{' && clean[0] != '}') {
            if (count > 0) sb_append(&out, ", ");
            sb_append(&out, clean);
            count++;
        }
        free(clean);
        if (!sep) break;
        *sep = saved;
        p = sep + 1;
    }
    free(raw);
    return out.buf;
}

/* Scan for `int::register(...) NAME;` declarations inside a scope. */
static void scan_sc_registers(const char *s, size_t start, size_t end, SgmCard *card) {
    size_t i = start;
    int depth = 0;
    while (i < end) {
        if (s[i] == '"') {
            i = sc_skip_string(s, i, end);
            continue;
        }
        if (s[i] == '{') { depth++; i++; continue; }
        if (s[i] == '}') { if (depth > 0) depth--; i++; continue; }
        if (depth == 0 && i + 10 <= end && strncmp(s + i, "::register", 10) == 0 &&
            (i + 10 == end || !is_sc_word_char(s[i + 10]))) {
            i += 10;
            sc_skip_ws(s, &i);
            char *spec = sgm_strdup("");
            if (i < end && s[i] == '(') {
                size_t close_p = sc_match_delim_n(s, i, end, '(', ')');
                char *raw = sgm_strndup(s + i + 1, close_p > i ? close_p - i - 1 : 0);
                free(spec);
                spec = sgm_collapse_ws(raw);
                free(raw);
                i = (close_p < end) ? close_p + 1 : end;
            }
            sc_skip_ws(s, &i);
            char *name = sc_read_word(s, &i);
            if (name) card_add_type(card, "register", name, spec, "");
            free(name);
            free(spec);
            continue;
        }
        i++;
    }
}

static void parse_sc_bundle(const char *s, size_t *pos, size_t end, SgmCard *card) {
    size_t i = *pos;
    size_t stmt_end = i;
    while (stmt_end < end && s[stmt_end] != ';') {
        if (s[stmt_end] == '"') {
            stmt_end = sc_skip_string(s, stmt_end, end);
            continue;
        }
        stmt_end++;
    }
    char *stmt = sgm_strndup(s + i, stmt_end - i);
    char *clean = sgm_collapse_ws(stmt);
    free(stmt);

    if (clean[0]) {
        StrBuf disp;
        sb_init(&disp);
        sb_append(&disp, "@bundle");
        sb_append(&disp, clean);
        strlist_push_unique(&card->imports, disp.buf);
        sb_free(&disp);
    }
    free(clean);
    *pos = (stmt_end < end && s[stmt_end] == ';') ? stmt_end + 1 : stmt_end;
}

static void parse_sc_scope(const char *s, size_t start, size_t end,
                           const char *owner, SgmCard *card) {
    scan_sc_registers(s, start, end, card);
    size_t i = start;
    while (i < end) {
        sc_skip_ws(s, &i);
        if (i >= end) break;
        if (s[i] == '"') {
            i = sc_skip_string(s, i, end);
            continue;
        }
        if (s[i] != '@') { i++; continue; }

        i++; /* skip '@' */
        size_t d0 = i;
        while (i < end && is_sc_dir_char(s[i])) i++;
        char *dir = sgm_strndup(s + d0, i - d0);
        sc_skip_ws(s, &i);

        /* @getall.<Lib> or @get.<Lib>(...) */
        if (strncmp(dir, "getall.", 7) == 0 || strncmp(dir, "get.", 4) == 0) {
            const char *rest = (strncmp(dir, "getall.", 7) == 0) ? dir + 7 : dir + 4;
            if (rest[0]) {
                StrBuf disp;
                sb_init(&disp);
                sb_append(&disp, "@");
                sb_append(&disp, dir);
                if (i < end && s[i] == '(') {
                    size_t close_p = sc_match_delim_n(s, i, end, '(', ')');
                    i = (close_p < end) ? close_p + 1 : end;
                }
                strlist_push_unique(&card->imports, disp.buf);
                sb_free(&disp);
            }
            if (i < end && s[i] == ';') i++;
            free(dir);
            continue;
        }

        /* @bundle(file.scnt)::for:board(mod1, mod2); */
        if (strcmp(dir, "bundle") == 0) {
            parse_sc_bundle(s, &i, end, card);
            free(dir);
            continue;
        }

        /* @define:ObjectRoot <Name> [(shared)] [-> irq] { ... } */
        if (strcmp(dir, "define:ObjectRoot") == 0) {
            char *name = sc_read_word(s, &i);
            sc_skip_ws(s, &i);
            char *shared = sgm_strdup("");
            if (i < end && s[i] == '(') {
                size_t close_p = sc_match_delim_n(s, i, end, '(', ')');
                free(shared);
                shared = sc_summarize_block(s + i + 1, close_p > i ? close_p - i - 1 : 0);
                i = (close_p < end) ? close_p + 1 : end;
            }
            if (name) card_add_type(card, "ObjectRoot", name, shared, "");
            free(shared);
            while (i < end && s[i] != '{' && s[i] != ';') i++;
            if (i < end && s[i] == '{') {
                size_t close_b = sc_match_delim_n(s, i, end, '{', '}');
                parse_sc_scope(s, i + 1, close_b, name ? name : "", card);
                i = (close_b < end) ? close_b + 1 : end;
            } else if (i < end && s[i] == ';') {
                i++;
            }
            free(name);
            free(dir);
            continue;
        }

        /* @define:ObjectBranch <Name> { fields } */
        if (strcmp(dir, "define:ObjectBranch") == 0) {
            char *name = sc_read_word(s, &i);
            while (i < end && s[i] != '{' && s[i] != ';') i++;
            char *vals = sgm_strdup("");
            if (i < end && s[i] == '{') {
                size_t close_b = sc_match_delim_n(s, i, end, '{', '}');
                free(vals);
                vals = sc_summarize_block(s + i + 1, close_b > i ? close_b - i - 1 : 0);
                i = (close_b < end) ? close_b + 1 : end;
            } else if (i < end && s[i] == ';') {
                i++;
            }
            if (name) {
                char full_name[256];
                if (owner[0]) snprintf(full_name, sizeof(full_name), "%s:%s", owner, name);
                else snprintf(full_name, sizeof(full_name), "%s", name);
                card_add_type(card, "ObjectBranch", full_name, vals, "");
            }
            free(name);
            free(vals);
            free(dir);
            continue;
        }

        /* @define:ObjectBehaviour <Name> { ... } or @define:ObjectBehavior (Branch) as <Name> { ... } */
        if (strcmp(dir, "define:ObjectBehaviour") == 0 ||
            strcmp(dir, "define:ObjectBehavior") == 0) {
            char b_owner[256];
            snprintf(b_owner, sizeof(b_owner), "%s", owner);
            if (i < end && s[i] == '(') {
                size_t close_p = sc_match_delim_n(s, i, end, '(', ')');
                char *br_raw = sgm_strndup(s + i + 1, close_p > i ? close_p - i - 1 : 0);
                char *br = sgm_collapse_ws(br_raw);
                free(br_raw);
                if (br[0]) {
                    if (owner[0]) snprintf(b_owner, sizeof(b_owner), "%s:%s", owner, br);
                    else snprintf(b_owner, sizeof(b_owner), "%s", br);
                }
                free(br);
                i = (close_p < end) ? close_p + 1 : end;
                sc_skip_ws(s, &i);
                if (i + 2 <= end && strncmp(s + i, "as", 2) == 0 &&
                    (i + 2 == end || !is_sc_word_char(s[i + 2]))) {
                    i += 2;
                    sc_skip_ws(s, &i);
                }
            }
            char *name = sc_read_word(s, &i);
            while (i < end && s[i] != '{' && s[i] != ';') i++;
            if (name) {
                char sig[256];
                snprintf(sig, sizeof(sig), "@define:ObjectBehaviour %s", name);
                card_add_func(card, b_owner, name, sig, "", "", "");
            }
            free(name);
            if (i < end && s[i] == '{') {
                size_t close_b = sc_match_delim_n(s, i, end, '{', '}');
                i = (close_b < end) ? close_b + 1 : end;
            }
            free(dir);
            continue;
        }

        /* @define:UserModule <Name> ( exports ) { ... } */
        if (strcmp(dir, "define:UserModule") == 0) {
            char *name = sc_read_word(s, &i);
            sc_skip_ws(s, &i);
            char *exports = sgm_strdup("");
            if (i < end && s[i] == '(') {
                size_t close_p = sc_match_delim_n(s, i, end, '(', ')');
                free(exports);
                exports = sc_summarize_block(s + i + 1, close_p > i ? close_p - i - 1 : 0);
                i = (close_p < end) ? close_p + 1 : end;
            }
            if (name) card_add_type(card, "UserModule", name, exports, "");
            free(exports);
            while (i < end && s[i] != '{' && s[i] != ';') i++;
            if (i < end && s[i] == '{') {
                size_t close_b = sc_match_delim_n(s, i, end, '{', '}');
                parse_sc_scope(s, i + 1, close_b, name ? name : "", card);
                i = (close_b < end) ? close_b + 1 : end;
            }
            free(name);
            free(dir);
            continue;
        }

        /* @enum / @error / @define:Board */
        if (strcmp(dir, "enum") == 0 || strcmp(dir, "error") == 0 ||
            strcmp(dir, "define:Board") == 0) {
            char *name = sc_read_word(s, &i);
            while (i < end && s[i] != '{' && s[i] != ';') i++;
            char *vals = sgm_strdup("");
            if (i < end && s[i] == '{') {
                size_t close_b = sc_match_delim_n(s, i, end, '{', '}');
                free(vals);
                vals = sc_summarize_block(s + i + 1, close_b > i ? close_b - i - 1 : 0);
                i = (close_b < end) ? close_b + 1 : end;
            } else if (i < end && s[i] == ';') {
                i++;
            }
            const char *kind = (strcmp(dir, "define:Board") == 0) ? "Board" : dir;
            if (name) card_add_type(card, kind, name, vals, "");
            free(name);
            free(vals);
            free(dir);
            continue;
        }

        /* @start / @start:atomic / @begin / @interrupt */
        if (strcmp(dir, "start") == 0 || strcmp(dir, "start:atomic") == 0 ||
            strcmp(dir, "begin") == 0 || strcmp(dir, "interrupt") == 0) {
            char *name = (strcmp(dir, "begin") == 0)
                         ? sgm_strdup("@begin") : sc_read_word(s, &i);
            sc_skip_ws(s, &i);
            char *params = sgm_strdup("");
            if (i < end && s[i] == '(') {
                size_t close_p = sc_match_delim_n(s, i, end, '(', ')');
                char *praw = sgm_strndup(s + i + 1, close_p > i ? close_p - i - 1 : 0);
                free(params);
                params = sgm_collapse_ws(praw);
                free(praw);
                i = (close_p < end) ? close_p + 1 : end;
            }
            size_t ret_start = i;
            while (i < end && s[i] != '{' && s[i] != ';') i++;
            char *ret_raw = sgm_strndup(s + ret_start, i - ret_start);
            char *arrow = strstr(ret_raw, "->");
            char *ret = arrow ? sgm_collapse_ws(arrow + 2) : sgm_strdup("");
            free(ret_raw);

            if (name) {
                size_t sig_sz = strlen(dir) + strlen(name) + strlen(params) + strlen(ret) + 24;
                char *sig = sgm_xmalloc(sig_sz);
                if (strcmp(dir, "begin") == 0) {
                    snprintf(sig, sig_sz, "@begin(%s)%s%s", params, ret[0] ? " -> " : "", ret);
                } else {
                    snprintf(sig, sig_sz, "@%s %s(%s)%s%s", dir, name, params,
                             ret[0] ? " -> " : "", ret);
                }
                card_add_func(card, owner, name, sig, params, ret, "");
                free(sig);
            }
            free(name);
            free(params);
            free(ret);
            if (i < end && s[i] == '{') {
                size_t close_b = sc_match_delim_n(s, i, end, '{', '}');
                i = (close_b < end) ? close_b + 1 : end;
            } else if (i < end && s[i] == ';') {
                i++;
            }
            free(dir);
            continue;
        }

        free(dir);
    }
}

void parse_seacount_source(const char *src, SgmCard *card) {
    char *clean = strip_sc_comments(src);
    parse_sc_scope(clean, 0, strlen(clean), "", card);
    free(clean);
}

void parse_source_for_card(const char *src, SgmCard *card) {
    switch (card->lang) {
    case LANG_C:        parse_c_source(src, card); break;
    case LANG_RUST:     parse_rust_source(src, card); break;
    case LANG_SEACOUNT: parse_seacount_source(src, card); break;
    default:            break;
    }
}
