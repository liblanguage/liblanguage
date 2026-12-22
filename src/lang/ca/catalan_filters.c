#include "lang/ca/catalan.h"
#include "core/utf8.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Rule filters used by the Catalan rules, but for those on verb and noun
 * phrases, which are in catalan_phrase_filters.c. */

typedef struct {
    ll_strmap confusions; /* form -> confusion */
} ca_filter_state;

typedef struct {
    char *word;
    ll_strvec tags;
} confusion;

/* ---------------------------------------------------------------- helpers */

void ll_ca_env_begin(ll_ca_env *e, const ll_filter_ctx *c) {
    e->lang = c->lang;
    e->tokens = c->tokens;
    e->n = c->n_tokens;
    ll_arena_init(&e->arena);
}

int ll_ca_first_token(const ll_filter_ctx *c) {
    int i = 0;
    while (i < c->n_tokens && (c->tokens[i].start < c->rm->from || c->tokens[i].sent_start)) i++;
    return i;
}

const char *ll_ca_slice(ll_ca_env *e, const ll_filter_ctx *c, size_t from, size_t to) {
    const char *s = to > from ? ll_arena_strndup(&e->arena, c->text + from, to - from) : NULL;
    return s ? ll_ca_replace(e, s, "’", "'") : "";
}

static int is_true(const char *arg) { return arg && strcasecmp(arg, "true") == 0; }

static int pattern_position(const ll_filter_ctx *c, const char *arg) { /* getPosition(), as an index of c->tokens */
    int n = c->m->last_match - c->m->first_match + 1, i = 0;
    if (strncmp(arg, "marker", 6) == 0) {
        const ll_token *t = c->tokens + c->m->first_match;
        while (i < n && (t[i].start < c->rm->from || t[i].sent_start)) i++;
        i += 1 + atoi(arg + 6);
    } else {
        i = atoi(arg);
    }
    return i < 1 || i > n ? -1 : c->m->first_match + i - 1;
}

static int any_tag(const ll_reading *r, size_t n, const ll_regex *re) {
    for (size_t i = 0; i < n; i++)
        if (r[i].pos && *r[i].pos && ll_regex_match(re, r[i].pos)) return 1;
    return 0;
}

static int has_placeholder(const char *s) {
    return strstr(s, "{suggestion}") || strstr(s, "{Suggestion}") || strstr(s, "{SUGGESTION}");
}

/* ------------------------------------------------------------------ dates */

static const char *const weekday_prefixes[] = {"diumenge", "dilluns",   "dimarts", "dimecres", "dijous", "divendres",
                                               "dissabte", "dg",        "dl",      "dt",       "dc",     "dj",
                                               "dv",       "ds"};
static const char *const month_prefixes[] = {"gen", "febr", "març", "abr", "maig", "juny",
                                             "jul", "ag",   "set",  "oct", "nov",  "des"};
