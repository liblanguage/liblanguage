#!/usr/bin/env bash
# Build with Release first (cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build).
set -euo pipefail
BIN="${1:-./build/ll-bench}"
for lang in es gl it da sk ro en fr ast br pt de ca; do
  if [ "$lang" = en ]; then
    "$BIN" --lang "$lang" --data-dir data/en --iterations 5 --json
  else
    "$BIN" --lang "$lang" --data-dir "data/$lang" --iterations 5 --json
  fi
done
