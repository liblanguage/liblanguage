#include "lang/ca/catalan.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const no_rules[] = {NULL};
static const char *const valencian_enabled[] = {
    "EXIGEIX_VERBS_VALENCIANS", "EXIGEIX_ACCENTUACIO_VALENCIANA", "EXIGEIX_POSSESSIUS_U", "EXIGEIX_VERBS_EIX",
    "EXIGEIX_VERBS_ISC", "PER_PER_A_INFINITIU", "FINS_EL_AVL", "LES_HA_FETES", NULL};
static const char *const valencian_disabled[] = {
    "EXIGEIX_VERBS_CENTRAL", "EXIGEIX_ACCENTUACIO_GENERAL", "EXIGEIX_POSSESSIUS_V", "EVITA_PRONOMS_VALENCIANS",
    "EVITA_DEMOSTRATIUS_EIXE", "VOCABULARI_VALENCIA", "EXIGEIX_US", "FINS_EL_GENERAL", "EVITA_INFINITIUS_INDRE",
    "EVITA_DEMOSTRATIUS_ESTE", "CASTIC_CASTIG", NULL};
static const char *const balearic_enabled[] = {"EXIGEIX_VERBS_BALEARS", NULL};
static const char *const balearic_disabled[] = {"EXIGEIX_VERBS_CENTRAL", "CA_SIMPLE_REPLACE_BALEARIC", NULL};

static const ll_ca_variant variants[] = {
    {"ca", NULL, "[0CXY12]", 0, no_rules, no_rules},
    {"ca-ES-valencia", "ca-ES-valencia", "[0VXZ13567]", 1, valencian_enabled, valencian_disabled},
    {"ca-ES-balear", NULL, "[0BYZ1247]", 0, balearic_enabled, balearic_disabled},
};

const ll_ca_variant *ll_catalan_variant(const ll_language *lang) {
    for (size_t i = 0; lang && i < sizeof(variants) / sizeof(variants[0]); i++)
        if (strcmp(variants[i].code, ll_language_variant(lang)) == 0) return &variants[i];
    return &variants[0];
}

