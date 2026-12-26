#include "liblanguage/liblanguage.h"
#include "core/internal.h"
#include "core/utf8.h"

#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); failures++; } } while (0)

static ll_engine *g_engine = NULL;
static ll_language *g_lang = NULL;
static ll_language *g_gl = NULL;
static ll_language *g_it = NULL;
static ll_language *g_da = NULL;
static ll_language *g_sk = NULL;
static ll_language *g_en = NULL;
static ll_language *g_ro = NULL;
static ll_language *g_fr = NULL;
static ll_language *g_ast = NULL;
static ll_language *g_br = NULL;

static void test_fsa_tagger(void) {
    ll_morph_entries me;
    CHECK(ll_morph_lookup(&g_lang->tagger.dict, "casas", &me) == 0, "lookup casas");
    CHECK(me.n == 2, "casas has 2 entries");
    if (me.n == 2) {
        CHECK(strcmp(me.items[0].stem, "casa") == 0 && strcmp(me.items[0].tag, "NCFP000") == 0, "casas[0]");
        CHECK(strcmp(me.items[1].stem, "casar") == 0 && strcmp(me.items[1].tag, "VMIP2S0") == 0, "casas[1]");
    }
    ll_morph_entries_free(&me);
    ll_strvec forms = {0};
    ll_synth_lookup(&g_lang->synth, "casa", "NCFP000", &forms);
    CHECK(forms.n == 1 && strcmp(forms.items[0], "casas") == 0, "synth casa NCFP000");
    ll_strvec_free(&forms);
    ll_reading *rs = NULL;
    size_t nr = 0;
    ll_tagger_tag_word(&g_lang->tagger, "casas", &rs, &nr);
    CHECK(nr == 2, "tag casas");
    ll_readings_free(rs, nr);
}

static void test_tokenizer(void) {
    ll_raw_token_vec toks = {0};
    ll_tokenize(g_lang, "Nació el 31.4.1989.", &toks);
    CHECK(toks.n == 6, "token count for 31.4.1989");
    if (toks.n == 6) {
        CHECK(strcmp(toks.items[0].text, "Nació") == 0, "tok0");
        CHECK(strcmp(toks.items[2].text, "31.4") == 0, "tok2 31.4");
        CHECK(strcmp(toks.items[3].text, ".") == 0, "tok3 .");
        CHECK(strcmp(toks.items[4].text, "1989") == 0, "tok4 1989");
    }
    ll_raw_token_vec_free(&toks);
    ll_tokenize(g_lang, "El 1.º y el 2.ª.", &toks);
    CHECK(toks.n == 6 && strcmp(toks.items[1].text, "1.º") == 0, "ordinal token");
    ll_raw_token_vec_free(&toks);
}

static void test_speller(void) {
    CHECK(ll_speller_is_misspelled(g_lang->speller, "Buenos") == 0, "Buenos spelled");
    CHECK(ll_speller_is_misspelled(g_lang->speller, "antiroccidental") == 1, "antiroccidental misspelled");
    ll_strvec v = {0};
    ll_speller_find_similar(g_lang->speller, "augúr", &v);
    int has_augura = 0, has_augure = 0;
    for (size_t i = 0; i < v.n; i++) {
        if (strcmp(v.items[i], "augura") == 0) has_augura = 1;
        if (strcmp(v.items[i], "augure") == 0) has_augure = 1;
    }
    CHECK(has_augura && has_augure, "find_similar augúr");
    ll_strvec_free(&v);
    ll_speller_find_similar(g_lang->speller, "L'ALCOIA", &v);
    int has_alcoia = 0, has_alcora = 0;
    for (size_t i = 0; i < v.n; i++) {
        if (strcmp(v.items[i], "L'Alcoià") == 0) has_alcoia = 1;
        if (strcmp(v.items[i], "L'Alcora") == 0) has_alcora = 1;
    }
    CHECK(has_alcoia && has_alcora, "find_similar L’ALCOIA");
    ll_strvec_free(&v);
}

static ll_result *check_rules_lang(const char *lang, const char *text, const char *rule) {
    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *rules[1] = {rule};
    opts.rules = rules;
    opts.rule_count = 1;
    opts.include_picky = 1;
    ll_result *res = NULL;
    if (ll_check(g_engine, lang, text, &opts, &res) != 0) {
        printf("ll_check error: %s\n", ll_last_error());
        return NULL;
    }
    return res;
}

static ll_result *check_rules(const char *text, const char *rule) {
    return check_rules_lang("es", text, rule);
}

static int result_has_suggestion(const ll_result *res, const char *rule_prefix, const char *sugg) {
    for (size_t i = 0; i < ll_result_count(res); i++) {
        const ll_match *m = ll_result_get(res, i);
        if (rule_prefix && strncmp(m->rule_id, rule_prefix, strlen(rule_prefix)) != 0) continue;
        for (size_t s = 0; s < m->suggestion_count; s++)
            if (strcmp(m->suggestions[s], sugg) == 0) return 1;
    }
    return 0;
}

static void test_check_basic(void) {
    ll_result *res = check_rules("LA semana pasada no vino.", "MAYUSCULAS_INICIO_FRASE");
    CHECK(res && ll_result_count(res) == 1, "one match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(strcmp(m->rule_id, "MAYUSCULAS_INICIO_FRASE") == 0, "rule id");
        CHECK(m->from == 0 && m->to == 2, "offsets");
        CHECK(m->suggestion_count == 1 && strcmp(m->suggestions[0], "La") == 0, "suggestion La");
    }
    ll_result_free(res);
    res = check_rules("Seguro que contra más estudias, más aprendes.", "CONTRA_MAS");
    CHECK(res && result_has_suggestion(res, "CONTRA_MAS", "cuanto más"), "CONTRA_MAS suggestion");
    ll_result_free(res);
}

static void test_filters(void) {
    ll_result *res = check_rules("Capitulo 3.", "DIACRITICS_01");
    CHECK(res && result_has_suggestion(res, "DIACRITICS_01", "Capítulo"), "ConfusionCheckFilter");
    ll_result_free(res);

    res = check_rules("Lluís Lach.", "ES_MULTITOKEN_SPELLING_TWO");
    CHECK(res && result_has_suggestion(res, "ES_MULTITOKEN_SPELLING_TWO", "Lluís Llach"),
          "MultitokenSpellerFilter");
    ll_result_free(res);

    res = check_rules("Esto es una  frase con dos espacios.", "DOBLE_ESPACIO");
    CHECK(res && ll_result_count(res) == 1, "DOBLE_ESPACIO match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 11 && m->to == 13, "DOBLE_ESPACIO offsets");
        CHECK(m->suggestion_count == 1 && strcmp(m->suggestions[0], " ") == 0, "DOBLE_ESPACIO suggestion");
    }
    ll_result_free(res);

    res = check_rules("¿Cómo estás??", "PUNTUACION_REPETIDA");
    CHECK(res && ll_result_count(res) == 1, "public extension rule match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(strcmp(m->rule_id, "PUNTUACION_REPETIDA") == 0 &&
              strcmp(m->message, "Un solo signo es suficiente.") == 0 &&
              strcmp(m->category_id, "PUNCTUATION") == 0,
              "public extension rule metadata");
        CHECK(m->from == 14 && m->to == 16 && strcmp(m->suggestions[0], "?") == 0,
              "public extension rule range and suggestion");
    }
    ll_result_free(res);
    res = check_rules("¿Qué tal?!", "PUNTUACION_REPETIDA");
    CHECK(res && ll_result_count(res) == 0, "mixed punctuation is not repeated punctuation");
    ll_result_free(res);
    res = check_rules("¡Hola!!!", "PUNTUACION_REPETIDA");
    CHECK(res && ll_result_count(res) == 1 &&
          result_has_suggestion(res, "PUNTUACION_REPETIDA", "!"),
          "repeated exclamation marks");
    ll_result_free(res);

    res = check_rules("¿Cómo estás?.", "INTERROGACION_PUNTO");
    CHECK(res && result_has_suggestion(res, "INTERROGACION_PUNTO", "?"),
          "INTERROGACION_PUNTO suggestion");
    ll_result_free(res);
    res = check_rules("En EE.UU. viven muchos.", "ABBREVIATIONS_EEUU[2]");
    CHECK(res && result_has_suggestion(res, "ABBREVIATIONS_EEUU[2]", "Estados Unidos"),
          "ABBREVIATIONS_EEUU suggestion");
    ll_result_free(res);
    res = check_rules("Me acuerdo que vino.", "ACORDARSE_DE[1]");
    CHECK(res && result_has_suggestion(res, "ACORDARSE_DE[1]", "de que"),
          "ACORDARSE_DE suggestion");
    ll_result_free(res);
    res = check_rules("El 5 de mayo 2000 fue importante.", "FORMATO_FECHA_COMPLETO[2]");
    CHECK(res && result_has_suggestion(res, "FORMATO_FECHA_COMPLETO[2]", "de 2000"),
          "FORMATO_FECHA_COMPLETO suggestion");
    ll_result_free(res);
    res = check_rules("El jugo de sabia es útil.", "SABIA_SAVIA");
    CHECK(res && result_has_suggestion(res, "SABIA_SAVIA", "savia"), "SABIA_SAVIA suggestion");
    ll_result_free(res);
    res = check_rules("Un hombre de sabia decisión.", "SABIA_SAVIA");
    CHECK(res && ll_result_count(res) == 0, "SABIA_SAVIA adjective excluded");
    ll_result_free(res);
    res = check_rules("Tú lo sabe.", "TU_CONCORDANCIA[1]");
    CHECK(res && result_has_suggestion(res, "TU_CONCORDANCIA[1]", "sabes"),
          "TU_CONCORDANCIA suggestion");
    ll_result_free(res);
    res = check_rules("Tú me diste la llave.", "TU_CONCORDANCIA[1]");
    CHECK(res && ll_result_count(res) == 0, "TU_CONCORDANCIA second person excluded");
    ll_result_free(res);
    res = check_rules("Trabaja cómo profesor.", "COMO_NO_TILDE[2]");
    CHECK(res && result_has_suggestion(res, "COMO_NO_TILDE[2]", "como"), "COMO_NO_TILDE suggestion");
    ll_result_free(res);
    res = check_rules("Es un misterio cómo diablos funciona el país.", "COMO_NO_TILDE[2]");
    CHECK(res && ll_result_count(res) == 0, "COMO_NO_TILDE indirect question");
    ll_result_free(res);
    res = check_rules("Cómo saber si los militares retiran sus tropas.", "COMO_NO_TILDE[2]");
    CHECK(res && ll_result_count(res) == 0, "COMO_NO_TILDE infinitive");
    ll_result_free(res);
    res = check_rules("Pasaremos la navidad en casa.", "ES_CHECKCASE_NAVIDAD");
    CHECK(res && result_has_suggestion(res, "ES_CHECKCASE_NAVIDAD", "Navidad"),
          "ES_CHECKCASE_NAVIDAD suggestion");
    ll_result_free(res);

    res = check_rules("al informa.", "PREP_VERB");
    CHECK(res && result_has_suggestion(res, "PREP_VERB", "al informe"), "FindSuggestionsFilter");
    ll_result_free(res);

    res = check_rules("La casa es bonito.", "CONCORDANCIAS_ATRIBUTO");
    CHECK(res && result_has_suggestion(res, "CONCORDANCIAS_ATRIBUTO", "bonita"),
          "AdvancedSynthesizerFilter");
    ll_result_free(res);

    res = check_rules("Es muy anti occidental.", "PREFIJOS_JUNTOS_EN_DICCIONARIO");
    CHECK(res && result_has_suggestion(res, "PREFIJOS_JUNTOS_EN_DICCIONARIO", "antioccidental"),
          "SuppressMisspelled suggestion");
    if (res) {
        int has_bad = 0;
        for (size_t i = 0; i < ll_result_count(res); i++) {
            const ll_match *m = ll_result_get(res, i);
            for (size_t s = 0; s < m->suggestion_count; s++)
                if (strcmp(m->suggestions[s], "antiroccidental") == 0) has_bad = 1;
        }
        CHECK(!has_bad, "SuppressMisspelled removes misspelled suggestion");
    }
    ll_result_free(res);

    ll_set_test_mode(1);
    res = check_rules("Lunes, 7 de octubre de 2014", "ES_DATE_WEEKDAY");
    CHECK(res && result_has_suggestion(res, "ES_DATE_WEEKDAY", "Martes, 7"),
          "DateCheckFilter (test year)");
    ll_result_free(res);
    ll_set_test_mode(0);
}

static void test_english_and_global(void) {
    ll_result *res = check_rules("Archivo de la lista de correo en mail-archive.com", "SUBJUNTIVO_PASADO");
    CHECK(res && ll_result_count(res) == 0, "mail-archive.com handled as URL/English");
    ll_result_free(res);
    res = check_rules("Mr Hill se fue ayer de viaje a Japón.", "PUNTO_EN_ABREVIATURAS");
    CHECK(res && ll_result_count(res) == 0, "PUNTO_EN_ABREVIATURAS accepts English words");
    ll_result_free(res);
    res = check_rules("El Sr Hill se fue ayer.", "PUNTO_EN_ABREVIATURAS");
    CHECK(res && result_has_suggestion(res, "PUNTO_EN_ABREVIATURAS", "Sr."), "PUNTO_EN_ABREVIATURAS Sr");
    ll_result_free(res);
    res = check_rules("Yuval Hariri", "ES_MULTITOKEN_SPELLING_TWO");
    CHECK(res && result_has_suggestion(res, "ES_MULTITOKEN_SPELLING_TWO", "Yuval Harari"),
          "global spelling chunker NPCN000");
    ll_result_free(res);
}

static int srx_case_ok(const char *input, const char *exp1, const char *exp2) {
    size_t *st = NULL, *en = NULL, n = 0;
    if (ll_srx_segment(g_lang->srx, input, &st, &en, &n) != 0) return 0;
    size_t nexp = exp2 ? 2 : 1;
    const char *exp[2] = {exp1, exp2};
    int ok = (n == nexp);
    if (ok) {
        for (size_t i = 0; i < n; i++) {
            size_t l = en[i] - st[i];
            if (strlen(exp[i]) != l || strncmp(input + st[i], exp[i], l) != 0) {
                ok = 0;
                break;
            }
        }
    }
    free(st);
    free(en);
    return ok;
}

static void test_srx_sentences(void) {
    struct { const char *in, *a, *b; } cases[] = {
        {"Esto es una frase. Esto es otra frase.", "Esto es una frase. ", "Esto es otra frase."},
        {"Esto es una frase.[34] Esto es otra frase.", "Esto es una frase.[34] ", "Esto es otra frase."},
        {"¿Nos vamos? Hay que irse.", "¿Nos vamos? ", "Hay que irse."},
        {"¡Corre! Hay que irse.", "¡Corre! ", "Hay que irse."},
        {"1. Artículo primero", "1. Artículo primero", NULL},
        {"Entonces... apareció él.", "Entonces... apareció él.", NULL},
        {"Entoncess… Apareció él.", "Entoncess… ", "Apareció él."},
        {"A la atención de A. Comes.", "A la atención de A. Comes.", NULL},
        {"Núm. operación 220130000138.", "Núm. operación 220130000138.", NULL},
        {"N.º operación 220130000138.", "N.º operación 220130000138.", NULL},
        {"No Mr. Spock sino otro.", "No Mr. Spock sino otro.", NULL},
        {"Ver el cap. IX del libro.", "Ver el cap. IX del libro.", NULL},
        {"El Dr. Joan no vendrá.", "El Dr. Joan no vendrá.", NULL},
        {"Fue el 5º. Y el otro el 4º.", "Fue el 5º. ", "Y el otro el 4º."},
        {"Hasta las pp. 50-52.", "Hasta las pp. 50-52.", NULL},
        {"En EE. UU. por los DD. HH. después de los JJ. OO.", "En EE. UU. por los DD. HH. después de los JJ. OO.", NULL},
        {"Me voy a EE. UU. Buen viaje.", "Me voy a EE. UU. ", "Buen viaje."},
        {"P. ej. esto.", "P. ej. esto.", NULL},
        {"Ahora p. e. esto.", "Ahora p. e. esto.", NULL},
        {"Son las 5hrs. del domingo.", "Son las 5hrs. del domingo.", NULL},
        {"Uno (ca. 2010), dos (c. 2011), tres (ca. XIX), cuatro (c. XX)", "Uno (ca. 2010), dos (c. 2011), tres (ca. XIX), cuatro (c. XX)", NULL},
        {"¿Quién sabe hablar francés mejor: Tom o Mary?", "¿Quién sabe hablar francés mejor: Tom o Mary?", NULL},
        {"Hola, Albert: Me puedes decir tu correo?", "Hola, Albert: ", "Me puedes decir tu correo?"},
        {"El fruto es una nuez de 6 a 8 cm de long. y 4 a 6 cm de ancho", "El fruto es una nuez de 6 a 8 cm de long. y 4 a 6 cm de ancho", NULL},
        {"Con un dto. del 50 %", "Con un dto. del 50 %", NULL},
        {"DTO. DEL 50%", "DTO. DEL 50%", NULL},
        {"Esto pasa el PP. Pero, por otra parte,", "Esto pasa el PP. ", "Pero, por otra parte,"},
        {"Cebolla, ajo, calabaza, etc. Compramos en fruitería.", "Cebolla, ajo, calabaza, etc. ", "Compramos en fruitería."},
        {"1 500 m/s. Nacen en", "1 500 m/s. ", "Nacen en"},
        {"Son de 1 g. Han sido acondicionadas.", "Son de 1 g. ", "Han sido acondicionadas."},
        {"Vivían 50 h. Después el pueblo creció.", "Vivían 50 h. ", "Después el pueblo creció."},
        {"El dispositivo opera a 2400 MHz. lo que garantiza una conexión estable.", "El dispositivo opera a 2400 MHz. lo que garantiza una conexión estable.", NULL},
        {"Cursó la Lic. En Administración de Empresas.", "Cursó la Lic. En Administración de Empresas.", NULL},
        {"cuando G.Oueddei se convierte en líder", "cuando G.Oueddei se convierte en líder", NULL},
        {"El jesuita alemán J.E. Nithard", "El jesuita alemán J.E. Nithard", NULL},
        {"Adiós. hola mundo.", "Adiós. hola mundo.", NULL},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char msg[128];
        snprintf(msg, sizeof(msg), "SRX case %zu: %.50s", i, cases[i].in);
        CHECK(srx_case_ok(cases[i].in, cases[i].a, cases[i].b), msg);
    }
    /* Java ASCII word boundaries: SRX matches LanguageTool for accented words
     * and for Romanian non-ASCII words. */
    {
        size_t *st = NULL, *en = NULL, n = 0;
        CHECK(ll_srx_segment(g_lang->srx, "Hola. mundo. Fin.", &st, &en, &n) == 0 && n == 3,
              "SRX Spanish lowercase after period splits (3 sentences)");
        free(st); free(en); st = en = NULL; n = 0;
        CHECK(ll_srx_segment(g_ro->srx, "A spus șamd. șamd.", &st, &en, &n) == 0 && n == 2,
              "SRX Romanian non-ASCII word splits");
        free(st); free(en); st = en = NULL; n = 0;
        CHECK(ll_srx_segment(g_en->srx, "Hola.Adiós. Fin.", &st, &en, &n) == 0 && n == 3,
              "SRX English splits without space");
        free(st); free(en);
        /* An exception far from the start of the text, where the place that
         * the search starts from falls inside a character. */
        for (size_t pad = 0; pad < 2; pad++) {
            char longer[8192];
            size_t at = pad;
            memset(longer, 'a', pad);
            for (; at < 6000 + pad; at += 2) memcpy(longer + at, "ñ", 2);
            strcpy(longer + at, " sale del cap. 3 del libro. Fin.");
            st = en = NULL; n = 0;
            CHECK(ll_srx_segment(g_lang->srx, longer, &st, &en, &n) == 0 && n == 2,
                  "SRX exception far from the start");
            free(st); free(en);
        }
    }
    /* Pipeline splits into two sentences with correct offsets. */
    char err[256] = {0};
    ll_sentence_vec sv = {0};
    const char *txt = "Esto es una frase. Esto es otra frase.";
    CHECK(ll_analyze_text_internal(g_lang, txt, NULL, &sv, err, sizeof(err)) == 0, "analyze two sentences");
    CHECK(sv.n == 2, "two sentences produced");
    if (sv.n == 2) {
        CHECK(sv.items[0].start == 0 && sv.items[1].start == 19, "sentence offsets");
    }
    ll_sentence_vec_free(&sv);
}

static void test_galician_pack(void) {
    CHECK(g_gl != NULL, "galician language loaded");
    if (!g_gl) return;
    /* Tokenizer: numbers, dates, ordinals, email/URL joining (LanguageTool
     * GalicianWordTokenizer semantics, including overlapping replacements). */
    ll_raw_token_vec toks = {0};
    ll_tokenize(g_gl, "O 25,5 °C e o 1.234,56 euros; data 12.03.2020 e 2020-01-02; "
                      "hora 12:25; 1.º 2.ª 3.as; 1 000 000", &toks);
    CHECK(toks.n == 21, "gl tokenizer token count");
    if (toks.n == 21) {
        CHECK(strcmp(toks.items[0].text, "O") == 0, "gl tok0");
        CHECK(strcmp(toks.items[1].text, "25,5") == 0, "gl decimal comma");
        CHECK(strcmp(toks.items[3].text, "e") == 0, "gl tok3");
        CHECK(strcmp(toks.items[5].text, "1.234,56") == 0, "gl dotted number");
        CHECK(strcmp(toks.items[9].text, "12.03.2020") == 0, "gl date dots");
        CHECK(strcmp(toks.items[11].text, "..") == 0, "gl hyphen date quirk");
        CHECK(strcmp(toks.items[14].text, "12:25") == 0, "gl time colon");
        CHECK(strcmp(toks.items[16].text, "1.º") == 0, "gl ordinal");
        CHECK(strcmp(toks.items[20].text, "1 000 000") == 0, "gl spaced number");
    }
    ll_raw_token_vec_free(&toks);
    ll_tokenize(g_gl, "1,2,3 1.2.3", &toks);
    CHECK(toks.n == 6 && strcmp(toks.items[0].text, "1,2") == 0 &&
          strcmp(toks.items[1].text, ",") == 0 && strcmp(toks.items[2].text, "3") == 0 &&
          strcmp(toks.items[3].text, "1.2") == 0 && strcmp(toks.items[4].text, ".") == 0 &&
          strcmp(toks.items[5].text, "3") == 0, "gl overlapping number protection");
    ll_raw_token_vec_free(&toks);
    ll_tokenize(g_gl, "http://example.com/a?b=1 e test@example.com", &toks);
    CHECK(toks.n == 3 && strcmp(toks.items[0].text, "http://example.com/a?b=1") == 0 &&
          strcmp(toks.items[2].text, "test@example.com") == 0, "gl email/URL joining");
    ll_raw_token_vec_free(&toks);

    /* Tagger: dictionary readings, -mente adverbs and auto-/re- prefixed verbs. */
    ll_reading *rs = NULL;
    size_t nr = 0;
    ll_tagger_tag_word(&g_gl->tagger, "Todo", &rs, &nr);
    CHECK(nr == 2, "gl tag Todo readings");
    ll_readings_free(rs, nr);
    rs = NULL;
    nr = 0;
    ll_tagger_tag_word(&g_gl->tagger, "azulmente", &rs, &nr);
    CHECK(nr == 1 && rs && strcmp(rs[0].pos, "RM") == 0 && strcmp(rs[0].lemma, "azulmente") == 0,
          "gl -mente additional tag");
    ll_readings_free(rs, nr);
    rs = NULL;
    nr = 0;
    ll_tagger_tag_word(&g_gl->tagger, "reprogramar", &rs, &nr);
    CHECK(nr >= 1 && rs && strcmp(rs[0].lemma, "reprogramar") == 0 &&
          strncmp(rs[0].pos, "VM", 2) == 0, "gl re- verb additional tag");
    ll_readings_free(rs, nr);
    rs = NULL;
    nr = 0;
    ll_tagger_tag_word(&g_gl->tagger, "autofinanciar", &rs, &nr);
    CHECK(nr >= 1 && rs && strcmp(rs[0].lemma, "autofinanciar") == 0 &&
          strncmp(rs[0].pos, "VM", 2) == 0, "gl auto- verb additional tag");
    ll_readings_free(rs, nr);

    /* Grammar checks using the Galician pack. */
    ll_result *res = check_rules_lang("gl", "Os can está no prado.", "GENERAL_NUMBER_AGREEMENT_ERRORS[1]");
    CHECK(res && ll_result_count(res) == 1, "gl number agreement match");
    CHECK(res && result_has_suggestion(res, "GENERAL_NUMBER_AGREEMENT_ERRORS", "O can") &&
          result_has_suggestion(res, "GENERAL_NUMBER_AGREEMENT_ERRORS", "Os cans"),
          "gl number agreement suggestions");
    ll_result_free(res);
    res = check_rules_lang("gl", "Volo dixen", "CLITICS_01[1]");
    CHECK(res && result_has_suggestion(res, "CLITICS_01", "Díxenvolo"), "gl AdvancedSynthesizerFilter");
    ll_result_free(res);
    res = check_rules_lang("gl", "A poboación no ano 2020 era de 1034 133 habitantes.",
                           "GENERAL_NUMBER_FORMAT[1]");
    CHECK(res && result_has_suggestion(res, "GENERAL_NUMBER_FORMAT", "1 034"),
          "gl regexp suggestion replacement");
    ll_result_free(res);
    res = check_rules_lang("gl", "A temperatura é de 25°C.", "UNITS_OF_MEASURE_SPACING[1]");
    CHECK(res && result_has_suggestion(res, "UNITS_OF_MEASURE_SPACING", "25\xC2\xA0°C"),
          "gl <regexp> rule with <match> suggestion");
    ll_result_free(res);

    /* Galician SRX sentence splitting. */
    ll_sentence_vec sv = {0};
    char err[256] = {0};
    CHECK(ll_analyze_text_internal(g_gl, "Isto é unha frase. Isto é outra.", NULL, &sv, err, sizeof(err)) == 0,
          "gl analyze two sentences");
    CHECK(sv.n == 2, "gl two sentences produced");
    ll_sentence_vec_free(&sv);
}

static void test_italian_pack(void) {
    CHECK(g_it != NULL, "italian language loaded");
    if (!g_it) return;
    ll_raw_token_vec toks = {0};
    ll_tokenize(g_it, "Ciao, mondo!", &toks);
    CHECK(toks.n == 4, "it tokenizer token count");
    if (toks.n == 4) {
        CHECK(strcmp(toks.items[0].text, "Ciao") == 0, "it tok0");
        CHECK(strcmp(toks.items[1].text, ",") == 0, "it tok1");
        CHECK(strcmp(toks.items[2].text, "mondo") == 0, "it tok2");
        CHECK(strcmp(toks.items[3].text, "!") == 0, "it tok3");
    }
    ll_raw_token_vec_free(&toks);
    ll_tokenize(g_it, "l'italiano è bello", &toks);
    CHECK(toks.n == 5 && strcmp(toks.items[0].text, "l") == 0 &&
          strcmp(toks.items[1].text, "'") == 0 && strcmp(toks.items[2].text, "italiano") == 0,
          "it apostrophe tokenization");
    ll_raw_token_vec_free(&toks);
    ll_tokenize(g_it, "http://example.com/a?b=1 e test@example.com", &toks);
    CHECK(toks.n == 3 && strcmp(toks.items[0].text, "http://example.com/a?b=1") == 0 &&
          strcmp(toks.items[2].text, "test@example.com") == 0, "it email/URL joining");
    ll_raw_token_vec_free(&toks);

    ll_reading *rs = NULL;
    size_t nr = 0;
    ll_tagger_tag_word(&g_it->tagger, "perché", &rs, &nr);
    int has_perche = 0;
    for (size_t i = 0; i < nr; i++)
        if (rs[i].lemma && strcmp(rs[i].lemma, "perché") == 0 &&
            rs[i].pos && strcmp(rs[i].pos, "WH") == 0) has_perche = 1;
    CHECK(has_perche, "it tagger accented word (ISO-8859-15 dict)");
    ll_readings_free(rs, nr);
    rs = NULL;
    nr = 0;
    ll_tagger_tag_word(&g_it->tagger, "città", &rs, &nr);
    int has_citta = 0;
    for (size_t i = 0; i < nr; i++)
        if (rs[i].lemma && strcmp(rs[i].lemma, "città") == 0 &&
            rs[i].pos && strcmp(rs[i].pos, "NOUN-F:s") == 0) has_citta = 1;
    CHECK(has_citta, "it tagger città");
    ll_readings_free(rs, nr);
    rs = NULL;
    nr = 0;
    ll_tagger_tag_word(&g_it->tagger, "italia", &rs, &nr);
    int has_italia = 0;
    for (size_t i = 0; i < nr; i++)
        if (rs[i].lemma && strcmp(rs[i].lemma, "Italia") == 0 &&
            rs[i].pos && strcmp(rs[i].pos, "NPR") == 0) has_italia = 1;
    CHECK(has_italia, "it BaseTagger lowercase -> uppercase lookup");
    ll_readings_free(rs, nr);

    ll_result *res = check_rules_lang("it", "Lunedì 7 ottobre 2014", "DATE_WEEKDAY[1]");
    CHECK(res && ll_result_count(res) == 1, "it DateCheckFilter match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->message && strstr(m->message, "martedì") != NULL,
              "it DateCheckFilter real day placeholder");
    }
    ll_result_free(res);
    res = check_rules_lang("it", "Martedì 7 ottobre 2014", "DATE_WEEKDAY[1]");
    CHECK(res && ll_result_count(res) == 0, "it DateCheckFilter correct weekday filtered");
    ll_result_free(res);
}

static void test_danish_pack(void) {
    CHECK(g_da != NULL, "danish language loaded");
    if (!g_da) return;
    ll_reading *rs = NULL;
    size_t nr = 0;
    ll_tagger_tag_word(&g_da->tagger, "hunden", &rs, &nr);
    int has_hund = 0;
    for (size_t i = 0; i < nr; i++)
        if (rs[i].lemma && strcmp(rs[i].lemma, "hund") == 0 &&
            rs[i].pos && strcmp(rs[i].pos, "sub:bes:sin:utr:nom") == 0) has_hund = 1;
    CHECK(has_hund, "da tagger hunden (FSA5 UTF-8 dict)");
    ll_readings_free(rs, nr);
    rs = NULL;
    nr = 0;
    ll_tagger_tag_word(&g_da->tagger, "danmark", &rs, &nr);
    int has_danmark = 0;
    for (size_t i = 0; i < nr; i++)
        if (rs[i].lemma && strcmp(rs[i].lemma, "Danmark") == 0 &&
            rs[i].pos && strcmp(rs[i].pos, "pro:nom") == 0) has_danmark = 1;
    CHECK(has_danmark, "da BaseTagger lowercase -> uppercase lookup");
    ll_readings_free(rs, nr);

    ll_result *res = check_rules_lang("da", "Nu har hunden hunden aldrig gået så meget.",
                                      "Ordgentagelse[1]");
    CHECK(res && ll_result_count(res) == 1, "da word repetition match");
    CHECK(res && result_has_suggestion(res, "Ordgentagelse", "hunden"),
          "da word repetition suggestion");
    ll_result_free(res);
    res = check_rules_lang("da", "Nu har hunden aldrig gået så meget.", "Ordgentagelse[1]");
    CHECK(res && ll_result_count(res) == 0, "da word repetition negative");
    ll_result_free(res);
}

static void test_slovak_pack(void) {
    CHECK(g_sk != NULL, "slovak language loaded");
    if (!g_sk) return;
    ll_reading *rs = NULL;
    size_t nr = 0;
    ll_tagger_tag_word(&g_sk->tagger, "slovenský", &rs, &nr);
    int has_slovensky = 0;
    for (size_t i = 0; i < nr; i++)
        if (rs[i].lemma && strcmp(rs[i].lemma, "slovenský") == 0 &&
            rs[i].pos && strcmp(rs[i].pos, "AAis1x") == 0) has_slovensky = 1;
    CHECK(has_slovensky, "sk tagger slovenský (CFSA2 PREFIX encoder)");
    ll_readings_free(rs, nr);
    rs = NULL;
    nr = 0;
    ll_tagger_tag_word(&g_sk->tagger, "kniha", &rs, &nr);
    int has_kniha = 0;
    for (size_t i = 0; i < nr; i++)
        if (rs[i].lemma && strcmp(rs[i].lemma, "kniha") == 0 &&
            rs[i].pos && strcmp(rs[i].pos, "SSfs1") == 0) has_kniha = 1;
    CHECK(has_kniha, "sk tagger kniha");
    ll_readings_free(rs, nr);

    ll_result *res = check_rules_lang("sk", "Toto je (\"test\").", "POCITACOVE_UVODZOVKY[1]");
    CHECK(res && ll_result_count(res) == 1, "sk typography rule match");
    CHECK(res && result_has_suggestion(res, "POCITACOVE_UVODZOVKY", "„"),
          "sk typography rule suggestion");
    ll_result_free(res);
}

static void *error_thread_worker(void *p) {
    int *ok = (int *)p;
    *ok = (ll_last_error() == NULL);
    ll_engine *e = NULL;
    if (ll_engine_new(&e) != LL_OK) {
        *ok = 0;
        return NULL;
    }
    if (ll_engine_load_language(e, "xx", NULL) != LL_ERROR_UNSUPPORTED_LANGUAGE) *ok = 0;
    if (ll_last_error() == NULL) *ok = 0;
    ll_engine_free(e);
    return NULL;
}

static ll_result *check_rules_en(const char *text, const char *rule) {
    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *rules[1] = {rule};
    opts.rules = rules;
    opts.rule_count = 1;
    opts.include_disabled = 1;
    ll_result *res = NULL;
    if (ll_check(g_engine, "en", text, &opts, &res) != 0) {
        printf("ll_check(en) error: %s\n", ll_last_error());
        return NULL;
    }
    return res;
}


static void test_romanian_pack(void) {
    CHECK(g_ro != NULL, "romanian language loaded");
    if (!g_ro) return;
    ll_raw_token_vec toks = {0};
    ll_tokenize(g_ro, "Bună ziua, lume!", &toks);
    CHECK(toks.n == 5, "ro tokenizer token count");
    if (toks.n == 5) {
        CHECK(strcmp(toks.items[0].text, "Bună") == 0 && strcmp(toks.items[1].text, "ziua") == 0 &&
              strcmp(toks.items[2].text, ",") == 0 && strcmp(toks.items[3].text, "lume") == 0 &&
              strcmp(toks.items[4].text, "!") == 0, "ro tokenizer tokens");
    }
    ll_raw_token_vec_free(&toks);
    ll_tokenize(g_ro, "bun-venit 50% din timp", &toks);
    CHECK(toks.n == 7 && strcmp(toks.items[0].text, "bun") == 0 &&
          strcmp(toks.items[1].text, "-") == 0 && strcmp(toks.items[2].text, "venit") == 0 &&
          strcmp(toks.items[3].text, "50") == 0 && strcmp(toks.items[4].text, "%") == 0,
          "ro custom delimiters (- and %)");
    ll_raw_token_vec_free(&toks);
    ll_tokenize(g_ro, "scrie la test@example.com sau http://example.com/a?b=1", &toks);
    CHECK(toks.n == 5 && strcmp(toks.items[2].text, "test@example.com") == 0 &&
          strcmp(toks.items[4].text, "http://example.com/a?b=1") == 0, "ro email/URL joining");
    ll_raw_token_vec_free(&toks);

    ll_reading *rs = NULL;
    size_t nr = 0;
    ll_tagger_tag_word(&g_ro->tagger, "configuram", &rs, &nr);
    int has_configura = 0;
    for (size_t i = 0; i < nr; i++)
        if (rs[i].lemma && strcmp(rs[i].lemma, "configura") == 0 &&
            rs[i].pos && strcmp(rs[i].pos, "V0s1000ii0") == 0) has_configura = 1;
    CHECK(has_configura, "ro tagger configuram");
    ll_readings_free(rs, nr);

    ll_result *res = check_rules_lang("ro",
        "Noi am încercat să îl configuram cât mai bine.", "SA_IL_AJUTA[1]");
    CHECK(res && ll_result_count(res) == 1, "ro SA_IL_AJUTA match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->suggestion_count >= 5 &&
              result_has_suggestion(res, "SA_IL_AJUTA", "configurați") &&
              result_has_suggestion(res, "SA_IL_AJUTA", "configurez") &&
              result_has_suggestion(res, "SA_IL_AJUTA", "configureze") &&
              result_has_suggestion(res, "SA_IL_AJUTA", "configurezi") &&
              result_has_suggestion(res, "SA_IL_AJUTA", "configurăm"),
              "ro manual synthesizer suggestions (added.txt)");
    }
    ll_result_free(res);
    res = check_rules_lang("ro", "Aceasta este o propozitie cu zzzz.", "MORFOLOGIK_RULE_RO_RO");
    CHECK(res && ll_result_count(res) >= 1 &&
          result_has_suggestion(res, "MORFOLOGIK_RULE_RO_RO", "propoziție"),
          "ro spelling suggestions");
    ll_result_free(res);
    res = check_rules_lang("ro", "stiri", "MORFOLOGIK_RULE_RO_RO");
    CHECK(res && ll_result_count(res) == 1 &&
          result_has_suggestion(res, "MORFOLOGIK_RULE_RO_RO", "știri") &&
          result_has_suggestion(res, "MORFOLOGIK_RULE_RO_RO", "Siri"),
          "ro global spelling_global suggestions (Siri)");
    ll_result_free(res);
    ll_rule_info ri = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(g_engine, "ro", "COMMA_PARENTHESIS_WHITESPACE", &ri) == LL_OK &&
          strcmp(ri.category_id, "TYPOGRAPHY") == 0, "ro generic native rule");
    res = check_rules_lang("ro", "Hola ,mundo.", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) >= 1, "ro comma whitespace native rule");
    ll_result_free(res);
    ll_speller *sp = NULL;
    CHECK(ll_engine_get_speller(g_engine, "ro", &sp) == LL_OK && sp != NULL, "ro speller handle");
    if (sp) {
        int misspelled = 0;
        CHECK(ll_speller_check(sp, "propoziție", &misspelled) == LL_OK && misspelled == 0,
              "ro speller accepts propoziție");
        CHECK(ll_speller_check(sp, "propozitie", &misspelled) == LL_OK && misspelled == 1,
              "ro speller flags propozitie");
    }
}

