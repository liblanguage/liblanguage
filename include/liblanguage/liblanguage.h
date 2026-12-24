#ifndef LIBLANGUAGE_H
#define LIBLANGUAGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LL_VERSION_MAJOR 0
#define LL_VERSION_MINOR 6
#define LL_VERSION_PATCH 0
#define LL_VERSION_STRING "0.6.0"
#define LL_ABI_VERSION 1u

#if defined(_WIN32) && defined(LL_BUILDING_LIBRARY)
#define LL_API __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
#define LL_API __attribute__((visibility("default")))
#else
#define LL_API
#endif

typedef struct ll_engine ll_engine;
typedef struct ll_result ll_result;
typedef struct ll_speller ll_speller;
typedef struct ll_analysis ll_analysis;

/* Status codes returned by the public API. Zero is success; all errors are
 * negative. Human-readable details are available from ll_last_error(). */
typedef enum ll_status {
    LL_OK = 0,
    LL_ERROR_INVALID_ARGUMENT = -1,
    LL_ERROR_OUT_OF_MEMORY = -2,
    LL_ERROR_UNSUPPORTED_LANGUAGE = -3,
    LL_ERROR_LANGUAGE_NOT_LOADED = -4,
    LL_ERROR_LOAD_FAILED = -5,
    LL_ERROR_CHECK_FAILED = -6,
    LL_ERROR_CANCELLED = -7,
    LL_ERROR_TEXT_TOO_LARGE = -8,
    LL_ERROR_NOT_SUPPORTED = -9,
    LL_ERROR_ABI_MISMATCH = -10,
    LL_ERROR_NOT_FOUND = -11,
    LL_ERROR_IO = -12
} ll_status;

/* Feature flags reported by language introspection. */
#define LL_FEATURE_GRAMMAR        (1u << 0)
#define LL_FEATURE_DISAMBIGUATION (1u << 1)
#define LL_FEATURE_SPELLING       (1u << 2)
#define LL_FEATURE_CHUNKER        (1u << 3)
#define LL_FEATURE_SRX            (1u << 4)
#define LL_FEATURE_MULTITOKEN     (1u << 5)
#define LL_FEATURE_BINARY_PACKS   (1u << 6)
#define LL_FEATURE_BUNDLE_PACKS   (1u << 7)

/* One rule match. All pointers are owned by the ll_result that produced the
 * match and remain valid until ll_result_free(result) is called. Strings are
 * NUL-terminated UTF-8; rule_url may be NULL. struct_size and abi_version
 * identify the layout used by the library. */
typedef struct ll_match {
    size_t struct_size;        /* sizeof(ll_match) */
    uint32_t abi_version;      /* LL_ABI_VERSION */
    uint32_t reserved;
    const char *rule_id;       /* full id, e.g. "AGREEMENT_DET_NOUN[2]" */
    const char *rule_name;
    const char *category_id;
    const char *category_name;
    const char *rule_url;      /* may be NULL */
    const char *type;
    const char *message;
    const char *short_message;
    size_t from;               /* UTF-8 byte offset in the input text */
    size_t to;                 /* UTF-8 byte offset (exclusive) */
    size_t line;               /* 1-based line number */
    size_t column;             /* 1-based column in Unicode code points */
    const char *const *suggestions;
    size_t suggestion_count;
    int is_spelling;           /* 1 for the spelling rule (see ll_rule_info); since 0.6.0 */
} ll_match;

/* What a span of the text is to the sentence. */
#define LL_SPAN_OBJECT 1u /* it has a place in the sentence: a formula, code, an image */
#define LL_SPAN_HIDDEN 2u /* the sentence reads as if it were not there: a footnote mark */

/* A part of the text that is not prose. It is never analyzed, and no match
 * overlaps it. */
typedef struct ll_span {
    size_t from;               /* UTF-8 byte offset in the input text */
    size_t to;                 /* UTF-8 byte offset (exclusive) */
    uint32_t role;             /* LL_SPAN_*; an unknown one is an error */
    uint32_t reserved;         /* must be 0 */
} ll_span;

/* Returns non-zero to cancel an in-progress check. */
typedef int (*ll_cancel_fn)(void *user_data);

