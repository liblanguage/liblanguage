#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utf8proc.h>

/* Port of LanguageTool's MultitokenSpeller (Spanish configuration). */

typedef struct {
    char **items;
    size_t n, cap;
} mt_list;

typedef struct {
    char *key;
    char *no_spaces;
    mt_list cands;
} mt_entry;

struct ll_multitoken {
    mt_entry **entries;
    size_t n_entries, cap_entries;
    ll_strmap by_key;     /* key -> mt_entry* */
    ll_strmap by_nospace; /* no_spaces -> mt_list* */
    int (*is_exception)(const char *original, const char *candidate);
    ll_multitoken_extra extra;
};

typedef int (*mt_misspelled)(ll_language *lang, const char *word);

static void mt_entry_free(void *p) {
    mt_entry *e = (mt_entry *)p;
    if (!e) return;
    free(e->key);
    free(e->no_spaces);
    for (size_t i = 0; i < e->cands.n; i++) free(e->cands.items[i]);
    free(e->cands.items);
    free(e);
}

static void mt_list_free(void *p) {
    mt_list *l = (mt_list *)p;
    if (!l) return;
    for (size_t i = 0; i < l->n; i++) free(l->items[i]);
    free(l->items);
    free(l);
}

static int mt_list_contains(const mt_list *l, const char *s) {
    for (size_t i = 0; i < l->n; i++)
        if (strcmp(l->items[i], s) == 0) return 1;
    return 0;
}

static void mt_list_add(mt_list *l, const char *s) {
    if (!s || !*s || mt_list_contains(l, s)) return;
    if (l->n == l->cap) {
        size_t nc = l->cap ? l->cap * 2 : 4;
        char **ni = (char **)realloc(l->items, nc * sizeof(char *));
        if (!ni) return;
        l->items = ni;
        l->cap = nc;
    }
    l->items[l->n++] = strdup(s);
}

static char *mt_tolower_dup(const char *s) {
    return ll_utf8_tolower(s);
}

static char *mt_remove_diacritics(const char *s) {
    utf8proc_uint8_t *out = NULL;
    utf8proc_ssize_t n = utf8proc_map((const utf8proc_uint8_t *)s, (utf8proc_ssize_t)strlen(s), &out,
                                      (utf8proc_option_t)(UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_STRIPMARK));
    if (n < 0 || !out) {
        free(out);
        return strdup(s);
    }
    char *r = (char *)malloc((size_t)n + 1);
    if (!r) {
        free(out);
        return NULL;
    }
    memcpy(r, out, (size_t)n);
    r[n] = '\0';
    free(out);
    return r;
}

/* StringTools.removeDiacritics(word.toLowerCase()).replace("-", " ") */
static char *mt_normalize_key(const char *word) {
    char *lo = mt_tolower_dup(word);
    if (!lo) return NULL;
    char *nod = mt_remove_diacritics(lo);
    free(lo);
    if (!nod) return NULL;
    for (char *p = nod; *p; p++)
        if (*p == '-') *p = ' ';
    return nod;
}

static char *mt_remove_spaces(const char *s) {
    size_t n = strlen(s), o = 0;
    char *r = (char *)malloc(n + 1);
    if (!r) return NULL;
    for (size_t i = 0; i < n; i++)
        if (s[i] != ' ') r[o++] = s[i];
    r[o] = '\0';
    return r;
}

static char *mt_replace_all(const char *s, const char *from, const char *to) {
    if (!s) return NULL;
    size_t fl = strlen(from), tl = strlen(to);
    if (fl == 0) return strdup(s);
    size_t count = 0;
    const char *p = s;
    while ((p = strstr(p, from)) != NULL) {
        count++;
        p += fl;
    }
    size_t sl = strlen(s);
    char *out = (char *)malloc(sl + count * (tl > fl ? tl - fl : 0) + 1);
    if (!out) return NULL;
    size_t o = 0;
    p = s;
    for (;;) {
        const char *q = strstr(p, from);
        if (!q) break;
        size_t n = (size_t)(q - p);
        memcpy(out + o, p, n);
        o += n;
        memcpy(out + o, to, tl);
        o += tl;
        p = q + fl;
    }
    strcpy(out + o, p);
    return out;
}

