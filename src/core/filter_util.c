#include "core/filter_util.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* ---------------------------------------------------------------- helpers */

void ll_filter_set_suggestions(ll_rule_match *rm, ll_strvec *v) {
    for (size_t i = 0; i < rm->n_suggestions; i++) free(rm->suggestions[i]);
    free(rm->suggestions);
    rm->suggestions = v->items;
    rm->n_suggestions = v->n;
    memset(v, 0, sizeof(*v));
}

int ll_strvec_contains(const ll_strvec *v, const char *s) {
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], s) == 0) return 1;
    return 0;
}

char *ll_str_replace_all(const char *s, const char *from, const char *to) {
    size_t fl = strlen(from), tl = strlen(to), count = 0;
    for (const char *p = s; (p = strstr(p, from)); p += fl) count++;
    char *out = (char *)malloc(strlen(s) + count * tl + 1), *o = out;
    if (!out) return NULL;
    for (const char *hit; (hit = strstr(s, from)); s = hit + fl) {
        memcpy(o, s, (size_t)(hit - s));
        o += hit - s;
        memcpy(o, to, tl);
        o += tl;
    }
    strcpy(o, s);
    return out;
}

static void replace_in(char **s, const char *from, const char *to) {
    char *r = *s && to ? ll_str_replace_all(*s, from, to) : NULL;
    if (!r) return;
    free(*s);
    *s = r;
}

/* {suggestion}, {Suggestion} and {SUGGESTION} */
char *ll_filter_fill_suggestion(const char *pattern, const char *word) {
    char *out = strdup(pattern);
    char *cap = ll_utf8_upper_first(word), *up = ll_utf8_toupper(word);
    replace_in(&out, "{suggestion}", word);
    replace_in(&out, "{Suggestion}", cap);
    replace_in(&out, "{SUGGESTION}", up);
    free(cap);
    free(up);
    return out;
}

int ll_filter_full_match(const char *pattern, const char *s) {
    ll_regex_pool pool = {0};
    ll_regex *re = NULL;
    char err[64];
    int ok = s && ll_regex_compile(&pool, pattern, 0, 1, &re, err, sizeof(err)) == 0 && ll_regex_match(re, s);
    ll_regex_pool_free(&pool);
    return ok;
}

const char *ll_filter_ctx_arg(const ll_filter_ctx *c, const char *key) { return ll_filter_arg(c->args, key); }

static int is_number(const char *s) {
    if (!s || !*s) return 0;
    for (; *s; s++)
        if (*s < '0' || *s > '9') return 0;
    return 1;
}

/* Integer.parseInt() for the non-negative numbers found in text. */
int ll_filter_parse_int(const char *s, int *out) {
    if (!is_number(s) || strlen(s) > 9) return 0;
    *out = atoi(s);
    return 1;
}

/* ------------------------------------------------------------------ dates */

static int name_index(const char *s, const char *const *prefixes, const int *numbers, int n) {
    char *plain = ll_str_replace_all(s, "\xC2\xAD", ""); /* soft hyphen */
    char *lower = plain ? ll_utf8_tolower(plain) : NULL;
    int found = -1;
    for (int i = 0; lower && i < n && found < 0; i++)
        if (strncmp(lower, prefixes[i], strlen(prefixes[i])) == 0) found = numbers[i];
    free(plain);
    free(lower);
    return found;
}

static int weekday_from(const ll_date_locale *loc, const char *s) {
    return name_index(s, loc->weekday_prefixes, loc->weekday_numbers, loc->n_weekday_prefixes);
}

static int month_from(const ll_date_locale *loc, const char *s) {
    int month = 0;
    if (is_number(s)) return ll_filter_parse_int(s, &month) ? month : 0;
    month = name_index(s, loc->month_prefixes, loc->month_numbers, loc->n_month_prefixes);
    return month < 0 ? 0 : month;
}

/* DAY_OF_MONTH_PATTERN (\d+).* */
static int day_from(const char *s) { return strspn(s, "0123456789") < 9 ? atoi(s) : 0; }

static int date_is_valid(int d, int m, int y) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (y < 1 || m < 1 || m > 12 || d < 1) return 0;
    int leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return d <= days[m - 1] + (m == 2 && leap);
}

