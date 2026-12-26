# liblanguage — Project Plan

**Goal:** build **liblanguage**, a portable C library that provides native, Java-free grammar checking for multiple languages using LanguageTool's rules and dictionaries as the data source.

**Current status:** Spanish (1735 rules, 7046/7046 examples including main `style.xml` and `grammar-extension.xml`), Galician (308 rules, 702/702 examples), Italian (141 rules, 275/275 examples), Danish (78 rules, 233/233 examples), Slovak (170 rules, 352/352 examples), Romanian (457 rules, 1154/1154 examples), English (6162 rules, 23381/23381 examples including main `style.xml` and `en-US` variant extras; `en-GB`/`en-AU`/`en-CA`/`en-NZ`/`en-ZA` variants also pass main style.xml and their variant extras) and French (6984 rules, 17873/17873 examples including main `style.xml`), Asturian (71 rules, 125/125 examples), Breton (675 rules, 1834/1834 examples) and Portuguese (`pt` 7422/7422, `pt-PT` 8350/8350, `pt-AO`/`pt-MZ` 7440/7440, `pt-BR` 7657/7658 because of one variant-dependent upstream example) and German (`de` 11503/11505, `de-DE`/`de-AT` 11567/11569, `de-CH` 11568/11570; two known upstream examples) and Catalan (`ca` **24876/24892** (9406 rules), `ca-ES-valencia` **24816/24898** (9410), `ca-ES-balear` **24852/24892** (9406); known upstream examples) pass conformance with 0 skipped filters and 0 unsupported rules, both from XML and from compiled binary packs (version 3). Unit tests and ASan/LeakSanitizer runs are clean. All 108 LanguageTool 6.8 Java rules across the seven original base languages are implemented natively in C (68 unique IDs), including all spellers: Morfologik for Spanish, English variants, Italian, Slovak, Romanian and French (`FR_SPELLING_RULE`), and Hunspell for Galician and Danish via an optional linked `libhunspell`. The main `style.xml` files for Spanish (31 rules), English (535 rules) and French (1673 rules) are imported and loaded as pattern rules, and `grammar-extension.xml` adds 85 published liblanguage Spanish extension rules, with `RepeatedPatternRuleTransformer` (`min_prev_matches`/`distance_tokens`) implemented for the 15 transformed `REP_*` style rules. The language-pack abstraction is in place (`src/lang/es/`, `src/lang/gl/`, `src/lang/it/`, `src/lang/da/`, `src/lang/sk/`, `src/lang/ro/`, `src/lang/en/`, `src/lang/fr/`); raw data lives in the companion `liblanguage-data` repository and is fetched/verified into ignored `data/` by `scripts/fetch_data.py`, installation installs those eight data packs, `ll-data` compiles versioned binary packs, GitHub Releases publish user-facing `.llpack` bundles, and the C API/CLI tools/Python bindings are available. After the performance pass, full conformance takes ~6 s for Spanish, ~27 s for English and ~35 s for French in Release. API v0.2 (ABI version 1) adds versioned structs, introspection, rule/category options, public speller API, explicit-length/sentence checks, cancellation/limits and a first-token/POS rule index for `ll_check`. See the progress log at the end of this document.

## 1. Target Architecture (Summary)

- **Name:** `liblanguage` (C library, C11, no Java).
- **Core:** language-independent engine: data loading, rule model, pattern matcher, disambiguator actions, unifier, suggestion/synthesis pipeline, filter interface, SRX engine, conformance harness.
- **Language packs:** per-language data + callbacks: tokenizer, token preparation, tag-word, chunker, abbreviation lookup, multitoken line preparation, additional tags, filter support/dispatch, SRX language code, multiword chunker flags; implemented packs: Spanish (`es`), Galician (`gl`), Italian (`it`), Danish (`da`), Slovak (`sk`), Romanian (`ro`), English (`en` + variants), French (`fr`).
- **Dependencies:** PCRE2 10.43 or newer (`libpcre2-8`), libxml2 (optional with `LL_USE_XML=OFF`), vendored `utf8proc`; optional `libhunspell` linked when found (`LL_USE_HUNSPELL=OFF` disables it) for Hunspell spelling; no GLib.
- **Data:** original LanguageTool XML rules, entities, multiwords and Morfologik dictionaries remain the source of truth; `ll-data` compiles grammar/disambiguation XML into versioned binary packs (`grammar.pack`, `disambiguation.pack`) that language loaders prefer at runtime for faster startup, smaller memory footprint and no runtime XML parsing, falling back to XML when packs are absent.
- **Public API:** opaque handles, UTF-8 byte offsets, 1-based line/column, explicit errors, thread-safe read-only loaded data, per-call mutable state.
- **License:** LGPL-2.1-or-later for code; each data pack retains its upstream license and notices.

Details: [`05-c-library-multilingual.md`](05-c-library-multilingual.md).

## 2. Phased Plan

### Phase 1 — liblanguage core skeleton and Spanish pack — completed

Deliverables:

- Repository/CMake layout: `include/liblanguage/`, `src/core/`, `src/lang/es/`, `tools/`, `tests/`, `docs/`; raw language data is in companion `liblanguage-data` and fetched into ignored `data/` via `scripts/fetch_data.py`.
- Core primitives: arena/UTF-8 helpers (vendored `utf8proc`), CFSA2/Morfologik dictionaries, PCRE2 regex layer with Java compatibility, libxml2 XML loader with entity expansion, pattern/template model.
- Rule engine: `grammar.xml` loader (rulegroups, phrases, unification, examples), matcher (tokens, POS, exceptions, `<and>`/`<or>`, `skip`/`min`/`max`, markers, references, unification, antipatterns, `RuleWithMaxFilter`), suggestion/message rendering (`<match>`, backrefs, case conversion, synthesis, `include_skipped`, `suppress_misspelled`, deduplication and case adjustment).
- Spanish pack: tokenizer, tagger, multiword chunker, XML disambiguator, synthesizer, SRX sentence splitter.
- Tools: `ll-check` CLI (text/JSON) and `ll-conformance` harness; unit tests and sanitizer runs.

### Phase 2 — Full Spanish grammar conformance — completed

Scope:

1. **Filter framework** in C (per-language filter dispatch with argument parsing) and all Spanish filters:
   - `ConfusionCheckFilter`, `FindSuggestionsFilter`, `SpanishSuppressMisspelledSuggestionsFilter`, `MultitokenSpellerFilter`, `AddCommasFilter`, `AdvancedSynthesizerFilter`, `AdaptSuggestionsFilter`, `ApostropheTypeFilter`, `DateCheckFilter`, `PostponedAdjectiveConcordanceFilter`, `SpanishNumberInWordFilter`, `NewYearDateFilter`.
2. **`IsEnglishWordFilter`**: English auxiliary tagger/dictionary, 16 disambiguation rules and `_english_ignore_`.
3. **`<regexp>` rules** in the generic engine (e.g. `DOBLE_ESPACIO`), later extended with `<match>` suggestions for Galician.
4. **SRX sentence splitter** and **email/URL joining** in the tokenizer; validated against LanguageTool sentence-tokenizer tests.
5. **Morfologik `Speller`** and **`MultitokenSpeller`** ports, global `spelling_global.txt` chunker and `disambiguation-global.xml` rules.

Result: all Spanish rules and examples pass.

### Phase 3 — Multilingual architecture and additional languages — completed

Scope:

1. **Language-pack API** in C (`ll_language_ops` + loader registry) and removal of language-specific logic from `src/core/`.
2. **Galician pack** (`src/lang/gl/`, `data/gl/`): tokenizer, additional tags, synthesis dictionary, multiword chunker, XML disambiguator, shared `AdvancedSynthesizerFilter`, SRX segmentation; full conformance.
   **Italian pack** (`src/lang/it/`, `data/it/`): generic `WordTokenizer`, FSA5/ISO-8859-15 dictionary support, `BaseTagger` flags, synthesis, XML unifier disambiguator, `DateCheckFilter`, SRX segmentation; full conformance.
   **Danish pack** (`src/lang/da/`, `data/da/`): non-Romance (North Germanic) pack using generic `WordTokenizer`, FSA5 UTF-8 dictionary, `BaseTagger` flags, XML disambiguator and SRX segmentation; full conformance.
   **Slovak pack** (`src/lang/sk/`, `data/sk/`): Slavic pack using generic `WordTokenizer`, CFSA2 PREFIX-encoded dictionary, synthesis dictionary, extra grammar file (`grammar-typography.xml`) and SRX segmentation; full conformance.
3. **Packaging:** per-language data directories, licenses, pkg-config/CMake install, static/shared builds, data root configuration.
4. **Language-pack guide** in `docs/05-c-library-multilingual.md`.
5. **Data compilation tool** (`ll-data`): versioned binary pack format implemented for grammar and disambiguation XML; see `docs/07-data-packs.md`.

Acceptance criteria:

- Same C core library supports Spanish, Galician, Italian, Danish, Slovak and English with no language `if`s in core.
- All supported languages pass their complete conformance suites.
- Adding a new language is documented step by step.

### Phase 4 — Production hardening, English pack and ecosystem — in progress

Scope:

1. **English pack** (`src/lang/en/`, `data/en/`): English tokenizer/tagger, native OpenNLP 1.5 GIS MaxEnt tokenizer/POS/chunker models with `EnglishChunkFilter`, hybrid disambiguator, synthesizer extras, all English rule filters, speller/AvsAn data and full conformance (6162 rules, 23381/23381 examples including main `style.xml` and `en-US` variant extras; variant-specific extras and spellers for `en-GB`/`en-AU`/`en-CA`/`en-NZ`/`en-ZA`) — completed.
   **French pack** (`src/lang/fr/`, `data/fr/`): `FrenchWordTokenizer`/`FrenchTagger`, synthesis/number-to-words, XML + global disambiguation, multiword/spelling/hyphenated chunkers, all French filters, `FR_SPELLING_RULE` Morfologik speller, SRX and full conformance (6984 rules, 17873/17873 examples including 1673 main `style.xml` rules) — completed.
2. **Public API v0.2** and ABI policy: versioned structs (`struct_size`/`abi_version`), stable error codes, introspection/configuration, public speller API, explicit-length/sentence/cancelable checks, documented contract (remaining before 1.0: load diagnostics/unload, token/sentence analysis API, removing legacy debug options).
3. **Data compilation tool (`ll-data`)**: compiled/versioned binary packs implemented (`grammar.pack`, `disambiguation.pack`) with fast startup, smaller data/RSS and no runtime XML parsing when packs are present, while keeping original XML as source of truth for conformance — completed.
4. **Bindings**: Python ctypes bindings are implemented (`bindings/python/`); WebAssembly (optional), CLI/LSP or HTTP server and editor integration remain planned.
5. **Performance**: first pass completed (fast simple-regex matcher, PCRE2/JIT match-data reuse, token match caches, precompiled chunk regexes, UTF-8 fast paths, chunker feature hashing; Spanish conformance ~16 s → ~6 s, English ~1m49 → ~27 s). Remaining: per-rule timing, allocation profiling, deeper regex/POS prefiltering and optional parallel checking (first-token/POS rule index now used by `ll_check`).
6. **Robustness/security**: continuous fuzzing (libFuzzer/AFL) for data loaders and text checking; limits; sanitizer CI.
7. **Spelling module**: Morfologik speller and synthetic spelling rules implemented for Spanish (`MORFOLOGIK_RULE_ES`), English variants (`MORFOLOGIK_RULE_EN_*`), Italian (`MORFOLOGIK_RULE_IT_IT`), Slovak (`MORFOLOGIK_RULE_SK_SK`), Romanian (`MORFOLOGIK_RULE_RO_RO`) and French (`FR_SPELLING_RULE`), with plain-text dictionaries, ignore/prohibit lists, run-on/split suggestions and pack hooks; Galician/Danish `HUNSPELL_RULE` implemented through the optional linked libhunspell backend (`src/core/hunspell.c`). N-gram extensions remain optional.
8. **More languages** by priority, using the documented pack interface.
9. Release engineering: CI matrix (Linux/macOS/Windows), versioning, changelog, license audit.

Acceptance criteria:

- v1.0 release with stable API, passing tests and conformance gates for supported languages.
- Documented bindings and at least one integration example (CLI/server/LSP).
- Fuzzing and sanitizer runs clean on CI.

## 3. Milestones and Effort Overview

| Milestone | Outcome | Status |
|---|---|---|
| M1 | C skeleton: primitives, FSA, regex, XML, pattern engine, tests | Done |
| M2 | Spanish engine + CLI + conformance harness | Done |
| M3 | Filters, SRX, URL joining, `<regexp>`, English tagger → full Spanish conformance (6651/6651) | Done |
| M4 | Language-pack API + Galician/Italian/Danish/Slovak packs + packaging | Done |
| M4c | English pack (5627 rules, 21502/21502 examples, native OpenNLP models, variants) | Done |
| M4b | Data compilation tool (`ll-data`) and binary pack format | Done |
| M4d | Romanian pack (457 rules, 1154/1154 examples), manual synthesizer additions/removals | Done |
| M5 | Hardening, bindings (Python done; WASM/LSP planned), performance, release | In progress |

## 4. Immediate Next Steps

1. Add remaining **bindings** (optional WebAssembly/LSP) and an example consumer beyond the Python example.
2. Continue performance work: benchmark real `ll_check` latency, profile filters/speller and reduce remaining allocations (matcher hot paths improved: Spanish conformance ~6 s, English ~27 s; first-token/POS rule index now used by `ll_check`).
3. Add CI with sanitizers and fuzzing for XML/FSA/pack/text inputs.
4. Evaluate additional language packs using the documented pack interface (Polish, Greek and Arabic are candidates).
5. Optional pack extensions: compressed payloads, packing dictionaries/SRX/text resources, and a build-time `ll-data` pack generation step for distributions.

## 5. Risks, Open Decisions and Mitigations

