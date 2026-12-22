#include "core/utf8.h"
#include "lang/ca/catalan.h"

#include <stdlib.h>
#include <string.h>

/* Catalan Java rules without a generic counterpart. The others are registered by
 * src/core/native_*.c. CA_REMOTE_RULE and CA_SPLIT_LONG_SENTENCE are not here: they
 * only forward the text to a server. */

int ll_is_catalan_code(const char *code) {
    return code && strncmp(code, "ca", 2) == 0 && (code[2] == '\0' || code[2] == '-');
}

static void env_begin(ll_ca_env *e, ll_language *lang, const ll_token *tokens, size_t n) {
    e->lang = lang;
    e->tokens = tokens;
    e->n = (int)n;
    ll_arena_init(&e->arena);
}

/* Runs a rule filter with one argument on a match; 1 = keep it. */
static int run_filter(int (*filter)(ll_filter_ctx *), const char *key, const char *value, ll_language *lang,
                      ll_rule *rule, const ll_token *tokens, size_t n, const char *text, ll_rule_match *rm) {
    ll_filter_args args = {.keys = {(char *)key}, .vals = {value}, .n = 1};
    ll_filter_ctx c = {.tokens = tokens, .n_tokens = (int)n, .text = text, .rule = rule,
                       .rm = rm,         .lang = lang,       .args = &args};
    return filter(&c);
}

/* Adds a match with the id "RULE_word". suggestions may be empty. */
static int push(ll_language *lang, ll_rule *rule, ll_ca_env *e, size_t from, size_t to, const char *word,
                const char *message, const char *short_message, const ll_strvec *suggestions, ll_rule_match_vec *out) {
    if (ll_native_push_match(out, rule, from, to, message, short_message, (const char *const *)suggestions->items,
                             suggestions->n) != 0)
        return -1;
    if (word) out->items[out->n - 1].rule_id = ll_native_to_id(lang, CA_CAT(e, rule->id, "_", word));
    return 0;
}

/* ------------------------------------------------ CA_SIMPLE_REPLACE_SIMPLE */

/* Fits the determiners and adjectives around the word to the suggestions. */
int ll_catalan_fit_replacement(ll_language *lang, ll_rule *rule, const ll_token *tokens, size_t n, const char *text,
                               ll_rule_match *rm) {
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        char *s = ll_utf8_tolower(rm->suggestions[i]);
        int keep = s && (strcmp(s, "perquè") == 0 || strcmp(s, "què") == 0 || strcmp(s, "per què") == 0);
        free(s);
        if (keep) return 1;
    }
    return run_filter(ll_ca_gender_and_number, "lemmaSelect", "[NA].*", lang, rule, tokens, n, text, rm);
}

/* ------------------------------------------------- CA_SIMPLE_REPLACE_VERBS */

static int verbs_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n, const char *text,
                       ll_rule_match_vec *out) {
    int rc = 0;
    for (size_t i = 1; i < n && rc == 0; i++) {
        const ll_token *t = &tokens[i];
        if (!ll_ca_has_chunk(t, "_incorrect_verb_") || ll_ca_has_tag(t, "N") || ll_ca_has_tag(t, "A")) continue;
        const ll_reading *r = ll_ca_reading(t, "V.*");
        const ll_strvec *infinitives =
            r && r->lemma ? (const ll_strvec *)ll_strmap_get(&ll_ca_state_of(lang)->wrong_verbs, r->lemma) : NULL;
        if (!infinitives) continue;
        ll_ca_env e;
        env_begin(&e, lang, tokens, n);
        size_t before = out->n;
        rc = push(lang, rule, &e, t->start, t->end, r->lemma, "Verb incorrecte.", "Verb incorrecte", infinitives, out);
        if (rc == 0 &&
            !run_filter(ll_ca_adjust_verb, "actions", "None", lang, rule, tokens, n, text, &out->items[before]))
            ll_native_truncate(out, before);
        ll_arena_free(&e.arena);
    }
    return rc;
}

