#include "lang/ca/catalan.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Port of CatalanWordTokenizer. LanguageTool hides separators inside numbers and
 * words behind placeholders like "xxCA_APOS_RECTExx"; here every byte of the
 * working copy has a flag instead. `src` maps working offsets to the input. */
typedef struct {
    char *s;
    unsigned char *hidden;
    size_t *src;
    size_t len;
} ca_text;

static int is_digit(char c) { return c >= '0' && c <= '9'; }

static int is_letter_at(const char *s, size_t *n) {
    uint32_t cp = 0;
    *n = ll_utf8_decode(s, &cp);
    return *n && ll_utf8_is_letter(cp);
}

static void put(ca_text *t, const char *s, size_t n, size_t src) {
    for (size_t i = 0; i < n; i++, t->len++) {
        t->s[t->len] = s[i];
        t->src[t->len] = src;
    }
}

/* Copies the text with the usual hyphens and apostrophes. */
static int copy_text(ca_text *t, const char *text) {
    size_t n = strlen(text);
    size_t cap = n + n / 2 + 2; /* U+02BC grows from two bytes to three */
    memset(t, 0, sizeof(*t));
    t->s = (char *)malloc(cap);
    t->hidden = (unsigned char *)calloc(cap, 1);
    t->src = (size_t *)malloc(cap * sizeof(size_t));
    if (!t->s || !t->hidden || !t->src) return -1;
    for (size_t i = 0; i < n;) {
        if (strncmp(text + i, "\xE2\x80\x90", 3) == 0 || strncmp(text + i, "\xE2\x80\x91", 3) == 0) {
            put(t, "-", 1, i);
            i += 3;
        } else if (strncmp(text + i, "\xCA\xBC", 2) == 0) {
            put(t, "’", 3, i);
            i += 2;
        } else {
            put(t, text + i, 1, i);
            i++;
        }
    }
    t->s[t->len] = '\0';
    t->src[t->len] = n;
    return 0;
}

static size_t vowel(const char *s, int upper_only, int lower_only) {
    static const char *const lower[] = {"a", "e", "i", "o", "u", "à", "è", "é", "í", "ó", "ò", "ú", "ï", "ü"};
    static const char *const upper[] = {"A", "E", "I", "O", "U", "À", "È", "É", "Í", "Ò", "Ó", "Ú", "Ï", "Ü"};
    for (size_t i = 0; i < sizeof(lower) / sizeof(lower[0]); i++) {
        if (!upper_only && strncmp(s, lower[i], strlen(lower[i])) == 0) return strlen(lower[i]);
        if (!lower_only && strncmp(s, upper[i], strlen(upper[i])) == 0) return strlen(upper[i]);
    }
    return 0;
}

/* The sign written instead of the middle dot: . • ⋅ ∙ U+F0D7 */
static size_t wrong_dot(const char *s) {
    static const char *const dots[] = {".", "\xE2\x80\xA2", "\xE2\x8B\x85", "\xE2\x88\x99", "\xEF\x83\x97"};
    for (size_t i = 0; i < sizeof(dots) / sizeof(dots[0]); i++)
        if (strncmp(s, dots[i], strlen(dots[i])) == 0) return strlen(dots[i]);
    return 0;
}

/* ELA_GEMINADA and ELA_GEMINADA_UPPERCASE: the dot becomes a hidden ".". */
static void join_ela_geminada(ca_text *t, int upper) {
    char l = upper ? 'L' : 'l';
    size_t o = 0;
    for (size_t i = 0; i < t->len;) {
        size_t a = vowel(t->s + i, upper, 0), dot = 0, b = 0;
        if (a && t->s[i + a] == l) dot = wrong_dot(t->s + i + a + 1);
        if (dot && t->s[i + a + 1 + dot] == l) b = vowel(t->s + i + a + dot + 2, upper, !upper);
        size_t keep = b ? a + 1 : 1;
        for (size_t k = 0; k < keep; k++, i++, o++) {
            t->s[o] = t->s[i];
            t->hidden[o] = t->hidden[i];
            t->src[o] = t->src[i];
        }
        if (!b) continue;
        t->s[o] = '.';
        t->hidden[o] = 1;
        t->src[o++] = t->src[i];
        i += dot;
        for (size_t k = 0; k < 1 + b; k++, i++, o++) {
            t->s[o] = t->s[i];
            t->hidden[o] = t->hidden[i];
            t->src[o] = t->src[i];
        }
    }
    t->src[o] = t->src[t->len];
    t->s[o] = '\0';
    t->len = o;
}

