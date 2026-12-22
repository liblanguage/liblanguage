#include "lang/pt/portuguese.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Port of PortugueseWordTokenizer. LanguageTool hides separators inside numbers
 * and dates behind private-use characters; here every byte of the working copy
 * has a flag instead. `src` maps working offsets to offsets in the input. */
typedef struct {
    char *s;
    unsigned char *hidden;
    size_t *src;
    size_t len;
} pt_text;

static int is_digit(char c) { return c >= '0' && c <= '9'; }

static int is_ascii_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

/* ([\d])<sep>([\d]) with Java's non-overlapping replaceAll(). */
static void hide_between_digits(pt_text *t, char sep) {
    for (size_t i = 0; i + 2 < t->len;) {
        if (is_digit(t->s[i]) && t->s[i + 1] == sep && !t->hidden[i + 1] && is_digit(t->s[i + 2])) {
            t->hidden[i + 1] = 1;
            i += 3;
        } else {
            i++;
        }
    }
}

/* 'd' digit, any other pattern character literal. */
static int matches_shape(const pt_text *t, size_t i, const char *shape) {
    for (size_t k = 0; shape[k]; k++) {
        if (i + k >= t->len) return 0;
        char c = t->s[i + k];
        if (shape[k] == 'd' ? !is_digit(c) : (c != shape[k] || t->hidden[i + k])) return 0;
    }
    return 1;
}

/* DATE_PATTERN. The replacement only has the groups of the first alternative,
 * so the two year-first alternatives collapse into two hidden dots. */
static void hide_dates(pt_text *t) {
    size_t o = 0;
    for (size_t i = 0; i < t->len;) {
        if (matches_shape(t, i, "dd.dd.dddd")) {
            for (size_t k = 0; k < 10; k++, o++, i++) {
                t->s[o] = t->s[i];
                t->hidden[o] = t->s[o] == '.';
                t->src[o] = t->src[i];
            }
        } else if (matches_shape(t, i, "dddd.dd.dd") || matches_shape(t, i, "dddd-dd-dd")) {
            size_t from = t->src[i], mid = t->src[i + 5];
            i += 10;
            for (int k = 0; k < 2; k++, o++) {
                t->s[o] = '.';
                t->hidden[o] = 1;
                t->src[o] = k ? mid : from;
            }
        } else {
            t->s[o] = t->s[i];
            t->hidden[o] = t->hidden[i];
            t->src[o++] = t->src[i++];
        }
    }
    t->src[o] = t->src[t->len];
    t->s[o] = '\0';
    t->len = o;
}

/* ([\d])\.([aoªºᵃᵒ][sˢ]?) */
static void hide_ordinal_dots(pt_text *t) {
    for (size_t i = 0; i + 2 < t->len;) {
        uint32_t cp = 0;
        size_t n = 0;
        if (is_digit(t->s[i]) && t->s[i + 1] == '.' && !t->hidden[i + 1])
            n = ll_utf8_decode(t->s + i + 2, &cp);
        if (n && (cp == 'a' || cp == 'A' || cp == 'o' || cp == 'O' || cp == 0xAA || cp == 0xBA ||
                  cp == 0x1D43 || cp == 0x1D52)) {
            t->hidden[i + 1] = 1;
            i += 2 + n;
            n = ll_utf8_decode(t->s + i, &cp);
            if (n && (cp == 's' || cp == 'S' || cp == 0x2E2)) i += n;
        } else {
            i++;
        }
    }
}