/* ---------------------------- CA_SIMPLE_REPLACE_DNV, _COLLOQUIAL, _SECONDARY */

typedef struct {
    const char *message, *short_message;
    ll_strmap words; /* lemma -> ll_strvec* of lemmas */
} lemma_rule;

static void free_lemma_rule(void *p) {
    lemma_rule *d = (lemma_rule *)p;
    if (!d) return;
    ll_catalan_free_replacements(&d->words);
    free(d);
}

/* "NCMS000" -> "NC.S000": the same number with any gender */
static const char *any_gender(ll_ca_env *e, const char *tag) {
    char *s = ll_arena_strdup(&e->arena, tag);
    for (size_t i = 0; s && s[i] && s[i + 1]; i++)
        if (strchr("MFC", s[i]) && (s[i + 1] == 'S' || s[i + 1] == 'P')) s[i++] = '.';
    return s ? s : "";
}

static int lemma_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n, const char *text,
                       ll_rule_match_vec *out) {
    (void)text;
    const lemma_rule *d = (const lemma_rule *)ll_native_rule_data(lang, rule);
    int rc = 0;
    for (size_t i = 1; d && i < n && rc == 0; i++) {
        const ll_strvec *lemmas = NULL;
        const ll_reading *r = NULL;
        for (size_t k = 0; k < tokens[i].n_readings && !lemmas; k++) {
            r = &tokens[i].readings[k];
            lemmas = r->lemma ? (const ll_strvec *)ll_strmap_get(&d->words, r->lemma) : NULL;
        }
        if (!lemmas) continue;
        ll_ca_env e;
        ll_strvec forms = {0};
        env_begin(&e, lang, tokens, n);
        for (size_t k = 0; r->pos && k < lemmas->n; k++) {
            const char *lemma = lemmas->items[k];
            size_t before = forms.n;
            ll_synth_forms(&lang->synth, lemma, r->pos, 0, &forms);
            if (forms.n == before) ll_synth_forms(&lang->synth, lemma, any_gender(&e, r->pos), 0, &forms);
            if (forms.n == before && ll_utf8_len(lemma) > 1) ll_strvec_push(&forms, lemma);
        }
        for (size_t k = 0; ll_starts_with_uppercase(tokens[i].text) && k < forms.n; k++) {
            char *upper = ll_utf8_upper_first(forms.items[k]);
            if (!upper) continue;
            free(forms.items[k]);
            forms.items[k] = upper;
        }
        rc = push(lang, rule, &e, tokens[i].start, tokens[i].end, r->lemma, d->message, d->short_message, &forms, out);
        ll_strvec_free(&forms);
        ll_arena_free(&e.arena);
    }
    return rc;
}

/* ---------------------------------------------------------- NOMS_OPERACIONS */

/* A token without tags counts as "UNKNOWN", which none of the patterns accepts. */
static int is_operation_name(ll_ca_env *e, int i, const char *singular) {
    const ll_token *t = e->tokens, *prev = &t[i - 1], *next = i + 1 < e->n ? &t[i + 1] : NULL;
    if (strcmp(singular, "duplicat") == 0 && ll_utf8_equal_fold(prev->text, "per")) return 0;
    if (next && strcmp(singular, "polit") == 0 && ll_is_capitalized_word(next->text)) return 0;
    /* Assecat el braç del riu */
    if (next && ll_ca_reading(prev, "PUNCT.*|SENT_START") && ll_ca_reading(next, "D[^R].M.*")) return 0;
    if (ll_ca_reading(&t[i], "_GV_")) return 0;
    if (next && (ll_ca_has_lemma(next, "per") || ll_ca_has_lemma(next, "com") || ll_ca_has_lemma(next, "des") ||
                 ll_ca_has_lemma(next, "amb") || ll_ca_has_tag(next, "N")))
        return 0;
    return ll_ca_reading(prev, "D[^R].*|PX.*|SPS00|SENT_START") &&
           !ll_ca_reading(prev, "RG_anteposat|N.*|CC|_PUNCT.*|_loc_unavegada|RN");
}

