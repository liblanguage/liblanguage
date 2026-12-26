#include "liblanguage/liblanguage.h"
#include "core/filter_util.h"
#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <threads.h>

static _Thread_local char ll_errbuf[1024];

const char *ll_last_error(void) { return ll_errbuf[0] ? ll_errbuf : NULL; }
const char *ll_version(void) { return LL_VERSION_STRING; }
uint32_t ll_abi_version(void) { return LL_ABI_VERSION; }

const char *ll_status_name(int status) {
    switch (status) {
        case LL_OK: return "ok";
        case LL_ERROR_INVALID_ARGUMENT: return "invalid argument";
        case LL_ERROR_OUT_OF_MEMORY: return "out of memory";
        case LL_ERROR_UNSUPPORTED_LANGUAGE: return "unsupported language";
        case LL_ERROR_LANGUAGE_NOT_LOADED: return "language not loaded";
        case LL_ERROR_LOAD_FAILED: return "load failed";
        case LL_ERROR_CHECK_FAILED: return "check failed";
        case LL_ERROR_CANCELLED: return "cancelled";
        case LL_ERROR_TEXT_TOO_LARGE: return "text too large";
        case LL_ERROR_NOT_SUPPORTED: return "not supported";
        case LL_ERROR_ABI_MISMATCH: return "ABI mismatch";
        case LL_ERROR_NOT_FOUND: return "not found";
        case LL_ERROR_IO: return "I/O error";
        default: return "unknown status";
    }
}

static void clear_last_error(void) { ll_errbuf[0] = '\0'; }

static void set_last_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ll_errbuf, sizeof(ll_errbuf), fmt, ap);
    va_end(ap);
}

static void set_not_loaded(const ll_language *lang, const char *code) {
    set_last_error(lang ? "only the speller of %s is loaded" : "language not loaded: %s", code);
}