/* Options for ll_check(), ll_check_text(), ll_check_sentence() and
 * ll_check_sentence_text(). Initialize with LL_CHECK_OPTIONS_INIT or
 * ll_check_options_init(&opts); opts may also be NULL for defaults.
 * The structure and the strings it points to are only read during the call. */
typedef struct ll_check_options {
    size_t struct_size;        /* sizeof(ll_check_options) */
    uint32_t abi_version;      /* LL_ABI_VERSION */
    uint32_t reserved;
    /* If rule_count > 0, only these rule ids (base id or full id) are run. */
    const char *const *rules;
    size_t rule_count;
    /* Rules to exclude after the whitelist (base id or full id). */
    const char *const *exclude_rules;
    size_t exclude_rule_count;
    /* If category_count > 0, only rules in these categories (id or name) run. */
    const char *const *categories;
    size_t category_count;
    const char *const *exclude_categories;
    size_t exclude_category_count;
    int include_disabled;      /* include rules/categories with default="off" */
    int include_filtered;      /* debug/compatibility: include unimplemented filters */
    int include_spelling;      /* run synthetic spelling rule (default 1) */
    size_t max_suggestions;    /* 0 = unlimited */
    size_t max_text_bytes;     /* 0 = unlimited */
    const char *only_rule_full_id; /* debug/compatibility: test one full rule id */
    ll_cancel_fn cancel;
    void *cancel_user_data;
    int include_picky;         /* include rules tagged "picky" (default 0) */
    int keep_overlapping_matches; /* disable LanguageTool CleanOverlappingFilter (default 0) */
    /* Sorted, not empty and not overlapping. Set span_size to sizeof(ll_span)
     * along with them. Version 0.4.0 and older ignore these fields. */
    const ll_span *spans;
    size_t span_count;
    size_t span_size;
} ll_check_options;

#define LL_CHECK_OPTIONS_INIT \
    { .struct_size = sizeof(ll_check_options), .abi_version = LL_ABI_VERSION, .include_spelling = 1 }

typedef struct ll_language_info {
    size_t struct_size;        /* sizeof(ll_language_info) */
    uint32_t abi_version;      /* LL_ABI_VERSION */
    uint32_t reserved;
    const char *code;          /* e.g. "es" */
    const char *name;          /* e.g. "Spanish" */
    const char *locale;        /* e.g. "es-ES" */
    const char *data_dir;      /* where its data is; NULL for static info */
    uint32_t features;         /* LL_FEATURE_* bitmask */
    uint32_t reserved2;
    size_t rule_count;         /* loaded language only; includes spelling rule */
    size_t category_count;     /* loaded language only */
} ll_language_info;

#define LL_LANGUAGE_INFO_INIT \
    { .struct_size = sizeof(ll_language_info), .abi_version = LL_ABI_VERSION }

typedef struct ll_rule_info {
    size_t struct_size;        /* sizeof(ll_rule_info) */
    uint32_t abi_version;      /* LL_ABI_VERSION */
    uint32_t reserved;
    const char *id;            /* base id */
    const char *full_id;       /* e.g. "RULE[2]" */
    const char *name;
    const char *category_id;
    const char *category_name;
    const char *type;
    const char *url;           /* may be NULL */
    const char *filter_class;  /* may be NULL */
    const char *unsupported;   /* reason string, or NULL */
    int default_off;
    int is_spelling;           /* 1 for the synthetic spelling rule */
    int is_regexp;
    int has_filter;
    size_t example_count;
    int picky;                 /* rule has the LanguageTool "picky" tag */
    int priority;              /* explicit XML prio (rule/rulegroup/category), 0 if none */
} ll_rule_info;

#define LL_RULE_INFO_INIT \
    { .struct_size = sizeof(ll_rule_info), .abi_version = LL_ABI_VERSION }

typedef struct ll_category_info {
    size_t struct_size;        /* sizeof(ll_category_info) */
    uint32_t abi_version;      /* LL_ABI_VERSION */
    uint32_t reserved;
    const char *id;
    const char *name;
    const char *type;
    int default_off;
    size_t rule_count;         /* includes the synthetic spelling rule when applicable */
} ll_category_info;

#define LL_CATEGORY_INFO_INIT \
    { .struct_size = sizeof(ll_category_info), .abi_version = LL_ABI_VERSION }

