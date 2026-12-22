#include "lang/pt/portuguese.h"

#include <stdlib.h>
#include <string.h>

/* Cardinal numbers of pt.sor (language code "pt": the lines marked [:pt-BR:]
 * are inactive), used by <match postag="_spell_number_"/>. */

typedef struct {
    char *s;
    size_t len, cap;
} text_buf;

static void add(text_buf *b, const char *s) {
    size_t n = strlen(s);
    if (b->len + n + 1 > b->cap) {
        size_t cap = (b->len + n + 1) * 2;
        char *p = (char *)realloc(b->s, cap);
        if (!p) return;
        b->s = p;
        b->cap = cap;
    }
    memcpy(b->s + b->len, s, n + 1);
    b->len += n;
}

static void below_1000(text_buf *b, int n) {
    static const char *const ones[] = {"", "um", "dois", "três", "quatro", "cinco", "seis", "sete", "oito", "nove",
                                       "dez", "onze", "doze", "treze", "quatorze", "quinze", "dezasseis", "dezassete",
                                       "dezoito", "dezanove"};
    static const char *const tens[] = {"", "", "vinte", "trinta", "quarenta", "cinquenta", "sessenta", "setenta",
                                       "oitenta", "noventa"};
    static const char *const hundreds[] = {"", "cento", "duzentos", "trezentos", "quatrocentos", "quinhentos",
                                           "seiscentos", "setecentos", "oitocentos", "novecentos"};
    if (n == 100) {
        add(b, "cem");
        return;
    }
    if (n >= 100) {
        add(b, hundreds[n / 100]);
        n %= 100;
        if (n) add(b, " e ");
    }
    if (n >= 20) {
        add(b, tens[n / 10]);
        n %= 10;
        if (n) add(b, " e ");
    }
    add(b, ones[n]);
}

static size_t skip_zeros(const char *s, size_t n) {
    size_t i = 0;
    while (i < n && s[i] == '0') i++;
    return i;
}

/* The ":" function: what goes between a group and the digits after it. */
static const char *separator(const char *s, size_t n) {
    size_t z = skip_zeros(s, n);
    if (z == n) return "";
    for (size_t tail = 0; tail + z < n; tail += 6) {
        const char *p = s + z;
        size_t k = n - z - tail;
        if (k <= 2 || (k == 3 && strncmp(p + 1, "00", 2) == 0) ||
            ((k == 4 || k == 5) && strncmp(p + k - 3, "000", 3) == 0) || (k == 6 && strncmp(p + 1, "00000", 5) == 0))
            return " e ";
    }
    return " ";
}

static void cardinal(text_buf *b, const char *s, size_t n) {
    static const struct {
        size_t digits;
        const char *stem;
    } scales[] = {{24, " quatrili"}, {18, " trili"}, {12, " bili"}, {6, " milh"}};
    size_t z = skip_zeros(s, n);
    s += z;
    n -= z;
    if (n == 0) return;
    char head[4] = "";
    for (size_t i = 0; i < 4; i++) {
        size_t d = scales[i].digits;
        if (n <= d) continue;
        cardinal(b, s, n - d);
        add(b, scales[i].stem);
        add(b, n - d == 1 && s[0] == '1' ? "ão" : "ões");
        add(b, separator(s + n - d, d));
        cardinal(b, s + n - d, d);
        return;
    }
    if (n > 3) {
        memcpy(head, s, n - 3);
        if (strcmp(head, "1") != 0) {
            below_1000(b, atoi(head));
            add(b, " ");
        }
        add(b, "mil");
        add(b, separator(s + n - 3, 3));
        cardinal(b, s + n - 3, 3);
        return;
    }
    memcpy(head, s, n);
    below_1000(b, atoi(head));
}

static void replace_every(char *s, const char *from, const char *to) {
    for (char *p; (p = strstr(s, from));) memcpy(p, to, strlen(to)); /* same length */
}

static int spell_number(const ll_synth_dict *d, const ll_token *tok, const ll_match_ref *ref, ll_strvec *out) {
    (void)d;
    if (!ref || !ref->postag || strncmp(ref->postag, "_spell_number_", 14) != 0) return 0;
    const char *s = tok && tok->text ? tok->text : "";
    size_t n = strlen(s);
    if (n == 0 || n > 30 || strspn(s, "0123456789") != n) return 1;
    text_buf b = {0};
    if (skip_zeros(s, n) == n) add(&b, "zero");
    else cardinal(&b, s, n);
    if (b.s && strcmp(ref->postag, "_spell_number_:feminine") == 0) {
        if (b.len >= 2 && strcmp(b.s + b.len - 2, "um") == 0) {
            add(&b, "a");
        } else {
            replace_every(b.s, "dois", "duas");
            replace_every(b.s, "entos", "entas");
        }
    }
    if (b.s) ll_strvec_push_owned(out, b.s);
    return 1;
}

void ll_portuguese_synth_init(ll_synth_dict *synth) { synth->special_synth = spell_number; }
