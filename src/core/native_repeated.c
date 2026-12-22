#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* AbstractRepeatedWordsRule: ES_REPEATEDWORDS and EN_REPEATEDWORDS. */

typedef struct {
    char *postag;
    char *chunk;
    ll_strvec synonyms;
} synonyms_data;

typedef struct {
    int spanish;
    int french;
    int german;
    const char *rule_id;
    const char *message;
    const char *short_message;
    ll_strmap words; /* lemma -> synonyms_data* */
} repeated_data;

static void synonyms_data_free(void *p) {
    synonyms_data *d = (synonyms_data *)p;
    if (!d) return;
    free(d->postag);
    free(d->chunk);
    ll_strvec_free(&d->synonyms);
    free(d);
}

static void repeated_data_free(void *p) {
    repeated_data *d = (repeated_data *)p;
    if (!d) return;
    ll_strmap_free(&d->words, synonyms_data_free);
    free(d);
}

static char *rep_path_join(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static int rep_split(const char *s, char sep, ll_strvec *out) {
    if (!s) return 0;
    /* Java String.split: an empty input yields one empty string, and
     * trailing empty strings are dropped. */
    if (!*s) return ll_strvec_push(out, "");
    const char *p = s;
    for (;;) {
        const char *q = strchr(p, sep);
        if (!q) {
            if (ll_strvec_push(out, p) != 0) return -1;
            break;
        }
        char *part = strndup(p, (size_t)(q - p));
        if (!part) return -1;
        if (ll_strvec_push_owned(out, part) != 0) {
            free(part);
            return -1;
        }
        p = q + 1;
    }
    while (out->n > 0 && out->items[out->n - 1][0] == '\0') {
        free(out->items[out->n - 1]);
        out->n--;
    }
    return 0;
}

static char *rep_trim_java(const char *s, size_t *out_len) {
    while (*s && (unsigned char)*s <= ' ') s++;
    size_t l = strlen(s);
    while (l > 0 && (unsigned char)s[l - 1] <= ' ') l--;
    if (out_len) *out_len = l;
    return strndup(s, l);
}

static int repeated_load(repeated_data *d, const char *data_dir, const char *rel) {
    char *path = rep_path_join(data_dir, rel);
    if (!path) return -1;
    char *content = NULL;
    char dummy[64];
    if (ll_read_file(path, &content, NULL, dummy, sizeof(dummy)) != 0) {
        free(path);
        return -1;
    }
    free(path);
    char *save = NULL;
    for (char *raw = strtok_r(content, "\n", &save); raw; raw = strtok_r(NULL, "\n", &save)) {
        size_t rl = strlen(raw);
        if (rl > 0 && raw[rl - 1] == '\r') raw[--rl] = '\0';
        char *hash = strchr(raw, '#');
        if (hash) *hash = '\0';
        size_t l = 0;
        char *line = rep_trim_java(raw, &l);
        if (!line) continue;
        if (!*line) {
            free(line);
            continue;
        }
        char *eq = strchr(line, '=');
        ll_strvec parts = {0};
        char *word = NULL;
        char *postag = NULL;
        char *chunk = NULL;
        if (eq && !strchr(eq + 1, '=')) {
            *eq = '\0';
            if (rep_split(eq + 1, ';', &parts) != 0) {
                free(line);
                ll_strvec_free(&parts);
                free(content);
                return -1;
            }
            ll_strvec wpc = {0};
            if (rep_split(line, '/', &wpc) != 0) {
                free(line);
                ll_strvec_free(&parts);
                ll_strvec_free(&wpc);
                free(content);
                return -1;
            }
            word = wpc.n > 0 ? strdup(wpc.items[0]) : strdup("");
            if (wpc.n > 1) postag = strdup(wpc.items[1]);
            if (wpc.n > 2) chunk = strdup(wpc.items[2]);
            ll_strvec_free(&wpc);
        } else if (!eq) {
            if (rep_split(line, ';', &parts) != 0) {
                free(line);
                ll_strvec_free(&parts);
                free(content);
                return -1;
            }
            word = strdup("");
        } else {
            /* multiple '=': Java throws; ignore line */
            free(line);
            continue;
        }
        free(line);
        if (!word) {
            ll_strvec_free(&parts);
            free(postag);
            free(chunk);
            free(content);
            return -1;
        }
        if (*word) {
            synonyms_data *sd = (synonyms_data *)calloc(1, sizeof(*sd));
            if (!sd) {
                free(word); free(postag); free(chunk);
                ll_strvec_free(&parts);
                free(content);
                return -1;
            }
            sd->postag = postag;
            sd->chunk = chunk;
            for (size_t i = 0; i < parts.n; i++) ll_strvec_push(&sd->synonyms, parts.items[i]);
            if (ll_strmap_put(&d->words, word, sd, synonyms_data_free) != 0) {
                synonyms_data_free(sd);
                free(word);
                ll_strvec_free(&parts);
                free(content);
                return -1;
            }
            free(word);
        } else {
            free(word);
            for (size_t k = 0; k < parts.n; k++) {
                synonyms_data *sd = (synonyms_data *)calloc(1, sizeof(*sd));
                if (!sd) continue;
                sd->postag = postag ? strdup(postag) : NULL;
                sd->chunk = chunk ? strdup(chunk) : NULL;
                for (size_t q = 0; q < parts.n; q++) {
                    if (q == k) continue;
                    ll_strvec_push(&sd->synonyms, parts.items[q]);
                }
                if (ll_strmap_put(&d->words, parts.items[k], sd, synonyms_data_free) != 0)
                    synonyms_data_free(sd);
            }
            free(postag);
            free(chunk);
        }
        ll_strvec_free(&parts);
    }
    free(content);
    return 0;
}

static int rep_regex_full(const char *pattern, const char *s) {
    if (!pattern) return 1;
    if (!s) return 0;
    ll_regex_pool pool = {0};
    ll_regex *re = NULL;
    char err[64];
    int rc = ll_regex_compile(&pool, pattern, 0, 1, &re, err, sizeof(err));
    int match = (rc == 0 && re) ? ll_regex_match(re, s) : 0;
    ll_regex_pool_free(&pool);
    return match;
}

static int rep_chunk_matches(const ll_token *tok, const char *chunk_regex) {
    if (!chunk_regex) return 1;
    ll_regex_pool pool = {0};
    ll_regex *re = NULL;
    char err[64];
    int match = 0;
    if (ll_regex_compile(&pool, chunk_regex, 0, 1, &re, err, sizeof(err)) == 0 && re) {
        for (size_t i = 0; i < tok->n_chunk_tags; i++) {
            if (tok->chunk_tags[i] && ll_regex_match(re, tok->chunk_tags[i])) {
                match = 1;
                break;
            }
        }
    }
    ll_regex_pool_free(&pool);
    return match;
}

static int rep_is_single_punct(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    if (k == 0 || s[k] != '\0') return 0;
    if (cp == '\'' || cp == '"') return 1;
    return ll_utf8_is_punctuation(cp);
}

static char *rep_replace_first_literal(const char *s, const char *from, const char *to) {
    if (!s) return NULL;
    const char *p = strstr(s, from);
    if (!p) return strdup(s);
    size_t pre = (size_t)(p - s);
    size_t fl = strlen(from), tl = strlen(to);
    size_t post = strlen(p + fl);
    char *out = (char *)malloc(pre + tl + post + 1);
    if (!out) return NULL;
    memcpy(out, s, pre);
    memcpy(out + pre, to, tl);
    memcpy(out + pre + tl, p + fl, post + 1);
    return out;
}

static char *adjust_postag_es(const char *postag) {
    if (!postag) return strdup("");
    const char *pairs[][2] = {{"CN", ".."},      {"MS", "[MC][SN]"}, {"FS", "[FC][SN]"},
                              {"MP", "[MC][PN]"}, {"FP", "[FC][PN]"}, {"CS", "[MC][SN]"},
                              {"CP", "[MC][PN]"}, {"MN", "[MC][SPN]"}, {"FN", "[FC][SPN]"}};
    for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
        if (strstr(postag, pairs[i][0]))
            return rep_replace_first_literal(postag, pairs[i][0], pairs[i][1]);
    }
    return strdup(postag);
}

