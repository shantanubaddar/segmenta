#include "segmenta.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static bool should_skip_dir(const char *name, bool is_root) {
    static const char *const ALWAYS_SKIP[] = {
        ".", "..", ".git", ".hg", ".svn", ".idea", ".vscode",
        "node_modules", SGM_DIR_NAME, "__pycache__", ".cache"
    };
    for (size_t i = 0; i < sizeof(ALWAYS_SKIP) / sizeof(ALWAYS_SKIP[0]); i++) {
        if (strcmp(name, ALWAYS_SKIP[i]) == 0) return true;
    }
    if (is_root) {
        static const char *const ROOT_SKIP[] = {
            "target", "build", "out", "dist"
        };
        for (size_t i = 0; i < sizeof(ROOT_SKIP) / sizeof(ROOT_SKIP[0]); i++) {
            if (strcmp(name, ROOT_SKIP[i]) == 0) return true;
        }
    }
    return false;
}

bool find_project_root(char *out_root, size_t out_sz) {
    char cur[SGM_MAX_PATH];
    if (!getcwd(cur, sizeof(cur))) return false;

    for (;;) {
        char probe[SGM_MAX_PATH + 32];
        snprintf(probe, sizeof(probe), "%s/%s", cur, SGM_DIR_NAME);
        if (sgm_is_dir(probe)) {
            snprintf(out_root, out_sz, "%s", cur);
            return true;
        }
        if (strcmp(cur, "/") == 0 || cur[0] == '\0') break;
        char parent[SGM_MAX_PATH];
        sgm_dirname(cur, parent, sizeof(parent));
        if (strcmp(parent, cur) == 0 || !parent[0]) break;
        snprintf(cur, sizeof(cur), "%s", parent);
    }
    return false;
}

