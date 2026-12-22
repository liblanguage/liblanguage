#include "core/internal.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LL_MISTAKE "\x01" "MISTAKE" "\x01"

typedef struct {
    char *data;
    size_t len, cap;
} sbuf;

static int sbuf_reserve(sbuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return 0;
    size_t nc = b->cap ? b->cap * 2 : 64;
    while (nc < b->len + extra + 1) nc *= 2;
    char *nd = (char *)realloc(b->data, nc);
    if (!nd) return -1;
    b->data = nd;
    b->cap = nc;
    return 0;
}

static int sbuf_add_n(sbuf *b, const char *s, size_t n) {
    if (sbuf_reserve(b, n) != 0) return -1;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

static int sbuf_add(sbuf *b, const char *s) { return sbuf_add_n(b, s, strlen(s)); }
static int sbuf_addc(sbuf *b, char c) { return sbuf_add_n(b, &c, 1); }

static char *sbuf_take(sbuf *b) {
    if (!b->data) return strdup("");
    return b->data;
}

static int token_index_for_pt(const int *positions, int n_positions, int first_match, int k) {
    if (k < 0 || k >= n_positions) return -1;
    if (positions[k] == 0) return -1;
    int rep = 0;
    for (int l = 0; l <= k; l++) rep += positions[l];
    return first_match + rep - 1;
}

static int is_all_uppercase_str(const char *s) {
    const char *p = s;
    while (*p) {
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        if (ll_utf8_is_letter(cp) && ll_utf8_is_lower(cp)) return 0;
        p += n;
    }
    return 1;
}

static int is_all_uppercase_list(ll_strvec *v) {
    int all_upper = 1, all_not_letters = 1;
    for (size_t i = 0; i < v->n; i++) {
        if (!is_all_uppercase_str(v->items[i])) all_upper = 0;
        int has_letter = 0;
        for (const char *p = v->items[i]; *p;) {
            uint32_t cp;
            size_t n = ll_utf8_decode(p, &cp);
            if (n == 0) break;
            if (ll_utf8_is_letter(cp)) {
                has_letter = 1;
                break;
            }
            p += n;
        }
        if (has_letter) all_not_letters = 0;
    }
    return all_upper && !all_not_letters;
}

char *ll_convert_case(const char *s, const char *sample, const char *conv) {
    if (!s || !*s) return strdup(s ? s : "");
    if (!conv || !*conv || strcmp(conv, "none") == 0) return strdup(s);
    if (strcmp(conv, "preserve") == 0) {
        if (ll_starts_with_uppercase(sample)) {
            if (is_all_uppercase_str(sample)) return ll_utf8_toupper(s);
            return ll_utf8_upper_first(s);
        }
        return strdup(s);
    }
    if (strcmp(conv, "startlower") == 0) return ll_utf8_lower_first(s);
    if (strcmp(conv, "startupper") == 0) return ll_utf8_upper_first(s);
    if (strcmp(conv, "allupper") == 0) return ll_utf8_toupper(s);
    if (strcmp(conv, "firstupper") == 0) {
        char *lo = ll_utf8_tolower(s);
        if (!lo) return NULL;
        char *r = ll_utf8_upper_first(lo);
        free(lo);
        return r;
    }
    if (strcmp(conv, "alllower") == 0) return ll_utf8_tolower(s);
    return strdup(s);
}

static pcre2_code *compile_local_full(const char *pattern) {
    size_t n = strlen(pattern);
    char *wrapped = (char *)malloc(n + 16);
    if (!wrapped) return NULL;
    sprintf(wrapped, "\\A(?:%s)\\z", pattern);
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)wrapped, PCRE2_ZERO_TERMINATED, PCRE2_UTF | PCRE2_UCP,
                                     &errcode, &erroff, NULL);
    free(wrapped);
    return code;
}

static int local_match(pcre2_code *code, const char *s) {
    if (!code) return 0;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
    if (!md) return 0;
    int rc = pcre2_match(code, (PCRE2_SPTR)s, strlen(s), 0, 0, md, NULL);
    pcre2_match_data_free(md);
    return rc >= 0;
}

void ll_synth_forms_raw(const ll_synth_dict *d, const char *lemma, const char *tag, int is_regex,
                        ll_strvec *out) {
    if (!is_regex) {
        ll_synth_lookup(d, lemma, tag, out);
        return;
    }
    pcre2_code *code = compile_local_full(tag);
    if (!code) return;
    for (size_t t = 0; t < d->n_tags; t++)
        if (local_match(code, d->tags[t])) ll_synth_lookup(d, lemma, d->tags[t], out);
    pcre2_code_free(code);
}

void ll_synth_forms(const ll_synth_dict *d, const char *lemma, const char *tag, int is_regex, ll_strvec *out) {
    if (!lemma || !tag) return;
    size_t from = out->n;
    ll_synth_forms_raw(d, lemma, tag, is_regex, out);
    if (d->finish_forms) d->finish_forms(d, lemma, tag, is_regex, out, from);
}

static size_t picked_tag(const ll_synth_dict *synth, const char *const *tags, size_t n) {
    return synth->pick_tag ? synth->pick_tag(tags, n) : n - 1;
}

/* Without a matching reading, LanguageTool replaces inside the tag regex itself
 * and find()s there: "(VMM02P0.)" becomes "(VMSP2P0.)". */
static char *replace_in_postag(const ll_match_ref *ref) {
    const char *tag = ref->postag ? ref->postag : "";
    ll_regex_pool pool = {0};
    ll_regex *re = NULL;
    char err[128], *res = NULL;
    if (ll_regex_compile(&pool, tag, 0, 0, &re, err, sizeof(err)) == 0 && re)
        res = ll_regex_replace_all(re, tag, ref->postag_replace);
    ll_regex_pool_free(&pool);
    return res ? res : strdup(tag);
}

