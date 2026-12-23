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

/* English.prepareLineForSpeller */
static char *english_prepare_multitoken_line(ll_language *lang, const char *line) {
    (void)lang;
    if (!line) return strdup("");
    if (strchr(line, '+')) return strdup("");
    const char *tab = strchr(line, '\t');
    if (!tab) return strdup(line);
    size_t fl = (size_t)(tab - line);
    while (fl > 0 && (line[fl - 1] == ' ' || line[fl - 1] == '\t' || line[fl - 1] == '\r' ||
                      line[fl - 1] == '\n'))
        fl--;
    const char *tagp = tab + 1;
    while (*tagp == ' ' || *tagp == '\t') tagp++;
    const char *tage = tagp;
    while (*tage && *tage != ' ' && *tage != '\t' && *tage != '\r' && *tage != '\n') tage++;
    size_t tl = (size_t)(tage - tagp);
    int keep = (tl >= 2 && tagp[0] == 'N' && tagp[1] == 'N') ||
               (tl >= 2 && tagp[0] == 'J' && tagp[1] == 'J');
    if (!keep) return strdup("");
    return strndup(line, fl);
}

static int english_chunk_sentence_hook(ll_language *lang, ll_sentence *s) {
    return ll_english_chunk_sentence(lang, s);
}

static void english_free_chunker_hook(ll_language *lang) {
    if (lang && lang->chunker) {
        ll_english_chunker_free(lang->chunker);
        lang->chunker = NULL;
    }
}


