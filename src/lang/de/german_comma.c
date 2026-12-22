#include "lang/de/german_native.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Port of MissingCommaRelativeClauseRule. */

typedef struct {
    ll_de_view view;
    const ll_token *t;
    size_t n;
} ctx;

static int is(const ll_token *t, const char *word) { return strcmp(t->text, word) == 0; }

static int is_separator(const char *s) {
    static const char *const marks[] = {",", ";", ".", ":", "?", "•", "!", "-", "–", "—",  "’",   "'",
                                        "\"", "„", "“", "”", "…", "»", "«", "‚", "‘", "›",  "‹",   "(",
                                        ")", "/", "[", "]", "und", "oder", NULL};
    return ll_de_equals_any(s, marks);
}

/* ---- Tags ---- */

/* Alternatives of getGender(); 0 matches everything. */
enum { SIN_FEM = 1, SIN_MAS = 2, SIN_NEU = 4, PLU = 8 };

static int contains_gender(const char *s, unsigned gender) {
    return gender == 0 || ((gender & SIN_FEM) && strstr(s, "SIN:FEM")) || ((gender & SIN_MAS) && strstr(s, "SIN:MAS")) ||
           ((gender & SIN_NEU) && strstr(s, "SIN:NEU")) || ((gender & PLU) && strstr(s, "PLU"));
}

static unsigned get_gender(const ll_token *t) {
    return (ll_de_tok_pos_part(t, ":SIN:FEM") ? SIN_FEM : 0u) | (ll_de_tok_pos_part(t, ":SIN:MAS") ? SIN_MAS : 0u) |
           (ll_de_tok_pos_part(t, ":SIN:NEU") ? SIN_NEU : 0u) | (ll_de_tok_pos_part(t, ":PLU") ? PLU : 0u);
}

/* "(prefix|...).*gender.*" */
static int has_gender(const ll_token *t, const char *const *prefixes, unsigned gender) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *pos = t->readings[i].pos;
        for (const char *const *p = prefixes; pos && *p; p++)
            if (ll_de_starts(pos, *p) && contains_gender(pos + strlen(*p), gender)) return 1;
    }
    return 0;
}
#define HAS_GENDER(t, gender, ...) has_gender(t, (const char *const[]){__VA_ARGS__, NULL}, gender)

static int starts_any(const ll_token *t, const char *const *prefixes) {
    for (; *prefixes; prefixes++)
        if (ll_de_tok_pos(t, *prefixes)) return 1;
    return 0;
}
#define STARTS_ANY(t, ...) starts_any(t, (const char *const[]){__VA_ARGS__, NULL})

static int has_noun(const ll_token *t, unsigned gender) { return HAS_GENDER(t, gender, "SUB:", "EIG:"); }

/* "VER:.*part.*" */
static int is_verb_with(const ll_token *t, const char *part) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].pos && ll_de_starts(t->readings[i].pos, "VER:") && strstr(t->readings[i].pos + 4, part))
            return 1;
    return 0;
}
static int is_infinitive(const ll_token *t) { return is_verb_with(t, "INF"); }
static int is_modal_or_aux(const ll_token *t) { return STARTS_ANY(t, "VER:MOD", "VER:AUX"); }

/* "(VER:[1-3]:|VER:.*:[1-3]:).*" */
static int is_finite(const ll_token *t) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *pos = t->readings[i].pos;
        if (!pos || !ll_de_starts(pos, "VER:")) continue;
        for (const char *p = pos + 3; (p = strchr(p, ':')); p++)
            if (p[1] >= '1' && p[1] <= '3' && p[2] == ':') return 1;
    }
    return 0;
}

/* ---- Verbs ---- */

/* The verbs of a clause. */
typedef struct {
    size_t first[3], last; /* the first three and the last one */
    size_t n;
} verbs;

static int is_verb(ctx *c, size_t i) {
    const ll_token *t = &c->t[i];
    return is_finite(t) && !STARTS_ANY(t, "ZAL", "ADJ", "ADV", "ART", "SUB", "PRO:POS", "PRP") &&
           (!ll_de_tok_pos(t, "VER:INF:") || !is(&c->t[i - 1], "zu")) && !ll_de_immune(&c->view, i);
}

