#include "core/internal.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Italian localization of LanguageTool's AbstractDateCheckFilter. */

static int it_date_is_leap(int y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static int it_date_days_in_month(int y, int m0) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m0 < 0 || m0 > 11) return 0;
    if (m0 == 1 && it_date_is_leap(y)) return 29;
    return days[m0];
}

static int it_date_valid(int day, int month0, int year) {
    if (month0 < 0 || month0 > 11) return 0;
    if (year < 1 || year > 9999) return 0;
    if (day < 1) return 0;
    return day <= it_date_days_in_month(year, month0);
}

/* 1 = Sunday, 2 = Monday, ..., 7 = Saturday (Java Calendar.DAY_OF_WEEK). */
static int it_date_day_of_week(int year, int month1, int day) {
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int y = year;
    if (month1 < 3) y -= 1;
    int w = (y + y / 4 - y / 100 + y / 400 + t[month1 - 1] + day) % 7;
    if (w < 0) w += 7;
    return w + 1;
}

static int it_real_current_year(void) {
    time_t now = time(NULL);
    struct tm tmv;
    if (localtime_r(&now, &tmv)) return tmv.tm_year + 1900;
    return 1970;
}

static int it_date_year_default(void) {
    if (ll_get_test_mode()) return 2014; /* LanguageTool PatternRuleTest hack */
    return it_real_current_year();
}

static const char *it_weekday_name(int dow) {
    switch (dow) {
        case 1: return "domenica";
        case 2: return "lunedì";
        case 3: return "martedì";
        case 4: return "mercoledì";
        case 5: return "giovedì";
        case 6: return "venerdì";
        case 7: return "sabato";
        default: return "";
    }
}

static int it_weekday_from_str(const char *s) {
    if (!s) return 0;
    char *lo = ll_utf8_tolower(s);
    if (!lo) return 0;
    int dow = 0;
    if (strncmp(lo, "do", 2) == 0 || strcmp(lo, "domenica") == 0) dow = 1;
    else if (strncmp(lo, "lu", 2) == 0 || strcmp(lo, "lunedì") == 0) dow = 2;
    else if (strncmp(lo, "ma", 2) == 0 || strcmp(lo, "martedì") == 0) dow = 3;
    else if (strncmp(lo, "me", 2) == 0 || strcmp(lo, "mercoledì") == 0) dow = 4;
    else if (strncmp(lo, "gi", 2) == 0 || strcmp(lo, "giovedì") == 0) dow = 5;
    else if (strncmp(lo, "ve", 2) == 0 || strcmp(lo, "venerdì") == 0) dow = 6;
    else if (strncmp(lo, "sa", 2) == 0 || strcmp(lo, "sabato") == 0) dow = 7;
    free(lo);
    return dow;
}

static int it_month_from_str(const char *s) {
    if (!s) return 0;
    char *lo = ll_utf8_tolower(s);
    if (!lo) return 0;
    int m = 0;
    if (strncmp(lo, "gen", 3) == 0) m = 1;
    else if (strncmp(lo, "feb", 3) == 0) m = 2;
    else if (strncmp(lo, "mar", 3) == 0) m = 3;
    else if (strncmp(lo, "apr", 3) == 0) m = 4;
    else if (strncmp(lo, "mag", 3) == 0) m = 5;
    else if (strncmp(lo, "giu", 3) == 0) m = 6;
    else if (strncmp(lo, "lug", 3) == 0) m = 7;
    else if (strncmp(lo, "ago", 3) == 0) m = 8;
    else if (strncmp(lo, "set", 3) == 0) m = 9;
    else if (strncmp(lo, "ott", 3) == 0) m = 10;
    else if (strncmp(lo, "nov", 3) == 0) m = 11;
    else if (strncmp(lo, "dic", 3) == 0) m = 12;
    free(lo);
    return m;
}

static int it_all_digits(const char *s) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p; p++)
        if (*p < '0' || *p > '9') return 0;
    return 1;
}

static char *it_strip_soft_hyphen(const char *s) {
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

static char *it_replace_all(const char *s, const char *from, const char *to) {
    if (!s) return strdup("");
    size_t fl = strlen(from), tl = strlen(to);
    if (fl == 0) return strdup(s);
    size_t cap = strlen(s) + 32, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    for (const char *p = s; *p;) {
        const char *hit = strstr(p, from);
        if (!hit) {
            size_t rest = strlen(p);
            if (len + rest + 1 > cap) {
                cap = len + rest + 1;
                char *nb = (char *)realloc(out, cap);
                if (!nb) { free(out); return NULL; }
                out = nb;
            }
            memcpy(out + len, p, rest + 1);
            len += rest;
            break;
        }
        size_t chunk = (size_t)(hit - p);
        if (len + chunk + tl + 1 > cap) {
            while (len + chunk + tl + 1 > cap) cap *= 2;
            char *nb = (char *)realloc(out, cap);
            if (!nb) { free(out); return NULL; }
            out = nb;
        }
        memcpy(out + len, p, chunk);
        len += chunk;
        memcpy(out + len, to, tl);
        len += tl;
        out[len] = '\0';
        p = hit + fl;
    }
    out[len] = '\0';
    return out;
}

int ll_italian_date_check_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                                 const ll_raw_match *m, ll_rule_match *rm) {
    (void)rule;
    ll_filter_args a;
    if (ll_filter_args_parse(rule ? rule->filter_args : NULL, tokens, (int)n_tokens, m, &a) != 0)
        return 0;
    /* Italian rules pass resolved token texts as arguments (e.g. weekDay:\1
     * is already replaced by "Lunedì" by ll_filter_args_parse). */
    const char *weekday_arg = ll_filter_arg(&a, "weekDay");
    const char *day_arg = ll_filter_arg(&a, "day");
    const char *month_arg = ll_filter_arg(&a, "month");
    const char *year_arg = ll_filter_arg(&a, "year");
    int keep = 0;
    if (weekday_arg && day_arg && month_arg) {
        char *dow_str = it_strip_soft_hyphen(weekday_arg);
        int claimed_dow = it_weekday_from_str(dow_str);
        free(dow_str);
        int day = 0;
        if (day_arg[0] >= '0' && day_arg[0] <= '9') day = atoi(day_arg);
        int month1 = it_all_digits(month_arg) ? atoi(month_arg) : it_month_from_str(month_arg);
        int year = 0;
        int year_ok = 1;
        if (year_arg) {
            if (!it_all_digits(year_arg)) year_ok = 0;
            else year = atoi(year_arg);
        } else {
            year = it_date_year_default();
        }
        int month0 = month1 - 1;
        if (claimed_dow > 0 && year_ok && it_date_valid(day, month0, year)) {
            int actual_dow = it_date_day_of_week(year, month1, day);
            if (actual_dow != claimed_dow) {
                char *msg = rm->message ? strdup(rm->message) : strdup("");
                if (msg) {
                    char *t = it_replace_all(msg, "{realDay}", it_weekday_name(actual_dow));
                    free(msg);
                    msg = t;
                    if (msg) {
                        t = it_replace_all(msg, "{day}", it_weekday_name(claimed_dow));
                        free(msg);
                        msg = t;
                    }
                    if (msg) {
                        char year_buf[32];
                        snprintf(year_buf, sizeof(year_buf), "%d", it_real_current_year());
                        t = it_replace_all(msg, "{currentYear}", year_buf);
                        free(msg);
                        msg = t;
                    }
                    if (msg) {
                        free(rm->message);
                        rm->message = msg;
                    }
                }
                keep = 1;
            }
        }
    }
    (void)m;
    ll_filter_args_free(&a);
    return keep;
}
