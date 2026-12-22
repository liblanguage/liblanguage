#include "lang/de/german.h"
#include "core/filter_util.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* German rule filters (org.languagetool.rules.de.*). LanguageTool always asks the
 * spelling rule of de-DE. Here it is the one of the loaded variant, which knows the
 * same words; the rules may still ask the Swiss one about a word with "ß". */

static char *swiss_spelling(const ll_language *lang, const char *word) {
    return ll_german_variant(lang)->is_swiss ? ll_str_replace_all(word, "ß", "ss") : NULL;
}

static int is_misspelled(ll_language *lang, const char *word) {
    char *swiss = swiss_spelling(lang, word);
    int bad = ll_german_is_misspelled(lang, swiss ? swiss : word);
    free(swiss);
    return bad;
}

static char *join(const char *a, const char *b, int lower_b) {
    char *lower = lower_b ? ll_utf8_tolower(b) : NULL;
    char *out = ll_de_join(a, lower ? lower : b);
    free(lower);
    return out;
}

/* ------------------------------------------------------------------ dates */

/* "Sonntag.," -> "Sonntag,"  "So," -> "So.," */
static char *adjust_date(char *s) {
    const char *comma = strchr(s, ','), *dot_comma = strstr(s, ".,");
    char *out = NULL;
    if (dot_comma && ll_utf8_len(s) - ll_utf8_len(dot_comma) > 5 && ll_utf8_len(s) - ll_utf8_len(dot_comma) < 12)
        out = ll_str_replace_all(s, ".,", ",");
    else if (!dot_comma && comma && comma > s && comma - s < 5)
        out = ll_str_replace_all(s, ",", ".,");
    if (!out) return s;
    free(s);
    return out;
}

static const ll_date_locale de_dates = {
    .weekday_prefixes = (const char *const[]){"sonnabend", "so", "mo", "di", "mi", "do", "fr", "sa"},
    .weekday_numbers = (const int[]){6, 0, 1, 2, 3, 4, 5, 6},
    .n_weekday_prefixes = 8,
    .month_prefixes = (const char *const[]){"jän", "jan", "feb", "mär", "apr", "mai", "jun", "jul", "aug", "sep",
                                            "okt", "nov", "dez"},
    .month_numbers = (const int[]){1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12},
    .n_month_prefixes = 13,
    .weekdays = (const char *const[]){"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag",
                                      "Samstag"},
    .wrong_year = "Dieses Datum stimmt nicht mit dem Tag überein. Meinten Sie \"{currentYear}\"?",
    .adjust = adjust_date,
};

static int date_check(ll_filter_ctx *c) { return ll_filter_date_check(c, &de_dates); }
static int future_date(ll_filter_ctx *c) { return ll_filter_future_date(c, &de_dates); }
static int new_year_date(ll_filter_ctx *c) { return ll_filter_new_year_date(c, &de_dates); }
static int ymd_new_year_date(ll_filter_ctx *c) { return ll_filter_ymd_new_year_date(c, &de_dates); }

/* -------------------------------------------------------------- compounds */

static int remove_unknown_compounds(ll_filter_ctx *c) {
    const char *a = ll_filter_ctx_arg(c, "part1"), *b = ll_filter_ctx_arg(c, "part2");
    if (!a || !b || !ll_german_has_speller(c->lang)) return 0;
    char *compound = join(a, b, 1);
    int keep = compound && !is_misspelled(c->lang, compound);
    free(compound);
    return keep;
}

static int valid_word(ll_filter_ctx *c) {
    const char *a = ll_filter_ctx_arg(c, "word1"), *b = ll_filter_ctx_arg(c, "word2");
    if (!a || !b || !ll_german_has_speller(c->lang)) return 0;
    char *word1 = join(a, b, 0), *word2 = join(a, b, 1);
    int keep = word1 && word2 && is_misspelled(c->lang, word1) && is_misspelled(c->lang, word2);
    free(word1);
    free(word2);
    return keep;
}

static char *capitalize(const char *s) {
    char *lower = ll_utf8_tolower(s), *out = lower ? ll_utf8_upper_first(lower) : NULL;
    free(lower);
    return out;
}

