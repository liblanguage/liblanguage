#include "core/filter_util.h"
#include "core/utf8.h"
#include "lang/de/german_native.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ll_is_german_code(const char *code) {
    return code && strncmp(code, "de", 2) == 0 && (code[2] == '\0' || code[2] == '-');
}

int ll_german_rejects(ll_language *lang, const char *word) {
    if (!ll_german_has_speller(lang)) return 0;
    /* LanguageTool asks the speller for Germany, which only knows the spelling with "ß". */
    char *swiss = ll_german_variant(lang)->is_swiss ? ll_str_replace_all(word, "ß", "ss") : NULL;
    int bad = ll_german_is_misspelled(lang, swiss ? swiss : word);
    free(swiss);
    return bad;
}

/* ---- Tokens ---- */

int ll_de_tok_pos(const ll_token *t, const char *prefix) {
    size_t n = strlen(prefix);
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].pos && strncmp(t->readings[i].pos, prefix, n) == 0) return 1;
    return 0;
}

int ll_de_tok_pos_is(const ll_token *t, const char *tag) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].pos && strcmp(t->readings[i].pos, tag) == 0) return 1;
    return 0;
}

int ll_de_tok_pos_part(const ll_token *t, const char *part) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].pos && strstr(t->readings[i].pos, part)) return 1;
    return 0;
}

int ll_de_tok_lemma(const ll_token *t, const char *lemma) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].lemma && strcmp(t->readings[i].lemma, lemma) == 0) return 1;
    return 0;
}

static int is_end_tag(const char *pos) { return strcmp(pos, "SENT_END") == 0 || strcmp(pos, "PARA_END") == 0; }

int ll_de_tok_tagged(const ll_token *t) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *pos = t->readings[i].pos;
        if (pos && *pos && !is_end_tag(pos)) return 1;
    }
    return t->sent_start;
}

/* AnalyzedTokenReadings.isPosTagUnknown(), decided before the word is marked as English. */
int ll_de_tok_unknown(const ll_token *t) {
    if (t->sent_start) return 0;
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = t->readings[i].pos;
        if (p && *p && strcmp(p, "SENT_END") != 0 && strcmp(p, "PARA_END") != 0 &&
            strcmp(p, "_english_ignore_") != 0)
            return 0;
    }
    return 1;
}

int ll_de_has_final_space(const ll_token *tokens, size_t n, const char *text) {
    if (n == 0) return 0;
    size_t end = tokens[0].sent_text_end;
    return end > tokens[n - 1].end && text[end] == '\0';
}

/* ---- Antipatterns ---- */

typedef struct {
    const char *text, *pos, *exception;
    unsigned flags;
    int skip, min, max;
} ll_ap_token;

#define AP_RE 1u        /* text and POS tag are regular expressions */
#define AP_CS 2u        /* case-sensitive */
#define AP_INFL 4u      /* match the lemma */
#define AP_NEG 8u       /* negated text */
#define AP_WS 16u       /* whitespace before */
#define AP_NOWS 32u     /* no whitespace before */
#define AP_UNMARKED 64u /* not immunized */
#define AP_END 128u     /* last token of its pattern */

#include "lang/de/german_antipatterns.inc"

#define AP_SET(a) {a, sizeof(a) / sizeof(a[0])}
static const struct {
    const ll_ap_token *tokens;
    size_t n;
} ap_sets[LL_DE_AP_COUNT] = {
    [LL_DE_AP_WORD_REPEAT] = AP_SET(DE_AP_WORD_REPEAT),
    [LL_DE_AP_COMPOUND] = AP_SET(DE_AP_COMPOUND),
    [LL_DE_AP_AGREEMENT] = AP_SET(DE_AP_AGREEMENT),
    [LL_DE_AP_AGREEMENT2] = AP_SET(DE_AP_AGREEMENT2),
    [LL_DE_AP_CASE] = AP_SET(DE_AP_CASE),
    [LL_DE_AP_COMPOUND_INFINITIVE] = AP_SET(DE_AP_COMPOUND_INFINITIVE),
    [LL_DE_AP_RELATIVE_CLAUSE] = AP_SET(DE_AP_RELATIVE_CLAUSE),
    [LL_DE_AP_SUBJECT_VERB] = AP_SET(DE_AP_SUBJECT_VERB),
    [LL_DE_AP_VERB_AGREEMENT] = AP_SET(DE_AP_VERB_AGREEMENT),
};

struct ll_german_antipatterns {
    ll_pattern *patterns[LL_DE_AP_COUNT];
    size_t n[LL_DE_AP_COUNT];
};

typedef struct {
    ll_language *lang;
    ll_strmap regexes; /* the sets share many of them */
    char *err;
    size_t errsz;
} ap_ctx;

static ll_regex *ap_regex(ap_ctx *c, const char *pattern, int ignore_case) {
    char *key = ll_de_join(ignore_case ? "i" : "c", pattern);
    ll_regex *re = key ? (ll_regex *)ll_strmap_get(&c->regexes, key) : NULL;
    if (key && !re &&
        (ll_regex_compile(&c->lang->regex_pool, pattern, ignore_case, 1, &re, c->err, c->errsz) != 0 ||
         ll_strmap_put(&c->regexes, key, re, NULL) != 0))
        re = NULL;
    free(key);
    return re;
}

static int ap_exception(ap_ctx *c, ll_pattern_token *t, const char *pattern) {
    ll_arena *a = &c->lang->arena;
    ll_pattern_token *e = (ll_pattern_token *)ll_arena_calloc(a, sizeof(*e));
    t->exceptions = (ll_exception *)ll_arena_calloc(a, sizeof(*t->exceptions));
    if (!e || !t->exceptions) return -1;
    e->text = (char *)pattern;
    e->is_regexp = 1;
    e->min_occ = e->max_occ = 1;
    e->whitespace_before = -1;
    e->ref_no = -2;
    e->text_re = ap_regex(c, pattern, 1);
    t->exceptions[0].tok = e;
    t->n_exceptions = 1;
    return e->text_re ? 0 : -1;
}

