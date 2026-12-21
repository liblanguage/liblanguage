#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <threads.h>
#include <time.h>
#include <utf8proc.h>

/* Rule filters used by the French grammar/style rules. */

static pcre2_code *compile_full_pat(const char *pat) {
    if (!pat) return NULL;
    size_t n = strlen(pat);
    char *wrapped = (char *)malloc(n + 16);
    if (!wrapped) return NULL;
    sprintf(wrapped, "\\A(?:%s)\\z", pat);
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)wrapped, PCRE2_ZERO_TERMINATED,
                                     PCRE2_UTF | PCRE2_UCP, &errcode, &erroff, NULL);
    free(wrapped);
    if (code) pcre2_jit_compile(code, PCRE2_JIT_COMPLETE);
    return code;
}

static pcre2_code *compile_full_pat_ci(const char *pat) {
    if (!pat) return NULL;
    size_t n = strlen(pat);
    char *wrapped = (char *)malloc(n + 16);
    if (!wrapped) return NULL;
    sprintf(wrapped, "\\A(?:%s)\\z", pat);
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)wrapped, PCRE2_ZERO_TERMINATED,
                                     PCRE2_UTF | PCRE2_UCP | PCRE2_CASELESS, &errcode, &erroff,
                                     NULL);
    free(wrapped);
    if (code) pcre2_jit_compile(code, PCRE2_JIT_COMPLETE);
    return code;
}

static int re_full(pcre2_code *code, const char *s) {
    if (!code || !s) return 0;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
    if (!md) return 0;
    int rc = pcre2_match(code, (PCRE2_SPTR)s, strlen(s), 0, 0, md, NULL);
    pcre2_match_data_free(md);
    return rc >= 0;
}

static int tok_pos_matches(const ll_token *tok, pcre2_code *re) {
    if (!tok || !re) return 0;
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (!p || !*p) p = "UNKNOWN";
        if (re_full(re, p)) return 1;
    }
    return 0;
}

static const ll_reading *tok_reading_matches(const ll_token *tok, pcre2_code *re) {
    if (!tok || !re) return NULL;
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (!p || !*p) p = "UNKNOWN";
        if (re_full(re, p)) return &tok->readings[i];
    }
    return NULL;
}

static int reading_list_matches(pcre2_code *re, const ll_reading *rs, size_t n) {
    if (!re) return 0;
    for (size_t i = 0; i < n; i++) {
        const char *p = rs && rs[i].pos && *rs[i].pos ? rs[i].pos : "UNKNOWN";
        if (re_full(re, p)) return 1;
    }
    return 0;
}

static int text_matches(const ll_token *tok, pcre2_code *re) {
    if (!tok || !tok->text || !re) return 0;
    return re_full(re, tok->text);
}

static int tok_is_tagged(const ll_token *tok) {
    if (!tok) return 0;
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (!p || !*p) continue;
        if (strcmp(p, "SENT_END") == 0 || strcmp(p, "PARA_END") == 0 ||
            strcmp(p, "SENT_START") == 0)
            continue;
        return 1;
    }
    return 0;
}

static char *replace_all_str(const char *s, const char *from, const char *to) {
    if (!s) return strdup("");
    if (!from || !*from) return strdup(s);
    size_t fl = strlen(from), tl = strlen(to);
    size_t count = 0;
    const char *p = s;
    while ((p = strstr(p, from)) != NULL) {
        count++;
        p += fl;
    }
    if (count == 0) return strdup(s);
    size_t sl = strlen(s);
    char *out = (char *)malloc(sl + count * (tl > fl ? tl - fl : 0) + 1);
    if (!out) return NULL;
    size_t o = 0;
    p = s;
    for (;;) {
        const char *q = strstr(p, from);
        if (!q) break;
        size_t n = (size_t)(q - p);
        memcpy(out + o, p, n);
        o += n;
        memcpy(out + o, to, tl);
        o += tl;
        p = q + fl;
    }
    strcpy(out + o, p);
    return out;
}

static int strvec_contains(const ll_strvec *v, const char *s) {
    if (!v || !s) return 0;
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], s) == 0) return 1;
    return 0;
}

static void strvec_remove_first(ll_strvec *v, const char *s) {
    if (!v || !s) return;
    for (size_t i = 0; i < v->n; i++) {
        if (strcmp(v->items[i], s) == 0) {
            free(v->items[i]);
            for (size_t k = i + 1; k < v->n; k++) v->items[k - 1] = v->items[k];
            v->n--;
            return;
        }
    }
}

static void strvec_insert(ll_strvec *v, size_t idx, const char *s) {
    if (!v || !s) return;
    if (idx > v->n) idx = v->n;
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 16;
        char **ni = (char **)realloc(v->items, nc * sizeof(char *));
        if (!ni) return;
        v->items = ni;
        v->cap = nc;
    }
    memmove(&v->items[idx + 1], &v->items[idx], (v->n - idx) * sizeof(char *));
    v->items[idx] = strdup(s);
    if (v->items[idx]) v->n++;
}

static void rm_set_suggestions(ll_rule_match *rm, ll_strvec *v) {
    for (size_t i = 0; i < rm->n_suggestions; i++) free(rm->suggestions[i]);
    free(rm->suggestions);
    rm->suggestions = v->items;
    rm->n_suggestions = v->n;
    v->items = NULL;
    v->n = v->cap = 0;
}

static void rm_distinct_suggestions(ll_strvec *v) {
    size_t w = 0;
    for (size_t i = 0; i < v->n; i++) {
        int dup = 0;
        for (size_t k = 0; k < w; k++)
            if (strcmp(v->items[k], v->items[i]) == 0) {
                dup = 1;
                break;
            }
        if (dup)
            free(v->items[i]);
        else
            v->items[w++] = v->items[i];
    }
    v->n = w;
}

/* Java AnalyzedSentence.getText()-style copy (normalize typographic apostrophe,
 * optionally delete spaces). */
static char *lt_text_copy(const char *s, size_t len, int remove_spaces) {
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        if (i + 2 < len && (unsigned char)s[i] == 0xE2 && (unsigned char)s[i + 1] == 0x80 &&
            (unsigned char)s[i + 2] == 0x99) {
            out[o++] = '\'';
            i += 3;
        } else if (remove_spaces && s[i] == ' ') {
            i++;
        } else {
            out[o++] = s[i++];
        }
    }
    out[o] = '\0';
    return out;
}

static int filter_get_position(const char *from_str, const ll_token *tokens, int n_tokens,
                               const ll_raw_match *m, const ll_rule_match *rm) {
    if (!from_str) return -1;
    int slice_len = m->last_match - m->first_match + 1;
    if (slice_len < 0) return -1;
    int i;
    if (strncmp(from_str, "marker", 6) == 0) {
        i = 0;
        while (i < slice_len) {
            int idx = m->first_match + i;
            if (idx < 0 || idx >= n_tokens) break;
            const ll_token *t = &tokens[idx];
            if (t->sent_start || t->start < rm->from)
                i++;
            else
                break;
        }
        i++;
        if (strlen(from_str) > 6) i += atoi(from_str + 6);
    } else {
        i = atoi(from_str);
    }
    if (i < 1 || i > slice_len) return -1;
    return i - 1;
}

/* ------------------------------------------------------------------ */
/* SuggestionsFilter                                                  */
/* ------------------------------------------------------------------ */

static int filter_suggestions(ll_rule_match *rm, const ll_filter_args *a) {
    const char *regexp = ll_filter_arg(a, "RemoveSuggestionsRegexp");
    if (!regexp) return 0;
    pcre2_code *re = compile_full_pat_ci(regexp);
    if (!re) return 0;
    ll_strvec kept = {0};
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        if (!re_full(re, rm->suggestions[i])) ll_strvec_push(&kept, rm->suggestions[i]);
    }
    pcre2_code_free(re);
    rm_set_suggestions(rm, &kept);
    return 1;
}

/* ------------------------------------------------------------------ */
/* FrenchSuppressMisspelledSuggestionsFilter                          */
/* ------------------------------------------------------------------ */

static int filter_text_is_misspelled(ll_language *lang, const char *s) {
    if (!lang || !lang->speller || !s) return 0;
    ll_raw_token_vec raw = {0};
    if (ll_tokenize(lang, s, &raw) != 0) return 0;
    int miss = 0;
    for (size_t i = 0; i < raw.n; i++) {
        if (ll_speller_is_misspelled(lang->speller, raw.items[i].text)) {
            miss = 1;
            break;
        }
    }
    ll_raw_token_vec_free(&raw);
    return miss;
}

static int filter_suppress_misspelled(ll_rule_match *rm, ll_language *lang,
                                      const ll_filter_args *a) {
    const char *suppress_match = ll_filter_arg(a, "suppressMatch");
    const char *suppress_postag = ll_filter_arg(a, "SuppressPostag");
    const char *filter_postag = ll_filter_arg(a, "FilterPostag");
    if (!suppress_match) return 0;
    int check_postag = (suppress_postag || filter_postag);
    pcre2_code *supp_re = suppress_postag ? compile_full_pat(suppress_postag) : NULL;
    pcre2_code *filt_re = filter_postag ? compile_full_pat(filter_postag) : NULL;
    ll_strvec kept = {0};
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        const char *rep = rm->suggestions[i];
        if (filter_text_is_misspelled(lang, rep)) continue;
        int add = 1;
        if (check_postag) {
            ll_reading *rs = NULL;
            size_t rn = 0;
            ll_french_tag_word(lang, rep, &rs, &rn);
            if (supp_re && reading_list_matches(supp_re, rs, rn)) add = 0;
            if (filt_re && !reading_list_matches(filt_re, rs, rn)) add = 0;
            ll_readings_free(rs, rn);
        }
        if (add) ll_strvec_push(&kept, rep);
    }
    if (supp_re) pcre2_code_free(supp_re);
    if (filt_re) pcre2_code_free(filt_re);
    int b_suppress = strcasecmp(suppress_match, "false") != 0;
    if (kept.n == 0 && b_suppress) {
        ll_strvec_free(&kept);
        return 0;
    }
    rm_set_suggestions(rm, &kept);
    return 1;
}

/* ------------------------------------------------------------------ */
/* FrenchNumberInWordFilter                                           */
/* ------------------------------------------------------------------ */

static int filter_number_in_word(ll_rule_match *rm, ll_language *lang,
                                 const ll_filter_args *a) {
    const char *word = ll_filter_arg(a, "word");
    if (!word) return 0;
    size_t wl = strlen(word);
    char *zero_o = (char *)malloc(wl + 1);
    char *no_num = (char *)malloc(wl + 1);
    if (!zero_o || !no_num) {
        free(zero_o);
        free(no_num);
        return 0;
    }
    size_t o1 = 0, o2 = 0;
    for (size_t i = 0; i < wl; i++) {
        char c = word[i];
        zero_o[o1++] = (c == '0') ? 'o' : c;
        if (c < '0' || c > '9') no_num[o2++] = c;
    }
    zero_o[o1] = '\0';
    no_num[o2] = '\0';
    ll_strvec repl = {0};
    if (strcmp(word, zero_o) != 0 && !ll_speller_is_misspelled(lang->speller, zero_o))
        ll_strvec_push(&repl, zero_o);
    if (!ll_speller_is_misspelled(lang->speller, no_num)) ll_strvec_push(&repl, no_num);
    if (repl.n == 0) ll_french_spelling_word_suggestions(lang, no_num, &repl);
    free(zero_o);
    free(no_num);
    if (repl.n == 0) {
        ll_strvec_free(&repl);
        return 0;
    }
    rm_set_suggestions(rm, &repl);
    return 1;
}

/* ------------------------------------------------------------------ */
/* MakeContractionsFilter                                             */
/* ------------------------------------------------------------------ */

static char *pcre_replace_literal_all(pcre2_code *re, const char *src, const char *repl) {
    if (!re || !src) return NULL;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (!md) return NULL;
    size_t cap = strlen(src) + 16, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) {
        pcre2_match_data_free(md);
        return NULL;
    }
    size_t pos = 0, slen = strlen(src), rlen = strlen(repl);
    while (pos <= slen) {
        int rc = pcre2_match(re, (PCRE2_SPTR)src, slen, pos, 0, md, NULL);
        if (rc < 0) break;
        PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
        size_t ms = (size_t)ov[0], me = (size_t)ov[1];
        if (me < ms || me > slen) break;
        size_t pre = ms - pos;
        if (len + pre + rlen + 1 > cap) {
            cap = (len + pre + rlen + 1) * 2;
            char *nb = (char *)realloc(out, cap);
            if (!nb) {
                free(out);
                pcre2_match_data_free(md);
                return NULL;
            }
            out = nb;
        }
        memcpy(out + len, src + pos, pre);
        len += pre;
        memcpy(out + len, repl, rlen);
        len += rlen;
        pos = me > ms ? me : me + 1;
        if (me == ms) {
            if (pos <= slen) {
                if (len + 2 > cap) {
                    cap *= 2;
                    char *nb = (char *)realloc(out, cap);
                    if (!nb) {
                        free(out);
                        pcre2_match_data_free(md);
                        return NULL;
                    }
                    out = nb;
                }
                out[len++] = src[ms];
            }
        }
    }
    size_t rest = slen - pos;
    if (len + rest + 1 > cap) {
        cap = len + rest + 1;
        char *nb = (char *)realloc(out, cap);
        if (!nb) {
            free(out);
            pcre2_match_data_free(md);
            return NULL;
        }
        out = nb;
    }
    memcpy(out + len, src + pos, rest);
    len += rest;
    out[len] = '\0';
    pcre2_match_data_free(md);
    return out;
}

static char *fr_apply_contractions(const char *s) {
    static const char *const pats[4] = {"\\bde le\\b", "\\b\xC3\xA0 le\\b",
                                        "\\bde les\\b", "\\b\xC3\xA0 les\\b"};
    static const char *const reps[4] = {"du", "au", "des", "aux"};
    char *cur = strdup(s ? s : "");
    if (!cur) return NULL;
    for (int k = 0; k < 4; k++) {
        size_t n = strlen(pats[k]);
        char *wrapped = (char *)malloc(n + 16);
        if (!wrapped) break;
        sprintf(wrapped, "\\A(?:%s)\\z", pats[k]);
        /* compile as non-anchored search pattern */
        size_t pl = strlen(pats[k]);
        int errcode = 0;
        PCRE2_SIZE erroff = 0;
        pcre2_code *re = pcre2_compile((PCRE2_SPTR)pats[k], pl, PCRE2_UTF | PCRE2_UCP | PCRE2_CASELESS,
                                       &errcode, &erroff, NULL);
        free(wrapped);
        if (!re) continue;
        char *nxt = pcre_replace_literal_all(re, cur, reps[k]);
        pcre2_code_free(re);
        if (nxt) {
            free(cur);
            cur = nxt;
        }
    }
    return cur;
}