static int operations_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n, const char *text,
                            ll_rule_match_vec *out) {
    (void)text;
    const lemma_rule *d = (const lemma_rule *)ll_native_rule_data(lang, rule);
    ll_ca_env e;
    int rc = 0;
    env_begin(&e, lang, tokens, n);
    for (int i = 1; d && i < e.n && rc == 0; i++) {
        char *word = ll_arena_strdup(&e.arena, ll_ca_lower(&e, tokens[i].text));
        size_t len = word ? strlen(word) : 0;
        int plural = len > 0 && word[len - 1] == 's';
        if (plural && ll_utf8_len(word) > 3) word[len - 1] = '\0';
        const ll_strvec *names = word ? (const ll_strvec *)ll_strmap_get(&d->words, word) : NULL;
        if (!names || !is_operation_name(&e, i, word)) continue;
        ll_strvec forms = {0};
        for (size_t k = 0; k < names->n; k++) {
            if (plural) ll_synth_forms(&lang->synth, names->items[k], "NC.P.*", 0, &forms);
            else ll_strvec_push(&forms, names->items[k]);
        }
        for (size_t k = 0; ll_starts_with_uppercase(tokens[i].text) && k < forms.n; k++) {
            char *upper = ll_utf8_upper_first(forms.items[k]);
            if (!upper) continue;
            free(forms.items[k]);
            forms.items[k] = upper;
        }
        if (forms.n)
            rc = push(lang, rule, &e, tokens[i].start, tokens[i].end, word, d->message, d->short_message, &forms, out);
        ll_strvec_free(&forms);
    }
    ll_arena_free(&e.arena);
    return rc;
}

/* ------------------------------------------------- PRONOMS_FEBLES_DUPLICATS */

#define MAX_PRONOUNS 16

typedef struct {
    const char *items[MAX_PRONOUNS];
    int n;
} lemma_list;

static void add_lemma(lemma_list *l, const char *lemma) {
    if (l->n < MAX_PRONOUNS) l->items[l->n++] = lemma ? lemma : "";
}

static int contains(const lemma_list *l, const char *lemma) {
    for (int i = 0; i < l->n; i++)
        if (strcmp(l->items[i], lemma) == 0) return 1;
    return 0;
}

static int text_is(const ll_token *t, const char *s) { return strcmp(t->text ? t->text : "", s) == 0; }

/* Weak pronouns before and after a verb group. */
typedef struct {
    lemma_list before, after;
    int first, verbs, last_verb; /* first pronoun; number of verbs */
    int with_a;                  /* a verb is also the preposition "a" */
} verb_group;

static void reset(verb_group *g) {
    g->before.n = g->after.n = 0;
    g->verbs = g->with_a = 0;
}

static int is_verb_exception(const ll_token *t, int n, int i) {
    /* et fan adonar-te: rule EL_FAN_AGENOLLAR */
    if (ll_ca_reading(&t[i], ".*VMN0000.*|.*VSN0000.*|.*VAN0000.*") && ll_ca_has_lemma(&t[i - 1], "fer")) return 1;
    if (text_is(&t[i], "poder") && ll_ca_has_tag(&t[i - 1], "V")) return 1;
    /* l'oportunitat que hi ha de donar-los */
    return i > 3 && i + 3 < n && (text_is(&t[i], "ha") || text_is(&t[i], "havia")) && text_is(&t[i - 2], "que") &&
           text_is(&t[i - 1], "hi") && ll_ca_has_lemma(&t[i + 1], "de") &&
           !(ll_ca_has_lemma(&t[i + 2], "haver") && ll_ca_has_lemma(&t[i + 3], "hi"));
}

