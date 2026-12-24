#include "lang/pt/portuguese.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static const ll_pt_variant pt_variants[] = {
    /* Plain "pt" has no rules of its own; its default variant is pt-PT. */
    {"pt", NULL, "pt-PT-90", "MORFOLOGIK_RULE_PT", 0, 0, 0},
    {"pt-PT", "pt-PT", "pt-PT-90", "MORFOLOGIK_RULE_PT_PT", 0, 1, 0},
    {"pt-BR", "pt-BR", "pt-BR", "MORFOLOGIK_RULE_PT_BR", 1, 0, 0},
    {"pt-AO", "pt-AO", "pt-PT-45", "MORFOLOGIK_RULE_PT_AO", 0, 0, 1},
    {"pt-MZ", "pt-MZ", "pt-PT-45", "MORFOLOGIK_RULE_PT_MZ", 0, 0, 1},
};

const ll_pt_variant *ll_portuguese_variant(const ll_language *lang) {
    for (size_t i = 0; lang && i < sizeof(pt_variants) / sizeof(pt_variants[0]); i++)
        if (strcmp(pt_variants[i].code, ll_language_variant(lang)) == 0) return &pt_variants[i];
    return &pt_variants[0];
}

/* Portuguese.id2prio */
static const struct {
    const char *id;
    int priority;
} pt_priorities[] = {
    {"FRAGMENT_TWO_ARTICLES", 50},
    {"DEGREE_MINUTES_SECONDS", 30},
    {"INTERJECTIONS_PUNTUATION", 20},
    {"CONFUSION_POR_PÔR_V2", 10},
    {"PARONYM_POLITICA_523", 10},
    {"PARONYM_PRONUNCIA_262", 10},
    {"PARONYM_CRITICA_397", 10},
    {"PARONYM_INICIO_169", 10},
    {"LP_PARONYMS", 10},
    {"PARONYM_MUSICO_499_bis", 10},
    {"NA_NÃO", 10},
    {"VERB_COMMA_CONJUNCTION", 10},
    {"HOMOPHONE_AS_CARD", 5},
    {"TODOS_FOLLOWED_BY_NOUN_PLURAL", 3},
    {"TODOS_FOLLOWED_BY_NOUN_SINGULAR", 2},
    {"AUSENCIA_VIRGULA", 1},
    {"EMAIL", 1},
    {"UNPAIRED_BRACKETS", -5},
    {"PROFANITY", -6},
    {"PT_BARBARISMS_REPLACE", -10},
    {"BARBARISMS_PT_PT_V4", -10},
    {"PT_PT_SIMPLE_REPLACE", -11},
    {"PT_REDUNDANCY_REPLACE", -12},
    {"PT_WORDINESS_REPLACE", -13},
    {"PT_CLICHE_REPLACE", -17},
    {"INTERNET_ABBREVIATIONS", -24},
    {"CHILDISH_LANGUAGE", -25},
    {"ARCHAISMS", -26},
    {"INFORMALITIES", -27},
    {"BIASED_OPINION_WORDS", -31},
    {"PT_AGREEMENT_REPLACE", -35},
    {"CONTA_TO", -44},
    {"PT_DIACRITICS_REPLACE", -45},
    {"DIACRITICS", -45},
    {"PT_COMPOUNDS_POST_REFORM", -45},
    {"AUX_VERBO", -45},
    {"ENSINO_A_DISTANCIA", -45},
    {"OQ_O_QUE_ORTHOGRAPHY", -45},
    {"PT_ENGLISH_CONTRACTION_ORTHOGRAPHY", -45},
    {"EMAIL_SEM_HIFEN", -45},
    {"PRETERITO_PERFEITO", -51},
    {"PT_BR_SIMPLE_REPLACE", -51},
    {"CRASE_CONFUSION", -54},
    {"NAO_MILITARES_CIVIS", -54},
    {"NA_QUELE", -54},
    {"NOTAS_FICAIS", -54},
    {"GENERAL_VERB_AGREEMENT_ERRORS", -55},
    {"GENERAL_NUMBER_AGREEMENT_ERRORS", -56},
    {"GENERAL_GENDER_NUMBER_AGREEMENT_ERRORS", -56},
    {"FINAL_STOPS", -75},
    {"EU_NÓS_REMOVAL", -90},
    {"COLOCAÇÃO_ADVÉRBIO", -90},
    {"FAZER_USO_DE-USAR-RECORRER", -90},
    {"FORMAL_T-V_DISTINCTION", -100},
    {"FORMAL_T-V_DISTINCTION_ALL", -101},
    {"REPEATED_WORDS", -210},
    {"PT_WIKIPEDIA_COMMON_ERRORS", -500},
    {"UPPERCASE_SENTENCE_START", -600},
    {"FILLER_WORDS_PT", -990},
    {"TOO_LONG_SENTENCE", -997},
    {"TOO_LONG_PARAGRAPH", -998},
    {"READABILITY_RULE_SIMPLE_PT", -1100},
    {"READABILITY_RULE_DIFFICULT_PT", -1101},
    {"UNKNOWN_WORD", -2000},
};

