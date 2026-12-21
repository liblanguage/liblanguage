#include "core/internal.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

/* GalicianTagger.additionalTags: -mente adverbs and auto-/re- prefixed verbs. */

static void gl_add_unique(ll_reading **arr, size_t *n, size_t *cap,
                          const char *token, const char *lemma, const char *pos) {
    for (size_t i = 0; i < *n; i++) {
        const char *p = (*arr)[i].pos;
        const char *l = (*arr)[i].lemma;
        if (strcmp((*arr)[i].token, token) == 0 &&
            ((!p && !pos) || (p && pos && strcmp(p, pos) == 0)) &&
            ((!l && !lemma) || (l && lemma && strcmp(l, lemma) == 0)))
            return;
    }
    ll_readings_push(arr, n, cap, token, lemma, pos);
}

static int tag_matches_adj_part_fs(const char *tag) {
    size_t n = strlen(tag);
    if (n == 8 && tag[0] == 'V' && tag[2] == 'P' && tag[5] == 'S' && tag[6] == 'F') return 1;
    if (n == 6 && tag[0] == 'A' && (tag[1] == 'Q' || tag[1] == 'O') &&
        (tag[3] == 'F' || tag[3] == 'C') && (tag[4] == 'S' || tag[4] == 'N'))
        return 1;
    return 0;
}

static int lookup_dict_entries(ll_tagger *t, const char *word, ll_morph_entries *me) {
    return ll_morph_lookup(&t->dict, word, me);
}

int ll_galician_additional_tags(ll_tagger *t, const char *word, ll_reading **arr, size_t *n, size_t *cap) {
    if (!word || !*word) return 0;
    size_t wl = strlen(word);
    if (wl >= 5 && strcmp(word + wl - 5, "mente") == 0) {
        char *lower = ll_utf8_tolower(word);
        if (!lower) return 0;
        size_t ll = strlen(lower);
        char *possible = (ll > 5) ? strndup(lower, ll - 5) : strdup(lower);
        if (possible) {
            ll_morph_entries me;
            if (lookup_dict_entries(t, possible, &me) == 0) {
                for (size_t i = 0; i < me.n; i++) {
                    if (me.items[i].tag && tag_matches_adj_part_fs(me.items[i].tag)) {
                        gl_add_unique(arr, n, cap, word, lower, "RM");
                        ll_morph_entries_free(&me);
                        free(possible);
                        free(lower);
                        return 0;
                    }
                }
                ll_morph_entries_free(&me);
            }
            free(possible);
        }
        free(lower);
    }
    char *lower = ll_utf8_tolower(word);
    if (!lower) return 0;
    const char *prefix = NULL;
    size_t plen = 0;
    size_t wlen = ll_utf8_len(lower);
    if (wlen >= 4 + 3 && strncmp(lower, "auto", 4) == 0) {
        prefix = "auto";
        plen = 4;
    } else if (wlen >= 2 + 3 && strncmp(lower, "re", 2) == 0) {
        prefix = "re";
        plen = 2;
    }
    if (prefix) {
        const char *possible = lower + plen;
        ll_morph_entries me;
        if (lookup_dict_entries(t, possible, &me) == 0) {
            for (size_t i = 0; i < me.n; i++) {
                const char *tag = me.items[i].tag;
                if (tag && tag[0] == 'V' && tag[1] != '\0') {
                    const char *stem = me.items[i].stem ? me.items[i].stem : "";
                    size_t sl = strlen(stem);
                    char *lemma = (char *)malloc(plen + sl + 1);
                    if (lemma) {
                        memcpy(lemma, prefix, plen);
                        memcpy(lemma + plen, stem, sl + 1);
                        gl_add_unique(arr, n, cap, word, lemma, tag);
                        free(lemma);
                    }
                }
            }
            ll_morph_entries_free(&me);
        }
        free(lower);
        return 0;
    }
    free(lower);
    return 0;
}