static int ap_compile_token(ap_ctx *c, const ll_ap_token *src, ll_pattern_token *t) {
    ll_arena *a = &c->lang->arena;
    int is_re = (src->flags & AP_RE) != 0;
    t->text = (char *)(src->text ? src->text : "");
    t->is_regexp = is_re;
    t->inflected = (src->flags & AP_INFL) != 0;
    t->negation = (src->flags & AP_NEG) != 0;
    t->case_sensitive = (src->flags & AP_CS) != 0;
    t->skip = src->skip;
    t->min_occ = src->min;
    t->max_occ = src->max;
    t->whitespace_before = src->flags & AP_WS ? 1 : src->flags & AP_NOWS ? 0 : -1;
    t->ref_no = -2;
    t->inside_marker = !(src->flags & AP_UNMARKED);
    if (is_re && *t->text) {
        if (strstr(t->text, "\\p{Lu}") || strstr(t->text, "\\p{Ll}")) t->case_sensitive = 1;
        t->text_re = ap_regex(c, t->text, !t->case_sensitive);
        if (!t->text_re) return -1;
    }
    if (src->pos) {
        ll_pos_token *p = (ll_pos_token *)ll_arena_calloc(a, sizeof(*p));
        if (!p) return -1;
        p->tag = (char *)src->pos;
        p->is_regexp = is_re;
        if (is_re && !(p->re = ap_regex(c, src->pos, 0))) return -1;
        p->unknown = is_re ? ll_regex_match(p->re, "UNKNOWN") : strcmp(src->pos, "UNKNOWN") == 0;
        t->pos = p;
    }
    return src->exception ? ap_exception(c, t, src->exception) : 0;
}

static int ap_compile_set(ap_ctx *c, ll_german_antipatterns *ap, int set) {
    ll_arena *a = &c->lang->arena;
    const ll_ap_token *src = ap_sets[set].tokens;
    size_t n = ap_sets[set].n, n_patterns = 0;
    for (size_t i = 0; i < n; i++) n_patterns += (src[i].flags & AP_END) != 0;
    ll_pattern *patterns = (ll_pattern *)ll_arena_calloc(a, n_patterns * sizeof(*patterns));
    ll_pattern_token *tokens = (ll_pattern_token *)ll_arena_calloc(a, n * sizeof(*tokens));
    ll_pattern_token **refs = (ll_pattern_token **)ll_arena_calloc(a, n * sizeof(*refs));
    if (!patterns || !tokens || !refs) return -1;
    ap->patterns[set] = patterns;
    ap->n[set] = n_patterns;
    for (size_t i = 0; i < n; i++) {
        if (ap_compile_token(c, &src[i], &tokens[i]) != 0) return -1;
        refs[i] = &tokens[i];
        if (!patterns->tokens) patterns->tokens = &refs[i];
        patterns->n_tokens++;
        if (src[i].flags & AP_END) patterns++;
    }
    return 0;
}

static int antipatterns_init(ll_language *lang, char *err, size_t errsz) {
    ll_german_antipatterns *ap = (ll_german_antipatterns *)ll_arena_calloc(&lang->arena, sizeof(*ap));
    if (!ap) return -1;
    ap_ctx c = {.lang = lang, .err = err, .errsz = errsz};
    ll_strmap_init(&c.regexes);
    int rc = 0;
    for (int set = 0; set < LL_DE_AP_COUNT && rc == 0; set++) rc = ap_compile_set(&c, ap, set);
    ll_strmap_free(&c.regexes, NULL);
    if (rc == 0) ll_german_state(lang)->antipatterns = ap;
    return rc;
}

unsigned char *ll_german_immunized(ll_language *lang, ll_de_antipatterns set, ll_token *tokens, size_t n_tokens) {
    unsigned char *flags = (unsigned char *)calloc(n_tokens + 1, 1);
    const ll_german_antipatterns *ap = ll_german_state(lang)->antipatterns;
    if (!flags || !ap) return flags;
    for (size_t i = 0; i < n_tokens; i++) flags[i] = tokens[i].immunized != 0;
    ll_arena scratch;
    ll_arena_init(&scratch);
    ll_regex_pool pool = {0};
    ll_match_opts opts = {.synth = &lang->synth, .tagger = &lang->tagger, .scratch = &scratch, .temp_pool = &pool};
    for (size_t p = 0; p < ap->n[set]; p++) {
        ll_raw_match_vec v = {0};
        if (ll_pattern_match(&ap->patterns[set][p], tokens, n_tokens, &opts, &v) != 0) continue;
        for (size_t k = 0; k < v.n; k++) {
            const ll_raw_match *m = &v.items[k];
            int from = m->first_marker != -1 ? m->first_marker : m->first_match;
            int to = m->first_marker != -1 ? m->last_marker : m->last_match;
            for (int i = from; from >= 0 && i <= to && i < (int)n_tokens; i++) flags[i] = 1;
        }
        free(v.items);
    }
    ll_regex_pool_free(&pool);
    ll_arena_free(&scratch);
    return flags;
}

int ll_de_view_init(ll_de_view *v, ll_language *lang, ll_de_antipatterns set, ll_token *tokens, size_t n_tokens,
                    const char *text) {
    static ll_reading end = {.pos = (char *)"PARA_END"};
    memset(v, 0, sizeof(*v));
    v->lang = lang;
    v->set = set;
    v->t = v->tokens = tokens;
    v->n = v->n_tokens = n_tokens;
    if (!ll_de_has_final_space(tokens, n_tokens, text)) return 0;
    v->t = v->copy = (ll_token *)malloc((n_tokens + 1) * sizeof(*v->copy));
    if (!v->copy) return -1;
    memcpy(v->copy, tokens, n_tokens * sizeof(*v->copy));
    size_t from = tokens[n_tokens - 1].end;
    v->copy[v->n++] = (ll_token){.text = (char *)" ", .start = from, .end = from + 1, .readings = &end, .n_readings = 1};
    return 0;
}

void ll_de_view_free(ll_de_view *v) {
    free(v->copy);
    free(v->immune);
}

int ll_de_immune(ll_de_view *v, size_t i) {
    if (i >= v->n_tokens) return 0;
    if (!v->immune) v->immune = ll_german_immunized(v->lang, v->set, v->tokens, v->n_tokens);
    return !v->immune || v->immune[i];
}

int ll_de_fold_any(const char *s, const char *const *words) {
    for (; *words; words++)
        if (ll_utf8_equal_fold(s, *words)) return 1;
    return 0;
}

/* ---- OldSpellingRule ---- */

typedef struct {
    ll_strmap words;       /* old spelling -> new spelling */
    ll_strmap start_words; /* the same at the start of a sentence */
    size_t max_len;
} old_spelling;

