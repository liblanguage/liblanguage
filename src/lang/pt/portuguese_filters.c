#include "lang/pt/portuguese.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <utf8proc.h>

/* Portuguese rule filters (org.languagetool.rules.pt.*) and the generic ones
 * used by the Portuguese rules. A filter returns 1 to keep the match. */

typedef struct {
    ll_strmap confusions; /* form -> confusion */
    ll_strmap toponyms;   /* lower-cased Brazilian municipality -> itself */
} pt_filter_state;

typedef struct {
    char *word;
    ll_strvec tags;
} confusion;

typedef struct {
    const ll_token *tokens;
    int n_tokens;
    const char *text;
    const ll_raw_match *m; /* NULL for <regexp> rules */
    const ll_rule *rule;
    ll_rule_match *rm;
    ll_language *lang;
    const ll_filter_args *args;
} filter_ctx;

/* ---------------------------------------------------------------- helpers */

static void set_suggestions(ll_rule_match *rm, ll_strvec *v) {
    for (size_t i = 0; i < rm->n_suggestions; i++) free(rm->suggestions[i]);
    free(rm->suggestions);
    rm->suggestions = v->items;
    rm->n_suggestions = v->n;
    memset(v, 0, sizeof(*v));
}

static int contains(const ll_strvec *v, const char *s) {
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], s) == 0) return 1;
    return 0;
}

static int ends_with(const char *s, const char *suffix) {
    size_t n = strlen(s), k = strlen(suffix);
    return n >= k && strcmp(s + n - k, suffix) == 0;
}

static char *replace_all(const char *s, const char *from, const char *to) {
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
    char *r = *s && to ? replace_all(*s, from, to) : NULL;
    if (!r) return;
    free(*s);
    *s = r;
}

/* {suggestion}, {Suggestion} and {SUGGESTION} */
static char *fill_suggestion(const char *pattern, const char *word) {
    char *out = strdup(pattern);
    char *cap = ll_utf8_upper_first(word), *up = ll_utf8_toupper(word);
    replace_in(&out, "{suggestion}", word);
    replace_in(&out, "{Suggestion}", cap);
    replace_in(&out, "{SUGGESTION}", up);
    free(cap);
    free(up);
    return out;
}

/* The filters that call setSuggestedReplacement() keep a single suggestion. */
static int set_filled_suggestion(ll_rule_match *rm, const char *word) {
    ll_strvec v = {0};
    char *s = fill_suggestion(rm->n_suggestions ? rm->suggestions[0] : "{suggestion}", word);
    if (!s) return 0;
    ll_strvec_push_owned(&v, s);
    set_suggestions(rm, &v);
    return 1;
}

static int full_match(const char *pattern, const char *s) {
    ll_regex_pool pool = {0};
    ll_regex *re = NULL;
    char err[64];
    int ok = s && ll_regex_compile(&pool, pattern, 0, 1, &re, err, sizeof(err)) == 0 && ll_regex_match(re, s);
    ll_regex_pool_free(&pool);
    return ok;
}

static void synthesize_regex(ll_language *lang, const char *lemma, const char *pattern, ll_strvec *out) {
    ll_regex_pool pool = {0};
    ll_regex *re = NULL;
    char err[64];
    if (ll_regex_compile(&pool, pattern, 0, 1, &re, err, sizeof(err)) == 0)
        for (size_t i = 0; i < lang->synth.n_tags; i++) /* in the order of the tag file */
            if (ll_regex_match(re, lang->synth.tags[i])) ll_synth_lookup(&lang->synth, lemma, lang->synth.tags[i], out);
    ll_regex_pool_free(&pool);
}

static const char *arg(const filter_ctx *c, const char *key) { return ll_filter_arg(c->args, key); }

static int is_number(const char *s) {
    if (!s || !*s) return 0;
    for (; *s; s++)
        if (*s < '0' || *s > '9') return 0;
    return 1;
}

/* Integer.parseInt() for the non-negative numbers found in text. */
static int parse_int(const char *s, int *out) {
    if (!is_number(s) || strlen(s) > 9) return 0;
    *out = atoi(s);
    return 1;
}

