#include "core/internal.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

/* Candidate prefilter for ll_check(): rules whose first pattern token is a
 * mandatory literal text or exact POS tag are indexed by that key. Rules with
 * optional/dynamic/regex/negated first tokens or raw_pos/regexp rules are
 * always candidates. */

typedef struct {
    uint32_t *items;
    size_t n, cap;
} ri_list;

typedef struct {
    const ll_regex *re;
    ri_list rules;
} ri_pos_regex_group;

typedef struct ll_rule_index {
    ll_strmap text; /* key: casefolded literal text -> ri_list* */
    ll_strmap pos;  /* key: exact POS tag -> ri_list* */
    ll_strmap pos_regex; /* key: POS regex text -> ri_pos_regex_group* */
    uint32_t *always;
    size_t n_always, cap_always;
    uint8_t *rule_always;
    size_t n_rules;
} ll_rule_index;

static void ri_list_free(void *p) {
    ri_list *l = (ri_list *)p;
    if (!l) return;
    free(l->items);
    free(l);
}

static int ri_list_add(ri_list *l, uint32_t idx) {
    if (l->n == l->cap) {
        size_t nc = l->cap ? l->cap * 2 : 4;
        uint32_t *ni = (uint32_t *)realloc(l->items, nc * sizeof(uint32_t));
        if (!ni) return -1;
        l->items = ni;
        l->cap = nc;
    }
    l->items[l->n++] = idx;
    return 0;
}

static int ri_map_add(ll_strmap *map, const char *key, uint32_t idx) {
    ri_list *l = (ri_list *)ll_strmap_get(map, key);
    if (!l) {
        l = (ri_list *)calloc(1, sizeof(*l));
        if (!l) return -1;
        if (ll_strmap_put(map, key, l, ri_list_free) != 0) {
            ri_list_free(l);
            return -1;
        }
    }
    return ri_list_add(l, idx);
}

static int ri_add_always(ll_rule_index *idx, uint32_t rule_idx) {
    if (idx->n_always == idx->cap_always) {
        size_t nc = idx->cap_always ? idx->cap_always * 2 : 64;
        uint32_t *ni = (uint32_t *)realloc(idx->always, nc * sizeof(uint32_t));
        if (!ni) return -1;
        idx->always = ni;
        idx->cap_always = nc;
    }
    idx->always[idx->n_always++] = rule_idx;
    return 0;
}

static void ri_pos_regex_group_free(void *p) {
    ri_pos_regex_group *g = (ri_pos_regex_group *)p;
    if (!g) return;
    free(g->rules.items);
    free(g);
}

static int ri_pos_regex_add(ll_rule_index *idx, const ll_pos_token *pos, uint32_t rule_idx) {
    ri_pos_regex_group *g = (ri_pos_regex_group *)ll_strmap_get(&idx->pos_regex, pos->tag);
    if (!g) {
        g = (ri_pos_regex_group *)calloc(1, sizeof(*g));
        if (!g) return -1;
        g->re = pos->re;
        if (ll_strmap_put(&idx->pos_regex, pos->tag, g, ri_pos_regex_group_free) != 0) {
            ri_pos_regex_group_free(g);
            return -1;
        }
    }
    return ri_list_add(&g->rules, rule_idx);
}

