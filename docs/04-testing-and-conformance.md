# 4. Testing and Conformance

## 4.1 How LanguageTool tests its rules (`PatternRuleTest`)

Source: `languagetool-core/src/test/java/org/languagetool/rules/patterns/PatternRuleTest.java` (base class; `SpanishPatternRuleTest` and `GalicianPatternRuleTest` instantiate it). It runs under Maven (`mvn test`) and is the reference for "what it means for a rule to work".

### Setup

- `validatePatternFile(lang)`: validates the XML against the XSD.
- `validateRuleIds(lang, allRulesLt)`: checks that there are no duplicate IDs.
- `validateSentenceStartNotInMarker`: warns if a `<marker>` includes `SENT_START`.
- `validateUnifyIgnoreAtTheStartOfUnify`: checks that `unify-ignore` is not at the start of a `<unify>`.
- `validateParenthesisInSynthesisMatches`: checks parentheses in synthesis `<match>` elements.
- `getAllPatternRules(lang, lt)`: gets all pattern rules (including `default="off"` rules and expanded variants from `<or>`/phrases).
- `testRegexSyntax`, `testMessages`: validate regex syntax and that messages are not empty or `TODO`/`lorem ipsum` (`default=off` rules skip the latter check).

### Running the examples

For each rule (each expanded variant):

1. **`testCorrectSentences`** (`rule.getCorrectExamples()`, examples without `correction` and without `type="incorrect"`/`"triggers_error"`):
   - Take the `<example>` text, remove `\n` and `\t` (`replaceAll("[\\n\\t]+", "")`).
   - `cleanXML(goodSentence)` = `replaceAll("<([^<].*?)>", "")` (strips tags such as `<marker>`).
   - Analyze the text with the full LanguageTool pipeline (`lt.analyzeText` → sentences → `rule.match`), with the rule isolated (the test `JLanguageTool` has that rule; spelling rules are disabled if `CHECK_WITH_SENTENCE_SPLITTING`).
   - **There must be no match** of that rule (in any sentence). Otherwise, failure.

2. **`testBadSentences`** (`rule.getIncorrectExamples()`: examples with a `correction` attribute **or** `type="incorrect"`):
   - The original example must contain `<marker>…</marker>`; if not, an error is recorded ("No error position markup") and it continues (no further checks).
   - `expectedMatchStart = index of "<marker>"`; `expectedMatchEnd = index of "</marker>" - len("<marker>")` in the text **with the marker tags included**; the clean text is the example without the `<marker>`/`</marker>` tags.
   - Analyze the clean text and run the rule; collect matches from all variants of the rule (same id/subId) and all sentences.
   - Require **exactly 1 match** (`matches.size() == 1`). Otherwise, fail with the number found.
   - Require the match `[fromPos, toPos)` to equal `[expectedMatchStart, expectedMatchEnd)` exactly.
   - `assertSuggestions`: `expectedCorrections` are obtained by splitting the `correction` attribute on `|` (each alternative is an expected suggestion, in order). If there is no `correction` (e.g. `type="incorrect"` without correction), suggestions are not checked. If there are:
     - If the expected list is non-empty and its first item is not empty: the rule must have a `<suggestion>` in the message or in `suggestionsOutMsg` (or a filter).
     - The real suggestions (`getSuggestedReplacements()`) must be **exactly equal** (same order, same strings) to the expected ones. If `correction=""` is expected, no suggestions are expected (an empty suggestion list or a single empty suggestion is accepted).
   - Additionally, for rules without complex phrases, LanguageTool checks that substituting each suggestion into the text does not trigger the same rule again; `ll-conformance` does not replicate that extra check.

3. **`testErrorTriggeringSentences`** (`type="triggers_error"` **without** a `correction` attribute; if `correction` is present, the example is classified as incorrect, see below):
   - Clean the XML (including `<marker>` if present) and analyze.
   - Only require **at least one match** of the rule; position and suggestions are not checked.

### Classifying `<example>` (per `PatternRuleHandler`)

