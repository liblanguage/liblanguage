# AGENTS.md — liblanguage

Guide for agents working on **liblanguage**, a portable C11 library for native, Java-free grammar checking based on LanguageTool's XML rules and dictionaries. Everything must behave like **LanguageTool 6.8**: when in doubt, its source code decides.

Thirteen languages: Spanish, Galician, Italian, Danish, Slovak, Romanian, English, French, Asturian, Breton, Portuguese, German and Catalan, with the regional variants of English, Portuguese, German and Catalan.

## Where to look

| Before you touch | Read |
|---|---|
| `matcher.c`, `suggestions.c`, `regex.c`, filters | `docs/02-rule-engine.md`, above all “Pitfalls and findings” |
| `disambig.c`, `unifier.c`, multiword chunkers | `docs/03-disambiguation.md`, above all its pitfalls |
| Tests, conformance, CI, fuzzing, LanguageTool comparison | `docs/04-testing-and-conformance.md` |
| A new language | `docs/05-c-library-multilingual.md` |
| `include/liblanguage/liblanguage.h` | `docs/06-c-api.md` (the public contract) |
| `pack.c`, `bundle.c`, `ll-data` | `docs/07-data-packs.md` |
| `native_*.c` | `docs/08-java-rules.md` |
| Any source file: what it does, how that part works | `docs/09-implementation-notes.md` |
| What was done and what is next | `docs/PLAN.md` |

In short: `src/core/` is the generic engine, `src/lang/<code>/` has what is particular to each language behind `ll_language_ops` (`internal.h`), `tools/` the command line programs, `bindings/python/` the ctypes binding and `third_party/utf8proc` the vendored Unicode library.

## Build and test

```bash
python3 scripts/fetch_data.py             # pinned raw data into data/ (offline: --repo ../liblanguage-data)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build -j3                # unit, python-bindings and corpus-regression
./build/ll-conformance --lang gl          # Spanish without --lang; see the baseline below
./build/ll-conformance --lang en --shard 0/4   # every 4th rule; run 0/4..3/4 in parallel
printf 'LA semana pasada no vino.\n' | ./build/ll-check --lang es --json
python3 scripts/diff_languagetool.py --help    # compare with a local LanguageTool
```

Sanitizers (run the unit tests and the conformance of the languages that you touched):

```bash
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS='-fsanitize=address -fno-omit-frame-pointer' -DLL_BUILD_SHARED=OFF
cmake --build build-asan
ASAN_OPTIONS=detect_leaks=1 ./build-asan/ll-test-unit
ASAN_OPTIONS=detect_leaks=1 ./build-asan/ll-conformance --lang gl --max-fail 1
```

Dependencies: PCRE2 10.43 or newer (`libpcre2-8`), for the lookbehinds of variable length; libxml2, unless built with `-DLL_USE_XML=OFF`; optional zlib (compressed bundles) and optional `libhunspell` (linked when found unless `-DLL_USE_HUNSPELL=OFF`; used for German, Galician, Danish and system dictionary spelling). Do not add GLib to the core.

## Baseline (do not break)

`ll-conformance` must report these numbers, with 0 rules skipped by filters and 0 unsupported, both from XML and from packs:

| `--lang` | Examples | Rules |
|---|---:|---:|
| `es` | 7046/7046 | 1735 |
| `gl` | 702/702 | 308 |
| `it` | 275/275 | 141 |
| `da` | 233/233 | 78 |
| `sk` | 352/352 | 170 |
| `ro` | 1154/1154 | 457 |
| `en`, `en-US` | 23381/23381 | 6162 |
| `en-GB` | 23430/23430 | 6143 |
| `en-AU`, `en-NZ` | 23255/23255 | 6111 |
| `en-CA` | 23256/23256 | 6112 |
| `en-ZA` | 23230/23230 | 6107 |
| `fr` | 17873/17873 | 6984 |
| `ast` | 125/125 | 71 |
| `br` | 1834/1834 | 675 |
| `pt` | 7422/7422 | 2983 |
| `pt-PT` | 8350/8350 | 3393 |
| `pt-BR` | 7657/7658 | 3147 |
| `pt-AO`, `pt-MZ` | 7440/7440 | 2996 |
| `de` | 11503/11505 | 5228 |
| `de-DE`, `de-AT` | 11567/11569 | 5265 |
| `de-CH` | 11568/11570 | 5273 |
| `ca` | 24876/24892 | 9406 |
| `ca-ES-valencia` | 24816/24898 | 9410 |
| `ca-ES-balear` | 24852/24892 | 9406 |

