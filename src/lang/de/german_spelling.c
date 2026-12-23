/* GermanSpellerRule (GERMAN_SPELLER_RULE and its Austrian and Swiss variants):
 * Hunspell decides which words are misspelled, plus a compound check of its
 * own; Morfologik and the compound splitter make the suggestions. */
#include "lang/de/german.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LL_DE_TABLES
#include "lang/de/german_spelling_data.inc"
#undef LL_DE_TABLES

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define NNBSP "\xE2\x80\xAF"
#define MAX_TOKEN_LENGTH 200
#define MAX_SUGGESTIONS 20

/* Patterns that LanguageTool writes inline. */
#define LL_DE_INLINE_PATTERNS                                                                   \
    X(R_SCHAF_END, "schaf$")                                                                    \
    X(R_SCHAFS_END, "schafs$")                                                                  \
    X(R_SCHAFEN_END, "schafen$")                                                                \
    X(R_ELATIVE, "^(bitter|dunkel|erz|extra|früh|gemein|hyper|lau|mega|minder|stock|"           \
                 "super|tod|ultra|ur)")                                                         \
    X(R_MITARBEITENDE, "mitarbeitenden?")                                                       \
    X(R_BINNEN_I, "((?<=(\\w))In)")                                                             \
    X(R_GENDER_IN, "[\\*:_/]in")                                                                \
    X(R_ELKEIT, "el[hk]eit$")                                                                   \
    X(R_ALLMAEHLICH, "llmähll?i(g|ch)")                                                         \
    X(R_MAYONNAISE, "a[jy]onn?[äe]se")                                                          \
    X(R_RESERVIERUNG, "es(a|er)[vw]i[he]?rung")                                                 \
    X(R_PROFESSIONELL, "roff?ess?ion([äe])h?l{1,2}")                                            \
    X(R_DIAGNOSTIZIER, "gno[sz]ier")                                                            \
    X(R_MASSNAHME, "a(ss|ß)name")                                                               \
    X(R_DIRECTION_ADJ, "\\A.+ische?[mnrs]?\\z")                                                 \
    X(R_ADJ_SUFFIX, "")

typedef enum {
#define X(name, pattern) P_##name,
#define LL_DE_PATTERNS
#include "lang/de/german_spelling_data.inc"
    LL_DE_INLINE_PATTERNS
#undef X
    N_PATTERNS
} pattern_id;

static const char *const pattern_text[] = {
#define X(name, pattern) pattern,
#include "lang/de/german_spelling_data.inc"
    LL_DE_INLINE_PATTERNS
#undef X
#undef LL_DE_PATTERNS
};

typedef struct {
    char kind; /* '=', 'F' or 'O', see german_spelling_data.inc */
    int upper;
    const char *a, *b;
    ll_regex *re;
} suggestion_op;

typedef struct {
    const char *literal; /* or re */
    ll_regex *re;
    suggestion_op *ops;
    size_t n_ops;
} additional_rule;

/* A line of the spelling files with more than one token. */
typedef struct phrase {
    struct phrase *next; /* with the same first token */
    size_t n;
    const char *tokens[];
} phrase;

typedef struct {
    ll_regex *patterns[N_PATTERNS];
    ll_regex *prevent[COUNT(de_prevent_patterns)];
    additional_rule additional[COUNT(de_additional)];
    ll_strmap only, no_suggest;
    ll_strmap ignored_in_compounds; /* "word-*" lines */
    char **prohibited_starts, **prohibited_ends;
    size_t n_starts, n_ends;
    char **sorted_ignored; /* copies of the keys of ignore_words, in order */
    size_t n_sorted;
    ll_strmap phrases; /* first token -> phrase */
    ll_strmap infix_s, verb_stems, verb_prefixes, other_prefixes, old_spelling;
} spelling_state;

/* Everything a call needs; strings live in the arena until it ends. */
typedef struct {
    ll_language *lang;
    ll_german *g;
    ll_spelling_rule *rule;
    spelling_state *s;
    ll_arena mem;
} ctx;

/* ------------------------------------------------------------------ */
/* Strings and word lists                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    const char **items;
    size_t n, cap;
} list;

static void push(ctx *c, list *l, const char *s) {
    if (!s) return;
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 8;
        const char **items = (const char **)ll_arena_alloc(&c->mem, cap * sizeof(*items));
        if (!items) return;
        if (l->n) memcpy(items, l->items, l->n * sizeof(*items));
        l->items = items;
        l->cap = cap;
    }
    l->items[l->n++] = s;
}

static void insert(ctx *c, list *l, size_t at, const char *s) {
    size_t n = l->n;
    push(c, l, s);
    if (l->n == n) return;
    memmove(l->items + at + 1, l->items + at, (n - at) * sizeof(*l->items));
    l->items[at] = s;
}

static void remove_at(list *l, size_t at) {
    memmove(l->items + at, l->items + at + 1, (l->n - at - 1) * sizeof(*l->items));
    l->n--;
}

static int has(const list *l, const char *s) {
    for (size_t i = 0; i < l->n; i++)
        if (strcmp(l->items[i], s) == 0) return 1;
    return 0;
}

/* Moves a malloc'd string to the arena; "" if it is NULL. */
static const char *keep(ctx *c, char *s) {
    char *r = s ? ll_arena_strdup(&c->mem, s) : NULL;
    free(s);
    return r ? r : "";
}

static void keep_all(ctx *c, list *out, ll_strvec *v) {
    for (size_t i = 0; i < v->n; i++) push(c, out, ll_arena_strdup(&c->mem, v->items[i]));
    ll_strvec_free(v);
}

static const char *sub(ctx *c, const char *s, size_t n) {
    char *r = ll_arena_strndup(&c->mem, s, n);
    return r ? r : "";
}

static const char *cat(ctx *c, const char *a, const char *b, const char *d) {
    size_t x = strlen(a), y = strlen(b), z = strlen(d);
    char *r = (char *)ll_arena_alloc(&c->mem, x + y + z + 1);
    if (!r) return "";
    memcpy(r, a, x);
    memcpy(r + x, b, y);
    memcpy(r + x + y, d, z + 1);
    return r;
}

static const char *upper_first(ctx *c, const char *s) { return keep(c, ll_utf8_upper_first(s)); }
static const char *lower_first(ctx *c, const char *s) { return keep(c, ll_utf8_lower_first(s)); }
static const char *lower(ctx *c, const char *s) { return keep(c, ll_utf8_tolower(s)); }

/* StringUtils.uncapitalize()/capitalize(): the first character only, whatever it is. */
static const char *change_first(ctx *c, const char *s, int up) {
    uint32_t cp = 0;
    size_t n = *s ? ll_utf8_decode(s, &cp) : 0;
    if (!n || !ll_utf8_is_letter(cp)) return s;
    return up ? upper_first(c, s) : lower_first(c, s);
}

static const char *remove_end(ctx *c, const char *s, const char *end) {
    return ll_de_ends(s, end) ? sub(c, s, strlen(s) - strlen(end)) : s;
}

static const char *cut_dot(ctx *c, const char *s) { return remove_end(c, s, "."); }
static const char *no_hyphen(ctx *c, const char *s) { return remove_end(c, s, "-"); }
static const char *no_s_hyphen(ctx *c, const char *s) { return remove_end(c, no_hyphen(c, s), "s"); }

static const char *replace_once(ctx *c, const char *s, const char *from, const char *to) {
    const char *at = strstr(s, from);
    return at ? cat(c, sub(c, s, (size_t)(at - s)), to, at + strlen(from)) : s;
}

static const char *replace_each(ctx *c, const char *s, const char *from, const char *to) {
    const char *r = "", *at;
    for (; (at = strstr(s, from)); s = at + strlen(from)) r = cat(c, r, sub(c, s, (size_t)(at - s)), to);
    return *r ? cat(c, r, s, "") : s;
}

/* String.split() with a one-byte separator: no empty strings at the end. */
static list split(ctx *c, const char *s, char sep) {
    list r = {0};
    const char *p = s, *at;
    for (; (at = strchr(p, sep)); p = at + 1) push(c, &r, sub(c, p, (size_t)(at - p)));
    push(c, &r, sub(c, p, strlen(p)));
    while (r.n > 1 && !*r.items[r.n - 1]) r.n--;
    return r;
}

static const char *join(ctx *c, const list *l) {
    const char *r = "";
    for (size_t i = 0; i < l->n; i++) r = cat(c, r, l->items[i], "");
    return r;
}

static int is(const ctx *c, pattern_id id, const char *s) { return ll_regex_match(c->s->patterns[id], s); }

static const char *replace_first(ctx *c, pattern_id id, const char *s, const char *with) {
    return keep(c, ll_regex_replace_first(c->s->patterns[id], s, with));
}

static int in_set(const ll_strmap *m, const char *s) { return m->cap && ll_strmap_get(m, s) != NULL; }
static int spells(const ctx *c, const char *s) { return ll_hunspell_spell(c->lang->hunspell, s); }

/* ------------------------------------------------------------------ */
/* Tagger                                                             */
/* ------------------------------------------------------------------ */

/* Some reading of the word has a tag that starts with prefix. */
static int tagged(ctx *c, const char *word, const char *prefix) {
    ll_reading *r = NULL;
    size_t n = 0;
    ll_german_tag_word(c->lang, word, &r, &n);
    int found = 0;
    for (size_t i = 0; i < n && !found; i++) found = r[i].pos && ll_de_starts(r[i].pos, prefix);
    ll_readings_free(r, n);
    return found;
}

static int tagged_or_unknown(ctx *c, const char *word, const char *prefix) {
    ll_reading *r = NULL;
    size_t n = 0;
    ll_german_tag_word(c->lang, word, &r, &n);
    int found = 0, known = 0;
    for (size_t i = 0; i < n; i++) {
        if (!r[i].pos) continue;
        known = 1;
        found |= ll_de_starts(r[i].pos, prefix);
    }
    ll_readings_free(r, n);
    return found || !known;
}

static int is_noun(ctx *c, const char *word) { return tagged(c, word, "SUB:"); }

/* All the readings are nouns. */
static int is_only_noun(ctx *c, const char *word) {
    ll_reading *r = NULL;
    size_t n = 0;
    ll_german_tag_word(c->lang, word, &r, &n);
    int ok = n > 0;
    for (size_t i = 0; i < n; i++) ok &= r[i].pos && ll_de_starts(r[i].pos, "SUB:");
    ll_readings_free(r, n);
    return ok;
}

/* "SUB:.*:INF" */
static int is_noun_infinitive(ctx *c, const char *word) {
    ll_reading *r = NULL;
    size_t n = 0;
    ll_german_tag_word(c->lang, word, &r, &n);
    int found = 0;
    for (size_t i = 0; i < n; i++)
        found |= r[i].pos && ll_de_starts(r[i].pos, "SUB:") && strlen(r[i].pos) >= 8 && ll_de_ends(r[i].pos, ":INF");
    ll_readings_free(r, n);
    return found;
}

/* "EIG:NOM:SIN.+(COU|GEB|STD|WAT)" */
static int is_region(ctx *c, const char *word) {
    static const char *const kinds[] = {"COU", "GEB", "STD", "WAT"};
    ll_reading *r = NULL;
    size_t n = 0;
    ll_german_tag_word(c->lang, word, &r, &n);
    int found = 0;
    for (size_t i = 0; i < n; i++)
        for (size_t k = 0; k < COUNT(kinds); k++)
            found |= r[i].pos && ll_de_starts(r[i].pos, "EIG:NOM:SIN") && strlen(r[i].pos) >= 15 &&
                     ll_de_ends(r[i].pos, kinds[k]);
    ll_readings_free(r, n);
    return found;
}

/* The lemma of the first reading if some reading has a tag with that prefix, or NULL. */
static const char *lemma_of(ctx *c, const char *word, const char *prefix) {
    ll_reading *r = NULL;
    size_t n = 0;
    ll_german_tag_word(c->lang, word, &r, &n);
    const char *lemma = NULL;
    for (size_t i = 0; i < n && !lemma; i++)
        if (r[i].pos && ll_de_starts(r[i].pos, prefix)) lemma = sub(c, r[0].lemma ? r[0].lemma : "", r[0].lemma ? strlen(r[0].lemma) : 0);
    ll_readings_free(r, n);
    return lemma;
}

