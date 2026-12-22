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

/* French.getPriorityForId (LanguageTool 6.8). */
static const struct {
    const char *id;
    int prio;
} french_prio_map[] = {
    {"AGREEMENT_EXCEPTIONS", 100},
    {"EXPRESSIONS_VU", 100},
    {"SA_CA_SE", 100},
    {"SIL_VOUS_PLAIT", 100},
    {"QUASI_NOM", 100},
    {"MA", 100},
    {"SON_SONT", 100},
    {"JE_TES", 100},
    {"A_INFINITIF", 100},
    {"ON_ONT", 100},
    {"LEURS_LEUR", 100},
    {"DU_DU", 100},
    {"ACCORD_CHAQUE", 100},
    {"J_N2", 100},
    {"CEST_A_DIRE", 100},
    {"FAIRE_VPPA", 100},
    {"D_N_E_OU_E", 100},
    {"GENS_ACCORD", 100},
    {"VIRGULE_EXPRESSIONS_FIGEES", 100},
    {"TRAIT_UNION", 100},
    {"PLURIEL_AL2", 100},
    {"FR_SPLIT_WORDS_HYPHEN", 100},
    {"PAS_DE_TRAIT_UNION", 50},
    {"SOCIOCULTUREL", 40},
    {"A_VERBE_INFINITIF", 20},
    {"DE_OU_DES", 20},
    {"EMPLOI_EMPLOIE", 20},
    {"VOIR_VOIRE", 20},
    {"D_VPPA", 20},
    {"EST_CE_QUE", 20},
    {"CONFUSION_PARLEZ_PARLER", 10},
    {"AGREEMENT_TOUT_LE", 10},
    {"ESPACE_UNITES", 10},
    {"BYTES", 10},
    {"Y_A", 10},
    {"COTE", 10},
    {"PEUTETRE", 10},
    {"A_A_ACCENT", 10},
    {"A_ACCENT_A", 10},
    {"A_A_ACCENT2", 10},
    {"A_ACCENT", 10},
    {"JE_M_APPEL", 10},
    {"ACCORD_R_PERS_VERBE", 10},
    {"JE_SUI", 10},
    {"R_VAVOIR_VINF", 10},
    {"AN_EN", 10},
    {"APOS_M", 10},
    {"ACCORD_PLURIEL_ORDINAUX", 10},
    {"SUJET_AUXILIAIRE", 10},
    {"ADJ_ADJ_SENT_END", 10},
    {"OU_PAS", 10},
    {"PLACE_DE_LA_VIRGULE", 10},
    {"SE_CE", -10},
    {"PAS_DE_SOUCIS", 10},
    {"J_N", -10},
    {"TE_NV", -20},
    {"TE_NV2", -10},
    {"INTERROGATIVE_DIRECTE", -10},
    {"V_J_A_R", -10},
    {"TRES_TRES_ADJ", -10},
    {"IMP_PRON", -10},
    {"TOO_LONG_PARAGRAPH", -15},
    {"PREP_VERBECONJUGUE", -20},
    {"LA_LA2", -20},
    {"FRENCH_WORD_REPEAT_RULE", -20},
    {"PAS_DE_VERBE_APRES_POSSESSIF_DEMONSTRATIF", -20},
    {"VIRGULE_VERBE", -20},
    {"VERBES_FAMILIERS", -25},
    {"VERB_PRONOUN", -50},
    {"IL_VERBE", -50},
    {"A_LE", -50},
    {"ILS_VERBE", -50},
    {"AGREEMENT_POSTPONED_ADJ", -50},
    {"MULTI_ADJ", -50},
    {"PARENTHESES", -50},
    {"REP_ESSENTIEL", -50},
    {"CONFUSION_AL_LA", -50},
    {"LE_COVID", -60},
    {"FR_SPELLING_RULE", -100},
    {"VIRG_INF", -100},
    {"ET_SENT_START", -151},
    {"MAIS_SENT_START", -151},
    {"EN_CE_QUI_CONCERNE", -152},
    {"EN_MEME_TEMPS", -152},
    {"ET_AUSSI", -152},
    {"MAIS_AUSSI", -152},
    {"ELISION", -200},
    {"POINT", -200},
    {"REPETITIONS_STYLE", -250},
    {"POINTS_SUSPENSIONS_SPACE", -250},
    {"UPPERCASE_SENTENCE_START", -300},
    {"FRENCH_WHITESPACE_STRICT", -350},
    {"TOUT_MAJUSCULES", -400},
    {"VIRG_NON_TROUVEE", -400},
    {"POINTS_2", -400},
    {"MOTS_INCOMP", -400},
    {"FRENCH_WHITESPACE", -400},
    {"MOT_TRAIT_MOT", -400},
    {"FRENCH_WORD_REPEAT_BEGINNING_RULE", -350},
};

