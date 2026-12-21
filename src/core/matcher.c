#include "core/internal.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int token_is_tagged(const ll_token *tok) {
    ll_token *m = (ll_token *)tok;
    if (m->has_tagged >= 0) return m->has_tagged;
    int res = 0;
    for (size_t i = 0; i < tok->n_readings; i++) {
        if (tok->readings[i].pos && tok->readings[i].pos[0]) {
            res = 1;
            break;
        }
    }
    m->has_tagged = res;
    return res;
}

static inline int text_equal_fold_ascii(const char *a, const char *b) {
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    while (*pa && *pb) {
        unsigned char ca = *pa, cb = *pb;
        if (ca >= 0x80 || cb >= 0x80) return ll_utf8_equal_fold(a, b);
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
        pa++;
        pb++;
    }
    return !*pa && !*pb;
}

static inline int pattern_token_text_matched(const ll_pattern_token *t, const ll_reading *r) {
    if (!t->text || !*t->text) return 0;
    const char *test = r->token ? r->token : "";
    if (t->inflected && r->lemma && *r->lemma) test = r->lemma;
    if (t->require_non_empty && !*test) return 0;
    if (t->is_regexp && t->text_re) return ll_regex_match(t->text_re, test);
    if (t->case_sensitive) return strcmp(test, t->text) == 0;
    return text_equal_fold_ascii(test, t->text);
}

static inline int pos_token_matched(const ll_pos_token *p, const ll_reading *r, int tok_no_real_pos) {
    if (!p || !p->tag || !*p->tag) return 1;
    if (p->unknown && tok_no_real_pos) return 1;
    if (!r->pos || !*r->pos) return 0;
    if (p->re) return ll_regex_match(p->re, r->pos);
    if (p->tag[0] != r->pos[0]) return 0;
    return strcmp(p->tag, r->pos) == 0;
}

int ll_pos_token_matches(const ll_pos_token *p, const ll_reading *r, int tok_no_real_pos) {
    return pos_token_matched(p, r, tok_no_real_pos);
}

static inline int pattern_token_is_matched(const ll_pattern_token *t, const ll_reading *r, int ws_before,
                                           int no_real_pos) {
    if (t->whitespace_before != -1) {
        if ((t->whitespace_before == 1) != (ws_before != 0)) return 0;
    }
    int pos_neg = t->pos && t->pos->negation;
    if (t->text && *t->text) {
        int text_ok = pattern_token_text_matched(t, r) != t->negation;
        int pos_ok = pos_token_matched(t->pos, r, no_real_pos) != pos_neg;
        return text_ok && pos_ok;
    }
    return !t->negation && (pos_token_matched(t->pos, r, no_real_pos) != pos_neg);
}

int ll_pattern_token_matches(const ll_pattern_token *t, const ll_reading *r, int ws_before,
                             int tok_no_real_pos) {
    return pattern_token_is_matched(t, r, ws_before, tok_no_real_pos);
}

static int is_exception_matched(const ll_pattern_token *t, const ll_reading *r, int ws, int no_real) {
    for (size_t i = 0; i < t->n_exceptions; i++) {
        const ll_exception *ex = &t->exceptions[i];
        if (!ex->scope_next && !ex->scope_prev &&
            pattern_token_is_matched(ex->tok, r, ws, no_real))
            return 1;
    }
    return 0;
}

static int is_matched_by_scope_next_exception(const ll_pattern_token *t, const ll_reading *r,
                                              int ws, int no_real) {
    for (size_t i = 0; i < t->n_exceptions; i++) {
        const ll_exception *ex = &t->exceptions[i];
        if (ex->scope_next && pattern_token_is_matched(ex->tok, r, ws, no_real)) return 1;
    }
    return 0;
}

static int has_previous_exception(const ll_pattern_token *t) {
    for (size_t i = 0; i < t->n_exceptions; i++)
        if (t->exceptions[i].scope_prev) return 1;
    return 0;
}

static int has_current_or_next_exceptions(const ll_pattern_token *t) {
    for (size_t i = 0; i < t->n_exceptions; i++)
        if (!t->exceptions[i].scope_prev) return 1;
    return 0;
}

