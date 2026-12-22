#include "core/internal.h"
#include "core/filter_util.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Native AbstractCompoundRule: ES_COMPOUNDS, EN_COMPOUNDS, SK_COMPOUNDS,
 * RO_COMPOUND, PT_COMPOUNDS_POST_REFORM, PT_COMPOUNDS_PRE_REFORM and
 * PT_COLOUR_HYPHENATION, DE_COMPOUNDS, CA_COMPOUNDS. */

typedef enum { COMP_ES, COMP_EN, COMP_SK, COMP_RO, COMP_FR, COMP_PT, COMP_PT_POST, COMP_DE,
               COMP_DE_SWISS, COMP_CA } compound_kind;

static int comp_tok_is_sent_start(const ll_token *t) {
    if (!t) return 0;
    if (t->sent_start) return 1;
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].pos && strcmp(t->readings[i].pos, "SENT_START") == 0) return 1;
    return 0;
}

typedef struct {
    compound_kind kind;
    const char *with_hyphen;
    const char *without_hyphen;
    const char *with_or_without;
    const char *short_desc;
    const char *desc;
    ll_strmap incorrect;       /* normalized phrase -> (void*)1 */
    ll_strmap joined;          /* joinedSuggestion */
    ll_strmap joined_lower;    /* joinedLowerCaseSuggestion */
    ll_strmap dash;            /* dashSuggestion */
    int has_digit_patterns;
} compound_data;

static void compound_data_free(void *p) {
    compound_data *d = (compound_data *)p;
    if (!d) return;
    ll_strmap_free(&d->incorrect, NULL);
    ll_strmap_free(&d->joined, NULL);
    ll_strmap_free(&d->joined_lower, NULL);
    ll_strmap_free(&d->dash, NULL);
    free(d);
}

static char *join_path3(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static int map_add(ll_strmap *m, const char *key) {
    return ll_strmap_put(m, key, (void *)1, NULL);
}

static char *trim_java(const char *s) {
    while (*s && (unsigned char)*s <= ' ') s++;
    size_t l = strlen(s);
    while (l > 0 && (unsigned char)s[l - 1] <= ' ') l--;
    return strndup(s, l);
}

static int load_compound_file(compound_data *d, const char *data_dir, const char *rel) {
    char *path = join_path3(data_dir, rel);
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
        if (rl == 0 || raw[0] == '#') continue;
        char *hash = strchr(raw, '#');
        if (hash) *hash = '\0';
        char *line = trim_java(raw);
        if (!line) continue;
        if (!*line) {
            free(line);
            continue;
        }
        for (char *p = line; *p; p++)
            if (*p == '-') *p = ' ';
        size_t l = strlen(line);
        /* suffix handling */
        int add_joined = 0, add_dash = 0, add_joined_lower = 0;
        if (l > 0 && line[l - 1] == '+') {
            line[--l] = '\0';
            add_joined = 1;
        } else if (l > 0 && line[l - 1] == '*') {
            line[--l] = '\0';
            add_dash = 1;
        } else if (l > 0 && line[l - 1] == '?') {
            line[--l] = '\0';
            add_joined = 1;
            add_joined_lower = 1;
        } else if (l > 0 && line[l - 1] == '$') {
            line[--l] = '\0';
            add_joined = 1;
            add_dash = 1;
            add_joined_lower = 1;
        } else {
            add_joined = 1;
            add_dash = 1;
        }
        if (l == 0) {
            free(line);
            continue;
        }
        /* Swiss texts may use either spelling. */
        char *swiss = d->kind == COMP_DE_SWISS && strstr(line, "ß")
                          ? ll_str_replace_all(line, "ß", "ss")
                          : NULL;
        const char *keys[2] = {line, swiss};
        for (int k = 0; k < 2 && keys[k]; k++) {
            if (add_joined) map_add(&d->joined, keys[k]);
            if (add_dash) map_add(&d->dash, keys[k]);
            if (add_joined_lower) map_add(&d->joined_lower, keys[k]);
            if (strstr(keys[k], "\\d")) d->has_digit_patterns = 1;
            map_add(&d->incorrect, keys[k]);
        }
        free(swiss);
        free(line);
    }
    free(content);
    return 0;
}

