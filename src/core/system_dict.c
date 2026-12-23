#include "core/internal.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
/* System dictionary discovery uses POSIX directory APIs. */
int ll_system_dict_vec_scan(ll_system_dict_vec *v) {
    if (v) memset(v, 0, sizeof(*v));
    return 0;
}
void ll_system_dict_vec_free(ll_system_dict_vec *v) {
    if (v) memset(v, 0, sizeof(*v));
}
const ll_system_dict_entry *ll_system_dict_vec_find(const ll_system_dict_vec *v, const char *code) {
    (void)v; (void)code;
    return NULL;
}
int ll_system_dict_lookup(const char *code, char **aff_path, char **dic_path, char **code_out) {
    (void)code; (void)aff_path; (void)dic_path; (void)code_out;
    return -1;
}
#else

static int is_regular_file(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && (st.st_mode & S_IFMT) == S_IFREG;
}

static char *join_path(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    int slash = dl > 0 && dir[dl - 1] != '/';
    char *p = (char *)malloc(dl + (size_t)slash + nl + 1);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    size_t o = dl;
    if (slash) p[o++] = '/';
    memcpy(p + o, name, nl + 1);
    return p;
}

/* Code comparison ignores case and treats '_' like '-' (es_ES == es-ES). */
static int code_char_eq(char a, char b) {
    if (a == '_') a = '-';
    if (b == '_') b = '-';
    return tolower((unsigned char)a) == tolower((unsigned char)b);
}

static int code_equal(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (!code_char_eq(*a, *b)) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int code_prefix_equal(const char *code, const char *prefix) {
    size_t pl = strlen(prefix);
    if (!code || !prefix || strlen(code) <= pl) return 0;
    for (size_t i = 0; i < pl; i++)
        if (!code_char_eq(code[i], prefix[i])) return 0;
    return code[pl] == '-' || code[pl] == '_';
}

static int region_matches_language(const char *code) {
    const char *dash = strpbrk(code, "-_");
    if (!dash) return 0;
    const char *region = dash + 1;
    const char *more = strpbrk(region, "-_");
    size_t rl = more ? (size_t)(more - region) : strlen(region);
    size_t bl = (size_t)(dash - code);
    if (rl != bl) return 0;
    for (size_t i = 0; i < bl; i++)
        if (tolower((unsigned char)code[i]) != tolower((unsigned char)region[i])) return 0;
    return 1;
}

static int ll_system_dict_vec_add(ll_system_dict_vec *v, const char *code, const char *aff, const char *dic) {
    if (!v || !code || !*code || !aff || !dic) return -1;
    for (size_t i = 0; i < v->n; i++)
        if (code_equal(v->items[i].code, code)) return 0;
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 16;
        ll_system_dict_entry *ni =
            (ll_system_dict_entry *)realloc(v->items, nc * sizeof(*ni));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    ll_system_dict_entry *e = &v->items[v->n];
    memset(e, 0, sizeof(*e));
    e->code = strdup(code);
    e->name = strdup(code);
    e->locale = strdup(code);
    e->aff_path = strdup(aff);
    e->dic_path = strdup(dic);
    if (!e->code || !e->name || !e->locale || !e->aff_path || !e->dic_path) {
        free(e->code); free(e->name); free(e->locale); free(e->aff_path); free(e->dic_path);
        memset(e, 0, sizeof(*e));
        return -1;
    }
    v->n++;
    return 0;
}

static int entry_cmp(const void *a, const void *b) {
    const ll_system_dict_entry *x = (const ll_system_dict_entry *)a;
    const ll_system_dict_entry *y = (const ll_system_dict_entry *)b;
    const char *p = x->code, *q = y->code;
    while (*p && *q) {
        char ca = *p == '_' ? '-' : *p;
        char cb = *q == '_' ? '-' : *q;
        int ia = tolower((unsigned char)ca), ib = tolower((unsigned char)cb);
        if (ia != ib) return ia < ib ? -1 : 1;
        p++; q++;
    }
    return (*p != '\0') - (*q != '\0');
}

static void scan_directory(ll_system_dict_vec *v, const char *dir) {
    if (!dir || !*dir) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        size_t nl = strlen(name);
        if (nl <= 4) continue;
        if (strcasecmp(name + nl - 4, ".aff") != 0) continue;
        char *aff = join_path(dir, name);
        if (!aff) continue;
        size_t stem_len = nl - 4;
        char *dic_name = (char *)malloc(stem_len + 5);
        if (!dic_name) {
            free(aff);
            continue;
        }
        memcpy(dic_name, name, stem_len);
        memcpy(dic_name + stem_len, ".dic", 5);
        char *dic = join_path(dir, dic_name);
        free(dic_name);
        if (!dic || !is_regular_file(dic)) {
            free(aff);
            free(dic);
            continue;
        }
        char *code = (char *)malloc(stem_len + 1);
        if (code) {
            for (size_t i = 0; i < stem_len; i++)
                code[i] = name[i] == '_' ? '-' : name[i];
            code[stem_len] = '\0';
            if (ll_system_dict_vec_add(v, code, aff, dic) != 0) {
                /* keep scanning; an allocation failure will show up as a missing entry */
            }
            free(code);
        }
        free(aff);
        free(dic);
    }
    closedir(d);
}