static const struct { const char *id; int priority; } english_prio_map[] = {
    {"A3FT", 1},
    {"ABBREVIATION_PUNCTUATION", 2},
    {"ACCESS_EXCESS", 1},
    {"ADVERB_OR_HYPHENATED_ADJECTIVE", -1},
    {"ADVERB_WORD_ORDER", -1},
    {"ADVERB_WORD_ORDER_10_TEMP", 1},
    {"AGREEMENT_SENT_START", -1},
    {"ALL_NN", 1},
    {"ALL_OF_SUDDEN", 1},
    {"ALL_UPPERCASE", -1000},
    {"ANYWAYS", -1},
    {"AN_AND", 1},
    {"APOSTROPHE_IN_DAYS", 1},
    {"APOSTROPHE_VS_QUOTE", 1},
    {"APPSTORE", 1},
    {"ATD_VERBS_TO_COLLOCATION", -1},
    {"A_BUT", 1},
    {"A_HEADS_UP", 1},
    {"A_HUNDREDS", 1},
    {"A_INFINITIVE", -3},
    {"A_LOT_OF_NN", -1},
    {"A_NNS_BEST_NN", 1},
    {"A_NUMBER_NNS", 1},
    {"A_OK", 1},
    {"A_RB_NN", -1},
    {"A_SCISSOR", 1},
    {"A_SNICKERS", 1},
    {"A_TO", -1},
    {"A_WINDOWS", 1},
    {"BACHELORS", 1},
    {"BEEN_PART_AGREEMENT", -13},
    {"BESTEST", 1},
    {"BE_I_BE_GERUND", -1},
    {"BE_MD", -20},
    {"BE_NN", -26},
    {"BE_NOT_BE_JJ", 1},
    {"BE_RB_BE", -1},
    {"BE_TO_VBG", -1},
    {"BE_VBG_BE", -1},
    {"BE_VBG_NN", -12},
    {"BE_VBP_IN", -12},
    {"BE_VB_OR_NN", -26},
    {"BE_WITH_WRONG_VERB_FORM", -14},
    {"BLACK_SEA", -1},
    {"BORN_IN", 1},
    {"BOUT_TO", 1},
    {"CANT_JJ", -2},
    {"CAN_MISSPELLING", 1},
    {"CAUSE_BECAUSE", 1},
    {"CAUSE_COURSE", 1},
    {"CC_PRP_ARTICLE", -15},
    {"CD_NN", -1},
    {"CD_NNU", -1},
    {"CHARACTER_APOSTROPHE_WORD", -1},
    {"CHILDISH_LANGUAGE", 8},
    {"COLLECTIVE_NOUN_VERB_AGREEMENT_VBP", -12},
    {"COMMA_CLOSING_PARENTHESIS", 1},
    {"COMMA_COMPOUND_SENTENCE", -1},
    {"COMMA_COMPOUND_SENTENCE_2", -1},
    {"COMMA_PERIOD", 1},
    {"CONFUSION_GONG_GOING", 1},
    {"CONFUSION_OF_A_JJ_NNP_NNS_PRP", -1},
    {"COULD_YOU_NOT_NEEDED", -49},
    {"COUPLE_OF_TIMES", 1},
    {"COVID_19", 1},
    {"CURIOS_CURIOUS", 1},
    {"DAT", 1},
    {"DID_FOUND_AMBIGUOUS", -1},
    {"DONTCHA", -4},
    {"DONT_T", 1},
    {"DON_T_AREN_T", 1},
    {"DOS_AND_DONTS", 3},
    {"DO_DT_NN_BE", -26},
    {"DO_HE_VERB", 1},
    {"DO_PRP_NOTVB", -3},
    {"DO_TO", 1},
    {"DRIVE_THROUGH_HYPHEN", 1},
    {"DROP_DEAD_HYPHEN", 1},
    {"DT_JJ_NO_NOUN", -1},
    {"DT_NN_ARE_AME", -12},
    {"DT_NN_VBG", -1},
    {"DT_PDT", -1},
    {"DT_RB_IN", -1},
    {"DUPLICATION_OF_IS_VBZ", -1},
    {"EG_NO_COMMA", -600},
    {"ELLIPSIS", 1},
    {"ENGLISH_WORD_REPEAT_RULE", -1},
    {"EN_A_VS_AN", -1},
    {"EN_DIACRITICS_REPLACE_ORTHOGRAPHY", -1},
    {"EN_PLAIN_ENGLISH_REPLACE", -511},
    {"EN_REDUNDANCY_REPLACE", -510},
    {"EN_UNPAIRED_BRACKETS", -1},
    {"ETC_PERIOD", -49},
    {"EVEN_HANDED_HYPHEN", 1},
    {"EVERY_NOW_AND_THEN", 0},
    {"FACE_TO_FACE_HYPHEN", 1},
    {"FASTLY", -1},
    {"FEDEX", 2},
    {"FINE_TUNE_COMPOUNDS", 1},
    {"FOLLOW_UP", 1},
    {"FOR_ANY_CLARIFICATIONS", -1},
    {"FOR_AWHILE", 1},
    {"FOR_NOUN_SAKE", 6},
    {"FOR_THE_MOST_PART2", 1},
    {"FOUR_NN", -599},
    {"GAVE_HAVE", 1},
    {"GET_TOGETHER_HYPHEN", 1},
    {"GIMME", -4},
    {"GOING_TO_VBD", -1},
    {"GONNA", -4},
    {"GONNA_TEMP", -3},
    {"GOOD_FLUCK", 2},
    {"GOTCHA", -4},
    {"GOT_HERE", 1},
    {"HANDS_ON_HYPHEN", 1},
    {"HAS_TO_APPROVED_BY", 1},
    {"HAVE_HAVE", 1},
    {"HAVE_PART_AGREEMENT", -13},
    {"HAVE_TO_NOTVB", -15},
    {"HAVE_VB_DT", -1},
    {"HEAR_HERE", 1},
    {"HERE_HEAR", 1},
    {"HER_S", 1},
    {"HE_VERB_AGR", -12},
    {"HYPHEN_TO_EN", 1},
    {"ID_CASING", -4},
    {"IE_NO_COMMA", -600},
    {"IF_DT_NN_VBZ", -12},
    {"IF_THEN_COMMA", -1},
    {"IF_VB_PCT", 1},
    {"IF_YOU_FURTHER_QUESTIONS", 3},
    {"INCORRECT_CONTRACTIONS", 1},
    {"INCORRECT_POSSESSIVE_APOSTROPHE", 1},
    {"INDIAN_ENGLISH", -3},
    {"IN_DT_IN", -15},
    {"IN_THIS_REGARDS", 1},
    {"IRREGARDLESS", 1},
    {"IS_LIKELY_TO_BE", -1},
    {"IT_IF", 1},
    {"IT_IS_2", -1},
    {"IT_IS_DEPENDING_ON", 1},
    {"IT_ITS", -1},
    {"IT_SEAMS", 1},
    {"IT_SOMETHING", 1},
    {"IT_VBZ", -12},
    {"I_A", 1},
    {"I_AM_VB", -2},
    {"I_A_M", 1},
    {"I_E", 10},
    {"I_IF", -1},
    {"I_THINK_FEEL", -60},
    {"KNOW_AWARE_REDO", -60},
    {"LEMME", -4},
    {"LIFE_COMPOUNDS", 1},
    {"LIGATURES", 1},
    {"LINKED_IN", 2},
    {"LOOK_FORWARD_TO", 1},
    {"LOOK_SLIKE", 1},
    {"LUV", 1},
    {"MAC_OS", 1},
    {"MAKE_OR_BREAK_HYPHEN", 2},
    {"MANY_NN", -1},
    {"MAY_MANY", 1},
    {"MD_APOSTROPHE_VB", 1},
    {"MD_BASEFORM", -12},
    {"MD_DT_JJ", -1},
    {"MD_JJ", -12},
    {"MD_NN", -60},
    {"MD_PRP", -1},
    {"MD_PRP_QUESTION_MARK", -11},
    {"MD_VBD", -1},
    {"MD_VB_AND_NOTVB", -1},
    {"METRIC_UNITS_EN_IMPERIAL", -1},
    {"MISSING_COMMA_BETWEEN_DAY_AND_YEAR", -1},
    {"MISSING_GENITIVE", -1},
    {"MISSING_HYPHEN", 5},
    {"MISSING_POSS_APOS", 1},
    {"MISSING_PREPOSITION", -1},
    {"MISSING_SUBJECT", -15},
    {"MISSING_TO_BETWEEN_BE_AND_VB", -15},
    {"MONEY_BACK_HYPHEN", 1},
    {"MORFOLOGIK_RULE_EN_AU", -10},
    {"MORFOLOGIK_RULE_EN_CA", -10},
    {"MORFOLOGIK_RULE_EN_GB", -10},
    {"MORFOLOGIK_RULE_EN_NZ", -10},
    {"MORFOLOGIK_RULE_EN_US", -10},
    {"MORFOLOGIK_RULE_EN_ZA", -10},
    {"NEEDS_FIXED", -1},
    {"NEITHER_NOR", 1},
    {"NNP_COMMA_QUESTION", -2},
    {"NNS_THAT_ARE_JJ", -1},
    {"NON3PRS_VERB", -1},
    {"NON_ENGLISH_CHARACTER_IN_A_WORD", 1},
    {"NON_STANDARD_COMMA", 1},
    {"NOUNPHRASE_VB_RB_DT", -1},
    {"NOUN_VERB_CONFUSION", -1},
    {"NOW_A_DAYS", 1},
    {"NO_KNOW", 1},
    {"NO_WHERE", 1},
    {"NP_TO_IS", -1},
    {"OFF_OF", 1},
    {"ONE_TO_MANY_HYPHEN", 1},
    {"ON_EXCEL", 1},
    {"ON_THE_LOOK_OUT", 1},
    {"ORDER_OF_WORDS_WITH_NOT", -1},
    {"ORDINAL_NUMBER_MISSING_ORDINAL_INDICATOR", -1},
    {"OTHER_WISE_COMPOUND", 1},
    {"OUTTA", -4},
    {"PASSIVE_VOICE", -600},
    {"PICTURE_PERFECT_HYPHEN", 1},
    {"PIECE_COMPOUNDS", 1},
    {"PLEASE_DO_NOT_THE_CAT", -15},
    {"PLEASE_LET_ME_KNOW", -1},
    {"PLURALITY_CONFUSION_OF_NNS_OF_NN", -1},
    {"PLURAL_VERB_AFTER_THIS", -1},
    {"POSSESSIVE_APOSTROPHE", -10},
    {"PREPOSITION_VERB", -1},
    {"PROFANITY", 1},
    {"PROFANITY_TYPOS", 2},
    {"PROFANITY_XML", 1},
    {"PROFITS_WARNINGS", 1},
    {"PRONOUN_NOUN", -26},
    {"PRP_ABLE_TO", 1},
    {"PRP_AREA", 1},
    {"PRP_JJ", -12},
    {"PRP_MD_NN", -12},
    {"PRP_NO_ADVERB_VERB", -15},
    {"PRP_NO_VB", 1},
    {"PRP_PRP", -1},
    {"PRP_RB_NO_VB", -12},
    {"PRP_THE", -12},
    {"PRP_VB", -25},
    {"PRP_VBG", -2},
    {"PRP_VB_NN", -25},
    {"PRP_VB_VB", -1},
    {"QUESTION_WITHOUT_VERB", -25},
    {"QUIET_QUITE", 1},
    {"RATHER_NOT_VB", 1},
    {"READ_ONLY_ACCESS_HYPHEN", 2},
    {"REASON_WHY", -600},
    {"REPEATED_VERBS", -1},
    {"REPETITIONS_STYLE", -51},
    {"REP_PASSIVE_VOICE", -599},
    {"RUDE_SARCASTIC", 6},
    {"RUN_ON", 1},
    {"SAFE_GUARD_COMPOUND", 1},
    {"SAVE_SAFE", 1},
    {"SEEMS_TO_BE", -51},
    {"SEEM_SEEN", 1},
    {"SEEN_SEEM", 1},
    {"SENTENCE_FRAGMENT", -51},
    {"SENT_START_NNP_COMMA", -1},
    {"SENT_START_NN_DT", -1},
    {"SENT_START_NN_NN_VB", -1},
    {"SENT_START_NUM", -600},
    {"SENT_START_PRPS_JJ_NN_VBP", -12},
    {"SHELL_COMPOUNDS", 1},
    {"SHOW_COMPOUNDS", 1},
    {"SINGLE_CHARACTER", -1},
    {"SINGULAR_AGREEMENT_SENT_START", -12},
    {"SINGULAR_NOUN_ADV_AGREEMENT", -12},
    {"SINGULAR_NOUN_VERB_AGREEMENT", -12},
    {"SPURIOUS_APOSTROPHE", 1},
    {"STEP_COMPOUNDS", 1},
    {"SUBJECTVERBAGREEMENT_2", -12},
    {"SUBJECT_VERB_AGREEMENT", -12},
    {"SUPERLATIVE_THAN", -1},
    {"SUPPOSE_TO", 1},
    {"THANK_YOUR", 1},
    {"THANK_YOU_MUCH", 1},
    {"THAN_THANK", 1},
    {"THERE_FORE", 1},
    {"THERE_THEIR", 1},
    {"THE_CC", -2},
    {"THE_FRENCH", 1},
    {"THE_IT", 1},
    {"THE_NNS_NN_IS", -12},
    {"THE_SENT_END", -12},
    {"THE_THEM", 1},
    {"THE_US", 1},
    {"THINK_BELIEVE_THAT", 1},
    {"THIS_MISSING_VERB", 1},
    {"THIS_YEARS_POSSESSIVE_APOSTROPHE", 1},
    {"THREE_NN", -600},
    {"TOO_LONG_PARAGRAPH", -998},
    {"TOO_LONG_SENTENCE", -997},
    {"TO_AFTER_MODAL_VERBS", -12},
    {"TO_DO_HYPHEN", 1},
    {"TO_NIGHT_TO_DAY", 1},
    {"TO_WORRIED_ABOUT", 1},
    {"TWO_CONNECTED_MODAL_VERBS", -15},
    {"T_HE", 1},
    {"ULTRA_HYPHEN", 1},
    {"UNITES_UNITED", 1},
    {"UNLIKELY_OPENING_PUNCTUATION", -1},
    {"UNNECESSARY_CAPITALIZATION", -1},
    {"UPPERCASE_SENTENCE_START", -11},
    {"VBP_VBP", -2},
    {"VBZ_VBD", -1},
    {"VB_A_JJ_NNS", -1},
    {"VB_TO_JJ", -15},
    {"VB_TO_NN_DT", -12},
    {"VERB_APOSTROPHE_S", -12},
    {"VERB_NOUN_CONFUSION", -1},
    {"WAKED_UP", -1},
    {"WANNA", 1},
    {"WANT_TO_NN", -25},
    {"WAN_T", 1},
    {"WEE_WE", 1},
    {"WERE_WEAR", 1},
    {"WE_BE", -1},
    {"WHATCHA", -4},
    {"WHATS_APP", 1},
    {"WHAT_IS_YOU", 1},
    {"WHERE_MD_VB", -12},
    {"WHO_NOUN", -1},
    {"WILL_BASED_ON", 1},
    {"WILL_BECOMING", 1},
    {"WONT_CONTRACTION", 1},
    {"WON_T_TO", 1},
    {"WORLDS_BEST", 1},
    {"WOULD_A", -2},
    {"WOULD_NEVER_VBN", 1},
    {"WRONG_APOSTROPHE", 5},
    {"YEAR_OLD_HYPHEN", 6},
    {"YOURE", 1},
    {"YOU_GOOD", 3},
    {"Y_ALL", -4},
};