static int tokens_are(ll_language *lang, const char *text, const char *const *want, size_t n) {
    ll_raw_token_vec toks;
    if (ll_tokenize(lang, text, &toks) != 0) return 0;
    int ok = toks.n == n;
    for (size_t i = 0; ok && i < n; i++) ok = strcmp(toks.items[i].text, want[i]) == 0;
    ll_raw_token_vec_free(&toks);
    return ok;
}
#define TOKENS_ARE(lang, text, ...)                                                       \
    tokens_are(lang, text, (const char *const[]){__VA_ARGS__},                            \
               sizeof((const char *const[]){__VA_ARGS__}) / sizeof(const char *))

/* Number of matches of one rule; from/to receive the first match's offsets. */
static size_t rule_matches(const char *lang, const char *text, const char *rule, size_t *from,
                           size_t *to) {
    ll_result *res = check_rules_lang(lang, text, rule);
    if (!res) return (size_t)-1;
    size_t n = ll_result_count(res);
    if (n > 0 && from) *from = ll_result_get(res, 0)->from;
    if (n > 0 && to) *to = ll_result_get(res, 0)->to;
    ll_result_free(res);
    return n;
}

/* Rule ids (without the rule index) of a default check, joined with spaces. */
static int default_rules_are(const char *lang, const char *text, const char *want) {
    ll_result *res = NULL;
    if (ll_check(g_engine, lang, text, NULL, &res) != LL_OK) return 0;
    char got[512] = "";
    for (size_t i = 0; i < ll_result_count(res); i++) {
        const char *id = ll_result_get(res, i)->rule_id;
        size_t n = strlen(got);
        snprintf(got + n, sizeof(got) - n, "%s%.*s", n ? " " : "", (int)strcspn(id, "["), id);
    }
    ll_result_free(res);
    int ok = strcmp(got, want) == 0;
    if (!ok) printf("%s rules: %s\n", lang, got);
    return ok;
}

static void test_asturian_pack(void) {
    CHECK(g_ast != NULL, "asturian language loaded");
    if (!g_ast) return;

    /* CFSA (v1) part-of-speech dictionary. */
    CHECK(g_ast->tagger.dict.fsa.version == 0xc5, "ast CFSA dictionary");
    ll_reading *rs = NULL;
    size_t nr = 0;
    ll_tagger_tag_word(&g_ast->tagger, "pallabres", &rs, &nr);
    CHECK(nr >= 1 && rs[0].lemma && strcmp(rs[0].lemma, "pallabra") == 0 && rs[0].pos,
          "ast tagger pallabres");
    ll_readings_free(rs, nr);

    /* AsturianTest.testLanguage */
    CHECK(default_rules_are("ast",
              "Apega testu equí. o revisa toes les pallabres de esti testu pa ver dalgún de los "
              "problemis que LanguageTool ye pa deteutar. ¿Tas avecáu con los correutores "
              "gramaticales? Has date cuenta de que entá nun son perfeutos.",
              "MORFOLOGIK_RULE_AST UPPERCASE_SENTENCE_START TOU_CONTR PREPOS_APOSTR "
              "MORFOLOGIK_RULE_AST MORFOLOGIK_RULE_AST MORFOLOGIK_RULE_AST CON_CONTR QUE_APOSTR"),
          "ast demo text rules");

    /* MorfologikAsturianSpellerRuleTest (byte offsets: "¿" is two bytes). */
    size_t from = 0, to = 0;
    CHECK(rule_matches("ast", "¿Tas avezáu colos correutores gramaticales?", "MORFOLOGIK_RULE_AST",
                       NULL, NULL) == 0, "ast speller accepts avezáu");
    CHECK(rule_matches("ast", "¿Tas avecáu colos correutores gramaticales?", "MORFOLOGIK_RULE_AST",
                       &from, &to) == 1 && from == 6 && to == 13, "ast speller flags avecáu");
    ll_result *res = check_rules_lang("ast", "¿Tas avecáu colos correutores gramaticales?",
                                      "MORFOLOGIK_RULE_AST");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count > 5 &&
          strcmp(ll_result_get(res, 0)->suggestions[5], "avezáu") == 0, "ast speller suggestion");
    ll_result_free(res);

    /* AsturianSRXSentenceTokenizerTest */
    const char *srx = "De secute, los hackers de Minix aportaron idegues y códigu al núcleu Linux, y "
                      "güey recibiera contribuciones de miles de programadores. Torvalds sigue "
                      "lliberando nueves versiones del núcleu.";
    size_t *st = NULL, *en = NULL, n = 0;
    CHECK(ll_srx_segment(g_ast->srx, srx, &st, &en, &n) == 0 && n == 2, "ast SRX sentences");
    free(st);
    free(en);

    CHECK(rule_matches("ast", "Un testu (ensin zarrar.", "UNPAIRED_BRACKETS", NULL, NULL) == 1,
          "ast unpaired brackets");
}

static void test_breton_pack(void) {
    CHECK(g_br != NULL, "breton language loaded");
    if (!g_br) return;

    /* BretonWordTokenizerTest (whitespace is not part of the raw tokens). */
    CHECK(TOKENS_ARE(g_br, "Test c'h", "Test", "c’h"), "br tokenizer c'h");
    CHECK(TOKENS_ARE(g_br, "Test c’h", "Test", "c’h"), "br tokenizer c’h");
    CHECK(TOKENS_ARE(g_br, "C'hwerc'h merc'h gwerc'h war c'hwerc'h marc'h kalloc'h", "C’hwerc’h",
                     "merc’h", "gwerc’h", "war", "c’hwerc’h", "marc’h", "kalloc’h"),
          "br tokenizer trigraphs");
    CHECK(TOKENS_ARE(g_br, "Test n’eo", "Test", "n’", "eo"), "br tokenizer n’eo");
    CHECK(TOKENS_ARE(g_br, "n'eo c\xCA\xBChoar 'ni'", "n’", "eo", "c’hoar", "'", "ni’"),
          "br tokenizer apostrophe variants");
    CHECK(TOKENS_ARE(g_br, "d'a@example.com n'http://example.com/x", "d’", "a@example.com", "n’",
                     "http://example.com/x"), "br tokenizer e-mail and URL");
    CHECK(TOKENS_ARE(g_br, "a\x01" "b n'", "a\x01" "b", "n’"), "br tokenizer keeps U+0001");
    ll_raw_token_vec toks;
    ll_tokenize(g_br, "Test n'eo", &toks);
    CHECK(toks.n == 3 && toks.items[1].start == 5 && toks.items[1].end == 7 &&
          toks.items[2].start == 7 && toks.items[2].end == 9, "br tokenizer source offsets");
    ll_raw_token_vec_free(&toks);

    /* BretonTagger retries without -mañ/-se/-hont. */
    ll_reading *plain = NULL, *suffixed = NULL;
    size_t np = 0, ns = 0;
    ll_breton_tag_word(g_br, "frazenn", &plain, &np);
    ll_breton_tag_word(g_br, "frazenn-MAÑ", &suffixed, &ns);
    CHECK(np >= 1 && plain[0].pos && ns == np && suffixed[0].pos &&
          strcmp(plain[0].pos, suffixed[0].pos) == 0 &&
          strcmp(suffixed[0].token, "frazenn-MAÑ") == 0, "br tagger suffix");
    ll_readings_free(plain, np);
    ll_readings_free(suffixed, ns);
    ll_breton_tag_word(g_br, "zzzz-mañ", &plain, &np);
    CHECK(np == 1 && !plain[0].pos, "br tagger unknown word");
    ll_readings_free(plain, np);

    /* BretonTest.testLanguage */
    CHECK(default_rules_are("br",
              "Lakait amañ ho testenn vrezhonek da vezañ gwiriet. Pe implijit an frazenn-mañ gant "
              "meur a fazioù yezhadurel enni.", "AR LIES"), "br demo text rules");

    /* MorfologikBretonSpellerRuleTest */
    static const char *const good[] = {
        "Penaos emañ kont ganit?", "C'hwerc'h merc'h gwerc'h war c'hwerc'h marc'h kalloc'h",
        "C’hwerc’h merc’h gwerc‘h war c‘hwerc‘h marc'h kalloc‘h", "Evel-just",
        "Barrek-tre eo LanguageTool", "LanguageTool!", ",", "123454", "a",
    };
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++)
        CHECK(rule_matches("br", good[i], "MORFOLOGIK_RULE_BR_FR", NULL, NULL) == 0, good[i]);
    size_t from = 0, to = 0;
    CHECK(rule_matches("br", "Evel-juste", "MORFOLOGIK_RULE_BR_FR", &from, &to) == 1 &&
          from == 5 && to == 10, "br speller checks hyphen parts");
    CHECK(rule_matches("br", "C’hreizhig-don", "MORFOLOGIK_RULE_BR_FR", &from, &to) == 1 &&
          from == 0 && to == 12, "br speller offsets, typographic apostrophe");
    CHECK(rule_matches("br", "C'hreizhig-don", "MORFOLOGIK_RULE_BR_FR", &from, &to) == 1 &&
          from == 0 && to == 10, "br speller offsets, ASCII apostrophe");
    CHECK(rule_matches("br", "aõh", "MORFOLOGIK_RULE_BR_FR", NULL, NULL) == 1, "br speller aõh");
    ll_speller *sp = NULL;
    int bad = -1;
    CHECK(ll_engine_get_speller(g_engine, "br", &sp) == LL_OK && sp, "br speller handle");
    if (sp) {
        CHECK(ll_speller_check(sp, "Evel-just", &bad) == LL_OK && bad == 0, "br speller hyphen ok");
        CHECK(ll_speller_check(sp, "Evel-juste", &bad) == LL_OK && bad == 1, "br speller hyphen bad");
    }

    /* TopoReplaceRuleTest */
    CHECK(rule_matches("br", "France a zo ur vro.", "BR_TOPO", &from, &to) == 1 && from == 0 &&
          to == 6, "br place name");
    CHECK(rule_matches("br", "France 3 a zo ur chadenn skinwel.", "BR_TOPO", NULL, NULL) == 0,
          "br France 3 exception");
    ll_result *res = check_rules_lang("br", "France a zo ur vro.", "BR_TOPO");
    CHECK(res && result_has_suggestion(res, "BR_TOPO", "Frañs") &&
          result_has_suggestion(res, "BR_TOPO", "bro-C’hall"), "br place name suggestions");
    ll_result_free(res);
}

/* Expected matches (and one suggestion) from LanguageTool's Catalan JUnit tests. */
static void test_catalan_pack(void) {
    static const struct {
        const char *lang, *rule, *text;
        size_t n;
        const char *suggestion;
    } cases[] = {
        {"ca", "UNPAIRED_BRACKETS", "«\"És així\" o no»", 0, NULL},
        {"ca", "UNPAIRED_BRACKETS", "És a 60º 50' 23\"", 0, NULL},
        {"ca", "UNPAIRED_BRACKETS", "Això és «important, oi que sí?", 1, NULL},
        {"ca", "UNPAIRED_BRACKETS", "(This is a test” sentence.", 2, NULL},
        {"ca", "CATALAN_WRONG_WORD_IN_CONTEXT", "Sota els palis.", 1, NULL},
        {"ca", "CATALAN_WRONG_WORD_IN_CONTEXT", "Els pal·lis.", 0, NULL},
        {"ca", "CA_CHECKCASE", "Em vaig entrevistar amb Da Vinci", 1, "da"},
        {"ca", "CA_CHECKCASE", "ESTAT D'ALARMA", 0, NULL},
        {"ca", "CA_COMPOUNDS", "Ryan-Air", 1, "Ryanair"},
        {"ca", "NOMS_OPERACIONS", "El procés de relligat dels llibres.", 1, "relligadura"},
        {"ca", "NOMS_OPERACIONS", "un llibre ben empaquetat", 0, NULL},
        {"ca", "CA_SIMPLE_REPLACE_BALEARIC", "El calcul del telefon.", 2, "càlcul"},
        {"ca", "CA_SIMPLE_REPLACE_SIMPLE", "El recader fa huelga.", 2, "L'ordinari"},
        {"ca", "CA_SIMPLE_REPLACE_VERBS", "pringava", 1, "es feia fotre"},
        {"ca", "CA_SIMPLE_REPLACE_VERBS", "Moldejant-les", 1, "Modelant-les"},
        {"ca", "PRONOMS_FEBLES_DUPLICATS", "N'ha d'haver-hi", 1, "N'hi ha d'haver"},
        {"ca", "PRONOMS_FEBLES_DUPLICATS", "N'hi ha d'haver.", 0, NULL},
        {"ca", "MORFOLOGIK_RULE_CA_ES", "Volem acostarlosi.", 1, "acostar-los-hi"},
        {"ca", "MORFOLOGIK_RULE_CA_ES", "tenvio", 1, "t'envio"},
        {"ca", "MORFOLOGIK_RULE_CA_ES", "S'HI HAVIEN INSTAĿLAT.", 0, NULL},
        {"ca-ES-valencia", "CA_SIMPLE_REPLACE_DNV", "acevéssiu", 1, "encebéssiu"},
        {"ca-ES-valencia", "CA_SIMPLE_REPLACE_DNV_SECONDARY", "S'ha dispost a fer-ho.", 1, "disposat"},
        /* All rules: overlapping matches are cleaned up. */
        {"ca", NULL, "prosper", 1, NULL},
        {"ca", NULL, "Johann Sebastian Bach, cantata BWV 126", 0, NULL},
        {"ca-ES-valencia", NULL, "Estes forquilles, aquests ganivets.", 1, "estos"},
        {"ca-ES-valencia", NULL, "Com no te vaig a estimar?", 1, "vols que no t'estime"},
        {"ca-ES-valencia", NULL, "Cal usar mètodes d'anàlisi adequats.", 0, NULL},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ll_result *res = NULL;
        if (cases[i].rule) res = check_rules_lang(cases[i].lang, cases[i].text, cases[i].rule);
        else ll_check(g_engine, cases[i].lang, cases[i].text, NULL, &res);
        CHECK(res && ll_result_count(res) == cases[i].n &&
              (!cases[i].suggestion || result_has_suggestion(res, "", cases[i].suggestion)),
              cases[i].text);
        ll_result_free(res);
    }

    /* A token whose text is shorter than its source must not hide an e-mail after it. */
    ll_analysis *mail = NULL;
    size_t n_tokens = 0;
    int joined = 0;
    CHECK(ll_analyze(g_engine, "ca", "La sol•licitud: prova@example.com.", &mail) == LL_OK, "analyze e-mail");
    ll_analysis_token_count(mail, &n_tokens);
    for (size_t i = 0; i < n_tokens; i++) {
        ll_analysis_token tok = LL_ANALYSIS_TOKEN_INIT;
        if (ll_analysis_token_get(mail, i, &tok) == LL_OK && strcmp(tok.text, "prova@example.com") == 0) joined = 1;
    }
    CHECK(joined, "e-mail after a rewritten token");
    ll_analysis_free(mail);

    static const struct { const char *text; int n; } split[] = {
        {"Vés-te'n. A mi em feia estrany.", 2}, {"A l'atenció d'À. Comes.", 1}, {"Té un trau al cap. Cal portar-lo.", 2},
        {"Vegeu el cap. IX del llibre.", 1}, {"L'acte serà a les 15.30 h. de la vesprada.", 1},
    };
    for (size_t i = 0; i < sizeof(split) / sizeof(split[0]); i++) {
        ll_analysis *a = NULL;
        size_t got = 0;
        CHECK(ll_analyze(g_engine, "ca", split[i].text, &a) == LL_OK && a &&
              ll_analysis_sentence_count(a, &got) == LL_OK && got == (size_t)split[i].n, split[i].text);
        ll_analysis_free(a);
    }
}

/* Expected matches (and one suggestion) from LanguageTool's German JUnit tests. */
static void test_german_pack(void) {
    static const struct {
        const char *lang, *rule, *text;
        size_t n;
        const char *suggestion;
    } cases[] = {
        {"de-DE", "DE_AGREEMENT", "Es sind die Haus.", 1, "das Haus"},
        {"de-DE", "DE_AGREEMENT", "Das Haus meines Vaters.", 0, NULL},
        {"de-DE", "DE_AGREEMENT", "Eine Gebäude in der Innenstadt.", 1, "Ein Gebäude"},
        {"de-CH", "DE_AGREEMENT", "Das Strassen ist nass.", 1, "Die Strasse"},
        {"de-DE", "DE_CASE", "Das laufen fällt mir leicht.", 1, "Laufen"},
        {"de-DE", "DE_CASE", "Das Laufen fällt mir leicht.", 0, NULL},
        {"de-DE", "DE_VERBAGREEMENT", "Du bist in dem Moment angekommen, als ich gegangen bin.", 0, NULL},
        {"de-DE", "DE_VERBAGREEMENT", "Ich bist gestern da.", 1, "Ich bin"},
        {"de-DE", "DE_SUBJECT_VERB_AGREEMENT", "Die Katzen ist schön.", 1, "sind"},
        {"de-DE", "DE_SUBJECT_VERB_AGREEMENT", "Die Katzen sind schön.", 0, NULL},
        {"de-DE", "COMMA_BEHIND_RELATIVE_CLAUSE",
         "Das Auto, das am Straßenrand steht parkt im Halteverbot.", 1, NULL},
        {"de-DE", "COMMA_IN_FRONT_RELATIVE_CLAUSE",
         "Das Auto das am Straßenrand steht, parkt im Halteverbot.", 1, NULL},
        {"de-DE", "OLD_SPELLING_RULE", "Ich glaube daß es regnet.", 1, "dass"},
        {"de-DE", "DE_WIEDER_VS_WIDER", "Das spiegelt die Situation wieder.", 1, "wider"},
        {"de-DE", "DE_WORD_COHERENCY", "Ein Delphin. Noch ein Delfin.", 1, "Delphin"},
        {"de-DE", "DE_COMPOUND_COHERENCY", "Der Jugendfoto. Das Jugend-Foto.", 1, "Jugendfoto"},
        {"de-DE", "GERMAN_WORD_REPEAT_RULE", "Das ist ein ein Test.", 1, "ein"},
        {"de-DE", "EINHEITEN_METRISCH", "Das sind 10 Meilen.", 1, "10 Meilen (ca. 16 km)"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ll_result *res = check_rules_lang(cases[i].lang, cases[i].text, cases[i].rule);
        CHECK(res && ll_result_count(res) == cases[i].n &&
              (!cases[i].suggestion || result_has_suggestion(res, "", cases[i].suggestion)),
              cases[i].text);
        ll_result_free(res);
    }

    /* A long part after a colon is reported from the start of the sentence. */
    char words[41 * 5 + 1] = "", text[300];
    for (int i = 0; i < 41; i++) strcat(words, " eins");
    size_t from = 1, to = 0;
    snprintf(text, sizeof(text), "Ich zähle:%s.", words);
    CHECK(rule_matches("de-DE", text, "TOO_LONG_SENTENCE_DE", &from, &to) == 1 && from == 0 &&
          to == strlen(text), "long sentence after a colon");
    /* The first word after a line break counts. */
    snprintf(text, sizeof(text), "Ich zähle\n%s.", words + 1);
    CHECK(rule_matches("de-DE", text, "TOO_LONG_SENTENCE_DE", &from, &to) == 1 && from == 0,
          "long sentence after a line break");

    /* The speller needs libhunspell. */
    ll_language *de = NULL;
    for (size_t i = 0; i < g_engine->n_langs; i++)
        if (strcmp(g_engine->langs[i].code, "de-DE") == 0) de = &g_engine->langs[i];
    CHECK(de != NULL, "German loaded");
    if (!de || !de->hunspell) return;
    CHECK(rule_matches("de-DE", "Das ist die Donaudampfschifffahrt.", "GERMAN_SPELLER_RULE", NULL, NULL) == 0,
          "de compound accepted");
    ll_result *res = check_rules_lang("de-DE", "Der Schiffahrtskapitän.", "GERMAN_SPELLER_RULE");
    CHECK(res && ll_result_count(res) == 1 && result_has_suggestion(res, "", "Schifffahrtskapitän"),
          "de speller suggestion");
    ll_result_free(res);
    CHECK(rule_matches("de-DE", "Die Strasse.", "GERMAN_SPELLER_RULE", NULL, NULL) == 1, "de-DE Strasse");
    CHECK(rule_matches("de-CH", "Die Strasse.", "SWISS_GERMAN_SPELLER_RULE", NULL, NULL) == 0, "de-CH Strasse");
}

/* Truncated or damaged CFSA v1 dictionaries must never read out of bounds. */
static void test_portuguese_pack(void) {
    ll_language *pt = NULL;
    for (size_t i = 0; i < g_engine->n_langs; i++)
        if (strcmp(g_engine->langs[i].code, "pt-BR") == 0) pt = &g_engine->langs[i];
    CHECK(pt != NULL, "Brazilian Portuguese loaded");
    if (!pt) return;

    /* PortugueseWordTokenizerTest */
    CHECK(TOKENS_ARE(pt, "Agora isto é- realmente!- um teste.", "Agora", "isto", "é", "-",
                     "realmente", "!", "-", "um", "teste", "."), "pt tokenizer final hyphen");
    CHECK(TOKENS_ARE(pt, "Montemor-o-Novo húngaro-americano", "Montemor-o-Novo", "húngaro", "-",
                     "americano"), "pt tokenizer hyphens");
    CHECK(TOKENS_ARE(pt, "dir-lhe-ia dê-mo", "dir-lhe-ia", "dê", "-", "mo"), "pt tokenizer clitics");
    CHECK(TOKENS_ARE(pt, "R$45,00 50%OFF 666@50 §1º", "R$", "45,00", "50%", "OFF", "666", "@50",
                     "§", "1º"), "pt tokenizer symbols");
    CHECK(TOKENS_ARE(pt, "38 000 000,00", "38 000 000,00"), "pt tokenizer thousands");
    CHECK(TOKENS_ARE(pt, "10x10mm 10×10mm", "10x10mm", "10", "×", "10mm"), "pt tokenizer units");

    /* PortugueseTest.testLanguage */
    CHECK(default_rules_are("pt-BR",
              "Cole aqui seu texto...ou verifique esta texto, afim de revelar alguns dos dos "
              "problemas que o LanguageTool consegue detectar.",
              "SPACE_AFTER_PUNCTUATION GENERAL_GENDER_AGREEMENT_ERRORS AFIM_DE "
              "PORTUGUESE_WORD_REPEAT_RULE"), "pt demo text rules");

    /* Expected matches (and first suggestion) from LanguageTool's JUnit tests. */
    static const struct {
        const char *lang, *rule, *text;
        size_t n;
        const char *suggestion;
    } cases[] = {
#define SP "MORFOLOGIK_RULE_PT_BR"
        {"pt-BR", SP, "Covid-19, COVID-19", 0, NULL},
        {"pt-BR", SP, "A familia.", 1, "família"},
        {"pt-BR", SP, "amarlhe", 1, "amar-lhe"},
        {"pt-BR", SP, "facto", 1, "fato"},
        {"pt-PT", "MORFOLOGIK_RULE_PT_PT", "fato", 0, NULL},
        {"pt-BR", SP, "detetariam", 1, "detectariam"},
        {"pt-PT", "MORFOLOGIK_RULE_PT_PT", "detectariam", 1, "detetariam"},
        {"pt-MZ", "MORFOLOGIK_RULE_PT_MZ", "direção", 1, "direcção"},
        {"pt-MZ", "MORFOLOGIK_RULE_PT_MZ", "direcção", 0, NULL},
        {"pt-BR", SP, "amámos", 1, "amamos"},
        {"pt-BR", SP, "pingüim", 1, "pinguim"},
        {"pt-BR", SP, "retratozinho finaizitos funereamente", 0, NULL},
        {"pt-BR", SP, "professor(es) J&F 0xdeadbeef 31h40min 3d6 §1º-A", 0, NULL},
        {"pt-BR", SP, "Rhythm and Blues, BIG BANDS", 0, NULL},
        {"pt-BR", SP, "0xQ34", 1, NULL},
        {"pt-BR", SP, "quizese", 1, "quisesse"},
        {"pt-BR", "UPPERCASE_SENTENCE_START", "— esta, com travessão, é nova!", 1, "Esta"},
        {"pt-BR", "UPPERCASE_SENTENCE_START", "— Esta, com travessão (M), é nova!", 0, NULL},
        {"pt-BR", "PORTUGUESE_WORD_REPEAT_BEGINNING_RULE",
         "Este exemplo está correto. Este segundo também. Este terceiro exemplo não.", 1, NULL},
        {"pt-BR", "PORTUGUESE_WORD_REPEAT_RULE", "Logo logo vamos. blá blá. Aaptos aaptos", 0, NULL},
        {"pt-BR", "PORTUGUESE_WORD_REPEAT_RULE", "Este é é um teste.", 1, "é"},
        {"pt-BR", "PT_COMPOUNDS_POST_REFORM", "super-herói", 0, NULL},
        {"pt-BR", "PT_COMPOUNDS_POST_REFORM", "ultra-realismo", 1, "ultrarrealismo"},
        {"pt-BR", "PT_COMPOUNDS_POST_REFORM", "Grã Bretanha", 1, "Grã-Bretanha"},
        {"pt-MZ", "PT_COMPOUNDS_PRE_REFORM", "Um ultra som.", 1, "ultra-som"},
        {"pt-BR", "PT_COLOUR_HYPHENATION", "azul claro", 1, "azul-claro"},
        {"pt-PT", "PT_POSAO_DASH_RULE", "ab—reação", 1, NULL},
        {"pt-MZ", "PT_PREAO_DASH_RULE", "abaixa—língua", 1, NULL},
        {"pt-BR", "PT_BR_SIMPLE_REPLACE", "Vou de autocarro.", 1, "ônibus"},
        {"pt-BR", "PT_BR_SIMPLE_REPLACE", "Jerónimo Soares", 0, NULL},
        {"pt-BR", "PT_SIMPLE_REPLACE_ORTHOGRAPHY", "Ja volto.", 1, "Já"},
        {"pt-BR", "PT_SIMPLE_REPLACE_ORTHOGRAPHY", "Disse-me sotto voce.", 0, NULL},
        {"pt-BR", "PT_CLICHE_REPLACE", "Teste. A todo o vapor!", 1, "O mais rápido possível"},
        {"pt-BR", "DIACRITICS", "Carrinho de bebe.", 1, "bebê"},
        {"pt-PT", "DIACRITICS", "Carrinho de bebe.", 1, "bebé"},
        {"pt-BR", "UNIDADES_METRICAS", "Isto tem 5'6\" de altura.", 1, " 5'6\" (1,68 m)"},
        {"pt-BR", "UNIDADES_METRICAS", "Sendo a latitude 8º32'00\" e a longitude 39º22'49\".", 0,
         NULL},
        {"pt-BR", "UNIDADES_METRICAS", "Com altura de 4,8 mm × 5,2 cm (2,5 cm²).", 0, NULL},
        {"pt-BR", "PT_WORD_COHERENCY", "Foi um período duradouro. Tão marcante e duradoiro.", 1,
         "duradouro"},
        {"pt-BR", "PORTUGUESE_WRONG_WORD_IN_CONTEXT", "O acidente infringiu grandes danos.", 1,
         "infligiu"},
#undef SP
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ll_result *res = check_rules_lang(cases[i].lang, cases[i].text, cases[i].rule);
        CHECK(res && ll_result_count(res) == cases[i].n &&
              (!cases[i].suggestion || result_has_suggestion(res, "", cases[i].suggestion)),
              cases[i].text);
        ll_result_free(res);
    }

    /* PortugueseAccentuationCheckRule is off by default. */
    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *rules[1] = {"ACCENTUATION_CHECK_PT"};
    opts.rules = rules;
    opts.rule_count = 1;
    ll_result *res = NULL;
    CHECK(ll_check(g_engine, "pt-BR", "Uma historia de amor.", &opts, &res) == LL_OK &&
          ll_result_count(res) == 0, "pt accentuation rule off by default");
    ll_result_free(res);
    res = NULL;
    opts.include_disabled = 1;
    CHECK(ll_check(g_engine, "pt-BR", "Uma historia de amor.", &opts, &res) == LL_OK &&
          ll_result_count(res) == 1 &&
          result_has_suggestion(res, "ACCENTUATION_CHECK_PT", "história"), "pt accentuation rule");
    ll_result_free(res);
    /* The specific id of a word list match has no priority of its own, so the later rule wins. */
    ll_check_options_init(&opts);
    res = NULL;
    CHECK(ll_check(g_engine, "pt-PT", "O ultra-som mostrou tudo. ", &opts, &res) == LL_OK, "check ultra-som");
    CHECK(res && ll_result_count(res) == 1 &&
              strncmp(ll_result_get(res, 0)->rule_id, "AO90_COMPOUNDS_GENERIC_PREFIX", 29) == 0,
          "pt-PT priority of a specific rule id");
    ll_result_free(res);
}

/* Differences with LanguageTool found by comparing the examples of the rules. */
static void test_languagetool_parity(void) {
    static const struct {
        const char *lang, *text, *rule; /* rule: base id of the only match, or NULL for none */
    } cases[] = {
        /* Paragraphs without a final stop. */
        {"fr", "Une image de marque\n\nIl a des yeux bleus.", NULL},
        /* A tag of "" is still a tag. */
        {"fr", "Le roi Louis VI est mort.", NULL},
        /* "ß" is not "ss" */
        {"de-DE", "Ich weiß, dass er lahm ist.", NULL},
        {"de-DE", "Nachdem das Gesetz das House of Commons passiert hatte, ging er.", NULL},
        /* Accepted phrases of spelling_global.txt. */
        {"br", "Ur film gant Jacques Tati.", NULL},
        {"br", "Ur film gant Tati.", "MORFOLOGIK_RULE_BR_FR"},
        {"gl", "Uso Firefox en Windows.", NULL},
        {"da", "Jeg bruger Firefox og Windows.", NULL},
        /* is_goal_specific */
        {"pt-BR", "São pressupostos diferentes.", NULL},
        /* The order of rules with the same priority. */
        {"pt-PT", "Existe uma linha de gol a dez passos.", "PT_PT_SIMPLE_REPLACE_GOL"},
        /* The longest match, in characters. */
        {"pt-PT", "… assumirem um aposição …", "GENERAL_GENDER_AGREEMENT_ERRORS"},
        /* Hyphenated words with correct parts are correct suggestions. */
        {"en", "The windows are set with multicolored stained glass.", "EN_COMPOUNDS_STAINED_GLASS"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ll_result *res = NULL;
        int ok = ll_check(g_engine, cases[i].lang, cases[i].text, NULL, &res) == LL_OK && res &&
                 ll_result_count(res) == (cases[i].rule ? 1 : 0);
        if (ok && cases[i].rule)
            ok = strncmp(ll_result_get(res, 0)->rule_id, cases[i].rule, strlen(cases[i].rule)) == 0;
        CHECK(ok, cases[i].text);
        for (size_t k = 0; !ok && res && k < ll_result_count(res); k++)
            fprintf(stderr, "  %s\n", ll_result_get(res, k)->rule_id);
        ll_result_free(res);
    }
    ll_result *res = NULL;
    CHECK(ll_check(g_engine, "pt-BR", "Eu fui de autocarro.", NULL, &res) == LL_OK && res && ll_result_count(res) == 1 &&
              !strchr(ll_result_get(res, 0)->message, '<'),
          "no tags in messages");
    ll_result_free(res);
}

static void test_cfsa_corruption(void) {
    char path[1024], tmpl[] = "/tmp/ll-cfsa-XXXXXX", err[256];
    if (!g_ast) return;
    snprintf(path, sizeof(path), "%s/asturian.dict", g_ast->data_dir);
    char *data = NULL;
    size_t len = 0;
    CHECK(ll_read_file(path, &data, &len, err, sizeof(err)) == 0 && len > 4096, "read CFSA dict");
    int fd = mkstemp(tmpl);
    CHECK(fd >= 0, "cfsa mkstemp");
    if (!data || fd < 0) {
        free(data);
        return;
    }
    close(fd);
    static const size_t sizes[] = {8, 39, 40, 41, 44, 60, 1000, 4096};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        FILE *f = fopen(tmpl, "wb");
        if (!f) break;
        fwrite(data, 1, sizes[i], f);
        fclose(f);
        ll_fsa fsa;
        int rc = ll_fsa_load(tmpl, &fsa, err, sizeof(err));
        CHECK(sizes[i] > 40 || rc != 0, "truncated CFSA header rejected");
        if (rc != 0) continue;
        ll_bytes_vec v;
        if (ll_fsa_lookup_encoded_sep(&fsa, "pallabres", '+', &v) == 0) ll_bytes_vec_free(&v);
        ll_fsa_free(&fsa);
    }
    unlink(tmpl);
    free(data);
}

static void test_french_pack(void) {
    CHECK(g_fr != NULL, "french language loaded");
    if (!g_fr) return;

    /* FrenchWordTokenizer: elision, typographic apostrophes, hyphenated words. */
    ll_raw_token_vec toks = {0};
    ll_tokenize(g_fr, "L'étudiant a vingt-deux ans.", &toks);
    CHECK(toks.n == 6, "fr tokenizer simple sentence count");
    if (toks.n == 6) {
        CHECK(strcmp(toks.items[0].text, "L'") == 0 &&
              strcmp(toks.items[1].text, "étudiant") == 0 &&
              strcmp(toks.items[3].text, "vingt-deux") == 0 &&
              strcmp(toks.items[5].text, ".") == 0,
              "fr tokenizer simple sentence tokens");
    }
    ll_raw_token_vec_free(&toks);
    ll_tokenize(g_fr, "Il a dit : « C’est l’été ! »", &toks);
    CHECK(toks.n == 11, "fr tokenizer typographic apostrophe count");
    if (toks.n == 11) {
        CHECK(strcmp(toks.items[5].text, "C’") == 0 &&
              strcmp(toks.items[6].text, "est") == 0 &&
              strcmp(toks.items[7].text, "l’") == 0 &&
              strcmp(toks.items[8].text, "été") == 0,
              "fr tokenizer typographic apostrophe tokens");
    }
    ll_raw_token_vec_free(&toks);

    /* FrenchTagger: dictionary readings, lemmas and POS tags. */
    ll_reading *rs = NULL;
    size_t nr = 0;
    ll_tagger_tag_word(&g_fr->tagger, "mangeaient", &rs, &nr);
    int found_manger = 0;
    for (size_t i = 0; i < nr; i++)
        if (rs[i].lemma && strcmp(rs[i].lemma, "manger") == 0 &&
            rs[i].pos && strcmp(rs[i].pos, "V ind impa 3 p") == 0)
            found_manger = 1;
    CHECK(found_manger, "fr tagger mangeaient");
    ll_readings_free(rs, nr);
    rs = NULL;
    nr = 0;
    ll_tagger_tag_word(&g_fr->tagger, "été", &rs, &nr);
    int found_ete_noun = 0, found_ete_verb = 0;
    for (size_t i = 0; i < nr; i++) {
        if (rs[i].pos && strcmp(rs[i].pos, "N m s") == 0) found_ete_noun = 1;
        if (rs[i].lemma && strcmp(rs[i].lemma, "être") == 0 &&
            rs[i].pos && strcmp(rs[i].pos, "V etre ppa e sp") == 0)
            found_ete_verb = 1;
    }
    CHECK(found_ete_noun && found_ete_verb, "fr tagger été readings");
    ll_readings_free(rs, nr);
    rs = NULL;
    nr = 0;
    ll_tagger_tag_word(&g_fr->tagger, "chevaux", &rs, &nr);
    int found_cheval = 0;
    for (size_t i = 0; i < nr; i++)
        if (rs[i].lemma && strcmp(rs[i].lemma, "cheval") == 0 &&
            rs[i].pos && strcmp(rs[i].pos, "N m p") == 0)
            found_cheval = 1;
    CHECK(found_cheval, "fr tagger chevaux");
    ll_readings_free(rs, nr);

    /* Grammar rules, filters, raw_pos and large literal regex fallbacks. */
    ll_result *res = check_rules_lang("fr", "Il pas président.", "PRONSUJ_NONVERBE[60]");
    CHECK(res && ll_result_count(res) == 1, "fr PRONSUJ_NONVERBE match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 3 && m->to == 6 && m->suggestion_count == 2 &&
              strcmp(m->suggestions[0], "N'a") == 0 &&
              strcmp(m->suggestions[1], "N'est") == 0,
              "fr PRONSUJ_NONVERBE capitalization suggestions");
    }
    ll_result_free(res);

    res = check_rules_lang("fr", "Cela ce passe sous la table.", "CE_SE[11]");
    CHECK(res && ll_result_count(res) == 1 &&
          ll_result_get(res, 0)->from == 5 && ll_result_get(res, 0)->to == 7 &&
          result_has_suggestion(res, "CE_SE[11]", "se"),
          "fr CE_SE raw_pos antipattern");
    ll_result_free(res);

    res = check_rules_lang("fr", "Il le fait poursoi.", "MOTS_COLLES_OU_SEPARES[30]");
    CHECK(res && ll_result_count(res) == 1 &&
          result_has_suggestion(res, "MOTS_COLLES_OU_SEPARES", "pour soi"),
          "fr MOTS_COLLES_OU_SEPARES PARA_END token");
    ll_result_free(res);

    res = check_rules_lang("fr", "Pour l'étudiant ou étudiante.", "ECRITURE_INCLUSIVE[1]");
    CHECK(res && ll_result_count(res) == 1 &&
          result_has_suggestion(res, "ECRITURE_INCLUSIVE", "étudiante ou étudiant") &&
          result_has_suggestion(res, "ECRITURE_INCLUSIVE", "étudiant·e"),
          "fr ECRITURE_INCLUSIVE suggestions");
    ll_result_free(res);

    res = check_rules_lang("fr", "Il a été mis au banc de la société.", "BANC_BAN[1]");
    CHECK(res && ll_result_count(res) == 1 &&
          result_has_suggestion(res, "BANC_BAN", "ban"),
          "fr BANC_BAN Unicode word boundaries");
    ll_result_free(res);

    res = check_rules_lang("fr", "Lève la main gauche.", "XXieme[2]");
    CHECK(res && ll_result_count(res) == 0, "fr XXieme negative example");
    ll_result_free(res);
    res = check_rules_lang("fr", "Un écrivain du XIXè siècle", "XXieme[1]");
    CHECK(res && ll_result_count(res) == 1 &&
          result_has_suggestion(res, "XXieme", "XIXᵉ"),
          "fr XXieme positive example");
    ll_result_free(res);

    res = check_rules_lang("fr", "Mais alors comparons la à une autre voiture.", "LA_LA_IMP");
    CHECK(res && ll_result_count(res) == 1 &&
          result_has_suggestion(res, "LA_LA_IMP", "comparons-la") &&
          result_has_suggestion(res, "LA_LA_IMP", "comparons là"),
          "fr LA_LA_IMP bracket-dot exception regex");
    ll_result_free(res);

    res = check_rules_lang("fr", "Il fait frais.", "FAIRE_PLUS_NOM_INCORRECT");
    CHECK(res && ll_result_count(res) == 0, "fr FAIRE_PLUS_NOM_INCORRECT whitespace exception");
    ll_result_free(res);

    res = check_rules_lang("fr", "Vous rencontrerez et parlerez à la directrice.",
                           "TRANSITIF_ET_INTRANSITIF[1]");
    CHECK(res && ll_result_count(res) == 1 &&
          result_has_suggestion(res, "TRANSITIF_ET_INTRANSITIF",
                                "rencontrerez la directrice et lui parlerez"),
          "fr TRANSITIF_ET_INTRANSITIF large literal regex");
    ll_result_free(res);

    /* French speller (Morfologik French dictionary) and rule. */
    res = check_rules_lang("fr", "Bonjour, je suis etudiant.", "FR_SPELLING_RULE");
    CHECK(res && ll_result_count(res) == 1 &&
          result_has_suggestion(res, "FR_SPELLING_RULE", "étudiant"),
          "fr spelling rule etudiant suggestion");
    ll_result_free(res);
    ll_rule_info ri = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(g_engine, "fr", "FR_SPELLING_RULE", &ri) == LL_OK &&
          ri.is_spelling && strcmp(ri.category_id, "TYPOS") == 0 &&
          strcmp(ri.category_name, "Faute de frappe possible") == 0,
          "fr spelling rule metadata");
    ll_speller *sp = NULL;
    CHECK(ll_engine_get_speller(g_engine, "fr", &sp) == LL_OK && sp != NULL,
          "fr speller handle");
    if (sp) {
        int misspelled = 0;
        CHECK(ll_speller_check(sp, "étudiant", &misspelled) == LL_OK && misspelled == 0,
              "fr speller accepts étudiant");
        CHECK(ll_speller_check(sp, "etudiant", &misspelled) == LL_OK && misspelled == 1,
              "fr speller flags etudiant");
        char **sug = NULL;
        size_t nsug = 0;
        CHECK(ll_speller_suggest(sp, "etudiant", 5, &sug, &nsug) == LL_OK && nsug > 0,
              "fr speller suggestions etudiant");
        int has_etudiant = 0;
        for (size_t i = 0; i < nsug; i++)
            if (sug[i] && strcmp(sug[i], "étudiant") == 0) has_etudiant = 1;
        CHECK(has_etudiant, "fr speller suggestion contains étudiant");
        ll_suggestions_free(sug, nsug);
    }
}

