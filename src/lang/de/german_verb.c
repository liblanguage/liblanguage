#include "core/utf8.h"
#include "lang/de/german_native.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IS_ANY(word, ...) ll_de_equals_any(word, (const char *const[]){__VA_ARGS__, NULL})

static int is(const ll_token *t, const char *word) { return strcmp(t->text, word) == 0; }

static int starts_lowercase(const char *s) {
    uint32_t cp = 0;
    return *s && ll_utf8_decode(s, &cp) > 0 && ll_utf8_is_lower(cp);
}

static int is_person(char c) { return c >= '1' && c <= '3'; }

/* ---- SubjectVerbAgreementRule ---- */

static int has_chunk(const ll_token *t, const char *tag) {
    for (size_t i = 0; i < t->n_chunk_tags; i++)
        if (strcmp(t->chunk_tags[i], tag) == 0) return 1;
    return 0;
}

static int is_nominative_chunk(const ll_token *t, size_t i) {
    for (; i > 0 && (has_chunk(&t[i], "NPS") || has_chunk(&t[i], "NPP")); i--)
        if (ll_de_tok_pos_part(&t[i], "NOM")) return 1;
    return 0;
}

static int has_unknown_token(const ll_token *t, size_t from, size_t to) {
    for (size_t i = from; i < to; i++)
        for (size_t k = 0; k < t[i].n_readings; k++) {
            const char *pos = t[i].readings[k].pos;
            if (!pos || strcmp(pos, "SENT_END") == 0 || strcmp(pos, "PARA_END") == 0) return 1;
        }
    return 0;
}

/* "VER:[1-3]:.+" */
static int is_finite(const ll_token *t) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *pos = t->readings[i].pos;
        if (pos && ll_de_starts(pos, "VER:") && is_person(pos[4]) && pos[5] == ':' && pos[6]) return 1;
    }
    return 0;
}

static int has_verb_or_pronoun_before(const ll_token *t, size_t i) {
    static const char *const pronouns[] = {"alle",  "allen",   "aller",   "jede",    "jeder",
                                           "jedes", "manche", "manchen", "mancher", "manches", NULL};
    for (; i > 0; i--)
        if (is_finite(&t[i]) || is(&t[i], "wer") || ll_utf8_equal_fold(t[i].text, "wie") ||
            ll_de_fold_any(t[i].text, pronouns))
            return 1;
    return 0;
}

static int has_only_infinitives_before(ll_language *lang, const ll_token *t, size_t i) {
    int infinitives = 0;
    for (; i > 0; i--) {
        if (!ll_de_tok_pos_part(&t[i], "SUB:")) continue;
        char *lower = ll_utf8_tolower(t[i].text);
        ll_de_readings r = {0};
        int infinitive = 0;
        if (lower && ll_german_lookup(lang, lower, &r))
            for (size_t k = 0; k < r.n && !infinitive; k++)
                infinitive = r.items[k].pos && ll_de_starts(r.items[k].pos, "VER:INF");
        ll_german_readings_free(&r);
        free(lower);
        if (!infinitive) return 0;
        infinitives++;
    }
    return infinitives >= 2;
}

static int has_nominative_plural(const ll_token *t, size_t n, size_t from) {
    for (size_t i = from; i < n; i++)
        if ((ll_de_tok_pos_part(&t[i], "SUB") || ll_de_tok_pos_part(&t[i], "PRO")) &&
            (ll_de_tok_pos_part(&t[i], "NOM:PLU") || has_chunk(&t[i], "NPP")))
            return 1;
    return 0;
}

