#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* Direct port of LanguageTool's MultiWordChunker. The older chunkers in
 * disambig.c only cover the options used by the first language packs; this one
 * supports every constructor option plus setIgnoreSpelling() and
 * setRemovePreviousTags(). */

#define MWC_MAX_TOKENS 20

typedef struct {
    char *tag;
    char *lemma;
} mwc_entry;

struct ll_mw_chunker {
    ll_strmap start_space; /* first space-delimited part -> max number of parts */
    ll_strmap full_space;
    ll_strmap full_no_space;
    unsigned flags;
};

static void mwc_entry_free(void *p) {
    mwc_entry *e = (mwc_entry *)p;
    if (!e) return;
    free(e->tag);
    free(e->lemma);
    free(e);
}

/* StringTools.isCamelCase: [a-z]+[A-Z][A-Za-z]+ */
static int mwc_is_camel_case(const char *s) {
    const char *p = s;
    while (*p >= 'a' && *p <= 'z') p++;
    if (p == s || !(*p >= 'A' && *p <= 'Z')) return 0;
    p++;
    if (!*p) return 0;
    for (; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z'))) return 0;
    return 1;
}

static int mwc_starts_lower(const char *s, size_t len) {
    uint32_t cp = 0;
    if (len == 0 || ll_utf8_decode(s, &cp) == 0) return 0;
    char buf[8] = {0};
    size_t n = ll_utf8_decode(s, &cp);
    memcpy(buf, s, n);
    char *up = ll_utf8_toupper(buf);
    int lower = up && ll_utf8_is_letter(cp) && !ll_utf8_is_upper(cp) && strcmp(up, buf) != 0;
    free(up);
    return lower;
}

/* StringTools.allStartWithLowercase for texts with at least two parts. */
static int mwc_all_start_lower(const char *s) {
    while (*s) {
        const char *e = strchr(s, ' ');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        if (!mwc_starts_lower(s, len)) return 0;
        s = e ? e + 1 : s + len;
    }
    return 1;
}

static int mwc_titlecase_exception(const char *word) {
    static const char *const words[] = {
        "of", "in", "on", "the", "a", "an", "and", "or",
        "e", "ou", "que", "de", "do", "dos", "da", "das", "o", "os", "as", "no", "nos", "na", "nas",
        "ao", "aos", "à", "às",
        "et", "qui", "du", "des", "en", "le", "les", "la", "un", "une", "au", "aux",
        "y", "u", "el", "los", "las", "unos", "una", "unas", "del", "nel", "al",
        "von", "im", "am", "vom", "und", "oder", "dass", "ob", "der", "die", "das", "dem", "den",
        "ein", "eines", "einem", "einen", "einer", "eine", "kein", "keines", "keinem", "keinen",
        "keiner", "keine",
        "van", "het", "een"
    };
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++)
        if (strcmp(words[i], word) == 0) return 1;
    return 0;
}

/* smart = 0: WordUtils.capitalize; smart = 1: StringTools.titlecaseGlobal. The
 * input parts all start with a lowercase letter. */
static char *mwc_titlecase(const char *s, int smart) {
    size_t cap = strlen(s) * 2 + 8, o = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    int first = 1;
    while (*s) {
        const char *e = strchr(s, ' ');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        char *part = strndup(s, len);
        char *up = part ? ((smart && !first && mwc_titlecase_exception(part)) ? strdup(part)
                                                                              : ll_utf8_upper_first(part))
                        : NULL;
        free(part);
        if (!up || o + strlen(up) + 2 > cap) {
            free(up);
            free(out);
            return NULL;
        }
        if (!first) out[o++] = ' ';
        size_t ul = strlen(up);
        memcpy(out + o, up, ul);
        o += ul;
        free(up);
        first = 0;
        s = e ? e + 1 : s + len;
    }
    out[o] = '\0';
    return out;
}

