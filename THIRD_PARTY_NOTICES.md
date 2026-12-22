# Third-party notices

**liblanguage** itself is licensed under the GNU Lesser General Public License
v2.1 or later (`LICENSE`). The language data, models and dictionaries are
distributed in the companion `liblanguage/liblanguage-data` repository and
fetched into the git-ignored `data/` directory by `scripts/fetch_data.py`; they
remain under their upstream licenses. The data files are unmodified copies of
upstream resources; per-file sizes and SHA-256 checksums are recorded in each
`data/<lang>/manifest.json`.

| Component | License | Notices |
|---|---|---|
| LanguageTool rules, disambiguation data, tag/synthesis dictionaries, SRX and word lists | LGPL-2.1 | `data/<lang>/LICENSE-LanguageTool.txt` |
| Spanish POS dictionary (`spanish-pos-dict`) | LGPL-2.1 | `data/es/LICENSE-spanish-pos-dict.txt` |
| English POS dictionary (`english-pos-dict`) | LGPL-2.1 | `data/en/LICENSE-english-pos-dict.txt` |
| French POS dictionary (`french-pos-dict` 0.7, originally based on Morphy) | CC-BY-SA-4.0 | Maven metadata (`org.languagetool:french-pos-dict`), `data/fr/README_lexique.txt` |
| French lexique / Hunspell spelling lists | MPL-2.0 | `data/fr/README_lexique.txt`, `data/fr/hunspell/README_fr.txt` |
| OpenNLP 1.5 tokenizer/POS/chunker models | Apache-2.0 | `data/en/LICENSE-OpenNLP.txt`, `data/en/NOTICE-OpenNLP.txt` |
| Galician Hunspell dictionary (`gl_ES`) | GPL-3.0 | `data/gl/hunspell/LICENCES-en.txt`, `data/gl/hunspell/README-gl-ES.txt` |
| Italian Hunspell dictionary (`it_IT`) | GPL-3.0 | `data/it/hunspell/README_it_IT.txt` |
| Danish Hunspell dictionary (`da_DK`) | GPL-2.0 / LGPL-2.1 / MPL-1.1 | `data/da/hunspell/README_da_DK.txt` |
| Slovak Hunspell dictionary (`sk_SK`) | GPL-2.0 / LGPL-2.1 / MPL-1.1 | `data/sk/hunspell/README_sk.txt`, `data/sk/hunspell/README_en.txt` |
| Romanian Hunspell dictionary (`ro_RO`) | GPL / LGPL / MPL | `data/ro/hunspell/COPYING.GPL`, `COPYING.LGPL`, `COPYING.MPL` |
| Asturian POS dictionary and Hunspell-derived speller (`asturian-pos-dict` 0.1, Softastur; Freeling data) | GPL-3.0 | `data/ast/README.txt`, `data/ast/hunspell/LICENSES-en.txt`, `data/ast/hunspell/LICENCES-ast.txt` |
| Breton POS dictionary (Apertium) | GPL | `data/br/README.txt` |
| Breton spelling dictionary (An Drouizig) | LGPL | `data/br/README.txt`, `data/br/hunspell/README.txt` |
| Portuguese POS, synthesis and spelling dictionaries (`portuguese-pos-dict` 1.2.0) | LGPL-2.1 | Maven metadata (`org.languagetool:portuguese-pos-dict`), `data/pt/LICENSE-LanguageTool.txt` |
| German POS and synthesis dictionaries (`german-pos-dict` 1.2.4, based on Morphy) | CC-BY-SA-4.0 | `data/de/README.txt` |
| German Hunspell dictionaries (`de_DE`, `de_AT`, `de_CH`, frami) | GPL-2.0 / GPL-3.0 | `data/de/hunspell/COPYING_GPLv2.txt`, `COPYING_GPLv3.txt`, `de_*_frami_README.txt` |
| Catalan POS, synthesis and spelling dictionaries (`catalan-pos-dict` 3.3) | LGPL-2.1 / GPL-2.0 (dual) | `data/ca/README.txt` |
| German compound word lists (jWordSplitter 4.7) | Apache-2.0 | Maven metadata (`de.danielnaber:jwordsplitter`) |
| `utf8proc` (vendored) | MIT | `third_party/utf8proc/LICENSE` |

LanguageTool data was copied from LanguageTool 6.8 resources (including the
French `disambiguation-global.xml` from `languagetool-core.jar`). OpenNLP
models and AvsAn data are from the LanguageTool distribution; see the files in
`data/en/` and `data/fr/` for their notices.