int ll_french_priority_for_id(ll_language *lang, const char *id) {
    (void)lang;
    if (!id) return 0;
    for (size_t i = 0; i < sizeof(french_prio_map) / sizeof(french_prio_map[0]); i++)
        if (strcmp(id, french_prio_map[i].id) == 0) return french_prio_map[i].prio;
    if (strncmp(id, "FR_COMPOUNDS", 12) == 0) return 500;
    if (strcmp(id, "CAT_TYPOGRAPHIE") == 0) return 20;
    if (strcmp(id, "CAT_TOURS_CRITIQUES") == 0) return 20;
    if (strcmp(id, "CAT_HOMONYMES_PARONYMES") == 0) return 20;
    if (strcmp(id, "SON") == 0) return -5;
    if (strncmp(id, "CAR", 3) == 0) return -50;
    if (strcmp(id, "CONFUSION_RULE_PREMIUM") == 0) return -50;
    if (strncmp(id, "FR_MULTITOKEN_SPELLING_", 23) == 0) return -90;
    if (strncmp(id, "FR_SIMPLE_REPLACE", 17) == 0) return 150;
    if (strncmp(id, "grammalecte_", 12) == 0) return -150;
    if (strncmp(id, "AI_FR_HYDRA_LEO", 15) == 0) return -101;
    if (strncmp(id, "AI_FR_GGEC_REPLACEMENT_ORTHOGRAPHY", 34) == 0) return -101;
    return ll_base_priority_for_id(id);
}

static int french_load_style_rules(ll_language *lang, ll_parse_ctx *ctx, const char *data_dir,
                                   char *err, size_t errsz) {
    char *pack_path = path_join(data_dir, "style.pack");
    if (pack_path && ll_pack_exists(pack_path)) {
        int rc = ll_grammar_load_extra_pack(&lang->grammar, ctx, pack_path);
        free(pack_path);
        if (rc != 0 && err && errsz && !err[0])
            ll_set_error(err, errsz, "failed to load style rules");
        return rc;
    }
    free(pack_path);
#ifdef LL_USE_XML
    char *xml_path = path_join(data_dir, "style.xml");
    if (!xml_path) return -1;
    char *probe = NULL;
    char dummy[64];
    if (ll_read_file(xml_path, &probe, NULL, dummy, sizeof(dummy)) != 0) {
        free(xml_path);
        return 0;
    }
    free(probe);
    int rc = ll_grammar_load_extra(&lang->grammar, ctx, xml_path, NULL);
    free(xml_path);
    if (rc != 0 && err && errsz && !err[0])
        ll_set_error(err, errsz, "failed to load style rules");
    return rc;
#else
    (void)err;
    (void)errsz;
    return 0;
#endif
}

static const ll_language_ops french_ops = {
    .tokenize = ll_french_tokenize,
    .prepare_token = ll_french_prepare_token,
    .normalize_token_to_lookup = 1,
    .mark_apostrophes = LL_MARK_TYPEWRITER_APOSTROPHE | LL_MARK_TYPOGRAPHIC_APOSTROPHE,
    .tag_word = ll_french_tag_word,
    .prepare_multitoken_line = ll_french_prepare_line,
    .prepare_spelling_line = ll_french_prepare_line,
    .filter_is_supported = ll_french_filter_is_supported,
    .apply_filter = ll_french_rule_apply_filter,
    .load_filters = ll_french_filters_load_language,
    .free_filters = ll_french_filters_free_language,
    .rule_priority_for_id = ll_french_priority_for_id,
};

