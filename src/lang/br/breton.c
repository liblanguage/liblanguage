#include "core/internal.h"

#include <stdlib.h>
#include <string.h>

static char *path_join(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static int br_filter_is_supported(const char *cls) {
    return cls && strcmp(cls, "org.languagetool.rules.br.DateCheckFilter") == 0;
}

static int br_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                                const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    (void)text;
    (void)lang;
    if (!rule || !rule->filter_class) return 1;
    if (br_filter_is_supported(rule->filter_class))
        return ll_breton_date_check_filter(rule, tokens, n_tokens, m, rm);
    return 1;
}

static int br_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    (void)lang;
    (void)data_dir;
    (void)err;
    (void)errsz;
    return 0;
}

static void br_filters_free_language(ll_language *lang) { (void)lang; }

static const ll_spelling_hooks breton_spelling_hooks = {
    .ignore_tagged_words = 1,
    .split_on_hyphen = 1, /* MorfologikBretonSpellerRule.tokenizingPattern() */
};

static const ll_language_ops breton_ops = {
    .tokenize = ll_breton_tokenize,
    .tag_word = ll_breton_tag_word,
    .filter_is_supported = br_filter_is_supported,
    .apply_filter = br_rule_apply_filter,
    .load_filters = br_filters_load_language,
    .free_filters = br_filters_free_language,
};

int ll_breton_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    memset(lang, 0, sizeof(*lang));
    ll_arena_init(&lang->arena);
    lang->ops = &breton_ops;
    if (!data_dir || !*data_dir) data_dir = LL_DEFAULT_DATA_ROOT "/br";
    lang->data_dir = strdup(data_dir);
    lang->code = strdup("br");
    if (!lang->data_dir || !lang->code) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &lang->arena;
    ctx.regex_pool = &lang->regex_pool;
    ctx.err = err;
    ctx.errsz = errsz;

    char *p_dict = path_join(data_dir, "breton.dict");
    char *p_info = path_join(data_dir, "breton.info");
    char *p_added = path_join(data_dir, "added.txt");
    char *p_added_c = path_join(data_dir, "added_custom.txt");
    char *p_removed = path_join(data_dir, "removed.txt");
    char *p_removed_c = path_join(data_dir, "removed_custom.txt");
    char *p_grammar = path_join(data_dir, "grammar.xml");
    char *p_grammar_pack = path_join(data_dir, "grammar.pack");
    char *p_disambig = path_join(data_dir, "disambiguation.xml");
    char *p_disambig_pack = path_join(data_dir, "disambiguation.pack");
    char *p_segment = path_join(data_dir, "segment.srx");
    char *p_spell_dict = path_join(data_dir, "hunspell/br_FR.dict");
    char *p_spell_info = path_join(data_dir, "hunspell/br_FR.info");
    char *p_spell_global = path_join(data_dir, "spelling_global.txt");
    int rc = -1;
    if (ll_tagger_init(&lang->tagger, p_dict, p_info, p_added, p_added_c, p_removed, p_removed_c,
                       err, errsz) != 0)
        goto cleanup;
    if (ll_pack_exists(p_grammar_pack)) {
        if (ll_pack_load_grammar(p_grammar_pack, &lang->grammar, &ctx) != 0) goto cleanup;
    } else if (ll_grammar_load(&lang->grammar, &ctx, p_grammar, NULL) != 0) {
        goto cleanup;
    }
    if (ll_pack_exists(p_disambig_pack)) {
        if (ll_disambiguator_load_pack(&lang->disambig, &ctx, p_disambig_pack, NULL,
                                       NULL, 0, 0) != 0)
            goto cleanup;
    } else if (ll_disambiguator_load(&lang->disambig, &ctx, p_disambig, NULL, NULL, NULL,
                                     NULL, 0, 0) != 0) {
        goto cleanup;
    }
    lang->speller = ll_speller_new(p_spell_dict, p_spell_info, err, errsz);
    if (!lang->speller) goto cleanup;
    if (ll_spelling_init(lang, &breton_spelling_hooks, "MORFOLOGIK_RULE_BR_FR",
                         "MORFOLOGIK_RULE_BR_FR", "Fazi reizhskrivañ posupl kavet.",
                         "Fazi reizhskrivañ", err, errsz) != 0)
        goto cleanup;
    lang->spelling->rule.category_name = ll_arena_strdup(&lang->arena, "Fazi bizskrivañ posupl");
    {
        char *p = path_join(data_dir, "hunspell/spelling.txt");
        if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); goto cleanup; } free(p); }
        if (ll_spelling_add_plain_file(lang, p_spell_global, err, errsz) != 0) goto cleanup;
        p = path_join(data_dir, "hunspell/ignore.txt");
        if (p) { if (ll_spelling_add_ignore_file(lang, p, err, errsz) != 0) { free(p); goto cleanup; } free(p); }
    }
    lang->srx = ll_srx_load(p_segment, "br_two", err, errsz);
    if (!lang->srx) goto cleanup;
    lang->loaded = 1;
    rc = 0;
cleanup:
    free(p_dict);
    free(p_info);
    free(p_added);
    free(p_added_c);
    free(p_removed);
    free(p_removed_c);
    free(p_grammar);
    free(p_grammar_pack);
    free(p_disambig);
    free(p_disambig_pack);
    free(p_segment);
    free(p_spell_dict);
    free(p_spell_info);
    free(p_spell_global);
    return rc;
}
