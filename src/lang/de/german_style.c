#include "core/filter_util.h"
#include "core/utf8.h"
#include "lang/de/german.h"
#include "lang/de/german_native.h"
#include "lang/de/german_style_data.inc"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Style rules that only exist for German. All of them are off by default. */

#define OPENING "\"“„»«"
#define ENDING "\"“”»«"
#define SINGLE "'‚‘’›‹"

/* s is one of the characters of set. */
static int is_char_of(const char *s, const char *set) {
    uint32_t cp = 0;
    size_t k = *s ? ll_utf8_decode(s, &cp) : 0;
    return k > 0 && s[k] == '\0' && strstr(set, s) != NULL;
}

static int opens_speech(const ll_token *t, size_t n, size_t i) {
    return i + 1 < n && is_char_of(t[i].text, OPENING) && !t[i + 1].whitespace_before;
}

static int closes_speech(const ll_token *t, size_t i) {
    return i > 1 && is_char_of(t[i].text, ENDING) && !t[i].whitespace_before;
}

/* Tracks direct speech; 1 if the token is one of its quotes. */
static int speech_quote(const ll_token *t, size_t n, size_t i, int *direct) {
    if (!*direct && opens_speech(t, n, i)) *direct = 1;
    else if (*direct && closes_speech(t, i)) *direct = 0;
    else return 0;
    return 1;
}

