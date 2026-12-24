# 5. Multilingual C Library Design: liblanguage

This document describes the architecture of **liblanguage**, a portable C11 library for native, Java-free grammar checking based on LanguageTool's XML rules and dictionaries. Spanish (`es`), Galician (`gl`), Italian (`it`), Danish (`da`), Slovak (`sk`), Romanian (`ro`), English (`en`) and French (`fr`) are implemented through a shared generic core and per-language packs (Romance, Germanic and Slavic).

## 5.1 What Is Generic and What Is Language-Specific

### Generic (engine)

- Morfologik CFSA2/FSA5 reader and dictionary lookup (`src/core/fsa.c`, `src/core/dict.c`), including UTF-8/ISO-8859-15 dictionary encodings and SUFFIX/PREFIX stem encoders.
- UTF-8/Unicode helpers via vendored `utf8proc` (`src/core/utf8.c`).
- Java-compatible regex layer on PCRE2 (`src/core/regex.c`): anchoring (`matches()` vs find), `\uXXXX` escapes, nested quantifiers, non-ASCII escapes, replacement semantics.
- XML loading with entity expansion and libxml2 (`src/core/xml.c`), rule/pattern model (`src/core/pattern.c`, `src/core/grammar.c`), matcher (`src/core/matcher.c`), suggestion rendering/synthesis (`src/core/suggestions.c`).
- XML disambiguator (`src/core/disambig.c`): multiword chunker, global `spelling_global.txt` chunker, all disambiguation actions including `unify`.
- Filter dispatch (`src/core/filters.c`), Morfologik speller (`src/core/speller.c`), optional linked Hunspell backend (`src/core/hunspell.c`, `LL_USE_HUNSPELL`), system Hunspell dictionary discovery (`src/core/system_dict.c`), synthetic spelling rule layer (`src/core/spelling.c`), multitoken speller (`src/core/multitoken.c`), SRX sentence segmentation (`src/core/srx.c`).
- Native Java-style rules (`src/core/native_rules.c`, `native_rules_extra.c`, `native_replace.c`, `native_compound.c`, `native_misc.c`, `native_repeated.c`, `native_style.c`, `native_units.c`): all 108 LanguageTool 6.8 Java rules across the seven base languages, plus language-specific English native rules (`src/lang/en/english_native.c`).
- Main `style.xml` rules for Spanish (31 rules) and English (535 rules) loaded as extra grammar files (or `style.pack`); rules with `min_prev_matches`/`distance_tokens` implement LanguageTool `RepeatedPatternRuleTransformer` semantics as text-level repeated rules across sentences (grouped by base rule id, per-sentence `SameRuleGroupFilter`, token-distance windows).
- Tokenizer/tagger/sentence helpers with pack callbacks (`src/core/tokenizer.c`, `src/core/tagger.c`, `src/core/sentence.c`), analysis pipeline and public API (`src/core/engine.c`).
- Conformance harness (`tools/ll-conformance.c`): generic; only the language code and data directory change.

### Language-specific (language pack)

- Data files: `grammar.xml`, `disambiguation.xml`, `entities.ent`, `multiwords.txt`, Morfologik POS/synthesis dictionaries and `.info` files, Hunspell `.aff`/`.dic` dictionaries, rule auxiliary text files (`compounds.txt`, `replace*.txt`, `synonyms.txt`, `spelling*.txt`, `ignore.txt`, `prohibit*.txt`), tag lists, `added.txt`/`removed.txt`, `segment.srx`, license notices.
- `ll_language_ops` callbacks:
  - tokenizer (`tokenize`) and token preparation (`prepare_token`, e.g. typographic apostrophes);
  - abbreviation lookup (`is_abbreviation`) for fallback sentence splitting;
  - multitoken line preparation (`prepare_multitoken_line`);
  - filter support (`filter_is_supported`), filter application (`apply_filter`) and filter data loading/freeing (`load_filters`, `free_filters`).
