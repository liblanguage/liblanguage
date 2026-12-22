# 2. The `grammar.xml` Rule Engine

Main Java references: `PatternRuleLoader`, `PatternRuleHandler`, `XMLRuleHandler`, `PatternRule`, `PatternToken`, `PatternRuleMatcher`, `AbstractPatternRulePerformer`, `PatternTokenMatcher`, `MatchState`, `Match`, `Unifier`, `CaseConversionHelper`, `StringMatcher`, `RuleMatch`, `RuleWithMaxFilter`. Native implementation: `src/core/xml.c`, `src/core/grammar.c`, `src/core/pattern.c`, `src/core/matcher.c`, `src/core/regex.c`, `src/core/suggestions.c`.

## 2.1 XML loading

`grammar.xml` (and `disambiguation.xml`) contain a `<!DOCTYPE rules [ <!ENTITY % entities SYSTEM "entities.ent"> %entities; ]>` and `&name;` references to entities. To parse without a DTD:

1. Read `entities.ent` with regex `<!ENTITY\s+([A-Za-z_][\w.]*)\s+"(.*?)"\s*>`.
2. Decode numeric references (`&#x...;`, `&#...;`) and basic XML entities (`&lt; &gt; &quot; &apos; &amp;`) inside the value.
3. Drop everything before `<rules` and iteratively replace `&name;` with its value (leaving basic/numeric references for the XML parser).
4. Parse with a small DOM (elements, attributes, ordered mixed text/element content). Mixed content is required for `<message>`, `<short>`, `<suggestion>` and `<example>` with `<marker>`.

Structure of `<rules lang="es">`:

- `<unification feature="...">` with `<equivalence type="..."><token postag=.../></equivalence>` children: unifier definitions for the rules in that file. **The definitions in `grammar.xml` and `disambiguation.xml` are different** (do not share the unifier between them!).
- `<phrases>` with `<phrase id="...">`: reusable pattern fragments; they may contain `<token>` directly or `<includephrases><phraseref idref="..."/></includephrases>` (alternatives). Spanish has 6 phrases (`_GN_SINGULAR01/02`, `_GN_PLURAL01/02`, `_GN_SINGULAR`, `_GN_PLURAL`).
- `<category id name type default>` with `<rule>` and `<rulegroup>` children.

### Rule identity, inheritance and variants

- A standalone rule has optional `id`, `name`, `type`, `default`. A `<rulegroup id name type default>` contains `<rule>` elements (often without id/name, inherited from the group) and may have group-level `<antipattern>`, `<url>`, `<short>`.
- **Numbering**: `subId` starts at 1 and increments for each `<rule>` inside the group. `fullId` = `id + "[" + subId + "]"` inside a group; otherwise `id`. `grammar.xml` has 1619 `<rule>` elements (including those inside groups); 1328 have no own `id` because they inherit it.
- **Inheritance**: `id`/`name` from the group if missing; `default="off"` from rule > group > category (if a rule does not specify it and the category is `default="off"`, it is off; `default="on"` on a rule turns it on); `type` from rule > group > category > `"grammar"`; `short`/`url` from rule or group.
- Spanish categories: 22; only `DIACRITICS_EXPERIMENTAL` is `default="off"` at category level (6 rules); in total 53 rules are disabled by default counting rules/groups with `default="off"`.
- **`<or>` expansion**: an `<or>` inside a pattern/antipattern/marker expands into N rules (one per alternative; in Spanish it only contains `<token>`). They share id/subId; for results they are combined.
- **`<phraseref>` expansion**: replaced by the phrase alternatives (each alternative may be a token sequence). In the 7 Spanish rules using `_GN_SINGULAR`/`_GN_PLURAL`, each alternative is a single token, so the number of pattern tokens equals the number of XML elements.
- **`min="n" > 1`**: `XMLRuleHandler.finalizeTokens` creates `repetitions = max(1, minOccurrence)` required copies of the token (each with `copiesAhead = repetitions - i - 1`), sets `minOccurrence = 1`, and keeps `maxOccurrence`. `min="0"` leaves a single optional copy (`MinOcc=0`). `max` defaults to 1; `max="-1"` is treated as infinite in `skipMaxTokens`.
- **`<regexp>`**: a single-regex rule (e.g. `DOBLE_ESPACIO` in Spanish, 15 rules in Galician). Supported in `src/core/grammar.c` and `src/core/suggestions.c`, including `<match regexp_match/regexp_replace>` suggestions.

## 2.2 `PatternToken` model

Fields that may appear on `<token>` (and `<exception>`):

- Text: direct text content of the element (excluding the text of child `<exception>`/`<match>`), trimmed.
- `regexp="yes"` → regex; `inflected="yes"` → text is compared against the reading's **lemma** if present (otherwise the token); `case_sensitive="yes"` → case-sensitive (case-insensitive by default). The `case_sensitive` attribute on `<pattern>`/`<antipattern>` is the default for its tokens.
- `postag`, `postag_regexp="yes"`, `negate_pos="yes"`: POS condition. Without `postag`, any POS matches. `UNKNOWN` is special (see 2.3).
- `negate="yes"`: negates the **text** condition (without text the formula changes; see 2.3).
- `skip="n"`: allow skipping up to `n` tokens before this token; `skip="-1"` means "to the end of the sentence" (the matcher turns it into `prevSkipNext = len(tokens) - (nextPos + 1)`). `skip` can be negative other than -1; in `matchFrom` any `prevSkipNext < 0` becomes the rest of the sentence.
- `min`, `max`: repetitions (see 2.1).
- `spacebefore="yes|no|ignore"`: require whitespace before the token (`WhitespaceBefore`) or its absence. `ignore` or absent = no restriction.
- `chunk` (and `chunk_re`): compare against the token's `chunkTags` (rare; 1 use in Spanish). Supported in liblanguage.
- Children `<exception>` and `<match no="N"/>` (reference to another token, see 2.7).
- `<and>` is not a child of `<token>`: it is a sibling wrapper element (see 2.4).

