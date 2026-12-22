#include "lang/ca/catalan.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

#include <utf8proc.h>

/* Port of CatalanTagger. */

typedef struct {
    ll_reading *items;
    size_t n, cap;
} readings;

static void add_reading(readings *out, const char *word, const char *lemma, const char *pos) {
    ll_readings_push(&out->items, &out->n, &out->cap, word, lemma, pos);
}

static void add_exact(ll_tagger *t, const char *lookup, const char *word, readings *out) {
    ll_reading *r = NULL;
    size_t n = 0;
    if (ll_tagger_lookup_exact(t, lookup, &r, &n) != 0) return;
    for (size_t i = 0; i < n; i++) add_reading(out, word, r[i].lemma, r[i].pos);
    ll_readings_free(r, n);
}

static int starts_with(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

static int ends_with(const char *s, const char *suffix) {
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && strcmp(s + n - m, suffix) == 0;
}

static char *concat(const char *a, size_t an, const char *b) {
    size_t bn = strlen(b);
    char *out = (char *)malloc(an + bn + 1);
    if (!out) return NULL;
    memcpy(out, a, an);
    memcpy(out + an, b, bn + 1);
    return out;
}

static char *nfc(const char *s) {
    for (const char *p = s; *p; p++)
        if ((unsigned char)*p >= 0x80) return (char *)utf8proc_NFC((const utf8proc_uint8_t *)s);
    return strdup(s);
}

/* VMP00SF.|A[QO].[FC]S. */
static int is_feminine_adjective(const char *tag) {
    size_t n = strlen(tag);
    if (n == 8) return starts_with(tag, "VMP00SF");
    return n == 6 && tag[0] == 'A' && (tag[1] == 'Q' || tag[1] == 'O') && (tag[3] == 'F' || tag[3] == 'C') &&
           tag[4] == 'S';
}

static int has_postag(ll_tagger *t, const char *word, int (*accept)(const char *tag)) {
    ll_reading *r = NULL;
    size_t n = 0;
    int found = 0;
    if (ll_tagger_lookup_exact(t, word, &r, &n) != 0) return 0;
    for (size_t i = 0; i < n && !found; i++) found = r[i].pos && accept(r[i].pos);
    ll_readings_free(r, n);
    return found;
}

static int is_vowel(uint32_t cp) {
    static const uint32_t vowels[] = {'a',  'e',  'i',  'o',  'u',  0xE0, 0xE9, 0xE8,
                                      0xED, 0xF2, 0xF3, 0xEF, 0xFC};
    for (size_t i = 0; i < sizeof(vowels) / sizeof(vowels[0]); i++)
        if (vowels[i] == cp) return 1;
    return 0;
}

/* .*[vowel].+[vowel].* on a lower-cased word */
static int has_two_vowels(const char *lower) {
    int first = -1, last = -1, i = 0;
    uint32_t cp;
    for (size_t n; *lower && (n = ll_utf8_decode(lower, &cp)); lower += n, i++)
        if (is_vowel(cp)) {
            if (first < 0) first = i;
            last = i;
        }
    return first >= 0 && last >= first + 2;
}

static int is_fs_adjective(const char *tag) { return strcmp(tag, "AQ0FS0") == 0; }

/* isValidAdjectiveForm(): grec(o)-, russ(o)-... */
static int is_adjective_stem(ll_tagger *t, const char *stem, size_t n) {
    static const char *const other[] = {"grec",  "sin",   "ital", "franc", "gal·l", "lus",
                                        "german", "hispan", "angl", "àrab",  "austr"};
    static const char *const wrong[] = {"greg",  "xines",   "italian", "frances", "portugues",
                                        "angles", "espanyol", "alemany", "arab",    "austríac"};
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++)
        if (strlen(wrong[i]) == n && memcmp(wrong[i], stem, n) == 0) return 0;
    for (size_t i = 0; i < sizeof(other) / sizeof(other[0]); i++)
        if (strlen(other[i]) == n && memcmp(other[i], stem, n) == 0) return 1;
    char *feminine = concat(stem, n, "a");
    int valid = feminine && has_postag(t, feminine, is_fs_adjective);
    free(feminine);
    return valid;
}