static void old_spelling_free(void *data) {
    old_spelling *d = (old_spelling *)data;
    if (!d) return;
    ll_strmap_free(&d->words, free);
    ll_strmap_free(&d->start_words, free);
    free(d);
}

static int old_spelling_put(old_spelling *d, ll_strmap *map, const char *from, const char *to) {
    char *value = strdup(to);
    if (!value || ll_strmap_put(map, from, value, free) != 0) {
        free(value);
        return -1;
    }
    size_t len = strlen(from);
    if (len > d->max_len) d->max_len = len;
    return 0;
}

/* GermanSynthesizer.synthesizeForPosTags(word, s -> true); manual: keys of the manual forms with ß */
static void all_forms(ll_language *lang, const ll_strvec *manual, const char *word, ll_strvec *out) {
    ll_strvec tags = {0};
    ll_synth_lemma_tags(&lang->synth, word, &tags);
    size_t len = strlen(word);
    for (size_t i = 0; i < manual->n; i++)
        if (strncmp(manual->items[i], word, len) == 0 && manual->items[i][len] == '|')
            ll_strvec_push(&tags, manual->items[i] + len + 1);
    for (size_t i = 0; i < tags.n; i++) ll_synth_lookup(&lang->synth, word, tags.items[i], out);
    ll_strvec_free(&tags);
    ll_strvec_sort_unique(out);
}

static int old_spelling_add(ll_language *lang, old_spelling *d, const ll_strvec *manual, const char *from,
                            const char *to) {
    int rc = old_spelling_put(d, &d->words, from, to);
    if (rc == 0 && !ll_starts_with_uppercase(from) && !ll_starts_with_uppercase(to)) {
        char *from_up = ll_utf8_upper_first(from), *to_up = ll_utf8_upper_first(to);
        rc = from_up && to_up ? old_spelling_put(d, &d->start_words, from_up, to_up) : -1;
        free(from_up);
        free(to_up);
    } else if (rc == 0) {
        rc = old_spelling_put(d, &d->start_words, from, to);
    }
    char *replaced = strstr(from, "ß") ? ll_str_replace_all(from, "ß", "ss") : NULL;
    if (rc == 0 && replaced && strcmp(replaced, to) == 0) {
        ll_strvec forms = {0};
        all_forms(lang, manual, from, &forms);
        for (size_t i = 0; i < forms.n && rc == 0; i++) {
            if (strstr(forms.items[i], "ss")) continue; /* "Schlüsse" is the new spelling */
            char *form = ll_str_replace_all(forms.items[i], "ß", "ss");
            rc = form ? old_spelling_put(d, &d->words, forms.items[i], form) : -1;
            if (rc == 0) rc = old_spelling_put(d, &d->start_words, forms.items[i], form);
            free(form);
        }
        ll_strvec_free(&forms);
    }
    free(replaced);
    return rc;
}

static old_spelling *old_spelling_load(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    char *path = ll_de_join(data_dir, "/alt_neu.csv"), *content = NULL;
    old_spelling *d = (old_spelling *)calloc(1, sizeof(*d));
    if (!path || !d || ll_read_file(path, &content, NULL, err, errsz) != 0) {
        free(path);
        free(d);
        return NULL;
    }
    free(path);
    ll_strmap_init(&d->words);
    ll_strmap_init(&d->start_words);
    ll_strvec manual = {0};
    for (size_t i = 0; i < lang->synth.manual_add.cap; i++) {
        const ll_map_entry *e = &lang->synth.manual_add.entries[i];
        if (e->used && strstr(e->key, "ß")) ll_strvec_push(&manual, e->key);
    }
    char *save = NULL;
    int rc = 0;
    for (char *line = strtok_r(content, "\r\n", &save); line && rc == 0; line = strtok_r(NULL, "\r\n", &save)) {
        char *sep = strchr(line, ';');
        if (*line == '#' || !sep) continue;
        *sep = '\0';
        char *end = strchr(sep + 1, ';');
        if (end) *end = '\0';
        rc = old_spelling_add(lang, d, &manual, line, sep + 1);
    }
    ll_strvec_free(&manual);
    free(content);
    if (rc != 0) {
        old_spelling_free(d);
        return NULL;
    }
    return d;
}

/* The character is part of a word: "[a-zA-Zöäüß]" */
static int is_word_char(const char *p) {
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')) return 1;
    return strncmp(p, "ä", 2) == 0 || strncmp(p, "ö", 2) == 0 || strncmp(p, "ü", 2) == 0 || strncmp(p, "ß", 2) == 0;
}

/* String.regionMatches(true, ...) */
static int region_is(const char *text, size_t len, size_t at, const char *what) {
    size_t n = strlen(what);
    if (at + n > len) return 0;
    char buf[64];
    if (n >= sizeof(buf)) return 0;
    memcpy(buf, text + at, n);
    buf[n] = '\0';
    return ll_utf8_equal_fold(buf, what);
}

static int old_spelling_ignored(const char *text, size_t len, size_t from, size_t to) {
    static const char *const exceptions[] = {
        "Schloß Holte", "Schloß Neuhaus", "Schloß Ricklingen", "Schloß-Nauses", "Schloß Rötteln",
        "Klinikum Schloß Winnenden", "Grazer Schloßberg", "Höchster Schloß", "Bell Telephone", "Telephone Company",
        "American Telephone", "England Telephone", "Mobile Telephone", "Cordless Telephone", "Telephone Line",
        "World Telephone", "Tip Top", "Hans Joachim Blaß", "kurz fassen"};
    static const char *const titles[] = {"Prof.", "Herr", "Frau", "Hr.", "Fr.", "Dr."};
    for (size_t i = 0; i < sizeof(exceptions) / sizeof(exceptions[0]); i++) {
        size_t n = strlen(exceptions[i]);
        if (region_is(text, len, from, exceptions[i]) || (to >= n && region_is(text, len, to - n, exceptions[i])))
            return 1;
    }
    if (from == 0) return 0;
    size_t before = from - 1; /* start of the character before the word */
    while (before > 0 && ((unsigned char)text[before] & 0xC0) == 0x80) before--;
    for (size_t i = 0; i < sizeof(titles) / sizeof(titles[0]); i++) {
        size_t n = strlen(titles[i]);
        if (before >= n && memcmp(text + before - n, titles[i], n) == 0) return 1;
    }
    return 0;
}