### `<exception>`

Attributes: text, `regexp`, `inflected`, `case_sensitive`, `postag`, `postag_regexp`, `negate_pos`, `negate`, `scope="next|previous"`, `spacebefore`. Parsed as a `PatternToken` without nested exceptions.

Semantics (important):

- Current-scope exception (no `scope`): if **any reading** of the token matches the exception, the whole token is rejected for that pattern element (even if another reading matched).
- `scope="next"`: checked against skipped tokens when the previous pattern token has `skip > 0` (`prevSkipNext > 0`); additionally, if `prevSkipNext == 0`, checked against the **first reading of the next token** (an LT workaround for `next` exceptions without `skip`). If it matches, the match attempt fails.
- `scope="previous"`: checked against any reading of the previous sentence token.
- Exceptions on `<and>` condition tokens are also checked against **all readings** of the token (`isAndExceptionGroupMatched`). This is essential: e.g. `_GN_FS` added by the disambiguator prevents later rules with `<exception postag="_GN.*">` from firing.
- `spacebefore` on an exception: rare; liblanguage applies it using the token's `whitespace_before`.

## 2.3 Matching one reading (`PatternToken.isMatched`)

For a reading `r` of a token with `wsBefore` and flag `tokNoRealPos` (see below):

```
posNeg = (Pos != nil && Pos.Negation)
if there is text:
    textOK = textMatched(r) XOR Negation
    posOK  = posMatched(r) XOR posNeg
    return textOK && posOK
else:
    return !Negation && (posMatched(r) XOR posNeg)
```

- `textMatched`: `test = (Inflected && r.Lemma != "") ? r.Lemma : r.Token`. If regex, it is compiled with Java `Matcher.matches()` semantics (whole string), not substring search. Otherwise exact comparison or `EqualFold` depending on `CaseSensitive`.
- `\p{Lu}` or `\p{Ll}` in the regex force `case_sensitive=true` (Java 15 compatibility; if `(?i` is also present in the same pattern, LT throws an error).
- `RequireNonEmpty`: the only lookahead used in the data is `(?=.)M{0,4}...` (Roman numerals). liblanguage detects `(?=.)` and marks the token so it does not match the empty `SENT_START` pseudo-token (the string must be non-empty).
- `posMatched`:
  - If `Pos == nil` or `Tag == ""` → true.
  - `UNKNOWN`: the regex/tag is matched against the string `"UNKNOWN"`; if it matches, `posUnknown=true`. Then, if the **token** has no real POS at all, any reading matches `UNKNOWN`. "No real POS" = no reading with a non-empty `Pos` other than `SENT_END`/`PARA_END` (a replica of `AnalyzedTokenReadings.setNoRealPOStag`). If the token does have a real POS, `UNKNOWN` only matches untagged readings if the pattern is not pure `UNKNOWN`… in practice: pure `UNKNOWN` only matches untagged readings of tokens without a real POS; a regex matching `"UNKNOWN"` (e.g. `UNKNOWN|_english_ignore_`) also matches untagged readings of tokens without a real POS.
  - POS regex: anchored to the whole string. Otherwise exact equality.
- `spacebefore`: if set, compared against the token's `WhitespaceBefore` before anything else.

## 2.4 `<and>` and `<or>` groups

- `<and>` wraps several `<token>` elements that apply to **the same position** of the pattern. The first token is the base; the others are stored as the base's `AndGroup`.
  - The token matches if some reading matches the base and, for each condition in the group, some reading (possibly a different one) matches the condition.
  - Exceptions of each condition are checked separately against all readings (see 2.2).
  - For unification, the participating reading is the one that matches the base (`matcher.isMatched`); it does not need to match the conditions.
- `<or>` expands into separate rules (see 2.1).

## 2.5 Matching algorithm (`AbstractPatternRulePerformer.matchFrom`)

liblanguage implements this loop in `src/core/matcher.c`. Concepts:

- Try a match from each `start` in `[0, limit)`, with `limit = max(0, len(tokens) - patternSize + 1) + minOccurCorrection`, where `minOccurCorrection` = number of pattern tokens with `MinOcc == 0`. If the first pattern token is a non-negated `SENT_START`, `limit = 1` (it can only start at sentence start).
- `tokens` is the whitespace-free array, with `tokens[0]` = `SENT_START` pseudo-token (text `""`, reading `SENT_START`).
- `tokenPositions[k]` (for each pattern token) stores `skipShift + 1` (how many sentence tokens that element advances, including skips), or `0` if an optional token was not consumed. `matchingTokens` also counts omitted optionals; at the end it must equal `patternSize`.
- Variables: `skipShiftTotal`, `firstMatchToken`, `lastMatchToken`, `firstMarker`, `lastMarker`, `prevSkipNext`, `minOccurSkip`, `prevMatcher`, `prevMatched`.

