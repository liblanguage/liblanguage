#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* EnglishSynthesizer special behaviour: +DT / +INDT article tags and the
 * exception list from EnglishSynthesizer.isException. */

typedef struct {
    ll_strmap det_a;
    ll_strmap det_an;
} en_synth_data;

static char *path_join2(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static void load_det_file(const char *path, ll_strmap *map) {
    char *content = NULL;
    char dummy[128];
    if (ll_read_file(path, &content, NULL, dummy, sizeof(dummy)) != 0) return;
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == '\n')) line[--l] = '\0';
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        size_t pl = strlen(p);
        while (pl > 0 && isspace((unsigned char)p[pl - 1])) p[--pl] = '\0';
        if (!*p || *p == '#') continue;
        if (*p == '*') {
            ll_strmap_put(map, p + 1, (void *)1, NULL);
        } else {
            char *lo = ll_utf8_tolower(p);
            if (lo) {
                ll_strmap_put(map, lo, (void *)1, NULL);
                free(lo);
            }
        }
    }
    free(content);
}

static int map_has(const ll_strmap *m, const char *key) {
    return ll_strmap_get(m, key) != NULL;
}

static char *lowercase_first_if_capitalized(const char *s) {
    if (!s) return strdup("");
    if (ll_is_capitalized_word(s)) return ll_utf8_lower_first(s);
    return strdup(s);
}

