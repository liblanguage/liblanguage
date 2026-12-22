#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *misc_path_join(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static char *misc_read_file(const char *data_dir, const char *rel, char *err, size_t errsz) {
    char *path = misc_path_join(data_dir, rel);
    if (!path) return NULL;
    char *content = NULL;
    char dummy[64];
    if (ll_read_file(path, &content, NULL, err && *err ? err : dummy, err ? errsz : sizeof(dummy)) !=
        0) {
        free(path);
        return NULL;
    }
    free(path);
    return content;
}

static int misc_str_eq(const char *a, const char *b) {
    return a && b && strcmp(a, b) == 0;
}

static int misc_tok_sent_start(const ll_token *t) {
    if (!t) return 0;
    if (t->sent_start) return 1;
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].pos && strcmp(t->readings[i].pos, "SENT_START") == 0) return 1;
    return 0;
}

static int misc_tok_has_partial_pos(const ll_token *t, const char *sub) {
    if (!t) return 0;
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = t->readings[i].pos;
        if (p && strstr(p, sub)) return 1;
    }
    return 0;
}

static int misc_str_all_upper(const char *s) {
    if (!s) return 1;
    for (const char *p = s; *p;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        if (ll_utf8_is_letter(cp) && ll_utf8_is_lower(cp)) return 0;
        p += k;
    }
    return 1;
}

static int misc_starts_with_upper(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    return k > 0 && ll_utf8_is_upper(cp);
}

/* ------------------------------------------------------------------ */
/* EN_SPECIFIC_CASE (AbstractSpecificCaseRule)                        */
/* ------------------------------------------------------------------ */

typedef struct {
    ll_strmap phrases; /* lowercase phrase -> proper spelling (char*) */
    size_t max_len;
} specific_case_data;

static void free_char_value(void *p) { free(p); }

static void specific_case_free(void *p) {
    specific_case_data *d = (specific_case_data *)p;
    if (!d) return;
    ll_strmap_free(&d->phrases, free_char_value);
    free(d);
}

static int specific_case_load(specific_case_data *d, const char *data_dir, const char *rel) {
    char *content = misc_read_file(data_dir, rel, NULL, 0);
    if (!content) return -1;
    char *save = NULL;
    for (char *raw = strtok_r(content, "\n", &save); raw; raw = strtok_r(NULL, "\n", &save)) {
        size_t rl = strlen(raw);
        if (rl > 0 && raw[rl - 1] == '\r') raw[--rl] = '\0';
        /* trim */
        char *line = raw;
        while (*line && (unsigned char)*line <= ' ') line++;
        size_t l = strlen(line);
        while (l > 0 && (unsigned char)line[l - 1] <= ' ') line[--l] = '\0';
        if (l == 0 || line[0] == '#') continue;
        size_t parts = 1;
        for (size_t i = 0; i < l; i++)
            if (line[i] == ' ') parts++;
        if (parts > d->max_len) d->max_len = parts;
        char *lc = ll_utf8_tolower(line);
        if (!lc) continue;
        if (ll_strmap_put(&d->phrases, lc, strdup(line), free_char_value) != 0) {
            free(lc);
            free(content);
            return -1;
        }
        free(lc);
    }
    free(content);
    return 0;
}

static int all_words_uppercase(const char *s) {
    const char *p = s;
    while (*p) {
        const char *sp = strchr(p, ' ');
        size_t l = sp ? (size_t)(sp - p) : strlen(p);
        char *word = strndup(p, l);
        int ok = word && misc_starts_with_upper(word);
        free(word);
        if (!ok) return 0;
        if (!sp) break;
        p = sp + 1;
    }
    return 1;
}

