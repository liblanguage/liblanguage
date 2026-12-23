#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <utf8proc.h>
#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

/* Port of Morfologik's Speller (Oflazer's algorithm) for findSimilarWords.
 * Used by FindSuggestionsFilter (Spanish) and as a base for spell checking. */

#define SP_MAX_WORD_LENGTH 120
#define SP_MAX_RECURSION_LEVEL 6
#define SP_UPPER_SEARCH_LIMIT 15
#define SP_MIN_WORD_LENGTH 4
#define SP_FREQ_RANGES 26
#define SP_EDIT_DISTANCE 1

typedef struct {
    uint32_t from, to;
} sp_eq;

typedef struct {
    uint32_t target;
    uint32_t *key;
    int key_len;
    int start_anchor, end_anchor;
} sp_any_one;

typedef struct {
    uint32_t target[2];
    uint32_t *key;
    int key_len;
    int start_anchor, end_anchor;
} sp_any_two;

typedef struct {
    char *stripped;
    char *val;
    int start_anchor, end_anchor;
} sp_rest;

struct ll_speller {
    ll_fsa fsa;
    char separator;
    int encoding_iso8859_15;
    int frequency_included;
    int ignore_diacritics;
    int convert_case;
    int ignore_punctuation;
    int ignore_numbers;
    int ignore_camel_case;
    int ignore_all_uppercase;
    int run_on_words;
    sp_eq *eq;
    size_t n_eq, cap_eq;
    sp_any_one *one;
    size_t n_one, cap_one;
    sp_any_two *two;
    size_t n_two, cap_two;
    sp_rest *rest;
    size_t n_rest, cap_rest;
    /* Whether a target of one/two may hash to that value (see sp_hash2). */
    char one_seen[256], two_seen[256];
    ll_strmap plain_words;
    char **plain_list;
    /* Characters that every word of plain_list (sorted) shares with the one
     * before it; NULL = unknown. */
    uint8_t *plain_lcp;
    size_t n_plain, cap_plain;
    ll_language *lang;
};

void ll_speller_set_language(ll_speller *sp, ll_language *lang) {
    if (sp) sp->lang = lang;
}

int ll_speller_has_language_spelling(const ll_speller *sp) {
    return sp && sp->lang && sp->lang->spelling != NULL;
}

static int sp_cp_len(const char *s) {
    if (!s) return 0;
    int n = 0;
    size_t i = 0, len = strlen(s);
    while (i < len) {
        uint32_t cp;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        i += k;
        n++;
    }
    return n;
}

static uint32_t *sp_cps_from_utf8(const char *s, int *out_len) {
    int n = sp_cp_len(s);
    uint32_t *cps = (uint32_t *)malloc((size_t)(n ? n : 1) * sizeof(uint32_t));
    if (!cps) return NULL;
    size_t i = 0, len = strlen(s);
    int o = 0;
    while (i < len && o < n) {
        uint32_t cp;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        cps[o++] = cp;
        i += k;
    }
    *out_len = o;
    return cps;
}

static char *sp_cps_to_utf8(const uint32_t *cps, int n) {
    size_t cap = (size_t)n * 4 + 1;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    size_t o = 0;
    for (int i = 0; i < n; i++) {
        char buf[8];
        size_t k = ll_utf8_encode(cps[i], buf);
        memcpy(out + o, buf, k);
        o += k;
    }
    out[o] = '\0';
    return out;
}

