#include "lang/de/german.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Port of GermanTagger and SwissGermanTagger. */

#include "lang/de/german_tagger_data.inc"

/* ------------------------------------------------------------------ */
/* Java string helpers                                                */
/* ------------------------------------------------------------------ */

int ll_de_starts(const char *s, const char *prefix) { return s && strncmp(s, prefix, strlen(prefix)) == 0; }

int ll_de_ends(const char *s, const char *suffix) {
    size_t n = s ? strlen(s) : 0, k = strlen(suffix);
    return n >= k && strcmp(s + n - k, suffix) == 0;
}

int ll_de_starts_any(const char *s, const char *const *prefixes) {
    for (; *prefixes; prefixes++)
        if (ll_de_starts(s, *prefixes)) return 1;
    return 0;
}

int ll_de_contains_any(const char *s, const char *const *parts) {
    for (; *parts; parts++)
        if (strstr(s, *parts)) return 1;
    return 0;
}

int ll_de_equals_any(const char *s, const char *const *words) {
    for (; *words; words++)
        if (strcmp(s, *words) == 0) return 1;
    return 0;
}

char *ll_de_join(const char *a, const char *b) {
    size_t n = strlen(a), k = strlen(b);
    char *s = (char *)malloc(n + k + 1);
    if (!s) return NULL;
    memcpy(s, a, n);
    memcpy(s + n, b, k + 1);
    return s;
}

static size_t first_len(const char *s) {
    uint32_t cp;
    return *s ? ll_utf8_decode(s, &cp) : 0;
}

/* substring(0, 1) in the given case, plus substring(1), also in lowercase if lower_rest. */
static char *recase(const char *s, int upper_first, int lower_rest) {
    size_t n = first_len(s);
    char head[8] = "";
    memcpy(head, s, n);
    char *h = upper_first ? ll_utf8_toupper(head) : ll_utf8_tolower(head);
    char *t = lower_rest ? ll_utf8_tolower(s + n) : strdup(s + n);
    char *r = h && t ? ll_de_join(h, t) : NULL;
    free(h);
    free(t);
    return r;
}

static int same_owned(const char *s, char *other) {
    int r = other && strcmp(s, other) == 0;
    free(other);
    return r;
}

static int starts_lower(const char *s) { return same_owned(s, recase(s, 0, 0)); }
static int is_capitalized(const char *s) { return same_owned(s, recase(s, 1, 1)); }

/* removeEnd(word, tail) */
static char *without_end(const char *word, const char *tail) {
    size_t n = strlen(word);
    return strndup(word, ll_de_ends(word, tail) ? n - strlen(tail) : n);
}

/* The text after the first of the prefixes that matches, like removePattern("^(a|b|...)"). */
static const char *after_prefix(const char *s, const char *const *prefixes) {
    for (; *prefixes; prefixes++)
        if (ll_de_starts(s, *prefixes)) return s + strlen(*prefixes);
    return s;
}

static int is_blank(const char *s) {
    for (uint32_t cp; *s;) {
        s += ll_utf8_decode(s, &cp);
        if (!ll_utf8_is_space(cp)) return 0;
    }
    return 1;
}

static int is_alphanumeric(const char *s) {
    if (!*s) return 0;
    for (uint32_t cp; *s;) {
        s += ll_utf8_decode(s, &cp);
        if (!ll_utf8_is_letter(cp) && !ll_utf8_is_digit(cp)) return 0;
    }
    return 1;
}

/* matches(".*i.+") */
static int has_inner_i(const char *s) {
    const char *i = strchr(s, 'i');
    return i && i[1];
}

/* [A-ZÖÄÜ] and [a-zöäüß] */
static int is_german_upper(uint32_t c) { return (c >= 'A' && c <= 'Z') || c == 0xD6 || c == 0xC4 || c == 0xDC; }
static int is_german_lower(uint32_t c) {
    return (c >= 'a' && c <= 'z') || c == 0xF6 || c == 0xE4 || c == 0xFC || c == 0xDF;
}

/* ------------------------------------------------------------------ */
/* Readings                                                           */
/* ------------------------------------------------------------------ */

void ll_german_readings_free(ll_de_readings *r) {
    ll_readings_free(r->items, r->n);
    memset(r, 0, sizeof(*r));
}

static void push(ll_de_readings *r, const char *word, const char *pos, const char *lemma) {
    ll_readings_push(&r->items, &r->n, &r->cap, word, lemma, pos);
}

static void push_joined(ll_de_readings *r, const char *word, const char *pos, const char *stem, const char *lemma) {
    char *s = ll_de_join(stem, lemma);
    if (s) push(r, word, pos, s);
    free(s);
}

static void push_pos2(ll_de_readings *r, const char *word, const char *pos, const char *suffix, const char *stem,
                      const char *lemma) {
    char *p = ll_de_join(pos, suffix);
    if (p) push_joined(r, word, p, stem, lemma);
    free(p);
}

/* getWordTagger().tag(form), with word as the token. */
static void look_up(ll_tagger *t, const char *form, const char *word, ll_de_readings *out) {
    ll_reading *r = NULL;
    size_t n = 0;
    if (ll_tagger_lookup_exact(t, form, &r, &n) != 0) return;
    for (size_t i = 0; i < n; i++) push(out, word, r[i].pos, r[i].lemma);
    ll_readings_free(r, n);
}

static void look_up_owned(ll_tagger *t, char *form, const char *word, ll_de_readings *out) {
    if (form) look_up(t, form, word, out);
    free(form);
}