static int is_ascii_space_c(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

/* normalize: trim, replace " - " with " ", replace '-' with ' ', collapse \s+ */
static char *compound_normalize(const char *in) {
    if (!in) return strdup("");
    size_t len = strlen(in);
    size_t a = 0, b = len;
    while (a < b && (unsigned char)in[a] <= ' ') a++;
    while (b > a && (unsigned char)in[b - 1] <= ' ') b--;
    char *out = (char *)malloc(b - a + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = a; i < b;) {
        if (i + 2 < b && in[i] == ' ' && in[i + 1] == '-' && in[i + 2] == ' ') {
            out[o++] = ' ';
            i += 3;
        } else if (in[i] == '-') {
            out[o++] = ' ';
            i++;
        } else {
            out[o++] = in[i++];
        }
    }
    out[o] = '\0';
    /* collapse whitespace runs */
    char *res = (char *)malloc(o + 1);
    if (!res) {
        free(out);
        return NULL;
    }
    size_t r = 0;
    int in_ws = 0;
    for (size_t i = 0; i < o; i++) {
        if (is_ascii_space_c(out[i])) {
            if (!in_ws) {
                res[r++] = ' ';
                in_ws = 1;
            }
        } else {
            res[r++] = out[i];
            in_ws = 0;
        }
    }
    res[r] = '\0';
    free(out);
    /* Not trimmed again: "- word" becomes " word", which no list has. */
    return res;
}

static int str_has_space(const char *s) {
    return s && strchr(s, ' ') != NULL;
}

static int token_is_numeric(const char *s) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        if (!ll_utf8_is_digit(cp)) return 0;
        p += k;
    }
    return 1;
}

static char *replace_digit_runs(const char *s) {
    /* DIGIT = \d+ replaced by literal "\d+" */
    size_t len = strlen(s);
    char *out = (char *)malloc(len * 3 + 8);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        if (s[i] >= '0' && s[i] <= '9') {
            while (i < len && s[i] >= '0' && s[i] <= '9') i++;
            out[o++] = '\\';
            out[o++] = 'd';
            out[o++] = '+';
        } else {
            out[o++] = s[i++];
        }
    }
    out[o] = '\0';
    return out;
}