static void walk_dir(const char *root, const char *rel_prefix, DirIndex *idx) {
    char full_dir[SGM_MAX_PATH];
    if (rel_prefix[0]) {
        snprintf(full_dir, sizeof(full_dir), "%s/%s", root, rel_prefix);
    } else {
        snprintf(full_dir, sizeof(full_dir), "%s", root);
    }

    DIR *dp = opendir(full_dir);
    if (!dp) return;

    struct dirent *ent;
    while ((ent = readdir(dp)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;

        char rel[SGM_MAX_PATH];
        if (rel_prefix[0]) {
            snprintf(rel, sizeof(rel), "%s/%s", rel_prefix, ent->d_name);
        } else {
            snprintf(rel, sizeof(rel), "%s", ent->d_name);
        }

        char full[SGM_MAX_PATH * 2];
        snprintf(full, sizeof(full), "%s/%s", root, rel);

        struct stat st;
        if (lstat(full, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) continue;

        if (S_ISDIR(st.st_mode)) {
            if (should_skip_dir(ent->d_name, rel_prefix[0] == '\0')) continue;
            walk_dir(root, rel, idx);
        } else if (S_ISREG(st.st_mode)) {
            Lang lang = lang_from_path(rel);
            if (lang != LANG_UNKNOWN) {
                dir_index_add(idx, rel, lang);
            }
        }
    }
    closedir(dp);
}

static int cmp_dir_entry(const void *a, const void *b) {
    const DirEntry *ea = (const DirEntry *)a;
    const DirEntry *eb = (const DirEntry *)b;
    return strcmp(ea->rel_path, eb->rel_path);
}

void scan_project_files(const char *root, DirIndex *idx) {
    walk_dir(root, "", idx);
    if (idx->count > 1) {
        qsort(idx->entries, idx->count, sizeof(DirEntry), cmp_dir_entry);
    }
}

static bool run_git_capture(char *const argv[], char **out_buf, size_t *out_len) {
    int fds[2];
    if (pipe(fds) != 0) return false;

    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return false;
    }

    if (pid == 0) {
        close(fds[0]);
        if (dup2(fds[1], STDOUT_FILENO) < 0) _exit(127);
        close(fds[1]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execvp("git", argv);
        _exit(127);
    }

    close(fds[1]);
    size_t cap = 1024;
    size_t len = 0;
    char *buf = sgm_xmalloc(cap);

    for (;;) {
        if (len + 512 > cap) {
            cap *= 2;
            buf = sgm_xrealloc(buf, cap);
        }
        ssize_t n = read(fds[0], buf + len, cap - len - 1);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        len += (size_t)n;
    }
    buf[len] = '\0';
    close(fds[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            free(buf);
            return false;
        }
    }

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        free(buf);
        return false;
    }

    *out_buf = buf;
    if (out_len) *out_len = len;
    return true;
}

bool git_collect_dirty_files(const char *root, StrList *dirty_out) {
    char *prefix = NULL;
    size_t prefix_len = 0;
    char *const argv_prefix[] = {
        "git", "-C", (char *)root, "rev-parse", "--show-prefix", NULL
    };
    if (!run_git_capture(argv_prefix, &prefix, &prefix_len)) {
        return false;
    }
    while (prefix_len > 0 &&
           (prefix[prefix_len - 1] == '\n' || prefix[prefix_len - 1] == '\r')) {
        prefix[--prefix_len] = '\0';
    }

    char *buf = NULL;
    size_t len = 0;
    char *const argv_status[] = {
        "git", "-C", (char *)root, "-c", "core.quotePath=false",
        "status", "--porcelain", "-uall", "-z", "--", ".", NULL
    };
    if (!run_git_capture(argv_status, &buf, &len)) {
        free(prefix);
        return false;
    }

    size_t pos = 0;
    while (pos < len) {
        const char *rec = buf + pos;
        size_t rlen = strlen(rec);
        pos += rlen + 1;
        if (rlen < 4) continue;

        char x = rec[0], y = rec[1];
        const char *path = rec + 3;
        bool has_orig = (x == 'R' || x == 'C' || y == 'R' || y == 'C');

        if (prefix_len > 0) {
            if (strncmp(path, prefix, prefix_len) == 0) {
                path += prefix_len;
                if (path[0]) strlist_push_unique(dirty_out, path);
            }
        } else if (path[0]) {
            strlist_push_unique(dirty_out, path);
        }

        if (has_orig && pos < len) {
            pos += strlen(buf + pos) + 1;
        }
    }

    free(buf);
    free(prefix);
    return true;
}

void sgm_card_path(const char *root, const char *rel_path, char *out, size_t out_sz) {
    snprintf(out, out_sz, "%s/%s/%s.sgm", root, SGM_DIR_NAME, rel_path);
}

void sgm_index_path(const char *root, char *out, size_t out_sz) {
    snprintf(out, out_sz, "%s/%s/%s", root, SGM_DIR_NAME, SGM_INDEX_NAME);
}

static int cmp_str_item(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

static bool dir_index_has_rel(const DirIndex *idx, const char *rel_path) {
    for (size_t i = 0; i < idx->count; i++) {
        if (strcmp(idx->entries[i].rel_path, rel_path) == 0) return true;
    }
    return false;
}

static void walk_sgm_cards(const char *sgm_root, const char *rel_prefix,
                           const DirIndex *idx, StrList *stale_out) {
    char full_dir[SGM_MAX_PATH * 2];
    if (rel_prefix[0]) snprintf(full_dir, sizeof(full_dir), "%s/%s", sgm_root, rel_prefix);
    else snprintf(full_dir, sizeof(full_dir), "%s", sgm_root);

    DIR *dp = opendir(full_dir);
    if (!dp) return;

    struct dirent *ent;
    while ((ent = readdir(dp)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;

        char rel[SGM_MAX_PATH];
        if (rel_prefix[0]) snprintf(rel, sizeof(rel), "%s/%s", rel_prefix, ent->d_name);
        else snprintf(rel, sizeof(rel), "%s", ent->d_name);

        if (!rel_prefix[0] && strcmp(ent->d_name, SGM_INDEX_NAME) == 0) continue;

        char full[SGM_MAX_PATH * 2];
        snprintf(full, sizeof(full), "%s/%s", sgm_root, rel);

        struct stat st;
        if (lstat(full, &st) != 0 || S_ISLNK(st.st_mode)) continue;

        if (S_ISDIR(st.st_mode)) {
            walk_sgm_cards(sgm_root, rel, idx, stale_out);
        } else if (S_ISREG(st.st_mode) && sgm_str_ends_with(rel, ".sgm")) {
            size_t src_len = strlen(rel) - 4;
            if (src_len > 0) {
                char *src_rel = sgm_strndup(rel, src_len);
                if (!dir_index_has_rel(idx, src_rel)) {
                    strlist_push_unique(stale_out, src_rel);
                }
                free(src_rel);
            }
        }
    }
    closedir(dp);
}

void collect_stale_sgm_cards(const char *root, const DirIndex *idx, StrList *stale_rel_out) {
    char sgm_root[SGM_MAX_PATH + 32];
    snprintf(sgm_root, sizeof(sgm_root), "%s/%s", root, SGM_DIR_NAME);
    if (!sgm_is_dir(sgm_root)) return;
    walk_sgm_cards(sgm_root, "", idx, stale_rel_out);
    if (stale_rel_out->count > 1) {
        qsort(stale_rel_out->items, stale_rel_out->count, sizeof(char *), cmp_str_item);
    }
}

bool prune_stale_sgm_cards(const char *root, const DirIndex *idx, size_t *removed_out) {
    StrList stale;
    strlist_init(&stale);
    collect_stale_sgm_cards(root, idx, &stale);

    char sgm_root[SGM_MAX_PATH + 32];
    snprintf(sgm_root, sizeof(sgm_root), "%s/%s", root, SGM_DIR_NAME);

    size_t removed = 0;
    bool ok = true;
    for (size_t i = 0; i < stale.count; i++) {
        char card_p[SGM_MAX_PATH];
        sgm_card_path(root, stale.items[i], card_p, sizeof(card_p));
        if (unlink(card_p) == 0) {
            removed++;
            char dir_p[SGM_MAX_PATH];
            sgm_dirname(card_p, dir_p, sizeof(dir_p));
            while (dir_p[0] && strcmp(dir_p, sgm_root) != 0 &&
                   strncmp(dir_p, sgm_root, strlen(sgm_root)) == 0) {
                if (rmdir(dir_p) != 0) break;
                char parent[SGM_MAX_PATH];
                sgm_dirname(dir_p, parent, sizeof(parent));
                if (strcmp(parent, dir_p) == 0) break;
                snprintf(dir_p, sizeof(dir_p), "%s", parent);
            }
        } else {
            ok = false;
        }
    }
    if (removed_out) *removed_out = removed;
    strlist_free(&stale);
    return ok;
}

bool resolve_project_file(const char *root, const DirIndex *idx, const char *query,
                          char *out_rel, size_t out_sz, StrList *ambiguous) {
    /* 0. Resolve relative to current working directory (or absolute path) inside root */
    if (root && root[0]) {
        char root_norm[SGM_MAX_PATH];
        sgm_normalize_path(root, root_norm, sizeof(root_norm));

        char abs_cand[SGM_MAX_PATH] = "";
        if (query[0] == '/') {
            sgm_normalize_path(query, abs_cand, sizeof(abs_cand));
        } else {
            char cwd[SGM_MAX_PATH];
            if (getcwd(cwd, sizeof(cwd))) {
                char joined[SGM_MAX_PATH * 2];
                snprintf(joined, sizeof(joined), "%s/%s", cwd, query);
                sgm_normalize_path(joined, abs_cand, sizeof(abs_cand));
            }
        }

        if (abs_cand[0]) {
            size_t rlen = strlen(root_norm);
            const char *rel_cand = NULL;
            if (rlen == 1 && root_norm[0] == '/' && abs_cand[0] == '/') {
                rel_cand = abs_cand + 1;
            } else if (strncmp(abs_cand, root_norm, rlen) == 0 && abs_cand[rlen] == '/') {
                rel_cand = abs_cand + rlen + 1;
            }
            if (rel_cand && rel_cand[0]) {
                for (size_t i = 0; i < idx->count; i++) {
                    if (strcmp(idx->entries[i].rel_path, rel_cand) == 0) {
                        snprintf(out_rel, out_sz, "%s", idx->entries[i].rel_path);
                        return true;
                    }
                }
            }
        }
    }

    char clean[SGM_MAX_PATH];
    sgm_normalize_path(query, clean, sizeof(clean));

    /* 1. Exact relative path match */
    for (size_t i = 0; i < idx->count; i++) {
        if (strcmp(idx->entries[i].rel_path, clean) == 0) {
            snprintf(out_rel, out_sz, "%s", idx->entries[i].rel_path);
            return true;
        }
    }

    /* 2. Basename or path-suffix match */
    StrList matches;
    strlist_init(&matches);
    char slash_suffix[SGM_MAX_PATH + 2];
    snprintf(slash_suffix, sizeof(slash_suffix), "/%s", clean);

    for (size_t i = 0; i < idx->count; i++) {
        const char *rp = idx->entries[i].rel_path;
        if (strcmp(idx->entries[i].name, clean) == 0 ||
            sgm_str_ends_with(rp, slash_suffix)) {
            strlist_push_unique(&matches, rp);
        }
    }

    if (matches.count == 1) {
        snprintf(out_rel, out_sz, "%s", matches.items[0]);
        strlist_free(&matches);
        return true;
    }

    if (ambiguous && matches.count > 1) {
        for (size_t i = 0; i < matches.count; i++) {
            strlist_push(ambiguous, matches.items[i]);
        }
    }
    strlist_free(&matches);
    return false;
}
