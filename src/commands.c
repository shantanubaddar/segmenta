#include "segmenta.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool require_project_root(char *root, size_t sz) {
    if (find_project_root(root, sz)) return true;
    fprintf(stderr,
            "segmenta: not initialised in this directory or any parent.\n"
            "Run `segmenta initialise` in your project root first.\n");
    return false;
}

static void print_ambiguous(const char *query, const StrList *amb) {
    fprintf(stderr, "segmenta: '%s' matches multiple files. Please specify a fuller path:\n",
            query);
    for (size_t i = 0; i < amb->count; i++) {
        fprintf(stderr, "  %s\n", amb->items[i]);
    }
}

int cmd_initialise(void) {
    char cwd[SGM_MAX_PATH];
    if (!getcwd(cwd, sizeof(cwd))) {
        perror("segmenta: getcwd");
        return 1;
    }

    char dir_path[SGM_MAX_PATH + 32];
    snprintf(dir_path, sizeof(dir_path), "%s/%s", cwd, SGM_DIR_NAME);
    if (!sgm_mkdir_p(dir_path)) {
        fprintf(stderr, "segmenta: failed to create %s\n", dir_path);
        return 1;
    }

    DirIndex idx;
    dir_index_init(&idx, sgm_basename(cwd));
    scan_project_files(cwd, &idx);

    if (!write_dir_index(cwd, &idx)) {
        fprintf(stderr, "segmenta: failed to write %s/%s\n", SGM_DIR_NAME, SGM_INDEX_NAME);
        dir_index_free(&idx);
        return 1;
    }

    printf("Initialised segmenta for '%s' (%zu code files indexed in %s/%s).\n",
           idx.project_name, idx.count, SGM_DIR_NAME, SGM_INDEX_NAME);
    dir_index_free(&idx);
    return 0;
}

int cmd_list(void) {
    char root[SGM_MAX_PATH];
    if (!require_project_root(root, sizeof(root))) return 1;

    char idx_path[SGM_MAX_PATH];
    sgm_index_path(root, idx_path, sizeof(idx_path));
    char *text = sgm_read_file(idx_path, NULL);
    if (!text) {
        fprintf(stderr, "segmenta: %s/%s not found; run `segmenta initialise`.\n",
                SGM_DIR_NAME, SGM_INDEX_NAME);
        return 1;
    }
    fputs(text, stdout);
    free(text);
    return 0;
}

