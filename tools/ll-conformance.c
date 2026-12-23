#include "liblanguage/liblanguage.h"
#include "core/internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *raw;
    char *correction;
    int has_correction;
    char *type;
} ex_t;

typedef struct {
    int positive;
    int pass;
    char *reason;
    char *text;
} fail_t;

static char *clean_ws(const char *raw) {
    size_t n = strlen(raw);
    char *out = (char *)malloc(n + 1);
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        if (raw[i] == '\n' || raw[i] == '\t') continue;
        out[o++] = raw[i];
    }
    out[o] = '\0';
    return out;
}

static void split_corrections(const char *corr, int has_corr, ll_strvec *out) {
    memset(out, 0, sizeof(*out));
    if (!has_corr || !corr) return;
    if (!*corr) {
        ll_strvec_push(out, "");
        return;
    }
    char *copy = strdup(corr);
    char *p = copy;
    while (p) {
        char *bar = strchr(p, '|');
        if (bar) *bar = '\0';
        ll_strvec_push(out, p);
        p = bar ? bar + 1 : NULL;
    }
    free(copy);
}

static int strvec_equal(const ll_strvec *a, const ll_strvec *b) {
    if (a->n != b->n) return 0;
    for (size_t i = 0; i < a->n; i++)
        if (strcmp(a->items[i], b->items[i]) != 0) return 0;
    return 1;
}

static void print_fail(const char *rule_id, int positive, const char *reason, const char *text) {
    printf("- [%s] %s: %s\n    \"%s\"\n", positive ? "POS" : "NEG", rule_id, reason, text);
}

