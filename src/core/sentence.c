#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

void ll_token_free(ll_token *t) {
    if (!t) return;
    free(t->text);
    ll_readings_free(t->readings, t->n_readings);
    for (size_t i = 0; i < t->n_chunk_tags; i++) free(t->chunk_tags[i]);
    free(t->chunk_tags);
    memset(t, 0, sizeof(*t));
}

static int token_clone_into(ll_token *dst, const ll_token *src) {
    memset(dst, 0, sizeof(*dst));
    dst->no_real_pos = -1;
    dst->has_tagged = -1;
    dst->text = strdup(src->text ? src->text : "");
    if (!dst->text) return -1;
    dst->start = src->start;
    dst->end = src->end;
    for (size_t i = 0; i < src->n_readings; i++) {
        const ll_reading *rd = &src->readings[i];
        if (ll_readings_push(&dst->readings, &dst->n_readings, &dst->cap_readings,
                             rd->token, rd->lemma, rd->pos) != 0)
            return -1;
    }
    dst->whitespace_before = src->whitespace_before;
    for (size_t i = 0; i < src->n_chunk_tags; i++) {
        ll_token_add_chunk(dst, src->chunk_tags[i]);
        if (dst->n_chunk_tags != i + 1) return -1;
    }
    dst->immunized = src->immunized;
    dst->ignore_spelling = src->ignore_spelling;
    dst->sent_start = src->sent_start;
    dst->sent_end = src->sent_end;
    dst->para_end = src->para_end;
    dst->typographic_apostrophe = src->typographic_apostrophe;
    dst->sent_text_start = src->sent_text_start;
    dst->sent_text_end = src->sent_text_end;
    return 0;
}

/* LanguageTool keeps the token array from before the disambiguation rules, but
 * its token objects are shared with the disambiguated sentence: actions that
 * change a token in place (add, remove, addchunk, immunize) show up in both,
 * while those that build a new token (replace, filter, unify) leave the old one
 * behind. So a token is copied just before it is replaced for the first time,
 * and the ones that never were at the end. */
int ll_sentence_begin_pre(ll_sentence *s) {
    if (s->pre_tokens || s->n_tokens == 0) return 0;
    s->pre_tokens = (ll_token *)calloc(s->n_tokens, sizeof(ll_token));
    if (!s->pre_tokens) return -1;
    s->n_pre_tokens = s->n_tokens;
    return 0;
}

int ll_sentence_detach_pre(ll_sentence *s, size_t i) {
    if (!s->pre_tokens || i >= s->n_pre_tokens || s->pre_tokens[i].text) return 0;
    return token_clone_into(&s->pre_tokens[i], &s->tokens[i]);
}

int ll_sentence_finish_pre(ll_sentence *s) {
    for (size_t i = 0; i < s->n_pre_tokens; i++)
        if (ll_sentence_detach_pre(s, i) != 0) return -1;
    return 0;
}

void ll_sentence_free(ll_sentence *s) {
    if (!s) return;
    for (size_t j = 0; j < s->n_tokens; j++) ll_token_free(&s->tokens[j]);
    free(s->tokens);
    for (size_t j = 0; j < s->n_pre_tokens; j++) ll_token_free(&s->pre_tokens[j]);
    free(s->pre_tokens);
    memset(s, 0, sizeof(*s));
}

void ll_sentence_vec_free(ll_sentence_vec *v) {
    if (!v) return;
    for (size_t i = 0; i < v->n; i++) ll_sentence_free(&v->items[i]);
    free(v->items);
    v->items = NULL;
    v->n = v->cap = 0;
}

int ll_token_no_real_pos(const ll_token *tok) {
    ll_token *m = (ll_token *)tok;
    if (m->no_real_pos >= 0) return m->no_real_pos;
    int res = !tok->empty_tag;
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (!p || !*p) continue;
        if (p[0] == 'S' && p[1] == 'E' && strcmp(p, "SENT_END") == 0) continue;
        if (p[0] == 'P' && p[1] == 'A' && strcmp(p, "PARA_END") == 0) continue;
        /* PatternRuleTest runs without the English module, so there is no such tag there. */
        if (ll_get_test_mode() && p[0] == '_' && p[1] == 'e' && strcmp(p, "_english_ignore_") == 0) continue;
        res = 0;
        break;
    }
    m->no_real_pos = res;
    return res;
}