static const char *noun_lemma(ctx *c, const char *word) {
    const char *lemma = lemma_of(c, upper_first(c, word), "SUB");
    return lemma ? lemma : "";
}

/* ------------------------------------------------------------------ */
/* Which words are accepted                                           */
/* ------------------------------------------------------------------ */

static int is_prohibited(const ctx *c, const char *word) {
    if (in_set(&c->rule->prohibit_words, word)) return 1;
    for (size_t i = 0; i < c->s->n_starts; i++)
        if (ll_de_starts(word, c->s->prohibited_starts[i])) return 1;
    for (size_t i = 0; i < c->s->n_ends; i++)
        if (ll_de_ends(word, c->s->prohibited_ends[i])) return 1;
    return 0;
}

static int has_latin_letter(const char *s) {
    while (*s) {
        uint32_t cp = 0;
        s += ll_utf8_decode(s, &cp);
        if ((cp | 32) >= 'a' && (cp | 32) <= 'z') return 1;
        if (cp >= 0xAA && cp <= 0x2B8 && ll_utf8_is_letter(cp) && cp != 0xB5) return 1;
        if ((cp >= 0x1E00 && cp <= 0x1EFF) || (cp >= 0x2C60 && cp <= 0x2C7F) || (cp >= 0xA722 && cp <= 0xA7FF) ||
            (cp >= 0xFB00 && cp <= 0xFB06) || (cp >= 0xFF21 && cp <= 0xFF3A) || (cp >= 0xFF41 && cp <= 0xFF5A))
            return 1;
    }
    return 0;
}

/* isIgnoredNoCase() */
static int is_ignored(ctx *c, const char *word) {
    return in_set(&c->rule->ignore_words, word) || ll_utf8_len(word) <= 1 || ll_speller_knows(c->lang->personal, word) ||
           (is(c, P_FIRST_UPPER_CASE, word) && in_set(&c->rule->ignore_words, lower(c, word)));
}

/* SpellingCheckRule.ignoreWord(String) */
static int ignore_word(ctx *c, const char *word) {
    if (ll_utf8_len(word) > MAX_TOKEN_LENGTH || !has_latin_letter(word)) return 1;
    int listed = in_set(&c->rule->ignore_words, word) || strcmp(word, "LanguageTool") == 0 ||
                 strcmp(word, "LanguageTooler") == 0;
    return is_ignored(c, ll_de_ends(word, ".") && !listed ? cut_dot(c, word) : word);
}

static int ignored_in_compound(ctx *c, const char *word) {
    return ignore_word(c, word) || in_set(&c->s->ignored_in_compounds, word);
}

static int is_misspelled(ctx *c, const char *word) {
    static const char *const standarte[] = {"Standarte", "Standarten", NULL};
    static const char *const standarten[] = {"Standartenträger", "Standartenführer", NULL};
    if (is(c, P_SCHAF_PATTERN, word) && !is(c, P_SCHAFE_PATTERN, word)) {
        const char *variant = replace_first(c, P_R_SCHAF_END, word, "schaft");
        variant = replace_first(c, P_R_SCHAFS_END, variant, "schaft");
        variant = replace_first(c, P_R_SCHAFEN_END, variant, "schaften");
        if (!is_misspelled(c, variant)) return 1;
    }
    if (ll_de_starts(word, "Spielzug") && !is(c, P_START_WITH_SPIEL, word)) return 1;
    if (ll_de_starts(word, "Standart") && !ll_de_equals_any(word, standarte) && !ll_de_starts_any(word, standarten))
        return 1;
    if (ll_de_ends(word, "schafte") && is(c, P_END_WITH_SCHAFTE, word)) return 1;

    uint32_t cp = 0;
    size_t n = *word ? ll_utf8_decode(word, &cp) : 0;
    int symbol = n && !word[n] && !ll_utf8_is_letter(cp);
    if (!symbol && strcmp(word, "--") != 0 && !spells(c, word) && !ignore_word(c, word)) return 1;
    return is_prohibited(c, cut_dot(c, word));
}

static int needs_fugen_s(const char *word) {
    static const char *const ends[] = {"tum", "ling", "ion", "tät", "keit", "schaft", "sicht", "ung", "en"};
    for (size_t i = 0; i < COUNT(ends); i++)
        if (ll_de_ends(word, ends[i])) return 1;
    return 0;
}

static size_t n_compound_parts(ctx *c, const char *word) {
    ll_strvec v = {0};
    ll_german_split(c->g, word, 1, &v);
    size_t n = v.n;
    ll_strvec_free(&v);
    return n;
}

/* "Stil- und Grammatikprüfung", "Stil-, Text- und Grammatikprüfung" */
static int ignore_by_hanging_hyphen(ctx *c, const list *words, size_t idx) {
    static const char *const between[] = {",",   "/",      "&",    "und", "oder", "bzw.", "beziehungsweise",
                                          "sowie", "statt", NULL};
    const char *next = NULL;
    for (size_t i = idx + 1; i < words->n && !next; i++)
        if (*words->items[i] && !ll_de_ends(words->items[i], "-") && !ll_de_equals_any(words->items[i], between))
            next = words->items[i];
    if (!next) return 0;
    next = cut_dot(c, next);
    if (n_compound_parts(c, next) <= 1 && !(strchr(next, '-') && *next != '-') && !is(c, P_SPECIAL_CASE_THIRD, next))
        return 0;
    const char *word = no_hyphen(c, words->items[idx]);
    if (spells(c, word) || ignored_in_compound(c, word)) return 1;
    const char *without_s = remove_end(c, word, "s");
    return without_s != word && needs_fugen_s(without_s) && spells(c, without_s);
}

/* The length of the longest prefix of word that is in the ignore list, or a
 * prefix of its neighbors there: SpellingCheckRule.startsWithIgnoredWord(). */
static size_t starts_with_ignored(const ctx *c, const char *word) {
    char *const *a = c->s->sorted_ignored;
    size_t len = strlen(word);
    if (ll_utf8_len(word) < 4) return 0;
    while (len > 0) {
        size_t lo = 0, hi = c->s->n_sorted;
        while (lo < hi) { /* first element > word[0..len) */
            size_t mid = (lo + hi) / 2;
            int cmp = strncmp(a[mid], word, len);
            if (cmp > 0 || (cmp == 0 && a[mid][len])) hi = mid;
            else lo = mid + 1;
        }
        if (lo == 0) return 0;
        const char *prev = a[lo - 1];
        size_t n = 0;
        while (n < len && prev[n] && prev[n] == word[n]) n++;
        if (n == len && !prev[n]) break;
        while (n > 0 && ((unsigned char)word[n] & 0xC0) == 0x80) n--;
        len = n;
    }
    return len;
}

static int is_all(const char *s, int upper) {
    if (!*s) return 0;
    while (*s) {
        uint32_t cp = 0;
        s += ll_utf8_decode(s, &cp);
        if (!(upper ? ll_utf8_is_upper(cp) : ll_utf8_is_lower(cp))) return 0;
    }
    return 1;
}

static int ignore_compound_with_ignored_word(ctx *c, const char *word) {
    static const char *const directions[] = {"nord", "west", "ost", "süd", NULL};
    if (!ll_starts_with_uppercase(word) && !ll_de_starts_any(word, directions)) return 0;
    list words = split(c, word, '-');
    if (words.n < 2) {
        size_t end = starts_with_ignored(c, word);
        if (ll_utf8_len_n(word, end) < 3) {
            end = 0;
            for (size_t i = 0; directions[i]; i++)
                if (ll_de_starts(word, directions[i])) end = strlen(directions[i]);
            if (!end) return 0;
        }
        const char *ignored = sub(c, word, end), *rest = cut_dot(c, word + end);
        int noun = is_noun(c, rest) || (!ll_starts_with_uppercase(rest) && is_noun(c, upper_first(c, rest)));
        int directional = is(c, P_DIRECTION, ignored) && (tagged(c, ignored, "ADJ:") || is(c, P_R_DIRECTION_ADJ, rest));
        if (!(directional || noun) || is_all(ignored, 1) || !(is_all(rest, 0) || ll_de_ends(ignored, "-")) ||
            ll_utf8_len(rest) <= 2)
            return 0;
        if (needs_fugen_s(ignored) && *rest == 's') rest++;
        return spells(c, rest) || spells(c, change_first(c, rest, 1));
    }
    const char *first = words.items[0], *last = words.items[words.n - 1];
    size_t len = strlen(word), n_last = strlen(last) + 1;
    const char *strip_first = word + strlen(first) + 1, *strip_last = sub(c, word, len > n_last ? len - n_last : 0);
    list to_check = {0};
    int ignored = 0;
    if (ignored_in_compound(c, strip_first)) { /* "Senioren-Au-pair" */
        ignored = 1;
        if (!ignore_word(c, first)) push(c, &to_check, first);
    } else if (ignored_in_compound(c, strip_last)) { /* "Au-pair-Agentur" */
        ignored = 1;
        if (!ignore_word(c, last)) push(c, &to_check, last);
    } else {
        for (size_t i = 0; i < words.n; i++) {
            if (ignored_in_compound(c, words.items[i])) ignored = 1;
            else push(c, &to_check, words.items[i]);
        }
    }
    for (size_t i = 0; ignored && i < to_check.n; i++)
        if (!spells(c, to_check.items[i])) return 0;
    return ignored;
}

static int ignore_elative(ctx *c, const char *word) {
    const char *rest = replace_first(c, P_R_ELATIVE, word, "");
    return strcmp(rest, word) != 0 && ll_utf8_len(rest) >= 3 && !is_misspelled(c, rest);
}

/* "handlungsartig": a noun and a suffix that makes an adjective */
static int is_missing_adjective(ctx *c, const char *word) {
    if (!is(c, P_missingAdjPattern, word) || !is_misspelled(c, word)) return 0;
    const char *noun = upper_first(c, replace_first(c, P_R_ADJ_SUFFIX, word, ""));
    const char *test = cat(c, noun, "test", ""); /* does Hunspell accept it? takes the infix "s" into account */
    if (!is_misspelled(c, noun)) return !is(c, P_SPECIAL_CASE, noun) && is_only_noun(c, noun) && !is_misspelled(c, test);
    const char *without_s = remove_end(c, noun, "s");
    return without_s != noun && !is_misspelled(c, without_s) && is(c, P_SPECIAL_CASE_WITH_S, noun) &&
           is_only_noun(c, without_s) && !is_misspelled(c, test);
}

/* ignoreWord(List, int) */
static int ignore_word_at(ctx *c, const list *words, size_t idx) {
    static const char *const tel[] = {"stel-", "tel-", NULL};
    static const char *const tel_words[] = {"sat", "stel", "tel", "stels", "tels", NULL};
    const char *word = words->items[idx];
    int after_empty = idx > 0 && !*words->items[idx - 1];
    if (ll_utf8_len(word) > MAX_TOKEN_LENGTH || ignore_word(c, word)) return 1;
    if (idx == 0 && ignore_word(c, change_first(c, word, 0))) return 1;
    int bullet_point = idx == 1 && after_empty && ll_starts_with_uppercase(word) && is_misspelled(c, word) &&
                       !is_misspelled(c, lower(c, word));
    int by_hyphen = 0;
    const char *hyphen = strchr(word, '-');
    if (hyphen && after_empty && ll_de_starts_any(word, tel)) return !is_misspelled(c, hyphen + 1);
    if (hyphen && ll_de_ends(word, "-")) by_hyphen = ignore_by_hanging_hyphen(c, words, idx);
    if (by_hyphen || bullet_point || ignore_compound_with_ignored_word(c, word)) return 1;
    if (strchr(word, '.') && is(c, P_FILE_SUFFIX, word)) return 1;
    if (is_missing_adjective(c, word)) return 1;
    if ((ll_de_ends(word, "mitarbeitende") || ll_de_ends(word, "mitarbeitenden")) &&
        spells(c, replace_first(c, P_R_MITARBEITENDE, word, "mitarbeiter")))
        return 1;
    if (idx + 1 < words->n && !*words->items[idx + 1] && (ll_de_ends(word, ".mp") || ll_de_ends(word, ".woff")))
        return 1;
    return (after_empty && ll_de_equals_any(word, tel_words)) || ignore_elative(c, word);
}

