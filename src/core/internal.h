#ifndef LL_INTERNAL_H
#define LL_INTERNAL_H

#include "liblanguage/liblanguage.h"
#include "core/arena.h"
#include "core/dict.h"
#include "core/fsa.h"
#include "core/regex.h"
#include "core/util.h"
#ifdef LL_USE_XML
#include "core/xml.h"
#endif

typedef struct ll_language ll_language;
typedef struct ll_hunspell ll_hunspell;
typedef struct ll_spelling_rule ll_spelling_rule;
typedef struct ll_multitoken ll_multitoken;
typedef struct ll_srx ll_srx;
typedef struct ll_disambiguator ll_disambiguator;

#include <stddef.h>
#include <stdint.h>

/* ------------------------------------------------------------------ */
/* Basic tokens and sentences                                          */
/* ------------------------------------------------------------------ */

typedef struct ll_reading {
    char *token;
    char *lemma;
    char *pos; /* NULL or "" means untagged */
} ll_reading;

typedef struct ll_token {
    char *text;
    size_t start, end;
    ll_reading *readings;
    size_t n_readings, cap_readings;
    int whitespace_before;
    char **chunk_tags;
    size_t n_chunk_tags, cap_chunk_tags;
    int immunized;
    int ignore_spelling;
    int empty_tag;   /* a disambiguation rule set an empty POS tag: known, but nothing else */
    int no_real_pos; /* cache: -1 unknown, 0/1 computed */
    int has_tagged;  /* cache: -1 unknown, 0/1 computed */
    int sent_start;
    int sent_end;
    int para_end;
    int typographic_apostrophe;
    size_t sent_text_start, sent_text_end;
} ll_token;

typedef struct ll_sentence {
    char *text; /* points into the original input text, not owned */
    size_t start, end;
    ll_token *tokens;
    size_t n_tokens, cap_tokens;
    /* Tokens from before the disambiguation rules (after the chunkers), for
     * <pattern raw_pos="yes"> rules; see ll_sentence_begin_pre(). */
    ll_token *pre_tokens;
    size_t n_pre_tokens;
} ll_sentence;

typedef struct ll_sentence_vec {
    ll_sentence *items;
    size_t n, cap;
} ll_sentence_vec;

void ll_sentence_vec_free(ll_sentence_vec *v);
void ll_sentence_free(ll_sentence *s);
void ll_token_free(ll_token *t);
int ll_sentence_begin_pre(ll_sentence *s);
int ll_sentence_detach_pre(ll_sentence *s, size_t i);
int ll_sentence_finish_pre(ll_sentence *s);

/* ------------------------------------------------------------------ */
/* Tagger / language pack                                             */
/* ------------------------------------------------------------------ */

typedef struct ll_manual_entry {
    char *lemma;
    char *tag;
} ll_manual_entry;

typedef struct ll_tagged_vec {
    ll_manual_entry *items;
    size_t n, cap;
} ll_tagged_vec;

typedef struct ll_tagger {
    ll_morph_dict dict;
    ll_strmap added;   /* value: ll_tagged_vec* */
    ll_strmap removed; /* value: ll_tagged_vec* */
    int (*additional_tags)(struct ll_tagger *t, const char *word, ll_reading **arr,
                           size_t *n, size_t *cap);
    int tag_lowercase_with_uppercase; /* BaseTagger: lowercase word -> uppercaseFirstChar lookup */
    int tag_all_upper_with_upper_first; /* SpanishTagger: ALLCAPS -> uppercaseFirstChar(lower) lookup */
} ll_tagger;

int ll_tagger_init(ll_tagger *t, const char *dict_path, const char *info_path,
                   const char *added_path, const char *added_custom_path,
                   const char *removed_path, const char *removed_custom_path,
                   char *err, size_t errsz);
void ll_tagger_free(ll_tagger *t);
/* Returns a malloc'd array of readings (caller frees strings + array). */
int ll_tagger_tag_word(ll_tagger *t, const char *word, ll_reading **out, size_t *out_n);
int ll_tagger_lookup_exact(ll_tagger *t, const char *word, ll_reading **out, size_t *out_n);
/* StringTools.isEmoji() */
int ll_is_emoji(const char *s);
/* EnglishTagger-compatible tagging (dictionary + case variants + in' hack). */
int ll_tagger_tag_word_en(ll_tagger *t, const char *word, ll_reading **out, size_t *out_n);
int ll_readings_push(ll_reading **arr, size_t *n, size_t *cap,
                     const char *token, const char *lemma, const char *pos);
void ll_readings_free(ll_reading *r, size_t n);

/* Tokenizer returns raw tokens (text + absolute byte offsets). */
typedef struct ll_raw_token {
    char *text;
    size_t start, end;
} ll_raw_token;

typedef struct ll_raw_token_vec {
    ll_raw_token *items;
    size_t n, cap;
} ll_raw_token_vec;

void ll_raw_token_vec_free(ll_raw_token_vec *v);
int ll_raw_push_owned(ll_raw_token_vec *v, char *text, size_t start, size_t end);
int ll_raw_push_n(ll_raw_token_vec *v, const char *s, size_t n, size_t start, size_t end);
int ll_join_emails_and_urls(ll_raw_token_vec *toks);
int ll_word_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out);
int ll_word_tokenize_split(ll_language *lang, const char *text, const char *ends,
                           ll_raw_token_vec *out);
int ll_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out);
int ll_split_sentences(ll_language *lang, const ll_raw_token *raw, size_t n_raw, const char *text,
                       size_t **out_starts, size_t **out_counts,
                       size_t **out_text_starts, size_t **out_text_ends, size_t *out_n);
int ll_build_sentence(ll_language *lang, const ll_raw_token *raw, size_t n_raw,
                      const char *text, size_t text_start, size_t text_end, ll_sentence *out);
int ll_analyze_single_sentence(ll_language *lang, const char *text, ll_sentence *out,
                               char *err, size_t errsz);

/* ------------------------------------------------------------------ */
/* Patterns and rules                                                 */
/* ------------------------------------------------------------------ */

typedef struct ll_pos_token {
    char *tag;
    ll_regex *re;
    int is_regexp;
    int negation;
    int unknown;
} ll_pos_token;

typedef struct ll_pattern_token ll_pattern_token;
typedef struct ll_unify_block ll_unify_block;

typedef struct ll_exception {
    ll_pattern_token *tok;
    int scope_next;
    int scope_prev;
} ll_exception;

struct ll_unify_block {
    char **features;
    size_t n_features;
    int negated;
};

typedef struct ll_match_ref {
    int no;
    char *regex_match;
    char *regex_replace;
    int has_regexp;
    ll_regex *regex_re;
    char *case_conversion;
    char *postag;
    int postag_regexp;
    char *postag_replace;
    ll_regex *postag_re;
    char *include_skipped;
    int set_pos;
    char *lemma;
    int suppress_misspelled;
} ll_match_ref;

