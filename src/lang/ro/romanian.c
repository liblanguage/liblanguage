#include "core/internal.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

static char *path_join(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

/* RomanianWordTokenizer: StringTokenizer with a custom delimiter set, followed
 * by WordTokenizer.joinEMailsAndUrls. Delimiter characters are returned as
 * individual tokens (whitespace is omitted from the raw token stream, offsets
 * carry the gaps). */
static const uint32_t ro_delims[] = {
    9, 10, 13, 32, 33, 34, 37, 39, 40, 41, 44, 45, 46, 47, 58, 59, 60, 61, 62, 63, 91, 92, 93, 123, 124, 125, 160, 171, 176, 187, 4447, 4448, 5760, 8192, 8193, 8194, 8195, 8196, 8197, 8198, 8199, 8200, 8201, 8202, 8203, 8204, 8205, 8206, 8207, 8216, 8217, 8220, 8221, 8222, 8230, 8232, 8233, 8234, 8235, 8236, 8237, 8238, 8239, 8287, 8288, 8289, 8290, 8291, 8298, 8299, 8300, 8301, 8302, 8303, 12288, 12644, 65279, 65440, 65529, 65530, 65531
};

static int is_ro_delim(uint32_t cp) {
    size_t lo = 0, hi = sizeof(ro_delims) / sizeof(ro_delims[0]);
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (ro_delims[mid] == cp) return 1;
        if (ro_delims[mid] < cp) lo = mid + 1;
        else hi = mid;
    }
    return 0;
}

int ll_romanian_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out) {
    (void)lang;
    memset(out, 0, sizeof(*out));
    size_t len = strlen(text);
    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t sz = ll_utf8_decode(text + i, &cp);
        if (sz == 0) break;
        if (is_ro_delim(cp)) {
            if (!ll_utf8_is_space(cp))
                ll_raw_push_n(out, text + i, sz, i, i + sz);
            i += sz;
            continue;
        }
        size_t start = i;
        while (i < len) {
            uint32_t c = 0;
            size_t cs = ll_utf8_decode(text + i, &c);
            if (cs == 0 || is_ro_delim(c)) break;
            i += cs;
        }
        ll_raw_push_n(out, text + start, i - start, start, i);
    }
    ll_join_emails_and_urls(out);
    return 0;
}

static int ro_filter_is_supported(const char *cls) {
    (void)cls;
    return 0;
}

static int ro_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                                const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    (void)rule; (void)tokens; (void)n_tokens; (void)text; (void)m; (void)rm; (void)lang;
    return 1;
}

static int ro_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    (void)lang; (void)data_dir; (void)err; (void)errsz;
    return 0;
}

static void ro_filters_free_language(ll_language *lang) { (void)lang; }

static const ll_language_ops romanian_ops = {
    .tokenize = ll_romanian_tokenize,
    .filter_is_supported = ro_filter_is_supported,
    .apply_filter = ro_rule_apply_filter,
    .load_filters = ro_filters_load_language,
    .free_filters = ro_filters_free_language,
};