static int validate_struct(const void *p, size_t struct_size, uint32_t abi, size_t need,
                           const char *what) {
    if (!p) {
        set_last_error("%s: NULL pointer", what);
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (abi != LL_ABI_VERSION) {
        set_last_error("%s: unsupported ABI version %u (expected %u)", what, abi, LL_ABI_VERSION);
        return LL_ERROR_ABI_MISMATCH;
    }
    if (struct_size < need) {
        set_last_error("%s: struct_size %zu is smaller than %zu", what, struct_size, need);
        return LL_ERROR_INVALID_ARGUMENT;
    }
    return LL_OK;
}

/* What a language has besides its words. */
static void language_free_rules(ll_language *lang) {
    ll_rule_index_free(lang);
    if (lang->ops && lang->ops->free_chunker) lang->ops->free_chunker(lang);
    ll_grammar_free(&lang->grammar);
    for (size_t i = 0; i < lang->n_native_rules; i++) {
        if (lang->native_rules[i].free_data && lang->native_rules[i].data)
            lang->native_rules[i].free_data(lang->native_rules[i].data);
    }
    free(lang->native_rules);
    lang->native_rules = NULL;
    lang->n_native_rules = 0;
    ll_disambiguator_free(&lang->disambig);
    ll_filters_free_language(lang);
    ll_multitoken_free(lang->multitoken);
    lang->multitoken = NULL;
    ll_srx_free(lang->srx);
    lang->srx = NULL;
    lang->loaded = 0;
}

static void language_free(ll_language *lang) {
    if (!lang) return;
    language_free_rules(lang);
    ll_tagger_free(&lang->tagger);
    ll_synth_dict_free(&lang->synth);
    if (lang->ops && lang->ops->free_state) lang->ops->free_state(lang);
    lang->state = NULL;
    ll_spelling_free(lang);
    ll_hunspell_free(lang->hunspell);
    lang->hunspell = NULL;
    ll_hunspell_free(lang->regional);
    lang->regional = NULL;
    ll_speller_free(lang->speller);
    ll_speller_free(lang->personal);
    ll_regex_pool_free(&lang->regex_pool);
    free(lang->diagnostics);
    lang->diagnostics = NULL;
    ll_arena_free(&lang->arena);
    free(lang->code);
    free(lang->data_dir);
    free(lang->name);
    free(lang->locale);
    free(lang->user_dictionary_path);
    memset(lang, 0, sizeof(*lang));
}

int ll_language_start(ll_language *lang, const ll_language_ops *ops, const char *code, const char *data_dir,
                      char *err, size_t errsz) {
    char *dir = strdup(data_dir);
    if (!lang->words_loaded) {
        ll_arena_init(&lang->arena);
        lang->ops = ops;
        lang->code = strdup(code);
    }
    if (!dir || !lang->code) {
        free(dir);
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    free(lang->data_dir);
    lang->data_dir = dir;
    return 0;
}

/* The spellers point to their language, which moves when others are loaded. */
static void attach_spellers(ll_language *lang) {
    ll_speller_set_language(lang->speller, lang);
    ll_speller_set_language(lang->personal, lang);
}

int ll_engine_new(ll_engine **out) {
    clear_last_error();
    if (!out) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    *out = (ll_engine *)calloc(1, sizeof(ll_engine));
    if (!*out) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    ll_arena_init(&(*out)->arena);
    return LL_OK;
}

void ll_engine_free(ll_engine *engine) {
    if (!engine) return;
    for (size_t i = 0; i < engine->n_langs; i++) language_free(&engine->langs[i]);
    free(engine->langs);
    ll_system_dict_vec_free(&engine->system_dicts);
    for (size_t i = 0; i < engine->n_data_paths; i++) free(engine->data_paths[i]);
    free(engine->data_paths);
    free(engine->available);
    free(engine->strings);
    ll_arena_free(&engine->arena);
    free(engine);
}

typedef struct {
    const char *code;
    const char *name;
    const char *locale;
    uint32_t features;
    int (*load)(ll_language *lang, const char *data_dir, char *err, size_t errsz);
} ll_language_loader;

static const ll_language_loader ll_language_loaders[] = {
    {"es", "Spanish", "es-ES",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_spanish_load_language},
    {"gl", "Galician", "gl",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_galician_load_language},
    {"it", "Italian", "it",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_italian_load_language},
    {"da", "Danish", "da",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_danish_load_language},
    {"sk", "Slovak", "sk",
     LL_FEATURE_GRAMMAR | LL_FEATURE_SPELLING | LL_FEATURE_SRX | LL_FEATURE_BINARY_PACKS |
         LL_FEATURE_BUNDLE_PACKS,
     ll_slovak_load_language},
    {"en", "English", "en-US",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_CHUNKER |
         LL_FEATURE_SRX | LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_english_load_language},
    {"en-US", "English (US)", "en-US",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_CHUNKER |
         LL_FEATURE_SRX | LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_english_load_language_us},
    {"en-GB", "English (GB)", "en-GB",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_CHUNKER |
         LL_FEATURE_SRX | LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_english_load_language_gb},
    {"en-AU", "English (Australian)", "en-AU",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_CHUNKER |
         LL_FEATURE_SRX | LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_english_load_language_au},
    {"en-CA", "English (Canadian)", "en-CA",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_CHUNKER |
         LL_FEATURE_SRX | LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_english_load_language_ca},
    {"en-NZ", "English (New Zealand)", "en-NZ",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_CHUNKER |
         LL_FEATURE_SRX | LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_english_load_language_nz},
    {"en-ZA", "English (South African)", "en-ZA",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_CHUNKER |
         LL_FEATURE_SRX | LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_english_load_language_za},
    {"ro", "Romanian", "ro",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_romanian_load_language},
    {"fr", "French", "fr",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_french_load_language},
    {"pt", "Portuguese", "pt-PT",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_portuguese_load_language},
    {"pt-PT", "Portuguese (Portugal)", "pt-PT",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_portuguese_load_language_pt},
    {"pt-BR", "Portuguese (Brazil)", "pt-BR",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_portuguese_load_language_br},
    {"pt-AO", "Portuguese (Angola preAO)", "pt-AO",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_portuguese_load_language_ao},
    {"pt-MZ", "Portuguese (Moçambique preAO)", "pt-MZ",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_portuguese_load_language_mz},
    {"de", "German", "de-DE",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_german_load_language},
    {"de-DE", "German (Germany)", "de-DE",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_german_load_language_de},
    {"de-AT", "German (Austria)", "de-AT",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_german_load_language_at},
    {"de-CH", "German (Swiss)", "de-CH",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_german_load_language_ch},
    {"ca", "Catalan", "ca-ES",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_catalan_load_language},
    {"ca-ES-valencia", "Catalan (Valencian)", "ca-ES-valencia",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_catalan_load_language_valencia},
    {"ca-ES-balear", "Catalan (Balearic)", "ca-ES-balear",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_MULTITOKEN | LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_catalan_load_language_balear},
    {"ast", "Asturian", "ast",
     LL_FEATURE_GRAMMAR | LL_FEATURE_SPELLING | LL_FEATURE_SRX | LL_FEATURE_BINARY_PACKS |
         LL_FEATURE_BUNDLE_PACKS,
     ll_asturian_load_language},
    {"br", "Breton", "br",
     LL_FEATURE_GRAMMAR | LL_FEATURE_DISAMBIGUATION | LL_FEATURE_SPELLING | LL_FEATURE_SRX |
         LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS,
     ll_breton_load_language},
};

static const ll_language_loader *find_loader(const char *code) {
    if (!code) return NULL;
    for (size_t i = 0; i < sizeof(ll_language_loaders) / sizeof(ll_language_loaders[0]); i++) {
        if (strcmp(ll_language_loaders[i].code, code) == 0) return &ll_language_loaders[i];
    }
    return NULL;
}

/* Normalize a locale code to BCP-47-style spelling: lowercase language,
 * Titlecase script, uppercase region (es_ar -> es-AR, zh_han_cn -> zh-Han-CN). */
static char *normalize_language_code(const char *code) {
    if (!code) return NULL;
    size_t len = strlen(code);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    const char *p = code;
    int seg = 0;
    while (1) {
        const char *sep1 = strchr(p, '-');
        const char *sep2 = strchr(p, '_');
        const char *sep = sep1 && (!sep2 || sep1 < sep2) ? sep1 : sep2;
        size_t sl = sep ? (size_t)(sep - p) : strlen(p);
        int script = sl == 4 && seg > 0;
        int region = (sl == 2 && seg > 0) || (sl == 3 && seg > 0);
        int all_digits = sl == 3;
        for (size_t i = 0; i < sl; i++) {
            unsigned char c = (unsigned char)p[i];
            if (all_digits && !isdigit(c)) all_digits = 0;
        }
        for (size_t i = 0; i < sl; i++) {
            unsigned char c = (unsigned char)p[i];
            if (seg == 0) c = (unsigned char)tolower(c);
            else if (script) c = (unsigned char)(i == 0 ? toupper(c) : tolower(c));
            else if (region && (sl == 2 || all_digits)) c = (unsigned char)toupper(c);
            else c = (unsigned char)tolower(c);
            out[o++] = (char)c;
        }
        if (!sep) break;
        out[o++] = '-';
        p = sep + 1;
        seg++;
    }
    out[o] = '\0';
    return out;
}

static const ll_language_loader *find_loader_norm(const char *norm) {
    if (!norm) return NULL;
    for (size_t i = 0; i < sizeof(ll_language_loaders) / sizeof(ll_language_loaders[0]); i++) {
        if (strcmp(ll_language_loaders[i].code, norm) == 0) return &ll_language_loaders[i];
    }
    return NULL;
}

static const ll_language_loader *find_loader_locale_norm(const char *norm) {
    if (!norm) return NULL;
    for (size_t i = 0; i < sizeof(ll_language_loaders) / sizeof(ll_language_loaders[0]); i++) {
        if (ll_language_loaders[i].locale && strcmp(ll_language_loaders[i].locale, norm) == 0)
            return &ll_language_loaders[i];
    }
    return NULL;
}

static const ll_language_loader *find_loader_base_norm(const char *norm) {
    if (!norm) return NULL;
    const char *dash = strchr(norm, '-');
    if (!dash || dash == norm) return NULL;
    size_t bl = (size_t)(dash - norm);
    for (size_t i = 0; i < sizeof(ll_language_loaders) / sizeof(ll_language_loaders[0]); i++) {
        const char *code = ll_language_loaders[i].code;
        if (strlen(code) == bl && strncmp(code, norm, bl) == 0) return &ll_language_loaders[i];
    }
    return NULL;
}

/* Regions that write like a variant and not like the base language. */
static const struct {
    const char *code, *variant;
} ll_region_variants[] = {
    {"de-BE", "de-DE"},
    {"de-LU", "de-DE"},
    {"de-LI", "de-CH"}, /* no "ß" */
    {"ca-valencia", "ca-ES-valencia"},
    {"ca-balear", "ca-ES-balear"},
};

typedef struct {
    const ll_language_loader *loader;
    int exact;        /* requested code is the loader code */
    int locale_match; /* requested code is the loader locale (e.g. es-ES -> es) */
} ll_code_resolution;

static ll_code_resolution resolve_curated_norm(const char *norm) {
    ll_code_resolution r;
    memset(&r, 0, sizeof(r));
    r.loader = find_loader_norm(norm);
    if (r.loader) {
        r.exact = 1;
        return r;
    }
    r.loader = find_loader_locale_norm(norm);
    if (r.loader) {
        r.locale_match = 1;
        return r;
    }
    for (size_t i = 0; i < sizeof(ll_region_variants) / sizeof(ll_region_variants[0]); i++) {
        if (strcmp(ll_region_variants[i].code, norm) == 0) {
            r.loader = find_loader_norm(ll_region_variants[i].variant);
            return r;
        }
    }
    r.loader = find_loader_base_norm(norm);
    return r;
}

static void language_add_diagnostic(ll_language *lang, int severity, const char *code,
                                    const char *message, const char *rule_id) {
    if (!lang) return;
    if (lang->n_diagnostics == lang->cap_diagnostics) {
        size_t nc = lang->cap_diagnostics ? lang->cap_diagnostics * 2 : 4;
        ll_lang_diagnostic *nd = (ll_lang_diagnostic *)realloc(
            lang->diagnostics, nc * sizeof(ll_lang_diagnostic));
        if (!nd) return;
        lang->diagnostics = nd;
        lang->cap_diagnostics = nc;
    }
    ll_lang_diagnostic *d = &lang->diagnostics[lang->n_diagnostics++];
    d->severity = severity;
    d->code = ll_arena_strdup(&lang->arena, code ? code : "");
    d->message = ll_arena_strdup(&lang->arena, message ? message : "");
    d->rule_id = rule_id ? ll_arena_strdup(&lang->arena, rule_id) : NULL;
}

static void language_collect_diagnostics(ll_language *lang) {
    if (!lang) return;
    for (size_t i = 0; i < lang->grammar.n_rules; i++) {
        ll_rule *r = &lang->grammar.rules[i];
        if (r->unsupported && *r->unsupported) {
            language_add_diagnostic(lang, LL_DIAGNOSTIC_WARNING, "unsupported_rule",
                                    r->unsupported, r->full_id);
        } else if (r->has_filter && !ll_filter_is_supported(lang, r->filter_class)) {
            language_add_diagnostic(lang, LL_DIAGNOSTIC_WARNING, "unsupported_filter",
                                    r->filter_class ? r->filter_class : "unknown filter",
                                    r->full_id);
        }
    }
    if (lang->grammar.n_rules == 0 && !lang->spelling) {
        language_add_diagnostic(lang, LL_DIAGNOSTIC_WARNING, "no_rules",
                                "no grammar rules loaded", NULL);
    }
}

static int is_regular_file(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && (st.st_mode & S_IFMT) == S_IFREG;
}

static char *path_in_dir(const char *dir, const char *name) {
    size_t n = strlen(dir) + strlen(name) + 2;
    char *path = (char *)malloc(n);
    if (path) snprintf(path, n, "%s/%s", dir, name);
    return path;
}

static int file_in_dir(const char *dir, const char *name) {
    char *path = path_in_dir(dir, name);
    int found = path && is_regular_file(path);
    free(path);
    return found;
}

/* The directory or bundle file to load: data_dir, or the compiled-in directory
 * of the language (regional variants share the one of the base language). */
static char *language_data_path(const char *lang_code, const char *data_dir) {
    if (data_dir && *data_dir) return strdup(data_dir);
    size_t n = strcspn(lang_code, "-");
    if (n == 2 && memcmp(lang_code, "es", 2) == 0) return strdup(LL_DEFAULT_DATA_DIR);
    char base[16];
    snprintf(base, sizeof(base), "%.*s", (int)n, lang_code);
    return path_in_dir(LL_DEFAULT_DATA_ROOT, base);
}

static int has_loose_data(const char *path) {
    return file_in_dir(path, "grammar.pack") || file_in_dir(path, "grammar.xml");
}

static int has_language_data(const char *path) {
    return is_regular_file(path) || file_in_dir(path, "language.llpack") || has_loose_data(path);
}

static void set_not_installed_error(const char *lang_code, const char *path) {
    set_last_error("language data for %s is not installed in %s", lang_code, path);
}

static int has_dictionary(const char *norm) {
    return ll_hunspell_available() && ll_system_dict_lookup(norm, NULL, NULL, NULL) == 0;
}

int ll_language_is_installed(const char *lang_code, const char *data_dir) {
    clear_last_error();
    if (!lang_code) {
        set_last_error("invalid argument");
        return 0;
    }
    char *norm = normalize_language_code(lang_code);
    if (!norm) {
        set_last_error("out of memory");
        return 0;
    }
    ll_code_resolution res = resolve_curated_norm(norm);
    if (!res.loader) {
        int found = ll_system_dict_lookup(norm, NULL, NULL, NULL) == 0;
        free(norm);
        if (found) return 1;
        set_last_error("unsupported language: %s", lang_code);
        return 0;
    }
    char *path = language_data_path(res.loader->code, data_dir);
    if (!path) {
        free(norm);
        set_last_error("out of memory");
        return 0;
    }
    int installed = has_language_data(path) || (!(data_dir && *data_dir) && has_dictionary(norm));
    if (!installed) set_not_installed_error(norm, path);
    free(path);
    free(norm);
    return installed;
}

/* Our languages whose speller is a Hunspell dictionary. */
static int needs_hunspell(const char *loader_code) {
    static const char *const with_hunspell[] = {"da", "de", "gl"};
    for (size_t i = 0; i < sizeof(with_hunspell) / sizeof(*with_hunspell); i++)
        if (strncmp(loader_code, with_hunspell[i], 2) == 0 &&
            (!loader_code[2] || loader_code[2] == '-'))
            return 1;
    return 0;
}

int ll_language_has_speller(const char *lang_code) {
    clear_last_error();
    if (!lang_code) {
        set_last_error("invalid argument");
        return 0;
    }
    char *norm = normalize_language_code(lang_code);
    if (!norm) {
        set_last_error("out of memory");
        return 0;
    }
    ll_code_resolution res = resolve_curated_norm(norm);
    if (!res.loader) {
        int found = ll_system_dict_lookup(norm, NULL, NULL, NULL) == 0;
        free(norm);
        if (!found) {
            set_last_error("unsupported language: %s", lang_code);
            return 0;
        }
        return ll_hunspell_available();
    }
    const char *loader_code = res.loader->code;
    free(norm);
    return !needs_hunspell(loader_code) || ll_hunspell_available();
}

static int load_language_from(ll_engine *engine, const ll_language_loader *loader,
                              const char *requested_code, const char *data_dir,
                              const ll_system_dict_entry *regional, int speller_only);
static int load_system_dictionary_language(ll_engine *engine, const ll_system_dict_entry *entry,
                                           const char *requested_code, char *err, size_t errsz);
static int ensure_engine_dictionaries(const ll_engine *engine);

/* Where a language comes from: a pack (loader and path), whose words those of
 * dict are added to, or only the system dictionary dict. */
typedef struct {
    const ll_language_loader *loader;
    const ll_system_dict_entry *dict;
    char *path;
} ll_language_source;

int ll_engine_add_data_path(ll_engine *engine, const char *dir) {
    clear_last_error();
    if (!engine || !dir || !*dir) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    for (size_t i = 0; i < engine->n_data_paths; i++)
        if (strcmp(engine->data_paths[i], dir) == 0) return LL_OK;
    char **paths = (char **)realloc(engine->data_paths, (engine->n_data_paths + 1) * sizeof(char *));
    if (paths) engine->data_paths = paths;
    char *copy = paths ? strdup(dir) : NULL;
    if (!copy) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    engine->data_paths[engine->n_data_paths++] = copy;
    return LL_OK;
}

/* The data of a language in the directories of the engine: CODE.llpack or
 * CODE/, and the same with the base language of a variant. */
static char *find_in_data_paths(const ll_engine *engine, const char *code) {
    size_t len = strlen(code), base = strcspn(code, "-");
    for (size_t i = 0; i < engine->n_data_paths; i++) {
        for (int only_base = 0; only_base <= (base < len); only_base++) {
            char name[64];
            for (int dir = 0; dir < 2; dir++) {
                snprintf(name, sizeof(name), "%.*s%s", (int)(only_base ? base : len), code,
                         dir ? "" : ".llpack");
                char *path = path_in_dir(engine->data_paths[i], name);
                if (path && (dir ? has_language_data(path) : is_regular_file(path))) return path;
                free(path);
            }
        }
    }
    return NULL;
}

/* Finds what to load for a normalized code. Sets the last error and returns
 * the status on failure; free source->path. */
static int find_language_source(const ll_engine *engine, const char *norm, const char *data_dir,
                                ll_language_source *source) {
    memset(source, 0, sizeof(*source));
    if (ensure_engine_dictionaries(engine) != 0) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    ll_code_resolution res = resolve_curated_norm(norm);
    const ll_system_dict_entry *dict = ll_system_dict_vec_find(&engine->system_dicts, norm);
    if (!res.loader) {
        if (!dict) {
            set_last_error("unsupported language: %s", norm);
            return LL_ERROR_UNSUPPORTED_LANGUAGE;
        }
        if (!ll_hunspell_available()) {
            set_last_error("language %s is only available as a Hunspell dictionary, "
                           "but this build has no libhunspell", norm);
            return LL_ERROR_NOT_SUPPORTED;
        }
        source->dict = dict;
        return LL_OK;
    }
    int anywhere = !data_dir || !*data_dir;
    char *path = anywhere ? find_in_data_paths(engine, res.loader->code) : NULL;
    if (!path) path = language_data_path(res.loader->code, data_dir);
    if (!path) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    if (has_language_data(path)) {
        source->loader = res.loader;
        source->path = path;
        /* A regional locale (es-AR, fr-CA, ...) accepts also the words of its
         * own system dictionary. */
        if (!res.exact && !res.locale_match) source->dict = dict;
        return LL_OK;
    }
    if (anywhere && dict && ll_hunspell_available()) {
        free(path);
        source->dict = dict;
        return LL_OK;
    }
    set_not_installed_error(norm, path);
    free(path);
    return LL_ERROR_NOT_FOUND;
}

static ll_language *find_exact(const ll_engine *engine, const char *norm) {
    for (size_t i = 0; i < engine->n_langs; i++)
        if (strcmp(engine->langs[i].code, norm) == 0) return &engine->langs[i];
    return NULL;
}

static int load_language(ll_engine *engine, const char *lang_code, const char *data_dir, int speller_only) {
    clear_last_error();
    if (!engine || !lang_code) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    char *norm = normalize_language_code(lang_code);
    if (!norm) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    const ll_language *have = find_exact(engine, norm);
    if (have && speller_only) {
        free(norm);
        return LL_OK;
    }
    ll_language_source source;
    int rc = find_language_source(engine, norm, data_dir, &source);
    if (rc == LL_OK && source.loader) {
        rc = load_language_from(engine, source.loader, norm, source.path, source.dict, speller_only);
    } else if (rc == LL_OK && have && !have->loaded) {
        set_last_error("the data of %s is not there any more", norm);
        rc = LL_ERROR_NOT_FOUND;
    } else if (rc == LL_OK) {
        char err[512] = {0};
        if (load_system_dictionary_language(engine, source.dict, norm, err, sizeof(err)) != 0) {
            set_last_error("failed to load dictionary %s: %s", source.dict->code,
                           err[0] ? err : "unknown error");
            rc = LL_ERROR_LOAD_FAILED;
        }
    }
    free(source.path);
    free(norm);
    return rc;
}

int ll_engine_load_language(ll_engine *engine, const char *lang_code, const char *data_dir) {
    return load_language(engine, lang_code, data_dir, 0);
}

int ll_engine_load_speller(ll_engine *engine, const char *lang_code, const char *data_dir) {
    return load_language(engine, lang_code, data_dir, 1);
}

/* Append an optional public extension rules file from data_dir.
 * grammar-extension.xml (new rules) and grammar-fixes.xml (changes to rules of
 * LanguageTool) are published by liblanguage and merged into grammar.pack by
 * ll-data compile, so loose XML loading skips them when a pack is present. grammar_custom.xml is the LanguageTool-compatible user or
 * distribution custom file and is always loaded when present. */
static int load_optional_grammar_file(ll_language *lang, const char *data_dir, const char *name,
                                      int skip_if_pack, char *err, size_t errsz) {
    if (skip_if_pack) {
        char *pack = path_in_dir(data_dir, "grammar.pack");
        int has_pack = pack && ll_pack_exists(pack);
        free(pack);
        if (has_pack) return 0;
    }
    char *xml = path_in_dir(data_dir, name);
    if (!xml) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    char *probe = NULL;
    char probe_err[128] = {0};
    if (ll_read_file(xml, &probe, NULL, probe_err, sizeof(probe_err)) != 0) {
        free(xml);
        return 0;
    }
    free(probe);
    char *entities = path_in_dir(data_dir, "entities.ent");
    if (entities) {
        char *eprobe = NULL;
        char eerr[128] = {0};
        if (ll_read_file(entities, &eprobe, NULL, eerr, sizeof(eerr)) != 0) {
            free(entities);
            entities = NULL;
        } else {
            free(eprobe);
        }
    }
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &lang->arena;
    ctx.regex_pool = &lang->regex_pool;
    ctx.err = err;
    ctx.errsz = errsz;
    int rc = ll_grammar_load_extra(&lang->grammar, &ctx, xml, entities);
    if (rc != 0 && err && errsz && !err[0]) ll_set_error(err, errsz, "failed to load %s", name);
    free(entities);
    free(xml);
    return rc;
}

/* The name of the base language, unless the code is one of ours. */
static const char *display_name(const ll_language_loader *loader, const char *code) {
    const ll_language_loader *base = strcmp(loader->code, code) ? find_loader_base_norm(code) : NULL;
    return base ? base->name : loader->name;
}

/* The requested locale (es-AR) rather than the base loader code (es), with the
 * display metadata of a locale alias; and the system dictionary of the region. */
static int language_name(ll_language *lang, const ll_language_loader *loader, const char *requested_code,
                         const ll_system_dict_entry *regional) {
    lang->variant = loader->code;
    char *code = strdup(requested_code), *name = NULL, *locale = NULL;
    int alias = strcmp(requested_code, loader->code) != 0;
    if (alias) {
        if (loader->name) name = strdup(display_name(loader, requested_code));
        locale = strdup(requested_code);
    }
    if (!code || (alias && ((loader->name && !name) || !locale))) {
        free(code);
        free(name);
        free(locale);
        return -1;
    }
    free(lang->code);
    lang->code = code;
    if (alias) {
        free(lang->name);
        free(lang->locale);
        lang->name = name;
        lang->locale = locale;
    }
    if (regional && ll_hunspell_available()) {
        char herr[256] = {0};
        lang->regional = ll_hunspell_open(regional->aff_path, regional->dic_path, herr, sizeof(herr));
        if (lang->regional) {
            ll_hunspell_set_regional(lang->hunspell, lang->regional);
        } else {
            language_add_diagnostic(lang, LL_DIAGNOSTIC_WARNING, "spelling_dictionary_unavailable",
                                    herr[0] ? herr : "cannot open system spelling dictionary", NULL);
        }
    }
    return 0;
}

static int load_rules_of(ll_language *lang, const ll_language_loader *loader, const char *data_dir, char *err,
                         size_t errsz) {
    if (load_optional_grammar_file(lang, data_dir, "grammar-extension.xml", 1, err, errsz) != 0 ||
        load_optional_grammar_file(lang, data_dir, "grammar-fixes.xml", 1, err, errsz) != 0 ||
        load_optional_grammar_file(lang, data_dir, "grammar_custom.xml", 0, err, errsz) != 0)
        return -1;
    const char *rules_code = loader->code;
    if (ll_generic_native_rules_init(lang, rules_code, err, errsz) != 0 ||
        ll_generic_native_rules_init_extra(lang, rules_code, lang->data_dir, err, errsz) != 0 ||
        ll_replace_native_rules_init(lang, rules_code, lang->data_dir, err, errsz) != 0 ||
        ll_compound_native_rules_init(lang, rules_code, lang->data_dir, err, errsz) != 0 ||
        ll_misc_native_rules_init(lang, rules_code, lang->data_dir, err, errsz) != 0 ||
        ll_repeated_native_rules_init(lang, rules_code, lang->data_dir, err, errsz) != 0 ||
        ll_style_native_rules_init(lang, rules_code, lang->data_dir, err, errsz) != 0 ||
        ll_units_native_rules_init(lang, rules_code, lang->data_dir, err, errsz) != 0 ||
        ll_breton_native_rules_init(lang, rules_code, lang->data_dir, err, errsz) != 0 ||
        ll_spanish_native_rules_init(lang, rules_code, err, errsz) != 0 ||
        ll_german_native_rules_init(lang, lang->data_dir, err, errsz) != 0 ||
        ll_catalan_native_rules_init(lang, lang->data_dir, err, errsz) != 0)
        return -1;
    return 0;
}

/* Adds the rules to a language that has only its words, in its place, so that
 * its speller and the words of the user stay. */
static int load_language_from(ll_engine *engine, const ll_language_loader *loader,
                              const char *requested_code, const char *data_dir,
                              const ll_system_dict_entry *regional, int speller_only) {
    char err[512] = {0};
    ll_bundle *bundle = NULL;
    /* A damaged language.llpack is an error unless there is loose data. */
    char *in_dir = path_in_dir(data_dir, "language.llpack");
    const char *bundle_file = NULL;
    if (is_regular_file(data_dir))
        bundle_file = data_dir;
    else if (in_dir && (ll_bundle_is_file(in_dir) || !has_loose_data(data_dir)))
        bundle_file = in_dir;
    if (bundle_file && ll_bundle_open(bundle_file, &bundle, err, sizeof(err)) != 0) {
        set_last_error("failed to open language bundle %s: %s", bundle_file, err[0] ? err : "unknown error");
        free(in_dir);
        return LL_ERROR_LOAD_FAILED;
    }
    free(in_dir);
    ll_language made;
    memset(&made, 0, sizeof(made));
    ll_language *words = find_exact(engine, requested_code);
    if (words && words->loaded) words = NULL;
    ll_language *lang = words ? words : &made;
    size_t n_diagnostics = lang->n_diagnostics;
    lang->speller_only = speller_only;
    int rc = LL_OK;
    if (bundle) ll_vfs_push(bundle, data_dir);
    if (loader->load(lang, data_dir, err, sizeof(err)) != 0) {
        rc = LL_ERROR_LOAD_FAILED;
    } else if (!words && language_name(lang, loader, requested_code, regional) != 0) {
        ll_set_error(err, sizeof(err), "out of memory");
        rc = LL_ERROR_OUT_OF_MEMORY;
    } else if (!speller_only) {
        err[0] = '\0';
        if (load_rules_of(lang, loader, data_dir, err, sizeof(err)) != 0) rc = LL_ERROR_LOAD_FAILED;
    }
    if (bundle) ll_vfs_pop();
    ll_bundle_free(bundle);
    if (rc == LL_OK && !speller_only && ll_rule_index_build(lang) != 0) {
        ll_set_error(err, sizeof(err), "out of memory");
        rc = LL_ERROR_OUT_OF_MEMORY;
    }
    if (rc == LL_OK && !speller_only) language_collect_diagnostics(lang);
    ll_language *langs = engine->langs;
    if (rc == LL_OK && !words) {
        langs = (ll_language *)realloc(engine->langs, (engine->n_langs + 1) * sizeof(ll_language));
        if (langs) {
            engine->langs = langs;
        } else {
            ll_set_error(err, sizeof(err), "out of memory");
            rc = LL_ERROR_OUT_OF_MEMORY;
        }
    }
    if (rc != LL_OK) {
        if (words) {
            language_free_rules(words);
            words->n_diagnostics = n_diagnostics;
        } else {
            language_free(&made);
        }
        set_last_error("failed to load language %s: %s", requested_code, err[0] ? err : "unknown error");
        return rc;
    }
    if (!words) engine->langs[engine->n_langs++] = made;
    for (size_t i = 0; i < engine->n_langs; i++) {
        if (engine->langs[i].spelling) engine->langs[i].spelling->lang = &engine->langs[i];
        attach_spellers(&engine->langs[i]);
    }
    return LL_OK;
}

/* Generic spelling-only language for a system Hunspell dictionary. */
static int dictionary_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n) {
    (void)lang;
    (void)word;
    if (out) *out = NULL;
    if (out_n) *out_n = 0;
    return 0;
}

static const ll_language_ops dictionary_ops = {
    .tokenize = ll_word_tokenize,
    .tag_word = dictionary_tag_word,
};

static char *path_dirname(const char *path) {
    if (!path) return strdup("");
    const char *slash = strrchr(path, '/');
    if (!slash) return strdup(".");
    if (slash == path) return strdup("/");
    return strndup(path, (size_t)(slash - path));
}

static once_flag g_dictionary_lock_once = ONCE_FLAG_INIT;
static mtx_t g_dictionary_lock;

static void dictionary_lock_init(void) {
    mtx_init(&g_dictionary_lock, mtx_plain);
}

/* Not the same lock: making the list needs the dictionaries. */
static once_flag g_catalogue_lock_once = ONCE_FLAG_INIT;
static mtx_t g_catalogue_lock;

static void catalogue_lock_init(void) {
    mtx_init(&g_catalogue_lock, mtx_plain);
}

static int ensure_engine_dictionaries(const ll_engine *engine) {
    if (!engine) return -1;
    call_once(&g_dictionary_lock_once, dictionary_lock_init);
    mtx_lock(&g_dictionary_lock);
    ll_engine *e = (ll_engine *)engine; /* lazy cache owned by the engine */
    int rc = 0;
    if (!e->system_dicts_loaded) {
        rc = ll_system_dict_vec_scan(&e->system_dicts);
        if (rc == 0) e->system_dicts_loaded = 1;
    }
    mtx_unlock(&g_dictionary_lock);
    return rc;
}

static int load_system_dictionary_language(ll_engine *engine, const ll_system_dict_entry *entry,
                                           const char *requested_code, char *err, size_t errsz) {
    if (!engine || !entry || !entry->aff_path || !entry->dic_path) return -1;
    ll_language lang;
    memset(&lang, 0, sizeof(lang));
    ll_arena_init(&lang.arena);
    lang.ops = &dictionary_ops;
    lang.dictionary_only = 1;
    lang.code = strdup(requested_code ? requested_code : entry->code);
    lang.name = strdup(entry->name ? entry->name : entry->code);
    lang.locale = strdup(entry->locale ? entry->locale : entry->code);
    lang.data_dir = path_dirname(entry->aff_path);
    if (!lang.code || !lang.name || !lang.locale || !lang.data_dir) {
        ll_set_error(err, errsz, "out of memory");
        language_free(&lang);
        return -1;
    }
    lang.hunspell = ll_hunspell_open(entry->aff_path, entry->dic_path, err, errsz);
    if (!lang.hunspell) {
        if (err && errsz && !err[0])
            ll_set_error(err, errsz, "cannot open %s / %s", entry->aff_path, entry->dic_path);
        language_free(&lang);
        return -1;
    }
    if (ll_spelling_init(&lang, &ll_hunspell_spelling_hooks, "HUNSPELL_RULE",
                         "Possible spelling mistake found.", "Possible spelling mistake found.",
                         "Spelling mistake", err, errsz) != 0) {
        language_free(&lang);
        return -1;
    }
    lang.spelling->rule.category_name = ll_arena_strdup(&lang.arena, "Possible typo");
    if (ll_rule_index_build(&lang) != 0) {
        ll_set_error(err, errsz, "out of memory");
        language_free(&lang);
        return -1;
    }
    lang.loaded = 1;
    attach_spellers(&lang);
    ll_language *nl =
        (ll_language *)realloc(engine->langs, (engine->n_langs + 1) * sizeof(ll_language));
    if (!nl) {
        ll_set_error(err, errsz, "out of memory");
        language_free(&lang);
        return -1;
    }
    engine->langs = nl;
    engine->langs[engine->n_langs++] = lang;
    for (size_t i = 0; i < engine->n_langs; i++) {
        if (engine->langs[i].spelling) engine->langs[i].spelling->lang = &engine->langs[i];
        attach_spellers(&engine->langs[i]);
    }
    return 0;
}

static int code_loose_eq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        char ca = *a == '_' ? '-' : *a, cb = *b == '_' ? '-' : *b;
        if (tolower((unsigned char)ca) != tolower((unsigned char)cb)) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static ll_language *find_lang(const ll_engine *engine, const char *code);

int ll_engine_load_rules_file(ll_engine *engine, const char *lang_code, const char *xml_path) {
    clear_last_error();
    if (!engine || !lang_code || !xml_path || !*xml_path) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    ll_language *lang = find_lang(engine, lang_code);
    if (!lang || !lang->loaded) {
        set_not_loaded(lang, lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    size_t old_rules = lang->grammar.n_rules;
    size_t old_cats = lang->grammar.n_categories;
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &lang->arena;
    ctx.regex_pool = &lang->regex_pool;
    char err[512] = {0};
    ctx.err = err;
    ctx.errsz = sizeof(err);
    if (ll_grammar_load_extra(&lang->grammar, &ctx, xml_path, NULL) != 0) {
        lang->grammar.n_rules = old_rules;
        lang->grammar.n_categories = old_cats;
        set_last_error("failed to load rules %s: %s", xml_path,
                       err[0] ? err : "grammar load failed");
        return LL_ERROR_LOAD_FAILED;
    }
    ll_rule_index_free(lang);
    if (ll_rule_index_build(lang) != 0) {
        lang->grammar.n_rules = old_rules;
        lang->grammar.n_categories = old_cats;
        ll_rule_index_build(lang);
        set_last_error("out of memory rebuilding rule index");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    lang->n_diagnostics = 0;
    language_collect_diagnostics(lang);
    return LL_OK;
}

int ll_engine_unload_language(ll_engine *engine, const char *lang_code) {
    clear_last_error();
    if (!engine || !lang_code) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    size_t removed = 0, w = 0;
    for (size_t i = 0; i < engine->n_langs; i++) {
        if (code_loose_eq(engine->langs[i].code, lang_code)) {
            language_free(&engine->langs[i]);
            removed++;
        } else {
            if (w != i) engine->langs[w] = engine->langs[i];
            w++;
        }
    }
    engine->n_langs = w;
    if (removed == 0) {
        set_last_error("language not loaded: %s", lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    for (size_t i = 0; i < engine->n_langs; i++) {
        if (engine->langs[i].spelling) engine->langs[i].spelling->lang = &engine->langs[i];
        attach_spellers(&engine->langs[i]);
    }
    return LL_OK;
}

int ll_engine_diagnostic_count(const ll_engine *engine, const char *lang_code, size_t *count) {
    clear_last_error();
    if (!engine || !lang_code || !count) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    ll_language *lang = find_lang(engine, lang_code);
    if (!lang) {
        set_not_loaded(lang, lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    *count = lang->n_diagnostics;
    return LL_OK;
}

int ll_engine_diagnostic_get(const ll_engine *engine, const char *lang_code, size_t index,
                             ll_diagnostic *out) {
    clear_last_error();
    if (!engine || !lang_code) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int v = validate_struct(out, out ? out->struct_size : 0, out ? out->abi_version : 0,
                            sizeof(*out), "ll_diagnostic");
    if (v != LL_OK) return v;
    ll_language *lang = find_lang(engine, lang_code);
    if (!lang) {
        set_not_loaded(lang, lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    if (index >= lang->n_diagnostics) {
        set_last_error("diagnostic index %zu out of range (count %zu)", index, lang->n_diagnostics);
        return LL_ERROR_INVALID_ARGUMENT;
    }
    const ll_lang_diagnostic *d = &lang->diagnostics[index];
    out->struct_size = sizeof(*out);
    out->abi_version = LL_ABI_VERSION;
    out->reserved = 0;
    out->severity = d->severity;
    out->code = d->code;
    out->message = d->message;
    out->rule_id = d->rule_id;
    return LL_OK;
}

static ll_language *find_lang(const ll_engine *engine, const char *code) {
    if (!engine || !code) return NULL;
    for (size_t i = 0; i < engine->n_langs; i++)
        if (strcmp(engine->langs[i].code, code) == 0) return (ll_language *)&engine->langs[i];
    for (size_t i = 0; i < engine->n_langs; i++)
        if (code_loose_eq(engine->langs[i].code, code)) return (ll_language *)&engine->langs[i];
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Introspection                                                      */
/* ------------------------------------------------------------------ */

static uint32_t loaded_language_features(const ll_language *lang) {
    uint32_t f = lang->dictionary_only ? 0 : (LL_FEATURE_BINARY_PACKS | LL_FEATURE_BUNDLE_PACKS);
    if (lang->grammar.n_rules > 0) f |= LL_FEATURE_GRAMMAR;
    if (lang->disambig.n_rules > 0) f |= LL_FEATURE_DISAMBIGUATION;
    if (lang->spelling) f |= LL_FEATURE_SPELLING;
    if (lang->chunker) f |= LL_FEATURE_CHUNKER;
    if (lang->srx) f |= LL_FEATURE_SRX;
    if (lang->multitoken) f |= LL_FEATURE_MULTITOKEN;
    return f;
}

static int lang_has_category(const ll_language *lang, const char *id) {
    if (!id) return 0;
    for (size_t i = 0; i < lang->grammar.n_categories; i++)
        if (lang->grammar.categories[i].id && strcmp(lang->grammar.categories[i].id, id) == 0)
            return 1;
    return 0;
}

static size_t lang_rule_count(const ll_language *lang) {
    return lang->grammar.n_rules + lang->n_native_rules + (lang->spelling ? 1 : 0);
}

static int category_seen_in_native_rules(const ll_language *lang, size_t upto, const char *id) {
    if (!id) return 0;
    for (size_t i = 0; i < upto; i++)
        if (lang->native_rules[i].rule.category_id &&
            strcmp(lang->native_rules[i].rule.category_id, id) == 0)
            return 1;
    return 0;
}

static size_t lang_category_count(const ll_language *lang) {
    size_t n = lang->grammar.n_categories;
    for (size_t i = 0; i < lang->n_native_rules; i++) {
        const char *id = lang->native_rules[i].rule.category_id;
        if (id && !lang_has_category(lang, id) && !category_seen_in_native_rules(lang, i, id))
            n++;
    }
    if (lang->spelling) {
        const char *id = lang->spelling->rule.category_id;
        if (id && !lang_has_category(lang, id) &&
            !category_seen_in_native_rules(lang, lang->n_native_rules, id))
            n++;
    }
    return n;
}

size_t ll_supported_language_count(void) {
    return sizeof(ll_language_loaders) / sizeof(ll_language_loaders[0]);
}

int ll_supported_language_info(size_t index, ll_language_info *out) {
    clear_last_error();
    int v = validate_struct(out, out ? out->struct_size : 0, out ? out->abi_version : 0,
                            sizeof(*out), "ll_language_info");
    if (v != LL_OK) return v;
    size_t count = ll_supported_language_count();
    if (index >= count) {
        set_last_error("language index %zu out of range (count %zu)", index, count);
        return LL_ERROR_INVALID_ARGUMENT;
    }
    const ll_language_loader *l = &ll_language_loaders[index];
    out->struct_size = sizeof(*out);
    out->abi_version = LL_ABI_VERSION;
    out->reserved = 0;
    out->code = l->code;
    out->name = l->name;
    out->locale = l->locale;
    out->data_dir = NULL;
    out->features = l->features;
    out->reserved2 = 0;
    out->rule_count = 0;
    out->category_count = 0;
    return LL_OK;
}

int ll_engine_language_count(const ll_engine *engine, size_t *count) {
    clear_last_error();
    if (!engine || !count) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    *count = engine->n_langs;
    return LL_OK;
}

int ll_engine_language_info(const ll_engine *engine, size_t index, ll_language_info *out) {
    clear_last_error();
    if (!engine) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int v = validate_struct(out, out ? out->struct_size : 0, out ? out->abi_version : 0,
                            sizeof(*out), "ll_language_info");
    if (v != LL_OK) return v;
    if (index >= engine->n_langs) {
        set_last_error("language index %zu out of range (count %zu)", index, engine->n_langs);
        return LL_ERROR_INVALID_ARGUMENT;
    }
    const ll_language *lang = &engine->langs[index];
    const ll_language_loader *l = find_loader(lang->code);
    out->struct_size = sizeof(*out);
    out->abi_version = LL_ABI_VERSION;
    out->reserved = 0;
    out->code = lang->code;
    out->name = lang->name ? lang->name : (l ? l->name : lang->code);
    out->locale = lang->locale ? lang->locale : (l ? l->locale : lang->code);
    out->data_dir = lang->data_dir;
    out->features = loaded_language_features(lang);
    out->reserved2 = 0;
    out->rule_count = lang_rule_count(lang);
    out->category_count = lang_category_count(lang);
    return LL_OK;
}

/* The strings of the catalogue live as long as the engine, so each one is
 * stored once however many times the list is made. */
static const char *engine_string(ll_engine *engine, const char *text) {
    for (size_t i = 0; i < engine->n_strings; i++)
        if (strcmp(engine->strings[i], text) == 0) return engine->strings[i];
    const char **strings =
        (const char **)realloc(engine->strings, (engine->n_strings + 1) * sizeof(*strings));
    if (!strings) return NULL;
    engine->strings = strings;
    char *copy = ll_arena_strdup(&engine->arena, text);
    if (copy) engine->strings[engine->n_strings++] = copy;
    return copy;
}

/* What ll_engine_load_language(engine, norm, NULL) would load. */
static int available_info(ll_engine *engine, const char *norm, ll_language_info *out) {
    ll_language_source source;
    int rc = find_language_source(engine, norm, NULL, &source);
    if (rc != LL_OK) return rc;
    char *dir = source.loader ? source.path : path_dirname(source.dict->aff_path);
    const char *locale = source.loader && strcmp(source.loader->code, norm) == 0 ? source.loader->locale : norm;
    memset(out, 0, sizeof(*out));
    out->struct_size = sizeof(*out);
    out->abi_version = LL_ABI_VERSION;
    out->code = engine_string(engine, norm);
    out->name = engine_string(engine, source.loader ? display_name(source.loader, norm) : norm);
    out->locale = engine_string(engine, locale);
    out->data_dir = dir ? engine_string(engine, dir) : NULL;
    out->features = source.loader ? source.loader->features : LL_FEATURE_SPELLING;
    if (source.loader && needs_hunspell(source.loader->code) && !ll_hunspell_available())
        out->features &= ~LL_FEATURE_SPELLING;
    free(dir);
    if (!out->code || !out->name || !out->locale || !out->data_dir) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    return LL_OK;
}

static int info_code_cmp(const void *a, const void *b) {
    return strcmp(((const ll_language_info *)a)->code, ((const ll_language_info *)b)->code);
}

static int make_catalogue(ll_engine *engine) {
    if (ensure_engine_dictionaries(engine) != 0) return -1;
    size_t n_loaders = ll_supported_language_count(), n = 0;
    size_t n_dicts = ll_hunspell_available() ? engine->system_dicts.n : 0;
    ll_language_info *list =
        (ll_language_info *)malloc((n_loaders + n_dicts) * sizeof(*list));
    if (!list) return -1;
    for (size_t i = 0; i < n_loaders + n_dicts; i++) {
        char *norm = i < n_loaders ? strdup(ll_language_loaders[i].code)
                                   : normalize_language_code(engine->system_dicts.items[i - n_loaders].code);
        int rc = norm ? LL_OK : LL_ERROR_OUT_OF_MEMORY;
        /* es-ES is the same as es; and es, without its pack, is es-ES. */
        ll_code_resolution res;
        if (rc == LL_OK) res = resolve_curated_norm(norm);
        if (rc == LL_OK) rc = available_info(engine, norm, &list[n]);
        if (rc == LL_OK) {
            int pack = (list[n].features & LL_FEATURE_GRAMMAR) != 0;
            int listed = i < n_loaders ? pack : !(pack && (res.exact || res.locale_match));
            for (size_t j = 0; listed && j < n; j++)
                if (strcmp(list[j].code, list[n].code) == 0) listed = 0;
            if (listed) n++;
        }
        free(norm);
        if (rc == LL_ERROR_OUT_OF_MEMORY) {
            free(list);
            return -1;
        }
    }
    qsort(list, n, sizeof(*list), info_code_cmp);
    free(engine->available);
    engine->available = list;
    engine->n_available = n;
    clear_last_error();
    return 0;
}

static void lock_catalogue(void) {
    call_once(&g_catalogue_lock_once, catalogue_lock_init);
    mtx_lock(&g_catalogue_lock);
}

int ll_engine_available_count(const ll_engine *engine, size_t *count) {
    clear_last_error();
    if (!engine || !count) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    lock_catalogue();
    int rc = make_catalogue((ll_engine *)engine); /* cache owned by the engine */
    *count = rc == 0 ? engine->n_available : 0;
    mtx_unlock(&g_catalogue_lock);
    if (rc != 0) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    return LL_OK;
}

int ll_engine_available_info(const ll_engine *engine, size_t index, ll_language_info *out) {
    clear_last_error();
    if (!engine) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int rc = validate_struct(out, out ? out->struct_size : 0, out ? out->abi_version : 0,
                             sizeof(*out), "ll_language_info");
    if (rc != LL_OK) return rc;
    lock_catalogue();
    if (!engine->available && make_catalogue((ll_engine *)engine) != 0) {
        set_last_error("out of memory");
        rc = LL_ERROR_OUT_OF_MEMORY;
    } else if (index >= engine->n_available) {
        set_last_error("language index %zu out of range (count %zu)", index, engine->n_available);
        rc = LL_ERROR_INVALID_ARGUMENT;
    } else {
        *out = engine->available[index];
    }
    mtx_unlock(&g_catalogue_lock);
    return rc;
}

int ll_engine_find_available(const ll_engine *engine, const char *lang_code, ll_language_info *out) {
    clear_last_error();
    if (!engine || !lang_code) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int rc = validate_struct(out, out ? out->struct_size : 0, out ? out->abi_version : 0,
                             sizeof(*out), "ll_language_info");
    if (rc != LL_OK) return rc;
    char *norm = normalize_language_code(lang_code);
    if (!norm) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    ll_language_info info;
    lock_catalogue();
    rc = available_info((ll_engine *)engine, norm, &info);
    mtx_unlock(&g_catalogue_lock);
    free(norm);
    if (rc == LL_OK) *out = info;
    return rc;
}

static void fill_rule_info(ll_rule_info *out, const ll_rule *r, int is_spelling) {
    size_t caller_size = out->struct_size;
    out->struct_size = sizeof(*out);
    out->abi_version = LL_ABI_VERSION;
    out->reserved = 0;
    out->id = r->id;
    out->full_id = r->full_id;
    out->name = r->name;
    out->category_id = r->category_id;
    out->category_name = r->category_name;
    out->type = r->type;
    out->url = r->url;
    out->filter_class = r->filter_class;
    out->unsupported = (r->unsupported && *r->unsupported) ? r->unsupported : NULL;
    out->default_off = r->default_off || r->goal_specific;
    out->is_spelling = is_spelling;
    out->is_regexp = r->is_regexp_rule;
    out->has_filter = r->has_filter;
    out->example_count = r->n_examples;
    if (caller_size >= offsetof(ll_rule_info, picky) + sizeof(int))
        out->picky = r->picky;
    if (caller_size >= offsetof(ll_rule_info, priority) + sizeof(int))
        out->priority = r->priority;
}

int ll_engine_rule_count(const ll_engine *engine, const char *lang_code, size_t *count) {
    clear_last_error();
    if (!engine || !lang_code || !count) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    ll_language *lang = find_lang(engine, lang_code);
    if (!lang || !lang->loaded) {
        set_not_loaded(lang, lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    *count = lang_rule_count(lang);
    return LL_OK;
}

int ll_engine_rule_info(const ll_engine *engine, const char *lang_code, size_t index,
                        ll_rule_info *out) {
    clear_last_error();
    if (!engine || !lang_code) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int v = validate_struct(out, out ? out->struct_size : 0, out ? out->abi_version : 0,
                            offsetof(ll_rule_info, picky), "ll_rule_info");
    if (v != LL_OK) return v;
    ll_language *lang = find_lang(engine, lang_code);
    if (!lang || !lang->loaded) {
        set_not_loaded(lang, lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    size_t nr = lang_rule_count(lang);
    if (index >= nr) {
        set_last_error("rule index %zu out of range (count %zu)", index, nr);
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (index < lang->grammar.n_rules) {
        fill_rule_info(out, &lang->grammar.rules[index], 0);
    } else if (index < lang->grammar.n_rules + lang->n_native_rules) {
        fill_rule_info(out, &lang->native_rules[index - lang->grammar.n_rules].rule, 0);
    } else {
        fill_rule_info(out, &lang->spelling->rule, 1);
    }
    return LL_OK;
}

int ll_engine_find_rule(const ll_engine *engine, const char *lang_code, const char *rule_id,
                        ll_rule_info *out) {
    clear_last_error();
    if (!engine || !lang_code || !rule_id) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int v = validate_struct(out, out ? out->struct_size : 0, out ? out->abi_version : 0,
                            offsetof(ll_rule_info, picky), "ll_rule_info");
    if (v != LL_OK) return v;
    ll_language *lang = find_lang(engine, lang_code);
    if (!lang || !lang->loaded) {
        set_not_loaded(lang, lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    for (size_t i = 0; i < lang->grammar.n_rules; i++) {
        ll_rule *r = &lang->grammar.rules[i];
        if ((r->id && strcmp(r->id, rule_id) == 0) ||
            (r->full_id && strcmp(r->full_id, rule_id) == 0)) {
            fill_rule_info(out, r, 0);
            return LL_OK;
        }
    }
    for (size_t i = 0; i < lang->n_native_rules; i++) {
        ll_rule *r = &lang->native_rules[i].rule;
        if ((r->id && strcmp(r->id, rule_id) == 0) ||
            (r->full_id && strcmp(r->full_id, rule_id) == 0)) {
            fill_rule_info(out, r, 0);
            return LL_OK;
        }
    }
    if (lang->spelling) {
        ll_rule *r = &lang->spelling->rule;
        if ((r->id && strcmp(r->id, rule_id) == 0) ||
            (r->full_id && strcmp(r->full_id, rule_id) == 0)) {
            fill_rule_info(out, r, 1);
            return LL_OK;
        }
    }
    set_last_error("rule not found: %s", rule_id);
    return LL_ERROR_NOT_FOUND;
}

static size_t category_rule_count(const ll_language *lang, const char *cat_id) {
    if (!cat_id) return 0;
    size_t n = 0;
    for (size_t i = 0; i < lang->grammar.n_rules; i++)
        if (lang->grammar.rules[i].category_id &&
            strcmp(lang->grammar.rules[i].category_id, cat_id) == 0)
            n++;
    for (size_t i = 0; i < lang->n_native_rules; i++)
        if (lang->native_rules[i].rule.category_id &&
            strcmp(lang->native_rules[i].rule.category_id, cat_id) == 0)
            n++;
    if (lang->spelling && lang->spelling->rule.category_id &&
        strcmp(lang->spelling->rule.category_id, cat_id) == 0)
        n++;
    return n;
}

int ll_engine_category_count(const ll_engine *engine, const char *lang_code, size_t *count) {
    clear_last_error();
    if (!engine || !lang_code || !count) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    ll_language *lang = find_lang(engine, lang_code);
    if (!lang || !lang->loaded) {
        set_not_loaded(lang, lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    *count = lang_category_count(lang);
    return LL_OK;
}

int ll_engine_category_info(const ll_engine *engine, const char *lang_code, size_t index,
                            ll_category_info *out) {
    clear_last_error();
    if (!engine || !lang_code) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int v = validate_struct(out, out ? out->struct_size : 0, out ? out->abi_version : 0,
                            sizeof(*out), "ll_category_info");
    if (v != LL_OK) return v;
    ll_language *lang = find_lang(engine, lang_code);
    if (!lang || !lang->loaded) {
        set_not_loaded(lang, lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    size_t nc = lang_category_count(lang);
    if (index >= nc) {
        set_last_error("category index %zu out of range (count %zu)", index, nc);
        return LL_ERROR_INVALID_ARGUMENT;
    }
    out->struct_size = sizeof(*out);
    out->abi_version = LL_ABI_VERSION;
    out->reserved = 0;
    if (index < lang->grammar.n_categories) {
        const ll_grammar_category *c = &lang->grammar.categories[index];
        out->id = c->id;
        out->name = c->name;
        out->type = c->type;
        out->default_off = c->default_off;
        out->rule_count = category_rule_count(lang, c->id);
        return LL_OK;
    }
    size_t extra = index - lang->grammar.n_categories;
    for (size_t i = 0; i < lang->n_native_rules; i++) {
        const ll_rule *r = &lang->native_rules[i].rule;
        const char *id = r->category_id;
        if (!id || lang_has_category(lang, id) || category_seen_in_native_rules(lang, i, id))
            continue;
        if (extra == 0) {
            out->id = r->category_id;
            out->name = r->category_name;
            out->type = r->type;
            out->default_off = 0;
            out->rule_count = category_rule_count(lang, r->category_id);
            return LL_OK;
        }
        extra--;
    }
    if (lang->spelling) {
        const ll_rule *sr = &lang->spelling->rule;
        out->id = sr->category_id;
        out->name = sr->category_name;
        out->type = sr->type;
        out->default_off = 0;
        out->rule_count = category_rule_count(lang, sr->category_id);
    }
    return LL_OK;
}

/* ------------------------------------------------------------------ */
/* Analysis pipeline                                                  */
/* ------------------------------------------------------------------ */

static int check_cancelled(const ll_check_options *opts) {
    return opts && opts->cancel && opts->cancel(opts->cancel_user_data);
}

int ll_analyze_text_internal(ll_language *lang, const char *text, const ll_check_options *opts,
                             ll_sentence_vec *out, char *err, size_t errsz) {
    memset(out, 0, sizeof(*out));
    ll_raw_token_vec raw = {0};
    if (ll_tokenize(lang, text, &raw) != 0) {
        ll_set_error(err, errsz, "tokenization failed");
        return -1;
    }
    size_t *starts = NULL, *counts = NULL, *tstarts = NULL, *tends = NULL, n_sent = 0;
    if (ll_split_sentences(lang, raw.items, raw.n, text, &starts, &counts, &tstarts, &tends,
                           &n_sent) != 0) {
        ll_raw_token_vec_free(&raw);
        ll_set_error(err, errsz, "sentence splitting failed");
        return -1;
    }
    for (size_t si = 0; si < n_sent; si++) {
        if (check_cancelled(opts)) {
            free(starts);
            free(counts);
            free(tstarts);
            free(tends);
            ll_raw_token_vec_free(&raw);
            return -2;
        }
        ll_sentence s;
        memset(&s, 0, sizeof(s));
        if (ll_build_sentence(lang, raw.items + starts[si], counts[si], text, tstarts[si],
                              tends[si], &s) != 0) {
            free(starts);
            free(counts);
            free(tstarts);
            free(tends);
            ll_raw_token_vec_free(&raw);
            ll_set_error(err, errsz, "sentence build failed");
            return -1;
        }
        if (lang && lang->ops && lang->ops->chunk_sentence)
            lang->ops->chunk_sentence(lang, &s);
        ll_disambiguate_sentence(&lang->disambig, &s, &lang->tagger, lang->grammar.has_raw_pos);
        if (lang->ops && lang->ops->post_chunk_sentence) lang->ops->post_chunk_sentence(lang, &s);
        if (ll_sentence_finish_pre(&s) != 0) {
            ll_sentence_free(&s);
            free(starts);
            free(counts);
            free(tstarts);
            free(tends);
            ll_raw_token_vec_free(&raw);
            ll_set_error(err, errsz, "out of memory");
            return -1;
        }
        if (out->n == out->cap) {
            size_t nc = out->cap ? out->cap * 2 : 4;
            ll_sentence *ni = (ll_sentence *)realloc(out->items, nc * sizeof(ll_sentence));
            if (!ni) {
                ll_sentence_free(&s);
                free(starts);
                free(counts);
                free(tstarts);
                free(tends);
                ll_raw_token_vec_free(&raw);
                ll_set_error(err, errsz, "out of memory");
                return -1;
            }
            out->items = ni;
            out->cap = nc;
        }
        out->items[out->n++] = s;
    }
    if (out->n > 0) {
        ll_sentence *ls = &out->items[out->n - 1];
        if (ls->n_tokens > 0) {
            ll_token *last = &ls->tokens[ls->n_tokens - 1];
            last->para_end = 1;
            ll_token_add_marker(last, "PARA_END");
            if (ls->n_pre_tokens == ls->n_tokens) {
                last = &ls->pre_tokens[ls->n_pre_tokens - 1];
                last->para_end = 1;
                ll_token_add_marker(last, "PARA_END");
            }
        }
    }
    free(starts);
    free(counts);
    free(tstarts);
    free(tends);
    ll_raw_token_vec_free(&raw);
    return 0;
}

int ll_analyze_single_sentence(ll_language *lang, const char *text, ll_sentence *out,
                               char *err, size_t errsz) {
    memset(out, 0, sizeof(*out));
    ll_raw_token_vec raw = {0};
    if (ll_tokenize(lang, text, &raw) != 0) {
        ll_set_error(err, errsz, "tokenization failed");
        return -1;
    }
    size_t len = text ? strlen(text) : 0;
    if (ll_build_sentence(lang, raw.items, raw.n, text ? text : "", 0, len, out) != 0) {
        ll_raw_token_vec_free(&raw);
        ll_set_error(err, errsz, "sentence build failed");
        return -1;
    }
    if (out->n_tokens > 0) {
        if (lang && lang->ops && lang->ops->chunk_sentence)
            lang->ops->chunk_sentence(lang, out);
        ll_disambiguate_sentence(&lang->disambig, out, &lang->tagger, lang->grammar.has_raw_pos);
        if (lang->ops && lang->ops->post_chunk_sentence) lang->ops->post_chunk_sentence(lang, out);
        if (ll_sentence_finish_pre(out) != 0) {
            ll_sentence_free(out);
            ll_raw_token_vec_free(&raw);
            ll_set_error(err, errsz, "out of memory");
            return -1;
        }
    }
    ll_raw_token_vec_free(&raw);
    return 0;
}

static void compute_line_col(const char *text, size_t offset, size_t *line, size_t *col) {
    size_t l = 1, c = 1;
    size_t i = 0, len = strlen(text);
    if (offset > len) offset = len;
    while (i < offset) {
        uint32_t cp;
        size_t n = ll_utf8_decode(text + i, &cp);
        if (n == 0) break;
        if (i + n > offset) break;
        if (cp == '\n') {
            l++;
            c = 1;
        } else {
            c++;
        }
        i += n;
    }
    *line = l;
    *col = c;
}

/* ------------------------------------------------------------------ */
/* Checking                                                           */
/* ------------------------------------------------------------------ */

void ll_check_options_init_sized(ll_check_options *opts, size_t struct_size) {
    if (!opts || struct_size < offsetof(ll_check_options, include_picky)) return;
    memset(opts, 0, struct_size);
    opts->struct_size = struct_size;
    opts->abi_version = LL_ABI_VERSION;
    opts->include_spelling = 1;
}

/* Programs compiled with 0.4 call this one, and their structure ends there. */
void (ll_check_options_init)(ll_check_options *opts) {
    ll_check_options_init_sized(opts, offsetof(ll_check_options, spans));
}

static int validate_check_options(const ll_check_options *opts) {
    if (!opts) return LL_OK;
    /* Older callers may pass the pre-include_picky size; accept it. */
    return validate_struct(opts, opts->struct_size, opts->abi_version,
                           offsetof(ll_check_options, include_picky), "ll_check_options");
}

static int opts_include_picky(const ll_check_options *opts) {
    if (!opts) return 0;
    if (opts->struct_size < offsetof(ll_check_options, include_picky) + sizeof(int)) return 0;
    return opts->include_picky != 0;
}

static int opts_keep_overlapping_matches(const ll_check_options *opts) {
    if (!opts) return 0;
    if (opts->struct_size < offsetof(ll_check_options, keep_overlapping_matches) + sizeof(int))
        return 0;
    return opts->keep_overlapping_matches != 0;
}

static size_t opts_span_count(const ll_check_options *opts) {
    if (!opts || opts->struct_size < offsetof(ll_check_options, span_size) + sizeof(size_t)) return 0;
    return opts->span_count;
}

static int text_starts_with(const char *s, const char *prefix) {
    return s && prefix && strncmp(s, prefix, strlen(prefix)) == 0;
}

static int text_ends_with(const char *s, const char *suffix) {
    if (!s || !suffix) return 0;
    size_t ls = strlen(s), lf = strlen(suffix);
    return ls >= lf && memcmp(s + ls - lf, suffix, lf) == 0;
}

/* Java String.length() semantics for a UTF-8 slice, only need > 2. */
static int utf16_length_gt2(const char *s, size_t len) {
    size_t units = 0, i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t n = ll_utf8_decode(s + i, &cp);
        if (n == 0 || i + n > len) {
            n = 1;
            cp = 0;
        }
        units += cp > 0xFFFF ? 2 : 1;
        if (units > 2) return 1;
        i += n;
    }
    return 0;
}

/* English.filterRuleMatches (LanguageDependentRuleMatchFilter):
 * adjust suggestions for matches starting with ' or n't, then dedupe. */
static int english_filter_suggestions(ll_result *res, const ll_rule_match *rm, const char *text,
                                      const ll_check_options *opts, ll_match *m) {
    if (rm->n_suggestions == 0) return 0;
    const char *orig = text + rm->from;
    size_t orig_len = rm->to - rm->from;
    int orig_apos = orig_len > 0 && orig[0] == '\'';
    int orig_nt = orig_len >= 3 && memcmp(orig, "n't", 3) == 0;
    int long_enough = utf16_length_gt2(orig, orig_len);
    const char **sug = (const char **)ll_arena_alloc(&res->arena,
                                                      rm->n_suggestions * sizeof(char *));
    if (!sug) return -1;
    size_t out_n = 0;
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        const char *repl = rm->suggestions[i] ? rm->suggestions[i] : "";
        const char *val = repl;
        int prepend_space = 0;
        if (long_enough) {
            if (orig_apos && !text_starts_with(repl, "'") &&
                !text_starts_with(repl, "\xE2\x80\x99") && !text_starts_with(repl, " "))
                prepend_space = 1;
            if (orig_nt && !text_starts_with(repl, "n't") &&
                !text_starts_with(repl, "n\xE2\x80\x99t"))
                prepend_space = 1;
        }
        char *alloc = NULL;
        if (prepend_space) {
            size_t l = strlen(repl);
            alloc = (char *)ll_arena_alloc(&res->arena, l + 2);
            if (!alloc) return -1;
            alloc[0] = ' ';
            memcpy(alloc + 1, repl, l + 1);
            val = alloc;
        } else {
            val = ll_arena_strdup(&res->arena, repl);
            if (!val) return -1;
        }
        int dup = 0;
        for (size_t k = 0; k < out_n; k++) {
            if (strcmp(sug[k], val) == 0) {
                dup = 1;
                break;
            }
        }
        if (dup) continue;
        sug[out_n++] = val;
        if (opts && opts->max_suggestions > 0 && out_n >= opts->max_suggestions) break;
    }
    if (out_n > 0) {
        m->suggestions = sug;
        m->suggestion_count = out_n;
    }
    return 0;
}

/* The messages of some Java rules mark the suggestion as the XML rules do. */
static void strip_suggestion_tags(char *s) {
    static const char *const tags[] = {"<suggestion>", "</suggestion>"};
    for (size_t i = 0; i < 2; i++) {
        size_t n = strlen(tags[i]);
        for (char *p = s; (p = strstr(p, tags[i])) != NULL;) memmove(p, p + n, strlen(p + n) + 1);
    }
}

static int match_respects_spans(const ll_span_map *spans, const ll_language *lang, const ll_rule_match *rm) {
    if (ll_span_map_touches(spans, rm->from, rm->to)) return 0;
    for (size_t i = 0; i < rm->n_suggestions; i++)
        if (ll_span_map_has_object(spans, rm->suggestions[i])) return 0;
    /* "$n$-th": the rest of a word is not a word */
    return !(lang->spelling && rm->rule == &lang->spelling->rule && ll_span_map_joined(spans, rm->from, rm->to));
}

/* When a suggestion already places an opening question/exclamation mark
 * inside the corrected phrase, a mark directly before the match would be
 * duplicated when applying it ("¿Hola, cómo estás?" -> "Hola, ¿cómo estás?").
 * Include that mark in the replaced span. */
static void adjust_leading_opening_sign(ll_rule_match *rm, const char *text) {
    if (!rm || !text || rm->from < 2 || rm->n_suggestions == 0 || !rm->suggestions) return;
    unsigned char c0 = (unsigned char)text[rm->from - 2];
    unsigned char c1 = (unsigned char)text[rm->from - 1];
    const char *sign;
    if (c0 == 0xC2 && c1 == 0xBF) sign = "¿";
    else if (c0 == 0xC2 && c1 == 0xA1) sign = "¡";
    else return;
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        const char *s = rm->suggestions[i];
        if (!s || !strstr(s, sign)) return;
    }
    rm->from -= 2;
}

static int result_add_match(ll_result *res, const ll_language *lang, const ll_rule_match *rm,
                            const char *text, const ll_check_options *opts) {
    ll_rule_match adjusted_rm = *rm;
    adjust_leading_opening_sign(&adjusted_rm, text);
    rm = &adjusted_rm;
    if (res->spans && !match_respects_spans(res->spans, lang, rm)) return 0;
    if (res->n_matches == res->cap_matches) {
        size_t nc = res->cap_matches ? res->cap_matches * 2 : 16;
        ll_match *ni = (ll_match *)realloc(res->matches, nc * sizeof(ll_match));
        if (!ni) return -1;
        res->matches = ni;
        const ll_rule **nr = (const ll_rule **)realloc(res->match_rules, nc * sizeof(*nr));
        if (!nr) return -1;
        res->match_rules = nr;
        res->cap_matches = nc;
    }
    const ll_rule *rule = rm->rule;
    if (rm->rule_id && !rm->rule_id_is_label) {
        /* SpecificIdRule: priorities and overlaps see the specific id. */
        ll_rule *own = (ll_rule *)ll_arena_alloc(&res->arena, sizeof(*own));
        if (!own) return -1;
        *own = *rm->rule;
        own->id = ll_arena_strdup(&res->arena, rm->rule_id);
        if (!own->id) return -1;
        own->priority = 0;
        rule = own;
    }
    ll_match *m = &res->matches[res->n_matches];
    res->match_rules[res->n_matches] = rule;
    res->n_matches++;
    memset(m, 0, sizeof(*m));
    m->struct_size = sizeof(*m);
    m->abi_version = LL_ABI_VERSION;
    m->rule_id = ll_arena_strdup(&res->arena, rm->rule_id ? rm->rule_id : rm->rule->full_id);
    m->rule_name = ll_arena_strdup(&res->arena, rm->rule->name);
    m->category_id = ll_arena_strdup(&res->arena, rm->rule->category_id);
    m->category_name = ll_arena_strdup(&res->arena, rm->rule->category_name);
    const char *url = rm->url ? rm->url : rm->rule->url;
    m->rule_url = url ? ll_arena_strdup(&res->arena, url) : NULL;
    m->type = ll_arena_strdup(&res->arena, rm->rule->type);
    m->message = ll_arena_strdup(&res->arena, rm->message);
    if (m->message) strip_suggestion_tags((char *)m->message);
    m->short_message = ll_arena_strdup(&res->arena, rm->short_message);
    m->from = rm->from;
    m->to = rm->to;
    m->is_spelling = lang && lang->spelling && rm->rule == &lang->spelling->rule;
    compute_line_col(text, rm->from, &m->line, &m->column);
    int is_english = lang && lang->code && strncmp(lang->code, "en", 2) == 0;
    if (is_english) {
        if (english_filter_suggestions(res, rm, text, opts, m) != 0) return -1;
        const char *rid = rm->rule_id ? rm->rule_id : (rm->rule->full_id ? rm->rule->full_id : rm->rule->id);
        if (rid && text_starts_with(rid, "EN_SIMPLE_REPLACE") &&
            (text_ends_with(rid, "GRAMME") || text_ends_with(rid, "GRAMMES")))
            m->type = ll_arena_strdup(&res->arena, "locale-violation");
    } else {
        size_t n_sug = rm->n_suggestions;
        int filtered_later = lang && lang->ops && lang->ops->filter_matches;
        if (opts && opts->max_suggestions > 0 && n_sug > opts->max_suggestions && !filtered_later)
            n_sug = opts->max_suggestions;
        if (n_sug > 0) {
            const char **sug = (const char **)ll_arena_alloc(&res->arena, n_sug * sizeof(char *));
            if (!sug) return -1;
            /* SwissGerman.filterRuleMatches() */
            int swiss = lang && strcmp(ll_language_variant(lang), "de-CH") == 0;
            for (size_t i = 0; i < n_sug; i++) {
                char *no_eszett = swiss ? ll_str_replace_all(rm->suggestions[i], "ß", "ss") : NULL;
                sug[i] = ll_arena_strdup(&res->arena, no_eszett ? no_eszett : rm->suggestions[i]);
                free(no_eszett);
            }
            m->suggestions = sug;
            m->suggestion_count = n_sug;
        }
    }
    return 0;
}

static int rule_id_in_list(const ll_rule *r, const char *const *list, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (!list[i]) continue;
        if ((r->id && strcmp(list[i], r->id) == 0) ||
            (r->full_id && strcmp(list[i], r->full_id) == 0))
            return 1;
    }
    return 0;
}

static int rule_category_in_list(const ll_rule *r, const char *const *list, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (!list[i]) continue;
        if ((r->category_id && strcmp(list[i], r->category_id) == 0) ||
            (r->category_name && strcmp(list[i], r->category_name) == 0))
            return 1;
    }
    return 0;
}

static int rule_selected(const ll_rule *r, ll_language *lang, const ll_check_options *opts) {
    if (!r) return 0;
    if (opts && opts->only_rule_full_id && *opts->only_rule_full_id)
        return strcmp(r->full_id, opts->only_rule_full_id) == 0;
    if (r->unsupported && *r->unsupported) return 0;
    if (r->has_filter && !ll_filter_is_supported(lang, r->filter_class) &&
        !(opts && opts->include_filtered))
        return 0;
    if ((r->default_off || r->goal_specific) && !(opts && opts->include_disabled)) return 0;
    if (r->picky && !opts_include_picky(opts)) return 0;
    if (opts) {
        if (opts->rules && opts->rule_count > 0 && !rule_id_in_list(r, opts->rules, opts->rule_count))
            return 0;
        if (opts->exclude_rules && opts->exclude_rule_count > 0 &&
            rule_id_in_list(r, opts->exclude_rules, opts->exclude_rule_count))
            return 0;
        if (opts->categories && opts->category_count > 0 &&
            !rule_category_in_list(r, opts->categories, opts->category_count))
            return 0;
        if (opts->exclude_categories && opts->exclude_category_count > 0 &&
            rule_category_in_list(r, opts->exclude_categories, opts->exclude_category_count))
            return 0;
    }
    return 1;
}

/* Java: s1.indexOf("\n") > 0 && s2.indexOf("\n") > 0 and
 * s2.split("\n")[1].equals(s1.split("\n")[0]). */
static int newline_merge_suggestions(const char *s1, const char *s2) {
    const char *n1 = strchr(s1, '\n');
    const char *n2 = strchr(s2, '\n');
    if (!n1 || n1 == s1 || !n2 || n2 == s2) return 0;
    size_t l1 = (size_t)(n1 - s1);
    const char *p2 = n2 + 1;
    const char *n2b = strchr(p2, '\n');
    size_t l2 = n2b ? (size_t)(n2b - p2) : strlen(p2);
    return l2 == l1 && l2 > 0 && memcmp(p2, s1, l1) == 0;
}

/* Stable merge sort by from position (RuleMatch.compareTo only compares from). */
static int sort_matches_by_from(ll_result *res) {
    size_t n = res->n_matches;
    if (n < 2) return 0;
    ll_match *tmpm = (ll_match *)malloc(n * sizeof(ll_match));
    const ll_rule **tmpr = (const ll_rule **)malloc(n * sizeof(*tmpr));
    if (!tmpm || !tmpr) {
        free(tmpm);
        free(tmpr);
        return -1;
    }
    ll_match *srcm = res->matches, *dstm = tmpm;
    const ll_rule **srcr = res->match_rules, **dstr = tmpr;
    for (size_t width = 1; width < n; width *= 2) {
        for (size_t i = 0; i < n; i += 2 * width) {
            size_t mid = i + width < n ? i + width : n;
            size_t end = i + 2 * width < n ? i + 2 * width : n;
            size_t a = i, b = mid, k = i;
            while (a < mid && b < end) {
                if (srcm[a].from <= srcm[b].from) {
                    dstm[k] = srcm[a];
                    dstr[k] = srcr[a];
                    a++;
                } else {
                    dstm[k] = srcm[b];
                    dstr[k] = srcr[b];
                    b++;
                }
                k++;
            }
            while (a < mid) {
                dstm[k] = srcm[a];
                dstr[k] = srcr[a];
                a++;
                k++;
            }
            while (b < end) {
                dstm[k] = srcm[b];
                dstr[k] = srcr[b];
                b++;
                k++;
            }
        }
        ll_match *tm = srcm;
        srcm = dstm;
        dstm = tm;
        const ll_rule **tr = srcr;
        srcr = dstr;
        dstr = tr;
    }
    if (srcm != res->matches) {
        memcpy(res->matches, srcm, n * sizeof(ll_match));
        memcpy(res->match_rules, srcr, n * sizeof(*srcr));
    }
    free(tmpm);
    free(tmpr);
    return 0;
}

/* SameRuleGroupFilter: for overlapping matches of the same base rule id,
 * keep the first in from-sorted order. */
static void filter_same_rule_group(ll_result *res) {
    size_t n = res->n_matches, out = 0, i = 0;
    while (i < n) {
        const ll_match *m = &res->matches[i];
        const ll_rule *mr = res->match_rules[i];
        size_t j = i;
        while (j + 1 < n) {
            const ll_match *nx = &res->matches[j + 1];
            const ll_rule *nr = res->match_rules[j + 1];
            int overlaps = m->from <= nx->to && m->to >= nx->from;
            int same = mr && nr && mr->id && nr->id && strcmp(mr->id, nr->id) == 0;
            if (!(overlaps && same)) break;
            j++;
        }
        if (out != i) {
            res->matches[out] = res->matches[i];
            res->match_rules[out] = res->match_rules[i];
        }
        out++;
        i = j + 1;
    }
    res->n_matches = out;
}

static long long match_filter_priority(const ll_language *lang, const ll_rule *r) {
    long long p = ll_rule_priority(lang, r);
    if (r && r->picky && p != -2147483648LL) p -= 2147473648LL;
    return p;
}

/* CleanOverlappingFilter (LanguageTool 6.8). */
static int rule_in_errors_corrected_all_at_once(const ll_rule *r) {
    if (!r || !r->id) return 0;
    static const char *const ids[] = {
        "FALSCHES_ANFUEHRUNGSZEICHEN",
        "TYPOGRAFISCHE_ANFUEHRUNGSZEICHEN",
        "TYPOGRAFISCHE_ANFUEHRUNGSZEICHEN_CH",
        "TYPOGRAFISCHE_ANFUEHRUNGSZEICHEN_2",
        "TYPOGRAFISCHE_APOSTROPHE",
        "EN_QUOTES",
        "WRONG_APOSTROPHE",
        "PARAGRAF_LEERZEICHEN",
        "CONSISTENCYRULE_JE_F",
        "CONSISTENCYRULE_JE_M",
        "COMILLAS_TIPOGRAFICAS",
        "COMETES_TIPOGRAFIQUES",
        "TYPOGRAFISCHE_AANHALINGSTEKENS",
        "PT_SMART_QUOTES",
        "GL_SMART_QUOTES"
    };
    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
        if (strcmp(r->id, ids[i]) == 0) return 1;
    return 0;
}

static int filtered_letters_digits_equal(const char *a, const char *b, size_t blen) {
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    const unsigned char *eb = pb + blen;
    while (*pa || pb < eb) {
        while (*pa) {
            uint32_t cp = 0;
            size_t n = ll_utf8_decode((const char *)pa, &cp);
            if (!n) break;
            if (ll_utf8_is_letter(cp) || ll_utf8_is_digit(cp)) break;
            pa += n;
        }
        while (pb < eb) {
            char tmp[8];
            size_t avail = (size_t)(eb - pb);
            size_t take = avail < sizeof(tmp) - 1 ? avail : sizeof(tmp) - 1;
            memcpy(tmp, pb, take);
            tmp[take] = '\0';
            uint32_t cp = 0;
            size_t n = ll_utf8_decode(tmp, &cp);
            if (!n) { pb++; continue; }
            if (ll_utf8_is_letter(cp) || ll_utf8_is_digit(cp)) break;
            pb += n;
        }
        if (!*pa && pb >= eb) return 1;
        if (!*pa || pb >= eb) return 0;
        uint32_t cpa = 0, cpb = 0;
        size_t na = ll_utf8_decode((const char *)pa, &cpa);
        char tmp[8];
        size_t avail = (size_t)(eb - pb);
        size_t take = avail < sizeof(tmp) - 1 ? avail : sizeof(tmp) - 1;
        memcpy(tmp, pb, take);
        tmp[take] = '\0';
        size_t nb = ll_utf8_decode(tmp, &cpb);
        if (!na || !nb || cpa != cpb) return 0;
        pa += na;
        pb += nb;
    }
    return 1;
}

static int match_is_punctuation_only_change(const ll_match *m, const char *text) {
    if (!m || !text || m->suggestion_count == 0 || !m->suggestions || !m->suggestions[0])
        return 0;
    const char *replacement = m->suggestions[0];
    if (!replacement) return 0;
    size_t tlen = strlen(text);
    if (m->from > m->to || m->to > tlen) return 0;
    size_t olen = m->to - m->from;
    if (strlen(replacement) == olen && memcmp(replacement, text + m->from, olen) == 0)
        return 0;
    return filtered_letters_digits_equal(replacement, text + m->from, olen);
}

/* String.length() of n bytes of UTF-8. */
static size_t utf16_length(const char *s, size_t n) {
    size_t units = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        units += (c & 0xC0) != 0x80;
        units += c >= 0xF0;
    }
    return units;
}

static void filter_overlapping(ll_result *res, const ll_language *lang, const char *text) {
    size_t n = res->n_matches, out = 0;
    size_t prev = (size_t)-1;
    for (size_t i = 0; i < n; i++) {
        if (prev == (size_t)-1) {
            prev = i;
            continue;
        }
        const ll_match *m = &res->matches[i];
        const ll_match *p = &res->matches[prev];
        int is_comma = 0;
        if (m->suggestion_count > 0 && p->suggestion_count > 0) {
            const char *s1 = m->suggestions[0];
            const char *s2 = p->suggestions[0];
            if (s1 && s2) {
                if (m->from == p->to && text_ends_with(s2, ",") && text_starts_with(s1, ","))
                    is_comma = 1;
                if (!is_comma && m->from == p->to + 1 &&
                    newline_merge_suggestions(s1, s2))
                    is_comma = 1;
            }
        }
        if (m->from >= p->to && !is_comma) {
            if (out != prev) {
                res->matches[out] = res->matches[prev];
                res->match_rules[out] = res->match_rules[prev];
            }
            out++;
            prev = i;
        } else {
            long long prio_m = match_filter_priority(lang, res->match_rules[i]);
            long long prio_p = match_filter_priority(lang, res->match_rules[prev]);
            if (match_is_punctuation_only_change(m, text) &&
                match_is_punctuation_only_change(p, text)) {
                int inc_m = rule_in_errors_corrected_all_at_once(res->match_rules[i]);
                int inc_p = rule_in_errors_corrected_all_at_once(res->match_rules[prev]);
                if (inc_m != inc_p) {
                    if (inc_m && prio_m < prio_p) prio_m = prio_p + 1;
                    else if (!inc_m && prio_p < prio_m) prio_p = prio_m + 1;
                }
            }
            if (prio_m == prio_p) {
                prio_m = (long long)utf16_length(text + m->from, m->to - m->from);
                prio_p = (long long)utf16_length(text + p->from, p->to - p->from);
            }
            if (prio_m == prio_p) prio_m++;
            if (prio_m > prio_p) prev = i;
        }
    }
    if (prev != (size_t)-1) {
        if (out != prev) {
            res->matches[out] = res->matches[prev];
            res->match_rules[out] = res->match_rules[prev];
        }
        out++;
    }
    res->n_matches = out;
}

/* Returns 0 ok, -1 OOM, -2 cancelled. */
static int append_matches(ll_result *res, const ll_language *lang, ll_rule_match_vec *rms,
                          const char *text, const ll_check_options *opts) {
    for (size_t mi = 0; mi < rms->n; mi++) {
        if (result_add_match(res, lang, &rms->items[mi], text, opts) != 0) return -1;
    }
    return 0;
}

/* Native (Java-style) rules run first, in registration order, matching
 * LanguageTool's active-rule order. Text-level rules are evaluated once over
 * all sentences at their position in the native rule list. */
static int run_native_rules(ll_language *lang, ll_sentence *sentences, size_t n_sentences,
                            const char *text, const ll_check_options *opts, ll_result *res) {
    for (size_t ni = 0; ni < lang->n_native_rules; ni++) {
        ll_native_rule *nr = &lang->native_rules[ni];
        if (!rule_selected(&nr->rule, lang, opts)) continue;
        if (nr->text_match) {
            if (check_cancelled(opts)) return -2;
            ll_rule_match_vec rms = {0};
            if (nr->text_match(lang, &nr->rule, text, sentences, n_sentences, &rms) != 0) {
                ll_rule_match_vec_free(&rms);
                return -1;
            }
            int rc = append_matches(res, lang, &rms, text, opts);
            ll_rule_match_vec_free(&rms);
            if (rc != 0) return -1;
        } else {
            for (size_t si = 0; si < n_sentences; si++) {
                if (check_cancelled(opts)) return -2;
                ll_rule_match_vec rms = {0};
                if (nr->match(lang, &nr->rule, sentences[si].tokens, sentences[si].n_tokens,
                              text, &rms) != 0) {
                    ll_rule_match_vec_free(&rms);
                    return -1;
                }
                int rc = append_matches(res, lang, &rms, text, opts);
                ll_rule_match_vec_free(&rms);
                if (rc != 0) return -1;
            }
        }
    }
    return 0;
}

static int run_spelling_sentence(ll_language *lang, ll_sentence *s, const char *text,
                                 const ll_check_options *opts, ll_result *res) {
    ll_rule *spelling_rule = ll_spelling_rule_get(lang);
    if (!spelling_rule || (opts && !opts->include_spelling) ||
        !rule_selected(spelling_rule, lang, opts))
        return 0;
    if (check_cancelled(opts)) return -2;
    ll_rule_match_vec rms = {0};
    ll_spelling_match_sentence(lang, s->tokens, s->n_tokens, text, &rms);
    int rc = append_matches(res, lang, &rms, text, opts);
    ll_rule_match_vec_free(&rms);
    return rc != 0 ? -1 : 0;
}

void ll_grammar_set_repetition_short(ll_grammar *g, ll_arena *arena, const char *text) {
    if (!g || !arena || !text) return;
    for (size_t i = 0; i < g->n_rules; i++) {
        ll_rule *r = &g->rules[i];
        if (r->min_prev_matches <= 0 || r->short_msg.n_items > 0) continue;
        ll_tpl_item *it = (ll_tpl_item *)ll_arena_alloc(arena, sizeof(ll_tpl_item));
        if (!it) continue;
        memset(it, 0, sizeof(*it));
        it->kind = LL_TPL_TEXT;
        it->text = ll_arena_strdup(arena, text);
        r->short_msg.items = it;
        r->short_msg.n_items = 1;
    }
}

static void rm_vec_stable_sort_by_from(ll_rule_match_vec *v) {
    for (size_t i = 1; i < v->n; i++) {
        ll_rule_match key = v->items[i];
        size_t j = i;
        while (j > 0 && v->items[j - 1].from > key.from) {
            v->items[j] = v->items[j - 1];
            j--;
        }
        v->items[j] = key;
    }
}

/* LanguageTool RepeatedPatternRuleTransformer: rules with min_prev_matches > 0
 * are grouped by base rule id and behave as a text-level rule over all
 * sentences. Per sentence, wrapped rules are matched, sorted and filtered by
 * SameRuleGroupFilter; across sentences, a match is only reported when at
 * least min_prev_matches earlier matches occurred and the distance over the
 * last min_prev_matches matches is strictly below distance_tokens (default
 * 60 * min_prev_matches). */
static int run_repeated_rules(ll_language *lang, ll_sentence *sentences, size_t n_sentences,
                              const char *text, const ll_check_options *opts, ll_result *res) {
    size_t nr = lang->grammar.n_rules;
    for (size_t ri = 0; ri < nr; ri++) {
        ll_rule *first = &lang->grammar.rules[ri];
        if (first->min_prev_matches <= 0 || !first->id) continue;
        int earlier = 0;
        for (size_t k = 0; k < ri; k++) {
            ll_rule *prev = &lang->grammar.rules[k];
            if (prev->min_prev_matches > 0 && prev->id && strcmp(prev->id, first->id) == 0) {
                earlier = 1;
                break;
            }
        }
        if (earlier) continue;
        int any_selected = 0;
        for (size_t k = ri; k < nr; k++) {
            ll_rule *r = &lang->grammar.rules[k];
            if (r->min_prev_matches > 0 && r->id && strcmp(r->id, first->id) == 0 &&
                rule_selected(r, lang, opts)) {
                any_selected = 1;
                break;
            }
        }
        if (!any_selected) continue;
        long long prev_from_token = 0;
        int prev_matches = 0;
        long long offset_tokens = 0;
        long *distances = NULL;
        size_t n_dist = 0, cap_dist = 0;
        int oom = 0;
        for (size_t si = 0; si < n_sentences && !oom; si++) {
            if (check_cancelled(opts)) {
                free(distances);
                return -2;
            }
            ll_sentence *s = &sentences[si];
            ll_rule_match_vec sm = {0};
            for (size_t k = ri; k < nr; k++) {
                ll_rule *r = &lang->grammar.rules[k];
                if (r->min_prev_matches <= 0 || !r->id || strcmp(r->id, first->id) != 0) continue;
                if (!rule_selected(r, lang, opts)) continue;
                ll_rule_match_vec rms = {0};
                ll_rule_match_sentence_ex(r, s->tokens, s->n_tokens, s->pre_tokens,
                                          s->n_pre_tokens, text, lang, &rms);
                size_t mi = 0;
                for (; mi < rms.n; mi++) {
                    if (sm.n == sm.cap) {
                        size_t nc = sm.cap ? sm.cap * 2 : 8;
                        ll_rule_match *ni = (ll_rule_match *)realloc(sm.items, nc * sizeof(*ni));
                        if (!ni) { oom = 1; break; }
                        sm.items = ni;
                        sm.cap = nc;
                    }
                    sm.items[sm.n++] = rms.items[mi];
                }
                if (oom) {
                    for (size_t k2 = mi; k2 < rms.n; k2++)
                        ll_rule_match_free_one(&rms.items[k2]);
                }
                free(rms.items);
                if (oom) break;
            }
            if (oom) {
                for (size_t mi = 0; mi < sm.n; mi++) ll_rule_match_free_one(&sm.items[mi]);
                free(sm.items);
                free(distances);
                return -1;
            }
            if (sm.n > 1) {
                rm_vec_stable_sort_by_from(&sm);
                size_t w = 0, i = 0;
                while (i < sm.n) {
                    ll_rule_match *m = &sm.items[i];
                    if (w != i) sm.items[w] = sm.items[i];
                    w++;
                    size_t j = i + 1;
                    while (j < sm.n && m->from <= sm.items[j].to && m->to >= sm.items[j].from) {
                        ll_rule_match_free_one(&sm.items[j]);
                        j++;
                    }
                    i = j;
                }
                sm.n = w;
            }
            size_t processed = 0;
            while (processed < sm.n) {
                ll_rule_match *m = &sm.items[processed];
                long long from_token = 0;
                while (from_token < (long long)s->n_tokens &&
                       s->tokens[from_token].start < m->from)
                    from_token++;
                from_token += offset_tokens;
                ll_rule *mr = m->rule;
                int min_prev = mr->min_prev_matches > 0 ? mr->min_prev_matches : 1;
                int max_distance = mr->distance_tokens;
                if (max_distance < 1) max_distance = 60 * min_prev;
                if (n_dist == cap_dist) {
                    size_t nc = cap_dist ? cap_dist * 2 : 16;
                    long *nd = (long *)realloc(distances, nc * sizeof(long));
                    if (!nd) { oom = 1; break; }
                    distances = nd;
                    cap_dist = nc;
                }
                distances[n_dist++] = (long)(from_token - prev_from_token);
                int keep = 0;
                if (prev_matches >= min_prev) {
                    long long sum = 0;
                    size_t cnt = 0;
                    while (cnt < (size_t)min_prev && cnt < n_dist) {
                        sum += distances[n_dist - 1 - cnt];
                        cnt++;
                    }
                    keep = sum < max_distance;
                }
                if (keep) {
                    if (result_add_match(res, lang, m, text, opts) != 0) {
                        ll_rule_match_free_one(m);
                        processed++;
                        oom = 1;
                        break;
                    }
                }
                ll_rule_match_free_one(m);
                processed++;
                prev_from_token = from_token;
                prev_matches++;
            }
            for (size_t mi = processed; mi < sm.n; mi++)
                ll_rule_match_free_one(&sm.items[mi]);
            free(sm.items);
            if (oom) {
                free(distances);
                return -1;
            }
            if (s->n_tokens > 0) offset_tokens += (long long)(s->n_tokens - 1);
        }
        free(distances);
        if (oom) return -1;
    }
    return 0;
}

/* Grammar and spelling rules. Spelling runs before grammar for Spanish,
 * Italian, Slovak and Romanian, and after grammar for English, mirroring
 * LanguageTool's active rule order. */
static int run_grammar_rules(ll_language *lang, ll_sentence *sentences, size_t n_sentences,
                             const char *text, const ll_check_options *opts, ll_result *res);

/* Where LanguageTool lists the spelling rule. The last of several overlapping
 * matches with the same priority and length wins, so the order matters. */
typedef enum { SPELLING_FIRST, SPELLING_AFTER_NATIVE, SPELLING_LAST } spelling_order;

static spelling_order spelling_order_of(const ll_language *lang) {
    const char *code = ll_language_variant(lang);
    if (strncmp(code, "en", 2) == 0) return SPELLING_LAST;
    if (strncmp(code, "de", 2) == 0 || strcmp(code, "sk") == 0) return SPELLING_AFTER_NATIVE;
    return SPELLING_FIRST;
}

/* Native, spelling and grammar rules. */
static int run_all_rules(ll_language *lang, ll_sentence *sentences, size_t n_sentences, const char *text,
                         const ll_check_options *opts, ll_result *res) {
    int rc = 0;
    if (spelling_order_of(lang) == SPELLING_FIRST)
        for (size_t i = 0; i < n_sentences && rc == 0; i++)
            rc = run_spelling_sentence(lang, &sentences[i], text, opts, res);
    if (rc == 0) rc = run_native_rules(lang, sentences, n_sentences, text, opts, res);
    if (rc == 0) rc = run_grammar_rules(lang, sentences, n_sentences, text, opts, res);
    return rc;
}

static int run_grammar_rules(ll_language *lang, ll_sentence *sentences, size_t n_sentences,
                             const char *text, const ll_check_options *opts, ll_result *res) {
    spelling_order order = spelling_order_of(lang);
    size_t nr = lang->grammar.n_rules;
    for (size_t si = 0; si < n_sentences; si++) {
        if (check_cancelled(opts)) return -2;
        ll_sentence *s = &sentences[si];
        if (order == SPELLING_AFTER_NATIVE) {
            int rc = run_spelling_sentence(lang, s, text, opts, res);
            if (rc != 0) return rc;
        }
        uint8_t *run = NULL;
        uint64_t *masks = NULL;
        size_t mask_words = 0;
        if (nr > 0) {
            run = (uint8_t *)calloc(nr, 1);
            if (!run) return -1;
            if (lang->rule_index) {
                mask_words = (s->n_tokens + 63) / 64;
                if (mask_words > 0 && nr <= (size_t)-1 / mask_words / sizeof(uint64_t))
                    masks = (uint64_t *)calloc(nr * mask_words, sizeof(uint64_t));
                ll_rule_index_mark_masks(lang, s, run, masks, mask_words);
            } else {
                memset(run, 1, nr);
            }
        }
        for (size_t ri = 0; ri < nr; ri++) {
            if (run && !run[ri]) continue;
            ll_rule *r = &lang->grammar.rules[ri];
            if (r->min_prev_matches > 0) continue;
            if (!rule_selected(r, lang, opts)) continue;
            if (check_cancelled(opts)) {
                free(masks);
                free(run);
                return -2;
            }
            ll_rule_match_vec rms = {0};
            const uint64_t *mask = NULL;
            size_t mwords = 0;
            if (masks && lang->rule_index && !ll_rule_index_rule_always(lang, ri)) {
                mask = masks + ri * mask_words;
                mwords = mask_words;
            }
            ll_rule_match_sentence_ex_masked(r, s->tokens, s->n_tokens, s->pre_tokens,
                                             s->n_pre_tokens, text, lang, &rms, mask, mwords);
            int rc = append_matches(res, lang, &rms, text, opts);
            ll_rule_match_vec_free(&rms);
            if (rc != 0) {
                free(masks);
                free(run);
                return -1;
            }
        }
        free(masks);
        free(run);
        if (order == SPELLING_LAST) {
            int rc = run_spelling_sentence(lang, s, text, opts, res);
            if (rc != 0) return rc;
        }
    }
    return run_repeated_rules(lang, sentences, n_sentences, text, opts, res);
}

typedef struct {
    ll_language *lang;
    const ll_check_options *opts;
} enabled_rules;

static int is_rule_enabled(const void *ctx, const char *id) {
    const enabled_rules *e = (const enabled_rules *)ctx;
    const ll_grammar *g = &e->lang->grammar;
    for (size_t i = 0; i < g->n_rules; i++)
        if (g->rules[i].id && strcmp(g->rules[i].id, id) == 0 && rule_selected(&g->rules[i], e->lang, e->opts))
            return 1;
    return 0;
}

/* JLanguageTool.filterMatches(). Returns 0 or -1 (out of memory). */
static int filter_matches(ll_result *res, ll_language *lang, const char *text, const ll_sentence *sentences,
                          size_t n_sentences, const ll_check_options *opts) {
    if (res->n_matches == 0) return 0;
    if (sort_matches_by_from(res) != 0) return -1;
    filter_same_rule_group(res);
    const ll_language_ops *ops = lang->ops;
    if (ops && ops->filter_matches) {
        enabled_rules enabled = {lang, opts};
        if (ops->filter_matches(lang, res, text, sentences, n_sentences, is_rule_enabled, &enabled) != 0) return -1;
        for (size_t i = 0; opts && opts->max_suggestions > 0 && i < res->n_matches; i++)
            if (res->matches[i].suggestion_count > opts->max_suggestions)
                res->matches[i].suggestion_count = opts->max_suggestions;
    }
    if (!opts_keep_overlapping_matches(opts)) filter_overlapping(res, lang, text);
    if (ops && ops->finish_match) {
        for (size_t i = 0; i < res->n_matches; i++) {
            if (ops->finish_match(res, &res->matches[i], text) != 0) return -1;
            compute_line_col(text, res->matches[i].from, &res->matches[i].line, &res->matches[i].column);
        }
        if (sort_matches_by_from(res) != 0) return -1;
    }
    return 0;
}

/* The positions of the copy that was checked, back in the text. */
static void matches_to_text(ll_result *res, const ll_span_map *spans, const char *text) {
    size_t w = 0;
    for (size_t i = 0; i < res->n_matches; i++) {
        ll_match m = res->matches[i];
        /* The filters of a language can move a match. */
        if (ll_span_map_touches(spans, m.from, m.to)) continue;
        ll_span_map_to_text(spans, &m.from, &m.to);
        compute_line_col(text, m.from, &m.line, &m.column);
        res->match_rules[w] = res->match_rules[i];
        res->matches[w++] = m;
    }
    res->n_matches = w;
}

static int token_has_pos(const ll_token *t, const char *prefix) {
    for (size_t i = 0; prefix && i < t->n_readings; i++)
        if (t->readings[i].pos && strncmp(t->readings[i].pos, prefix, strlen(prefix)) == 0) return 1;
    return 0;
}

/* Marks the objects that name the noun before them: "la matriz ￼", "la función
 * lineal ￼". In "en el caso ￼ términos" the object goes with the next noun, and
 * so it may in "the female lays ￼ eggs", where "eggs" could be a verb. */
static int find_names(const ll_see_through *st, const ll_span_map *spans, const ll_sentence_vec *sentences,
                      unsigned char *names) {
    int any = 0;
    size_t k = 0;
    for (size_t si = 0; si < sentences->n; si++) {
        const ll_sentence *s = &sentences->items[si];
        for (size_t i = 0; i < s->n_tokens; i++) {
            const ll_token *t = s->tokens;
            if (t[i].sent_start) continue;
            while (k < spans->n && (!spans->items[k].len || spans->items[k].at < t[i].start)) k++;
            if (k == spans->n) return any;
            if (spans->items[k].at != t[i].start || i < 2) continue;
            size_t noun = i - 1;
            if (!token_has_pos(&t[noun], st->noun) && noun > 1 && token_has_pos(&t[noun], st->postponed_adj)) noun--;
            if (!token_has_pos(&t[noun], st->noun)) continue;
            if (i + 1 < s->n_tokens && token_has_pos(&t[i + 1], st->noun)) continue;
            names[k] = 1;
            any = 1;
        }
    }
    return any;
}

/* Returns 0 ok, -1 OOM, -2 cancelled, -3 analysis failed. names, if any, has a
 * place for each span; see find_names(). */
static int check_copy(ll_engine *engine, ll_language *lang, const char *text, const ll_check_options *opts,
                      int single_sentence, ll_result *res, unsigned char *names, int *any_name, char *err,
                      size_t errsz) {
    ll_sentence_vec sentences = {0};
    int rc;
    if (single_sentence) {
        sentences.items = (ll_sentence *)calloc(1, sizeof(ll_sentence));
        if (!sentences.items) return -1;
        sentences.n = sentences.cap = 1;
        rc = ll_analyze_single_sentence(lang, text, sentences.items, err, errsz);
    } else {
        rc = ll_analyze_text_internal(lang, text, opts, &sentences, err, errsz);
    }
    if (rc != 0) {
        ll_sentence_vec_free(&sentences);
        return rc == -2 ? -2 : -3;
    }
    rc = run_all_rules(lang, sentences.items, sentences.n, text, opts, res);
    if (rc == 0) rc = filter_matches(res, lang, text, sentences.items, sentences.n, opts);
    if (rc == 0 && names) *any_name = find_names(lang->ops->see_through, res->spans, &sentences, names);
    ll_sentence_vec_free(&sentences);
    return rc;
}

static int copy_match(ll_result *res, const ll_match *m) {
    if (res->n_matches == res->cap_matches) {
        size_t nc = res->cap_matches ? res->cap_matches * 2 : 16;
        ll_match *ni = (ll_match *)realloc(res->matches, nc * sizeof(ll_match));
        if (!ni) return -1;
        res->matches = ni;
        const ll_rule **nr = (const ll_rule **)realloc(res->match_rules, nc * sizeof(*nr));
        if (!nr) return -1;
        res->match_rules = nr;
        res->cap_matches = nc;
    }
    ll_match c = *m;
    const char **fields[] = {&c.rule_id, &c.rule_name, &c.category_id,  &c.category_name,
                             &c.rule_url, &c.type,     &c.message,      &c.short_message};
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
        if (*fields[i] && !(*fields[i] = ll_arena_strdup(&res->arena, *fields[i]))) return -1;
    if (m->suggestion_count > 0) {
        const char **sug = (const char **)ll_arena_alloc(&res->arena, m->suggestion_count * sizeof(char *));
        if (!sug) return -1;
        for (size_t i = 0; i < m->suggestion_count; i++)
            if (!(sug[i] = ll_arena_strdup(&res->arena, m->suggestions[i]))) return -1;
        c.suggestions = sug;
    }
    res->match_rules[res->n_matches] = NULL; /* only the filters use it */
    res->matches[res->n_matches++] = c;
    return 0;
}

/* The rules of ll_see_through that the options select. */
static const char **see_through_ids(ll_language *lang, const ll_check_options *opts, size_t *n) {
    const char *const *want = lang->ops->see_through->rules;
    size_t n_want = 0, total = lang->grammar.n_rules + lang->n_native_rules;
    while (want[n_want]) n_want++;
    const char **ids = (const char **)malloc((total + 1) * sizeof(*ids));
    *n = 0;
    for (size_t i = 0; ids && i < total; i++) {
        const ll_rule *r = i < lang->grammar.n_rules ? &lang->grammar.rules[i]
                                                     : &lang->native_rules[i - lang->grammar.n_rules].rule;
        if (rule_id_in_list(r, want, n_want) && rule_selected(r, lang, opts))
            ids[(*n)++] = r->full_id ? r->full_id : r->id;
    }
    return ids;
}

/* Whether a match is of one of those rules, without the number of the rule in its group. */
static int match_of_rules(const ll_match *m, const char *const *rules) {
    size_t len = strcspn(m->rule_id, "[");
    for (; *rules; rules++)
        if (strlen(*rules) == len && strncmp(*rules, m->rule_id, len) == 0) return 1;
    return 0;
}

/* Second pass: adds to res, already in the positions of the input, what the
 * agreement rules find when the objects that name a noun are not there. It
 * replaces what the same rules said without seeing the noun. */
static int check_through_names(ll_engine *engine, ll_language *lang, const char *input, size_t input_len,
                               const ll_check_options *opts, int single_sentence, const ll_span_map *spans,
                               const unsigned char *names, ll_result *res, char *err, size_t errsz) {
    ll_check_options sub;
    ll_check_options_init(&sub);
    if (opts) memcpy(&sub, opts, opts->struct_size < sizeof(sub) ? opts->struct_size : sizeof(sub));
    sub.struct_size = sizeof(sub);
    sub.include_spelling = 0;
    size_t n_ids = 0;
    const char **ids = see_through_ids(lang, opts, &n_ids);
    if (!ids) return -1;
    if (n_ids == 0) {
        free(ids);
        return 0;
    }
    sub.rules = ids;
    sub.rule_count = n_ids;
    ll_span_map without;
    ll_result *found = (ll_result *)calloc(1, sizeof(*found));
    if (!found || ll_span_map_without(&without, spans, names, input, input_len) != LL_OK) {
        free(found);
        free(ids);
        return -1;
    }
    ll_arena_init(&found->arena);
    found->spans = &without;
    int rc = check_copy(engine, lang, without.text, &sub, single_sentence, found, NULL, NULL, err, errsz);
    if (rc == 0) matches_to_text(found, &without, input);
    int added = 0;
    size_t n_first = res->n_matches;
    for (size_t i = 0; i < found->n_matches && rc == 0; i++) {
        const ll_match *m = &found->matches[i];
        int known = 0;
        for (size_t k = 0; k < n_first && !known; k++) {
            const ll_match *old = &res->matches[k];
            if (old->from >= m->to || old->to <= m->from) continue;
            known = !match_of_rules(old, lang->ops->see_through->rules);
        }
        if (known) continue;
        size_t kept = 0;
        for (size_t k = 0; k < res->n_matches; k++) {
            if (k < n_first && res->matches[k].from < m->to && res->matches[k].to > m->from) continue;
            res->match_rules[kept] = res->match_rules[k];
            res->matches[kept++] = res->matches[k];
        }
        n_first -= res->n_matches - kept;
        res->n_matches = kept;
        rc = copy_match(res, m);
        added = 1;
    }
    if (rc == 0 && added) rc = sort_matches_by_from(res);
    ll_span_map_free(&without);
    ll_result_free(found);
    free(ids);
    return rc;
}

static int check_impl(ll_engine *engine, const char *lang_code, const char *input,
                      size_t text_len, const ll_check_options *opts, ll_result **out,
                      int single_sentence) {
    const char *text = input; /* what is checked: with spans, a copy without them */
    clear_last_error();
    if (out) *out = NULL;
    if (!engine || !lang_code || !text || !out) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (!ll_utf8_validate(text, text_len)) {
        set_last_error("text must be valid UTF-8");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int v = validate_check_options(opts);
    if (v != LL_OK) return v;
    ll_language *lang = find_lang(engine, lang_code);
    if (!lang || !lang->loaded) {
        set_not_loaded(lang, lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    if (opts && opts->max_text_bytes > 0 && text_len > opts->max_text_bytes) {
        set_last_error("text length %zu exceeds limit %zu", text_len, opts->max_text_bytes);
        return LL_ERROR_TEXT_TOO_LARGE;
    }
    if (check_cancelled(opts)) {
        set_last_error("check cancelled");
        return LL_ERROR_CANCELLED;
    }
    ll_result *res = (ll_result *)calloc(1, sizeof(ll_result));
    if (!res) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    ll_arena_init(&res->arena);
    char err[512] = {0};
    int rc = 0;
    ll_span_map spans = {0};
    if (opts_span_count(opts) > 0) {
        rc = ll_span_map_init(&spans, input, text_len, opts->spans, opts->span_count, opts->span_size, err,
                              sizeof(err));
        if (rc != LL_OK) {
            set_last_error("%s", err);
            ll_result_free(res);
            return rc;
        }
        text = spans.text;
        res->spans = &spans;
    }
    unsigned char *names = NULL;
    int any_name = 0;
    if (res->spans && lang->ops && lang->ops->see_through) {
        names = (unsigned char *)calloc(spans.n, 1);
        if (!names) rc = -1;
    }
    if (rc == 0)
        rc = check_copy(engine, lang, text, opts, single_sentence, res, names, &any_name, err, sizeof(err));
    if (rc == 0 && res->spans) matches_to_text(res, &spans, input);
    if (rc == 0 && any_name)
        rc = check_through_names(engine, lang, input, text_len, opts, single_sentence, &spans, names, res, err,
                                 sizeof(err));
    free(names);
    res->spans = NULL;
    ll_span_map_free(&spans);
    if (rc == -3) {
        set_last_error("%s", err[0] ? err : "analysis failed");
        ll_result_free(res);
        return LL_ERROR_CHECK_FAILED;
    }
    if (rc == -2) {
        set_last_error("check cancelled");
        ll_result_free(res);
        return LL_ERROR_CANCELLED;
    }
    if (rc != 0) {
        set_last_error("out of memory");
        ll_result_free(res);
        return LL_ERROR_OUT_OF_MEMORY;
    }
    *out = res;
    return LL_OK;
}

int ll_check(ll_engine *engine, const char *lang_code, const char *text,
             const ll_check_options *opts, ll_result **out) {
    size_t len = text ? strlen(text) : 0;
    return check_impl(engine, lang_code, text, len, opts, out, 0);
}

static int copy_text(const char *text, size_t text_len, char **out) {
    if (!text) return LL_ERROR_INVALID_ARGUMENT;
    if (memchr(text, '\0', text_len) != NULL) {
        set_last_error("text must not contain embedded NUL bytes");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    char *buf = (char *)malloc(text_len + 1);
    if (!buf) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    memcpy(buf, text, text_len);
    buf[text_len] = '\0';
    *out = buf;
    return LL_OK;
}

int ll_check_text(ll_engine *engine, const char *lang_code, const char *text, size_t text_len,
                  const ll_check_options *opts, ll_result **out) {
    clear_last_error();
    if (out) *out = NULL;
    if (!engine || !lang_code || !text || !out) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int v = validate_check_options(opts);
    if (v != LL_OK) return v;
    if (opts && opts->max_text_bytes > 0 && text_len > opts->max_text_bytes) {
        set_last_error("text length %zu exceeds limit %zu", text_len, opts->max_text_bytes);
        return LL_ERROR_TEXT_TOO_LARGE;
    }
    char *buf = NULL;
    int rc = copy_text(text, text_len, &buf);
    if (rc != LL_OK) return rc;
    rc = check_impl(engine, lang_code, buf, text_len, opts, out, 0);
    free(buf);
    return rc;
}

int ll_check_sentence(ll_engine *engine, const char *lang_code, const char *text,
                      const ll_check_options *opts, ll_result **out) {
    size_t len = text ? strlen(text) : 0;
    return check_impl(engine, lang_code, text, len, opts, out, 1);
}

int ll_check_sentence_text(ll_engine *engine, const char *lang_code, const char *text,
                           size_t text_len, const ll_check_options *opts, ll_result **out) {
    clear_last_error();
    if (out) *out = NULL;
    if (!engine || !lang_code || !text || !out) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int v = validate_check_options(opts);
    if (v != LL_OK) return v;
    if (opts && opts->max_text_bytes > 0 && text_len > opts->max_text_bytes) {
        set_last_error("text length %zu exceeds limit %zu", text_len, opts->max_text_bytes);
        return LL_ERROR_TEXT_TOO_LARGE;
    }
    char *buf = NULL;
    int rc = copy_text(text, text_len, &buf);
    if (rc != LL_OK) return rc;
    rc = check_impl(engine, lang_code, buf, text_len, opts, out, 1);
    free(buf);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Public token/sentence analysis API                                 */
/* ------------------------------------------------------------------ */

struct ll_analysis {
    ll_arena arena;
    ll_sentence_vec sentences;
    ll_analysis_sentence *pub_sentences;
    size_t n_sentences;
    ll_analysis_token *pub_tokens;
    size_t n_tokens;
};

static int analysis_tag_is_synthetic(const char *pos) {
    if (!pos) return 0;
    return strcmp(pos, "SENT_START") == 0 || strcmp(pos, "SENT_END") == 0 ||
           strcmp(pos, "PARA_END") == 0;
}

static void analysis_advance(const char *text, size_t *pos, size_t target,
                             size_t *line, size_t *col) {
    size_t len = strlen(text);
    if (target > len) target = len;
    while (*pos < target) {
        uint32_t cp;
        size_t n = ll_utf8_decode(text + *pos, &cp);
        if (n == 0) break;
        if (*pos + n > target) break;
        if (cp == '\n') {
            (*line)++;
            *col = 1;
        } else {
            (*col)++;
        }
        *pos += n;
    }
}

static int analysis_build(ll_analysis *a, const char *text) {
    size_t max_tokens = 0;
    for (size_t i = 0; i < a->sentences.n; i++) max_tokens += a->sentences.items[i].n_tokens;
    a->n_sentences = a->sentences.n;
    if (a->n_sentences > 0) {
        a->pub_sentences = (ll_analysis_sentence *)ll_arena_calloc(
            &a->arena, a->n_sentences * sizeof(ll_analysis_sentence));
        if (!a->pub_sentences) return -1;
    }
    if (max_tokens > 0) {
        a->pub_tokens = (ll_analysis_token *)ll_arena_calloc(
            &a->arena, max_tokens * sizeof(ll_analysis_token));
        if (!a->pub_tokens) return -1;
    }
    size_t scan_pos = 0, line = 1, col = 1;
    for (size_t si = 0; si < a->n_sentences; si++) {
        const ll_sentence *s = &a->sentences.items[si];
        ll_analysis_sentence *ps = &a->pub_sentences[si];
        ps->struct_size = sizeof(*ps);
        ps->abi_version = LL_ABI_VERSION;
        ps->reserved = 0;
        ps->start = s->start;
        ps->end = s->end;
        ps->token_start = a->n_tokens;
        size_t first_tok = a->n_tokens;
        for (size_t ti = 0; ti < s->n_tokens; ti++) {
            const ll_token *tok = &s->tokens[ti];
            if (tok->sent_start) continue;
            ll_analysis_token *pt = &a->pub_tokens[a->n_tokens];
            pt->struct_size = sizeof(*pt);
            pt->abi_version = LL_ABI_VERSION;
            pt->reserved = 0;
            pt->text = tok->text;
            pt->start = tok->start;
            pt->end = tok->end;
            analysis_advance(text, &scan_pos, tok->start, &line, &col);
            pt->line = line;
            pt->column = col;
            pt->sentence_index = si;
            size_t nr = 0;
            for (size_t ri = 0; ri < tok->n_readings; ri++)
                if (!analysis_tag_is_synthetic(tok->readings[ri].pos)) nr++;
            if (nr > 0) {
                ll_analysis_reading *arr = (ll_analysis_reading *)ll_arena_calloc(
                    &a->arena, nr * sizeof(ll_analysis_reading));
                if (!arr) return -1;
                size_t w = 0;
                for (size_t ri = 0; ri < tok->n_readings; ri++) {
                    const ll_reading *rd = &tok->readings[ri];
                    if (analysis_tag_is_synthetic(rd->pos)) continue;
                    arr[w].struct_size = sizeof(arr[w]);
                    arr[w].abi_version = LL_ABI_VERSION;
                    arr[w].reserved = 0;
                    arr[w].token = rd->token;
                    arr[w].lemma = rd->lemma;
                    arr[w].pos = rd->pos;
                    w++;
                }
                pt->readings = arr;
                pt->reading_count = nr;
            }
            a->n_tokens++;
        }
        ps->token_count = a->n_tokens - first_tok;
        if (ps->token_count > 0) {
            a->pub_tokens[first_tok].sentence_start = 1;
            a->pub_tokens[a->n_tokens - 1].sentence_end = 1;
        }
    }
    return 0;
}

static int analyze_impl(ll_engine *engine, const char *lang_code, const char *text,
                        size_t text_len, ll_analysis **out) {
    clear_last_error();
    if (out) *out = NULL;
    if (!engine || !lang_code || !text || !out) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (!ll_utf8_validate(text, text_len)) {
        set_last_error("text must be valid UTF-8");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    ll_language *lang = find_lang(engine, lang_code);
    if (!lang || !lang->loaded) {
        set_not_loaded(lang, lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    ll_analysis *a = (ll_analysis *)calloc(1, sizeof(*a));
    if (!a) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    ll_arena_init(&a->arena);
    char err[512] = {0};
    if (ll_analyze_text_internal(lang, text, NULL, &a->sentences, err, sizeof(err)) != 0) {
        set_last_error("%s", err[0] ? err : "analysis failed");
        ll_sentence_vec_free(&a->sentences);
        ll_arena_free(&a->arena);
        free(a);
        return LL_ERROR_CHECK_FAILED;
    }
    if (analysis_build(a, text) != 0) {
        set_last_error("out of memory");
        ll_sentence_vec_free(&a->sentences);
        ll_arena_free(&a->arena);
        free(a);
        return LL_ERROR_OUT_OF_MEMORY;
    }
    *out = a;
    return LL_OK;
}

int ll_analyze(ll_engine *engine, const char *lang_code, const char *text, ll_analysis **out) {
    size_t len = text ? strlen(text) : 0;
    return analyze_impl(engine, lang_code, text, len, out);
}

int ll_analyze_text(ll_engine *engine, const char *lang_code, const char *text, size_t text_len,
                    ll_analysis **out) {
    clear_last_error();
    if (out) *out = NULL;
    if (!engine || !lang_code || !text || !out) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    char *buf = NULL;
    int rc = copy_text(text, text_len, &buf);
    if (rc != LL_OK) return rc;
    rc = analyze_impl(engine, lang_code, buf, text_len, out);
    free(buf);
    return rc;
}

void ll_analysis_free(ll_analysis *analysis) {
    if (!analysis) return;
    ll_sentence_vec_free(&analysis->sentences);
    ll_arena_free(&analysis->arena);
    free(analysis);
}

int ll_analysis_sentence_count(const ll_analysis *analysis, size_t *count) {
    clear_last_error();
    if (!analysis || !count) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    *count = analysis->n_sentences;
    return LL_OK;
}

int ll_analysis_sentence_get(const ll_analysis *analysis, size_t index,
                             ll_analysis_sentence *out) {
    clear_last_error();
    if (!analysis) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int v = validate_struct(out, out ? out->struct_size : 0, out ? out->abi_version : 0,
                            sizeof(*out), "ll_analysis_sentence");
    if (v != LL_OK) return v;
    if (index >= analysis->n_sentences) {
        set_last_error("sentence index %zu out of range (count %zu)", index, analysis->n_sentences);
        return LL_ERROR_INVALID_ARGUMENT;
    }
    *out = analysis->pub_sentences[index];
    return LL_OK;
}

int ll_analysis_token_count(const ll_analysis *analysis, size_t *count) {
    clear_last_error();
    if (!analysis || !count) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    *count = analysis->n_tokens;
    return LL_OK;
}

int ll_analysis_token_get(const ll_analysis *analysis, size_t index, ll_analysis_token *out) {
    clear_last_error();
    if (!analysis) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    int v = validate_struct(out, out ? out->struct_size : 0, out ? out->abi_version : 0,
                            sizeof(*out), "ll_analysis_token");
    if (v != LL_OK) return v;
    if (index >= analysis->n_tokens) {
        set_last_error("token index %zu out of range (count %zu)", index, analysis->n_tokens);
        return LL_ERROR_INVALID_ARGUMENT;
    }
    *out = analysis->pub_tokens[index];
    return LL_OK;
}

/* ------------------------------------------------------------------ */
/* Public speller API                                                 */
/* ------------------------------------------------------------------ */

int ll_engine_get_speller(ll_engine *engine, const char *lang_code, ll_speller **out) {
    clear_last_error();
    if (out) *out = NULL;
    if (!engine || !lang_code || !out) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    ll_language *lang = find_lang(engine, lang_code);
    if (!lang) {
        set_not_loaded(lang, lang_code);
        return LL_ERROR_LANGUAGE_NOT_LOADED;
    }
    if (lang->spelling && lang->spelling->hooks->needs_hunspell && !lang->hunspell) {
        /* It would accept every word. */
        set_last_error("the speller of %s needs libhunspell and its dictionary", lang_code);
        return LL_ERROR_NOT_SUPPORTED;
    }
    ll_speller *speller = lang->speller ? lang->speller : lang->personal;
    if (!speller) {
        set_last_error("language %s has no speller", lang_code);
        return LL_ERROR_NOT_SUPPORTED;
    }
    attach_spellers(lang);
    *out = speller;
    return LL_OK;
}

int ll_speller_check(const ll_speller *speller, const char *word, int *misspelled) {
    clear_last_error();
    if (!speller || !word || !misspelled) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    *misspelled = ll_speller_check_word(speller, word) ? 1 : 0;
    return LL_OK;
}

int ll_speller_suggest(const ll_speller *speller, const char *word, size_t max_suggestions,
                       char ***suggestions, size_t *count) {
    clear_last_error();
    if (suggestions) *suggestions = NULL;
    if (count) *count = 0;
    if (!speller || !word || !suggestions || !count) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    ll_strvec v = {0};
    ll_speller_suggest_words(speller, word, &v);
    size_t n = v.n;
    if (max_suggestions > 0 && n > max_suggestions) n = max_suggestions;
    char **arr = NULL;
    if (n > 0) {
        arr = (char **)calloc(n, sizeof(char *));
        if (!arr) {
            ll_strvec_free(&v);
            set_last_error("out of memory");
            return LL_ERROR_OUT_OF_MEMORY;
        }
        for (size_t i = 0; i < n; i++) {
            arr[i] = strdup(v.items[i]);
            if (!arr[i]) {
                for (size_t k = 0; k < i; k++) free(arr[k]);
                free(arr);
                ll_strvec_free(&v);
                set_last_error("out of memory");
                return LL_ERROR_OUT_OF_MEMORY;
            }
        }
    }
    ll_strvec_free(&v);
    *suggestions = arr;
    *count = n;
    return LL_OK;
}

void ll_suggestions_free(char **suggestions, size_t count) {
    if (!suggestions) return;
    for (size_t i = 0; i < count; i++) free(suggestions[i]);
    free(suggestions);
}

int ll_speller_add_word(ll_speller *speller, const char *word) {
    clear_last_error();
    if (!speller || !word || !*word) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (!ll_speller_user_word_is_storable(word)) {
        set_last_error("a word of the user dictionary cannot start with '#' or a space, end with a "
                       "space or have a line break");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (ll_speller_add_personal_word(speller, word) != 0) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    char err[512] = {0};
    if (ll_speller_update_user_dictionary_internal(speller, word, 1, err, sizeof(err)) != 0) {
        set_last_error("%s", err[0] ? err : "failed to save user dictionary");
        return LL_ERROR_IO;
    }
    return LL_OK;
}

int ll_speller_remove_word(ll_speller *speller, const char *word) {
    clear_last_error();
    if (!speller || !word || !*word) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    ll_speller_remove_personal_word(speller, word);
    char err[512] = {0};
    if (ll_speller_update_user_dictionary_internal(speller, word, 0, err, sizeof(err)) != 0) {
        set_last_error("%s", err[0] ? err : "failed to save user dictionary");
        return LL_ERROR_IO;
    }
    return LL_OK;
}

int ll_speller_set_user_dictionary(ll_speller *speller, const char *path) {
    clear_last_error();
    if (!speller) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    char err[512] = {0};
    if (ll_speller_set_user_dictionary_internal(speller, path, err, sizeof(err)) != 0) {
        set_last_error("%s", err[0] ? err : "cannot load user dictionary");
        return LL_ERROR_IO;
    }
    return LL_OK;
}

int ll_speller_user_word_count(const ll_speller *speller, size_t *count) {
    clear_last_error();
    if (!speller || !count) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    *count = ll_speller_user_word_count_internal(speller);
    return LL_OK;
}

int ll_speller_user_word_get(const ll_speller *speller, size_t index, const char **word) {
    clear_last_error();
    if (!speller || !word) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    *word = NULL;
    const char *w = ll_speller_user_word_internal(speller, index);
    if (!w) {
        set_last_error("user word index %zu out of range", index);
        return LL_ERROR_INVALID_ARGUMENT;
    }
    *word = w;
    return LL_OK;
}

int ll_speller_add_ignore_word(ll_speller *speller, const char *word) {
    clear_last_error();
    if (!speller || !word || !*word) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (!ll_speller_has_language_spelling(speller)) {
        set_last_error("spelling rule not available");
        return LL_ERROR_NOT_SUPPORTED;
    }
    if (ll_speller_add_ignore(speller, word) != 0) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    return LL_OK;
}

int ll_speller_remove_ignore_word(ll_speller *speller, const char *word) {
    clear_last_error();
    if (!speller || !word || !*word) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (!ll_speller_has_language_spelling(speller)) {
        set_last_error("spelling rule not available");
        return LL_ERROR_NOT_SUPPORTED;
    }
    ll_speller_remove_ignore(speller, word);
    return LL_OK;
}

int ll_speller_add_prohibit_word(ll_speller *speller, const char *word) {
    clear_last_error();
    if (!speller || !word || !*word) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (!ll_speller_has_language_spelling(speller)) {
        set_last_error("spelling rule not available");
        return LL_ERROR_NOT_SUPPORTED;
    }
    if (ll_speller_add_prohibit(speller, word) != 0) {
        set_last_error("out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    return LL_OK;
}

int ll_speller_remove_prohibit_word(ll_speller *speller, const char *word) {
    clear_last_error();
    if (!speller || !word || !*word) {
        set_last_error("invalid argument");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (!ll_speller_has_language_spelling(speller)) {
        set_last_error("spelling rule not available");
        return LL_ERROR_NOT_SUPPORTED;
    }
    ll_speller_remove_prohibit(speller, word);
    return LL_OK;
}

void ll_result_free(ll_result *result) {
    if (!result) return;
    ll_arena_free(&result->arena);
    free(result->matches);
    free(result->match_rules);
    free(result);
}

size_t ll_result_count(const ll_result *result) { return result ? result->n_matches : 0; }

const ll_match *ll_result_get(const ll_result *result, size_t index) {
    if (!result || index >= result->n_matches) return NULL;
    return &result->matches[index];
}
