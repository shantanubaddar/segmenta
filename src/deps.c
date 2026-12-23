#include "segmenta.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int find_card_exact(const SgmCard *cards, size_t count, const char *rel) {
    char norm[SGM_MAX_PATH];
    sgm_normalize_path(rel, norm, sizeof(norm));
    for (size_t i = 0; i < count; i++) {
        if (strcmp(cards[i].rel_path, norm) == 0) return (int)i;
    }
    return -1;
}

static int find_card_by_suffix(const SgmCard *cards, size_t count, const char *suffix) {
    char slash[SGM_MAX_PATH];
    snprintf(slash, sizeof(slash), "/%s", suffix);
    int found = -1;
    for (size_t i = 0; i < count; i++) {
        const char *rp = cards[i].rel_path;
        if (strcmp(rp, suffix) == 0 || sgm_str_ends_with(rp, slash)) {
            if (found >= 0) return -1; /* ambiguous */
            found = (int)i;
        }
    }
    return found;
}

static void add_dep_link(SgmCard *cards, size_t count, size_t from_idx, int target_idx) {
    if (target_idx < 0 || (size_t)target_idx >= count) return;
    if ((size_t)target_idx == from_idx) return;
    strlist_push_unique(&cards[target_idx].used_by, cards[from_idx].rel_path);
}

static void resolve_relative_or_suffix(SgmCard *cards, size_t count, size_t from_idx,
                                       const char *base_dir, const char *target) {
    char joined[SGM_MAX_PATH];
    if (base_dir[0]) snprintf(joined, sizeof(joined), "%s/%s", base_dir, target);
    else snprintf(joined, sizeof(joined), "%s", target);

    int idx = find_card_exact(cards, count, joined);
    if (idx < 0) idx = find_card_exact(cards, count, target);
    if (idx < 0) idx = find_card_by_suffix(cards, count, target);
    add_dep_link(cards, count, from_idx, idx);
}

static bool resolve_rust_mod_in_dir(SgmCard *cards, size_t count, size_t from_idx,
                                    const char *base_dir, const char *mod_name) {
    char cand1[SGM_MAX_PATH], cand2[SGM_MAX_PATH];
    if (base_dir[0]) {
        snprintf(cand1, sizeof(cand1), "%s/%s.rs", base_dir, mod_name);
        snprintf(cand2, sizeof(cand2), "%s/%s/mod.rs", base_dir, mod_name);
    } else {
        snprintf(cand1, sizeof(cand1), "%s.rs", mod_name);
        snprintf(cand2, sizeof(cand2), "%s/mod.rs", mod_name);
    }
    int idx = find_card_exact(cards, count, cand1);
    if (idx < 0) idx = find_card_exact(cards, count, cand2);
    if (idx >= 0) {
        add_dep_link(cards, count, from_idx, idx);
        return true;
    }
    return false;
}

static void resolve_rust_dir_self_card(SgmCard *cards, size_t count, size_t from_idx,
                                       const char *mod_dir) {
    int idx = -1;
    if (mod_dir[0]) {
        char cand[SGM_MAX_PATH];
        snprintf(cand, sizeof(cand), "%s.rs", mod_dir);
        idx = find_card_exact(cards, count, cand);
        if (idx < 0) {
            snprintf(cand, sizeof(cand), "%s/mod.rs", mod_dir);
            idx = find_card_exact(cards, count, cand);
        }
        if (idx < 0) {
            snprintf(cand, sizeof(cand), "%s/lib.rs", mod_dir);
            idx = find_card_exact(cards, count, cand);
        }
        if (idx < 0) {
            snprintf(cand, sizeof(cand), "%s/main.rs", mod_dir);
            idx = find_card_exact(cards, count, cand);
        }
    } else {
        idx = find_card_exact(cards, count, "lib.rs");
        if (idx < 0) idx = find_card_exact(cards, count, "main.rs");
    }
    add_dep_link(cards, count, from_idx, idx);
}

static void resolve_c_import(SgmCard *cards, size_t count, size_t from_idx,
                             const char *base_dir, const char *imp) {
    if (imp[0] != '"') return;
    size_t len = strlen(imp);
    if (len < 3 || imp[len - 1] != '"') return;
    char *hdr = sgm_strndup(imp + 1, len - 2);
    resolve_relative_or_suffix(cards, count, from_idx, base_dir, hdr);
    free(hdr);
}

