#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef LL_USE_XML
static char *arena_attr(ll_parse_ctx *ctx, xmlNodePtr node, const char *name) {
    char *v = ll_xml_attr(node, name);
    if (!v) return NULL;
    char *r = ll_arena_strdup(ctx->arena, v);
    free(v);
    return r;
}

static char *trim_dup(ll_arena *arena, const char *s) {
    if (!s) return ll_arena_strdup(arena, "");
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) n--;
    return ll_arena_strndup(arena, s, n);
}

static char *trim_free_dup(ll_arena *arena, char *s) {
    char *r = trim_dup(arena, s);
    free(s);
    return r;
}

#endif

ll_pattern_token *ll_clone_pattern_token(ll_arena *arena, const ll_pattern_token *t) {
    if (!t) return NULL;
    ll_pattern_token *c = (ll_pattern_token *)ll_arena_alloc(arena, sizeof(ll_pattern_token));
    if (!c) return NULL;
    *c = *t;
    if (t->n_exceptions > 0) {
        c->exceptions = (ll_exception *)ll_arena_alloc(arena, t->n_exceptions * sizeof(ll_exception));
        memcpy(c->exceptions, t->exceptions, t->n_exceptions * sizeof(ll_exception));
    }
    if (t->n_and_group > 0) {
        c->and_group = (ll_pattern_token **)ll_arena_alloc(arena, t->n_and_group * sizeof(ll_pattern_token *));
        memcpy(c->and_group, t->and_group, t->n_and_group * sizeof(ll_pattern_token *));
    }
    return c;
}

#ifdef LL_USE_XML
static int parse_pos_token(ll_parse_ctx *ctx, const char *tag, int is_regexp, int negation,
                           ll_pos_token **out) {
    *out = NULL;
    if (!tag || !*tag) return 0;
    ll_pos_token *p = (ll_pos_token *)ll_arena_alloc(ctx->arena, sizeof(ll_pos_token));
    if (!p) return -1;
    p->tag = ll_arena_strdup(ctx->arena, tag);
    p->is_regexp = is_regexp;
    p->negation = negation;
    if (is_regexp) {
        if (ll_regex_compile(ctx->regex_pool, tag, 0, 1, &p->re, ctx->err, ctx->errsz) != 0) {
            ctx->failed = 1;
            return -1;
        }
        p->unknown = ll_regex_match(p->re, "UNKNOWN");
    } else {
        p->unknown = strcmp(tag, "UNKNOWN") == 0;
    }
    *out = p;
    return 0;
}

int ll_parse_match_ref(ll_parse_ctx *ctx, xmlNodePtr node, ll_match_ref **out) {
    ll_match_ref *m = (ll_match_ref *)ll_arena_alloc(ctx->arena, sizeof(ll_match_ref));
    if (!m) return -1;
    m->no = ll_xml_attr_int(node, "no", 0);
    m->regex_match = arena_attr(ctx, node, "regexp_match");
    m->regex_replace = arena_attr(ctx, node, "regexp_replace");
    m->case_conversion = arena_attr(ctx, node, "case_conversion");
    if (m->case_conversion) {
        for (char *p = m->case_conversion; *p; p++) *p = (char)tolower((unsigned char)*p);
    }
    m->postag = arena_attr(ctx, node, "postag");
    m->postag_regexp = ll_xml_attr_is(node, "postag_regexp", "yes");
    m->postag_replace = arena_attr(ctx, node, "postag_replace");
    m->include_skipped = arena_attr(ctx, node, "include_skipped");
    if (m->include_skipped) {
        for (char *p = m->include_skipped; *p; p++) *p = (char)tolower((unsigned char)*p);
    }
    m->set_pos = ll_xml_attr_is(node, "setpos", "yes");
    m->suppress_misspelled = ll_xml_attr_is(node, "suppress_misspelled", "yes");
    char *dt = ll_xml_direct_text(node);
    m->lemma = trim_free_dup(ctx->arena, dt);
    if (m->lemma && !*m->lemma) m->lemma = NULL;
    if (m->regex_match && *m->regex_match) {
        if (ll_regex_compile(ctx->regex_pool, m->regex_match, 0, 0, &m->regex_re,
                             ctx->err, ctx->errsz) != 0) {
            ctx->failed = 1;
            return -1;
        }
        m->has_regexp = 1;
    }
    if (m->postag && *m->postag && m->postag_regexp) {
        if (ll_regex_compile(ctx->regex_pool, m->postag, 0, 1, &m->postag_re,
                             ctx->err, ctx->errsz) != 0) {
            ctx->failed = 1;
            return -1;
        }
    }
    /* Match.setLemmaString: a static lemma always enables postagRegexp. */
    if (m->lemma) {
        m->postag_regexp = 1;
        if (m->postag && *m->postag && !m->postag_re) {
            if (ll_regex_compile(ctx->regex_pool, m->postag, 0, 1, &m->postag_re,
                                 ctx->err, ctx->errsz) != 0) {
                ctx->failed = 1;
                return -1;
            }
        }
    }
    *out = m;
    return 0;
}