static int compound_is_all_upper(const char *s) {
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

static int compound_is_not_all_upper(const char *str) {
    if (!str) return 1;
    const char *p = str;
    while (*p) {
        const char *sp = strchr(p, ' ');
        size_t l = sp ? (size_t)(sp - p) : strlen(p);
        char *part = strndup(p, l);
        if (!part) return 1;
        if (strcmp(part, "-") != 0 && compound_is_all_upper(part)) {
            free(part);
            return 0;
        }
        free(part);
        if (!sp) break;
        p = sp + 1;
    }
    return 1;
}

/* Portuguese orthographic reform: a vowel followed by r/s doubles the letter
 * ("ultra som" -> "ultrassom"); both parts need at least two characters. */
static int pt_doubles_letter(const char *prev, size_t prev_len, const char *part, size_t len) {
    if (len < 2 || !strchr("rsRS", part[0])) return 0;
    return prev_len >= 2 && strchr("aeiouAEIOU", prev[prev_len - 1]) != NULL;
}

static char *merge_compound(const char *str, int uncap_mid, int pt_doubling) {
    size_t len = strlen(str);
    char *tmp = (char *)malloc(len + 1);
    if (!tmp) return NULL;
    size_t t = 0;
    for (size_t i = 0; i < len; i++)
        tmp[t++] = str[i] == '-' ? ' ' : str[i];
    tmp[t] = '\0';
    char *out = (char *)malloc(2 * len + 1);
    if (!out) {
        free(tmp);
        return NULL;
    }
    size_t o = 0;
    const char *p = tmp;
    int first = 1;
    const char *prev = "";
    size_t prev_len = 0;
    while (*p) {
        const char *sp = strchr(p, ' ');
        size_t l = sp ? (size_t)(sp - p) : strlen(p);
        if (l > 0) {
            if (!first && pt_doubling && pt_doubles_letter(prev, prev_len, p, l)) {
                /* The added letter is the one that uncapitalizing affects. */
                out[o++] = uncap_mid && p[0] < 'a' ? (char)(p[0] + ('a' - 'A')) : p[0];
                memcpy(out + o, p, l);
                o += l;
            } else if (first) {
                memcpy(out + o, p, l);
                o += l;
                first = 0;
            } else if (uncap_mid) {
                char *part = strndup(p, l);
                if (part) {
                    char *low = ll_utf8_lower_first(part);
                    if (low) {
                        size_t ll = strlen(low);
                        memcpy(out + o, low, ll);
                        o += ll;
                        free(low);
                    }
                    free(part);
                }
            } else {
                memcpy(out + o, p, l);
                o += l;
            }
        }
        prev = p;
        prev_len = l;
        if (!sp) break;
        p = sp + 1;
    }
    out[o] = '\0';
    free(tmp);
    return out;
}

static int compound_is_correct_spell(ll_language *lang, compound_data *d, const char *word) {
    if (d->kind == COMP_EN) {
        if (!lang->speller) return 1;
        /* MorfologikSpellerRule.isMisspelled(), with checkCompound */
        if (!ll_speller_is_misspelled(lang->speller, word)) return 1;
        if (!strchr(word, '-')) return 0;
        char part[128];
        for (const char *p = word; *p;) {
            size_t l = strcspn(p, "-");
            if (l >= sizeof(part)) return 0;
            memcpy(part, p, l);
            part[l] = '\0';
            if (l > 0 && ll_speller_is_misspelled(lang->speller, part)) return 0;
            p += l;
            if (*p) p++;
        }
        return 1;
    }
    if (d->kind == COMP_DE || d->kind == COMP_DE_SWISS) return !ll_german_rejects(lang, word);
    if (d->kind == COMP_CA) return ll_catalan_is_tagged(lang, word, 1);
    if (d->kind == COMP_ES || d->kind == COMP_FR) {
        ll_reading *rs = NULL;
        size_t nr = 0;
        if (ll_tagger_tag_word(&lang->tagger, word, &rs, &nr) != 0) return 1;
        int tagged = 0;
        for (size_t i = 0; i < nr; i++) {
            const char *p = rs[i].pos;
            if (!p || !p[0]) continue;
            if (strcmp(p, "SENT_END") == 0 || strcmp(p, "PARA_END") == 0) continue;
            tagged = 1;
            break;
        }
        ll_readings_free(rs, nr);
        return tagged;
    }
    return 1;
}

typedef struct {
    const char *key;
    const ll_token *tok;
} str_tok_entry;

static void compound_add_queue(const ll_token **queue, size_t *qhead, size_t *qcount,
                               const ll_token *tok) {
    if (*qcount == 5) {
        *qhead = (*qhead + 1) % 5;
        (*qcount)--;
    }
    queue[(*qhead + *qcount) % 5] = tok;
    (*qcount)++;
}

static int compound_match_except(ll_language *lang, ll_rule *rule, ll_token *tokens,
                                 size_t n_tokens, const char *text,
                                 const unsigned char *immune, ll_rule_match_vec *out) {
    compound_data *d = (compound_data *)ll_native_rule_data(lang, rule);
    if (!d || !tokens || n_tokens < 2) return 0;
    const ll_token *queue[5];
    size_t qhead = 0, qcount = 0;
    int have_prev_match = 0;
    size_t prev_from = 0;
    ll_token synthetic;
    memset(&synthetic, 0, sizeof(synthetic));
    synthetic.text = "";
    synthetic.start = tokens[n_tokens - 1].start;
    synthetic.end = synthetic.start;
    synthetic.no_real_pos = 1;
    for (size_t i = 0; i < n_tokens + 5; i++) {
        const ll_token *token = i < n_tokens ? &tokens[i] : &synthetic;
        if (i == 0) {
            compound_add_queue(queue, &qhead, &qcount, token);
            continue;
        }
        if (token->immunized || (immune && i < n_tokens && immune[i])) continue;
        const ll_token *first_match_tok = queue[qhead];
        char *strings[5];
        char *origs[5];
        const ll_token *tokmap[5];
        size_t n_strings = 0;
        /* getStringToTokenMap */
        char *sb = NULL;
        size_t sb_len = 0, sb_cap = 0;
        int is_first_sent_start = qcount > 0 && comp_tok_is_sent_start(queue[qhead]);
        for (size_t j = 0; j < qcount; j++) {
            const ll_token *atr = queue[(qhead + j) % 5];
            int ws_before = 0;
            if (j == 0) {
                /* SENT_START has no whitespace before; first token: use token flag */
                if (!comp_tok_is_sent_start(atr)) ws_before = atr->whitespace_before;
            } else {
                ws_before = atr->whitespace_before;
            }
            size_t need = sb_len + (ws_before ? 1 : 0) + strlen(atr->text ? atr->text : "") + 2;
            if (need > sb_cap) {
                size_t nc = need * 2;
                char *nb = (char *)realloc(sb, nc);
                if (!nb) {
                    for (size_t q = 0; q < n_strings; q++) {
                        free(strings[q]);
                        free(origs[q]);
                    }
                    free(sb);
                    return -1;
                }
                sb = nb;
                sb_cap = nc;
            }
            if (ws_before) sb[sb_len++] = ' ';
            const char *tt = atr->text ? atr->text : "";
            size_t tl = strlen(tt);
            memcpy(sb + sb_len, tt, tl);
            sb_len += tl;
            sb[sb_len] = '\0';
            if (j >= 1 || (j == 0 && !is_first_sent_start)) {
                char *str_to_check = compound_normalize(sb);
                if (!str_to_check) {
                    for (size_t q = 0; q < n_strings; q++) {
                        free(strings[q]);
                        free(origs[q]);
                    }
                    free(sb);
                    return -1;
                }
                if (is_first_sent_start) {
                    char *uncap = ll_utf8_lower_first(str_to_check);
                    if (uncap) {
                        free(str_to_check);
                        str_to_check = uncap;
                    }
                }
                char *orig = trim_java(sb);
                const ll_token *mapped_atr = atr;
                for (size_t prev = 0; prev < n_strings; prev++) {
                    if (strcmp(strings[prev], str_to_check) == 0) {
                        mapped_atr = tokmap[prev];
                        break;
                    }
                }
                strings[n_strings] = str_to_check;
                origs[n_strings] = orig ? orig : strdup("");
                tokmap[n_strings] = mapped_atr;
                n_strings++;
            }
        }
        free(sb);
        int handled = 0;
        for (size_t k = n_strings; k > 0 && !handled; k--) {
            char *string_to_check = strings[k - 1];
            char *orig_string = origs[k - 1];
            const ll_token *atr = tokmap[k - 1];
            char *digits_regexp = NULL;
            int has_num = 0;
            {
                const char *p = string_to_check;
                while (*p) {
                    const char *sp = strchr(p, ' ');
                    size_t l = sp ? (size_t)(sp - p) : strlen(p);
                    char *part = strndup(p, l);
                    if (part && token_is_numeric(part)) has_num = 1;
                    free(part);
                    if (has_num || !sp) break;
                    p = sp + 1;
                }
            }
            int contains_digits = has_num && d->has_digit_patterns;
            int found = ll_strmap_get(&d->incorrect, string_to_check) != NULL;
            if (!found && contains_digits) {
                digits_regexp = replace_digit_runs(string_to_check);
                if (digits_regexp && ll_strmap_get(&d->incorrect, digits_regexp)) found = 1;
            }
            if (!found) {
                free(digits_regexp);
                continue;
            }
            if (ll_strmap_get(&d->dash, string_to_check) && !str_has_space(orig_string)) {
                free(digits_regexp);
                handled = 1;
                break;
            }
            const char *msg = NULL;
            char *repl[2] = {NULL, NULL};
            size_t n_repl = 0;
            int dash_ok = ll_strmap_get(&d->dash, string_to_check) != NULL ||
                          (contains_digits && digits_regexp &&
                           ll_strmap_get(&d->incorrect, digits_regexp) != NULL);
            if (dash_ok) {
                size_t ol = strlen(orig_string);
                char *r = (char *)malloc(ol + 1);
                if (r) {
                    for (size_t q = 0; q < ol; q++)
                        r[q] = orig_string[q] == ' ' ? '-' : orig_string[q];
                    r[ol] = '\0';
                    repl[n_repl++] = r;
                }
                msg = d->with_hyphen;
            }
            if (compound_is_not_all_upper(orig_string) &&
                ll_strmap_get(&d->joined, string_to_check)) {
                int uncap = 0;
                /* joinedLowerCaseSuggestion.stream().anyMatch(s -> stringToCheck.contains(s)) */
                for (size_t q = 0; q < d->joined_lower.cap; q++) {
                    const char *key = d->joined_lower.entries[q].key;
                    if (key && strstr(string_to_check, key)) {
                        uncap = 1;
                        break;
                    }
                }
                char *m = merge_compound(orig_string, uncap, d->kind == COMP_PT_POST);
                if (m) {
                    if (n_repl < 2) repl[n_repl++] = m;
                    else free(m);
                }
                msg = d->without_hyphen;
            }
            /* first token length == 1 */
            {
                const char *sp = strchr(string_to_check, ' ');
                size_t fl = sp ? (size_t)(sp - string_to_check) : strlen(string_to_check);
                uint32_t cp = 0;
                if (fl > 0 && ll_utf8_decode(string_to_check, &cp) == fl) {
                    for (size_t q = 0; q < n_repl; q++) free(repl[q]);
                    n_repl = 0;
                    size_t ol = strlen(orig_string);
                    char *r = (char *)malloc(ol + 1);
                    if (r) {
                        for (size_t q = 0; q < ol; q++)
                            r[q] = orig_string[q] == ' ' ? '-' : orig_string[q];
                        r[ol] = '\0';
                        repl[n_repl++] = r;
                    }
                    msg = d->with_hyphen;
                } else if (n_repl == 0 || n_repl == 2) {
                    msg = d->with_or_without;
                }
            }
            /* filterReplacements */
            const char *original = NULL;
            if (text && first_match_tok && atr && atr->end >= first_match_tok->start)
                original = text + first_match_tok->start;
            size_t orig_len = (first_match_tok && atr && atr->end >= first_match_tok->start)
                                  ? atr->end - first_match_tok->start
                                  : 0;
            char *orig_slice = original ? strndup(original, orig_len) : strdup("");
            char *filtered[2] = {NULL, NULL};
            size_t n_filtered = 0;
            for (size_t q = 0; q < n_repl; q++) {
                /* collapse --+ to - */
                size_t rl = strlen(repl[q]);
                char *collapsed = (char *)malloc(rl + 1);
                if (!collapsed) continue;
                size_t co = 0;
                for (size_t z = 0; z < rl;) {
                    if (repl[q][z] == '-') {
                        while (z < rl && repl[q][z] == '-') z++;
                        collapsed[co++] = '-';
                    } else {
                        collapsed[co++] = repl[q][z++];
                    }
                }
                collapsed[co] = '\0';
                if (!strcmp(collapsed, orig_slice ? orig_slice : "") ||
                    !compound_is_correct_spell(lang, d, collapsed)) {
                    free(collapsed);
                    continue;
                }
                if (n_filtered < 2) filtered[n_filtered++] = collapsed;
                else free(collapsed);
            }
            free(orig_slice);
            for (size_t q = 0; q < n_repl; q++) free(repl[q]);
            free(digits_regexp);
            if (n_filtered == 0) {
                handled = 1;
                break;
            }
            size_t start_pos = first_match_tok ? first_match_tok->start : 0;
            size_t end_pos = atr ? atr->end : start_pos;
            char *rid = NULL;
            int use_sub_ids = (d->kind != COMP_SK && d->kind != COMP_RO &&
                               d->kind != COMP_DE && d->kind != COMP_DE_SWISS);
            if (use_sub_ids) {
                size_t rl = strlen(rule->id) + strlen(string_to_check) + 2;
                char *tmp = (char *)malloc(rl);
                if (tmp) {
                    snprintf(tmp, rl, "%s_%s", rule->id, string_to_check);
                    rid = ll_native_to_id(lang, tmp);
                    free(tmp);
                }
            }
            const char *sugs[2] = {n_filtered > 0 ? filtered[0] : NULL,
                                   n_filtered > 1 ? filtered[1] : NULL};
            int rc = ll_native_push_match(out, rule, start_pos, end_pos, msg, d->short_desc, sugs,
                                          n_filtered);
            if (rc == 0 && rid) {
                out->items[out->n - 1].rule_id = strdup(rid);
            }
            free(rid);
            free(filtered[0]);
            free(filtered[1]);
            if (rc != 0) {
                handled = 1;
                for (size_t q = 0; q < n_strings; q++) {
                    free(strings[q]);
                    free(origs[q]);
                }
                return -1;
            }
            if (have_prev_match && prev_from == start_pos) {
                /* avoid duplicate matches: drop this one (LT keeps prevRuleMatch=ruleMatch
                 * but does not add it) */
                ll_rule_match *last = &out->items[out->n - 1];
                free(last->rule_id);
                free(last->message);
                free(last->short_message);
                for (size_t q = 0; q < last->n_suggestions; q++) free(last->suggestions[q]);
                free(last->suggestions);
                memset(last, 0, sizeof(*last));
                out->n--;
                handled = 1;
                break;
            }
            have_prev_match = 1;
            prev_from = start_pos;
            handled = 1;
            break;
        }
        for (size_t q = 0; q < n_strings; q++) {
            free(strings[q]);
            free(origs[q]);
        }
        compound_add_queue(queue, &qhead, &qcount, token);
    }
    return 0;
}

static int compound_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens,
                          const char *text, ll_rule_match_vec *out) {
    const compound_data *d = (const compound_data *)ll_native_rule_data(lang, rule);
    size_t before = out->n;
    int rc = compound_match_except(lang, rule, tokens, n_tokens, text, NULL, out);
    if (rc != 0 || !d || (d->kind != COMP_DE && d->kind != COMP_DE_SWISS) || out->n == before)
        return rc;
    /* There is something to match: apply the antipatterns. */
    unsigned char *immune = ll_german_immunized(lang, LL_DE_AP_COMPOUND, tokens, n_tokens);
    ll_rule_match_vec v = {0};
    rc = immune ? compound_match_except(lang, rule, tokens, n_tokens, text, immune, &v) : -1;
    free(immune);
    ll_native_truncate(out, before);
    for (size_t i = 0; i < v.n && rc == 0; i++) rc = ll_native_move_match(out, &v.items[i]);
    ll_rule_match_vec_free(&v);
    return rc;
}