/* Order in which a java.util.HashSet with the default 16 buckets iterates. */
static unsigned java_bucket(const char *s) {
    uint32_t h = 0, cp;
    for (size_t n; *s && (n = ll_utf8_decode(s, &cp)); s += n) {
        if (cp >= 0x10000) {
            h = 31 * h + (0xD800 + ((cp - 0x10000) >> 10));
            cp = 0xDC00 + ((cp - 0x10000) & 0x3FF);
        }
        h = 31 * h + cp;
    }
    return (h ^ (h >> 16)) & 15;
}

static void hash_set_add(ll_strvec *set, const char *s) {
    if (contains(set, s) || ll_strvec_push(set, s) != 0) return;
    char *added = set->items[set->n - 1];
    size_t i = set->n - 1;
    for (; i > 0 && java_bucket(set->items[i - 1]) > java_bucket(added); i--) set->items[i] = set->items[i - 1];
    set->items[i] = added;
}

/* ------------------------------------------------------------------ dates */

static const char *const WEEKDAYS[] = {"domingo", "segunda-feira", "terça-feira", "quarta-feira",
                                       "quinta-feira", "sexta-feira", "sábado"};

static int name_index(const char *s, const char *const *prefixes, int n) {
    char *plain = replace_all(s, "\xC2\xAD", ""); /* soft hyphen */
    char *lower = plain ? ll_utf8_tolower(plain) : NULL;
    int found = -1;
    for (int i = 0; lower && i < n && found < 0; i++)
        if (strncmp(lower, prefixes[i], strlen(prefixes[i])) == 0) found = i;
    free(plain);
    free(lower);
    return found;
}

static int weekday_from(const char *s) {
    static const char *const days[] = {"dom", "seg", "ter", "qua", "qui", "sex", "sáb"};
    return name_index(s, days, 7);
}

