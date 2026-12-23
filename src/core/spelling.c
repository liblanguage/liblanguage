#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utf8proc.h>

/* Port of LanguageTool's SpellingCheckRule / MorfologikSpellerRule rule
 * layer.  The dictionary and suggestion search live in speller.c. */

static int strvec_has(const ll_strvec *v, const char *s) {
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], s) == 0) return 1;
    return 0;
}

static int map_has(const ll_strmap *m, const char *s) {
    return m && m->cap > 0 && ll_strmap_get(m, s) != NULL;
}

static void map_put_sentinel(ll_strmap *m, const char *s) {
    if (!s || !*s) return;
    ll_strmap_put(m, s, (void *)1, NULL);
}

static int spelling_is_latin_letter(uint32_t cp) {
    if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return 1;
    if (cp >= 0x00C0 && cp <= 0x024F) return 1;
    if (cp >= 0x1E00 && cp <= 0x1EFF) return 1;
    if (cp >= 0x2C60 && cp <= 0x2C7F) return 1;
    if (cp >= 0xA720 && cp <= 0xA7FF) return 1;
    return 0;
}

static int spelling_has_latin_letter(const char *s) {
    if (!s) return 0;
    while (*s) {
        uint32_t cp;
        size_t n = ll_utf8_decode(s, &cp);
        if (n == 0) break;
        if (spelling_is_latin_letter(cp)) return 1;
        s += n;
    }
    return 0;
}

static int spelling_is_punctuation_mark(const char *s) {
    if (!s || !*s) return 0;
    while (*s) {
        uint32_t cp;
        size_t n = ll_utf8_decode(s, &cp);
        if (n == 0) break;
        if (cp != '\'') {
            utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
            if (!(cat >= UTF8PROC_CATEGORY_PC && cat <= UTF8PROC_CATEGORY_PO)) return 0;
        }
        s += n;
    }
    return 1;
}

static int spelling_is_url(const char *s) {
    if (!s || !*s) return 0;
    static const char *protocols[] = {
        "http", "https", "ws", "wss", "ftp", "ftps", "sftp", "file", "mailto",
        "tel", "sms", "git", "ssh", "data", "magnet", "smb", "slack", "spotify"
    };
    for (size_t i = 0; i < sizeof(protocols) / sizeof(protocols[0]); i++) {
        size_t pl = strlen(protocols[i]);
        if (strncmp(s, protocols[i], pl) == 0 && strncmp(s + pl, "://", 3) == 0) return 1;
    }
    if (strncmp(s, "www.", 4) == 0) return 1;
    /* NO_PROTOCOL_URL: (label.)?label.label/path */
    const char *slash = strchr(s, '/');
    if (!slash) return 0;
    size_t hostlen = (size_t)(slash - s);
    if (hostlen == 0) return 0;
    int dots = 0;
    for (size_t i = 0; i < hostlen; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '.') { dots++; continue; }
        if (!(isalnum(c) || c == '-')) return 0;
    }
    return dots >= 1;
}

static int spelling_is_email(const char *s) {
    if (!s || !*s) return 0;
    const char *at = strchr(s, '@');
    if (!at || at == s) return 0;
    if (strchr(at + 1, '@')) return 0;
    /* local part: letters, digits, dot and common mail characters */
    for (const char *p = s; p < at; p++) {
        unsigned char c = (unsigned char)*p;
        if (!(isalnum(c) || strchr(".!#$%&'*+/=?^_`{|}~-", c))) return 0;
    }
    const char *dom = at + 1;
    if (!*dom) return 0;
    int dot = 0;
    for (const char *p = dom; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '.') { dot = 1; continue; }
        if (!(isalnum(c) || c == '-')) return 0;
    }
    if (!dot) return 0;
    const char *lastdot = strrchr(dom, '.');
    if (!lastdot || strlen(lastdot + 1) < 2) return 0;
    for (const char *p = lastdot + 1; *p; p++)
        if (!isalpha((unsigned char)*p)) return 0;
    return 1;
}

int ll_spelling_is_url_or_email(const char *token) {
    return spelling_is_url(token) || spelling_is_email(token);
}

static int spelling_token_tagged(const ll_token *tok) {
    if (tok->empty_tag) return 1;
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (!p || !*p) continue;
        if (strcmp(p, "SENT_END") == 0 || strcmp(p, "PARA_END") == 0 || strcmp(p, "SENT_START") == 0)
            continue;
        return 1;
    }
    return 0;
}

static int spelling_prohibited(const ll_spelling_rule *sr, const char *word) {
    return word && map_has(&sr->prohibit_words, word);
}

static int spelling_in_ignored_set(const ll_spelling_rule *sr, const char *word) {
    return word && map_has(&sr->ignore_words, word);
}

static int spelling_ignored_nocase(const ll_spelling_rule *sr, const char *word) {
    if (!word) return 0;
    if (spelling_in_ignored_set(sr, word)) return 1;
    if (!ll_is_mixed_case_word(word)) {
        char *lower = ll_utf8_tolower(word);
        if (lower) {
            int ok = spelling_in_ignored_set(sr, lower);
            free(lower);
            if (ok) return 1;
        }
    }
    if (sr->hooks && sr->hooks->ignore_words_with_length > 0 &&
        (int)ll_utf8_len(word) <= sr->hooks->ignore_words_with_length)
        return 1;
    return 0;
}

static int spelling_ignore_word(const ll_spelling_rule *sr, const char *word) {
    if (!word || !*word) return 1;
    if (ll_utf8_len(word) > 200) return 1;
    if (!spelling_has_latin_letter(word)) return 1;
    size_t len = strlen(word);
    if (len > 1 && word[len - 1] == '.' && !spelling_in_ignored_set(sr, word)) {
        char *trimmed = strndup(word, len - 1);
        if (trimmed) {
            int ok = spelling_ignored_nocase(sr, trimmed);
            free(trimmed);
            return ok;
        }
    }
    return spelling_ignored_nocase(sr, word);
}

