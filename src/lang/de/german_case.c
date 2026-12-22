#include "core/filter_util.h"
#include "core/utf8.h"
#include "lang/de/german_case_data.inc"
#include "lang/de/german_native.h"

#include <stdlib.h>
#include <string.h>

/* Port of CaseRule. */

typedef struct {
    char *text;   /* a single word */
    ll_regex *re; /* or NULL: text is literal */
} word_pattern;

typedef struct {
    word_pattern *words;
    size_t n;
} phrase_pattern;

typedef struct {
    ll_regex_pool pool;
    ll_regex *numeral, *two_uppercase;
    phrase_pattern *phrases;
    size_t n_phrases, cap_phrases;
} case_data;

static void case_data_free(void *data) {
    case_data *d = (case_data *)data;
    if (!d) return;
    for (size_t i = 0; i < d->n_phrases; i++) {
        for (size_t k = 0; k < d->phrases[i].n; k++) free(d->phrases[i].words[k].text);
        free(d->phrases[i].words);
    }
    free(d->phrases);
    ll_regex_pool_free(&d->pool);
    free(d);
}

static int add_phrase(case_data *d, char *line, char *err, size_t errsz) {
    if (d->n_phrases == d->cap_phrases) {
        size_t cap = d->cap_phrases ? d->cap_phrases * 2 : 1024;
        phrase_pattern *p = (phrase_pattern *)realloc(d->phrases, cap * sizeof(*p));
        if (!p) return -1;
        d->phrases = p;
        d->cap_phrases = cap;
    }
    size_t n = 1;
    for (const char *p = line; *p; p++) n += *p == ' ';
    phrase_pattern *phrase = &d->phrases[d->n_phrases];
    *phrase = (phrase_pattern){(word_pattern *)calloc(n, sizeof(word_pattern)), 0};
    if (!phrase->words) return -1;
    d->n_phrases++;
    char *save = NULL;
    for (char *w = strtok_r(line, " ", &save); w; w = strtok_r(NULL, " ", &save)) {
        word_pattern *word = &phrase->words[phrase->n];
        if (!(word->text = strdup(w))) return -1;
        phrase->n++;
        if (strpbrk(w, "[]().*+?|\\{}^$") && ll_regex_compile(&d->pool, w, 0, 1, &word->re, err, errsz) != 0) return -1;
    }
    return 0;
}

static int load_phrases(case_data *d, const char *data_dir, const char *name, char *err, size_t errsz) {
    char *path = ll_de_join(data_dir, name), *content = NULL, *save = NULL;
    int rc = path ? ll_read_file(path, &content, NULL, err, errsz) : -1;
    free(path);
    if (rc != 0) return -1;
    for (char *line = strtok_r(content, "\r\n", &save); line && rc == 0; line = strtok_r(NULL, "\r\n", &save))
        if (*line != '#') rc = add_phrase(d, line, err, errsz);
    free(content);
    return rc;
}

static int word_matches(const word_pattern *p, const char *word) {
    return p->re ? ll_regex_match(p->re, word) : strcmp(p->text, word) == 0;
}

/* ---- Tags ---- */

static int cmp_word(const void *key, const void *item) {
    return strcmp((const char *)key, *(const char *const *)item);
}

#define IN_TABLE(word, table) \
    (bsearch(word, table, sizeof(table) / sizeof(table[0]), sizeof(table[0]), cmp_word) != NULL)

static int is_person(char c) { return c >= '1' && c <= '3'; }

/* "VER:(MOD:|AUX:)?[1-3]:.*"; modal: the middle part is needed */
static int is_finite_verb(const ll_token *t, int modal) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *pos = t->readings[i].pos;
        if (!pos || !ll_de_starts(pos, "VER:")) continue;
        pos += 4;
        int has_middle = ll_de_starts(pos, "MOD:") || ll_de_starts(pos, "AUX:");
        if (has_middle) pos += 4;
        if ((has_middle || !modal) && is_person(pos[0]) && pos[1] == ':') return 1;
    }
    return 0;
}

/* "(VER:[123]:|PA2).+" */
static int is_verb_or_participle(const ll_token *t) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *pos = t->readings[i].pos;
        if (!pos) continue;
        if (ll_de_starts(pos, "PA2") && pos[3]) return 1;
        if (ll_de_starts(pos, "VER:") && is_person(pos[4]) && pos[5] == ':' && pos[6]) return 1;
    }
    return 0;
}