#define LL_DIAGNOSTIC_INFO 0
#define LL_DIAGNOSTIC_WARNING 1
#define LL_DIAGNOSTIC_ERROR 2

typedef struct ll_diagnostic {
    size_t struct_size;        /* sizeof(ll_diagnostic) */
    uint32_t abi_version;      /* LL_ABI_VERSION */
    uint32_t reserved;
    int severity;              /* LL_DIAGNOSTIC_* */
    const char *code;          /* e.g. "unsupported_rule", "unsupported_filter" */
    const char *message;
    const char *rule_id;       /* may be NULL */
} ll_diagnostic;

#define LL_DIAGNOSTIC_INIT \
    { .struct_size = sizeof(ll_diagnostic), .abi_version = LL_ABI_VERSION }

/* Token/sentence analysis result (tokenizer + tagger + chunker + disambiguator).
 * Strings and arrays are owned by the ll_analysis handle and remain valid
 * until ll_analysis_free(). Synthetic SENT_START/SENT_END/PARA_END readings are
 * omitted from token readings. */
typedef struct ll_analysis_reading {
    size_t struct_size;        /* sizeof(ll_analysis_reading) */
    uint32_t abi_version;      /* LL_ABI_VERSION */
    uint32_t reserved;
    const char *token;
    const char *lemma;         /* may be NULL */
    const char *pos;           /* may be NULL */
} ll_analysis_reading;

typedef struct ll_analysis_token {
    size_t struct_size;        /* sizeof(ll_analysis_token) */
    uint32_t abi_version;      /* LL_ABI_VERSION */
    uint32_t reserved;
    const char *text;
    size_t start, end;         /* UTF-8 byte offsets in the input text */
    size_t line, column;       /* 1-based; column in code points */
    size_t sentence_index;
    int sentence_start;        /* 1 for first real token of a sentence */
    int sentence_end;          /* 1 for last real token of a sentence */
    size_t reading_count;
    const ll_analysis_reading *readings;
} ll_analysis_token;

#define LL_ANALYSIS_TOKEN_INIT \
    { .struct_size = sizeof(ll_analysis_token), .abi_version = LL_ABI_VERSION }

typedef struct ll_analysis_sentence {
    size_t struct_size;        /* sizeof(ll_analysis_sentence) */
    uint32_t abi_version;      /* LL_ABI_VERSION */
    uint32_t reserved;
    size_t start, end;         /* UTF-8 byte offsets of the sentence in input text */
    size_t token_start;        /* index of first token in ll_analysis_token_get() */
    size_t token_count;
} ll_analysis_sentence;

#define LL_ANALYSIS_SENTENCE_INIT \
    { .struct_size = sizeof(ll_analysis_sentence), .abi_version = LL_ABI_VERSION }

/* Creates an engine. On success writes a new engine to *out and returns
 * LL_OK. On failure returns a negative status; if out is non-NULL, *out is
 * set to NULL. Free with ll_engine_free(). */
LL_API int ll_engine_new(ll_engine **out);

/* Frees an engine and all loaded language data. Passing NULL is a no-op.
 * Must not be called concurrently with other operations on the same engine. */
LL_API void ll_engine_free(ll_engine *engine);