static int spelling_can_ignore(const ll_spelling_rule *sr, ll_token *tokens, size_t n_tokens,
                               size_t idx, const ll_token *token) {
    (void)tokens;
    (void)n_tokens;
    (void)idx;
    if (token->sent_start) return 1;
    if (token->immunized) return 1;
    if (token->ignore_spelling) return 1;
    if (spelling_is_url(token->text) || spelling_is_email(token->text)) return 1;
    if (sr->hooks && sr->hooks->ignore_tagged_words &&
        spelling_token_tagged(token) && !spelling_prohibited(sr, token->text))
        return 1;
    if (spelling_ignore_word(sr, token->text)) return 1;
    return 0;
}

static int spelling_is_misspelled_word(const ll_spelling_rule *sr, const char *word) {
    const ll_speller *sp = sr->lang->speller;
    if (!sp || !word || !*word) return 0;
    if (ll_speller_is_misspelled(sp, word)) {
        if (sr->hooks && sr->hooks->check_compound && strchr(word, '-')) {
            char *copy = strdup(word);
            if (!copy) return 1;
            int any_bad = 0;
            char *save = NULL;
            for (char *part = strtok_r(copy, "-", &save); part; part = strtok_r(NULL, "-", &save)) {
                if (ll_speller_is_misspelled(sp, part)) {
                    any_bad = 1;
                    break;
                }
            }
            free(copy);
            if (!any_bad) return 0;
        }
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Suggestion filtering and ordering                                  */
/* ------------------------------------------------------------------ */

static int spelling_is_proper_noun(ll_language *lang, const char *word) {
    if (!lang || !word || !*word) return 0;
    ll_reading *rs = NULL;
    size_t rn = 0;
    if (lang->ops && lang->ops->tag_word)
        lang->ops->tag_word(lang, word, &rs, &rn);
    else
        ll_tagger_tag_word(&lang->tagger, word, &rs, &rn);
    int ok = 0;
    for (size_t i = 0; i < rn; i++) {
        if (rs[i].pos && strcmp(rs[i].pos, "NNP") == 0) { ok = 1; break; }
    }
    ll_readings_free(rs, rn);
    return ok;
}

static void spelling_filter_suggestions(ll_spelling_rule *sr, ll_strvec *suggestions) {
    ll_strvec filtered = {0};
    for (size_t i = 0; i < suggestions->n; i++) {
        const char *s = suggestions->items[i];
        if (spelling_prohibited(sr, s)) continue;
        size_t len = strlen(s);
        if (len > 3 && strcmp(s + len - 2, " s") == 0) {
            char *base = strndup(s, len - 2);
            if (base && spelling_is_proper_noun(sr->lang, base)) {
                size_t bl = strlen(base);
                char *poss = (char *)malloc(bl + 3);
                if (poss) {
                    memcpy(poss, base, bl);
                    memcpy(poss + bl, "'s", 3);
                    ll_strvec_push(&filtered, base);
                    ll_strvec_push(&filtered, poss);
                    free(poss);
                } else {
                    ll_strvec_push(&filtered, base);
                }
                free(base);
                continue;
            }
            free(base);
        }
        ll_strvec_push(&filtered, s);
    }
    ll_strvec_free(suggestions);
    *suggestions = filtered;
    /* deduplicate preserving order */
    ll_strvec dedup = {0};
    for (size_t i = 0; i < suggestions->n; i++) {
        if (!strvec_has(&dedup, suggestions->items[i]))
            ll_strvec_push(&dedup, suggestions->items[i]);
    }
    ll_strvec_free(suggestions);
    *suggestions = dedup;
    if (sr->hooks && sr->hooks->filter_no_suggest)
        sr->hooks->filter_no_suggest(sr->lang, suggestions);
    if (sr->hooks && sr->hooks->filter_suggestions)
        sr->hooks->filter_suggestions(sr->lang, suggestions);
}

static int spelling_case_insensitive_equal(const char *a, const char *b) {
    char *la = ll_utf8_tolower(a);
    char *lb = ll_utf8_tolower(b);
    int eq = la && lb && strcmp(la, lb) == 0;
    free(la);
    free(lb);
    return eq;
}

/* Up to the first one that is much worse than the one before it. */
static void spelling_add_weighted(ll_strvec *out, const ll_weighted_vec *wv, int max_diff) {
    int previous = -1;
    for (size_t i = 0; i < wv->n; i++) {
        if (max_diff > 0 && previous > 0 && wv->items[i].weight - previous > max_diff) break;
        ll_strvec_push(out, wv->items[i].word);
        previous = wv->items[i].weight;
    }
}

static void spelling_calc_suggestions(ll_spelling_rule *sr, const char *word, ll_strvec *out) {
    const ll_speller *sp = sr->lang->speller;
    int max_diff = sr->hooks ? sr->hooks->max_weight_diff : 0;
    if (sr->hooks && sr->hooks->only_suggestions) {
        ll_strvec only = {0};
        if (sr->hooks->only_suggestions(sr->lang, word, &only) && only.n > 0) {
            for (size_t i = 0; i < only.n; i++) ll_strvec_push(out, only.items[i]);
            ll_strvec_free(&only);
            return;
        }
        ll_strvec_free(&only);
    }
    ll_strvec defaults = {0};
    ll_weighted_vec w1 = {0};
    ll_speller_get_suggestions(sp, word, 1, &w1);
    spelling_add_weighted(&defaults, &w1, max_diff);
    ll_weighted_vec_free(&w1);
    int only_case_differs = 0;
    if (defaults.n > 0 && spelling_case_insensitive_equal(word, defaults.items[0]))
        only_case_differs = 1;
    size_t wlen = ll_utf8_len(word);
    if (wlen >= 3 && (only_case_differs || defaults.n == 0)) {
        ll_weighted_vec w2 = {0};
        ll_speller_get_suggestions(sp, word, 2, &w2);
        spelling_add_weighted(&defaults, &w2, max_diff);
        ll_weighted_vec_free(&w2);
        if (wlen >= 5 && defaults.n == 0) {
            ll_weighted_vec w3 = {0};
            ll_speller_get_suggestions(sp, word, 3, &w3);
            spelling_add_weighted(&defaults, &w3, max_diff);
            ll_weighted_vec_free(&w3);
        }
    }
    ll_strvec top = {0};
    if (defaults.n == 0 && strchr(word, '-') && sr->hooks && sr->hooks->hyphen_suggestions)
        sr->hooks->hyphen_suggestions(sr->lang, word, &top);
    /* Base SpellingCheckRule.getAdditionalTopSuggestions */
    if (strcmp(word, "Languagetool") == 0 || strcmp(word, "languagetool") == 0) {
        if (!strvec_has(&defaults, "LanguageTool")) ll_strvec_push(&top, "LanguageTool");
    }
    if (strcmp(word, "Languagetooler") == 0 || strcmp(word, "languagetooler") == 0) {
        if (!strvec_has(&defaults, "LanguageTooler")) ll_strvec_push(&top, "LanguageTooler");
    }
    if (sr->hooks && sr->hooks->additional_top_suggestions) {
        ll_strvec extra = {0};
        sr->hooks->additional_top_suggestions(sr->lang, word, &extra);
        for (size_t i = 0; i < extra.n; i++) {
            if (!strvec_has(&top, extra.items[i])) ll_strvec_push(&top, extra.items[i]);
        }
        ll_strvec_free(&extra);
    }
    ll_strvec combined = {0};
    for (size_t i = 0; i < top.n; i++) ll_strvec_push(&combined, top.items[i]);
    for (size_t i = 0; i < defaults.n; i++) ll_strvec_push(&combined, defaults.items[i]);
    ll_strvec_free(&top);
    ll_strvec_free(&defaults);
    spelling_filter_suggestions(sr, &combined);
    if (sr->hooks && sr->hooks->order_suggestions)
        sr->hooks->order_suggestions(sr->lang, &combined, word);
    for (size_t i = 0; i < combined.n; i++) ll_strvec_push(out, combined.items[i]);
    if (sr->lang->regional) {
        ll_strvec more = {0};
        ll_hunspell_suggest(sr->lang->regional, word, &more);
        spelling_filter_suggestions(sr, &more);
        for (size_t i = 0; i < more.n; i++)
            if (!strvec_has(out, more.items[i])) ll_strvec_push(out, more.items[i]);
        ll_strvec_free(&more);
    }
    ll_strvec_free(&combined);
}

/* ------------------------------------------------------------------ */
/* Rule matching                                                      */
/* ------------------------------------------------------------------ */

static void spelling_match_free(ll_rule_match *rm) {
    if (!rm) return;
    free(rm->rule_id);
    free(rm->message);
    free(rm->short_message);
    for (size_t i = 0; i < rm->n_suggestions; i++) free(rm->suggestions[i]);
    free(rm->suggestions);
    memset(rm, 0, sizeof(*rm));
}

static ll_rule_match *spelling_match_new(ll_spelling_rule *sr, size_t from, size_t to) {
    ll_rule_match *rm = (ll_rule_match *)calloc(1, sizeof(ll_rule_match));
    if (!rm) return NULL;
    rm->rule = &sr->rule;
    rm->from = from;
    rm->to = to;
    rm->message = strdup(sr->message ? sr->message : "");
    rm->short_message = strdup(sr->short_message ? sr->short_message : "");
    return rm;
}

static int spelling_match_add_sugg(ll_rule_match *rm, const char *sugg) {
    char **ni = (char **)realloc(rm->suggestions, (rm->n_suggestions + 1) * sizeof(char *));
    if (!ni) return -1;
    rm->suggestions = ni;
    rm->suggestions[rm->n_suggestions] = strdup(sugg);
    if (!rm->suggestions[rm->n_suggestions]) return -1;
    rm->n_suggestions++;
    return 0;
}

static int spelling_vec_push(ll_rule_match_vec *v, ll_rule_match *rm) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 4;
        ll_rule_match *ni = (ll_rule_match *)realloc(v->items, nc * sizeof(ll_rule_match));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    v->items[v->n++] = *rm;
    memset(rm, 0, sizeof(*rm));
    return 0;
}

static void spelling_remove_last_if_from(ll_rule_match_vec *out, size_t from) {
    if (out->n == 0) return;
    ll_rule_match *last = &out->items[out->n - 1];
    if (last->from == from) {
        spelling_match_free(last);
        out->n--;
    }
}

static void spelling_capitalize_first_match_suggestions(ll_rule_match *rm) {
    if (!rm || rm->n_suggestions == 0) return;
    ll_strvec neu = {0};
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        const char *s = rm->suggestions[i];
        char *lo = ll_utf8_tolower(s);
        char *conv = NULL;
        if (lo && strcmp(lo, s) == 0) {
            conv = ll_utf8_upper_first(s);
        } else {
            conv = strdup(s);
        }
        free(lo);
        if (conv) {
            if (!strvec_has(&neu, conv)) ll_strvec_push_owned(&neu, conv);
            else free(conv);
        }
    }
    for (size_t i = 0; i < rm->n_suggestions; i++) free(rm->suggestions[i]);
    free(rm->suggestions);
    rm->suggestions = neu.items;
    rm->n_suggestions = neu.n;
    neu.items = NULL;
    neu.n = neu.cap = 0;
}

