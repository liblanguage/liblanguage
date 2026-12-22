#include "lang/ca/catalan.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

/* Catalan.adaptSuggestion(), and what Catalan.filterRuleMatches() and
 * filterRuleMatchesAfterOverlapping() do with the matches of a text. */

static void take(char **s, char *replacement) {
    if (!replacement) return;
    free(*s);
    *s = replacement;
}

static void replace(char **s, const char *from, const char *to) {
    if (*s && strstr(*s, from)) take(s, ll_str_replace_all(*s, from, to));
}

static void replace_re(ll_language *lang, char **s, ll_ca_regex_id id, const char *to) {
    if (*s) take(s, ll_regex_replace_all(ll_ca_re(lang, id), *s, to));
}

/* T'comença -> Et comença */
static void separate_upper_pronouns(ll_language *lang, char **s) {
    if (!*s || !strpbrk(*s, "MTLSN") || (!strchr(*s, '\'') && !strstr(*s, "’"))) return;
    static const char *const pronouns[][2] = {{"Em", "M"}, {"Et", "T"}, {"El", "L"}, {"Es", "S"}, {"En", "N"}};
    const ll_regex *re = ll_ca_re(lang, CA_RE_APOSTROPHES8);
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re->code, NULL);
    size_t len = strlen(*s), pos = 0, o = 0;
    char *out = (char *)malloc(2 * len + 1);
    while (md && out && ll_regex_search(re, *s, len, pos, md) > 0) {
        const PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
        memcpy(out + o, *s + pos, ov[0] - pos);
        o += ov[0] - pos;
        for (size_t i = 0; i < 5; i++)
            if ((*s)[ov[2]] == pronouns[i][1][0]) memcpy(out + o, pronouns[i][0], 2);
        out[o + 2] = ' ';
        o += 3;
        memcpy(out + o, *s + ov[4], ov[5] - ov[4]);
        o += ov[5] - ov[4];
        pos = ov[1];
    }
    if (md && out) {
        strcpy(out + o, *s + pos);
        take(s, out);
    } else {
        free(out);
    }
    pcre2_match_data_free(md);
}

/* StringTools.preserveCase() */
static void preserve_case(char **s, const char *model) {
    if (!*s || !*model) return;
    if (ll_is_capitalized_word(model)) {
        char *lower = ll_utf8_tolower(*s);
        if (lower) take(s, ll_utf8_upper_first(lower));
        free(lower);
    } else if (ll_is_all_uppercase(model)) {
        take(s, ll_utf8_toupper(*s));
    }
}

char *ll_catalan_adapt_suggestion(ll_language *lang, const char *suggestion, const char *original) {
    char *s = strdup(suggestion);
    if (!s) return NULL;
    int capitalized = ll_is_capitalized_word(s);
    replace(&s, "gens traça", "gens de traça");
    replace(&s, "gens facilitat", "gens de facilitat");
    if (strpbrk(s, " '") || strstr(s, "’")) {
        replace_re(lang, &s, CA_RE_CONTRACTIONS, "$1$2");
        replace_re(lang, &s, CA_RE_APOSTROPHES1, "$1");
        replace_re(lang, &s, CA_RE_APOSTROPHES2, "e$1 $2");
        if (!strstr(s, "en el")) replace_re(lang, &s, CA_RE_APOSTROPHES3, "$1'$2");
        replace_re(lang, &s, CA_RE_APOSTROPHES4, "$1'$2");
        replace_re(lang, &s, CA_RE_APOSTROPHES5, "$1$2");
        replace_re(lang, &s, CA_RE_APOSTROPHES6, "se'$1");
        replace_re(lang, &s, CA_RE_APOSTROPHES7, "$1 l'$2");
        separate_upper_pronouns(lang, &s);
        replace_re(lang, &s, CA_RE_APOSTROPHES9, "$1e $2");
        replace_re(lang, &s, CA_RE_REMOVE_SPACES, "$1$2");
    }
    if (capitalized) take(&s, ll_utf8_upper_first(s));
    replace(&s, " ,", ",");
    preserve_case(&s, original);
    return s;
}

/* ------------------------------------------------------ filterRuleMatches() */

typedef struct {
    int accents_general, accents_valencian, curly_apostrophe, straight_apostrophe, possessives_u, old_diacritics;
} options;

static int regex_finds(const ll_regex *re, const char *s) {
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re->code, NULL);
    int found = md && ll_regex_search(re, s, strlen(s), 0, md) > 0;
    pcre2_match_data_free(md);
    return found;
}