int ll_rule_index_build(ll_language *lang) {
    if (!lang) return -1;
    if (lang->rule_index) return 0;
    ll_rule_index *idx = (ll_rule_index *)calloc(1, sizeof(*idx));
    if (!idx) return -1;
    ll_strmap_init(&idx->text);
    ll_strmap_init(&idx->pos);
    ll_strmap_init(&idx->pos_regex);
    size_t nr = lang->grammar.n_rules;
    idx->n_rules = nr;
    if (nr > 0) {
        idx->rule_always = (uint8_t *)calloc(nr, 1);
        if (!idx->rule_always) goto oom;
    }
    for (size_t ri = 0; ri < nr; ri++) {
        ll_rule *r = &lang->grammar.rules[ri];
        if (r->unsupported && *r->unsupported) continue;
        if (r->is_regexp_rule || r->raw_pos || r->n_patterns == 0) {
            if (ri_add_always(idx, (uint32_t)ri) != 0) goto oom;
            continue;
        }
        int always = 0;
        for (size_t pi = 0; pi < r->n_patterns && !always; pi++) {
            ll_pattern *p = r->patterns[pi];
            if (!p || p->n_tokens == 0) {
                always = 1;
                break;
            }
            const ll_pattern_token *t = p->tokens[0];
            if (!t || t->ref_no >= 0 || t->ref_match || t->min_occ == 0 || t->negation) {
                always = 1;
                break;
            }
            int text_lit = t->text && *t->text && !t->is_regexp && !strchr(t->text, '\x01');
            int pos_exact = t->pos && t->pos->tag && *t->pos->tag && !t->pos->is_regexp &&
                            !t->pos->unknown && !t->pos->negation;
            if (text_lit) {
                char *fold = ll_utf8_casefold(t->text);
                if (!fold) {
                    always = 1;
                    break;
                }
                int rc = ri_map_add(&idx->text, fold, (uint32_t)ri);
                free(fold);
                if (rc != 0) goto oom;
            } else if (t->is_regexp && t->text_re) {
                char **lits = NULL;
                size_t nlits = 0;
                if (ll_regex_literal_alternatives(t->text_re, &lits, &nlits) != 0 || nlits == 0) {
                    ll_regex_literal_alternatives_free(lits, nlits);
                    always = 1;
                    break;
                }
                int empty_lit = 0;
                for (size_t li = 0; li < nlits; li++) {
                    if (!lits[li] || !*lits[li]) {
                        empty_lit = 1;
                        break;
                    }
                    char *fold = ll_utf8_casefold(lits[li]);
                    if (!fold) {
                        empty_lit = 1;
                        break;
                    }
                    int rc = ri_map_add(&idx->text, fold, (uint32_t)ri);
                    free(fold);
                    if (rc != 0) {
                        ll_regex_literal_alternatives_free(lits, nlits);
                        goto oom;
                    }
                }
                ll_regex_literal_alternatives_free(lits, nlits);
                if (empty_lit) {
                    always = 1;
                    break;
                }
            } else if (pos_exact) {
                if (ri_map_add(&idx->pos, t->pos->tag, (uint32_t)ri) != 0) goto oom;
            } else if (t->pos && t->pos->tag && *t->pos->tag && t->pos->is_regexp &&
                       !t->pos->unknown && !t->pos->negation) {
                if (ri_pos_regex_add(idx, t->pos, (uint32_t)ri) != 0) goto oom;
            } else {
                always = 1;
                break;
            }
        }
        if (always) {
            idx->rule_always[ri] = 1;
            if (ri_add_always(idx, (uint32_t)ri) != 0) goto oom;
        }
    }
    lang->rule_index = idx;
    return 0;
oom:
    ll_strmap_free(&idx->text, ri_list_free);
    ll_strmap_free(&idx->pos, ri_list_free);
    ll_strmap_free(&idx->pos_regex, ri_pos_regex_group_free);
    free(idx->always);
    free(idx->rule_always);
    free(idx);
    return -1;
}

void ll_rule_index_free(ll_language *lang) {
    if (!lang || !lang->rule_index) return;
    ll_rule_index *idx = (ll_rule_index *)lang->rule_index;
    ll_strmap_free(&idx->text, ri_list_free);
    ll_strmap_free(&idx->pos, ri_list_free);
    ll_strmap_free(&idx->pos_regex, ri_pos_regex_group_free);
    free(idx->always);
    free(idx->rule_always);
    free(idx);
    lang->rule_index = NULL;
}