static int spelling_split_prefix(const char *word, size_t *prefix_len) {
    if (!word || !*word) return 0;
    uint32_t cp;
    size_t n = ll_utf8_decode(word, &cp);
    if (n == 0) return 0;
    utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
    if (cp == '-' || cp == '$' || cp == '%' || cp == '&' || cat == UTF8PROC_CATEGORY_CC ||
        cat == UTF8PROC_CATEGORY_CF || cat == UTF8PROC_CATEGORY_CO || cat == UTF8PROC_CATEGORY_CS)
        return 0;
    size_t i = 0;
    if (cp >= '0' && cp <= '9') {
        while (word[i]) {
            uint32_t c2;
            size_t k = ll_utf8_decode(word + i, &c2);
            if (k == 0) break;
            if (!((c2 >= '0' && c2 <= '9') || c2 == '.' || c2 == ',')) break;
            i += k;
        }
    } else if (!ll_utf8_is_letter(cp)) {
        while (word[i]) {
            uint32_t c2;
            size_t k = ll_utf8_decode(word + i, &c2);
            if (k == 0) break;
            if (ll_utf8_is_letter(c2)) break;
            i += k;
        }
    } else {
        return 0;
    }
    if (i == 0 || !word[i]) return 0;
    *prefix_len = i;
    return 1;
}