/* ".*(NEU|MAS|FEM)$" */
static int has_final_gender(const ll_token *t) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *pos = t->readings[i].pos;
        if (pos && (ll_de_ends(pos, "NEU") || ll_de_ends(pos, "MAS") || ll_de_ends(pos, "FEM"))) return 1;
    }
    return 0;
}

static int has_part_any(const ll_token *t, const char *const *parts) {
    for (; t && *parts; parts++)
        if (ll_de_tok_pos_part(t, *parts)) return 1;
    return 0;
}
#define HAS_PART(t, ...) has_part_any(t, (const char *const[]){__VA_ARGS__, NULL})
#define IS_ANY(word, ...) ll_de_equals_any(word, (const char *const[]){__VA_ARGS__, NULL})

/* ---- Rule ---- */

typedef struct {
    ll_language *lang;
    ll_rule *rule;
    const case_data *data;
    ll_de_view view;
    const ll_token *t;
    size_t n;
    signed char *noun; /* cache of has_noun_reading(): -1 = unknown */
    ll_rule_match_vec *out;
} ctx;

static const ll_token *at(const ctx *c, size_t i) { return i < c->n ? &c->t[i] : NULL; }

static int is_numeric(const char *s) { return *s && s[strspn(s, "0123456789")] == '\0'; }
static int is_numeral(const ctx *c, const char *s) { return ll_regex_match(c->data->numeral, s); }

/* The readings of the word on its own; free with ll_german_readings_free(). */
static int lookup(const ctx *c, const char *word, ll_de_readings *r, ll_token *t) {
    int known = ll_german_lookup(c->lang, word, r);
    *t = (ll_token){.text = (char *)word, .readings = r->items, .n_readings = r->n};
    return known;
}

static int find_noun_reading(const ctx *c, const ll_token *t) {
    if (ll_de_tok_pos(t, "ABK") && ll_de_tok_pos_part(t, "SUB")) return 1;
    /* The disambiguation removes readings, so look up the word again. */
    char *word = ll_str_replace_all(t->text, "\xC2\xAD", "");
    ll_de_readings r = {0};
    int noun = 0;
    if (word && ll_german_lookup(c->lang, word, &r))
        for (size_t i = 0; i < r.n && !noun; i++)
            noun = r.items[i].pos && strstr(r.items[i].pos, "SUB:") && !strstr(r.items[i].pos, ":ADJ");
    ll_german_readings_free(&r);
    free(word);
    return noun;
}

static int has_noun_reading(const ctx *c, size_t i) {
    if (i >= c->n) return 0;
    if (c->noun[i] < 0) c->noun[i] = (signed char)find_noun_reading(c, &c->t[i]);
    return c->noun[i];
}

static int is_sentence_mark(const char *s) {
    return IS_ANY(s, "(", "\"", "'", "‘", "„", "«", "»", "‚", ".", "!", "?");
}

static int is_interrogative(const char *s) {
    return IS_ANY(s, "was", "wodurch", "wofür", "womit", "woran", "worauf", "woraus", "wovon", "wie");
}

static size_t count_verbs(const ctx *c, size_t from, size_t to, const char *prefix) {
    size_t n = 0;
    for (size_t i = from; i < to; i++) n += (size_t)ll_de_tok_pos(&c->t[i], prefix);
    return n;
}

static int push(const ctx *c, const char *msg, const ll_token *t, char *sug) {
    const char *sugs[1] = {sug};
    int rc = sug ? ll_native_push_match(c->out, c->rule, t->start, t->end, msg, "", sugs, 1) : -1;
    free(sug);
    return rc;
}

/* "das laufen" */
static int check_lowercase(ctx *c, size_t i, int next_is_pronoun) {
    static const char *const exceptions[] = {
        "hinziehen", "helfen", "lassen", "passieren", "haben", "passiert", "beschränkt", "wiederholt", "scheinen",
        "klar", "heißen", "einen", "gehören", "bedeutet", "ermöglicht", "funktioniert", "sollen", "werden", "dürfen",
        "müssen", "so", "ist", "können", "mein", "sein", "muss", "muß", "wollen", "habe", "ein", "tun", "bestätigt",
        "bestätigte", "bestätigten", "bekommen", "sauer", "bedeuten", NULL};
    const ll_token *t = &c->t[i];
    uint32_t cp = 0;
    ll_utf8_decode(t->text, &cp);
    if (next_is_pronoun || !ll_utf8_is_lower(cp) || ll_de_equals_any(t->text, exceptions) ||
        !ll_de_tok_pos(t, "VER:INF") || t->ignore_spelling || ll_de_immune(&c->view, i))
        return 0;
    return push(c, "Falls es sich um ein substantiviertes Verb handelt, wird es großgeschrieben.", t,
                ll_utf8_upper_first(t->text));
}

