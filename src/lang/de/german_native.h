#ifndef LL_GERMAN_NATIVE_H
#define LL_GERMAN_NATIVE_H

#include "lang/de/german.h"

/* Helpers for the ports of the German Java rules (AnalyzedTokenReadings). */

/* hasPosTagStartingWith() */
int ll_de_tok_pos(const ll_token *t, const char *prefix);
/* hasPosTag() */
int ll_de_tok_pos_is(const ll_token *t, const char *tag);
/* hasPartialPosTag() */
int ll_de_tok_pos_part(const ll_token *t, const char *part);
int ll_de_tok_lemma(const ll_token *t, const char *lemma);
/* isPosTagUnknown() */
int ll_de_tok_unknown(const ll_token *t);
/* isTagged() */
int ll_de_tok_tagged(const ll_token *t);
/* The text ends with whitespace after this sentence. LanguageTool puts PARA_END on it,
 * so that getTokensWithoutWhitespace() returns it as the last token. */
int ll_de_has_final_space(const ll_token *tokens, size_t n, const char *text);

/* The tokens of a sentence as LanguageTool's getTokensWithoutWhitespace() has them, with the immunization of a rule. */
typedef struct ll_de_view {
    ll_token *t;
    size_t n;
    /* private */
    ll_language *lang;
    ll_de_antipatterns set;
    ll_token *tokens, *copy;
    size_t n_tokens;
    unsigned char *immune;
} ll_de_view;
int ll_de_view_init(ll_de_view *v, ll_language *lang, ll_de_antipatterns set, ll_token *tokens, size_t n_tokens,
                    const char *text);
void ll_de_view_free(ll_de_view *v);
/* isImmunized(); runs the antipatterns the first time. */
int ll_de_immune(ll_de_view *v, size_t i);

/* GermanToken.POSType */
typedef enum ll_de_word_type {
    LL_DE_OTHER,
    LL_DE_NOUN,
    LL_DE_VERB,
    LL_DE_ADJECTIVE,
    LL_DE_DETERMINER,
    LL_DE_PRONOUN,
    LL_DE_PARTICIPLE,
    LL_DE_PROPER_NOUN
} ll_de_word_type;
/* GermanHelper.hasReadingOfType() */
int ll_de_tok_type(const ll_token *t, ll_de_word_type type);

/* equalsAny() that ignores case */
int ll_de_fold_any(const char *s, const char *const *words);
int ll_de_levenshtein(const char *a, const char *b);

int ll_german_agreement_rules_init(ll_language *lang, char *err, size_t errsz);
int ll_german_case_rule_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_german_verb_rules_init(ll_language *lang, char *err, size_t errsz);
int ll_german_comma_rules_init(ll_language *lang, char *err, size_t errsz);
int ll_german_style_rules_init(ll_language *lang, char *err, size_t errsz);

#endif