static verbs find_verbs(ctx *c, size_t from, size_t to) {
    verbs v = {{0}, 0, 0};
    for (size_t i = from; i < to; i++) {
        if (!is_verb(c, i)) continue;
        if (ll_de_tok_pos(&c->t[i], "PA")) {
            unsigned gender = get_gender(&c->t[i]);
            size_t j = i + 1;
            while (j < to && HAS_GENDER(&c->t[j], gender, "ADJ:", "PA1:", "PA2:")) j++;
            if (j >= c->n || has_noun(&c->t[j], gender) || ll_de_tok_unknown(&c->t[j])) continue;
        }
        if (v.n < 3) v.first[v.n] = i;
        v.last = i;
        v.n++;
    }
    return v;
}

static int is_any_verb(const ctx *c, size_t i) {
    if (ll_de_tok_pos(&c->t[i], "VER:")) return 1;
    return i + 1 < c->n && ((is(&c->t[i], "zu") && ll_de_tok_pos(&c->t[i + 1], "VER:INF:")) ||
                            (ll_de_tok_pos_is(&c->t[i], "NEG") && ll_de_tok_pos(&c->t[i + 1], "VER:")));
}

static size_t next_separator(const ctx *c, size_t i) {
    while (i < c->n && !is_separator(c->t[i].text)) i++;
    return i < c->n ? i : c->n - 1;
}

/* The last verb of the subclause that may be in the range; 0 if there is none. */
static size_t find_subclause(ctx *c, size_t from, size_t to) {
    static const char *const words[] = {"wer", "wo", "wohin", NULL};
    const ll_token *t = c->t;
    verbs v = find_verbs(c, from, to);
    const size_t *f = v.first;
    if (v.n == 1 && to + 2 < c->n && f[0] == to - 1) {
        size_t next = find_verbs(c, to + 1, next_separator(c, to + 1)).n;
        int conjunction = ll_de_tok_pos_is(&t[from], "KON:UNT") || ll_de_fold_any(t[from].text, words);
        return next > (conjunction ? 1u : 0u) ? f[0] : 0;
    }
    if (v.n == 2) {
        if (STARTS_ANY(&t[f[0]], "VER:MOD:", "VER:AUX:") && ll_de_tok_pos(&t[f[1]], "VER:INF:")) return f[0];
        if (ll_de_tok_pos(&t[f[0]], "VER:AUX:") && ll_de_tok_pos(&t[f[1]], "VER:PA2:")) return 0;
        if (to + 1 == c->n && f[0] + 2 == to && ll_de_tok_pos(&t[f[0]], "VER:INF:") &&
            ll_de_tok_pos(&t[f[1]], "VER:MOD:"))
            return 0;
    }
    if (v.n == 3 && ll_de_tok_pos(&t[f[0]], "VER:MOD:") &&
        ((STARTS_ANY(&t[f[2] - 1], "VER:INF:", "VER:PA2:") && ll_de_tok_pos(&t[f[2]], "VER:INF:")) ||
         (is(&t[f[1] - 1], "weder") && ll_de_tok_pos(&t[f[1]], "VER:INF:") && is(&t[f[2] - 1], "noch"))))
        return 0;
    return v.n > 1 ? v.last : 0;
}

/* ---- Pronouns ---- */

static int is_pronoun(const ctx *c, size_t i) {
    static const char *const words[] = {"dem", "den",     "der",    "die",     "das",     "denen",  "dessen",
                                        "deren", "welche", "welchem", "welcher", "welches", "wessen", "was", NULL};
    return ll_de_equals_any(c->t[i].text, words) && !is(&c->t[i - 1], "sowie");
}

/* There is a noun for the pronoun. */
static int has_antecedent(const ctx *c, unsigned gender, size_t from, size_t to) {
    for (size_t i = to; i-- > from;) {
        int match = gender ? has_noun(&c->t[i], gender) : HAS_GENDER(&c->t[i], SIN_NEU, "PRO:DEM:");
        if (match && (i != 1 || !ll_de_tok_pos(&c->t[i], "VER:"))) return 1;
    }
    return 0;
}

static int is_article_without_noun(const ctx *c, unsigned gender, size_t i) {
    return ll_de_tok_pos(&c->t[i], "VER:") && HAS_GENDER(&c->t[i - 1], gender, "ADJ:", "PA1:", "PA2:", "PRO:POS:");
}