/* ------------------------------------------------------------------ */
/* Compounds that Hunspell does not know                              */
/* ------------------------------------------------------------------ */

static int parts_are_long_enough(const list *parts) {
    static const size_t min_len[] = {3, 4, 4};
    if (parts->n < 2 || parts->n > 3) return 0;
    for (size_t i = 0; i < parts->n; i++)
        if (ll_utf8_len(parts->items[i]) < min_len[i]) return 0;
    return 1;
}

static int is_old_spelling(ctx *c, const list *parts) {
    const ll_strmap *old = &c->s->old_spelling;
    for (size_t i = 0; i < parts->n; i++) {
        const char *part = parts->items[i], *clean = no_s_hyphen(c, part);
        if (in_set(old, upper_first(c, clean)) || in_set(old, lower_first(c, clean))) return 1;
        if (ll_de_ends(part, "s") && (in_set(old, upper_first(c, part)) || in_set(old, lower_first(c, part)))) return 1;
    }
    return 0;
}

static size_t chars(const char *s, size_t n) { /* bytes of the first n characters */
    size_t i = 0;
    uint32_t cp;
    while (n-- > 0 && s[i]) i += ll_utf8_decode(s + i, &cp);
    return i;
}

/* The parts come from the word with "in" instead of the gender sign. */
static int is_valid_gender_neutral(ctx *c, const list *parts, const char *word) {
    size_t start = 0, total = ll_utf8_len(word);
    for (size_t i = 0; i < parts->n; i++) {
        size_t end = start + ll_utf8_len(parts->items[i]);
        const char *from = word + chars(word, start);
        const char *check = sub(c, from, chars(from, end - start));
        if (start > 0 && *check == 'I') return 0;
        if (is(c, P_POTENTIAL_BINNEN_I, check) &&
            (is_misspelled(c, replace_first(c, P_R_BINNEN_I, check, "in")) ||
             (!ll_de_ends(check, "In") && !ll_de_ends(check, "Innen"))))
            return 0;
        if (is(c, P_GENDER_NEUTRAL_SPECIAL_CHRS_SIN, check)) {
            if (is_misspelled(c, replace_first(c, P_R_GENDER_IN, check, "in"))) return 0;
            end++;
        }
        if (is(c, P_GENDER_NEUTRAL_SPECIAL_CHRS_PLU, check)) {
            if (end < total) {
                end++;
                check = sub(c, from, chars(from, end - start));
            }
            if (is_misspelled(c, replace_first(c, P_R_GENDER_IN, check, "in")) ||
                (!ll_de_ends(check, "in") && !ll_de_ends(check, "innen")))
                return 0;
        }
        if (is(c, P_GENDER_NEUTRAL_SLASH_HYPHEN, check)) {
            if (end + 1 < total) {
                end += 2;
                check = sub(c, from, chars(from, end - start));
            }
            if (is_misspelled(c, replace_once(c, check, "/-in", "in")) ||
                (!ll_de_ends(check, "in") && !ll_de_ends(check, "innen")))
                return 0;
        }
        start = end;
    }
    return 1;
}

static int needs_infix_s(ctx *c, const char *word) {
    return (is(c, P_INFIX_S_SUFFIXES, word) && tagged(c, word, "SUB:NOM:SIN:FEM")) || in_set(&c->s->infix_s, word);
}

static int needs_plural(ctx *c, const char *lemma) {
    return is(c, P_NEEDS_TO_BE_PLURAL, lemma) ||
           (ll_de_ends(lemma, "e") && tagged(c, upper_first(c, lemma), "SUB:NOM:SIN:FE") &&
            !is(c, P_SUBNOMPLUFEM_EXCEPTIONS, lemma)) ||
           is(c, P_PERSON_SUFFIXES, lemma);
}

static int is_verb_stem(ctx *c, const char *word) { return in_set(&c->s->verb_stems, lower_first(c, word)); }
static int is_other_prefix(ctx *c, const char *word) { return in_set(&c->s->other_prefixes, lower_first(c, word)); }

static const char *second_part_lemma(ctx *c, const char *part2) {
    const char *part = no_hyphen(c, part2), *lemma = noun_lemma(c, part);
    return !*lemma && ll_de_ends(part, "s") ? noun_lemma(c, no_s_hyphen(c, part2)) : lemma;
}

/* "Arbeitgeber", but "Arbeitszeit" */
static int check_infix_s(ctx *c, const char *part1, const char *part2) {
    static const struct {
        const char *part1;
        pattern_id part2;
    } pairs[] = {{"Link", P_LINK_COMP},       {"Links", P_LINKS_COMP},     {"Recht", P_RECHT_COMP},
                 {"Rechts", P_RECHTS_COMP},   {"Verband", P_VERBAND_COMP}, {"Verbands", P_VERBANDS_COMP}};
    const char *lemma = lower_first(c, second_part_lemma(c, part2));
    if (strcmp(part1, "Arbeit") == 0) return is(c, P_ARBEIT_COMP, part2);
    if (strcmp(part1, "Arbeits") == 0) return !is(c, P_ARBEIT_COMP, part2);
    for (size_t i = 0; i < COUNT(pairs); i++)
        if (strcmp(part1, pairs[i].part1) == 0) return is(c, pairs[i].part2, lemma);
    if (is(c, P_WOCHENTAGE, part1)) return is(c, P_WOCHENTAG_COMP, lemma);
    return is(c, P_WOCHENTAGE_S, part1) && !is(c, P_WOCHENTAG_COMP, lemma);
}

static int check_confusion(ctx *c, const char *part1, const char *part2) {
    const char *lemma = lower_first(c, noun_lemma(c, no_hyphen(c, part2)));
    if (strcmp(part1, "Bad") == 0) return is(c, P_BACH_COMP, lemma) || is(c, P_BAD_COMP, lemma);
    if (strcmp(part1, "Bade") == 0) return !is(c, P_BAD_COMP, lemma);
    if (strcmp(part1, "Wider") == 0) return is(c, P_WIDER_COMP, lemma);
    return strcmp(part1, "Wieder") == 0 && !is(c, P_WIDER_COMP, lemma);
}

static int check_plural(ctx *c, const char *part1, const char *part2) {
    const char *lemma = second_part_lemma(c, part2);
    if (strcmp(part1, "Welt") == 0) return !is(c, P_WELTEN_COMP, lemma);
    if (strcmp(part1, "Welten") == 0) return is(c, P_WELTEN_COMP, lemma);
    if (strcmp(part1, "Wort") == 0) return !is(c, P_WOERTER_COMP, lemma);
    return strcmp(part1, "Wörter") == 0 && is(c, P_WOERTER_COMP, lemma);
}

static int accept_two_parts(ctx *c, const char *part1, const char *part2) {
    const char *up1 = upper_first(c, part1), *up2 = upper_first(c, part2);
    const char *bare1 = no_hyphen(c, part1), *low1 = lower_first(c, part1), *low2 = lower_first(c, part2);
    if (is(c, P_INVALID_COMP_PART_1, lower_first(c, bare1)) || is(c, P_INVALID_COMP_PART_2, low2)) return 0;
    int part2_ok = is_noun(c, up2) && !is_misspelled(c, up2);

    const char *lemma1 = noun_lemma(c, bare1), *without_infix = up1;
    int ends_s = ll_de_ends(bare1, "s");
    if (!*lemma1 && ends_s) {
        lemma1 = noun_lemma(c, no_s_hyphen(c, part1));
        without_infix = remove_end(c, up1, "s");
    }
    lemma1 = lower_first(c, lemma1);
    int singular = tagged(c, without_infix, "SUB:NOM:SIN"), both_numbers = is(c, P_WECHSELNUMERUS, lemma1);
    int plural_needed = needs_plural(c, lemma1);
    if (!singular && !plural_needed && !both_numbers && tagged(c, without_infix, "SUB:NOM:PLU") &&
        !is_region(c, without_infix) && (!is_noun_infinitive(c, up2) || is(c, P_SUBINF_SINGULAR_OBJECT, low2)) &&
        !is(c, P_WECHSELINFIX, lower_first(c, remove_end(c, lemma1, "s"))))
        return 0;
    if (plural_needed && singular) return 0;
    if (both_numbers && !check_plural(c, part1, part2)) return 0;
    if (is(c, P_WECHSELINFIX, low1)) return check_infix_s(c, part1, part2);
    if (is(c, P_CONFUSED_PREFIXES, low1) && part2_ok) return check_confusion(c, part1, part2);
    if (!part2_ok) return 0;

    int nominative = tagged(c, up1, "SUB:NOM") || is_verb_stem(c, part1);
    if (ends_s) {
        const char *noun = no_s_hyphen(c, up1);
        if (nominative && !needs_infix_s(c, remove_end(c, up1, "s"))) return 1;
        if (tagged(c, noun, "SUB:NOM") && needs_infix_s(c, noun)) return 1;
    } else if (nominative && !needs_infix_s(c, up1)) {
        return 1;
    }
    const char *abbreviation = no_s_hyphen(c, part1);
    if ((ll_is_all_uppercase(abbreviation) && !is_misspelled(c, abbreviation)) || is_other_prefix(c, part1)) return 1;
    return is_region(c, part1) && !is(c, P_CITIES_EXCEPTIONS, low2); /* "Schwedenreise" */
}

static int accept_three_parts(ctx *c, const char *part1, const char *part2, const char *part3) {
    const char *compound1 = cat(c, part1, part2, ""), *compound2 = cat(c, upper_first(c, part2), part3, "");
    int noun2 = is_noun(c, compound2);
    if (noun2 && is_noun(c, compound1))
        return accept_two_parts(c, part1, no_hyphen(c, part2)) && accept_two_parts(c, part2, part3);
    if (ll_de_ends(compound1, "s") || ll_de_ends(compound1, "s-"))
        return accept_two_parts(c, part1, no_s_hyphen(c, part2)) && accept_two_parts(c, part2, part3);
    if (!noun2) return 0;
    if (is_verb_stem(c, part2) && (in_set(&c->s->verb_prefixes, lower_first(c, part1)) ||
                                   tagged(c, part1, "SUB:NOM:SIN") || is_other_prefix(c, part1)))
        return 1;
    return tagged(c, part1, "SUB:NOM") && is_other_prefix(c, part2);
}

static list compound_parts(ctx *c, const char *word) {
    list parts = {0};
    ll_strvec v = {0};
    ll_german_split(c->g, word, 1, &v);
    if (v.n == 1) {
        ll_strvec_free(&v);
        ll_german_split(c->g, word, 0, &v);
    }
    keep_all(c, &parts, &v);
    for (size_t i = parts.n; i-- > 1;) /* the infix "s" belongs to the part before it */
        if (strcmp(parts.items[i], "s") == 0) {
            parts.items[i - 1] = cat(c, parts.items[i - 1], "s", "");
            remove_at(&parts, i);
        }
    return parts;
}

/* Every part of the splitter, cut at hyphens, with the hyphen after it. */
static list split_at_hyphens(ctx *c, const list *parts, const char *word) {
    list bare = {0}, result = {0};
    for (size_t i = 0; i < parts->n; i++) {
        if (!strchr(parts->items[i], '-')) {
            push(c, &bare, parts->items[i]);
            continue;
        }
        list pieces = split(c, parts->items[i], '-');
        for (size_t k = 0; k < pieces.n; k++) push(c, &bare, pieces.items[k]);
    }
    size_t pos = 0, len = strlen(word);
    for (size_t i = 0; i < bare.n; i++) {
        const char *part = bare.items[i];
        size_t end = pos + strlen(part);
        if (end < len && word[end] == '-') part = cat(c, part, "-", "");
        push(c, &result, part);
        pos += strlen(part);
    }
    return result;
}