int ll_eval_postag_match(const ll_token *tok, const ll_match_ref *ref, const ll_synth_dict *synth,
                         ll_strvec *out) {
    if (!synth) return 0;
    if (synth->special_synth && synth->special_synth(synth, tok, ref, out)) {
        if (synth->special_filter) synth->special_filter(synth, out);
        ll_strvec_sort_unique(out);
        return 0;
    }
    if (ref->lemma && *ref->lemma) {
        const char *lemma = ref->lemma;
        if (ref->postag_regexp && ref->postag_re) {
            const char *matched[64];
            size_t n_matched = 0;
            for (size_t i = 0; i < tok->n_readings && n_matched < 64; i++) {
                const char *p = tok->readings[i].pos;
                if (p && *p && ll_regex_match(ref->postag_re, p)) matched[n_matched++] = p;
            }
            const char *last_tag = n_matched ? matched[picked_tag(synth, matched, n_matched)] : NULL;
            char *target = NULL;
            if (last_tag) {
                if (ref->postag_replace && *ref->postag_replace)
                    target = ll_regex_replace_all(ref->postag_re, last_tag, ref->postag_replace);
                else
                    target = strdup(last_tag);
            } else {
                target = strdup(ref->postag ? ref->postag : "");
            }
            if (target) {
                ll_synth_forms(synth, lemma, target, 1, out);
                free(target);
            }
        } else {
            ll_synth_forms(synth, lemma, ref->postag, 0, out);
        }
    } else {
        for (size_t ri = 0; ri < tok->n_readings; ri++) {
            const ll_reading *r = &tok->readings[ri];
            if (!r->lemma || !*r->lemma) continue;
            if (ref->postag_regexp && ref->postag_re) {
                const char *matched[64];
                size_t n_matched = 0;
                for (size_t j = 0; j < tok->n_readings && n_matched < 64; j++) {
                    const char *p = tok->readings[j].pos;
                    if (p && *p && ll_regex_match(ref->postag_re, p)) matched[n_matched++] = p;
                }
                char *target = NULL;
                if (n_matched > 0) {
                    if (ref->postag_replace && *ref->postag_replace) {
                        sbuf sb = {0};
                        for (size_t j = 0; j < n_matched; j++) {
                            char *rep = ll_regex_replace_all(ref->postag_re, matched[j], ref->postag_replace);
                            if (j > 0) sbuf_addc(&sb, '|');
                            if (rep) {
                                sbuf_add(&sb, rep);
                                free(rep);
                            }
                        }
                        target = sbuf_take(&sb);
                    } else {
                        target = strdup(matched[picked_tag(synth, matched, n_matched)]);
                    }
                } else {
                    if (ref->postag_replace && *ref->postag_replace)
                        target = replace_in_postag(ref);
                    else
                        target = strdup(ref->postag ? ref->postag : "");
                }
                if (target) {
                    ll_synth_forms(synth, r->lemma, target, 1, out);
                    free(target);
                }
            } else {
                ll_synth_forms(synth, r->lemma, ref->postag, 0, out);
            }
        }
    }
    if (synth->special_filter) synth->special_filter(synth, out);
    ll_strvec_sort_unique(out);
    return 0;
}

static int starts_with_punct_or_space(const char *s) {
    if (!s || !*s) return 0;
    switch (s[0]) {
        case ',': case '.': case ';': case ':': case '!': case '?': case ')': case ']': case '}': case '\'':
            return 1;
    }
    return strncmp(s, "»", 2) == 0 || strncmp(s, "”", 3) == 0 || strncmp(s, "’", 3) == 0;
}

static char *apply_backrefs(const char *text, ll_token *tokens, int n_tokens, const int *positions,
                            int n_positions, int first_match, int trim_leading_space, int more_items) {
    if (!text) return strdup("");
    if (!strchr(text, '\\')) return strdup(text);
    sbuf sb = {0};
    if (sbuf_reserve(&sb, 16) != 0) return NULL;
    sb.data[0] = '\0';
    size_t len = strlen(text);
    for (size_t i = 0; i < len;) {
        if (text[i] == '\\' && i + 1 < len && text[i + 1] >= '0' && text[i + 1] <= '9') {
            size_t j = i + 1;
            while (j < len && text[j] >= '0' && text[j] <= '9') j++;
            char numbuf[32];
            size_t nl = j - i - 1;
            if (nl >= sizeof(numbuf)) nl = sizeof(numbuf) - 1;
            memcpy(numbuf, text + i + 1, nl);
            numbuf[nl] = '\0';
            int n = atoi(numbuf);
            int idx = n - 1;
            int ti = -1;
            if (idx >= 0 && idx < n_positions) {
                if (positions[idx] != 0) ti = token_index_for_pt(positions, n_positions, first_match, idx);
            } else if (idx >= n_positions) {
                int rep = 0;
                for (int p = 0; p < n_positions; p++) rep += positions[p];
                ti = first_match + rep - 1;
            }
            const char *repl = (ti >= 0 && ti < n_tokens) ? tokens[ti].text : "";
            if (!repl || !*repl) {
                const char *rest = text + j;
                if (sb.len > 0 && sb.data[sb.len - 1] == ' ' &&
                    ((*rest == '\0' && !more_items) || *rest == ' ' || starts_with_punct_or_space(rest))) {
                    sb.data[--sb.len] = '\0';
                } else if (trim_leading_space && sb.len == 0 && *rest == ' ') {
                    /* PatternRuleMatcher.concatWithoutExtraSpace: drop the leading space
                     * after an empty optional token at the start of a suggestion. */
                    i = j + 1;
                    continue;
                }
                i = j;
                continue;
            }
            sbuf_add(&sb, repl);
            i = j;
            continue;
        }
        sbuf_addc(&sb, text[i++]);
    }
    return sbuf_take(&sb);
}

static int spelling_known(ll_language *lang, const char *form) {
    if (!lang) return 1;
    if (!form) return 0;
    while (*form && (*form == ' ' || *form == '\t' || *form == '\n' || *form == '\r')) form++;
    if (!*form) return 0;
    ll_reading *rs = NULL;
    size_t n = 0;
    int rc = lang->ops && lang->ops->tag_word ? lang->ops->tag_word(lang, form, &rs, &n)
                                              : ll_tagger_tag_word(&lang->tagger, form, &rs, &n);
    if (rc != 0) return 0;
    int known = 0;
    for (size_t i = 0; i < n; i++) {
        if ((rs[i].pos && *rs[i].pos) || (rs[i].lemma && *rs[i].lemma)) {
            known = 1;
            break;
        }
    }
    ll_readings_free(rs, n);
    return known;
}