static const int numbers[] = {0, 1, 2, 3, 4, 5, 6, 0, 1, 2, 3, 4, 5, 6}, months[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
static const ll_date_locale dates = {
    .weekday_prefixes = weekday_prefixes, .weekday_numbers = numbers, .n_weekday_prefixes = 14,
    .month_prefixes = month_prefixes, .month_numbers = months, .n_month_prefixes = 12,
    .weekdays = weekday_prefixes,
    .wrong_year = "Aquesta data no és correcta. ¿Us referiu a l'any \"{currentYear}\"?",
};

static int date_check(ll_filter_ctx *c) { return ll_filter_date_check(c, &dates); }
static int new_year_date(ll_filter_ctx *c) { return ll_filter_new_year_date(c, &dates); }

/* ---------------------------------------------------------------- numbers */

LL_CA_FILTER(ll_ca_number_speller) {
    const char *number = ll_filter_ctx_arg(c, "number_to_spell"), *gender = ll_filter_ctx_arg(c, "gender");
    if (!number || !gender) return 0;
    const char *s = CA_CAT(e, strcmp(gender, "feminine") == 0 ? "feminine " : "", ll_ca_replace(e, number, ".", ""));
    s = ll_ca_keep(e, ll_catalan_spell_number(s));
    if (c->m->first_match <= 1) s = ll_ca_upper_first(e, s);
    int words = 1;
    for (const char *p = ll_ca_replace(e, ll_ca_replace(e, s, "-i-", " "), "-", " "); *p; p++) words += *p == ' ';
    if (!*s || words >= 4) return 0;
    ll_strvec out = {0};
    ll_strvec_push(&out, s);
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

/* Float.toString() for a number of moderate size, with a decimal comma. */
static const char *format_number(ll_ca_env *e, float x) {
    char buf[64];
    if (x == (float)(long long)x) {
        snprintf(buf, sizeof(buf), "%lld", (long long)x);
        return ll_ca_keep(e, strdup(buf));
    }
    for (int digits = 1; digits < 10; digits++) {
        snprintf(buf, sizeof(buf), "%.*f", digits, (double)x);
        if (strtof(buf, NULL) == x) break;
    }
    return ll_ca_replace(e, buf, ".", ",");
}

static float word_value(const char *s, size_t n, int *is_multiplier) {
    static const struct {
        const char *word;
        float value;
    } values[] = {{"zero", 0},     {"mig", 0.5f},   {"un", 1},        {"u", 1},         {"una", 1},
                  {"dos", 2},      {"dues", 2},     {"tres", 3},      {"quatre", 4},    {"cinc", 5},
                  {"sis", 6},      {"set", 7},      {"vuit", 8},      {"huit", 8},      {"nou", 9},
                  {"deu", 10},     {"onze", 11},    {"dotze", 12},    {"tretze", 13},   {"catorze", 14},
                  {"quinze", 15},  {"setze", 16},   {"disset", 17},   {"desset", 17},   {"dèsset", 17},
                  {"divuit", 18},  {"devuit", 18},  {"díhuit", 18},   {"dinou", 19},    {"denou", 19},
                  {"dènou", 19},   {"dèneu", 19},   {"vint", 20},     {"trenta", 30},   {"quaranta", 40},
                  {"cinquanta", 50}, {"seixanta", 60}, {"setanta", 70}, {"vuitanta", 80}, {"huitanta", 80},
                  {"noranta", 90},
                  {"cent", 100},   {"cents", 100},  {"mil", 1000},    {"milió", 1e6f},  {"milions", 1e6f},
                  {"bilió", 10e12f}, {"bilions", 10e12f}, {"trilió", 10e18f}, {"trilions", 10e18f}};
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++)
        if (strlen(values[i].word) == n && strncmp(s, values[i].word, n) == 0) {
            *is_multiplier = values[i].value >= 100;
            return values[i].value;
        }
    return -1;
}

LL_CA_FILTER(ll_ca_text_to_number) {
    float total = 0, current = 0, decimals = 0;
    int zeros = 0, percentage = 0, decimal = 0;
    for (int i = c->m->first_match; i <= c->m->last_match && c->tokens[i].end <= c->rm->to; i++) {
        if (c->tokens[i].start < c->rm->from) continue;
        const char *s = ll_ca_lower(e, c->tokens[i].text);
        if (i > c->m->first_match && strcmp(c->tokens[i].text, "cent") == 0 &&
            ll_utf8_equal_fold(c->tokens[i - 1].text, "per")) {
            percentage = 1;
            break;
        }
        if (strcmp(s, "coma") == 0 || strcmp(s, "comma") == 0) {
            decimal = 1;
            continue;
        }
        for (const char *p = s; *p; p += *p == '-') {
            size_t n = strcspn(p, "-");
            int multiplier = 0;
            float value = word_value(p, n, &multiplier);
            p += n;
            if (value < 0 || (decimal && multiplier)) continue;
            if (decimal) {
                decimals = (float)(decimals + value / pow(10, zeros + (int)strlen(format_number(e, value))));
                zeros++;
            } else if (multiplier) {
                total += (current == 0 ? 1 : current) * value;
                current = 0;
            } else {
                current += value;
            }
        }
    }
    total = total + current + decimals;
    ll_strvec out = {0};
    for (size_t i = 0; i < c->rm->n_suggestions; i++) ll_strvec_push(&out, c->rm->suggestions[i]);
    ll_strvec_push(&out, CA_CAT(e, format_number(e, total), percentage ? "\xE2\x80\xAF%" : ""));
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

LL_CA_FILTER(ll_ca_number_in_word) {
    const char *word = ll_filter_ctx_arg(c, "word");
    if (!word) return 0;
    const char *with_o = ll_ca_replace(e, word, "0", "o");
    char *plain = ll_arena_strdup(&e->arena, word), *q = plain;
    for (const char *p = word; q && *p; p++)
        if (*p < '0' || *p > '9') *q++ = *p;
    if (!q) return 0;
    *q = '\0';
    ll_strvec out = {0};
    if (strcmp(word, with_o) != 0 && !ll_spelling_check_word(c->lang, with_o)) ll_strvec_push(&out, with_o);
    if (!ll_spelling_check_word(c->lang, plain)) ll_strvec_push(&out, plain);
    if (out.n == 0) ll_spelling_suggestions(c->lang, plain, &out);
    if (out.n == 0) return 0;
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

/* ------------------------------------------------------------ diacritics */

LL_CA_FILTER(ll_ca_diacritics_check) {
    static const char *const agreements[][2] = {
        {"[NAPD]..*MS.*|V.P..SM.", "NC[MC][SN]000|A..[MC][SN].|V.P..SM."},
        {"[NAPD]..*MP.*|V.P..PM.", "NC[MC][PN]000|A..[MC][PN].|V.P..PM."},
        {"[NAPD]..*FS.*|V.P..SF.", "NC[FC][SN]000|A..[FC][SN].|V.P..SF."},
        {"[NAPD]..*FP.*|V.P..PF.", "NC[FC][PN]000|A..[FC][PN].|V.P..PF."},
        {"[NAPD]..*CP.*|V.P..P..", "NC[MFC][PN]000|A..[MFC][PN].|V.P..P.."},
        {"[NAPD]..*CS.*|V.P..S..", "NC[MFC][SN]000|A..[MFC][SN].|V.P..S.."}};
    const char *form = ll_filter_ctx_arg(c, "form"), *postag = ll_filter_ctx_arg(c, "postag");
    const char *from = ll_filter_ctx_arg(c, "gendernumberFrom");
    const ca_filter_state *st = (const ca_filter_state *)c->lang->filter_state;
    if (!form || !postag) return 0;
    const char *lower = ll_ca_lower(e, form);
    const confusion *found = (const confusion *)ll_strmap_get(&st->confusions, lower);
    int matches = 0;
    for (size_t i = 0; found && i < found->tags.n && !matches; i++) matches = ll_filter_full_match(postag, found->tags.items[i]);
    if (!matches) return 0;
    if (from) {
        int i = pattern_position(c, from);
        size_t k = 0;
        if (i < 0) return 0;
        while (k < 6 && !ll_ca_reading(&c->tokens[i], agreements[k][0])) k++;
        if (k == 6 || !ll_ca_tag_is(agreements[k][1], found->tags.items[0])) return 0;
    }
    const char *word = found->word;
    /* the message is different if the replacement has no diacritic */
    if (strcmp(word, ll_ca_plain(e, word)) == 0 || strcmp(lower, ll_ca_plain(e, lower)) != 0) {
        char *message = ll_str_replace_all(c->rm->message, "s'escriu amb accent", "s'escriu d'una altra manera");
        if (message) {
            free(c->rm->message);
            c->rm->message = message;
        }
    }
    if (ll_is_all_uppercase(form)) word = ll_ca_keep(e, ll_utf8_toupper(word));
    if (ll_is_capitalized_word(form)) word = ll_ca_upper_first(e, word);
    ll_strvec out = {0};
    for (size_t i = 0; i < c->rm->n_suggestions; i++)
        ll_strvec_push_owned(&out, ll_filter_fill_suggestion(c->rm->suggestions[i], word));
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

/* ---------------------------------------------------- similar words */

static int is_ignored_suggestion(const ll_reading *r, size_t n) {
    static const char *const ignored[] = {"enterar", "sentar", "conseguir", "alcançar", "liar", "vore"};
    int ignore = 0;
    for (size_t i = 0; i < n; i++) {
        if (!r[i].lemma) continue;
        if (strcmp(r[i].lemma, "enter") == 0 || strcmp(r[i].lemma, "sentir") == 0) return 0;
        for (size_t k = 0; k < sizeof(ignored) / sizeof(ignored[0]); k++) ignore |= strcmp(r[i].lemma, ignored[k]) == 0;
    }
    return ignore;
}

static void insert_at(ll_strvec *v, size_t at, const char *s) {
    if (ll_strvec_push(v, s) != 0) return;
    char *added = v->items[v->n - 1];
    memmove(v->items + at + 1, v->items + at, (v->n - 1 - at) * sizeof(*v->items));
    v->items[at] = added;
}

#define MAX_SUGGESTIONS 10

/* The similar words with the wanted tag; those with the priority tag go first. */
static void similar_words(ll_filter_ctx *c, ll_ca_env *e, const char *word, const ll_regex *wanted,
                          const ll_regex *priority, const ll_regex *removed, int diacritics, ll_strvec *out) {
    ll_strvec similar = {0};
    size_t n_priority = 0;
    int title = ll_is_capitalized_word(word), upper = ll_is_all_uppercase(word);
    ll_speller_find_similar(c->lang->speller, word, &similar);
    for (size_t i = 0; i < similar.n && out->n < 2 * MAX_SUGGESTIONS; i++) {
        const char *s = similar.items[i];
        ll_reading *r = NULL;
        size_t n = 0;
        ll_catalan_tag_word_general(c->lang, s, &r, &n);
        int usable = !is_ignored_suggestion(r, n) && strcmp(s, word) != 0 && any_tag(r, n, wanted) &&
                     !ll_strvec_contains(out, s) && !ll_strvec_contains(out, ll_ca_lower(e, s)) &&
                     (!diacritics || ll_ca_same_letters(e, s, word)) && !(removed && ll_regex_match(removed, s));
        int first = usable && priority && any_tag(r, n, priority);
        ll_readings_free(r, n);
        if (!usable) continue;
        if (upper) s = ll_ca_keep(e, ll_utf8_toupper(s));
        if (title) s = ll_ca_upper_first(e, s);
        insert_at(out, first ? n_priority++ : out->n, s);
    }
    ll_strvec_free(&similar);
}

static void push_new(ll_strvec *v, const char *s) {
    if (!ll_strvec_contains(v, s)) ll_strvec_push(v, s);
}

LL_CA_FILTER(ll_ca_find_suggestions) {
    const char *from = ll_filter_ctx_arg(c, "wordFrom"), *wanted = ll_filter_ctx_arg(c, "desiredPostag");
    const char *priority = ll_filter_ctx_arg(c, "priorityPostag"), *mode = ll_filter_ctx_arg(c, "Mode");
    const char *removed = ll_filter_ctx_arg(c, "removeSuggestionsRegexp");
    int diacritics = mode && strcmp(mode, "diacritics") == 0;
    if (!from || !wanted) return 0;
    const char *original = ll_ca_slice(e, c, c->rm->from, c->rm->to), *word;
    if (strcmp(from, "inmarker") == 0) {
        word = ll_ca_replace(e, original, " ", "");
        word = ll_ca_keep(e, ll_regex_replace_all(ll_ca_re(c->lang, CA_RE_ELA_GEMINADA), word, "$1·$2"));
    } else {
        int i = pattern_position(c, from);
        if (i < 0) return 0;
        word = c->tokens[i].text;
    }
    ll_regex_pool pool = {0};
    ll_regex *wanted_re = NULL, *priority_re = NULL, *removed_re = NULL;
    char err[64];
    if (ll_regex_compile(&pool, wanted, 0, 1, &wanted_re, err, sizeof(err)) != 0 ||
        (priority && ll_regex_compile(&pool, priority, 0, 1, &priority_re, err, sizeof(err)) != 0) ||
        (removed && ll_regex_compile(&pool, removed, 0, 1, &removed_re, err, sizeof(err)) != 0)) {
        ll_regex_pool_free(&pool);
        return 0;
    }
    ll_strvec found = {0}, out = {0};
    ll_reading *r = NULL;
    size_t n = 0;
    ll_catalan_tag_word_general(c->lang, word, &r, &n);
    int is_right = diacritics && any_tag(r, n, wanted_re);
    ll_readings_free(r, n);
    if (!is_right) similar_words(c, e, word, wanted_re, priority_re, removed_re, diacritics, &found);
    ll_regex_pool_free(&pool);
    int has_finished = 0, used = 0;
    for (size_t i = 0; i < c->rm->n_suggestions; i++)
        has_finished |= strstr(ll_ca_lower(e, c->rm->suggestions[i]), "{suggestion}") == NULL;
    if (is_right || (found.n == 0 && !has_finished && (diacritics || is_true(ll_filter_ctx_arg(c, "suppressMatch"))))) {
        ll_strvec_free(&found);
        return 0;
    }
    for (size_t i = 0; i < c->rm->n_suggestions; i++) {
        const char *s = c->rm->suggestions[i];
        if (!has_placeholder(s)) {
            push_new(&out, s);
            continue;
        }
        used = 1;
        for (size_t k = 0; k < found.n && out.n < MAX_SUGGESTIONS; k++) {
            const char *key = "{suggestion}", *form = found.items[k];
            if (!strstr(s, key)) {
                int title = strstr(s, "{Suggestion}") != NULL;
                key = title ? "{Suggestion}" : "{SUGGESTION}";
                form = title ? ll_ca_upper_first(e, form) : ll_ca_keep(e, ll_utf8_toupper(form));
            }
            if (!ll_strvec_contains(&out, form)) push_new(&out, ll_ca_replace(e, s, key, form));
        }
    }
    for (size_t k = 0; !used && k < found.n && out.n < MAX_SUGGESTIONS; k++) push_new(&out, found.items[k]);
    ll_strvec_free(&found);
    ll_strvec left = {0};
    for (size_t i = 0; i < out.n; i++)
        if (strcmp(out.items[i], original) != 0) ll_strvec_push(&left, out.items[i]);
    ll_strvec_free(&out);
    if (left.n) ll_filter_set_suggestions(c->rm, &left);
    else ll_strvec_free(&left);
    return 1;
}

/* "es" + unknown word: "és" + noun or adjective, or "es" + verb in the third person */
LL_CA_FILTER(ll_ca_find_suggestions_es) {
    int at = c->m->first_match;
    while (at <= c->m->last_match && (c->tokens[at].start < c->rm->from || c->tokens[at].sent_start)) at++;
    if (at + 1 > c->m->last_match) return 0;
    const char *es = c->tokens[at].text;
    ll_strvec similar = {0}, out = {0};
    int accent = 0, plain = 0;
    ll_speller_find_similar(c->lang->speller, c->tokens[at + 1].text, &similar);
    for (size_t i = 0; i < similar.n && out.n < 2 * MAX_SUGGESTIONS; i++) {
        const char *s = similar.items[i];
        ll_token t = {0};
        ll_catalan_tag_word_general(c->lang, s, &t.readings, &t.n_readings);
        if (ll_ca_reading(&t, "NP..[^0].*|NC.[SN].*|A...[SN].|V.P..S..|V.[NG].*|RG|PX..S...")) {
            ll_strvec_push(&out, CA_CAT(e, "és ", s));
            accent = 1;
        }
        if (ll_ca_reading(&t, "V...3.*") && !ll_ca_vowel_start(e, s)) {
            ll_strvec_push(&out, CA_CAT(e, "es ", ll_ca_lower(e, s)));
            plain = 1;
        }
        ll_readings_free(t.readings, t.n_readings);
    }
    ll_strvec_free(&similar);
    uint32_t cp = 0;
    ll_utf8_decode(es, &cp);
    for (size_t i = 0; ll_utf8_is_upper(cp) && i < out.n; i++) {
        char *title = ll_utf8_upper_first(out.items[i]);
        if (!title) break;
        free(out.items[i]);
        out.items[i] = title;
    }
    /* "és" is right: only the spelling rule applies */
    if (out.n == 0 || (ll_utf8_equal_fold(es, "és") && accent && !plain)) {
        ll_strvec_free(&out);
        return 0;
    }
    const char *message = CA_CAT(e, c->rm->message, accent ? " \"És\" (del verb 'ser') s'escriu amb accent." : "",
                                 plain ? " \"Es\" (pronom) acompanya un verb en tercera persona." : "");
    char *copy = strdup(message);
    if (copy) {
        free(c->rm->message);
        c->rm->message = copy;
    }
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

/* ------------------------------------------- checks of the suggestions */

/* Would the text be reported by the spelling rule, or as a wrong verb? */
static int is_misspelled(ll_language *lang, const char *text) {
    ll_engine none;
    ll_sentence_vec sv = {0};
    char err[64];
    int bad = 0;
    memset(&none, 0, sizeof(none));
    if (ll_analyze_text_internal(&none, lang, text, &sv, err, sizeof(err)) == 0 && sv.n) {
        ll_sentence *s = &sv.items[0];
        for (size_t i = 0; i < s->n_tokens && !bad; i++) bad = ll_ca_has_chunk(&s->tokens[i], "_incorrect_verb_");
        if (!bad) {
            ll_rule_match_vec found = {0};
            ll_spelling_match_sentence(lang, s->tokens, s->n_tokens, text, &found);
            bad = found.n > 0;
            ll_rule_match_vec_free(&found);
        }
    }
    ll_sentence_vec_free(&sv);
    return bad;
}

static int suppress_misspelled(ll_filter_ctx *c) {
    const char *suppress = ll_filter_ctx_arg(c, "suppressMatch"), *postag = ll_filter_ctx_arg(c, "SuppressPostag");
    if (!suppress) return 0;
    ll_strvec out = {0};
    for (size_t i = 0; i < c->rm->n_suggestions; i++) {
        const char *s = c->rm->suggestions[i];
        if (is_misspelled(c->lang, s)) continue;
        int bad = 0;
        if (postag) {
            ll_reading *r = NULL;
            size_t n = 0;
            ll_catalan_tag_word(c->lang, s, &r, &n);
            for (size_t k = 0; k < n && !bad; k++) bad = r[k].pos && *r[k].pos && ll_filter_full_match(postag, r[k].pos);
            ll_readings_free(r, n);
        }
        if (!bad) ll_strvec_push(&out, s);
    }
    int keep = out.n > 0 || strcasecmp(suppress, "false") == 0;
    ll_filter_set_suggestions(c->rm, &out);
    return keep;
}

static int check_postags(ll_filter_ctx *c) {
    const char *list = ll_filter_ctx_arg(c, "PostagsList");
    if (!list) return 0;
    ll_strvec out = {0};
    for (size_t i = 0; i < c->rm->n_suggestions; i++) {
        char *words = strdup(c->rm->suggestions[i]), *tags = strdup(list), *w = NULL, *t = NULL;
        char *word = words ? strtok_r(words, " \t\r\n", &w) : NULL, *tag = tags ? strtok_r(tags, ",", &t) : NULL;
        int ok = word && tag;
        while (ok && word && tag) {
            ll_reading *r = NULL;
            size_t n = 0;
            ll_catalan_tag_word(c->lang, word, &r, &n);
            ok = 0;
            for (size_t k = 0; k < n && !ok; k++) ok = r[k].pos && *r[k].pos && ll_filter_full_match(tag, r[k].pos);
            ll_readings_free(r, n);
            word = strtok_r(NULL, " \t\r\n", &w);
            tag = strtok_r(NULL, ",", &t);
        }
        if (ok && !word && !tag) ll_strvec_push(&out, c->rm->suggestions[i]);
        free(words);
        free(tags);
    }
    if (out.n == 0) return 0;
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

/* ---------------------------------------------------------------- generic */

LL_CA_FILTER(ll_ca_adapt_suggestions) {
    const char *original = ll_ca_slice(e, c, c->rm->from, c->rm->to);
    ll_strvec out = {0};
    for (size_t i = 0; i < c->rm->n_suggestions; i++)
        ll_strvec_push_owned(&out, ll_catalan_adapt_suggestion(c->lang, c->rm->suggestions[i], original));
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

LL_CA_FILTER(ll_ca_advanced_synthesizer) {
    int keep = ll_filter_advanced_synthesizer(c, NULL, ll_ca_verb_from_noun);
    if (keep != 1) return keep;
    ll_strvec out = {0};
    for (size_t i = 0; i < c->rm->n_suggestions; i++) ll_strvec_push(&out, ll_ca_adapt(e, c->rm->suggestions[i], ""));
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

static int whitespace_check(ll_filter_ctx *c) {
    const char *space = ll_filter_ctx_arg(c, "whitespaceChar"), *position = ll_filter_ctx_arg(c, "position");
    int i = position ? pattern_position(c, position) : -1;
    if (!space || i < 1) return 0;
    size_t from = c->tokens[i - 1].end, to = c->tokens[i].start, n = strlen(space);
    return !(to >= from + n && memcmp(c->text + to - n, space, n) == 0);
}

/* The word with the case of its lemma. */
static const char *sentence_case(ll_ca_env *e, const ll_token *t) {
    const char *lower = ll_ca_lower(e, t->text), *title;
    if (t->typographic_apostrophe) lower = ll_ca_replace(e, lower, "'", "’");
    title = ll_ca_upper_first(e, lower);
    int has_title = 0;
    for (size_t i = 0; i < t->n_readings; i++) {
        const ll_reading *r = &t->readings[i];
        if (!r->pos || !*r->pos || !r->lemma) return title;
        const char *lemma = ll_arena_strndup(&e->arena, r->lemma, strcspn(r->lemma, " "));
        if (!ll_is_not_all_lowercase(lemma)) return lower;
        has_title |= ll_is_capitalized_word(lemma);
    }
    return has_title ? title : t->text;
}

static int is_punctuation(const char *s) {
    uint32_t cp;
    size_t n = ll_utf8_decode(s, &cp);
    return n && !s[n] && ll_utf8_is_punctuation(cp);
}

LL_CA_FILTER(ll_ca_to_sentence_case) {
    int first = c->m->first_match, n = c->m->last_match - first + 1, started = 0;
    const char *out = "", *original = "";
    for (int i = first; i < n; i++) { /* an index of the tokens of the pattern, that starts at the position of the first */
        const ll_token *t = &c->tokens[first + i];
        if (t->start < c->rm->from || t->end > c->rm->to) continue;
        const char *s = sentence_case(e, t);
        if (i + 1 < n && strcmp(t[1].text, ".") == 0) {
            if (ll_utf8_len(s) == 1) s = ll_ca_keep(e, ll_utf8_toupper(s));
            else if (strcmp(s, "corp") == 0) s = "Corp";
        }
        if (!started && *t->text && !is_punctuation(t->text)) {
            started = 1;
            out = CA_CAT(e, out, ll_ca_upper_first(e, s));
            original = CA_CAT(e, original, t->text);
        } else {
            const char *space = t->whitespace_before ? " " : "";
            out = CA_CAT(e, out, space, s);
            original = CA_CAT(e, original, space, t->text);
        }
    }
    if (strcmp(out, original) == 0) return 0;
    ll_strvec v = {0};
    ll_strvec_push(&v, out);
    ll_filter_set_suggestions(c->rm, &v);
    return 1;
}

/* LanguageTool asks a server for the new sentence. Without it, the match stays as it is. */
static int remote_rewrite(ll_filter_ctx *c) { return !is_true(ll_filter_ctx_arg(c, "suppressMatch")); }

static int multitoken_speller(ll_filter_ctx *c) { return ll_filter_multitoken_speller(c, NULL); }

/* -------------------------------------------------------------- dispatch */

#define CORE "org.languagetool.rules."
#define CA "org.languagetool.rules.ca."

static const ll_filter_def ca_filters[] = {
    {CORE "AdaptSuggestionsFilter", ll_ca_adapt_suggestions, 0},
    {CORE "AddCommasFilter", ll_filter_add_commas, 0},
    {CORE "CheckPostagsInSuggestionFilter", check_postags, 0},
    {CORE "ConvertToSentenceCaseFilter", ll_ca_to_sentence_case, 0},
    {CORE "SuppressIfAnyRuleMatchesFilter", ll_filter_suppress_if_any, 0},
    {CORE "WhitespaceCheckFilter", whitespace_check, 0},
    {CORE "patterns.ApostropheTypeFilter", ll_filter_apostrophe_type, 0},
    {CORE "spelling.multitoken.MultitokenSpellerFilter", multitoken_speller, 1},
    {CA "AdjustPronounsFilter", ll_ca_adjust_pronouns, 0},
    {CA "AdjustVerbSuggestionsFilter", ll_ca_adjust_verb, 0},
    {CA "AdvancedSynthesizerFilter", ll_ca_advanced_synthesizer, 0},
    {CA "AnarASuggestionsFilter", ll_ca_anar_a, 0},
    {CA "CatalanNumberInWordFilter", ll_ca_number_in_word, 0},
    {CA "CatalanNumberSpellerFilter", ll_ca_number_speller, 0},
    {CA "CatalanRemoteRewriteFilter", remote_rewrite, 0},
    {CA "CatalanSuppressMisspelledSuggestionsFilter", suppress_misspelled, 0},
    {CA "ConvertToGenderAndNumberFilter", ll_ca_gender_and_number, 0},
    {CA "DateCheckFilter", date_check, 0},
    {CA "DiacriticsCheckFilter", ll_ca_diacritics_check, 0},
    {CA "DonarTempsSuggestionsFilter", ll_ca_donar_temps, 0},
    {CA "DonarseliBeFilter", ll_ca_donarseli_be, 0},
    {CA "EnNoInfinitiuSuggestionFilter", ll_ca_en_no_infinitiu, 0},
    {CA "FindSuggestionsEsFilter", ll_ca_find_suggestions_es, 0},
    {CA "FindSuggestionsFilter", ll_ca_find_suggestions, 0},
    {CA "NewYearDateFilter", new_year_date, 0},
    {CA "OblidarseSugestionsFilter", ll_ca_oblidarse, 0},
    {CA "PortarGerundiSuggestionsFilter", ll_ca_portar_gerundi, 0},
    {CA "PortarTempsSuggestionsFilter", ll_ca_portar_temps, 0},
    {CA "PossessiusRedundantsFilter", ll_ca_possessius, 0},
    {CA "PostponedAdjectiveConcordanceFilter", ll_ca_postponed_adjective, 0},
    {CA "SynthesizeWithAnyDeterminerFilter", ll_ca_with_any_determiner, 0},
    {CA "SynthesizeWithDAFilter", ll_ca_with_article, 0},
    {CA "TextToNumberFilter", ll_ca_text_to_number, 0},
};
#define N_FILTERS (sizeof(ca_filters) / sizeof(ca_filters[0]))

int ll_catalan_filter_is_supported(const char *cls) { return ll_filter_table_has(ca_filters, N_FILTERS, cls); }

int ll_catalan_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                            const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    return ll_filter_table_apply(ca_filters, N_FILTERS, rule, tokens, n_tokens, text, m, rm, lang);
}

/* --------------------------------------------------------------- loading */

static void confusion_free(void *p) {
    confusion *e = (confusion *)p;
    if (!e) return;
    free(e->word);
    ll_strvec_free(&e->tags);
    free(e);
}

int ll_catalan_filters_load(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    ca_filter_state *st = (ca_filter_state *)calloc(1, sizeof(*st));
    if (!st) return -1;
    lang->filter_state = st;
    ll_strmap_init(&st->confusions);
    char path[4096], *content = NULL, *save = NULL;
    snprintf(path, sizeof(path), "%s/confusion_pairs.txt", data_dir);
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) return -1;
    for (char *line = strtok_r(content, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        char *word = strchr(line, ';'), *tag = word ? strchr(word + 1, ';') : NULL;
        if (line[0] == '#' || !tag) continue;
        *word++ = '\0';
        *tag++ = '\0';
        tag[strcspn(tag, " \t;")] = '\0';
        confusion *e = (confusion *)ll_strmap_get(&st->confusions, line);
        if (!e) {
            e = (confusion *)calloc(1, sizeof(*e));
            if (!e) break;
            e->word = strdup(word);
            ll_strmap_put(&st->confusions, line, e, confusion_free);
        }
        ll_strvec_push(&e->tags, tag);
    }
    free(content);
    return 0;
}

void ll_catalan_filters_free(ll_language *lang) {
    ca_filter_state *st = (ca_filter_state *)lang->filter_state;
    if (!st) return;
    ll_strmap_free(&st->confusions, confusion_free);
    free(st);
    lang->filter_state = NULL;
}
