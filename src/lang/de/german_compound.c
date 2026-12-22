#include "lang/de/german.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Port of jWordSplitter 4.7 (AbstractWordSplitter, GermanWordSplitter,
 * ExceptionSplits and GermanInterfixDisambiguator) as configured by
 * GermanCompoundTokenizer: interfixes are kept, parts have three or more
 * characters. */

#include "lang/de/german_compound_data.inc"

#define MIN_PART 3
#define MAX_WORD 70

static void strvec_free(void *p) {
    ll_strvec_free((ll_strvec *)p);
    free(p);
}

static char *trimmed(char *s) {
    while (isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

/* "Teil|wort", plus suffix on the last part. */
static int add_exception(ll_german *g, const char *line, const char *suffix) {
    ll_strvec *parts = (ll_strvec *)calloc(1, sizeof(*parts));
    char *copy = ll_de_join(line, suffix), *whole = (char *)malloc(strlen(line) + strlen(suffix) + 1);
    if (!parts || !copy || !whole) {
        free(parts);
        free(copy);
        free(whole);
        return -1;
    }
    size_t n = 0;
    for (const char *p = copy; *p; p++)
        if (*p != '|') whole[n++] = *p;
    whole[n] = '\0';
    char *save = NULL;
    for (char *p = strtok_r(copy, "|", &save); p; p = strtok_r(NULL, "|", &save)) ll_strvec_push(parts, p);
    char *key = ll_utf8_tolower(whole);
    int rc = key ? ll_strmap_put(&g->compound_exceptions, key, parts, strvec_free) : -1;
    if (rc != 0) strvec_free(parts);
    free(key);
    free(copy);
    free(whole);
    return rc;
}

static int add_word(ll_german *g, const char *word, intptr_t list) {
    char *lower = ll_utf8_tolower(word);
    int rc = lower ? 0 : -1;
    if (lower && *lower && !ll_strmap_get(&g->compound_words, lower))
        rc = ll_strmap_put(&g->compound_words, lower, (void *)list, NULL);
    free(lower);
    return rc;
}

int ll_german_compound_init(ll_german *g, const char *data_dir, char *err, size_t errsz) {
    char path[4096], *content = NULL, *save = NULL;
    int rc = 0;
    ll_strmap_init(&g->compound_words);
    ll_strmap_init(&g->compound_exceptions);
    snprintf(path, sizeof(path), "%s/jwordsplitter_words.txt", data_dir);
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) return -1;
    for (char *line = strtok_r(content, "\n", &save); line && rc == 0; line = strtok_r(NULL, "\n", &save))
        if (*line != '#') rc = add_word(g, trimmed(line), 1);
    free(content);
    for (size_t i = 0; extra_words[i] && rc == 0; i++) rc = add_word(g, extra_words[i], 2);

    snprintf(path, sizeof(path), "%s/jwordsplitter_exceptions.txt", data_dir);
    content = save = NULL;
    if (rc != 0 || ll_read_file(path, &content, NULL, err, errsz) != 0) return -1;
    for (char *line = strtok_r(content, "\n", &save); line && rc == 0; line = strtok_r(NULL, "\n", &save)) {
        line = trimmed(line);
        if (!*line || *line == '#') continue;
        char *flags = strstr(line, "/NS");
        if (flags) *flags = '\0';
        rc = add_exception(g, line, "");
        if (flags && rc == 0) rc = add_exception(g, line, "n") | add_exception(g, line, "s");
    }
    free(content);
    for (size_t i = 0; extra_exceptions[i] && rc == 0; i++) rc = add_exception(g, extra_exceptions[i], "");
    if (rc != 0) ll_set_error(err, errsz, "out of memory");
    return rc;
}

void ll_german_compound_free(ll_german *g) {
    ll_strmap_free(&g->compound_words, NULL);
    ll_strmap_free(&g->compound_exceptions, strvec_free);
}

/* The word being split; positions are characters. */
typedef struct {
    const ll_german *g;
    const char *word;
    size_t n;                /* characters */
    size_t at[MAX_WORD + 1]; /* byte offset of every character */
    int strict;
    char state[2][MAX_WORD + 1]; /* memo of split(): 0 = unknown, 1 = no split, 2 = done */
    ll_strvec memo[2][MAX_WORD + 1];
} splitter;

static size_t utf16_len(const char *s) {
    size_t n = 0;
    for (uint32_t cp; *s; n += cp > 0xFFFF ? 2 : 1) s += ll_utf8_decode(s, &cp);
    return n;
}

static int is_word(const ll_german *g, const char *s, intptr_t max_list) {
    char *lower = ll_utf8_tolower(s);
    intptr_t list = lower ? (intptr_t)ll_strmap_get(&g->compound_words, lower) : 0;
    free(lower);
    return list != 0 && list <= max_list;
}

static int splitter_init(splitter *sp, const ll_german *g, const char *word, int strict) {
    memset(sp, 0, sizeof(*sp));
    if (utf16_len(word) > MAX_WORD) return -1;
    sp->g = g;
    sp->word = word;
    sp->strict = strict;
    const char *p = word;
    for (uint32_t cp; *p; p += ll_utf8_decode(p, &cp)) sp->at[sp->n++] = (size_t)(p - word);
    sp->at[sp->n] = (size_t)(p - word);
    return 0;
}

static void splitter_free(splitter *sp) {
    for (size_t i = 0; i <= MAX_WORD; i++) {
        ll_strvec_free(&sp->memo[0][i]);
        ll_strvec_free(&sp->memo[1][i]);
    }
}

static char *part(const splitter *sp, size_t from, size_t to) {
    return strndup(sp->word + sp->at[from], sp->at[to] - sp->at[from]);
}

static int simple(const splitter *sp, size_t from, size_t to, intptr_t max_list) {
    if (to < from + MIN_PART) return 0;
    char *s = part(sp, from, to);
    int r = s && is_word(sp->g, s, max_list);
    free(s);
    return r;
}

/* ExceptionSplits.getExceptionSplitOrNull(): the pieces keep the word's case. */
static int push_exception(const ll_german *g, const char *word, ll_strvec *out) {
    char *lower = ll_utf8_tolower(word);
    const ll_strvec *parts = lower ? (const ll_strvec *)ll_strmap_get(&g->compound_exceptions, lower) : NULL;
    free(lower);
    if (!parts) return 0;
    const char *p = word;
    for (size_t i = 0; i < parts->n; i++) {
        const char *start = p;
        uint32_t cp;
        for (size_t k = ll_utf8_len(parts->items[i]); k > 0 && *p; k--) p += ll_utf8_decode(p, &cp);
        ll_strvec_push_owned(out, strndup(start, (size_t)(p - start)));
    }
    return 1;
}

static int exception_at(const splitter *sp, size_t from, size_t to, ll_strvec *out) {
    char *s = part(sp, from, to);
    int r = s && push_exception(sp->g, s, out);
    free(s);
    return r;
}

static void append(ll_strvec *out, const ll_strvec *in) {
    for (size_t i = 0; i < in->n; i++) ll_strvec_push(out, in->items[i]);
}

static const ll_strvec *split_prefix(splitter *sp, size_t end, int allow_interfix);

static int split_from_right(splitter *sp, size_t end, ll_strvec *out) {
    if (exception_at(sp, 0, end, out)) return 1;
    if (sp->strict) {
        /* The Java loop goes down to MIN_PART and keeps the last split it finds. */
        for (size_t i = MIN_PART; i + MIN_PART <= end; i++) {
            const ll_strvec *left = simple(sp, i, end, 2) ? split_prefix(sp, i, 1) : NULL;
            if (!left) continue;
            append(out, left);
            ll_strvec_push_owned(out, part(sp, i, end));
            return 1;
        }
        return 0;
    }
    int found = 0;
    for (size_t i = end; i-- > MIN_PART;) {
        if (i + MIN_PART > end) continue;
        ll_strvec parts = {0};
        if (exception_at(sp, i, end, &parts)) {
            ll_strvec_free(out);
            ll_strvec_push_owned(out, part(sp, 0, i));
            append(out, &parts);
            ll_strvec_free(&parts);
            return 1;
        }
        if (exception_at(sp, 0, i, &parts)) {
            ll_strvec_free(out);
            append(out, &parts);
            ll_strvec_push_owned(out, part(sp, i, end));
            ll_strvec_free(&parts);
            return 1;
        }
        if (simple(sp, i, end, 2)) {
            const ll_strvec *left = split_prefix(sp, i, 1);
            ll_strvec_free(out);
            if (left) append(out, left);
            else ll_strvec_push_owned(out, part(sp, 0, i));
        } else if (simple(sp, 0, i, 2)) {
            ll_strvec_free(out);
            ll_strvec_push_owned(out, part(sp, 0, i));
        } else {
            continue;
        }
        ll_strvec_push_owned(out, part(sp, i, end));
        found = 1;
    }
    return found;
}

/* The interfix (Fugenelement) at the end of the first end characters. */
static const char *interfix(const splitter *sp, size_t end) {
    char last = end > 0 ? sp->word[sp->at[end - 1]] : '\0';
    char before = end > 1 ? sp->word[sp->at[end - 2]] : '\0';
    if (last == '-') return before == 's' || before == 'S' ? "s-" : "-";
    return last == 's' || last == 'S' ? "s" : NULL;
}

static const ll_strvec *split_prefix(splitter *sp, size_t end, int allow_interfix) {
    char *state = &sp->state[allow_interfix][end];
    ll_strvec *out = &sp->memo[allow_interfix][end];
    if (*state) return *state == 2 ? out : NULL;
    const char *fix = interfix(sp, end);
    size_t stem = fix ? end - strlen(fix) : end;
    int found = 1;
    if (exception_at(sp, 0, end, out)) {
        /* done */
    } else if (simple(sp, 0, end, 2)) {
        ll_strvec_push_owned(out, part(sp, 0, end));
    } else if (fix && allow_interfix && simple(sp, 0, stem, 2)) {
        ll_strvec_push_owned(out, part(sp, 0, stem));
        ll_strvec_push(out, fix);
    } else if (!split_from_right(sp, end, out)) {
        found = fix && split_from_right(sp, stem, out);
        if (found) ll_strvec_push(out, fix);
    }
    *state = found ? 2 : 1;
    return found ? out : NULL;
}

static void append_s(char **s) {
    char *joined = ll_de_join(*s, "s");
    if (!joined) return;
    free(*s);
    *s = joined;
}

static void remove_at(ll_strvec *v, size_t i) {
    free(v->items[i]);
    memmove(&v->items[i], &v->items[i + 1], (--v->n - i) * sizeof(v->items[0]));
}

/* GermanInterfixDisambiguator.disambiguate() */
static void attach_interfixes(const ll_german *g, ll_strvec *v) {
    if (v->n > 1) {
        char *last = v->items[v->n - 1];
        if (strcmp(last, "samt") == 0 || strcmp(last, "samts") == 0 || strcmp(last, "samtes") == 0) {
            append_s(&v->items[v->n - 2]);
            memmove(last, last + 1, strlen(last));
            return;
        }
    }
    for (size_t i = v->n; i-- > 2;) {
        if (strcmp(v->items[i - 1], "s") != 0) continue;
        char *with_s = ll_de_join("s", v->items[i]);
        int merge = with_s && (!is_word(g, with_s, 1) || strcmp(v->items[i - 2], "Verhalten") == 0);
        free(with_s);
        if (!merge) continue;
        append_s(&v->items[i - 2]);
        remove_at(v, i - 1);
    }
}

static void clean_hyphens(ll_strvec *v) {
    for (size_t i = 0; i < v->n; i++) {
        char *s = v->items[i];
        size_t n = strlen(s);
        if (n > 0 && s[n - 1] == '-') s[n - 1] = '\0';
        else if (*s == '-') memmove(s, s + 1, n);
    }
}

void ll_german_split(const ll_german *g, const char *word, int strict, ll_strvec *out) {
    splitter sp;
    if (splitter_init(&sp, g, word, strict) != 0) {
        ll_strvec_push(out, word);
        return;
    }
    if (push_exception(g, word, out)) return;
    const ll_strvec *parts = split_prefix(&sp, sp.n, 0);
    if (parts) {
        append(out, parts);
        attach_interfixes(g, out);
        clean_hyphens(out);
    } else {
        ll_strvec_push(out, word);
    }
    splitter_free(&sp);
}

/* ------------------------------------------------------------------ */

static ll_strvec *new_split(ll_german_splits *s) {
    if (s->n == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 8;
        ll_strvec *p = (ll_strvec *)realloc(s->items, cap * sizeof(*p));
        if (!p) return NULL;
        s->items = p;
        s->cap = cap;
    }
    memset(&s->items[s->n], 0, sizeof(s->items[0]));
    return &s->items[s->n++];
}

void ll_german_splits_free(ll_german_splits *s) {
    for (size_t i = 0; i < s->n; i++) ll_strvec_free(&s->items[i]);
    free(s->items);
    memset(s, 0, sizeof(*s));
}

static int same_split(const ll_strvec *a, const ll_strvec *b) {
    if (a->n != b->n) return 0;
    for (size_t i = 0; i < a->n; i++)
        if (strcmp(a->items[i], b->items[i]) != 0) return 0;
    return 1;
}

static void splits_of(const splitter *sp, size_t from, size_t to, ll_german_splits *out);

static void one_sided(const splitter *sp, size_t from, size_t to, int from_left, ll_german_splits *out) {
    size_t n = to - from;
    if (n <= 2 * MIN_PART) return;
    for (size_t k = MIN_PART; k < n - MIN_PART; k++) {
        size_t cut = from_left ? from + k : to - k;
        if (!(from_left ? simple(sp, from, cut, 1) : simple(sp, cut, to, 1))) continue;
        ll_strvec *v = new_split(out);
        if (!v) return;
        ll_strvec_push_owned(v, part(sp, from, cut));
        ll_strvec_push_owned(v, part(sp, cut, to));
        ll_german_splits rest = {0};
        if (from_left) splits_of(sp, cut, to, &rest);
        else splits_of(sp, from, cut, &rest);
        for (size_t i = 0; i < rest.n && (v = new_split(out)); i++) {
            if (from_left) ll_strvec_push_owned(v, part(sp, from, cut));
            append(v, &rest.items[i]);
            if (!from_left) ll_strvec_push_owned(v, part(sp, cut, to));
        }
        ll_german_splits_free(&rest);
    }
}

static void splits_of(const splitter *sp, size_t from, size_t to, ll_german_splits *out) {
    one_sided(sp, from, to, 1, out);
    ll_german_splits right = {0};
    one_sided(sp, from, to, 0, &right);
    for (size_t i = 0; i < right.n; i++) {
        int known = 0;
        for (size_t j = 0; j < out->n && !known; j++) known = same_split(&out->items[j], &right.items[i]);
        ll_strvec *v = known ? NULL : new_split(out);
        if (v) append(v, &right.items[i]);
    }
    ll_german_splits_free(&right);
}

void ll_german_all_splits(const ll_german *g, const char *word, ll_german_splits *out) {
    splitter sp;
    if (splitter_init(&sp, g, word, 1) == 0) splits_of(&sp, 0, sp.n, out);
}