static size_t skip_noun(const ctx *c, size_t i, size_t to) {
    unsigned gender = get_gender(&c->t[i]);
    for (i++; i < to; i++)
        if (has_noun(&c->t[i], gender)) return i;
    return 0;
}

static size_t skip_to_noun(const ctx *c, unsigned gender, size_t i, size_t to) {
    if (i + 1 < c->n && HAS_GENDER(&c->t[i + 1], gender, "PA1:", "PA2:")) return i + 1;
    for (i++; i < to; i++) {
        if (HAS_GENDER(&c->t[i], gender, "ADJ:", "PA1:", "PA2:") || ll_de_tok_unknown(&c->t[i])) return i;
        if (ll_de_tok_pos(&c->t[i], "ART") && !(i = skip_noun(c, i, to))) return 0;
    }
    return 0;
}

/* The word at from is an article, not a pronoun. */
static int is_article(const ctx *c, unsigned gender, size_t from, size_t to) {
    if (!gender) return 0;
    for (size_t i = from + 1; i < to; i++) {
        const ll_token *t = &c->t[i];
        if (has_noun(t, gender) || ll_de_tok_unknown(t)) return 1;
        if (!ll_de_tok_pos(t, "ART") &&
            (STARTS_ANY(t, "ZAL", "PRP:", "KON:", "ADV:", "ADJ:PRD:") ||
             HAS_GENDER(t, gender, "ADJ:", "PA1:", "PA2:", "PRO:POS:", "PRO:DEM:", "PRO:IND:")))
            continue;
        if (is_article_without_noun(c, gender, i)) return 1;
        i = skip_to_noun(c, gender, i, to);
        if (i == 0) return 0;
    }
    return to < c->n && is_article_without_noun(c, gender, to);
}

static size_t missing_comma_in_front(ctx *c, size_t from, size_t last_verb) {
    for (size_t i = from; i + 1 < last_verb; i++) {
        if (!is_pronoun(c, i)) continue;
        unsigned gender = get_gender(&c->t[i]);
        if (!is_any_verb(c, i + 1) && has_antecedent(c, gender, from, i) && !is_article(c, gender, i, last_verb) &&
            !ll_de_immune(&c->view, i))
            return i;
    }
    return 0;
}

/* ---- Comma behind the clause ---- */

static int is_separator_or_infinitive(const ctx *c, size_t i) {
    if (i >= c->n) return 1;
    return is_separator(c->t[i].text) || ll_de_tok_pos(&c->t[i], "VER:INF") ||
           (i + 1 < c->n && is(&c->t[i], "zu") && is_infinitive(&c->t[i + 1]));
}

/* "(VER:.*INF|.*PA[12]:).*" and a verb */
static int are_two_verbs(const ctx *c, size_t a, size_t b) {
    return (is_infinitive(&c->t[a]) || ll_de_tok_pos_part(&c->t[a], "PA1:") || ll_de_tok_pos_part(&c->t[a], "PA2:")) &&
           ll_de_tok_pos(&c->t[b], "VER:");
}

static int is_infinitive_or_participle(const ll_token *t) { return is_infinitive(t) || STARTS_ANY(t, "VER:PA1", "VER:PA2"); }

static int are_three_verbs(const ctx *c, size_t first, size_t last) {
    return STARTS_ANY(&c->t[first], "VER:AUX", "VER:INF", "VER:PA1", "VER:PA2") &&
           is_infinitive_or_participle(&c->t[first + 1]) && is_modal_or_aux(&c->t[last]);
}

static int are_four_verbs(const ctx *c, size_t first, size_t last) {
    return ll_de_tok_pos_part(&c->t[first], "KJ2") && ll_de_tok_pos_part(&c->t[first + 1], "PA2") &&
           is_infinitive_or_participle(&c->t[first + 2]) && is_modal_or_aux(&c->t[last]);
}

static int is_conjunction_after_verb(const ctx *c, size_t i, size_t to) {
    if (i + 1 >= c->n || !is_modal_or_aux(&c->t[i]) || !STARTS_ANY(&c->t[i + 1], "KON", "PRP")) return 0;
    if (i + 3 == to) return 1;
    for (i += 2; i < to; i++)
        if (STARTS_ANY(&c->t[i], "SUB", "PRO:PER")) return 1;
    return 0;
}