static void remove_old_diacritics(char **s) {
    /* "véns" stays as it is in LanguageTool too */
    static const char *const words[][2] = {
        {"contrapèl", "contrapel"}, {"Contrapèl", "Contrapel"}, {"vés", "ves"},     {"féu", "feu"},
        {"adéu", "adeu"},           {"dóna", "dona"},           {"sóc", "soc"},     {"vénen", "venen"},
        {"fóra", "fora"},           {"Vés", "Ves"},             {"Féu", "Feu"},     {"Adéu", "Adeu"},
        {"Dóna", "Dona"},           {"Sóc", "Soc"},             {"Vénen", "Venen"}, {"Véns", "Vens"},
        {"Fóra", "Fora"},           {"dónes", "dones"},         {"Dónes", "Dones"}};
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) replace(s, words[i][0], words[i][1]);
}

/* The same suggestion with another accent is also there. */
static int has_variant(const ll_match *m, const char *s, const char *from, const char *to) {
    if (!strstr(s, from)) return 0;
    char *other = ll_str_replace_all(s, from, to);
    int found = 0;
    for (size_t i = 0; other && i < m->suggestion_count && !found; i++) found = strcmp(m->suggestions[i], other) == 0;
    free(other);
    return found;
}

static int is_wrong_accent(const ll_match *m, const char *s, const options *o) {
    char *lower = ll_utf8_tolower(s);
    int general = o->accents_general && lower && strcmp(lower, "després") != 0;
    free(lower);
    if (general) return has_variant(m, s, "é", "è") || has_variant(m, s, "É", "È");
    return o->accents_valencian && (has_variant(m, s, "è", "é") || has_variant(m, s, "È", "É"));
}

static int store(ll_result *res, const char **out, size_t *n, const char *s) {
    for (size_t i = 0; i < *n; i++)
        if (strcmp(out[i], s) == 0) return 0;
    out[*n] = ll_arena_strdup(&res->arena, s);
    return out[(*n)++] ? 0 : -1;
}

/* adjustCatalanMatch() */
static int adjust_match(ll_language *lang, ll_result *res, ll_match *m, const char *text, const ll_sentence *s,
                        const options *o) {
    if (m->suggestion_count == 0) return 0;
    if (m->suggestion_count == 1 && !*m->suggestions[0]) {
        /* Avoid two white spaces after removing a word */
        if (s && m->to < s->end && text[m->to] == ' ' && (m->from == s->start || text[m->from - 1] == ' ')) {
            m->to++;
            return 0;
        }
    }
    int curly = o->curly_apostrophe;
    for (size_t i = 0; s && i < s->n_tokens && !curly; i++) curly = s->tokens[i].typographic_apostrophe;
    int cut_word = m->to - m->from > 2 && text[m->to - 1] == '\'';
    const char **out = (const char **)ll_arena_alloc(&res->arena, m->suggestion_count * sizeof(*out));
    if (!out) return -1;
    size_t n = 0;
    for (size_t i = 0; i < m->suggestion_count; i++) {
        char *x = strdup(m->suggestions[i]);
        if (!x) return -1;
        size_t l = strlen(x);
        if (cut_word && !(l && x[l - 1] == '\'') && !(l >= 3 && strcmp(x + l - 3, "’") == 0)) {
            char *longer = (char *)malloc(l + 2);
            if (longer) {
                memcpy(longer, x, l);
                memcpy(longer + l, " ", 2);
            }
            take(&x, longer);
        }
        if (is_wrong_accent(m, x, o)) {
            free(x);
            continue;
        }
        if (curly && strlen(x) > 1 && !o->straight_apostrophe) replace(&x, "'", "’");
        if (o->possessives_u && ll_utf8_len(x) > 3) {
            replace_re(lang, &x, CA_RE_POSSESSIVE_LOWER, "$1u$2");
            replace_re(lang, &x, CA_RE_POSSESSIVE_UPPER, "$1U$2");
            replace(&x, "feina", "faena");
            replace(&x, "feiner", "faener");
        }
        if (!o->old_diacritics && regex_finds(ll_ca_re(lang, CA_RE_OLD_DIACRITICS), x)) remove_old_diacritics(&x);
        int rc = store(res, out, &n, x);
        free(x);
        if (rc != 0) return -1;
    }
    m->suggestions = out;
    m->suggestion_count = n;
    return 0;
}

static int id_is(const ll_result *res, size_t i, const char *id) {
    return res->match_rules[i]->id && strcmp(res->match_rules[i]->id, id) == 0;
}

static int full_id_is(const ll_result *res, size_t i, const char *id) {
    return res->match_rules[i]->full_id && strcmp(res->match_rules[i]->full_id, id) == 0;
}

