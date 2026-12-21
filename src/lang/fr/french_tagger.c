#include "core/internal.h"
#include "core/utf8.h"

#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <utf8proc.h>

/* Port of FrenchTagger (org.languagetool.tagging.fr.FrenchTagger). */

typedef struct {
    pcre2_code *verb;
    pcre2_code *prefixes_verb;
    pcre2_code *noun_adj;
    pcre2_code *prefixes_noun_adj;
    pcre2_code *prefixes_for_noun_adj;
} fr_tagger_re;

static fr_tagger_re FRT;
static once_flag FRT_ONCE = ONCE_FLAG_INIT;

static pcre2_code *fr_compile_full(const char *pat, int caseless) {
    size_t n = strlen(pat);
    char *wrapped = (char *)malloc(n + 16);
    if (!wrapped) return NULL;
    sprintf(wrapped, "\\A(?:%s)\\z", pat);
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    uint32_t opts = PCRE2_UTF | PCRE2_UCP;
    if (caseless) opts |= PCRE2_CASELESS;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)wrapped, PCRE2_ZERO_TERMINATED, opts,
                                     &errcode, &erroff, NULL);
    free(wrapped);
    if (code) pcre2_jit_compile(code, PCRE2_JIT_COMPLETE);
    return code;
}

static void fr_tagger_re_init(void) {
    FRT.verb = fr_compile_full("V .+", 0);
    FRT.prefixes_verb = fr_compile_full(
        "(auto|auto-|re-|sur-)([^-].*[aeiou\xc3\xaa\xc3\xa0\xc3\xa9\xc3\xa8\xc3\xad\xc3\xb2\xc3\xb3\xc3\xaf\xc3\xbc].+[aeiou\xc3\xaa\xc3\xa0\xc3\xa9\xc3\xa8\xc3\xad\xc3\xb2\xc3\xb3\xc3\xaf\xc3\xbc].*)", 1);
    FRT.noun_adj = fr_compile_full("[NJ] .+|V ppa.*", 0);
    FRT.prefixes_noun_adj = fr_compile_full(
        "(post-|sur-|mini-|m\xc3\xa9ga-|demi-|p\xc3\xa9ri-|anti-|g\xc3\xa9o-|nord-|sud-|n\xc3\xa9o-|m\xc3\xa9ga-|ultra-|pro-|inter-|micro-|macro-|sous-|haut-|auto-|r\xc3\xa9-|pr\xc3\xa9-|super-|vice-|hyper-|proto-|grand-|pseudo-)(.+)", 1);
    FRT.prefixes_for_noun_adj = fr_compile_full(
        "(mini|m\xc3\xa9ga)([^-].*[aeiou\xc3\xaa\xc3\xa0\xc3\xa9\xc3\xa8\xc3\xad\xc3\xb2\xc3\xb3\xc3\xaf\xc3\xbc].+[aeiou\xc3\xaa\xc3\xa0\xc3\xa9\xc3\xa8\xc3\xad\xc3\xb2\xc3\xb3\xc3\xaf\xc3\xbc].*)", 1);
}

static int fr_re_match(pcre2_code *code, const char *s, PCRE2_SIZE **ov_out, int *rc_out) {
    *ov_out = NULL;
    *rc_out = -1;
    if (!code || !s) return 0;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
    if (!md) return 0;
    int rc = pcre2_match(code, (PCRE2_SPTR)s, strlen(s), 0, 0, md, NULL);
    if (rc < 0) {
        pcre2_match_data_free(md);
        return 0;
    }
    PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
    /* We only need captures; copy them before freeing md. */
    size_t count = 2 * (size_t)(rc > 0 ? rc : 1);
    PCRE2_SIZE *copy = (PCRE2_SIZE *)malloc(count * sizeof(PCRE2_SIZE));
    if (!copy) {
        pcre2_match_data_free(md);
        return 0;
    }
    memcpy(copy, ov, count * sizeof(PCRE2_SIZE));
    pcre2_match_data_free(md);
    *ov_out = copy;
    *rc_out = rc;
    return 1;
}

