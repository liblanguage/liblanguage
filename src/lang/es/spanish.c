#include "core/internal.h"

#include <ctype.h>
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

/* Spanish.prepareLineForSpeller */
static char *spanish_prepare_multitoken_line(ll_language *lang, const char *line) {
    (void)lang;
    const char *tab = strpbrk(line, "\t;");
    if (!tab) return strdup(line);
    size_t form_len = (size_t)(tab - line);
    const char *tagp = tab + 1;
    while (*tagp && isspace((unsigned char)*tagp)) tagp++;
    const char *tage = tagp;
    while (*tage && !isspace((unsigned char)*tage)) tage++;
    size_t tag_len = (size_t)(tage - tagp);
    int keep = 0;
    if (tag_len > 0 && tagp[0] == 'N') keep = 1;
    if (tag_len == 7 && strncmp(tagp, "_Latin_", 7) == 0) keep = 1;
    if (tag_len == 7 && strncmp(tagp, "LOC_ADV", 7) == 0) keep = 1;
    if (!keep) return strdup("");
    while (form_len > 0 && isspace((unsigned char)line[form_len - 1])) form_len--;
    return strndup(line, form_len);
}


static const struct { const char *id; int priority; } spanish_prio_map[] = {
    {"AGREEMENT_ADJ_NOUN", -30},
    {"AGREEMENT_ADJ_NOUN_AREA", 30},
    {"AGREEMENT_DET_ABREV", 25},
    {"AGREEMENT_DET_ADJ", 10},
    {"AGREEMENT_DET_NOUN", 15},
    {"AGREEMENT_DET_NOUN_EXCEPTIONS", 25},
    {"AGREEMENT_PARTICIPLE_NOUN", -30},
    {"AGREEMENT_POSTPONED_ADJ", -30},
    {"COMMA_SINO", -40},
    {"COMMA_SINO2", -40},
    {"CONFUSION_ES_SE", 20},
    {"DEGREE_CHAR", 30},
    {"DE_TILDE", 50},
    {"EL_NO_TILDE", 40},
    {"EL_TILDE", -10},
    {"ES_QUESTION_MARK", -250},
    {"ES_SIMPLE_REPLACE_MULTIWORDS", 50},
    {"ES_SPLIT_WORDS", -10},
    {"ETCETERA", 30},
    {"HALLA_HAYA", 10},
    {"LOS_MAPUCHE", 50},
    {"LO_LOS", 30},
    {"MORFOLOGIK_RULE_ES", -100},
    {"MUCHO_NF", 25},
    {"MULTI_ADJ", -30},
    {"NO_SEPARADO", 40},
    {"PARTICIPIO_MS", 40},
    {"PERSONAJES_FAMOSOS", 50},
    {"PHRASE_REPETITION", -150},
    {"PLURAL_SEPARADO", 50},
    {"POR_CIERTO", 30},
    {"PREP_VERB", -20},
    {"PRIMER_PRIMERA", 20},
    {"PRONOMBRE_SIN_VERBO", 25},
    {"P_EJ", 30},
    {"REPETITIONS_STYLE", -50},
    {"SEPARADO", 1},
    {"SE_CREO", 35},
    {"SE_CREO2", 25},
    {"SINGLE_CHARACTER", -15},
    {"SI_AFIRMACION", 10},
    {"SPANISH_WORD_REPEAT_RULE", -150},
    {"SUBJUNTIVO_FUTURO", -30},
    {"SUBJUNTIVO_INCORRECTO", -40},
    {"SUBJUNTIVO_PASADO", -30},
    {"SUBJUNTIVO_PASADO2", -30},
    {"SUJETO_VERBO_CONCORDANCIA", 5},
    {"TE_TILDE", 50},
    {"TE_TILDE2", 10},
    {"TOO_LONG_PARAGRAPH", -15},
    {"TYPOGRAPHY", 20},
    {"UPPERCASE_SENTENCE_START", -200},
    {"U_NO", -10},
    {"VALLA_VAYA", 10},
    {"VERBO_MODAL_INFINITIVO", 40},
    {"VOSEO", -40},
};

int ll_spanish_priority_for_id(ll_language *lang, const char *id) {
    (void)lang;
    if (!id) return 0;
    if (strcmp(id, "CONFUSIONS2") == 0) return 50;
    if (strcmp(id, "RARE_WORDS") == 0) return 50;
    if (strcmp(id, "MISSPELLING") == 0) return 40;
    if (strcmp(id, "CONFUSIONS") == 0) return 40;
    if (strcmp(id, "INCORRECT_EXPRESSIONS") == 0) return 40;
    if (strcmp(id, "DIACRITICS") == 0) return 30;
    if (strncmp(id, "ES_SIMPLE_REPLACE_SIMPLE", 24) == 0) return 30;
    if (strncmp(id, "ES_COMPOUNDS", 12) == 0) return 50;
    for (size_t i = 0; i < sizeof(spanish_prio_map) / sizeof(spanish_prio_map[0]); i++) {
        if (strcmp(id, spanish_prio_map[i].id) == 0) return spanish_prio_map[i].priority;
    }
    if (strncmp(id, "AI_ES_HYDRA_LEO", 15) == 0) return -101;
    if (strncmp(id, "AI_ES_GGEC", 10) == 0) {
        if (strcmp(id, "AI_ES_GGEC_REPLACEMENT_OTHER") == 0) return -300;
        return 0;
    }
    if (strncmp(id, "ES_MULTITOKEN_SPELLING", 22) == 0) return -95;
    return ll_base_priority_for_id(id);
}