static int filter_make_contractions(ll_rule_match *rm) {
    ll_strvec out = {0};
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        char *s = fr_apply_contractions(rm->suggestions[i]);
        if (s) ll_strvec_push_owned(&out, s);
        else ll_strvec_push(&out, rm->suggestions[i]);
    }
    rm_set_suggestions(rm, &out);
    return 1;
}

/* ------------------------------------------------------------------ */
/* MultitokenSpellerFilter                                            */
/* ------------------------------------------------------------------ */

static int is_punctuation_mark_str(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp = 0;
    size_t n = ll_utf8_decode(s, &cp);
    if (n == 0 || s[n] != '\0') return 0;
    if (cp == '\'') return 1;
    utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
    switch (cat) {
        case UTF8PROC_CATEGORY_PC: case UTF8PROC_CATEGORY_PD: case UTF8PROC_CATEGORY_PS:
        case UTF8PROC_CATEGORY_PE: case UTF8PROC_CATEGORY_PI: case UTF8PROC_CATEGORY_PF:
        case UTF8PROC_CATEGORY_PO:
            return 1;
        default:
            return 0;
    }
}

static int is_not_word_string(const char *s) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p;) {
        uint32_t cp = 0;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        if (ll_utf8_is_letter(cp)) return 0;
        p += n;
    }
    return 1;
}

static int fr_utf16_len(const char *s) {
    int n = 0;
    for (const char *p = s ? s : ""; *p;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        n += cp > 0xFFFF ? 2 : 1;
        p += k;
    }
    return n;
}

static int filter_multitoken_speller(const ll_token *tokens, int n_tokens, const char *text,
                                     const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    int all_ignored = 1;
    for (int i = m->first_match; i <= m->last_match; i++) {
        if (i < 0 || i >= n_tokens) continue;
        if (!tokens[i].ignore_spelling) {
            all_ignored = 0;
            break;
        }
    }
    if (all_ignored) return 0;
    size_t len = rm->to > rm->from ? rm->to - rm->from : 0;
    char *underlined = lt_text_copy(text ? text + rm->from : "", len, 0);
    if (!underlined) return 0;
    int ulen = fr_utf16_len(underlined);
    int letters = 0;
    for (const char *p = underlined; *p;) {
        uint32_t cp = 0;
        size_t n = ll_utf8_decode(p + 0, &cp);
        if (n == 0) break;
        if (ll_utf8_is_letter(cp)) letters++;
        p += n;
    }
    if (ulen > 50 || letters < 2) {
        free(underlined);
        return 0;
    }
    ll_strvec repl = {0};
    ll_multitoken_get_suggestions_ex(lang->multitoken, lang->speller, underlined, 0, &repl);
    if (repl.n == 0) {
        free(underlined);
        return 0;
    }
    if (ulen > 4 && ll_is_all_uppercase(underlined)) {
        ll_strvec filtered = {0};
        for (size_t i = 0; i < repl.n; i++) {
            char *up = ll_utf8_toupper(repl.items[i]);
            if (!up) continue;
            if (!strvec_contains(&filtered, up) && strcmp(up, underlined) != 0)
                ll_strvec_push_owned(&filtered, up);
            else
                free(up);
        }
        ll_strvec_free(&repl);
        repl = filtered;
    } else {
        int words_start = 1;
        while (words_start < n_tokens &&
               (is_punctuation_mark_str(tokens[words_start].text) ||
                is_not_word_string(tokens[words_start].text)))
            words_start++;
        if (m->first_match == words_start) {
            ll_strvec filtered = {0};
            for (size_t i = 0; i < repl.n; i++) {
                const char *rep = repl.items[i];
                char *lo = ll_utf8_tolower(rep);
                char *newrep = NULL;
                if (lo && strcmp(rep, lo) == 0) newrep = ll_utf8_upper_first(rep);
                free(lo);
                const char *use = newrep ? newrep : rep;
                if (!strvec_contains(&filtered, use) && strcmp(use, underlined) != 0)
                    ll_strvec_push(&filtered, use);
                free(newrep);
            }
            ll_strvec_free(&repl);
            repl = filtered;
        }
    }
    free(underlined);
    if (repl.n == 0) {
        ll_strvec_free(&repl);
        return 0;
    }
    rm_set_suggestions(rm, &repl);
    return 1;
}

/* ------------------------------------------------------------------ */
/* DateCheckFilter / NewYearDateFilter                                */
/* ------------------------------------------------------------------ */

static int date_is_leap(int y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static int date_days_in_month(int y, int m0) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m0 < 0 || m0 > 11) return 0;
    if (m0 == 1 && date_is_leap(y)) return 29;
    return days[m0];
}

static int date_valid(int day, int month0, int year) {
    if (month0 < 0 || month0 > 11) return 0;
    if (year < 1 || year > 9999) return 0;
    if (day < 1) return 0;
    return day <= date_days_in_month(year, month0);
}

/* 1=Sunday ... 7=Saturday */
static int date_day_of_week(int year, int month1, int day) {
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int y = year;
    if (month1 < 3) y -= 1;
    int w = (y + y / 4 - y / 100 + y / 400 + t[month1 - 1] + day) % 7;
    if (w < 0) w += 7;
    return w + 1;
}

static int date_real_current_year(void) {
    time_t now = time(NULL);
    struct tm tmv;
    if (localtime_r(&now, &tmv)) return tmv.tm_year + 1900;
    return 1970;
}

static int date_current_year(void) {
    if (ll_get_test_mode()) return 2014;
    return date_real_current_year();
}

static int date_is_january(void) {
    if (ll_get_test_mode()) return 1;
    time_t now = time(NULL);
    struct tm tmv;
    if (localtime_r(&now, &tmv)) return tmv.tm_mon == 0;
    return 0;
}

static const char *date_french_weekday(int dow) {
    switch (dow) {
        case 1: return "dimanche";
        case 2: return "lundi";
        case 3: return "mardi";
        case 4: return "mercredi";
        case 5: return "jeudi";
        case 6: return "vendredi";
        case 7: return "samedi";
        default: return "";
    }
}

static int date_fr_dow_from_str(const char *s) {
    if (!s) return 0;
    char *lo = ll_utf8_tolower(s);
    if (!lo) return 0;
    int dow = 0;
    if (strncmp(lo, "dim", 3) == 0) dow = 1;
    else if (strncmp(lo, "lun", 3) == 0) dow = 2;
    else if (strncmp(lo, "mar", 3) == 0) dow = 3;
    else if (strncmp(lo, "mer", 3) == 0) dow = 4;
    else if (strncmp(lo, "jeu", 3) == 0) dow = 5;
    else if (strncmp(lo, "ven", 3) == 0) dow = 6;
    else if (strncmp(lo, "sam", 3) == 0) dow = 7;
    free(lo);
    return dow;
}

static int date_fr_month_from_str(const char *s) {
    if (!s) return 0;
    char *lo = ll_utf8_tolower(s);
    if (!lo) return 0;
    int m = 0;
    if (strncmp(lo, "jan", 3) == 0) m = 1;
    else if (strncmp(lo, "f\xC3\xA9v", 4) == 0) m = 2;
    else if (strncmp(lo, "fev", 3) == 0) m = 2;
    else if (strncmp(lo, "mar", 3) == 0) m = 3;
    else if (strncmp(lo, "avr", 3) == 0) m = 4;
    else if (strncmp(lo, "mai", 3) == 0) m = 5;
    else if (strncmp(lo, "juin", 4) == 0) m = 6;
    else if (strncmp(lo, "juil", 4) == 0) m = 7;
    else if (strncmp(lo, "aou", 3) == 0 || strncmp(lo, "ao\xC3\xBB", 4) == 0) m = 8;
    else if (strncmp(lo, "sep", 3) == 0) m = 9;
    else if (strncmp(lo, "oct", 3) == 0) m = 10;
    else if (strncmp(lo, "nov", 3) == 0) m = 11;
    else if (strncmp(lo, "d\xC3\xA9""c", 4) == 0) m = 12;
    else if (strncmp(lo, "dec", 3) == 0) m = 12;
    free(lo);
    return m;
}

static int date_str_is_numeric(const char *s) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p; p++)
        if (*p < '0' || *p > '9') return 0;
    return 1;
}

static int date_parse_day(const char *s) {
    if (!s) return 0;
    if (s[0] >= '0' && s[0] <= '9') return atoi(s);
    return 0;
}

static int date_parse_year_strict(const char *s, int *out) {
    if (!s || !*s) return 0;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0') return 0;
    *out = (int)v;
    return 1;
}

static char *strip_soft_hyphen(const char *s) {
    if (!s) return strdup("");
    size_t len = strlen(s);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        if (i + 1 < len && (unsigned char)s[i] == 0xC2 && (unsigned char)s[i + 1] == 0xAD) {
            i += 2;
            continue;
        }
        out[o++] = s[i++];
    }
    out[o] = '\0';
    return out;
}

static char *preserve_case_str(const char *input, const char *model) {
    if (!model || !*model) return strdup(input ? input : "");
    if (ll_is_capitalized_word(model)) {
        char *lo = ll_utf8_tolower(input ? input : "");
        if (!lo) return NULL;
        char *r = ll_utf8_upper_first(lo);
        free(lo);
        return r;
    }
    if (ll_is_all_uppercase(model)) return ll_utf8_toupper(input ? input : "");
    return strdup(input ? input : "");
}

static char *find_new_day_of_month(int day, int month0, int year, int dow) {
    for (int diff = 1; diff < 7; diff++) {
        if (day - diff > 0 && date_valid(day - diff, month0, year) &&
            date_day_of_week(year, month0 + 1, day - diff) == dow) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%d", day - diff);
            return strdup(buf);
        }
        if (day + diff < 32 && date_valid(day + diff, month0, year) &&
            date_day_of_week(year, month0 + 1, day + diff) == dow) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%d", day + diff);
            return strdup(buf);
        }
    }
    return strdup("");
}

static char *trim_special_chars(const char *s) {
    /* StringTools.trimSpecialCharacters: trim surrounding non-letter/digit? */
    if (!s) return strdup("");
    while (*s) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(s, &cp);
        if (k == 0) break;
        if (ll_utf8_is_letter(cp) || ll_utf8_is_digit(cp)) break;
        s += k;
    }
    size_t l = strlen(s);
    while (l > 0) {
        size_t p = l - 1;
        while (p > 0 && ((unsigned char)s[p] & 0xC0) == 0x80) p--;
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(s + p, &cp);
        if (k == 0 || p + k != l) break;
        if (ll_utf8_is_letter(cp) || ll_utf8_is_digit(cp)) break;
        l = p;
    }
    return strndup(s, l);
}