static int match_ref_alternatives(const ll_match_ref *ref, ll_token *tokens, int n_tokens,
                                  const int *positions, int n_positions, int first_match,
                                  const ll_synth_dict *synth, ll_language *lang, int suppress,
                                  ll_strvec *out) {
    if (!ref) {
        ll_strvec_push(out, "");
        return 0;
    }
    int j = ref->no - 1;
    if (j < 0) {
        ll_strvec_push(out, "");
        return 0;
    }
    int idx = -1;
    if (j < n_positions) {
        if (positions[j] == 0) {
            ll_strvec_push(out, "");
            return 0;
        }
        idx = token_index_for_pt(positions, n_positions, first_match, j);
    } else {
        int rep = 0;
        for (int p = 0; p < n_positions; p++) rep += positions[p];
        idx = first_match + rep - 1;
    }
    if (idx < 0 || idx >= n_tokens) {
        ll_strvec_push(out, "");
        return 0;
    }
    ll_token *tok = &tokens[idx];
    int eff_suppress = suppress || ref->suppress_misspelled;
    ll_strvec forms = {0};
    if (ref->postag && *ref->postag) {
        ll_eval_postag_match(tok, ref, synth, &forms);
        if (forms.n == 0) {
            const char *fb = (ref->lemma && *ref->lemma) ? ref->lemma : tok->text;
            size_t fl = strlen(fb);
            char *s = (char *)malloc(fl + 3);
            sprintf(s, "(%s)", fb);
            ll_strvec_push_owned(&forms, s);
        }
    } else if (ref->lemma && *ref->lemma) {
        ll_strvec_push(&forms, ref->lemma);
    } else {
        char *base;
        if (ref->has_regexp && ref->regex_re)
            base = ll_regex_replace_all(ref->regex_re, tok->text, ref->regex_replace);
        else
            base = strdup(tok->text);
        ll_strvec_push_owned(&forms, base);
    }
    for (size_t i = 0; i < forms.n; i++) {
        char *c = ll_convert_case(forms.items[i], tok->text, ref->case_conversion);
        free(forms.items[i]);
        forms.items[i] = c;
    }
    if (eff_suppress) {
        for (size_t i = 0; i < forms.n; i++) {
            if (!spelling_known(lang, forms.items[i])) {
                free(forms.items[i]);
                forms.items[i] = strdup(LL_MISTAKE);
            }
        }
    }
    if (ref->include_skipped && *ref->include_skipped && strcmp(ref->include_skipped, "none") != 0) {
        int next_matched = idx + 1;
        if (j + 1 < n_positions) {
            int rep = 0;
            for (int l = 0; l <= j && l < n_positions; l++) rep += positions[l];
            next_matched = first_match + rep + positions[j + 1] - 1;
        }
        if (next_matched > n_tokens) next_matched = n_tokens;
        sbuf skipped = {0};
        int following = strcmp(ref->include_skipped, "following") == 0;
        for (int k = idx + 1; k < next_matched; k++) {
            if (tokens[k].whitespace_before && !(k == idx + 1 && following)) sbuf_addc(&skipped, ' ');
            sbuf_add(&skipped, tokens[k].text);
        }
        if (following) {
            ll_strvec_free(&forms);
            ll_strvec_push_owned(&forms, skipped.data ? skipped.data : strdup(""));
        } else if (skipped.len > 0) {
            for (size_t i = 0; i < forms.n; i++) {
                size_t ol = strlen(forms.items[i]);
                char *ns = (char *)realloc(forms.items[i], ol + skipped.len + 1);
                memcpy(ns + ol, skipped.data, skipped.len + 1);
                forms.items[i] = ns;
            }
            free(skipped.data);
        } else {
            free(skipped.data);
        }
    }
    for (size_t i = 0; i < forms.n; i++) {
        ll_strvec_push_owned(out, forms.items[i]);
        forms.items[i] = NULL;
    }
    ll_strvec_free(&forms);
    return 0;
}

static int render_items(ll_tpl_item *items, size_t n_items, ll_token *tokens, int n_tokens,
                        const int *positions, int n_positions, int first_match,
                        const ll_synth_dict *synth, ll_language *lang, int suppress, ll_strvec *out);

