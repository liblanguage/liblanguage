#include "lang/pt/portuguese.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Portuguese Java rules without a generic C counterpart: ACCENTUATION_CHECK_PT
 * and the PT_WORD_COHERENCY registration. The other native Portuguese rules are
 * registered by src/core/native_*.c. */

int ll_is_portuguese_code(const char *code) {
    return code && strncmp(code, "pt", 2) == 0 && (code[2] == '\0' || code[2] == '-');
}

const char *ll_portuguese_category(const char *code, const char *category_id) {
    static const struct {
        const char *id, *br, *pt;
    } PT_CATEGORIES[] = {
        {"STYLE", "Estilo",
         "Estilo"},
        {"TYPOS", "Erro de Escrita",
         "Erros Ortográficos"},
        {"REDUNDANCY", "Redundância",
         "Frases Redundantes"},
        {"WIKIPEDIA", "Regras específicas da Wikipédia",
         "Wikipédia"},
        {"COMPOUNDING", "Composição",
         "Palavras Compostas"},
        {"PUNCTUATION", "Acentuação",
         "Pontuação"},
        {"TYPOGRAPHY", "Tipografia",
         "Tipografia"},
        {"REPETITIONS", "Repetições",
         "Repetições"},
        {"SEMANTICS", "Semântica",
         "Semântica"},
        {"CONFUSED_WORDS", "Palavras normalmente confusas",
         "Confusão de Palavras"},
        {"CREATIVE_WRITING", "Dicas de estilo para uma escrita criativa",
         "Dicas de estilo para escrita creativa"},
    };
    int brazil = code && strcmp(code, "pt-BR") == 0;
    for (size_t i = 0; i < sizeof(PT_CATEGORIES) / sizeof(PT_CATEGORIES[0]); i++)
        if (strcmp(PT_CATEGORIES[i].id, category_id) == 0)
            return brazil ? PT_CATEGORIES[i].br : PT_CATEGORIES[i].pt;
    return category_id;
}

/* ------------------------------------------------------------------ */
/* PortugueseAccentuationCheckRule                                    */
/* ------------------------------------------------------------------ */

/* Gender/number classes used by the rule: masculine/feminine x singular/plural. */
enum { MS, FS, MP, FP, N_CLASSES };

static const char *const DETERMINER_RE[N_CLASSES] = {
    "D[^R].[MC][SN].*", "D[^R].[FC][SN].*", "D[^R].[MC][PN].*", "D[^R].[FC][PN].*"};
static const char *const NOUN_RE[N_CLASSES] = {"NC[MC][SN].*", "NC[FC][SN].*", "NC[MC][PN].*",
                                               "NC[FC][PN].*"};
static const char *const ADJECTIVE_RE[N_CLASSES] = {
    "A..[MC][SN].*|V.P..SM.?|PX.MS.*", "A..[FC][SN].*|V.P..SF.?|PX.FS.*",
    "A..[MC][PN].*|V.P..PM.?|PX.MP.*", "A..[FC][PN].*|V.P..PF.?|PX.FP.*"};
static const char *const BEFORE_ADJECTIVE_RE[N_CLASSES] = {
    "SPS00|D[^R].[MC][SN].*|V.[^NGP].*|PX.*", "SPS00|D[^R].[FC][SN].*|V.[^NGP].*|PX.*",
    "SPS00|D[^R].[MC][PN].*|V.[^NGP].*|PX.*", "SPS00|D[^R].[FC][PN].*|V.[^NGP].*|PX.*"};

enum {
    TAG_DETERMINER,
    TAG_INFINITIVE,
    TAG_CONJUGATED,
    TAG_PARTICIPLE_MS,
    TAG_VERB_3S,
    TAG_NOT_IN_PREV,
    TAG_NOUN_GROUP,
    TAG_PERSONAL_PRONOUN,
    N_TAGS
};
static const char *const TAG_RE[N_TAGS] = {
    "D[^R].*",      "V.N.*",
    "V.[^NGP].*|_GV_", "V.P.*SM.?",
    "V...3S..?",    "V..*|PP.*|P0.*|V.P.*",
    ".*_GN_.*|<?/?N[CP].*", "P0.{6}|PP3CN000|PP3NN000|PP3CP000|PP3CSD00"};