- Tagger additional tags (`ll_tagger.additional_tags`): Spanish `-mente`/prefixes/hyphenated adjectives, Galician `-mente` and `auto-`/`re-` verbs; tagger lookup flags for BaseTagger (Italian lowercase→uppercase) and SpanishTagger (ALLCAPS) behavior.
- Pack loader: file paths, dictionary loading, grammar/disambiguator configuration (multiword flags, global disambiguation/spelling chunker, English auxiliary tagger where needed), speller/multitoken setup, SRX language code.
- Language-specific filters: Spanish filters in `src/lang/es/spanish_filters.c`; Galician uses the shared `AdvancedSynthesizerFilter` implementation; Italian `DateCheckFilter` in `src/lang/it/italian_filters.c`; all English filters in `src/lang/en/english_filters.c`; all French filters in `src/lang/fr/french_filters.c` (`FindSuggestionsFilter`, `FrenchSuppressMisspelledSuggestionsFilter`, `SuggestionsFilter`, `MultitokenSpellerFilter`, `WordWithDeterminerFilter`, `AdvancedSynthesizerFilter`, `InterrogativeVerbFilter`, `DateCheckFilter`, `DMYDateCheckFilter`, `NewYearDateFilter`, `PostponedAdjectiveConcordanceFilter`, `MakeContractionsFilter`, `FrenchNumberInWordFilter`, `SuppressIfAnyRuleMatchesFilter`). Shared filter argument parsing lives in `src/core/filters.c`. Danish has no custom filters and uses the generic tokenizer, `BaseTagger` flags and XML disambiguator. Slovak uses the generic tokenizer, `BaseTagger` flags, PREFIX-encoded dictionary, synthesis dictionary and an extra grammar file (`ll_grammar_load_extra`). Romanian uses its custom `RomanianWordTokenizer` delimiter set, FSA5 UTF-8 dictionaries, synth dictionary with manual additions/removals, XML disambiguation, speller (`MORFOLOGIK_RULE_RO_RO`) and SRX (`ro_two`). English uses its own tokenizer/tagger, a native OpenNLP token/POS/chunker (`english_chunker.c`), hybrid disambiguator and `EnglishSynthesizer` extras (`+DT`/`+INDT`, `a`/`an`). French uses `FrenchWordTokenizer`, `FrenchTagger`, a synthesis dictionary with number-to-words (`_spell_number_`), global `disambiguation-global.xml` (`_IS_URL`) plus `disambiguation.xml`, multiword/spelling/hyphenated chunkers, `FR_SPELLING_RULE` Morfologik speller and SRX (`fr`). Spanish, English variants, Italian, Slovak, Romanian and French load synthetic spelling rules (`MORFOLOGIK_RULE_ES`, `MORFOLOGIK_RULE_EN_*`, `MORFOLOGIK_RULE_IT_IT`, `MORFOLOGIK_RULE_SK_SK`, `MORFOLOGIK_RULE_RO_RO`, `FR_SPELLING_RULE`) through `src/core/spelling.c` with optional pack hooks (`spanish_spelling.c`, `english_spelling.c`, `french_spelling.c`), plain-text dictionaries and ignore/prohibit lists in `data/<lang>/hunspell/`. Galician and Danish load `HUNSPELL_RULE` through `src/core/hunspell.c`, which links `libhunspell` when CMake finds it (default `-DLL_USE_HUNSPELL=ON`; `OFF` or a missing library builds without it) and extracts aff/dic files to temporary files when reading through a bundle VFS.

## 5.2 Library Design

### Principles