static int subject_verb_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                              ll_rule_match_vec *out) {
    static const char *const pairs[][2] = {{"ist", "sind"}, {"war", "waren"}};
    ll_de_view view;
    if (ll_de_view_init(&view, lang, LL_DE_AP_SUBJECT_VERB, tokens, n_tokens, text) != 0) return -1;
    const ll_token *t = view.t;
    int rc = 0;
    for (size_t i = 1; i < view.n && rc == 0; i++) {
        const char *sug = NULL;
        const ll_token *prev = &t[i - 1], *next = i + 1 < view.n ? &t[i + 1] : NULL;
        for (int p = 0; p < 2 && !sug; p++) {
            int singular = is(&t[i], pairs[p][0]);
            if (!singular && !is(&t[i], pairs[p][1])) continue;
            if (has_chunk(prev, "PP") || has_chunk(prev, "NPP") != singular || (!singular && !has_chunk(prev, "NPS")) ||
                IS_ANY(prev->text, "Dollar", "Euro", "Yen") || !is_nominative_chunk(t, i - 1) ||
                has_unknown_token(t, 0, i))
                continue;
            if (singular ? is(prev, "Uhr") || (next && is(next, "es")) || has_verb_or_pronoun_before(t, i - 1) ||
                               has_only_infinitives_before(lang, t, i - 1)
                         : (next && is(next, "Sie")) || has_unknown_token(t, i + 1, view.n - 1) ||
                               IS_ANY(t[1].text, "Alle", "Viele") || has_nominative_plural(t, view.n, i + 1))
                continue;
            sug = pairs[p][singular];
        }
        if (!sug || ll_de_immune(&view, i)) continue;
        char msg[64];
        snprintf(msg, sizeof(msg), "Bitte prüfen, ob hier '%s' stehen sollte.", sug);
        rc = ll_native_push_match(out, rule, t[i].start, t[i].end, msg, "", &sug, 1);
    }
    ll_de_view_free(&view);
    return rc;
}

/* ---- CompoundInfinitivRule ---- */

/* The dictionary does not have the compound of the two words. */
static int is_unknown_compound(ll_language *lang, const char *first, const char *second) {
    char *word = ll_de_join(first, second), *lower = word ? ll_utf8_lower_first(word) : NULL;
    int unknown = !lower || ll_german_rejects(lang, lower);
    free(word);
    free(lower);
    return unknown;
}

static int is_punctuation(const char *s) {
    return IS_ANY(s, ".", "?", "!", "…", ":", ";", ",", "(", ")", "[", "]");
}

static int has_word_before(const ll_token *t, size_t i, const char *a, const char *b) {
    for (; i > 0 && !is_punctuation(t[i].text); i--)
        if (is(&t[i], a) || is(&t[i], b)) return 1;
    return 0;
}

/* The verb of the clause that ends at i; free it. */
static char *find_verb_before(const ll_token *t, size_t i) {
    for (; i > 0 && !is_punctuation(t[i].text); i--) {
        const char *lemma = NULL;
        for (size_t k = 0; k < t[i].n_readings && !lemma; k++) lemma = t[i].readings[k].lemma;
        if (ll_de_tok_pos(&t[i], "VER:IMP") && lemma) return ll_utf8_tolower(lemma);
        if (ll_de_tok_pos(&t[i], "VER")) return ll_utf8_tolower(t[i].text);
        if (is(&t[i], "Fang")) return strdup("fangen");
    }
    return NULL;
}

static int is_infinitive_exception(ll_language *lang, const ll_token *t, size_t n) {
    static const char *const pairs[][2] = {{"weiter", "sagen"}, {"dazu", "sagen"}, {"davon", "tragen"},
                                           {"davon", "machen"}, {"daran", "geben"}, {"ab", "gehen"},
                                           {"wieder", "errichten"}};
    const char *first = t[n - 1].text;
    if (ll_de_tok_pos(&t[n - 2], "VER") || IS_ANY(first, "schwer", "klar", "verloren", "bekannt", "rot", "blau", "gelb",
                                                  "grün", "schwarz", "weiß", "fertig", "neu"))
        return 1;
    for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++)
        if (strcmp(first, pairs[i][0]) == 0 && is(&t[n + 1], pairs[i][1])) return 1;
    char *verb = find_verb_before(t, n - 2);
    int known = verb && !is_unknown_compound(lang, first, verb);
    free(verb);
    return known || (IS_ANY(first, "aus", "an") && has_word_before(t, n - 2, "von", "vom")) ||
           (strcmp(first, "her") == 0 && has_word_before(t, n - 2, "vor", "vor"));
}

