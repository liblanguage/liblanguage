#include "core/internal.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

/* Port of FrenchSynthesizer.isException:
 * - words starting with "qq"
 * - words ending with "è" except burkinabè/koinè/épistémè (case-insensitive)
 */
static int fr_synth_is_exception(const char *w) {
    if (!w) return 1;
    if (strncmp(w, "qq", 2) == 0) return 1;
    size_t l = strlen(w);
    if (l >= 2 && (unsigned char)w[l - 2] == 0xC3 && (unsigned char)w[l - 1] == 0xA8) {
        char *lo = ll_utf8_tolower(w);
        int exc = 0;
        if (lo) {
            exc = strcmp(lo, "burkinab\xC3\xA8") == 0 || strcmp(lo, "koin\xC3\xA8") == 0 ||
                  strcmp(lo, "\xC3\xA9pist\xC3\xA9m\xC3\xA8") == 0;
            free(lo);
        }
        if (!exc) return 1;
    }
    return 0;
}

static void fr_synth_filter(const ll_synth_dict *synth, ll_strvec *out) {
    (void)synth;
    if (!out) return;
    size_t w = 0;
    for (size_t i = 0; i < out->n; i++) {
        if (fr_synth_is_exception(out->items[i])) {
            free(out->items[i]);
        } else {
            out->items[w++] = out->items[i];
        }
    }
    out->n = w;
}


/* ---- French number spelling (fr.sor number ruleset) ---- */

typedef struct { char *data; size_t len, cap; } fr_sbuf;
static void fr_sb_add(fr_sbuf *b, const char *s) {
    size_t n = strlen(s);
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 64;
        while (nc < b->len + n + 1) nc *= 2;
        char *nd = (char *)realloc(b->data, nc);
        if (!nd) return;
        b->data = nd;
        b->cap = nc;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}
static void fr_sb_addc(fr_sbuf *b, char c) {
    char t[2] = {c, 0};
    fr_sb_add(b, t);
}
static char *fr_sb_take(fr_sbuf *b) {
    char *r = b->data ? b->data : strdup("");
    b->data = NULL;
    b->len = b->cap = 0;
    return r;
}

static const char *const fr_ones[] = {
    "zéro", "un", "deux", "trois", "quatre", "cinq", "six", "sept", "huit", "neuf",
    "dix", "onze", "douze", "treize", "quatorze", "quinze", "seize"
};
static const char *const fr_tens[] = {
    "", "", "vingt", "trente", "quarante", "cinquante", "soixante", "", "", ""
};

static void fr_spell_under_100(fr_sbuf *sb, unsigned n, int plural_ok) {
    if (n <= 16) {
        fr_sb_add(sb, fr_ones[n]);
    } else if (n < 20) {
        fr_sb_add(sb, "dix-");
        fr_sb_add(sb, fr_ones[n - 10]);
    } else if (n < 70) {
        unsigned t = n / 10, u = n % 10;
        fr_sb_add(sb, fr_tens[t]);
        if (u == 1) fr_sb_add(sb, " et un");
        else if (u > 1) { fr_sb_addc(sb, '-'); fr_sb_add(sb, fr_ones[u]); }
    } else if (n < 80) {
        unsigned u = n - 60;
        if (u == 11) {
            fr_sb_add(sb, "soixante et onze");
        } else {
            fr_sb_add(sb, "soixante-");
            fr_spell_under_100(sb, u, 0);
        }
    } else {
        unsigned u = n - 80;
        if (u == 0) {
            fr_sb_add(sb, plural_ok ? "quatre-vingts" : "quatre-vingt");
        } else {
            fr_sb_add(sb, "quatre-vingt-");
            fr_spell_under_100(sb, u, 0);
        }
    }
}

static void fr_spell_under_1000(fr_sbuf *sb, unsigned n, int followed_by_scale) {
    if (n >= 100) {
        unsigned h = n / 100, r = n % 100;
        if (h == 1) fr_sb_add(sb, "cent");
        else {
            fr_sb_add(sb, fr_ones[h]);
            fr_sb_add(sb, " cent");
        }
        if (r == 0) {
            if (h > 1 && !followed_by_scale) fr_sb_addc(sb, 's');
        } else {
            fr_sb_addc(sb, ' ');
            fr_spell_under_100(sb, r, !followed_by_scale);
        }
    } else if (n > 0) {
        fr_spell_under_100(sb, n, !followed_by_scale);
    }
}