/* (?<=^|[\s(])\d{1,3}( \d{3})+(?:[hidden comma/dot]\d+)?(?=\D|$) */
static void hide_number_spaces(pt_text *t) {
    const char *s = t->s;
    for (size_t i = 0; i < t->len;) {
        if (!is_digit(s[i]) || (i > 0 && !is_ascii_space(s[i - 1]) && s[i - 1] != '(')) {
            i++;
            continue;
        }
        size_t p = i;
        while (p < t->len && p - i < 3 && is_digit(s[p])) p++;
        size_t groups = 0;
        while (s[p] == ' ' && is_digit(s[p + 1]) && is_digit(s[p + 2]) && is_digit(s[p + 3])) {
            p += 4;
            groups++;
        }
        if (groups > 0 && is_digit(s[p])) { /* the last group belongs to a longer number */
            p -= 4;
            groups--;
        }
        if (groups == 0) {
            i++;
            continue;
        }
        if (t->hidden[p] && (s[p] == ',' || s[p] == '.') && is_digit(s[p + 1]))
            for (p++; is_digit(s[p]);) p++;
        for (; i < p; i++)
            if (s[i] == ' ') t->hidden[i] = 1;
    }
}

static int is_word_char(uint32_t cp) {
    return cp == 0xB0 || cp == '^' || cp == '-' || cp == '_' || cp == 1 || (cp >= '0' && cp <= '9') ||
           (cp >= 0x300 && cp <= 0x36F) || cp == 0xA8 || (cp >= 0x2070 && cp <= 0x209F) ||
           ll_utf8_is_letter(cp);
}

static int is_left_edge(uint32_t cp) {
    return cp == 0x2212 || cp == '@' || cp == 0x20AC || cp == 0xA3 || cp == '$' || cp == 0xA2 ||
           cp == 0xA5 || cp == 0xA4;
}

static int is_right_edge(uint32_t cp) {
    return cp == 0x20AC || cp == 0xA3 || cp == '$' || cp == '%' || cp == 0x2030 || cp == 0x2031;
}

/* WordTokenizer.CURRENCY_SYMBOLS: [A-Z]*[symbol]; returns its byte length. */
static size_t currency_symbol(const char *s) {
    static const char *const symbols[] = {
        "฿", "₿", "₵", "¢", "₡", "$", "₫", "֏", "€", "ƒ", "₲", "₴", "₭", "₾", "₺", "₼", "₦",
        "₱", "£", "៛", "₽", "₹", "₪", "৳", "₸", "₮", "₩", "¥", "¤"
    };
    size_t i = 0;
    while (s[i] >= 'A' && s[i] <= 'Z') i++;
    for (size_t k = 0; k < sizeof(symbols) / sizeof(symbols[0]); k++) {
        size_t l = strlen(symbols[k]);
        if (strncmp(s + i, symbols[k], l) == 0) return i + l;
    }
    return 0;
}

/* WordTokenizer.CURRENCY_VALUE: \d+(?:[.,]\d+)* */
static size_t currency_value(const char *s) {
    size_t i = 0;
    while (is_digit(s[i])) i++;
    if (i == 0) return 0;
    while ((s[i] == '.' || s[i] == ',') && is_digit(s[i + 1]))
        for (i++; is_digit(s[i]);) i++;
    return i;
}

/* Byte offset where a currency expression is split, or 0. */
static size_t currency_split(const char *s) {
    size_t a = currency_symbol(s);
    size_t b = a ? currency_value(s + a) : 0;
    if (b && !s[a + b]) return a;
    a = currency_value(s);
    b = a ? currency_symbol(s + a) : 0;
    return b && !s[a + b] ? a : 0;
}

static int keeps_hyphens(ll_language *lang, const char *word) {
    static const char *const exceptions[] = {
        "mers-cov", "mcgraw-hill", "sars-cov-2", "sars-cov", "ph-metre", "ph-metres", "anti-ivg",
        "anti-uv", "anti-vih"
    };
    if (ll_portuguese_is_tagged(lang, word)) return 1;
    for (size_t i = 0; i < sizeof(exceptions) / sizeof(exceptions[0]); i++)
        if (strcasecmp(word, exceptions[i]) == 0) return 1;
    char *lower = ll_utf8_tolower(word);
    int keep = lower && strcmp(lower, "al-qaïda") == 0;
    free(lower);
    return keep;
}

static int push(ll_raw_token_vec *out, const pt_text *t, size_t from, size_t to) {
    return ll_raw_push_n(out, t->s + from, to - from, t->src[from], t->src[to]);
}

