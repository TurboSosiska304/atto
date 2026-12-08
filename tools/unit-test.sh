#!/usr/bin/env bash
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-$(mktemp -d "${TMPDIR:-/tmp}/atto-unit-tests.XXXXXX")}"

cleanup() {
  if [ -z "${1:-}" ] && [ "${BUILD_DIR#${TMPDIR:-/tmp}/atto-unit-tests.}" != "$BUILD_DIR" ]; then
    rm -rf "$BUILD_DIR"
  fi
}

if [ -z "${1:-}" ]; then
  trap cleanup EXIT
fi

cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja \
  -DATTO_BUILD_HOST_TESTS=ON \
  -DCMAKE_BUILD_TYPE=Debug
cmake --build "$BUILD_DIR"
ctest --test-dir "$BUILD_DIR" --output-on-failure