static int render_items(ll_tpl_item *items, size_t n_items, ll_token *tokens, int n_tokens,
                        const int *positions, int n_positions, int first_match,
                        const ll_synth_dict *synth, ll_language *lang, int suppress, ll_strvec *out) {
    ll_strvec cur = {0};
    ll_strvec_push(&cur, "");
    int strip_next_leading_space = 0;
    for (size_t i = 0; i < n_items; i++) {
        ll_tpl_item *it = &items[i];
        ll_strvec alts = {0};
        if (it->kind == LL_TPL_TEXT) {
            int at_start = (cur.n == 1 && cur.items[0][0] == '\0');
            char *s = apply_backrefs(it->text, tokens, n_tokens, positions, n_positions, first_match, at_start,
                                     i + 1 < n_items);
            if (s && strip_next_leading_space && s[0] == ' ')
                memmove(s, s + 1, strlen(s));
            strip_next_leading_space = 0;
            ll_strvec_push_owned(&alts, s ? s : strdup(""));
        } else if (it->kind == LL_TPL_MATCH) {
            match_ref_alternatives(it->match, tokens, n_tokens, positions, n_positions, first_match,
                                   synth, lang, suppress, &alts);
        } else if (it->kind == LL_TPL_SUGGESTION) {
            render_items(it->children, it->n_children, tokens, n_tokens, positions, n_positions,
                         first_match, synth, lang, suppress || it->suppress, &alts);
        }
        if (alts.n == 0) {
            ll_strvec_free(&cur);
            return 0;
        }
        if (it->kind == LL_TPL_MATCH && alts.n == 1 && alts.items[0] && alts.items[0][0] == '\0') {
            /* LanguageTool PatternRuleMatcher.concatWithoutExtraSpace: an optional
             * token that rendered empty must not leave a double space. */
            int right_known = 0, right_ok = 0, right_space = 0;
            for (size_t k = i + 1; k < n_items; k++) {
                if (items[k].kind == LL_TPL_TEXT && items[k].text && *items[k].text) {
                    char c = items[k].text[0];
                    right_known = 1;
                    right_space = (c == ' ');
                    right_ok = (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ',' ||
                                c == ':' || c == ';' || c == '.' || c == '!' || c == '?');
                    break;
                }
                if (items[k].kind == LL_TPL_MATCH || items[k].kind == LL_TPL_SUGGESTION) break;
            }
            if (!right_known && i + 1 >= n_items) right_ok = 1;
            int cur_empty = (cur.n == 1 && cur.items[0][0] == '\0');
            if (cur_empty && right_known && right_space) {
                /* leftSide ends with "<suggestion>" in LanguageTool:
                 * concatWithoutExtraSpace drops the leading space on the right. */
                strip_next_leading_space = 1;
            } else if (right_ok) {
                for (size_t b = 0; b < cur.n; b++) {
                    size_t cl = strlen(cur.items[b]);
                    if (cl > 0 && cur.items[b][cl - 1] == ' ') cur.items[b][cl - 1] = '\0';
                }
            }
        }
        ll_strvec next = {0};
        for (size_t b = 0; b < cur.n; b++) {
            for (size_t a = 0; a < alts.n; a++) {
                size_t l1 = strlen(cur.items[b]), l2 = strlen(alts.items[a]);
                char *s = (char *)malloc(l1 + l2 + 1);
                if (!s) continue;
                memcpy(s, cur.items[b], l1);
                memcpy(s + l1, alts.items[a], l2 + 1);
                ll_strvec_push_owned(&next, s);
            }
        }
        ll_strvec_free(&cur);
        ll_strvec_free(&alts);
        cur = next;
    }
    for (size_t i = 0; i < cur.n; i++) {
        ll_strvec_push_owned(out, cur.items[i]);
        cur.items[i] = NULL;
    }
    ll_strvec_free(&cur);
    return 0;
}

static int template_has_converting_match(const ll_tpl_item *items, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (items[i].kind == LL_TPL_MATCH && items[i].match) {
            const char *cc = items[i].match->case_conversion;
            if (cc && *cc && strcmp(cc, "none") != 0) return 1;
        }
        if (items[i].kind == LL_TPL_SUGGESTION &&
            template_has_converting_match(items[i].children, items[i].n_children))
            return 1;
    }
    return 0;
}

static int first_suggestion_starts_with_placeholder(const ll_tpl_item *items, size_t n) {
    if (n == 0) return 0;
    if (items[0].kind == LL_TPL_MATCH) return 1;
    if (items[0].kind == LL_TPL_TEXT && items[0].text) {
        const char *t = items[0].text;
        if (t[0] == '\\' && t[1] >= '0' && t[1] <= '9') return 1;
    }
    return 0;
}

/* PatternRuleMatcher.matchPreservesCase(), evaluated for the suggestions inside
 * the message and for those outside of it: a case-converting <match> in any
 * suggestion disables the default uppercasing when the first suggestion starts
 * with a reference. */
static int match_preserves_case(ll_rule *rule) {
    const ll_tpl_item *first = NULL;
    int converts = 0;
    for (size_t i = 0; i < rule->message.n_items; i++) {
        const ll_tpl_item *it = &rule->message.items[i];
        if (it->kind != LL_TPL_SUGGESTION) continue;
        if (!first) first = it;
        converts |= template_has_converting_match(it->children, it->n_children);
    }
    if (converts && first_suggestion_starts_with_placeholder(first->children, first->n_children)) return 0;
    converts = 0;
    for (size_t i = 0; i < rule->n_suggests; i++)
        converts |= template_has_converting_match(rule->suggests[i].items, rule->suggests[i].n_items);
    return !(converts && first_suggestion_starts_with_placeholder(rule->suggests[0].items,
                                                                  rule->suggests[0].n_items));
}

static int has_mistake(const char *s) { return s && strstr(s, LL_MISTAKE) != NULL; }

static void valid_suggestions(const ll_strvec *alts, ll_strvec *out) {
    for (size_t i = 0; i < alts->n; i++) {
        if (!has_mistake(alts->items[i])) ll_strvec_push(out, alts->items[i]);
    }
}

static const char *first_non_mistake(const ll_strvec *alts) {
    for (size_t i = 0; i < alts->n; i++)
        if (!has_mistake(alts->items[i])) return alts->items[i];
    return NULL;
}

static char *render_message_and_suggestions(ll_rule *rule, ll_token *tokens, int n_tokens,
                                            const int *positions, int n_positions, int first_match,
                                            const ll_synth_dict *synth, ll_language *lang,
                                            ll_strvec *suggestions, int *preserves_case) {
    sbuf msg = {0};
    sbuf_reserve(&msg, 16);
    msg.data[0] = '\0';
    *preserves_case = match_preserves_case(rule);
    int rule_suppress = rule->suppress_misspelled;
    for (size_t i = 0; i < rule->message.n_items; i++) {
        ll_tpl_item *it = &rule->message.items[i];
        if (it->kind == LL_TPL_TEXT) {
            char *s = apply_backrefs(it->text, tokens, n_tokens, positions, n_positions, first_match, 0, 0);
            if (s) {
                sbuf_add(&msg, s);
                free(s);
            }
        } else if (it->kind == LL_TPL_MATCH) {
            ll_strvec alts = {0};
            match_ref_alternatives(it->match, tokens, n_tokens, positions, n_positions, first_match,
                                   synth, lang, rule_suppress, &alts);
            const char *s = first_non_mistake(&alts);
            if (s) sbuf_add(&msg, s);
            ll_strvec_free(&alts);
        } else if (it->kind == LL_TPL_SUGGESTION) {
            ll_strvec alts = {0};
            render_items(it->children, it->n_children, tokens, n_tokens, positions, n_positions,
                         first_match, synth, lang, rule_suppress || it->suppress, &alts);
            ll_strvec valid = {0};
            valid_suggestions(&alts, &valid);
            if (valid.n > 0) {
                sbuf_add(&msg, valid.items[0]);
                for (size_t k = 0; k < valid.n; k++) ll_strvec_push(suggestions, valid.items[k]);
            }
            ll_strvec_free(&valid);
            ll_strvec_free(&alts);
        }
    }
    for (size_t i = 0; i < rule->n_suggests; i++) {
        ll_strvec alts = {0};
        render_items(rule->suggests[i].items, rule->suggests[i].n_items, tokens, n_tokens,
                     positions, n_positions, first_match, synth, lang,
                     rule_suppress || rule->suggests[i].suppress_misspelled, &alts);
        valid_suggestions(&alts, suggestions);
        ll_strvec_free(&alts);
    }
    return sbuf_take(&msg);
}