struct ll_pattern_token {
    char *text;
    ll_regex *text_re;
    int is_regexp;
    int inflected;
    int case_sensitive;
    int negation;
    ll_pos_token *pos;
    ll_exception *exceptions;
    size_t n_exceptions;
    int skip;
    int min_occ;
    int max_occ;
    int whitespace_before; /* -1 unset, 0 no, 1 yes */
    char *chunk_tag;
    ll_regex *chunk_re;
    int chunk_regexp;
    int chunk_negation;
    ll_pattern_token **and_group;
    size_t n_and_group;
    ll_unify_block *unify;
    int unify_neutral;
    int ref_no; /* -2 none, >=0 offset from firstMatchToken */
    ll_match_ref *ref_match;
    int copies_ahead;
    int inside_marker;
    int require_non_empty;
};

typedef struct ll_pattern {
    ll_pattern_token **tokens;
    size_t n_tokens;
    int case_sensitive;
} ll_pattern;

typedef struct ll_pattern_vec {
    ll_pattern **items;
    size_t n, cap;
} ll_pattern_vec;

typedef struct ll_equivalence {
    char *type;
    ll_pattern_token *tok;
} ll_equivalence;

typedef struct ll_feature_def {
    char *name;
    ll_equivalence *eqs;
    size_t n_eqs, cap_eqs;
} ll_feature_def;

typedef struct ll_unifier_config {
    ll_feature_def *features;
    size_t n_features, cap_features;
} ll_unifier_config;

typedef struct ll_phrase {
    char *id;
    ll_pattern **alts;
    size_t n_alts;
} ll_phrase;

typedef struct ll_phrase_map {
    ll_phrase *items;
    size_t n, cap;
} ll_phrase_map;

/* Template model */
typedef enum { LL_TPL_TEXT, LL_TPL_SUGGESTION, LL_TPL_MATCH } ll_tpl_kind;

typedef struct ll_tpl_item {
    ll_tpl_kind kind;
    char *text;
    struct ll_tpl_item *children;
    size_t n_children;
    ll_match_ref *match;
    int suppress;
} ll_tpl_item;

typedef struct ll_template {
    ll_tpl_item *items;
    size_t n_items;
    int suppress_misspelled;
} ll_template;

typedef struct ll_example {
    char *raw;
    char *correction;
    int has_correction;
    char *type;
} ll_example;

typedef struct ll_rule {
    char *id;
    char *full_id;
    char *name;
    char *category_id;
    char *category_name;
    char *type;
    char *url;
    int sub_id;
    int default_off;
    ll_pattern **patterns;
    size_t n_patterns;
    ll_pattern **anti_patterns;
    size_t n_anti;
    ll_template message;
    ll_template short_msg;
    ll_template *suggests;
    size_t n_suggests;
    char *filter_class;
    char *filter_args;
    int has_filter;
    int filter_supported;
    int suppress_misspelled;
    int has_unify;
    int adjust_suggest_case;
    int is_regexp_rule;
    int raw_pos;
    int picky;
    int goal_specific; /* is_goal_specific: only for a writing goal nobody has asked for */
    int priority;
    int min_prev_matches;
    int distance_tokens;
    ll_regex *regexp_re;
    char *regexp_pattern;
    int regexp_case_sensitive;
    int regexp_mark;
    char *unsupported;
    ll_example *examples;
    size_t n_examples;
} ll_rule;

typedef struct ll_grammar_category {
    char *id;
    char *name;
    int default_off;
    int picky;
    int goal_specific; /* of the XML being read; the rules already have it */
    int priority;
    char *type;
} ll_grammar_category;

typedef struct ll_grammar {
    ll_rule *rules;
    size_t n_rules, cap_rules;
    ll_unifier_config unifier;
    ll_phrase_map phrases;
    ll_grammar_category *categories;
    size_t n_categories;
    int has_raw_pos;
} ll_grammar;

/* Parsing context shared by grammar and disambiguation loaders. */
typedef struct ll_parse_ctx {
    ll_arena *arena;
    ll_regex_pool *regex_pool;
    ll_phrase_map *phrases;
    char *err;
    size_t errsz;
    int failed;
} ll_parse_ctx;

#ifdef LL_USE_XML
int ll_parse_pattern_node(ll_parse_ctx *ctx, xmlNodePtr node, int case_sensitive,
                          ll_pattern ***out_patterns, size_t *out_n);
int ll_parse_token_node(ll_parse_ctx *ctx, xmlNodePtr node, int case_sensitive_default,
                        ll_pattern_token ***out_tokens, size_t *out_n);
int ll_parse_match_ref(ll_parse_ctx *ctx, xmlNodePtr node, ll_match_ref **out);
int ll_parse_unifier_config(ll_parse_ctx *ctx, xmlNodePtr root, ll_unifier_config *out);
int ll_parse_phrases(ll_parse_ctx *ctx, xmlNodePtr phrases_node, ll_phrase_map *out);
#endif
ll_pattern_token *ll_clone_pattern_token(ll_arena *arena, const ll_pattern_token *t);

/* Versioned binary rule packs (src/core/pack.c). */
#define LL_PACK_VERSION 3u
#define LL_PACK_KIND_GRAMMAR 1u
#define LL_PACK_KIND_DISAMBIG 2u
int ll_pack_exists(const char *path);
int ll_pack_get_info(const char *path, uint32_t *version, uint32_t *kind,
                     uint32_t *payload_size, char *err, size_t errsz);
int ll_pack_write_grammar(const char *path, const ll_grammar *g, char *err, size_t errsz);
int ll_pack_load_grammar(const char *path, ll_grammar *g, ll_parse_ctx *ctx);
int ll_grammar_load_extra_pack(ll_grammar *g, ll_parse_ctx *ctx, const char *path);
int ll_pack_write_disambiguator(const char *path, const ll_disambiguator *d,
                                char *err, size_t errsz);
int ll_pack_load_disambiguator(const char *path, ll_disambiguator *d, ll_parse_ctx *ctx);

int ll_grammar_load(ll_grammar *g, ll_parse_ctx *ctx, const char *grammar_path,
                    const char *entities_path);
/* Appends rules/categories from another grammar XML file into an already
 * loaded grammar (e.g. LanguageTool's extra rule files such as Slovak
 * grammar-typography.xml). The extra file is expected to have no phrases or
 * unification definitions of its own. */
int ll_grammar_load_extra(ll_grammar *g, ll_parse_ctx *ctx, const char *grammar_path,
                          const char *entities_path);
void ll_grammar_free(ll_grammar *g);
ll_rule *ll_grammar_find_rule(ll_grammar *g, const char *full_id);

