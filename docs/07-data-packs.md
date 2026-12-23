# 7. Compiled Data Packs (`ll-data`)

## 7.1 Overview

`ll-data` compiles LanguageTool's XML rule files into versioned binary packs. Raw data is kept in the companion `liblanguage/liblanguage-data` repository (pinned tag `data-2026.12.6-lt68`); run `python3 scripts/fetch_data.py` first to populate the git-ignored `data/` directory and verify its manifests, or pass a local data directory from a data-repo checkout:

- `grammar.pack` — compiled from `grammar.xml` (and, when present, extra grammar files: Slovak `grammar-typography.xml`, `grammar-extension.xml` and `grammar-fixes.xml`).
- `style.pack` — compiled from the main `style.xml` when present (Spanish and English).
- `disambiguation.pack` — compiled from `disambiguation.xml` and, when present, `disambiguation-global.xml`.

The original XML files remain the source of truth for conformance and data updates. Compiled packs are an optional runtime optimization:

- The XML parser and entity expansion are not used when a pack is loaded.
- Rule metadata, patterns, antipatterns, templates, examples and unification definitions are stored directly; PCRE2 regex objects are recompiled from their stored pattern strings on load (compiled PCRE2 bytecode is not serialized across versions/platforms).
- Strings are interned in a per-pack string table and shared on load, and pattern arrays deduplicate shared pattern pointers (for example rulegroup antipatterns). This reduces both pack size and runtime memory.
- Multiword lists, `spelling_global.txt`, dictionaries, SRX data, spelling lists and filter auxiliary files remain in their original text/binary formats.

## 7.2 CLI

```console
$ ./build/ll-data --help
usage:
  ll-data compile <data-dir> [--out <dir>]
  ll-data grammar <grammar.xml> <out.pack> [--entities FILE] [--extra FILE]
  ll-data disambig <disambiguation.xml> <out.pack> [--entities FILE] [--global FILE]
  ll-data info <pack>
```

### Compile a language data directory

```console
$ ./build/ll-data compile data/es --out /tmp/packs/es
/tmp/packs/es/grammar.pack: 1704 rules, 1212670 payload bytes (v3)
/tmp/packs/es/style.pack: 31 rules, 19935 payload bytes (v3)
/tmp/packs/es/disambiguation.pack: 798 rules, 182359 payload bytes (v3)
$ ./build/ll-data compile data/fr --out /tmp/packs/fr
/tmp/packs/fr/grammar.pack: 5311 rules, 4855781 payload bytes (v3)
/tmp/packs/fr/style.pack: 1673 rules, 764740 payload bytes (v3)
/tmp/packs/fr/disambiguation.pack: 1070 rules, 218498 payload bytes (v3)
```

`compile` automatically uses `entities.ent` when present, compiles `style.xml` into `style.pack` when present, merges `grammar-typography.xml`, `grammar-extension.xml` and `grammar-fixes.xml` into the grammar pack when present, and merges `disambiguation-global.xml` into the disambiguation pack when present. If `--out` is omitted, packs are written next to the XML files. If `--out` names a different directory, only the pack files are written there; the other data files (dictionaries, `multiwords.txt`, `segment.srx`, etc.) must still be available in the data directory passed to the engine.

### Individual files and inspection

```console
$ ./build/ll-data grammar data/en/grammar.xml /tmp/grammar.pack
$ ./build/ll-data disambig data/en/disambiguation.xml /tmp/disambiguation.pack \
    --global data/en/disambiguation-global.xml
$ ./build/ll-data info /tmp/grammar.pack
file: /tmp/grammar.pack
version: 1
kind: grammar (1)
payload_size: 4772971
```

## 7.3 Runtime discovery

Each language loader checks for `grammar.pack` and `disambiguation.pack` in its data directory:

1. If `grammar.pack` exists, it is loaded with `ll_pack_load_grammar`; otherwise the loader falls back to `grammar.xml` (plus extra XML where applicable).
2. If `disambiguation.pack` exists, it is loaded with `ll_disambiguator_load_pack`; otherwise the loader falls back to `disambiguation.xml` (+ global XML).

A corrupt, truncated or incompatible pack fails the language load with a clear error; it does not silently fall back to XML. To force XML loading, remove or rename the `.pack` files (or point the engine at a data directory without packs).

The public API and CLI flags do not change:

```c
ll_engine_load_language(engine, "es", "/opt/liblanguage/es");
```

## 7.4 Pack-only data directories and conformance gate

