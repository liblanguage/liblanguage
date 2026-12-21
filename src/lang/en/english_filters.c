#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <utf8proc.h>

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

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

static int re_full(pcre2_code *code, const char *s) {
    if (!code || !s) return 0;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
    if (!md) return 0;
    int rc = pcre2_match(code, (PCRE2_SPTR)s, strlen(s), 0, 0, md, NULL);
    pcre2_match_data_free(md);
    return rc >= 0;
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

static void rm_set_suggestions(ll_rule_match *rm, ll_strvec *v) {
    for (size_t i = 0; i < rm->n_suggestions; i++) free(rm->suggestions[i]);
    free(rm->suggestions);
    rm->suggestions = v->items;
    rm->n_suggestions = v->n;
    v->items = NULL;
    v->n = v->cap = 0;
}

static void rm_set_single_suggestion(ll_rule_match *rm, const char *s) {
    ll_strvec v = {0};
    ll_strvec_push(&v, s ? s : "");
    rm_set_suggestions(rm, &v);
}

static int strvec_contains_str(const ll_strvec *v, const char *s) {
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], s) == 0) return 1;
    return 0;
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
            if (t->sent_start || t->start < rm->from) i++;
            else break;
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
/* Filter state                                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    ll_speller *find_speller;
} en_filter_state;

static char *path_join(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

int ll_english_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    en_filter_state *st = (en_filter_state *)calloc(1, sizeof(en_filter_state));
    if (!st) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    char *p_dict = path_join(data_dir, "english.dict");
    char *p_info = path_join(data_dir, "english.info");
    if (p_dict && p_info) st->find_speller = ll_speller_new(p_dict, p_info, err, errsz);
    free(p_dict);
    free(p_info);
    lang->filter_state = st;
    return 0;
}

void ll_english_filters_free_language(ll_language *lang) {
    if (!lang || !lang->filter_state) return;
    en_filter_state *st = (en_filter_state *)lang->filter_state;
    ll_speller_free(st->find_speller);
    free(st);
    lang->filter_state = NULL;
}

/* ------------------------------------------------------------------ */
/* Date helpers                                                       */
/* ------------------------------------------------------------------ */

static int date_is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }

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

/* 1 = Sunday, ..., 7 = Saturday */
static int date_day_of_week(int year, int month1, int day) {
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int y = year;
    if (month1 < 3) y -= 1;
    int w = (y + y / 4 - y / 100 + y / 400 + t[month1 - 1] + day) % 7;
    if (w < 0) w += 7;
    return w + 1;
}

static int date_current_year(void) {
    if (ll_get_test_mode()) return 2014;
    time_t now = time(NULL);
    struct tm tmv;
    if (localtime_r(&now, &tmv)) return tmv.tm_year + 1900;
    return 1970;
}

static int date_real_current_year(void) {
    time_t now = time(NULL);
    struct tm tmv;
    if (localtime_r(&now, &tmv)) return tmv.tm_year + 1900;
    return 1970;
}

static int date_is_january(void) {
    if (ll_get_test_mode()) return 1;
    time_t now = time(NULL);
    struct tm tmv;
    if (localtime_r(&now, &tmv)) return tmv.tm_mon == 0;
    return 0;
}

static char *trim_special_chars(const char *s) {
    if (!s) return strdup("");
    size_t len = strlen(s);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        uint32_t cp;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
        int keep = (cat >= UTF8PROC_CATEGORY_LU && cat <= UTF8PROC_CATEGORY_LO) ||
                   (cat >= UTF8PROC_CATEGORY_ND && cat <= UTF8PROC_CATEGORY_NO) ||
                   (cat >= UTF8PROC_CATEGORY_ZS && cat <= UTF8PROC_CATEGORY_ZP) ||
                   (cat >= UTF8PROC_CATEGORY_PC && cat <= UTF8PROC_CATEGORY_PO);
        if (keep) {
            memcpy(out + o, s + i, k);
            o += k;
        }
        i += k;
    }
    out[o] = '\0';
    return out;
}

static int en_dow_from_str(const char *day_str) {
    if (!day_str) return 0;
    char *clean = trim_special_chars(day_str);
    if (!clean) return 0;
    char *lo = ll_utf8_tolower(clean);
    free(clean);
    if (!lo) return 0;
    int dow = 0;
    if (strncmp(lo, "su", 2) == 0) dow = 1;
    else if (strncmp(lo, "mo", 2) == 0) dow = 2;
    else if (strncmp(lo, "tu", 2) == 0) dow = 3;
    else if (strncmp(lo, "we", 2) == 0) dow = 4;
    else if (strncmp(lo, "th", 2) == 0) dow = 5;
    else if (strncmp(lo, "fr", 2) == 0) dow = 6;
    else if (strncmp(lo, "sa", 2) == 0) dow = 7;
    free(lo);
    return dow;
}

