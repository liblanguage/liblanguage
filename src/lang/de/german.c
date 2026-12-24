#include "lang/de/german.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const ll_de_variant de_variants[] = {
    {"de", NULL, "de_DE", "GERMAN_SPELLER_RULE", NULL, 0},
    {"de-DE", "de-DE-AT", "de_DE", "GERMAN_SPELLER_RULE", NULL, 0},
    {"de-AT", "de-DE-AT", "de_AT", "AUSTRIAN_GERMAN_SPELLER_RULE", "spelling-de-AT.txt", 0},
    {"de-CH", "de-CH", "de_CH", "SWISS_GERMAN_SPELLER_RULE", "spelling-de-CH.txt", 1},
};

const ll_de_variant *ll_german_variant(const ll_language *lang) {
    const ll_german *g = ll_german_state(lang);
    return g ? g->variant : &de_variants[0];
}

ll_german *ll_german_state(const ll_language *lang) { return lang ? (ll_german *)lang->state : NULL; }

static const struct {
    const char *id;
    int priority;
} de_priorities[] = {
#include "lang/de/german_priorities.inc"
};

int ll_german_priority_for_id(ll_language *lang, const char *id) {
    (void)lang;
    if (!id) return 0;
    for (size_t i = 0; i < sizeof(de_priorities) / sizeof(de_priorities[0]); i++)
        if (strcmp(de_priorities[i].id, id) == 0) return de_priorities[i].priority;
    if (ll_de_starts(id, "DE_PROHIBITED_COMPOUNDS_")) return -4;
    if (ll_de_starts(id, "DE_MULTITOKEN_SPELLING")) return -2;
    if (ll_de_starts(id, "CONFUSION_RULE_")) return -1;
    return ll_base_priority_for_id(id);
}

/* GermanWordTokenizer: "_" and the low quotation mark are delimiters as well. */
int ll_german_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out) {
    if (!strchr(text, '_') && !strstr(text, "\xE2\x80\x9A")) return ll_word_tokenize(lang, text, out);
    char *ends = (char *)calloc(strlen(text) + 1, 1);
    if (!ends) return -1;
    for (size_t i = 0; text[i]; i++) {
        size_t n = text[i] == '_' ? 1 : strncmp(text + i, "\xE2\x80\x9A", 3) == 0 ? 3 : 0;
        if (n) ends[i] = ends[i + n] = 1;
    }
    int rc = ll_word_tokenize_split(lang, text, ends, out);
    free(ends);
    return rc;
}

static void free_state(ll_language *lang) {
    ll_german *g = ll_german_state(lang);
    if (!g) return;
    ll_german_tagger_free(g);
    ll_german_compound_free(g);
    ll_german_chunker_free(g->chunker);
    ll_german_verb_forms_free(g);
    free(g);
    lang->state = NULL;
}

static const ll_language_ops german_ops = {
    .tokenize = ll_german_tokenize,
    .tag_word = ll_german_tag_word,
    .tag_sentence = ll_german_tag_sentence,
    .post_chunk_sentence = ll_german_chunk_sentence,
    .expand_spelling_line = ll_german_expand_line,
    .expand_multitoken_line = ll_german_multitoken_lines,
    .filter_is_supported = ll_german_filter_is_supported,
    .apply_filter = ll_german_apply_filter,
    .load_filters = ll_german_filters_load,
    .free_filters = ll_german_filters_free,
    .free_state = free_state,
    .rule_priority_for_id = ll_german_priority_for_id,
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
    if (rules_dir && load_optional_rules(lang, ctx, dir, rules_dir, "grammar") != 0) return -1;
    ll_grammar_set_repetition_short(&lang->grammar, &lang->arena, "Wortwiederholung");
    return 0;
}