/* "arbeiten als schlafen" */
static int is_special_pair(const ctx *c, size_t a, size_t b) {
    return a + 3 >= b && a + 2 < c->n && is_infinitive(&c->t[a]) && (is(&c->t[a + 1], "als") || is(&c->t[a + 1], "noch")) &&
           is_infinitive(&c->t[a + 2]) && (a + 2 == b || are_two_verbs(c, b - 1, b));
}

static int is_perfect(const ctx *c, size_t a, size_t b) {
    return ll_de_tok_pos(&c->t[a], "VER:AUX:") && (is_infinitive(&c->t[b]) || is_verb_with(&c->t[b], "PA2"));
}

static int is_special_infinitive(const ctx *c, size_t a, size_t b, size_t from) {
    if (!ll_de_tok_pos(&c->t[a], "VER:INF")) return 0;
    for (size_t i = a; --i > from;)
        if (ll_de_tok_pos(&c->t[i], "ART")) return skip_noun(c, i, b) > 0;
    return 0;
}

/* The word that needs a comma behind it; 0 if there is none. */
static size_t comma_behind(const ctx *c, const verbs *v, size_t from, size_t to) {
    const ll_token *t = c->t;
    size_t a = v->first[0], b = v->first[1], d = v->first[2], result = a, last = 0;
    if (v->n == 1) return a + 1 >= c->n || is_separator(t[a + 1].text) ? 0 : a;
    if (v->n == 2) {
        last = b;
        if (is_special_pair(c, a, b)) {
            result = b;
        } else if (a + 1 == b && are_two_verbs(c, a, b)) {
            if (is_conjunction_after_verb(c, b, to)) return 0;
            result = b;
        } else if ((a + 2 == b && are_three_verbs(c, a, b)) || STARTS_ANY(&t[a], "PA2:", "VER:PA2") ||
                   is_perfect(c, a, b) || (is(&t[b - 1], "zu") && is_infinitive(&t[b])) ||
                   is_special_infinitive(c, a, b, from)) {
            result = b;
        }
    } else if (v->n == 3) {
        last = d;
        if (((ll_de_tok_pos_part(&t[a], "PA1:") || ll_de_tok_pos_part(&t[a], "PA2:")) && is_infinitive(&t[d - 1])) ||
            (a + 2 == d ? are_three_verbs(c, a, d)
             : a + 3 == d && are_four_verbs(c, a, d)
                 ? 1
                 : ll_de_tok_pos(&t[d], "VER:MOD:") && is_special_pair(c, a, b)))
            result = d;
        else if (is_infinitive(&t[b]) && is_perfect(c, a, d))
            result = b;
    }
    return result != a && is_separator_or_infinitive(c, last + 1) ? 0 : result;
}

static size_t missing_comma_behind(ctx *c, size_t front, size_t from, size_t to) {
    for (size_t i = from; i < to; i++) {
        if (!is_pronoun(c, i)) continue;
        verbs v = find_verbs(c, i, to);
        if (v.n == 0) continue;
        unsigned gender = get_gender(&c->t[i]);
        if (!is_any_verb(c, i + 1) && has_antecedent(c, gender, front, i - 1) && !is_article(c, gender, i, v.last))
            return comma_behind(c, &v, i, to);
    }
    return 0;
}

/* The personal pronoun after the verb agrees with it. */
static int is_verb_pronoun_pair(const ctx *c, size_t i) {
    const ll_token *pronoun = &c->t[i + 1];
    if (!ll_de_tok_pos_part(pronoun, "PRO:PER:") && !ll_de_tok_pos(pronoun, "IND:")) return 0;
    int singular = ll_de_tok_pos_part(pronoun, ":SIN"), plural = ll_de_tok_pos_part(pronoun, ":PLU");
    if (!singular && !plural) return ll_de_tok_pos(&c->t[i], "VER:");
    return (singular && is_verb_with(&c->t[i], "SIN")) || (plural && is_verb_with(&c->t[i], "PLU"));
}

/* ---- Matches ---- */

static char *format(const char *fmt, const char *a, const char *b, const char *d) {
    size_t len = strlen(fmt) + strlen(a) + strlen(b) + strlen(d) + 1;
    char *s = (char *)malloc(len);
    if (s) snprintf(s, len, fmt, a, b, d);
    return s;
}