static void ri_hit_rule(uint32_t rule_idx, uint8_t *run, uint64_t *masks,
                        size_t mask_words, size_t token_idx) {
    run[rule_idx] = 1;
    if (masks && mask_words > 0)
        masks[(size_t)rule_idx * mask_words + (token_idx >> 6)] |=
            (uint64_t)1u << (token_idx & 63);
}

static void ri_mark_list(const ll_strmap *map, const char *key, uint8_t *run,
                         uint64_t *masks, size_t mask_words, size_t token_idx) {
    if (!key || !*key) return;
    ri_list *l = (ri_list *)ll_strmap_get(map, key);
    if (!l) return;
    for (size_t i = 0; i < l->n; i++)
        ri_hit_rule(l->items[i], run, masks, mask_words, token_idx);
}

static void ri_mark_text(const ll_rule_index *idx, const char *text, uint8_t *run,
                         uint64_t *masks, size_t mask_words, size_t token_idx) {
    if (!text || !*text) return;
    char *fold = ll_utf8_casefold(text);
    if (!fold) return;
    ri_mark_list(&idx->text, fold, run, masks, mask_words, token_idx);
    free(fold);
}

typedef struct {
    const char *pos;
    uint32_t *rules;
    size_t n, cap;
} ri_pos_cache_entry;

static int ri_cache_add_rule(ri_pos_cache_entry *e, uint32_t rule_idx) {
    if (e->n == e->cap) {
        size_t nc = e->cap ? e->cap * 2 : 8;
        uint32_t *ni = (uint32_t *)realloc(e->rules, nc * sizeof(uint32_t));
        if (!ni) return -1;
        e->rules = ni;
        e->cap = nc;
    }
    e->rules[e->n++] = rule_idx;
    return 0;
}

static void ri_mark_all_pos_regex(const ll_rule_index *idx, uint8_t *run, uint64_t *masks,
                                  size_t mask_words) {
    for (size_t i = 0; i < idx->pos_regex.cap; i++) {
        if (!idx->pos_regex.entries[i].used) continue;
        ri_pos_regex_group *g = (ri_pos_regex_group *)idx->pos_regex.entries[i].value;
        if (!g) continue;
        for (size_t k = 0; k < g->rules.n; k++) {
            uint32_t ri = g->rules.items[k];
            run[ri] = 1;
            if (masks && mask_words > 0) {
                for (size_t w = 0; w < mask_words; w++)
                    masks[(size_t)ri * mask_words + w] = ~(uint64_t)0;
            }
        }
    }
}

