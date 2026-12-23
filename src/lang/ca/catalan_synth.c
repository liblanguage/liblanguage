#include "lang/ca/catalan.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------- numbers (ca.sor) */

static void below_1000(ll_sbuf *f, int n) {
    static const char *const ones[] = {"",       "un",    "dos",    "tres",    "quatre", "cinc",  "sis",
                                       "set",    "vuit",  "nou",    "deu",     "onze",   "dotze", "tretze",
                                       "catorze", "quinze", "setze", "disset", "divuit", "dinou"};
    static const char *const tens[] = {"",          "",         "vint",    "trenta",   "quaranta",
                                       "cinquanta", "seixanta", "setanta", "vuitanta", "noranta"};
    if (n >= 100) {
        if (n >= 200) {
            ll_sbuf_append(f, ones[n / 100]);
            ll_sbuf_append(f, "-cents");
        } else {
            ll_sbuf_append(f, "cent");
        }
        n %= 100;
        if (n) ll_sbuf_append(f, " ");
    }
    if (n >= 20) {
        ll_sbuf_append(f, tens[n / 10]);
        if (n % 10) {
            ll_sbuf_append(f, n < 30 ? "-i-" : "-");
            ll_sbuf_append(f, ones[n % 10]);
        }
    } else {
        ll_sbuf_append(f, ones[n]);
    }
}

static void cardinal(ll_sbuf *f, const char *s, size_t n) {
    static const struct {
        size_t digits;
        const char *one, *many;
    } scales[] = {{24, "un quadrilió", "quadrilions"},
                  {18, "un trilió", "trilions"},
                  {12, "un bilió", "bilions"},
                  {6, "un milió", "milions"},
                  {3, "mil", "mil"}};
    while (n > 0 && *s == '0') s++, n--;
    if (n == 0) return;
    for (size_t i = 0; i < sizeof(scales) / sizeof(scales[0]); i++) {
        size_t d = scales[i].digits;
        if (n <= d) continue;
        if (n == d + 1 && s[0] == '1') {
            ll_sbuf_append(f, scales[i].one);
        } else {
            cardinal(f, s, n - d);
            ll_sbuf_append(f, " ");
            ll_sbuf_append(f, scales[i].many);
        }
        s += n - d;
        if (strspn(s, "0") >= d) return;
        ll_sbuf_append(f, " ");
        cardinal(f, s, d);
        return;
    }
    char digits[4] = "";
    memcpy(digits, s, n);
    below_1000(f, atoi(digits));
}

/* The function "f": un -> una, dos -> dues, cents -> centes below one million. */
static char *feminine(const char *s) {
    const char *start = s;
    for (const char *p; (p = strstr(start, "ili"));) start = p + 3;
    ll_sbuf f = {0};
    ll_sbuf_append_n(&f, s, (size_t)(start - s));
    for (const char *p = start; *p;) {
        if (strncmp(p, "un", 2) == 0 && p[2] != 'a') {
            ll_sbuf_append(&f, "una");
            p += 2;
        } else if (strncmp(p, "dos", 3) == 0) {
            ll_sbuf_append(&f, "dues");
            p += 3;
        } else if (strncmp(p, "cents", 5) == 0) {
            ll_sbuf_append(&f, "centes");
            p += 5;
        } else {
            ll_sbuf_append_n(&f, p++, 1);
        }
    }
    return ll_sbuf_take(&f);
}

char *ll_catalan_spell_number(const char *input) {
    int is_feminine = strncmp(input, "feminine ", 9) == 0;
    const char *s = is_feminine ? input + 9 : input;
    ll_sbuf f = {0};
    size_t minus = *s == '-' ? 1 : strncmp(s, "\xE2\x88\x92", 3) == 0 ? 3 : 0;
    const char *number = s + minus;
    size_t n = strspn(number, "0123456789");
    const char *rest = number + n;
    size_t decimals = *rest == '.' || *rest == ',' ? strspn(rest + 1, "0123456789") : 0;
    if (n > 0 && n <= 30 && !rest[*rest ? 1 + decimals : 0]) {
        if (minus) ll_sbuf_append(&f, "menys ");
        if (strspn(number, "0") >= n) ll_sbuf_append(&f, "zero");
        else cardinal(&f, number, n);
        if (*rest) ll_sbuf_append(&f, " coma");
        for (size_t i = 1; i <= decimals; i++) {
            ll_sbuf_append(&f, " ");
            if (rest[i] == '0') ll_sbuf_append(&f, "zero");
            else below_1000(&f, rest[i] - '0');
        }
    }
    char *out = ll_sbuf_take(&f);
    if (!is_feminine) return out;
    char *fem = feminine(out);
    free(out);
    return fem;
}

static char *roman_number(const char *s) {
    static const struct {
        int value;
        const char *digits;
    } parts[] = {{1000, "M"}, {900, "CM"}, {500, "D"}, {400, "CD"}, {100, "C"}, {90, "XC"}, {50, "L"},
                 {40, "XL"},  {10, "X"},   {9, "IX"},  {5, "V"},    {4, "IV"},  {1, "I"}};
    int n;
    if (!ll_filter_parse_int(s, &n) || n < 1 || n > 3999) return NULL;
    char out[32] = "";
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++)
        for (; n >= parts[i].value; n -= parts[i].value) strcat(out, parts[i].digits);
    return strdup(out);
}