static int mt_cp_len(const char *s) {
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

static uint32_t *mt_to_cps(const char *s, int *out_n) {
    size_t len = strlen(s);
    uint32_t *cps = (uint32_t *)malloc((len + 1) * sizeof(uint32_t));
    if (!cps) return NULL;
    size_t i = 0;
    int n = 0;
    while (i < len) {
        uint32_t cp;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        cps[n++] = cp;
        i += k;
    }
    *out_n = n;
    return cps;
}

static char *mt_cps_to_utf8(const uint32_t *cps, int n) {
    char *out = (char *)malloc((size_t)n * 4 + 1);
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

static int mt_is_space_cp(uint32_t cp) {
    utf8proc_category_t c = utf8proc_category((utf8proc_int32_t)cp);
    return c == UTF8PROC_CATEGORY_ZS || c == UTF8PROC_CATEGORY_ZL || c == UTF8PROC_CATEGORY_ZP;
}

/* Splits on spaces, collapsing runs and ignoring leading/trailing (Apache StringUtils.split). */
static char **mt_split_spaces(const char *s, size_t *out_n) {
    char **items = NULL;
    size_t n = 0, cap = 0;
    const char *p = s ? s : "";
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        const char *q = p;
        while (*q && *q != ' ') q++;
        if (n == cap) {
            size_t nc = cap ? cap * 2 : 4;
            char **ni = (char **)realloc(items, nc * sizeof(char *));
            if (!ni) break;
            items = ni;
            cap = nc;
        }
        items[n++] = strndup(p, (size_t)(q - p));
        p = q;
    }
    *out_n = n;
    return items;
}

static void mt_free_split(char **items, size_t n) {
    for (size_t i = 0; i < n; i++) free(items[i]);
    free(items);
}

static int mt_levenshtein_cps(const uint32_t *a, int n1, const uint32_t *b, int n2) {
    if (n1 == 0) return n2;
    if (n2 == 0) return n1;
    int *prev = (int *)malloc((size_t)(n2 + 1) * sizeof(int));
    int *cur = (int *)malloc((size_t)(n2 + 1) * sizeof(int));
    if (!prev || !cur) {
        free(prev);
        free(cur);
        return n1 + n2;
    }
    for (int j = 0; j <= n2; j++) prev[j] = j;
    for (int i = 1; i <= n1; i++) {
        cur[0] = i;
        for (int j = 1; j <= n2; j++) {
            int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int v = prev[j - 1] + cost;
            int v1 = prev[j] + 1;
            int v2 = cur[j - 1] + 1;
            if (v1 < v) v = v1;
            if (v2 < v) v = v2;
            cur[j] = v;
        }
        int *tmp = prev;
        prev = cur;
        cur = tmp;
    }
    int res = prev[n2];
    free(prev);
    free(cur);
    return res;
}

static int mt_levenshtein(const char *s1, const char *s2) {
    int n1 = 0, n2 = 0;
    uint32_t *a = mt_to_cps(s1, &n1);
    uint32_t *b = mt_to_cps(s2, &n2);
    if (!a || !b) {
        free(a);
        free(b);
        return (int)strlen(s1) + (int)strlen(s2);
    }
    int d = mt_levenshtein_cps(a, n1, b, n2);
    free(a);
    free(b);
    return d;
}

static int mt_is_anagram(const char *s1, const char *s2) {
    int n1 = 0, n2 = 0;
    uint32_t *a = mt_to_cps(s1, &n1);
    uint32_t *b = mt_to_cps(s2, &n2);
    if (!a || !b || n1 != n2) {
        free(a);
        free(b);
        return 0;
    }
    int eq = 1;
    int n = n1;
    /* Small n; insertion sort both arrays. */
    for (int i = 1; i < n && eq; i++) {
        uint32_t key = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > key) {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = key;
    }
    for (int i = 1; i < n && eq; i++) {
        uint32_t key = b[i];
        int j = i - 1;
        while (j >= 0 && b[j] > key) {
            b[j + 1] = b[j];
            j--;
        }
        b[j + 1] = key;
    }
    for (int i = 0; i < n; i++)
        if (a[i] != b[i]) {
            eq = 0;
            break;
        }
    free(a);
    free(b);
    return eq;
}

static char *mt_normalize_similar_chars(const char *s) {
    char *a = mt_replace_all(s, "y", "i");
    if (!a) return NULL;
    char *b = mt_replace_all(a, "ko", "co");
    free(a);
    if (!b) return NULL;
    char *c = mt_replace_all(b, "ka", "ca");
    free(b);
    return c;
}

static int mt_levenshtein_similar(const char *s1, const char *s2) {
    char *a1 = mt_remove_spaces(s1);
    char *a2 = mt_remove_spaces(s2);
    int same_nospace = a1 && a2 && strcmp(a1, a2) == 0;
    free(a1);
    free(a2);
    if (same_nospace) return 0;
    int distance = mt_levenshtein(s1, s2);
    char *ns1 = mt_normalize_similar_chars(s1);
    char *ns2 = mt_normalize_similar_chars(s2);
    if (ns1 && ns2 && (strcmp(s1, ns1) != 0 || strcmp(s2, ns2) != 0)) {
        int d2 = mt_levenshtein(ns1, ns2);
        if (d2 < distance) distance = d2;
    }
    free(ns1);
    free(ns2);
    int anagram = mt_is_anagram(s1, s2);
    if (distance > 1 && anagram) distance--;
    if (distance > 0 && mt_cp_len(s1) == mt_cp_len(s2) && anagram) distance = 1;
    return distance;
}

static float mt_char_distance(uint32_t a, uint32_t b) {
    if (a == b) return 0.0f;
    if ((a == 's' && b == 'z') || (a == 'z' && b == 's')) return 0.2f;
    if ((a == 'b' && b == 'v') || (a == 'v' && b == 'b')) return 0.2f;
    if ((a == 'i' && b == 'y') || (a == 'y' && b == 'i')) return 0.0f;
    return 1.0f;
}

static uint32_t mt_first_cp(const char *s) {
    uint32_t cp = 0;
    if (s && *s) ll_utf8_decode(s, &cp);
    return cp;
}

static float mt_first_char_distances(const char *s1, const char *s2) {
    size_t n1 = 0, n2 = 0;
    char **p1 = mt_split_spaces(s1, &n1);
    char **p2 = mt_split_spaces(s2, &n2);
    float sum = 0.0f;
    if (n1 == n2 && n1 == 2) {
        for (size_t i = 0; i < 2; i++)
            sum += mt_char_distance(mt_first_cp(p1[i]), mt_first_cp(p2[i]));
    }
    mt_free_split(p1, n1);
    mt_free_split(p2, n2);
    return sum;
}

static int mt_number_of_correct_chars(const char *s1, const char *s2) {
    /* Java String.split(" ") keeps empty parts (except trailing empties). */
    size_t n1 = 0, n2 = 0;
    char **p1 = mt_split_spaces(s1, &n1);
    char **p2 = mt_split_spaces(s2, &n2);
    int correct = 0;
    if (n1 == n2 && n1 > 1) {
        for (size_t i = 0; i < n1; i++)
            if (strcmp(p1[i], p2[i]) == 0) correct += mt_cp_len(p1[i]);
    }
    mt_free_split(p1, n1);
    mt_free_split(p2, n2);
    return correct;
}

static int mt_max_edit_distance(const char *candidate, const char *word) {
    int total_len = mt_cp_len(word);
    int correct_len = total_len - mt_number_of_correct_chars(candidate, word);
    float first_wrong = mt_first_char_distances(candidate, word);
    if (correct_len <= 7) return (int)(2.0f - first_wrong);
    return (int)(2.0f + 0.25f * (float)(correct_len - 7) - 0.6f * first_wrong);
}

static int mt_max_distance_per_token(const char *candidate, const char *word) {
    return (mt_cp_len(word) > 5 && mt_cp_len(candidate) > 4) ? 2 : 1;
}

static int mt_accepted_distance(const char *candidate, const char *word, char **word_parts, size_t n_word_parts) {
    size_t n_cand_parts = 0;
    char **cand_parts = mt_split_spaces(candidate, &n_cand_parts);
    int total = 0;
    int reject = 0;
    if (n_word_parts > 1 && n_word_parts == n_cand_parts) {
        for (size_t i = 0; i < n_cand_parts; i++) {
            int d = mt_levenshtein_similar(cand_parts[i], word_parts[i]);
            if (d > mt_max_distance_per_token(cand_parts[i], word_parts[i])) {
                reject = 1;
                break;
            }
            total += d;
        }
    } else {
        total = mt_levenshtein_similar(candidate, word);
        const char *cp0 = n_cand_parts > 0 ? cand_parts[0] : "";
        const char *wp0 = n_word_parts > 0 ? word_parts[0] : "";
        if (total > mt_max_distance_per_token(cp0, wp0)) reject = 1;
    }
    mt_free_split(cand_parts, n_cand_parts);
    if (reject) return -1;
    if (total == 0) return 0;
    if (mt_cp_len(candidate) < 7) return -1;
    return total <= mt_max_edit_distance(candidate, word) ? total : -1;
}

static char *mt_title_case_iterating(const char *text) {
    if (!text) return NULL;
    size_t len = strlen(text);
    char *out = (char *)malloc(len * 4 + 1);
    if (!out) return NULL;
    size_t o = 0, i = 0;
    int convert_next = 1;
    while (i < len) {
        uint32_t cp;
        size_t k = ll_utf8_decode(text + i, &cp);
        if (k == 0) break;
        if (mt_is_space_cp(cp) || cp == '-') {
            convert_next = 1;
        } else if (convert_next) {
            cp = (uint32_t)utf8proc_toupper((utf8proc_int32_t)cp);
            convert_next = 0;
        } else {
            cp = (uint32_t)utf8proc_tolower((utf8proc_int32_t)cp);
        }
        char buf[8];
        size_t m = ll_utf8_encode(cp, buf);
        memcpy(out + o, buf, m);
        o += m;
        i += k;
    }
    out[o] = '\0';
    return out;
}

static int mt_stop_searching(const ll_multitoken *mt, const mt_list *cands, const char *original) {
    for (size_t i = 0; i < cands->n; i++) {
        const char *cand = cands->items[i];
        if (strcmp(cand, original) == 0) return 1;
        if (mt->is_exception && mt->is_exception(original, cand)) return 1;
    }
    for (size_t i = 0; i < cands->n; i++) {
        const char *cand = cands->items[i];
        char *lo = mt_tolower_dup(cand);
        if (lo && strcmp(cand, lo) == 0) {
            char *title = mt_title_case_iterating(cand);
            int eq = title && strcmp(title, original) == 0;
            free(title);
            free(lo);
            if (eq) return 1;
        } else {
            free(lo);
        }
    }
    return 0;
}

static mt_list *mt_get_or_create(ll_multitoken *mt, ll_strmap *map, const char *key) {
    mt_list *l = (mt_list *)ll_strmap_get(map, key);
    if (l) return l;
    l = (mt_list *)calloc(1, sizeof(mt_list));
    if (!l) return NULL;
    if (ll_strmap_put(map, key, l, mt_list_free) != 0) {
        mt_list_free(l);
        return NULL;
    }
    return l;
}

static void mt_add_line(ll_multitoken *mt, const char *prepared) {
    if (!strpbrk(prepared, " -")) return; /* single words are left to the spelling rule */
    char *norm = mt_normalize_key(prepared);
    if (!norm) {
        return;
    }
    if (!strchr(norm, ' ')) {
        free(norm);
        return;
    }
    mt_entry *entry = (mt_entry *)ll_strmap_get(&mt->by_key, norm);
    if (!entry) {
        entry = (mt_entry *)calloc(1, sizeof(mt_entry));
        if (!entry) {
            free(norm);
            return;
        }
        entry->key = strdup(norm);
        entry->no_spaces = mt_remove_spaces(norm);
        if (ll_strmap_put(&mt->by_key, entry->key, entry, mt_entry_free) != 0) {
            mt_entry_free(entry);
            free(norm);
            return;
        }
        if (mt->n_entries == mt->cap_entries) {
            size_t nc = mt->cap_entries ? mt->cap_entries * 2 : 256;
            mt_entry **ni = (mt_entry **)realloc(mt->entries, nc * sizeof(mt_entry *));
            if (ni) {
                mt->entries = ni;
                mt->cap_entries = nc;
            }
        }
        if (mt->n_entries < mt->cap_entries) mt->entries[mt->n_entries++] = entry;
    }
    mt_list_add(&entry->cands, prepared);
    mt_list *byns = mt_get_or_create(mt, &mt->by_nospace, entry->no_spaces);
    if (byns) mt_list_add(byns, prepared);
    free(norm);
}

static int mt_load_file(ll_multitoken *mt, const char *path, ll_language *lang,
                        char *err, size_t errsz) {
    char *content = NULL;
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) return -1;
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == '\n')) line[--l] = '\0';
        if (!*line || line[0] == '#') continue;
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        /* trim */
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        size_t pl = strlen(p);
        while (pl > 0 && isspace((unsigned char)p[pl - 1])) p[--pl] = '\0';
        if (!*p) continue;
        ll_strvec lines = {0};
        const ll_language_ops *ops = lang ? lang->ops : NULL;
        if (ops && ops->expand_multitoken_line)
            ops->expand_multitoken_line(lang, p, &lines);
        else if (ops && ops->prepare_multitoken_line)
            ll_strvec_push_owned(&lines, ops->prepare_multitoken_line(lang, p));
        else
            ll_strvec_push(&lines, p);
        for (size_t i = 0; i < lines.n; i++)
            if (lines.items[i]) mt_add_line(mt, lines.items[i]);
        ll_strvec_free(&lines);
    }
    free(content);
    return 0;
}

