# liblanguage Python bindings

Thin `ctypes` wrapper around `include/liblanguage/liblanguage.h`.

## Requirements

- The `liblanguage` shared library built by CMake (`build/liblanguage.so`,
  `liblanguage.dylib` or `language.dll`).
- Python 3.10+ (standard library only; no third-party runtime dependencies).

## Usage

From the repository root:

```python
import sys
sys.path.insert(0, "bindings/python")

from liblanguage import CheckOptions, Engine

with Engine() as engine:
    engine.load_language("es")
    engine.load_language("gl")
    engine.load_language("it")
    engine.load_language("ro")
    engine.load_language("en")

    for match in engine.check("LA semana pasada no vino.", "es"):
        print(match.rule_id, match.text, match.suggestions)

    opts = CheckOptions(rules=["DIACRITICS_01"])
    for match in engine.check("El niño Capitulo 3.", "es", opts):
        print(match.text, match.start, match.end, match.line, match.column)

    # Introspection and options.
    for info in engine.languages():
        print(info.code, info.rule_count, info.category_count)
    spelling = engine.rule("es", "MORFOLOGIK_RULE_ES")
    no_spelling = engine.check("hicistes", "es", CheckOptions(include_spelling=False))

    # Public speller handle.
    speller = engine.speller("es")
    print(speller.check("casa"), speller.suggest("hicistes", 5))

    # Token/sentence analysis, diagnostics and unload.
    analysis = engine.analyze("El niño Capitulo 3.", "es")
    print([(t.text, t.start, t.end, t.readings[0].pos) for t in analysis.tokens])
    print(engine.diagnostics("es"))
    engine.unload_language("es")
```

Module-level `supported_languages()` lists the compiled-in language codes
(`es`, `gl`, `it`, `da`, `sk`, `ro`, `en`, `fr` and English variants `en-US`,
`en-GB`, `en-AU`, `en-CA`, `en-NZ`, `en-ZA`), locales and feature flags.
`CheckOptions` supports `rules`, `exclude_rules`, `categories`,
`exclude_categories`, `include_disabled`, `include_picky`,
`keep_overlapping_matches`, `include_spelling`, `max_suggestions`,
`max_text_bytes` and `spans` (`Span(start, end, role)` in UTF-8 bytes, for
formulas or code, and with `SPAN_HIDDEN` for footnote marks); `Engine.check_sentence()` checks a single sentence without
splitting. `Speller` exposes `check`, `suggest`, `add_word`/`remove_word`
(personal dictionary) and ignore/prohibit list mutations (Morfologik
languages: `es`, English variants, `it`, `sk`, `ro`, `fr`).

Run the example:

```console
$ PYTHONPATH=bindings/python python3 bindings/python/example.py
```

Optional local installation (without dependencies):

```console
$ python3 -m pip install --no-deps ./bindings/python
```

## Library and data lookup

- Shared library: explicit `Engine(library_path=...)`, then
  `LIBLANGUAGE_LIBRARY`, then `build/liblanguage.so` relative to the repository,
  then the system loader.
- Data: raw data is not committed to the library repository; run
  `python3 scripts/fetch_data.py` from the repository root to populate the
  git-ignored `data/` directory from the pinned `liblanguage-data` snapshot.
  Pass `data_dir` to `load_language()`, or set `Engine(data_root=...)` /
  `LIBLANGUAGE_DATA_ROOT` to resolve `<data_root>/<lang_code>`. With neither,
  the compiled-in `LL_DATA_DIR` / `LL_DATA_ROOT` defaults are used (normally
  into the fetched `data/` tree). `Engine.is_installed(code)` tells whether the
  data of a language is there; loading a language without data raises
  `LanguageError` with `status == -11`.

## Tests

```console
$ PYTHONPATH=bindings/python python3 -m unittest discover -s bindings/python -v
```

When Python 3 and a shared library build are available, CMake registers the same
tests as `python-bindings` in CTest.