- Inside `<antipattern>`: an antipattern example; **`PatternRuleTest` does not use it** to validate the rule (only other tools/tests do). `ll-conformance` ignores them for conformance.
- If it has a `correction` attribute (even `correction=""`) or `type="incorrect"` → **incorrect** example (positive; position and suggestions checked).
- Otherwise, if `type="triggers_error"` → **triggers_error** example (only requires ≥1 match).
- Otherwise → **correct** example (requires 0 matches).

### Details to replicate the tests

- Examples run through the **full pipeline**: tokenizer, tagger, multiword chunker and XML disambiguator. Not just the pattern on plain text.
- The test `JLanguageTool` has the rule isolated, but analysis (tagging/disambiguation) is the language's normal one. Spelling rules are disabled if the sentence-splitting flag is active.
- In `getMatchesForText`, matches are computed sentence by sentence and offsets are adjusted by adding the length of previous sentences (`matchOffset += analyzedSentence.getText().length()`). If the sentence splitter differs from LT's SRX on an example, offsets can shift; `grammar.xml` examples are usually a single sentence.
- LanguageTool's `PatternRuleTest` uses `getMatchesForSingleSentence` for bad examples of `gl`, `eo`, `br`, `ca` and `zh` (no sentence splitting); `ll-conformance` mirrors that special case for Galician.
- `expectedMatchStart/End` are indices in the example text **with** the `<marker>` tags; removing `<marker>` (10 characters) and `</marker>` (11), the expected offset in the clean text is directly the index of `<marker>` in the original and the index of `</marker>` minus 10. Be careful with examples with several `<marker>` or nested `<marker>` (not used in `grammar.xml`).
- LanguageTool uses UTF-16 `String` indices; **liblanguage uses UTF-8 byte offsets** consistently, and the examples match because markers and text are measured in bytes.
- Examples with both `type="triggers_error"` and `correction` are normal incorrect examples (with marker/correction), not triggers_error.
- Examples with `type="correct"` are correct examples (not distinguished from other negative ones).

## 4.2 liblanguage's conformance harness

Implementation: `tools/ll-conformance.c`. Raw data is kept in the companion `liblanguage/liblanguage-data` repository and fetched into the git-ignored `data/` directory first (`python3 scripts/fetch_data.py`, pinned tag `data-2026.12.4-lt68`); commands:

```console
$ python3 scripts/fetch_data.py             # once per checkout (downloads/verifies data)
$ ./build/ll-conformance                    # Spanish (default --lang es)
$ ./build/ll-conformance --lang gl          # Galician
$ ./build/ll-conformance --lang it          # Italian
$ ./build/ll-conformance --lang da          # Danish
$ ./build/ll-conformance --lang sk          # Slovak
$ ./build/ll-conformance --lang ro --data-dir data/ro  # Romanian
$ ./build/ll-conformance --lang en --data-dir data/en  # English
$ ./build/ll-conformance --lang fr --data-dir data/fr  # French
$ ./build/ll-conformance --rule ID          # single rule (base id or id[subId])
$ ./build/ll-conformance --max-fail 0       # show all failures
$ ./build/ll-conformance --verbose          # verbose failure output
$ ./build/ll-conformance --data-dir DIR     # custom data directory
```

It replicates `PatternRuleTest` for the rules of `grammar.xml`:

- Rules with supported filters are executed with filters applied. `--filtered` includes rules with unsupported filters as identity (debugging only); currently all rules in all supported languages are supported, so it makes no difference.
- It classifies each `<example>` like LT (see 4.1), strips `\n`/`\t`, extracts the marker, runs the full analysis pipeline (tokenizer + tagger + multiword chunker + XML disambiguator; SRX sentence splitting for negatives/triggers, single-sentence analysis for Galician positive examples as in LT) and `ll_rule_match_sentence`.
- It checks: exactly 1 match, exact position, exact suggestions (split on `|`), 0 matches on negatives, ≥1 on triggers_error.
- Examples under `<antipattern>` are ignored.

### Current results (December 2026)

Spanish (`./build/ll-conformance`):