/* The order in which Java's HashMap iterates: the candidates of equal weight are
 * suggested in that order. */
static uint32_t mt_java_hash(const char *s) {
    uint32_t h = 0, cp;
    for (size_t n; *s && (n = ll_utf8_decode(s, &cp)); s += n) {
        if (cp >= 0x10000) {
            h = 31 * h + (0xD800 + ((cp - 0x10000) >> 10));
            cp = 0xDC00 + ((cp - 0x10000) & 0x3FF);
        }
        h = 31 * h + cp;
    }
    return h ^ (h >> 16);
}

typedef struct {
    mt_entry *entry;
    uint32_t first, hash;
    size_t order;
} mt_slot;

static int mt_cmp_slot(const void *pa, const void *pb) {
    const mt_slot *a = (const mt_slot *)pa, *b = (const mt_slot *)pb;
    if (a->first != b->first) return a->first < b->first ? -1 : 1;
    if (a->hash != b->hash) return a->hash < b->hash ? -1 : 1;
    return a->order < b->order ? -1 : 1;
}

/* There is one map per first letter. */
static void mt_sort_entries(ll_multitoken *mt) {
    size_t n = mt->n_entries;
    mt_slot *slots = (mt_slot *)calloc(n ? n : 1, sizeof(*slots));
    if (!slots) return;
    for (size_t i = 0; i < n; i++)
        slots[i] = (mt_slot){mt->entries[i], mt_first_cp(mt->entries[i]->key), 0, i};
    qsort(slots, n, sizeof(*slots), mt_cmp_slot);
    for (size_t i = 0, end; i < n; i = end) {
        for (end = i; end < n && slots[end].first == slots[i].first;) end++;
        uint32_t cap = 16;
        while ((end - i) * 4 > (size_t)cap * 3) cap *= 2;
        for (size_t k = i; k < end; k++) slots[k].hash = mt_java_hash(slots[k].entry->key) & (cap - 1);
    }
    qsort(slots, n, sizeof(*slots), mt_cmp_slot);
    for (size_t i = 0; i < n; i++) mt->entries[i] = slots[i].entry;
    free(slots);
}