/* FrenchRepeatedWordsRule.adjustPostag: replace the first occurrence of the
 * ending gender/number code with a regexp covering the possible forms. */
static char *adjust_postag_fr(const char *postag) {
    if (!postag) return strdup("");
    static const char *const pairs[][2] = {
        {"e sp", ". .*"}, {"m s", "[me] sp?"}, {"f s", "[fe] sp?"},
        {"m p", "[me] s?p"}, {"f p", "[fe] s?p"}, {"e s", "[me] sp?"},
        {"e p", "[me] s?p"}, {"m sp", "[me] s?p?"}, {"f sp", "[fe] s?p?"}};
    size_t pl = strlen(postag);
    for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
        size_t sl = strlen(pairs[i][0]);
        if (pl >= sl && strcmp(postag + pl - sl, pairs[i][0]) == 0)
            return rep_replace_first_literal(postag, pairs[i][0], pairs[i][1]);
    }
    return strdup(postag);
}

static int synth_regex_add(ll_language *lang, const char *lemma, const char *pattern, int spanish,
                           ll_strvec *out) {
    char *lemma_use = strdup(lemma);
    const char *after = "";
    char *after_buf = NULL;
    if (spanish && pattern && pattern[0] == 'V') {
        const char *sp = strchr(lemma_use, ' ');
        if (sp) {
            after_buf = strdup(sp);
            after = after_buf ? after_buf : "";
            lemma_use[sp - lemma_use] = '\0';
        }
    }
    ll_regex_pool pool = {0};
    ll_regex *re = NULL;
    char err[64];
    int ok = ll_regex_compile(&pool, pattern ? pattern : "", 0, 1, &re, err, sizeof(err)) == 0;
    if (ok && re) {
        for (size_t t = 0; t < lang->synth.n_tags; t++) {
            if (!ll_regex_match(re, lang->synth.tags[t])) continue;
            size_t before = out->n;
            ll_synth_lookup(&lang->synth, lemma_use, lang->synth.tags[t], out);
            if (after_buf && after[0]) {
                for (size_t i = before; i < out->n; i++) {
                    size_t fl = strlen(out->items[i]) + strlen(after) + 1;
                    char *nw = (char *)malloc(fl);
                    if (!nw) continue;
                    strcpy(nw, out->items[i]);
                    strcat(nw, after);
                    free(out->items[i]);
                    out->items[i] = nw;
                }
            }
        }
    }
    ll_regex_pool_free(&pool);
    free(after_buf);
    free(lemma_use);
    return 0;
}

