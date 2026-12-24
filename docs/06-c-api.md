# 6. C API Reference

Public header: [`include/liblanguage/liblanguage.h`](../include/liblanguage/liblanguage.h).
The shared library exports only the public symbols (declared with `LL_API`); internal helpers are hidden from the dynamic symbol table.

## 6.1 Conventions

- **Strings:** NUL-terminated UTF-8 unless a function takes an explicit length. Text inputs to check/analyze functions must be valid UTF-8 (no overlong/invalid sequences or surrogates); explicit-length buffers must also not contain embedded NUL bytes (`LL_ERROR_INVALID_ARGUMENT` otherwise).
- **Offsets:** `ll_match.from` / `ll_match.to` are UTF-8 **byte** offsets into the checked text (`to` exclusive). `line` is 1-based; `column` is 1-based in Unicode code points.
- **Results:** functions return an `int` status (`LL_OK == 0`, errors are negative). `ll_last_error()` returns a human-readable message for the last failed call on the calling thread.
- **Options:** initialize `ll_check_options` with `ll_check_options_init(&opts)` or `ll_check_options opts = LL_CHECK_OPTIONS_INIT;`. `opts == NULL` also means defaults (including `include_spelling = 1`). Zero-initialized options are rejected with `LL_ERROR_ABI_MISMATCH`.
- **ABI/versioning:** `LL_ABI_VERSION` identifies the struct layouts; `ll_abi_version()` returns it from the loaded library. Structs shared across the ABI (`ll_check_options`, `ll_match`, `ll_language_info`, `ll_rule_info`, `ll_category_info`) start with `struct_size` and `abi_version`; input/info structs are validated by the library. `LL_VERSION_MAJOR/MINOR/PATCH` and `LL_VERSION_STRING` (currently `0.6.0`) identify the library release; `ll_version()` returns the same string.
- **Feature flags:** `LL_FEATURE_GRAMMAR`, `LL_FEATURE_DISAMBIGUATION`, `LL_FEATURE_SPELLING`, `LL_FEATURE_CHUNKER`, `LL_FEATURE_SRX`, `LL_FEATURE_MULTITOKEN`, `LL_FEATURE_BINARY_PACKS`.

## 6.2 Status codes (`ll_status`)

| Code | Value | Meaning |
|---|---:|---|
| `LL_OK` | 0 | Success |
| `LL_ERROR_INVALID_ARGUMENT` | -1 | NULL/invalid argument or bad struct size/index |
| `LL_ERROR_OUT_OF_MEMORY` | -2 | Allocation failure |
| `LL_ERROR_UNSUPPORTED_LANGUAGE` | -3 | Unknown language code |
| `LL_ERROR_LANGUAGE_NOT_LOADED` | -4 | Operation used a language not loaded in this engine |
| `LL_ERROR_LOAD_FAILED` | -5 | The language data is damaged or incomplete |
| `LL_ERROR_CHECK_FAILED` | -6 | Analysis failed while checking text |
| `LL_ERROR_CANCELLED` | -7 | Cancelled through `ll_check_options.cancel` |
| `LL_ERROR_TEXT_TOO_LARGE` | -8 | Text exceeds `ll_check_options.max_text_bytes` |
| `LL_ERROR_NOT_SUPPORTED` | -9 | Operation not supported by this language or build (for example a Hunspell speller when built with `-DLL_USE_HUNSPELL=OFF`) |
| `LL_ERROR_ABI_MISMATCH` | -10 | `abi_version` does not match `LL_ABI_VERSION` |
| `LL_ERROR_NOT_FOUND` | -11 | The requested rule was not found, or there is no data for the language (it is not installed) |
| `LL_ERROR_IO` | -12 | Reading or writing a user dictionary failed |

`ll_status_name(status)` returns a static English name for each code (including `"cancelled"`, `"text too large"`, `"not supported"`, `"ABI mismatch"`, `"not found"`, `"I/O error"`), never NULL.

## 6.3 Error handling

- `ll_engine_new()`, `ll_engine_load_language()`, check functions, introspection functions and speller functions clear the previous thread-local error at the start of the call; on failure they set a new message.
- `ll_last_error()` returns NULL if there is no error for the current thread.
- The returned error string is owned by the library and remains valid until the next liblanguage call on the same thread. Copy it if you need to keep it.
- Check the return status first; do not rely on the error text for program logic.
- Structured load warnings are available through `ll_engine_diagnostic_count()` / `ll_engine_diagnostic_get()` (see below).

