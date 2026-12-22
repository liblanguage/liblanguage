#ifndef LL_FILTER_UTIL_H
#define LL_FILTER_UTIL_H

#include "core/internal.h"

/* Rule filters shared by several languages, and helpers to write filters.
 * A filter returns 1 to keep the match. */

typedef struct {
    const ll_token *tokens;
    int n_tokens;
    const char *text;
    const ll_raw_match *m; /* NULL for <regexp> rules */
    const ll_rule *rule;
    ll_rule_match *rm;
    ll_language *lang;
    const ll_filter_args *args;
} ll_filter_ctx;

typedef struct {
    const char *cls;
    int (*apply)(ll_filter_ctx *c);
    int raw_args; /* also used by <regexp> rules: arguments are not "key:value" pairs */
} ll_filter_def;

int ll_filter_table_has(const ll_filter_def *defs, size_t n, const char *cls);
int ll_filter_table_apply(const ll_filter_def *defs, size_t n, ll_rule *rule, ll_token *tokens, size_t n_tokens,
                          const char *text, const ll_raw_match *m, ll_rule_match *rm, ll_language *lang);

const char *ll_filter_ctx_arg(const ll_filter_ctx *c, const char *key);
/* Takes over the strings of v. */
void ll_filter_set_suggestions(ll_rule_match *rm, ll_strvec *v);
/* Fills in {suggestion}, {Suggestion} and {SUGGESTION}. */
char *ll_filter_fill_suggestion(const char *pattern, const char *word);
int ll_filter_full_match(const char *pattern, const char *s);
/* Integer.parseInt() for the non-negative numbers found in text. */
int ll_filter_parse_int(const char *s, int *out);
int ll_strvec_contains(const ll_strvec *v, const char *s);
char *ll_str_replace_all(const char *s, const char *from, const char *to);
/* SymSpell EditDistance with the Damerau algorithm; -1 when over max_dist (< 0: no limit). */
int ll_filter_damerau(const char *base, const char *s2, int max_dist);

/* AbstractDateCheckWithSuggestionsFilter and the other date filters. */
typedef struct {
    const char *const *weekday_prefixes; /* lower case, longest match first */
    const int *weekday_numbers;          /* 0 = Sunday, one per prefix */
    int n_weekday_prefixes;
    const char *const *month_prefixes; /* lower case */
    const int *month_numbers;
    int n_month_prefixes;
    const char *const *weekdays; /* seven names, Sunday first */
    const char *wrong_year;      /* message with {currentYear} */
    char *(*adjust)(char *suggestion); /* optional; owns its argument */
} ll_date_locale;

int ll_filter_date_check(ll_filter_ctx *c, const ll_date_locale *loc);
int ll_filter_future_date(ll_filter_ctx *c, const ll_date_locale *loc);
int ll_filter_new_year_date(ll_filter_ctx *c, const ll_date_locale *loc);
int ll_filter_ymd_new_year_date(ll_filter_ctx *c, const ll_date_locale *loc);
int ll_filter_date_range(ll_filter_ctx *c);

/* AbstractAdvancedSynthesizerFilter. Optional: skip_form is isSuggestionException(), and
 * new_lemma is getNewLemma(), for newLemma:_... arguments. Returns 2 when there are no
 * forms and the match is kept as it was. */
int ll_filter_advanced_synthesizer(ll_filter_ctx *c, int (*skip_form)(const char *form, const char *tag),
                                   const char *(*new_lemma)(const char *lemma));

int ll_filter_add_commas(ll_filter_ctx *c);      /* AddCommasFilter */
int ll_filter_apostrophe_type(ll_filter_ctx *c); /* ApostropheTypeFilter */
int ll_filter_suppress_if_any(ll_filter_ctx *c); /* SuppressIfAnyRuleMatchesFilter */

/* MultitokenSpellerFilter */
int ll_filter_multitoken_speller(ll_filter_ctx *c, int (*is_misspelled)(ll_language *lang, const char *word));

#endif
