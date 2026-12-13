#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <boot-image.iso>" >&2
  exit 2
fi

if ! qemu-system-x86_64 -device help 2>&1 | grep -q "virtio-gpu"; then
  echo "virtio-gpu-kms-check: QEMU has no virtio-gpu device" >&2
  exit 1
fi

image=$1
serial=$(mktemp)
monitor=$(mktemp)
screenshot=$(mktemp --suffix=.ppm)

cleanup() {
  rm -f "$serial" "$monitor" "$screenshot"
}
trap cleanup EXIT HUP INT TERM

{
  sleep 3
  i=0
  while [ "$i" -lt 40 ]; do
    if grep -q "atto# " "$serial" 2>/dev/null; then
      break
    fi
    sleep 1
    i=$((i + 1))
  done
  printf 'sendkey k\n'
  sleep 0.1
  printf 'sendkey m\n'
  sleep 0.1
  printf 'sendkey s\n'
  sleep 0.1
  printf 'sendkey t\n'
  sleep 0.1
  printf 'sendkey e\n'
  sleep 0.1
  printf 'sendkey s\n'
  sleep 0.1
  printf 'sendkey t\n'
  sleep 0.1
  printf 'sendkey ret\n'
  i=0
  while [ "$i" -lt 20 ]; do
    if grep -q "kms: flip ok" "$serial" 2>/dev/null; then
      break
    fi
    sleep 1
    i=$((i + 1))
  done
  sleep 1
  printf 'screendump %s\n' "$screenshot"
  sleep 2
  printf 'quit\n'
} | timeout 90 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -smp 1 \
  -m 2G \
  -cdrom "$image" \
  -boot d \
  -device virtio-gpu-pci \
  -vga none \
  -serial "file:$serial" \
  -monitor stdio \
  -display none \
  -no-reboot >"$monitor" 2>&1 || true

for marker in \
  "atto: virtio-gpu ready" \
  "kms: info " \
  "kms: dumb handle=" \
  "kms: flip ok"; do
  if ! grep -q "$marker" "$serial"; then
    echo "virtio-gpu-kms-check: missing serial marker: $marker" >&2
    cat "$serial" >&2
    exit 1
  fi
done

if [ ! -s "$screenshot" ]; then
  echo "virtio-gpu-kms-check: screendump was not created" >&2
  cat "$monitor" >&2
  cat "$serial" >&2
  exit 1
fi

python3 - "$screenshot" <<'PY'
import sys

path = sys.argv[1]
data = open(path, 'rb').read()
parts = data.split(b'\n', 3)
if len(parts) != 4 or parts[0] != b'P6':
    raise SystemExit('not a P6 PPM')
width, height = map(int, parts[1].split())
maxval = int(parts[2])
if maxval != 255:
    raise SystemExit('unexpected maxval')
pixels = parts[3]
expected_len = width * height * 3
if len(pixels) < expected_len:
    raise SystemExit('short pixel data')

def px(x, y):
    i = (y * width + x) * 3
    return tuple(pixels[i:i + 3])

checks = [
    ((10, 10), (255, 0, 0), 'red'),
    ((70, 10), (0, 255, 0), 'green'),
    ((140, 10), (0, 0, 255), 'blue'),
    ((200, 10), (255, 255, 255), 'white'),
    ((50, 120), (255, 128, 0), 'orange'),
    ((300, 200), (16, 16, 16), 'background'),
]
for (x, y), want, name in checks:
    if x >= width or y >= height:
        raise SystemExit('point out of bounds: %s at %dx%d' % (name, width, height))
    got = px(x, y)
    for cgot, cwant in zip(got, want):
        if abs(cgot - cwant) > 8:
            raise SystemExit(
                'pixel mismatch %s at (%d,%d): got=%s want=%s' %
                (name, x, y, got, want))
print('virtio-gpu-kms-check: pixel verification ok (%dx%d)' % (width, height))
PY

echo "virtio-gpu-kms-check: passed"
