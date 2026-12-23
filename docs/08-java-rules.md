# LanguageTool Java rules: inventory and implementation

LanguageTool implements some rules as Java classes rather than `grammar.xml`
patterns (spellers, punctuation/whitespace rules, repetition/coherence rules,
compound/simple-replace rules, and a few language-specific rules). This
document tracks those rules and how they are implemented natively in
**liblanguage**.

The snapshot below was obtained from LanguageTool 6.8 by enumerating
`JLanguageTool.getAllRules()` for each base language and classifying rules as:

- **Java (real)**: hand-written `Rule` subclasses (not `AbstractPatternRule`).
- **Pattern**: XML rules loaded from `grammar.xml`, `style.xml` or variant
  grammar/style XML files (not counted here).
- **Transformed (`REP_*`)**: XML rules with `min_prev_matches` transformed at
  runtime by `RepeatedPatternRuleTransformer` into Java rule objects
  (`REPEATED_PATTERN_RULE_TRANSFORMER` in class names). These come from
  `style.xml` and are listed separately because they are not independent Java
  rule implementations.

Rule counts include only base language codes (`en-US` for English); English
variant codes (`en-GB`, `en-AU`, `en-CA`, `en-NZ`, `en-ZA`) have the same Java
rules with variant-specific speller IDs (`MORFOLOGIK_RULE_EN_XX`) and are
covered by the same generic implementations plus the speller.

## Summary (snapshot 2026-12-21)

| Language | Java rules | Active | Off | Implemented | Missing | Missing active | Transformed `REP_*` |
|---|---:|---:|---:|---:|---:|---:|---:|
| `es` Spanish | 17 | 15 | 2 | 17 | 0 | 0 | 13 |
| `gl` Galician | 20 | 15 | 5 | 20 | 0 | 0 | 0 |
| `it` Italian | 8 | 8 | 0 | 8 | 0 | 0 | 0 |
| `da` Danish | 6 | 6 | 0 | 6 | 0 | 0 | 0 |
| `sk` Slovak | 8 | 8 | 0 | 8 | 0 | 0 | 0 |
| `en-US` English | 39 | 25 | 14 | 39 | 0 | 0 | 2 |
| `ro` Romanian | 10 | 10 | 0 | 10 | 0 | 0 | 0 |
| **Total** | **108** | **87** | **21** | **108** | **0** | **0** | **15** |

Unique Java rule IDs across the base languages: **68**; implemented **68**,
missing **0**.

French (`fr`) is tracked separately because it was added after the seven
languages above: LanguageTool 6.8 gives it **14** real Java rules (5 generic
punctuation/whitespace rules, the `FR_SPELLING_RULE` speller, `UNPAIRED_BRACKETS`,
both readability rules, the three data-driven French rules and the two
`FRENCH_WHITESPACE` rules). All 14 are implemented natively; they are not part
of the 108 count, which covers only es/gl/it/da/sk/en/ro.

Asturian (`ast`), Breton (`br`), Portuguese (`pt`), German (`de`) and Catalan (`ca`)
are also outside the 108 count. Their rules come from `getRelevantRules()` in LanguageTool 6.8 and are all implemented:

- `ast`, **6** rules: `COMMA_PARENTHESIS_WHITESPACE`, `DOUBLE_PUNCTUATION`,
  `UNPAIRED_BRACKETS`, `MORFOLOGIK_RULE_AST`, `UPPERCASE_SENTENCE_START`,
  `WHITESPACE_RULE`.
- `br`, **7** rules: `COMMA_PARENTHESIS_WHITESPACE`, `DOUBLE_PUNCTUATION`,
  `MORFOLOGIK_RULE_BR_FR`, `UPPERCASE_SENTENCE_START`, `WHITESPACE_RULE`,
  `SENTENCE_WHITESPACE`, `BR_TOPO`. `BretonCompoundRule` (`BR_COMPOUNDS`) exists
  in the LanguageTool sources but is never registered, so it is not implemented.