static int weekday_of(int d, int m, int y) {
    static const int offsets[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + offsets[m - 1] + d) % 7;
}

static void today(int *d, int *m, int *y) {
    *d = 1, *m = 1, *y = 2014; /* TestHackHelper.isJUnitTest() */
    if (ll_get_test_mode()) return;
    time_t now = time(NULL);
    struct tm tm;
#ifdef _WIN32
    if (localtime_s(&tm, &now) != 0) return;
#else
    if (!localtime_r(&now, &tm)) return;
#endif
    *d = tm.tm_mday, *m = tm.tm_mon + 1, *y = tm.tm_year + 1900;
}

static char *join_tokens(const ll_filter_ctx *c, int from, int to, int replaced, const char *with) {
    size_t cap = 1;
    for (int i = from; i <= to; i++) cap += strlen(i == replaced ? with : c->tokens[i].text) + 1;
    char *out = (char *)calloc(cap, 1);
    for (int i = from; out && i <= to; i++) {
        if (i > from && c->tokens[i].whitespace_before) strcat(out, " ");
        strcat(out, i == replaced ? with : c->tokens[i].text);
    }
    return out;
}

static int token_ref(const ll_filter_ctx *c, const char *key) {
    const char *v = ll_filter_ctx_arg(c, key);
    return v ? ll_filter_ref_index(c->m, c->n_tokens, atoi(v)) : -1;
}

static void push_date(ll_strvec *out, const ll_date_locale *loc, char *s) {
    if (s && loc->adjust) s = loc->adjust(s);
    if (s) ll_strvec_push_owned(out, s);
}

int ll_filter_date_check(ll_filter_ctx *c, const ll_date_locale *loc) {
    int wpos = token_ref(c, "weekDay"), dpos = token_ref(c, "day"), mpos = token_ref(c, "month");
    int ypos = token_ref(c, "year"), full = token_ref(c, "date"); /* yyyy-mm-dd */
    int day = 0, month = 0;
    if (wpos < 0) return 0;
    int td, tm, this_year, year;
    today(&td, &tm, &this_year);
    int weekday = weekday_from(loc, c->tokens[wpos].text);
    if (full >= 0) {
        dpos = ypos = full;
        if (sscanf(c->tokens[full].text, "%4d-%2d-%2d", &year, &month, &day) != 3) return 0;
    } else {
        if (dpos < 0 || mpos < 0) return 0;
        day = day_from(c->tokens[dpos].text), month = month_from(loc, c->tokens[mpos].text);
    }
    if (ypos < 0) year = this_year;
    else if (full < 0 && !ll_filter_parse_int(c->tokens[ypos].text, &year)) return 0;
    if (weekday < 0 || !date_is_valid(day, month, year)) return 0;
    int real = weekday_of(day, month, year);
    if (real == weekday) return 0;

    ll_strvec sugg = {0};
    char num[32];
    snprintf(num, sizeof(num), "%d", this_year);
    if (ypos >= 0 && date_is_valid(day, month, this_year) && weekday_of(day, month, this_year) == weekday) {
        char *message = ll_str_replace_all(loc->wrong_year, "{currentYear}", num);
        if (!message) return 0;
        free(c->rm->message);
        c->rm->message = message;
        c->rm->from = c->tokens[ypos].start;
        c->rm->to = c->tokens[ypos].end;
        if (full >= 0) snprintf(num, sizeof(num), "%d-%02d-%02d", this_year, month, day);
        ll_strvec_push(&sugg, num);
        ll_filter_set_suggestions(c->rm, &sugg);
        return 1;
    }
    replace_in(&c->rm->message, "{realDay}", loc->weekdays[real]);
    replace_in(&c->rm->message, "{day}", loc->weekdays[weekday]);
    replace_in(&c->rm->message, "{currentYear}", num);
    int from = wpos < dpos ? wpos : dpos, to = wpos < dpos ? dpos : wpos;
    c->rm->from = c->tokens[from].start;
    c->rm->to = c->tokens[to].end;

    const char *model = c->tokens[wpos].text; /* StringTools.preserveCase() */
    char *name = ll_is_all_uppercase(model)      ? ll_utf8_toupper(loc->weekdays[real])
                 : ll_is_capitalized_word(model) ? ll_utf8_upper_first(loc->weekdays[real])
                                                 : strdup(loc->weekdays[real]);
    if (name) push_date(&sugg, loc, join_tokens(c, from, to, wpos, name));
    free(name);
    for (int diff = 1; diff < 7; diff++) {
        int other = 0;
        if (date_is_valid(day - diff, month, year) && weekday_of(day - diff, month, year) == weekday)
            other = day - diff;
        else if (date_is_valid(day + diff, month, year) && weekday_of(day + diff, month, year) == weekday)
            other = day + diff;
        if (!other) continue;
        if (full >= 0) /* the day is not padded */
            snprintf(num, sizeof(num), "%.8s%d", c->tokens[full].text, other);
        else
            snprintf(num, sizeof(num), "%d", other);
        push_date(&sugg, loc, join_tokens(c, from, to, dpos, num));
        break;
    }
    ll_filter_set_suggestions(c->rm, &sugg);
    return 1;
}

