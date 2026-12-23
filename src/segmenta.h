#ifndef SEGMENTA_H
#define SEGMENTA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SGM_DIR_NAME "segmenta_contents"
#define SGM_INDEX_NAME "directory.sgm"
#define SGM_MAX_PATH 4096

typedef enum {
    LANG_UNKNOWN = 0,
    LANG_C,
    LANG_RUST,
    LANG_SEACOUNT
} Lang;

typedef struct {
    char **items;
    size_t count;
    size_t cap;
} StrList;

typedef struct {
    char *kind;
    char *name;
    char *values;
    char *desc;
} TypeItem;

typedef struct {
    char *owner;
    char *name;
    char *signature;
    char *params;
    char *returns;
    char *desc;
} FuncItem;

typedef struct {
    char *key;
    char *desc;
} NotePair;

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} StrBuf;

typedef struct {
    char *rel_path;
    Lang lang;
    char hash[17];
    char *desc;
    StrList imports;
    StrList used_by;
    TypeItem *types;
    size_t type_count;
    size_t type_cap;
    FuncItem *funcs;
    size_t func_count;
    size_t func_cap;
    NotePair *orphans;
    size_t orphan_count;
    size_t orphan_cap;
} SgmCard;

typedef struct {
    char *name;
    char *rel_path;
    Lang lang;
} DirEntry;

typedef struct {
    char *project_name;
    DirEntry *entries;
    size_t count;
    size_t cap;
} DirIndex;

/* util.c */
char *sgm_strdup(const char *s);
char *sgm_strndup(const char *s, size_t n);
void *sgm_xmalloc(size_t n);
void *sgm_xrealloc(void *ptr, size_t n);
char *sgm_trim_inplace(char *s);
char *sgm_collapse_ws(const char *s);
void sgm_hash_hex(const char *data, size_t len, char out[17]);
char *sgm_read_file(const char *path, size_t *out_len);
bool sgm_write_file(const char *path, const char *data);
bool sgm_mkdir_p(const char *dir);
bool sgm_file_exists(const char *path);
bool sgm_is_dir(const char *path);
const char *sgm_basename(const char *path);
void sgm_dirname(const char *path, char *out, size_t out_sz);
void sgm_normalize_path(const char *in, char *out, size_t out_sz);
bool sgm_str_ends_with(const char *s, const char *suffix);
bool sgm_str_icontains(const char *haystack, const char *needle);

void sb_init(StrBuf *sb);
void sb_append(StrBuf *sb, const char *s);
void sb_append_n(StrBuf *sb, const char *s, size_t n);
void sb_append_line(StrBuf *sb, const char *prefix, const char *val);
void sb_free(StrBuf *sb);

void strlist_init(StrList *l);
void strlist_push(StrList *l, const char *s);
bool strlist_contains(const StrList *l, const char *s);
void strlist_push_unique(StrList *l, const char *s);
void strlist_free(StrList *l);

void card_init(SgmCard *c, const char *rel_path, Lang lang);
void card_clone(SgmCard *dst, const SgmCard *src);
void card_free(SgmCard *c);
void card_add_type(SgmCard *c, const char *kind, const char *name,
                   const char *values, const char *desc);
void card_add_func(SgmCard *c, const char *owner, const char *name,
                   const char *signature, const char *params,
                   const char *returns, const char *desc);
void card_add_orphan(SgmCard *c, const char *key, const char *desc);

void dir_index_init(DirIndex *idx, const char *project_name);
void dir_index_add(DirIndex *idx, const char *rel_path, Lang lang);
void dir_index_free(DirIndex *idx);

const char *lang_to_str(Lang lang);
Lang lang_from_path(const char *path);
Lang lang_from_str(const char *s);

/* project.c */
bool find_project_root(char *out_root, size_t out_sz);
void scan_project_files(const char *root, DirIndex *idx);
bool git_collect_dirty_files(const char *root, StrList *dirty_out);
void sgm_card_path(const char *root, const char *rel_path, char *out, size_t out_sz);
void sgm_index_path(const char *root, char *out, size_t out_sz);
bool resolve_project_file(const char *root, const DirIndex *idx, const char *query,
                          char *out_rel, size_t out_sz, StrList *ambiguous);
void collect_stale_sgm_cards(const char *root, const DirIndex *idx, StrList *stale_rel_out);
bool prune_stale_sgm_cards(const char *root, const DirIndex *idx, size_t *removed_out);

/* sgm_io.c */
bool write_dir_index(const char *root, const DirIndex *idx);
bool read_dir_index(const char *root, DirIndex *idx);
bool write_sgm_card(const char *root, const SgmCard *card);
bool read_sgm_card(const char *root, const char *rel_path, SgmCard *out);
void merge_preserved_notes(SgmCard *fresh, const SgmCard *old_card);
bool cards_equal_serialized(const SgmCard *a, const SgmCard *b);

/* parsers */
void parse_c_source(const char *src, SgmCard *card);
void parse_rust_source(const char *src, SgmCard *card);
void parse_seacount_source(const char *src, SgmCard *card);
void parse_source_for_card(const char *src, SgmCard *card);

/* deps.c */
void compute_reverse_deps(SgmCard *cards, size_t count);

/* commands.c */
int cmd_initialise(void);
int cmd_list(void);
int cmd_annotate(const char *target, bool force_all);
int cmd_describe_read(const char *query);
int cmd_describe_write(const char *query, const char *symbol, const char *desc);
int cmd_find(const char *symbol);
int cmd_status(void);

#endif /* SEGMENTA_H */