- **Generic core + language packs**: no language conditionals in `src/core/`; `engine.c` uses a small loader registry (`es`, `gl`, `it`, `da`, `sk`, `ro`, `en`, `fr` and English variants) and everything else goes through `ll_language_ops`.
- **Shared immutable data**: dictionaries, rules and templates are loaded once, read-only and safe to share across threads. Mutable state is per `ll_check` call.
- **UTF-8 throughout the API**; offsets are UTF-8 byte offsets, with 1-based line/column (column in Unicode code points).
- **Explicit errors**: return codes and thread-local `ll_last_error()`; never `abort`/`exit` from the library.
- **No heavy dependencies**: PCRE2, libxml2 (optional with `-DLL_USE_XML=OFF` for pack-only builds), vendored `utf8proc` and an optional compile-time `libhunspell` (linked if found, `-DLL_USE_HUNSPELL=OFF` disables it) for Hunspell spelling; no GLib. SRX and `tags.tagdict` parsing use the built-in `src/core/minixml.c` parser; libxml2 is only needed for XML grammar/disambiguation loading.
- **Portable C11**: `stdint.h`, `stdbool.h`, `stddef.h`; explicit little-endian handling in CFSA2/v-codes.
- **License**: code LGPL-2.1-or-later; each language pack includes its upstream data license.

### Public API

See `include/liblanguage/liblanguage.h`:

```c
typedef struct ll_engine ll_engine;          /* engine with 0..N loaded languages */
typedef struct ll_result ll_result;          /* list of matches */

typedef struct ll_match {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    const char *rule_id;        /* full id, e.g. "AGREEMENT_DET_NOUN[2]" */
    const char *rule_name;
    const char *category_id;
    const char *category_name;
    const char *rule_url;       /* may be NULL */
    const char *type;
    const char *message;
    const char *short_message;
    size_t from, to;            /* UTF-8 byte offsets */
    size_t line, column;        /* 1-based; column in code points */
    const char *const *suggestions;
    size_t suggestion_count;
} ll_match;

int  ll_engine_new(ll_engine **out);
void ll_engine_free(ll_engine *e);
int  ll_engine_load_language(ll_engine *e, const char *lang_code, const char *data_dir);
int  ll_check(ll_engine *e, const char *lang_code, const char *text,
              const ll_check_options *opts, ll_result **out);
int  ll_check_text(ll_engine *e, const char *lang_code, const char *text, size_t len,
                   const ll_check_options *opts, ll_result **out);
int  ll_check_sentence(ll_engine *e, const char *lang_code, const char *text,
                       const ll_check_options *opts, ll_result **out);
void ll_result_free(ll_result *r);
size_t ll_result_count(const ll_result *r);
const ll_match *ll_result_get(const ll_result *r, size_t i);
```

The ABI is versioned (`LL_ABI_VERSION`/`ll_abi_version()`): `ll_check_options`, `ll_match` and introspection structs carry `struct_size` and `abi_version`; initialize options with `ll_check_options_init()` or `LL_CHECK_OPTIONS_INIT`. Options support rule whitelists/exclusions, category include/exclude lists, `include_disabled`, `include_spelling`, suggestion/text limits and a cancellation callback. Introspection lists supported/loaded languages, rules (including the synthetic spelling rule) and categories with metadata. A public speller handle (`ll_engine_get_speller`, `ll_speller_check/suggest`, personal dictionary and ignore/prohibit lists) is available for the Morfologik languages (`es`, English variants, `it`, `sk`, `ro`, `fr`); `gl`/`da` use the Hunspell backend internally. `ll_check` uses a first-token/POS rule index; `ll_check_sentence` checks a single sentence. `ll_analyze`/`ll_analyze_text` expose tokenization, sentence segmentation, readings and disambiguation results (`ll_analysis_*` accessors); `ll_engine_unload_language` removes a loaded language, `ll_engine_load_rules_file` appends user grammar XML rules, and `ll_engine_diagnostic_*` exposes structured load warnings. Functions return `ll_status` codes (`LL_OK` or negative errors), `ll_last_error()` is thread-local and cleared on successful calls, and `ll_status_name()` names codes. The shared library exports only `LL_API` public symbols (internal helpers and vendored `utf8proc` are hidden). See [`06-c-api.md`](06-c-api.md) for the full contract, ownership and thread-safety rules.