static void mwc_put(ll_mw_chunker *c, const char *variant, const char *tag, const char *lemma) {
    int has_space = strchr(variant, ' ') != NULL && variant[0] != ' ';
    mwc_entry *e = (mwc_entry *)calloc(1, sizeof(*e));
    if (!e) return;
    e->tag = strdup(tag);
    e->lemma = strdup(lemma);
    if (!e->tag || !e->lemma ||
        ll_strmap_put(has_space ? &c->full_space : &c->full_no_space, variant, e, mwc_entry_free) != 0) {
        mwc_entry_free(e);
        return;
    }
    if (!has_space) return;
    size_t parts = 1;
    for (const char *p = variant; *p; p++)
        if (*p == ' ') parts++;
    char *first = strndup(variant, strcspn(variant, " "));
    if (!first) return;
    if ((size_t)(uintptr_t)ll_strmap_get(&c->start_space, first) < parts)
        ll_strmap_put(&c->start_space, first, (void *)(uintptr_t)parts, NULL);
    free(first);
}

static void mwc_add(ll_mw_chunker *c, const char *form, const char *tag) {
    const ll_strmap *map = strchr(form, ' ') ? &c->full_space : &c->full_no_space;
    char *variants[4] = {NULL, NULL, NULL, NULL};
    if ((c->flags & LL_MWC_ALL_UPPER) && !mwc_is_camel_case(form)) {
        char *up = ll_utf8_toupper(form);
        if (up && strcmp(up, form) != 0 && !ll_strmap_get(map, up)) variants[0] = up;
        else free(up);
    }
    if (c->flags & LL_MWC_FIRST_CAPITALIZED) {
        char *fc = ll_utf8_upper_first(form);
        int add_fc = fc && strcmp(fc, form) != 0 && !ll_strmap_get(map, fc);
        if (fc && (c->flags & LL_MWC_TITLECASE) && strchr(form, ' ') && mwc_all_start_lower(form)) {
            char *naive = mwc_titlecase(form, 0);
            char *smart = mwc_titlecase(form, 1);
            if (naive && smart && strcmp(smart, fc) != 0 && strcmp(smart, naive) != 0 &&
                strcmp(smart, form) != 0)
                variants[3] = smart;
            else
                free(smart);
            if (naive && strcmp(naive, fc) != 0 && strcmp(naive, form) != 0) variants[2] = naive;
            else free(naive);
        }
        if (add_fc) variants[1] = fc;
        else free(fc);
    }
    mwc_put(c, form, tag, form);
    for (int i = 0; i < 4; i++) {
        if (variants[i]) mwc_put(c, variants[i], tag, form);
        free(variants[i]);
    }
}

static char *mwc_trim(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t l = strlen(s);
    while (l > 0 && isspace((unsigned char)s[l - 1])) s[--l] = '\0';
    return s;
}

/* GermanLineExpander: "word/ESN" also adds word+e, word+s and word+n. */
static int mwc_expand_suffixes(ll_mw_chunker *c, char *line, const char *tag) {
    char *slash = strrchr(line, '/');
    if (!slash || !slash[1] || slash[1 + strspn(slash + 1, "ESN")]) return 0;
    char *first_slash = strchr(line, '/');
    char *flags = first_slash + 1;
    flags[strcspn(flags, "/")] = '\0';
    *first_slash = '\0';
    char *base = mwc_trim(line);
    if (!*base) return 1;
    mwc_add(c, base, tag);
    size_t l = strlen(base);
    char *buf = (char *)malloc(l + 2);
    if (!buf) return 1;
    memcpy(buf, base, l);
    buf[l + 1] = '\0';
    static const char codes[] = "ESN";
    for (int i = 0; i < 3; i++) {
        if (!strchr(flags, codes[i])) continue;
        buf[l] = (char)tolower((unsigned char)codes[i]);
        mwc_add(c, buf, tag);
    }
    free(buf);
    return 1;
}

ll_mw_chunker *ll_mw_chunker_load(const char *path, unsigned flags, const char *default_tag) {
    char *content = NULL;
    char dummy[128];
    if (ll_read_file(path, &content, NULL, dummy, sizeof(dummy)) != 0) return NULL;
    ll_mw_chunker *c = (ll_mw_chunker *)calloc(1, sizeof(*c));
    if (!c) {
        free(content);
        return NULL;
    }
    ll_strmap_init(&c->start_space);
    ll_strmap_init(&c->full_space);
    ll_strmap_init(&c->full_no_space);
    c->flags = flags;
    char separators[8] = "\t";
    char *save = NULL;
    for (char *raw = strtok_r(content, "\n", &save); raw; raw = strtok_r(NULL, "\n", &save)) {
        char *line = mwc_trim(raw);
        if (strncmp(line, "#separatorRegExp=", 17) == 0) {
            const char *re = line + 17;
            size_t n = 0;
            if (strstr(re, "\\t") || strchr(re, '\t')) separators[n++] = '\t';
            if (strchr(re, ';')) separators[n++] = ';';
            separators[n] = '\0';
        }
        if (!*line || *line == '#') continue;
        line[strcspn(line, "#")] = '\0';
        line = mwc_trim(line);
        if (!*line) continue;
        if (default_tag) {
            if (!mwc_expand_suffixes(c, line, default_tag)) mwc_add(c, line, default_tag);
            continue;
        }
        size_t form_len = strcspn(line, separators);
        if (!line[form_len] || form_len == 0) continue;
        line[form_len] = '\0';
        char *tag = line + form_len + 1;
        if (*tag) mwc_add(c, line, tag);
    }
    free(content);
    return c;
}