static int spanish_load_style_rules(ll_language *lang, ll_parse_ctx *ctx, const char *data_dir,
                                    const char *entities_path, char *err, size_t errsz) {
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
    int rc = ll_grammar_load_extra(&lang->grammar, ctx, xml_path, entities_path);
    free(xml_path);
    if (rc != 0 && err && errsz && !err[0])
        ll_set_error(err, errsz, "failed to load style rules");
    return rc;
#else
    (void)entities_path;
    (void)err;
    (void)errsz;
    return 0;
#endif
}

static const char *const see_through_rules[] = {
    "SUJETO_VERBO_NUMERO", "SUJETO_VERBO_CONCORDANCIA", "CONCORDANCIAS_ATRIBUTO", "AGREEMENT_SUBJECT_VERB_SG_PL",
    "AGREEMENT_SUBJECT_VERB_PL_SG", "AGREEMENT_SER_ADJ_SG", "AGREEMENT_SER_ADJ_PL",
    "AGREEMENT_VERB_PARTICIPLE", NULL};
/* Not the agreement of nouns and adjectives: "al menos ￼ términos" */
static const ll_see_through see_through = {
    .noun = "N", .postponed_adj = "A", .rules = see_through_rules};

static const ll_language_ops spanish_ops = {
    .tokenize = ll_spanish_tokenize,
    .prepare_token = ll_spanish_prepare_token,
    .normalize_token_to_lookup = 1,
    .is_abbreviation = ll_spanish_is_abbreviation,
    .prepare_multitoken_line = spanish_prepare_multitoken_line,
    .prepare_spelling_line = ll_spanish_prepare_spelling_line,
    .filter_is_supported = ll_spanish_filter_is_supported,
    .apply_filter = ll_spanish_rule_apply_filter,
    .load_filters = ll_spanish_filters_load_language,
    .free_filters = ll_spanish_filters_free_language,
    .rule_priority_for_id = ll_spanish_priority_for_id,
    .see_through = &see_through,
};

int ll_spanish_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    memset(lang, 0, sizeof(*lang));
    lang->ops = &spanish_ops;
    ll_arena_init(&lang->arena);
    if (!data_dir || !*data_dir) data_dir = LL_DEFAULT_DATA_DIR;
    lang->data_dir = strdup(data_dir);
    lang->code = strdup("es");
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

    char *p_dict = path_join(data_dir, "es-ES.dict");
    char *p_info = path_join(data_dir, "es-ES.info");
    char *p_added = path_join(data_dir, "added.txt");
    char *p_added_c = path_join(data_dir, "added_custom.txt");
    char *p_removed = path_join(data_dir, "removed.txt");
    char *p_removed_c = path_join(data_dir, "removed_custom.txt");
    char *p_synth = path_join(data_dir, "es-ES_synth.dict");
    char *p_synth_info = path_join(data_dir, "es-ES_synth.info");
    char *p_tags = path_join(data_dir, "es-ES_tags.txt");
    char *p_grammar = path_join(data_dir, "grammar.xml");
    char *p_grammar_pack = path_join(data_dir, "grammar.pack");
    char *p_entities = path_join(data_dir, "entities.ent");
    char *p_disambig = path_join(data_dir, "disambiguation.xml");
    char *p_disambig_pack = path_join(data_dir, "disambiguation.pack");
    char *p_multi = path_join(data_dir, "multiwords.txt");
    char *p_global = path_join(data_dir, "disambiguation-global.xml");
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
    lang->tagger.additional_tags = ll_spanish_additional_tags;
    lang->tagger.tag_all_upper_with_upper_first = 1;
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
    } else if (ll_grammar_load(&lang->grammar, &ctx, p_grammar, p_entities) != 0) {
        goto cleanup;
    }
    if (spanish_load_style_rules(lang, &ctx, data_dir, p_entities, err, errsz) != 0) goto cleanup;
    ll_grammar_set_repetition_short(&lang->grammar, &lang->arena, "Repetición de una palabra");
    if (ll_pack_exists(p_disambig_pack)) {
        if (ll_disambiguator_load_pack(&lang->disambig, &ctx, p_disambig_pack, p_multi,
                                       p_spell_global, 1, 1) != 0)
            goto cleanup;
    } else if (ll_disambiguator_load(&lang->disambig, &ctx, p_disambig, p_entities, p_global, p_multi,
                                     p_spell_global, 1, 1) != 0) {
        goto cleanup;
    }
    if (ll_tagger_init(&lang->disambig.english_tagger, p_en_dict, p_en_info, p_en_added, p_en_added_c,
                       p_en_removed, p_en_removed_c, err, errsz) != 0)
        goto cleanup;
    lang->disambig.has_english = 1;
    if (ll_filters_load_language(lang, data_dir, err, errsz) != 0) goto cleanup;
    lang->speller = ll_speller_new(p_dict, p_info, err, errsz);
    if (!lang->speller) goto cleanup;
    if (ll_spanish_spelling_init(lang, data_dir, err, errsz) != 0) goto cleanup;
    {
        const char *mt_paths[3] = { p_multi, p_spell_global, p_hyphenated };
        lang->multitoken = ll_multitoken_new(mt_paths, 3, lang, err, errsz);
        if (!lang->multitoken) goto cleanup;
    }
    lang->srx = ll_srx_load(p_segment, "es_two", err, errsz);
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
    free(p_entities);
    free(p_disambig);
    free(p_disambig_pack);
    free(p_multi);
    free(p_global);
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