ll_multitoken *ll_multitoken_new(const char **paths, size_t n_paths, ll_language *lang,
                                 char *err, size_t errsz) {
    ll_multitoken *mt = (ll_multitoken *)calloc(1, sizeof(ll_multitoken));
    if (!mt) {
        ll_set_error(err, errsz, "out of memory");
        return NULL;
    }
    ll_strmap_init(&mt->by_key);
    ll_strmap_init(&mt->by_nospace);
    for (size_t i = 0; i < n_paths; i++) {
        if (mt_load_file(mt, paths[i], lang, err, errsz) != 0) {
            ll_multitoken_free(mt);
            return NULL;
        }
    }
    mt_sort_entries(mt);
    return mt;
}

void ll_multitoken_free(ll_multitoken *mt) {
    if (!mt) return;
    ll_strmap_free(&mt->by_key, mt_entry_free);
    ll_strmap_free(&mt->by_nospace, mt_list_free);
    free(mt->entries);
    free(mt);
}

static int mt_discard_run_on_words(ll_language *lang, mt_misspelled misspelled, const char *word) {
    size_t n = 0;
    char **parts = mt_split_spaces(word, &n);
    int discard = 0;
    if (n == 2) {
        if (ll_is_capitalized_word(parts[1])) {
            discard = 0;
        } else if (!*parts[0] || !*parts[1]) {
            discard = 1;
        } else {
            /* sugg1a = parts[0] without last char; sugg1b = last char of parts[0] + parts[1] */
            int p0len = 0;
            uint32_t *p0cps = mt_to_cps(parts[0], &p0len);
            if (p0cps && p0len > 0) {
                char *s1a = mt_cps_to_utf8(p0cps, p0len - 1);
                char lastbuf[8];
                size_t lk = ll_utf8_encode(p0cps[p0len - 1], lastbuf);
                size_t p1l = strlen(parts[1]);
                char *s1b = (char *)malloc(lk + p1l + 1);
                if (s1b) {
                    memcpy(s1b, lastbuf, lk);
                    memcpy(s1b + lk, parts[1], p1l + 1);
                }
                int miss1a = misspelled(lang, s1a ? s1a : "");
                int miss1b = misspelled(lang, s1b ? s1b : "");
                if (!miss1a && !miss1b) discard = 1;
                free(s1a);
                free(s1b);
            }
            free(p0cps);
            if (!discard) {
                int p1len = 0;
                uint32_t *p1cps = mt_to_cps(parts[1], &p1len);
                if (p1cps && p1len > 0) {
                    char firstbuf[8];
                    size_t fk = ll_utf8_encode(p1cps[0], firstbuf);
                    size_t p0l = strlen(parts[0]);
                    char *s2a = (char *)malloc(p0l + fk + 1);
                    if (s2a) {
                        memcpy(s2a, parts[0], p0l);
                        memcpy(s2a + p0l, firstbuf, fk);
                        s2a[p0l + fk] = '\0';
                    }
                    char *s2b = mt_cps_to_utf8(p1cps + 1, p1len - 1);
                    int miss2a = misspelled(lang, s2a ? s2a : "");
                    int miss2b = misspelled(lang, s2b ? s2b : "");
                    discard = (!miss2a && !miss2b) ? 1 : 0;
                    free(s2a);
                    free(s2b);
                }
                free(p1cps);
            }
        }
    }
    mt_free_split(parts, n);
    return discard;
}