/* ------------------------------------------------------------------ */
/* Disambiguation                                                      */
/* ------------------------------------------------------------------ */

typedef enum {
    LL_ACT_NONE,
    LL_ACT_ADD,
    LL_ACT_REMOVE,
    LL_ACT_FILTER,
    LL_ACT_FILTERALL,
    LL_ACT_REPLACE,
    LL_ACT_UNIFY,
    LL_ACT_IGNORE_SPELLING,
    LL_ACT_IMMUNIZE,
    LL_ACT_ADDCHUNK
} ll_disambig_action;

typedef struct ll_wd {
    char *pos;
    char *lemma;
} ll_wd;

typedef struct ll_disambig_rule {
    char *id;
    char *name;
    ll_pattern **patterns;
    size_t n_patterns;
    ll_pattern **anti_patterns;
    size_t n_anti;
    ll_disambig_action action;
    char *postag;
    ll_regex *postag_re;
    ll_wd *wds;
    size_t n_wds;
    char *filter_class;
    char *filter_args;
    char *unsupported;
} ll_disambig_rule;

typedef struct ll_multiword_entry {
    char *tag;
    char *lemma;
    int tokens;
} ll_multiword_entry;

/* MultiWordChunker (src/core/multiword_chunker.c). */
typedef struct ll_mw_chunker ll_mw_chunker;
#define LL_MWC_FIRST_CAPITALIZED 1u
#define LL_MWC_ALL_UPPER 2u
#define LL_MWC_TITLECASE 4u
#define LL_MWC_IGNORE_SPELLING 8u
#define LL_MWC_REMOVE_PREVIOUS_TAGS 16u
/* default_tag NULL: every line has a form and a tag. Returns NULL if the file cannot be read. */
ll_mw_chunker *ll_mw_chunker_load(const char *path, unsigned flags, const char *default_tag);
void ll_mw_chunker_free(ll_mw_chunker *c);
/* untagged[i]: token i had a single reading without a POS tag after tagging. */
void ll_mw_chunker_apply(const ll_mw_chunker *c, ll_sentence *s, const unsigned char *untagged);

typedef struct ll_disambiguator {
    ll_disambig_rule *rules;
    size_t n_rules, cap_rules;
    ll_unifier_config unifier;
    ll_strmap multiwords; /* value: ll_multiword_entry* */
    int max_multi_len;
    ll_strmap global_no_space; /* value: ll_chunk_entry* (spelling_global chunker) */
    ll_strmap global_space;    /* value: ll_chunk_entry* (spelling_global chunker) */
    int multiword_auto_case;
    int multiword_remove_previous_tags;
    ll_tagger english_tagger; /* optional auxiliary English tagger for IsEnglishWordFilter */
    int has_english;
    int multiword_ignore_spelling;   /* EnglishHybridDisambiguator: mark multiwords ignore_spelling */
    int global_ignore_spelling_only; /* English spelling_global chunker only sets ignore_spelling */
    /* Full MultiWordChunker instances; when set they run, in this order,
     * instead of the multiwords/global_* maps above. */
    ll_mw_chunker *chunkers[3];
} ll_disambiguator;

int ll_disambiguator_load(ll_disambiguator *d, ll_parse_ctx *ctx,
                          const char *disambig_path, const char *entities_path,
                          const char *global_disambig_path, const char *multiwords_path,
                          const char *spelling_global_path,
                          int multiword_auto_case, int multiword_remove_previous_tags);
int ll_disambiguator_load_pack(ll_disambiguator *d, ll_parse_ctx *ctx,
                               const char *pack_path, const char *multiwords_path,
                               const char *spelling_global_path,
                               int multiword_auto_case, int multiword_remove_previous_tags);
void ll_disambiguator_free(ll_disambiguator *d);
/* keep_pre: also keep the tokens from before the rules (see ll_sentence_begin_pre). */
void ll_disambiguate_sentence(ll_disambiguator *d, ll_sentence *s, ll_tagger *main_tagger, int keep_pre);

/* ------------------------------------------------------------------ */
/* Matcher                                                            */
/* ------------------------------------------------------------------ */

typedef struct ll_unified_token {
    ll_reading *readings;
    size_t n;
} ll_unified_token;

typedef struct ll_raw_match {
    int *positions; /* length n_positions */
    int n_positions;
    int first_match;
    int last_match;
    int first_marker;
    int last_marker;
    ll_unified_token *unified; /* result of a <unify> block, in the scratch arena */
    int n_unified;
} ll_raw_match;

/* Every successful test of a pattern element with <unify> or <unify-ignore>,
 * including the look-ahead after an optional element. */
typedef struct ll_unify_log {
    struct {
        int element, token;
    } items[256];
    size_t n;
} ll_unify_log;

/* Returns 0 if the <unify> blocks of a pattern reject the match. */
int ll_unify(ll_pattern_token *const *pts, size_t n_pts, const ll_token *tokens, const ll_unify_log *log,
             const ll_unifier_config *u, ll_arena *arena, ll_raw_match *m);

typedef struct ll_raw_match_vec {
    ll_raw_match *items;
    size_t n, cap;
} ll_raw_match_vec;

typedef struct ll_match_opts {
    int check_immunized;
    const ll_unifier_config *unifier;
    const ll_synth_dict *synth;
    ll_tagger *tagger;
    ll_arena *scratch;
    ll_regex_pool *temp_pool;
} ll_match_opts;

int ll_pattern_match(const ll_pattern *p, ll_token *tokens, size_t n_tokens,
                     const ll_match_opts *opts, ll_raw_match_vec *out);
int ll_pattern_match_masked(const ll_pattern *p, ll_token *tokens, size_t n_tokens,
                            const ll_match_opts *opts, ll_raw_match_vec *out,
                            const uint64_t *start_mask, size_t mask_words);
int ll_pattern_match_from(const ll_pattern *p, int start, ll_token *tokens, size_t n_tokens,
                          const ll_match_opts *opts, ll_raw_match *out);
int ll_token_no_real_pos(const ll_token *tok);
int ll_token_has_same_lemmas(const ll_token *tok);
void ll_token_add_reading(ll_token *tok, const char *token, const char *lemma, const char *pos);
void ll_token_add_marker(ll_token *tok, const char *pos);
void ll_token_set_readings(ll_token *tok, ll_reading *readings, size_t n_readings);
void ll_token_add_chunk(ll_token *tok, const char *tag);
int ll_pos_token_matches(const ll_pos_token *p, const ll_reading *r, int tok_no_real_pos);
int ll_pattern_token_matches(const ll_pattern_token *t, const ll_reading *r, int ws_before,
                             int tok_no_real_pos);

/* ------------------------------------------------------------------ */
/* Suggestions / matching rules                                       */
/* ------------------------------------------------------------------ */