/* wordsToAdd() */
static int push_word(ll_language *lang, ll_raw_token_vec *out, const pt_text *t, size_t from, size_t to) {
    char *word = strndup(t->s + from, to - from);
    if (!word) return -1;
    int rc = 0;
    size_t split = currency_split(word);
    if (split) {
        rc = push(out, t, from, from + split);
        if (rc == 0) rc = push(out, t, from + split, to);
    } else if (!strchr(word, '-') || keeps_hyphens(lang, word)) {
        rc = push(out, t, from, to);
    } else {
        for (size_t i = from; i < to && rc == 0;) {
            size_t e = i;
            while (e < to && t->s[e] != '-') e++;
            if (e == i) e++;
            rc = push(out, t, i, e);
            i = e;
        }
    }
    free(word);
    return rc;
}

/* End of the word token starting at i, or i if there is none:
 * [left edge]?[word char]+[right edge]? */
static size_t word_end(const pt_text *t, size_t i) {
    uint32_t cp = 0;
    size_t p = i, n = ll_utf8_decode(t->s + p, &cp);
    if (!t->hidden[p] && !is_word_char(cp) && is_left_edge(cp)) p += n;
    size_t words = p;
    while (p < t->len) {
        n = ll_utf8_decode(t->s + p, &cp);
        if (n == 0 || (!t->hidden[p] && !is_word_char(cp))) break;
        p += n;
    }
    if (p == words) return i;
    if (p < t->len && is_right_edge(cp)) p += n;
    return p;
}

int ll_portuguese_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out) {
    memset(out, 0, sizeof(*out));
    pt_text t;
    t.len = strlen(text);
    t.s = strdup(text);
    t.hidden = (unsigned char *)calloc(t.len + 1, 1);
    t.src = (size_t *)malloc((t.len + 1) * sizeof(size_t));
    int rc = -1;
    if (!t.s || !t.hidden || !t.src) goto done;
    for (size_t i = 0; i <= t.len; i++) t.src[i] = i;

    hide_between_digits(&t, ',');
    const char *dot = strchr(t.s, '.');
    if (dot && dot[1]) {
        hide_dates(&t);
        hide_between_digits(&t, '.');
        hide_ordinal_dots(&t);
    }
    hide_number_spaces(&t);
    hide_between_digits(&t, ':');

    for (size_t i = 0; i < t.len;) {
        uint32_t cp = 0;
        size_t n = ll_utf8_decode(t.s + i, &cp);
        if (n == 0) break;
        size_t end = word_end(&t, i);
        if (end > i) {
            if (push_word(lang, out, &t, i, end) != 0) goto done;
            i = end;
            continue;
        }
        if (cp >= 0xFE00 && cp <= 0xFE0F && out->n > 0 && out->items[out->n - 1].end == t.src[i]) {
            ll_raw_token *prev = &out->items[out->n - 1];
            size_t l = strlen(prev->text);
            char *joined = (char *)realloc(prev->text, l + n + 1);
            if (!joined) goto done;
            memcpy(joined + l, t.s + i, n);
            joined[l + n] = '\0';
            prev->text = joined;
            prev->end = t.src[i + n];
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

/* PortugueseTagger tags and keeps ’ as ' in tokens longer than one character. */
int ll_portuguese_prepare_token(ll_language *lang, const char *word, const char *prev,
                                const char *next, char **out_lookup, int *out_typo_apostrophe) {
    (void)lang;
    (void)prev;
    (void)next;
    *out_lookup = NULL;
    *out_typo_apostrophe = 0;
    if (!word || !strstr(word, "\xE2\x80\x99") || ll_utf8_len(word) < 2) return 0;
    char *copy = strdup(word);
    if (!copy) return -1;
    char *o = copy;
    for (const char *p = word; *p;) {
        if (strncmp(p, "\xE2\x80\x99", 3) == 0) {
            *o++ = '\'';
            p += 3;
        } else {
            *o++ = *p++;
        }
    }
    *o = '\0';
    *out_lookup = copy;
    *out_typo_apostrophe = 1;
    return 0;
}
