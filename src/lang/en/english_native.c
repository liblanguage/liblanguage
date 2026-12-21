#include "core/internal.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Native English rules that LanguageTool implements in Java (not in
 * grammar.xml). Currently EN_A_VS_AN (AvsAnRule). */

static const char *const A_MSG =
    "Use \"a\" instead of 'an' if the following word doesn't start with a vowel sound, "
    "e.g. 'a sentence', 'a university'.";
static const char *const AN_MSG =
    "Use \"an\" instead of 'a' if the following word starts with a vowel sound, "
    "e.g. 'an article', 'an hour'.";
static const char *const SHORT_MSG = "Wrong article";

static int push_avsan_match(ll_rule_match_vec *out, ll_rule *rule, size_t from, size_t to,
                            const char *message, const char *suggestion) {
    if (out->n == out->cap) {
        size_t nc = out->cap ? out->cap * 2 : 4;
        ll_rule_match *ni = (ll_rule_match *)realloc(out->items, nc * sizeof(ll_rule_match));
        if (!ni) return -1;
        out->items = ni;
        out->cap = nc;
    }
    ll_rule_match *m = &out->items[out->n++];
    memset(m, 0, sizeof(*m));
    m->rule = rule;
    m->from = from;
    m->to = to;
    m->message = strdup(message);
    m->short_message = strdup(SHORT_MSG);
    m->suggestions = (char **)calloc(1, sizeof(char *));
    if (!m->message || !m->short_message || !m->suggestions) {
        free(m->message);
        free(m->short_message);
        free(m->suggestions);
        memset(m, 0, sizeof(*m));
        out->n--;
        return -1;
    }
    m->suggestions[0] = strdup(suggestion);
    if (!m->suggestions[0]) {
        free(m->message);
        free(m->short_message);
        free(m->suggestions);
        memset(m, 0, sizeof(*m));
        out->n--;
        return -1;
    }
    m->n_suggestions = 1;
    return 0;
}

static int is_delim_cp(uint32_t cp) {
    return cp == '-' || cp == '"' || cp == 0x201C || cp == '\'' || cp == 0x2018 ||
           cp == '(' || cp == ')' || cp == '[' || cp == ']';
}

/* delimPattern = [-"“'‘()\[\]]+ matched against the whole token */
static int is_delim_token(const char *s) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p;) {
        uint32_t cp;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0 || !is_delim_cp(cp)) return 0;
        p += k;
    }
    return 1;
}

/* Java String.length() > 1 (UTF-16 code units). */
static int utf16_len_gt1(const char *s) {
    int units = 0;
    for (const char *p = s; *p;) {
        uint32_t cp;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        units += cp > 0xFFFF ? 2 : 1;
        if (units > 1) return 1;
        p += k;
    }
    return 0;
}

static int token_has_dt(const ll_token *tok) {
    for (size_t i = 0; i < tok->n_readings; i++) {
        if (tok->readings[i].pos && strcmp(tok->readings[i].pos, "DT") == 0) return 1;
    }
    return 0;
}