static int is_unknown_word(const ll_token *t) {
    if (!ll_de_tok_unknown(t) || ll_utf8_len(t->text) <= 2) return 0;
    for (const char *p = t->text; *p;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (!((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') || cp == 0xC4 || cp == 0xD6 || cp == 0xDC ||
              cp == 0xE4 || cp == 0xF6 || cp == 0xFC || cp == 0xDF))
            return 0;
        p += k ? k : 1;
    }
    return 1;
}

static int any_text(const ll_token *t, size_t n, const char *const *words) {
    for (size_t i = 1; i < n; i++)
        if (ll_de_equals_any(t[i].text, words)) return 1;
    return 0;
}

static int any_lemma(const ll_token *t, size_t n, const char *lemma) {
    for (size_t i = 1; i < n; i++)
        if (ll_de_tok_lemma(&t[i], lemma)) return 1;
    return 0;
}

/* The percentage is the only argument of the message format. */
static int push_percent(ll_rule_match_vec *out, ll_rule *rule, size_t from, size_t to, const char *fmt,
                        double percent) {
    char num[16];
    snprintf(num, sizeof(num), "%d", (int)(percent + 0.5));
    char *msg = ll_str_replace_all(fmt, "$", num);
    int rc = msg ? ll_native_push_match(out, rule, from, to, msg, "", NULL, 0) : -1;
    free(msg);
    return rc;
}

typedef struct {
    size_t from, to;
} span;

typedef struct {
    span *items;
    size_t n, cap;
} spans;

static int spans_add(spans *v, size_t from, size_t to) {
    if (v->n == v->cap) {
        size_t cap = v->cap ? 2 * v->cap : 16;
        span *items = (span *)realloc(v->items, cap * sizeof(*items));
        if (!items) return -1;
        v->items = items;
        v->cap = cap;
    }
    v->items[v->n++] = (span){from, to};
    return 0;
}

/* Reports the spans if they are more than limit per denominator of total. */
static int report_spans(ll_rule_match_vec *out, ll_rule *rule, spans *v, size_t total, double denominator, int limit,
                        const char *fmt) {
    double percent = total ? (double)v->n * denominator / (double)total : 0;
    int rc = 0;
    for (size_t i = 0; percent > limit && i < v->n && rc == 0; i++)
        rc = push_percent(out, rule, v->items[i].from, v->items[i].to, fmt, percent);
    free(v->items);
    return rc;
}

/* ---- AbstractStatisticStyleRule ---- */

typedef struct {
    const char *id, *name;
    double denominator;
    int limit;
    const char *message;
    /* Index of the last token of the phrase that starts at i, or 0. */
    size_t (*find)(const ll_token *t, size_t n, size_t i);
} word_stat;

static int word_stat_match(ll_language *lang, ll_rule *rule, const char *text, ll_sentence *sentences, size_t n_sent,
                           ll_rule_match_vec *out) {
    (void)text;
    const word_stat *w = (const word_stat *)ll_native_rule_data(lang, rule);
    spans v = {0};
    size_t words = 0;
    int direct = 0;
    for (size_t s = 0; s < n_sent; s++) {
        const ll_token *t = sentences[s].tokens;
        size_t n = sentences[s].n_tokens;
        for (size_t i = 1; i < n; i++) {
            if (speech_quote(t, n, i, &direct) || direct || ll_native_is_nonword(t[i].text)) continue;
            words++;
            size_t end = w->find(t, n, i);
            if (end >= i && spans_add(&v, t[i].start, t[end].end) != 0) {
                free(v.items);
                return -1;
            }
        }
    }
    return report_spans(out, rule, &v, words, w->denominator, w->limit, w->message);
}

/* GermanFillerWordsRule */
static int cmp_word(const void *key, const void *item) {
    return strcmp((const char *)key, *(const char *const *)item);
}

static int filler_exception(const ll_token *t, size_t n, size_t i) {
    const char *w = t[i].text, *prev = t[i - 1].text;
    if (i == 1 || strcmp(prev, ",") == 0) return 1;
    if (strcmp(w, "allein") == 0) return any_lemma(t, n, "sein");
    if (strcmp(w, "recht") == 0 && (any_lemma(t, n, "haben") || any_lemma(t, n, "geben"))) return 1;
    if (i + 1 < n && (strcmp(w, "so") == 0 || strcmp(w, "besonders") == 0) && ll_de_tok_pos(&t[i + 1], "ADJ"))
        return 1;
    if (strcmp(prev, "so") == 0 && ll_de_tok_pos(&t[i], "ADJ")) return 1;
    if (strcmp(w, "nur") == 0 && strcmp(prev, "nicht") == 0) {
        for (size_t k = i + 1; k + 2 < n; k++)
            if (strcmp(t[k].text, ",") == 0 &&
                (strcmp(t[k + 1].text, "auch") == 0 ||
                 (strcmp(t[k + 1].text, "sondern") == 0 && strcmp(t[k + 2].text, "auch") == 0)))
                return 1;
    }
    if (i > 2 && strcmp(w, "auch") == 0 && strcmp(prev, "sondern") == 0 && strcmp(t[i - 2].text, ",") == 0) {
        for (size_t k = 1; k + 2 < i; k++)
            if (strcmp(t[k].text, "nicht") == 0 && strcmp(t[k + 1].text, "nur") == 0) return 1;
    }
    return 0;
}

static int filler_pair(const char *a, const char *b) {
    static const char *const pairs[][2] = {{"aber", "nur"},   {"aber", "auch"}, {"auch", "nur"},
                                           {"immer", "wieder"}, {"genau", "so"},  {"so", "etwas"},
                                           {"so", "viel"},    {"so", "oft"},    {"schon", "fast"}};
    for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++)
        if (strcmp(a, pairs[i][0]) == 0 && strcmp(b, pairs[i][1]) == 0) return 1;
    return 0;
}

static size_t find_filler(const ll_token *t, size_t n, size_t i) {
    if (!bsearch(t[i].text, DE_FILLER_WORDS, sizeof(DE_FILLER_WORDS) / sizeof(DE_FILLER_WORDS[0]),
                 sizeof(DE_FILLER_WORDS[0]), cmp_word))
        return 0;
    if (filler_exception(t, n, i) || (i >= 2 && filler_pair(t[i - 1].text, t[i].text)) ||
        (i + 1 < n && filler_pair(t[i].text, t[i + 1].text)))
        return 0;
    return i;
}

