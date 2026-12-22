#include "core/internal.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* AbstractWordCoherencyRule + WordCoherencyDataLoader (coherency.txt):
 * EN_WORD_COHERENCY, PT_WORD_COHERENCY, DE_WORD_COHERENCY and CA_WORD_COHERENCY. */

typedef struct {
    ll_strmap map; /* word -> ll_strvec* of its variants, in both directions */
    const char *msg_fmt;
    const char *short_msg;
    const char *inflect; /* first letters of the tags to synthesize, or NULL */
} coherency_data;

static void variants_free(void *p) {
    ll_strvec *v = (ll_strvec *)p;
    if (!v) return;
    ll_strvec_free(v);
    free(v);
}

static void coherency_data_free(void *p) {
    coherency_data *d = (coherency_data *)p;
    if (!d) return;
    ll_strmap_free(&d->map, variants_free);
    free(d);
}

static int add_variant(ll_strmap *map, const char *word, const char *variant) {
    ll_strvec *v = (ll_strvec *)ll_strmap_get(map, word);
    if (!v) {
        v = (ll_strvec *)calloc(1, sizeof(*v));
        if (!v) return -1;
        if (ll_strmap_put(map, word, v, variants_free) != 0) {
            free(v);
            return -1;
        }
    }
    return ll_strvec_push(v, variant);
}

static int load_coherency(coherency_data *d, const char *data_dir, const char *file, char *err,
                          size_t errsz) {
    size_t len = strlen(data_dir) + strlen(file) + 2;
    char *path = (char *)malloc(len);
    if (!path) return -1;
    snprintf(path, len, "%s/%s", data_dir, file);
    char *content = NULL;
    int rc = ll_read_file(path, &content, NULL, err, errsz);
    free(path);
    if (rc != 0) return -1;
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line && rc == 0;
         line = strtok_r(NULL, "\n", &save)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == ' ')) line[--l] = '\0';
        if (!*line || *line == '#') continue;
        char *semi = strchr(line, ';');
        if (!semi || semi == line || !semi[1]) continue;
        *semi = '\0';
        if (add_variant(&d->map, line, semi + 1) != 0 || add_variant(&d->map, semi + 1, line) != 0)
            rc = -1;
    }
    free(content);
    return rc;
}

/* original.replaceFirst("(?i)" + word, other): folds only ASCII letters. */
static char *replace_first_ci(const char *original, const char *word, const char *other) {
    size_t ol = strlen(original), wl = strlen(word), pl = strlen(other);
    for (size_t i = 0; wl > 0 && i + wl <= ol; i++) {
        if (strncasecmp(original + i, word, wl) != 0) continue;
        char *res = (char *)malloc(ol - wl + pl + 1);
        if (!res) return NULL;
        memcpy(res, original, i);
        memcpy(res + i, other, pl);
        strcpy(res + i + pl, original + i + wl);
        return res;
    }
    return strdup(original);
}

/* The other spelling with the tag of the token; NULL if there is no such form. */
static char *inflected(const coherency_data *d, ll_language *lang, const ll_token *tok,
                       const char *other) {
    for (size_t i = 0; d->inflect && i < tok->n_readings; i++) {
        const char *pos = tok->readings[i].pos;
        if (!pos || !*pos || !strchr(d->inflect, *pos)) continue;
        ll_strvec forms = {0};
        ll_synth_forms(&lang->synth, other, pos, 0, &forms);
        char *form = forms.n ? strdup(forms.items[0]) : NULL;
        ll_strvec_free(&forms);
        return form;
    }
    return NULL;
}