static int filter_date_check(const ll_token *tokens, int n_tokens, const ll_raw_match *m,
                             ll_rule_match *rm, const ll_filter_args *a) {
    const char *weekday_arg = ll_filter_arg(a, "weekDay");
    const char *day_arg = ll_filter_arg(a, "day");
    const char *month_arg = ll_filter_arg(a, "month");
    const char *year_arg = ll_filter_arg_def(a, "year", "-1");
    const char *date_arg = ll_filter_arg_def(a, "date", "-1");
    if (!weekday_arg || !day_arg || !month_arg || !year_arg || !date_arg) return 0;
    int dow_pos = ll_filter_ref_index(m, n_tokens, atoi(weekday_arg));
    if (dow_pos < 1 || dow_pos >= n_tokens) return 0;
    /* first real token is at index 1; SENT_START is 0 */
    char *dow_str = strip_soft_hyphen(tokens[dow_pos].text);
    if (!dow_str) return 0;
    int full_date_pos = ll_filter_ref_index(m, n_tokens, atoi(date_arg));
    int day_pos, month_pos, year_pos;
    char *day_str = NULL, *month_str = NULL, *year_str = NULL;
    int is_full_date = 0;
    int fail = 0;
    if (full_date_pos > -1) {
        is_full_date = 1;
        day_pos = month_pos = year_pos = full_date_pos;
        char *copy = strdup(tokens[full_date_pos].text ? tokens[full_date_pos].text : "");
        if (!copy) {
            free(dow_str);
            return 0;
        }
        char *p1 = strchr(copy, '-');
        if (!p1) fail = 1;
        char *p2 = p1 ? strchr(p1 + 1, '-') : NULL;
        if (!p2) fail = 1;
        if (!fail) {
            *p1 = '\0';
            *p2 = '\0';
            char *p3 = strchr(p2 + 1, '-');
            if (p3) *p3 = '\0';
            year_str = strdup(copy);
            month_str = strdup(p1 + 1);
            day_str = strdup(p2 + 1);
        }
        free(copy);
    } else {
        day_pos = ll_filter_ref_index(m, n_tokens, atoi(day_arg));
        month_pos = ll_filter_ref_index(m, n_tokens, atoi(month_arg));
        year_pos = ll_filter_ref_index(m, n_tokens, atoi(year_arg));
        if (day_pos < 1 || day_pos >= n_tokens || month_pos < 1 || month_pos >= n_tokens ||
            year_pos < 1 || year_pos >= n_tokens)
            fail = 1;
        if (!fail) {
            day_str = strdup(tokens[day_pos].text ? tokens[day_pos].text : "");
            month_str = strdup(tokens[month_pos].text ? tokens[month_pos].text : "");
            year_str = strdup(tokens[year_pos].text ? tokens[year_pos].text : "");
        }
    }
    if (fail) {
        free(dow_str);
        free(day_str);
        free(month_str);
        free(year_str);
        return 0;
    }
    int dow_from_string = date_fr_dow_from_str(dow_str);
    int day = date_parse_day(day_str);
    int month1;
    if (date_str_is_numeric(month_str))
        month1 = atoi(month_str);
    else {
        char *clean = trim_special_chars(month_str);
        month1 = date_fr_month_from_str(clean);
        free(clean);
    }
    int month0 = month1 - 1;
    int year;
    if (!year_str)
        year = date_current_year();
    else if (!date_parse_year_strict(year_str, &year)) {
        free(dow_str); free(day_str); free(month_str); free(year_str);
        return 0;
    }
    if (dow_from_string == 0 || !date_valid(day, month0, year)) {
        free(dow_str); free(day_str); free(month_str); free(year_str);
        return 0;
    }
    int dow_date = date_day_of_week(year, month0 + 1, day);
    if (dow_date == dow_from_string) {
        free(dow_str); free(day_str); free(month_str); free(year_str);
        return 0;
    }
    int current_year = date_current_year();
    if (date_valid(day, month0, current_year) &&
        date_day_of_week(current_year, month0 + 1, day) == dow_from_string) {
        char msg[512];
        snprintf(msg, sizeof(msg),
                 "Cette date est incorrecte. Faites-vous r\303\251f\303\251rence \303\240 l'ann\303\251""e \"%d\" \302\240?",
                 current_year);
        free(rm->message);
        rm->message = strdup(msg);
        ll_strvec sugg = {0};
        if (is_full_date) {
            char buf[256];
            snprintf(buf, sizeof(buf), "%d-%s-%s", current_year, month_str, day_str);
            ll_strvec_push(&sugg, buf);
        } else {
            char buf[32];
            snprintf(buf, sizeof(buf), "%d", current_year);
            ll_strvec_push(&sugg, buf);
        }
        rm->from = tokens[year_pos].start;
        rm->to = tokens[year_pos].end;
        rm_set_suggestions(rm, &sugg);
        free(dow_str); free(day_str); free(month_str); free(year_str);
        return 1;
    }
    char num_cur[32];
    snprintf(num_cur, sizeof(num_cur), "%d", date_real_current_year());
    const char *real_day = date_french_weekday(dow_date);
    const char *day_name = date_french_weekday(dow_from_string);
    char *msg = replace_all_str(rm->message ? rm->message : "", "{realDay}", real_day);
    char *t = replace_all_str(msg, "{day}", day_name);
    free(msg);
    msg = replace_all_str(t, "{currentYear}", num_cur);
    free(t);
    free(rm->message);
    rm->message = msg;
    int start_idx = dow_pos < day_pos ? dow_pos : day_pos;
    int end_idx = dow_pos < day_pos ? day_pos : dow_pos;
    ll_strvec sugg = {0};
    {
        char *pc = preserve_case_str(real_day, dow_str);
        size_t cap = 128, len = 0;
        char *s = (char *)malloc(cap);
        if (s) {
            s[0] = '\0';
            for (int j = start_idx; j <= end_idx; j++) {
                if (j > start_idx && tokens[j].whitespace_before) {
                    if (len + 2 > cap) {
                        cap *= 2;
                        char *nb = (char *)realloc(s, cap);
                        if (!nb) break;
                        s = nb;
                    }
                    s[len++] = ' ';
                    s[len] = '\0';
                }
                const char *piece = (j == dow_pos) ? (pc ? pc : "")
                                                   : (tokens[j].text ? tokens[j].text : "");
                size_t pl = strlen(piece);
                if (len + pl + 1 > cap) {
                    while (len + pl + 1 > cap) cap *= 2;
                    char *nb = (char *)realloc(s, cap);
                    if (!nb) break;
                    s = nb;
                }
                memcpy(s + len, piece, pl);
                len += pl;
                s[len] = '\0';
            }
            if (len > 0) ll_strvec_push_owned(&sugg, s);
            else free(s);
        }
        free(pc);
    }
    char *corrected_day = find_new_day_of_month(day, month0, year, dow_from_string);
    if (corrected_day && *corrected_day) {
        size_t cap = 128, len = 0;
        char *s = (char *)malloc(cap);
        if (s) {
            s[0] = '\0';
            for (int j = start_idx; j <= end_idx; j++) {
                if (j > start_idx && tokens[j].whitespace_before) {
                    if (len + 2 > cap) {
                        cap *= 2;
                        char *nb = (char *)realloc(s, cap);
                        if (!nb) break;
                        s = nb;
                    }
                    s[len++] = ' ';
                    s[len] = '\0';
                }
                char *piece_alloc = NULL;
                const char *piece;
                if (j == day_pos) {
                    if (is_full_date) {
                        size_t need = strlen(year_str) + strlen(month_str) + strlen(corrected_day) + 4;
                        piece_alloc = (char *)malloc(need);
                        if (piece_alloc)
                            snprintf(piece_alloc, need, "%s-%s-%s", year_str, month_str, corrected_day);
                        piece = piece_alloc ? piece_alloc : "";
                    } else {
                        piece = corrected_day;
                    }
                } else {
                    piece = tokens[j].text ? tokens[j].text : "";
                }
                size_t pl = strlen(piece);
                if (len + pl + 1 > cap) {
                    while (len + pl + 1 > cap) cap *= 2;
                    char *nb = (char *)realloc(s, cap);
                    if (!nb) break;
                    s = nb;
                }
                memcpy(s + len, piece, pl);
                len += pl;
                s[len] = '\0';
                free(piece_alloc);
            }
            if (len > 0) ll_strvec_push_owned(&sugg, s);
            else free(s);
        }
    }
    free(corrected_day);
    free(dow_str);
    free(day_str);
    free(month_str);
    free(year_str);
    if (sugg.n == 0) {
        ll_strvec_free(&sugg);
        return 0;
    }
    rm->from = tokens[start_idx].start;
    rm->to = tokens[end_idx].end;
    rm_set_suggestions(rm, &sugg);
    return 1;
}

static int filter_new_year_date(const ll_raw_match *m, int n_tokens, ll_rule_match *rm,
                                const ll_filter_args *a) {
    (void)m;
    (void)n_tokens;
    const char *year_s = ll_filter_arg(a, "year");
    const char *month_s = ll_filter_arg(a, "month");
    const char *day_s = ll_filter_arg(a, "day");
    if (!year_s || !month_s || !day_s) return 0;
    int year;
    if (!date_parse_year_strict(year_s, &year)) return 0;
    char *month_clean = strip_soft_hyphen(month_s);
    char *day_clean = strip_soft_hyphen(day_s);
    if (!month_clean || !day_clean) {
        free(month_clean);
        free(day_clean);
        return 0;
    }
    int month1;
    if (date_str_is_numeric(month_clean))
        month1 = atoi(month_clean);
    else {
        char *clean = trim_special_chars(month_clean);
        month1 = date_fr_month_from_str(clean);
        free(clean);
    }
    int month0 = month1 - 1;
    int day = date_parse_day(day_clean);
    free(month_clean);
    free(day_clean);
    if (month1 == 0 || !date_valid(day, month0, year)) return 0;
    int current_year = date_current_year();
    if (date_is_january() && month0 != 11 && year + 1 == current_year) {
        char ybuf[32], cbuf[32];
        snprintf(ybuf, sizeof(ybuf), "%d", year);
        snprintf(cbuf, sizeof(cbuf), "%d", current_year);
        char *msg = replace_all_str(rm->message ? rm->message : "", "{year}", ybuf);
        char *t = replace_all_str(msg, "{realYear}", cbuf);
        free(msg);
        free(rm->message);
        rm->message = t;
        for (size_t i = 0; i < rm->n_suggestions; i++) {
            char *s1 = replace_all_str(rm->suggestions[i], "{year}", ybuf);
            char *s2 = replace_all_str(s1, "{realYear}", cbuf);
            free(s1);
            free(rm->suggestions[i]);
            rm->suggestions[i] = s2;
        }
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* SuppressIfAnyRuleMatchesFilter                                     */
/* ------------------------------------------------------------------ */

static int rule_ids_contains(const char *csv, const char *id) {
    if (!csv || !id) return 0;
    size_t il = strlen(id);
    const char *p = csv;
    while (*p) {
        while (*p == ',' || *p == ' ') p++;
        const char *q = p;
        while (*q && *q != ',') q++;
        if ((size_t)(q - p) == il && strncmp(p, id, il) == 0) return 1;
        p = q;
    }
    return 0;
}

static int filter_suppress_if_any(ll_rule_match *rm, ll_language *lang, const char *text,
                                  const ll_token *tokens, int n_tokens, const ll_filter_args *a) {
    const char *ids = ll_filter_arg(a, "ruleIDs");
    if (!ids) return 0;
    int any_target = 0;
    for (size_t i = 0; i < lang->grammar.n_rules; i++) {
        ll_rule *r = &lang->grammar.rules[i];
        if (r->id && rule_ids_contains(ids, r->id)) {
            any_target = 1;
            break;
        }
    }
    for (size_t i = 0; i < lang->n_native_rules; i++) {
        ll_rule *r = &lang->native_rules[i].rule;
        if (r->id && rule_ids_contains(ids, r->id)) {
            any_target = 1;
            break;
        }
    }
    if (!any_target) return 1;
    if (!text || !tokens || n_tokens <= 0) return 1;
    size_t sent_start = tokens[0].sent_text_start;
    size_t sent_end = tokens[0].sent_text_end;
    if (sent_end < sent_start || sent_end > strlen(text)) {
        sent_start = 0;
        sent_end = strlen(text);
    }
    size_t rel_from = rm->from >= sent_start ? rm->from - sent_start : 0;
    size_t rel_to = rm->to >= sent_start ? rm->to - sent_start : 0;
    if (rel_to > sent_end - sent_start) rel_to = sent_end - sent_start;
    const char *sentence = text + sent_start;
    size_t sentence_len = sent_end - sent_start;
    int keep = 1;
    for (size_t si = 0; si < rm->n_suggestions && keep; si++) {
        const char *repl = rm->suggestions[si];
        size_t rl = strlen(repl ? repl : "");
        size_t nl = sentence_len - (rel_to - rel_from) + rl;
        char *new_sent = (char *)malloc(nl + 1);
        if (!new_sent) continue;
        memcpy(new_sent, sentence, rel_from);
        memcpy(new_sent + rel_from, repl ? repl : "", rl);
        memcpy(new_sent + rel_from + rl, sentence + rel_to, sentence_len - rel_to + 1);
        ll_engine dummy;
        memset(&dummy, 0, sizeof(dummy));
        ll_sentence_vec sv = {0};
        char err[128];
        if (ll_analyze_text_internal(&dummy, lang, new_sent, &sv, err, sizeof(err)) == 0 &&
            sv.n > 0) {
            ll_sentence *s = &sv.items[0];
            for (size_t ri = 0; ri < lang->grammar.n_rules && keep; ri++) {
                ll_rule *r = &lang->grammar.rules[ri];
                if (!r->id || !rule_ids_contains(ids, r->id)) continue;
                if (r->unsupported && *r->unsupported) continue;
                if (r->has_filter && !ll_filter_is_supported(lang, r->filter_class)) continue;
                ll_rule_match_vec rms = {0};
                ll_rule_match_sentence_ex(r, s->tokens, s->n_tokens, s->pre_tokens,
                                          s->n_pre_tokens, new_sent, lang, &rms);
                for (size_t k = 0; k < rms.n; k++) {
                    ll_rule_match *mm = &rms.items[k];
                    if ((mm->to >= rm->from && mm->to <= rm->to) ||
                        (rm->to >= mm->from && rm->to <= mm->to)) {
                        keep = 0;
                        break;
                    }
                }
                ll_rule_match_vec_free(&rms);
            }
        }
        ll_sentence_vec_free(&sv);
        free(new_sent);
    }
    return keep;
}

/* ------------------------------------------------------------------ */
/* FindSuggestionsFilter                                              */
/* ------------------------------------------------------------------ */

static char *fr_replace_literal_all(const char *s, const char *from, const char *to) {
    return replace_all_str(s, from, to);
}

static char *fr_std_make_wrong(const char *s) {
    static const char *const pairs[][2] = {
        {"a", "\xC3\xA4"}, {"e", "\xC3\xAB"}, {"i", "\xC3\xAF"}, {"o", "\xC3\xB6"},
        {"u", "\xC3\xB9"}, {"\xC3\xA1", "\xC3\xA4"}, {"\xC3\xA9", "\xC3\xAB"},
        {"\xC3\xAD", "\xC3\xAF"}, {"\xC3\xB3", "\xC3\xB6"}, {"\xC3\xBA", "\xC3\xB9"},
        {"\xC3\xA0", "\xC3\xA4"}, {"\xC3\xA8", "\xC3\xAB"}, {"\xC3\xAC", "i"},
        {"\xC3\xB2", "\xC3\xB6"}, {"\xC3\xAF", "\xC3\xAC"}, {"\xC3\xBC", "\xC3\xB9"},
    };
    if (!s) s = "";
    for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
        if (strstr(s, pairs[i][0])) return fr_replace_literal_all(s, pairs[i][0], pairs[i][1]);
    }
    size_t l = strlen(s);
    char *out = (char *)malloc(l + 2);
    if (out) {
        memcpy(out, s, l);
        out[l] = '-';
        out[l + 1] = '\0';
    }
    return out;
}

static char *fr_clean_suggestion(const char *s) {
    if (!s) return strdup("");
    const char *p = s;
    static const char *const one[] = {"s'", "m'", "n'", "t'", "l'"};
    int removed = 0;
    for (size_t i = 0; i < sizeof(one) / sizeof(one[0]); i++) {
        if (strncmp(p, one[i], 2) == 0) {
            p += 2;
            removed = 1;
            break;
        }
    }
    if (!removed) {
        static const char *const words[] = {"nous", "vous", "le", "la", "les", "me",
                                            "te", "se", "leur", "en", "y"};
        for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
            size_t wl = strlen(words[i]);
            if (strncmp(p, words[i], wl) == 0 && p[wl] == ' ') {
                p += wl + 1;
                break;
            }
        }
    }
    const char *sp = strchr(p, ' ');
    size_t len = sp ? (size_t)(sp - p) : strlen(p);
    return strndup(p, len);
}

static int fr_ends_in_vowel_single(const char *w) {
    if (!w) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(w, &cp);
    if (k == 0 || w[k] != '\0') return 0;
    return cp == 'a' || cp == 'e' || cp == 'i' || cp == 'o' || cp == 'u' || cp == 0xE9;
}

