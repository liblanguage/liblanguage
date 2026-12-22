#include "core/internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Port of LanguageTool's Unifier as driven by
 * AbstractPatternRulePerformer.testUnification(). Features are independent of
 * each other: once a number, a case and a gender are shared by some readings,
 * every combination of them is kept. */

#define MAX_FEATURES 8

typedef struct {
    int seq;     /* position in the unified sequence */
    int token, reading;
    int neutral; /* <unify-ignore> */
    int first;   /* reading of the token that the others are compared with */
    unsigned has;                /* features with a set */
    uint32_t sets[MAX_FEATURES]; /* equivalences per feature */
} entry;

typedef struct {
    const ll_unifier_config *u;
    const ll_feature_def *features[MAX_FEATURES];
    int n_features;
    entry *items;
    size_t n, cap;
    int n_seq, counter, n_first;
    int in_unification, matched;
    unsigned kept_has;
    uint32_t kept[MAX_FEATURES];
} unifier;

static void reset(unifier *x) {
    x->n = 0;
    x->n_seq = x->n_first = 0;
    x->counter = 1;
    x->in_unification = x->matched = 0;
    x->kept_has = 0;
    memset(x->kept, 0, sizeof(x->kept));
}

static int push(unifier *x, const entry *e) {
    if (x->n == x->cap) {
        size_t cap = x->cap ? x->cap * 2 : 64;
        entry *p = (entry *)realloc(x->items, cap * sizeof(*p));
        if (!p) return -1;
        x->items = p;
        x->cap = cap;
    }
    x->items[x->n++] = *e;
    return 0;
}

/* Returns 0 if the block uses a feature that is not declared. */
static int set_block(unifier *x, const ll_unify_block *blk) {
    x->n_features = 0;
    for (size_t i = 0; i < blk->n_features && x->n_features < MAX_FEATURES; i++) {
        const ll_feature_def *found = NULL;
        for (size_t k = 0; k < x->u->n_features && !found; k++)
            if (strcmp(x->u->features[k].name, blk->features[i]) == 0) found = &x->u->features[k];
        if (!found) return 0;
        x->features[x->n_features++] = found;
    }
    return 1;
}

static uint32_t equivalences(const ll_feature_def *f, const ll_reading *r) {
    uint32_t set = 0;
    for (size_t e = 0; e < f->n_eqs && e < 32; e++)
        if (ll_pattern_token_matches(f->eqs[e].tok, r, 0, 0)) set |= 1u << e;
    return set;
}

static void add_first(unifier *x, entry *e, const ll_reading *r) {
    for (int f = 0; f < x->n_features; f++) {
        e->sets[f] = equivalences(x->features[f], r);
        if (!e->sets[f]) return;
        e->has |= 1u << f;
    }
    /* As in Java, all but the first reading go to the start of the sequence,
     * even if a neutral element is there. */
    e->seq = x->n_first ? 0 : x->n_seq++;
    e->first = 1;
    x->n_first++;
    push(x, e);
}

static int add_next(unifier *x, entry *e, const ll_reading *r) {
    uint32_t mine[MAX_FEATURES];
    int any = 0;
    for (int f = 0; f < x->n_features; f++) mine[f] = equivalences(x->features[f], r);
    for (size_t i = 0; i < x->n; i++) {
        const entry *first = &x->items[i];
        if (!first->first) continue;
        int all = 1;
        for (int f = 0; f < x->n_features; f++) {
            uint32_t common = first->has >> f & 1 ? first->sets[f] & mine[f] : 0;
            if (!common) {
                all = 0;
                continue;
            }
            /* also when another feature does not agree */
            x->kept_has |= 1u << f;
            x->kept[f] |= common;
            e->has |= 1u << f;
            e->sets[f] |= common;
        }
        any |= all;
    }
    if (!any || x->n_seq < x->counter) return 0;
    if (x->n_seq == x->counter) x->n_seq++;
    e->seq = x->counter;
    push(x, e);
    return 1;
}

static void next_token(unifier *x) {
    x->counter++;
    for (size_t i = 0; i < x->n; i++) {
        entry *e = &x->items[i];
        for (int f = 0; f < x->n_features; f++) {
            if (x->kept_has >> f & 1) e->sets[f] &= x->kept[f];
            else e->has &= ~(1u << f);
        }
    }
    x->kept_has = 0;
    memset(x->kept, 0, sizeof(x->kept));
}

static int is_kept(const unifier *x, const entry *e) {
    if (e->neutral) return 1;
    for (int f = 0; f < x->n_features; f++)
        if ((e->has >> f & 1) && !e->sets[f]) return 0;
    return 1;
}