| Risk / decision | Impact | Mitigation |
|---|---|---|
| Data format: runtime XML vs compiled binary | Startup, size, dependencies | Keep runtime XML loading as fallback/conformance source; `ll-data` compiles versioned packs with checksums, automatic loader preference and pack-only conformance gates. |
| Regex compatibility (Java vs PCRE2) | Rule mismatches across languages | Keep Java→PCRE2 normalization (`\uXXXX`, nested quantifiers, escapes, anchoring, replacements) and conformance gates per language. |
| Tagger abstraction for non-Morfologik languages | Multilingual support | Keep the tagger/additional-tags callbacks opaque; do not expose FSA types in the public API. |
| Filter portability | Language-specific rules | Generic filter dispatch through `ll_language_ops`; implement filters per pack with auxiliary data and licenses. |
| Unicode case mapping | Tagger/case rules differ on edge cases | Vendored `utf8proc`; test against LanguageTool tagger/tokenizer cases. |
| Performance of matcher on long texts | Latency | Profile; add first-token/tag indexes and per-thread buffers; avoid per-match allocations. |
| Static linking + LGPL | Distribution obligations | Document dynamic linking recommendation; provide relinkable objects/notices if static linking is offered. |
| Data updates from LanguageTool | Rule regressions | Conformance gate per language; pin data versions; keep upstream license notices. |

## 6. Definition of Done for v1.0

- `liblanguage` builds as a portable C library and CLI on Linux/macOS/Windows (CI), with no Java dependency.
- Spanish and Galician packs pass their full `grammar.xml` conformance suites; additional supported languages pass their gates.
- The core contains no language-specific conditionals; new languages work through the documented pack interface.
- Public API v1.0 is documented, tested under sanitizers/fuzzers, and has at least one example consumer (CLI or binding).
- `docs/` and `AGENTS.md` describe the library, architecture, language packs and testing workflow.

## 7. Progress Log

- **2026-12-20 — Initial C engine and Spanish pack.**
  - Created the C11/CMake project with arena/UTF-8 (vendored `utf8proc`), CFSA2/Morfologik dictionaries, PCRE2 regex layer with Java compatibility, entity expansion + libxml2 XML loading, pattern/template model, `grammar.xml` loader, matcher (exceptions, AND/OR, skip/min/max, unification, token refs, markers, antipatterns), suggestion/synthesis rendering, multiword chunker, `disambiguation.xml` actions (including `unify`), and Spanish tokenizer/tagger/sentence splitter/synthesizer loading.
  - Public API (`include/liblanguage/liblanguage.h`), `ll-check` CLI and `ll-conformance` harness implemented; unit tests and ASan/LeakSanitizer clean.

- **2026-12-20 — Filters, English tagger, speller, multitoken speller and `<regexp>` rules; full Spanish conformance.**
  - Implemented all Spanish rule filters: `ConfusionCheckFilter`, `PostponedAdjectiveConcordanceFilter`, `AddCommasFilter`, `ApostropheTypeFilter`, `AdaptSuggestionsFilter`, `AdvancedSynthesizerFilter`, `DateCheckFilter`, `NewYearDateFilter`, `FindSuggestionsFilter`, `SpanishSuppressMisspelledSuggestionsFilter`, `SpanishNumberInWordFilter`, `MultitokenSpellerFilter`.
  - Ported Morfologik `Speller` and `MultitokenSpeller`; added English auxiliary tagger + `IsEnglishWordFilter` (16 disambiguation rules), global `disambiguation-global.xml` rules (`_IS_URL`, etc.), global `spelling_global.txt` chunker (`NPCN000`), and `<regexp>` rule support (`DOBLE_ESPACIO`).
  - Result: **6651/6651 examples (100%)** across **1619 rules** (positive 3026/3026, negative 3590/3590, triggers 35/35; 0 skipped filters, 0 unsupported).

- **2026-12-20 — SRX sentence splitting and URL joining.**
  - Implemented a native SRX segmentation engine (`src/core/srx.c`) parsing LanguageTool's `segment.srx` with PCRE2; verified against all cases from LanguageTool's `SpanishSentenceTokenizerTest`.
  - Added email/URL joining to the Spanish tokenizer (matching `WordTokenizer.joinEMailsAndUrls`).
  - Conformance remains **6651/6651 (100%)**; unit tests and ASan/LeakSanitizer clean.

- **2026-12-20 — Language-pack ops, packaging, load-time fix.**
  - Introduced `ll_language_ops` callbacks and moved Spanish tokenizer, additional tags and filters into `src/lang/es/`.
  - Added install rules (library, public header, tools, data), `liblanguage.pc` and `LL_DATA_DIR`/`LL_DATA_ROOT` options.
  - Fixed O(N²) multitoken file loading: engine load time dropped from ~4.9 s to ~0.3 s; full conformance runs in ~13 s Release.
  - Added a 4-thread `ll_check` concurrency unit test and ported Spanish SRX sentence-tokenizer cases.

- **2026-12-20 — Slovak language pack (fifth language, Slavic).**
  - Added the Slovak pack (`src/lang/sk/`, `data/sk/`): generic `WordTokenizer`, CFSA2 PREFIX-encoded dictionary support (`TrimPrefixAndSuffixEncoder`), synthesis dictionary, extra grammar file loading (`ll_grammar_load_extra` for `grammar-typography.xml`), and SRX segmentation (`sk_two`).
  - Result: Slovak **352/352** examples (170 rules, 0 skipped/unsupported); Spanish, Galician, Italian and Danish unchanged; unit tests and Python bindings include Slovak.
  - Next language priority per project direction: English.

- **2026-12-20 — Danish language pack (fourth language, non-Romance).**
  - Added the Danish pack (`src/lang/da/`, `data/da/`): North Germanic language using generic `WordTokenizer`, FSA5 UTF-8 dictionary with `BaseTagger` flags, XML disambiguator and SRX segmentation (`da_two`).
  - Result: Danish **233/233** examples (78 rules, 0 skipped/unsupported); Spanish, Galician and Italian unchanged; unit tests and Python bindings include Danish.
  - The pack abstraction now covers Romance and non-Romance languages without core conditionals.

- **2026-12-20 — Italian language pack (third language).**
  - Added the Italian pack (`src/lang/it/`, `data/it/`): generic LanguageTool `WordTokenizer` port (`ll_word_tokenize`), `BaseTagger`-compatible tagging flags (lowercase→uppercase lookup), FSA5 reader support and ISO-8859-15 dictionary encoding conversion, synthesis dictionary, XML unifier disambiguator, Italian `DateCheckFilter`, and SRX segmentation (`it_two`).
  - Moved shared filter argument parsing and reference indexing (`ll_filter_args_parse`, `ll_filter_arg`, `ll_filter_ref_index`) into `src/core/filters.c`; Spanish filters now use it and Italian's date filter uses it too.
  - Added Italian tests to `tests/test_unit.c` (generic tokenizer, email/URL joining, ISO-8859-15 tagger, lowercase→uppercase tagging, `DateCheckFilter`) and Python bindings.
  - Result: Italian **275/275** examples (141 rules, 0 skipped/unsupported); Spanish 6651/6651 and Galician 702/702 unchanged; unit tests and Python bindings pass.

- **2026-12-20 — Public API hardening (API v1.0 contract).**
  - Added `ll_status` error codes (`LL_OK`, `LL_ERROR_INVALID_ARGUMENT`, `LL_ERROR_OUT_OF_MEMORY`, `LL_ERROR_UNSUPPORTED_LANGUAGE`, `LL_ERROR_LANGUAGE_NOT_LOADED`, `LL_ERROR_LOAD_FAILED`, `LL_ERROR_CHECK_FAILED`) and `ll_status_name()`; public functions now return specific codes. `ll_last_error()` is cleared at the start of `ll_engine_new`/`ll_engine_load_language`/`ll_check` and set on failure.
  - Documented the complete public contract in `include/liblanguage/liblanguage.h` and `docs/06-c-api.md`: status codes, error handling, ownership/lifetimes, offsets, options, thread safety and examples.
  - Shared-library build now uses `-fvisibility=hidden` with `LL_API` on public symbols (verified with `nm -D`: only public `ll_*` symbols exported); tools/tests that use internal helpers link the object library directly. `ll-conformance` and `ll-test-unit` are built from `language_objects`, while `ll-check` and Python bindings use the shared library.
  - Added `test_public_api` to `tests/test_unit.c`: status codes/names, version string, argument validation, load failure recovery, unloaded language, NULL/out-of-range accessors, empty text, rule filtering, error clearing and thread-local errors.
  - Python bindings expose `LanguageError.status`; tests updated.

- **2026-12-20 — Python ctypes bindings.**
  - Added `bindings/python/liblanguage.py` (standard-library-only ctypes wrapper for engine creation, language loading, check options, matches with UTF-8 byte offsets and decoded matched text, errors, context manager, library/data discovery via environment variables or defaults), `bindings/python/example.py`, `bindings/python/test_liblanguage.py` (8 tests covering Spanish, Galician, rule filtering, multibyte offsets, multiline offsets, errors, data_root/context manager and concurrent checks), `bindings/python/pyproject.toml` and `bindings/python/README.md`.
  - CMake installs `liblanguage.py` under `share/liblanguage/python/` and registers the Python tests as CTest `python-bindings` when Python 3 and a shared build are available.
  - `ctest --test-dir build` passes both `unit` and `python-bindings`.