/* The last "o-" of s[0..n), or NULL. */
static const char *last_joint(const char *s, size_t n) {
    for (size_t i = n; i >= 2; i--)
        if (s[i - 1] == '-' && s[i - 2] == 'o') return s + i - 2;
    return NULL;
}

/* folklòrico-popular, franco-americano-alemany */
static int tag_compound_adjective(ll_tagger *t, const char *word, const char *lower, readings *out) {
    const char *last = last_joint(lower, strlen(lower));
    if (!last) return 0;
    const char *first = last_joint(lower, (size_t)(last - lower));
    int valid = is_adjective_stem(t, lower, (size_t)(last - lower)) ||
                (first && is_adjective_stem(t, lower, (size_t)(first - lower)) &&
                 is_adjective_stem(t, first + 2, (size_t)(last - first - 2)));
    if (!valid) return 0;
    ll_reading *r = NULL;
    size_t n = 0;
    int found = 0;
    if (ll_tagger_lookup_exact(t, last + 2, &r, &n) != 0) return 0;
    for (size_t i = 0; i < n && !found; i++) {
        if (!r[i].pos || r[i].pos[0] != 'A' || !r[i].lemma) continue;
        char *lemma = concat(lower, (size_t)(last - lower) + 2, r[i].lemma);
        if (lemma) add_reading(out, word, lemma, r[i].pos);
        free(lemma);
        found = 1;
    }
    ll_readings_free(r, n);
    return found;
}

static void tag_prefixed_verb(ll_tagger *t, const char *word, const char *lower, readings *out) {
    ll_reading *r = NULL;
    size_t n = 0;
    if (ll_tagger_lookup_exact(t, lower + 4, &r, &n) != 0) return;
    for (size_t i = 0; i < n; i++) {
        if (!r[i].pos || r[i].pos[0] != 'V' || !r[i].pos[1] || !r[i].lemma || strcmp(r[i].lemma, "nòmer") == 0)
            continue;
        char *lemma = concat("auto", 4, r[i].lemma);
        if (lemma) add_reading(out, word, lemma, r[i].pos);
        free(lemma);
    }
    ll_readings_free(r, n);
}

/* additionalTags() */
static void tag_additional(ll_tagger *t, const char *word, const char *lower, int valencian, readings *out) {
    size_t n = strlen(lower);
    if (n > 4 && ends_with(lower, "ment")) {
        char *adjective = strndup(lower, n - 4);
        int adverb = adjective && has_postag(t, adjective, is_feminine_adjective);
        free(adjective);
        if (adverb) {
            add_reading(out, word, lower, "RG");
            return;
        }
    }
    if (starts_with(lower, "auto") && has_two_vowels(lower + 4)) {
        tag_prefixed_verb(t, word, lower, out);
        return;
    }
    if (tag_compound_adjective(t, word, lower, out)) return;
    if (strstr(lower, "ŀ")) { /* one deprecated character for "l·" */
        char *plain = ll_str_replace_all(lower, "ŀ", "l·");
        if (plain) add_exact(t, plain, word, out);
        free(plain);
        return;
    }
    if (valencian && n > 4 && ends_with(lower, "iste")) {
        char *general = strdup(lower);
        if (!general) return;
        general[n - 1] = 'a';
        ll_reading *r = NULL;
        size_t k = 0;
        if (ll_tagger_lookup_exact(t, general, &r, &k) == 0)
            for (size_t i = 0; i < k && out->n == 0; i++) {
                if (r[i].pos && strcmp(r[i].pos, "NCCS000") == 0) add_reading(out, word, general, "NCMS000");
                if (r[i].pos && strcmp(r[i].pos, "AQ0CS0") == 0) add_reading(out, word, general, "AQ0MS0");
            }
        ll_readings_free(r, k);
        free(general);
    }
}