## 6.4 Types and ownership

### `ll_engine`

Opaque handle created by `ll_engine_new()` and freed by `ll_engine_free()`. It holds loaded, read-only language data.

- `ll_engine_load_language(engine, code, data_dir)` loads a language pack (`"es"`, `"gl"`, `"it"`, `"da"`, `"sk"`, `"ro"`, `"en"`, `"fr"`, `"ast"`, `"br"`, `"pt"`, `"de"`, `"ca"` or a regional variant). `data_dir` is copied and may be NULL to look for the data in the directories of `ll_engine_add_data_path()` and then in the compiled-in ones. It may be a data directory (with `grammar.pack`/`disambiguation.pack` preferred over XML), a complete `.llpack` bundle file, or a directory containing `language.llpack`.

  Locale resolution normalizes separators and case (`es_ar`, `ES-AR` → `es-AR`) and then:
  1. an exact compiled-in language code (`es`, `en-GB`, `pt-BR`, ...) loads that pack;
  2. a compiled-in language locale (`es-ES` → `es`, `ca-ES` → `ca`, ...) loads that pack and keeps its curated dictionary;
  3. a regional locale of a compiled-in base language without its own pack (`es-AR`, `fr-CA`, `en-AG`, ...) loads the base pack under the requested code (`name` is the base language name, `locale` is the requested locale). If the build includes `libhunspell` and an exact system dictionary exists for that locale, the words of that dictionary are accepted too and its suggestions follow those of the pack; the spelling rule keeps its id, e.g. `MORFOLOGIK_RULE_ES`. The dictionary only adds words: `es-AR` accepts all that `es` does. `es-ES` does not look for a system dictionary;
  4. some regions use another variant: `de-BE` and `de-LU` load `de-DE`, `de-LI` loads `de-CH`, and `ca-valencia`/`ca-balear` are `ca-ES-valencia`/`ca-ES-balear`. The words of their system dictionary are added as in 3;
  5. a code with no compiled-in base language (`nl-NL`, `xx-XX`, ...) uses an exact (or unique base) system dictionary as a spelling-only `HUNSPELL_RULE` language when the build includes `libhunspell`. The same is done for a language of ours without data on the machine when `data_dir` is NULL; look at `LL_FEATURE_GRAMMAR` to tell them apart.

  A failed load leaves the engine usable: `LL_ERROR_NOT_FOUND` means that there is no pack data there, `LL_ERROR_LOAD_FAILED` that it is damaged or incomplete, `LL_ERROR_NOT_SUPPORTED` that a system-only dictionary needs a build with `libhunspell`, and `LL_ERROR_UNSUPPORTED_LANGUAGE` that neither a pack nor a system dictionary exists. If the system dictionary of a locale cannot be opened, the base pack loads with its curated dictionary and records a `spelling_dictionary_unavailable` diagnostic warning.