static int sp_decode_partial(const uint8_t *buf, int len, uint32_t *out) {
    if (len <= 0) return 0;
    uint8_t b0 = buf[0];
    int need;
    uint32_t cp;
    if (b0 < 0x80) {
        need = 1;
        cp = b0;
    } else if ((b0 & 0xE0) == 0xC0) {
        need = 2;
        cp = b0 & 0x1F;
    } else if ((b0 & 0xF0) == 0xE0) {
        need = 3;
        cp = b0 & 0x0F;
    } else if ((b0 & 0xF8) == 0xF0) {
        need = 4;
        cp = b0 & 0x07;
    } else {
        return 0;
    }
    if (len < need) return 0;
    for (int i = 1; i < need; i++) {
        if ((buf[i] & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (buf[i] & 0x3F);
    }
    *out = cp;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Metadata parsing                                                   */
/* ------------------------------------------------------------------ */

static int sp_add_eq(ll_speller *sp, uint32_t from, uint32_t to) {
    if (sp->n_eq == sp->cap_eq) {
        size_t nc = sp->cap_eq ? sp->cap_eq * 2 : 16;
        sp_eq *ni = (sp_eq *)realloc(sp->eq, nc * sizeof(sp_eq));
        if (!ni) return -1;
        sp->eq = ni;
        sp->cap_eq = nc;
    }
    sp->eq[sp->n_eq].from = from;
    sp->eq[sp->n_eq].to = to;
    sp->n_eq++;
    return 0;
}

static uint8_t sp_hash2(uint32_t a, uint32_t b) { return (uint8_t)(a * 31 + b); }

static int sp_add_one(ll_speller *sp, uint32_t target, const char *stripped, int sa, int ea) {
    int klen = 0;
    uint32_t *key = sp_cps_from_utf8(stripped, &klen);
    if (!key) return -1;
    if (sp->n_one == sp->cap_one) {
        size_t nc = sp->cap_one ? sp->cap_one * 2 : 16;
        sp_any_one *ni = (sp_any_one *)realloc(sp->one, nc * sizeof(sp_any_one));
        if (!ni) {
            free(key);
            return -1;
        }
        sp->one = ni;
        sp->cap_one = nc;
    }
    sp_any_one *p = &sp->one[sp->n_one++];
    p->target = target;
    sp->one_seen[sp_hash2(0, target)] = 1;
    p->key = key;
    p->key_len = klen;
    p->start_anchor = sa;
    p->end_anchor = ea;
    return 0;
}

static int sp_add_two(ll_speller *sp, uint32_t t0, uint32_t t1, const char *stripped, int sa, int ea) {
    int klen = 0;
    uint32_t *key = sp_cps_from_utf8(stripped, &klen);
    if (!key) return -1;
    if (sp->n_two == sp->cap_two) {
        size_t nc = sp->cap_two ? sp->cap_two * 2 : 16;
        sp_any_two *ni = (sp_any_two *)realloc(sp->two, nc * sizeof(sp_any_two));
        if (!ni) {
            free(key);
            return -1;
        }
        sp->two = ni;
        sp->cap_two = nc;
    }
    sp_any_two *p = &sp->two[sp->n_two++];
    p->target[0] = t0;
    p->target[1] = t1;
    sp->two_seen[sp_hash2(t0, t1)] = 1;
    p->key = key;
    p->key_len = klen;
    p->start_anchor = sa;
    p->end_anchor = ea;
    return 0;
}

static int sp_add_rest(ll_speller *sp, const char *stripped, const char *val, int sa, int ea) {
    if (sp->n_rest == sp->cap_rest) {
        size_t nc = sp->cap_rest ? sp->cap_rest * 2 : 16;
        sp_rest *ni = (sp_rest *)realloc(sp->rest, nc * sizeof(sp_rest));
        if (!ni) return -1;
        sp->rest = ni;
        sp->cap_rest = nc;
    }
    sp_rest *p = &sp->rest[sp->n_rest++];
    p->stripped = strdup(stripped);
    p->val = strdup(val);
    p->start_anchor = sa;
    p->end_anchor = ea;
    return 0;
}

static void sp_parse_pair_entry(ll_speller *sp, const char *entry) {
    while (*entry && isspace((unsigned char)*entry)) entry++;
    size_t len = strlen(entry);
    while (len > 0 && isspace((unsigned char)entry[len - 1])) len--;
    if (len == 0) return;
    char *seg = strndup(entry, len);
    if (!seg) return;
    char *spc = strchr(seg, ' ');
    if (!spc) {
        free(seg);
        return;
    }
    *spc = '\0';
    char *key = seg;
    char *val = spc + 1;
    while (*val && isspace((unsigned char)*val)) val++;
    size_t vl = strlen(val);
    while (vl > 0 && isspace((unsigned char)val[vl - 1])) val[--vl] = '\0';
    /* Hunspell REP convention: _ means space. */
    for (char *p = key; *p; p++)
        if (*p == '_') *p = ' ';
    for (char *p = val; *p; p++)
        if (*p == '_') *p = ' ';
    int sa = key[0] == '^';
    int ea = vl > 0 && val[vl - 1] == '$';
    const char *stripped = key + (sa ? 1 : 0);
    size_t sl = strlen(stripped);
    char *stripped_buf = NULL;
    if (ea && sl > 0) {
        stripped_buf = strndup(stripped, sl - 1);
        stripped = stripped_buf;
    }
    int vcps = sp_cp_len(val);
    if (vcps == 1) {
        int n = 0;
        uint32_t *c = sp_cps_from_utf8(val, &n);
        if (c && n == 1) sp_add_one(sp, c[0], stripped, sa, ea);
        free(c);
    } else if (vcps == 2) {
        int n = 0;
        uint32_t *c = sp_cps_from_utf8(val, &n);
        if (c && n == 2) sp_add_two(sp, c[0], c[1], stripped, sa, ea);
        free(c);
    } else {
        sp_add_rest(sp, stripped, val, sa, ea);
    }
    free(stripped_buf);
    free(seg);
}

static void sp_parse_pairs_list(ll_speller *sp, const char *value) {
    const char *p = value;
    while (*p) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        char *entry = strndup(p, len);
        if (entry) {
            sp_parse_pair_entry(sp, entry);
            free(entry);
        }
        if (!comma) break;
        p = comma + 1;
    }
}

static void sp_parse_equiv_list(ll_speller *sp, const char *value) {
    const char *p = value;
    while (*p) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        char *entry = strndup(p, len);
        if (entry) {
            char *e = entry;
            while (*e && isspace((unsigned char)*e)) e++;
            size_t l = strlen(e);
            while (l > 0 && isspace((unsigned char)e[l - 1])) e[--l] = '\0';
            char *spc = strchr(e, ' ');
            if (spc) {
                *spc = '\0';
                char *v = spc + 1;
                while (*v && isspace((unsigned char)*v)) v++;
                int nl = 0, nr = 0;
                uint32_t *lc = sp_cps_from_utf8(e, &nl);
                uint32_t *rc = sp_cps_from_utf8(v, &nr);
                if (lc && rc && nl == 1 && nr == 1) sp_add_eq(sp, lc[0], rc[0]);
                free(lc);
                free(rc);
            }
            free(entry);
        }
        if (!comma) break;
        p = comma + 1;
    }
}

static int sp_parse_bool(const char *v) {
    while (*v && isspace((unsigned char)*v)) v++;
    return strncasecmp(v, "true", 4) == 0;
}

static uint32_t sp_iso8859_15_byte_to_cp(unsigned char b) {
    switch (b) {
        case 0xA4: return 0x20AC;
        case 0xA6: return 0x0160;
        case 0xA8: return 0x0161;
        case 0xB4: return 0x017D;
        case 0xB8: return 0x017E;
        case 0xBC: return 0x0152;
        case 0xBD: return 0x0153;
        case 0xBE: return 0x0178;
        default: return b;
    }
}

static int sp_cp_to_iso8859_15(uint32_t cp, unsigned char *out) {
    switch (cp) {
        case 0x20AC: *out = 0xA4; return 1;
        case 0x0160: *out = 0xA6; return 1;
        case 0x0161: *out = 0xA8; return 1;
        case 0x017D: *out = 0xB4; return 1;
        case 0x017E: *out = 0xB8; return 1;
        case 0x0152: *out = 0xBC; return 1;
        case 0x0153: *out = 0xBD; return 1;
        case 0x0178: *out = 0xBE; return 1;
        default: break;
    }
    if (cp <= 0xFF) {
        unsigned char b = (unsigned char)cp;
        switch (b) {
            case 0xA4: case 0xA6: case 0xA8: case 0xB4:
            case 0xB8: case 0xBC: case 0xBD: case 0xBE:
                return 0;
            default:
                *out = b;
                return 1;
        }
    }
    return 0;
}

static char *sp_utf8_to_iso8859_15(const char *s) {
    size_t n = strlen(s);
    char *out = (char *)malloc(n + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < n;) {
        uint32_t cp = 0;
        size_t sz = ll_utf8_decode(s + i, &cp);
        if (sz == 0) { free(out); return NULL; }
        unsigned char b = 0;
        if (!sp_cp_to_iso8859_15(cp, &b)) { free(out); return NULL; }
        out[o++] = (char)b;
        i += sz;
    }
    out[o] = '\0';
    return out;
}

/* \\uXXXX of a Java properties file, in place. */
static void sp_unescape(char *s) {
    char *o = s;
    while (*s) {
        unsigned cp = 0;
        size_t n = 0;
        if (s[0] == '\\' && s[1] == 'u' && strspn(s + 2, "0123456789abcdefABCDEF") >= 4 && sscanf(s + 2, "%4x", &cp) == 1)
            n = ll_utf8_encode(cp, o); /* at most three bytes for the six of the escape */
        if (n > 0) {
            o += n;
            s += 6;
        } else {
            *o++ = *s++;
        }
    }
    *o = '\0';
}

static int sp_load_metadata(ll_speller *sp, const char *info_path, char *err, size_t errsz) {
    char *content = NULL;
    if (ll_read_file(info_path, &content, NULL, err, errsz) != 0) return -1;
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        while (*line && isspace((unsigned char)*line)) line++;
        size_t l = strlen(line);
        while (l > 0 && isspace((unsigned char)line[l - 1])) line[--l] = '\0';
        if (!*line || *line == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = line;
        char *val = eq + 1;
        while (*key && isspace((unsigned char)*key)) key++;
        while (*val && isspace((unsigned char)*val)) val++;
        size_t kl = strlen(key);
        while (kl > 0 && isspace((unsigned char)key[kl - 1])) key[--kl] = '\0';
        sp_unescape(val);
        if (strcmp(key, "fsa.dict.separator") == 0) {
            if (*val) sp->separator = *val;
        } else if (strcmp(key, "fsa.dict.encoding") == 0) {
            sp->encoding_iso8859_15 =
                (strncasecmp(val, "iso-8859-15", 11) == 0 ||
                 strncasecmp(val, "iso8859-15", 10) == 0);
        } else if (strcmp(key, "fsa.dict.frequency-included") == 0) {
            sp->frequency_included = sp_parse_bool(val);
        } else if (strcmp(key, "fsa.dict.speller.ignore-diacritics") == 0) {
            sp->ignore_diacritics = sp_parse_bool(val);
        } else if (strcmp(key, "fsa.dict.speller.convert-case") == 0) {
            sp->convert_case = sp_parse_bool(val);
        } else if (strcmp(key, "fsa.dict.speller.ignore-punctuation") == 0) {
            sp->ignore_punctuation = sp_parse_bool(val);
        } else if (strcmp(key, "fsa.dict.speller.ignore-numbers") == 0) {
            sp->ignore_numbers = sp_parse_bool(val);
        } else if (strcmp(key, "fsa.dict.speller.ignore-camel-case") == 0) {
            sp->ignore_camel_case = sp_parse_bool(val);
        } else if (strcmp(key, "fsa.dict.speller.ignore-all-uppercase") == 0) {
            sp->ignore_all_uppercase = sp_parse_bool(val);
        } else if (strcmp(key, "fsa.dict.speller.runon-words") == 0) {
            sp->run_on_words = sp_parse_bool(val);
        } else if (strcmp(key, "fsa.dict.speller.equivalent-chars") == 0) {
            sp_parse_equiv_list(sp, val);
        } else if (strcmp(key, "fsa.dict.speller.replacement-pairs") == 0) {
            sp_parse_pairs_list(sp, val);
        }
    }
    free(content);
    return 0;
}

static void sp_folds_init(void);
static int sp_is_in_plain(const ll_speller *sp, const char *word);
static once_flag sp_folds_once = ONCE_FLAG_INIT;

ll_speller *ll_speller_new(const char *dict_path, const char *info_path, char *err, size_t errsz) {
    ll_speller *sp = (ll_speller *)calloc(1, sizeof(ll_speller));
    if (!sp) {
        ll_set_error(err, errsz, "out of memory");
        return NULL;
    }
    call_once(&sp_folds_once, sp_folds_init);
    ll_strmap_init(&sp->plain_words);
    sp->separator = '_';
    /* Morfologik DictionaryMetadata defaults: all boolean speller flags are true
     * unless the .info file overrides them. */
    sp->convert_case = 1;
    sp->ignore_punctuation = 1;
    sp->ignore_numbers = 1;
    sp->ignore_camel_case = 1;
    sp->ignore_all_uppercase = 1;
    sp->ignore_diacritics = 1;
    sp->run_on_words = 1;
    if (ll_fsa_load(dict_path, &sp->fsa, err, errsz) != 0) {
        ll_strmap_free(&sp->plain_words, NULL);
        free(sp);
        return NULL;
    }
    if (sp_load_metadata(sp, info_path, err, errsz) != 0) {
        ll_speller_free(sp);
        return NULL;
    }
    return sp;
}

ll_speller *ll_speller_new_empty(char *err, size_t errsz) {
    ll_speller *sp = (ll_speller *)calloc(1, sizeof(ll_speller));
    if (!sp) {
        ll_set_error(err, errsz, "out of memory");
        return NULL;
    }
    call_once(&sp_folds_once, sp_folds_init);
    ll_strmap_init(&sp->plain_words);
    sp->separator = '_';
    sp->convert_case = 1;
    return sp;
}

int ll_speller_knows(const ll_speller *sp, const char *word) {
    return sp && sp->n_plain > 0 && word && *word && !ll_speller_is_misspelled(sp, word);
}

void ll_speller_free(ll_speller *sp) {
    if (!sp) return;
    ll_fsa_free(&sp->fsa);
    free(sp->eq);
    for (size_t i = 0; i < sp->n_one; i++) free(sp->one[i].key);
    free(sp->one);
    for (size_t i = 0; i < sp->n_two; i++) free(sp->two[i].key);
    free(sp->two);
    for (size_t i = 0; i < sp->n_rest; i++) {
        free(sp->rest[i].stripped);
        free(sp->rest[i].val);
    }
    free(sp->rest);
    ll_strmap_free(&sp->plain_words, NULL);
    for (size_t i = 0; i < sp->n_plain; i++) free(sp->plain_list[i]);
    free(sp->plain_list);
    free(sp->plain_lcp);
    free(sp);
}

static int sp_plain_add_raw(ll_speller *sp, const char *word) {
    if (!sp || !word || !*word) return 0;
    if (ll_strmap_get(&sp->plain_words, word)) return 0;
    if (sp->n_plain == sp->cap_plain) {
        size_t nc = sp->cap_plain ? sp->cap_plain * 2 : 256;
        char **ni = (char **)realloc(sp->plain_list, nc * sizeof(char *));
        if (!ni) return -1;
        sp->plain_list = ni;
        sp->cap_plain = nc;
    }
    char *copy = strdup(word);
    if (!copy) return -1;
    if (ll_strmap_put(&sp->plain_words, word, (void *)1, NULL) != 0) {
        free(copy);
        return -1;
    }
    sp->plain_list[sp->n_plain++] = copy;
    return 0;
}

static int sp_plain_cmp(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

static int sp_cps_into(const char *s, uint32_t *out, int max);

static uint8_t sp_common_prefix(const char *a, const char *b) {
    uint32_t x[SP_MAX_WORD_LENGTH], y[SP_MAX_WORD_LENGTH];
    int nx = sp_cps_into(a, x, SP_MAX_WORD_LENGTH), ny = sp_cps_into(b, y, SP_MAX_WORD_LENGTH), n = 0;
    while (n < nx && n < ny && x[n] == y[n]) n++;
    return (uint8_t)n;
}

static void sp_plain_sort(ll_speller *sp) {
    if (!sp) return;
    if (sp->n_plain > 1) qsort(sp->plain_list, sp->n_plain, sizeof(char *), sp_plain_cmp);
    free(sp->plain_lcp);
    sp->plain_lcp = sp->n_plain ? (uint8_t *)calloc(sp->n_plain, 1) : NULL;
    for (size_t i = 1; sp->plain_lcp && i < sp->n_plain; i++)
        sp->plain_lcp[i] = sp_common_prefix(sp->plain_list[i - 1], sp->plain_list[i]);
}

int ll_speller_add_plain_word(ll_speller *sp, const char *word) {
    int rc = sp_plain_add_raw(sp, word);
    if (rc == 0) sp_plain_sort(sp);
    return rc;
}

int ll_speller_remove_plain_word(ll_speller *sp, const char *word) {
    if (!sp || !word || !*word) return 0;
    if (!ll_strmap_get(&sp->plain_words, word)) return 0;
    for (size_t i = 0; i < sp->n_plain; i++) {
        if (strcmp(sp->plain_list[i], word) == 0) {
            free(sp->plain_list[i]);
            memmove(&sp->plain_list[i], &sp->plain_list[i + 1],
                    (sp->n_plain - i - 1) * sizeof(char *));
            uint8_t *lcp = sp->plain_lcp;
            if (lcp) {
                if (i + 1 < sp->n_plain && lcp[i] < lcp[i + 1]) lcp[i + 1] = lcp[i];
                memmove(&lcp[i], &lcp[i + 1], sp->n_plain - i - 1);
            }
            sp->n_plain--;
            break;
        }
    }
    ll_strmap_remove(&sp->plain_words, word);
    return 1;
}

int ll_speller_check_word(const ll_speller *sp, const char *word) {
    if (!sp || !word) return 0;
    if (sp->lang && sp->lang->spelling) return ll_spelling_check_word(sp->lang, word);
    return ll_speller_is_misspelled(sp, word);
}

int ll_speller_suggest_words(const ll_speller *sp, const char *word, ll_strvec *out) {
    if (!sp || !word || !out) return 0;
    if (sp->lang && sp->lang->spelling) return ll_spelling_suggestions(sp->lang, word, out);
    ll_weighted_vec wv = {0};
    ll_speller_get_suggestions(sp, word, 2, &wv);
    for (size_t i = 0; i < wv.n; i++) ll_strvec_push(out, wv.items[i].word);
    ll_weighted_vec_free(&wv);
    return 0;
}

/* The caller sorts the lists. */
static int sp_add_personal_raw(ll_speller *sp, const char *word) {
    ll_speller *personal = sp->lang ? sp->lang->personal : NULL;
    if (personal && personal != sp && !sp_is_in_plain(sp, word) && sp_plain_add_raw(personal, word) != 0)
        return -1;
    if (sp_plain_add_raw(sp, word) != 0) return -1;
    if (sp->lang && sp->lang->spelling) ll_spelling_remove_prohibit_word(sp->lang, word);
    return 0;
}

static void sp_sort_personal(ll_speller *sp) {
    ll_speller *personal = sp->lang ? sp->lang->personal : NULL;
    if (personal && personal != sp) sp_plain_sort(personal);
    sp_plain_sort(sp);
}

int ll_speller_add_personal_word(ll_speller *sp, const char *word) {
    if (!sp || !word || !*word) return -1;
    int rc = sp_add_personal_raw(sp, word);
    sp_sort_personal(sp);
    return rc;
}

int ll_speller_remove_personal_word(ll_speller *sp, const char *word) {
    if (!sp || !word || !*word) return -1;
    ll_speller *personal = sp->lang ? sp->lang->personal : NULL;
    int in_personal = personal && personal != sp && sp_is_in_plain(personal, word);
    if (personal && personal != sp) ll_speller_remove_plain_word(personal, word);
    if (personal == sp || !personal || in_personal) ll_speller_remove_plain_word(sp, word);
    return 0;
}

static int sp_ensure_parent_dirs(const char *path) {
#if defined(_WIN32)
    (void)path;
    return 0;
#else
    if (!path || !*path) return -1;
    char *copy = strdup(path);
    if (!copy) return -1;
    for (char *p = copy + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(copy, 0777) != 0 && errno != EEXIST) {
            free(copy);
            return -1;
        }
        *p = '/';
    }
    free(copy);
    return 0;
#endif
}

/* The word of a line of the user dictionary, or NULL for a comment or a blank
 * line. A '#' is only a comment at the beginning: "C#" is a word. */
static char *sp_user_line_word(char *line) {
    while (isspace((unsigned char)*line)) line++;
    size_t n = strlen(line);
    while (n > 0 && isspace((unsigned char)line[n - 1])) line[--n] = '\0';
    return *line && *line != '#' ? line : NULL;
}

int ll_speller_user_word_is_storable(const char *word) {
    size_t n = strlen(word);
    return n > 0 && word[0] != '#' && !strpbrk(word, "\r\n") && !isspace((unsigned char)word[0]) &&
           !isspace((unsigned char)word[n - 1]);
}

/* The contents of the file with the word added or removed: comments, order and
 * the words of other programs stay. Returns 1 if nothing changes, -1 without
 * memory. */
static int sp_edit_user_words(const char *old, const char *word, int add, char **out, size_t *out_len) {
    size_t old_len = strlen(old), n = 0;
    int found = 0;
    char *buf = (char *)malloc(old_len + strlen(word) + 3);
    if (!buf) return -1;
    for (const char *p = old; *p;) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) + 1 : strlen(p);
        char *line = strndup(p, len);
        if (!line) {
            free(buf);
            return -1;
        }
        const char *w = sp_user_line_word(line);
        int same = w && strcmp(w, word) == 0;
        free(line);
        if (same) found = 1;
        if (!same || add) {
            memcpy(buf + n, p, len);
            n += len;
        }
        p += len;
    }
    if (found == add) {
        free(buf);
        return 1;
    }
    if (add) {
        if (n > 0 && buf[n - 1] != '\n') buf[n++] = '\n';
        size_t len = strlen(word);
        memcpy(buf + n, word, len);
        n += len;
        buf[n++] = '\n';
    }
    *out = buf;
    *out_len = n;
    return 0;
}