int main(int argc, char **argv) {
#ifdef _WIN32
    ll_win32_init_program(&argc, &argv);
#endif
    const char *rule_filter = NULL;
    int include_filtered = 0;
    int max_fail = 30;
    int verbose = 0;
    const char *data_dir = NULL;
    const char *lang_code = "es";
    unsigned shard = 0, n_shards = 1; /* every n-th rule, to run the parts in parallel */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--rule") == 0 && i + 1 < argc) rule_filter = argv[++i];
        else if (strcmp(argv[i], "--filtered") == 0) include_filtered = 1;
        else if (strcmp(argv[i], "--max-fail") == 0 && i + 1 < argc) max_fail = atoi(argv[++i]);
        else if (strcmp(argv[i], "--verbose") == 0) verbose = 1;
        else if (strcmp(argv[i], "--data-dir") == 0 && i + 1 < argc) data_dir = argv[++i];
        else if (strcmp(argv[i], "--lang") == 0 && i + 1 < argc) lang_code = argv[++i];
        else if (strcmp(argv[i], "--shard") == 0 && i + 1 < argc &&
                 (sscanf(argv[++i], "%u/%u", &shard, &n_shards) != 2 || shard >= n_shards)) {
            fprintf(stderr, "ll-conformance: --shard needs I/N with 0 <= I < N\n");
            return 1;
        }
    }
    if (verbose) max_fail = 0;
    ll_engine *engine = NULL;
    if (ll_engine_new(&engine) != 0 || ll_engine_load_language(engine, lang_code, data_dir) != 0) {
        fprintf(stderr, "ll-conformance: %s\n", ll_last_error());
        return 1;
    }
    ll_set_test_mode(1);
    ll_language *lang = &engine->langs[0];
    ll_grammar *g = &lang->grammar;
    size_t rules_total = g->n_rules, rules_tested = 0, skipped_filter = 0, skipped_unsupp = 0;
    size_t pos = 0, pos_pass = 0, neg = 0, neg_pass = 0, trig = 0, trig_pass = 0, examples = 0;
    size_t fails_shown = 0;
    for (size_t ri = 0; ri < g->n_rules; ri++) {
        ll_rule *r = &g->rules[ri];
        if (ri % n_shards != shard) continue;
        if (rule_filter && strcmp(r->id, rule_filter) != 0 && strcmp(r->full_id, rule_filter) != 0) continue;
        if (r->unsupported && *r->unsupported) {
            skipped_unsupp++;
            continue;
        }
        if (r->has_filter && !ll_filter_is_supported(lang, r->filter_class) && !include_filtered) {
            skipped_filter++;
            continue;
        }
        if (r->n_examples == 0) continue;
        rules_tested++;
        for (size_t ei = 0; ei < r->n_examples; ei++) {
            ll_example *ex = &r->examples[ei];
            int is_pos = ex->has_correction || (ex->type && strcmp(ex->type, "incorrect") == 0);
            int is_trig = !is_pos && ex->type && strcmp(ex->type, "triggers_error") == 0;
            char *raw = clean_ws(ex->raw);
            int has_marker = 0;
            size_t marker_start = 0, marker_end = 0;
            char *text = (char *)malloc(strlen(raw) + 1);
            size_t out_len = 0;
            int marker_open = 0;
            for (size_t ri = 0; raw[ri]; ) {
                if (strncmp(raw + ri, "<marker>", 8) == 0) {
                    if (!has_marker) {
                        has_marker = 1;
                        marker_start = out_len;
                        marker_open = 1;
                    }
                    ri += 8;
                    continue;
                }
                if (strncmp(raw + ri, "</marker>", 9) == 0) {
                    if (marker_open) {
                        marker_end = out_len;
                        marker_open = 0;
                    }
                    ri += 9;
                    continue;
                }
                text[out_len++] = raw[ri++];
            }
            text[out_len] = '\0';
            free(raw);
            if (!text || !*text) {
                free(text);
                continue;
            }
            examples++;
            ll_strvec expected;
            split_corrections(ex->correction, ex->has_correction, &expected);
            ll_sentence_vec sentences = {0};
            ll_sentence single;
            memset(&single, 0, sizeof(single));
            int use_single = is_pos && (strcmp(lang_code, "gl") == 0 || strcmp(lang_code, "ro") == 0 ||
                                          strcmp(lang_code, "br") == 0 || strncmp(lang_code, "ca", 2) == 0);
            char err[512] = {0};
            if (use_single) {
                if (ll_analyze_single_sentence(lang, text, &single, err, sizeof(err)) != 0) {
                    fprintf(stderr, "analyze error: %s\n", err);
                    free(text);
                    ll_strvec_free(&expected);
                    continue;
                }
            } else if (ll_analyze_text_internal(engine, lang, text, &sentences, err, sizeof(err)) != 0) {
                fprintf(stderr, "analyze error: %s\n", err);
                free(text);
                ll_strvec_free(&expected);
                continue;
            }
            ll_rule_match_vec all = {0};
            size_t n_sent = use_single ? 1 : sentences.n;
            for (size_t si = 0; si < n_sent; si++) {
                ll_token *toks = use_single ? single.tokens : sentences.items[si].tokens;
                size_t ntoks = use_single ? single.n_tokens : sentences.items[si].n_tokens;
                ll_rule_match_vec rms = {0};
                ll_token *pre_toks = use_single ? single.pre_tokens : sentences.items[si].pre_tokens;
                size_t n_pre_toks = use_single ? single.n_pre_tokens : sentences.items[si].n_pre_tokens;
                ll_rule_match_sentence_ex(r, toks, ntoks, pre_toks, n_pre_toks, text, lang, &rms);
                for (size_t k = 0; k < rms.n; k++) {
                    /* append copy (move ownership) */
                    if (all.n == all.cap) {
                        size_t nc = all.cap ? all.cap * 2 : 4;
                        all.items = (ll_rule_match *)realloc(all.items, nc * sizeof(ll_rule_match));
                        all.cap = nc;
                    }
                    all.items[all.n++] = rms.items[k];
                }
                free(rms.items);
            }
            /* PatternRuleTest.testBadSentence(): a rule expanded from <phraseref>
             * only needs a match from any rule with the same id. */
            int phrase_pass = 0;
            for (size_t o = 0; is_pos && r->n_patterns > 1 && all.n != 1 && !phrase_pass && o < g->n_rules; o++) {
                if (strcmp(g->rules[o].id, r->id) != 0) continue;
                for (size_t si = 0; si < n_sent; si++) {
                    ll_sentence *s = use_single ? &single : &sentences.items[si];
                    ll_rule_match_vec rms = {0};
                    ll_rule_match_sentence_ex(&g->rules[o], s->tokens, s->n_tokens, s->pre_tokens,
                                              s->n_pre_tokens, text, lang, &rms);
                    phrase_pass |= rms.n > 0;
                    ll_rule_match_vec_free(&rms);
                }
            }
            if (use_single) ll_sentence_free(&single);
            else ll_sentence_vec_free(&sentences);
            int pass = 0;
            char reason[512] = {0};
            if (is_trig) {
                trig++;
                if (all.n >= 1) {
                    pass = 1;
                    trig_pass++;
                } else snprintf(reason, sizeof(reason), "triggers_error example did not match");
            } else if (is_pos) {
                pos++;
                if (!has_marker) snprintf(reason, sizeof(reason), "positive example has no <marker>");
                else if (phrase_pass) {
                    pass = 1;
                    pos_pass++;
                } else if (all.n != 1) {
                    snprintf(reason, sizeof(reason), "expected 1 match, got %zu", all.n);
                } else {
                    ll_rule_match *m = &all.items[0];
                    if (m->from != marker_start || m->to != marker_end) {
                        snprintf(reason, sizeof(reason), "marker [%zu:%zu], got [%zu:%zu]", marker_start, marker_end, m->from, m->to);
                    } else if (ex->has_correction) {
                        ll_strvec got = {0};
                        for (size_t k = 0; k < m->n_suggestions; k++) ll_strvec_push(&got, m->suggestions[k]);
                        int expected_empty = expected.n == 1 && expected.items[0][0] == '\0';
                        if (!strvec_equal(&got, &expected) && !(got.n == 0 && expected_empty)) {
                            size_t rl = 0;
                            for (size_t k = 0; k < got.n; k++) rl += strlen(got.items[k]) + 2;
                            char *exp = (char *)malloc(256);
                            exp[0] = '\0';
                            for (size_t k = 0; k < expected.n; k++) {
                                if (k) strcat(exp, "|");
                                strcat(exp, expected.items[k]);
                            }
                            char *gt = (char *)malloc(rl + 16);
                            gt[0] = '\0';
                            for (size_t k = 0; k < got.n; k++) {
                                if (k) strcat(gt, "|");
                                strcat(gt, got.items[k]);
                            }
                            snprintf(reason, sizeof(reason), "expected suggestions [%s], got [%s]", exp, gt);
                            free(exp);
                            free(gt);
                        } else {
                            pass = 1;
                            pos_pass++;
                        }
                        ll_strvec_free(&got);
                    } else {
                        pass = 1;
                        pos_pass++;
                    }
                }
            } else {
                neg++;
                if (all.n == 0) {
                    pass = 1;
                    neg_pass++;
                } else {
                    ll_rule_match *m = &all.items[0];
                    snprintf(reason, sizeof(reason), "unexpected match [%zu:%zu] \"%.*s\"", m->from, m->to,
                             (int)(m->to - m->from), text + m->from);
                }
            }
            if (!pass) {
                if (max_fail == 0 || fails_shown < (size_t)max_fail) {
                    print_fail(r->full_id, !(is_trig) && is_pos, reason, text);
                    fails_shown++;
                }
            }
            ll_rule_match_vec_free(&all);
            ll_strvec_free(&expected);
            free(text);
        }
    }
    size_t passed = pos_pass + neg_pass + trig_pass;
    printf("Reglas totales: %zu\n", rules_total);
    printf("Reglas probadas: %zu (omitidas por filtro: %zu, no soportadas: %zu)\n", rules_tested, skipped_filter, skipped_unsupp);
    printf("Ejemplos positivos: %zu/%zu (%.1f%%)\n", pos_pass, pos, pos ? 100.0 * (double)pos_pass / (double)pos : 0.0);
    printf("Ejemplos negativos: %zu/%zu (%.1f%%)\n", neg_pass, neg, neg ? 100.0 * (double)neg_pass / (double)neg : 0.0);
    printf("Ejemplos triggers_error: %zu/%zu\n", trig_pass, trig);
    printf("Total ejemplos:     %zu/%zu (%.1f%%)\n", passed, examples, examples ? 100.0 * (double)passed / (double)examples : 0.0);
    ll_engine_free(engine);
    return pos_pass + neg_pass + trig_pass == examples ? 0 : 1;
}
