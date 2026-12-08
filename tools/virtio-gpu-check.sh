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

if ! qemu-system-x86_64 -device help 2>&1 | grep -q 'virtio-gpu-pci'; then
  echo "virtio-gpu-check: qemu lacks virtio-gpu-pci device" >&2
  exit 1
fi

{
  sleep 3
  printf 'screendump %s\n' "$screenshot"
  sleep 1
  printf 'quit\n'
} | timeout 35 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -vga none \
  -device virtio-gpu-pci \
  -serial "file:$serial" \
  -monitor stdio \
  -display none \
  -no-reboot >"$monitor" 2>&1 || true

for marker in \
  "atto: virtio-gpu: display " \
  "atto: virtio-gpu: display info ok" \
  "atto: virtio-gpu: modeset " \
  "atto: virtio-gpu: flush ok" \
  "atto: virtio-gpu: cursor update ok" \
  "atto: virtio-gpu: cursor move ok pos=100,100" \
  "atto: virtio-gpu ready " \
  "atto# "; do
  if ! grep -q "$marker" "$serial"; then
    echo "virtio-gpu-check: missing serial marker: $marker" >&2
    cat "$serial" >&2
    exit 1
  fi
done

if [ ! -s "$screenshot" ]; then
  echo "virtio-gpu-check: screendump was not created" >&2
  cat "$monitor" >&2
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
payload = parts[3]
if maxval != 255:
    raise SystemExit(f'unexpected maxval {maxval}')

def px(x, y):
    i = (y * width + x) * 3
    p = payload[i:i + 3]
    return (p[0], p[1], p[2])

# Color bars are in the top half: white/yellow/cyan/green/magenta/red/blue/black.
bar_w = width // 8
samples = [
    (bar_w // 2, 10, (255, 255, 255), 'white'),
    (bar_w + bar_w // 2, 10, (255, 255, 0), 'yellow'),
    (2 * bar_w + bar_w // 2, 10, (0, 255, 255), 'cyan'),
    (3 * bar_w + bar_w // 2, 10, (0, 255, 0), 'green'),
    (4 * bar_w + bar_w // 2, 10, (255, 0, 255), 'magenta'),
    (5 * bar_w + bar_w // 2, 10, (255, 0, 0), 'red'),
    (6 * bar_w + bar_w // 2, 10, (0, 0, 255), 'blue'),
]
for x, y, want, name in samples:
    got = px(x, y)
    # Allow small rounding/format differences.
    if any(abs(got[i] - want[i]) > 20 for i in range(3)):
        raise SystemExit(f'bar {name} mismatch at ({x},{y}): {got} != {want}')

# Orange marker block at (32..96, bar_height+32..96).
marker = px(48, height // 2 + 48)
if not (marker[0] > 180 and marker[1] > 80 and marker[1] < 180 and marker[2] < 80):
    raise SystemExit(f'orange marker mismatch: {marker}')

# Cursor verification: the driver moves a 64x64 arrow to (100,100).
# A hardware cursor may or may not be composited into headless screendumps.
cursor_hits = 0
for y in range(100, 130):
    for x in range(100, 121):
        r, g, b = px(x, y)
        if (r > 240 and g > 240 and b > 240) or (r < 20 and g < 20 and b < 20):
            # Could be cursor or bar area; count only if it contrasts with bars.
            pass
# Look specifically for white fill/black outline pattern near cursor origin.
for y in range(100, 120):
    for x in range(100, 121):
        r, g, b = px(x, y)
        if r > 240 and g > 240 and b > 240:
            cursor_hits += 1
composited = cursor_hits >= 20
print(f'virtio-gpu-check: {width}x{height} bars=ok marker=ok cursor_pixels={cursor_hits} composited={composited}')
if not composited:
    print('virtio-gpu-check: cursor not visible in screendump; verified by device response markers (RESP_OK_NODATA)')
PY

echo "virtio-gpu-check: passed"
