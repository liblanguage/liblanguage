#include "core/internal.h"
#include "core/utf8.h"

#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <threads.h>
#include <utf8proc.h>

/* Port of MorfologikFrenchSpellerRule (org.languagetool.rules.fr). */

static char *fr_remove_diacritics(const char *s) {
    if (!s) return strdup("");
    utf8proc_uint8_t *out = NULL;
    utf8proc_ssize_t n = utf8proc_map((const utf8proc_uint8_t *)s, (utf8proc_ssize_t)strlen(s),
                                      &out,
                                      (utf8proc_option_t)(UTF8PROC_STABLE | UTF8PROC_DECOMPOSE |
                                                          UTF8PROC_STRIPMARK));
    if (n < 0 || !out) {
        free(out);
        return strdup(s);
    }
    char *r = (char *)malloc((size_t)n + 1);
    if (!r) {
        free(out);
        return NULL;
    }
    memcpy(r, out, (size_t)n);
    r[n] = '\0';
    free(out);
    return r;
}

static int fr_equal_ignore_case(const char *a, const char *b) {
    if (!a || !b) return a == b;
    char *la = ll_utf8_tolower(a);
    char *lb = ll_utf8_tolower(b);
    int eq = la && lb && strcmp(la, lb) == 0;
    free(la);
    free(lb);
    return eq;
}

static int fr_str_in_list(const char *const *list, size_t n, const char *s) {
    if (!s) return 0;
    for (size_t i = 0; i < n; i++)
        if (strcmp(list[i], s) == 0) return 1;
    return 0;
}

static void fr_strvec_insert(ll_strvec *v, size_t idx, const char *s) {
    if (idx > v->n) idx = v->n;
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 16;
        char **ni = (char **)realloc(v->items, nc * sizeof(char *));
        if (!ni) return;
        v->items = ni;
        v->cap = nc;
    }
    memmove(&v->items[idx + 1], &v->items[idx], (v->n - idx) * sizeof(char *));
    v->items[idx] = strdup(s ? s : "");
    if (v->items[idx]) v->n++;
}

/* ------------------------------------------------------------------ */
/* Regexes used by getAdditionalTopSuggestions                         */
/* ------------------------------------------------------------------ */

typedef struct {
    pcre2_code *apos_verbs, *apos_verbs_m, *apos_verbs_c, *apos_nom_sing, *apos_nom_plural,
        *apos_verbs_inf, *hyphen_on, *hyphen_je, *hyphen_tu, *hyphen_nous, *hyphen_vous,
        *hyphen_ils, *imperative;
    pcre2_code *verb_indsubj, *verb_imp, *verb_inf, *verb_indsubj_m, *verb_indsubj_c,
        *nom_sing, *nom_plural, *verb_1s, *verb_2s, *verb_3s, *verb_1p, *verb_2p, *verb_3p;
} fr_spell_re;

static fr_spell_re SR;
static once_flag SR_ONCE = ONCE_FLAG_INIT;

static pcre2_code *fr_sp_compile(const char *pat, int caseless) {
    size_t n = strlen(pat);
    char *wrapped = (char *)malloc(n + 16);
    if (!wrapped) return NULL;
    sprintf(wrapped, "\\A(?:%s)\\z", pat);
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    uint32_t opts = PCRE2_UTF | PCRE2_UCP;
    if (caseless) opts |= PCRE2_CASELESS;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)wrapped, PCRE2_ZERO_TERMINATED, opts, &errcode,
                                     &erroff, NULL);
    free(wrapped);
    if (code) pcre2_jit_compile(code, PCRE2_JIT_COMPLETE);
    return code;
}