/* ignorePotentiallyMisspelledWord() */
static int accept_compound(ctx *c, const char *word) {
    size_t len = ll_utf8_len(word);
    const char *original = cut_dot(c, word);
    uint32_t cp = 0;
    ll_utf8_decode(word, &cp);
    if (len <= 5 || len >= 40 || ll_utf8_is_lower(cp) || is_prohibited(c, word) || is_prohibited(c, original)) return 0;
    if (is(c, P_COMPOUND_TYPOS, word) || is(c, P_COMPOUND_END_TYPOS, word)) return 0;
    const char *bare = replace_first(c, P_GENDER_STAR, original, "in");
    if (is(c, P_CAMEL_CASE, bare)) return 0;
    list parts = compound_parts(c, bare);
    if (strchr(bare, '-')) {
        list pieces = split(c, bare, '-');
        const char *last = pieces.items[pieces.n - 1];
        if (!is_noun(c, last) && is_noun(c, upper_first(c, last))) return 0;
        for (size_t i = 0; i < pieces.n; i++)
            if (is_misspelled(c, pieces.items[i]) && is_misspelled(c, no_s_hyphen(c, pieces.items[i]))) return 0;
        parts = split_at_hyphens(c, &parts, bare);
    }
    if (!parts_are_long_enough(&parts) || is_old_spelling(c, &parts)) return 0;
    if (is(c, P_GENDER2_STAR2, original) && !is_valid_gender_neutral(c, &parts, original)) return 0;
    return parts.n == 2 ? accept_two_parts(c, parts.items[0], parts.items[1])
                        : accept_three_parts(c, parts.items[0], parts.items[1], parts.items[2]);
}

/* ------------------------------------------------------------------ */
/* Suggestions                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    size_t *from; /* byte offset of every word */
    list words;
} word_list;

/* nonWordPattern: anything but letters, "-" and "."; "-" next to a digit. */
static int is_delimiter(uint32_t prev, uint32_t cp, uint32_t next) {
    if (cp == '-') return (prev >= '0' && prev <= '9') || prev == 0xB0 || (next >= '0' && next <= '9');
    return cp != '.' && !ll_utf8_is_letter(cp);
}

/* tokenizeText(): String.split(), which drops the empty strings at the end. */
static word_list tokenize(ctx *c, const char *text) {
    word_list r = {0};
    size_t n = strlen(text), start = 0, n_words = 0;
    r.from = (size_t *)ll_arena_alloc(&c->mem, (n + 1) * sizeof(*r.from));
    if (!r.from) return r;
    uint32_t prev = 0, cp = 0, next = 0;
    for (size_t i = 0; i < n;) {
        size_t len = ll_utf8_decode(text + i, &cp);
        next = 0;
        if (text[i + len]) ll_utf8_decode(text + i + len, &next);
        if (is_delimiter(prev, cp, next)) {
            r.from[r.words.n] = start;
            push(c, &r.words, sub(c, text + start, i - start));
            if (i > start) n_words = r.words.n;
            start = i + len;
        }
        prev = cp;
        i += len;
    }
    r.from[r.words.n] = start;
    push(c, &r.words, sub(c, text + start, n - start));
    if (n > start) n_words = r.words.n;
    r.words.n = n_words ? n_words : n == 0;
    return r;
}

static int accept_suggestion(ctx *c, const char *s) {
    static const char *const ends[] = {
        "roulett", "-s",     " de",     " en",    " Artigen", " Artige", " artigen",  " artiges",  " artiger", " artige", " artig",
        " gen",    " ehe",   " ende",   " enden", " enge",    " förmig", " förmige",  " förmigen", " förmiger", " förmiges"};
    if (strstr(s, "--") || ll_de_starts(s, "Doppel ") || ll_de_starts(s, "Kombi ")) return 0;
    for (size_t i = 0; i < COUNT(ends); i++)
        if (ll_de_ends(s, ends[i])) return 0;
    for (size_t i = 0; i < COUNT(de_prevent_patterns); i++)
        if (ll_regex_match(c->s->prevent[i], s)) return 0;
    return 1;
}

/* MorfologikMultiSpeller.getSuggestions() */
static list similar_words(ctx *c, const char *word) {
    list r = {0};
    ll_weighted_vec v = {0};
    ll_speller_get_suggestions(c->lang->speller, word, 2, &v);
    for (size_t i = 0; i < v.n; i++)
        if (strcmp(v.items[i].word, word) != 0) push(c, &r, ll_arena_strdup(&c->mem, v.items[i].word));
    ll_weighted_vec_free(&v);
    return r;
}

/* CompoundAwareHunspellRule.getCandidates(List): the word with one part corrected. */
static void part_candidates(ctx *c, const list *parts, list *out) {
    for (size_t i = 0; i < parts->n; i++) {
        const char *part = parts->items[i];
        if (spells(c, part)) continue;
        int upper = i > 0 && !ll_starts_with_uppercase(part), append_s = upper && ll_de_ends(part, "s");
        list found = similar_words(c, upper ? upper_first(c, part) : part);
        if (!found.n) found = similar_words(c, upper ? lower_first(c, part) : part);
        if (append_s) { /* maybe an infix: "Dampfschiffahrtskapitän" */
            list more = similar_words(c, remove_end(c, part, "s"));
            for (size_t k = 0; k < more.n; k++) push(c, &found, more.items[k]);
        }
        for (size_t k = 0; k < found.n; k++) {
            const char *s = append_s ? cat(c, found.items[k], "s", "") : found.items[k], *fixed = s;
            if (i > 0 && *part == '-' && part[1]) fixed = cat(c, "-", upper_first(c, s + (*s ? chars(s, 1) : 0)), "");
            else if (i > 0 && !ll_de_ends(parts->items[i - 1], "-")) fixed = lower(c, s);
            list copy = {0};
            for (size_t p = 0; p < parts->n; p++) push(c, &copy, p == i ? fixed : parts->items[p]);
            const char *candidate = join(c, &copy);
            if (!is_misspelled(c, candidate)) push(c, out, candidate);
            if (i + 1 < parts->n && ll_de_ends(part, "s") && ll_de_ends(s, "-")) { /* "Arbeidszimmer" */
                copy.items[i] = no_hyphen(c, s);
                candidate = join(c, &copy);
                if (!is_misspelled(c, candidate)) push(c, out, candidate);
            }
        }
    }
}

static list get_candidates(ctx *c, const char *word) {
    list out = {0};
    ll_german_splits splits = {0};
    ll_german_all_splits(c->g, word, &splits);
    for (size_t i = 0; i < splits.n; i++) {
        list parts = {0}, found = {0};
        for (size_t k = 0; k < splits.items[i].n; k++) push(c, &parts, ll_arena_strdup(&c->mem, splits.items[i].items[k]));
        part_candidates(c, &parts, &found);
        for (size_t k = 0; k < found.n; k++) {
            const char *s = found.items[k];
            if (is(c, P_HYPHENED_UPPER_WORD, s) || is(c, P_HYPHENED_WORD, s) || strstr(s, "-s-")) continue;
            if (ll_de_ends(s, "-") && !ll_de_ends(word, "-")) continue;
            push(c, &out, s);
        }
        if (parts.n != 2) continue;
        const char *a = parts.items[0], *b = parts.items[1], *up = upper_first(c, b);
        push(c, &out, cat(c, a, " ", b));
        if (tagged(c, up, "SUB") || tagged(c, up, "EIG")) push(c, &out, cat(c, a, " ", up));
        if (!ll_de_ends(a, "s")) push(c, &out, cat(c, a, "s", b));
        if (*b == 's') {
            list moved = {0};
            push(c, &moved, cat(c, a, "s", ""));
            push(c, &moved, b + 1);
            part_candidates(c, &moved, &out);
        }
    }
    ll_german_splits_free(&splits);
    return out;
}

/* getCorrectWords() and getFilteredSuggestions() */
static int is_correct_phrase(ctx *c, const char *phrase) {
    list w = tokenize(c, phrase).words;
    for (size_t i = 0; i < w.n; i++)
        if (!spells(c, w.items[i])) return 0;
    if (w.n < 2) return 1;
    const char *a = w.items[0], *b = w.items[1];
    int upper = ll_starts_with_uppercase(a);
    if (upper && ll_starts_with_uppercase(b) && tagged_or_unknown(c, b, "SUB") &&
        (tagged_or_unknown(c, a, "SUB") || tagged(c, a, "ADJ")))
        return 0;
    return !(w.n == 2 && !upper && tagged(c, a, "ADJ:PRD:GRU") && is_noun_infinitive(c, b));
}

static void add_with_punctuation(ctx *c, const char *punctuation, const char *word, list *out) {
    if (!ll_de_ends(word, punctuation)) return;
    list l = similar_words(c, remove_end(c, word, punctuation));
    for (size_t i = 0; i < l.n; i++) push(c, out, cat(c, l.items[i], punctuation, ""));
}

/* filterForLanguage(): words of one letter, maybe with a punctuation mark, and "-abc". */
static int is_bad_suggestion(ctx *c, const char *s) {
    if (*s == '-' && s[1]) return 1;
    list words = split(c, s, ' ');
    for (size_t i = 0; i < words.n; i++)
        if (is(c, P_WORD_WITH_PUNCT, words.items[i])) return 1;
    return 0;
}

/* Drops the other forms of the lemma of the first adjective or noun that ends
 * like the misspelled word, then puts case corrections and phrases first. */
static list sort_by_quality(ctx *c, const char *misspelling, const list *in) {
    list kept = {0}, top = {0}, rest = {0};
    const char *form = NULL, *lemma = NULL;
    ll_de_readings *tags = in->n ? (ll_de_readings *)calloc(in->n, sizeof(*tags)) : NULL;
    if (tags) ll_german_tag_words(c->lang, in->items, in->n, 1, tags);
    size_t len = ll_utf8_len(misspelling);
    const char *ending = misspelling + chars(misspelling, len > 2 ? len - 2 : 0);
    for (size_t i = 0; tags && i < in->n && !form; i++) {
        static const char *const kinds[] = {"ADJ", "SUB", "PA1:", "PA2:"};
        int fits = 0;
        for (size_t r = 0; r < tags[i].n; r++)
            for (size_t k = 0; k < COUNT(kinds); k++)
                fits |= tags[i].items[r].pos && strstr(tags[i].items[r].pos, kinds[k]) != NULL;
        if (!fits || !ll_de_ends(in->items[i], ending)) continue;
        form = in->items[i];
        lemma = tags[i].items[0].lemma;
    }
    if (lemma && !*lemma) lemma = NULL;
    for (size_t i = 0; i < in->n; i++) {
        int same_lemma = 0;
        if (lemma && len > 1)
            for (size_t r = 0; r < tags[i].n; r++)
                same_lemma |= tags[i].items[r].lemma && strcmp(tags[i].items[r].lemma, lemma) == 0;
        if (same_lemma && strcmp(in->items[i], form) != 0) continue;
        if (!lemma || !has(&kept, in->items[i])) push(c, &kept, in->items[i]);
    }
    for (size_t i = 0; tags && i < in->n; i++) ll_german_readings_free(&tags[i]);
    free(tags);
    for (size_t i = 0; i < kept.n; i++) {
        const char *s = kept.items[i];
        /* not ll_utf8_equal_fold(), where "ß" and "ss" are equal */
        int only_case = strcmp(lower(c, misspelling), lower(c, s)) == 0;
        push(c, only_case || strchr(s, ' ') ? &top : &rest, s);
    }
    for (size_t i = 0; i < rest.n; i++) push(c, &top, rest.items[i]);
    return top;
}