static int all_unified(const unifier *x) {
    for (int s = 0; s < x->n_seq; s++) {
        int found = 0;
        for (size_t i = 0; i < x->n && !found; i++) found = x->items[i].seq == s && is_kept(x, &x->items[i]);
        if (!found) return 0;
    }
    return 1;
}

/* Unifier.isUnified() */
static int add_reading(unifier *x, int token, int reading, const ll_reading *r, int last) {
    entry e;
    memset(&e, 0, sizeof(e));
    e.token = token;
    e.reading = reading;
    if (!x->in_unification) {
        add_first(x, &e, r);
        if (last) x->in_unification = 1;
        return 1;
    }
    if (x->n_first) x->matched |= add_next(x, &e, r);
    int matched = x->matched;
    if (last) {
        next_token(x);
        x->matched = 0;
    }
    return matched && all_unified(x);
}

static void add_neutral(unifier *x, int token, const ll_token *tok) {
    for (size_t i = 0; i < tok->n_readings; i++) {
        entry e;
        memset(&e, 0, sizeof(e));
        e.seq = x->n_seq;
        e.neutral = 1;
        e.token = token;
        e.reading = (int)i;
        push(x, &e);
    }
    x->n_seq++;
    x->counter++;
}

static char *copy(ll_arena *a, const char *s) { return s ? ll_arena_strdup(a, s) : NULL; }

/* Unifier.getUnifiedTokens() */
static void store_result(const unifier *x, const ll_token *tokens, ll_arena *arena, ll_raw_match *m) {
    m->unified = NULL;
    m->n_unified = 0;
    if (!x->in_unification || x->n_seq == 0 || !all_unified(x)) return;
    ll_unified_token *u = (ll_unified_token *)ll_arena_calloc(arena, (size_t)x->n_seq * sizeof(*u));
    if (!u) return;
    for (int s = 0; s < x->n_seq; s++) {
        size_t n = 0;
        for (size_t i = 0; i < x->n; i++) n += x->items[i].seq == s;
        u[s].readings = (ll_reading *)ll_arena_calloc(arena, (n ? n : 1) * sizeof(ll_reading));
        if (!u[s].readings) return;
        for (size_t i = 0; i < x->n; i++) {
            const entry *e = &x->items[i];
            if (e->seq != s || !is_kept(x, e)) continue;
            const ll_reading *r = &tokens[e->token].readings[e->reading];
            u[s].readings[u[s].n++] =
                (ll_reading){.token = copy(arena, r->token), .lemma = copy(arena, r->lemma), .pos = copy(arena, r->pos)};
        }
    }
    m->unified = u;
    m->n_unified = x->n_seq;
}

int ll_unify(ll_pattern_token *const *pts, size_t n_pts, const ll_token *tokens, const ll_unify_log *log,
             const ll_unifier_config *u, ll_arena *arena, ll_raw_match *m) {
    if (!u) return 1;
    unifier x;
    memset(&x, 0, sizeof(x));
    x.u = u;
    reset(&x);
    int ok = 1;
    for (size_t k = 0; k < n_pts && ok; k++) {
        const ll_pattern_token *t = pts[k];
        if (!t->unify && !t->unify_neutral) continue;
        size_t last_set = log->n;
        for (size_t i = 0; i < log->n; i++)
            if (log->items[i].element == (int)k) last_set = i;
        if (last_set == log->n) continue;
        if (!t->unify_neutral && !set_block(&x, t->unify)) {
            ok = 0;
            break;
        }
        int last_element = k + 1 == n_pts || (!pts[k + 1]->unify_neutral && pts[k + 1]->unify != t->unify);
        for (size_t i = 0; i <= last_set && ok; i++) {
            if (log->items[i].element != (int)k) continue;
            int ti = log->items[i].token;
            const ll_token *tok = &tokens[ti];
            if (t->unify_neutral) {
                add_neutral(&x, ti, tok);
                continue;
            }
            int no_real = ll_token_no_real_pos(tok), last = -1, any = 0;
            for (size_t r = 0; r < tok->n_readings; r++)
                if (ll_pattern_token_matches(t, &tok->readings[r], tok->whitespace_before, no_real)) last = (int)r;
            if (last < 0) continue;
            for (int r = 0; r <= last; r++)
                if (r == last || ll_pattern_token_matches(t, &tok->readings[r], tok->whitespace_before, no_real))
                    any |= add_reading(&x, ti, r, &tok->readings[r], r == last);
            if (last_element && t->unify->negated && any) ok = 0;
            else if (last_element && i == last_set) {
                if (!any && !t->unify->negated) ok = 0;
                else if (m) store_result(&x, tokens, arena, m);
                reset(&x);
            }
        }
    }
    free(x.items);
    return ok;
}