/* NonSignificantVerbsRule */
static size_t find_weak_verb(const ll_token *t, size_t n, size_t i) {
    static const char *const with_make[] = {"Angst", "Weg", "frisch", "bemerkbar", "aufmerksam", NULL};
    static const char *const with_have[] = {"Glück", "Angst", "Mühe", "Recht", "recht", NULL};
    static const char *const flight[] = {"Flucht", NULL};
    int have = ll_de_tok_lemma(&t[i], "haben"), be = ll_de_tok_lemma(&t[i], "sein");
    int make = ll_de_tok_lemma(&t[i], "machen");
    if (!have && !be && !make && !ll_de_tok_lemma(&t[i], "tun")) return 0;
    if (ll_de_starts(t[i].text, "sein") || ll_de_starts(t[i].text, "Sein")) return 0;
    if (make) return any_text(t, n, with_make) ? 0 : i;
    if (have && any_text(t, n, with_have)) return 0;
    if (have || be) {
        if (any_text(t, n, flight)) return 0;
        for (size_t k = 1; k < n; k++)
            if (ll_de_tok_pos(&t[k], "PA2") || ll_de_tok_pos(&t[k], "VER:PA2") || is_unknown_word(&t[k])) return 0;
    }
    return i;
}

/* UnnecessaryPhraseRule */
static size_t find_phrase(const ll_token *t, size_t n, size_t i) {
    static const char *const phrases[][4] = {
        {"dann", "und", "wann"},    {"des", "Ungeachtet"},         {"ganz", "und", "gar"},
        {"hie", "und", "da"},       {"im", "Allgemeinen"},         {"in", "der", "Tat"},
        {"in", "diesem", "Zusammenhang"}, {"mehr", "oder", "weniger"}, {"meines", "Erachtens"},
        {"ohne", "weiteres"},       {"ohne", "Zweifel"},           {"samt", "und", "sonders"},
        {"sowohl", "als", "auch"},  {"voll", "und", "ganz"},       {"von", "Neuem"},
        {"allem", "Anschein", "nach"}, {"aufs", "Neue"},           {"ein", "bisschen"},
        {"ein", "wenig"},           {"des", "Öfteren"},            {"bei", "weitem"},
        {"an", "sich"}};
    char *lower = i == 1 && t[i].text[0] && t[i].text[1] ? ll_utf8_lower_first(t[i].text) : NULL;
    const char *first = lower ? lower : t[i].text;
    size_t end = 0;
    for (size_t p = 0; p < sizeof(phrases) / sizeof(phrases[0]) && !end; p++) {
        if (strcmp(first, phrases[p][0]) != 0) continue;
        size_t k = 1;
        while (phrases[p][k] && i + k < n && strcmp(t[i + k].text, phrases[p][k]) == 0) k++;
        if (phrases[p][k]) continue;
        if (strcmp(first, "an") == 0 && any_lemma(t, n, "drücken")) break;
        end = i + k - 1;
    }
    free(lower);
    return end;
}

static const word_stat word_stats[] = {
    {"FILLER_WORDS_DE", "Statistische Stilanalyse: Füllwörter", 100, 8,
     "Mehr als 8% Füllwörter {$%} gefunden. Möglicherweise ist es besser dieses potentielle Füllwort zu löschen.",
     find_filler},
    {"NON_SIGNIFICANT_VERB_DE", "Statistische Stilanalyse: Verben mit wenig Aussagekraft", 1000, 8,
     "Mehr als 8‰ wenig aussagekräftige Verben {$‰} gefunden. Verwenden Sie wenn möglich ein anderes Verb oder "
     "formulieren Sie den Satz um.",
     find_weak_verb},
    {"UNNECESSARY_PHRASES_DE", "Statistische Stilanalyse: Potenzielle Phrasen", 10000, 8,
     "Mehr als 8‱ potenzielle Phrasen {$‱} gefunden. Es wird empfohlen den Ausdruck zu löschen, falls möglich.",
     find_phrase},
};