static int old_spelling_push(ll_language *lang, ll_rule *rule, const char *text, size_t base, size_t from, size_t to,
                             const char *value, ll_rule_match_vec *out) {
    static const char *const msg = "Diese Schreibweise war nur in der alten Rechtschreibung korrekt.";
    static const char *const msg_ss = "Diese Schreibweise war nur in der alten Rechtschreibung korrekt. Das Wort wird "
                                      "mit 'ss' geschrieben, wenn davor eine kurz gesprochene Silbe steht.";
    char *values = strdup(value), *covered = strndup(text + from, to - from);
    const char *sugs[8];
    size_t n = 0;
    char *save = NULL;
    for (char *s = values ? strtok_r(values, "|", &save) : NULL; s && n < 8; s = strtok_r(NULL, "|", &save))
        sugs[n++] = s;
    int rc = values && covered ? 0 : -1;
    int only_ss = 0;
    const char *ss = rc == 0 && n > 0 ? strstr(sugs[0], "ss") : NULL;
    if (ss) {
        size_t head = (size_t)(ss - sugs[0]);
        only_ss = strlen(covered) == strlen(sugs[0]) && memcmp(covered, sugs[0], head) == 0 &&
                  strncmp(covered + head, "ß", 2) == 0 && strcmp(covered + head + 2, ss + 2) == 0;
    }
    char *lower = only_ss && strcmp(ll_language_variant(lang), "de-AT") == 0 ? ll_utf8_tolower(covered) : NULL;
    /* "Geschoß" is still right in Austria. */
    if (rc == 0 && !(lower && strstr(lower, "geschoß")))
        rc = ll_native_push_match(out, rule, base + from, base + to, only_ss ? msg_ss : msg, "Alte Rechtschreibung",
                                  sugs, n);
    free(lower);
    free(values);
    free(covered);
    return rc;
}

static int old_spelling_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                              ll_rule_match_vec *out) {
    const old_spelling *d = (const old_spelling *)ll_native_rule_data(lang, rule);
    if (n_tokens == 0) return 0;
    size_t base = tokens[0].sent_text_start, len = tokens[0].sent_text_end - base;
    const char *s = text + base;
    char *buf = (char *)malloc(d->max_len + 1);
    if (!buf) return -1;
    int rc = 0, at_boundary = 1;
    for (size_t i = 0; i < len && rc == 0; i++) {
        if (((unsigned char)s[i] & 0xC0) == 0x80) continue;
        int starts = at_boundary;
        at_boundary = !is_word_char(s + i);
        if (!starts) continue;
        const char *best = NULL, *first_start = NULL;
        size_t best_len = 0, start_len = 0;
        size_t max = len - i < d->max_len ? len - i : d->max_len;
        for (size_t l = 1; l <= max; l++) {
            buf[l - 1] = s[i + l - 1];
            if (i + l < len && (((unsigned char)s[i + l] & 0xC0) == 0x80 || is_word_char(s + i + l))) continue;
            buf[l] = '\0';
            const char *v = (const char *)ll_strmap_get(&d->words, buf);
            if (v && !old_spelling_ignored(s, len, i, i + l)) {
                best = v;
                best_len = l;
            }
            v = i == 0 && !first_start ? (const char *)ll_strmap_get(&d->start_words, buf) : NULL;
            if (v && !old_spelling_ignored(s, len, i, i + l)) {
                first_start = v;
                start_len = l;
            }
        }
        if (!best) {
            best = first_start;
            best_len = start_len;
        }
        if (best) rc = old_spelling_push(lang, rule, s, base, i, i + best_len, best, out);
    }
    free(buf);
    return rc;
}

/* ---- MissingVerbRule ---- */

static int has_word_pair(const ll_token *t, size_t n, const char *a, const char *b) {
    for (size_t i = 1; i + 1 < n; i++)
        if (strcmp(t[i].text, a) == 0 && strcmp(t[i + 1].text, b) == 0) return 1;
    return 0;
}

static int is_lowercase_verb(ll_language *lang, const char *word) {
    char *lower = ll_utf8_lower_first(word);
    if (!lower) return 0;
    const char *words[1] = {lower};
    ll_de_readings r = {0};
    int verb = 0;
    if (ll_german_tag_words(lang, words, 1, 1, &r) == 0)
        for (size_t i = 0; i < r.n && !verb; i++) verb = r.items[i].pos && ll_de_starts(r.items[i].pos, "VER");
    ll_german_readings_free(&r);
    free(lower);
    return verb;
}

static int missing_verb_match(ll_language *lang, ll_rule *rule, ll_token *t, size_t n, const char *text,
                              ll_rule_match_vec *out) {
    static const char *const marks[] = {".", "?", "!", NULL};
    if (n < 5 || ll_de_has_final_space(t, n, text)) return 0;
    if (!ll_de_tok_pos_is(&t[n - 1], "PKT") || !ll_de_equals_any(t[n - 1].text, marks)) return 0;
    if (has_word_pair(t, n, "Vielen", "Dank") || has_word_pair(t, n, "Herzlichen", "Glückwunsch")) return 0;
    for (size_t i = 1; i < n; i++)
        if (ll_de_tok_pos(&t[i], "VER") || (!ll_de_tok_tagged(&t[i]) && !ll_is_capitalized_word(t[i].text)) ||
            (i == 1 && is_lowercase_verb(lang, t[i].text)))
            return 0;
    return ll_native_push_match(out, rule, t[0].sent_text_start, t[n - 1].end,
                                "Dieser Satz scheint kein Verb zu enthalten", "", NULL, 0);
}

/* ---- DashRule ---- */

static size_t count_hyphens(const char *s) {
    size_t n = 0;
    for (; *s; s++) n += *s == '-';
    return n;
}