/* Catalan.getPriorityForId() */
static const struct {
    const char *id;
    int priority;
} priorities[] = {
    {"CONFUSIONS2", 80},
    {"DEU_NI_DO", 80},
    {"FER_LOGIN", 70},
    {"L_OK", 70},
    {"INCORRECT_EXPRESSIONS", 50},
    {"PERSONATGES_FAMOSOS", 50},
    {"CONEIXO_CONEC", 50},
    {"COMETES_INCORRECTES", 50},
    {"OFERTAR_OFERIR", 50},
    {"PREGUEM_DISCULPIN", 45},
    {"DESDE_UN", 40},
    {"CONEIXET", 40},
    {"CONEIXENTS", 40},
    {"MOTS_NO_SEPARATS", 40},
    {"REPETEAD_ELEMENTS", 40},
    {"ESPERANT_US_AGRADI", 40},
    {"LO_NEUTRE", 40},
    {"ESPAIS_SOBRANTS", 40},
    {"PER_A_QUE_PERQUE", 40},
    {"PRONOMS_FEBLES_COMBINACIONS_SE", 40},
    {"ELA_GEMINADA", 35},
    {"TENIR_QUE", 35},
    {"CONFUSIONS_PRONOMS_FEBLES", 35},
    {"COMMA_PERO1", 35},
    {"PASSAR_SE", 35},
    {"OBLIDARSE", 30},
    {"CA_SPLIT_WORDS", 30},
    {"PRONOMS_FEBLES_TEMPS_VERBAL", 35},
    {"ET_AL", 30},
    {"PRONOMS_FEBLES_COLLOQUIALS", 30},
    {"CONCORDANCES_CASOS_PARTICULARS", 30},
    {"GERUNDI_PERD_T", 30},
    {"CONFUSIONS", 30},
    {"PRONOMS_FEBLES_DARRERE_VERB", 30},
    {"VERBS_NO_INCOATIUS", 30},
    {"ARRIBAN_ARRIBANT", 30},
    {"PERO_PERO", 30},
    {"PUNT_LLETRA", 30},
    {"REEMPRENDRE", 28},
    {"INCORRECT_WORDS_IN_CONTEXT", 28},
    {"PRONOMS_FEBLES_SOLTS2", 26},
    {"ES_UNKNOWN", 25},
    {"HAVER_SENSE_HAC", 25},
    {"HA_A", 25},
    {"PASSAT_PERIFRASTIC", 25},
    {"PREPOSITIONS", 25},
    {"CONFUSIONS_ACCENT", 20},
    {"CONFUSIO_PASSAT_INFINITIU", 20},
    {"DIACRITICS", 20},
    {"COMMA_ENTRE_DALTRES", 20},
    {"CAP_GENS", 20},
    {"MOTS_SENSE_GUIONETS", 20},
    {"ORDINALS", 20},
    {"SUPER", 20},
    {"PRONOM_FEBLE_HI", 20},
    {"HAVER_PARTICIPI_HAVER_IMPERSONAL", 15},
    {"SE_LI_VA_FER_CALLAR", 15},
    {"CA_REMOTE_RULE", 15},
    {"CONCORDANCES_NUMERALS_DUES", 10},
    {"POSTULARSE", 10},
    {"FALTA_CONDICIONAL", 10},
    {"ACCENTUATION_CHECK", 10},
    {"CONCORDANCA_GRIS", 10},
    {"SELS_EN_VA_DE_LES_MANS", 10},
    {"A_PER", 10},
    {"CONCORDANCES_NUMERALS", 10},
    {"COMMA_IJ", 10},
    {"AVIS", 10},
    {"CAP_ELS_CAP_ALS", 10},
    {"CASING", 10},
    {"DOS_ARTICLES", 10},
    {"MOTS_GUIONET", 10},
    {"SELS_EN_VA", 10},
    {"RECENT", 10},
    {"CONCORDANCES_NOUNS_PRIORITY", 10},
    {"PREFIXOS_SENSE_GUIONET_EN_DICCIONARI", 10},
    {"ZERO_O", 10},
    {"URL", 10},
    {"EL_FAN_AGENOLLAR", 10},
    {"CONCORDANCES_DET_NOM", 5},
    {"CONCORDANCES_DET_ADJ", 5},
    {"CONCORDANCES_DET_POSSESSIU", 5},
    {"DET_GN", 5},
    {"SPELLING", 5},
    {"APOSTROF_ANYS", 5},
    {"VENIR_NO_REFLEXIU", 5},
    {"DEUS_SEUS", 5},
    {"SON_BONIC", 5},
    {"ACCENTUACIO", 5},
    {"FIDEUA", 5},
    {"L_NO_APOSTROFA", 5},
    {"L_D_N_NO_S_APOSTROFEN", 5},
    {"AMB_EM", 5},
    {"CONTRACCIONS", 0},
    {"CASING_START", -5},
    {"CA_WORD_COHERENCY", -10},
    {"CA_WORD_COHERENCY_VALENCIA", -10},
    {"QUAN_PREPOSICIO", -10},
    {"ARTICLE_TOPONIM_MIN", -10},
    {"PEL_QUE", -10},
    {"COMMA_LOCUTION", -10},
    {"REGIONAL_VERBS", -10},
    {"UN_ALTRE_DISTRIBUTIVES", -10},
    {"PRONOMS_FEBLES_SOLTS", -10},
    {"CONCORDANCA_PRONOMS_CATCHALL", -10},
    {"AGREEMENT_POSTPONED_ADJ", -15},
    {"FALTA_COMA_FRASE_CONDICIONAL", -20},
    {"ESPAIS_QUE_FALTEN_PUNTUACIO", -20},
    {"VERBS_NOMSPROPIS", -20},
    {"VERBS_PRONOMINALS", -25},
    {"PORTO_LLEGINT", -30},
    {"PORTA_UNA_HORA", -40},
    {"MAJOR_MES_GRAN0", -40},
    {"REPETITIONS_STYLE", -50},
    {"MUNDAR", -50},
    {"NOMBRES_ROMANS", -90},
    {"TASCAS_TASQUES", -97},
    {"PREPOSICIONS_MINUSCULA", -97},
    {"SUGGERIMENTS_LE", -97},
    {"MORFOLOGIK_RULE_CA_ES", -100},
    {"EXIGEIX_ACCENTUACIO_VALENCIANA", -120},
    {"PHRASE_REPETITION", -150},
    {"SUBSTANTIUS_JUNTS", -150},
    {"REPETITION_ADJ_N_ADJ", -155},
    {"FALTA_ELEMENT_ENTRE_VERBS", -200},
    {"PUNT_FINAL", -200},
    {"PUNCTUATION_PARAGRAPH_END", -200},
    {"CA_END_PARAGRAPH_PUNCTUATION", -250},
    {"DICENDI_QUE", -250},
    {"UPPERCASE_SENTENCE_START", -300},
    {"MAJUSCULA_IMPROBABLE", -300},
    {"ELA_GEMINADA_WIKI", -300},
    {"CA_SPLIT_LONG_SENTENCE", -90},
};