static int month_from(const char *s) {
    static const char *const months[] = {"jan", "fev", "mar", "abr", "mai", "jun",
                                         "jul", "ago", "set", "out", "nov", "dez"};
    int month = 0;
    if (is_number(s)) return parse_int(s, &month) ? month : 0;
    return name_index(s, months, 12) + 1;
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

static char *join_tokens(const filter_ctx *c, int from, int to, int replaced, const char *with) {
    size_t cap = 1;
    for (int i = from; i <= to; i++) cap += strlen(i == replaced ? with : c->tokens[i].text) + 1;
    char *out = (char *)calloc(cap, 1);
    for (int i = from; out && i <= to; i++) {
        if (i > from && c->tokens[i].whitespace_before) strcat(out, " ");
        strcat(out, i == replaced ? with : c->tokens[i].text);
    }
    return out;
}

static int token_ref(const filter_ctx *c, const char *key) {
    const char *v = arg(c, key);
    return v ? ll_filter_ref_index(c->m, c->n_tokens, atoi(v)) : -1;
}

static int date_check(filter_ctx *c) {
    int wpos = token_ref(c, "weekDay"), dpos = token_ref(c, "day"), mpos = token_ref(c, "month");
    int ypos = token_ref(c, "year");
    if (wpos < 0 || dpos < 0 || mpos < 0) return 0;
    int td, tm, this_year, year;
    today(&td, &tm, &this_year);
    int weekday = weekday_from(c->tokens[wpos].text);
    int day = day_from(c->tokens[dpos].text), month = month_from(c->tokens[mpos].text);
    if (ypos < 0) year = this_year;
    else if (!parse_int(c->tokens[ypos].text, &year)) return 0;
    if (weekday < 0 || !date_is_valid(day, month, year)) return 0;
    int real = weekday_of(day, month, year);
    if (real == weekday) return 0;

    ll_strvec sugg = {0};
    char num[16];
    snprintf(num, sizeof(num), "%d", this_year);
    if (ypos >= 0 && date_is_valid(day, month, this_year) && weekday_of(day, month, this_year) == weekday) {
        char *message = replace_all("Esta data está incorreta. Você está se referindo ao ano \"{currentYear}\"?",
                                    "{currentYear}", num);
        if (!message) return 0;
        free(c->rm->message);
        c->rm->message = message;
        c->rm->from = c->tokens[ypos].start;
        c->rm->to = c->tokens[ypos].end;
        ll_strvec_push(&sugg, num);
        set_suggestions(c->rm, &sugg);
        return 1;
    }
    replace_in(&c->rm->message, "{realDay}", WEEKDAYS[real]);
    replace_in(&c->rm->message, "{day}", WEEKDAYS[weekday]);
    replace_in(&c->rm->message, "{currentYear}", num);
    int from = wpos < dpos ? wpos : dpos, to = wpos < dpos ? dpos : wpos;
    c->rm->from = c->tokens[from].start;
    c->rm->to = c->tokens[to].end;

    const char *model = c->tokens[wpos].text; /* StringTools.preserveCase() */
    char *name = ll_is_all_uppercase(model)      ? ll_utf8_toupper(WEEKDAYS[real])
                 : ll_is_capitalized_word(model) ? ll_utf8_upper_first(WEEKDAYS[real])
                                                 : strdup(WEEKDAYS[real]);
    if (name) ll_strvec_push_owned(&sugg, join_tokens(c, from, to, wpos, name));
    free(name);
    for (int diff = 1; diff < 7; diff++) {
        int other = 0;
        if (date_is_valid(day - diff, month, year) && weekday_of(day - diff, month, year) == weekday)
            other = day - diff;
        else if (date_is_valid(day + diff, month, year) && weekday_of(day + diff, month, year) == weekday)
            other = day + diff;
        if (!other) continue;
        snprintf(num, sizeof(num), "%d", other);
        ll_strvec_push_owned(&sugg, join_tokens(c, from, to, dpos, num));
        break;
    }
    set_suggestions(c->rm, &sugg);
    return 1;
}

static int date_args(const filter_ctx *c, int *d, int *m, int *y) {
    const char *ds = arg(c, "day"), *ms = arg(c, "month"), *ys = arg(c, "year");
    if (!ds || !ms || !parse_int(ys, y)) return 0;
    *d = day_from(ds);
    *m = month_from(ms);
    return 1;
}

static int future_date(filter_ctx *c) {
    int d, m, y, td, tm, ty;
    if (!date_args(c, &d, &m, &y)) return 0;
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

static int new_year(filter_ctx *c, int month, int year) {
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

static int new_year_date(filter_ctx *c) {
    int d, m, y;
    return date_args(c, &d, &m, &y) && date_is_valid(d, m, y) && new_year(c, m, y);
}

static int ymd_new_year_date(filter_ctx *c) {
    const char *date = arg(c, "date");
    int d, m, y, end = 0;
    if (!date || sscanf(date, "%4d-%2d-%2d%n", &y, &m, &d, &end) != 3 || date[end]) return 0;
    if (!date_is_valid(d, m, y) || !new_year(c, m, y)) return 0;
    char real[32];
    snprintf(real, sizeof(real), "%d%s", y + 1, strchr(date, '-'));
    replace_in_match(c->rm, "{realDate}", real);
    return 1;
}

static int date_range(filter_ctx *c) {
    int x, y;
    return parse_int(arg(c, "x"), &x) && parse_int(arg(c, "y"), &y) && x >= y;
}

static int shortened_year_range(filter_ctx *c) {
    const char *xs = arg(c, "x"), *ys = arg(c, "y");
    int x, y;
    if (!xs || !ys || strlen(xs) < 2 || strlen(ys) > 6) return 0;
    char full[16];
    snprintf(full, sizeof(full), "%.2s%s", xs, ys);
    return parse_int(xs, &x) && parse_int(full, &y) && x >= y;
}

/* -------------------------------------------------------------- synthesis */

static const ll_reading *select_reading(const ll_token *t, const char *pattern) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (full_match(pattern, t->readings[i].pos ? t->readings[i].pos : "UNKNOWN")) return &t->readings[i];
    return t->n_readings ? &t->readings[0] : NULL;
}

/* "3", "marker" or "marker2" -> token index, or -1 */
static int token_from(const filter_ctx *c, const char *s) {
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
    if (original && full_match(lemma_select, original) && full_match(tag_select, desired)) {
        expand_groups(&out, lemma_select, original, 'a');
        expand_groups(&out, tag_select, desired, 'b');
    }
    return out;
}

static int advanced_synthesizer(filter_ctx *c) {
    const char *lemma_select = arg(c, "lemmaSelect"), *tag_select = arg(c, "postagSelect");
    const char *replace = arg(c, "postagReplace");
    int li = token_from(c, arg(c, "lemmaFrom")), pi = token_from(c, arg(c, "postagFrom"));
    if (!lemma_select || !tag_select || li < 0 || pi < 0) return 0;
    const ll_reading *lr = select_reading(&c->tokens[li], lemma_select);
    const ll_reading *pr = select_reading(&c->tokens[pi], tag_select);
    if (!lr || !lr->lemma || !pr || !pr->pos) return 0;
    char *tag = replace ? composite_tag(lemma_select, tag_select, lr->pos, pr->pos, replace) : strdup(pr->pos);
    if (!tag) return 0;
    ll_strvec forms = {0}, out = {0};
    synthesize_regex(c->lang, lr->lemma, tag, &forms);
    if (forms.n == 0) {
        free(tag);
        return 1;
    }
    int needs_s = strcmp(tag, "VMIP1P0") == 0 || strcmp(tag, "VMIP2P0") == 0;
    int capitalized = ll_is_capitalized_word(c->tokens[li].text), upper = ll_is_all_uppercase(c->tokens[li].text);
    int used = 0;
    for (size_t i = 0; i < c->rm->n_suggestions; i++) {
        const char *pattern = c->rm->suggestions[i];
        for (size_t k = 0; k < forms.n; k++) {
            if (needs_s && !ends_with(forms.items[k], "s")) continue; /* isSuggestionException() */
            if (strstr(pattern, "{suggestion}") || strstr(pattern, "{Suggestion}") || strstr(pattern, "{SUGGESTION}"))
                used = 1;
            char *form = upper         ? ll_utf8_toupper(forms.items[k])
                         : capitalized ? ll_utf8_upper_first(forms.items[k])
                                       : strdup(forms.items[k]);
            char *s = form ? fill_suggestion(pattern, form) : NULL;
            free(form);
            if (s && !contains(&out, s)) ll_strvec_push_owned(&out, s);
            else free(s);
        }
    }
    for (size_t k = 0; !used && k < forms.n; k++) ll_strvec_push(&out, forms.items[k]);
    ll_strvec_free(&forms);
    free(tag);
    set_suggestions(c->rm, &out);
    return 1;
}

static int is_regular_participle(const char *word) {
    char *lower = ll_utf8_tolower(word);
    int regular = lower && (ends_with(lower, "do") || ends_with(lower, "dos") || ends_with(lower, "da") ||
                            ends_with(lower, "das"));
    free(lower);
    return regular;
}

static int participle(filter_ctx *c) {
    const char *direction = arg(c, "direction");
    const ll_token *t = NULL;
    for (int i = c->m->first_match; i <= c->m->last_match && !t; i++)
        if (c->tokens[i].start == c->rm->from) t = &c->tokens[i];
    const ll_reading *r = NULL;
    for (size_t i = 0; t && i < t->n_readings; i++)
        if (t->readings[i].pos && strncmp(t->readings[i].pos, "VMP", 3) == 0) r = &t->readings[i];
    if (!direction || !r || !r->lemma) return 0;
    size_t n = strlen(r->pos);
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "%.*s[%cC]", (int)(n - 1), r->pos, r->pos[n - 1] == 'C' ? 'M' : r->pos[n - 1]);
    ll_strvec forms = {0};
    synthesize_regex(c->lang, r->lemma, pattern, &forms);
    int want_regular = strcasecmp(direction, "IrregularToRegular") == 0;
    int keep = 0;
    if (forms.n > 1 && is_regular_participle(t->text) != want_regular)
        for (size_t i = 0; i < 2 && !keep; i++)
            if (is_regular_participle(forms.items[i]) == want_regular)
                keep = set_filled_suggestion(c->rm, forms.items[i]);
    ll_strvec_free(&forms);
    return keep;
}

/* "nos" after these endings may also stand for "os". */
static int has_nasal_ending(const char *verb) {
    return ends_with(verb, "m") || ends_with(verb, "ão") || ends_with(verb, "õe");
}

static void pronoun_tags(const ll_token *pronoun, const char *verb, int accusative, ll_strvec *out) {
    for (size_t i = 0; i < pronoun->n_readings; i++) {
        const ll_reading *r = &pronoun->readings[i];
        if (strcmp(pronoun->text, "nos") == 0) {
            ll_strvec_push(out, "PP1CPO00");
            if (has_nasal_ending(verb)) ll_strvec_push(out, "PP3MPA00");
            return;
        }
        if (!r->pos || strncmp(r->pos, "PP", 2) != 0 || ll_strvec_push(out, r->pos) != 0) continue;
        char *tag = out->items[out->n - 1];
        if (accusative && ends_with(tag, "N00")) tag[strlen(tag) - 3] = 'A';
    }
}

static int enclisis(filter_ctx *c) {
    const char *vs = arg(c, "verbPos"), *ps = arg(c, "pronounPos"), *acc = arg(c, "convertToAccusative");
    if (!vs || !ps) return 0;
    int vi = c->m->first_match + atoi(vs), pi = c->m->first_match + atoi(ps);
    if (vi > c->m->last_match || pi > c->m->last_match) return 0;
    const ll_token *verb = &c->tokens[vi];
    ll_strvec tags = {0}, out = {0};
    pronoun_tags(&c->tokens[pi], verb->text, acc && strcasecmp(acc, "true") == 0, &tags);
    if (tags.n == 0) return 0;
    int title = ll_is_capitalized_word(verb->text), upper = ll_is_all_uppercase(verb->text);
    for (size_t i = 0; i < verb->n_readings; i++) {
        const ll_reading *r = &verb->readings[i];
        if (!r->pos || r->pos[0] != 'V' || !r->lemma) continue;
        for (size_t k = 0; k < tags.n; k++) {
            char tag[128];
            snprintf(tag, sizeof(tag), "%s:%s", r->pos, tags.items[k]);
            ll_strvec forms = {0};
            ll_synth_lookup(&c->lang->synth, r->lemma, tag, &forms);
            for (size_t f = 0; f < forms.n; f++) {
                char *form = title   ? ll_utf8_upper_first(forms.items[f])
                             : upper ? ll_utf8_toupper(forms.items[f])
                                     : strdup(forms.items[f]);
                if (form) hash_set_add(&out, form);
                free(form);
            }
            ll_strvec_free(&forms);
        }
        break;
    }
    ll_strvec_free(&tags);
    set_suggestions(c->rm, &out);
    return 1;
}

static const char *proclitic_form(const char *enclitic) {
    static const char *const forms[][2] = {{"lo", "o"},   {"no", "o"},   {"la", "a"},  {"na", "a"},
                                           {"los", "os"}, {"las", "as"}, {"nas", "as"}};
    for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); i++)
        if (strcmp(enclitic, forms[i][0]) == 0) return forms[i][1];
    return enclitic;
}