static int dash_match(ll_language *lang, ll_rule *rule, ll_token *t, size_t n, const char *text,
                      ll_rule_match_vec *out) {
    (void)lang;
    (void)text;
    static const char *const ignored[] = {"UND", "ODER", "BZW", NULL};
    for (size_t i = 1; i < n; i++) {
        const char *prev = t[i - 1].text, *word = t[i].text;
        uint32_t cp = 0;
        if (!ll_de_ends(prev, "-") || strcmp(prev, "-") == 0 || strstr(prev, "--") || strstr(prev, "–-")) continue;
        if (ll_utf8_decode(word, &cp) == 0 || !ll_utf8_is_upper(cp) || ll_de_equals_any(word, ignored)) continue;
        char *joined = ll_de_join(prev, word), *comma = ll_de_join(prev, ", ");
        char *listed = comma ? ll_de_join(comma, word) : NULL;
        const char *sugs[2] = {joined, listed};
        int rc = joined && listed
                     ? ll_native_push_match(
                           out, rule, t[i - 1].start, t[i].end,
                           "Möglicherweise fehlt ein 'und' oder ein Komma, oder es wurde nach dem Wort ein "
                           "überflüssiges Leerzeichen eingefügt. Eventuell haben Sie auch versehentlich einen "
                           "Bindestrich statt eines Punktes eingefügt.",
                           "Fehlendes 'und' oder Komma oder überflüssiges Leerzeichen?", sugs,
                           count_hyphens(prev) + count_hyphens(word) <= 1 ? 2 : 1)
                     : -1;
        free(joined);
        free(comma);
        free(listed);
        if (rc != 0) return -1;
    }
    return 0;
}

/* ---- SimilarNameRule ---- */

/* StringUtils.getLevenshteinDistance(a, b) <= 1 */
static int within_one_edit(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] && a[i] == b[i]) i++;
    while (i > 0 && ((unsigned char)a[i] & 0xC0) == 0x80) i--;
    a += i;
    b += i;
    uint32_t cp = 0;
    const char *a1 = *a ? a + ll_utf8_decode(a, &cp) : a, *b1 = *b ? b + ll_utf8_decode(b, &cp) : b;
    return strcmp(a1, b1) == 0 || strcmp(a1, b) == 0 || strcmp(a, b1) == 0;
}

static int is_maybe_name(const ll_token *t) {
    static const char *const pronouns[] = {"Dein", "Deine", "Deinen", "Deiner", "Deines", "Deinem", "Ihr",
                                           "Ihre", "Ihren", "Ihrer", "Ihres", "Ihrem", NULL};
    return ll_starts_with_uppercase(t->text) && ll_utf8_len(t->text) >= 4 &&
           ((ll_de_tok_pos_part(t, "EIG:") && !ll_de_tok_pos_part(t, ":COU")) || ll_de_tok_unknown(t)) &&
           !ll_de_equals_any(t->text, pronouns);
}

static int similar_name_match(ll_language *lang, ll_rule *rule, const char *text, ll_sentence *sentences,
                              size_t n_sent, ll_rule_match_vec *out) {
    (void)lang;
    (void)text;
    ll_strvec names = {0};
    int rc = 0;
    for (size_t s = 0; s < n_sent; s++) {
        for (size_t i = 1; i < sentences[s].n_tokens && rc == 0; i++) {
            const ll_token *t = &sentences[s].tokens[i];
            if (!is_maybe_name(t)) continue;
            const char *similar = NULL;
            int known = 0;
            for (size_t k = 0; k < names.n; k++) {
                const char *name = names.items[k];
                if (strcmp(name, t->text) == 0) known = 1;
                /* "Merkels" may be a genitive, a final "n" a dative */
                else if (!similar && ll_de_ends(name, "s") == ll_de_ends(t->text, "s") &&
                         ll_de_ends(name, "n") == ll_de_ends(t->text, "n") && within_one_edit(name, t->text))
                    similar = name;
            }
            if (similar) {
                size_t len = strlen(t->text) + strlen(similar) + 128;
                char *msg = (char *)malloc(len);
                if (msg)
                    snprintf(msg, len,
                             "'%s' ähnelt dem vorher benutzten '%s', handelt es sich evtl. um einen Tippfehler?",
                             t->text, similar);
                rc = msg ? ll_native_push_match(out, rule, t->start, t->end, msg, "", &similar, 1) : -1;
                free(msg);
            }
            if (!known && rc == 0) rc = ll_strvec_push(&names, t->text);
        }
    }
    ll_strvec_free(&names);
    return rc;
}

/* ---- WiederVsWiderRule ---- */

static int wieder_match(ll_language *lang, ll_rule *rule, ll_token *t, size_t n, const char *text,
                        ll_rule_match_vec *out) {
    (void)lang;
    (void)text;
    int reflect = 0, wieder = 0, wider = 0;
    for (size_t i = 0; i < n; i++) {
        if (ll_de_tok_lemma(&t[i], "spiegeln")) reflect = 1;
        else if (reflect && ll_utf8_equal_fold(t[i].text, "wieder")) wieder = 1;
        else if (reflect && ll_utf8_equal_fold(t[i].text, "wider")) wider = 1;
        if (!reflect || !wieder || wider ||
            (n > i + 2 && (strcmp(t[i + 1].text, "wider") == 0 || strcmp(t[i + 2].text, "wider") == 0)))
            continue;
        const char *sug = "wider";
        if (ll_native_push_match(out, rule, t[i].start, t[i].end,
                                 "'wider' in 'widerspiegeln' wird mit 'i' statt mit 'ie' geschrieben, z.B. 'Das "
                                 "spiegelt die Situation gut wider.'",
                                 "'wider' in 'widerspiegeln' wird mit 'i' geschrieben", &sug, 1) != 0)
            return -1;
        reflect = wieder = wider = 0;
    }
    return 0;
}

/* ---- CompoundCoherencyRule ---- */

/* "Jugendfoto" (lemma of "Jugend-Fotos") -> "Jugend-Foto" */
static char *hyphenated_lemma(const char *lemma, const char *token) {
    char *out = (char *)malloc(2 * strlen(lemma) + strlen(token) + 1);
    if (!out) return NULL;
    size_t o = 0;
    while (*lemma && *token) {
        uint32_t l = 0, c = 0;
        size_t ln = ll_utf8_decode(lemma, &l), cn = ll_utf8_decode(token, &c);
        if (l == c) {
            memcpy(out + o, lemma, ln);
            o += ln;
        } else if (c == '-') {
            token += cn;
            cn = *token ? ll_utf8_decode(token, &c) : 0;
            out[o++] = '-';
            char letter[8] = {0};
            memcpy(letter, lemma, ln);
            char *up = cn > 0 && ll_utf8_is_upper(c) ? ll_utf8_toupper(letter) : NULL;
            const char *add = up ? up : letter;
            memcpy(out + o, add, strlen(add));
            o += strlen(add);
            free(up);
        }
        lemma += ln;
        token += cn;
    }
    out[o] = '\0';
    return out;
}