int ll_token_has_same_lemmas(const ll_token *tok) {
    if (tok->n_readings == 0) return 1;
    const char *first = tok->readings[0].lemma;
    for (size_t i = 1; i < tok->n_readings; i++) {
        const char *l = tok->readings[i].lemma;
        if (first == NULL && l == NULL) continue;
        if (!first || !l || strcmp(first, l) != 0) return 0;
    }
    return 1;
}

void ll_token_add_reading(ll_token *tok, const char *token, const char *lemma, const char *pos) {
    ll_readings_push(&tok->readings, &tok->n_readings, &tok->cap_readings,
                     token ? token : tok->text, lemma, pos);
    tok->no_real_pos = -1;
    tok->has_tagged = -1;
}

/* AnalyzedTokenReadings.addReading(): the new reading takes the place of a
 * trailing reading without POS tag. */
void ll_token_add_marker(ll_token *tok, const char *pos) {
    char *lemma = tok->n_readings > 0 && tok->readings[0].lemma ? strdup(tok->readings[0].lemma) : NULL;
    if (tok->n_readings > 0 && !tok->readings[tok->n_readings - 1].pos) {
        ll_reading *last = &tok->readings[--tok->n_readings];
        free(last->token);
        free(last->lemma);
    }
    ll_readings_push(&tok->readings, &tok->n_readings, &tok->cap_readings, tok->text, lemma, pos);
    free(lemma);
    tok->no_real_pos = -1;
    tok->has_tagged = -1;
}

void ll_token_set_readings(ll_token *tok, ll_reading *readings, size_t n_readings) {
    ll_readings_free(tok->readings, tok->n_readings);
    tok->empty_tag = 0;
    tok->readings = readings;
    tok->n_readings = n_readings;
    tok->cap_readings = n_readings;
    if (tok->n_readings == 0) {
        ll_reading *r = (ll_reading *)calloc(1, sizeof(ll_reading));
        if (r) {
            r[0].token = strdup(tok->text);
            tok->readings = r;
            tok->n_readings = 1;
            tok->cap_readings = 1;
        }
    }
    if (tok->sent_end) {
        int has = 0;
        for (size_t i = 0; i < tok->n_readings; i++) {
            if (tok->readings[i].pos && strcmp(tok->readings[i].pos, "SENT_END") == 0) {
                has = 1;
                break;
            }
        }
        if (!has) ll_token_add_marker(tok, "SENT_END");
    }
    tok->no_real_pos = -1;
    tok->has_tagged = -1;
}

void ll_token_add_chunk(ll_token *tok, const char *tag) {
    if (!tag || !*tag) return;
    for (size_t i = 0; i < tok->n_chunk_tags; i++)
        if (strcmp(tok->chunk_tags[i], tag) == 0) return;
    if (tok->n_chunk_tags == tok->cap_chunk_tags) {
        size_t nc = tok->cap_chunk_tags ? tok->cap_chunk_tags * 2 : 4;
        char **ni = (char **)realloc(tok->chunk_tags, nc * sizeof(char *));
        if (!ni) return;
        tok->chunk_tags = ni;
        tok->cap_chunk_tags = nc;
    }
    tok->chunk_tags[tok->n_chunk_tags++] = strdup(tag);
}

static int is_sentence_end_punct(const char *s) {
    return strcmp(s, ".") == 0 || strcmp(s, "!") == 0 || strcmp(s, "?") == 0 || strcmp(s, "…") == 0 ||
           strcmp(s, "‼") == 0 || strcmp(s, "⁇") == 0 || strcmp(s, "⁈") == 0 || strcmp(s, "⁉") == 0;
}

static int is_closing_punct(const char *s) {
    return strcmp(s, "\"") == 0 || strcmp(s, "'") == 0 || strcmp(s, "”") == 0 || strcmp(s, "’") == 0 ||
           strcmp(s, "»") == 0 || strcmp(s, ")") == 0 || strcmp(s, "]") == 0 || strcmp(s, "}") == 0 ||
           strcmp(s, "›") == 0;
}

