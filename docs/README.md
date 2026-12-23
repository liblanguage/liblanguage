# liblanguage Documentation

This directory contains the technical documentation for **liblanguage**, a portable C11 library for native, Java-free grammar checking based on LanguageTool's XML rules and dictionaries. The library supports multiple languages through a shared engine and per-language data/ops packs; Spanish (`es`), Galician (`gl`), Italian (`it`), Danish (`da`), Slovak (`sk`), Romanian (`ro`), English (`en`) and French (`fr`) are implemented and pass their complete `grammar.xml` conformance suites, both from XML and from compiled binary packs.

Raw language data is kept in the companion `liblanguage/liblanguage-data` repository (pinned tag `data-2026.12.6-lt68`) and fetched into the git-ignored `data/` directory with `python3 scripts/fetch_data.py`; user artifacts (`.llpack` bundles) are built by the release workflow and attached to GitHub Releases.

## Index

1. [LanguageTool architecture and data](01-architecture-language-tool.md)
   - Modules, analysis pipeline, key Java classes, data files, Morfologik FSA format, tagger, tokenizer, synthesizer.
2. [The `grammar.xml` rule engine](02-rule-engine.md)
   - XML loading, rules, patterns, exceptions, `skip`/`min`/`max`, unification, antipatterns, suggestions, case adjustment, `suppress_misspelled`, Java→PCRE2 regex notes, filters.
3. [Disambiguation and tagging](03-disambiguation.md)
   - Multiword chunker, XML rules in `disambiguation.xml`, actions, unifier, internal tags, filters and pitfalls.
4. [Testing and conformance](04-testing-and-conformance.md)
   - How LanguageTool tests its rules (`PatternRuleTest`), how `ll-conformance` replicates those tests, current metrics and suites to port.
5. [Multilingual C library design](05-c-library-multilingual.md)
   - Architecture, language-pack interface, portability, memory, threads, licensing, roadmap and a step-by-step guide for adding a language.
6. [C API reference](06-c-api.md)
   - Public API contract: status codes, error handling, ownership, thread safety, offsets, options and examples.
7. [Compiled data packs (`ll-data`)](07-data-packs.md)
   - Pack compiler CLI, `LLPK` binary format, runtime discovery, pack-only conformance and measurements.
8. [LanguageTool Java rules inventory](08-java-rules.md)
   - Native Java rules implemented in C (all 108), spellers and transformed `REP_*` style rules.
9. [Implementation notes](09-implementation-notes.md)
   - What each source file does and how the main parts work.
10. [Project plan](PLAN.md)
   - Current status, phased plan, milestones, acceptance criteria, risks and progress log.

There is also a short guide for agents in [`../AGENTS.md`](../AGENTS.md).

## One-page summary