- `pt`, **34** rules, inherited by every variant:
  - generic: `COMMA_PARENTHESIS_WHITESPACE`, `DOUBLE_PUNCTUATION`,
    `UPPERCASE_SENTENCE_START`, `WHITESPACE_RULE`, `SENTENCE_WHITESPACE`,
    `PUNCTUATION_PARAGRAPH_END`, `UNPAIRED_BRACKETS`, `TOO_LONG_SENTENCE`;
    off by default — `TOO_LONG_PARAGRAPH`, `WHITESPACE_PARAGRAPH`,
    `WHITESPACE_PARAGRAPH_BEGIN`, `EMPTY_LINE`, `PARAGRAPH_REPEAT_BEGINNING_RULE`;
  - Portuguese: `MORFOLOGIK_RULE_PT`, `PORTUGUESE_WORD_REPEAT_RULE`,
    `PORTUGUESE_WORD_REPEAT_BEGINNING_RULE`, `PT_SIMPLE_REPLACE_ORTHOGRAPHY`,
    `PT_SIMPLE_REPLACE`, `PT_BARBARISMS_REPLACE`, `PT_CLICHE_REPLACE`,
    `PT_REDUNDANCY_REPLACE`, `PT_WORDINESS_REPLACE`, `PT_WIKIPEDIA_COMMON_ERRORS`,
    `PT_ENGLISH_CONTRACTION_ORTHOGRAPHY`, `PT_COMPOUNDS_POST_REFORM`,
    `PT_COLOUR_HYPHENATION`, `PORTUGUESE_WRONG_WORD_IN_CONTEXT`,
    `PT_WORD_COHERENCY`, `UNIDADES_METRICAS`; off by default —
    `PT_DIACRITICS_REPLACE`, `ACCENTUATION_CHECK_PT`, `FILLER_WORDS_PT`,
    `READABILITY_RULE_SIMPLE_PT`, `READABILITY_RULE_DIFFICULT_PT`.
- `pt-PT` adds `PT_POSAO_DASH_RULE`, `PT_AGREEMENT_REPLACE`,
  `PT_PT_SIMPLE_REPLACE`, `PT_ARCHAISMS_REPLACE` and its own word lists for five
  of the rules above (same ids); `pt-BR` adds the same with `PT_BR_SIMPLE_REPLACE`
  and without `PT_AGREEMENT_REPLACE`. `pt-AO` and `pt-MZ` add
  `PT_COMPOUNDS_PRE_REFORM` and `PT_PREAO_DASH_RULE`. LanguageTool registers
  `PT_COMPOUNDS_POST_REFORM` twice for `pt-PT`/`pt-BR`; here it exists once.