- `ll_engine_load_speller(engine, code, data_dir)` loads only what `ll_engine_get_speller()` needs: about 27 MB instead of 84 for Spanish, and 19 instead of 173 for English. Until the rest is there, the functions that check text or list rules return `LL_ERROR_LANGUAGE_NOT_LOADED`, and `ll_engine_language_info()` has no `LL_FEATURE_GRAMMAR`. `ll_engine_load_language()` with the same code adds the rules in place: the `ll_speller`, the words added or ignored and the user dictionary stay, also if that load fails. It does nothing if the language is loaded already, and a system dictionary language is always complete.
- `ll_language_is_installed(code, data_dir)` returns 1 if there is data for the language (including locale/base resolution), or a matching system dictionary for a non-compiled-in code, and 0 otherwise, without loading it. `data_dir` means the same as in `ll_engine_load_language()`. For packs it only looks for `language.llpack`, `grammar.pack` or `grammar.xml` (or the bundle file itself), so a damaged file counts as installed. `ll_supported_language_info()` lists the compiled-in languages, installed or not. It does not know the directories of an engine: use `ll_engine_find_available()`.
- `ll_engine_add_data_path(engine, dir)` adds a directory where to look for the data when no `data_dir` is given: `dir/CODE.llpack` or `dir/CODE/`, also under the base language of a variant. The first that has the language wins, and the compiled-in directories come last. The directory may not exist yet. Not concurrent with other calls on the engine.
- Loading a complete language more than once adds another pack; checks use the first loaded pack with that code.
- Loading/freeing is not concurrent with checks; `ll_engine_unload_language(engine, code)` unloads all loaded instances of a code. Each engine owns its data (two engines duplicate memory).
- Language codes: `es`, `gl`, `it`, `da`, `sk`, `ro`, `en` (US English default), `fr`, `pt`, `ast`, `br`, `de`, `ca`, plus Catalan variants `ca-ES-valencia` and `ca-ES-balear` (sharing the `ca` data directory and `MORFOLOGIK_RULE_CA_ES`), German variants `de-DE`, `de-AT`, `de-CH` (sharing the `de` data directory, with `GERMAN_SPELLER_RULE`, `AUSTRIAN_GERMAN_SPELLER_RULE` and `SWISS_GERMAN_SPELLER_RULE`), Portuguese variants `pt-PT`, `pt-BR`, `pt-AO`, `pt-MZ` (sharing the `pt` data directory, with `MORFOLOGIK_RULE_PT_PT`/`_PT_BR`/`_PT_AO`/`_PT_MZ`) and English variants `en-US`, `en-GB`, `en-AU`, `en-CA`, `en-NZ`, `en-ZA`. Each variant is a distinct loaded language code; English ones share the `en` data directory and their spelling rule is `MORFOLOGIK_RULE_EN_US`/`_EN_GB`/`_EN_AU`/`_EN_CA`/`_EN_NZ`/`_EN_ZA`, uses the matching `en_XX.dict` dictionary and `hunspell/spelling_en-XX.txt` word list, and reports variant-specific suggestions/messages via `en-US-GB.txt` (e.g. `colour` → `color` "British English" in US English; `color` → `colour` "American English" in British English). `ll_supported_language_count/info` lists all 28 codes.
- Built-in native rules: LanguageTool implements some rules in Java rather than `grammar.xml`. `ll_engine_rule_count/info/find_rule` include them and they participate in `rules`/`exclude_rules`/`categories` options. All 108 LanguageTool 6.8 Java rules across the seven base languages are implemented natively in C, and the French pack adds the Morfologik `FR_SPELLING_RULE` and its filters natively (see `docs/08-java-rules.md`), including `EN_A_VS_AN` (category `MISC`, type `misspelling`, *a* vs *an*), text-level `EN_WORD_COHERENCY` (`data/en/coherency.txt`), the generic rules (`COMMA_PARENTHESIS_WHITESPACE` `TYPOGRAPHY`, `DOUBLE_PUNCTUATION` `PUNCTUATION`, `WHITESPACE_RULE` `TYPOGRAPHY`, `UPPERCASE_SENTENCE_START` `CASING`, plus `SENTENCE_WHITESPACE` and picky `PUNCTUATION_PARAGRAPH_END` for Galician/English), and the language-specific rules (unpaired brackets/quotes, repetition/paragraph rules, simple-replace/compound/wrong-word/dash/apostrophe rules, repeated-words, readability/style and metric/imperial units). Main `style.xml` rules for Spanish (31), English (535) and French (1673) are loaded as pattern rules with `picky`/`default="off"` flags; rules with `min_prev_matches`/`distance_tokens` (LanguageTool `RepeatedPatternRuleTransformer`) are evaluated as text-level repeated rules over all sentences. They participate in rule/category options and introspection; for example Spanish exposes 1753 rules (1619 grammar + 31 style + 85 extension + 1 spelling + 17 native rules).
- `ll_engine_load_rules_file(engine, code, xml_path)` appends user rules/categories from an extra LanguageTool grammar XML file (same format as `grammar.xml`, without phrases/unifier definitions) to a loaded language, rebuilds the rule index and diagnostics. Requires a build with XML support (`LL_USE_XML=ON`); returns `LL_ERROR_LOAD_FAILED` on parse errors (partially added rules are rolled back). Not concurrent with checks.
- `ll_engine_unload_language(engine, code)` unloads all loaded instances of `code`, normalized like when loading (not concurrent with checks); its `ll_speller` is no longer valid; returns `LL_ERROR_LANGUAGE_NOT_LOADED` if none was loaded.
- `ll_engine_free(NULL)` is a no-op.

### Load diagnostics