static int any_pos_starts(const ll_de_readings *r, const char *prefix) {
    for (size_t i = 0; i < r->n; i++)
        if (ll_de_starts(r->items[i].pos, prefix)) return 1;
    return 0;
}

/* readings.toString().contains(text) */
static int any_contains(const ll_de_readings *r, const char *text) {
    for (size_t i = 0; i < r->n; i++)
        if (r->items[i].pos && strstr(r->items[i].pos, text)) return 1;
    return 0;
}

static int pos_123(const char *pos) {
    return ll_de_starts(pos, "VER:1") || ll_de_starts(pos, "VER:2") || ll_de_starts(pos, "VER:3");
}

static const char *last3(const char *pos) {
    size_t n = strlen(pos);
    return n > 3 ? pos + n - 3 : pos;
}

/* ------------------------------------------------------------------ */
/* Forms derived from spelling.txt (ExpansionInfos)                   */
/* ------------------------------------------------------------------ */

/* Prefixed verbs: "prefix\0infix\0verb\0". */
static char *verb_info(const char *prefix, const char *infix, const char *verb) {
    size_t a = strlen(prefix) + 1, b = strlen(infix) + 1, c = strlen(verb) + 1;
    char *s = (char *)malloc(a + b + c);
    if (!s) return NULL;
    memcpy(s, prefix, a);
    memcpy(s + a, infix, b);
    memcpy(s + a + b, verb, c);
    return s;
}

static int put_owned(ll_strmap *m, const char *a, const char *b, const char *c, char *value) {
    char *ab = ll_de_join(a, b), *key = ab ? ll_de_join(ab, c) : NULL;
    int rc = value && key ? ll_strmap_put(m, key, value, free) : -1;
    if (rc != 0) free(value);
    free(ab);
    free(key);
    return rc;
}

typedef struct {
    const char *const *tags;
    int participle;
    size_t base_len;
} adjective_info;

static int add_adjective(ll_german *g, const char *word, const char *suffix, const char *const *tags, int participle) {
    adjective_info *info = (adjective_info *)calloc(1, sizeof(*info));
    char *form = ll_de_join(word, suffix);
    if (info) *info = (adjective_info){tags, participle, strlen(word)};
    int rc = info && form ? ll_strmap_put(&g->adjectives, form, info, free) : -1;
    if (rc != 0) free(info);
    free(form);
    return rc;
}

static int add_adjectives(ll_german *g, const char *word, int participle) {
    return add_adjective(g, word, "", adjective_tags, participle) |
           add_adjective(g, word, "e", adjective_tags_e, participle) |
           add_adjective(g, word, "en", adjective_tags_en, participle) |
           add_adjective(g, word, "er", adjective_tags_er, participle) |
           add_adjective(g, word, "em", adjective_tags_em, participle) |
           add_adjective(g, word, "es", adjective_tags_es, participle);
}

static int add_verb(ll_language *lang, const char *prefix, const char *verb) {
    ll_german *g = ll_german_state(lang);
    ll_strvec forms = {0};
    ll_german_verb_forms(lang, verb, &forms);
    int rc = 0;
    for (size_t i = 0; rc == 0 && i < forms.n; i++)
        if (!strstr(forms.items[i], "ß")) /* no old spellings such as "gewußt" */
            rc = put_owned(&g->verbs, prefix, forms.items[i], "", verb_info(prefix, "", verb));
    ll_strvec_free(&forms);
    if (rc != 0) return rc;
    char *upper = ll_utf8_upper_first(prefix);
    if (!upper) return -1;
    rc = put_owned(&g->verbs, prefix, "zu", verb, verb_info(prefix, "zu", verb)) |
         put_owned(&g->noun_verbs, upper, verb, "", ll_de_join(upper, verb)) |
         put_owned(&g->genitive_verbs, upper, verb, "s", ll_de_join(upper, verb));
    free(upper);
    return rc;
}

static int load_expansions(ll_language *lang, const char *path, char *err, size_t errsz) {
    ll_german *g = ll_german_state(lang);
    char *content = NULL, *save = NULL;
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) return -1;
    int rc = 0;
    for (char *line = strtok_r(content, "\n", &save); line && rc == 0; line = strtok_r(NULL, "\n", &save)) {
        if (*line == '#') continue;
        line[strcspn(line, "#")] = '\0';
        while (isspace((unsigned char)*line)) line++;
        size_t n = strlen(line);
        while (n > 0 && isspace((unsigned char)line[n - 1])) line[--n] = '\0';
        int participle = ll_de_ends(line, "/P");
        /* "...ste/A" and "...er/A" would miss the comparative tags */
        if (participle || (ll_de_ends(line, "/A") && !ll_de_ends(line, "ste/A") && !ll_de_ends(line, "er/A"))) {
            line[strcspn(line, "/")] = '\0';
            rc = add_adjectives(g, line, participle);
        } else if (strchr(line, '_') && !ll_de_ends(line, "_in")) {
            char *verb = strchr(line, '_');
            *verb++ = '\0';
            verb[strcspn(verb, "_")] = '\0';
            rc = add_verb(lang, line, verb);
        }
    }
    free(content);
    if (rc != 0) ll_set_error(err, errsz, "out of memory");
    return rc;
}

/* ------------------------------------------------------------------ */
/* Sentence tagging                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
    ll_language *lang;
    const ll_german *g;
    ll_tagger *t;
    const char *const *words;
    size_t n;
    ll_de_readings *out; /* of the current word */
} tag_ctx;

static size_t index_of(const tag_ctx *c, const char *word) {
    size_t i = 0;
    while (i < c->n && strcmp(c->words[i], word) != 0) i++;
    return i;
}