typedef struct {
    char *word, *tag;
} accent_word;

typedef struct {
    ll_regex_pool pool;
    ll_regex *determiner[N_CLASSES], *noun[N_CLASSES], *adjective[N_CLASSES];
    ll_regex *before_adjective[N_CLASSES], *tags[N_TAGS];
    ll_strmap nouns, adjectives; /* form without accent -> accent_word */
} accent_data;

static void accent_word_free(void *p) {
    accent_word *w = (accent_word *)p;
    if (!w) return;
    free(w->word);
    free(w->tag);
    free(w);
}

static void accent_data_free(void *p) {
    accent_data *d = (accent_data *)p;
    if (!d) return;
    ll_strmap_free(&d->nouns, accent_word_free);
    ll_strmap_free(&d->adjectives, accent_word_free);
    ll_regex_pool_free(&d->pool);
    free(d);
}

/* PortugueseAccentuationDataLoader: form;accented form;POS tag */
static int accent_load(ll_strmap *map, const char *dir, const char *name, char *err,
                       size_t errsz) {
    char path[4096];
    char *content = NULL;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) return -1;
    char *save = NULL;
    int rc = 0;
    for (char *line = strtok_r(content, "\n", &save); line && rc == 0;
         line = strtok_r(NULL, "\n", &save)) {
        line += strspn(line, " \t\r");
        size_t len = strlen(line);
        while (len > 0 && (unsigned char)line[len - 1] <= ' ') line[--len] = '\0';
        if (!len || line[0] == '#') continue;
        char *word = strchr(line, ';');
        char *tag = word ? strchr(word + 1, ';') : NULL;
        if (!tag || strchr(tag + 1, ';')) {
            ll_set_error(err, errsz, "%s: expected 3 fields: %s", name, line);
            rc = -1;
            break;
        }
        *word++ = '\0';
        *tag++ = '\0';
        accent_word *w = (accent_word *)calloc(1, sizeof(*w));
        if (w) {
            w->word = strdup(word);
            w->tag = strdup(tag);
        }
        if (!w || !w->word || !w->tag || ll_strmap_put(map, line, w, accent_word_free) != 0) {
            accent_word_free(w);
            rc = -1;
        }
    }
    free(content);
    return rc;
}

static int tag_matches(const ll_token *tok, const ll_regex *re) {
    for (size_t i = 0; i < tok->n_readings; i++)
        if (tok->readings[i].pos && ll_regex_match(re, tok->readings[i].pos)) return 1;
    return 0;
}

static int has_tag(const ll_token *tok, const char *tag) {
    for (size_t i = 0; i < tok->n_readings; i++)
        if (tok->readings[i].pos && strcmp(tok->readings[i].pos, tag) == 0) return 1;
    return 0;
}

static int is_article(const char *tok, int cls) {
    /* The plural articles are swapped in PortugueseAccentuationCheckRule. */
    static const char *const forms[N_CLASSES][2] = {
        {"o", "O"}, {"a", "A"}, {"as", "As"}, {"os", "Os"}};
    return strcmp(tok, forms[cls][0]) == 0 || strcmp(tok, forms[cls][1]) == 0;
}

/* "de|d[a|o]s?" */
static int is_preposition_de(const char *tok) {
    if (tok[0] != 'd') return 0;
    if (strcmp(tok, "de") == 0) return 1;
    return tok[1] && strchr("a|o", tok[1]) && (!tok[2] || strcmp(tok + 2, "s") == 0);
}

static int is_exception_after_de(const char *tok) {
    static const char *const words[] = {"forma", "manera", "por", "costat"};
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++)
        if (ll_utf8_equal_fold(tok, words[i])) return 1;
    return 0;
}

static const char *text_at(const ll_token *tokens, size_t n, size_t i) {
    return i < n && tokens[i].text ? tokens[i].text : "";
}