/* ------------------------------------------------------ CatalanSynthesizer */

static int spell(const ll_synth_dict *d, const ll_token *tok, const ll_match_ref *ref, ll_strvec *out) {
    (void)d;
    if (!ref || !ref->postag || strncmp(ref->postag, "_spell_number_", 14) != 0) return 0;
    const char *text = tok && tok->text ? tok->text : "";
    char *s = NULL;
    if (strcmp(ref->postag, "_spell_number_:Roman") == 0) {
        s = roman_number(text);
    } else if (strcmp(ref->postag, "_spell_number_:feminine") == 0) {
        size_t n = strlen(text) + 10;
        char *input = (char *)malloc(n);
        if (input) {
            snprintf(input, n, "feminine %s", text);
            s = ll_catalan_spell_number(input);
        }
        free(input);
    } else {
        s = ll_catalan_spell_number(text);
    }
    if (s && *s) ll_strvec_push_owned(out, s);
    else free(s);
    return 1;
}

static void truncate_forms(ll_strvec *out, size_t from) {
    while (out->n > from) free(out->items[--out->n]);
}

static int is_ignored_lemma(const char *lemma) {
    return strcmp(lemma, "enterar") == 0 || strcmp(lemma, "sentar") == 0 || strcmp(lemma, "conseguir") == 0 ||
           strcmp(lemma, "alcançar") == 0;
}

/* Tags are regular expressions even without postag_regexp. A verb with a noun
 * ("fer servir") is inflected without it, and a verb form that does not exist
 * is looked for among those of the region. */
static void finish_forms(const ll_synth_dict *d, const char *lemma, const char *tag, int is_regex, ll_strvec *out,
                         size_t from) {
    const char *regional = (const char *)d->special_data;
    size_t tl = strlen(tag);
    if (tl == 0) return;
    if (is_regex && is_ignored_lemma(lemma)) {
        truncate_forms(out, from);
        return;
    }
    const char *space = tag[0] == 'V' ? strchr(lemma, ' ') : NULL;
    if (space && (space == lemma || !space[1])) space = NULL;
    char *base = space ? strndup(lemma, (size_t)(space - lemma)) : strdup(lemma);
    if (!base) return;
    if (space || !is_regex) {
        truncate_forms(out, from);
        ll_synth_forms_raw(d, base, tag, 1, out);
    }
    if (out->n == from && tag[0] == 'V' && (!is_regex || strchr("CVBXYZ0123456", tag[tl - 1])) &&
        !is_ignored_lemma(lemma)) {
        size_t cap = tl + strlen(regional) + 1;
        char *wider = (char *)malloc(cap);
        if (wider) {
            snprintf(wider, cap, "%.*s%s", (int)(tl - 1), tag, regional);
            ll_synth_forms_raw(d, base, wider, 1, out);
        }
        free(wider);
    }
    for (size_t i = from; space && i < out->n; i++) {
        size_t cap = strlen(out->items[i]) + strlen(space) + 1;
        char *s = (char *)realloc(out->items[i], cap);
        if (!s) break;
        strcat(s, space);
        out->items[i] = s;
    }
    free(base);
}

/* PostagComparator: third person over first person, indicative over subjunctive */
static int compare_tags(const char *a, const char *b) {
    if (strlen(a) <= 4 || strlen(b) <= 4) return 0;
    if (strstr(a, "1S") && strstr(b, "3S")) return -150;
    if (strcmp(a, "VMIP2P00") == 0 && strcmp(b, "VMIS3S00") == 0) return 150;
    if (strcmp(b, "VMIP2P00") == 0 && strcmp(a, "VMIS3S00") == 0) return -150;
    if (a[2] == 'I' && b[2] != 'I') return 100;
    if (b[2] == 'I' && a[2] != 'I') return -100;
    if (a[4] == '3' && b[4] == '1') return 50;
    return 0;
}

/* The last tag after List.sort(). The comparator is not symmetric, so the
 * result depends on the algorithm: java.util.TimSort for short lists. */
static size_t pick_tag(const char *const *tags, size_t n) {
    size_t order[64];
    if (n > 64) n = 64;
    for (size_t i = 0; i < n; i++) order[i] = i;
    if (n < 2) return 0;
    size_t run = 2;
    if (compare_tags(tags[1], tags[0]) < 0) {
        while (run < n && compare_tags(tags[run], tags[run - 1]) < 0) run++;
        for (size_t lo = 0, hi = run - 1; lo < hi; lo++, hi--) {
            size_t t = order[lo];
            order[lo] = order[hi];
            order[hi] = t;
        }
    } else {
        while (run < n && compare_tags(tags[run], tags[run - 1]) >= 0) run++;
    }
    for (; run < n; run++) {
        size_t pivot = order[run], left = 0, right = run;
        while (left < right) {
            size_t mid = (left + right) / 2;
            if (compare_tags(tags[pivot], tags[order[mid]]) < 0) right = mid;
            else left = mid + 1;
        }
        memmove(order + left + 1, order + left, (run - left) * sizeof(order[0]));
        order[left] = pivot;
    }
    return order[n - 1];
}

void ll_catalan_synth_init(ll_language *lang) {
    lang->synth.special_synth = spell;
    lang->synth.finish_forms = finish_forms;
    lang->synth.pick_tag = pick_tag;
    lang->synth.special_data = (void *)ll_catalan_variant(lang)->verb_tags;
}
