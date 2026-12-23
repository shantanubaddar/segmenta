#include "segmenta.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

void *sgm_xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "segmenta: out of memory\n");
        exit(1);
    }
    return p;
}

void *sgm_xrealloc(void *ptr, size_t n) {
    void *p = realloc(ptr, n ? n : 1);
    if (!p) {
        fprintf(stderr, "segmenta: out of memory\n");
        exit(1);
    }
    return p;
}

char *sgm_strdup(const char *s) {
    if (!s) s = "";
    size_t len = strlen(s);
    char *copy = sgm_xmalloc(len + 1);
    memcpy(copy, s, len + 1);
    return copy;
}

char *sgm_strndup(const char *s, size_t n) {
    char *copy = sgm_xmalloc(n + 1);
    if (n > 0) memcpy(copy, s, n);
    copy[n] = '\0';
    return copy;
}

char *sgm_trim_inplace(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    return s;
}

char *sgm_collapse_ws(const char *s) {
    size_t len = strlen(s);
    char *out = sgm_xmalloc(len + 1);
    size_t w = 0;
    bool in_ws = true;
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (isspace(ch)) {
            if (!in_ws) {
                out[w++] = ' ';
                in_ws = true;
            }
        } else {
            out[w++] = (char)ch;
            in_ws = false;
        }
    }
    if (w > 0 && out[w - 1] == ' ') w--;
    out[w] = '\0';
    return out;
}

void sgm_hash_hex(const char *data, size_t len, char out[17]) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint8_t)data[i];
        h *= 1099511628211ULL;
    }
    snprintf(out, 17, "%016llx", (unsigned long long)h);
}

char *sgm_read_file(const char *path, size_t *out_len) {
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long sz = ftell(fp);
    if (sz < 0) {
        fclose(fp);
        return NULL;
    }
    rewind(fp);
    char *buf = sgm_xmalloc((size_t)sz + 1);
    size_t got = (sz > 0) ? fread(buf, 1, (size_t)sz, fp) : 0;
    buf[got] = '\0';
    fclose(fp);
    if (out_len) *out_len = got;
    return buf;
}

bool sgm_write_file(const char *path, const char *data) {
    char dir[SGM_MAX_PATH];
    sgm_dirname(path, dir, sizeof(dir));
    if (dir[0] && !sgm_mkdir_p(dir)) return false;

    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    size_t len = strlen(data);
    bool ok = (len == 0) || (fwrite(data, 1, len, fp) == len);
    if (fclose(fp) != 0) ok = false;
    return ok;
}

bool sgm_mkdir_p(const char *dir) {
    if (!dir || !dir[0]) return true;
    char tmp[SGM_MAX_PATH];
    snprintf(tmp, sizeof(tmp), "%s", dir);
    size_t len = strlen(tmp);
    if (len > 1 && tmp[len - 1] == '/') tmp[len - 1] = '\0';

    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
    return true;
}

bool sgm_file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

bool sgm_is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

const char *sgm_basename(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

void sgm_dirname(const char *path, char *out, size_t out_sz) {
    if (out_sz == 0) return;
    const char *slash = strrchr(path, '/');
    if (!slash) {
        out[0] = '\0';
        return;
    }
    if (slash == path) {
        snprintf(out, out_sz, "/");
        return;
    }
    size_t n = (size_t)(slash - path);
    if (n >= out_sz) n = out_sz - 1;
    memcpy(out, path, n);
    out[n] = '\0';
}

void sgm_normalize_path(const char *in, char *out, size_t out_sz) {
    char buf[SGM_MAX_PATH];
    snprintf(buf, sizeof(buf), "%s", in);
    const char *parts[256];
    size_t nparts = 0;
    bool absolute = (buf[0] == '/');

    char *p = buf;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        char *start = p;
        while (*p && *p != '/') p++;
        if (*p) *p++ = '\0';

        if (strcmp(start, ".") == 0) continue;
        if (strcmp(start, "..") == 0) {
            if (nparts > 0 && strcmp(parts[nparts - 1], "..") != 0) {
                nparts--;
            } else if (!absolute && nparts < 256) {
                parts[nparts++] = "..";
            }
        } else if (nparts < 256) {
            parts[nparts++] = start;
        }
    }

    size_t pos = 0;
    if (absolute && pos + 1 < out_sz) out[pos++] = '/';
    for (size_t i = 0; i < nparts; i++) {
        if (i > 0 && pos + 1 < out_sz) out[pos++] = '/';
        size_t plen = strlen(parts[i]);
        if (pos + plen >= out_sz) plen = out_sz - 1 - pos;
        memcpy(out + pos, parts[i], plen);
        pos += plen;
    }
    out[pos] = '\0';
}