static int fr_equal_without_diacritics(const char *s, const char *t) {
    if (!s || !t) return 0;
    utf8proc_uint8_t *oa = NULL, *ob = NULL;
    utf8proc_ssize_t na = utf8proc_map((const utf8proc_uint8_t *)s, (utf8proc_ssize_t)strlen(s),
                                       &oa,
                                       (utf8proc_option_t)(UTF8PROC_STABLE | UTF8PROC_DECOMPOSE |
                                                           UTF8PROC_STRIPMARK));
    utf8proc_ssize_t nb = utf8proc_map((const utf8proc_uint8_t *)t, (utf8proc_ssize_t)strlen(t),
                                       &ob,
                                       (utf8proc_option_t)(UTF8PROC_STABLE | UTF8PROC_DECOMPOSE |
                                                           UTF8PROC_STRIPMARK));
    int eq = 0;
    if (na >= 0 && nb >= 0 && na == nb) {
        char *a = (char *)malloc((size_t)na + 1);
        char *b = (char *)malloc((size_t)nb + 1);
        if (a && b) {
            memcpy(a, oa ? (char *)oa : "", (size_t)na);
            memcpy(b, ob ? (char *)ob : "", (size_t)nb);
            a[na] = '\0';
            b[nb] = '\0';
            char *la = ll_utf8_tolower(a);
            char *lb = ll_utf8_tolower(b);
            eq = la && lb && strcmp(la, lb) == 0;
            free(la);
            free(lb);
        }
        free(a);
        free(b);
    }
    free(oa);
    free(ob);
    return eq;
}

static void fr_spelling_suggestions_for_word(ll_language *lang, const char *atr_word,
                                             int token_tagged, ll_strvec *out) {
    char *w = token_tagged ? fr_std_make_wrong(atr_word) : strdup(atr_word ? atr_word : "");
    if (!w) return;
    ll_strvec words = {0};
    ll_strvec_push(&words, w);
    size_t wl = strlen(w);
    if (wl > 0 && w[wl - 1] == 's') {
        char *sub = strndup(w, wl - 1);
        if (sub) ll_strvec_push_owned(&words, sub);
    }
    if (fr_ends_in_vowel_single(w)) {
        char *pl = (char *)malloc(wl + 2);
        if (pl) {
            memcpy(pl, w, wl);
            pl[wl] = 's';
            pl[wl + 1] = '\0';
            ll_strvec_push_owned(&words, pl);
        }
    }
    for (size_t i = 0; i < words.n; i++)
        ll_french_spelling_word_suggestions(lang, words.items[i], out);
    ll_strvec_free(&words);
    free(w);
}

/* Damerau edit distance comparator (StringComparator) */
static uint32_t *fr_filter_cps_from_utf8(const char *s, int *out_len) {
    size_t len = strlen(s);
    uint32_t *cps = (uint32_t *)malloc((len + 1) * sizeof(uint32_t));
    if (!cps) return NULL;
    size_t i = 0;
    int n = 0;
    while (i < len) {
        uint32_t cp;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        cps[n++] = cp;
        i += k;
    }
    *out_len = n;
    return cps;
}

static int fr_damerau_compare(const char *base, const char *s2, int max_dist) {
    if (!base) base = "";
    if (!s2) s2 = "";
    int n1 = 0, n2 = 0;
    uint32_t *a = fr_filter_cps_from_utf8(base, &n1);
    uint32_t *b = fr_filter_cps_from_utf8(s2, &n2);
    if (!a || !b) { free(a); free(b); return -1; }
    int cols = n2 + 1;
    int *d = (int *)calloc((size_t)(n1 + 1) * (size_t)cols, sizeof(int));
    if (!d) { free(a); free(b); return -1; }
    for (int i = 0; i <= n1; i++) d[i * cols] = i;
    for (int j = 0; j <= n2; j++) d[j] = j;
    for (int i = 1; i <= n1; i++) {
        for (int j = 1; j <= n2; j++) {
            int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int v = d[(i - 1) * cols + j] + 1;
            int v2 = d[i * cols + j - 1] + 1;
            if (v2 < v) v = v2;
            v2 = d[(i - 1) * cols + j - 1] + cost;
            if (v2 < v) v = v2;
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                v2 = d[(i - 2) * cols + j - 2] + 1;
                if (v2 < v) v = v2;
            }
            d[i * cols + j] = v;
        }
    }
    int res = d[n1 * cols + n2];
    free(d); free(a); free(b);
    if (max_dist >= 0 && res > max_dist) return -1;
    return res;
}
typedef struct {
    const char *s;
    int dist;
    int idx;
} fr_sp_sort_item;

static int cmp_fr_sp_sort_item(const void *pa, const void *pb) {
    const fr_sp_sort_item *a = (const fr_sp_sort_item *)pa;
    const fr_sp_sort_item *b = (const fr_sp_sort_item *)pb;
    if (a->dist != b->dist) return a->dist < b->dist ? -1 : 1;
    return a->idx < b->idx ? -1 : (a->idx > b->idx ? 1 : 0);
}

static int filter_find_suggestions(const ll_token *tokens, int n_tokens, const char *text,
                                   const ll_raw_match *m, ll_rule_match *rm, ll_language *lang,
                                   const ll_filter_args *a) {
    const char *word_from = ll_filter_arg(a, "wordFrom");
    const char *desired_postag = ll_filter_arg(a, "desiredPostag");
    const char *priority_postag = ll_filter_arg(a, "priorityPostag");
    const char *remove_regexp = ll_filter_arg(a, "removeSuggestionsRegexp");
    int suppress_match = strcasecmp(ll_filter_arg_def(a, "suppressMatch", "false"), "true") == 0;
    const char *mode = ll_filter_arg(a, "Mode");
    int diacritics_mode = mode && strcmp(mode, "diacritics") == 0;
    if (!word_from || !desired_postag) return 0;
    char *atr_word = NULL;
    int token_tagged = 0;
    if (strcmp(word_from, "inmarker") == 0) {
        size_t len = rm->to > rm->from ? rm->to - rm->from : 0;
        const char *base = text ? text + rm->from : "";
        atr_word = lt_text_copy(base, len, 1);
        token_tagged = 1; /* inmarker creates AnalyzedToken with non-null empty POSTag */
    } else {
        int rel = filter_get_position(word_from, tokens, n_tokens, m, rm);
        if (rel < 0) return 0;
        int idx = m->first_match + rel;
        if (idx < 0 || idx >= n_tokens) return 0;
        atr_word = strdup(tokens[idx].text ? tokens[idx].text : "");
        token_tagged = tok_is_tagged(&tokens[idx]);
    }
    if (!atr_word) return 0;
    int is_word_cap = ll_is_capitalized_word(atr_word);
    int is_word_all_upper = ll_is_all_uppercase(atr_word);
    pcre2_code *desired_re = compile_full_pat(desired_postag);
    pcre2_code *priority_re = priority_postag ? compile_full_pat(priority_postag) : NULL;
    pcre2_code *remove_re = remove_regexp ? compile_full_pat(remove_regexp) : NULL;
    if (!desired_re) {
        free(atr_word);
        if (priority_re) pcre2_code_free(priority_re);
        if (remove_re) pcre2_code_free(remove_re);
        return 0;
    }
    ll_reading *orig_rs = NULL;
    size_t orig_n = 0;
    ll_french_tag_word(lang, atr_word, &orig_rs, &orig_n);
    if (diacritics_mode && reading_list_matches(desired_re, orig_rs, orig_n)) {
        ll_readings_free(orig_rs, orig_n);
        pcre2_code_free(desired_re);
        if (priority_re) pcre2_code_free(priority_re);
        if (remove_re) pcre2_code_free(remove_re);
        free(atr_word);
        return 0;
    }
    ll_readings_free(orig_rs, orig_n);

    ll_strvec spell = {0};
    fr_spelling_suggestions_for_word(lang, atr_word, token_tagged, &spell);
    ll_strvec replacements = {0};
    ll_strvec replacements2 = {0};
    char **used_lemmas = NULL;
    size_t n_used_lemmas = 0, cap_used_lemmas = 0;
    size_t used_priority_pos = 0;

    for (size_t si = 0; si < spell.n; si++) {
        if (replacements.n >= 20) break;
        const char *suggestion = spell.items[si];
        char *clean = fr_clean_suggestion(suggestion);
        ll_reading *srs = NULL;
        size_t sn = 0;
        if (clean) ll_french_tag_word(lang, clean, &srs, &sn);
        free(clean);
        int used = 0;
        int matches_desired = reading_list_matches(desired_re, srs, sn);
        if (strcmp(suggestion, atr_word) != 0 && matches_desired) {
            char *sugg_lower = ll_utf8_tolower(suggestion);
            int already = strvec_contains(&replacements, suggestion) ||
                          (sugg_lower && strvec_contains(&replacements, sugg_lower));
            free(sugg_lower);
            if (!already && (!diacritics_mode || fr_equal_without_diacritics(suggestion, atr_word))) {
                if (!remove_re || !re_full(remove_re, suggestion)) {
                    char *rep = strdup(suggestion);
                    if (rep) {
                        if (is_word_all_upper) {
                            char *u = ll_utf8_toupper(rep);
                            free(rep);
                            rep = u;
                        }
                        if (rep && is_word_cap) {
                            char *u = ll_utf8_upper_first(rep);
                            free(rep);
                            rep = u;
                        }
                        if (rep) {
                            int is_prio = priority_re && reading_list_matches(priority_re, srs, sn);
                            if (is_prio) {
                                strvec_insert(&replacements, used_priority_pos, rep);
                                used_priority_pos++;
                                free(rep);
                                used = 1;
                            } else {
                                ll_strvec_push_owned(&replacements, rep);
                                used = 1;
                            }
                        }
                    }
                }
            }
        }
        if (!used && lang->synth.n_tags > 0 && srs) {
            ll_strvec synth_sug = {0};
            for (size_t ri = 0; ri < sn; ri++) {
                const char *lemma = srs[ri].lemma;
                int has = 0;
                for (size_t k = 0; k < n_used_lemmas; k++) {
                    const char *ul = used_lemmas[k];
                    if ((!ul && !lemma) || (ul && lemma && strcmp(ul, lemma) == 0)) {
                        has = 1;
                        break;
                    }
                }
                if (has) continue;
                ll_strvec forms = {0};
                if (lemma && *lemma)
                    ll_french_synth_with_tag_regex(&lang->synth, lemma, desired_postag, &forms);
                if (n_used_lemmas == cap_used_lemmas) {
                    size_t nc = cap_used_lemmas ? cap_used_lemmas * 2 : 8;
                    char **ni = (char **)realloc(used_lemmas, nc * sizeof(char *));
                    if (ni) {
                        used_lemmas = ni;
                        cap_used_lemmas = nc;
                    }
                }
                if (n_used_lemmas < cap_used_lemmas)
                    used_lemmas[n_used_lemmas++] = lemma ? strdup(lemma) : NULL;
                for (size_t fi = 0; fi < forms.n; fi++) {
                    if (!strvec_contains(&synth_sug, forms.items[fi]))
                        ll_strvec_push(&synth_sug, forms.items[fi]);
                }
                ll_strvec_free(&forms);
                for (size_t k = 0; k < synth_sug.n; k++) {
                    char *rep = strdup(synth_sug.items[k]);
                    if (!rep) continue;
                    if (is_word_all_upper) {
                        char *u = ll_utf8_toupper(rep);
                        free(rep);
                        rep = u;
                    }
                    if (rep && is_word_cap) {
                        char *u = ll_utf8_upper_first(rep);
                        free(rep);
                        rep = u;
                    }
                    if (rep) ll_strvec_push_owned(&replacements2, rep);
                }
            }
            ll_strvec_free(&synth_sug);
        }
        ll_readings_free(srs, sn);
    }
    ll_strvec_free(&spell);
    for (size_t i = 0; i < n_used_lemmas; i++) free(used_lemmas[i]);
    free(used_lemmas);
    pcre2_code_free(desired_re);
    if (priority_re) pcre2_code_free(priority_re);
    if (remove_re) pcre2_code_free(remove_re);

    int match_has_finished = 0;
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        char *lo = ll_utf8_tolower(rm->suggestions[i]);
        if (lo && !strstr(lo, "{suggestion}")) match_has_finished = 1;
        free(lo);
        if (match_has_finished) break;
    }
    if (diacritics_mode && replacements.n == 0 && !match_has_finished) {
        ll_strvec_free(&replacements);
        ll_strvec_free(&replacements2);
        free(atr_word);
        return 0;
    }
    if (replacements.n + replacements2.n == 0 && suppress_match && !match_has_finished) {
        ll_strvec_free(&replacements);
        ll_strvec_free(&replacements2);
        free(atr_word);
        return 0;
    }
    ll_strvec definitive = {0};
    int replacements_used = 0;
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        const char *s = rm->suggestions[i];
        int has_lower = strstr(s, "{suggestion}") != NULL;
        int has_cap = strstr(s, "{Suggestion}") != NULL;
        int has_upper = strstr(s, "{SUGGESTION}") != NULL;
        if (has_lower || has_cap || has_upper) {
            replacements_used = 1;
            for (size_t k = 0; k < replacements.n; k++) {
                if (definitive.n >= 10) break;
                const char *s2 = replacements.items[k];
                if (has_lower) {
                    if (!strvec_contains(&definitive, s2)) {
                        char *rep = replace_all_str(s, "{suggestion}", s2);
                        if (rep) ll_strvec_push_owned(&definitive, rep);
                    }
                } else if (has_cap) {
                    char *cap = ll_utf8_upper_first(s2);
                    if (cap) {
                        if (!strvec_contains(&definitive, cap)) {
                            char *rep = replace_all_str(s, "{Suggestion}", cap);
                            if (rep) ll_strvec_push_owned(&definitive, rep);
                        }
                        free(cap);
                    }
                } else {
                    char *up = ll_utf8_toupper(s2);
                    if (up) {
                        if (!strvec_contains(&definitive, up)) {
                            char *rep = replace_all_str(s, "{SUGGESTION}", up);
                            if (rep) ll_strvec_push_owned(&definitive, rep);
                        }
                        free(up);
                    }
                }
            }
        } else {
            if (!strvec_contains(&definitive, s)) ll_strvec_push(&definitive, s);
        }
    }
    if (!replacements_used) {
        if (replacements.n == 0) {
            fr_sp_sort_item *items = (fr_sp_sort_item *)calloc(replacements2.n ? replacements2.n : 1,
                                                               sizeof(fr_sp_sort_item));
            if (items) {
                for (size_t i = 0; i < replacements2.n; i++) {
                    int d = fr_damerau_compare(atr_word, replacements2.items[i], 4);
                    if (d < 0) d = 8;
                    items[i].s = replacements2.items[i];
                    items[i].idx = (int)i;
                    items[i].dist = d;
                }
                qsort(items, replacements2.n, sizeof(fr_sp_sort_item), cmp_fr_sp_sort_item);
                for (size_t i = 0; i < replacements2.n; i++) {
                    const char *rep = items[i].s;
                    if (!strvec_contains(&replacements, rep) &&
                        !strvec_contains(&definitive, rep))
                        ll_strvec_push(&replacements, rep);
                }
                free(items);
            }
        }
        for (size_t i = 0; i < replacements.n; i++) {
            if (definitive.n >= 10) break;
            if (!strvec_contains(&definitive, replacements.items[i]))
                ll_strvec_push(&definitive, replacements.items[i]);
        }
    }
    char *orig_err = NULL;
    if (text && rm->to >= rm->from) {
        size_t ol = rm->to - rm->from;
        orig_err = lt_text_copy(text + rm->from, ol, 0);
    }
    if (orig_err) {
        strvec_remove_first(&definitive, orig_err);
        free(orig_err);
    }
    if (definitive.n > 0) {
        rm_distinct_suggestions(&definitive);
        rm_set_suggestions(rm, &definitive);
    } else {
        rm_set_suggestions(rm, &definitive);
    }
    ll_strvec_free(&replacements);
    ll_strvec_free(&replacements2);
    free(atr_word);
    return 1;
}