static const struct {
    const char *prefix;
    int priority;
} prefix_priorities[] = {
    {"CA_MULTITOKEN_SPELLING", -95},
    {"CA_SIMPLE_REPLACE_MULTIWORDS", 70},
    {"CA_SIMPLE_REPLACE_ANGLICISM", 65},
    {"CA_SIMPLE_REPLACE_BALEARIC", 60},
    {"CA_SIMPLE_REPLACE_VERBS", 28},
    {"CA_COMPOUNDS", 50},
    {"CA_SIMPLE_REPLACE_DIACRITICS_IEC", 0},
    {"CA_SIMPLE_REPLACE", 30},
};

int ll_catalan_priority_for_id(ll_language *lang, const char *id) {
    (void)lang;
    if (!id) return 0;
    for (size_t i = 0; i < sizeof(priorities) / sizeof(priorities[0]); i++)
        if (strcmp(priorities[i].id, id) == 0) return priorities[i].priority;
    for (size_t i = 0; i < sizeof(prefix_priorities) / sizeof(prefix_priorities[0]); i++)
        if (strncmp(id, prefix_priorities[i].prefix, strlen(prefix_priorities[i].prefix)) == 0)
            return prefix_priorities[i].priority;
    return ll_base_priority_for_id(id);
}

/* Catalan.prepareLineForSpeller(): tagged lines only count for nouns. */
char *ll_catalan_prepare_line(ll_language *lang, const char *line) {
    static const char *const exceptions[] = {
        "San Juan", "Copa América", "Colección Jumex", "Banco Santander", "San Marcos", "Santa Ana", "San Joaquín",
        "Naguib Mahfouz", "Rosalía", "Aristide Maillol", "Alexia Putellas", "Mónica Randall", "Vicente Blasco Ibáñez",
        "Copa Sudamericana", "Série A", "Banco Sabadell"};
    (void)lang;
    size_t n = strcspn(line, "#"), form = strcspn(line, "\t;#");
    const char *start = line;
    size_t len = form;
    while (len > 0 && isspace((unsigned char)*start)) start++, len--;
    while (len > 0 && isspace((unsigned char)start[len - 1])) len--;
    for (size_t i = 0; i < sizeof(exceptions) / sizeof(exceptions[0]); i++)
        if (strlen(exceptions[i]) == len && memcmp(exceptions[i], start, len) == 0) return strdup("");
    if (form >= n) return strdup(line);
    const char *tag = line + form + 1, *tag_end = tag + strcspn(tag, "\t;#");
    while (tag < tag_end && isspace((unsigned char)*tag)) tag++;
    while (tag_end > tag && isspace((unsigned char)tag_end[-1])) tag_end--;
    if (tag == tag_end && !*tag_end) return strdup(line);
    if (*tag != 'N' && !(tag_end - tag == 7 && memcmp(tag, "_Latin_", 7) == 0)) return strdup("");
    return strndup(start, len);
}

/* ---------------------------------------------------------------- loading */

static void free_words(void *p) {
    ll_strvec_free((ll_strvec *)p);
    free(p);
}