/* ---- AbstractStatisticSentenceStyleRule ---- */

typedef const ll_token *const *part;

typedef struct {
    const char *id, *name;
    double denominator;
    int limit;
    const char *message;
    /* The token to report in the part of a sentence outside direct speech, or NULL. */
    const ll_token *(*find)(part t, size_t n);
} sentence_stat;

/* "[,;.:?•!-–—]": because of the range, nearly every single character. */
static int is_mark(const ll_token *t) {
    uint32_t cp = 0;
    size_t k = *t->text ? ll_utf8_decode(t->text, &cp) : 0;
    return k > 0 && t->text[k] == '\0' && ((cp >= '!' && cp <= 0x2013) || cp == 0x2014 || cp == 0x2022);
}

static int is_werden(const ll_token *t) { return ll_de_tok_lemma(t, "werden"); }
static int is_participle(const ll_token *t) { return ll_de_tok_pos(t, "VER:PA2:"); }
static int is_modal(const ll_token *t) { return ll_de_tok_pos(t, "VER:MOD"); }
static int is_infinitive(const ll_token *t) { return ll_de_tok_pos(t, "VER:INF"); }

/* A and B in any order without a mark in between; returns A. */
static const ll_token *find_pair(part t, size_t n, int (*a)(const ll_token *), int (*b)(const ll_token *)) {
    for (size_t i = 0; i < n; i++) {
        int first = a(t[i]);
        if (!first && !b(t[i])) continue;
        const ll_token *found = t[i];
        for (i++; i < n; i++) {
            if (first && b(t[i])) return found;
            if (!first && a(t[i])) return t[i];
            if (is_mark(t[i])) return NULL;
        }
    }
    return NULL;
}

static const ll_token *find_passive(part t, size_t n) { return find_pair(t, n, is_werden, is_participle); }
static const ll_token *find_modal(part t, size_t n) { return find_pair(t, n, is_modal, is_infinitive); }

static const ll_token *find_man(part t, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (ll_de_tok_lemma(t[i], "man")) return t[i];
    return NULL;
}

static int part_has(part t, size_t n, size_t from, const char *word) {
    for (size_t i = from; i < n; i++)
        if (strcmp(t[i]->text, word) == 0) return 1;
    return 0;
}

static const ll_token *find_conjunction(part t, size_t n) {
    if (n < 3) return NULL;
    size_t num = is_char_of(t[0]->text, OPENING) ? 1 : 0;
    const ll_token *tok = t[num];
    const char *w = tok->text, *next = t[num + 1]->text;
    if (!ll_de_tok_pos(tok, "KON") || strcmp(w, "Wie") == 0 || strcmp(w, "Seit") == 0 ||
        strcmp(w, "Allerdings") == 0 || (strcmp(w, "Aber") == 0 && strcmp(next, "auch") == 0))
        return NULL;
    if (strcmp(w, "Um") == 0) return part_has(t, n, 1, ",") || part_has(t, n, 1, "herum") ? NULL : tok;
    if (!ll_de_tok_pos(tok, "KON:UNT") || strcmp(w, "Sondern") == 0 ||
        (strcmp(w, "Auch") == 0 && strcmp(next, "wenn") == 0)) {
        if (strcmp(w, "Entweder") == 0) {
            if (part_has(t, n, 1, "oder")) return NULL;
        } else if (strcmp(w, "Sowohl") == 0) {
            for (size_t i = 1; i + 1 < n; i++)
                if (strcmp(t[i]->text, "als") == 0 && strcmp(t[i + 1]->text, "auch") == 0) return NULL;
        } else if (strcmp(w, "Weder") == 0) {
            if (part_has(t, n, 1, "noch")) return NULL;
        } else {
            return strcmp(t[n - 1]->text, "?") == 0 ? NULL : tok;
        }
    }
    return part_has(t, n, 2, ",") ? NULL : tok;
}