Sketch per element `k`:

```
nextPos = start + k + skipShiftTotal - minOccurSkip
if prevSkipNext + nextPos >= len(tokens) || prevSkipNext < 0:
    prevSkipNext = len(tokens) - (nextPos + 1)
maxTok = min(nextPos + prevSkipNext, len(tokens) - (patternSize - k) + minOccurCorrection)
for m in nextPos..maxTok:
    matched = testAllReadings(k, m, prevMatcher, prevSkipNext)
    if MinOcc[k] == 0:
        # check whether a later element (k2 > k) matches at m already;
        # if the next required element matches, skip this token
        # (minOccurSkip++, tokenPositions[...] = 0) and continue.
    if matched:
        skipForMax = skipMaxTokens(k, m, ...)   # consume up to MaxOcc repetitions of the same token
        lastMatchToken = m + skipForMax
        tokenPositions[...] = (lastMatchToken - nextPos) + 1
        prevSkipNext = Skip[k]
        skipShiftTotal += skipShift
        firstMatchToken = ... ; update firstMarker/lastMarker if InsideMarker
        break
if no match: fail
```

- `skipMaxTokens`: while the same `PatternToken` keeps matching at `m+1, m+2, …` up to `MaxOcc` (or infinite if `MaxOcc == -1`), advance; respects `CopiesAhead` (reserves copies for tokens with `min > 1`).
- `testAllReadings` walks the readings of token `m`; if any reading matches the element, `anyMatched = true`. Details:
  - If `prevSkipNext > 0` and the previous element has a `scope=next` exception matching the current reading, or if `prevSkipNext == 0` and the current element has a `next` exception matching the first reading of the next token, set `prevMatched = true` and return `false` (`prevMatched` persists for the following `m` values of the same element).
  - Short-circuit: if no reading leads to a match and (`prevElement == nil` or the previous element has no current/next exceptions): if the element has no POS and is not `inflected`, return false; if `inflected` and all lemmas of the token are equal, false; if it has a non-negated POS and the token is untagged, false.
  - Accumulate `<and>` conditions per reading.
  - If `anyMatched`, check current-scope exceptions (all readings) and `previous` (previous token), and exceptions of `<and>` conditions.
  - `chunk` if defined.
- **Markers**: `InsideMarker` is assigned to tokens parsed inside `<marker>` (including those in `<unify>`/`<and>`/`<or>`/`<phraseref>` inside it). `firstMarker` is the first sentence token matching a marked element (excluding the preceding skip), `lastMarker` the last. If there is no marker, both stay `-1` and `firstMatch`/`lastMatch` are used.
- Uniqueness: `PatternRuleMatcher` applies `RuleWithMaxFilter`: it sorts matches of the same rule by `fromPos` and removes those **contained** in an earlier match of the same rule (same id/subId). It does not remove partial overlaps. liblanguage implements this in `filter_contained_matches` (`src/core/suggestions.c`).
- **Antipatterns**: in `PatternRule`, if the rule has antipatterns, LT builds an "immunized" sentence by applying the antipatterns as disambiguation rules with action `immunize`; then `PatternRuleMatcher` rejects a match if any tested token is immunized. Practical equivalence:
  - Antipatterns can come from the rule and from the parent `<rulegroup>` (they accumulate).
  - They are evaluated with the same matcher but **without** checking prior immunization (they are disambiguator-like rules).
  - If the antipattern has a `<marker>`, it immunizes the marker range; otherwise its whole match.
  - A rule match is blocked if its token (or character) range overlaps the immunized range of any antipattern. liblanguage compares `[start,end)` offset intervals.
- **Unification (`<unify>` / `<unify-ignore>`)**:
  - `<unify>` defines a block with `features` (`<feature id="genero"/>`, `numero`, `persona`; `<unify>` may carry `negate="yes"`). Tokens inside the block (except those in `<unify-ignore>`) belong to it.
  - The file's definitions (`<unification feature=...><equivalence type=...><token postag=.../>`) state which POS realizes each type of each feature.
  - Real LT semantics (`Unifier`): test readings matching the element; each reading yields a set of types per feature; consistent combinations across tokens are searched; `unify-ignore` elements are neutral; with `negate` the block must **not** unify.
  - liblanguage implementation: for each token in the block, compute the tuples of types (Cartesian product of features) of readings matching the element; intersect the tuple sets across all tokens in the block. Normal block: intersection must be non-empty. Negated block: it must be empty. Neutral tokens do not participate. This passes all current examples; a corner case needing finer combinations of different readings per token could be handled by porting `Unifier.java` in full.
- **References `<token><match no="N"/></token>`**: `N` is an offset from `firstMatchToken` (not a 1-based pattern index): `refPos = firstMatchToken + N`. At the start of each element `k` with a reference, a copy of the token is compiled against `tokens[refPos]`:
  - If the `<match>` has no `postag`: the token text becomes the literal text of the referenced token (no regex).
  - If it has `postag`: forms are synthesized from the referenced token's readings (same as `<match>` in suggestions, see 2.8) and used as text alternatives (joined with `|` as a regex if there are several).
  - `setpos="yes"` (rare) sets the target POS instead of the text.
  - If it cannot be resolved, the match from that `start` fails.