static int proclisis(filter_ctx *c) {
    const ll_token *verb = &c->tokens[c->m->last_match];
    ll_strvec out = {0};
    for (size_t i = 0; i < verb->n_readings; i++) {
        const ll_reading *r = &verb->readings[i];
        const char *colon = r->pos && r->pos[0] == 'V' ? strchr(r->pos, ':') : NULL;
        const char *hyphen = strchr(verb->text, '-');
        if (!colon || !hyphen || !r->lemma) continue;
        char tag[64], old_verb[256], pronoun[64], sugg[512];
        snprintf(tag, sizeof(tag), "%.*s", (int)(colon - r->pos), r->pos);
        snprintf(old_verb, sizeof(old_verb), "%.*s", (int)(hyphen - verb->text), verb->text);
        snprintf(pronoun, sizeof(pronoun), "%.*s", (int)strcspn(hyphen + 1, "-"), hyphen + 1);
        ll_strvec forms = {0};
        ll_synth_lookup(&c->lang->synth, r->lemma, tag, &forms);
        if (forms.n > 0) {
            snprintf(sugg, sizeof(sugg), "%s %s", proclitic_form(pronoun), forms.items[0]);
            hash_set_add(&out, sugg);
            if (strcmp(pronoun, "nos") == 0 && has_nasal_ending(old_verb)) {
                snprintf(sugg, sizeof(sugg), "os %s", forms.items[0]);
                hash_set_add(&out, sugg);
            }
        }
        ll_strvec_free(&forms);
    }
    set_suggestions(c->rm, &out);
    return 1;
}