static int date_args(const ll_filter_ctx *c, const ll_date_locale *loc, int *d, int *m, int *y) {
    const char *ds = ll_filter_ctx_arg(c, "day"), *ms = ll_filter_ctx_arg(c, "month"), *ys = ll_filter_ctx_arg(c, "year");
    if (!ds || !ms || !ll_filter_parse_int(ys, y)) return 0;
    *d = day_from(ds);
    *m = month_from(loc, ms);
    return 1;
}

int ll_filter_future_date(ll_filter_ctx *c, const ll_date_locale *loc) {
    int d, m, y, td, tm, ty;
    if (!date_args(c, loc, &d, &m, &y)) return 0;
    today(&td, &tm, &ty);
    /* Calendar.after() is lenient: day 0 is the last day of the month before. */
    if (m > 12) y += (m - 1) / 12, m = (m - 1) % 12 + 1;
    if (d < 1) m--, d = 31;
    return y != ty ? y > ty : m != tm ? m > tm : d > td;
}

/* The message carries its <suggestion> elements, which are read again. */
static void replace_in_match(ll_rule_match *rm, const char *from, const char *to) {
    replace_in(&rm->message, from, to);
    for (size_t i = 0; i < rm->n_suggestions; i++) replace_in(&rm->suggestions[i], from, to);
}

static int new_year(ll_filter_ctx *c, int month, int year) {
    int td, tm, ty;
    today(&td, &tm, &ty);
    if (tm != 1 || month == 12 || year + 1 != ty) return 0;
    char num[16];
    snprintf(num, sizeof(num), "%d", year);
    replace_in_match(c->rm, "{year}", num);
    snprintf(num, sizeof(num), "%d", ty);
    replace_in_match(c->rm, "{realYear}", num);
    return 1;
}

int ll_filter_new_year_date(ll_filter_ctx *c, const ll_date_locale *loc) {
    int d, m, y;
    return date_args(c, loc, &d, &m, &y) && date_is_valid(d, m, y) && new_year(c, m, y);
}

int ll_filter_ymd_new_year_date(ll_filter_ctx *c, const ll_date_locale *loc) {
    const char *date = ll_filter_ctx_arg(c, "date");
    int d, m, y, end = 0;
    if (!date || sscanf(date, "%4d-%2d-%2d%n", &y, &m, &d, &end) != 3 || date[end]) return 0;
    if (!date_is_valid(d, m, y) || !new_year(c, m, y)) return 0;
    char real[32];
    snprintf(real, sizeof(real), "%d%s", y + 1, strchr(date, '-'));
    replace_in_match(c->rm, "{realDate}", real);
    return 1;
}

int ll_filter_date_range(ll_filter_ctx *c) {
    int x, y;
    return ll_filter_parse_int(ll_filter_ctx_arg(c, "x"), &x) && ll_filter_parse_int(ll_filter_ctx_arg(c, "y"), &y) && x >= y;
}

/* -------------------------------------------------------------- synthesis */

static const ll_reading *select_reading(const ll_token *t, const char *pattern) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (ll_filter_full_match(pattern, t->readings[i].pos ? t->readings[i].pos : "UNKNOWN")) return &t->readings[i];
    return t->n_readings ? &t->readings[0] : NULL;
}