typedef struct ll_rule_match {
    ll_rule *rule;
    char *rule_id; /* optional per-match rule id override */
    /* 0: rule_id names a rule of its own (SpecificIdRule), also for priorities and
     * overlaps. 1: it is only a label of the match (RuleMatch.setSpecificRuleId). */
    char rule_id_is_label;
    char *url;     /* optional per-match URL */
    size_t from, to;
    char *message;
    char *short_message;
    char **suggestions;
    size_t n_suggestions;
} ll_rule_match;

typedef struct ll_rule_match_vec {
    ll_rule_match *items;
    size_t n, cap;
} ll_rule_match_vec;

void ll_grammar_set_repetition_short(ll_grammar *g, ll_arena *arena, const char *text);
void ll_rule_match_vec_free(ll_rule_match_vec *v);
void ll_rule_match_free_one(ll_rule_match *rm);
int ll_rule_match_sentence(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                           const char *text, ll_language *lang, ll_rule_match_vec *out);
int ll_rule_match_sentence_ex(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                              ll_token *pre_tokens, size_t n_pre_tokens,
                              const char *text, ll_language *lang, ll_rule_match_vec *out);
int ll_rule_match_sentence_ex_masked(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                                     ll_token *pre_tokens, size_t n_pre_tokens,
                                     const char *text, ll_language *lang, ll_rule_match_vec *out,
                                     const uint64_t *start_mask, size_t mask_words);
/* Shared helper used by token references in the matcher. */
int ll_eval_postag_match(const ll_token *tok, const ll_match_ref *ref, const ll_synth_dict *synth,
                         ll_strvec *out);
char *ll_convert_case(const char *s, const char *sample, const char *conv);

/* ------------------------------------------------------------------ */
/* Engine and language packs                                          */
/* ------------------------------------------------------------------ */

typedef struct ll_spelling_hooks {
    int ignore_tagged_words;
    int ignore_words_with_length;
    int check_compound;
    int split_on_hyphen; /* tokenizingPattern() "-": check each hyphen-separated part */
    int max_weight_diff;  /* getSpellerMaxWeightDiff(); 0 = no limit */
    char *(*prepare_line)(ll_language *lang, const char *line);
    int (*order_suggestions)(ll_language *lang, ll_strvec *suggestions, const char *word);
    int (*additional_top_suggestions)(ll_language *lang, const char *word, ll_strvec *out);
    int (*filter_suggestions)(ll_language *lang, ll_strvec *suggestions);
    int (*filter_no_suggest)(ll_language *lang, ll_strvec *suggestions);
    int (*hyphen_suggestions)(ll_language *lang, const char *word, ll_strvec *out);
    int (*only_suggestions)(ll_language *lang, const char *word, ll_strvec *out);
    int (*adjust_match)(ll_language *lang, ll_rule_match *rm, const char *word);
    /* Runs on every match of the rule, including split/joined words; 0 drops it. */
    int (*review_match)(ll_language *lang, const ll_token *token, const char *word, ll_rule_match *rm);
    /* The lines of the word lists are not split into tokens (!tokenizeNewWords()). */
    int accept_whole_lines;
    /* Set together: a language pack with a spelling rule of its own (GermanSpellerRule). */
    int (*match_sentence)(ll_language *lang, ll_token *tokens, size_t n_tokens, const char *text,
                          ll_rule_match_vec *out);
    int (*check_word)(ll_language *lang, const char *word);
    int (*word_suggestions)(ll_language *lang, const char *word, ll_strvec *out);
    void (*free_state)(void *state);
    int needs_hunspell; /* finds nothing without libhunspell */
} ll_spelling_hooks;

struct ll_spelling_rule {
    ll_rule rule; /* synthetic spelling rule (rule_id/name/category/type) */
    ll_language *lang;
    const ll_spelling_hooks *hooks;
    ll_strmap ignore_words;   /* wordsToBeIgnored */
    ll_strmap prohibit_words; /* wordsToBeProhibited */
    ll_strmap phrases;        /* first token -> spelling_phrase list, accepted as a whole */
    const char *message;
    const char *short_message;
    void *hook_state;
};

typedef struct ll_native_rule {
    ll_rule rule;
    int (*match)(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens,
                 const char *text, ll_rule_match_vec *out);
    int (*text_match)(ll_language *lang, ll_rule *rule, const char *text,
                      ll_sentence *sentences, size_t n_sentences, ll_rule_match_vec *out);
    void *data;
    void (*free_data)(void *);
} ll_native_rule;

#define LL_MARK_TYPEWRITER_APOSTROPHE 1
#define LL_MARK_TYPOGRAPHIC_APOSTROPHE 2

/* Agreement across an object of the text: "La matriz ￼ es cuadrado". The text is
 * checked again without the objects that name a noun, and only with these rules. */
typedef struct ll_see_through {
    const char *noun;          /* start of its POS tags */
    const char *postponed_adj; /* same, if it can be between the noun and the object; or NULL */
    const char *const *rules;  /* ids; the rules must not need to know about the object */
} ll_see_through;

typedef struct ll_language_ops {
    int (*tokenize)(ll_language *lang, const char *text, ll_raw_token_vec *out);
    int (*prepare_token)(ll_language *lang, const char *word, const char *prev, const char *next,
                         char **out_lookup, int *out_typo_apostrophe);
    int (*tag_word)(ll_language *lang, const char *word, ll_reading **out, size_t *out_n);
    /* Optional, instead of tag_word: tags all the tokens of a sentence. out[i]
     * and out_n[i] are the readings of raw[i]. */
    int (*tag_sentence)(ll_language *lang, const ll_raw_token *raw, size_t n_raw, const char *text,
                        size_t text_start, size_t text_end, ll_reading **out, size_t *out_n);
    int normalize_token_to_lookup;
    int mark_apostrophes; /* LL_MARK_*: add containsTypewriter/TypographicApostrophe chunk tags */
    int (*chunk_sentence)(ll_language *lang, ll_sentence *s);
    int (*post_chunk_sentence)(ll_language *lang, ll_sentence *s); /* after the disambiguator */
    void (*free_chunker)(ll_language *lang);
    void (*free_state)(ll_language *lang);
    int (*is_abbreviation)(ll_language *lang, const char *word);
    char *(*prepare_multitoken_line)(ll_language *lang, const char *line);
    /* Same, for lines that stand for several entries. */
    void (*expand_multitoken_line)(ll_language *lang, const char *line, ll_strvec *out);
    char *(*prepare_spelling_line)(ll_language *lang, const char *line);
    /* Optional, instead of prepare_spelling_line: a line that stands for several words. */
    void (*expand_spelling_line)(ll_language *lang, const char *line, ll_strvec *out);
    int (*filter_is_supported)(const char *cls);
    int (*apply_filter)(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                        const ll_raw_match *m, ll_rule_match *rm, ll_language *lang);
    int (*load_filters)(ll_language *lang, const char *data_dir, char *err, size_t errsz);
    void (*free_filters)(ll_language *lang);
    int (*rule_priority_for_id)(ll_language *lang, const char *id);
    int default_style_priority;
    /* Language.filterRuleMatches(): changes the matches of a text, sorted by
     * position, before the overlapping ones are removed. */
    int (*filter_matches)(ll_language *lang, ll_result *res, const char *text, const ll_sentence *sentences,
                          size_t n_sentences, int (*is_enabled)(const void *ctx, const char *id), const void *ctx);
    /* filterRuleMatchesAfterOverlapping(), called for every match left */
    int (*finish_match)(ll_result *res, ll_match *m, const char *text);
    const ll_see_through *see_through; /* optional */
} ll_language_ops;