/* ------------------------------------------------------------ word lists */

static int confusion_check(filter_ctx *c) {
    const char *form = arg(c, "form"), *postag = arg(c, "postag");
    const pt_filter_state *st = (const pt_filter_state *)c->lang->filter_state;
    char *lower = form && postag ? ll_utf8_tolower(form) : NULL;
    const confusion *e = lower ? (const confusion *)ll_strmap_get(&st->confusions, lower) : NULL;
    free(lower);
    for (size_t i = 0; e && i < e->tags.n; i++)
        if (full_match(postag, e->tags.items[i])) return set_filled_suggestion(c->rm, e->word);
    return 0;
}

/* BrazilianToponymMap.isValidToponym(): any suffix of the phrase may be the town. */
static int is_toponym(const pt_filter_state *st, const char *phrase) {
    char *lower = ll_utf8_tolower(phrase);
    int found = 0;
    for (char *p = lower; p && *p; p++)
        if (*p == '-') *p = ' ';
    for (const char *p = lower; p && !found; p = strchr(p, ' ') ? strchr(p, ' ') + 1 : NULL)
        found = ll_strmap_get(&st->toponyms, p) != NULL;
    free(lower);
    return found;
}

static const char *sentence_text(const filter_ctx *c, size_t *len) {
    size_t from = c->n_tokens ? c->tokens[0].sent_text_start : 0;
    size_t to = c->n_tokens ? c->tokens[0].sent_text_end : 0;
    if (to <= from) to = strlen(c->text);
    *len = to - from;
    return c->text + from;
}