static int rep_tok_has_pos_prefix(const ll_token *t, const char *prefix) {
    if (!t || !prefix) return 0;
    size_t pl = strlen(prefix);
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = t->readings[i].pos;
        if (p && strncmp(p, prefix, pl) == 0) return 1;
    }
    return 0;
}

static int rep_tok_has_pos(const ll_token *t, const char *pos) {
    if (!t || !pos) return 0;
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].pos && strcmp(t->readings[i].pos, pos) == 0) return 1;
    return 0;
}

static int rep_is_exception(const repeated_data *d, const ll_token *tok, int sent_start,
                            int is_capitalized, int is_all_upper) {
    if (is_all_upper || (is_capitalized && !sent_start)) return 1;
    if (d->spanish)
        return rep_tok_has_pos_prefix(tok, "NP") || rep_tok_has_pos(tok, "_english_ignore_");
    if (d->french) return rep_tok_has_pos_prefix(tok, "Z");
    if (d->german) return rep_tok_has_pos_prefix(tok, "EIG:");
    return rep_tok_has_pos_prefix(tok, "NNP");
}


/* ------------------------------------------------------------------ */
/* Anti-patterns (immunization) for repeated-words rules              */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *literal;
    const char *token_re;
    const char *pos_re;
    const char *inflected;
    int optional;
    int skip;
} anti_el;