/* Tags for Valencian forms start with "0". */
static void filter_valencian(readings *r, int valencian) {
    size_t n = 0;
    for (size_t i = 0; i < r->n; i++) {
        ll_reading *x = &r->items[i];
        if (x->pos && x->pos[0] == '0') {
            if (!valencian) {
                free(x->token);
                free(x->lemma);
                free(x->pos);
                continue;
            }
            memmove(x->pos, x->pos + 1, strlen(x->pos));
        }
        r->items[n++] = *x;
    }
    r->n = n;
}

static const char *const verb_endings[] = {
    "a", "ada", "ades", "am", "ant", "ar", "ara", "aran", "arem", "aren", "ares", "areu", "aria", "arien", "aries",
    "arà", "aràs", "aré", "aríem", "aríeu", "assen", "asses", "assin", "assis", "at", "ats", "au", "ava", "aven",
    "aves", "e", "ec", "ega", "eguda", "egudes", "eguem", "eguen", "eguera", "egueren", "egueres", "egues",
    "eguessen", "eguesses", "eguessin", "eguessis", "egueu", "egui", "eguin", "eguis", "egut", "eguts", "egué",
    "eguérem", "eguéreu", "egués", "eguéssem", "eguésseu", "eguéssim", "eguéssiu", "eguí", "eix", "eixem", "eixen",
    "eixent", "eixeran", "eixerem", "eixeren", "eixeres", "eixereu", "eixeria", "eixerien", "eixeries", "eixerà",
    "eixeràs", "eixeré", "eixeríem", "eixeríeu", "eixes", "eixessen", "eixesses", "eixessin", "eixessis", "eixeu",
    "eixi", "eixia", "eixien", "eixies", "eixin", "eixis", "eixo", "eixé", "eixérem", "eixéreu", "eixés", "eixéssem",
    "eixésseu", "eixéssim", "eixéssiu", "eixí", "eixíem", "eixíeu", "em", "en", "es", "esc", "esca", "escuda",
    "escudes", "escut", "escuts", "esquem", "esquen", "esquera", "esqueren", "esqueres", "esques", "esquessen",
    "esquesses", "esquessin", "esquessis", "esqueu", "esqui", "esquin", "esquis", "esqué", "esquérem", "esquéreu",
    "esqués", "esquéssem", "esquésseu", "esquéssim", "esquéssiu", "esquí", "essen", "esses", "essin", "essis", "eu",
    "i", "ia", "ida", "ides", "ien", "ies", "iguem", "igueu", "im", "in", "int", "ir", "ira", "iran", "irem", "iren",
    "ires", "ireu", "iria", "irien", "iries", "irà", "iràs", "iré", "iríem", "iríeu", "is", "isc", "isca", "isquen",
    "isques", "issen", "isses", "issin", "issis", "it", "its", "iu", "ix", "ixen", "ixes", "o", "à", "àrem", "àreu",
    "às", "àssem", "àsseu", "àssim", "àssiu", "àvem", "àveu", "èixer", "éixer", "és", "éssem", "ésseu", "éssim",
    "éssiu", "í", "íem", "íeu", "írem", "íreu", "ís", "íssem", "ísseu", "íssim", "íssiu", "ïs"};

static int is_verb_ending(const char *s) {
    size_t lo = 0, hi = sizeof(verb_endings) / sizeof(verb_endings[0]);
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        int c = strcmp(s, verb_endings[mid]);
        if (c == 0) return 1;
        if (c < 0) hi = mid;
        else lo = mid + 1;
    }
    return 0;
}

/* tryTag(): the readings of a model verb with another lemma. */
static int try_tag(ll_language *lang, const char *word, const char *stem, const char *infinitive_ending,
                   const char *model, const char *ending, readings *out) {
    char *infinitive = concat(stem, strlen(stem), infinitive_ending);
    if (infinitive && ll_strmap_get(&ll_ca_state_of(lang)->wrong_verbs, infinitive)) {
        char *form = concat(model, strlen(model), ending);
        ll_reading *r = NULL;
        size_t n = 0;
        if (form && ll_tagger_lookup_exact(&lang->tagger, form, &r, &n) == 0)
            for (size_t i = 0; i < n; i++)
                if (r[i].pos && r[i].pos[0] == 'V') add_reading(out, word, infinitive, r[i].pos);
        ll_readings_free(r, n);
        free(form);
    }
    free(infinitive);
    return out->n > 0;
}