static const struct { const char *id; int priority; } british_prio_map[] = {
    {"OXFORD_SPELLING_ISATION_NOUNS", -20},
    {"OXFORD_SPELLING_ISE_VERBS", -21},
    {"OXFORD_SPELLING_IZE", -22},
};

int ll_english_priority_for_id(ll_language *lang, const char *id) {
    if (!id) return 0;
    if (lang && strcmp(ll_language_variant(lang), "en-GB") == 0) {
    for (size_t i = 0; i < sizeof(british_prio_map) / sizeof(british_prio_map[0]); i++) {
        if (strcmp(id, british_prio_map[i].id) == 0) return british_prio_map[i].priority;
    }
    }
    for (size_t i = 0; i < sizeof(english_prio_map) / sizeof(english_prio_map[0]); i++) {
        if (strcmp(id, english_prio_map[i].id) == 0) return english_prio_map[i].priority;
    }
    if (strncmp(id, "EN_COMPOUNDS_", 13) == 0) return 2;
    if (strcmp(id, "PRP_VBZ") == 0) return -2;
    if (strncmp(id, "CONFUSION_RULE_", 15) == 0) return -20;
    if (strcmp(id, "EN_UPPER_CASE_NGRAM") == 0) return -12;
    if (strncmp(id, "AI_SPELLING_RULE", 16) == 0) return -9;
    if (strncmp(id, "EN_MULTITOKEN_SPELLING_", 24) == 0) return -9;
    if (strncmp(id, "EN_GB_SIMPLE_REPLACE", 20) == 0) return -5;
    if (strncmp(id, "EN_US_SIMPLE_REPLACE", 20) == 0) return -5;
    if (strcmp(id, "QB_EN_OXFORD") == 0) return -51;
    if (strncmp(id, "EN_SIMPLE_REPLACE", 17) == 0) {
        size_t l = strlen(id);
        if ((l >= 6 && strcmp(id + l - 6, "GRAMME") == 0) ||
            (l >= 7 && strcmp(id + l - 7, "GRAMMES") == 0))
            return -49;
    }
    if (strncmp(id, "AI_HYDRA_LEO", 12) == 0) {
        if (strcmp(id, "AI_HYDRA_LEO_MISSING_COMMA") == 0) return -51;
        if (strncmp(id, "AI_HYDRA_LEO_CP_YOU_YOUARE", 26) == 0) return -1;
        if (strncmp(id, "AI_HYDRA_LEO_CP", 15) == 0) return 2;
        if (strncmp(id, "AI_HYDRA_LEO_MISSING_TO", 23) == 0) return -14;
        return -11;
    }
    if (strncmp(id, "AI_EN_LECTOR", 12) == 0) return -11;
    if (strncmp(id, "EN_FOR_", 7) == 0) {
        const char *p = id + 7;
        const char *q = p;
        while (*q >= 'A' && *q <= 'Z') q++;
        if (q > p && strncmp(q, "_SPEAKERS_FALSE_FRIENDS", 23) == 0) return -21;
    }
    return ll_base_priority_for_id(id);
}