static const char *en_weekday_name(int dow) {
    switch (dow) {
        case 1: return "Sunday";
        case 2: return "Monday";
        case 3: return "Tuesday";
        case 4: return "Wednesday";
        case 5: return "Thursday";
        case 6: return "Friday";
        case 7: return "Saturday";
        default: return "";
    }
}

static int en_month_from_str(const char *month_str) {
    if (!month_str) return 0;
    char *clean = trim_special_chars(month_str);
    if (!clean) return 0;
    char *lo = ll_utf8_tolower(clean);
    free(clean);
    if (!lo) return 0;
    int m = 0;
    if (strncmp(lo, "jan", 3) == 0) m = 1;
    else if (strncmp(lo, "feb", 3) == 0) m = 2;
    else if (strncmp(lo, "mar", 3) == 0) m = 3;
    else if (strncmp(lo, "apr", 3) == 0) m = 4;
    else if (strncmp(lo, "may", 3) == 0) m = 5;
    else if (strncmp(lo, "jun", 3) == 0) m = 6;
    else if (strncmp(lo, "jul", 3) == 0) m = 7;
    else if (strncmp(lo, "aug", 3) == 0) m = 8;
    else if (strncmp(lo, "sep", 3) == 0) m = 9;
    else if (strncmp(lo, "oct", 3) == 0) m = 10;
    else if (strncmp(lo, "nov", 3) == 0) m = 11;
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
    while (*s && (*s == ' ' || *s == '\t')) s++;
    if (*s < '0' || *s > '9') return 0;
    return atoi(s);
}