static void test_spanish_spelling(void) {
    ll_result *res = check_rules("ortograficos", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1, "es spelling ortograficos match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(strcmp(m->rule_id, "MORFOLOGIK_RULE_ES") == 0, "es spelling rule id");
        CHECK(strcmp(m->category_id, "TYPOS") == 0, "es spelling category");
        CHECK(strcmp(m->type, "misspelling") == 0, "es spelling type");
        CHECK(m->from == 0 && m->to == 12, "es spelling offsets");
        CHECK(m->suggestion_count > 0 && strcmp(m->suggestions[0], "ortográficos") == 0,
              "es spelling first suggestion");
    }
    ll_result_free(res);

    res = check_rules("Del libro de los cinco anillos", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 0, "es spelling ignore tagged words");
    ll_result_free(res);

    res = check_rules("hicistes", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 2 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "hiciste") == 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[1], "hicisteis") == 0,
          "es spelling hicistes suggestions");
    ll_result_free(res);

    res = check_rules("esque", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count > 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "es que") == 0,
          "es spelling run-on esque");
    ll_result_free(res);

    res = check_rules("medices algo", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count > 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Me dices") == 0,
          "es spelling run-on sentence-start medices");
    ll_result_free(res);

    res = check_rules("DECANTACION.", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 0 &&
          ll_result_get(res, 0)->to == 11 && ll_result_get(res, 0)->suggestion_count > 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "DECANTACIÓN") == 0,
          "es spelling uppercase case conversion");
    ll_result_free(res);

    res = check_rules("Martin", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 14 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Martín") == 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[13], "Martini") == 0,
          "es spelling Martin suggestions");
    ll_result_free(res);

    res = check_rules("aquél", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1, "es spelling prohibited word match");
    ll_result_free(res);
    CHECK(ll_speller_is_misspelled(g_lang->speller, "aquél") == 0,
          "es speller isMisspelled ignores prohibit list");

    res = check_rules("inbound", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 0, "es spelling ignore.txt accepted in rule");
    ll_result_free(res);
    CHECK(ll_speller_is_misspelled(g_lang->speller, "inbound") == 1,
          "es speller isMisspelled ignores ignore.txt");

    res = check_rules("Verifactu", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 0, "es spelling plain dictionary Verifactu");
    ll_result_free(res);

    res = check_rules("languagetool", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count > 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "LanguageTool") == 0,
          "es spelling LanguageTool top suggestion");
    ll_result_free(res);

    res = check_rules("publicación", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count > 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "publicación") == 0,
          "es spelling combining diacritics");
    ll_result_free(res);

    res = check_rules("l'Alacantí, l’Alacantí", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 0, "es spelling multiword apostrophe chunker");
    ll_result_free(res);

    res = check_rules("Veíanse", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 2 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Véanse") == 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[1], "Veían se") == 0,
          "es spelling Veíanse run-on");
    ll_result_free(res);

    res = check_rules("El munipe", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count > 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "muni pe") == 0,
          "es spelling munipe run-on");
    ll_result_free(res);
    res = check_rules("El munipa", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 0, "es spelling munipa ignored");
    ll_result_free(res);

    res = check_rules("https://example.com/foo", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 0, "es spelling URL ignored");
    ll_result_free(res);
    res = check_rules("foo@example.com", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 0, "es spelling email ignored");
    ll_result_free(res);

    res = check_rules("Windows10", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count > 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Windows 10") == 0,
          "es spelling split digits");
    ll_result_free(res);
    res = check_rules("BretañaItinerante", "MORFOLOGIK_RULE_ES");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count > 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Bretaña Itinerante") == 0,
          "es spelling split camel case");
    ll_result_free(res);
}

static void test_english_spelling(void) {
    ll_result *res = check_rules_en("This sentenc contains a spelling mistake.", "MORFOLOGIK_RULE_EN_US");
    CHECK(res && ll_result_count(res) == 1, "en spelling sentenc match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(strcmp(m->rule_id, "MORFOLOGIK_RULE_EN_US") == 0, "en spelling rule id");
        CHECK(m->from == 5 && m->to == 12, "en spelling sentenc offsets");
        CHECK(m->suggestion_count > 0 && strcmp(m->suggestions[0], "sentence") == 0,
              "en spelling sentenc suggestion");
    }
    ll_result_free(res);

    static const char *const first_cases[][2] = {
        {"teh", "the"}, {"seperate", "separate"}, {"recieve", "receive"},
        {"definately", "definitely"}, {"acommodation", "accommodation"},
        {"alot", "a lot"}, {"ur", "your"}, {"colour", "color"},
        {"parple-people-eater", "purple-people-eater"}, {"well-knwon", "well-known"},
        {"languagetool", "LanguageTool"}
    };
    for (size_t i = 0; i < sizeof(first_cases) / sizeof(first_cases[0]); i++) {
        res = check_rules_en(first_cases[i][0], "MORFOLOGIK_RULE_EN_US");
        CHECK(res && ll_result_count(res) == 1, "en spelling single match");
        if (res && ll_result_count(res) == 1) {
            const ll_match *m = ll_result_get(res, 0);
            CHECK(m->suggestion_count > 0 &&
                  strcmp(m->suggestions[0], first_cases[i][1]) == 0,
                  "en spelling first suggestion");
        }
        ll_result_free(res);
    }

    res = check_rules_en("You couldn't; he didn't; it doesn't; they aren't; I hadn't; etc.",
                         "MORFOLOGIK_RULE_EN_US");
    CHECK(res && ll_result_count(res) == 0, "en spelling contractions accepted");
    ll_result_free(res);
    res = check_rules_en("test@example.com", "MORFOLOGIK_RULE_EN_US");
    CHECK(res && ll_result_count(res) == 0, "en spelling email ignored");
    ll_result_free(res);
    res = check_rules_en("Qur'an", "MORFOLOGIK_RULE_EN_US");
    CHECK(res && ll_result_count(res) == 0, "en spelling ignore/apostrophe word");
    ll_result_free(res);

    res = check_rules_en("cemetary", "MORFOLOGIK_RULE_EN_US");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "cemetery") == 0,
          "en spelling only suggestions cemetary");
    ll_result_free(res);

    res = check_rules_en("colour", "MORFOLOGIK_RULE_EN_US");
    CHECK(res && ll_result_count(res) == 1 &&
          strstr(ll_result_get(res, 0)->message, "is British English") != NULL &&
          ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "color") == 0,
          "en spelling British English variant message");
    ll_result_free(res);

    res = check_rules_en("He teached us.", "MORFOLOGIK_RULE_EN_US");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count > 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "taught") == 0,
          "en spelling irregular form suggestion");
    ll_result_free(res);

    res = check_rules_en("But than kyou for the feedback", "MORFOLOGIK_RULE_EN_US");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 4 &&
          ll_result_get(res, 0)->to == 13 && ll_result_get(res, 0)->suggestion_count > 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "thank you") == 0,
          "en spelling wrong split suggestion");
    ll_result_free(res);
}

static void test_english_pack(void) {
    CHECK(g_en != NULL, "english language loaded");
    if (!g_en) return;

    ll_raw_token_vec toks = {0};
    ll_tokenize(g_en, "I don't know.", &toks);
    CHECK(toks.n == 5, "en tokenize contraction count");
    if (toks.n == 5) {
        CHECK(strcmp(toks.items[1].text, "do") == 0 && strcmp(toks.items[2].text, "n't") == 0,
              "en tokenize contraction split");
    }
    ll_raw_token_vec_free(&toks);

    ll_reading *rs = NULL;
    size_t nr = 0;
    ll_tagger_tag_word(&g_en->tagger, "private", &rs, &nr);
    int has_jj = 0, has_nn = 0;
    for (size_t i = 0; i < nr; i++) {
        if (rs[i].pos && strcmp(rs[i].pos, "JJ") == 0) has_jj = 1;
        if (rs[i].pos && strcmp(rs[i].pos, "NN") == 0) has_nn = 1;
    }
    CHECK(has_jj && has_nn, "en tagger private JJ/NN readings");
    ll_readings_free(rs, nr);

    CHECK(ll_speller_is_misspelled(g_en->speller, "hello") == 0, "en speller hello");
    CHECK(ll_speller_is_misspelled(g_en->speller, "helo") == 1, "en speller helo misspelled");

    ll_result *res = check_rules_en("He don't like fish.", "HE_VERB_AGR[1]");
    CHECK(res && ll_result_count(res) == 1, "en HE_VERB_AGR match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(strcmp(m->rule_id, "HE_VERB_AGR[1]") == 0, "en HE_VERB_AGR rule id");
        CHECK(m->from == 3 && m->to == 5, "en HE_VERB_AGR offsets");
        CHECK(m->suggestion_count == 2 && strcmp(m->suggestions[0], "does") == 0 &&
              strcmp(m->suggestions[1], "did") == 0, "en HE_VERB_AGR suggestions");
    }
    ll_result_free(res);

    res = check_rules_en("He don’t like fish.", "HE_VERB_AGR[1]");
    CHECK(res && ll_result_count(res) == 1, "en typographic apostrophe HE_VERB_AGR");
    ll_result_free(res);

    ll_sentence_vec sv = {0};
    char err[512] = {0};
    if (ll_analyze_text_internal(g_en, "He don’t like fish.", NULL, &sv, err, sizeof(err)) == 0 &&
        sv.n == 1) {
        int found_nt = 0;
        for (size_t i = 0; i < sv.items[0].n_tokens; i++) {
            ll_token *t = &sv.items[0].tokens[i];
            if (strcmp(t->text, "n't") == 0 && t->typographic_apostrophe) found_nt = 1;
        }
        CHECK(found_nt, "en typographic apostrophe normalized token");
    } else {
        CHECK(0, "en analyze typographic apostrophe");
    }
    ll_sentence_vec_free(&sv);

    res = check_rules_en("Sami didn't became a victim.", "DID_BASEFORM[1]");
    CHECK(res && result_has_suggestion(res, "DID_BASEFORM", "become"),
          "en DID_BASEFORM suggestion");
    ll_result_free(res);

    res = check_rules_en("This sound slike an error.", "LOOK_SLIKE");
    CHECK(res && result_has_suggestion(res, "LOOK_SLIKE", "sounds like"),
          "en LOOK_SLIKE raw_pos rule");
    ll_result_free(res);

    res = check_rules_en("He was waiting by river.", "ARTICLE_MISSING[14]");
    CHECK(res && result_has_suggestion(res, "ARTICLE_MISSING[14]", "a river") &&
          result_has_suggestion(res, "ARTICLE_MISSING[14]", "the river"),
          "en ARTICLE_MISSING +DT synthesis");
    ll_result_free(res);

    res = check_rules_en("I have a feeling private minions won’t be able to be configured to use authenticated proxy connections.",
                         "A_NNS[4]");
    CHECK(res && ll_result_count(res) == 0, "en A_NNS[4] negative antipattern");
    ll_result_free(res);

    res = check_rules_en("I have 5 CD's.", "INCORRECT_POSSESSIVE_FORM_AFTER_A_NUMBER");
    CHECK(res && ll_result_count(res) == 0,
          "en INCORRECT_POSSESSIVE_FORM_AFTER_A_NUMBER negative");
    ll_result_free(res);

    res = check_rules_en("I have 5 CD's.", "SPURIOUS_APOSTROPHE[1]");
    CHECK(res && result_has_suggestion(res, "SPURIOUS_APOSTROPHE", "CDs"),
          "en SPURIOUS_APOSTROPHE suggestion");
    ll_result_free(res);

    res = check_rules_en("i think so.", "I_LOWERCASE[1]");
    CHECK(res && result_has_suggestion(res, "I_LOWERCASE", "I"), "en I_LOWERCASE suggestion");
    ll_result_free(res);
}



