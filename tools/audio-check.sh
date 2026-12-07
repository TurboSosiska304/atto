#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -lt 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

# The argument is accepted for CMake target compatibility. The audio self-test
# requires a dedicated build with ATTO_TEST_AUDIO=ON.
src=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
build=$(mktemp -d "${TMPDIR:-/tmp}/atto-audio.XXXXXX")
log=$(mktemp)

cleanup() {
  rm -rf "$build"
  rm -f "$log"
}
trap cleanup EXIT HUP INT TERM

limine="$src/external/limine"
if [ ! -d "$limine" ]; then
  limine="$src/.limine"
fi

CC_BIN="${CC:-clang}"
cmake -S "$src" -B "$build" -G Ninja \
  -DCMAKE_C_COMPILER="$CC_BIN" \
  -DATTO_TEST_AUDIO=ON \
  -DATTO_LIMINE_DIR="$limine" >/dev/null
cmake --build "$build" --target iso >/dev/null

timeout 35 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  -cdrom "$build/atto.iso" \
  -boot d \
  -serial "file:$log" \
  -monitor none \
  -display none \
  -no-reboot \
  -audiodev none,id=snd0 \
  -device intel-hda \
  -device hda-duplex,audiodev=snd0 >/dev/null 2>&1 || true

for marker in \
  "atto: hda codec " \
  "atto: hda tone done"; do
  if ! grep -q "$marker" "$log"; then
    echo "audio-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "audio-check: passed"