static char *fr_group_str(const char *s, const PCRE2_SIZE *ov, int rc, int group) {
    if (!ov || group < 0 || group >= rc) return strdup("");
    PCRE2_SIZE a = ov[2 * group], b = ov[2 * group + 1];
    if (a == PCRE2_UNSET || b == PCRE2_UNSET || b < a) return strdup("");
    return strndup(s + a, (size_t)(b - a));
}

/* BaseTagger raw dictionary+manual lookup only (no case variants). */
static void append_raw_tag(ll_tagger *t, const char *lookup, const char *token,
                           ll_reading **out, size_t *n, size_t *cap) {
    ll_reading *rs = NULL;
    size_t rn = 0;
    if (ll_tagger_lookup_exact(t, lookup, &rs, &rn) != 0) return;
    for (size_t i = 0; i < rn; i++) {
        ll_readings_push(out, n, cap, token, rs[i].lemma, rs[i].pos);
    }
    ll_readings_free(rs, rn);
}

static void add_reading_raw(ll_reading **array, size_t *n, size_t *cap,
                            const char *token, const char *lemma, const char *pos) {
    ll_readings_push(array, n, cap, token, lemma, pos);
}

/* StringTools.convertToTitleCaseIteratingChars */
static char *fr_titlecase_iterating(const char *text) {
    if (!text) return NULL;
    size_t cap = strlen(text) * 4 + 8, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    int convert_next = 1;
    const char *p = text;
    while (*p) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
        int is_space_char = (cat == UTF8PROC_CATEGORY_ZS || cat == UTF8PROC_CATEGORY_ZL ||
                             cat == UTF8PROC_CATEGORY_ZP);
        if (is_space_char || cp == '-') {
            convert_next = 1;
        } else if (convert_next) {
            cp = (uint32_t)utf8proc_toupper((utf8proc_int32_t)cp);
            convert_next = 0;
        } else {
            cp = (uint32_t)utf8proc_tolower((utf8proc_int32_t)cp);
        }
        char buf[8];
        size_t m = ll_utf8_encode(cp, buf);
        if (len + m + 1 > cap) {
            cap = (len + m + 1) * 2;
            char *nb = (char *)realloc(out, cap);
            if (!nb) {
                free(out);
                return NULL;
            }
            out = nb;
        }
        memcpy(out + len, buf, m);
        len += m;
        p += k;
    }
    out[len] = '\0';
    return out;
}

/* StringTools.isEmoji */
static int fr_is_emoji(const char *word) {
    if (!word) return 0;
    size_t units = 0, cps = 0;
    int has_supp = 0, word_for_speller = 1;
    const char *p = word;
    while (*p) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        units += cp > 0xFFFF ? 2 : 1;
        cps++;
        if (cp > 0xFFFF) has_supp = 1;
        utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
        int ok = (cat >= UTF8PROC_CATEGORY_LU && cat <= UTF8PROC_CATEGORY_LO) ||
                 (cp >= '0' && cp <= '9') ||
                 (cat >= UTF8PROC_CATEGORY_PC && cat <= UTF8PROC_CATEGORY_PO) ||
                 cat == UTF8PROC_CATEGORY_ZS;
        if (!ok) word_for_speller = 0;
        p += k;
    }
    return units > 1 && has_supp && cps != units && !word_for_speller;
}

static int fr_has_group(PCRE2_SIZE *ov, int rc, int group) {
    return ov && group >= 0 && group < rc && ov[2 * group] != PCRE2_UNSET &&
           ov[2 * group + 1] != PCRE2_UNSET && ov[2 * group + 1] >= ov[2 * group];
}