/* 0 = right; 2 = both pronouns can be joined in "n'hi" */
static int wrong_pronouns(const verb_group *g, const ll_token *t) {
    const lemma_list *b = &g->before, *a = &g->after;
    if (b->n == 0 || a->n == 0) return 0;
    if (b->n == 1 && a->n == 1 && strcmp(b->items[0], a->items[0]) == 0) return 1;
    if (b->n > 1 && a->n > 1) return 1;
    if ((text_is(&t[g->last_verb], "haver") || text_is(&t[g->last_verb], "havent")) &&
        (strcmp(a->items[0], "en") == 0 || strcmp(a->items[0], "hi") == 0) &&
        (strcmp(b->items[0], "en") == 0 || strcmp(b->items[0], "hi") == 0))
        return 2;
    if ((contains(b, "en") && contains(a, "en")) || (contains(b, "ell") && contains(a, "ell"))) return 1;
    if (contains(b, "ho") && (contains(a, "hi") || contains(a, "ell") || contains(a, "en"))) return 1;
    return contains(b, "hi") && !g->with_a && (contains(a, "ho") || contains(a, "ell") || contains(a, "en"));
}

/* Tokens from..to-1, with the spaces between them. */
static const char *phrase(ll_ca_env *e, int from, int to) {
    const char *s = "";
    for (int i = from; i < to && i < e->n; i++)
        s = CA_CAT(e, s, e->tokens[i].whitespace_before && *s ? " " : "", e->tokens[i].text);
    return s;
}

static int push_pronouns(ll_language *lang, ll_rule *rule, ll_ca_env *e, const verb_group *g, int end, int joined,
                         ll_rule_match_vec *out) {
    int verb = g->first + g->before.n, verb_end = verb + g->verbs;
    const char *model = e->tokens[g->first].text, *one, *two;
    if (joined) {
        const char *verbs = phrase(e, verb, verb_end);
        one = CA_CAT(e, "n'hi ", verbs);
        two = CA_CAT(e, verbs, ll_ca_pronoun_after(e, "n'hi", verbs));
    } else {
        one = phrase(e, verb, verb_end + g->after.n);
        two = phrase(e, g->first, verb_end);
    }
    ll_strvec s = {0};
    ll_strvec_push(&s, ll_ca_preserve_case(e, one, model));
    ll_strvec_push(&s, ll_ca_preserve_case(e, two, model));
    int rc = push(lang, rule, e, e->tokens[g->first].start, e->tokens[end - 1].end, NULL,
                  "Combinació incorrecta de pronoms febles. Deixeu els de davant o els de darrere del verb.",
                  "Combinació incorrecta de pronoms febles.", &s, out);
    ll_strvec_free(&s);
    return rc;
}

static int pronouns_match(ll_language *lang, ll_rule *rule, ll_token *t, size_t n_tokens, const char *text,
                          ll_rule_match_vec *out) {
    (void)text;
    ll_ca_env e;
    verb_group g = {.last_verb = 0};
    int rc = 0, in_group = 0, n = (int)n_tokens;
    env_begin(&e, lang, t, n_tokens);
    for (int i = 1; i < n && rc == 0; i++) {
        const ll_reading *r = ll_ca_reading(&t[i], CA_WEAK_PRONOUN);
        int space = t[i].whitespace_before;
        if (r && r->lemma && *r->lemma) {
            if (g.verbs != 0 || !(g.before.n > 0 || space || ll_ca_reading(&t[i - 1], "SENT_START"))) {
                if (!space) {
                    add_lemma(&g.after, r->lemma);
                    goto check;
                }
                g.verbs = 0;
                g.before.n = g.after.n = 0;
            }
            if (g.before.n == 0) g.first = i;
            add_lemma(&g.before, r->lemma);
            in_group = 1;
        } else if (ll_ca_has_chunk(&t[i], "GV") && g.before.n && !g.after.n && !is_verb_exception(t, n, i)) {
            in_group = !(g.verbs > 0 && ll_ca_reading(&t[i], "V.[SI].*"));
            if (in_group) {
                const ll_reading *preposition = ll_ca_reading(&t[i], "SPS00");
                g.verbs++;
                g.last_verb = i;
                if (preposition && preposition->lemma && strcmp(preposition->lemma, "a") == 0) g.with_a = 1;
            }
        } else {
            in_group = 0;
        }
    check:
        if (in_group && i < n - 1) continue;
        int wrong = wrong_pronouns(&g, t);
        if (wrong) rc = push_pronouns(lang, rule, &e, &g, in_group ? n : i, wrong == 2, out);
        reset(&g);
    }
    ll_arena_free(&e.arena);
    return rc;
}