`ll_engine_diagnostic_count(engine, code, &n)` and `ll_engine_diagnostic_get(engine, code, index, &diag)` return structured load warnings (for example `unsupported_rule` with the rule id, `unsupported_filter` with the filter class, or `no_rules`). Initialize `ll_diagnostic` with `LL_DIAGNOSTIC_INIT`; strings are owned by the engine. Healthy packs currently report zero diagnostics.

### Token/sentence analysis API

`ll_analyze(engine, code, text, &analysis)` and `ll_analyze_text(engine, code, text, len, &analysis)` run tokenizer + tagger + chunker + disambiguator and return an opaque `ll_analysis` handle (free with `ll_analysis_free`). It exposes:

- `ll_analysis_sentence_count` / `ll_analysis_sentence_get` — sentence byte offsets and `token_start`/`token_count` into the flat token list (`ll_analysis_sentence` initialized with `LL_ANALYSIS_SENTENCE_INIT`).
- `ll_analysis_token_count` / `ll_analysis_token_get` — token text, UTF-8 byte offsets, 1-based line/column, `sentence_index`, `sentence_start`/`sentence_end` flags and `readings[]` (`token`, `lemma`, `pos`; `lemma`/`pos` may be NULL). Synthetic `SENT_START`/`SENT_END`/`PARA_END` readings and the empty `SENT_START` token are omitted. Initialize `ll_analysis_token` with `LL_ANALYSIS_TOKEN_INIT`.

All strings/arrays are owned by the `ll_analysis` handle and valid until `ll_analysis_free()`.

### `ll_result` and `ll_match`

`ll_check*()` creates a result that owns all match strings, suggestion arrays and the matches array.

- `ll_result_count(result)` returns the number of matches (`0` if `result` is NULL).
- `ll_result_get(result, index)` returns a pointer to match `index` (0-based), or NULL if `result` is NULL or `index` is out of range.
- `ll_match` starts with `struct_size`, `abi_version`, `reserved`. String/array fields are owned by the result and remain valid until `ll_result_free(result)`: `rule_id` (full id), `rule_name`, `category_id`, `category_name`, `rule_url` (may be NULL), `type`, `message`, `short_message`, `suggestions[...]`. `is_spelling` (since 0.6.0) is 1 for the matches of the spelling rule, the one that `include_spelling` turns off; `type` does not tell, because many grammar rules are of type `misspelling` too. Do not free individual fields. Matches are ordered by start offset (stable rule order for equal offsets); by default overlapping matches are reduced using LanguageTool's priority rules (`CleanOverlappingFilter`), and overlapping subrules of the same base rule id keep the first (`SameRuleGroupFilter`).
- `ll_result_free(NULL)` is a no-op. After freeing, all pointers obtained from the result are invalid.

### `ll_check_options`

Initialize with `ll_check_options_init(&opts)` or `LL_CHECK_OPTIONS_INIT`. All fields are read during the check call only; the library does not retain pointers.

| Field | Meaning |
|---|---|
| `struct_size`, `abi_version` | ABI validation; use the init macro/function. |
| `rules`, `rule_count` | If `rule_count > 0`, run only rules whose base id or full id matches. |
| `exclude_rules`, `exclude_rule_count` | Exclude rules by base or full id after the whitelist. |
| `categories`, `category_count` | If `category_count > 0`, run only rules in these categories (category id or name). |
| `exclude_categories`, `exclude_category_count` | Exclude rules in these categories. |
| `include_disabled` | Include rules/categories marked `default="off"` or `default="temp_off"` (default: off; both are disabled by default in LanguageTool). |
| `include_picky` | Include rules tagged `picky` in `grammar.xml`/categories/rulegroups and native picky rules (default: off, matching LanguageTool `Level.DEFAULT`; use `Level.PICKY`/`--picky` semantics). Older callers passing the pre-`include_picky` `struct_size` are accepted and behave as `include_picky = 0`. |
| `keep_overlapping_matches` | Keep overlapping matches instead of applying LanguageTool's `CleanOverlappingFilter` (default: 0, matching `JLanguageTool`'s default `cleanOverlappingMatches = true`; set to 1 for LanguageTool CLI-style unfiltered output). `SameRuleGroupFilter` (overlapping subrules of the same base rule id) always runs. |
| `include_spelling` | Run the synthetic spelling rule when present (default: 1). Setting 0 avoids speller cost entirely. |
| `max_suggestions` | Limit suggestions per match (0 = unlimited). |
| `max_text_bytes` | Reject longer inputs with `LL_ERROR_TEXT_TOO_LARGE` (0 = unlimited). |
| `spans`, `span_count`, `span_size` | Parts of the text that are not prose, see below (default: none). |
| `cancel`, `cancel_user_data` | Callback returning non-zero to abort a check with `LL_ERROR_CANCELLED`; invoked before each sentence is analyzed, then per sentence and per candidate rule. |
| `include_filtered` | Debug/compatibility: include rules with unimplemented filters. |
| `only_rule_full_id` | Debug/compatibility: test only one full rule id. |