static void fr_additional_tags_into(ll_tagger *t, const char *word, ll_reading **array,
                                    size_t *n, size_t *cap) {
    call_once(&FRT_ONCE, fr_tagger_re_init);
    if (!FRT.prefixes_verb) return;
    PCRE2_SIZE *ov = NULL;
    int rc = 0;
    if (fr_re_match(FRT.prefixes_verb, word, &ov, &rc)) {
        if (fr_has_group(ov, rc, 1) && fr_has_group(ov, rc, 2)) {
            char *rest = fr_group_str(word, ov, rc, 2);
            char *pfx = fr_group_str(word, ov, rc, 1);
            if (rest && pfx) {
                char *rest_lo = ll_utf8_tolower(rest);
                char *pfx_lo = ll_utf8_tolower(pfx);
                if (rest_lo && pfx_lo) {
                    ll_reading *rs = NULL;
                    size_t rn = 0;
                    if (ll_tagger_lookup_exact(t, rest_lo, &rs, &rn) == 0) {
                        size_t before = *n;
                        for (size_t i = 0; i < rn; i++) {
                            const char *pos = rs[i].pos;
                            if (!pos || !*pos) continue;
                            PCRE2_SIZE *vov = NULL;
                            int vrc = 0;
                            if (fr_re_match(FRT.verb, pos, &vov, &vrc) && vrc >= 0) {
                                size_t pl = strlen(pfx_lo), ll = strlen(rs[i].lemma ? rs[i].lemma : "");
                                char *lemma = (char *)malloc(pl + ll + 1);
                                if (lemma) {
                                    memcpy(lemma, pfx_lo, pl);
                                    memcpy(lemma + pl, rs[i].lemma ? rs[i].lemma : "", ll + 1);
                                    add_reading_raw(array, n, cap, word, lemma, pos);
                                    free(lemma);
                                }
                            }
                            free(vov);
                        }
                        ll_readings_free(rs, rn);
                        if (*n > before) {
                            free(rest); free(pfx); free(rest_lo); free(pfx_lo); free(ov);
                            return;
                        }
                    }
                }
                free(rest_lo);
                free(pfx_lo);
            }
            free(rest);
            free(pfx);
        }
        free(ov);
        ov = NULL;
        rc = 0;
    }
    if (fr_re_match(FRT.prefixes_for_noun_adj, word, &ov, &rc)) {
        if (fr_has_group(ov, rc, 1) && fr_has_group(ov, rc, 2)) {
            char *rest = fr_group_str(word, ov, rc, 2);
            char *pfx = fr_group_str(word, ov, rc, 1);
            if (rest && pfx) {
                char *rest_lo = ll_utf8_tolower(rest);
                char *pfx_lo = ll_utf8_tolower(pfx);
                if (rest_lo && pfx_lo) {
                    ll_reading *rs = NULL;
                    size_t rn = 0;
                    if (ll_tagger_lookup_exact(t, rest_lo, &rs, &rn) == 0) {
                        for (size_t i = 0; i < rn; i++) {
                            const char *pos = rs[i].pos;
                            if (!pos || !*pos) continue;
                            PCRE2_SIZE *nov = NULL;
                            int nrc = 0;
                            if (fr_re_match(FRT.noun_adj, pos, &nov, &nrc) && nrc >= 0) {
                                size_t pl = strlen(pfx_lo), ll = strlen(rs[i].lemma ? rs[i].lemma : "");
                                char *lemma = (char *)malloc(pl + ll + 1);
                                if (lemma) {
                                    memcpy(lemma, pfx_lo, pl);
                                    memcpy(lemma + pl, rs[i].lemma ? rs[i].lemma : "", ll + 1);
                                    add_reading_raw(array, n, cap, word, lemma, pos);
                                    free(lemma);
                                }
                            }
                            free(nov);
                        }
                        ll_readings_free(rs, rn);
                    }
                }
                free(rest_lo);
                free(pfx_lo);
            }
            free(rest);
            free(pfx);
        }
        free(ov);
        ov = NULL;
        rc = 0;
    }
    if (fr_re_match(FRT.prefixes_noun_adj, word, &ov, &rc)) {
        if (fr_has_group(ov, rc, 1) && fr_has_group(ov, rc, 2)) {
            char *rest = fr_group_str(word, ov, rc, 2);
            char *pfx = fr_group_str(word, ov, rc, 1);
            if (rest && pfx) {
                char *rest_lo = ll_utf8_tolower(rest);
                char *pfx_lo = ll_utf8_tolower(pfx);
                if (rest_lo && pfx_lo) {
                    ll_reading *rs = NULL;
                    size_t rn = 0;
                    if (ll_tagger_lookup_exact(t, rest_lo, &rs, &rn) == 0) {
                        for (size_t i = 0; i < rn; i++) {
                            const char *pos = rs[i].pos;
                            if (!pos || !*pos) continue;
                            PCRE2_SIZE *nov = NULL;
                            int nrc = 0;
                            if (fr_re_match(FRT.noun_adj, pos, &nov, &nrc) && nrc >= 0) {
                                size_t pl = strlen(pfx_lo), ll = strlen(rs[i].lemma ? rs[i].lemma : "");
                                char *lemma = (char *)malloc(pl + ll + 1);
                                if (lemma) {
                                    memcpy(lemma, pfx_lo, pl);
                                    memcpy(lemma + pl, rs[i].lemma ? rs[i].lemma : "", ll + 1);
                                    add_reading_raw(array, n, cap, word, lemma, pos);
                                    free(lemma);
                                }
                            }
                            free(nov);
                        }
                        ll_readings_free(rs, rn);
                    }
                    if (*n == 0) {
                        ll_reading *rs2 = NULL;
                        size_t rn2 = 0;
                        char *rest_lo2 = ll_utf8_tolower(rest_lo);
                        if (rest_lo2 && ll_tagger_lookup_exact(t, rest_lo2, &rs2, &rn2) == 0) {
                            for (size_t i = 0; i < rn2; i++) {
                                const char *pos = rs2[i].pos;
                                if (!pos || !*pos) continue;
                                PCRE2_SIZE *nov = NULL;
                                int nrc = 0;
                                if (fr_re_match(FRT.noun_adj, pos, &nov, &nrc) && nrc >= 0) {
                                    size_t pl = strlen(pfx_lo),
                                           ll = strlen(rs2[i].lemma ? rs2[i].lemma : "");
                                    char *lemma = (char *)malloc(pl + ll + 1);
                                    if (lemma) {
                                        memcpy(lemma, pfx_lo, pl);
                                        memcpy(lemma + pl, rs2[i].lemma ? rs2[i].lemma : "", ll + 1);
                                        add_reading_raw(array, n, cap, word, lemma, pos);
                                        free(lemma);
                                    }
                                }
                                free(nov);
                            }
                            ll_readings_free(rs2, rn2);
                        }
                        free(rest_lo2);
                    }
                }
                free(rest_lo);
                free(pfx_lo);
            }
            free(rest);
            free(pfx);
        }
        free(ov);
        ov = NULL;
        rc = 0;
    }
}