static int specific_case_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t nt,
                               const char *text, ll_rule_match_vec *out) {
    (void)text;
    specific_case_data *d = (specific_case_data *)ll_native_rule_data(lang, rule);
    if (!d || !tokens || d->max_len == 0) return 0;
    for (size_t i = 0; i < nt; i++) {
        char *joined = NULL;
        size_t j = 0;
        while ((size_t)j < d->max_len && i + j < nt) {
            const char *tt = tokens[i + j].text ? tokens[i + j].text : "";
            if (!joined) {
                joined = strdup(tt);
            } else {
                size_t jl = strlen(joined), tl = strlen(tt);
                char *nj = (char *)realloc(joined, jl + tl + 2);
                if (!nj) {
                    free(joined);
                    return -1;
                }
                joined = nj;
                joined[jl] = ' ';
                memcpy(joined + jl + 1, tt, tl + 1);
            }
            if (!joined) return -1;
            j++;
            char *lc = ll_utf8_tolower(joined);
            if (!lc) {
                free(joined);
                return -1;
            }
            const char *proper = (const char *)ll_strmap_get(&d->phrases, lc);
            free(lc);
            if (proper && !misc_str_all_upper(joined) && !misc_str_eq(joined, proper)) {
                if (i > 0 && misc_tok_sent_start(&tokens[i - 1]) &&
                    !misc_starts_with_upper(proper))
                    continue;
                const char *msg = all_words_uppercase(proper)
                                      ? "If the term is a proper noun, use initial capitals."
                                      : "If the term is a proper noun, use the suggested capitalization.";
                const char *sugs[1] = {proper};
                if (ll_native_push_match(out, rule, tokens[i].start, tokens[i + j - 1].end, msg,
                                         "Proper noun", sugs, 1) != 0) {
                    free(joined);
                    return -1;
                }
            }
        }
        free(joined);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* WrongWordInContextRule (ES, EN)                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    char *word0, *word1;
    char *matches0, *matches1;
    char *ctx0, *ctx1;
    char *expl0, *expl1;
    ll_regex *word_re0, *word_re1;
    ll_regex *ctx_re0, *ctx_re1;
} wwic_entry;

typedef struct {
    const char *message;       /* $SUGGESTION, $WRONGWORD */
    const char *long_message;  /* plus $EXPLANATION_SUGGESTION, $EXPLANATION_WRONGWORD */
    const char *short_message;
    int match_lemmas;
    wwic_entry *items;
    size_t n, cap;
    ll_regex_pool pool;
} wwic_data;

static void wwic_free(void *p) {
    wwic_data *d = (wwic_data *)p;
    if (!d) return;
    for (size_t i = 0; i < d->n; i++) {
        wwic_entry *e = &d->items[i];
        free(e->word0); free(e->word1);
        free(e->matches0); free(e->matches1);
        free(e->ctx0); free(e->ctx1);
        free(e->expl0); free(e->expl1);
    }
    free(d->items);
    ll_regex_pool_free(&d->pool);
    free(d);
}

static char *add_boundaries(const char *str) {
    int ignore_case = 0;
    if (strncmp(str, "(?i)", 4) == 0) {
        ignore_case = 1;
        str += 4;
    }
    size_t sl = strlen(str);
    char *out = (char *)malloc(sl + 32);
    if (!out) return NULL;
    snprintf(out, sl + 32, "%s\\b(%s)\\b", ignore_case ? "(?i)" : "", str);
    return out;
}

static ll_regex *compile_word_regex(ll_regex_pool *pool, const char *word, char *err,
                                    size_t errsz) {
    char *pat = add_boundaries(word);
    if (!pat) return NULL;
    ll_regex *re = NULL;
    if (ll_regex_compile(pool, pat, 0, 0, &re, err, errsz) != 0) re = NULL;
    free(pat);
    return re;
}

static int wwic_load(wwic_data *d, const char *data_dir, const char *rel, char *err,
                     size_t errsz) {
    char *content = misc_read_file(data_dir, rel, err, errsz);
    if (!content) return -1;
    /* d is zero-initialized, so the regex pool is already initialized. */
    char *save = NULL;
    for (char *raw = strtok_r(content, "\n", &save); raw; raw = strtok_r(NULL, "\n", &save)) {
        size_t rl = strlen(raw);
        if (rl > 0 && raw[rl - 1] == '\r') raw[--rl] = '\0';
        /* skip if trim empty or starts # */
        const char *t = raw;
        while (*t && (unsigned char)*t <= ' ') t++;
        if (!*t || *t == '#') continue;
        /* split by tabs; Java split drops trailing empty */
        char *cols[16];
        size_t ncols = 0;
        char *p = raw;
        while (ncols < 16) {
            char *tab = strchr(p, '\t');
            if (!tab) {
                if (*p || ncols == 0) cols[ncols++] = p;
                break;
            }
            *tab = '\0';
            cols[ncols++] = p;
            p = tab + 1;
        }
        if (ncols < 6) continue;
        wwic_entry e;
        memset(&e, 0, sizeof(e));
        e.word0 = strdup(cols[0]);
        e.word1 = strdup(cols[1]);
        e.matches0 = strdup(cols[2]);
        e.matches1 = strdup(cols[3]);
        e.ctx0 = strdup(cols[4]);
        e.ctx1 = strdup(cols[5]);
        e.expl0 = ncols > 6 ? strdup(cols[6]) : strdup("");
        e.expl1 = ncols > 7 ? strdup(cols[7]) : strdup("");
        e.word_re0 = compile_word_regex(&d->pool, e.word0, err, errsz);
        e.word_re1 = compile_word_regex(&d->pool, e.word1, err, errsz);
        e.ctx_re0 = compile_word_regex(&d->pool, e.ctx0, err, errsz);
        e.ctx_re1 = compile_word_regex(&d->pool, e.ctx1, err, errsz);
        if (!e.word_re0 || !e.word_re1 || !e.ctx_re0 || !e.ctx_re1) {
            free(e.word0); free(e.word1); free(e.matches0); free(e.matches1);
            free(e.ctx0); free(e.ctx1); free(e.expl0); free(e.expl1);
            free(content);
            return -1;
        }
        if (d->n == d->cap) {
            size_t nc = d->cap ? d->cap * 2 : 8;
            wwic_entry *ni = (wwic_entry *)realloc(d->items, nc * sizeof(*ni));
            if (!ni) {
                free(content);
                return -1;
            }
            d->items = ni;
            d->cap = nc;
        }
        d->items[d->n++] = e;
    }
    free(content);
    return 0;
}

static char *literal_replace_first(const char *s, const char *from, const char *to) {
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

static char *wwic_message(wwic_data *d, const char *wrong, const char *sugg,
                          const char *expl_sugg, const char *expl_wrong) {
    int use_long = expl_sugg && *expl_sugg && expl_wrong && *expl_wrong;
    char *m1 = literal_replace_first(use_long ? d->long_message : d->message, "$SUGGESTION", sugg ? sugg : "");
    char *m2 = m1 ? literal_replace_first(m1, "$WRONGWORD", wrong ? wrong : "") : NULL;
    free(m1);
    char *m3 = NULL, *m4 = NULL;
    if (use_long) {
        m3 = m2 ? literal_replace_first(m2, "$EXPLANATION_SUGGESTION", expl_sugg) : NULL;
        free(m2);
        m4 = m3 ? literal_replace_first(m3, "$EXPLANATION_WRONGWORD", expl_wrong) : NULL;
        free(m3);
        return m4;
    }
    return m2;
}

/* StringTools.preserveCase(inputString, modelString) */
static char *wwic_preserve_case(char *input, const char *model) {
    if (!input) return NULL;
    if (!model || !*model) return input;
    if (ll_is_capitalized_word(model)) {
        char *lower = ll_utf8_tolower(input);
        if (!lower) return input;
        char *res = ll_utf8_upper_first(lower);
        free(lower);
        if (!res) return input;
        free(input);
        return res;
    }
    if (ll_is_all_uppercase(model)) {
        char *res = ll_utf8_toupper(input);
        if (!res) return input;
        free(input);
        return res;
    }
    return input;
}

static int wwic_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t nt,
                      const char *text, ll_rule_match_vec *out) {
    (void)text;
    wwic_data *d = (wwic_data *)ll_native_rule_data(lang, rule);
    if (!d || !tokens || nt < 2) return 0;
    for (size_t ei = 0; ei < d->n; ei++) {
        wwic_entry *e = &d->items[ei];
        int matched_word[2] = {0, 0};
        const char *token_word[2] = {"", ""};
        size_t word_idx[2] = {0, 0};
        ll_regex *wre[2] = {e->word_re0, e->word_re1};
        for (size_t i = 1; i < nt && !matched_word[0]; i++) {
            if (misc_tok_has_partial_pos(&tokens[i], "IS_URL")) continue;
            token_word[0] = tokens[i].text ? tokens[i].text : "";
            word_idx[0] = i;
            if (ll_regex_match(wre[0], token_word[0])) matched_word[0] = 1;
        }
        for (size_t j = 1; j < nt && !matched_word[1]; j++) {
            if (misc_tok_has_partial_pos(&tokens[j], "IS_URL")) continue;
            token_word[1] = tokens[j].text ? tokens[j].text : "";
            word_idx[1] = j;
            if (ll_regex_match(wre[1], token_word[1])) matched_word[1] = 1;
        }
        int found_word = -1, not_found = -1;
        size_t start_pos = 0, end_pos = 0;
        const char *matched_token = "";
        if (matched_word[0] && !matched_word[1]) {
            found_word = 0;
            not_found = 1;
            size_t idx = word_idx[0];
            start_pos = tokens[idx].start;
            end_pos = tokens[idx].end;
            matched_token = token_word[0];
        } else if (matched_word[1] && !matched_word[0]) {
            found_word = 1;
            not_found = 0;
            size_t idx = word_idx[1];
            start_pos = tokens[idx].start;
            end_pos = tokens[idx].end;
            matched_token = token_word[1];
        }
        if (found_word < 0) continue;
        ll_regex *ctx[2] = {e->ctx_re0, e->ctx_re1};
        int matched_ctx[2] = {0, 0};
        for (size_t i = 1; i < nt && !matched_ctx[found_word]; i++) {
            if (d->match_lemmas) {
                for (size_t ri = 0; ri < tokens[i].n_readings && !matched_ctx[found_word]; ri++) {
                    const char *lem = tokens[i].readings[ri].lemma;
                    if (lem && *lem && ll_regex_match(ctx[found_word], lem))
                        matched_ctx[found_word] = 1;
                }
            } else {
                const char *tok = tokens[i].text ? tokens[i].text : "";
                if (ll_regex_match(ctx[found_word], tok)) matched_ctx[found_word] = 1;
            }
        }
        for (size_t i = 1; i < nt && !matched_ctx[not_found]; i++) {
            if (d->match_lemmas) {
                for (size_t ri = 0; ri < tokens[i].n_readings && !matched_ctx[not_found]; ri++) {
                    const char *lem = tokens[i].readings[ri].lemma;
                    if (lem && *lem && ll_regex_match(ctx[not_found], lem))
                        matched_ctx[not_found] = 1;
                }
            } else {
                const char *tok = tokens[i].text ? tokens[i].text : "";
                if (ll_regex_match(ctx[not_found], tok)) matched_ctx[not_found] = 1;
            }
        }
        if (matched_ctx[not_found] && !matched_ctx[found_word]) {
            const char *pat = found_word == 0 ? e->matches0 : e->matches1;
            const char *rep = found_word == 0 ? e->matches1 : e->matches0;
            ll_regex *pre = NULL;
            char derr[64];
            char *repl = NULL;
            size_t pat_len = strlen(pat);
            char *ci_pat = (char *)malloc(pat_len + 6);
            if (ci_pat) {
                memcpy(ci_pat, "(?i)", 4);
                memcpy(ci_pat + 4, pat, pat_len + 1);
                if (ll_regex_compile(&d->pool, ci_pat, 0, 0, &pre, derr, sizeof(derr)) == 0 && pre)
                    repl = ll_regex_replace_first(pre, matched_token, rep);
                free(ci_pat);
            }
            if (!repl) repl = strdup(matched_token);
            repl = wwic_preserve_case(repl, matched_token);
            const char *expl_sugg = not_found == 0 ? e->expl0 : e->expl1;
            const char *expl_wrong = found_word == 0 ? e->expl0 : e->expl1;
            char *msg = wwic_message(d, matched_token, repl, expl_sugg, expl_wrong);
            if (!msg) {
                free(repl);
                return -1;
            }
            char *tmp = (char *)malloc(strlen(rule->id) + strlen(matched_token) +
                                       strlen(repl) + 3);
            char *rid = NULL;
            if (tmp) {
                sprintf(tmp, "%s_%s_%s", rule->id, matched_token, repl);
                rid = ll_native_to_id(lang, tmp);
                free(tmp);
            }
            const char *sugs[1] = {repl};
            int rc = ll_native_push_match(out, rule, start_pos, end_pos, msg,
                                          d->short_message, sugs, 1);
            if (rc == 0 && rid) {
                out->items[out->n - 1].rule_id = strdup(rid);
            }
            free(rid);
            free(msg);
            free(repl);
            if (rc != 0) return -1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* EN_DASH_RULE, PT_*_DASH_RULE (AbstractDashRule)                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    ll_strmap variants;
    size_t max_len;
    const char *message;
    const char *word_chars; /* non-ASCII characters that are not a boundary */
} dash_data;

static void dash_free(void *p) {
    dash_data *d = (dash_data *)p;
    if (!d) return;
    ll_strmap_free(&d->variants, NULL);
    free(d);
}

static int dash_add_variant(dash_data *d, const char *s) {
    if (!s || !*s) return 0;
    size_t l = strlen(s);
    if (l > d->max_len) d->max_len = l;
    return ll_strmap_put(&d->variants, s, (void *)1, NULL);
}

static int dash_load(dash_data *d, const char *data_dir, const char *rel, char *err,
                     size_t errsz) {
    char *content = misc_read_file(data_dir, rel, err, errsz);
    if (!content) return -1;
    char *save = NULL;
    for (char *raw = strtok_r(content, "\n", &save); raw; raw = strtok_r(NULL, "\n", &save)) {
        size_t rl = strlen(raw);
        if (rl > 0 && raw[rl - 1] == '\r') raw[--rl] = '\0';
        if (rl == 0 || raw[0] == '#') continue;
        char *word = raw;
        size_t l = strlen(word);
        if (l > 0 && (word[l - 1] == '+' || word[l - 1] == '?')) continue;
        if (l > 0 && (word[l - 1] == '*' || word[l - 1] == '$')) word[--l] = '\0';
        if (!*word) continue;
        /* build variants replacing '-' with – (E2 80 93), — (E2 80 94),
         * " – ", " — " */
        const char *dashes[4] = {"\xE2\x80\x93", "\xE2\x80\x94", " \xE2\x80\x93 ",
                                 " \xE2\x80\x94 "};
        for (int v = 0; v < 4; v++) {
            size_t cap = strlen(word) * 3 + 16, o = 0;
            char *buf = (char *)malloc(cap);
            if (!buf) continue;
            for (size_t i = 0; i < strlen(word); i++) {
                if (word[i] == '-') {
                    size_t dl = strlen(dashes[v]);
                    if (o + dl + 1 > cap) {
                        cap = (o + dl + 1) * 2;
                        buf = (char *)realloc(buf, cap);
                    }
                    memcpy(buf + o, dashes[v], dl);
                    o += dl;
                } else {
                    if (o + 2 > cap) {
                        cap = (o + 2) * 2;
                        buf = (char *)realloc(buf, cap);
                    }
                    buf[o++] = word[i];
                }
            }
            buf[o] = '\0';
            dash_add_variant(d, buf);
            free(buf);
        }
    }
    free(content);
    return 0;
}

typedef struct {
    size_t begin, end;
} dash_hit;

static int dash_hit_cmp(const void *a, const void *b) {
    const dash_hit *x = (const dash_hit *)a, *y = (const dash_hit *)b;
    if (x->end != y->end) return x->end > y->end ? -1 : 1;
    if (x->begin != y->begin) return x->begin < y->begin ? -1 : 1;
    return 0;
}

/* AbstractDashRule.isBoundary for the character at p (len bytes left). */
static int dash_is_boundary(const dash_data *d, const char *p, size_t len) {
    unsigned char c = (unsigned char)*p;
    if (c < 0x80) return !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'));
    if (!d->word_chars) return 1;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(p, &cp);
    char ch[8];
    if (k == 0 || k > len || k >= sizeof(ch)) return 1;
    memcpy(ch, p, k);
    ch[k] = '\0';
    return strstr(d->word_chars, ch) == NULL;
}

static int dash_boundary_before(const dash_data *d, const char *s, size_t pos) {
    size_t p = pos - 1;
    while (p > 0 && ((unsigned char)s[p] & 0xC0) == 0x80) p--;
    return dash_is_boundary(d, s + p, pos - p);
}

static int dash_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t nt,
                      const char *text, ll_rule_match_vec *out) {
    dash_data *d = (dash_data *)ll_native_rule_data(lang, rule);
    if (!d || !tokens || nt < 1 || !text) return 0;
    size_t s_start = tokens[0].start;
    size_t s_end = tokens[0].sent_text_end >= s_start ? tokens[0].sent_text_end : tokens[nt - 1].end;
    if (s_end > s_start + strlen(text)) s_end = strlen(text);
    const char *s = text + s_start;
    size_t slen = s_end - s_start;
    if (slen == 0 || d->max_len == 0) return 0;
    dash_hit *hits = NULL;
    size_t n_hits = 0, cap_hits = 0;
    for (size_t i = 0; i < slen; i++) {
        /* try lengths that end within the sentence; limit by max_len */
        size_t maxl = d->max_len < slen - i ? d->max_len : slen - i;
        for (size_t l = 1; l <= maxl; l++) {
            char stackbuf[128];
            char *buf = l < sizeof(stackbuf) ? stackbuf : (char *)malloc(l + 1);
            if (!buf) break;
            memcpy(buf, s + i, l);
            buf[l] = '\0';
            int found = ll_strmap_get(&d->variants, buf) != NULL;
            if (buf != stackbuf) free(buf);
            if (found) {
                if (n_hits == cap_hits) {
                    size_t nc = cap_hits ? cap_hits * 2 : 16;
                    dash_hit *ni = (dash_hit *)realloc(hits, nc * sizeof(*ni));
                    if (!ni) {
                        free(hits);
                        return -1;
                    }
                    hits = ni;
                    cap_hits = nc;
                }
                hits[n_hits].begin = i;
                hits[n_hits].end = i + l;
                n_hits++;
            }
        }
    }
    if (n_hits > 1) qsort(hits, n_hits, sizeof(*hits), dash_hit_cmp);
    size_t *starts = n_hits ? (size_t *)malloc(n_hits * sizeof(size_t)) : NULL;
    size_t n_starts = 0;
    for (size_t hi = 0; hi < n_hits; hi++) {
        size_t begin = hits[hi].begin, end = hits[hi].end;
        int skip = 0;
        for (size_t q = 0; q < n_starts; q++)
            if (starts[q] == begin) { skip = 1; break; }
        if (skip) continue;
        if (begin > 0 && !dash_boundary_before(d, s, begin)) continue;
        if (end < slen && !dash_is_boundary(d, s + end, slen - end)) continue;
        /* suggestion: replace " ?[–—] ?" with "-" */
        size_t cap = (end - begin) * 2 + 4, o = 0;
        char *sug = (char *)malloc(cap);
        if (!sug) continue;
        for (size_t p = begin; p < end;) {
            size_t q = p;
            if (s[q] == ' ') q++;
            if (q + 2 < end + 1 && (unsigned char)s[q] == 0xE2 && q + 2 < end &&
                (unsigned char)s[q + 1] == 0x80 &&
                ((unsigned char)s[q + 2] == 0x93 || (unsigned char)s[q + 2] == 0x94)) {
                q += 3;
                if (q < end && s[q] == ' ') q++;
                if (o + 2 > cap) {
                    cap = (o + 2) * 2;
                    sug = (char *)realloc(sug, cap);
                }
                sug[o++] = '-';
                p = q;
            } else {
                if (o + 2 > cap) {
                    cap = (o + 2) * 2;
                    sug = (char *)realloc(sug, cap);
                }
                sug[o++] = s[p++];
            }
        }
        sug[o] = '\0';
        const char *sugs[1] = {sug};
        int rc = ll_native_push_match(out, rule, s_start + begin, s_start + end,
                                      d->message, "", sugs, 1);
        free(sug);
        if (rc != 0) {
            free(starts);
            free(hits);
            return -1;
        }
        if (starts) starts[n_starts++] = begin;
    }
    free(starts);
    free(hits);
    return 0;
}

/* ------------------------------------------------------------------ */
/* EN_CONSISTENT_APOS (ConsistentApostrophesRule)                     */
/* ------------------------------------------------------------------ */

static int consistent_apos_has_two_types(ll_sentence *sentences, size_t n_sentences) {
    int typewriter = 0, typographic = 0;
    for (size_t si = 0; si < n_sentences; si++) {
        ll_sentence *s = &sentences[si];
        for (size_t i = 0; i < s->n_tokens; i++) {
            const char *tok = s->tokens[i].text ? s->tokens[i].text : "";
            if (!strchr(tok, '\'')) continue;
            if (s->tokens[i].typographic_apostrophe) typographic = 1;
            else typewriter = 1;
            if (typewriter && typographic) return 1;
        }
    }
    return 0;
}

static int consistent_apos_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                      ll_sentence *sentences, size_t n_sentences,
                                      ll_rule_match_vec *out) {
    (void)lang;
    (void)text;
    if (!sentences) return 0;
    if (!consistent_apos_has_two_types(sentences, n_sentences)) return 0;
    for (size_t si = 0; si < n_sentences; si++) {
        ll_sentence *s = &sentences[si];
        for (size_t i = 0; i < s->n_tokens; i++) {
            ll_token *tok = &s->tokens[i];
            const char *tt = tok->text ? tok->text : "";
            if (!strchr(tt, '\'')) continue;
            const char *base = NULL;
            char *repl = NULL;
            if (!tok->typographic_apostrophe) {
                base = "You used a typewriter-style apostrophe here, but a typographic apostrophe "
                       "elsewhere in this text.";
                size_t l = strlen(tt);
                repl = (char *)malloc(l * 2 + 1);
                if (repl) {
                    size_t o = 0;
                    for (size_t q = 0; q < l; q++) {
                        if (tt[q] == '\'') {
                            memcpy(repl + o, "\xE2\x80\x99", 3);
                            o += 3;
                        } else {
                            repl[o++] = tt[q];
                        }
                    }
                    repl[o] = '\0';
                }
            } else {
                base = "You used a typographic apostrophe here, but a typewriter-style apostrophe "
                       "elsewhere in this text.";
                repl = strdup(tt);
            }
            if (!repl) continue;
            char *msg = (char *)malloc(strlen(base) + 80);
            if (!msg) {
                free(repl);
                return -1;
            }
            sprintf(msg, "%s Both are correct, but consider using the same type everywhere in your text.",
                    base);
            const char *sugs[1] = {repl};
            int rc = ll_native_push_match(out, rule, tok->start, tok->end, msg, "", sugs, 1);
            free(msg);
            free(repl);
            if (rc != 0) return -1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Registration                                                       */
/* ------------------------------------------------------------------ */

static int init_portuguese(ll_language *lang, const char *code, const char *data_dir, char *err,
                           size_t errsz) {
    wwic_data *w = (wwic_data *)calloc(1, sizeof(*w));
    if (!w) return -1;
    w->message = "Pretende dizer <suggestion>$SUGGESTION</suggestion> em vez de $WRONGWORD?";
    w->long_message =
        "Considere <suggestion>$SUGGESTION</suggestion>, i.e. $EXPLANATION_SUGGESTION, em vez de "
        "'$WRONGWORD', i.e. $EXPLANATION_WRONGWORD?";
    w->short_message = "Possível confusão de termos. Verifique.";
    if (wwic_load(w, data_dir, "wrongWordInContext.txt", err, errsz) != 0) {
        wwic_free(w);
        return -1;
    }
    if (ll_native_add_rule(lang, "PORTUGUESE_WRONG_WORD_IN_CONTEXT",
                           "Confusão de palavra dentro do contexto (p.ex. infligir/infringir, etc.)",
                           "SEMANTICS", ll_portuguese_category(code, "SEMANTICS"), "grammar", NULL,
                           0, 0, wwic_match, NULL, w, wwic_free, err, errsz) != 0)
        return -1;
    int pre_reform = strcmp(code, "pt-AO") == 0 || strcmp(code, "pt-MZ") == 0;
    if (!pre_reform && strcmp(code, "pt-BR") != 0 && strcmp(code, "pt-PT") != 0) return 0;
    dash_data *d = (dash_data *)calloc(1, sizeof(*d));
    if (!d) return -1;
    ll_strmap_init(&d->variants);
    d->message = "Um travessão foi utilizado em vez de um hífen.";
    d->word_chars = "ÂâÃãÇçÊêÓóÔôÕõü";
    if (dash_load(d, data_dir,
                  pre_reform ? "pre-reform-compounds.txt" : "post-reform-compounds.txt", err,
                  errsz) != 0) {
        dash_free(d);
        return -1;
    }
    return ll_native_add_rule(lang, pre_reform ? "PT_PREAO_DASH_RULE" : "PT_POSAO_DASH_RULE",
                              "Travessões no lugar de hífens", "TYPOGRAPHY",
                              ll_portuguese_category(code, "TYPOGRAPHY"), "typographical", NULL, 0,
                              1, dash_match, NULL, d, dash_free, err, errsz);
}

int ll_misc_native_rules_init(ll_language *lang, const char *lang_code, const char *data_dir,
                              char *err, size_t errsz) {
    if (!lang || !lang_code || !data_dir) return 0;
    if (ll_is_portuguese_code(lang_code))
        return init_portuguese(lang, lang_code, data_dir, err, errsz);
    if (ll_is_german_code(lang_code)) {
        wwic_data *d = (wwic_data *)calloc(1, sizeof(*d));
        if (!d) return -1;
        d->message = "Mögliche Wortverwechslung: Meinten Sie <suggestion>$SUGGESTION</suggestion> "
                     "anstatt '$WRONGWORD'?";
        d->long_message = "Mögliche Wortverwechslung: Meinten Sie "
                          "<suggestion>$SUGGESTION</suggestion> (= $EXPLANATION_SUGGESTION) "
                          "anstatt '$WRONGWORD' (= $EXPLANATION_WRONGWORD)?";
        d->short_message = "Mögliche Wortverwechslung";
        if (wwic_load(d, data_dir, "wrongWordInContext.txt", err, errsz) != 0) {
            wwic_free(d);
            return -1;
        }
        return ll_native_add_rule(lang, "GERMAN_WRONG_WORD_IN_CONTEXT",
                                  "Mögliche Wortverwechslungen: $match", "CONFUSED_WORDS",
                                  "Leicht zu verwechselnde Wörter", "misspelling", NULL, 0, 0,
                                  wwic_match, NULL, d, wwic_free, err, errsz);
    }
    if (ll_is_catalan_code(lang_code)) {
        wwic_data *d = (wwic_data *)calloc(1, sizeof(*d));
        if (!d) return -1;
        d->message = "¿Volíeu dir <suggestion>$SUGGESTION</suggestion> en lloc de \"$WRONGWORD\"?";
        d->long_message = "¿Volíeu dir <suggestion>$SUGGESTION</suggestion> ($EXPLANATION_SUGGESTION) "
                          "en lloc de \"$WRONGWORD\" ($EXPLANATION_WRONGWORD)?";
        d->short_message = "Possible confusió";
        d->match_lemmas = 1;
        if (wwic_load(d, data_dir, "wrongWordInContext.txt", err, errsz) != 0) {
            wwic_free(d);
            return -1;
        }
        return ll_native_add_rule(lang, "CATALAN_WRONG_WORD_IN_CONTEXT",
                                  "Confusió segons el context: $match", "CONFUSED_WORDS", "Z) Confusions",
                                  "grammar", NULL, 0, 0, wwic_match, NULL, d, wwic_free, err, errsz);
    }
    if (strcmp(lang_code, "es") == 0) {
        wwic_data *d = (wwic_data *)calloc(1, sizeof(*d));
        if (!d) return -1;
        d->message =
            "¿Quería decir <suggestion>$SUGGESTION</suggestion> en vez de \"$WRONGWORD\"?";
        d->long_message =
            "¿Quería decir <suggestion>$SUGGESTION</suggestion> ($EXPLANATION_SUGGESTION) en vez de \"$WRONGWORD\" ($EXPLANATION_WRONGWORD)?";
        d->short_message = "Posible confusión";
        d->match_lemmas = 1;
        if (wwic_load(d, data_dir, "wrongWordInContext.txt", err, errsz) != 0) {
            wwic_free(d);
            return -1;
        }
        if (ll_native_add_rule(lang, "SPANISH_WRONG_WORD_IN_CONTEXT",
                               "Confusión según el contexto: $match", "CONFUSED_WORDS",
                               "Confusiones", "grammar", NULL, 0, 0, wwic_match, NULL, d,
                               wwic_free, err, errsz) != 0)
            return -1;
    } else if (strncmp(lang_code, "en", 2) == 0 &&
               (lang_code[2] == '\0' || lang_code[2] == '-')) {
        {
            specific_case_data *d = (specific_case_data *)calloc(1, sizeof(*d));
            if (!d) return -1;
            ll_strmap_init(&d->phrases);
            if (specific_case_load(d, data_dir, "specific_case.txt") != 0) {
                specific_case_free(d);
                ll_set_error(err, errsz, "cannot load specific_case.txt");
                return -1;
            }
            if (ll_native_add_rule(lang, "EN_SPECIFIC_CASE",
                                   "Checks upper/lower case spelling of some proper nouns",
                                   "CASING", "Capitalization", "misspelling",
                                   "https://languagetool.org/insights/post/spelling-capital-letters/",
                                   0, 0, specific_case_match, NULL, d, specific_case_free, err,
                                   errsz) != 0)
                return -1;
        }
        {
            wwic_data *d = (wwic_data *)calloc(1, sizeof(*d));
            if (!d) return -1;
            d->message =
                "Possibly confused word: Did you mean <suggestion>$SUGGESTION</suggestion> instead of '$WRONGWORD'?";
            d->long_message =
                "Possibly confused word: Did you mean <suggestion>$SUGGESTION</suggestion> (= $EXPLANATION_SUGGESTION) instead of '$WRONGWORD' (= $EXPLANATION_WRONGWORD)?";
            d->short_message = "Possibly confused word";
            d->match_lemmas = 0;
            if (wwic_load(d, data_dir, "wrongWordInContext.txt", err, errsz) != 0) {
                wwic_free(d);
                return -1;
            }
            if (ll_native_add_rule(lang, "ENGLISH_WRONG_WORD_IN_CONTEXT",
                                   "commonly confused words: $match", "CONFUSED_WORDS",
                                   "Commonly Confused Words", "misspelling", NULL, 0, 0, wwic_match,
                                   NULL, d, wwic_free, err, errsz) != 0)
                return -1;
        }
        {
            dash_data *d = (dash_data *)calloc(1, sizeof(*d));
            if (!d) return -1;
            ll_strmap_init(&d->variants);
            d->message = "A dash was used instead of a hyphen.";
            if (dash_load(d, data_dir, "compounds.txt", err, errsz) != 0) {
                dash_free(d);
                return -1;
            }
            if (ll_native_add_rule(
                    lang, "EN_DASH_RULE",
                    "Checks if hyphenated words were spelled with dashes (e.g., 'T — shirt' instead 'T-shirt').",
                    "TYPOGRAPHY", "Typography", "uncategorized",
                    "https://languagetool.org/insights/post/hyphen/", 0, 1, dash_match, NULL, d,
                    dash_free, err, errsz) != 0)
                return -1;
        }
        {
            if (ll_native_add_rule(
                    lang, "EN_CONSISTENT_APOS",
                    "Checks if the two types of apostrophes (' and ’) are used consistently in a text.",
                    "MISC", "Miscellaneous", "uncategorized",
                    "https://languagetool.org/insights/post/punctuation-guide/#what-is-an-apostrophe",
                    1, 0, NULL, consistent_apos_text_match, NULL, NULL, err, errsz) != 0)
                return -1;
        }
    }
    return 0;
}