static size_t spelling_utf8_last_char_start(const char *s) {
    size_t len = strlen(s);
    if (len == 0) return 0;
    size_t p = len - 1;
    while (p > 0 && ((unsigned char)s[p] & 0xC0) == 0x80) p--;
    return p;
}

static int spelling_has_digit(const char *s) {
    if (!s) return 0;
    while (*s) {
        uint32_t cp;
        size_t n = ll_utf8_decode(s, &cp);
        if (n == 0) break;
        if (cp >= '0' && cp <= '9') return 1;
        s += n;
    }
    return 0;
}

static int spelling_get_freq(const ll_spelling_rule *sr, const char *word) {
    return ll_speller_get_frequency(sr->lang->speller, word);
}

static void spelling_collect_match(ll_spelling_rule *sr, const char *word,
                                      size_t start, size_t end, ll_token *tokens,
                                      size_t n_tokens, size_t idx,
                                      ll_rule_match_vec *out) {
    if (!spelling_is_misspelled_word(sr, word) && !spelling_prohibited(sr, word))
        return;
    if (out->n > 0 && out->items[out->n - 1].to > start) return;

    ll_rule_match *rm = NULL;
    char *before = strdup("");
    char *after = strdup("");
    if (!before || !after) { free(before); free(after); return; }

    /* Split/join with the previous word. */
    if (idx > 0 && tokens[idx].whitespace_before) {
        const char *prev_word = tokens[idx - 1].text;
        if (prev_word && *prev_word && !spelling_has_digit(prev_word) &&
            spelling_get_freq(sr, prev_word) < 21) {
            size_t prev_start = tokens[idx - 1].start;
            size_t pchar = spelling_utf8_last_char_start(prev_word);
            char *sugg1a = strndup(prev_word, pchar);
            char *sugg1b = (char *)malloc(strlen(prev_word + pchar) + strlen(word) + 1);
            if (sugg1a && sugg1b) {
                strcpy(sugg1b, prev_word + pchar);
                strcat(sugg1b, word);
                if (ll_utf8_len(sugg1a) > 1 && ll_utf8_len(sugg1b) > 2 &&
                    !spelling_is_misspelled_word(sr, sugg1a) &&
                    !spelling_is_misspelled_word(sr, sugg1b) &&
                    spelling_get_freq(sr, sugg1a) + spelling_get_freq(sr, sugg1b) >
                        spelling_get_freq(sr, prev_word)) {
                    spelling_remove_last_if_from(out, prev_start);
                    rm = spelling_match_new(sr, prev_start, end);
                    if (rm) {
                        char *comb = (char *)malloc(strlen(sugg1a) + strlen(sugg1b) + 2);
                        if (comb) {
                            sprintf(comb, "%s %s", sugg1a, sugg1b);
                            spelling_match_add_sugg(rm, comb);
                            free(comb);
                        }
                    }
                    free(before);
                    before = (char *)malloc(strlen(prev_word) + 2);
                    if (before) sprintf(before, "%s ", prev_word);
                }
            }
            free(sugg1a);
            free(sugg1b);
            /* Move first char of word to previous word. */
            size_t wchar = 0;
            if (word && *word) {
                uint32_t cp;
                wchar = ll_utf8_decode(word, &cp);
            }
            if (wchar > 0 && word[wchar]) {
                char *sugg2a = (char *)malloc(strlen(prev_word) + wchar + 1);
                char *sugg2b = strdup(word + wchar);
                if (sugg2a && sugg2b) {
                    strcpy(sugg2a, prev_word);
                    memcpy(sugg2a + strlen(prev_word), word, wchar);
                    sugg2a[strlen(prev_word) + wchar] = '\0';
                    if (ll_utf8_len(sugg2b) > 2 &&
                        !spelling_is_misspelled_word(sr, sugg2a) &&
                        !spelling_is_misspelled_word(sr, sugg2b)) {
                        if (rm == NULL) {
                            if (spelling_get_freq(sr, sugg2a) + spelling_get_freq(sr, sugg2b) >
                                spelling_get_freq(sr, prev_word)) {
                                spelling_remove_last_if_from(out, prev_start);
                                rm = spelling_match_new(sr, prev_start, end);
                                if (rm) {
                                    char *comb = (char *)malloc(strlen(sugg2a) + strlen(sugg2b) + 2);
                                    if (comb) {
                                        sprintf(comb, "%s %s", sugg2a, sugg2b);
                                        spelling_match_add_sugg(rm, comb);
                                        free(comb);
                                    }
                                }
                                free(before);
                                before = (char *)malloc(strlen(prev_word) + 2);
                                if (before) sprintf(before, "%s ", prev_word);
                            }
                        } else {
                            char *comb = (char *)malloc(strlen(sugg2a) + strlen(sugg2b) + 2);
                            if (comb) {
                                sprintf(comb, "%s %s", sugg2a, sugg2b);
                                spelling_match_add_sugg(rm, comb);
                                free(comb);
                            }
                        }
                    }
                }
                free(sugg2a);
                free(sugg2b);
            }
            /* Join the two words. */
            if (word && strcmp(word, "") != 0) {
                char *lo = ll_utf8_tolower(word);
                if (lo && strcmp(lo, word) == 0) {
                    char *joined = (char *)malloc(strlen(prev_word) + strlen(word) + 1);
                    if (joined) {
                        strcpy(joined, prev_word);
                        strcat(joined, word);
                        if (!spelling_is_misspelled_word(sr, joined)) {
                            if (rm == NULL) {
                                if (spelling_get_freq(sr, joined) >= spelling_get_freq(sr, prev_word)) {
                                    spelling_remove_last_if_from(out, prev_start);
                                    rm = spelling_match_new(sr, prev_start, end);
                                    if (rm) spelling_match_add_sugg(rm, joined);
                                    free(before);
                                    before = (char *)malloc(strlen(prev_word) + 2);
                                    if (before) sprintf(before, "%s ", prev_word);
                                }
                            } else {
                                spelling_match_add_sugg(rm, joined);
                            }
                        }
                        free(joined);
                    }
                }
                free(lo);
            }
            if (rm != NULL && spelling_is_misspelled_word(sr, prev_word)) {
                spelling_vec_push(out, rm);
                free(rm);
                free(before);
                free(after);
                return;
            }
        }
    }

    /* Split/join with the next word. */
    if (rm == NULL && idx + 1 < n_tokens && tokens[idx + 1].whitespace_before) {
        const char *next_word = tokens[idx + 1].text;
        if (next_word && *next_word && !spelling_has_digit(next_word) &&
            spelling_get_freq(sr, next_word) < 21) {
            size_t next_start = tokens[idx + 1].start;
            size_t wchar = spelling_utf8_last_char_start(word);
            char *sugg1a = strndup(word, wchar);
            char *sugg1b = (char *)malloc(strlen(word + wchar) + strlen(next_word) + 1);
            if (sugg1a && sugg1b) {
                strcpy(sugg1b, word + wchar);
                strcat(sugg1b, next_word);
                if (ll_utf8_len(sugg1a) > 1 && ll_utf8_len(sugg1b) > 2 &&
                    !spelling_is_misspelled_word(sr, sugg1a) &&
                    !spelling_is_misspelled_word(sr, sugg1b) &&
                    spelling_get_freq(sr, sugg1a) + spelling_get_freq(sr, sugg1b) >
                        spelling_get_freq(sr, next_word)) {
                    rm = spelling_match_new(sr, start, next_start + strlen(next_word));
                    if (rm) {
                        char *comb = (char *)malloc(strlen(sugg1a) + strlen(sugg1b) + 2);
                        if (comb) {
                            sprintf(comb, "%s %s", sugg1a, sugg1b);
                            spelling_match_add_sugg(rm, comb);
                            free(comb);
                        }
                    }
                    free(after);
                    after = (char *)malloc(strlen(next_word) + 2);
                    if (after) sprintf(after, " %s", next_word);
                }
            }
            free(sugg1a);
            free(sugg1b);
            uint32_t cp;
            size_t nchar = (next_word && *next_word) ? ll_utf8_decode(next_word, &cp) : 0;
            if (nchar > 0 && next_word[nchar]) {
                char *sugg2a = (char *)malloc(strlen(word) + nchar + 1);
                char *sugg2b = strdup(next_word + nchar);
                if (sugg2a && sugg2b) {
                    strcpy(sugg2a, word);
                    memcpy(sugg2a + strlen(word), next_word, nchar);
                    sugg2a[strlen(word) + nchar] = '\0';
                    if (ll_utf8_len(sugg2b) > 2 &&
                        !spelling_is_misspelled_word(sr, sugg2a) &&
                        !spelling_is_misspelled_word(sr, sugg2b)) {
                        if (rm == NULL) {
                            if (spelling_get_freq(sr, sugg2a) + spelling_get_freq(sr, sugg2b) >
                                spelling_get_freq(sr, next_word)) {
                                rm = spelling_match_new(sr, start, next_start + strlen(next_word));
                                if (rm) {
                                    char *comb = (char *)malloc(strlen(sugg2a) + strlen(sugg2b) + 2);
                                    if (comb) {
                                        sprintf(comb, "%s %s", sugg2a, sugg2b);
                                        spelling_match_add_sugg(rm, comb);
                                        free(comb);
                                    }
                                }
                                free(after);
                                after = (char *)malloc(strlen(next_word) + 2);
                                if (after) sprintf(after, " %s", next_word);
                            }
                        } else {
                            char *comb = (char *)malloc(strlen(sugg2a) + strlen(sugg2b) + 2);
                            if (comb) {
                                sprintf(comb, "%s %s", sugg2a, sugg2b);
                                spelling_match_add_sugg(rm, comb);
                                free(comb);
                            }
                        }
                    }
                }
                free(sugg2a);
                free(sugg2b);
            }
            {
                char *nlo = ll_utf8_tolower(next_word);
                if (nlo && strcmp(nlo, next_word) == 0) {
                    char *joined = (char *)malloc(strlen(word) + strlen(next_word) + 1);
                    if (joined) {
                        strcpy(joined, word);
                        strcat(joined, next_word);
                        if (!spelling_is_misspelled_word(sr, joined)) {
                            if (rm == NULL) {
                                if (spelling_get_freq(sr, joined) >= spelling_get_freq(sr, next_word)) {
                                    rm = spelling_match_new(sr, start, next_start + strlen(next_word));
                                    if (rm) spelling_match_add_sugg(rm, joined);
                                    free(after);
                                    after = (char *)malloc(strlen(next_word) + 2);
                                    if (after) sprintf(after, " %s", next_word);
                                }
                            } else {
                                spelling_match_add_sugg(rm, joined);
                            }
                        }
                        free(joined);
                    }
                }
                free(nlo);
            }
            if (rm != NULL && spelling_is_misspelled_word(sr, next_word)) {
                spelling_vec_push(out, rm);
                free(rm);
                free(before);
                free(after);
                return;
            }
        }
    }

    if (rm == NULL) rm = spelling_match_new(sr, start, end);
    if (!rm) { free(before); free(after); return; }

    /* Prefix of numbers / bullets. */
    char *clean_word = strdup(word);
    int prevent_further = 0;
    size_t prefix_len = 0;
    if (clean_word && spelling_split_prefix(word, &prefix_len)) {
        char *first = strndup(word, prefix_len);
        char *second = strdup(word + prefix_len);
        if (first && second) {
            ll_raw_token_vec raw = {0};
            int tok_misspelled = 0;
            if (ll_tokenize(sr->lang, second, &raw) == 0) {
                for (size_t ti = 0; ti < raw.n; ti++) {
                    if (spelling_is_misspelled_word(sr, raw.items[ti].text)) {
                        tok_misspelled = 1;
                        break;
                    }
                }
            }
            ll_raw_token_vec_free(&raw);
            if ((!tok_misspelled || spelling_ignored_nocase(sr, second)) &&
                !spelling_prohibited(sr, second)) {
                char *comb = (char *)malloc(strlen(first) + strlen(second) + 2);
                if (comb) {
                    sprintf(comb, "%s %s", first, second);
                    spelling_match_add_sugg(rm, comb);
                    free(comb);
                }
                prevent_further = 1;
            } else {
                char *nb = (char *)malloc(strlen(first) + 2);
                if (nb) {
                    sprintf(nb, "%s ", first);
                    free(before);
                    before = nb;
                }
                free(clean_word);
                clean_word = strdup(second);
            }
        }
        free(first);
        free(second);
    }
    if (!prevent_further && clean_word) {
        ll_strvec sugg = {0};
        spelling_calc_suggestions(sr, clean_word, &sugg);
        for (size_t i = 0; i < sugg.n; i++) {
            size_t need = strlen(before) + strlen(sugg.items[i]) + strlen(after) + 1;
            char *s = (char *)malloc(need);
            if (!s) continue;
            sprintf(s, "%s%s%s", before, sugg.items[i], after);
            spelling_match_add_sugg(rm, s);
            free(s);
        }
        ll_strvec_free(&sugg);
    }
    free(clean_word);
    free(before);
    free(after);
    if (sr->hooks && sr->hooks->adjust_match)
        sr->hooks->adjust_match(sr->lang, rm, word);
    spelling_vec_push(out, rm);
    free(rm);
}