## 2.6 `SENT_START`, `SENT_END`, `UNKNOWN` and whitespace

- `SENT_START`: pseudo-token at the start of `tokens` (empty text). Patterns starting with `<token postag="SENT_START"/>` can only match from `start=0`. Text regexes must not match the empty token unless the pattern asks for it; hence `RequireNonEmpty` for `(?=.)`.
- `SENT_END`: reading added to the last non-whitespace token of the sentence (which may be the final period or the last word if there is no punctuation). Any disambiguation action that replaces readings must re-add `SENT_END` if present (liblanguage does this in `ll_token_set_readings`). Without it, antipatterns/rules using `SENT_END` fail (e.g. `PARIS[1]`).
- `UNKNOWN`: see 2.3; it is a token-level flag, not simply "reading without POS".
- `spacebefore`: `WhitespaceBefore` is computed from the gap between tokens (the first real token of a sentence has `false` because it is preceded by `SENT_START`).

## 2.7 Patterns and `grammar.xml`: useful numbers

In the analyzed Spanish `grammar.xml`:

- 1619 `<rule>`, 277 `<rulegroup>`, 22 categories, 6 phrases, 3 unifications, 1 `<regexp>` rule.
- `<token>` attributes: `postag` (2886), `postag_regexp` (2376), `min` (897), `max` (429), `regexp` (3035), `case_sensitive` (148), `inflected` (671), `skip` (485), `spacebefore` (256), `chunk` (1), `negate` (1), `negate_pos` (1).
- `<exception>`: `postag` 808, `postag_regexp` 655, `scope` 206, `regexp` 371, `inflected` 85, `case_sensitive` 42, `negate_pos` 35.
- `<match>`: 892 total; 835 inside `<suggestion>`, 32 inside `<token>`, 25 inside `<message>`.
- `<match>` attributes: `case_conversion` (preserve 225, alllower 70, startupper 27, firstupper 3, allupper 2), `include_skipped` (all 11, following 1), `postag`/`postag_replace` in hundreds of suggestions.
- Filters (`<filter class=... args=...>`): 176 rules; see table in 2.10.

## 2.8 Messages, suggestions and `<match>`

### Template construction

- `<message>` may contain text, inline `<suggestion>…</suggestion>` and `<match .../>` (25 cases). Text is trimmed only at the outer edges of the message (not inside suggestions: leading/trailing space in `<suggestion>` is significant, e.g. suggestions `" va"` or `", preguntó "`).
- Rule-level `<suggestion>` elements are appended after those inline in the message. Suggestion order: message suggestions first (in order), then rule-level ones (in order).
- `short` is another template (rendered the same way, without suggestions).
- Each `<match>` has:
  - `no`: pattern element number. In practice it is a 1-based index into `pat.TokenPositions` (sentence tokens, including `SENT_START` if in the pattern). **If `no` is greater than the number of pattern tokens** (e.g. `no="4"` in a 3-token pattern, very common in rules with `\3`/`\4`), LT maps it to the **last token of the match**: `repTokenPos = sum of all positions; idx = firstMatch + repTokenPos - 1`. liblanguage does the same. If the referenced token is optional and was not consumed (`positions[j] == 0`), the result is an empty string (with space cleanup).
  - `regexp_match` + `regexp_replace`: applies `Matcher.replaceAll` (search/replace, not anchored) to the token text. `regexp_replace` may be empty. Java replacement syntax: `$N` (the longest digit prefix that is a valid group; e.g. `$11S.` with 1 group = group 1 + `"1S."`), `\$` literal, `\\` literal. liblanguage expands `$N` using the longest digit prefix that is a valid group number and handles unmatched groups in patterns with capture groups.
  - `case_conversion`: `none`, `preserve` (if the original token starts uppercase: all-uppercase if the original is all-uppercase, otherwise uppercase first letter), `startlower`, `startupper`, `allupper`, `firstupper` (lowercase all, then uppercase first), `alllower`.
  - `postag`, `postag_regexp`, `postag_replace`: synthesis. See below.
  - `include_skipped="all|following"`: adds tokens skipped between this element and the next pattern element. `all`: keeps the formatted token and appends the skipped tokens (with a space if `WhitespaceBefore`). `following`: drops the formatted token and leaves only the skipped tokens (the first one without a leading space). The next element is the one for `positions[j+1]`; the skipped tokens are indices `idx+1 .. nextMatchedIdx-1` (excluding the next matched token).
  - `suppress_misspelled="yes"` (on `<match>`, `<suggestion>` or `<message>`): see 2.9.
- Text content inside `<match>…</match>` (e.g. `<match no="1" postag="(V.*)" postag_replace="$1">afrontar</match>`): **static lemma**. In LT, `Match.setLemmaString` sets `staticLemma=true` and **forces `postagRegexp=true`** even if the attribute is absent. Synthesis uses that lemma and the tags of the matched token.

### Evaluating `<match>` without `postag`

1. Base text = referenced token; if `regexp_match`, `replaceAll`.
2. Forms = `[base]`.
3. If `include_skipped`, append/replace as above.
4. Apply `case_conversion` with sample = original token text.

### Evaluating `<match postag=...>` (synthesis)

**Non-static** case (no text inside `<match>`):