#if defined(_WIN32)
static int sp_update_user_file(const char *path, const char *word, int add, char *err, size_t errsz) {
    char *old = NULL, *text = NULL, *tmp = NULL;
    size_t len = 0;
    FILE *probe = fopen(path, "rb");
    if (probe) {
        fclose(probe);
        if (ll_read_file(path, &old, NULL, err, errsz) != 0) return -1;
    }
    int rc = sp_edit_user_words(old ? old : "", word, add, &text, &len);
    free(old);
    if (rc > 0) return 0;
    int ok = rc == 0 && (tmp = (char *)malloc(strlen(path) + 5)) != NULL;
    if (ok) {
        sprintf(tmp, "%s.tmp", path);
        FILE *f = fopen(tmp, "wb");
        ok = f && fwrite(text, 1, len, f) == len;
        if (f && fclose(f) != 0) ok = 0;
        if (ok) {
            remove(path);
            ok = rename(tmp, path) == 0;
        }
        if (!ok) remove(tmp);
    }
    if (!ok) ll_set_error(err, errsz, "cannot write %s", path);
    free(tmp);
    free(text);
    return ok ? 0 : -1;
}
#else
static char *sp_read_fd(int fd, size_t size) {
    char *buf = (char *)malloc(size + 1);
    size_t got = 0;
    while (buf && got < size) {
        ssize_t r = pread(fd, buf + got, size - got, (off_t)got);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) {
            free(buf);
            return NULL;
        }
        if (r == 0) break;
        got += (size_t)r;
    }
    if (buf) buf[got] = '\0';
    return buf;
}