- `de`, **53** rules, inherited by every variant:
  - generic: `COMMA_PARENTHESIS_WHITESPACE`, `UNPAIRED_BRACKETS`,
    `UPPERCASE_SENTENCE_START`, `WHITESPACE_RULE`, `PUNCTUATION_PARAGRAPH_END`;
    off by default — `WHITESPACE_PARAGRAPH`, `WHITESPACE_PARAGRAPH_BEGIN`,
    `EMPTY_LINE`, `TOO_LONG_PARAGRAPH`;
  - German: `DE_UNPAIRED_QUOTES`, `DE_SENTENCE_WHITESPACE`, `DE_DOUBLE_PUNCTUATION`,
    `DE_SIMPLE_REPLACE`, `OLD_SPELLING_RULE`, `GERMAN_WORD_REPEAT_RULE`,
    `GERMAN_WORD_REPEAT_BEGINNING_RULE`, `GERMAN_WRONG_WORD_IN_CONTEXT`,
    `DE_AGREEMENT`, `DE_AGREEMENT2`, `DE_CASE`, `DE_DASH`, `DE_VERBAGREEMENT`,
    `DE_SUBJECT_VERB_AGREEMENT`, `DE_WORD_COHERENCY`, `DE_WIEDER_VS_WIDER`,
    `DE_COMPOUND_COHERENCY`, `TOO_LONG_SENTENCE_DE`, `DE_DU_UPPER_LOWER`,
    `EINHEITEN_METRISCH`, `COMMA_IN_FRONT_RELATIVE_CLAUSE`,
    `COMMA_BEHIND_RELATIVE_CLAUSE`, `COMPOUND_INFINITIV_RULE`, `DE_REPEATEDWORDS`,
    `GERMAN_SPELLER_RULE`; off by default — `MISSING_VERB`, `DE_SIMILAR_NAMES`,
    `STYLE_REPEATED_WORD_RULE_DE`, `FILLER_WORDS_DE`, `PASSIVE_SENTENCE_DE`,
    `SENTENCE_WITH_MODAL_VERB_DE`, `SENTENCE_WITH_MAN_DE`,
    `SENTENCE_BEGINNING_WITH_CONJUNCTION_DE`, `NON_SIGNIFICANT_VERB_DE`,
    `UNNECESSARY_PHRASES_DE`, `GERMAN_PARAGRAPH_REPEAT_BEGINNING_RULE`,
    `REDUNDANT_MODAL_VERB`, `READABILITY_RULE_SIMPLE_DE`,
    `READABILITY_RULE_DIFFICULT_DE`, `STYLE_REPEATED_SHORT_SENTENCES`,
    `STYLE_REPEATED_SENTENCE_BEGINNING`, `TOO_OFTEN_USED_VERB_DE`,
    `TOO_OFTEN_USED_NOUN_DE`, `TOO_OFTEN_USED_ADJECTIVE_DE`.
- `de-DE` and `de-AT` add `DE_COMPOUNDS`, `de-CH` adds `DE_CH_COMPOUNDS`; the
  speller of `de-AT`/`de-CH` is `AUSTRIAN_`/`SWISS_GERMAN_SPELLER_RULE`.
- `ca`, **29** rules, inherited by every variant:
  - generic: `COMMA_PARENTHESIS_WHITESPACE`, `DOUBLE_PUNCTUATION`,
    `UNPAIRED_BRACKETS`, `UPPERCASE_SENTENCE_START`, `WHITESPACE_RULE`,
    `TOO_LONG_SENTENCE` (picky), `PUNCTUATION_PARAGRAPH_END` (picky);
  - Catalan: `MORFOLOGIK_RULE_CA_ES`, `CATALAN_WORD_REPEAT_RULE`,
    `CATALAN_WORD_REPEAT_BEGINNING_RULE` (picky), `CATALAN_WRONG_WORD_IN_CONTEXT`,
    `CA_SIMPLE_REPLACE_VERBS`, `CA_SIMPLE_REPLACE_BALEARIC` (off in `ca-ES-balear`),
    `CA_SIMPLE_REPLACE_SIMPLE`, `CA_SIMPLE_REPLACE_MULTIWORDS`,
    `CA_SIMPLE_REPLACE_DIACRITICS_IEC`, `CA_SIMPLE_REPLACE_ANGLICISM`,
    `CA_SIMPLE_REPLACE_DNV`, `CA_SIMPLE_REPLACE_DNV_COLLOQUIAL`,
    `CA_SIMPLE_REPLACE_DNV_SECONDARY`, `NOMS_OPERACIONS`,
    `PRONOMS_FEBLES_DUPLICATS`, `CA_CHECKCASE`, `CA_COMPOUNDS`,
    `CA_WORD_COHERENCY`, `IGNORE_PROPER_NOUNS` (never reported: it removes other
    matches on proper nouns); off by default — `CA_UNPAIRED_QUESTION`,
    `CA_UNPAIRED_EXCLAMATION`, `ADVERBIS_MENT`.
- `ca-ES-valencia` adds `CA_WORD_COHERENCY_VALENCIA`.
- Not implemented, because they need a LanguageTool server: `CA_REMOTE_RULE`,
  `CA_SPLIT_LONG_SENTENCE`.