/* "3", "marker" or "marker2" -> token index, or -1 */
static int token_from(const ll_filter_ctx *c, const char *s) {
    int n = c->m->last_match - c->m->first_match + 1, i = 0;
    if (!s) return -1;
    if (strncmp(s, "marker", 6) == 0) {
        while (i < n && c->tokens[c->m->first_match + i].start < c->rm->from) i++;
        i += 1 + atoi(s + 6);
    } else {
        i = atoi(s);
    }
    return i < 1 || i > n ? -1 : c->m->first_match + i - 1;
}

static void expand_groups(char **out, const char *pattern, const char *tag, char letter) {
    ll_regex_pool pool = {0};
    ll_regex *re = NULL;
    char err[64];
    if (tag && ll_regex_compile(&pool, pattern, 0, 1, &re, err, sizeof(err)) == 0) {
        for (uint32_t g = 1; g <= re->capture_count && g < 10; g++) {
            char key[4] = {'\\', letter, (char)('0' + g), 0}, ref[3] = {'$', (char)('0' + g), 0};
            char *value = ll_regex_replace_all(re, tag, ref);
            replace_in(out, key, value);
            free(value);
        }
    }
    ll_regex_pool_free(&pool);
}

/* getCompositePostag() */
static char *composite_tag(const char *lemma_select, const char *tag_select, const char *original,
                           const char *desired, const char *replace) {
    if (strcmp(replace, "keepPronoun") == 0) {
        const char *pronoun = original ? strchr(original, ':') : NULL;
        if (!pronoun || !pronoun[1] || strchr(pronoun + 1, ':')) return strdup(desired);
        size_t verb = strcspn(desired, ":");
        char *out = (char *)malloc(verb + strlen(pronoun) + 1);
        if (!out) return NULL;
        memcpy(out, desired, verb);
        strcpy(out + verb, pronoun);
        return out;
    }
    char *out = strdup(replace);
    if (original && ll_filter_full_match(lemma_select, original) && ll_filter_full_match(tag_select, desired)) {
        expand_groups(&out, lemma_select, original, 'a');
        expand_groups(&out, tag_select, desired, 'b');
    }
    return out;
}