static char *adjust_stem_for_soft_vowel(const char *stem) {
    static const char *const changes[][2] = {{"c", "ç"}, {"qu", "c"}, {"g", "j"}, {"gü", "gu"}, {"gu", "g"}};
    for (size_t i = 0; i < 5; i++)
        if (ends_with(stem, changes[i][0]))
            return concat(stem, strlen(stem) - strlen(changes[i][0]), changes[i][1]);
    return strdup(stem);
}

static int tag_wrong_verb_with(ll_language *lang, const char *word, const char *stem, const char *ending,
                               readings *out) {
    int soft = starts_with(ending, "e") || starts_with(ending, "é") || starts_with(ending, "i") ||
               starts_with(ending, "ï");
    char *adjusted = soft ? adjust_stem_for_soft_vowel(stem) : strdup(stem);
    char *plain = starts_with(ending, "ï") ? concat("i", 1, ending + 2) : strdup(ending);
    if (adjusted && plain && !try_tag(lang, word, adjusted, "ar", "cant", plain, out)) {
        const char *stems[] = {stem, adjusted};
        for (size_t i = 0; i < (strcmp(stem, adjusted) == 0 ? 1u : 2u) && out->n == 0; i++) {
            if (!try_tag(lang, word, stems[i], "ir", "serv", plain, out) && ends_with(stems[i], "g"))
                try_tag(lang, word, stems[i], "uir", "serv", plain, out);
        }
        if (out->n == 0 && !try_tag(lang, word, stem, "èixer", "con", plain, out))
            try_tag(lang, word, stem, "èixer", "desmer", plain, out);
    }
    free(adjusted);
    free(plain);
    return out->n > 0;
}

/* additionalTagsForIncorrectVerbs() */
static void tag_incorrect_verb(ll_language *lang, const char *word, const char *lower, readings *out) {
    if (starts_with(lower, "en")) { /* enriure, enfotre... */
        ll_reading *r = NULL;
        size_t n = 0;
        const char *base = NULL;
        if (ll_tagger_lookup_exact(&lang->tagger, lower + 2, &r, &n) == 0) {
            for (size_t i = 0; i < n; i++)
                if (r[i].pos && r[i].pos[0] == 'V') base = r[i].lemma;
            const char *lemma = !base                         ? NULL
                                : strcmp(base, "fotre") == 0  ? "enfotre"
                                : strcmp(base, "riure") == 0 ? "enriure"
                                                              : NULL;
            for (size_t i = 0; lemma && i < n; i++)
                if (r[i].pos && r[i].pos[0] == 'V') add_reading(out, word, lemma, r[i].pos);
        }
        ll_readings_free(r, n);
        if (out->n > 0) return;
    }
    /* The shortest possible stem, then the longest one. */
    size_t len = strlen(lower), first = 0, last = 0;
    for (size_t i = 1; i < len; i++) {
        if (((unsigned char)lower[i] & 0xC0) == 0x80 || !is_verb_ending(lower + i)) continue;
        if (!first) first = i;
        last = i;
    }
    for (int k = 0; k < 2 && first; k++) {
        size_t split = k ? last : first;
        if (k && last == first) break;
        char *stem = strndup(lower, split);
        int done = stem && tag_wrong_verb_with(lang, word, stem, lower + split, out);
        free(stem);
        if (done) break;
    }
}

static int is_upper_exception(const char *word) {
    return strcmp(word, "ARNAU") == 0 || strcmp(word, "CRISTIAN") == 0 || strcmp(word, "TOMÀS") == 0;
}