static void spelling_get_rule_matches(ll_spelling_rule *sr, const char *word,
                                      size_t start, size_t end, ll_token *tokens,
                                      size_t n_tokens, size_t idx,
                                      ll_rule_match_vec *out) {
    if (!sr->hooks || !sr->hooks->review_match) {
        spelling_collect_match(sr, word, start, end, tokens, n_tokens, idx, out);
        return;
    }
    /* A match can take the place of the one of the previous word, so the count
     * alone does not tell whether there is a new one. */
    size_t before = out->n;
    size_t last_from = before > 0 ? out->items[before - 1].from : 0;
    size_t last_to = before > 0 ? out->items[before - 1].to : 0;
    spelling_collect_match(sr, word, start, end, tokens, n_tokens, idx, out);
    if (out->n == 0) return;
    ll_rule_match *last = &out->items[out->n - 1];
    if (out->n <= before && last->from == last_from && last->to == last_to) return;
    if (!sr->hooks->review_match(sr->lang, &tokens[idx], word, last)) {
        spelling_match_free(last);
        out->n--;
    }
}

/* MorfologikSpellerRule with tokenizingPattern() "-": every hyphen-separated
 * part is checked on its own. Offsets are mapped through the source text, since
 * token text may use a different apostrophe than the source. */
static void spelling_match_hyphen_parts(ll_spelling_rule *sr, const char *word, size_t start,
                                        ll_token *tokens, size_t n_tokens, size_t idx,
                                        const char *text, ll_rule_match_vec *out) {
    const char *part = word;
    size_t part_start = start, src = start;
    for (const char *p = word;; ) {
        if (*p == '-' || *p == '\0') {
            char *w = strndup(part, (size_t)(p - part));
            if (!w) return;
            if (*w) spelling_get_rule_matches(sr, w, part_start, src, tokens, n_tokens, idx, out);
            free(w);
            if (*p == '\0') return;
            p++;
            src++;
            part = p;
            part_start = src;
            continue;
        }
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        size_t sn = ll_utf8_decode(text + src, &cp);
        if (n == 0 || sn == 0) return;
        p += n;
        src += sn;
    }
}