static int sp_write_fd(int fd, const char *s, size_t n) {
    while (n > 0) {
        ssize_t w = write(fd, s, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        s += w;
        n -= (size_t)w;
    }
    return 0;
}

/* Opens the file, or creates it, and locks it. Another program can replace it
 * between the two steps: the lock counts only on the file that has the name. */
static int sp_open_locked(const char *path, struct stat *st) {
    for (int i = 0; i < 100; i++) {
        struct stat now;
        int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
        if (fd < 0) return -1;
        while (flock(fd, LOCK_EX) != 0 && errno == EINTR) {
        }
        if (fstat(fd, st) == 0 && S_ISREG(st->st_mode) && stat(path, &now) == 0 &&
            now.st_ino == st->st_ino && now.st_dev == st->st_dev)
            return fd;
        close(fd);
    }
    return -1;
}

static int sp_update_user_file(const char *path, const char *word, int add, char *err, size_t errsz) {
    struct stat st;
    char *old = NULL, *text = NULL, *real = NULL, *tmp = NULL;
    size_t len = 0;
    int rc = -1;
    if (sp_ensure_parent_dirs(path) != 0) {
        ll_set_error(err, errsz, "cannot create directory for %s", path);
        return -1;
    }
    int fd = sp_open_locked(path, &st);
    if (fd < 0) {
        ll_set_error(err, errsz, "cannot write %s", path);
        return -1;
    }
    old = sp_read_fd(fd, (size_t)st.st_size);
    int edit = old ? sp_edit_user_words(old, word, add, &text, &len) : -1;
    if (edit > 0) rc = 0;
    /* The file that a symbolic link points to is replaced, not the link. */
    if (edit == 0 && (real = realpath(path, NULL)) && (tmp = (char *)malloc(strlen(real) + 5))) {
        sprintf(tmp, "%s.tmp", real);
        int out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        int ok = out >= 0 && fchmod(out, st.st_mode & 07777) == 0 && sp_write_fd(out, text, len) == 0;
        if (out >= 0 && close(out) != 0) ok = 0;
        if (ok && rename(tmp, real) == 0) rc = 0;
        else if (out >= 0) unlink(tmp);
    }
    if (rc != 0) ll_set_error(err, errsz, "cannot write %s", path);
    free(tmp);
    free(real);
    free(text);
    free(old);
    close(fd);
    return rc;
}
#endif

int ll_speller_set_user_dictionary_internal(ll_speller *sp, const char *path, char *err,
                                            size_t errsz) {
    if (!sp || !sp->lang) {
        ll_set_error(err, errsz, "speller has no language");
        return -1;
    }
    ll_language *lang = sp->lang;
    if (!path || !*path) {
        free(lang->user_dictionary_path);
        lang->user_dictionary_path = NULL;
        return 0;
    }
    char *content = NULL;
    char read_err[256] = {0};
    int has_file = 0;
#if defined(_WIN32)
    FILE *probe = fopen(path, "rb");
    if (probe) {
        has_file = 1;
        fclose(probe);
    } else if (errno != ENOENT) {
        ll_set_error(err, errsz, "cannot open %s", path);
        return -1;
    }
#else
    struct stat st;
    if (stat(path, &st) == 0) {
        if (!S_ISREG(st.st_mode)) {
            ll_set_error(err, errsz, "%s is not a regular file", path);
            return -1;
        }
        has_file = 1;
    } else if (errno != ENOENT) {
        ll_set_error(err, errsz, "cannot access %s", path);
        return -1;
    }
#endif
    if (has_file) {
        if (ll_read_file(path, &content, NULL, read_err, sizeof(read_err)) != 0) {
            ll_set_error(err, errsz, "%s", read_err[0] ? read_err : "cannot read user dictionary");
            return -1;
        }
        char *save = NULL;
        int rc = 0;
        for (char *line = strtok_r(content, "\n", &save); line && rc == 0; line = strtok_r(NULL, "\n", &save)) {
            const char *word = sp_user_line_word(line);
            if (word) rc = sp_add_personal_raw(sp, word);
        }
        sp_sort_personal(sp);
        if (rc != 0) {
            free(content);
            ll_set_error(err, errsz, "out of memory");
            return -1;
        }
        free(content);
    }
    char *copy = strdup(path);
    if (!copy) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    free(lang->user_dictionary_path);
    lang->user_dictionary_path = copy;
    return 0;
}

int ll_speller_update_user_dictionary_internal(ll_speller *sp, const char *word, int add, char *err,
                                               size_t errsz) {
    if (!sp || !sp->lang || !sp->lang->user_dictionary_path) return 0;
    return sp_update_user_file(sp->lang->user_dictionary_path, word, add, err, errsz);
}

size_t ll_speller_user_word_count_internal(const ll_speller *sp) {
    if (!sp || !sp->lang || !sp->lang->personal) return 0;
    return sp->lang->personal->n_plain;
}

const char *ll_speller_user_word_internal(const ll_speller *sp, size_t index) {
    if (!sp || !sp->lang || !sp->lang->personal) return NULL;
    if (index >= sp->lang->personal->n_plain) return NULL;
    return sp->lang->personal->plain_list[index];
}

int ll_speller_add_ignore(const ll_speller *sp, const char *word) {
    if (!sp || !sp->lang || !sp->lang->spelling) return -1;
    return ll_spelling_add_ignore_word(sp->lang, word);
}

int ll_speller_remove_ignore(const ll_speller *sp, const char *word) {
    if (!sp || !sp->lang || !sp->lang->spelling) return -1;
    return ll_spelling_remove_ignore_word(sp->lang, word);
}

int ll_speller_add_prohibit(const ll_speller *sp, const char *word) {
    if (!sp || !sp->lang || !sp->lang->spelling) return -1;
    return ll_spelling_add_prohibit_word(sp->lang, word);
}

int ll_speller_remove_prohibit(const ll_speller *sp, const char *word) {
    if (!sp || !sp->lang || !sp->lang->spelling) return -1;
    return ll_spelling_remove_prohibit_word(sp->lang, word);
}

int ll_speller_add_words_file(ll_speller *sp, const char *path, ll_language *lang,
                              char *err, size_t errsz) {
    if (!sp || !path) return 0;
    char *content = NULL;
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) {
        /* Optional spelling lists may be absent. */
        if (err && errsz) err[0] = '\0';
        return 0;
    }
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\r' || isspace((unsigned char)line[l - 1]))) line[--l] = '\0';
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p || *p == '#') continue;
        if (lang && lang->ops && lang->ops->expand_spelling_line) {
            p[strcspn(p, "#")] = '\0';
            ll_strvec words = {0};
            lang->ops->expand_spelling_line(lang, p, &words);
            for (size_t i = 0; i < words.n; i++) {
                size_t wl = strlen(words.items[i]);
                while (wl > 0 && isspace((unsigned char)words.items[i][wl - 1])) words.items[i][--wl] = '\0';
                sp_plain_add_raw(sp, words.items[i]);
            }
            ll_strvec_free(&words);
            continue;
        }
        char *prepared = NULL;
        if (lang && lang->ops && lang->ops->prepare_spelling_line)
            prepared = lang->ops->prepare_spelling_line(lang, p);
        else
            prepared = strdup(p);
        if (!prepared) continue;
        char *q = prepared;
        while (*q && isspace((unsigned char)*q)) q++;
        if (*q && *q != '#') {
            char *hash = strchr(q, '#');
            if (hash) *hash = '\0';
            size_t ql = strlen(q);
            while (ql > 0 && isspace((unsigned char)q[ql - 1])) q[--ql] = '\0';
            if (ql > 0) sp_plain_add_raw(sp, q);
        }
        free(prepared);
    }
    free(content);
    sp_plain_sort(sp);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Dictionary lookups                                                 */
/* ------------------------------------------------------------------ */

static int sp_is_in_dictionary(const ll_speller *sp, const char *word) {
    if (!word || !*word) return 0;
    if (strchr(word, sp->separator)) return 0;
    char *encoded = NULL;
    const char *lookup = word;
    if (sp->encoding_iso8859_15) {
        encoded = sp_utf8_to_iso8859_15(word);
        if (!encoded) return 0;
        lookup = encoded;
    }
    const ll_fsa *f = &sp->fsa;
    size_t node = ll_fsa_root(f);
    if (node == 0) { free(encoded); return 0; }
    size_t last_arc = 0;
    for (const unsigned char *p = (const unsigned char *)lookup; *p; p++) {
        if (node == 0) { free(encoded); return 0; }
        size_t arc = ll_fsa_get_arc(f, node, *p);
        if (arc == 0) { free(encoded); return 0; }
        last_arc = arc;
        node = ll_fsa_end_node(f, arc);
    }
    int found = 0;
    if (last_arc && ll_fsa_arc_final(f, last_arc)) found = 1;
    else if (node != 0) {
        size_t sep_arc = ll_fsa_get_arc(f, node, (uint8_t)sp->separator);
        if (sep_arc != 0 && !ll_fsa_arc_final(f, sep_arc)) found = 1;
    }
    free(encoded);
    return found;
}

static int sp_is_in_plain(const ll_speller *sp, const char *word) {
    if (!word || !*word || sp->plain_words.cap == 0) return 0;
    return ll_strmap_get(&sp->plain_words, word) != NULL;
}

static int sp_is_in_dictionary_any(const ll_speller *sp, const char *word) {
    return sp_is_in_dictionary(sp, word) || sp_is_in_plain(sp, word);
}

static int sp_get_frequency(const ll_speller *sp, const char *word) {
    if (!sp->frequency_included || !word || !*word) return 0;
    if (strchr(word, sp->separator)) return 0;
    char *encoded = NULL;
    const char *lookup = word;
    if (sp->encoding_iso8859_15) {
        encoded = sp_utf8_to_iso8859_15(word);
        if (!encoded) return 0;
        lookup = encoded;
    }
    ll_bytes_vec tails;
    if (ll_fsa_lookup_encoded_sep(&sp->fsa, lookup, sp->separator, &tails) != 0) {
        free(encoded);
        return 0;
    }
    free(encoded);
    int freq = 0;
    if (tails.n > 0 && tails.items[0].len > 0) {
        freq = (int)tails.items[0].data[tails.items[0].len - 1] - 'A';
        if (freq < 0) freq = 0;
        if (freq >= SP_FREQ_RANGES) freq = SP_FREQ_RANGES - 1;
    }
    ll_bytes_vec_free(&tails);
    return freq;
}

static int sp_is_alphabetic_cp(uint32_t cp) {
    utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
    switch (cat) {
        case UTF8PROC_CATEGORY_LU: case UTF8PROC_CATEGORY_LL: case UTF8PROC_CATEGORY_LT:
        case UTF8PROC_CATEGORY_LM: case UTF8PROC_CATEGORY_LO: case UTF8PROC_CATEGORY_NL:
            return 1;
        default:
            return 0;
    }
}

static int sp_contains_no_digit(const char *s) {
    for (const char *p = s; *p;) {
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        if (cp >= '0' && cp <= '9') return 0;
        p += n;
    }
    return 1;
}

static int sp_is_mixed_case_str(const char *s) {
    return !ll_is_all_uppercase(s) && !ll_is_capitalized_word(s) && ll_is_not_all_lowercase(s);
}

static int sp_is_camel_case(const char *s) {
    if (!s || !*s) return 0;
    if (ll_is_all_uppercase(s) || ll_is_capitalized_word(s)) return 0;
    uint32_t c0 = 0, c1 = 0;
    size_t n0 = ll_utf8_decode(s, &c0);
    if (utf8proc_category((utf8proc_int32_t)c0) != UTF8PROC_CATEGORY_LU) return 0;
    if (s[n0]) {
        ll_utf8_decode(s + n0, &c1);
        if (utf8proc_category((utf8proc_int32_t)c1) != UTF8PROC_CATEGORY_LL) return 0;
    }
    return ll_is_not_all_lowercase(s);
}