/* Loads a language pack. Supported language codes are "es" (Spanish),
 * "gl" (Galician), "it" (Italian), "da" (Danish), "sk" (Slovak), "ro"
 * (Romanian), "fr" (French), "ast" (Asturian), "br" (Breton), "pt"
 * (Portuguese, plus "pt-PT", "pt-BR", "pt-AO" and "pt-MZ"), "de"
 * (German, plus "de-DE", "de-AT" and "de-CH"), "ca" (Catalan, plus
 * "ca-ES-valencia" and "ca-ES-balear") and "en" (English, plus its regional
 * variants). data_dir is the directory containing grammar.xml/packs,
 * disambiguation.xml/packs, dictionaries, etc.; it is copied by the library
 * and may be NULL to look in the directories of ll_engine_add_data_path() and
 * then in the compiled-in ones. May be called
 * multiple times to load several languages into one engine; it must not be
 * called concurrently with ll_check() or other calls on the same engine.
 *
 * Codes are normalized (es_ar and ES-AR -> es-AR). A code may be a compiled-in
 * language (es, en, en-GB, pt-BR, ...), a compiled-in language locale
 * (es-ES -> the es pack; the curated dictionary is kept), or a regional locale
 * of a compiled-in base language (es-AR, fr-CA, en-AG, ...): the base pack
 * supplies grammar, tagging and spelling and, when the build includes
 * libhunspell and a system dictionary with the exact locale exists, the words
 * of that dictionary are accepted too (the spelling rule id stays the pack's).
 * de-BE and de-LU use de-DE, and de-LI uses de-CH. For a code with no
 * compiled-in base language, or whose data is not installed when data_dir is
 * NULL, a system dictionary is loaded as a spelling-only language (see
 * ll_engine_available_count()); this needs libhunspell.
 *
 * Returns LL_OK on success, LL_ERROR_UNSUPPORTED_LANGUAGE for an unknown code
 * (no compiled-in language and no system dictionary), LL_ERROR_NOT_FOUND when
 * there is no data for the language in data_dir (it is not installed),
 * LL_ERROR_NOT_SUPPORTED when only a system dictionary exists but the build
 * lacks libhunspell, or LL_ERROR_LOAD_FAILED when the data is damaged or
 * incomplete. */
LL_API int ll_engine_load_language(ll_engine *engine, const char *lang_code,
                                   const char *data_dir);

/* Loads only what ll_engine_get_speller() needs, in much less memory and time:
 * the functions that check text or list rules answer
 * LL_ERROR_LANGUAGE_NOT_LOADED. A later ll_engine_load_language() with the same
 * code adds the rest; the ll_speller, its words and its user dictionary stay
 * as they are, also when that load fails. Does nothing if the language is
 * loaded. Same arguments, errors and concurrency as
 * ll_engine_load_language(). */
LL_API int ll_engine_load_speller(ll_engine *engine, const char *lang_code,
                                  const char *data_dir);

/* Adds a directory where ll_engine_load_language() and the list of available
 * languages look for the data when no data_dir is given. A language is the file
 * CODE.llpack or the directory CODE; the variants are also found under the code
 * of their base language (en for en-GB). The first directory that has it wins,
 * and the compiled-in ones come last. It may not exist yet. Not concurrent with
 * other calls on the same engine. */
LL_API int ll_engine_add_data_path(ll_engine *engine, const char *dir);

/* Returns 1 if there is data for lang_code in data_dir (or a matching system
 * dictionary for a code without a compiled-in language), and 0 if there is
 * none or the code is unknown. For packs it only looks for the files: loading
 * them can still fail if they are damaged. It does not know the directories of
 * an engine: ll_engine_find_available() does. */
LL_API int ll_language_is_installed(const char *lang_code, const char *data_dir);

/* Returns 1 if ll_engine_get_speller() works for lang_code once it is loaded,
 * and 0 if it does not or the code is unknown. German, Galician, Danish and
 * spelling-only system dictionary languages need a build with libhunspell. */
LL_API int ll_language_has_speller(const char *lang_code);

/* Appends user rules/categories from an extra LanguageTool grammar XML file
 * to a loaded language (same format as grammar.xml, without phrases/unifier
 * definitions). Rebuilds the rule index and diagnostics; not concurrent with
 * checks. Requires a build with XML support (LL_USE_XML=ON). */
LL_API int ll_engine_load_rules_file(ll_engine *engine, const char *lang_code,
                                     const char *xml_path);

/* Unloads all loaded instances of lang_code from the engine (not concurrent
 * with checks); its ll_speller is no longer valid. Returns LL_ERROR_LANGUAGE_NOT_LOADED if none was loaded. */
LL_API int ll_engine_unload_language(ll_engine *engine, const char *lang_code);

/* Structured load diagnostics for a loaded language (for example skipped
 * unsupported rules or filters). The returned strings are owned by the engine. */
LL_API int ll_engine_diagnostic_count(const ll_engine *engine, const char *lang_code,
                                      size_t *count);
LL_API int ll_engine_diagnostic_get(const ll_engine *engine, const char *lang_code,
                                    size_t index, ll_diagnostic *out);

/* Supported-language and loaded-language introspection. Output structures
 * must be initialized with the corresponding *_INIT macro (struct_size and
 * abi_version are validated). */