static int has_free_case(const char *s) { return !ll_is_mixed_case_word(s) && !ll_is_all_uppercase(s); }

static int potential_compound(ll_filter_ctx *c) {
    const char *a = ll_filter_ctx_arg(c, "part1"), *b = ll_filter_ctx_arg(c, "part2");
    if (!a || !b) return 0;
    char *first = has_free_case(a) ? capitalize(a) : strdup(a);
    char *second = has_free_case(b) ? capitalize(b) : strdup(b);
    char *joined = first ? join(first, b, has_free_case(b)) : NULL;
    char *hyphen = first ? ll_de_join(first, "-") : NULL;
    char *hyphenated = hyphen && second ? ll_de_join(hyphen, second) : NULL;
    ll_strvec v = {0};
    if (joined && hyphenated) {
        char *swiss = swiss_spelling(c->lang, joined);
        int ok = !ll_spelling_check_word(c->lang, swiss ? swiss : joined);
        free(swiss);
        if (!ok || ll_utf8_len(joined) > 20) ll_strvec_push(&v, hyphenated);
        if (ok) ll_strvec_push(&v, joined);
    }
    free(first);
    free(second);
    free(joined);
    free(hyphen);
    free(hyphenated);
    if (v.n == 0) return 0;
    ll_filter_set_suggestions(c->rm, &v);
    return 1;
}

static int compound_check(ll_filter_ctx *c) {
    const char *a = ll_filter_ctx_arg(c, "part1"), *b = ll_filter_ctx_arg(c, "part2");
    if (!a || !b) return 0;
    char *la = ll_utf8_tolower(a), *key = la ? ll_de_join(la, ";") : NULL, *pair = key ? join(key, b, 1) : NULL;
    int keep = pair && ll_strmap_get((const ll_strmap *)c->lang->filter_state, pair) != NULL;
    free(la);
    free(key);
    free(pair);
    return keep;
}

/* ------------------------------------------------------------------ words */

static int number_in_word(ll_filter_ctx *c) {
    const char *word = ll_filter_ctx_arg(c, "word");
    if (!word || !ll_german_has_speller(c->lang)) return 0;
    char *with_o = ll_str_replace_all(word, "0", "o"), *plain = strdup(word), *o = plain;
    ll_strvec v = {0};
    if (with_o && plain) {
        for (const char *p = word; *p; p++)
            if (*p < '0' || *p > '9') *o++ = *p;
        *o = '\0';
        if (strcmp(with_o, word) != 0 && !is_misspelled(c->lang, with_o)) ll_strvec_push(&v, with_o);
        if (!is_misspelled(c->lang, plain)) ll_strvec_push(&v, plain);
        if (v.n == 0) ll_german_get_suggestions(c->lang, plain, &v);
    }
    free(with_o);
    free(plain);
    if (v.n == 0) return 0;
    ll_filter_set_suggestions(c->rm, &v);
    return 1;
}

static int is_genitive_or_prefix(const char *original, const char *candidate) {
    size_t n = strlen(candidate);
    return strncmp(original, candidate, n) == 0 && (original[n] == 's' || original[n] == '-') && !original[n + 1];
}

static int multitoken_speller(ll_filter_ctx *c) {
    return ll_filter_multitoken_speller(c, is_misspelled);
}

static int advanced_synthesizer(ll_filter_ctx *c) { return ll_filter_advanced_synthesizer(c, NULL, NULL); }

/* ------------------------------------------------------------ InsertComma */

static int has_tag(const ll_de_readings *r, const char *start) {
    for (size_t i = 0; i < r->n; i++)
        if (r->items[i].pos && ll_de_starts(r->items[i].pos, start)) return 1;
    return 0;
}

static int token_has_tag(const ll_token *t, const char *start) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].pos && ll_de_starts(t->readings[i].pos, start)) return 1;
    return 0;
}

/* The words with a comma after the first `after` of them, or NULL. */
static char *with_comma(const ll_strvec *w, size_t after) {
    size_t len = 2;
    for (size_t i = 0; i < w->n; i++) len += strlen(w->items[i]) + 1;
    char *out = (char *)calloc(len, 1);
    for (size_t i = 0; out && i < w->n; i++) {
        if (i) strcat(out, " ");
        strcat(out, w->items[i]);
        if (i + 1 == after) strcat(out, ",");
    }
    return out;
}

