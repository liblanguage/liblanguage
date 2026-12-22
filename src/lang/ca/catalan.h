#ifndef LL_CATALAN_H
#define LL_CATALAN_H

#include "core/filter_util.h"
#include "core/internal.h"

/* What depends on the variant (Catalan, ValencianCatalan and BalearicCatalan classes). */
typedef struct ll_ca_variant {
    const char *code;
    const char *rules_dir; /* variant grammar.xml; NULL = none */
    const char *verb_tags; /* last character of the verb tags of the region */
    int is_valencian;
    const char *const *enabled;  /* getDefaultEnabledRulesForVariant() */
    const char *const *disabled; /* getDefaultDisabledRulesForVariant() */
} ll_ca_variant;

const ll_ca_variant *ll_catalan_variant(const ll_language *lang);

/* Constant patterns of the language pack, compiled when it is loaded. */
#define LL_CA_VOWELS "aeiouàèéíòóú"
#define LL_CA_REGEXES(X)                                                                                              \
    /* tokenizer */                                                                                                   \
    X(APOSTROPHE_WORD, "([lnmtsd]['’])([^'’\\-]*)", 1, 1)                                                             \
    X(THREE_PRONOUNS_APOS, "([lnmtsd]['’])(.{2,})" LL_CA_PF LL_CA_PF LL_CA_PF, 1, 1)                                  \
    X(THREE_PRONOUNS, "(.{2,})" LL_CA_PF LL_CA_PF LL_CA_PF, 1, 1)                                                     \
    X(TWO_PRONOUNS_APOS, "([lnmtsd]['’])(.{2,})" LL_CA_PF LL_CA_PF, 1, 1)                                             \
    X(TWO_PRONOUNS, "(.{2,})" LL_CA_PF LL_CA_PF, 1, 1)                                                                \
    X(ONE_PRONOUN_APOS, "([lnmtsd]['’])(.{2,})" LL_CA_PF, 1, 1)                                                       \
    X(ONE_PRONOUN, "(.+[^wo])" LL_CA_PF, 1, 1)                                                                        \
    X(APOSTROPHE_ANY, "([lnmtsd]['’])(.*)", 1, 1)                                                                     \
    X(HYPHEN_L, "([\\p{L}]+)(-)([Ll]['’])([\\p{L}]+)", 1, 1)                                                          \
    /* Catalan.adaptSuggestion() and adjustCatalanMatch() */                                                          \
    X(CONTRACTIONS, "\\b([Aa]|[DdPp]e)r? e(ls?)\\b", 0, 0)                                                            \
    X(APOSTROPHES1, "\\b([LDNSTMldnstm]['’]) ", 0, 0)                                                                 \
    X(APOSTROPHES2, "\\b([mtlsn])['’]([^1haeiouáàèéíòóúA-ZÀÈÉÍÒÓÚ“«\"])", 0, 0)                                       \
    X(APOSTROPHES3, "\\be?([mtsldn])e? (h[aeio]|h?[aeiouàèéíòóú][a-zàèéíòóúïüç])", 1, 0)                              \
    X(APOSTROPHES4, "\\b(l)a ([aeoàúèéí][^ ])", 1, 0)                                                                 \
    X(APOSTROPHES5, "\\b([mts]e) (['’])", 1, 0)                                                                       \
    X(APOSTROPHES6, "\\bs'e(ns|ls)\\b", 1, 0)                                                                         \
    X(APOSTROPHES7, "\\b(de|a)l (h?[aeoàúèéí][^ ])", 1, 0)                                                            \
    X(APOSTROPHES8, "\\b([MTLSN])['’]([^1haeiouáàèéíòóúA-ZÀÈÉÍÒÓÚ“«\"])", 0, 0)                                       \
    X(APOSTROPHES9, "\\b([Dd])['’]([^1haeiouáàèéíòóúA-ZÀÈÉÍÒÓÚ“«\"])", 0, 0)                                          \
    X(REMOVE_SPACES, "\\b(a|de|pe) (ls?)(?!['’])\\b", 1, 0)                                                           \
    X(POSSESSIVE_LOWER, "\\b([mtsMTS]e)v(a|es)\\b", 0, 0)                                                             \
    X(POSSESSIVE_UPPER, "\\b([MTS]E)V(A|ES)\\b", 0, 0)                                                                \
    X(OLD_DIACRITICS, "\\b(sóc|dóna|dónes|vénen|véns|fóra|adéu|féu|desféu|vés|contrapèl)\\b", 1, 0)                 \
    /* PronomsFeblesHelper and ApostophationHelper */                                                                 \
    X(VOWEL_START, "[Hh]?[aeiouAEIOUàèéíòóú].*", 0, 1)                                                                \
    X(REFLEXIVE_IN, ".*([mts][e']|[e'][mts]|vos|us|ens|-nos|-vos).*", 0, 1)                                           \
    X(WRONG_DE, ".*[dD]'[^aeiouhAEIOUH].*", 0, 1)                                                                     \
    X(MISSING_APOSTROPHE, "(.*)\\b[eE]([stmSTM]) ([hH]?[aeiouhAEIOUH].*)", 0, 1)                                      \
    X(WRONG_APOSTROPHE, "([mtsMTS])'([^aeiouhAEIOUH].*)", 0, 1)                                                       \
    X(WRONG_HYPHEN, "(.*)(-[stmSTM])[eE]-([hH][oiOI])", 0, 1)                                                         \
    X(MASC_APOS, "h?[aeiouàèéíòóú].*", 1, 1)                                                                          \
    X(MASC_NO_APOS, "h?[ui][aeioàèéóò].+", 1, 1)                                                                      \
    X(FEM_APOS, "h?[aeoàèéíòóú].*|h?[ui][^aeiouàèéíòóúüï]+[aeiou][ns]?|urbs", 1, 1)                                   \
    X(FEM_NO_APOS, "host|ira|inxa", 1, 1)                                                                             \
    X(ASPIRATED, LL_CA_ASPIRATED, 1, 1)                                                                               \
    /* speller */                                                                                                     \
    X(SPLIT_VERB, "([lnts])[90]?(h?[aeiouàéèíòóú].*)", 1, 1)                                                          \
    X(SPLIT_VERB_M, "(m)[90]?(h?[aeiouàéèíòóú].*)", 1, 1)                                                             \
    X(SPLIT_SINGULAR, "([ld])[90]?(h?[aeiouàéèíòóú]...+)", 1, 1)                                                      \
    X(SPLIT_PLURAL, "(d)[90]?(h?[aeiouàéèíòóú].+)", 1, 1)                                                             \
    X(SPLIT_PRONOUN, "(...+[aei])[90]?(l|ls|m|ns|n|t)", 1, 1)                                                         \
    X(SPLIT_PRONOUN_S, "(.+e)[90]?(s)", 1, 1)                                                                         \
    X(SPLIT_HYPHEN, "([\\p{L}·]+)[’']?(hi|ho|la|les|li|lo|los|me|ne|nos|se|te|vos)", 1, 1)                            \
    X(SPLIT_GERUND, "([\\p{L}·]+n)(hi|ho|la|les|li|lo|los|me|ne|nos|se|te|vos)", 1, 1)                                \
    /* FindSuggestionsFilter */                                                                                       \
    X(ELA_GEMINADA, "([lL])[.•⋅∙\xEF\x83\x97\\-]([lL])", 0, 0)