void ll_catalan_free_replacements(ll_strmap *map) { ll_strmap_free(map, free_words); }

static void free_state(ll_language *lang) {
    ll_ca_state *st = ll_ca_state_of(lang);
    if (!st) return;
    ll_regex_pool_free(&st->pool);
    ll_catalan_free_replacements(&st->wrong_verbs);
    ll_speller_free(st->multitoken);
    free(st);
    lang->state = NULL;
}

/* CatalanMultitokenSpeller.getAdditionalSuggestions() */
static int more_multitoken_suggestions(ll_language *lang, const char *word, ll_weighted_vec *out) {
    return ll_speller_get_suggestions(ll_ca_state_of(lang)->multitoken, word, 1, out);
}

static int post_chunk_sentence(ll_language *lang, ll_sentence *s) { return ll_catalan_multitoken_disambiguate(lang, s); }

static const ll_language_ops catalan_ops = {
    .tokenize = ll_catalan_tokenize,
    .prepare_token = ll_catalan_prepare_token,
    .normalize_token_to_lookup = 1,
    .tag_word = ll_catalan_tag_word,
    .chunk_sentence = ll_catalan_mark_incorrect_verbs,
    .post_chunk_sentence = post_chunk_sentence,
    .free_state = free_state,
    .prepare_multitoken_line = ll_catalan_prepare_line,
    .prepare_spelling_line = ll_catalan_prepare_line,
    .filter_is_supported = ll_catalan_filter_is_supported,
    .apply_filter = ll_catalan_apply_filter,
    .load_filters = ll_catalan_filters_load,
    .free_filters = ll_catalan_filters_free,
    .rule_priority_for_id = ll_catalan_priority_for_id,
    .default_style_priority = -50,
    .filter_matches = ll_catalan_filter_matches,
    .finish_match = ll_catalan_trim_match,
};

/* data_dir/name in a reusable buffer. */
typedef struct {
    char buf[8][4096];
    unsigned next;
} path_set;

static const char *path_of(path_set *p, const char *dir, const char *name) {
    char *out = p->buf[p->next++ % 8];
    snprintf(out, sizeof(p->buf[0]), "%s/%s", dir, name);
    return out;
}

/* "wrong1|wrong2=right1|right2" */
int ll_catalan_load_replacements(ll_strmap *map, const char *dir, const char *name, char *err, size_t errsz) {
    char *content = NULL, *save = NULL, path[4096];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) return -1;
    int rc = 0;
    for (char *line = strtok_r(content, "\r\n", &save); line && rc == 0; line = strtok_r(NULL, "\r\n", &save)) {
        if (*line == '#') continue;
        char *right = strchr(line, '='), *save_word = NULL;
        if (!right) continue;
        *right++ = '\0';
        for (char *w = strtok_r(line, "|", &save_word); w && rc == 0; w = strtok_r(NULL, "|", &save_word)) {
            ll_strvec *v = (ll_strvec *)calloc(1, sizeof(*v));
            char *copy = strdup(right), *save_right = NULL;
            for (char *r = copy ? strtok_r(copy, "|", &save_right) : NULL; r && v; r = strtok_r(NULL, "|", &save_right))
                ll_strvec_push(v, r);
            free(copy);
            if (!v || ll_strmap_put(map, w, v, free_words) != 0) {
                if (v) free_words(v);
                rc = -1;
            }
        }
    }
    free(content);
    if (rc != 0) ll_set_error(err, errsz, "out of memory reading %s", path);
    return rc;
}