static int sentence_stat_match(ll_language *lang, ll_rule *rule, const char *text, ll_sentence *sentences,
                               size_t n_sent, ll_rule_match_vec *out) {
    (void)text;
    const sentence_stat *st = (const sentence_stat *)ll_native_rule_data(lang, rule);
    spans v = {0};
    size_t count = 0;
    int direct = 0;
    for (size_t s = 0; s < n_sent; s++) {
        const ll_token *t = sentences[s].tokens;
        size_t n = sentences[s].n_tokens, k = 0;
        if (n < 2) continue;
        const ll_token **rest = (const ll_token **)malloc(n * sizeof(*rest));
        if (!rest) {
            free(v.items);
            return -1;
        }
        const ll_token *found = NULL;
        int counted = 0;
        for (size_t i = 1; i < n; i++) {
            if (!direct && opens_speech(t, n, i)) {
                direct = 1;
                if (k > 0) {
                    counted = 1;
                    found = st->find(rest, k);
                    if (found) break;
                }
            } else if (direct && closes_speech(t, i)) {
                direct = 0;
                k = 0;
            } else if (!direct) {
                rest[k++] = &t[i];
            }
            if (i == n - 1 && k > 0) {
                counted = 1;
                found = st->find(rest, k);
            }
        }
        free(rest);
        count += (size_t)counted;
        if (found && spans_add(&v, found->start, found->end) != 0) {
            free(v.items);
            return -1;
        }
    }
    return report_spans(out, rule, &v, count, st->denominator, st->limit, st->message);
}

static const sentence_stat sentence_stats[] = {
    {"PASSIVE_SENTENCE_DE", "Statistische Stilanalyse: Passivsätze", 100, 8,
     "Mehr als 8% Passivsätze {$%} gefunden. Aktiv formulierte Sätze sprechen im Regelfall den Leser stärker an.",
     find_passive},
    {"SENTENCE_WITH_MODAL_VERB_DE", "Statistische Stilanalyse: Sätze mit Modalverben", 100, 18,
     "Mehr als 18% Sätze mit Modalverben {$%} gefunden. Modalverben blähen den Text häufig auf und sollten "
     "vermieden werden.",
     find_modal},
    {"SENTENCE_WITH_MAN_DE", "Statistische Stilanalyse: Sätze mit indirekter Leseransprache 'man'", 1000, 15,
     "Mehr als 15‰ Sätze mit der indirekten Leseransprache 'man' {$‰} gefunden. Lässt sich das Wort vermeiden?",
     find_man},
    {"SENTENCE_BEGINNING_WITH_CONJUNCTION_DE", "Statistische Stilanalyse: Sätze beginnend mit Konjunktion", 100, 10,
     "Mehr als 10% Sätze beginnen mit einer Konjunktion {$%} gefunden. Formulieren Sie den Satz um, falls möglich.",
     find_conjunction},
};

/* ---- GermanStyleRepeatedWordRule (AbstractStyleRepeatedWordRule) ---- */

static int in_quotes(const ll_token *t, size_t n, size_t i) {
    return i > 0 && i + 1 < n && (is_char_of(t[i - 1].text, OPENING) || is_char_of(t[i - 1].text, SINGLE)) &&
           (is_char_of(t[i + 1].text, ENDING) || is_char_of(t[i + 1].text, SINGLE));
}