extern const char LL_CA_ASPIRATED[];

/* All the forms of the weak pronouns after a verb. */
#define LL_CA_PF                                                                                                      \
    "(['’]en|['’]hi|['’]ho|['’]l|['’]ls|['’]m|['’]n|['’]ns|['’]s|['’]t|-el|-els|-em|-en|-ens|-hi|-ho|-l|-la|-les|-li" \
    "|-lo|-los|-m|-me|-n|-ne|-nos|-s|-se|-t|-te|-us|-vos)"

typedef enum {
#define X(name, pattern, icase, full) CA_RE_##name,
    LL_CA_REGEXES(X)
#undef X
        CA_RE_COUNT
} ll_ca_regex_id;

typedef struct ll_ca_state {
    ll_regex_pool pool;
    ll_regex *re[CA_RE_COUNT];
    ll_strmap wrong_verbs;    /* replace_verbs.txt: infinitive -> ll_strvec* of replacements */
    ll_speller *multitoken;   /* ca-ES_spelling_multitoken.dict */
} ll_ca_state;

static inline ll_ca_state *ll_ca_state_of(const ll_language *lang) { return (ll_ca_state *)lang->state; }
static inline const ll_regex *ll_ca_re(const ll_language *lang, ll_ca_regex_id id) {
    return ll_ca_state_of(lang)->re[id];
}

int ll_catalan_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out);
int ll_catalan_prepare_token(ll_language *lang, const char *word, const char *prev, const char *next,
                             char **out_lookup, int *out_typo_apostrophe);

int ll_catalan_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n);
/* CatalanTagger.INSTANCE_CAT.tag(word), whatever the variant is */
int ll_catalan_tag_word_general(ll_language *lang, const char *word, ll_reading **out, size_t *out_n);
/* Adds the _incorrect_verb_ chunk tags, which the tagger sets in LanguageTool. */
int ll_catalan_mark_incorrect_verbs(ll_language *lang, ll_sentence *s);
/* CatalanMultitokenDisambiguator */
int ll_catalan_multitoken_disambiguate(ll_language *lang, ll_sentence *s);