static int load_state(ll_language *lang, const char *dir, char *err, size_t errsz) {
    static const struct {
        const char *pattern;
        int icase, full;
    } patterns[] = {
#define X(name, pattern, icase, full) {pattern, icase, full},
        LL_CA_REGEXES(X)
#undef X
    };
    path_set p = {.next = 0};
    ll_ca_state *st = (ll_ca_state *)calloc(1, sizeof(*st));
    if (!st) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    ll_strmap_init(&st->wrong_verbs);
    lang->state = st;
    for (int i = 0; i < CA_RE_COUNT; i++)
        if (ll_regex_compile(&st->pool, patterns[i].pattern, patterns[i].icase, patterns[i].full, &st->re[i], err,
                             errsz) != 0)
            return -1;
    if (ll_catalan_load_replacements(&st->wrong_verbs, dir, "replace_verbs.txt", err, errsz) != 0) return -1;
    st->multitoken = ll_speller_new(path_of(&p, dir, "ca-ES_spelling_multitoken.dict"),
                                    path_of(&p, dir, "ca-ES_spelling_multitoken.info"), err, errsz);
    return st->multitoken ? 0 : -1;
}

static void set_default(ll_grammar *g, const char *const *ids, int off) {
    for (size_t k = 0; ids[k]; k++)
        for (size_t i = 0; i < g->n_rules; i++)
            if (g->rules[i].id && strcmp(g->rules[i].id, ids[k]) == 0) g->rules[i].default_off = off;
}

static int load_rules(ll_language *lang, ll_parse_ctx *ctx, const char *dir) {
    const ll_ca_variant *v = ll_catalan_variant(lang);
    path_set p = {.next = 0};
    const char *pack = path_of(&p, dir, "grammar.pack");
    int rc = ll_pack_exists(pack) ? ll_pack_load_grammar(pack, &lang->grammar, ctx)
                                  : ll_grammar_load(&lang->grammar, ctx, path_of(&p, dir, "grammar.xml"),
                                                    path_of(&p, dir, "entities.ent"));
    if (rc != 0) return -1;
    if (v->rules_dir) {
        char name[64];
        snprintf(name, sizeof(name), "%s/grammar.pack", v->rules_dir);
        pack = path_of(&p, dir, name);
        if (ll_pack_exists(pack)) {
            rc = ll_grammar_load_extra_pack(&lang->grammar, ctx, pack);
        } else {
#ifdef LL_USE_XML
            snprintf(name, sizeof(name), "%s/grammar.xml", v->rules_dir);
            rc = ll_grammar_load_extra(&lang->grammar, ctx, path_of(&p, dir, name), path_of(&p, dir, "entities.ent"));
#endif
        }
        if (rc != 0) return -1;
    }
    set_default(&lang->grammar, v->enabled, 0);
    set_default(&lang->grammar, v->disabled, 1);
    ll_grammar_set_repetition_short(&lang->grammar, &lang->arena, "Repetició de paraula");
    return 0;
}

/* CatalanHybridDisambiguator; the multitoken part is in post_chunk_sentence(). */
static int load_disambiguator(ll_language *lang, ll_parse_ctx *ctx, const char *dir) {
    path_set p = {.next = 0};
    ll_disambiguator *d = &lang->disambig;
    const char *pack = path_of(&p, dir, "disambiguation.pack");
    int rc = ll_pack_exists(pack)
                 ? ll_disambiguator_load_pack(d, ctx, pack, NULL, NULL, 0, 0)
                 : ll_disambiguator_load(d, ctx, path_of(&p, dir, "disambiguation.xml"), path_of(&p, dir, "entities.ent"),
                                         path_of(&p, dir, "disambiguation-global.xml"), NULL, NULL, 0, 0);
    if (rc != 0) return -1;
    d->chunkers[0] = ll_mw_chunker_load(path_of(&p, dir, "spelling_global.txt"),
                                        LL_MWC_ALL_UPPER | LL_MWC_IGNORE_SPELLING, "NPCN000");
    d->chunkers[1] = ll_mw_chunker_load(path_of(&p, dir, "multiwords.txt"),
                                        LL_MWC_FIRST_CAPITALIZED | LL_MWC_ALL_UPPER | LL_MWC_IGNORE_SPELLING |
                                            LL_MWC_REMOVE_PREVIOUS_TAGS,
                                        NULL);
    if (!d->chunkers[0] || !d->chunkers[1]) {
        ll_set_error(ctx->err, ctx->errsz, "failed to load Catalan multiword lists");
        return -1;
    }
    if (ll_tagger_init(&d->english_tagger, path_of(&p, dir, "english.dict"), path_of(&p, dir, "english.info"),
                       path_of(&p, dir, "english_added.txt"), path_of(&p, dir, "english_added_custom.txt"),
                       path_of(&p, dir, "english_removed.txt"), path_of(&p, dir, "english_removed_custom.txt"),
                       ctx->err, ctx->errsz) != 0)
        return -1;
    d->has_english = 1;
    return 0;
}

