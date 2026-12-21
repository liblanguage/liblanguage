#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup_or_null(const char *s) {
    if (!s) return NULL;
    return strdup(s);
}

int ll_readings_push(ll_reading **arr, size_t *n, size_t *cap,
                     const char *token, const char *lemma, const char *pos) {
    if (*n == *cap) {
        size_t nc = *cap ? *cap * 2 : 4;
        ll_reading *ni = (ll_reading *)realloc(*arr, nc * sizeof(ll_reading));
        if (!ni) return -1;
        *arr = ni;
        *cap = nc;
    }
    (*arr)[*n].token = strdup(token ? token : "");
    (*arr)[*n].lemma = dup_or_null(lemma);
    (*arr)[*n].pos = dup_or_null(pos);
    if (!(*arr)[*n].token) return -1;
    (*n)++;
    return 0;
}

void ll_readings_free(ll_reading *r, size_t n) {
    if (!r) return;
    for (size_t i = 0; i < n; i++) {
        free(r[i].token);
        free(r[i].lemma);
        free(r[i].pos);
    }
    free(r);
}

static void tagged_vec_clear(ll_tagged_vec *v) {
    if (!v) return;
    for (size_t i = 0; i < v->n; i++) {
        free(v->items[i].lemma);
        free(v->items[i].tag);
    }
    free(v->items);
    v->items = NULL;
    v->n = v->cap = 0;
}

static void tagged_vec_free(void *p) {
    ll_tagged_vec *v = (ll_tagged_vec *)p;
    if (!v) return;
    tagged_vec_clear(v);
    free(v);
}

static int tagged_vec_push(ll_tagged_vec *v, const char *lemma, const char *tag) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 4;
        ll_manual_entry *ni = (ll_manual_entry *)realloc(v->items, nc * sizeof(ll_manual_entry));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    v->items[v->n].lemma = strdup(lemma ? lemma : "");
    v->items[v->n].tag = strdup(tag ? tag : "");
    v->n++;
    return 0;
}

static void load_manual_tagger(const char *path, ll_strmap *map) {
    if (!path || !*path) return;
    char *content = NULL;
    char dummy[128];
    if (ll_read_file(path, &content, NULL, dummy, sizeof(dummy)) != 0) return;
    char *saveptr = NULL;
    for (char *line = strtok_r(content, "\n", &saveptr); line; line = strtok_r(NULL, "\n", &saveptr)) {
        /* trim */
        while (*line && isspace((unsigned char)*line)) line++;
        size_t l = strlen(line);
        while (l > 0 && isspace((unsigned char)line[l - 1])) line[--l] = '\0';
        if (!*line || *line == '#') continue;
        char *hash = strchr(line, '#');
        if (hash) {
            *hash = '\0';
            l = strlen(line);
            while (l > 0 && isspace((unsigned char)line[l - 1])) line[--l] = '\0';
        }
        char *f1 = line;
        char *t1 = strchr(f1, '\t');
        if (!t1) continue;
        *t1++ = '\0';
        char *t2 = strchr(t1, '\t');
        if (!t2) continue;
        *t2++ = '\0';
        char *f2 = t1;
        char *f3 = t2;
        /* Only three fields; if there is a tab in f3, ignore the line. */
        if (strchr(f3, '\t')) continue;
        while (*f1 && isspace((unsigned char)*f1)) f1++;
        while (*f2 && isspace((unsigned char)*f2)) f2++;
        while (*f3 && isspace((unsigned char)*f3)) f3++;
        if (!*f1 || !*f3) continue;
        ll_tagged_vec *v = (ll_tagged_vec *)ll_strmap_get(map, f1);
        if (!v) {
            v = (ll_tagged_vec *)calloc(1, sizeof(ll_tagged_vec));
            if (!v) break;
            if (ll_strmap_put(map, f1, v, tagged_vec_free) != 0) {
                tagged_vec_free(v);
                break;
            }
        }
        tagged_vec_push(v, f2, f3);
    }
    free(content);
}

int ll_tagger_init(ll_tagger *t, const char *dict_path, const char *info_path,
                   const char *added_path, const char *added_custom_path,
                   const char *removed_path, const char *removed_custom_path,
                   char *err, size_t errsz) {
    memset(t, 0, sizeof(*t));
    ll_strmap_init(&t->added);
    ll_strmap_init(&t->removed);
    if (ll_morph_dict_load(dict_path, info_path, &t->dict, err, errsz) != 0) return -1;
    load_manual_tagger(added_path, &t->added);
    load_manual_tagger(added_custom_path, &t->added);
    load_manual_tagger(removed_path, &t->removed);
    load_manual_tagger(removed_custom_path, &t->removed);
    return 0;
}