static int is_subordinate_clause(const ctx *c, size_t i) {
    return i + 4 < c->n && strcmp(c->t[i + 1].text, ",") == 0 &&
           (is_interrogative(c->t[i + 2].text) || ll_de_tok_pos_is(&c->t[i + 2], "KON:UNT"));
}

/* "SUB:...:SIN:NEU" , das */
static int is_relative_pronoun(const ctx *c, size_t i) {
    if (i < 3 || strcmp(c->t[i - 1].text, "das") != 0 || strcmp(c->t[i - 2].text, ",") != 0) return 0;
    const ll_token *t = &c->t[i - 3];
    for (size_t k = 0; k < t->n_readings; k++) {
        const char *pos = t->readings[k].pos;
        if (pos && ll_de_starts(pos, "SUB:") && strlen(pos) == 15 && strcmp(pos + 7, ":SIN:NEU") == 0) return 1;
    }
    return 0;
}

/* Returns 1 if LanguageTool goes on with the next word, -1 on error. */
static int check_verb(ctx *c, size_t i, int prev_is_das) {
    const ll_token *t = &c->t[i], *next = at(c, i + 1);
    if (!ll_de_tok_lemma(t, t->text) || ((t->n_readings > 0 && t->readings[0].pos) && !ll_de_tok_type(t, LL_DE_VERB)))
        return 0;
    int next_is_pronoun = 0;
    if (next) {
        next_is_pronoun = ll_de_tok_pos_part(next, "PRO:PER") || IS_ANY(next->text, "sich", "Sie");
        if (ll_de_tok_pos_is(next, "PKT") ||
            (prev_is_das && (IS_ANY(next->text, "nur", "sogar", "auch", "die", "alle", "viele", "zu") ||
                             is_subordinate_clause(c, i))) ||
            HAS_PART(&c->t[i - 2], "VER:AUX", "VER:MOD"))
            return 1;
    }
    if (is_relative_pronoun(c, i)) return 1;
    if (!prev_is_das) return 0;
    if (count_verbs(c, 0, c->n, "VER") == 1) return 1;
    return check_lowercase(c, i, next_is_pronoun);
}

static int is_potential_error(const ctx *c, size_t i, const ll_token *lower, int after_modal) {
    const ll_token *t = &c->t[i], *prev = &c->t[i - 1], *next = at(c, i + 1);
    int zu = strcmp(prev->text, "zu") == 0;
    if (zu && !has_final_gender(t) && ll_de_tok_pos(lower, "VER:INF")) return 1;
    if (ll_de_ends(t->text, "verhalten") && strlen(t->text) > strlen("verhalten")) return 0;
    if (i + 3 < c->n && strcmp(next->text, ",") == 0 && is_interrogative(c->t[i + 2].text) &&
        ll_de_tok_pos(prev, "VER:MOD") && !ll_de_tok_lemma(prev, "mögen") && strcmp(c->t[i + 3].text, "zum") != 0)
        return 1;
    if (lower->n_readings == 0 || !HAS_PART(t, "SUB:NOM:SIN:NEU:INF", "SUB:DAT:PLU:") ||
        !(zu || HAS_PART(prev, "SUB", "EIG", "VER:AUX:3:", "ADV:TMP", "ABK")))
        return 0;
    if (ll_de_tok_pos_is(lower, "PA2:PRD:GRU:VER") && !ll_de_tok_pos(prev, "VER:AUX:3") &&
        !ll_de_tok_pos_is(lower, "VER:3:PLU:PRT:NON"))
        return 1;
    return (i + 2 >= c->n || strcmp(next->text, ",") == 0) && (zu || after_modal) && ll_de_starts(t->text, "Über") &&
           HAS_PART(lower, "VER:INF:", "PA2:PRD:GRU:VER");
}