/* The filter needs the groups of the <regexp> match: (toponym)(separator + state)(state). */
static int brazilian_toponym(filter_ctx *c) {
    size_t len;
    const char *s = sentence_text(c, &len);
    if (!c->rule->regexp_re) return 0;
    const ll_regex *re = c->rule->regexp_re;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re->code, NULL);
    int keep = 0;
    for (size_t pos = 0; md && ll_regex_search(re, s, len, pos, md) > 3;) {
        PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
        if ((size_t)(s - c->text) + ov[4] == c->rm->from) {
            char *town = strndup(s + ov[2], ov[3] - ov[2]);
            char *underlined = strndup(s + ov[4], ov[5] - ov[4]);
            char sugg[32];
            snprintf(sugg, sizeof(sugg), "–%.*s", (int)(ov[7] - ov[6]), s + ov[6]);
            if (town && underlined && strcmp(sugg, underlined) != 0 &&
                is_toponym((const pt_filter_state *)c->lang->filter_state, town)) {
                ll_strvec v = {0};
                ll_strvec_push(&v, sugg);
                set_suggestions(c->rm, &v);
                keep = 1;
            }
            free(town);
            free(underlined);
            break;
        }
        pos = ov[1] > pos ? ov[1] : pos + 1;
    }
    pcre2_match_data_free(md);
    return keep;
}

/* The patterns after "antipatterns:" are separated by "|" and may hold spaces. */
static int regex_antipattern(filter_ctx *c) {
    const char *list = c->rule->filter_args ? strstr(c->rule->filter_args, "antipatterns:") : NULL;
    size_t len;
    const char *s = sentence_text(c, &len);
    size_t base = (size_t)(s - c->text), from = c->rm->from - base, to = c->rm->to - base;
    char *copy = list ? strdup(list + strlen("antipatterns:")) : NULL, *save = NULL;
    int keep = 1;
    ll_regex_pool pool = {0};
    for (char *p = copy ? strtok_r(copy, "|", &save) : NULL; p && keep; p = strtok_r(NULL, "|", &save)) {
        ll_regex *re = NULL;
        char err[64];
        if (ll_regex_compile(&pool, p, 0, 0, &re, err, sizeof(err)) != 0 || !re->code) continue;
        pcre2_match_data *md = pcre2_match_data_create_from_pattern(re->code, NULL);
        for (size_t pos = 0; md && keep && pos <= len &&
                             pcre2_match(re->code, (PCRE2_SPTR)s, len, pos, 0, md, NULL) > 0;) {
            PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
            if ((ov[0] <= to && ov[1] >= to) || (ov[0] <= from && ov[1] >= from)) keep = 0;
            pos = ov[1] > pos ? ov[1] : pos + 1;
        }
        pcre2_match_data_free(md);
    }
    ll_regex_pool_free(&pool);
    free(copy);
    return keep;
}

/* ------------------------------------------------------- Roman.sor digits */