typedef struct ll_system_dict_entry {
    char *code;
    char *name;
    char *locale;
    char *aff_path;
    char *dic_path;
} ll_system_dict_entry;

typedef struct ll_system_dict_vec {
    ll_system_dict_entry *items;
    size_t n, cap;
} ll_system_dict_vec;

struct ll_language {
    char *code;          /* as it was asked for: "de-LI" */
    const char *variant; /* the one of ours that was loaded: "de-CH" (see ll_language_variant) */
    char *data_dir;
    char *name;   /* optional display name (system dictionary languages) */
    char *locale; /* optional locale (system dictionary languages) */
    int dictionary_only; /* spelling-only language loaded from a system Hunspell dictionary */
    const ll_language_ops *ops;
    ll_arena arena;
    ll_regex_pool regex_pool;
    ll_tagger tagger;
    ll_synth_dict synth;
    ll_grammar grammar;
    ll_disambiguator disambig;
    ll_strmap confusions; /* value: ll_confusion_entry* (ConfusionCheckFilter) */
    void *filter_state;
    void *state; /* owned by the language pack, see ll_language_ops.free_state */
    ll_speller *speller;
    ll_hunspell *hunspell;
    ll_hunspell *regional; /* system dictionary of the locale: its words are accepted too */
    ll_speller *personal; /* words added by the user; also the speller of Hunspell-only languages */
    char *user_dictionary_path; /* file rewritten by add/remove word, or NULL */
    ll_spelling_rule *spelling;
    ll_native_rule *native_rules;
    size_t n_native_rules;
    ll_multitoken *multitoken;
    ll_srx *srx;
    void *chunker;
    void *rule_index;
    struct ll_lang_diagnostic *diagnostics;
    size_t n_diagnostics, cap_diagnostics;
    int words_loaded; /* what the speller needs: tagger, synthesizer, dictionary and word lists */
    int speller_only; /* asks the loader to stop there */
    int loaded;       /* also the rules */
};

/* What every loader does first, with an empty language. In one that already has
 * its words it only changes the directory: the loader goes on with the rules. */
int ll_language_start(ll_language *lang, const ll_language_ops *ops, const char *code, const char *data_dir,
                      char *err, size_t errsz);

typedef struct ll_lang_diagnostic {
    int severity;
    const char *code;
    const char *message;
    const char *rule_id;
} ll_lang_diagnostic;

struct ll_engine {
    ll_language *langs;
    size_t n_langs;
    ll_system_dict_vec system_dicts;
    int system_dicts_loaded;
    char **data_paths; /* ll_engine_add_data_path() */
    size_t n_data_paths;
    ll_language_info *available; /* ll_engine_available_count() */
    size_t n_available;
    const char **strings; /* of the available languages, in the arena */
    size_t n_strings;
    ll_arena arena;
};

/* The code to compare with those of the variants. The loaders run before
 * variant is set, when code is still the same. */
static inline const char *ll_language_variant(const ll_language *lang) {
    return lang->variant ? lang->variant : lang->code ? lang->code : "";
}

/* Spans of the text that are not prose (src/core/spans.c). */
typedef struct ll_span_place {
    size_t from, to; /* in the text */
    size_t at, len;  /* in the copy that is checked; len is 0 for hidden spans */
} ll_span_place;

typedef struct ll_span_map {
    char *text; /* the copy that is checked */
    size_t len;
    ll_span_place *items;
    size_t n;
} ll_span_map;

/* Returns an ll_status. */
int ll_span_map_init(ll_span_map *map, const char *text, size_t text_len, const void *spans, size_t count,
                     size_t span_size, char *err, size_t errsz);
void ll_span_map_free(ll_span_map *map);
/* The map of the same text where the objects of drop are hidden, together with the
 * space before them. */
int ll_span_map_without(ll_span_map *out, const ll_span_map *map, const unsigned char *drop, const char *text,
                        size_t text_len);
/* These take positions in the copy. */
int ll_span_map_touches(const ll_span_map *map, size_t from, size_t to);
int ll_span_map_joined(const ll_span_map *map, size_t from, size_t to); /* to an object: "￼-th" */
void ll_span_map_to_text(const ll_span_map *map, size_t *from, size_t *to);
/* Whether a string has the character that stands for the objects of the map. */
int ll_span_map_has_object(const ll_span_map *map, const char *s);

struct ll_result {
    const ll_span_map *spans; /* only during the check; NULL without spans */
    ll_arena arena;
    ll_match *matches;
    const ll_rule **match_rules; /* parallel array for overlap/priority filtering */
    size_t n_matches, cap_matches;
};

/* Rule priorities (src/core/rule_priority.c and language packs). */
int ll_base_priority_for_id(const char *id);
int ll_language_priority_for_id(const ll_language *lang, const char *id);
int ll_rule_priority(const ll_language *lang, const ll_rule *rule);
int ll_spanish_priority_for_id(ll_language *lang, const char *id);
int ll_galician_priority_for_id(ll_language *lang, const char *id);
int ll_english_priority_for_id(ll_language *lang, const char *id);

/* Speller (src/core/speller.c). */
typedef struct ll_weighted_suggestion {
    char *word;
    int weight;
} ll_weighted_suggestion;

typedef struct ll_weighted_vec {
    ll_weighted_suggestion *items;
    size_t n, cap;
} ll_weighted_vec;

void ll_weighted_vec_free(ll_weighted_vec *v);
ll_speller *ll_speller_new(const char *dict_path, const char *info_path, char *err, size_t errsz);
/* A speller that only knows the words that are added to it. */
ll_speller *ll_speller_new_empty(char *err, size_t errsz);
/* Whether the word is in a speller of that kind (NULL: no), also with other case. */
int ll_speller_knows(const ll_speller *sp, const char *word);
void ll_speller_free(ll_speller *sp);
int ll_speller_add_plain_word(ll_speller *sp, const char *word);
int ll_speller_remove_plain_word(ll_speller *sp, const char *word);
void ll_speller_set_language(ll_speller *sp, ll_language *lang);
int ll_speller_has_language_spelling(const ll_speller *sp);
int ll_speller_check_word(const ll_speller *sp, const char *word);
int ll_speller_suggest_words(const ll_speller *sp, const char *word, ll_strvec *out);
int ll_speller_add_personal_word(ll_speller *sp, const char *word);
int ll_speller_remove_personal_word(ll_speller *sp, const char *word);
int ll_speller_set_user_dictionary_internal(ll_speller *sp, const char *path, char *err,
                                            size_t errsz);