- Not implemented, because they need n-gram data: `PortugueseConfusionProbabilityRule`,
  `GermanConfusionProbabilityRule`, `UpperCaseNgramRule`, `ProhibitedCompoundRule`.

## Implemented natively in C

### Generic rules (`src/core/native_rules.c`)

Registered automatically for every language by `ll_generic_native_rules_init`
(with localized messages and metadata from LanguageTool 6.8):

| Rule ID | Languages | Notes |
|---|---|---|
| `COMMA_PARENTHESIS_WHITESPACE` | es, gl, it, da, sk, en, ro, fr, ast, br, pt, de, ca | `CommaWhitespaceRule` |
| `DOUBLE_PUNCTUATION` | es, gl, it, da, sk, en, ro, fr, ast, br, pt, de (`DE_` prefix), ca | `DoublePunctuationRule` |
| `WHITESPACE_RULE` | es, gl, it, da, sk, en, ro, fr, ast, br, pt, de, ca | `MultipleWhitespaceRule` |
| `UPPERCASE_SENTENCE_START` | es, gl, it, da, sk, en, ro, fr, ast, br, pt, de, ca | `UppercaseSentenceStartRule` |
| `SENTENCE_WHITESPACE` | gl, en variants, fr, br, pt, de (`DE_` prefix) | `SentenceWhitespaceRule` |
| `PUNCTUATION_PARAGRAPH_END` | gl, en variants, pt, de, ca | `PunctuationMarkAtParagraphEnd` (picky) |

### Additional native rule implementations