static char *render_short(ll_rule *rule, ll_token *tokens, int n_tokens, const int *positions,
                          int n_positions, int first_match, const ll_synth_dict *synth,
                          ll_language *lang) {
    if (rule->short_msg.n_items == 0) return strdup("");
    sbuf sb = {0};
    sbuf_reserve(&sb, 16);
    sb.data[0] = '\0';
    for (size_t i = 0; i < rule->short_msg.n_items; i++) {
        ll_tpl_item *it = &rule->short_msg.items[i];
        if (it->kind == LL_TPL_TEXT) {
            char *s = apply_backrefs(it->text, tokens, n_tokens, positions, n_positions, first_match, 0, 0);
            if (s) {
                sbuf_add(&sb, s);
                free(s);
            }
        } else if (it->kind == LL_TPL_MATCH) {
            ll_strvec alts = {0};
            match_ref_alternatives(it->match, tokens, n_tokens, positions, n_positions, first_match,
                                   synth, lang, 0, &alts);
            const char *s = first_non_mistake(&alts);
            if (s) sbuf_add(&sb, s);
            ll_strvec_free(&alts);
        } else if (it->kind == LL_TPL_SUGGESTION) {
            ll_strvec alts = {0};
            render_items(it->children, it->n_children, tokens, n_tokens, positions, n_positions,
                         first_match, synth, lang, it->suppress, &alts);
            const char *s = first_non_mistake(&alts);
            if (s) sbuf_add(&sb, s);
            ll_strvec_free(&alts);
        }
    }
    return sbuf_take(&sb);
}

static unsigned char *immunize_rule_antipatterns_on(ll_rule *rule, ll_token *anti_tokens,
                                                    size_t n_anti_tokens, ll_token *target_tokens,
                                                    size_t n_target_tokens, const ll_match_opts *opts) {
    if (rule->n_anti == 0 || n_target_tokens == 0) return NULL;
    unsigned char *save = (unsigned char *)malloc(n_target_tokens);
    if (!save) return NULL;
    for (size_t i = 0; i < n_target_tokens; i++) save[i] = (unsigned char)target_tokens[i].immunized;
    ll_match_opts anti_opts = *opts;
    anti_opts.check_immunized = 0;
    for (size_t i = 0; i < rule->n_anti; i++) {
        ll_raw_match_vec ams = {0};
        if (ll_pattern_match(rule->anti_patterns[i], anti_tokens, n_anti_tokens, &anti_opts, &ams) != 0)
            continue;
        for (size_t k = 0; k < ams.n; k++) {
            ll_raw_match *am = &ams.items[k];
            int af = am->first_marker != -1 ? am->first_marker : am->first_match;
            int al = am->first_marker != -1 ? am->last_marker : am->last_match;
            if (af < 0 || al < 0 || af >= (int)n_target_tokens || al >= (int)n_target_tokens) continue;
            for (int ti = af; ti <= al; ti++) target_tokens[ti].immunized = 1;
        }
        free(ams.items);
    }
    return save;
}

static int inline_suggestion_starts_with(ll_rule *rule, ll_token *tokens, int n_tokens,
                                         const int *positions, int n_positions, int first_match,
                                         const ll_synth_dict *synth, ll_language *lang, const char *prefix) {
    for (size_t i = 0; i < rule->message.n_items; i++) {
        ll_tpl_item *it = &rule->message.items[i];
        if (it->kind != LL_TPL_SUGGESTION) continue;
        ll_strvec alts = {0};
        render_items(it->children, it->n_children, tokens, n_tokens, positions, n_positions,
                     first_match, synth, lang, rule->suppress_misspelled || it->suppress, &alts);
        for (size_t k = 0; k < alts.n; k++) {
            if (!has_mistake(alts.items[k]) && strncmp(alts.items[k], prefix, strlen(prefix)) == 0) {
                ll_strvec_free(&alts);
                return 1;
            }
        }
        ll_strvec_free(&alts);
    }
    return 0;
}

void ll_rule_match_free_one(ll_rule_match *rm) {
    free(rm->rule_id);
    free(rm->url);
    free(rm->message);
    free(rm->short_message);
    for (size_t i = 0; i < rm->n_suggestions; i++) free(rm->suggestions[i]);
    free(rm->suggestions);
    memset(rm, 0, sizeof(*rm));
}