static int is_language(const ctx *c, size_t i) {
    const char *word = c->t[i].text;
    size_t n = strlen(word);
    char *stem = strdup(word);
    if (stem && n > 0 && stem[n - 1] == 'n') stem[--n] = '\0';
    if (stem && n > 0 && stem[n - 1] == 'e') stem[--n] = '\0';
    int language = (ll_de_ends(word, "sch") && IN_TABLE(word, LANGUAGE_NAMES)) || (stem && IN_TABLE(stem, LANGUAGE_NAMES));
    free(stem);
    return language && (!has_noun_reading(c, i + 1) || strcmp(c->t[i - 1].text, "auf") == 0);
}

static int is_city(const ctx *c, size_t i) {
    const ll_token *next = at(c, i + 1);
    return next && IS_ANY(c->t[i].text, "Klein", "Groß", "Neu") &&
           (!ll_de_tok_tagged(next) || ll_de_tok_pos(next, "EIG"));
}

static int is_ellipsis(const ctx *c, size_t i) {
    return IS_ANY(c->t[i - 1].text, "]", ")") &&
           ((i == 4 && strcmp(c->t[i - 2].text, "…") == 0) || (i == 6 && strcmp(c->t[i - 2].text, ".") == 0));
}

static int is_numbering(const ctx *c, size_t i) {
    return IS_ANY(c->t[i - 1].text, ")", "]") && is_numeral(c, c->t[i - 2].text) &&
           !(i > 3 && strcmp(c->t[i - 3].text, "(") == 0 && ll_de_tok_pos(&c->t[i - 4], "SUB:"));
}

static int is_number(const ctx *c, const char *word) {
    if (is_numeric(word)) return 1;
    char *lower = ll_utf8_lower_first(word);
    ll_de_readings r = {0};
    ll_token t;
    int number = lower && lookup(c, lower, &r, &t) && ll_de_tok_pos_is(&t, "ZAL");
    ll_german_readings_free(&r);
    free(lower);
    return number;
}

static int is_nominalization(const ctx *c, size_t i, const ll_token *lower) {
    const ll_token *t = &c->t[i], *next = at(c, i + 1), *p1 = &c->t[i - 1], *p2 = &c->t[i - 2],
                   *p3 = i >= 3 ? &c->t[i - 3] : NULL;
    if (is_number(c, t->text) || has_noun_reading(c, i + 1) || (next && is_numeric(next->text)) ||
        IS_ANY(t->text, "Allen", "Allem") || ll_de_tok_pos_is(lower, "PRP:LOK+TMP+CAU:DAT+AKK"))
        return 0;
    /* "das dabei Erlernte und Erlebte ist ..." */
    if (IS_ANY(p1->text, "und", "oder", "beziehungsweise") && ll_de_tok_pos_part(t, "SUB") &&
        ll_de_tok_pos_part(t, ":ADJ"))
        return 1;
    /* "die Ausgaben für Umweltschutz und Soziales" */
    if (ll_de_tok_pos_part(p2, "SUB") && ll_de_tok_pos_part(lower, "ADJ") && strcmp(p1->text, ",") != 0) return 1;
    if (ll_de_tok_pos_is(lower, "PA1:PRD:GRU:VER")) return 0;
    if ((IS_ANY(p1->text, "irgendwelche", "irgendwas", "irgendein", "wenige", "weniger", "einige", "einiger", "mehr",
                "aufs") &&
         ll_de_tok_pos_part(t, "SUB")) ||
        is_number(c, p1->text))
        return 1;
    /* "die Verurteilten", "etwas Verrücktes", "ihr Bestes" */
    if (HAS_PART(p1, "ART", "PRO:") &&
        !(((i < 4 && c->n > 4) || p1->n_readings == 1 || ll_de_tok_lemma(p2, "sein")) &&
          ll_de_tok_pos(p1, "PRO:PER:NOM:")) &&
        !ll_de_tok_pos_part(p1, ":STD"))
        return 1;
    /* "die zum Tode Verurteilten" */
    if (HAS_PART(p3, "ART") && HAS_PART(p2, "PRP") && HAS_PART(p1, "SUB")) return 1;
    /* "etwas schön Verrücktes", "mit aufgewühltem Innerem" */
    if (HAS_PART(p2, "PRO:", "PRP") && HAS_PART(p1, "ADJ", "ADV", "PA2", "PA1")) return 1;
    /* "etwas ganz schön Verrücktes" */
    if (HAS_PART(p3, "PRO:", "PRP") && HAS_PART(p2, "ADJ", "ADV") && HAS_PART(p1, "ADJ", "ADV", "PA2")) return 1;
    /* "Parks Vertraute Choi Soon Sil ist zu drei Jahren Haft verurteilt worden." */
    return ll_de_tok_pos(t, "SUB:") && HAS_PART(p1, "GEN") && !HAS_PART(next, "PKT");
}