static const anti_el ES_AP1[] = {{.literal = "también"}, {.token_re = ".+"}, {0}};
static const anti_el ES_AP2[] = {{.token_re = ".+"}, {.literal = "también"}, {0}};
static const anti_el ES_AP3[] = {{.token_re = "[Aa]ntes|[Dd]espués"},
                                 {.token_re = "de|del"},
                                 {0}};
static const anti_el ES_AP4[] = {{.token_re = "[Tt]ema|TEMA"},
                                 {.token_re = "\\d+|[IXVC]+"},
                                 {0}};
static const anti_el ES_AP5[] = {{.token_re = "[Aa]sí"}, {.literal = "que"}, {0}};

static const anti_el EN_AP1[] = {{.inflected = "need"}, {.literal = "to"}, {0}};
static const anti_el EN_AP2[] = {{.token_re = "solve(s|d|ing)?", .skip = 3},
                                 {.token_re = "problems?"},
                                 {0}};
static const anti_el EN_AP3[] = {{.pos_re = "SENT_START|PCT"},
                                 {.literal = "no"},
                                 {.literal = "problem"},
                                 {.pos_re = "PCT"},
                                 {0}};
static const anti_el EN_AP4[] = {{.token_re = "math|word"}, {.token_re = "problems?"}, {0}};
static const anti_el EN_AP5[] = {{.token_re = "as"},
                                 {.token_re = "a"},
                                 {.token_re = "whole"},
                                 {0}};
static const anti_el EN_AP6[] = {{.literal = "more"},
                                 {.literal = "often"},
                                 {.literal = "than"},
                                 {.literal = "not"},
                                 {0}};
static const anti_el EN_AP7[] = {{.literal = "often"}, {.literal = "times"}, {0}};
static const anti_el EN_AP8[] = {
    {.token_re =
         "details?|facts?|it|journals?|questions?|research|results?|study|studies|this|these|those|which"},
    {.pos_re = "RB", .optional = 1},
    {.inflected = "suggest"},
    {0}};
static const anti_el EN_AP9[] = {{.inflected = "form"},
                                 {.pos_re = "IN|PCT|RP|TO|SENT_END"},
                                 {0}};
static const anti_el EN_AP10[] = {{.token_re = "bonds?|crystals?|ions?|rocks?|.*valence",
                                   .skip = 10},
                                  {.inflected = "form"},
                                  {0}};
static const anti_el EN_AP11[] = {{.token_re = "form(s|ed|ing)?", .skip = 10},
                                  {.token_re = "bonds?|crystals?|ions?|rocks?|.*valence"},
                                  {0}};
static const anti_el EN_AP12[] = {{.literal = "interesting"},
                                  {.token_re = "facts?|things?"},
                                  {0}};
static const anti_el EN_AP13[] = {{.literal = "several"},
                                  {.token_re = "hundreds?|thousands?|millions?"},
                                  {0}};
static const anti_el EN_AP14[] = {{.literal = "must"},
                                  {.literal = "be"},
                                  {.literal = "nice"},
                                  {0}};
static const anti_el EN_AP15[] = {{.literal = "nice"}, {.literal = "day"}, {0}};
static const anti_el EN_AP16[] = {{.literal = "nice"},
                                  {.literal = "to"},
                                  {.literal = "meet", .optional = 1},
                                  {.pos_re = "PRP_O.*"},
                                  {0}};
static const anti_el EN_AP17[] = {{.inflected = "be"},
                                  {.literal = "nice"},
                                  {.literal = "and"},
                                  {.pos_re = "JJ"},
                                  {.pos_re = "PCT|SENT_END"},
                                  {0}};
static const anti_el EN_AP18[] = {{.pos_re = "P?DT|PRP$.*"},
                                  {.literal = "proposed"},
                                  {.pos_re = "N.*"},
                                  {0}};