static void rust_crate_root_dir(const SgmCard *cards, size_t count,
                                const char *rel_path, char *out, size_t out_sz) {
    /* Walk upward looking for an explicit lib.rs or main.rs crate root */
    char cur[SGM_MAX_PATH];
    sgm_dirname(rel_path, cur, sizeof(cur));
    for (;;) {
        char lib_cand[SGM_MAX_PATH + 16], main_cand[SGM_MAX_PATH + 16];
        if (cur[0]) {
            snprintf(lib_cand, sizeof(lib_cand), "%s/lib.rs", cur);
            snprintf(main_cand, sizeof(main_cand), "%s/main.rs", cur);
        } else {
            snprintf(lib_cand, sizeof(lib_cand), "lib.rs");
            snprintf(main_cand, sizeof(main_cand), "main.rs");
        }
        if (find_card_exact(cards, count, lib_cand) >= 0 ||
            find_card_exact(cards, count, main_cand) >= 0) {
            snprintf(out, out_sz, "%s", cur);
            return;
        }
        if (!cur[0]) break;
        char parent[SGM_MAX_PATH];
        sgm_dirname(cur, parent, sizeof(parent));
        if (strcmp(parent, cur) == 0) break;
        snprintf(cur, sizeof(cur), "%s", parent);
    }

    if (strncmp(rel_path, "src/", 4) == 0) {
        snprintf(out, out_sz, "src");
        return;
    }
    const char *p = strstr(rel_path, "/src/");
    if (p) {
        size_t n = (size_t)(p - rel_path) + 4; /* include "/src" */
        if (n >= out_sz) n = out_sz - 1;
        memcpy(out, rel_path, n);
        out[n] = '\0';
        return;
    }
    out[0] = '\0';
}

/* Directory where child submodules of `rel_path` live (`self::<child>`). */
static void rust_own_mod_dir(const char *rel_path, const char *base_dir,
                             char *out, size_t out_sz) {
    const char *bname = sgm_basename(rel_path);
    if (strcmp(bname, "lib.rs") == 0 || strcmp(bname, "main.rs") == 0 ||
        strcmp(bname, "mod.rs") == 0 || !sgm_str_ends_with(rel_path, ".rs")) {
        snprintf(out, out_sz, "%s", base_dir);
        return;
    }
    size_t n = strlen(rel_path) - 3;
    if (out_sz == 0) return;
    if (n >= out_sz) n = out_sz - 1;
    memcpy(out, rel_path, n);
    out[n] = '\0';
}

static void resolve_rust_use_tail(SgmCard *cards, size_t count, size_t from_idx,
                                  const char *mod_dir, const char *p) {
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == '{') {
        p++;
        int depth = 1;
        while (*p && depth > 0) {
            while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
            if (*p == '}') break;
            if (depth == 1 && (isalpha((unsigned char)*p) || *p == '_')) {
                size_t i = 0;
                while (p[i] && (isalnum((unsigned char)p[i]) || p[i] == '_')) i++;
                char *mod = sgm_strndup(p, i);
                if (strcmp(mod, "self") == 0) {
                    resolve_rust_dir_self_card(cards, count, from_idx, mod_dir);
                } else if (!resolve_rust_mod_in_dir(cards, count, from_idx, mod_dir, mod)) {
                    resolve_rust_dir_self_card(cards, count, from_idx, mod_dir);
                }
                free(mod);
                p += i;
            } else if (depth == 1 && *p == '*') {
                resolve_rust_dir_self_card(cards, count, from_idx, mod_dir);
                p++;
            }
            while (*p && !(depth == 1 && (*p == ',' || *p == '}'))) {
                if (*p == '{') depth++;
                else if (*p == '}') {
                    depth--;
                    if (depth == 0) break;
                }
                p++;
            }
        }
        return;
    }

    if (*p == '*') {
        resolve_rust_dir_self_card(cards, count, from_idx, mod_dir);
        return;
    }

    size_t i = 0;
    while (p[i] && (isalnum((unsigned char)p[i]) || p[i] == '_')) i++;
    if (i > 0) {
        char *mod = sgm_strndup(p, i);
        if (strcmp(mod, "self") == 0 ||
            !resolve_rust_mod_in_dir(cards, count, from_idx, mod_dir, mod)) {
            resolve_rust_dir_self_card(cards, count, from_idx, mod_dir);
        }
        free(mod);
    }
}