/* CompoundAwareHunspellRule.getSuggestions() */
static list base_suggestions(ctx *c, const char *word) {
    list simple = {0}, mixed = {0}, no_split_lower = {0}, candidates = get_candidates(c, word);
    for (size_t i = 0; i < candidates.n; i++)
        if (is_correct_phrase(c, candidates.items[i])) push(c, &simple, candidates.items[i]);
    list no_split = similar_words(c, word);
    add_with_punctuation(c, ".", word, &no_split);
    add_with_punctuation(c, "...", word, &no_split);
    if (ll_starts_with_uppercase(word) && !ll_is_all_uppercase(word)) no_split_lower = similar_words(c, lower(c, word));

    const list *sources[] = {&no_split, &no_split_lower, &simple};
    int swiss = ll_german_variant(c->lang)->is_swiss;
    for (size_t i = 0; i < no_split.n || i < no_split_lower.n || i < simple.n; i++)
        for (int k = 0; k < 3; k++) {
            if (i >= sources[k]->n) continue;
            const char *s = sources[k]->items[i];
            if (k == 1) s = upper_first(c, s);
            if (!has(&mixed, s)) push(c, &mixed, s);
        }
    list filtered = {0};
    for (size_t i = 0; i < mixed.n; i++) {
        const char *s = swiss ? replace_each(c, mixed.items[i], "ß", "ss") : mixed.items[i];
        if (!is_bad_suggestion(c, s)) push(c, &filtered, s);
    }
    list sorted = sort_by_quality(c, word, &filtered);
    if (sorted.n > MAX_SUGGESTIONS) sorted.n = MAX_SUGGESTIONS;
    return sorted;
}

/* GermanSpellerRule.getSuggestions() */
static list get_suggestions(ctx *c, const char *word) {
    list base = base_suggestions(c, word), out = {0};
    int dot = ll_de_ends(word, "."), hyphen = ll_de_ends(word, "-");
    for (size_t i = 0; i < base.n; i++) {
        const char *s = base.items[i];
        if (!accept_suggestion(c, s)) continue;
        if (dot && !ll_de_ends(s, ".")) s = cat(c, s, ".", "");
        if (strcmp(s, word) == 0 || (ll_de_ends(s, "-") && !hyphen) || is(c, P_STARTING_WITH_SINGLE_CHAR, s)) continue;
        push(c, &out, s);
    }
    return out;
}

static const char *synthesized(ctx *c, const char *lemma, const char *tag) {
    ll_strvec forms = {0};
    list l = {0};
    ll_synth_forms(&c->lang->synth, lemma, tag, 1, &forms);
    keep_all(c, &l, &forms);
    return l.n ? l.items[0] : NULL;
}

/* "gehte" -> "ging" */
static const char *past_tense(ctx *c, const char *word) {
    if (!ll_de_ends(word, "e")) return NULL;
    const char *lemma = lemma_of(c, remove_end(c, word, "e"), "VER:3:SIN");
    return lemma ? synthesized(c, lemma, "VER:3:SIN:PRT:.*") : NULL;
}

/* "geseht" -> "gesehen" */
static const char *participle(ctx *c, const char *word) {
    size_t n = strlen(word);
    if (n < 3 || !ll_de_starts(word, "ge") || !ll_de_ends(word, "t")) return NULL;
    const char *form = synthesized(c, cat(c, sub(c, word + 2, n - 3), "en", ""), "VER:PA2:.*");
    return form && spells(c, form) ? form : NULL;
}

/* Returns 1 if a rule of the table matches the word. */
static int additional_from_table(ctx *c, const char *word, list *out) {
    for (size_t i = 0; i < COUNT(de_additional); i++) {
        const additional_rule *r = &c->s->additional[i];
        if (r->literal ? strcmp(r->literal, word) != 0 : !ll_regex_match(r->re, word)) continue;
        for (size_t k = 0; k < r->n_ops; k++) {
            const suggestion_op *op = &r->ops[k];
            const char *s = op->kind == '=' ? op->a
                            : op->kind == 'F' ? keep(c, ll_regex_replace_first(op->re, word, op->b))
                                              : replace_once(c, word, op->a, op->b);
            push(c, out, op->upper ? upper_first(c, s) : s);
        }
        return 1;
    }
    return 0;
}

/* Fixed corrections; "|" separates several suggestions. */
static const char *const top_words[][2] = {
    {"Endstadion", "Endstadium"}, {"Endstadions", "Endstadiums"}, {"genomen", "genommen"},
    {"Preis-Leistungsverhältnis", "Preis-Leistungs-Verhältnis"}, {"getz", "jetzt|geht's"}, {"Trons", "Trance"},
    {"ei", "ein"}, {"jo", "ja"}, {"jepp", "ja"}, {"jopp", "ja"}, {"Jo", "Ja"}, {"Jepp", "Ja"}, {"Jopp", "Ja"},
    {"Ne", "Nein|Eine"}, {"is", "ist"}, {"Is", "Ist"}, {"un", "und"}, {"Un", "Und"}, {"Std", "Std."}};
static const char *const more_top_words[][2] = {
    {"gin", "ging"}, {"dh", "d." NNBSP "h."}, {"dh.", "d." NNBSP "h."}, {"ua", "u." NNBSP "a."}, {"ua.", "u." NNBSP "a."},
    {"uvm", "u." NNBSP "v." NNBSP "m."}, {"uvm.", "u." NNBSP "v." NNBSP "m."}, {"udgl", "u." NNBSP "dgl."},
    {"udgl.", "u." NNBSP "dgl."}, {"Ruhigkeit", "Ruhe"}, {"angepreist", "angepriesen"}, {"halo", "hallo"}, {"ca", "ca."},
    {"Jezt", "Jetzt"}, {"Wollst", "Wolltest"}, {"wollst", "wolltest"}, {"Rolladen", "Rollladen"},
    {"Maßname", "Maßnahme"}, {"Maßnamen", "Maßnahmen"}, {"nanten", "nannten"}, {"diees", "dieses|dies"},
    {"Diees", "Dieses|Dies"}, {"Lobbies", "Lobbys"}, {"Parties", "Partys"}, {"Babies", "Babys"},
    {"Hallochen", "Hallöchen|hallöchen"}, {"hallochen", "hallöchen"}, {"ok", "okay|O." NNBSP "K."},
    {"gesuchen", "gesuchten|gesucht"}, {"Germanistiker", "Germanist|Germanisten"},
    {"Abschlepper", "Abschleppdienst|Abschleppwagen"}, {"par", "paar"}, {"iwie", "irgendwie"},
    {"schwarzfarbenden", "schwarzfarbenen"}, {"bzgl", "bzgl."}, {"bau", "baue"}, {"sry", "sorry"}, {"Sry", "Sorry"},
    {"thx", "danke"}, {"Thx", "Danke"}, {"Zynik", "Zynismus"}, {"pieksen", "piksen"}, {"piekst", "pikst"},
    {"gepiekst", "gepikst"}};

static int fixed_words(ctx *c, const char *const (*table)[2], size_t n, const char *word, list *out) {
    for (size_t i = 0; i < n; i++)
        if (strcmp(table[i][0], word) == 0) {
            *out = split(c, table[i][1], '|');
            return 1;
        }
    return 0;
}

/* The corrections that need Hunspell's approval; NULL if none applies to the word. */
static const char *checked_correction(ctx *c, const char *w) {
    static const struct {
        const char *end, *correct;
    } endings[] = {{"aquise", "akquise"},     {"standart", "standard"}, {"standarts", "standards"}, {"tips", "tipps"},
                   {"tip", "tipp"},           {"entfehlung", NULL},     {"oullie", "ouille"}};
    if (is(c, P_ENDS_WITH_IBELKEIT_IBLICHKEIT, w)) return replace_first(c, P_R_ELKEIT, w, "ilität");
    for (size_t i = 0; i < COUNT(endings); i++) {
        if (!ll_de_ends(w, endings[i].end)) continue;
        if (!endings[i].correct) return replace_once(c, w, "ent", "emp");
        return cat(c, remove_end(c, w, endings[i].end), endings[i].correct, "");
    }
    if (ll_de_starts(w, "Bundstift")) return replace_once(c, w, "Bundstift", "Buntstift");
    if (is(c, P_ALLMAHLLIG, w)) return replace_first(c, P_R_ALLMAEHLICH, w, "llmählich");
    if (is(c, P_CONTAINS_MAYONNAISE, w)) return replace_first(c, P_R_MAYONNAISE, w, "ayonnaise");
    if (is(c, P_CONTAINS_RESERVIERUNG, w)) return replace_first(c, P_R_RESERVIERUNG, w, "eservierung");
    if (is(c, P_STARTS_WITH_RESCHASCHIER, w)) return replace_once(c, w, "schaschier", "cherchier");
    if (is(c, P_ENDS_WITH_LABORANTS, w)) return cat(c, remove_end(c, w, "ts"), "ten", "");
    if (is(c, P_PROFESSIONELL, w)) return replace_first(c, P_R_PROFESSIONELL, w, "rofessionell");
    if (is(c, P_VERSTANDNIS, w)) return cat(c, "Verständnis", w + strlen("verstehendnis"), "");
    if (ll_de_starts(w, "koregier")) return replace_each(c, w, "reg", "rrig");
    if (is(c, P_STARTS_WITH_DIAGNOSZIER, w))
        return keep(c, ll_regex_replace_all(c->s->patterns[P_R_DIAGNOSTIZIER], w, "gnostizier"));
    if (strstr(w, "eiss")) return replace_each(c, w, "eiss", "eiß");
    if (strstr(w, "Akkupressur")) return replace_each(c, w, "Akkupressur", "Akupressur");
    if (strstr(w, "farbend")) return replace_each(c, w, "farbend", "farben");
    if (strstr(w, "uess")) return replace_each(c, w, "uess", "üß");
    return NULL;
}

/* The if-else chain of getAdditionalTopSuggestionsString(). */
static void curated(ctx *c, const char *w, list *out) {
    if (ll_utf8_equal_fold("WIFI", w)) push(c, out, "Wi-Fi");
    else if (ll_utf8_equal_fold("W-Lan", w)) push(c, out, "WLAN");
    if (out->n || fixed_words(c, top_words, COUNT(top_words), w, out)) return;
    const char *s = checked_correction(c, w);
    if (s) {
        if (spells(c, s)) push(c, out, s);
        return;
    }
    if (is(c, P_ZB, w) || is(c, P_STARTS_WITH_ZB, w)) push(c, out, "z." NNBSP "B.");
    else if (ll_utf8_equal_fold(w, "zumindestens")) push(c, out, replace_each(c, w, "ens", ""));
    if (out->n || fixed_words(c, more_top_words, COUNT(more_top_words), w, out)) return;
    if (ll_de_ends(w, "ies")) {
        static const char *const nouns[] = {"derbies", "stories", "parties"};
        for (size_t i = 0; i < COUNT(nouns); i++) {
            if (!ll_de_ends(w, nouns[i])) continue;
            s = cat(c, remove_end(c, w, "ies"), "ys", "");
            if (spells(c, s)) push(c, out, s);
        }
        return;
    }
    if (ll_utf8_equal_fold(w, "email")) {
        push(c, out, "E-Mail");
    } else if (ll_utf8_len(w) > 9 && ll_de_starts(w, "Email")) {
        const char *suffix = w + 5;
        if (!spells(c, suffix)) {
            ll_strvec v = {0};
            list l = {0};
            ll_hunspell_suggest(c->lang->hunspell, upper_first(c, suffix), &v);
            keep_all(c, &l, &v);
            if (l.n && *l.items[0]) suffix = l.items[0];
        }
        push(c, out, cat(c, "E-Mail-", change_first(c, suffix, 1), ""));
    } else if (strcmp(w, "wiederspiegeln") == 0) {
        push(c, out, "widerspiegeln");
    } else if (strcmp(w, "ch") == 0) {
        push(c, out, "ich");
    } else {
        additional_from_table(c, w, out);
    }
}