static int starts_with_ci(const char *s, const char *prefix) {
    size_t pl = strlen(prefix);
    if (strlen(s) < pl) return 0;
    for (size_t i = 0; i < pl; i++) {
        char a = s[i];
        char b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

/* regex ^(unidentif|uni[mn])[a-z]+$ case-insensitive */
static int matches_an_prefix(const char *s) {
    const char *p = s;
    if (starts_with_ci(p, "unidentif")) p += 9;
    else if (starts_with_ci(p, "unim") || starts_with_ci(p, "unin")) p += 4;
    else return 0;
    if (!*p) return 0;
    for (; *p; p++) {
        char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return 0;
    }
    return 1;
}

/* regex ^(eu|one|uni|u[rst][aeiou])[a-z]*$ case-insensitive */
static int matches_an_exception_prefix(const char *s) {
    const char *p = s;
    if (starts_with_ci(p, "eu")) p += 2;
    else if (starts_with_ci(p, "one")) p += 3;
    else if (starts_with_ci(p, "uni")) p += 3;
    else if (p[0] == 'u' || p[0] == 'U') {
        char c1 = p[1];
        if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 - 'A' + 'a');
        char c2 = p[2];
        if (c2 >= 'A' && c2 <= 'Z') c2 = (char)(c2 - 'A' + 'a');
        int ok1 = (c1 == 'r' || c1 == 's' || c1 == 't');
        int ok2 = (c2 == 'a' || c2 == 'e' || c2 == 'i' || c2 == 'o' || c2 == 'u');
        if (ok1 && ok2) p += 3;
        else return 0;
    } else {
        return 0;
    }
    for (; *p; p++) {
        char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return 0;
    }
    return 1;
}

static char *cleanup_word(const char *s) {
    size_t len = strlen(s);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        uint32_t cp;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        int keep = cp == 0x03B1 /* α */ || cp == ';' || cp == ':' || cp == ',' || cp == '.' || cp == '\'' ||
                   (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') || (cp >= '0' && cp <= '9');
        if (keep) {
            memcpy(out + o, s + i, k);
            o += k;
        }
        i += k;
    }
    out[o] = '\0';
    return out;
}

static int is_vowel(char c) {
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u';
}

/* 1 = A, 2 = AN, 3 = A_OR_AN, 0 = UNKNOWN */
static int correct_determiner(const ll_synth_dict *synth, const char *orig_word) {
    en_synth_data *d = (en_synth_data *)synth->special_data;
    if (!d) return 0;
    char *word = strdup(orig_word ? orig_word : "");
    if (!word) return 0;
    /* dashQuotePattern.split(word) on [-'] */
    char *first = word;
    for (char *p = word; *p; p++) {
        if (*p == '-' || *p == '\'') {
            *p = '\0';
            break;
        }
    }
    char *use_word;
    char *cleaned = NULL;
    if (first && strcasecmp(first, "a") != 0) use_word = first;
    else use_word = word;
    /* suggestAorAn constructs a token without whitespace before; clean unless word is "-" */
    if (strcmp(use_word, "-") != 0) {
        cleaned = cleanup_word(use_word);
        if (!cleaned) { free(word); return 0; }
        use_word = cleaned;
    }
    if (!*use_word) {
        free(cleaned);
        free(word);
        return 0;
    }
    int determiner = 0;
    char *lo = ll_utf8_tolower(use_word);
    int req_a = map_has(&d->det_a, use_word) || (lo && map_has(&d->det_a, lo));
    int req_an = map_has(&d->det_an, use_word) || (lo && map_has(&d->det_an, lo));
    free(lo);
    if (req_a) determiner = 1;
    if (req_an) {
        if (determiner == 1) determiner = 3;
        else determiner = 2;
    }
    if (determiner == 0) {
        uint32_t first_cp = 0;
        ll_utf8_decode(use_word, &first_cp);
        if (ll_is_all_uppercase(use_word) || ll_is_mixed_case_word(use_word)) {
            determiner = 0;
        } else if (matches_an_prefix(use_word)) {
            determiner = 2;
        } else if (first_cp < 128 && is_vowel((char)first_cp) && !matches_an_exception_prefix(use_word)) {
            determiner = 2;
        } else {
            determiner = 1;
        }
    }
    free(cleaned);
    free(word);
    return determiner;
}

/* Exact port of AvsAnRule.getCorrectDeterminerFor (LanguageTool 6.8):
 * returns 0 = UNKNOWN, 1 = A, 2 = AN, 3 = A_OR_AN. */
static int avsan_cleanup_keep(uint32_t cp) {
    return cp == 0x03B1 /* α */ || cp == ';' || cp == ':' || cp == ',' || cp == '.' ||
           cp == '\'' || cp == '`' ||
           (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') || (cp >= '0' && cp <= '9');
}

int ll_english_avsan_determiner(const ll_synth_dict *synth, const char *orig_word,
                                int whitespace_before) {
    en_synth_data *d = synth ? (en_synth_data *)synth->special_data : NULL;
    if (!d) return 0;
    char *word = strdup(orig_word ? orig_word : "");
    if (!word) return 0;
    /* dashQuotePattern.split(word) on [-']: use first part unless it is "a" */
    char *first = word;
    for (char *p = word; *p; p++) {
        if (*p == '-' || *p == '\'') {
            *p = '\0';
            break;
        }
    }
    if (first && strcasecmp(first, "a") != 0) {
        /* first part replaces word */
        char *nw = strdup(first);
        if (!nw) { free(word); return 0; }
        free(word);
        word = nw;
    }
    /* cleanupPattern unless word is "-" (whitespaceBefore always triggers cleanup) */
    if (whitespace_before || strcmp(word, "-") != 0) {
        size_t len = strlen(word);
        char *out = (char *)malloc(len + 1);
        if (!out) { free(word); return 0; }
        size_t o = 0;
        for (size_t i = 0; i < len;) {
            uint32_t cp;
            size_t k = ll_utf8_decode(word + i, &cp);
            if (k == 0) break;
            if (avsan_cleanup_keep(cp)) {
                memcpy(out + o, word + i, k);
                o += k;
            }
            i += k;
        }
        out[o] = '\0';
        free(word);
        word = out;
        if (!*word) {
            free(word);
            return 0;
        }
    }
    int det = 0;
    char *lo = ll_utf8_tolower(word);
    int req_a = map_has(&d->det_a, word) || (lo && map_has(&d->det_a, lo));
    int req_an = map_has(&d->det_an, word) || (lo && map_has(&d->det_an, lo));
    free(lo);
    if (req_a) det = 1;
    if (req_an) det = (det == 1) ? 3 : 2;
    if (det == 0) {
        uint32_t first_cp = 0;
        size_t k = ll_utf8_decode(word, &first_cp);
        if (k == 0) {
            det = 0;
        } else if (ll_is_all_uppercase(word) || ll_is_mixed_case_word(word)) {
            det = 0;
        } else if (first_cp < 128 && is_vowel((char)first_cp)) {
            det = 2;
        } else {
            det = 1;
        }
    }
    free(word);
    return det;
}

static char *suggest_a_or_an(const ll_synth_dict *synth, const char *word) {
    int det = correct_determiner(synth, word);
    char *lower = lowercase_first_if_capitalized(word);
    if (!lower) lower = strdup(word ? word : "");
    char *res;
    if (det == 1 || det == 3) {
        size_t l = strlen(lower) + 3;
        res = (char *)malloc(l);
        if (res) snprintf(res, l, "a %s", lower);
    } else if (det == 2) {
        size_t l = strlen(lower) + 4;
        res = (char *)malloc(l);
        if (res) snprintf(res, l, "an %s", lower);
    } else {
        res = strdup(word ? word : "");
    }
    free(lower);
    return res;
}

static char *det_prefix_for_lemma(const ll_synth_dict *synth, const char *lemma) {
    char *a = suggest_a_or_an(synth, lemma);
    if (!a) return strdup("");
    char *sp = strchr(a, ' ');
    if (!sp) { free(a); return strdup(""); }
    size_t l = (size_t)(sp - a) + 1;
    char *res = strndup(a, l);
    free(a);
    return res;
}

static int tag_ends_with(const char *tag, const char *suffix) {
    size_t tl = strlen(tag), sl = strlen(suffix);
    return tl >= sl && strcmp(tag + tl - sl, suffix) == 0;
}

static char *strip_synth_suffix(const char *tag, const char *suffix) {
    size_t tl = strlen(tag), sl = strlen(suffix);
    size_t end = tl - sl;
    if (end > 0 && tag[end - 1] == '\\') end--;
    return strndup(tag, end);
}

static void lookup_regex_prefixed(const ll_synth_dict *synth, const char *lemma, const char *tag_re,
                                  const char *prefix, ll_strvec *out) {
    size_t rl = strlen(tag_re);
    char *wrapped = (char *)malloc(rl + 16);
    if (!wrapped) return;
    sprintf(wrapped, "\\A(?:%s)\\z", tag_re);
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)wrapped, PCRE2_ZERO_TERMINATED,
                                     PCRE2_UTF | PCRE2_UCP, &errcode, &erroff, NULL);
    free(wrapped);
    if (!code) return;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
    for (size_t t = 0; t < synth->n_tags; t++) {
        const char *tag = synth->tags[t];
        if (!md || pcre2_match(code, (PCRE2_SPTR)tag, strlen(tag), 0, 0, md, NULL) >= 0) {
            ll_strvec forms = {0};
            ll_synth_lookup(synth, lemma, tag, &forms);
            for (size_t i = 0; i < forms.n; i++) {
                size_t need = strlen(prefix) + strlen(forms.items[i]) + 1;
                char *s = (char *)malloc(need);
                if (s) {
                    snprintf(s, need, "%s%s", prefix, forms.items[i]);
                    ll_strvec_push_owned(out, s);
                }
            }
            ll_strvec_free(&forms);
        }
    }
    if (md) pcre2_match_data_free(md);
    pcre2_code_free(code);
}