| File | Rules |
|---|---|
| `src/core/native_rules_extra.c` | `UNPAIRED_BRACKETS` (gl/it/da/sk/ro/fr/ast), `ES_UNPAIRED_BRACKETS`, `EN_UNPAIRED_BRACKETS`, `EN_UNPAIRED_QUOTES`, `SPANISH_WORD_REPEAT_RULE`, `ITALIAN_WORD_REPEAT_RULE`, `ENGLISH_WORD_REPEAT_RULE`, `WORD_REPEAT_RULE` (sk/ro), `SPANISH_WORD_REPEAT_BEGINNING_RULE`, `ENGLISH_WORD_REPEAT_BEGINNING_RULE`, `ROMANIAN_WORD_REPEAT_BEGINNING_RULE`, `ES_QUESTION_MARK`, `WHITESPACE_PUNCTUATION` (it), `TOO_LONG_SENTENCE` (es/gl/en/fr), `TOO_LONG_PARAGRAPH`, `WHITESPACE_PARAGRAPH`, `WHITESPACE_PARAGRAPH_BEGIN`, `EMPTY_LINE`, `PARAGRAPH_REPEAT_BEGINNING_RULE`, `PUNCTUATION_PARAGRAPH_END2` (en) |
| `src/core/native_replace.c` | `ES_SIMPLE_REPLACE_SIMPLE`, `FR_SIMPLE_REPLACE_SIMPLE`, `ES_SIMPLE_REPLACE_VERBS`, `ES_WIKIPEDIA_COMMON_ERRORS`, `GL_SIMPLE_REPLACE`, `GL_CAST_WORDS`, `GL_REDUNDANCY_REPLACE`, `GL_WORDINESS_REPLACE`, `GL_BARBARISM_REPLACE`, `GL_WIKIPEDIA_COMMON_ERRORS`, `RO_SIMPLE_REPLACE`, `EN_SIMPLE_REPLACE`, `PROFANITY`, `EN_DIACRITICS_REPLACE_ORTHOGRAPHY`, `EN_PLAIN_ENGLISH_REPLACE`, `EN_REDUNDANCY_REPLACE`, `EN_CONTRACTION_SPELLING`, `EN_US_SIMPLE_REPLACE`, `EN_GB_SIMPLE_REPLACE`, `EN_NZ_SIMPLE_REPLACE` |
| `src/core/native_compound.c` | `ES_COMPOUNDS`, `EN_COMPOUNDS`, `SK_COMPOUNDS`, `RO_COMPOUND`, `FR_COMPOUNDS` |
| `src/core/native_misc.c` | `EN_SPECIFIC_CASE`, `SPANISH_WRONG_WORD_IN_CONTEXT`, `ENGLISH_WRONG_WORD_IN_CONTEXT`, `EN_DASH_RULE`, `EN_CONSISTENT_APOS` |
| `src/core/native_repeated.c` | `ES_REPEATEDWORDS`, `EN_REPEATEDWORDS`, `FR_REPEATEDWORDS` (synonyms data, synthesis, language-specific anti-patterns and postag adjustment) |
| `src/lang/fr/french_native.c` | `FRENCH_WHITESPACE`, `FRENCH_WHITESPACE_STRICT` (`QuestionWhitespaceRule`/`QuestionWhitespaceStrictRule`, including their anti-patterns and thin/non-breaking space suggestions) |
| `src/lang/es/spanish_agreement.c` | `SUJETO_VERBO_CONCORDANCIA`: not a port, a rule of our own (number agreement with relative clauses, coordinated subjects, adverbs, subjects that are not at the start, and `ser` when what follows has the number of the subject) |
| `src/lang/br/breton_native.c` | `BR_TOPO` (`TopoReplaceRule`, French place names from `topo.txt`) |
| `src/lang/pt/portuguese_native.c` | `ACCENTUATION_CHECK_PT` (`PortugueseAccentuationCheckRule`), `PT_WORD_COHERENCY` |
| `src/core/native_coherency.c` | shared `WordCoherencyRule` for `EN_WORD_COHERENCY` and `PT_WORD_COHERENCY` |
| `init_portuguese()` in `src/core/native_{rules_extra,replace,compound,misc,style,units}.c` | the other Portuguese rules listed above |
| `src/lang/de/german_{native,agreement,case,verb,comma,style}.c` | German-specific rules |
| `init_german()` and `COMP_DE*` paths in `src/core/native_*.c` | the other German rules listed above |
| `src/lang/ca/catalan_native.c` | Catalan-specific rules |
| `init_catalan()` and `COMP_CA` paths in `src/core/native_*.c` | the other Catalan rules listed above |
| `src/core/native_style.c` | `READABILITY_RULE_DIFFICULT`, `READABILITY_RULE_SIMPLE`, `TOO_OFTEN_USED_VERB_EN`, `TOO_OFTEN_USED_NOUN_EN`, `TOO_OFTEN_USED_ADJECTIVE_EN` |
| `src/core/native_units.c` | `METRIC_UNITS_EN_US`, `METRIC_UNITS_EN_IMPERIAL` (unit families, naturalness sorting, number parsing/formatting, converted-in-text checks and anti-patterns) |

### Spellers

| Rule ID | Language | Implementation |
|---|---|---|
| `MORFOLOGIK_RULE_ES` | es | synthetic speller rule (`src/core/spelling.c` + `src/lang/es/spanish_spelling.c`, Morfologik dictionary + plain lists) |
| `MORFOLOGIK_RULE_EN_US` / `_EN_GB` / `_EN_AU` / `_EN_CA` / `_EN_NZ` / `_EN_ZA` | en variants | synthetic speller rule (`src/core/spelling.c` + `src/lang/en/english_spelling.c`, variant dictionaries/lists/messages) |
| `MORFOLOGIK_RULE_IT_IT` | it | synthetic speller rule (`src/core/spelling.c` + `src/lang/it/italian.c` hooks) |
| `MORFOLOGIK_RULE_SK_SK` | sk | synthetic speller rule (`src/core/spelling.c` + `src/lang/sk/slovak.c` hooks) |
| `MORFOLOGIK_RULE_RO_RO` | ro | synthetic speller rule (`src/core/spelling.c` + `src/lang/ro/romanian.c` hooks) |
| `FR_SPELLING_RULE` | fr | synthetic speller rule (`src/core/spelling.c` + `src/lang/fr/french_spelling.c` hooks, French Morfologik dictionary + plain lists) |
| `MORFOLOGIK_RULE_PT` / `_PT_PT` / `_PT_BR` / `_PT_AO` / `_PT_MZ` | pt variants | synthetic speller rule (`src/core/spelling.c` + `src/lang/pt/portuguese_spelling.c` hooks); words of the other dialect are reported with the id suffix `_DIALECT` |
| `HUNSPELL_RULE` | gl, da | `src/core/hunspell.c`: optional `libhunspell` backend loaded dynamically with `dlopen` (`LIBLANGUAGE_HUNSPELL_LIBRARY` overrides the library path); implements `HunspellRule` tokenization/masking, ignore/prohibit lists, split/join handling and suggestions. If libhunspell is not installed the rule reports no errors and there is no public speller. |

