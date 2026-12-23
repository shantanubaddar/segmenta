#include "segmenta.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool write_dir_index(const char *root, const DirIndex *idx) {
    StrBuf sb;
    sb_init(&sb);
    sb_append_line(&sb, "# ", idx->project_name);
    sb_append(&sb, "# Segmenta Project Directory\n\n");
    for (size_t i = 0; i < idx->count; i++) {
        const DirEntry *e = &idx->entries[i];
        sb_append(&sb, e->name);
        sb_append(&sb, " | ");
        sb_append(&sb, e->rel_path);
        sb_append(&sb, " | ");
        sb_append(&sb, lang_to_str(e->lang));
        sb_append(&sb, "\n");
    }

    char path[SGM_MAX_PATH];
    sgm_index_path(root, path, sizeof(path));
    bool ok = sgm_write_file(path, sb.buf);
    free(sb.buf);
    return ok;
}

bool read_dir_index(const char *root, DirIndex *idx) {
    char path[SGM_MAX_PATH];
    sgm_index_path(root, path, sizeof(path));
    char *text = sgm_read_file(path, NULL);
    if (!text) return false;

    dir_index_init(idx, "");
    bool got_header = false;
    char *p = text;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        char *line = sgm_trim_inplace(p);

        if (!got_header && line[0] == '#') {
            got_header = true;
            if (strncmp(line, "# ", 2) == 0) {
                free(idx->project_name);
                idx->project_name = sgm_strdup(line + 2);
            }
        } else if (line[0] && line[0] != '#') {
            char *bar1 = strstr(line, " | ");
            char *bar2 = bar1 ? strstr(bar1 + 3, " | ") : NULL;
            if (bar1 && bar2) {
                *bar1 = '\0';
                *bar2 = '\0';
                char *rel = sgm_trim_inplace(bar1 + 3);
                char *lang_s = sgm_trim_inplace(bar2 + 3);
                dir_index_add(idx, rel, lang_from_str(lang_s));
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    free(text);
    return true;
}

static char *serialize_card(const SgmCard *c) {
    StrBuf sb;
    sb_init(&sb);

    sb_append(&sb, "# Segmenta Card\n");
    sb_append_line(&sb, "file: ", c->rel_path);
    sb_append_line(&sb, "lang: ", lang_to_str(c->lang));
    sb_append_line(&sb, "hash: ", c->hash);
    sb_append_line(&sb, "desc: ", c->desc);

    sb_append(&sb, "\n## Imports\n");
    if (c->imports.count == 0) {
        sb_append(&sb, "(none)\n");
    } else {
        for (size_t i = 0; i < c->imports.count; i++) {
            sb_append_line(&sb, "- ", c->imports.items[i]);
        }
    }

    sb_append(&sb, "\n## Used By\n");
    if (c->used_by.count == 0) {
        sb_append(&sb, "(none)\n");
    } else {
        for (size_t i = 0; i < c->used_by.count; i++) {
            sb_append_line(&sb, "- ", c->used_by.items[i]);
        }
    }

    sb_append(&sb, "\n## Types & Structs\n");
    if (c->type_count == 0) {
        sb_append(&sb, "(none)\n");
    } else {
        for (size_t i = 0; i < c->type_count; i++) {
            const TypeItem *t = &c->types[i];
            sb_append(&sb, "- ");
            sb_append(&sb, t->kind);
            sb_append(&sb, " ");
            sb_append(&sb, t->name);
            sb_append(&sb, "\n");
            if (t->values[0]) sb_append_line(&sb, "  values: ", t->values);
            sb_append_line(&sb, "  desc: ", t->desc);
        }
    }

    sb_append(&sb, "\n## Functions\n");
    if (c->func_count == 0) {
        sb_append(&sb, "(none)\n");
    } else {
        for (size_t i = 0; i < c->func_count; i++) {
            const FuncItem *f = &c->funcs[i];
            sb_append(&sb, "- ");
            if (f->owner[0]) {
                sb_append(&sb, f->owner);
                sb_append(&sb, "::");
            }
            sb_append(&sb, f->name);
            sb_append(&sb, "\n");
            sb_append_line(&sb, "  sig: ", f->signature);
            sb_append_line(&sb, "  params: ", f->params[0] ? f->params : "(none)");
            if (f->returns[0]) sb_append_line(&sb, "  returns: ", f->returns);
            sb_append_line(&sb, "  desc: ", f->desc);
        }
    }

    if (c->orphan_count > 0) {
        sb_append(&sb, "\n## Orphaned Notes\n");
        for (size_t i = 0; i < c->orphan_count; i++) {
            sb_append(&sb, "- ");
            sb_append(&sb, c->orphans[i].key);
            sb_append(&sb, ": ");
            sb_append(&sb, c->orphans[i].desc);
            sb_append(&sb, "\n");
        }
    }

    return sb.buf;
}

bool write_sgm_card(const char *root, const SgmCard *card) {
    char *text = serialize_card(card);
    char path[SGM_MAX_PATH];
    sgm_card_path(root, card->rel_path, path, sizeof(path));
    bool ok = sgm_write_file(path, text);
    free(text);
    return ok;
}

bool cards_equal_serialized(const SgmCard *a, const SgmCard *b) {
    char *sa = serialize_card(a);
    char *sb = serialize_card(b);
    bool eq = (strcmp(sa, sb) == 0);
    free(sa);
    free(sb);
    return eq;
}

typedef enum {
    SEC_HEADER = 0,
    SEC_IMPORTS,
    SEC_USED_BY,
    SEC_TYPES,
    SEC_FUNCS,
    SEC_ORPHANS
} Section;

bool read_sgm_card(const char *root, const char *rel_path, SgmCard *out) {
    char path[SGM_MAX_PATH];
    sgm_card_path(root, rel_path, path, sizeof(path));
    char *text = sgm_read_file(path, NULL);
    if (!text) return false;

    card_init(out, rel_path, lang_from_path(rel_path));
    Section sec = SEC_HEADER;
    char *p = text;

    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        size_t raw_len = strlen(p);
        if (raw_len > 0 && p[raw_len - 1] == '\r') p[raw_len - 1] = '\0';

        if (strcmp(p, "## Imports") == 0) { sec = SEC_IMPORTS; }
        else if (strcmp(p, "## Used By") == 0) { sec = SEC_USED_BY; }
        else if (strcmp(p, "## Types & Structs") == 0) { sec = SEC_TYPES; }
        else if (strcmp(p, "## Functions") == 0) { sec = SEC_FUNCS; }
        else if (strcmp(p, "## Orphaned Notes") == 0) { sec = SEC_ORPHANS; }
        else if (sec == SEC_HEADER) {
            if (strncmp(p, "lang: ", 6) == 0) {
                out->lang = lang_from_str(p + 6);
            } else if (strncmp(p, "hash: ", 6) == 0) {
                snprintf(out->hash, sizeof(out->hash), "%.16s", p + 6);
            } else if (strncmp(p, "desc:", 5) == 0) {
                const char *val = p + 5;
                if (*val == ' ') val++;
                free(out->desc);
                out->desc = sgm_strdup(val);
            }
        } else if (sec == SEC_IMPORTS && strncmp(p, "- ", 2) == 0) {
            strlist_push_unique(&out->imports, p + 2);
        } else if (sec == SEC_USED_BY && strncmp(p, "- ", 2) == 0) {
            strlist_push_unique(&out->used_by, p + 2);
        } else if (sec == SEC_TYPES) {
            if (strncmp(p, "- ", 2) == 0) {
                const char *sp = strchr(p + 2, ' ');
                if (sp) {
                    char *kind = sgm_strndup(p + 2, (size_t)(sp - (p + 2)));
                    card_add_type(out, kind, sp + 1, "", "");
                    free(kind);
                }
            } else if (out->type_count > 0) {
                TypeItem *cur = &out->types[out->type_count - 1];
                if (strncmp(p, "  values: ", 10) == 0) {
                    free(cur->values);
                    cur->values = sgm_strdup(p + 10);
                } else if (strncmp(p, "  desc:", 7) == 0) {
                    const char *val = p + 7;
                    if (*val == ' ') val++;
                    free(cur->desc);
                    cur->desc = sgm_strdup(val);
                }
            }
        } else if (sec == SEC_FUNCS) {
            if (strncmp(p, "- ", 2) == 0) {
                const char *col = strstr(p + 2, "::");
                if (col) {
                    char *owner = sgm_strndup(p + 2, (size_t)(col - (p + 2)));
                    card_add_func(out, owner, col + 2, "", "", "", "");
                    free(owner);
                } else {
                    card_add_func(out, "", p + 2, "", "", "", "");
                }
            } else if (out->func_count > 0) {
                FuncItem *cur = &out->funcs[out->func_count - 1];
                if (strncmp(p, "  sig: ", 7) == 0) {
                    free(cur->signature);
                    cur->signature = sgm_strdup(p + 7);
                } else if (strncmp(p, "  params: ", 10) == 0) {
                    free(cur->params);
                    cur->params = sgm_strdup(strcmp(p + 10, "(none)") == 0 ? "" : p + 10);
                } else if (strncmp(p, "  returns: ", 11) == 0) {
                    free(cur->returns);
                    cur->returns = sgm_strdup(p + 11);
                } else if (strncmp(p, "  desc:", 7) == 0) {
                    const char *val = p + 7;
                    if (*val == ' ') val++;
                    free(cur->desc);
                    cur->desc = sgm_strdup(val);
                }
            }
        } else if (sec == SEC_ORPHANS && strncmp(p, "- ", 2) == 0) {
            const char *sep = strstr(p + 2, ": ");
            if (sep) {
                char *key = sgm_strndup(p + 2, (size_t)(sep - (p + 2)));
                card_add_orphan(out, key, sep + 2);
                free(key);
            }
        }

        if (!nl) break;
        p = nl + 1;
    }

    free(text);
    return true;
}

static void func_full_key(const FuncItem *f, char *buf, size_t sz) {
    if (f->owner[0]) snprintf(buf, sz, "%s::%s", f->owner, f->name);
    else snprintf(buf, sz, "%s", f->name);
}

void merge_preserved_notes(SgmCard *fresh, const SgmCard *old_card) {
    if (!old_card) return;
    if (fresh->desc[0] == '\0' && old_card->desc[0] != '\0') {
        free(fresh->desc);
        fresh->desc = sgm_strdup(old_card->desc);
    }

    bool *type_claimed = sgm_xmalloc((fresh->type_count ? fresh->type_count : 1) * sizeof(bool));
    bool *func_claimed = sgm_xmalloc((fresh->func_count ? fresh->func_count : 1) * sizeof(bool));
    bool *old_type_matched = sgm_xmalloc((old_card->type_count ? old_card->type_count : 1) * sizeof(bool));
    bool *old_func_matched = sgm_xmalloc((old_card->func_count ? old_card->func_count : 1) * sizeof(bool));
    memset(type_claimed, 0, (fresh->type_count ? fresh->type_count : 1) * sizeof(bool));
    memset(func_claimed, 0, (fresh->func_count ? fresh->func_count : 1) * sizeof(bool));
    memset(old_type_matched, 0, (old_card->type_count ? old_card->type_count : 1) * sizeof(bool));
    memset(old_func_matched, 0, (old_card->func_count ? old_card->func_count : 1) * sizeof(bool));

    /* 1. Exact-match old type descriptions first */
    for (size_t i = 0; i < old_card->type_count; i++) {
        if (old_card->types[i].desc[0] == '\0') continue;
        for (size_t j = 0; j < fresh->type_count; j++) {
            if (!type_claimed[j] &&
                strcmp(fresh->types[j].name, old_card->types[i].name) == 0) {
                free(fresh->types[j].desc);
                fresh->types[j].desc = sgm_strdup(old_card->types[i].desc);
                type_claimed[j] = true;
                old_type_matched[i] = true;
                break;
            }
        }
    }

    /* 2. Match old function descriptions: first by exact owner::name + signature
     *    (disambiguating multiple trait impls like From<A> vs From<B>), then by
     *    owner::name + params, and finally by owner::name alone (when edited). */
    for (int pass = 0; pass < 3; pass++) {
        for (size_t i = 0; i < old_card->func_count; i++) {
            if (old_func_matched[i] || old_card->funcs[i].desc[0] == '\0') continue;
            char old_key[512];
            func_full_key(&old_card->funcs[i], old_key, sizeof(old_key));
            for (size_t j = 0; j < fresh->func_count; j++) {
                if (func_claimed[j]) continue;
                char new_key[512];
                func_full_key(&fresh->funcs[j], new_key, sizeof(new_key));
                if (strcmp(new_key, old_key) != 0) continue;
                if (pass == 0 &&
                    strcmp(fresh->funcs[j].signature, old_card->funcs[i].signature) != 0) {
                    continue;
                }
                if (pass == 1 &&
                    strcmp(fresh->funcs[j].params, old_card->funcs[i].params) != 0) {
                    continue;
                }
                free(fresh->funcs[j].desc);
                fresh->funcs[j].desc = sgm_strdup(old_card->funcs[i].desc);
                func_claimed[j] = true;
                old_func_matched[i] = true;
                break;
            }
        }
    }

    /* 3. Restore previously orphaned notes only on exact-key unclaimed symbols */
    for (size_t i = 0; i < old_card->orphan_count; i++) {
        const char *k = old_card->orphans[i].key;
        const char *d = old_card->orphans[i].desc;
        bool restored = false;
        for (size_t j = 0; j < fresh->type_count && !restored; j++) {
            if (!type_claimed[j] && strcmp(fresh->types[j].name, k) == 0 &&
                fresh->types[j].desc[0] == '\0') {
                free(fresh->types[j].desc);
                fresh->types[j].desc = sgm_strdup(d);
                type_claimed[j] = true;
                restored = true;
            }
        }
        for (size_t j = 0; j < fresh->func_count && !restored; j++) {
            if (func_claimed[j] || fresh->funcs[j].desc[0] != '\0') continue;
            char fk[512];
            func_full_key(&fresh->funcs[j], fk, sizeof(fk));
            if (strcmp(fk, k) == 0) {
                free(fresh->funcs[j].desc);
                fresh->funcs[j].desc = sgm_strdup(d);
                func_claimed[j] = true;
                restored = true;
            }
        }
        if (!restored) card_add_orphan(fresh, k, d);
    }

    /* 4. Move unmatched old notes into Orphaned Notes */
    for (size_t i = 0; i < old_card->type_count; i++) {
        if (old_card->types[i].desc[0] != '\0' && !old_type_matched[i]) {
            card_add_orphan(fresh, old_card->types[i].name, old_card->types[i].desc);
        }
    }
    for (size_t i = 0; i < old_card->func_count; i++) {
        if (old_card->funcs[i].desc[0] != '\0' && !old_func_matched[i]) {
            char old_key[512];
            func_full_key(&old_card->funcs[i], old_key, sizeof(old_key));
            card_add_orphan(fresh, old_key, old_card->funcs[i].desc);
        }
    }

    free(type_claimed);
    free(func_claimed);
    free(old_type_matched);
    free(old_func_matched);
}