static int avsan_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens,
                       const char *text, ll_rule_match_vec *out) {
    (void)text;
    if (!lang || !tokens || n_tokens < 2) return 0;
    size_t prev = 0;
    for (size_t i = 1; i < n_tokens; i++) {
        const ll_token *token = &tokens[i];
        const char *prev_token = prev > 0 ? tokens[prev].text : NULL;
        int first_token = (prev == 1);
        int is_a, is_an;
        if (first_token) {
            is_a = prev_token && strcasecmp(prev_token, "a") == 0;
            is_an = prev_token && strcasecmp(prev_token, "an") == 0;
        } else {
            is_a = prev_token && strcmp(prev_token, "a") == 0;
            is_an = prev_token && strcmp(prev_token, "an") == 0;
        }
        if (is_a || is_an) {
            int det = ll_english_avsan_determiner(&lang->synth, token->text,
                                                  token->whitespace_before);
            const char *msg = NULL;
            const char *repl = NULL;
            if (is_a && det == 2) {
                msg = AN_MSG;
                repl = ll_starts_with_uppercase(prev_token) ? "An" : "an";
            } else if (is_an && det == 1) {
                msg = A_MSG;
                repl = ll_starts_with_uppercase(prev_token) ? "A" : "a";
            }
            if (msg && repl) {
                if (push_avsan_match(out, rule, tokens[prev].start, tokens[prev].end, msg, repl) != 0)
                    return -1;
            }
        }
        const char *next_token = (i + 1 < n_tokens) ? tokens[i + 1].text : "";
        if (token_has_dt(token)) {
            prev = i;
        } else if (next_token && utf16_len_gt1(next_token) && is_delim_token(token->text)) {
            /* keep previous determiner across delimiters like "a (hour)" */
        } else {
            prev = 0;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* EN_WORD_COHERENCY (WordCoherencyRule + coherency.txt)              */
/* ------------------------------------------------------------------ */

typedef struct {
    ll_strmap map; /* key word -> value ll_strvec* of variant words */
} en_coherency_data;

static void coherency_vec_free(void *p) {
    ll_strvec *v = (ll_strvec *)p;
    if (!v) return;
    ll_strvec_free(v);
    free(v);
}

static void coherency_data_free(void *p) {
    en_coherency_data *d = (en_coherency_data *)p;
    if (!d) return;
    ll_strmap_free(&d->map, coherency_vec_free);
    free(d);
}

static void coherency_add_pair(ll_strmap *map, const char *a, const char *b) {
    ll_strvec *va = (ll_strvec *)ll_strmap_get(map, a);
    if (!va) {
        va = (ll_strvec *)calloc(1, sizeof(*va));
        if (!va) return;
        if (ll_strmap_put(map, a, va, coherency_vec_free) != 0) {
            free(va);
            return;
        }
    }
    ll_strvec_push(va, b);
    ll_strvec *vb = (ll_strvec *)ll_strmap_get(map, b);
    if (!vb) {
        vb = (ll_strvec *)calloc(1, sizeof(*vb));
        if (!vb) return;
        if (ll_strmap_put(map, b, vb, coherency_vec_free) != 0) {
            free(vb);
            return;
        }
    }
    ll_strvec_push(vb, a);
}

static char *join_path(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static en_coherency_data *load_coherency(const char *data_dir) {
    en_coherency_data *d = (en_coherency_data *)calloc(1, sizeof(*d));
    if (!d) return NULL;
    ll_strmap_init(&d->map);
    if (!data_dir) return d;
    char *path = join_path(data_dir, "coherency.txt");
    char *content = NULL;
    char dummy[128];
    if (path) {
        if (ll_read_file(path, &content, NULL, dummy, sizeof(dummy)) != 0) content = NULL;
        free(path);
    }
    if (!content) return d;
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == '\n' || line[l - 1] == ' '))
            line[--l] = '\0';
        if (!*line || *line == '#') continue;
        char *semi = strchr(line, ';');
        if (!semi) continue;
        *semi = '\0';
        if (!line[0] || !semi[1]) continue;
        coherency_add_pair(&d->map, line, semi + 1);
    }
    free(content);
    return d;
}

static char *coherency_replace_first_ci(const char *original, const char *word, const char *prev) {
    size_t ol = strlen(original), wl = strlen(word);
    if (wl == 0) return strdup(original);
    for (size_t i = 0; i + wl <= ol; i++) {
        if (strncasecmp(original + i, word, wl) == 0) {
            size_t pl = strlen(prev);
            char *res = (char *)malloc(ol - wl + pl + 1);
            if (!res) return NULL;
            memcpy(res, original, i);
            memcpy(res + i, prev, pl);
            strcpy(res + i + pl, original + i + wl);
            return res;
        }
    }
    return strdup(original);
}

static int push_coherency_match(ll_rule_match_vec *out, ll_rule *rule, size_t from, size_t to,
                                const char *word, const char *prev, const char *surface,
                                const char *replacement) {
    if (out->n == out->cap) {
        size_t nc = out->cap ? out->cap * 2 : 4;
        ll_rule_match *ni = (ll_rule_match *)realloc(out->items, nc * sizeof(ll_rule_match));
        if (!ni) return -1;
        out->items = ni;
        out->cap = nc;
    }
    ll_rule_match *m = &out->items[out->n++];
    memset(m, 0, sizeof(*m));
    m->rule = rule;
    m->from = from;
    m->to = to;
    size_t ml = strlen(word) + strlen(prev) + 96;
    m->message = (char *)malloc(ml);
    if (m->message)
        snprintf(m->message, ml,
                 "Do not mix variants of the same word ('%s' and '%s') within a single text.",
                 word, prev);
    m->short_message = strdup("");
    m->suggestions = (char **)calloc(1, sizeof(char *));
    if (!m->message || !m->short_message || !m->suggestions) {
        free(m->message);
        free(m->short_message);
        free(m->suggestions);
        memset(m, 0, sizeof(*m));
        out->n--;
        return -1;
    }
    char *sug = strdup(replacement);
    if (sug && ll_starts_with_uppercase(surface)) {
        char *up = ll_utf8_upper_first(sug);
        if (up) {
            free(sug);
            sug = up;
        }
    }
    if (!sug) {
        free(m->message);
        free(m->short_message);
        free(m->suggestions);
        memset(m, 0, sizeof(*m));
        out->n--;
        return -1;
    }
    m->suggestions[0] = sug;
    m->n_suggestions = 1;
    return 0;
}

typedef struct {
    ll_strmap seen; /* key variant word -> value first seen word (char*) */
} en_coherency_seen;

static int coherency_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                ll_sentence *sentences, size_t n_sentences,
                                ll_rule_match_vec *out) {
    (void)text;
    (void)lang;
    ll_native_rule *self = NULL;
    /* find our data: rule pointer belongs to lang->native_rules; caller sets via lang */
    for (size_t i = 0; lang && i < lang->n_native_rules; i++) {
        if (&lang->native_rules[i].rule == rule) {
            self = &lang->native_rules[i];
            break;
        }
    }
    en_coherency_data *d = self ? (en_coherency_data *)self->data : NULL;
    if (!d) return 0;
    ll_strmap seen;
    ll_strmap_init(&seen);
    for (size_t si = 0; si < n_sentences; si++) {
        ll_sentence *s = &sentences[si];
        for (size_t ti = 0; ti < s->n_tokens; ti++) {
            const ll_token *tok = &s->tokens[ti];
            if (tok->n_readings == 0) continue;
            /* Unique lemmas (LanguageTool maps each reading to getLemma into a Set). */
            const char *lemmas[64];
            size_t n_lemmas = 0;
            int saw_null = 0;
            for (size_t ri = 0; ri < tok->n_readings && n_lemmas < 64; ri++) {
                const char *lem = tok->readings[ri].lemma;
                if (!lem || !*lem) {
                    saw_null = 1;
                    continue;
                }
                int dup = 0;
                for (size_t k = 0; k < n_lemmas; k++)
                    if (strcmp(lemmas[k], lem) == 0) { dup = 1; break; }
                if (!dup) lemmas[n_lemmas++] = lem;
            }
            size_t total = n_lemmas + (saw_null ? 1 : 0);
            for (size_t li = 0; li < total; li++) {
                const char *word = li < n_lemmas ? lemmas[li] : tok->text;
                if (!word || !*word) continue;
                const char *prev = (const char *)ll_strmap_get(&seen, word);
                if (prev) {
                    const char *surface = tok->text ? tok->text : word;
                    char *repl = coherency_replace_first_ci(surface, word, prev);
                    if (repl) {
                        if (strcasecmp(repl, surface) != 0) {
                            push_coherency_match(out, rule, tok->start, tok->end, word, prev,
                                                 surface, repl);
                        }
                        free(repl);
                    }
                    continue;
                }
                ll_strvec *variants = (ll_strvec *)ll_strmap_get(&d->map, word);
                if (!variants) continue;
                for (size_t vi = 0; vi < variants->n; vi++) {
                    /* LanguageTool HashMap.put: overwrite any previous first-seen word. */
                    ll_strmap_put(&seen, variants->items[vi], strdup(word), free);
                }
            }
        }
    }
    ll_strmap_free(&seen, free);
    return 0;
}

