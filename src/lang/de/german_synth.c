#include "lang/de/german.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

/* Port of GermanSynthesizer. */

static const char *const removed_forms[] = {
    "unsren", "unsrem", "unsres", "unsre", "unsern", "unserm", "unsrer",
    /* old spellings that are still in the dictionary */
    "angepaßt", "beschloß", "biß", "entschloß", "ergoß", "faßt", "genoß", "paßt", "paßte", "preßt", "preßte", "riß",
    "schloß", "streßtest", "vergißt", "verlaß", "verläßt", "vermiß", "vermißt", "wißt", "wußtest", "wüßtest", NULL};

static int starts_lowercase(const char *s) {
    uint32_t cp = 0;
    return *s && ll_utf8_decode(s, &cp) > 0 && ll_utf8_is_lower(cp);
}

/* No uppercase forms for lowercase lemmas and the other way round. */
static void filter_lookup(const ll_synth_dict *d, const char *lemma, ll_strvec *out, size_t from) {
    (void)d;
    int lower = starts_lowercase(lemma), mein = strcmp(lemma, "mein") == 0, ich = strcmp(lemma, "ich") == 0;
    size_t kept = from;
    for (size_t i = from; i < out->n; i++) {
        char *form = out->items[i];
        if (starts_lowercase(form) == lower || mein || (ich && !ll_de_equals_any(form, removed_forms)))
            out->items[kept++] = form;
        else
            free(form);
    }
    out->n = kept;
}

/* Forms of the last part of a compound that is not in the dictionary. */
static void compound_forms(const ll_synth_dict *d, const char *lemma, const char *tag, int is_regex, ll_strvec *out) {
    ll_strvec parts = {0};
    const char *hyphen = "";
    ll_german_split((const ll_german *)d->special_data, lemma, 1, &parts);
    if (parts.n == 1 && strchr(lemma, '-')) {
        ll_strvec_free(&parts);
        size_t n = strlen(lemma);
        while (n > 0 && lemma[n - 1] == '-') n--; /* String.split() */
        for (size_t start = 0; start < n;) {
            size_t end = start;
            while (end < n && lemma[end] != '-') end++;
            ll_strvec_push_owned(&parts, strndup(lemma + start, end - start));
            start = end + 1;
        }
        if (parts.n > 1) hyphen = "-";
    }
    char *first = strdup(""), *last = parts.n ? ll_utf8_upper_first(parts.items[parts.n - 1]) : NULL;
    for (size_t i = 0; first && i + 1 < parts.n; i++) {
        char *a = i ? ll_de_join(first, hyphen) : strdup(first), *b = a ? ll_de_join(a, parts.items[i]) : NULL;
        free(a);
        free(first);
        first = b;
    }
    ll_strvec forms = {0};
    if (first && last) ll_synth_forms_raw(d, last, tag, is_regex, &forms);
    int upper = *hyphen && ll_starts_with_uppercase(parts.items[parts.n - 1]);
    for (size_t i = 0; i < forms.n; i++) {
        char *stem = ll_de_join(first, hyphen), *form = upper ? strdup(forms.items[i]) : ll_utf8_lower_first(forms.items[i]);
        if (stem && form) ll_strvec_push_owned(out, ll_de_join(stem, form));
        free(stem);
        free(form);
    }
    ll_strvec_free(&forms);
    ll_strvec_free(&parts);
    free(first);
    free(last);
}

static void finish_forms(const ll_synth_dict *d, const char *lemma, const char *tag, int is_regex, ll_strvec *out,
                         size_t from) {
    if (out->n == from) {
        compound_forms(d, lemma, tag, is_regex, out);
        return;
    }
    size_t kept = from;
    for (size_t i = from; i < out->n; i++) {
        if (ll_de_equals_any(out->items[i], removed_forms)) free(out->items[i]);
        else out->items[kept++] = out->items[i];
    }
    out->n = kept;
}

void ll_german_synth_init(ll_language *lang) {
    lang->synth.special_data = lang->state;
    lang->synth.filter_lookup = filter_lookup;
    lang->synth.finish_forms = finish_forms;
}

/* GermanSynthesizer.synthesizeForPosTags(verb, tag -> tag.startsWith("VER:")) */
static void collect_verb_forms(ll_language *lang, const char *verb, ll_strvec *out) {
    for (size_t i = 0; i < lang->synth.n_tags; i++)
        if (ll_de_starts(lang->synth.tags[i], "VER:")) ll_synth_lookup(&lang->synth, verb, lang->synth.tags[i], out);
    ll_strvec_sort_unique(out);
}

static void free_forms(void *forms) {
    ll_strvec_free((ll_strvec *)forms);
    free(forms);
}

void ll_german_verb_forms_free(ll_german *g) {
    ll_strmap_free(&g->verb_forms, free_forms);
    ll_strmap_init(&g->verb_forms);
}

void ll_german_verb_forms(ll_language *lang, const char *verb, ll_strvec *out) {
    ll_strmap *cache = &ll_german_state(lang)->verb_forms;
    ll_strvec *forms = cache->cap ? (ll_strvec *)ll_strmap_get(cache, verb) : NULL;
    if (!forms) {
        forms = (ll_strvec *)calloc(1, sizeof(*forms));
        if (!forms) return;
        collect_verb_forms(lang, verb, forms);
        if (ll_strmap_put(cache, verb, forms, free_forms) != 0) {
            free_forms(forms);
            return;
        }
    }
    for (size_t i = 0; i < forms->n; i++) ll_strvec_push(out, forms->items[i]);
}
