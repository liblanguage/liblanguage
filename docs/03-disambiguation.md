# 3. Disambiguation and Tagging for Spanish

Java references: `SpanishHybridDisambiguator`, `GalicianHybridDisambiguator`, `MultiWordChunker`, `XmlRuleDisambiguator`, `DisambiguationPatternRuleReplacer`, `DisambiguationPatternRuleLoader`, `AbstractDisambiguator`, `Unifier`. Native implementation: `src/core/disambig.c` (and the shared matcher in `src/core/matcher.c`).

## 3.1 Stage order

`SpanishHybridDisambiguator.disambiguate`:

1. `chunkerGlobal`: `MultiWordChunker` over `/spelling_global.txt` (not present in the Spanish module; omitted).
2. `chunker`: `MultiWordChunker` over `/es/multiwords.txt` with `allowFirstCapitalized=true`, `allowAllUppercase=true`, `allowTitlecase=false`, `defaultTag=null`. Then `setRemovePreviousTags(true)` is enabled.
3. `disambiguator`: `XmlRuleDisambiguator` applying the rules of `disambiguation.xml` in document order.

The disambiguator also has its own `Unifier` built from the `<unification>` blocks in `disambiguation.xml`. **Do not use the `grammar.xml` unifier**: the equivalence regexes differ (e.g. in grammar `genero` includes `SP:DA*` and `P[P0].[MC].*` with a different formulation; in disambiguation the `numero` regex is `(N.{2}|[ADP].{3}|V.{4})[SN].*|_GN_.S`). Mixing them produces wrong `_GN_` tags.

Italian (`ItalianRuleDisambiguator`): `XmlRuleDisambiguator` over `disambiguation.xml` only (inline DOCTYPE entities; `<unify>` actions, no multiword chunker or global disambiguation).

Danish (`Danish`): `XmlRuleDisambiguator` over `disambiguation.xml` only (`filter` actions; no multiword chunker or global disambiguation).