static int compound_infinitive_match(ll_language *lang, ll_rule *rule, ll_token *t, size_t n, const char *text,
                                     ll_rule_match_vec *out) {
    (void)text;
    if (!ll_german_has_speller(lang)) return 0;
    ll_de_view view;
    if (ll_de_view_init(&view, lang, LL_DE_AP_COMPOUND_INFINITIVE, t, n, text) != 0) return -1;
    int rc = 0;
    for (size_t i = 2; i + 1 < n && rc == 0; i++) {
        const char *first = t[i - 1].text, *second = t[i + 1].text;
        if (!is(&t[i], "zu") || !ll_de_tok_pos(&t[i + 1], "VER:INF") || !ll_de_tok_pos_is(&t[i - 1], "ZUS") ||
            ll_utf8_equal_fold(first, "um") || is_unknown_compound(lang, first, second) ||
            is_infinitive_exception(lang, t, i) || ll_de_immune(&view, i))
            continue;
        size_t len = strlen(first) + strlen(second) + 128;
        char *msg = (char *)malloc(len), *sug = (char *)malloc(len);
        if (msg && sug) {
            snprintf(msg, len,
                     "Wenn der erweiterte Infinitiv von dem Verb '%s%s' abgeleitet ist, sollte er zusammengeschrieben "
                     "werden.",
                     first, second);
            snprintf(sug, len, "%szu%s", first, second);
        }
        const char *sugs[1] = {sug};
        rc = msg && sug ? ll_native_push_match(out, rule, t[i - 1].start, t[i + 1].end, msg, "", sugs, 1) : -1;
        free(msg);
        free(sug);
    }
    ll_de_view_free(&view);
    return rc;
}

/* ---- VerbAgreementRule ---- */

/* A clause of a sentence; t[0] is SENT_START or the conjunction that starts the clause. */
typedef struct {
    ll_language *lang;
    ll_rule *rule;
    ll_de_view view;
    const ll_token *t;
    size_t n;
    const char *sentence, *text;
    ll_rule_match_vec *out;
} clause;

typedef struct {
    const char *person; /* ":1:SIN" */
    size_t pronoun, verb, possible_verb;
} subject;

static int is_quote(const ll_token *t) { return is(t, "\"") || is(t, "„"); }

static size_t chars_before(const clause *c, const ll_token *t) {
    const char *p = c->text + t->start;
    return p > c->sentence ? ll_utf8_len_n(c->sentence, (size_t)(p - c->sentence)) : 0;
}

/* Uppercase words are only verbs at the start of the sentence. */
static int is_verb(const clause *c, const ll_token *t) {
    return *t->text && !(ll_starts_with_uppercase(t->text) && chars_before(c, t) != 0) && ll_de_tok_pos(t, "VER");
}

static int is_unambiguous(const clause *c, const ll_token *t, const char *person) {
    if (!is_verb(c, t)) return 0;
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *pos = t->readings[i].pos;
        if (pos && !ll_de_ends(pos, "_END") && !strstr(pos, person)) return 0;
    }
    return 1;
}

static int is_finite_verb(const clause *c, const ll_token *t) {
    return is_verb(c, t) && !ll_de_tok_pos_part(t, "PA2") && !ll_de_tok_pos_part(t, "PRO:") &&
           !ll_de_tok_pos_part(t, "ZAL") && !is(t, "einst") &&
           (ll_de_tok_pos_part(t, ":1:") || ll_de_tok_pos_part(t, ":2:") || ll_de_tok_pos_part(t, ":3:"));
}

/* The verb next to the pronoun at i that does not agree with it; NULL if there is none. */
static const ll_token *find_wrong_verb(const clause *c, size_t i, const char *person) {
    const ll_token *around[2] = {&c->t[i - 1], &c->t[i + 1 < c->n ? i + 1 : i]}, *wrong = NULL;
    for (int k = 0; k < 2; k++)
        if (IS_ANY(around[k]->text, ",", "und", "sowie", "&")) return NULL;
    for (int k = 0; k < 2; k++) {
        if (!is_finite_verb(c, around[k])) continue;
        if (ll_de_tok_pos_part(around[k], person)) return NULL;
        wrong = around[k];
    }
    /* "ich kaufen will" */
    if (i + 2 < c->n && ll_de_tok_pos_part(&c->t[i + 2], ":MOD:")) return NULL;
    return wrong;
}

/* new ArrayList(new HashSet(list)): the order of the strings in a Java hash table. */
typedef struct {
    const char *text;
    uint32_t bucket;
    size_t order;
} hashed;

static int cmp_hashed(const void *a, const void *b) {
    const hashed *x = (const hashed *)a, *y = (const hashed *)b;
    if (x->bucket != y->bucket) return x->bucket < y->bucket ? -1 : 1;
    return x->order < y->order ? -1 : 1;
}

