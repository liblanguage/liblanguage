#include "core/internal.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Breton localization of LanguageTool's AbstractDateCheckFilter. */

typedef struct {
    const char *name;
    int value;
} br_name;

static int br_lookup(const br_name *names, size_t n, const char *s) {
    for (size_t i = 0; i < n; i++)
        if (strcmp(names[i].name, s) == 0) return names[i].value;
    return 0;
}
#define BR_LOOKUP(table, s) br_lookup(table, sizeof(table) / sizeof(table[0]), s)

static int br_day_of_month(const char *s) {
    /* Mutations (t->d, p->b) and the ordinal suffix -vet are removed first. */
    static const br_name days[] = {
        {"c’hentañ", 1}, {"unan", 1}, {"daou", 2}, {"eil", 2}, {"dri", 3}, {"drede", 3},
        {"deir", 3}, {"bevar", 4}, {"bemp", 5}, {"bem", 5}, {"c’hwerc’h", 6}, {"seizh", 7},
        {"eizh", 8}, {"nav", 9}, {"na", 9}, {"dek", 10}, {"unnek", 11}, {"daouzek", 12},
        {"drizek", 13}, {"bevarzek", 14}, {"bemzek", 15}, {"c’hwezek", 16}, {"seitek", 17},
        {"driwec’h", 18}, {"naontek", 19}, {"ugent", 20}, {"dregont", 30},
    };
    if (*s >= '0' && *s <= '9') return atoi(s);
    char *day = ll_utf8_tolower(s);
    if (!day) return 0;
    size_t len = strlen(day);
    if (day[0] == 't') day[0] = 'd';
    if (day[0] == 'p') day[0] = 'b';
    if (len >= 3 && strcmp(day + len - 3, "vet") == 0) day[len - 3] = '\0';
    int value = BR_LOOKUP(days, day);
    free(day);
    return value;
}

static int br_month(const char *s) {
    static const br_name months[] = {
        {"genver", 1}, {"c’hwevrer", 2}, {"meurzh", 3}, {"ebrel", 4}, {"mae", 5},
        {"mezheven", 6}, {"even", 6}, {"gouere", 7}, {"gouhere", 7}, {"eost", 8},
        {"gwengolo", 9}, {"here", 10}, {"du", 11}, {"kerzu", 12},
    };
    if (*s >= '0' && *s <= '9') return atoi(s);
    char *mon = ll_utf8_tolower(s);
    int value = mon ? BR_LOOKUP(months, mon) : 0;
    free(mon);
    return value;
}

/* 1 = Sunday ... 7 = Saturday (Java Calendar.DAY_OF_WEEK), 0 = unknown. */
static int br_weekday(const char *s) {
    static const br_name suffixes[] = {
        {"sul", 1}, {"lun", 2}, {"meurzh", 3}, {"merc’her", 4}, {"gwener", 6}, {"sadorn", 7},
    };
    char *day = ll_utf8_tolower(s);
    if (!day) return 0;
    int value = 0;
    size_t len = strlen(day);
    for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]) && !value; i++) {
        size_t sl = strlen(suffixes[i].name);
        if (len >= sl && strcmp(day + len - sl, suffixes[i].name) == 0) value = suffixes[i].value;
    }
    if (strcmp(day, "yaou") == 0 || strcmp(day, "diriaou") == 0) value = 5;
    free(day);
    return value;
}

static int br_current_year(void) {
    if (ll_get_test_mode()) return 2014; /* LanguageTool PatternRuleTest hack */
    time_t now = time(NULL);
    struct tm tmv;
    return localtime_r(&now, &tmv) ? tmv.tm_year + 1900 : 1970;
}

static int br_date_weekday(int year, int month, int day) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (year < 1 || year > 9999 || month < 1 || month > 12 || day < 1) return 0;
    int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (day > days[month - 1] + (month == 2 && leap)) return 0;
    int y = month < 3 ? year - 1 : year;
    return (y + y / 4 - y / 100 + y / 400 + t[month - 1] + day) % 7 + 1;
}

int ll_breton_date_check_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                                const ll_raw_match *m, ll_rule_match *rm) {
    static const char *const names[] = {"",         "Sul",  "Lun",    "Meurzh",
                                        "Merc’her", "Yaou", "Gwener", "Sadorn"};
    ll_filter_args a;
    if (ll_filter_args_parse(rule ? rule->filter_args : NULL, tokens, (int)n_tokens, m, &a) != 0)
        return 0;
    const char *weekday = ll_filter_arg(&a, "weekDay");
    const char *day = ll_filter_arg(&a, "day");
    const char *month = ll_filter_arg(&a, "month");
    const char *year = ll_filter_arg(&a, "year");
    int claimed = 0, actual = 0;
    if (weekday && day && month) {
        claimed = br_weekday(weekday);
        actual = br_date_weekday(year ? atoi(year) : br_current_year(), br_month(month),
                                 br_day_of_month(day));
    }
    ll_filter_args_free(&a);
    if (!claimed || !actual || claimed == actual) return 0;

    static const char key[] = "{realDay}";
    char *hit;
    while (rm->message && (hit = strstr(rm->message, key)) != NULL) {
        size_t size = strlen(rm->message) + strlen(names[actual]) + 1;
        char *msg = (char *)malloc(size);
        if (!msg) break;
        snprintf(msg, size, "%.*s%s%s", (int)(hit - rm->message), rm->message, names[actual],
                 hit + sizeof(key) - 1);
        free(rm->message);
        rm->message = msg;
    }
    return 1;
}
