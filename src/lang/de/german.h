#ifndef LL_GERMAN_H
#define LL_GERMAN_H

#include "core/internal.h"

/* Everything that depends on the variant (GermanyGerman, AustrianGerman and
 * SwissGerman classes; plain "de" is the German class). */
typedef struct ll_de_variant {
    const char *code;
    const char *rules_dir;  /* extra grammar.xml; NULL = none */
    const char *spell_dict; /* base name under hunspell/; NULL = no spelling rule */
    const char *spell_rule_id;
    const char *spell_words; /* extra list under hunspell/ */
    int is_swiss;
} ll_de_variant;

typedef struct ll_german_chunker ll_german_chunker;
ll_german_chunker *ll_german_chunker_new(void);
void ll_german_chunker_free(ll_german_chunker *c);

typedef struct ll_german_antipatterns ll_german_antipatterns; /* german_native.c */

/* lang->state */
typedef struct ll_german {
    const ll_de_variant *variant;
    /* jWordSplitter */
    ll_strmap compound_words;           /* value: 1 = own list, 2 = added by LanguageTool */
    ll_strmap compound_exceptions;      /* value: ll_strvec* */
    /* GermanTagger.ExpansionInfos */
    ll_strmap verbs, noun_verbs, genitive_verbs, adjectives;
    ll_strmap verb_forms; /* cache of ll_german_verb_forms(), only while loading */
    ll_german_chunker *chunker;
    ll_german_antipatterns *antipatterns; /* owned by the language's arena */
} ll_german;

ll_german *ll_german_state(const ll_language *lang);
const ll_de_variant *ll_german_variant(const ll_language *lang);

/* German compound splitting (GermanCompoundTokenizer). */
int ll_german_compound_init(ll_german *g, const char *data_dir, char *err, size_t errsz);
void ll_german_compound_free(ll_german *g);
/* Appends the parts of word to out: the word itself if it cannot be split. */
void ll_german_split(const ll_german *g, const char *word, int strict, ll_strvec *out);
/* AbstractWordSplitter.getAllSplits(); every split is a ll_strvec. */
typedef struct ll_german_splits {
    ll_strvec *items;
    size_t n, cap;
} ll_german_splits;
void ll_german_all_splits(const ll_german *g, const char *word, ll_german_splits *out);
void ll_german_splits_free(ll_german_splits *s);

int ll_german_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out);

/* GermanTagger */
typedef struct ll_de_readings {
    ll_reading *items;
    size_t n, cap;
} ll_de_readings;
int ll_german_tagger_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);
void ll_german_tagger_free(ll_german *g);
int ll_german_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n);
/* words: the sentence's tokens, whitespace included; out: one list per word. */
int ll_german_tag_words(ll_language *lang, const char *const *words, size_t n, int ignore_case,
                        ll_de_readings *out);
int ll_german_tag_sentence(ll_language *lang, const ll_raw_token *raw, size_t n_raw, const char *text,
                           size_t text_start, size_t text_end, ll_reading **out, size_t *out_n);
/* GermanTagger.lookup(): 1 if the word itself (not a lowercase variant) has tags. */
int ll_german_lookup(ll_language *lang, const char *word, ll_de_readings *out);
void ll_german_readings_free(ll_de_readings *r);
/* All the forms of a verb: GermanSynthesizer.synthesizeForPosTags(). Only while loading. */
void ll_german_verb_forms(ll_language *lang, const char *verb, ll_strvec *out);
void ll_german_verb_forms_free(ll_german *g);

void ll_german_synth_init(ll_language *lang);
int ll_german_chunk_sentence(ll_language *lang, ll_sentence *s);

/* GermanSpellerRule */
int ll_german_spelling_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_german_has_speller(const ll_language *lang);
int ll_german_is_misspelled(ll_language *lang, const char *word);
void ll_german_get_suggestions(ll_language *lang, const char *word, ll_strvec *out);
/* LineExpander: "Wort/ES", "vor_gehen", "Bäcker_in". */
void ll_german_expand_line(ll_language *lang, const char *line, ll_strvec *out);

/* Rule filters */
int ll_german_filter_is_supported(const char *cls);
int ll_german_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text, const ll_raw_match *m,
                           ll_rule_match *rm, ll_language *lang);
int ll_german_filters_load(ll_language *lang, const char *data_dir, char *err, size_t errsz);
void ll_german_filters_free(ll_language *lang);
void ll_german_multitoken_lines(ll_language *lang, const char *line, ll_strvec *out);

int ll_german_priority_for_id(ll_language *lang, const char *id);

/* Java string helpers */
int ll_de_starts(const char *s, const char *prefix);
int ll_de_ends(const char *s, const char *suffix);
int ll_de_starts_any(const char *s, const char *const *prefixes);
int ll_de_contains_any(const char *s, const char *const *parts);
int ll_de_equals_any(const char *s, const char *const *words);
char *ll_de_join(const char *a, const char *b);

#endif