/* ([\p{L}])<apostrophe>([\p{L}"‘“«]) */
static void hide_apostrophes(ca_text *t, const char *apostrophe) {
    size_t al = strlen(apostrophe);
    for (size_t i = 0; i < t->len;) {
        size_t n = 0, m = 0;
        int letter = is_letter_at(t->s + i, &n);
        if (n == 0) break;
        const char *p = t->s + i + n;
        if (letter && strncmp(p, apostrophe, al) == 0) {
            const char *q = p + al;
            if (is_letter_at(q, &m) || *q == '"' || strncmp(q, "‘", 3) == 0 || strncmp(q, "“", 3) == 0 ||
                strncmp(q, "«", 2) == 0) {
                memset(t->hidden + i + n, 1, al);
                i += n + al + (m ? m : 1);
                continue;
            }
        }
        i += n;
    }
}

/* ([dlDL])<apostrophe>(\d[\d\s\.,]?) */
static void hide_apostrophes_before_digits(ca_text *t, const char *apostrophe) {
    size_t al = strlen(apostrophe);
    for (size_t i = 0; i + al + 1 < t->len; i++)
        if (strchr("dlDL", t->s[i]) && strncmp(t->s + i + 1, apostrophe, al) == 0 && is_digit(t->s[i + 1 + al]))
            memset(t->hidden + i + 1, 1, al);
}

/* ([\d])<sep>([\d]) with Java's non-overlapping replaceAll(). */
static void hide_between_digits(ca_text *t, char sep) {
    for (size_t i = 0; i + 2 < t->len;) {
        if (is_digit(t->s[i]) && t->s[i + 1] == sep && !t->hidden[i + 1] && is_digit(t->s[i + 2])) {
            t->hidden[i + 1] = 1;
            i += 3;
        } else {
            i++;
        }
    }
}

/* A space followed by three digits that is not hidden and does not follow four digits. */
static int digit_group(const ca_text *t, size_t i) {
    const char *s = t->s + i;
    return s[0] == ' ' && !t->hidden[i] && is_digit(s[1]) && is_digit(s[2]) && is_digit(s[3]) &&
           !(i >= 4 && is_digit(s[-1]) && is_digit(s[-2]) && is_digit(s[-3]) && is_digit(s[-4]));
}

/* SPACE_DIGITS0, SPACE_DIGITS2 and SPACE_DIGITS */
static void hide_number_spaces(ca_text *t) {
    for (int groups = 2; groups >= 1; groups--) {
        for (size_t i = 0; i < t->len;) {
            if (is_digit(t->s[i]) && digit_group(t, i + 1) && (groups == 1 || digit_group(t, i + 5))) {
                for (int g = 0; g < groups; g++) t->hidden[i + 1 + 4 * (size_t)g] = 1;
                i += 1 + 4 * (size_t)groups;
            } else {
                i++;
            }
        }
    }
}

static int is_word_char(uint32_t cp) {
    switch (cp) {
        case 0xA7: case 0xA9: case '@': case 0x20AC: case 0xA3: case '$': case '_': case 0xB7: case '-':
        case 0xA8: case 0xB0: case '%': case 0x2030: case 0x2031: case '&': case 0xFFFD: case 0xAD: case 0xAC:
            return 1;
        default:
            break;
    }
    return (cp >= '0' && cp <= '9') || (cp >= 0x300 && cp <= 0x36F) || (cp >= 0x2070 && cp <= 0x209F) ||
           ll_utf8_is_letter(cp);
}

static int push(ll_raw_token_vec *out, const ca_text *t, size_t from, size_t to) {
    return ll_raw_push_n(out, t->s + from, to - from, t->src[from], t->src[to]);
}

static int starts_with_nocase(const char *s, size_t n, const char *word) {
    return strlen(word) == n && strncasecmp(s, word, n) == 0;
}