/* ------------------------------------------------------------------ */
/* AdvancedSynthesizerFilter                                          */
/* ------------------------------------------------------------------ */

static const ll_reading *adv_get_reading(const ll_token *tok, const char *regexp) {
    if (!tok) return NULL;
    pcre2_code *re = compile_full_pat(regexp);
    const ll_reading *found = NULL;
    if (re) {
        for (size_t i = 0; i < tok->n_readings; i++) {
            const char *p = tok->readings[i].pos;
            if (!p || !*p) p = "UNKNOWN";
            if (re_full(re, p)) {
                found = &tok->readings[i];
                break;
            }
        }
        pcre2_code_free(re);
    }
    if (!found && tok->n_readings > 0) found = &tok->readings[0];
    return found;
}

static int adv_parse_index(const char *s, const ll_token *tokens, int n_tokens,
                           const ll_raw_match *m, const ll_rule_match *rm) {
    if (!s) return -1;
    int slice_len = m->last_match - m->first_match + 1;
    int idx;
    if (strncmp(s, "marker", 6) == 0) {
        idx = 0;
        while (idx < slice_len) {
            int ti = m->first_match + idx;
            if (ti < 0 || ti >= n_tokens) break;
            if (tokens[ti].start < rm->from)
                idx++;
            else
                break;
        }
        idx++;
        if (strlen(s) > 6) idx += atoi(s + 6);
    } else {
        idx = atoi(s);
    }
    if (idx < 1 || idx > slice_len) return -1;
    return idx;
}

static char *adv_composite_postag(const char *lemma_select, const char *postag_select,
                                  const char *original_postag, const char *desired_postag,
                                  const char *postag_replace) {
    char *result = strdup(postag_replace ? postag_replace : "");
    if (!result) return NULL;
    pcre2_code *are = compile_full_pat(lemma_select);
    pcre2_code *bre = compile_full_pat(postag_select);
    if (!are || !bre || !original_postag || !desired_postag) {
        if (are) pcre2_code_free(are);
        if (bre) pcre2_code_free(bre);
        return result;
    }
    uint32_t acc = 0, bcc = 0;
    pcre2_pattern_info(are, PCRE2_INFO_CAPTURECOUNT, &acc);
    pcre2_pattern_info(bre, PCRE2_INFO_CAPTURECOUNT, &bcc);
    pcre2_match_data *amd = pcre2_match_data_create_from_pattern(are, NULL);
    pcre2_match_data *bmd = pcre2_match_data_create_from_pattern(bre, NULL);
    int am = amd ? pcre2_match(are, (PCRE2_SPTR)original_postag, strlen(original_postag), 0, 0, amd, NULL) : -1;
    int bm = bmd ? pcre2_match(bre, (PCRE2_SPTR)desired_postag, strlen(desired_postag), 0, 0, bmd, NULL) : -1;
    if (am >= 0 && bm >= 0) {
        PCRE2_SIZE *ov = pcre2_get_ovector_pointer(amd);
        for (uint32_t i = 1; i <= acc; i++) {
            if (ov[2 * i] == PCRE2_UNSET || ov[2 * i + 1] == PCRE2_UNSET) continue;
            char *group = strndup(original_postag + ov[2 * i], ov[2 * i + 1] - ov[2 * i]);
            if (!group) continue;
            char key[32];
            snprintf(key, sizeof(key), "\\a%u", i);
            char *nr = replace_all_str(result, key, group);
            free(group);
            if (nr) {
                free(result);
                result = nr;
            }
        }
        PCRE2_SIZE *bov = pcre2_get_ovector_pointer(bmd);
        for (uint32_t i = 1; i <= bcc; i++) {
            if (bov[2 * i] == PCRE2_UNSET || bov[2 * i + 1] == PCRE2_UNSET) continue;
            char *group = strndup(desired_postag + bov[2 * i], bov[2 * i + 1] - bov[2 * i]);
            if (!group) continue;
            char key[32];
            snprintf(key, sizeof(key), "\\b%u", i);
            char *nr = replace_all_str(result, key, group);
            free(group);
            if (nr) {
                free(result);
                result = nr;
            }
        }
    }
    if (amd) pcre2_match_data_free(amd);
    if (bmd) pcre2_match_data_free(bmd);
    pcre2_code_free(are);
    pcre2_code_free(bre);
    return result;
}

static int filter_advanced_synthesizer(const ll_token *tokens, int n_tokens, const ll_raw_match *m,
                                       ll_rule_match *rm, ll_language *lang, const ll_filter_args *a) {
    const char *postag_select = ll_filter_arg(a, "postagSelect");
    const char *lemma_select = ll_filter_arg(a, "lemmaSelect");
    const char *postag_from_s = ll_filter_arg(a, "postagFrom");
    const char *lemma_from_s = ll_filter_arg(a, "lemmaFrom");
    const char *new_lemma = ll_filter_arg_def(a, "newLemma", "");
    const char *postag_replace = ll_filter_arg(a, "postagReplace");
    if (!postag_select || !lemma_select || !postag_from_s || !lemma_from_s) return 0;
    int postag_from = adv_parse_index(postag_from_s, tokens, n_tokens, m, rm);
    int lemma_from = adv_parse_index(lemma_from_s, tokens, n_tokens, m, rm);
    if (postag_from < 1 || lemma_from < 1) return 0;
    int pidx = m->first_match + postag_from - 1;
    int lidx = m->first_match + lemma_from - 1;
    if (pidx < 0 || pidx >= n_tokens || lidx < 0 || lidx >= n_tokens) return 0;
    const ll_reading *lr = adv_get_reading(&tokens[lidx], lemma_select);
    const ll_reading *pr = adv_get_reading(&tokens[pidx], postag_select);
    if (!lr || !pr) return 0;
    char *desired_lemma = lr->lemma ? strdup(lr->lemma) : NULL;
    char *original_postag = lr->pos ? strdup(lr->pos) : NULL;
    char *desired_postag = pr->pos ? strdup(pr->pos) : NULL;
    if (new_lemma && *new_lemma) {
        if (new_lemma[0] == '_') {
            free(desired_lemma);
            desired_lemma = NULL;
        } else {
            free(desired_lemma);
            desired_lemma = strdup(new_lemma);
        }
    }
    if (!desired_lemma) {
        free(original_postag);
        free(desired_postag);
        return 0;
    }
    if (!desired_postag) {
        free(desired_lemma);
        free(original_postag);
        free(desired_postag);
        return 0;
    }
    if (postag_replace) {
        char *composed = adv_composite_postag(lemma_select, postag_select,
                                              original_postag ? original_postag : "UNKNOWN",
                                              desired_postag, postag_replace);
        free(desired_postag);
        desired_postag = composed ? composed : strdup("");
    }
    int is_cap = ll_is_capitalized_word(tokens[lidx].text);
    int is_all_upper = ll_is_all_uppercase(tokens[lidx].text);
    ll_strvec replacements = {0};
    ll_french_synth_with_tag_regex(&lang->synth, desired_lemma, desired_postag, &replacements);
    free(desired_lemma);
    free(original_postag);
    free(desired_postag);
    if (replacements.n == 0) {
        ll_strvec_free(&replacements);
        return 1;
    }
    ll_strvec list = {0};
    int suggestion_used = 0;
    for (size_t ri = 0; ri < rm->n_suggestions; ri++) {
        const char *r = rm->suggestions[ri];
        for (size_t ni = 0; ni < replacements.n; ni++) {
            if (strstr(r, "{suggestion}") || strstr(r, "{Suggestion}") ||
                strstr(r, "{SUGGESTION}"))
                suggestion_used = 1;
            char *nr = strdup(replacements.items[ni]);
            if (!nr) continue;
            if (is_cap) {
                char *u = ll_utf8_upper_first(nr);
                free(nr);
                nr = u;
            }
            if (nr && is_all_upper) {
                char *u = ll_utf8_toupper(nr);
                free(nr);
                nr = u;
            }
            if (!nr) continue;
            char *cs = replace_all_str(r, "{suggestion}", nr);
            char *cap = ll_utf8_upper_first(nr);
            char *t = replace_all_str(cs, "{Suggestion}", cap ? cap : "");
            free(cs);
            cs = t;
            char *up = ll_utf8_toupper(nr);
            t = replace_all_str(cs, "{SUGGESTION}", up ? up : "");
            free(cs);
            cs = t;
            free(cap);
            free(up);
            free(nr);
            if (!cs) continue;
            if (!strvec_contains(&list, cs)) ll_strvec_push_owned(&list, cs);
            else free(cs);
        }
    }
    if (!suggestion_used) {
        for (size_t ni = 0; ni < replacements.n; ni++) {
            if (!strvec_contains(&list, replacements.items[ni]))
                ll_strvec_push(&list, replacements.items[ni]);
        }
    }
    ll_strvec_free(&replacements);
    rm_set_suggestions(rm, &list);
    return 1;
}

/* ------------------------------------------------------------------ */
/* WordWithDeterminerFilter                                           */
/* ------------------------------------------------------------------ */

static int fr_active_rule_default(const ll_rule *r) {
    return r && !r->default_off;
}

static int fr_suggestion_has_no_errors(ll_language *lang, const char *new_suggestion) {
    ll_engine dummy;
    memset(&dummy, 0, sizeof(dummy));
    ll_sentence_vec sv = {0};
    char err[256];
    if (ll_analyze_text_internal(&dummy, lang, new_suggestion, &sv, err, sizeof(err)) != 0) {
        ll_sentence_vec_free(&sv);
        return 1;
    }
    int ok = 1;
    for (size_t si = 0; si < sv.n && ok; si++) {
        ll_sentence *s = &sv.items[si];
        for (size_t ri = 0; ri < lang->grammar.n_rules && ok; ri++) {
            ll_rule *r = &lang->grammar.rules[ri];
            if (!fr_active_rule_default(r)) continue;
            if (r->unsupported && *r->unsupported) continue;
            if (r->has_filter && !ll_filter_is_supported(lang, r->filter_class)) continue;
            int in_cat = r->category_id && strcmp(r->category_id, "CAT_ELISION") == 0;
            int in_ids = r->id && (strcmp(r->id, "CET_CE") == 0 || strcmp(r->id, "CE_CET") == 0 ||
                                   strcmp(r->id, "MA_VOYELLE") == 0 ||
                                   strcmp(r->id, "MON_NFS") == 0 || strcmp(r->id, "VIEUX") == 0);
            if (!in_cat && !in_ids) continue;
            ll_rule_match_vec rms = {0};
            ll_rule_match_sentence_ex(r, s->tokens, s->n_tokens, s->pre_tokens, s->n_pre_tokens,
                                      new_suggestion, lang, &rms);
            if (rms.n > 0) ok = 0;
            ll_rule_match_vec_free(&rms);
        }
    }
    ll_sentence_vec_free(&sv);
    return ok;
}