Hunspell suggestion lists depend on the installed libhunspell version (and
LanguageTool's bundled libhunspell behaves statefully/nondeterministically for
some words), so gl/da matches are expected to agree with LanguageTool while
suggestion lists may differ slightly.

### Language-specific rules and remaining notes

| Rule ID | Language | Notes |
|---|---|---|
| `EN_A_VS_AN` | en variants | `src/lang/en/english_native.c` (`AvsAnRule`) |
| `EN_WORD_COHERENCY` | en variants | `src/lang/en/english_native.c` (`WordCoherencyRule`, text-level, `data/en/coherency.txt`) |
| `FRENCH_WHITESPACE` / `FRENCH_WHITESPACE_STRICT` | fr | `src/lang/fr/french_native.c` (`QuestionWhitespaceRule`; strict variant is picky and off by default) |

All Java (real) rules from the 6.8 inventory are now implemented for the
seven base languages, and all 14 French Java rules are implemented too. The counts
below include the four generic rules (`COMMA_PARENTHESIS_WHITESPACE`,
`DOUBLE_PUNCTUATION`, `WHITESPACE_RULE`, `UPPERCASE_SENTENCE_START`, plus
Galician/English `SENTENCE_WHITESPACE` and `PUNCTUATION_PARAGRAPH_END`) and the
speller shown in the tables above. Language-specific rules:

- **Spanish (`es`, 17)** (4 generic + `MORFOLOGIK_RULE_ES` + 12): active — `ES_UNPAIRED_BRACKETS`, `ES_QUESTION_MARK`,
  `SPANISH_WORD_REPEAT_RULE`, `SPANISH_WRONG_WORD_IN_CONTEXT`,
  `TOO_LONG_SENTENCE`, `ES_SIMPLE_REPLACE_SIMPLE`, `ES_SIMPLE_REPLACE_VERBS`,
  `SPANISH_WORD_REPEAT_BEGINNING_RULE`, `ES_COMPOUNDS`, `ES_REPEATEDWORDS`;
  off by default — `ES_WIKIPEDIA_COMMON_ERRORS`, `TOO_LONG_PARAGRAPH`.
- **Galician (`gl`, 20)**: active — `UNPAIRED_BRACKETS`, `HUNSPELL_RULE`,
  `TOO_LONG_SENTENCE`, `GL_SIMPLE_REPLACE`, `GL_CAST_WORDS`,
  `GL_REDUNDANCY_REPLACE`, `GL_WORDINESS_REPLACE`, `GL_BARBARISM_REPLACE`,
  `GL_WIKIPEDIA_COMMON_ERRORS`; off by default — `TOO_LONG_PARAGRAPH`,
  `WHITESPACE_PARAGRAPH`, `WHITESPACE_PARAGRAPH_BEGIN`, `EMPTY_LINE`,
  `PARAGRAPH_REPEAT_BEGINNING_RULE`.
