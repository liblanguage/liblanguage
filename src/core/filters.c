#include "core/internal.h"

#include <stdlib.h>
#include <string.h>

int ll_filter_is_supported(ll_language *lang, const char *cls) {
    if (lang && lang->ops && lang->ops->filter_is_supported)
        return lang->ops->filter_is_supported(cls);
    return 0;
}

int ll_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    if (lang && lang->ops && lang->ops->load_filters)
        return lang->ops->load_filters(lang, data_dir, err, errsz);
    return 0;
}

void ll_filters_free_language(ll_language *lang) {
    if (lang && lang->ops && lang->ops->free_filters)
        lang->ops->free_filters(lang);
}

int ll_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                         const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    if (!rule || !rule->has_filter || !rule->filter_class || !*rule->filter_class) return 1;
    if (lang && lang->ops && lang->ops->apply_filter)
        return lang->ops->apply_filter(rule, tokens, n_tokens, text, m, rm, lang);
    return 1;
}

int ll_filter_args_parse(const char *args, const ll_token *tokens, int n_tokens,
                         const ll_raw_match *m, ll_filter_args *out) {
    memset(out, 0, sizeof(*out));
    out->copy = strdup(args ? args : "");
    if (!out->copy) return -1;
    char *save = NULL;
    for (char *arg = strtok_r(out->copy, " \t\r\n", &save); arg; arg = strtok_r(NULL, " \t\r\n", &save)) {
        char *colon = strchr(arg, ':');
        if (!colon) {
            free(out->copy);
            out->copy = NULL;
            return -1;
        }
        *colon = '\0';
        const char *val = colon + 1;
        if (val[0] == '\\') {
            char *end = NULL;
            long ref = strtol(val + 1, &end, 10);
            if (end == val + 1 || *end != '\0' || ref < 1 || ref > m->n_positions) {
                free(out->copy);
                out->copy = NULL;
                return -1;
            }
            int rep = 0;
            for (long l = 0; l < ref; l++) rep += m->positions[l];
            int idx = m->first_match + rep - 1;
            if (idx < 0 || idx >= n_tokens) {
                free(out->copy);
                out->copy = NULL;
                return -1;
            }
            val = tokens[idx].text;
        }
        if (out->n < 48) {
            out->keys[out->n] = arg;
            out->vals[out->n] = val;
            out->n++;
        }
    }
    return 0;
}

void ll_filter_args_free(ll_filter_args *a) {
    free(a->copy);
    a->copy = NULL;
    a->n = 0;
}

const char *ll_filter_arg(const ll_filter_args *a, const char *key) {
    for (int i = 0; i < a->n; i++)
        if (strcmp(a->keys[i], key) == 0) return a->vals[i];
    return NULL;
}

const char *ll_filter_arg_def(const ll_filter_args *a, const char *key, const char *def) {
    const char *v = ll_filter_arg(a, key);
    return v ? v : def;
}

int ll_filter_ref_index(const ll_raw_match *m, int n_tokens, int ref) {
    if (ref < 0) return ref;
    if (ref < 1 || ref > m->n_positions) return -1;
    int rep = 0;
    for (int l = 0; l < ref; l++) rep += m->positions[l];
    int slice_idx = rep - 1;
    if (slice_idx < 0) return -1;
    int idx = m->first_match + slice_idx;
    if (idx < 0 || idx >= n_tokens) return -1;
    return idx;
}