static int keeps_hyphens(ll_language *lang, const char *s, size_t n) {
    static const char *const exceptions[] = {"mers-cov", "mcgraw-hill", "sars-cov-2",
                                             "sars-cov", "ph-metre",    "ph-metres"};
    char *word = strndup(s, n);
    char *plain = word ? ll_str_replace_all(word, "\xC2\xAD", "") : NULL;
    char *geminada = plain ? ll_str_replace_all(plain, "l-l", "l·l") : NULL;
    int keep = plain && ll_catalan_is_tagged(lang, plain, 0);
    for (size_t i = 0; i < sizeof(exceptions) / sizeof(exceptions[0]) && !keep; i++)
        keep = starts_with_nocase(s, n, exceptions[i]);
    if (!keep && geminada && strcmp(geminada, plain) != 0) keep = ll_catalan_is_tagged(lang, geminada, 0);
    free(word);
    free(plain);
    free(geminada);
    return keep;
}

static size_t final_apostrophe(const char *s, size_t n) {
    if (n >= 1 && s[n - 1] == '\'') return 1;
    return n >= 3 && memcmp(s + n - 3, "’", 3) == 0 ? 3 : 0;
}

/* wordsToAdd() */
static int push_word(ll_language *lang, ll_raw_token_vec *out, const ca_text *t, size_t from, size_t to) {
    const char *s = t->s + from;
    size_t n = to - from;
    if (n == 0) return 0;
    size_t apostrophe = final_apostrophe(s, n);
    if ((!memchr(s, '-', n) && !apostrophe) || keeps_hyphens(lang, s, n)) return push(out, t, from, to);
    if (apostrophe && n > apostrophe) {
        if (push_word(lang, out, t, from, to - apostrophe) != 0) return -1;
        return push(out, t, to - apostrophe, to);
    }
    const ll_regex *re = ll_ca_re(lang, CA_RE_HYPHEN_L);
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re->code, NULL);
    if (!md) return -1;
    int rc = 0;
    if (pcre2_match(re->code, (PCRE2_SPTR)s, n, 0, 0, md, NULL) > 0) {
        const PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
        for (int g = 1; g <= 4 && rc == 0; g++) rc = push_word(lang, out, t, from + ov[2 * g], from + ov[2 * g + 1]);
    } else {
        for (size_t i = from; i < to && rc == 0;) {
            size_t e = i;
            while (e < to && t->s[e] != '-') e++;
            if (e == i) e++;
            rc = push(out, t, i, e);
            i = e;
        }
    }
    pcre2_match_data_free(md);
    return rc;
}

/* al, als, del, dels, pel, pels, cal (!) and can: byte length of the first part. */
static size_t contraction(const char *s, size_t n) {
    static const char *const words[] = {"al", "als", "del", "dels", "pel", "pels", "can"};
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++)
        if (starts_with_nocase(s, n, words[i])) return i < 2 ? 1 : 2;
    return 0;
}

/* Splits the pronouns and articles joined to a word. */
static int push_parts(ll_language *lang, ll_raw_token_vec *out, const ca_text *t, size_t from, size_t to) {
    static const char *const adverbs[] = {"qui-sap-lo", "qui-sap-la", "qui-sap-los", "qui-sap-les"};
    static const ll_ca_regex_id patterns[] = {CA_RE_THREE_PRONOUNS_APOS, CA_RE_THREE_PRONOUNS, CA_RE_TWO_PRONOUNS_APOS,
                                              CA_RE_TWO_PRONOUNS,        CA_RE_ONE_PRONOUN_APOS, CA_RE_ONE_PRONOUN,
                                              CA_RE_APOSTROPHE_ANY};
    const char *s = t->s + from;
    size_t n = to - from, split = contraction(s, n);
    if (split) return push(out, t, from, from + split) || push(out, t, from + split, to) ? -1 : 0;
    if (!memchr(s, '-', n) && !memchr(s, '\'', n) && !memmem(s, n, "’", 3)) return push(out, t, from, to);
    int rc = 0, found = 0;
    for (int i = -1; i < 7 && !found && rc == 0; i++) {
        const ll_regex *re = ll_ca_re(lang, i < 0 ? CA_RE_APOSTROPHE_WORD : patterns[i]);
        pcre2_match_data *md = pcre2_match_data_create_from_pattern(re->code, NULL);
        if (!md) return -1;
        int groups = pcre2_match(re->code, (PCRE2_SPTR)s, n, 0, 0, md, NULL);
        const PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
        found = groups > 0;
        for (int g = 1; g < groups && rc == 0; g++) rc = push_word(lang, out, t, from + ov[2 * g], from + ov[2 * g + 1]);
        pcre2_match_data_free(md);
        if (i >= 0 || found) continue;
        /* Exceptions to verb + pronoun */
        for (size_t k = 0; k < 4 && !found; k++)
            if ((found = starts_with_nocase(s, n, adverbs[k]))) rc = push_word(lang, out, t, from, to);
        if (!found && (found = starts_with_nocase(s, n, "Castella-la")))
            rc = push(out, t, from, from + 8) || push(out, t, from + 8, from + 9) || push(out, t, from + 9, to) ? -1 : 0;
    }
    return found || rc != 0 ? rc : push_word(lang, out, t, from, to);
}