int ll_speller_is_misspelled(const ll_speller *sp, const char *word) {
    if (!sp || !word) return 0;
    if (!*word) return 0;
    if (strcmp(word, "LanguageTool") == 0 || strcmp(word, "LanguageTooler") == 0) return 0;
    uint32_t first = 0;
    int cp_len = sp_cp_len(word);
    size_t n0 = ll_utf8_decode(word, &first);
    int is_alphabetic = cp_len != 1 || (n0 > 0 && sp_is_alphabetic_cp(first));
    if (!(sp->ignore_punctuation ? is_alphabetic : 1)) return 0;
    if (sp->ignore_numbers && !sp_contains_no_digit(word)) return 0;
    if (sp->ignore_camel_case && sp_is_camel_case(word)) return 0;
    if (sp->ignore_all_uppercase && is_alphabetic && ll_is_all_uppercase(word)) return 0;
    if (sp_is_in_dictionary_any(sp, word)) return 0;
    if (sp->convert_case) {
        char *lower = ll_utf8_tolower(word);
        if (lower) {
            int ok = 0;
            if (!sp_is_mixed_case_str(word)) {
                ok = sp_is_in_dictionary_any(sp, lower);
                if (!ok && ll_is_all_uppercase(word)) {
                    char *fu = ll_utf8_upper_first(lower);
                    if (fu) {
                        ok = sp_is_in_dictionary_any(sp, fu);
                        free(fu);
                    }
                }
            }
            free(lower);
            if (ok) return 0;
        }
    }
    if (sp->lang && sp == sp->lang->speller && sp->lang->regional &&
        ll_hunspell_spell(sp->lang->regional, word))
        return 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Oflazer edit distance search                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    int row_length;
    int column_height;
    int edit_distance;
    int *p;
} sp_hmatrix;

#define SP_HM_MAX_SIZE ((SP_MAX_WORD_LENGTH + 2) * (2 * SP_EDIT_DISTANCE + 3))

static void sp_hm_init(sp_hmatrix *hm, int distance, int max_length) {
    hm->row_length = max_length + 2;
    hm->column_height = 2 * distance + 3;
    hm->edit_distance = distance;
    int size = hm->row_length * hm->column_height;
    hm->p = (int *)calloc((size_t)size, sizeof(int));
    if (!hm->p) return;
    for (int i = 0; i < hm->row_length - distance - 1; i++) {
        hm->p[i] = distance + 1;
        hm->p[size - i - 1] = distance + 1;
    }
    for (int j = 0; j < 2 * distance + 1; j++) {
        hm->p[j * hm->row_length] = distance + 1 - j;
        int idx = (j + distance + 1) * hm->row_length + j;
        if (idx >= size) idx = size - 1;
        hm->p[idx] = j;
    }
}

static void sp_hm_free(sp_hmatrix *hm) {
    free(hm->p);
    hm->p = NULL;
}

static int sp_hm_get(const sp_hmatrix *hm, int i, int j) {
    int row = j - i + hm->edit_distance + 1;
    if (row < 0 || row >= hm->column_height || j < 0 || j >= hm->row_length) return hm->edit_distance + 1;
    return hm->p[row * hm->row_length + j];
}

static void sp_hm_set(sp_hmatrix *hm, int i, int j, int val) {
    int row = j - i + hm->edit_distance + 1;
    if (row < 0 || row >= hm->column_height || j < 0 || j >= hm->row_length) return;
    hm->p[row * hm->row_length + j] = val;
}

static int sp_is_letter_cp(uint32_t cp) {
    utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
    switch (cat) {
        case UTF8PROC_CATEGORY_LU: case UTF8PROC_CATEGORY_LL: case UTF8PROC_CATEGORY_LT:
        case UTF8PROC_CATEGORY_LM: case UTF8PROC_CATEGORY_LO: case UTF8PROC_CATEGORY_NL:
            return 1;
        default:
            return 0;
    }
}

static int sp_is_lower_cp(uint32_t cp) {
    return utf8proc_category((utf8proc_int32_t)cp) == UTF8PROC_CATEGORY_LL;
}

static uint32_t sp_nfd_base(uint32_t cp) {
    utf8proc_int32_t dst[8];
    int last_bound = 0;
    utf8proc_ssize_t n = utf8proc_decompose_char((utf8proc_int32_t)cp, dst, 8,
                                                 (utf8proc_option_t)UTF8PROC_DECOMPOSE, &last_bound);
    if (n > 0) return (uint32_t)dst[0];
    return cp;
}

/* What sp_are_equal() needs to know about a character. */
typedef struct {
    uint32_t base;  /* without diacritics */
    uint32_t lower; /* base in lowercase */
    char is_letter, is_lower; /* of base */
} sp_fold;

#define SP_N_FOLDS 0x250 /* Latin */
static sp_fold sp_folds[SP_N_FOLDS];

static sp_fold sp_fold_of(uint32_t cp) {
    sp_fold f;
    f.base = sp_nfd_base(cp);
    f.lower = (uint32_t)utf8proc_tolower((utf8proc_int32_t)f.base);
    f.is_letter = (char)sp_is_letter_cp(f.base);
    f.is_lower = (char)sp_is_lower_cp(f.base);
    return f;
}

static void sp_folds_init(void) {
    for (uint32_t cp = 0; cp < SP_N_FOLDS; cp++) sp_folds[cp] = sp_fold_of(cp);
}

static int sp_are_equal(const ll_speller *sp, uint32_t x, uint32_t y) {
    if (x == y) return 1;
    for (size_t i = 0; i < sp->n_eq; i++)
        if (sp->eq[i].from == x && sp->eq[i].to == y) return 1;
    if (!sp->ignore_diacritics) return 0;
    sp_fold a = x < SP_N_FOLDS ? sp_folds[x] : sp_fold_of(x);
    sp_fold b = y < SP_N_FOLDS ? sp_folds[y] : sp_fold_of(y);
    if (a.base == b.base) return 1;
    return sp->convert_case && a.is_letter && a.is_lower != b.is_lower && a.lower == b.lower;
}

/* Which characters of a word equal (sp_are_equal) a given one, remembered for
 * the last characters asked for: a search compares the same few many times. */
#define SP_EQ_SLOTS 128
typedef struct {
    const ll_speller *sp;
    const uint32_t *word;
    int word_len;
    struct {
        uint32_t cp;
        int set;
        uint64_t mask[2]; /* bit i: character i of the word */
    } slots[SP_EQ_SLOTS];
} sp_eq_cache;

static void sp_eq_cache_init(sp_eq_cache *c, const ll_speller *sp, const uint32_t *word, int word_len) {
    memset(c, 0, sizeof(*c));
    c->sp = sp;
    c->word = word;
    c->word_len = word_len;
}

static const uint64_t *sp_eq_mask(sp_eq_cache *c, uint32_t cp) {
    size_t k = cp % SP_EQ_SLOTS;
    uint64_t *mask = c->slots[k].mask;
    if (!c->slots[k].set || c->slots[k].cp != cp) {
        c->slots[k].set = 1;
        c->slots[k].cp = cp;
        mask[0] = mask[1] = 0;
        for (int i = 0; i < c->word_len; i++)
            if (sp_are_equal(c->sp, c->word[i], cp)) mask[i >> 6] |= UINT64_C(1) << (i & 63);
    }
    return mask;
}

static int sp_mask_has(const uint64_t *mask, int i) { return (int)(mask[i >> 6] >> (i & 63) & 1); }

typedef struct {
    char *word;
    int orig_dist;
    int sort_dist;
    size_t order;
} sp_cand;

typedef struct {
    sp_cand *items;
    size_t n, cap;
} sp_cand_vec;

static void sp_cand_vec_free(sp_cand_vec *v) {
    for (size_t i = 0; i < v->n; i++) free(v->items[i].word);
    free(v->items);
    v->items = NULL;
    v->n = v->cap = 0;
}

static void sp_add_candidate(const ll_speller *sp, sp_cand_vec *v, const char *word, int dist) {
    if (!word || !*word) return;
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 16;
        sp_cand *ni = (sp_cand *)realloc(v->items, nc * sizeof(sp_cand));
        if (!ni) return;
        v->items = ni;
        v->cap = nc;
    }
    sp_cand *c = &v->items[v->n];
    c->word = strdup(word);
    if (!c->word) return;
    c->orig_dist = dist;
    int freq = sp_get_frequency(sp, word);
    c->sort_dist = dist * SP_FREQ_RANGES + SP_FREQ_RANGES - freq - 1;
    c->order = v->n;
    v->n++;
}

typedef struct {
    const ll_speller *sp;
    sp_cand_vec *cands;
    sp_hmatrix hm;
    uint32_t word[SP_MAX_WORD_LENGTH];
    int word_len;
    uint32_t cand[SP_MAX_WORD_LENGTH];
    int effect_ed;
    sp_eq_cache eq;
} sp_search;

/* equal: sp_eq_mask() of s->cand[cand_index]. */
static int sp_ed(sp_search *s, const uint64_t *equal, int i, int j, int word_index, int cand_index) {
    int result;
    if (sp_mask_has(equal, word_index)) {
        result = sp_hm_get(&s->hm, i, j);
    } else if (word_index > 0 && cand_index > 0 &&
               s->word[word_index] == s->cand[cand_index - 1] &&
               s->word[word_index - 1] == s->cand[cand_index]) {
        int a = sp_hm_get(&s->hm, i - 1, j - 1);
        int b = sp_hm_get(&s->hm, i + 1, j);
        int c = sp_hm_get(&s->hm, i, j + 1);
        result = 1 + (a < b ? (a < c ? a : c) : (b < c ? b : c));
    } else {
        int a = sp_hm_get(&s->hm, i, j);
        int b = sp_hm_get(&s->hm, i + 1, j);
        int c = sp_hm_get(&s->hm, i, j + 1);
        result = 1 + (a < b ? (a < c ? a : c) : (b < c ? b : c));
    }
    sp_hm_set(&s->hm, i + 1, j + 1, result);
    return result;
}

static int sp_cuted(sp_search *s, const uint64_t *equal, int depth, int word_index, int cand_index) {
    int l = depth - s->effect_ed;
    if (l < 0) l = 0;
    int u1 = s->word_len - 1 - (word_index - depth);
    int u2 = depth + s->effect_ed;
    int u = u1 < u2 ? u1 : u2;
    int min_ed = s->effect_ed + 1;
    int wi = word_index + l - depth;
    for (int i = l; i <= u; i++, wi++) {
        int d = sp_ed(s, equal, i, depth, wi, cand_index);
        if (d < min_ed) min_ed = d;
    }
    return min_ed;
}