```
Reglas totales: 1728
Reglas probadas: 1728 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 3203/3203 (100.0%)
Ejemplos negativos: 3779/3779 (100.0%)
Ejemplos triggers_error: 35/35
Total ejemplos:     7017/7017 (100.0%)
```

Galician (`./build/ll-conformance --lang gl`):

```
Reglas totales: 308
Reglas probadas: 308 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 423/423 (100.0%)
Ejemplos negativos: 279/279 (100.0%)
Ejemplos triggers_error: 0/0
Total ejemplos:     702/702 (100.0%)
```

Italian (`./build/ll-conformance --lang it`):

```
Reglas totales: 141
Reglas probadas: 141 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 169/169 (100.0%)
Ejemplos negativos: 106/106 (100.0%)
Ejemplos triggers_error: 0/0
Total ejemplos:     275/275 (100.0%)
```

Danish (`./build/ll-conformance --lang da`):

```
Reglas totales: 78
Reglas probadas: 78 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 105/105 (100.0%)
Ejemplos negativos: 128/128 (100.0%)
Ejemplos triggers_error: 0/0
Total ejemplos:     233/233 (100.0%)
```

Slovak (`./build/ll-conformance --lang sk`):

```
Reglas totales: 170
Reglas probadas: 170 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 176/176 (100.0%)
Ejemplos negativos: 176/176 (100.0%)
Ejemplos triggers_error: 0/0
Total ejemplos:     352/352 (100.0%)
```


Romanian (`./build/ll-conformance --lang ro --data-dir data/ro`):

```
Reglas totales: 457
Reglas probadas: 457 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 769/769 (100.0%)
Ejemplos negativos: 385/385 (100.0%)
Ejemplos triggers_error: 0/0
Total ejemplos:     1154/1154 (100.0%)
```

English (`./build/ll-conformance --lang en --data-dir data/en`):

```
Reglas totales: 6162
Reglas probadas: 6162 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 9980/9980 (100.0%)
Ejemplos negativos: 13210/13210 (100.0%)
Ejemplos triggers_error: 191/191
Total ejemplos:     23381/23381 (100.0%)
```

French (`./build/ll-conformance --lang fr --data-dir data/fr`):

```
Reglas totales: 6984
Reglas probadas: 6984 (omitidas por filtro: 0, no soportadas: 0)
Ejemplos positivos: 9167/9167 (100.0%)
Ejemplos negativos: 8686/8686 (100.0%)
Ejemplos triggers_error: 20/20
Total ejemplos:     17873/17873 (100.0%)
```