static int is_adverb_and_nominalization(const ctx *c, size_t i) {
    return ll_utf8_equal_fold(c->t[i - 2].text, "das") && HAS_PART(&c->t[i - 1], "ADV") && !has_noun_reading(c, i + 1);
}

static int is_im_allgemeinen(const ctx *c, size_t i) {
    return ll_utf8_equal_fold(c->t[i - 1].text, "im") && strcmp(c->t[i].text, "Allgemeinen") == 0 &&
           !has_noun_reading(c, i + 1);
}

static int is_prev_lowercase_determiner(const ctx *c, size_t i) {
    if (!is_sentence_mark(c->t[i - 2].text)) return 0;
    char *lower = ll_utf8_tolower(c->t[i - 1].text);
    ll_de_readings r = {0};
    ll_token t;
    int determiner = lower && lookup(c, lower, &r, &t) && HAS_PART(&t, "ART", "PRP", "ZAL");
    ll_german_readings_free(&r);
    free(lower);
    return determiner;
}

/* "(ADJ|PA2):GEN:PLU:MAS:GRU:SOL.*" */
static int is_genitive_plural(const ll_token *t) {
    return ll_de_tok_pos(t, "ADJ:GEN:PLU:MAS:GRU:SOL") || ll_de_tok_pos(t, "PA2:GEN:PLU:MAS:GRU:SOL");
}

static int is_adjective_as_noun(const ctx *c, size_t i, const ll_token *lower) {
    const ll_token *t = &c->t[i], *prev = &c->t[i - 1], *next = at(c, i + 1);
    int infinitive = next && (strcmp(next->text, "zu") == 0 || ll_de_tok_pos_part(next, "EIZ"));
    int possessive = next && IS_ANY(next->text, "einer", "eines", "der", "des", "dieser", "dieses");
    int quantifier = ll_de_fold_any(prev->text, (const char *const[]){"viel", "nichts", "nix", "wenig", "allerlei", NULL});
    int determiner = (HAS_PART(prev, "ART", "PRP", "ZAL") || is_prev_lowercase_determiner(c, i)) &&
                     !ll_de_tok_pos_part(prev, ":STD");
    int after_verb = is_finite_verb(prev, 0) && !ll_de_tok_lemma(prev, "sein");
    if (!determiner && !quantifier && !infinitive &&
        !(after_verb && HAS_PART(lower, "ADJ:", "PA") && next && !IS_ANY(next->text, "und", "oder", ",")) &&
        !(possessive && HAS_PART(lower, "ADJ", "VER")) && /* "Wacht auf, Verdammte dieser Welt!" */
        !(ll_de_tok_pos_is(prev, "KON:UNT") && !has_noun_reading(c, i + 1) && next &&
          !ll_de_tok_pos_is(next, "KON:NEB"))) {
        if (!after_verb && lower->n_readings > 0) {
            if (ll_de_tok_pos_part(prev, "SUB:") && is_genitive_plural(lower))
                return next && !ll_de_tok_pos_part(next, "SUB:");
            if (next && next->n_readings == 1 && ll_de_tok_pos(prev, "PRO:PER:NOM:") &&
                ll_de_tok_pos_is(next, "ADJ:PRD:GRU"))
                return 1;
        }
        if (!ll_de_tok_pos_part(prev, "ADJ") || !HAS_PART(&c->t[i - 2], "ART", "PRP", "ZAL")) return 0;
    }
    if (has_noun_reading(c, i + 1) || (next && is_numeric(next->text))) return 0;
    for (size_t k = 0; k < t->n_readings; k++) {
        const char *pos = t->readings[k].pos;
        if (pos ? strstr(pos, "ADJ") != NULL
                : !HAS_PART(lower, "PRP:LOK", "PA2:PRD:GRU:VER", "PA1:PRD:GRU:VER", "ADJ:PRD:KOM", "ADV:TMP"))
            return 1;
    }
    return 0;
}

