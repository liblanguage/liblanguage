#include "core/internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (!data || size < 4 || size > (1u << 20)) return 0;
    char tmpl[] = "/tmp/ll-fuzz-pack-XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return 0;
    if (write(fd, data, size) != (ssize_t)size) {
        close(fd);
        unlink(tmpl);
        return 0;
    }
    close(fd);
    ll_arena arena;
    ll_arena_init(&arena);
    ll_regex_pool pool = {0};
    char err[256] = {0};
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &arena;
    ctx.regex_pool = &pool;
    ctx.err = err;
    ctx.errsz = sizeof(err);
    ll_grammar g;
    memset(&g, 0, sizeof(g));
    if (ll_pack_load_grammar(tmpl, &g, &ctx) == 0) ll_grammar_free(&g);
    ll_disambiguator d;
    memset(&d, 0, sizeof(d));
    if (ll_pack_load_disambiguator(tmpl, &d, &ctx) == 0) ll_disambiguator_free(&d);
    ll_regex_pool_free(&pool);
    ll_arena_free(&arena);
    unlink(tmpl);
    return 0;
}