static int is_first(const tag_ctx *c, const char *word) { return c->n > 0 && strcmp(c->words[0], word) == 0; }

/* "jede*r", "Werkstudent:innen-Zielgruppe", "Werkstudent:innenzielgruppe"; 0 if there is no gender gap. */
static int tag_gender_gap(const tag_ctx *c, size_t i, ll_de_readings *out) {
    static const char *const endings[] = {"in", "innen", "r", "e", NULL};
    if (i + 2 >= c->n) return 0;
    const char *sign = c->words[i + 1], *end = c->words[i + 2], *word = c->words[i];
    if (!*sign || sign[1] || !strchr("*:_/", *sign)) return 0;
    if (ll_de_equals_any(end, endings)) {
        look_up(c->t, word, word, out);
        look_up_owned(c->t, ll_de_join(word, end), word, out);
        return 1;
    }
    if (!ll_de_starts(end, "innen")) return 0;
    const char *p = end + 5;
    uint32_t cp = 0;
    int hyphen = *p == '-';
    if (hyphen) {
        p += 1 + ll_utf8_decode(p + 1, &cp);
        if (!is_german_upper(cp)) return 0;
    }
    if (!*p) return 0;
    for (const char *q = p; *q;) {
        q += ll_utf8_decode(q, &cp);
        if (!is_german_lower(cp) && cp != '-') return 0;
    }
    if (hyphen) look_up(c->t, strrchr(end, '-') + 1, word, out);
    else {
        const char *last = p;
        for (const char *q = p; (q = strstr(q, "innen")); q += 5) last = q + 5;
        look_up_owned(c->t, ll_utf8_upper_first(last), word, out);
    }
    return 1;
}

/* "Geh bitte!" besides "Gehe bitte!": only where an imperative is likely. */
static void tag_imperative(const tag_ctx *c, const char *word, int at_start, ll_de_readings *out) {
    static const char *const triggers[] = {"ich", "er", "es", "sie", "bitte", "aber", "nun", "jetzt", "„", NULL};
    const char *previous = "";
    size_t i = index_of(c, word);
    while (i-- > 0) {
        previous = c->words[i];
        if (!is_blank(previous) || !*previous) break;
    }
    int triggered = at_start && c->n > 1;
    for (size_t k = 0; !triggered && triggers[k]; k++) triggered = ll_utf8_equal_fold(previous, triggers[k]);
    if (!triggered) return;
    char *w = at_start || strcmp(previous, "„") == 0 ? ll_utf8_tolower(word) : strdup(word);
    char *with_e = w ? ll_de_join(w, "e") : NULL;
    ll_de_readings r = {0};
    if (with_e) look_up(c->t, with_e, word, &r);
    for (size_t k = 0; k < r.n; k++) {
        if (!ll_de_starts(r.items[k].pos, "VER:IMP:SIN")) continue;
        const ll_tagged_vec *removed = (const ll_tagged_vec *)ll_strmap_get(&c->t->removed, w);
        int drop = 0;
        for (size_t j = 0; removed && j < removed->n && !drop; j++)
            drop = strcmp(removed->items[j].lemma, r.items[k].lemma) == 0 &&
                   strcmp(removed->items[j].tag, r.items[k].pos) == 0;
        if (!drop) push(out, word, r.items[k].pos, r.items[k].lemma);
        break;
    }
    ll_german_readings_free(&r);
    free(with_e);
    free(w);
}

/* "2019er" and nouns made from adjectives and participles ("ein Verletzter"). */
static void tag_substantivated(const tag_ctx *c, const char *word, ll_de_readings *out) {
    if (!ll_de_ends(word, "er")) return;
    size_t digits = strspn(word, "0123456789");
    if (digits >= 4 && digits == strlen(word) - 2) {
        static const char *const cases[] = {"NOM", "AKK", "GEN", "DAT"}, *const numbers[] = {"PLU", "SIN"},
                                 *const genders[] = {"MAS", "FEM", "NEU"}, *const kinds[] = {"DEF", "IND", "SOL"};
        for (int i = 0; i < 4 * 2 * 3 * 3; i++) {
            char tag[40];
            snprintf(tag, sizeof(tag), "ADJ:%s:%s:%s:GRU:%s", cases[i / 18], numbers[i / 9 % 2], genders[i / 3 % 3],
                     kinds[i % 3]);
            push(out, word, tag, word);
        }
        return;
    }
    ll_de_readings r = {0};
    look_up_owned(c->t, ll_utf8_tolower(word), word, &r);
    int adverb = any_pos_starts(&r, "ADV");
    ll_german_readings_free(&r);
    if (adverb) return;
    for (size_t i = index_of(c, word) + 1; i < c->n; i++) {
        const char *next = c->words[i];
        if (is_blank(next)) continue;
        if (ll_starts_with_uppercase(next) || strcmp(next, "als") == 0) return;
        break;
    }
    look_up_owned(c->t, strndup(word, strlen(word) - 1), word, &r);
    for (size_t i = 0; i < r.n; i++) {
        if (!r.items[i].pos || strcmp(r.items[i].pos, "SUB:NOM:SIN:FEM:ADJ") != 0) continue;
        push(out, word, "SUB:NOM:SIN:MAS:ADJ", word);
        push(out, word, "SUB:GEN:PLU:MAS:ADJ", word);
        break;
    }
    ll_german_readings_free(&r);
}