- 1728 Spanish rules (1619 grammar + 31 main `style.xml` + 78 `grammar-extension.xml`), 308 Galician rules, 141 Italian rules, 78 Danish rules, 170 Slovak rules, 457 Romanian rules, 6162 English rules and 6984 French rules (5311 grammar + 1673 main `style.xml`) loaded (including rules inside `rulegroup`; Slovak also loads `grammar-typography.xml`; Spanish/English/French load main `style.xml`; English loads `en-US/grammar.xml` + `en-US/style.xml` extras, and the other English variants load main `style.xml` and their own `en-XX/` extras).
- Spanish: all 1728 rules and **7017/7017 examples** pass (positive 3203/3203, negative 3779/3779, triggers 35/35; 0 skipped filters, 0 unsupported). The `mail-archive.com` case is handled by `disambiguation-global.xml` (`_IS_URL`) and the English tagger/`IsEnglishWordFilter`; `DOBLE_ESPACIO` is implemented as a generic `<regexp>` rule.
- Galician: all 308 rules and **702/702 examples** pass (positive 423/423, negative 279/279, triggers 0/0; 0 skipped filters, 0 unsupported).
- Italian: all 141 rules and **275/275 examples** pass (positive 169/169, negative 106/106, triggers 0/0; 0 skipped filters, 0 unsupported).
- Danish: all 78 rules and **233/233 examples** pass (positive 105/105, negative 128/128, triggers 0/0; 0 skipped filters, 0 unsupported).
- Slovak: all 170 rules and **352/352 examples** pass (positive 176/176, negative 176/176, triggers 0/0; 0 skipped filters, 0 unsupported).
- Romanian: all 457 rules and **1154/1154 examples** pass (positive 769/769, negative 385/385, triggers 0/0; 0 skipped filters, 0 unsupported).
- English: all 6162 rules (5627 grammar/variant + 535 main style.xml) and **23381/23381 examples** pass (positive 9980/9980, negative 13210/13210, triggers 191/191; 0 skipped filters, 0 unsupported). Variants: `en-GB` 6143 rules / 23430 examples, `en-AU` 6111 / 23255, `en-CA` 6112 / 23256, `en-NZ` 6111 / 23255, `en-ZA` 6107 / 23230 (all 100%).
- French: all 6984 rules (5311 grammar + 1673 main style.xml, including large literal-alternation POS regexes up to 59 KB) and **17873/17873 examples** pass (positive 9167/9167, negative 8686/8686, triggers 20/20; 0 skipped filters, 0 unsupported). Uses `disambiguation-global.xml` for URL/email handling, `FrenchWordTokenizer`/`FrenchTagger`, French synthesis/number-to-words, all French filters and `FR_SPELLING_RULE`. The 13 remaining French Java rules are native C rules and are covered by `ll-test-unit`/Python bindings instead of `ll-conformance`: `COMMA_PARENTHESIS_WHITESPACE`, `DOUBLE_PUNCTUATION`, `WHITESPACE_RULE`, `UPPERCASE_SENTENCE_START`, `SENTENCE_WHITESPACE`, `UNPAIRED_BRACKETS`, `TOO_LONG_SENTENCE`, `TOO_LONG_PARAGRAPH`, `FR_SIMPLE_REPLACE_SIMPLE`, `FR_COMPOUNDS`, `FR_REPEATEDWORDS`, `FRENCH_WHITESPACE` and `FRENCH_WHITESPACE_STRICT` (6998 rules for `fr` in introspection: 6984 XML + 14 Java/speller rules).
- Asturian: all 71 rules and **125/125 examples** pass (positive 73/73, negative 52/52; 0 skipped filters, 0 unsupported).
- Breton: all 675 rules and **1834/1834 examples** pass (positive 987/987, negative 847/847; 0 skipped filters, 0 unsupported). Positive examples are matched against a single analyzed sentence, like LanguageTool's `gl|eo|br|ca|zh` special case.
- Portuguese: `pt` 2983 rules and **7422/7422 examples** (positive 4977/4977, negative 2443/2443, triggers 2/2), `pt-PT` 3393 rules and **8350/8350**, `pt-AO`/`pt-MZ` 2996 rules and **7440/7440**, `pt-BR` 3147 rules and **7657/7658** (0 skipped filters, 0 unsupported). The `pt-BR` failure is `DIACRITICS[11]`, whose example expects the pt-PT spelling `anónimo`; `ll-conformance --lang pt-BR` therefore exits with a non-zero status.
- German: `de` 5228 rules and **11503/11505 examples** (positive 7510/7512, negative 3975/3975, triggers 18/18), `de-DE`/`de-AT` 5265 rules and **11567/11569**, `de-CH` 5273 rules and **11568/11570** (0 skipped filters, 0 unsupported). The two failures are `BEST_BESTE[2]` and `BEST_BESTE[4]`, whose example words the auxiliary English tagger marks as English; `ll-conformance` therefore exits with a non-zero status.
- Catalan: `ca` 9406 rules and **24876/24892 examples** (positive 14319/14335, negative 10520/10520, triggers 37/37), `ca-ES-valencia` 9410 rules and **24816/24898**, `ca-ES-balear` 9406 rules and **24852/24892** (0 skipped filters, 0 unsupported; every negative example passes in the three). `ll-conformance` therefore exits with a non-zero status. The failures come from the upstream examples:
  - all three: 15 examples of `GERUNDI_POSTERIORITAT` expect canned answers of LanguageTool's remote rewriting service, and `CA_MULTITOKEN_SPELLING_TWO[1]` (`the guardian`) expects a match that the auxiliary English tagger prevents;
  - variants only: examples of the shared rules expect the central form (`sento`, `produeixin`) where the variant suggests its own (`sent`, `produïsquen`), or report a word that the variant's tagger knows (`eixarreix` in `OBEIX_OBEEIX`). LanguageTool's `PatternRuleTest` does not run the shared rules for variants.