static int starts_with(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

int ll_portuguese_priority_for_id(ll_language *lang, const char *id) {
    if (!id) return 0;
    if (ll_portuguese_variant(lang)->is_european) {
        if (strcmp(id, "PT_COMPOUNDS_POST_REFORM") == 0) return 1;
        if (strcmp(id, "PORTUGUESE_OLD_SPELLING_INTERNAL") == 0) return -9;
    }
    if (starts_with(id, "MORFOLOGIK_RULE")) return -50;
    if (starts_with(id, "PT_SIMPLE_REPLACE_ORTHOGRAPHY")) return -49;
    if (starts_with(id, "PT_MULTITOKEN_SPELLING")) return -48;
    if (starts_with(id, "ACENTUAÇÃO_VOGAL_ÊNCLISE")) return -51;
    if (starts_with(id, "COLOCACAO_PRONOMINAL_COM_ATRATOR")) return -52;
    for (size_t i = 0; i < sizeof(pt_priorities) / sizeof(pt_priorities[0]); i++)
        if (strcmp(pt_priorities[i].id, id) == 0) return pt_priorities[i].priority;
    return ll_base_priority_for_id(id);
}

static const ll_language_ops portuguese_ops = {
    .tokenize = ll_portuguese_tokenize,
    .prepare_token = ll_portuguese_prepare_token,
    .normalize_token_to_lookup = 1,
    .mark_apostrophes = LL_MARK_TYPEWRITER_APOSTROPHE,
    .tag_word = ll_portuguese_tag_word,
    .prepare_multitoken_line = ll_portuguese_prepare_line,
    .prepare_spelling_line = ll_portuguese_prepare_line,
    .filter_is_supported = ll_portuguese_filter_is_supported,
    .apply_filter = ll_portuguese_apply_filter,
    .load_filters = ll_portuguese_filters_load,
    .free_filters = ll_portuguese_filters_free,
    .rule_priority_for_id = ll_portuguese_priority_for_id,
};

/* data_dir/[sub/]name[suffix] in a reusable buffer. */
typedef struct {
    char buf[8][4096];
    unsigned next;
} path_set;

static const char *path_of(path_set *p, const char *dir, const char *sub, const char *name) {
    char *out = p->buf[p->next++ % 8];
    snprintf(out, sizeof(p->buf[0]), "%s/%s%s%s", dir, sub ? sub : "", sub ? "/" : "", name);
    return out;
}

/* Optional rule file: <base>.pack when present, else <base>.xml. */
static int load_optional_rules(ll_language *lang, ll_parse_ctx *ctx, const char *data_dir,
                               const char *sub, const char *base) {
    path_set paths = {.next = 0};
    char name[64];
    snprintf(name, sizeof(name), "%s.pack", base);
    const char *pack = path_of(&paths, data_dir, sub, name);
    if (ll_pack_exists(pack)) return ll_grammar_load_extra_pack(&lang->grammar, ctx, pack);
#ifdef LL_USE_XML
    snprintf(name, sizeof(name), "%s.xml", base);
    const char *xml = path_of(&paths, data_dir, sub, name);
    if (ll_pack_exists(xml)) return ll_grammar_load_extra(&lang->grammar, ctx, xml, NULL);
#endif
    return 0;
}

static int load_rules(ll_language *lang, ll_parse_ctx *ctx, const char *dir, const char *rules_dir) {
    path_set p = {.next = 0};
    const char *pack = path_of(&p, dir, NULL, "grammar.pack");
    int rc = ll_pack_exists(pack)
                 ? ll_pack_load_grammar(pack, &lang->grammar, ctx)
                 : ll_grammar_load(&lang->grammar, ctx, path_of(&p, dir, NULL, "grammar.xml"), NULL);
    if (rc != 0 || load_optional_rules(lang, ctx, dir, NULL, "style") != 0) return -1;
    if (rules_dir && (load_optional_rules(lang, ctx, dir, rules_dir, "grammar") != 0 ||
                      load_optional_rules(lang, ctx, dir, rules_dir, "style") != 0))
        return -1;
    ll_grammar_set_repetition_short(&lang->grammar, &lang->arena, "Repetição de palavra");
    return 0;
}

/* PortugueseHybridDisambiguator */
static int load_disambiguator(ll_language *lang, ll_parse_ctx *ctx, const char *dir) {
    path_set p = {.next = 0};
    ll_disambiguator *d = &lang->disambig;
    const char *pack = path_of(&p, dir, NULL, "disambiguation.pack");
    int rc = ll_pack_exists(pack)
                 ? ll_disambiguator_load_pack(d, ctx, pack, NULL, NULL, 0, 0)
                 : ll_disambiguator_load(d, ctx, path_of(&p, dir, NULL, "disambiguation.xml"), NULL,
                                         path_of(&p, dir, NULL, "disambiguation-global.xml"), NULL,
                                         NULL, 0, 0);
    if (rc != 0) return -1;
    d->chunkers[0] = ll_mw_chunker_load(path_of(&p, dir, NULL, "spelling_global.txt"),
                                        LL_MWC_ALL_UPPER | LL_MWC_TITLECASE | LL_MWC_IGNORE_SPELLING,
                                        "NPCN000");
    d->chunkers[1] = ll_mw_chunker_load(path_of(&p, dir, NULL, "multiwords.txt"),
                                        LL_MWC_FIRST_CAPITALIZED | LL_MWC_ALL_UPPER |
                                            LL_MWC_TITLECASE | LL_MWC_IGNORE_SPELLING |
                                            LL_MWC_REMOVE_PREVIOUS_TAGS,
                                        NULL);
    if (!d->chunkers[0] || !d->chunkers[1]) {
        ll_set_error(ctx->err, ctx->errsz, "failed to load Portuguese multiword lists");
        return -1;
    }
    if (ll_tagger_init(&d->english_tagger, path_of(&p, dir, NULL, "english.dict"),
                       path_of(&p, dir, NULL, "english.info"), path_of(&p, dir, NULL, "english_added.txt"),
                       path_of(&p, dir, NULL, "english_added_custom.txt"),
                       path_of(&p, dir, NULL, "english_removed.txt"),
                       path_of(&p, dir, NULL, "english_removed_custom.txt"), ctx->err, ctx->errsz) != 0)
        return -1;
    d->has_english = 1;
    return 0;
}

static int load_words(ll_language *lang, const char *dir, const char *spell_dict, char *err, size_t errsz) {
    path_set p = {.next = 0};
    char dict[64], info[64];
    snprintf(dict, sizeof(dict), "%s.dict", spell_dict);
    snprintf(info, sizeof(info), "%s.info", spell_dict);
    lang->speller = ll_speller_new(path_of(&p, dir, "spelling", dict),
                                   path_of(&p, dir, "spelling", info), err, errsz);
    return lang->speller ? ll_portuguese_spelling_init(lang, dir, err, errsz) : -1;
}

static int load_multitoken(ll_language *lang, const char *dir, char *err, size_t errsz) {
    path_set p = {.next = 0};
    const char *lists[] = {path_of(&p, dir, NULL, "multiwords.txt"),
                           path_of(&p, dir, NULL, "spelling_global.txt"),
                           path_of(&p, dir, NULL, "hyphenated_words.txt")};
    lang->multitoken = ll_multitoken_new(lists, 3, lang, err, errsz);
    return lang->multitoken ? 0 : -1;
}

static int load_variant(ll_language *lang, const char *code, const char *dir, char *err, size_t errsz) {
    if (!dir || !*dir) dir = LL_DEFAULT_DATA_ROOT "/pt";
    if (ll_language_start(lang, &portuguese_ops, code, dir, err, errsz) != 0) return -1;
    const ll_pt_variant *variant = ll_portuguese_variant(lang);
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &lang->arena;
    ctx.regex_pool = &lang->regex_pool;
    ctx.err = err;
    ctx.errsz = errsz;

    path_set p = {.next = 0};
    if (lang->words_loaded) goto rules;
    const char *added = path_of(&p, dir, NULL, "added.txt");
    const char *removed = path_of(&p, dir, NULL, "removed.txt");
    if (ll_tagger_init(&lang->tagger, path_of(&p, dir, NULL, "portuguese.dict"),
                       path_of(&p, dir, NULL, "portuguese.info"), added,
                       path_of(&p, dir, NULL, "added_custom.txt"), removed,
                       path_of(&p, dir, NULL, "removed_custom.txt"), err, errsz) != 0)
        return -1;
    if (ll_synth_dict_load(path_of(&p, dir, NULL, "portuguese_synth.dict"),
                           path_of(&p, dir, NULL, "portuguese_synth.info"),
                           path_of(&p, dir, NULL, "portuguese_tags.txt"), &lang->synth, err, errsz) != 0)
        return -1;
    ll_synth_load_manual(&lang->synth, path_of(&p, dir, NULL, "added.txt"),
                         path_of(&p, dir, NULL, "removed.txt"),
                         path_of(&p, dir, NULL, "do-not-synthesize.txt"));
    ll_portuguese_synth_init(&lang->synth);
    if (load_words(lang, dir, variant->spell_dict, err, errsz) != 0) return -1;
    lang->words_loaded = 1;
    if (lang->speller_only) return 0;

rules:
    if (load_rules(lang, &ctx, dir, variant->rules_dir) != 0) return -1;
    if (load_disambiguator(lang, &ctx, dir) != 0) return -1;
    if (ll_filters_load_language(lang, dir, err, errsz) != 0) return -1;
    if (load_multitoken(lang, dir, err, errsz) != 0) return -1;
    /* With an ASCII \b the "m." abbreviation would match at the end of "também." */
    lang->srx = ll_srx_load_flags(path_of(&p, dir, NULL, "segment.srx"), "pt_two", 0, err, errsz);
    if (!lang->srx) return -1;
    if (ll_portuguese_native_rules_init(lang, dir, err, errsz) != 0) return -1;
    lang->loaded = 1;
    return 0;
}

int ll_portuguese_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, "pt", data_dir, err, errsz);
}
int ll_portuguese_load_language_pt(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, "pt-PT", data_dir, err, errsz);
}
int ll_portuguese_load_language_br(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, "pt-BR", data_dir, err, errsz);
}
int ll_portuguese_load_language_ao(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, "pt-AO", data_dir, err, errsz);
}
int ll_portuguese_load_language_mz(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, "pt-MZ", data_dir, err, errsz);
}