LL_API size_t ll_supported_language_count(void);
LL_API int ll_supported_language_info(size_t index, ll_language_info *out);
LL_API int ll_engine_language_count(const ll_engine *engine, size_t *count);
LL_API int ll_engine_language_info(const ll_engine *engine, size_t index,
                                   ll_language_info *out);

/* The languages that ll_engine_load_language(engine, code, NULL) can load on
 * this machine: those with data in the directories of the engine or in the
 * compiled-in ones, their regions with a system dictionary (es-AR) and, with
 * libhunspell, the system dictionaries of other languages. features tells what
 * each one can do: a language without LL_FEATURE_GRAMMAR only has spelling.
 * name is in English, or the code for a language that is not ours; rule_count
 * and category_count are 0. A damaged pack is listed too, and fails to load.
 *
 * ll_engine_available_count() makes the list again, so that it has the packs
 * that were installed meanwhile, and ll_engine_available_info() reads it. It is
 * sorted by code. The system dictionaries are looked for once per engine, in
 * the usual directories or in those of the LIBLANGUAGE_HUNSPELL_PATH variable
 * (separated by colons).
 *
 * ll_engine_find_available() tells about one code, also if it is not in the
 * list: es-MX is loaded with the data of es. It returns the error that loading
 * it would: LL_ERROR_NOT_FOUND, LL_ERROR_UNSUPPORTED_LANGUAGE or
 * LL_ERROR_NOT_SUPPORTED.
 *
 * The strings are owned by the engine and valid until ll_engine_free(). */
LL_API int ll_engine_available_count(const ll_engine *engine, size_t *count);
LL_API int ll_engine_available_info(const ll_engine *engine, size_t index,
                                    ll_language_info *out);
LL_API int ll_engine_find_available(const ll_engine *engine, const char *lang_code,
                                    ll_language_info *out);

/* Rule and category introspection for a loaded language. Returned strings
 * are owned by the engine and valid until ll_engine_free(). Rule lists include
 * the synthetic spelling rule (is_spelling=1) when the language has one. */
LL_API int ll_engine_rule_count(const ll_engine *engine, const char *lang_code, size_t *count);
LL_API int ll_engine_rule_info(const ll_engine *engine, const char *lang_code, size_t index,
                               ll_rule_info *out);
LL_API int ll_engine_find_rule(const ll_engine *engine, const char *lang_code,
                               const char *rule_id, ll_rule_info *out);
LL_API int ll_engine_category_count(const ll_engine *engine, const char *lang_code, size_t *count);
LL_API int ll_engine_category_info(const ll_engine *engine, const char *lang_code, size_t index,
                                   ll_category_info *out);

/* Initializes check options with defaults (ABI fields set, include_spelling=1,
 * all other options off/unlimited). Passing NULL is a no-op. */
LL_API void ll_check_options_init(ll_check_options *opts);
/* Same, for a structure of struct_size bytes. The macro passes the size that the
 * caller was compiled with. The plain function, for callers that do not use this
 * header, only fills the fields up to keep_overlapping_matches. */
LL_API void ll_check_options_init_sized(ll_check_options *opts, size_t struct_size);
#define ll_check_options_init(opts) ll_check_options_init_sized((opts), sizeof(ll_check_options))

/* Checks a NUL-terminated UTF-8 text with a loaded language. text must not
 * contain embedded NUL bytes. opts may be NULL for default options. On
 * success writes a result to *out (free with ll_result_free()) and returns
 * LL_OK; on failure returns a negative status and sets *out to NULL. */
LL_API int ll_check(ll_engine *engine, const char *lang_code, const char *text,
                    const ll_check_options *opts, ll_result **out);

/* Same as ll_check() with an explicit text length in bytes. The buffer need
 * not be NUL-terminated and must not contain embedded NUL bytes. */
LL_API int ll_check_text(ll_engine *engine, const char *lang_code, const char *text,
                         size_t text_len, const ll_check_options *opts, ll_result **out);

/* Checks the whole text as a single sentence (no sentence splitting). */
LL_API int ll_check_sentence(ll_engine *engine, const char *lang_code, const char *text,
                             const ll_check_options *opts, ll_result **out);
LL_API int ll_check_sentence_text(ll_engine *engine, const char *lang_code, const char *text,
                                  size_t text_len, const ll_check_options *opts, ll_result **out);

