#!/usr/bin/env python3
"""Corpus regression check for liblanguage.

Runs ll-check --json over tests/corpus/<lang>.txt and compares the normalized
matches with tests/corpus/expected/<lang>.json. The expected snapshots are
generated from a known-good build and let CI catch behavior regressions on the
differential corpus without requiring Java or LanguageTool.

Update the snapshots after an intentional behavior change:

  scripts/check_corpus.py --ll-check build/ll-check --update
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

ALL_LANGS = ["es", "gl", "it", "da", "sk", "ro", "en", "en-GB", "fr", "ast", "br",
             "pt-BR", "pt-PT", "de-DE", "de-CH", "ca", "ca-ES-valencia"]


def normalize_match(m: dict) -> dict:
    return {
        "rule": m.get("rule", ""),
        "from": int(m.get("from", 0)),
        "to": int(m.get("to", 0)),
        "text": m.get("text", ""),
        "suggestions": list(m.get("suggestions", [])),
        "message": m.get("message", ""),
        "short": m.get("short", ""),
    }


def run_ll_check(ll_check: Path, lang: str, text: str, data_dir: str | None) -> list[dict]:
    cmd = [str(ll_check), "--lang", lang, "--json"]
    if data_dir:
        cmd += ["--data-dir", data_dir]
    proc = subprocess.run(cmd, input=text, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(proc.stderr.strip() or "ll-check failed")
    data = json.loads(proc.stdout)
    return [normalize_match(m) for m in data.get("matches", [])]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lang", choices=sorted(ALL_LANGS),
                        help="check a single language (default: all)")
    parser.add_argument("--ll-check", default="build/ll-check")
    parser.add_argument("--corpus-dir",
                        help="directory with <lang>.txt corpora "
                             "(default: tests/corpus next to this script)")
    parser.add_argument("--expected-dir",
                        help="directory with <lang>.json snapshots "
                             "(default: <corpus-dir>/expected)")
    parser.add_argument("--data-dir", default=None,
                        help="optional data directory passed to ll-check")
    parser.add_argument("--update", action="store_true",
                        help="write current matches to the expected snapshots")
    args = parser.parse_args()
    repo_root = Path(__file__).resolve().parent.parent
    corpus_dir = Path(args.corpus_dir) if args.corpus_dir else repo_root / "tests" / "corpus"
    expected_dir = Path(args.expected_dir) if args.expected_dir else corpus_dir / "expected"
    ll_check = Path(args.ll_check)
    langs = [args.lang] if args.lang else ALL_LANGS
    failed = 0
    for lang in langs:
        corpus = corpus_dir / f"{lang}.txt"
        if not corpus.exists():
            print(f"error: corpus not found: {corpus}", file=sys.stderr)
            return 2
        text = corpus.read_text(encoding="utf-8")
        try:
            matches = run_ll_check(ll_check, lang, text + " ", args.data_dir)
        except RuntimeError as exc:
            print(f"error ({lang}): {exc}", file=sys.stderr)
            return 1
        snapshot = {
            "language": lang,
            "corpus": corpus.name,
            "matches": matches,
        }
        expected_path = expected_dir / f"{lang}.json"
        if args.update:
            expected_dir.mkdir(parents=True, exist_ok=True)
            expected_path.write_text(
                json.dumps(snapshot, ensure_ascii=False, indent=2) + "\n",
                encoding="utf-8",
            )
            print(f"updated {expected_path} ({len(matches)} matches)")
            continue
        if not expected_path.exists():
            print(f"error: expected snapshot not found: {expected_path}", file=sys.stderr)
            failed += 1
            continue
        expected = json.loads(expected_path.read_text(encoding="utf-8"))
        expected_matches = expected.get("matches", [])
        if matches == expected_matches:
            print(f"ok {lang}: {len(matches)} matches")
            continue
        failed += 1
        print(f"FAIL {lang}: {len(matches)} matches, expected {len(expected_matches)}")
        limit = min(len(matches), len(expected_matches))
        shown = 0
        for i in range(limit):
            if matches[i] != expected_matches[i]:
                print(f"  match {i} differs:")
                print(f"    expected: {expected_matches[i]}")
                print(f"    actual:   {matches[i]}")
                shown += 1
                if shown >= 5:
                    break
        if len(matches) != len(expected_matches):
            for i in range(limit, min(max(len(matches), len(expected_matches)), limit + 5)):
                if i < len(matches):
                    print(f"  extra actual match {i}: {matches[i]}")
                else:
                    print(f"  missing actual match {i}: {expected_matches[i]}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