- **Italian (`it`, 8)**: `WHITESPACE_PUNCTUATION`, `UNPAIRED_BRACKETS`,
  `MORFOLOGIK_RULE_IT_IT`, `ITALIAN_WORD_REPEAT_RULE`.
- **Danish (`da`, 6)**: `UNPAIRED_BRACKETS`, `HUNSPELL_RULE`.
- **Slovak (`sk`, 8)**: `UNPAIRED_BRACKETS`, `WORD_REPEAT_RULE`, `SK_COMPOUNDS`,
  `MORFOLOGIK_RULE_SK_SK`.
- **English (`en-US`, 39)**: active — `TOO_LONG_SENTENCE`, `EN_SPECIFIC_CASE`,
  `EN_UNPAIRED_BRACKETS`, `EN_UNPAIRED_QUOTES`, `ENGLISH_WORD_REPEAT_RULE`,
  `ENGLISH_WORD_REPEAT_BEGINNING_RULE`, `EN_COMPOUNDS`,
  `EN_CONTRACTION_SPELLING`, `ENGLISH_WRONG_WORD_IN_CONTEXT`, `EN_DASH_RULE`,
  `EN_DIACRITICS_REPLACE_ORTHOGRAPHY`, `EN_SIMPLE_REPLACE`, `PROFANITY`,
  `EN_REPEATEDWORDS`, `EN_US_SIMPLE_REPLACE`, `METRIC_UNITS_EN_US`; off by
  default — `WHITESPACE_PARAGRAPH`, `WHITESPACE_PARAGRAPH_BEGIN`, `EMPTY_LINE`,
  `TOO_LONG_PARAGRAPH`, `PARAGRAPH_REPEAT_BEGINNING_RULE`,
  `PUNCTUATION_PARAGRAPH_END2`, `EN_CONSISTENT_APOS`,
  `EN_PLAIN_ENGLISH_REPLACE`, `EN_REDUNDANCY_REPLACE`,
  `READABILITY_RULE_DIFFICULT`, `READABILITY_RULE_SIMPLE`,
  `TOO_OFTEN_USED_VERB_EN`, `TOO_OFTEN_USED_NOUN_EN`,
  `TOO_OFTEN_USED_ADJECTIVE_EN`. Variants additionally use
  `EN_GB_SIMPLE_REPLACE` (en-GB), `EN_NZ_SIMPLE_REPLACE` (en-NZ) and
  `METRIC_UNITS_EN_IMPERIAL` (en-GB/AU/CA/NZ).
- **Romanian (`ro`, 10)**: `UNPAIRED_BRACKETS`, `WORD_REPEAT_RULE`,
  `ROMANIAN_WORD_REPEAT_BEGINNING_RULE`, `RO_SIMPLE_REPLACE`, `RO_COMPOUND`.
- **French (`fr`, 14, tracked separately)**: active — the 5 generic rules,
  `FR_SPELLING_RULE`, `UNPAIRED_BRACKETS`, `TOO_LONG_SENTENCE`,
  `FR_SIMPLE_REPLACE_SIMPLE`, `FR_COMPOUNDS`, `FR_REPEATEDWORDS`,
  `FRENCH_WHITESPACE`; off by default — `TOO_LONG_PARAGRAPH`,
  `FRENCH_WHITESPACE_STRICT` (both picky).

Transformed `REP_*` style rules are not independent Java classes and are not
part of the 108 Java-rule count above. The main `style.xml` files for Spanish
(31 rules, including 13 `REP_*`), English (535 rules, including 2 `REP_*`) and
French (1673 rules) are imported as `data/es/style.xml`, `data/en/style.xml`
and `data/fr/style.xml` (plus `style.pack` in packs/bundles), and the engine
implements `RepeatedPatternRuleTransformer` (`min_prev_matches`/`distance_tokens`)
at runtime. All 15 transformed rules
are supported; English variant style XML (`data/en/en-US/style.xml`,
`data/en/en-GB/style.xml`) is also imported and passes conformance.