### Spans: formulas, code, footnote marks

A client that knows which parts of its text are not prose passes them as spans. The text and the offsets of the matches stay those of the client.

```c
/* "La matriz [[1,2],[3,4]] es cuadrada." */
ll_span spans[] = {{10, 23, LL_SPAN_OBJECT, 0}};
ll_check_options opts = LL_CHECK_OPTIONS_INIT;
opts.spans = spans;
opts.span_count = 1;
opts.span_size = sizeof(ll_span);
```

| Role | Meaning |
|---|---|
| `LL_SPAN_OBJECT` | It has a place in the sentence: a formula, code, an image. The rules see one unknown token (U+FFFC). |
| `LL_SPAN_HIDDEN` | The sentence reads as if it were not there: a footnote mark, a comment. |

- The content of a span is never analyzed, not even to split sentences. A plain number is better left in the text: the rules use it (`5 metro` → `5 metros`).
- No match overlaps a span, and no suggestion has the character that stands for an object. A real error across a span is lost.
- What is joined to an object with a hyphen is not spell checked (`$n$-ésimo`, `$n$-th`).
- In Spanish and English, a verb or an attribute still agrees with a noun that an object names: `La matriz $A$ es cuadrado` → `cuadrada`. An adjective right after the object is not checked (`La función $f$ continuo`), nor is any of this in the other languages.
- Spans must be sorted, not empty, without overlaps and at UTF-8 character boundaries, with a known role and `reserved` set to 0. Anything else is `LL_ERROR_INVALID_ARGUMENT`.
- `ll_span` can grow at the end: `span_size` tells which one the client has. Fields that the library does not know must be 0.
- Version 0.4.0 and older ignore the spans without an error. A client that loads the library at run time can look for the symbol `ll_check_options_init_sized`, which came with them.
- `ll_analyze()` has no options, and so no spans.

### Check entry points

- `ll_check(engine, code, text, opts, out)` — NUL-terminated text, full sentence splitting.
- `ll_check_text(engine, code, text, text_len, opts, out)` — explicit byte length; buffer need not be NUL-terminated; embedded NUL bytes are rejected.
- `ll_check_sentence(engine, code, text, opts, out)` — check the whole text as a single sentence (no sentence splitting).
- `ll_check_sentence_text(engine, code, text, text_len, opts, out)` — explicit-length single-sentence variant.

All return `LL_OK` and a non-NULL result (even with zero matches) on success; on failure `*out` is NULL.

### Introspection

Output structs must be initialized with their `*_INIT` macro; the library validates `struct_size`/`abi_version`. Returned strings are owned by the engine and remain valid until `ll_engine_free()`. `ll_rule_info.picky` reports whether a rule (or its rulegroup/category) carries the LanguageTool `picky` tag; `ll_rule_info.priority` reports the explicit XML `prio` value after rule > rulegroup > category inheritance (0 if none; language-specific priority maps are applied internally by the overlap filter). Older callers using a previous `ll_rule_info` size are accepted and leave trailing fields untouched.