static int load_words(ll_language *lang, const char *dir, char *err, size_t errsz) {
    path_set p = {.next = 0};
    lang->speller = ll_speller_new(path_of(&p, dir, "ca-ES_spelling.dict"), path_of(&p, dir, "ca-ES_spelling.info"),
                                   err, errsz);
    return lang->speller ? ll_catalan_spelling_init(lang, dir, err, errsz) : -1;
}

static int load_multitoken(ll_language *lang, const char *dir, char *err, size_t errsz) {
    path_set p = {.next = 0};
    const char *lists[] = {path_of(&p, dir, "multiwords.txt"), path_of(&p, dir, "spelling_global.txt"),
                           path_of(&p, dir, "hyphenated_words.txt")};
    lang->multitoken = ll_multitoken_new(lists, 3, lang, err, errsz);
    if (!lang->multitoken) return -1;
    ll_multitoken_set_extra(lang->multitoken, more_multitoken_suggestions);
    return 0;
}

static int load_variant(ll_language *lang, const char *code, const char *dir, char *err, size_t errsz) {
    if (!dir || !*dir) dir = LL_DEFAULT_DATA_ROOT "/ca";
    if (ll_language_start(lang, &catalan_ops, code, dir, err, errsz) != 0) return -1;
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &lang->arena;
    ctx.regex_pool = &lang->regex_pool;
    ctx.err = err;
    ctx.errsz = errsz;

    path_set p = {.next = 0};
    if (lang->words_loaded) goto rules;
    const char *added = path_of(&p, dir, "added.txt"), *removed = path_of(&p, dir, "removed.txt");
    if (load_state(lang, dir, err, errsz) != 0) return -1;
    if (ll_tagger_init(&lang->tagger, path_of(&p, dir, "ca-ES.dict"), path_of(&p, dir, "ca-ES.info"), added,
                       path_of(&p, dir, "added_custom.txt"), removed, path_of(&p, dir, "removed_custom.txt"), err,
                       errsz) != 0)
        return -1;
    if (ll_synth_dict_load(path_of(&p, dir, "ca-ES_synth.dict"), path_of(&p, dir, "ca-ES_synth.info"),
                           path_of(&p, dir, "ca-ES_tags.txt"), &lang->synth, err, errsz) != 0)
        return -1;
    ll_synth_load_manual(&lang->synth, path_of(&p, dir, "added.txt"), path_of(&p, dir, "removed.txt"),
                         path_of(&p, dir, "do-not-synthesize.txt"));
    ll_catalan_synth_init(lang);
    if (load_words(lang, dir, err, errsz) != 0) return -1;
    lang->words_loaded = 1;
    if (lang->speller_only) return 0;

rules:
    if (load_rules(lang, &ctx, dir) != 0) return -1;
    if (load_disambiguator(lang, &ctx, dir) != 0) return -1;
    if (ll_filters_load_language(lang, dir, err, errsz) != 0) return -1;
    if (load_multitoken(lang, dir, err, errsz) != 0) return -1;
    /* Unicode "\b", as before JDK 19: with an ASCII one "d'À. Comes" is split,
     * which breaks LanguageTool's own CatalanSentenceTokenizerTest. */
    lang->srx = ll_srx_load_flags(path_of(&p, dir, "segment.srx"), "ca_two", 0, err, errsz);
    if (!lang->srx) return -1;
    lang->loaded = 1;
    return 0;
}

int ll_catalan_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, "ca", data_dir, err, errsz);
}
int ll_catalan_load_language_valencia(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, "ca-ES-valencia", data_dir, err, errsz);
}
int ll_catalan_load_language_balear(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return load_variant(lang, "ca-ES-balear", data_dir, err, errsz);
}