int ll_romanian_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    memset(lang, 0, sizeof(*lang));
    ll_arena_init(&lang->arena);
    lang->ops = &romanian_ops;
    if (!data_dir || !*data_dir) data_dir = LL_DEFAULT_DATA_ROOT "/ro";
    lang->data_dir = strdup(data_dir);
    lang->code = strdup("ro");
    if (!lang->data_dir || !lang->code) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &lang->arena;
    ctx.regex_pool = &lang->regex_pool;
    ctx.err = err;
    ctx.errsz = errsz;

    char *p_dict = path_join(data_dir, "romanian.dict");
    char *p_info = path_join(data_dir, "romanian.info");
    char *p_added = path_join(data_dir, "added.txt");
    char *p_added_c = path_join(data_dir, "added_custom.txt");
    char *p_removed = path_join(data_dir, "removed.txt");
    char *p_removed_c = path_join(data_dir, "removed_custom.txt");
    char *p_synth = path_join(data_dir, "romanian_synth.dict");
    char *p_synth_info = path_join(data_dir, "romanian_synth.info");
    char *p_tags = path_join(data_dir, "romanian_tags.txt");
    char *p_grammar = path_join(data_dir, "grammar.xml");
    char *p_grammar_pack = path_join(data_dir, "grammar.pack");
    char *p_disambig = path_join(data_dir, "disambiguation.xml");
    char *p_disambig_pack = path_join(data_dir, "disambiguation.pack");
    char *p_segment = path_join(data_dir, "segment.srx");
    char *p_spell_dict = path_join(data_dir, "hunspell/ro_RO.dict");
    char *p_spell_info = path_join(data_dir, "hunspell/ro_RO.info");
    char *p_spell_global = path_join(data_dir, "spelling_global.txt");
    int rc = -1;
    if (ll_tagger_init(&lang->tagger, p_dict, p_info, p_added, p_added_c, p_removed, p_removed_c,
                       err, errsz) != 0)
        goto cleanup;
    lang->tagger.tag_lowercase_with_uppercase = 1; /* BaseTagger default */
    if (ll_synth_dict_load(p_synth, p_synth_info, p_tags, &lang->synth, err, errsz) != 0) goto cleanup;
    {
        char *pa = path_join(data_dir, "added.txt");
        char *pr = path_join(data_dir, "removed.txt");
        char *pd = path_join(data_dir, "do-not-synthesize.txt");
        ll_synth_load_manual(&lang->synth, pa, pr, pd);
        free(pa); free(pr); free(pd);
    }
    if (ll_pack_exists(p_grammar_pack)) {
        if (ll_pack_load_grammar(p_grammar_pack, &lang->grammar, &ctx) != 0) goto cleanup;
    } else if (ll_grammar_load(&lang->grammar, &ctx, p_grammar, NULL) != 0) {
        goto cleanup;
    }
    if (ll_pack_exists(p_disambig_pack)) {
        if (ll_disambiguator_load_pack(&lang->disambig, &ctx, p_disambig_pack, NULL,
                                       NULL, 0, 0) != 0)
            goto cleanup;
    } else if (ll_disambiguator_load(&lang->disambig, &ctx, p_disambig, NULL, NULL, NULL,
                                     NULL, 0, 0) != 0) {
        goto cleanup;
    }
    lang->speller = ll_speller_new(p_spell_dict, p_spell_info, err, errsz);
    if (!lang->speller) goto cleanup;
    {
        static const ll_spelling_hooks ro_spelling_hooks = {0};
        if (ll_spelling_init(lang, &ro_spelling_hooks, "MORFOLOGIK_RULE_RO_RO",
                             "MORFOLOGIK_RULE_RO_RO",
                             "S-a găsit o posibilă greșeală de ortografie",
                             "Greșeală de ortografie", err, errsz) != 0)
            goto cleanup;
        char *p = path_join(data_dir, "hunspell/spelling.txt");
        if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); goto cleanup; } free(p); }
        if (ll_spelling_add_plain_file(lang, p_spell_global, err, errsz) != 0) goto cleanup;
        p = path_join(data_dir, "hunspell/ignore.txt");
        if (p) { if (ll_spelling_add_ignore_file(lang, p, err, errsz) != 0) { free(p); goto cleanup; } free(p); }
    }
    lang->srx = ll_srx_load(p_segment, "ro_two", err, errsz);
    if (!lang->srx) goto cleanup;
    lang->loaded = 1;
    rc = 0;
cleanup:
    free(p_dict);
    free(p_info);
    free(p_added);
    free(p_added_c);
    free(p_removed);
    free(p_removed_c);
    free(p_synth);
    free(p_synth_info);
    free(p_tags);
    free(p_grammar);
    free(p_grammar_pack);
    free(p_disambig);
    free(p_disambig_pack);
    free(p_segment);
    free(p_spell_dict);
    free(p_spell_info);
    free(p_spell_global);
    return rc;
}