typedef struct spelling_phrase {
    struct spelling_phrase *next; /* with the same first token */
    size_t n;
    char *tokens[];
} spelling_phrase;

/* Makes the speller ignore (on) the accepted phrases of a sentence, or undoes that. */
static void mark_phrases(const ll_spelling_rule *sr, ll_token *tokens, size_t n_tokens, int on) {
    enum { MARK = 2 }; /* ignore_spelling set here */
    for (size_t i = 0; i < n_tokens; i++) {
        if (!on) {
            if (tokens[i].ignore_spelling == MARK) tokens[i].ignore_spelling = 0;
            continue;
        }
        const spelling_phrase *ph =
            tokens[i].text ? (const spelling_phrase *)ll_strmap_get(&sr->phrases, tokens[i].text) : NULL;
        for (; ph; ph = ph->next) {
            size_t k = 1;
            while (k < ph->n && i + k < n_tokens && tokens[i + k].text &&
                   strcmp(tokens[i + k].text, ph->tokens[k]) == 0)
                k++;
            if (k < ph->n) continue;
            for (k = 0; k < ph->n; k++)
                if (!tokens[i + k].ignore_spelling) tokens[i + k].ignore_spelling = MARK;
        }
    }
}

static int match_sentence(ll_language *lang, ll_token *tokens, size_t n_tokens, const char *text,
                          ll_rule_match_vec *out) {
    if (lang->spelling->hooks->match_sentence)
        return lang->spelling->hooks->match_sentence(lang, tokens, n_tokens, text, out);
    if (lang->hunspell)
        return ll_hunspell_match_sentence(lang, tokens, n_tokens, text, out);
    ll_spelling_rule *sr = lang->spelling;
    int is_first_word = 1;
    for (size_t i = 0; i < n_tokens; i++) {
        ll_token *token = &tokens[i];
        size_t before_n = out->n;
        if (spelling_can_ignore(sr, tokens, n_tokens, i, token)) {
            if (i > 0 && is_first_word && !spelling_is_punctuation_mark(token->text))
                is_first_word = 0;
            continue;
        }
        const char *word = (token->n_readings > 0 && token->readings[0].token)
                               ? token->readings[0].token
                               : token->text;
        size_t start = token->start;
        size_t end = token->end > start ? token->end : start + strlen(word);
        if (sr->hooks && sr->hooks->split_on_hyphen && text && strchr(word, '-'))
            spelling_match_hyphen_parts(sr, word, start, tokens, n_tokens, i, text, out);
        else
            spelling_get_rule_matches(sr, word, start, end, tokens, n_tokens, i, out);
        if (is_first_word && out->n > 0 && i < n_tokens - 1) {
            spelling_capitalize_first_match_suggestions(&out->items[0]);
        }
        if (i > 0 && is_first_word && !spelling_is_punctuation_mark(token->text))
            is_first_word = 0;
        (void)before_n;
    }
    return 0;
}