void ll_tagger_free(ll_tagger *t) {
    if (!t) return;
    ll_morph_dict_free(&t->dict);
    ll_strmap_free(&t->added, tagged_vec_free);
    ll_strmap_free(&t->removed, tagged_vec_free);
    memset(t, 0, sizeof(*t));
}

/* Combines manual additions + binary dictionary - removals, mirroring CombiningTagger. */
static int raw_tag(ll_tagger *t, const char *word, ll_tagged_vec *out) {
    memset(out, 0, sizeof(*out));
    ll_tagged_vec *add = (ll_tagged_vec *)ll_strmap_get(&t->added, word);
    if (add) {
        for (size_t i = 0; i < add->n; i++) tagged_vec_push(out, add->items[i].lemma, add->items[i].tag);
    }
    ll_morph_entries me;
    if (ll_morph_lookup(&t->dict, word, &me) != 0) {
        tagged_vec_clear(out);
        return -1;
    }
    for (size_t i = 0; i < me.n; i++) tagged_vec_push(out, me.items[i].stem, me.items[i].tag);
    ll_morph_entries_free(&me);
    ll_tagged_vec *rem = (ll_tagged_vec *)ll_strmap_get(&t->removed, word);
    if (rem && rem->n > 0) {
        size_t w = 0;
        for (size_t i = 0; i < out->n; i++) {
            int drop = 0;
            for (size_t j = 0; j < rem->n; j++) {
                if (strcmp(out->items[i].lemma, rem->items[j].lemma) == 0 &&
                    strcmp(out->items[i].tag, rem->items[j].tag) == 0) {
                    drop = 1;
                    break;
                }
            }
            if (drop) {
                free(out->items[i].lemma);
                free(out->items[i].tag);
            } else {
                out->items[w++] = out->items[i];
            }
        }
        out->n = w;
    }
    return 0;
}

static void add_reading_unique(ll_reading **arr, size_t *n, size_t *cap,
                               const char *token, const char *lemma, const char *pos) {
    for (size_t i = 0; i < *n; i++) {
        const char *p = (*arr)[i].pos;
        const char *l = (*arr)[i].lemma;
        if (strcmp((*arr)[i].token, token) == 0 &&
            ((!p && !pos) || (p && pos && strcmp(p, pos) == 0)) &&
            ((!l && !lemma) || (l && lemma && strcmp(l, lemma) == 0)))
            return;
    }
    ll_readings_push(arr, n, cap, token, lemma, pos);
}

static void add_tagged(ll_reading **arr, size_t *n, size_t *cap, const char *word, const ll_tagged_vec *tv) {
    for (size_t i = 0; i < tv->n; i++)
        add_reading_unique(arr, n, cap, word, tv->items[i].lemma, tv->items[i].tag);
}

static int is_emoji_token(const char *s) {
    if (!s || !*s) return 0;
    const char *p = s;
    while (*p) {
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) return 0;
        int ok = (cp >= 0x1F000 && cp <= 0x1FAFF) || (cp >= 0x2600 && cp <= 0x27BF) ||
                 cp == 0xFE0F || cp == 0x200D;
        if (!ok) return 0;
        p += n;
    }
    return 1;
}

int ll_tagger_lookup_exact(ll_tagger *t, const char *word, ll_reading **out, size_t *out_n) {
    *out = NULL;
    *out_n = 0;
    ll_tagged_vec tv;
    if (raw_tag(t, word, &tv) != 0) return -1;
    size_t cap = 0;
    for (size_t i = 0; i < tv.n; i++)
        ll_readings_push(out, out_n, &cap, word, tv.items[i].lemma, tv.items[i].tag);
    tagged_vec_clear(&tv);
    return 0;
}