static void sort_like_hash_set(ll_strvec *v) {
    size_t kept = 0;
    for (size_t i = 0; i < v->n; i++) {
        size_t k = 0;
        while (k < kept && strcmp(v->items[k], v->items[i]) != 0) k++;
        if (k < kept) free(v->items[i]);
        else v->items[kept++] = v->items[i];
    }
    v->n = kept;
    hashed *h = (hashed *)malloc((v->n + 1) * sizeof(*h));
    size_t capacity = (size_t)((float)v->n / .75f) + 1, size = 16;
    if (!h) return;
    while (size < capacity) size *= 2;
    for (size_t i = 0; i < v->n; i++) {
        uint32_t hash = 0, cp = 0;
        for (const char *p = v->items[i]; *p;) {
            p += ll_utf8_decode(p, &cp);
            hash = 31 * hash + cp;
        }
        h[i] = (hashed){v->items[i], (hash ^ (hash >> 16)) & (uint32_t)(size - 1), i};
    }
    qsort(h, v->n, sizeof(*h), cmp_hashed);
    for (size_t i = 0; i < v->n; i++) v->items[i] = (char *)h[i].text;
    free(h);
}

typedef struct {
    char *text;
    int distance;
    size_t order;
} ranked;

static int cmp_ranked(const void *a, const void *b) {
    const ranked *x = (const ranked *)a, *y = (const ranked *)b;
    if (x->distance != y->distance) return x->distance - y->distance;
    return x->order < y->order ? -1 : 1;
}

static void sort_by_similarity(ll_strvec *v, const char *marked) {
    ranked *r = (ranked *)malloc((v->n + 1) * sizeof(*r));
    if (!r) return;
    for (size_t i = 0; i < v->n; i++) r[i] = (ranked){v->items[i], ll_de_levenshtein(marked, v->items[i]), i};
    qsort(r, v->n, sizeof(*r), cmp_ranked);
    for (size_t i = 0; i < v->n; i++) v->items[i] = r[i].text;
    free(r);
}

/* Adds "first second", or "second first" if swapped. */
static void add_pair(ll_strvec *out, const char *first, const char *second, int swapped, int upper) {
    char *word = upper ? ll_utf8_upper_first(second) : strdup(second);
    char *start = word ? ll_de_join(swapped ? word : first, " ") : NULL;
    if (start) ll_strvec_push_owned(out, ll_de_join(start, swapped ? first : word));
    free(start);
    free(word);
}

static void verb_suggestions(ll_language *lang, const ll_token *verb, const char *person, ll_strvec *out) {
    char tag[32];
    snprintf(tag, sizeof(tag), "VER.*%s.*", person);
    for (size_t i = 0; i < verb->n_readings; i++) {
        const ll_reading *r = &verb->readings[i];
        if (!r->pos || !ll_de_starts(r->pos, "VER:")) continue;
        if (r->lemma) ll_synth_forms(&lang->synth, r->lemma, tag, 1, out);
        break;
    }
    sort_like_hash_set(out);
}

static int push_wrong_subject(const clause *c, const ll_token *pronoun, const ll_token *verb, const char *person) {
    static const char *const pronouns[][2] = {{":1:SIN", "ich"}, {":2:SIN", "du"},  {":3:SIN", "er"},  {":3:SIN", "sie"},
                                              {":3:SIN", "es"},  {":1:PLU", "wir"}, {":2:PLU", "ihr"}, {":3:PLU", "sie"}};
    int before = pronoun->start < verb->start;
    size_t from = before ? pronoun->start : verb->start, to = before ? verb->end : pronoun->end;
    ll_strvec forms = {0}, sugs = {0};
    verb_suggestions(c->lang, verb, person, &forms);
    for (size_t i = 0; i < forms.n; i++)
        add_pair(&sugs, pronoun->text, forms.items[i], !before, !before && ll_starts_with_uppercase(verb->text));
    for (size_t i = 0; i < sizeof(pronouns) / sizeof(pronouns[0]); i++) {
        if (!ll_de_tok_pos_part(verb, pronouns[i][0])) continue;
        if (i == 7 && ll_de_tok_pos_part(verb, ":3:SIN")) continue; /* no second "sie" */
        add_pair(&sugs, verb->text, pronouns[i][1], before, before && ll_starts_with_uppercase(pronoun->text));
    }
    char *marked = strndup(c->text + from, to - from);
    if (marked) sort_by_similarity(&sugs, marked);
    size_t len = strlen(pronoun->text) + strlen(verb->text) + 256;
    char *msg = (char *)malloc(len);
    if (msg)
        snprintf(msg, len,
                 "Möglicherweise fehlende grammatische Übereinstimmung zwischen Subjekt (%s) und Prädikat (%s) "
                 "bezüglich Person oder Numerus (Einzahl, Mehrzahl - Beispiel: 'ich sind' statt 'ich bin').",
                 pronoun->text, verb->text);
    int rc = msg ? ll_native_push_match(c->out, c->rule, from, to, msg, "", (const char *const *)sugs.items, sugs.n) : -1;
    free(marked);
    free(msg);
    ll_strvec_free(&forms);
    ll_strvec_free(&sugs);
    return rc;
}