static int parse_exception_node(ll_parse_ctx *ctx, xmlNodePtr node, int parent_case_sensitive,
                                ll_exception *out) {
    memset(out, 0, sizeof(*out));
    out->scope_next = ll_xml_attr_is(node, "scope", "next");
    out->scope_prev = ll_xml_attr_is(node, "scope", "previous");
    ll_pattern_token **toks = NULL;
    size_t n = 0;
    if (ll_parse_token_node(ctx, node, parent_case_sensitive, &toks, &n) != 0) return -1;
    if (n == 0) return -1;
    out->tok = toks[0];
    out->tok->min_occ = 1;
    out->tok->max_occ = 1;
    out->tok->n_exceptions = 0;
    return 0;
}

/* Concatenate direct text of a <token>/<exception> node, placing a marker
 * byte where a child <match> reference occurs (LanguageTool's "\\N"
 * placeholder in the pattern string). */
static char *token_text_with_refs(xmlNodePtr node) {
    size_t cap = 32, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    out[0] = '\0';
    for (xmlNodePtr c = node ? node->children : NULL; c; c = c->next) {
        if (c->type == XML_TEXT_NODE || c->type == XML_CDATA_SECTION_NODE) {
            const char *t = (const char *)c->content;
            if (!t) continue;
            size_t tl = strlen(t);
            if (len + tl + 2 > cap) {
                while (len + tl + 2 > cap) cap *= 2;
                char *tmp = (char *)realloc(out, cap);
                if (!tmp) { free(out); return NULL; }
                out = tmp;
            }
            memcpy(out + len, t, tl);
            len += tl;
            out[len] = '\0';
        } else if (c->type == XML_ELEMENT_NODE && ll_xml_is(c, "match")) {
            if (len + 3 > cap) {
                while (len + 3 > cap) cap *= 2;
                char *tmp = (char *)realloc(out, cap);
                if (!tmp) { free(out); return NULL; }
                out = tmp;
            }
            out[len++] = '\x01';
            out[len] = '\0';
        }
    }
    return out;
}

/* Port of LanguageTool StringTools.trimWhitespace: trim <= ' ' at ends,
 * collapse/remove internal runs of ASCII whitespace (tabs/newlines removed;
 * a single space between two non-whitespace chars is kept, any longer run is
 * dropped entirely). */
static char *trim_whitespace_java(const char *input) {
    if (!input) return strdup("");
    size_t len = strlen(input), a = 0, b = len;
    while (a < b && (unsigned char)input[a] <= ' ' && (unsigned char)input[a] != 1) a++;
    while (b > a && (unsigned char)input[b - 1] <= ' ' && (unsigned char)input[b - 1] != 1) b--;
    char *out = (char *)malloc(b - a + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = a; i < b; i++) {
        unsigned char c = (unsigned char)input[i];
        if (c == 1) { /* internal <match> placeholder in token text */
            out[o++] = input[i];
            continue;
        }
        if (c <= ' ') {
            unsigned char next = (i + 1 < b) ? (unsigned char)input[i + 1] : 0;
            unsigned char prev = (i > a) ? (unsigned char)input[i - 1] : 0;
            if (i > 0 && next > ' ' && prev > ' ' && c == ' ') out[o++] = ' ';
            continue;
        }
        out[o++] = input[i];
    }
    out[o] = '\0';
    return out;
}