static int has_match(ll_language *lang, ll_token *tokens, size_t n_tokens, const char *text) {
    ll_spelling_rule *sr = lang->spelling;
    if (lang->hunspell || sr->hooks->match_sentence || sr->hooks->review_match || sr->hooks->split_on_hyphen) {
        ll_rule_match_vec found = {0};
        match_sentence(lang, tokens, n_tokens, text, &found);
        int any = found.n > 0;
        ll_rule_match_vec_free(&found);
        return any;
    }
    /* spelling_collect_match() reports every such word. */
    for (size_t i = 0; i < n_tokens; i++) {
        const ll_token *token = &tokens[i];
        if (spelling_can_ignore(sr, tokens, n_tokens, i, &tokens[i])) continue;
        const char *word = token->n_readings > 0 && token->readings[0].token ? token->readings[0].token : token->text;
        if (spelling_is_misspelled_word(sr, word) || spelling_prohibited(sr, word)) return 1;
    }
    return 0;
}

int ll_spelling_match_sentence(ll_language *lang, ll_token *tokens, size_t n_tokens,
                               const char *text, ll_rule_match_vec *out) {
    memset(out, 0, sizeof(*out));
    if (!lang || !lang->spelling || !tokens) return 0;
    mark_phrases(lang->spelling, tokens, n_tokens, 1);
    int rc = match_sentence(lang, tokens, n_tokens, text, out);
    mark_phrases(lang->spelling, tokens, n_tokens, 0);
    return rc;
}

int ll_spelling_has_match(ll_language *lang, ll_token *tokens, size_t n_tokens, const char *text) {
    if (!lang || !lang->spelling || !tokens) return 0;
    mark_phrases(lang->spelling, tokens, n_tokens, 1);
    int any = has_match(lang, tokens, n_tokens, text);
    mark_phrases(lang->spelling, tokens, n_tokens, 0);
    return any;
}

/* ------------------------------------------------------------------ */
/* Loading / lifetime                                                 */
/* ------------------------------------------------------------------ */

int ll_spelling_init(ll_language *lang, const ll_spelling_hooks *hooks,
                     const char *rule_id, const char *rule_name,
                     const char *message, const char *short_message,
                     char *err, size_t errsz) {
    if (!lang || !hooks || !rule_id) {
        ll_set_error(err, errsz, "invalid spelling configuration");
        return -1;
    }
    ll_spelling_rule *sr = (ll_spelling_rule *)calloc(1, sizeof(ll_spelling_rule));
    if (!sr) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    ll_strmap_init(&sr->ignore_words);
    ll_strmap_init(&sr->prohibit_words);
    ll_strmap_init(&sr->phrases);
    sr->lang = lang;
    sr->hooks = hooks;
    sr->rule.id = ll_arena_strdup(&lang->arena, rule_id);
    sr->rule.full_id = sr->rule.id;
    sr->rule.name = ll_arena_strdup(&lang->arena, rule_name ? rule_name : rule_id);
    sr->rule.category_id = ll_arena_strdup(&lang->arena, "TYPOS");
    sr->rule.category_name = ll_arena_strdup(&lang->arena, "Possible typo");
    sr->rule.type = ll_arena_strdup(&lang->arena, "misspelling");
    sr->message = ll_arena_strdup(&lang->arena, message ? message : "");
    sr->short_message = ll_arena_strdup(&lang->arena, short_message ? short_message : "");
    lang->spelling = sr;
    if (!lang->personal && !(lang->personal = ll_speller_new_empty(err, errsz))) return -1;
    ll_speller_set_language(lang->personal, lang);
    if (lang->speller) ll_speller_set_language(lang->speller, lang);
    return 0;
}

void ll_spelling_free(ll_language *lang) {
    if (!lang || !lang->spelling) return;
    ll_spelling_rule *sr = lang->spelling;
    ll_strmap_free(&sr->ignore_words, NULL);
    ll_strmap_free(&sr->prohibit_words, NULL);
    ll_strmap_free(&sr->phrases, NULL);
    if (sr->hooks && sr->hooks->free_state && sr->hook_state)
        sr->hooks->free_state(sr->hook_state);
    free(sr);
    lang->spelling = NULL;
}