static int worth_repeating_check(const ll_token *t, size_t n, size_t i) {
    static const char *const titles[] = {"Frau", "Fräulein", "Herr", "Herrn", "Lady", "Mister", NULL};
    static const char *const ignored[] = {"sicher", "weit", "Sie", "Ich", "Euch", "Eure", "Der", "all", NULL};
    const ll_token *k = &t[i];
    if (i > 0 && i + 1 < n && ll_de_equals_any(k->text, titles) &&
        (ll_de_tok_pos(k + 1, "EIG") || is_unknown_word(k + 1)))
        return 0;
    int content = ll_de_tok_pos(k, "SUB:") || ll_de_tok_pos(k, "EIG:") || ll_de_tok_pos(k, "VER:") ||
                  ll_de_tok_pos(k, "ADJ:");
    int function = ll_de_tok_pos(k, "PRO:") || ll_de_tok_pos(k, "ART:") || ll_de_tok_pos(k, "ADV:") ||
                   ll_de_tok_pos(k, "VER:AUX:") || ll_de_tok_pos(k, "VER:MOD:");
    return ((content && !function) || is_unknown_word(k)) && !ll_de_equals_any(k->text, ignored);
}

/* "Seite an Seite", "hart auf hart": a is followed by two more tokens. */
static int is_fixed_pair(const ll_token *a, int nouns) {
    static const char *const fixed[][3] = {
        {"hart", "auf", "hart"}, {"dicht", "an", "dicht"}, {"fressen", "und", "gefressen"}};
    if (nouns && ll_de_tok_pos(a, "SUB") && ll_de_tok_pos(a + 1, "PRP") && ll_de_tok_pos(a + 2, "SUB")) return 1;
    for (size_t i = 0; i < 3; i++)
        if (strcmp(a[0].text, fixed[i][0]) == 0 && strcmp(a[1].text, fixed[i][1]) == 0 &&
            strcmp(a[2].text, fixed[i][2]) == 0)
            return 1;
    return 0;
}

static int nah_without_nearest(const ll_token *a, const ll_token *b) {
    return ll_de_tok_lemma(a, "nah") && ll_de_tok_lemma(a, "nächst") && !ll_de_tok_lemma(b, "nächst");
}

static int is_exception_pair(const ll_token *a, const ll_token *b) {
    return nah_without_nearest(a, b) || nah_without_nearest(b, a) ||
           (ll_de_tok_lemma(a, "gut") && ll_de_starts(a->text, "gut") != ll_de_starts(b->text, "gut"));
}

/* skip: index of word itself if t is its own sentence, else -1. */
static int word_in_sentence(const ll_token *word, const ll_token *t, size_t n, long skip, int direct) {
    for (size_t i = 0; i < n; i++) {
        if (speech_quote(t, n, i, &direct)) continue;
        if ((long)i == skip || direct || in_quotes(t, n, i) || !worth_repeating_check(t, n, i)) continue;
        int same = 0;
        for (size_t r = 0; r < word->n_readings && !same; r++)
            same = word->readings[r].lemma && ll_de_tok_lemma(&t[i], word->readings[r].lemma);
        if (!same || is_exception_pair(word, &t[i])) continue;
        if (skip < 0) return 1;
        if (skip + 2 == (long)i) return !is_fixed_pair(&t[i - 2], i > 2);
        if (skip - 2 == (long)i) return !is_fixed_pair(&t[i], i > 0);
        if ((skip == (long)i + 1 || skip == (long)i - 1) && strcmp(word->text, t[i].text) == 0) return 0;
        return 1;
    }
    return 0;
}

static int is_question(const ll_sentence *s) {
    size_t last = s->n_tokens - 1;
    if (is_char_of(s->tokens[last].text, ENDING)) last--;
    return strcmp(s->tokens[last].text, "?") == 0;
}

static int question_and_answer(const ll_sentence *a, const ll_sentence *b) {
    return a->n_tokens >= 2 && b->n_tokens >= 2 && is_question(a) != is_question(b);
}

static int has_dash(const ll_token *t, size_t n) {
    for (size_t i = 0; i < n && i < 5; i++)
        if (is_char_of(t[i].text, "-—–")) return 1;
    return 0;
}

static char *thesaurus_url(const ll_token *t) {
    const char *lemma = NULL;
    int lemmas = 0;
    for (size_t r = 0; r < t->n_readings; r++)
        if (t->readings[r].lemma) {
            lemma = t->readings[r].lemma;
            lemmas++;
        }
    return ll_de_join("https://www.openthesaurus.de/synonyme/", lemmas == 1 ? lemma : t->text);
}