- If `postag_regexp` is false: for each reading `r` of the token with a non-empty lemma, exact `Synthesize(r.Lemma, postag)`.
- If `postag_regexp` is true:
  1. `matched` = tags of the token readings matching `postag` (in reading order, without reordering).
  2. `target`:
     - if `matched` is non-empty and there is **no** `postag_replace`: `target = matched[last]` (a single exact tag);
     - if `matched` is non-empty and there is `postag_replace`: `target = join(replaceAll(postag, tag, replace) for each tag in matched, "|")` (an alternation regex, e.g. `VMIP1P0|VSM02P0`);
     - if `matched` is empty and there is `postag_replace`: `target = replaceAll(postag, postag, replace)` (replacement applied to the regex itself; rare);
     - if `matched` is empty and there is no `postag_replace`: `target = postag` (the original regex).
  3. For each reading `r` with a lemma: synthesize with `SynthesizeRegexp(r.Lemma, regex(target))`, i.e. iterate all tags in `es-ES_tags.txt` matching `target` and do an exact lookup `lemma|tag`. Union all forms into a sorted set.
- If no form is obtained: LT uses `"(" + token + ")"` (and if `suppress_misspelled` is active, that form is considered wrong and suppressed).
- Apply `case_conversion` with sample = original token.

**Static** case (`ref.Lemma != ""`):

- Without `postag`: the form is the static lemma (with `case_conversion` using the original token as sample).
- With `postag` (always treated as regexp): `matched` = tags of the token readings matching `postag` (reading order). `target = postag` if `matched` is empty; otherwise `target = matched[last]` and, if `postag_replace`, `target = replaceAll(postag, target, replace)` (only applied if `matched` is non-empty). Synthesize from the static lemma with regex `target`.

Notes:

- `SynthesizeRegexp` must iterate the valid tag list (`es-ES_tags.txt`) and do an exact lookup; the resulting forms are sorted (LT uses `TreeSet<String>`).
- Forms with `postag_replace` joined by `|` explain why a suggestion can include forms from several lemmas/readings (e.g. `Sé` → `sabemos` and `sed` but not `somos` because the synthesis dictionary has no `ser|VMIP1P0`).

### `\N` references in text

- In any message/suggestion text, `\N` (digits) is replaced by the text of element `N` (1-based): `idx = N-1`; if `idx < len(positions)` and `positions[idx] != 0`, token at `firstMatch + sum(positions[0..idx]) - 1`; if `idx >= len(positions)`, the last token of the match (same rule as `<match no>`); if the optional was not consumed, empty string and clean up the extra space (liblanguage mimics `concatWithoutExtraSpace`: if there is a space on the left and a space/punctuation/end on the right, remove the left space).
- For `<token><match no="N"/></token>` inside a pattern, `N` is **not** 1-based but an offset from `firstMatchToken` (see 2.5).

### Final suggestion case adjustment

In `RuleMatch` (constructor):

- Suggestions are extracted from the message and `suggestionsOutMsg` with a `LinkedHashSet` → **deduplicated** preserving order.
- `firstMatchTokenObj` for case adjustment is the first token of the **marker** (if there is no marker, the first token of the match). `inputTokens` = tokens from there to `lastMatchToken` (end of the whole match, not just the marker).
- `isAllUppercase` = all tokens of `inputTokens` uppercase (and at least one letter), and (the first token without `'` has length > 1 or there is more than one token), and `matchPreservesCase`.
- `startsWithUppercase` = first character of the first token is uppercase and `matchPreservesCase`. If that token is `SENT_START`, use the next one.
- `matchPreservesCase` is false if the first suggestion starts with a `<match>` or a `\N` reference **and** some `<match>` in that suggestion has `case_conversion` (not empty/none). In that case the case is not adjusted again (the suggestion controls it).
- If `isAllUppercase`: suggestion to uppercase unless it is a single-word `mixedCase`; and unless it already equals the uppercase error text.
- Otherwise, if `startsWithUppercase`: uppercase the first letter.
- **Offsets**: `from = start` of the first marker token, `to = end` of the last marker token (if no marker, of the match). If any suggestion starts with `,` and there is a token before the marker, `from` is extended to the end of the previous token (to include the space before the comma). If `from >= to`, no match is created.

## 2.9 `suppress_misspelled`

- If `<message suppress_misspelled="yes">`, LT prepends `<pleasespellme/>` to the message and marks all suggestions as suppressible.
- If `<suggestion suppress_misspelled="yes">`, only that suggestion.
- If `<match suppress_misspelled="yes">`, only that match.
- Check: for each form produced by a suppressible `<match>`, the **whole form as a single token** is passed to the language tagger; if it has no lemma and no POS (unknown), it is replaced by `<mistake/>`. A suggestion containing `<mistake/>` is removed.
  - Consequence: forms with spaces or parentheses such as `"alguna (coche)"` or `"remayor"` are considered unknown and suppressed; valid synthesized forms such as `"alguna"`, `"autorregulación"`, `"desechos"` are kept.
- If the message has `suppress_misspelled` and **all** suggestions were suppressed (no `<suggestion>` tag remains in the message or in `suggestionsOutMsg`), **no `RuleMatch` is created**. This is essential for rules like `NO_SEPARADO[5]` ("re mayor" → unknown "remayor" → no match) or `R_RR[1]` ("Autorízase" → unknown "autorrízase" → no match).
- liblanguage uses the pack tagger (`ll_tagger_tag_word`) and considers a form known if some reading has a non-empty POS or lemma.