/* Verb without accent -> noun with accent. */
static int noun_needs_accent(const accent_data *d, const accent_word *w, const ll_token *tokens,
                             size_t n, size_t i) {
    const ll_token *tok = &tokens[i], *prev = &tokens[i - 1];
    const ll_token *prev2 = i > 2 ? &tokens[i - 2] : NULL;
    const char *prev_text = text_at(tokens, n, i - 1), *next = text_at(tokens, n, i + 1);
    if (has_tag(prev, "SPS00") && !has_tag(prev, "RG") &&
        !tag_matches(prev, d->tags[TAG_DETERMINER]) && !tag_matches(tok, d->tags[TAG_INFINITIVE]))
        return 1;
    int noun[N_CLASSES], prev_adj[N_CLASSES], article = 0, adj_noun = 0, before = 0;
    int next_adj = 0, det_adj_noun = 0;
    for (int c = 0; c < N_CLASSES; c++) {
        noun[c] = ll_regex_match(d->noun[c], w->tag);
        prev_adj[c] = noun[c] && tag_matches(prev, d->adjective[c]);
        if (!noun[c]) continue;
        if (tag_matches(prev, d->determiner[c])) return 1;
        article |= is_article(prev_text, c);
        next_adj |= i + 1 < n && tag_matches(&tokens[i + 1], d->adjective[c]);
        adj_noun |= prev_adj[c];
        if (!prev_adj[c]) continue;
        det_adj_noun |= prev2 && tag_matches(prev2, d->determiner[c]);
        if (c == MS)
            before |= !tag_matches(tok, d->tags[TAG_VERB_3S]) && !has_tag(tok, "_GV_");
        else if (c == FS)
            before |= !tag_matches(tok, d->tags[TAG_VERB_3S]);
        else
            before = 1;
    }
    if (article && prev2 && tag_matches(prev2, d->tags[TAG_CONJUGATED])) return 1;
    if (!tag_matches(tok, d->tags[TAG_PARTICIPLE_MS]) &&
        !tag_matches(prev, d->tags[TAG_NOT_IN_PREV]) && i + 2 < n &&
        !tag_matches(&tokens[i + 2], d->tags[TAG_INFINITIVE]) &&
        !is_exception_after_de(text_at(tokens, n, i + 2)) && !has_tag(prev, "RG"))
        return 1;
    if (article && is_preposition_de(next)) return 1;
    if (next_adj || before) return 1;
    if (strcmp(next, "que") == 0 && (det_adj_noun || article)) return 1;
    return prev2 && has_tag(prev2, "SPS00") && !has_tag(prev2, "RG") && adj_noun;
}

/* Verb without accent -> adjective with accent. */
static int adjective_needs_accent(const accent_data *d, const accent_word *w,
                                  const ll_token *tokens, size_t n, size_t i) {
    const ll_token *tok = &tokens[i], *prev = &tokens[i - 1];
    const ll_token *next = i + 1 < n ? &tokens[i + 1] : NULL;
    const char *prev_text = text_at(tokens, n, i - 1);
    const char *prev2_text = i > 2 ? text_at(tokens, n, i - 2) : "";
    int prev_ok = strcmp(prev_text, "que") != 0 && !tag_matches(prev, d->tags[TAG_NOT_IN_PREV]);
    for (int c = 0; c < N_CLASSES; c++) {
        if (!ll_regex_match(d->adjective[c], w->tag)) continue;
        if (c == MS) {
            if (tag_matches(prev, d->noun[c]) && !has_tag(prev, "_GN_FS") &&
                tag_matches(tok, d->tags[TAG_CONJUGATED]) &&
                !tag_matches(tok, d->tags[TAG_VERB_3S]))
                return 1;
        } else if (c == FS) {
            if (ll_utf8_equal_fold(prev2_text, "de") &&
                (strcmp(prev_text, "maneira") == 0 || strcmp(prev_text, "forma") == 0))
                return 1;
        } else if (tag_matches(prev, d->noun[c])) {
            return 1;
        }
        if (!next || !tag_matches(next, d->noun[c])) continue;
        if (prev_ok && tag_matches(prev, d->before_adjective[c])) return 1;
        if (is_article(prev_text, c)) return 1;
    }
    return 0;
}