static const anti_el EN_AP19[] = {{.inflected = "propose"},
                                  {.token_re = "to|marriage"},
                                  {0}};
static const anti_el EN_AP20[] = {{.literal = "too"}, {.literal = "literally"}, {0}};
static const anti_el EN_AP21[] = {{.literal = "literally"},
                                  {.literal = "and"},
                                  {.literal = "figuratively"},
                                  {0}};
static const anti_el EN_AP22[] = {{.literal = "literally"}, {.literal = "everything"}, {0}};
static const anti_el EN_AP23[] = {{.literal = "literally"},
                                  {.pos_re = "PCT|SENT_END"},
                                  {0}};
static const anti_el EN_AP24[] = {{.pos_re = "CC"}, {.literal = "maybe"}, {0}};

static const anti_el *const ES_ANTI_PATTERNS[] = {ES_AP1, ES_AP2, ES_AP3, ES_AP4, ES_AP5};
static const anti_el *const EN_ANTI_PATTERNS[] = {
    EN_AP1,  EN_AP2,  EN_AP3,  EN_AP4,  EN_AP5,  EN_AP6,  EN_AP7,  EN_AP8,
    EN_AP9,  EN_AP10, EN_AP11, EN_AP12, EN_AP13, EN_AP14, EN_AP15, EN_AP16,
    EN_AP17, EN_AP18, EN_AP19, EN_AP20, EN_AP21, EN_AP22, EN_AP23, EN_AP24};

static int anti_regex_full(const char *pattern, const char *s) {
    if (!pattern) return 0;
    if (!s) s = "";
    ll_regex_pool pool = {0};
    ll_regex *re = NULL;
    char err[64];
    int ok = ll_regex_compile(&pool, pattern, 0, 1, &re, err, sizeof(err)) == 0 && re &&
             ll_regex_match(re, s);
    ll_regex_pool_free(&pool);
    return ok;
}

static int anti_is_punct_token(const ll_token *tok) {
    const char *s = tok->text ? tok->text : "";
    if (!*s) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    if (k == 0 || s[k] != '\0') return 0;
    return ll_utf8_is_punctuation(cp) || cp == '\'' || cp == '"';
}

static int anti_pos_matches(const char *pos_re, const ll_token *tok) {
    if (tok->sent_start && strstr(pos_re, "SENT_START")) return 1;
    if (tok->sent_end && strstr(pos_re, "SENT_END")) return 1;
    if (strstr(pos_re, "PCT") && anti_is_punct_token(tok)) {
        /* 'PCT' is LanguageTool's punctuation tag; check it only when the
         * regex could match PCT (avoid accepting arbitrary regexes). */
        int has_alt = strstr(pos_re, "PCT") != NULL;
        if (has_alt && anti_regex_full(pos_re, "PCT")) return 1;
    }
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (p && *p && anti_regex_full(pos_re, p)) return 1;
    }
    return 0;
}

static int anti_el_matches(const anti_el *el, const ll_token *tok) {
    const char *tt = tok->text ? tok->text : "";
    if (el->literal) return strcmp(tt, el->literal) == 0;
    if (el->token_re) return anti_regex_full(el->token_re, tt);
    if (el->pos_re) return anti_pos_matches(el->pos_re, tok);
    if (el->inflected) {
        if (strcmp(tt, el->inflected) == 0) return 1;
        for (size_t i = 0; i < tok->n_readings; i++) {
            const char *lem = tok->readings[i].lemma;
            if (lem && strcmp(lem, el->inflected) == 0) return 1;
        }
        return 0;
    }
    return 0;
}

