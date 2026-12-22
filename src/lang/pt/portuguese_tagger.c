#include "lang/pt/portuguese.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

/* Port of PortugueseTagger. */

typedef struct {
    ll_reading *items;
    size_t n, cap;
} readings;

static int is_digit(char c) { return c >= '0' && c <= '9'; }

static void add_exact(ll_tagger *t, const char *lookup, const char *word, readings *out) {
    ll_reading *r = NULL;
    size_t n = 0;
    if (ll_tagger_lookup_exact(t, lookup, &r, &n) != 0) return;
    for (size_t i = 0; i < n; i++)
        ll_readings_push(&out->items, &out->n, &out->cap, word, r[i].lemma, r[i].pos);
    ll_readings_free(r, n);
}

/* A hyphenated word is mixed case only if one of its parts is. */
static int is_mixed_case(const char *word) {
    if (!strchr(word, '-')) return ll_is_mixed_case_word(word);
    int mixed = 0;
    char *copy = strdup(word), *save = NULL;
    for (char *p = copy ? strtok_r(copy, "-", &save) : NULL; p && !mixed; p = strtok_r(NULL, "-", &save))
        mixed = ll_is_mixed_case_word(p);
    free(copy);
    return mixed;
}

/* Ordinals (\d+[\d,.]*\.?[oºᵒaªᵃ][sˢ]?), percentages and degrees. */
static void tag_number(const char *word, readings *out) {
    const char *p = word;
    int minus = strncmp(p, "\xE2\x88\x92", 3) == 0;
    if (minus) p += 3;
    if (!is_digit(*p)) return;
    while (is_digit(*p) || *p == ',' || *p == '.') p++;
    if (strcmp(p, "%") == 0 || strcmp(p, "°") == 0) {
        ll_readings_push(&out->items, &out->n, &out->cap, word, word, "NCMP000");
        return;
    }
    if (minus || !*p) return;
    uint32_t cp = 0;
    size_t n = ll_utf8_decode(p, &cp);
    char gender;
    if (cp == 'o' || cp == 0xBA || cp == 0x1D52) gender = 'M';
    else if (cp == 'a' || cp == 0xAA || cp == 0x1D43) gender = 'F';
    else return;
    const char *rest = p + n;
    if (*rest && strcmp(rest, "s") != 0 && strcmp(rest, "ˢ") != 0) return;
    char number = *rest ? 'P' : 'S';
    size_t stem = (size_t)(p - word);
    char *lemma = (char *)malloc(stem + 3);
    if (!lemma) return;
    memcpy(lemma, word, stem);
    memcpy(lemma + stem, "º", 3);
    char noun[] = "NC??000", adj[] = "AO0??0";
    noun[2] = adj[3] = gender;
    noun[3] = adj[4] = number;
    ll_readings_push(&out->items, &out->n, &out->cap, word, lemma, noun);
    ll_readings_push(&out->items, &out->n, &out->cap, word, lemma, adj);
    free(lemma);
}

/* V.P..SF.|A[QO].[FC][SN]. */
static int is_feminine_adjective(const char *tag) {
    size_t n = strlen(tag);
    if (n == 8) return tag[0] == 'V' && tag[2] == 'P' && tag[5] == 'S' && tag[6] == 'F';
    return n == 6 && tag[0] == 'A' && (tag[1] == 'Q' || tag[1] == 'O') &&
           (tag[3] == 'F' || tag[3] == 'C') && (tag[4] == 'S' || tag[4] == 'N');
}

static void tag_mente_adverb(ll_tagger *t, const char *word, const char *lower, readings *out) {
    size_t wl = strlen(word), ll = strlen(lower);
    if (wl < 5 || strcmp(word + wl - 5, "mente") != 0 || ll < 6) return;
    char *adj = strndup(lower, ll - 5);
    ll_morph_entries me;
    if (adj && ll_morph_lookup(&t->dict, adj, &me) == 0) {
        for (size_t i = 0; i < me.n; i++) {
            if (me.items[i].tag && is_feminine_adjective(me.items[i].tag)) {
                ll_readings_push(&out->items, &out->n, &out->cap, word, lower, "RG");
                break;
            }
        }
        ll_morph_entries_free(&me);
    }
    free(adj);
}

/* Verbs with the prefix "soto-". */
static void tag_prefixed_verb(ll_tagger *t, const char *word, const char *lower, readings *out) {
    if (strncmp(lower, "soto-", 5) != 0 || ll_utf8_len(lower + 5) < 3) return;
    ll_morph_entries me;
    if (ll_morph_lookup(&t->dict, lower + 5, &me) != 0) return;
    for (size_t i = 0; i < me.n; i++) {
        const char *tag = me.items[i].tag, *stem = me.items[i].stem;
        if (!tag || tag[0] != 'V' || !tag[1] || !stem) continue;
        size_t sl = strlen(stem);
        char *lemma = (char *)malloc(sl + 6);
        if (!lemma) break;
        memcpy(lemma, "soto-", 5);
        memcpy(lemma + 5, stem, sl + 1);
        ll_morph_entries known;
        int in_dict = 0;
        if (ll_morph_lookup(&t->dict, lemma, &known) == 0) {
            in_dict = known.n > 0;
            ll_morph_entries_free(&known);
        }
        if (!in_dict) ll_readings_push(&out->items, &out->n, &out->cap, word, lemma, tag);
        free(lemma);
    }
    ll_morph_entries_free(&me);
}

int ll_portuguese_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n) {
    ll_tagger *t = &lang->tagger;
    readings r = {0};
    *out = NULL;
    *out_n = 0;
    char *lower = ll_utf8_tolower(word);
    if (!lower) return -1;
    int mixed = is_mixed_case(word);
    add_exact(t, word, word, &r);
    if (strcmp(word, lower) != 0 && !mixed) add_exact(t, lower, word, &r);
    if (r.n == 0) tag_number(word, &r);
    if (r.n == 0 && !mixed) tag_mente_adverb(t, word, lower, &r);
    if (r.n == 0 && !mixed) tag_prefixed_verb(t, word, lower, &r);
    if (r.n == 0) ll_readings_push(&r.items, &r.n, &r.cap, word, NULL, NULL);
    free(lower);
    *out = r.items;
    *out_n = r.n;
    return 0;
}

int ll_portuguese_is_tagged(ll_language *lang, const char *word) {
    char *lookup = NULL;
    int typographic = 0, tagged = 0;
    ll_portuguese_prepare_token(lang, word, NULL, NULL, &lookup, &typographic);
    ll_reading *r = NULL;
    size_t n = 0;
    if (ll_portuguese_tag_word(lang, lookup ? lookup : word, &r, &n) == 0)
        for (size_t i = 0; i < n && !tagged; i++) tagged = r[i].pos && *r[i].pos;
    ll_readings_free(r, n);
    free(lookup);
    return tagged;
}