typedef struct {
    char *word;
    int weight;
    size_t order;
} mt_weighted;

static int mt_cmp_weighted(const void *pa, const void *pb) {
    const mt_weighted *a = (const mt_weighted *)pa;
    const mt_weighted *b = (const mt_weighted *)pb;
    if (a->weight != b->weight) return a->weight < b->weight ? -1 : 1;
    return a->order < b->order ? -1 : (a->order > b->order ? 1 : 0);
}

static void mt_add_weighted(mt_weighted **items, size_t *n, size_t *cap, const char *word, int weight) {
    if (*n == *cap) {
        size_t nc = *cap ? *cap * 2 : 8;
        mt_weighted *ni = (mt_weighted *)realloc(*items, nc * sizeof(mt_weighted));
        if (!ni) return;
        *items = ni;
        *cap = nc;
    }
    (*items)[*n].word = strdup(word);
    (*items)[*n].weight = weight;
    (*items)[*n].order = *n;
    (*n)++;
}

static char *mt_normalize_zs_spaces(const char *s) {
    size_t len = strlen(s);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0, i = 0;
    while (i < len) {
        uint32_t cp;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        if (mt_is_space_cp(cp)) {
            out[o++] = ' ';
        } else {
            memcpy(out + o, s + i, k);
            o += k;
        }
        i += k;
    }
    out[o] = '\0';
    return out;
}