static int add_compound(ll_language *lang, const char *data_dir, const char *id, const char *name,
                        const char *cat_id, const char *cat_name, const char *type,
                        const char *url, const char *file, compound_kind kind,
                        const char *with_hyphen, const char *without_hyphen,
                        const char *with_or_without, const char *short_desc, const char *desc,
                        char *err, size_t errsz) {
    compound_data *d = (compound_data *)calloc(1, sizeof(*d));
    if (!d) return -1;
    d->kind = kind;
    d->with_hyphen = with_hyphen;
    d->without_hyphen = without_hyphen;
    d->with_or_without = with_or_without;
    d->short_desc = short_desc;
    d->desc = desc;
    ll_strmap_init(&d->incorrect);
    ll_strmap_init(&d->joined);
    ll_strmap_init(&d->joined_lower);
    ll_strmap_init(&d->dash);
    if (load_compound_file(d, data_dir, file) != 0) {
        compound_data_free(d);
        ll_set_error(err, errsz, "cannot load compound data %s", file);
        return -1;
    }
    if ((kind == COMP_DE || kind == COMP_DE_SWISS) &&
        load_compound_file(d, data_dir, "compound-cities.txt") != 0) {
        compound_data_free(d);
        ll_set_error(err, errsz, "cannot load compound-cities.txt");
        return -1;
    }
    if (ll_native_add_rule(lang, id, name, cat_id, cat_name, type, url, 0, 0, compound_match,
                           NULL, d, compound_data_free, err, errsz) != 0)
        return -1;
    return 0;
}

