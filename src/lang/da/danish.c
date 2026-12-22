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

static int da_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    (void)lang;
    (void)data_dir;
    (void)err;
    (void)errsz;
    return 0;
}

static void da_filters_free_language(ll_language *lang) { (void)lang; }

static const ll_language_ops danish_ops = {
    .tokenize = ll_word_tokenize,
    .load_filters = da_filters_load_language,
    .free_filters = da_filters_free_language,
};

int ll_danish_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    memset(lang, 0, sizeof(*lang));
    ll_arena_init(&lang->arena);
    lang->ops = &danish_ops;
    if (!data_dir || !*data_dir) data_dir = LL_DEFAULT_DATA_ROOT "/da";
    lang->data_dir = strdup(data_dir);
    lang->code = strdup("da");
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

    char *p_dict = path_join(data_dir, "danish.dict");
    char *p_info = path_join(data_dir, "danish.info");
    char *p_added = path_join(data_dir, "added.txt");
    char *p_added_c = path_join(data_dir, "added_custom.txt");
    char *p_removed = path_join(data_dir, "removed.txt");
    char *p_removed_c = path_join(data_dir, "removed_custom.txt");
    char *p_grammar = path_join(data_dir, "grammar.xml");
    char *p_grammar_pack = path_join(data_dir, "grammar.pack");
    char *p_disambig = path_join(data_dir, "disambiguation.xml");
    char *p_disambig_pack = path_join(data_dir, "disambiguation.pack");
    char *p_segment = path_join(data_dir, "segment.srx");
    int rc = -1;
    if (ll_tagger_init(&lang->tagger, p_dict, p_info, p_added, p_added_c, p_removed, p_removed_c,
                       err, errsz) != 0)
        goto cleanup;
    lang->tagger.tag_lowercase_with_uppercase = 1; /* BaseTagger default */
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
    lang->srx = ll_srx_load(p_segment, "da_two", err, errsz);
    if (!lang->srx) goto cleanup;
    {
        char *aff = path_join(data_dir, "hunspell/da_DK.aff");
        char *dic = path_join(data_dir, "hunspell/da_DK.dic");
        char *ign = path_join(data_dir, "hunspell/ignore.txt");
        char *spl = path_join(data_dir, "hunspell/spelling.txt");
        char *global = path_join(data_dir, "spelling_global.txt");
        char *pro = path_join(data_dir, "hunspell/prohibit.txt");
        char *prc = path_join(data_dir, "hunspell/prohibit_custom.txt");
        if (aff && dic) lang->hunspell = ll_hunspell_open(aff, dic, NULL, 0);
        if (ll_spelling_init(lang, &ll_hunspell_spelling_hooks, "HUNSPELL_RULE",
                             "Mulig stavefejl", "Mulig stavefejl fundet", "Stavefejl", err,
                             errsz) != 0) {
            free(aff); free(dic); free(ign); free(spl); free(global); free(pro); free(prc);
            goto cleanup;
        }
        lang->spelling->rule.category_name = ll_arena_strdup(&lang->arena, "Mulig slåfejl");
        if (ign) ll_spelling_add_ignore_file(lang, ign, NULL, 0);
        if (spl) ll_spelling_add_ignore_file(lang, spl, NULL, 0);
        if (global) ll_spelling_add_ignore_file(lang, global, NULL, 0);
        if (pro) ll_spelling_add_prohibit_file(lang, pro, NULL, 0);
        if (prc) ll_spelling_add_prohibit_file(lang, prc, NULL, 0);
        free(aff); free(dic); free(ign); free(spl); free(global); free(pro); free(prc);
    }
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
    return rc;
}