static int append_to_last(ll_raw_token_vec *out, const char *s, size_t n, size_t end) {
    ll_raw_token *prev = &out->items[out->n - 1];
    size_t l = strlen(prev->text);
    char *joined = (char *)realloc(prev->text, l + n + 1);
    if (!joined) return -1;
    memcpy(joined + l, s, n);
    joined[l + n] = '\0';
    prev->text = joined;
    prev->end = end;
    return 0;
}

int ll_catalan_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out) {
    memset(out, 0, sizeof(*out));
    ca_text t;
    int rc = -1;
    if (copy_text(&t, text) != 0) goto done;
    join_ela_geminada(&t, 0);
    join_ela_geminada(&t, 1);
    hide_apostrophes(&t, "'");
    hide_apostrophes_before_digits(&t, "'");
    hide_apostrophes(&t, "’");
    hide_apostrophes_before_digits(&t, "’");
    hide_between_digits(&t, '.');
    hide_between_digits(&t, ',');
    hide_number_spaces(&t);

    for (size_t i = 0; i < t.len;) {
        uint32_t cp = 0;
        size_t n = ll_utf8_decode(t.s + i, &cp), end = i;
        if (n == 0) break;
        while (end < t.len) {
            uint32_t c = 0;
            size_t k = ll_utf8_decode(t.s + end, &c);
            if (k == 0 || (!t.hidden[end] && !is_word_char(c))) break;
            end += k;
        }
        if (end > i) {
            size_t from = i, to = end;
            while (to - from > 1 && t.s[from] == '-') {
                if (push(out, &t, from, from + 1) != 0) goto done;
                from++;
            }
            while (to - from > 1 && t.s[to - 1] == '-') to--;
            if (push_parts(lang, out, &t, from, to) != 0) goto done;
            for (; to < end; to++)
                if (push(out, &t, to, to + 1) != 0) goto done;
            i = end;
            continue;
        }
        if (cp >= 0xFE00 && cp <= 0xFE0F && out->n > 0 && out->items[out->n - 1].end == t.src[i]) {
            if (append_to_last(out, t.s + i, n, t.src[i + n]) != 0) goto done;
        } else if (!ll_utf8_is_space(cp)) {
            if (push(out, &t, i, i + n) != 0) goto done;
        }
        i += n;
    }
    ll_join_emails_and_urls(out);
    rc = 0;
done:
    free(t.s);
    free(t.hidden);
    free(t.src);
    if (rc != 0) ll_raw_token_vec_free(out);
    return rc;
}

/* CatalanTagger tags and keeps ’ as ' in tokens longer than one character. */
int ll_catalan_prepare_token(ll_language *lang, const char *word, const char *prev, const char *next,
                             char **out_lookup, int *out_typo_apostrophe) {
    (void)lang;
    (void)prev;
    (void)next;
    *out_lookup = NULL;
    *out_typo_apostrophe = 0;
    if (!word || strlen(word) <= 3 || !strstr(word, "’")) return 0;
    *out_lookup = ll_str_replace_all(word, "’", "'");
    if (!*out_lookup) return -1;
    *out_typo_apostrophe = 1;
    return 0;
}
