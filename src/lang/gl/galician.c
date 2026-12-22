#include "core/internal.h"

#include <stdio.h>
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

static int gl_filter_is_supported(const char *cls) {
    return cls && strcmp(cls, "org.languagetool.rules.gl.AdvancedSynthesizerFilter") == 0;
}

static int gl_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                                const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    (void)text;
    if (!rule || !rule->filter_class) return 1;
    if (gl_filter_is_supported(rule->filter_class))
        return ll_shared_advanced_synthesizer_filter(rule, tokens, n_tokens, m, rm, lang);
    return 1;
}

static int gl_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    (void)lang;
    (void)data_dir;
    (void)err;
    (void)errsz;
    return 0;
}

static void gl_filters_free_language(ll_language *lang) { (void)lang; }


int ll_galician_priority_for_id(ll_language *lang, const char *id) {
    (void)lang;
    if (!id) return 0;
    if (strcmp(id, "DEGREE_MINUTES_SECONDS") == 0) return 30;
    if (strcmp(id, "UNPAIRED_BRACKETS") == 0) return -5;
    if (strcmp(id, "GL_BARBARISM_REPLACE") == 0) return -10;
    if (strcmp(id, "GL_SIMPLE_REPLACE") == 0) return -11;
    if (strcmp(id, "GL_REDUNDANCY_REPLACE") == 0) return -12;
    if (strcmp(id, "GL_WORDINESS_REPLACE") == 0) return -13;
    if (strcmp(id, "TOO_LONG_PARAGRAPH") == 0) return -15;
    if (strcmp(id, "GL_WIKIPEDIA_COMMON_ERRORS") == 0) return -45;
    if (strcmp(id, "HUNSPELL_RULE") == 0) return -50;
    if (strcmp(id, "REPEATED_WORDS") == 0) return -210;
    if (strcmp(id, "REPEATED_WORDS_3X") == 0) return -211;
    if (strcmp(id, "TOO_LONG_SENTENCE_20") == 0) return -997;
    if (strcmp(id, "TOO_LONG_SENTENCE_25") == 0) return -998;
    if (strcmp(id, "TOO_LONG_SENTENCE_30") == 0) return -999;
    if (strcmp(id, "TOO_LONG_SENTENCE_35") == 0) return -1000;
    if (strcmp(id, "TOO_LONG_SENTENCE_40") == 0) return -1001;
    if (strcmp(id, "TOO_LONG_SENTENCE_45") == 0) return -1002;
    if (strcmp(id, "TOO_LONG_SENTENCE_50") == 0) return -1003;
    if (strcmp(id, "TOO_LONG_SENTENCE_60") == 0) return -1004;
    return ll_base_priority_for_id(id);
}

static const ll_language_ops galician_ops = {
    .tokenize = ll_galician_tokenize,
    .prepare_token = ll_galician_prepare_token,
    .filter_is_supported = gl_filter_is_supported,
    .apply_filter = gl_rule_apply_filter,
    .load_filters = gl_filters_load_language,
    .free_filters = gl_filters_free_language,
    .rule_priority_for_id = ll_galician_priority_for_id,
};

int ll_galician_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    memset(lang, 0, sizeof(*lang));
    ll_arena_init(&lang->arena);
    lang->ops = &galician_ops;
    if (!data_dir || !*data_dir) data_dir = LL_DEFAULT_DATA_ROOT "/gl";
    lang->data_dir = strdup(data_dir);
    lang->code = strdup("gl");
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

    char *p_dict = path_join(data_dir, "galician.dict");
    char *p_info = path_join(data_dir, "galician.info");
    char *p_added = path_join(data_dir, "added.txt");
    char *p_added_c = path_join(data_dir, "added_custom.txt");
    char *p_removed = path_join(data_dir, "removed.txt");
    char *p_removed_c = path_join(data_dir, "removed_custom.txt");
    char *p_synth = path_join(data_dir, "galician_synth.dict");
    char *p_synth_info = path_join(data_dir, "galician_synth.info");
    char *p_tags = path_join(data_dir, "galician_tags.txt");
    char *p_grammar = path_join(data_dir, "grammar.xml");
    char *p_grammar_pack = path_join(data_dir, "grammar.pack");
    char *p_disambig = path_join(data_dir, "disambiguation.xml");
    char *p_disambig_pack = path_join(data_dir, "disambiguation.pack");
    char *p_multi = path_join(data_dir, "multiwords.txt");
    char *p_segment = path_join(data_dir, "segment.srx");
    int rc = -1;
    if (ll_tagger_init(&lang->tagger, p_dict, p_info, p_added, p_added_c, p_removed, p_removed_c,
                       err, errsz) != 0)
        goto cleanup;
    lang->tagger.additional_tags = ll_galician_additional_tags;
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
        if (ll_disambiguator_load_pack(&lang->disambig, &ctx, p_disambig_pack, p_multi,
                                       NULL, 0, 0) != 0)
            goto cleanup;
    } else if (ll_disambiguator_load(&lang->disambig, &ctx, p_disambig, NULL, NULL, p_multi,
                                     NULL, 0, 0) != 0) {
        goto cleanup;
    }
    lang->srx = ll_srx_load(p_segment, "gl_two", err, errsz);
    if (!lang->srx) goto cleanup;
    {
        char *aff = path_join(data_dir, "hunspell/gl_ES.aff");
        char *dic = path_join(data_dir, "hunspell/gl_ES.dic");
        char *ign = path_join(data_dir, "hunspell/ignore.txt");
        char *spl = path_join(data_dir, "hunspell/spelling.txt");
        char *global = path_join(data_dir, "spelling_global.txt");
        char *pro = path_join(data_dir, "hunspell/prohibit.txt");
        char *prc = path_join(data_dir, "hunspell/prohibit_custom.txt");
        if (aff && dic) lang->hunspell = ll_hunspell_open(aff, dic, NULL, 0);
        if (ll_spelling_init(lang, &ll_hunspell_spelling_hooks, "HUNSPELL_RULE",
                             "Posíbel erro ortográfico", "Atopouse un posíbel erro ortográfico",
                             "Erro ortográfico", err, errsz) != 0) {
            free(aff); free(dic); free(ign); free(spl); free(global); free(pro); free(prc);
            goto cleanup;
        }
        lang->spelling->rule.category_name =
            ll_arena_strdup(&lang->arena, "Posíbeis erros tipográficos");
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
    free(p_synth);
    free(p_synth_info);
    free(p_tags);
    free(p_grammar);
    free(p_grammar_pack);
    free(p_disambig);
    free(p_disambig_pack);
    free(p_multi);
    free(p_segment);
    return rc;
}