static int is_matched_by_previous_exception(const ll_pattern_token *t, const ll_token *prev) {
    int prev_no_real = ll_token_no_real_pos(prev);
    for (size_t i = 0; i < t->n_exceptions; i++) {
        const ll_exception *ex = &t->exceptions[i];
        if (!ex->scope_prev) continue;
        for (size_t j = 0; j < prev->n_readings; j++) {
            if (pattern_token_is_matched(ex->tok, &prev->readings[j], prev->whitespace_before,
                                         prev_no_real))
                return 1;
        }
    }
    return 0;
}

static int chunk_matched(const ll_pattern_token *t, const ll_token *tok) {
    if (!t->chunk_tag || !*t->chunk_tag) return 1;
    int found = 0;
    for (size_t i = 0; i < tok->n_chunk_tags; i++) {
        if (t->chunk_regexp) {
            if (t->chunk_re) {
                if (ll_regex_match(t->chunk_re, tok->chunk_tags[i])) {
                    found = 1;
                    break;
                }
            } else {
                ll_regex_pool pool = {0};
                ll_regex *re = NULL;
                char err[128];
                if (ll_regex_compile(&pool, t->chunk_tag, 0, 1, &re, err, sizeof(err)) == 0 &&
                    ll_regex_match(re, tok->chunk_tags[i])) {
                    found = 1;
                }
                ll_regex_pool_free(&pool);
                if (found) break;
            }
        } else if (strcmp(t->chunk_tag, tok->chunk_tags[i]) == 0) {
            found = 1;
            break;
        }
    }
    if (t->chunk_negation) return !found;
    return found;
}

/* Same as test_all_readings but knows the token count (needed for the
 * prev_skip_next==0 next-token exception workaround). */
static int test_all_readings_n(ll_token *tokens, int n_tokens, const ll_pattern_token *matcher,
                               const ll_pattern_token *prev_element, int token_no, int first_match_token,
                               int prev_skip_next, int *prev_matched, const ll_match_opts *opts) {
    ll_token *tok = &tokens[token_no];
    if (opts->check_immunized && tok->immunized) return 0;
    int no_real = ll_token_no_real_pos(tok);
    size_t n_and = matcher->n_and_group;
    if (n_and == 0 && matcher->n_exceptions == 0 &&
        (!prev_element || prev_element->n_exceptions == 0) &&
        (!matcher->chunk_tag || !*matcher->chunk_tag)) {
        for (size_t i = 0; i < tok->n_readings; i++) {
            if (pattern_token_is_matched(matcher, &tok->readings[i], tok->whitespace_before, no_real))
                return 1;
        }
        return 0;
    }
    int any_matched = 0;
    unsigned char and_stack[17];
    unsigned char *and_checks = NULL;
    if (n_and > 0) {
        if (n_and + 1 <= sizeof(and_stack)) {
            memset(and_stack, 0, n_and + 1);
            and_checks = and_stack;
        } else {
            and_checks = (unsigned char *)calloc(n_and + 1, 1);
            if (!and_checks) return 0;
        }
    }
    int check_next_scope = (prev_skip_next == 0 && token_no <= n_tokens - 2 &&
                            tokens[token_no + 1].n_readings > 0);
    int next_scope_matched = 0;
    if (check_next_scope) {
        const ll_reading *nr = &tokens[token_no + 1].readings[0];
        int next_no_real = ll_token_no_real_pos(&tokens[token_no + 1]);
        next_scope_matched = is_matched_by_scope_next_exception(
            matcher, nr, tokens[token_no + 1].whitespace_before, next_no_real);
    }
    int result = 0;
    for (size_t i = 0; i < tok->n_readings; i++) {
        const ll_reading *reading = &tok->readings[i];
        if (prev_skip_next > 0 && prev_element &&
            is_matched_by_scope_next_exception(prev_element, reading, tok->whitespace_before, no_real)) {
            *prev_matched = 1;
        }
        if (next_scope_matched) *prev_matched = 1;
        if (*prev_matched) {
            result = 0;
            goto done;
        }
        int reading_matches = 0;
        if (!any_matched) {
            reading_matches = pattern_token_is_matched(matcher, reading, tok->whitespace_before, no_real);
            if (reading_matches) any_matched = 1;
        } else {
            reading_matches = pattern_token_is_matched(matcher, reading, tok->whitespace_before, no_real);
        }
        if (!any_matched && (!prev_element || !has_current_or_next_exceptions(prev_element))) {
            if (!matcher->pos) {
                if (matcher->inflected) {
                    if (ll_token_has_same_lemmas(tok)) {
                        result = 0;
                        goto done;
                    }
                } else {
                    result = 0;
                    goto done;
                }
            } else if (!(matcher->pos && matcher->pos->negation) && !token_is_tagged(tok)) {
                result = 0;
                goto done;
            }
        }
        if (n_and > 0) {
            if (reading_matches) and_checks[0] = 1;
            for (size_t ai = 0; ai < n_and; ai++) {
                if (pattern_token_is_matched(matcher->and_group[ai], reading, tok->whitespace_before, no_real))
                    and_checks[ai + 1] = 1;
            }
        }
    }
    if (n_and > 0) {
        for (size_t i = 0; i <= n_and; i++) {
            if (!and_checks[i]) {
                any_matched = 0;
                break;
            }
        }
    }
    if (any_matched) {
        for (size_t i = 0; i < tok->n_readings; i++) {
            if (is_exception_matched(matcher, &tok->readings[i], tok->whitespace_before, no_real)) {
                result = 0;
                goto done;
            }
        }
        for (size_t c = 0; c < n_and; c++) {
            for (size_t i = 0; i < tok->n_readings; i++) {
                if (is_exception_matched(matcher->and_group[c], &tok->readings[i], tok->whitespace_before, no_real)) {
                    result = 0;
                    goto done;
                }
            }
        }
        if (token_no > 0 && has_previous_exception(matcher) &&
            is_matched_by_previous_exception(matcher, &tokens[token_no - 1])) {
            result = 0;
            goto done;
        }
    }
    if (any_matched && !chunk_matched(matcher, tok)) any_matched = 0;
    if (any_matched && n_and > 0) {
        for (size_t c = 0; c < n_and; c++) {
            const ll_pattern_token *ag = matcher->and_group[c];
            if (ag->chunk_tag && *ag->chunk_tag && !chunk_matched(ag, tok)) {
                any_matched = 0;
                break;
            }
        }
    }
    result = any_matched;
done:
    if (and_checks && and_checks != and_stack) free(and_checks);
    return result;
}