static int anti_match_from(const anti_el *pat, size_t pi, const ll_token *tokens, size_t nt,
                           size_t idx, size_t *end_idx) {
    const anti_el *el = &pat[pi];
    if (!el->literal && !el->token_re && !el->pos_re && !el->inflected) {
        *end_idx = idx > 0 ? idx - 1 : 0;
        return 1;
    }
    /* optional element: try skipping it */
    if (el->optional) {
        if (anti_match_from(pat, pi + 1, tokens, nt, idx, end_idx)) return 1;
    }
    if (idx >= nt) return 0;
    if (!anti_el_matches(el, &tokens[idx])) return 0;
    int skip_max = el->skip > 0 ? el->skip : 0;
    for (int d = 0; d <= skip_max; d++) {
        size_t next = idx + 1 + (size_t)d;
        if (next > nt) break;
        if (anti_match_from(pat, pi + 1, tokens, nt, next, end_idx)) {
            if (*end_idx < idx) *end_idx = idx;
            return 1;
        }
    }
    return 0;
}

static void repeated_immunize(int spanish, ll_token *tokens, size_t nt, unsigned char *imm) {
    const anti_el *const *pats = spanish ? ES_ANTI_PATTERNS : EN_ANTI_PATTERNS;
    size_t npats = spanish ? sizeof(ES_ANTI_PATTERNS) / sizeof(ES_ANTI_PATTERNS[0])
                           : sizeof(EN_ANTI_PATTERNS) / sizeof(EN_ANTI_PATTERNS[0]);
    for (size_t p = 0; p < npats; p++) {
        for (size_t start = 0; start < nt; start++) {
            size_t end = 0;
            if (anti_match_from(pats[p], 0, tokens, nt, start, &end)) {
                for (size_t k = start; k <= end && k < nt; k++) imm[k] = 1;
                if (end > start) start = end;
            }
        }
    }
}