/* Adds or removes one word in the file; does nothing without a file. */
int ll_speller_update_user_dictionary_internal(ll_speller *sp, const char *word, int add, char *err,
                                               size_t errsz);
int ll_speller_user_word_is_storable(const char *word);
size_t ll_speller_user_word_count_internal(const ll_speller *sp);
const char *ll_speller_user_word_internal(const ll_speller *sp, size_t index);
int ll_speller_add_ignore(const ll_speller *sp, const char *word);
int ll_speller_remove_ignore(const ll_speller *sp, const char *word);
int ll_speller_add_prohibit(const ll_speller *sp, const char *word);
int ll_speller_remove_prohibit(const ll_speller *sp, const char *word);
int ll_speller_add_words_file(ll_speller *sp, const char *path, ll_language *lang,
                              char *err, size_t errsz);
int ll_speller_find_similar(const ll_speller *sp, const char *word, ll_strvec *out);
int ll_speller_is_misspelled(const ll_speller *sp, const char *word);
int ll_speller_get_suggestions(const ll_speller *sp, const char *word, int max_edit_distance,
                               ll_weighted_vec *out);
int ll_speller_get_frequency(const ll_speller *sp, const char *word);

/* Spelling rule (src/core/spelling.c). */
int ll_spelling_init(ll_language *lang, const ll_spelling_hooks *hooks,
                     const char *rule_id, const char *rule_name,
                     const char *message, const char *short_message,
                     char *err, size_t errsz);
void ll_spelling_free(ll_language *lang);
int ll_spelling_is_url_or_email(const char *token);
int ll_spelling_add_plain_file(ll_language *lang, const char *path, char *err, size_t errsz);
int ll_spelling_add_ignore_file(ll_language *lang, const char *path, char *err, size_t errsz);
int ll_spelling_add_prohibit_file(ll_language *lang, const char *path, char *err, size_t errsz);
/* Whether libhunspell is installed. */
int ll_hunspell_available(void);
ll_hunspell *ll_hunspell_open(const char *aff_path, const char *dic_path, char *err, size_t errsz);
void ll_hunspell_free(ll_hunspell *h);
int ll_hunspell_spell(ll_hunspell *h, const char *word);
int ll_hunspell_suggest(ll_hunspell *h, const char *word, ll_strvec *out);
int ll_hunspell_match_sentence(ll_language *lang, ll_token *tokens, size_t n_tokens,
                               const char *text, ll_rule_match_vec *out);
int ll_hunspell_check_word(ll_language *lang, const char *word);
int ll_hunspell_word_suggestions(ll_language *lang, const char *word, ll_strvec *out);
extern const ll_spelling_hooks ll_hunspell_spelling_hooks;
ll_rule *ll_spelling_rule_get(ll_language *lang);
int ll_spelling_match_sentence(ll_language *lang, ll_token *tokens, size_t n_tokens,
                               const char *text, ll_rule_match_vec *out);
/* Whether ll_spelling_match_sentence() would report anything, without working
 * out the suggestions, which is much slower. */
int ll_spelling_has_match(ll_language *lang, ll_token *tokens, size_t n_tokens, const char *text);
int ll_spelling_check_word(ll_language *lang, const char *word);
int ll_spelling_suggestions(ll_language *lang, const char *word, ll_strvec *out);
int ll_spelling_add_ignore_word(ll_language *lang, const char *word);
int ll_spelling_remove_ignore_word(ll_language *lang, const char *word);
int ll_spelling_add_prohibit_word(ll_language *lang, const char *word);
int ll_spelling_remove_prohibit_word(ll_language *lang, const char *word);

/* Makes h accept the words of regional too. */
void ll_hunspell_set_regional(ll_hunspell *h, ll_hunspell *regional);

/* System Hunspell dictionary discovery (src/core/system_dict.c). */
void ll_system_dict_vec_free(ll_system_dict_vec *v);
int ll_system_dict_vec_scan(ll_system_dict_vec *v);
const ll_system_dict_entry *ll_system_dict_vec_find(const ll_system_dict_vec *v, const char *code);
int ll_system_dict_lookup(const char *code, char **aff_path, char **dic_path, char **code_out);

/* SRX sentence segmentation (src/core/srx.c). */
ll_srx *ll_srx_load(const char *path, const char *lang_code, char *err, size_t errsz);
/* regex_flags: LL_REGEX_ASCII_BOUNDARY (what ll_srx_load uses) gives \b the
 * meaning it has since JDK 19; 0 keeps the Unicode \b of earlier JDKs. */
ll_srx *ll_srx_load_flags(const char *path, const char *lang_code, unsigned regex_flags, char *err,
                          size_t errsz);
void ll_srx_free(ll_srx *srx);
int ll_srx_segment(const ll_srx *srx, const char *text, size_t **out_starts, size_t **out_ends,
                   size_t *out_n);

/* Multitoken speller (src/core/multitoken.c). */
ll_multitoken *ll_multitoken_new(const char **paths, size_t n_paths, ll_language *lang,
                                 char *err, size_t errsz);
void ll_multitoken_free(ll_multitoken *mt);
typedef int (*ll_multitoken_extra)(ll_language *lang, const char *word, ll_weighted_vec *out);
/* MultitokenSpeller.getAdditionalSuggestions(); not set by default. */
void ll_multitoken_set_extra(ll_multitoken *mt, ll_multitoken_extra extra);
/* MultitokenSpeller.isException(); not set by default. */
void ll_multitoken_set_exception(ll_multitoken *mt, int (*is_exception)(const char *original, const char *candidate));
/* is_misspelled: usually ll_speller_rejects(). */
int ll_multitoken_suggest(ll_multitoken *mt, ll_language *lang, int (*is_misspelled)(ll_language *lang, const char *word),
                          const char *original, int are_tokens_accepted, ll_strvec *out);
/* Asks lang->speller; 0 without one. */
int ll_speller_rejects(ll_language *lang, const char *word);

/* Rule filters: generic dispatch in src/core/filters.c. */
int ll_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
void ll_filters_free_language(ll_language *lang);
/* Shared rule-filter argument parsing (RuleFilterEvaluator semantics). */
typedef struct ll_filter_args {
    char *copy;
    char *keys[48];
    const char *vals[48];
    int n;
} ll_filter_args;

