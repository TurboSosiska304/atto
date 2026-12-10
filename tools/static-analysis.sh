#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

# Run the Clang static analyzer over atto C sources.
#
# Usage:
#   tools/static-analysis.sh <build-dir> [base-sha]
#   tools/static-analysis.sh <build-dir> --all
#
# The build directory must contain compile_commands.json (the normal CMake
# configuration writes it). Vendored trees keep their upstream code and are
# not analyzed.

set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  echo "usage: $0 <build-dir> [base-sha|--all]" >&2
  exit 2
fi

build=$1
mode=${2:-}
checks='-*,clang-analyzer-core.*,clang-analyzer-deadcode.*,clang-analyzer-unix.*,clang-analyzer-security.*,-clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling,-clang-analyzer-core.FixedAddressDereference'

if [ ! -f "$build/compile_commands.json" ]; then
  echo "static-analysis: $build/compile_commands.json not found" >&2
  echo "static-analysis: configure with -DCMAKE_EXPORT_COMPILE_COMMANDS=ON" >&2
  exit 2
fi

if [ "$mode" = "--all" ]; then
  files=$(git ls-files '*.c')
else
  head=$(git rev-parse HEAD)
  if [ -z "$mode" ] || [ "$mode" = "0000000000000000000000000000000000000000" ]; then
    base=$(git rev-parse HEAD^ 2>/dev/null || true)
  else
    base=$mode
  fi

  if [ -z "$base" ]; then
    files=$(git ls-files '*.c')
  else
    files=$(git diff --name-only --diff-filter=ACMR "$base" "$head" -- '*.c')
  fi
fi

files=$(printf '%s\n' "$files" |
  grep -v -E '^(userland/(musl|dash)/|external/|third_party/|drivers/third_party/)' || true)

# Custom-built user programs (muslhello, ssetest, dash, ...) are not part of
# the CMake compile database; clang-tidy cannot analyze them without flags.
files=$(printf '%s\n' "$files" | python3 -c '
import json
import os
import sys

database = {os.path.abspath(entry["file"]) for entry in json.load(open(sys.argv[1]))}
for line in sys.stdin:
    name = line.strip()
    if name and os.path.abspath(name) in database:
        print(name)
' "$build/compile_commands.json")

if [ -z "$files" ]; then
  echo "static-analysis: no C files to analyze"
  exit 0
fi

echo "static-analysis: analyzing"
printf '%s\n' "$files"
printf '%s\n' "$files" | xargs -n1 -P"${ATTO_STATIC_JOBS:-4}" \
  clang-tidy -p "$build" --checks="$checks" \
  --warnings-as-errors="$checks"

echo "static-analysis: passed"