int ll_filter_advanced_synthesizer(ll_filter_ctx *c, int (*skip_form)(const char *form, const char *tag),
                                   const char *(*new_lemma)(const char *lemma)) {
    const char *lemma_select = ll_filter_ctx_arg(c, "lemmaSelect"), *tag_select = ll_filter_ctx_arg(c, "postagSelect");
    const char *replace = ll_filter_ctx_arg(c, "postagReplace");
    int li = token_from(c, ll_filter_ctx_arg(c, "lemmaFrom")), pi = token_from(c, ll_filter_ctx_arg(c, "postagFrom"));
    if (!lemma_select || !tag_select || li < 0 || pi < 0) return 0;
    const ll_reading *lr = select_reading(&c->tokens[li], lemma_select);
    const ll_reading *pr = select_reading(&c->tokens[pi], tag_select);
    if (!lr || !pr || !pr->pos) return 0;
    const char *lemma = ll_filter_ctx_arg(c, "newLemma");
    if (!lemma || !*lemma) lemma = lr->lemma;
    else if (*lemma == '_') lemma = new_lemma && lr->lemma ? new_lemma(lr->lemma) : NULL;
    if (!lemma) return 0;
    char *tag = replace ? composite_tag(lemma_select, tag_select, lr->pos, pr->pos, replace) : strdup(pr->pos);
    if (!tag) return 0;
    ll_strvec forms = {0}, out = {0};
    ll_synth_forms(&c->lang->synth, lemma, tag, 1, &forms);
    if (forms.n == 0) {
        free(tag);
        return 2;
    }
    int capitalized = ll_is_capitalized_word(c->tokens[li].text), upper = ll_is_all_uppercase(c->tokens[li].text);
    int used = 0;
    for (size_t i = 0; i < c->rm->n_suggestions; i++) {
        const char *pattern = c->rm->suggestions[i];
        for (size_t k = 0; k < forms.n; k++) {
            if (skip_form && skip_form(forms.items[k], tag)) continue;
            if (strstr(pattern, "{suggestion}") || strstr(pattern, "{Suggestion}") || strstr(pattern, "{SUGGESTION}"))
                used = 1;
            char *form = upper         ? ll_utf8_toupper(forms.items[k])
                         : capitalized ? ll_utf8_upper_first(forms.items[k])
                                       : strdup(forms.items[k]);
            char *s = form ? ll_filter_fill_suggestion(pattern, form) : NULL;
            free(form);
            if (s && !ll_strvec_contains(&out, s)) ll_strvec_push_owned(&out, s);
            else free(s);
        }
    }
    for (size_t k = 0; !used && k < forms.n; k++) ll_strvec_push(&out, forms.items[k]);
    ll_strvec_free(&forms);
    free(tag);
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

/* ------------------------------------------------------------- multitoken */

static int is_misspelled_text(ll_language *lang, const char *s, int (*is_misspelled)(ll_language *lang, const char *word)) {
    ll_raw_token_vec raw = {0};
    int bad = 0;
    if (ll_tokenize(lang, s, &raw) != 0) return 0;
    for (size_t i = 0; i < raw.n && !bad; i++) bad = is_misspelled(lang, raw.items[i].text);
    ll_raw_token_vec_free(&raw);
    return bad;
}

/* StringTools.isPunctuationMark() || isNotWordString() */
static int is_not_word(const char *s) {
    uint32_t cp;
    for (size_t n; *s && (n = ll_utf8_decode(s, &cp)); s += n)
        if (ll_utf8_is_letter(cp)) return 0;
    return 1;
}

int ll_filter_multitoken_speller(ll_filter_ctx *c, int (*is_misspelled)(ll_language *lang, const char *word)) {
    int ignored = 1;
    for (int i = c->m->first_match; i <= c->m->last_match; i++) ignored &= c->tokens[i].ignore_spelling != 0;
    if (ignored) return 0;
    char *raw = strndup(c->text + c->rm->from, c->rm->to - c->rm->from);
    char *error = raw ? ll_str_replace_all(raw, "\xE2\x80\x99", "'") : NULL;
    free(raw);
    if (!error) return 0;
    ll_strvec found = {0}, out = {0};
    ll_multitoken_suggest(c->lang->multitoken, c->lang, is_misspelled ? is_misspelled : ll_speller_rejects, error,
                          is_misspelled && !is_misspelled_text(c->lang, error, is_misspelled), &found);
    int all_upper = ll_utf8_len(error) > 4 && ll_is_all_uppercase(error);
    int start = 1;
    while (start < c->n_tokens && is_not_word(c->tokens[start].text)) start++;
    for (size_t i = 0; i < found.n; i++) {
        char *lower = ll_utf8_tolower(found.items[i]);
        char *s = NULL;
        if (all_upper) s = ll_utf8_toupper(found.items[i]);
        else if (c->m->first_match == start && lower && strcmp(lower, found.items[i]) == 0)
            s = ll_utf8_upper_first(found.items[i]);
        else s = strdup(found.items[i]);
        free(lower);
        if (s && !ll_strvec_contains(&out, s) && strcmp(s, error) != 0) ll_strvec_push(&out, s);
        free(s);
    }
    ll_strvec_free(&found);
    free(error);
    if (out.n == 0) return 0;
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

/* -------------------------------------------------------- other shared ones */

static int is_true(const char *arg) { return arg && strcasecmp(arg, "true") == 0; }

/* StringTools.isPunctuationOrSymbol() */
static int is_punctuation_or_symbol(const char *s) {
    uint32_t cp;
    size_t n = ll_utf8_decode(s, &cp);
    return n && !s[n] && (cp == '\'' || ll_utf8_is_punctuation(cp) || ll_utf8_is_symbol(cp));
}

static int is_opening_quote(const char *s) {
    static const char *const quotes[] = {"«", "“", "\"", "‘", "'", "„", "¿", "¡"};
    for (size_t i = 0; i < sizeof(quotes) / sizeof(quotes[0]); i++)
        if (strcmp(s, quotes[i]) == 0) return 1;
    return 0;
}

static void push_joined(ll_strvec *out, const char *before, const char *text, size_t n, const char *after) {
    size_t cap = strlen(before) + n + strlen(after) + 1;
    char *s = (char *)malloc(cap);
    if (!s) return;
    snprintf(s, cap, "%s%.*s%s", before, (int)n, text, after);
    ll_strvec_push_owned(out, s);
}

int ll_filter_add_commas(ll_filter_ctx *c) {
    ll_rule_match *rm = c->rm;
    const ll_token *tokens = c->tokens;
    int from = 1;
    while (from < c->n_tokens && tokens[from].start < rm->from) from++;
    int to = from;
    while (to < c->n_tokens && tokens[to].end < rm->to) to++;
    if (to >= c->n_tokens) return 0;
    const ll_token *next = to + 1 < c->n_tokens ? &tokens[to + 1] : NULL;
    int before_ok = from == 1 || is_punctuation_or_symbol(tokens[from - 1].text) ||
                    ll_is_capitalized_word(tokens[from].text);
    int after_ok = next && is_punctuation_or_symbol(next->text) &&
                   !(next->whitespace_before && is_opening_quote(next->text));
    if (before_ok && after_ok) return 0;
    const char *match = c->text + rm->from;
    size_t len = rm->to - rm->from, start = tokens[from].start;
    if (tokens[from].whitespace_before)
        while (start > 0 && ((unsigned char)c->text[--start] & 0xC0) == 0x80) {}
    ll_strvec out = {0};
    if (is_true(ll_filter_ctx_arg(c, "suggestSemicolon")) && strcmp(tokens[from - 1].text, ",") == 0 && !after_ok) {
        push_joined(&out, "; ", match, len, ",");
        push_joined(&out, ", ", match, len, ",");
        rm->from = tokens[from - 1].start;
        rm->to = tokens[to].end;
    } else if (before_ok) {
        push_joined(&out, "", tokens[to].text, strlen(tokens[to].text), ",");
        rm->from = tokens[to].start;
    } else if (after_ok) {
        push_joined(&out, ", ", tokens[from].text, strlen(tokens[from].text), "");
        rm->from = start;
        rm->to = tokens[from].end;
    } else {
        push_joined(&out, ", ", match, len, ",");
        rm->from = start;
        rm->to = tokens[to].end;
    }
    ll_filter_set_suggestions(rm, &out);
    return 1;
}

int ll_filter_apostrophe_type(ll_filter_ctx *c) {
    const char *word = ll_filter_ctx_arg(c, "wordFrom"), *curly = ll_filter_ctx_arg(c, "hasTypographicalApostrophe");
    int i = token_from(c, word);
    return curly && i >= 0 && (c->tokens[i].typographic_apostrophe != 0) == is_true(curly);
}

static int list_contains(const char *csv, const char *id) {
    size_t n = strlen(id);
    for (const char *p = csv; *p; p += strspn(p, ",")) {
        size_t k = strcspn(p, ",");
        if (k == n && strncmp(p, id, n) == 0) return 1;
        p += k;
    }
    return 0;
}

/* Does any of the rules match the sentence around from..to? */
static int any_rule_matches(ll_language *lang, const char *ids, const char *sentence, size_t from, size_t to) {
    ll_engine none;
    ll_sentence_vec sv = {0};
    char err[128];
    int found = 0;
    memset(&none, 0, sizeof(none));
    if (ll_analyze_text_internal(&none, lang, sentence, &sv, err, sizeof(err)) != 0) return 0;
    for (size_t i = 0; sv.n && i < lang->grammar.n_rules && !found; i++) {
        ll_rule *r = &lang->grammar.rules[i];
        if (!r->id || !list_contains(ids, r->id) || (r->unsupported && *r->unsupported)) continue;
        if (r->has_filter && !ll_filter_is_supported(lang, r->filter_class)) continue;
        ll_sentence *s = &sv.items[0];
        ll_rule_match_vec found_matches = {0};
        ll_rule_match_sentence_ex(r, s->tokens, s->n_tokens, s->pre_tokens, s->n_pre_tokens, sentence, lang,
                                  &found_matches);
        for (size_t k = 0; k < found_matches.n && !found; k++) {
            const ll_rule_match *m = &found_matches.items[k];
            found = (m->to >= from && m->to <= to) || (to >= m->from && to <= m->to);
        }
        ll_rule_match_vec_free(&found_matches);
    }
    ll_sentence_vec_free(&sv);
    return found;
}

int ll_filter_suppress_if_any(ll_filter_ctx *c) {
    const char *ids = ll_filter_ctx_arg(c, "ruleIDs");
    if (!ids || c->n_tokens == 0) return 0;
    size_t start = c->tokens[0].sent_text_start, end = c->tokens[0].sent_text_end;
    if (end <= start) end = strlen(c->text);
    int keep = 1;
    for (size_t i = 0; i < c->rm->n_suggestions && keep; i++) {
        const char *s = c->rm->suggestions[i];
        size_t before = c->rm->from - start, after = end - c->rm->to, n = strlen(s);
        char *sentence = (char *)malloc(before + n + after + 1);
        if (!sentence) break;
        memcpy(sentence, c->text + start, before);
        memcpy(sentence + before, s, n);
        memcpy(sentence + before + n, c->text + c->rm->to, after);
        sentence[before + n + after] = '\0';
        keep = !any_rule_matches(c->lang, ids, sentence, before, c->rm->to - start);
        free(sentence);
    }
    return keep;
}

/* ----------------------------------------------------------------- tables */

int ll_filter_table_has(const ll_filter_def *defs, size_t n, const char *cls) {
    for (size_t i = 0; cls && i < n; i++)
        if (strcmp(cls, defs[i].cls) == 0) return 1;
    return 0;
}

int ll_filter_table_apply(const ll_filter_def *defs, size_t n, ll_rule *rule, ll_token *tokens, size_t n_tokens,
                          const char *text, const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    if (!rule || !rule->has_filter || !rule->filter_class || !*rule->filter_class) return 1;
    size_t i = 0;
    while (i < n && strcmp(rule->filter_class, defs[i].cls) != 0) i++;
    if (i == n) return 1;
    ll_filter_args args = {0};
    ll_filter_ctx c = {tokens, (int)n_tokens, text, m, rule, rm, lang, &args};
    if (!defs[i].raw_args && (!m || ll_filter_args_parse(rule->filter_args, tokens, (int)n_tokens, m, &args) != 0))
        return 0;
    int keep = defs[i].apply(&c);
    ll_filter_args_free(&args);
    return keep;
}

static uint32_t *cps_from_utf8(const char *s, int *out_len) {
    size_t len = strlen(s);
    uint32_t *cps = (uint32_t *)malloc((len + 1) * sizeof(uint32_t));
    if (!cps) return NULL;
    size_t i = 0;
    int n = 0;
    while (i < len) {
        uint32_t cp;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        cps[n++] = cp;
        i += k;
    }
    *out_len = n;
    return cps;
}

/* SymSpell EditDistance (optimal string alignment); -1 when over max_dist. */
int ll_filter_damerau(const char *base, const char *s2, int max_dist) {
    if (!base) base = "";
    if (!s2) s2 = "";
    int n1 = 0, n2 = 0;
    uint32_t *a = cps_from_utf8(base, &n1);
    uint32_t *b = cps_from_utf8(s2, &n2);
    if (!a || !b) { free(a); free(b); return -1; }
    int cols = n2 + 1;
    int *d = (int *)calloc((size_t)(n1 + 1) * (size_t)cols, sizeof(int));
    if (!d) { free(a); free(b); return -1; }
    for (int i = 0; i <= n1; i++) d[i * cols] = i;
    for (int j = 0; j <= n2; j++) d[j] = j;
    for (int i = 1; i <= n1; i++) {
        for (int j = 1; j <= n2; j++) {
            int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int v = d[(i - 1) * cols + j] + 1;
            int v2 = d[i * cols + j - 1] + 1;
            if (v2 < v) v = v2;
            v2 = d[(i - 1) * cols + j - 1] + cost;
            if (v2 < v) v = v2;
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                v2 = d[(i - 2) * cols + j - 2] + 1;
                if (v2 < v) v = v2;
            }
            d[i * cols + j] = v;
        }
    }
    int res = d[n1 * cols + n2];
    free(d); free(a); free(b);
    if (max_dist >= 0 && res > max_dist) return -1;
    return res;
}
