#include "lang/pt/portuguese.h"
#include "core/filter_util.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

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

/* ---------------------------------------------------------------- helpers */

static int ends_with(const char *s, const char *suffix) {
    size_t n = strlen(s), k = strlen(suffix);
    return n >= k && strcmp(s + n - k, suffix) == 0;
}

/* The filters that call setSuggestedReplacement() keep a single suggestion. */
static int set_filled_suggestion(ll_rule_match *rm, const char *word) {
    ll_strvec v = {0};
    char *s = ll_filter_fill_suggestion(rm->n_suggestions ? rm->suggestions[0] : "{suggestion}", word);
    if (!s) return 0;
    ll_strvec_push_owned(&v, s);
    ll_filter_set_suggestions(rm, &v);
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
    if (ll_strvec_contains(set, s) || ll_strvec_push(set, s) != 0) return;
    char *added = set->items[set->n - 1];
    size_t i = set->n - 1;
    for (; i > 0 && java_bucket(set->items[i - 1]) > java_bucket(added); i--) set->items[i] = set->items[i - 1];
    set->items[i] = added;
}

/* ------------------------------------------------------------------ dates */

static const char *const pt_weekdays[] = {"dom", "seg", "ter", "qua", "qui", "sex", "sáb"};
static const char *const pt_months[] = {"jan", "fev", "mar", "abr", "mai", "jun",
                                        "jul", "ago", "set", "out", "nov", "dez"};
static const int numbers[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
static const ll_date_locale pt_dates = {
    .weekday_prefixes = pt_weekdays, .weekday_numbers = numbers, .n_weekday_prefixes = 7,
    .month_prefixes = pt_months, .month_numbers = numbers + 1, .n_month_prefixes = 12,
    .weekdays = (const char *const[]){"domingo", "segunda-feira", "terça-feira", "quarta-feira", "quinta-feira",
                                      "sexta-feira", "sábado"},
    .wrong_year = "Esta data está incorreta. Você está se referindo ao ano \"{currentYear}\"?",
};

static int date_check(ll_filter_ctx *c) { return ll_filter_date_check(c, &pt_dates); }
static int future_date(ll_filter_ctx *c) { return ll_filter_future_date(c, &pt_dates); }
static int new_year_date(ll_filter_ctx *c) { return ll_filter_new_year_date(c, &pt_dates); }
static int ymd_new_year_date(ll_filter_ctx *c) { return ll_filter_ymd_new_year_date(c, &pt_dates); }

static int shortened_year_range(ll_filter_ctx *c) {
    const char *xs = ll_filter_ctx_arg(c, "x"), *ys = ll_filter_ctx_arg(c, "y");
    int x, y;
    if (!xs || !ys || strlen(xs) < 2 || strlen(ys) > 6) return 0;
    char full[16];
    snprintf(full, sizeof(full), "%.2s%s", xs, ys);
    return ll_filter_parse_int(xs, &x) && ll_filter_parse_int(full, &y) && x >= y;
}

/* -------------------------------------------------------------- synthesis */

/* isSuggestionException() */
static int skip_form(const char *form, const char *tag) {
    return (strcmp(tag, "VMIP1P0") == 0 || strcmp(tag, "VMIP2P0") == 0) && !ends_with(form, "s");
}

static int advanced_synthesizer(ll_filter_ctx *c) { return ll_filter_advanced_synthesizer(c, skip_form, NULL); }

static int is_regular_participle(const char *word) {
    char *lower = ll_utf8_tolower(word);
    int regular = lower && (ends_with(lower, "do") || ends_with(lower, "dos") || ends_with(lower, "da") ||
                            ends_with(lower, "das"));
    free(lower);
    return regular;
}

static int participle(ll_filter_ctx *c) {
    const char *direction = ll_filter_ctx_arg(c, "direction");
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
    ll_synth_forms(&c->lang->synth, r->lemma, pattern, 1, &forms);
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

static int enclisis(ll_filter_ctx *c) {
    const char *vs = ll_filter_ctx_arg(c, "verbPos"), *ps = ll_filter_ctx_arg(c, "pronounPos"), *acc = ll_filter_ctx_arg(c, "convertToAccusative");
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
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

static const char *proclitic_form(const char *enclitic) {
    static const char *const forms[][2] = {{"lo", "o"},   {"no", "o"},   {"la", "a"},  {"na", "a"},
                                           {"los", "os"}, {"las", "as"}, {"nas", "as"}};
    for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); i++)
        if (strcmp(enclitic, forms[i][0]) == 0) return forms[i][1];
    return enclitic;
}

static int proclisis(ll_filter_ctx *c) {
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
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

/* ------------------------------------------------------------ word lists */

static int confusion_check(ll_filter_ctx *c) {
    const char *form = ll_filter_ctx_arg(c, "form"), *postag = ll_filter_ctx_arg(c, "postag");
    const pt_filter_state *st = (const pt_filter_state *)c->lang->filter_state;
    char *lower = form && postag ? ll_utf8_tolower(form) : NULL;
    const confusion *e = lower ? (const confusion *)ll_strmap_get(&st->confusions, lower) : NULL;
    free(lower);
    for (size_t i = 0; e && i < e->tags.n; i++)
        if (ll_filter_full_match(postag, e->tags.items[i])) return set_filled_suggestion(c->rm, e->word);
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

static const char *sentence_text(const ll_filter_ctx *c, size_t *len) {
    size_t from = c->n_tokens ? c->tokens[0].sent_text_start : 0;
    size_t to = c->n_tokens ? c->tokens[0].sent_text_end : 0;
    if (to <= from) to = strlen(c->text);
    *len = to - from;
    return c->text + from;
}

/* The filter needs the groups of the <regexp> match: (toponym)(separator + state)(state). */
static int brazilian_toponym(ll_filter_ctx *c) {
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
                ll_filter_set_suggestions(c->rm, &v);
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
static int regex_antipattern(ll_filter_ctx *c) {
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

static int roman_numeral(ll_filter_ctx *c) {
    const char *source = ll_filter_ctx_arg(c, "arabicSource");
    int n;
    if (!source) return 0;
    char out[128] = "";
    if (!ll_filter_parse_int(source, &n) || n > 999999) {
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
    ll_filter_set_suggestions(c->rm, &v);
    return 1;
}

/* --------------------------------------------------------------- generic */

static int underline_spaces(ll_filter_ctx *c) {
    const char *where = ll_filter_ctx_arg(c, "underlineSpaces");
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

static int multitoken_speller(ll_filter_ctx *c) { return ll_filter_multitoken_speller(c, ll_speller_rejects); }

/* -------------------------------------------------------------- dispatch */

static const ll_filter_def pt_filters[] = {
    {"org.languagetool.rules.DateRangeChecker", ll_filter_date_range, 0},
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

int ll_portuguese_filter_is_supported(const char *cls) { return ll_filter_table_has(pt_filters, N_FILTERS, cls); }

int ll_portuguese_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                               const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    return ll_filter_table_apply(pt_filters, N_FILTERS, rule, tokens, n_tokens, text, m, rm, lang);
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
