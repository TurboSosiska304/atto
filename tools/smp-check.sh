#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

usage() {
  echo "usage: $0 <atto.iso> [1|2|4|8] [--long]" >&2
  exit 2
}

if [ "$#" -lt 1 ] || [ "$#" -gt 3 ]; then
  usage
fi

iso=$1
shift
smp=4
long=0

for arg in "$@"; do
  case "$arg" in
  1|2|4|8)
    smp=$arg
    ;;
  --long)
    long=1
    ;;
  *)
    usage
    ;;
  esac
done

log=$(mktemp)
build=
cleanup() {
  rm -f "$log"
  if [ -n "$build" ]; then
    rm -rf "$build"
  fi
}
trap cleanup EXIT HUP INT TERM

if ! command -v qemu-system-x86_64 >/dev/null 2>&1; then
  echo "smp-check: qemu-system-x86_64 not found" >&2
  exit 1
fi

timeout_seconds=120
if [ "$long" -eq 1 ]; then
  src=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
  build=$(mktemp -d "${TMPDIR:-/tmp}/atto-smp-long.XXXXXX")
  echo "smp-check: building one-hour stress image (this takes a minute)"
  cmake -S "$src" -B "$build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$src/cmake/x86_64-toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Debug \
    -DATTO_TEST_SMP_LONG=ON \
    -DATTO_LIMINE_DIR="$src/external/limine" >/dev/null
  cmake --build "$build" --target iso >/dev/null
  iso="$build/atto.iso"
  timeout_seconds=3900
fi

set +e
timeout "$timeout_seconds" qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -smp "$smp" \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -serial stdio \
  -monitor none \
  -display none \
  -no-reboot >"$log" 2>&1
status=$?
set -e

if [ "$status" -ne 0 ] && [ "$status" -ne 124 ]; then
  echo "smp-check: QEMU failed with status $status" >&2
  cat "$log" >&2
  exit 1
fi

if ! grep -q "atto: booted" "$log"; then
  echo "smp-check: boot marker missing" >&2
  cat "$log" >&2
  exit 1
fi

if ! grep -q "atto: smp online=$smp/$smp" "$log"; then
  echo "smp-check: not all CPUs online" >&2
  grep "atto: smp\|atto: cpu" "$log" >&2 || true
  cat "$log" >&2
  exit 1
fi

if grep -q "PANIC:" "$log"; then
  echo "smp-check: panic observed" >&2
  cat "$log" >&2
  exit 1
fi

if [ "$long" -eq 1 ]; then
  if ! grep -q "atto: smp stress ok" "$log"; then
    echo "smp-check: long stress marker missing" >&2
    tail -40 "$log" >&2
    exit 1
  fi
  echo "smp-check: long stress passed ($smp CPUs)"
else
  echo "smp-check: all CPUs online"
  if grep -q "atto: smp stress ok" "$log"; then
    echo "smp-check: short stress passed ($smp CPUs)"
  fi
  echo "smp-check: smp=$smp passed"
fi