int ll_tagger_tag_word(ll_tagger *t, const char *word, ll_reading **out, size_t *out_n) {
    *out = NULL;
    *out_n = 0;
    size_t cap = 0;
    char *lower = ll_utf8_tolower(word);
    if (!lower) return -1;
    int is_lower = strcmp(word, lower) == 0;
    int is_mixed = ll_is_mixed_case_word(word);
    int is_all_upper = ll_is_all_uppercase(word);

    ll_tagged_vec tv;
    if (raw_tag(t, word, &tv) != 0) {
        free(lower);
        return -1;
    }
    add_tagged(out, out_n, &cap, word, &tv);
    tagged_vec_clear(&tv);
    if (!is_lower && !is_mixed) {
        if (raw_tag(t, lower, &tv) == 0) {
            add_tagged(out, out_n, &cap, word, &tv);
            tagged_vec_clear(&tv);
        }
    }
    if (is_all_upper && t->tag_all_upper_with_upper_first) {
        char *fu = ll_utf8_upper_first(lower);
        if (fu && raw_tag(t, fu, &tv) == 0) {
            add_tagged(out, out_n, &cap, word, &tv);
            tagged_vec_clear(&tv);
        }
        free(fu);
    }
    if (is_lower && *out_n == 0 && t->tag_lowercase_with_uppercase) {
        char *fu = ll_utf8_upper_first(lower);
        if (fu && raw_tag(t, fu, &tv) == 0) {
            add_tagged(out, out_n, &cap, word, &tv);
            tagged_vec_clear(&tv);
        }
        free(fu);
    }
    if (*out_n == 0 && !is_mixed && t->additional_tags)
        t->additional_tags(t, word, out, out_n, &cap);
    if (*out_n == 0) {
        if (is_emoji_token(word))
            add_reading_unique(out, out_n, &cap, word, "_emoji_", "_emoji_");
        else
            add_reading_unique(out, out_n, &cap, word, NULL, NULL);
    }
    free(lower);
    return 0;
}

static void append_exact_readings(ll_tagger *t, const char *lookup_word, const char *token,
                                  ll_reading **out, size_t *out_n, size_t *cap) {
    ll_reading *r = NULL;
    size_t rn = 0;
    if (ll_tagger_lookup_exact(t, lookup_word, &r, &rn) != 0) return;
    for (size_t i = 0; i < rn; i++)
        ll_readings_push(out, out_n, cap, token, r[i].lemma, r[i].pos);
    ll_readings_free(r, rn);
}

static char *replace_typographic_apostrophe(const char *s) {
    size_t len = strlen(s);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        if ((unsigned char)s[i] == 0xE2 && i + 2 < len && (unsigned char)s[i + 1] == 0x80 &&
            (unsigned char)s[i + 2] == 0x99) {
            out[o++] = '\'';
            i += 3;
        } else {
            out[o++] = s[i++];
        }
    }
    out[o] = '\0';
    return out;
}

int ll_tagger_tag_word_en(ll_tagger *t, const char *word, ll_reading **out, size_t *out_n) {
    *out = NULL;
    *out_n = 0;
    size_t cap = 0;
    char *w = ll_utf8_len(word) > 1 ? replace_typographic_apostrophe(word) : strdup(word);
    if (!w) return -1;
    char *lower = ll_utf8_tolower(w);
    if (!lower) {
        free(w);
        return -1;
    }
    int is_lower = strcmp(w, lower) == 0;
    int is_mixed = ll_is_mixed_case_word(w);
    int is_all_upper = ll_is_all_uppercase(w);
    append_exact_readings(t, w, w, out, out_n, &cap);
    if (!is_lower && !is_mixed)
        append_exact_readings(t, lower, w, out, out_n, &cap);
    if (*out_n == 0 && is_all_upper) {
        char *fu = ll_utf8_upper_first(lower);
        if (fu) {
            append_exact_readings(t, fu, w, out, out_n, &cap);
            free(fu);
        }
    }
    size_t ll = strlen(lower);
    if (*out_n == 0 && ll >= 3 && strcmp(lower + ll - 3, "in'") == 0) {
        char *corrected = strdup(w);
        if (corrected) {
            size_t wl = strlen(corrected);
            corrected[wl - 1] = is_all_upper ? 'G' : 'g';
            append_exact_readings(t, corrected, w, out, out_n, &cap);
            if (!is_lower && !is_mixed) {
                char *cl = ll_utf8_tolower(corrected);
                if (cl) {
                    append_exact_readings(t, cl, w, out, out_n, &cap);
                    free(cl);
                }
            }
            free(corrected);
        }
    }
    if (*out_n == 0) ll_readings_push(out, out_n, &cap, w, NULL, NULL);
    free(lower);
    free(w);
    return 0;
}
