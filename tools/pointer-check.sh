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
serial=$(mktemp)
monitor=$(mktemp)

cleanup() {
  rm -f "$serial" "$monitor"
}
trap cleanup EXIT HUP INT TERM

{
  # Wait for the PS/2 driver and the shell instead of a fixed delay: the
  # boot time depends on ACPI/AML work and other board differences.
  for _ in $(seq 1 120); do
    if grep -q "atto: ps2 mouse ready" "$serial" 2>/dev/null &&
       grep -q "atto# " "$serial" 2>/dev/null; then
      break
    fi
    sleep 0.25
  done
  sleep 0.5
  printf 'mouse_move 10 5\n'
  sleep 0.2
  printf 'mouse_move 20 10\n'
  sleep 0.2
  printf 'mouse_button 1\n'
  sleep 0.2
  printf 'mouse_button 0\n'
  sleep 1
  printf 'quit\n'
} | timeout 35 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -serial "file:$serial" \
  -monitor stdio \
  -display none \
  -no-reboot >"$monitor" 2>&1 || true

if ! grep -q "atto: ps2 mouse ready" "$serial"; then
  echo "pointer-check: missing mouse-ready marker" >&2
  cat "$serial" >&2
  exit 1
fi

if grep -Eq "atto: ps2 mouse dx=-?[1-9][0-9]*|atto: ps2 mouse dx=0 dy=-?[1-9][0-9]*|atto: ps2 mouse .*buttons=[1-7]" "$serial"; then
  echo "pointer-check: passed"
  exit 0
fi

echo "pointer-check: missing nonzero movement/button marker" >&2
echo "pointer-check: monitor output:" >&2
cat "$monitor" >&2
echo "pointer-check: serial output:" >&2
cat "$serial" >&2
exit 1
