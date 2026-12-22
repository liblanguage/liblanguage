#ifndef LL_PORTUGUESE_H
#define LL_PORTUGUESE_H

#include "core/internal.h"

/* Everything that depends on the variant (Portuguese, BrazilianPortuguese,
 * PortugalPortuguese, AngolaPortuguese and MozambiquePortuguese classes). */
typedef struct ll_pt_variant {
    const char *code;
    const char *rules_dir;   /* variant grammar.xml/style.xml and word lists; NULL = none */
    const char *spell_dict;  /* base name under spelling/ */
    const char *spell_rule_id;
    int is_brazilian;
    int is_european;         /* pt-PT itself */
    int is_pre_reform;       /* pt-AO, pt-MZ */
} ll_pt_variant;

const ll_pt_variant *ll_portuguese_variant(const ll_language *lang);

int ll_portuguese_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out);
int ll_portuguese_prepare_token(ll_language *lang, const char *word, const char *prev,
                                const char *next, char **out_lookup, int *out_typo_apostrophe);
int ll_portuguese_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n);
/* PortugueseTagger.tag(word).isTagged() */
int ll_portuguese_is_tagged(ll_language *lang, const char *word);
int ll_portuguese_priority_for_id(ll_language *lang, const char *id);

void ll_portuguese_synth_init(ll_synth_dict *synth);

int ll_portuguese_filter_is_supported(const char *cls);
int ll_portuguese_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                               const ll_raw_match *m, ll_rule_match *rm, ll_language *lang);
int ll_portuguese_filters_load(ll_language *lang, const char *data_dir, char *err, size_t errsz);
void ll_portuguese_filters_free(ll_language *lang);

char *ll_portuguese_prepare_line(ll_language *lang, const char *line);
int ll_portuguese_spelling_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_portuguese_native_rules_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);

#endif
