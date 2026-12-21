#include "core/internal.h"

#include <stdlib.h>
#include <string.h>

int ll_grammar_load(ll_grammar *g, ll_parse_ctx *ctx, const char *grammar_path,
                    const char *entities_path) {
    (void)grammar_path;
    (void)entities_path;
    if (g) memset(g, 0, sizeof(*g));
    ll_set_error(ctx ? ctx->err : NULL, ctx ? ctx->errsz : 0,
                 "XML grammar loading not compiled in (build with LL_USE_XML=ON)");
    return -1;
}

int ll_grammar_load_extra(ll_grammar *g, ll_parse_ctx *ctx, const char *grammar_path,
                          const char *entities_path) {
    (void)g;
    (void)grammar_path;
    (void)entities_path;
    ll_set_error(ctx ? ctx->err : NULL, ctx ? ctx->errsz : 0,
                 "XML grammar loading not compiled in (build with LL_USE_XML=ON)");
    return -1;
}

void ll_grammar_free(ll_grammar *g) {
    if (!g) return;
    free(g->rules);
    memset(g, 0, sizeof(*g));
}

ll_rule *ll_grammar_find_rule(ll_grammar *g, const char *full_id) {
    for (size_t i = 0; g && full_id && i < g->n_rules; i++) {
        if (g->rules[i].full_id && strcmp(g->rules[i].full_id, full_id) == 0)
            return &g->rules[i];
    }
    return NULL;
}