static void test_fast_regex(void) {
    ll_arena arena;
    ll_arena_init(&arena);
    ll_regex_pool pool = {0};
    char err[256] = {0};
    ll_regex *re = NULL;
    CHECK(ll_regex_compile(&pool, "foo|bar|baz", 0, 1, &re, err, sizeof(err)) == 0,
          "fast regex compile literal alt");
    CHECK(re && re->fast != NULL, "fast regex literal alt uses fast matcher");
    CHECK(ll_regex_match(re, "foo") && ll_regex_match(re, "bar") && ll_regex_match(re, "baz"),
          "fast regex literal alt matches");
    CHECK(!ll_regex_match(re, "fo") && !ll_regex_match(re, "FOO") && !ll_regex_match(re, "food"),
          "fast regex literal alt rejects");
    CHECK(ll_regex_compile(&pool, "foo|bar", 1, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast != NULL, "fast regex compile caseless");
    CHECK(ll_regex_match(re, "FOO") && ll_regex_match(re, "BaR") && !ll_regex_match(re, "baz"),
          "fast regex caseless matches");
    CHECK(ll_regex_compile(&pool, "N.*", 0, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast != NULL, "fast regex compile prefix star");
    CHECK(ll_regex_match(re, "N") && ll_regex_match(re, "NCMS000") && ll_regex_match(re, "N1"),
          "fast regex prefix star matches");
    CHECK(!ll_regex_match(re, "V1") && !ll_regex_match(re, "NC\nMS"),
          "fast regex prefix star rejects");
    CHECK(ll_regex_compile(&pool, "V.P..SM", 0, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast != NULL, "fast regex compile fixed classes");
    CHECK(ll_regex_match(re, "V1P23SM") && !ll_regex_match(re, "V1P23SN") &&
          !ll_regex_match(re, "V1P2SM"), "fast regex fixed matches");
    CHECK(ll_regex_compile(&pool, ".*tion", 0, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast != NULL, "fast regex compile suffix star");
    CHECK(ll_regex_match(re, "tion") && ll_regex_match(re, "action") &&
          !ll_regex_match(re, "actions") && !ll_regex_match(re, "act\nion"),
          "fast regex suffix star matches");
    CHECK(ll_regex_compile(&pool, "[a-c]", 1, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast != NULL, "fast regex compile caseless class");
    CHECK(ll_regex_match(re, "a") && ll_regex_match(re, "B") && !ll_regex_match(re, "d") &&
          !ll_regex_match(re, "aa"), "fast regex class matches");
    CHECK(ll_regex_compile(&pool, ".", 0, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast != NULL, "fast regex compile any");
    CHECK(ll_regex_match(re, "x") && ll_regex_match(re, "é") && !ll_regex_match(re, "xy") &&
          !ll_regex_match(re, "\n"), "fast regex any fallback for non-ASCII");
    CHECK(ll_regex_compile(&pool, "V.*|N.*", 0, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast != NULL, "fast regex compile alt prefix star");
    CHECK(ll_regex_match(re, "V") && ll_regex_match(re, "VXYZ") &&
          ll_regex_match(re, "N") && ll_regex_match(re, "NCMS000") &&
          !ll_regex_match(re, "A1") && !ll_regex_match(re, "V\nX"),
          "fast regex alt prefix star matches");
    CHECK(ll_regex_match(re, "Vé"), "fast regex alt prefix star non-ASCII fallback");
    CHECK(ll_regex_compile(&pool, "VB.*|MD", 0, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast != NULL, "fast regex compile alt star mixed fixed");
    CHECK(ll_regex_match(re, "VB") && ll_regex_match(re, "VBZ") &&
          ll_regex_match(re, "MD") && !ll_regex_match(re, "MDX") &&
          !ll_regex_match(re, "V"),
          "fast regex alt star mixed matches");
    CHECK(ll_regex_compile(&pool, "VBP?|NNP?S", 0, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast != NULL, "fast regex compile optional atoms");
    CHECK(ll_regex_match(re, "VB") && ll_regex_match(re, "VBP") &&
          ll_regex_match(re, "NNS") && ll_regex_match(re, "NNPS") &&
          !ll_regex_match(re, "VBPX") && !ll_regex_match(re, "NNP"),
          "fast regex optional atoms matches");
    {
        char **lits = NULL;
        size_t nlits = 0;
        CHECK(ll_regex_literal_alternatives(re, &lits, &nlits) == 0 && nlits == 4,
              "fast regex optional expands literal alternatives");
        ll_regex_literal_alternatives_free(lits, nlits);
    }
    CHECK(ll_regex_compile(&pool, "NN(:UN?)?", 0, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast != NULL, "fast regex compile optional group");
    CHECK(ll_regex_match(re, "NN") && ll_regex_match(re, "NN:U") &&
          ll_regex_match(re, "NN:UN") && !ll_regex_match(re, "NN:UNX") &&
          !ll_regex_match(re, "NN:"),
          "fast regex optional group matches");
    CHECK(ll_regex_compile(&pool, "A.*|V.P.*|SENT_START", 0, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast != NULL, "fast regex compile multi mixed branches");
    CHECK(ll_regex_match(re, "AQ") && ll_regex_match(re, "V1P23") &&
          ll_regex_match(re, "SENT_START") && !ll_regex_match(re, "SENT_STARTS"),
          "fast regex multi mixed branches matches");
    CHECK(ll_regex_compile(&pool, "café", 1, 1, &re, err, sizeof(err)) == 0 &&
          re && re->fast == NULL, "non-ASCII regex uses PCRE2");
    CHECK(ll_regex_match(re, "CAFÉ") && ll_regex_match(re, "café") && !ll_regex_match(re, "cafe"),
          "non-ASCII regex PCRE2 matches");
    /* Large literal alternation > PCRE2 compiled-size limit -> hash-set matcher. */
    {
        size_t cap = 100000;
        char *pat = (char *)malloc(cap);
        size_t pos = 0;
        CHECK(pat != NULL, "huge regex pattern buffer");
        if (pat) {
            for (int i = 0; pos + 40 < cap; i++) {
                pos += (size_t)snprintf(pat + pos, cap - pos, "%sverbe_%04d", i ? "|" : "", i);
                if (i >= 700) break;
            }
            pos += (size_t)snprintf(pat + pos, cap - pos, "|café");
            CHECK(pos > 4096, "huge regex exceeds 4 KiB");
            CHECK(ll_regex_compile(&pool, pat, 1, 1, &re, err, sizeof(err)) == 0 &&
                  re && re->code == NULL && re->fast != NULL,
                  "huge literal alternation uses hash-set matcher");
            CHECK(ll_regex_match(re, "verbe_0000") && ll_regex_match(re, "VERBE_0700") &&
                  ll_regex_match(re, "CAFÉ") && ll_regex_match(re, "café") &&
                  !ll_regex_match(re, "verbe_0701") && !ll_regex_match(re, "cafe"),
                  "huge literal alternation matches Unicode caseless literals");
            free(pat);
        }
    }
    CHECK(ll_regex_compile(&pool, "[...]", 0, 1, &re, err, sizeof(err)) == 0 &&
          ll_regex_match(re, ".") && !ll_regex_match(re, "a") && !ll_regex_match(re, ".."),
          "Java [...] literal dot class escaped for PCRE2");
    ll_regex_pool_free(&pool);
    ll_arena_free(&arena);
}

static int write_text_file(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = strlen(text);
    int ok = fwrite(text, 1, n, f) == n;
    if (fclose(f) != 0) ok = 0;
    return ok ? 0 : -1;
}

static char *join_tmp(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static void remove_flat_dir(const char *dir) {
    DIR *d = opendir(dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
            char *p = join_tmp(dir, e->d_name);
            if (p) {
                unlink(p);
                free(p);
            }
        }
        closedir(d);
    }
    rmdir(dir);
}

typedef struct {
    char *name;
    unsigned char *data;
    size_t size;
} bundle_item_test;


static void test_regex_java_semantics(void) {
    ll_arena arena;
    ll_arena_init(&arena);
    ll_regex_pool pool = {0};
    char err[256] = {0};
    ll_regex *re = NULL;
    /* Java default: \w, \d, \s are ASCII unless (?U) is active; \b is
     * Unicode for rule patterns and ASCII for SRX via LL_REGEX_ASCII_BOUNDARY. */
    CHECK(ll_regex_compile(&pool, "\\w+", 0, 1, &re, err, sizeof(err)) == 0 &&
          !ll_regex_match(re, "Adiós") && ll_regex_match(re, "Adios"),
          "Java \\w is ASCII by default");
    CHECK(ll_regex_compile(&pool, "(?U)\\w+", 0, 1, &re, err, sizeof(err)) == 0 &&
          ll_regex_match(re, "Adiós"), "Java (?U) enables Unicode \\w");
    CHECK(ll_regex_compile(&pool, "\\bAdi\\w*", 0, 1, &re, err, sizeof(err)) == 0 &&
          !ll_regex_match(re, "Adiós") && ll_regex_match(re, "Adios"),
          "Java \\b is ASCII by default");
    CHECK(ll_regex_compile(&pool, "(?U)\\bAdi\\w*", 0, 1, &re, err, sizeof(err)) == 0 &&
          ll_regex_match(re, "Adiós"), "Java (?U) makes \\b Unicode");
    CHECK(ll_regex_compile(&pool, "\\d+", 0, 1, &re, err, sizeof(err)) == 0 &&
          ll_regex_match(re, "123") && !ll_regex_match(re, "١٢٣"),
          "Java \\d is ASCII by default");
    CHECK(ll_regex_compile(&pool, "(?U)\\d+", 0, 1, &re, err, sizeof(err)) == 0 &&
          ll_regex_match(re, "١٢٣"), "Java (?U) makes \\d Unicode");
    CHECK(ll_regex_compile(&pool, "[\\w]+", 0, 1, &re, err, sizeof(err)) == 0 &&
          ll_regex_match(re, "abc_1") && !ll_regex_match(re, "Adiós"),
          "Java \\w inside character class is ASCII");
    CHECK(ll_regex_compile(&pool, "(?iu)café", 0, 1, &re, err, sizeof(err)) == 0 &&
          ll_regex_match(re, "CAFÉ"), "Java (?iu) Unicode case folding");
    CHECK(ll_regex_compile(&pool, "(?U:\\w+)", 0, 1, &re, err, sizeof(err)) == 0 &&
          ll_regex_match(re, "Adiós"), "Java scoped (?U:...) enables Unicode inside group");
    CHECK(ll_regex_compile(&pool, "(?U:a+)\\w+", 0, 1, &re, err, sizeof(err)) == 0 &&
          ll_regex_match(re, "aaaabc") && !ll_regex_match(re, "aaaé"),
          "Java scoped (?U:...) restores ASCII outside group");
    CHECK(ll_regex_compile(&pool, "\\b\\p{L}+\\b", 0, 1, &re, err, sizeof(err)) == 0 &&
          ll_regex_match(re, "Adió"), "rule regex word boundaries are Unicode");
    CHECK(ll_regex_compile_flags(&pool, "\\b\\p{L}+\\b", 0, 1, LL_REGEX_ASCII_BOUNDARY,
                                 &re, err, sizeof(err)) == 0 &&
          !ll_regex_match(re, "Adió") && ll_regex_match(re, "Adios"),
          "LL_REGEX_ASCII_BOUNDARY restores Java ASCII SRX boundaries");
    CHECK(ll_regex_compile(&pool, "[a[b-d]x]+", 0, 1, &re, err, sizeof(err)) == 0 &&
          ll_regex_match(re, "abdx") && !ll_regex_match(re, "a[b"), "Java character class union");
    /* An alternation over PCRE2's size limit, only usable through ll_regex_search(). */
    size_t cap = 40000 * 16, o = 0;
    char *big = (char *)malloc(cap);
    CHECK(big != NULL, "split regex buffer");
    if (big) {
        for (int i = 0; i < 40000; i++)
            o += (size_t)snprintf(big + o, cap - o, "%sw%d[xy]", i ? "|" : "", i);
        pcre2_match_data *md = pcre2_match_data_create(8, NULL);
        CHECK(md && ll_regex_compile_flags(&pool, big, 0, 0, LL_REGEX_SPLIT, &re, err,
                                           sizeof(err)) == 0 &&
              ll_regex_search(re, "__w39999y", 9, 0, md) > 0 &&
              pcre2_get_ovector_pointer(md)[0] == 2 &&
              ll_regex_search(re, "w7x", 3, 0, md) > 0 &&
              ll_regex_search(re, "w7z", 3, 0, md) <= 0, "split regex search");
        pcre2_match_data_free(md);
        free(big);
    }
    ll_regex_pool_free(&pool);
    ll_arena_free(&arena);
}

static void test_pack_roundtrip(void) {
    char tmp[] = "/tmp/ll-pack-test-XXXXXX";
    char *dir = mkdtemp(tmp);
    CHECK(dir != NULL, "mkdtemp");
    if (!dir) return;
    char *p_grammar_xml = join_tmp(dir, "grammar.xml");
    char *p_disambig_xml = join_tmp(dir, "disambiguation.xml");
    char *p_grammar_pack = join_tmp(dir, "grammar.pack");
    char *p_disambig_pack = join_tmp(dir, "disambiguation.pack");
    char *p_corrupt = join_tmp(dir, "corrupt.pack");
    const char *grammar_xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<rules>\n"
        " <category id=\"TEST\" name=\"Test\">\n"
        "  <rulegroup id=\"PACK_GROUP\" name=\"Pack group\">\n"
        "   <rule id=\"PACK_RULE_1\" name=\"Pack rule 1\" prio=\"7\">\n"
        "    <pattern><token regexp=\"yes\">foo|bar</token><token>testing</token></pattern>\n"
        "    <message>Use <suggestion><match no=\"1\" regexp_match=\"(foo|bar)\" regexp_replace=\"baz\"/></suggestion>.</message>\n"
        "    <example correction=\"baz\">foo <marker>testing</marker></example>\n"
        "   </rule>\n"
        "   <rule id=\"PACK_RULE_2\" name=\"Pack rule 2\" min_prev_matches=\"2\" distance_tokens=\"7\">\n"
        "    <pattern><token>qux</token></pattern>\n"
        "    <message>No qux.</message>\n"
        "    <example type=\"incorrect\">qux</example>\n"
        "   </rule>\n"
        "   <rule id=\"BROKEN_RULE\" name=\"Broken rule\">\n"
        "    <message>Broken.</message>\n"
        "   </rule>\n"
        "   <antipattern><token>anti</token></antipattern>\n"
        "  </rulegroup>\n"
        " </category>\n"
        "</rules>\n";
    const char *disambig_xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<rules>\n"
        " <rule id=\"D1\" name=\"D1\">\n"
        "  <pattern><token>foo</token></pattern>\n"
        "  <disambig action=\"add\"><wd pos=\"NN\"/></disambig>\n"
        " </rule>\n"
        "</rules>\n";
    CHECK(p_grammar_xml && p_disambig_xml && p_grammar_pack && p_disambig_pack && p_corrupt,
          "pack test paths");
    if (p_grammar_xml && p_disambig_xml && p_grammar_pack && p_disambig_pack && p_corrupt) {
        CHECK(write_text_file(p_grammar_xml, grammar_xml) == 0, "write grammar xml");
        CHECK(write_text_file(p_disambig_xml, disambig_xml) == 0, "write disambig xml");
        ll_arena arena;
        ll_arena_init(&arena);
        ll_regex_pool pool = {0};
        char err[512] = {0};
        ll_parse_ctx ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.arena = &arena;
        ctx.regex_pool = &pool;
        ctx.err = err;
        ctx.errsz = sizeof(err);

        ll_grammar g;
        memset(&g, 0, sizeof(g));
        CHECK(ll_grammar_load(&g, &ctx, p_grammar_xml, NULL) == 0, "load pack test grammar");
        CHECK(g.n_rules == 3, "pack test grammar rule count");
        if (g.n_rules == 2) {
            CHECK(g.rules[0].n_anti == 1 && g.rules[1].n_anti == 1 &&
                  g.rules[0].anti_patterns[0] == g.rules[1].anti_patterns[0],
                  "rulegroup antipattern is shared");
        }
        CHECK(ll_pack_write_grammar(p_grammar_pack, &g, err, sizeof(err)) == 0, "write grammar pack");
        ll_grammar_free(&g);

        ll_disambiguator d;
        memset(&d, 0, sizeof(d));
        CHECK(ll_disambiguator_load(&d, &ctx, p_disambig_xml, NULL, NULL, NULL, NULL, 0, 0) == 0,
              "load pack test disambig");
        CHECK(ll_pack_write_disambiguator(p_disambig_pack, &d, err, sizeof(err)) == 0,
              "write disambig pack");
        ll_disambiguator_free(&d);

        uint32_t version = 0, kind = 0, payload = 0;
        CHECK(ll_pack_get_info(p_grammar_pack, &version, &kind, &payload, err, sizeof(err)) == 0 &&
              version == LL_PACK_VERSION && kind == LL_PACK_KIND_GRAMMAR && payload > 0,
              "grammar pack info");
        CHECK(ll_pack_get_info(p_disambig_pack, &version, &kind, &payload, err, sizeof(err)) == 0 &&
              kind == LL_PACK_KIND_DISAMBIG && payload > 0, "disambig pack info");

        ll_grammar g2;
        memset(&g2, 0, sizeof(g2));
        CHECK(ll_pack_load_grammar(p_grammar_pack, &g2, &ctx) == 0, "load grammar pack");
        CHECK(g2.n_rules == 3, "grammar pack rule count");
        if (g2.n_rules == 3) {
            CHECK(strcmp(g2.rules[0].id, "PACK_RULE_1") == 0 &&
                  strcmp(g2.rules[0].full_id, "PACK_RULE_1[1]") == 0 &&
                  g2.rules[0].priority == 7 &&
                  strcmp(g2.rules[1].id, "PACK_RULE_2") == 0 &&
                  g2.rules[1].min_prev_matches == 2 && g2.rules[1].distance_tokens == 7,
                  "grammar pack rule ids");
            CHECK(g2.rules[0].n_examples == 1 &&
                  g2.rules[0].examples[0].has_correction &&
                  strcmp(g2.rules[0].examples[0].correction, "baz") == 0,
                  "grammar pack examples");
            CHECK(g2.rules[0].n_anti == 1 && g2.rules[1].n_anti == 1 &&
                  g2.rules[0].anti_patterns[0] == g2.rules[1].anti_patterns[0],
                  "grammar pack shared antipattern");
            CHECK(g2.rules[0].patterns && g2.rules[0].patterns[0]->tokens[0]->text_re != NULL,
                  "grammar pack regex compiled");
        }
        /* Extra grammar pack merges rules and deduplicates categories by id. */
        {
            char *p_extra_xml = join_tmp(dir, "extra.xml");
            char *p_extra_pack = join_tmp(dir, "extra.pack");
            const char *extra_xml =
                "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                "<rules>\n"
                " <category id=\"TEST\" name=\"Test\">\n"
                "  <rule id=\"PACK_RULE_3\" name=\"Pack rule 3\">\n"
                "   <pattern><token>extra</token></pattern>\n"
                "   <message>Extra.</message>\n"
                "  </rule>\n"
                " </category>\n"
                " <category id=\"EXTRA_CAT\" name=\"Extra category\">\n"
                "  <rule id=\"PACK_RULE_4\" name=\"Pack rule 4\">\n"
                "   <pattern><token>more</token></pattern>\n"
                "   <message>More.</message>\n"
                "  </rule>\n"
                " </category>\n"
                "</rules>\n";
            if (p_extra_xml && p_extra_pack) {
                CHECK(write_text_file(p_extra_xml, extra_xml) == 0, "write extra grammar xml");
                ll_grammar eg;
                memset(&eg, 0, sizeof(eg));
                CHECK(ll_grammar_load(&eg, &ctx, p_extra_xml, NULL) == 0, "load extra grammar");
                CHECK(ll_pack_write_grammar(p_extra_pack, &eg, err, sizeof(err)) == 0,
                      "write extra grammar pack");
                ll_grammar_free(&eg);
                CHECK(ll_grammar_load_extra_pack(&g2, &ctx, p_extra_pack) == 0,
                      "load extra grammar pack into grammar");
                CHECK(g2.n_rules == 5 && g2.n_categories == 2,
                      "extra pack merges rules and deduplicates categories");
                int saw3 = 0, saw4 = 0;
                for (size_t i = 0; i < g2.n_rules; i++) {
                    if (strcmp(g2.rules[i].id, "PACK_RULE_3") == 0) saw3 = 1;
                    if (strcmp(g2.rules[i].id, "PACK_RULE_4") == 0) saw4 = 1;
                }
                CHECK(saw3 && saw4, "extra pack rule ids");
            }
            free(p_extra_xml);
            free(p_extra_pack);
        }
        ll_grammar_free(&g2);

        ll_disambiguator d2;
        memset(&d2, 0, sizeof(d2));
        CHECK(ll_pack_load_disambiguator(p_disambig_pack, &d2, &ctx) == 0, "load disambig pack");
        CHECK(d2.n_rules == 1 && strcmp(d2.rules[0].id, "D1") == 0 &&
              d2.rules[0].action == LL_ACT_ADD && d2.rules[0].n_wds == 1 &&
              strcmp(d2.rules[0].wds[0].pos, "NN") == 0, "disambig pack rule");
        ll_disambiguator_free(&d2);

        /* Corrupt payload: checksum must reject it. */
        {
            FILE *in = fopen(p_grammar_pack, "rb");
            unsigned char *buf = NULL;
            long sz = 0;
            if (in) {
                fseek(in, 0, SEEK_END);
                sz = ftell(in);
                rewind(in);
                if (sz > 0) {
                    buf = (unsigned char *)malloc((size_t)sz);
                    if (buf && fread(buf, 1, (size_t)sz, in) != (size_t)sz) buf = NULL;
                }
                fclose(in);
            }
            if (buf && sz > 0) {
                buf[sz - 1] ^= 0xff;
                FILE *out = fopen(p_corrupt, "wb");
                if (out) {
                    fwrite(buf, 1, (size_t)sz, out);
                    fclose(out);
                }
                ll_grammar g3;
                memset(&g3, 0, sizeof(g3));
                CHECK(ll_pack_load_grammar(p_corrupt, &g3, &ctx) != 0,
                      "corrupt pack checksum rejected");
            }
            free(buf);
        }
        CHECK(ll_pack_get_info(p_corrupt, NULL, NULL, NULL, err, sizeof(err)) != 0,
              "corrupt pack info rejected");
        CHECK(ll_pack_get_info(p_grammar_xml, NULL, NULL, NULL, err, sizeof(err)) != 0,
              "non-pack info rejected");
        ll_regex_pool_free(&pool);
        ll_arena_free(&arena);

        /* Pack-only language data directory: symlink the Galician non-XML
         * data files and load the tiny compiled packs through the public API. */
        const char *gl_dir = g_gl->data_dir;
        DIR *src = opendir(gl_dir);
        CHECK(src != NULL, "open gl data dir");
        if (src) {
            struct dirent *e;
            while ((e = readdir(src)) != NULL) {
                if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
                if (strcmp(e->d_name, "grammar.xml") == 0 ||
                    strcmp(e->d_name, "disambiguation.xml") == 0 ||
                    strcmp(e->d_name, "disambiguation-global.xml") == 0 ||
                    strcmp(e->d_name, "entities.ent") == 0 ||
                    strcmp(e->d_name, "grammar.pack") == 0 ||
                    strcmp(e->d_name, "disambiguation.pack") == 0)
                    continue;
                char *from = join_tmp(gl_dir, e->d_name);
                char *to = join_tmp(dir, e->d_name);
                if (from && to) symlink(from, to);
                free(from);
                free(to);
            }
            closedir(src);
        }
        ll_engine *e = NULL;
        CHECK(ll_engine_new(&e) == 0, "pack engine_new");
        if (e) {
            CHECK(ll_engine_load_language(e, "gl", dir) == 0, "load gl from pack-only dir");
            ll_check_options opts;
            ll_check_options_init(&opts);
            const char *rules[1] = {"PACK_RULE_1"};
            opts.rules = rules;
            opts.rule_count = 1;
            ll_result *res = NULL;
            CHECK(ll_check(e, "gl", "foo testing", &opts, &res) == LL_OK && res != NULL,
                  "check with pack-only grammar");
            if (res) {
                CHECK(ll_result_count(res) == 1, "pack-only rule match count");
                if (ll_result_count(res) == 1) {
                    const ll_match *m = ll_result_get(res, 0);
                    CHECK(strcmp(m->rule_id, "PACK_RULE_1[1]") == 0 &&
                          m->from == 0 && m->to == 11, "pack-only rule offsets");
                    CHECK(m->message && strcmp(m->message, "Use baz.") == 0,
                          "pack-only rule message");
                    CHECK(m->suggestion_count == 1 &&
                          strcmp(m->suggestions[0], "baz") == 0,
                          "pack-only rule suggestion");
                }
                ll_result_free(res);
            }
            ll_engine_free(e);
        }

        /* Complete single-file bundle (VFS overlay, packs, manifest). */
        {
            bundle_item_test *items = NULL;
            size_t nitems = 0, icap = 0;
            DIR *bd = opendir(dir);
            CHECK(bd != NULL, "open bundle source dir");
            if (bd) {
                struct dirent *e;
                while ((e = readdir(bd)) != NULL) {
                    if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
                    if (strcmp(e->d_name, "language.llpack") == 0 ||
                        strcmp(e->d_name, "test.llpack") == 0 ||
                        strcmp(e->d_name, "bad.llpack") == 0 ||
                        strcmp(e->d_name, "manifest.json") == 0)
                        continue;
                    char *full = join_tmp(dir, e->d_name);
                    struct stat st;
                    if (!full || stat(full, &st) != 0 || !S_ISREG(st.st_mode)) {
                        free(full);
                        continue;
                    }
                    char *data = NULL;
                    size_t len = 0;
                    char ferr[128];
                    if (ll_read_file(full, &data, &len, ferr, sizeof(ferr)) != 0) {
                        free(full);
                        continue;
                    }
                    free(full);
                    if (nitems == icap) {
                        size_t nc = icap ? icap * 2 : 16;
                        bundle_item_test *ni = (bundle_item_test *)realloc(items, nc * sizeof(*ni));
                        if (!ni) { free(data); break; }
                        items = ni;
                        icap = nc;
                    }
                    items[nitems].name = strdup(e->d_name);
                    items[nitems].data = (unsigned char *)data;
                    items[nitems].size = len;
                    nitems++;
                }
                closedir(bd);
            }
            /* Add a small manifest entry. */
            const char *manifest_text = "{\"format\":\"test\",\"files\":[]}\n";
            if (nitems == icap) {
                size_t nc = icap ? icap * 2 : 16;
                bundle_item_test *ni = (bundle_item_test *)realloc(items, nc * sizeof(*ni));
                if (ni) { items = ni; icap = nc; }
            }
            if (items && nitems < icap) {
                items[nitems].name = strdup("manifest.json");
                items[nitems].data = (unsigned char *)strdup(manifest_text);
                items[nitems].size = strlen(manifest_text);
                nitems++;
            }
            const char **bnames = (const char **)calloc(nitems ? nitems : 1, sizeof(char *));
            const unsigned char **bdatas = (const unsigned char **)calloc(nitems ? nitems : 1, sizeof(unsigned char *));
            size_t *bsizes = (size_t *)calloc(nitems ? nitems : 1, sizeof(size_t));
            for (size_t i = 0; i < nitems; i++) {
                bnames[i] = items[i].name;
                bdatas[i] = items[i].data;
                bsizes[i] = items[i].size;
            }
            char *bundle_file = join_tmp(dir, "test.llpack");
            CHECK(bundle_file != NULL, "bundle path");
            if (bundle_file) {
                CHECK(ll_bundle_write(bundle_file, bnames, bdatas, bsizes, nitems, 0,
                                      err, sizeof(err)) == 0, "write complete bundle");
                ll_bundle *b = NULL;
                CHECK(ll_bundle_open(bundle_file, &b, err, sizeof(err)) == 0 && b != NULL,
                      "open complete bundle");
                if (b) {
                    CHECK(ll_bundle_entry_count(b) == nitems, "bundle entry count");
                    char *mdata = NULL;
                    size_t mlen = 0;
                    CHECK(ll_bundle_read(b, "manifest.json", &mdata, &mlen, err, sizeof(err)) == 0 &&
                          mlen == strlen(manifest_text) && strcmp(mdata, manifest_text) == 0,
                          "bundle manifest read");
                    free(mdata);
                    ll_bundle_free(b);
                }
                ll_engine *be = NULL;
                CHECK(ll_engine_new(&be) == 0, "bundle engine_new");
                if (be) {
                    CHECK(ll_engine_load_language(be, "gl", bundle_file) == 0,
                          "load gl from complete bundle file");
                    ll_check_options bopts;
                    ll_check_options_init(&bopts);
                    const char *brules[1] = {"PACK_RULE_1"};
                    bopts.rules = brules;
                    bopts.rule_count = 1;
                    ll_result *bres = NULL;
                    CHECK(ll_check(be, "gl", "foo testing", &bopts, &bres) == LL_OK && bres != NULL &&
                          ll_result_count(bres) == 1, "check from complete bundle");
                    ll_result_free(bres);
                    size_t ndiag = 0;
                    CHECK(ll_engine_diagnostic_count(be, "gl", &ndiag) == LL_OK && ndiag == 1,
                          "bundle language diagnostic count");
                    ll_diagnostic diag = LL_DIAGNOSTIC_INIT;
                    CHECK(ll_engine_diagnostic_get(be, "gl", 0, &diag) == LL_OK &&
                          diag.severity == LL_DIAGNOSTIC_WARNING &&
                          strcmp(diag.code, "unsupported_rule") == 0 &&
                          diag.rule_id && strcmp(diag.rule_id, "BROKEN_RULE[3]") == 0,
                          "bundle language diagnostic content");
                    ll_engine_free(be);
                }
                /* Corrupt bundle must fail to load. */
                char *bad_path = join_tmp(dir, "bad.llpack");
                if (bad_path) {
                    char *raw = NULL;
                    size_t rawlen = 0;
                    char ferr[128];
                    if (ll_read_file(bundle_file, &raw, &rawlen, ferr, sizeof(ferr)) == 0 && rawlen > 0) {
                        raw[rawlen - 1] ^= 0xff;
                        FILE *bf = fopen(bad_path, "wb");
                        if (bf) { fwrite(raw, 1, rawlen, bf); fclose(bf); }
                        free(raw);
                        ll_engine *ce = NULL;
                        CHECK(ll_engine_new(&ce) == 0, "corrupt bundle engine_new");
                        if (ce) {
                            CHECK(ll_engine_load_language(ce, "gl", bad_path) == LL_ERROR_LOAD_FAILED,
                                  "corrupt bundle rejected");
                            CHECK(ll_language_is_installed("gl", bad_path) == 1, "corrupt bundle is installed");
                            ll_engine_free(ce);
                        }
                    }
                    free(bad_path);
                }
                /* Directory containing language.llpack is also accepted. */
                char *lp = join_tmp(dir, "language.llpack");
                if (lp) {
                    char *raw = NULL;
                    size_t rawlen = 0;
                    char ferr[128];
                    if (ll_read_file(bundle_file, &raw, &rawlen, ferr, sizeof(ferr)) == 0) {
                        FILE *lf = fopen(lp, "wb");
                        if (lf) { fwrite(raw, 1, rawlen, lf); fclose(lf); }
                        free(raw);
                        ll_engine *de = NULL;
                        CHECK(ll_engine_new(&de) == 0, "dir bundle engine_new");
                        if (de) {
                            CHECK(ll_engine_load_language(de, "gl", dir) == 0,
                                  "load gl from directory containing language.llpack");
                            ll_engine_free(de);
                        }
                    }
                    free(lp);
                }
                free(bundle_file);
            }
            for (size_t i = 0; i < nitems; i++) {
                free(items[i].name);
                free(items[i].data);
            }
            free(items);
            free(bnames);
            free(bdatas);
            free(bsizes);
        }
    }
    free(p_grammar_xml);
    free(p_disambig_xml);
    free(p_grammar_pack);
    free(p_disambig_pack);
    free(p_corrupt);
    remove_flat_dir(dir);
}


static int cancel_second_call(void *ud) {
    int *calls = (int *)ud;
    (*calls)++;
    return *calls >= 2 ? 1 : 0;
}

static void test_api_v2(void) {
    /* ABI/versioned structs. */
    CHECK(LL_ABI_VERSION == 1u, "ABI version");
    CHECK(ll_abi_version() == LL_ABI_VERSION, "ll_abi_version matches macro");
    CHECK(strcmp(ll_status_name(LL_ERROR_CANCELLED), "cancelled") == 0, "status cancelled");
    CHECK(strcmp(ll_status_name(LL_ERROR_TEXT_TOO_LARGE), "text too large") == 0,
          "status text too large");
    CHECK(strcmp(ll_status_name(LL_ERROR_NOT_SUPPORTED), "not supported") == 0,
          "status not supported");
    CHECK(strcmp(ll_status_name(LL_ERROR_ABI_MISMATCH), "ABI mismatch") == 0,
          "status ABI mismatch");
    CHECK(strcmp(ll_status_name(LL_ERROR_NOT_FOUND), "not found") == 0, "status not found");

    ll_check_options bad;
    memset(&bad, 0, sizeof(bad));
    ll_result *res = (ll_result *)0x1;
    CHECK(ll_check(g_engine, "es", "Hola.", &bad, &res) == LL_ERROR_ABI_MISMATCH && res == NULL,
          "zero-init options rejected by ABI check");
    ll_check_options_init(&bad);
    bad.abi_version = 99;
    CHECK(ll_check(g_engine, "es", "Hola.", &bad, &res) == LL_ERROR_ABI_MISMATCH,
          "wrong options ABI version rejected");
    ll_language_info linfo;
    memset(&linfo, 0, sizeof(linfo));
    CHECK(ll_supported_language_info(0, &linfo) == LL_ERROR_ABI_MISMATCH,
          "zero-init language info rejected");
    ll_rule_info rinfo;
    memset(&rinfo, 0, sizeof(rinfo));
    CHECK(ll_engine_rule_info(g_engine, "es", 0, &rinfo) == LL_ERROR_ABI_MISMATCH,
          "zero-init rule info rejected");

    /* Invalid UTF-8 input is rejected cleanly (and must never reach PCRE2 JIT). */
    res = NULL;
    const char invalid_utf8[] = "Os s can \ncaSOAprad\xf8o.r";
    CHECK(ll_check(g_engine, "gl", invalid_utf8, NULL, &res) == LL_ERROR_INVALID_ARGUMENT &&
          res == NULL && strstr(ll_last_error(), "UTF-8") != NULL,
          "ll_check rejects invalid UTF-8");
    res = NULL;
    CHECK(ll_check_text(g_engine, "gl", invalid_utf8, strlen(invalid_utf8), NULL, &res) ==
              LL_ERROR_INVALID_ARGUMENT && res == NULL,
          "ll_check_text rejects invalid UTF-8");
    ll_analysis *bad_an = NULL;
    CHECK(ll_analyze(g_engine, "gl", invalid_utf8, &bad_an) == LL_ERROR_INVALID_ARGUMENT &&
          bad_an == NULL && strstr(ll_last_error(), "UTF-8") != NULL,
          "ll_analyze rejects invalid UTF-8");
    CHECK(ll_analyze_text(g_engine, "gl", invalid_utf8, strlen(invalid_utf8), &bad_an) ==
              LL_ERROR_INVALID_ARGUMENT && bad_an == NULL,
          "ll_analyze_text rejects invalid UTF-8");
    CHECK(!ll_utf8_validate("abc\xC0\xAF", 5) && !ll_utf8_validate("\xED\xA0\x80", 3) &&
          !ll_utf8_validate("\xF4\x90\x80\x80", 4) && ll_utf8_validate("caf\xC3\xA9", 5),
          "strict UTF-8 validator");

    /* Supported and loaded language introspection. */
    CHECK(ll_supported_language_count() == 28, "supported language count");
    int saw_en = 0, saw_es = 0, saw_gl = 0, saw_it = 0, saw_da = 0, saw_sk = 0, saw_ro = 0,
        saw_fr = 0;
    int saw_variants = 0;
    for (size_t i = 0; i < ll_supported_language_count(); i++) {
        ll_language_info li = LL_LANGUAGE_INFO_INIT;
        CHECK(ll_supported_language_info(i, &li) == LL_OK, "supported language info");
        if (strcmp(li.code, "en") == 0 && strcmp(li.name, "English") == 0 &&
            strcmp(li.locale, "en-US") == 0 && (li.features & LL_FEATURE_SPELLING)) saw_en = 1;
        if (strcmp(li.code, "es") == 0 && (li.features & LL_FEATURE_SPELLING)) saw_es = 1;
        if (strcmp(li.code, "gl") == 0) saw_gl = 1;
        if (strcmp(li.code, "it") == 0) saw_it = 1;
        if (strcmp(li.code, "da") == 0) saw_da = 1;
        if (strcmp(li.code, "sk") == 0 && (li.features & LL_FEATURE_SRX)) saw_sk = 1;
        if (strcmp(li.code, "ro") == 0 && strcmp(li.name, "Romanian") == 0 &&
            strcmp(li.locale, "ro") == 0 && (li.features & LL_FEATURE_SPELLING)) saw_ro = 1;
        if (strcmp(li.code, "fr") == 0 && strcmp(li.name, "French") == 0 &&
            strcmp(li.locale, "fr") == 0 && (li.features & LL_FEATURE_SPELLING) &&
            (li.features & LL_FEATURE_SRX) && (li.features & LL_FEATURE_BUNDLE_PACKS))
            saw_fr = 1;
        if (strcmp(li.code, "en-GB") == 0 && strcmp(li.name, "English (GB)") == 0 &&
            strcmp(li.locale, "en-GB") == 0 && (li.features & LL_FEATURE_SPELLING))
            saw_variants++;
        if (strcmp(li.code, "en-US") == 0 || strcmp(li.code, "en-AU") == 0 ||
            strcmp(li.code, "en-CA") == 0 || strcmp(li.code, "en-NZ") == 0 ||
            strcmp(li.code, "en-ZA") == 0)
            saw_variants++;
    }
    CHECK(saw_en && saw_es && saw_gl && saw_it && saw_da && saw_sk && saw_ro && saw_fr,
          "supported language metadata");
    CHECK(saw_variants == 6, "supported English variant metadata");
    ll_language_info li = LL_LANGUAGE_INFO_INIT;
    CHECK(ll_supported_language_info(ll_supported_language_count(), &li) == LL_ERROR_INVALID_ARGUMENT,
          "supported language index bounds");

    size_t nlangs = 0;
    CHECK(ll_engine_language_count(g_engine, &nlangs) == LL_OK && nlangs == 17,
          "engine language count");
    int found_es = 0;
    for (size_t i = 0; i < nlangs; i++) {
        ll_language_info info = LL_LANGUAGE_INFO_INIT;
        CHECK(ll_engine_language_info(g_engine, i, &info) == LL_OK, "engine language info");
        if (strcmp(info.code, "es") == 0) {
            found_es = 1;
            CHECK(info.data_dir != NULL && (info.features & LL_FEATURE_SPELLING) &&
                  info.rule_count == 1753 && info.category_count > 0,
                  "engine es language info");
        }
    }
    CHECK(found_es, "engine language info found es");

    /* Rule/category introspection. */
    size_t nrules = 0, ncats = 0;
    CHECK(ll_engine_rule_count(g_engine, "es", &nrules) == LL_OK && nrules == 1753,
          "es rule count includes spelling");
    ll_rule_info spell = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(g_engine, "es", "MORFOLOGIK_RULE_ES", &spell) == LL_OK &&
          spell.is_spelling && strcmp(spell.category_id, "TYPOS") == 0 &&
          strcmp(spell.type, "misspelling") == 0, "find synthetic spelling rule");
    ll_rule_info diac = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(g_engine, "es", "DIACRITICS_01", &diac) == LL_OK &&
          !diac.is_spelling && diac.has_filter && diac.filter_class &&
          strcmp(diac.full_id, "DIACRITICS_01[2]") == 0 && diac.example_count > 0,
          "find grammar rule metadata");
    ll_rule_info missing = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(g_engine, "es", "NO_SUCH_RULE", &missing) == LL_ERROR_NOT_FOUND,
          "find missing rule");
    CHECK(ll_engine_rule_info(g_engine, "es", nrules, &missing) == LL_ERROR_INVALID_ARGUMENT,
          "rule index bounds");
    CHECK(ll_engine_category_count(g_engine, "es", &ncats) == LL_OK && ncats > 0,
          "es category count");
    int saw_typos = 0;
    for (size_t i = 0; i < ncats; i++) {
        ll_category_info ci = LL_CATEGORY_INFO_INIT;
        CHECK(ll_engine_category_info(g_engine, "es", i, &ci) == LL_OK, "category info");
        if (strcmp(ci.id, "TYPOS") == 0) {
            saw_typos = 1;
            CHECK(ci.rule_count >= 1, "TYPOS category rule count");
        }
    }
    CHECK(saw_typos, "TYPOS category exposed");

    /* Match metadata and struct version. */
    res = check_rules_lang("es", "Capitulo 3.", "DIACRITICS_01");
    CHECK(res && ll_result_count(res) == 1, "match for metadata");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->struct_size == sizeof(ll_match) && m->abi_version == LL_ABI_VERSION,
              "match ABI header");
        CHECK(m->category_name && m->category_name[0] != '\0', "match category_name");
    }
    ll_result_free(res);

    /* Rule/spelling/category filtering and limits. */
    ll_check_options opts;
    ll_check_options_init(&opts);
    opts.include_spelling = 0;
    CHECK(ll_check(g_engine, "es", "hicistes", &opts, &res) == LL_OK && res != NULL &&
          ll_result_count(res) == 0, "include_spelling=0 skips spelling");
    ll_result_free(res);
    CHECK(ll_check(g_engine, "es", "hicistes", NULL, &res) == LL_OK && res != NULL &&
          ll_result_count(res) == 1 && strcmp(ll_result_get(res, 0)->rule_id, "MORFOLOGIK_RULE_ES") == 0,
          "default includes spelling");
    ll_result_free(res);

    const char *excl[1] = {"MAYUSCULAS_INICIO_FRASE"};
    ll_check_options_init(&opts);
    opts.exclude_rules = excl;
    opts.exclude_rule_count = 1;
    CHECK(ll_check(g_engine, "es", "LA semana pasada no vino.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 0, "exclude_rules");
    ll_result_free(res);

    ll_rule_info gl_rule = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(g_engine, "gl", "GENERAL_NUMBER_AGREEMENT_ERRORS", &gl_rule) == LL_OK,
          "find gl rule category");
    const char *cats[1] = {gl_rule.category_id};
    ll_check_options_init(&opts);
    opts.categories = cats;
    opts.category_count = 1;
    CHECK(ll_check(g_engine, "gl", "Os can está no prado.", &opts, &res) == LL_OK && res &&
          ll_result_count(res) >= 1, "categories whitelist");
    ll_result_free(res);
    ll_check_options_init(&opts);
    opts.exclude_categories = cats;
    opts.exclude_category_count = 1;
    CHECK(ll_check(g_engine, "gl", "Os can está no prado.", &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 0, "exclude_categories");
    ll_result_free(res);

    ll_check_options_init(&opts);
    opts.max_suggestions = 1;
    CHECK(ll_check(g_engine, "gl", "Os can está no prado.", &opts, &res) == LL_OK && res &&
          ll_result_count(res) >= 1 && ll_result_get(res, 0)->suggestion_count == 1,
          "max_suggestions truncates");
    ll_result_free(res);

    ll_check_options_init(&opts);
    opts.max_text_bytes = 5;
    CHECK(ll_check(g_engine, "es", "LA semana pasada no vino.", &opts, &res) ==
          LL_ERROR_TEXT_TOO_LARGE && res == NULL, "max_text_bytes limit");
    ll_check_options_init(&opts);
    opts.cancel = cancel_second_call;
    int calls = 0;
    opts.cancel_user_data = &calls;
    CHECK(ll_check(g_engine, "es", "LA semana pasada no vino.", &opts, &res) ==
          LL_ERROR_CANCELLED && res == NULL, "cancel callback aborts check");
    ll_sentence_vec half = {0};
    char cancel_err[128];
    calls = 0;
    CHECK(ll_analyze_text_internal(g_lang, "Uno. Dos. Tres.", &opts, &half, cancel_err,
                                   sizeof(cancel_err)) == -2 && half.n == 1,
          "cancel stops the analysis between two sentences");
    ll_sentence_vec_free(&half);

    /* Explicit length and single-sentence entry points. */
    const char buf[] = "Capitulo 3.xxxxxxxxxxxx";
    CHECK(ll_check_text(g_engine, "es", buf, 11, NULL, &res) == LL_OK && res &&
          ll_result_count(res) >= 1 && strcmp(ll_result_get(res, 0)->rule_id, "DIACRITICS_02[3]") == 0,
          "ll_check_text explicit length");
    ll_result_free(res);
    CHECK(ll_check_sentence(g_engine, "es", "LA semana pasada no vino.", NULL, &res) == LL_OK &&
          res && ll_result_count(res) == 1, "ll_check_sentence");
    ll_result_free(res);
    CHECK(ll_check_sentence_text(g_engine, "es", buf, 11, NULL, &res) == LL_OK && res &&
          ll_result_count(res) >= 1, "ll_check_sentence_text");
    ll_result_free(res);
    CHECK(ll_check_text(g_engine, "es", buf, 11, &bad, &res) == LL_ERROR_ABI_MISMATCH,
          "ll_check_text validates ABI");

    /* Public speller API. */
    ll_speller *sp = NULL;
    CHECK(ll_engine_get_speller(g_engine, "es", &sp) == LL_OK && sp != NULL, "get es speller");
    int miss = -1;
    CHECK(sp && ll_speller_check(sp, "casa", &miss) == LL_OK && miss == 0, "speller check casa");
    CHECK(ll_speller_check(sp, "casaa", &miss) == LL_OK && miss == 1, "speller check casaa");
    char **sugg = NULL;
    size_t nsugg = 0;
    CHECK(ll_speller_suggest(sp, "hicistes", 5, &sugg, &nsugg) == LL_OK && nsugg >= 1 &&
          sugg != NULL, "speller suggest hicistes");
    int has_hiciste = 0;
    for (size_t i = 0; i < nsugg; i++)
        if (strcmp(sugg[i], "hiciste") == 0) has_hiciste = 1;
    CHECK(has_hiciste, "speller suggestion contains hiciste");
    ll_suggestions_free(sugg, nsugg);
    CHECK(ll_speller_add_word(sp, "zxxqwe") == LL_OK, "speller add personal word");
    CHECK(ll_speller_check(sp, "zxxqwe", &miss) == LL_OK && miss == 0,
          "personal word accepted");
    CHECK(ll_speller_remove_word(sp, "zxxqwe") == LL_OK, "speller remove personal word");
    CHECK(ll_speller_check(sp, "zxxqwe", &miss) == LL_OK && miss == 1,
          "removed personal word misspelled");
    /* The sorted word list stays searchable when words with a common prefix come and go. */
    static const char *const near[] = {"zxqwet", "zxqwexy", "zxqwexyt", "zxkwexyt"};
    for (size_t i = 0; i < 4; i++) CHECK(ll_speller_add_word(sp, near[i]) == LL_OK, near[i]);
    for (size_t removed = 0; removed < 3; removed++) {
        int found[4] = {0};
        CHECK(ll_speller_suggest(sp, "zxqwexyr", 0, &sugg, &nsugg) == LL_OK, "suggest near personal words");
        for (size_t i = 0; i < nsugg; i++)
            for (size_t k = 0; k < 4; k++)
                if (strcmp(sugg[i], near[k]) == 0) found[k] = 1;
        ll_suggestions_free(sugg, nsugg);
        /* distance 1: zxqwexy and zxqwexyt; then only the latter; then, at distance 2, zxkwexyt */
        CHECK(found[1] == (removed == 0) && found[2] == (removed < 2) && (removed < 2 || found[3]),
              "personal words after a removal");
        if (removed < 2) CHECK(ll_speller_remove_word(sp, near[removed + 1]) == LL_OK, "remove near word");
    }
    ll_speller_remove_word(sp, near[0]);
    ll_speller_remove_word(sp, near[3]);
    CHECK(ll_speller_add_ignore_word(sp, "zzzignore") == LL_OK, "speller add ignore word");
    CHECK(ll_speller_check(sp, "zzzignore", &miss) == LL_OK && miss == 0, "ignored word accepted");
    CHECK(ll_speller_remove_ignore_word(sp, "zzzignore") == LL_OK, "speller remove ignore word");
    CHECK(ll_speller_check(sp, "zzzignore", &miss) == LL_OK && miss == 1, "unignored word misspelled");
    CHECK(ll_speller_add_prohibit_word(sp, "casa") == LL_OK, "speller add prohibit word");
    CHECK(ll_speller_check(sp, "casa", &miss) == LL_OK && miss == 1, "prohibited word flagged");
    CHECK(ll_speller_remove_prohibit_word(sp, "casa") == LL_OK, "speller remove prohibit word");
    CHECK(ll_speller_check(sp, "casa", &miss) == LL_OK && miss == 0, "unprohibited word accepted");
    CHECK(ll_speller_suggest(NULL, "x", 0, &sugg, &nsugg) == LL_ERROR_INVALID_ARGUMENT,
          "speller suggest validates args");
}


static int suggests(ll_speller *sp, const char *word, const char *expected) {
    char **sugg = NULL;
    size_t n = 0;
    int found = 0;
    if (ll_speller_suggest(sp, word, 0, &sugg, &n) != LL_OK) return 0;
    for (size_t i = 0; i < n; i++) found |= strcmp(sugg[i], expected) == 0;
    ll_suggestions_free(sugg, n);
    return found;
}

/* The public speller of the languages that use libhunspell. */
static void test_hunspell_spellers(void) {
    static const struct { const char *code, *good, *bad; } langs[] = {
        {"gl", "cidade", "cidadde"}, {"da", "spørgsmål", "spørgsmåll"}, {"de-DE", "Straße", "Strase"}};
    CHECK(ll_language_has_speller("es") == 1 && ll_language_has_speller("en-GB") == 1, "es has a speller");
    CHECK(ll_language_has_speller("xx") == 0 && ll_language_has_speller(NULL) == 0, "unknown language");
    for (size_t i = 0; i < 3; i++) {
        const char *code = langs[i].code;
        ll_speller *sp = NULL;
        int rc = ll_engine_get_speller(g_engine, code, &sp), bad = -1;
        if (!ll_language_has_speller(code)) {
            CHECK(rc == LL_ERROR_NOT_SUPPORTED && !sp, "no speller without libhunspell");
            continue;
        }
        CHECK(rc == LL_OK && sp, code);
        if (!sp) continue;
        CHECK(ll_speller_check(sp, langs[i].good, &bad) == LL_OK && bad == 0, langs[i].good);
        CHECK(ll_speller_check(sp, langs[i].bad, &bad) == LL_OK && bad == 1, langs[i].bad);
        CHECK(suggests(sp, langs[i].bad, langs[i].good), "suggestion");
        /* Words of the user. */
        CHECK(ll_speller_check(sp, "xqzzten", &bad) == LL_OK && bad == 1, "unknown word");
        CHECK(ll_speller_add_word(sp, "xqzzten") == LL_OK, "add a word");
        CHECK(ll_speller_check(sp, "xqzzten", &bad) == LL_OK && bad == 0, "added word");
        CHECK(ll_speller_check(sp, "Xqzzten", &bad) == LL_OK && bad == 0, "added word, capitalized");
        CHECK(suggests(sp, "xqzztenn", "xqzzten"), "suggest an added word");
        CHECK(ll_speller_remove_word(sp, "xqzzten") == LL_OK, "remove a word");
        CHECK(ll_speller_check(sp, "xqzzten", &bad) == LL_OK && bad == 1, "removed word");
        /* Removing a word of the dictionary does nothing. */
        ll_speller_add_word(sp, langs[i].good);
        ll_speller_remove_word(sp, langs[i].good);
        CHECK(ll_speller_check(sp, langs[i].good, &bad) == LL_OK && bad == 0, "word of the dictionary");
        CHECK(ll_speller_add_prohibit_word(sp, langs[i].good) == LL_OK, "prohibit");
        CHECK(ll_speller_check(sp, langs[i].good, &bad) == LL_OK && bad == 1, "prohibited word");
        CHECK(!suggests(sp, langs[i].bad, langs[i].good), "a prohibited word is not suggested");
        CHECK(ll_speller_remove_prohibit_word(sp, langs[i].good) == LL_OK, "allow again");
        CHECK(ll_speller_add_ignore_word(sp, "xqzzten") == LL_OK, "ignore");
        CHECK(ll_speller_check(sp, "xqzzten", &bad) == LL_OK && bad == 0, "ignored word");
        ll_speller_remove_ignore_word(sp, "xqzzten");
        /* German kept pointers to the words that this frees (for ASan). */
        ll_result *after = NULL;
        CHECK(ll_check(g_engine, code, "Das ist ein Gliedxyz.", NULL, &after) == LL_OK, "check after remove");
        ll_result_free(after);
    }
}

static void test_analysis_unload(void) {
    ll_analysis *an = NULL;
    CHECK(ll_analyze(g_engine, "es", "El niño Capitulo 3. Otra frase.", &an) == LL_OK && an != NULL,
          "ll_analyze basic");
    if (an) {
        size_t ns = 0, nt = 0;
        CHECK(ll_analysis_sentence_count(an, &ns) == LL_OK && ns == 2, "analysis sentence count");
        CHECK(ll_analysis_token_count(an, &nt) == LL_OK && nt >= 5, "analysis token count");
        ll_analysis_sentence s0 = LL_ANALYSIS_SENTENCE_INIT;
        CHECK(ll_analysis_sentence_get(an, 0, &s0) == LL_OK && s0.token_count > 0 &&
              s0.token_start == 0, "analysis sentence 0");
        int saw_capitulo = 0;
        for (size_t i = 0; i < nt; i++) {
            ll_analysis_token t = LL_ANALYSIS_TOKEN_INIT;
            CHECK(ll_analysis_token_get(an, i, &t) == LL_OK, "analysis token get");
            CHECK(t.abi_version == LL_ABI_VERSION && t.struct_size == sizeof(t),
                  "analysis token ABI header");
            if (strcmp(t.text, "El") == 0) {
                CHECK(t.start == 0 && t.end == 2 && t.line == 1 && t.column == 1 &&
                      t.sentence_start && t.sentence_index == 0 && t.reading_count > 0,
                      "analysis first token metadata");
            }
            if (strcmp(t.text, "Capitulo") == 0) {
                saw_capitulo = 1;
                CHECK(t.start == 9 && t.end == 17 && t.column == 9 && t.sentence_index == 0,
                      "analysis Capitulo offsets/column");
                int has_pos = 0;
                for (size_t ri = 0; ri < t.reading_count; ri++) {
                    if (t.readings[ri].pos && t.readings[ri].pos[0] &&
                        strcmp(t.readings[ri].pos, "SENT_END") != 0 &&
                        strcmp(t.readings[ri].pos, "SENT_START") != 0)
                        has_pos = 1;
                }
                CHECK(has_pos, "analysis readings exclude synthetic tags");
            }
        }
        CHECK(saw_capitulo, "analysis found Capitulo token");
        ll_analysis_token bad_tok = LL_ANALYSIS_TOKEN_INIT;
        CHECK(ll_analysis_token_get(an, nt, &bad_tok) == LL_ERROR_INVALID_ARGUMENT,
              "analysis token index bounds");
        ll_analysis_sentence bad_sent;
        memset(&bad_sent, 0, sizeof(bad_sent));
        CHECK(ll_analysis_sentence_get(an, 0, &bad_sent) == LL_ERROR_ABI_MISMATCH,
              "analysis sentence ABI validation");
        ll_analysis_free(an);
        ll_analysis_free(NULL);
    }
    const char abuf[] = "LA semana pasada no vino.xxxxxxxx";
    CHECK(ll_analyze_text(g_engine, "es", abuf, 24, &an) == LL_OK && an != NULL,
          "ll_analyze_text explicit length");
    if (an) {
        size_t ns = 0;
        CHECK(ll_analysis_sentence_count(an, &ns) == LL_OK && ns == 1,
              "ll_analyze_text sentence count");
        ll_analysis_free(an);
    }
    CHECK(ll_analyze(g_engine, "xx", "Hola.", &an) == LL_ERROR_LANGUAGE_NOT_LOADED && an == NULL,
          "ll_analyze unloaded language");
    CHECK(ll_analyze_text(g_engine, "es", "a\0b", 3, &an) == LL_ERROR_INVALID_ARGUMENT,
          "ll_analyze_text embedded NUL");

    /* Unload and diagnostics API on a fresh engine. */
    ll_engine *e = NULL;
    CHECK(ll_engine_new(&e) == LL_OK, "unload engine_new");
    if (e) {
        CHECK(ll_engine_load_language(e, "gl", NULL) == LL_OK, "unload load gl");
        size_t nd = 99;
        CHECK(ll_engine_diagnostic_count(e, "gl", &nd) == LL_OK && nd == 0,
              "real gl has no load diagnostics");
        ll_check_options opts;
        ll_check_options_init(&opts);
        ll_result *res = NULL;
        CHECK(ll_check(e, "gl", "Os can está no prado.", &opts, &res) == LL_OK && res &&
              ll_result_count(res) == 1, "check before unload");
        ll_result_free(res);
        CHECK(ll_engine_unload_language(e, "gl") == LL_OK, "unload gl");
        CHECK(ll_check(e, "gl", "Os can está no prado.", &opts, &res) == LL_ERROR_LANGUAGE_NOT_LOADED,
              "check after unload");
        CHECK(ll_engine_unload_language(e, "gl") == LL_ERROR_LANGUAGE_NOT_LOADED,
              "unload missing language");
        CHECK(ll_engine_unload_language(NULL, "gl") == LL_ERROR_INVALID_ARGUMENT,
              "unload NULL engine");
        ll_engine_free(e);
    }
}


static void test_user_rules(void) {
    char tmpl[] = "/tmp/ll-user-rules-XXXXXX";
    int fd = mkstemp(tmpl);
    CHECK(fd >= 0, "user rules mkstemp");
    if (fd < 0) return;
    const char *xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<rules>\n"
        " <category id=\"USER_CAT\" name=\"User rules\">\n"
        "  <rule id=\"USER_RULE\" name=\"User rule\">\n"
        "   <pattern><token>foo</token><token>bar</token></pattern>\n"
        "   <message>Use <suggestion>baz</suggestion>.</message>\n"
        "  </rule>\n"
        " </category>\n"
        "</rules>\n";
    CHECK(write(fd, xml, strlen(xml)) == (ssize_t)strlen(xml), "write user rules");
    close(fd);
    ll_engine *e = NULL;
    CHECK(ll_engine_new(&e) == LL_OK, "user rules engine_new");
    if (e) {
        CHECK(ll_engine_load_language(e, "gl", NULL) == LL_OK, "user rules load gl");
        size_t before = 0, after = 0;
        CHECK(ll_engine_rule_count(e, "gl", &before) == LL_OK, "user rules count before");
        CHECK(ll_engine_load_rules_file(e, "gl", tmpl) == LL_OK, "load user rules file");
        CHECK(ll_engine_rule_count(e, "gl", &after) == LL_OK && after == before + 1,
              "user rules count after");
        ll_rule_info ri = LL_RULE_INFO_INIT;
        CHECK(ll_engine_find_rule(e, "gl", "USER_RULE", &ri) == LL_OK &&
              strcmp(ri.category_id, "USER_CAT") == 0, "user rule introspection");
        ll_check_options opts;
        ll_check_options_init(&opts);
        const char *rules[1] = {"USER_RULE"};
        opts.rules = rules;
        opts.rule_count = 1;
        ll_result *res = NULL;
        CHECK(ll_check(e, "gl", "foo bar", &opts, &res) == LL_OK && res &&
              ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
              strcmp(ll_result_get(res, 0)->suggestions[0], "baz") == 0,
              "user rule matched through ll_check/index");
        ll_result_free(res);
        CHECK(ll_engine_load_rules_file(e, "gl", "/nonexistent/rules.xml") == LL_ERROR_LOAD_FAILED,
              "missing user rules file fails");
        ll_engine_free(e);
    }
    unlink(tmpl);
}



static void test_generic_native_rules(void) {
    /* DOUBLE_PUNCTUATION (Spanish): suggestions "." and "…". */
    ll_result *res = check_rules_lang("es", "Hola.. Fin,,", "DOUBLE_PUNCTUATION");
    CHECK(res && ll_result_count(res) == 2, "DOUBLE_PUNCTUATION matches");
    if (res && ll_result_count(res) == 2) {
        const ll_match *m0 = ll_result_get(res, 0);
        const ll_match *m1 = ll_result_get(res, 1);
        CHECK(m0->from == 4 && m0->to == 6 && m0->suggestion_count == 2 &&
              strcmp(m0->suggestions[0], ".") == 0 && strcmp(m0->suggestions[1], "…") == 0 &&
              m0->short_message && strcmp(m0->short_message, "Dos puntos consecutivos") == 0 &&
              strcmp(m0->message, "Dos puntos consecutivos") == 0,
              "DOUBLE_PUNCTUATION dot match");
        CHECK(m1->from == 10 && m1->to == 12 && m1->suggestion_count == 1 &&
              strcmp(m1->suggestions[0], ",") == 0 &&
              strcmp(m1->message, "Dos comas consecutivas") == 0,
              "DOUBLE_PUNCTUATION comma match");
    }
    ll_result_free(res);

    /* WHITESPACE_RULE: repeated spaces, suggestion is one space. */
    res = check_rules_lang("es", "Hola  mundo.", "WHITESPACE_RULE");
    CHECK(res && ll_result_count(res) == 1, "WHITESPACE_RULE match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 4 && m->to == 6 && m->suggestion_count == 1 &&
              strcmp(m->suggestions[0], " ") == 0 &&
              strstr(m->message, "múltiples espacios") != NULL,
              "WHITESPACE_RULE details");
    }
    ll_result_free(res);
    res = check_rules_lang("en", "Hello  world.", "WHITESPACE_RULE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->message, "Possible typo: you repeated a whitespace") == 0,
          "WHITESPACE_RULE en");
    ll_result_free(res);
    res = check_rules_lang("es", "x\n\t  y", "WHITESPACE_RULE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 3 &&
          ll_result_get(res, 0)->to == 5 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], " ") == 0,
          "WHITESPACE_RULE es multiline tab");
    ll_result_free(res);

    /* UPPERCASE_SENTENCE_START. */
    res = check_rules_lang("es", "hola mundo.", "UPPERCASE_SENTENCE_START");
    CHECK(res && ll_result_count(res) == 1, "UPPERCASE_SENTENCE_START match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 0 && m->to == 4 && m->suggestion_count == 1 &&
              strcmp(m->suggestions[0], "Hola") == 0 &&
              strcmp(m->message, "Esta frase no empieza con mayúscula.") == 0 &&
              m->short_message && strcmp(m->short_message, "Mayúsculas y minúsculas") == 0,
              "UPPERCASE_SENTENCE_START details");
    }
    ll_result_free(res);
    res = check_rules_lang("es", "Hola mundo.", "UPPERCASE_SENTENCE_START");
    CHECK(res && ll_result_count(res) == 0, "UPPERCASE_SENTENCE_START no match");
    ll_result_free(res);
    res = check_rules_lang("es", "1. hola mundo.", "UPPERCASE_SENTENCE_START");
    CHECK(res && ll_result_count(res) == 0, "UPPERCASE_SENTENCE_START numbered item");
    ll_result_free(res);

    /* SENTENCE_WHITESPACE only on gl/en and detects missing space. */
    ll_rule_info ri = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(g_engine, "es", "SENTENCE_WHITESPACE", &ri) == LL_ERROR_NOT_FOUND,
          "SENTENCE_WHITESPACE absent in es");
    res = check_rules_lang("en", "Hola.Adiós.", "SENTENCE_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1, "SENTENCE_WHITESPACE en match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 5 && m->to == 11 && m->suggestion_count == 1 &&
              strcmp(m->suggestions[0], " Adiós") == 0 &&
              strcmp(m->message, "Add a space between sentences.") == 0,
              "SENTENCE_WHITESPACE en details");
    }
    ll_result_free(res);
    res = check_rules_lang("gl", "Otra frase.Adiós.", "SENTENCE_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], " Adiós") == 0,
          "SENTENCE_WHITESPACE gl match");
    ll_result_free(res);
    res = check_rules_lang("en", "Hola. Adiós.", "SENTENCE_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "SENTENCE_WHITESPACE no match with space");
    ll_result_free(res);

    /* COMMA_PARENTHESIS_WHITESPACE. */
    res = check_rules_lang("es", "Hola , mundo.", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 4 &&
          ll_result_get(res, 0)->to == 6 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], ",") == 0 &&
          strstr(ll_result_get(res, 0)->message, "nunca antes") != NULL,
          "COMMA space before comma");
    ll_result_free(res);
    res = check_rules_lang("es", "Hola,mundo.", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 4 &&
          ll_result_get(res, 0)->to == 10 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], ", mundo") == 0,
          "COMMA missing space after comma");
    ll_result_free(res);
    res = check_rules_lang("en", "Hola ( mundo).", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 5 &&
          ll_result_get(res, 0)->to == 7 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "(") == 0,
          "COMMA space after opening paren");
    ll_result_free(res);
    res = check_rules_lang("en", "Hola ) mundo.", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 4 &&
          ll_result_get(res, 0)->to == 6 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], ")") == 0,
          "COMMA space before closing paren");
    ll_result_free(res);
    res = check_rules_lang("en", "Hola . mundo.", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 4 &&
          ll_result_get(res, 0)->to == 6 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], ".") == 0,
          "COMMA space before dot");
    ll_result_free(res);
    res = check_rules_lang("en", "Hola \" mundo\".", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 4 &&
          ll_result_get(res, 0)->to == 7 && ll_result_get(res, 0)->suggestion_count == 2 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "\" ") == 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[1], " \"") == 0,
          "COMMA space around quote");
    ll_result_free(res);
    res = check_rules_lang("en", "Hola, mundo. (Hola) [x] 1.2", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "COMMA valid spacing");
    ll_result_free(res);
    res = check_rules_lang("gl", "Hola « mundo».", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 4 &&
          ll_result_get(res, 0)->to == 8 && ll_result_get(res, 0)->suggestion_count == 2,
          "COMMA space around guillemet quote");
    ll_result_free(res);
    res = check_rules_lang("gl", "Hola\n« mundo».", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "COMMA does not flag quote after newline");
    ll_result_free(res);

    /* PUNCTUATION_PARAGRAPH_END (picky style rule, gl/en). */
    res = check_rules_lang("en", "Hello world. Another sentence\n\nThird sentence",
                           "PUNCTUATION_PARAGRAPH_END");
    CHECK(res && ll_result_count(res) == 1, "PUNCTUATION_PARAGRAPH_END en match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 21 && m->to == 29 && m->suggestion_count == 6 &&
              strcmp(m->suggestions[0], "sentence.") == 0 &&
              strcmp(m->suggestions[5], "sentence;") == 0 &&
              strcmp(m->message, "Please add a punctuation mark at the end of paragraph.") == 0,
              "PUNCTUATION_PARAGRAPH_END en details");
    }
    ll_result_free(res);
    res = check_rules_lang("gl", "Ola mundo. Outra frase\n\nTerceira frase",
                           "PUNCTUATION_PARAGRAPH_END");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 17 &&
          ll_result_get(res, 0)->to == 22 && ll_result_get(res, 0)->suggestion_count == 6 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "frase.") == 0,
          "PUNCTUATION_PARAGRAPH_END gl details");
    ll_result_free(res);
    res = check_rules_lang("en", "Hello world. Another sentence.\n\nThird sentence.",
                           "PUNCTUATION_PARAGRAPH_END");
    CHECK(res && ll_result_count(res) == 0, "PUNCTUATION_PARAGRAPH_END no match");
    ll_result_free(res);
    CHECK(ll_engine_find_rule(g_engine, "es", "PUNCTUATION_PARAGRAPH_END", &ri) == LL_ERROR_NOT_FOUND,
          "PUNCTUATION_PARAGRAPH_END absent in es");

    /* LanguageTool 6.8 additions. */
    res = check_rules_lang("en", "heylogin is a service.", "UPPERCASE_SENTENCE_START");
    CHECK(res && ll_result_count(res) == 0, "UPPERCASE_SENTENCE_START heylogin exception");
    ll_result_free(res);
    res = check_rules_lang("en", "Visita example .COM", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "COMMA domain check is case-insensitive");
    ll_result_free(res);
    res = check_rules_lang("en", "Hello world. Visit https://example.com/very/long/path",
                           "PUNCTUATION_PARAGRAPH_END");
    CHECK(res && ll_result_count(res) == 0, "PUNCTUATION_PARAGRAPH_END ignores long URLs");
    ll_result_free(res);
    res = check_rules_lang("en", "Hello world. Visit ftp://x", "PUNCTUATION_PARAGRAPH_END");
    CHECK(res && ll_result_count(res) == 0, "PUNCTUATION_PARAGRAPH_END ignores ftp URLs");
    ll_result_free(res);

    /* Galician 6.8 localized TOO_LONG_SENTENCE message. */
    {
        char long_gl[2048];
        size_t off = 0;
        for (int i = 0; i < 55 && off + 16 < sizeof(long_gl); i++)
            off += (size_t)snprintf(long_gl + off, sizeof(long_gl) - off, "palabra ");
        res = check_rules_lang("gl", long_gl, "TOO_LONG_SENTENCE");
        CHECK(res && ll_result_count(res) >= 1 &&
              ll_result_get(res, 0)->message &&
              strstr(ll_result_get(res, 0)->message, "ten máis de 50 palabras") != NULL,
              "gl TOO_LONG_SENTENCE 6.8 message");
        ll_result_free(res);
    }

    /* Introspection metadata. */
    CHECK(ll_engine_find_rule(g_engine, "es", "DOUBLE_PUNCTUATION", &ri) == LL_OK &&
          strcmp(ri.category_id, "PUNCTUATION") == 0 &&
          strcmp(ri.category_name, "Puntuación") == 0 &&
          ri.type && strcmp(ri.type, "typographical") == 0,
          "DOUBLE_PUNCTUATION introspection");
    CHECK(ll_engine_find_rule(g_engine, "en", "UPPERCASE_SENTENCE_START", &ri) == LL_OK &&
          ri.category_id && strcmp(ri.category_id, "CASING") == 0 &&
          ri.url && strstr(ri.url, "spelling-capital-letters") != NULL,
          "UPPERCASE_SENTENCE_START en metadata");
}