static int push_wrong_verb(const clause *c, const ll_token *verb) {
    size_t len = strlen(verb->text) + 256;
    char *msg = (char *)malloc(len);
    if (msg)
        snprintf(msg, len,
                 "Möglicherweise fehlende grammatische Übereinstimmung zwischen Subjekt und Prädikat (%s) bezüglich "
                 "Person oder Numerus (Einzahl, Mehrzahl - Beispiel: 'Max bist' statt 'Max ist').",
                 verb->text);
    int rc = msg ? ll_native_push_match(c->out, c->rule, verb->start, verb->end, msg, "", NULL, 0) : -1;
    free(msg);
    return rc;
}

static int is_near(size_t a, size_t b) { return a > 0 && (a > b ? a - b : b - a) < 5; }

/* "lyrisches Ich", quoted words */
static int is_real_pronoun(const clause *c, const subject *s) {
    size_t i = s->pronoun;
    const ll_token *t = c->t;
    if (strcmp(s->person, ":1:PLU") == 0) return !is_quote(&t[i - 1]);
    if (is_quote(&t[i - 1]) && i >= 3 && !is(&t[i - 2], ":")) return 0;
    if (strcmp(s->person, ":1:SIN") != 0 || is(&t[i], "ich") || chars_before(c, &t[i]) <= 1) return 1;
    return is(&t[i], "Ich") && (is(&t[i - 1], ":") || (i >= 2 && is(&t[i - 2], ":")));
}

static int check_subject(clause *c, const subject *s) {
    const ll_token *t = c->t;
    if (s->verb > 0 && s->pronoun == 0 && !is_quote(&t[s->verb - 1])) {
        if (strcmp(s->person, ":3:SIN") == 0 || ll_de_immune(&c->view, s->verb)) return 0;
        return push_wrong_verb(c, &t[s->verb]);
    }
    size_t i = s->pronoun;
    if (i == 0 || is_near(s->possible_verb, i) || !is_real_pronoun(c, s)) return 0;
    const ll_token *verb = find_wrong_verb(c, i, s->person);
    if (!verb) return 0;
    if (strcmp(s->person, ":2:SIN") == 0) {
        const ll_token *next = &t[i + 1 < c->n ? i + 1 : i];
        if (ll_de_tok_pos(next, "VER:1:SIN:KJ2") || ll_de_tok_pos(&t[i - 1], "VER:1:SIN:KJ2") || /* "Wenn ich du wäre" */
            (ll_de_tok_pos(next, "ADJ:") && !ll_de_tok_pos_is(next, "ADJ:PRD:GRU")))
            return 0;
    } else if (is(verb, "äußerst") || (strcmp(s->person, ":3:SIN") == 0 && is(verb, "regen"))) {
        return 0;
    }
    return ll_de_immune(&c->view, i) ? 0 : push_wrong_subject(c, &t[i], verb, s->person);
}

/* "Osama bin Laden" */
static int is_name_with_bin(const clause *c, size_t i) {
    static const char *const names[] = {
        "Suleiman", "Mohamed", "Muhammad", "Muhammed", "Mohammed", "Mohammad", "Mansour", "Qaboos",   "Qabus",
        "Tamim",    "Majid",   "Salman",   "Ghazi",    "Mahathir", "Madschid", "Maktum",  "al-Aziz",  "Asis",
        "Numan",    "Hussein", "Abdul",    "Abdulla",  "Abdullah", "Isa",      "Osama",   "Said",     "Zayid",
        "Zayed",    "Hamad",   "Chalifa",  "Raschid",  "Turki",    "/",        NULL};
    return ll_utf8_equal_fold(c->t[i].text, "bin") &&
           (ll_de_equals_any(c->t[i - 1].text, names) || (i + 1 < c->n && ll_de_starts(c->t[i + 1].text, "Laden")));
}