Python ctypes bindings are available in `bindings/python/liblanguage.py` (standard library only, Python 3.10+): `Engine` handles library/data discovery, `load_language`, `unload_language`, `diagnostics`, `check`/`check_sentence`, `analyze`, `languages`, `rules`, `rule`, `categories`, `speller`, `CheckOptions`, `Match` (including `category_name`/`rule_url`) and introspection/speller/analysis classes. The module can be used from the repository (`PYTHONPATH=bindings/python`), installed with `pip install --no-deps ./bindings/python`, or found under `share/liblanguage/python/` after CMake install. The test suite is registered as CTest `python-bindings`.

### Data loading

The original LanguageTool files remain the source of truth: XML + `.dict` + `.txt`. They are kept in the companion `liblanguage/liblanguage-data` repository (pinned snapshot tag `data-2026.12.6-lt68`) rather than in the library repository; `scripts/fetch_data.py` downloads/verifies the raw `data/` tree into a git-ignored directory. Updating data is copying files in that data repository, and conformance runs directly against the original XML. A published `grammar-extension.xml` (liblanguage extension rules, compiled into `grammar.pack`) and optional LanguageTool-compatible `grammar_custom.xml` (user/distribution rules) are also loaded in addition to the upstream files. In addition, `ll-data` compiles grammar and disambiguation XML into versioned binary packs (`grammar.pack`, `disambiguation.pack`); language loaders prefer those packs when present in the data directory and fall back to XML otherwise. Packs avoid XML/entity parsing at startup, intern repeated strings, deduplicate shared patterns and reject corruption via a checksum. Dictionaries, multiword/spelling lists, SRX data and filter auxiliary files are still loaded from their native files. `ll-data bundle` further packages all language resources (compiled packs, dictionaries, models, SRX, wordlists, licenses and a manifest) into a single optional-zlib `.llpack` file; `ll_engine_load_language` accepts the bundle file or a directory containing `language.llpack` and reads entries through a thread-local VFS overlay. See [`07-data-packs.md`](07-data-packs.md) for the formats, CLI (`ll-data compile/bundle/info/bundle-info`) and pack-only conformance workflow. Configure with `-DLL_USE_XML=OFF` to build a pack-only library without libxml2 (language loaders require `.pack` files or `.llpack` bundles).

### Memory, threads and performance

