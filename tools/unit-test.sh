#!/usr/bin/env bash
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR=""
SANITIZE="${ATTO_HOST_TEST_SANITIZERS:-OFF}"
KEEP_DIR=0

for arg in "$@"; do
  case "$arg" in
    --sanitize)
      SANITIZE=ON
      ;;
    *)
      if [ -z "$BUILD_DIR" ]; then
        BUILD_DIR="$arg"
        KEEP_DIR=1
      else
        echo "usage: $0 [build-dir] [--sanitize]" >&2
        exit 2
      fi
      ;;
  esac
done

BUILD_DIR="${BUILD_DIR:-$(mktemp -d "${TMPDIR:-/tmp}/atto-unit-tests.XXXXXX")}"

cleanup() {
  rm -rf "$BUILD_DIR"
}

if [ "$KEEP_DIR" -eq 0 ]; then
  trap cleanup EXIT
fi

cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja \
  -DATTO_BUILD_HOST_TESTS=ON \
  -DATTO_HOST_TEST_SANITIZERS="$SANITIZE" \
  -DCMAKE_BUILD_TYPE=Debug
cmake --build "$BUILD_DIR"
ctest --test-dir "$BUILD_DIR" --output-on-failure
