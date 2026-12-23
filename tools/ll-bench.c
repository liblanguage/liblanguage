#include "liblanguage/liblanguage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(__linux__) || defined(__APPLE__)
#include <sys/resource.h>
#endif

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static char *read_all(FILE *f) {
    size_t cap = 4096, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;
    size_t n;
    while ((n = fread(buf + len, 1, cap - len - 1, f)) > 0) {
        len += n;
        if (len + 1 >= cap) {
            cap *= 2;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
    }
    buf[len] = '\0';
    return buf;
}

static const char *default_text(const char *lang) {
    if (strcmp(lang, "en") == 0)
        return "This is a longer paragraph with several common grammatical mistakes and spelling errors. "
               "The quick brown fox jumps over the lazy dog, but the dog don't care.";
    if (strcmp(lang, "fr") == 0)
        return "Les participants qui sont venu à la réunion était très content des résultat, "
               "et ils ont décidé de continuer le projet malgres les difficultés.";
    if (strcmp(lang, "ro") == 0)
        return "Participanții care au venit la ședință au fost mulțumiți , dar proectul continuă.";
    if (strcmp(lang, "gl") == 0)
        return "Os can está no prado e os nenos xogaban contentos.";
    if (strcmp(lang, "it") == 0)
        return "Lunedì 7 ottobre 2014";
    if (strcmp(lang, "da") == 0)
        return "Nu har hunden hunden aldrig gået så meget.";
    if (strcmp(lang, "sk") == 0)
        return "Toto je (\"test\").";
    if (strcmp(lang, "ast") == 0)
        return "¿Tas avecáu con los correutores gramaticales?";
    if (strcmp(lang, "br") == 0)
        return "Pe implijit an frazenn-mañ gant meur a fazioù yezhadurel enni.";
    if (strncmp(lang, "pt", 2) == 0)
        return "Isto é uma características sua, e os os textos tem erros de ortografía.";
    if (strncmp(lang, "de", 2) == 0)
        return "Eine Gebäude in der Innenstadt wurde verkauft, und die Bäume ist noch grün.";
    if (strncmp(lang, "ca", 2) == 0)
        return "Aquest texts té algunes errades, i i les persones membres no volien coneixer-les.";
    return "La semana pasada no vino nadie a la reunión, pero los participantes que asistieron "
           "estaban muy contentos con los resultados obtenidos y decidieron continuar con el proyecto.";
}

int main(int argc, char **argv) {
#ifdef _WIN32
    ll_win32_init_program(&argc, &argv);
#endif
    const char *lang = "es";
    const char *data_dir = NULL;
    const char *text_arg = NULL;
    const char *text_file = NULL;
    int iterations = 5;
    int json = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--lang") == 0 && i + 1 < argc) lang = argv[++i];
        else if (strcmp(argv[i], "--data-dir") == 0 && i + 1 < argc) data_dir = argv[++i];
        else if (strcmp(argv[i], "--iterations") == 0 && i + 1 < argc) iterations = atoi(argv[++i]);
        else if (strcmp(argv[i], "--text") == 0 && i + 1 < argc) text_arg = argv[++i];
        else if (strcmp(argv[i], "--text-file") == 0 && i + 1 < argc) text_file = argv[++i];
        else if (strcmp(argv[i], "--json") == 0) json = 1;
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            fprintf(stderr, "usage: ll-bench [--lang CODE] [--data-dir DIR] [--iterations N] [--text STRING] [--text-file FILE] [--json]\n");
            return 0;
        } else {
            fprintf(stderr, "ll-bench: unknown argument: %s\n", argv[i]);
            return 1;
        }
    }
    if (iterations < 1) iterations = 1;
    char *text = NULL;
    if (text_file) {
        FILE *f = fopen(text_file, "rb");
        if (!f) { fprintf(stderr, "ll-bench: cannot open %s\n", text_file); return 1; }
        text = read_all(f);
        fclose(f);
    } else {
        text = strdup(text_arg ? text_arg : default_text(lang));
    }
    if (!text) { fprintf(stderr, "ll-bench: out of memory\n"); return 1; }

    double t0 = now_ms();
    ll_engine *engine = NULL;
    int rc = ll_engine_new(&engine);
    if (rc == LL_OK) rc = ll_engine_load_language(engine, lang, data_dir);
    double load_ms = now_ms() - t0;
    if (rc != LL_OK) {
        fprintf(stderr, "ll-bench: load failed: %s (%s)\n", ll_last_error(), ll_status_name(rc));
        ll_engine_free(engine);
        free(text);
        return 1;
    }

    ll_result *res = NULL;
    if (ll_check(engine, lang, text, NULL, &res) != LL_OK) {
        fprintf(stderr, "ll-bench: check failed: %s\n", ll_last_error());
        ll_engine_free(engine);
        free(text);
        return 1;
    }
    size_t matches = ll_result_count(res);
    ll_result_free(res);
    res = NULL;

    double total = 0.0, best = 1e30;
    for (int i = 0; i < iterations; i++) {
        double s = now_ms();
        if (ll_check(engine, lang, text, NULL, &res) != LL_OK) {
            fprintf(stderr, "ll-bench: check failed: %s\n", ll_last_error());
            ll_engine_free(engine);
            free(text);
            return 1;
        }
        double d = now_ms() - s;
        total += d;
        if (d < best) best = d;
        ll_result_free(res);
        res = NULL;
    }
    double avg = total / iterations;

    double analyze_total = 0.0;
    for (int i = 0; i < iterations; i++) {
        ll_analysis *an = NULL;
        double s = now_ms();
        if (ll_analyze(engine, lang, text, &an) == LL_OK) {
            analyze_total += now_ms() - s;
            ll_analysis_free(an);
        }
    }
    double analyze_avg = analyze_total / iterations;

    long rss_kb = 0;
#if defined(__linux__) || defined(__APPLE__)
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) rss_kb = ru.ru_maxrss;
#endif
    if (json) {
        printf("{\"language\":\"%s\",\"text_bytes\":%zu,\"iterations\":%d,\"matches\":%zu,"
               "\"load_ms\":%.3f,\"check_avg_ms\":%.3f,\"check_min_ms\":%.3f,"
               "\"analyze_avg_ms\":%.3f,\"rss_kb\":%ld}\n",
               lang, strlen(text), iterations, matches, load_ms, avg, best, analyze_avg, rss_kb);
    } else {
        printf("language: %s\ntext_bytes: %zu\niterations: %d\nmatches: %zu\n",
               lang, strlen(text), iterations, matches);
        printf("load_ms: %.3f\ncheck_avg_ms: %.3f\ncheck_min_ms: %.3f\nanalyze_avg_ms: %.3f\nrss_kb: %ld\n",
               load_ms, avg, best, analyze_avg, rss_kb);
    }
    ll_engine_free(engine);
    free(text);
    return 0;
}