static int sp_match_any_to_one(sp_search *s, int word_index, int cand_index) {
    uint32_t target = s->cand[cand_index];
    if (!s->sp->one_seen[sp_hash2(0, target)]) return 0;
    for (size_t p = 0; p < s->sp->n_one; p++) {
        const sp_any_one *pat = &s->sp->one[p];
        if (pat->target != target) continue;
        if (pat->start_anchor && word_index != 0) continue;
        int i = 0;
        while (i < pat->key_len && (word_index + i) < s->word_len &&
               pat->key[i] == s->word[word_index + i])
            i++;
        if (i == pat->key_len) {
            if (pat->end_anchor && word_index + i != s->word_len) continue;
            return i;
        }
    }
    return 0;
}

static int sp_match_any_to_two(sp_search *s, int word_index, int cand_index) {
    if (cand_index <= 0 || cand_index >= SP_MAX_WORD_LENGTH || word_index <= 0) return 0;
    uint32_t two0 = s->cand[cand_index - 1];
    uint32_t two1 = s->cand[cand_index];
    if (!s->sp->two_seen[sp_hash2(two0, two1)]) return 0;
    for (size_t p = 0; p < s->sp->n_two; p++) {
        const sp_any_two *pat = &s->sp->two[p];
        if (pat->target[0] != two0 || pat->target[1] != two1) continue;
        if (pat->start_anchor && word_index - 1 != 0) continue;
        if (pat->key_len == 2 && word_index < s->word_len &&
            s->cand[cand_index - 1] == s->word[word_index - 1] &&
            s->cand[cand_index] == s->word[word_index])
            return 0;
        int i = 0;
        while (i < pat->key_len && (word_index - 1 + i) < s->word_len &&
               pat->key[i] == s->word[word_index - 1 + i])
            i++;
        if (i == pat->key_len) {
            if (pat->end_anchor && word_index - 1 + i != s->word_len) continue;
            return i;
        }
    }
    return 0;
}

static int sp_is_before_separator(const sp_search *s, size_t arc) {
    const ll_fsa *f = &s->sp->fsa;
    if (ll_fsa_arc_terminal(f, arc)) return 0;
    size_t end = ll_fsa_end_node(f, arc);
    if (end == 0) return 0;
    size_t arc1 = ll_fsa_get_arc(f, end, (uint8_t)s->sp->separator);
    return arc1 != 0 && !ll_fsa_arc_terminal(f, arc1);
}

static int sp_is_end_of_candidate(const sp_search *s, size_t arc, int word_index) {
    int ok = ll_fsa_arc_final(&s->sp->fsa, arc) || sp_is_before_separator(s, arc);
    if (!ok) return 0;
    int d = s->word_len - 1 - word_index;
    if (d < 0) d = -d;
    return d <= s->effect_ed;
}

static int sp_is_arc_not_terminal(const sp_search *s, size_t arc, int cand_index) {
    if (ll_fsa_arc_terminal(&s->sp->fsa, arc)) return 0;
    if (s->cand[cand_index] == (uint32_t)(unsigned char)s->sp->separator) return 0;
    return 1;
}