static void roman_below_1000(int n, char *out) {
    static const char *const digits[] = {"", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX"};
    static const char *const letters[] = {"CDM", "XLC", "IVX"};
    int parts[] = {n / 100, n / 10 % 10, n % 10};
    for (int i = 0; i < 3; i++)
        for (const char *p = digits[parts[i]]; *p; p++)
            *out++ = letters[i][*p == 'I' ? 0 : *p == 'V' ? 1 : 2];
    *out = '\0';
}

static int roman_numeral(filter_ctx *c) {
    const char *source = arg(c, "arabicSource");
    int n;
    if (!source) return 0;
    char out[128] = "";
    if (!parse_int(source, &n) || n > 999999) {
        snprintf(out, sizeof(out), "%.100s", source);
    } else {
        if (n >= 1000 && n < 4000) {
            memcpy(out, "MMM", (size_t)(n / 1000));
        } else if (n >= 4000) { /* thousands carry an overline */
            char thousands[24];
            roman_below_1000(n / 1000, thousands);
            for (const char *p = thousands; *p; p++) sprintf(out + strlen(out), "%c\xCC\x85", *p);
        }
        roman_below_1000(n % 1000, out + strlen(out));
    }
    ll_strvec v = {0};
    ll_strvec_push(&v, out);
    set_suggestions(c->rm, &v);
    return 1;
}

/* --------------------------------------------------------------- generic */

static int underline_spaces(filter_ctx *c) {
    const char *where = arg(c, "underlineSpaces");
    if (!where) return 0;
    size_t len;
    const char *s = sentence_text(c, &len);
    size_t base = (size_t)(s - c->text);
    uint32_t cp = 0;
    int both = strcmp(where, "both") == 0;
    if ((both || strcmp(where, "before") == 0) && c->rm->from > base) {
        size_t p = c->rm->from - 1;
        while (p > base && ((unsigned char)c->text[p] & 0xC0) == 0x80) p--;
        ll_utf8_decode(c->text + p, &cp);
        if (ll_utf8_is_space(cp)) c->rm->from = p;
    }
    if ((both || strcmp(where, "after") == 0) && c->rm->to < base + len) {
        size_t n = ll_utf8_decode(c->text + c->rm->to, &cp);
        if (ll_utf8_is_space(cp) && c->rm->to + n < base + len) c->rm->to += n;
    }
    return 1;
}

static int is_misspelled_text(ll_language *lang, const char *s) {
    ll_raw_token_vec raw = {0};
    int bad = 0;
    if (ll_tokenize(lang, s, &raw) != 0) return 0;
    for (size_t i = 0; i < raw.n && !bad; i++) bad = ll_speller_is_misspelled(lang->speller, raw.items[i].text);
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

static int multitoken_speller(filter_ctx *c) {
    int ignored = 1;
    for (int i = c->m->first_match; i <= c->m->last_match; i++) ignored &= c->tokens[i].ignore_spelling != 0;
    if (ignored) return 0;
    char *raw = strndup(c->text + c->rm->from, c->rm->to - c->rm->from);
    char *error = raw ? replace_all(raw, "\xE2\x80\x99", "'") : NULL;
    free(raw);
    if (!error) return 0;
    ll_strvec found = {0}, out = {0};
    ll_multitoken_get_suggestions_ex(c->lang->multitoken, c->lang->speller, error,
                                     !is_misspelled_text(c->lang, error), &found);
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
        if (s && !contains(&out, s) && strcmp(s, error) != 0) ll_strvec_push(&out, s);
        free(s);
    }
    ll_strvec_free(&found);
    free(error);
    if (out.n == 0) return 0;
    set_suggestions(c->rm, &out);
    return 1;
}

/* -------------------------------------------------------------- dispatch */

static const struct {
    const char *cls;
    int (*apply)(filter_ctx *c);
    int raw_args; /* also used by <regexp> rules: arguments are not "key:value" pairs */
} pt_filters[] = {
    {"org.languagetool.rules.DateRangeChecker", date_range, 0},
    {"org.languagetool.rules.ShortenedYearRangeChecker", shortened_year_range, 0},
    {"org.languagetool.rules.UnderlineSpacesFilter", underline_spaces, 0},
    {"org.languagetool.rules.patterns.RegexAntiPatternFilter", regex_antipattern, 1},
    {"org.languagetool.rules.spelling.multitoken.MultitokenSpellerFilter", multitoken_speller, 1},
    {"org.languagetool.rules.pt.AdvancedSynthesizerFilter", advanced_synthesizer, 0},
    {"org.languagetool.rules.pt.BrazilianToponymFilter", brazilian_toponym, 1},
    {"org.languagetool.rules.pt.ConfusionCheckFilter", confusion_check, 0},
    {"org.languagetool.rules.pt.DateCheckFilter", date_check, 0},
    {"org.languagetool.rules.pt.FutureDateFilter", future_date, 0},
    {"org.languagetool.rules.pt.NewYearDateFilter", new_year_date, 0},
    {"org.languagetool.rules.pt.YMDNewYearDateFilter", ymd_new_year_date, 0},
    {"org.languagetool.rules.pt.PortugueseEnclisisFilter", enclisis, 0},
    {"org.languagetool.rules.pt.PortugueseProclisisFilter", proclisis, 0},
    {"org.languagetool.rules.pt.RegularIrregularParticipleFilter", participle, 0},
    {"org.languagetool.rules.pt.RomanNumeralFilter", roman_numeral, 0},
};
#define N_FILTERS (sizeof(pt_filters) / sizeof(pt_filters[0]))

int ll_portuguese_filter_is_supported(const char *cls) {
    for (size_t i = 0; cls && i < N_FILTERS; i++)
        if (strcmp(cls, pt_filters[i].cls) == 0) return 1;
    return 0;
}

int ll_portuguese_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                               const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    if (!rule || !rule->has_filter || !rule->filter_class || !*rule->filter_class) return 1;
    size_t i = 0;
    while (i < N_FILTERS && strcmp(rule->filter_class, pt_filters[i].cls) != 0) i++;
    if (i == N_FILTERS) return 1;
    ll_filter_args args = {0};
    filter_ctx c = {tokens, (int)n_tokens, text, m, rule, rm, lang, &args};
    if (!pt_filters[i].raw_args && (!m || ll_filter_args_parse(rule->filter_args, tokens, (int)n_tokens, m, &args) != 0))
        return 0;
    int keep = pt_filters[i].apply(&c);
    ll_filter_args_free(&args);
    return keep;
}