int ll_filter_args_parse(const char *args, const ll_token *tokens, int n_tokens,
                         const ll_raw_match *m, ll_filter_args *out);
void ll_filter_args_free(ll_filter_args *a);
const char *ll_filter_arg(const ll_filter_args *a, const char *key);
const char *ll_filter_arg_def(const ll_filter_args *a, const char *key, const char *def);
/* Java RuleFilter.getSkipCorrectedReference: returns sentence token index or -1. */
int ll_filter_ref_index(const ll_raw_match *m, int n_tokens, int ref);

int ll_filter_is_supported(ll_language *lang, const char *cls);
int ll_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                         const ll_raw_match *m, ll_rule_match *rm, ll_language *lang);
/* Spanish filter implementations (src/lang/es/spanish_filters.c). */
int ll_spanish_filter_is_supported(const char *cls);
int ll_spanish_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                                 const ll_raw_match *m, ll_rule_match *rm, ll_language *lang);
int ll_spanish_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
void ll_spanish_filters_free_language(ll_language *lang);
/* Shared filter implementation used by language packs that use LanguageTool's AdvancedSynthesizerFilter. */
int ll_shared_advanced_synthesizer_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                                          const ll_raw_match *m, ll_rule_match *rm, ll_language *lang);
/* PatternRuleTest compatibility (LanguageTool test date hack, etc.). */
void ll_set_test_mode(int enabled);
int ll_get_test_mode(void);

/* Spanish language pack hooks (src/lang/es/). */
int ll_spanish_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_spanish_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out);
int ll_spanish_prepare_token(ll_language *lang, const char *word, const char *prev, const char *next,
                             char **out_lookup, int *out_typo_apostrophe);
int ll_spanish_is_abbreviation(ll_language *lang, const char *word);
int ll_spanish_additional_tags(ll_tagger *t, const char *word, ll_reading **arr, size_t *n, size_t *cap);
int ll_spanish_spelling_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);
char *ll_spanish_prepare_spelling_line(ll_language *lang, const char *line);