/* ------------------------------ CA_UNPAIRED_QUESTION, CA_UNPAIRED_EXCLAMATION */

/* The last mark that is not joined to a word, as in an URL; -1 if none. */
static int last_mark(const ll_token *t, int n, const char *mark) {
    for (int i = n - 1; i > 0; i--)
        if (text_is(&t[i], mark) &&
            (i + 1 >= n || t[i + 1].whitespace_before || ll_native_is_punctuation_mark(t[i + 1].text)))
            return i;
    return -1;
}

static int is_interrogative(const ll_token *t) { return ll_ca_has_tag(t, "PT") || ll_ca_has_tag(t, "DT"); }
static int is_yes_no(const ll_token *t) { return text_is(t, "no") || text_is(t, "sí"); }

/* The question starts here, after a comma: "..., i de què", "..., per quina", "..., oi" */
static int starts_question(const ll_token *t, int n, int i) {
    if (i <= 2 || !text_is(&t[i - 1], ",")) return 0;
    if (is_yes_no(&t[i]) || text_is(&t[i], "oi") || text_is(&t[i], "eh")) return 1;
    if (i + 2 >= n) return 0;
    if (is_interrogative(&t[i])) return 1;
    if (is_interrogative(&t[i + 1]) && ll_ca_reading(&t[i], "SPS00|CC")) return 1;
    return ll_ca_reading(&t[i], "CC") &&
           (is_yes_no(&t[i + 1]) || (ll_ca_reading(&t[i + 1], "SPS00") && is_interrogative(&t[i + 2])));
}

static int marks_match(ll_language *lang, ll_rule *rule, ll_token *t, size_t n_tokens, const char *text,
                       ll_rule_match_vec *out) {
    (void)text;
    const char *open = (const char *)ll_native_rule_data(lang, rule), *close = strcmp(open, "¿") == 0 ? "?" : "!";
    int n = (int)n_tokens, end = last_mark(t, n, close), first = -1;
    if (end <= 1) return 0;
    for (int i = 0; i < n; i++) {
        if (first < 0 && !t[i].sent_start && !ll_native_is_punctuation_mark(t[i].text)) first = i;
        if (i < end && text_is(&t[i], open)) return 0;
        if (i < end && text_is(&t[i], close)) first = -1; /* possibly the end of a sentence */
        if (starts_question(t, n, i)) first = i;
    }
    if (first < 0) return 0;
    ll_ca_env e;
    ll_strvec s = {0};
    env_begin(&e, lang, t, n_tokens);
    ll_strvec_push(&s, CA_CAT(&e, open, t[first].text));
    int rc = push(lang, rule, &e, t[first].start, t[first].end, NULL,
                  CA_CAT(&e, "Símbol sense parella: Sembla que falta un '", open, "'"), "", &s, out);
    ll_strvec_free(&s);
    ll_arena_free(&e.arena);
    return rc;
}

/* ------------------------------------------------------ IGNORE_PROPER_NOUNS */

/* Words without tags that were a proper noun before: ll_catalan_filter_matches()
 * cancels the spelling errors on them. */
