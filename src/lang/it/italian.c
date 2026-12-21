#include "core/internal.h"
#include "core/utf8.h"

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

static int it_filter_is_supported(const char *cls) {
    return cls && strcmp(cls, "org.languagetool.rules.it.DateCheckFilter") == 0;
}

static int it_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                                const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    (void)text;
    (void)lang;
    if (!rule || !rule->filter_class) return 1;
    if (it_filter_is_supported(rule->filter_class))
        return ll_italian_date_check_filter(rule, tokens, n_tokens, m, rm);
    return 1;
}

static int it_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    (void)lang;
    (void)data_dir;
    (void)err;
    (void)errsz;
    return 0;
}

static void it_filters_free_language(ll_language *lang) { (void)lang; }

static int italian_order_suggestions(ll_language *lang, ll_strvec *suggestions, const char *word) {
    (void)lang;
    if (!suggestions || !word || ll_is_capitalized_word(word)) return 0;
    ll_strvec out = {0};
    for (size_t i = 0; i < suggestions->n; i++) {
        const char *s = suggestions->items[i];
        int drop = 0;
        if (s && ll_is_capitalized_word(s)) {
            char *lower = ll_utf8_tolower(s);
            if (lower) {
                for (size_t k = 0; k < suggestions->n; k++) {
                    if (suggestions->items[k] && strcmp(suggestions->items[k], lower) == 0) {
                        drop = 1;
                        break;
                    }
                }
                free(lower);
            }
        }
        if (!drop) ll_strvec_push(&out, s);
    }
    ll_strvec_free(suggestions);
    *suggestions = out;
    return 0;
}

static const ll_spelling_hooks italian_spelling_hooks = {
    .order_suggestions = italian_order_suggestions,
};

static const ll_language_ops italian_ops = {
    .tokenize = ll_word_tokenize,
    .filter_is_supported = it_filter_is_supported,
    .apply_filter = it_rule_apply_filter,
    .load_filters = it_filters_load_language,
    .free_filters = it_filters_free_language,
};

int ll_italian_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    memset(lang, 0, sizeof(*lang));
    ll_arena_init(&lang->arena);
    lang->ops = &italian_ops;
    if (!data_dir || !*data_dir) data_dir = LL_DEFAULT_DATA_ROOT "/it";
    lang->data_dir = strdup(data_dir);
    lang->code = strdup("it");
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

    char *p_dict = path_join(data_dir, "italian.dict");
    char *p_info = path_join(data_dir, "italian.info");
    char *p_added = path_join(data_dir, "added.txt");
    char *p_added_c = path_join(data_dir, "added_custom.txt");
    char *p_removed = path_join(data_dir, "removed.txt");
    char *p_removed_c = path_join(data_dir, "removed_custom.txt");
    char *p_synth = path_join(data_dir, "italian_synth.dict");
    char *p_synth_info = path_join(data_dir, "italian_synth.info");
    char *p_tags = path_join(data_dir, "italian_tags.txt");
    char *p_grammar = path_join(data_dir, "grammar.xml");
    char *p_grammar_pack = path_join(data_dir, "grammar.pack");
    char *p_disambig = path_join(data_dir, "disambiguation.xml");
    char *p_disambig_pack = path_join(data_dir, "disambiguation.pack");
    char *p_segment = path_join(data_dir, "segment.srx");
    char *p_spell_dict = path_join(data_dir, "hunspell/it_IT.dict");
    char *p_spell_info = path_join(data_dir, "hunspell/it_IT.info");
    char *p_spell_global = path_join(data_dir, "spelling_global.txt");
    int rc = -1;
    if (ll_tagger_init(&lang->tagger, p_dict, p_info, p_added, p_added_c, p_removed, p_removed_c,
                       err, errsz) != 0)
        goto cleanup;
    lang->tagger.tag_lowercase_with_uppercase = 1; /* BaseTagger default */
    if (ll_synth_dict_load(p_synth, p_synth_info, p_tags, &lang->synth, err, errsz) != 0) goto cleanup;
    {
        char *pa = path_join(data_dir, "added.txt");
        char *pr = path_join(data_dir, "removed.txt");
        char *pd = path_join(data_dir, "do-not-synthesize.txt");
        ll_synth_load_manual(&lang->synth, pa, pr, pd);
        free(pa); free(pr); free(pd);
    }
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
    if (ll_spelling_init(lang, &italian_spelling_hooks, "MORFOLOGIK_RULE_IT_IT",
                         "MORFOLOGIK_RULE_IT_IT", "Trovato un probabile errore di battitura.",
                         "Errore di battitura", err, errsz) != 0)
        goto cleanup;
    {
        char *p = path_join(data_dir, "hunspell/spelling.txt");
        if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); goto cleanup; } free(p); }
        if (ll_spelling_add_plain_file(lang, p_spell_global, err, errsz) != 0) goto cleanup;
        p = path_join(data_dir, "hunspell/ignore.txt");
        if (p) { if (ll_spelling_add_ignore_file(lang, p, err, errsz) != 0) { free(p); goto cleanup; } free(p); }
    }
    lang->srx = ll_srx_load(p_segment, "it_two", err, errsz);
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
    free(p_synth);
    free(p_synth_info);
    free(p_tags);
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