static int has_inner_hyphen(const char *s) { return strchr(s, '-') && *s != '-' && !ll_de_ends(s, "-"); }

static int is_numeric(const char *s) {
    for (const char *p = s; *p;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0 || !ll_utf8_is_digit(cp)) return 0;
        p += k;
    }
    return *s != '\0';
}

/* 1: skip the rest of the sentence */
static int compound_coherency_token(ll_rule *rule, const ll_token *t, ll_strmap *seen, ll_rule_match_vec *out) {
    const char *known = t->n_readings > 0 && ll_token_has_same_lemmas(t) ? t->readings[0].lemma : NULL;
    char *lemma = known && !strchr(known, '-') && strchr(t->text, '-') ? hyphenated_lemma(known, t->text)
                                                                       : strdup(known ? known : t->text);
    char *joined = lemma ? ll_str_replace_all(lemma, "-", "") : NULL;
    char *norm = joined ? ll_utf8_tolower(joined) : NULL;
    int rc = norm ? 0 : -1;
    const char *other = norm ? (const char *)ll_strmap_get(seen, norm) : NULL;
    if (rc == 0 && is_numeric(norm)) {
        rc = 1; /* "2-3" and "23" */
    } else if (rc == 0 && !other) {
        rc = ll_strmap_put(seen, norm, lemma, free);
        if (rc == 0) lemma = NULL;
    } else if (rc == 0 && !ll_utf8_equal_fold(other, lemma) &&
               (has_inner_hyphen(other) || has_inner_hyphen(t->text))) {
        size_t len = strlen(t->text) + strlen(other) + 128;
        char *msg = (char *)malloc(len);
        char *a = ll_str_replace_all(t->text, "-", ""), *b = ll_str_replace_all(other, "-", "");
        if (msg)
            snprintf(msg, len,
                     "Uneinheitliche Verwendung von Bindestrichen. Der Text enthält sowohl '%s' als auch '%s'.",
                     t->text, other);
        /* Other differences may just be a matter of inflection. */
        rc = msg && a && b ? ll_native_push_match(out, rule, t->start, t->end, msg, "", &other,
                                                  ll_utf8_equal_fold(a, b) ? 1 : 0)
                           : -1;
        free(msg);
        free(a);
        free(b);
    }
    free(norm);
    free(joined);
    free(lemma);
    return rc;
}

static int compound_coherency_match(ll_language *lang, ll_rule *rule, const char *text, ll_sentence *sentences,
                                    size_t n_sent, ll_rule_match_vec *out) {
    (void)lang;
    (void)text;
    ll_strmap seen;
    ll_strmap_init(&seen);
    int rc = 0;
    for (size_t s = 0; s < n_sent && rc >= 0; s++) {
        rc = 0;
        for (size_t i = 0; i < sentences[s].n_tokens && rc == 0; i++)
            if (*sentences[s].tokens[i].text)
                rc = compound_coherency_token(rule, &sentences[s].tokens[i], &seen, out);
    }
    ll_strmap_free(&seen, free);
    return rc < 0 ? -1 : 0;
}

/* ---- DuUpperLowerCaseRule ---- */

static int is_du(const char *word) {
    static const char *const words[] = {
        "du",   "dir",    "dich",  "dein",  "deine",  "deines", "deins",  "deiner", "deinen", "deinem", "euch",  "euer",
        "eure", "euere",  "euren", "eueren", "euern", "eurer",  "euerer", "eurem",  "euerem", "eures",  "eueres", NULL};
    char *lower = ll_utf8_tolower(word);
    int yes = lower && ll_de_equals_any(lower, words);
    free(lower);
    return yes;
}

static int du_match(ll_language *lang, ll_rule *rule, const char *text, ll_sentence *sentences, size_t n_sent,
                    ll_rule_match_vec *out) {
    (void)lang;
    (void)text;
    static const char *const before[] = {"\"", "„", "‚", ":", "»", "«", "“", "-", "–", "*", "•", NULL};
    const char *first = NULL;
    for (size_t s = 0; s < n_sent; s++) {
        const ll_token *t = sentences[s].tokens;
        for (size_t i = 2; i < sentences[s].n_tokens; i++) {
            const char *word = t[i].text;
            if (ll_de_equals_any(t[i - 1].text, before) || !is_du(word)) continue;
            if (!first) {
                first = word;
                continue;
            }
            int upper = ll_starts_with_uppercase(first);
            if (upper == ll_starts_with_uppercase(word) || (!upper && ll_is_all_uppercase(word))) continue;
            char *sug = upper ? ll_utf8_upper_first(word) : ll_utf8_lower_first(word);
            char msg[256];
            snprintf(msg, sizeof(msg),
                     "Vorher wurde bereits '%s' %sgeschrieben. Aus Gründen der Einheitlichkeit '%s' hier auch "
                     "%sschreiben?",
                     first, upper ? "groß" : "klein", sug ? sug : "", upper ? "groß" : "klein");
            const char *sugs[1] = {sug};
            int rc = sug ? ll_native_push_match(out, rule, t[i].start, t[i].end, msg, "", sugs, 1) : -1;
            free(sug);
            if (rc != 0) return -1;
        }
    }
    return 0;
}

/* ---- RedundantModalOrAuxiliaryVerb ---- */

/* "[,;.:?!-–—…]": the range covers nearly every single character. */
static int is_redundant_mark(const char *s) {
    uint32_t cp = 0;
    size_t k = *s ? ll_utf8_decode(s, &cp) : 0;
    if (k == 0 || s[k]) return 0;
    return (cp >= '!' && cp <= 0x2013) || cp == 0x2014 || cp == 0x2019 || cp == 0x2018 || cp == 0x201A ||
           (cp >= 0x201C && cp <= 0x201E) || cp == 0x2039 || cp == 0x203A;
}

static int is_conjunction(const char *s) {
    return strcmp(s, "und") == 0 || strcmp(s, "oder") == 0 || strcmp(s, "sowie") == 0;
}

static int is_break(const ll_token *t) { return is_redundant_mark(t->text) || is_conjunction(t->text); }

static int same(const ll_token *a, const ll_token *b) { return strcmp(a->text, b->text) == 0; }
static int same_fold(const ll_token *a, const ll_token *b) { return ll_utf8_equal_fold(a->text, b->text); }