static int build_match(ll_rule *rule, const ll_pattern *pat, ll_token *tokens, int n_tokens,
                       const ll_raw_match *m, const ll_synth_dict *synth, ll_language *lang,
                       ll_arena *scratch, ll_regex_pool *temp_pool, ll_rule_match *out) {
    ll_strvec suggestions = {0};
    int preserves_case = 1;
    char *msg = render_message_and_suggestions(rule, tokens, n_tokens, m->positions, m->n_positions,
                                               m->first_match, synth, lang, &suggestions,
                                               &preserves_case);
    char *short_msg = render_short(rule, tokens, n_tokens, m->positions, m->n_positions,
                                   m->first_match, synth, lang);
    int first_marker = m->first_marker != -1 ? m->first_marker : m->first_match;
    int last_marker = m->last_marker != -1 ? m->last_marker : m->last_match;
    size_t from = tokens[first_marker].start;
    size_t to = tokens[last_marker].end;
    if (first_marker >= 1) {
        int comma = 0;
        for (size_t i = 0; i < suggestions.n; i++)
            if (suggestions.items[i][0] == ',') comma = 1;
        if (!comma)
            comma = inline_suggestion_starts_with(rule, tokens, n_tokens, m->positions,
                                                  m->n_positions, m->first_match, synth, lang, ",");
        if (comma) from = tokens[first_marker - 1].end;
    }
    if (from >= to) {
        free(msg);
        free(short_msg);
        ll_strvec_free(&suggestions);
        return 0;
    }
    int idx = first_marker;
    ll_token *first_tok = &tokens[idx];
    ll_strvec input_tokens = {0};
    for (int i = idx; i <= m->last_match && i < n_tokens; i++) ll_strvec_push(&input_tokens, tokens[i].text);
    size_t flen = strlen(first_tok->text);
    size_t flen_no_apos = 0;
    for (size_t i = 0; i < flen; i++)
        if (first_tok->text[i] != '\'') flen_no_apos++;
    int all_upper = is_all_uppercase_list(&input_tokens) &&
                    (flen_no_apos > 1 || m->last_match > idx) && preserves_case;
    const ll_token *case_tok = first_tok;
    int case_idx = idx;
    if (pat && m->first_marker >= 0 && m->first_marker > m->first_match) {
        int kfirst = -1;
        for (size_t k = 0; k < pat->n_tokens; k++) {
            if (pat->tokens[k]->inside_marker) { kfirst = (int)k; break; }
        }
        if (kfirst >= 0 && (size_t)kfirst < (size_t)m->n_positions &&
            pat->tokens[kfirst]->min_occ == 0 && m->positions[kfirst] == 0 &&
            m->first_marker > 0) {
            case_idx = m->first_marker - 1;
            case_tok = &tokens[case_idx];
        }
    }
    int starts_upper = ll_starts_with_uppercase(case_tok->text) && preserves_case;
    if (case_tok->sent_start && case_idx + 1 < n_tokens)
        starts_upper = ll_starts_with_uppercase(tokens[case_idx + 1].text);
    ll_strvec_free(&input_tokens);
    sbuf orig = {0};
    for (int i = first_marker; i <= last_marker; i++) {
        if (i > first_marker) sbuf_addc(&orig, ' ');
        sbuf_add(&orig, tokens[i].text);
    }
    char *orig_err = sbuf_take(&orig);
    ll_strvec adjusted = {0};
    for (size_t i = 0; i < suggestions.n; i++) {
        char *s = suggestions.items[i];
        char *ns = NULL;
        if (all_upper && !(ll_is_mixed_case_word(s) && !strchr(s, ' '))) {
            char *up_orig = ll_utf8_toupper(orig_err);
            char *up_s = ll_utf8_toupper(s);
            /* LanguageTool keeps the original suggestion when uppercasing it
             * would make it identical to the error text (e.g. "60 m2" for
             * "60 M2"). */
            if (!up_orig || !up_s || strcmp(up_s, up_orig) != 0) ns = up_s;
            else free(up_s);
            free(up_orig);
        } else if (starts_upper) {
            ns = ll_utf8_upper_first(s);
        }
        char *final = ns ? ns : strdup(s);
        int dup = 0;
        for (size_t k = 0; k < adjusted.n; k++)
            if (strcmp(adjusted.items[k], final) == 0) {
                dup = 1;
                break;
            }
        if (dup)
            free(final);
        else
            ll_strvec_push_owned(&adjusted, final);
    }
    free(orig_err);
    ll_strvec_free(&suggestions);
    if (rule->suppress_misspelled && adjusted.n == 0) {
        free(msg);
        free(short_msg);
        ll_strvec_free(&adjusted);
        return 0;
    }
    (void)scratch;
    (void)temp_pool;
    out->rule = rule;
    out->from = from;
    out->to = to;
    out->message = msg;
    out->short_message = short_msg;
    out->suggestions = adjusted.items;
    out->n_suggestions = adjusted.n;
    return 1;
}

static int rm_vec_push(ll_rule_match_vec *v, const ll_rule_match *m) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 8;
        ll_rule_match *ni = (ll_rule_match *)realloc(v->items, nc * sizeof(ll_rule_match));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    v->items[v->n++] = *m;
    return 0;
}

void ll_rule_match_vec_free(ll_rule_match_vec *v) {
    if (!v) return;
    for (size_t i = 0; i < v->n; i++) ll_rule_match_free_one(&v->items[i]);
    free(v->items);
    v->items = NULL;
    v->n = v->cap = 0;
}

static int cmp_rm(const void *a, const void *b) {
    const ll_rule_match *x = (const ll_rule_match *)a, *y = (const ll_rule_match *)b;
    if (x->from != y->from) return (x->from > y->from) - (x->from < y->from);
    if (x->to != y->to) return (x->to < y->to) - (x->to > y->to); /* longer first */
    return 0;
}

static void filter_contained_matches(ll_rule_match_vec *v) {
    if (v->n < 2) return;
    qsort(v->items, v->n, sizeof(ll_rule_match), cmp_rm);
    size_t w = 0;
    for (size_t i = 0; i < v->n; i++) {
        int contained = 0;
        for (size_t k = 0; k < w; k++) {
            if (v->items[k].from <= v->items[i].from && v->items[k].to >= v->items[i].to) {
                contained = 1;
                break;
            }
        }
        if (contained) {
            ll_rule_match_free_one(&v->items[i]);
        } else {
            if (w != i) v->items[w] = v->items[i];
            w++;
        }
    }
    v->n = w;
}

/* ------------------------------------------------------------------ */
/* <regexp> rules (RegexPatternRule)                                  */
/* ------------------------------------------------------------------ */