static void fr_sp_re_init(void) {
    SR.apos_verbs = fr_sp_compile("^([lnts])(h?[aeiouàéèíòóú].*[^è])$", 1);
    SR.apos_verbs_m = fr_sp_compile("^(m)(h?[aeiouàéèíòóú].*[^è])$", 1);
    SR.apos_verbs_c = fr_sp_compile("^(c)([eiéèê].*)$", 1);
    SR.apos_verbs_inf = fr_sp_compile("^([lntsmd]|nous|vous)(h?[aeiouàéèíòóú].*[^è])$", 1);
    SR.apos_nom_sing = fr_sp_compile("^([ld])(h?[aeiouàéèíòóú]...+)$", 1);
    SR.apos_nom_plural = fr_sp_compile("^(d)(h?[aeiouàéèíòóú].+)$", 1);
    SR.imperative = fr_sp_compile(
        "^([\\p{L}]+)[’']?(moi|toi|le|la|lui|nous|vous|les|leur|y|en)$", 1);
    SR.hyphen_je = fr_sp_compile("^([\\p{L}]+[^e])[’']?(je)$", 1);
    SR.hyphen_tu = fr_sp_compile("^([\\p{L}]+)[’']?(tu)$", 1);
    SR.hyphen_on = fr_sp_compile("^([\\p{L}]+[^aeiou])[’']?(il|elle|ce|on)$", 1);
    SR.hyphen_nous = fr_sp_compile("^([\\p{L}]+)[’']?(nous)$", 1);
    SR.hyphen_vous = fr_sp_compile("^([\\p{L}]+)[’']?(vous)$", 1);
    SR.hyphen_ils = fr_sp_compile("^([\\p{L}]+)[’']?(ils|elles)$", 1);
    SR.verb_indsubj = fr_sp_compile("V .*(ind|sub).*", 0);
    SR.verb_imp = fr_sp_compile("V.* imp .*", 0);
    SR.verb_inf = fr_sp_compile("V.* inf", 0);
    SR.verb_indsubj_m = fr_sp_compile("V .* [123] s|V .* [23] p", 0);
    SR.verb_indsubj_c = fr_sp_compile("V .* 3 s", 0);
    SR.nom_sing = fr_sp_compile("[NJZ] .* (s|sp)|V .inf|V .*ppa.* s", 0);
    SR.nom_plural = fr_sp_compile("[NJZ] .* (p|sp)|V .*ppa.* p", 0);
    SR.verb_1s = fr_sp_compile("V .*(ind).* 1 s", 0);
    SR.verb_2s = fr_sp_compile("V .*(ind).* 2 s", 0);
    SR.verb_3s = fr_sp_compile("V .*(ind).* 3 s", 0);
    SR.verb_1p = fr_sp_compile("V .*(ind).* 1 p", 0);
    SR.verb_2p = fr_sp_compile("V .*(ind).* 2 p", 0);
    SR.verb_3p = fr_sp_compile("V .*(ind).* 3 p", 0);
}

static int fr_pcre_full(pcre2_code *re, const char *s) {
    if (!re || !s) return 0;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (!md) return 0;
    int rc = pcre2_match(re, (PCRE2_SPTR)s, strlen(s), 0, 0, md, NULL);
    pcre2_match_data_free(md);
    return rc >= 0;
}

static int fr_match_postag_re(ll_language *lang, const char *word, pcre2_code *re) {
    if (!re) return 0;
    ll_reading *rs = NULL;
    size_t n = 0;
    if (ll_french_tag_word(lang, word, &rs, &n) != 0) return 0;
    int ok = 0;
    for (size_t i = 0; i < n; i++) {
        const char *pos = (rs[i].pos && *rs[i].pos) ? rs[i].pos : "UNKNOWN";
        if (fr_pcre_full(re, pos)) {
            ok = 1;
            break;
        }
    }
    ll_readings_free(rs, n);
    return ok;
}