/* grammar-fixes.xml */
static void test_spanish_fixes(void) {
    ll_result *res = check_rules("Halle una función tal que esta sea continua.", "CONTINUA");
    CHECK(res && ll_result_count(res) == 0, "sea continua");
    ll_result_free(res);
    res = check_rules("Otro periódico que continua esa misma nota.", "CONTINUA");
    CHECK(res && ll_result_count(res) == 1, "que continua");
    ll_result_free(res);
}

/* A suggestion that moves the opening question mark includes the orphan
 * mark before the match in the replaced span. */
static void test_opening_sign_span(void) {
    ll_result *res = check_rules("¿Hola, cómo estás?", "HOLA_COMO_ESTAS[1]");
    CHECK(res && ll_result_count(res) == 1, "¿Hola, cómo estás? match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 0 && m->to == strlen("¿Hola, cómo estás?"),
              "¿Hola match includes opening question mark");
        CHECK(m->suggestion_count == 1 && strcmp(m->suggestions[0], "Hola, ¿cómo estás?") == 0,
              "¿Hola suggestion");
    }
    ll_result_free(res);
    res = check_rules("¿Hola, cómo estás, Jorge?", "HOLA_COMO_ESTAS");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 0 &&
          ll_result_get(res, 0)->to == strlen("¿Hola, cómo estás,"),
          "¿Hola vocative match includes opening question mark");
    ll_result_free(res);
    res = check_rules("¡Hola, cómo estás?", "HOLA_COMO_ESTAS[1]");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 2,
          "¡ does not absorb the match for a ¿ suggestion");
    ll_result_free(res);
}

static void test_spanish_agreement(void) {
    static const struct { const char *text, *suggestion; } bad[] = {
        {"Los niños que viven aquí juega en el parque.", "juegan"},
        {"La persona que trabaja con mis hermanos tienen hambre.", "tiene"},
        {"Juan y María juega en el parque.", "juegan"},
        {"Mi hermano y mi hermana vive en Rosario.", "viven"},
        {"Ayer los niños jugaba en el parque.", "jugaban"},
        {"En la plaza los chicos corre todo el día.", "corren"},
        {"Creo que los vecinos sabe la verdad.", "saben"},
        {"Los libros sobre la mesa pertenece a Juan.", "pertenecen"},
        {"La región y el mundo ha perdido a un gran hombre.", "han"},
        {"El café y las colas nos mantiene en pie.", "mantienen"},
        {"Los niños y las niñas juega en el parque.", "juegan"},
        {"Los alumnos y alumnas participa en clase.", "participan"},
        {"Los niños siempre juega en el parque.", "juegan"},
        {"Mis primos nunca viene a visitarnos.", "vienen"},
        {"Ayer unos niños juega en el parque.", "juegan"},
        {"Ayer cada niño juegan en el parque.", "juega"},
        {"Creo que muchos alumnos sabe la verdad.", "saben"},
        {"Los niños que viven y trabajan aquí juega en el parque.", "juegan"},
        {"Unos niños juega en el parque.", "juegan"},
        {"Cada niño juegan en el parque.", "juega"},
        {"Esto significa que la función son continua en el origen.", "es continua"},
        {"Demuestre que la curva son una recta.", "es"},
        {"Es un cuerpo cuya temperatura son constante.", "es constante"},
        {"La intersección de la superficie con el plano son una recta.", "es"},
        {"Es el punto donde la curva cortan al eje.", "corta"},
        {"Ya que los vecinos sabe la verdad, hablemos.", "saben"},
        {"b) La ecuación diferencial tienen una solución.", "tiene"},
        {"18) Los puntos pertenece al plano.", "pertenecen"},
        {"Los vectores es perpendiculares al plano.", "son perpendiculares"},
        {"Las rectas r y s es perpendiculares.", "son perpendiculares"},
        {"Las raíces del polinomio p es números complejos.", "son"},
        {"La energía de la partícula son la mitad del total.", "es"},
        {"El campo a lo largo de cualquier curva de radio r son nulo.", "es nulo"},
        {"Por el teorema anterior, los segmentos es paralelos.", "son paralelos"},
        {"Como la función son derivable, existe el límite.", "es derivable"},
        {"Los puntos de la recta pertenece al plano.", "pertenecen"},
        {"Los empleados de la empresa trabaja de lunes a viernes.", "trabajan"},
        {"Las matrices A y B tiene el mismo rango.", "tienen"},
        {"El campo en el interior de la esfera son nulo.", "es nulo"},
        {"Creo que la masa del péndulo son despreciable.", "es despreciable"},
        {"La norma del vector w son un número positivo.", "es"},
        {"Es una función cuya derivada segunda son negativa.", "es negativa"},
    };
    static const char *const good[] = {
        "Los niños que viven aquí juegan en el parque.",
        "Juan y María juegan en el parque.",
        "A Juan y María le gusta el cine.",
        "Ortega y Gasset escribió mucho.",
        "Los libros que compré los tiene Juan.",
        "Las cosas que hago dice mi madre que están mal.",
        "Las cosas que uno quiere cuestan mucho.",
        "Los países que tienen una tasa fija son pequeños.",
        "Las personas que trabajan aquí puede que vuelvan.",
        "Las preocupaciones se plantearon cuando estos depósitos se encontró que incluyen mercurio.",
        "Los sistemas educativos eran buenos y, si alguna falencia tenían, ya se habían tomado medidas.",
        "Las economías estrella como la India y China están creciendo.",
        "Los niños y las niñas juegan en el parque.",
        "Los alumnos y alumnas participan en clase.",
        "Los niños siempre juegan en el parque.",
        "Mis primos nunca vienen a visitarnos.",
        "Ayer varios niños juegan en el parque.",
        "Ayer cada niño juega en el parque.",
        "Creo que muchos alumnos saben la verdad.",
        "Los niños que viven y trabajan aquí juegan en el parque.",
        "Unos niños juegan en el parque.",
        "Cada niño juega en el parque.",
        "Creo que el matemático y filósofo pensó que era posible.",
        "El crecimiento chino e indio se vuelve más lento.",
        "La flor y nata se une en la aprobación.",
        "Si algún efecto tuvieron las declaraciones, tal vez fue ayudar.",
        "Una imagen similar presentan los nuevos programas.",
        "Otros motivos que explican la popularidad escribe Mohammed.",
        "La gran porción de las especies estarán condenadas.",
        "El dinero que ahorran pueden gastarlo en otra cosa.",
        "El problema que tenemos son los precios.",
        "El año que viene abren la tienda.",
        "La mayoría de los que vinieron aprobaron.",
        "Creo que el 68% de los vecinos creen que no.",
        "Es cierto que el informe van Velzen es claro.",
        "Hoy las políticas interna e internacional importan.",
        "Creo que el problema son los precios.",
        "Creo que los hijos es lo mejor.",
        "Creo que el resto son una mezcla.",
        "Dijo que la entrada son gratis.",
        "Es un cuerpo cuyas caras son planas.",
        "Es una ley cuyo uso recomiendan los médicos.",
        "Hay jueces en cuyas manos está su extradición.",
        "Son tribus cuyo territorio estaban penetrando.",
        "Es un lugar donde cada brisa y cada hoja significaba algo.",
        "b) Los puntos pertenecen al plano.",
        "Dijo que el resultado van a ser tres informes.",
        "Las obras del puente está previsto que terminen en mayo.",
        "Las reglas del juego depende de vos cambiarlas.",
        "Los datos del informe conviene revisarlos.",
        "Los problemas de la empresa hay que resolverlos.",
        "Si los precios q cobra la tienda son altos, no compro.",
        "Creo que la mayoría de los vecinos son buenos.",
        "El resultado son el testimonio y las fotos.",
        "Creo que la causa son la masa del cuerpo, el radio y la altura.",
        "Aquí toda creatividad y toda productividad viene de un lugar.",
        "Creo que el resultado son una serie de problemas.",
        "La mitad de los puntos son interiores.",
        "El eje de las abscisas y el de las ordenadas son perpendiculares.",
        "Tanto la fuerza como la aceleración son constantes.",
        "En este caso, el radio, la altura y la masa son constantes.",
        "La función y su derivada en el punto a son positivas.",
        "La unidad de masa son los kilogramos.",
        "El campo a lo largo de",
        "Las rectas r y",
        "Por el teorema,",
        "b)",
        "Es un cuerpo cuya",
        "La intersección de la superficie con",
        "La intersección del",
        "Los niños que",
        "Juan y",
        "Ayer",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        ll_result *res = check_rules(bad[i].text, "SUJETO_VERBO_CONCORDANCIA");
        CHECK(res && ll_result_count(res) == 1 &&
              result_has_suggestion(res, "SUJETO_VERBO_CONCORDANCIA", bad[i].suggestion), bad[i].text);
        ll_result_free(res);
    }
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        ll_result *res = check_rules(good[i], "SUJETO_VERBO_CONCORDANCIA");
        CHECK(res && ll_result_count(res) == 0, good[i]);
        ll_result_free(res);
    }
}