## 2.10 Java filters (`<filter class=... args=...>`)

Rules with a filter are executed by liblanguage with the filter applied (all Spanish and Galician filters are implemented). `--filtered` includes rules with unsupported filters as identity for debugging. Counts in Spanish:

| Class | Rules | What it does (summary) |
|---|---:|---|
| `org.languagetool.rules.es.ConfusionCheckFilter` | 57 | Filters/checks confusions using `form:`/`postag:`/`gendernumberFrom:`; often with `{suggestion}`. |
| `org.languagetool.rules.es.FindSuggestionsFilter` | 41 | Finds alternative suggestions (`wordFrom`, `desiredPostag`, `suppressMatch`). |
| `org.languagetool.rules.es.SpanishSuppressMisspelledSuggestionsFilter` | 21 | Suppresses misspelled suggestions (`suppressMatch:true`). |
| `org.languagetool.rules.spelling.multitoken.MultitokenSpellerFilter` | 17 | Suggestions for compound/multitoken words (`keepSpaces`, `requireRegexp`). |
| `org.languagetool.rules.AddCommasFilter` | 13 | Adds commas to suggestions. |
| `org.languagetool.rules.es.AdvancedSynthesizerFilter` | 10 | Advanced synthesis with `lemmaFrom`, `lemmaSelect`, `postagFrom`, `postagSelect`, `postagReplace`. |
| `org.languagetool.rules.AdaptSuggestionsFilter` | 4 | Adapts suggestions (case/agreement). |
| `org.languagetool.rules.patterns.ApostropheTypeFilter` | 4 | Checks apostrophe type (`wordFrom`, `hasTypographicalApostrophe`). |
| `org.languagetool.rules.es.DateCheckFilter` | 4 | Validates dates. |
| `org.languagetool.rules.es.PostponedAdjectiveConcordanceFilter` | 3 | Postponed adjective agreement. |
| `org.languagetool.rules.es.SpanishNumberInWordFilter` | 1 | Numbers written out in words. |
| `org.languagetool.rules.es.NewYearDateFilter` | 1 | New Year date checks. |

The Java classes live in `languagetool-core` (generic filters) and `languagetool-language-modules/es` (language-specific ones). liblanguage implements the Spanish filters in `src/lang/es/spanish_filters.c`; generic filter dispatch is in `src/core/filters.c` and language packs provide `filter_is_supported`/`apply_filter` callbacks. Auxiliary data such as `confusion_pairs.txt` is loaded by the Spanish pack.

`IsEnglishWordFilter` (16 **disambiguation** rules, not grammar rules) is described in doc 03.

## 2.11 Regex: Java compatibility layer on PCRE2

liblanguage uses PCRE2 with `PCRE2_UTF | PCRE2_UCP`. `src/core/regex.c` normalizes Java syntax and semantics:

- Inline flags: `(?i)`, `(?-i)`, `(?iu)` (`u` = Java `UNICODE_CASE`, covered by PCRE2 UTF + case-insensitive), `(?i:...)` (rare). Java `(?U)` (`UNICODE_CHARACTER_CLASS`) is tracked by the normalizer and switches `\w`/`\d`/`\s`/`\b` to Unicode inside its scope (it must never be passed to PCRE2, where `U` means ungreedy).
- Unicode properties `\p{L}`, `\p{Lu}`, `\p{Ll}`, `\p{P}`, etc. are always Unicode. Java character classes `\w`, `\d`, `\s` (and negated forms) default to **ASCII** as in Java without `UNICODE_CHARACTER_CLASS`; the normalizer expands them to explicit ASCII classes (including inside character classes), while PCRE2 is compiled with UTF+UCP for `\p{...}` and case folding. Word boundaries `\b`/`\B` are left Unicode by default for rule patterns (needed by French examples such as `XXieme` and `BANC_BAN`), and SRX compiles with `LL_REGEX_ASCII_BOUNDARY` to expand them to Java's default ASCII boundaries.
- Java `\uXXXX` escapes are converted to PCRE2 `\x{XXXX}`; escaped pairs are preserved.
- Java permits quantifiers applied to quantified atoms (e.g. `*{1,}` in Galician `UNITS_OF_MEASURE_SPACING[1]`); these are collapsed during normalization.
- Java allows escaping non-ASCII punctuation (`\—`); the backslash is dropped for PCRE2.
- **Anchoring**: Java `Matcher.matches()` requires the whole string. Full-match patterns are wrapped in `\A(?:...)\z`; `<regexp>` rules and `regexp_match`/`regexp_replace` use find/replace semantics (unanchored).
- **Case-insensitive + `\p{Lu}`**: LT forces case sensitivity if the regex contains `\p{Lu}`/`\p{Ll}`; liblanguage sets `case_sensitive` for such tokens.
- Replacements: Java `$N` (longest digit prefix that is a valid group number), `${name}`, escapes and literal `$`; unmatched groups expand to empty when the pattern has that capture group. `<regexp>` rule `<match>` uses `replaceFirst` semantics.
- Java character-class intersection (`[\p{L}&&[^aeiuo]]`, used by English `INCORRECT_POSSESSIVE_FORM_AFTER_A_NUMBER`) is translated to a lookahead + class because PCRE2 has no `&&` operator.
- Lookaround and backreferences are supported by PCRE2; the only lookahead in `grammar.xml` is `(?=.)` (handled as a non-empty requirement), and the tokenizer email regex uses a lookbehind `(?<!:)`.
- **Fast full-match matcher**: `src/core/regex.c` bypasses PCRE2 for simple ASCII full-match patterns: literal alternations, fixed literal/`.`/character-class sequences, leading/trailing `.*`, and (since the 2026 performance pass) top-level alternations mixing fixed and prefix/suffix `.*` branches (e.g. `V.*|N.*`, `VB.*|MD`) plus simple optional atoms/groups expanded at compile time (`VBP?`, `NNP?S`, `NN(:UN?)?`). Non-ASCII subjects or unsupported constructs (lookaround, nested alternation, lazy/quantified groups, escapes) fall back to PCRE2/JIT, so semantics stay identical.
- **Large literal alternations**: patterns that are pure `|`-separated literal words (case-sensitive or Unicode case-insensitive) are compiled into a compact hash-set matcher when they exceed the PCRE2 compiled-code limit (French verb lists up to ~59 KB); this also covers escaped leading class characters such as `[...]`, which Java treats as a literal dot class but PCRE2 would parse as POSIX collation syntax.