static int is_lowercase_adjective(const tag_ctx *c, const char *word) {
    ll_de_readings r = {0};
    look_up_owned(c->t, ll_utf8_lower_first(word), word, &r);
    int yes = r.n > 0 && ll_de_starts(r.items[0].pos, "ADJ");
    ll_german_readings_free(&r);
    return yes;
}

/* The last compound part, or the word itself. */
static char *last_part(const tag_ctx *c, const char *word, int require_upper) {
    ll_strvec parts = {0};
    ll_german_split(c->g, word, 1, &parts);
    const char *last = parts.n ? parts.items[parts.n - 1] : word;
    char *r = parts.n > 1 && require_upper ? ll_utf8_upper_first(last) : strdup(last);
    ll_strvec_free(&parts);
    return r;
}

/* sanitizeWord(): "SSL-Zertifikat" -> "Zertifikat" */
static char *relevant_part(const tag_ctx *c, const char *word) {
    size_t n = strlen(word);
    if (n == 0 || word[n - 1] == '-') return strdup(word);
    const char *hyphen = strrchr(word, '-');
    char *last = last_part(c, hyphen && !is_blank(hyphen + 1) ? hyphen + 1 : word, ll_starts_with_uppercase(word));
    if (!last) return NULL;
    ll_de_readings r = {0};
    look_up(c->t, last, word, &r);
    int ok = r.n > 0 && (ll_de_starts(r.items[0].pos, "SUB") || ll_de_starts(r.items[0].pos, "ADJ") ||
                         is_lowercase_adjective(c, last));
    ll_german_readings_free(&r);
    if (ok) return last;
    free(last);
    return strdup(word);
}

/* A known first or third person form also gets the imperative and the other way round. */
static void add_weak_forms(const tag_ctx *c, const char *word, ll_de_readings *out) {
    static const char *const excluded[] = {"gar", "mal", "null", "trotz", NULL};
    char *lower = ll_utf8_tolower(word);
    if (lower && !ll_de_starts_any(lower, separable_prefixes) && !ll_de_starts_any(lower, not_a_verb) &&
        (strcmp(word, lower) == 0 || is_capitalized(word)) && (is_first(c, word) || starts_lower(word))) {
        int prefixed = ll_de_starts_any(lower, inseparable_prefixes);
        const char *stem = prefixed ? after_prefix(lower, inseparable_prefixes) : word;
        char *prefix = prefixed ? without_end(word, stem) : strdup("");
        char *lower_prefix = prefix ? ll_utf8_tolower(prefix) : NULL;
        ll_de_readings verbs = {0};
        if (lower_prefix && !ll_de_equals_any(stem, excluded)) look_up(c->t, stem, word, &verbs);
        for (size_t i = 0; i < verbs.n; i++) {
            const char *pos = verbs.items[i].pos, *lemma = verbs.items[i].lemma;
            if (ll_de_starts(pos, "VER:IMP:SIN:SFT") && !any_contains(out, "VER:1:SIN:PRÄ:SFT"))
                push_joined(out, word, "VER:1:SIN:PRÄ:SFT", lower_prefix, lemma);
            if (ll_de_starts(pos, "VER:1:SIN:PRÄ:SFT") && !any_contains(out, "VER:IMP:SIN:SFT"))
                push_joined(out, word, "VER:IMP:SIN:SFT", lower_prefix, lemma);
        }
        ll_german_readings_free(&verbs);
        free(prefix);
        free(lower_prefix);
    }
    free(lower);
}

/* "herumgeben", because of "herum_geben" in spelling.txt. */
static void tag_listed_verb(const tag_ctx *c, const char *word, const char *info, ll_de_readings *out) {
    const char *prefix = info, *infix = prefix + strlen(prefix) + 1, *verb = infix + strlen(infix) + 1;
    if (!starts_lower(prefix) || !*prefix) return;
    int weak = 0;
    int is_verb = !ll_de_contains_any(word, not_a_verb);
    int separable = ll_de_starts_any(prefix, separable_prefixes) && is_verb;
    int inseparable = ll_de_starts_any(prefix, inseparable_prefixes) && is_verb;
    int position_ok = is_first(c, word) || starts_lower(word);
    ll_de_readings r = {0};
    look_up(c->t, word + strlen(prefix) + strlen(infix), word, &r);
    for (size_t i = 0; i < r.n; i++) {
        const char *pos = r.items[i].pos, *lemma = r.items[i].lemma;
        if (!pos || !(ll_de_starts(pos, "VER:") || ll_de_starts(pos, "PA1:") || ll_de_starts(pos, "PA2:")) ||
            ll_de_starts(pos, "VER:MOD") || ll_de_starts(pos, "VER:AUX"))
            continue;
        const char *flexion = last3(pos);
        int regular = strcmp(flexion, "SFT") == 0 || !has_inner_i(word); /* not "aufnimm", "zernimm" */
        char tag[64];
        if (separable) {
            if (pos_123(pos) && position_ok) {
                push_pos2(out, word, pos, ":NEB", prefix, lemma);
            } else if (!ll_de_starts(pos, "VER:IMP")) {
                push_joined(out, word, pos, prefix, lemma);
            } else if (ll_de_starts(pos, "VER:IMP:SIN") && regular) {
                snprintf(tag, sizeof(tag), "VER:1:SIN:PRÄ:%s:NEB", flexion);
                push_joined(out, word, tag, prefix, lemma);
            }
        } else if (inseparable) {
            if (ll_de_starts(pos, "VER:IMP:SIN") || ll_de_starts(pos, "VER:1:SIN:PRÄ")) {
                if (regular) {
                    snprintf(tag, sizeof(tag), "VER:IMP:SIN%s", flexion); /* sic: no colon */
                    push_joined(out, word, tag, prefix, lemma);
                    snprintf(tag, sizeof(tag), "VER:1:SIN:PRÄ:%s", flexion);
                    push_joined(out, word, tag, prefix, lemma);
                }
            } else {
                push_joined(out, word, pos, prefix, lemma);
            }
        }
        if (strstr(pos, ":SFT")) weak = 1;
    }
    ll_german_readings_free(&r);
    if (strcmp(infix, "zu") == 0) {
        ll_german_readings_free(out);
        push_joined(out, word, weak ? "VER:EIZ:SFT" : "VER:EIZ:NON", prefix, verb);
    }
}