static int proper_nouns_match(ll_language *lang, ll_rule *rule, const char *text, ll_sentence *sentences,
                              size_t n_sentences, ll_rule_match_vec *out) {
    static char yes;
    ll_strmap seen;
    int rc = 0;
    (void)lang;
    (void)text;
    ll_strmap_init(&seen);
    for (size_t s = 0; s < n_sentences && rc == 0; s++)
        for (size_t i = 1; i < sentences[s].n_tokens && rc == 0; i++) {
            const ll_token *t = &sentences[s].tokens[i];
            if (!t->text) continue;
            if (ll_ca_has_tag(t, "NP")) rc = ll_strmap_put(&seen, t->text, &yes, NULL);
            else if (ll_strmap_get(&seen, t->text) && !ll_native_is_tagged(t))
                rc = ll_native_push_match(out, rule, t->start, t->end,
                                          "Aquesta paraula ja aparegut abans i es pot donar per correcta.", "", NULL, 0);
        }
    ll_strmap_free(&seen, NULL);
    return rc;
}

/* -------------------------------------------------------------- registration */

/* Catalan.getRelevantRules(): on a tie the later rule wins. */
static int rule_rank(const char *id) {
    static const char *const order[] = {
        "COMMA_PARENTHESIS_WHITESPACE", "DOUBLE_PUNCTUATION", "UNPAIRED_BRACKETS", "UPPERCASE_SENTENCE_START",
        "WHITESPACE_RULE", "TOO_LONG_SENTENCE", "CATALAN_WORD_REPEAT_RULE", "CA_UNPAIRED_QUESTION",
        "CA_UNPAIRED_EXCLAMATION", "CATALAN_WRONG_WORD_IN_CONTEXT", "CA_SIMPLE_REPLACE_VERBS",
        "CA_SIMPLE_REPLACE_BALEARIC", "CA_SIMPLE_REPLACE_SIMPLE", "CA_SIMPLE_REPLACE_MULTIWORDS", "NOMS_OPERACIONS",
        "CA_SIMPLE_REPLACE_DIACRITICS_IEC", "CA_SIMPLE_REPLACE_ANGLICISM", "PRONOMS_FEBLES_DUPLICATS", "CA_CHECKCASE",
        "ADVERBIS_MENT", "CATALAN_WORD_REPEAT_BEGINNING_RULE", "CA_COMPOUNDS", "CA_SIMPLE_REPLACE_DNV",
        "CA_SIMPLE_REPLACE_DNV_COLLOQUIAL", "CA_SIMPLE_REPLACE_DNV_SECONDARY", "CA_WORD_COHERENCY",
        "PUNCTUATION_PARAGRAPH_END", "IGNORE_PROPER_NOUNS", "CA_WORD_COHERENCY_VALENCIA"};
    int n = (int)(sizeof(order) / sizeof(order[0]));
    for (int i = 0; i < n; i++)
        if (strcmp(order[i], id) == 0) return i;
    return n;
}

static int cmp_rules(const void *a, const void *b) {
    return rule_rank(((const ll_native_rule *)a)->rule.id) - rule_rank(((const ll_native_rule *)b)->rule.id);
}