int cmd_annotate(const char *target, bool force_all) {
    char root[SGM_MAX_PATH];
    bool newly_init = false;
    if (!find_project_root(root, sizeof(root))) {
        /* Allow running annotate directly in a fresh project root */
        if (!getcwd(root, sizeof(root))) {
            perror("segmenta: getcwd");
            return 1;
        }
        newly_init = true;
    }

    DirIndex idx;
    dir_index_init(&idx, sgm_basename(root));
    scan_project_files(root, &idx);

    /* Validate `target` before creating segmenta_contents/ on disk */
    char single_file[SGM_MAX_PATH] = "";
    if (target && target[0] &&
        strcmp(target, idx.project_name) != 0 &&
        strcmp(target, "project") != 0 &&
        strcmp(target, ".") != 0) {
        StrList amb;
        strlist_init(&amb);
        if (!resolve_project_file(root, &idx, target, single_file, sizeof(single_file), &amb)) {
            if (amb.count > 0) print_ambiguous(target, &amb);
            else fprintf(stderr, "segmenta: '%s' is not the project name ('%s') or an indexed file.\n",
                         target, idx.project_name);
            strlist_free(&amb);
            dir_index_free(&idx);
            return 1;
        }
        strlist_free(&amb);
    }

    if (newly_init) {
        char dir_path[SGM_MAX_PATH + 32];
        snprintf(dir_path, sizeof(dir_path), "%s/%s", root, SGM_DIR_NAME);
        if (!sgm_mkdir_p(dir_path) || !write_dir_index(root, &idx)) {
            fprintf(stderr, "segmenta: failed to write %s/%s\n", SGM_DIR_NAME, SGM_INDEX_NAME);
            dir_index_free(&idx);
            return 1;
        }
        printf("Initialised segmenta for '%s' (%zu code files indexed in %s/%s).\n",
               idx.project_name, idx.count, SGM_DIR_NAME, SGM_INDEX_NAME);
    } else if (!write_dir_index(root, &idx)) {
        fprintf(stderr, "segmenta: failed to update %s/%s\n", SGM_DIR_NAME, SGM_INDEX_NAME);
        dir_index_free(&idx);
        return 1;
    }

    StrList git_dirty;
    strlist_init(&git_dirty);
    bool has_git = git_collect_dirty_files(root, &git_dirty);

    SgmCard *cards = sgm_xmalloc((idx.count ? idx.count : 1) * sizeof(SgmCard));
    SgmCard *old_cards = sgm_xmalloc((idx.count ? idx.count : 1) * sizeof(SgmCard));
    bool *had_old = sgm_xmalloc((idx.count ? idx.count : 1) * sizeof(bool));
    bool *should_write = sgm_xmalloc((idx.count ? idx.count : 1) * sizeof(bool));

    for (size_t i = 0; i < idx.count; i++) {
        const DirEntry *e = &idx.entries[i];
        had_old[i] = read_sgm_card(root, e->rel_path, &old_cards[i]);

        bool target_matches = (!single_file[0] || strcmp(single_file, e->rel_path) == 0);
        if (!target_matches) {
            if (had_old[i]) {
                card_clone(&cards[i], &old_cards[i]);
                should_write[i] = true;
            } else {
                /* Parse unannotated sibling in memory (without writing its card)
                 * so single-file annotate still computes accurate `Used By`. */
                card_init(&cards[i], e->rel_path, e->lang);
                char sib_full[SGM_MAX_PATH * 2];
                snprintf(sib_full, sizeof(sib_full), "%s/%s", root, e->rel_path);
                char *sib_src = sgm_read_file(sib_full, NULL);
                if (sib_src) {
                    parse_source_for_card(sib_src, &cards[i]);
                    free(sib_src);
                }
                should_write[i] = false;
            }
            continue;
        }

        should_write[i] = true;
        char full[SGM_MAX_PATH * 2];
        snprintf(full, sizeof(full), "%s/%s", root, e->rel_path);
        size_t len = 0;
        char *src = sgm_read_file(full, &len);
        char cur_hash[17] = "0000000000000000";
        if (src) sgm_hash_hex(src, len, cur_hash);

        bool hash_changed = (!had_old[i] || strcmp(old_cards[i].hash, cur_hash) != 0);
        bool dirty_in_git = has_git && strlist_contains(&git_dirty, e->rel_path);
        bool should_reparse = force_all || hash_changed || dirty_in_git;

        if (!should_reparse && had_old[i]) {
            /* Keep existing card without re-parsing unchanged source */
            card_clone(&cards[i], &old_cards[i]);
        } else {
            card_init(&cards[i], e->rel_path, e->lang);
            snprintf(cards[i].hash, sizeof(cards[i].hash), "%s", cur_hash);
            if (src) parse_source_for_card(src, &cards[i]);
            if (had_old[i]) merge_preserved_notes(&cards[i], &old_cards[i]);
        }
        free(src);
    }

    compute_reverse_deps(cards, idx.count);

    size_t updated = 0, unchanged = 0;
    for (size_t i = 0; i < idx.count; i++) {
        if (!should_write[i]) continue;
        bool changed = !had_old[i] || !cards_equal_serialized(&cards[i], &old_cards[i]);
        if (changed) {
            if (!write_sgm_card(root, &cards[i])) {
                fprintf(stderr, "segmenta: failed to write card for %s\n", cards[i].rel_path);
            } else {
                updated++;
            }
        } else {
            unchanged++;
        }
    }

    size_t stale_removed = 0;
    if (!single_file[0]) {
        prune_stale_sgm_cards(root, &idx, &stale_removed);
    }

    if (stale_removed > 0) {
        printf("Annotated '%s': %zu updated, %zu unchanged, %zu stale removed (%zu total files).\n",
               idx.project_name, updated, unchanged, stale_removed, idx.count);
    } else {
        printf("Annotated '%s': %zu updated, %zu unchanged (%zu total files).\n",
               idx.project_name, updated, unchanged, idx.count);
    }

    for (size_t i = 0; i < idx.count; i++) {
        card_free(&cards[i]);
        if (had_old[i]) card_free(&old_cards[i]);
    }
    free(cards);
    free(old_cards);
    free(had_old);
    free(should_write);
    strlist_free(&git_dirty);
    dir_index_free(&idx);
    return 0;
}