int ll_parse_token_node(ll_parse_ctx *ctx, xmlNodePtr node, int case_sensitive_default,
                        ll_pattern_token ***out_tokens, size_t *out_n) {
    *out_tokens = NULL;
    *out_n = 0;
    ll_pattern_token *t = (ll_pattern_token *)ll_arena_alloc(ctx->arena, sizeof(ll_pattern_token));
    if (!t) return -1;
    char *dt = token_text_with_refs(node);
    char *tw = trim_whitespace_java(dt);
    free(dt);
    if (!tw) return -1;
    t->text = ll_arena_strdup(ctx->arena, tw);
    free(tw);
    t->inflected = ll_xml_attr_is(node, "inflected", "yes");
    t->negation = ll_xml_attr_is(node, "negate", "yes");
    t->min_occ = 1;
    t->max_occ = 1;
    t->whitespace_before = -1;
    t->ref_no = -2;
    int cs = case_sensitive_default;
    if (ll_xml_has_attr(node, "case_sensitive")) cs = ll_xml_attr_is(node, "case_sensitive", "yes");
    t->case_sensitive = cs;
    t->is_regexp = ll_xml_attr_is(node, "regexp", "yes");
    t->skip = ll_xml_attr_int(node, "skip", 0);
    int orig_min = 1;
    if (ll_xml_has_attr(node, "min")) orig_min = ll_xml_attr_int(node, "min", 1);
    if (ll_xml_has_attr(node, "max")) t->max_occ = ll_xml_attr_int(node, "max", 1);
    if (ll_xml_has_attr(node, "spacebefore")) {
        char *sb = ll_xml_attr(node, "spacebefore");
        if (sb) {
            if (strcmp(sb, "yes") == 0) t->whitespace_before = 1;
            else if (strcmp(sb, "no") == 0) t->whitespace_before = 0;
            else t->whitespace_before = -1;
            free(sb);
        }
    }
    if (ll_xml_has_attr(node, "chunk")) {
        t->chunk_tag = arena_attr(ctx, node, "chunk");
        t->chunk_regexp = 0;
    } else if (ll_xml_has_attr(node, "chunk_re")) {
        t->chunk_tag = arena_attr(ctx, node, "chunk_re");
        t->chunk_regexp = 1;
        if (t->chunk_tag && *t->chunk_tag) {
            ll_regex *cre = NULL;
            if (ll_regex_compile(ctx->regex_pool, t->chunk_tag, 0, 1, &cre,
                                 ctx->err, ctx->errsz) == 0)
                t->chunk_re = cre;
        }
    }
    char *pos_tag = arena_attr(ctx, node, "postag");
    int pos_re = ll_xml_attr_is(node, "postag_regexp", "yes");
    int pos_neg = ll_xml_attr_is(node, "negate_pos", "yes");
    if (pos_tag && *pos_tag) {
        if (parse_pos_token(ctx, pos_tag, pos_re, pos_neg, &t->pos) != 0) return -1;
    }
    if (t->text && *t->text && t->is_regexp && !strchr(t->text, '\x01')) {
        t->require_non_empty = strstr(t->text, "(?=.)") != NULL;
        int force_cs = strstr(t->text, "\\p{Lu}") != NULL || strstr(t->text, "\\p{Ll}") != NULL;
        if (force_cs) t->case_sensitive = 1;
        if (ll_regex_compile(ctx->regex_pool, t->text, !t->case_sensitive, 1, &t->text_re,
                             ctx->err, ctx->errsz) != 0) {
            ctx->failed = 1;
            return -1;
        }
    }
    /* Children: exceptions and <match> references. */
    for (xmlNodePtr ch = node->children; ch; ch = ch->next) {
        if (ch->type != XML_ELEMENT_NODE) continue;
        if (ll_xml_is(ch, "exception")) {
            ll_exception ex;
            /* cs, not t->case_sensitive: \p{Lu} in the token's text doesn't affect its exceptions. */
            if (parse_exception_node(ctx, ch, cs, &ex) != 0) {
                if (!ctx->failed) {
                    ll_set_error(ctx->err, ctx->errsz, "invalid exception");
                    ctx->failed = 1;
                }
                return -1;
            }
            /* LanguageTool's finalizeExceptions() ignores empty exceptions. */
            if ((!ex.tok->text || !*ex.tok->text) && !ex.tok->pos) continue;
            t->exceptions = (ll_exception *)ll_arena_grow(
                ctx->arena, t->exceptions, t->n_exceptions * sizeof(ll_exception),
                (t->n_exceptions + 1) * sizeof(ll_exception));
            t->exceptions[t->n_exceptions++] = ex;
        } else if (ll_xml_is(ch, "match")) {
            ll_match_ref *ref = NULL;
            if (ll_parse_match_ref(ctx, ch, &ref) != 0) return -1;
            t->ref_no = ref->no;
            t->ref_match = ref;
        }
    }
    int repetitions = orig_min < 1 ? 1 : orig_min;
    t->min_occ = (orig_min == 0) ? 0 : 1;
    ll_pattern_token **arr = (ll_pattern_token **)ll_arena_alloc(ctx->arena, repetitions * sizeof(ll_pattern_token *));
    if (!arr) return -1;
    for (int i = 0; i < repetitions; i++) {
        ll_pattern_token *c = ll_clone_pattern_token(ctx->arena, t);
        c->copies_ahead = repetitions - i - 1;
        arr[i] = c;
    }
    *out_tokens = arr;
    *out_n = (size_t)repetitions;
    return 0;
}