static int token_index_for_pattern_token(const int *positions, int first_match, int k) {
    if (k < 0) return -1;
    if (positions[k] == 0) return -1;
    int rep = 0;
    for (int l = 0; l <= k; l++) rep += positions[l];
    return first_match + rep - 1;
}

static int skip_max_tokens(ll_token *tokens, int n_tokens, const ll_pattern_token *elem,
                           const ll_pattern_token *prev_element, int first_match, int prev_skip_next,
                           int m, int remaining, int *prev_matched, const ll_match_opts *opts) {
    int max_skip = 0;
    int max_occ = elem->max_occ == -1 ? n_tokens + 1 : elem->max_occ;
    for (int j = 1; j < max_occ && m + j < n_tokens - remaining; j++) {
        if (test_all_readings_n(tokens, n_tokens, elem, prev_element, m + j, first_match,
                                prev_skip_next, prev_matched, opts)) {
            max_skip++;
        } else {
            break;
        }
    }
    if (elem->copies_ahead > 0) {
        max_skip -= elem->copies_ahead;
        if (max_skip < 0) max_skip = 0;
    }
    return max_skip;
}

/* ------------------------------------------------------------------ */
/* Unification                                                        */
/* ------------------------------------------------------------------ */

static int feature_def_find(const ll_unifier_config *u, const char *name) {
    for (size_t i = 0; i < u->n_features; i++)
        if (strcmp(u->features[i].name, name) == 0) return (int)i;
    return -1;
}