static int repeated_text_match(ll_language *lang, ll_rule *rule, const char *text,
                               ll_sentence *sentences, size_t n_sentences,
                               ll_rule_match_vec *out) {
    (void)text;
    repeated_data *d = (repeated_data *)ll_native_rule_data(lang, rule);
    if (!d || !sentences) return 0;
    ll_strmap last_seen; /* lemma -> (void*)(intptr_t)wordNumber */
    ll_strmap_init(&last_seen);
    int word_number = 0;
    int rc = 0;
    for (size_t si = 0; si < n_sentences && rc == 0; si++) {
        ll_sentence *s = &sentences[si];
        ll_token *tokens = s->tokens;
        size_t nt = s->n_tokens;
        if (nt == 0) continue;
        /* LanguageTool attaches PARA_END to the trailing whitespace token at
         * the end of the input, so getTokensWithoutWhitespace() keeps it as the
         * last token and the rule skips that sentence (last token isn't .!?). */
        if (si + 1 == n_sentences && s->end > tokens[nt - 1].end) continue;
        const char *last_tok = tokens[nt - 1].text ? tokens[nt - 1].text : "";
        if (strcmp(last_tok, ".") != 0 && strcmp(last_tok, "!") != 0 &&
            strcmp(last_tok, "?") != 0)
            continue;
        int sent_start = 1;
        const char *lemmas_in_sentence[256];
        size_t n_lemmas_in_sentence = 0;
        unsigned char *immunized = (unsigned char *)calloc(nt, 1);
        if (!immunized) {
            rc = -1;
            break;
        }
        if (!d->german) repeated_immunize(d->spanish, tokens, nt, immunized);
        for (size_t ti = 0; ti < nt && rc == 0; ti++) {
            ll_token *tok = &tokens[ti];
            if (tok->immunized || immunized[ti]) continue;
            const char *token = tok->text ? tok->text : "";
            if (*token) word_number++;
            int is_capitalized = ll_is_capitalized_word(token);
            int is_all_upper = ll_is_all_uppercase(token);
            int is_exc = !*token || rep_is_exception(d, tok, sent_start, is_capitalized, is_all_upper);
            if (sent_start && *token && !rep_is_single_punct(token)) sent_start = 0;
            if (is_exc) continue;
            const char *lemmas[64];
            size_t n_lemmas = 0;
            for (size_t ri = 0; ri < tok->n_readings; ri++) {
                const char *lemma = tok->readings[ri].lemma;
                if (n_lemmas < 64) lemmas[n_lemmas++] = lemma;
                if (!lemma) continue;
                void *seen_p = ll_strmap_get(&last_seen, lemma);
                if (!seen_p) continue;
                long seen = (long)(intptr_t)seen_p;
                int in_sentence = 0;
                for (size_t q = 0; q < n_lemmas_in_sentence; q++)
                    if (strcmp(lemmas_in_sentence[q], lemma) == 0) { in_sentence = 1; break; }
                if (in_sentence || (word_number - seen) > 150) continue;
                synonyms_data *sd = (synonyms_data *)ll_strmap_get(&d->words, lemma);
                if (!sd) continue;
                int create = 1;
                const char *pos = tok->readings[ri].pos;
                if (sd->postag && !rep_regex_full(sd->postag, pos ? pos : "")) create = 0;
                if (sd->chunk && !rep_chunk_matches(tok, sd->chunk)) create = 0;
                if (create) {
                    ll_strvec sugs = {0};
                    for (size_t q = 0; q < sd->synonyms.n; q++) {
                        const char *repl_lemma = sd->synonyms.items[q];
                        char *pat = d->spanish ? adjust_postag_es(pos ? pos : "")
                                   : d->french ? adjust_postag_fr(pos ? pos : "")
                                               : strdup(pos ? pos : "");
                        ll_strvec forms = {0};
                        if (d->german)
                            ll_synth_forms(&lang->synth, repl_lemma, pat, 1, &forms);
                        else
                            synth_regex_add(lang, repl_lemma, pat, d->spanish, &forms);
                        free(pat);
                        if (forms.n == 0) ll_strvec_push(&forms, repl_lemma);
                        for (size_t fi = 0; fi < forms.n; fi++) {
                            char *r = strdup(forms.items[fi]);
                            if (!r) continue;
                            if (is_all_upper) {
                                char *up = ll_utf8_toupper(r);
                                if (up) { free(r); r = up; }
                            } else if (is_capitalized) {
                                char *up = ll_utf8_upper_first(r);
                                if (up) { free(r); r = up; }
                            }
                            int dup = 0;
                            for (size_t q2 = 0; q2 < sugs.n; q2++)
                                if (strcmp(sugs.items[q2], r) == 0) { dup = 1; break; }
                            if (!dup) ll_strvec_push_owned(&sugs, r);
                            else free(r);
                        }
                        ll_strvec_free(&forms);
                    }
                    char *rid = NULL;
                    {
                        size_t rl = strlen(d->rule_id) + strlen(lemma) + 2;
                        char *tmp = (char *)malloc(rl);
                        if (tmp) {
                            snprintf(tmp, rl, "%s_%s", d->rule_id, lemma);
                            rid = ll_native_to_id(lang, tmp);
                            free(tmp);
                        }
                    }
                    const char **sptr = sugs.n ? (const char **)malloc(sugs.n * sizeof(char *)) : NULL;
                    if (sptr)
                        for (size_t q = 0; q < sugs.n; q++) sptr[q] = sugs.items[q];
                    int prc = ll_native_push_match(out, rule, tok->start, tok->end, d->message,
                                                   d->short_message, sptr, sugs.n);
                    free(sptr);
                    ll_strvec_free(&sugs);
                    if (prc == 0 && rid) {
                        out->items[out->n - 1].rule_id = strdup(rid);
                        out->items[out->n - 1].rule_id_is_label = 1;
                    }
                    free(rid);
                    if (prc != 0) {
                        rc = -1;
                        break;
                    }
                    break;
                }
            }
            if (rc != 0) break;
            for (size_t li = 0; li < n_lemmas; li++) {
                const char *lemma = lemmas[li];
                if (!lemma) continue;
                if (ll_strmap_get(&d->words, lemma)) {
                    ll_strmap_put(&last_seen, lemma, (void *)(intptr_t)word_number, NULL);
                    int dup = 0;
                    for (size_t q = 0; q < n_lemmas_in_sentence; q++)
                        if (strcmp(lemmas_in_sentence[q], lemma) == 0) { dup = 1; break; }
                    if (!dup && n_lemmas_in_sentence < 256)
                        lemmas_in_sentence[n_lemmas_in_sentence++] = lemma;
                }
            }
        }
        free(immunized);
    }
    ll_strmap_free(&last_seen, NULL);
    return rc;
}