/* English language pack hooks (src/lang/en/). */
int ll_english_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_english_load_language_us(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_english_load_language_gb(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_english_load_language_au(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_english_load_language_ca(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_english_load_language_nz(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_english_load_language_za(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_english_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out);
int ll_english_prepare_token(ll_language *lang, const char *word, const char *prev, const char *next,
                             char **out_lookup, int *out_typo_apostrophe);
int ll_english_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n);
int ll_english_filter_is_supported(const char *cls);
int ll_english_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                                 const ll_raw_match *m, ll_rule_match *rm, ll_language *lang);
int ll_english_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
void ll_english_filters_free_language(ll_language *lang);
int ll_english_chunk_sentence(ll_language *lang, ll_sentence *s);
void *ll_english_chunker_load(const char *data_dir, char *err, size_t errsz);
void ll_english_chunker_free(void *chunker);
int ll_english_synth_init(ll_synth_dict *synth, const char *data_dir, char *err, size_t errsz);
int ll_english_avsan_determiner(const ll_synth_dict *synth, const char *word,
                                int whitespace_before);
int ll_english_native_rules_init(ll_language *lang, const char *data_dir, char *err,
                                 size_t errsz);
int ll_language_add_native_rule(ll_language *lang, const ll_native_rule *nr);
int ll_native_add_rule(ll_language *lang, const char *id, const char *name,
                       const char *cat_id, const char *cat_name, const char *type,
                       const char *url, int default_off, int picky,
                       int (*match)(ll_language *, ll_rule *, ll_token *, size_t, const char *,
                                    ll_rule_match_vec *),
                       int (*text_match)(ll_language *, ll_rule *, const char *, ll_sentence *,
                                         size_t, ll_rule_match_vec *),
                       void *data, void (*free_data)(void *), char *err, size_t errsz);
int ll_native_push_match(ll_rule_match_vec *out, ll_rule *rule, size_t from, size_t to,
                         const char *message, const char *short_msg,
                         const char *const *suggestions, size_t n_suggestions);
int ll_generic_native_rules_init(ll_language *lang, const char *lang_code, char *err,
                                 size_t errsz);
int ll_generic_native_rules_init_extra(ll_language *lang, const char *lang_code,
                                       const char *data_dir, char *err, size_t errsz);
int ll_replace_native_rules_init(ll_language *lang, const char *lang_code,
                                 const char *data_dir, char *err, size_t errsz);
int ll_compound_native_rules_init(ll_language *lang, const char *lang_code,
                                  const char *data_dir, char *err, size_t errsz);
int ll_misc_native_rules_init(ll_language *lang, const char *lang_code,
                              const char *data_dir, char *err, size_t errsz);
int ll_repeated_native_rules_init(ll_language *lang, const char *lang_code,
                                  const char *data_dir, char *err, size_t errsz);
int ll_style_native_rules_init(ll_language *lang, const char *lang_code,
                               const char *data_dir, char *err, size_t errsz);
int ll_units_native_rules_init(ll_language *lang, const char *lang_code,
                               const char *data_dir, char *err, size_t errsz);
void *ll_native_rule_data(ll_language *lang, ll_rule *rule);
/* Frees the matches from the n-th one on. */
void ll_native_truncate(ll_rule_match_vec *v, size_t n);
/* Appends *m to out and clears it. */
int ll_native_move_match(ll_rule_match_vec *out, ll_rule_match *m);
char *ll_native_to_id(const ll_language *lang, const char *input);
/* Antipatterns of the German Java rules (src/lang/de/german_native.c). */
typedef enum {
    LL_DE_AP_WORD_REPEAT,
    LL_DE_AP_COMPOUND,
    LL_DE_AP_AGREEMENT,
    LL_DE_AP_AGREEMENT2,
    LL_DE_AP_CASE,
    LL_DE_AP_COMPOUND_INFINITIVE,
    LL_DE_AP_RELATIVE_CLAUSE,
    LL_DE_AP_SUBJECT_VERB,
    LL_DE_AP_VERB_AGREEMENT,
    LL_DE_AP_COUNT
} ll_de_antipatterns;
/* One flag per token: immunized, or covered by an antipattern of the set. NULL if out of memory. */
unsigned char *ll_german_immunized(ll_language *lang, ll_de_antipatterns set, ll_token *tokens,
                                   size_t n_tokens);
/* StringTools/AnalyzedTokenReadings helpers for text-level style rules (native_style.c). */
int ll_native_is_nonword(const char *token);
int ll_native_is_punctuation_mark(const char *token);
int ll_native_is_tagged(const ll_token *tok);
int ll_native_is_paragraph_end(const char *text, ll_sentence *sentences, size_t n, size_t idx);
/* The word is unknown to the variant's speller; 0 if there is no speller. */
int ll_german_rejects(ll_language *lang, const char *word);
int ll_german_native_rules_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_english_spelling_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_english_spelling_init_variant(ll_language *lang, const char *data_dir, const char *rule_id,
                                     const char *spelling_file, int map_gb_to_us,
                                     char *err, size_t errsz);
char *ll_english_prepare_spelling_line(ll_language *lang, const char *line);

/* Romanian language pack hooks (src/lang/ro/). */
int ll_romanian_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_asturian_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_portuguese_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_portuguese_load_language_pt(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_portuguese_load_language_br(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_portuguese_load_language_ao(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_portuguese_load_language_mz(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_german_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_german_load_language_de(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_german_load_language_at(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_german_load_language_ch(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_catalan_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_catalan_load_language_valencia(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_catalan_load_language_balear(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_breton_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_breton_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out);
int ll_breton_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n);
int ll_breton_date_check_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                                const ll_raw_match *m, ll_rule_match *rm);
/* AbstractWordCoherencyRule over <data_dir>/coherency.txt; msg_fmt takes the
 * two spellings and must outlive the language. */
int ll_add_coherency_rule(ll_language *lang, const char *data_dir, const char *id,
                          const char *name, const char *cat_id, const char *cat_name,
                          const char *type, const char *msg_fmt, char *err, size_t errsz);
/* The same over another list. A word with a tag that starts with one of the letters of
 * inflect gets the other spelling in the same form. */
int ll_add_inflected_coherency_rule(ll_language *lang, const char *data_dir, const char *file,
                                    const char *id, const char *name, const char *cat_id,
                                    const char *cat_name, const char *type, const char *msg_fmt,
                                    const char *short_msg, const char *inflect, char *err,
                                    size_t errsz);
/* ca, ca-ES-valencia, ca-ES-balear */
int ll_is_catalan_code(const char *code);
int ll_catalan_native_rules_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);
/* CatalanTagger.INSTANCE_CAT or INSTANCE_VAL, whatever the variant is */
int ll_catalan_is_tagged(ll_language *lang, const char *word, int valencian);
/* Fits the words around a replaced word to the suggestions; 0 = no match. */
int ll_catalan_fit_replacement(ll_language *lang, ll_rule *rule, const ll_token *tokens, size_t n,
                               const char *text, ll_rule_match *rm);
/* de, de-DE, de-AT, de-CH */
int ll_is_german_code(const char *code);
/* pt, pt-PT, pt-BR, pt-AO, pt-MZ */
int ll_is_portuguese_code(const char *code);
/* MessagesBundle_pt_BR / _pt_PT category name (the latter also for pt, pt-AO
 * and pt-MZ). */
const char *ll_portuguese_category(const char *code, const char *category_id);
/* src/lang/es/spanish_agreement.c */
int ll_spanish_native_rules_init(ll_language *lang, const char *lang_code, char *err, size_t errsz);
int ll_breton_native_rules_init(ll_language *lang, const char *lang_code, const char *data_dir,
                                char *err, size_t errsz);
int ll_romanian_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out);

/* Slovak language pack hooks (src/lang/sk/). */
int ll_slovak_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);

/* Danish language pack hooks (src/lang/da/). */
int ll_danish_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);

/* Italian language pack hooks (src/lang/it/). */
int ll_italian_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_italian_date_check_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                                 const ll_raw_match *m, ll_rule_match *rm);

/* French language pack hooks (src/lang/fr/). */
int ll_french_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_french_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out);
int ll_french_prepare_token(ll_language *lang, const char *word, const char *prev, const char *next,
                            char **out_lookup, int *out_typo_apostrophe);
int ll_french_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n);
int ll_french_tag_is_tagged(ll_language *lang, const char *word);
int ll_french_additional_tags(ll_tagger *t, const char *word, ll_reading **arr, size_t *n, size_t *cap);
char *ll_french_prepare_line(ll_language *lang, const char *line);
void ll_french_synth_init(ll_synth_dict *synth);
int ll_french_synth_with_tag_regex(const ll_synth_dict *synth, const char *lemma,
                                   const char *tag_pattern, ll_strvec *out);
int ll_french_spelling_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_french_spelling_word_suggestions(ll_language *lang, const char *word, ll_strvec *out);
int ll_french_priority_for_id(ll_language *lang, const char *id);
int ll_french_native_rules_init(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_french_filter_is_supported(const char *cls);
int ll_french_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                                const ll_raw_match *m, ll_rule_match *rm, ll_language *lang);
int ll_french_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
void ll_french_filters_free_language(ll_language *lang);

/* Galician language pack hooks (src/lang/gl/). */
int ll_galician_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz);
int ll_galician_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out);
int ll_galician_prepare_token(ll_language *lang, const char *word, const char *prev, const char *next,
                              char **out_lookup, int *out_typo_apostrophe);
int ll_galician_additional_tags(ll_tagger *t, const char *word, ll_reading **arr, size_t *n, size_t *cap);

/* Complete language bundles (src/core/bundle.c). */
typedef struct ll_bundle ll_bundle;
int ll_bundle_is_file(const char *path);
int ll_bundle_open(const char *path, ll_bundle **out, char *err, size_t errsz);
void ll_bundle_free(ll_bundle *b);
int ll_bundle_write(const char *path, const char *const *names,
                    const unsigned char *const *datas, const size_t *sizes,
                    size_t count, int compress, char *err, size_t errsz);
int ll_bundle_has(const ll_bundle *b, const char *name);
int ll_bundle_read(const ll_bundle *b, const char *name, char **data, size_t *len,
                   char *err, size_t errsz);
size_t ll_bundle_entry_count(const ll_bundle *b);
const char *ll_bundle_entry_name(const ll_bundle *b, size_t index);
uint32_t ll_bundle_entry_size(const ll_bundle *b, size_t index);
void ll_vfs_push(const void *bundle, const char *root);
void ll_vfs_pop(void);

/* Rule candidate index (src/core/rule_index.c). */
int ll_rule_index_build(ll_language *lang);
void ll_rule_index_free(ll_language *lang);
void ll_rule_index_mark(const ll_language *lang, const ll_sentence *s, uint8_t *run);
void ll_rule_index_mark_masks(const ll_language *lang, const ll_sentence *s, uint8_t *run,
                              uint64_t *masks, size_t mask_words);
int ll_rule_index_rule_always(const ll_language *lang, size_t rule_idx);

/* Analysis pipeline. opts, if any, has the cancel callback, asked before each
 * sentence. Returns 0 ok, -1 failed, -2 cancelled; out is the caller's to free
 * in every case. */
int ll_analyze_text_internal(ll_language *lang, const char *text, const ll_check_options *opts,
                             ll_sentence_vec *out, char *err, size_t errsz);

#endif