int ll_feature_tuples(const ll_reading *r, char **features, size_t n_features,
                      const ll_unifier_config *u, ll_strvec *out) {
    if (!u || n_features == 0) return 0;
    ll_strvec cur = {0};
    if (ll_strvec_push(&cur, "") != 0) return -1;
    for (size_t fi = 0; fi < n_features; fi++) {
        int di = feature_def_find(u, features[fi]);
        if (di < 0) {
            ll_strvec_free(&cur);
            return 0;
        }
        const ll_feature_def *fd = &u->features[di];
        ll_strvec next = {0};
        for (size_t e = 0; e < fd->n_eqs; e++) {
            if (!pattern_token_is_matched(fd->eqs[e].tok, r, 0, 0)) continue;
            for (size_t c = 0; c < cur.n; c++) {
                size_t need = strlen(cur.items[c]) + 1 + strlen(features[fi]) + 1 + strlen(fd->eqs[e].type) + 1;
                char *s = (char *)malloc(need + 4);
                if (!s) {
                    ll_strvec_free(&next);
                    ll_strvec_free(&cur);
                    return -1;
                }
                snprintf(s, need + 4, "%s\x1f%s=%s", cur.items[c], features[fi], fd->eqs[e].type);
                ll_strvec_push_owned(&next, s);
            }
        }
        ll_strvec_free(&cur);
        if (next.n == 0) {
            ll_strvec_free(&next);
            return 0;
        }
        cur = next;
    }
    for (size_t i = 0; i < cur.n; i++) {
        if (ll_strvec_push_owned(out, cur.items[i]) != 0) {
            cur.items[i] = NULL;
            ll_strvec_free(&cur);
            return -1;
        }
        cur.items[i] = NULL;
    }
    ll_strvec_free(&cur);
    return 0;
}

static int strvec_contains(const ll_strvec *v, const char *s) {
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], s) == 0) return 1;
    return 0;
}