static void test_french_native_rules(void) {
    static const char *const ids[] = {
        "COMMA_PARENTHESIS_WHITESPACE", "DOUBLE_PUNCTUATION", "WHITESPACE_RULE",
        "UPPERCASE_SENTENCE_START",     "SENTENCE_WHITESPACE", "UNPAIRED_BRACKETS",
        "TOO_LONG_SENTENCE",           "TOO_LONG_PARAGRAPH",  "FR_SIMPLE_REPLACE_SIMPLE",
        "FR_COMPOUNDS",                "FR_REPEATEDWORDS",    "FRENCH_WHITESPACE",
        "FRENCH_WHITESPACE_STRICT"};
    ll_rule_info ri = LL_RULE_INFO_INIT;
    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
        CHECK(ll_engine_find_rule(g_engine, "fr", ids[i], &ri) == LL_OK, ids[i]);
    size_t nrules = 0;
    CHECK(ll_engine_rule_count(g_engine, "fr", &nrules) == LL_OK && nrules == 6998,
          "fr rule count includes native rules");
    CHECK(ll_engine_find_rule(g_engine, "fr", "TOO_LONG_PARAGRAPH", &ri) == LL_OK &&
          ri.default_off == 1 && ri.picky == 1, "fr TOO_LONG_PARAGRAPH metadata");
    CHECK(ll_engine_find_rule(g_engine, "fr", "FRENCH_WHITESPACE_STRICT", &ri) == LL_OK &&
          ri.default_off == 1 && ri.picky == 1, "fr FRENCH_WHITESPACE_STRICT metadata");
    CHECK(ll_engine_find_rule(g_engine, "fr", "FRENCH_WHITESPACE", &ri) == LL_OK &&
          ri.default_off == 0 && ri.picky == 0 &&
          strcmp(ri.category_id, "MISC") == 0 &&
          strcmp(ri.category_name, "Règles de base") == 0,
          "fr FRENCH_WHITESPACE metadata");
    CHECK(ll_engine_find_rule(g_engine, "fr", "TOO_LONG_SENTENCE", &ri) == LL_OK &&
          strcmp(ri.name, "Lisibilité\xC2\xA0: la phrase contient plus de 40 mots") == 0,
          "fr TOO_LONG_SENTENCE metadata description");
    CHECK(ll_engine_find_rule(g_engine, "fr", "TOO_LONG_PARAGRAPH", &ri) == LL_OK &&
          strcmp(ri.name, "Lisibilité : le paragraphe contient plus de 220 mots") == 0,
          "fr TOO_LONG_PARAGRAPH metadata description");

    ll_result *res = check_rules_lang("fr", "Bonjour , monde.", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 7 &&
          ll_result_get(res, 0)->to == 9 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], ",") == 0 &&
          strcmp(ll_result_get(res, 0)->message,
                 "Insérez une espace après la virgule et non avant.") == 0,
          "fr COMMA space before comma");
    ll_result_free(res);
    /* French constructs CommaWhitespaceRule with quotesWhitespace=false. */
    res = check_rules_lang("fr", "Il a dit \" , bonjour\".", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1, "fr COMMA no quote whitespace check");
    ll_result_free(res);
    res = check_rules_lang("fr", "Bonjour,monde.", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], ", monde") == 0,
          "fr COMMA missing space");
    ll_result_free(res);

    res = check_rules_lang("fr", "Oui.. non.", "DOUBLE_PUNCTUATION");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 3 &&
          ll_result_get(res, 0)->to == 5 && ll_result_get(res, 0)->suggestion_count == 2 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], ".") == 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[1], "…") == 0 &&
          strcmp(ll_result_get(res, 0)->message, "Deux points consécutifs") == 0,
          "fr DOUBLE_PUNCTUATION");
    ll_result_free(res);
    res = check_rules_lang("fr", "Bonjour,, monde.", "DOUBLE_PUNCTUATION");
    CHECK(res && ll_result_count(res) == 1 &&
          strcmp(ll_result_get(res, 0)->message, "Deux virgules consécutives") == 0,
          "fr DOUBLE_PUNCTUATION commas");
    ll_result_free(res);

    res = check_rules_lang("fr", "x  y", "WHITESPACE_RULE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 1 &&
          ll_result_get(res, 0)->to == 3 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], " ") == 0 &&
          strcmp(ll_result_get(res, 0)->message,
                 "Faute de frappe possible : une espace est répétée") == 0,
          "fr WHITESPACE_RULE");
    ll_result_free(res);
    res = check_rules_lang("fr", "x\r\n  y", "WHITESPACE_RULE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 3 &&
          ll_result_get(res, 0)->to == 5 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], " ") == 0,
          "fr WHITESPACE_RULE CRLF");
    ll_result_free(res);
    res = check_rules_lang("fr", "x\n\n  y", "WHITESPACE_RULE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 3 &&
          ll_result_get(res, 0)->to == 5,
          "fr WHITESPACE_RULE blank line");
    ll_result_free(res);
    res = check_rules_lang("fr", "x\n\t  y", "WHITESPACE_RULE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 3 &&
          ll_result_get(res, 0)->to == 5 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], " ") == 0,
          "fr WHITESPACE_RULE tab indentation");
    ll_result_free(res);
    res = check_rules_lang("fr", "x\n\t y", "WHITESPACE_RULE");
    CHECK(res && ll_result_count(res) == 0, "fr WHITESPACE_RULE tab plus one space");
    ll_result_free(res);
    res = check_rules_lang("fr", "Bonjour.\r\n  Monde.", "WHITESPACE_RULE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 10 &&
          ll_result_get(res, 0)->to == 12,
          "fr WHITESPACE_RULE CRLF after sentence");
    ll_result_free(res);

    res = check_rules_lang("fr", "bonjour. monde.", "UPPERCASE_SENTENCE_START");
    CHECK(res && ll_result_count(res) == 2 && ll_result_get(res, 0)->from == 0 &&
          ll_result_get(res, 0)->to == 7 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Bonjour") == 0 &&
          strcmp(ll_result_get(res, 0)->message,
                 "Cette phrase ne commence pas par une majuscule.") == 0 &&
          ll_result_get(res, 0)->short_message &&
          strcmp(ll_result_get(res, 0)->short_message, "Majuscules") == 0,
          "fr UPPERCASE_SENTENCE_START");
    ll_result_free(res);
    res = check_rules_lang("fr", "x86 est un processeur.", "UPPERCASE_SENTENCE_START");
    CHECK(res && ll_result_count(res) == 0, "fr UPPERCASE_SENTENCE_START exception");
    ll_result_free(res);

    res = check_rules_lang("fr", "Bonjour!Monde.", "SENTENCE_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 8 &&
          ll_result_get(res, 0)->to == 13 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], " Monde") == 0 &&
          strcmp(ll_result_get(res, 0)->message, "Ajoutez une espace entre les phrases.") == 0,
          "fr SENTENCE_WHITESPACE");
    ll_result_free(res);
    res = check_rules_lang("fr", "Bonjour. Monde.", "SENTENCE_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "fr SENTENCE_WHITESPACE no match");
    ll_result_free(res);

    res = check_rules_lang("fr", "Bonjour monde).", "UNPAIRED_BRACKETS");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 13 &&
          ll_result_get(res, 0)->to == 14 &&
          strcmp(ll_result_get(res, 0)->message,
                 "Pas de correspondance fermante ou ouvrante pour le caractère « ( »") == 0,
          "fr UNPAIRED_BRACKETS");
    ll_result_free(res);
    res = check_rules_lang("fr", "(a) [b] {c}", "UNPAIRED_BRACKETS");
    CHECK(res && ll_result_count(res) == 0, "fr UNPAIRED_BRACKETS balanced");
    ll_result_free(res);

    char long_sent[512];
    size_t p = 0;
    for (int i = 0; i < 45; i++)
        p += (size_t)snprintf(long_sent + p, sizeof(long_sent) - p, "%smot", i ? " " : "");
    snprintf(long_sent + p, sizeof(long_sent) - p, ".");
    res = check_rules_lang("fr", long_sent, "TOO_LONG_SENTENCE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 0 &&
          ll_result_get(res, 0)->to == strlen(long_sent) &&
          strstr(ll_result_get(res, 0)->message, "plus de 40 mots") != NULL,
          "fr TOO_LONG_SENTENCE");
    ll_result_free(res);
    res = check_rules_lang("fr", "Une phrase courte.", "TOO_LONG_SENTENCE");
    CHECK(res && ll_result_count(res) == 0, "fr TOO_LONG_SENTENCE no match");
    ll_result_free(res);

    char long_para[2048];
    p = 0;
    for (int i = 0; i < 230; i++)
        p += (size_t)snprintf(long_para + p, sizeof(long_para) - p, "%smot", i ? " " : "");
    snprintf(long_para + p, sizeof(long_para) - p, ".");
    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *para_rules[1] = {"TOO_LONG_PARAGRAPH"};
    opts.rules = para_rules;
    opts.rule_count = 1;
    opts.include_picky = 1;
    res = NULL;
    CHECK(ll_check(g_engine, "fr", long_para, &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 0, "fr TOO_LONG_PARAGRAPH disabled by default");
    ll_result_free(res);
    res = NULL;
    opts.include_disabled = 1;
    CHECK(ll_check(g_engine, "fr", long_para, &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 1 &&
          strstr(ll_result_get(res, 0)->message, "plus de 220 mots") != NULL,
          "fr TOO_LONG_PARAGRAPH include_disabled");
    ll_result_free(res);

    res = check_rules_lang("fr", "jai un problème.", "FR_SIMPLE_REPLACE_SIMPLE");
    CHECK(res && ll_result_count(res) == 1 &&
          strcmp(ll_result_get(res, 0)->rule_id, "FR_SIMPLE_REPLACE_SIMPLE_JAI") == 0 &&
          ll_result_get(res, 0)->from == 0 && ll_result_get(res, 0)->to == 3 &&
          ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "j'ai") == 0 &&
          strcmp(ll_result_get(res, 0)->message, "Vouliez-vous dire « j'ai » ?") == 0 &&
          ll_result_get(res, 0)->short_message &&
          strcmp(ll_result_get(res, 0)->short_message, "Mot incorrect") == 0,
          "fr FR_SIMPLE_REPLACE_SIMPLE jai");
    ll_result_free(res);
    res = check_rules_lang("fr", "ca va.", "FR_SIMPLE_REPLACE_SIMPLE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 2 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "ça") == 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[1], "CA") == 0 &&
          strcmp(ll_result_get(res, 0)->message, "Vouliez-vous dire « ça » ?") == 0,
          "fr FR_SIMPLE_REPLACE_SIMPLE ca");
    ll_result_free(res);
    res = check_rules_lang("fr", "CA va.", "FR_SIMPLE_REPLACE_SIMPLE");
    CHECK(res && ll_result_count(res) == 0, "fr FR_SIMPLE_REPLACE_SIMPLE ignores tagged CA");
    ll_result_free(res);

    res = check_rules_lang("fr", "C'est pile poil.", "FR_COMPOUNDS");
    CHECK(res && ll_result_count(res) == 1 &&
          strcmp(ll_result_get(res, 0)->rule_id, "FR_COMPOUNDS_PILE_POIL") == 0 &&
          ll_result_get(res, 0)->from == 6 && ll_result_get(res, 0)->to == 15 &&
          ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "pile-poil") == 0 &&
          strcmp(ll_result_get(res, 0)->message, "Écrivez avec un trait d’union.") == 0 &&
          strcmp(ll_result_get(res, 0)->short_message, "Erreur de trait d’union") == 0,
          "fr FR_COMPOUNDS");
    ll_result_free(res);
    res = check_rules_lang("fr", "un pile-poil.", "FR_COMPOUNDS");
    CHECK(res && ll_result_count(res) == 0, "fr FR_COMPOUNDS correct form");
    ll_result_free(res);
    res = check_rules_lang("fr", "Pile poil.", "FR_COMPOUNDS");
    CHECK(res && ll_result_count(res) == 1 &&
          strcmp(ll_result_get(res, 0)->rule_id, "FR_COMPOUNDS_PILE_POIL") == 0 &&
          ll_result_get(res, 0)->from == 0 && ll_result_get(res, 0)->to == 9 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Pile-poil") == 0,
          "fr FR_COMPOUNDS sentence-start capitalization");
    ll_result_free(res);
    res = check_rules_lang("fr", "Primo accédant.", "FR_COMPOUNDS");
    CHECK(res && ll_result_count(res) == 1 &&
          strcmp(ll_result_get(res, 0)->rule_id, "FR_COMPOUNDS_PRIMO_ACCÉDANT") == 0 &&
          ll_result_get(res, 0)->from == 0 &&
          ll_result_get(res, 0)->to == (size_t)strlen("Primo accédant") &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Primo-accédant") == 0,
          "fr FR_COMPOUNDS sentence-start accented");
    ll_result_free(res);
    res = check_rules_lang("fr", "Argelès Gazost.", "FR_COMPOUNDS");
    CHECK(res && ll_result_count(res) == 1 &&
          strcmp(ll_result_get(res, 0)->rule_id, "FR_COMPOUNDS_ARGELÈS_GAZOST") == 0 &&
          ll_result_get(res, 0)->from == 0 &&
          ll_result_get(res, 0)->to == (size_t)strlen("Argelès Gazost") &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Argelès-Gazost") == 0,
          "fr FR_COMPOUNDS proper noun offset");
    ll_result_free(res);

    res = check_rules_lang("fr", "Il a notamment raison. Elle a notamment tort.",
                           "FR_REPEATEDWORDS");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 30 &&
          ll_result_get(res, 0)->to == 39 && ll_result_get(res, 0)->suggestion_count == 5 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "particulièrement") == 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[4], "spécifiquement") == 0 &&
          strcmp(ll_result_get(res, 0)->short_message, "Style : Mot répété") == 0,
          "fr FR_REPEATEDWORDS");
    ll_result_free(res);
    res = check_rules_lang("fr", "Elle est géniale. Elle est géniale.", "FR_REPEATEDWORDS");
    CHECK(res && ll_result_count(res) == 1 &&
          result_has_suggestion(res, "FR_REPEATEDWORDS", "maline") &&
          result_has_suggestion(res, "FR_REPEATEDWORDS", "phénoménale"),
          "fr FR_REPEATEDWORDS synthesis");
    ll_result_free(res);

    res = check_rules_lang("fr", "Bonjour?", "FRENCH_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 0 &&
          ll_result_get(res, 0)->to == 8 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Bonjour\u202F?") == 0 &&
          strcmp(ll_result_get(res, 0)->message,
                 "Le point d'interrogation est précédé d'une espace fine insécable.") == 0 &&
          strcmp(ll_result_get(res, 0)->short_message, "Insérer une espace insécable") == 0,
          "fr FRENCH_WHITESPACE question");
    ll_result_free(res);
    res = check_rules_lang("fr", "Bonjour:", "FRENCH_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Bonjour\u00A0:") == 0,
          "fr FRENCH_WHITESPACE colon");
    ll_result_free(res);
    res = check_rules_lang("fr", "«Bonjour»", "FRENCH_WHITESPACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "«\u00A0Bonjour\u00A0»") == 0,
          "fr FRENCH_WHITESPACE quotes");
    ll_result_free(res);
    res = check_rules_lang("fr", "Bonjour ?", "FRENCH_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "fr FRENCH_WHITESPACE accepts regular space");
    ll_result_free(res);
    res = check_rules_lang("fr", "http://example.com", "FRENCH_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "fr FRENCH_WHITESPACE URL");
    ll_result_free(res);
    res = check_rules_lang("fr", "12:30", "FRENCH_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "fr FRENCH_WHITESPACE time");
    ll_result_free(res);
    res = check_rules_lang("fr", "Bonjour :-)", "FRENCH_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "fr FRENCH_WHITESPACE smiley");
    ll_result_free(res);
    res = check_rules_lang("fr", "AA:BB:CC", "FRENCH_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "fr FRENCH_WHITESPACE uppercase MAC");
    ll_result_free(res);
    res = check_rules_lang("fr", "x:d", "FRENCH_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "fr FRENCH_WHITESPACE lowercase smiley");
    ll_result_free(res);
    res = check_rules_lang("fr", "x:-d", "FRENCH_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "fr FRENCH_WHITESPACE lowercase hyphen smiley");
    ll_result_free(res);
    res = check_rules_lang("fr", "snews:foo", "FRENCH_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "fr FRENCH_WHITESPACE snews URL scheme");
    ll_result_free(res);

    ll_check_options_init(&opts);
    const char *strict_rules[1] = {"FRENCH_WHITESPACE_STRICT"};
    opts.rules = strict_rules;
    opts.rule_count = 1;
    opts.include_picky = 1;
    opts.include_disabled = 1;
    res = NULL;
    CHECK(ll_check(g_engine, "fr", "Bonjour ?", &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 7 &&
          ll_result_get(res, 0)->to == 9 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "\u202F?") == 0,
          "fr FRENCH_WHITESPACE_STRICT regular space");
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(g_engine, "fr", "Bonjour\u202F?", &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 0, "fr FRENCH_WHITESPACE_STRICT narrow nbsp accepted");
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(g_engine, "fr", "Bonjour?", &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 0, "fr FRENCH_WHITESPACE_STRICT missing space ignored");
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(g_engine, "fr", ":d", &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 0, "fr FRENCH_WHITESPACE_STRICT lowercase smiley");
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(g_engine, "fr", "x :d", &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 0, "fr FRENCH_WHITESPACE_STRICT lowercase smiley after space");
    ll_result_free(res);
}

static void test_english_curated_suggestions(void) {
    struct { const char *word; const char *s0; const char *s1; } cases[] = {
        {"english", "English", NULL},
        {"spanish", "Spanish", NULL},
        {"Profileration", "Proliferation", NULL},
        {"Unecessary", "Unnecessary", NULL},
        {"Hongkong", "Hong Kong", NULL},
        {"uncompliant", "non-compliant", NULL},
        {"Quillbots", "QuillBot's", "QuillBot"},
        {"tv", "TV", "to"},
        {"jist", "just", "gist"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ll_result *res = check_rules_lang("en", cases[i].word, "MORFOLOGIK_RULE_EN_US");
        CHECK(res && ll_result_count(res) == 1, "English curated suggestion match");
        if (res && ll_result_count(res) == 1) {
            const ll_match *m = ll_result_get(res, 0);
            size_t want = cases[i].s1 ? 2 : 1;
            CHECK(m->suggestion_count == want, "English curated suggestion count");
            if (m->suggestion_count == want) {
                CHECK(strcmp(m->suggestions[0], cases[i].s0) == 0,
                      "English curated suggestion first");
                if (want == 2)
                    CHECK(strcmp(m->suggestions[1], cases[i].s1) == 0,
                          "English curated suggestion second");
            }
        }
        ll_result_free(res);
    }
    /* LanguageTool 6.8 curated suggestions / getOnlySuggestions. */
    struct { const char *word; const char *first; } lt68[] = {
        {"defenate", "definite"},
        {"defenately", "definitely"},
        {"admittably", "admittedly"},
        {"european", "European"},
        {"europeans", "Europeans"},
        {"forseeable", "foreseeable"},
        {"unforseeable", "unforeseeable"},
        {"forseeably", "foreseeably"},
        {"unforseeably", "unforeseeably"},
        {"uninspirational", "uninspiring"},
        {"Admittingly", "Admittedly"},
    };
    for (size_t i = 0; i < sizeof(lt68) / sizeof(lt68[0]); i++) {
        ll_result *r = check_rules_lang("en", lt68[i].word, "MORFOLOGIK_RULE_EN_US");
        CHECK(r && ll_result_count(r) == 1, "English 6.8 suggestion match");
        if (r && ll_result_count(r) == 1) {
            const ll_match *m = ll_result_get(r, 0);
            CHECK(m->suggestion_count >= 1 &&
                  strcmp(m->suggestions[0], lt68[i].first) == 0,
                  "English 6.8 suggestion first");
        }
        ll_result_free(r);
    }
    ll_result *vox = check_rules_lang("en", "vox", "MORFOLOGIK_RULE_EN_US");
    CHECK(vox && ll_result_count(vox) == 1, "English vox suggestion match");
    if (vox && ll_result_count(vox) == 1) {
        const ll_match *m = ll_result_get(vox, 0);
        int has_ovh = 0, pos_vue = -1, pos_tvos = -1;
        for (size_t k = 0; k < m->suggestion_count; k++) {
            if (strcmp(m->suggestions[k], "OVH") == 0) has_ovh = 1;
            if (strcmp(m->suggestions[k], "Vue") == 0) pos_vue = (int)k;
            if (strcmp(m->suggestions[k], "tvOS") == 0) pos_tvos = (int)k;
        }
        CHECK(!has_ovh, "English vox excludes OVH (no case-folded transposition)");
        CHECK(pos_vue >= 0 && pos_tvos >= 0 && pos_vue < pos_tvos,
              "English plain suggestions use lexical order (Vue before tvOS)");
    }
    ll_result_free(vox);
}

static void test_english_suggestion_filter(void) {
    char tmpl[] = "/tmp/ll-en-filter-rules-XXXXXX";
    int fd = mkstemp(tmpl);
    CHECK(fd >= 0, "en filter mkstemp");
    if (fd < 0) return;
    const char *xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<rules>\n"
        " <category id=\"FILTER_CAT\" name=\"Filter\">\n"
        "  <rule id=\"FILTER_NT\" name=\"Filter n't\">\n"
        "   <pattern><token>n't</token></pattern>\n"
        "   <message>msg</message>\n"
        "   <suggestion>not</suggestion>\n"
        "   <suggestion>n’t</suggestion>\n"
        "   <suggestion>n't</suggestion>\n"
        "   <suggestion> not</suggestion>\n"
        "  </rule>\n"
        "  <rule id=\"FILTER_APOS\" name=\"Filter apostrophe\">\n"
        "   <pattern><token>'</token><token>cause</token></pattern>\n"
        "   <message>msg</message>\n"
        "   <suggestion>because</suggestion>\n"
        "   <suggestion>'because</suggestion>\n"
        "   <suggestion>’because</suggestion>\n"
        "   <suggestion> because</suggestion>\n"
        "  </rule>\n"
        " </category>\n"
        "</rules>\n";
    CHECK(write(fd, xml, strlen(xml)) == (ssize_t)strlen(xml), "write en filter rules");
    close(fd);
    ll_engine *e = NULL;
    CHECK(ll_engine_new(&e) == LL_OK, "en filter engine_new");
    if (e) {
        CHECK(ll_engine_load_language(e, "en", NULL) == LL_OK, "en filter load en");
        CHECK(ll_engine_load_rules_file(e, "en", tmpl) == LL_OK, "en filter load rules");
        ll_check_options o;
        ll_check_options_init(&o);
        const char *nt_rules[1] = {"FILTER_NT"};
        o.rules = nt_rules;
        o.rule_count = 1;
        ll_result *r = NULL;
        CHECK(ll_check_sentence(e, "en", "n't", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 1 && ll_result_get(r, 0)->suggestion_count == 4 &&
              strcmp(ll_result_get(r, 0)->suggestions[0], " not") == 0 &&
              strcmp(ll_result_get(r, 0)->suggestions[1], "n’t") == 0 &&
              strcmp(ll_result_get(r, 0)->suggestions[2], "n't") == 0 &&
              strcmp(ll_result_get(r, 0)->suggestions[3], "  not") == 0,
              "English n't suggestion adjustment");
        ll_result_free(r);
        r = NULL;
        o.max_suggestions = 1;
        CHECK(ll_check_sentence(e, "en", "n't", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 1 && ll_result_get(r, 0)->suggestion_count == 1 &&
              strcmp(ll_result_get(r, 0)->suggestions[0], " not") == 0,
              "English filter before max_suggestions truncation");
        ll_result_free(r);
        r = NULL;
        ll_check_options_init(&o);
        const char *apos_rules[1] = {"FILTER_APOS"};
        o.rules = apos_rules;
        o.rule_count = 1;
        CHECK(ll_check_sentence(e, "en", "'cause", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 1 && ll_result_get(r, 0)->suggestion_count == 3 &&
              strcmp(ll_result_get(r, 0)->suggestions[0], " because") == 0 &&
              strcmp(ll_result_get(r, 0)->suggestions[1], "'because") == 0 &&
              strcmp(ll_result_get(r, 0)->suggestions[2], "’because") == 0,
              "English apostrophe suggestion adjustment and dedupe");
        ll_result_free(r);
        ll_engine_free(e);
    }
    unlink(tmpl);
}

static void test_rule_priorities(void) {
    CHECK(ll_base_priority_for_id("TOO_LONG_SENTENCE") == -101 &&
          ll_base_priority_for_id("too_long_sentence") == -101 &&
          ll_base_priority_for_id("REPETITIONS_STYLE") == -55 &&
          ll_base_priority_for_id("MY_STYLE_RULE") == -50 &&
          ll_base_priority_for_id("OTHER") == 0, "base rule priorities");

    ll_rule r;
    memset(&r, 0, sizeof(r));
    r.category_id = (char *)"TYPOS";
    r.id = (char *)"MORFOLOGIK_RULE_ES";
    r.type = (char *)"misspelling";
    CHECK(ll_rule_priority(g_lang, &r) == -100, "Spanish spelling priority");
    r.id = (char *)"CONFUSIONS2";
    CHECK(ll_rule_priority(g_lang, &r) == 50, "Spanish CONFUSIONS2 priority");
    r.id = (char *)"ES_SIMPLE_REPLACE_SIMPLE_X";
    CHECK(ll_rule_priority(g_lang, &r) == 30, "Spanish simple replace prefix priority");
    r.id = (char *)"AI_ES_HYDRA_LEO_X";
    CHECK(ll_rule_priority(g_lang, &r) == -101, "Spanish AI_ES_HYDRA_LEO priority");
    r.id = (char *)"AI_ES_GGEC_REPLACEMENT_OTHER";
    CHECK(ll_rule_priority(g_lang, &r) == -300, "Spanish AI_ES_GGEC replacement priority");
    r.id = (char *)"AI_ES_GGEC_OTHER";
    CHECK(ll_rule_priority(g_lang, &r) == 0, "Spanish AI_ES_GGEC other priority");
    r.id = (char *)"ES_MULTITOKEN_SPELLING_X";
    CHECK(ll_rule_priority(g_lang, &r) == -95, "Spanish multitoken spelling priority");
    r.id = (char *)"REPETITIONS_STYLE";
    CHECK(ll_rule_priority(g_lang, &r) == -50, "Spanish REPETITIONS_STYLE map priority");
    r.id = (char *)"CUSTOM";
    r.category_id = (char *)"OTHER";
    r.priority = 7;
    CHECK(ll_rule_priority(g_lang, &r) == 7, "explicit prio fallback");
    r.type = (char *)"style";
    CHECK(ll_rule_priority(g_lang, &r) == 7, "explicit prio precedes style default");

    memset(&r, 0, sizeof(r));
    r.category_id = (char *)"OTHER";
    r.id = (char *)"TOO_LONG_PARAGRAPH";
    r.type = (char *)"grammar";
    CHECK(ll_rule_priority(g_gl, &r) == -15, "Galician TOO_LONG_PARAGRAPH priority");
    r.id = (char *)"HUNSPELL_RULE";
    CHECK(ll_rule_priority(g_gl, &r) == -50, "Galician HUNSPELL_RULE priority");
    r.id = (char *)"TOO_LONG_SENTENCE_60";
    CHECK(ll_rule_priority(g_gl, &r) == -1004, "Galician TOO_LONG_SENTENCE_60 priority");
    r.id = (char *)"TOO_LONG_SENTENCE";
    CHECK(ll_rule_priority(g_gl, &r) == -101, "Galician base fallback priority");
    r.id = (char *)"MY_STYLE_RULE";
    CHECK(ll_rule_priority(g_gl, &r) == -50, "Galician base STYLE priority");

    memset(&r, 0, sizeof(r));
    r.category_id = (char *)"OTHER";
    r.type = (char *)"grammar";
    r.id = (char *)"MORFOLOGIK_RULE_EN_US";
    CHECK(ll_rule_priority(g_en, &r) == -10, "English spelling priority");
    r.id = (char *)"PRP_VBZ";
    CHECK(ll_rule_priority(g_en, &r) == -2, "English PRP_VBZ priority");
    r.id = (char *)"EN_COMPOUNDS_X";
    CHECK(ll_rule_priority(g_en, &r) == 2, "English EN_COMPOUNDS prefix priority");
    r.id = (char *)"CONFUSION_RULE_X";
    CHECK(ll_rule_priority(g_en, &r) == -20, "English CONFUSION_RULE prefix priority");
    r.id = (char *)"EN_UPPER_CASE_NGRAM";
    CHECK(ll_rule_priority(g_en, &r) == -12, "English upper case ngram priority");
    r.id = (char *)"AI_SPELLING_RULE_X";
    CHECK(ll_rule_priority(g_en, &r) == -9, "English AI_SPELLING_RULE priority");
    r.id = (char *)"EN_GB_SIMPLE_REPLACE_X";
    CHECK(ll_rule_priority(g_en, &r) == -5, "English GB simple replace priority");
    r.id = (char *)"QB_EN_OXFORD";
    CHECK(ll_rule_priority(g_en, &r) == -51, "English QB_EN_OXFORD priority");
    r.id = (char *)"EN_SIMPLE_REPLACE_GRAMME";
    CHECK(ll_rule_priority(g_en, &r) == -49, "English GRAMME priority");
    r.id = (char *)"EN_SIMPLE_REPLACE_OTHER";
    CHECK(ll_rule_priority(g_en, &r) == 0, "English simple replace other priority");
    r.id = (char *)"AI_HYDRA_LEO_MISSING_COMMA";
    CHECK(ll_rule_priority(g_en, &r) == -51, "English hydra missing comma priority");
    r.id = (char *)"AI_HYDRA_LEO_CP_YOU_YOUARE_X";
    CHECK(ll_rule_priority(g_en, &r) == -1, "English hydra CP you priority");
    r.id = (char *)"AI_HYDRA_LEO_CP_X";
    CHECK(ll_rule_priority(g_en, &r) == 2, "English hydra CP priority");
    r.id = (char *)"AI_HYDRA_LEO_MISSING_TO_X";
    CHECK(ll_rule_priority(g_en, &r) == -14, "English hydra missing to priority");
    r.id = (char *)"AI_HYDRA_LEO_OTHER";
    CHECK(ll_rule_priority(g_en, &r) == -11, "English hydra other priority");
    r.id = (char *)"AI_EN_LECTOR_X";
    CHECK(ll_rule_priority(g_en, &r) == -11, "English AI_EN_LECTOR priority");
    r.id = (char *)"EN_FOR_SPANISH_SPEAKERS_FALSE_FRIENDS";
    CHECK(ll_rule_priority(g_en, &r) == -21, "English false friends priority");
    r.id = (char *)"REPETITIONS_STYLE";
    CHECK(ll_rule_priority(g_en, &r) == -51, "English REPETITIONS_STYLE map priority");
    r.id = (char *)"MY_CUSTOM_RULE";
    r.category_id = (char *)"STYLE";
    r.type = (char *)"style";
    CHECK(ll_rule_priority(g_en, &r) == -50, "English default style priority");

    ll_language fake_gb;
    memset(&fake_gb, 0, sizeof(fake_gb));
    fake_gb.code = (char *)"en-GB";
    fake_gb.ops = g_en->ops;
    r.id = (char *)"OXFORD_SPELLING_IZE";
    r.category_id = (char *)"OTHER";
    r.type = (char *)"grammar";
    CHECK(ll_language_priority_for_id(&fake_gb, "OXFORD_SPELLING_IZE") == -22,
          "en-GB British priority map");
    CHECK(ll_language_priority_for_id(&fake_gb, "PRP_VBZ") == -2,
          "en-GB falls back to English priorities");
}

static void test_temp_off_rules(void) {
    ll_rule_info ri = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(g_engine, "en", "HE_QUESTION", &ri) == LL_OK &&
          ri.default_off == 1, "temp_off rule marked default_off");
    ll_result *res = NULL;
    CHECK(ll_check(g_engine, "en", "he question is whether we can extract whatever equation...",
                   NULL, &res) == LL_OK && res, "temp_off check default");
    int has_he_question = 0, has_upper = 0;
    for (size_t i = 0; res && i < ll_result_count(res); i++) {
        const ll_match *m = ll_result_get(res, i);
        if (strncmp(m->rule_id, "HE_QUESTION", 11) == 0) has_he_question = 1;
        if (strcmp(m->rule_id, "UPPERCASE_SENTENCE_START") == 0) has_upper = 1;
    }
    CHECK(res && !has_he_question, "temp_off rule excluded by default");
    CHECK(res && has_upper, "uppercase sentence start still runs");
    ll_result_free(res);
    res = NULL;
    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *rules[1] = {"HE_QUESTION"};
    opts.rules = rules;
    opts.rule_count = 1;
    opts.include_disabled = 1;
    CHECK(ll_check(g_engine, "en", "he question is whether we can extract whatever equation...",
                   &opts, &res) == LL_OK && res && ll_result_count(res) == 1 &&
          strncmp(ll_result_get(res, 0)->rule_id, "HE_QUESTION", 11) == 0,
          "temp_off rule enabled with include_disabled");
    ll_result_free(res);
}

static void test_overlap_priority(void) {
    /* Built-in Spanish tie: same priority and length -> later match wins
     * (CleanOverlappingFilter), matching JLanguageTool 6.8. */
    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *diac_rules[2] = {"DIACRITICS_01", "DIACRITICS_02"};
    opts.rules = diac_rules;
    opts.rule_count = 2;
    ll_result *res = NULL;
    CHECK(ll_check(g_engine, "es", "Capitulo 3.", &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 1 &&
          strcmp(ll_result_get(res, 0)->rule_id, "DIACRITICS_02[3]") == 0,
          "overlap filter picks later equal-priority match");
    ll_result_free(res);
    res = NULL;
    ll_check_options_init(&opts);
    opts.rules = diac_rules;
    opts.rule_count = 2;
    opts.keep_overlapping_matches = 1;
    CHECK(ll_check(g_engine, "es", "Capitulo 3.", &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 2 &&
          strcmp(ll_result_get(res, 0)->rule_id, "DIACRITICS_01[2]") == 0 &&
          strcmp(ll_result_get(res, 1)->rule_id, "DIACRITICS_02[3]") == 0,
          "keep_overlapping_matches keeps both matches");
    ll_result_free(res);

    char tmpl[] = "/tmp/ll-overlap-rules-XXXXXX";
    int fd = mkstemp(tmpl);
    CHECK(fd >= 0, "overlap rules mkstemp");
    if (fd < 0) return;
    const char *xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<rules>\n"
        " <category id=\"OVL_CAT\" name=\"Overlap\" prio=\"10\">\n"
        "  <rule id=\"OVL_A\" name=\"A\" prio=\"5\">\n"
        "   <pattern><token>alpha</token></pattern>\n"
        "   <message><suggestion>A</suggestion></message>\n"
        "  </rule>\n"
        "  <rule id=\"OVL_B\" name=\"B\" prio=\"3\">\n"
        "   <pattern><token>alpha</token></pattern>\n"
        "   <message><suggestion>B</suggestion></message>\n"
        "  </rule>\n"
        "  <rule id=\"OVL_CAT_PRIO\" name=\"Cat prio\">\n"
        "   <pattern><token>omega</token></pattern>\n"
        "   <message><suggestion>CAT</suggestion></message>\n"
        "  </rule>\n"
        "  <rule id=\"OVL_CAT_OVERRIDE\" name=\"Cat override\" prio=\"1\">\n"
        "   <pattern><token>omega</token></pattern>\n"
        "   <message><suggestion>LOW</suggestion></message>\n"
        "  </rule>\n"
        "  <rulegroup id=\"OVL_GROUP\" name=\"Group\" prio=\"8\">\n"
        "   <rule>\n"
        "    <pattern><token>beta</token></pattern>\n"
        "    <message><suggestion>G1</suggestion></message>\n"
        "   </rule>\n"
        "   <rule>\n"
        "    <pattern><token>beta</token></pattern>\n"
        "    <message><suggestion>G2</suggestion></message>\n"
        "   </rule>\n"
        "  </rulegroup>\n"
        "  <rule id=\"OVL_PICKY\" name=\"Picky\" tags=\"picky\" prio=\"100\">\n"
        "   <pattern><token>gamma</token></pattern>\n"
        "   <message><suggestion>PICKY</suggestion></message>\n"
        "  </rule>\n"
        "  <rule id=\"OVL_NORMAL\" name=\"Normal\" prio=\"1\">\n"
        "   <pattern><token>gamma</token></pattern>\n"
        "   <message><suggestion>NORMAL</suggestion></message>\n"
        "  </rule>\n"
        "  <rule id=\"OVL_LONG\" name=\"Long\" prio=\"2\">\n"
        "   <pattern><token>delta</token><token>epsilon</token></pattern>\n"
        "   <message><suggestion>LONG</suggestion></message>\n"
        "  </rule>\n"
        "  <rule id=\"OVL_SHORT\" name=\"Short\" prio=\"2\">\n"
        "   <pattern><token>delta</token></pattern>\n"
        "   <message><suggestion>SHORT</suggestion></message>\n"
        "  </rule>\n"
        "  <rule id=\"OVL_FIRST\" name=\"First\" prio=\"2\">\n"
        "   <pattern><token>zeta</token></pattern>\n"
        "   <message><suggestion>FIRST</suggestion></message>\n"
        "  </rule>\n"
        "  <rule id=\"OVL_SECOND\" name=\"Second\" prio=\"2\">\n"
        "   <pattern><token>zeta</token></pattern>\n"
        "   <message><suggestion>SECOND</suggestion></message>\n"
        "  </rule>\n"
        "  <rule id=\"OVL_PUNCT_OTHER\" name=\"Other punctuation\">\n"
        "   <pattern><token>puncttest</token></pattern>\n"
        "   <message><suggestion>puncttest?</suggestion></message>\n"
        "  </rule>\n"
        "  <rule id=\"COMILLAS_TIPOGRAFICAS\" name=\"Included punctuation\">\n"
        "   <pattern><token>puncttest</token></pattern>\n"
        "   <message><suggestion>puncttest!</suggestion></message>\n"
        "  </rule>\n"
        " </category>\n"
        "</rules>\n";
    CHECK(write(fd, xml, strlen(xml)) == (ssize_t)strlen(xml), "write overlap rules");
    close(fd);
    ll_engine *e = NULL;
    CHECK(ll_engine_new(&e) == LL_OK, "overlap engine_new");
    if (e) {
        CHECK(ll_engine_load_language(e, "gl", NULL) == LL_OK, "overlap load gl");
        CHECK(ll_engine_load_rules_file(e, "gl", tmpl) == LL_OK, "overlap load rules");
        ll_rule_info ri = LL_RULE_INFO_INIT;
        CHECK(ll_engine_find_rule(e, "gl", "OVL_A", &ri) == LL_OK && ri.priority == 5,
              "rule prio attr");
        CHECK(ll_engine_find_rule(e, "gl", "OVL_CAT_PRIO", &ri) == LL_OK && ri.priority == 10,
              "category prio inherited");
        CHECK(ll_engine_find_rule(e, "gl", "OVL_GROUP[1]", &ri) == LL_OK && ri.priority == 8,
              "rulegroup prio inherited");
        CHECK(ll_engine_find_rule(e, "gl", "OVL_CAT_OVERRIDE", &ri) == LL_OK && ri.priority == 1,
              "rule prio overrides category");

        const char *rules_alpha[2] = {"OVL_A", "OVL_B"};
        const char *rules_omega[2] = {"OVL_CAT_PRIO", "OVL_CAT_OVERRIDE"};
        const char *rules_group[1] = {"OVL_GROUP"};
        const char *rules_gamma[2] = {"OVL_PICKY", "OVL_NORMAL"};
        const char *rules_delta[2] = {"OVL_LONG", "OVL_SHORT"};
        const char *rules_zeta[2] = {"OVL_FIRST", "OVL_SECOND"};
        const char *rules_punct[2] = {"OVL_PUNCT_OTHER", "COMILLAS_TIPOGRAFICAS"};
        ll_check_options o;
        ll_check_options_init(&o);
        o.rules = rules_alpha;
        o.rule_count = 2;
        ll_result *r = NULL;
        CHECK(ll_check_sentence(e, "gl", "alpha", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 1 &&
              strcmp(ll_result_get(r, 0)->rule_id, "OVL_A") == 0,
              "higher explicit priority wins");
        ll_result_free(r); r = NULL;
        o.rules = rules_alpha;
        o.keep_overlapping_matches = 1;
        CHECK(ll_check_sentence(e, "gl", "alpha", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 2,
              "keep_overlapping_matches keeps explicit overlap");
        ll_result_free(r); r = NULL;

        ll_check_options_init(&o);
        o.rules = rules_omega;
        o.rule_count = 2;
        CHECK(ll_check_sentence(e, "gl", "omega", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 1 &&
              strcmp(ll_result_get(r, 0)->rule_id, "OVL_CAT_PRIO") == 0,
              "inherited category priority wins");
        ll_result_free(r); r = NULL;

        ll_check_options_init(&o);
        o.rules = rules_group;
        o.rule_count = 1;
        CHECK(ll_check_sentence(e, "gl", "beta", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 1 &&
              strcmp(ll_result_get(r, 0)->rule_id, "OVL_GROUP[1]") == 0 &&
              ll_result_get(r, 0)->suggestion_count == 1 &&
              strcmp(ll_result_get(r, 0)->suggestions[0], "G1") == 0,
              "SameRuleGroupFilter keeps first overlapping subrule");
        ll_result_free(r); r = NULL;
        o.keep_overlapping_matches = 1;
        CHECK(ll_check_sentence(e, "gl", "beta", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 1 &&
              strcmp(ll_result_get(r, 0)->rule_id, "OVL_GROUP[1]") == 0,
              "SameRuleGroupFilter runs even with keep_overlapping_matches");
        ll_result_free(r); r = NULL;

        ll_check_options_init(&o);
        o.rules = rules_gamma;
        o.rule_count = 2;
        o.include_picky = 1;
        CHECK(ll_check_sentence(e, "gl", "gamma", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 1 &&
              strcmp(ll_result_get(r, 0)->rule_id, "OVL_NORMAL") == 0,
              "picky priority penalty loses to non-picky");
        ll_result_free(r); r = NULL;

        ll_check_options_init(&o);
        o.rules = rules_delta;
        o.rule_count = 2;
        CHECK(ll_check_sentence(e, "gl", "delta epsilon", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 1 &&
              strcmp(ll_result_get(r, 0)->rule_id, "OVL_LONG") == 0,
              "longer match wins on equal priority");
        ll_result_free(r); r = NULL;

        ll_check_options_init(&o);
        o.rules = rules_zeta;
        o.rule_count = 2;
        CHECK(ll_check_sentence(e, "gl", "zeta", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 1 &&
              strcmp(ll_result_get(r, 0)->rule_id, "OVL_SECOND") == 0,
              "later match wins on full tie");
        ll_result_free(r);

        ll_check_options_init(&o);
        o.rules = rules_punct;
        o.rule_count = 2;
        CHECK(ll_check_sentence(e, "gl", "puncttest", &o, &r) == LL_OK && r &&
              ll_result_count(r) == 1 &&
              strcmp(ll_result_get(r, 0)->rule_id, "COMILLAS_TIPOGRAFICAS") == 0,
              "punctuation-only overlap prefers rule corrected all at once");
        ll_result_free(r); r = NULL;

        ll_engine_free(e);
    }
    unlink(tmpl);
}

static void test_picky_rules(void) {
    ll_rule_info ri = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(g_engine, "es", "DOBLE_ESPACIO", &ri) == LL_OK && ri.picky == 1,
          "picky rule metadata (es DOBLE_ESPACIO)");
    CHECK(ll_engine_find_rule(g_engine, "es", "MAYUSCULAS_INICIO_FRASE", &ri) == LL_OK &&
          ri.picky == 0, "non-picky rule metadata");
    CHECK(ll_engine_find_rule(g_engine, "en", "UNIT_SPACE[1]", &ri) == LL_OK && ri.picky == 1,
          "picky rulegroup metadata (en UNIT_SPACE)");
    CHECK(ll_engine_find_rule(g_engine, "en", "PUNCTUATION_PARAGRAPH_END", &ri) == LL_OK &&
          ri.picky == 1, "picky native rule metadata");

    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *rules[1] = {"DOBLE_ESPACIO"};
    opts.rules = rules;
    opts.rule_count = 1;
    ll_result *res = NULL;
    CHECK(ll_check(g_engine, "es", "Esto es una  frase.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 0, "picky rules excluded by default");
    ll_result_free(res);
    res = NULL;
    opts.include_picky = 1;
    CHECK(ll_check(g_engine, "es", "Esto es una  frase.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 1, "include_picky enables picky rules");
    ll_result_free(res);
    res = NULL;
    opts.include_picky = 0;
    const char *en_rules[1] = {"UNIT_SPACE[1]"};
    opts.rules = en_rules;
    CHECK(ll_check(g_engine, "en", "Distance 5km.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 0, "picky XML rule excluded by default");
    ll_result_free(res);
    res = NULL;
    opts.include_picky = 1;
    CHECK(ll_check(g_engine, "en", "Distance 5km.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 1, "picky XML rule enabled");
    ll_result_free(res);
    res = NULL;
    const char *para_rules[1] = {"PUNCTUATION_PARAGRAPH_END"};
    opts.rules = para_rules;
    opts.include_picky = 0;
    CHECK(ll_check(g_engine, "en", "Hello world. Another sentence\n\nThird sentence", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 0, "picky native rule excluded by default");
    ll_result_free(res);
    res = NULL;
    opts.include_picky = 1;
    CHECK(ll_check(g_engine, "en", "Hello world. Another sentence\n\nThird sentence", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 1, "picky native rule enabled");
    ll_result_free(res);

    /* Older callers using the pre-include_picky struct_size are accepted and
     * behave as include_picky=0. */
    ll_check_options oldopts;
    ll_check_options_init(&oldopts);
    oldopts.struct_size = offsetof(ll_check_options, include_picky);
    oldopts.rules = rules;
    oldopts.rule_count = 1;
    oldopts.include_picky = 1;
    res = NULL;
    CHECK(ll_check(g_engine, "es", "Esto es una  frase.", &oldopts, &res) == LL_OK &&
          res && ll_result_count(res) == 0, "old options struct_size accepted");
    ll_result_free(res);
}

static void test_english_avsan(void) {
    ll_rule_info ri = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(g_engine, "en", "EN_A_VS_AN", &ri) == LL_OK &&
          strcmp(ri.category_id, "MISC") == 0 &&
          strcmp(ri.category_name, "Miscellaneous") == 0 &&
          ri.type && strcmp(ri.type, "misspelling") == 0,
          "EN_A_VS_AN introspection");
    size_t ncats = 0;
    int found_misc = 0;
    CHECK(ll_engine_category_count(g_engine, "en", &ncats) == LL_OK, "EN_A_VS_AN category count");
    for (size_t i = 0; i < ncats; i++) {
        ll_category_info ci = LL_CATEGORY_INFO_INIT;
        if (ll_engine_category_info(g_engine, "en", i, &ci) == LL_OK && ci.id &&
            strcmp(ci.id, "MISC") == 0 && ci.rule_count >= 2)
            found_misc = 1;
    }
    CHECK(found_misc, "EN_A_VS_AN MISC category");
    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *rules[1] = {"EN_A_VS_AN"};
    opts.rules = rules;
    opts.rule_count = 1;
    ll_result *res = NULL;
    CHECK(ll_check(g_engine, "en", "This is an test.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 1, "EN_A_VS_AN an test");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 8 && m->to == 10 && m->suggestion_count == 1 &&
              strcmp(m->suggestions[0], "a") == 0 &&
              m->short_message && strcmp(m->short_message, "Wrong article") == 0 &&
              strstr(m->message, "doesn't start with a vowel sound") != NULL,
              "EN_A_VS_AN an test details");
    }
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(g_engine, "en", "The train arrived a hour ago.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 1, "EN_A_VS_AN a hour");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 18 && m->to == 19 && m->suggestion_count == 1 &&
              strcmp(m->suggestions[0], "an") == 0 &&
              strstr(m->message, "starts with a vowel sound") != NULL,
              "EN_A_VS_AN a hour details");
    }
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(g_engine, "en", "An university is here.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "A") == 0,
          "EN_A_VS_AN capitalized replacement");
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(g_engine, "en", "This is a university and an hour.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 0, "EN_A_VS_AN correct cases");
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(g_engine, "en", "This is a unimportant detail.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "an") == 0,
          "EN_A_VS_AN anPrefixes (unimportant)");
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(g_engine, "en", "This is an European city.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "a") == 0,
          "EN_A_VS_AN anExceptionPrefixes (European)");
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(g_engine, "en", "This is an user.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "a") == 0,
          "EN_A_VS_AN anExceptionPrefixes (user)");
    ll_result_free(res);
    res = NULL;
    opts.rules = NULL;
    opts.rule_count = 0;
    const char *excl[1] = {"EN_A_VS_AN"};
    opts.exclude_rules = excl;
    opts.exclude_rule_count = 1;
    CHECK(ll_check(g_engine, "en", "This is an test.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 0, "EN_A_VS_AN exclude option");
    ll_result_free(res);
    res = NULL;
    opts.exclude_rules = NULL;
    opts.exclude_rule_count = 0;
    CHECK(ll_check(g_engine, "en", "This is an test.", NULL, &res) == LL_OK &&
          res && ll_result_count(res) >= 1, "EN_A_VS_AN default check");
    ll_result_free(res);
}



static void test_english_coherency(void) {
    ll_rule_info ri = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(g_engine, "en", "EN_WORD_COHERENCY", &ri) == LL_OK &&
          strcmp(ri.category_id, "MISC") == 0 &&
          ri.type && strcmp(ri.type, "uncategorized") == 0,
          "EN_WORD_COHERENCY introspection");
    ll_engine *e = NULL;
    CHECK(ll_engine_new(&e) == LL_OK, "coherency engine_new");
    if (!e) return;
    CHECK(ll_engine_load_language(e, "en-US", NULL) == LL_OK, "coherency load en-US");
    CHECK(ll_engine_load_language(e, "en-GB", NULL) == LL_OK, "coherency load en-GB");
    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *rules[1] = {"EN_WORD_COHERENCY"};
    opts.rules = rules;
    opts.rule_count = 1;
    ll_result *res = NULL;
    const char *text = "The colour is nice.\nThe color is nice.\nI love organise.\nI love organize.\n";
    CHECK(ll_check(e, "en-US", text, &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 1, "EN_WORD_COHERENCY match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 63 && m->to == 71 && m->suggestion_count == 1 &&
              strcmp(m->suggestions[0], "organise") == 0 &&
              m->message &&
              strcmp(m->message,
                     "Do not mix variants of the same word ('organize' and 'organise') "
                     "within a single text.") == 0,
              "EN_WORD_COHERENCY details");
    }
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(e, "en-US", "He likes archaeology. Really? She likes archeology, too.",
                   &opts, &res) == LL_OK && res && ll_result_count(res) == 1 &&
          ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "archaeology") == 0,
          "EN_WORD_COHERENCY example");
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(e, "en-US", "I love organise and organise again.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 0, "EN_WORD_COHERENCY consistent text");
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(e, "en-GB", "I love organise. I love organize.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "organise") == 0,
          "EN_WORD_COHERENCY on en-GB");
    ll_result_free(res);
    res = NULL;
    opts.rules = NULL;
    opts.rule_count = 0;
    const char *excl[1] = {"EN_WORD_COHERENCY"};
    opts.exclude_rules = excl;
    opts.exclude_rule_count = 1;
    CHECK(ll_check(e, "en-US",
                   "The archaeology book is here. The archeology book is here.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 0, "EN_WORD_COHERENCY exclude option");
    ll_result_free(res);
    ll_engine_free(e);
}

static void test_english_variants(void) {
    static const struct {
        const char *code;
        const char *rule_id;
        const char *misspelled;
        const char *expected_suggestion;
        const char *expected_message_part;
    } cases[] = {
        {"en-US", "MORFOLOGIK_RULE_EN_US", "colour", "color", "British English"},
        {"en-GB", "MORFOLOGIK_RULE_EN_GB", "color", "colour", "American English"},
        {"en-AU", "MORFOLOGIK_RULE_EN_AU", "color", "colour", "American English"},
        {"en-CA", "MORFOLOGIK_RULE_EN_CA", "color", "colour", "American English"},
        {"en-NZ", "MORFOLOGIK_RULE_EN_NZ", "color", "colour", "American English"},
        {"en-ZA", "MORFOLOGIK_RULE_EN_ZA", "color", "colour", "American English"},
    };
    ll_engine *e = NULL;
    CHECK(ll_engine_new(&e) == LL_OK, "variants engine_new");
    if (!e) return;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CHECK(ll_engine_load_language(e, cases[i].code, NULL) == LL_OK, "variant load");
        ll_rule_info ri = LL_RULE_INFO_INIT;
        CHECK(ll_engine_find_rule(e, cases[i].code, cases[i].rule_id, &ri) == LL_OK &&
              ri.is_spelling, "variant spelling rule introspection");
        ll_check_options opts;
        ll_check_options_init(&opts);
        const char *rules[1] = {cases[i].rule_id};
        opts.rules = rules;
        opts.rule_count = 1;
        ll_result *res = NULL;
        char text[64];
        snprintf(text, sizeof(text), "This is %s here.", cases[i].misspelled);
        CHECK(ll_check(e, cases[i].code, text, &opts, &res) == LL_OK && res &&
              ll_result_count(res) == 1, "variant spelling match");
        if (res && ll_result_count(res) == 1) {
            const ll_match *m = ll_result_get(res, 0);
            CHECK(m->suggestion_count == 1 &&
                  strcmp(m->suggestions[0], cases[i].expected_suggestion) == 0 &&
                  m->message && strstr(m->message, cases[i].expected_message_part) != NULL,
                  "variant spelling suggestion/message");
        }
        ll_result_free(res);
        ll_speller *sp = NULL;
        CHECK(ll_engine_get_speller(e, cases[i].code, &sp) == LL_OK && sp != NULL,
              "variant speller handle");
        if (sp) {
            int misspelled = 0;
            CHECK(ll_speller_check(sp, cases[i].misspelled, &misspelled) == LL_OK &&
                  misspelled == 1, "variant speller flags other spelling");
            char **sugs = NULL;
            size_t n_sugs = 0;
            CHECK(ll_speller_suggest(sp, cases[i].misspelled, 5, &sugs, &n_sugs) == LL_OK &&
                  n_sugs >= 1 && sugs && strcmp(sugs[0], cases[i].expected_suggestion) == 0,
                  "variant speller suggests local spelling");
            ll_suggestions_free(sugs, n_sugs);
        }
    }
    /* Variant-specific grammar/style rules are loaded from variant packs/XML. */
    ll_rule_info vri = LL_RULE_INFO_INIT;
    CHECK(ll_engine_find_rule(e, "en-US", "ON_A_WHOLE_ANOTHER", &vri) == LL_OK,
          "en-US extra grammar rule loaded");
    CHECK(ll_engine_find_rule(e, "en-GB", "OXFORD_SPELLING_Z_NOT_S", &vri) == LL_OK,
          "en-GB extra style rule loaded");
    CHECK(ll_engine_find_rule(e, "en-US", "OXFORD_SPELLING_Z_NOT_S", &vri) == LL_ERROR_NOT_FOUND,
          "en-US does not load en-GB style rules");
    /* en-GB accepts British spelling and rejects American; en-CA prefers -ize. */
    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *oxford_rules[1] = {"OXFORD_SPELLING_Z_NOT_S"};
    opts.rules = oxford_rules;
    opts.rule_count = 1;
    ll_result *ores = NULL;
    CHECK(ll_check(e, "en-GB", "I love organise things.", &opts, &ores) == LL_OK &&
          ores && ll_result_count(ores) == 1 && ll_result_get(ores, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(ores, 0)->suggestions[0], "organize") == 0,
          "en-GB OXFORD_SPELLING_Z_NOT_S match");
    ll_result_free(ores);
    const char *gb_rules[1] = {"MORFOLOGIK_RULE_EN_GB"};
    opts.rules = gb_rules;
    opts.rule_count = 1;
    ll_result *res = NULL;
    CHECK(ll_check(e, "en-GB", "The colour is nice and I organise things.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 0, "en-GB accepts British spellings");
    ll_result_free(res);
    const char *ca_rules[1] = {"MORFOLOGIK_RULE_EN_CA"};
    opts.rules = ca_rules;
    res = NULL;
    CHECK(ll_check(e, "en-CA", "I organize things.", &opts, &res) == LL_OK &&
          res && ll_result_count(res) == 0, "en-CA accepts -ize");
    ll_result_free(res);
    /* Variant language codes are distinct loaded languages. */
    size_t nlangs = 0;
    CHECK(ll_engine_language_count(e, &nlangs) == LL_OK && nlangs == 6, "variant loaded count");
    ll_engine_free(e);
}

static void test_public_api(void) {
    CHECK(strcmp(ll_version(), LL_VERSION_STRING) == 0, "ll_version matches LL_VERSION_STRING");
    CHECK(strcmp(ll_status_name(LL_OK), "ok") == 0, "status name ok");
    CHECK(strcmp(ll_status_name(LL_ERROR_INVALID_ARGUMENT), "invalid argument") == 0,
          "status name invalid argument");
    CHECK(strcmp(ll_status_name(LL_ERROR_OUT_OF_MEMORY), "out of memory") == 0,
          "status name out of memory");
    CHECK(strcmp(ll_status_name(LL_ERROR_UNSUPPORTED_LANGUAGE), "unsupported language") == 0,
          "status name unsupported language");
    CHECK(strcmp(ll_status_name(LL_ERROR_LANGUAGE_NOT_LOADED), "language not loaded") == 0,
          "status name language not loaded");
    CHECK(strcmp(ll_status_name(LL_ERROR_LOAD_FAILED), "load failed") == 0,
          "status name load failed");
    CHECK(strcmp(ll_status_name(LL_ERROR_CHECK_FAILED), "check failed") == 0,
          "status name check failed");
    CHECK(strcmp(ll_status_name(-999), "unknown status") == 0, "status name unknown");

    CHECK(ll_engine_new(NULL) == LL_ERROR_INVALID_ARGUMENT, "engine_new NULL out");
    CHECK(ll_last_error() != NULL, "engine_new sets error on failure");
    ll_engine *e = NULL;
    CHECK(ll_engine_new(&e) == LL_OK && e != NULL, "engine_new valid");
    CHECK(ll_last_error() == NULL, "error cleared on successful call");
    CHECK(ll_engine_load_language(NULL, "es", NULL) == LL_ERROR_INVALID_ARGUMENT,
          "load_language NULL engine");
    CHECK(ll_engine_load_language(e, NULL, NULL) == LL_ERROR_INVALID_ARGUMENT,
          "load_language NULL code");
    CHECK(ll_engine_load_language(e, "xx", NULL) == LL_ERROR_UNSUPPORTED_LANGUAGE,
          "load_language unsupported");
    CHECK(ll_last_error() != NULL && strstr(ll_last_error(), "unsupported") != NULL,
          "unsupported language error message");
    CHECK(ll_engine_load_language(e, "es", "/nonexistent/liblanguage-data") == LL_ERROR_NOT_FOUND,
          "load_language bad data dir");
    CHECK(ll_last_error() != NULL && strstr(ll_last_error(), "for es is not installed in /nonexistent/") != NULL,
          "load failure message");
    CHECK(ll_language_is_installed("es", "/nonexistent/liblanguage-data") == 0 &&
              strstr(ll_last_error(), "not installed") != NULL,
          "is_installed without data");
    CHECK(ll_language_is_installed("xx", NULL) == 0 && strstr(ll_last_error(), "unsupported") != NULL,
          "is_installed unsupported");
    CHECK(ll_language_is_installed(NULL, NULL) == 0, "is_installed NULL code");
    CHECK(ll_language_is_installed("es", NULL) == 1 && ll_last_error() == NULL, "is_installed es");
    CHECK(ll_language_is_installed("ca-ES-valencia", NULL) == 1, "is_installed variant");
    CHECK(ll_engine_load_language(e, "es", NULL) == LL_OK, "load_language succeeds after failure");
    CHECK(ll_last_error() == NULL, "error cleared after successful load");

    ll_result *res = (ll_result *)0x1;
    CHECK(ll_check(NULL, "es", "Hola.", NULL, &res) == LL_ERROR_INVALID_ARGUMENT && res == NULL,
          "check NULL engine");
    CHECK(ll_check(e, "gl", "Hola.", NULL, &res) == LL_ERROR_LANGUAGE_NOT_LOADED && res == NULL,
          "check unloaded language");
    CHECK(ll_last_error() != NULL && strstr(ll_last_error(), "not loaded") != NULL,
          "language not loaded message");
    CHECK(ll_check(e, "es", NULL, NULL, &res) == LL_ERROR_INVALID_ARGUMENT && res == NULL,
          "check NULL text");
    CHECK(ll_check(e, "es", "Hola.", NULL, NULL) == LL_ERROR_INVALID_ARGUMENT,
          "check NULL out");
    CHECK(ll_check(e, "es", "", NULL, &res) == LL_OK && res != NULL, "check empty text");
    CHECK(ll_result_count(res) == 0, "empty text has no matches");
    CHECK(ll_result_get(res, 0) == NULL, "result_get out of range");
    ll_result_free(res);
    ll_result_free(NULL);
    CHECK(ll_result_count(NULL) == 0, "result_count NULL");
    CHECK(ll_result_get(NULL, 0) == NULL, "result_get NULL");

    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *rules[1] = {"NO_SUCH_RULE"};
    opts.rules = rules;
    opts.rule_count = 1;
    CHECK(ll_check(e, "es", "LA semana pasada no vino.", &opts, &res) == LL_OK && res != NULL,
          "check unknown rule id");
    CHECK(ll_result_count(res) == 0, "unknown rule id produces no matches");
    ll_result_free(res);
    opts.rules = NULL;
    opts.rule_count = 0;
    CHECK(ll_check(e, "es", "LA semana pasada no vino.", &opts, &res) == LL_OK && res != NULL,
          "check NULL rules with zero count");
    CHECK(ll_result_count(res) == 1, "default options run all active rules");
    ll_result_free(res);

    /* Thread-local error state: main thread has an error, worker starts clean. */
    CHECK(ll_engine_load_language(e, "xx", NULL) == LL_ERROR_UNSUPPORTED_LANGUAGE,
          "set main-thread error");
    CHECK(ll_last_error() != NULL, "main-thread error is set");
    int worker_ok = 0;
    pthread_t th;
    CHECK(pthread_create(&th, NULL, error_thread_worker, &worker_ok) == 0, "error worker create");
    pthread_join(th, NULL);
    CHECK(worker_ok == 1, "ll_last_error is thread-local");

    ll_engine_free(e);
    ll_engine_free(NULL);
}

typedef struct {
    int id;
    int failures;
} thread_arg;

static void *check_worker(void *p) {
    thread_arg *a = (thread_arg *)p;
    const char *rules[3] = {"DIACRITICS_01", "CONCORDANCIAS_ATRIBUTO", "ES_MULTITOKEN_SPELLING_TWO"};
    const char *texts[2] = {
        "Capitulo 3. La casa es bonito. Lluís Lach.",
        "Capitulo 3. La casa es bonito."
    };
    for (int i = 0; i < 8; i++) {
        ll_check_options opts;
        ll_check_options_init(&opts);
        opts.rules = rules;
        opts.rule_count = 3;
        ll_result *res = NULL;
        if (ll_check(g_engine, "es", texts[(i + a->id) & 1], &opts, &res) != 0) {
            a->failures++;
            continue;
        }
        size_t n = ll_result_count(res);
        if (n < 1) a->failures++;
        ll_result_free(res);
    }
    return NULL;
}

static void test_concurrency(void) {
    pthread_t th[4];
    thread_arg args[4];
    for (int i = 0; i < 4; i++) {
        args[i].id = i;
        args[i].failures = 0;
        CHECK(pthread_create(&th[i], NULL, check_worker, &args[i]) == 0, "pthread_create");
    }
    for (int i = 0; i < 4; i++) {
        pthread_join(th[i], NULL);
        CHECK(args[i].failures == 0, "concurrent ll_check");
    }
}


static void test_new_java_rules(void) {
    ll_result *res = check_rules_lang("es", "El fútsal es bueno.", "ES_SIMPLE_REPLACE_SIMPLE");
    CHECK(res && ll_result_count(res) == 1, "ES_SIMPLE_REPLACE_SIMPLE match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(strcmp(m->rule_id, "ES_SIMPLE_REPLACE_SIMPLE_FÚTSAL") == 0 && m->from == 3 &&
              m->to == 10 && m->suggestion_count == 1 &&
              strcmp(m->suggestions[0], "futsal") == 0,
              "ES_SIMPLE_REPLACE_SIMPLE details");
    }
    ll_result_free(res);

    res = check_rules_lang("es", "Qué pasa?", "ES_QUESTION_MARK");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 0 &&
          ll_result_get(res, 0)->to == 4 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "¿Qué") == 0,
          "ES_QUESTION_MARK details");
    ll_result_free(res);

    res = check_rules_lang("es", "Hola mundo)", "ES_UNPAIRED_BRACKETS");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 10 &&
          ll_result_get(res, 0)->suggestion_count == 2 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "()") == 0 &&
          strcmp(ll_result_get(res, 0)->suggestions[1], "") == 0,
          "ES_UNPAIRED_BRACKETS details");
    ll_result_free(res);

    res = check_rules_lang("es", "intra muros", "ES_COMPOUNDS");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "intramuros") == 0,
          "ES_COMPOUNDS details");
    ll_result_free(res);

    res = check_rules_lang("es", "El juez infligió una multa.", "SPANISH_WRONG_WORD_IN_CONTEXT");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "infringió") == 0,
          "SPANISH_WRONG_WORD_IN_CONTEXT details");
    ll_result_free(res);

    res = check_rules_lang("es", "INFLIGIÓ una multa.", "SPANISH_WRONG_WORD_IN_CONTEXT");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "INFRINGIÓ") == 0,
          "SPANISH_WRONG_WORD_IN_CONTEXT case-insensitive replacement/preserveCase");
    ll_result_free(res);

    res = check_rules_lang("en", "I really like Harry potter.", "EN_SPECIFIC_CASE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Harry Potter") == 0,
          "EN_SPECIFIC_CASE details");
    ll_result_free(res);

    res = check_rules_lang("en", "We havent earned anything.", "EN_CONTRACTION_SPELLING");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "haven't") == 0,
          "EN_CONTRACTION_SPELLING details");
    ll_result_free(res);

    res = check_rules_lang("en", "an other", "EN_COMPOUNDS");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "another") == 0,
          "EN_COMPOUNDS details");
    ll_result_free(res);

    res = check_rules_lang("en", "This is very nice. That is nice.", "EN_REPEATEDWORDS");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 27 &&
          ll_result_get(res, 0)->suggestion_count >= 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "pleasant") == 0,
          "EN_REPEATEDWORDS details");
    ll_result_free(res);

    res = check_rules_lang("en", "I have proscribed you a course of antibiotics.",
                           "ENGLISH_WRONG_WORD_IN_CONTEXT");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "prescribed") == 0,
          "ENGLISH_WRONG_WORD_IN_CONTEXT details");
    ll_result_free(res);

    res = check_rules_lang("en", "The massage had an error.", "ENGLISH_WRONG_WORD_IN_CONTEXT");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "message") == 0,
          "ENGLISH_WRONG_WORD_IN_CONTEXT 6.8 details");
    ll_result_free(res);
    res = check_rules_lang("en", "I visited Bora Bora last year.", "ENGLISH_WORD_REPEAT_RULE");
    CHECK(res && ll_result_count(res) == 0, "ENGLISH_WORD_REPEAT_RULE Bora Bora exception");
    ll_result_free(res);

    res = check_rules_lang("en", "A part–time job.", "EN_DASH_RULE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 2 &&
          ll_result_get(res, 0)->to == 13 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "part-time") == 0,
          "EN_DASH_RULE details");
    ll_result_free(res);

    res = check_rules_lang("en", "blase", "EN_DIACRITICS_REPLACE_ORTHOGRAPHY");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Blasé") == 0,
          "EN_DIACRITICS_REPLACE_ORTHOGRAPHY details");
    ll_result_free(res);

    res = check_rules_lang("en", "I drove 5 miles.", "METRIC_UNITS_EN_US");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count >= 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "5 miles (ca. 8 km)") == 0,
          "METRIC_UNITS_EN_US details");
    ll_result_free(res);

    res = check_rules_lang("sk", "česko slovenský", "SK_COMPOUNDS");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "česko-slovenský") == 0,
          "SK_COMPOUNDS details");
    ll_result_free(res);

    res = check_rules_lang("ro", "întâiei", "RO_SIMPLE_REPLACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->from == 0 &&
          ll_result_get(res, 0)->to == 9 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Întâii") == 0,
          "RO_SIMPLE_REPLACE details");
    ll_result_free(res);

    res = check_rules_lang("ro", "câte și trei", "RO_COMPOUND");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "câteșitrei") == 0,
          "RO_COMPOUND details");
    ll_result_free(res);

    res = check_rules_lang("gl", "achádego", "GL_SIMPLE_REPLACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "achado") == 0,
          "GL_SIMPLE_REPLACE details");
    ll_result_free(res);

    res = check_rules_lang("gl", "duna de area", "GL_REDUNDANCY_REPLACE");
    CHECK(res && ll_result_count(res) == 1 && ll_result_get(res, 0)->suggestion_count == 1 &&
          strcmp(ll_result_get(res, 0)->suggestions[0], "Duna") == 0,
          "GL_REDUNDANCY_REPLACE details");
    ll_result_free(res);

    if (g_gl && g_gl->hunspell) {
        res = check_rules_lang("gl", "casaa", "HUNSPELL_RULE");
        CHECK(res && ll_result_count(res) == 1 && result_has_suggestion(res, "HUNSPELL_RULE", "casa") &&
              strcmp(ll_result_get(res, 0)->message, "Atopouse un posíbel erro ortográfico") == 0,
              "gl HUNSPELL_RULE details");
        ll_result_free(res);
        res = check_rules_lang("gl", "casa", "HUNSPELL_RULE");
        CHECK(res && ll_result_count(res) == 0, "gl HUNSPELL_RULE correct word");
        ll_result_free(res);
    }
    if (g_da && g_da->hunspell) {
        res = check_rules_lang("da", "huseene", "HUNSPELL_RULE");
        CHECK(res && ll_result_count(res) == 1 && result_has_suggestion(res, "HUNSPELL_RULE", "husene") &&
              strcmp(ll_result_get(res, 0)->message, "Mulig stavefejl fundet") == 0,
              "da HUNSPELL_RULE details");
        ll_result_free(res);
    }

    ll_check_options opts;
    ll_check_options_init(&opts);
    opts.include_picky = 1;
    opts.include_disabled = 1;
    const char *rr[1] = {"READABILITY_RULE_SIMPLE"};
    opts.rules = rr;
    opts.rule_count = 1;
    res = NULL;
    const char *two_paras =
        "The cat sat on the mat. The dog ran in the park. The bird flew over the tree. The fish swam in the lake.\n\n"
        "The sun shone in the sky. The moon glowed at night. The star twinkled in the dark. The cloud drifted in the wind.";
    CHECK(ll_check(g_engine, "en", two_paras, &opts, &res) == LL_OK && res &&
          ll_result_count(res) == 2,
          "READABILITY_RULE_SIMPLE matches");
    ll_result_free(res);
}


static void test_style_repeated_rules(void) {
    ll_result *res = check_rules_lang("es", "La renta per capita.", "PER_CAPITA");
    CHECK(res && ll_result_count(res) == 1, "PER_CAPITA style rule match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(strcmp(m->rule_id, "PER_CAPITA[1]") == 0 && m->from == 9 && m->to == 19 &&
              m->suggestion_count == 1 && strcmp(m->suggestions[0], "per cápita") == 0,
              "PER_CAPITA style rule details");
    }
    ll_result_free(res);

    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *r1[1] = {"REP_REVISAR"};
    opts.rules = r1;
    opts.rule_count = 1;
    opts.include_picky = 1;
    res = NULL;
    CHECK(ll_check(g_engine, "es",
                   "Debemos revisar todo. Vamos a revisar otra vez. Hay que revisar al final.",
                   &opts, &res) == LL_OK && res && ll_result_count(res) == 1,
          "REP_REVISAR repeated rule match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(strcmp(m->rule_id, "REP_REVISAR") == 0 && m->from == 56 && m->to == 63 &&
              m->suggestion_count == 2 && strcmp(m->suggestions[0], "comprobar") == 0 &&
              strcmp(m->suggestions[1], "verificar") == 0 &&
              m->short_message && strcmp(m->short_message, "Repetición de una palabra") == 0,
              "REP_REVISAR repeated rule details");
    }
    ll_result_free(res);
    res = NULL;
    CHECK(ll_check(g_engine, "es", "Debemos revisar todo. Vamos a revisar otra vez.", &opts, &res) ==
              LL_OK && res && ll_result_count(res) == 0,
          "REP_REVISAR needs min_prev_matches");
    ll_result_free(res);

    const char *r2[1] = {"REP_PENSAR"};
    opts.rules = r2;
    res = NULL;
    CHECK(ll_check(g_engine, "es",
                   "Está pensado para A. Está pensado para B. Está pensado para C.", &opts,
                   &res) == LL_OK && res && ll_result_count(res) == 1,
          "REP_PENSAR rulegroup repeated match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(strcmp(m->rule_id, "REP_PENSAR[2]") == 0 && m->from == 44 && m->to == 57 &&
              m->suggestion_count == 3 &&
              strcmp(m->suggestions[0], "Ha sido desarrollado") == 0,
              "REP_PENSAR rulegroup repeated details");
    }
    ll_result_free(res);

    const char *r3[1] = {"REP_THANK_YOU_FOR"};
    opts.rules = r3;
    opts.include_picky = 0;
    opts.include_disabled = 0;
    res = NULL;
    CHECK(ll_check(g_engine, "en",
                   "Thank you for your help. Thank you for the gift.", &opts, &res) == LL_OK &&
              res && ll_result_count(res) == 1,
          "REP_THANK_YOU_FOR repeated match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(strcmp(m->rule_id, "REP_THANK_YOU_FOR[1]") == 0 && m->from == 25 && m->to == 38 &&
              m->suggestion_count == 5 && strcmp(m->suggestions[0], "I appreciate") == 0 &&
              m->short_message && strcmp(m->short_message, "Word repetition") == 0,
              "REP_THANK_YOU_FOR repeated details");
    }
    ll_result_free(res);

    const char *r4[1] = {"SENT_START_NUM"};
    opts.rules = r4;
    opts.include_picky = 1;
    opts.include_disabled = 1;
    res = NULL;
    CHECK(ll_check(g_engine, "en", "12 soldiers were killed!", &opts, &res) == LL_OK && res &&
              ll_result_count(res) == 1,
          "SENT_START_NUM match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 0 && m->to == 2 && m->suggestion_count == 1 &&
              strcmp(m->suggestions[0], "Twelve") == 0,
              "SENT_START_NUM _spell_number_ suggestion");
    }
    ll_result_free(res);

    const char *r5[1] = {"PASSIVE_VOICE_SIMPLE"};
    opts.rules = r5;
    opts.include_picky = 1;
    opts.include_disabled = 0;
    res = NULL;
    CHECK(ll_check(g_engine, "en", "Other days, Angela is not chosen by Sam.", &opts, &res) ==
              LL_OK && res && ll_result_count(res) == 1,
          "PASSIVE_VOICE_SIMPLE match");
    if (res && ll_result_count(res) == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->from == 12 && m->to == 39 && m->suggestion_count == 1 &&
              strcmp(m->suggestions[0], "Sam does not choose Angela") == 0,
              "PASSIVE_VOICE_SIMPLE suggestion concatWithoutExtraSpace");
    }
    ll_result_free(res);

    res = check_rules_lang("en", "Hello,\" said Bob.", "COMMA_PARENTHESIS_WHITESPACE");
    CHECK(res && ll_result_count(res) == 0, "COMMA_PARENTHESIS_WHITESPACE comma before quote ignored");
    ll_result_free(res);
}