static char *fr_spell_number(const char *input) {
    if (!input || !*input) return NULL;
    const char *p = input;
    int neg = 0;
    if (*p == '-' || strncmp(p, "\xE2\x88\x92", 3) == 0) {
        neg = 1;
        p += (*p == '-') ? 1 : 3;
    }
    while (*p == '0' && p[1]) p++;
    size_t len = strlen(p);
    if (len == 0 || len > 21) return NULL;
    for (size_t i = 0; i < len; i++)
        if (p[i] < '0' || p[i] > '9') return NULL;
    fr_sbuf sb = {0};
    if (neg) fr_sb_add(&sb, "moins ");
    /* Split into groups of three. */
    size_t ng = (len + 2) / 3;
    unsigned g[8] = {0};
    if (ng > 7) { free(sb.data); return NULL; }
    for (size_t k = 0; k < ng; k++) {
        size_t end = len - k * 3;
        size_t start = end >= 3 ? end - 3 : 0;
        char tmp[4] = {0};
        memcpy(tmp, p + start, end - start);
        g[k] = (unsigned)strtoul(tmp, NULL, 10);
    }
    static const char *const scales_sg[] = {
        "", "mille", "million", "milliard", "billion", "billiard", "trillion"
    };
    static const char *const scales_pl[] = {
        "", "mille", "millions", "milliards", "billions", "billiards", "trillions"
    };
    /* Special Soros rule: 1100-1199 is "onze cent(s) ...". */
    if (len == 4 && p[0] == '1' && p[1] == '1') {
        unsigned rest = (unsigned)strtoul(p + 2, NULL, 10);
        if (neg) fr_sb_add(&sb, "onze cent");
        else fr_sb_add(&sb, "onze cent");
        if (rest == 0) fr_sb_addc(&sb, 's');
        else {
            fr_sb_addc(&sb, ' ');
            if (rest < 100) fr_spell_under_100(&sb, rest, 1);
            else fr_spell_under_1000(&sb, rest, 0);
        }
        return fr_sb_take(&sb);
    }
    int first = 1;
    for (size_t k = ng; k > 0; k--) {
        size_t idx = k - 1;
        unsigned val = g[idx];
        if (val == 0) continue;
        if (!first) fr_sb_addc(&sb, ' ');
        int has_more = 0;
        for (size_t k2 = idx; k2 > 0; k2--)
            if (g[k2 - 1] != 0) { has_more = 1; break; }
        int is_scale = idx > 0;
        if (idx == 1) {
            /* mille: "un mille" is just "mille" */
            if (val == 1) fr_sb_add(&sb, "mille");
            else {
                fr_spell_under_1000(&sb, val, 1);
                fr_sb_add(&sb, " mille");
            }
        } else if (idx >= 2) {
            if (val == 1) {
                fr_sb_add(&sb, "un ");
                fr_sb_add(&sb, scales_sg[idx]);
            } else {
                fr_spell_under_1000(&sb, val, 1);
                fr_sb_addc(&sb, ' ');
                fr_sb_add(&sb, scales_pl[idx]);
            }
        } else {
            fr_spell_under_1000(&sb, val, 0);
        }
        (void)has_more; (void)is_scale;
        first = 0;
    }
    if (sb.len == 0 || (neg && sb.len == 6)) fr_sb_add(&sb, "zéro");
    return fr_sb_take(&sb);
}

static int fr_synth_special(const ll_synth_dict *synth, const ll_token *tok,
                            const ll_match_ref *ref, ll_strvec *out) {
    (void)synth;
    if (!ref || !ref->postag || ref->postag_regexp) return 0;
    const char *tag = ref->postag;
    if (strcmp(tag, "_spell_number_") == 0 ||
        strcmp(tag, "_spell_number_:feminine") == 0) {
        char *sp = fr_spell_number(tok && tok->text ? tok->text : "");
        if (sp) ll_strvec_push_owned(out, sp);
        return 1;
    }
    return 0;
}

void ll_french_synth_init(ll_synth_dict *synth) {
    if (!synth) return;
    synth->special_filter = fr_synth_filter;
    synth->special_synth = fr_synth_special;
}

/* FrenchSynthesizer.synthesize(token, posTagRegexp, true): regex tag match
 * plus isException filtering. Handles a multiword lemma with a leading verb
 * lemma followed by a space (as used by Replacement/Spanish style rules). */
int ll_french_synth_with_tag_regex(const ll_synth_dict *synth, const char *lemma,
                                   const char *tag_pattern, ll_strvec *out) {
    if (!synth || !lemma || !*lemma || !tag_pattern || !out) return 0;
    ll_regex_pool pool = {0};
    ll_regex *re = NULL;
    char err[64];
    if (ll_regex_compile(&pool, tag_pattern, 0, 1, &re, err, sizeof(err)) != 0 || !re) {
        ll_regex_pool_free(&pool);
        return -1;
    }
    ll_strvec tmp = {0};
    for (size_t t = 0; t < synth->n_tags; t++) {
        if (!ll_regex_match(re, synth->tags[t])) continue;
        ll_synth_lookup(synth, lemma, synth->tags[t], &tmp);
    }
    ll_regex_pool_free(&pool);
    fr_synth_filter(synth, &tmp);
    for (size_t i = 0; i < tmp.n; i++) {
        ll_strvec_push_owned(out, tmp.items[i]);
        tmp.items[i] = NULL;
    }
    ll_strvec_free(&tmp);
    return 0;
}
