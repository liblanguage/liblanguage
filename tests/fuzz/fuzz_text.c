#include "liblanguage/liblanguage.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ll_engine *g_engine = NULL;
static const char *g_lang = "gl";

int LLVMFuzzerInitialize(int *argc, char ***argv) {
    (void)argc;
    (void)argv;
    const char *lang = getenv("LL_FUZZ_LANG");
    if (lang && *lang) g_lang = lang;
    const char *direct = getenv("LL_FUZZ_DATA_DIR");
    const char *root = getenv("LL_FUZZ_DATA");
    if (!root || !*root) root = "data";
    char dir[1024];
    const char *use_dir = direct && *direct ? direct : dir;
    if (!direct || !*direct) snprintf(dir, sizeof(dir), "%s/%s", root, g_lang);
    if (ll_engine_new(&g_engine) != LL_OK) return 0;
    if (ll_engine_load_language(g_engine, g_lang, use_dir) != LL_OK) {
        ll_engine_free(g_engine);
        g_engine = NULL;
    }
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (!g_engine || !data || size > (16u << 10)) return 0;
    char *text = (char *)malloc(size + 1);
    if (!text) return 0;
    for (size_t i = 0; i < size; i++) text[i] = data[i] ? (char)data[i] : ' ';
    text[size] = '\0';
    ll_result *res = NULL;
    if (ll_check(g_engine, g_lang, text, NULL, &res) == LL_OK) ll_result_free(res);
    ll_analysis *an = NULL;
    if (ll_analyze(g_engine, g_lang, text, &an) == LL_OK) ll_analysis_free(an);
    free(text);
    return 0;
}