void ll_multitoken_set_extra(ll_multitoken *mt, ll_multitoken_extra extra) { mt->extra = extra; }

void ll_multitoken_set_exception(ll_multitoken *mt, int (*is_exception)(const char *original, const char *candidate)) {
    mt->is_exception = is_exception;
}

int ll_multitoken_suggest(ll_multitoken *mt, ll_language *lang, int (*misspelled)(ll_language *lang, const char *word),
                          const char *original_in, int are_tokens_accepted, ll_strvec *out) {
    if (!mt || !original_in || !out) return 0;
    char *original = mt_normalize_zs_spaces(original_in);
    if (!original) return 0;
    char *tmp1 = mt_replace_all(original, "- ", "-");
    char *word = tmp1 ? mt_replace_all(tmp1, " -", "-") : NULL;
    free(tmp1);
    if (!word) {
        free(original);
        return 0;
    }
    if (mt_discard_run_on_words(lang, misspelled, word)) {
        free(original);
        free(word);
        return 0;
    }
    char *normalized = mt_normalize_key(word);
    if (!normalized || !*normalized) {
        free(original);
        free(word);
        free(normalized);
        return 0;
    }
    mt_weighted *weighted = NULL;
    size_t n_weighted = 0, cap_weighted = 0;
    char *no_spaces = mt_remove_spaces(normalized);
    if (no_spaces) {
        mt_list *cl = (mt_list *)ll_strmap_get(&mt->by_nospace, no_spaces);
        if (cl) {
            if (mt_stop_searching(mt, cl, original)) {
                free(no_spaces);
                free(normalized);
                free(word);
                free(original);
                return 0;
            }
            for (size_t i = 0; i < cl->n; i++)
                mt_add_weighted(&weighted, &n_weighted, &cap_weighted, cl->items[i], 0);
        }
        free(no_spaces);
    }
    if (n_weighted == 0) {
        size_t n_word_parts = 0;
        char **word_parts = mt_split_spaces(normalized, &n_word_parts);
        int word_len = mt_cp_len(word);
        int min_len = word_len - 3;
        int max_len = word_len + 3;
        uint32_t first_cp = mt_first_cp(normalized);
        for (size_t ei = 0; ei < mt->n_entries; ei++) {
            mt_entry *e = mt->entries[ei];
            if (mt_first_cp(e->key) != first_cp) continue;
            int cand_len = mt_cp_len(e->key);
            if (cand_len < min_len || cand_len > max_len) continue;
            mt_list *cl = &e->cands;
            if (mt_stop_searching(mt, cl, original)) {
                mt_free_split(word_parts, n_word_parts);
                goto done_empty;
            }
            int distance = mt_accepted_distance(e->key, normalized, word_parts, n_word_parts);
            if (distance == 0) {
                for (size_t i = 0; i < cl->n; i++)
                    mt_add_weighted(&weighted, &n_weighted, &cap_weighted, cl->items[i], 0);
                if (n_weighted == 2) break;
                continue;
            }
            if (distance > 0) {
                for (size_t i = 0; i < cl->n; i++)
                    mt_add_weighted(&weighted, &n_weighted, &cap_weighted, cl->items[i], distance);
            }
        }
        mt_free_split(word_parts, n_word_parts);
    }
    if (mt->extra) {
        ll_weighted_vec more = {0};
        int same = 0;
        mt->extra(lang, word, &more);
        for (size_t i = 0; i < more.n && !same; i++) {
            same = strcmp(more.items[i].word, original) == 0;
            if (!same) mt_add_weighted(&weighted, &n_weighted, &cap_weighted, more.items[i].word, more.items[i].weight);
        }
        ll_weighted_vec_free(&more);
        if (same) goto done_empty;
    }
    if (n_weighted == 0) goto done_empty;
    if (n_weighted > 1) qsort(weighted, n_weighted, sizeof(mt_weighted), mt_cmp_weighted);
    {
        int first_weight = weighted[0].weight;
        if (are_tokens_accepted) {
            char *up = ll_utf8_toupper(weighted[0].word);
            int same_upper = up && strcmp(up, original) == 0;
            free(up);
            if (same_upper) goto done_empty;
            if (first_weight > 1) goto done_empty;
        }
        for (size_t i = 0; i < n_weighted; i++) {
            if (weighted[i].weight - first_weight < 1) {
                int dup = 0;
                for (size_t k = 0; k < out->n; k++)
                    if (strcmp(out->items[k], weighted[i].word) == 0) {
                        dup = 1;
                        break;
                    }
                if (!dup) ll_strvec_push(out, weighted[i].word);
            }
        }
    }
    for (size_t i = 0; i < n_weighted; i++) free(weighted[i].word);
    free(weighted);
    free(normalized);
    free(word);
    free(original);
    return 0;
done_empty:
    for (size_t i = 0; i < n_weighted; i++) free(weighted[i].word);
    free(weighted);
    free(normalized);
    free(word);
    free(original);
    return 0;
}

int ll_speller_rejects(ll_language *lang, const char *word) {
    return lang->speller ? ll_speller_is_misspelled(lang->speller, word) : 0;
}