static int push_match(const coherency_data *d, ll_language *lang, ll_rule_match_vec *out,
                      ll_rule *rule, const ll_token *tok, const char *word, const char *other) {
    const char *surface = tok->text ? tok->text : word;
    char *repl = inflected(d, lang, tok, other);
    if (!repl) repl = replace_first_ci(surface, word, other);
    if (repl && ll_starts_with_uppercase(surface)) {
        char *up = ll_utf8_upper_first(repl);
        if (up) {
            free(repl);
            repl = up;
        }
    }
    if (!repl) return -1;
    int rc = 0;
    if (!ll_utf8_equal_fold(repl, surface)) {
        size_t ml = strlen(d->msg_fmt) + strlen(word) + strlen(other) + 1;
        char *msg = (char *)malloc(ml);
        if (msg) {
            snprintf(msg, ml, d->msg_fmt, word, other);
            const char *sugs[1] = {repl};
            rc = ll_native_push_match(out, rule, tok->start, tok->end, msg, d->short_msg, sugs, 1);
            free(msg);
        } else {
            rc = -1;
        }
    }
    free(repl);
    return rc;
}

static int coherency_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                ll_sentence *sentences, size_t n_sentences,
                                ll_rule_match_vec *out) {
    (void)text;
    const coherency_data *d = (const coherency_data *)ll_native_rule_data(lang, rule);
    if (!d) return 0;
    ll_strmap seen; /* variant that should not appear -> first spelling seen */
    ll_strmap_init(&seen);
    int rc = 0;
    for (size_t si = 0; si < n_sentences && rc == 0; si++) {
        for (size_t ti = 0; ti < sentences[si].n_tokens && rc == 0; ti++) {
            const ll_token *tok = &sentences[si].tokens[ti];
            for (size_t ri = 0; ri < tok->n_readings && rc == 0; ri++) {
                const char *word = tok->readings[ri].lemma;
                if (!word || !*word) word = tok->text;
                if (!word || !*word) continue;
                /* Lemmas are a set. */
                int dup = 0;
                for (size_t k = 0; k < ri && !dup; k++) {
                    const char *prev = tok->readings[k].lemma;
                    dup = strcmp(prev && *prev ? prev : tok->text ? tok->text : "", word) == 0;
                }
                if (dup) continue;
                const char *other = (const char *)ll_strmap_get(&seen, word);
                if (other) {
                    rc = push_match(d, lang, out, rule, tok, word, other);
                    break;
                }
                const ll_strvec *variants = (const ll_strvec *)ll_strmap_get(&d->map, word);
                for (size_t vi = 0; variants && vi < variants->n && rc == 0; vi++) {
                    char *first = strdup(word);
                    if (!first || ll_strmap_put(&seen, variants->items[vi], first, free) != 0) {
                        free(first);
                        rc = -1;
                    }
                }
            }
        }
    }
    ll_strmap_free(&seen, free);
    return rc;
}

int ll_add_inflected_coherency_rule(ll_language *lang, const char *data_dir, const char *file,
                                    const char *id, const char *name, const char *cat_id,
                                    const char *cat_name, const char *type, const char *msg_fmt,
                                    const char *short_msg, const char *inflect, char *err,
                                    size_t errsz) {
    coherency_data *d = (coherency_data *)calloc(1, sizeof(*d));
    if (!d) return -1;
    ll_strmap_init(&d->map);
    d->msg_fmt = msg_fmt;
    d->short_msg = short_msg;
    d->inflect = inflect;
    if (load_coherency(d, data_dir, file, err, errsz) != 0) {
        coherency_data_free(d);
        return -1;
    }
    return ll_native_add_rule(lang, id, name, cat_id, cat_name, type, NULL, 0, 0, NULL,
                              coherency_text_match, d, coherency_data_free, err, errsz);
}

int ll_add_coherency_rule(ll_language *lang, const char *data_dir, const char *id,
                          const char *name, const char *cat_id, const char *cat_name,
                          const char *type, const char *msg_fmt, char *err, size_t errsz) {
    return ll_add_inflected_coherency_rule(lang, data_dir, "coherency.txt", id, name, cat_id,
                                           cat_name, type, msg_fmt, "", NULL, err, errsz);
}