typedef struct { char *data; size_t len, cap; } sbuf;
static void sbuf_add(sbuf *b, const char *s) {
    size_t n = strlen(s);
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 64;
        while (nc < b->len + n + 1) nc *= 2;
        char *nd = (char *)realloc(b->data, nc);
        if (!nd) return;
        b->data = nd;
        b->cap = nc;
    }
    memcpy(b->data + b->len, s, n + 1);
    b->len += n;
}
static void sbuf_addc(sbuf *b, char c) { char t[2] = {c, 0}; sbuf_add(b, t); }
static char *sbuf_take(sbuf *b) { char *r = b->data ? b->data : strdup(""); b->data = NULL; b->len = b->cap = 0; return r; }

static const char *const en_ones[] = {
    "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine",
    "ten", "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen",
    "seventeen", "eighteen", "nineteen"
};
static const char *const en_tens[] = {
    "", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"
};
static const char *const en_scales[] = {
    "", "thousand", "million", "billion", "trillion", "quadrillion", "quintillion",
    "sextillion", "septillion", "octillion", "nonillion", "decillion", "undecillion",
    "duodecillion", "tredecillion"
};


static void en_spell_under_1000(sbuf *sb, unsigned long n) {
    if (n >= 100) {
        sbuf_add(sb, en_ones[n / 100]);
        sbuf_add(sb, " hundred");
        n %= 100;
        if (n) sbuf_addc(sb, ' ');
    }
    if (n >= 20) {
        sbuf_add(sb, en_tens[n / 10]);
        if (n % 10) {
            sbuf_addc(sb, '-');
            sbuf_add(sb, en_ones[n % 10]);
        }
    } else if (n > 0 || sb->len == 0) {
        sbuf_add(sb, en_ones[n]);
    }
}

