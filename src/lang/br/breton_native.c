#include "core/internal.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Port of LanguageTool's TopoReplaceRule (BR_TOPO): French place names that
 * should be written in Breton, from topo.txt. */

typedef struct {
    ll_strmap names;  /* French name -> "|"-separated Breton names */
    size_t max_words; /* longest French name, in tokens */
} br_topo;

static void br_topo_free(void *p) {
    br_topo *d = (br_topo *)p;
    if (!d) return;
    ll_strmap_free(&d->names, free);
    free(d);
}

static int br_topo_add(ll_language *lang, br_topo *d, const char *name, const char *value) {
    ll_raw_token_vec toks = {0};
    if (ll_breton_tokenize(lang, name, &toks) != 0) return -1;
    if (toks.n > d->max_words) d->max_words = toks.n;
    ll_raw_token_vec_free(&toks);
    char *copy = strdup(value);
    if (!copy) return -1;
    if (ll_strmap_put(&d->names, name, copy, free) != 0) {
        free(copy);
        return -1;
    }
    return 0;
}

static int br_topo_load(ll_language *lang, br_topo *d, const char *path, char *err,
                        size_t errsz) {
    char *content = NULL;
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) return -1;
    int rc = 0;
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line && rc == 0;
         line = strtok_r(NULL, "\n", &save)) {
        while (*line && (unsigned char)*line <= ' ') line++;
        size_t len = strlen(line);
        while (len > 0 && (unsigned char)line[len - 1] <= ' ') line[--len] = '\0';
        if (!*line || *line == '#') continue;
        char *value = strchr(line, '=');
        if (!value || !value[1] || strchr(value + 1, '=')) {
            ll_set_error(err, errsz, "format error in %s, line: %s", path, line);
            rc = -1;
            break;
        }
        *value++ = '\0';
        char *save_name = NULL;
        for (char *name = strtok_r(line, "|", &save_name); name && rc == 0;
             name = strtok_r(NULL, "|", &save_name))
            rc = br_topo_add(lang, d, name, value);
    }
    free(content);
    return rc;
}

static int br_topo_push(ll_rule *rule, const ll_token *first, const ll_token *last,
                        const char *name, const char *value, ll_rule_match_vec *out) {
    ll_strvec sugg = {0};
    char *copy = strdup(value);
    if (!copy) return -1;
    char *save = NULL;
    for (char *s = strtok_r(copy, "|", &save); s; s = strtok_r(NULL, "|", &save))
        ll_strvec_push(&sugg, s);
    free(copy);
    static const char text[] = " zo un anv lec’h gallek. Ha fellout a rae deoc’h skrivañ ";
    size_t size = strlen(name) + sizeof(text) + 2;
    for (size_t i = 0; i < sugg.n; i++)
        size += strlen(sugg.items[i]) + strlen("<suggestion></suggestion>") + 4;
    char *msg = (char *)malloc(size);
    int rc = -1;
    if (msg) {
        size_t n = (size_t)snprintf(msg, size, "%s%s", name, text);
        for (size_t i = 0; i < sugg.n; i++) {
            const char *sep = i == 0 ? "" : i == sugg.n - 1 ? " pe " : ", ";
            n += (size_t)snprintf(msg + n, size - n, "%s<suggestion>%s</suggestion>", sep,
                                  sugg.items[i]);
        }
        snprintf(msg + n, size - n, "?");
        rc = ll_native_push_match(out, rule, first->start, last->end, msg, "anvioù lec’h",
                                  (const char *const *)sugg.items, sugg.n);
    }
    free(msg);
    ll_strvec_free(&sugg);
    return rc;
}

static int br_topo_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens,
                         const char *text, ll_rule_match_vec *out) {
    (void)text;
    const br_topo *d = (const br_topo *)ll_native_rule_data(lang, rule);
    if (!d) return 0;
    for (size_t end = 1; end < n_tokens; end++) {
        size_t first = end >= d->max_words ? end - d->max_words + 1 : 1;
        size_t size = 1;
        for (size_t i = first; i <= end; i++) size += strlen(tokens[i].text) + 1;
        char *name = (char *)malloc(size);
        if (!name) return -1;
        int rc = 0;
        for (size_t start = first; start <= end; start++) { /* longest name first */
            if (tokens[start].immunized) continue;
            size_t n = 0;
            for (size_t i = start; i <= end; i++) {
                if (i > start && tokens[i].whitespace_before) name[n++] = ' ';
                size_t tl = strlen(tokens[i].text);
                memcpy(name + n, tokens[i].text, tl);
                n += tl;
            }
            name[n] = '\0';
            const char *value = (const char *)ll_strmap_get(&d->names, name);
            if (value) {
                rc = br_topo_push(rule, &tokens[start], &tokens[end], name, value, out);
                break;
            }
        }
        free(name);
        if (rc != 0) return rc;
    }
    return 0;
}

int ll_breton_native_rules_init(ll_language *lang, const char *lang_code, const char *data_dir,
                                char *err, size_t errsz) {
    if (!lang || !lang_code || !data_dir || strcmp(lang_code, "br") != 0) return 0;
    br_topo *d = (br_topo *)calloc(1, sizeof(*d));
    size_t size = strlen(data_dir) + sizeof("/topo.txt");
    char *path = (char *)malloc(size);
    if (!d || !path) {
        free(d);
        free(path);
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    ll_strmap_init(&d->names);
    snprintf(path, size, "%s/topo.txt", data_dir);
    int rc = br_topo_load(lang, d, path, err, errsz);
    free(path);
    if (rc != 0) {
        br_topo_free(d);
        return -1;
    }
    return ll_native_add_rule(lang, "BR_TOPO", "anvioù-lec’h e brezhoneg", "MISC",
                              "Reolennoù diazez", "uncategorized", NULL, 0, 0, br_topo_match, NULL,
                              d, br_topo_free, err, errsz);
}