static char *regexp_backref_text(const char *txt, const char *subj, PCRE2_SIZE *ov, int rc) {
    if (!txt) return strdup("");
    if (!strchr(txt, '\\')) return strdup(txt);
    sbuf out = {0};
    if (sbuf_reserve(&out, strlen(txt) + 8) != 0) return NULL;
    out.data[0] = '\0';
    size_t len = strlen(txt);
    for (size_t i = 0; i < len;) {
        if (txt[i] == '\\' && i + 1 < len && txt[i + 1] >= '0' && txt[i + 1] <= '9') {
            size_t j = i + 1;
            long g = 0;
            while (j < len && txt[j] >= '0' && txt[j] <= '9') {
                g = g * 10 + (txt[j] - '0');
                j++;
            }
            if (g >= 0 && g < rc && ov[2 * g] != PCRE2_UNSET && ov[2 * g + 1] != PCRE2_UNSET)
                sbuf_add_n(&out, subj + ov[2 * g], (size_t)(ov[2 * g + 1] - ov[2 * g]));
            i = j;
            continue;
        }
        sbuf_addc(&out, txt[i++]);
    }
    return sbuf_take(&out);
}

static void regexp_render_items(ll_tpl_item *items, size_t n, const char *subj, PCRE2_SIZE *ov, int rc,
                                sbuf *msg, ll_strvec *suggestions) {
    for (size_t i = 0; i < n; i++) {
        ll_tpl_item *it = &items[i];
        if (it->kind == LL_TPL_TEXT) {
            char *s = regexp_backref_text(it->text, subj, ov, rc);
            if (s) {
                if (msg) sbuf_add(msg, s);
                free(s);
            }
        } else if (it->kind == LL_TPL_SUGGESTION) {
            sbuf tmp = {0};
            if (sbuf_reserve(&tmp, 16) == 0) {
                tmp.data[0] = '\0';
                ll_strvec nested = {0};
                regexp_render_items(it->children, it->n_children, subj, ov, rc, &tmp, &nested);
                const char *s = tmp.data ? tmp.data : "";
                if (*s) {
                    if (msg) sbuf_add(msg, s);
                    if (suggestions) ll_strvec_push(suggestions, s);
                }
                ll_strvec_free(&nested);
                free(tmp.data);
            }
        } else if (it->kind == LL_TPL_MATCH) {
            const ll_match_ref *ref = it->match;
            if (!ref) continue;
            int g = ref->no;
            int valid = g >= 0 && g < rc && ov[2 * g] != PCRE2_UNSET && ov[2 * g + 1] != PCRE2_UNSET;
            char *val = valid ? strndup(subj + ov[2 * g], (size_t)(ov[2 * g + 1] - ov[2 * g])) : strdup("");
            if (!val) continue;
            if (ref->regex_re) {
                char *rep = ll_regex_replace_first(ref->regex_re, val, ref->regex_replace ? ref->regex_replace : "");
                if (rep) {
                    free(val);
                    val = rep;
                }
            }
            if (ref->case_conversion && *ref->case_conversion) {
                char *cv = ll_convert_case(val, val, ref->case_conversion);
                if (cv) {
                    free(val);
                    val = cv;
                }
            }
            if (msg) sbuf_add(msg, val);
            free(val);
        }
    }
}

static void match_regexp_rule(ll_rule *rule, const ll_token *tokens, size_t n_tokens,
                              const char *text, ll_language *lang, ll_rule_match_vec *out) {
    if (!rule->regexp_re || !rule->regexp_re->code || !text || n_tokens == 0) return;
    size_t sent_start = tokens[0].sent_text_start;
    size_t sent_end = tokens[0].sent_text_end;
    if (sent_end < sent_start) {
        sent_start = tokens[0].start;
        sent_end = tokens[n_tokens - 1].end;
    }
    if (sent_end < sent_start) return;
    const char *subj = text + sent_start;
    size_t slen = sent_end - sent_start;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(rule->regexp_re->code, NULL);
    if (!md) return;
    size_t pos = 0;
    while (pos <= slen) {
        int rc = ll_regex_search(rule->regexp_re, subj, slen, pos, md);
        if (rc < 0) break;
        PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
        size_t mstart = (size_t)ov[0];
        size_t mend = (size_t)ov[1];
        int mark = rule->regexp_mark;
        int valid_mark = mark >= 0 && mark < rc && ov[2 * mark] != PCRE2_UNSET &&
                         ov[2 * mark + 1] != PCRE2_UNSET;
        if (valid_mark) {
            size_t mark_start = (size_t)ov[2 * mark];
            size_t mark_end = (size_t)ov[2 * mark + 1];
            if (mark_end > mark_start) {
                ll_strvec suggestions = {0};
                sbuf msg_sb = {0};
                if (sbuf_reserve(&msg_sb, 32) == 0) {
                    msg_sb.data[0] = '\0';
                    regexp_render_items(rule->message.items, rule->message.n_items, subj, ov, rc,
                                        &msg_sb, &suggestions);
                    char *msg = sbuf_take(&msg_sb);
                    sbuf short_sb = {0};
                    char *short_msg = NULL;
                    if (rule->short_msg.n_items > 0 && sbuf_reserve(&short_sb, 16) == 0) {
                        short_sb.data[0] = '\0';
                        regexp_render_items(rule->short_msg.items, rule->short_msg.n_items, subj, ov, rc,
                                            &short_sb, NULL);
                        short_msg = sbuf_take(&short_sb);
                    } else {
                        short_msg = strdup("");
                    }
                    for (size_t si = 0; si < rule->n_suggests; si++) {
                        sbuf sug_sb = {0};
                        if (sbuf_reserve(&sug_sb, 16) == 0) {
                            sug_sb.data[0] = '\0';
                            regexp_render_items(rule->suggests[si].items, rule->suggests[si].n_items,
                                                subj, ov, rc, &sug_sb, &suggestions);
                            char *s = sbuf_take(&sug_sb);
                            ll_strvec_push_owned(&suggestions, s);
                        }
                    }
                    int starts_upper = (mstart == 0 && mark_start < slen &&
                                        ll_utf8_is_upper((uint32_t)(unsigned char)subj[mark_start]));
                    /* Determine uppercase first codepoint properly. */
                    if (mstart == 0 && mark_start < slen) {
                        uint32_t cp = 0;
                        ll_utf8_decode(subj + mark_start, &cp);
                        starts_upper = ll_utf8_is_upper(cp);
                    }
                    if (starts_upper) {
                        for (size_t si = 0; si < suggestions.n; si++) {
                            char *u = ll_utf8_upper_first(suggestions.items[si]);
                            if (u) {
                                free(suggestions.items[si]);
                                suggestions.items[si] = u;
                            }
                        }
                    }
                    /* Deduplicate suggestions preserving order. */
                    {
                        size_t w = 0;
                        for (size_t si = 0; si < suggestions.n; si++) {
                            int dup = 0;
                            for (size_t k = 0; k < w; k++)
                                if (strcmp(suggestions.items[k], suggestions.items[si]) == 0) {
                                    dup = 1;
                                    break;
                                }
                            if (dup) free(suggestions.items[si]);
                            else suggestions.items[w++] = suggestions.items[si];
                        }
                        suggestions.n = w;
                    }
                    ll_rule_match rm;
                    memset(&rm, 0, sizeof(rm));
                    rm.rule = rule;
                    rm.from = sent_start + mark_start;
                    rm.to = sent_start + mark_end;
                    rm.message = msg;
                    rm.short_message = short_msg;
                    rm.suggestions = suggestions.items;
                    rm.n_suggestions = suggestions.n;
                    if (rule->has_filter &&
                        !ll_rule_apply_filter(rule, (ll_token *)tokens, n_tokens, text, NULL, &rm, lang)) {
                        ll_rule_match_free_one(&rm);
                    } else {
                        rm_vec_push(out, &rm);
                    }
                }
            }
        }
        if (mend > mstart) pos = mend;
        else pos = mstart + 1;
    }
    pcre2_match_data_free(md);
}