static int is_exception_phrase(const ctx *c, size_t i) {
    for (size_t p = 0; p < c->data->n_phrases; p++) {
        const phrase_pattern *phrase = &c->data->phrases[p];
        for (size_t j = 0; j < phrase->n && j <= i; j++) {
            if (i - j + phrase->n > c->n || !word_matches(&phrase->words[j], c->t[i].text)) continue;
            size_t k = 0;
            while (k < phrase->n && word_matches(&phrase->words[k], c->t[i - j + k].text)) k++;
            if (k == phrase->n) return 1;
        }
    }
    return 0;
}

static int is_followed_by_gender_gap(const ctx *c, size_t i) {
    return i + 2 < c->n && strcmp(c->t[i + 1].text, ":") == 0 && IS_ANY(c->t[i + 2].text, "in", "innen");
}

static int is_question_word(const char *s) {
    return ll_de_fold_any(s, (const char *const[]){"warum", "wieso", "weshalb", "wer", "was", "wann", "wo", "wie", "wozu",
                                                   NULL});
}

static int is_question_after_colon(const ctx *c, size_t i) {
    if (i + 1 >= c->n) return 0;
    if (is_question_word(c->t[i].text) && strcmp(c->t[i + 1].text, "?") == 0) return 1;
    return ll_de_fold_any(c->t[i].text, (const char *const[]){"und", "oder", "aber", "denn", NULL}) && i + 2 < c->n &&
           is_question_word(c->t[i + 1].text) && strcmp(c->t[i + 2].text, "?") == 0;
}

/* Without a dictionary, only the words that the tagger knows are right. */
static int is_misspelled(const ctx *c, const char *word, const ll_token *lower) {
    return ll_german_has_speller(c->lang) ? ll_german_is_misspelled(c->lang, word) : lower->n_readings == 0;
}

static int check_uppercase(ctx *c, size_t i, const ll_token *lower) {
    const ll_token *t = &c->t[i], *prev = &c->t[i - 1];
    if (ll_utf8_len(t->text) <= 1 || t->ignore_spelling || is_sentence_mark(prev->text) ||
        IN_TABLE(t->text, CASE_EXCEPTIONS) || ll_is_all_uppercase(t->text) || t->sent_end ||
        ll_de_tok_pos_is(t, "SENT_END") || ll_de_tok_type(t, LL_DE_PROPER_NOUN) || is_ellipsis(c, i) ||
        is_numbering(c, i) || (ll_de_tok_pos(t, "SUB") && ll_de_tok_pos(t, "VER:INF")) ||
        ll_de_starts(prev->text, "\xE2\x81\xA3") || is_followed_by_gender_gap(c, i) || is_city(c, i) ||
        (i == 2 && strcmp(prev->text, "“") == 0) || is_im_allgemeinen(c, i) || is_language(c, i) ||
        (ll_de_tok_pos(lower, "VER:IMP:SIN") && !IS_ANY(t->text, "Ein", "Eine")) ||
        ll_regex_match(c->data->two_uppercase, t->text) || is_nominalization(c, i, lower) ||
        is_adverb_and_nominalization(c, i) || is_adjective_as_noun(c, i, lower) || is_exception_phrase(c, i))
        return 0;
    int colon = strcmp(prev->text, ":") == 0;
    if (colon && (is_question_after_colon(c, i) || count_verbs(c, 0, i, "VER") == 0 ||
                  count_verbs(c, i + 1, c->n, "VER:") > 0 ||
                  ll_de_tok_pos(lower->n_readings > 0 ? lower : t, "VER:")))
        return 0;
    if (ll_de_immune(&c->view, i)) return 0;
    char *word = ll_utf8_lower_first(t->text);
    if (!word || is_misspelled(c, word, lower)) {
        free(word);
        return 0;
    }
    return push(c, colon ? "Folgt dem Doppelpunkt weder ein Substantiv noch eine wörtliche Rede oder ein "
                           "vollständiger Hauptsatz, schreibt man klein weiter."
                         : "Außer am Satzanfang werden nur Nomen und Eigennamen großgeschrieben.",
                t, word);
}