/* Everything but the incorrect verbs. */
static int tag_known(ll_language *lang, const char *word, int valencian, readings *r, char **out_lower) {
    ll_tagger *t = &lang->tagger;
    char *normalized = nfc(word);
    char *lower = normalized ? ll_utf8_tolower(normalized) : NULL;
    *out_lower = lower;
    if (!lower) {
        free(normalized);
        return -1;
    }
    int mixed = ll_is_mixed_case_word(normalized);
    add_exact(t, normalized, word, r);
    if (strcmp(normalized, lower) != 0 && !mixed) add_exact(t, lower, word, r);
    if ((r->n == 0 || is_upper_exception(normalized)) && ll_is_all_uppercase(normalized)) {
        char *title = ll_utf8_upper_first(lower);
        if (title) add_exact(t, title, word, r);
        free(title);
    }
    if (r->n == 0 && !mixed) tag_additional(t, word, lower, valencian, r);
    if (r->n == 0 && ll_is_emoji(word)) add_reading(r, word, "_emoji_", "_emoji_");
    filter_valencian(r, valencian);
    free(normalized);
    return 0;
}

static int tag_word(ll_language *lang, const char *word, int valencian, ll_reading **out, size_t *out_n) {
    readings r = {0};
    char *lower = NULL;
    *out = NULL;
    *out_n = 0;
    if (tag_known(lang, word, valencian, &r, &lower) != 0) return -1;
    if (r.n == 0) tag_incorrect_verb(lang, word, lower, &r);
    if (r.n == 0) add_reading(&r, word, NULL, NULL);
    free(lower);
    *out = r.items;
    *out_n = r.n;
    return 0;
}

int ll_catalan_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n) {
    return tag_word(lang, word, ll_catalan_variant(lang)->is_valencian, out, out_n);
}

int ll_catalan_tag_word_general(ll_language *lang, const char *word, ll_reading **out, size_t *out_n) {
    return tag_word(lang, word, 0, out, out_n);
}

int ll_catalan_is_tagged(ll_language *lang, const char *word, int valencian) {
    char *plain = strlen(word) > 3 ? ll_str_replace_all(word, "’", "'") : strdup(word);
    ll_reading *r = NULL;
    size_t n = 0;
    int tagged = 0;
    if (plain && tag_word(lang, plain, valencian, &r, &n) == 0)
        for (size_t i = 0; i < n && !tagged; i++) tagged = r[i].pos && *r[i].pos;
    ll_readings_free(r, n);
    free(plain);
    return tagged;
}

int ll_catalan_mark_incorrect_verbs(ll_language *lang, ll_sentence *s) {
    const ll_strmap *wrong = &ll_ca_state_of(lang)->wrong_verbs;
    for (size_t i = 1; i < s->n_tokens; i++) {
        ll_token *t = &s->tokens[i];
        const char *lemma = t->n_readings ? t->readings[0].lemma : NULL;
        if (!lemma || !t->readings[0].pos || t->readings[0].pos[0] != 'V') continue;
        if (!ll_strmap_get(wrong, lemma) && strcmp(lemma, "enfotre") != 0 && strcmp(lemma, "enriure") != 0) continue;
        readings r = {0};
        char *lower = NULL;
        if (tag_known(lang, t->text, ll_catalan_variant(lang)->is_valencian, &r, &lower) == 0 && r.n == 0)
            ll_token_add_chunk(t, "_incorrect_verb_");
        ll_readings_free(r.items, r.n);
        free(lower);
    }
    return 0;
}

/* ---------------------------------------------- CatalanMultitokenDisambiguator */

/* A token of the sentence, or one of the white space characters between them,
 * which count for the search windows. */
typedef struct {
    ll_token *token; /* NULL for white space */
    const char *text;
    size_t len;
} mt_item;

typedef struct {
    ll_language *lang;
    mt_item *items;
    size_t n;
    char *buf;
} mt_ctx;