/* "Umweltmitarbeitende": [A-ZÖÄÜ][a-zöäüß]{2,25}mitarbeitenden? */
static size_t mitarbeitende_at(const char *word) {
    const char *end = strstr(word, "mitarbeitende");
    if (!end || (strcmp(end + 13, "") != 0 && strcmp(end + 13, "n") != 0)) return 0;
    uint32_t cp;
    const char *p = word + ll_utf8_decode(word, &cp);
    if (!is_german_upper(cp)) return 0;
    size_t n = 0;
    for (; p < end; n++) {
        p += ll_utf8_decode(p, &cp);
        if (!is_german_lower(cp)) return 0;
    }
    return n >= 2 && n <= 25 ? (size_t)(end - word) : 0;
}

static void tag_elative(const tag_ctx *c, const char *word, ll_de_readings *out) {
    static const char *const starts[] = {"bitter", "dunkel", "erz", "extra", "früh", "gemein", "hyper", "lau", "mega",
                                         "minder", "stock", "super", "tod", "ultra", "un", "ur", NULL};
    static const char *const removed[] = {"bitter", "dunkel", "erz", "extra", "früh", "gemein", "grund", "hyper",
                                          "lau", "mega", "minder", "stock", "super", "tod", "ultra", "ur", "un",
                                          "voll", NULL};
    if (!ll_de_starts_any(word, starts)) return;
    const char *rest = after_prefix(word, removed);
    if (ll_utf8_len(rest) <= 3) return;
    char *prefix = strndup(word, (size_t)(rest - word));
    ll_de_readings r = {0};
    look_up(c->t, rest, word, &r);
    for (size_t i = 0; prefix && i < r.n; i++)
        if (!(ll_utf8_len(prefix) == 2 && ll_de_starts(r.items[i].pos, "VER")))
            push_joined(out, word, r.items[i].pos, prefix, r.items[i].lemma);
    ll_german_readings_free(&r);
    free(prefix);
}

/* A verb prefix plus a known form: "einlädst", "erstickter", "abzugeben". */
static void tag_prefixed_verb(const tag_ctx *c, const char *word, const char *lower, ll_de_readings *out) {
    const char *stem = after_prefix(lower, verb_prefixes_regex);
    if (ll_utf8_len(stem) <= 2) return;
    int first = is_first(c, word);
    int plain = first || strcmp(word, lower) == 0;
    char *prefix = without_end(word, stem), *lp = prefix ? ll_utf8_tolower(prefix) : NULL;
    if (!lp) {
        free(prefix);
        return;
    }
    int un = strcmp(prefix, "un") == 0;
    int separable = ll_de_equals_any(lp, separable_prefixes), inseparable = ll_de_equals_any(lp, inseparable_prefixes);
    ll_de_readings r = {0};
    if (ll_de_starts(stem, "zu")) {
        look_up(c->t, stem + 2, word, &r);
        for (size_t i = 0; i < r.n; i++) {
            if (!ll_de_starts(r.items[i].pos, "VER:INF")) continue;
            char *tag = strdup(r.items[i].pos);
            if (tag) memcpy(tag + 4, "EIZ", 3);
            push_joined(out, word, tag, prefix, r.items[i].lemma);
            free(tag);
        }
        ll_german_readings_free(&r);
    }
    look_up(c->t, stem, word, &r);
    for (size_t i = 0; i < r.n; i++) {
        const char *pos = r.items[i].pos, *lemma = r.items[i].lemma;
        char tag[64];
        if (!pos) continue;
        if (ll_de_starts(pos, "VER") && !ll_de_starts(pos, "VER:PA") && !ll_de_starts(pos, "VER:AUX") &&
            !ll_de_starts(pos, "VER:MOD") && !un) {
            if (ll_de_starts(pos, "VER:INF")) {
                int upper = same_owned(word, recase(word, 1, 0));
                if (upper) {
                    push(out, word, "SUB:NOM:SIN:NEU:INF", word);
                    push(out, word, "SUB:DAT:SIN:NEU:INF", word);
                    push(out, word, "SUB:AKK:SIN:NEU:INF", word);
                }
                if (!upper || first) push_joined(out, word, pos, lp, lemma);
            } else if (ll_de_starts(pos, "VER:IMP")) {
                const char *flexion = last3(pos);
                if (!plain) continue;
                if (!separable) {
                    push_joined(out, word, pos, lp, lemma);
                    if (ll_de_starts(pos, "VER:IMP:SIN")) {
                        snprintf(tag, sizeof(tag), "VER:1:SIN:PRÄ:%s", flexion);
                        push_joined(out, word, tag, prefix, lemma);
                    }
                } else if (strcmp(flexion, "SFT") == 0 || !has_inner_i(word)) {
                    snprintf(tag, sizeof(tag), "VER:1:SIN:PRÄ:%s:NEB", flexion);
                    push_joined(out, word, tag, prefix, lemma);
                }
            } else if (separable && plain) {
                push_pos2(out, word, pos, ll_de_ends(pos, ":NEB") ? "" : ":NEB", lp, lemma);
                /* "durch" and "um" make both separable and inseparable verbs */
                if (ll_de_starts(pos, "VER:3:SIN:PRÄ") && (strcmp(prefix, "durch") == 0 || strcmp(prefix, "um") == 0)) {
                    push_joined(out, word, "VER:PA2:SFT", prefix, lemma);
                    push(out, word, "PA2:PRD:GRU:VER", word);
                }
            } else if (inseparable && plain) {
                push_joined(out, word, pos, lp, lemma);
                if (ll_de_starts(pos, "VER:3:SIN:PRÄ:SFT") ||
                    (ll_de_starts(pos, "VER:1:PLU:PRÄ:NON") && ll_de_contains_any(lemma, participle_like_present)) ||
                    (ll_de_starts(pos, "VER:1:PLU:PRT:NON") && ll_de_contains_any(lemma, participle_like_past))) {
                    snprintf(tag, sizeof(tag), "VER:PA2:%s", last3(pos));
                    push_joined(out, word, tag, prefix, lemma);
                    push(out, word, "PA2:PRD:GRU:VER", word);
                }
            }
        } else if ((ll_de_starts(pos, "PA") || ll_de_starts(pos, "VER:PA")) && plain) {
            if (!(un && ll_de_starts(pos, "VER:PA"))) push_joined(out, word, pos, lp, lemma);
        }
    }
    ll_german_readings_free(&r);

    /* "erstickter": er + stickt + er */
    static const struct {
        const char *suffix;
        const char *const *tags;
    } participles[] = {{"e", participle_tags_e},
                       {"em", participle_tags_em},
                       {"en", participle_tags_en},
                       {"er", participle_tags_er},
                       {"es", participle_tags_es}};
    for (size_t k = 0; plain && k < 5; k++) {
        if (!ll_de_ends(stem, participles[k].suffix)) continue;
        char *middle = without_end(stem, participles[k].suffix);
        char *lemma = without_end(word, participles[k].suffix);
        if (middle) look_up(c->t, middle, word, &r);
        for (size_t i = 0; lemma && i < r.n; i++) {
            if (!ll_de_starts(r.items[i].pos, "VER:3:SIN:PRÄ:SFT")) continue;
            for (const char *const *tag = participles[k].tags; *tag; tag++) {
                char full[64];
                snprintf(full, sizeof(full), "PA2:%s", *tag);
                push(out, word, full, lemma);
            }
        }
        ll_german_readings_free(&r);
        free(middle);
        free(lemma);
    }
    free(prefix);
    free(lp);
}