static int fr_find_suggestion(ll_language *lang, const char *word, pcre2_code *word_re,
                              pcre2_code *postag_re, int suggestion_position,
                              const char *separator, int recursive, ll_strvec *out) {
    if (!word || !word_re || !postag_re) return 0;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(word_re, NULL);
    if (!md) return 0;
    int rc = pcre2_match(word_re, (PCRE2_SPTR)word, strlen(word), 0, 0, md, NULL);
    if (rc < 0) {
        pcre2_match_data_free(md);
        return 0;
    }
    PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
    int ngroups = rc;
    char *new_sugg = NULL;
    int g = suggestion_position;
    if (g >= 0 && g < ngroups && ov[2 * g] != PCRE2_UNSET && ov[2 * g + 1] != PCRE2_UNSET)
        new_sugg = strndup(word + ov[2 * g], (size_t)(ov[2 * g + 1] - ov[2 * g]));
    if (!new_sugg) new_sugg = strdup("");
    if (fr_match_postag_re(lang, new_sugg, postag_re)) {
        char *g1 = NULL, *g2 = NULL;
        if (1 < ngroups && ov[2] != PCRE2_UNSET && ov[3] != PCRE2_UNSET)
            g1 = strndup(word + ov[2], (size_t)(ov[3] - ov[2]));
        if (2 < ngroups && ov[4] != PCRE2_UNSET && ov[5] != PCRE2_UNSET)
            g2 = strndup(word + ov[4], (size_t)(ov[5] - ov[4]));
        if (g1 && g2) {
            size_t l = strlen(g1) + strlen(separator) + strlen(g2) + 1;
            char *s = (char *)malloc(l);
            if (s) {
                snprintf(s, l, "%s%s%s", g1, separator, g2);
                ll_strvec_push_owned(out, s);
            }
        }
        free(g1);
        free(g2);
        free(new_sugg);
        pcre2_match_data_free(md);
        return out->n > 0;
    }
    if (recursive) {
        ll_weighted_vec wv = {0};
        ll_speller_get_suggestions(lang->speller, new_sugg, 1, &wv);
        ll_strvec more = {0};
        for (size_t i = 0; i < wv.n; i++) ll_strvec_push(&more, wv.items[i].word);
        ll_weighted_vec_free(&wv);
        char *g1 = NULL, *g2 = NULL;
        if (1 < ngroups && ov[2] != PCRE2_UNSET && ov[3] != PCRE2_UNSET)
            g1 = strndup(word + ov[2], (size_t)(ov[3] - ov[2]));
        if (2 < ngroups && ov[4] != PCRE2_UNSET && ov[5] != PCRE2_UNSET)
            g2 = strndup(word + ov[4], (size_t)(ov[5] - ov[4]));
        pcre2_match_data_free(md);
        md = NULL;
        if (g1 && g2) {
            for (size_t i = 0; i < more.n; i++) {
                const char *mw = more.items[i];
                size_t need;
                char *new_word;
                if (suggestion_position == 1) {
                    need = strlen(mw) + strlen(g2) + 1;
                    new_word = (char *)malloc(need);
                    if (new_word) snprintf(new_word, need, "%s%s", mw, g2);
                } else {
                    need = strlen(g1) + strlen(mw) + 1;
                    new_word = (char *)malloc(need);
                    if (new_word) snprintf(new_word, need, "%s%s", g1, mw);
                }
                if (new_word) {
                    fr_find_suggestion(lang, new_word, word_re, postag_re, suggestion_position,
                                       separator, 0, out);
                    free(new_word);
                }
                if (i >= 6) break;
            }
        }
        free(g1);
        free(g2);
        ll_strvec_free(&more);
    }
    if (md) pcre2_match_data_free(md);
    free(new_sugg);
    return out->n > 0;
}

/* StringTools.splitCamelCase */
static void fr_split_camel_case(const char *input, ll_strvec *parts) {
    if (!input) return;
    if (ll_is_all_uppercase(input)) {
        ll_strvec_push(parts, input);
        return;
    }
    size_t cap = strlen(input) * 4 + 16, rlen = 0, wlen = 0;
    char *result = (char *)malloc(cap);
    char *word = (char *)malloc(strlen(input) * 4 + 8);
    if (!result || !word) {
        free(result);
        free(word);
        return;
    }
    result[0] = '\0';
    word[0] = '\0';
    int previous_upper = 0;
    const char *p = input;
    while (*p) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        if (ll_utf8_is_upper(cp)) {
            if (!previous_upper) {
                memcpy(result + rlen, word, wlen);
                rlen += wlen;
                result[rlen++] = ' ';
                wlen = 0;
            }
            previous_upper = 1;
        } else {
            previous_upper = 0;
        }
        if (rlen + wlen + k + 2 > cap) {
            cap = (rlen + wlen + k + 2) * 2;
            char *nr = (char *)realloc(result, cap);
            if (nr) result = nr;
        }
        memcpy(word + wlen, p, k);
        wlen += k;
        p += k;
    }
    memcpy(result + rlen, word, wlen);
    rlen += wlen;
    result[rlen] = '\0';
    free(word);
    /* Java result.toString().trim().split(" ") */
    size_t a = 0, b = rlen;
    while (a < b && (unsigned char)result[a] <= ' ') a++;
    while (b > a && (unsigned char)result[b - 1] <= ' ') b--;
    if (a == b) {
        ll_strvec_push(parts, "");
        free(result);
        return;
    }
    size_t start = a;
    for (size_t i = a; i <= b; i++) {
        if (i == b || result[i] == ' ') {
            /* drop trailing empty parts like String.split(" ") */
            if (i == b && i == start) break;
            char *part = strndup(result + start, i - start);
            if (part) ll_strvec_push_owned(parts, part);
            start = i + 1;
        }
    }
    free(result);
}

