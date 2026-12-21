#include "liblanguage/liblanguage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static char *read_all(FILE *f, size_t *out_len) {
    size_t cap = 65536, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;
    size_t n;
    while ((n = fread(buf + len, 1, cap - len - 1, f)) > 0) {
        len += n;
        if (len + 1 >= cap) {
            cap *= 2;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) {
                free(buf);
                return NULL;
            }
            buf = nb;
        }
    }
    buf[len] = '\0';
    if (out_len) *out_len = len;
    return buf;
}

static void print_json_string(const char *s) {
    putchar('"');
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
            case '"': fputs("\\\"", stdout); break;
            case '\\': fputs("\\\\", stdout); break;
            case '\n': fputs("\\n", stdout); break;
            case '\r': fputs("\\r", stdout); break;
            case '\t': fputs("\\t", stdout); break;
            default:
                if (*p < 0x20) printf("\\u%04x", *p);
                else putchar(*p);
        }
    }
    putchar('"');
}

int main(int argc, char **argv) {
    int json = 0, include_all = 0, include_picky = 0, keep_overlaps = 0, include_filtered = 0, no_spelling = 0, sentence = 0;
    const char *rules_csv = NULL, *exclude_rules_csv = NULL;
    const char *categories_csv = NULL, *exclude_categories_csv = NULL;
    size_t max_suggestions = 0, max_text_bytes = 0;
    const char *data_dir = NULL;
    const char *lang_code = "es";
    const char *files[64];
    int n_files = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--json") == 0) json = 1;
        else if (strcmp(argv[i], "--all") == 0) include_all = 1;
        else if (strcmp(argv[i], "--picky") == 0) include_picky = 1;
        else if (strcmp(argv[i], "--level") == 0 && i + 1 < argc) {
            if (strcasecmp(argv[++i], "PICKY") == 0) include_picky = 1;
        }
        else if (strcmp(argv[i], "--keep-overlapping") == 0) keep_overlaps = 1;
        else if (strcmp(argv[i], "--filtered") == 0) include_filtered = 1;
        else if (strcmp(argv[i], "--rules") == 0 && i + 1 < argc) rules_csv = argv[++i];
        else if (strcmp(argv[i], "--exclude-rules") == 0 && i + 1 < argc) exclude_rules_csv = argv[++i];
        else if (strcmp(argv[i], "--categories") == 0 && i + 1 < argc) categories_csv = argv[++i];
        else if (strcmp(argv[i], "--exclude-categories") == 0 && i + 1 < argc) exclude_categories_csv = argv[++i];
        else if (strcmp(argv[i], "--max-suggestions") == 0 && i + 1 < argc) max_suggestions = (size_t)strtoul(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "--max-text-bytes") == 0 && i + 1 < argc) max_text_bytes = (size_t)strtoul(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "--no-spelling") == 0) no_spelling = 1;
        else if (strcmp(argv[i], "--sentence") == 0) sentence = 1;
        else if (strcmp(argv[i], "--data-dir") == 0 && i + 1 < argc) data_dir = argv[++i];
        else if (strcmp(argv[i], "--lang") == 0 && i + 1 < argc) lang_code = argv[++i];
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            fprintf(stderr, "usage: ll-check [--json] [--all] [--picky|--level PICKY] [--keep-overlapping] [--filtered] [--rules a,b] [--exclude-rules a,b] [--categories a,b] [--exclude-categories a,b] [--no-spelling] [--sentence] [--max-suggestions N] [--max-text-bytes N] [--lang CODE] [--data-dir DIR] [file...]\n");
            return 0;
        } else if (n_files < 64) files[n_files++] = argv[i];
    }
    ll_engine *engine = NULL;
    if (ll_engine_new(&engine) != 0) {
        fprintf(stderr, "ll-check: %s\n", ll_last_error());
        return 1;
    }
    if (ll_engine_load_language(engine, lang_code, data_dir) != 0) {
        fprintf(stderr, "ll-check: %s\n", ll_last_error());
        ll_engine_free(engine);
        return 1;
    }
    ll_check_options opts;
    ll_check_options_init(&opts);
    opts.include_disabled = include_all;
    opts.include_picky = include_picky;
    opts.keep_overlapping_matches = keep_overlaps;
    opts.include_filtered = include_filtered;
    opts.include_spelling = no_spelling ? 0 : 1;
    opts.max_suggestions = max_suggestions;
    opts.max_text_bytes = max_text_bytes;
    const char *rule_list[64], *exclude_rule_list[64], *category_list[64], *exclude_category_list[64];
    char *csv_copies[4] = {NULL, NULL, NULL, NULL};
    const char *csv_values[4] = {rules_csv, exclude_rules_csv, categories_csv, exclude_categories_csv};
    const char **csv_lists[4] = {rule_list, exclude_rule_list, category_list, exclude_category_list};
    size_t *csv_counts[4] = {&opts.rule_count, &opts.exclude_rule_count, &opts.category_count, &opts.exclude_category_count};
    for (int ci = 0; ci < 4; ci++) {
        if (!csv_values[ci]) continue;
        csv_copies[ci] = strdup(csv_values[ci]);
        char *save = NULL;
        for (char *tok = strtok_r(csv_copies[ci], ",", &save); tok && *csv_counts[ci] < 64; tok = strtok_r(NULL, ",", &save)) {
            while (*tok == ' ') tok++;
            csv_lists[ci][(*csv_counts[ci])++] = tok;
        }
    }
    opts.rules = opts.rule_count ? rule_list : NULL;
    opts.exclude_rules = opts.exclude_rule_count ? exclude_rule_list : NULL;
    opts.categories = opts.category_count ? category_list : NULL;
    opts.exclude_categories = opts.exclude_category_count ? exclude_category_list : NULL;
    int rc = 0;
    if (n_files == 0) {
        size_t len = 0;
        char *text = read_all(stdin, &len);
        if (!text) return 1;
        ll_result *res = NULL;
        if ((sentence ? ll_check_sentence : ll_check)(engine, lang_code, text, &opts, &res) != 0) {
            fprintf(stderr, "ll-check: %s\n", ll_last_error());
            free(text);
            rc = 1;
        } else {
            if (json) {
                printf("{\"language\":\"%s\",\"matches\":[", lang_code);
                for (size_t i = 0; i < ll_result_count(res); i++) {
                    const ll_match *m = ll_result_get(res, i);
                    if (i) putchar(',');
                    printf("{\"rule\":"); print_json_string(m->rule_id);
                    printf(",\"ruleName\":"); print_json_string(m->rule_name);
                    printf(",\"category\":"); print_json_string(m->category_id);
                    printf(",\"categoryName\":"); print_json_string(m->category_name ? m->category_name : "");
                    printf(",\"ruleUrl\":"); print_json_string(m->rule_url ? m->rule_url : "");
                    printf(",\"type\":"); print_json_string(m->type);
                    printf(",\"message\":"); print_json_string(m->message);
                    printf(",\"short\":"); print_json_string(m->short_message ? m->short_message : "");
                    printf(",\"from\":%zu,\"to\":%zu,\"line\":%zu,\"column\":%zu,\"text\":", m->from, m->to, m->line, m->column);
                    char *frag = strndup(text + m->from, m->to - m->from);
                    print_json_string(frag);
                    free(frag);
                    printf(",\"suggestions\":[");
                    for (size_t s = 0; s < m->suggestion_count; s++) {
                        if (s) putchar(',');
                        print_json_string(m->suggestions[s]);
                    }
                    printf("]}");
                }
                printf("]}\n");
            } else {
                if (ll_result_count(res) == 0) printf("Sin errores.\n");
                for (size_t i = 0; i < ll_result_count(res); i++) {
                    const ll_match *m = ll_result_get(res, i);
                    printf("<stdin>:%zu:%zu: %.*s [%s] (%s)\n", m->line, m->column,
                           (int)(m->to - m->from), text + m->from, m->rule_id, m->rule_name);
                    printf("    %s\n", m->message);
                    if (m->suggestion_count > 0) {
                        printf("    Sugerencias: ");
                        for (size_t s = 0; s < m->suggestion_count; s++) {
                            if (s) printf(" | ");
                            printf("%s", m->suggestions[s]);
                        }
                        printf("\n");
                    }
                }
            }
            ll_result_free(res);
            free(text);
        }
    } else {
        for (int fi = 0; fi < n_files; fi++) {
            FILE *f = fopen(files[fi], "rb");
            if (!f) {
                fprintf(stderr, "ll-check: cannot open %s\n", files[fi]);
                rc = 1;
                continue;
            }
            char *text = read_all(f, NULL);
            fclose(f);
            if (!text) continue;
            ll_result *res = NULL;
            if ((sentence ? ll_check_sentence : ll_check)(engine, lang_code, text, &opts, &res) != 0) {
                fprintf(stderr, "ll-check: %s\n", ll_last_error());
                rc = 1;
            } else {
                if (!json) {
                    if (ll_result_count(res) == 0) printf("%s: Sin errores.\n", files[fi]);
                    for (size_t i = 0; i < ll_result_count(res); i++) {
                        const ll_match *m = ll_result_get(res, i);
                        printf("%s:%zu:%zu: %.*s [%s] (%s)\n", files[fi], m->line, m->column,
                               (int)(m->to - m->from), text + m->from, m->rule_id, m->rule_name);
                        printf("    %s\n", m->message);
                        if (m->suggestion_count > 0) {
                            printf("    Sugerencias: ");
                            for (size_t s = 0; s < m->suggestion_count; s++) {
                                if (s) printf(" | ");
                                printf("%s", m->suggestions[s]);
                            }
                            printf("\n");
                        }
                    }
                }
                ll_result_free(res);
            }
            free(text);
        }
    }
    for (int ci = 0; ci < 4; ci++) free(csv_copies[ci]);
    ll_engine_free(engine);
    return rc;
}