- **2026-12-20 — Galician language pack and completed language-pack abstraction.**
  - Added the Galician pack (`src/lang/gl/`, `data/gl/`): exact port of `GalicianWordTokenizer` (decimal commas, dotted/spaced numbers, dates, ordinals, colon times, email/URL joining, including LanguageTool's Java `replaceAll` overlap and hyphen-date quirks), `GalicianTagger` (`-mente` adverbs and `auto-`/`re-` prefixed verbs), synthesis dictionary, `multiwords.txt` chunker (`allowFirstCapitalized=false`, `allowAllUppercase=false`, `allowTitlecase=false`, `removePreviousTags=false`), inline-entity XML disambiguator, shared `AdvancedSynthesizerFilter`, and SRX segmentation (`gl_two`).
  - Completed the pack boundary: `ll_language_ops` covers tokenizer, token preparation, abbreviation lookup, multitoken line preparation, filter support/dispatch/loading/freeing; `engine.c` uses a language-loader registry; Spanish multitoken line preparation moved to `src/lang/es/spanish.c`.
  - Generic engine fixes required by Galician data: Java `\uXXXX` escapes and nested quantifiers (`*{1,}`) in regex normalization; `<regexp>` rule `<match regexp_match/regexp_replace>` suggestions; empty `<exception/>` ignored while `<token/>` remains a wildcard; `<regexp>` rules match over sentence text including leading/trailing whitespace; upper/lower-first case conversion skips non-alphanumeric prefixes; synth dictionary separator scan starts after the trim-code byte; Java `$N` replacement handles unmatched groups in patterns with capture groups.
  - Conformance harness: `--lang` option (default `es`) and LanguageTool's single-sentence behavior for Galician positive examples.
  - Packaging: install copies both `data/es` and `data/gl`; `LL_DATA_ROOT` defaults to the parent of `LL_DATA_DIR` (or source `data`); pkg-config `datadir` points to the data root.
  - Result: Spanish **6651/6651** (1619 rules, 0 skipped/unsupported), Galician **702/702** (308 rules, 0 skipped/unsupported); unit tests and ASan/LeakSanitizer clean on both suites.
  - Added a step-by-step language-pack guide in `docs/05-c-library-multilingual.md`.
  - Remaining work: data compilation tool (`ll-data`), bindings (Python/WASM/LSP), performance work and additional languages.

- **2026-12-20 — English language pack (sixth language, full conformance).**
  - Added the English pack (`src/lang/en/`, `data/en/`): `EnglishWordTokenizer` port (contraction splitting, apostrophe patterns, hyphen rules, typographic-apostrophe normalization), `EnglishTagger`, native OpenNLP 1.5 GIS MaxEnt tokenizer/POS/chunker models with `EnglishChunkFilter` and `tags.tagdict`, `EnglishHybridDisambiguator` (global `spelling_global.txt` chunker, `multiwords.txt` chunker, English rules, `disambiguation-global.xml`), `EnglishSynthesizer` (`+DT`/`+INDT`, `a`/`an` data), all English rule filters, `en_US` speller and SRX segmentation (`en_two`).
  - Added `data/en/` resources: LanguageTool English grammar/disambiguation/multiwords/entities data, dictionaries and tags, `en_US.dict/.info`, `english.dict/.info`, AvsAn `det_a.txt`/`det_an.txt`, OpenNLP models and license/notice files (`LICENSE-LanguageTool.txt`, `LICENSE-english-pos-dict.txt`, `LICENSE-OpenNLP.txt`, `NOTICE-OpenNLP.txt`).
  - Core engine improvements: grammar antipatterns now immunize tokens (LanguageTool `IMMUNIZE`) instead of blocking by range overlap; token references substitute mixed text templates, apply `regexp_match`/`regexp_replace`/`case_conversion` and resolve inside `<and>` groups; `<pattern raw_pos="yes">` uses a pre-disambiguation token snapshot (`ll_rule_match_sentence_ex`); `test_all_readings` shares `prevMatched` across a candidate loop; disambiguation `add` replaces a trailing no-POS reading; XML entity expansion ignores declarations inside comments; Java character-class intersection `[...&&...]` is normalized; suggestion rendering trims a leading space after an empty optional backref.
  - Conformance harness fixes: all `<marker>` tags are stripped (examples with multiple markers) and English receives pre-disambiguation tokens.
  - Result: English **21351/21351** examples (5572 rules, positive 9042/9042, negative 12127/12127, triggers 182/182, 0 skipped/unsupported); Spanish, Galician, Italian, Danish and Slovak unchanged; unit tests, Python bindings and ASan/LeakSanitizer runs include English.

- **2026-12-20 — Native spelling rules (`MORFOLOGIK_RULE_ES`, `MORFOLOGIK_RULE_EN_US`).**
  - Copied the missing LanguageTool `hunspell/*.txt` spelling/ignore/prohibit lists into `data/es/hunspell/` and `data/en/hunspell/` (plus `data/en/en-US-GB.txt`).
  - Extended `speller.c` with plain-text dictionaries, ignore/prohibit metadata defaults, binary+plain `isMisspelled`, `getSuggestions` for distances 1–3 with replacement pairs, run-on words, frequency fallback and case conversion; kept `findSimilarWords` binary-only for existing filters.
  - Added `src/core/spelling.c` (synthetic rule, ignore/prohibit/tagged/URL/email/length filtering, split/join word handling, suggestion pipeline, overlap priority) and pack hooks in `src/lang/es/spanish_spelling.c` and `src/lang/en/english_spelling.c` (Spanish suggestion ordering and camel/digit top suggestions; English curated top suggestions, hyphen-part suggestions and no-suggest filtering).
  - Integrated spelling rules into `ll_check()` with rule selection, result metadata (`TYPOS` / `misspelling`) and overlap filtering against grammar rules.
  - Added Spanish and English spelling unit tests (including the report's probe cases) and Python binding tests; all conformance baselines remain 100%.

- **2026-12-20 — Compiled data packs (`ll-data`).**
  - Added `src/core/pack.c` and `tools/ll-data.c` (`compile`, `grammar`, `disambig`, `info`) implementing version 1 of the `LLPK` binary pack format: 20-byte header (magic, version, kind, payload size, FNV-1a checksum), interned string table, LEB128/zigzag varints, shared-pattern deduplication (rulegroup antipatterns are stored once), full rule/template/example/unifier serialization for grammar packs and rule/unifier serialization for disambiguation packs; regexes are recompiled on load.
  - Language loaders for `es`, `gl`, `it`, `da`, `sk` and `en` now prefer `grammar.pack` and `disambiguation.pack` when present in the data directory and fall back to XML otherwise; `ll-data compile` merges `grammar-typography.xml` (Slovak) and `disambiguation-global.xml` (Spanish/English) into the respective packs and uses `entities.ent` when present.
  - Verified all six packs from pack-only data directories: Spanish 6651/6651, Galician 702/702, Italian 275/275, Danish 233/233, Slovak 352/352, English 21351/21351 (all 100%, 0 skipped/unsupported).
  - Measured improvements (Release): Spanish grammar pack 2.14 MB XML → 1.15 MB pack, load 0.105 s → 0.071 s; English grammar 8.30 MB → 4.77 MB, load 0.384 s → 0.246 s; English full startup 0.57 s → 0.42 s and peak RSS ~202 MB → ~153 MB.
  - Added pack round-trip, corruption rejection and pack-only public-API loading tests to `tests/test_unit.c`; documented the format, CLI and validation workflow in `docs/07-data-packs.md`.

- **2026-12-20 — Performance pass (matcher, regex, UTF-8 and English chunker).**
  - Added a fast full-match matcher in `src/core/regex.c` for simple patterns (ASCII literal alternations, fixed literal/class/`.` sequences, and fixed prefix/suffix with `.*`); complex patterns and non-ASCII subjects fall back to PCRE2. Fallback matching uses `pcre2_jit_match` with explicit lengths and a thread-local (C11 `tss_t` with destructor) reusable `pcre2_match_data`, avoiding per-match allocation.
  - Optimized UTF-8 helpers (`ll_utf8_decode/encode`, case conversion, character classification, single-pass ASCII case-fold comparison) and matcher hot paths: cached per-token `no_real_pos`/`has_tagged` flags, inlined pattern-token matching, stack buffers for positions and `<and>` checks, precomputed pattern metadata, and a fast first-token precheck in `ll_pattern_match`.
  - Precompiled `chunk_re` regular expressions into `ll_pattern_token.chunk_re` during XML/pack loading instead of compiling them per token test (English has 2676 `chunk_re` patterns); pack loading compiles them too.
  - English MaxEnt chunker: precomputed `log(1/outcomes)`, feature-list lengths and FNV hashes (removing per-eval `strlen`/hashing), and replaced `snprintf` context construction in `chunk_ctx` with direct bounded copies.
  - Results (Release): Spanish conformance ~15.7 s → ~6 s (~2.6×); English conformance ~1m49 → ~27 s (~4×); Galician ~0.4 s → ~0.26 s. All six languages (XML and pack-only) remain 100%; `ll-test-unit` (including new `test_fast_regex`) and ASan/LeakSanitizer are clean. Startup load time increased slightly (~0.1 s for English) because chunk regexes and fast matchers are compiled eagerly; pack loading remains faster and uses less memory than XML.

- **2026-12-20 — Public API v0.2 (ABI v1): introspection, rule options, public speller and `ll_check` rule index.**
  - Bumped library version to 0.2.0 / ABI version 1 (`LL_ABI_VERSION`, `ll_abi_version()`, `SOVERSION 1`). `ll_check_options`, `ll_match`, `ll_language_info`, `ll_rule_info` and `ll_category_info` now carry `struct_size`/`abi_version`; options must be initialized with `ll_check_options_init()` or `LL_CHECK_OPTIONS_INIT` (ABI/size validated). Added statuses `LL_ERROR_CANCELLED`, `LL_ERROR_TEXT_TOO_LARGE`, `LL_ERROR_NOT_SUPPORTED`, `LL_ERROR_ABI_MISMATCH`, `LL_ERROR_NOT_FOUND`.
  - Introspection: supported/loaded language metadata (`ll_supported_language_count/info`, `ll_engine_language_count/info` with code/name/locale/features/data_dir/counts), rules (`ll_engine_rule_count/info/find_rule`, including the synthetic spelling rule), categories (`ll_engine_category_count/info`, including synthetic `TYPOS` when absent from XML). `ll_match` now exposes `category_name` and `rule_url`.
  - Check options and entry points: `rules`, `exclude_rules`, `categories`, `exclude_categories`, `include_spelling`, `max_suggestions`, `max_text_bytes`, cancellation callback (`ll_cancel_fn`), plus `ll_check_text`/`ll_check_sentence`/`ll_check_sentence_text` and `ll_check_options_init`.
  - Public speller API for `es`/`en`: `ll_engine_get_speller`, `ll_speller_check`, `ll_speller_suggest`, `ll_suggestions_free`, personal dictionary add/remove and ignore/prohibit list mutations; languages without speller return `LL_ERROR_NOT_SUPPORTED`. Speller handle is borrowed from the engine; read-only calls are concurrent-safe, mutations are not.
  - Rule index (`src/core/rule_index.c`): `ll_check` now prefilters rules by first-token casefolded literal/regex-literal alternatives, exact POS tag, or inflected token/lemma, with always-run buckets for regexp/raw_pos/optional/dynamic/negated/wildcard first tokens. Verified zero misses against all positive/trigger conformance examples for Spanish and English; real `ll_check` English sample improved (85 chars ~20 ms → ~14 ms, ~982 chars ~302 ms → ~223 ms in Python bindings).
  - Hid vendored `utf8proc` symbols from the shared library (`nm -D` now exports only public `ll_*` functions). Added `test_api_v2`, expanded Python bindings (introspection/options/speller/check_sentence/17 tests) and updated docs/06, docs/05, README, AGENTS and bindings docs. All six conformance suites, unit tests, Python bindings and ASan remain clean.

- **2026-12-20 — Complete language bundles (`.llpack`) with manifest, optional zlib compression and VFS loading.**
  - Added `src/core/bundle.c`: `LLBD` v1 single-file bundle container (header checksum, per-entry FNV-1a checksums, optional per-entry zlib compression, safe index validation, entry lookup/read) and a thread-local VFS overlay wired into `ll_read_file()`/`ll_pack_exists()`.
  - Extended `ll-data` with `bundle <data-dir> <out.llpack> [--compress] [--no-compile] [--manifest FILE] [--language CODE] [--license TEXT] [--provenance TEXT] [--source TEXT]` and `bundle-info`. Bundles compile grammar/disambiguation packs in memory by default (skipping covered XML), include all remaining resources (dictionaries, OpenNLP models, SRX, wordlists, licenses, subdirectories), and embed an auto-generated `manifest.json` or a custom manifest.
  - `ll_engine_load_language` accepts a `.llpack` file or a directory containing `language.llpack`; loaders read resources through the VFS and the bundle is freed after load. Corrupt/truncated bundles and checksum/decompression errors fail cleanly. Added `LL_FEATURE_BUNDLE_PACKS`; zlib is an optional configure dependency (`LL_HAVE_ZLIB`).
  - Measured: compressed Galician bundle ~4.1 MB (from 7.7 MB stored, 15 entries), compressed English bundle ~12.1 MB (41 entries); both load and check successfully from a single file. Added bundle round-trip/load/corruption tests to `tests/test_unit.c`; unit tests, Python bindings, six conformance suites (XML and pack-only) and ASan remain clean.

- **2026-12-20 — Public token/sentence analysis API, language unload and structured load diagnostics.**
  - Added `ll_analyze`/`ll_analyze_text` returning an opaque `ll_analysis` handle with `ll_analysis_sentence_count/get` and `ll_analysis_token_count/get`: UTF-8 byte offsets, 1-based line/column, sentence index/boundary flags, token text and readings (`token`/`lemma`/`pos`, synthetic SENT_START/SENT_END/PARA_END filtered). Internal analysis function renamed `ll_analyze_text_internal` to avoid the public symbol clash.
  - Added `ll_engine_unload_language` (unloads all instances of a language and fixes remaining spelling/speller back-pointers) and `ll_engine_diagnostic_count/get` (`ll_diagnostic` with severity/code/message/rule_id; reports unsupported rules, unsupported filters and empty grammars).
  - Python bindings gained `Engine.analyze`, `Engine.unload_language`, `Engine.diagnostics`, `Analysis`/`AnalysisSentence`/`AnalysisToken`/`TokenReading`, `Diagnostic`; tests expanded to 18. Added `test_analysis_unload` to C unit tests and extended pack/bundle tests with an unsupported-rule diagnostic. Docs updated (docs/06, docs/05, README, AGENTS, bindings README).

- **2026-12-20 — Quality tooling: CI, fuzzing harnesses, benchmarks and data manifests/import helper.**
  - Added `.github/workflows/ci.yml` (Release build + ctest + six-language conformance + manifest verify + benchmark smoke; ASan build with unit tests and es/gl conformance; Clang libFuzzer smoke job).
  - Added `tests/fuzz/` libFuzzer harnesses for pack loading, bundle parsing/reading, XML grammar loading and text checking/analysis, plus seed corpora and CMake option `LL_BUILD_FUZZERS` (separate ASan/fuzzer-instrumented object library). Verified Clang build and smoke runs (`-runs=50/20`).
  - Added `tools/ll-bench.c` (`ll-bench`) measuring load/check/analyze latency, match count and peak RSS with `--json`, and `scripts/run_benchmarks.sh`.
  - Added `scripts/lt_data.py` (`manifest`, `verify`, `import`) with SHA-256 per-file manifests; generated and verified `data/<lang>/manifest.json` for all six packs. Documented fuzzing/benchmarks/CI/manifests in `docs/04` and README/AGENTS.

- **2026-12-20 — Optional libxml2-free pack-only build and built-in mini XML parser.**
  - Added `src/core/minixml.{c,h}` (self-contained XML DOM parser for elements/attributes/comments/PI/CDATA/predefined+numeric entities) and switched SRX (`segment.srx`) and English `tags.tagdict` parsing to it; libxml2 is now only required for XML grammar/disambiguation loading.
  - Added CMake option `LL_USE_XML` (default ON). With `-DLL_USE_XML=OFF`, libxml2 is not required/linked, `grammar.c`/`xml.c` are replaced by `grammar_stub.c`, XML declarations in `internal.h`/`pattern.c`/`disambig.c` are guarded, and `ll_parse_*`/XML loaders return clear errors. `ll-data bundle --no-compile`, `ll-check`, `ll-bench` and `ll-conformance` work with `.pack` files and `.llpack` bundles. CI gained a pack-only no-libxml2 job.
  - Verified no-XML build links only PCRE2/zlib (no libxml2), loads Spanish/Galician pack-only data and `.llpack` bundles, and passes Spanish 6651/6651 and Galician 702/702 conformance; normal build all six conformance suites remain 100%; ASan clean.

- **2026-12-20 — User rules file loading (`ll_engine_load_rules_file`).**
  - Added `ll_engine_load_rules_file(engine, code, xml_path)` to append user rules/categories from an extra LanguageTool grammar XML file to a loaded language, rebuilding the rule index and diagnostics (with rollback of rule/category counts on parse failure). Requires `LL_USE_XML=ON`; not concurrent with checks.
  - Python bindings gained `Engine.load_rules_file`; added C unit test and Python test verifying introspection, `ll_check` matching/indexing and failure handling. Docs updated.

- **2026-12-20 — Differential corpus tooling and user rules.**
  - Added `ll_engine_load_rules_file` (+ Python `Engine.load_rules_file`) for user grammar XML rules with index/diagnostics rebuild and rollback on parse failure.
  - Added `scripts/diff_languagetool.py` and `tests/corpus/<lang>.txt` to compare `ll-check --json` with a local LanguageTool CLI (UTF-16→UTF-8 offset conversion, rule ids and replacements). Sample run matches Spanish and Galician; detected missing non-XML Java rule `EN_A_VS_AN` in English.

- **2026-12-20 — Native Java-style rule framework and English `EN_A_VS_AN`.**
  - Added `ll_native_rule` to languages (counted in rule/category introspection, selectable/filterable by options, run after grammar rules before spelling).
  - Implemented `EN_A_VS_AN` (LanguageTool `AvsAnRule`) in `src/lang/en/english_native.c` with exact `getCorrectDeterminerFor` semantics (det_a/det_an sets, cleanup/delimiter handling, capitalization of suggestions, messages/short message/url/category MISC).
  - Differential corpus script now matches LanguageTool 6.6 for all six languages; added C and Python unit tests; all six conformance suites remain 100%.

- **2026-12-20 — English variants (`en-US`, `en-GB`, `en-AU`, `en-CA`, `en-NZ`, `en-ZA`).**
  - Imported variant Morfologik speller dictionaries/info (`en_GB/AU/CA/NZ/ZA`) from LanguageTool's `english-pos-dict.jar` into `data/en/hunspell/` and regenerated `data/en/manifest.json`.
  - English loader now selects variant config by language code (dictionary, spelling word list, rule id, US↔UK variant-map direction/message); added loader entries for all seven codes (12 supported language codes total). Python `Engine.load_language` maps variant codes to the base `en` data directory.
  - Spelling hook state supports bidirectional `en-US-GB.txt` mappings ("British English" in US, "American English" in non-US variants) with variant-specific rule ids/messages; added C and Python tests for variants and public speller; updated docs. All six base conformance suites remain 100%; differential corpus matches LanguageTool 6.6 on variants except the known Java rules `EN_WORD_COHERENCY` and `OXFORD_SPELLING_Z_NOT_S`.

- **2026-12-20 — Text-level native rules and English `EN_WORD_COHERENCY`.**
  - Extended `ll_native_rule` with an optional `text_match` callback (run once per check over all analyzed sentences) and data/free hooks; sentence-level native rules skip text-level entries. Imported LanguageTool's `coherency.txt` into `data/en/` and regenerated the manifest.
  - Implemented `EN_WORD_COHERENCY` (`WordCoherencyRule`): lemma-based variant tracking across sentences using `coherency.txt`, exact message/suggestion (`replaceFirst` case-insensitive lemma replacement + capitalization), category `MISC`, type `uncategorized`. Added C/Python tests; differential corpus on English variants now matches LanguageTool 6.6 apart from `OXFORD_SPELLING_Z_NOT_S` (variant style XML not imported) and LanguageTool CLI's trailing-whitespace incomplete-sentence quirk.

- **2026-12-20 — English variant grammar/style extras, extra packs and differential parity.**
  - Imported LanguageTool variant XML (`en-US`, `en-GB`, `en-AU`, `en-CA`, `en-NZ` `grammar.xml`/`style.xml`) into `data/en/<variant>/`; `en` now loads the `en-US` extras. Added `ll_grammar_load_extra_pack` (merges rules and deduplicates categories by id; XML extra loading also deduplicates categories) and `ll-data compile`/`bundle` now compile per-variant `<variant>/{grammar,style}.pack` (bundle removes the covered XML). Loaders prefer variant packs, falling back to XML when `LL_USE_XML=ON`.
  - Removed the extra spelling/grammar overlap drop in `ll_check` so overlapping matches are reported like LanguageTool. Fixed `scripts/diff_languagetool.py` to append a trailing space on both sides, avoiding LanguageTool CLI's final-sentence `ignoreForIncompleteSentence` quirk. Sample corpora now match LanguageTool 6.6 with zero differences for all six languages and all seven English codes.
  - New baselines: English `en`/`en-US` 5627 rules / 21502 examples; `en-GB` 5608 / 21551; `en-AU` 5576 / 21376; `en-CA` 5577 / 21377; `en-NZ` 5576 / 21376; `en-ZA` 5572 / 21351 (all 100%, XML and pack-only). Added C/Python tests for variant extras and regenerated `data/en/manifest.json`.

- **2026-12-20 — Generic Java rules implemented natively (first batch).**
  - Added `src/core/native_rules.c` with `ll_generic_native_rules_init` (called by the engine for every loaded language) and shared helper `ll_language_add_native_rule`; English keeps its own `EN_A_VS_AN`/`EN_WORD_COHERENCY` rules.
  - Implemented exact LanguageTool 6.6 logic and localized messages for: `COMMA_PARENTHESIS_WHITESPACE` (comma/parenthesis/full-stop/quote spacing, all 6 languages), `DOUBLE_PUNCTUATION` (all 6), `WHITESPACE_RULE` (repeated spaces, all 6), `UPPERCASE_SENTENCE_START` (all 6, with numeral/camelCase/URL/numbered-list exceptions), `SENTENCE_WHITESPACE` (gl/en), and `PUNCTUATION_PARAGRAPH_END` (gl/en, paragraph-end detection and 6 punctuation suggestions).
  - Added C/Python tests for each rule and updated Spanish introspection counts (1624 rules: 1619 grammar + spelling + 4 generic native rules). All six conformance suites remain 100%, differential sample corpora still match LanguageTool 6.6, ASan clean.

- **2026-12-20 — Romanian pack, generic Java-rule inventory and manual synthesizer.**
  - Added Romanian (`ro`) language pack (`src/lang/ro/romanian.c`): exact `RomanianWordTokenizer` delimiter set, BaseTagger lowercase→uppercase lookup, FSA5 UTF-8 POS/synth dictionaries, XML disambiguator, Romanians speller (`MORFOLOGIK_RULE_RO_RO`) and SRX (`ro_two`). Data copied to `data/ro/` with manifest. Conformance: 457 rules, **1154/1154 (100%)** (positive 769/769, negative 385/385, 0 skipped/unsupported).
  - Added generic native Java rules for all languages (`src/core/native_rules.c`): `COMMA_PARENTHESIS_WHITESPACE`, `DOUBLE_PUNCTUATION`, `WHITESPACE_RULE`, `UPPERCASE_SENTENCE_START` (es/gl/it/da/sk/en/ro), `SENTENCE_WHITESPACE` and `PUNCTUATION_PARAGRAPH_END` (gl/en), with localized messages/suggestions and unit tests.
  - Engine fix: implemented LanguageTool `ManualSynthesizer` additions/removals (`ll_synth_load_manual`) reading `added.txt`, `removed.txt` and `do-not-synthesize.txt` for all language packs; fixed Romanian `SA_IL_AJUTA` synthesis (5 forms from `added.txt`) and keeps all existing conformance suites at 100%.
  - Documented the complete LanguageTool 6.6 Java-rule inventory and pending list in `docs/08-java-rules.md` (108 Java rules across base languages, 37 implemented, 71 pending, 15 transformed `REP_*`).

- **2026-12-20 — Engine: Java regex flag semantics, SRX parity and manual synthesizer.**
  - `normalize_java_regex` now follows Java flag semantics: `\w`/`\d`/`\s`/`\b` (and negated forms) are ASCII by default and switch to Unicode inside Java `(?U)` scopes (mapped internally, never passed to PCRE2 as ungreedy); `(?u)` is handled by PCRE2 UTF+CASELESS. PCRE2 compiles with UTF+UCP for `\p{...}`/case folding. Synced `data/en/grammar.xml` `UNIT_SPACE[1]` with the upstream `(?U)` prefix (manifest regenerated).
  - SRX sentence splitting now matches LanguageTool on accented/non-ASCII words before periods (`Adiós. hola` stays one sentence, `Hola. mundo.` splits, Romanian `A spus șamd. șamd.` splits); conformance positive examples for Romanian are analyzed as single sentences (like Galician) to keep the 1154/1154 baseline.
  - Added unit tests for Java regex classes/boundaries/`(?U)` scoping/case folding and SRX cases; all 7 conformance suites remain 100%, differential corpora 0 differences, ASan clean.

- **2026-12-20 — Engine: picky rule levels (`tags="picky"`).**
  - XML loader parses `tags="picky"` on rules, rulegroups and categories (inherited by child rules); `ll_rule.picky` is serialized in pack format **version 2** (`LL_PACK_VERSION = 2`; category and rule flags) and native `PUNCTUATION_PARAGRAPH_END` is marked picky.
  - `ll_check_options.include_picky` (default 0, matching LanguageTool `Level.DEFAULT`; older smaller `struct_size` callers are accepted as 0), `ll_rule_info.picky`, Python `CheckOptions(include_picky=True)`/`RuleInfo.picky`, and `ll-check --picky`/`--level PICKY`.
  - Added C and Python tests for picky XML rules (`es DOBLE_ESPACIO`, `en UNIT_SPACE[1]`), native picky rules and old `struct_size` compatibility; all 7 conformance suites and differential corpora remain unchanged, pack-only conformance (ro) still 1154/1154.

- **2026-12-20 — Engine: overlap filtering, rule priorities and LanguageTool rule order.**
  - Implemented LanguageTool 6.6 `SameRuleGroupFilter` and `CleanOverlappingFilter` (`src/core/engine.c`), stable match ordering by start offset, and `ll_check_options.keep_overlapping_matches` (default 0 = clean overlaps like `JLanguageTool`; CLI `--keep-overlapping`; Python `CheckOptions(keep_overlapping_matches=True)`).
  - Implemented `Language.getRulePriority`: XML `prio` on rules/rulegroups/categories (innermost nonzero wins, serialized in pack v2), `ll_rule_info.priority`, exact 6.6 priority maps/prefix rules for Spanish (55 entries), Galician (19 switch cases), English (328 entries) and British English overrides, English `-50` default style priority, picky penalty and comma/newline suggestion adjacency. Added `src/core/rule_priority.c` and `ll_language_ops.rule_priority_for_id`.
  - Reordered execution to native rules first (text-level rules at their native position), then grammar rules, with spelling before grammar for es/it/sk/ro and after for en, matching LanguageTool active-rule order (fixes e.g. `Hello  world.` choosing `CONSECUTIVE_SPACES` over `WHITESPACE_RULE`).
  - Differential script now passes `--clean-overlapping` to the LanguageTool CLI (its default is off; API default is on). Added C/Python tests for priorities, XML `prio` inheritance, picky penalty, same-rule-group filtering, tie-breaking, longer-match preference and `keep_overlapping_matches`; differential corpora remain at 0 differences across all 7 languages and English variants.

- **2026-12-20 — Engine: English suggestion filter and fast regex matcher expansion.**
  - Implemented English `Language.filterRuleMatches` in `result_add_match` (before overlap filtering, matching LanguageTool pipeline order): for matches longer than 2 UTF-16 units starting with `'`, prefix a space to suggestions that do not start with `'`, `’` or a space; for matches starting with `n't`, prefix a space to suggestions that do not start with `n't`/`n’t`; deduplicate suggestions preserving order before `max_suggestions` truncation; mark `EN_SIMPLE_REPLACE*GRAMME*` matches as `locale-violation`.
  - Extended the fast ASCII full-match regex matcher (`src/core/regex.c`) to handle top-level alternations mixing fixed and prefix/suffix `.*` branches (`V.*|N.*`, `VB.*|MD`, etc.) and compile-time expansion of simple optional atoms/groups (`VBP?`, `NNP?S`, `NN(:UN?)?`), with PCRE2 fallback for unsupported constructs/non-ASCII. Unit tests cover all new forms; Spanish `ll_check` minimum latency dropped ~36% on the benchmark sentence and conformance remains 100% / differential 0 differences.

- **2026-12-20 — Engine: per-sentence candidate-start masks in the rule index.**
  - `ll_rule_index_build` now also indexes first-token POS regex patterns (`V.*`, `A.*|V.P.*`, etc.) by grouping rules by regex; `ll_rule_index_mark_masks` produces a per-rule bitset of candidate start tokens for each sentence (using a per-sentence POS-string -> matching-rules cache), while literal text/exact POS entries and always rules remain supported. `ll_rule_match_sentence_ex_masked` / `ll_pattern_match_masked` iterate only candidate starts; `ll_pattern_match` and `ll_rule_match_sentence_ex` keep their old APIs.
  - Callgrind on the Spanish benchmark: check instruction count ~1.13B → ~1.01B after the fast-regex and mask passes; minimum `ll_check` latency ~9.7 ms (original) → ~5.9–6.2 ms (~36–39% faster). All 7 conformance suites remain 100%, differential corpora 0 differences, ASan clean.

- **2026-12-20 — Engine: `temp_off` rules, quote-spacing parity and full-document differential mode.**
  - XML loader now treats `default="temp_off"` (rule/rulegroup/category) as disabled by default like `default="off"` (LanguageTool `setDefaultTempOff()` sets `defaultOff`); `include_disabled` enables both. Fixes e.g. English `HE_QUESTION` firing by default; added C/Python tests and docs.
  - `COMMA_PARENTHESIS_WHITESPACE` now matches LanguageTool's quote-spacing condition (`previous-previous token == " "` exactly), avoiding false positives on `\n« ` while keeping ` « `; added regression tests.
  - Differential script now runs LanguageTool on the full document instead of `--line-by-line` (avoids line-mode offset drift on multi-line corpora); sample differentials over 100–150 grammar examples per language show full pipeline parity except missing Java rules/spellers/data-version differences.
- **2026-12-20 — Engine: full English curated spelling suggestions (`getOnlySuggestions`).**
  - Replaced the partial 34-entry heuristic table in `src/lang/en/english_spelling.c` with the exact 69-entry LanguageTool 6.6 `AbstractEnglishSpellerRule.getOnlySuggestions` table generated into `src/lang/en/english_spelling_only.inc` (patterns compiled as full-match regexes at variant load into the per-language spelling state; replaceOnce/fixed/2-fixed actions). Fixes `english`→`English`, `spanish`→`Spanish`, `Profileration`→`Proliferation`, `Unecessary`→`Unnecessary`, `Hongkong`→`Hong Kong`, `Quillbots`→[`QuillBot's`,`QuillBot`], `tv`→[`TV`,`to`], `jist`→[`just`,`gist`], etc.
  - Added C/Python tests for curated suggestions; all conformance suites and differential corpora remain at 100% / 0 differences.

- **2026-12-20 — Engine: plain-dictionary suggestion parity and Romanian global spelling list.**
  - `sp_damerau_dist` now uses exact character equality for transpositions like Morfologik `Speller.ed` (normal character equality still uses `sp_are_equal`); fixes spurious case-folded transposition suggestions such as `vox` → `OVH`.
  - Plain word suggestions (`sp->plain_list`) are kept lexically sorted after loading files and single-word additions, matching Morfologik's sorted FSA traversal order for equal-weight suggestions (`vox` tail now matches LanguageTool: `Vue`, `YoY`, `cx`, `tvOS`).
  - Imported `spelling_global.txt` into `data/ro/` and load it as a plain speller word list in `romanian.c` (LanguageTool's `getAdditionalSpellingFileNames` loads `spelling_global.txt` for every language); fixes Romanian `stiri` → `Siri`. Manifest regenerated (22 files verified). Sample differential suggestion differences for English and Romanian are now 0.

- **2026-12-21 — Complete Java-rule inventory and all language spellers (Morfologik + Hunspell).**
  - Implemented the remaining LanguageTool 6.6 Java rules natively in C across `src/core/native_rules_extra.c`, `native_replace.c`, `native_compound.c`, `native_misc.c`, `native_repeated.c`, `native_style.c` and `native_units.c`: unpaired brackets/quotes, word/sentence/paragraph repetition and whitespace/paragraph rules, simple-replace/verb/wiki/cast/redundancy/wordiness/barbarism/profanity/diacritics/contraction/plain-English rules, compounds, specific-case, wrong-word-in-context, dash/apostrophe rules, repeated-words rules with synonym data/synthesis/anti-patterns, readability and too-often-used style rules, and metric/imperial unit conversion rules. Imported the required LanguageTool data files (`compounds.txt`, `replace*.txt`, `wikipedia.txt`, `wrongWordInContext.txt`, `specific_case.txt`, `diacritics.txt`, `redundancies.txt`, `wordiness.txt`, `contractions.txt`, `replace_profanity.txt`, `synonyms.txt`, etc.) into `data/{es,gl,en,ro,sk}` and regenerated manifests. All 108 Java rules (68 unique IDs) across the seven base languages now report as implemented, with per-rule IDs/suggestions/messages matching LanguageTool probes.
  - Added Italian and Slovak Morfologik spellers (`MORFOLOGIK_RULE_IT_IT`, `MORFOLOGIK_RULE_SK_SK`) with ISO-8859-15 dictionary support, suggestion hooks and data/plain lists.
  - Added `src/core/hunspell.c`, a POSIX `dlopen`-based optional libhunspell backend implementing LanguageTool's `HunspellRule` for Galician and Danish (`HUNSPELL_RULE`): VFS/bundle-safe temp extraction of aff/dic, WORDCHARS tokenization/masking, ignore/prohibit lists, split/join handling and suggestions. Imported `data/gl/hunspell/` and `data/da/hunspell/` (`*.aff`, `*.dic`, `spelling.txt`, `ignore.txt`, licenses) and regenerated manifests (gl 26 files, da 15 files). If libhunspell is unavailable the rule reports no errors; suggestion lists can vary with the libhunspell version.
  - Added C/Python tests for the new rules and spellers; updated stale introspection/bundle expectations (Spanish 1636 rules, English MISC category count). All seven conformance suites remain 100% from XML and from pack-only version 2 directories (es 6651/6651, gl 702/702, it 275/275, da 233/233, sk 352/352, ro 1154/1154, en 21502/21502); unit tests, CTest/Python bindings, ASan/LeakSanitizer runs and manifest verification are clean. Differential samples show full match parity for all seven languages except the known Italian/English SRX/data-version ellipsis differences and Hunspell suggestion-list differences; updated `docs/08-java-rules.md`, README, AGENTS and docs.

- **2026-12-21 — Main `style.xml` rules and `RepeatedPatternRuleTransformer`; pack v3.**
  - Imported LanguageTool 6.6 main `style.xml` for Spanish (31 expanded rules, 23 rule ids, including 13 `REP_*`) and English (535 expanded rules, 295 rule ids, including `REP_PASSIVE_VOICE` and `REP_THANK_YOU_FOR`) into `data/es/` and `data/en/` and regenerated manifests (es 37 files, en 74 files). Loaders load `style.pack` when present else `style.xml` after `grammar.xml` and before English variant extras; localized repetition short messages (`Repetición de una palabra`, `Word repetition`) are filled for rules with empty `<short>`.
  - Added rule fields `min_prev_matches` and `distance_tokens` (XML loader parses on `<rule>`/`<rulegroup>`, inherited by child rules; serialized in binary pack format **version 3**). Engine `run_repeated_rules` implements LanguageTool `RepeatedPatternRuleTransformer`: rules with `min_prev_matches > 0` are evaluated as text-level rules grouped by base rule id, matched per sentence, sorted and filtered by `SameRuleGroupFilter`, then tracked across sentences with token distances (default window `60 * min_prev_matches`, strict `<`, `distance_tokens` override); matches keep child rule full ids. `ll-data compile`/`bundle` now produce/consume `style.pack` and omit `style.xml` from bundles; loaders prefer `style.pack`.
  - Engine parity fixes exposed by style examples: template rendering now mirrors LanguageTool `PatternRuleMatcher.concatWithoutExtraSpace` when an optional `<match>` renders empty at the start of a suggestion (removes the leading space, e.g. `PASSIVE_VOICE_SIMPLE` active-voice suggestion); English synthesis implements BaseSynthesizer `_spell_number_` (number-to-words, e.g. `12` → `Twelve` for `SENT_START_NUM`); `COMMA_PARENTHESIS_WHITESPACE` no longer reports a missing space after a comma before a quote (`,"`).
  - New conformance baselines (XML and pack-only): Spanish 1650 rules / 6696/6696 examples (positive 3060/3060, negative 3601/3601, triggers 35/35); English 6162 rules / 23381/23381 examples (positive 9980/9980, negative 13210/13210, triggers 191/191); variants with main style.xml: en-GB 6143/23430, en-AU 6111/23255, en-CA 6112/23256, en-NZ 6111/23255, en-ZA 6107/23230. Unit tests and Python bindings include style/repeated-rule, `_spell_number_`, suggestion-spacing, comma-quote and pack-v3 round-trip checks. Differential samples (grammar + style examples) match LanguageTool 6.6 apart from known SRX/data-version ellipsis behavior and Hunspell/speller suggestion-list ordering differences; ASan/LeakSanitizer clean.


- **2026-12-21 — French language pack (`fr`, full conformance, packs and bundle).**
  - Imported LanguageTool 6.6 French data into `data/fr/` (`grammar.xml` 5311 rules, `style.xml` 1673 rules, `disambiguation.xml`, global `disambiguation-global.xml` from `languagetool-core.jar`, `segment.srx`, multiwords/spelling/hyphenated lists, compounds/replace/synonyms data, dictionaries and Hunspell/speller lists, auxiliary English tagger data, license/lexique notices) and generated `data/fr/manifest.json` (37 files).
  - Added `src/lang/fr/`: loader (`french.c`), `FrenchWordTokenizer` (`french_tokenizer.c`), `FrenchTagger` (`french_tagger.c`), synthesizer/number-to-words (`french_synth.c`), all French filters (`french_filters.c`) and `FR_SPELLING_RULE` Morfologik hooks (`french_spelling.c`), wired into CMake/engine introspection (14 supported language codes including English variants).
  - Engine/parser support added while reaching parity: `StringTools.trimWhitespace` semantics for token/exception text; leading literal `.`/`=` escaping in Java character classes (`[...]`); compact hash-set fallback for very large literal-alternation regexes (>PCRE2's compiled-size limit, French POS lists up to ~59 KB); `PARA_END` reading on the last sentence token; `raw_pos` antipatterns evaluated on post-disambiguation tokens while the pattern uses the pre-disambiguation snapshot; suggestion capitalization for skipped optional marker tokens; optional `LL_REGEX_ASCII_BOUNDARY` flag used by SRX while rule patterns keep Unicode `\b`; disambiguation `<match>` postag filtering for `<disambig>` actions; manual synthesis full tag parsing; `oe`→`œ` tagger fallback (`soeur`/`sœur`). Removed temporary debug instrumentation and fixed warnings.
  - French conformance (XML and pack-only, plus compressed `.llpack` bundle): 6984 rules tested, 0 skipped/unsupported, **17872/17872 examples** (positive 9167/9167, negative 8685/8685, triggers 20/20); all seven existing conformance suites remain 100%. Compiled French packs: grammar 5311 rules / 4,855,801 bytes, style 1673 / 764,760, disambiguation 1070 / 218,518; compressed bundle ~3.8 MB (37 entries). Release conformance ~35 s; load ~1.2 s.
  - Added C and Python tests for French tokenizer/tagger/rules/filters/speller/public speller, updated supported-language introspection expectations, run unit/CTest/ASan, documented French in README/AGENTS/docs 02/03/04/05/06/07/PLAN/THIRD_PARTY_NOTICES, and extended CI to run French conformance, manifests, bundle/pack-only conformance and benchmarks.

- **2026-12-21 — Repository split: library, raw data and release artifacts.**
  - Moved raw `data/{es,gl,it,da,sk,ro,en,fr}/` and `scripts/lt_data.py` to the companion `liblanguage-data` repository (initial snapshot commit + annotated tag `data-2026.12`, LanguageTool 6.6, 261 files / 250 manifest-tracked data files); main library repository no longer tracks raw data or generated packs/bundles.
  - Added `scripts/fetch_data.py` to download/extract and verify the pinned `liblanguage-data` snapshot from a GitHub tag archive, local checkout or local/remote archive (writes git-ignored `data/`, verifies every `data/<lang>/manifest.json` size/SHA-256). `.gitignore` ignores `/data/` and `/.data-repo/`.
  - Updated CI (`.github/workflows/ci.yml`) to check out the pinned data tag into `.data-repo` and install/verify `data/` in every job. Added `.github/workflows/release.yml` for `v*` tags: builds compressed `<lang>.llpack` bundles for all eight languages, verifies each bundle with pack-only conformance, and uploads them as GitHub Release assets; raw data remains in the data repository.
  - Guarded CMake data installation when `data/` has not been fetched; updated README/AGENTS/output docs and third-party notices for the new layout. Verified local fetch (`scripts/fetch_data.py --repo ../liblanguage-data`), tests and conformance still run against fetched data; library repository contains only code/docs/tests/tooling.

- **2026-12-21 — Fix invalid UTF-8 crash in PCRE2 JIT (fuzz-smoke).**
  - `fuzz_text` found that passing invalid UTF-8 bytes to `ll_check`/`ll_analyze` could reach `pcre2_jit_match` on a `PCRE2_UTF` subject and crash inside JIT-generated code (PCRE2 JIT assumes valid UTF-8). Added strict `ll_utf8_validate` in `src/core/utf8.c`, validated text inputs once in `check_impl`/`analyze_impl` (`LL_ERROR_INVALID_ARGUMENT`, error message "text must be valid UTF-8"), and added C tests for invalid UTF-8 in `ll_check`/`ll_check_text`/`ll_analyze`/`ll_analyze_text` plus the validator. Documented the UTF-8 input contract in `docs/06-c-api.md`.

- **2026-12-21 — French native Java rules (13 rules) and `FRENCH_WHITESPACE`.**
  - Added French to the native rule initializers: generic `COMMA_PARENTHESIS_WHITESPACE` (with LanguageTool's `quotesWhitespace=false` French constructor), `DOUBLE_PUNCTUATION`, `WHITESPACE_RULE`, `UPPERCASE_SENTENCE_START` and `SENTENCE_WHITESPACE` (`MSGS_FR`); `UNPAIRED_BRACKETS` (`[ ( {` / `] ) }`), picky `TOO_LONG_SENTENCE` (40 words) and default-off picky `TOO_LONG_PARAGRAPH` (220 words) (`EXTRA_FR`); `FR_SIMPLE_REPLACE_SIMPLE` (`replace.txt` + `replace_custom.txt`, case-insensitive, ignores tagged words, sub-rule ids, message `Vouliez-vous dire « X » ?`); `FR_COMPOUNDS` (`compounds.txt`, tagger-based misspelling check); and `FR_REPEATEDWORDS` (`synonyms.txt`, French postag adjustment, `Z*`/capitalization exceptions, synthesis).
  - Added `src/lang/fr/french_native.c` with `FRENCH_WHITESPACE` (`QuestionWhitespaceRule`) and `FRENCH_WHITESPACE_STRICT` (`QuestionWhitespaceStrictRule`, picky and off by default): thin no-break space (U+202F) before `? ! ;`, no-break space (U+00A0) before `:`, no-break spaces around `« »`, URL-scheme/time/smiley/MAC/CSV anti-patterns, exact suggestion strings preserving U+00A0 vs U+202F. Wired from `french.c` and `CMakeLists.txt`.
  - Shared fixes found while diffing against LanguageTool 6.6: `WHITESPACE_RULE` no longer reports indentation after a linebreak; `TOO_LONG_SENTENCE` now excludes words inside quotes like LanguageTool; repeated-words data loading follows Java `String.split` (drops trailing empty synonyms) and the rule skips the final sentence when trailing whitespace carries `PARA_END` like LanguageTool.
  - Verified against LanguageTool 6.6 probes: 38/38 `FRENCH_WHITESPACE` and 22/22 `FRENCH_WHITESPACE_STRICT` texts, all 29 single-token `replace*.txt` entries, all 1372 `compounds.txt` entries and all 142 `synonyms.txt` words agree on match text, message and suggestions. Added `test_french_native_rules` to `tests/test_unit.c` and `bindings/python/test_liblanguage.py`; `fr` introspection is now 6998 rules (6984 XML + 13 native + `FR_SPELLING_RULE`). French XML conformance stays 17872/17872 and all seven other languages stay at 100%; unit tests, CTest and Python bindings pass.

- **2026-12-21 — Review fixes for French native rules (compounds, whitespace, anti-patterns).**
  - Fixed `FR_COMPOUNDS` shared compound matching (`src/core/native_compound.c`): `is_first_sent_start` is now determined from the first queued token and applied to all queue prefixes, so sentence-initial capitalized compounds (`Pile poil`, `Primo accédant`, `Éco organisme`) match and get capitalized suggestions like LanguageTool; duplicate normalized keys in the synthetic padding window now keep the first token’s range (`stringToToken` semantics), preserving full ranges for proper nouns such as `Argelès Gazost`.
  - Reworked `WHITESPACE_RULE` (`MultipleWhitespaceRule` in `src/core/native_rules.c`) to walk reconstructed per-sentence tokens with LanguageTool’s `isFirstWhite`/`isRemovableWhite`/`isLinebreak` rules and loop increments instead of scanning raw text: fixes CRLF, blank-line/paragraph boundaries, indentation tabs and tab-only sequences across languages (verified differentially for fr and es).
  - Fixed `FRENCH_WHITESPACE`/`FRENCH_WHITESPACE_STRICT` anti-pattern matching (`src/lang/fr/french_native.c`): MAC addresses accept uppercase hex letters, smileys accept `:d`/`:-d` and `;d` case-insensitively, and URL schemes include Java regex’s `snews`, `snewspost` and `snewsreply`.
  - Matched remaining French metadata exactly: `FR_SPELLING_RULE` category name is `Faute de frappe possible`; `TOO_LONG_SENTENCE` (with U+00A0 before `:`) and `TOO_LONG_PARAGRAPH` descriptions are rendered with 40/220 like LanguageTool probes.
  - Added C/Python tests for sentence-initial and proper-noun compounds, multiline/CRLF/tab whitespace, uppercase-MAC/lowercase-smiley/snews anti-patterns, strict-rule anti-patterns and metadata; expanded `tests/corpus/fr.txt`. Differential verification: all 4135 `compounds.txt` variants, 127 multiline whitespace cases, 178 base + 178 strict whitespace cases and the expanded French corpus are clean. Known difference: LanguageTool `JLanguageTool.check` preprocesses U+FEFF as markup while liblanguage treats it as ordinary text, so embedded-BOM probes are not compared as rule-input parity.

- **2026-12-21 — LanguageTool 6.8 compatibility migration.**
  - Audited the LanguageTool 6.6 → 6.8 source diff: no new or removed real Java rule classes and no new XML filter classes for the eight supported languages; the Java rule inventory remains 108 + 14 French. Relevant changes are in core rule/filter behavior, shared resources, English spelling suggestions/data, French/Spanish/English XML updates and the Spanish POS dictionary (already `spanish-pos-dict` 2.5 in the snapshot).
  - Ported 6.8 behavior in C: `CleanOverlappingFilter` punctuation-only tie-break using the 15-rule `correct all errors at once` set; `COMMA_PARENTHESIS_WHITESPACE` ignores immunized tokens and treats domain names case-insensitively; `UPPERCASE_SENTENCE_START` adds `heylogin`; `PUNCTUATION_PARAGRAPH_END` skips long `http`/`ftp` URLs; `WrongWordInContextRule` replacement is case-insensitive with `preserveCase`; `AbstractCompoundRule` digit-pattern matching is gated by `hasDigitPatterns`; French `PostponedAdjectiveConcordanceFilter` drops empty-suggestion matches; English `ENGLISH_WORD_REPEAT_RULE` allows `Bora Bora`; `AbstractEnglishSpellerRule` 6.8 `getOnlySuggestions` additions (`European(s)`, `Admittingly`, `uninspirational`, `forseeable`/`unforseeable`/`forseeably`/`unforseeably`) are in `english_spelling_only.inc`; Galician native `TOO_LONG_SENTENCE` and repetition messages updated to 6.8. Confirmed `AvsAnRule` 6.8 prefix rules were already present in `english_synth.c`.
  - Reconciled raw data with 6.8 in the worktree/data repo: English `style.xml`, `en-GB/style.xml`, `compounds.txt`, `diacritics.txt`, `replace.txt`, `wrongWordInContext.txt` and `do-not-synthesize.txt`; Spanish `compounds.txt` and `replace.txt`; French `grammar.xml`, `multiwords.txt`, `segment.srx` and `disambiguation-global.xml`. Kept newer-than-6.8 files already in the snapshot (Spanish/English/Italian grammar, shared `segment.srx`/`spelling_global.txt` for non-French languages, etc.). New data repo commit/tag `data-2026.12-lt68`; manifests verified for en/es/fr. Library default data tag and CI/release tags updated to `data-2026.12-lt68`.
  - Conformance: French **17873/17873** (6984 rules; new 6.8 example included), all other languages still 100% (es 6696/6696, gl 702/702, it 275/275, da 233/233, sk 352/352, ro 1154/1154, en 23381/23381). Added C tests for the 6.8 behavior changes and Python binding tests; `ll-test-unit`, CTest/Python bindings and ASan unit tests pass. Compiled packs and compressed `.llpack` bundles for all eight languages pass conformance with the no-XML build (es 6696/6696, gl 702/702, it 275/275, da 233/233, sk 352/352, ro 1154/1154, en 23381/23381, fr 17873/17873). Updated README/AGENTS/docs/02/04/05/06/07/08, THIRD_PARTY_NOTICES, CI/release workflow data tag and `scripts/fetch_data.py`; verified local fetch of `data-2026.12-lt68` and manifests. Differential corpus against a 6.8 standalone build remains optional follow-up (no 6.8 ZIP is published; 6.8 tag source was used for the audit).

- **2026-12-21 — Expanded differential corpus and Java-free corpus regression snapshots.**
  - Expanded `tests/corpus/{es,gl,it,da,sk,ro,en,en-GB,fr}.txt` from 41 to 364 lines (~5× matches), covering grammar and spelling errors, native Java rules, punctuation/whitespace, URL/email tokenization, multi-sentence text, UTF-16 offset handling (emoji), English variant spellings and clean sentences; 213 default-level matches (221 with `--picky`).
  - Extended `scripts/diff_languagetool.py` with `--all`, `--corpus-dir`, `--picky` and default `tests/corpus/<lang>.txt` resolution. Verified **0 differences** against a local LanguageTool 6.8 oracle (6.8 jars from Maven Central + dependencies) for all 9 corpora in both default and picky modes.
  - Added `scripts/check_corpus.py`, normalized `tests/corpus/expected/<lang>.json` snapshots and CTest `corpus-regression` (runs with `ctest`; `--update` refreshes snapshots after intentional changes). Updated README, AGENTS and `docs/04-testing-and-conformance.md`.

- **2026-12-22 — Asturian and Breton language packs (ninth and tenth languages).**
  - Added the Asturian pack (`src/lang/ast/`, `data/ast/`): generic `WordTokenizer`, `BaseTagger` flags, `MORFOLOGIK_RULE_AST` and SRX (`ast_two`). Its POS dictionary uses the CFSA v1 format (`0xc5`), now supported by `src/core/fsa.c`.
  - Added the Breton pack (`src/lang/br/`, `data/br/`): `BretonWordTokenizer`, `BretonTagger`, `DateCheckFilter`, `BR_TOPO`, `MORFOLOGIK_RULE_BR_FR` and SRX (`br_two`). New generic pieces: `ll_word_tokenize_split()` and the `split_on_hyphen` spelling hook.
  - Result: Asturian **125/125** (71 rules) and Breton **1834/1834** (675 rules) from XML and from bundles with the no-XML build; the other eight languages are unchanged. Unit tests port LanguageTool's JUnit cases for both languages. Not yet compared with a LanguageTool oracle.
  - Raw data was imported from the LanguageTool `v6.8` tag and `asturian-pos-dict` 0.1; it needs a new `liblanguage-data` snapshot tag before CI can use it.

- **2026-12-22 — Portuguese language pack (`pt`, `pt-PT`, `pt-BR`, `pt-AO`, `pt-MZ`).**
  - Added `src/lang/pt/` and `data/pt/`: tokenizer, tagger, synthesizer, filters, dialect-aware speller, main and variant grammar/style rules, and every Java rule registered by LanguageTool 6.8 except the n-gram confusion rule (34 base rules, 44 for `pt-PT`, 43 for `pt-BR`, 36 for `pt-AO`/`pt-MZ`).
  - New generic pieces: `src/core/multiword_chunker.c`, `src/core/native_coherency.c` (also used by English), external XML entity files, nested character-class unions, `LL_REGEX_SPLIT` for alternations over PCRE2's size limit, the `review_match` spelling hook and `ll_srx_load_flags()`.
  - Changes in other languages: unpaired-symbol messages now show `')'` instead of `'')''` (en/sk/ro), as Java's `MessageFormat` does; names of the long sentence/paragraph rules show their limit instead of `{0}`; unit conversion treats `²`/`³` as non-word characters, like Java's `\b`; `EN_WORD_COHERENCY` reports one match per token.
  - Checks: 610 of 613 expectations taken from LanguageTool's Portuguese JUnit tests pass. The other 3 (`Hall Of Fame`, `hall of fame`, `Rock And Roll Hall Of Fame`) only hold when LanguageTool runs without its English module. Not yet compared with a LanguageTool oracle.
  - Raw data comes from the LanguageTool `v6.8` tag and `portuguese-pos-dict` 1.2.0; like ast/br it needs a new `liblanguage-data` snapshot tag before CI can use it.
  - Next by value: German, then Catalan.

- **2026-12-22 — German language pack (`de`, `de-DE`, `de-AT`, `de-CH`).**
  - Added `src/lang/de/` and `data/de/`: tagger with compound splitting, chunker, synthesizer, filters, Hunspell speller with compound rules, main and variant rules, and every Java rule registered by LanguageTool 6.8 except the n-gram ones (53 rules for `de`, 54 for the variants).
  - Result: `de` **11503/11505** (5228 rules), `de-DE`/`de-AT` **11567/11569** (5265), `de-CH` **11568/11570** (5273) from XML and from bundles with the no-XML build; `BEST_BESTE[2]` and `[4]` fail because the auxiliary English tagger marks their words as English.
  - New generic pieces: `src/core/unifier.c` (`Unifier` port), `src/core/filter_util.c` (filters shared by several languages) and `ll-conformance --shard I/N`. `ll-conformance` now exits with 1 when an example fails; before, it always returned 0 and CI could not notice.
  - Changes in other languages: XML entity decoding and surrogate pairs, anti-patterns are evaluated only after a match, multitoken suggestion order, `COMMA_PARENTHESIS_WHITESPACE` accepts `[ ]`, paragraph repetition recognizes multibyte quotes, the long sentence rule reports from the start of the sentence after a colon and counts the first word after a line break, and the Spanish `FindSuggestionsFilter` no longer reads before its edit distance table and orders suggestions like LanguageTool.
  - Checks: the expectations taken from LanguageTool's German JUnit tests pass, except those that need a custom user configuration. Not yet compared with a LanguageTool oracle. Loading takes about 1.7 s.
  - Raw data comes from the LanguageTool `v6.8` tag, `german-pos-dict` 1.2.4 and jWordSplitter 4.7; it also needs a new `liblanguage-data` snapshot tag before CI can use it.
  - Next by value: Catalan.

- **2026-12-22 — Catalan language pack (`ca`, `ca-ES-valencia`, `ca-ES-balear`).**
  - Added `src/lang/ca/` and `data/ca/`: tokenizer, tagger, synthesizer, weak pronoun and verb phrase filters, Morfologik speller, suggestion adaptation, main and Valencian rules, and every Java rule registered by LanguageTool 6.8 except the two that need a server (29 rules for `ca`, 30 for `ca-ES-valencia`).
  - Result: `ca` **24876/24892** (9406 rules), `ca-ES-valencia` **24816/24898** (9410), `ca-ES-balear` **24852/24892** (9406), from XML and from bundles with the no-XML build. `docs/04` explains the failing upstream examples.
  - Changes in shared code: e-mail addresses are joined also after a token whose text differs in length from the source (it read past the end of the token before), `raw_pos` patterns see the tokens as they were before disambiguation without copying every sentence, nested character classes accept a literal `-`, exceptions inherit only an explicit `case_sensitive`, `.info` files accept `\uXXXX` and repeated replacement keys, and the speller can limit the weight difference between suggestions.
  - Checks: the expectations taken from LanguageTool's Catalan JUnit tests (rules, speller, tokenizer, sentence splitter, tagger, synthesizer, whole texts) pass; suggestions of single rules are compared after trimming. Not yet compared with a LanguageTool oracle. Loading takes about 0.7 s.
  - Raw data comes from the LanguageTool `v6.8` tag and `catalan-pos-dict` 3.3. The snapshot tag `data-2026.12.1-lt68` holds the data of the five new languages (Asturian, Breton, Portuguese, German and Catalan).

- **2026-12-22 — Faster spelling suggestions.**
  - Checking an unknown word walked the whole plain-text word list with a full distance table per word. `sp_search_plain` in `speller.c` now walks the sorted list like a trie: it keeps the rows of the shared prefix and skips every word whose prefix is already too far. Letter comparison uses precomputed folding, and replacement pairs are filtered by target.
  - `ll_spelling_has_match()` answers whether a text has spelling errors without working out suggestions; the Catalan suggestion filter uses it.
  - Suggestions are identical to the previous ones on 5,750 altered words in 12 languages and variants. The slowest sampled Catalan sentence went from 2.9 s to 0.05 s, and the slowest Portuguese one from 0.2 s to 0.02 s.
  - Galician and Danish suggestions come from `libhunspell` and still take up to about 0.35 s for an unknown word.

- **2026-12-22 — Comparison with LanguageTool 6.8 on the examples of the rules.**
  - `scripts/diff_languagetool.py` gives no differences on the 17 corpora. Up to 700 example sentences per language and variant were compared too, using the data files of the 6.8 release (the snapshot has newer files for es, gl, it, da, sk, ro and en).
  - Fixed: French paragraphs without a final stop were joined with the next one; accepted phrases of `spelling_global.txt` and the other word lists were ignored in several languages; German `weiß` was reported as `weiss`; French Roman numerals were reported as spelling errors; goal-specific style rules were on by default; overlapping matches were compared by bytes; `<suggestion>` tags were left in the messages of Java rules; Galician and Danish did not load `spelling_global.txt` (added to the data snapshot).
  - Known differences: German, Danish and Galician suggestions depend on the version of `libhunspell`; a few German compounds and Swiss `ß` words; matches that LanguageTool starts at the line break before a sentence.

- **2026-12-22 — Version 0.3.0 (ABI 1).**
  - Asturian, Breton, Portuguese, German and Catalan, faster spelling suggestions and the fixes of the comparison with LanguageTool 6.8. Needs the data snapshot `data-2026.12.1-lt68`.
  - `ll_engine_load_language()` returns `LL_ERROR_NOT_FOUND` instead of `LL_ERROR_LOAD_FAILED` when a language has no data, `ll_language_is_installed()` checks it without loading, and the compiled-in data directories can hold a `language.llpack` too.
  - The tags `v0.2.1` and `v0.2.2` still reported version 0.2.0; the release workflow now stops if the version and the tag differ.

- **2026-12-22 — Public speller for Galician and Danish.**
  - `ll_engine_get_speller()` also works for `gl` and `da`, with the same word lists and suggestions as their spelling rule. `ll_language_has_speller()` tells if a language has a speller without loading it.
  - Fixed: without `libhunspell` the German speller accepted every word; now there is none (`LL_ERROR_NOT_SUPPORTED`). Words added to the German speller were still reported.
  - Fixed: the copies of the Hunspell dictionaries that a `language.llpack` needs stayed in the temporary directory if the program ended without freeing the engine. They are deleted as soon as Hunspell has read them.

- **2026-12-22 — Version 0.4.0 (ABI 1).**
  - The public speller of Galician and Danish, `ll_language_has_speller()` and the fixes of the German speller. Same data snapshot and pack format as 0.3.0.

- **2026-12-22 — Require PCRE2 10.43.**
  - With an older version (Ubuntu 22.04 and 24.04, Debian 12) the library compiled, but some rules of English, French, Portuguese, German and Galician did not ("lookbehind assertion is not fixed length"): they were missing when loading from XML, and the language packs did not load at all. CMake now stops and says so.
  - 10.43 is enough: the whole conformance table is the same as with 10.49.

- **2026-12-22 — Published extension rules file and user custom rules.**
  - Added support for `grammar-extension.xml`, a published per-language extension file similar to LanguageTool's private `grammar-premium.xml`. It is loaded after `grammar.xml`/`style.xml` when no `grammar.pack` is present; `ll-data compile` and `ll-data bundle` merge it into `grammar.pack` (and bundles omit the XML).
  - Added `data/es/grammar-extension.xml` (in `liblanguage-data`) with `PUNTUACION_REPETIDA`: repeated `?`/`!` runs are reduced to one mark with message "Un solo signo es suficiente." and category `PUNCTUATION`; mixed `?!`/`!?` is left alone. Spanish conformance was **1651 rules / 6700/6700 examples** (positive 3062/3062, negative 3603/3603, triggers 35/35; engine total 1668 rules including spelling and native rules), from XML, packs and bundles.
  - Added LanguageTool-compatible `grammar_custom.xml` loading for user/distribution rules; it is loaded after the public extension whenever present, including alongside an existing `grammar.pack`, and is kept in bundles. Documented both files and updated baselines, docs, C and Python tests; data snapshot needs a new `liblanguage-data` tag.

- **2026-12-22 — More published Spanish extension rules.**
  - `PUNTUACION_REPETIDA` revealed that LanguageTool has premium XML rules that are not published, so we decided to write our own public extension. Added deterministic XML rules to `data/es/grammar-extension.xml`:
    - `INTERROGACION_PUNTO` (`?.`/`!.` → `?`/`!`).
    - `ABBREVIATIONS_EEUU` (four forms: `EEUU`/`eeuu`, `EE.UU.`, `EE UU`, `E.E.U.U.`; suggestions `EE. UU.`/`EUA`/`Estados Unidos`).
    - `ACORDARSE_DE` (15 subrules: `me`/`te`/`nos`/`os`/`se` with simple, perfect and `ir a` constructions, excluding 3rd singular `se`; suggests `de que`).
    - `FORMATO_FECHA_COMPLETO` (missing `de` before the month or the year).
    - `SABIA_SAVIA` (`de [la] sabia` → `savia`, with noun/adjective context antipatterns).
    - `TU_CONCORDANCIA` (`tú` + 3rd singular verb, clitic forms, modal + infinitive and `empezar`/`comenzar`/`volver a` + infinitive; synthesizes the 2nd singular form).
    - `COMO_NO_TILDE` (`cómo mínimo`/`máximo`/`si` and `cómo` + common noun).
    - `ES_CHECKCASE_*` (8 casing rules for `Best Seller(s)`, `Eurozona`, `Fondo Monetario Internacional`, `Medalla de Oro`, `Navidad`, `Navidades` and `feliz Navidad`).
  - Left out remote rules (`QB_*`), behaviours already covered (`OS_LOS`, `PESE_QUE`, `DESTORNILLARSE_DESTERNILLARSE`) and erratic candidates (`UN_UNO`, `SU_NOMBRE`).
  - Spanish conformance is now **1688 rules / 6859/6859 examples** (positive 3153/3153, negative 3671/3671, triggers 35/35; 0 skipped filters/unsupported; engine total 1705 rules including spelling and native rules), from XML, packs and bundles. Updated C/Python tests, baselines, docs and the `liblanguage-data` manifest; data snapshot still needs a new tag.

- **2026-12-22 — Refined Spanish extension rules.**
  - Fixed false positives: indirect questions (`No sé cómo personas…`) and `¿Cómo si no…?` in `COMO_NO_TILDE`; `lo que dices tú tiene…` and `como tú` in `TU_CONCORDANCIA`; `de la sabia` without plant context in `SABIA_SAVIA` (now `SABIA_SAVIA_PLANTAS`); official names such as `Medalla de Oro al Mérito`; `Yahoo!.`.
  - Added more `ACORDARSE_DE` forms (enclitic, imperative, modal, progressive and voseo), repeated `¿`/`¡`, dates without both prepositions, `EE. UU` without the final period, and casing rules for `Unión Europea`, `Organización Mundial de la Salud` and silver/bronze medals.
  - Spanish conformance is now **1702 rules / 6922/6922 examples** (positive 3177/3177, negative 3710/3710, triggers 35/35; 0 skipped filters/unsupported; engine total 1719 rules including spelling and native rules), from XML and packs. The data snapshot still needs a new tag.

- **2026-12-23 — Corpus check of rules and more Spanish extension rules.**
  - Added `scripts/check_rules_corpus.py`: runs selected rules over large corpora in parallel and prints match counts and examples, to look for false positives before publishing a rule.
  - Added `SI_CONDICIONAL`, `HABER_IMPERSONAL_PERIFRASIS`, `HACER_IMPERSONAL_TIEMPO`, `OJALA_HALLA`, `ASTA_HASTA`, `OLVIDARSELE_DE_QUE`, `VES_A_VE_A` and `INTERROGATIVA_INDIRECTA_TILDE`; and, only in picky mode, `PERO_COMA_INICIAL`, `REDUNDANCIA_DIRECCION` and `BAJO_PUNTO_DE_VISTA`.
  - Fixed false positives found with the corpus: `!...` and names such as `Yu-Gi-Oh!.` in `INTERROGACION_PUNTO`, years taken as days in `FORMATO_FECHA_COMPLETO`, and `Medalla de Oro` followed by a name.
  - Rewrote the names, messages and examples of the first extension rules with our own wording; patterns and ids did not change.
  - Spanish conformance is now **1721 rules / 6984/6984 examples** (positive 3203/3203, negative 3746/3746, triggers 35/35; 0 skipped filters/unsupported; engine total 1738 rules including spelling and native rules), from XML and packs. Needs the data snapshot `data-2026.12.2-lt68`.

- **2026-12-23 — Spanish subject-verb number agreement.**
  - Added `SUJETO_VERBO_NUMERO` (4 subrules) to the extension: a subject at the start of the sentence, with or without a `de` complement, and a verb next to it. About 92 % precision (48 of 52 matches) on the last corpus sample. Coordinated subjects, relative clauses and subjects in other positions are not covered.
  - Spanish conformance is now **1725 rules / 7010/7010 examples** (positive 3209/3209, negative 3766/3766, triggers 35/35; engine total 1742 rules), from XML and packs. Included in the data snapshot `data-2026.12.2-lt68`.

- **2026-12-23 — Spanish comma rules and overlap with LanguageTool.**
  - Added `VOCATIVO_COMA`, `SALUDO_PREGUNTA_COMA` and `ES_DECIR_COMA` to the extension.
  - Compared every extension rule with the LanguageTool rules on the corpora and removed the variants that only repeated them: `tú` followed by a third person verb (`AGREEMENT_PRONOUNSUBJECT_VERB`) and `pueden haber` (`PODER_HABER`).
  - Fixed `TU_CONCORDANCIA`: it flagged correct sentences such as `Tú me diste` and `Yo que tú me quedaría`, and imperatives such as `Tú vuelve a pensar`.
  - Before adding a rule, check that LanguageTool does not have it already (for example `COMA_SUJETO_PREDICADO`, `MISSING_COMMA`).
  - Spanish conformance is now **1728 rules / 7007/7007 examples** (positive 3203/3203, negative 3769/3769, triggers 35/35; engine total 1745 rules), from XML and packs. Included in the data snapshot `data-2026.12.2-lt68`.

- **2026-12-23 — Native Spanish subject-verb agreement.**
  - Added the native rule `SUJETO_VERBO_CONCORDANCIA` (`src/lang/es/spanish_agreement.c`): subjects with a relative clause (`Los niños que viven aquí juega`), coordinated subjects (`Juan y María juega`), complements other than `de`, and subjects after an adverb, a complement or a subordinator. It is not a LanguageTool rule; its `AGREEMENT_SUBJECT_VERB` is off by default and does not cover these subjects.
  - 63 of 65 matches were correct on the last corpus sample, and the two false ones were fixed.
  - Conformance does not change (it only runs XML examples); the engine total for Spanish is now 1746 rules.

- **2026-12-23 — Corpus revision of the Spanish extension rules.**
  - Ran the Spanish extension and native rules over 20,000 lines from each of the five Spanish corpora (100,000 lines) with `scripts/check_rules_corpus.py`.
  - Fixed `SUJETO_VERBO_CONCORDANCIA` flagging a fronted object before an impersonal `se ... que` (`estos depósitos se encontró que...`), and added a coordinated-subject true positive.
  - Fixed `COMO_NO_TILDE` false positives in indirect questions (`cómo zonas… sufren`, `cómo diablos funciona`) with an antipattern for a lowercase noun followed by a finite verb, and excluded infinitive nouns (`Cómo saber`). `Quedó cómo Dios manda` is still flagged.
  - Added three negative conformance examples; Spanish conformance is now **1728 rules / 7010/7010 examples** (positive 3203/3203, negative 3772/3772, triggers 35/35; engine total 1746 rules), from XML and packs. Included in the data snapshot `data-2026.12.3-lt68`.

- **2026-12-23 — Corpus review of punctuation/date rules and broader agreement.**
  - Revisited `VOCATIVO_COMA` (185 matches in 6,561 greeting lines; almost all genuine, very rare), `ES_DECIR_COMA` (916 matches in 17,263 lines containing «es decir»; all looked like real missing commas) and `FORMATO_FECHA_COMPLETO` (1,456 matches in 1,320 date lines; mostly encyclopedic dates missing `de`). Left their patterns unchanged; `VOCATIVO_COMA` is sporadic and not worth adding more exceptions.
  - Extended native `SUJETO_VERBO_CONCORDANCIA` to plural coordinated NPs (`Los niños y las niñas juega`), bare coordinated plural nouns (`Los alumnos y alumnas participa`), adverbs or negation between subject and verb (`Los niños siempre juega`), more determiners/quantifiers (`unos`, `varios`, `cada`, `muchos`, etc.), coordinated relative-clause verbs (`Los niños que viven y trabajan aquí juega`) and initial simple subjects with determiners not covered by `SUJETO_VERBO_NUMERO` (`Unos niños juega`, `Cada niño juegan`). It deliberately skips coordinated adjectives after a singular noun (`El crecimiento chino e indio se vuelve más lento`) and ambiguous bare singular coordination (`el matemático y filósofo pensó`).
  - On the 100,000-line sample it reports 8 matches, all correct. Conformance stays at **1728 rules / 7010/7010 examples**; C unit tests cover the new true and false positives.

- **2026-12-23 — 50,000-line corpus pass and agreement/COMO fixes.**
  - Expanded the corpus sample to 50,000 lines per Spanish corpus (250,000 lines). Fixed `COMO_NO_TILDE` false positives in questions (`¿Cómo si quiera…?`), indirect questions after more verbs (`confirmar cómo…`), `la forma cómo…`, sentence-initial headings, and verb-homograph nouns; added five negative examples.
  - Fixed `SUJETO_VERBO_NUMERO` flagging `estrella` as a verb and `está previsto que…` after a plural noun; added two negative examples.
  - Improved native `SUJETO_VERBO_CONCORDANCIA`: skipped postverbal subjects after fronted objects (`Una imagen similar presentan los nuevos programas`), allowed collective heads (`porción`, `fracción`, `sección`) and avoided a conditional-clause fronted object (`si alguna falencia tenían, …`). The 20,000-line sample now reports 8/8 correct matches.
  - Spanish conformance is now **1728 rules / 7017/7017 examples** (positive 3203/3203, negative 3779/3779, triggers 35/35; engine total 1746 rules), from XML and packs. Included in the data snapshot `data-2026.12.4-lt68`.

- **2026-12-23 — More obvious Spanish error rules.**
  - Added `APOCOPE` (three rules for `alguno`/`ninguno`/`cualquiera` before a singular noun), `COMPARATIVO_DOBLE` (`más mejor`/`más peor`), `A_LA_GENTE_LES`, `A_MENOS_DE_QUE` and `TENER_EN_CUENTA_DE_QUE`. Broader triggers in `INTERROGATIVA_INDIRECTA_TILDE` (`saber`, `preguntar`, `averiguar`, etc.) and infinitive complements catch `No sé donde ir` and `Quiero saber como se hace`; temporal `recordar/entender cuando` remain excluded.
  - A 100,000-line corpus pass found no false positives after excluding adjectival participles (`alguno conocido`) and keeping `cuando` temporal clauses out.
  - Spanish conformance is now **1735 rules / 7044/7044 examples** (positive 3216/3216, negative 3793/3793, triggers 35/35; engine total 1753 rules), from XML and packs. Included in the data snapshot `data-2026.12.5-lt68`.

- **2026-12-23 — Use after free in the German speller.**
  - Removing an ignored word (`ll_speller_remove_ignore_word()`) freed the words that the sorted list of the German speller pointed to. The list has its own copies now.

- **2026-12-23 — Spans for what is not prose.**
  - `ll_check_options.spans` marks formulas, code and the like (`LL_SPAN_OBJECT`) and footnote marks (`LL_SPAN_HIDDEN`). `src/core/spans.c` makes a copy of the text for the check, with one U+FFFC for each object and nothing for each hidden span, and takes the matches back to the text; no language or rule knows about it. Python has `CheckOptions(spans=[Span(...)])`. Without spans nothing changes.
  - `ll_check_options_init()` cleared as many bytes as the structure has in the library, so any new field would have been written past the structure of a program compiled before. It is now a macro over `ll_check_options_init_sized()`, and the old symbol keeps to the 0.4 structure.
  - Next: labels that rules can use, and spans in `ll_analyze()`.

- **2026-12-23 — Offsets after U+2010 and U+2011 in Spanish.**
  - The Spanish tokenizer counted one byte for these hyphens, so the next words of the compound (`bien‑herror`) started inside of the character.

- **2026-12-23 — Agreement across objects in Spanish and English.**
  - When an object names a noun (`La matriz $A$ es cuadrado`), the text is checked again without these objects, only with the agreement rules that the language lists in `ll_language_ops.see_through`, and what the first pass did not report is added. Texts without such objects do not have a second pass.
  - An object that follows a noun but goes with the next one is a quantity (`en el caso $n$ términos`) and stays. The rules for nouns and adjectives (`AGREEMENT_POSTPONED_ADJ`) are out for the same reason.
  - Next: measure French, German and Catalan, where the same rules seem to work.

- **2026-12-23 — Fixes to LanguageTool rules, and wider Spanish agreement.**
  - `grammar-fixes.xml` (in `liblanguage-data`) holds our fixes to rules of LanguageTool, so that `grammar.xml` stays identical to upstream: `<fix rule="ID">` or `<fix rule="ID[n]">` adds antipatterns and examples to a rule that is already loaded. It is merged into `grammar.pack` (same pack version); a fix for a rule that does not exist is a load error, so an update of the data cannot lose one silently. `grammar_custom.xml` can have fixes too.
  - First fix: `CONTINUA[4]` no longer takes `sea continua` for the verb (`una función tal que esta sea continua`).
  - `SUJETO_VERBO_CONCORDANCIA` now covers `ser` when what follows has the number of the subject (`la función son continua`), subjects after `cuyo`, `donde` and `tal que`/`ya que`, items (`b) La ecuación tienen`) and several complements (`la intersección de la superficie con el plano son`; only `ser` and `estar`).
  - On sentences from real maths texts with an injected number error, 12 of 24 are found (5 before), the same with formulas as without them.
  - Spanish conformance is now **1735 rules / 7046/7046 examples** (positive 3216/3216, negative 3795/3795, triggers 35/35). Needs the data snapshot `data-2026.12.6-lt68`.

- **2026-12-23 — Right suggestions and longer subjects in Spanish agreement.**
  - With `ser` and `estar`, the match of `SUJETO_VERBO_CONCORDANCIA` takes the adjective too (`es perpendiculares` → `son perpendiculares`) and wins over the LanguageTool rules that make the adjective agree with the wrong verb. In the second pass, a match of the listed rules replaces what the same rules said in the first one without the noun.
  - Subjects can have several complements, complements without a determiner (`de orden n`), `a lo largo de`, letters and objects as names (`las rectas r y s`), and nouns that are verbs too after a determiner (`la derivada`). They can go after a fronted phrase and its comma. After such complements only `ser` and `estar` are checked, and only when what follows has the number of the subject.
  - Sentences on maths, 20 with an error and 10 or 20 without: 19 and 20 of 20 on the two sets used for the work, **14 of 20 on a set written before it was run**, no false alarm on any. With only the rules of LanguageTool 6.8 the first set gives 1 of 20.
  - On 325,000 lines of the corpora almost all the matches are real errors.

- **2026-12-23 — Spanish agreement: plural subjects with a complement.**
  - `Los puntos de la recta pertenece` was left to `SUJETO_VERBO_NUMERO`, which only knows complements of singular subjects; `SUJETO_VERBO_CONCORDANCIA` covers it now, and also subjects with a name (`Las matrices A y B tiene`), locutions (`en el interior de`), ordinals that are verbs too (`segunda`) and collective nouns when a singular adjective follows (`la masa son despreciable`).
  - Impersonal verbs after a fronted object are left alone: `está previsto que`, `depende de vos cambiarlas`.
  - A new set of 40 sentences, half of them on maths, written before it was run: 18 of 20 errors, and 2 false alarms in 20 (the two impersonal cases, fixed afterwards).

- **2026-12-23 — Version 0.5.0 (ABI 1).**
  - Spans for formulas, code and footnote marks (`ll_check_options.spans`), agreement across them in Spanish and English, public extension rules and fixes to LanguageTool rules, and native Spanish subject-verb agreement. Programs compiled with 0.4 keep working.

- **2026-12-23 — System dictionaries and user dictionaries.**
  - Added `src/core/system_dict.c`: discovers installed Hunspell `.aff/.dic` pairs (system and user directories; `LIBLANGUAGE_HUNSPELL_PATH` / `LIBLANGUAGE_HUNSPELL_DIR` override), exposed as `ll_engine_dictionary_count()` / `ll_engine_dictionary_info()` (`ll_dictionary_info`, Python `Engine.dictionaries()` / `system_dictionaries()`). For codes without a compiled-in loader, `ll_engine_load_language()` loads a matching dictionary as a spelling-only `HUNSPELL_RULE` language with generic tokenization and the public speller, completing the catalog without a curated pack; `ll_language_is_installed()` and `ll_language_has_speller()` also recognize system dictionaries. Returns `LL_ERROR_NOT_SUPPORTED` when `libhunspell` is absent.
  - Added persistent user dictionaries: `ll_speller_set_user_dictionary()`, `ll_speller_user_word_count()` and `ll_speller_user_word_get()`; `ll_speller_add_word()`/`remove_word()` rewrite the UTF-8 word-per-line file atomically when configured (comments/blank lines ignored on load), and every language now has a personal word list. `LL_ERROR_IO` reports user dictionary read/write failures. Python exposes `Speller.set_user_dictionary()`, `Speller.user_words()`, `Engine.speller(..., user_dictionary=...)` and `Engine(user_dictionary_dir=...)` / `LIBLANGUAGE_USER_DICTIONARY_DIR` for `<dir>/<lang>.dic`.
  - Added C and Python tests (including a temporary Hunspell dictionary via the environment override), updated README/API/docs; existing conformance and unit baselines unchanged.

- **2026-12-23 — Link libhunspell optionally at build time.**
  - Replaced the `dlopen` loader in `src/core/hunspell.c` with a direct build-time link controlled by `LL_HAVE_HUNSPELL=1`: CMake `LL_USE_HUNSPELL=ON` (default) finds `libhunspell` via pkg-config or `find_path`/`find_library`, links it into liblanguage and defines `LL_HAVE_HUNSPELL`; `-DLL_USE_HUNSPELL=OFF` or a missing library builds the existing no-Hunspell behavior (`ll_hunspell_available()` returns 0, system dictionaries report `LL_ERROR_NOT_SUPPORTED`). `LIBLANGUAGE_HUNSPELL_LIBRARY` is no longer needed.
  - `liblanguage.pc` includes the Hunspell private library when enabled; updated README/AGENTS/API docs. Both the normal build (linked to `libhunspell-1.7.so.0`) and a `LL_USE_HUNSPELL=OFF` build pass all unit tests; Python Hunspell/dictionary tests pass.

- **2026-12-23 — API consistency pass for the new dictionary APIs.**
  - `ll_engine_dictionary_count/info()` now take `const ll_engine *` like the other introspection functions; lazy discovery is guarded by a mutex.
  - Added `LL_ERROR_IO` (`-12`, `"I/O error"`) for user dictionary read/write failures instead of reusing `LL_ERROR_LOAD_FAILED` (language data loading).
  - Renamed `ll_speller_user_word()` to `ll_speller_user_word_get()`, matching the `*_count` + `*_get` pattern of the result/analysis/diagnostic accessors; Python `Speller.user_words()` updated.
  - Updated header comments and API/implementation docs (version references, `ll_dictionary_info` ABI list, compile-time `libhunspell` wording).

- **2026-12-23 — Locale and regional dictionary resolution.**
  - `ll_engine_load_language()` now normalizes locale codes (`es_ar`/`ES-AR` → `es-AR`) and resolves in order: exact compiled-in code (`en-GB`), compiled-in locale (`es-ES` → `es` pack with curated dictionary), base language of a regional locale (`es-AR` → `es` pack for grammar/tagging + exact system dictionary as spelling backend when available, keeping rule id `MORFOLOGIK_RULE_ES`; otherwise curated base dictionary), or spelling-only system dictionary for languages without a compiled-in base (`nl-NL`). `ll_language_is_installed()` and `ll_language_has_speller()` use the same resolution.
  - Regional dictionary overrides keep user dictionaries working; a failed system dictionary open records a `spelling_dictionary_unavailable` load diagnostic and falls back to the base dictionary. Python `_data_path`/user-dictionary filenames use the same normalization and tests cover `es_AR`/`es_ES`; builds without libhunspell still load regional locales with the curated base dictionary.

- **2026-12-23 — Version 0.6.0 (ABI 1): fixes to the dictionaries of the system and of the user.**
  - System dictionaries that are not in UTF-8 (20 of the 47 in Fedora's `hunspell-en` and `hunspell-es`): words are converted with `iconv` to the encoding of the dictionary, and suggestions back. `café` was a mistake in `en_IN`.
  - System dictionaries in Cyrillic, Greek and other scripts accepted every word, because `HunspellRule` skips words without Latin letters. The script is taken from the first words of the dictionary.
  - The dictionary of a locale adds words to those of the pack instead of replacing it: `es-AR` rejected `autovalor`, `ortonormal` and `birome`, which `es` accepts.
  - `add_word`/`remove_word` change one line of the user dictionary, with the file locked, instead of writing the words in memory: two programs lost each other's words. Comments, permissions and symbolic links stay, `C#` is a word, and a word with a line break is refused.
  - CI installs `libhunspell-dev`: Galician, Danish and German need it at build time.
  - One list of languages: `ll_engine_available_count/info()` and `ll_engine_find_available()` replace `ll_engine_dictionary_count/info()`, which no release had. They give what can be loaded on the machine, packs and system dictionaries, and whether it has grammar.
  - `ll_engine_add_data_path()`: directories where the engine looks for packs, so that each program does not search by itself. Without the pack of a language, its system dictionary is loaded for spelling.
  - `de-BE` and `de-LU` use `de-DE`, `de-LI` uses `de-CH` (it was a mistake to write `Strasse`), `ca-valencia` is `ca-ES-valencia`. The engine compares `ll_language_variant()`, not the code that was asked for.
  - A long text took time with the square of its length: 35 KB of Spanish, 17 s. Each sentence break looked for its exceptions (`Sr.`, `etc.`) from the start of the text, and PCRE2 checked the UTF-8 of the rest on every match. `ll_srx_segment()` now looks 2 KB back, more than LanguageTool's segmenter can (100 characters for each repetition), checks the text once, and has the anchors in the patterns, so that PCRE2 uses its JIT. The results of the corpus files, alone and joined in one paragraph, are the same.
  - `cancel` is also asked while the text is analyzed, before each sentence.
  - `ll_engine_load_speller()`: only the words of a language, 27 MB instead of 84 for Spanish and 19 instead of 173 for English. `ll_engine_load_language()` adds the rules later in the same `ll_language`. Every loader reads first what the speller needs (tagger, synthesizer, dictionary and word lists) and then the rest.
  - `ll_match.is_spelling`. `ll_engine_unload_language()` accepts `es_AR`. The static information of Italian and Slovak says that they have spelling.

- **2026-12-26 — Suggestions that move an opening sign.**
  - `¿Hola, cómo estás?` suggested `Hola, ¿cómo estás?` only for `Hola, cómo estás?`, so applying it left `¿Hola, ¿cómo estás?`. When every suggestion of a match contains the `¿` or `¡` directly before the match, `result_add_match` now includes that sign in the replaced span: the match covers the whole sentence and applying the suggestion gives `Hola, ¿cómo estás?`. It also works for the variants of `HOLA_COMO_ESTAS` and `HOLA_QUE_TAL`. Suggestions without the sign keep their span (for example `¿Ola` → `Hola`).
  - Added `test_opening_sign_span` to `tests/test_unit.c`; Spanish conformance stays 1735 rules / 7046/7046 examples and corpus snapshots do not change.