/* --------------------------------------------------------------- loading */

static void confusion_free(void *p) {
    confusion *e = (confusion *)p;
    if (!e) return;
    free(e->word);
    ll_strvec_free(&e->tags);
    free(e);
}

static int load_confusions(pt_filter_state *st, const char *path, char *err, size_t errsz) {
    char *content = NULL, *save = NULL;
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

static int load_toponyms(pt_filter_state *st, const char *path, char *err, size_t errsz) {
    char *content = NULL, *save = NULL;
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) return -1;
    for (char *line = strtok_r(content, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        char *lower = ll_utf8_tolower(line);
        for (char *p = lower; p && *p; p++)
            if (*p == '-') *p = ' ';
        if (lower) ll_strmap_put(&st->toponyms, lower, st, NULL);
        free(lower);
    }
    free(content);
    return 0;
}

int ll_portuguese_filters_load(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    static const char states[][3] = {"AC", "AL", "AP", "AM", "BA", "CE", "DF", "ES", "GO", "MA", "MT", "MS", "MG", "PA",
                                     "PB", "PR", "PE", "PI", "RJ", "RN", "RS", "RO", "RR", "SC", "SP", "SE", "TO"};
    pt_filter_state *st = (pt_filter_state *)calloc(1, sizeof(*st));
    if (!st) return -1;
    lang->filter_state = st;
    ll_strmap_init(&st->confusions);
    ll_strmap_init(&st->toponyms);
    char path[4096];
    snprintf(path, sizeof(path), "%s/confusion_pairs.txt", data_dir);
    if (load_confusions(st, path, err, errsz) != 0) return -1;
    /* ConfusionCheckFilter uses the European list for every variant but pt-BR. */
    snprintf(path, sizeof(path), "%s/%s/confusion_pairs.txt", data_dir,
             ll_portuguese_variant(lang)->is_brazilian ? "pt-BR" : "pt-PT");
    if (load_confusions(st, path, err, errsz) != 0) return -1;
    for (size_t i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        snprintf(path, sizeof(path), "%s/brazilian_municipalities/%s.tsv", data_dir, states[i]);
        if (load_toponyms(st, path, err, errsz) != 0) return -1;
    }
    return 0;
}

void ll_portuguese_filters_free(ll_language *lang) {
    pt_filter_state *st = (pt_filter_state *)lang->filter_state;
    if (!st) return;
    ll_strmap_free(&st->confusions, confusion_free);
    ll_strmap_free(&st->toponyms, NULL);
    free(st);
    lang->filter_state = NULL;
}