- The Asturian, Breton, Portuguese, German and Catalan corpus snapshots (`tests/corpus/expected/{ast,br,pt-BR,pt-PT,de-DE,de-CH,ca,ca-ES-valencia}.json`) were generated by liblanguage and have **not** been compared with a LanguageTool oracle yet; run `scripts/diff_languagetool.py --lang ast|br|pt-BR|pt-PT|de-DE|de-CH|ca|ca-ES-valencia` to do so. Their unit tests do port LanguageTool's own JUnit expectations.
- Full Spanish suite runtime in Release: ~6 s; engine load: ~0.3 s (~0.6 s for English including OpenNLP models). Galician suite: ~0.4 s; Italian suite: ~0.2 s; Danish suite: ~0.2 s; Slovak suite: ~0.3 s; English suite: ~1.5 min; French suite: ~35 s (engine load ~1.2 s).
- Unit tests: `./build/ll-test-unit` (also run via `ctest --test-dir build`), including 4-thread concurrency, SRX cases, Spanish filters, Galician tokenizer/tagger/rules, Italian tokenizer/tagger/DateCheckFilter/speller, Danish tokenizer/tagger/repetition/Hunspell rules, Slovak PREFIX-encoded tagger/typography/speller rules, Romanian tokenizer/tagger/speller/rules, English tokenizer/tagger/speller/chunker/raw_pos/antipattern/filter checks, French tokenizer/tagger/rules/filters/speller/large-regex checks, French native Java rules (generic punctuation/whitespace including CRLF/blank-line/tab cases, unpaired brackets, readability, simple replace, compounds at sentence start and proper nouns, repeated words, `FRENCH_WHITESPACE`/`_STRICT` with thin/no-break spaces, case-insensitive MAC/smiley anti-patterns, URL schemes and `include_disabled`), Spanish/English/Italian/Slovak/Romanian `MORFOLOGIK_RULE_*` and French `FR_SPELLING_RULE` spelling rule checks (prohibited/ignored words, run-on, split/join, case conversion, multiword apostrophes, URLs/emails), Galician/Danish `HUNSPELL_RULE` checks, main style.xml rules and `RepeatedPatternRuleTransformer` (`min_prev_matches`/`distance_tokens`, rulegroup grouping, short messages), `_spell_number_` synthesis, native Java-rule checks for all rule families and public API contract tests.
- Python bindings tests: `python-bindings` CTest (when Python 3 and shared build are available) or `PYTHONPATH=bindings/python python3 -m unittest discover -s bindings/python -v`; covers all eight languages, spelling rules, native Java rules, options, offsets, errors and concurrent checks.
- Sanitizers: `build-asan` with `ASAN_OPTIONS=detect_leaks=1` is clean on `ll-test-unit` and all eight conformance runs.

## 4.3 Other LanguageTool tests worth porting

In the Spanish module (`languagetool-language-modules/es/src/test/java/org/languagetool/...`):

