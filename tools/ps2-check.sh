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

cleanup() {
  rm -f "$log"
}
trap cleanup EXIT HUP INT TERM

(
  for _ in $(seq 1 120); do
    if grep -q "atto: ps2 kbd ready" "$log" 2>/dev/null &&
       grep -q "atto# " "$log" 2>/dev/null; then
      break
    fi
    sleep 0.25
  done
  sleep 0.5
  printf 'sendkey p\n'
  printf 'sendkey w\n'
  printf 'sendkey d\n'
  printf 'sendkey ret\n'
  sleep 2
  printf 'sendkey e\n'
  printf 'sendkey x\n'
  printf 'sendkey i\n'
  printf 'sendkey t\n'
  printf 'sendkey ret\n'
  sleep 4
  printf 'quit\n'
) | timeout 45 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -serial file:"$log" \
  -monitor stdio \
  -display none \
  -no-reboot >/dev/null 2>&1 || true

clean_log=$(mktemp)
trap 'rm -f "$log" "$clean_log"' EXIT HUP INT TERM
tr -d '\r' < "$log" > "$clean_log"

if ! grep -q "atto# " "$clean_log"; then
  echo "ps2-check: missing shell prompt" >&2
  cat "$log" >&2
  exit 1
fi

if ! grep -qx "/" "$clean_log"; then
  echo "ps2-check: missing pwd output (/)" >&2
  cat "$log" >&2
  exit 1
fi

if ! grep -q "atto: halting" "$clean_log"; then
  echo "ps2-check: missing halt marker" >&2
  cat "$log" >&2
  exit 1
fi

echo "ps2-check: passed"