int ll_english_native_rules_init(ll_language *lang, const char *data_dir, char *err,
                                 size_t errsz) {
    if (!lang) return 0;
    ll_native_rule *nrs = (ll_native_rule *)calloc(2, sizeof(*nrs));
    if (!nrs) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    ll_rule *r = &nrs[0].rule;
    r->id = ll_arena_strdup(&lang->arena, "EN_A_VS_AN");
    r->full_id = r->id;
    r->name = ll_arena_strdup(&lang->arena, "Use of 'a' vs. 'an'");
    r->category_id = ll_arena_strdup(&lang->arena, "MISC");
    r->category_name = ll_arena_strdup(&lang->arena, "Miscellaneous");
    r->type = ll_arena_strdup(&lang->arena, "misspelling");
    r->url = ll_arena_strdup(&lang->arena,
                             "https://languagetool.org/insights/post/indefinite-articles/");
    nrs[0].match = avsan_match;
    r = &nrs[1].rule;
    r->id = ll_arena_strdup(&lang->arena, "EN_WORD_COHERENCY");
    r->full_id = r->id;
    r->name = ll_arena_strdup(&lang->arena,
                              "Coherent spelling of words with two admitted variants.");
    r->category_id = ll_arena_strdup(&lang->arena, "MISC");
    r->category_name = ll_arena_strdup(&lang->arena, "Miscellaneous");
    r->type = ll_arena_strdup(&lang->arena, "uncategorized");
    nrs[1].text_match = coherency_text_match;
    nrs[1].data = load_coherency(data_dir);
    nrs[1].free_data = coherency_data_free;
    lang->native_rules = nrs;
    lang->n_native_rules = 2;
    return 0;
}