/* EnglishSynthesizer / BaseSynthesizer _spell_number_ (en.sor default rules:
 * no "and" between hundreds and tens). */
static char *en_spell_number(const char *input) {
    if (!input || !*input) return NULL;
    const char *p = input;
    int neg = 0;
    if (*p == '-' || strncmp(p, "\xE2\x88\x92", 3) == 0) {
        neg = 1;
        p += (*p == '-') ? 1 : 3;
    }
    while (*p == '0' && p[1]) p++;
    size_t len = strlen(p);
    if (len == 0 || len > 45) return NULL;
    for (size_t i = 0; i < len; i++)
        if (p[i] < '0' || p[i] > '9') return NULL;
    /* split into groups of three from the right */
    size_t n_groups = (len + 2) / 3;
    if (n_groups > sizeof(en_scales) / sizeof(en_scales[0])) return NULL;
    sbuf sb = {0};
    if (neg) sbuf_add(&sb, "negative ");
    int first = 1;
    for (size_t g = n_groups; g > 0; g--) {
        size_t gi = g - 1;
        size_t start = gi == 0 ? 0 : len - (gi + 1) * 3;
        size_t glen = gi == 0 ? len - (n_groups - 1) * 3 : 3;
        char tmp[4] = {0};
        memcpy(tmp, p + start, glen);
        unsigned long val = strtoul(tmp, NULL, 10);
        if (val == 0) continue;
        if (!first) sbuf_addc(&sb, ' ');
        en_spell_under_1000(&sb, val);
        if (en_scales[gi][0]) {
            sbuf_addc(&sb, ' ');
            sbuf_add(&sb, en_scales[gi]);
        }
        first = 0;
    }
    if (sb.len == 0) sbuf_add(&sb, "zero");
    return sbuf_take(&sb);
}