static int check_clause(clause *c, ll_token *tokens, size_t n) {
    static const char *const words[] = {"ich", "du", "er", "wir"};
    subject subjects[4] = {{":1:SIN", 0, 0, 0}, {":2:SIN", 0, 0, 0}, {":3:SIN", 0, 0, 0}, {":1:PLU", 0, 0, 0}};
    if (ll_de_view_init(&c->view, c->lang, LL_DE_AP_VERB_AGREEMENT, tokens, n, c->text) != 0) return -1;
    c->t = c->view.t;
    c->n = c->view.n;
    int rc = 0;
    for (size_t i = 1; i < c->n && c->n >= 4; i++) {
        const ll_token *t = &c->t[i];
        for (int s = 0; s < 4; s++)
            if (ll_utf8_equal_fold(t->text, words[s])) subjects[s].pronoun = i;
        if (!ll_de_tok_pos_part(t, "VER") || !(starts_lowercase(t->text) || i == 1 || is_quote(&c->t[i - 1]))) continue;
        if (is_unambiguous(c, t, ":1:SIN") && !is_name_with_bin(c, i)) subjects[0].verb = i;
        else if (is_unambiguous(c, t, ":2:SIN") && !is(t, "Probst")) subjects[1].verb = i;
        else if (is_unambiguous(c, t, ":1:PLU")) subjects[3].verb = i;
        for (int s = 0; s < 4; s++)
            if (ll_de_tok_pos_part(t, subjects[s].person)) subjects[s].possible_verb = i;
    }
    for (int s = 0; s < 4 && rc == 0; s++) rc = check_subject(c, &subjects[s]);
    ll_de_view_free(&c->view);
    return rc;
}

/* ", weil": there is one more token (a space or punctuation) before the conjunction. */
static int starts_clause(const ll_token *t, size_t i, const char *text) {
    if (!IS_ANY(t[i].text, "weil", "obwohl", "dass", "indem", "sodass")) return 0;
    if (i >= 1 && is(&t[i - 1], ",") && t[i].start > t[i - 1].end)
        return ll_utf8_len_n(text + t[i - 1].end, t[i].start - t[i - 1].end) == 1;
    return i >= 2 && is(&t[i - 2], ",") && t[i].start == t[i - 1].end && t[i - 1].start == t[i - 2].end;
}

static int verb_agreement_match(ll_language *lang, ll_rule *rule, const char *text, ll_sentence *sentences,
                                size_t n_sent, ll_rule_match_vec *out) {
    int rc = 0;
    for (size_t s = 0; s < n_sent && rc == 0; s++) {
        ll_token *t = sentences[s].tokens;
        size_t n = sentences[s].n_tokens, start = 0;
        if (n == 0) continue;
        clause c = {.lang = lang, .rule = rule, .text = text, .sentence = text + t[0].sent_text_start, .out = out};
        for (size_t i = 1; i < n && rc == 0; i++) {
            if (!starts_clause(t, i, text)) continue;
            rc = check_clause(&c, t + start, i - start);
            start = i;
        }
        if (rc == 0) rc = check_clause(&c, t + start, n - start);
    }
    return rc;
}

int ll_german_verb_rules_init(ll_language *lang, char *err, size_t errsz) {
    if (ll_native_add_rule(lang, "DE_VERBAGREEMENT",
                           "Kongruenz von Subjekt und Prädikat (nur 1. u. 2. Person oder m. Personalpronomen), z.B. "
                           "'Er bist (ist)'",
                           "GRAMMAR", "Grammatik", "uncategorized", NULL, 0, 0, NULL, verb_agreement_match, NULL, NULL,
                           err, errsz) != 0 ||
        ll_native_add_rule(lang, "DE_SUBJECT_VERB_AGREEMENT", "Kongruenz von Subjekt und Prädikat (unvollständig)",
                           "GRAMMAR", "Grammatik", "uncategorized",
                           "https://dict.leo.org/grammatik/deutsch/Wort/Verb/Kategorien/Numerus-Person/ProblemNum.html",
                           0, 0, subject_verb_match, NULL, NULL, NULL, err, errsz) != 0)
        return -1;
    return ll_native_add_rule(lang, "COMPOUND_INFINITIV_RULE", "Erweiterter Infinitiv mit zu (Zusammenschreibung)",
                              "COMPOUNDING", "Getrennt- und Zusammenschreibung", "misspelling",
                              "https://languagetool.org/insights/de/beitrag/zu-zusammen-oder-getrennt/", 0, 0,
                              compound_infinitive_match, NULL, NULL, NULL, err, errsz);
}