/* The participle before the conjunction again, at the end of the clause that starts at from; 0 if there is none. */
static size_t repeated_participle(const ll_token *t, size_t n, size_t conj, size_t from) {
    if (!ll_de_tok_pos(&t[conj - 1], "PA2")) return 0;
    for (size_t i = from; i < n && !is_break(&t[i]); i++)
        if (same(&t[i], &t[conj - 1])) return i + 1 == n || is_break(&t[i + 1]) ? i : 0;
    return 0;
}

typedef struct {
    size_t from, to; /* token indexes; the match starts at the end of the first one */
    int clause;      /* more than the verb is redundant */
    size_t keep;     /* the tokens up to here stay, if not 0 */
} redundant;

/* t[i] repeats the verb t[v] after the conjunction t[conj]. */
static int find_redundant(const ll_token *t, size_t n, size_t v, size_t conj, size_t i, redundant *r) {
    int adjacent = v == conj - 1;
    *r = (redundant){i - 1, i, 0, 0};
    if (i - 1 == conj) {
        if (adjacent) return 0;
        size_t k = 1;
        while (i + k < n && same_fold(&t[i + k], &t[v + k])) k++;
        if (k > 1 && v + k == conj) return 0;
        r->clause = k > 1;
        r->to = i + k - 1;
        return 1;
    }
    if (same_fold(&t[i - 1], &t[v - 1]) && ll_de_tok_pos(&t[i - 1], "PRO:PER") && !ll_de_tok_pos(&t[i - 1], "ART")) {
        *r = adjacent ? (redundant){v - 2, v, 1, 0} : (redundant){i - 2, i, 1, 0};
        return 1;
    }
    const ll_token *next = i + 1 < n ? &t[i + 1] : NULL;
    if (next && same_fold(next, &t[v + 1]) &&
        (ll_de_tok_pos(next, "PRO:IND") ||
         (ll_de_tok_pos(next, "PRO:PER") && strcmp(next->text, "Sie") != 0 && !ll_de_tok_pos(next, "ART")))) {
        int subjunctive = 0;
        for (size_t k = 0; k < t[i].n_readings; k++) {
            const char *pos = t[i].readings[k].pos;
            subjunctive |= pos && (ll_de_starts(pos, "VER:AUX:") || ll_de_starts(pos, "VER:MOD:")) &&
                           ll_de_ends(pos, "KJ1");
        }
        if (!ll_de_tok_pos(next, "PRO:PER:AKK") || !subjunctive) *r = (redundant){i - 1, i + 1, 1, 0};
        return 1;
    }
    if (ll_de_tok_pos(&t[i - 1], "PRO:PER") || strcmp(t[i - 1].text, "da") == 0 || strcmp(t[i - 1].text, "zu") == 0 ||
        same(&t[v + 1], &t[i - 1]))
        return 0;
    if (next && (ll_de_tok_pos(next, "PRO:PER") || same(&t[i - 1], next) || same(&t[v - 1], next) ||
                 (ll_de_tok_pos(&t[v + 1], "VER:MOD") && ll_de_tok_pos(next, "VER:MOD")) ||
                 (adjacent && !is_break(next))))
        return 0;
    if (!adjacent && (!next || is_break(next))) return 0;
    if (adjacent) {
        size_t k = 1;
        while (v > k && i - k > conj && same(&t[v - k], &t[i - k])) k++;
        *r = (redundant){v - k, v, k > 1, 0};
        return 1;
    }
    size_t participle = repeated_participle(t, n, conj, i + 1);
    if (participle > 0) {
        *r = (redundant){i - 1, participle, 1, participle};
        return 1;
    }
    size_t k = 1;
    while (k + v < conj && k + i < n && same(&t[v + k], &t[i + k])) k++;
    if (k + v == conj) *r = (redundant){i - 1, i + k - 1, 1, 0};
    return 1;
}

static int push_redundant(ll_rule *rule, const ll_token *t, size_t verb, const redundant *r, int modal,
                          ll_rule_match_vec *out) {
    char msg[256];
    snprintf(msg, sizeof(msg),
             "%s scheint redundant zu sein. Prüfen Sie, ob es gelöscht oder der Satz umformuliert werden kann.",
             r->clause ? "Der Satzteil" : modal ? "Das Modalverb" : "Das Hilfsverb");
    char *sug = strdup("");
    for (size_t i = verb + 1; i < r->keep && sug; i++) {
        char *spaced = ll_de_join(sug, " "), *longer = spaced ? ll_de_join(spaced, t[i].text) : NULL;
        free(spaced);
        free(sug);
        sug = longer;
    }
    const char *sugs[1] = {sug};
    int rc = sug ? ll_native_push_match(out, rule, t[r->from].end, t[r->to].end, msg, "", sugs, 1) : -1;
    free(sug);
    return rc;
}

static int redundant_verb_match(ll_language *lang, ll_rule *rule, ll_token *t, size_t n, const char *text,
                                ll_rule_match_vec *out) {
    (void)lang;
    (void)text;
    for (size_t i = 2; i < n; i++) {
        int modal = ll_de_tok_pos(&t[i], "VER:MOD");
        if ((!modal && !ll_de_tok_pos(&t[i], "VER:AUX")) || i + 1 >= n || same(&t[i - 1], &t[i + 1])) continue;
        size_t verb = i;
        for (i++; i < n && !is_break(&t[i]);) i++;
        if (i >= n || !is_conjunction(t[i].text)) continue;
        size_t conj = i;
        for (i++; i < n && !is_break(&t[i]) && !same(&t[i], &t[verb]);) i++;
        redundant r;
        if (i < n && !is_break(&t[i]) && find_redundant(t, n, verb, conj, i, &r) &&
            push_redundant(rule, t, i, &r, modal, out) != 0)
            return -1;
    }
    return 0;
}

/* ---- Registration ---- */