- `tagging/es/SpanishTaggerTest`: word and sentence tagging (readings, lemmas, POS, capitalization, `-mente`, prefixes, etc.).
- `tokenizers/es/SpanishWordTokenizerTest`: tokens for decimals, ordinals, hyphens, emails, URLs, etc.
- `tokenizers/es/SpanishSentenceTokenizerTest`: SRX sentence splitting (ported into `tests/test_unit.c`).
- `synthesis/es/SpanishSynthesizerTest`: exact and regex synthesis.
- `rules/es/SpanishPatternRuleTest`: runs `PatternRuleTest` for Spanish (our conformance harness covers the grammar example part; XML/ID/message validations are not in `ll-conformance`).
- `rules/es/MorfologikSpanishSpellerRuleTest`, `LanguageSpecificSpellcheckerTest`: spelling checker integration (ported in `src/core/spelling.c` and `src/lang/es/spanish_spelling.c`).
- `rules/es/SimpleReplaceRuleTest`, `SimpleReplaceVerbsRuleTest`, `SpanishWrongWordInContextRuleTest`, `SpanishWikipediaRuleTest`, `SpanishRepeatedWordsRuleTest`, `SpanishWordRepeatRuleTest`, `SpanishWordRepeatBeginningRuleTest`, `CompoundRuleTest`, `QuestionMarkRuleTest`, `SpanishUnpairedBracketsRuleTest`, `SpanishConfusionProbabilityRuleTest`, `SpanishRemoteRuleFilterTest`: language-specific Java rules and filters not driven by `grammar.xml` (all except the remote/AI filter implemented natively in `src/core/native_*.c`; the remote filter is not present in imported data).
- `JLanguageToolTest`, `SpanishConcurrencyTest`, `rules/es/SpanishTest`: general language tests, concurrency and long texts.

In the Galician module (`languagetool-language-modules/gl/src/test/java/org/languagetool/...`):

- `tagging/gl/GalicianTaggerTest`: word tagging examples (covered in `ll-test-unit` alongside tokenizer and rule checks).
- `rules/gl/GalicianPatternRuleTest`, `GalicianTest`, `GalicianConcurrencyTest`: grammar examples and language behavior (conformance harness covers the grammar examples; `ll-test-unit` covers tagger, tokenizer, filters and concurrency).

In the Italian module (`languagetool-language-modules/it/src/test/java/org/languagetool/...`):

- `tagging/it/ItalianTaggerTest`, `rules/it/ItalianPatternRuleTest`, `ItalianTest`: tagger, grammar examples and language behavior (covered by `ll-test-unit` and `ll-conformance --lang it`).

In addition, `languagetool-core/src/test` has tests for `PatternRuleTest`, `Unifier`, `MultiWordChunker`, `XmlRuleDisambiguator`, etc., and each language has its own `*PatternRuleTest`.

For supported languages:

1. **Minimum gate per language**: run `ll-conformance --lang <code>` and require a high threshold (currently 100% for all supported languages) before considering a language supported.
2. **Differential testing**: run LanguageTool (Java) and liblanguage on the same texts/examples and compare IDs, offsets and suggestions. `grammar.xml` examples are a good initial corpus; add real corpora per language.
3. **Unit tests per component**: FSA (lookup against known values), tokenizer, tagger, synthesizer, sentence splitter, regex (anchoring, replacements), matcher (skip/min/max/exceptions/AND/OR/unify), antipatterns.
4. **Fuzzing/robustness**: malformed XML, unusual Unicode input, empty texts, very long sentences, concurrent threads.
5. **Performance**: measure latency per sentence and memory; reuse per-thread buffers and share read-only data.

## 4.4 Debugging examples and analysis

- `./build/ll-conformance --rule ID` runs a single rule (base id or `id[subId]`).
- `./build/ll-check --rules ID --all --filtered --lang gl` tests a single rule on text from stdin or files.
- `./build/ll-check --json --lang gl` prints matches as JSON (rule id, offsets, message, suggestions).
- Internal debug helpers: `ll_analyze_text(engine, lang, text, &sentences, ...)` returns sentences with tokens (text, offsets, readings, chunk tags, whitespace_before, flags `sent_end`/`immunized`/`ignore_spelling`); `ll_rule_match_sentence(...)` runs a single rule on a sentence. `tools/ll-conformance.c` shows the pattern.
- Python bindings debugging: `PYTHONPATH=bindings/python python3 bindings/python/example.py` prints matches/suggestions for Spanish and Galician; `Engine.check(text, lang, CheckOptions(rules=[...]))` mirrors `ll-check --rules`.
- In Java, `PatternRuleTest` has a mode to run a single rule and utilities to print readings (`AnalyzedSentence.toString()`); useful as an oracle if something does not match.