static int accentuation_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n,
                              const char *text, ll_rule_match_vec *out) {
    (void)text;
    const accent_data *d = (const accent_data *)ll_native_rule_data(lang, rule);
    if (!d) return 0;
    for (size_t i = 1; i < n; i++) {
        const char *word = text_at(tokens, n, i);
        if (!*word) continue;
        char *lower = i == 1 ? ll_utf8_tolower(word) : NULL;
        if (lower) word = lower;
        const accent_word *noun = (const accent_word *)ll_strmap_get(&d->nouns, word);
        const accent_word *adj = (const accent_word *)ll_strmap_get(&d->adjectives, word);
        free(lower);
        if (!noun && !adj) continue;
        if (tag_matches(&tokens[i - 1], d->tags[TAG_PERSONAL_PRONOUN]) &&
            text_at(tokens, n, i - 1)[0] != '-')
            continue;
        if (tag_matches(&tokens[i], d->tags[TAG_NOUN_GROUP])) continue;
        const char *replacement = NULL;
        if (noun && noun_needs_accent(d, noun, tokens, n, i)) replacement = noun->word;
        if (adj && adjective_needs_accent(d, adj, tokens, n, i)) replacement = adj->word;
        if (!replacement) continue;
        if (ll_native_push_match(out, rule, tokens[i].start, tokens[i].end,
                                 "Se é um nome ou um adjectivo, tem acento.", "Falta um acento",
                                 &replacement, 1) != 0)
            return -1;
    }
    return 0;
}

static int compile_all(accent_data *d, const char *const *patterns, size_t n, ll_regex **out,
                       char *err, size_t errsz) {
    for (size_t i = 0; i < n; i++)
        if (ll_regex_compile(&d->pool, patterns[i], 0, 1, &out[i], err, errsz) != 0) return -1;
    return 0;
}

static accent_data *accent_data_new(const char *dir, char *err, size_t errsz) {
    accent_data *d = (accent_data *)calloc(1, sizeof(*d));
    if (!d) return NULL;
    ll_strmap_init(&d->nouns);
    ll_strmap_init(&d->adjectives);
    if (compile_all(d, DETERMINER_RE, N_CLASSES, d->determiner, err, errsz) != 0 ||
        compile_all(d, NOUN_RE, N_CLASSES, d->noun, err, errsz) != 0 ||
        compile_all(d, ADJECTIVE_RE, N_CLASSES, d->adjective, err, errsz) != 0 ||
        compile_all(d, BEFORE_ADJECTIVE_RE, N_CLASSES, d->before_adjective, err, errsz) != 0 ||
        compile_all(d, TAG_RE, N_TAGS, d->tags, err, errsz) != 0 ||
        accent_load(&d->nouns, dir, "verbos_sem_acento_nomes_com_acento.txt", err, errsz) != 0 ||
        accent_load(&d->adjectives, dir, "verbos_sem_acento_adj_com_acento.txt", err, errsz) != 0) {
        accent_data_free(d);
        return NULL;
    }
    return d;
}

int ll_portuguese_native_rules_init(ll_language *lang, const char *data_dir, char *err,
                                    size_t errsz) {
    const char *code = ll_language_variant(lang);
    if (ll_add_coherency_rule(lang, data_dir, "PT_WORD_COHERENCY",
                              "Consistência de palavras com grafias múltiplas", "STYLE",
                              ll_portuguese_category(code, "STYLE"), "inconsistency",
                              "Não deve utilizar formas distintas de palavras com dupla grafia no "
                              "mesmo texto. Escolha entre '%s' e '%s'.",
                              err, errsz) != 0)
        return -1;
    accent_data *d = accent_data_new(data_dir, err, errsz);
    if (!d) return -1;
    return ll_native_add_rule(lang, "ACCENTUATION_CHECK_PT", "Confusão com acentos gráficos",
                              "CONFUSED_WORDS", ll_portuguese_category(code, "CONFUSED_WORDS"),
                              "misspelling", NULL, 1, 0, accentuation_match, NULL, d,
                              accent_data_free, err, errsz);
}