int cmd_describe_read(const char *query) {
    char root[SGM_MAX_PATH];
    if (!require_project_root(root, sizeof(root))) return 1;

    DirIndex idx;
    if (!read_dir_index(root, &idx)) {
        dir_index_init(&idx, sgm_basename(root));
        scan_project_files(root, &idx);
    }

    char rel[SGM_MAX_PATH];
    StrList amb;
    strlist_init(&amb);
    if (!resolve_project_file(root, &idx, query, rel, sizeof(rel), &amb)) {
        if (amb.count > 0) print_ambiguous(query, &amb);
        else fprintf(stderr, "segmenta: file '%s' not found in project.\n", query);
        strlist_free(&amb);
        dir_index_free(&idx);
        return 1;
    }
    strlist_free(&amb);
    dir_index_free(&idx);

    char card_path[SGM_MAX_PATH];
    sgm_card_path(root, rel, card_path, sizeof(card_path));
    char *text = sgm_read_file(card_path, NULL);
    if (!text) {
        fprintf(stderr, "segmenta: no .sgm card for '%s' yet. Run `segmenta annotate` first.\n",
                rel);
        return 1;
    }
    fputs(text, stdout);
    free(text);
    return 0;
}

int cmd_describe_write(const char *query, const char *symbol, const char *desc) {
    char root[SGM_MAX_PATH];
    if (!require_project_root(root, sizeof(root))) return 1;

    DirIndex idx;
    if (!read_dir_index(root, &idx)) {
        dir_index_init(&idx, sgm_basename(root));
        scan_project_files(root, &idx);
    }

    char rel[SGM_MAX_PATH];
    StrList amb;
    strlist_init(&amb);
    if (!resolve_project_file(root, &idx, query, rel, sizeof(rel), &amb)) {
        if (amb.count > 0) print_ambiguous(query, &amb);
        else fprintf(stderr, "segmenta: file '%s' not found in project.\n", query);
        strlist_free(&amb);
        dir_index_free(&idx);
        return 1;
    }
    strlist_free(&amb);
    dir_index_free(&idx);

    SgmCard card;
    if (!read_sgm_card(root, rel, &card)) {
        fprintf(stderr, "segmenta: no .sgm card for '%s' yet. Run `segmenta annotate` first.\n",
                rel);
        return 1;
    }

    char *clean_desc = sgm_collapse_ws(desc);
    if (!symbol || !symbol[0]) {
        free(card.desc);
        card.desc = sgm_strdup(clean_desc);
        printf("Updated file description for %s.\n", rel);
    } else {
        size_t matches = 0;
        for (size_t i = 0; i < card.func_count; i++) {
            char full_key[512];
            if (card.funcs[i].owner[0])
                snprintf(full_key, sizeof(full_key), "%s::%s",
                         card.funcs[i].owner, card.funcs[i].name);
            else
                snprintf(full_key, sizeof(full_key), "%s", card.funcs[i].name);

            if (strcmp(card.funcs[i].name, symbol) == 0 ||
                strcmp(full_key, symbol) == 0) {
                free(card.funcs[i].desc);
                card.funcs[i].desc = sgm_strdup(clean_desc);
                matches++;
            }
        }
        for (size_t i = 0; i < card.type_count; i++) {
            if (strcmp(card.types[i].name, symbol) == 0) {
                free(card.types[i].desc);
                card.types[i].desc = sgm_strdup(clean_desc);
                matches++;
            }
        }
        if (matches == 0) {
            fprintf(stderr, "segmenta: symbol '%s' not found in %s.\n", symbol, rel);
            free(clean_desc);
            card_free(&card);
            return 1;
        }
        printf("Updated description for '%s' in %s (%zu match%s).\n",
               symbol, rel, matches, matches == 1 ? "" : "es");
    }

    bool ok = write_sgm_card(root, &card);
    free(clean_desc);
    card_free(&card);
    return ok ? 0 : 1;
}

