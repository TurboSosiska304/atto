#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

iso=$1
log=$(mktemp)
trap 'rm -f "$log"' EXIT HUP INT TERM

{
  sleep 3
  printf 'debugfstest\r'
  sleep 4
  printf 'exit\r'
} | timeout 45 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -serial stdio \
  -monitor none \
  -display none \
  -no-reboot >"$log" 2>&1 || true

for marker in \
  "atto: kasan enabled" \
  "atto: kasan slab overflow detected" \
  "atto: kasan slab uaf detected" \
  "atto: kasan page double-free detected" \
  "atto: kasan selftest ok" \
  "atto: lockdep enabled" \
  "atto: lockdep inversion detected" \
  "atto: lockdep selftest start" \
  "atto: trace enabled" \
  "atto: trace selftest ok" \
  "atto: fault injection enabled" \
  "atto: fault inject kmalloc ok" \
  "atto: fault inject selftest ok" \
  "debugfstest: all ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "debug-check: missing marker: $marker" >&2
    tail -n 160 "$log" >&2 || true
    exit 1
  fi
done

if grep -q "PANIC:" "$log"; then
  echo "debug-check: panic during boot" >&2
  tail -n 120 "$log" >&2 || true
  exit 1
fi

echo "debug-check: passed"