static int check_unification(ll_pattern_token *const *pts, size_t n_pts, ll_token *tokens, int n_tokens,
                             const int *positions, int first_match, const ll_unifier_config *u) {
    if (!u) return 1;
    ll_unify_block **blocks = NULL;
    size_t n_blocks = 0, cap_blocks = 0;
    for (size_t i = 0; i < n_pts; i++) {
        ll_pattern_token *t = pts[i];
        if (!t->unify || t->unify_neutral) continue;
        int seen = 0;
        for (size_t b = 0; b < n_blocks; b++)
            if (blocks[b] == t->unify) {
                seen = 1;
                break;
            }
        if (!seen) {
            if (n_blocks == cap_blocks) {
                cap_blocks = cap_blocks ? cap_blocks * 2 : 4;
                blocks = (ll_unify_block **)realloc(blocks, cap_blocks * sizeof(ll_unify_block *));
            }
            blocks[n_blocks++] = t->unify;
        }
    }
    int ok = 1;
    for (size_t b = 0; b < n_blocks && ok; b++) {
        ll_unify_block *blk = blocks[b];
        ll_strvec common = {0};
        int have_any = 0;
        for (size_t k = 0; k < n_pts; k++) {
            ll_pattern_token *t = pts[k];
            if (t->unify != blk || t->unify_neutral) continue;
            int idx = token_index_for_pattern_token(positions, first_match, (int)k);
            if (idx < 0 || idx >= n_tokens) continue;
            ll_token *tok = &tokens[idx];
            int no_real = ll_token_no_real_pos(tok);
            ll_strvec set = {0};
            for (size_t ri = 0; ri < tok->n_readings; ri++) {
                if (!pattern_token_is_matched(t, &tok->readings[ri], tok->whitespace_before, no_real))
                    continue;
                ll_strvec tuples = {0};
                if (ll_feature_tuples(&tok->readings[ri], blk->features, blk->n_features, u, &tuples) != 0) {
                    ll_strvec_free(&tuples);
                    continue;
                }
                for (size_t ti = 0; ti < tuples.n; ti++) {
                    if (!strvec_contains(&set, tuples.items[ti])) ll_strvec_push(&set, tuples.items[ti]);
                }
                ll_strvec_free(&tuples);
            }
            if (!have_any) {
                for (size_t si = 0; si < set.n; si++) ll_strvec_push(&common, set.items[si]);
                have_any = 1;
            } else {
                size_t w = 0;
                for (size_t ci = 0; ci < common.n; ci++) {
                    if (strvec_contains(&set, common.items[ci])) {
                        common.items[w++] = common.items[ci];
                    } else {
                        free(common.items[ci]);
                    }
                }
                common.n = w;
            }
            ll_strvec_free(&set);
        }
        if (have_any) {
            if (blk->negated) {
                if (common.n > 0) ok = 0;
            } else {
                if (common.n == 0) ok = 0;
            }
        }
        ll_strvec_free(&common);
    }
    free(blocks);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Token references                                                   */
/* ------------------------------------------------------------------ */

/* Actual resolver with n_tokens. */
static ll_pattern_token *resolve_token_ref_n(ll_arena *scratch, const ll_pattern_token *t,
                                             ll_token *tokens, int n_tokens, int first_match,
                                             const ll_match_opts *opts) {
    if (t->ref_no < 0) return (ll_pattern_token *)t;
    int ref_pos = first_match + t->ref_no;
    if (first_match < 0 || ref_pos < 0 || ref_pos >= n_tokens) return NULL;
    const ll_token *ref_tok = &tokens[ref_pos];
    ll_pattern_token *c = ll_clone_pattern_token(scratch, t);
    c->ref_no = -2;
    const ll_match_ref *m = t->ref_match;
    if (!m || !m->postag || !*m->postag) {
        char *ref_text = strdup(ref_tok->text ? ref_tok->text : "");
        if (!ref_text) return NULL;
        if (m && m->has_regexp && m->regex_replace) {
            char *rep = ll_regex_replace_all(m->regex_re, ref_text, m->regex_replace);
            free(ref_text);
            if (!rep) return NULL;
            ref_text = rep;
        }
        if (m && m->case_conversion && *m->case_conversion) {
            char *cv = ll_convert_case(ref_text, ref_tok->text ? ref_tok->text : "", m->case_conversion);
            free(ref_text);
            if (!cv) return NULL;
            ref_text = cv;
        }
        const char *tmpl = (t->text && *t->text) ? t->text : "\x01";
        size_t tl = strlen(tmpl), rl = strlen(ref_text);
        size_t count = 0;
        for (size_t i = 0; i < tl; i++) if (tmpl[i] == '\x01') count++;
        size_t outlen = count ? (tl - count + count * rl) : rl;
        char *sub = (char *)malloc(outlen + 1);
        if (!sub) { free(ref_text); return NULL; }
        size_t so = 0;
        if (!count) {
            memcpy(sub, ref_text, rl);
            so = rl;
        } else {
            for (size_t i = 0; i < tl; i++) {
                if (tmpl[i] == '\x01') {
                    memcpy(sub + so, ref_text, rl);
                    so += rl;
                } else {
                    sub[so++] = tmpl[i];
                }
            }
        }
        sub[so] = '\0';
        free(ref_text);
        c->text = ll_arena_strdup(scratch, sub);
        free(sub);
        if (!c->text) return NULL;
        c->text_re = NULL;
        c->require_non_empty = strstr(c->text, "(?=.)") != NULL;
        if (c->is_regexp) {
            int force_cs = strstr(c->text, "\\p{Lu}") != NULL || strstr(c->text, "\\p{Ll}") != NULL;
            if (force_cs) c->case_sensitive = 1;
            ll_regex *re = NULL;
            if (ll_regex_compile(opts->temp_pool, c->text, !c->case_sensitive, 1, &re, NULL, 0) != 0)
                return NULL;
            c->text_re = re;
        }
        return c;
    }
    ll_strvec forms = {0};
    if (ll_eval_postag_match(ref_tok, m, opts->synth, &forms) != 0) {
        ll_strvec_free(&forms);
        return NULL;
    }
    if (forms.n == 0) {
        ll_strvec_free(&forms);
        return NULL;
    }
    if (forms.n == 1) {
        c->text = ll_arena_strdup(scratch, forms.items[0]);
        c->is_regexp = 0;
        c->text_re = NULL;
    } else {
        size_t cap = 32;
        char *pat = (char *)malloc(cap);
        size_t len = 0;
        const char *prefix = "\\A(?:";
        cap = strlen(prefix) + 16;
        pat = (char *)realloc(pat, cap);
        len = 0;
        memcpy(pat, prefix, strlen(prefix));
        len = strlen(prefix);
        for (size_t i = 0; i < forms.n; i++) {
            const char *f = forms.items[i];
            size_t need = len + 6 + strlen(f) * 2 + 8;
            if (need > cap) {
                cap = need * 2;
                pat = (char *)realloc(pat, cap);
            }
            if (i > 0) pat[len++] = '|';
            memcpy(pat + len, "\\Q", 2);
            len += 2;
            for (const char *p = f; *p; p++) {
                if (p[0] == '\\' && p[1] == 'E') {
                    /* break \Q...\E to include literal \E */
                    memcpy(pat + len, "\\E\\\\E\\Q", 8);
                    len += 8;
                    p++;
                } else {
                    pat[len++] = *p;
                }
            }
            memcpy(pat + len, "\\E", 2);
            len += 2;
        }
        memcpy(pat + len, ")\\z", 3);
        len += 3;
        pat[len] = '\0';
        c->text = ll_arena_strdup(scratch, pat);
        c->is_regexp = 1;
        c->require_non_empty = 0;
        ll_regex *re = NULL;
        if (ll_regex_compile(opts->temp_pool, pat, 0, 0, &re, NULL, 0) != 0) {
            free(pat);
            ll_strvec_free(&forms);
            return NULL;
        }
        c->text_re = re;
        free(pat);
    }
    ll_strvec_free(&forms);
    return c;
}

/* ------------------------------------------------------------------ */
/* matchFrom                                                          */
/* ------------------------------------------------------------------ */

static int match_from_internal(const ll_pattern *p, int start, ll_token *tokens, int n_tokens,
                               const ll_match_opts *opts, int *token_positions, ll_raw_match *out,
                               int min_occ_correction, int has_refs) {
    int pattern_size = (int)p->n_tokens;
    int skip_shift_total = 0;
    int matching_tokens = 0;
    int first_match = -1, last_match = -1;
    int first_marker = -1, last_marker = -1;
    int prev_skip_next = 0;
    int min_occur_skip = 0;
    const ll_pattern_token *prev_matcher = NULL;
    int all_elements_match = 0;
    ll_pattern_token **resolved = NULL;
    if (has_refs && opts->scratch) {
        resolved = (ll_pattern_token **)ll_arena_alloc(opts->scratch, (size_t)pattern_size * sizeof(ll_pattern_token *));
    }

    for (int k = 0; k < pattern_size; k++) {
        ll_pattern_token *p_token = p->tokens[k];
        if (has_refs && p_token->ref_no >= 0) {
            ll_pattern_token *rt = resolve_token_ref_n(opts->scratch, p_token, tokens, n_tokens, first_match, opts);
            if (!rt) return 0;
            resolved[k] = rt;
            p_token = rt;
        }
        if (p_token->n_and_group > 0 && opts->scratch) {
            int need_ag_ref = 0;
            for (size_t ai = 0; ai < p_token->n_and_group; ai++)
                if (p_token->and_group[ai]->ref_no >= 0) need_ag_ref = 1;
            if (need_ag_ref) {
                ll_pattern_token *cl = ll_clone_pattern_token(opts->scratch, p_token);
                if (!cl) return 0;
                ll_pattern_token **ags = (ll_pattern_token **)ll_arena_alloc(
                    opts->scratch, p_token->n_and_group * sizeof(ll_pattern_token *));
                if (!ags) return 0;
                for (size_t ai = 0; ai < p_token->n_and_group; ai++) {
                    const ll_pattern_token *ag = p_token->and_group[ai];
                    if (ag->ref_no >= 0) {
                        ll_pattern_token *rt = resolve_token_ref_n(opts->scratch, ag, tokens, n_tokens, first_match, opts);
                        if (!rt) return 0;
                        ags[ai] = rt;
                    } else {
                        ags[ai] = (ll_pattern_token *)ag;
                    }
                }
                cl->and_group = ags;
                p_token = cl;
                if (has_refs && resolved && p->tokens[k]->ref_no >= 0) resolved[k] = p_token;
            }
        }
        int next_pos = start + k + skip_shift_total - min_occur_skip;
        int prev_matched = 0;
        if (prev_skip_next + next_pos >= n_tokens || prev_skip_next < 0) {
            prev_skip_next = n_tokens - (next_pos + 1);
        }
        int max_tok = next_pos + prev_skip_next;
        int lim = n_tokens - (pattern_size - k) + min_occ_correction;
        if (max_tok > lim) max_tok = lim;
        all_elements_match = 0;
        for (int m = next_pos; m <= max_tok; m++) {
            if (m < 0 || m >= n_tokens) continue;
            int matched = test_all_readings_n(tokens, n_tokens, p_token, prev_matcher, m, first_match,
                                              prev_skip_next, &prev_matched, opts);
            if (p_token->min_occ == 0) {
                int found_next = 0;
                for (int k2 = k + 1; k2 < pattern_size; k2++) {
                    ll_pattern_token *next_el = p->tokens[k2];
                    if (has_refs && resolved && resolved[k2]) next_el = resolved[k2];
                    int next_match = test_all_readings_n(tokens, n_tokens, next_el, p_token, m,
                                                         first_match, prev_skip_next, &prev_matched, opts);
                    if (next_match) {
                        all_elements_match = 1;
                        min_occur_skip++;
                        token_positions[matching_tokens++] = 0;
                        found_next = 1;
                        break;
                    } else if (next_el->min_occ > 0) {
                        break;
                    }
                }
                if (found_next) break;
            }
            if (matched) {
                int skip_for_max = skip_max_tokens(tokens, n_tokens, p_token, prev_matcher, first_match,
                                                   prev_skip_next, m, pattern_size - k - 1, &prev_matched, opts);
                last_match = m + skip_for_max;
                int skip_shift = last_match - next_pos;
                token_positions[matching_tokens++] = skip_shift + 1;
                prev_skip_next = p_token->skip;
                skip_shift_total += skip_shift;
                if (first_match == -1) first_match = last_match - skip_for_max;
                if (first_marker == -1 && p_token->inside_marker) first_marker = last_match - skip_for_max;
                if (p_token->inside_marker) last_marker = last_match;
                all_elements_match = 1;
                break;
            }
        }
        if (!all_elements_match) return 0;
        prev_matcher = p_token;
    }
    if (all_elements_match && matching_tokens == pattern_size) {
        ll_pattern_token **pts = p->tokens;
        if (has_refs && resolved) {
            pts = (ll_pattern_token **)ll_arena_alloc(opts->scratch, (size_t)pattern_size * sizeof(ll_pattern_token *));
            for (int i = 0; i < pattern_size; i++)
                pts[i] = resolved[i] ? resolved[i] : p->tokens[i];
        }
        if (!check_unification(pts, p->n_tokens, tokens, n_tokens, token_positions, first_match, opts->unifier))
            return 0;
        out->positions = (int *)ll_arena_alloc(opts->scratch, (size_t)pattern_size * sizeof(int));
        if (!out->positions) return 0;
        memcpy(out->positions, token_positions, (size_t)pattern_size * sizeof(int));
        out->n_positions = pattern_size;
        out->first_match = first_match;
        out->last_match = last_match;
        out->first_marker = first_marker;
        out->last_marker = last_marker;
        return 1;
    }
    return 0;
}

static int raw_vec_push(ll_raw_match_vec *v, const ll_raw_match *m) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 8;
        ll_raw_match *ni = (ll_raw_match *)realloc(v->items, nc * sizeof(ll_raw_match));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    v->items[v->n++] = *m;
    return 0;
}