static void test_extension_and_custom_rules(void) {
    char tmp[] = "/tmp/ll-extension-test-XXXXXX";
    char *dir = mkdtemp(tmp);
    CHECK(dir != NULL, "mkdtemp extension test");
    if (!dir) return;
    char *es_dir = join_tmp(dir, "es");
    CHECK(es_dir && mkdir(es_dir, 0755) == 0, "create loose es data dir");
    if (!es_dir) {
        remove_flat_dir(dir);
        return;
    }
    DIR *src = opendir(g_lang->data_dir);
    CHECK(src != NULL, "open es data dir for extension test");
    if (src) {
        struct dirent *e;
        while ((e = readdir(src)) != NULL) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
            if (strcmp(e->d_name, "grammar_custom.xml") == 0) continue;
            char *from = join_tmp(g_lang->data_dir, e->d_name);
            char *to = join_tmp(es_dir, e->d_name);
            if (from && to) symlink(from, to);
            free(from);
            free(to);
        }
        closedir(src);
    }
    char *custom = join_tmp(es_dir, "grammar_custom.xml");
    const char *custom_xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<rules lang=\"es\">\n"
        " <category id=\"CUSTOM_TEST\" name=\"Custom test\">\n"
        "  <rule id=\"CUSTOM_TEST_RULE\" name=\"Custom test\">\n"
        "   <pattern><token>zzyzx</token></pattern>\n"
        "   <message>Custom rule.</message>\n"
        "  </rule>\n"
        " </category>\n"
        "</rules>\n";
    CHECK(custom && write_text_file(custom, custom_xml) == 0, "write grammar_custom.xml");
    ll_engine *e = NULL;
    CHECK(ll_engine_new(&e) == 0, "extension engine_new");
    if (e) {
        CHECK(ll_engine_load_language(e, "es", es_dir) == 0,
              "load es with grammar-extension.xml and grammar_custom.xml");
        size_t nrules = 0;
        CHECK(ll_engine_rule_count(e, "es", &nrules) == LL_OK && nrules == 1754,
              "extension and custom rule counts");
        ll_check_options opts;
        ll_check_options_init(&opts);
        const char *rules[1] = {"CUSTOM_TEST_RULE"};
        opts.rules = rules;
        opts.rule_count = 1;
        ll_result *res = NULL;
        CHECK(ll_check(e, "es", "zzyzx", &opts, &res) == LL_OK && res != NULL &&
              ll_result_count(res) == 1 && strcmp(ll_result_get(res, 0)->rule_id, "CUSTOM_TEST_RULE") == 0,
              "grammar_custom.xml rule loads alongside extension");
        ll_result_free(res);
        opts.rules = NULL;
        opts.rule_count = 0;
        const char *ext_rules[1] = {"PUNTUACION_REPETIDA"};
        opts.rules = ext_rules;
        opts.rule_count = 1;
        res = NULL;
        CHECK(ll_check(e, "es", "¿Cómo estás??", &opts, &res) == LL_OK && res != NULL &&
              ll_result_count(res) == 1 &&
              strcmp(ll_result_get(res, 0)->suggestions[0], "?") == 0,
              "grammar-extension.xml rule loads in loose data dir");
        ll_result_free(res);
        ll_engine_free(e);
    }
    /* <fix> changes a rule that is already loaded */
    e = NULL;
    CHECK(write_text_file(custom, "<rules lang=\"es\"><fix rule=\"PUNTUACION_REPETIDA\"><example>x</example></fix>"
                                  "<fix rule=\"INTERROGACION_PUNTO\"><antipattern><token>zzyzx</token><token>?</token>"
                                  "<token>.</token></antipattern></fix></rules>") == 0 &&
              ll_engine_new(&e) == 0 && ll_engine_load_language(e, "es", es_dir) == 0, "load a fix");
    if (e) {
        ll_check_options opts;
        ll_check_options_init(&opts);
        const char *rules[1] = {"INTERROGACION_PUNTO"};
        opts.rules = rules;
        opts.rule_count = 1;
        ll_result *res = NULL;
        CHECK(ll_check(e, "es", "¿Es zzyzx?.", &opts, &res) == LL_OK && ll_result_count(res) == 0,
              "the antipattern of a fix applies");
        ll_result_free(res);
        res = NULL;
        CHECK(ll_check(e, "es", "¿Es verde?.", &opts, &res) == LL_OK && ll_result_count(res) == 1,
              "the rule still works after a fix");
        ll_result_free(res);
        ll_engine_free(e);
    }
    e = NULL;
    CHECK(write_text_file(custom, "<rules lang=\"es\"><fix rule=\"NO_SUCH_RULE\"/></rules>") == 0 &&
              ll_engine_new(&e) == 0 && ll_engine_load_language(e, "es", es_dir) == LL_ERROR_LOAD_FAILED &&
              strstr(ll_last_error(), "NO_SUCH_RULE"), "a fix for an unknown rule fails");
    ll_engine_free(e);
    free(custom);
    remove_flat_dir(es_dir);
    free(es_dir);
    remove_flat_dir(dir);
}

/* Checks a text where [[...]] are objects and {{...}} hidden spans. */
static ll_result *check_spans(const char *code, const char *marked, char *text) {
    ll_span spans[16];
    memset(spans, 0, sizeof(spans));
    size_t count = 0, n = 0;
    for (const char *p = marked; *p;) {
        if (strncmp(p, "[[", 2) == 0 || strncmp(p, "{{", 2) == 0) {
            spans[count].role = *p == '[' ? LL_SPAN_OBJECT : LL_SPAN_HIDDEN;
            spans[count].from = n;
            p += 2;
        } else if (strncmp(p, "]]", 2) == 0 || strncmp(p, "}}", 2) == 0) {
            spans[count++].to = n;
            p += 2;
        } else {
            text[n++] = *p++;
        }
    }
    text[n] = '\0';
    ll_check_options opts = LL_CHECK_OPTIONS_INIT;
    opts.spans = spans;
    opts.span_count = count;
    opts.span_size = sizeof(ll_span);
    ll_result *res = NULL;
    CHECK(ll_check(g_engine, code, text, &opts, &res) == LL_OK && res, marked);
    for (size_t i = 0; i < ll_result_count(res); i++) {
        const ll_match *m = ll_result_get(res, i);
        CHECK(m->from <= m->to && m->to <= n, marked);
        for (size_t k = 0; k < count; k++) CHECK(m->to <= spans[k].from || m->from >= spans[k].to, marked);
        for (size_t k = 0; k < m->suggestion_count; k++)
            CHECK(strstr(m->suggestions[k], "\xEF\xBF\xBC") == NULL, marked);
    }
    return res;
}

static int file_is(const char *path, const char *want) {
    char buf[1024] = {0};
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t got = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    return got == strlen(want) && strcmp(buf, want) == 0;
}

static ll_speller *load_speller(ll_engine **e, const char *code) {
    ll_speller *sp = NULL;
    *e = NULL;
    CHECK(ll_engine_new(e) == LL_OK && ll_engine_load_language(*e, code, NULL) == LL_OK &&
          ll_engine_get_speller(*e, code, &sp) == LL_OK, "load a speller");
    return sp;
}

static int is_wrong(const ll_speller *sp, const char *word) {
    int miss = -1;
    return ll_speller_check(sp, word, &miss) == LL_OK && miss == 1;
}

static void test_load_speller_only(void) {
    char tmp[] = "/tmp/ll-speller-test-XXXXXX";
    char *dir = mkdtemp(tmp);
    CHECK(dir != NULL, "mkdtemp speller only");
    if (!dir) return;
    char grammar[64];
    snprintf(grammar, sizeof(grammar), "%s/grammar.xml", dir);
    CHECK(write_text_file(grammar, "<rules") == 0, "write damaged rules");
    static const char *const text = "Los niños juega.";
    ll_engine *e = NULL;
    ll_speller *sp = NULL, *other = NULL, *again = NULL;
    ll_result *res = NULL;
    ll_language_info info = LL_LANGUAGE_INFO_INIT;
    size_t n = 0;
    CHECK(ll_engine_new(&e) == LL_OK && ll_engine_load_speller(e, "es_AR", NULL) == LL_OK &&
          ll_engine_get_speller(e, "es-AR", &sp) == LL_OK, "load only the speller");
    CHECK(sp && is_wrong(sp, "cassa") && !is_wrong(sp, "casa"), "it checks words");
    CHECK(ll_check(e, "es-AR", text, NULL, &res) == LL_ERROR_LANGUAGE_NOT_LOADED && res == NULL &&
          strstr(ll_last_error(), "only the speller") != NULL, "it does not check text");
    CHECK(ll_engine_rule_count(e, "es-AR", &n) == LL_ERROR_LANGUAGE_NOT_LOADED, "it has no rules");
    CHECK(ll_engine_diagnostic_count(e, "es-AR", &n) == LL_OK, "its diagnostics can be read");
    CHECK(ll_engine_language_info(e, 0, &info) == LL_OK && strcmp(info.code, "es-AR") == 0 &&
          (info.features & LL_FEATURE_SPELLING) && !(info.features & LL_FEATURE_GRAMMAR),
          "its features say that it only has spelling");
    CHECK(sp && ll_speller_add_word(sp, "zzmine") == LL_OK &&
          ll_speller_add_ignore_word(sp, "zzignored") == LL_OK &&
          ll_speller_add_prohibit_word(sp, "casa") == LL_OK, "change the words");

    CHECK(ll_engine_load_language(e, "es-AR", dir) == LL_ERROR_LOAD_FAILED, "the rules are damaged");
    CHECK(sp && !is_wrong(sp, "zzmine") && is_wrong(sp, "cassa") &&
          ll_check(e, "es-AR", text, NULL, &res) == LL_ERROR_LANGUAGE_NOT_LOADED,
          "the speller works after a failed load");

    CHECK(ll_engine_load_language(e, "es-AR", NULL) == LL_OK && ll_engine_language_count(e, &n) == LL_OK &&
          n == 1, "add the rules to the same language");
    /* Another language moves the first one in memory. */
    CHECK(ll_engine_load_speller(e, "it", NULL) == LL_OK && ll_engine_get_speller(e, "it", &other) == LL_OK &&
          is_wrong(other, "zzmine"), "load another speller");
    CHECK(ll_engine_get_speller(e, "es-AR", &again) == LL_OK && again == sp, "it is the same speller");
    CHECK(sp && !is_wrong(sp, "zzmine") && !is_wrong(sp, "zzignored") && is_wrong(sp, "casa"),
          "the changes to the words stay");
    CHECK(ll_check(e, "es-AR", text, NULL, &res) == LL_OK && ll_result_count(res) == 1, "now it checks text");
    ll_result_free(res);
    CHECK(ll_engine_load_speller(e, "es_ar", dir) == LL_OK && ll_engine_language_count(e, &n) == LL_OK && n == 2,
          "the speller of a loaded language is there");
    CHECK(ll_engine_load_speller(e, "zz", NULL) == LL_ERROR_UNSUPPORTED_LANGUAGE &&
          ll_engine_load_speller(e, NULL, NULL) == LL_ERROR_INVALID_ARGUMENT, "errors of the speller");
    CHECK(ll_engine_unload_language(e, "it") == LL_OK, "unload a speller");
    ll_engine_free(e);
    remove_flat_dir(dir);
    rmdir(dir);
}

/* The rest of a load does not change what the words say, in any language. */
static void test_load_speller_all(void) {
    static const char *const codes[] = {"es", "gl", "it", "da", "sk", "ro", "en-GB", "fr",
                                        "ast", "br", "pt-BR", "de-CH", "ca"};
    static const char *const words[] = {"casa", "Haus", "house", "maison", "xqzw", "problema", "Strasse", "colour"};
    for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
        ll_engine *e = NULL;
        ll_speller *sp = NULL;
        ll_result *res = NULL;
        int before[8];
        CHECK(ll_engine_new(&e) == LL_OK && ll_engine_load_speller(e, codes[i], NULL) == LL_OK, codes[i]);
        int rc = ll_engine_get_speller(e, codes[i], &sp);
        CHECK(rc == (ll_language_has_speller(codes[i]) ? LL_OK : LL_ERROR_NOT_SUPPORTED), codes[i]);
        for (int w = 0; sp && w < 8; w++) before[w] = is_wrong(sp, words[w]);
        CHECK(!sp || before[4], "a word of no language");
        CHECK(ll_engine_load_language(e, codes[i], NULL) == LL_OK, codes[i]);
        for (int w = 0; sp && w < 8; w++) CHECK(is_wrong(sp, words[w]) == before[w], codes[i]);
        CHECK(ll_check(e, codes[i], "Xqzw.", NULL, &res) == LL_OK && (!sp || ll_result_count(res) > 0), codes[i]);
        ll_result_free(res);
        ll_engine_free(e);
    }
}

static void test_user_dictionary_file(void) {
    char tmp[] = "/tmp/ll-user-test-XXXXXX";
    char *dir = mkdtemp(tmp);
    CHECK(dir != NULL, "mkdtemp user dictionary");
    if (!dir) return;
    char *path = join_tmp(dir, "words.dic"), *link = join_tmp(dir, "link.dic"), *other = join_tmp(dir, "other.dic");
    ll_engine *a, *b;
    ll_speller *sa = load_speller(&a, "es"), *sb = load_speller(&b, "es");
    if (path && link && other && sa && sb) {
        /* Two programs with the same file. */
        CHECK(write_text_file(path, "# mine\n\nzzone # x") == 0 && chmod(path, 0600) == 0 &&
              symlink(path, link) == 0, "write a shared user dictionary");
        CHECK(ll_speller_set_user_dictionary(sa, path) == LL_OK &&
              ll_speller_set_user_dictionary(sb, link) == LL_OK, "two programs share a user dictionary");
        CHECK(ll_speller_add_word(sa, "zztwo") == LL_OK && ll_speller_add_word(sb, "C#") == LL_OK &&
              ll_speller_add_word(sb, "zztwo") == LL_OK, "both add words");
        CHECK(file_is(path, "# mine\n\nzzone # x\nzztwo\nC#\n"), "the words of both and the comment stay");
        struct stat st;
        CHECK(lstat(link, &st) == 0 && S_ISLNK(st.st_mode) && stat(path, &st) == 0 && (st.st_mode & 0777) == 0600,
              "the link and the permissions stay");
        CHECK(ll_speller_remove_word(sa, "zztwo") == LL_OK && file_is(path, "# mine\n\nzzone # x\nC#\n"),
              "one word is removed");
        CHECK(ll_speller_add_word(sa, "zz\nyy") == LL_ERROR_INVALID_ARGUMENT &&
              ll_speller_add_word(sa, "#zz") == LL_ERROR_INVALID_ARGUMENT, "words that a line cannot hold");
        CHECK(ll_speller_set_user_dictionary(sb, other) == LL_OK && ll_speller_add_word(sb, "zzthree") == LL_OK &&
              file_is(other, "zzthree\n"), "words are not copied to another dictionary");
        ll_engine_free(b);
        sb = load_speller(&b, "es");
        CHECK(is_wrong(sb, "C#") && ll_speller_set_user_dictionary(sb, path) == LL_OK && !is_wrong(sb, "C#"),
              "C# is read back");
    }
    ll_engine_free(a);
    ll_engine_free(b);
    remove_flat_dir(dir);
    rmdir(dir);
    free(path);
    free(link);
    free(other);
}

static void test_dictionary_encoding(void) {
    char tmp[] = "/tmp/ll-enc-test-XXXXXX";
    if (!ll_hunspell_available()) return;
    char *dir = mkdtemp(tmp);
    CHECK(dir != NULL, "mkdtemp encodings");
    if (!dir) return;
    /* The same word in each encoding: "ni\u00f1o", "\u0436\u0443\u043a". */
    static const struct { const char *name, *aff, *dic, *word, *wrong; } cases[] = {
        {"xa_XA", "SET ISO8859-1\nTRY o\n", "1\nni\xf1o\n", "ni\xc3\xb1o", "ni\xc3\xb1"},
        {"xb_XB", "TRY o\n", "1\nni\xf1o\n", "ni\xc3\xb1o", "ni\xc3\xb1"},
        {"xc_XC", "SET KOI8-R\nTRY \xcb\n", "1\n\xd6\xd5\xcb\n", "\xd0\xb6\xd1\x83\xd0\xba", "\xd0\xb6\xd1\x83"},
        {"xd_XD", "SET microsoft-cp1251\nTRY \xea\n", "1\n\xe6\xf3\xea\n", "\xd0\xb6\xd1\x83\xd0\xba", "\xd0\xb6\xd1\x83"},
        {"xe_XE", "SET NO-SUCH\n", "1\nhola\n", NULL, NULL},
    };
    const char *old_path = getenv("LIBLANGUAGE_HUNSPELL_PATH");
    char *saved_path = old_path ? strdup(old_path) : NULL;
    setenv("LIBLANGUAGE_HUNSPELL_PATH", dir, 1);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char name[32];
        snprintf(name, sizeof(name), "%s.aff", cases[i].name);
        char *aff = join_tmp(dir, name);
        snprintf(name, sizeof(name), "%s.dic", cases[i].name);
        char *dic = join_tmp(dir, name);
        CHECK(aff && dic && write_text_file(aff, cases[i].aff) == 0 && write_text_file(dic, cases[i].dic) == 0,
              "write an encoded dictionary");
        free(aff);
        free(dic);
        if (!cases[i].word) {
            ll_engine *e = NULL;
            CHECK(ll_engine_new(&e) == LL_OK && ll_engine_load_language(e, cases[i].name, NULL) == LL_ERROR_LOAD_FAILED &&
                  strstr(ll_last_error(), "NO-SUCH"), "an unknown encoding is an error");
            ll_engine_free(e);
            continue;
        }
        ll_engine *e;
        ll_speller *sp = load_speller(&e, cases[i].name);
        char **sug = NULL;
        size_t n = 0;
        CHECK(sp && !is_wrong(sp, cases[i].word) && is_wrong(sp, cases[i].wrong) && is_wrong(sp, "\xe6\xbc\xa2" "a"),
              cases[i].name);
        char text[64];
        ll_result *res = NULL;
        snprintf(text, sizeof(text), "%s 12 %s", cases[i].word, cases[i].wrong);
        CHECK(ll_check(e, cases[i].name, text, NULL, &res) == LL_OK && ll_result_count(res) == 1,
              "one mistake in the text");
        ll_result_free(res);
        CHECK(sp && ll_speller_suggest(sp, cases[i].wrong, 0, &sug, &n) == LL_OK && n > 0 &&
              strcmp(sug[0], cases[i].word) == 0, "suggestions are in UTF-8");
        ll_suggestions_free(sug, n);
        ll_engine_free(e);
    }
    if (saved_path) setenv("LIBLANGUAGE_HUNSPELL_PATH", saved_path, 1);
    else unsetenv("LIBLANGUAGE_HUNSPELL_PATH");
    free(saved_path);
    remove_flat_dir(dir);
    rmdir(dir);
}