int cmd_find(const char *symbol) {
    char root[SGM_MAX_PATH];
    if (!require_project_root(root, sizeof(root))) return 1;

    DirIndex idx;
    if (!read_dir_index(root, &idx)) {
        dir_index_init(&idx, sgm_basename(root));
        scan_project_files(root, &idx);
    }

    size_t hits = 0;
    size_t cards_read = 0;
    for (size_t i = 0; i < idx.count; i++) {
        SgmCard card;
        if (!read_sgm_card(root, idx.entries[i].rel_path, &card)) continue;
        cards_read++;

        for (size_t t = 0; t < card.type_count; t++) {
            if (sgm_str_icontains(card.types[t].name, symbol)) {
                printf("[%s] %s %s\n", card.rel_path,
                       card.types[t].kind, card.types[t].name);
                if (card.types[t].values[0])
                    printf("  values: %s\n", card.types[t].values);
                if (card.types[t].desc[0])
                    printf("  desc: %s\n", card.types[t].desc);
                hits++;
            }
        }

        for (size_t f = 0; f < card.func_count; f++) {
            char full_key[512];
            if (card.funcs[f].owner[0])
                snprintf(full_key, sizeof(full_key), "%s::%s",
                         card.funcs[f].owner, card.funcs[f].name);
            else
                snprintf(full_key, sizeof(full_key), "%s", card.funcs[f].name);

            if (sgm_str_icontains(card.funcs[f].name, symbol) ||
                sgm_str_icontains(full_key, symbol)) {
                printf("[%s] %s\n", card.rel_path, card.funcs[f].signature);
                if (card.funcs[f].owner[0])
                    printf("  owner: %s\n", card.funcs[f].owner);
                if (card.funcs[f].desc[0])
                    printf("  desc: %s\n", card.funcs[f].desc);
                hits++;
            }
        }
        card_free(&card);
    }

    if (idx.count > 0 && cards_read == 0) {
        fprintf(stderr, "segmenta: no .sgm cards generated yet. Run `segmenta annotate` first.\n");
        dir_index_free(&idx);
        return 1;
    }

    if (hits == 0) {
        printf("No symbols matching '%s' found.\n", symbol);
    } else {
        printf("\n%zu match%s found.\n", hits, hits == 1 ? "" : "es");
    }
    dir_index_free(&idx);
    return 0;
}

int cmd_status(void) {
    char root[SGM_MAX_PATH];
    if (!require_project_root(root, sizeof(root))) return 1;

    DirIndex idx;
    dir_index_init(&idx, sgm_basename(root));
    scan_project_files(root, &idx);

    StrList git_dirty;
    strlist_init(&git_dirty);
    bool has_git = git_collect_dirty_files(root, &git_dirty);

    size_t fresh = 0, stale = 0, missing = 0;
    for (size_t i = 0; i < idx.count; i++) {
        const char *rp = idx.entries[i].rel_path;
        SgmCard card;
        if (!read_sgm_card(root, rp, &card)) {
            printf("  [missing] %s\n", rp);
            missing++;
            continue;
        }
        char full[SGM_MAX_PATH * 2];
        snprintf(full, sizeof(full), "%s/%s", root, rp);
        size_t len = 0;
        char *src = sgm_read_file(full, &len);
        char cur_hash[17] = "0000000000000000";
        if (src) sgm_hash_hex(src, len, cur_hash);
        free(src);

        if (strcmp(card.hash, cur_hash) != 0) {
            printf("  [stale]   %s%s\n", rp,
                   (has_git && strlist_contains(&git_dirty, rp)) ? " (git modified)" : "");
            stale++;
        } else {
            fresh++;
        }
        card_free(&card);
    }

    StrList orphaned;
    strlist_init(&orphaned);
    collect_stale_sgm_cards(root, &idx, &orphaned);
    for (size_t i = 0; i < orphaned.count; i++) {
        printf("  [orphaned] %s (source removed)\n", orphaned.items[i]);
    }

    if (orphaned.count > 0) {
        printf("Project '%s': %zu fresh, %zu stale, %zu missing, %zu orphaned (%zu total).\n",
               idx.project_name, fresh, stale, missing, orphaned.count, idx.count);
    } else {
        printf("Project '%s': %zu fresh, %zu stale, %zu missing (%zu total).\n",
               idx.project_name, fresh, stale, missing, idx.count);
    }
    strlist_free(&orphaned);
    strlist_free(&git_dirty);
    dir_index_free(&idx);
    return 0;
}