static int is_opening_punct_token(const char *s) {
    return strcmp(s, "¿") == 0 || strcmp(s, "¡") == 0 || strcmp(s, "\"") == 0 || strcmp(s, "«") == 0 ||
           strcmp(s, "“") == 0 || strcmp(s, "‘") == 0 || strcmp(s, "(") == 0 || strcmp(s, "[") == 0 ||
           strcmp(s, "{") == 0 || strcmp(s, "—") == 0 || strcmp(s, "–") == 0 || strcmp(s, "-") == 0 ||
           strcmp(s, "…") == 0 || strcmp(s, "·") == 0 || strcmp(s, "•") == 0;
}

static int starts_new_sentence(const char *s) {
    if (!s || !*s) return 0;
    uint32_t r;
    ll_utf8_decode(s, &r);
    if (ll_utf8_is_upper(r) || ll_utf8_is_digit(r)) return 1;
    return is_opening_punct_token(s);
}

static int next_sentence_start_upper(const ll_raw_token *raw, size_t n_raw, size_t from) {
    size_t k = from;
    while (k < n_raw && is_opening_punct_token(raw[k].text)) k++;
    if (k >= n_raw) return 0;
    return starts_new_sentence(raw[k].text);
}

static int is_abbreviation_before(ll_language *lang, const char *prev) {
    if (!prev || !*prev) return 0;
    if (lang && lang->ops && lang->ops->is_abbreviation)
        return lang->ops->is_abbreviation(lang, prev);
    return 0;
}

static int split_sentences_heuristic(ll_language *lang, const ll_raw_token *raw, size_t n_raw,
                                     const char *text, size_t **out_starts, size_t **out_counts,
                                     size_t **out_text_starts, size_t **out_text_ends, size_t *out_n) {
    (void)text;
    size_t cap = 8, n = 0;
    size_t *starts = (size_t *)malloc(cap * sizeof(size_t));
    size_t *counts = (size_t *)malloc(cap * sizeof(size_t));
    size_t *tstarts = (size_t *)malloc(cap * sizeof(size_t));
    size_t *tends = (size_t *)malloc(cap * sizeof(size_t));
    if (!starts || !counts || !tstarts || !tends) {
        free(starts);
        free(counts);
        free(tstarts);
        free(tends);
        return -1;
    }
    if (n_raw == 0) {
        *out_starts = starts;
        *out_counts = counts;
        *out_text_starts = tstarts;
        *out_text_ends = tends;
        *out_n = 0;
        return 0;
    }
#define GROW_HEUR() do { \
        if (n == cap) { \
            cap *= 2; \
            starts = (size_t *)realloc(starts, cap * sizeof(size_t)); \
            counts = (size_t *)realloc(counts, cap * sizeof(size_t)); \
            tstarts = (size_t *)realloc(tstarts, cap * sizeof(size_t)); \
            tends = (size_t *)realloc(tends, cap * sizeof(size_t)); \
        } \
    } while (0)
    size_t start = 0;
    for (size_t i = 0; i < n_raw; i++) {
        if (!is_sentence_end_punct(raw[i].text)) continue;
        size_t j = i;
        while (j + 1 < n_raw) {
            const char *nt = raw[j + 1].text;
            if (is_sentence_end_punct(nt)) {
                j++;
                continue;
            }
            if (is_closing_punct(nt) && raw[j + 1].start == raw[j].end) {
                j++;
                continue;
            }
            break;
        }
        if (j + 1 >= n_raw) {
            GROW_HEUR();
            starts[n] = start;
            counts[n] = j - start + 1;
            tstarts[n] = raw[start].start;
            tends[n] = raw[j].end;
            n++;
            start = j + 1;
            break;
        }
        const char *prev_tok = (i > start) ? raw[i - 1].text : "";
        int has_gap = raw[j + 1].start > raw[j].end;
        int boundary = 0;
        if (!has_gap) {
            boundary = 0;
        } else if (strcmp(raw[i].text, ".") == 0) {
            if (!is_abbreviation_before(lang, prev_tok)) boundary = next_sentence_start_upper(raw, n_raw, j + 1);
        } else {
            boundary = next_sentence_start_upper(raw, n_raw, j + 1);
        }
        if (boundary) {
            GROW_HEUR();
            starts[n] = start;
            counts[n] = j - start + 1;
            tstarts[n] = raw[start].start;
            tends[n] = raw[j].end;
            n++;
            start = j + 1;
            i = j;
        }
    }
    if (start < n_raw) {
        GROW_HEUR();
        starts[n] = start;
        counts[n] = n_raw - start;
        tstarts[n] = raw[start].start;
        tends[n] = raw[n_raw - 1].end;
        n++;
    }