static void resolve_rust_import(SgmCard *cards, size_t count, size_t from_idx,
                                const char *base_dir, const char *imp) {
    char own_dir[SGM_MAX_PATH];
    rust_own_mod_dir(cards[from_idx].rel_path, base_dir, own_dir, sizeof(own_dir));

    /* mod name; or mod name (relative/path.rs) */
    if (strncmp(imp, "mod ", 4) == 0) {
        const char *lp = strchr(imp + 4, '(');
        const char *rp = lp ? strrchr(lp + 1, ')') : NULL;
        if (lp && rp && rp > lp + 1) {
            char *path = sgm_strndup(lp + 1, (size_t)(rp - (lp + 1)));
            resolve_relative_or_suffix(cards, count, from_idx, base_dir, path);
            free(path);
        } else {
            const char *mod_name = imp + 4;
            if (!resolve_rust_mod_in_dir(cards, count, from_idx, own_dir, mod_name) &&
                strcmp(own_dir, base_dir) != 0) {
                resolve_rust_mod_in_dir(cards, count, from_idx, base_dir, mod_name);
            }
        }
        return;
    }

    /* crate::module::... or crate::{mod1, mod2::Item} */
    if (strncmp(imp, "crate::", 7) == 0) {
        char crate_root[SGM_MAX_PATH];
        rust_crate_root_dir(cards, count, cards[from_idx].rel_path,
                            crate_root, sizeof(crate_root));
        resolve_rust_use_tail(cards, count, from_idx, crate_root, imp + 7);
        return;
    }

    /* self::child::... or self::{a, b} */
    if (strncmp(imp, "self::", 6) == 0) {
        resolve_rust_use_tail(cards, count, from_idx, own_dir, imp + 6);
        return;
    }

    /* super::... (including super::super::... and super::{a, b}) */
    if (strncmp(imp, "super::", 7) == 0) {
        char target_dir[SGM_MAX_PATH];
        snprintf(target_dir, sizeof(target_dir), "%s", own_dir);
        const char *p = imp;
        while (strncmp(p, "super::", 7) == 0) {
            if (!target_dir[0]) return;
            char parent[SGM_MAX_PATH];
            sgm_dirname(target_dir, parent, sizeof(parent));
            snprintf(target_dir, sizeof(target_dir), "%s", parent);
            p += 7;
        }
        resolve_rust_use_tail(cards, count, from_idx, target_dir, p);
    }
}

static int find_card_icase_suffix(const SgmCard *cards, size_t count, const char *suffix) {
    size_t sl = strlen(suffix);
    int found = -1;
    for (size_t i = 0; i < count; i++) {
        const char *rp = cards[i].rel_path;
        size_t rl = strlen(rp);
        if (rl < sl) continue;
        if (rl > sl && rp[rl - sl - 1] != '/') continue;
        bool match = true;
        for (size_t k = 0; k < sl; k++) {
            if (tolower((unsigned char)rp[rl - sl + k]) !=
                tolower((unsigned char)suffix[k])) {
                match = false;
                break;
            }
        }
        if (match) {
            if (found >= 0) return -1;
            found = (int)i;
        }
    }
    return found;
}