typedef struct {
    ll_pattern_token **toks;
    size_t n, cap;
} tokseq;

typedef struct {
    tokseq *items;
    size_t n, cap;
} tokseq_vec;

/* Dynamic tokseq_vec helpers use the parse arena; growth copies into new arena memory. */
static int seqvec_reserve(ll_parse_ctx *ctx, tokseq_vec *v, size_t need) {
    if (need <= v->cap) return 0;
    size_t nc = v->cap ? v->cap * 2 : 4;
    while (nc < need) nc *= 2;
    v->items = (tokseq *)ll_arena_grow(ctx->arena, v->items, v->n * sizeof(tokseq), nc * sizeof(tokseq));
    if (!v->items) return -1;
    v->cap = nc;
    return 0;
}

static int seq_append(ll_parse_ctx *ctx, tokseq *s, ll_pattern_token **toks, size_t n) {
    if (n == 0) return 0;
    size_t need = s->n + n;
    if (need > s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 8;
        while (nc < need) nc *= 2;
        s->toks = (ll_pattern_token **)ll_arena_grow(ctx->arena, s->toks, s->n * sizeof(ll_pattern_token *),
                                                     nc * sizeof(ll_pattern_token *));
        if (!s->toks) return -1;
        s->cap = nc;
    }
    memcpy(s->toks + s->n, toks, n * sizeof(ll_pattern_token *));
    s->n += n;
    return 0;
}

typedef struct {
    int case_sensitive;
    int marker;
    ll_unify_block *unify;
    int unify_neutral;
} pat_ctx;

static void apply_ctx(ll_arena *arena, ll_pattern_token **toks, size_t n, const pat_ctx *pc) {
    for (size_t i = 0; i < n; i++) {
        ll_pattern_token *t = toks[i];
        if (pc->marker) t->inside_marker = 1;
        if (pc->unify && !pc->unify_neutral) {
            t->unify = pc->unify;
            t->unify_neutral = 0;
        } else if (pc->unify_neutral) {
            t->unify = NULL;
            t->unify_neutral = 1;
        }
        (void)arena;
    }
}