bool sgm_str_ends_with(const char *s, const char *suffix) {
    size_t sl = strlen(s), su = strlen(suffix);
    return sl >= su && strcmp(s + (sl - su), suffix) == 0;
}

bool sgm_str_icontains(const char *haystack, const char *needle) {
    if (!needle[0]) return true;
    size_t nl = strlen(needle);
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nl) return true;
    }
    return false;
}

void sb_init(StrBuf *sb) {
    sb->cap = 256;
    sb->buf = sgm_xmalloc(sb->cap);
    sb->buf[0] = '\0';
    sb->len = 0;
}

void sb_append_n(StrBuf *sb, const char *s, size_t n) {
    if (n == 0) return;
    if (sb->len + n + 1 > sb->cap) {
        while (sb->len + n + 1 > sb->cap) {
            sb->cap *= 2;
        }
        sb->buf = sgm_xrealloc(sb->buf, sb->cap);
    }
    memcpy(sb->buf + sb->len, s, n);
    sb->len += n;
    sb->buf[sb->len] = '\0';
}

void sb_append(StrBuf *sb, const char *s) {
    if (!s) return;
    sb_append_n(sb, s, strlen(s));
}

void sb_append_line(StrBuf *sb, const char *prefix, const char *val) {
    sb_append(sb, prefix);
    sb_append(sb, val);
    sb_append(sb, "\n");
}

void sb_free(StrBuf *sb) {
    free(sb->buf);
    sb->buf = NULL;
    sb->len = 0;
    sb->cap = 0;
}

void strlist_init(StrList *l) {
    l->items = NULL;
    l->count = 0;
    l->cap = 0;
}

void strlist_push(StrList *l, const char *s) {
    if (l->count == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 8;
        l->items = sgm_xrealloc(l->items, l->cap * sizeof(char *));
    }
    l->items[l->count++] = sgm_strdup(s);
}

bool strlist_contains(const StrList *l, const char *s) {
    for (size_t i = 0; i < l->count; i++) {
        if (strcmp(l->items[i], s) == 0) return true;
    }
    return false;
}

void strlist_push_unique(StrList *l, const char *s) {
    if (!s || !s[0]) return;
    if (!strlist_contains(l, s)) strlist_push(l, s);
}

void strlist_free(StrList *l) {
    for (size_t i = 0; i < l->count; i++) free(l->items[i]);
    free(l->items);
    l->items = NULL;
    l->count = 0;
    l->cap = 0;
}

void card_init(SgmCard *c, const char *rel_path, Lang lang) {
    memset(c, 0, sizeof(*c));
    c->rel_path = sgm_strdup(rel_path);
    c->lang = lang;
    c->desc = sgm_strdup("");
    strlist_init(&c->imports);
    strlist_init(&c->used_by);
}

void card_clone(SgmCard *dst, const SgmCard *src) {
    card_init(dst, src->rel_path, src->lang);
    memcpy(dst->hash, src->hash, sizeof(dst->hash));
    free(dst->desc);
    dst->desc = sgm_strdup(src->desc);
    for (size_t i = 0; i < src->imports.count; i++) {
        strlist_push(&dst->imports, src->imports.items[i]);
    }
    for (size_t i = 0; i < src->used_by.count; i++) {
        strlist_push(&dst->used_by, src->used_by.items[i]);
    }
    for (size_t i = 0; i < src->type_count; i++) {
        card_add_type(dst, src->types[i].kind, src->types[i].name,
                      src->types[i].values, src->types[i].desc);
    }
    for (size_t i = 0; i < src->func_count; i++) {
        card_add_func(dst, src->funcs[i].owner, src->funcs[i].name,
                      src->funcs[i].signature, src->funcs[i].params,
                      src->funcs[i].returns, src->funcs[i].desc);
    }
    for (size_t i = 0; i < src->orphan_count; i++) {
        card_add_orphan(dst, src->orphans[i].key, src->orphans[i].desc);
    }
}

void card_free(SgmCard *c) {
    free(c->rel_path);
    free(c->desc);
    strlist_free(&c->imports);
    strlist_free(&c->used_by);
    for (size_t i = 0; i < c->type_count; i++) {
        free(c->types[i].kind);
        free(c->types[i].name);
        free(c->types[i].values);
        free(c->types[i].desc);
    }
    free(c->types);
    for (size_t i = 0; i < c->func_count; i++) {
        free(c->funcs[i].owner);
        free(c->funcs[i].name);
        free(c->funcs[i].signature);
        free(c->funcs[i].params);
        free(c->funcs[i].returns);
        free(c->funcs[i].desc);
    }
    free(c->funcs);
    for (size_t i = 0; i < c->orphan_count; i++) {
        free(c->orphans[i].key);
        free(c->orphans[i].desc);
    }
    free(c->orphans);
    memset(c, 0, sizeof(*c));
}

