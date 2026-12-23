# liblanguage

**Native, portable, multilingual grammar-checking library in C, based on LanguageTool's rules and dictionaries, with no Java dependency.**

**liblanguage** is a native C library for grammar checking based on LanguageTool's XML rules and dictionaries, with no Java dependency. The C engine implements the full Spanish, Galician, Italian, Danish, Slovak, Romanian, English, French, Asturian, Breton, Portuguese (`pt`, `pt-PT`, `pt-BR`, `pt-AO`, `pt-MZ`) and German (`de`, `de-DE`, `de-AT`, `de-CH`) `grammar.xml` conformance suites, including rules that use LanguageTool Java filters, all LanguageTool 6.8 Java rules natively (108 across the seven base languages plus the 14 French, 6 Asturian, 7 Breton, 34–44 Portuguese and 53–54 German rules), and the main Spanish/English/French/Portuguese/German `style.xml` rules (including repeated-pattern style rules).

## Current status (Phase 4 — Spanish, Galician, Italian, Danish, Slovak, Romanian, English, French, Asturian, Breton, Portuguese, German and Catalan grammar/style conformance)

Spanish (`--lang es`, default):

| Item | Result |
|---|---:|
| Rules loaded from `grammar.xml` + `style.xml` + `grammar-extension.xml` | 1735 |
| Rules tested against examples | **1735** |
| Examples passed | **7046 / 7046 (100%)** |
| Positive examples | 3216 / 3216 (100%) |
| Negative examples | 3793 / 3793 (100%) |
| `triggers_error` examples | 35 / 35 |
| Rules skipped because of unimplemented filters | 0 |
| Unsupported rules | 0 |

Galician (`--lang gl`):

| Item | Result |
|---|---:|
| Rules loaded from `grammar.xml` | 308 |
| Rules tested against `grammar.xml` examples | **308** |
| Examples passed | **702 / 702 (100%)** |
| Positive examples | 423 / 423 (100%) |
| Negative examples | 279 / 279 (100%) |
| `triggers_error` examples | 0 / 0 |
| Rules skipped because of unimplemented filters | 0 |
| Unsupported rules | 0 |

Italian (`--lang it`):

| Item | Result |
|---|---:|
| Rules loaded from `grammar.xml` | 141 |
| Rules tested against `grammar.xml` examples | **141** |
| Examples passed | **275 / 275 (100%)** |
| Positive examples | 169 / 169 (100%) |
| Negative examples | 106 / 106 (100%) |
| `triggers_error` examples | 0 / 0 |
| Rules skipped because of unimplemented filters | 0 |
| Unsupported rules | 0 |

Danish (`--lang da`):

| Item | Result |
|---|---:|
| Rules loaded from `grammar.xml` | 78 |
| Rules tested against `grammar.xml` examples | **78** |
| Examples passed | **233 / 233 (100%)** |
| Positive examples | 105 / 105 (100%) |
| Negative examples | 128 / 128 (100%) |
| `triggers_error` examples | 0 / 0 |
| Rules skipped because of unimplemented filters | 0 |
| Unsupported rules | 0 |

Slovak (`--lang sk`):

| Item | Result |
|---|---:|
| Rules loaded from `grammar.xml` + `grammar-typography.xml` | 170 |
| Rules tested against `grammar.xml` examples | **170** |
| Examples passed | **352 / 352 (100%)** |
| Positive examples | 176 / 176 (100%) |
| Negative examples | 176 / 176 (100%) |
| `triggers_error` examples | 0 / 0 |
| Rules skipped because of unimplemented filters | 0 |
| Unsupported rules | 0 |

Romanian (`--lang ro`, `--data-dir data/ro`):

| Item | Result |
|---|---:|
| Rules loaded from `grammar.xml` | 457 |
| Rules tested against `grammar.xml` examples | **457** |
| Examples passed | **1154 / 1154 (100%)** |
| Positive examples | 769 / 769 (100%) |
| Negative examples | 385 / 385 (100%) |
| `triggers_error` examples | 0 / 0 |
| Rules skipped because of unimplemented filters | 0 |
| Unsupported rules | 0 |

English (`--lang en`, `--data-dir data/en`):

| Item | Result |
|---|---:|
| Rules loaded from `grammar.xml` + `style.xml` + `en-US` variant grammar/style | 6162 |
| Rules tested against examples | **6162** |
| Examples passed | **23381 / 23381 (100%)** |
| Positive examples | 9980 / 9980 (100%) |
| Negative examples | 13210 / 13210 (100%) |
| `triggers_error` examples | 191 / 191 |
| Rules skipped because of unimplemented filters | 0 |
| Unsupported rules | 0 |

French (`--lang fr`, `--data-dir data/fr`):

| Item | Result |
|---|---:|
| Rules loaded from `grammar.xml` + `style.xml` | 6984 |
| Rules tested against examples | **6984** |
| Examples passed | **17873 / 17873 (100%)** |
| Positive examples | 9167 / 9167 (100%) |
| Negative examples | 8686 / 8686 (100%) |
| `triggers_error` examples | 20 / 20 |
| Rules skipped because of unimplemented filters | 0 |
| Unsupported rules | 0 |

Implemented natively in C:

- CFSA2 and FSA5/Morfologik FSA reader, POS dictionary lookup (frequency-byte stripping, UTF-8 and ISO-8859-15 dictionary encodings) and synthesis dictionary lookup.
- UTF-8/Unicode helpers via vendored `utf8proc`.
- Java-syntax regex compatibility layer on PCRE2 (anchored `matches()`, find-mode `<regexp>` rules, `(?iu)`, non-ASCII and `\uXXXX` escapes, Java `$N` replacement semantics, Java nested quantifiers, Java character-class intersection `[...&&...]`, leading literal `.`/`=` in classes such as `[...]`, Unicode word boundaries for rule patterns and Java ASCII boundaries for SRX, plus a compact hash-set fallback for very large literal alternations that exceed PCRE2's compiled-size limit).
- XML loading with `entities.ent` + inline entity expansion via `libxml2`.
- Full `grammar.xml` rule engine: rulegroups, phrases, `<or>` expansion, `<and>`, exceptions and scopes, `skip`/`min`/`max`, markers, token references (including mixed text and `case_conversion`), unification, antipattern immunization, `raw_pos` pre-disambiguation matching, `RuleWithMaxFilter`, suggestions, backreferences, case conversion, synthesis (`<match postag>`, including English `_spell_number_`), `include_skipped`, `suppress_misspelled`, `<regexp>` rules (including `<match regexp_match/regexp_replace>` suggestions) and LanguageTool's `concatWithoutExtraSpace` handling for empty optional tokens.
- Main `style.xml` rules for Spanish (31) and English (535), loaded as extra pattern rules with `picky`/`default="off"` flags; `RepeatedPatternRuleTransformer` semantics (`min_prev_matches`/`distance_tokens`) implemented as text-level repeated rules across sentences (base-id grouping, per-sentence `SameRuleGroupFilter`, token-distance windows and localized short messages).
- All Spanish rule filters: `ConfusionCheckFilter`, `FindSuggestionsFilter`, `SpanishSuppressMisspelledSuggestionsFilter`, `MultitokenSpellerFilter`, `AddCommasFilter`, `AdvancedSynthesizerFilter`, `ApostropheTypeFilter`, `DateCheckFilter`, `AdaptSuggestionsFilter`, `PostponedAdjectiveConcordanceFilter`, `SpanishNumberInWordFilter`, `NewYearDateFilter`.
- All English rule filters: `DateRangeChecker`, `AdverbFilter`, `DateCheckFilter`, `EnglishNumberInWordFilter`, `EnglishSuppressMisspelledSuggestionsFilter`, `FindSuggestionsFilter`, `FutureDateFilter`, `NewYearDateFilter`, `OrdinalSuffixFilter`, `YMDNewYearDateFilter`, `ApostropheTypeFilter`, `RegexAntiPatternFilter`, `MultitokenSpellerFilter`, `UnderlineSpacesFilter`.
- All French rule filters: `FindSuggestionsFilter`, `FrenchSuppressMisspelledSuggestionsFilter`, `SuggestionsFilter`, `MultitokenSpellerFilter`, `WordWithDeterminerFilter`, `AdvancedSynthesizerFilter`, `InterrogativeVerbFilter`, `DateCheckFilter`, `DMYDateCheckFilter`, `NewYearDateFilter`, `PostponedAdjectiveConcordanceFilter`, `MakeContractionsFilter`, `FrenchNumberInWordFilter` and `SuppressIfAnyRuleMatchesFilter` (plus the shared `IsEnglishWordFilter` used by French disambiguation).
- Native Java-style rules: all 108 LanguageTool 6.8 Java rules (68 unique IDs) across the seven base languages are implemented natively in C. This includes `EN_A_VS_AN`, text-level `EN_WORD_COHERENCY`, the generic shared rules (`COMMA_PARENTHESIS_WHITESPACE`, `DOUBLE_PUNCTUATION`, `WHITESPACE_RULE`, `UPPERCASE_SENTENCE_START`, `SENTENCE_WHITESPACE`, `PUNCTUATION_PARAGRAPH_END`), unpaired brackets/quotes, word/sentence/paragraph repetition and whitespace rules, simple-replace/wiki/cast/redundancy/wordiness/barbarism/profanity/diacritics/contraction/plain-English rules, compounds, specific-case, wrong-word-in-context, dash/apostrophe rules, repeated-words rules, readability/style rules and metric/imperial unit conversion rules, with localized messages/suggestions and rule/category introspection. See [`docs/08-java-rules.md`](docs/08-java-rules.md).
- Morfologik-based spelling rules (`MORFOLOGIK_RULE_ES`, `MORFOLOGIK_RULE_EN_US`/`_GB`/`_AU`/`_CA`/`_NZ`/`_ZA`, `MORFOLOGIK_RULE_IT_IT`, `MORFOLOGIK_RULE_SK_SK`, `MORFOLOGIK_RULE_RO_RO`, `FR_SPELLING_RULE`): binary + plain-text dictionaries (`hunspell/spelling*.txt`, `spelling_global.txt`, `multiwords.txt`), ignore/prohibit lists, distances 1–3 suggestions, run-on and split-word handling, case conversion, Spanish/English/French suggestion ordering and curated suggestions, `ignoreTaggedWords` (Spanish), hyphen compounds and `ignoreWordsWithLength` (English), English irregular forms and variant-specific dictionaries/messages, and French replacement-pair/diacritics/frequency handling.
- Hunspell-based spelling rules (`HUNSPELL_RULE`) for Galician and Danish, and the German spellers, through an optional `libhunspell` backend linked when CMake finds it (`src/core/hunspell.c`; `-DLL_USE_HUNSPELL=OFF` builds without it): LanguageTool `HunspellRule` masking/tokenization, ignore/prohibit lists, split/join handling and suggestions; if built without libhunspell the rule reports no errors.
- System dictionaries (`src/core/system_dict.c`): discovers installed Hunspell `.aff/.dic` pairs (`~/.local/share/hunspell`, `/usr/share/hunspell`, `/usr/share/myspell`, ...; `LIBLANGUAGE_HUNSPELL_PATH` overrides the search path), lists them with `ll_engine_available_count()`/`ll_engine_available_info()` (Python `Engine.available()`), together with the packs, and completes the catalog:
  - A code with no compiled-in base language (`nl-NL`, `xx-XX`, ...) loads as a spelling-only `HUNSPELL_RULE` language with speller, suggestions and user words.
  - A regional locale of a compiled-in base language (`es-AR`, `fr-CA`, ...) loads the base pack for grammar/tagging and accepts also the words of an exact system dictionary when there is one (e.g. Spanish + `es_AR` Hunspell); `es-ES` keeps the curated Spanish dictionary because its locale matches the base pack. Codes are normalized (`es_ar`/`ES-AR` → `es-AR`).
- User dictionaries: `ll_speller_set_user_dictionary(speller, path)` loads a UTF-8 word-per-line file (blank lines and `#` comments ignored) and `ll_speller_add_word`/`ll_speller_remove_word` update it, keeping what other programs wrote; `ll_speller_user_word_count`/`ll_speller_user_word_get` list the words. Python exposes `Speller.set_user_dictionary()`, `Speller.user_words()`, `Engine(user_dictionary_dir=...)` and `Engine.speller(..., user_dictionary=...)`.
- Morfologik `Speller` port (`findSimilarWords`, `isMisspelled`, Oflazer search, replacement pairs, equivalent chars, diacritics/case/frequency handling, plain-text dictionaries, `getSuggestions` with distances 1–3 and run-on words).
- Spanish language pack (`src/lang/es/`): tokenizer with email/URL joining, SRX sentence splitter (`segment.srx`, matching LanguageTool's `SpanishSentenceTokenizerTest` cases), tagger (manual additions/removals, `-mente`, prefixes, hyphenated adjectives), synthesizer, multiword chunker, global `spelling_global.txt` chunker, XML disambiguator (all actions including `unify`), and LanguageTool's `disambiguation-global.xml` rules.
- English auxiliary tagger + `IsEnglishWordFilter` (16 disambiguation rules).
- Multitoken speller (`multiwords.txt`, `spelling_global.txt`, `hyphenated_words.txt`) with pack-specific line preparation.
- Galician language pack (`src/lang/gl/`): faithful port of `GalicianWordTokenizer` (decimal commas, dotted/spaced numbers, dates, ordinals, colon times, email/URL joining), `GalicianTagger` (`-mente` adverbs and `auto-`/`re-` prefixed verbs), synthesis dictionary, `multiwords.txt` chunker, inline-entity XML disambiguator, shared `AdvancedSynthesizerFilter`, `HUNSPELL_RULE` speller, and SRX sentence splitting (`segment.srx`, language code `gl_two`).
- Italian language pack (`src/lang/it/`): generic LanguageTool `WordTokenizer` port, `BaseTagger`-compatible tagging (including lowercase→uppercase lookup and ISO-8859-15 dictionary decoding), synthesis dictionary, XML unifier disambiguator, Italian `DateCheckFilter`, `MORFOLOGIK_RULE_IT_IT` speller, and SRX sentence splitting (`segment.srx`, language code `it_two`).
- Danish language pack (`src/lang/da/`): generic `WordTokenizer`, `BaseTagger`-compatible tagging (FSA5 UTF-8 dictionary), XML disambiguator, `HUNSPELL_RULE` speller, and SRX sentence splitting (`segment.srx`, language code `da_two`).
- Slovak language pack (`src/lang/sk/`): generic `WordTokenizer`, `BaseTagger`-compatible tagging with CFSA2 **PREFIX**-encoded dictionary, synthesis dictionary, extra grammar file loading (`grammar-typography.xml`), `MORFOLOGIK_RULE_SK_SK` speller, and SRX sentence splitting (`segment.srx`, language code `sk_two`).
- Romanian language pack (`src/lang/ro/`): `RomanianWordTokenizer` custom delimiter set, BaseTagger-compatible FSA5 UTF-8 POS/synthesis dictionaries, manual synthesizer additions/removals (`added.txt`/`removed.txt`), XML disambiguator, `MORFOLOGIK_RULE_RO_RO` speller and SRX (`ro_two`).
- English language pack (`src/lang/en/`): `EnglishWordTokenizer` (contraction splitting, apostrophe patterns, hyphen rules, typographic-apostrophe normalization), `EnglishTagger` (POS dictionary + added/removed entries), native OpenNLP 1.5 GIS MaxEnt tokenizer/POS/chunker models with `EnglishChunkFilter`, `EnglishHybridDisambiguator` (global/multiword chunkers + XML rules), `EnglishSynthesizer` (`+DT`/`+INDT`, `a`/`an`), English filters, and SRX sentence splitting (`segment.srx`, language code `en_two`).
- French language pack (`src/lang/fr/`): `FrenchWordTokenizer` (elision, typographic apostrophes, hyphen chains, numeric/date patterns), `FrenchTagger` (POS dictionary + added/removed entries, prefix/noun/adjective/verb rules, `œ` fallback), French synthesizer and number-to-words (`_spell_number_`), XML disambiguator with global `disambiguation-global.xml` (`_IS_URL`), multiword/spelling/hyphenated chunkers, all French filters, `FR_SPELLING_RULE` Morfologik speller, and SRX (`segment.srx`, language code `fr`). The 13 remaining French Java rules are native C rules (`src/core/native_*.c` plus `src/lang/fr/french_native.c` for `FRENCH_WHITESPACE`/`FRENCH_WHITESPACE_STRICT`), giving 14 French Java rules in total.
- Asturian language pack (`src/lang/ast/`): generic `WordTokenizer`, `BaseTagger`-compatible tagging with a CFSA (v1) dictionary, `MORFOLOGIK_RULE_AST` speller and SRX (`ast_two`); 71 rules, 125/125 examples.
- Breton language pack (`src/lang/br/`): `BretonWordTokenizer` (`c’h` trigraph, elisions, apostrophe normalization), `BretonTagger` (`-mañ`/`-se`/`-hont` suffixes), XML disambiguator, Breton `DateCheckFilter`, French place-name rule `BR_TOPO`, `MORFOLOGIK_RULE_BR_FR` speller (checks hyphen-separated parts) and SRX (`br_two`); 675 rules, 1834/1834 examples.
- Portuguese language pack (`src/lang/pt/`): `PortugueseWordTokenizer`, `PortugueseTagger` (productive prefixes, `-mente` adverbs, ordinals, clitics), synthesizer, multiword/global chunkers, XML disambiguator with external entity files, all Portuguese filters, `MORFOLOGIK_RULE_PT_*` spellers with dialect messages (`_DIALECT` ids), main and variant `grammar.xml`/`style.xml`, and SRX (`pt_two`). Codes `pt`, `pt-PT`, `pt-BR`, `pt-AO` and `pt-MZ` share `data/pt`; pre-reform spelling is used for `pt-AO`/`pt-MZ`.
- German language pack (`src/lang/de/`): `GermanTagger` (compound splitting with a jWordSplitter port, productive verb/adjective forms), noun phrase chunker, synthesizer, multitoken lists, XML disambiguator, all German filters, Hunspell speller with compound checks and curated suggestions (`GERMAN_SPELLER_RULE`, `AUSTRIAN_`/`SWISS_GERMAN_SPELLER_RULE`), main and variant `grammar.xml`, `style.xml`, every non-n-gram Java rule (`DE_AGREEMENT`, `DE_CASE`, `DE_SUBJECT_VERB_AGREEMENT`, …) and SRX (`de_two`). Codes `de`, `de-DE`, `de-AT` and `de-CH` share `data/de`; `de` alone has no compound rule, like LanguageTool's `German` class.
- Catalan language pack (`src/lang/ca/`): `CatalanWordTokenizer` (weak pronouns, apostrophes, `l·l`), `CatalanTagger`, synthesizer, multitoken lists, XML disambiguator, all Catalan filters (weak pronoun and verb phrase rewriting), `MORFOLOGIK_RULE_CA_ES` speller, suggestion adaptation (`el Albert` → `l'Albert`), every Java rule that does not need a server, and SRX (`ca_two`). Codes `ca`, `ca-ES-valencia` and `ca-ES-balear` share `data/ca`.
- Language-pack abstraction (`ll_language_ops` + loader registry): no language conditionals in the core; adding a language is data + pack callbacks.
- Performance: fast matcher for simple full-match regexes (literal alternations, fixed patterns/classes, prefix/suffix `.*`) with PCRE2/JIT fallback, compact hash-set matcher for very large literal alternations, thread-local PCRE2 match-data reuse, cached token match flags, precompiled `chunk_re` regexes, UTF-8 fast paths, stack buffers in the matcher, and a prehashed English MaxEnt chunker feature list. Full conformance runs in ~6 s for Spanish, ~27 s for English and ~35 s for French (Release).
- Published extension rules (`grammar-extension.xml`) and fixes to LanguageTool rules (`grammar-fixes.xml`) per language are loaded after `grammar.xml`/`style.xml` and compiled into packs/bundles; LanguageTool-compatible `grammar_custom.xml` user/distribution rules load whenever present (even alongside a pack). See [`docs/07-data-packs.md`](docs/07-data-packs.md).
- Compiled, versioned binary data packs (`ll-data`, format version 3): `grammar.pack`, `style.pack` and `disambiguation.pack` with a string table, varint encoding, pattern deduplication and checksum; language loaders prefer packs when present and fall back to XML otherwise. `ll-data bundle` packages a complete language (packs, dictionaries, models, SRX, wordlists, licenses, manifest) into a single `.llpack` file, optionally zlib-compressed, accepted directly as `data_dir`. See [`docs/07-data-packs.md`](docs/07-data-packs.md).
- Public C API v0.2 (`include/liblanguage/liblanguage.h`, ABI version 1): versioned `struct_size`/`abi_version` structs, language/rule/category introspection, rule include/exclude/category filters, `include_disabled`, `include_picky` (rules tagged `picky`), `keep_overlapping_matches`, `include_spelling`, suggestion/text limits, cancellation callback, explicit-length and single-sentence check entry points, `ll_match` metadata (`category_name`, `rule_url`), a public speller API (check/suggest/personal dictionary/ignore/prohibit lists, system Hunspell dictionary catalog and persistent user dictionaries), token/sentence analysis (`ll_analyze` + `ll_analysis_*`), language unload, user rules loading (`ll_engine_load_rules_file`) and structured load diagnostics. `ll_check` uses a first-token/POS rule index. See [`docs/06-c-api.md`](docs/06-c-api.md).
- `ll-check` CLI (text/JSON), `ll-conformance` harness, `ll-data` pack compiler and Python ctypes bindings (`bindings/python/`, including introspection/options/speller APIs).

## Build

Dependencies: C11 compiler, CMake ≥ 3.16, PCRE2 10.43 or newer (`libpcre2-8`; Debian 12 and Ubuntu 24.04 have an older one), libxml2 (optional with `-DLL_USE_XML=OFF`) and Python 3 for the data fetch helper. `utf8proc` is vendored in `third_party/utf8proc`. For Galician, Danish, German and system Hunspell dictionary spelling, `libhunspell` is linked optionally when found (`-DLL_USE_HUNSPELL=OFF` disables the search and build; without it, system dictionaries report `LL_ERROR_NOT_SUPPORTED`).

Raw LanguageTool data is **not** committed to this repository: it lives in the companion [`liblanguage/liblanguage-data`](https://github.com/liblanguage/liblanguage-data) repository (snapshot tag `data-2026.12.6-lt68`, LanguageTool 6.8). Fetch the pinned snapshot into the ignored `data/` directory before building/testing:

```console
$ python3 scripts/fetch_data.py
# or from a local checkout of the data repo:
# python3 scripts/fetch_data.py --repo ../liblanguage-data
$ cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
$ cmake --build build
$ ctest --test-dir build
$ ./build/ll-check --help
```

`fetch_data.py` extracts the raw `data/` tree and verifies every `data/<lang>/manifest.json` (file sizes and SHA-256). The fetched `data/` directory is git-ignored and contains all XML rules, dictionaries, models, word lists and license notices needed by the library, tests, `ll-conformance` and `ll-data`.

Targets:

- `liblanguage.so` / `liblanguage.a` (shared by default; `-DLL_BUILD_SHARED=OFF` for static).
- `ll-check`: CLI (`--json`, `--all`, `--picky`/`--level PICKY`, `--keep-overlapping`, `--filtered`, `--rules a,b`, `--lang CODE`, `--data-dir DIR`).
- `ll-conformance`: runs the `grammar.xml` examples like LanguageTool's `PatternRuleTest` (`--lang es` default, `--lang gl` for Galician, `--lang it` for Italian, `--lang da` for Danish, `--lang sk` for Slovak, `--lang ro --data-dir data/ro` for Romanian, `--lang en --data-dir data/en` for English, `--lang fr --data-dir data/fr` for French, `--lang ast` for Asturian, `--lang br` for Breton, `--lang pt` or a variant such as `--lang pt-BR` for Portuguese, `--lang de` or `--lang de-CH` for German; `--shard I/N` runs every N-th rule, to split a run over several processes).
- `ll-data`: compiles XML rules into versioned binary packs and complete language bundles (`ll-data compile data/es`, `ll-data bundle data/en out.llpack --compress`, `ll-data info`, `ll-data bundle-info`; see [`docs/07-data-packs.md`](docs/07-data-packs.md)). The `Release` workflow (`.github/workflows/release.yml`) builds compressed `<lang>.llpack` bundles for all thirteen languages on `v*` tags, verifies them with pack-only conformance and attaches them to the GitHub release.
- `ll-bench`: load/check/analyze latency benchmark per language (`--json`, `--iterations`, `--text`, `--text-file`); `scripts/run_benchmarks.sh` runs all languages.
- `scripts/fetch_data.py`: downloads/extracts the pinned raw data snapshot (`data-2026.12.6-lt68` from `liblanguage/liblanguage-data`) or a local checkout/archive, then verifies all per-language manifests. The companion data repository also hosts `scripts/lt_data.py` (`manifest`, `verify`, `import`) for updating upstream LanguageTool data; CI checks out the pinned data tag and verifies every `data/<lang>/manifest.json`.
- `scripts/diff_languagetool.py` + `tests/corpus/`: optional differential corpus comparison against a local LanguageTool installation (`--all`, `--picky`; compares rule ids, UTF-8 offsets and replacements). The expanded corpora cover 364 lines / 213 matches at the default level (221 with `--picky`) across all eight languages and `en-GB`, and match a local LanguageTool 6.8 oracle with 0 differences in both modes. `scripts/check_corpus.py` compares `ll-check` output against the `tests/corpus/expected/*.json` snapshots without Java and runs as the `corpus-regression` CTest. Known differences on other probes are data/SRX-version ellipsis behavior (Italian/English), Hunspell suggestion lists, which can vary with the installed libhunspell version, and French remote/n-gram/Grammalecte rules outside the local XML scope.
- `tests/fuzz/`: libFuzzer harnesses (`fuzz_pack`, `fuzz_bundle`, `fuzz_xml`, `fuzz_text`) with seed corpora; build with `-DLL_BUILD_FUZZERS=ON` (Clang).
- `ll-test-unit`: unit tests (FSA/dictionary, taggers, tokenizers, speller, filters, `<regexp>` rules, SRX sentences, Galician, Italian, Danish, Slovak, English and French packs, compiled pack/bundle round-trip/corruption/loading, public API/analysis/speller/unload/diagnostics, concurrency).
- `python-bindings` (CTest, when Python 3 and shared build are available): runs `bindings/python/test_liblanguage.py`.
- `corpus-regression` (CTest, when Python 3 and tools are available): runs `scripts/check_corpus.py`, comparing `ll-check --json` against the `tests/corpus/expected/*.json` snapshots.

Install / package:

```console
$ cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr/local \
    -DLL_DATA_DIR=/usr/local/share/liblanguage/es
$ cmake --build build && cmake --install build
$ pkg-config --cflags --libs liblanguage
```

The install step copies the shared library, public header, CLI tools, `liblanguage.pc`, the Python binding module (`share/liblanguage/python/liblanguage.py`) and the thirteen data packs (`share/liblanguage/es`, `gl`, `it`, `da`, `sk`, `ro`, `en`, `fr`, `ast`, `br`, `pt`, `de`). Setting `LL_DATA_DIR` to the installed Spanish data path makes `ll_engine_load_language(engine, "es", NULL)` find it after installation; `LL_DATA_ROOT` defaults to the parent of `LL_DATA_DIR` (or to `data` in the source tree), so other languages are found at `LL_DATA_ROOT/<code>` (`gl`, `it`, `da`, `sk`, `ro`, `en`, `fr`). Pass `-DLL_DATA_ROOT=...` to override it explicitly. The `pkg-config` `datadir` variable points to the data root containing all installed language directories.

The data directories default to compile-time `LL_DEFAULT_DATA_DIR` (`data/es` in this source tree) for Spanish and `LL_DEFAULT_DATA_ROOT/<lang>` (`data/gl`, `data/it`, `data/da`, `data/sk`, `data/ro`, `data/en`, `data/fr`, `data/ast`, `data/br`) for other languages. Pass `--data-dir` or call `ll_engine_load_language(engine, code, dir)` to use another location.

**Pack-only build:** configure with `-DLL_USE_XML=OFF` to build without libxml2. In this mode language data must be loaded from `.pack` files or complete `.llpack` bundles (XML grammar/disambiguation loading is stubbed out; SRX and `tags.tagdict` use the built-in mini XML parser). Unit/Python tests are skipped automatically because they use XML source data.

Compiled packs are optional. Run `./build/ll-data compile data/<lang>` to write `grammar.pack`, `style.pack` (when `style.xml` is present) and `disambiguation.pack` next to the XML; language loaders pick them up automatically and avoid XML parsing at startup. Keep the XML files as the source of truth and re-run `ll-conformance` after compiling. See [`docs/07-data-packs.md`](docs/07-data-packs.md) for the format and pack-only validation workflow.

## Usage

```console
$ printf 'LA semana pasada no vino.\n' | ./build/ll-check
<stdin>:1:1: LA [MAYUSCULAS_INICIO_FRASE] (mayúsculas a principio de frase)
    Revise las mayúsculas a principio de frase.
    Sugerencias: La

$ printf 'Capitulo 3.\n' | ./build/ll-check
<stdin>:1:1: Capitulo [DIACRITICS_01[2]] (verbo/adj o nombre 01)
    Si es adjetivo o nombre, se escribe con tilde.
    Sugerencias: Capítulo

$ ./build/ll-conformance
Reglas totales: 1735
Reglas probadas: 1735 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 3216/3216 (100.0%)
Ejemplos negativos: 3795/3795 (100.0%)
Ejemplos triggers_error: 35/35
Total ejemplos:     7046/7046 (100.0%)

$ printf 'Os can está no prado.\n' | ./build/ll-check --lang gl
<stdin>:1:1: Os can [GENERAL_NUMBER_AGREEMENT_ERRORS[1]] (Concordancia de número: Xeral)
    Posíbel erro de concordancia de número.
    Sugerencias: O can | Os cans

$ ./build/ll-conformance --lang gl
Reglas totales: 308
Reglas probadas: 308 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 423/423 (100.0%)
Ejemplos negativos: 279/279 (100.0%)
Ejemplos triggers_error: 0/0
Total ejemplos:     702/702 (100.0%)

$ ./build/ll-conformance --lang it
Reglas totales: 141
Reglas probadas: 141 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 169/169 (100.0%)
Ejemplos negativos: 106/106 (100.0%)
Ejemplos triggers_error: 0/0
Total ejemplos:     275/275 (100.0%)

$ ./build/ll-conformance --lang da
Reglas totales: 78
Reglas probadas: 78 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 105/105 (100.0%)
Ejemplos negativos: 128/128 (100.0%)
Ejemplos triggers_error: 0/0
Total ejemplos:     233/233 (100.0%)

$ ./build/ll-conformance --lang sk
Reglas totales: 170
Reglas probadas: 170 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 176/176 (100.0%)
Ejemplos negativos: 176/176 (100.0%)
Ejemplos triggers_error: 0/0
Total ejemplos:     352/352 (100.0%)

$ ./build/ll-conformance --lang en --data-dir data/en
Reglas totales: 6162
Reglas probadas: 6162 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 9980/9980 (100.0%)
Ejemplos negativos: 13210/13210 (100.0%)
Ejemplos triggers_error: 191/191
Total ejemplos:     23381/23381 (100.0%)

$ printf "He don't like fish.\n" | ./build/ll-check --lang en --data-dir data/en
<stdin>:1:4: do [HE_VERB_AGR[1]] (Agreement error: Non-third person/past tense verb with 'he/she/it' or a pronoun)
    The pronoun 'He' is usually used with a third-person or a past tense verb.
    Sugerencias: does | did
```

Public API (see `include/liblanguage/liblanguage.h`):

```c
ll_engine *engine = NULL;
ll_engine_new(&engine);
ll_engine_load_language(engine, "es", "data/es");
ll_engine_load_language(engine, "gl", "data/gl");
ll_engine_load_language(engine, "it", "data/it");
ll_engine_load_language(engine, "da", "data/da");
ll_engine_load_language(engine, "sk", "data/sk");
ll_engine_load_language(engine, "ro", "data/ro");
ll_engine_load_language(engine, "en", "data/en");
ll_result *res = NULL;
ll_check(engine, "es", "LA semana pasada no vino.", NULL, &res);
for (size_t i = 0; i < ll_result_count(res); i++) {
    const ll_match *m = ll_result_get(res, i);
    /* m->rule_id, m->from, m->to, m->message, m->suggestions, ... */
}
ll_result_free(res);
ll_engine_free(engine);
```

Offsets (`from`/`to`) are UTF-8 byte offsets; `line`/`column` are 1-based (`column` in code points). Check options use `LL_CHECK_OPTIONS_INIT` or `ll_check_options_init(&opts)` (zero-initialized options are rejected by the ABI check); see `docs/06-c-api.md` for introspection, rule filtering, limits/cancellation and the public speller API.

### Python bindings

`bindings/python/liblanguage.py` is a standard-library-only `ctypes` wrapper around the public API:

```python
from liblanguage import CheckOptions, Engine

with Engine() as engine:
    engine.load_language("es")
    engine.load_language("gl")

    for m in engine.check("LA semana pasada no vino.", "es"):
        print(m.rule_id, m.text, m.suggestions)

    opts = CheckOptions(rules=["DIACRITICS_01"])
    for m in engine.check("El niño Capitulo 3.", "es", opts):
        print(m.text, m.start, m.end, m.line, m.column)
```

Run the example or tests from the repository root:

```console
$ PYTHONPATH=bindings/python python3 bindings/python/example.py
$ PYTHONPATH=bindings/python python3 -m unittest discover -s bindings/python -v
$ ctest --test-dir build --output-on-failure
```

The wrapper finds `build/liblanguage.so` (or the platform equivalent) automatically, or use `Engine(library_path=...)` / `LIBLANGUAGE_LIBRARY`. Data lookup uses the compiled-in defaults, `Engine(data_root=...)`, `LIBLANGUAGE_DATA_ROOT`, or an explicit `data_dir` argument to `load_language()`. See `bindings/python/README.md` and `bindings/python/pyproject.toml` for optional local installation.

## Repository layout

```
include/liblanguage/liblanguage.h   public C API
src/core/                           language-independent engine
  fsa.c dict.c                      Morfologik CFSA2 + tag/synth dictionaries
  regex.c                           PCRE2 wrapper + Java compatibility
  xml.c                             entities.ent expansion + libxml2 loader
  pattern.c grammar.c matcher.c     pattern model, grammar.xml, matching engine
  suggestions.c                     messages, suggestions, synthesis, antipatterns, <regexp>
  speller.c                         Morfologik Speller port (findSimilarWords / isMisspelled)
  spelling.c                        Synthetic spelling rules (Morfologik + Hunspell dispatch)
  hunspell.c                        Optional libhunspell backend (HunspellRule, LL_USE_HUNSPELL)
  native_rules*.c native_replace.c  Native Java-style rules (generic, replace, compound, misc,
  native_compound.c native_misc.c   repeated words, style/readability, metric/imperial units)
  native_repeated.c native_style.c
  native_units.c
  multitoken.c                      MultitokenSpeller port
  srx.c                             SRX sentence segmentation engine (segment.srx)
  disambig.c                        multiword/global chunkers + disambiguation.xml actions
  engine.c                          public API, pipeline, result handling, loader registry,
                                    RepeatedPatternRuleTransformer (min_prev_matches)
  tokenizer.c tagger.c sentence.c   generic token/sentence helpers + pack dispatch
  filters.c                         generic filter dispatch
src/lang/es/                        Spanish pack (loader, tokenizer, additional tags, filters)
src/lang/gl/                        Galician pack (loader, tokenizer, additional tags)
src/lang/it/                        Italian pack (loader, date filter)
src/lang/da/                        Danish pack (loader)
src/lang/sk/                        Slovak pack (loader)
src/lang/ro/                        Romanian pack (loader, custom tokenizer)
src/lang/en/                        English pack (loader, tokenizer, OpenNLP chunker, synthesizer, filters)
src/lang/fr/                        French pack (loader, tokenizer, tagger, synth, speller, filters)
src/lang/ast/                       Asturian pack (loader)
src/lang/br/                        Breton pack (loader, tokenizer, tagger, date filter, BR_TOPO)
src/lang/pt/                        Portuguese pack (loader, tokenizer, tagger, synth, speller, filters, accentuation rule)
src/lang/ca/                        Catalan pack (loader, tokenizer, tagger, synth, speller, filters, native rules)
src/lang/de/                        German pack (loader, tagger, compounds, chunker, synth, speller, filters, native rules)
data/                               Fetched raw LanguageTool data (git-ignored; scripts/fetch_data.py)
scripts/fetch_data.py               Pinned data snapshot fetcher/verifier (raw data lives in liblanguage-data)
tools/                              ll-check, ll-conformance, ll-data
tests/                              C unit tests
bindings/python/                    ctypes Python module, example, tests, pyproject.toml
third_party/utf8proc/               vendored utf8proc (MIT)
docs/                               LanguageTool knowledge, testing, C design, plan
```

## Repository separation

- **`liblanguage/liblanguage`** (this repository): C library, CLI tools, tests, build system, docs, CI and release workflow.
- **`liblanguage/liblanguage-data`**: raw LanguageTool data snapshot for the thirteen languages (`data/<lang>/`), license notices, manifests and the `scripts/lt_data.py` import/verification helper. Pinned tag for this release: `data-2026.12.6-lt68`.
- **User artifacts**: GitHub Releases of this repository, built from version tags (`v*`), with compressed single-file `<lang>.llpack` bundles (and normal GitHub source snapshots). Raw data and generated artifacts are not committed to Git.

## Documentation

- [`docs/README.md`](docs/README.md): index.
- [`docs/01-architecture-language-tool.md`](docs/01-architecture-language-tool.md): LanguageTool pipeline, data files, FSA format, tagger, tokenizer, synthesizer.
- [`docs/02-rule-engine.md`](docs/02-rule-engine.md): `grammar.xml` semantics, suggestions, pitfalls.
- [`docs/03-disambiguation.md`](docs/03-disambiguation.md): multiword chunker, disambiguation actions, unifier, internal tags.
- [`docs/04-testing-and-conformance.md`](docs/04-testing-and-conformance.md): `PatternRuleTest`, conformance harness, metrics, suites to port.
- [`docs/05-c-library-multilingual.md`](docs/05-c-library-multilingual.md): language pack design, memory/threads, portability.
- [`docs/06-c-api.md`](docs/06-c-api.md): public C API reference (status codes, errors, ownership, thread safety, examples).
- [`docs/07-data-packs.md`](docs/07-data-packs.md): `ll-data` pack compiler, binary pack format and pack-only conformance workflow.
- [`docs/08-java-rules.md`](docs/08-java-rules.md): LanguageTool Java-rule inventory and native C implementations (all 108 Java rules plus 15 transformed `REP_*` style rules).
- [`docs/PLAN.md`](docs/PLAN.md): phased plan, milestones, acceptance criteria, risks.
- [`AGENTS.md`](AGENTS.md): operational guide and golden rules.

## Next steps

See `docs/PLAN.md`. Remaining work:

1. Additional bindings (WebAssembly/LSP) and performance work (matcher/filter hot paths, conformance profiling).
2. CI with sanitizers/fuzzing (including pack loaders) and optional pack extensions (compression, packing dictionaries/SRX/text, build-time pack generation).

## License

Code in this repository: LGPL-2.1-or-later (`LICENSE`). `utf8proc` is MIT (`third_party/utf8proc/LICENSE`).

Raw language data lives in the companion `liblanguage-data` repository and retains its upstream licenses: LanguageTool data, `spanish-pos-dict` and `english-pos-dict` are LGPL-2.1; the French POS dictionary (`french-pos-dict` 0.7, based on Morphy) is CC-BY-SA-4.0 and the French lexique/Hunspell notices are MPL-2.0; OpenNLP 1.5 models are Apache-2.0; Hunspell dictionaries retain their GPL/LGPL/MPL notices. Those license and notice files are included under `data/<lang>/` when fetched (for example `data/<lang>/LICENSE-LanguageTool.txt`, `data/en/LICENSE-OpenNLP.txt`, `data/en/NOTICE-OpenNLP.txt`, `data/fr/README_lexique.txt`, `data/fr/hunspell/README_fr.txt`, and `data/{gl,da,ro}/hunspell/`). See [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) for the summary.