static ll_phrase *find_phrase(ll_parse_ctx *ctx, const char *id) {
    if (!ctx->phrases) return NULL;
    for (size_t i = 0; i < ctx->phrases->n; i++) {
        if (strcmp(ctx->phrases->items[i].id, id) == 0) return &ctx->phrases->items[i];
    }
    return NULL;
}

static int process_children(ll_parse_ctx *ctx, xmlNodePtr first_child, const pat_ctx *pc, tokseq_vec *cur);

static int clone_tokens_for_seq(ll_parse_ctx *ctx, ll_pattern_token *const *src, size_t n,
                                ll_pattern_token ***out) {
    ll_pattern_token **arr = (ll_pattern_token **)ll_arena_alloc(ctx->arena, n * sizeof(ll_pattern_token *));
    if (!arr) return -1;
    for (size_t i = 0; i < n; i++) arr[i] = ll_clone_pattern_token(ctx->arena, src[i]);
    *out = arr;
    return 0;
}

static int process_children(ll_parse_ctx *ctx, xmlNodePtr first_child, const pat_ctx *pc, tokseq_vec *cur) {
    for (xmlNodePtr ch = first_child; ch; ch = ch->next) {
        if (ch->type != XML_ELEMENT_NODE) continue;
        const char *name = (const char *)ch->name;
        if (strcmp(name, "token") == 0) {
            ll_pattern_token **toks = NULL;
            size_t n = 0;
            if (ll_parse_token_node(ctx, ch, pc->case_sensitive, &toks, &n) != 0) return -1;
            apply_ctx(ctx->arena, toks, n, pc);
            for (size_t i = 0; i < cur->n; i++) {
                if (seq_append(ctx, &cur->items[i], toks, n) != 0) return -1;
            }
        } else if (strcmp(name, "and") == 0) {
            ll_pattern_token **parts = NULL;
            size_t nparts = 0, cap = 0;
            for (xmlNodePtr sub = ch->children; sub; sub = sub->next) {
                if (!ll_xml_is(sub, "token")) continue;
                ll_pattern_token **ts = NULL;
                size_t n = 0;
                if (ll_parse_token_node(ctx, sub, pc->case_sensitive, &ts, &n) != 0) return -1;
                if (n == 0) continue;
                if (nparts == cap) {
                    cap = cap ? cap * 2 : 4;
                    parts = (ll_pattern_token **)ll_arena_grow(ctx->arena, parts, nparts * sizeof(ll_pattern_token *),
                                                               cap * sizeof(ll_pattern_token *));
                }
                parts[nparts++] = ts[0];
            }
            if (nparts == 0) continue;
            ll_pattern_token *base = parts[0];
            if (nparts > 1) {
                base->and_group = (ll_pattern_token **)ll_arena_alloc(ctx->arena, (nparts - 1) * sizeof(ll_pattern_token *));
                for (size_t i = 1; i < nparts; i++) base->and_group[i - 1] = parts[i];
                base->n_and_group = nparts - 1;
            }
            ll_pattern_token *one[1] = {base};
            apply_ctx(ctx->arena, one, 1, pc);
            for (size_t i = 0; i < cur->n; i++) {
                if (seq_append(ctx, &cur->items[i], one, 1) != 0) return -1;
            }
        } else if (strcmp(name, "or") == 0) {
            tokseq_vec next = {0};
            for (xmlNodePtr alt = ch->children; alt; alt = alt->next) {
                if (!ll_xml_is(alt, "token")) continue;
                ll_pattern_token **toks = NULL;
                size_t n = 0;
                if (ll_parse_token_node(ctx, alt, pc->case_sensitive, &toks, &n) != 0) return -1;
                apply_ctx(ctx->arena, toks, n, pc);
                for (size_t i = 0; i < cur->n; i++) {
                    if (seqvec_reserve(ctx, &next, next.n + 1) != 0) return -1;
                    tokseq ns = {0};
                    if (seq_append(ctx, &ns, cur->items[i].toks, cur->items[i].n) != 0) return -1;
                    if (seq_append(ctx, &ns, toks, n) != 0) return -1;
                    next.items[next.n++] = ns;
                }
            }
            if (next.n == 0) {
                ll_set_error(ctx->err, ctx->errsz, "empty <or> group");
                ctx->failed = 1;
                return -1;
            }
            *cur = next;
        } else if (strcmp(name, "marker") == 0) {
            pat_ctx sub = *pc;
            sub.marker = 1;
            if (process_children(ctx, ch->children, &sub, cur) != 0) return -1;
        } else if (strcmp(name, "unify") == 0) {
            ll_unify_block *blk = (ll_unify_block *)ll_arena_alloc(ctx->arena, sizeof(ll_unify_block));
            if (!blk) return -1;
            blk->negated = ll_xml_attr_is(ch, "negate", "yes");
            size_t capf = 0;
            for (xmlNodePtr f = ch->children; f; f = f->next) {
                if (!ll_xml_is(f, "feature")) continue;
                char *id = arena_attr(ctx, f, "id");
                if (!id || !*id) continue;
                if (blk->n_features == capf) {
                    capf = capf ? capf * 2 : 4;
                    blk->features = (char **)ll_arena_grow(ctx->arena, blk->features,
                                                           blk->n_features * sizeof(char *),
                                                           capf * sizeof(char *));
                }
                blk->features[blk->n_features++] = id;
            }
            pat_ctx sub = *pc;
            sub.unify = blk;
            sub.unify_neutral = 0;
            if (process_children(ctx, ch->children, &sub, cur) != 0) return -1;
        } else if (strcmp(name, "unify-ignore") == 0) {
            pat_ctx sub = *pc;
            sub.unify_neutral = 1;
            if (process_children(ctx, ch->children, &sub, cur) != 0) return -1;
        } else if (strcmp(name, "phraseref") == 0) {
            char *id = arena_attr(ctx, ch, "idref");
            ll_phrase *ph = id ? find_phrase(ctx, id) : NULL;
            if (!ph) {
                ll_set_error(ctx->err, ctx->errsz, "unknown phraseref \"%s\"", id ? id : "");
                ctx->failed = 1;
                return -1;
            }
            tokseq_vec next = {0};
            for (size_t a = 0; a < ph->n_alts; a++) {
                ll_pattern *altp = ph->alts[a];
                ll_pattern_token **cloned = NULL;
                if (clone_tokens_for_seq(ctx, altp->tokens, altp->n_tokens, &cloned) != 0) return -1;
                apply_ctx(ctx->arena, cloned, altp->n_tokens, pc);
                for (size_t i = 0; i < cur->n; i++) {
                    if (seqvec_reserve(ctx, &next, next.n + 1) != 0) return -1;
                    tokseq ns = {0};
                    if (seq_append(ctx, &ns, cur->items[i].toks, cur->items[i].n) != 0) return -1;
                    if (seq_append(ctx, &ns, cloned, altp->n_tokens) != 0) return -1;
                    next.items[next.n++] = ns;
                }
            }
            if (next.n == 0) {
                ll_set_error(ctx->err, ctx->errsz, "empty phrase \"%s\"", id ? id : "");
                ctx->failed = 1;
                return -1;
            }
            *cur = next;
        } else {
            /* feature, example, filter, includephrases, ... are not pattern tokens */
        }
    }
    return 0;
}