static void fr_split_digits_at_end(const char *input, char **first, char **second) {
    *first = strdup(input ? input : "");
    *second = NULL;
    if (!input || !*input) return;
    /* find cut at last non-digit codepoint */
    size_t cut = strlen(input);
    int found_digit = 0;
    while (cut > 0) {
        size_t prev = cut - 1;
        while (prev > 0 && ((unsigned char)input[prev] & 0xC0) == 0x80) prev--;
        uint32_t cp = 0;
        ll_utf8_decode(input + prev, &cp);
        if (!ll_utf8_is_digit(cp)) break;
        found_digit = 1;
        cut = prev;
    }
    if (found_digit && cut > 0) {
        free(*first);
        *first = strndup(input, cut);
        *second = strdup(input + cut);
    }
}

static int fr_additional_top_suggestions(ll_language *lang, const char *word, ll_strvec *out) {
    if (!lang || !word || !*word || !out) return 0;
    call_once(&SR_ONCE, fr_sp_re_init);
    if (strcmp(word, "voulai") == 0) {
        ll_strvec_push(out, "voulais");
        ll_strvec_push(out, "voulait");
        return 0;
    }
    static const char *const units2[][2] = {
        {"mm2", "mm\xC2\xB2"}, {"cm2", "cm\xC2\xB2"}, {"dm2", "dm\xC2\xB2"},
        {"m2", "m\xC2\xB2"}, {"km2", "km\xC2\xB2"}, {"mm3", "mm\xC2\xB3"},
        {"cm3", "cm\xC2\xB3"}, {"dm3", "dm\xC2\xB3"}, {"m3", "m\xC2\xB3"},
        {"km3", "km\xC2\xB3"},
    };
    for (size_t i = 0; i < sizeof(units2) / sizeof(units2[0]); i++) {
        if (fr_equal_ignore_case(word, units2[i][0])) {
            ll_strvec_push(out, units2[i][1]);
            return 0;
        }
    }
    ll_strvec camel = {0};
    fr_split_camel_case(word, &camel);
    if (camel.n > 1 && ll_utf8_len(camel.items[0]) > 1) {
        int ok = 1;
        for (size_t i = 0; i < camel.n; i++) {
            if (ll_speller_is_misspelled(lang->speller, camel.items[i])) {
                ok = 0;
                break;
            }
        }
        if (ok) {
            size_t total = 1;
            for (size_t i = 0; i < camel.n; i++) total += strlen(camel.items[i]) + 1;
            char *joined = (char *)malloc(total);
            if (joined) {
                joined[0] = '\0';
                for (size_t i = 0; i < camel.n; i++) {
                    if (i) strcat(joined, " ");
                    strcat(joined, camel.items[i]);
                }
                ll_strvec_push_owned(out, joined);
            }
            ll_strvec_free(&camel);
            return 0;
        }
    }
    ll_strvec_free(&camel);
    char *nd = NULL, *dp = NULL;
    fr_split_digits_at_end(word, &nd, &dp);
    if (nd && dp) {
        static const char *const split_digits[] = {"et", "ou", "de", "en", "à", "aux", "des"};
        char *ndlo = ll_utf8_tolower(nd);
        int ok_tag = ll_french_tag_is_tagged(lang, nd);
        int ok_len = ll_utf8_len(nd) > 2 || (ndlo && fr_str_in_list(split_digits, 7, ndlo));
        if (ok_tag && ok_len) {
            size_t total = strlen(nd) + strlen(dp) + 2;
            char *joined = (char *)malloc(total);
            if (joined) {
                snprintf(joined, total, "%s %s", nd, dp);
                ll_strvec_push_owned(out, joined);
            }
        }
        free(ndlo);
        free(nd);
        free(dp);
        return 0;
    }
    free(nd);
    free(dp);
    ll_strvec new_sugg = {0};
    fr_find_suggestion(lang, word, SR.apos_verbs, SR.verb_indsubj, 2, "'", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.apos_verbs_m, SR.verb_indsubj_m, 2, "'", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.apos_verbs_c, SR.verb_indsubj_c, 2, "'", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.apos_verbs_inf, SR.verb_inf, 2, "'", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.apos_nom_sing, SR.nom_sing, 2, "'", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.apos_nom_plural, SR.nom_plural, 2, "'", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.imperative, SR.verb_imp, 1, "-", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.hyphen_je, SR.verb_1s, 1, "-", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.hyphen_tu, SR.verb_2s, 1, "-", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.hyphen_on, SR.verb_3s, 1, "-", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.hyphen_nous, SR.verb_1p, 1, "-", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.hyphen_vous, SR.verb_2p, 1, "-", 1, &new_sugg);
    fr_find_suggestion(lang, word, SR.hyphen_ils, SR.verb_3p, 1, "-", 1, &new_sugg);
    for (size_t i = 0; i < new_sugg.n; i++) ll_strvec_push(out, new_sugg.items[i]);
    ll_strvec_free(&new_sugg);
    return 0;
}