static int add_lemma_rules(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    static const struct {
        const char *id, *file, *name, *category, *category_name, *message, *short_message;
        int (*match)(ll_language *, ll_rule *, ll_token *, size_t, const char *, ll_rule_match_vec *);
    } rules[] = {
        {"NOMS_OPERACIONS", "replace_operationnames.txt", "S'ha d'evitar com a nom d'operació tècnica: $match",
         "FORMES_SECUNDARIES", "C8) Formes secundàries",
         "Si és el nom d'una operació tècnica, val més usar una altra forma.", "Forma preferible", operations_match},
        {"CA_SIMPLE_REPLACE_DNV", "replace_dnv.txt",
         "Detecta paraules admeses només per l'AVL i proposa suggeriments de canvi", "REGIONALISMS",
         "Variants regionals", "Paraula admesa pel DNV (AVL), però no per altres diccionaris.",
         "Paraula admesa només pel DNV (AVL).", lemma_match},
        {"CA_SIMPLE_REPLACE_DNV_COLLOQUIAL", "replace_dnv_colloquial.txt",
         "Detecta paraules marcades com a col·loquials en el DNV.", "COLLOQUIALISMS", "Estil col·loquial",
         "Paraula o expressió col·loquial.", "Paraula o expressió col·loquial.", lemma_match},
        {"CA_SIMPLE_REPLACE_DNV_SECONDARY", "replace_dnv_secondary.txt", "Recomana paraules o formes preferents.",
         "REGIONALISMS", "Variants regionals", "Paraula o forma secundària.", "Forma secundària", lemma_match},
    };
    for (size_t i = 0; i < sizeof(rules) / sizeof(rules[0]); i++) {
        lemma_rule *d = (lemma_rule *)calloc(1, sizeof(*d));
        if (!d) return -1;
        d->message = rules[i].message;
        d->short_message = rules[i].short_message;
        ll_strmap_init(&d->words);
        if (ll_catalan_load_replacements(&d->words, data_dir, rules[i].file, err, errsz) != 0) {
            free_lemma_rule(d);
            return -1;
        }
        if (ll_native_add_rule(lang, rules[i].id, rules[i].name, rules[i].category, rules[i].category_name, "style",
                               NULL, 0, 0, rules[i].match, NULL, d, free_lemma_rule, err, errsz) != 0)
            return -1;
    }
    return 0;
}

static int add_coherency_rules(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    static const struct {
        const char *id, *file;
    } rules[] = {{"CA_WORD_COHERENCY", "coherency.txt"}, {"CA_WORD_COHERENCY_VALENCIA", "coherency-valencia.txt"}};
    for (int i = 0; i < 1 + ll_catalan_variant(lang)->is_valencian; i++)
        if (ll_add_inflected_coherency_rule(lang, data_dir, rules[i].file, rules[i].id,
                                            "Detecta l'ús incoherent de diferents formes dins d'un text.", "STYLE",
                                            "Estil", "uncategorized",
                                            "No és coherent usar '%s' i '%s' dins d'un mateix text.", "Coherència",
                                            "VAND", err, errsz) != 0)
            return -1;
    return 0;
}

int ll_catalan_native_rules_init(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    if (!ll_is_catalan_code(lang->code)) return 0;
    if (ll_native_add_rule(lang, "CA_SIMPLE_REPLACE_VERBS", "Verb incorrecte: $match", "TYPOS", "Errors ortogràfics",
                           "grammar", NULL, 0, 0, verbs_match, NULL, NULL, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "PRONOMS_FEBLES_DUPLICATS", "Pronoms febles duplicats", "PRONOMS_FEBLES",
                           "Pronoms febles", "grammar", NULL, 0, 0, pronouns_match, NULL, NULL, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "CA_UNPAIRED_QUESTION", "Exigeix signe d'interrogació inicial", "MISC",
                           "Miscellaneous", "style", NULL, 1, 0, marks_match, NULL, (void *)"¿", NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "CA_UNPAIRED_EXCLAMATION", "Exigeix signe d'exclamació inicial", "MISC",
                           "Miscellaneous", "style", NULL, 1, 0, marks_match, NULL, (void *)"¡", NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "IGNORE_PROPER_NOUNS",
                           "Ignora noms propis que hagin aparegut en altres parts del text.", "MISC", "Miscel·lània",
                           "uncategorized", NULL, 0, 0, NULL, proper_nouns_match, NULL, NULL, err, errsz) != 0 ||
        add_lemma_rules(lang, data_dir, err, errsz) != 0 || add_coherency_rules(lang, data_dir, err, errsz) != 0)
        return -1;
    qsort(lang->native_rules, lang->n_native_rules, sizeof(*lang->native_rules), cmp_rules);
    const char *const *off = ll_catalan_variant(lang)->disabled;
    for (size_t i = 0; i < lang->n_native_rules; i++)
        for (size_t k = 0; off[k]; k++)
            if (strcmp(lang->native_rules[i].rule.id, off[k]) == 0) lang->native_rules[i].rule.default_off = 1;
    return 0;
}