/* German.getRelevantRules(): on a tie the later rule wins. */
static int rule_rank(const char *id) {
    static const char *const order[] = {
        "COMMA_PARENTHESIS_WHITESPACE", "UNPAIRED_BRACKETS", "DE_UNPAIRED_QUOTES", "UPPERCASE_SENTENCE_START",
        "WHITESPACE_RULE", "WHITESPACE_PARAGRAPH", "WHITESPACE_PARAGRAPH_BEGIN", "EMPTY_LINE", "TOO_LONG_PARAGRAPH",
        "PUNCTUATION_PARAGRAPH_END", "DE_SIMPLE_REPLACE", "OLD_SPELLING_RULE", "DE_SENTENCE_WHITESPACE",
        "DE_DOUBLE_PUNCTUATION", "MISSING_VERB", "GERMAN_WORD_REPEAT_RULE", "GERMAN_WORD_REPEAT_BEGINNING_RULE",
        "GERMAN_WRONG_WORD_IN_CONTEXT", "DE_AGREEMENT", "DE_AGREEMENT2", "DE_CASE", "DE_DASH", "DE_VERBAGREEMENT",
        "DE_SUBJECT_VERB_AGREEMENT", "DE_WORD_COHERENCY", "DE_SIMILAR_NAMES", "DE_WIEDER_VS_WIDER",
        "STYLE_REPEATED_WORD_RULE_DE", "DE_COMPOUND_COHERENCY", "TOO_LONG_SENTENCE_DE", "FILLER_WORDS_DE",
        "PASSIVE_SENTENCE_DE", "SENTENCE_WITH_MODAL_VERB_DE", "SENTENCE_WITH_MAN_DE",
        "SENTENCE_BEGINNING_WITH_CONJUNCTION_DE", "NON_SIGNIFICANT_VERB_DE", "UNNECESSARY_PHRASES_DE",
        "GERMAN_PARAGRAPH_REPEAT_BEGINNING_RULE", "DE_DU_UPPER_LOWER", "EINHEITEN_METRISCH",
        "COMMA_IN_FRONT_RELATIVE_CLAUSE", "COMMA_BEHIND_RELATIVE_CLAUSE", "REDUNDANT_MODAL_VERB",
        "READABILITY_RULE_SIMPLE_DE", "READABILITY_RULE_DIFFICULT_DE", "COMPOUND_INFINITIV_RULE",
        "STYLE_REPEATED_SHORT_SENTENCES", "STYLE_REPEATED_SENTENCE_BEGINNING", "DE_REPEATEDWORDS",
        "TOO_OFTEN_USED_VERB_DE", "TOO_OFTEN_USED_NOUN_DE", "TOO_OFTEN_USED_ADJECTIVE_DE"};
    int n = (int)(sizeof(order) / sizeof(order[0]));
    for (int i = 0; i < n; i++)
        if (strcmp(order[i], id) == 0) return i;
    return n; /* the compound rule of the variants */
}

static int cmp_rules(const void *a, const void *b) {
    return rule_rank(((const ll_native_rule *)a)->rule.id) - rule_rank(((const ll_native_rule *)b)->rule.id);
}

static int add_small_rules(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    old_spelling *old = old_spelling_load(lang, data_dir, err, errsz);
    if (!old || ll_native_add_rule(lang, "OLD_SPELLING_RULE",
                                   "Findet Schreibweisen, die nur in der alten Rechtschreibung gültig waren", "TYPOS",
                                   "Mögliche Tippfehler", "misspelling", NULL, 0, 0, old_spelling_match, NULL, old,
                                   old_spelling_free, err, errsz) != 0)
        return -1;
    if (ll_native_add_rule(lang, "MISSING_VERB", "Satz ohne Verb", "GRAMMAR", "Grammatik", "uncategorized", NULL, 1, 0,
                           missing_verb_match, NULL, NULL, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "DE_DASH",
                           "Keine Leerzeichen in Bindestrich-Komposita (wie z.B. in 'Diäten- Erhöhung')",
                           "COMPOUNDING", "Getrennt- und Zusammenschreibung", "uncategorized",
                           "https://languagetool.org/insights/de/beitrag/grammatik-leerzeichen/"
                           "#fehler-1-leerzeichen-vor-und-nach-satzzeichen",
                           0, 0, dash_match, NULL, NULL, NULL, err, errsz) != 0 ||
        ll_add_coherency_rule(lang, data_dir, "DE_WORD_COHERENCY",
                              "Einheitliche Schreibweise für Wörter mit mehr als einer korrekten Schreibweise", "MISC",
                              "Sonstiges", "uncategorized",
                              "'%s' und '%s' sollten nicht gleichzeitig benutzt werden.", err, errsz) != 0 ||
        ll_native_add_rule(lang, "DE_SIMILAR_NAMES", "Mögliche Tippfehler in Namen finden", "TYPOS",
                           "Mögliche Tippfehler", "uncategorized", NULL, 1, 0, NULL, similar_name_match, NULL, NULL,
                           err, errsz) != 0 ||
        ll_native_add_rule(lang, "DE_WIEDER_VS_WIDER", "Möglicher Tippfehler 'spiegeln ... wieder (wider)'", "TYPOS",
                           "Mögliche Tippfehler", "uncategorized", NULL, 0, 0, wieder_match, NULL, NULL, NULL, err,
                           errsz) != 0 ||
        ll_native_add_rule(lang, "DE_COMPOUND_COHERENCY",
                           "Einheitliche Schreibweise bei Komposita (mit oder ohne Bindestrich)", "STYLE", "Stil",
                           "uncategorized", NULL, 0, 0, NULL, compound_coherency_match, NULL, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "DE_DU_UPPER_LOWER", "Einheitliche Verwendung von Du/du, Dir/dir etc.", "CASING",
                           "Groß-/Kleinschreibung", "uncategorized",
                           "https://languagetool.org/insights/de/beitrag/duzen-grossgeschrieben/", 0, 0, NULL,
                           du_match, NULL, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "REDUNDANT_MODAL_VERB", "Redundantes Modal- oder Hilfsverb", "STYLE", "Stil", "style",
                           NULL, 1, 0, redundant_verb_match, NULL, NULL, NULL, err, errsz) != 0)
        return -1;
    return 0;
}

int ll_german_native_rules_init(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    if (!ll_is_german_code(lang->code)) return 0;
    if (antipatterns_init(lang, err, errsz) != 0 || add_small_rules(lang, data_dir, err, errsz) != 0 ||
        ll_german_agreement_rules_init(lang, err, errsz) != 0 ||
        ll_german_case_rule_init(lang, data_dir, err, errsz) != 0 || ll_german_verb_rules_init(lang, err, errsz) != 0 ||
        ll_german_comma_rules_init(lang, err, errsz) != 0 || ll_german_style_rules_init(lang, err, errsz) != 0)
        return -1;
    qsort(lang->native_rules, lang->n_native_rules, sizeof(*lang->native_rules), cmp_rules);
    return 0;
}