/* Number of words before the comma, 0 = no suggestion. */
static size_t comma_position(const ll_filter_ctx *c, const ll_strvec *w, const ll_de_readings *t) {
    static const char *const determiners[] = {"der", "die", "das", "seine", "ihre", "deine", "unsere", "meine",
                                              "folgender", "dieser", NULL};
    static const char *const think[] = {"denke", "dachte", "glaube", "schätze", "vermute", "behaupte", NULL};
    static const char *const prepositions[] = {"bei", "für", "mit", NULL};
    static const char *const pronouns[] = {"Dir", "iir", "Dich", "dich", "Euer", "euer", "Euch", "euch", NULL}; /* sic */
    static const char *const say[] = {"Sag", "sag", "Sagt", "sagt", NULL};
    int verb = has_tag(&t[0], "VER:"), first = c->m->first_match;
    if (w->n == 2) return 1;
    if (w->n == 3) {
        if (verb && has_tag(&t[1], "PRO:PER:")) return 1;
        if (ll_de_equals_any(w->items[0], say) && strcmp(w->items[1], "mal") == 0 && has_tag(&t[2], "VER:")) return 2;
        return verb && has_tag(&t[1], "ADV:") && has_tag(&t[2], "VER:") ? 1 : 0;
    }
    if (w->n < 4 || w->n > 7) return 0;
    if (first > 2 && !(first == 3 && token_has_tag(&c->tokens[1], "ADV:"))) return 0;
    if (w->n == 5 && verb && has_tag(&t[1], "ART:") && has_tag(&t[2], "SUB:") && has_tag(&t[3], "SUB:") &&
        has_tag(&t[4], "VER:"))
        return 4;
    if (w->n == 4 && first < c->m->last_match && token_has_tag(&c->tokens[first], "VER:") &&
        ll_de_equals_any(c->tokens[first + 1].text, determiners))
        return 1;
    if (verb && has_tag(&t[1], "PRO:POS:") && has_tag(&t[2], "SUB:")) return 1;
    if (verb && has_tag(&t[1], "PRO:PER:") && has_tag(&t[2], "ADV:INR")) return 2;
    if (verb && has_tag(&t[1], "PRO:POS:") && has_tag(&t[2], "ADJ:")) return 1;
    if (ll_de_equals_any(w->items[0], think) && has_tag(&t[1], "PRO:DEM:") && has_tag(&t[2], "SUB:")) return 1;
    if (first == 1 && ll_de_equals_any(w->items[1], prepositions) && ll_de_equals_any(w->items[2], pronouns) &&
        has_tag(&t[3], "VER:"))
        return 1;
    return 0;
}