static int date_parse_year_strict(const char *s, int *out) {
    if (!s || !*s) return 0;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0') return 0;
    *out = (int)v;
    return 1;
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

static char *day_str_like_original(const char *day, const char *original) {
    if (date_str_is_numeric(original)) return strdup(day);
    int number = atoi(day);
    int rem100 = number % 100;
    int rem10 = number % 10;
    const char *suf = "th";
    if (rem100 < 11 || rem100 > 13) {
        if (rem10 == 1) suf = "st";
        else if (rem10 == 2) suf = "nd";
        else if (rem10 == 3) suf = "rd";
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "%d%s", number, suf);
    return strdup(buf);
}

/* ------------------------------------------------------------------ */
/* DateRangeChecker                                                   */
/* ------------------------------------------------------------------ */

static int filter_date_range(ll_rule_match *rm, const ll_filter_args *a) {
    const char *xs = ll_filter_arg(a, "x");
    const char *ys = ll_filter_arg(a, "y");
    if (!xs || !ys) return 0;
    char *ex = NULL, *ey = NULL;
    long x = strtol(xs, &ex, 10);
    long y = strtol(ys, &ey, 10);
    if (ex == xs || *ex != '\0' || ey == ys || *ey != '\0') return 0;
    (void)rm;
    return x >= y ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* AdverbFilter                                                       */
/* ------------------------------------------------------------------ */

typedef struct { const char *adv, *adj; } adv_pair;
static const adv_pair adverb_pairs[] = {
#include "lang/en/english_adverb_map.inc"
};

static int filter_adverb(ll_rule_match *rm, const ll_filter_args *a) {
    const char *adverb = ll_filter_arg(a, "adverb");
    const char *noun = ll_filter_arg(a, "noun");
    if (!adverb || !noun) return 1;
    const char *adj = NULL;
    for (size_t i = 0; i < sizeof(adverb_pairs) / sizeof(adverb_pairs[0]); i++) {
        if (strcmp(adverb, adverb_pairs[i].adv) == 0) {
            adj = adverb_pairs[i].adj;
            break;
        }
    }
    if (adj && strcmp(adj, adverb) != 0) {
        size_t l = strlen(adj) + strlen(noun) + 2;
        char *s = (char *)malloc(l);
        if (s) {
            snprintf(s, l, "%s %s", adj, noun);
            rm_set_single_suggestion(rm, s);
            free(s);
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* OrdinalSuffixFilter                                                */
/* ------------------------------------------------------------------ */

static int filter_ordinal_suffix(ll_rule_match *rm) {
    if (rm->n_suggestions < 1 || !rm->suggestions[0]) return 1;
    const char *sug = rm->suggestions[0];
    size_t len = strlen(sug);
    char *ordinal = (char *)malloc(len + 1);
    if (!ordinal) return 1;
    size_t o = 0;
    for (size_t i = 0; i < len; i++)
        if (sug[i] >= '0' && sug[i] <= '9') ordinal[o++] = sug[i];
    ordinal[o] = '\0';
    size_t ol = o;
    const char *suffix = "th";
    if (ol >= 2) {
        const char *last2 = ordinal + ol - 2;
        if (strcmp(last2, "11") == 0 || strcmp(last2, "12") == 0 || strcmp(last2, "13") == 0) {
            suffix = "th";
        } else if (ordinal[ol - 1] == '1') suffix = "st";
        else if (ordinal[ol - 1] == '2') suffix = "nd";
        else if (ordinal[ol - 1] == '3') suffix = "rd";
    } else if (ol == 1) {
        if (ordinal[0] == '1') suffix = "st";
        else if (ordinal[0] == '2') suffix = "nd";
        else if (ordinal[0] == '3') suffix = "rd";
    }
    char *res = (char *)malloc(ol + 3);
    if (res) {
        memcpy(res, ordinal, ol);
        strcpy(res + ol, suffix);
        rm_set_single_suggestion(rm, res);
        free(res);
    }
    free(ordinal);
    return 1;
}

/* ------------------------------------------------------------------ */
/* DateCheckFilter (English)                                          */
/* ------------------------------------------------------------------ */

static int filter_date_check(const ll_token *tokens, int n_tokens, const ll_raw_match *m,
                             ll_rule_match *rm, const ll_filter_args *a) {
    const char *weekday_arg = ll_filter_arg(a, "weekDay");
    const char *day_arg = ll_filter_arg(a, "day");
    const char *month_arg = ll_filter_arg(a, "month");
    const char *year_arg = ll_filter_arg_def(a, "year", "-1");
    const char *date_arg = ll_filter_arg_def(a, "date", "-1");
    if (!weekday_arg || !date_arg) return 0;
    int dow_pos = ll_filter_ref_index(m, n_tokens, atoi(weekday_arg));
    if (dow_pos < 0) return 0;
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
        if (!copy) { free(dow_str); return 0; }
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
        if (!day_arg || !month_arg) {
            free(dow_str);
            return 0;
        }
        day_pos = ll_filter_ref_index(m, n_tokens, atoi(day_arg));
        month_pos = ll_filter_ref_index(m, n_tokens, atoi(month_arg));
        year_pos = ll_filter_ref_index(m, n_tokens, atoi(year_arg));
        if (day_pos < 0 || month_pos < 0) fail = 1;
        if (!fail) {
            day_str = strdup(tokens[day_pos].text ? tokens[day_pos].text : "");
            month_str = strdup(tokens[month_pos].text ? tokens[month_pos].text : "");
            if (year_pos >= 0) year_str = strdup(tokens[year_pos].text ? tokens[year_pos].text : "");
        }
    }
    if (fail) {
        free(dow_str); free(day_str); free(month_str); free(year_str);
        return 0;
    }
    int dow_from_string = en_dow_from_str(dow_str);
    int day = date_parse_day(day_str);
    int month1;
    if (date_str_is_numeric(month_str)) month1 = atoi(month_str);
    else month1 = en_month_from_str(month_str);
    int month0 = month1 - 1;
    int year;
    if (!year_str) year = date_current_year();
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
    if (year_pos >= 0 && date_valid(day, month0, current_year) &&
        date_day_of_week(current_year, month0 + 1, day) == dow_from_string) {
        char msg[256];
        snprintf(msg, sizeof(msg), "This date is wrong. Did you mean \"%d\"?", current_year);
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
        rm_set_suggestions(rm, &sugg);
        rm->from = tokens[year_pos].start;
        rm->to = tokens[year_pos].end;
        free(dow_str); free(day_str); free(month_str); free(year_str);
        return 1;
    }
    const char *real_day = en_weekday_name(dow_date);
    const char *day_name = en_weekday_name(dow_from_string);
    char cbuf[32];
    snprintf(cbuf, sizeof(cbuf), "%d", date_real_current_year());
    char *msg = replace_all_str(rm->message ? rm->message : "", "{realDay}", real_day);
    char *t = replace_all_str(msg, "{day}", day_name);
    free(msg);
    msg = replace_all_str(t, "{currentYear}", cbuf);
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
                    if (len + 2 > cap) { cap *= 2; s = (char *)realloc(s, cap); }
                    s[len++] = ' ';
                    s[len] = '\0';
                }
                const char *piece = (j == dow_pos) ? (pc ? pc : "") : (tokens[j].text ? tokens[j].text : "");
                size_t pl = strlen(piece);
                if (len + pl + 1 > cap) {
                    while (len + pl + 1 > cap) cap *= 2;
                    s = (char *)realloc(s, cap);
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
        char *day_piece_alloc = is_full_date ? NULL : day_str_like_original(corrected_day, day_str);
        const char *day_piece = day_piece_alloc ? day_piece_alloc : corrected_day;
        size_t cap = 128, len = 0;
        char *s = (char *)malloc(cap);
        if (s) {
            s[0] = '\0';
            for (int j = start_idx; j <= end_idx; j++) {
                if (j > start_idx && tokens[j].whitespace_before) {
                    if (len + 2 > cap) { cap *= 2; s = (char *)realloc(s, cap); }
                    s[len++] = ' ';
                    s[len] = '\0';
                }
                char *piece_alloc = NULL;
                const char *piece;
                if (j == day_pos) {
                    if (is_full_date) {
                        size_t need = strlen(year_str) + strlen(month_str) + strlen(corrected_day) + 4;
                        piece_alloc = (char *)malloc(need);
                        if (piece_alloc) snprintf(piece_alloc, need, "%s-%s-%s", year_str, month_str, corrected_day);
                        piece = piece_alloc ? piece_alloc : "";
                    } else {
                        piece = day_piece;
                    }
                } else {
                    piece = tokens[j].text ? tokens[j].text : "";
                }
                size_t pl = strlen(piece);
                if (len + pl + 1 > cap) {
                    while (len + pl + 1 > cap) cap *= 2;
                    s = (char *)realloc(s, cap);
                }
                memcpy(s + len, piece, pl);
                len += pl;
                s[len] = '\0';
                free(piece_alloc);
            }
            if (len > 0) ll_strvec_push_owned(&sugg, s);
            else free(s);
        }
        free(day_piece_alloc);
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

/* ------------------------------------------------------------------ */
/* FutureDateFilter                                                   */
/* ------------------------------------------------------------------ */

static int en_parse_month_arg(const char *s, int *out_month1) {
    if (!s || !*s) return 0;
    if (date_str_is_numeric(s)) {
        *out_month1 = atoi(s);
        return 1;
    }
    int m = en_month_from_str(s);
    if (m <= 0) return 0;
    *out_month1 = m;
    return 1;
}

static int filter_future_date(const ll_filter_args *a) {
    const char *year_s = ll_filter_arg(a, "year");
    const char *month_s = ll_filter_arg(a, "month");
    const char *day_s = ll_filter_arg(a, "day");
    if (!year_s || !month_s || !day_s) return 0;
    int year;
    if (!date_parse_year_strict(year_s, &year)) return 0;
    int month1;
    if (!en_parse_month_arg(month_s, &month1)) return 0;
    int day = date_parse_day(day_s);
    if (!date_valid(day, month1 - 1, year)) return 0;
    time_t date_t;
    struct tm tmv;
    memset(&tmv, 0, sizeof(tmv));
    tmv.tm_year = year - 1900;
    tmv.tm_mon = month1 - 1;
    tmv.tm_mday = day;
    tmv.tm_isdst = -1;
    date_t = mktime(&tmv);
    if (date_t == (time_t)-1) return 0;
    time_t now;
    if (ll_get_test_mode()) {
        struct tm test_tm;
        memset(&test_tm, 0, sizeof(test_tm));
        test_tm.tm_year = 2014 - 1900;
        test_tm.tm_mon = 0;
        test_tm.tm_mday = 1;
        test_tm.tm_isdst = -1;
        now = mktime(&test_tm);
    } else {
        now = time(NULL);
    }
    return date_t > now ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* NewYearDateFilter / YMDNewYearDateFilter                           */
/* ------------------------------------------------------------------ */

static int new_year_apply(ll_rule_match *rm, const char *year_s, const char *month_s, const char *day_s) {
    if (!year_s || !month_s || !day_s) return 0;
    int year;
    if (!date_parse_year_strict(year_s, &year)) return 0;
    char *month_clean = strip_soft_hyphen(month_s);
    char *day_clean = strip_soft_hyphen(day_s);
    if (!month_clean || !day_clean) {
        free(month_clean); free(day_clean);
        return 0;
    }
    int month1;
    if (date_str_is_numeric(month_clean)) month1 = atoi(month_clean);
    else month1 = en_month_from_str(month_clean);
    int month0 = month1 - 1;
    int day = date_parse_day(day_clean);
    free(month_clean);
    free(day_clean);
    if (!date_valid(day, month0, year)) return 0;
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

static int filter_ymd_new_year(ll_rule_match *rm, const ll_filter_args *a) {
    const char *date_s = ll_filter_arg(a, "date");
    if (!date_s) return 0;
    char *copy = strdup(date_s);
    if (!copy) return 0;
    char *p1 = strchr(copy, '-');
    char *p2 = p1 ? strchr(p1 + 1, '-') : NULL;
    if (!p1 || !p2) { free(copy); return 0; }
    *p1 = '\0';
    *p2 = '\0';
    char *year_s = copy;
    char *month_s = p1 + 1;
    char *day_s = p2 + 1;
    char *p3 = strchr(day_s, '-');
    if (p3) *p3 = '\0';
    int year;
    if (!date_parse_year_strict(year_s, &year)) { free(copy); return 0; }
    char real_date[256];
    snprintf(real_date, sizeof(real_date), "%d-%s-%s", year + 1, month_s, day_s);
    char *msg = replace_all_str(rm->message ? rm->message : "", "{realDate}", real_date);
    free(rm->message);
    rm->message = msg;
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        char *ns = replace_all_str(rm->suggestions[i], "{realDate}", real_date);
        free(rm->suggestions[i]);
        rm->suggestions[i] = ns;
    }
    int keep = new_year_apply(rm, year_s, month_s, day_s);
    free(copy);
    return keep;
}

/* ------------------------------------------------------------------ */
/* UnderlineSpacesFilter                                              */
/* ------------------------------------------------------------------ */

static int filter_underline_spaces(const ll_token *tokens, int n_tokens, const char *text,
                                   ll_rule_match *rm, const ll_filter_args *a) {
    const char *mode = ll_filter_arg(a, "underlineSpaces");
    if (!mode || !text) return 0;
    size_t sent_start = n_tokens > 0 ? tokens[0].sent_text_start : 0;
    size_t sent_end = n_tokens > 0 ? tokens[0].sent_text_end : strlen(text);
    if (sent_end < sent_start) sent_end = strlen(text);
    if (rm->from < sent_start) sent_start = rm->from;
    if (rm->to > sent_end) sent_end = rm->to;
    int before = strcmp(mode, "before") == 0 || strcmp(mode, "both") == 0;
    int after = strcmp(mode, "after") == 0 || strcmp(mode, "both") == 0;
    if (before && rm->from > sent_start) {
        size_t p = rm->from - 1;
        while (p > sent_start && ((unsigned char)text[p] & 0xC0) == 0x80) p--;
        uint32_t cp;
        size_t sz = ll_utf8_decode(text + p, &cp);
        if (sz > 0 && p + sz == rm->from && ll_utf8_is_space(cp)) rm->from = p;
    }
    if (after && rm->to < sent_end) {
        uint32_t cp;
        size_t sz = ll_utf8_decode(text + rm->to, &cp);
        if (sz > 0 && ll_utf8_is_space(cp) && rm->to + sz < sent_end) rm->to += sz;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* RegexAntiPatternFilter                                             */
/* ------------------------------------------------------------------ */

static int filter_regex_antipattern(const ll_token *tokens, int n_tokens, const char *text,
                                    const ll_rule *rule, ll_rule_match *rm) {
    if (!rule || !rule->filter_args || !text) return 0;
    const char *ap = strstr(rule->filter_args, "antipatterns:");
    if (!ap) return 0;
    ap += strlen("antipatterns:");
    const char *end = ap;
    while (*end && !isspace((unsigned char)*end)) end++;
    size_t alen = (size_t)(end - ap);
    char *copy = strndup(ap, alen);
    if (!copy) return 0;
    size_t sent_start = n_tokens > 0 ? tokens[0].sent_text_start : 0;
    size_t sent_end = n_tokens > 0 ? tokens[0].sent_text_end : strlen(text);
    if (sent_end < sent_start) sent_end = strlen(text);
    size_t from_rel = rm->from >= sent_start ? rm->from - sent_start : rm->from;
    size_t to_rel = rm->to >= sent_start ? rm->to - sent_start : rm->to;
    const char *subject = text + sent_start;
    size_t slen = sent_end - sent_start;
    int keep = 1;
    char *p = copy;
    while (p) {
        char *bar = strchr(p, '|');
        if (bar) *bar = '\0';
        if (*p) {
            int errcode = 0;
            PCRE2_SIZE erroff = 0;
            pcre2_code *code = pcre2_compile((PCRE2_SPTR)p, PCRE2_ZERO_TERMINATED,
                                             PCRE2_UTF | PCRE2_UCP, &errcode, &erroff, NULL);
            if (code) {
                pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
                if (md) {
                    size_t pos = 0;
                    while (pos <= slen) {
                        int rc = pcre2_match(code, (PCRE2_SPTR)subject, slen, pos, 0, md, NULL);
                        if (rc < 0) break;
                        PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
                        size_t ms = (size_t)ov[0], me = (size_t)ov[1];
                        if ((ms <= to_rel && me >= to_rel) || (ms <= from_rel && me >= from_rel)) {
                            keep = 0;
                            break;
                        }
                        pos = me > ms ? me : ms + 1;
                    }
                    pcre2_match_data_free(md);
                }
                pcre2_code_free(code);
            }
        }
        if (!keep) break;
        p = bar ? bar + 1 : NULL;
    }
    free(copy);
    return keep;
}

/* ------------------------------------------------------------------ */
/* ApostropheTypeFilter                                               */
/* ------------------------------------------------------------------ */

static int filter_apostrophe_type(const ll_token *tokens, int n_tokens, const ll_raw_match *m,
                                  const ll_rule_match *rm, const ll_filter_args *a) {
    const char *word_from = ll_filter_arg(a, "wordFrom");
    const char *has_t = ll_filter_arg(a, "hasTypographicalApostrophe");
    if (!word_from || !has_t) return 0;
    int want = strcasecmp(has_t, "true") == 0;
    int slice_len = m->last_match - m->first_match + 1;
    int pos_word = 0;
    if (strcmp(word_from, "marker") == 0) {
        while (pos_word < slice_len) {
            int idx = m->first_match + pos_word;
            if (idx < 0 || idx >= n_tokens) break;
            if (tokens[idx].start < rm->from) pos_word++;
            else break;
        }
        pos_word++;
    } else {
        pos_word = atoi(word_from);
    }
    if (pos_word < 1 || pos_word > slice_len) return 0;
    int idx = m->first_match + pos_word - 1;
    if (idx < 0 || idx >= n_tokens) return 0;
    int has = tokens[idx].typographic_apostrophe ? 1 : 0;
    return has == want ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* FindSuggestionsFilter                                              */
/* ------------------------------------------------------------------ */

static int reading_list_matches(pcre2_code *re, const ll_reading *rs, size_t n) {
    if (!re) return 0;
    for (size_t i = 0; i < n; i++) {
        const char *p = rs[i].pos;
        if (p && re_full(re, p)) return 1;
    }
    return 0;
}

static int equal_ignore_case_diacritics(const char *a, const char *b) {
    utf8proc_uint8_t *oa = NULL, *ob = NULL;
    utf8proc_ssize_t na = utf8proc_map((const utf8proc_uint8_t *)a, (utf8proc_ssize_t)strlen(a), &oa,
                                       (utf8proc_option_t)(UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_STRIPMARK | UTF8PROC_CASEFOLD));
    utf8proc_ssize_t nb = utf8proc_map((const utf8proc_uint8_t *)b, (utf8proc_ssize_t)strlen(b), &ob,
                                       (utf8proc_option_t)(UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_STRIPMARK | UTF8PROC_CASEFOLD));
    int eq = (na >= 0 && nb >= 0 && na == nb && (na == 0 || memcmp(oa, ob, (size_t)na) == 0));
    free(oa);
    free(ob);
    return eq;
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
    if (strcmp(word_from, "inmarker") == 0) {
        size_t len = rm->to > rm->from ? rm->to - rm->from : 0;
        const char *base = text ? text + rm->from : "";
        atr_word = lt_text_copy(base, len, 1);
    } else {
        int rel = filter_get_position(word_from, tokens, n_tokens, m, rm);
        if (rel < 0) return 0;
        int idx = m->first_match + rel;
        if (idx < 0 || idx >= n_tokens) return 0;
        atr_word = strdup(tokens[idx].text ? tokens[idx].text : "");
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
    ll_tagger_tag_word_en(&lang->tagger, atr_word, &orig_rs, &orig_n);
    if (diacritics_mode && reading_list_matches(desired_re, orig_rs, orig_n)) {
        ll_readings_free(orig_rs, orig_n);
        pcre2_code_free(desired_re);
        if (priority_re) pcre2_code_free(priority_re);
        if (remove_re) pcre2_code_free(remove_re);
        free(atr_word);
        return 0;
    }
    ll_readings_free(orig_rs, orig_n);
    ll_speller *sp = lang->speller;
    if (lang->filter_state) {
        en_filter_state *st = (en_filter_state *)lang->filter_state;
        if (st->find_speller) sp = st->find_speller;
    }
    ll_strvec spell = {0};
    ll_speller_find_similar(sp, atr_word, &spell);
    ll_strvec replacements = {0};
    size_t used_priority_pos = 0;
    for (size_t si = 0; si < spell.n; si++) {
        if (replacements.n >= 20) break;
        const char *suggestion = spell.items[si];
        ll_reading *srs = NULL;
        size_t sn = 0;
        ll_tagger_tag_word_en(&lang->tagger, suggestion, &srs, &sn);
        int matches_desired = reading_list_matches(desired_re, srs, sn);
        if (strcmp(suggestion, atr_word) != 0 && matches_desired) {
            char *sugg_lower = ll_utf8_tolower(suggestion);
            int already = strvec_contains_str(&replacements, suggestion) ||
                          (sugg_lower && strvec_contains_str(&replacements, sugg_lower));
            free(sugg_lower);
            if (!already && (!diacritics_mode || equal_ignore_case_diacritics(suggestion, atr_word))) {
                if (!remove_re || !re_full(remove_re, suggestion)) {
                    char *rep = strdup(suggestion);
                    if (rep) {
                        if (is_word_all_upper) {
                            char *u = ll_utf8_toupper(rep);
                            free(rep);
                            rep = u;
                        }
                        if (is_word_cap) {
                            char *u = ll_utf8_upper_first(rep);
                            free(rep);
                            rep = u;
                        }
                        int is_prio = priority_re && reading_list_matches(priority_re, srs, sn);
                        if (is_prio) {
                            if (used_priority_pos <= replacements.n) {
                                if (replacements.n == replacements.cap) {
                                    size_t nc = replacements.cap ? replacements.cap * 2 : 8;
                                    char **ni = (char **)realloc(replacements.items, nc * sizeof(char *));
                                    if (ni) {
                                        replacements.items = ni;
                                        replacements.cap = nc;
                                    }
                                }
                                if (replacements.n < replacements.cap) {
                                    memmove(&replacements.items[used_priority_pos + 1],
                                            &replacements.items[used_priority_pos],
                                            (replacements.n - used_priority_pos) * sizeof(char *));
                                    replacements.items[used_priority_pos] = rep;
                                    replacements.n++;
                                } else {
                                    free(rep);
                                }
                            }
                            used_priority_pos++;
                        } else {
                            ll_strvec_push_owned(&replacements, rep);
                        }
                    }
                }
            }
        }
        ll_readings_free(srs, sn);
    }
    ll_strvec_free(&spell);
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
        free(atr_word);
        return 0;
    }
    if (replacements.n == 0 && suppress_match && !match_has_finished) {
        ll_strvec_free(&replacements);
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
                    char *rep = replace_all_str(s, "{suggestion}", s2);
                    if (rep) {
                        if (!strvec_contains_str(&definitive, rep)) ll_strvec_push_owned(&definitive, rep);
                        else free(rep);
                    }
                } else if (has_cap) {
                    char *cap = ll_utf8_upper_first(s2);
                    if (cap) {
                        if (!strvec_contains_str(&definitive, cap)) {
                            char *rep = replace_all_str(s, "{Suggestion}", cap);
                            if (rep) ll_strvec_push_owned(&definitive, rep);
                        }
                        free(cap);
                    }
                } else {
                    char *up = ll_utf8_toupper(s2);
                    if (up) {
                        if (!strvec_contains_str(&definitive, up)) {
                            char *rep = replace_all_str(s, "{SUGGESTION}", up);
                            if (rep) ll_strvec_push_owned(&definitive, rep);
                        }
                        free(up);
                    }
                }
            }
        } else {
            if (!strvec_contains_str(&definitive, s)) ll_strvec_push(&definitive, s);
        }
    }
    if (!replacements_used) {
        for (size_t i = 0; i < replacements.n; i++) {
            if (definitive.n >= 10) break;
            if (!strvec_contains_str(&definitive, replacements.items[i]))
                ll_strvec_push(&definitive, replacements.items[i]);
        }
    }
    if (text && rm->to >= rm->from) {
        size_t ol = rm->to - rm->from;
        char *orig_err = lt_text_copy(text + rm->from, ol, 0);
        if (orig_err) {
            for (size_t i = 0; i < definitive.n; i++) {
                if (strcmp(definitive.items[i], orig_err) == 0) {
                    free(definitive.items[i]);
                    for (size_t k = i + 1; k < definitive.n; k++) definitive.items[k - 1] = definitive.items[k];
                    definitive.n--;
                    break;
                }
            }
            free(orig_err);
        }
    }
    {
        size_t w = 0;
        for (size_t i = 0; i < definitive.n; i++) {
            int dup = 0;
            for (size_t k = 0; k < w; k++)
                if (strcmp(definitive.items[k], definitive.items[i]) == 0) { dup = 1; break; }
            if (dup) free(definitive.items[i]);
            else definitive.items[w++] = definitive.items[i];
        }
        definitive.n = w;
    }
    ll_strvec_free(&replacements);
    free(atr_word);
    rm_set_suggestions(rm, &definitive);
    return 1;
}

/* ------------------------------------------------------------------ */
/* SuppressMisspelledSuggestionsFilter                                */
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

static int filter_suppress_misspelled(ll_rule_match *rm, ll_language *lang, const ll_filter_args *a) {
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
            ll_tagger_tag_word_en(&lang->tagger, rep, &rs, &rn);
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
/* EnglishNumberInWordFilter                                          */
/* ------------------------------------------------------------------ */

static int filter_number_in_word(ll_rule_match *rm, ll_language *lang, const ll_filter_args *a) {
    const char *word = ll_filter_arg(a, "word");
    if (!word) return 0;
    size_t wl = strlen(word);
    char *zero_o = (char *)malloc(wl + 1);
    char *no_num = (char *)malloc(wl + 1);
    if (!zero_o || !no_num) { free(zero_o); free(no_num); return 0; }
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
    if (!ll_speller_is_misspelled(lang->speller, no_num))
        ll_strvec_push(&repl, no_num);
    if (repl.n == 0) ll_speller_find_similar(lang->speller, no_num, &repl);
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
/* MultitokenSpellerFilter                                            */
/* ------------------------------------------------------------------ */

static int is_punctuation_mark_str(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp;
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
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        if (ll_utf8_is_letter(cp)) return 0;
        p += n;
    }
    return 1;
}

static int filter_multitoken_speller(const ll_token *tokens, int n_tokens, const char *text,
                                     const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    int all_ignored = 1;
    for (int i = m->first_match; i <= m->last_match; i++) {
        if (i < 0 || i >= n_tokens) continue;
        if (!tokens[i].ignore_spelling) { all_ignored = 0; break; }
    }
    if (all_ignored) return 0;
    size_t len = rm->to > rm->from ? rm->to - rm->from : 0;
    char *underlined = lt_text_copy(text ? text + rm->from : "", len, 0);
    if (!underlined) return 0;
    int ulen = (int)ll_utf8_len(underlined);
    int letters = 0;
    for (const char *p = underlined; *p;) {
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        if (ll_utf8_is_letter(cp)) letters++;
        p += n;
    }
    if (ulen > 50 || letters < 2) { free(underlined); return 0; }
    int are_tokens_accepted = !filter_text_is_misspelled(lang, underlined);
    ll_strvec repl = {0};
    ll_multitoken_get_suggestions_ex(lang->multitoken, lang->speller, underlined,
                                     are_tokens_accepted, &repl);
    if (repl.n == 0) { free(underlined); return 0; }
    if (ulen > 4 && ll_is_all_uppercase(underlined)) {
        ll_strvec filtered = {0};
        for (size_t i = 0; i < repl.n; i++) {
            char *up = ll_utf8_toupper(repl.items[i]);
            if (!up) continue;
            if (!strvec_contains_str(&filtered, up) && strcmp(up, underlined) != 0)
                ll_strvec_push_owned(&filtered, up);
            else free(up);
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
                if (!strvec_contains_str(&filtered, use) && strcmp(use, underlined) != 0)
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
/* Dispatch                                                           */
/* ------------------------------------------------------------------ */

int ll_english_filter_is_supported(const char *cls) {
    if (!cls) return 0;
    return strcmp(cls, "org.languagetool.rules.DateRangeChecker") == 0 ||
           strcmp(cls, "org.languagetool.rules.en.AdverbFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.en.DateCheckFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.en.EnglishNumberInWordFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.en.EnglishSuppressMisspelledSuggestionsFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.en.FindSuggestionsFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.en.FutureDateFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.en.NewYearDateFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.en.OrdinalSuffixFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.en.YMDNewYearDateFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.patterns.ApostropheTypeFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.patterns.RegexAntiPatternFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.spelling.multitoken.MultitokenSpellerFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.UnderlineSpacesFilter") == 0;
}

int ll_english_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                                 const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    if (!rule || !rule->has_filter || !rule->filter_class || !*rule->filter_class) return 1;
    const char *cls = rule->filter_class;
    if (strcmp(cls, "org.languagetool.rules.patterns.RegexAntiPatternFilter") == 0) {
        return filter_regex_antipattern(tokens, (int)n_tokens, text, rule, rm);
    }
    if (!m) return 1;
    ll_filter_args a;
    if (ll_filter_args_parse(rule->filter_args, tokens, (int)n_tokens, m, &a) != 0) return 0;
    int keep = 1;
    if (strcmp(cls, "org.languagetool.rules.DateRangeChecker") == 0) {
        keep = filter_date_range(rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.en.AdverbFilter") == 0) {
        keep = filter_adverb(rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.en.DateCheckFilter") == 0) {
        keep = filter_date_check(tokens, (int)n_tokens, m, rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.en.EnglishNumberInWordFilter") == 0) {
        keep = filter_number_in_word(rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.en.EnglishSuppressMisspelledSuggestionsFilter") == 0) {
        keep = filter_suppress_misspelled(rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.en.FindSuggestionsFilter") == 0) {
        keep = filter_find_suggestions(tokens, (int)n_tokens, text, m, rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.en.FutureDateFilter") == 0) {
        keep = filter_future_date(&a);
    } else if (strcmp(cls, "org.languagetool.rules.en.NewYearDateFilter") == 0) {
        keep = new_year_apply(rm, ll_filter_arg(&a, "year"), ll_filter_arg(&a, "month"),
                              ll_filter_arg(&a, "day"));
    } else if (strcmp(cls, "org.languagetool.rules.en.OrdinalSuffixFilter") == 0) {
        keep = filter_ordinal_suffix(rm);
    } else if (strcmp(cls, "org.languagetool.rules.en.YMDNewYearDateFilter") == 0) {
        keep = filter_ymd_new_year(rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.patterns.ApostropheTypeFilter") == 0) {
        keep = filter_apostrophe_type(tokens, (int)n_tokens, m, rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.spelling.multitoken.MultitokenSpellerFilter") == 0) {
        keep = filter_multitoken_speller(tokens, (int)n_tokens, text, m, rm, lang);
    } else if (strcmp(cls, "org.languagetool.rules.UnderlineSpacesFilter") == 0) {
        keep = filter_underline_spaces(tokens, (int)n_tokens, text, rm, &a);
    }
    ll_filter_args_free(&a);
    return keep;
}