/* Implements FrenchTagger.tagWord(word, originalWord): lookup uses `word`
 * (already oe->œ substituted in the fallback path) while emitted readings
 * keep the original token text. */
static void fr_tag_word_internal_tok(ll_tagger *t, const char *word, const char *token_word,
                                     ll_reading **out, size_t *out_n, size_t *cap) {
    if (!word || !*word) return;
    char *lower = ll_utf8_tolower(word);
    if (!lower) return;
    int is_start_upper = ll_is_capitalized_word(word);
    int is_all_upper = ll_is_all_uppercase(word);
    static const char *ambigous[] = {"-Le", "-Les", "-La", "-Elle", "-Elles", "-On",
                                     "-Tu", "-Vous", "-Il", "-Ils", "-Ce"};
    int is_hyphenated_title = 0;
    if (strchr(word, '-')) {
        int amb = 0;
        for (size_t i = 0; i < sizeof(ambigous) / sizeof(ambigous[0]); i++)
            if (strcmp(word, ambigous[i]) == 0) { amb = 1; break; }
        if (!amb) {
            char *title = fr_titlecase_iterating(lower);
            if (title && strcmp(word, title) == 0) is_hyphenated_title = 1;
            free(title);
        }
    }
    append_raw_tag(t, word, token_word, out, out_n, cap);
    if (is_all_upper || is_start_upper || is_hyphenated_title)
        append_raw_tag(t, lower, token_word, out, out_n, cap);
    if (*out_n == 0 && is_all_upper) {
        char *fu = fr_titlecase_iterating(lower);
        if (fu) {
            append_raw_tag(t, fu, token_word, out, out_n, cap);
            free(fu);
        }
    }
    if (*out_n == 0) fr_additional_tags_into(t, word, out, out_n, cap);
    free(lower);
}
static void fr_tag_word_internal(ll_tagger *t, const char *word, ll_reading **out,
                                 size_t *out_n, size_t *cap) {
    fr_tag_word_internal_tok(t, word, word, out, out_n, cap);
}