#undef GROW_HEUR
    *out_starts = starts;
    *out_counts = counts;
    *out_text_starts = tstarts;
    *out_text_ends = tends;
    *out_n = n;
    return 0;
}

int ll_split_sentences(ll_language *lang, const ll_raw_token *raw, size_t n_raw, const char *text,
                       size_t **out_starts, size_t **out_counts,
                       size_t **out_text_starts, size_t **out_text_ends, size_t *out_n) {
    ll_srx *srx = lang ? lang->srx : NULL;
    if (!srx)
        return split_sentences_heuristic(lang, raw, n_raw, text, out_starts, out_counts,
                                         out_text_starts, out_text_ends, out_n);
    size_t *seg_starts = NULL, *seg_ends = NULL, n_seg = 0;
    if (ll_srx_segment(srx, text ? text : "", &seg_starts, &seg_ends, &n_seg) != 0)
        return split_sentences_heuristic(lang, raw, n_raw, text, out_starts, out_counts,
                                         out_text_starts, out_text_ends, out_n);
    size_t cap = 8, n = 0;
    size_t *starts = (size_t *)malloc(cap * sizeof(size_t));
    size_t *counts = (size_t *)malloc(cap * sizeof(size_t));
    size_t *tstarts = (size_t *)malloc(cap * sizeof(size_t));
    size_t *tends = (size_t *)malloc(cap * sizeof(size_t));
    if (!starts || !counts || !tstarts || !tends) {
        free(starts);
        free(counts);
        free(tstarts);
        free(tends);
        free(seg_starts);
        free(seg_ends);
        return -1;
    }
    size_t ti = 0;
    for (size_t si = 0; si < n_seg && ti < n_raw; si++) {
        size_t s = seg_starts[si], e = seg_ends[si];
        while (ti < n_raw && raw[ti].start < s) ti++;
        size_t first = ti;
        while (ti < n_raw && raw[ti].start < e) ti++;
        if (ti > first) {
            if (n == cap) {
                cap *= 2;
                starts = (size_t *)realloc(starts, cap * sizeof(size_t));
                counts = (size_t *)realloc(counts, cap * sizeof(size_t));
                tstarts = (size_t *)realloc(tstarts, cap * sizeof(size_t));
                tends = (size_t *)realloc(tends, cap * sizeof(size_t));
            }
            starts[n] = first;
            counts[n] = ti - first;
            tstarts[n] = s;
            tends[n] = e;
            n++;
        }
    }
    if (ti < n_raw) {
        if (n == cap) {
            cap *= 2;
            starts = (size_t *)realloc(starts, cap * sizeof(size_t));
            counts = (size_t *)realloc(counts, cap * sizeof(size_t));
            tstarts = (size_t *)realloc(tstarts, cap * sizeof(size_t));
            tends = (size_t *)realloc(tends, cap * sizeof(size_t));
        }
        starts[n] = ti;
        counts[n] = n_raw - ti;
        tstarts[n] = raw[ti].start;
        tends[n] = raw[n_raw - 1].end;
        n++;
    }
    free(seg_starts);
    free(seg_ends);
    *out_starts = starts;
    *out_counts = counts;
    *out_text_starts = tstarts;
    *out_text_ends = tends;
    *out_n = n;
    return 0;
}

static int sentence_push_token(ll_sentence *s, ll_token *tok) {
    if (s->n_tokens == s->cap_tokens) {
        size_t nc = s->cap_tokens ? s->cap_tokens * 2 : 16;
        ll_token *ni = (ll_token *)realloc(s->tokens, nc * sizeof(ll_token));
        if (!ni) return -1;
        s->tokens = ni;
        s->cap_tokens = nc;
    }
    s->tokens[s->n_tokens++] = *tok;
    return 0;
}