static int init_portuguese(ll_language *lang, const char *code, const char *data_dir, char *err,
                           size_t errsz) {
    static const char *const url =
        "https://pt.wikipedia.org/wiki/"
        "Lista_das_alterações_previstas_pelo_acordo_ortográfico_de_1990";
    static const char *const hyphen = "Esta palavra é hifenizada.";
    static const char *const joined = "Esta palavra é composta por justaposição.";
    static const char *const both =
        "Esta palavra pode ser composta por justaposição ou hifenizada.";
    static const char *const short_desc = "Este conjunto forma uma palavra composta.";
    const char *cat = ll_portuguese_category(code, "COMPOUNDING");
    if (add_compound(lang, data_dir, "PT_COMPOUNDS_POST_REFORM",
                     "Erro na formação da palavra composta \"$match\"", "COMPOUNDING", cat,
                     "grammar", url, "post-reform-compounds.txt", COMP_PT_POST, hyphen, joined,
                     both, short_desc, NULL, err, errsz) != 0 ||
        add_compound(lang, data_dir, "PT_COLOUR_HYPHENATION",
                     "Nomes de cores devem ser hifenizados: \"$match\"", "COMPOUNDING", cat,
                     "grammar", url, "compound_colours.txt", COMP_PT,
                     "Nomes de cores são palavras compostas e devem ser hifenizados.", joined,
                     both, "Nomes de cores são palavras compostas.", NULL, err, errsz) != 0)
        return -1;
    if (strcmp(code, "pt-AO") != 0 && strcmp(code, "pt-MZ") != 0) return 0;
    return add_compound(lang, data_dir, "PT_COMPOUNDS_PRE_REFORM", "Palavras compostas",
                        "COMPOUNDING", cat, "grammar", NULL, "pre-reform-compounds.txt", COMP_PT,
                        hyphen, joined, both, short_desc, NULL, err, errsz);
}