static inline int ctz64_u(uint64_t x) {
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_ctzll(x);
#else
    int n = 0;
    while ((x & 1u) == 0) {
        x >>= 1;
        n++;
    }
    return n;
#endif
}

static int pattern_match_impl(const ll_pattern *p, ll_token *tokens, size_t n_tokens,
                              const ll_match_opts *opts, ll_raw_match_vec *out,
                              const uint64_t *start_mask, size_t mask_words) {
    memset(out, 0, sizeof(*out));
    if (!p || p->n_tokens == 0 || n_tokens == 0) return 0;
    int pattern_size = (int)p->n_tokens;
    int min_occ_correction = 0;
    for (int i = 0; i < pattern_size; i++)
        if (p->tokens[i]->min_occ == 0) min_occ_correction++;
    int limit = (int)n_tokens - pattern_size + 1 + min_occ_correction;
    if (limit < 0) limit = 0;
    /* isSentStart optimization */
    if (pattern_size > 0) {
        const ll_pattern_token *t0 = p->tokens[0];
        if (t0->pos && t0->pos->tag && strcmp(t0->pos->tag, "SENT_START") == 0 && !t0->pos->negation)
            limit = 1;
    }
    int has_refs = 0;
    for (int i = 0; i < pattern_size; i++)
        if (p->tokens[i]->ref_no >= 0) has_refs = 1;
    int positions_stack[64];
    int *positions = positions_stack;
    if (pattern_size > (int)(sizeof(positions_stack) / sizeof(positions_stack[0]))) {
        positions = (int *)malloc((size_t)pattern_size * sizeof(int));
        if (!positions) return -1;
    }
    const ll_pattern_token *first = p->tokens[0];
    int first_precheck = (first->ref_no < 0 && first->min_occ > 0);
    int first_fast = first_precheck && first->n_and_group == 0 && first->n_exceptions == 0 &&
                     (!first->chunk_tag || !*first->chunk_tag);
    int start = -1;
    size_t mask_word = 0;
    uint64_t mask_bits = 0;
    for (;;) {
        if (start_mask) {
            while (mask_bits == 0) {
                if (mask_word >= mask_words) {
                    start = limit;
                    break;
                }
                mask_bits = start_mask[mask_word++];
            }
            if (start >= limit) break;
            int bit = ctz64_u(mask_bits);
            mask_bits &= mask_bits - 1;
            start = (int)((mask_word - 1) * 64 + (size_t)bit);
            if (start >= limit) break;
        } else {
            start++;
            if (start >= limit) break;
        }
        if (first_precheck) {
            if (first_fast) {
                const ll_token *tok = &tokens[start];
                if (opts->check_immunized && tok->immunized) continue;
                int no_real = ll_token_no_real_pos(tok);
                int matched = 0;
                for (size_t i = 0; i < tok->n_readings; i++) {
                    if (pattern_token_is_matched(first, &tok->readings[i], tok->whitespace_before, no_real)) {
                        matched = 1;
                        break;
                    }
                }
                if (!matched) continue;
            } else {
                int pm = 0;
                if (!test_all_readings_n(tokens, (int)n_tokens, first, NULL, start, -1, 0, &pm, opts))
                    continue;
            }
        }
        ll_raw_match m;
        memset(&m, 0, sizeof(m));
        if (match_from_internal(p, start, tokens, (int)n_tokens, opts, positions, &m,
                                min_occ_correction, has_refs)) {
            if (raw_vec_push(out, &m) != 0) {
                if (positions != positions_stack) free(positions);
                return -1;
            }
        }
    }
    if (positions != positions_stack) free(positions);
    return 0;
}