static int check_capitalized(ctx *c, size_t i, int after_modal) {
    const ll_token *t = &c->t[i], *next = at(c, i + 1);
    char *lower_text = ll_utf8_tolower(t->text);
    ll_de_readings r = {0};
    ll_token lower;
    if (!lower_text) return -1;
    lookup(c, lower_text, &r, &lower);
    uint32_t cp = 0;
    int known = t->n_readings > 0 && t->readings[0].pos, skip;
    if (has_noun_reading(c, i))
        skip = !is_potential_error(c, i, &lower, after_modal);
    else
        skip = ll_de_tok_pos(t, "SUB:") && next && ll_utf8_decode(next->text, &cp) > 0 && ll_utf8_is_lower(cp) &&
               is_verb_or_participle(next);
    if (!known && (lower.n_readings == 0 || ll_de_ends(t->text, "innen"))) skip = 1; /* probably a name */
    int rc = skip ? 0 : check_uppercase(c, i, &lower);
    ll_german_readings_free(&r);
    free(lower_text);
    return rc;
}

static int is_noun_indicator(const char *s) {
    return ll_de_fold_any(s, (const char *const[]){"das", "sein", "mein", "dein", "euer", "unser", NULL});
}

static int check_token(ctx *c, size_t i, int *prev_is_das, int *after_modal) {
    const ll_token *t = &c->t[i];
    const char *prev = c->t[i - 1].text;
    if (IS_ANY(prev, "Herr", "Hr", "Herrn", "Frau", "Fr", "Fräulein", "Firma", "Familie", "Unternehmen", "Firmen",
               "Bäckerei", "Metzgerei", "Fa"))
        return 0;
    if (i > 2 && strcmp(c->t[i - 2].text, ".") == 0 && is_numeral(c, prev) && is_numeral(c, c->t[i - 3].text)) return 0;
    int rc = check_verb(c, i, *prev_is_das);
    if (rc != 0) return rc < 0 ? -1 : 0;
    *prev_is_das = is_noun_indicator(t->text);
    if (is_finite_verb(t, 1)) *after_modal = 1;
    return ll_starts_with_uppercase(t->text) ? check_capitalized(c, i, *after_modal) : 0;
}

static int case_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                      ll_rule_match_vec *out) {
    ctx c = {.lang = lang, .rule = rule, .out = out, .data = (const case_data *)ll_native_rule_data(lang, rule)};
    if (ll_de_view_init(&c.view, lang, LL_DE_AP_CASE, tokens, n_tokens, text) != 0) return -1;
    c.t = c.view.t;
    c.n = c.view.n;
    c.noun = (signed char *)malloc(c.n + 1);
    int rc = c.noun ? 0 : -1;
    if (rc == 0) memset(c.noun, -1, c.n + 1);
    int prev_is_das = c.n > 1 && is_noun_indicator(c.t[1].text), after_modal = 0;
    for (size_t i = 2; i < c.n && rc == 0; i++) rc = check_token(&c, i, &prev_is_das, &after_modal);
    free(c.noun);
    ll_de_view_free(&c.view);
    return rc;
}

int ll_german_case_rule_init(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    case_data *d = (case_data *)calloc(1, sizeof(*d));
    if (!d) return -1;
    if (ll_regex_compile(&d->pool, "[a-z]|[0-9]+|(m{0,4}(c[md]|d?c{0,3})(x[cl]|l?x{0,3})(i[xv]|v?i{0,3}))$", 0, 1,
                         &d->numeral, err, errsz) != 0 ||
        ll_regex_compile(&d->pool, "[A-ZÖÄÜ][A-ZÖÄÜ][a-zöäüß-]+", 0, 1, &d->two_uppercase, err, errsz) != 0 ||
        load_phrases(d, data_dir, "/eigennamen_gross.txt", err, errsz) != 0 ||
        load_phrases(d, data_dir, "/case_rule_exceptions.txt", err, errsz) != 0) {
        case_data_free(d);
        return -1;
    }
    return ll_native_add_rule(lang, "DE_CASE", "Großschreibung von Nomen und substantivierten Verben", "CASING",
                              "Groß-/Kleinschreibung", "uncategorized",
                              "https://dict.leo.org/grammatik/deutsch/Rechtschreibung/Regeln/Gross-klein/index.html", 0,
                              0, case_match, NULL, d, case_data_free, err, errsz);
}