/* Extract FrenchTagger.tag(list) logic for a single token: norm is the token
 * (with typographic apostrophe normalized when length > 1). */
int ll_french_tag_word(ll_language *lang, const char *word_in, ll_reading **out,
                       size_t *out_n) {
    *out = NULL;
    *out_n = 0;
    if (!lang) return -1;
    size_t cap = 0;
    char *word = NULL;
    if (!word_in) word = strdup("");
    else if (ll_utf8_len(word_in) > 1 && strstr(word_in, "\xE2\x80\x99")) {
        size_t n = strlen(word_in);
        word = (char *)malloc(n + 1);
        if (word) {
            size_t o = 0;
            for (size_t i = 0; i < n;) {
                if (i + 2 < n && (unsigned char)word_in[i] == 0xE2 &&
                    (unsigned char)word_in[i + 1] == 0x80 && (unsigned char)word_in[i + 2] == 0x99) {
                    word[o++] = '\'';
                    i += 3;
                } else {
                    word[o++] = word_in[i++];
                }
            }
            word[o] = '\0';
        }
    } else {
        word = strdup(word_in);
    }
    if (!word) return -1;
    fr_tag_word_internal(&lang->tagger, word, out, out_n, &cap);
    if (*out_n == 0) {
        char *lower = ll_utf8_tolower(word);
        if (lower && strstr(lower, "oe")) {
            /* Java: word.replace("oe","œ").replace("OE","Œ") */
            size_t n = strlen(word);
            char *rep = (char *)malloc(n * 2 + 4);
            if (rep) {
                size_t o = 0;
                for (size_t i = 0; i < n;) {
                    if (i + 1 < n && word[i] == 'o' && word[i + 1] == 'e') {
                        memcpy(rep + o, "\xC5\x93", 2);
                        o += 2;
                        i += 2;
                        continue;
                    }
                    if (i + 1 < n && word[i] == 'O' && word[i + 1] == 'E') {
                        memcpy(rep + o, "\xC5\x92", 2);
                        o += 2;
                        i += 2;
                        continue;
                    }
                    rep[o++] = word[i++];
                }
                rep[o] = '\0';
                fr_tag_word_internal_tok(&lang->tagger, rep, word, out, out_n, &cap);
                free(rep);
            }
        }
        free(lower);
    }
    if (*out_n == 0 && fr_is_emoji(word)) {
        add_reading_raw(out, out_n, &cap, word, "_emoji_", "_emoji_");
    }
    if (*out_n == 0) add_reading_raw(out, out_n, &cap, word, NULL, NULL);
    free(word);
    return 0;
}

int ll_french_tag_is_tagged(ll_language *lang, const char *word) {
    if (!lang || !word) return 0;
    ll_reading *rs = NULL;
    size_t n = 0;
    if (ll_french_tag_word(lang, word, &rs, &n) != 0) return 0;
    int tagged = 0;
    for (size_t i = 0; i < n; i++) {
        const char *p = rs[i].pos;
        if (!p || !*p) continue;
        if (strcmp(p, "SENT_END") == 0 || strcmp(p, "PARA_END") == 0) continue;
        tagged = 1;
        break;
    }
    ll_readings_free(rs, n);
    return tagged;
}

int ll_french_additional_tags(ll_tagger *t, const char *word, ll_reading **arr, size_t *n,
                              size_t *cap) {
    fr_additional_tags_into(t, word, arr, n, cap);
    return 0;
}