static int repeated_word_match(ll_language *lang, ll_rule *rule, const char *text, ll_sentence *sentences,
                               size_t n_sent, ll_rule_match_vec *out) {
    (void)lang;
    (void)text;
    /* starts[s]: sentence s begins inside direct speech */
    char *starts = (char *)calloc(n_sent + 1, 1);
    if (!starts) return -1;
    for (size_t s = 1; s < n_sent; s++) {
        int direct = starts[s - 1];
        for (size_t i = 0; i < sentences[s - 1].n_tokens; i++)
            speech_quote(sentences[s - 1].tokens, sentences[s - 1].n_tokens, i, &direct);
        starts[s] = (char)direct;
    }
    int direct = 0, rc = 0;
    for (size_t s = 0; s < n_sent && rc == 0; s++) {
        const ll_sentence *cur = &sentences[s];
        const ll_sentence *prev = s > 0 ? cur - 1 : NULL, *next = s + 1 < n_sent ? cur + 1 : NULL;
        const ll_token *t = cur->tokens;
        size_t n = cur->n_tokens;
        if (has_dash(t, n)) continue;
        for (size_t i = 0; i < n && rc == 0; i++) {
            if (speech_quote(t, n, i, &direct) || direct || in_quotes(t, n, i) || !worth_repeating_check(t, n, i))
                continue;
            const char *msg = NULL;
            if (word_in_sentence(&t[i], t, n, (long)i, starts[s]))
                msg = "Mögliches Stilproblem: Das Wort wird noch einmal im selben Satz verwendet.";
            else if (prev && !question_and_answer(cur, prev) &&
                     word_in_sentence(&t[i], prev->tokens, prev->n_tokens, -1, starts[s - 1]))
                msg = "Mögliches Stilproblem: Das Wort wird bereits in einem vorhergehenden Satz verwendet.";
            else if (next && !question_and_answer(cur, next) &&
                     word_in_sentence(&t[i], next->tokens, next->n_tokens, -1, starts[s + 1]))
                msg = "Mögliches Stilproblem: Das Wort wird auch in einem nachfolgenden Satz verwendet.";
            if (!msg) continue;
            rc = ll_native_push_match(out, rule, t[i].start, t[i].end, msg, "", NULL, 0);
            if (rc == 0) out->items[out->n - 1].url = thesaurus_url(&t[i]);
        }
    }
    free(starts);
    return rc;
}

/* ---- StyleRepeatedVeryShortSentences, StyleRepeatedSentenceBeginning ---- */

#define MIN_REPEATED 3

/* Ends a run of sentences: reports it if it is long enough. */
static int end_run(ll_rule_match_vec *out, ll_rule *rule, spans *run) {
    int rc = 0;
    if (run->n >= MIN_REPEATED)
        for (size_t i = 0; i < run->n && rc == 0; i++)
            rc = ll_native_push_match(out, rule, run->items[i].from, run->items[i].to, rule->name, "", NULL, 0);
    run->n = 0;
    return rc;
}