static void resolve_seacount_import(SgmCard *cards, size_t count, size_t from_idx,
                                    const char *base_dir, const char *imp) {
    /* @bundle(traffic.scnt)::for:stm32f072(gpio, exti, timer) */
    if (strncmp(imp, "@bundle", 7) == 0) {
        const char *lp = strchr(imp + 7, '(');
        const char *rp = lp ? strchr(lp + 1, ')') : NULL;
        if (lp && rp && rp > lp + 1) {
            char *raw = sgm_strndup(lp + 1, (size_t)(rp - (lp + 1)));
            char *target = sgm_collapse_ws(raw);
            free(raw);
            /* Strip optional quotes */
            if (target[0] == '"' && target[strlen(target) - 1] == '"' && strlen(target) >= 2) {
                target[strlen(target) - 1] = '\0';
                resolve_relative_or_suffix(cards, count, from_idx, base_dir, target + 1);
            } else {
                resolve_relative_or_suffix(cards, count, from_idx, base_dir, target);
            }
            free(target);
        }
        /* Resolve `::for:<board>(mod1, mod2)` HAL modules */
        const char *for_p = strstr(imp, "::for:");
        if (for_p) {
            for_p += 6;
            size_t bi = 0;
            while (for_p[bi] && (isalnum((unsigned char)for_p[bi]) || for_p[bi] == '_')) bi++;
            if (bi > 0) {
                char *board = sgm_strndup(for_p, bi);
                const char *mp = strchr(for_p + bi, '(');
                const char *me = mp ? strchr(mp + 1, ')') : NULL;
                if (mp && me && me > mp + 1) {
                    char *mods = sgm_strndup(mp + 1, (size_t)(me - (mp + 1)));
                    char *tok = mods;
                    while (*tok) {
                        char *comma = strchr(tok, ',');
                        if (comma) *comma = '\0';
                        char *m = sgm_trim_inplace(tok);
                        if (m[0]) {
                            char suf[SGM_MAX_PATH];
                            snprintf(suf, sizeof(suf), "%s/%s.scnt", board, m);
                            int idx = find_card_icase_suffix(cards, count, suf);
                            add_dep_link(cards, count, from_idx, idx);
                        }
                        if (!comma) break;
                        tok = comma + 1;
                    }
                    free(mods);
                }
                free(board);
            }
        }
        return;
    }

    /* @getall.<Lib> or @get.<Lib> */
    const char *p = imp;
    if (strncmp(p, "@getall.", 8) == 0) p += 8;
    else if (strncmp(p, "@get.", 5) == 0) p += 5;

    char *mod = NULL;
    size_t i = 0;
    while (p[i] && (isalnum((unsigned char)p[i]) || p[i] == '_' ||
                    p[i] == '/' || p[i] == '.')) {
        i++;
    }
    if (i > 0) mod = sgm_strndup(p, i);
    if (!mod) return;

    char with_ext[SGM_MAX_PATH];
    if (sgm_str_ends_with(mod, ".scnt") || sgm_str_ends_with(mod, ".rvrh")) {
        snprintf(with_ext, sizeof(with_ext), "%s", mod);
    } else {
        snprintf(with_ext, sizeof(with_ext), "%s.scnt", mod);
    }
    resolve_relative_or_suffix(cards, count, from_idx, base_dir, with_ext);

    char stdlib_cand[SGM_MAX_PATH + 16];
    snprintf(stdlib_cand, sizeof(stdlib_cand), "stdlib/%s", with_ext);
    int idx = find_card_exact(cards, count, stdlib_cand);
    add_dep_link(cards, count, from_idx, idx);

    free(mod);
}

static int cmp_str_ptr(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

void compute_reverse_deps(SgmCard *cards, size_t count) {
    for (size_t i = 0; i < count; i++) {
        strlist_free(&cards[i].used_by);
    }

    for (size_t i = 0; i < count; i++) {
        char base_dir[SGM_MAX_PATH];
        sgm_dirname(cards[i].rel_path, base_dir, sizeof(base_dir));

        for (size_t j = 0; j < cards[i].imports.count; j++) {
            const char *imp = cards[i].imports.items[j];
            switch (cards[i].lang) {
            case LANG_C:
                resolve_c_import(cards, count, i, base_dir, imp);
                break;
            case LANG_RUST:
                resolve_rust_import(cards, count, i, base_dir, imp);
                break;
            case LANG_SEACOUNT:
                resolve_seacount_import(cards, count, i, base_dir, imp);
                break;
            default:
                break;
            }
        }
    }

    for (size_t i = 0; i < count; i++) {
        if (cards[i].used_by.count > 1) {
            qsort(cards[i].used_by.items, cards[i].used_by.count,
                  sizeof(char *), cmp_str_ptr);
        }
    }
}