static void sp_find_repl(sp_search *s, int depth, size_t node, const uint8_t *prev_bytes, int prev_len,
                         int word_index, int cand_index) {
    const ll_fsa *f = &s->sp->fsa;
    for (size_t arc = ll_fsa_first_arc(f, node); arc != 0; arc = ll_fsa_next_arc(f, arc)) {
        uint8_t buf[8];
        uint32_t cp = 0;
        int dec = 1;
        if (s->sp->encoding_iso8859_15) {
            cp = sp_iso8859_15_byte_to_cp(ll_fsa_arc_label(f, arc));
        } else {
            if (prev_len > 6) continue;
            if (prev_len > 0) memcpy(buf, prev_bytes, (size_t)prev_len);
            buf[prev_len] = ll_fsa_arc_label(f, arc);
            int buflen = prev_len + 1;
            dec = sp_decode_partial(buf, buflen, &cp);
            if (dec == 0) {
                if (!ll_fsa_arc_terminal(f, arc)) {
                    sp_find_repl(s, depth, ll_fsa_end_node(f, arc), buf, buflen, word_index,
                                 cand_index);
                }
                continue;
            }
        }
        s->cand[cand_index] = cp;
        int length_replacement;
        if ((length_replacement = sp_match_any_to_two(s, word_index, cand_index)) > 0) {
            if (sp_is_end_of_candidate(s, arc, word_index)) {
                int dist = sp_hm_get(&s->hm, depth - 1, depth - 1);
                if (dist <= s->effect_ed) {
                    int extra = s->word_len - 1 - (word_index + length_replacement - 2);
                    if (extra < 0) extra = -extra;
                    dist += extra;
                    if (dist <= s->effect_ed) {
                        char *w = sp_cps_to_utf8(s->cand, cand_index + 1);
                        if (w) {
                            sp_add_candidate(s->sp, s->cands, w, dist);
                            free(w);
                        }
                    }
                }
            }
            if (sp_is_arc_not_terminal(s, arc, cand_index)) {
                int x = sp_hm_get(&s->hm, depth, depth);
                sp_hm_set(&s->hm, depth, depth, sp_hm_get(&s->hm, depth - 1, depth - 1));
                sp_find_repl(s, depth > 0 ? depth : 0, ll_fsa_end_node(f, arc), NULL, 0,
                             word_index + length_replacement - 1, cand_index + 1);
                sp_hm_set(&s->hm, depth, depth, x);
            }
        }
        if ((length_replacement = sp_match_any_to_one(s, word_index, cand_index)) > 0) {
            if (sp_is_end_of_candidate(s, arc, word_index)) {
                int dist = sp_hm_get(&s->hm, depth, depth);
                if (dist <= s->effect_ed) {
                    int extra = s->word_len - 1 - (word_index + length_replacement - 1);
                    if (extra < 0) extra = -extra;
                    dist += extra;
                    if (dist <= s->effect_ed) {
                        char *w = sp_cps_to_utf8(s->cand, cand_index + 1);
                        if (w) {
                            sp_add_candidate(s->sp, s->cands, w, dist);
                            free(w);
                        }
                    }
                }
            }
            if (sp_is_arc_not_terminal(s, arc, cand_index)) {
                sp_find_repl(s, depth, ll_fsa_end_node(f, arc), NULL, 0,
                             word_index + length_replacement, cand_index + 1);
            }
        }
        const uint64_t *equal = sp_eq_mask(&s->eq, cp);
        int cutv = sp_cuted(s, equal, depth, word_index, cand_index);
        if (cutv <= s->effect_ed) {
            if (sp_is_end_of_candidate(s, arc, word_index)) {
                int dist = sp_ed(s, equal, s->word_len - 1 - (word_index - depth), depth, s->word_len - 1,
                                 cand_index);
                if (dist <= s->effect_ed) {
                    char *w = sp_cps_to_utf8(s->cand, cand_index + 1);
                    if (w) {
                        sp_add_candidate(s->sp, s->cands, w, dist);
                        free(w);
                    }
                }
            }
            if (sp_is_arc_not_terminal(s, arc, cand_index)) {
                sp_find_repl(s, depth + 1, ll_fsa_end_node(f, arc), NULL, 0, word_index + 1,
                             cand_index + 1);
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* Replacement pairs with longer targets (getAllReplacements)         */
/* ------------------------------------------------------------------ */

static void sp_get_all_replacements(const ll_speller *sp, const char *str, int from_index,
                                    int level, ll_strvec *out) {
    if (level > SP_MAX_RECURSION_LEVEL) {
        ll_strvec_push(out, str);
        return;
    }
    int sel_index = INT_MAX;
    int sel_key_len = 0;
    const sp_rest *sel = NULL;
    size_t slen = strlen(str);
    for (size_t p = 0; p < sp->n_rest; p++) {
        const sp_rest *r = &sp->rest[p];
        int idx = -1;
        size_t kl = strlen(r->stripped);
        if (r->start_anchor && from_index > 0) continue;
        if (r->start_anchor) {
            if (strncmp(str, r->stripped, kl) == 0) idx = 0;
        } else if (r->end_anchor) {
            int expected = (int)slen - (int)kl;
            if (expected >= from_index && expected >= 0 && strcmp(str + expected, r->stripped) == 0)
                idx = expected;
        } else {
            if (from_index <= (int)slen) {
                const char *q = strstr(str + from_index, r->stripped);
                if (q) idx = (int)(q - str);
            }
        }
        if (idx > -1 && (idx < sel_index || (idx == sel_index && !((int)kl < sel_key_len)))) {
            sel_index = idx;
            sel_key_len = (int)kl;
            sel = r;
        }
    }
    if (!sel) {
        ll_strvec_push(out, str);
        return;
    }
    /* One branch without the replacement, and one for each of those of the key. */
    sp_get_all_replacements(sp, str, sel_index + sel_key_len, level + 1, out);
    for (size_t p = 0; p < sp->n_rest; p++) {
        const sp_rest *r = &sp->rest[p];
        if (r->start_anchor != sel->start_anchor || r->end_anchor != sel->end_anchor ||
            strcmp(r->stripped, sel->stripped) != 0)
            continue;
        const char *rep = r->val;
        size_t rl = strlen(rep);
        int start = from_index - (int)rl + 1;
        if (start < 0) start = 0;
        /* not where the replacement is already there (l -> l·l) */
        const char *indp = (start <= (int)slen) ? strstr(str + start, rep) : NULL;
        int ind = indp ? (int)(indp - str) : -1;
        if ((int)rl > sel_key_len && ind > -1 && (ind == sel_index || ind == sel_index - (int)rl + 1)) continue;
        size_t newlen = slen - (size_t)sel_key_len + rl;
        char *ns = (char *)malloc(newlen + 1);
        if (!ns) return;
        memcpy(ns, str, (size_t)sel_index);
        memcpy(ns + sel_index, rep, rl);
        memcpy(ns + sel_index + rl, str + sel_index + sel_key_len, slen - (size_t)sel_index - (size_t)sel_key_len + 1);
        sp_get_all_replacements(sp, ns, sel_index + (int)rl, level + 1, out);
        free(ns);
    }
}

/* ------------------------------------------------------------------ */
/* Public findSimilarWords                                            */
/* ------------------------------------------------------------------ */

typedef struct {
    const sp_cand *c;
} sp_sort_ctx;

static int sp_cmp_cand(const void *a, const void *b) {
    const sp_cand *x = (const sp_cand *)a;
    const sp_cand *y = (const sp_cand *)b;
    if (x->sort_dist != y->sort_dist) return x->sort_dist < y->sort_dist ? -1 : 1;
    if (x->order != y->order) return x->order < y->order ? -1 : 1;
    return 0;
}

int ll_speller_find_similar(const ll_speller *sp, const char *word_in, ll_strvec *out) {
    if (!sp || !word_in || !out) return 0;
    if (!*word_in) return 0;
    const char *word = word_in;
    int wcps[SP_MAX_WORD_LENGTH];
    (void)wcps;
    int word_len = sp_cp_len(word);
    if (word_len <= 0 || word_len >= SP_MAX_WORD_LENGTH) return 0;
    sp_cand_vec cands = {0};
    sp_hmatrix hm;
    sp_hm_init(&hm, SP_EDIT_DISTANCE, SP_MAX_WORD_LENGTH);
    if (!hm.p) return -1;
    int even_if_in_dict = 1;
    if (!sp_is_in_dictionary(sp, word) || even_if_in_dict) {
        ll_strvec words_to_check = {0};
        if (sp->n_rest > 0 && word_len > 1) {
            ll_strvec replaced = {0};
            sp_get_all_replacements(sp, word, 0, 0, &replaced);
            for (size_t i = 0; i < replaced.n; i++) {
                const char *wc = replaced.items[i];
                if (sp_is_in_dictionary(sp, wc)) {
                    sp_add_candidate(sp, &cands, wc, 0);
                } else {
                    char *lower = ll_utf8_tolower(wc);
                    char *upper = ll_utf8_toupper(wc);
                    if (lower && sp_is_in_dictionary(sp, lower))
                        sp_add_candidate(sp, &cands, lower, 0);
                    if (upper && sp_is_in_dictionary(sp, upper))
                        sp_add_candidate(sp, &cands, upper, 0);
                    if (lower && sp_cp_len(lower) > 1) {
                        char *fu = ll_utf8_upper_first(lower);
                        if (fu) {
                            if (sp_is_in_dictionary(sp, fu)) sp_add_candidate(sp, &cands, fu, 0);
                            free(fu);
                        }
                    }
                    free(lower);
                    free(upper);
                }
                ll_strvec_push(&words_to_check, wc);
            }
            ll_strvec_free(&replaced);
        } else {
            ll_strvec_push(&words_to_check, word);
        }
        int idx_limit = 1;
        for (size_t wi = 0; wi < words_to_check.n; wi++) {
            idx_limit++;
            if (idx_limit > SP_UPPER_SEARCH_LIMIT) break;
            int wlen = 0;
            uint32_t *wps = sp_cps_from_utf8(words_to_check.items[wi], &wlen);
            if (!wps) continue;
            if (wlen >= SP_MAX_WORD_LENGTH) {
                free(wps);
                continue;
            }
            if (wlen < SP_MIN_WORD_LENGTH && idx_limit > 2) {
                free(wps);
                break;
            }
            sp_search s;
            memset(&s, 0, sizeof(s));
            s.sp = sp;
            s.cands = &cands;
            s.hm = hm;
            s.word_len = wlen;
            memcpy(s.word, wps, (size_t)wlen * sizeof(uint32_t));
            free(wps);
            s.effect_ed = wlen <= SP_EDIT_DISTANCE ? wlen - 1 : SP_EDIT_DISTANCE;
            sp_eq_cache_init(&s.eq, sp, s.word, s.word_len);
            sp_find_repl(&s, 0, ll_fsa_root(&sp->fsa), NULL, 0, 0, 0);
        }
        ll_strvec_free(&words_to_check);
    }
    sp_hm_free(&hm);
    if (cands.n > 1) qsort(cands.items, cands.n, sizeof(sp_cand), sp_cmp_cand);
    /* Deduplicate preserving order, skipping the original word. */
    for (size_t i = 0; i < cands.n; i++) {
        const char *w = cands.items[i].word;
        if (!w || !*w) continue;
        if (strcmp(w, word) == 0) continue;
        int dup = 0;
        for (size_t k = 0; k < out->n; k++) {
            if (strcmp(out->items[k], w) == 0) {
                dup = 1;
                break;
            }
        }
        if (!dup) ll_strvec_push(out, w);
    }
    sp_cand_vec_free(&cands);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Spelling-rule suggestions (MorfologikSpeller.getSuggestions)       */
/* ------------------------------------------------------------------ */

void ll_weighted_vec_free(ll_weighted_vec *v) {
    if (!v) return;
    for (size_t i = 0; i < v->n; i++) free(v->items[i].word);
    free(v->items);
    v->items = NULL;
    v->n = v->cap = 0;
}

static int sp_weighted_push(ll_weighted_vec *v, const char *word, int weight) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 16;
        ll_weighted_suggestion *ni = (ll_weighted_suggestion *)realloc(v->items, nc * sizeof(ll_weighted_suggestion));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    v->items[v->n].word = strdup(word);
    if (!v->items[v->n].word) return -1;
    v->items[v->n].weight = weight;
    v->n++;
    return 0;
}

int ll_speller_get_frequency(const ll_speller *sp, const char *word) {
    if (!sp || !word || !*word) return 0;
    int freq = sp_get_frequency(sp, word);
    if (freq == 0) {
        char *lower = ll_utf8_tolower(word);
        if (lower && strcmp(lower, word) != 0) freq = sp_get_frequency(sp, lower);
        free(lower);
    }
    return freq;
}

static int sp_cps_into(const char *s, uint32_t *out, int max) {
    int n = 0;
    size_t i = 0, len = strlen(s);
    while (i < len && n < max) {
        uint32_t cp;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        out[n++] = cp;
        i += k;
    }
    return n;
}

/* Adds the words of plain_list whose Damerau-Levenshtein distance to word is at
 * most maxd, in list order. The list is walked like a trie: the rows of the
 * distance table for the prefix shared with the previous word are kept, and
 * all the words that start with a prefix that is already too far are skipped.
 * That is certain after two rows above maxd, since a transposition goes back
 * two rows. Only the diagonal band where a value can be <= maxd is computed. */
static void sp_search_plain(const ll_speller *sp, const uint32_t *word, int wlen, int maxd,
                            sp_cand_vec *cands) {
    enum { ROWS = SP_MAX_WORD_LENGTH + 1 };
    const int far = maxd + 1;
    int (*d)[SP_MAX_WORD_LENGTH + 2] = malloc(ROWS * sizeof(*d));
    if (!d) return;
    sp_eq_cache eq;
    sp_eq_cache_init(&eq, sp, word, wlen);
    uint32_t path[SP_MAX_WORD_LENGTH], cps[SP_MAX_WORD_LENGTH];
    char too_far[ROWS] = {0};
    int n_rows = 0;             /* rows 1..n_rows are those of path */
    int common = 0;             /* characters shared by path and the current word */
    int dead = ROWS;            /* length of the prefix of path that is too far */
    for (int i = 0; i <= wlen; i++) d[0][i] = i;
    for (size_t pi = 0; pi < sp->n_plain; pi++) {
        int lcp = sp->plain_lcp ? sp->plain_lcp[pi] : 0;
        if (lcp < common) common = lcp;
        if (common >= dead) continue;
        int plen = sp_cps_into(sp->plain_list[pi], cps, SP_MAX_WORD_LENGTH);
        if (plen <= 0 || plen >= SP_MAX_WORD_LENGTH) continue;
        if (common < n_rows) n_rows = common;
        dead = ROWS;
        for (int r = n_rows + 1; r <= plen && dead == ROWS; r++) {
            uint32_t cp = cps[r - 1];
            path[r - 1] = cp;
            const uint64_t *mask = sp_eq_mask(&eq, cp);
            int lo = r - maxd > 1 ? r - maxd : 1, hi = r + maxd < wlen ? r + maxd : wlen;
            int best = d[r][0] = r < far ? r : far;
            if (lo > 1 && lo <= wlen + 1) d[r][lo - 1] = far;
            for (int i = lo; i <= hi; i++) {
                int v = d[r - 1][i - 1] + !sp_mask_has(mask, i - 1);
                if (d[r - 1][i] + 1 < v) v = d[r - 1][i] + 1;
                if (d[r][i - 1] + 1 < v) v = d[r][i - 1] + 1;
                if (i > 1 && r > 1 && word[i - 1] == path[r - 2] && word[i - 2] == cp && d[r - 2][i - 2] + 1 < v)
                    v = d[r - 2][i - 2] + 1;
                d[r][i] = v < far ? v : far;
                if (v < best) best = v;
            }
            if (hi < wlen) d[r][hi + 1] = far;
            too_far[r] = best > maxd;
            n_rows = r;
            if (too_far[r] && too_far[r - 1]) dead = r;
        }
        common = SP_MAX_WORD_LENGTH;
        if (dead == ROWS && plen - wlen <= maxd && wlen - plen <= maxd && d[plen][wlen] <= maxd)
            sp_add_candidate(sp, cands, sp->plain_list[pi], d[plen][wlen]);
    }
    free(d);
}

static void sp_collect_binary_suggestions(const ll_speller *sp, const char *word_in,
                                          int distance, int even_if_in_dict,
                                          sp_cand_vec *cands) {
    const char *word = word_in;
    int word_len = sp_cp_len(word);
    if (word_len <= 0 || word_len >= SP_MAX_WORD_LENGTH) return;
    if (!sp_is_in_dictionary(sp, word) || even_if_in_dict) {
        ll_strvec words_to_check = {0};
        if (sp->n_rest > 0 && word_len > 1) {
            ll_strvec replaced = {0};
            sp_get_all_replacements(sp, word, 0, 0, &replaced);
            for (size_t i = 0; i < replaced.n; i++) {
                const char *wc = replaced.items[i];
                if (sp_is_in_dictionary(sp, wc)) {
                    sp_add_candidate(sp, cands, wc, 0);
                } else {
                    char *lower = ll_utf8_tolower(wc);
                    char *upper = ll_utf8_toupper(wc);
                    if (lower && sp_is_in_dictionary(sp, lower)) sp_add_candidate(sp, cands, lower, 0);
                    if (upper && sp_is_in_dictionary(sp, upper)) sp_add_candidate(sp, cands, upper, 0);
                    if (lower && sp_cp_len(lower) > 1) {
                        char *fu = ll_utf8_upper_first(lower);
                        if (fu) {
                            if (sp_is_in_dictionary(sp, fu)) sp_add_candidate(sp, cands, fu, 0);
                            free(fu);
                        }
                    }
                    free(lower);
                    free(upper);
                }
                ll_strvec_push(&words_to_check, wc);
            }
            ll_strvec_free(&replaced);
        } else {
            ll_strvec_push(&words_to_check, word);
        }
        int idx_limit = 1;
        for (size_t wi = 0; wi < words_to_check.n; wi++) {
            idx_limit++;
            if (idx_limit > SP_UPPER_SEARCH_LIMIT) break;
            int wlen = 0;
            uint32_t *wps = sp_cps_from_utf8(words_to_check.items[wi], &wlen);
            if (!wps) continue;
            if (wlen >= SP_MAX_WORD_LENGTH) { free(wps); continue; }
            if (wlen < SP_MIN_WORD_LENGTH && idx_limit > 2) { free(wps); break; }
            sp_search s;
            memset(&s, 0, sizeof(s));
            s.sp = sp;
            s.cands = cands;
            sp_hm_init(&s.hm, distance, SP_MAX_WORD_LENGTH);
            if (!s.hm.p) { free(wps); continue; }
            s.word_len = wlen;
            memcpy(s.word, wps, (size_t)wlen * sizeof(uint32_t));
            free(wps);
            s.effect_ed = wlen <= distance ? wlen - 1 : distance;
            sp_eq_cache_init(&s.eq, sp, s.word, s.word_len);
            sp_find_repl(&s, 0, ll_fsa_root(&sp->fsa), NULL, 0, 0, 0);
            sp_hm_free(&s.hm);
        }
        ll_strvec_free(&words_to_check);
    }
}

static void sp_collect_plain_suggestions(const ll_speller *sp, const char *word_in,
                                         int distance, int even_if_in_dict,
                                         sp_cand_vec *cands) {
    if (sp->n_plain == 0) return;
    const char *word = word_in;
    int word_len = sp_cp_len(word);
    if (word_len <= 0 || word_len >= SP_MAX_WORD_LENGTH) return;
    if (sp_is_in_plain(sp, word) && !even_if_in_dict) return;
    ll_strvec words_to_check = {0};
    if (sp->n_rest > 0 && word_len > 1) {
        ll_strvec replaced = {0};
        sp_get_all_replacements(sp, word, 0, 0, &replaced);
        for (size_t i = 0; i < replaced.n; i++) {
            const char *wc = replaced.items[i];
            if (sp_is_in_plain(sp, wc)) {
                sp_add_candidate(sp, cands, wc, 0);
            } else {
                char *lower = ll_utf8_tolower(wc);
                char *upper = ll_utf8_toupper(wc);
                if (lower && sp_is_in_plain(sp, lower)) sp_add_candidate(sp, cands, lower, 0);
                if (upper && sp_is_in_plain(sp, upper)) sp_add_candidate(sp, cands, upper, 0);
                if (lower && sp_cp_len(lower) > 1) {
                    char *fu = ll_utf8_upper_first(lower);
                    if (fu) {
                        if (sp_is_in_plain(sp, fu)) sp_add_candidate(sp, cands, fu, 0);
                        free(fu);
                    }
                }
                free(lower);
                free(upper);
            }
            ll_strvec_push(&words_to_check, wc);
        }
        ll_strvec_free(&replaced);
    } else {
        ll_strvec_push(&words_to_check, word);
    }
    int idx_limit = 1;
    uint32_t wps[SP_MAX_WORD_LENGTH];
    for (size_t wi = 0; wi < words_to_check.n; wi++) {
        idx_limit++;
        if (idx_limit > SP_UPPER_SEARCH_LIMIT) break;
        int wlen = sp_cps_into(words_to_check.items[wi], wps, SP_MAX_WORD_LENGTH);
        if (wlen <= 0) continue;
        if (wlen < SP_MIN_WORD_LENGTH && idx_limit > 2) break;
        int effect_ed = wlen <= distance ? wlen - 1 : distance;
        sp_search_plain(sp, wps, wlen, effect_ed, cands);
    }
    ll_strvec_free(&words_to_check);
}

static int sp_in_mode(const ll_speller *sp, const char *word, int plain_only) {
    return plain_only ? sp_is_in_plain(sp, word) : sp_is_in_dictionary(sp, word);
}

static int sp_accepts_with_lower_mode(const ll_speller *sp, const char *word, int plain_only) {
    if (sp_in_mode(sp, word, plain_only)) return 1;
    if (ll_starts_with_uppercase(word)) {
        char *lower = ll_utf8_tolower(word);
        if (lower) {
            int ok = sp_in_mode(sp, lower, plain_only);
            free(lower);
            return ok;
        }
    }
    return 0;
}

static void sp_collect_run_on(const ll_speller *sp, const char *word, sp_cand_vec *cands,
                              int plain_only) {
    if (!sp->run_on_words || !word || !*word) return;
    if (sp_in_mode(sp, word, plain_only)) return;
    size_t len = strlen(word);
    for (size_t i = 1; i < len; i++) {
        if (((unsigned char)word[i] & 0xC0) == 0x80) continue;
        char *prefix = strndup(word, i);
        char *suffix = strdup(word + i);
        if (!prefix || !suffix) {
            free(prefix);
            free(suffix);
            continue;
        }
        if (sp_accepts_with_lower_mode(sp, suffix, plain_only) &&
            sp_accepts_with_lower_mode(sp, prefix, plain_only)) {
            size_t pl = strlen(prefix), sl = strlen(suffix);
            char *combined = (char *)malloc(pl + sl + 2);
            if (combined) {
                memcpy(combined, prefix, pl);
                combined[pl] = ' ';
                memcpy(combined + pl + 1, suffix, sl + 1);
                sp_add_candidate(sp, cands, combined, 1);
                free(combined);
            }
        }
        free(prefix);
        free(suffix);
    }
}

int ll_speller_get_suggestions(const ll_speller *sp, const char *word_in, int max_edit_distance,
                               ll_weighted_vec *out) {
    if (!sp || !word_in || !out) return 0;
    if (!*word_in) return 0;
    if (sp_cp_len(word_in) > 250) return 0;
    if (max_edit_distance < 1) max_edit_distance = 1;
    sp_cand_vec cands = {0};
    size_t wlen_bytes = strlen(word_in);
    if (wlen_bytes < 50) {
        sp_collect_binary_suggestions(sp, word_in, max_edit_distance, 0, &cands);
        sp_collect_run_on(sp, word_in, &cands, 0);
        sp_collect_plain_suggestions(sp, word_in, max_edit_distance, 0, &cands);
        sp_collect_run_on(sp, word_in, &cands, 1);
    } else {
        sp_collect_run_on(sp, word_in, &cands, 0);
        sp_collect_run_on(sp, word_in, &cands, 1);
    }
    if (cands.n > 1) qsort(cands.items, cands.n, sizeof(sp_cand), sp_cmp_cand);
    sp_cand_vec ded = {0};
    for (size_t i = 0; i < cands.n; i++) {
        const char *w = cands.items[i].word;
        if (!w || !*w || strcmp(w, word_in) == 0) continue;
        int dup = 0;
        for (size_t k = 0; k < ded.n; k++) {
            if (strcmp(ded.items[k].word, w) == 0) { dup = 1; break; }
        }
        if (dup) continue;
        if (ded.n == ded.cap) {
            size_t nc = ded.cap ? ded.cap * 2 : 16;
            sp_cand *ni = (sp_cand *)realloc(ded.items, nc * sizeof(sp_cand));
            if (!ni) break;
            ded.items = ni;
            ded.cap = nc;
        }
        sp_cand *d = &ded.items[ded.n++];
        d->word = strdup(w);
        if (!d->word) { ded.n--; break; }
        d->orig_dist = cands.items[i].orig_dist;
        d->sort_dist = cands.items[i].sort_dist;
        d->order = cands.items[i].order;
    }
    sp_cand_vec_free(&cands);
    if (sp->convert_case && ded.n > 0) {
        int all_upper = ll_is_all_uppercase(word_in);
        int starts_upper = ll_starts_with_uppercase(word_in);
        if (all_upper || starts_upper) {
            for (size_t i = 0; i < ded.n; i++) {
                char *candw = ded.items[i].word;
                char *conv = NULL;
                if (all_upper) {
                    char *up = ll_utf8_toupper(candw);
                    if (!up) continue;
                    if (strcmp(up, word_in) == 0 || sp_is_mixed_case_str(candw)) {
                        free(up);
                        conv = strdup(candw);
                    } else {
                        conv = up;
                    }
                } else {
                    char *uf = ll_utf8_upper_first(candw);
                    if (!uf) continue;
                    if (strcmp(uf, word_in) == 0 || sp_is_mixed_case_str(candw)) {
                        free(uf);
                        conv = strdup(candw);
                    } else {
                        conv = uf;
                    }
                }
                if (!conv) continue;
                size_t found = SIZE_MAX;
                for (size_t j = 0; j < ded.n; j++) {
                    if (strcmp(ded.items[j].word, conv) == 0) { found = j; break; }
                }
                if (found != SIZE_MAX && found > i) {
                    free(ded.items[found].word);
                    memmove(&ded.items[found], &ded.items[found + 1],
                            (ded.n - found - 1) * sizeof(sp_cand));
                    ded.n--;
                }
                if (found != SIZE_MAX && found < i) {
                    free(ded.items[i].word);
                    free(conv);
                    memmove(&ded.items[i], &ded.items[i + 1],
                            (ded.n - i - 1) * sizeof(sp_cand));
                    ded.n--;
                    if (i > 0) i--;
                    continue;
                }
                free(ded.items[i].word);
                ded.items[i].word = conv;
            }
        }
    }
    for (size_t i = 0; i < ded.n; i++)
        sp_weighted_push(out, ded.items[i].word, ded.items[i].sort_dist);
    sp_cand_vec_free(&ded);
    return 0;
}