int ll_parse_pattern_node(ll_parse_ctx *ctx, xmlNodePtr node, int case_sensitive,
                          ll_pattern ***out_patterns, size_t *out_n) {
    *out_patterns = NULL;
    *out_n = 0;
    tokseq_vec cur = {0};
    if (seqvec_reserve(ctx, &cur, 1) != 0) return -1;
    cur.n = 1;
    cur.items[0].toks = NULL;
    cur.items[0].n = 0;
    cur.items[0].cap = 0;
    pat_ctx pc = {.case_sensitive = case_sensitive, .marker = 0, .unify = NULL, .unify_neutral = 0};
    if (process_children(ctx, node->children, &pc, &cur) != 0) return -1;
    ll_pattern **pats = (ll_pattern **)ll_arena_alloc(ctx->arena, (cur.n ? cur.n : 1) * sizeof(ll_pattern *));
    size_t np = 0;
    for (size_t i = 0; i < cur.n; i++) {
        if (cur.items[i].n == 0) continue;
        ll_pattern *p = (ll_pattern *)ll_arena_alloc(ctx->arena, sizeof(ll_pattern));
        p->tokens = (ll_pattern_token **)ll_arena_alloc(ctx->arena, cur.items[i].n * sizeof(ll_pattern_token *));
        memcpy(p->tokens, cur.items[i].toks, cur.items[i].n * sizeof(ll_pattern_token *));
        p->n_tokens = cur.items[i].n;
        p->case_sensitive = case_sensitive;
        pats[np++] = p;
    }
    *out_patterns = pats;
    *out_n = np;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Phrases                                                            */
/* ------------------------------------------------------------------ */

typedef struct {
    char *id;
    xmlNodePtr node;
} raw_phrase;

static ll_phrase *phrase_map_find(ll_phrase_map *m, const char *id) {
    for (size_t i = 0; i < m->n; i++)
        if (strcmp(m->items[i].id, id) == 0) return &m->items[i];
    return NULL;
}

static int resolve_phrase(ll_parse_ctx *ctx, raw_phrase *raws, size_t n_raw, const char *id,
                          int depth) {
    if (depth > 20) return -1;
    if (phrase_map_find(ctx->phrases, id)) return 0;
    xmlNodePtr pn = NULL;
    for (size_t i = 0; i < n_raw; i++) {
        if (strcmp(raws[i].id, id) == 0) {
            pn = raws[i].node;
            break;
        }
    }
    if (!pn) return -1;
    xmlNodePtr inc = ll_xml_child(pn, "includephrases");
    if (inc) {
        /* Resolve referenced phrases first so growing the phrase array cannot invalidate ph. */
        for (xmlNodePtr ref = inc->children; ref; ref = ref->next) {
            if (!ll_xml_is(ref, "phraseref")) continue;
            char *refid = arena_attr(ctx, ref, "idref");
            if (!refid) continue;
            if (resolve_phrase(ctx, raws, n_raw, refid, depth + 1) != 0) return -1;
        }
        if (ctx->phrases->n == ctx->phrases->cap) {
            size_t nc = ctx->phrases->cap ? ctx->phrases->cap * 2 : 8;
            ctx->phrases->items = (ll_phrase *)ll_arena_grow(ctx->arena, ctx->phrases->items,
                                                             ctx->phrases->n * sizeof(ll_phrase),
                                                             nc * sizeof(ll_phrase));
            ctx->phrases->cap = nc;
        }
        ll_phrase *ph = &ctx->phrases->items[ctx->phrases->n++];
        memset(ph, 0, sizeof(*ph));
        ph->id = ll_arena_strdup(ctx->arena, id);
        size_t cap = 0;
        for (xmlNodePtr ref = inc->children; ref; ref = ref->next) {
            if (!ll_xml_is(ref, "phraseref")) continue;
            char *refid = arena_attr(ctx, ref, "idref");
            if (!refid) continue;
            ll_phrase *sub = phrase_map_find(ctx->phrases, refid);
            if (!sub) return -1;
            for (size_t a = 0; a < sub->n_alts; a++) {
                if (ph->n_alts == cap) {
                    cap = cap ? cap * 2 : 4;
                    ph->alts = (ll_pattern **)ll_arena_grow(ctx->arena, ph->alts,
                                                            ph->n_alts * sizeof(ll_pattern *),
                                                            cap * sizeof(ll_pattern *));
                }
                ph->alts[ph->n_alts++] = sub->alts[a];
            }
        }
        return 0;
    }
    ll_pattern **alts = NULL;
    size_t na = 0;
    if (ll_parse_pattern_node(ctx, pn, 0, &alts, &na) != 0) return -1;
    if (ctx->phrases->n == ctx->phrases->cap) {
        size_t nc = ctx->phrases->cap ? ctx->phrases->cap * 2 : 8;
        ctx->phrases->items = (ll_phrase *)ll_arena_grow(ctx->arena, ctx->phrases->items,
                                                         ctx->phrases->n * sizeof(ll_phrase),
                                                         nc * sizeof(ll_phrase));
        ctx->phrases->cap = nc;
    }
    ll_phrase *ph = &ctx->phrases->items[ctx->phrases->n++];
    memset(ph, 0, sizeof(*ph));
    ph->id = ll_arena_strdup(ctx->arena, id);
    ph->alts = alts;
    ph->n_alts = na;
    return 0;
}

int ll_parse_phrases(ll_parse_ctx *ctx, xmlNodePtr phrases_node, ll_phrase_map *out) {
    memset(out, 0, sizeof(*out));
    if (!phrases_node) return 0;
    ctx->phrases = out;
    raw_phrase *raws = NULL;
    size_t n_raw = 0, cap = 0;
    for (xmlNodePtr p = phrases_node->children; p; p = p->next) {
        if (!ll_xml_is(p, "phrase")) continue;
        char *id = arena_attr(ctx, p, "id");
        if (!id) continue;
        if (n_raw == cap) {
            cap = cap ? cap * 2 : 8;
            raws = (raw_phrase *)realloc(raws, cap * sizeof(raw_phrase));
        }
        raws[n_raw].id = id;
        raws[n_raw].node = p;
        n_raw++;
    }
    int rc = 0;
    for (size_t i = 0; i < n_raw; i++) {
        if (resolve_phrase(ctx, raws, n_raw, raws[i].id, 0) != 0) {
            rc = -1;
            break;
        }
    }
    free(raws);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Unification definitions                                            */
/* ------------------------------------------------------------------ */

static ll_feature_def *unifier_feature(ll_unifier_config *u, const char *name) {
    for (size_t i = 0; i < u->n_features; i++)
        if (strcmp(u->features[i].name, name) == 0) return &u->features[i];
    return NULL;
}

int ll_parse_unifier_config(ll_parse_ctx *ctx, xmlNodePtr root, ll_unifier_config *out) {
    memset(out, 0, sizeof(*out));
    for (xmlNodePtr un = root->children; un; un = un->next) {
        if (!ll_xml_is(un, "unification")) continue;
        char *feat = arena_attr(ctx, un, "feature");
        if (!feat || !*feat) continue;
        ll_feature_def *fd = unifier_feature(out, feat);
        if (!fd) {
            if (out->n_features == out->cap_features) {
                size_t nc = out->cap_features ? out->cap_features * 2 : 8;
                out->features = (ll_feature_def *)ll_arena_grow(ctx->arena, out->features,
                                                                out->n_features * sizeof(ll_feature_def),
                                                                nc * sizeof(ll_feature_def));
                out->cap_features = nc;
            }
            fd = &out->features[out->n_features++];
            memset(fd, 0, sizeof(*fd));
            fd->name = feat;
        }
        for (xmlNodePtr eq = un->children; eq; eq = eq->next) {
            if (!ll_xml_is(eq, "equivalence")) continue;
            char *type = arena_attr(ctx, eq, "type");
            if (!type || !*type) continue;
            xmlNodePtr tn = ll_xml_child(eq, "token");
            if (!tn) continue;
            ll_pattern_token **ts = NULL;
            size_t nt = 0;
            if (ll_parse_token_node(ctx, tn, 1, &ts, &nt) != 0) return -1;
            if (nt == 0) continue;
            if (fd->n_eqs == fd->cap_eqs) {
                size_t nc = fd->cap_eqs ? fd->cap_eqs * 2 : 4;
                fd->eqs = (ll_equivalence *)ll_arena_grow(ctx->arena, fd->eqs,
                                                          fd->n_eqs * sizeof(ll_equivalence),
                                                          nc * sizeof(ll_equivalence));
                fd->cap_eqs = nc;
            }
            fd->eqs[fd->n_eqs].type = type;
            fd->eqs[fd->n_eqs].tok = ts[0];
            fd->n_eqs++;
        }
    }
    return 0;
}

#endif