- Loaded data (FSA, rules, templates) is immutable after `ll_engine_load_language` and shared across threads.
- Each `ll_check` call allocates per-call matches/suggestions in an arena owned by `ll_result`; `ll_result_free` frees everything.
- Regex `pcre2_code` objects are immutable and shared; `pcre2_match_data` is created per match/sentence as needed.
- The engine is tested with a 4-thread `ll_check` concurrency test; ASan/LeakSanitizer runs are clean.
- Hot-path optimizations: simple full-match regexes use a fast ASCII matcher (literal alternations, fixed atoms/classes, prefix/suffix `.*`) with PCRE2/JIT fallback, a compact hash-set matcher for very large literal alternations (French verb lists that exceed PCRE2's compiled-size limit), and a thread-local reusable match-data object; `chunk_re` regexes are precompiled at load; matcher tokens cache `no_real_pos`/`has_tagged`; pattern matching uses stack buffers and first-token prechecks; UTF-8 helpers have ASCII fast paths; the English MaxEnt chunker prehashes feature lists. Release conformance takes ~6 s for Spanish, ~27 s for English and ~35 s for French.
- Limits/robustness: empty text, malformed XML, unusual Unicode, very long sentences and concurrent checking are part of the test plan; continuous fuzzing is planned for Phase 4.

## 5.3 Supporting More Languages

LanguageTool supports ~30 languages; each module may have:

- `grammar.xml` (and sometimes other XML: `grammar-l2-*.xml`, `style.xml`), `disambiguation.xml`, `entities.ent`, `multiwords.txt` (not all), POS dictionaries (Morfologik or language-specific formats), synthesis dictionary, `added.txt`/`removed.txt` (not all), `MessagesBundle_*.properties`, `tagset.txt`.
- Its own tagger and tokenizer (different POS tagsets; the rule engine is tagset-agnostic: POS values are strings and `postag` regexes match them).
- Its own disambiguator (XML + chunkers; some languages use models or additional Java rules).
- Generic filters and language-specific filters.
- Non-XML Java rules (Hunspell/Morfologik spelling, n-grams, repetitions, punctuation, etc.).

Strategy for new languages:

1. Use the language-pack interface and existing generic engine; add only the callbacks/data the language needs.
2. Port language-specific filters and auxiliary data on demand.
3. Spelling is provided by the synthetic Morfologik rule layer (`src/core/spelling.c` + `src/core/speller.c` + `hunspell/*.txt`); packs supply `prepareLineForSpeller` and suggestion hooks. See `MORFOLOGIK_RULE_ES`, `MORFOLOGIK_RULE_EN_US`, `MORFOLOGIK_RULE_IT_IT`, `MORFOLOGIK_RULE_SK_SK`, `MORFOLOGIK_RULE_RO_RO` and `FR_SPELLING_RULE`. Languages with Hunspell dictionaries use `HUNSPELL_RULE` via `src/core/hunspell.c` (optional `libhunspell`).
4. Reuse the SRX engine with the language's `segment.srx` map code (or provide a fallback abbreviation callback).
5. Validate with `ll-conformance --lang <code>` and unit tests; compare tokenizer/tagger edge cases against LanguageTool's Java classes when in doubt.

## 5.4 Portability Checklist

- [x] Read CFSA2, CFSA (v1) and FSA5 with explicit types and bounds checks.
- [x] UTF-8 decoding/encoding for tokenizer/tagger/case handling via vendored `utf8proc`.
- [x] Unicode `ToLower`/`EqualFold`/uppercase helpers (watch `İ`, `ß`, etc.).
- [x] PCRE2 UTF+UCP regex layer with Java compatibility (`(?iu)` handling, `\—`, `\uXXXX`, nested quantifiers, `(?=.)` non-empty handling, anchoring `\A(?:...)\z`, longest-valid `$N` replacements).
- [x] Semantics of `SENT_START`/`SENT_END`/`UNKNOWN`/`whitespace_before`/exceptions/AND/unify/antipatterns documented in docs 02–03.
- [x] `RuleWithMaxFilter`, `suppress_misspelled` (dropping a match with no suggestions) and suggestion deduplication.
- [x] Preserve `SENT_END` and flags when replacing readings during disambiguation.
- [x] Load `entities.ent` and expand entities before parsing XML; inline DOCTYPE entities supported.
- [x] `min>1`, `max`, `skip`, `skip=-1`, `min=0` supported and covered by conformance.
- [x] Configurable tokenizer/sentence splitter per language; no hardcoded Spanish abbreviations in core.
- [x] Pack callbacks: tokenizer, token preparation, abbreviation, multitoken line preparation, filters; tagger additional tags.
- [x] Conformance harness with per-language support (`--lang`).
- [x] ASan/LeakSanitizer tests, concurrency test and unit tests for tokenizer/tagger/filters/SRX.
- [ ] Continuous fuzzing (libFuzzer/AFL) and CI matrix on all platforms (planned).
- [x] Document licenses of each data pack (`data/es/LICENSE-*.txt`, `data/gl/LICENSE-LanguageTool.txt`, `data/en/LICENSE-*`, `data/en/NOTICE-OpenNLP.txt`, `data/fr/LICENSE-LanguageTool.txt`, `data/fr/README_lexique.txt`, `data/fr/hunspell/README_fr.txt`).

## 5.5 Roadmap

1. **Phase 1 (done):** generic C core + Spanish pack; public API, CLI, conformance harness.
2. **Phase 2 (done):** Spanish filters, Morfologik speller, multitoken speller, English auxiliary tagger/`IsEnglishWordFilter`, global disambiguation (`_IS_URL`), `<regexp>` rules, SRX sentence splitting and URL joining → full Spanish conformance (6651/6651).
3. **Phase 3 (done):** language-pack abstraction, Galician pack (702/702), Italian pack (275/275), Danish pack (233/233), Slovak pack (352/352), Romanian pack (457 rules, 1154/1154), packaging/install, language-pack guide.
4. **Phase 4 (in progress):** English pack (6162 rules, 23381/23381 examples including main style.xml and `en-US` variant extras) with native OpenNLP tokenizer/POS/chunker models, English filters/synthesizer and speller; all Java rules (108/108) implemented natively in C; main `style.xml` rules for Spanish (1735 rules, 7044 examples), English and French (6984 rules, 17873 examples) with `RepeatedPatternRuleTransformer` support; spellers for all eight languages (Morfologik for es/en/it/sk/ro/fr, Hunspell for gl/da); API v1.0 hardening; `ll-data` compiled packs (done; all eight languages pass conformance from pack-only directories); bindings (Python done; WASM/LSP planned), performance work, fuzzing/CI and more languages.

See [PLAN.md](PLAN.md) for the concrete plan and progress log.

### 5.6 Adding a language pack (Galician as example)

1. **Copy the LanguageTool data** for the language into `data/<code>/` in the companion `liblanguage-data` repository (then fetch it into the library checkout with `python3 scripts/fetch_data.py`): `grammar.xml`, `disambiguation.xml`, `multiwords.txt` (if present), POS/synthesis dictionaries and `.info` files, tag lists, `segment.srx`, and the upstream license notice. Keep these files unmodified.
2. **Implement a pack loader** in `src/lang/<code>/<language>.c` that fills `ll_language`: initialise the arena, tagger (`ll_tagger_init`), optional `additional_tags`, synthesis dictionary, grammar (`ll_grammar_load`, passing `entities.ent` only if the XML uses an external DTD), disambiguator (`ll_disambiguator_load` with optional global rules, multiword flags and global spelling chunker), optional speller/multitoken, and SRX (`ll_srx_load` with the language's map code, e.g. `gl_two`). Call `ll_language_start()` first, and load what the speller needs before the `rules:` label: `ll_engine_load_speller()` stops there, and a later load goes on from it.
3. **Provide `ll_language_ops` callbacks**: tokenizer, token preparation (apostrophes/Unicode), abbreviation check, multitoken line preparation, filter support and filter dispatch/load/free. Put language-specific filters under `src/lang/<code>/`.
4. **Register the loader** in the `ll_language_loaders` table in `src/core/engine.c` and add the sources to `CMakeLists.txt`. Keep language-specific logic out of `src/core/`.
5. **Validate** with `ll-conformance --lang <code>` (positive examples use single-sentence analysis for the `gl|eo|br|ca|zh` LanguageTool special case; negatives use normal SRX splitting), unit tests for tokenizer/tagger/filters in `tests/test_unit.c`, and an ASan/LeakSanitizer run. Compare tokenizer/tagger edge cases against LanguageTool's Java classes when in doubt.
6. **Package**: the install rules copy `data/<code>` under `share/liblanguage/<code>`; default data lookup uses `LL_DATA_ROOT/<code>`. Loaders should check for `grammar.pack`/`disambiguation.pack` in `data_dir` before falling back to XML (see `docs/07-data-packs.md`), and `ll-data compile data/<code>` should pass a pack-only conformance run. Document the new language in `README.md`, `AGENTS.md` and `docs/PLAN.md`.

## 5.7 Risks and Open Decisions

- **Regex**: PCRE2 is the chosen engine; Java-specific syntax is normalized in `src/core/regex.c` and validated by conformance gates.
- **Multilingual tagger**: some languages use Morfologik dictionaries; others need different resources. The tagger interface is a black-box callback returning readings, not tied to FSA types in the public API.
- **Data format**: original XML remains the source of truth; `ll-data` compiled packs (version 3) are preferred automatically when present, with XML fallback. Packs cover grammar/style/disambiguation XML; dictionaries and text resources remain native files.
- **Licenses**: LGPL on data and code; static linking obligations should be reviewed before offering static-link distributions.
- **Performance**: matcher is O(positions × tokens × readings); profile long texts and consider indexes by first token/tag (as LanguageTool does with token hints/anchors) and per-thread buffers.
- **Sentence splitting**: SRX is implemented and used for all thirteen packs; the heuristic fallback is only for packs without SRX data.