/* GermanRuleDisambiguator */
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
    static const struct {
        const char *name;
        unsigned flags;
    } lists[] = {
        {"multitoken-ignore.txt", LL_MWC_FIRST_CAPITALIZED | LL_MWC_ALL_UPPER | LL_MWC_IGNORE_SPELLING},
        {"spelling_global.txt", LL_MWC_ALL_UPPER | LL_MWC_IGNORE_SPELLING},
        {"multitoken-suggest.txt", LL_MWC_FIRST_CAPITALIZED | LL_MWC_ALL_UPPER | LL_MWC_IGNORE_SPELLING},
    };
    for (int i = 0; i < 3; i++) {
        d->chunkers[i] = ll_mw_chunker_load(path_of(&p, dir, NULL, lists[i].name), lists[i].flags, "_NONE_");
        if (!d->chunkers[i]) {
            ll_set_error(ctx->err, ctx->errsz, "failed to load %s", lists[i].name);
            return -1;
        }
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

static int load_variant(ll_language *lang, const ll_de_variant *variant, const char *dir, char *err, size_t errsz) {
    if (!dir || !*dir) dir = LL_DEFAULT_DATA_ROOT "/de";
    if (ll_language_start(lang, &german_ops, variant->code, dir, err, errsz) != 0) return -1;
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &lang->arena;
    ctx.regex_pool = &lang->regex_pool;
    ctx.err = err;
    ctx.errsz = errsz;

    path_set p = {.next = 0};
    ll_german *g = ll_german_state(lang);
    if (lang->words_loaded) goto rules;
    g = (ll_german *)calloc(1, sizeof(*g));
    if (!g) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    lang->state = g;
    g->variant = variant;
    if (ll_tagger_init(&lang->tagger, path_of(&p, dir, NULL, "german.dict"), path_of(&p, dir, NULL, "german.info"),
                       path_of(&p, dir, NULL, "added.txt"), path_of(&p, dir, NULL, "added_custom.txt"),
                       path_of(&p, dir, NULL, "removed.txt"), path_of(&p, dir, NULL, "removed_custom.txt"), err,
                       errsz) != 0)
        return -1;
    if (ll_synth_dict_load(path_of(&p, dir, NULL, "german_synth.dict"), path_of(&p, dir, NULL, "german_synth.info"),
                           path_of(&p, dir, NULL, "german_tags.txt"), &lang->synth, err, errsz) != 0)
        return -1;
    ll_synth_load_manual(&lang->synth, path_of(&p, dir, NULL, "added.txt"), path_of(&p, dir, NULL, "removed.txt"),
                         path_of(&p, dir, NULL, "do-not-synthesize.txt"));
    ll_german_synth_init(lang);
    if (ll_german_compound_init(g, dir, err, errsz) != 0 || ll_german_tagger_init(lang, dir, err, errsz) != 0)
        return -1;
    if (ll_german_spelling_init(lang, dir, err, errsz) != 0) return -1;
    ll_german_verb_forms_free(g);
    lang->words_loaded = 1;
    if (lang->speller_only) return 0;

rules:
    if (!g->chunker) g->chunker = ll_german_chunker_new();
    if (!g->chunker) {
        ll_set_error(err, errsz, "failed to compile the German chunker");
        return -1;
    }
    if (load_rules(lang, &ctx, dir, variant->rules_dir) != 0 || load_disambiguator(lang, &ctx, dir) != 0) return -1;
    if (ll_filters_load_language(lang, dir, err, errsz) != 0) return -1;
    lang->srx = ll_srx_load(path_of(&p, dir, NULL, "segment.srx"), "de_two", err, errsz);
    if (!lang->srx) return -1;
    lang->loaded = 1;
    return 0;
}

int ll_german_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, &de_variants[0], data_dir, err, errsz);
}
int ll_german_load_language_de(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, &de_variants[1], data_dir, err, errsz);
}
int ll_german_load_language_at(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, &de_variants[2], data_dir, err, errsz);
}
int ll_german_load_language_ch(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, &de_variants[3], data_dir, err, errsz);
}