static int code_is(const char *code, const char *asked) {
    for (; *code && *asked; code++, asked++)
        if (*code != *asked && !(*code == '-' && *asked == '_')) return 0;
    return !*code && !*asked;
}

/* The entry of a code in the list of available languages, or NULL. */
static const char *available_name(ll_engine *e, const char *code, ll_language_info *out) {
    size_t n = 0;
    CHECK(ll_engine_available_count(e, &n) == LL_OK, "available count");
    for (size_t i = 0; i < n; i++) {
        *out = (ll_language_info)LL_LANGUAGE_INFO_INIT;
        if (ll_engine_available_info(e, i, out) == LL_OK && strcmp(out->code, code) == 0) return out->name;
    }
    return NULL;
}

static void test_available_languages(void) {
    char tmp[] = "/tmp/ll-available-XXXXXX";
    char *dir = mkdtemp(tmp);
    CHECK(dir != NULL, "mkdtemp available languages");
    if (!dir) return;
    char *aff = join_tmp(dir, "es_AR.aff"), *dic = join_tmp(dir, "es_AR.dic");
    char *aff2 = join_tmp(dir, "es_ES.aff"), *dic2 = join_tmp(dir, "es_ES.dic");
    char *pack = join_tmp(dir, "it.llpack");
    CHECK(aff && dic && aff2 && dic2 && pack && write_text_file(aff, "SET UTF-8\n") == 0 &&
          write_text_file(dic, "1\nhola\n") == 0 && write_text_file(aff2, "SET UTF-8\n") == 0 &&
          write_text_file(dic2, "1\nhola\n") == 0, "write available dictionaries");
    const char *old_path = getenv("LIBLANGUAGE_HUNSPELL_PATH");
    char *saved_path = old_path ? strdup(old_path) : NULL;
    setenv("LIBLANGUAGE_HUNSPELL_PATH", dir, 1);
    int hunspell = ll_hunspell_available();
    ll_engine *e = NULL;
    CHECK(ll_engine_new(&e) == LL_OK, "available engine_new");

    ll_language_info in = LL_LANGUAGE_INFO_INIT, it = LL_LANGUAGE_INFO_INIT;
    const char *name = available_name(e, "es", &in);
    CHECK(name && strcmp(name, "Spanish") == 0 && in.data_dir && (in.features & LL_FEATURE_GRAMMAR) &&
          (in.features & LL_FEATURE_SPELLING), "es is available");
    name = available_name(e, "es-AR", &in);
    CHECK(!!name == hunspell && (!name || (strcmp(name, "Spanish") == 0 && (in.features & LL_FEATURE_GRAMMAR))),
          "a region with a dictionary is listed with the grammar of its language");
    CHECK(!available_name(e, "es-ES", &in), "es-ES is es");
    name = available_name(e, "de", &in);
    CHECK(name && !(in.features & LL_FEATURE_SPELLING) == !hunspell, "German spelling needs libhunspell");
    CHECK(available_name(e, "it", &it) && (it.features & LL_FEATURE_SPELLING), "Italian has spelling");
    in = (ll_language_info)LL_LANGUAGE_INFO_INIT;
    CHECK(ll_engine_find_available(e, "es_mx", &in) == LL_OK && strcmp(in.code, "es-MX") == 0 &&
          (in.features & LL_FEATURE_GRAMMAR), "a region that is not listed");
    size_t n = 0;
    CHECK(ll_engine_available_count(e, &n) == LL_OK &&
          ll_engine_available_info(e, n, &in) == LL_ERROR_INVALID_ARGUMENT, "available bounds");
    ll_language_info zero = {0};
    CHECK(ll_engine_available_info(e, 0, &zero) == LL_ERROR_ABI_MISMATCH &&
          ll_engine_find_available(e, "es", &zero) == LL_ERROR_ABI_MISMATCH, "available ABI");

    /* A directory of the engine comes before the compiled-in ones, also for
     * what is put there later. */
    CHECK(ll_engine_add_data_path(e, "") == LL_ERROR_INVALID_ARGUMENT &&
          ll_engine_add_data_path(e, "/nonexistent/packs") == LL_OK &&
          ll_engine_add_data_path(e, dir) == LL_OK && ll_engine_add_data_path(e, dir) == LL_OK, "add data paths");
    CHECK(available_name(e, "it", &in) && in.data_dir == it.data_dir, "Italian is still the compiled-in one");
    CHECK(write_text_file(pack, "not a pack") == 0, "write a damaged pack");
    CHECK(available_name(e, "it", &in) && strcmp(in.data_dir, pack) == 0, "the new pack comes first");
    CHECK(ll_engine_load_language(e, "it", NULL) == LL_ERROR_LOAD_FAILED, "a damaged pack does not load");
    ll_engine_free(e);

    /* Only the dictionary, without the Spanish pack: nothing at data_dir is
     * still an error when it was given. */
    CHECK(ll_engine_new(&e) == LL_OK, "second available engine_new");
    CHECK(ll_engine_load_language(e, "es-AR", dir) == LL_ERROR_NOT_FOUND, "no pack in data_dir");
    ll_engine_free(e);
    if (saved_path) setenv("LIBLANGUAGE_HUNSPELL_PATH", saved_path, 1);
    else unsetenv("LIBLANGUAGE_HUNSPELL_PATH");
    free(saved_path);
    free(aff); free(dic); free(aff2); free(dic2); free(pack);
    remove_flat_dir(dir);
    rmdir(dir);
}

static void test_region_variants(void) {
    if (!ll_hunspell_available()) return;
    static const struct { const char *code, *rule; } cases[] = {
        {"de-LI", "SWISS_GERMAN_SPELLER_RULE"}, {"de_LU", "GERMAN_SPELLER_RULE"}};
    for (size_t i = 0; i < 2; i++) {
        ll_engine *e = NULL;
        ll_language_info li = LL_LANGUAGE_INFO_INIT;
        ll_rule_info ri = LL_RULE_INFO_INIT;
        CHECK(ll_engine_new(&e) == LL_OK && ll_engine_load_language(e, cases[i].code, NULL) == LL_OK, cases[i].code);
        CHECK(ll_engine_find_rule(e, cases[i].code, cases[i].rule, &ri) == LL_OK && ri.is_spelling,
              "the speller of the variant");
        CHECK(ll_engine_language_info(e, 0, &li) == LL_OK && strcmp(li.name, "German") == 0 &&
              code_is(li.code, cases[i].code), "the code that was asked for");
        ll_result *res = NULL;
        CHECK(ll_check(e, cases[i].code, "Die Straße ist lang.", NULL, &res) == LL_OK &&
              ll_result_count(res) == (i == 0), "ß is a mistake in Liechtenstein only");
        for (size_t j = 0; j < ll_result_count(res); j++) {
            const ll_match *m = ll_result_get(res, j);
            CHECK(m->is_spelling && m->suggestion_count && strcmp(m->suggestions[0], "Strasse") == 0,
                  "Swiss suggestion");
        }
        ll_result_free(res);
        CHECK(ll_engine_unload_language(e, i ? "DE-lu" : "de_li") == LL_OK, "unload with another spelling");
        CHECK(ll_engine_unload_language(e, cases[i].code) == LL_ERROR_LANGUAGE_NOT_LOADED, "it was unloaded");
        ll_engine_free(e);
    }
}

static void test_match_is_spelling(void) {
    ll_result *res = NULL;
    CHECK(ll_check(g_engine, "es", "Los niños juega con la pelotta.", NULL, &res) == LL_OK, "check spelling flag");
    size_t spelling = 0, grammar = 0;
    for (size_t i = 0; i < ll_result_count(res); i++) {
        const ll_match *m = ll_result_get(res, i);
        CHECK(m->struct_size == sizeof(*m) &&
              m->is_spelling == (strncmp(m->rule_id, "MORFOLOGIK_RULE", 15) == 0), "is_spelling");
        if (m->is_spelling) spelling++;
        else grammar++;
    }
    CHECK(spelling == 1 && grammar >= 1, "a match of each kind");
    ll_result_free(res);
}

static void test_system_and_user_dictionaries(void) {
    char tmp[] = "/tmp/ll-dict-test-XXXXXX";
    char *dir = mkdtemp(tmp);
    CHECK(dir != NULL, "mkdtemp system dictionary");
    if (!dir) return;
    char *aff = join_tmp(dir, "xx_XX.aff");
    char *dic = join_tmp(dir, "xx_XX.dic");
    char *user_path = join_tmp(dir, "user.dic");
    CHECK(aff && dic && user_path, "dictionary paths");
    if (!aff || !dic || !user_path) {
        free(aff); free(dic); free(user_path);
        remove_flat_dir(dir);
        rmdir(dir);
        return;
    }
    CHECK(write_text_file(aff, "SET UTF-8\nTRY abcdefghijklmnopqrstuvwxyz\n") == 0,
          "write test aff");
    CHECK(write_text_file(dic, "3\nhola\ncasa\nlibro\n") == 0, "write test dic");
    CHECK(write_text_file(user_path, "# a comment\n\npreloaded\n") == 0, "write user dictionary");

    const char *old_path = getenv("LIBLANGUAGE_HUNSPELL_PATH");
    char *saved_path = old_path ? strdup(old_path) : NULL;
    setenv("LIBLANGUAGE_HUNSPELL_PATH", dir, 1);

    ll_engine *e = NULL;
    CHECK(ll_engine_new(&e) == LL_OK, "dictionary engine_new");
    if (e) {
        ll_language_info di = LL_LANGUAGE_INFO_INIT;
        if (ll_hunspell_available())
            CHECK(ll_engine_find_available(e, "xx_xx", &di) == LL_OK && strcmp(di.code, "xx-XX") == 0 &&
                  di.features == LL_FEATURE_SPELLING && strcmp(di.data_dir, dir) == 0,
                  "available system dictionary");
        else
            CHECK(ll_engine_find_available(e, "xx_xx", &di) == LL_ERROR_NOT_SUPPORTED,
                  "a system dictionary is not available without libhunspell");
        CHECK(ll_engine_find_available(e, "xx-YY", &di) == LL_ERROR_UNSUPPORTED_LANGUAGE,
              "unknown language is not available");
        CHECK(ll_language_is_installed("xx_XX", NULL) == 1, "system dictionary installed");
        CHECK(ll_language_is_installed("xx-YY", NULL) == 0, "missing system dictionary");
        CHECK(ll_language_has_speller("xx-XX") == ll_hunspell_available(),
              "system dictionary has speller when built with libhunspell");
        int rc = ll_engine_load_language(e, "xx_XX", NULL);
        if (!ll_hunspell_available()) {
            CHECK(rc == LL_ERROR_NOT_SUPPORTED, "system dictionary needs libhunspell");
        } else {
            CHECK(rc == LL_OK, "load system dictionary");
            ll_speller *sp = NULL;
            CHECK(ll_engine_get_speller(e, "xx-XX", &sp) == LL_OK && sp != NULL,
                  "speller of system dictionary");
            int miss = -1;
            CHECK(sp && ll_speller_check(sp, "hola", &miss) == LL_OK && miss == 0,
                  "system dictionary accepts hola");
            CHECK(sp && ll_speller_check(sp, "holaa", &miss) == LL_OK && miss == 1,
                  "system dictionary rejects holaa");
            char **sug = NULL;
            size_t nsug = 0;
            CHECK(sp && ll_speller_suggest(sp, "holaa", 3, &sug, &nsug) == LL_OK && nsug >= 1,
                  "system dictionary suggests");
            ll_suggestions_free(sug, nsug);
            ll_result *res = NULL;
            CHECK(ll_check(e, "xx-XX", "hola holaa", NULL, &res) == LL_OK && res &&
                  ll_result_count(res) == 1 &&
                  strcmp(ll_result_get(res, 0)->rule_id, "HUNSPELL_RULE") == 0,
                  "system dictionary checks text");
            ll_result_free(res);
            size_t nrules = 0;
            CHECK(ll_engine_rule_count(e, "xx-XX", &nrules) == LL_OK && nrules == 1,
                  "system dictionary rule count");
            ll_language_info li = LL_LANGUAGE_INFO_INIT;
            CHECK(ll_engine_language_info(e, 0, &li) == LL_OK &&
                  strcmp(li.code, "xx-XX") == 0 && strcmp(li.name, "xx-XX") == 0 &&
                  (li.features & LL_FEATURE_SPELLING), "system language info");

            CHECK(ll_speller_set_user_dictionary(sp, dir) == LL_ERROR_IO,
                  "user dictionary path that is a directory is an I/O error");
            CHECK(sp && ll_speller_set_user_dictionary(sp, user_path) == LL_OK,
                  "load user dictionary of system dictionary");
            CHECK(sp && ll_speller_check(sp, "preloaded", &miss) == LL_OK && miss == 0,
                  "user dictionary preloaded word");
            CHECK(sp && ll_speller_add_word(sp, "zzadded") == LL_OK,
                  "add user word with file");
            size_t nw = 0;
            CHECK(sp && ll_speller_user_word_count(sp, &nw) == LL_OK && nw == 2,
                  "user word count");
            const char *w0 = NULL, *w1 = NULL;
            CHECK(sp && ll_speller_user_word_get(sp, 0, &w0) == LL_OK &&
                  ll_speller_user_word_get(sp, 1, &w1) == LL_OK &&
                  w0 && w1 && strcmp(w0, "preloaded") == 0 && strcmp(w1, "zzadded") == 0,
                  "user words sorted");
            ll_engine_unload_language(e, "xx-XX");
            CHECK(ll_engine_load_language(e, "xx-XX", NULL) == LL_OK,
                  "reload system dictionary");
            CHECK(ll_engine_get_speller(e, "xx-XX", &sp) == LL_OK && sp != NULL,
                  "speller after reload");
            CHECK(sp && ll_speller_set_user_dictionary(sp, user_path) == LL_OK,
                  "reload user dictionary");
            CHECK(sp && ll_speller_check(sp, "preloaded", &miss) == LL_OK && miss == 0 &&
                  ll_speller_check(sp, "zzadded", &miss) == LL_OK && miss == 0,
                  "user words persisted");
            CHECK(sp && ll_speller_remove_word(sp, "preloaded") == LL_OK &&
                  ll_speller_check(sp, "preloaded", &miss) == LL_OK && miss == 1,
                  "removed user word persists");
        }
        ll_engine_free(e);
    }

    /* Regional locale: base Spanish grammar + exact system dictionary. */
    char *es_ar_aff = join_tmp(dir, "es_AR.aff");
    char *es_ar_dic = join_tmp(dir, "es_AR.dic");
    char *es_es_aff = join_tmp(dir, "es_ES.aff");
    char *es_es_dic = join_tmp(dir, "es_ES.dic");
    CHECK(es_ar_aff && es_ar_dic && es_es_aff && es_es_dic, "regional dictionary paths");
    if (es_ar_aff && es_ar_dic && es_es_aff && es_es_dic) {
        CHECK(write_text_file(es_ar_aff, "SET UTF-8\nTRY abcdefghijklmnopqrstuvwxyz\n") == 0 &&
              write_text_file(es_ar_dic, "2\nhola\nzzarg\n") == 0 &&
              write_text_file(es_es_aff, "SET UTF-8\nTRY abcdefghijklmnopqrstuvwxyz\n") == 0 &&
              write_text_file(es_es_dic, "2\nhola\nzzesp\n") == 0,
              "write regional dictionaries");
        CHECK(ll_engine_new(&e) == LL_OK, "regional dictionary engine_new");
        if (e) {
            CHECK(ll_engine_load_language(e, "es_AR", NULL) == LL_OK,
                  "load es_AR with Spanish base pack");
            ll_language_info li = LL_LANGUAGE_INFO_INIT;
            size_t nr = 0;
            CHECK(ll_engine_language_info(e, 0, &li) == LL_OK &&
                  strcmp(li.code, "es-AR") == 0 && strcmp(li.name, "Spanish") == 0 &&
                  strcmp(li.locale, "es-AR") == 0 && (li.features & LL_FEATURE_GRAMMAR) &&
                  (li.features & LL_FEATURE_SPELLING), "es-AR language metadata");
            CHECK(ll_engine_rule_count(e, "es-ar", &nr) == LL_OK && nr > 1000,
                  "es-AR has Spanish grammar rules");
            ll_result *res = NULL;
            CHECK(ll_check(e, "es_AR", "Los niños juega.", NULL, &res) == LL_OK && res != NULL,
                  "es-AR checks with Spanish grammar");
            int saw_agreement = 0;
            for (size_t i = 0; res && i < ll_result_count(res); i++) {
                const ll_match *m = ll_result_get(res, i);
                if (strncmp(m->rule_id, "SUJETO_VERBO_NUMERO", 19) == 0) saw_agreement = 1;
            }
            CHECK(saw_agreement, "es-AR runs Spanish native/extension rules");
            ll_result_free(res);
            ll_speller *sp = NULL;
            CHECK(ll_engine_get_speller(e, "es-AR", &sp) == LL_OK && sp != NULL, "es-AR speller");
            int miss = -1;
            CHECK(sp && ll_speller_check(sp, "hola", &miss) == LL_OK && miss == 0,
                  "es-AR accepts hola");
            CHECK(sp && ll_speller_check(sp, "holaa", &miss) == LL_OK && miss == 1,
                  "es-AR rejects holaa");
            if (ll_hunspell_available()) {
                CHECK(sp && ll_speller_check(sp, "zzarg", &miss) == LL_OK && miss == 0,
                      "es-AR accepts the words of its system dictionary");
                CHECK(sp && !is_wrong(sp, "ortonormal") && !is_wrong(sp, "birome"),
                      "es-AR keeps the words of the pack");
                CHECK(sp && ll_speller_check(sp, "zzesp", &miss) == LL_OK && miss == 1,
                      "es-AR does not use another region dictionary");
            }
            ll_engine_free(e);
        }
        CHECK(ll_engine_new(&e) == LL_OK, "es_ES engine_new");
        if (e) {
            CHECK(ll_engine_load_language(e, "es_ES", NULL) == LL_OK,
                  "load es_ES with Spanish base pack");
            ll_speller *sp = NULL;
            CHECK(ll_engine_get_speller(e, "es_ES", &sp) == LL_OK && sp != NULL, "es-ES speller");
            int miss = -1;
            CHECK(sp && ll_speller_check(sp, "casa", &miss) == LL_OK && miss == 0,
                  "es-ES accepts casa");
            CHECK(sp && ll_speller_check(sp, "zzesp", &miss) == LL_OK && miss == 1,
                  "es-ES keeps the curated Spanish dictionary");
            ll_engine_free(e);
        }
    }
    free(es_ar_aff);
    free(es_ar_dic);
    free(es_es_aff);
    free(es_es_dic);

    /* User dictionary with a Morfologik language (main speller). */
    CHECK(write_text_file(user_path, "# a comment\n\nzzadded\n") == 0,
          "reset user dictionary for es");
    CHECK(ll_engine_new(&e) == LL_OK, "user dictionary engine_new");
    if (e) {
        CHECK(ll_engine_load_language(e, "es", NULL) == LL_OK, "load es for user dictionary");
        ll_speller *sp = NULL;
        CHECK(ll_engine_get_speller(e, "es", &sp) == LL_OK && sp != NULL, "es speller");
        CHECK(sp && ll_speller_set_user_dictionary(sp, user_path) == LL_OK,
              "load user dictionary of es");
        int miss = -1;
        CHECK(sp && ll_speller_check(sp, "zzadded", &miss) == LL_OK && miss == 0,
              "es reads persisted user word");
        CHECK(sp && ll_speller_add_word(sp, "zzmorf") == LL_OK, "es add user word");
        CHECK(sp && ll_speller_check(sp, "zzmorf", &miss) == LL_OK && miss == 0,
              "es accepts added user word");
        CHECK(sp && ll_speller_remove_word(sp, "zzadded") == LL_OK, "es remove user word");
        CHECK(sp && ll_speller_check(sp, "zzadded", &miss) == LL_OK && miss == 1,
              "es rejects removed user word");
        CHECK(sp && ll_speller_set_user_dictionary(sp, NULL) == LL_OK,
              "disable user dictionary");
        CHECK(sp && ll_speller_add_word(sp, "zzmemory") == LL_OK,
              "add word without user dictionary");
        FILE *f = fopen(user_path, "rb");
        CHECK(f != NULL, "user dictionary still exists");
        if (f) {
            char buf[256] = {0};
            size_t got = fread(buf, 1, sizeof(buf) - 1, f);
            fclose(f);
            CHECK(got > 0 && strstr(buf, "zzadded") == NULL && strstr(buf, "zzmorf") != NULL,
                  "user dictionary file contents");
        }
        ll_engine_free(e);
    }

    if (saved_path) {
        setenv("LIBLANGUAGE_HUNSPELL_PATH", saved_path, 1);
        free(saved_path);
    } else {
        unsetenv("LIBLANGUAGE_HUNSPELL_PATH");
    }
    remove_flat_dir(dir);
    rmdir(dir);
    free(aff);
    free(dic);
    free(user_path);
}

/* expected: the text of the only match, or NULL */
static void expect_spans(const char *code, const char *marked, const char *expected, const char *suggestion) {
    char text[512];
    ll_result *res = check_spans(code, marked, text);
    size_t n = ll_result_count(res);
    CHECK(n == (expected ? 1u : 0u), marked);
    if (n != (expected ? 1u : 0u))
        for (size_t i = 0; i < n; i++) printf("  %s\n", ll_result_get(res, i)->rule_id);
    if (expected && n == 1) {
        const ll_match *m = ll_result_get(res, 0);
        CHECK(m->to - m->from == strlen(expected) && strncmp(text + m->from, expected, m->to - m->from) == 0, marked);
        CHECK(m->suggestion_count > 0 && strcmp(m->suggestions[0], suggestion) == 0, marked);
    }
    ll_result_free(res);
}

static int span_status(const char *text, const void *spans, size_t count, size_t size) {
    ll_check_options opts;
    ll_check_options_init(&opts);
    opts.spans = (const ll_span *)spans;
    opts.span_count = count;
    opts.span_size = size;
    ll_result *res = NULL;
    int rc = ll_check(g_engine, "es", text, &opts, &res);
    CHECK((rc == LL_OK) == (res != NULL), "a result only without errors");
    ll_result_free(res);
    return rc;
}

static void test_spans(void) {
    expect_spans("en", "With legs [[a = 3 m]] and [[b = 4 m]], the the hypotenuse is [[c = sqrt(a^2 + b^2) = 5 m]].",
                 "the the", "the");
    expect_spans("en", "The [[n]]-th term is a [[k]]-dimensional vector.", NULL, NULL);
    expect_spans("en", "The value is [[x_1. foo bar]]. The matrix is large.", NULL, NULL);
    expect_spans("en", "This is an{{12}} test of [[x]].", "an", "a");
    expect_spans("es", "Con catetos [[a = 3 m]] y [[b = 4 m]], la la hipotenusa es [[c = sqrt(a^2) = 5 m]].", "la la", "la");
    expect_spans("es", "Si [[x^2 + y_1 > 0]], entonces los solución [[x]] es positiva.", "los solución", "la solución");
    expect_spans("es", "Las matriz [[[1, 2], [3, 4] ]] son cuadradas.", "Las matriz", "La matriz");
    expect_spans("es", "El término [[n]]-ésimo de la serie es [[1/n]].", NULL, NULL);
    expect_spans("es", "El término [[n]]\xE2\x80\x91\xC3\xA9simo de la serie es [[1/n]].", NULL, NULL);
    expect_spans("es", "El término [[n]] ésimo de la serie.", "ésimo", "estimó");
    expect_spans("es", "La temperatura{{1}} aumentan con el tiempo.", "aumentan", "aumenta");
    expect_spans("es", "La temperatura {{(1)}} aumentan con el tiempo {{[2]}}.", "aumentan", "aumenta");
    /* A mark next to the match stays out of it. */
    expect_spans("es", "Todo esto es un herror{{1}}.", "herror", "error");
    expect_spans("es", "Todo esto es un {{1}}herror.", "herror", "error");
    expect_spans("es", "Esta pala{{1}}bra es correcta.", NULL, NULL);
    expect_spans("es", "[[x]]", NULL, NULL);
    expect_spans("es", "{{x}}", NULL, NULL);

    /* Agreement across an object that names a noun, in the languages that have it. */
    expect_spans("es", "La matriz [[A]] es cuadrado.", "cuadrado", "cuadrada");
    expect_spans("es", "Los coeficientes [[a_i]] depende de la temperatura.", "depende", "dependen");
    expect_spans("es", "Sea [[y]] real. La función lineal [[f(x)]] tienen un máximo en [[x_0]].", "tienen", "tiene");
    expect_spans("es", "La matriz{{1}} [[A]] es cuadrado.", "cuadrado", "cuadrada");
    expect_spans("en", "The matrix [[A]] are square.", "are", "is");
    expect_spans("en", "The functions [[f]] has a maximum at [[x_0]].", "has", "have");
    expect_spans("es", "La matriz [[A]] es cuadrada. Los puntos [[P]] y [[Q]] son colineales.", NULL, NULL);
    expect_spans("es", "En el caso [[k]] al menos [[n]] términos son nulos.", NULL, NULL);
    expect_spans("en", "The film runs [[n]] minutes.", NULL, NULL);
    expect_spans("en", "The female lays [[n]] eggs.", NULL, NULL);
    /* One error: what knows the subject replaces "es cuadrada". */
    expect_spans("es", "Las matrices [[A]] es cuadradas.", "es cuadradas", "son cuadradas");
    expect_spans("es", "Las rectas [[r]] y [[s]] es perpendiculares.", "es perpendiculares", "son perpendiculares");
    expect_spans("es", "La proyección de [[S]] sobre el plano [[P]] son una recta.", "son", "es");
    {
        const char *t = "La matriz A es cuadrado.";
        ll_span name = {10, 11, LL_SPAN_OBJECT, 0};
        const char *id = "CONCORDANCIAS_ATRIBUTO", *other = "SUJETO_VERBO_NUMERO";
        for (int k = 0; k < 4; k++) {
            ll_check_options o = LL_CHECK_OPTIONS_INIT;
            o.spans = &name;
            o.span_count = 1;
            o.span_size = sizeof(name);
            if (k == 0) { o.exclude_rules = &id; o.exclude_rule_count = 1; }
            if (k == 1) { o.rules = &other; o.rule_count = 1; }
            if (k == 2) { o.rules = &id; o.rule_count = 1; }
            ll_result *r = NULL;
            int rc = k == 3 ? ll_check_sentence(g_engine, "es", t, &o, &r) : ll_check(g_engine, "es", t, &o, &r);
            CHECK(rc == LL_OK && ll_result_count(r) == (k < 2 ? 0u : 1u), "options in the second pass");
            ll_result_free(r);
        }
    }

    /* U+2011 has three bytes, although the token is "-". */
    expect_spans("es", "Esto es bien\xE2\x80\x91herror hoy.", "herror", "error");

    /* Lines and columns are those of the text, also after a line break in a span. */
    char text[512];
    ll_result *res = check_spans("es", "Sea [[\xC3\xA1\nb]] y los solución.", text);
    CHECK(ll_result_count(res) == 1 && ll_result_get(res, 0)->line == 2 && ll_result_get(res, 0)->column == 5,
          "line and column with spans");
    ll_result_free(res);

    /* No language says anything about the objects themselves. */
    static const char *const all[][2] = {
        {"es", "Si [[x_1 zz]], entonces [[y qq]] es positivo. [[x]] es grande."},
        {"gl", "Se [[x_1 zz]], ent\xC3\xB3n [[y qq]] \xC3\xA9 positivo. [[x]] \xC3\xA9 grande."},
        {"it", "Se [[x_1 zz]], allora [[y qq]] \xC3\xA8 positivo. Il termine [[n]]-esimo \xC3\xA8 grande."},
        {"da", "Hvis [[x_1 zz]], s\xC3\xA5 er [[y qq]] positiv. [[x]] er stor."},
        {"sk", "Ak [[x_1 zz]], potom [[y qq]] je kladn\xC3\xA9. [[x]] je ve\xC4\xBEk\xC3\xA9."},
        {"ro", "Dac\xC4\x83 [[x_1 zz]], atunci [[y qq]] este pozitiv. [[x]] este mare."},
        {"en", "If [[x_1 zz]], then [[y qq]] is positive. [[x]] is large."},
        {"fr", "Si [[x_1 zz]], alors [[y qq]] est positif. Le [[n]]-i\xC3\xA8me terme est grand."},
        {"ast", "Si [[x_1 zz]], ent\xC3\xB3s [[y qq]] ye positivu. [[x]] ye grande."},
        {"br", "Bras eo [[x_1 zz]]. [[y qq]] a zo bras."},
        {"pt-PT", "Se [[x_1 zz]], ent\xC3\xA3o [[y qq]] \xC3\xA9 positivo. O termo [[n]]-\xC3\xA9simo \xC3\xA9 grande."},
        {"de-DE", "Wenn [[x_1 zz]], dann ist [[y qq]] positiv. Das [[n]]-te Glied ist gro\xC3\x9F."},
        {"ca", "Si [[x_1 zz]], llavors [[y qq]] \xC3\xA9s positiu. El terme [[n]]-\xC3\xA8sim \xC3\xA9s gran."},
    };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) expect_spans(all[i][0], all[i][1], NULL, NULL);

    const char *t = "\xC3\xA1 b c";
    ll_span two[2] = {{0, 2, LL_SPAN_OBJECT, 0}, {3, 4, LL_SPAN_HIDDEN, 0}};
    CHECK(span_status(t, two, 2, sizeof(ll_span)) == LL_OK, "valid spans");
    CHECK(span_status(t, NULL, 1, sizeof(ll_span)) == LL_ERROR_INVALID_ARGUMENT, "NULL spans");
    CHECK(span_status(t, two, 2, 0) == LL_ERROR_INVALID_ARGUMENT, "span_size not set");
    CHECK(span_status(t, NULL, 0, 0) == LL_OK, "no spans");
    ll_span bad[] = {{1, 2, LL_SPAN_OBJECT, 0}, {0, 1, LL_SPAN_OBJECT, 0}, {3, 3, LL_SPAN_OBJECT, 0},
                     {4, 3, LL_SPAN_OBJECT, 0}, {3, 99, LL_SPAN_OBJECT, 0}, {3, 4, 0, 0}, {3, 4, 77, 0},
                     {3, 4, LL_SPAN_OBJECT, 1}};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
        CHECK(span_status(t, &bad[i], 1, sizeof(ll_span)) == LL_ERROR_INVALID_ARGUMENT, "invalid span");
    ll_span order[2] = {two[1], two[0]}, overlap[2] = {{0, 4, LL_SPAN_OBJECT, 0}, {3, 5, LL_SPAN_OBJECT, 0}};
    CHECK(span_status(t, order, 2, sizeof(ll_span)) == LL_ERROR_INVALID_ARGUMENT, "spans out of order");
    CHECK(span_status(t, overlap, 2, sizeof(ll_span)) == LL_ERROR_INVALID_ARGUMENT, "spans that overlap");

    /* A client with a newer, larger ll_span. */
    struct { ll_span s; size_t extra; } newer[2] = {{two[0], 0}, {two[1], 0}};
    CHECK(span_status(t, newer, 2, sizeof(newer[0])) == LL_OK, "larger spans with defaults");
    newer[1].extra = 1;
    CHECK(span_status(t, newer, 2, sizeof(newer[0])) == LL_ERROR_INVALID_ARGUMENT, "unknown field in use");

    /* A client compiled with 0.4: the function must not write after its structure. */
    ll_check_options old;
    memset(&old, 0x5A, sizeof(old));
    (ll_check_options_init)(&old);
    CHECK(old.struct_size == offsetof(ll_check_options, spans) && old.include_spelling == 1, "0.4 options");
    CHECK(((unsigned char *)&old)[offsetof(ll_check_options, spans)] == 0x5A, "0.4 options are not overrun");
    res = NULL;
    CHECK(ll_check(g_engine, "es", "Hola.", &old, &res) == LL_OK && res, "0.4 options have no spans");
    ll_result_free(res);
}

int main(void) {
    CHECK(ll_engine_new(&g_engine) == 0, "engine_new");
    if (!g_engine) return 1;
    CHECK(ll_engine_load_language(g_engine, "es", NULL) == 0, "load_language es");
    CHECK(ll_engine_load_language(g_engine, "gl", NULL) == 0, "load_language gl");
    CHECK(ll_engine_load_language(g_engine, "it", NULL) == 0, "load_language it");
    CHECK(ll_engine_load_language(g_engine, "da", NULL) == 0, "load_language da");
    CHECK(ll_engine_load_language(g_engine, "sk", NULL) == 0, "load_language sk");
    CHECK(ll_engine_load_language(g_engine, "en", NULL) == 0, "load_language en");
    CHECK(ll_engine_load_language(g_engine, "ro", NULL) == 0, "load_language ro");
    CHECK(ll_engine_load_language(g_engine, "fr", NULL) == 0, "load_language fr");
    CHECK(ll_engine_load_language(g_engine, "ast", NULL) == 0, "load_language ast");
    CHECK(ll_engine_load_language(g_engine, "br", NULL) == 0, "load_language br");
    CHECK(ll_engine_load_language(g_engine, "pt-BR", NULL) == 0, "load_language pt-BR");
    CHECK(ll_engine_load_language(g_engine, "pt-PT", NULL) == 0, "load_language pt-PT");
    CHECK(ll_engine_load_language(g_engine, "pt-MZ", NULL) == 0, "load_language pt-MZ");
    CHECK(ll_engine_load_language(g_engine, "de-DE", NULL) == 0, "load_language de-DE");
    CHECK(ll_engine_load_language(g_engine, "de-CH", NULL) == 0, "load_language de-CH");
    CHECK(ll_engine_load_language(g_engine, "ca", NULL) == 0, "load_language ca");
    CHECK(ll_engine_load_language(g_engine, "ca-ES-valencia", NULL) == 0, "load_language ca-ES-valencia");
    if (g_engine->n_langs < 17) return 1;
    g_lang = &g_engine->langs[0];
    g_gl = &g_engine->langs[1];
    g_it = &g_engine->langs[2];
    g_da = &g_engine->langs[3];
    g_sk = &g_engine->langs[4];
    g_en = &g_engine->langs[5];
    g_ro = &g_engine->langs[6];
    g_fr = &g_engine->langs[7];
    g_ast = &g_engine->langs[8];
    g_br = &g_engine->langs[9];
    test_fsa_tagger();
    test_tokenizer();
    test_speller();
    test_check_basic();
    test_filters();
    test_english_and_global();
    test_srx_sentences();
    test_galician_pack();
    test_italian_pack();
    test_danish_pack();
    test_slovak_pack();
    test_english_pack();
    test_romanian_pack();
    test_french_pack();
    test_asturian_pack();
    test_breton_pack();
    test_portuguese_pack();
    test_german_pack();
    test_catalan_pack();
    test_languagetool_parity();
    test_cfsa_corruption();
    test_spanish_spelling();
    test_english_spelling();
    test_fast_regex();
    test_regex_java_semantics();
    test_pack_roundtrip();
    test_api_v2();
    test_hunspell_spellers();
    test_analysis_unload();
    test_user_rules();
    test_generic_native_rules();
    test_spanish_agreement();
    test_spanish_fixes();
    test_opening_sign_span();
    test_french_native_rules();
    test_english_curated_suggestions();
    test_english_suggestion_filter();
    test_rule_priorities();
    test_temp_off_rules();
    test_overlap_priority();
    test_picky_rules();
    test_english_avsan();
    test_new_java_rules();
    test_style_repeated_rules();
    test_english_coherency();
    test_english_variants();
    test_public_api();
    test_user_dictionary_file();
    test_load_speller_only();
    test_load_speller_all();
    test_dictionary_encoding();
    test_available_languages();
    test_region_variants();
    test_match_is_spelling();
    test_system_and_user_dictionaries();
    test_spans();
    test_extension_and_custom_rules();
    test_concurrency();
    ll_engine_free(g_engine);
    if (failures) {
        printf("%d test(s) failed\n", failures);
        return 1;
    }
    printf("all unit tests passed\n");
    return 0;
}