static int insert_comma(ll_filter_ctx *c) {
    ll_strvec out = {0};
    for (size_t i = 0; i < c->rm->n_suggestions; i++) {
        ll_strvec words = {0};
        char *copy = strdup(c->rm->suggestions[i]), *save = NULL;
        for (char *p = copy ? strtok_r(copy, " \t\r\n", &save) : NULL; p; p = strtok_r(NULL, " \t\r\n", &save))
            ll_strvec_push(&words, p);
        free(copy);
        ll_de_readings tags[7];
        memset(tags, 0, sizeof(tags));
        size_t n = words.n < 7 ? words.n : 7;
        for (size_t k = 0; k < n; k++) {
            const char *word = words.items[k];
            ll_german_tag_words(c->lang, &word, 1, 1, &tags[k]);
        }
        size_t after = comma_position(c, &words, tags);
        char *s = after ? with_comma(&words, after) : NULL;
        if (s && after == 4) *strrchr(s, ' ') = '\0'; /* the last word is dropped, as in LanguageTool */
        if (s) ll_strvec_push_owned(&out, s);
        for (size_t k = 0; k < n; k++) ll_german_readings_free(&tags[k]);
        ll_strvec_free(&words);
    }
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

/* -------------------------------------------------------------- dispatch */

static const ll_filter_def de_filters[] = {
    {"org.languagetool.rules.DateRangeChecker", ll_filter_date_range, 0},
    {"org.languagetool.rules.spelling.multitoken.MultitokenSpellerFilter", multitoken_speller, 1},
    {"org.languagetool.rules.de.AdvancedSynthesizerFilter", advanced_synthesizer, 0},
    {"org.languagetool.rules.de.CompoundCheckFilter", compound_check, 0},
    {"org.languagetool.rules.de.DateCheckFilter", date_check, 0},
    {"org.languagetool.rules.de.FutureDateFilter", future_date, 0},
    {"org.languagetool.rules.de.GermanNumberInWordFilter", number_in_word, 0},
    {"org.languagetool.rules.de.InsertCommaFilter", insert_comma, 0},
    {"org.languagetool.rules.de.NewYearDateFilter", new_year_date, 0},
    {"org.languagetool.rules.de.PotentialCompoundFilter", potential_compound, 0},
    {"org.languagetool.rules.de.RemoveUnknownCompoundsFilter", remove_unknown_compounds, 0},
    {"org.languagetool.rules.de.ValidWordFilter", valid_word, 0},
    {"org.languagetool.rules.de.YMDNewYearDateFilter", ymd_new_year_date, 0},
};
#define N_FILTERS (sizeof(de_filters) / sizeof(de_filters[0]))

int ll_german_filter_is_supported(const char *cls) { return ll_filter_table_has(de_filters, N_FILTERS, cls); }

int ll_german_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text, const ll_raw_match *m,
                           ll_rule_match *rm, ll_language *lang) {
    return ll_filter_table_apply(de_filters, N_FILTERS, rule, tokens, n_tokens, text, m, rm, lang);
}

/* --------------------------------------------------------------- loading */

/* German.prepareLineForSpeller() */
void ll_german_multitoken_lines(ll_language *lang, const char *line, ll_strvec *out) {
    (void)lang;
    size_t n = strcspn(line, "/");
    char *form = strndup(line, n);
    const char *tag = line[n] ? line + n + 1 : "";
    if (form) {
        ll_strvec_push(out, form);
        for (const char *p = "ESN"; *p && !strchr(tag, '/'); p++) {
            char suffix[2] = {(char)(*p - 'A' + 'a'), 0};
            if (strchr(tag, *p)) ll_strvec_push_owned(out, ll_de_join(form, suffix));
        }
    }
    free(form);
}

int ll_german_filters_load(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    static const char *const names[] = {"multitoken-suggest.txt", "spelling_global.txt", "hunspell/spelling.txt"};
    char paths[4][4096];
    const char *lists[3];
    for (int i = 0; i < 3; i++) {
        snprintf(paths[i], sizeof(paths[i]), "%s/%s", data_dir, names[i]);
        lists[i] = paths[i];
    }
    lang->multitoken = ll_multitoken_new(lists, 3, lang, err, errsz);
    if (!lang->multitoken) return -1;
    ll_multitoken_set_exception(lang->multitoken, is_genitive_or_prefix);

    ll_strmap *compounds = (ll_strmap *)calloc(1, sizeof(*compounds)); /* "first;second" */
    char *content = NULL, *save = NULL;
    if (!compounds) return -1;
    ll_strmap_init(compounds);
    lang->filter_state = compounds;
    snprintf(paths[3], sizeof(paths[3]), "%s/addedCompound.txt", data_dir);
    if (ll_read_file(paths[3], &content, NULL, err, errsz) != 0) return -1;
    char *lower = ll_utf8_tolower(content);
    free(content);
    for (char *line = lower ? strtok_r(lower, "\r\n", &save) : NULL; line; line = strtok_r(NULL, "\r\n", &save)) {
        line[strcspn(line, "#")] = '\0';
        char *o = line; /* the parts are trimmed */
        for (const char *p = line; *p; p++)
            if (*p != ' ' && *p != '\t') *o++ = *p;
        *o = '\0';
        if (*line) ll_strmap_put(compounds, line, lang, NULL);
    }
    free(lower);
    return 0;
}

void ll_german_filters_free(ll_language *lang) {
    if (!lang->filter_state) return;
    ll_strmap_free((ll_strmap *)lang->filter_state, NULL);
    free(lang->filter_state);
    lang->filter_state = NULL;
}