void ll_catalan_synth_init(ll_language *lang);
/* Soros: "[masculine|feminine|ordinal...] number"; malloc'd. */
char *ll_catalan_spell_number(const char *input);

int ll_catalan_priority_for_id(ll_language *lang, const char *id);

/* Catalan.adaptSuggestion(); malloc'd. */
char *ll_catalan_adapt_suggestion(ll_language *lang, const char *s, const char *original);

/* Catalan.filterRuleMatches() */
int ll_catalan_filter_matches(ll_language *lang, ll_result *res, const char *text, const ll_sentence *sentences,
                              size_t n_sentences, int (*is_enabled)(const void *ctx, const char *id), const void *ctx);
int ll_catalan_trim_match(ll_result *res, ll_match *m, const char *text);

char *ll_catalan_prepare_line(ll_language *lang, const char *line);
int ll_catalan_spelling_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);

/* ---- strings, verbs and pronouns of the filters (catalan_verbs.c) */

/* What a filter call works with; its strings live in the arena. */
typedef struct ll_ca_env {
    ll_language *lang;
    ll_arena arena;
    const ll_token *tokens;
    int n;
} ll_ca_env;

/* Concatenates strings up to a NULL. */
const char *ll_ca_cat(ll_ca_env *e, const char *first, ...);
#define CA_CAT(e, ...) ll_ca_cat(e, __VA_ARGS__, (const char *)NULL)
const char *ll_ca_keep(ll_ca_env *e, char *s); /* moves a malloc'd string to the arena; never NULL */
const char *ll_ca_lower(ll_ca_env *e, const char *s);
const char *ll_ca_upper_first(ll_ca_env *e, const char *s);
const char *ll_ca_preserve_case(ll_ca_env *e, const char *s, const char *model);
const char *ll_ca_replace(ll_ca_env *e, const char *s, const char *from, const char *to);
const char *ll_ca_plain(ll_ca_env *e, const char *s); /* without diacritics */
int ll_ca_same_letters(ll_ca_env *e, const char *a, const char *b); /* but for case and diacritics */
const char *ll_ca_adapt(ll_ca_env *e, const char *s, const char *original);
/* Text of the tokens from..to; "" for an empty range. */
const char *ll_ca_text(ll_ca_env *e, int from, int to);

/* Matches a whole tag against a pattern of literals, ".", ".*", "[...]" and top-level "|". */
int ll_ca_tag_is(const char *pattern, const char *tag);
/* readingWithTagRegex() with such a pattern */
const ll_reading *ll_ca_reading(const ll_token *t, const char *pattern);
int ll_ca_has_tag(const ll_token *t, const char *prefix); /* hasPosTagStartingWith() */
int ll_ca_has_chunk(const ll_token *t, const char *chunk);
int ll_ca_has_lemma(const ll_token *t, const char *lemma);

/* First form of synthesize(), or NULL. */
const char *ll_ca_synth(ll_ca_env *e, const char *lemma, const char *tag, int is_regex);

typedef enum { CA_BEFORE, CA_BEFORE_VOWEL, CA_AFTER, CA_AFTER_VOWEL, CA_JOINED, CA_JOINED_VOWEL, CA_NORMALIZED } ll_ca_position;
#define CA_WEAK_PRONOUN "P0......|PP3CN000|PP3NN000|PP3..A00|PP[123]CP000|PP3CSD00"
const char *ll_ca_pronoun(ll_ca_env *e, const char *pronoun, ll_ca_position position); /* transform() */
const char *ll_ca_pronoun_before(ll_ca_env *e, const char *pronoun, const char *next);
const char *ll_ca_pronoun_after(ll_ca_env *e, const char *pronoun, const char *previous);
const char *ll_ca_reflexive_pronoun(const char *person_number); /* "3S" -> "es" */
const char *ll_ca_dative_pronoun(const char *person_number);
int ll_ca_is_reflexive(const char *pronoun);
int ll_ca_vowel_start(ll_ca_env *e, const char *s); /* pApostropheNeeded */
const char *ll_ca_add_en(ll_ca_env *e, const char *pronouns, const char *verb, int after);
const char *ll_ca_remove_reflexive(ll_ca_env *e, const char *pronouns, const char *verb, int after);
const char *ll_ca_add_reflexive(ll_ca_env *e, const char *pronouns, const char *verb, const char *person, int after);
const char *ll_ca_add_reflexive_en(ll_ca_env *e, const char *pronouns, const char *verb, const char *person, int after);
const char *ll_ca_add_reflexive_imperative(ll_ca_env *e, const char *pronouns, const char *verb, const char *person);
const char *ll_ca_replace_em_en(ll_ca_env *e, const char *pronouns, const char *verb);
const char *ll_ca_intransitive(ll_ca_env *e, const char *s);
const char *ll_ca_fix_apostrophes(ll_ca_env *e, const char *s);
/* getPrepositionAndDeterminer(): gender_number "MS", "FP"...; preposition "", "a", "de" or "per" */
const char *ll_ca_determiner(ll_ca_env *e, const char *form, const char *gender_number, const char *preposition);
const char *ll_ca_verb_from_noun(const char *noun); /* NULL if unknown */
int ll_ca_is_dicendi_before(ll_ca_env *e, int i);