/* Corrects each part of a hyphenated word: "Au-pair-Agentr" */
static void hyphenated_suggestions(ctx *c, const char *word, list *out) {
    list words = split(c, word, '-'), lists[3] = {{0}};
    if (words.n < 2) return;
    size_t n_lists = 0, from = 0, to = words.n;
    const char *first = cat(c, words.items[0], "-", words.items[1]);
    const char *last = cat(c, words.items[words.n - 2], "-", words.items[words.n - 1]);
    if (ignored_in_compound(c, first)) {
        from = 2;
        push(c, &lists[n_lists++], first);
    }
    if (ignored_in_compound(c, last)) to = words.n - 2;
    /* avoid many combinations on words like "free-and-open-source-and-cross-platform" */
    if (n_lists + (to > from ? to - from : 0) + (to < words.n) > 3) return;
    for (size_t i = from; i < to; i++) {
        const char *w = words.items[i];
        if (spells(c, w)) {
            push(c, &lists[n_lists++], w);
        } else {
            list l = base_suggestions(c, w);
            lists[n_lists++] = sort_by_quality(c, w, &l);
        }
    }
    if (to + 1 < words.n) push(c, &lists[n_lists++], last);
    if (n_lists == 0) return;
    list all = lists[0];
    for (size_t i = 1; i < n_lists; i++) {
        list next = {0};
        for (size_t a = 0; a < all.n; a++)
            for (size_t b = 0; b < lists[i].n; b++) push(c, &next, cat(c, all.items[a], "-", lists[i].items[b]));
        all = next;
    }
    for (size_t i = 0; i < all.n && i < 5; i++) push(c, out, all.items[i]);
}

/* getAdditionalTopSuggestions() */
static list top_suggestions(ctx *c, const list *suggestions, const char *word) {
    list out = {0};
    curated(c, word, &out);
    if (out.n) return out;
    if (!ll_starts_with_uppercase(word)) {
        const char *upper = upper_first(c, word);
        if (!ll_de_ends(upper, ".") && !has(suggestions, upper) && spells(c, upper)) push(c, &out, upper);
    }
    if (!out.n) push(c, &out, past_tense(c, word));
    if (!out.n) push(c, &out, participle(c, word));
    if (!out.n && ll_utf8_len(word) < 5 && tagged(c, word, "ABK")) push(c, &out, cat(c, word, ".", ""));
    if (!out.n && !suggestions->n && strchr(word, '-')) hyphenated_suggestions(c, word, &out);
    return out;
}

static const char *only_suggestion(ctx *c, const char *word) {
    static const struct {
        pattern_id pattern;
        const char *from, *to;
    } rules[] = {{P_SYMPHATISCH, "symphatisch", "sympathisch"}, {P_AUTENTISCH_WITH_CASES, "utent", "uthent"},
                 {P_BRILLIANT_WITH_CASES, "brilliant", "brillant"}, {P_RECHTMASIG_WITH_CASES, "mässig", "mäßig"},
                 {P_CONTAINS_MASZNAME, NULL, NULL}, {P_HOLZ_SPIEGEL_PANEL_COMPOUND, "panel", "paneel"},
                 {P_SBHAN_PREFIX, "SBahn", "S-Bahn"}, {P_UBAHN_PREFIX, "UBahn", "U-Bahn"}};
    for (size_t i = 0; i < COUNT(rules); i++) {
        if (!is(c, rules[i].pattern, word)) continue;
        if (!rules[i].from) return replace_first(c, P_R_MASSNAHME, word, "aßnahme");
        return replace_once(c, word, rules[i].from, rules[i].to);
    }
    const char *s = c->s->only.cap ? (const char *)ll_strmap_get(&c->s->only, word) : NULL;
    const char *code = ll_german_variant(c->lang)->code;
    if (s && strcmp(s, "Büfett") == 0 && (strcmp(code, "de-CH") == 0 || strcmp(code, "de-AT") == 0)) return "Buffet";
    return s;
}

static int is_offensive_or_odd(ctx *c, const char *s) {
    const char *low = lower(c, s);
    return in_set(&c->s->no_suggest, low) || is(c, P_START_WITH_NEGER, low) || is(c, P_CONTAINS_NEGER, low) ||
           is(c, P_CONTAINS_NEGER_2, low) || is(c, P_CONTAINS_UNCOMMON_LOWERCASED_NOUN_AT_END, s) ||
           is(c, P_CONTAINS_UNCOMMON_LOWERCASED_NOUN_AT_BEGINNING, s);
}

/* calcSuggestions(); clean is the word without a final dot. */
static list calc_suggestions(ctx *c, const char *word, const char *clean) {
    list out = {0};
    const char *only = only_suggestion(c, clean);
    if (only) {
        push(c, &out, only);
        return out;
    }
    list all = get_suggestions(c, clean), top;
    int dot = ll_de_ends(word, ".");
    if (dot) {
        list with_dot = get_suggestions(c, word);
        size_t pos = 1;
        for (size_t i = 0; i < with_dot.n; i++) {
            if (has(&all, with_dot.items[i])) continue;
            insert(c, &all, pos < all.n ? pos : all.n, cut_dot(c, with_dot.items[i]));
            pos += 2; /* mix the lists: we do not know which one is better */
        }
    }
    top = top_suggestions(c, &all, clean);
    if (!top.n && dot) {
        top = top_suggestions(c, &all, word);
        for (size_t i = 0; i < top.n; i++)
            if (!ll_de_ends(top.items[i], ".")) top.items[i] = cat(c, top.items[i], ".", "");
    }
    size_t n_top = 0;
    for (size_t i = 0; i < top.n; i++)
        if (strcmp(top.items[i], clean) != 0) insert(c, &all, n_top++, top.items[i]);
    for (size_t i = 0; i < all.n; i++) {
        const char *s = all.items[i];
        if (accept_suggestion(c, s) && !is_prohibited(c, s) && !has(&out, s) && !is_offensive_or_odd(c, s))
            push(c, &out, s);
    }
    return out;
}

/* ------------------------------------------------------------------ */
/* Matches                                                            */
/* ------------------------------------------------------------------ */

static const char *message_for(ctx *c, const char *word, const list *suggestions) {
    const char *ss = strstr(word, "ss");
    if (!suggestions->n || !ss || strcmp(replace_once(c, word, "ss", "ß"), suggestions->items[0]) != 0)
        return c->rule->message;
    size_t n = ll_utf8_len_n(word, (size_t)(ss - word));
    if (n < 2) return c->rule->message;
    const char *before = word + chars(word, n - 2), *prev = word + chars(word, n - 1);
    static const char vowels[] = "aeiouyäöüAEIOUYÄÖÜ";
    const char *a = sub(c, before, (size_t)(prev - before)), *b = sub(c, prev, (size_t)(ss - prev));
    if (strstr(vowels, a) && strstr(vowels, b))
        return cat(c, cat(c, "Nach einer Silbe aus zwei Vokalen (hier: ", a, b), ") schreibt man 'ß' statt 'ss'.", "");
    return cat(c, "Nach einer lang gesprochenen Silbe (hier: ", b, ") schreibt man 'ß' statt 'ss'.");
}

static int common_word(ctx *c, const char *word) {
    static const char *const words[] = {
        "-",      "das",    "sein",   "mein",  "meine",  "meinen",  "meines", "meiner", "haben", "kein",  "keine",
        "keinen", "keinem", "keines", "keiner", "ein",   "eines",   "eins",   "einen",  "einem", "eine",  "einer",
        "rund",   "sehr",   "mach",   "noch",  "nein",   "ja",      "hallo",  "hi",     "die",   "der",   "den",
        "dem",    "des",    "nacht",  "diesen", "dieser", "dies",   "dieses", "diesem", "zum",   "zur",   "beim",
        "nichts", "aufs",   "aufm",   "aufn",  "ausn",   "ausm",    "aus",    "fürs",   "für",   "osten", "rein",
        "raus",   "namen",  "shippen", "amt",  "wir",    NULL};
    return ll_de_equals_any(lower(c, word), words);
}

/* Appends "a b" as the correction of the words from prev_from to the end of word. */
static void wrong_split(ctx *c, ll_rule_match_vec *out, const char *a, const char *b, size_t prev_from, size_t to) {
    if (is_misspelled(c, a) || is_misspelled(c, b)) return;
    const char *both = cat(c, a, " ", b);
    if (!accept_suggestion(c, both) || is(c, P_LOWER_CASE_WORD, b)) return;
    if (out->n > 0 && out->items[out->n - 1].from == prev_from) ll_rule_match_free_one(&out->items[--out->n]);
    while (*both == ' ') both++;
    ll_native_push_match(out, &c->rule->rule, prev_from, to, c->rule->message, c->rule->short_message, &both, 1);
}

/* A phrase of the spelling files starts at token i: returns its length. */
static size_t phrase_at(const ctx *c, const ll_token *tokens, size_t n_tokens, size_t i) {
    size_t longest = 0;
    const phrase *p = c->s->phrases.cap ? (const phrase *)ll_strmap_get(&c->s->phrases, tokens[i].text) : NULL;
    for (; p; p = p->next) {
        size_t k = 1;
        while (k < p->n && i + k < n_tokens && strcmp(p->tokens[k], tokens[i + k].text) == 0) k++;
        if (k == p->n && k > longest) longest = k;
    }
    return longest;
}

/* „Spiegel“-Magazin */
static int is_quoted_compound(const ll_token *tokens, size_t i) {
    if (i < 4 || tokens[i].text[0] != '-' || tokens[i - 1].end != tokens[i].start ||
        tokens[i - 2].end != tokens[i - 1].start || tokens[i - 3].end != tokens[i - 2].start)
        return 0;
    const char *close = tokens[i - 1].text, *open = tokens[i - 3].text;
    return (strcmp(close, "“") == 0 || strcmp(close, "\"") == 0) && (strcmp(open, "„") == 0 || strcmp(open, "\"") == 0);
}

/* The sentence with spaces instead of what must not be checked. map[i] is the
 * offset in the text of byte i. */
static char *text_to_check(ctx *c, const ll_token *tokens, size_t n_tokens, const char *text, size_t from, size_t to,
                           size_t **map) {
    size_t len = to - from;
    char *masked = ll_arena_strndup(&c->mem, text + from, len);
    char *buf = (char *)ll_arena_alloc(&c->mem, len + 1);
    *map = (size_t *)ll_arena_alloc(&c->mem, (len + 1) * sizeof(**map));
    if (!masked || !buf || !*map) return NULL;
    size_t phrase_end = 0;
    for (size_t i = 1; i < n_tokens; i++) {
        const ll_token *t = &tokens[i];
        if (!t->text || t->start < from || t->end > to || t->end <= t->start) continue;
        size_t n = phrase_at(c, tokens, n_tokens, i);
        if (n && i + n > phrase_end) phrase_end = i + n;
        size_t a = t->start - from, b = t->end - from;
        if (is_quoted_compound(tokens, i)) {
            masked[a] = ' ';
            continue;
        }
        int skip = i < phrase_end || t->immunized || t->ignore_spelling || ll_spelling_is_url_or_email(t->text);
        for (size_t r = 0; r < t->n_readings && !skip; r++)
            skip = t->readings[r].pos && strcmp(t->readings[r].pos, "_english_ignore_") == 0;
        if (skip) memset(masked + a, ' ', b - a);
    }
    size_t n = 0;
    for (size_t i = 0; i < len;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(masked + i, &cp);
        if (cp > 0xFFFF) { /* two chars in Java */
            for (int j = 0; j < 2; j++) {
                (*map)[n] = from + i;
                buf[n++] = ' ';
            }
        } else if (cp != 0xAD) {
            for (size_t j = 0; j < k; j++) {
                (*map)[n] = from + i + j;
                buf[n++] = masked[i + j];
            }
        }
        i += k;
    }
    (*map)[n] = to;
    buf[n] = '\0';
    return buf;
}

/* Drops the matches inside every find() of a pattern. gender: only when the
 * word without the gender sign is correct. */