static int filter_word_with_determiner(const ll_token *tokens, int n_tokens,
                                       const ll_raw_match *m, ll_rule_match *rm, ll_language *lang,
                                       const ll_filter_args *a) {
    const char *word_from = ll_filter_arg(a, "wordFrom");
    const char *det_from = ll_filter_arg(a, "determinerFrom");
    if (!word_from || !det_from) return 0;
    int pos_word = atoi(word_from);
    int pos_det = atoi(det_from);
    int slice_len = m->last_match - m->first_match + 1;
    if (pos_word < 1 || pos_word > slice_len || pos_det < 1 || pos_det > slice_len) return 0;
    int word_idx = m->first_match + pos_word - 1;
    int det_idx = m->first_match + pos_det - 1;
    if (word_idx < 0 || word_idx >= n_tokens || det_idx < 0 || det_idx >= n_tokens) return 0;
    const ll_token *atr_det = &tokens[det_idx];
    const ll_token *atr_word = &tokens[word_idx];
    int is_det_cap = ll_is_capitalized_word(atr_det->text);
    int is_word_cap = ll_is_capitalized_word(atr_word->text);
    int is_det_allupper = ll_is_all_uppercase(atr_det->text) &&
                          strcasecmp(atr_det->text ? atr_det->text : "", "L'") != 0;
    int is_word_allupper = ll_is_all_uppercase(atr_word->text);
    pcre2_code *det_re = compile_full_pat("(P.)?D .*|J .*|V.* ppa .*");
    pcre2_code *w_re = compile_full_pat("[ZNJ] .*|V.* ppa .*");
    const ll_reading *at_det = det_re ? tok_reading_matches(atr_det, det_re) : NULL;
    const ll_reading *at_word = w_re ? tok_reading_matches(atr_word, w_re) : NULL;
    if (det_re) pcre2_code_free(det_re);
    if (w_re) pcre2_code_free(w_re);
    if (!at_det || !at_word || !at_det->pos || !at_word->pos) return 0;
    int is_noun = at_word->pos[0] == 'N' || at_word->pos[0] == 'Z';
    int is_adj = at_word->pos[0] == 'J';
    const char *prefix = "[ZNJ] ";
    if (is_noun && !is_adj)
        prefix = "[NZ] ";
    else if (!is_noun && is_adj)
        prefix = "J ";
    static const char *const gender_number[4] = {"([me]) (s|sp)", "([fe]) (s|sp)",
                                                  "([me]) (p|sp)", "([fe]) (p|sp)"};
    static const char *const determiner_pat = "((P.)?D |J |V.* ppa )";
    ll_strvec det_forms[4] = {{0}};
    ll_strvec word_forms[4] = {{0}};
    for (int i = 0; i < 4; i++) {
        char det_pat[256], wpat[256];
        snprintf(det_pat, sizeof(det_pat), "%s%s", determiner_pat, gender_number[i]);
        snprintf(wpat, sizeof(wpat), "%s%s", prefix, gender_number[i]);
        if (at_det->lemma && *at_det->lemma)
            ll_french_synth_with_tag_regex(&lang->synth, at_det->lemma, det_pat, &det_forms[i]);
        if (at_word->lemma && *at_word->lemma)
            ll_french_synth_with_tag_regex(&lang->synth, at_word->lemma, wpat, &word_forms[i]);
        char pat2[64];
        snprintf(pat2, sizeof(pat2), ".+%s", gender_number[i]);
        pcre2_code *re = compile_full_pat(pat2);
        if (det_forms[i].n == 0 && re && re_full(re, at_det->pos))
            ll_strvec_push(&det_forms[i], atr_det->text ? atr_det->text : "");
        if (word_forms[i].n == 0 && re && re_full(re, at_word->pos))
            ll_strvec_push(&word_forms[i], atr_word->text ? atr_word->text : "");
        if (re) pcre2_code_free(re);
    }
    ll_strvec repl = {0};
    static const char *const exc_det[] = {"bels", "fols", "mols", "nouvels"};
    for (int i = 0; i < 4; i++) {
        for (size_t cw = 0; cw < word_forms[i].n; cw++) {
            for (size_t cd = 0; cd < det_forms[i].n; cd++) {
                const char *df = det_forms[i].items[cd];
                int exc = 0;
                for (size_t q = 0; q < sizeof(exc_det) / sizeof(exc_det[0]); q++)
                    if (strcmp(exc_det[q], df) == 0) {
                        exc = 1;
                        break;
                    }
                if (exc) continue;
                char *det = strdup(df);
                char *word = strdup(word_forms[i].items[cw]);
                if (!det || !word) {
                    free(det);
                    free(word);
                    continue;
                }
                if (is_det_cap) {
                    char *u = ll_utf8_upper_first(det);
                    free(det);
                    det = u;
                }
                if (is_word_cap) {
                    char *u = ll_utf8_upper_first(word);
                    free(word);
                    word = u;
                }
                if (is_det_allupper && det) {
                    char *u = ll_utf8_toupper(det);
                    free(det);
                    det = u;
                }
                if (is_word_allupper && word) {
                    char *u = ll_utf8_toupper(word);
                    free(word);
                    word = u;
                }
                if (!det || !word) {
                    free(det);
                    free(word);
                    continue;
                }
                size_t need = strlen(det) + strlen(word) + 2;
                char *r = (char *)malloc(need);
                if (r) {
                    snprintf(r, need, "%s %s", det, word);
                    char *clean = replace_all_str(r, "' ", "'");
                    free(r);
                    r = clean;
                }
                free(det);
                free(word);
                if (!r) continue;
                size_t wtl = strlen(atr_word->text ? atr_word->text : "");
                size_t rl = strlen(r);
                int ends_word = wtl > 0 && rl >= wtl &&
                                strcmp(r + rl - wtl, atr_word->text ? atr_word->text : "") == 0;
                if (fr_suggestion_has_no_errors(lang, r) && !strvec_contains(&repl, r)) {
                    if (ends_word)
                        strvec_insert(&repl, 0, r);
                    else
                        ll_strvec_push(&repl, r);
                }
                free(r);
            }
        }
    }
    for (int i = 0; i < 4; i++) {
        ll_strvec_free(&det_forms[i]);
        ll_strvec_free(&word_forms[i]);
    }
    ll_strvec combined = {0};
    for (size_t i = 0; i < rm->n_suggestions; i++) ll_strvec_push(&combined, rm->suggestions[i]);
    for (size_t i = 0; i < repl.n; i++) ll_strvec_push(&combined, repl.items[i]);
    ll_strvec_free(&repl);
    rm_set_suggestions(rm, &combined);
    return 1;
}

/* ------------------------------------------------------------------ */
/* InterrogativeVerbFilter                                            */
/* ------------------------------------------------------------------ */

typedef struct {
    pcre2_code *obj_2p, *obj_1p, *obj_any;
    pcre2_code *one_s, *two_s, *three_s, *one_p, *two_p, *three_p;
    pcre2_code *verb_any;
    int ready;
} fr_inter_re;

static fr_inter_re IR;
static once_flag IR_ONCE = ONCE_FLAG_INIT;

static void fr_inter_re_init(void) {
    IR.obj_2p = compile_full_pat("R pers obj 2 p");
    IR.obj_1p = compile_full_pat("R pers obj 1 p");
    IR.obj_any = compile_full_pat("R pers obj.*");
    IR.one_s = compile_full_pat(".* 1 s");
    IR.two_s = compile_full_pat(".* 2 s");
    IR.three_s = compile_full_pat(".* 3( [mfe])? s");
    IR.one_p = compile_full_pat(".* 1 p");
    IR.two_p = compile_full_pat(".* 2 p");
    IR.three_p = compile_full_pat(".* 3( [mf])? p");
    IR.verb_any = compile_full_pat("V .*");
    IR.ready = 1;
}

static const ll_reading *fr_reading_with_tag_regex(const ll_token *tok, pcre2_code *re) {
    if (!tok || !re) return NULL;
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (p && *p && re_full(re, p)) return &tok->readings[i];
    }
    return NULL;
}

static char *fr_inter_make_wrong(const char *s) {
    static const char *const pairs[][2] = {
        {"a", "\xC3\xA4"}, {"e", "\xC3\xAB"}, {"i", "\xC3\xAD"}, {"o", "\xC3\xB6"},
        {"u", "\xC3\xBC"}, {"\xC3\xA9", "\xC3\xAB"}, {"\xC3\xA0", "\xC3\xA4"},
        {"\xC3\xA8", "\xC3\xAB"}, {"\xC3\xB9", "\xC3\xBC"}, {"\xC3\xA2", "\xC3\xA4"},
        {"\xC3\xAA", "\xC3\xAB"}, {"\xC3\xAE", "\xC3\xAF"}, {"\xC3\xB4", "\xC3\xB6"},
        {"\xC3\xBB", "\xC3\xBC"},
    };
    if (!s) s = "";
    for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
        if (strstr(s, pairs[i][0])) return fr_replace_literal_all(s, pairs[i][0], pairs[i][1]);
    }
    size_t l = strlen(s);
    char *out = (char *)malloc(l + 2);
    if (out) {
        memcpy(out, s, l);
        out[l] = '-';
        out[l + 1] = '\0';
    }
    return out;
}

static char *fr_preserve_case(const char *input, const char *model) {
    if (!model || !*model) return strdup(input ? input : "");
    if (ll_is_capitalized_word(model)) {
        char *lo = ll_utf8_tolower(input ? input : "");
        if (!lo) return NULL;
        char *r = ll_utf8_upper_first(lo);
        free(lo);
        return r;
    }
    if (ll_is_all_uppercase(model)) return ll_utf8_toupper(input ? input : "");
    return strdup(input ? input : "");
}

/* Drop the last n Unicode codepoints from s. */
static char *fr_drop_last_cps(const char *s, int n) {
    size_t len = strlen(s);
    size_t end = len;
    for (int i = 0; i < n && end > 0; i++) {
        size_t p = end - 1;
        while (p > 0 && ((unsigned char)s[p] & 0xC0) == 0x80) p--;
        end = p;
    }
    return strndup(s, end);
}

static int filter_interrogative_verb(const ll_token *tokens, int n_tokens, const ll_raw_match *m,
                                     ll_rule_match *rm, ll_language *lang,
                                     const ll_filter_args *a) {
    const char *pronoun_from = ll_filter_arg(a, "PronounFrom");
    const char *verb_from = ll_filter_arg(a, "VerbFrom");
    if (!pronoun_from || !verb_from) return 0;
    int pos_pronoun = atoi(pronoun_from);
    int pos_verb = atoi(verb_from);
    int slice_len = m->last_match - m->first_match + 1;
    if (pos_pronoun < 1 || pos_pronoun > slice_len || pos_verb < 1 || pos_verb > slice_len)
        return 0;
    int pronoun_idx = m->first_match + pos_pronoun - 1;
    int verb_idx = m->first_match + pos_verb - 1;
    if (pronoun_idx < 0 || pronoun_idx >= n_tokens || verb_idx < 0 || verb_idx >= n_tokens)
        return 0;
    call_once(&IR_ONCE, fr_inter_re_init);
    const ll_token *atr_pronoun = &tokens[pronoun_idx];
    const ll_token *atr_verb = &tokens[verb_idx];
    const char *desired_postag = NULL;
    ll_strvec extra = {0};
    if (tok_pos_matches(atr_pronoun, IR.obj_2p)) {
        desired_postag = "V.* (imp) [23] [sp]|V .*(ind|cond).* 2 p";
    } else if (tok_pos_matches(atr_pronoun, IR.obj_1p)) {
        desired_postag = "V.* (imp) .*|V .*(ind|cond).* 1 p";
    } else if (tok_pos_matches(atr_pronoun, IR.obj_any)) {
        desired_postag = "V.* (imp) .*";
    } else if (tok_pos_matches(atr_pronoun, IR.one_s)) {
        desired_postag = "V .*(ind|cond).* 1 s";
        const ll_reading *reading = fr_reading_with_tag_regex(atr_verb, IR.verb_any);
        if (reading && reading->lemma) {
            ll_strvec participles = {0};
            ll_french_synth_with_tag_regex(&lang->synth, reading->lemma, "V ppa [me] sp?",
                                           &participles);
            if (participles.n > 0) {
                const char *p0 = participles.items[0];
                size_t pl = strlen(p0);
                if (pl >= 2 && (unsigned char)p0[pl - 2] == 0xC3 && (unsigned char)p0[pl - 1] == 0xA9) {
                    ll_strvec_push(&extra, p0);
                    char *base = strndup(p0, pl - 2);
                    if (base) {
                        char *e = (char *)malloc(strlen(base) + 3);
                        if (e) {
                            sprintf(e, "%s\xC3\xA8", base);
                            ll_strvec_push_owned(&extra, e);
                        }
                        free(base);
                    }
                }
            }
            ll_strvec_free(&participles);
        }
    } else if (tok_pos_matches(atr_pronoun, IR.two_s)) {
        desired_postag = "V .*(ind|cond).* 2 s";
    } else if (tok_pos_matches(atr_pronoun, IR.three_s)) {
        desired_postag = "V .*(ind|cond).* 3 s";
    } else if (tok_pos_matches(atr_pronoun, IR.one_p)) {
        desired_postag = "V .*(ind|cond).* 1 p";
    } else if (tok_pos_matches(atr_pronoun, IR.two_p)) {
        desired_postag = "V .*(ind|cond).* 2 p";
    } else if (tok_pos_matches(atr_pronoun, IR.three_p)) {
        desired_postag = "V .*(ind|cond).* 3 p";
    }
    ll_strvec replacements = {0};
    const char *pron_text = atr_pronoun->text ? atr_pronoun->text : "";
    if (extra.n > 0) {
        const char *sep = strncmp(pron_text, "-", 1) == 0 ? "" : "-";
        for (size_t i = 0; i < extra.n; i++) {
            size_t need = strlen(extra.items[i]) + strlen(sep) + strlen(pron_text) + 1;
            char *comp = (char *)malloc(need);
            if (!comp) continue;
            snprintf(comp, need, "%s%s%s", extra.items[i], sep, pron_text);
            size_t cl = strlen(comp);
            int pos = 0;
            if (cl >= 4 && strcmp(comp + cl - 4, "e-je") == 0) pos = 1;
            if (!pos && !strvec_contains(&replacements, comp))
                ll_strvec_push_owned(&replacements, comp);
            else
                free(comp);
        }
    } else if (desired_postag != NULL) {
        char *aux_word = NULL;
        const char *verb_text = atr_verb->text ? atr_verb->text : "";
        if (tok_is_tagged(atr_verb))
            aux_word = fr_inter_make_wrong(verb_text);
        else
            aux_word = strdup(verb_text);
        ll_strvec suggestions = {0};
        if (aux_word) ll_french_spelling_word_suggestions(lang, aux_word, &suggestions);
        free(aux_word);
        pcre2_code *desired_re = compile_full_pat(desired_postag);
        const char *sep = strncmp(pron_text, "-", 1) == 0 ? "" : "-";
        for (size_t si = 0; si < suggestions.n; si++) {
            const char *sugg = suggestions.items[si];
            ll_reading *rs = NULL;
            size_t rn = 0;
            ll_french_tag_word(lang, sugg, &rs, &rn);
            if (reading_list_matches(desired_re, rs, rn)) {
                const char *tok_s = (rn > 0 && rs[0].token) ? rs[0].token : sugg;
                size_t need = strlen(tok_s) + strlen(sep) + strlen(pron_text) + 1;
                char *comp = (char *)malloc(need);
                if (comp) {
                    snprintf(comp, need, "%s%s%s", tok_s, sep, pron_text);
                    if (strcasecmp(comp, "peux-je") == 0) {
                        char *pc = fr_preserve_case("puis-je", comp);
                        free(comp);
                        comp = pc;
                    }
                    if (comp && strlen(comp) >= 4 &&
                        strcmp(comp + strlen(comp) - 4, "e-je") == 0) {
                        char *base = fr_drop_last_cps(comp, 4);
                        if (base) {
                            size_t bl = strlen(base);
                            char *c1 = (char *)malloc(bl + 6);
                            if (c1) {
                                sprintf(c1, "%s\xC3\xA9-je", base);
                                if (!strvec_contains(&replacements, c1))
                                    ll_strvec_push_owned(&replacements, c1);
                                else
                                    free(c1);
                            }
                            char *c2 = (char *)malloc(bl + 6);
                            if (c2) {
                                sprintf(c2, "%s\xC3\xA8-je", base);
                                if (!strvec_contains(&replacements, c2))
                                    ll_strvec_push_owned(&replacements, c2);
                                else
                                    free(c2);
                            }
                            free(base);
                        }
                        free(comp);
                    } else if (comp && !strvec_contains(&replacements, comp)) {
                        ll_strvec_push_owned(&replacements, comp);
                    } else {
                        free(comp);
                    }
                }
            }
            ll_readings_free(rs, rn);
        }
        if (desired_re) pcre2_code_free(desired_re);
        ll_strvec_free(&suggestions);
    }
    ll_strvec_free(&extra);
    if (replacements.n > 0) rm_set_suggestions(rm, &replacements);
    else ll_strvec_free(&replacements);
    return 1;
}