static void ri_mark_sentence(const ll_language *lang, const ll_sentence *s, uint8_t *run,
                             uint64_t *masks, size_t mask_words) {
    if (!lang || !run) return;
    size_t nr = lang->grammar.n_rules;
    const ll_rule_index *idx = (const ll_rule_index *)lang->rule_index;
    if (!idx) {
        if (nr > 0) memset(run, 1, nr);
        if (masks && mask_words > 0 && nr > 0) {
            for (size_t ri = 0; ri < nr; ri++) {
                for (size_t w = 0; w < mask_words; w++)
                    masks[ri * mask_words + w] = ~(uint64_t)0;
            }
        }
        return;
    }
    for (size_t i = 0; i < idx->n_always; i++) {
        uint32_t ri = idx->always[i];
        run[ri] = 1;
        if (masks && mask_words > 0) {
            for (size_t w = 0; w < mask_words; w++)
                masks[(size_t)ri * mask_words + w] = ~(uint64_t)0;
        }
    }
    if (!s) return;
    ri_pos_cache_entry *cache = NULL;
    size_t n_cache = 0, cap_cache = 0;
    int pos_regex_fallback = 0;
    for (size_t ti = 0; ti < s->n_tokens; ti++) {
        const ll_token *tok = &s->tokens[ti];
        if (tok->text && *tok->text)
            ri_mark_text(idx, tok->text, run, masks, mask_words, ti);
        for (size_t ri = 0; ri < tok->n_readings; ri++) {
            const ll_reading *rd = &tok->readings[ri];
            if (rd->token && *rd->token &&
                (!tok->text || strcmp(rd->token, tok->text) != 0))
                ri_mark_text(idx, rd->token, run, masks, mask_words, ti);
            if (rd->lemma && *rd->lemma &&
                (!rd->token || strcmp(rd->lemma, rd->token) != 0))
                ri_mark_text(idx, rd->lemma, run, masks, mask_words, ti);
            if (rd->pos && *rd->pos) {
                ri_mark_list(&idx->pos, rd->pos, run, masks, mask_words, ti);
                if (idx->pos_regex.n > 0) {
                    if (pos_regex_fallback) {
                        ri_mark_all_pos_regex(idx, run, masks, mask_words);
                    } else {
                        ri_pos_cache_entry *e = NULL;
                        for (size_t ci = 0; ci < n_cache; ci++) {
                            if (strcmp(cache[ci].pos, rd->pos) == 0) {
                                e = &cache[ci];
                                break;
                            }
                        }
                        if (!e) {
                            if (n_cache == cap_cache) {
                                size_t nc = cap_cache ? cap_cache * 2 : 8;
                                ri_pos_cache_entry *ne = (ri_pos_cache_entry *)realloc(
                                    cache, nc * sizeof(ri_pos_cache_entry));
                                if (!ne) {
                                    pos_regex_fallback = 1;
                                    ri_mark_all_pos_regex(idx, run, masks, mask_words);
                                } else {
                                    cache = ne;
                                    cap_cache = nc;
                                }
                            }
                            if (!pos_regex_fallback) {
                                e = &cache[n_cache];
                                memset(e, 0, sizeof(*e));
                                e->pos = rd->pos;
                                for (size_t gi = 0; gi < idx->pos_regex.cap; gi++) {
                                    if (!idx->pos_regex.entries[gi].used) continue;
                                    ri_pos_regex_group *g = (ri_pos_regex_group *)
                                        idx->pos_regex.entries[gi].value;
                                    if (!g || !g->re || !ll_regex_match(g->re, rd->pos))
                                        continue;
                                    for (size_t k = 0; k < g->rules.n; k++) {
                                        if (ri_cache_add_rule(e, g->rules.items[k]) != 0) {
                                            pos_regex_fallback = 1;
                                            break;
                                        }
                                    }
                                    if (pos_regex_fallback) break;
                                }
                                if (pos_regex_fallback) {
                                    free(e->rules);
                                    memset(e, 0, sizeof(*e));
                                    ri_mark_all_pos_regex(idx, run, masks, mask_words);
                                } else {
                                    n_cache++;
                                }
                            }
                        }
                        if (!pos_regex_fallback && e) {
                            for (size_t k = 0; k < e->n; k++)
                                ri_hit_rule(e->rules[k], run, masks, mask_words, ti);
                        }
                    }
                }
            }
        }
    }
    for (size_t ci = 0; ci < n_cache; ci++) free(cache[ci].rules);
    free(cache);
}

void ll_rule_index_mark(const ll_language *lang, const ll_sentence *s, uint8_t *run) {
    ri_mark_sentence(lang, s, run, NULL, 0);
}

void ll_rule_index_mark_masks(const ll_language *lang, const ll_sentence *s, uint8_t *run,
                              uint64_t *masks, size_t mask_words) {
    ri_mark_sentence(lang, s, run, masks, mask_words);
}

int ll_rule_index_rule_always(const ll_language *lang, size_t rule_idx) {
    if (!lang) return 1;
    const ll_rule_index *idx = (const ll_rule_index *)lang->rule_index;
    if (!idx || !idx->rule_always || rule_idx >= idx->n_rules) return 1;
    return idx->rule_always[rule_idx] != 0;
}
