#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Data-driven LanguageTool Java rules: AbstractSimpleReplaceRule,
 * AbstractSimpleReplaceRule2 and Spanish SimpleReplaceVerbsRule. */

static char *join_path2(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static char *read_data_file(const char *data_dir, const char *rel, char *err, size_t errsz) {
    char *path = join_path2(data_dir, rel);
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

int ll_native_is_tagged(const ll_token *tok) {
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (!p || !p[0]) continue;
        if (strcmp(p, "SENT_END") == 0 || strcmp(p, "PARA_END") == 0) continue;
        return 1;
    }
    return 0;
}

/* Split a string by '|' into newly allocated strings (Java String.split
 * drops trailing empty strings). */
static int split_by(const char *s, char sep, ll_strvec *out) {
    if (!s) return 0;
    const char *p = s;
    for (;;) {
        const char *q = strchr(p, sep);
        if (!q) {
            if (*p || out->n > 0) {
                if (ll_strvec_push(out, p) != 0) return -1;
            }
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
    return 0;
}

/* ------------------------------------------------------------------ */
/* AbstractSimpleReplaceRule (token based)                            */
/* ------------------------------------------------------------------ */

typedef enum {
    ASR1_ES_SIMPLE = 1,
    ASR1_ES_VERBS,
    ASR1_GL_SIMPLE,
    ASR1_GL_CAST,
    ASR1_EN_CONTRACTION,
    ASR1_FR_SIMPLE,
    ASR1_TEMPLATE /* msg_template with $match, $first and $suggestions */
} asr1_variant;

#define SKIP_IMMUNIZED 1u
#define SKIP_PROPER_NOUNS 2u  /* NP* */
#define SKIP_ENGLISH 4u       /* _english_ignore_* */
#define SKIP_LONG_PROPER_NOUNS 8u /* NP*, except for one letter */
#define SKIP_IGNORED 16u          /* ignored by the speller */

typedef struct {
    int asr2;
    int case_sensitive;
    int ignore_tagged;
    int check_lemmas;
    int sub_rule_ids;
    int rule_has_suggestions;
    unsigned skip_tokens; /* SKIP_*: isTokenException (of the start token) */
    int check_case;       /* AbstractCheckCaseRule: the lines are phrases in the right case */
    int skip_in_english;  /* not next to another word that is ignored as English */
    /* Optional: changes the suggestions of a match; 0 drops it. */
    int (*accept)(ll_language *lang, ll_rule *rule, const ll_token *tokens, size_t n,
                  const char *text, ll_rule_match *rm);
    asr1_variant variant;
    const char *desc;
    const char *short_desc;
    const char *msg_template;
    const char *sugg_sep;
    ll_strmap asr1; /* key -> char* replacement list ("a|b") */
    ll_strmap full_space;
    ll_strmap full_nospace;
    ll_strmap start_space;
    ll_strmap start_nospace;
} replace_data;

typedef struct {
    char *suggestion;
    char *message;
} sr2_entry;

static void free_str_value(void *p) { free(p); }

static void free_sr2_entry(void *p) {
    sr2_entry *e = (sr2_entry *)p;
    if (!e) return;
    free(e->suggestion);
    free(e->message);
    free(e);
}

static void replace_data_free(void *p) {
    replace_data *d = (replace_data *)p;
    if (!d) return;
    ll_strmap_free(&d->asr1, free_str_value);
    ll_strmap_free(&d->full_space, free_sr2_entry);
    ll_strmap_free(&d->full_nospace, free_sr2_entry);
    ll_strmap_free(&d->start_space, free_str_value);
    ll_strmap_free(&d->start_nospace, free_str_value);
    free(d);
}

static int load_asr1_file(replace_data *d, const char *data_dir, const char *rel) {
    char *content = read_data_file(data_dir, rel, NULL, 0);
    if (!content) return -1;
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        size_t l = strlen(line);
        if (l > 0 && line[l - 1] == '\r') line[--l] = '\0';
        if (l == 0 || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        if (strchr(eq + 1, '=')) continue;
        *eq = '\0';
        const char *rhs = eq + 1;
        /* reject empty replacement (after trim) like LT */
        const char *t = rhs;
        while (*t && isspace((unsigned char)*t)) t++;
        const char *te = rhs + strlen(rhs);
        while (te > t && isspace((unsigned char)te[-1])) te--;
        if (te == t) continue;
        ll_strvec wrong = {0};
        if (split_by(line, '|', &wrong) != 0) {
            ll_strvec_free(&wrong);
            free(content);
            return -1;
        }
        for (size_t i = 0; i < wrong.n; i++) {
            if (ll_strmap_put(&d->asr1, wrong.items[i], strdup(rhs), free_str_value) != 0) {
                ll_strvec_free(&wrong);
                free(content);
                return -1;
            }
        }
        ll_strvec_free(&wrong);
    }
    free(content);
    return 0;
}

/* AbstractCheckCaseRule: "Right Phrase=message" -> "right phrase=Right Phrase\tmessage" */
static char *check_case_lines(const char *content) {
    ll_sbuf out = {0};
    for (const char *line = content; *line;) {
        size_t len = strcspn(line, "\r\n"), n = strcspn(line, "#\r\n");
        const char *eq = memchr(line, '=', n), *msg = eq ? eq + 1 : line + n;
        size_t end = eq ? (size_t)(eq - line) : n;
        while (end > 0 && line[end - 1] == ' ') end--;
        char *right = strndup(line, end), *lower = right ? ll_utf8_tolower(right) : NULL;
        while (msg < line + n && *msg == ' ') msg++;
        if (lower && *lower) {
            ll_sbuf_append(&out, lower);
            ll_sbuf_append(&out, "=");
            ll_sbuf_append(&out, right);
            if (msg < line + n) {
                ll_sbuf_append(&out, "\t");
                ll_sbuf_append_n(&out, msg, (size_t)(line + n - msg));
            }
            ll_sbuf_append(&out, "\n");
        }
        free(right);
        free(lower);
        line += len;
        line += strspn(line, "\r\n");
    }
    return ll_sbuf_take(&out);
}

static int load_asr2_file(replace_data *d, const char *data_dir, const char *rel) {
    char *content = read_data_file(data_dir, rel, NULL, 0);
    if (content && d->check_case) {
        char *lines = check_case_lines(content);
        free(content);
        content = lines;
    }
    if (!content) return -1;
    char *save = NULL;
    for (char *raw = strtok_r(content, "\n", &save); raw; raw = strtok_r(NULL, "\n", &save)) {
        size_t rl = strlen(raw);
        if (rl > 0 && raw[rl - 1] == '\r') raw[--rl] = '\0';
        /* Java trim() */
        char *line = raw;
        while (*line && (unsigned char)*line <= ' ') line++;
        size_t ll = strlen(line);
        while (ll > 0 && (unsigned char)line[ll - 1] <= ' ') line[--ll] = '\0';
        if (ll == 0 || line[0] == '#') continue;
        /* remove inline comment */
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        while (ll > 0 && (unsigned char)line[ll - 1] <= ' ') line[--ll] = '\0';
        if (ll == 0) continue;
        /* split at tab: at most one */
        char *tab = strchr(line, '\t');
        char *msg = NULL;
        if (tab) {
            *tab = '\0';
            if (strchr(tab + 1, '\t')) continue; /* format error */
            msg = tab + 1;
            if (!*msg) msg = NULL;
        }
        char *conf = line;
        char *eq = strchr(conf, '=');
        char *suggestion = NULL;
        char *wrong_part = conf;
        if (d->rule_has_suggestions) {
            if (!eq) continue;
            *eq = '\0';
            suggestion = eq + 1;
        } else {
            if (eq) {
                *eq = '\0';
                suggestion = "";
            } else {
                suggestion = "";
            }
        }
        ll_strvec wrong = {0};
        if (split_by(wrong_part, '|', &wrong) != 0) {
            ll_strvec_free(&wrong);
            free(content);
            return -1;
        }
        for (size_t i = 0; i < wrong.n; i++) {
            const char *wf = wrong.items[i];
            char *search_key = NULL;
            if (d->case_sensitive) {
                search_key = strdup(wf);
            } else {
                search_key = ll_utf8_tolower(wf);
            }
            if (!search_key) {
                ll_strvec_free(&wrong);
                free(content);
                return -1;
            }
            sr2_entry *e = (sr2_entry *)calloc(1, sizeof(*e));
            if (!e) {
                free(search_key);
                ll_strvec_free(&wrong);
                free(content);
                return -1;
            }
            e->suggestion = strdup(suggestion ? suggestion : "");
            e->message = msg ? strdup(msg) : NULL;
            if (!e->suggestion) {
                free(search_key);
                free_sr2_entry(e);
                ll_strvec_free(&wrong);
                free(content);
                return -1;
            }
            const char *space = strchr(wf, ' ');
            int contains_space = space && space != wf;
            if (!contains_space) {
                /* first character (first codepoint) of searchKey */
                uint32_t cp = 0;
                size_t k = ll_utf8_decode(search_key, &cp);
                if (k == 0) k = 1;
                char first[8];
                if (k >= sizeof(first)) k = sizeof(first) - 1;
                memcpy(first, search_key, k);
                first[k] = '\0';
                int *one = (int *)malloc(sizeof(int));
                if (!one) {
                    free(search_key);
                    free_sr2_entry(e);
                    ll_strvec_free(&wrong);
                    free(content);
                    return -1;
                }
                *one = 1;
                if (ll_strmap_put(&d->start_nospace, first, one, free_str_value) != 0) {
                    free(one);
                    free(search_key);
                    free_sr2_entry(e);
                    ll_strvec_free(&wrong);
                    free(content);
                    return -1;
                }
                if (ll_strmap_put(&d->full_nospace, search_key, e, free_sr2_entry) != 0) {
                    free(search_key);
                    free_sr2_entry(e);
                    ll_strvec_free(&wrong);
                    free(content);
                    return -1;
                }
            } else {
                /* first token and token count */
                const char *sp = strchr(search_key, ' ');
                char *first = strndup(search_key, (size_t)(sp - search_key));
                if (!first) {
                    free(search_key);
                    free_sr2_entry(e);
                    ll_strvec_free(&wrong);
                    free(content);
                    return -1;
                }
                int ntokens = 1;
                for (const char *p = search_key; *p; p++)
                    if (*p == ' ') ntokens++;
                int *old = (int *)ll_strmap_get(&d->start_space, first);
                if (!old || *old < ntokens) {
                    int *val = (int *)malloc(sizeof(int));
                    if (!val) {
                        free(first);
                        free(search_key);
                        free_sr2_entry(e);
                        ll_strvec_free(&wrong);
                        free(content);
                        return -1;
                    }
                    *val = ntokens;
                    if (ll_strmap_put(&d->start_space, first, val, free_str_value) != 0) {
                        free(val);
                        free(first);
                        free(search_key);
                        free_sr2_entry(e);
                        ll_strvec_free(&wrong);
                        free(content);
                        return -1;
                    }
                }
                free(first);
                if (ll_strmap_put(&d->full_space, search_key, e, free_sr2_entry) != 0) {
                    free(search_key);
                    free_sr2_entry(e);
                    ll_strvec_free(&wrong);
                    free(content);
                    return -1;
                }
            }
            free(search_key);
        }
        ll_strvec_free(&wrong);
    }
    free(content);
    return 0;
}

static void free_match_one(ll_rule_match *m) {
    free(m->rule_id);
    free(m->message);
    free(m->short_message);
    for (size_t i = 0; i < m->n_suggestions; i++) free(m->suggestions[i]);
    free(m->suggestions);
    memset(m, 0, sizeof(*m));
}

static int push_match_id(ll_rule_match_vec *out, ll_rule *rule, size_t from, size_t to,
                         const char *msg, const char *short_msg, const ll_strvec *sugs,
                         const char *rule_id) {
    const char **sptr = NULL;
    if (sugs && sugs->n > 0) {
        sptr = (const char **)malloc(sugs->n * sizeof(char *));
        if (!sptr) return -1;
        for (size_t i = 0; i < sugs->n; i++) sptr[i] = sugs->items[i];
    }
    int rc = ll_native_push_match(out, rule, from, to, msg, short_msg, sptr,
                                  sptr ? sugs->n : 0);
    free(sptr);
    if (rc != 0) return -1;
    if (rule_id) {
        ll_rule_match *m = &out->items[out->n - 1];
        m->rule_id = strdup(rule_id);
        if (!m->rule_id) return -1;
    }
    return 0;
}

static int match_is_camel_case(const char *s) {
    if (!s || !*s) return 0;
    size_t i = 0;
    while (s[i] >= 'a' && s[i] <= 'z') i++;
    if (i == 0) return 0;
    if (!(s[i] >= 'A' && s[i] <= 'Z')) return 0;
    i++;
    if (!s[i]) return 0;
    for (; s[i]; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return 0;
    }
    return 1;
}

static char *replace_first_literal(const char *s, const char *from, const char *to) {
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

/* StringTools.isAllUppercase */
static int str_is_all_upper(const char *s) {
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

static char *asr1_build_message(const replace_data *d, const char *token,
                                const ll_strvec *repls) {
    char buf[64];
    if (d->variant == ASR1_ES_SIMPLE) {
        if (repls->n > 0) {
            const char *r = repls->items[0];
            size_t n = strlen(r) + 64;
            char *out = (char *)malloc(n);
            if (out) snprintf(out, n, "¿Quería decir «%s»?", r);
            return out;
        }
        return strdup(d->short_desc);
    }
    if (d->variant == ASR1_FR_SIMPLE) {
        if (repls->n > 0) {
            const char *r = repls->items[0];
            size_t n = strlen(r) + 64;
            char *out = (char *)malloc(n);
            if (out) snprintf(out, n, "Vouliez-vous dire « %s » ?", r);
            return out;
        }
        return strdup(d->short_desc);
    }
    if (d->variant == ASR1_TEMPLATE) {
        size_t total = 1;
        for (size_t i = 0; i < repls->n; i++) total += strlen(repls->items[i]) + 2;
        char *list = (char *)malloc(total);
        if (!list) return NULL;
        list[0] = '\0';
        for (size_t i = 0; i < repls->n; i++) {
            if (i > 0) strcat(list, ", ");
            strcat(list, repls->items[i]);
        }
        char *m1 = replace_first_literal(d->msg_template, "$suggestions", list);
        char *m2 = replace_first_literal(m1, "$first", repls->n > 0 ? repls->items[0] : "");
        char *m3 = replace_first_literal(m2, "$match", token);
        free(list);
        free(m1);
        free(m2);
        return m3;
    }
    if (d->variant == ASR1_EN_CONTRACTION) {
        return strdup("Possible spelling mistake found.");
    }
    if (d->variant == ASR1_GL_SIMPLE || d->variant == ASR1_GL_CAST) {
        ll_strvec joined = {0};
        for (size_t i = 0; i < repls->n; i++) {
            if (i > 0) ll_strvec_push(&joined, ", ");
            ll_strvec_push(&joined, repls->items[i]);
        }
        size_t total = 1;
        for (size_t i = 0; i < joined.n; i++) total += strlen(joined.items[i]);
        char *list = (char *)malloc(total);
        if (list) {
            list[0] = '\0';
            for (size_t i = 0; i < joined.n; i++) strcat(list, joined.items[i]);
        }
        ll_strvec_free(&joined);
        const char *prefix = d->variant == ASR1_GL_SIMPLE
                                 ? "'%s' non existe en galego. Talvez quería vostede dicir: %s."
                                 : "'%s' é un castelanismo. Empregue no seu sitio: %s.";
        size_t n = strlen(prefix) + strlen(token) + (list ? strlen(list) : 0) + 8;
        char *out = (char *)malloc(n);
        if (out) snprintf(out, n, prefix, token, list ? list : "");
        free(list);
        return out;
    }
    (void)buf;
    return strdup("");
}

/* isTokenException() */
static int is_skipped(const replace_data *d, const ll_token *tok) {
    if (!d->skip_tokens) return 0;
    if ((d->skip_tokens & SKIP_IMMUNIZED) && tok->immunized) return 1;
    if ((d->skip_tokens & SKIP_IGNORED) && tok->ignore_spelling) return 1;
    int names = (d->skip_tokens & SKIP_PROPER_NOUNS) ||
                ((d->skip_tokens & SKIP_LONG_PROPER_NOUNS) && tok->text && ll_utf8_len(tok->text) > 1);
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (!p) continue;
        if (names && strncmp(p, "NP", 2) == 0) return 1;
        if ((d->skip_tokens & SKIP_ENGLISH) && strncmp(p, "_english_ignore_", 16) == 0) return 1;
    }
    return 0;
}

static int asr1_match_generic(ll_language *lang, ll_rule *rule, ll_token *tokens,
                              size_t n_tokens, const char *text, ll_rule_match_vec *out) {
    replace_data *d = (replace_data *)ll_native_rule_data(lang, rule);
    if (!d) return 0;
    for (size_t i = 1; i < n_tokens; i++) {
        ll_token *tok = &tokens[i];
        if (tok->sent_start || tok->immunized || tok->ignore_spelling) continue;
        if (is_skipped(d, tok) || (d->ignore_tagged && ll_native_is_tagged(tok))) continue;
        const char *original = tok->text ? tok->text : "";
        char *token_string = d->case_sensitive ? strdup(original) : ll_utf8_tolower(original);
        if (!token_string) return -1;
        int is_all_upper = str_is_all_upper(original);
        const char *raw = (const char *)ll_strmap_get(&d->asr1, original);
        if (!raw) raw = (const char *)ll_strmap_get(&d->asr1, token_string);
        ll_strvec possible = {0};
        if (raw) {
            if (split_by(raw, '|', &possible) != 0) {
                free(token_string);
                ll_strvec_free(&possible);
                return -1;
            }
        } else if (d->check_lemmas) {
            ll_strvec lemmas = {0};
            for (size_t ri = 0; ri < tok->n_readings; ri++) {
                const char *lem = tok->readings[ri].lemma;
                if (!lem || !*lem) continue;
                if (!ll_strmap_get(&d->asr1, lem)) continue;
                int dup = 0;
                for (size_t q = 0; q < lemmas.n; q++)
                    if (strcmp(lemmas.items[q], lem) == 0) { dup = 1; break; }
                if (dup) continue;
                char *cleaned = d->case_sensitive ? strdup(lem) : ll_utf8_tolower(lem);
                if (!cleaned) continue;
                ll_strvec_push_owned(&lemmas, cleaned);
            }
            for (size_t li = 0; li < lemmas.n; li++) {
                const char *rep = (const char *)ll_strmap_get(&d->asr1, lemmas.items[li]);
                if (!rep) continue;
                ll_strvec tmp = {0};
                split_by(rep, '|', &tmp);
                for (size_t k = 0; k < tmp.n; k++) {
                    int dup = 0;
                    for (size_t q = 0; q < possible.n; q++)
                        if (strcmp(possible.items[q], tmp.items[k]) == 0) { dup = 1; break; }
                    if (!dup) ll_strvec_push(&possible, tmp.items[k]);
                }
                ll_strvec_free(&tmp);
            }
            ll_strvec_free(&lemmas);
        }
        if (possible.n > 0) {
            ll_strvec repls = {0};
            for (size_t k = 0; k < possible.n; k++) {
                char *r = is_all_upper ? ll_utf8_toupper(possible.items[k])
                                       : strdup(possible.items[k]);
                if (!r) continue;
                ll_strvec_push_owned(&repls, r);
            }
            ll_strvec_free(&possible);
            /* remove first occurrence of originalTokenStr */
            for (size_t k = 0; k < repls.n; k++) {
                if (strcmp(repls.items[k], original) == 0) {
                    free(repls.items[k]);
                    for (size_t q = k + 1; q < repls.n; q++) repls.items[q - 1] = repls.items[q];
                    repls.n--;
                    break;
                }
            }
            if (repls.n > 0) {
                char *msg = asr1_build_message(d, original, &repls);
                if (!msg) {
                    ll_strvec_free(&repls);
                    free(token_string);
                    return -1;
                }
                if (!d->case_sensitive && ll_starts_with_uppercase(original)) {
                    for (size_t k = 0; k < repls.n; k++) {
                        char *up = ll_utf8_upper_first(repls.items[k]);
                        if (up) {
                            free(repls.items[k]);
                            repls.items[k] = up;
                        }
                    }
                }
                char *rid = NULL;
                if (d->sub_rule_ids) {
                    size_t rl = strlen(rule->id) + strlen(original) + 2;
                    char *tmp = (char *)malloc(rl);
                    if (tmp) {
                        snprintf(tmp, rl, "%s_%s", rule->id, original);
                        rid = ll_native_to_id(lang, tmp);
                        free(tmp);
                    }
                }
                int rc = push_match_id(out, rule, tok->start, tok->end, msg, d->short_desc,
                                       &repls, rid);
                free(rid);
                free(msg);
                ll_strvec_free(&repls);
                if (rc != 0) {
                    free(token_string);
                    return -1;
                }
                if (d->accept &&
                    !d->accept(lang, rule, tokens, n_tokens, text, &out->items[out->n - 1]))
                    ll_native_truncate(out, out->n - 1);
            } else {
                ll_strvec_free(&repls);
            }
        } else {
            ll_strvec_free(&possible);
        }
        free(token_string);
    }
    return 0;
}

/* --- Spanish SimpleReplaceVerbsRule --- */

static const char *const VERB_ENDINGS[] = {
    "a", "aba", "abais", "aban", "abas", "ad", "ada", "adas", "ado", "ados", "amos",
    "an", "ando", "ar", "ara", "arais", "aran", "aras", "are", "areis", "aremos",
    "aren", "ares", "aron", "ará", "arán", "arás", "aré", "aréis", "aría", "aríais",
    "aríamos", "arían", "arías", "as", "ase", "aseis", "asen", "ases", "aste",
    "asteis", "e", "emos", "en", "es", "o", "ábamos", "áis", "áramos", "áremos",
    "ásemos", "é", "éis", "ó", "arse", "arme", "arte", "arlos", "arles", "arlas",
    "arnos", "aros"};

static int ending_matches(const char *s) {
    for (size_t i = 0; i < sizeof(VERB_ENDINGS) / sizeof(VERB_ENDINGS[0]); i++)
        if (strcmp(s, VERB_ENDINGS[i]) == 0) return 1;
    return 0;
}

static int verb_split(const char *s, int greedy, char **lexeme, char **desinence) {
    /* positions at codepoint boundaries */
    size_t len = strlen(s);
    size_t positions[256];
    size_t np = 0;
    for (size_t i = 0; i < len && np < 255;) {
        positions[np++] = i;
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        i += k;
    }
    positions[np] = len;
    if (np < 2) return 0;
    /* lexeme must be non-empty (positions[p] >= 1 codepoint) and suffix nonempty */
    if (!greedy) {
        for (size_t p = 1; p < np; p++) {
            const char *suf = s + positions[p];
            if (ending_matches(suf)) {
                *lexeme = strndup(s, positions[p]);
                *desinence = strdup(suf);
                return *lexeme && *desinence;
            }
        }
    } else {
        for (size_t p = np; p > 1; p--) {
            const char *suf = s + positions[p - 1];
            if (ending_matches(suf)) {
                *lexeme = strndup(s, positions[p - 1]);
                *desinence = strdup(suf);
                return *lexeme && *desinence;
            }
        }
    }
    return 0;
}

static char *adjust_lexeme(const char *lexeme, const char *desinence) {
    uint32_t first = 0;
    ll_utf8_decode(desinence, &first);
    int changes = first == 'e' || first == 0x00E9 || first == 'i' || first == 0x00EF;
    if (!changes) return strdup(lexeme);
    size_t l = strlen(lexeme);
    if (l > 0 && lexeme[l - 1] == 'c') {
        char *r = strndup(lexeme, l - 1);
        size_t rl = strlen(r);
        r = (char *)realloc(r, rl + 2);
        r[rl] = 'z';
        r[rl + 1] = '\0';
        return r;
    }
    if (l >= 2 && strcmp(lexeme + l - 2, "qu") == 0) {
        char *r = strndup(lexeme, l - 2);
        size_t rl = strlen(r);
        r = (char *)realloc(r, rl + 2);
        r[rl] = 'c';
        r[rl + 1] = '\0';
        return r;
    }
    if (l > 0 && lexeme[l - 1] == 'g') {
        char *r = strndup(lexeme, l - 1);
        size_t rl = strlen(r);
        r = (char *)realloc(r, rl + 2);
        r[rl] = 'j';
        r[rl + 1] = '\0';
        return r;
    }
    if (l >= 3 && strcmp(lexeme + l - 3, "gü") == 0) {
        char *r = strndup(lexeme, l - 3);
        size_t rl = strlen(r);
        r = (char *)realloc(r, rl + 3);
        r[rl] = 'g';
        r[rl + 1] = 'u';
        r[rl + 2] = '\0';
        return r;
    }
    if (l >= 2 && strcmp(lexeme + l - 2, "gu") == 0) {
        char *r = strndup(lexeme, l - 2);
        size_t rl = strlen(r);
        r = (char *)realloc(r, rl + 2);
        r[rl] = 'g';
        r[rl + 1] = '\0';
        return r;
    }
    return strdup(lexeme);
}

static int asr1_match_verbs(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens,
                            ll_rule_match_vec *out) {
    replace_data *d = (replace_data *)ll_native_rule_data(lang, rule);
    if (!d) return 0;
    for (size_t i = 1; i < n_tokens; i++) {
        ll_token *tok = &tokens[i];
        if (tok->sent_start) continue;
        if (d->ignore_tagged && ll_native_is_tagged(tok)) continue;
        const char *original = tok->text ? tok->text : "";
        char *token_string = ll_utf8_tolower(original);
        if (!token_string) return -1;
        char *infinitive = NULL;
        ll_reading *readings = NULL;
        size_t n_readings = 0;
        for (int pass = 0; pass < 2 && !infinitive; pass++) {
            char *lex = NULL, *des = NULL;
            if (!verb_split(token_string, pass == 1, &lex, &des)) continue;
            char *adj = adjust_lexeme(lex, des);
            free(lex);
            if (!adj) {
                free(des);
                continue;
            }
            size_t al = strlen(adj);
            char *inf = (char *)malloc(al + 3);
            if (inf) {
                memcpy(inf, adj, al);
                inf[al] = 'a';
                inf[al + 1] = 'r';
                inf[al + 2] = '\0';
            }
            free(adj);
            if (inf && ll_strmap_get(&d->asr1, inf)) {
                char *word = (char *)malloc(strlen(des) + 3);
                if (word) {
                    strcpy(word, "am");
                    strcat(word, des);
                    ll_tagger_tag_word(&lang->tagger, word, &readings, &n_readings);
                    free(word);
                }
                if (n_readings > 0) {
                    int has_tag = 0;
                    for (size_t ri = 0; ri < n_readings; ri++) {
                        if (readings[ri].pos && readings[ri].pos[0]) has_tag = 1;
                    }
                    if (has_tag) {
                        infinitive = inf;
                    } else {
                        ll_readings_free(readings, n_readings);
                        readings = NULL;
                        n_readings = 0;
                    }
                }
            }
            if (!infinitive) free(inf);
            free(des);
        }
        free(token_string);
        if (!infinitive) continue;
        const char *raw = (const char *)ll_strmap_get(&d->asr1, infinitive);
        ll_strvec repl_inf = {0};
        if (raw) split_by(raw, '|', &repl_inf);
        ll_strvec possible = {0};
        for (size_t r = 0; r < repl_inf.n; r++) {
            const char *ri = repl_inf.items[r];
            if (ri[0] == '(') {
                int dup = 0;
                for (size_t q = 0; q < possible.n; q++)
                    if (strcmp(possible.items[q], ri) == 0) { dup = 1; break; }
                if (!dup) ll_strvec_push(&possible, ri);
                continue;
            }
            /* split replacement into first word + rest */
            const char *sp = strchr(ri, ' ');
            char *lemma = sp ? strndup(ri, (size_t)(sp - ri)) : strdup(ri);
            const char *rest = sp ? sp : "";
            for (size_t ri2 = 0; ri2 < n_readings; ri2++) {
                const char *postag = readings[ri2].pos;
                if (!postag || !*postag) continue;
                char *tag = NULL;
                if (lemma && strcmp(lemma, "haver") == 0 && strlen(postag) >= 2) {
                    tag = (char *)malloc(strlen(postag) + 1);
                    if (tag) {
                        tag[0] = 'V';
                        tag[1] = 'A';
                        strcpy(tag + 2, postag + 2);
                    }
                } else {
                    tag = strdup(postag);
                }
                ll_strvec forms = {0};
                if (tag && lemma) ll_synth_lookup(&lang->synth, lemma, tag, &forms);
                free(tag);
                for (size_t fi = 0; fi < forms.n; fi++) {
                    size_t fl = strlen(forms.items[fi]) + strlen(rest) + 1;
                    char *s = (char *)malloc(fl);
                    if (!s) continue;
                    strcpy(s, forms.items[fi]);
                    strcat(s, rest);
                    int dup = 0;
                    for (size_t q = 0; q < possible.n; q++)
                        if (strcmp(possible.items[q], s) == 0) { dup = 1; break; }
                    if (!dup) ll_strvec_push_owned(&possible, s);
                    else free(s);
                }
                ll_strvec_free(&forms);
            }
            free(lemma);
        }
        ll_strvec_free(&repl_inf);
        ll_readings_free(readings, n_readings);
        if (possible.n > 0) {
            char *rid = NULL;
            if (d->sub_rule_ids) {
                size_t rl = strlen(rule->id) + strlen(infinitive) + 2;
                char *tmp = (char *)malloc(rl);
                if (tmp) {
                    snprintf(tmp, rl, "%s_%s", rule->id, infinitive);
                    rid = ll_native_to_id(lang, tmp);
                    free(tmp);
                }
            }
            int rc = push_match_id(out, rule, tok->start, tok->end,
                                   "Verbo incorrecto: $match", d->short_desc, &possible, rid);
            free(rid);
            ll_strvec_free(&possible);
            if (rc != 0) {
                free(infinitive);
                return -1;
            }
        } else {
            ll_strvec_free(&possible);
        }
        free(infinitive);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* AbstractSimpleReplaceRule2 (phrase based)                          */
/* ------------------------------------------------------------------ */

static int contains_digit_any(const char *s) {
    for (const char *p = s; *p;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        if (ll_utf8_is_digit(cp)) return 1;
        p += k;
    }
    return 0;
}

static int is_punctuation_mark_str(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    if (k == 0 || s[k] != '\0') return 0;
    return ll_utf8_is_punctuation(cp) || cp == '\'';
}

static int is_not_word_character(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    if (k == 0 || s[k] != '\0') return 0;
    return !ll_utf8_is_letter(cp);
}

static int is_punctuation_start(const char *word) {
    return contains_digit_any(word) || is_punctuation_mark_str(word) ||
           is_not_word_character(word);
}

static int token_ws_before(const ll_token *tokens, size_t i) {
    if (i == 0) return 0;
    if (i > 1) return tokens[i].whitespace_before;
    return 0;
}

static int is_english(const ll_token *tok) {
    for (size_t i = 0; i < tok->n_readings; i++)
        if (tok->readings[i].pos && strcmp(tok->readings[i].pos, "_english_ignore_") == 0) return 1;
    return 0;
}

/* The phrase, or a part of it, is written as it should be. */
static int is_right_case(const char *phrase, const char *right, int at_start) {
    if (strcmp(phrase, right) == 0) return 1;
    char *upper = at_start ? ll_utf8_upper_first(right) : NULL;
    int same = upper && strcmp(phrase, upper) == 0;
    free(upper);
    return same;
}

/* *covered: last token of the phrases that are right (only for check_case). */
static int asr2_create_match(const ll_language *lang, replace_data *d, ll_rule *rule, ll_rule_match_vec *out,
                             const sr2_entry *e, size_t start_index, size_t end_index,
                             const char *original_str, const ll_token *tokens, size_t nt,
                             size_t sent_start, size_t *covered) {
    if (!e) return 0;
    ll_strvec repls = {0};
    if (split_by(e->suggestion ? e->suggestion : "", '|', &repls) != 0) {
        ll_strvec_free(&repls);
        return -1;
    }
    size_t from_pos = tokens[start_index].start;
    size_t to_pos = tokens[end_index].end;
    /* keep only the longest match: if last match contains this one, skip */
    if (out->n > 0) {
        ll_rule_match *last = &out->items[out->n - 1];
        if (last->from <= from_pos && last->to >= to_pos) {
            ll_strvec_free(&repls);
            return 0;
        }
    }
    int first_camel = 0;
    for (size_t i = 0; i < repls.n; i++) {
        const char *sp = strchr(repls.items[i], ' ');
        char *first = sp ? strndup(repls.items[i], (size_t)(sp - repls.items[i]))
                         : strdup(repls.items[i]);
        if (first && match_is_camel_case(first)) first_camel = 1;
        free(first);
        if (first_camel) break;
    }
    int is_all_upper = str_is_all_upper(original_str);
    const char *first_orig_sp = strchr(original_str, ' ');
    char *first_orig = first_orig_sp
                           ? strndup(original_str, (size_t)(first_orig_sp - original_str))
                           : strdup(original_str);
    int is_capitalized = first_orig && ll_is_capitalized_word(first_orig);
    free(first_orig);
    if (d->check_case) {
        int done = end_index <= *covered || repls.n == 0;
        if (!done && is_right_case(original_str, repls.items[0], sent_start == start_index)) {
            /* the last match may be a part of this phrase */
            if (out->n > 0 && out->items[out->n - 1].to > from_pos) ll_native_truncate(out, out->n - 1);
            *covered = end_index;
            done = 1;
        } else if (!done && !first_camel) {
            char *upper = ll_utf8_toupper(original_str);
            if (upper && strcmp(upper, original_str) == 0) {
                *covered = end_index;
                done = 1;
            }
            free(upper);
        }
        if (done) {
            ll_strvec_free(&repls);
            return 0;
        }
        is_all_upper = is_capitalized = 0; /* they do not change the suggestions */
    }
    if (d->skip_in_english &&
        ((start_index > 1 && is_english(&tokens[start_index]) && is_english(&tokens[start_index - 1])) ||
         (end_index + 1 < nt && is_english(&tokens[end_index]) && is_english(&tokens[end_index + 1])))) {
        ll_strvec_free(&repls);
        return 0;
    }
    ll_strvec final_repls = {0};
    for (size_t i = 0; i < repls.n; i++) {
        const char *repl = repls.items[i];
        char *final = strdup(repl);
        if (!final) continue;
        if (!first_camel && (sent_start == start_index || is_capitalized)) {
            char *up = ll_utf8_upper_first(final);
            if (up) {
                free(final);
                final = up;
            }
        }
        if (is_all_upper) {
            char *up = ll_utf8_toupper(repl);
            if (up) {
                free(final);
                final = up;
            }
        }
        int same_as_repl = strcmp(repl, original_str) == 0;
        int same_as_final = strcmp(final, original_str) == 0;
        if (!same_as_repl && !same_as_final) {
            int dup = 0;
            for (size_t q = 0; q < final_repls.n; q++)
                if (strcmp(final_repls.items[q], final) == 0) { dup = 1; break; }
            if (!dup) ll_strvec_push_owned(&final_repls, final);
            else free(final);
        } else {
            free(final);
        }
        if (same_as_final) {
            ll_strvec_free(&final_repls);
            break;
        }
    }
    if (d->rule_has_suggestions && final_repls.n == 0) {
        ll_strvec_free(&repls);
        ll_strvec_free(&final_repls);
        return 0;
    }
    char *msg = NULL;
    const char *raw_msg = e->message;
    if (raw_msg && (strncmp(raw_msg, "http://", 7) == 0 || strncmp(raw_msg, "https://", 8) == 0))
        raw_msg = NULL;
    if (raw_msg) {
        msg = strdup(raw_msg);
    } else {
        /* build <suggestion> markup from raw replacements */
        ll_strvec parts = {0};
        for (size_t k = 0; k < repls.n; k++) {
            if (k > 0) {
                const char *sep = (k == repls.n - 1) ? (d->sugg_sep ? d->sugg_sep : ", ")
                                                      : ", ";
                ll_strvec_push(&parts, sep);
            }
            ll_strvec_push(&parts, "<suggestion>");
            ll_strvec_push(&parts, repls.items[k]);
            ll_strvec_push(&parts, "</suggestion>");
        }
        size_t total = 1;
        for (size_t k = 0; k < parts.n; k++) total += strlen(parts.items[k]);
        char *markup = (char *)malloc(total);
        if (markup) {
            markup[0] = '\0';
            for (size_t k = 0; k < parts.n; k++) strcat(markup, parts.items[k]);
        }
        ll_strvec_free(&parts);
        char *m1 = replace_first_literal(d->msg_template, "$match", original_str);
        char *m2 = m1 ? replace_first_literal(m1, "$suggestions", markup ? markup : "") : NULL;
        free(m1);
        free(markup);
        msg = m2;
    }
    if (!msg) {
        ll_strvec_free(&repls);
        ll_strvec_free(&final_repls);
        return -1;
    }
    char *rid = NULL;
    if (d->sub_rule_ids) {
        size_t rl = strlen(rule->id) + strlen(original_str) + 2;
        char *tmp = (char *)malloc(rl);
        if (tmp) {
            snprintf(tmp, rl, "%s_%s", rule->id, original_str);
            rid = ll_native_to_id(lang, tmp);
            free(tmp);
        }
    }
    int rc = push_match_id(out, rule, from_pos, to_pos, msg, d->short_desc,
                           d->rule_has_suggestions ? &final_repls : NULL, rid);
    free(rid);
    free(msg);
    ll_strvec_free(&repls);
    ll_strvec_free(&final_repls);
    if (rc != 0) return -1;
    /* if the new match contains the previous one, remove the previous one */
    if (out->n >= 2) {
        ll_rule_match *prev = &out->items[out->n - 2];
        ll_rule_match *cur = &out->items[out->n - 1];
        if (prev->from >= cur->from && prev->to <= cur->to) {
            free_match_one(prev);
            out->items[out->n - 2] = *cur;
            memset(cur, 0, sizeof(*cur));
            out->n--;
        }
    }
    return 0;
}

static int asr2_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens,
                      const char *text, ll_rule_match_vec *out) {
    (void)text;
    replace_data *d = (replace_data *)ll_native_rule_data(lang, rule);
    if (!d) return 0;
    if (n_tokens < 2) return 0;
    size_t sent_start = 1, covered = 0;
    while (sent_start < n_tokens && is_punctuation_start(tokens[sent_start].text ? tokens[sent_start].text : ""))
        sent_start++;
    for (size_t start = sent_start; start < n_tokens; start++) {
        if (is_skipped(d, &tokens[start])) continue;
        const char *tok = tokens[start].text ? tokens[start].text : "";
        if (!*tok) continue;
        /* concatenate adjacent tokens without whitespace */
        char *joined = strdup(tok);
        if (!joined) return -1;
        size_t k = start + 1;
        while (k < n_tokens && !token_ws_before(tokens, k)) {
            const char *nt = tokens[k].text ? tokens[k].text : "";
            size_t jl = strlen(joined), nl = strlen(nt);
            char *nj = (char *)realloc(joined, jl + nl + 1);
            if (!nj) {
                free(joined);
                return -1;
            }
            joined = nj;
            memcpy(joined + jl, nt, nl + 1);
            k++;
        }
        char *tok_key = d->case_sensitive ? strdup(joined) : ll_utf8_tolower(joined);
        free(joined);
        if (!tok_key) return -1;
        int *max_tokens = (int *)ll_strmap_get(&d->start_space, tok_key);
        if (max_tokens) {
            int max_token_len = *max_tokens;
            char *key_builder = NULL;
            size_t kb_len = 0, kb_cap = 0;
            for (size_t end = start; end < n_tokens && end - start < 20; end++) {
                size_t add_len = strlen(tokens[end].text ? tokens[end].text : "") + 2;
                if (kb_len + add_len + 2 > kb_cap) {
                    size_t nc = (kb_len + add_len + 2) * 2;
                    char *nb = (char *)realloc(key_builder, nc);
                    if (!nb) {
                        free(key_builder);
                        free(tok_key);
                        return -1;
                    }
                    key_builder = nb;
                    kb_cap = nc;
                }
                if (end > start && token_ws_before(tokens, end)) {
                    key_builder[kb_len++] = ' ';
                }
                const char *tt = tokens[end].text ? tokens[end].text : "";
                size_t tl = strlen(tt);
                memcpy(key_builder + kb_len, tt, tl);
                kb_len += tl;
                key_builder[kb_len] = '\0';
                const char *original_str = key_builder;
                int spaces = 0;
                for (size_t q = 0; q < kb_len; q++)
                    if (key_builder[q] == ' ') spaces++;
                if (spaces + 1 > max_token_len) break;
                if (spaces > 0) {
                    char *key_str = d->case_sensitive ? strdup(original_str)
                                                      : ll_utf8_tolower(original_str);
                    if (!key_str) {
                        free(key_builder);
                        free(tok_key);
                        return -1;
                    }
                    sr2_entry *e = (sr2_entry *)ll_strmap_get(&d->full_space, key_str);
                    free(key_str);
                    if (asr2_create_match(lang, d, rule, out, e, start, end, original_str, tokens,
                                          n_tokens, sent_start, &covered) != 0) {
                        free(key_builder);
                        free(tok_key);
                        return -1;
                    }
                }
            }
            free(key_builder);
        }
        /* no-space path: check first character */
        uint32_t cp = 0;
        size_t cl = ll_utf8_decode(tok_key, &cp);
        if (cl == 0) cl = 1;
        char first[8];
        if (cl >= sizeof(first)) cl = sizeof(first) - 1;
        memcpy(first, tok_key, cl);
        first[cl] = '\0';
        if (ll_strmap_get(&d->start_nospace, first)) {
            char *key_builder = NULL;
            size_t kb_len = 0, kb_cap = 0;
            for (size_t end = start; end < n_tokens && end - start < 20; end++) {
                if (end > start && token_ws_before(tokens, end)) break;
                const char *tt = tokens[end].text ? tokens[end].text : "";
                size_t tl = strlen(tt);
                if (kb_len + tl + 2 > kb_cap) {
                    size_t nc = (kb_len + tl + 2) * 2;
                    char *nb = (char *)realloc(key_builder, nc);
                    if (!nb) {
                        free(key_builder);
                        free(tok_key);
                        return -1;
                    }
                    key_builder = nb;
                    kb_cap = nc;
                }
                memcpy(key_builder + kb_len, tt, tl);
                kb_len += tl;
                key_builder[kb_len] = '\0';
                char *key_str = d->case_sensitive ? strdup(key_builder)
                                                  : ll_utf8_tolower(key_builder);
                if (!key_str) {
                    free(key_builder);
                    free(tok_key);
                    return -1;
                }
                sr2_entry *e = (sr2_entry *)ll_strmap_get(&d->full_nospace, key_str);
                free(key_str);
                if (asr2_create_match(lang, d, rule, out, e, start, end, key_builder, tokens,
                                      n_tokens, sent_start, &covered) != 0) {
                    free(key_builder);
                    free(tok_key);
                    return -1;
                }
            }
            free(key_builder);
        }
        free(tok_key);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Registration                                                       */
/* ------------------------------------------------------------------ */

static replace_data *new_replace_data(int asr2) {
    replace_data *d = (replace_data *)calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->asr2 = asr2;
    d->case_sensitive = 1;
    d->check_lemmas = 1;
    d->rule_has_suggestions = 1;
    d->sugg_sep = ", ";
    ll_strmap_init(&d->asr1);
    ll_strmap_init(&d->full_space);
    ll_strmap_init(&d->full_nospace);
    ll_strmap_init(&d->start_space);
    ll_strmap_init(&d->start_nospace);
    return d;
}

static int add_asr1(ll_language *lang, const char *lang_code, const char *data_dir,
                    const char *id, const char *name, const char *cat_id, const char *cat_name,
                    const char *type, const char *desc, const char *short_desc,
                    asr1_variant variant, const char *const *files, size_t n_files,
                    int case_sensitive, int ignore_tagged, int check_lemmas, int sub_ids,
                    char *err, size_t errsz) {
    replace_data *d = new_replace_data(0);
    if (!d) return -1;
    d->variant = variant;
    d->desc = desc;
    d->short_desc = short_desc;
    d->case_sensitive = case_sensitive;
    d->ignore_tagged = ignore_tagged;
    d->check_lemmas = check_lemmas;
    d->sub_rule_ids = sub_ids;
    for (size_t i = 0; i < n_files; i++) {
        if (load_asr1_file(d, data_dir, files[i]) != 0) {
            replace_data_free(d);
            ll_set_error(err, errsz, "cannot load replacement data %s for %s", files[i], lang_code);
            return -1;
        }
    }
    if (ll_native_add_rule(lang, id, name, cat_id, cat_name, type, NULL, 0, 0,
                           asr1_match_generic, NULL, d, replace_data_free, err, errsz) != 0)
        return -1;
    return 0;
}

static int add_asr2(ll_language *lang, const char *data_dir, const char *id, const char *name,
                    const char *cat_id, const char *cat_name, const char *type, const char *url,
                    int default_off, int picky, const char *desc, const char *short_desc,
                    const char *msg_template, const char *sugg_sep, int case_sensitive,
                    int sub_ids, int rule_has_suggestions, const char *const *files,
                    size_t n_files, char *err, size_t errsz) {
    replace_data *d = new_replace_data(1);
    if (!d) return -1;
    d->case_sensitive = case_sensitive;
    d->sub_rule_ids = sub_ids;
    d->rule_has_suggestions = rule_has_suggestions;
    d->desc = desc;
    d->short_desc = short_desc;
    d->msg_template = msg_template;
    d->sugg_sep = sugg_sep;
    for (size_t i = 0; i < n_files; i++) {
        if (load_asr2_file(d, data_dir, files[i]) != 0) {
            replace_data_free(d);
            ll_set_error(err, errsz, "cannot load replacement data %s", files[i]);
            return -1;
        }
    }
    if (ll_native_add_rule(lang, id, name, cat_id, cat_name, type, url, default_off, picky,
                           asr2_match, NULL, d, replace_data_free, err, errsz) != 0)
        return -1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Portuguese                                                         */
/* ------------------------------------------------------------------ */

#define PT_ALL 1u
#define PT_BRAZIL 2u
#define PT_PORTUGAL 4u

typedef struct {
    int asr2;
    unsigned variants;
    const char *id, *file, *cat_id, *type, *name, *short_desc, *msg, *url;
    int case_sensitive, check_lemmas, sub_ids, default_off;
    unsigned skip_tokens;
} pt_replace_rule;

#define PT_WIKI "https://pt.wikipedia.org/wiki/"
#define PT_REFORM_URL \
    PT_WIKI "Lista_das_alterações_previstas_pelo_acordo_ortográfico_de_1990"

/* clang-format off */
#define PT_PHRASES(variants, id, file, cat, type, name, short_desc, msg, url, off, skip) \
    {1, variants, id, file, cat, type, name, short_desc, msg, url, 0, 0, 1, off, skip}
#define PT_BARBARISMS(variants, file) \
    PT_PHRASES(variants, "PT_BARBARISMS_REPLACE", file, "STYLE", "locale-violation", \
               "Palavras de origem estrangeira evitáveis: $match", "Estrangeirismo", \
               "\"$match\" é um estrangeirismo. É preferível dizer $suggestions.", \
               PT_WIKI "Estrangeirismo", 0, SKIP_IMMUNIZED | SKIP_PROPER_NOUNS | SKIP_ENGLISH)
#define PT_ARCHAISMS(variants, file) \
    PT_PHRASES(variants, "PT_ARCHAISMS_REPLACE", file, "STYLE", "locale-violation", \
               "Palavras arcaicas evitáveis", "Arcaísmo", \
               "\"$match\" é um arcaísmo. É preferível dizer $suggestions.", \
               PT_WIKI "Arca%C3%ADsmo", 0, 0)
#define PT_CLICHES(variants, file) \
    PT_PHRASES(variants, "PT_CLICHE_REPLACE", file, "STYLE", "style", \
               "Frases-feitas e expressões idiomáticas: $match", "Frase-feita", \
               "\"$match\" é uma frase-feita. É preferível dizer $suggestions.", \
               PT_WIKI "Clichê", 0, 0)
#define PT_REDUNDANCIES(variants, file) \
    PT_PHRASES(variants, "PT_REDUNDANCY_REPLACE", file, "REDUNDANCY", "style", \
               "1. Pleonasmos e redundâncias: $match", "Pleonasmo", \
               "\"$match\" é um pleonasmo. É preferível dizer $suggestions", \
               PT_WIKI "Pleonasmo", 0, 0)
#define PT_WORDINESS(variants, file) \
    PT_PHRASES(variants, "PT_WORDINESS_REPLACE", file, "REDUNDANCY", "style", \
               "2. Expressões prolixas: $match", "Expressão prolixa", \
               "\"$match\" é uma expressão prolixa. É preferível dizer $suggestions.", \
               PT_WIKI "V%C3%ADcio_de_linguagem#Prolixidade_ou_preciosismo", 0, 0)
#define PT_WIKIPEDIA(variants, file) \
    PT_PHRASES(variants, "PT_WIKIPEDIA_COMMON_ERRORS", file, "WIKIPEDIA", "grammar", \
               "Erros frequentes nos artigos da Wikipédia: $match", \
               "Erro gramatical ou de normativa", \
               "Possível erro em \"$match\". Prefira $suggestions", \
               PT_WIKI "Wikip%C3%A9dia:Lista_de_erros_comuns/M%C3%A1quinas", 0, 0)

/* As in LanguageTool, the variants register second instances of some rules
 * with their own word lists. A NULL message is the generic spelling one. */
static const pt_replace_rule PT_REPLACE_RULES[] = {
    {0, PT_ALL, "PT_SIMPLE_REPLACE_ORTHOGRAPHY", "replace_orthography.txt", "TYPOS",
     "misspelling", "Possível erro ortográfico", "Erro ortográfico", NULL, NULL, 0, 1, 1, 0, 0},
    {0, PT_ALL, "PT_SIMPLE_REPLACE", "replace.txt", "STYLE", "locale-violation",
     "Palavras estrangeiras facilmente confundidas em Português", "Estrangeirismo",
     "'$match' é um estrangeirismo. Em Português é mais comum usar: $suggestions.",
     PT_WIKI "Estrangeirismo", 0, 1, 1, 0, 0},
    PT_BARBARISMS(PT_ALL, "barbarisms.txt"),
    PT_CLICHES(PT_ALL, "cliches.txt"),
    PT_REDUNDANCIES(PT_ALL, "redundancies.txt"),
    PT_WORDINESS(PT_ALL, "wordiness.txt"),
    PT_WIKIPEDIA(PT_ALL, "wikipedia.txt"),
    PT_PHRASES(PT_ALL, "PT_DIACRITICS_REPLACE", "diacritics.txt", "TYPOS", "misspelling",
               "Palavras estrangeiras com diacríticos: $match",
               "A palavra estrangeira original tem diacrítico",
               "'$match' é uma expressão estrangeira importada cuja grafia tem diacríticos. "
               "É preferível escrever $suggestions",
               "http://escreverbem.com.br/o-frances-no-portugues-2/", 1, 0),
    {0, PT_ALL, "PT_ENGLISH_CONTRACTION_ORTHOGRAPHY", "english_contractions.txt", "TYPOS",
     "misspelling", "Ortografia de contrações inglesas", "Erro de ortografia inglesa",
     "Caso seja uma contração da língua inglesa, prefira \"$first\".", NULL, 1, 0, 0, 0, 0},
    {0, PT_PORTUGAL, "PT_AGREEMENT_REPLACE", "AOreplace.txt", "TYPOS", "misspelling",
     "Palavras alteradas pelo Acordo Ortográfico de 90", "Forma do Acordo Ortográfico de 45.",
     "'$match' é uma forma do antigo acordo ortográfico. No novo acordo ortográfico, a palavra "
     "escreve-se assim: $suggestions.", PT_REFORM_URL, 0, 1, 1, 0, 0},
    PT_PHRASES(PT_BRAZIL, "PT_BR_SIMPLE_REPLACE", "pt-BR/replace.txt", "STYLE",
               "locale-violation", "Palavras portuguesas facilmente confundidas com as do Brasil",
               "Palavra do português de Portugal",
               "\"$match\" é uma expressão usada sobretudo em Portugal. No português brasileiro "
               "diz-se $suggestions", NULL, 0, SKIP_IMMUNIZED | SKIP_PROPER_NOUNS),
    PT_PHRASES(PT_PORTUGAL, "PT_PT_SIMPLE_REPLACE", "pt-PT/replace.txt", "STYLE",
               "locale-violation", "Brasileirismo: 1. palavras confundidas com as de Portugal",
               "Palavra de português do Brasil",
               "'$match' é uma expressão brasileira, em português de Portugal utiliza-se: "
               "$suggestions", NULL, 0, SKIP_IMMUNIZED | SKIP_PROPER_NOUNS),
    PT_BARBARISMS(PT_BRAZIL, "pt-BR/barbarisms.txt"),
    PT_ARCHAISMS(PT_BRAZIL, "pt-BR/archaisms.txt"),
    PT_CLICHES(PT_BRAZIL, "pt-BR/cliches.txt"),
    PT_REDUNDANCIES(PT_BRAZIL, "pt-BR/redundancies.txt"),
    PT_WORDINESS(PT_BRAZIL, "pt-BR/wordiness.txt"),
    PT_WIKIPEDIA(PT_BRAZIL, "pt-BR/wikipedia.txt"),
    PT_BARBARISMS(PT_PORTUGAL, "pt-PT/barbarisms.txt"),
    PT_ARCHAISMS(PT_PORTUGAL, "pt-PT/archaisms.txt"),
    PT_CLICHES(PT_PORTUGAL, "pt-PT/cliches.txt"),
    PT_REDUNDANCIES(PT_PORTUGAL, "pt-PT/redundancies.txt"),
    PT_WORDINESS(PT_PORTUGAL, "pt-PT/wordiness.txt"),
    PT_WIKIPEDIA(PT_PORTUGAL, "pt-PT/wikipedia.txt"),
};
/* clang-format on */

static int init_portuguese(ll_language *lang, const char *code, const char *data_dir, char *err,
                           size_t errsz) {
    int brazil = strcmp(code, "pt-BR") == 0;
    unsigned mask = PT_ALL | (brazil ? PT_BRAZIL : 0u) |
                    (strcmp(code, "pt-PT") == 0 ? PT_PORTUGAL : 0u);
    for (size_t i = 0; i < sizeof(PT_REPLACE_RULES) / sizeof(PT_REPLACE_RULES[0]); i++) {
        const pt_replace_rule *r = &PT_REPLACE_RULES[i];
        if (!(r->variants & mask)) continue;
        replace_data *d = new_replace_data(r->asr2);
        if (!d) return -1;
        d->variant = ASR1_TEMPLATE;
        d->case_sensitive = r->case_sensitive;
        d->check_lemmas = r->check_lemmas;
        d->sub_rule_ids = r->sub_ids;
        d->skip_tokens = r->skip_tokens;
        d->desc = r->name;
        d->short_desc = r->short_desc;
        d->sugg_sep = " ou ";
        d->msg_template = r->msg      ? r->msg
                          : brazil ? "Encontrado possível erro de ortografia."
                                   : "Possível erro ortográfico";
        if ((r->asr2 ? load_asr2_file(d, data_dir, r->file)
                     : load_asr1_file(d, data_dir, r->file)) != 0) {
            replace_data_free(d);
            ll_set_error(err, errsz, "cannot load replacement data %s", r->file);
            return -1;
        }
        if (ll_native_add_rule(lang, r->id, r->name, r->cat_id,
                               ll_portuguese_category(code, r->cat_id), r->type, r->url,
                               r->default_off, 0, r->asr2 ? asr2_match : asr1_match_generic, NULL,
                               d, replace_data_free, err, errsz) != 0)
            return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Catalan                                                            */
/* ------------------------------------------------------------------ */

static int init_catalan(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    /* clang-format off */
    static const struct {
        int asr2;
        const char *id, *files[2], *cat_id, *cat_name, *type, *name, *short_desc, *msg, *url;
        int sub_ids, ignore_tagged, picky_off, check_case, skip_in_english, fit;
        unsigned skip_tokens;
    } rules[] = {
        {0, "CA_SIMPLE_REPLACE_BALEARIC", {"replace_balearic.txt"}, "TYPOS", "Errors ortogràfics", "grammar",
         "Suggeriments per a formes balears: $match", "Possible error ortogràfic.",
         "Possible error ortogràfic (forma verbal vàlida en la varietat balear).", NULL,
         1, 0, 0, 0, 0, 0, SKIP_PROPER_NOUNS | SKIP_ENGLISH},
        {0, "CA_SIMPLE_REPLACE_SIMPLE", {"replace.txt", "replace_custom.txt"}, "TYPOS", "Errors ortogràfics",
         "grammar", "Paraula incorrecta: $match", "Paraula incorrecta", "¿Volíeu dir «$first»?", NULL,
         1, 1, 0, 0, 0, 1, 0},
        {1, "CA_SIMPLE_REPLACE_MULTIWORDS", {"replace_multiwords.txt"}, "GRAMMAR", "Gramàtica", "grammar",
         "Expressions inadequades: $match", "Expressió inadequada", "Expressió incorrecta.", NULL,
         1, 0, 0, 0, 0, 0, 0},
        {0, "CA_SIMPLE_REPLACE_DIACRITICS_IEC", {"replace_diacritics_iec.txt"}, "DIACRITICS_IEC",
         "Z) Accents diacrítics segons l'IEC", "grammar",
         "Accents diacrítics segons les normes noves (2017): $match", "Hi sobra l'accent.",
         "Hi sobra l'accent diacrític (segons les normes noves).", NULL,
         1, 0, 0, 0, 0, 0, SKIP_PROPER_NOUNS},
        {1, "CA_SIMPLE_REPLACE_ANGLICISM", {"replace_anglicism.txt"}, "STYLE", "Estil", "style",
         "Anglicismes innecessaris: $match", "Anglicisme innecessari",
         "Anglicisme innecessari. Considereu fer servir una altra paraula.", NULL,
         1, 0, 0, 0, 1, 0, SKIP_LONG_PROPER_NOUNS | SKIP_IMMUNIZED | SKIP_IGNORED},
        {1, "CA_CHECKCASE", {"check_case.txt"}, "CASING", "Majúscules i minúscules", "typographical",
         "Comprova majúscules i minúscules: $match", "Majúscules i minúscules",
         "Majúscules i minúscules recomanades. Alguns llibres d'estil poden suggerir solucions diferents en "
         "alguns casos.", NULL,
         1, 0, 0, 1, 0, 0, 0},
        {0, "ADVERBIS_MENT", {"replace_adverbs_ment.txt"}, "PICKY_STYLE", "regles d'estil, mode perfeccionaista",
         "style", "Alternatives a adverbis acabats en -ment: $match", "Alternatives a adverbis acabats en -ment",
         "A vegades s'abusa dels adverbis acabats en -ment en detriment de formes més àgils.",
         "https://esadir.cat/gramatica/sintaxi/advermanera",
         0, 0, 1, 0, 0, 0, 0},
    };
    /* clang-format on */
    for (size_t i = 0; i < sizeof(rules) / sizeof(rules[0]); i++) {
        replace_data *d = new_replace_data(rules[i].asr2);
        if (!d) return -1;
        d->variant = ASR1_TEMPLATE;
        d->case_sensitive = d->check_lemmas = 0;
        d->desc = rules[i].name;
        d->short_desc = rules[i].short_desc;
        d->msg_template = rules[i].msg;
        d->sub_rule_ids = rules[i].sub_ids;
        d->ignore_tagged = rules[i].ignore_tagged;
        d->check_case = rules[i].check_case;
        d->skip_in_english = rules[i].skip_in_english;
        d->skip_tokens = rules[i].skip_tokens;
        if (rules[i].fit) d->accept = ll_catalan_fit_replacement;
        for (size_t k = 0; k < 2 && rules[i].files[k]; k++)
            if ((d->asr2 ? load_asr2_file(d, data_dir, rules[i].files[k])
                         : load_asr1_file(d, data_dir, rules[i].files[k])) != 0) {
                replace_data_free(d);
                ll_set_error(err, errsz, "cannot load replacement data %s", rules[i].files[k]);
                return -1;
            }
        if (ll_native_add_rule(lang, rules[i].id, rules[i].name, rules[i].cat_id, rules[i].cat_name,
                               rules[i].type, rules[i].url, rules[i].picky_off, rules[i].picky_off,
                               d->asr2 ? asr2_match : asr1_match_generic, NULL, d, replace_data_free,
                               err, errsz) != 0)
            return -1;
    }
    return 0;
}

/* Adapter for Spanish verbs. */
static int asr1_verbs_adapter(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t nt,
                              const char *text, ll_rule_match_vec *out) {
    (void)text;
    return asr1_match_verbs(lang, rule, tokens, nt, out);
}

int ll_replace_native_rules_init(ll_language *lang, const char *lang_code,
                                 const char *data_dir, char *err, size_t errsz) {
    if (!lang || !lang_code || !data_dir) return 0;
    if (ll_is_portuguese_code(lang_code))
        return init_portuguese(lang, lang_code, data_dir, err, errsz);
    if (ll_is_catalan_code(lang_code)) return init_catalan(lang, data_dir, err, errsz);
    if (ll_is_german_code(lang_code)) {
        static const char *const files[] = {"replace.txt", "replace_custom.txt"};
        static const char *const name = "Prüft auf bestimmte falsche Wörter/Phrasen: $match";
        return add_asr2(lang, data_dir, "DE_SIMPLE_REPLACE", name, "MISC", "Sonstiges",
                        "uncategorized", NULL, 0, 0, name, "Falsches Wort",
                        "Meinten Sie vielleicht $suggestions?", ", ", 0, 1, 1, files, 2, err,
                        errsz);
    }
    int is_es = strcmp(lang_code, "es") == 0;
    int is_gl = strcmp(lang_code, "gl") == 0;
    int is_ro = strcmp(lang_code, "ro") == 0;
    int is_fr = strcmp(lang_code, "fr") == 0;
    int is_en = strncmp(lang_code, "en", 2) == 0 && (lang_code[2] == '\0' || lang_code[2] == '-');
    if (is_es) {
        const char *files[] = {"replace.txt", "replace_custom.txt"};
        if (add_asr1(lang, lang_code, data_dir, "ES_SIMPLE_REPLACE_SIMPLE",
                     "Palabra incorrecta: $match", "TYPOS", "Posible error ortográfico",
                     "misspelling", "Palabra incorrecta: $match", "Palabra incorrecta",
                     ASR1_ES_SIMPLE, files, 2, 0, 1, 0, 1, err, errsz) != 0)
            return -1;
        {
            replace_data *d = new_replace_data(0);
            if (!d) return -1;
            d->variant = ASR1_ES_VERBS;
            d->desc = "Detecta verbos incorrectos y propone sugerencias.";
            d->short_desc = "Verbo incorrecto";
            d->case_sensitive = 1;
            d->ignore_tagged = 1;
            d->check_lemmas = 1;
            d->sub_rule_ids = 1;
            if (load_asr1_file(d, data_dir, "replace_verbs.txt") != 0) {
                replace_data_free(d);
                ll_set_error(err, errsz, "cannot load replace_verbs.txt");
                return -1;
            }
            if (ll_native_add_rule(lang, "ES_SIMPLE_REPLACE_VERBS",
                                   "Detecta verbos incorrectos y propone sugerencias.", "TYPOS",
                                   "Posible error ortográfico", "misspelling", NULL, 0, 0,
                                   asr1_verbs_adapter, NULL, d, replace_data_free, err,
                                   errsz) != 0)
                return -1;
        }
        {
            const char *files[] = {"wikipedia.txt"};
            if (add_asr2(lang, data_dir, "ES_WIKIPEDIA_COMMON_ERRORS",
                         "Errores frecuentes en los artículos de la Wikipedia", "WIKIPEDIA",
                         "Reglas específicas para Wikipedia", "grammar",
                         "https://es.wikipedia.org/wiki/Wikipedia:Lista_de_errores_ortogr%C3%A1ficos_comunes/M%C3%A1quinas",
                         1, 0, "Errores frecuentes en los artículos de la Wikipedia",
                         "Error gramatical u ortográfico",
                         "'$match' es una expresión errónea. Pruebe a utilizar $suggestions", " o ",
                         0, 0, 1, files, 1, err, errsz) != 0)
                return -1;
        }
    } else if (is_gl) {
        const char *f1[] = {"words.txt"};
        if (add_asr1(lang, lang_code, data_dir, "GL_SIMPLE_REPLACE",
                     "Corrección de erros léxicos (barbarismos).", "MISC", "Miscelánea",
                     "uncategorized", "Corrección de erros léxicos (barbarismos).", "Erros léxicos",
                     ASR1_GL_SIMPLE, f1, 1, 0, 0, 1, 0, err, errsz) != 0)
            return -1;
        const char *f2[] = {"spanish.txt"};
        if (add_asr1(lang, lang_code, data_dir, "GL_CAST_WORDS",
                     "Corrección de erros léxicos (castelanismos).", "MISC", "Miscelánea",
                     "uncategorized", "Corrección de erros léxicos (castelanismos).",
                     "Castelanismos léxicos", ASR1_GL_CAST, f2, 1, 0, 0, 1, 0, err, errsz) != 0)
            return -1;
        const char *f3[] = {"redundancies.txt"};
        if (add_asr2(lang, data_dir, "GL_REDUNDANCY_REPLACE", "1. Pleonasmos e redundancias",
                     "REDUNDANCY", "Redundancia", "style", "https://gl.wikipedia.org/wiki/Pleonasmo",
                     0, 0, "1. Pleonasmos e redundancias", "Pleonasmo",
                     "'$match' é un pleonasmo. É preferible dicir $suggestions", " ou ", 0, 0, 1,
                     f3, 1, err, errsz) != 0)
            return -1;
        const char *f4[] = {"wordiness.txt"};
        if (add_asr2(lang, data_dir, "GL_WORDINESS_REPLACE", "2. Expresións prolixas",
                     "REDUNDANCY", "Redundancia", "style", NULL, 0, 0, "2. Expresións prolixas",
                     "Expresión prolixa",
                     "'$match' é unha expresión innecesariamente complexa. É preferíbel dicir $suggestions",
                     " ou ", 0, 0, 1, f4, 1, err, errsz) != 0)
            return -1;
        const char *f5[] = {"barbarisms.txt"};
        if (add_asr2(lang, data_dir, "GL_BARBARISM_REPLACE",
                     "Palabras de orixe estranxeira evitábeis", "STYLE", "Estilo",
                     "locale-violation", "https://gl.wikipedia.org/wiki/Xenismo", 0, 0,
                     "Palabras de orixe estranxeira evitábeis", "Xenismo",
                     "'$match' é un xenismo. É preferíbel dicir $suggestions", " ou ", 0, 0, 1,
                     f5, 1, err, errsz) != 0)
            return -1;
        const char *f6[] = {"wikipedia.txt"};
        if (add_asr2(lang, data_dir, "GL_WIKIPEDIA_COMMON_ERRORS",
                     "Erros frecuentes nos artigos da Wikipedia", "WIKIPEDIA",
                     "Regras específicas da Wikipedia", "grammar",
                     "https://gl.wikipedia.org/wiki/Wikipedia:Erros_de_ortograf%C3%ADa_e_desviaci%C3%B3ns",
                     0, 0, "Erros frecuentes nos artigos da Wikipedia",
                     "Erro gramatical ou de normativa",
                     "'$match' é un erro. Considere utilizar $suggestions", " ou ", 0, 0, 1, f6, 1,
                     err, errsz) != 0)
            return -1;
    } else if (is_ro) {
        const char *f[] = {"replace.txt"};
        if (add_asr2(lang, data_dir, "RO_SIMPLE_REPLACE",
                     "Cuvinte sau grupuri de cuvinte incorecte sau ieșite din uz", "MISC", "Diverse",
                     "uncategorized", NULL, 0, 0,
                     "Cuvinte sau grupuri de cuvinte incorecte sau ieșite din uz",
                     "Cuvânt incorect sau ieșit din uz",
                     "'$match' este incorect sau ieșit din uz, folosiți $suggestions", " sau ", 0,
                     0, 1, f, 1, err, errsz) != 0)
            return -1;
    } else if (is_fr) {
        const char *files[] = {"replace.txt", "replace_custom.txt"};
        if (add_asr1(lang, lang_code, data_dir, "FR_SIMPLE_REPLACE_SIMPLE",
                     "Mot incorrect : $match", "TYPOS", "Faute de frappe possible",
                     "misspelling", "Mot incorrect : $match", "Mot incorrect", ASR1_FR_SIMPLE,
                     files, 2, 0, 1, 0, 1, err, errsz) != 0)
            return -1;
    } else if (is_en) {
        const char *f1[] = {"replace.txt", "replace_custom.txt"};
        if (add_asr2(lang, data_dir, "EN_SIMPLE_REPLACE",
                     "Check for wrong words/phrases: $match", "MISC", "Miscellaneous",
                     "uncategorized", NULL, 0, 0, "Check for wrong words/phrases: $match",
                     "Wrong word", "Did you mean $suggestions?", ", ", 0, 1, 1, f1, 2, err,
                     errsz) != 0)
            return -1;
        const char *f2[] = {"replace_profanity.txt"};
        if (add_asr2(lang, data_dir, "PROFANITY", "Profanity", "STYLE", "Style", "style",
                     "https://en.wiktionary.org/wiki/Category:English_offensive_terms", 0, 1,
                     "Profanity", "Profanity", "This expression can be considered offensive.",
                     ", ", 0, 0, 0, f2, 1, err, errsz) != 0)
            return -1;
        const char *f3[] = {"diacritics.txt"};
        if (add_asr2(lang, data_dir, "EN_DIACRITICS_REPLACE_ORTHOGRAPHY",
                     "Suggest diacritics for '$match'", "TYPOS", "Possible Typo", "misspelling",
                     "https://en.wikipedia.org/wiki/English_terms_with_diacritical_marks", 0, 0,
                     "Suggest diacritics for '$match'", "The original word has a diacritic",
                     "'$match' is an imported foreign name or expression, which originally has a diacritic.",
                     " or ", 0, 1, 1, f3, 1, err, errsz) != 0)
            return -1;
        const char *f4[] = {"wordiness.txt"};
        if (add_asr2(lang, data_dir, "EN_PLAIN_ENGLISH_REPLACE", "1. Wordiness (General)",
                     "PLAIN_ENGLISH", "Plain English", "style",
                     "https://en.wikipedia.org/wiki/List_of_plain_English_words_and_phrases", 1, 0,
                     "1. Wordiness (General)", "Wordiness",
                     "'$match' is a wordy or complex expression. In some cases, it might be preferable to use $suggestions.",
                     " or ", 0, 0, 1, f4, 1, err, errsz) != 0)
            return -1;
        const char *f5[] = {"redundancies.txt"};
        if (add_asr2(lang, data_dir, "EN_REDUNDANCY_REPLACE", "1. Redundancy (General)",
                     "REDUNDANCY", "Redundant Phrases", "style",
                     "https://en.wikipedia.org/wiki/Redundancy_(linguistics)", 1, 0,
                     "1. Redundancy (General)", "Redundancy",
                     "'$match' is a redundancy. In some cases, it might be preferable to use $suggestions",
                     " or ", 0, 0, 1, f5, 1, err, errsz) != 0)
            return -1;
        const char *f6[] = {"contractions.txt"};
        if (add_asr1(lang, lang_code, data_dir, "EN_CONTRACTION_SPELLING",
                     "Spelling of English contractions", "TYPOS", "Possible Typo", "misspelling",
                     "Spelling of English contractions", "Spelling mistake",
                     ASR1_EN_CONTRACTION, f6, 1, 1, 0, 0, 0, err, errsz) != 0)
            return -1;
        if (strcmp(lang_code, "en") == 0 || strcmp(lang_code, "en-US") == 0) {
            const char *f7[] = {"en-US/replace.txt"};
            if (add_asr2(lang, data_dir, "EN_US_SIMPLE_REPLACE",
                         "British words easily confused in American English: $match", "STYLE",
                         "Style", "locale-violation", NULL, 0, 0,
                         "British words easily confused in American English: $match",
                         "British word",
                         "'$match' is a common British expression. Consider using expressions more common to American English.",
                         ", ", 0, 1, 1, f7, 1, err, errsz) != 0)
                return -1;
        } else if (strcmp(lang_code, "en-GB") == 0) {
            const char *f7[] = {"en-GB/replace.txt"};
            if (add_asr2(lang, data_dir, "EN_GB_SIMPLE_REPLACE",
                         "American words easily confused in British English: $match", "STYLE",
                         "Style", "locale-violation", NULL, 0, 0,
                         "American words easily confused in British English: $match",
                         "American word",
                         "'$match' is a common American expression. Consider using expressions more common to British English.",
                         ", ", 0, 1, 1, f7, 1, err, errsz) != 0)
                return -1;
        } else if (strcmp(lang_code, "en-NZ") == 0) {
            const char *f7[] = {"en-NZ/replace.txt"};
            if (add_asr2(lang, data_dir, "EN_NZ_SIMPLE_REPLACE",
                         "English words easily confused in New Zealand English", "STYLE", "Style",
                         "locale-violation", NULL, 0, 0,
                         "English words easily confused in New Zealand English",
                         "Not a New Zealand English word",
                         "'$match' is a non-standard expression. Consider using expressions more common to New Zealand English.",
                         ", ", 0, 0, 1, f7, 1, err, errsz) != 0)
                return -1;
        }
    }
    return 0;
}