static void drop_matches(ctx *c, pattern_id id, int gender, const char *text, size_t from, size_t to,
                         ll_rule_match_vec *out) {
    const ll_regex *re = c->s->patterns[id];
    const char *sentence = sub(c, text + from, to - from);
    pcre2_match_data *md = re->code && out->n ? pcre2_match_data_create_from_pattern(re->code, NULL) : NULL;
    size_t pos = 0, len = to - from;
    while (md && ll_regex_search(re, sentence, len, pos, md) > 0) {
        const PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
        size_t a = ov[0] + from, b = ov[1] + from;
        pos = ov[1];
        if (gender) {
            const char *found = sub(c, sentence + ov[0], ov[1] - ov[0]);
            size_t sign = strcspn(found, "*:_");
            if (is_misspelled(c, cat(c, sub(c, found, sign), found + sign + (found[sign] != 0), ""))) continue;
        }
        size_t n = 0;
        for (size_t i = 0; i < out->n; i++) {
            ll_rule_match *m = &out->items[i];
            int inside = gender ? (a < m->from && b == m->to) || (a == m->from && b > m->to) : a <= m->from && b >= m->to;
            if (inside) ll_rule_match_free_one(m);
            else out->items[n++] = *m;
        }
        out->n = n;
    }
    pcre2_match_data_free(md);
}

static void match_sentence(ctx *c, const ll_token *tokens, size_t n_tokens, const char *text, ll_rule_match_vec *out) {
    size_t from = tokens[0].sent_text_start, to = tokens[0].sent_text_end;
    if (to <= from) {
        from = tokens[0].start;
        to = tokens[n_tokens - 1].end;
    }
    if (to <= from) return;
    size_t *map = NULL;
    const char *buf = text_to_check(c, tokens, n_tokens, text, from, to, &map);
    if (!buf) return;
    word_list w = tokenize(c, buf);
    int have_prev = 0;
    size_t prev_from = 0;
#define SOURCE_END(offset) (map[(offset) - 1] + 1)
    for (size_t i = 0; i < w.words.n; i++) {
        const char *word = w.words.items[i];
        size_t at = w.from[i];
        int skip = !*word || ((ignore_word_at(c, &w.words, i) || ignore_word(c, word)) && !is_prohibited(c, cut_dot(c, word)));
        if (skip || !is_misspelled(c, word) || accept_compound(c, word)) {
            have_prev = 1;
            prev_from = map[at];
            continue;
        }
        const char *clean = cut_dot(c, word);
        size_t dash = *word == '-', end = SOURCE_END(at + strlen(clean));
        if (dash && (strspn(clean, "-") == strlen(clean) || !is_misspelled(c, clean + 1))) continue;
        const char *prev = i > 0 && have_prev ? w.words.items[i - 1] : "";
        if (*prev && !common_word(c, prev) && !common_word(c, word)) {
            size_t n = ll_utf8_len(prev), last = chars(prev, n - 1), first = chars(word, 1);
            /* "thanky ou" and "than kyou" */
            wrong_split(c, out, sub(c, prev, last), cut_dot(c, cat(c, prev + last, word, "")), prev_from, end);
            wrong_split(c, out, cat(c, prev, sub(c, word, first), ""), cut_dot(c, word + first), prev_from, end);
        }
        list sugs = calc_suggestions(c, word, clean + dash);
        ll_native_push_match(out, &c->rule->rule, map[at + dash], end, message_for(c, clean + dash, &sugs),
                             c->rule->short_message, sugs.items, sugs.n);
        have_prev = 1;
        prev_from = map[at + dash];
    }
#undef SOURCE_END
    drop_matches(c, P_GENDER_STAR_PATTERN, 1, text, from, to, out);
    drop_matches(c, P_FILE_UNDERLINE_PATTERN, 0, text, from, to, out);
    drop_matches(c, P_MENTION_UNDERLINE_PATTERN, 0, text, from, to, out);
}

/* ------------------------------------------------------------------ */
/* Hooks                                                              */
/* ------------------------------------------------------------------ */

static int begin(ctx *c, ll_language *lang) {
    memset(c, 0, sizeof(*c));
    if (!lang || !lang->spelling || !lang->spelling->hook_state || !lang->hunspell || !lang->speller) return 0;
    c->lang = lang;
    c->g = ll_german_state(lang);
    c->rule = lang->spelling;
    c->s = (spelling_state *)lang->spelling->hook_state;
    ll_arena_init(&c->mem);
    return 1;
}

static int hook_match(ll_language *lang, ll_token *tokens, size_t n_tokens, const char *text, ll_rule_match_vec *out) {
    ctx c;
    if (!n_tokens || !text || !begin(&c, lang)) return 0;
    match_sentence(&c, tokens, n_tokens, text, out);
    ll_arena_free(&c.mem);
    return 0;
}

static int hook_check(ll_language *lang, const char *word) {
    ctx c;
    if (!begin(&c, lang)) return 0;
    list words = {0};
    push(&c, &words, word);
    int bad = is_misspelled(&c, word) && !ignore_word_at(&c, &words, 0) && !accept_compound(&c, word);
    ll_arena_free(&c.mem);
    return bad;
}

static int hook_suggest(ll_language *lang, const char *word, ll_strvec *out) {
    ctx c;
    if (!begin(&c, lang)) return 0;
    list l = calc_suggestions(&c, word, cut_dot(&c, word));
    for (size_t i = 0; i < l.n; i++) ll_strvec_push(out, l.items[i]);
    ll_arena_free(&c.mem);
    return 0;
}

int ll_german_is_misspelled(ll_language *lang, const char *word) {
    ctx c;
    if (!begin(&c, lang)) return 0;
    int bad = is_misspelled(&c, word);
    ll_arena_free(&c.mem);
    return bad;
}

int ll_german_has_speller(const ll_language *lang) { return lang->spelling && lang->hunspell && lang->speller; }

void ll_german_get_suggestions(ll_language *lang, const char *word, ll_strvec *out) {
    ctx c;
    if (!begin(&c, lang)) return;
    list l = get_suggestions(&c, word);
    for (size_t i = 0; i < l.n; i++) ll_strvec_push(out, l.items[i]);
    ll_arena_free(&c.mem);
}

static void free_strings(char **items, size_t n) {
    for (size_t i = 0; i < n; i++) free(items[i]);
    free(items);
}

static void free_spelling(void *state) {
    spelling_state *s = (spelling_state *)state;
    ll_strmap *maps[] = {&s->only,       &s->no_suggest,    &s->ignored_in_compounds, &s->phrases,     &s->infix_s,
                         &s->verb_stems, &s->verb_prefixes, &s->other_prefixes,       &s->old_spelling};
    for (size_t i = 0; i < COUNT(maps); i++) ll_strmap_free(maps[i], NULL);
    free_strings(s->prohibited_starts, s->n_starts);
    free_strings(s->prohibited_ends, s->n_ends);
    free(s->sorted_ignored);
    free(s);
}

static const ll_spelling_hooks german_spelling_hooks = {
    .match_sentence = hook_match,
    .check_word = hook_check,
    .word_suggestions = hook_suggest,
    .free_state = free_spelling,
    .needs_hunspell = 1,
};

/* ------------------------------------------------------------------ */
/* Loading                                                            */
/* ------------------------------------------------------------------ */

static int compile_patterns(ll_language *lang, spelling_state *s, char *err, size_t errsz) {
    ll_regex_pool *pool = &lang->regex_pool;
    for (size_t i = 0; i < N_PATTERNS; i++) {
        /* find() for the scans of the sentence and for the replaceFirst() patterns */
        int find = i >= P_R_SCHAF_END || i == P_GENDER_STAR || i == P_GENDER_STAR_PATTERN ||
                   i == P_FILE_UNDERLINE_PATTERN || i == P_MENTION_UNDERLINE_PATTERN;
        const char *text = pattern_text[i];
        char adjective[1024];
        if (i == P_R_ADJ_SUFFIX) { /* missingAdjPattern without its first class */
            snprintf(adjective, sizeof(adjective), "%s", strchr(pattern_text[P_missingAdjPattern], '}') + 1);
            text = adjective;
        }
        if (ll_regex_compile(pool, text, 0, !find, &s->patterns[i], err, errsz) != 0) return -1;
    }
    for (size_t i = 0; i < COUNT(de_prevent_patterns); i++)
        if (ll_regex_compile(pool, de_prevent_patterns[i], 0, 1, &s->prevent[i], err, errsz) != 0) return -1;
    return 0;
}

/* Splits text in place at a one-byte separator; NULL at the end. */
static char *next_field(char **rest, char sep) {
    char *field = *rest;
    if (!field) return NULL;
    char *end = strchr(field, sep);
    if (end) *end = '\0';
    *rest = end ? end + 1 : NULL;
    return field;
}

static int load_table(ll_language *lang, spelling_state *s, char *err, size_t errsz) {
    for (size_t i = 0; i < COUNT(de_only); i++)
        if (!ll_strmap_get(&s->only, de_only[i][0]) &&
            ll_strmap_put(&s->only, de_only[i][0], (void *)(uintptr_t)de_only[i][1], NULL) != 0)
            return -1;
    for (size_t i = 0; i < COUNT(de_no_suggest); i++)
        if (ll_strmap_put(&s->no_suggest, de_no_suggest[i], (void *)1, NULL) != 0) return -1;
    for (size_t i = 0; i < COUNT(de_additional); i++) {
        additional_rule *r = &s->additional[i];
        const char *pattern = de_additional[i][0], *text = de_additional[i][1];
        if (!strpbrk(pattern, "\\[](){}.*+?|^$")) r->literal = pattern;
        else if (ll_regex_compile(&lang->regex_pool, pattern, 0, 1, &r->re, err, errsz) != 0) return -1;
        size_t n = 1;
        for (const char *p = text; *p; p++) n += *p == '\035';
        char *copy = ll_arena_strdup(&lang->arena, text), *field;
        r->ops = (suggestion_op *)ll_arena_calloc(&lang->arena, n * sizeof(*r->ops));
        if (!copy || !r->ops) return -1;
        while ((field = next_field(&copy, '\035'))) {
            suggestion_op *op = &r->ops[r->n_ops++];
            if (*field == 'U') {
                op->upper = 1;
                field++;
            }
            op->kind = *field++;
            op->a = next_field(&field, '\036');
            op->b = field ? field : "";
            if (op->kind == 'F' && ll_regex_compile(&lang->regex_pool, op->a, 0, 0, &op->re, err, errsz) != 0) return -1;
        }
    }
    return 0;
}

typedef int (*line_fn)(ll_language *lang, spelling_state *s, char *line);

/* CachingWordListLoader: without comments and blank lines. */
static int each_line(ll_language *lang, spelling_state *s, const char *dir, const char *name, line_fn fn) {
    char path[4096], *content = NULL, *save = NULL;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (ll_read_file(path, &content, NULL, NULL, 0) != 0) return 0;
    int rc = 0;
    for (char *line = strtok_r(content, "\n", &save); line && rc == 0; line = strtok_r(NULL, "\n", &save)) {
        line[strcspn(line, "#")] = '\0';
        while (isspace((unsigned char)*line)) line++;
        size_t n = strlen(line);
        while (n > 0 && isspace((unsigned char)line[n - 1])) line[--n] = '\0';
        if (n) rc = fn(lang, s, line);
    }
    free(content);
    return rc;
}

static int push_join(ll_strvec *out, const char *a, const char *b, const char *c) {
    char *ab = ll_de_join(a, b), *s = ab ? ll_de_join(ab, c) : NULL;
    free(ab);
    return s ? ll_strvec_push_owned(out, s) : -1;
}

/* "herum_geben": every form of the verb with the prefix; "Bäcker_in": the forms with a gender sign. */
static int expand_prefix(ll_language *lang, const char *prefix, const char *verb, ll_strvec *out) {
    if (strcmp(verb, "in") == 0) {
        static const char *const ends[] = {"_in", "_innen", "*in", "*innen", ":in", ":innen"};
        for (size_t i = 0; i < COUNT(ends); i++) push_join(out, prefix, ends[i], "");
        return 0;
    }
    ll_strvec forms = {0};
    ll_german_verb_forms(lang, verb, &forms);
    for (size_t i = 0; i < forms.n; i++) {
        uint32_t cp = 0;
        ll_utf8_decode(forms.items[i], &cp);
        if (ll_utf8_is_lower(cp) && !strstr(forms.items[i], "ß")) push_join(out, prefix, forms.items[i], "");
    }
    ll_strvec_free(&forms);
    char *upper = ll_utf8_upper_first(prefix);
    push_join(out, prefix, "zu", verb);
    if (upper) push_join(out, upper, verb, "s");
    free(upper);
    return 0;
}