## Notes

- **Generic rules with wide coverage**: `UNPAIRED_BRACKETS` (gl, it, da, sk,
  ro) and `WORD_REPEAT_RULE` (sk, ro) are shared by several languages, with
  language-specific bracket/quote configuration.
- **Spellers**: all eight languages have spelling rules — Morfologik for
  Spanish, English variants, Italian, Slovak, Romanian and French
  (`FR_SPELLING_RULE`); Hunspell for Galician and Danish through the optional
  dynamic libhunspell backend. The French pack has 14 Java rules
  (`FR_SPELLING_RULE` plus the 13 native rules listed above), implemented in
  `src/core/native_*.c` and `src/lang/fr/french_native.c`.
- **Overlap/priority filtering**: `SameRuleGroupFilter`, `CleanOverlappingFilter` and `Language.getRulePriority` (including the 6.8 Spanish/Galician/English priority maps, British overrides, picky penalty and XML `prio` inheritance) are implemented. `LanguageDependentRuleMatchFilter` is implemented for English (`English.filterRuleMatches`: apostrophe/`n't` suggestion space prefix, deduplication, `EN_SIMPLE_REPLACE*GRAMME*` locale-violation type). The Spanish override only adjusts `AI_ES_GGEC*` remote/AI matches, which are not present in the imported data.
- **Picky rules**: LanguageTool CLI only activates rules tagged `picky` with
  `--level PICKY`; liblanguage mirrors this: `picky` tags on rules,
  rulegroups and categories are parsed from XML and stored in packs (version 2),
  `ll_rule_info.picky` exposes them, and rules are skipped by default unless
  `ll_check_options.include_picky` (Python `CheckOptions(include_picky=True)`,
  CLI `--picky`/`--level PICKY`) is set. Native `PUNCTUATION_PARAGRAPH_END` is
  marked picky.
- **Style rules**: `style.xml` is loaded after `grammar.xml` (and before
  variant extras), matching LanguageTool's rule-file order. `picky` and
  `default="off"`/`temp_off` flags are inherited as for grammar rules;
  `min_prev_matches` rules are grouped by base rule id and evaluated as
  text-level repeated rules with the default 60-token window per previous
  match unless `distance_tokens` is set.
- **LanguageTool 6.8 updates**: no new or removed real Java rules were added for
  the eight supported languages (the inventory remains 108 + 14 French). The 6.8
  behavior changes were ported in the existing native implementations:
  `CleanOverlappingFilter` punctuation-only tie-breaking via the
  `correct all errors at once` rule set; `CommaWhitespaceRule` immunization and
  case-insensitive domain names; `UppercaseSentenceStartRule` `heylogin`
  exception; `PunctuationMarkAtParagraphEnd` long-URL exemption;
  `WrongWordInContextRule` case-insensitive replacement with `preserveCase`;
  `AbstractCompoundRule`/`CompoundRuleData` `hasDigitPatterns` gating;
  `PostponedAdjectiveConcordanceFilter` (fr) empty-suggestion suppression;
  `EnglishWordRepeatRule` `Bora Bora` exception; `AbstractEnglishSpellerRule`
  new 6.8 curated/only suggestions (`defenate`, `admittably`, `European`,
  `forseeable`, `uninspirational`, etc.); and Galician 6.8 localized
  `TOO_LONG_SENTENCE`/repetition messages. `AvsAnRule` 6.8 prefix rules were
  already present in the English synthesizer port. The new core filters
  `CheckPostagsInSuggestionFilter` and `NewLineMatchFilter` are not referenced
  by the eight supported language XML files and are not needed yet.
- **Method**: enumerate `getAllRules()` from LanguageTool 6.8, exclude
  `AbstractPatternRule`, separate `RepeatedPatternRuleTransformer` inner rules,
  and compare IDs with `ll_engine_find_rule`/`ll_engine_rule_info` for each
  loaded language.