To validate a pack, create a data directory containing the compiled packs and the non-XML resources (dictionaries, SRX, spelling lists, models, etc.) and run the normal conformance harness against it:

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

All thirteen language packs give the same conformance results when loaded from packs:

| Language | Rules | Examples | Result |
|---|---:|---:|---|
| Spanish (`es`, includes main `style.xml` and `grammar-extension.xml`) | 1735 | 7046 | 7046/7046 (100%) |
| Galician (`gl`) | 308 | 702 | 702/702 (100%) |
| Italian (`it`) | 141 | 275 | 275/275 (100%) |
| Danish (`da`) | 78 | 233 | 233/233 (100%) |
| Slovak (`sk`) | 170 | 352 | 352/352 (100%) |
| English (`en`, includes main `style.xml` and `en-US` extras) | 6162 | 23381 | 23381/23381 (100%) |
| Romanian (`ro`) | 457 | 1154 | 1154/1154 (100%) |
| French (`fr`, includes main `style.xml` and global disambiguation) | 6984 | 17873 | 17873/17873 (100%) |
| Asturian (`ast`) | 71 | 125 | 125/125 (100%) |
| Breton (`br`) | 675 | 1834 | 1834/1834 (100%) |
| Portuguese (`pt`; includes `style.xml`) | 2983 | 7422 | 7422/7422 (100%) |
| Portuguese (`pt-PT`) | 3393 | 8350 | 8350/8350 (100%) |
| Portuguese (`pt-BR`) | 3147 | 7658 | 7657/7658 (one upstream example expects pt-PT spelling) |
| Portuguese (`pt-AO`, `pt-MZ`) | 2996 | 7440 | 7440/7440 (100%) |
| German (`de`; includes `style.xml`) | 5228 | 11505 | 11503/11505 (two known upstream examples) |
| German (`de-DE`, `de-AT`) | 5265 | 11569 | 11567/11569 (same two) |
| German (`de-CH`) | 5273 | 11570 | 11568/11570 (same two) |
| Catalan (`ca`) | 9406 | 24892 | 24876/24892 (known upstream examples, see `docs/04`) |
| Catalan (`ca-ES-valencia`) | 9410 | 24898 | 24816/24898 (same, plus examples that expect central forms) |
| Catalan (`ca-ES-balear`) | 9406 | 24892 | 24852/24892 (same, plus examples that expect central forms) |

The unit test suite also builds a tiny grammar/disambiguation pack, round-trips it, checks corruption rejection, and loads a pack-only Galician data directory through the public API.

## 7.5 Binary format (version 3)

All multi-byte header fields are little-endian; payload integers use unsigned LEB128 varints (signed integers use zigzag encoding).

### File header (20 bytes)

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | Magic `LLPK` |
| 4 | 4 | Format version (`3`) |
| 8 | 4 | Kind: `1` grammar, `2` disambiguation |
| 12 | 4 | Payload size in bytes |
| 16 | 4 | FNV-1a 32-bit checksum of the payload |

### Payload

1. **String table**: count, then for each unique string its length and UTF-8 bytes. String references in the body are varint ids (`UINT32_MAX` denotes NULL).
2. **Body**:
   - Grammar: `has_raw_pos`, unification configuration, categories (including the `picky` and `prio` fields), rules. Each rule stores ids, names, category/type/URL, filter class/args, unsupported reason, regexp pattern/flags, `default_off`/`picky`/`prio`/`min_prev_matches`/`distance_tokens` fields, patterns and antipatterns (with shared-pattern references), message/short/suggestion templates, and examples.
   - Disambiguation: rules (patterns, antipatterns, action, postag, `wd` entries, filter class/args, unsupported reason) and unification configuration.

Regexes are compiled on load with the same Java-to-PCRE2 normalization as the XML loader. Unsupported rules are preserved as such so loaders/conformance see the same rule inventory as XML loading.

## 7.6 Measurements

Measured on the development machine (Release build, startup via `ll-check` with empty input):

| Metric | XML (`es`) | Pack (`es`) | XML (`en`) | Pack (`en`) |
|---|---:|---:|---:|---:|
| `grammar.xml` → `grammar.pack` bytes | 2,138,747 | 1,160,577 | 8,296,996 | 4,795,307 |
| `style.xml` → `style.pack` bytes | 49,664 | 19,955 | 762,539 | 389,277 |
| Disambiguation XML (+ global) → pack bytes | 385,267 | 182,379 | 886,297 | 297,797 |
| Grammar load time | 0.105 s | 0.071 s | 0.384 s | 0.246 s |
| Full language load time (after performance pass) | ~0.30 s | ~0.25 s | ~0.71 s | ~0.60 s |
| Peak RSS | ~86 MB | ~81 MB | ~211 MB | ~162 MB |

