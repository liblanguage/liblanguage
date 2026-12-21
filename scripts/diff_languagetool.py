#!/usr/bin/env python3
"""Differential corpus check against a local LanguageTool installation.

Requires Java and a LanguageTool standalone directory (the directory containing
languagetool-commandline.jar and libs/). Example:

  scripts/diff_languagetool.py --lang es --lt-root /opt/LanguageTool-6.6 \
      --corpus tests/corpus/es.txt

The script compares rule id (base id), byte/char offsets and replacement lists
between LanguageTool's command-line JSON output and ll-check --json. Data
versions may differ between the two implementations, so differences are
reported for inspection rather than treated as a hard CI gate.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

LT_LANG = {
    "es": "es",
    "gl": "gl",
    "it": "it",
    "da": "da",
    "sk": "sk",
    "ro": "ro",
    "fr": "fr",
    "en": "en-US",
    "en-US": "en-US",
    "en-GB": "en-GB",
    "en-AU": "en-AU",
    "en-CA": "en-CA",
    "en-NZ": "en-NZ",
    "en-ZA": "en-ZA",
}


def parse_json_stream(text: str):
    dec = json.JSONDecoder()
    pos = 0
    while pos < len(text):
        while pos < len(text) and text[pos].isspace():
            pos += 1
        if pos >= len(text):
            break
        obj, end = dec.raw_decode(text, pos)
        yield obj
        pos = end


def utf16_to_byte(text: str, units: int) -> int:
    """Convert a Java UTF-16 code-unit offset into a UTF-8 byte offset."""
    if units <= 0:
        return 0
    u = 0
    b = 0
    for ch in text:
        w = 2 if ord(ch) > 0xFFFF else 1
        if u + w > units:
            break
        if u == units:
            return b
        u += w
        b += len(ch.encode("utf-8"))
    return b


def run_lt(lt_root: Path, lt_lang: str, corpus_text: str):
    cp = f"{lt_root}:{lt_root / 'languagetool-commandline.jar'}:{lt_root / 'libs' / '*'}"
    # LanguageTool's CLI treats the final sentence as incomplete when the input
    # ends immediately after sentence punctuation (ignoreForIncompleteSentence),
    # suppressing matches other rules do report. Append a trailing space to both
    # sides so the comparison reflects rule behavior rather than that CLI quirk.
    with tempfile.NamedTemporaryFile("w", suffix=".txt", encoding="utf-8", delete=False) as tf:
        tf.write(corpus_text + " ")
        tmp_path = tf.name
    try:
        cmd = [
            "java", "-cp", cp, "org.languagetool.commandline.Main",
            "--json", "--clean-overlapping", "-l", lt_lang, tmp_path,
        ]
        proc = subprocess.run(cmd, capture_output=True, text=True)
    finally:
        os.unlink(tmp_path)
    if proc.returncode != 0:
        raise RuntimeError(proc.stderr.strip() or "LanguageTool command failed")
    matches = []
    for obj in parse_json_stream(proc.stdout):
        for m in obj.get("matches", []):
            off_u = int(m.get("offset", 0))
            len_u = int(m.get("length", 0))
            start_b = utf16_to_byte(corpus_text, off_u)
            end_b = utf16_to_byte(corpus_text, off_u + len_u)
            matches.append({
                "rule": m.get("rule", {}).get("id", ""),
                "offset": start_b,
                "length": end_b - start_b,
                "suggestions": [r.get("value", "") for r in m.get("replacements", [])],
                "message": m.get("message", ""),
            })
    return matches


def run_ll(ll_check: Path, lang: str, text: str):
    proc = subprocess.run(
        [str(ll_check), "--lang", lang, "--json"],
        input=text, capture_output=True, text=True,
    )
    if proc.returncode != 0:
        raise RuntimeError(proc.stderr.strip() or "ll-check failed")
    data = json.loads(proc.stdout)
    matches = []
    for m in data.get("matches", []):
        rule = re.sub(r"\[[0-9]+\]$", "", m.get("rule", ""))
        matches.append({
            "rule": rule,
            "offset": int(m.get("from", 0)),
            "length": int(m.get("to", 0)) - int(m.get("from", 0)),
            "suggestions": list(m.get("suggestions", [])),
            "message": m.get("message", ""),
        })
    return matches


def key(m):
    return (m["rule"], m["offset"], m["length"])


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lang", required=True, choices=sorted(LT_LANG))
    parser.add_argument("--lt-lang", default=None)
    parser.add_argument("--lt-root", default=os.environ.get("LANGUAGETOOL_ROOT"))
    parser.add_argument("--corpus", required=True)
    parser.add_argument("--ll-check", default="build/ll-check")
    parser.add_argument("--max-diffs", type=int, default=30)
    args = parser.parse_args()
    if not args.lt_root:
        print("error: --lt-root or LANGUAGETOOL_ROOT is required", file=sys.stderr)
        return 2
    corpus = Path(args.corpus)
    text = corpus.read_text(encoding="utf-8")
    lt_matches = run_lt(Path(args.lt_root), args.lt_lang or LT_LANG[args.lang], text)
    ll_matches = run_ll(Path(args.ll_check), args.lang, text + " ")
    lt_map = {key(m): m for m in lt_matches}
    ll_map = {key(m): m for m in ll_matches}
    only_lt = sorted(set(lt_map) - set(ll_map))
    only_ll = sorted(set(ll_map) - set(lt_map))
    common = sorted(set(lt_map) & set(ll_map))
    suggestion_diffs = [
        k for k in common if lt_map[k]["suggestions"] != ll_map[k]["suggestions"]
    ]
    print(f"corpus: {corpus} ({len(text)} chars, {text.count(chr(10)) + 1} lines)")
    print(f"LanguageTool matches: {len(lt_matches)}; liblanguage matches: {len(ll_matches)}")
    print(f"common: {len(common)}; only LanguageTool: {len(only_lt)}; only liblanguage: {len(only_ll)}")
    print(f"common matches with suggestion-list differences: {len(suggestion_diffs)}")
    shown = 0
    for k in only_lt[: args.max_diffs]:
        m = lt_map[k]
        print(f"ONLY-LT {k[0]} [{k[1]}:{k[1] + k[2]}] {m['message'][:80]!r}")
        shown += 1
    for k in only_ll[: max(0, args.max_diffs - shown)]:
        m = ll_map[k]
        print(f"ONLY-LL {k[0]} [{k[1]}:{k[1] + k[2]}] {m['message'][:80]!r}")
        shown += 1
    for k in suggestion_diffs[: max(0, args.max_diffs - shown)]:
        print(f"SUGGEST {k[0]} [{k[1]}:{k[1] + k[2]}] LT={lt_map[k]['suggestions'][:4]} LL={ll_map[k]['suggestions'][:4]}")
        shown += 1
    return 0 if not (only_lt or only_ll or suggestion_diffs) else 1


if __name__ == "__main__":
    sys.exit(main())