static int mt_collect(mt_ctx *c, ll_sentence *s, const char *text) {
    size_t cap = s->n_tokens, bytes = 1;
    for (size_t i = 1; i < s->n_tokens; i++) {
        cap += s->tokens[i].start - s->tokens[i - 1].end;
        bytes += s->tokens[i].start - s->tokens[i - 1].end + strlen(s->tokens[i].text);
    }
    c->items = (mt_item *)calloc(cap, sizeof(*c->items));
    c->buf = (char *)malloc(bytes);
    if (!c->items || !c->buf) return -1;
    c->n = 1; /* SENT_START */
    for (size_t i = 1; i < s->n_tokens; i++) {
        ll_token *t = &s->tokens[i];
        for (size_t p = i > 1 ? s->tokens[i - 1].end : t->start; p < t->start;) {
            uint32_t cp;
            size_t k = ll_utf8_decode(text + p, &cp);
            if (k == 0) break;
            c->items[c->n++] = (mt_item){NULL, text + p, k};
            p += k;
        }
        c->items[c->n++] = (mt_item){t, t->text, strlen(t->text)};
    }
    return 0;
}

static void add_multitoken_reading(ll_token *t, const char *lemma) {
    if (t->n_readings > 0 && !t->readings[t->n_readings - 1].pos) {
        ll_reading *last = &t->readings[--t->n_readings];
        free(last->token);
        free(last->lemma);
    }
    ll_token_add_reading(t, t->text, lemma, "NPCNM00");
}

/* 1 = tagged, -1 = known wrong dictionary entry, 0 = not found */
static int tag_if_known(mt_ctx *c, size_t from, size_t to) {
    if (!c->items[from].token || !c->items[to].token) return 0;
    char *p = c->buf;
    for (size_t i = from; i <= to; i++) {
        memcpy(p, c->items[i].text, c->items[i].len);
        p += c->items[i].len;
    }
    *p = '\0';
    if (strcmp(c->buf, "Santa María") == 0 || strcmp(c->buf, "San Agustin") == 0) return -1;
    if (!*c->buf || ll_speller_is_misspelled(ll_ca_state_of(c->lang)->multitoken, c->buf)) return 0;
    for (size_t i = from; i <= to; i++)
        if (c->items[i].token) add_multitoken_reading(c->items[i].token, c->buf);
    return 1;
}

static int starts_upper(const mt_item *it) {
    uint32_t cp = 0;
    return it->token && ll_utf8_decode(it->text, &cp) && ll_utf8_is_upper(cp);
}

/* Part of a phrase in title case, except for prepositions */
static int in_phrase(const mt_item *it) {
    return !it->token || starts_upper(it) || ll_utf8_len(it->text) < 3;
}

static int is_untagged(const ll_token *t) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *pos = t->readings[i].pos;
        if (pos && *pos && strcmp(pos, "SENT_END") != 0 && strcmp(pos, "PARA_END") != 0) return 0;
    }
    return 1;
}

int ll_catalan_multitoken_disambiguate(ll_language *lang, ll_sentence *s) {
    int needed = 0;
    for (size_t i = 1; i < s->n_tokens && !needed; i++)
        needed = !s->tokens[i].ignore_spelling && is_untagged(&s->tokens[i]);
    if (!needed) return 0;
    mt_ctx c = {.lang = lang};
    int rc = mt_collect(&c, s, s->text - s->start);
    for (size_t i = 1; rc == 0 && i < c.n; i++) {
        const ll_token *t = c.items[i].token;
        if (!t || t->ignore_spelling || !is_untagged(t)) continue;
        size_t from = i, to = i;
        while (from > 1 && in_phrase(&c.items[from - 1])) from--;
        while (from < i && !starts_upper(&c.items[from])) from++;
        while (to < c.n - 1 && in_phrase(&c.items[to + 1])) to++;
        while (to > i && !starts_upper(&c.items[to])) to--;
        int found = from < to ? tag_if_known(&c, from, to) : 0;
        if (found <= 0 && starts_upper(&c.items[i])) {
            to = i + 10 < c.n - 1 ? i + 10 : c.n - 1;
            for (found = 0; to > i && found == 0; to--) found = tag_if_known(&c, i, to);
        }
        if (found <= 0) {
            from = i > 7 ? i - 6 : 1;
            for (found = 0; from < i && found == 0; from++) found = tag_if_known(&c, from, i);
        }
    }
    free(c.items);
    free(c.buf);
    return rc;
}