/* ------------------------------------------------------------------ */
/* orderSuggestions                                                    */
/* ------------------------------------------------------------------ */

static int fr_split_spaces_java(const char *s, ll_strvec *parts) {
    size_t len = strlen(s);
    if (len == 0) {
        ll_strvec_push(parts, "");
        return 0;
    }
    size_t start = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i == len || s[i] == ' ') {
            char *p = strndup(s + start, i - start);
            if (p) {
                if (i == len && i == start && parts->n > 0) {
                    free(p); /* drop trailing empty */
                } else {
                    ll_strvec_push_owned(parts, p);
                }
            }
            start = i + 1;
        }
    }
    /* Remove trailing empty parts (Java split drops them) */
    while (parts->n > 0 && parts->items[parts->n - 1][0] == '\0') {
        free(parts->items[parts->n - 1]);
        parts->n--;
    }
    if (parts->n == 0) ll_strvec_push(parts, "");
    return 0;
}

static char *fr_strip_apostrophe_hyphen(const char *s) {
    size_t len = strlen(s);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len; i++)
        if (s[i] != '\'' && s[i] != '-') out[o++] = s[i];
    out[o] = '\0';
    return out;
}

static int fr_order_suggestions(ll_language *lang, ll_strvec *suggestions, const char *word) {
    (void)lang;
    static const char *const prefix_with_ws[] = {
        "agro", "anti", "archi", "auto", "aéro", "cardio", "co", "cyber", "demi", "ex",
        "extra", "géo", "hospitalo", "hydro", "hyper", "hypo", "infra", "inter", "macro",
        "mega", "meta", "mi", "micro", "mini", "mono", "multi", "musculo", "méga", "méta",
        "néo", "omni", "pan", "para", "pluri", "poly", "post", "prim", "pro", "proto", "pré",
        "pseudo", "psycho", "péri", "re", "retro", "ré", "semi", "simili", "socio", "super",
        "supra", "sus", "trans", "tri", "télé", "ultra", "uni", "vice", "éco"
    };
    static const char *const token_at_start[] = {
        "non", "en", "a", "le", "la", "les", "pour", "de", "du", "des", "un", "une", "mon",
        "ma", "mes", "ton", "ta", "tes", "son", "sa", "ses", "leur", "leurs", "ce", "cet"
    };
    static const char *const exc_egrave[] = {"burkinabè", "koinè", "épistémè"};
    char *word_nd = fr_remove_diacritics(word ? word : "");
    ll_strvec neu = {0};
    if (!suggestions) {
        free(word_nd);
        return 0;
    }
    for (size_t i = 0; i < suggestions->n; i++) {
        const char *orig = suggestions->items[i];
        char *lower = ll_utf8_tolower(orig);
        if (!lower) continue;
        ll_strvec parts = {0};
        fr_split_spaces_java(lower, &parts);
        const char *p0 = parts.n > 0 ? parts.items[0] : "";
        const char *p1 = parts.n > 1 ? parts.items[1] : NULL;
        int skip = 0;
        if (parts.n == 2 && fr_str_in_list(prefix_with_ws,
                                           sizeof(prefix_with_ws) / sizeof(prefix_with_ws[0]), p0))
            skip = 1;
        if (ll_utf8_len(p0) == 1 && strcmp(p0, "a") != 0 && strcmp(p0, "à") != 0 &&
            strcmp(p0, "y") != 0)
            skip = 1;
        size_t ll = strlen(lower);
        if (ll >= 2 && (unsigned char)lower[ll - 2] == 0xC3 && (unsigned char)lower[ll - 1] == 0xA8 &&
            !fr_str_in_list(exc_egrave, 3, lower))
            skip = 1;
        if (skip) {
            ll_strvec_free(&parts);
            free(lower);
            continue;
        }
        size_t pos_new = 0;
        while (neu.n > pos_new) {
            char *nd = fr_remove_diacritics(neu.items[pos_new]);
            int eq = nd && fr_equal_ignore_case(nd, word_nd);
            free(nd);
            if (!eq) break;
            pos_new++;
        }
        if (parts.n == 2 && fr_str_in_list(token_at_start,
                                           sizeof(token_at_start) / sizeof(token_at_start[0]), p0) &&
            ll_utf8_len(p1) > 1) {
            fr_strvec_insert(&neu, pos_new, orig);
            ll_strvec_free(&parts);
            free(lower);
            continue;
        }
        char *sugg_nd = fr_remove_diacritics(orig);
        if (sugg_nd && fr_equal_ignore_case(word_nd, sugg_nd)) {
            fr_strvec_insert(&neu, pos_new, orig);
            free(sugg_nd);
            ll_strvec_free(&parts);
            free(lower);
            continue;
        }
        free(sugg_nd);
        char *clean = fr_strip_apostrophe_hyphen(orig);
        if (i > 1 && suggestions->n > 2 && clean && fr_equal_ignore_case(clean, word)) {
            if (pos_new == 0) pos_new = 1;
            fr_strvec_insert(&neu, pos_new, orig);
            free(clean);
            ll_strvec_free(&parts);
            free(lower);
            continue;
        }
        free(clean);
        fr_strvec_insert(&neu, neu.n, orig);
        ll_strvec_free(&parts);
        free(lower);
    }
    free(word_nd);
    ll_strvec_free(suggestions);
    *suggestions = neu;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Speller module hooks                                                */
/* ------------------------------------------------------------------ */

/* Emulates MorfologikFrenchSpellerRule.match() on a synthetic one-token
 * sentence: returns the first match's suggestions. */
int ll_french_spelling_word_suggestions(ll_language *lang, const char *word, ll_strvec *out) {
    if (!lang || !lang->spelling || !word || !out) return 0;
    ll_token tok;
    memset(&tok, 0, sizeof(tok));
    tok.no_real_pos = 1;
    tok.has_tagged = -1;
    tok.text = strdup(word);
    if (!tok.text) return -1;
    tok.start = 0;
    tok.end = strlen(word);
    size_t cap = 0;
    ll_readings_push(&tok.readings, &tok.n_readings, &cap, word, NULL, NULL);
    tok.cap_readings = cap;
    ll_rule_match_vec rms = {0};
    ll_spelling_match_sentence(lang, &tok, 1, word, &rms);
    if (rms.n > 0) {
        for (size_t i = 0; i < rms.items[0].n_suggestions; i++)
            ll_strvec_push(out, rms.items[0].suggestions[i]);
    }
    ll_rule_match_vec_free(&rms);
    ll_token_free(&tok);
    return 0;
}

static const ll_spelling_hooks french_spelling_hooks = {
    .ignore_tagged_words = 1,
    .ignore_words_with_length = 0,
    .check_compound = 0,
    .prepare_line = ll_french_prepare_line,
    .order_suggestions = fr_order_suggestions,
    .additional_top_suggestions = fr_additional_top_suggestions,
    .filter_suggestions = NULL,
    .filter_no_suggest = NULL,
};

static char *fr_path_join(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

int ll_french_spelling_init(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    if (!lang || !data_dir) return 0;
    if (ll_spelling_init(lang, &french_spelling_hooks, "FR_SPELLING_RULE",
                         "Faute de frappe possible", "Faute de frappe possible trouvée.",
                         "Faute de frappe", err, errsz) != 0)
        return -1;
    if (lang->spelling)
        lang->spelling->rule.category_name =
            ll_arena_strdup(&lang->arena, "Faute de frappe possible");
    const char *plain[] = {"hunspell/spelling.txt", "hunspell/spelling_custom.txt",
                           "spelling_global.txt"};
    for (size_t i = 0; i < sizeof(plain) / sizeof(plain[0]); i++) {
        char *p = fr_path_join(data_dir, plain[i]);
        if (p) {
            if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) {
                free(p);
                return -1;
            }
            free(p);
        }
    }
    char *p = fr_path_join(data_dir, "hunspell/ignore.txt");
    if (p) {
        if (ll_spelling_add_ignore_file(lang, p, err, errsz) != 0) {
            free(p);
            return -1;
        }
        free(p);
    }
    p = fr_path_join(data_dir, "hunspell/prohibit.txt");
    if (p) {
        if (ll_spelling_add_prohibit_file(lang, p, err, errsz) != 0) {
            free(p);
            return -1;
        }
        free(p);
    }
    p = fr_path_join(data_dir, "hunspell/prohibit_custom.txt");
    if (p) {
        if (ll_spelling_add_prohibit_file(lang, p, err, errsz) != 0) {
            free(p);
            return -1;
        }
        free(p);
    }
    return 0;
}