/* VerbSynthesizer: a verb phrase with the weak pronouns around it */
typedef struct ll_ca_verb {
    int first, last;     /* tokens of the verb phrase; -1 = not found */
    int before, after;   /* number of pronouns */
    const char *lemma, *tag; /* what to synthesize */
} ll_ca_verb;

void ll_ca_verb_find(ll_ca_env *e, int start, int backward, ll_ca_verb *v);
int ll_ca_verb_is_defined(const ll_ca_verb *v);
const char *ll_ca_verb_synth(ll_ca_env *e, const ll_ca_verb *v);
const char *ll_ca_verb_is_tag(ll_ca_env *e, const ll_ca_verb *v);   /* getFirstVerbISPostag() or NULL */
const char *ll_ca_verb_person(ll_ca_env *e, const ll_ca_verb *v, const char *pattern); /* "3S" or "" */
const char *ll_ca_verb_pronouns_before(ll_ca_env *e, const ll_ca_verb *v);
const char *ll_ca_verb_pronouns_after(ll_ca_env *e, const ll_ca_verb *v);
const char *ll_ca_verb_casing(ll_ca_env *e, const ll_ca_verb *v);
int ll_ca_verb_is_periphrastic(ll_ca_env *e, const ll_ca_verb *v);

/* Filters on verbs and noun phrases (catalan_phrase_filters.c). */
int ll_ca_adjust_verb(ll_filter_ctx *c);
int ll_ca_adjust_pronouns(ll_filter_ctx *c);
int ll_ca_anar_a(ll_filter_ctx *c);
int ll_ca_donar_temps(ll_filter_ctx *c);
int ll_ca_donarseli_be(ll_filter_ctx *c);
int ll_ca_en_no_infinitiu(ll_filter_ctx *c);
int ll_ca_oblidarse(ll_filter_ctx *c);
int ll_ca_portar_gerundi(ll_filter_ctx *c);
int ll_ca_portar_temps(ll_filter_ctx *c);
int ll_ca_possessius(ll_filter_ctx *c);
int ll_ca_gender_and_number(ll_filter_ctx *c);
int ll_ca_postponed_adjective(ll_filter_ctx *c);
int ll_ca_with_article(ll_filter_ctx *c);
int ll_ca_with_any_determiner(ll_filter_ctx *c);

/* First token of the match; n_tokens if there is none. */
int ll_ca_first_token(const ll_filter_ctx *c);
/* Text of the sentence, with typewriter apostrophes. */
const char *ll_ca_slice(ll_ca_env *e, const ll_filter_ctx *c, size_t from, size_t to);
void ll_ca_env_begin(ll_ca_env *e, const ll_filter_ctx *c);
/* Defines a filter that has an environment e. */
#define LL_CA_FILTER(name)                                                                                            \
    static int name##_run(ll_filter_ctx *c, ll_ca_env *e);                                                            \
    int name(ll_filter_ctx *c) {                                                                                      \
        ll_ca_env e;                                                                                                  \
        ll_ca_env_begin(&e, c);                                                                                       \
        int keep = name##_run(c, &e);                                                                                 \
        ll_arena_free(&e.arena);                                                                                      \
        return keep;                                                                                                  \
    }                                                                                                                 \
    static int name##_run(ll_filter_ctx *c, ll_ca_env *e)

int ll_catalan_filter_is_supported(const char *cls);
int ll_catalan_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                            const ll_raw_match *m, ll_rule_match *rm, ll_language *lang);
int ll_catalan_filters_load(ll_language *lang, const char *data_dir, char *err, size_t errsz);
void ll_catalan_filters_free(ll_language *lang);

/* A list of "wrong1|wrong2=right1|right2" lines: wrong -> ll_strvec* */
int ll_catalan_load_replacements(ll_strmap *map, const char *dir, const char *name, char *err, size_t errsz);
void ll_catalan_free_replacements(ll_strmap *map);

#endif