static const char *const see_through_rules[] = {
    "AGREEMENT_SENT_START", "AGREEMENT_SENT_START_2", "SINGULAR_AGREEMENT_SENT_START", "SUBJECT_VERB_AGREEMENT",
    "SUBJECT_VERB_AGREEMENT_PLURAL", NULL};
static const ll_see_through see_through = {.noun = "NN", .rules = see_through_rules};

static const ll_language_ops english_ops = {
    .tokenize = ll_english_tokenize,
    .prepare_token = ll_english_prepare_token,
    .tag_word = ll_english_tag_word,
    .normalize_token_to_lookup = 1,
    .chunk_sentence = english_chunk_sentence_hook,
    .free_chunker = english_free_chunker_hook,
    .prepare_multitoken_line = english_prepare_multitoken_line,
    .prepare_spelling_line = ll_english_prepare_spelling_line,
    .filter_is_supported = ll_english_filter_is_supported,
    .apply_filter = ll_english_rule_apply_filter,
    .load_filters = ll_english_filters_load_language,
    .free_filters = ll_english_filters_free_language,
    .rule_priority_for_id = ll_english_priority_for_id,
    .default_style_priority = -50,
    .see_through = &see_through,
};

static int english_load_extra_rules(ll_language *lang, ll_parse_ctx *ctx, const char *data_dir,
                                    const char *extra_dir, const char *base_name, char *err,
                                    size_t errsz) {
    if (!extra_dir || !*extra_dir || strcmp(extra_dir, ".") == 0) {
        /* base-name files live directly in data_dir */
    }
    char *dir = (strcmp(extra_dir, ".") == 0) ? strdup(data_dir) : path_join(data_dir, extra_dir);
    if (!dir) return -1;
    char *pack_name = (char *)malloc(strlen(base_name) + 8);
    if (!pack_name) { free(dir); return -1; }
    sprintf(pack_name, "%s.pack", base_name);
    char *pack_path = path_join(dir, pack_name);
    free(pack_name);
    if (!pack_path) { free(dir); return -1; }
    if (ll_pack_exists(pack_path)) {
        int rc = ll_grammar_load_extra_pack(&lang->grammar, ctx, pack_path);
        free(pack_path);
        free(dir);
        if (rc != 0 && err && errsz && !err[0])
            ll_set_error(err, errsz, "failed to load variant rules %s", extra_dir);
        return rc;
    }
    free(pack_path);
#ifdef LL_USE_XML
    char *xml_name = (char *)malloc(strlen(base_name) + 6);
    if (!xml_name) { free(dir); return -1; }
    sprintf(xml_name, "%s.xml", base_name);
    char *xml_path = path_join(dir, xml_name);
    free(xml_name);
    free(dir);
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
        ll_set_error(err, errsz, "failed to load variant rules %s/%s.xml", extra_dir, base_name);
    return rc;
#else
    free(dir);
    return 0;
#endif
}