void ll_mw_chunker_free(ll_mw_chunker *c) {
    if (!c) return;
    ll_strmap_free(&c->start_space, NULL);
    ll_strmap_free(&c->full_space, mwc_entry_free);
    ll_strmap_free(&c->full_no_space, mwc_entry_free);
    free(c);
}

/* AnalyzedTokenReadings.addReading(): a trailing reading without a POS tag is
 * replaced by the new reading. */
static void mwc_add_reading(ll_token *tok, const char *lemma, const char *pos) {
    if (tok->n_readings > 0) {
        ll_reading *last = &tok->readings[tok->n_readings - 1];
        if (!last->pos || !*last->pos) {
            free(last->token);
            free(last->lemma);
            free(last->pos);
            tok->n_readings--;
        }
    }
    ll_token_add_reading(tok, tok->text, lemma, pos);
}

static void mwc_add_boundary(ll_token *tok, const mwc_entry *e, int is_last) {
    size_t l = strlen(e->tag);
    char *tag = (char *)malloc(l + 4);
    if (!tag) return;
    size_t o = 0;
    tag[o++] = '<';
    if (is_last) tag[o++] = '/';
    memcpy(tag + o, e->tag, l);
    o += l;
    tag[o++] = '>';
    tag[o] = '\0';
    mwc_add_reading(tok, e->lemma, tag);
    free(tag);
}

static int mwc_has(const ll_token *tok, const char *pos, const char *lemma) {
    for (size_t i = 0; i < tok->n_readings; i++) {
        const ll_reading *r = &tok->readings[i];
        if (r->pos && r->lemma && strcmp(r->pos, pos) == 0 && strcmp(r->lemma, lemma) == 0) return 1;
    }
    return 0;
}

static void mwc_set_single(ll_token *tok, const char *lemma, const char *pos) {
    ll_reading *arr = NULL;
    size_t n = 0, cap = 0;
    ll_readings_push(&arr, &n, &cap, tok->text, lemma, pos);
    ll_token_set_readings(tok, arr, n);
}

static int mwc_append(char **buf, size_t *len, size_t *cap, const char *s, int space) {
    size_t sl = strlen(s);
    if (*len + sl + 2 > *cap) {
        size_t nc = (*len + sl + 2) * 2;
        char *nb = (char *)realloc(*buf, nc);
        if (!nb) return -1;
        *buf = nb;
        *cap = nc;
    }
    if (space) (*buf)[(*len)++] = ' ';
    memcpy(*buf + *len, s, sl + 1);
    *len += sl;
    return 0;
}

/* The longest multiword starting at token i, or NULL. */
static const ll_reading *mwc_longest(const ll_token *toks, int n, int i) {
    const ll_reading *best = NULL;
    int best_distance = 0;
    for (size_t r = 0; r < toks[i].n_readings; r++) {
        const ll_reading *rd = &toks[i].readings[r];
        if (!rd->pos || rd->pos[0] != '<' || rd->pos[1] == '/' || !rd->lemma) continue;
        size_t l = strlen(rd->pos);
        if (rd->pos[l - 1] != '>') continue;
        char *close = (char *)malloc(l + 2);
        if (!close) return best;
        close[0] = '<';
        close[1] = '/';
        memcpy(close + 2, rd->pos + 1, l);
        for (int d = 1; i + d < n; d++) {
            if (!mwc_has(&toks[i + d], close, rd->lemma)) continue;
            if (d >= best_distance) {
                best_distance = d;
                best = rd;
            }
            break;
        }
        free(close);
    }
    return best;
}