/* ------------------------------------------------------------------ */
/* PostponedAdjectiveConcordanceFilter                                */
/* ------------------------------------------------------------------ */

typedef struct {
    pcre2_code *NOM, *NOM_MS, *NOM_FS, *NOM_MP, *NOM_MN, *NOM_FP, *NOM_CS, *NOM_CP;
    pcre2_code *NOM_DET, *_GN_, *_GN_MS, *_GN_FS, *_GN_MP, *_GN_FP, *_GN_CS, *_GN_CP;
    pcre2_code *_GN_MN, *_GN_FN;
    pcre2_code *DET, *DET_CS, *DET_MS, *DET_FS, *DET_MP, *DET_FP, *DET_CP;
    pcre2_code *GN_MS, *GN_FS, *GN_MP, *GN_FP, *GN_CP, *GN_CS, *GN_MN, *GN_FN;
    pcre2_code *ADJECTIU, *ADJECTIU_MS, *ADJECTIU_FS, *ADJECTIU_MP, *ADJECTIU_FP;
    pcre2_code *ADJECTIU_CP, *ADJECTIU_CS, *ADJECTIU_MN, *ADJECTIU_FN;
    pcre2_code *ADJECTIU_S, *ADJECTIU_P, *ADJECTIU_M, *ADJECTIU_F;
    pcre2_code *ADVERBI, *CONJUNCIO, *PUNTUACIO, *LOC_ADV, *ADVERBIS_ACCEPTATS;
    pcre2_code *COORDINACIO_IONI, *KEEP_COUNT, *KEEP_COUNT2, *STOP_COUNT;
    pcre2_code *PREPOSICIONS, *PREPOSICIO_CANVI_NIVELL, *VERB, *INFINITIVE, *GV;
} fr_post_re;

static fr_post_re PR;
static once_flag PR_ONCE = ONCE_FLAG_INIT;

static void fr_post_re_init(void) {
    PR.NOM = compile_full_pat("[NZ] .*");
    PR.NOM_MS = compile_full_pat("[NZ] m s");
    PR.NOM_FS = compile_full_pat("[NZ] f s");
    PR.NOM_MP = compile_full_pat("[NZ] m p");
    PR.NOM_MN = compile_full_pat("[NZ] m sp");
    PR.NOM_FP = compile_full_pat("[NZ] f p");
    PR.NOM_CS = compile_full_pat("[NZ] e s");
    PR.NOM_CP = compile_full_pat("[NZ] e sp");
    PR.NOM_DET = compile_full_pat("[NZ] .*|(P\\+)?D .*");
    PR._GN_ = compile_full_pat("_GN_.*");
    PR._GN_MS = compile_full_pat("_GN_MS");
    PR._GN_FS = compile_full_pat("_GN_FS");
    PR._GN_MP = compile_full_pat("_GN_MP");
    PR._GN_FP = compile_full_pat("_GN_FP");
    PR._GN_CS = compile_full_pat("_GN_[MF]S");
    PR._GN_CP = compile_full_pat("_GN_[MF]P");
    PR._GN_MN = compile_full_pat("_GN_M[SP]");
    PR._GN_FN = compile_full_pat("_GN_F[SP]");
    PR.DET = compile_full_pat("(P\\+)?D .*");
    PR.DET_CS = compile_full_pat("(P\\+)?D e s");
    PR.DET_MS = compile_full_pat("(P\\+)?D m s");
    PR.DET_FS = compile_full_pat("(P\\+)?D f s");
    PR.DET_MP = compile_full_pat("(P\\+)?D m p");
    PR.DET_FP = compile_full_pat("(P\\+)?D f p");
    PR.DET_CP = compile_full_pat("(P\\+)?D e p");
    PR.GN_MS = compile_full_pat("[NZ] [me] (s|sp)|J [me] (s|sp)|V ppa m s|(P\\+)?D m (s|sp)");
    PR.GN_FS = compile_full_pat("[NZ] [fe] (s|sp)|J [fe] (s|sp)|V ppa f s|(P\\+)?D f (s|sp)");
    PR.GN_MP = compile_full_pat("[NZ] [me] (p|sp)|J [me] (p|sp)|V ppa m p|(P\\+)?D m (p|sp)");
    PR.GN_FP = compile_full_pat("[NZ] [fe] (p|sp)|J [fe] (p|sp)|V ppa f p|(P\\+)?D f (p|sp)");
    PR.GN_CP = compile_full_pat("[NZ] [fme] (p|sp)|J [fme] (p|sp)|(P\\+)?D [fme] (p|sp)");
    PR.GN_CS = compile_full_pat("[NZ] [fme] (s|sp)|J [fme] (s|sp)|(P\\+)?D [fme] (s|sp)");
    PR.GN_MN = compile_full_pat("[NZ] [me] (s|p|sp)|J [me] (s|p|sp)|(P\\+)?D [me] (s|p|sp)");
    PR.GN_FN = compile_full_pat("[NZ] [fe] (s|p|sp)|J [fe] (s|p|sp)|(P\\+)?D [fe] (s|p|sp)");
    PR.ADJECTIU = compile_full_pat("J .*|V ppa .*|PX.*");
    PR.ADJECTIU_MS = compile_full_pat("J [me] (s|sp)|V ppa m s");
    PR.ADJECTIU_FS = compile_full_pat("J [fe] (s|sp)|V ppa f s");
    PR.ADJECTIU_MP = compile_full_pat("J [me] (p|sp)|V ppa m p");
    PR.ADJECTIU_FP = compile_full_pat("J [fe] (p|sp)|V ppa f p");
    PR.ADJECTIU_CP = compile_full_pat("J e (p|sp)");
    PR.ADJECTIU_CS = compile_full_pat("J e (s|sp)");
    PR.ADJECTIU_MN = compile_full_pat("J m sp");
    PR.ADJECTIU_FN = compile_full_pat("J f sp");
    PR.ADJECTIU_S = compile_full_pat("J .* (s|sp)|V ppa . s");
    PR.ADJECTIU_P = compile_full_pat("J .* (p|sp)|V ppa . p");
    PR.ADJECTIU_M = compile_full_pat("J [me] .*|V ppa [me] .*");
    PR.ADJECTIU_F = compile_full_pat("J [fe] .*|V ppa [fe] .*");
    PR.ADVERBI = compile_full_pat("A");
    PR.CONJUNCIO = compile_full_pat("C .*");
    PR.PUNTUACIO = compile_full_pat("_PUNCT");
    PR.LOC_ADV = compile_full_pat("A");
    PR.ADVERBIS_ACCEPTATS = compile_full_pat("A");
    PR.COORDINACIO_IONI = compile_full_pat("et|ou|ni");
    PR.KEEP_COUNT = compile_full_pat(
        "Y|J .*|N .*|D .*|P.*|V ppa .*|M nonfin|UNKNOWN|Z.*|V.* inf|V ppr");
    PR.KEEP_COUNT2 = compile_full_pat(",|et|ou|ni");
    PR.STOP_COUNT = compile_full_pat("[;:\\(\\)\\[\\]\xE2\x80\x93\xE2\x80\x94\xE2\x80\x95\xE2\x80\x92]");
    PR.PREPOSICIONS = compile_full_pat("P.*");
    PR.PREPOSICIO_CANVI_NIVELL = compile_full_pat(
        "d'|de|des|du|\xC3\xA0|au|aux|en|dans|sur|entre|par|pour|avec|sans|contre|comme");
    PR.VERB = compile_full_pat("V.* (inf|ind|sub|con|ppr|imp).*");
    PR.INFINITIVE = compile_full_pat("V.* inf");
    PR.GV = compile_full_pat("_GV_");
}

typedef struct {
    int adv, conj, punct, infinitive;
} fr_pa_state;

static void pa_init(fr_pa_state *st) {
    st->adv = st->conj = st->punct = st->infinitive = 0;
}

static void pa_update(fr_pa_state *st, const ll_token *tok) {
    st->conj |= tok_pos_matches(tok, PR.CONJUNCIO);
    if (tok->text && strcmp(tok->text, "com") == 0) return;
    if (tok_pos_matches(tok, PR.NOM) || tok_pos_matches(tok, PR.ADJECTIU)) {
        pa_init(st);
        return;
    }
    st->adv |= tok_pos_matches(tok, PR.ADVERBI);
    st->punct |= (tok_pos_matches(tok, PR.PUNTUACIO) ||
                  (tok->text && strcmp(tok->text, ",") == 0));
    st->infinitive |= tok_pos_matches(tok, PR.INFINITIVE);
}

static int pa_keep_counting(const ll_token *tokens, int n_tokens, int idx, fr_pa_state *st) {
    if (idx < 0 || idx >= n_tokens) return 0;
    const ll_token *t = &tokens[idx];
    if (text_matches(t, PR.PREPOSICIO_CANVI_NIVELL)) return 1;
    if (t->text && strcmp(t->text, ".") == 0) return 1;
    if ((st->adv && st->conj) || (st->adv && st->punct) || (st->conj && st->punct) ||
        (st->punct && tok_pos_matches(t, PR.PUNTUACIO)) ||
        (st->infinitive && text_matches(t, PR.COORDINACIO_IONI)) ||
        (st->infinitive && st->adv))
        return 0;
    int keep = tok_pos_matches(t, PR.KEEP_COUNT) || text_matches(t, PR.KEEP_COUNT2) ||
               tok_pos_matches(t, PR.ADVERBIS_ACCEPTATS);
    if (keep && text_matches(t, PR.STOP_COUNT)) keep = 0;
    if (keep && tok_pos_matches(t, PR.GV) && !tok_pos_matches(t, PR._GN_)) keep = 0;
    return keep;
}

static int pa_update_j(const ll_token *tokens, int n_tokens, int i, int j, int level) {
    (void)level;
    if (i - j >= 0 && i - j < n_tokens &&
        text_matches(&tokens[i - j], PR.COORDINACIO_IONI)) {
        if (i - j - 1 > 0 && i - j + 1 < n_tokens) {
            if (tok_pos_matches(&tokens[i - j - 1], PR.DET) && tokens[i - j + 1].text &&
                strcmp(tokens[i - j + 1].text, "plus") == 0)
                j = j + 1;
        }
    }
    return j;
}

static const ll_reading *pa_reading_matches(const ll_token *tok, pcre2_code *re) {
    return tok_reading_matches(tok, re);
}

