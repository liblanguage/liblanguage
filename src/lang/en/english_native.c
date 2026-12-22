#include "core/internal.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Native English rules that LanguageTool implements in Java (not in
 * grammar.xml). Currently EN_A_VS_AN (AvsAnRule). */

static const char *const A_MSG =
    "Use \"a\" instead of 'an' if the following word doesn't start with a vowel sound, "
    "e.g. 'a sentence', 'a university'.";
static const char *const AN_MSG =
    "Use \"an\" instead of 'a' if the following word starts with a vowel sound, "
    "e.g. 'an article', 'an hour'.";
static const char *const SHORT_MSG = "Wrong article";

static int push_avsan_match(ll_rule_match_vec *out, ll_rule *rule, size_t from, size_t to,
                            const char *message, const char *suggestion) {
    if (out->n == out->cap) {
        size_t nc = out->cap ? out->cap * 2 : 4;
        ll_rule_match *ni = (ll_rule_match *)realloc(out->items, nc * sizeof(ll_rule_match));
        if (!ni) return -1;
        out->items = ni;
        out->cap = nc;
    }
    ll_rule_match *m = &out->items[out->n++];
    memset(m, 0, sizeof(*m));
    m->rule = rule;
    m->from = from;
    m->to = to;
    m->message = strdup(message);
    m->short_message = strdup(SHORT_MSG);
    m->suggestions = (char **)calloc(1, sizeof(char *));
    if (!m->message || !m->short_message || !m->suggestions) {
        free(m->message);
        free(m->short_message);
        free(m->suggestions);
        memset(m, 0, sizeof(*m));
        out->n--;
        return -1;
    }
    m->suggestions[0] = strdup(suggestion);
    if (!m->suggestions[0]) {
        free(m->message);
        free(m->short_message);
        free(m->suggestions);
        memset(m, 0, sizeof(*m));
        out->n--;
        return -1;
    }
    m->n_suggestions = 1;
    return 0;
}

static int is_delim_cp(uint32_t cp) {
    return cp == '-' || cp == '"' || cp == 0x201C || cp == '\'' || cp == 0x2018 ||
           cp == '(' || cp == ')' || cp == '[' || cp == ']';
}

/* delimPattern = [-"“'‘()\[\]]+ matched against the whole token */
static int is_delim_token(const char *s) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p;) {
        uint32_t cp;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0 || !is_delim_cp(cp)) return 0;
        p += k;
    }
    return 1;
}

/* Java String.length() > 1 (UTF-16 code units). */
static int utf16_len_gt1(const char *s) {
    int units = 0;
    for (const char *p = s; *p;) {
        uint32_t cp;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        units += cp > 0xFFFF ? 2 : 1;
        if (units > 1) return 1;
        p += k;
    }
    return 0;
}

static int token_has_dt(const ll_token *tok) {
    for (size_t i = 0; i < tok->n_readings; i++) {
        if (tok->readings[i].pos && strcmp(tok->readings[i].pos, "DT") == 0) return 1;
    }
    return 0;
}

static int avsan_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens,
                       const char *text, ll_rule_match_vec *out) {
    (void)text;
    if (!lang || !tokens || n_tokens < 2) return 0;
    size_t prev = 0;
    for (size_t i = 1; i < n_tokens; i++) {
        const ll_token *token = &tokens[i];
        const char *prev_token = prev > 0 ? tokens[prev].text : NULL;
        int first_token = (prev == 1);
        int is_a, is_an;
        if (first_token) {
            is_a = prev_token && strcasecmp(prev_token, "a") == 0;
            is_an = prev_token && strcasecmp(prev_token, "an") == 0;
        } else {
            is_a = prev_token && strcmp(prev_token, "a") == 0;
            is_an = prev_token && strcmp(prev_token, "an") == 0;
        }
        if (is_a || is_an) {
            int det = ll_english_avsan_determiner(&lang->synth, token->text,
                                                  token->whitespace_before);
            const char *msg = NULL;
            const char *repl = NULL;
            if (is_a && det == 2) {
                msg = AN_MSG;
                repl = ll_starts_with_uppercase(prev_token) ? "An" : "an";
            } else if (is_an && det == 1) {
                msg = A_MSG;
                repl = ll_starts_with_uppercase(prev_token) ? "A" : "a";
            }
            if (msg && repl) {
                if (push_avsan_match(out, rule, tokens[prev].start, tokens[prev].end, msg, repl) != 0)
                    return -1;
            }
        }
        const char *next_token = (i + 1 < n_tokens) ? tokens[i + 1].text : "";
        if (token_has_dt(token)) {
            prev = i;
        } else if (next_token && utf16_len_gt1(next_token) && is_delim_token(token->text)) {
            /* keep previous determiner across delimiters like "a (hour)" */
        } else {
            prev = 0;
        }
    }
    return 0;
}

int ll_english_native_rules_init(ll_language *lang, const char *data_dir, char *err,
                                 size_t errsz) {
    if (!lang) return 0;
    if (ll_native_add_rule(lang, "EN_A_VS_AN", "Use of 'a' vs. 'an'", "MISC", "Miscellaneous",
                           "misspelling",
                           "https://languagetool.org/insights/post/indefinite-articles/", 0, 0,
                           avsan_match, NULL, NULL, NULL, err, errsz) != 0)
        return -1;
    return ll_add_coherency_rule(
        lang, data_dir, "EN_WORD_COHERENCY",
        "Coherent spelling of words with two admitted variants.", "MISC", "Miscellaneous",
        "uncategorized",
        "Do not mix variants of the same word ('%s' and '%s') within a single text.", err, errsz);
}