static void mwc_remove_previous_tags(ll_token *toks, int n) {
    for (int i = 0; i < n; i++) {
        const ll_reading *start = mwc_longest(toks, n, i);
        if (!start) continue;
        size_t l = strlen(start->pos);
        char *tag = strndup(start->pos + 1, l - 2);
        char *lemma = strdup(start->lemma);
        char *close = (char *)malloc(l + 2);
        char *next = (char *)malloc(l + 8);
        if (!tag || !lemma || !close || !next) {
            free(tag);
            free(lemma);
            free(close);
            free(next);
            return;
        }
        close[0] = '<';
        close[1] = '/';
        memcpy(close + 2, start->pos + 1, l);
        if (strncmp(tag, "NC", 2) == 0 && strlen(tag) >= 4) {
            memcpy(next, "AQ0", 3);
            memcpy(next + 3, tag + 2, 2);
            memcpy(next + 5, "0", 2);
        } else if (strncmp(tag, "N ", 2) == 0) {
            next[0] = 'J';
            strcpy(next + 1, tag + 1);
        } else {
            strcpy(next, tag);
        }
        mwc_set_single(&toks[i], lemma, tag);
        for (i++; i < n; i++) {
            int last = mwc_has(&toks[i], close, lemma);
            mwc_set_single(&toks[i], lemma, next);
            if (last) break;
        }
        free(tag);
        free(lemma);
        free(close);
        free(next);
    }
}

void ll_mw_chunker_apply(const ll_mw_chunker *c, ll_sentence *s, const unsigned char *untagged) {
    if (!c) return;
    ll_token *toks = s->tokens;
    int n = (int)s->n_tokens;
    size_t cap = 128;
    char *buf = (char *)malloc(cap);
    if (!buf) return;
    for (int i = 1; i < n; i++) {
        /* Entries with spaces: only if the text up to the next whitespace starts one. */
        size_t len = 0;
        int ok = 1;
        for (int j = i; ok && j < n && (j == i || !toks[j].whitespace_before); j++)
            ok = mwc_append(&buf, &len, &cap, toks[j].text, 0) == 0;
        size_t parts = ok ? (size_t)(uintptr_t)ll_strmap_get(&c->start_space, buf) : 0;
        if (parts > 0) {
            size_t spaces = 0;
            len = 0;
            int width = 0; /* tokens plus whitespace, as counted by LanguageTool */
            for (int j = i; j < n; j++) {
                int space = j > i && toks[j].whitespace_before;
                if (space && ++spaces == parts) break;
                width += space;
                if (width++ >= MWC_MAX_TOKENS) break;
                if (mwc_append(&buf, &len, &cap, toks[j].text, space) != 0) break;
                const mwc_entry *e = (const mwc_entry *)ll_strmap_get(&c->full_space, buf);
                if (!e) continue;
                if (strcmp(e->tag, "_NONE_") != 0) {
                    if (j == i) {
                        mwc_add_reading(&toks[i], e->lemma, e->tag);
                    } else {
                        mwc_add_boundary(&toks[i], e, 0);
                        mwc_add_boundary(&toks[j], e, 1);
                    }
                }
                if (c->flags & LL_MWC_IGNORE_SPELLING)
                    for (int k = i; k <= j; k++) toks[k].ignore_spelling = 1;
            }
        }
        len = 0;
        for (int j = i; j < n && j - i < MWC_MAX_TOKENS && (j == i || !toks[j].whitespace_before); j++) {
            if (mwc_append(&buf, &len, &cap, toks[j].text, 0) != 0) break;
            const mwc_entry *e = (const mwc_entry *)ll_strmap_get(&c->full_no_space, buf);
            if (!e) continue;
            if (strcmp(e->tag, "_NONE_") != 0) {
                if (j == i) {
                    if (strcmp(e->tag, "NPCN000") != 0 || untagged[i])
                        mwc_add_reading(&toks[i], e->lemma, e->tag);
                } else {
                    mwc_add_boundary(&toks[i], e, 0);
                    mwc_add_boundary(&toks[j], e, 1);
                }
            }
            if (c->flags & LL_MWC_IGNORE_SPELLING)
                for (int k = i; k <= j; k++) toks[k].ignore_spelling = 1;
        }
    }
    free(buf);
    if (c->flags & LL_MWC_REMOVE_PREVIOUS_TAGS) mwc_remove_previous_tags(toks, n);
}