static void scan_path_list(ll_system_dict_vec *v, const char *list) {
    const char *p = list;
    while (p && *p) {
        const char *colon = strchr(p, ':');
        size_t len = colon ? (size_t)(colon - p) : strlen(p);
        if (len > 0) {
            char *dir = strndup(p, len);
            if (dir) {
                scan_directory(v, dir);
                free(dir);
            }
        }
        if (!colon) break;
        p = colon + 1;
    }
}

int ll_system_dict_vec_scan(ll_system_dict_vec *v) {
    if (!v) return -1;
    memset(v, 0, sizeof(*v));
    const char *env_path = getenv("LIBLANGUAGE_HUNSPELL_PATH");
    const char *env_dir = getenv("LIBLANGUAGE_HUNSPELL_DIR");
    if (env_path && *env_path) {
        scan_path_list(v, env_path);
    } else if (env_dir && *env_dir) {
        scan_directory(v, env_dir);
    } else {
        const char *xdg = getenv("XDG_DATA_HOME");
        const char *home = getenv("HOME");
        char *buf = NULL;
        if (xdg && *xdg) {
            size_t n = strlen(xdg) + strlen("/hunspell") + 1;
            buf = (char *)malloc(n);
            if (buf) {
                snprintf(buf, n, "%s/hunspell", xdg);
                scan_directory(v, buf);
                free(buf);
            }
        } else if (home && *home) {
            size_t n = strlen(home) + strlen("/.local/share/hunspell") + 1;
            buf = (char *)malloc(n);
            if (buf) {
                snprintf(buf, n, "%s/.local/share/hunspell", home);
                scan_directory(v, buf);
                free(buf);
            }
        }
        if (home && *home) {
            size_t n = strlen(home) + strlen("/.config/enchant/hunspell") + 1;
            buf = (char *)malloc(n);
            if (buf) {
                snprintf(buf, n, "%s/.config/enchant/hunspell", home);
                scan_directory(v, buf);
                free(buf);
            }
        }
        static const char *const system_dirs[] = {
            "/usr/local/share/hunspell", "/usr/share/hunspell",
            "/usr/local/share/myspell", "/usr/share/myspell",
            "/usr/share/myspell/dicts",
        };
        for (size_t i = 0; i < sizeof(system_dirs) / sizeof(system_dirs[0]); i++)
            scan_directory(v, system_dirs[i]);
        if (home && *home) {
            size_t n = strlen(home) + strlen("/Library/Spelling") + 1;
            buf = (char *)malloc(n);
            if (buf) {
                snprintf(buf, n, "%s/Library/Spelling", home);
                scan_directory(v, buf);
                free(buf);
            }
        }
        scan_directory(v, "/Library/Spelling");
    }
    if (v->n > 1) qsort(v->items, v->n, sizeof(v->items[0]), entry_cmp);
    return 0;
}

void ll_system_dict_vec_free(ll_system_dict_vec *v) {
    if (!v) return;
    for (size_t i = 0; i < v->n; i++) {
        free(v->items[i].code);
        free(v->items[i].name);
        free(v->items[i].locale);
        free(v->items[i].aff_path);
        free(v->items[i].dic_path);
    }
    free(v->items);
    memset(v, 0, sizeof(*v));
}

const ll_system_dict_entry *ll_system_dict_vec_find(const ll_system_dict_vec *v, const char *code) {
    if (!v || !code || !*code) return NULL;
    for (size_t i = 0; i < v->n; i++)
        if (code_equal(v->items[i].code, code)) return &v->items[i];
    if (strchr(code, '-') || strchr(code, '_')) return NULL;
    const ll_system_dict_entry *only = NULL, *preferred = NULL;
    size_t matches = 0;
    for (size_t i = 0; i < v->n; i++) {
        if (!code_prefix_equal(v->items[i].code, code)) continue;
        matches++;
        only = &v->items[i];
        if (region_matches_language(v->items[i].code)) preferred = only;
    }
    if (preferred) return preferred;
    return matches == 1 ? only : NULL;
}

int ll_system_dict_lookup(const char *code, char **aff_path, char **dic_path, char **code_out) {
    ll_system_dict_vec v;
    if (ll_system_dict_vec_scan(&v) != 0) return -1;
    const ll_system_dict_entry *e = ll_system_dict_vec_find(&v, code);
    int rc = -1;
    if (e) {
        int ok = 1;
        if (aff_path) {
            *aff_path = strdup(e->aff_path);
            if (!*aff_path) ok = 0;
        }
        if (dic_path) {
            *dic_path = strdup(e->dic_path);
            if (!*dic_path) ok = 0;
        }
        if (code_out) {
            *code_out = strdup(e->code);
            if (!*code_out) ok = 0;
        }
        if (ok) rc = 0;
        else {
            if (aff_path) { free(*aff_path); *aff_path = NULL; }
            if (dic_path) { free(*dic_path); *dic_path = NULL; }
            if (code_out) { free(*code_out); *code_out = NULL; }
        }
    }
    ll_system_dict_vec_free(&v);
    return rc;
}

#endif
