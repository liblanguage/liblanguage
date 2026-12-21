#include "core/internal.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

/* SpanishTagger.additionalTags: -mente adverbs, auto-/autor- verbs, super- adjectives
 * and hyphenated adjectives. */

static void sp_add_unique(ll_reading **arr, size_t *n, size_t *cap,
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

static int is_vowel_utf8(uint32_t cp) {
    switch (cp) {
        case 'a': case 'e': case 'i': case 'o': case 'u':
        case 0x00e0: case 0x00e8: case 0x00ec: case 0x00f2: case 0x00f9:
        case 0x00e1: case 0x00e9: case 0x00ed: case 0x00f3: case 0x00fa:
        case 0x00e4: case 0x00eb: case 0x00ef: case 0x00f6: case 0x00fc:
            return 1;
    }
    return 0;
}

/* Checks whether the string after "super" matches .*[vowel].+[vowel].* */
static int super_adjective_rest_ok(const char *rest) {
    int stage = 0;
    const char *p = rest;
    while (*p) {
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        int vowel = is_vowel_utf8(cp);
        if (stage == 0) {
            if (vowel) stage = 1;
        } else if (stage == 1) {
            stage = 2;
        } else if (stage == 2) {
            if (vowel) return 1;
        }
        p += n;
    }
    return 0;
}

static int tag_is_adj_ms_cs_mn(const char *tag) {
    if (strlen(tag) < 6) return 0;
    if (strncmp(tag, "AQ", 2) != 0) return 0;
    return (strncmp(tag + 3, "MS", 2) == 0 || strncmp(tag + 3, "CS", 2) == 0 ||
            strncmp(tag + 3, "MN", 2) == 0);
}

static int tag_is_adj_part_fs(const char *tag) {
    if (strcmp(tag, "VMP00SF") == 0) return 1;
    return strlen(tag) == 7 && tag[0] == 'A' && (tag[1] == 'Q' || tag[1] == 'O') && tag[3] == 'F' &&
           tag[4] == 'C' && tag[5] == 'S';
}

static int tag_is_verb(const char *tag) { return tag[0] == 'V' && tag[1] != '\0'; }

static int tag_is_adj_vp(const char *tag) {
    if (strncmp(tag, "AQ", 2) == 0) return 1;
    return strncmp(tag, "V.P", 3) == 0;
}

int ll_spanish_additional_tags(ll_tagger *t, const char *word, ll_reading **arr, size_t *n, size_t *cap) {
    char *lower = ll_utf8_tolower(word);
    if (!lower) return -1;
    size_t ll = strlen(lower);
    /* -mente adverbs */
    if (ll > 5 && strcmp(lower + ll - 5, "mente") == 0) {
        char *possible = strndup(lower, ll - 5);
        if (possible) {
            ll_reading *rs = NULL;
            size_t rn = 0;
            if (ll_tagger_lookup_exact(t, possible, &rs, &rn) == 0) {
                for (size_t i = 0; i < rn; i++) {
                    if (rs[i].pos && tag_is_adj_part_fs(rs[i].pos)) {
                        sp_add_unique(arr, n, cap, word, lower, "RG");
                        ll_readings_free(rs, rn);
                        free(possible);
                        free(lower);
                        return 0;
                    }
                }
                ll_readings_free(rs, rn);
            }
            free(possible);
        }
    }
    /* Prefix verbs auto- / autor- */
    if (strncmp(lower, "auto", 4) == 0) {
        const char *rest = lower + 4;
        size_t rl = strlen(rest);
        int ok_auto = rl >= 4 && rest[0] != 'r';
        int ok_autor = 0;
        const char *rest2 = NULL;
        if (!ok_auto && strncmp(lower, "autor", 5) == 0) {
            rest2 = lower + 5;
            size_t rl2 = strlen(rest2);
            ok_autor = rl2 >= 4 && rest2[0] == 'r';
        }
        if (ok_auto || ok_autor) {
            const char *possible = ok_auto ? rest : rest2;
            const char *prefix = ok_auto ? "auto" : "autor";
            ll_reading *rs = NULL;
            size_t rn = 0;
            if (ll_tagger_lookup_exact(t, possible, &rs, &rn) == 0) {
                for (size_t i = 0; i < rn; i++) {
                    if (rs[i].pos && tag_is_verb(rs[i].pos)) {
                        size_t pl = strlen(prefix), lel = strlen(rs[i].lemma ? rs[i].lemma : "");
                        char *lemma = (char *)malloc(pl + lel + 1);
                        if (lemma) {
                            memcpy(lemma, prefix, pl);
                            memcpy(lemma + pl, rs[i].lemma ? rs[i].lemma : "", lel + 1);
                            sp_add_unique(arr, n, cap, word, lemma, rs[i].pos);
                            free(lemma);
                        }
                    }
                }
                ll_readings_free(rs, rn);
            }
            free(lower);
            return 0;
        }
    }
    /* super- adjectives */
    if (strncmp(lower, "super", 5) == 0 && super_adjective_rest_ok(lower + 5)) {
        const char *rest = lower + 5;
        ll_reading *rs = NULL;
        size_t rn = 0;
        if (ll_tagger_lookup_exact(t, rest, &rs, &rn) == 0) {
            for (size_t i = 0; i < rn; i++) {
                if (rs[i].pos && tag_is_adj_vp(rs[i].pos)) {
                    const char *rlem = rs[i].lemma ? rs[i].lemma : "";
                    size_t lel = strlen(rlem);
                    char *lemma = (char *)malloc(5 + lel + 1);
                    if (lemma) {
                        memcpy(lemma, "super", 5);
                        memcpy(lemma + 5, rlem, lel + 1);
                        sp_add_unique(arr, n, cap, word, lemma, rs[i].pos);
                        free(lemma);
                    }
                }
            }
            ll_readings_free(rs, rn);
        }
        free(lower);
        return 0;
    }
    /* Hyphenated adjective: prefix-rest */
    char *dash = strrchr(lower, '-');
    if (dash && dash != lower && dash[1] != '\0') {
        char *prefix = strndup(lower, (size_t)(dash - lower));
        const char *rest = dash + 1;
        int no_prefix = prefix && (strcmp(prefix, "anti") == 0 || strcmp(prefix, "pre") == 0 ||
                                   strcmp(prefix, "ex") == 0 || strcmp(prefix, "pro") == 0 ||
                                   strcmp(prefix, "afro") == 0 || strcmp(prefix, "ultra") == 0 ||
                                   strcmp(prefix, "super") == 0 || strcmp(prefix, "súper") == 0);
        if (prefix && !no_prefix) {
            int prefix_ok = 0;
            ll_reading *rs = NULL;
            size_t rn = 0;
            if (ll_tagger_lookup_exact(t, prefix, &rs, &rn) == 0) {
                for (size_t i = 0; i < rn; i++)
                    if (rs[i].pos && tag_is_adj_ms_cs_mn(rs[i].pos)) {
                        prefix_ok = 1;
                        break;
                    }
                ll_readings_free(rs, rn);
            }
            if (prefix_ok) {
                ll_reading *rr = NULL;
                size_t rrn = 0;
                if (ll_tagger_lookup_exact(t, rest, &rr, &rrn) == 0) {
                    for (size_t i = 0; i < rrn; i++) {
                        if (rr[i].pos && strncmp(rr[i].pos, "AQ", 2) == 0 && strlen(rr[i].pos) >= 3) {
                            const char *rlem = rr[i].lemma ? rr[i].lemma : "";
                            size_t pl = strlen(prefix), lel = strlen(rlem);
                            char *lemma = (char *)malloc(pl + 1 + lel + 1);
                            if (lemma) {
                                memcpy(lemma, prefix, pl);
                                lemma[pl] = '-';
                                memcpy(lemma + pl + 1, rlem, lel + 1);
                                sp_add_unique(arr, n, cap, word, lemma, rr[i].pos);
                                free(lemma);
                            }
                            break;
                        }
                    }
                    ll_readings_free(rr, rrn);
                }
            }
        }
        free(prefix);
    }
    free(lower);
    return 0;
}