int ll_build_sentence(ll_language *lang, const ll_raw_token *raw, size_t n_raw,
                      const char *text, size_t text_start, size_t text_end, ll_sentence *out) {
    memset(out, 0, sizeof(*out));
    ll_tagger *tagger = lang ? &lang->tagger : NULL;
    if (n_raw == 0) return 0;
    out->start = text_start;
    out->end = text_end;
    out->text = (char *)(text + out->start);
    /* SENT_START pseudo-token */
    ll_token start_tok;
    memset(&start_tok, 0, sizeof(start_tok));
    start_tok.no_real_pos = -1;
    start_tok.has_tagged = -1;
    start_tok.text = strdup("");
    start_tok.start = text_start;
    start_tok.end = text_start;
    start_tok.sent_text_start = text_start;
    start_tok.sent_text_end = text_end;
    start_tok.sent_start = 1;
    ll_token_add_reading(&start_tok, "", NULL, "SENT_START");
    sentence_push_token(out, &start_tok);

    ll_reading **tagged = NULL;
    size_t *n_tagged = NULL;
    if (lang && lang->ops && lang->ops->tag_sentence) {
        tagged = (ll_reading **)calloc(n_raw, sizeof(*tagged));
        n_tagged = (size_t *)calloc(n_raw, sizeof(*n_tagged));
        if (!tagged || !n_tagged ||
            lang->ops->tag_sentence(lang, raw, n_raw, text, text_start, text_end, tagged, n_tagged) != 0) {
            free(tagged);
            free(n_tagged);
            ll_sentence_free(out);
            return -1;
        }
    }

    for (size_t i = 0; i < n_raw; i++) {
        const char *word = raw[i].text;
        const char *prev = i > 0 ? raw[i - 1].text : "";
        const char *next = i + 1 < n_raw ? raw[i + 1].text : "";
        char *lookup = NULL;
        int has_typo_apos = 0;
        if (lang && lang->ops && lang->ops->prepare_token)
            lang->ops->prepare_token(lang, word, prev, next, &lookup, &has_typo_apos);
        const char *use = lookup ? lookup : word;
        ll_reading *rs = NULL;
        size_t nr = 0;
        if (tagged) {
            rs = tagged[i];
            nr = n_tagged[i];
        } else if (lang && lang->ops && lang->ops->tag_word)
            lang->ops->tag_word(lang, use, &rs, &nr);
        else
            ll_tagger_tag_word(tagger, use, &rs, &nr);
        ll_token tok;
        memset(&tok, 0, sizeof(tok));
        tok.no_real_pos = -1;
        tok.has_tagged = -1;
        if (lang && lang->ops && lang->ops->normalize_token_to_lookup && lookup)
            tok.text = strdup(lookup);
        else
            tok.text = strdup(word);
        tok.start = raw[i].start;
        tok.end = raw[i].end;
        tok.readings = rs;
        tok.n_readings = nr;
        tok.cap_readings = nr;
        int marks = lang && lang->ops ? lang->ops->mark_apostrophes : 0;
        if (marks && raw[i].text && ll_utf8_len(raw[i].text) > 1) {
            if ((marks & LL_MARK_TYPEWRITER_APOSTROPHE) && strchr(raw[i].text, '\''))
                ll_token_add_chunk(&tok, "containsTypewriterApostrophe");
            if ((marks & LL_MARK_TYPOGRAPHIC_APOSTROPHE) && strstr(raw[i].text, "\xE2\x80\x99"))
                ll_token_add_chunk(&tok, "containsTypographicApostrophe");
        }
        if (i > 0 && raw[i].start > raw[i - 1].end) tok.whitespace_before = 1;
        if (has_typo_apos) tok.typographic_apostrophe = 1;
        free(lookup);
        sentence_push_token(out, &tok);
    }
    free(tagged);
    free(n_tagged);
    ll_token *last = &out->tokens[out->n_tokens - 1];
    last->sent_end = 1;
    ll_token_add_marker(last, "SENT_END");
    return 0;
}