typedef struct {
    const char *code;
    const char *extra_dir; /* NULL = no variant-specific extra rules */
    const char *rule_id;
    const char *dict_rel;
    const char *info_rel;
    const char *spelling_file;
    int map_gb_to_us;
} en_variant_cfg;

static int english_load_variant(ll_language *lang, const char *code, const char *data_dir,
                                char *err, size_t errsz) {
    static const en_variant_cfg variants[] = {
        {"en", "en-US", "MORFOLOGIK_RULE_EN_US", "en_US.dict", "en_US.info", "spelling_en-US.txt", 1},
        {"en-US", "en-US", "MORFOLOGIK_RULE_EN_US", "en_US.dict", "en_US.info", "spelling_en-US.txt", 1},
        {"en-GB", "en-GB", "MORFOLOGIK_RULE_EN_GB", "hunspell/en_GB.dict", "hunspell/en_GB.info",
         "spelling_en-GB.txt", 0},
        {"en-AU", "en-AU", "MORFOLOGIK_RULE_EN_AU", "hunspell/en_AU.dict", "hunspell/en_AU.info",
         "spelling_en-AU.txt", 0},
        {"en-CA", "en-CA", "MORFOLOGIK_RULE_EN_CA", "hunspell/en_CA.dict", "hunspell/en_CA.info",
         "spelling_en-CA.txt", 0},
        {"en-NZ", "en-NZ", "MORFOLOGIK_RULE_EN_NZ", "hunspell/en_NZ.dict", "hunspell/en_NZ.info",
         "spelling_en-NZ.txt", 0},
        {"en-ZA", NULL, "MORFOLOGIK_RULE_EN_ZA", "hunspell/en_ZA.dict", "hunspell/en_ZA.info",
         "spelling_en-ZA.txt", 0},
    };
    const en_variant_cfg *cfg = &variants[0];
    for (size_t i = 0; i < sizeof(variants) / sizeof(variants[0]); i++) {
        if (code && strcmp(variants[i].code, code) == 0) {
            cfg = &variants[i];
            break;
        }
    }
    memset(lang, 0, sizeof(*lang));
    ll_arena_init(&lang->arena);
    lang->ops = &english_ops;
    if (!data_dir || !*data_dir) data_dir = LL_DEFAULT_DATA_ROOT "/en";
    lang->data_dir = strdup(data_dir);
    lang->code = strdup(code ? code : cfg->code);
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

    char *p_dict = path_join(data_dir, "english.dict");
    char *p_info = path_join(data_dir, "english.info");
    char *p_added = path_join(data_dir, "added.txt");
    char *p_added_c = path_join(data_dir, "added_custom.txt");
    char *p_removed = path_join(data_dir, "removed.txt");
    char *p_removed_c = path_join(data_dir, "removed_custom.txt");
    char *p_synth = path_join(data_dir, "english_synth.dict");
    char *p_synth_info = path_join(data_dir, "english_synth.info");
    char *p_tags = path_join(data_dir, "english_tags.txt");
    char *p_grammar = path_join(data_dir, "grammar.xml");
    char *p_grammar_pack = path_join(data_dir, "grammar.pack");
    char *p_disambig = path_join(data_dir, "disambiguation.xml");
    char *p_disambig_pack = path_join(data_dir, "disambiguation.pack");
    char *p_global_disambig = path_join(data_dir, "disambiguation-global.xml");
    char *p_multi = path_join(data_dir, "multiwords.txt");
    char *p_spell_global = path_join(data_dir, "spelling_global.txt");
    char *p_segment = path_join(data_dir, "segment.srx");
    char *p_spell_dict = path_join(data_dir, cfg->dict_rel);
    char *p_spell_info = path_join(data_dir, cfg->info_rel);
    int rc = -1;
    if (ll_tagger_init(&lang->tagger, p_dict, p_info, p_added, p_added_c, p_removed, p_removed_c,
                       err, errsz) != 0)
        goto cleanup;
    lang->chunker = ll_english_chunker_load(data_dir, err, errsz);
    if (!lang->chunker) goto cleanup;
    if (ll_synth_dict_load(p_synth, p_synth_info, p_tags, &lang->synth, err, errsz) != 0) goto cleanup;
    {
        char *pa = path_join(data_dir, "added.txt");
        char *pr = path_join(data_dir, "removed.txt");
        char *pd = path_join(data_dir, "do-not-synthesize.txt");
        ll_synth_load_manual(&lang->synth, pa, pr, pd);
        free(pa); free(pr); free(pd);
    }
    if (ll_english_synth_init(&lang->synth, data_dir, err, errsz) != 0) goto cleanup;
    if (ll_pack_exists(p_grammar_pack)) {
        if (ll_pack_load_grammar(p_grammar_pack, &lang->grammar, &ctx) != 0) goto cleanup;
    } else if (ll_grammar_load(&lang->grammar, &ctx, p_grammar, NULL) != 0) {
        goto cleanup;
    }
    if (english_load_extra_rules(lang, &ctx, data_dir, ".", "style", err, errsz) != 0)
        goto cleanup;
    if (cfg->extra_dir) {
        if (english_load_extra_rules(lang, &ctx, data_dir, cfg->extra_dir, "grammar", err, errsz) != 0)
            goto cleanup;
        if (english_load_extra_rules(lang, &ctx, data_dir, cfg->extra_dir, "style", err, errsz) != 0)
            goto cleanup;
    }
    ll_grammar_set_repetition_short(&lang->grammar, &lang->arena, "Word repetition");
    if (ll_pack_exists(p_disambig_pack)) {
        if (ll_disambiguator_load_pack(&lang->disambig, &ctx, p_disambig_pack, p_multi,
                                       p_spell_global, 1, 1) != 0)
            goto cleanup;
    } else if (ll_disambiguator_load(&lang->disambig, &ctx, p_disambig, NULL, p_global_disambig, p_multi,
                                     p_spell_global, 1, 1) != 0) {
        goto cleanup;
    }
    lang->disambig.multiword_ignore_spelling = 1;
    lang->disambig.global_ignore_spelling_only = 1;
    if (ll_filters_load_language(lang, data_dir, err, errsz) != 0) goto cleanup;
    lang->speller = ll_speller_new(p_spell_dict, p_spell_info, err, errsz);
    if (!lang->speller) goto cleanup;
    if (ll_english_spelling_init_variant(lang, data_dir, cfg->rule_id, cfg->spelling_file,
                                         cfg->map_gb_to_us, err, errsz) != 0)
        goto cleanup;
    {
        const char *mt_paths[2] = { p_multi, p_spell_global };
        lang->multitoken = ll_multitoken_new(mt_paths, 2, lang, err, errsz);
        if (!lang->multitoken) goto cleanup;
    }
    lang->srx = ll_srx_load(p_segment, "en_two", err, errsz);
    if (!lang->srx) goto cleanup;
    if (ll_english_native_rules_init(lang, data_dir, err, errsz) != 0) goto cleanup;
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
    free(p_segment);
    free(p_spell_dict);
    free(p_spell_info);
    return rc;
}

int ll_english_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return english_load_variant(lang, "en", data_dir, err, errsz);
}
int ll_english_load_language_us(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return english_load_variant(lang, "en-US", data_dir, err, errsz);
}
int ll_english_load_language_gb(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return english_load_variant(lang, "en-GB", data_dir, err, errsz);
}
int ll_english_load_language_au(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return english_load_variant(lang, "en-AU", data_dir, err, errsz);
}
int ll_english_load_language_ca(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return english_load_variant(lang, "en-CA", data_dir, err, errsz);
}
int ll_english_load_language_nz(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return english_load_variant(lang, "en-NZ", data_dir, err, errsz);
}
int ll_english_load_language_za(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return english_load_variant(lang, "en-ZA", data_dir, err, errsz);
}