/* getAnalyzedTokens(tags, word, compoundParts) */
static void push_compound(const char *word, const ll_strvec *parts, const ll_de_readings *tags, ll_de_readings *out) {
    char *stem = strdup("");
    for (size_t i = 0; stem && i + 1 < parts->n; i++) {
        char *p = i == 0 ? strdup(parts->items[i]) : ll_utf8_lower_first(parts->items[i]);
        char *next = p ? ll_de_join(stem, p) : NULL;
        free(p);
        free(stem);
        stem = next;
    }
    for (size_t i = 0; stem && i < tags->n; i++) {
        /* no imperative, or "zehnfach" would be a verb */
        if (ll_de_starts(tags->items[i].pos, "VER:IMP")) continue;
        char *lemma = ll_utf8_lower_first(tags->items[i].lemma);
        if (lemma) push_joined(out, word, tags->items[i].pos, stem, lemma);
        free(lemma);
    }
    free(stem);
}

static void tag_single(const tag_ctx *c, const char *word, const ll_strvec *self, int at_start, ll_de_readings *out) {
    tag_imperative(c, word, at_start, out);
    if (out->n > 0) return;
    tag_substantivated(c, word, out);
    if (out->n > 0) return;
    tag_elative(c, word, out);
    uint32_t cp = 0;
    ll_utf8_decode(word, &cp);
    const char *space = strchr(word, ' ');
    if ((space && space != word && space[1]) || ll_utf8_is_digit(cp)) return;

    char *tail = relevant_part(c, word);
    size_t word_len = ll_utf8_len(word), tail_len = tail ? ll_utf8_len(tail) : 0;
    const char *cut = word;
    for (size_t k = word_len > tail_len ? word_len - tail_len : 0; k > 0; k--) cut += ll_utf8_decode(cut, &cp);
    char *stem = strndup(word, (size_t)(cut - word));
    char *last = tail ? last_part(c, tail, 1) : NULL;
    ll_de_readings r = {0}, linked = {0};
    if (last && stem) look_up(c->t, last, word, &r);
    int hyphen_stem = ll_de_ends(stem ? stem : "", "-");
    for (size_t i = 0; i < r.n; i++) {
        char *lemma = *stem && !hyphen_stem && ll_de_starts(r.items[i].pos, "SUB") ? ll_utf8_tolower(r.items[i].lemma)
                                                                                 : strdup(r.items[i].lemma);
        if (lemma) push_joined(&linked, word, r.items[i].pos, stem, lemma);
        free(lemma);
    }
    if (last && linked.n == 0 && strchr(word, '-') && is_lowercase_adjective(c, last))
        look_up_owned(c->t, ll_utf8_lower_first(last), word, &linked);
    if (linked.n == 0) {
        char *lower = ll_utf8_tolower(word);
        if (lower && ll_de_starts_any(lower, verb_prefixes) && !ll_de_contains_any(lower, not_a_verb) &&
            (strcmp(word, lower) == 0 || is_capitalized(word)))
            tag_prefixed_verb(c, word, lower, out);
        else
            push(out, word, NULL, NULL);
        free(lower);
    } else if (ll_starts_with_uppercase(word)) {
        for (size_t i = 0; i < linked.n; i++) push(out, word, linked.items[i].pos, linked.items[i].lemma);
    } else {
        /* the Java code passes the parts of the last part here */
        ll_strvec parts = {0};
        ll_german_split(c->g, tail, 1, &parts);
        push_compound(word, parts.n ? &parts : self, &linked, out);
        ll_strvec_free(&parts);
    }
    ll_german_readings_free(&r);
    ll_german_readings_free(&linked);
    free(tail);
    free(stem);
    free(last);
}

