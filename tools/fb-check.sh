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
screenshot=$(mktemp --suffix=.ppm)

cleanup() {
  rm -f "$serial" "$monitor" "$screenshot"
}
trap cleanup EXIT HUP INT TERM

{
  sleep 2
  printf 'sendkey p\n'
  sleep 0.15
  printf 'sendkey w\n'
  sleep 0.15
  printf 'sendkey d\n'
  sleep 0.15
  printf 'sendkey ret\n'
  sleep 1
  printf 'screendump %s\n' "$screenshot"
  sleep 1
  printf 'sendkey e\n'
  sleep 0.15
  printf 'sendkey x\n'
  sleep 0.15
  printf 'sendkey i\n'
  sleep 0.15
  printf 'sendkey t\n'
  sleep 0.15
  printf 'sendkey ret\n'
  sleep 2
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

for marker in \
  "atto: framebuffer " \
  "atto# " \
  "atto: halting"; do
  if ! grep -q "$marker" "$serial"; then
    echo "fb-check: missing serial marker: $marker" >&2
    cat "$serial" >&2
    exit 1
  fi
done

if [ ! -s "$screenshot" ]; then
  echo "fb-check: screendump was not created" >&2
  cat "$monitor" >&2
  exit 1
fi

if ! python3 - "$screenshot" <<'PY'
import sys

path = sys.argv[1]
data = open(path, "rb").read()
lines = data.split(b"\n", 3)
if len(lines) != 4 or lines[0] != b"P6":
    raise SystemExit("not a P6 PPM")
width, height = map(int, lines[1].split())
pixels = lines[3]
bright = 0
for index in range(0, min(len(pixels), width * height * 3), 3):
    if pixels[index] > 100 and pixels[index + 1] > 100 and pixels[index + 2] > 100:
        bright += 1
if bright < 5000:
    raise SystemExit(f"framebuffer looks blank (bright pixels: {bright})")
print(f"fb-check: {width}x{height}, bright pixels={bright}")
PY
then
  echo "fb-check: framebuffer contents did not pass" >&2
  exit 1
fi

echo "fb-check: passed"
