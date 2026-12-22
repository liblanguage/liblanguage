#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utf8proc.h>

static char *path_join(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static const char *const REMOVE_FROM_SUGGESTIONS[] = {
    "abu", "abue", "abus", "anarco", "anarcos", "arbi", "arbis", "arqui", "arquis", "Barna",
    "bibe", "bibes", "biblio", "biblios", "bolche", "bolches", "cami", "camis", "capi", "capis",
    "celu", "celus", "ceni", "cenis", "cerve", "cerves", "chiqui", "chiquis", "chuche", "chuches",
    "chumi", "chumis", "cintu", "cintus", "comi", "comis", "compu", "compus", "confe", "confes",
    "confi", "confis", "conge", "conges", "copi", "copis", "cosquis", "coti", "cotis", "cíber",
    "deco", "decos", "deli", "delis", "depa", "depas", "díver", "facu", "facus", "festi", "festis",
    "frigo", "frigos", "fácul", "gili", "gilis", "gine", "gineco", "ginecos", "gines", "Graná",
    "hospi", "hospis", "ilu", "ilus", "impeque", "impeques", "inge", "inges", "joputa", "joputas",
    "jueputa", "jueputas", "lesbi", "lesbis", "lipo", "lipos", "lito", "litos", "mani", "manifa",
    "manifas", "manis", "mari", "maris", "masoca", "masocas", "milqui", "milquis", "munipa",
    "munipas", "ofi", "ofis", "pandi", "pandis", "pasti", "pastis", "pelu", "pelus", "pendeviejo",
    "pendeviejos", "peni", "penis", "pisci", "piscis", "piti", "pitis", "porfaplís", "porfi",
    "porfiplís", "porfis", "porsi", "porsiaca", "porsiacas", "porsis", "prefe", "prefes", "prince",
    "princes", "pringui", "pringuis", "prosti", "prostis", "prota", "protas", "prote", "protes",
    "psico", "psicos", "psiqui", "psiquis", "publi", "publis", "puti", "putis", "quillo",
    "quillos", "refri", "refris", "regu", "regus", "repe", "repes", "resi", "resis", "ridi",
    "ridis", "rotu", "rotus", "sado", "sados", "soco", "socos", "sufi", "sufis", "suje", "sujes",
    "tatu", "tatus", "torti", "tortis", "tranqui", "tranquis", "trici", "tricis", "ulti", "ultis",
    "urba", "urbas", "vice", "vices", "vitro", "vitros", "ñero", "ñeros"
};

static const char *const PREFIX_WITH_WHITESPACE[] = {
    "ultra", "eco", "tele", "anti", "auto", "ex", "extra", "macro", "mega", "meta", "micro",
    "multi", "mono", "mini", "post", "retro", "semi", "super", "hiper", "trans", "re", "g", "l",
    "m"
};

static const char *const PRONOMBRE_INICIAL[] = {
    "me", "te", "se", "nos", "os", "lo", "le", "la", "los", "las"
};

static const char *const PARTICULA_FINAL[] = {
    "que", "cual"
};

static const char *const SPLIT_DIGITS_AT_END[] = {
    "en", "de", "del", "al", "a", "y", "o", "con"
};

static int list_contains(const char *const *list, size_t n, const char *s) {
    for (size_t i = 0; i < n; i++)
        if (strcmp(list[i], s) == 0) return 1;
    return 0;
}

static int list_contains_ci(const char *const *list, size_t n, const char *s) {
    for (size_t i = 0; i < n; i++)
        if (strcasecmp(list[i], s) == 0) return 1;
    return 0;
}

/* Spanish.prepareLineForSpeller */
char *ll_spanish_prepare_spelling_line(ll_language *lang, const char *line) {
    (void)lang;
    if (!line) return strdup("");
    const char *hash = strchr(line, '#');
    size_t before_len = hash ? (size_t)(hash - line) : strlen(line);
    char *before = strndup(line, before_len);
    if (!before) return NULL;
    char *tab = strpbrk(before, "\t;");
    if (!tab) {
        free(before);
        return strdup(line);
    }
    *tab = '\0';
    char *form = before;
    while (*form && isspace((unsigned char)*form)) form++;
    size_t fl = strlen(form);
    while (fl > 0 && isspace((unsigned char)form[fl - 1])) form[--fl] = '\0';
    char *tag = tab + 1;
    while (*tag && isspace((unsigned char)*tag)) tag++;
    char *tage = tag;
    while (*tage && !isspace((unsigned char)*tage)) tage++;
    *tage = '\0';
    int keep = (tag[0] == 'N') || strcmp(tag, "_Latin_") == 0 || strcmp(tag, "LOC_ADV") == 0;
    char *res = keep ? strdup(form) : strdup("");
    free(before);
    return res;
}

static char *remove_diacritics(const char *s) {
    if (!s) return strdup("");
    utf8proc_uint8_t *out = NULL;
    utf8proc_ssize_t n = utf8proc_map((const utf8proc_uint8_t *)s, (utf8proc_ssize_t)strlen(s), &out,
                                      (utf8proc_option_t)(UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_STRIPMARK));
    if (n < 0) {
        free(out);
        return strdup(s);
    }
    char *r = (char *)malloc((size_t)n + 1);
    if (!r) { free(out); return NULL; }
    memcpy(r, out, (size_t)n);
    r[n] = '\0';
    free(out);
    return r;
}

static int equal_ignore_case_diacritics(const char *a, const char *b) {
    char *da = remove_diacritics(a);
    char *db = remove_diacritics(b);
    if (!da || !db) { free(da); free(db); return 0; }
    char *la = ll_utf8_tolower(da);
    char *lb = ll_utf8_tolower(db);
    int eq = la && lb && strcmp(la, lb) == 0;
    free(da); free(db); free(la); free(lb);
    return eq;
}

static int strvec_insert(ll_strvec *v, size_t idx, const char *s) {
    if (idx > v->n) idx = v->n;
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 16;
        char **ni = (char **)realloc(v->items, nc * sizeof(char *));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    memmove(&v->items[idx + 1], &v->items[idx], (v->n - idx) * sizeof(char *));
    v->items[idx] = strdup(s);
    if (!v->items[idx]) return -1;
    v->n++;
    return 0;
}

static int tag_has_verb_indsubj(ll_language *lang, const char *word) {
    ll_reading *rs = NULL;
    size_t rn = 0;
    ll_tagger_tag_word(&lang->tagger, word, &rs, &rn);
    int ok = 0;
    for (size_t i = 0; i < rn; i++) {
        const char *p = rs[i].pos;
        if (!p) continue;
        size_t l = strlen(p);
        if (l >= 4 && p[0] == 'V' && (p[2] == 'I' || p[2] == 'S')) { ok = 1; break; }
    }
    ll_readings_free(rs, rn);
    return ok;
}

static int spanish_order_suggestions(ll_language *lang, ll_strvec *suggestions, const char *word) {
    ll_strvec neu = {0};
    char *word_nd = remove_diacritics(word ? word : "");
    for (size_t i = 0; i < suggestions->n; i++) {
        const char *orig = suggestions->items[i];
        char *lower = ll_utf8_tolower(orig);
        if (!lower) continue;
        if (list_contains(REMOVE_FROM_SUGGESTIONS,
                          sizeof(REMOVE_FROM_SUGGESTIONS) / sizeof(REMOVE_FROM_SUGGESTIONS[0]), lower)) {
            free(lower);
            continue;
        }
        /* split on spaces */
        int nparts = 1;
        char *parts[3] = {lower, NULL, NULL};
        size_t ll = strlen(lower);
        for (size_t si = 0; si < ll; si++) {
            if (lower[si] == ' ') {
                lower[si] = '\0';
                if (nparts < 3) parts[nparts++] = lower + si + 1;
                else nparts = 3;
            }
        }
        size_t pos_new = 0;
        while (neu.n > pos_new && equal_ignore_case_diacritics(neu.items[pos_new], word_nd))
            pos_new++;
        if (nparts == 2) {
            const char *p0 = parts[0];
            const char *p1 = parts[1];
            if (strcmp(p1, "s") == 0) { free(lower); continue; }
            if (list_contains_ci(PREFIX_WITH_WHITESPACE,
                                 sizeof(PREFIX_WITH_WHITESPACE) / sizeof(PREFIX_WITH_WHITESPACE[0]), p0)) {
                free(lower);
                continue;
            }
            if (strlen(p1) > 1 && list_contains_ci(PRONOMBRE_INICIAL,
                                                   sizeof(PRONOMBRE_INICIAL) / sizeof(PRONOMBRE_INICIAL[0]), p0) &&
                tag_has_verb_indsubj(lang, p1)) {
                strvec_insert(&neu, pos_new, orig);
                free(lower);
                continue;
            }
            if (list_contains(PARTICULA_FINAL,
                              sizeof(PARTICULA_FINAL) / sizeof(PARTICULA_FINAL[0]), p1)) {
                strvec_insert(&neu, 0, orig);
                free(lower);
                continue;
            }
        }
        strvec_insert(&neu, neu.n, orig);
        free(lower);
    }
    free(word_nd);
    ll_strvec_free(suggestions);
    *suggestions = neu;
    return 0;
}

static int word_is_tagged_any(ll_language *lang, const char *word) {
    ll_reading *rs = NULL;
    size_t rn = 0;
    ll_tagger_tag_word(&lang->tagger, word, &rs, &rn);
    int tagged = 0;
    for (size_t i = 0; i < rn; i++) {
        const char *p = rs[i].pos;
        if (!p || !*p) continue;
        if (strcmp(p, "SENT_END") == 0 || strcmp(p, "PARA_END") == 0 || strcmp(p, "SENT_START") == 0)
            continue;
        tagged = 1;
        break;
    }
    ll_readings_free(rs, rn);
    return tagged;
}

static int spanish_additional_top_suggestions(ll_language *lang, const char *word, ll_strvec *out) {
    if (!word || !*word) return 0;
    /* splitCamelCase */
    if (!ll_is_all_uppercase(word)) {
        size_t len = strlen(word);
        char *result = (char *)malloc(len * 2 + 4);
        if (result) {
            size_t ro = 0;
            char *wbuf = (char *)malloc(len + 1);
            size_t wo = 0;
            int prev_upper = 0;
            if (wbuf) {
                for (size_t i = 0; i < len;) {
                    uint32_t cp;
                    size_t k = ll_utf8_decode(word + i, &cp);
                    if (k == 0) break;
                    int up = ll_utf8_is_upper(cp);
                    if (up) {
                        if (!prev_upper) {
                            memcpy(result + ro, wbuf, wo);
                            ro += wo;
                            result[ro++] = ' ';
                            wo = 0;
                        }
                        prev_upper = 1;
                    } else {
                        prev_upper = 0;
                    }
                    memcpy(wbuf + wo, word + i, k);
                    wo += k;
                    i += k;
                }
                memcpy(result + ro, wbuf, wo);
                ro += wo;
                result[ro] = '\0';
                /* trim and split by spaces */
                char *p = result;
                while (*p == ' ') p++;
                size_t rl = strlen(p);
                while (rl > 0 && p[rl - 1] == ' ') p[--rl] = '\0';
                char *joined = strdup(p);
                int nparts = 0;
                char *parts[16];
                char *start = p;
                for (char *q = p;; q++) {
                    if (*q == ' ' || *q == '\0') {
                        int end = (*q == '\0');
                        *q = '\0';
                        if (nparts < 16) parts[nparts++] = start;
                        if (end) break;
                        start = q + 1;
                    }
                }
                if (nparts > 1) {
                    int all_ok = 1;
                    for (int pi = 0; pi < nparts; pi++) {
                        if (ll_speller_is_misspelled(lang->speller, parts[pi])) { all_ok = 0; break; }
                    }
                    if (all_ok && joined) {
                        ll_strvec_push(out, joined);
                    }
                }
                free(joined);
                free(wbuf);
            }
            free(result);
        }
        if (out->n > 0) return 0;
    }
    /* splitDigitsAtEnd */
    size_t len = strlen(word);
    size_t cut = len;
    while (cut > 0) {
        size_t prev = cut - 1;
        while (prev > 0 && ((unsigned char)word[prev] & 0xC0) == 0x80) prev--;
        uint32_t cp;
        ll_utf8_decode(word + prev, &cp);
        if (!(cp >= '0' && cp <= '9')) break;
        cut = prev;
    }
    if (cut > 0 && cut < len) {
        char *left = strndup(word, cut);
        const char *right = word + cut;
        if (left) {
            char *lo = ll_utf8_tolower(left);
            int ok_len = ll_utf8_len(left) > 2 ||
                         (lo && list_contains_ci(SPLIT_DIGITS_AT_END,
                                                 sizeof(SPLIT_DIGITS_AT_END) / sizeof(SPLIT_DIGITS_AT_END[0]), lo));
            if (ok_len && word_is_tagged_any(lang, left)) {
                size_t nl = strlen(left) + strlen(right) + 2;
                char *comb = (char *)malloc(nl);
                if (comb) {
                    sprintf(comb, "%s %s", left, right);
                    ll_strvec_push(out, comb);
                    free(comb);
                }
            }
            free(lo);
            free(left);
        }
    }
    return 0;
}

static const ll_spelling_hooks spanish_spelling_hooks = {
    .accept_whole_lines = 1,
    .ignore_tagged_words = 1,
    .ignore_words_with_length = 0,
    .check_compound = 0,
    .prepare_line = ll_spanish_prepare_spelling_line,
    .order_suggestions = spanish_order_suggestions,
    .additional_top_suggestions = spanish_additional_top_suggestions,
    .filter_suggestions = NULL,
    .filter_no_suggest = NULL,
};

int ll_spanish_spelling_init(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    if (!lang || !data_dir) return 0;
    if (ll_spelling_init(lang, &spanish_spelling_hooks, "MORFOLOGIK_RULE_ES",
                         "MORFOLOGIK_RULE_ES",
                         "Se ha encontrado un posible error ortográfico.",
                         "Error de ortografía", err, errsz) != 0)
        return -1;
    char *p = NULL;
    p = path_join(data_dir, "hunspell/spelling.txt");
    if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    p = path_join(data_dir, "hunspell/spelling_custom.txt");
    if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    p = path_join(data_dir, "spelling_global.txt");
    if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    p = path_join(data_dir, "multiwords.txt");
    if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    p = path_join(data_dir, "hunspell/ignore.txt");
    if (p) { if (ll_spelling_add_ignore_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    p = path_join(data_dir, "hunspell/prohibit.txt");
    if (p) { if (ll_spelling_add_prohibit_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    p = path_join(data_dir, "hunspell/prohibit_custom.txt");
    if (p) { if (ll_spelling_add_prohibit_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    return 0;
}
