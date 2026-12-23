#include "segmenta.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_rs_ident_start(char c) {
    return isalpha((unsigned char)c) || c == '_';
}

static bool is_rs_ident_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

/* Strip Rust comments, regular strings, byte strings, char literals, and raw strings.
 * Preserves #[path = "..."] attribute string literals by replacing them with a marker. */
static char *strip_rust_noise(const char *src) {
    size_t n = strlen(src);
    char *out = sgm_xmalloc(n + 1);
    size_t i = 0;

    while (i < n) {
        /* Line comment */
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '/') {
            while (i < n && src[i] != '\n') out[i++] = ' ';
            continue;
        }
        /* Nested block comment */
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '*') {
            int depth = 1;
            out[i++] = ' ';
            out[i++] = ' ';
            while (i < n && depth > 0) {
                if (src[i] == '/' && i + 1 < n && src[i + 1] == '*') {
                    depth++;
                    out[i++] = ' ';
                    out[i++] = ' ';
                } else if (src[i] == '*' && i + 1 < n && src[i + 1] == '/') {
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
        /* Raw string r#"..."# or br#"..."# */
        if ((src[i] == 'r' || (src[i] == 'b' && i + 1 < n && src[i + 1] == 'r')) &&
            (i == 0 || !is_rs_ident_char(src[i - 1]))) {
            size_t j = (src[i] == 'b') ? i + 2 : i + 1;
            size_t hashes = 0;
            while (j < n && src[j] == '#') { hashes++; j++; }
            if (j < n && src[j] == '"') {
                while (i <= j) out[i++] = ' ';
                while (i < n) {
                    if (src[i] == '"') {
                        size_t k = i + 1;
                        size_t h = 0;
                        while (k < n && h < hashes && src[k] == '#') { k++; h++; }
                        if (h == hashes) {
                            while (i < k) out[i++] = ' ';
                            break;
                        }
                    }
                    out[i] = (src[i] == '\n') ? '\n' : ' ';
                    i++;
                }
                continue;
            }
        }
        /* Preserve exact #[path = "..."] attribute string */
        if (src[i] == '#' && i + 1 < n && src[i + 1] == '[') {
            size_t k = i + 2;
            while (k < n && (src[k] == ' ' || src[k] == '\t')) k++;
            if (k + 4 < n && strncmp(src + k, "path", 4) == 0 && !is_rs_ident_char(src[k + 4])) {
                k += 4;
                while (k < n && (src[k] == ' ' || src[k] == '\t')) k++;
                if (k < n && src[k] == '=') {
                    size_t j = k + 1;
                    bool in_q = false;
                    while (j < n && (in_q || (src[j] != ']' && src[j] != '\n'))) {
                        if (in_q && src[j] == '\\' && j + 1 < n) {
                            j += 2;
                            continue;
                        }
                        if (src[j] == '"') in_q = !in_q;
                        j++;
                    }
                    if (j < n && src[j] == ']') {
                        while (i <= j) { out[i] = src[i]; i++; }
                        continue;
                    }
                }
            }
        }
        /* Normal string literal */
        if (src[i] == '"') {
            out[i++] = ' ';
            while (i < n) {
                if (src[i] == '\\' && i + 1 < n) {
                    out[i++] = ' ';
                    out[i] = (src[i] == '\n') ? '\n' : ' ';
                    i++;
                    continue;
                }
                char c = src[i];
                out[i++] = (c == '\n') ? '\n' : ' ';
                if (c == '"') break;
            }
            continue;
        }
        /* Char literal (not lifetime 'a) */
        if (src[i] == '\'') {
            if (i + 2 < n && src[i + 1] == '\\') {
                size_t k = i + 3;
                while (k < n && k < i + 12 && src[k] != '\'' && src[k] != '\n') k++;
                if (k < n && src[k] == '\'') {
                    while (i <= k) out[i++] = ' ';
                    continue;
                }
            } else if (i + 2 < n && src[i + 2] == '\'' && src[i + 1] != '\n') {
                out[i++] = ' ';
                out[i++] = ' ';
                out[i++] = ' ';
                continue;
            }
        }
        out[i] = src[i];
        i++;
    }
    out[n] = '\0';
    return out;
}

static size_t rs_match_delim_n(const char *s, size_t open_pos, size_t end,
                               char open_c, char close_c) {
    int depth = 0;
    for (size_t i = open_pos; i < end && s[i]; i++) {
        if (open_c == '<' && close_c == '>') {
            if (s[i] == '>' && i > open_pos && (s[i - 1] == '-' || s[i - 1] == '=')) {
                continue;
            }
            if (depth > 0 && (s[i] == '{' || s[i] == '(' || s[i] == '[')) {
                char c_close = (s[i] == '{') ? '}' : (s[i] == '(') ? ')' : ']';
                size_t inner = rs_match_delim_n(s, i, end, s[i], c_close);
                if (inner >= end) return end;
                i = inner;
                continue;
            }
        }
        if (s[i] == open_c) depth++;
        else if (s[i] == close_c) {
            depth--;
            if (depth == 0) return i;
        }
    }
    return end;
}

static size_t rs_match_delim(const char *s, size_t open_pos, char open_c, char close_c) {
    return rs_match_delim_n(s, open_pos, strlen(s), open_c, close_c);
}

static void skip_ws(const char *s, size_t *i) {
    while (s[*i] && isspace((unsigned char)s[*i])) (*i)++;
}

static bool match_kw(const char *s, size_t i, const char *kw) {
    size_t l = strlen(kw);
    return strncmp(s + i, kw, l) == 0 && !is_rs_ident_char(s[i + l]);
}

/* Scan a Rust item header (struct/enum/trait/impl/fn return+where) until a
 * top-level '{' or ';', skipping balanced <...>, [...], and (...) so '[T; N]'
 * array semicolons or const-generic blocks do not terminate the header early. */
static size_t rs_scan_header_end(const char *s, size_t i, size_t end, bool stop_at_tuple_paren) {
    bool in_where = false;
    while (i < end && s[i] != '{' && s[i] != ';') {
        if (s[i] == '<') {
            size_t gc = rs_match_delim_n(s, i, end, '<', '>');
            i = (gc < end) ? gc + 1 : end;
            continue;
        }
        if (s[i] == '[') {
            size_t bc = rs_match_delim_n(s, i, end, '[', ']');
            i = (bc < end) ? bc + 1 : end;
            continue;
        }
        if (match_kw(s, i, "where") && (i == 0 || !is_rs_ident_char(s[i - 1]))) {
            in_where = true;
            i += 5;
            continue;
        }
        if (s[i] == '(') {
            if (stop_at_tuple_paren && !in_where) break;
            size_t pc = rs_match_delim_n(s, i, end, '(', ')');
            i = (pc < end) ? pc + 1 : end;
            continue;
        }
        i++;
    }
    return i;
}

/* Find a top-level word-bounded Rust keyword (outside <...>, (...), [...], {...}). */
static char *find_rs_kw(char *s, const char *kw) {
    size_t kl = strlen(kw);
    int depth = 0;
    for (size_t i = 0; s[i]; i++) {
        char c = s[i];
        if (c == '<' || c == '(' || c == '[' || c == '{') {
            depth++;
            continue;
        }
        if (c == '>' && i > 0 && (s[i - 1] == '-' || s[i - 1] == '=')) {
            continue;
        }
        if (c == '>' || c == ')' || c == ']' || c == '}') {
            if (depth > 0) depth--;
            continue;
        }
        if (depth == 0 && strncmp(s + i, kw, kl) == 0 &&
            (i == 0 || !is_rs_ident_char(s[i - 1])) &&
            !is_rs_ident_char(s[i + kl])) {
            return s + i;
        }
    }
    return NULL;
}

static char *read_ident(const char *s, size_t *i) {
    if (!is_rs_ident_start(s[*i])) return NULL;
    size_t start = *i;
    while (is_rs_ident_char(s[*i])) (*i)++;
    return sgm_strndup(s + start, *i - start);
}

static char *summarize_rs_items(const char *body, size_t len, bool is_trait) {
    char *raw = sgm_strndup(body, len);
    StrBuf out;
    sb_init(&out);
    size_t count = 0;

    if (is_trait) {
        size_t i = 0;
        while (i < len) {
            if (match_kw(raw, i, "fn") && (i == 0 || !is_rs_ident_char(raw[i - 1]))) {
                i += 2;
                skip_ws(raw, &i);
                char *name = read_ident(raw, &i);
                if (name) {
                    if (count > 0) sb_append(&out, ", ");
                    sb_append(&out, name);
                    count++;
                    free(name);
                }
            } else {
                i++;
            }
        }
        free(raw);
        return out.buf;
    }

    int nested = 0;
    size_t seg = 0;
    for (size_t i = 0; i <= len; i++) {
        char c = (i < len) ? raw[i] : ',';
        if (c == '(' || c == '{' || c == '[' || c == '<') nested++;
        else if (c == '>' && i > 0 && (raw[i - 1] == '-' || raw[i - 1] == '=')) {
            /* arrow -> or =>, not closing generic */
        }
        else if (c == ')' || c == '}' || c == ']' || c == '>') { if (nested > 0) nested--; }
        else if (c == ',' && nested == 0) {
            char *piece = sgm_strndup(raw + seg, i - seg);
            /* Strip leading #[...] attributes on fields/variants */
            char *p = piece;
            while (*p) {
                while (*p && isspace((unsigned char)*p)) p++;
                if (p[0] == '#' && p[1] == '[') {
                    size_t close = rs_match_delim(p, 1, '[', ']');
                    p = p[close] ? p + close + 1 : p + close;
                } else {
                    break;
                }
            }
            char *clean = sgm_collapse_ws(p);
            free(piece);
            if (clean[0]) {
                if (count > 0) sb_append(&out, ", ");
                sb_append(&out, clean);
                count++;
            }
            free(clean);
            seg = i + 1;
        }
    }
    free(raw);
    return out.buf;
}

static char *extract_impl_owner(char *hdr) {
    char *where_p = find_rs_kw(hdr, "where");
    if (where_p) *where_p = '\0';
    char *for_p = find_rs_kw(hdr, "for");
    char *target = for_p ? for_p + 3 : hdr;

    /* Skip leading generics <...> on `impl<'a> Emitter<'a>` */
    while (*target && isspace((unsigned char)*target)) target++;
    if (*target == '<') {
        size_t gc = rs_match_delim(target, 0, '<', '>');
        target = target[gc] ? target + gc + 1 : target + gc;
    }

    /* Skip leading reference/pointer/lifetime qualifiers */
    for (;;) {
        while (*target && isspace((unsigned char)*target)) target++;
        if (*target == '&' || *target == '*') {
            target++;
            continue;
        }
        if (*target == '\'' && is_rs_ident_start(target[1])) {
            target++;
            while (is_rs_ident_char(*target)) target++;
            continue;
        }
        if (match_kw(target, 0, "mut")) { target += 3; continue; }
        if (match_kw(target, 0, "const")) { target += 5; continue; }
        if (match_kw(target, 0, "dyn")) { target += 3; continue; }
        break;
    }

    /* Read path segments `a::b::MyType` and keep the final identifier */
    const char *last_seg = NULL;
    size_t last_len = 0;
    const char *p = target;
    if (p[0] == ':' && p[1] == ':') p += 2;
    while (is_rs_ident_start(*p)) {
        const char *seg_start = p;
        while (is_rs_ident_char(*p)) p++;
        last_seg = seg_start;
        last_len = (size_t)(p - seg_start);
        if (p[0] == ':' && p[1] == ':') p += 2;
        else break;
    }
    return (last_seg && last_len > 0) ? sgm_strndup(last_seg, last_len) : sgm_strdup("");
}

static void parse_rs_scope(const char *s, size_t start, size_t end,
                           const char *impl_owner, SgmCard *card) {
    size_t i = start;
    char pending_path[SGM_MAX_PATH] = "";

    while (i < end) {
        skip_ws(s, &i);
        if (i >= end) break;
        if (s[i] == ';') { i++; continue; }

        /* Attributes #[...] */
        if (s[i] == '#' && i + 1 < end && (s[i + 1] == '[' || (s[i + 1] == '!' && i + 2 < end && s[i + 2] == '['))) {
            size_t open = (s[i + 1] == '!') ? i + 2 : i + 1;
            size_t close = rs_match_delim_n(s, open, end, '[', ']');
            char *attr = sgm_strndup(s + open + 1, close > open ? close - open - 1 : 0);
            char *ap = attr;
            while (*ap && isspace((unsigned char)*ap)) ap++;
            if (strncmp(ap, "path", 4) == 0 && !is_rs_ident_char(ap[4])) {
                char *eq = ap + 4;
                while (*eq && isspace((unsigned char)*eq)) eq++;
                if (*eq == '=') {
                    char *q1 = strchr(eq + 1, '"');
                    char *q2 = q1 ? strchr(q1 + 1, '"') : NULL;
                    if (q1 && q2 && q2 > q1 + 1) {
                        size_t pl = (size_t)(q2 - (q1 + 1));
                        if (pl >= sizeof(pending_path)) pl = sizeof(pending_path) - 1;
                        memcpy(pending_path, q1 + 1, pl);
                        pending_path[pl] = '\0';
                    }
                }
            }
            free(attr);
            i = (close < end) ? close + 1 : end;
            continue;
        }

        /* Optional visibility + qualifiers */
        size_t item_start = i;
        char *vis = sgm_strdup("");
        if (match_kw(s, i, "pub")) {
            size_t v0 = i;
            i += 3;
            size_t vis_end = i;
            size_t after_pub = i;
            skip_ws(s, &after_pub);
            if (after_pub < end && s[after_pub] == '(') {
                size_t close = rs_match_delim_n(s, after_pub, end, '(', ')');
                i = (close < end) ? close + 1 : end;
                vis_end = i;
            }
            char *vraw = sgm_strndup(s + v0, vis_end - v0);
            free(vis);
            vis = sgm_collapse_ws(vraw);
            free(vraw);
            skip_ws(s, &i);
        }
        bool saw_extern = false;
        while (i < end && (match_kw(s, i, "async") || match_kw(s, i, "unsafe") ||
               match_kw(s, i, "safe") || match_kw(s, i, "const") ||
               match_kw(s, i, "extern"))) {
            if (match_kw(s, i, "extern")) saw_extern = true;
            while (i < end && is_rs_ident_char(s[i])) i++;
            skip_ws(s, &i);
        }

        /* extern "C" { ... } FFI block */
        if (saw_extern && i < end && s[i] == '{') {
            size_t close = rs_match_delim_n(s, i, end, '{', '}');
            parse_rs_scope(s, i + 1, close, impl_owner, card);
            i = (close < end) ? close + 1 : end;
            pending_path[0] = '\0';
            free(vis);
            continue;
        }

        /* use ...; */
        if (i < end && match_kw(s, i, "use")) {
            i += 3;
            skip_ws(s, &i);
            size_t u0 = i;
            while (i < end && s[i] != ';') i++;
            char *raw = sgm_strndup(s + u0, i - u0);
            char *clean = sgm_collapse_ws(raw);
            free(raw);
            if (clean[0]) {
                strlist_push_unique(&card->imports, clean);
            }
            free(clean);
            if (i < end && s[i] == ';') i++;
            pending_path[0] = '\0';
            free(vis);
            continue;
        }

        /* mod foo; or mod foo { ... } */
        if (i < end && match_kw(s, i, "mod")) {
            i += 3;
            skip_ws(s, &i);
            char *mname = read_ident(s, &i);
            skip_ws(s, &i);
            if (mname && i < end && s[i] == ';') {
                StrBuf disp;
                sb_init(&disp);
                sb_append(&disp, "mod ");
                sb_append(&disp, mname);
                if (pending_path[0]) {
                    sb_append(&disp, " (");
                    sb_append(&disp, pending_path);
                    sb_append(&disp, ")");
                }
                strlist_push_unique(&card->imports, disp.buf);
                sb_free(&disp);
                i++;
            } else if (i < end && s[i] == '{') {
                size_t close = rs_match_delim_n(s, i, end, '{', '}');
                if (mname && strcmp(mname, "tests") != 0) {
                    parse_rs_scope(s, i + 1, close, impl_owner, card);
                }
                i = (close < end) ? close + 1 : end;
            }
            free(mname);
            pending_path[0] = '\0';
            free(vis);
            continue;
        }

        pending_path[0] = '\0';

        /* struct / enum / trait */
        if (i < end && (match_kw(s, i, "struct") || match_kw(s, i, "enum") || match_kw(s, i, "trait"))) {
            const char *kind = match_kw(s, i, "struct") ? "struct"
                             : match_kw(s, i, "enum") ? "enum" : "trait";
            bool is_struct = (strcmp(kind, "struct") == 0);
            i += strlen(kind);
            skip_ws(s, &i);
            char *name = read_ident(s, &i);

            i = rs_scan_header_end(s, i, end, is_struct);

            char *values = sgm_strdup("");
            if (i < end && (s[i] == '{' || (is_struct && s[i] == '('))) {
                char open_c = s[i], close_c = (open_c == '{') ? '}' : ')';
                size_t close = rs_match_delim_n(s, i, end, open_c, close_c);
                free(values);
                values = summarize_rs_items(s + i + 1, close > i ? close - i - 1 : 0,
                                            strcmp(kind, "trait") == 0);
                i = (close < end) ? close + 1 : end;
                if (open_c == '(') {
                    while (i < end && s[i] != ';') i++;
                    if (i < end && s[i] == ';') i++;
                }
            } else if (i < end && s[i] == ';') {
                i++;
            }
            if (name) card_add_type(card, kind, name, values, "");
            free(name);
            free(values);
            free(vis);
            continue;
        }

        /* impl [Trait for] Type { ... } */
        if (i < end && match_kw(s, i, "impl")) {
            i += 4;
            size_t h0 = i;
            i = rs_scan_header_end(s, i, end, false);
            if (i < end && s[i] == '{') {
                size_t close = rs_match_delim_n(s, i, end, '{', '}');
                char *hdr = sgm_strndup(s + h0, i - h0);
                char *owner = extract_impl_owner(hdr);
                parse_rs_scope(s, i + 1, close, owner, card);
                free(owner);
                free(hdr);
                i = (close < end) ? close + 1 : end;
                free(vis);
                continue;
            }
            if (i < end) i++;
            free(vis);
            continue;
        }

        /* fn name<...>(params) [-> ret] { ... } */
        if (i < end && match_kw(s, i, "fn")) {
            i += 2;
            skip_ws(s, &i);
            char *name = read_ident(s, &i);
            skip_ws(s, &i);
            if (i < end && s[i] == '<') {
                size_t gc = rs_match_delim_n(s, i, end, '<', '>');
                i = (gc < end) ? gc + 1 : end;
                skip_ws(s, &i);
            }
            if (name && i < end && s[i] == '(') {
                size_t close_p = rs_match_delim_n(s, i, end, '(', ')');
                char *params_raw = sgm_strndup(s + i + 1, close_p > i ? close_p - i - 1 : 0);
                char *params = sgm_collapse_ws(params_raw);
                free(params_raw);

                i = (close_p < end) ? close_p + 1 : end;
                size_t ret_start = i;
                i = rs_scan_header_end(s, i, end, false);
                char *ret_raw = sgm_strndup(s + ret_start, i - ret_start);
                char *where_p = find_rs_kw(ret_raw, "where");
                if (where_p) *where_p = '\0';
                char *arrow = strstr(ret_raw, "->");
                char *ret = arrow ? sgm_collapse_ws(arrow + 2) : sgm_strdup("()");
                free(ret_raw);

                size_t sig_sz = strlen(vis) + strlen(name) + strlen(params) + strlen(ret) + 24;
                char *sig = sgm_xmalloc(sig_sz);
                if (vis[0]) {
                    snprintf(sig, sig_sz, "%s fn %s(%s) -> %s", vis, name, params, ret);
                } else {
                    snprintf(sig, sig_sz, "fn %s(%s) -> %s", name, params, ret);
                }
                card_add_func(card, impl_owner, name, sig, params, ret, "");
                free(sig);
                free(params);
                free(ret);
                free(name);
                free(vis);

                if (i < end && s[i] == '{') {
                    size_t close_b = rs_match_delim_n(s, i, end, '{', '}');
                    i = (close_b < end) ? close_b + 1 : end;
                } else if (i < end && s[i] == ';') {
                    i++;
                }
                continue;
            }
            free(name);
        }

        free(vis);

        /* Skip other top-level statements (const, static, type, macros, etc.) */
        if (i == item_start && i < end && s[i] != ';' && s[i] != '{' &&
            s[i] != '(' && s[i] != '[') {
            i++;
        }
        while (i < end && s[i] != ';' && s[i] != '{') {
            if (s[i] == '(') {
                size_t close = rs_match_delim_n(s, i, end, '(', ')');
                i = (close < end) ? close + 1 : end;
            } else if (s[i] == '[') {
                size_t close = rs_match_delim_n(s, i, end, '[', ']');
                i = (close < end) ? close + 1 : end;
            } else {
                i++;
            }
        }
        if (i < end && s[i] == '{') {
            size_t close = rs_match_delim_n(s, i, end, '{', '}');
            i = (close < end) ? close + 1 : end;
        } else if (i < end && s[i] == ';') {
            i++;
        }
    }
}

void parse_rust_source(const char *src, SgmCard *card) {
    char *clean = strip_rust_noise(src);
    parse_rs_scope(clean, 0, strlen(clean), "", card);
    free(clean);
}