static int add_repeated(ll_language *lang, const char *lang_code, const char *data_dir,
                        const char *id, const char *name, const char *cat_id, const char *cat_name,
                        const char *file, int spanish, int french, int picky,
                        const char *message, const char *short_msg, char *err, size_t errsz) {
    repeated_data *d = (repeated_data *)calloc(1, sizeof(*d));
    if (!d) return -1;
    d->spanish = spanish;
    d->french = french;
    d->german = ll_is_german_code(lang_code);
    d->rule_id = id;
    d->message = message;
    d->short_message = short_msg;
    ll_strmap_init(&d->words);
    if (repeated_load(d, data_dir, file) != 0) {
        repeated_data_free(d);
        ll_set_error(err, errsz, "cannot load synonyms data %s", file);
        return -1;
    }
    if (ll_native_add_rule(lang, id, name, cat_id, cat_name, "style", NULL, 0, picky, NULL,
                           repeated_text_match, d, repeated_data_free, err, errsz) != 0)
        return -1;
    return 0;
}

int ll_repeated_native_rules_init(ll_language *lang, const char *lang_code, const char *data_dir,
                                  char *err, size_t errsz) {
    if (!lang || !lang_code || !data_dir) return 0;
    if (ll_is_german_code(lang_code)) {
        return add_repeated(
            lang, lang_code, data_dir, "DE_REPEATEDWORDS", "Synonyme für wiederholte Wörter.",
            "REPETITIONS_STYLE", "Wiederholungen (Stil)", "synonyms.txt", 0, 0, 0,
            "Dieses Wort kommt in einem nahe gelegenen vorherigen Satz bereits vor. Verwenden Sie ein Synonym, um Ihren Text abwechslungsreicher zu gestalten, außer die Wiederholung ist beabsichtigt.",
            "Stil: Wortwiederholung", err, errsz);
    }
    if (strcmp(lang_code, "es") == 0) {
        return add_repeated(
            lang, lang_code, data_dir, "ES_REPEATEDWORDS", "Sinónimos para palabras repetidas.",
            "REPETITIONS_STYLE", "Repeticiones (estilo)", "synonyms.txt", 1, 0, 1,
            "Esta palabra ya ha aparecido en una de las frases inmediatamente anteriores. Puede usar un sinónimo para hacer más interesante el texto, excepto si la repetición es intencionada.",
            "Estilo: palabra repetida", err, errsz);
    }
    if (strcmp(lang_code, "fr") == 0) {
        return add_repeated(
            lang, lang_code, data_dir, "FR_REPEATEDWORDS", "Synonymes de mots répétés.",
            "REPETITIONS_STYLE", "Répétitions (Style)", "synonyms.txt", 0, 1, 0,
            "Ce mot apparaît déjà dans l'une des phrases précédant immédiatement celle-ci. Utilisez un synonyme pour apporter plus de variété à votre texte, excepté si la répétition est intentionnelle.",
            "Style : Mot répété", err, errsz);
    }
    if (strncmp(lang_code, "en", 2) == 0 && (lang_code[2] == '\0' || lang_code[2] == '-')) {
        return add_repeated(
            lang, lang_code, data_dir, "EN_REPEATEDWORDS", "Suggest synonyms for repeated words.",
            "REPETITIONS_STYLE", "Repetitions (Style)", "synonyms.txt", 0, 0, 1,
            "This word has been used in one of the immediately preceding sentences. Using a synonym could make your text more interesting to read, unless the repetition is intentional.",
            "Style: repeated word", err, errsz);
    }
    return 0;
}