static void match_one_pattern(ll_rule *rule, ll_pattern *pattern, ll_token *tokens, size_t n_tokens, const char *text,
                              ll_language *lang, ll_match_opts *opts, const uint64_t *start_mask, size_t mask_words,
                              ll_rule_match_vec *out) {
    ll_raw_match_vec raws = {0};
    int rc = start_mask ? ll_pattern_match_masked(pattern, tokens, n_tokens, opts, &raws, start_mask, mask_words)
                        : ll_pattern_match(pattern, tokens, n_tokens, opts, &raws);
    if (rc != 0) return;
    for (size_t i = 0; i < raws.n; i++) {
        ll_raw_match *m = &raws.items[i];
        ll_rule_match rm;
        memset(&rm, 0, sizeof(rm));
        if (!build_match(rule, pattern, tokens, (int)n_tokens, m, opts->synth, lang, opts->scratch, opts->temp_pool,
                         &rm))
            continue;
        if (ll_rule_apply_filter(rule, tokens, n_tokens, text, m, &rm, lang)) rm_vec_push(out, &rm);
        else ll_rule_match_free_one(&rm);
    }
    free(raws.items);
}

int ll_rule_match_sentence_ex_masked(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                                     ll_token *pre_tokens, size_t n_pre_tokens,
                                     const char *text, ll_language *lang, ll_rule_match_vec *out,
                                     const uint64_t *start_mask, size_t mask_words) {
    memset(out, 0, sizeof(*out));
    if (!rule || (rule->unsupported && *rule->unsupported)) return 0;
    if (rule->is_regexp_rule) {
        match_regexp_rule(rule, tokens, n_tokens, text, lang, out);
        filter_contained_matches(out);
        return 0;
    }
    if (rule->n_patterns == 0) return 0;
    ll_token *post_tokens = tokens;
    size_t post_n = n_tokens;
    if (rule->raw_pos && pre_tokens && n_pre_tokens == n_tokens) {
        tokens = pre_tokens;
        n_tokens = n_pre_tokens;
    }
    const ll_synth_dict *synth = &lang->synth;
    const ll_unifier_config *unifier = &lang->grammar.unifier;
    ll_arena scratch;
    ll_arena_init(&scratch);
    ll_regex_pool temp_pool = {0};
    ll_match_opts opts;
    memset(&opts, 0, sizeof(opts));
    opts.check_immunized = 1;
    opts.unifier = unifier;
    opts.synth = synth;
    opts.tagger = &lang->tagger;
    opts.scratch = &scratch;
    opts.temp_pool = &temp_pool;
    unsigned char *saved_immunized = NULL;
    for (size_t pi = 0; pi < rule->n_patterns; pi++) {
        ll_rule_match_vec found = {0};
        match_one_pattern(rule, rule->patterns[pi], tokens, n_tokens, text, lang, &opts, start_mask, mask_words,
                          &found);
        /* As in PatternRule.checkForAntiPatterns(): the antipatterns only matter if there is
         * a match without them, because immunized tokens also hide scope="next" exceptions. */
        if (found.n > 0 && rule->n_anti > 0) {
            if (!saved_immunized)
                saved_immunized = immunize_rule_antipatterns_on(rule, post_tokens, post_n, tokens, n_tokens, &opts);
            ll_rule_match_vec_free(&found);
            memset(&found, 0, sizeof(found));
            match_one_pattern(rule, rule->patterns[pi], tokens, n_tokens, text, lang, &opts, start_mask, mask_words,
                              &found);
        }
        for (size_t k = 0; k < found.n; k++) rm_vec_push(out, &found.items[k]);
        free(found.items);
    }
    if (saved_immunized) {
        for (size_t i = 0; i < n_tokens; i++) tokens[i].immunized = saved_immunized[i];
        free(saved_immunized);
    }
    ll_arena_free(&scratch);
    ll_regex_pool_free(&temp_pool);
    filter_contained_matches(out);
    return 0;
}

int ll_rule_match_sentence_ex(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                              ll_token *pre_tokens, size_t n_pre_tokens,
                              const char *text, ll_language *lang, ll_rule_match_vec *out) {
    return ll_rule_match_sentence_ex_masked(rule, tokens, n_tokens, pre_tokens, n_pre_tokens,
                                            text, lang, out, NULL, 0);
}

int ll_rule_match_sentence(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                           const char *text, ll_language *lang, ll_rule_match_vec *out) {
    return ll_rule_match_sentence_ex(rule, tokens, n_tokens, NULL, 0, text, lang, out);
}
