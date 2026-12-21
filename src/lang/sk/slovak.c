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

static int sk_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    (void)lang;
    (void)data_dir;
    (void)err;
    (void)errsz;
    return 0;
}

static void sk_filters_free_language(ll_language *lang) { (void)lang; }

static const ll_spelling_hooks slovak_spelling_hooks = {0};

static const ll_language_ops slovak_ops = {
    .tokenize = ll_word_tokenize,
    .load_filters = sk_filters_load_language,
    .free_filters = sk_filters_free_language,
};

int ll_slovak_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    memset(lang, 0, sizeof(*lang));
    ll_arena_init(&lang->arena);
    lang->ops = &slovak_ops;
    if (!data_dir || !*data_dir) data_dir = LL_DEFAULT_DATA_ROOT "/sk";
    lang->data_dir = strdup(data_dir);
    lang->code = strdup("sk");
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

    char *p_dict = path_join(data_dir, "slovak.dict");
    char *p_info = path_join(data_dir, "slovak.info");
    char *p_added = path_join(data_dir, "added.txt");
    char *p_removed = path_join(data_dir, "removed.txt");
    char *p_synth = path_join(data_dir, "slovak_synth.dict");
    char *p_synth_info = path_join(data_dir, "slovak_synth.info");
    char *p_tags = path_join(data_dir, "slovak_tags.txt");
    char *p_grammar = path_join(data_dir, "grammar.xml");
    char *p_grammar_pack = path_join(data_dir, "grammar.pack");
    char *p_typography = path_join(data_dir, "grammar-typography.xml");
    char *p_segment = path_join(data_dir, "segment.srx");
    char *p_spell_dict = path_join(data_dir, "hunspell/sk_SK.dict");
    char *p_spell_info = path_join(data_dir, "hunspell/sk_SK.info");
    char *p_spell_global = path_join(data_dir, "spelling_global.txt");
    int rc = -1;
    if (ll_tagger_init(&lang->tagger, p_dict, p_info, p_added, NULL, p_removed, NULL,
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
    } else {
        if (ll_grammar_load(&lang->grammar, &ctx, p_grammar, NULL) != 0) goto cleanup;
        if (ll_grammar_load_extra(&lang->grammar, &ctx, p_typography, NULL) != 0) goto cleanup;
    }
    /* Slovak has no disambiguation.xml; the zero-initialized disambiguator is a no-op. */
    lang->speller = ll_speller_new(p_spell_dict, p_spell_info, err, errsz);
    if (!lang->speller) goto cleanup;
    if (ll_spelling_init(lang, &slovak_spelling_hooks, "MORFOLOGIK_RULE_SK_SK",
                         "MORFOLOGIK_RULE_SK_SK", "Nájdený pravdepodobný preklep", "Preklep",
                         err, errsz) != 0)
        goto cleanup;
    {
        char *p = path_join(data_dir, "hunspell/spelling.txt");
        if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); goto cleanup; } free(p); }
        if (ll_spelling_add_plain_file(lang, p_spell_global, err, errsz) != 0) goto cleanup;
        p = path_join(data_dir, "hunspell/ignore.txt");
        if (p) { if (ll_spelling_add_ignore_file(lang, p, err, errsz) != 0) { free(p); goto cleanup; } free(p); }
    }
    lang->srx = ll_srx_load(p_segment, "sk_two", err, errsz);
    if (!lang->srx) goto cleanup;
    lang->loaded = 1;
    rc = 0;
cleanup:
    free(p_dict);
    free(p_info);
    free(p_added);
    free(p_removed);
    free(p_synth);
    free(p_synth_info);
    free(p_tags);
    free(p_grammar);
    free(p_grammar_pack);
    free(p_typography);
    free(p_segment);
    free(p_spell_dict);
    free(p_spell_info);
    free(p_spell_global);
    return rc;
}