static int en_synth_special(const ll_synth_dict *synth, const ll_token *tok,
                            const ll_match_ref *ref, ll_strvec *out) {
    if (!ref || !ref->postag) return 0;
    const char *postag = ref->postag;
    if (!ref->postag_regexp) {
        if (strcmp(postag, "_spell_number_") == 0) {
            char *sp = en_spell_number(tok && tok->text ? tok->text : "");
            if (sp) ll_strvec_push_owned(out, sp);
            return 1;
        }
        if (strcmp(postag, "+DT") == 0 || strcmp(postag, "+INDT") == 0) {
            const char *surface = tok && tok->text ? tok->text : "";
            char *a = suggest_a_or_an(synth, surface);
            if (strcmp(postag, "+DT") == 0) {
                char *lower = lowercase_first_if_capitalized(surface);
                if (a) ll_strvec_push_owned(out, a);
                if (lower) {
                    size_t l = strlen(lower) + 5;
                    char *s = (char *)malloc(l);
                    if (s) {
                        snprintf(s, l, "the %s", lower);
                        ll_strvec_push_owned(out, s);
                    }
                }
                free(lower);
            } else {
                if (a) ll_strvec_push_owned(out, a);
            }
            return 1;
        }
        return 0;
    }
    int has_indt = tag_ends_with(postag, "+INDT");
    int has_dt = !has_indt && tag_ends_with(postag, "+DT");
    if (!has_indt && !has_dt) return 0;
    char *my_tag = strip_synth_suffix(postag, has_indt ? "+INDT" : "+DT");
    if (!my_tag) return 1;
    if (ref->lemma && *ref->lemma) {
        char *prefix = has_indt ? det_prefix_for_lemma(synth, ref->lemma) : strdup("the ");
        if (prefix) {
            lookup_regex_prefixed(synth, ref->lemma, my_tag, prefix, out);
            free(prefix);
        }
    } else if (tok) {
        for (size_t ri = 0; ri < tok->n_readings; ri++) {
            const char *lemma = tok->readings[ri].lemma;
            if (!lemma || !*lemma) continue;
            char *prefix = has_indt ? det_prefix_for_lemma(synth, lemma) : strdup("the ");
            if (prefix) {
                lookup_regex_prefixed(synth, lemma, my_tag, prefix, out);
                free(prefix);
            }
        }
    }
    free(my_tag);
    return 1;
}

static int is_exception_word(const char *w) {
    if (!w) return 1;
    if (w[0] == '\'') return 1;
    static const char *exceptions[] = {
        "ne'er", "e'er", "o'er", "ol'", "ma'am", "n't", "informations"
    };
    for (size_t i = 0; i < sizeof(exceptions) / sizeof(exceptions[0]); i++)
        if (strcmp(w, exceptions[i]) == 0) return 1;
    return 0;
}

static void en_synth_filter(const ll_synth_dict *synth, ll_strvec *out) {
    (void)synth;
    size_t w = 0;
    for (size_t i = 0; i < out->n; i++) {
        if (is_exception_word(out->items[i])) free(out->items[i]);
        else out->items[w++] = out->items[i];
    }
    out->n = w;
}

static void en_synth_free(ll_synth_dict *synth) {
    en_synth_data *d = (en_synth_data *)synth->special_data;
    if (!d) return;
    ll_strmap_free(&d->det_a, NULL);
    ll_strmap_free(&d->det_an, NULL);
    free(d);
    synth->special_data = NULL;
    synth->special_synth = NULL;
    synth->special_filter = NULL;
    synth->special_free = NULL;
}

int ll_english_synth_init(ll_synth_dict *synth, const char *data_dir, char *err, size_t errsz) {
    en_synth_data *d = (en_synth_data *)calloc(1, sizeof(en_synth_data));
    if (!d) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    ll_strmap_init(&d->det_a);
    ll_strmap_init(&d->det_an);
    char *pa = path_join2(data_dir, "det_a.txt");
    char *pn = path_join2(data_dir, "det_an.txt");
    if (pa) load_det_file(pa, &d->det_a);
    if (pn) load_det_file(pn, &d->det_an);
    free(pa);
    free(pn);
    synth->special_data = d;
    synth->special_synth = en_synth_special;
    synth->special_filter = en_synth_filter;
    synth->special_free = en_synth_free;
    return 0;
}