## 2.12 Pitfalls and findings (checklist)

Pitfalls to preserve when modifying the engine:

1. **Whitespace tokens**: LT's tokenizer produces them, but the matcher works with `getTokensWithoutWhitespace()`. Leaving spaces as tokens breaks disambiguation and pattern rules massively.
2. **Unanchored regex**: substring search is not Java `Matcher.matches()`. Anchor text and POS regexes (except `regexp_match`/`replace`).
3. **`UNKNOWN` per reading**: evaluate it with the token-wide "no real POS" flag, not with `reading.Pos == ""`.
4. **`<and>` exceptions**: check them against all readings of the token; without this, disambiguation rules like `Nom_AdjNotAgrees` or `VerbAdjective` overwrite readings and matches are lost.
5. **`<rulegroup>` antipatterns in disambiguation**: they accumulate onto every child rule; forgetting them makes rules like `CABEZAS`, `Det_Noun`, `la_cosas`, `not_adj_but_verb` fire and change readings.
6. **Grammar antipatterns and immunization**: when evaluating antipatterns do not check `Immunized`; checking it prevents antipatterns like the one in `MAYUSCULAS_INICIO_FRASE` from blocking.
7. **`SENT_END` is lost when replacing readings**: re-add it (with the lemma of the new first reading) as the copy constructor of `AnalyzedTokenReadings` does.
8. **`suppress_misspelled` on `<message>`**: if all suggestions are suppressed, the match does not exist. Returning empty suggestions is not enough.
9. **Out-of-range `<match no>`**: it maps to the last token of the match, not to an empty string; this affects many suggestions with `\3`/`no="3"` in 2-token patterns.
10. **Static lemma**: `<match ...>lemma</match>` activates `postagRegexp` automatically.
11. **`postag_replace` with several readings**: the target is the `|`-joined union of replaced tags, not just the last one; and without `postag_replace` the target is the last matching tag (not the original regex).
12. **`$N` replacements**: `$11S.` means group 1 + `"1S."` if there is only one group; `$1á` must not be interpreted as a group name; unmatched groups in existing capture groups expand to empty.
13. **`include_skipped="following"`**: drops the formatted token and leaves only the skipped tokens; the skipped-token loop excludes the next matched token.
14. **Non-overlapping decimal point**: in `31.4.1989` only the first dot is protected.
15. **`RuleWithMaxFilter`**: remove contained matches of the same rule (e.g. from optional leading tokens).
16. **Suggestion case**: `matchPreservesCase` and the `LinkedHashSet` (deduplication) matter to match the examples.
17. **Significant spaces in suggestions**: do not trim text inside `<suggestion>` (`" va"`, `", preguntó "`).
18. **`SENT_END` and marker lines**: the marker may start after optional tokens; case adjustment uses the first marker token, but `inputTokens` extends to `lastMatchToken` (end of the whole match).
19. **Order of disambiguation actions and `SENT_END`**: see doc 03.
20. **`UNKNOWN` in `R_RR[1]`**: "Autorízase" only stops triggering the rule when the suggestion "autorrízase" is suppressed by `suppress_misspelled` and the match is discarded.
21. **Antipattern immunization**: grammar antipatterns immunize the tokens they match, then matching runs on the immunized tokens; a rule may still match by skipping over immunized tokens with `skip`/optional elements. Blocking by whole-range overlap is too strict (English `WH_PHRASE_AGREEMENT`, `CAN_I_VBD`, `BE_PART_AGREEMENT_2`).
22. **`raw_pos="yes"`**: rules with this pattern attribute (English `LOOK_SLIKE`, `CONTRACTION_CASE`) match against the token snapshot taken after chunking and before disambiguation; keep `ll_sentence.pre_tokens` and pass it via `ll_rule_match_sentence_ex`.
23. **Token references**: `<token><match no="N"/></token>` substitutes the referenced token text into the token template (including literal text around the reference), applies `regexp_match`/`regexp_replace` and `case_conversion`, and resolves references inside `<and>` groups. Needed by English `PHRASE_REPETITION` and `TYPO_OR_OF` antipatterns.
24. **Shared `prevMatched`**: `test_all_readings` carries the `scope="next"` exception state across the whole candidate loop of one pattern token (including optional next-element probes and `skipMaxTokens`); resetting it per candidate changes English `BE_PART_AGREEMENT_2[2]`.
25. **Entity comments**: `<!ENTITY>` declarations inside `<!-- ... -->` must be ignored; LanguageTool English data keeps an older commented `abbreviated_negated_verbs` before the active one.
26. **Java regex classes are ASCII by default**: `\w`, `\d`, `\s` only match ASCII unless `(?U)` is active (e.g. `UNIT_SPACE[1]` in current LanguageTool data starts with `(?U)`). Compiling everything with PCRE2_UCP silently changes token regexes. Rule-pattern `\b`/`\B` remains Unicode to satisfy French XML examples; SRX compiles with `LL_REGEX_ASCII_BOUNDARY` to expand boundaries to ASCII (Java `Pattern` default in `segment.srx`).
27. **SRX word boundaries**: with ASCII boundaries, Spanish `Adiós. hola` stays one sentence while `Hola. mundo.` splits, and Romanian `A spus șamd. șamd.` splits into two sentences, matching LanguageTool.
28. **Rule execution order**: LanguageTool runs built-in/Java rules before XML pattern rules (so native rules such as `COMMA_PARENTHESIS_WHITESPACE`, `WHITESPACE_RULE`, `UPPERCASE_SENTENCE_START` are matched first); spelling runs before grammar for `es`/`it`/`sk`/`ro` and after grammar for `en`. Match order matters for `CleanOverlappingFilter` tie-breaking (same priority and length -> later match wins). liblanguage matches native rules first (text-level rules at their rule position), then grammar rules, with spelling ordered by language.
29. **Candidate start masks**: the rule index marks not only active rules but, for rules indexed by first-token literal text/exact POS/POS regex, a per-sentence bitset of candidate start tokens (`ll_rule_index_mark_masks`). `ll_pattern_match_masked` iterates set bits only; always-rules (regexp/raw_pos/optional/negated/dynamic first tokens) scan all starts as before. POS regex groups are matched per distinct token POS string in a sentence cache, so first-token regexes are evaluated once per distinct POS instead of once per rule/start.
30. **Overlap and priority filtering**: `JLanguageTool` defaults to `cleanOverlappingMatches = true` (the CLI defaults to false unless `--clean-overlapping`). The pipeline is `SameRuleGroupFilter` (stable sort by start offset; overlapping matches of the same base rule id keep the first), `LanguageDependentRuleMatchFilter`, then `CleanOverlappingFilter` (adjacent touching matches are kept unless suggestions merge comma/newline fragments; overlapping matches compare `Language.getRulePriority(rule)`, subtract `2147473648` for picky rules when priority != `INT_MIN`, apply the LanguageTool 6.8 punctuation-only tie-break (when both overlapping matches only change punctuation, prefer the rule in the `correct all errors at once` set such as `COMILLAS_TIPOGRAFICAS`, `COMETES_TIPOGRAFIQUES`, `EN_QUOTES`, `GL_SMART_QUOTES`, `PT_SMART_QUOTES`), then prefer longer matches, then the later match on a full tie). `Language.getRulePriority` checks `getPriorityForId(rule id)` (language-specific maps/prefixes), then the XML `prio` value (rule > rulegroup > category), then `getPriorityForId(category id)`, then English's `-50` default for `style` issue types. The exact 6.8 maps for Spanish, Galician and English (including British overrides) live in the language packs; `ll_check_options.keep_overlapping_matches = 1` disables only `CleanOverlappingFilter`.
31. **`raw_pos` antipatterns**: when `raw_pos="yes"`, the main pattern matches the pre-disambiguation snapshot, but rule antipatterns are evaluated and immunized on the post-disambiguation token array (French `CE_SE` depends on this).
32. **`PARA_END` reading**: the final token of the last sentence receives a `PARA_END` reading (and `para_end` flag), as in LanguageTool `analyzeText`; French `MOTS_COLLES_OU_SEPARES` relies on it for final punctuation.
33. **Whitespace normalization of token/exception text**: Java `StringTools.trimWhitespace` removes indentation/newlines and collapses/removes whitespace runs; `trim_whitespace_java` in `pattern.c` mirrors it (preserving internal `<match>` placeholders) so multiline exception lists match.
34. **Suggestion capitalization with optional leading marker tokens**: if the first marker token is optional and skipped, suggestion case adjustment uses the token before the marker (French `PRONSUJ_NONVERBE` `N'a`/`N'est`).
35. **Huge literal alternations**: PCRE2's default link size rejects compiled patterns over ~64 KiB; the hash-set fallback in `regex.c` keeps French verb alternations native and fast without changing full-match semantics.
36. **Tokens before disambiguation are shared**: LanguageTool's pre-disambiguation array holds the same token objects as the disambiguated sentence. Actions that change a token in place (`add`, `remove`, `addchunk`, `immunize`) are visible to `raw_pos="yes"` patterns; actions that build a new token (`replace`, `filter`, `unify`) are not. `ll_sentence_begin_pre`/`detach_pre`/`finish_pre` in `sentence.c` reproduce this by copying a token just before it is first replaced (Catalan depends on it).
37. **Exceptions and case**: an `<exception>` inherits `case_sensitive` from its token only when the attribute is explicit.
38. **Nested character classes**: in a Java nested class such as `[\p{L}[-']]` a `-` can be literal; `regex.c` must not turn it into a range when it flattens the class.