static void push_new(ll_strvec *out, const char *word) {
    for (size_t i = 0; i < out->n; i++)
        if (strcmp(out->items[i], word) == 0) return;
    ll_strvec_push(out, word);
}

static void expand_flag(ll_strvec *out, const char *word, char flag) {
    static const char *const adj[] = {"e", "er", "es", "en", "em"}, *const adj_e[] = {"r", "s", "n", "m"};
    static const char *const streets[] = {"straße", "strasse", "Straße", "Strasse"};
    push_new(out, word);
    switch (flag) {
        case 'S': push_join(out, word, "s", ""); break;
        case 'N': push_join(out, word, "n", ""); break;
        case 'E': push_join(out, word, "e", ""); break;
        case 'F': push_join(out, word, "in", ""); break;
        case 'T':
            for (size_t i = 0; i < COUNT(streets); i++) {
                if (!ll_de_ends(word, streets[i])) continue;
                char *stem = strndup(word, strlen(word) - strlen(streets[i]));
                if (stem) push_join(out, stem, i < 2 ? "str." : "Str.", "");
                free(stem);
            }
            break;
        case 'A':
        case 'P':
            if (ll_de_ends(word, "e"))
                for (size_t i = 0; i < COUNT(adj_e); i++) push_join(out, word, adj_e[i], "");
            else
                for (size_t i = 0; i < COUNT(adj); i++) push_join(out, word, adj[i], "");
            break;
        default: break;
    }
}

/* LineExpander.expandLine() on a line without comments. Backslashes escape "/" and "_". */
void ll_german_expand_line(ll_language *lang, const char *line, ll_strvec *out) {
    const char *slash = strchr(line, '/'), *under = strchr(line, '_');
    int prefixed = under && under > line && under[-1] != '\\';
    int flagged = !prefixed && slash && slash > line && slash[-1] != '\\';
    char *copy = strdup(line);
    if (!copy) return;
    size_t n = 0;
    for (const char *p = line; *p; p++)
        if (*p != '\\') copy[n++] = *p;
    copy[n] = '\0';
    if (prefixed || flagged) {
        char *sep = strchr(copy, prefixed ? '_' : '/');
        *sep++ = '\0';
        if (prefixed) expand_prefix(lang, copy, sep, out);
        else
            for (; *sep; sep++) expand_flag(out, copy, *sep);
    } else {
        ll_strvec_push(out, copy);
    }
    free(copy);
}

/* addIgnoreWords() for one expanded word: a phrase if it has several tokens. */
static int add_ignored(ll_language *lang, spelling_state *s, const char *word) {
    int plain = 1; /* only letters of Latin-1, digits and hyphens: a single token */
    for (const unsigned char *p = (const unsigned char *)word; *p && plain; p++) {
        if (*p == 0xC3) p++;
        else plain = isalnum(*p) || *p == '-';
    }
    ll_raw_token_vec t = {0};
    if (!plain && ll_german_tokenize(lang, word, &t) != 0) {
        ll_raw_token_vec_free(&t);
        return -1;
    }
    int rc = 0;
    if (t.n <= 1) {
        rc = ll_strmap_put(&lang->spelling->ignore_words, word, (void *)1, NULL);
    } else {
        phrase *p = (phrase *)ll_arena_calloc(&lang->arena, sizeof(*p) + t.n * sizeof(char *));
        for (size_t i = 0; p && i < t.n; i++)
            if (t.items[i].text[strspn(t.items[i].text, " \t")])
                p->tokens[p->n++] = ll_arena_strdup(&lang->arena, t.items[i].text);
        if (p && p->n) {
            p->next = s->phrases.cap ? (phrase *)ll_strmap_get(&s->phrases, p->tokens[0]) : NULL;
            rc = ll_strmap_put(&s->phrases, p->tokens[0], p, NULL);
        }
    }
    ll_raw_token_vec_free(&t);
    return rc;
}

static int add_ignore_line(ll_language *lang, spelling_state *s, char *line) {
    size_t n = strlen(line);
    if (ll_german_variant(lang)->is_swiss) {
        for (char *p = line; (p = strstr(p, "ß")); p += 2) memcpy(p, "ss", 2);
    }
    if (n > 2 && ll_de_ends(line, "-*")) {
        line[n - 2] = '\0';
        return ll_strmap_put(&s->ignored_in_compounds, line, (void *)1, NULL);
    }
    ll_strvec words = {0};
    ll_german_expand_line(lang, line, &words);
    int rc = 0;
    for (size_t i = 0; i < words.n && rc == 0; i++) rc = add_ignored(lang, s, words.items[i]);
    ll_strvec_free(&words);
    return rc;
}

/* HunspellRule.addIgnoreWords(): the lines of ignore.txt as they are. */
static int add_raw_line(ll_language *lang, spelling_state *s, char *line) {
    (void)s;
    return ll_strmap_put(&lang->spelling->ignore_words, line, (void *)1, NULL);
}

static int add_affix(char ***items, size_t *n, const char *s) {
    char **grown = (char **)realloc(*items, (*n + 1) * sizeof(char *));
    if (!grown) return -1;
    *items = grown;
    grown[*n] = strdup(s);
    return grown[(*n)++] ? 0 : -1;
}

static int add_prohibit_line(ll_language *lang, spelling_state *s, char *line) {
    ll_strvec words = {0};
    ll_german_expand_line(lang, line, &words);
    int rc = 0, at_end = words.n && ll_de_starts(words.items[0], ".*");
    if (words.n == 1 && ll_de_ends(words.items[0], ".*")) {
        words.items[0][strlen(words.items[0]) - 2] = '\0';
        rc = add_affix(&s->prohibited_starts, &s->n_starts, words.items[0]);
    } else {
        for (size_t i = 0; i < words.n && rc == 0; i++)
            rc = at_end ? add_affix(&s->prohibited_ends, &s->n_ends, words.items[i] + 2)
                        : ll_strmap_put(&lang->spelling->prohibit_words, words.items[i], (void *)1, NULL);
    }
    ll_strvec_free(&words);
    return rc;
}

/* The lists of GermanSpellerRule.loadFile(): the text before ";". */
static int load_set(const char *dir, const char *name, ll_strmap *set) {
    char path[4096], *content = NULL, *save = NULL;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (ll_read_file(path, &content, NULL, NULL, 0) != 0) return -1;
    int rc = 0;
    for (char *line = strtok_r(content, "\n", &save); line && rc == 0; line = strtok_r(NULL, "\n", &save)) {
        if (*line == '#') continue;
        while (isspace((unsigned char)*line)) line++;
        line[strcspn(line, ";")] = '\0';
        size_t n = strlen(line);
        while (n > 0 && isspace((unsigned char)line[n - 1])) line[--n] = '\0';
        if (n) rc = ll_strmap_put(set, line, (void *)1, NULL);
    }
    free(content);
    return rc;
}

static int compare(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int sort_ignored(ll_language *lang, spelling_state *s) {
    const ll_strmap *m = &lang->spelling->ignore_words;
    s->sorted_ignored = (char **)malloc((m->n + 1) * sizeof(char *));
    if (!s->sorted_ignored) return -1;
    /* Copies: ll_strmap_remove() frees the keys when the user removes a word. */
    for (size_t i = 0; i < m->cap && s->n_sorted < m->n; i++) {
        if (m->entries[i].used != 1 || !m->entries[i].key) continue;
        char *key = ll_arena_strdup(&lang->arena, m->entries[i].key);
        if (!key) return -1;
        s->sorted_ignored[s->n_sorted++] = key;
    }
    qsort(s->sorted_ignored, s->n_sorted, sizeof(char *), compare);
    return 0;
}

static int load_word_lists(ll_language *lang, spelling_state *s, const char *dir, const char *variant_words) {
    static const char *const ignore[] = {"hunspell/ignore.txt", "hunspell/spelling.txt", "hunspell/spelling_custom.txt",
                                         "spelling_global.txt"};
    static const char *const prohibit[] = {"hunspell/prohibit.txt", "hunspell/prohibit_custom.txt"};
    char name[128];
    snprintf(name, sizeof(name), "hunspell/%s", variant_words ? variant_words : "");
    for (size_t i = 0; i < COUNT(ignore); i++)
        if (each_line(lang, s, dir, ignore[i], add_ignore_line) != 0) return -1;
    for (size_t i = 0; i < COUNT(prohibit); i++)
        if (each_line(lang, s, dir, prohibit[i], add_prohibit_line) != 0) return -1;
    if (each_line(lang, s, dir, ignore[0], add_raw_line) != 0) return -1;
    if (variant_words && each_line(lang, s, dir, name, add_ignore_line) != 0) return -1;
    if (load_set(dir, "words_infix_s.txt", &s->infix_s) != 0 || load_set(dir, "verb_stems.txt", &s->verb_stems) != 0 ||
        load_set(dir, "verb_prefixes.txt", &s->verb_prefixes) != 0 ||
        load_set(dir, "other_prefixes.txt", &s->other_prefixes) != 0 ||
        load_set(dir, "alt_neu.csv", &s->old_spelling) != 0)
        return -1;
    return sort_ignored(lang, s);
}

static int load_speller(ll_language *lang, const char *dir, const ll_de_variant *v, char *err, size_t errsz) {
    static const char *const lists[] = {"hunspell/spelling.txt", "hunspell/spelling_custom.txt", "multitoken-suggest.txt",
                                        "spelling_global.txt", "hunspell/spelling_recommendation.txt"};
    char path[4096], info[4096];
    snprintf(path, sizeof(path), "%s/hunspell/%s.dict", dir, v->spell_dict);
    snprintf(info, sizeof(info), "%s/hunspell/%s.info", dir, v->spell_dict);
    lang->speller = ll_speller_new(path, info, err, errsz);
    if (!lang->speller) return -1;
    for (size_t i = 0; i < COUNT(lists) + (v->spell_words != NULL); i++) {
        if (i < COUNT(lists)) snprintf(path, sizeof(path), "%s/%s", dir, lists[i]);
        else snprintf(path, sizeof(path), "%s/hunspell/%s", dir, v->spell_words);
        ll_speller_add_words_file(lang->speller, path, lang, NULL, 0);
    }
    if (v->spell_words) ll_speller_add_plain_word(lang->speller, "LanguageTool");
    snprintf(path, sizeof(path), "%s/hunspell/%s.aff", dir, v->spell_dict);
    snprintf(info, sizeof(info), "%s/hunspell/%s.dic", dir, v->spell_dict);
    lang->hunspell = ll_hunspell_open(path, info, NULL, 0); /* without libhunspell the rule finds nothing */
    return 0;
}

int ll_german_spelling_init(ll_language *lang, const char *dir, char *err, size_t errsz) {
    const ll_de_variant *v = ll_german_variant(lang);
    if (load_speller(lang, dir, v, err, errsz) != 0) return -1;
    if (ll_spelling_init(lang, &german_spelling_hooks, v->spell_rule_id, "Möglicher Rechtschreibfehler",
                         "Möglicher Tippfehler gefunden.", "Rechtschreibfehler", err, errsz) != 0)
        return -1;
    lang->spelling->rule.category_name = ll_arena_strdup(&lang->arena, "Mögliche Tippfehler");
    spelling_state *s = (spelling_state *)calloc(1, sizeof(*s));
    if (!s) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    lang->spelling->hook_state = s;
    if (compile_patterns(lang, s, err, errsz) != 0) return -1;
    if (load_table(lang, s, err, errsz) != 0 || load_word_lists(lang, s, dir, v->spell_words) != 0) {
        if (err && errsz && !*err) ll_set_error(err, errsz, "failed to load the German word lists");
        return -1;
    }
    return 0;
}
