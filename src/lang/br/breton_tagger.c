#include "core/internal.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

/* Port of LanguageTool's BretonTagger: BaseTagger lookup (exact, lowercase,
 * then capitalized) that retries without the -mañ/-se/-hont suffixes. */

static int br_add(ll_tagger *t, const char *lookup, const char *word, ll_reading **out,
                  size_t *out_n, size_t *cap) {
    ll_reading *r = NULL;
    size_t n = 0;
    if (ll_tagger_lookup_exact(t, lookup, &r, &n) != 0) return -1;
    int rc = 0;
    for (size_t i = 0; i < n && rc == 0; i++)
        rc = ll_readings_push(out, out_n, cap, word, r[i].lemma, r[i].pos);
    ll_readings_free(r, n);
    return rc;
}

/* (?iu)(..+)-(mañ|se|hont)$ : returns the length of group 1, or 0. */
static size_t br_stem_len(const char *lower, const char *probe) {
    static const char *const suffixes[] = {"-mañ", "-se", "-hont"};
    size_t len = strlen(lower);
    if (len != strlen(probe)) return 0;
    for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
        size_t sl = strlen(suffixes[i]);
        if (len > sl && strcmp(lower + len - sl, suffixes[i]) == 0) {
            char *stem = strndup(probe, len - sl);
            size_t chars = stem ? ll_utf8_len(stem) : 0;
            free(stem);
            return chars >= 2 ? len - sl : 0;
        }
    }
    return 0;
}

int ll_breton_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n) {
    ll_tagger *t = &lang->tagger;
    size_t cap = 0;
    *out = NULL;
    *out_n = 0;
    char *probe = ll_utf8_len(word) <= 50 ? strdup(word) : NULL;
    int rc = 0;
    while (probe && *out_n == 0) {
        char *lower = ll_utf8_tolower(probe);
        if (!lower) {
            rc = -1;
            break;
        }
        int is_lower = strcmp(probe, lower) == 0;
        rc = br_add(t, probe, word, out, out_n, &cap);
        if (rc == 0 && !is_lower) rc = br_add(t, lower, word, out, out_n, &cap);
        if (rc == 0 && is_lower && *out_n == 0) {
            char *upper = ll_utf8_upper_first(probe);
            if (upper) rc = br_add(t, upper, word, out, out_n, &cap);
            free(upper);
        }
        size_t stem = (rc == 0 && *out_n == 0) ? br_stem_len(lower, probe) : 0;
        free(lower);
        if (stem == 0) break;
        probe[stem] = '\0';
    }
    free(probe);
    if (rc == 0 && *out_n == 0) rc = ll_readings_push(out, out_n, &cap, word, NULL, NULL);
    return rc;
}