The failures are known and come from upstream. Do not special-case them in the harness:

- `pt-BR`: `DIACRITICS[11]` expects the European spelling `anónimo`; the Brazilian dictionary suggests `anônimo`.
- `de`: `BEST_BESTE[2]` and `[4]`; the auxiliary English tagger marks `best` as `_english_ignore_`.
- `ca`: 15 examples of `GERUNDI_POSTERIORITAT` expect answers of a remote service, and `CA_MULTITOKEN_SPELLING_TWO[1]` is tested upstream without the English module. The variants also fail examples that expect the central form of a word.

Also: no ASan errors or leaks, and `tests/corpus/expected/` only changes when LanguageTool gives the same result.

## Engine golden rules

1. Matcher works on **whitespace-free** tokens; `tokens[0]` is `SENT_START`; `SENT_END` is a reading on the last token.
2. Text/POS regexes are anchored to the whole string (`Matcher.matches()`); `regexp_match`/`regexp_replace` are not anchored. `<regexp>` rules use find mode.
3. `UNKNOWN` is a token-level flag (“no real POS”), not “reading without POS”.
4. Exceptions on `<and>` groups are checked against all readings of the token.
5. `<rulegroup>` antipatterns (grammar and disambiguation) accumulate onto child rules; grammar antipatterns are evaluated without the immunization check.
6. Preserve `SENT_END` and flags when replacing readings in disambiguation (`ll_token_set_readings`).
7. `remove` with `<wd>` uses empty fields as wildcards; `filter` acts only on the first token of the range; `unify` filters out non-matching/inconsistent readings.
8. Out-of-range `<match no="N">` points to the last token of the match; text inside `<match>` is a static lemma that enables `postagRegexp`.
9. `postag_replace` with several readings builds a `|`-joined target; without `postag_replace`, use the last matching tag.
10. `suppress_misspelled` on `<message>` discards the match if no suggestion remains.
11. `RuleWithMaxFilter`: remove contained matches of the same rule.
12. Do not trim spaces inside `<suggestion>`; deduplicate suggestions in order; adjust case only if `matchPreservesCase`.
13. Disambiguation runs: global `spelling_global.txt` chunker → `multiwords.txt` chunker → language rules → `disambiguation-global.xml` rules.
14. LanguageTool `AnalyzedSentence.getText()` normalizes typographic apostrophes (`’` → `'`); filters that extract match text for suggestions must mirror that (`lt_text_copy`).
15. `IsEnglishWordFilter` uses the auxiliary English tagger; `_english_ignore_` is a real POS, except in test mode (`ll_set_test_mode(1)`): LanguageTool's `PatternRuleTest` runs without the English module, so the examples expect no such tag.
16. `<token/>` with no text/POS is a wildcard; an empty `<exception/>` is ignored (LanguageTool `finalizeExceptions` only adds non-empty exceptions).
17. Sentence text bounds include leading/trailing whitespace for `<regexp>` rules; `SENT_START` carries `sent_text_start`/`sent_text_end`. For Galician `ll-conformance` mirrors LanguageTool's `gl|eo|br|ca|zh` special case: positive examples are matched against a single analyzed sentence, while negatives/triggers use normal sentence splitting.
18. `<regexp>` rule `<match no="N" regexp_match regexp_replace>` refers to capture group N of the rule regex and uses `replaceFirst` semantics; suggestions may include these matches.
19. `ll_utf8_upper_first`/`lower_first` skip non-letter/digit characters (LanguageTool `changeFirstCharCase`), so `{suggestion}` becomes `{Suggestion}` when the match starts uppercase.
20. Galician `GalicianWordTokenizer` is reproduced exactly, including Java `replaceAll` non-overlap quirks and the `yyyy-mm-dd` replacement quirk when a dot is inside the sentence.
21. Grammar rule antipatterns work by immunizing tokens (LanguageTool `IMMUNIZE`), not by range overlap: mark tokens covered by antipattern matches and let `skip`/optional tokens bypass them. `ll_rule_match_sentence_ex` also switches to the pre-disambiguation token snapshot for `<pattern raw_pos="yes">` rules.
22. Token references (`<token><match no="N"/></token>`) substitute the reference into the token template (including surrounding literal text), apply `regexp_match`/`regexp_replace` and `case_conversion`, and also resolve references inside `<and>` groups. `resolve_token_ref_n` handles this.
23. `test_all_readings` shares its `prevMatched` flag across the whole candidate loop of one pattern token (including optional next-element probes and `skipMaxTokens`), matching LanguageTool; resetting it per candidate breaks `scope="next"` exceptions.
24. XML entity expansion must ignore `<!ENTITY>` declarations inside XML comments (LanguageTool data often keeps an older commented definition before the active one). Java regex character-class intersection `[...&&...]` is translated to a lookahead + class for PCRE2.
25. English typographic apostrophes (`’` → `'`) are normalized in token text and readings for words longer than one character while preserving `typographic_apostrophe`; `EnglishTagger`/`EnglishWordTokenizer` match LanguageTool behavior. Disambiguation `add` replaces a trailing no-POS reading (LanguageTool `addReading`).
26. Java token/exception text uses `StringTools.trimWhitespace` (remove indentation/newline whitespace runs, keep a single space between non-whitespace chars; preserve internal `<match>` placeholders); do not simply trim ends (French `FAIRE_PLUS_NOM_INCORRECT`).
27. Rule regex `\b`/`\B` stay Unicode (French `XXieme`/`BANC_BAN` examples); SRX compiles with `LL_REGEX_ASCII_BOUNDARY` to match Java's default ASCII boundaries (`Adiós. hola`, Romanian `șamd. șamd.`).
28. `raw_pos="yes"` antipatterns are evaluated/immunized on post-disambiguation tokens while the main pattern uses the pre-disambiguation snapshot; the final token of the last sentence gets a `PARA_END` reading (French `CE_SE`, `MOTS_COLLES_OU_SEPARES`).
29. Spanish/French optional leading marker tokens: suggestion capitalization uses the token before the marker if the first marker token is optional and skipped (`PRONSUJ_NONVERBE` `N'a`/`N'est`).
30. Very large pure literal alternations (French POS regexes > PCRE2's ~64 KiB compiled limit) use the hash-set fast matcher; leading `.`/`=` in character classes must be escaped for PCRE2 (Java `[...]` is a literal dot class).
31. `is_goal_specific="true"` rules are off unless `include_disabled` is set, like `default="off"`.
32. A match with an id of its own (`SpecificIdRule`: word lists, compounds) uses that id for priorities and overlaps; ids set with `setSpecificRuleId` are only labels (`rule_id_is_label`).
33. Overlaps are settled by priority, then by length in UTF-16 units, then the later rule wins: the position of the spelling rule (`spelling_order_of`) matters.
34. Case-insensitive comparison is per character (`equalsIgnoreCase`): `ß` never equals `ss`.
35. A disambiguation rule can set an empty POS tag (`postag=""`): the word is then known (`empty_tag`).
36. When the text directly before a match is `¿` or `¡` and every suggestion contains that same sign, the replaced span starts at the sign, so applying `Hola, ¿cómo estás?` to `¿Hola, cómo estás?` does not leave `¿Hola, ¿cómo estás?`.

## Conventions

- Raw data belongs to the companion repository `liblanguage/liblanguage-data` (pinned tag `data-2026.12.6-lt68`). `data/` is a git-ignored copy: do not edit it by hand. Never change `grammar.xml` to fix a LanguageTool rule: add a `<fix>` to `grammar-fixes.xml`. Do not commit `data/`, build directories, `dist/`, `.llpack`, `crash-*` or `__pycache__`.
- The version is in `CMakeLists.txt`, `liblanguage.h`, `liblanguage.py` and `pyproject.toml`; the release workflow checks it against the tag. A `v*` tag publishes a release.
- Public structs start with `struct_size` and `abi_version`: add fields only at the end, and accept older sizes.
- A change to the serialized rules needs a new pack version (`src/core/pack.c`), unless old packs still read correctly.
- Add a unit test for each fixed bug, and note notable changes in `docs/PLAN.md`.

## Licenses

Code LGPL-2.1-or-later (`LICENSE`), `utf8proc` MIT. The data has several licenses (LGPL, GPL, CC-BY-SA, MPL, Apache): see `THIRD_PARTY_NOTICES.md`, and update it when adding data.