## 4.3 Pack-only conformance (`ll-data`)

Compiled packs must produce identical conformance results to the XML loader. Build packs into a pack-only data directory (symlinking the non-XML resources) and run the normal harness:

```console
$ mkdir -p /tmp/packonly-es
$ for f in data/es/*; do
    b=$(basename "$f")
    case "$b" in
      grammar.xml|disambiguation.xml|disambiguation-global.xml|entities.ent) ;;
      *) ln -s "$(readlink -f "$f")" "/tmp/packonly-es/$b" ;;
    esac
  done
$ ./build/ll-data compile data/es --out /tmp/packonly-es
$ ./build/ll-conformance --data-dir /tmp/packonly-es
```

The same procedure is used for all languages (`--lang gl|it|da|sk`; `--lang ro --data-dir /tmp/packonly-ro`; `--lang en --data-dir /tmp/packonly-en`; `--lang fr --data-dir /tmp/packonly-fr`). All eight packs report the same 100% conformance as XML loading. See [`07-data-packs.md`](07-data-packs.md) for format and CLI details.

## 4.4 CI, fuzzing, benchmarks and data manifests

- **CI** (`.github/workflows/ci.yml`): checks out the pinned `liblanguage-data` tag into `.data-repo`, installs/verifies `data/`, then runs Release build + unit/Python tests + full eight-language conformance + manifest verification + benchmark smoke; ASan build with unit tests and Spanish/Galician conformance; Clang libFuzzer smoke job; pack-only build (`-DLL_USE_XML=OFF`, no libxml2) loading `.llpack` bundles with conformance checks (including French). A separate Release workflow (`.github/workflows/release.yml`) runs on `v*` tags, builds compressed `<lang>.llpack` bundles for all eight languages, verifies them with pack-only conformance and uploads them as GitHub Release assets.
- **Fuzzing** (`tests/fuzz/`): `fuzz_pack` (grammar/disambiguation pack loader), `fuzz_bundle` (`.llpack` parser/reader), `fuzz_xml` (XML grammar loader via libxml2), `fuzz_text` (loaded-language `ll_check`/`ll_analyze` on arbitrary UTF-8 text). Seed corpora live under `tests/fuzz/corpus/`. Build with:
  ```console
  $ CC=clang cmake -S . -B build-fuzz -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DLL_BUILD_FUZZERS=ON -DLL_BUILD_SHARED=OFF -DLL_BUILD_TOOLS=OFF -DLL_BUILD_TESTS=OFF
  $ cmake --build build-fuzz
  $ ./build-fuzz/fuzz_pack tests/fuzz/corpus/pack -runs=200 -max_len=4096
  $ LL_FUZZ_LANG=gl LL_FUZZ_DATA=data ./build-fuzz/fuzz_text tests/fuzz/corpus/text -runs=50 -max_len=1024
  ```
- **Benchmarks** (`tools/ll-bench.c`): measures language load time, average/min `ll_check`, average `ll_analyze`, match count and peak RSS; supports `--json`. `scripts/run_benchmarks.sh` runs all eight languages. These are smoke/diagnostic benchmarks, not hard CI thresholds.
- **Rules over a corpus** (`scripts/check_rules_corpus.py`): runs selected rules over plain text or `.gz` corpora in parallel and prints counts and examples. Use it to look for false positives before publishing a rule; `--grep` scans whole files for rare cases:
  ```console
  $ scripts/check_rules_corpus.py --lang es --extension --corpus corpus.txt
  ```