- `ll_supported_language_count()` / `ll_supported_language_info(index, &info)` — compiled-in language metadata (`code`, `name`, `locale`, `features`; `data_dir` NULL and counts 0 until loaded).
- `ll_engine_language_count(engine, &n)` / `ll_engine_language_info(engine, index, &info)` — loaded language metadata including `data_dir`, `rule_count` (includes the synthetic spelling rule) and `category_count`. Spelling-only system dictionary languages report `code`/`locale` like `"es-ES"` and only `LL_FEATURE_SPELLING`.
- `ll_engine_available_count(engine, &n)` / `ll_engine_available_info(engine, index, &info)` — the languages that `ll_engine_load_language(engine, code, NULL)` can load on this machine, sorted by code: those with data, their regions with a system dictionary (`es-AR`) and, with `libhunspell`, the system dictionaries of other languages. `features` tells what each one can do, and `data_dir` where it is. `name` is in English, or the code for the languages that are not ours, so a program that shows them should take the name from the locale. The count makes the list again, so packs installed meanwhile appear; damaged packs are listed too.
- `ll_engine_find_available(engine, code, &info)` — the same for one code, also if the list does not have it (`es-MX` is loaded with the data of `es`). It returns the error that loading would.
- The system dictionaries are looked for once per engine in the standard directories (`~/.local/share/hunspell`, `~/Library/Spelling`, `/usr/local/share/hunspell`, `/usr/share/hunspell`, `/usr/share/myspell`, `/usr/share/myspell/dicts`, ...), not in Windows. Set `LIBLANGUAGE_HUNSPELL_PATH` (colon-separated directories) or `LIBLANGUAGE_HUNSPELL_DIR` before that to use others.
- `ll_engine_rule_count(engine, code, &n)` / `ll_engine_rule_info(engine, code, index, &info)` / `ll_engine_find_rule(engine, code, rule_id, &info)` — rule metadata: ids, name, category id/name, type, URL, filter class, unsupported reason, `default_off`, `is_spelling`, `is_regexp`, `has_filter`, example count. Rule lists include the synthetic spelling rule (`is_spelling = 1`).
- `ll_engine_category_count(engine, code, &n)` / `ll_engine_category_info(engine, code, index, &info)` — category id/name/type/default flag and rule count. A synthetic `TYPOS` category is included when the spelling rule's category is not present in `grammar.xml`.

### Public speller

`ll_speller` is a borrowed handle obtained with `ll_engine_get_speller(engine, code, &speller)`; it is valid until the language is unloaded or the engine is freed. Every language has one, but those of German, Galician, Danish and spelling-only system dictionary languages need a build with `libhunspell` (`LL_USE_HUNSPELL`): without it this function returns `LL_ERROR_NOT_SUPPORTED`. `ll_language_has_speller(code)` tells it without loading the language. An unknown or unloaded language is `LL_ERROR_LANGUAGE_NOT_LOADED`.