static int short_sentences_match(ll_language *lang, ll_rule *rule, const char *text, ll_sentence *sentences,
                                 size_t n_sent, ll_rule_match_vec *out) {
    (void)lang;
    if (n_sent < MIN_REPEATED) return 0;
    spans run = {0};
    size_t in_paragraph = 0;
    int ends_direct = 0, rc = 0;
    for (size_t s = 0; s < n_sent && rc == 0; s++) {
        const ll_token *t = sentences[s].tokens;
        size_t n = sentences[s].n_tokens;
        int direct = ends_direct;
        for (size_t i = 0; i < n; i++) {
            if (!direct && opens_speech(t, n, i)) direct = ends_direct = 1;
            else if (direct && closes_speech(t, i)) ends_direct = 0;
        }
        int para_end = ll_native_is_paragraph_end(text, sentences, n_sent, s);
        /* Whitespace at the end of the text is a token of its own. */
        size_t extra = ll_de_has_final_space(t, n, text) ? 1 : 0;
        if (!direct && (!para_end || in_paragraph > 0) && n + extra > 3 && n + extra <= 6) {
            size_t from = extra ? t[n - 1].start : t[n - 2].start;
            rc = spans_add(&run, from, extra ? t[0].sent_text_end : t[n - 1].end);
        } else {
            rc = end_run(out, rule, &run);
        }
        in_paragraph = para_end ? 0 : in_paragraph + 1;
    }
    if (rc == 0) rc = end_run(out, rule, &run);
    free(run.items);
    return rc;
}

static int sentence_beginning_match(ll_language *lang, ll_rule *rule, const char *text, ll_sentence *sentences,
                                    size_t n_sent, ll_rule_match_vec *out) {
    (void)lang;
    (void)text;
    if (n_sent < MIN_REPEATED) return 0;
    spans run = {0};
    int rc = 0;
    for (size_t s = 0; s < n_sent && rc == 0; s++) {
        const ll_token *t = sentences[s].tokens;
        size_t n = sentences[s].n_tokens, end = 1;
        if (n < 2) continue;
        if (ll_de_tok_pos(&t[1], "ART:DEF:NOM") || ll_de_tok_pos(&t[1], "ART:IND:NOM")) {
            for (size_t i = 2; i < n && !ll_de_tok_pos(&t[i], "VER"); i++)
                if (ll_de_tok_pos(&t[i], "SUB")) {
                    end = i;
                    break;
                }
        } else if (!ll_de_tok_pos(&t[1], "PRO:PER:NOM")) {
            rc = end_run(out, rule, &run);
            continue;
        }
        rc = spans_add(&run, t[1].start, t[end].end);
    }
    if (rc == 0) rc = end_run(out, rule, &run);
    free(run.items);
    return rc;
}

/* ---- Registration ---- */

int ll_german_style_rules_init(ll_language *lang, char *err, size_t errsz) {
    static const char *const cat = "Stiltipps für kreatives Schreiben";
    for (size_t i = 0; i < sizeof(word_stats) / sizeof(word_stats[0]); i++)
        if (ll_native_add_rule(lang, word_stats[i].id, word_stats[i].name, "CREATIVE_WRITING", cat, "style", NULL, 1,
                               0, NULL, word_stat_match, (void *)&word_stats[i], NULL, err, errsz) != 0)
            return -1;
    for (size_t i = 0; i < sizeof(sentence_stats) / sizeof(sentence_stats[0]); i++)
        if (ll_native_add_rule(lang, sentence_stats[i].id, sentence_stats[i].name, "CREATIVE_WRITING", cat, "style",
                               NULL, 1, 0, NULL, sentence_stat_match, (void *)&sentence_stats[i], NULL, err,
                               errsz) != 0)
            return -1;
    if (ll_native_add_rule(lang, "STYLE_REPEATED_WORD_RULE_DE", "Wiederholte Worte in aufeinanderfolgenden Sätzen",
                           "STYLE", "Stil", "style", NULL, 1, 0, NULL, repeated_word_match, NULL, NULL, err,
                           errsz) != 0 ||
        ll_native_add_rule(lang, "STYLE_REPEATED_SHORT_SENTENCES", "Stakkato-Sätze", "CREATIVE_WRITING", cat, "style",
                           NULL, 1, 0, NULL, short_sentences_match, NULL, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "STYLE_REPEATED_SENTENCE_BEGINNING", "Subjekt als wiederholter Satzanfang",
                           "CREATIVE_WRITING", cat, "style", NULL, 1, 0, NULL, sentence_beginning_match, NULL, NULL,
                           err, errsz) != 0)
        return -1;
    return 0;
}