- **Differential corpus check** (`scripts/diff_languagetool.py`, `tests/corpus/`): optional script comparing rule ids, byte/char offsets (converted from LanguageTool UTF-16 offsets to UTF-8 bytes) and replacement lists between a local LanguageTool installation and `ll-check --json` over corpus files. Examples:
  ```console
  $ scripts/diff_languagetool.py --all --lt-root /opt/LanguageTool-6.8
  $ scripts/diff_languagetool.py --all --picky --lt-root /opt/LanguageTool-6.8
  $ scripts/diff_languagetool.py --lang es --lt-root /opt/LanguageTool-6.8 \
      --corpus tests/corpus/es.txt
  ```
  `--all` runs the `tests/corpus/<lang>.txt` corpora for `es`, `gl`, `it`, `da`, `sk`, `ro`, `en`, `en-GB`, `fr`, `ast`, `br`, `pt-BR`, `pt-PT`, `de-DE`, `de-CH`, `ca` and `ca-ES-valencia`; `--picky` enables picky-level rules on both sides. The expanded corpora (364 lines) cover grammar/spelling errors, native Java rules, punctuation/whitespace, URL/email tokenization, multi-sentence text, UTF-16 offset handling (emoji), English variants and clean sentences: **213 matches** at the default level and **221** with `--picky`, all matching a local LanguageTool 6.8 oracle with **0 differences** in both modes. `tests/corpus/expected/<lang>.json` stores normalized snapshots (rule id, offsets, matched text, suggestions, message, short message) for the Java-free regression check `scripts/check_corpus.py` (CTest `corpus-regression`, run by `ctest`); update snapshots after intentional behavior changes with `scripts/check_corpus.py --ll-check build/ll-check --update`.
  It reports `ONLY-LT`, `ONLY-LL` and suggestion-list differences for inspection (data versions and non-XML Java rules can differ). The differential script passes `--clean-overlapping` to the LanguageTool CLI (whose default is off, while `JLanguageTool`/liblanguage default is on) so both sides apply the same overlap filter. The differential script and unit tests also cover Java regex flag semantics (`(?U)` vs ASCII `\w/\d/\s/\b`), SRX sentence splitting (accented/non-ASCII words before periods, Romanian `șamd. șamd.`) and overlap/priority filtering (rule priorities, picky penalty, same-rule-group filtering, comma suggestion handling and `keep_overlapping_matches`), English suggestion filtering (apostrophe/`n't` prefixing and deduplication) and fast-regex parity (`V.*|N.*`, optional atoms/groups, mixed branches). Earlier runs against LanguageTool 6.6 matched all eight languages and all seven English codes (`en`, `en-US`, `en-GB`, `en-AU`, `en-CA`, `en-NZ`, `en-ZA`), including native `EN_A_VS_AN`/`EN_WORD_COHERENCY`, variant spelling rule ids/suggestions/messages and variant extras such as `OXFORD_SPELLING_Z_NOT_S`; the 6.8 oracle run above supersedes that for the nine corpora. Known differences on other probes are data/SRX-version ellipsis behavior (Italian/English), Hunspell suggestion lists, which can vary with the installed libhunspell version, and LanguageTool French rules outside the local XML scope (remote/n-gram/Grammalecte); U+FEFF inside text differs because LanguageTool `check` preprocesses it as markup while liblanguage keeps it as text. The script runs LanguageTool in full-document mode (not `--line-by-line`, which can drift offsets on multi-line inputs) and appends a trailing space to both sides to avoid LanguageTool CLI's `ignoreForIncompleteSentence` quirk on the final sentence without trailing whitespace. All native Java rules implemented in C (108 rules across the seven base languages plus 14 French rules) are covered by unit tests (messages, offsets, suggestions and rule metadata) and compared against LanguageTool directly; see `docs/08-java-rules.md` for the full inventory.
- **Data manifests and import** (`scripts/lt_data.py` in the companion `liblanguage/liblanguage-data` repository): every `data/<lang>/manifest.json` records language, source, license, provenance and per-file size + SHA-256. `scripts/fetch_data.py` downloads/extracts the pinned `data-2026.12.4-lt68` snapshot from that repository (or a local checkout/archive) and verifies every manifest; CI also runs `python3 .data-repo/scripts/lt_data.py verify data/<lang>`. In the data repository, `scripts/lt_data.py import --lang CODE --lt-root PATH --data-dir DIR [--force]` copies LanguageTool rule XMLs (`org/languagetool/rules/<code>`) and resource files (`org/languagetool/resource/<code>`, skipping `.class`/docs/build scripts) and regenerates the manifest; license files remain managed manually.