- `ll_speller_check(speller, word, &misspelled)` — sets 0/1; respects ignore/prohibit lists and language spelling hooks when available.
- `ll_speller_suggest(speller, word, max_suggestions, &suggestions, &count)` — returns malloc'd strings; free with `ll_suggestions_free(suggestions, count)` (`max_suggestions == 0` = unlimited). Uses the same suggestion pipeline as the spelling rule when available.
- `ll_speller_add_word` / `ll_speller_remove_word` — personal dictionary (adds/removes a word from the speller's plain dictionary; adding removes it from the prohibit list). If a user dictionary file is configured, the word is added to it or removed from it: the file is locked, read again and replaced atomically, so comments, permissions, symbolic links and the words of other programs stay (no lock in Windows). A write failure returns `LL_ERROR_IO`, and the word is still accepted until the engine is freed. A word that starts with `#` or a space, ends with a space or has a line break is `LL_ERROR_INVALID_ARGUMENT`.
- `ll_speller_set_user_dictionary(speller, path)` — loads `path` if it exists (UTF-8, one word or phrase per line; blank lines and lines starting with `#` ignored) into the personal dictionary and makes future `add_word`/`remove_word` calls update it. A missing file is fine (created by the first added word). Passing NULL or `""` disables saving. Words already in memory are kept, and are not copied to the new file. The path is copied. Reads or writes that fail return `LL_ERROR_IO`.
- `ll_speller_user_word_count(speller, &count)` / `ll_speller_user_word_get(speller, index, &word)` — list the words of the personal dictionary (sorted; the string is borrowed until the next speller mutation or `ll_engine_free()`).
- `ll_speller_add_ignore_word` / `ll_speller_remove_ignore_word` — manage the language's ignore list.
- `ll_speller_add_prohibit_word` / `ll_speller_remove_prohibit_word` — manage the language's prohibit list.
- Read-only speller calls are safe concurrently with checks. Mutations must not race with checks or other mutations on the same engine.

## 6.5 Function summary

```c
int  ll_engine_new(ll_engine **out);
void ll_engine_free(ll_engine *engine);
int  ll_language_is_installed(const char *lang_code, const char *data_dir);
int  ll_language_has_speller(const char *lang_code);
int  ll_engine_add_data_path(ll_engine *engine, const char *dir);
int  ll_engine_load_language(ll_engine *engine, const char *lang_code, const char *data_dir);
int  ll_engine_load_speller(ll_engine *engine, const char *lang_code, const char *data_dir);

size_t ll_supported_language_count(void);
int  ll_supported_language_info(size_t index, ll_language_info *out);
int  ll_engine_language_count(const ll_engine *engine, size_t *count);
int  ll_engine_language_info(const ll_engine *engine, size_t index, ll_language_info *out);
int  ll_engine_available_count(const ll_engine *engine, size_t *count);
int  ll_engine_available_info(const ll_engine *engine, size_t index, ll_language_info *out);
int  ll_engine_find_available(const ll_engine *engine, const char *lang_code, ll_language_info *out);
int  ll_engine_rule_count(const ll_engine *engine, const char *lang_code, size_t *count);
int  ll_engine_rule_info(const ll_engine *engine, const char *lang_code, size_t index, ll_rule_info *out);
int  ll_engine_find_rule(const ll_engine *engine, const char *lang_code, const char *rule_id, ll_rule_info *out);
int  ll_engine_category_count(const ll_engine *engine, const char *lang_code, size_t *count);
int  ll_engine_category_info(const ll_engine *engine, const char *lang_code, size_t index, ll_category_info *out);

void ll_check_options_init(ll_check_options *opts);   /* a macro over the next one */
void ll_check_options_init_sized(ll_check_options *opts, size_t struct_size);
int  ll_check(ll_engine *engine, const char *lang_code, const char *text,
              const ll_check_options *opts, ll_result **out);
int  ll_check_text(ll_engine *engine, const char *lang_code, const char *text, size_t text_len,
                   const ll_check_options *opts, ll_result **out);
int  ll_check_sentence(ll_engine *engine, const char *lang_code, const char *text,
                       const ll_check_options *opts, ll_result **out);
int  ll_check_sentence_text(ll_engine *engine, const char *lang_code, const char *text, size_t text_len,
                            const ll_check_options *opts, ll_result **out);

int  ll_engine_load_rules_file(ll_engine *engine, const char *lang_code, const char *xml_path);
int  ll_engine_unload_language(ll_engine *engine, const char *lang_code);
int  ll_engine_diagnostic_count(const ll_engine *engine, const char *lang_code, size_t *count);
int  ll_engine_diagnostic_get(const ll_engine *engine, const char *lang_code, size_t index,
                              ll_diagnostic *out);
int  ll_analyze(ll_engine *engine, const char *lang_code, const char *text, ll_analysis **out);
int  ll_analyze_text(ll_engine *engine, const char *lang_code, const char *text, size_t text_len,
                     ll_analysis **out);
void ll_analysis_free(ll_analysis *analysis);
int  ll_analysis_sentence_count(const ll_analysis *analysis, size_t *count);
int  ll_analysis_sentence_get(const ll_analysis *analysis, size_t index, ll_analysis_sentence *out);
int  ll_analysis_token_count(const ll_analysis *analysis, size_t *count);
int  ll_analysis_token_get(const ll_analysis *analysis, size_t index, ll_analysis_token *out);

int  ll_engine_get_speller(ll_engine *engine, const char *lang_code, ll_speller **out);
int  ll_speller_check(const ll_speller *speller, const char *word, int *misspelled);
int  ll_speller_suggest(const ll_speller *speller, const char *word, size_t max_suggestions,
                        char ***suggestions, size_t *count);
void ll_suggestions_free(char **suggestions, size_t count);
int  ll_speller_add_word(ll_speller *speller, const char *word);
int  ll_speller_remove_word(ll_speller *speller, const char *word);
int  ll_speller_add_ignore_word(ll_speller *speller, const char *word);
int  ll_speller_remove_ignore_word(ll_speller *speller, const char *word);
int  ll_speller_add_prohibit_word(ll_speller *speller, const char *word);
int  ll_speller_remove_prohibit_word(ll_speller *speller, const char *word);
int  ll_speller_set_user_dictionary(ll_speller *speller, const char *path);
int  ll_speller_user_word_count(const ll_speller *speller, size_t *count);
int  ll_speller_user_word_get(const ll_speller *speller, size_t index, const char **word);

void ll_result_free(ll_result *result);
size_t ll_result_count(const ll_result *result);
const ll_match *ll_result_get(const ll_result *result, size_t index);

const char *ll_last_error(void);
const char *ll_version(void);
uint32_t ll_abi_version(void);
const char *ll_status_name(int status);
```

## 6.6 Thread safety

- Loaded language data is immutable. After all languages are loaded, `ll_check*()` may be called concurrently from multiple threads on the same engine; each call produces an independent `ll_result`. Rule-index lookups are read-only and thread-safe.
- `ll_engine_load_language()`, `ll_engine_load_speller()`, `ll_engine_unload_language()` and `ll_engine_free()` must not be called concurrently with other operations on the same engine.
- Speller read-only calls (`check`/`suggest`) are safe concurrently with checks; speller mutations (add/remove word/ignore/prohibit) are not thread-safe with checks or other mutations.
- `ll_last_error()` is thread-local (one message per thread).
- Do not share an `ll_result` across threads while it is being freed; reading a result concurrently is safe if no thread frees it.

## 6.7 Example

```c
#include <liblanguage/liblanguage.h>
#include <stdio.h>

int main(void) {
    ll_engine *engine = NULL;
    if (ll_engine_new(&engine) != LL_OK) {
        fprintf(stderr, "engine: %s\n", ll_last_error());
        return 1;
    }
    int rc = ll_engine_load_language(engine, "es", NULL);
    if (rc != LL_OK) {
        fprintf(stderr, "load es: %s (%s)\n", ll_last_error(), ll_status_name(rc));
        ll_engine_free(engine);
        return 1;
    }

    ll_language_info li = LL_LANGUAGE_INFO_INIT;
    ll_engine_language_info(engine, 0, &li);
    printf("%s (%s): %zu rules\n", li.name, li.locale, li.rule_count);

    ll_check_options opts;
    ll_check_options_init(&opts);
    const char *rules[] = {"DIACRITICS_01"};
    opts.rules = rules;
    opts.rule_count = 1;

    ll_result *result = NULL;
    rc = ll_check(engine, "es", "El niño Capitulo 3.", &opts, &result);
    if (rc != LL_OK) {
        fprintf(stderr, "check: %s (%s)\n", ll_last_error(), ll_status_name(rc));
        ll_engine_free(engine);
        return 1;
    }

    for (size_t i = 0; i < ll_result_count(result); i++) {
        const ll_match *m = ll_result_get(result, i);
        printf("%s [%zu:%zu] line %zu col %zu: %s\n",
               m->rule_id, m->from, m->to, m->line, m->column, m->message);
        for (size_t s = 0; s < m->suggestion_count; s++)
            printf("  suggestion: %s\n", m->suggestions[s]);
    }

    ll_speller *speller = NULL;
    if (ll_engine_get_speller(engine, "es", &speller) == LL_OK) {
        int misspelled = 0;
        ll_speller_check(speller, "Capitulo", &misspelled);
        char **sugg = NULL;
        size_t nsugg = 0;
        if (ll_speller_suggest(speller, "Capitulo", 5, &sugg, &nsugg) == LL_OK) {
            for (size_t i = 0; i < nsugg; i++) printf("spell: %s\n", sugg[i]);
            ll_suggestions_free(sugg, nsugg);
        }
    }

    ll_result_free(result);
    ll_engine_free(engine);
    return 0;
}
```

Build with CMake using the `language` target, or with pkg-config:

```console
$ cc example.c $(pkg-config --cflags --libs liblanguage) -o example
```

## 6.8 Python bindings

`bindings/python/liblanguage.py` wraps this API with `ctypes`: `Engine` (with `load_speller()`, `is_installed()`, `has_speller()`, `languages()`, `available()`, `find_available()`, `add_data_path()`, `rules()`, `rule()`, `categories()`, `speller()`, `check()`, `check_sentence()`, `analyze()`, `load_rules_file()`, `unload_language()`, `diagnostics()`), `CheckOptions`, `Match` (including `category_name` and `rule_url`), `LanguageInfo`, `DictionaryInfo`, `RuleInfo`, `CategoryInfo`, `Speller` (including `set_user_dictionary()`/`user_words()`), `Analysis`/`AnalysisSentence`/`AnalysisToken`/`TokenReading`, `Diagnostic`, `supported_languages()`, `version()`, and `LanguageError` with `.status`. See [`bindings/python/README.md`](../bindings/python/README.md).