- **LanguageTool** analyzes each sentence through this chain: word tokenizer → POS tagger → multiword chunker → XML disambiguator → rules (`PatternRule` and others) → `RuleMatch` with offsets, message and suggestions.
- Spanish rules live in **`data/es/grammar.xml`** (1619 rules), public extension rules in **`data/es/grammar-extension.xml`** (85 rules), fixes to LanguageTool rules in **`data/es/grammar-fixes.xml`** (user/distribution rules may be added as `grammar_custom.xml`), disambiguation in **`data/es/disambiguation.xml`** (733 rules), XML entities in **`data/es/entities.ent`**, multiword expressions in **`data/es/multiwords.txt`**, and dictionaries in **`data/es/es-ES.dict`** (POS, Morfologik CFSA2) and **`data/es/es-ES_synth.dict`** (form synthesis). English auxiliary data supports `IsEnglishWordFilter`.
- Galician rules live in **`data/gl/grammar.xml`** (308 rules), disambiguation in **`data/gl/disambiguation.xml`**, multiword expressions in **`data/gl/multiwords.txt`**, and dictionaries in **`data/gl/galician.dict`** and **`data/gl/galician_synth.dict`**.
- Italian rules live in **`data/it/grammar.xml`** (141 rules), disambiguation in **`data/it/disambiguation.xml`**, and dictionaries in **`data/it/italian.dict`** (ISO-8859-15, FSA5) and **`data/it/italian_synth.dict`** (UTF-8).
- Danish rules live in **`data/da/grammar.xml`** (78 rules), disambiguation in **`data/da/disambiguation.xml`**, and dictionary in **`data/da/danish.dict`** (UTF-8, FSA5).
- Slovak rules live in **`data/sk/grammar.xml`** and **`data/sk/grammar-typography.xml`** (170 rules), and dictionaries in **`data/sk/slovak.dict`** (UTF-8, CFSA2, PREFIX encoder) and **`data/sk/slovak_synth.dict`** (UTF-8).
- Romanian rules live in **`data/ro/grammar.xml`** (457 expanded rules), **`data/ro/disambiguation.xml`**, dictionaries in **`data/ro/romanian.dict`** / **`data/ro/romanian_synth.dict`** (FSA5 UTF-8), manual POS/synthesis additions in `added.txt`, and speller dictionary in `data/ro/hunspell/ro_RO.dict`.
- Asturian rules live in **`data/ast/grammar.xml`** (71 rules; no disambiguation or synthesis data), with dictionaries in **`data/ast/asturian.dict`** (UTF-8, CFSA v1) and `data/ast/hunspell/ast_ES.dict`.
- Breton rules live in **`data/br/grammar.xml`** (675 rules), disambiguation in **`data/br/disambiguation.xml`**, French place names in **`data/br/topo.txt`** and dictionaries in **`data/br/breton.dict`** (UTF-8, FSA5) and `data/br/hunspell/br_FR.dict`.
- Portuguese rules live in **`data/pt/grammar.xml`** and **`data/pt/style.xml`** plus variant extras in `data/pt/pt-PT/`, `pt-BR/`, `pt-AO/` and `pt-MZ/`, with shared entities in `data/pt/entities/`, disambiguation in **`data/pt/disambiguation.xml`** and dictionaries in **`data/pt/portuguese.dict`** / **`portuguese_synth.dict`** and `data/pt/spelling/`.
- German rules live in **`data/de/grammar.xml`** and **`data/de/style.xml`** plus variant extras in `data/de/de-DE-AT/` and `data/de/de-CH/`, disambiguation in **`data/de/disambiguation.xml`**, dictionaries in **`data/de/german.dict`** / **`german_synth.dict`** and `data/de/hunspell/`, and compound word lists in `data/de/jwordsplitter_words.txt` and `addedCompound.txt`.
- Catalan rules live in **`data/ca/grammar.xml`** plus Valencian extras in `data/ca/ca-ES-valencia/`, disambiguation in **`data/ca/disambiguation.xml`**, dictionaries in **`data/ca/ca-ES.dict`** / **`ca-ES_synth.dict`** / **`ca-ES_spelling.dict`** and the replacement lists in `data/ca/replace*.txt`.
- The rule engine and the disambiguator are **language-independent**; what is language-specific is the XML data, the tokenizer, additional tags, SRX language code, synthesizer configuration and language-specific filters.
- **liblanguage** implements natively in C (no Java/JVM): CFSA2/Morfologik dictionaries, UTF-8/Unicode via vendored `utf8proc`, PCRE2-based Java-compatible regex handling, libxml2 XML loading, the full pattern engine (including main `style.xml` and `RepeatedPatternRuleTransformer`), suggestion/synthesis pipeline (including `_spell_number_`), disambiguation actions, SRX sentence splitting, email/URL joining, Morfologik speller, optional dynamically loaded Hunspell backend, multitoken speller, English auxiliary tagger, all Spanish/Galician/English/French filters and all 108 LanguageTool 6.8 Java rules (generic and language-specific, including spellers for all eight languages). Python ctypes bindings live in `bindings/python/`.
- English rules live in **`data/en/grammar.xml`** (5572 rules) plus main **`data/en/style.xml`** (535 rules) and variant extras in `data/en/en-US/`..`en-NZ/` (6162 rules for `en`/`en-US`), with `disambiguation.xml`, dictionaries, speller/AvsAn/coherency data and native OpenNLP models.
- Compiled binary packs (`ll-data compile <data-dir>`, format version 3) store grammar, main style and disambiguation XML in a versioned `LLPK` format with a string table, varints, shared-pattern deduplication and checksum; loaders prefer packs when present and fall back to XML. `ll-data bundle` creates a complete single-file `.llpack` language bundle (packs, dictionaries, models, SRX, wordlists, licenses, manifest; optional zlib compression) accepted directly as `data_dir`.
- Quality tooling: `tests/fuzz/` libFuzzer harnesses (packs, bundles, XML, text), `ll-bench` benchmark tool, `scripts/fetch_data.py` pinned-data fetcher/verifier, `scripts/lt_data.py` manifest/verify/import helper in the companion `liblanguage-data` repository (with per-language `data/<lang>/manifest.json`), `.github/workflows/ci.yml` (Release, ASan, fuzz smoke) and `.github/workflows/release.yml` (builds/attaches compressed `.llpack` bundles on `v*` tags).
- API v0.2 (ABI v1) adds versioned structs, language/rule/category introspection, rule/category filters, `include_spelling`, limits/cancellation, explicit-length and single-sentence checks, public speller API, token/sentence analysis (`ll_analyze`), user rules loading, unload/diagnostics and a first-token/POS rule index for `ll_check`.
- Current conformance metrics: Spanish **7046/7046** examples (1735 rules including main `style.xml` and `grammar-extension.xml`), Galician **702/702** examples (308 rules), Italian **275/275** examples (141 rules), Danish **233/233** examples (78 rules), Slovak **352/352** examples (170 rules), Romanian **1154/1154** examples (457 rules), English **23381/23381** examples (6162 rules including main `style.xml` and `en-US` extras; variant counts in `docs/04`) French **17873/17873** examples (6984 rules including main `style.xml`), Asturian **125/125** examples (71 rules), Breton **1834/1834** examples (675 rules), German **11503/11505** (`de`), **11567/11569** (`de-DE`, `de-AT`) and **11568/11570** (`de-CH`; the same two upstream examples fail in all four), Catalan `ca` **24876/24892** (9406 rules), `ca-ES-valencia` **24816/24898** (9410), `ca-ES-balear` **24852/24892** (9406), and Portuguese **7422/7422** (`pt`), **8350/8350** (`pt-PT`), **7657/7658** (`pt-BR`, one upstream example is variant-dependent) and **7440/7440** (`pt-AO`, `pt-MZ`), with 0 skipped filters and 0 unsupported rules; all give the same results from pack-only data directories. Unit tests and ASan/LeakSanitizer runs are clean.
- The biggest pitfalls discovered are summarized in the “Pitfalls and findings” sections of [02-rule-engine.md](02-rule-engine.md) and [03-disambiguation.md](03-disambiguation.md); read them before touching the engine.
- See [PLAN.md](PLAN.md) for the roadmap and progress log.

## How to use this documentation

- To understand the data format and the pipeline: start with `01`.
- To port or debug the rule engine: `02`.
- To understand why a sentence gets tagged in a particular way: `03`.
- To validate changes: `04`; `./build/ll-conformance` and `./build/ll-conformance --lang gl` are the quick references.
- For architecture, language packs and adding a new language: `05` and `PLAN.md`.
- For compiled packs, pack-only validation and the binary format: `07`.
- For the Java-rule inventory and native implementations: `08`.