static int push_behind(const ctx *c, ll_rule *rule, size_t i, ll_rule_match_vec *out) {
    static const char *const formats[3] = {"%s, %s %s,", "%s %s %s,", "%s %s, %s"};
    const ll_token *t = c->t;
    int pair = is_verb_pronoun_pair(c, i), n = pair ? 3 : 1, rc = 0;
    char *sugs[3] = {0};
    for (int k = 0; k < n; k++) {
        sugs[k] = pair ? format(formats[k], t[i - 1].text, t[i].text, t[i + 1].text)
                       : format("%s, %s%s", t[i].text, t[i + 1].text, "");
        if (!sugs[k]) rc = -1;
    }
    if (rc == 0)
        rc = ll_native_push_match(out, rule, t[pair ? i - 1 : i].start, t[i + 1].end,
                                  pair ? "Sollten Sie hier ein Komma einfügen oder zwei?"
                                       : "Sollten Sie hier ein Komma einfügen?",
                                  "", (const char *const *)sugs, (size_t)n);
    for (int k = 0; k < n; k++) free(sugs[k]);
    return rc;
}

static int push_in_front(ctx *c, ll_rule *rule, size_t i, ll_rule_match_vec *out) {
    const ll_token *t = c->t;
    int preposition = i >= 2 && ll_de_tok_pos(&t[i - 1], "PRP:") && !ll_de_immune(&c->view, i - 1);
    size_t from = i - (preposition ? 2 : 1);
    char *sug = preposition ? format("%s, %s %s", t[from].text, t[i - 1].text, t[i].text)
                            : format("%s, %s%s", t[from].text, t[i].text, "");
    const char *sugs[1] = {sug};
    int rc = sug ? ll_native_push_match(
                       out, rule, t[from].start, t[i].end,
                       "Sowohl angehängte als auch eingeschobene Relativsätze werden durch Kommas vom Hauptsatz getrennt.",
                       "", sugs, 1)
                 : -1;
    free(sug);
    return rc;
}

static int comma_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text, int behind,
                       ll_rule_match_vec *out) {
    ctx c = {0};
    if (n_tokens <= 1) return 0;
    if (ll_de_view_init(&c.view, lang, LL_DE_AP_RELATIVE_CLAUSE, tokens, n_tokens, text) != 0) return -1;
    c.t = c.view.t;
    c.n = c.view.n;
    size_t from = is_separator(c.t[1].text) ? 2 : 1, front = from;
    int rc = 0;
    if (behind) from = next_separator(&c, from) + 1;
    while (from < c.n && rc == 0) {
        size_t to = next_separator(&c, from), last_verb = find_subclause(&c, from, to);
        size_t i = last_verb == 0 ? 0
                   : behind       ? missing_comma_behind(&c, front, from, to)
                                  : missing_comma_in_front(&c, from, last_verb);
        if (i > 0 && !(behind && i + 1 >= c.n)) rc = behind ? push_behind(&c, rule, i, out) : push_in_front(&c, rule, i, out);
        front = from;
        from = to + 1;
    }
    ll_de_view_free(&c.view);
    return rc;
}

static int in_front_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                          ll_rule_match_vec *out) {
    return comma_match(lang, rule, tokens, n_tokens, text, 0, out);
}

static int behind_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                        ll_rule_match_vec *out) {
    return comma_match(lang, rule, tokens, n_tokens, text, 1, out);
}

int ll_german_comma_rules_init(ll_language *lang, char *err, size_t errsz) {
    if (ll_native_add_rule(lang, "COMMA_IN_FRONT_RELATIVE_CLAUSE", "Fehlendes Komma vor Relativsatz",
                           "HILFESTELLUNG_KOMMASETZUNG", "Kommasetzung", "uncategorized", NULL, 0, 0, in_front_match,
                           NULL, NULL, NULL, err, errsz) != 0)
        return -1;
    return ll_native_add_rule(lang, "COMMA_BEHIND_RELATIVE_CLAUSE", "Fehlendes Komma nach Relativsatz",
                              "HILFESTELLUNG_KOMMASETZUNG", "Kommasetzung", "uncategorized", NULL, 0, 0, behind_match,
                              NULL, NULL, NULL, err, errsz);
}