int ll_catalan_filter_matches(ll_language *lang, ll_result *res, const char *text, const ll_sentence *sentences,
                              size_t n_sentences, int (*is_enabled)(const void *ctx, const char *id), const void *ctx) {
    options o = {.accents_general = is_enabled(ctx, "EXIGEIX_ACCENTUACIO_GENERAL"),
                 .accents_valencian = is_enabled(ctx, "EXIGEIX_ACCENTUACIO_VALENCIANA"),
                 .curly_apostrophe = is_enabled(ctx, "APOSTROF_TIPOGRAFIC"),
                 .straight_apostrophe = is_enabled(ctx, "APOSTROF_RECTE"),
                 .possessives_u = is_enabled(ctx, "EXIGEIX_POSSESSIUS_U"),
                 .old_diacritics = is_enabled(ctx, "DIACRITICS_TRADITIONAL_RULES")};
    const size_t none = (size_t)-1;
    size_t out = 0, ignored_pos = none, previous = none, sentence = 0;
    unsigned char *keep = (unsigned char *)calloc(res->n_matches + 1, 1);
    if (!keep) return -1;
    for (size_t i = 0; i < res->n_matches; i++) {
        size_t from = res->matches[i].from;
        /* IGNORE_PROPER_NOUNS cancels the spelling rule in the same position. */
        if (id_is(res, i, "IGNORE_PROPER_NOUNS")) {
            if (previous != none && id_is(res, previous, "MORFOLOGIK_RULE_CA_ES") &&
                res->matches[previous].from == from) {
                keep[previous] = 0;
                ignored_pos = none;
            } else {
                ignored_pos = from;
            }
            continue;
        }
        if (id_is(res, i, "MORFOLOGIK_RULE_CA_ES") && from == ignored_pos) {
            ignored_pos = none;
            continue;
        }
        if ((full_id_is(res, i, "FALTA_ELEMENT_ENTRE_VERBS[3]") || full_id_is(res, i, "FALTA_ELEMENT_ENTRE_VERBS[4]")) &&
            i + 1 < res->n_matches && !full_id_is(res, i + 1, "FALTA_ELEMENT_ENTRE_VERBS[5]")) {
            size_t next = res->matches[i + 1].from, to = res->matches[i].to;
            if (next < to || ll_utf8_len_n(text + to, next - to) < 20) continue;
        }
        if (i > 0 && full_id_is(res, i, "FALTA_ELEMENT_ENTRE_VERBS[5]") && id_is(res, i - 1, "FALTA_ELEMENT_ENTRE_VERBS"))
            continue;
        keep[i] = 1;
        previous = i;
    }
    int rc = 0;
    for (size_t i = 0; i < res->n_matches && rc == 0; i++) {
        if (!keep[i]) continue;
        ll_match m = res->matches[i];
        while (sentence + 1 < n_sentences && sentences[sentence].end <= m.from) sentence++;
        while (sentence > 0 && sentences[sentence].start > m.from) sentence--;
        rc = adjust_match(lang, res, &m, text, n_sentences ? &sentences[sentence] : NULL, &o);
        res->match_rules[out] = res->match_rules[i];
        res->matches[out++] = m;
    }
    res->n_matches = out;
    free(keep);
    return rc;
}

/* RuleMatch.trimMatchEnds(): words at the ends that all the suggestions keep. */
int ll_catalan_trim_match(ll_result *res, ll_match *m, const char *text) {
    size_t n = m->suggestion_count, cut_start = 0, cut_end = 0;
    if (n == 0 || m->to <= m->from) return 0;
    const char *error = text + m->from;
    size_t start = 0, end = m->to - m->from;
    for (int changed = 1; changed;) {
        changed = 0;
        size_t space = end;
        while (space > start && error[space - 1] != ' ') space--;
        if (space > start + 1) { /* error[space - 1] is the last space, not the first character */
            size_t l = end - space + 1;
            int all = 1;
            for (size_t i = 0; i < n && all; i++) {
                size_t sl = strlen(m->suggestions[i]);
                all = sl >= cut_start + cut_end + l && memcmp(m->suggestions[i] + sl - cut_end - l, error + space - 1, l) == 0;
            }
            if (all) {
                cut_end += l;
                end = space - 1;
                changed = 1;
            }
        }
        space = start;
        while (space < end && error[space] != ' ') space++;
        if (space < end && space > start) {
            size_t l = space - start + 1;
            int all = 1;
            for (size_t i = 0; i < n && all; i++) {
                size_t sl = strlen(m->suggestions[i]);
                all = sl >= cut_start + cut_end + l && memcmp(m->suggestions[i] + cut_start, error + start, l) == 0;
            }
            if (all) {
                cut_start += l;
                start = space + 1;
                changed = 1;
            }
        }
    }
    if (cut_start == 0 && cut_end == 0) return 0;
    const char **out = (const char **)ll_arena_alloc(&res->arena, n * sizeof(*out));
    if (!out) return -1;
    for (size_t i = 0; i < n; i++) {
        char *s = ll_arena_strdup(&res->arena, m->suggestions[i] + cut_start);
        if (!s) return -1;
        s[strlen(s) - cut_end] = '\0';
        out[i] = s;
    }
    m->suggestions = out;
    m->to = m->from + end;
    m->from += start;
    return 0;
}