int ll_french_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    memset(lang, 0, sizeof(*lang));
    ll_arena_init(&lang->arena);
    lang->ops = &french_ops;
    if (!data_dir || !*data_dir) data_dir = LL_DEFAULT_DATA_ROOT "/fr";
    lang->data_dir = strdup(data_dir);
    lang->code = strdup("fr");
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

    char *p_dict = path_join(data_dir, "french.dict");
    char *p_info = path_join(data_dir, "french.info");
    char *p_added = path_join(data_dir, "added.txt");
    char *p_added_c = path_join(data_dir, "added_custom.txt");
    char *p_removed = path_join(data_dir, "removed.txt");
    char *p_removed_c = path_join(data_dir, "removed_custom.txt");
    char *p_synth = path_join(data_dir, "french_synth.dict");
    char *p_synth_info = path_join(data_dir, "french_synth.info");
    char *p_tags = path_join(data_dir, "french_tags.txt");
    char *p_grammar = path_join(data_dir, "grammar.xml");
    char *p_grammar_pack = path_join(data_dir, "grammar.pack");
    char *p_disambig = path_join(data_dir, "disambiguation.xml");
    char *p_disambig_pack = path_join(data_dir, "disambiguation.pack");
    char *p_global_disambig = path_join(data_dir, "disambiguation-global.xml");
    char *p_multi = path_join(data_dir, "multiwords.txt");
    char *p_spell_global = path_join(data_dir, "spelling_global.txt");
    char *p_hyphenated = path_join(data_dir, "hyphenated_words.txt");
    char *p_segment = path_join(data_dir, "segment.srx");
    char *p_en_dict = path_join(data_dir, "english.dict");
    char *p_en_info = path_join(data_dir, "english.info");
    char *p_en_added = path_join(data_dir, "english_added.txt");
    char *p_en_added_c = path_join(data_dir, "english_added_custom.txt");
    char *p_en_removed = path_join(data_dir, "english_removed.txt");
    char *p_en_removed_c = path_join(data_dir, "english_removed_custom.txt");
    int rc = -1;
    if (ll_tagger_init(&lang->tagger, p_dict, p_info, p_added, p_added_c, p_removed, p_removed_c,
                       err, errsz) != 0)
        goto cleanup;
    lang->tagger.additional_tags = ll_french_additional_tags;
    if (ll_synth_dict_load(p_synth, p_synth_info, p_tags, &lang->synth, err, errsz) != 0) goto cleanup;
    ll_french_synth_init(&lang->synth);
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
    if (french_load_style_rules(lang, &ctx, data_dir, err, errsz) != 0) goto cleanup;
    ll_grammar_set_repetition_short(&lang->grammar, &lang->arena,
                                    "Répétition d’un mot");
    if (ll_pack_exists(p_disambig_pack)) {
        if (ll_disambiguator_load_pack(&lang->disambig, &ctx, p_disambig_pack, p_multi,
                                       p_spell_global, 1, 1) != 0)
            goto cleanup;
    } else if (ll_disambiguator_load(&lang->disambig, &ctx, p_disambig, NULL, p_global_disambig,
                                     p_multi, p_spell_global, 1, 1) != 0) {
        goto cleanup;
    }
    lang->disambig.global_ignore_spelling_only = 1;
    if (ll_tagger_init(&lang->disambig.english_tagger, p_en_dict, p_en_info, p_en_added,
                       p_en_added_c, p_en_removed, p_en_removed_c, err, errsz) != 0)
        goto cleanup;
    lang->disambig.has_english = 1;
    if (ll_filters_load_language(lang, data_dir, err, errsz) != 0) goto cleanup;
    lang->speller = ll_speller_new(p_dict, p_info, err, errsz);
    if (!lang->speller) goto cleanup;
    if (ll_french_spelling_init(lang, data_dir, err, errsz) != 0) goto cleanup;
    {
        const char *mt_paths[3] = {p_multi, p_spell_global, p_hyphenated};
        lang->multitoken = ll_multitoken_new(mt_paths, 3, lang, err, errsz);
        if (!lang->multitoken) goto cleanup;
    }
    lang->srx = ll_srx_load(p_segment, "fr_two", err, errsz);
    if (!lang->srx) goto cleanup;
    if (ll_french_native_rules_init(lang, data_dir, err, errsz) != 0) goto cleanup;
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
    free(p_global_disambig);
    free(p_multi);
    free(p_spell_global);
    free(p_hyphenated);
    free(p_segment);
    free(p_en_dict);
    free(p_en_info);
    free(p_en_added);
    free(p_en_added_c);
    free(p_en_removed);
    free(p_en_removed_c);
    return rc;
}