void card_add_type(SgmCard *c, const char *kind, const char *name,
                   const char *values, const char *desc) {
    if (!name || !name[0]) return;
    if (c->type_count == c->type_cap) {
        c->type_cap = c->type_cap ? c->type_cap * 2 : 8;
        c->types = sgm_xrealloc(c->types, c->type_cap * sizeof(TypeItem));
    }
    TypeItem *t = &c->types[c->type_count++];
    t->kind = sgm_strdup(kind);
    t->name = sgm_strdup(name);
    t->values = sgm_strdup(values ? values : "");
    t->desc = sgm_strdup(desc ? desc : "");
}

void card_add_func(SgmCard *c, const char *owner, const char *name,
                   const char *signature, const char *params,
                   const char *returns, const char *desc) {
    if (!name || !name[0]) return;
    if (c->func_count == c->func_cap) {
        c->func_cap = c->func_cap ? c->func_cap * 2 : 16;
        c->funcs = sgm_xrealloc(c->funcs, c->func_cap * sizeof(FuncItem));
    }
    FuncItem *f = &c->funcs[c->func_count++];
    f->owner = sgm_strdup(owner ? owner : "");
    f->name = sgm_strdup(name);
    f->signature = sgm_strdup(signature ? signature : name);
    f->params = sgm_strdup(params ? params : "");
    f->returns = sgm_strdup(returns ? returns : "");
    f->desc = sgm_strdup(desc ? desc : "");
}

void card_add_orphan(SgmCard *c, const char *key, const char *desc) {
    if (!key || !key[0] || !desc || !desc[0]) return;
    for (size_t i = 0; i < c->orphan_count; i++) {
        if (strcmp(c->orphans[i].key, key) == 0) {
            free(c->orphans[i].desc);
            c->orphans[i].desc = sgm_strdup(desc);
            return;
        }
    }
    if (c->orphan_count == c->orphan_cap) {
        c->orphan_cap = c->orphan_cap ? c->orphan_cap * 2 : 8;
        c->orphans = sgm_xrealloc(c->orphans, c->orphan_cap * sizeof(NotePair));
    }
    c->orphans[c->orphan_count].key = sgm_strdup(key);
    c->orphans[c->orphan_count].desc = sgm_strdup(desc);
    c->orphan_count++;
}

void dir_index_init(DirIndex *idx, const char *project_name) {
    idx->project_name = sgm_strdup(project_name ? project_name : "");
    idx->entries = NULL;
    idx->count = 0;
    idx->cap = 0;
}

void dir_index_add(DirIndex *idx, const char *rel_path, Lang lang) {
    if (idx->count == idx->cap) {
        idx->cap = idx->cap ? idx->cap * 2 : 32;
        idx->entries = sgm_xrealloc(idx->entries, idx->cap * sizeof(DirEntry));
    }
    DirEntry *e = &idx->entries[idx->count++];
    e->name = sgm_strdup(sgm_basename(rel_path));
    e->rel_path = sgm_strdup(rel_path);
    e->lang = lang;
}

void dir_index_free(DirIndex *idx) {
    free(idx->project_name);
    for (size_t i = 0; i < idx->count; i++) {
        free(idx->entries[i].name);
        free(idx->entries[i].rel_path);
    }
    free(idx->entries);
    memset(idx, 0, sizeof(*idx));
}

const char *lang_to_str(Lang lang) {
    switch (lang) {
    case LANG_C: return "c";
    case LANG_RUST: return "rust";
    case LANG_SEACOUNT: return "seacount";
    default: return "unknown";
    }
}

Lang lang_from_path(const char *path) {
    if (sgm_str_ends_with(path, ".c") || sgm_str_ends_with(path, ".h"))
        return LANG_C;
    if (sgm_str_ends_with(path, ".rs"))
        return LANG_RUST;
    if (sgm_str_ends_with(path, ".scnt") || sgm_str_ends_with(path, ".rvrh"))
        return LANG_SEACOUNT;
    return LANG_UNKNOWN;
}

Lang lang_from_str(const char *s) {
    if (strcmp(s, "c") == 0) return LANG_C;
    if (strcmp(s, "rust") == 0) return LANG_RUST;
    if (strcmp(s, "seacount") == 0) return LANG_SEACOUNT;
    return LANG_UNKNOWN;
}
