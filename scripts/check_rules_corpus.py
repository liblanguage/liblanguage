#!/usr/bin/env python3
"""Run selected rules over a large corpus and report what they flag.

Use it to look for false positives before publishing a rule. Corpora are plain
text or .gz files with one sentence per line. Repeated lines count once, and
lines are taken evenly from the whole file, so results are repeatable. Examples:

  scripts/check_rules_corpus.py --lang es --rules PERO_COMA,VES_VE \\
      --corpus corpus/es_*.txt.gz --lines 50000
  scripts/check_rules_corpus.py --lang es --extension --corpus corpus.txt
  scripts/check_rules_corpus.py --rules VES_VE --grep '\\bves a\\b' --lines 0 --corpus corpus.txt

With --grep the rate is per million of the selected lines, not of the corpus.

Counts are matches, not errors: read the examples to judge the precision.
"""

from __future__ import annotations

import argparse
import gzip
import multiprocessing as mp
import os
import random
import re
import sys
import time
import xml.etree.ElementTree as ET
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "bindings" / "python"))

_engine = None
_options = None
_lang = ""


def extension_rule_ids(path: Path) -> list[str]:
    root = ET.parse(path).getroot()
    ids = [e.get("id") for e in root.iter() if e.tag in ("rule", "rulegroup") and e.get("id")]
    return list(dict.fromkeys(ids))


def split_file(path: Path, size: int = 32 << 20) -> list[tuple[int, int]]:
    """Byte ranges to scan in parallel; a .gz file cannot be split."""
    total = path.stat().st_size
    if path.suffix == ".gz" or total <= size:
        return [(0, -1)]
    return [(i, min(i + size, total)) for i in range(0, total, size)]


def read_lines(path: Path, start: int, end: int):
    """Lines that begin in [start, end) of the file (end -1: to the end)."""
    if path.suffix == ".gz":
        with gzip.open(path, "rb") as f:
            yield from f
        return
    with open(path, "rb") as f:
        if start:
            f.seek(start - 1)
            f.readline()
        while (end < 0 or f.tell() < end) and (line := f.readline()):
            yield line


def scan(path: Path, start: int, end: int, max_chars: int, grep: str | None) -> list[str]:
    rx = re.compile(grep, re.IGNORECASE) if grep else None
    out = []
    for raw in read_lines(path, start, end):
        line = raw.decode("utf-8", "replace").strip()
        if line and len(line) <= max_chars and (rx is None or rx.search(line)):
            out.append(line)
    return out


def pick(lines: list[str], limit: int) -> list[str]:
    """Drop repeated lines and take ``limit`` spread evenly (0 = all)."""
    lines = list(dict.fromkeys(lines))
    if limit and len(lines) > limit:
        lines = [lines[i * len(lines) // limit] for i in range(limit)]
    return lines


def init_worker(lang: str, data_dir: str | None, rules: list[str], picky: bool) -> None:
    global _engine, _options, _lang
    from liblanguage import CheckOptions, Engine

    _lang = lang
    _engine = Engine()
    _engine.load_language(lang, data_dir)
    _options = CheckOptions(rules=rules, include_picky=picky, include_spelling=False)


def check_chunk(job: tuple[str, list[str]]) -> tuple[str, int, list[tuple]]:
    name, lines = job
    found = []
    for line in lines:
        raw = line.encode("utf-8")
        for m in _engine.check(line, _lang, _options):
            before = raw[:m.start].decode("utf-8", "replace")
            after = raw[m.end:].decode("utf-8", "replace")
            found.append((m.rule_id, before, m.text, after, list(m.suggestions[:3])))
    return name, len(lines), found


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--lang", default="es")
    p.add_argument("--data-dir", help="language data directory (default: data/<lang>)")
    p.add_argument("--rules", help="comma-separated rule ids")
    p.add_argument("--extension", action="store_true", help="all the rules of grammar-extension.xml")
    p.add_argument("--corpus", nargs="+", required=True, type=Path)
    p.add_argument("--lines", type=int, default=20000, help="lines per file, 0 for all (default: 20000)")
    p.add_argument("--grep", help="check only the lines that match this regular expression (whole files are scanned)")
    p.add_argument("--max-chars", type=int, default=400, help="skip longer lines (default: 400)")
    p.add_argument("--show", type=int, default=10, help="examples per rule (default: 10)")
    p.add_argument("--context", type=int, default=60, help="characters around each match (default: 60)")
    p.add_argument("--picky", action="store_true", help="also run picky rules")
    p.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) * 2 // 3))
    args = p.parse_args()

    data_dir = Path(args.data_dir) if args.data_dir else ROOT / "data" / args.lang
    rules = [r for r in (args.rules or "").split(",") if r]
    if args.extension:
        rules += extension_rule_ids(data_dir / "grammar-extension.xml")
    if not rules:
        p.error("give --rules or --extension")

    from liblanguage import Engine

    with Engine() as engine:
        engine.load_language(args.lang, data_dir)
        known = {r.id for r in engine.rules(args.lang)} | {r.full_id for r in engine.rules(args.lang)}
    unknown = [r for r in rules if r not in known]
    if unknown:
        p.error("unknown rules: " + ", ".join(unknown))

    start = time.time()
    init = (args.lang, str(data_dir), rules, args.picky)
    checked: Counter = Counter()
    per_file: dict[str, Counter] = defaultdict(Counter)
    found: dict[str, list] = defaultdict(list)
    with mp.get_context("spawn").Pool(args.jobs, init_worker, init) as pool:
        parts = [(c, a, b) for c in args.corpus for a, b in split_file(c)]
        scans = pool.starmap(scan, [(c, a, b, args.max_chars, args.grep) for c, a, b in parts], 1)
        texts = [pick([x for (c, _, _), t in zip(parts, scans) if c == name for x in t], args.lines)
                 for name in args.corpus]
        del scans
        jobs = [(c.name, t[i:i + 500]) for c, t in zip(args.corpus, texts) for i in range(0, len(t), 500)]
        for name, n, matches in pool.imap(check_chunk, jobs):
            checked[name] += n
            for m in matches:
                per_file[m[0]][name] += 1
                found[m[0]].append(m)

    total = sum(checked.values())
    if not total:
        print("no lines to check")
        return 1
    print(f"{total} lines in {time.time() - start:.0f} s: "
          + ", ".join(f"{k} {v}" for k, v in checked.items()))
    order = {r: i for i, r in enumerate(rules)}
    for rid in sorted(found, key=lambda r: (order.get(r.split("[")[0], len(order)), len(r), r)):
        ms = found[rid]
        print(f"\n== {rid}: {len(ms)} ({len(ms) * 1e6 / total:.0f} per million lines)  "
              + ", ".join(f"{k} {v}" for k, v in per_file[rid].items()))
        for _, before, text, after, sugg in random.Random(0).sample(ms, min(args.show, len(ms))):
            print(f"  {before[-args.context:]}[[{text}]]{after[:args.context]}  -> {' | '.join(sugg)}")
    silent = [r for r in rules if not any(f == r or f.startswith(r + "[") for f in found)]
    if silent:
        print("\nNo matches: " + ", ".join(silent))
    return 0


if __name__ == "__main__":
    sys.exit(main())