int ll_compound_native_rules_init(ll_language *lang, const char *lang_code, const char *data_dir,
                                  char *err, size_t errsz) {
    if (!lang || !lang_code || !data_dir) return 0;
    if (ll_is_portuguese_code(lang_code))
        return init_portuguese(lang, lang_code, data_dir, err, errsz);
    if (ll_is_german_code(lang_code)) {
        if (!lang_code[2]) return 0; /* only the country variants have the rule */
        int swiss = strcmp(lang_code, "de-CH") == 0;
        static const char *const name =
            "Zusammenschreibung von Wörtern, z. B. 'CD-ROM' statt 'CD ROM'";
        return add_compound(lang, data_dir, swiss ? "DE_CH_COMPOUNDS" : "DE_COMPOUNDS", name,
                            "COMPOUNDING", "Getrennt- und Zusammenschreibung", "misspelling", NULL,
                            "compounds.txt", swiss ? COMP_DE_SWISS : COMP_DE,
                            "Dieses Wort wird mit Bindestrich geschrieben.",
                            "Dieses Wort wird zusammengeschrieben.",
                            "Diese Wörter werden zusammengeschrieben oder mit Bindestrich getrennt.",
                            "Zusammenschreibung von Wörtern", name, err, errsz);
    }
    if (ll_is_catalan_code(lang_code)) {
        static const char *const name = "Paraules compostes amb guionet: $match";
        return add_compound(lang, data_dir, "CA_COMPOUNDS", name, "MISC", "Miscel·lània", "misspelling",
                            NULL, "compounds.txt", COMP_CA, "S'escriu amb un guionet.",
                            "S'escriu junt sense espai ni guionet.", "S'escriu junt o amb guionet.",
                            "Error de mot compost", name, err, errsz);
    }
    if (strcmp(lang_code, "es") == 0) {
        return add_compound(lang, data_dir, "ES_COMPOUNDS", "Palabras compuestas con guion: $match",
                            "MISC", "Varios", "misspelling", NULL, "compounds.txt", COMP_ES,
                            "Se escribe con un guion.", "Se escribe junto sin espacio ni guion.",
                            "Se escribe junto o con un guion.", "Error de palabra compuesta",
                            "Palabras compuestas con guion: $match", err, errsz);
    }
    if (strcmp(lang_code, "sk") == 0) {
        return add_compound(lang, data_dir, "SK_COMPOUNDS",
                            "Slová so spojovníkom napr. použite „česko-slovenský” namiesto „česko slovenský”",
                            "MISC", "Rôzne", "misspelling", NULL, "compounds.txt", COMP_SK,
                            "Toto slovo sa zvyčajne píše so spojovníkom.",
                            "Toto slovo sa obvykle píše bez spojovníka.",
                            "Tento výraz sa bežne píše s alebo bez spojovníka.",
                            "Problém spájania slov",
                            "Slová so spojovníkom napr. použite „česko-slovenský” namiesto „česko slovenský”",
                            err, errsz);
    }
    if (strcmp(lang_code, "ro") == 0) {
        return add_compound(lang, data_dir, "RO_COMPOUND",
                            "Greșeală de scriere (cuvinte scrise legat sau cu cratimă)", "MISC",
                            "Diverse", "misspelling", NULL, "compounds.txt", COMP_RO,
                            "Cuvântul se scrie cu cratimă.", "Cuvântul se scrie legat.",
                            "Cuvântul se scrie legat sau cu cratimă.",
                            "Problemă de scriere (cratimă, spațiu, etc.)",
                            "Greșeală de scriere (cuvinte scrise legat sau cu cratimă)", err,
                            errsz);
    }
    if (strcmp(lang_code, "fr") == 0) {
        return add_compound(lang, data_dir, "FR_COMPOUNDS", "Mots avec trait d’union : $match",
                            "MISC", "Règles de base", "misspelling", NULL, "compounds.txt", COMP_FR,
                            "Écrivez avec un trait d’union.",
                            "Écrivez avec un mot seul sans espace ni trait d’union.",
                            "Écrivez avec un mot seul ou avec trait d’union.",
                            "Erreur de trait d’union", "Mots avec trait d’union : $match", err,
                            errsz);
    }
    if (strncmp(lang_code, "en", 2) == 0 && (lang_code[2] == '\0' || lang_code[2] == '-')) {
        return add_compound(lang, data_dir, "EN_COMPOUNDS", "Hyphenated words: $match", "MISC",
                            "Miscellaneous", "misspelling",
                            "https://languagetool.org/insights/post/hyphen/", "compounds.txt",
                            COMP_EN, "This word is normally spelled with a hyphen.",
                            "This word is normally spelled as one.",
                            "This expression is normally spelled as one or with a hyphen.",
                            "Compound", "Hyphenated words: $match", err, errsz);
    }
    return 0;
}