/* Public token/sentence analysis API. Returns tokenization, sentence
 * segmentation, POS/lemma readings and disambiguation results. */
LL_API int ll_analyze(ll_engine *engine, const char *lang_code, const char *text,
                      ll_analysis **out);
LL_API int ll_analyze_text(ll_engine *engine, const char *lang_code, const char *text,
                           size_t text_len, ll_analysis **out);
LL_API void ll_analysis_free(ll_analysis *analysis);
LL_API int ll_analysis_sentence_count(const ll_analysis *analysis, size_t *count);
LL_API int ll_analysis_sentence_get(const ll_analysis *analysis, size_t index,
                                    ll_analysis_sentence *out);
LL_API int ll_analysis_token_count(const ll_analysis *analysis, size_t *count);
LL_API int ll_analysis_token_get(const ll_analysis *analysis, size_t index,
                                 ll_analysis_token *out);

/* Public speller API. The ll_speller handle is borrowed from the engine
 * (valid until the language is unloaded or the engine is freed). LL_ERROR_NOT_SUPPORTED: the language needs
 * libhunspell and this build lacks it. Read-only calls may be concurrent;
 * mutation (add/remove word/ignore/prohibit, set user dictionary) is not
 * thread-safe with checks. */
LL_API int ll_engine_get_speller(ll_engine *engine, const char *lang_code, ll_speller **out);
LL_API int ll_speller_check(const ll_speller *speller, const char *word, int *misspelled);
LL_API int ll_speller_suggest(const ll_speller *speller, const char *word,
                              size_t max_suggestions, char ***suggestions, size_t *count);
LL_API void ll_suggestions_free(char **suggestions, size_t count);
LL_API int ll_speller_add_word(ll_speller *speller, const char *word);
LL_API int ll_speller_remove_word(ll_speller *speller, const char *word);
LL_API int ll_speller_add_ignore_word(ll_speller *speller, const char *word);
LL_API int ll_speller_remove_ignore_word(ll_speller *speller, const char *word);
LL_API int ll_speller_add_prohibit_word(ll_speller *speller, const char *word);
LL_API int ll_speller_remove_prohibit_word(ll_speller *speller, const char *word);
/* User dictionary: one UTF-8 word (or phrase) per line; blank lines and lines
 * starting with '#' are ignored. Setting a path loads an existing file (a
 * missing file is fine) and makes ll_speller_add_word()/remove_word() add or
 * remove that word in it. The rest of the file stays as it is, so several
 * programs can share one; the words that another program adds are read the next
 * time the path is set. Passing NULL or "" disables saving. The words already
 * in memory are kept, and are not copied to the new file. The path is copied. */
LL_API int ll_speller_set_user_dictionary(ll_speller *speller, const char *path);
LL_API int ll_speller_user_word_count(const ll_speller *speller, size_t *count);
/* Borrowed word; valid until the speller is mutated or the engine freed. */
LL_API int ll_speller_user_word_get(const ll_speller *speller, size_t index,
                                    const char **word);

/* Frees a result and all matches/strings owned by it. Passing NULL is a
 * no-op. Do not use matches obtained from the result after this call. */
LL_API void ll_result_free(ll_result *result);

/* Number of matches in a result (0 if result is NULL). */
LL_API size_t ll_result_count(const ll_result *result);

/* Returns a pointer to match number index (0-based), or NULL if result is
 * NULL or index is out of range. The pointer is owned by result. */
LL_API const ll_match *ll_result_get(const ll_result *result, size_t index);

/* Returns the human-readable error message for the last failed call on the
 * calling thread, or NULL if none. The returned string is owned by the
 * library and is valid until the next liblanguage call on the same thread.
 * ll_engine_new(), ll_engine_load_language() and check functions clear the
 * previous error at the start of the call and set a new one on failure. */
LL_API const char *ll_last_error(void);

/* Returns the library version string (same as LL_VERSION_STRING). */
LL_API const char *ll_version(void);

/* Returns the ABI version of the loaded library (LL_ABI_VERSION). */
LL_API uint32_t ll_abi_version(void);

/* Returns a static English name for a status code, never NULL. */
LL_API const char *ll_status_name(int status);

#ifdef __cplusplus
}
#endif

#endif /* LIBLANGUAGE_H */