Timings are approximate and vary with hardware and cache state; the size and memory reductions come from string interning, compact integer encoding, pattern deduplication and no XML DOM during load. Full language load time includes the performance pass's eager `chunk_re` regex and fast-matcher compilation; runtime conformance dropped from ~16 s to ~6 s (Spanish) and from ~1m49 to ~27 s (English).

## 7.7 Complete language bundles (`.llpack`)

In addition to the two rule packs, `ll-data bundle` builds a **complete single-file language bundle** containing every resource needed by a language loader (compiled rule packs, dictionaries, OpenNLP models, SRX, multiword/spelling lists, licenses, and a manifest):

```console
$ ./build/ll-data bundle data/en /tmp/en.llpack --compress \
    --language en --license "LGPL-2.1 / Apache-2.0" \
    --provenance "LanguageTool + OpenNLP" --source "https://github.com/languagetool-org/languagetool"
/tmp/en.llpack: 74 entries, 15424818 bytes (zlib)
$ ./build/ll-data bundle-info /tmp/en.llpack
file: /tmp/en.llpack
entries: 74
  chunker.model (4256606 bytes)
  ...
manifest:
{ ... }
```

- By default, `bundle` compiles `grammar.xml` (+ `grammar-typography.xml` / `grammar-extension.xml` / `grammar-fixes.xml`), the main `style.xml` when present, and `disambiguation.xml` (+ `disambiguation-global.xml`) into `grammar.pack`/`style.pack`/`disambiguation.pack` entries in memory, so the bundle loads without XML parsing; the XML source files covered by packs are omitted. A `grammar_custom.xml` (user or distribution custom rules) is kept in the bundle and loaded at runtime even when `grammar.pack` exists. Use `--no-compile` to keep XML instead (the loader then parses XML inside the bundle), or include existing `.pack` files.
- `--compress` compresses each entry with zlib when it shrinks the data (optional build dependency: if zlib is not found at configure time, stored bundles still work and `--compress` reports an error). Every entry has a per-file FNV-1a checksum and the bundle has an overall FNV-1a checksum over the payload + index.
- The auto-generated `manifest.json` records format/version, language, license/provenance/source, compression mode and the entry list with sizes and FNV-1a checksums. Pass `--manifest FILE` to embed a custom manifest instead.
- Runtime: `ll_engine_load_language(engine, code, path)` accepts either a `.llpack` file or a directory containing `language.llpack`. The loader sets a thread-local virtual-file overlay (`src/core/bundle.c`) so all existing `ll_read_file`/pack-existence paths read entries directly from the bundle; the bundle is freed after loading, since loaded language data is in memory. Galician/Danish Hunspell `.aff`/`.dic` entries read through the overlay are extracted to temporary files for libhunspell and removed when the language is freed. Corrupt bundles, checksum mismatches and decompression failures fail the language load cleanly.
- Example sizes: compressed Galician bundle ~4.5 MB (27 entries); compressed Spanish bundle ~4.3 MB (36 entries); compressed English bundle ~15.4 MB (74 entries); compressed French bundle ~3.8 MB (37 entries).
- Release workflow: `.github/workflows/release.yml` runs on `v*` tags, fetches the pinned `liblanguage-data` snapshot, builds `dist/<lang>.llpack` for all eight languages (`--compress`), verifies each bundle with pack-only `ll-conformance`, and uploads the bundles as GitHub Release assets. Users can download a language bundle directly and pass it as `data_dir` without checking out raw data or building anything.

## 7.8 Limitations and next steps

- Version 3 packs cover grammar, style and disambiguation XML (version 2 added the rule/category `picky` and `prio` fields; version 3 adds rule `min_prev_matches` and `distance_tokens` for repeated-pattern style rules; older packs are rejected and must be recompiled with `ll-data compile`). Dictionaries, multiword/spelling lists, SRX and filter auxiliary data are still loaded from their native files.
- libxml2 is still linked because runtime XML loading remains the fallback and `ll-data` uses the XML loader to build packs.
- Packs are currently uncompressed; an optional compressed payload flag can be added in a future format version while keeping version 3 readable.
- Every format change must bump `LL_PACK_VERSION` and be validated with the pack-only conformance runs above.