int ll_pattern_match(const ll_pattern *p, ll_token *tokens, size_t n_tokens,
                     const ll_match_opts *opts, ll_raw_match_vec *out) {
    return pattern_match_impl(p, tokens, n_tokens, opts, out, NULL, 0);
}

int ll_pattern_match_masked(const ll_pattern *p, ll_token *tokens, size_t n_tokens,
                            const ll_match_opts *opts, ll_raw_match_vec *out,
                            const uint64_t *start_mask, size_t mask_words) {
    return pattern_match_impl(p, tokens, n_tokens, opts, out, start_mask, mask_words);
}

int ll_pattern_match_from(const ll_pattern *p, int start, ll_token *tokens, size_t n_tokens,
                          const ll_match_opts *opts, ll_raw_match *out) {
    memset(out, 0, sizeof(*out));
    int positions_stack[64];
    int *positions = positions_stack;
    if (p->n_tokens > sizeof(positions_stack) / sizeof(positions_stack[0])) {
        positions = (int *)malloc(p->n_tokens * sizeof(int));
        if (!positions) return 0;
    }
    int min_occ_correction = 0;
    int has_refs = 0;
    for (size_t i = 0; i < p->n_tokens; i++) {
        if (p->tokens[i]->min_occ == 0) min_occ_correction++;
        if (p->tokens[i]->ref_no >= 0) has_refs = 1;
    }
    int ok = match_from_internal(p, start, tokens, (int)n_tokens, opts, positions, out,
                                 min_occ_correction, has_refs);
    if (positions != positions_stack) free(positions);
    return ok;
}