static void tag_compound(const tag_ctx *c, size_t i, const ll_strvec *parts, ll_de_readings *out) {
    static const char *const domains[] = {"com", "net", "org", "de", "at", "ch", "fr", "uk", "gov", NULL};
    static const char *const adjectives[] = {"freie", "freier", "freien", "freies", "freiem", NULL};
    const char *word = c->words[i];
    if (i + 2 < c->n && strcmp(c->words[i + 1], ".") == 0 && ll_de_equals_any(c->words[i + 2], domains)) return;
    const char *tail = parts->items[parts->n - 1], *head = parts->items[0];
    char *last = ll_starts_with_uppercase(word) && !ll_de_contains_any(tail, adjectives) ? ll_utf8_upper_first(tail)
                                                                                      : strdup(tail);
    ll_de_readings r = {0}, all = {0};
    look_up_owned(c->t, last, word, &r);
    if (r.n == 0) {
        push(out, word, NULL, NULL);
        return;
    }
    if (ll_de_equals_any(head, compound_first_parts)) {
        for (size_t k = 0; k < r.n; k++) {
            const char *pos = r.items[k].pos;
            if (pos_123(pos) && (is_first(c, word) || starts_lower(word)))
                push_pos2(out, word, pos, ll_de_ends(pos, "NEB") ? "" : ":NEB", head, r.items[k].lemma);
            else if (!ll_de_starts(pos, "VER:IMP"))
                push_joined(out, word, pos, head, r.items[k].lemma);
        }
    } else {
        push_compound(word, parts, &r, &all);
        for (size_t k = 0; k < all.n; k++)
            if (!strstr(all.items[k].pos, "VER")) push(out, word, all.items[k].pos, all.items[k].lemma);
    }
    ll_german_readings_free(&r);
    ll_german_readings_free(&all);
}

static int is_weise_adverb(const tag_ctx *c, const char *word) {
    if (!ll_de_ends(word, "erweise")) return 0;
    ll_de_readings r = {0};
    look_up_owned(c->t, without_end(word, "erweise"), word, &r);
    int yes = any_pos_starts(&r, "ADJ");
    ll_german_readings_free(&r);
    return yes;
}

static void tag_unknown(const tag_ctx *c, size_t i, int at_start, ll_de_readings *out) {
    const char *word = c->words[i];
    int nouns = strcmp(word, "Wegstrecken") != 0;
    const char *info;
    const adjective_info *adjective;
    size_t at;
    if ((info = (const char *)ll_strmap_get(&c->g->verbs, word))) {
        tag_listed_verb(c, word, info, out);
    } else if (nouns && (info = (const char *)ll_strmap_get(&c->g->noun_verbs, word))) {
        push(out, word, "SUB:NOM:SIN:NEU:INF", info);
        push(out, word, "SUB:AKK:SIN:NEU:INF", info);
        push(out, word, "SUB:DAT:SIN:NEU:INF", info);
    } else if (nouns && (info = (const char *)ll_strmap_get(&c->g->genitive_verbs, word))) {
        push(out, word, "SUB:GEN:SIN:NEU:INF", info);
    } else if ((adjective = (const adjective_info *)ll_strmap_get(&c->g->adjectives, word))) {
        char *base = strndup(word, adjective->base_len);
        for (const char *const *tag = adjective->tags; base && *tag; tag++) {
            char full[64];
            snprintf(full, sizeof(full), "%s%s%s", adjective->participle ? "PA2:" : "ADJ:", *tag + 4,
                     adjective->participle ? ":VER" : "");
            push(out, word, full, base);
        }
        free(base);
    } else if (is_weise_adverb(c, word)) {
        for (const char *const *tag = weise_tags; *tag; tag++) push(out, word, *tag, word);
    } else if ((at = mitarbeitende_at(word))) {
        ll_de_readings r = {0};
        look_up_owned(c->t, ll_utf8_upper_first(word + at), word, &r);
        char *lemma = strndup(word, at + 13);
        for (size_t k = 0; lemma && k < r.n; k++) push(out, word, r.items[k].pos, lemma);
        free(lemma);
        ll_german_readings_free(&r);
    } else if (!is_blank(word)) {
        ll_strvec parts = {0};
        ll_german_split(c->g, word, 1, &parts);
        if (parts.n <= 1) tag_single(c, word, &parts, at_start, out);
        else tag_compound(c, i, &parts, out);
        ll_strvec_free(&parts);
    }
}