static int filter_postponed_adj(const ll_token *tokens, int n_tokens, const ll_raw_match *m,
                                ll_rule_match *rm, ll_language *lang, const ll_filter_args *a) {
    (void)a;
    call_once(&PR_ONCE, fr_post_re_init);
    int i = m->first_match;
    if (i < 1 || i >= n_tokens) i = m->first_match;
    if (i < 0 || i >= n_tokens) return 0;
    int j;
    int is_plural = 1;
    int is_prev_noun = 0;
    pcre2_code *subst = NULL, *gn = NULL, *adj = NULL;
    int can_ms = 0, can_fs = 0, can_mp = 0, can_fp = 0, can_p = 0;
    int cNt[4] = {0}, cNMS[4] = {0}, cNFS[4] = {0}, cNMP[4] = {0}, cNMN[4] = {0};
    int cNFP[4] = {0}, cNCS[4] = {0}, cNCP[4] = {0};
    int cDMS[4] = {0}, cDFS[4] = {0}, cDMP[4] = {0}, cDFP[4] = {0};
    int cN[4] = {0}, cD[4] = {0};
    int level = 0;
    fr_pa_state st;
    pa_init(&st);
    j = 1;
    while (i - j > 0 && pa_keep_counting(tokens, n_tokens, i - j, &st) && level < 4) {
        int idx = i - j;
        if (!is_prev_noun) {
            if (tok_pos_matches(&tokens[idx], PR.NOM) ||
                (idx - 1 > 0 && !tok_pos_matches(&tokens[idx], PR.NOM) &&
                 tok_pos_matches(&tokens[idx], PR.ADJECTIU) &&
                 tok_pos_matches(&tokens[idx - 1], PR.DET))) {
                if (tok_pos_matches(&tokens[idx], PR._GN_MS)) { cNMS[level]++; can_ms = 1; }
                if (tok_pos_matches(&tokens[idx], PR._GN_FS)) { cNFS[level]++; can_fs = 1; }
                if (tok_pos_matches(&tokens[idx], PR._GN_MP)) { cNMP[level]++; can_mp = 1; }
                if (tok_pos_matches(&tokens[idx], PR._GN_FP)) { cNFP[level]++; can_fp = 1; }
            }
            if (!tok_pos_matches(&tokens[idx], PR._GN_)) {
                if (tok_pos_matches(&tokens[idx], PR.NOM_MS)) { cNMS[level]++; can_ms = 1; }
                else if (tok_pos_matches(&tokens[idx], PR.NOM_FS)) { cNFS[level]++; can_fs = 1; }
                else if (tok_pos_matches(&tokens[idx], PR.NOM_MP)) { cNMP[level]++; can_mp = 1; }
                else if (tok_pos_matches(&tokens[idx], PR.NOM_MN)) {
                    cNMN[level]++; can_ms = 1; can_mp = 1;
                } else if (tok_pos_matches(&tokens[idx], PR.NOM_FP)) { cNFP[level]++; can_fp = 1; }
                else if (tok_pos_matches(&tokens[idx], PR.NOM_CS)) {
                    cNCS[level]++; can_ms = 1; can_fs = 1;
                } else if (tok_pos_matches(&tokens[idx], PR.NOM_CP)) {
                    cNCP[level]++; can_fp = 1; can_mp = 1;
                }
            }
        }
        if (tok_pos_matches(&tokens[idx], PR.NOM)) {
            cNt[level]++;
            is_prev_noun = 1;
        } else {
            is_prev_noun = 0;
        }
        if (tok_pos_matches(&tokens[idx], PR.DET_CS)) {
            if (idx + 1 < n_tokens && tok_pos_matches(&tokens[idx + 1], PR.NOM_MS)) {
                cDMS[level]++; can_ms = 1;
            }
            if (idx + 1 < n_tokens && tok_pos_matches(&tokens[idx + 1], PR.NOM_FS)) {
                cDFS[level]++; can_fs = 1;
            }
        }
        if (tok_pos_matches(&tokens[idx], PR.DET_CP)) {
            if (idx + 1 < n_tokens && tok_pos_matches(&tokens[idx + 1], PR.NOM_MP)) {
                cDMS[level]++; can_mp = 1;
            }
            if (idx + 1 < n_tokens && tok_pos_matches(&tokens[idx + 1], PR.NOM_FP)) {
                cDFS[level]++; can_fp = 1;
            }
        }
        if (!tok_pos_matches(&tokens[idx], PR.ADVERBI)) {
            if (tok_pos_matches(&tokens[idx], PR.DET_MS)) { cDMS[level]++; can_ms = 1; }
            if (tok_pos_matches(&tokens[idx], PR.DET_FS)) { cDFS[level]++; can_fs = 1; }
            if (tok_pos_matches(&tokens[idx], PR.DET_MP)) { cDMP[level]++; can_mp = 1; }
            if (tok_pos_matches(&tokens[idx], PR.DET_FP)) { cDFP[level]++; can_fp = 1; }
        }
        if (idx - 1 > 0 && idx + 1 < n_tokens) {
            if (text_matches(&tokens[idx], PR.PREPOSICIO_CANVI_NIVELL) &&
                tok_pos_matches(&tokens[idx], PR.PREPOSICIONS) &&
                !tok_pos_matches(&tokens[idx], PR.CONJUNCIO) &&
                !text_matches(&tokens[idx - 1], PR.COORDINACIO_IONI) &&
                !tok_pos_matches(&tokens[idx + 1], PR.ADVERBI)) {
                level++;
            } else if (tokens[idx].text && tokens[idx + 1].text &&
                       strcasecmp(tokens[idx].text, "d'") == 0 &&
                       strcasecmp(tokens[idx + 1].text, "environ") == 0) {
                level++;
            }
        }
        j = pa_update_j(tokens, n_tokens, i, j, level);
        if (i - j >= 0 && i - j < n_tokens) pa_update(&st, &tokens[i - j]);
        j++;
    }
    level++;
    if (level > 4) level = 4;
    int cNtotal = 0, cDtotal = 0;
    for (j = 0; j < level; j++) {
        cN[j] = cNMS[j] + cNFS[j] + cNMP[j] + cNFP[j] + cNCS[j] + cNCP[j] + cNMN[j];
        cD[j] = cDMS[j] + cDFS[j] + cDMP[j] + cDFP[j];
        cNtotal += cN[j];
        cDtotal += cD[j];
        if (tok_pos_matches(&tokens[i], PR.ADJECTIU_MP) && (cN[j] > 1 || cD[j] > 1) &&
            (cNMS[j] + cNMN[j] + cNMP[j] + cNCS[j] + cNCP[j] + cDMS[j] + cDMP[j]) > 0 &&
            (cNFS[j] + cNFP[j] <= cNt[j]))
            return 0;
        if (tok_pos_matches(&tokens[i], PR.ADJECTIU_FP) && (cN[j] > 1 || cD[j] > 1) &&
            ((cNMS[j] + cNMP[j] + cNMN[j] + cDMS[j] + cDMP[j]) == 0 ||
             (cNt[j] > 0 && cNFS[j] + cNFP[j] >= cNt[j])))
            return 0;
        if (cN[j] + cD[j] > 0) {
            is_plural = is_plural && cD[j] > 1 && level > 1;
            can_p = can_p || cN[j] > 1;
        }
    }
    if (i - 2 > 0 && (cNMP[0] + cNFP[0] + cNCP[0]) > 0 && tokens[i - 2].text &&
        strcmp(tokens[i - 2].text, ",") == 0)
        is_plural = 1;
    if (cNtotal == 0 && cDtotal == 0) return 0;
    if (tok_pos_matches(&tokens[i], PR.ADJECTIU_CS)) {
        subst = PR.GN_CS; adj = PR.ADJECTIU_S; gn = PR._GN_CS;
    } else if (tok_pos_matches(&tokens[i], PR.ADJECTIU_CP)) {
        subst = PR.GN_CP; adj = PR.ADJECTIU_P; gn = PR._GN_CP;
    } else if (tok_pos_matches(&tokens[i], PR.ADJECTIU_MN)) {
        subst = PR.GN_MN; adj = PR.ADJECTIU_M; gn = PR._GN_MN;
    } else if (tok_pos_matches(&tokens[i], PR.ADJECTIU_FN)) {
        subst = PR.GN_FN; adj = PR.ADJECTIU_F; gn = PR._GN_FN;
    } else if (tok_pos_matches(&tokens[i], PR.ADJECTIU_MS)) {
        subst = PR.GN_MS; adj = PR.ADJECTIU_MS; gn = PR._GN_MS;
    } else if (tok_pos_matches(&tokens[i], PR.ADJECTIU_FS)) {
        subst = PR.GN_FS; adj = PR.ADJECTIU_FS; gn = PR._GN_FS;
    } else if (tok_pos_matches(&tokens[i], PR.ADJECTIU_MP)) {
        subst = PR.GN_MP; adj = PR.ADJECTIU_MP; gn = PR._GN_MP;
    } else if (tok_pos_matches(&tokens[i], PR.ADJECTIU_FP)) {
        subst = PR.GN_FP; adj = PR.ADJECTIU_FP; gn = PR._GN_FP;
    }
    if (!subst || !gn || !adj) return 0;
    j = 1;
    int keep_count = 1;
    while (i - j > 0 && keep_count) {
        int idx = i - j;
        if (tok_pos_matches(&tokens[idx], PR.NOM_DET) && tok_pos_matches(&tokens[idx], gn))
            return 0;
        if (!tok_pos_matches(&tokens[idx], PR._GN_) && tok_pos_matches(&tokens[idx], subst))
            return 0;
        keep_count = !tok_pos_matches(&tokens[idx], PR.NOM_DET);
        j++;
    }
    int necessary =
        (tok_pos_matches(&tokens[i - 1], PR.NOM) && !tok_pos_matches(&tokens[i - 1], subst)) ||
        (tok_pos_matches(&tokens[i - 1], PR._GN_) && !tok_pos_matches(&tokens[i - 1], gn)) ||
        (tok_pos_matches(&tokens[i - 1], PR.ADJECTIU) && !tok_pos_matches(&tokens[i - 1], adj)) ||
        (i > 2 && tok_pos_matches(&tokens[i - 1], PR.ADVERBIS_ACCEPTATS) &&
         !tok_pos_matches(&tokens[i - 2], PR.VERB) &&
         !tok_pos_matches(&tokens[i - 2], PR.PREPOSICIONS)) ||
        (i > 3 && tok_pos_matches(&tokens[i - 1], PR.LOC_ADV) &&
         tok_pos_matches(&tokens[i - 2], PR.LOC_ADV) &&
         !tok_pos_matches(&tokens[i - 3], PR.VERB) &&
         !tok_pos_matches(&tokens[i - 3], PR.PREPOSICIONS));
    if (!necessary) return 0;
    if (!(is_plural && tok_pos_matches(&tokens[i], PR.ADJECTIU_S))) {
        j = 1;
        pa_init(&st);
        while (i - j > 0 && pa_keep_counting(tokens, n_tokens, i - j, &st) &&
               (level > 1 || j < 4)) {
            int idx = i - j;
            if (!tok_pos_matches(&tokens[idx], PR._GN_) &&
                tok_pos_matches(&tokens[idx], PR.NOM_DET) && tok_pos_matches(&tokens[idx], subst))
                return 0;
            if (tok_pos_matches(&tokens[idx], gn)) return 0;
            j = pa_update_j(tokens, n_tokens, i, j, 0);
            if (i - j >= 0 && i - j < n_tokens) pa_update(&st, &tokens[i - j]);
            j++;
        }
    }
    ll_strvec suggestions = {0};
    const ll_reading *at = pa_reading_matches(&tokens[i], PR.ADJECTIU_CS);
    if (at && at->lemma)
        ll_french_synth_with_tag_regex(&lang->synth, at->lemma, "J e p", &suggestions);
    if (suggestions.n == 0) {
        at = pa_reading_matches(&tokens[i], PR.ADJECTIU_CP);
        if (at && at->lemma)
            ll_french_synth_with_tag_regex(&lang->synth, at->lemma, "J e s", &suggestions);
    }
    if (suggestions.n == 0 && is_plural) {
        at = pa_reading_matches(&tokens[i], PR.ADJECTIU_P);
        if (at && at->lemma)
            ll_french_synth_with_tag_regex(&lang->synth, at->lemma, "J . p|V ppa . p", &suggestions);
    }
    at = pa_reading_matches(&tokens[i], PR.ADJECTIU);
    if (at && suggestions.n == 0 && at->lemma) {
        if (can_ms && !is_plural)
            ll_french_synth_with_tag_regex(&lang->synth, at->lemma, "J [me] sp?|V ppa m s",
                                           &suggestions);
        if (can_fs && !is_plural)
            ll_french_synth_with_tag_regex(&lang->synth, at->lemma, "J [fe] sp?|V ppa f s",
                                           &suggestions);
        if (can_mp)
            ll_french_synth_with_tag_regex(&lang->synth, at->lemma, "J [me] s?p|V ppa m p",
                                           &suggestions);
        if (can_fp)
            ll_french_synth_with_tag_regex(&lang->synth, at->lemma, "J [fe] s?p|V ppa f p",
                                           &suggestions);
        if (can_ms && (is_plural || can_p))
            ll_french_synth_with_tag_regex(&lang->synth, at->lemma, "J [me] s?p|V ppa m p",
                                           &suggestions);
        if (can_fs && !can_ms && (is_plural || can_p))
            ll_french_synth_with_tag_regex(&lang->synth, at->lemma, "J [fe] s?p|V ppa f p",
                                           &suggestions);
    }
    char *lower_tok = ll_utf8_tolower(tokens[i].text ? tokens[i].text : "");
    if (lower_tok) {
        strvec_remove_first(&suggestions, lower_tok);
        free(lower_tok);
    }
    if (suggestions.n == 0) {
        ll_strvec_free(&suggestions);
        return 0;
    }
    rm_distinct_suggestions(&suggestions);
    rm_set_suggestions(rm, &suggestions);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Dispatch                                                           */
/* ------------------------------------------------------------------ */

static int fr_filter_is_supported(const char *cls) {
    if (!cls) return 0;
    static const char *const classes[] = {
        "org.languagetool.rules.fr.FindSuggestionsFilter",
        "org.languagetool.rules.fr.FrenchSuppressMisspelledSuggestionsFilter",
        "org.languagetool.rules.fr.SuggestionsFilter",
        "org.languagetool.rules.spelling.multitoken.MultitokenSpellerFilter",
        "org.languagetool.rules.fr.WordWithDeterminerFilter",
        "org.languagetool.rules.fr.AdvancedSynthesizerFilter",
        "org.languagetool.rules.fr.InterrogativeVerbFilter",
        "org.languagetool.rules.fr.DateCheckFilter",
        "org.languagetool.rules.fr.DMYDateCheckFilter",
        "org.languagetool.rules.fr.NewYearDateFilter",
        "org.languagetool.rules.fr.PostponedAdjectiveConcordanceFilter",
        "org.languagetool.rules.fr.MakeContractionsFilter",
        "org.languagetool.rules.fr.FrenchNumberInWordFilter",
        "org.languagetool.rules.SuppressIfAnyRuleMatchesFilter",
    };
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++)
        if (strcmp(cls, classes[i]) == 0) return 1;
    return 0;
}

int ll_french_filter_is_supported(const char *cls) { return fr_filter_is_supported(cls); }

int ll_french_filters_load_language(ll_language *lang, const char *data_dir, char *err,
                                    size_t errsz) {
    (void)lang;
    (void)data_dir;
    (void)err;
    (void)errsz;
    return 0;
}

void ll_french_filters_free_language(ll_language *lang) { (void)lang; }

int ll_french_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                                const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    if (!rule || !rule->has_filter || !rule->filter_class || !*rule->filter_class) return 1;
    const char *cls = rule->filter_class;
    ll_filter_args a;
    if (ll_filter_args_parse(rule->filter_args, tokens, (int)n_tokens, m, &a) != 0) return 0;
    int keep = 1;
    if (strcmp(cls, "org.languagetool.rules.fr.FindSuggestionsFilter") == 0) {
        keep = filter_find_suggestions(tokens, (int)n_tokens, text, m, rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.fr.FrenchSuppressMisspelledSuggestionsFilter") == 0) {
        keep = filter_suppress_misspelled(rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.fr.SuggestionsFilter") == 0) {
        keep = filter_suggestions(rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.spelling.multitoken.MultitokenSpellerFilter") == 0) {
        keep = filter_multitoken_speller(tokens, (int)n_tokens, text, m, rm, lang);
    } else if (strcmp(cls, "org.languagetool.rules.fr.WordWithDeterminerFilter") == 0) {
        keep = filter_word_with_determiner(tokens, (int)n_tokens, m, rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.fr.AdvancedSynthesizerFilter") == 0) {
        keep = filter_advanced_synthesizer(tokens, (int)n_tokens, m, rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.fr.InterrogativeVerbFilter") == 0) {
        keep = filter_interrogative_verb(tokens, (int)n_tokens, m, rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.fr.DateCheckFilter") == 0) {
        keep = filter_date_check(tokens, (int)n_tokens, m, rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.fr.DMYDateCheckFilter") == 0) {
        /* Not used by active French rules; emulate DMY mapping if called. */
        if (ll_filter_arg(&a, "year") || ll_filter_arg(&a, "month") || ll_filter_arg(&a, "day") ||
            ll_filter_arg(&a, "date"))
            keep = 0;
        else
            keep = filter_date_check(tokens, (int)n_tokens, m, rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.fr.NewYearDateFilter") == 0) {
        keep = filter_new_year_date(m, (int)n_tokens, rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.fr.PostponedAdjectiveConcordanceFilter") == 0) {
        keep = filter_postponed_adj(tokens, (int)n_tokens, m, rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.fr.MakeContractionsFilter") == 0) {
        keep = filter_make_contractions(rm);
    } else if (strcmp(cls, "org.languagetool.rules.fr.FrenchNumberInWordFilter") == 0) {
        keep = filter_number_in_word(rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.SuppressIfAnyRuleMatchesFilter") == 0) {
        keep = filter_suppress_if_any(rm, lang, text, tokens, (int)n_tokens, &a);
    } else {
        keep = 0;
    }
    ll_filter_args_free(&a);
    return keep;
}