/* SpellingCheckRule.addIgnoreWords(): a line of several tokens is accepted only as a whole. */
static void spelling_add_accepted(ll_spelling_rule *sr, const char *line) {
    ll_raw_token_vec toks = {0};
    size_t n = 0;
    if (!sr->hooks->accept_whole_lines && ll_tokenize(sr->lang, line, &toks) == 0 && toks.n > 1) {
        spelling_phrase *ph =
            (spelling_phrase *)ll_arena_alloc(&sr->lang->arena, sizeof(*ph) + toks.n * sizeof(ph->tokens[0]));
        for (size_t i = 0; ph && i < toks.n; i++) {
            const char *t = toks.items[i].text;
            while (*t && isspace((unsigned char)*t)) t++;
            if (*t) ph->tokens[n++] = ll_arena_strdup(&sr->lang->arena, toks.items[i].text);
        }
        if (ph && n > 0) {
            ph->n = n;
            ph->next = (spelling_phrase *)ll_strmap_get(&sr->phrases, ph->tokens[0]);
            ll_strmap_put(&sr->phrases, ph->tokens[0], ph, NULL);
        }
    } else {
        map_put_sentinel(&sr->ignore_words, line);
    }
    ll_raw_token_vec_free(&toks);
}

/* sr: add the lines to the accepted words and phrases; otherwise to map. */
static void spelling_load_raw_lines(ll_spelling_rule *sr, ll_strmap *map, const char *path, char *err,
                                    size_t errsz) {
    char *content = NULL;
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) {
        if (err && errsz) err[0] = '\0';
        return;
    }
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\r' || isspace((unsigned char)line[l - 1]))) line[--l] = '\0';
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p || *p == '#') continue;
        char *hash = strchr(p, '#');
        if (hash) *hash = '\0';
        size_t pl = strlen(p);
        while (pl > 0 && isspace((unsigned char)p[pl - 1])) p[--pl] = '\0';
        if (pl > 0 && sr) spelling_add_accepted(sr, p);
        else if (pl > 0) map_put_sentinel(map, p);
    }
    free(content);
}

int ll_spelling_add_plain_file(ll_language *lang, const char *path, char *err, size_t errsz) {
    if (!lang || !lang->spelling || !path) return 0;
    if (lang->speller) {
        if (ll_speller_add_words_file(lang->speller, path, lang, err, errsz) != 0) return -1;
    }
    spelling_load_raw_lines(lang->spelling, NULL, path, err, errsz);
    return 0;
}

int ll_spelling_add_ignore_file(ll_language *lang, const char *path, char *err, size_t errsz) {
    if (!lang || !lang->spelling || !path) return 0;
    spelling_load_raw_lines(lang->spelling, NULL, path, err, errsz);
    return 0;
}

int ll_spelling_add_prohibit_file(ll_language *lang, const char *path, char *err, size_t errsz) {
    if (!lang || !lang->spelling || !path) return 0;
    spelling_load_raw_lines(NULL, &lang->spelling->prohibit_words, path, err, errsz);
    return 0;
}

ll_rule *ll_spelling_rule_get(ll_language *lang) {
    return (lang && lang->spelling) ? &lang->spelling->rule : NULL;
}

int ll_spelling_check_word(ll_language *lang, const char *word) {
    if (!lang || !word || !*word) return 0;
    if (lang->spelling && lang->spelling->hooks->check_word) return lang->spelling->hooks->check_word(lang, word);
    if (lang->hunspell) return ll_hunspell_check_word(lang, word);
    if (!lang->speller) return 0;
    ll_spelling_rule *sr = lang->spelling;
    if (!sr) return ll_speller_is_misspelled(lang->speller, word);
    if (spelling_prohibited(sr, word)) return 1;
    if (spelling_ignored_nocase(sr, word)) return 0;
    const char *hyphen = strchr(word, '-');
    if (hyphen && sr->hooks && sr->hooks->split_on_hyphen) {
        char *first = strndup(word, (size_t)(hyphen - word));
        int bad = first && ll_spelling_check_word(lang, first);
        free(first);
        return bad || ll_spelling_check_word(lang, hyphen + 1);
    }
    return spelling_is_misspelled_word(sr, word);
}

int ll_spelling_suggestions(ll_language *lang, const char *word, ll_strvec *out) {
    if (!lang || !word || !out) return 0;
    if (lang->spelling && lang->spelling->hooks->word_suggestions)
        return lang->spelling->hooks->word_suggestions(lang, word, out);
    if (lang->hunspell) {
        return ll_hunspell_word_suggestions(lang, word, out);
    }
    if (lang->spelling) {
        spelling_calc_suggestions(lang->spelling, word, out);
        return 0;
    }
    if (!lang->speller) return 0;
    ll_weighted_vec wv = {0};
    ll_speller_get_suggestions(lang->speller, word, 2, &wv);
    for (size_t i = 0; i < wv.n; i++) ll_strvec_push(out, wv.items[i].word);
    ll_weighted_vec_free(&wv);
    return 0;
}

int ll_spelling_add_ignore_word(ll_language *lang, const char *word) {
    if (!lang || !lang->spelling || !word || !*word) return -1;
    return ll_strmap_put(&lang->spelling->ignore_words, word, (void *)1, NULL);
}

int ll_spelling_remove_ignore_word(ll_language *lang, const char *word) {
    if (!lang || !lang->spelling || !word || !*word) return -1;
    ll_strmap_remove(&lang->spelling->ignore_words, word);
    return 0;
}

int ll_spelling_add_prohibit_word(ll_language *lang, const char *word) {
    if (!lang || !lang->spelling || !word || !*word) return -1;
    return ll_strmap_put(&lang->spelling->prohibit_words, word, (void *)1, NULL);
}

int ll_spelling_remove_prohibit_word(ll_language *lang, const char *word) {
    if (!lang || !lang->spelling || !word || !*word) return -1;
    ll_strmap_remove(&lang->spelling->prohibit_words, word);
    return 0;
}