static int tag_words(ll_language *lang, const char *const *words, size_t n, int ignore_case, ll_de_readings *out) {
    tag_ctx c = {lang, ll_german_state(lang), &lang->tagger, words, n, NULL};
    int first_word = 1;
    size_t pos = 0; /* characters before the word */
    for (size_t i = 0; i < n; i++) {
        const char *word = words[i];
        ll_de_readings known = {0};
        if (!tag_gender_gap(&c, i, &known)) look_up(c.t, word, word, &known);
        if (ignore_case && known.n == 0 && (first_word || (i > 0 && strcmp(words[i - 1], ":") == 0))) {
            look_up_owned(c.t, ll_utf8_tolower(word), word, &known);
            first_word = !is_alphanumeric(word);
        } else if (ignore_case && pos == 0) {
            look_up_owned(c.t, ll_utf8_tolower(word), word, &known);
        } else if (ignore_case && pos > 1 && known.n == 0) {
            size_t k = index_of(&c, word); /* start of direct speech */
            if (k > 2 && strcmp(words[k - 1], "„") == 0 && strcmp(words[k - 3], ":") == 0)
                look_up_owned(c.t, ll_utf8_tolower(word), word, &known);
        }
        if (known.n > 0) {
            out[i] = known;
            add_weak_forms(&c, word, &out[i]);
        } else {
            tag_unknown(&c, i, pos == 0, &out[i]);
        }
        if (out[i].n == 0) push(&out[i], word, NULL, NULL);
        pos += ll_utf8_len(word);
    }
    return 0;
}

static int has_tag(const ll_de_readings *r) {
    for (size_t i = 0; i < r->n; i++)
        if (r->items[i].pos) return 1;
    return 0;
}

int ll_german_lookup(ll_language *lang, const char *word, ll_de_readings *out) {
    memset(out, 0, sizeof(*out));
    tag_words(lang, &word, 1, 0, out);
    if (out->n > 0 && out->items[0].pos) return 1;
    ll_german_readings_free(out);
    return 0;
}

static char *replace_ss(const char *s) {
    char *out = strdup(s); /* "ß" has the same length */
    for (char *p = out; p && (p = strstr(p, "ss")); p += 2) memcpy(p, "ß", 2);
    return out;
}

int ll_german_tag_words(ll_language *lang, const char *const *words, size_t n, int ignore_case, ll_de_readings *out) {
    memset(out, 0, n * sizeof(*out));
    tag_words(lang, words, n, ignore_case, out);
    if (!ll_german_variant(lang)->is_swiss) return 0;
    for (size_t i = 0; i < n; i++) {
        if (!strstr(words[i], "ss") || has_tag(&out[i])) continue;
        char *german = replace_ss(words[i]);
        ll_de_readings r = {0};
        if (german && ll_german_lookup(lang, german, &r)) {
            ll_german_readings_free(&out[i]);
            for (size_t k = 0; k < r.n; k++) push(&out[i], words[i], r.items[k].pos, r.items[k].lemma);
            ll_german_readings_free(&r);
        }
        free(german);
    }
    return 0;
}

int ll_german_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n) {
    ll_de_readings r;
    ll_german_tag_words(lang, &word, 1, 1, &r);
    *out = r.items;
    *out_n = r.n;
    return 0;
}

/* Tags the raw tokens as Java does: with the whitespace between them. */
int ll_german_tag_sentence(ll_language *lang, const ll_raw_token *raw, size_t n_raw, const char *text,
                           size_t text_start, size_t text_end, ll_reading **out, size_t *out_n) {
    size_t spaces = 0, n = 0, at = text_start;
    for (size_t i = 0; i <= n_raw; i++) {
        size_t next = i < n_raw ? raw[i].start : text_end;
        if (next > at) spaces += next - at;
        if (i < n_raw) at = raw[i].end;
    }
    const char **words = (const char **)malloc((n_raw + spaces + 1) * sizeof(*words));
    size_t *index = (size_t *)malloc((n_raw + 1) * sizeof(*index));
    ll_de_readings *r = (ll_de_readings *)malloc((n_raw + spaces + 1) * sizeof(*r));
    char(*blanks)[8] = calloc(spaces + 1, sizeof(*blanks));
    int rc = words && index && r && blanks ? 0 : -1;
    if (rc == 0) {
        size_t b = 0;
        at = text_start;
        for (size_t i = 0; i <= n_raw; i++) {
            size_t next = i < n_raw ? raw[i].start : text_end;
            for (uint32_t cp; at < next; b++) {
                size_t k = ll_utf8_decode(text + at, &cp);
                memcpy(blanks[b], text + at, k);
                words[n++] = blanks[b];
                at += k;
            }
            if (i == n_raw) break;
            index[i] = n;
            words[n++] = raw[i].text;
            at = raw[i].end;
        }
        ll_german_tag_words(lang, words, n, 1, r);
        for (size_t i = 0; i < n_raw; i++) {
            out[i] = r[index[i]].items;
            out_n[i] = r[index[i]].n;
            r[index[i]].items = NULL;
            r[index[i]].n = 0;
        }
        for (size_t i = 0; i < n; i++) ll_german_readings_free(&r[i]);
    }
    free(words);
    free(index);
    free(r);
    free(blanks);
    return rc;
}

int ll_german_tagger_init(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    ll_german *g = ll_german_state(lang);
    char path[4096];
    ll_strmap_init(&g->verbs);
    ll_strmap_init(&g->noun_verbs);
    ll_strmap_init(&g->genitive_verbs);
    ll_strmap_init(&g->adjectives);
    snprintf(path, sizeof(path), "%s/hunspell/spelling.txt", data_dir);
    return load_expansions(lang, path, err, errsz);
}

void ll_german_tagger_free(ll_german *g) {
    ll_strmap_free(&g->verbs, free);
    ll_strmap_free(&g->noun_verbs, free);
    ll_strmap_free(&g->genitive_verbs, free);
    ll_strmap_free(&g->adjectives, free);
}