Slovak: no `disambiguation.xml` (the engine's disambiguator is a no-op).

Spelling rules consume disambiguation flags (`ignore_spelling` from rules/chunkers), token POS tags (`ignoreTaggedWords` in Spanish), and token text/whitespace for URL/email, split/join and sentence-start handling. See `src/core/spelling.c` and `docs/05-c-library-multilingual.md`.

English (`EnglishHybridDisambiguator`): global `spelling_global.txt` chunker in ignore-only mode (`ignoreSpelling` without adding tags), then `MultiWordChunker` over `/en/multiwords.txt` (remove previous tags, ignore spelling), then `XmlRuleDisambiguator` over English `disambiguation.xml`, then `disambiguation-global.xml` rules. Before disambiguation, the English pipeline runs a native port of the OpenNLP 1.5 tokenizer/POS/chunker GIS MaxEnt models plus `EnglishChunkFilter`, producing the `B-/I-/E-/O-` chunk tags used by English grammar rules. English disambiguation filters are `NoDisambiguationEnglishPartialPosTagFilter` (and the shared `IsEnglishWordFilter`); `EnglishTagger` normalizes typographic apostrophes in tokens longer than one character and keeps the `typographic_apostrophe` flag. Disambiguation `add` replaces a trailing reading with no POS tag, matching `AnalyzedTokenReadings.addReading`.

Galician (`GalicianHybridDisambiguator`): `MultiWordChunker` over `/gl/multiwords.txt` with default flags (`allowFirstCapitalized=false`, `allowAllUppercase=false`, `allowTitlecase=false`, `removePreviousTags=false`) and then `XmlRuleDisambiguator` over `disambiguation.xml` (inline DOCTYPE entities; no global disambiguation or spelling chunker). Its one grammar filter, `org.languagetool.rules.gl.AdvancedSynthesizerFilter`, shares the implementation in `src/lang/es/spanish_filters.c`.

French (`XmlRuleDisambiguator`): global `spelling_global.txt` chunker in ignore-spelling-only mode, `MultiWordChunker` over `/fr/multiwords.txt` with first-capitalized auto-case and remove-previous-tags flags, then XML rules from `disambiguation.xml` and `disambiguation-global.xml` (imported from LanguageTool core for `_IS_URL`/email tags). French also loads the auxiliary English tagger and `IsEnglishWordFilter`. `disambiguation.xml` `<disambig action="filter">` supports a `<match .../>` postag filter on the marker token (stored as a postag regex filter).

## 3.2 Multiword chunker (`multiwords.txt`)

File format:

- Line `#separatorRegExp=[\t;]` defines the separator (default tab).
- Empty lines or lines starting with `#` are ignored; anything after `#` is stripped.
- Each entry: `form;tag` (or `form<TAB>tag`). The form may contain spaces (several words) and punctuation; the lemma assigned is the **original form** from the file. Examples: `folia cerebelosa;NCFS000`, `last but not least;LOC_ADV`, `Eugenia de Montijo;NPFSSP0`.

Loading into the chunker:

- Case variants: original; `ALLUPPER` if `allowAllUppercase` and the form is not camelCase (`iPad` is not); `uppercaseFirstChar` if `allowFirstCapitalized`; titlecase only if `allowTitlecase` (not in Spanish).
- Maps: `mFullSpace` (forms with spaces), `mFullNoSpace` (without spaces), and `mStart*` for maximum lengths by first token.

Application (walking sentence tokens; in LT this includes whitespace tokens):

- For each position `i`, build the key by concatenating tokens; insert a space in the key when the token has `WhitespaceBefore` (equivalent to `if (!anTokens[j].isWhitespace()) ... else keyBuilder.append(' ')` in LT). Try up to 20 tokens and keep the longest match (`finalLen`).
- If there is a match and `tag != "_NONE_"`:
  - **Single-token** match: if the tag is low priority (`NPCN000`) and the token already has a real reading, leave it untouched; otherwise replace its readings with a single `(token, tag, lemma=originalForm)`.
  - **Multi-token** match (`removePreviousTags=true`): the first token gets POS = `tag`; the following ones get `getNextPosTag(tag)`:
    - if `tag` starts with `NC`: `AQ0` + `tag[2:4]` + `0` (adjective agreement with the noun);
    - if it starts with `"N "` (French): `J ` + `tag[2:]` (not applicable to Spanish);
    - otherwise, the same `tag`.
  - The lemma of all tokens in the match is the original form from the file.
  - In LT, internal `<TAG>`/`</TAG>` readings are also marked and converted by `removePreviousTags` into the final POS; the practical result is the one described.
- `setIgnoreSpelling` is not enabled for Spanish on this chunker.

Examples of tags it produces: `LOC_ADV` (adverbial phrases), `LOC_PREP` (prepositional phrases), `LOC_CS`, `SP:DA` (contractions `al`/`del`), `_french_`, etc. Rules in `grammar.xml` and `disambiguation.xml` use these tags (`LOC_PREP`, `LOC_ADV`, etc.).

Note: liblanguage advances `i += best_len - 1` after applying a multiword match; LT does not do that explicitly, but in practice no differences appeared on the examples.

## 3.3 XML disambiguation rules

Structure:

```xml
<rules lang="es">
  <unification feature="numero">...</unification>
  <rulegroup id="..." name="...">
    <antipattern>...</antipattern>   <!-- applies to ALL child rules -->
    <rule>                           <!-- may have its own id/name -->
      <antipattern>...</antipattern>
      <pattern>...</pattern>
      <filter class="..." args="..."/>  <!-- 16 rules use IsEnglishWordFilter -->
      <disambig action="add|remove|filter|filterall|replace|unify|ignore_spelling|immunize|addchunk"
                postag="...">
        <wd pos="..." lemma="..."/>  <!-- 0..N -->
      </disambig>
      <example .../>
    </rule>
  </rulegroup>
  <rule id="..." name="...">...</rule>
</rules>
```

- Rules are applied **in document order**. For each rule, all matches are found on the current tokens and applied in order (modifications from one rule can affect later matches of the same rule).
- The pattern uses exactly the same engine as `grammar.xml` (tokens, regex, postag, exceptions, `<and>`, `<or>`, `skip`, `min`/`max`, `<unify>`, `<unify-ignore>`, `<marker>`, `<token><match no="N"/></token>` references).
- **Antipatterns**: rule-level and parent `<rulegroup>` antipatterns accumulate. A rule match is discarded if it overlaps any antipattern match (offset range comparison; LT compares the rule match range with the antipattern match range). Antipatterns are evaluated with the disambiguation unifier and without checking immunization.
- **Action range**: if the pattern has `<marker>`, actions operate on `[firstMarker, lastMarker]`; otherwise on `[firstMatch, lastMatch]`. In LT, `startPositionCorrection`/`endPositionCorrection` are derived from the marker; liblanguage uses the matcher's marker indices directly (sufficient for the data).
- **Filter**: the 16 rules with `<filter class="org.languagetool.rules.IsEnglishWordFilter" args="formPositions:... [postags:...]"/>` are applied by liblanguage. See 3.6.

### Actions

For all actions: if readings are replaced, keep the `SENT_END` reading if the token had it (`ll_token_set_readings`; the lemma of the new `SENT_END` reading is that of the new first reading) and preserve flags `immunized`/`ignore_spelling`/`chunk_tags`/`whitespace_before`.

#### `add`

- With `<wd>`: one `<wd>` is expected per token in the action range (positional: `range[0]` gets `wds[0]`, etc.). Adds to each token a reading `(token=token text, pos=wd.pos, lemma=wd.lemma if non-empty; otherwise the token text)`. Does not add exact duplicates `(pos, lemma)`.
- Without `<wd>` and with `postag`: adds a reading with that POS to the tokens in the range (rare).
- In LT, `add` can change the token text if `wd` carries a token; Spanish `<wd>` entries only carry `pos`/`lemma`.

#### `remove`

- With `<wd>`: for each `wd[i]`, remove from token `range[i]` the readings matching `AnalyzedToken.matches`: empty/null fields are **wildcards**. That is, if `wd.pos == ""` it does not filter by POS; if `wd.lemma == ""` it does not filter by lemma. Key example: `<wd lemma="pudrir"/>` (no POS) must remove the reading with lemma `pudrir` whatever its POS (comparing `rd.Pos == wd.Pos` with `wd.Pos == ""` never removes anything; this was a real bug).
  - If no readings remain after removal, leave one reading with no POS and no lemma (like `AnalyzedTokenReadings.removeReading`).
- Without `<wd>` and with `postag` (regex): acts **only on the first token of the range** (`fromPos`): removes readings whose non-empty POS matches the regex.

#### `filter`

- Only on the **first token of the range**.
- If the token has some reading with a non-empty POS matching `postag` (regex), keep **only** readings whose POS matches. If no reading matches, nothing is changed.
- Note: filtering removes non-matching readings, including `_GN_*` tags added earlier by other rules. That is why order and antipatterns matter.

#### `filterall`

- Walks every token in the action range. For each token, find the pattern `PatternToken` that matched it (mapping `tokenPositions` to a sentence token index; liblanguage builds the per-token pattern mapping with the first element mapping to that index).
- If that `PatternToken` has `Pos`, keep only readings of the token matching that POS (same semantics as `MatchState.filterReadings`). If none remain, leave the readings unchanged (in LT `filterReadings` returns the original token when the list is empty).
- Used in rules such as `HABER_PARTICIPO` to fix the POS of `haber`/participle.

#### `replace`

- With `<wd>`: for each `wd[i]`, replace **all** readings of token `range[i]` with a single `(token=token text, pos=wd.pos, lemma=wd.lemma if non-empty; otherwise the token text)`.
- Without `<wd>` and with `postag`: on the first token of the range: look for the lemma of a reading whose POS is exactly `postag` (exact comparison, not regex); otherwise the lemma of the first reading; otherwise the token text. Replace all readings with `(token, postag, lemma)`.
- Example: `CABEZAS` performs `replace` with `<wd lemma="cabeza" pos="NCFS000"/>`; its group antipattern prevents it from applying to "cabeza de familia".

#### `unify`

- This is the action of rules that carry `<unify>` in the pattern (e.g. `PN`, `DDN_u`, `DNA` rule 1, `DAN` rule 1).
- LT builds `unifiedTokens` with the `Unifier` and replaces the readings of each token in the unified block with the readings that participated in the consistent combination. `<unify-ignore>` tokens are neutral and are preserved.
- liblanguage implementation (passes all examples):
  1. For each `<unify>` block in the pattern, for each non-neutral token in the block, compute the feature tuples of readings matching the `PatternToken` (with the disambiguation unifier).
  2. Intersect the tuple sets across all tokens in the block.
  3. If the intersection is non-empty, in each token of the block keep **only** readings that match its `PatternToken` and realize some tuple from the intersection (readings not matching the `PatternToken` are also removed).
  4. If the intersection is empty, do nothing (in LT the match would not have passed `testUnification`).
- Important effect: in "su nueva novela…" it removes the verbal readings of `novela` (`novelar`) because they have no gender; in "La cena seria…" it removes the verbal readings of `seria` (`seriar`), leaving only `AQ0FS0`. Without this, antipatterns in `ESTA_TILDE[8]`/`SERIA[7]` block the rules.

#### `ignore_spelling`

- Sets `ignore_spelling` on the tokens in the range (so an optional spelling checker can ignore them).

#### `immunize`

- Sets `Immunized=true` on the tokens in the range. `grammar.xml` rules do not match immunized tokens (`PatternRuleMatcher.testAllReadings` returns false if the token is immunized); grammar antipatterns are implemented with the same idea.

#### `addchunk`

- Appends the tags of `<wd pos="..."/>` to `chunkTags` of the tokens in the range (positionally; does not replace readings). In Spanish it is used for verbal periphrases (`GV`, etc.) in 7 rules; the `chunk` attribute on `<token>` is rare (1 use in grammar).

### `add`/`replace` with `<wd>`: number of `<wd>` entries

LT checks that `len(newTokenReadings) == matchingTokensWithCorrection - startPositionCorrection + endPositionCorrection`, where corrections come from the marker and omitted optional tokens. In the Spanish data, when `<wd>` is present there is usually one per marker token. liblanguage iterates `min(len(wds), len(range))` without the strict check; if rules with `<wd>` and optionals are added later, replicate the adjustment or validate with the disambiguation test suite.

## 3.4 Internal tags produced by disambiguation

- `_GN_FS`, `_GN_FP`, `_GN_MS`, `_GN_MP`: mark tokens that are part of a noun phrase (Det+Nom, Det+Nom+Adj, Det+Adj+Nom, etc.). They are added with `add` (several `<wd pos="_GN_..."/>`) and used both by grammar rules (e.g. `UNO_DE_LAS`, `COMA_SUJETO_PREDICADO`) and by antipatterns/exceptions in other disambiguation rules (`<exception postag="_GN.*">`). **They are not dictionary tags**: they only exist if the disambiguation rules add them.
- `_possible_NP`: added to words that could be proper nouns; many grammar rules use it as an exception.
- `ignore_concordance`: added by `adj_ignore_concordance` to adjectives that already accompany a noun; prevents agreement rules from flagging them.
- `_english_ignore_`: added by the `IGNORE_ENGLISH_WORDS`/`IGNORE_ENGLISH_WORDS2` rules (with `IsEnglishWordFilter`) to English words; grammar rules use it as an exception. Implemented in liblanguage (see 3.6).
- `complement`, `complement_a`, `RG_before`, `_GV_`, `_reflexive`, `_PUNCT`, `_PUNCT_CONT`, `_QM_OPEN`, `_QM_CLOSE`, `SP:DA`, `LOC_*`, etc.: auxiliary tags used by rules and antipatterns. Some come from `multiwords.txt` and others from XML rules.
- `AO0CN0` for Roman numerals, etc.

If a grammar rule "does not match" and depends on a `_GN_*`/`_possible_NP`/`LOC_*` tag, the problem is almost always in disambiguation (or in the multiword chunker), not in the pattern.

## 3.5 Disambiguation unifier

Definitions at the top of `disambiguation.xml` (see the file; summary):

- `numero`:
  - `S`: `(N.{2}|[ADP].{3}|V.{4})[SN].*|_GN_.S`
  - `P`: `(N.{2}|[ADP].{3}|V.{4})[PN].*|_GN_.P`
- `genero`:
  - `M`: `(N.|[ADP].{2}|V.{5})[CMN].*|_GN_M.|SP:DA*|P[P0].[MC].*` (the exact regex is in the file)
  - `F`: `(N.|[ADP].{2}|V.{5})[CF].*|_GN_F.|SP:DA*|P[P0].[FC].*`
- `persona`: `primera`, `segunda`, `tercera` with regexes over pronouns/verbs.

Tags with gender `C` (common) match both `M` and `F`; tags with number `N` (invariable) may match `S` and `P` depending on the regex. That is why a reading can produce several tuples and the intersection across tokens decides.

## 3.6 `IsEnglishWordFilter`

16 disambiguation rules (rulegroups `IGNORE_ENGLISH_WORDS`, `IGNORE_ENGLISH_WORDS2` and others) use:

```xml
<filter class="org.languagetool.rules.IsEnglishWordFilter" args="formPositions:1,2 [postags:VB]"/>
<disambig action="add"><wd pos="_english_ignore_"/></disambig>
```

`IsEnglishWordFilter` (in `languagetool-core`, package `org.languagetool.rules`) loads the English language (`en-US`) and its tagger; it accepts the match if the forms indicated in `formPositions` are tagged in English (and, if `postags` is given, if their English POS matches the regex).

liblanguage implements this with an auxiliary English tagger loaded by the Spanish pack (`data/es/english.dict`, `english.info`, `english_added*.txt`, `english_removed*.txt`) and `IsEnglishWordFilter` in `src/lang/es/spanish_filters.c`. `_english_ignore_` is treated as a non-real POS for `UNKNOWN` matching so abbreviation rules still match English-tagged words (e.g. `Mr`). The `mail-archive.com` case is handled together with `disambiguation-global.xml` (`_IS_URL`). All 16 rules are active.

## 3.7 Disambiguation pitfalls and findings

1. **Whitespace tokens**: if they leak in as tokens, disambiguation rules add absurd readings (`AO0CN0`, `ignore_concordance`, `complement`) to spaces and punctuation, contaminating everything.
2. **Group antipatterns**: `<antipattern>` children of `<rulegroup>` must be accumulated onto every child rule. This was the cause of most remaining false positives (CABEZAS, Det_Noun, la_cosas, not_adj_but_verb, etc.).
3. **Exceptions in `<and>`**: see doc 02; essential for `_GN_*`.
4. **`remove` with `<wd>`**: empty fields are wildcards (do not compare `"" == ""` against the real POS).
5. **`filter` and `filterall` only act on the first token / mapped tokens**, not blindly on the whole range.
6. **`unify` must filter non-matching readings** and must not keep readings that do not match the `PatternToken` (real bug: we kept verbal readings).
7. **Preserve `SENT_END`** when replacing readings (real bug with `PARIS[1]`).
8. **Do not share the unifier** between grammar and disambiguation.
9. **`IsEnglishWordFilter`**: needs the auxiliary English tagger and `_english_ignore_` must be treated as a non-real POS for `UNKNOWN` matching.
10. **`unify` action**: liblanguage intersects feature tuples per block; a fuller `Unifier.java` port can be added if a corner case needs finer combinations of readings.
11. **Multiword chunker**: the lemma of readings is the original form from the file, and tokens after the first of a multiword with tag `NC*` get `AQ0xx0` (not the same tag).
12. **Multiword chunker and case**: original, ALLUPPER and first-letter-capitalized variants; no titlecase in Spanish.
13. **French global disambiguation**: `disambiguation-global.xml` is required for `_IS_URL` (e.g. `google.com` is tagged as URL rather than a noun/verb confusion); loading `disambiguation.xml` alone produces false positives in `CONF_N_V`.
